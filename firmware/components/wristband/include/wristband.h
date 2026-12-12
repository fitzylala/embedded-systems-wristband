/* Start the wristband after the shared radio has been initialised. */
#pragma once

#include <stdint.h>

#include "esp_err.h"

esp_err_t wristband_start(void);
uint32_t wristband_get_missed_frames(void);
