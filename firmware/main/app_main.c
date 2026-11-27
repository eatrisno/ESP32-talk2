// app_main: init order per ARCHITECTURE 6.6 (M1: NVS, settings, radio, rx + rangetest, console).
#include <stdio.h>
#include "esp_log.h"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_mac.h"
#include "esp_psram.h"
#include "esp_flash.h"
#include "nvs_flash.h"
#include "settings.h"
#include "radio.h"
#include "app.h"
#include "wt_console.h"
#include "audio_io.h"
#include "board.h"

#define WT_FW_VERSION "0.1.0"

static const char *TAG = "wt";

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(board_init());

    uint8_t mac[6] = {0};
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));

    uint32_t flash_size = 0;
    if (esp_flash_get_size(NULL, &flash_size) != ESP_OK) {
        flash_size = 0;
    }

    ESP_LOGI(TAG, "=== ESP32-S3 Walkie-Talkie ===");
    ESP_LOGI(TAG, "fw %s, IDF %s", WT_FW_VERSION, esp_get_idf_version());
    ESP_LOGI(TAG, "MAC %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ESP_LOGI(TAG, "PSRAM %u bytes, flash %u bytes", (unsigned)esp_psram_get_size(), (unsigned)flash_size);

    ESP_ERROR_CHECK(settings_load());
    const settings_t *s = settings_get();
    ESP_ERROR_CHECK(radio_init(s));
    int8_t pwr = 0;
    radio_get_tx_power(&pwr);
    ESP_LOGI(TAG, "CH %u (wifi ch %u) group 0x%04x, LR %s via %s, tx power %.2f dBm",
             s->channel, settings_wifi_channel(s), settings_group(s), s->phy_rate ? "500k" : "250k",
             radio_rate_api(), pwr / 4.0);
    ESP_ERROR_CHECK(audio_io_init());
    ESP_ERROR_CHECK(app_start());
    ESP_ERROR_CHECK(console_start());
}
