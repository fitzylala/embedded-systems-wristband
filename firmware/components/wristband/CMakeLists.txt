# Wristband files are grouped by their job.
idf_component_register(
    SRCS "wristband.c"
         "radio/radio_sync.c" "radio/radio_cues.c" "radio/band_status.c"
         "cues/cue_schedule.c"
         "presence/presence.c" "presence/presence_logic.c"
         "diagnostics/status_config.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "radio" "cues" "presence" "diagnostics"
    REQUIRES esp_common
    PRIV_REQUIRES config protocol esp_wifi esp_timer freertos leds esp_driver_gptimer esp_driver_gpio esp_driver_uart)
