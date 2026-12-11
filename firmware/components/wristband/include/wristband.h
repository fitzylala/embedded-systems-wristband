/* Start the wristband after the shared radio has been initialised. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t wristband_start(void);
bool wristband_get_clock_offset(int64_t *offset_us);
uint32_t wristband_get_missed_frames(void);
