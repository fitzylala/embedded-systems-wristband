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

bool cue_schedule_pop_due(cue_schedule_t *schedule, int64_t local_time_us,
                          int64_t offset_us, proto_cue_t *cue_out)
{
    if (local_time_us < 0 || offset_us < -local_time_us) {
        return false;
    }

    /* Saturate rather than overflow when estimating conductor time. */
    int64_t conductor_time_us = offset_us > INT64_MAX - local_time_us
                                    ? INT64_MAX : local_time_us + offset_us;
    size_t earliest = schedule->count;
    for (size_t i = 0; i < schedule->count; i++) {
        if (schedule->cues[i].target_time_us <= (uint64_t)conductor_time_us &&
            (earliest == schedule->count ||
             schedule->cues[i].target_time_us < schedule->cues[earliest].target_time_us)) {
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
