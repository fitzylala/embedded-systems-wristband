idf_component_register(SRCS "wristband.c" "cue_schedule.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES protocol esp_wifi esp_timer freertos leds)
