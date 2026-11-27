#include "dsp.h"
#include <string.h>

void decim_init(decim_t *s, uint8_t factor)
{
    memset(s, 0, sizeof(*s));
    s->factor = factor;
    s->phase = 0;
    if (factor == 2) {
        s->num_taps = FIR_TAPS_D2;
        s->coeffs = FIR_COEFFS_D2;
    } else if (factor == 4) {
        s->num_taps = FIR_TAPS_D4;
        s->coeffs = FIR_COEFFS_D4;
    } else if (factor == 6) {
        s->num_taps = FIR_TAPS_D6;
        s->coeffs = FIR_COEFFS_D6;
    } else {
        s->factor = 1;
        s->num_taps = 0;
        s->coeffs = NULL;
    }
}

void decim_reset(decim_t *s)
{
    s->phase = 0;
    memset(s->hist, 0, sizeof(s->hist));
}

size_t decim_process(decim_t *s, const int16_t *in, size_t n_in, int16_t *out)
{
    if (s->factor <= 1 || !s->coeffs || s->num_taps == 0) {
        memcpy(out, in, n_in * sizeof(int16_t));
        return n_in;
    }

    size_t out_count = 0;
    const uint8_t taps = s->num_taps;
    const uint8_t factor = s->factor;
    const int16_t *coeffs = s->coeffs;

    for (size_t i = 0; i < n_in; i++) {
        memmove(&s->hist[1], &s->hist[0], (taps - 1) * sizeof(int16_t));
        s->hist[0] = in[i];

        s->phase++;
        if (s->phase >= factor) {
            s->phase = 0;
            int64_t acc = 0;
            for (uint8_t t = 0; t < taps; t++) {
                acc += (int32_t)s->hist[t] * coeffs[t];
            }
            int32_t val = (int32_t)((acc + 16384) >> 15);
            if (val > 32767) val = 32767;
            else if (val < -32768) val = -32768;
            out[out_count++] = (int16_t)val;
        }
    }

    return out_count;
}

void interp_init(interp_t *s, uint8_t factor)
{
    memset(s, 0, sizeof(*s));
    s->factor = factor;
    if (factor == 2) {
        s->num_taps = FIR_TAPS_D2;
        s->coeffs = FIR_COEFFS_D2;
    } else if (factor == 4) {
        s->num_taps = FIR_TAPS_D4;
        s->coeffs = FIR_COEFFS_D4;
    } else if (factor == 6) {
        s->num_taps = FIR_TAPS_D6;
        s->coeffs = FIR_COEFFS_D6;
    } else {
        s->factor = 1;
        s->num_taps = 0;
        s->coeffs = NULL;
    }
}

void interp_reset(interp_t *s)
{
    memset(s->hist, 0, sizeof(s->hist));
}

size_t interp_process(interp_t *s, const int16_t *in, size_t n_in, int16_t *out)
{
    if (s->factor <= 1 || !s->coeffs || s->num_taps == 0) {
        memcpy(out, in, n_in * sizeof(int16_t));
        return n_in;
    }

    size_t out_count = 0;
    const uint8_t taps = s->num_taps;
    const uint8_t factor = s->factor;
    const int16_t *coeffs = s->coeffs;
    const uint8_t hist_len = (taps + factor - 1) / factor;

    for (size_t i = 0; i < n_in; i++) {
        memmove(&s->hist[1], &s->hist[0], (hist_len - 1) * sizeof(int16_t));
        s->hist[0] = in[i];

        for (uint8_t p = 0; p < factor; p++) {
            int64_t acc = 0;
            for (uint8_t j = 0; j < hist_len; j++) {
                uint8_t k = j * factor + p;
                if (k < taps) {
                    acc += (int32_t)s->hist[j] * coeffs[k] * factor;
                }
            }
            int32_t val = (int32_t)((acc + 16384) >> 15);
            if (val > 32767) val = 32767;
            else if (val < -32768) val = -32768;
            out[out_count++] = (int16_t)val;
        }
    }

    return out_count;
}
