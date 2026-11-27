#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "dsp.h"

#define PI 3.14159265358979323846

static void test_dc_block(void)
{
    dcblock_t dc;
    dcblock_init(&dc, 16000);

    // Feed constant DC offset 8000 for 1000 samples
    int32_t out = 0;
    for (int i = 0; i < 1000; i++) {
        out = dcblock_process(&dc, 8000);
    }
    // Steady-state should be very close to 0
    assert(abs(out) < 10);

    // AC signal with DC offset: DC offset should be removed
    dcblock_reset(&dc);
    for (int i = 0; i < 2000; i++) {
        int32_t ac = (int32_t)(4000.0 * sin(2.0 * PI * 1000.0 * i / 16000.0));
        out = dcblock_process(&dc, ac + 8000);
    }
    // After 2000 samples, mean over one 1 kHz cycle (16 samples) should be near 0
    int64_t sum = 0;
    for (int i = 0; i < 16; i++) {
        int32_t ac = (int32_t)(4000.0 * sin(2.0 * PI * 1000.0 * i / 16000.0));
        sum += dcblock_process(&dc, ac + 8000);
    }
    assert(abs((int)(sum / 16)) < 15);
    puts("  PASS: dcblock (DC removed)");
}

static void test_decimate_interpolate_1khz(void)
{
    uint8_t factors[] = { 2, 4, 6 };
    uint32_t rates[] = { 16000, 32000, 48000 };

    for (int f = 0; f < 3; f++) {
        uint8_t D = factors[f];
        uint32_t fs = rates[f];

        decim_t dec;
        interp_t interp;
        decim_init(&dec, D);
        interp_init(&interp, D);

        size_t n_in = 3000;
        int16_t *in = malloc(n_in * sizeof(int16_t));
        int16_t *dec_out = malloc((n_in / D + 10) * sizeof(int16_t));
        int16_t *interp_out = malloc(n_in * 2 * sizeof(int16_t));

        for (size_t i = 0; i < n_in; i++) {
            in[i] = (int16_t)(10000.0 * sin(2.0 * PI * 1000.0 * i / fs));
        }

        size_t n_dec = decim_process(&dec, in, n_in, dec_out);
        assert(n_dec == n_in / D);

        size_t n_interp = interp_process(&interp, dec_out, n_dec, interp_out);
        assert(n_interp == n_dec * D);

        // Measure amplitude in steady state (skip initial filter warm-up)
        int16_t max_in = 0;
        int16_t max_out = 0;
        for (size_t i = 500; i < n_in - 500; i++) {
            if (abs(in[i]) > max_in) max_in = abs(in[i]);
            if (abs(interp_out[i]) > max_out) max_out = abs(interp_out[i]);
        }

        double diff_db = 20.0 * log10((double)max_out / (double)max_in);
        // Must pass through within ±1 dB
        assert(fabs(diff_db) < 1.0);

        free(in);
        free(dec_out);
        free(interp_out);
    }
    puts("  PASS: 1 kHz passes (+/- 1 dB) through decimate->interpolate at D={2,4,6}");
}

static void test_decimate_5khz_attenuation(void)
{
    uint8_t factors[] = { 2, 4, 6 };
    uint32_t rates[] = { 16000, 32000, 48000 };

    for (int f = 0; f < 3; f++) {
        uint8_t D = factors[f];
        uint32_t fs = rates[f];

        decim_t dec;
        decim_init(&dec, D);

        size_t n_in = 3000;
        int16_t *in = malloc(n_in * sizeof(int16_t));
        int16_t *dec_out = malloc((n_in / D + 10) * sizeof(int16_t));

        // 5 kHz sine wave at input amplitude 10000
        for (size_t i = 0; i < n_in; i++) {
            in[i] = (int16_t)(10000.0 * sin(2.0 * PI * 5000.0 * i / fs));
        }

        size_t n_dec = decim_process(&dec, in, n_in, dec_out);
        assert(n_dec == n_in / D);

        // Find max in steady state
        int16_t max_out = 0;
        for (size_t i = 200; i < n_dec - 50; i++) {
            if (abs(dec_out[i]) > max_out) max_out = abs(dec_out[i]);
        }

        double atten_db = 20.0 * log10((double)max_out / 10000.0);
        // Acceptance requirement: 5 kHz input attenuated > 30 dB after decimation
        assert(atten_db < -30.0);

        free(in);
        free(dec_out);
    }
    puts("  PASS: 5 kHz attenuated > 30 dB after decimation at D={2,4,6}");
}

static void test_limiter(void)
{
    limiter_t lim;
    limiter_init(&lim);

    int16_t buf[1000];
    // Feed huge values that would otherwise clip
    for (int i = 0; i < 1000; i++) {
        buf[i] = (i % 2 == 0) ? 32000 : -32000;
    }

    limiter_process(&lim, buf, 1000);

    // Verify: limiter never exceeds int16 range, and steady state peak <= 23500
    for (int i = 0; i < 1000; i++) {
        assert(buf[i] >= -32768 && buf[i] <= 32767);
        if (i > 100) {
            assert(abs(buf[i]) <= 23500);
        }
    }
    puts("  PASS: limiter never exceeds int16 and clamps peaks");
}

static void test_tones_volume(void)
{
    tone_gen_t gen;
    tone_init(&gen, 1000, 8000);

    int16_t buf[320];
    tone_generate(&gen, buf, 320, 10000);

    int16_t peak = 0;
    for (int i = 0; i < 320; i++) {
        if (abs(buf[i]) > peak) peak = abs(buf[i]);
    }
    assert(peak > 9900 && peak <= 10000);

    // Test volume scaling
    int16_t vbuf[320];
    memcpy(vbuf, buf, sizeof(buf));
    audio_apply_volume(vbuf, 320, 0); // Mute
    for (int i = 0; i < 320; i++) {
        assert(vbuf[i] == 0);
    }

    memcpy(vbuf, buf, sizeof(buf));
    audio_apply_volume(vbuf, 320, 10); // Unity
    for (int i = 0; i < 320; i++) {
        assert(vbuf[i] == buf[i]);
    }

    puts("  PASS: tone generation and volume LUT");
}

int main(void)
{
    puts("--- Running DSP Host Tests ---");
    test_dc_block();
    test_decimate_interpolate_1khz();
    test_decimate_5khz_attenuation();
    test_limiter();
    test_tones_volume();
    puts("--- All DSP Host Tests Passed! ---");
    return 0;
}
