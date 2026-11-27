#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "pins.h"

typedef enum { BTN_PTT = 0, BTN_UP, BTN_DOWN, BTN_COUNT } board_btn_t;

esp_err_t board_init(void);                      // GPIO, LED, ADC
bool      board_btn_raw(board_btn_t b);          // true = pressed (raw, undebounced)
void      board_led_set(uint8_t r, uint8_t g, uint8_t b);   // 0..255, brightness applied by caller
int       board_battery_mv(void);                // filtered battery voltage in mV, <0 on error
void      board_amp_enable(bool on);             // AMP_SD pin
