// Frozen pin table (docs/HARDWARE.md section 3). The ONLY place GPIO numbers may appear.
#pragma once

// USB headset on the native USB port, host mode (D14). Fixed by silicon, listed for reference;
// the USB host driver configures them itself.
#define PIN_USB_DM       19
#define PIN_USB_DP       20

// Buttons (active low, internal pull-up)
#define PIN_BTN_PTT      4    // external talk button (GPIO 4)
#define PIN_BTN_UP       1    // volume up button (GPIO 1)
#define PIN_BTN_DOWN     2    // volume down button (GPIO 2)

// Battery sense: ADC1_CH4 on GPIO 5 (freed from buttons)
#define PIN_VBAT_SENSE   5
#define VBAT_ADC_UNIT_1  1
#define VBAT_ADC_CHANNEL 4

// Onboard WS2812: devkit v1.0 = GPIO48, v1.1 = GPIO38 (Kconfig WT_LED_GPIO)
#ifdef CONFIG_WT_LED_GPIO
#define PIN_RGB_LED      CONFIG_WT_LED_GPIO
#else
#define PIN_RGB_LED      48
#endif

// Reserved for later (OLED I2C)
#define PIN_I2C_SDA      10
#define PIN_I2C_SCL      11

// Reserved spare: 2, 12, 13, 14, 21
#define PIN_SPARE_0      2    // spare: 2, 4, 5, 6, 12, 13, 14, 15, 16, 17, 18, 21 (4-6, 15-18 freed by D14)
#define PIN_SPARE_1      12
#define PIN_SPARE_2      13
#define PIN_SPARE_3      14
#define PIN_SPARE_4      21
