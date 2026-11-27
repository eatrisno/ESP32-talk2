// Playback pipeline and tone generator (ARCHITECTURE 5.3, 5.6).
#include "app.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "audio_io.h"
#include "dsp.h"
#include "codec.h"
#include "settings.h"

static const char *TAG = "play";

#define FRAME_SAMPLES_8K    320
#define MAX_INTERP_SAMPLES  (FRAME_SAMPLES_8K * 6)       // 1920 @ 48 kHz
#define MAX_SPK_SAMPLES     (MAX_INTERP_SAMPLES * 2)     // 3840 stereo

#define MAX_TONE_SEGS       8
#define RAMP_SAMPLES        40   // 5 ms at 8 kHz

typedef struct {
    uint16_t freq_hz;
    uint16_t duration_ms;
} tone_seg_t;

typedef struct {
    tone_seg_t segs[MAX_TONE_SEGS];
    uint8_t num_segs;
    uint8_t current_seg;
    uint32_t seg_samples_left;
    uint32_t seg_total_samples;
    uint32_t seg_sample_idx;
    tone_gen_t gen;
    bool active;
} tone_player_t;

static tone_player_t s_tone_player = {0};
static portMUX_TYPE s_tone_lock = portMUX_INITIALIZER_UNLOCKED;

void app_play_tone(const char *name)
{
    tone_player_t tp = {0};

    if (!strcmp(name, "permit")) {
        // Talk-permit: warm 800 Hz, 40 ms
        tp.segs[0] = (tone_seg_t){ 800, 40 };
        tp.num_segs = 1;
    } else if (!strcmp(name, "roger")) {
        // Roger beep: gentle descending chime (900 Hz 40 ms + 700 Hz 40 ms)
        tp.segs[0] = (tone_seg_t){ 900, 40 };
        tp.segs[1] = (tone_seg_t){ 700, 40 };
        tp.num_segs = 2;
    } else if (!strcmp(name, "deny")) {
        // Deny: 400 Hz 100 ms x2
        tp.segs[0] = (tone_seg_t){ 400, 100 };
        tp.segs[1] = (tone_seg_t){ 0,   100 };
        tp.segs[2] = (tone_seg_t){ 400, 100 };
        tp.num_segs = 3;
    } else if (!strcmp(name, "vol") || !strcmp(name, "volume")) {
        // Volume click: 1200 Hz, 30 ms
        tp.segs[0] = (tone_seg_t){ 1200, 30 };
        tp.num_segs = 1;
    } else if (!strcmp(name, "batt") || !strcmp(name, "battery")) {
        // Low battery: 600 Hz 200 ms x3
        tp.segs[0] = (tone_seg_t){ 600, 200 };
        tp.segs[1] = (tone_seg_t){ 0,   100 };
        tp.segs[2] = (tone_seg_t){ 600, 200 };
        tp.segs[3] = (tone_seg_t){ 0,   100 };
        tp.segs[4] = (tone_seg_t){ 600, 200 };
        tp.num_segs = 5;
    } else if (!strcmp(name, "tot")) {
        // TOT warning: 2000 Hz, 50 ms
        tp.segs[0] = (tone_seg_t){ 2000, 50 };
        tp.num_segs = 1;
    } else if (!strcmp(name, "channel") || !strcmp(name, "ch")) {
        // Channel beep: 800 Hz, 80 ms
        tp.segs[0] = (tone_seg_t){ 800, 80 };
        tp.num_segs = 1;
    } else {
        // Arbitrary frequency e.g. "1000"
        long f = strtol(name, NULL, 0);
        if (f >= 100 && f <= 3500) {
            tp.segs[0] = (tone_seg_t){ (uint16_t)f, 250 };
            tp.num_segs = 1;
        } else {
            ESP_LOGW(TAG, "Unknown tone: '%s'", name);
            return;
        }
    }

    tp.current_seg = 0;
    tp.seg_total_samples = (tp.segs[0].duration_ms * 8000) / 1000;
    tp.seg_samples_left = tp.seg_total_samples;
    tp.seg_sample_idx = 0;
    if (tp.segs[0].freq_hz > 0) {
        tone_init(&tp.gen, tp.segs[0].freq_hz, 8000);
    }
    tp.active = true;

    taskENTER_CRITICAL(&s_tone_lock);
    s_tone_player = tp;
    taskEXIT_CRITICAL(&s_tone_lock);

    ESP_LOGI(TAG, "Playing tone '%s'", name);
}

static void tone_render(int16_t *out, size_t n, bool *has_tone)
{
    taskENTER_CRITICAL(&s_tone_lock);
    if (!s_tone_player.active) {
        taskEXIT_CRITICAL(&s_tone_lock);
        *has_tone = false;
        return;
    }

    *has_tone = true;
    for (size_t i = 0; i < n; i++) {
        while (s_tone_player.active && s_tone_player.seg_samples_left == 0) {
            s_tone_player.current_seg++;
            if (s_tone_player.current_seg >= s_tone_player.num_segs) {
                s_tone_player.active = false;
                break;
            }
            tone_seg_t *seg = &s_tone_player.segs[s_tone_player.current_seg];
            s_tone_player.seg_total_samples = (seg->duration_ms * 8000) / 1000;
            s_tone_player.seg_samples_left = s_tone_player.seg_total_samples;
            s_tone_player.seg_sample_idx = 0;
            if (seg->freq_hz > 0) {
                tone_init(&s_tone_player.gen, seg->freq_hz, 8000);
            }
        }

        if (!s_tone_player.active) {
            out[i] = 0;
            continue;
        }

        tone_seg_t *seg = &s_tone_player.segs[s_tone_player.current_seg];
        if (seg->freq_hz == 0) {
            out[i] = 0;
        } else {
            int16_t s = 0;
            tone_generate(&s_tone_player.gen, &s, 1, 11000); // Gentle, comfortable tone

            // Smooth linear envelope on start/end to prevent clicks (5 ms = 40 samples)
            uint32_t idx = s_tone_player.seg_sample_idx;
            uint32_t rem = s_tone_player.seg_samples_left;
            int32_t env = 40;
            if (idx < RAMP_SAMPLES) env = idx;
            if (rem < RAMP_SAMPLES && rem < (uint32_t)env) env = rem;

            out[i] = (int16_t)((s * env) / RAMP_SAMPLES);
        }

        s_tone_player.seg_sample_idx++;
        s_tone_player.seg_samples_left--;
    }
    taskEXIT_CRITICAL(&s_tone_lock);
}

void play_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "play_task running on core %d, prio %d", xPortGetCoreID(), (int)uxTaskPriorityGet(NULL));

    static int16_t buf8k[FRAME_SAMPLES_8K];
    static int16_t interp_buf[MAX_INTERP_SAMPLES];
    static int16_t spk_buf[MAX_SPK_SAMPLES];

    interp_t interp;
    interp_init(&interp, 1);
    uint8_t curr_d_out = 1;

    static int16_t last_good_frame[FRAME_SAMPLES_8K] = {0};

    while (true) {
        if (!audio_spk_is_connected()) {
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }

        uint32_t r_in = 8000, r_out = 8000;
        uint8_t d_in = 1, d_out = 1;
        audio_get_rates(&r_in, &r_out, &d_in, &d_out);

        if (d_out != curr_d_out) {
            interp_init(&interp, d_out);
            curr_d_out = d_out;
            ESP_LOGI(TAG, "play_task configured for R_out=%" PRIu32 " Hz (D_out=%u)", r_out, d_out);
        }

        // 1. Audio source: Tone > Loopback > Jitter Buffer (Incoming Voice) > Silence
        bool has_tone = false;
        tone_render(buf8k, FRAME_SAMPLES_8K, &has_tone);

        if (!has_tone) {
            if (app_get_loopback()) {
                if (!app_pop_loopback_frame(buf8k, FRAME_SAMPLES_8K)) {
                    memset(buf8k, 0, sizeof(buf8k));
                }
            } else if (app_state() == APP_RX) {
                uint32_t t_now = (uint32_t)(esp_timer_get_time() / 1000);
                const uint8_t *jb_payload = NULL;
                size_t jb_len = 0;
                jb_get_result_t jb_res = app_jb_get(t_now, &jb_payload, &jb_len);

                if (jb_res == JB_FRAME && jb_payload && jb_len >= CODEC_ADPCM_PAYLOAD_BYTES) {
                    adpcm_decode(jb_payload, jb_len, buf8k, FRAME_SAMPLES_8K);
                    memcpy(last_good_frame, buf8k, sizeof(buf8k));
                } else if (jb_res == JB_MISSING) {
                    // Packet-loss concealment (PLC): repeat last frame attenuated 6 dB
                    for (size_t i = 0; i < FRAME_SAMPLES_8K; i++) {
                        buf8k[i] = last_good_frame[i] >> 1;
                        last_good_frame[i] = buf8k[i];
                    }
                } else if (jb_res == JB_ENDED) {
                    ESP_LOGI(TAG, "Incoming voice transmission ended");
                    app_set_state(APP_IDLE);
                    memset(buf8k, 0, sizeof(buf8k));
                    memset(last_good_frame, 0, sizeof(last_good_frame));
                    if (settings_get()->roger_beep) {
                        app_play_tone("roger");
                    }
                } else {
                    // JB_NOT_READY (buffering)
                    memset(buf8k, 0, sizeof(buf8k));
                }
            } else {
                memset(buf8k, 0, sizeof(buf8k));
            }
        }

        // 2. Volume control (ARCHITECTURE 5.3)
        const settings_t *s = settings_get();
        if (!has_tone) {
            audio_apply_volume(buf8k, FRAME_SAMPLES_8K, s->volume);
        } else {
            // Follow user volume smoothly (minimum floor step 3 so it's not silent)
            uint8_t tone_vol = s->volume < 3 ? 3 : s->volume;
            audio_apply_volume(buf8k, FRAME_SAMPLES_8K, tone_vol);
        }

        // 3. Interpolate from 8 kHz to R_out
        size_t n_interp = interp_process(&interp, buf8k, FRAME_SAMPLES_8K, interp_buf);

        // 4. Stereo duplication if earphone stream is stereo
        audio_headset_status_t st;
        audio_get_status(&st);
        size_t total_samples = 0;

        if (st.spk.channels == 2) {
            for (size_t i = 0; i < n_interp; i++) {
                spk_buf[i * 2]     = interp_buf[i];
                spk_buf[i * 2 + 1] = interp_buf[i];
            }
            total_samples = n_interp * 2;
        } else {
            memcpy(spk_buf, interp_buf, n_interp * sizeof(int16_t));
            total_samples = n_interp;
        }

        // 5. Blocking write to UAC earphone ring buffer - this is the playback clock!
        esp_err_t err = audio_spk_write(spk_buf, total_samples, 100);
        if (err != ESP_OK) {
            static int64_t last_spk_err = 0;
            int64_t now_us = esp_timer_get_time();
            if (now_us - last_spk_err > 1000000) {
                ESP_LOGW(TAG, "audio_spk_write failed: %s (samples %u, ch %u)",
                         esp_err_to_name(err), (unsigned)total_samples, (unsigned)st.spk.channels);
                last_spk_err = now_us;
            }
            vTaskDelay(pdMS_TO_TICKS(40));
        }
    }
}
