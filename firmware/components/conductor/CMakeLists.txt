idf_component_register(SRCS "conductor.c" "conductor_logic.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES protocol lcd esp_wifi esp_driver_gpio esp_driver_gptimer esp_driver_uart esp_timer freertos json)
