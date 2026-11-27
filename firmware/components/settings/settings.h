#pragma once
#include <stdint.h>
#include "esp_err.h"

#define SETTINGS_VERSION 1
#define SETTINGS_NVS_NAMESPACE "wt"
#define SETTINGS_NVS_KEY "cfg"

typedef enum {
    PTT_MODE_MOMENTARY = 0,  // Hold to talk, release to stop
    PTT_MODE_TOGGLE    = 1,  // Click to talk, click again to stop
    PTT_MODE_AUTO      = 2,  // Smart: tap (<350ms) to toggle, hold (>350ms) for momentary
} ptt_mode_t;

typedef struct {
    uint16_t version;        // = SETTINGS_VERSION (1); mismatch -> defaults
    uint8_t  channel;        // 1..8                       default 1
    uint16_t group_base;     // group = group_base + channel   default 0x5700
    uint8_t  volume;         // 0..10                      default 6
    uint8_t  tx_power_qdbm;  // 8..84 (0.25 dBm)            default 80 (20 dBm)
    uint8_t  phy_rate;       // 0 = LR 250k, 1 = LR 500k    default 0
    uint8_t  tx_repeat;      // 1..2                       default 1
    uint8_t  mic_gain_db;    // 0..30                      default 12
    uint8_t  roger_beep;     // 0/1                        default 1
    uint8_t  busy_lockout;   // 0/1                        default 1
    uint8_t  tot_s;          // 10..180                    default 60
    uint8_t  led_brightness; // 0..100 %                   default 10
    uint8_t  ptt_mode;       // 0 = momentary, 1 = toggle, 2 = auto (default AUTO)
    uint8_t  crypto_enabled; // 0/1 (M7)                   default 0
    uint8_t  psk[16];        // (M7)
    uint32_t crc32;          // over all preceding bytes
} settings_t;

#define SETTINGS_DEFAULT_CHANNEL        1
#define SETTINGS_DEFAULT_GROUP_BASE     0x5700
#define SETTINGS_DEFAULT_VOLUME         6
#define SETTINGS_DEFAULT_TX_POWER_QDBM  80
#define SETTINGS_DEFAULT_PHY_RATE       0
#define SETTINGS_DEFAULT_TX_REPEAT      1
#define SETTINGS_DEFAULT_MIC_GAIN_DB    12
#define SETTINGS_DEFAULT_ROGER_BEEP     1
#define SETTINGS_DEFAULT_BUSY_LOCKOUT   1
#define SETTINGS_DEFAULT_TOT_S          60
#define SETTINGS_DEFAULT_LED_BRIGHTNESS 10
#define SETTINGS_DEFAULT_PTT_MODE       PTT_MODE_MOMENTARY
#define SETTINGS_DEFAULT_CRYPTO         0

// User channel (1..8) -> Wi-Fi channel (ARCHITECTURE section 8)
static const uint8_t SETTINGS_WIFI_CHANNEL_MAP[8] = { 1, 6, 11, 1, 6, 11, 1, 6 };

static inline uint16_t settings_group(const settings_t *s)        { return (uint16_t)(s->group_base + s->channel); }
static inline uint8_t  settings_wifi_channel(const settings_t *s) { return SETTINGS_WIFI_CHANNEL_MAP[(s->channel - 1) & 7]; }

void settings_defaults(settings_t *s);
esp_err_t settings_load(void);                    // defaults if missing / version mismatch / CRC fail
esp_err_t settings_save(void);
const settings_t *settings_get(void);             // immutable current struct
esp_err_t settings_set(const settings_t *s);      // copy-on-write swap
