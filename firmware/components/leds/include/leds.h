#pragma once

#include <stdint.h>

#include "esp_err.h"

/*
 * One RGB LED per wristband. The backend (discrete PWM or addressable
 * module) is chosen in menuconfig: "Wristband project" -> "LED type".
 *
 * Rules:
 *  - Only the render task calls these functions, so there is no locking.
 *  - Never call them from an ISR.
 *  - Colours are logical 0-255 values; the backend applies its own
 *    colour correction.
 */

/* Set up the LED hardware and turn the LED off. Call once at boot. */
esp_err_t leds_init(void);

/* Show a colour. Does nothing if leds_init() has not succeeded. */
void leds_set_rgb(uint8_t r, uint8_t g, uint8_t b);

/* Turn the LED off. */
void leds_off(void);
