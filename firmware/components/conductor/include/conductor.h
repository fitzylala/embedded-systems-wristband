/*
 * Conductor role: the real-time master clock.
 *
 * Broadcasts timed cues and beacons, and connects status to the serial host.
 */
#pragma once

#include "esp_err.h"

/* Start the conductor. Call after radio_init(). */
esp_err_t conductor_start(void);
