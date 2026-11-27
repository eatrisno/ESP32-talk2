// Pure C (no ESP-IDF headers). Byte-exact per docs/PROTOCOL.md. Little-endian, packed.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define PROTO_MAGIC       0x57
#define PROTO_VERSION     1
#define PROTO_MAX_LEN     250

#define PKT_VOICE         0x01
#define PKT_VOICE_END     0x02
#define PKT_PING          0x10
#define PKT_PONG          0x11
#define PKT_TEST_BURST    0x12   // throughput test (console txcw); payload = any bytes

#define PROTO_FLAG_ENCRYPTED  0x01
#define PROTO_FLAG_REPEAT     0x02
#define PROTO_FLAG_LOW_BATT   0x04

#define CODEC_ID_ADPCM_8K   0
#define CODEC_ID_OPUS_8K    1
#define CODEC_ID_OPUS_16K   2
#define CODEC_ID_NONE       0xFF

#define PROTO_ADPCM_DATA_BYTES 160

typedef struct __attribute__((packed)) {
    uint8_t  magic;
    uint8_t  version;
    uint8_t  type;
    uint8_t  flags;
    uint16_t group_id;
    uint8_t  session;
    uint8_t  hops;
    uint16_t seq;
    uint8_t  codec_id;
    uint8_t  payload_len;
} proto_hdr_t;

typedef struct __attribute__((packed)) {
    int16_t  predictor;
    uint8_t  step_index;
    uint8_t  reserved;
    uint8_t  data[PROTO_ADPCM_DATA_BYTES];
} proto_voice_adpcm_t;

typedef struct __attribute__((packed)) {
    uint16_t frames_sent;
} proto_voice_end_t;

typedef struct __attribute__((packed)) {
    uint32_t t_ms;
    uint8_t  tx_power_qdbm;
    uint8_t  rate;
} proto_ping_t;

typedef struct __attribute__((packed)) {
    uint16_t ping_seq;
    int8_t   rssi_at_responder;
    uint8_t  responder_batt_dv;
    uint32_t responder_rx_count;
} proto_pong_t;

_Static_assert(sizeof(proto_hdr_t) == 12, "proto header must be 12 bytes");
_Static_assert(sizeof(proto_voice_adpcm_t) == 164, "ADPCM voice payload must be 164 bytes");
_Static_assert(sizeof(proto_voice_end_t) == 2, "VOICE_END payload must be 2 bytes");
_Static_assert(sizeof(proto_ping_t) == 6, "PING payload must be 6 bytes");
_Static_assert(sizeof(proto_pong_t) == 8, "PONG payload must be 8 bytes");

typedef enum {
    PROTO_OK = 0,
    PROTO_ERR_SHORT,
    PROTO_ERR_MAGIC,
    PROTO_ERR_VERSION,
    PROTO_ERR_LEN,
    PROTO_ERR_TYPE,
    PROTO_ERR_PAYLOAD,   // payload length wrong for type
    PROTO_ERR_CODEC,     // VOICE with unknown codec_id (forward-compat: ignore)
} proto_status_t;

// Validate the common header (len>=12, magic, version, payload_len==len-12, type known).
// Group / own-MAC / type-specific length checks are done by the caller (rx_task).
proto_status_t proto_parse_hdr(const uint8_t *buf, size_t len, proto_hdr_t *out);
// Type-specific payload check (after proto_parse_hdr).
proto_status_t proto_check_payload(uint8_t type, uint8_t codec_id, uint8_t payload_len);
// Write header + payload into buf. Returns total length, or 0 if it doesn't fit / too long.
// h->payload_len is overwritten with plen.
size_t proto_build(uint8_t *buf, size_t cap, proto_hdr_t *h, const void *payload, size_t plen);
// Fill a header (magic/version set). Returns sizeof(proto_hdr_t).
size_t proto_fill_hdr(proto_hdr_t *h, uint8_t type, uint8_t flags, uint16_t group_id,
                      uint8_t session, uint16_t seq, uint8_t codec_id, uint8_t payload_len);
