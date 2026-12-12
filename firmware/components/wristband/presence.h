/* Presence task interface: start it, record beacons and read the latest state.
 * OUT hides cues; IN and LEAVING allow them to be shown. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "protocol.h"

typedef struct {
    proto_presence_t state;
    int32_t rssi;
} presence_status_t;

esp_err_t presence_start(void);
void presence_stop(void);
void presence_record_beacon(int8_t rssi, int64_t received_at_us);
bool presence_can_show(void);
presence_status_t presence_get_status(void);
const char *presence_state_name(proto_presence_t state);
