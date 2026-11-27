// Range test (ARCHITECTURE section 10): PING every 200 ms, any unit answers PONG.
// Initiator prints CSV: t_ms,seq,rssi_local,rssi_remote,rx_count,lost,batt_mv
// M1: no LED/tones yet (hardware arrives in M5).
#include "app.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "settings.h"


typedef enum { RT_EV_PING, RT_EV_PONG } rt_kind_t;
typedef struct {
    uint8_t  kind;
    uint8_t  src[6];
    uint8_t  session;
    uint16_t seq;
    int8_t   rssi;
    proto_pong_t pong;
} rt_ev_t;

static QueueHandle_t s_q;
static volatile bool s_active;

// initiator (owned by rangetest_task)
static uint8_t  s_session;
static uint16_t s_seq;
static uint32_t s_sent, s_pongs, s_last_rx_count;
static int32_t  s_rssi_l_sum, s_rssi_r_sum;
static int8_t   s_rssi_l_min = 0, s_rssi_r_min = 0;

// responder (owned by rangetest_task)
static uint8_t  s_resp_src[6];
static uint8_t  s_resp_session;
static uint32_t s_resp_count, s_resp_total;
static int8_t   s_resp_last_rssi;

// burst receiver (written by rx_task, read by rangetest_task)
static volatile uint32_t s_burst_rx, s_burst_lost;
static uint8_t  s_burst_session;
static uint16_t s_burst_last_seq;
static bool     s_burst_have;
static int8_t   s_burst_rssi;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

esp_err_t rangetest_init(void)
{
    s_q = xQueueCreate(16, sizeof(rt_ev_t));
    s_session = (uint8_t)esp_random();
    return s_q ? ESP_OK : ESP_ERR_NO_MEM;
}

bool rangetest_active(void) { return s_active; }

void rangetest_set_active(bool on)
{
    if (on && !s_active) {
        s_session++;
        s_seq = 0; s_sent = 0; s_pongs = 0; s_last_rx_count = 0;
        s_rssi_l_sum = 0; s_rssi_r_sum = 0; s_rssi_l_min = 0; s_rssi_r_min = 0;
        printf("# rangetest ON session %u, ping every %d ms\n", s_session, RT_PING_INTERVAL_MS);
        printf("# t_ms,seq,rssi_local,rssi_remote,rx_count,lost,batt_mv\n");
    } else if (!on && s_active) {
        rangetest_print_status();
        printf("# rangetest OFF\n");
    }
    s_active = on;
}

void rangetest_print_status(void)
{
    uint32_t rt_loss_pm = s_sent ? (uint32_t)(1000ull * (s_sent - s_pongs) / s_sent) : 0;
    // one-way A->B from responder's rx_count vs pings sent up to the last pong
    printf("# rangetest %s: session %u sent %lu pongs %lu round-trip loss %lu.%lu%%",
           s_active ? "running" : "stopped", s_session, (unsigned long)s_sent, (unsigned long)s_pongs,
           (unsigned long)(rt_loss_pm / 10), (unsigned long)(rt_loss_pm % 10));
    if (s_pongs) {
        printf(", remote rx_count %lu, rssi local avg %ld min %d, remote avg %ld min %d",
               (unsigned long)s_last_rx_count, (long)(s_rssi_l_sum / (int32_t)s_pongs), s_rssi_l_min,
               (long)(s_rssi_r_sum / (int32_t)s_pongs), s_rssi_r_min);
    }
    printf("\n# responder: answered %lu pings (current session %lu, last rssi %d)\n",
           (unsigned long)s_resp_total, (unsigned long)s_resp_count, s_resp_last_rssi);
}

static void send_ping(void)
{
    const settings_t *st = settings_get();
    proto_hdr_t h;
    proto_ping_t p = { .t_ms = now_ms(), .tx_power_qdbm = st->tx_power_qdbm, .rate = st->phy_rate };
    uint8_t buf[PROTO_MAX_LEN];
    proto_fill_hdr(&h, PKT_PING, 0, settings_group(st), s_session, s_seq, CODEC_ID_NONE, 0);
    size_t n = proto_build(buf, sizeof buf, &h, &p, sizeof p);
    radio_send(buf, n, 20);
    s_seq++;
    s_sent++;
}

static void handle_ping(const rt_ev_t *ev)
{
    if (memcmp(ev->src, s_resp_src, 6) != 0 || ev->session != s_resp_session) {
        memcpy(s_resp_src, ev->src, 6);
        s_resp_session = ev->session;
        s_resp_count = 0;
    }
    s_resp_count++;
    s_resp_total++;
    s_resp_last_rssi = ev->rssi;
    vTaskDelay(pdMS_TO_TICKS(2 + esp_random() % 9));   // 2..10 ms (PROTOCOL 0x11)

    const settings_t *st = settings_get();
    proto_hdr_t h;
    proto_pong_t p = { .ping_seq = ev->seq, .rssi_at_responder = ev->rssi,
                       .responder_batt_dv = 0, .responder_rx_count = s_resp_count };
    uint8_t buf[PROTO_MAX_LEN];
    proto_fill_hdr(&h, PKT_PONG, 0, settings_group(st), ev->session, ev->seq, CODEC_ID_NONE, 0);
    size_t n = proto_build(buf, sizeof buf, &h, &p, sizeof p);
    radio_send(buf, n, 20);
}

static void handle_pong(const rt_ev_t *ev)
{
    if (!s_active || ev->session != s_session) return;
    s_pongs++;
    s_last_rx_count = ev->pong.responder_rx_count;
    int8_t rl = ev->rssi, rr = ev->pong.rssi_at_responder;
    s_rssi_l_sum += rl;
    s_rssi_r_sum += rr;
    if (s_pongs == 1 || rl < s_rssi_l_min) s_rssi_l_min = rl;
    if (s_pongs == 1 || rr < s_rssi_r_min) s_rssi_r_min = rr;
    printf("%lu,%u,%d,%d,%lu,%lu,%u\n", (unsigned long)now_ms(), ev->pong.ping_seq, rl, rr,
           (unsigned long)ev->pong.responder_rx_count, (unsigned long)(s_sent - s_pongs), 0u);
}

void rangetest_on_ping(const radio_rx_t *m, const proto_hdr_t *h, const proto_ping_t *p)
{
    (void)p;
    rt_ev_t ev = { .kind = RT_EV_PING, .session = h->session, .seq = h->seq, .rssi = m->rssi };
    memcpy(ev.src, m->src, 6);
    xQueueSend(s_q, &ev, 0);
}

void rangetest_on_pong(const radio_rx_t *m, const proto_hdr_t *h, const proto_pong_t *p)
{
    rt_ev_t ev = { .kind = RT_EV_PONG, .session = h->session, .seq = h->seq, .rssi = m->rssi, .pong = *p };
    memcpy(ev.src, m->src, 6);
    xQueueSend(s_q, &ev, 0);
}

void rangetest_on_burst(const radio_rx_t *m, const proto_hdr_t *h)
{
    if (s_burst_have && h->session == s_burst_session) {
        uint16_t gap = (uint16_t)(h->seq - s_burst_last_seq);
        if (gap > 1 && gap < 0x8000) s_burst_lost += gap - 1u;
    }
    s_burst_have = true;
    s_burst_session = h->session;
    s_burst_last_seq = h->seq;
    s_burst_rssi = m->rssi;
    s_burst_rx++;
}

void rangetest_txcw(uint32_t seconds)
{
    const settings_t *st = settings_get();
    uint8_t buf[PROTO_MAX_LEN];
    uint8_t pl[sizeof(proto_voice_adpcm_t)];          // VOICE-sized frame (176 B total)
    for (size_t i = 0; i < sizeof pl; i++) pl[i] = (uint8_t)esp_random();
    uint8_t session = (uint8_t)esp_random();
    uint32_t ok = 0, fail = 0;
    uint16_t seq = 0;
    radio_stats_t before, after;
    radio_get_stats(&before);
    printf("# txcw: %lu s of %u-byte packets, back-to-back\n", (unsigned long)seconds,
           (unsigned)(sizeof(proto_hdr_t) + sizeof pl));
    int64_t t0 = esp_timer_get_time(), t_end = t0 + (int64_t)seconds * 1000000;
    while (esp_timer_get_time() < t_end) {
        proto_hdr_t h;
        proto_fill_hdr(&h, PKT_TEST_BURST, 0, settings_group(st), session, seq++, CODEC_ID_NONE, 0);
        size_t n = proto_build(buf, sizeof buf, &h, pl, sizeof pl);
        if (radio_send(buf, n, 50) == ESP_OK) ok++; else fail++;
    }
    double dt = (esp_timer_get_time() - t0) / 1e6;
    radio_get_stats(&after);
    printf("# txcw done: %lu ok, %lu fail in %.2f s = %.1f pkt/s (%.1f kbit/s app payload); "
           "tx_timeout +%lu tx_err +%lu\n",
           (unsigned long)ok, (unsigned long)fail, dt, ok / dt, ok * 176 * 8 / dt / 1000.0,
           (unsigned long)(after.tx_timeout - before.tx_timeout), (unsigned long)(after.tx_err - before.tx_err));
}

void rangetest_task(void *arg)
{
    (void)arg;
    uint32_t next_ping = now_ms();
    uint32_t next_sec = now_ms() + 1000, next_summary = now_ms() + 5000;
    uint32_t burst_rx_prev = 0, burst_lost_prev = 0;
    rt_ev_t ev;

    for (;;) {
        if (xQueueReceive(s_q, &ev, pdMS_TO_TICKS(10)) == pdTRUE) {
            if (ev.kind == RT_EV_PING) handle_ping(&ev);
            else handle_pong(&ev);
        }
        uint32_t t = now_ms();
        if (s_active && (int32_t)(t - next_ping) >= 0) {
            send_ping();
            next_ping += RT_PING_INTERVAL_MS;
            if ((int32_t)(t - next_ping) >= 0) next_ping = t + RT_PING_INTERVAL_MS;   // fell behind
        }
        if ((int32_t)(t - next_sec) >= 0) {
            next_sec += 1000;
            uint32_t rx = s_burst_rx, lost = s_burst_lost;
            if (rx != burst_rx_prev) {
                uint32_t d = rx - burst_rx_prev, dl = lost - burst_lost_prev;
                printf("# burst rx %lu pkt/s, lost %lu (%.1f%%), rssi %d\n", (unsigned long)d,
                       (unsigned long)dl, (d + dl) ? 100.0 * dl / (d + dl) : 0.0, s_burst_rssi);
            }
            burst_rx_prev = rx;
            burst_lost_prev = lost;
        }
        if (s_active && (int32_t)(t - next_summary) >= 0) {
            next_summary += 5000;
            rangetest_print_status();
        }
    }
}
