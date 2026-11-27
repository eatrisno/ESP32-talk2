idf_component_register(SRCS "app_main.c"
                       INCLUDE_DIRS "."
                       REQUIRES nvs_flash esp_psram spi_flash esp_system esp_wifi esp_hw_support esp_common settings radio app wt_console audio_io)
