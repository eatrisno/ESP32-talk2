#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "codec.h"

static void test_adpcm_sine_snr(void)
{
    adpcm_reset();

    int16_t frame1[CODEC_FRAME_SAMPLES];
    int16_t frame2[CODEC_FRAME_SAMPLES];
    uint8_t enc1[CODEC_ADPCM_PAYLOAD_BYTES];
    uint8_t enc2[CODEC_ADPCM_PAYLOAD_BYTES];
    int16_t dec2[CODEC_FRAME_SAMPLES];

    // Generate 1 kHz sine @ 8 kHz sample rate across 2 frames (640 samples)
    for (int i = 0; i < CODEC_FRAME_SAMPLES; i++) {
        frame1[i] = (int16_t)(20000.0 * sin(2.0 * M_PI * 1000.0 * i / 8000.0));
        frame2[i] = (int16_t)(20000.0 * sin(2.0 * M_PI * 1000.0 * (i + CODEC_FRAME_SAMPLES) / 8000.0));
    }

    size_t enc_bytes1 = adpcm_encode(frame1, CODEC_FRAME_SAMPLES, enc1, sizeof(enc1));
    assert(enc_bytes1 == CODEC_ADPCM_PAYLOAD_BYTES);

    size_t enc_bytes2 = adpcm_encode(frame2, CODEC_FRAME_SAMPLES, enc2, sizeof(enc2));
    assert(enc_bytes2 == CODEC_ADPCM_PAYLOAD_BYTES);

    // Decode frame 2 (tracking state)
    size_t dec_samples2 = adpcm_decode(enc2, enc_bytes2, dec2, CODEC_FRAME_SAMPLES);
    assert(dec_samples2 == CODEC_FRAME_SAMPLES);

    // Calculate SNR on frame 2 (steady state)
    double signal_pwr = 0.0;
    double noise_pwr = 0.0;
    for (int i = 0; i < CODEC_FRAME_SAMPLES; i++) {
        double s = frame2[i];
        double n = frame2[i] - dec2[i];
        signal_pwr += s * s;
        noise_pwr += n * n;
    }

    double snr_db = 10.0 * log10(signal_pwr / (noise_pwr + 1e-9));
    printf("ADPCM 1 kHz sine SNR (frame 2): %.2f dB\n", snr_db);
    assert(snr_db > 20.0);
}

static void test_adpcm_independent_frames(void)
{
    adpcm_reset();

    int16_t frame1[CODEC_FRAME_SAMPLES];
    int16_t frame2[CODEC_FRAME_SAMPLES];
    uint8_t enc1[CODEC_ADPCM_PAYLOAD_BYTES];
    uint8_t enc2[CODEC_ADPCM_PAYLOAD_BYTES];
    int16_t dec2_direct[CODEC_FRAME_SAMPLES];
    int16_t dec2_after1[CODEC_FRAME_SAMPLES];

    for (int i = 0; i < CODEC_FRAME_SAMPLES; i++) {
        frame1[i] = (int16_t)(15000.0 * sin(2.0 * M_PI * 400.0 * i / 8000.0));
        frame2[i] = (int16_t)(15000.0 * sin(2.0 * M_PI * 800.0 * (i + CODEC_FRAME_SAMPLES) / 8000.0));
    }

    adpcm_encode(frame1, CODEC_FRAME_SAMPLES, enc1, sizeof(enc1));
    adpcm_encode(frame2, CODEC_FRAME_SAMPLES, enc2, sizeof(enc2));

    // Decode frame 2 directly without decoding frame 1 first
    adpcm_decode(enc2, sizeof(enc2), dec2_direct, CODEC_FRAME_SAMPLES);

    // Decode frame 1, then frame 2
    int16_t dec1[CODEC_FRAME_SAMPLES];
    adpcm_decode(enc1, sizeof(enc1), dec1, CODEC_FRAME_SAMPLES);
    adpcm_decode(enc2, sizeof(enc2), dec2_after1, CODEC_FRAME_SAMPLES);

    // Frame 2 decoded samples must be 100% identical regardless of prior frame loss!
    for (int i = 0; i < CODEC_FRAME_SAMPLES; i++) {
        assert(dec2_direct[i] == dec2_after1[i]);
    }
}

int main(void)
{
    test_adpcm_sine_snr();
    test_adpcm_independent_frames();
    puts("test_adpcm OK");
    return 0;
}
