#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "proto.h"

int main(void)
{
    assert(sizeof(proto_hdr_t) == 12);
    assert(sizeof(proto_voice_adpcm_t) == 164);
    assert(sizeof(proto_voice_end_t) == 2);
    assert(sizeof(proto_ping_t) == 6);
    assert(sizeof(proto_pong_t) == 8);
    assert(PROTO_MAGIC == 0x57);
    assert(PROTO_VERSION == 1);
    assert(sizeof(proto_hdr_t) + sizeof(proto_voice_adpcm_t) == 176);

    // header round trip + validation
    uint8_t buf[12 + 2];
    proto_hdr_t h;
    proto_fill_hdr(&h, PKT_VOICE_END, 0, 0x5701, 3, 7, CODEC_ID_NONE, 2);
    memcpy(buf, &h, sizeof h);
    buf[12] = 5; buf[13] = 0;
    proto_hdr_t p;
    assert(proto_parse_hdr(buf, sizeof buf, &p) == PROTO_OK);
    assert(p.group_id == 0x5701 && p.seq == 7 && p.session == 3);
    assert(proto_parse_hdr(buf, 11, &p) == PROTO_ERR_SHORT);
    assert(proto_parse_hdr(buf, 13, &p) == PROTO_ERR_LEN);
    buf[0] = 0; assert(proto_parse_hdr(buf, sizeof buf, &p) == PROTO_ERR_MAGIC);
    buf[0] = PROTO_MAGIC; buf[1] = 2; assert(proto_parse_hdr(buf, sizeof buf, &p) == PROTO_ERR_VERSION);

    // type-specific payload checks
    assert(proto_check_payload(PKT_VOICE, CODEC_ID_ADPCM_8K, 164) == PROTO_OK);
    assert(proto_check_payload(PKT_VOICE, CODEC_ID_ADPCM_8K, 163) == PROTO_ERR_PAYLOAD);
    assert(proto_check_payload(PKT_VOICE, CODEC_ID_OPUS_8K, 40) == PROTO_ERR_CODEC);
    assert(proto_check_payload(PKT_VOICE_END, CODEC_ID_NONE, 2) == PROTO_OK);
    assert(proto_check_payload(PKT_PING, CODEC_ID_NONE, 6) == PROTO_OK);
    assert(proto_check_payload(PKT_PING, CODEC_ID_NONE, 7) == PROTO_ERR_PAYLOAD);
    assert(proto_check_payload(PKT_PONG, CODEC_ID_NONE, 8) == PROTO_OK);
    assert(proto_check_payload(PKT_TEST_BURST, CODEC_ID_NONE, 164) == PROTO_OK);
    assert(proto_check_payload(0x77, CODEC_ID_NONE, 0) == PROTO_ERR_TYPE);

    // build + parse round trip (PING), little-endian layout
    uint8_t pkt[PROTO_MAX_LEN];
    proto_ping_t ping = { .t_ms = 0x11223344, .tx_power_qdbm = 80, .rate = 0 };
    proto_hdr_t ph;
    proto_fill_hdr(&ph, PKT_PING, 0, 0x5701, 9, 0x0102, CODEC_ID_NONE, 0);
    size_t n = proto_build(pkt, sizeof pkt, &ph, &ping, sizeof ping);
    assert(n == 18);
    assert(pkt[4] == 0x01 && pkt[5] == 0x57);          // group LE
    assert(pkt[8] == 0x02 && pkt[9] == 0x01);          // seq LE
    assert(pkt[11] == 6);                               // payload_len
    assert(pkt[12] == 0x44 && pkt[15] == 0x11);         // t_ms LE
    assert(proto_parse_hdr(pkt, n, &p) == PROTO_OK && p.type == PKT_PING);
    assert(proto_check_payload(p.type, p.codec_id, p.payload_len) == PROTO_OK);

    // build limits
    uint8_t big[240] = {0};
    assert(proto_build(pkt, sizeof pkt, &ph, big, 238) == 250);
    assert(proto_build(pkt, sizeof pkt, &ph, big, 239) == 0);   // > 250 bytes
    assert(proto_build(pkt, 20, &ph, big, 9) == 0);             // > cap

    // VOICE frame is exactly 176 bytes
    proto_voice_adpcm_t v = {0};
    proto_fill_hdr(&ph, PKT_VOICE, 0, 0x5701, 1, 0, CODEC_ID_ADPCM_8K, 0);
    assert(proto_build(pkt, sizeof pkt, &ph, &v, sizeof v) == 176);

    // unknown type rejected by parser
    proto_fill_hdr(&ph, 0x77, 0, 0x5701, 1, 0, CODEC_ID_NONE, 0);
    n = proto_build(pkt, sizeof pkt, &ph, NULL, 0);
    assert(proto_parse_hdr(pkt, n, &p) == PROTO_ERR_TYPE);

    puts("test_proto OK");
    return 0;
}
