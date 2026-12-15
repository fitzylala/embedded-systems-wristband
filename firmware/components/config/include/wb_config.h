/*
 * Tuning values that are the same on every board, fixed when the firmware is built.
 * Per-board choices (role, LED type) are in menuconfig instead.
 */
#pragma once

/* Ripple: a wristband whose beacons are at or above NEAR gets no delay; at or below FAR
 * it gets the cue's full ripple_delay_ms. In between, the delay grows evenly.
 * Starting values; calibrate by reading RSSI from `status` at known distances. */
#define RIPPLE_RSSI_NEAR_DBM (-10)
#define RIPPLE_RSSI_FAR_DBM (-60)
