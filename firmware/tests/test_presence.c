/* Checks the presence transitions for strong, weak and missing signals on a PC. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "presence_logic.h"

static void test_signal_must_stay_strong(void)
{
    presence_logic_t presence;
    presence_logic_init(&presence);
    presence.filtered_rssi = -40;

    /* A weak interruption cancels the first attempt to enter. */
    presence_logic_update(&presence, true, -40, 0, 0);
    presence_logic_update(&presence, true, -100, 500000, 500000);
    presence_logic_update(&presence, true, -100, 600000, 600000);
    presence_logic_update(&presence, true, -40, 700000, 700000);
    presence_logic_update(&presence, true, -40, 800000, 800000);
    presence_logic_update(&presence, true, -40, 1799999, 1799999);
    assert(presence.state == PRESENCE_OUT);

    presence_logic_update(&presence, true, -40, 1800000, 1800000);
    assert(presence.state == PRESENCE_IN);
}

int main(void)
{
    test_signal_must_stay_strong();
    presence_logic_t presence;
    presence_logic_init(&presence);
    int64_t now = 0;
    assert(presence.state == PRESENCE_OUT);

    /* A steady strong signal must be held before entering. */
    for (int i = 0; i < 30 && presence.state == PRESENCE_OUT; i++) {
        now += 100000;
        presence_logic_update(&presence, true, -40, now, now);
    }
    assert(presence.state == PRESENCE_IN);

    /* A weak signal starts the leaving grace period. */
    for (int i = 0; i < 30 && presence.state == PRESENCE_IN; i++) {
        now += 100000;
        presence_logic_update(&presence, true, -95, now, now);
    }
    assert(presence.state == PRESENCE_LEAVING);

    /* Returning before the grace period expires restores IN. */
    for (int i = 0; i < 20 && presence.state == PRESENCE_LEAVING; i++) {
        now += 100000;
        presence_logic_update(&presence, true, -40, now, now);
    }
    assert(presence.state == PRESENCE_IN);

    /* Missing beacons eventually start leaving, then OUT after three seconds. */
    for (int i = 0; i < 30 && presence.state == PRESENCE_IN; i++) {
        now += 100000;
        presence_logic_update(&presence, false, 0, 0, now);
    }
    assert(presence.state == PRESENCE_LEAVING);
    for (int i = 0; i < 29; i++) {
        now += 100000;
        presence_logic_update(&presence, false, 0, 0, now);
    }
    assert(presence.state == PRESENCE_LEAVING);
    now += 100000;
    presence_logic_update(&presence, false, 0, 0, now);
    assert(presence.state == PRESENCE_OUT);

    puts("presence tests passed");
    return 0;
}
