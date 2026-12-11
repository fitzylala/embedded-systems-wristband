idf_component_register(SRCS "conductor.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES protocol esp_wifi esp_driver_gptimer esp_timer freertos)
