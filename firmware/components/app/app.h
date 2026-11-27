#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "proto.h"
#include "radio.h"
#include "jitter.h"

typedef enum {
    APP_IDLE = 0, APP_TX_START, APP_TX, APP_TX_END, APP_RX, APP_RX_TAIL
} app_state_t;

typedef enum {
    EV_PTT_DOWN, EV_PTT_UP,
    EV_BTN_UP_SHORT, EV_BTN_UP_LONG, EV_BTN_DN_SHORT, EV_BTN_DN_LONG, EV_BTN_BOTH_LONG,
    EV_RX_VOICE, EV_RX_END, EV_TICK, EV_TONE_DONE, EV_BATT
} app_evt_type_t;

typedef struct {
    app_evt_type_t type;
    uint8_t  src[6];
    uint8_t  session;
    int32_t  arg;        // e.g. battery mV
} app_evt_t;

esp_err_t app_start(void);       // creates queues, mutex, tasks: play, tx, rx, app, ui
app_state_t app_state(void);
esp_err_t app_post(const app_evt_t *ev);

// Task entry points (one per file)
void tx_task(void *arg);
void rx_task(void *arg);
void play_task(void *arg);
void ui_task(void *arg);
void rangetest_task(void *arg);

// ---- rx dispatch (rx.c) ----------------------------------------------------
typedef struct {
    uint32_t ok, bad_short, bad_magic, bad_version, bad_len, bad_type, bad_payload, bad_codec;
    uint32_t own, other_group, voice, voice_end, ping, pong, burst;
} rx_stats_t;
void rx_get_stats(rx_stats_t *out);
void rx_stats_reset(void);

// ---- range test (rangetest.c, ARCHITECTURE section 10) ---------------------
#define RT_PING_INTERVAL_MS 200
esp_err_t rangetest_init(void);            // queue; called by app_start before tasks
void      rangetest_set_active(bool on);
bool      rangetest_active(void);
void      rangetest_print_status(void);
void      rangetest_txcw(uint32_t seconds); // blocking burst sender (console task)
// Called from rx_task (validated packet for our group, not from us).
void      rangetest_on_ping(const radio_rx_t *m, const proto_hdr_t *h, const proto_ping_t *p);
void      rangetest_on_pong(const radio_rx_t *m, const proto_hdr_t *h, const proto_pong_t *p);
void      rangetest_on_burst(const radio_rx_t *m, const proto_hdr_t *h);

// ---- Loopback & Audio control (M2) ----------------------------------------
void      app_set_loopback(bool on);
bool      app_get_loopback(void);
void      app_play_tone(const char *name);
float     app_get_mic_peak_dbfs(void);
void      app_push_loopback_frame(const int16_t *samples, size_t n);
bool      app_pop_loopback_frame(int16_t *samples, size_t n);

// ---- PTT & Voice Stream (M3 / M4) ------------------------------------------
void      app_set_ptt(bool pressed);
void      app_set_ptt_direct(bool active);
bool      app_get_ptt(void);
void      app_set_state(app_state_t st);
uint8_t   app_get_tx_session(void);
uint16_t  app_get_next_tx_seq(void);
void      app_on_rx_voice(const uint8_t *src, uint8_t session, uint16_t seq, const uint8_t *payload, size_t len);
void      app_on_rx_voice_end(const uint8_t *src, uint8_t session);
jb_get_result_t app_jb_get(uint32_t now_ms, const uint8_t **out, size_t *len);
