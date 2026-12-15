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
