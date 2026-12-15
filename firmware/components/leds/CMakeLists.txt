idf_component_register(SRCS "leds.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_driver_ledc esp_driver_rmt)
