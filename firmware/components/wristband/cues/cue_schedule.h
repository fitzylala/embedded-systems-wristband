/* Cue scheduler interface: add cues, check their times and take the next due cue.
 * Times are in microseconds; the offset relates wristband and conductor clocks. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protocol.h"

/* Kept independent of FreeRTOS so the timing rules can be tested on a PC. */
#define CUE_SCHEDULE_CAPACITY 8

typedef struct {
    proto_cue_t cues[CUE_SCHEDULE_CAPACITY];
    size_t count;
} cue_schedule_t;

bool cue_schedule_add(cue_schedule_t *schedule, const proto_cue_t *cue);
/* Time until a conductor-clock deadline, using the current offset. */
uint64_t cue_time_until(uint64_t target_us, int64_t local_time_us, int64_t offset_us);
/* Compare a conductor-clock time with the current local clock and offset. */
bool cue_time_reached(uint64_t target_us, int64_t local_time_us, int64_t offset_us);
bool cue_schedule_pop_due(cue_schedule_t *schedule, int64_t local_time_us,
                          int64_t offset_us, proto_cue_t *cue_out);
