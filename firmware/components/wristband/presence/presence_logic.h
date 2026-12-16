/* Presence state and rules, kept separate so they can be tested on a computer.
 * The update function takes a signal sample and the current time. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "protocol.h"

typedef struct {
    proto_presence_t state;
    int32_t filtered_rssi;
    int64_t last_beacon_us;
    int64_t threshold_since_us;
    int64_t leaving_since_us;
} presence_logic_t;

void presence_logic_init(presence_logic_t *presence);

/* Returns true when the presence state changes. */
bool presence_logic_update(presence_logic_t *presence, bool got_beacon, int8_t rssi,
                           int64_t beacon_time_us, int64_t now_us);
