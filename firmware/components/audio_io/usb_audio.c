// USB Host + UAC 1.0 Headset Driver (ARCHITECTURE 5.1, D14).
#include "audio_io.h"
#include <string.h>
#include <wchar.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_check.h"
#include "usb/usb_host.h"
#include "usb/uac_host.h"
#include "usb/hid_host.h"

static const char *TAG = "audio_io";

#define UAC_TASK_PRIORITY       14
#define USB_HOST_TASK_PRIORITY  15
#define UAC_EVENT_TASK_PRIORITY 13

#define AUDIO_RINGBUF_SIZE      16384
#define AUDIO_SPK_THRESHOLD     4096

typedef enum {
    EVT_DRIVER,
    EVT_DEVICE,
} audio_evt_type_t;

typedef struct {
    audio_evt_type_t type;
    union {
        struct {
            uint8_t addr;
            uint8_t iface_num;
            uac_host_driver_event_t event;
        } drv;
        struct {
            uac_host_device_handle_t handle;
            uac_host_device_event_t event;
        } dev;
    };
} audio_event_msg_t;

static QueueHandle_t s_evt_queue = NULL;
static uac_host_device_handle_t s_spk_handle = NULL;
static uac_host_device_handle_t s_mic_handle = NULL;
static audio_headset_status_t s_status = {0};
static portMUX_TYPE s_audio_lock = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    uint16_t vid;
    uint16_t pid;
    uint8_t  button_byte_idx;
    uint8_t  mask_vol_up;
    uint8_t  mask_vol_down;
    uint8_t  mask_talk;
} headset_profile_t;

// Known headset profiles
static const headset_profile_t s_profiles[] = {
    // AB17X (Node 2): 1-button headset where the single button reports 0x01 (or 0x04)
    { .vid = 0x001F, .pid = 0x0B23, .button_byte_idx = 1, .mask_vol_up = 0x00, .mask_vol_down = 0x00, .mask_talk = 0x01 | 0x04 },
    // KTMicro (Node 1): 3-button headset: 0x01 Vol+, 0x02 Vol-, 0x04 Talk/Play
    { .vid = 0x12D1, .pid = 0x0010, .button_byte_idx = 1, .mask_vol_up = 0x01, .mask_vol_down = 0x02, .mask_talk = 0x04 },
};

static audio_headset_btn_cb_t s_headset_btn_cb = NULL;
static audio_btn_callback_t s_btn_callback = NULL;
static bool s_btn_pressed = false;
static headset_btn_t s_last_btn_state = HEADSET_BTN_RELEASE;

void audio_register_headset_btn_callback(audio_headset_btn_cb_t cb)
{
    s_headset_btn_cb = cb;
}

void audio_register_btn_callback(audio_btn_callback_t cb)
{
    s_btn_callback = cb;
}

bool audio_get_headset_btn_pressed(void)
{
    return s_btn_pressed;
}

static headset_btn_t decode_headset_report(const uint8_t *data, size_t len)
{
    if (len == 0) return HEADSET_BTN_RELEASE;

    // If all bytes are zero, definitely released
    bool all_zero = true;
    for (size_t i = 0; i < len; i++) {
        if (data[i] != 0) { all_zero = false; break; }
    }
    if (all_zero) return HEADSET_BTN_RELEASE;

    // 1. Check known profiles using current device VID/PID
    uint16_t vid = s_status.spk.vid ? s_status.spk.vid : s_status.mic.vid;
    uint16_t pid = s_status.spk.pid ? s_status.spk.pid : s_status.mic.pid;

    for (size_t i = 0; i < sizeof(s_profiles) / sizeof(s_profiles[0]); i++) {
        if (s_profiles[i].vid == vid && s_profiles[i].pid == pid) {
            uint8_t idx = s_profiles[i].button_byte_idx;
            if (idx < len) {
                uint8_t b = data[idx];
                if (b & s_profiles[i].mask_talk)     return HEADSET_BTN_TALK;
                if (b & s_profiles[i].mask_vol_up)   return HEADSET_BTN_VOL_UP;
                if (b & s_profiles[i].mask_vol_down) return HEADSET_BTN_VOL_DN;
                if (b == 0)                          return HEADSET_BTN_RELEASE;
            }
        }
    }

    // 2. Universal Heuristic:
    uint8_t btn_byte = 0;
    if (len >= 2) {
        btn_byte = data[1];
        if (btn_byte == 0 && data[0] != 0 && data[0] != 0x01 && data[0] != 0x02) {
            btn_byte = data[0];
        }
    } else {
        btn_byte = data[0];
    }

    // Play/Pause (0x04, 0xCD) or Telephony Hook Switch (0x20)
    if ((btn_byte & 0x04) || btn_byte == 0xCD || btn_byte == 0x20) {
        return HEADSET_BTN_TALK;
    }
    // Volume Up: 0x01 or 0xE9
    if ((btn_byte & 0x01) || btn_byte == 0xE9) {
        return HEADSET_BTN_VOL_UP;
    }
    // Volume Down: 0x02 or 0xEA
    if ((btn_byte & 0x02) || btn_byte == 0xEA) {
        return HEADSET_BTN_VOL_DN;
    }
    // 1-button headset with single byte report
    if (len == 1 && btn_byte != 0) {
        return HEADSET_BTN_TALK;
    }

    return HEADSET_BTN_RELEASE;
}

static void hid_host_interface_callback(hid_host_device_handle_t hid_device_handle,
                                        const hid_host_interface_event_t event,
                                        void *arg)
{
    (void)arg;
    if (event == HID_HOST_INTERFACE_EVENT_INPUT_REPORT) {
        uint8_t data[64] = {0};
        size_t len = 0;
        if (hid_host_device_get_raw_input_report_data(hid_device_handle, data, sizeof(data), &len) == ESP_OK) {
            ESP_LOGI(TAG, "Raw HID (%u B): %02X %02X %02X %02X",
                     (unsigned)len, len > 0 ? data[0] : 0, len > 1 ? data[1] : 0,
                     len > 2 ? data[2] : 0, len > 3 ? data[3] : 0);

            headset_btn_t btn = decode_headset_report(data, len);

            if (btn != s_last_btn_state) {
                s_last_btn_state = btn;
                s_btn_pressed = (btn == HEADSET_BTN_TALK);

                const char *btn_name = "RELEASED";
                if (btn == HEADSET_BTN_TALK)        btn_name = "TALK (PTT)";
                else if (btn == HEADSET_BTN_VOL_UP) btn_name = "VOL_UP";
                else if (btn == HEADSET_BTN_VOL_DN) btn_name = "VOL_DN";

                ESP_LOGI(TAG, "Headset Button Event: %s (raw: 0x%02X)",
                         btn_name, (len >= 2 ? data[1] : data[0]));

                if (s_headset_btn_cb) {
                    s_headset_btn_cb(btn);
                }
                if (s_btn_callback) {
                    s_btn_callback(s_btn_pressed);
                }
            }
        }
    } else if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
        ESP_LOGI(TAG, "HID device disconnected");
        s_last_btn_state = HEADSET_BTN_RELEASE;
        s_btn_pressed = false;
        if (s_headset_btn_cb) s_headset_btn_cb(HEADSET_BTN_RELEASE);
        if (s_btn_callback) s_btn_callback(false);
        hid_host_device_close(hid_device_handle);
    }
}

static void hid_host_driver_callback(hid_host_device_handle_t hid_device_handle,
                                     const hid_host_driver_event_t event,
                                     void *arg)
{
    (void)arg;
    if (event == HID_HOST_DRIVER_EVENT_CONNECTED) {
        ESP_LOGI(TAG, "Headset HID interface detected, opening...");
        const hid_host_device_config_t dev_config = {
            .callback = hid_host_interface_callback,
            .callback_arg = NULL,
        };
        esp_err_t err = hid_host_device_open(hid_device_handle, &dev_config);
        if (err == ESP_OK) {
            hid_host_device_start(hid_device_handle);
            ESP_LOGI(TAG, "Headset HID interface connected & active for PTT buttons!");
        } else {
            ESP_LOGW(TAG, "Failed to open HID device: %s", esp_err_to_name(err));
        }
    }
}

static const uint32_t PREFERRED_RATES[] = { 16000, 48000, 32000, 8000 };
#define NUM_PREFERRED_RATES (sizeof(PREFERRED_RATES) / sizeof(PREFERRED_RATES[0]))

static void wchar_to_str(char *dst, const wchar_t *src, size_t max_len)
{
    if (!src || !dst || max_len == 0) return;
    size_t i = 0;
    while (src[i] != L'\0' && i + 1 < max_len) {
        dst[i] = (char)(src[i] & 0x7F);
        i++;
    }
    dst[i] = '\0';
}

static void uac_driver_cb(uint8_t addr, uint8_t iface_num, const uac_host_driver_event_t event, void *arg)
{
    (void)arg;
    audio_event_msg_t msg = {
        .type = EVT_DRIVER,
        .drv.addr = addr,
        .drv.iface_num = iface_num,
        .drv.event = event,
    };
    xQueueSend(s_evt_queue, &msg, 0);
}

static void uac_device_cb(uac_host_device_handle_t handle, const uac_host_device_event_t event, void *arg)
{
    (void)arg;
    audio_event_msg_t msg = {
        .type = EVT_DEVICE,
        .dev.handle = handle,
        .dev.event = event,
    };
    xQueueSend(s_evt_queue, &msg, 0);
}

static bool rate_supported_by_alt(const uac_host_dev_alt_param_t *alt, uint32_t rate)
{
    if (alt->sample_freq_type > 0) {
        for (int i = 0; i < alt->sample_freq_type && i < UAC_FREQ_NUM_MAX; i++) {
            if (alt->sample_freq[i] == rate) {
                return true;
            }
        }
    } else {
        return (rate >= alt->sample_freq_lower && rate <= alt->sample_freq_upper);
    }
    return false;
}

static bool pick_best_config(uac_host_device_handle_t handle, bool is_mic,
                             uac_host_stream_config_t *cfg, audio_stream_status_t *stat)
{
    uac_host_dev_info_t info;
    if (uac_host_get_device_info(handle, &info) != ESP_OK) {
        return false;
    }

    stat->vid = info.VID;
    stat->pid = info.PID;
    wchar_to_str(stat->manufacturer, info.iManufacturer, sizeof(stat->manufacturer));
    wchar_to_str(stat->product, info.iProduct, sizeof(stat->product));
    wchar_to_str(stat->serial, info.iSerialNumber, sizeof(stat->serial));

    stat->alt_count = 0;
    for (uint8_t a = 1; a <= info.iface_alt_num && a <= AUDIO_MAX_ALT_SETTINGS; a++) {
        uac_host_dev_alt_param_t p;
        if (uac_host_get_device_alt_param(handle, a, &p) == ESP_OK) {
            audio_alt_info_t *ai = &stat->alt_settings[stat->alt_count++];
            ai->alt_index = a;
            ai->channels = p.channels;
            ai->bit_resolution = p.bit_resolution;
            ai->sample_freq_type = p.sample_freq_type;
            if (p.sample_freq_type > 0) {
                for (int i = 0; i < p.sample_freq_type && i < 8; i++) {
                    ai->rates[i] = p.sample_freq[i];
                }
            } else {
                ai->rate_min = p.sample_freq_lower;
                ai->rate_max = p.sample_freq_upper;
            }
        }
    }

    // Try preferred rates: 16000 -> 48000 -> 32000 -> 8000
    for (size_t r = 0; r < NUM_PREFERRED_RATES; r++) {
        uint32_t target_rate = PREFERRED_RATES[r];
        // For mic, prefer mono (1 ch) then stereo (2 ch). For spk, prefer stereo (2 ch) then mono.
        int pref_ch1 = is_mic ? 1 : 2;
        int pref_ch2 = is_mic ? 2 : 1;

        for (int ch_pass = 0; ch_pass < 2; ch_pass++) {
            int desired_ch = (ch_pass == 0) ? pref_ch1 : pref_ch2;

            for (uint8_t a = 1; a <= info.iface_alt_num; a++) {
                uac_host_dev_alt_param_t p;
                if (uac_host_get_device_alt_param(handle, a, &p) != ESP_OK) {
                    continue;
                }
                if (p.bit_resolution == 16 && p.channels == desired_ch && rate_supported_by_alt(&p, target_rate)) {
                    cfg->channels = p.channels;
                    cfg->bit_resolution = 16;
                    cfg->sample_freq = target_rate;
                    cfg->flags = 0;

                    stat->sample_rate = target_rate;
                    stat->channels = p.channels;
                    stat->bit_resolution = 16;
                    stat->factor = (uint8_t)(target_rate / 8000);
                    return true;
                }
            }
        }
    }

    return false;
}

static void handle_rx_connect(uint8_t addr, uint8_t iface_num)
{
    ESP_LOGI(TAG, "Mic detected (addr %u, iface %u)", addr, iface_num);
    const uac_host_device_config_t dev_cfg = {
        .addr = addr,
        .iface_num = iface_num,
        .buffer_size = AUDIO_RINGBUF_SIZE,
        .buffer_threshold = 0,
        .callback = uac_device_cb,
        .callback_arg = NULL,
    };
    uac_host_device_handle_t handle = NULL;
    esp_err_t err = uac_host_device_open(&dev_cfg, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open mic: %s", esp_err_to_name(err));
        return;
    }

    uac_host_stream_config_t st_cfg = {0};
    audio_stream_status_t stat = {0};
    stat.addr = addr;
    stat.iface_num = iface_num;
    stat.connected = true;

    if (!pick_best_config(handle, true, &st_cfg, &stat)) {
        ESP_LOGE(TAG, "Unsupported headset mic: no 16-bit 8/16/32/48 kHz mode found");
        uac_host_device_close(handle);
        return;
    }

    err = uac_host_device_start(handle, &st_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start mic stream: %s", esp_err_to_name(err));
        uac_host_device_close(handle);
        return;
    }

    stat.streaming = true;
    taskENTER_CRITICAL(&s_audio_lock);
    s_mic_handle = handle;
    s_status.mic = stat;
    taskEXIT_CRITICAL(&s_audio_lock);

    uac_host_device_set_mute(handle, false);

    ESP_LOGI(TAG, "Mic active: %" PRIu32 " Hz, %u-bit, %u ch (factor D_in=%u)",
             stat.sample_rate, stat.bit_resolution, stat.channels, stat.factor);
}

static void handle_tx_connect(uint8_t addr, uint8_t iface_num)
{
    ESP_LOGI(TAG, "Earphones/Speaker detected (addr %u, iface %u)", addr, iface_num);
    const uac_host_device_config_t dev_cfg = {
        .addr = addr,
        .iface_num = iface_num,
        .buffer_size = AUDIO_RINGBUF_SIZE,
        .buffer_threshold = AUDIO_SPK_THRESHOLD,
        .callback = uac_device_cb,
        .callback_arg = NULL,
    };
    uac_host_device_handle_t handle = NULL;
    esp_err_t err = uac_host_device_open(&dev_cfg, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open speaker: %s", esp_err_to_name(err));
        return;
    }

    uac_host_stream_config_t st_cfg = {0};
    audio_stream_status_t stat = {0};
    stat.addr = addr;
    stat.iface_num = iface_num;
    stat.connected = true;

    if (!pick_best_config(handle, false, &st_cfg, &stat)) {
        ESP_LOGE(TAG, "Unsupported headset speaker: no 16-bit 8/16/32/48 kHz mode found");
        uac_host_device_close(handle);
        return;
    }

    err = uac_host_device_start(handle, &st_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start speaker stream: %s", esp_err_to_name(err));
        uac_host_device_close(handle);
        return;
    }

    stat.streaming = true;
    taskENTER_CRITICAL(&s_audio_lock);
    s_spk_handle = handle;
    s_status.spk = stat;
    taskEXIT_CRITICAL(&s_audio_lock);

    // Set hardware volume to 80% and unmute (ARCHITECTURE 5.1)
    esp_err_t v_err = uac_host_device_set_volume(handle, 80);
    if (v_err != ESP_OK && v_err != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "Setting volume to 80%% returned %s", esp_err_to_name(v_err));
    }
    uac_host_device_set_mute(handle, false);

    ESP_LOGI(TAG, "Speaker active: %" PRIu32 " Hz, %u-bit, %u ch (factor D_out=%u)",
             stat.sample_rate, stat.bit_resolution, stat.channels, stat.factor);
}

static void handle_disconnect(uac_host_device_handle_t handle)
{
    taskENTER_CRITICAL(&s_audio_lock);
    if (handle == s_mic_handle) {
        s_mic_handle = NULL;
        s_status.mic.connected = false;
        s_status.mic.streaming = false;
        ESP_LOGI(TAG, "Mic disconnected");
    } else if (handle == s_spk_handle) {
        s_spk_handle = NULL;
        s_status.spk.connected = false;
        s_status.spk.streaming = false;
        ESP_LOGI(TAG, "Speaker disconnected");
    }
    taskEXIT_CRITICAL(&s_audio_lock);

    uac_host_device_close(handle);
}

static void uac_event_task(void *arg)
{
    (void)arg;
    audio_event_msg_t msg;
    while (xQueueReceive(s_evt_queue, &msg, portMAX_DELAY)) {
        if (msg.type == EVT_DRIVER) {
            if (msg.drv.event == UAC_HOST_DRIVER_EVENT_RX_CONNECTED) {
                handle_rx_connect(msg.drv.addr, msg.drv.iface_num);
            } else if (msg.drv.event == UAC_HOST_DRIVER_EVENT_TX_CONNECTED) {
                handle_tx_connect(msg.drv.addr, msg.drv.iface_num);
            }
        } else if (msg.type == EVT_DEVICE) {
            if (msg.dev.event == UAC_HOST_DRIVER_EVENT_DISCONNECTED) {
                handle_disconnect(msg.dev.handle);
            }
        }
    }
    vTaskDelete(NULL);
}

static void usb_host_lib_task(void *arg)
{
    TaskHandle_t notify_target = (TaskHandle_t)arg;
    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LOWMED,
    };
    esp_err_t err = usb_host_install(&host_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "usb_host_install failed: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "USB Host library installed");
    xTaskNotifyGive(notify_target);

    while (true) {
        uint32_t event_flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &event_flags);
        if (event_flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            ESP_ERROR_CHECK(usb_host_device_free_all());
            break;
        }
    }

    ESP_LOGI(TAG, "USB Host library uninstalled");
    usb_host_uninstall();
    vTaskDelete(NULL);
}

static void uac_lib_init_task(void *arg)
{
    (void)arg;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    const uac_host_driver_config_t uac_cfg = {
        .create_background_task = true,
        .task_priority = UAC_TASK_PRIORITY,
        .stack_size = 4096,
        .core_id = 0,
        .callback = uac_driver_cb,
        .callback_arg = NULL,
    };

    esp_err_t err = uac_host_install(&uac_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uac_host_install failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "UAC Host Class Driver installed");
    }

    const hid_host_driver_config_t hid_cfg = {
        .create_background_task = true,
        .task_priority = 13,
        .stack_size = 4096,
        .core_id = 0,
        .callback = hid_host_driver_callback,
        .callback_arg = NULL,
    };
    esp_err_t h_err = hid_host_install(&hid_cfg);
    if (h_err != ESP_OK) {
        ESP_LOGW(TAG, "hid_host_install returned %s", esp_err_to_name(h_err));
    } else {
        ESP_LOGI(TAG, "HID Host Driver installed for headset buttons");
    }

    vTaskDelete(NULL);
}

esp_err_t audio_io_init(void)
{
    s_evt_queue = xQueueCreate(16, sizeof(audio_event_msg_t));
    if (!s_evt_queue) {
        return ESP_ERR_NO_MEM;
    }

    TaskHandle_t uac_init_handle = NULL;
    BaseType_t ret = xTaskCreatePinnedToCore(uac_lib_init_task, "uac_init", 3072, NULL,
                                            UAC_TASK_PRIORITY, &uac_init_handle, 0);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;

    ret = xTaskCreatePinnedToCore(usb_host_lib_task, "usb_host", 4096, (void *)uac_init_handle,
                                  USB_HOST_TASK_PRIORITY, NULL, 0);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;

    ret = xTaskCreatePinnedToCore(uac_event_task, "uac_events", 4096, NULL,
                                  UAC_EVENT_TASK_PRIORITY, NULL, 0);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;

    return ESP_OK;
}

esp_err_t audio_mic_read(int16_t *buf, size_t samples_count, uint32_t timeout_ms)
{
    uac_host_device_handle_t handle;
    bool streaming;
    taskENTER_CRITICAL(&s_audio_lock);
    handle = s_mic_handle;
    streaming = s_status.mic.streaming;
    taskEXIT_CRITICAL(&s_audio_lock);

    if (!handle || !streaming) {
        memset(buf, 0, samples_count * sizeof(int16_t));
        vTaskDelay(pdMS_TO_TICKS(40));
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t *ptr = (uint8_t *)buf;
    size_t bytes_to_read = samples_count * sizeof(int16_t);
    uint32_t bytes_read = 0;

    esp_err_t err = uac_host_device_read(handle, ptr, bytes_to_read, &bytes_read, pdMS_TO_TICKS(timeout_ms));
    if (err != ESP_OK) {
        memset(buf, 0, bytes_to_read);
        return err;
    }

    if (bytes_read < bytes_to_read) {
        memset(ptr + bytes_read, 0, bytes_to_read - bytes_read);
    }
    return ESP_OK;
}

esp_err_t audio_spk_write(const int16_t *buf, size_t samples_count, uint32_t timeout_ms)
{
    uac_host_device_handle_t handle;
    bool streaming;
    taskENTER_CRITICAL(&s_audio_lock);
    handle = s_spk_handle;
    streaming = s_status.spk.streaming;
    taskEXIT_CRITICAL(&s_audio_lock);

    if (!handle || !streaming) {
        vTaskDelay(pdMS_TO_TICKS(40));
        return ESP_ERR_INVALID_STATE;
    }

    uint32_t bytes_to_write = (uint32_t)(samples_count * sizeof(int16_t));
    return uac_host_device_write(handle, (uint8_t *)buf, bytes_to_write, pdMS_TO_TICKS(timeout_ms));
}

bool audio_mic_is_connected(void)
{
    taskENTER_CRITICAL(&s_audio_lock);
    bool c = s_status.mic.connected && s_status.mic.streaming;
    taskEXIT_CRITICAL(&s_audio_lock);
    return c;
}

bool audio_spk_is_connected(void)
{
    taskENTER_CRITICAL(&s_audio_lock);
    bool c = s_status.spk.connected && s_status.spk.streaming;
    taskEXIT_CRITICAL(&s_audio_lock);
    return c;
}

void audio_get_rates(uint32_t *r_in, uint32_t *r_out, uint8_t *d_in, uint8_t *d_out)
{
    taskENTER_CRITICAL(&s_audio_lock);
    if (r_in) *r_in = s_status.mic.sample_rate ? s_status.mic.sample_rate : 8000;
    if (r_out) *r_out = s_status.spk.sample_rate ? s_status.spk.sample_rate : 8000;
    if (d_in) *d_in = s_status.mic.factor ? s_status.mic.factor : 1;
    if (d_out) *d_out = s_status.spk.factor ? s_status.spk.factor : 1;
    taskEXIT_CRITICAL(&s_audio_lock);
}

void audio_get_status(audio_headset_status_t *status)
{
    if (!status) return;
    taskENTER_CRITICAL(&s_audio_lock);
    *status = s_status;
    taskEXIT_CRITICAL(&s_audio_lock);
}

esp_err_t audio_spk_set_volume(uint8_t volume)
{
    uac_host_device_handle_t handle;
    taskENTER_CRITICAL(&s_audio_lock);
    handle = s_spk_handle;
    taskEXIT_CRITICAL(&s_audio_lock);
    if (!handle) return ESP_ERR_INVALID_STATE;
    return uac_host_device_set_volume(handle, volume);
}

static void print_stream_info(const char *name, const audio_stream_status_t *s)
{
    printf("--- %s ---\n", name);
    if (!s->connected) {
        printf("  Status: Not connected\n");
        return;
    }
    printf("  Status:       Connected (%s)\n", s->streaming ? "Streaming" : "Idle");
    printf("  USB Addr:     %u, Interface: %u\n", s->addr, s->iface_num);
    printf("  VID/PID:      0x%04X / 0x%04X\n", s->vid, s->pid);
    printf("  Product:      %s\n", s->product[0] ? s->product : "(none)");
    printf("  Manufacturer: %s\n", s->manufacturer[0] ? s->manufacturer : "(none)");
    printf("  Serial:       %s\n", s->serial[0] ? s->serial : "(none)");
    printf("  Alt-settings (%u found):\n", s->alt_count);
    for (int i = 0; i < s->alt_count; i++) {
        const audio_alt_info_t *ai = &s->alt_settings[i];
        printf("    [Alt %u] %u-bit, %u ch, ", ai->alt_index, ai->bit_resolution, ai->channels);
        if (ai->sample_freq_type > 0) {
            printf("rates:");
            for (int r = 0; r < ai->sample_freq_type && r < 8; r++) {
                printf(" %" PRIu32, ai->rates[r]);
            }
            printf(" Hz\n");
        } else {
            printf("rates: %" PRIu32 " .. %" PRIu32 " Hz (continuous)\n", ai->rate_min, ai->rate_max);
        }
    }
    printf("  Chosen:       %" PRIu32 " Hz, %u-bit, %u ch (factor D=%u)\n",
           s->sample_rate, s->bit_resolution, s->channels, s->factor);
}

void audio_headset_print_info(void)
{
    audio_headset_status_t st;
    audio_get_status(&st);
    printf("=== USB Headset Status ===\n");
    print_stream_info("Speaker / Earphones (TX)", &st.spk);
    print_stream_info("Microphone (RX)", &st.mic);
}
