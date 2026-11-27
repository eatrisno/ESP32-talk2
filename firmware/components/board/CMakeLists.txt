idf_component_register(SRCS "board.c"
                       INCLUDE_DIRS "."
                       REQUIRES driver esp_adc espressif__led_strip)
