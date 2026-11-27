#include "settings.h"
#include <string.h>

static settings_t s_cur;

void settings_defaults(settings_t *s)
{
    memset(s, 0, sizeof *s);
    s->version = SETTINGS_VERSION;
    s->channel = SETTINGS_DEFAULT_CHANNEL;
    s->group_base = SETTINGS_DEFAULT_GROUP_BASE;
    s->volume = SETTINGS_DEFAULT_VOLUME;
    s->tx_power_qdbm = SETTINGS_DEFAULT_TX_POWER_QDBM;
    s->phy_rate = SETTINGS_DEFAULT_PHY_RATE;
    s->tx_repeat = SETTINGS_DEFAULT_TX_REPEAT;
    s->mic_gain_db = SETTINGS_DEFAULT_MIC_GAIN_DB;
    s->roger_beep = SETTINGS_DEFAULT_ROGER_BEEP;
    s->busy_lockout = SETTINGS_DEFAULT_BUSY_LOCKOUT;
    s->tot_s = SETTINGS_DEFAULT_TOT_S;
    s->led_brightness = SETTINGS_DEFAULT_LED_BRIGHTNESS;
    s->ptt_mode = SETTINGS_DEFAULT_PTT_MODE;
    s->crypto_enabled = SETTINGS_DEFAULT_CRYPTO;
}

// TODO M5: NVS blob + CRC32.
esp_err_t settings_load(void) { settings_defaults(&s_cur); return ESP_OK; }
esp_err_t settings_save(void) { return ESP_OK; }
const settings_t *settings_get(void) { return &s_cur; }
esp_err_t settings_set(const settings_t *s) { s_cur = *s; return ESP_OK; }
