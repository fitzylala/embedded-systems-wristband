/*
 * Radio start-up shared by the conductor and the wristbands.
 *
 * Brings up Wi-Fi in station mode without joining any network, fixes the
 * channel to ESPNOW_CHANNEL, and starts ESP-NOW. Each role then adds its
 * own peers and callbacks.
 */
#pragma once

#include "esp_err.h"

/* Call once at boot, before any esp_now_* call. */
esp_err_t radio_init(void);
