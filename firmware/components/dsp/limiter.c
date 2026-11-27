#include "dsp.h"

#define LIMITER_THRESHOLD 23196   // -3 dBFS in int16

void limiter_init(limiter_t *s)
{
    s->gain_q15 = 32768;
}

void limiter_reset(limiter_t *s)
{
    s->gain_q15 = 32768;
}

void limiter_process(limiter_t *s, int16_t *buf, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int32_t val = buf[i];
        int32_t abs_val = (val < 0) ? -val : val;

        // Peak after current gain
        int32_t peak = (int32_t)(((int64_t)abs_val * s->gain_q15) >> 15);

        if (peak > LIMITER_THRESHOLD && abs_val > 0) {
            // Fast attack: immediately drop gain to prevent clipping
            int32_t target_gain = (int32_t)(((int64_t)LIMITER_THRESHOLD * 32768) / abs_val);
            if (target_gain < s->gain_q15) {
                s->gain_q15 = target_gain;
            }
        } else if (s->gain_q15 < 32768) {
            // Slow release: ~100 ms release time (800 samples at 8 kHz)
            int32_t delta = (32768 - s->gain_q15) / 800;
            if (delta == 0) delta = 1;
            s->gain_q15 += delta;
            if (s->gain_q15 > 32768) s->gain_q15 = 32768;
        }

        // Apply gain
        int32_t out = (int32_t)(((int64_t)val * s->gain_q15) >> 15);

        // Saturate to int16
        if (out > 32767) out = 32767;
        else if (out < -32768) out = -32768;

        buf[i] = (int16_t)out;
    }
}
