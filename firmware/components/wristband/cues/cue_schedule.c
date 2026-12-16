/*
 * Stores upcoming cues and finds the earliest cue that is ready to run.
 * Cue times use the conductor's clock, so the wristband applies its clock offset.
 * This timing logic does not need an ESP32 and can be tested on a computer.
 */
#include "cue_schedule.h"

#include <limits.h>

bool cue_schedule_add(cue_schedule_t *schedule, const proto_cue_t *cue)
{
    if (schedule->count == CUE_SCHEDULE_CAPACITY || cue->target_time_us > INT64_MAX) {
        return false;
    }
    schedule->cues[schedule->count++] = *cue;
    return true;
}

uint64_t cue_time_until(uint64_t target_us, int64_t local_time_us, int64_t offset_us)
{
    if (local_time_us < 0 || offset_us < -local_time_us) {
        return UINT64_MAX;
    }

    /* Both positive terms fit in uint64_t, even if their sum exceeds INT64_MAX. */
    uint64_t conductor_time_us = offset_us >= 0
                                     ? (uint64_t)local_time_us + (uint64_t)offset_us
                                     : (uint64_t)(local_time_us + offset_us);
    return target_us > conductor_time_us ? target_us - conductor_time_us : 0;
}

bool cue_time_reached(uint64_t target_us, int64_t local_time_us, int64_t offset_us)
{
    return cue_time_until(target_us, local_time_us, offset_us) == 0;
}

bool cue_schedule_pop_due(cue_schedule_t *schedule, int64_t local_time_us,
                          int64_t offset_us, proto_cue_t *cue_out)
{
    /* count means that no due cue has been found yet. */
    size_t earliest = schedule->count;
    for (size_t i = 0; i < schedule->count; i++) {
        if (!cue_time_reached(schedule->cues[i].target_time_us, local_time_us, offset_us)) {
            continue;
        }
        if (earliest == schedule->count ||
            schedule->cues[i].target_time_us < schedule->cues[earliest].target_time_us) {
            earliest = i;
        }
    }
    if (earliest == schedule->count) {
        return false;
    }

    *cue_out = schedule->cues[earliest];
    for (size_t i = earliest + 1; i < schedule->count; i++) {
        schedule->cues[i - 1] = schedule->cues[i];
    }
    schedule->count--;
    return true;
}
