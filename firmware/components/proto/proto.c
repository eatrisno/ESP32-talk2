#include "proto.h"
#include <string.h>

proto_status_t proto_parse_hdr(const uint8_t *buf, size_t len, proto_hdr_t *out)
{
    if (!buf || len < sizeof(proto_hdr_t)) return PROTO_ERR_SHORT;
    proto_hdr_t h;
    memcpy(&h, buf, sizeof h);
    if (h.magic != PROTO_MAGIC) return PROTO_ERR_MAGIC;
    if (h.version != PROTO_VERSION) return PROTO_ERR_VERSION;
    if (h.payload_len != len - sizeof h) return PROTO_ERR_LEN;
    if (h.type != PKT_VOICE && h.type != PKT_VOICE_END &&
        h.type != PKT_PING && h.type != PKT_PONG && h.type != PKT_TEST_BURST) return PROTO_ERR_TYPE;
    if (out) *out = h;
    return PROTO_OK;
}

size_t proto_fill_hdr(proto_hdr_t *h, uint8_t type, uint8_t flags, uint16_t group_id,
                      uint8_t session, uint16_t seq, uint8_t codec_id, uint8_t payload_len)
{
    h->magic = PROTO_MAGIC;
    h->version = PROTO_VERSION;
    h->type = type;
    h->flags = flags;
    h->group_id = group_id;
    h->session = session;
    h->hops = 0;
    h->seq = seq;
    h->codec_id = codec_id;
    h->payload_len = payload_len;
    return sizeof *h;
}

proto_status_t proto_check_payload(uint8_t type, uint8_t codec_id, uint8_t payload_len)
{
    switch (type) {
    case PKT_VOICE:
        if (codec_id != CODEC_ID_ADPCM_8K) return PROTO_ERR_CODEC;
        return payload_len == sizeof(proto_voice_adpcm_t) ? PROTO_OK : PROTO_ERR_PAYLOAD;
    case PKT_VOICE_END:  return payload_len == sizeof(proto_voice_end_t) ? PROTO_OK : PROTO_ERR_PAYLOAD;
    case PKT_PING:       return payload_len == sizeof(proto_ping_t) ? PROTO_OK : PROTO_ERR_PAYLOAD;
    case PKT_PONG:       return payload_len == sizeof(proto_pong_t) ? PROTO_OK : PROTO_ERR_PAYLOAD;
    case PKT_TEST_BURST: return PROTO_OK;
    default:             return PROTO_ERR_TYPE;
    }
}

size_t proto_build(uint8_t *buf, size_t cap, proto_hdr_t *h, const void *payload, size_t plen)
{
    size_t total = sizeof *h + plen;
    if (!buf || !h || total > cap || total > PROTO_MAX_LEN || plen > 255) return 0;
    h->payload_len = (uint8_t)plen;
    memcpy(buf, h, sizeof *h);
    if (plen) memcpy(buf + sizeof *h, payload, plen);
    return total;
}
