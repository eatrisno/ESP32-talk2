// Pure C (no ESP-IDF headers). Capture chain per ARCHITECTURE 5.2, tones per 5.6.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "fir_coeffs.h"

// DC-blocking high-pass: y[n] = x[n] - x[n-1] + alpha * y[n-1]
typedef struct {
    int32_t x1;
    int32_t y1;
    int32_t alpha_q15;
} dcblock_t;

void dcblock_init(dcblock_t *s, uint32_t rate_hz);
void dcblock_reset(dcblock_t *s);
int32_t dcblock_process(dcblock_t *s, int32_t x);

// FIR low-pass + decimate by D (D in {1, 2, 4, 6})
typedef struct {
    uint8_t factor;
    uint8_t num_taps;
    uint8_t phase;
    int16_t hist[FIR_MAX_TAPS];
    const int16_t *coeffs;
} decim_t;

void decim_init(decim_t *s, uint8_t factor);
void decim_reset(decim_t *s);
// Consumes n_in int16 samples, writes (n_in / factor) outputs; returns outputs written.
size_t decim_process(decim_t *s, const int16_t *in, size_t n_in, int16_t *out);

// FIR low-pass + interpolate by D (D in {1, 2, 4, 6})
typedef struct {
    uint8_t factor;
    uint8_t num_taps;
    int16_t hist[FIR_MAX_TAPS / 2 + 4]; // 8 kHz input sample history
    const int16_t *coeffs;
} interp_t;

void interp_init(interp_t *s, uint8_t factor);
void interp_reset(interp_t *s);
// Consumes n_in 8 kHz samples, writes (n_in * factor) outputs; returns outputs written.
size_t interp_process(interp_t *s, const int16_t *in, size_t n_in, int16_t *out);

// Soft limiter
typedef struct {
    int32_t gain_q15;
} limiter_t;

void limiter_init(limiter_t *s);
void limiter_reset(limiter_t *s);
void limiter_process(limiter_t *s, int16_t *buf, size_t n);

// Sine tone generator (phase accumulator)
typedef struct {
    uint32_t phase;
    uint32_t step;
} tone_gen_t;

void tone_init(tone_gen_t *t, uint32_t freq_hz, uint32_t rate_hz);
void tone_generate(tone_gen_t *t, int16_t *out, size_t n, int16_t amplitude);

// Volume table: 11 steps (0..10), ~3 dB apart, Q14 multiplier
extern const int16_t AUDIO_VOLUME_LUT_Q14[11];
void audio_apply_volume(int16_t *buf, size_t n, uint8_t vol_step);
