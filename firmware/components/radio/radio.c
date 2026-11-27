// ESP-NOW over Wi-Fi LR PHY. Init sequence = ARCHITECTURE 4.3.
#include "radio.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "esp_now.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_check.h"
#include "esp_log.h"

static const char *TAG = "radio";
static const uint8_t BCAST[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

static QueueHandle_t     s_rxq;
static SemaphoreHandle_t s_tx_done;
static SemaphoreHandle_t s_tx_lock;
static volatile esp_now_send_status_t s_tx_status;
static radio_stats_t     s_st;
static int32_t           s_rssi_avg16;   // EWMA * 16
static bool              s_rssi_init;
static uint8_t           s_mac[6];
static uint8_t           s_channel;
static uint8_t           s_proto = RADIO_PROTO_LR;
static const char       *s_rate_api = "none";

// Runs in the Wi-Fi task: copy + enqueue only (no logging, no parsing, no allocation).
static void on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    static radio_rx_t m;   // single caller (Wi-Fi task) -> static avoids a big stack frame
    s_st.rx_total++;
    if (!info || !info->src_addr || !data || len <= 0 || len > RADIO_MAX_LEN) {
        s_st.rx_bad_len++;
        return;
    }
    memcpy(m.src, info->src_addr, 6);
    m.len = (uint8_t)len;
    m.t_us = esp_timer_get_time();
    if (info->rx_ctrl) {
        m.rssi = info->rx_ctrl->rssi;
        m.rate = info->rx_ctrl->rate;
        m.sig_mode = info->rx_ctrl->sig_mode;
        m.noise_floor = info->rx_ctrl->noise_floor;
    } else {
        m.rssi = 0; m.rate = 0; m.sig_mode = 0; m.noise_floor = 0;
    }
    memcpy(m.data, data, (size_t)len);

    s_st.last_rssi = m.rssi;
    s_st.last_rate = m.rate;
    s_st.last_sig_mode = m.sig_mode;
    s_st.noise_floor = m.noise_floor;
    if (!s_rssi_init) {
        s_rssi_init = true;
        s_rssi_avg16 = m.rssi * 16;
        s_st.rssi_min = s_st.rssi_max = m.rssi;
    } else {
        s_rssi_avg16 += (m.rssi * 16 - s_rssi_avg16) / 8;
        if (m.rssi < s_st.rssi_min) s_st.rssi_min = m.rssi;
        if (m.rssi > s_st.rssi_max) s_st.rssi_max = m.rssi;
    }
    s_st.rssi_avg = (int16_t)(s_rssi_avg16 / 16);

    if (xQueueSend(s_rxq, &m, 0) != pdTRUE) s_st.rx_queue_drop++;
}

static void on_sent(const uint8_t *mac, esp_now_send_status_t status)
{
    (void)mac;
    s_tx_status = status;
    xSemaphoreGive(s_tx_done);
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
static esp_err_t apply_rate(uint8_t phy_rate)
{
    esp_now_rate_config_t rc = {
        .phymode = WIFI_PHY_MODE_LR,
        .rate = phy_rate ? WIFI_PHY_RATE_LORA_500K : WIFI_PHY_RATE_LORA_250K,
        .ersu = false,
        .dcm = false,
    };
    esp_err_t e = esp_now_set_peer_rate_config(BCAST, &rc);
    if (e == ESP_OK) {
        s_rate_api = "esp_now_set_peer_rate_config";
    } else {
        ESP_LOGW(TAG, "esp_now_set_peer_rate_config failed (%s), using esp_wifi_config_espnow_rate",
                 esp_err_to_name(e));
        e = esp_wifi_config_espnow_rate(WIFI_IF_STA, rc.rate);
        s_rate_api = (e == ESP_OK) ? "esp_wifi_config_espnow_rate" : "FAILED";
    }
    if (e == ESP_OK) ESP_LOGI(TAG, "rate: LR %s via %s", phy_rate ? "500k" : "250k", s_rate_api);
    return e;
}
#pragma GCC diagnostic pop

esp_err_t radio_init(const settings_t *s)
{
    s_rxq = xQueueCreate(RADIO_RXQ_DEPTH, sizeof(radio_rx_t));
    s_tx_done = xSemaphoreCreateBinary();
    s_tx_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_rxq && s_tx_done && s_tx_lock, ESP_ERR_NO_MEM, TAG, "alloc");

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    esp_err_t e = esp_event_loop_create_default();
    ESP_RETURN_ON_FALSE(e == ESP_OK || e == ESP_ERR_INVALID_STATE, e, TAG, "event loop");

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.ampdu_tx_enable = 0;
    ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), TAG, "wifi_init");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_LR), TAG, "protocol");
    s_proto = RADIO_PROTO_LR;
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
    ESP_RETURN_ON_ERROR(esp_wifi_set_ps(WIFI_PS_NONE), TAG, "ps");
    ESP_RETURN_ON_ERROR(radio_set_channel(settings_wifi_channel(s)), TAG, "channel");
    ESP_RETURN_ON_ERROR(radio_set_tx_power(s->tx_power_qdbm), TAG, "txpower");
    ESP_RETURN_ON_ERROR(esp_wifi_get_mac(WIFI_IF_STA, s_mac), TAG, "mac");

    ESP_RETURN_ON_ERROR(esp_now_init(), TAG, "esp_now_init");
    ESP_RETURN_ON_ERROR(esp_now_register_recv_cb(on_recv), TAG, "recv cb");
    ESP_RETURN_ON_ERROR(esp_now_register_send_cb(on_sent), TAG, "send cb");

    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, BCAST, 6);
    peer.ifidx = WIFI_IF_STA;
    peer.channel = 0;          // current channel
    peer.encrypt = false;
    ESP_RETURN_ON_ERROR(esp_now_add_peer(&peer), TAG, "add peer");
    ESP_RETURN_ON_ERROR(apply_rate(s->phy_rate), TAG, "rate");

    int8_t p = 0;
    radio_get_tx_power(&p);
    ESP_LOGI(TAG, "ready: wifi ch %u, tx power %d qdBm (%.2f dBm) read-back, protocol 0x%02x",
             s_channel, p, p / 4.0, s_proto);
    return ESP_OK;
}

esp_err_t radio_send(const uint8_t *buf, size_t len, uint32_t timeout_ms)
{
    if (!buf || len == 0 || len > RADIO_MAX_LEN) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_tx_lock, portMAX_DELAY);
    xSemaphoreTake(s_tx_done, 0);   // clear a stale give
    esp_err_t e = esp_now_send(BCAST, buf, len);
    if (e != ESP_OK) {
        s_st.tx_err++;
    } else if (xSemaphoreTake(s_tx_done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        s_st.tx_timeout++;
        e = ESP_ERR_TIMEOUT;
    } else if (s_tx_status == ESP_NOW_SEND_SUCCESS) {
        s_st.tx_ok++;
    } else {
        s_st.tx_fail++;
        e = ESP_FAIL;
    }
    xSemaphoreGive(s_tx_lock);
    return e;
}

esp_err_t radio_set_channel(uint8_t wifi_channel)
{
    esp_err_t e = esp_wifi_set_channel(wifi_channel, WIFI_SECOND_CHAN_NONE);
    if (e == ESP_OK) s_channel = wifi_channel;
    return e;
}

esp_err_t radio_set_tx_power(uint8_t qdbm)
{
    if (qdbm < 8 || qdbm > 84) return ESP_ERR_INVALID_ARG;
    return esp_wifi_set_max_tx_power((int8_t)qdbm);
}

esp_err_t radio_get_tx_power(int8_t *qdbm) { return esp_wifi_get_max_tx_power(qdbm); }

esp_err_t radio_set_rate(uint8_t phy_rate)
{
    if (phy_rate > 1) return ESP_ERR_INVALID_ARG;
    return apply_rate(phy_rate);
}

esp_err_t radio_set_protocol(uint8_t bitmap)
{
    esp_err_t e = esp_wifi_set_protocol(WIFI_IF_STA, bitmap);
    if (e == ESP_OK) s_proto = bitmap;
    ESP_LOGW(TAG, "protocol bitmap -> 0x%02x: %s", bitmap, esp_err_to_name(e));
    return e;
}

uint8_t     radio_get_protocol(void) { return s_proto; }
const char *radio_rate_api(void)     { return s_rate_api; }
uint8_t     radio_get_channel(void)  { return s_channel; }
void        radio_get_mac(uint8_t mac[6]) { memcpy(mac, s_mac, 6); }
void        radio_get_stats(radio_stats_t *out) { *out = s_st; }
void        radio_stats_reset(void) { memset(&s_st, 0, sizeof s_st); s_rssi_init = false; }
void       *radio_rx_queue(void) { return s_rxq; }
