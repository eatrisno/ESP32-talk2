idf_component_register(SRCS "usb_audio.c"
                       INCLUDE_DIRS "."
                       REQUIRES usb board freertos esp_timer espressif__usb_host_hid)
