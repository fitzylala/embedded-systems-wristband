/*
 * Tuning values that are the same on every board, fixed when the firmware is built.
 * Per-board choices (role, LED type) are in menuconfig instead.
 */
#pragma once

/* All values are signal strength (RSSI) of the conductor's beacons, in dBm.
 * Negative numbers; closer to 0 is stronger, which usually means nearer. */

/* Ripple: how long a wristband waits before playing a ripple cue. Signals in between
 * these two get a proportional share of the delay.
 * Starting values; calibrate by reading RSSI from `status` at known distances. */
#define RIPPLE_NO_DELAY_DBM (-10)   /* this strong or stronger: play on time */
#define RIPPLE_FULL_DELAY_DBM (-60) /* this weak or weaker: wait the whole ripple_delay_ms */

/* Presence: is the wristband in range? The gap between these stops it flickering.
 * Starting values; calibrate with a walk test. */
#define PRESENCE_JOIN_ABOVE_DBM (-60)  /* out of range: must get stronger than this to join */
#define PRESENCE_LEAVE_BELOW_DBM (-75) /* in range: must get weaker than this to start leaving */
