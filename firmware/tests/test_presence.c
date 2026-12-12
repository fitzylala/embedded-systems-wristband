/* Checks the presence transitions for strong, weak and missing signals on a PC. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "presence_logic.h"

int main(void)
{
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
