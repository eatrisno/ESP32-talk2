// ONLY this component may include esp_wifi.h / esp_now.h.
// ESP-NOW broadcast over the Wi-Fi Long-Range PHY (ARCHITECTURE section 4).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "settings.h"

#define RADIO_MAX_LEN   250
#define RADIO_RXQ_DEPTH 16

// Protocol bitmaps for radio_set_protocol() (debug / LR proof only).
#define RADIO_PROTO_LR      0x08   // == WIFI_PROTOCOL_LR
#define RADIO_PROTO_BGN     0x07   // == 11B|11G|11N
#define RADIO_PROTO_BGN_LR  0x0F

typedef struct {
    uint8_t  src[6];
    int8_t   rssi;
    uint8_t  len;
    uint8_t  rate;          // rx_ctrl->rate (raw PHY rate code, informational)
    uint8_t  sig_mode;      // rx_ctrl->sig_mode
    int8_t   noise_floor;   // rx_ctrl->noise_floor (dBm)
    int64_t  t_us;
    uint8_t  data[RADIO_MAX_LEN];
} radio_rx_t;

typedef struct {
    uint32_t tx_ok, tx_fail, tx_timeout, tx_err;
    uint32_t rx_total, rx_bad_len, rx_queue_drop;
    int8_t   last_rssi, rssi_min, rssi_max;
    int16_t  rssi_avg;      // EWMA alpha = 1/8
    int8_t   noise_floor;
    uint8_t  last_rate, last_sig_mode;
} radio_stats_t;

esp_err_t   radio_init(const settings_t *s);
// Broadcast one packet; blocks until the ESP-NOW send callback (or timeout). Thread-safe.
esp_err_t   radio_send(const uint8_t *buf, size_t len, uint32_t timeout_ms);
esp_err_t   radio_set_channel(uint8_t wifi_channel);
esp_err_t   radio_set_tx_power(uint8_t qdbm);
esp_err_t   radio_get_tx_power(int8_t *qdbm);          // read-back from the driver
esp_err_t   radio_set_rate(uint8_t phy_rate);          // 0 = LR 250k, 1 = LR 500k
esp_err_t   radio_set_protocol(uint8_t bitmap);        // debug: RADIO_PROTO_*
uint8_t     radio_get_protocol(void);
const char *radio_rate_api(void);                      // which API set the LR rate (D10)
uint8_t     radio_get_channel(void);
void        radio_get_mac(uint8_t mac[6]);
void        radio_get_stats(radio_stats_t *out);
void        radio_stats_reset(void);
// Queue of radio_rx_t, filled by the receive callback. Opaque (QueueHandle_t).
void       *radio_rx_queue(void);
