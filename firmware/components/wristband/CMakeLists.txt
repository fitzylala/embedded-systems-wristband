# Tell ESP-IDF which wristband files to build and which components they need.
idf_component_register(SRCS "wristband.c" "radio_sync.c" "cue_schedule.c" "presence.c" "presence_logic.c" "status_config.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES protocol esp_wifi esp_timer freertos leds esp_driver_gptimer esp_driver_gpio esp_driver_uart nvs_flash)
