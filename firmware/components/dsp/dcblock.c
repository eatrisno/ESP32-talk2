#include "dsp.h"

void dcblock_init(dcblock_t *s, uint32_t rate_hz)
{
    s->x1 = 0;
    s->y1 = 0;
    if (rate_hz == 0) rate_hz = 16000;
    // alpha = 1.0 - (2 * pi * fc / fs) for fc = 100 Hz
    // 32768 * 2 * pi * 100 = 20588741
    int32_t sub = (int32_t)(20588741ULL / rate_hz);
    s->alpha_q15 = 32768 - sub;
    if (s->alpha_q15 < 0) s->alpha_q15 = 0;
    if (s->alpha_q15 > 32767) s->alpha_q15 = 32767;
}

void dcblock_reset(dcblock_t *s)
{
    s->x1 = 0;
    s->y1 = 0;
}

int32_t dcblock_process(dcblock_t *s, int32_t x)
{
    // y[n] = x[n] - x[n-1] + alpha * y[n-1]
    int64_t prod = (int64_t)s->y1 * s->alpha_q15;
    int32_t term = (int32_t)(prod >> 15);
    if (prod < 0 && (prod & 0x7FFF)) {
        term++; // Truncate toward zero to avoid negative limit cycles
    }
    int32_t y = (x - s->x1) + term;
    s->x1 = x;
    s->y1 = y;
    return y;
}
