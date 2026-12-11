/*
 * Conductor role: the real-time master clock.
 *
 * Broadcasts a BEACON every 100 ms, timed by a gptimer interrupt.
 */
#pragma once

#include "esp_err.h"

/* Start the conductor. Call after radio_init(). */
esp_err_t conductor_start(void);
