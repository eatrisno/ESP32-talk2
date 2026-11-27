#include "app.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "audio_io.h"
#include "codec.h"
#include "settings.h"

static const char *TAG = "app";

#define LOOPBACK_QUEUE_DEPTH 4
#define FRAME_SAMPLES_8K     320

typedef struct {
    int16_t samples[FRAME_SAMPLES_8K];
} loopback_frame_t;

static QueueHandle_t s_loopback_queue = NULL;
static bool s_loopback_enabled = false;
static float s_mic_peak_dbfs = -96.0f;

// PTT and Walkie-Talkie state
static volatile bool s_ptt_active = false;
static volatile app_state_t s_app_state = APP_IDLE;
static uint8_t  s_tx_session = 0;
static uint16_t s_tx_seq = 0;
static portMUX_TYPE s_state_lock = portMUX_INITIALIZER_UNLOCKED;

// Jitter buffer and RX state
static jitter_t s_jb;
static SemaphoreHandle_t s_jb_mutex = NULL;
static uint8_t  s_rx_locked_mac[6] = {0};
static uint8_t  s_rx_locked_session = 0;
static uint32_t s_rx_last_time_ms = 0;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

app_state_t app_state(void)
{
    taskENTER_CRITICAL(&s_state_lock);
    app_state_t st = s_app_state;
    taskEXIT_CRITICAL(&s_state_lock);
    return st;
}

void app_set_state(app_state_t st)
{
    taskENTER_CRITICAL(&s_state_lock);
    s_app_state = st;
    taskEXIT_CRITICAL(&s_state_lock);
}

bool app_get_ptt(void)
{
    return s_ptt_active;
}

uint8_t app_get_tx_session(void)
{
    return s_tx_session;
}

uint16_t app_get_next_tx_seq(void)
{
    taskENTER_CRITICAL(&s_state_lock);
    uint16_t seq = s_tx_seq++;
    taskEXIT_CRITICAL(&s_state_lock);
    return seq;
}

static uint32_t s_press_start_ms = 0;
static bool s_latched = false;

void app_set_ptt_direct(bool active)
{
    if (active) {
        if (s_ptt_active) return;
        s_ptt_active = true;

        app_state_t current = app_state();
        if (current == APP_RX) {
            const settings_t *st = settings_get();
            if (st->busy_lockout) {
                ESP_LOGW(TAG, "Channel busy -> transmit denied");
                app_play_tone("deny");
                s_ptt_active = false;
                return;
            }
        }

        taskENTER_CRITICAL(&s_state_lock);
        s_tx_session++;
        s_tx_seq = 0;
        s_app_state = APP_TX;
        taskEXIT_CRITICAL(&s_state_lock);

        adpcm_reset();
        app_play_tone("permit");
        ESP_LOGI(TAG, ">>> PTT ACTIVE -> TRANSMITTING (session %u) <<<", s_tx_session);
    } else {
        if (!s_ptt_active) return;
        s_ptt_active = false;
        s_latched = false;

        app_state_t current = app_state();
        if (current == APP_TX) {
            app_set_state(APP_TX_END);
            ESP_LOGI(TAG, ">>> PTT RELEASED -> ENDING TRANSMISSION <<<");
        }
    }
}

void app_set_ptt(bool pressed)
{
    const settings_t *st = settings_get();
    ptt_mode_t mode = (ptt_mode_t)st->ptt_mode;

    if (mode == PTT_MODE_TOGGLE) {
        // Toggle mode: each press edge toggles state, releases are ignored
        if (pressed) {
            if (s_ptt_active) {
                ESP_LOGI(TAG, "Toggle PTT: OFF");
                app_set_ptt_direct(false);
            } else {
                ESP_LOGI(TAG, "Toggle PTT: ON");
                app_set_ptt_direct(true);
            }
        }
        return;
    }

    if (mode == PTT_MODE_AUTO) {
        // Smart Auto mode:
        // Short tap (<350ms, like volume button or quick click) latches ON.
        // Long press (>350ms, like real PTT button hold) acts as momentary.
        if (pressed) {
            s_press_start_ms = now_ms();
            if (s_latched) {
                // Was already latched ON -> tapping again turns it OFF!
                s_latched = false;
                ESP_LOGI(TAG, "Auto PTT: Unlatching -> OFF");
                app_set_ptt_direct(false);
                return;
            }
            if (!s_ptt_active) {
                app_set_ptt_direct(true);
            }
        } else {
            // Button released
            if (!s_ptt_active) return;
            if (s_latched) return; // Already latched, ignore release

            uint32_t duration = now_ms() - s_press_start_ms;
            if (duration < 350) {
                // Short pulse (<350ms): Headset volume button or quick tap
                s_latched = true;
                ESP_LOGI(TAG, "Auto PTT: Short tap (%u ms) -> LATCHED ON (tap again to stop)", (unsigned)duration);
            } else {
                // Long hold (>350ms): Normal momentary PTT release
                s_latched = false;
                ESP_LOGI(TAG, "Auto PTT: Long hold release (%u ms) -> OFF", (unsigned)duration);
                app_set_ptt_direct(false);
            }
        }
        return;
    }

    // Default: PTT_MODE_MOMENTARY
    app_set_ptt_direct(pressed);
}

void app_on_rx_voice(const uint8_t *src, uint8_t session, uint16_t seq, const uint8_t *payload, size_t len)
{
    app_state_t st = app_state();
    if (st == APP_TX || st == APP_TX_END) {
        return; // Half duplex: do not receive while transmitting
    }

    uint32_t t_now = now_ms();

    if (st == APP_IDLE || (st == APP_RX && (t_now - s_rx_last_time_ms > 500))) {
        // Lock to new talker
        memcpy(s_rx_locked_mac, src, 6);
        s_rx_locked_session = session;
        s_rx_last_time_ms = t_now;

        if (s_jb_mutex && xSemaphoreTake(s_jb_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
            jb_reset(&s_jb, session);
            jb_put(&s_jb, seq, payload, len, t_now);
            xSemaphoreGive(s_jb_mutex);
        }

        app_set_state(APP_RX);
        ESP_LOGI(TAG, ">>> INCOMING VOICE: locked to %02x:%02x:%02x:%02x:%02x:%02x (session %u, seq %u) <<<",
                 src[0], src[1], src[2], src[3], src[4], src[5], session, seq);
        return;
    }

    if (st == APP_RX) {
        if (memcmp(s_rx_locked_mac, src, 6) == 0 && s_rx_locked_session == session) {
            s_rx_last_time_ms = t_now;
            if (s_jb_mutex && xSemaphoreTake(s_jb_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
                jb_put(&s_jb, seq, payload, len, t_now);
                xSemaphoreGive(s_jb_mutex);
            }
        }
    }
}

void app_on_rx_voice_end(const uint8_t *src, uint8_t session)
{
    app_state_t st = app_state();
    if (st == APP_RX) {
        if (memcmp(s_rx_locked_mac, src, 6) == 0 && s_rx_locked_session == session) {
            if (s_jb_mutex && xSemaphoreTake(s_jb_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
                jb_mark_end(&s_jb);
                xSemaphoreGive(s_jb_mutex);
            }
        }
    }
}

jb_get_result_t app_jb_get(uint32_t now_ms_val, const uint8_t **out, size_t *len)
{
    if (!s_jb_mutex) return JB_NOT_READY;
    if (xSemaphoreTake(s_jb_mutex, pdMS_TO_TICKS(5)) != pdTRUE) {
        return JB_NOT_READY;
    }
    jb_get_result_t res = jb_get(&s_jb, now_ms_val, out, len);
    xSemaphoreGive(s_jb_mutex);
    return res;
}

esp_err_t app_post(const app_evt_t *ev)
{
    if (!ev) return ESP_ERR_INVALID_ARG;
    if (ev->type == EV_PTT_DOWN) app_set_ptt(true);
    else if (ev->type == EV_PTT_UP) app_set_ptt(false);
    return ESP_OK;
}

static void handle_headset_btn_event(headset_btn_t btn)
{
    switch (btn) {
    case HEADSET_BTN_TALK:
        ESP_LOGI(TAG, "Headset Action -> TALK");
        // Inline headset buttons (TRRS) physically ground the analog mic line while pressed.
        // Toggling PTT on each press (Tap-to-Talk) lets the user speak with hands free
        // and the mic capsule completely ungrounded and active.
        if (s_ptt_active) {
            ESP_LOGI(TAG, "Headset PTT -> STOP TRANSMITTING");
            app_set_ptt_direct(false);
        } else {
            ESP_LOGI(TAG, "Headset PTT -> START TRANSMITTING");
            app_set_ptt_direct(true);
        }
        break;
    case HEADSET_BTN_RELEASE:
        // Do nothing on release so transmission continues with mic active
        break;
    case HEADSET_BTN_VOL_UP: {
        settings_t s = *settings_get();
        if (s.volume < 10) {
            s.volume++;
            settings_set(&s);
        }
        app_play_tone("vol");
        ESP_LOGI(TAG, "Headset Action -> Volume UP: %u", s.volume);
        break;
    }
    case HEADSET_BTN_VOL_DN: {
        settings_t s = *settings_get();
        if (s.volume > 0) {
            s.volume--;
            settings_set(&s);
        }
        app_play_tone("vol");
        ESP_LOGI(TAG, "Headset Action -> Volume DOWN: %u", s.volume);
        break;
    }
    default:
        break;
    }
}

esp_err_t app_start(void)
{
    s_tx_session = (uint8_t)esp_random();

    ESP_RETURN_ON_ERROR(rangetest_init(), TAG, "rangetest");

    s_loopback_queue = xQueueCreate(LOOPBACK_QUEUE_DEPTH, sizeof(loopback_frame_t));
    ESP_RETURN_ON_FALSE(s_loopback_queue != NULL, ESP_ERR_NO_MEM, TAG, "loopback queue");

    s_jb_mutex = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_jb_mutex != NULL, ESP_ERR_NO_MEM, TAG, "jb mutex");
    jb_reset(&s_jb, 0);

    // Register USB headset multi-button event callback
    audio_register_headset_btn_callback(handle_headset_btn_event);

    // Tasks per ARCHITECTURE 6.2
    // play_task: Core 1, prio 20, 4 KB
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(play_task, "play", 4096, NULL, 20, NULL, 1) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "play task");

    // tx_task: Core 1, prio 19, 8 KB
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(tx_task, "tx", 8192, NULL, 19, NULL, 1) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "tx task");

    // rx_task: Core 0, prio 18, 4 KB
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(rx_task, "rx", 4096, NULL, 18, NULL, 0) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "rx task");

    // rangetest_task: Core 0, prio 9, 4 KB
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(rangetest_task, "rangetest", 4096, NULL, 9, NULL, 0) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "rangetest task");

    // ui_task: Core 0, prio 5, 3 KB (polls board buttons)
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(ui_task, "ui", 3072, NULL, 5, NULL, 0) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "ui task");

    ESP_LOGI(TAG, "Audio & Walkie-Talkie tasks started (play, tx, rx, rangetest, ui)");
    return ESP_OK;
}

void app_set_loopback(bool on)
{
    s_loopback_enabled = on;
    if (s_loopback_queue) {
        xQueueReset(s_loopback_queue);
    }
    ESP_LOGI(TAG, "Loopback mode %s", on ? "ENABLED" : "DISABLED");
}

bool app_get_loopback(void)
{
    return s_loopback_enabled;
}

void app_push_loopback_frame(const int16_t *samples, size_t n)
{
    if (!s_loopback_enabled || !s_loopback_queue || n != FRAME_SAMPLES_8K) return;

    loopback_frame_t f;
    memcpy(f.samples, samples, sizeof(f.samples));

    if (uxQueueSpacesAvailable(s_loopback_queue) == 0) {
        loopback_frame_t drop;
        xQueueReceive(s_loopback_queue, &drop, 0);
    }
    xQueueSend(s_loopback_queue, &f, 0);
}

bool app_pop_loopback_frame(int16_t *samples, size_t n)
{
    if (!s_loopback_enabled || !s_loopback_queue || n != FRAME_SAMPLES_8K) return false;
    loopback_frame_t f;
    if (xQueueReceive(s_loopback_queue, &f, 0) == pdTRUE) {
        memcpy(samples, f.samples, sizeof(f.samples));
        return true;
    }
    return false;
}

float app_get_mic_peak_dbfs(void)
{
    return s_mic_peak_dbfs;
}

void app_set_mic_peak_dbfs(float dbfs)
{
    s_mic_peak_dbfs = dbfs;
}
