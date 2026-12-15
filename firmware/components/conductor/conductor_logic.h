#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "protocol.h"

typedef enum {
    COMMAND_HEARTBEAT,
    COMMAND_START,
    COMMAND_STOP,
    COMMAND_CUE,
    COMMAND_SET,
} command_type_t;
typedef struct {
    command_type_t type;
    bool has_id;
    uint32_t id;
    proto_cue_t cue;
    uint32_t delay_ms;
    int tx_power;
} host_command_t;

/* On failure, has_id is retained when a valid ID was available for an ack. */
const char *host_command_parse(const char *line, host_command_t *command);
bool host_prepare_cue(proto_cue_t *cue, uint16_t id, uint32_t delay_ms,
                      uint64_t received_at_us, size_t queued);

bool host_format_band(char *buffer, size_t size, const proto_status_t *status);

typedef struct {
    bool host, running, fallback;
    int64_t heartbeat_us;
} show_state_t;

void show_state_init(show_state_t *state);
bool show_state_heartbeat(show_state_t *state, int64_t now_us);
bool show_state_check_timeout(show_state_t *state, int64_t now_us);
void show_state_set_running(show_state_t *state, bool running);

/* ---- Wristbands that have reported. Start with all zeros. ---- */
#define MAX_BANDS 32
#define BAND_QUIET_US 10000000LL /* same as BAND_STALE_S in the host app */

typedef struct {
    struct {
        uint16_t device_id;
        uint8_t state; /* proto_presence_t */
        int64_t seen_us;
    } bands[MAX_BANDS];
    unsigned count;
} band_list_t;

/* Record a report. Returns true if the wristband is new or changed state. */
bool band_list_update(band_list_t *list, const proto_status_t *status, int64_t now_us);
/* Remove one wristband that has gone quiet. Returns false if there are none. */
bool band_list_remove_quiet(band_list_t *list, int64_t now_us, uint16_t *device_id);

/* ---- Text for the 16x2 LCD ---- */
#define LCD_TEXT_SIZE 17             /* 16 characters and the terminator */
#define WARNING_HOLD_US 3000000LL

/* The bottom line: the newest event, or a warning for its first 3 s. */
typedef struct {
    char event[LCD_TEXT_SIZE];
    char warning[LCD_TEXT_SIZE];
    int64_t warning_until_us;
} event_line_t;

void event_line_add(event_line_t *line, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
void event_line_warn(event_line_t *line, int64_t now_us, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
const char *event_line_text(const event_line_t *line, int64_t now_us);

void lcd_format_status(char text[LCD_TEXT_SIZE], bool running, bool host, unsigned bands);
const char *lcd_pattern_name(uint8_t pattern);
const char *lcd_presence_name(uint8_t state);
