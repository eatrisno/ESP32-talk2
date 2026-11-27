#include "app.h"
#include "board.h"
#include "settings.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ui";

void ui_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "ui_task running (polling Talk: GPIO4/0, Vol+: GPIO1, Vol-: GPIO2 every 10 ms)");

    bool last_ptt = false;
    int debounce_ptt = 0;

    bool last_up = false;
    int debounce_up = 0;

    bool last_down = false;
    int debounce_down = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10));

        // 1. PTT Button (GPIO 4 external talk button or GPIO 0 BOOT button)
        bool raw_ptt = board_btn_raw(BTN_PTT);
        if (raw_ptt != last_ptt) {
            debounce_ptt++;
            if (debounce_ptt >= 3) { // 30 ms debounce
                last_ptt = raw_ptt;
                debounce_ptt = 0;
                ESP_LOGI(TAG, "Board Talk button %s", raw_ptt ? "PRESSED" : "RELEASED");
                app_set_ptt(raw_ptt);
            }
        } else {
            debounce_ptt = 0;
        }

        // 2. Volume UP Button (GPIO 1)
        bool raw_up = board_btn_raw(BTN_UP);
        if (raw_up != last_up) {
            debounce_up++;
            if (debounce_up >= 3) {
                last_up = raw_up;
                debounce_up = 0;
                if (raw_up) {
                    settings_t s = *settings_get();
                    if (s.volume < 10) {
                        s.volume++;
                        settings_set(&s);
                    }
                    app_play_tone("vol");
                    ESP_LOGI(TAG, "Vol+ pressed -> volume %u", s.volume);
                }
            }
        } else {
            debounce_up = 0;
        }

        // 3. Volume DOWN Button (GPIO 2)
        bool raw_down = board_btn_raw(BTN_DOWN);
        if (raw_down != last_down) {
            debounce_down++;
            if (debounce_down >= 3) {
                last_down = raw_down;
                debounce_down = 0;
                if (raw_down) {
                    settings_t s = *settings_get();
                    if (s.volume > 0) {
                        s.volume--;
                        settings_set(&s);
                    }
                    app_play_tone("vol");
                    ESP_LOGI(TAG, "Vol- pressed -> volume %u", s.volume);
                }
            }
        } else {
            debounce_down = 0;
        }
    }
}
