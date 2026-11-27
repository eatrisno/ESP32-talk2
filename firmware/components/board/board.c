#include "board.h"
#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "board";

#define PIN_BOOT_BTN 0

esp_err_t board_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PIN_BTN_PTT) | (1ULL << PIN_BOOT_BTN) |
                        (1ULL << PIN_BTN_UP)  | (1ULL << PIN_BTN_DOWN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io_conf);
    gpio_set_pull_mode(PIN_BTN_PTT, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_BTN_UP, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_BTN_DOWN, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(PIN_BOOT_BTN, GPIO_PULLUP_ONLY);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "GPIO buttons initialized (Talk: GPIO%d/GPIO0, Vol+: GPIO%d, Vol-: GPIO%d)",
                 PIN_BTN_PTT, PIN_BTN_UP, PIN_BTN_DOWN);
    }
    return err;
}

bool board_btn_raw(board_btn_t b)
{
    switch (b) {
    case BTN_PTT:
        // Pressed if either external talk button (GPIO 4) or devkit BOOT button (GPIO 0) is low
        return (gpio_get_level(PIN_BTN_PTT) == 0) || (gpio_get_level(PIN_BOOT_BTN) == 0);
    case BTN_UP:
        return (gpio_get_level(PIN_BTN_UP) == 0);
    case BTN_DOWN:
        return (gpio_get_level(PIN_BTN_DOWN) == 0);
    default:
        return false;
    }
}

void board_led_set(uint8_t r, uint8_t g, uint8_t b)
{
    (void)r; (void)g; (void)b;
}

int board_battery_mv(void)
{
    return 3800; // Simulated nominal 3.8V for now
}

void board_amp_enable(bool on)
{
    (void)on;
}
