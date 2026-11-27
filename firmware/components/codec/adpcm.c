// Pure C (no ESP-IDF headers). IMA-ADPCM codec per ARCHITECTURE section 5.4.
#include "codec.h"
#include <string.h>

static const int16_t s_step_table[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static const int8_t s_index_table[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

// Running encoder state across frames during an active transmission
static int16_t s_enc_valprev = 0;
static int8_t  s_enc_index = 0;

void adpcm_reset(void)
{
    s_enc_valprev = 0;
    s_enc_index = 0;
}

static inline int16_t clamp_i16(int32_t val)
{
    if (val > 32767) return 32767;
    if (val < -32768) return -32768;
    return (int16_t)val;
}

static inline uint8_t encode_sample(int16_t sample, int16_t *valprev, int8_t *index)
{
    int32_t diff = sample - *valprev;
    uint8_t delta = 0;
    int16_t step = s_step_table[*index];
    int32_t vpdiff = step >> 3;

    if (diff < 0) {
        delta |= 8;
        diff = -diff;
    }
    if (diff >= step) {
        delta |= 4;
        diff -= step;
        vpdiff += step;
    }
    step >>= 1;
    if (diff >= step) {
        delta |= 2;
        diff -= step;
        vpdiff += step;
    }
    step >>= 1;
    if (diff >= step) {
        delta |= 1;
        vpdiff += step;
    }

    if (delta & 8) {
        *valprev = clamp_i16((int32_t)*valprev - vpdiff);
    } else {
        *valprev = clamp_i16((int32_t)*valprev + vpdiff);
    }

    int8_t idx = *index + s_index_table[delta];
    if (idx < 0) idx = 0;
    else if (idx > 88) idx = 88;
    *index = idx;

    return delta;
}

static inline int16_t decode_sample(uint8_t delta, int16_t *valprev, int8_t *index)
{
    int16_t step = s_step_table[*index];
    int32_t vpdiff = step >> 3;

    if (delta & 4) vpdiff += step;
    if (delta & 2) vpdiff += (step >> 1);
    if (delta & 1) vpdiff += (step >> 2);

    if (delta & 8) {
        *valprev = clamp_i16((int32_t)*valprev - vpdiff);
    } else {
        *valprev = clamp_i16((int32_t)*valprev + vpdiff);
    }

    int8_t idx = *index + s_index_table[delta & 0x0F];
    if (idx < 0) idx = 0;
    else if (idx > 88) idx = 88;
    *index = idx;

    return *valprev;
}

size_t adpcm_encode(const int16_t *pcm, size_t n_samples, uint8_t *out, size_t out_cap)
{
    if (!pcm || !out || n_samples != CODEC_FRAME_SAMPLES || out_cap < CODEC_ADPCM_PAYLOAD_BYTES) {
        return 0;
    }

    // Header: 4 bytes (valprev int16 little-endian, index uint8, reserved uint8)
    // Saved at the start of the frame so decoder can independently decode this frame.
    out[0] = (uint8_t)(s_enc_valprev & 0xFF);
    out[1] = (uint8_t)((s_enc_valprev >> 8) & 0xFF);
    out[2] = (uint8_t)s_enc_index;
    out[3] = 0;

    uint8_t *data = out + 4;
    for (size_t i = 0; i < n_samples; i += 2) {
        uint8_t d0 = encode_sample(pcm[i], &s_enc_valprev, &s_enc_index);
        uint8_t d1 = encode_sample(pcm[i + 1], &s_enc_valprev, &s_enc_index);
        data[i / 2] = (uint8_t)(d0 | (d1 << 4));
    }

    return CODEC_ADPCM_PAYLOAD_BYTES;
}

size_t adpcm_decode(const uint8_t *in, size_t in_len, int16_t *pcm, size_t pcm_cap)
{
    if (!in || !pcm || in_len < CODEC_ADPCM_PAYLOAD_BYTES || pcm_cap < CODEC_FRAME_SAMPLES) {
        return 0;
    }

    int16_t valprev = (int16_t)(in[0] | (in[1] << 8));
    int8_t index = (int8_t)in[2];
    if (index < 0) index = 0;
    else if (index > 88) index = 88;

    const uint8_t *data = in + 4;
    for (size_t i = 0; i < CODEC_FRAME_SAMPLES; i += 2) {
        uint8_t byte = data[i / 2];
        pcm[i] = decode_sample(byte & 0x0F, &valprev, &index);
        pcm[i + 1] = decode_sample((byte >> 4) & 0x0F, &valprev, &index);
    }

    return CODEC_FRAME_SAMPLES;
}

const codec_vtable_t codec_adpcm = {
    .codec_id = 0,
    .encode = adpcm_encode,
    .decode = adpcm_decode,
};
