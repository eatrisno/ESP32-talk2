#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#define AUDIO_MAX_ALT_SETTINGS 8

typedef struct {
    uint8_t alt_index;
    uint8_t channels;
    uint8_t bit_resolution;
    uint8_t sample_freq_type; // 0: continuous, >0: discrete count
    uint32_t rates[8];
    uint32_t rate_min;
    uint32_t rate_max;
} audio_alt_info_t;

typedef struct {
    bool connected;
    bool streaming;
    uint8_t addr;
    uint8_t iface_num;
    uint16_t vid;
    uint16_t pid;
    char manufacturer[64];
    char product[64];
    char serial[64];
    uint8_t alt_count;
    audio_alt_info_t alt_settings[AUDIO_MAX_ALT_SETTINGS];
    uint32_t sample_rate;    // chosen rate: 8000, 16000, 32000, or 48000
    uint8_t channels;        // chosen channels: 1 or 2
    uint8_t bit_resolution;  // 16
    uint8_t factor;          // D = sample_rate / 8000 (1, 2, 4, 6)
} audio_stream_status_t;

typedef struct {
    audio_stream_status_t mic;
    audio_stream_status_t spk;
} audio_headset_status_t;

// Init USB Host lib and UAC class driver, spawn tasks per ARCHITECTURE 6.2
esp_err_t audio_io_init(void);

// Read mic samples at the headset rate and channels.
// samples_count is the total number of int16 samples (channels * samples_per_channel).
// Blocks until all samples are read or timeout expires.
esp_err_t audio_mic_read(int16_t *buf, size_t samples_count, uint32_t timeout_ms);

// Write earphone samples at the headset rate and channels.
// samples_count is the total number of int16 samples (channels * samples_per_channel).
// Blocks when the ring buffer is full, providing the isochronous playback clock.
esp_err_t audio_spk_write(const int16_t *buf, size_t samples_count, uint32_t timeout_ms);

// Status queries
bool audio_mic_is_connected(void);
bool audio_spk_is_connected(void);
void audio_get_rates(uint32_t *r_in, uint32_t *r_out, uint8_t *d_in, uint8_t *d_out);
void audio_get_status(audio_headset_status_t *status);

// Set speaker volume (0..100 normalized)
esp_err_t audio_spk_set_volume(uint8_t volume);

// Headset Button / PTT integration
typedef enum {
    HEADSET_BTN_RELEASE = 0,
    HEADSET_BTN_TALK    = 1,
    HEADSET_BTN_VOL_UP  = 2,
    HEADSET_BTN_VOL_DN  = 3,
} headset_btn_t;

typedef void (*audio_headset_btn_cb_t)(headset_btn_t btn);
void audio_register_headset_btn_callback(audio_headset_btn_cb_t cb);

typedef void (*audio_btn_callback_t)(bool pressed);
void audio_register_btn_callback(audio_btn_callback_t cb);
bool audio_get_headset_btn_pressed(void);

// Print full headset info (used by 'headset' console command)
void audio_headset_print_info(void);
