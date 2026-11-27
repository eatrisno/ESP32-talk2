idf_component_register(SRCS "app.c" "tx.c" "rx.c" "play.c" "ui.c" "rangetest.c"
                       INCLUDE_DIRS "."
                       REQUIRES board audio_io dsp codec proto jitter radio settings freertos esp_timer)
