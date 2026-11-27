// Audio capture chain and mic DSP (ARCHITECTURE 5.2).
#include "app.h"
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "audio_io.h"
#include "dsp.h"
#include "codec.h"
#include "settings.h"

static const char *TAG = "tx";

#define FRAME_SAMPLES_8K     320
#define MAX_INPUT_SAMPLES    (FRAME_SAMPLES_8K * 6)       // 1920 @ 48 kHz
#define MAX_RAW_MIC_SAMPLES  (MAX_INPUT_SAMPLES * 2)      // 3840 stereo

// Mic gain LUT (0..30 dB in steps of 1 dB) in Q12 (4096 = 0 dB)
static const uint32_t GAIN_Q12_LUT[31] = {
    4096,  4596,  5158,  5788,  6496,  7290,  8180,  9180, 10302, 11561,
   12974, 14560, 16339, 18336, 20577, 23092, 25915, 29082, 32637, 36626,
   41102, 46126, 51764, 58091, 65191, 73159, 82101, 92136, 103400, 116038, 129280
};

void app_set_mic_peak_dbfs(float dbfs);

void tx_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "tx_task running on core %d, prio %d", xPortGetCoreID(), (int)uxTaskPriorityGet(NULL));

    static int16_t raw_buf[MAX_RAW_MIC_SAMPLES];
    static int16_t mono_buf[MAX_INPUT_SAMPLES];
    static int16_t out8k[FRAME_SAMPLES_8K];

    dcblock_t dc;
    dcblock_init(&dc, 16000);
    decim_t decim;
    decim_init(&decim, 1);
    limiter_t limiter;
    limiter_init(&limiter);

    uint32_t curr_r_in = 16000;
    uint8_t curr_d_in = 1;
    int64_t last_log_time = 0;

    while (true) {
        if (!audio_mic_is_connected()) {
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }

        uint32_t r_in = 8000, r_out = 8000;
        uint8_t d_in = 1, d_out = 1;
        audio_get_rates(&r_in, &r_out, &d_in, &d_out);

        if (r_in != curr_r_in || d_in != curr_d_in) {
            dcblock_init(&dc, r_in);
            decim_init(&decim, d_in);
            curr_r_in = r_in;
            curr_d_in = d_in;
            ESP_LOGI(TAG, "tx_task configured for R_in=%" PRIu32 " Hz (D_in=%u)", r_in, d_in);
        }

        audio_headset_status_t st;
        audio_get_status(&st);
        uint8_t mic_ch = st.mic.channels ? st.mic.channels : 1;
        size_t samples_to_read = FRAME_SAMPLES_8K * d_in * mic_ch;

        // 1. Read one frame of audio from headset mic (ARCHITECTURE 5.2 Step 1)
        esp_err_t err = audio_mic_read(raw_buf, samples_to_read, 150);
        if (err != ESP_OK) {
            static int64_t last_err_time = 0;
            int64_t now = esp_timer_get_time();
            if (now - last_err_time > 1000000) {
                ESP_LOGW(TAG, "audio_mic_read failed: %s (samples %u, ch %u, d_in %u)",
                         esp_err_to_name(err), (unsigned)samples_to_read, (unsigned)mic_ch, (unsigned)d_in);
                last_err_time = now;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        size_t mono_samples = FRAME_SAMPLES_8K * d_in;

        // 2. Stereo -> take active channel (or mix if both active)
        if (mic_ch == 2) {
            for (size_t i = 0; i < mono_samples; i++) {
                int16_t l = raw_buf[i * 2];
                int16_t r = raw_buf[i * 2 + 1];
                if (l == 0) {
                    mono_buf[i] = r;
                } else if (r == 0) {
                    mono_buf[i] = l;
                } else {
                    mono_buf[i] = (int16_t)(((int32_t)l + (int32_t)r) / 2);
                }
            }
        } else {
            memcpy(mono_buf, raw_buf, mono_samples * sizeof(int16_t));
        }

        // 3. DC-blocking high-pass (ARCHITECTURE 5.2 Step 3)
        // 4. Mic gain (ARCHITECTURE 5.2 Step 4)
        const settings_t *s = settings_get();
        uint8_t gain_db = s->mic_gain_db <= 30 ? s->mic_gain_db : 6;
        int32_t gain_mult = (int32_t)GAIN_Q12_LUT[gain_db];

        for (size_t i = 0; i < mono_samples; i++) {
            int32_t s32 = mono_buf[i];
            s32 = dcblock_process(&dc, s32);
            s32 = (int32_t)(((int64_t)s32 * gain_mult + 2048) >> 12);
            if (s32 > 32767) s32 = 32767;
            else if (s32 < -32768) s32 = -32768;
            mono_buf[i] = (int16_t)s32;
        }

        // 5. Anti-alias low-pass + decimate to 8 kHz (ARCHITECTURE 5.2 Step 5)
        decim_process(&decim, mono_buf, mono_samples, out8k);

        // 6. Soft limiter (ARCHITECTURE 5.2 Step 6)
        limiter_process(&limiter, out8k, FRAME_SAMPLES_8K);

        // Peak level metering in dBFS
        int16_t peak = 0;
        for (size_t i = 0; i < FRAME_SAMPLES_8K; i++) {
            int16_t abs_s = out8k[i] < 0 ? -out8k[i] : out8k[i];
            if (abs_s > peak) peak = abs_s;
        }
        float dbfs = (peak > 0) ? (20.0f * log10f((float)peak / 32767.0f)) : -96.0f;
        app_set_mic_peak_dbfs(dbfs);

        // If loopback is enabled, route to loopback queue
        if (app_get_loopback()) {
            app_push_loopback_frame(out8k, FRAME_SAMPLES_8K);

            int64_t now = esp_timer_get_time();
            if (now - last_log_time >= 1000000) { // Every 1 second
                ESP_LOGI(TAG, "Mic peak: %.1f dBFS (gain %u dB, peak sample %d)",
                         dbfs, gain_db, (int)peak);
                last_log_time = now;
            }
        }

        // 7. Radio transmission when PTT active (APP_TX)
        app_state_t app_st = app_state();
        static int64_t tx_start_us = 0;
        static int64_t last_tx_log = 0;

        if (app_st == APP_TX) {
            int64_t now_us = esp_timer_get_time();
            if (tx_start_us == 0) tx_start_us = now_us;

            // Time-Out Timer (TOT) safeguard
            if (s->tot_s > 0 && (now_us - tx_start_us) > ((int64_t)s->tot_s * 1000000)) {
                ESP_LOGW(TAG, "TOT timeout (%u s) -> auto-stopping TX", s->tot_s);
                app_play_tone("tot");
                app_set_ptt_direct(false);
                tx_start_us = 0;
            }

            if (now_us - last_tx_log >= 1000000) {
                ESP_LOGI(TAG, "TX audio streaming: mic peak %.1f dBFS (sample %d)", dbfs, (int)peak);
                last_tx_log = now_us;
            }

            uint8_t adpcm_payload[CODEC_ADPCM_PAYLOAD_BYTES];
            size_t enc_len = adpcm_encode(out8k, FRAME_SAMPLES_8K, adpcm_payload, sizeof(adpcm_payload));
            if (enc_len == CODEC_ADPCM_PAYLOAD_BYTES) {
                uint8_t pkt_buf[PROTO_MAX_LEN];
                proto_hdr_t h;
                proto_fill_hdr(&h, PKT_VOICE, 0, settings_group(s),
                               app_get_tx_session(), app_get_next_tx_seq(),
                               CODEC_ID_ADPCM_8K, 0);
                size_t pkt_len = proto_build(pkt_buf, sizeof(pkt_buf), &h, adpcm_payload, enc_len);
                radio_send(pkt_buf, pkt_len, 50);
                if (s->tx_repeat == 2) {
                    radio_send(pkt_buf, pkt_len, 50);
                }
            }
        } else {
            tx_start_us = 0;
            last_tx_log = 0;
            if (app_st == APP_TX_END) {
                // Send 3 redundant VOICE_END packets spaced 10 ms
                uint8_t pkt_buf[PROTO_MAX_LEN];
                proto_hdr_t h;
                proto_fill_hdr(&h, PKT_VOICE_END, 0, settings_group(s),
                               app_get_tx_session(), app_get_next_tx_seq(),
                               CODEC_ID_NONE, 0);
                size_t pkt_len = proto_build(pkt_buf, sizeof(pkt_buf), &h, NULL, 0);
                radio_send(pkt_buf, pkt_len, 50);
                vTaskDelay(pdMS_TO_TICKS(10));
                radio_send(pkt_buf, pkt_len, 50);
                vTaskDelay(pdMS_TO_TICKS(10));
                radio_send(pkt_buf, pkt_len, 50);
                app_set_state(APP_IDLE);
            }
        }
    }
}
