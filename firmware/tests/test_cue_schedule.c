/* Checks cue ordering, clock offsets, timing boundaries and queue limits on a PC. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "cue_schedule.h"

static proto_cue_t cue(uint16_t id, uint64_t target)
{
    return (proto_cue_t){.cue_id = id, .target_time_us = target};
}

static void test_timing_and_order(void)
{
    cue_schedule_t schedule = {0};
    proto_cue_t late = cue(1, 2000), early = cue(2, 1000), result;
    assert(cue_schedule_add(&schedule, &late));
    assert(cue_schedule_add(&schedule, &early));

    /* With offset +100, local time 900 corresponds to conductor time 1000. */
    assert(!cue_schedule_pop_due(&schedule, 899, 100, &result));
    assert(cue_time_until(1000, 899, 100) == 1);
    assert(cue_time_until(1000, 900, 100) == 0);
    assert(cue_schedule_pop_due(&schedule, 900, 100, &result));
    assert(result.cue_id == 2);
    assert(!cue_schedule_pop_due(&schedule, 1899, 100, &result));
    assert(cue_schedule_pop_due(&schedule, 1900, 100, &result));
    assert(result.cue_id == 1);
    assert(!cue_schedule_pop_due(&schedule, 3000, 100, &result));
}

static void test_negative_offset_and_late_cue(void)
{
    cue_schedule_t schedule = {0};
    proto_cue_t item = cue(3, 1000), result;
    assert(cue_schedule_add(&schedule, &item));
    assert(!cue_schedule_pop_due(&schedule, 100, -200, &result));
    assert(!cue_schedule_pop_due(&schedule, 1199, -200, &result));
    assert(cue_time_until(1000, 1199, -200) == 1);
    assert(cue_schedule_pop_due(&schedule, 1500, -200, &result));
    assert(result.cue_id == 3);
}

static void test_updated_offset(void)
{
    cue_schedule_t schedule = {0};
    proto_cue_t item = cue(5, 1000), result;
    assert(cue_schedule_add(&schedule, &item));
    assert(!cue_schedule_pop_due(&schedule, 900, 0, &result));
    /* A newer clock estimate is used for cues already waiting. */
    assert(cue_schedule_pop_due(&schedule, 900, 100, &result));
    assert(result.cue_id == 5);
}

static void test_solid_end_time(void)
{
    /* A 500 ms cue starting at 1 s ends at 1.5 s in conductor time. */
    uint64_t end_us = 1000000 + 500 * 1000;
    assert(!cue_time_reached(end_us, 1399999, 100000));
    assert(cue_time_reached(end_us, 1400000, 100000));
}

static void test_capacity_and_invalid_time(void)
{
    cue_schedule_t schedule = {0};
    proto_cue_t item = cue(0, 100), result;
    for (unsigned i = 0; i < CUE_SCHEDULE_CAPACITY; i++) {
        item.cue_id = i;
        assert(cue_schedule_add(&schedule, &item));
    }
    assert(!cue_schedule_add(&schedule, &item));
    assert(cue_schedule_pop_due(&schedule, 100, 0, &result));
    assert(result.cue_id == 0); /* Equal targets keep their arrival order. */
    item.target_time_us = UINT64_MAX;
    assert(!cue_schedule_add(&schedule, &item));
    item.target_time_us = 100;
    assert(cue_schedule_add(&schedule, &item));
}

static void test_overflow_boundary(void)
{
    cue_schedule_t schedule = {0};
    proto_cue_t item = cue(4, INT64_MAX), result;
    assert(cue_schedule_add(&schedule, &item));
    assert(!cue_schedule_pop_due(&schedule, -1, 10, &result));
    assert(cue_schedule_pop_due(&schedule, INT64_MAX, 1, &result));
    assert(result.cue_id == 4);
}

int main(void)
{
    test_timing_and_order();
    test_negative_offset_and_late_cue();
    test_updated_offset();
    test_solid_end_time();
    test_capacity_and_invalid_time();
    test_overflow_boundary();
    puts("cue schedule tests passed");
    return 0;
}
