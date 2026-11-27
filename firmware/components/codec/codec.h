// Pure C (no ESP-IDF headers). Codec vtable so Opus can be added later (ARCHITECTURE 5.4).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define CODEC_FRAME_SAMPLES 320
#define CODEC_ADPCM_NIBBLE_BYTES 160
#define CODEC_ADPCM_PAYLOAD_BYTES 164   // 4-byte state header + 160 data

typedef struct codec_vtable {
    uint8_t codec_id;
    // Returns bytes written to out (0 on error). pcm: 320 int16.
    size_t (*encode)(const int16_t *pcm, size_t n_samples, uint8_t *out, size_t out_cap);
    // Returns samples written (0 on error). in: packet payload.
    size_t (*decode)(const uint8_t *in, size_t in_len, int16_t *pcm, size_t pcm_cap);
} codec_vtable_t;

extern const codec_vtable_t codec_adpcm;

void adpcm_reset(void);
size_t adpcm_encode(const int16_t *pcm, size_t n_samples, uint8_t *out, size_t out_cap);
size_t adpcm_decode(const uint8_t *in, size_t in_len, int16_t *pcm, size_t pcm_cap);
