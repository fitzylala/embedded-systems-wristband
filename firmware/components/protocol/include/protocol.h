/*
 * Radio protocol shared by the conductor and the wristbands.
 *
 * Every ESP-NOW packet is a packed little-endian struct that starts with
 * proto_header_t. The ESP32 is little-endian, so the structs can be sent
 * and received as raw bytes with no conversion. See docs/wristband-spec.md,
 * "Protocols", for the field definitions.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Wi-Fi channel shared by every board (1-13). The conductor never joins an
 * access point in version 1, so nothing else changes it. */
#define ESPNOW_CHANNEL 1

/* First byte of every packet, to drop non-protocol ESP-NOW traffic quickly. */
#define PROTO_MAGIC 0xB5

/* Identifies our conductor, so other teams' packets are ignored. */
#define PROTO_CONDUCTOR_ID 0x4447

/* Beacon flags */
#define BEACON_FLAG_STATUS_REQ 0x01 /* bit 0: wristbands reply with STATUS */

typedef enum {
    PKT_BEACON = 1,
    PKT_CUE = 2,
    PKT_STATUS = 3,
} proto_type_t;

/* Light pattern carried by a CUE */
typedef enum {
    PATTERN_OFF = 0,
    PATTERN_SOLID = 1,  /* colour for duration_ms */
    PATTERN_FLASH = 2,  /* blink colour for duration_ms */
    PATTERN_RIPPLE = 3, /* solid, delayed by section * ripple_step_ms */
} proto_pattern_t;

/* Wristband presence state, reported in STATUS */
typedef enum {
    PRESENCE_OUT = 0,
    PRESENCE_IN = 1,
    PRESENCE_LEAVING = 2,
} proto_presence_t;

typedef struct __attribute__((packed)) {
    uint8_t magic;         /* PROTO_MAGIC */
    uint8_t type;          /* proto_type_t */
    uint16_t conductor_id; /* PROTO_CONDUCTOR_ID */
    uint16_t seq;          /* per-sender sequence number, wraps */
} proto_header_t;

/* Conductor -> all, every 100 ms. Carries the clock and drives presence. */
typedef struct __attribute__((packed)) {
    proto_header_t hdr;
    uint64_t conductor_time_us; /* conductor esp_timer_get_time() at send */
    uint8_t flags;              /* BEACON_FLAG_* */
} proto_beacon_t;

/* Conductor -> all, sent 3-5 times. "Do this at target_time_us." */
typedef struct __attribute__((packed)) {
    proto_header_t hdr;
    uint16_t cue_id;         /* same for every repeat, used to de-duplicate */
    uint64_t target_time_us; /* in conductor time */
    uint8_t pattern;         /* proto_pattern_t */
    uint8_t r, g, b;         /* logical colour, before per-backend correction */
    uint32_t section_mask;   /* bit n set = section n plays this cue */
    uint16_t ripple_step_ms; /* per-section delay for PATTERN_RIPPLE */
    uint16_t duration_ms;
} proto_cue_t;

/* Wristband -> conductor (unicast), only when a beacon requests it. */
typedef struct __attribute__((packed)) {
    proto_header_t hdr;
    uint16_t device_id;
    int8_t rssi_f;          /* filtered RSSI, dBm */
    uint8_t state;          /* proto_presence_t */
    int32_t offset_us;      /* low 32 bits of the clock offset */
    uint16_t missed_frames;
} proto_status_t;

/* Sizes are part of the protocol: fail the build if a struct changes. */
_Static_assert(sizeof(proto_header_t) == 6, "header must be 6 bytes");
_Static_assert(sizeof(proto_beacon_t) == 15, "BEACON must be 15 bytes");
_Static_assert(sizeof(proto_cue_t) == 28, "CUE must be 28 bytes");
_Static_assert(sizeof(proto_status_t) == 16, "STATUS must be 16 bytes");

/* Fill in a header with the magic byte and our conductor ID. */
void proto_header_init(proto_header_t *hdr, proto_type_t type, uint16_t seq);

/*
 * Check a received packet: length, magic byte, conductor ID, and that the
 * length matches its type. On success, writes the type to *type_out and
 * returns true; the caller can then cast data to the matching struct.
 */
bool proto_validate(const uint8_t *data, size_t len, proto_type_t *type_out);

