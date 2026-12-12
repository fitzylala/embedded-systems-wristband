/* Public wristband functions: start it and read the number of skipped frames.
 * The shared radio must be initialised before starting the wristband. */
#pragma once

#include <stdint.h>

#include "esp_err.h"

esp_err_t wristband_start(void);
uint32_t wristband_get_missed_frames(void);
