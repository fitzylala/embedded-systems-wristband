/* Status/config interface: load the saved section and start serial commands. */
#pragma once

#include <stdint.h>

#include "esp_err.h"

esp_err_t status_config_load(uint8_t *section);
esp_err_t status_config_start(uint8_t section);
