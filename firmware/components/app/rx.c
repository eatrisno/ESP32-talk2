// rx_task: validate + filter + dispatch (ARCHITECTURE 4.5, PROTOCOL 1 validation order).
#include "app.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "settings.h"

static rx_stats_t s_rx;

void rx_get_stats(rx_stats_t *out) { *out = s_rx; }
void rx_stats_reset(void) { memset(&s_rx, 0, sizeof s_rx); }

void rx_task(void *arg)
{
    (void)arg;
    QueueHandle_t q = (QueueHandle_t)radio_rx_queue();
    uint8_t own[6];
    radio_get_mac(own);
    radio_rx_t m;

    for (;;) {
        if (xQueueReceive(q, &m, portMAX_DELAY) != pdTRUE) continue;

        proto_hdr_t h;
        switch (proto_parse_hdr(m.data, m.len, &h)) {
        case PROTO_OK:          break;
        case PROTO_ERR_SHORT:   s_rx.bad_short++;   continue;
        case PROTO_ERR_MAGIC:   s_rx.bad_magic++;   continue;
        case PROTO_ERR_VERSION: s_rx.bad_version++; continue;
        case PROTO_ERR_LEN:     s_rx.bad_len++;     continue;
        default:                s_rx.bad_type++;    continue;
        }
        if (memcmp(m.src, own, 6) == 0) { s_rx.own++; continue; }
        if (h.group_id != settings_group(settings_get())) { s_rx.other_group++; continue; }
        proto_status_t ps = proto_check_payload(h.type, h.codec_id, h.payload_len);
        if (ps == PROTO_ERR_CODEC) { s_rx.bad_codec++; continue; }
        if (ps != PROTO_OK)        { s_rx.bad_payload++; continue; }
        s_rx.ok++;

        const uint8_t *pl = m.data + sizeof(proto_hdr_t);
        switch (h.type) {
        case PKT_PING: {
            proto_ping_t p; memcpy(&p, pl, sizeof p);
            s_rx.ping++;
            rangetest_on_ping(&m, &h, &p);
            break;
        }
        case PKT_PONG: {
            proto_pong_t p; memcpy(&p, pl, sizeof p);
            s_rx.pong++;
            rangetest_on_pong(&m, &h, &p);
            break;
        }
        case PKT_TEST_BURST: s_rx.burst++; rangetest_on_burst(&m, &h); break;
        case PKT_VOICE:
            s_rx.voice++;
            app_on_rx_voice(m.src, h.session, h.seq, pl, h.payload_len);
            break;
        case PKT_VOICE_END:
            s_rx.voice_end++;
            app_on_rx_voice_end(m.src, h.session);
            break;
        default: break;
        }
    }
}
