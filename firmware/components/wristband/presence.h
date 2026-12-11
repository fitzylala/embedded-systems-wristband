#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t presence_start(void);
void presence_stop(void);
void presence_record_beacon(int8_t rssi, int64_t received_at_us);
bool presence_can_show(void);
