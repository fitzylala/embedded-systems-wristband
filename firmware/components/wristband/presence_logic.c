/*
 * Decides whether the wristband is IN, LEAVING or OUT of range.
 * It smooths signal strength and uses time limits to avoid quick state changes.
 * The thresholds (in wb_config.h) are starting values and still need testing on the boards.
 */
#include "presence_logic.h"
#include "wb_config.h"

/* Initial values from the project spec; calibrate on the actual boards. */
#define RSSI_MISSING_DBM (-100)
#define THRESHOLD_HOLD_US 1000000LL
#define BEACON_TIMEOUT_US 2000000LL
#define LEAVING_GRACE_US 3000000LL

void presence_logic_init(presence_logic_t *presence)
{
    *presence = (presence_logic_t){
        .state = PRESENCE_OUT,
        .filtered_rssi = RSSI_MISSING_DBM,
        .last_beacon_us = -1,
        .threshold_since_us = -1,
        .leaving_since_us = -1,
    };
}

/* Require a condition to stay true for one second. */
static bool held_for_one_second(bool condition, int64_t now_us, int64_t *since_us)
{
    if (!condition) {
        *since_us = -1;
        return false;
    }
    if (*since_us < 0) {
        *since_us = now_us;
    }
    return now_us - *since_us >= THRESHOLD_HOLD_US;
}

bool presence_logic_update(presence_logic_t *presence, bool got_beacon, int8_t rssi,
                           int64_t beacon_time_us, int64_t now_us)
{
    int32_t sample = got_beacon ? rssi : RSSI_MISSING_DBM;
    if (got_beacon) {
        presence->last_beacon_us = beacon_time_us;
    }
    presence->filtered_rssi += (sample - presence->filtered_rssi) / 4;

    proto_presence_t previous = presence->state;
    switch (presence->state) {
    case PRESENCE_OUT:
        if (held_for_one_second(presence->filtered_rssi > PRESENCE_JOIN_ABOVE_DBM,
                                now_us, &presence->threshold_since_us)) {
            presence->state = PRESENCE_IN;
        }
        break;

    case PRESENCE_IN:
        if (held_for_one_second(presence->filtered_rssi < PRESENCE_LEAVE_BELOW_DBM,
                                now_us, &presence->threshold_since_us) ||
            (presence->last_beacon_us >= 0 &&
             now_us - presence->last_beacon_us >= BEACON_TIMEOUT_US)) {
            presence->state = PRESENCE_LEAVING;
            presence->leaving_since_us = now_us;
        }
        break;

    case PRESENCE_LEAVING:
        if (presence->filtered_rssi > PRESENCE_JOIN_ABOVE_DBM) {
            presence->state = PRESENCE_IN;
        } else if (now_us - presence->leaving_since_us >= LEAVING_GRACE_US) {
            presence->state = PRESENCE_OUT;
        }
        break;
    }

    bool changed = presence->state != previous;
    if (changed) {
        presence->threshold_since_us = -1;
    }
    return changed;
}
