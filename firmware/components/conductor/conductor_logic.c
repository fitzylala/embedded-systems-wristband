#include "conductor_logic.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"

bool host_prepare_cue(proto_cue_t *cue, uint16_t id, uint32_t delay_ms,
                      uint64_t received_at_us, size_t queued)
{
    /* Reserve 60 ms per cue (three broadcasts), including the active and new cue. */
    if (delay_ms < 200 || delay_ms > 10000 || queued >= 8 ||
        (queued + 2) * 60 >= delay_ms ||
        received_at_us > (uint64_t)INT64_MAX - (uint64_t)delay_ms * 1000) return false;
    cue->cue_id = id;
    cue->target_time_us = received_at_us + (uint64_t)delay_ms * 1000;
    return true;
}

static bool integer(const cJSON *item, int min, int max, int *out)
{
    if (!cJSON_IsNumber(item) || item->valuedouble < min || item->valuedouble > max ||
        item->valuedouble != (double)item->valueint) return false;
    *out = item->valueint;
    return true;
}

static const char *parse_cue(const cJSON *root, host_command_t *command)
{
    const cJSON *pattern = cJSON_GetObjectItemCaseSensitive(root, "pattern");
    if (!cJSON_IsString(pattern)) return "invalid pattern";
    if (strcmp(pattern->valuestring, "off") == 0) command->cue.pattern = PATTERN_OFF;
    else if (strcmp(pattern->valuestring, "solid") == 0) command->cue.pattern = PATTERN_SOLID;
    else if (strcmp(pattern->valuestring, "ripple") == 0) command->cue.pattern = PATTERN_RIPPLE;
    else return "unsupported pattern";

    const cJSON *rgb = cJSON_GetObjectItemCaseSensitive(root, "rgb");
    if (!cJSON_IsArray(rgb) || cJSON_GetArraySize(rgb) != 3) return "invalid rgb";
    int color[3];
    for (int i = 0; i < 3; i++) {
        if (!integer(cJSON_GetArrayItem(rgb, i), 0, 255, &color[i])) return "invalid rgb";
    }
    command->cue.r = color[0];
    command->cue.g = color[1];
    command->cue.b = color[2];
    const cJSON *sections = cJSON_GetObjectItemCaseSensitive(root, "sections");
    if (!cJSON_IsArray(sections) || cJSON_GetArraySize(sections) == 0 ||
        cJSON_GetArraySize(sections) > 32) return "invalid sections";
    const cJSON *section;
    cJSON_ArrayForEach(section, sections) {
        int n;
        if (!integer(section, 0, 31, &n)) return "invalid sections";
        command->cue.section_mask |= UINT32_C(1) << n;
    }
    int value;
    if (!integer(cJSON_GetObjectItemCaseSensitive(root, "delay_ms"), 200, 10000, &value))
        return "delay_ms must be 200-10000";
    command->delay_ms = value;
    command->cue.ripple_step_ms = 150;
    command->cue.duration_ms = 1000;
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, "ripple_step_ms");
    if (item) {
        if (!integer(item, 0, UINT16_MAX, &value)) return "invalid ripple_step_ms";
        command->cue.ripple_step_ms = value;
    }
    item = cJSON_GetObjectItemCaseSensitive(root, "duration_ms");
    if (item) {
        if (!integer(item, 0, UINT16_MAX, &value)) return "invalid duration_ms";
        command->cue.duration_ms = value;
    }
    return NULL;
}

const char *host_command_parse(const char *line, host_command_t *command)
{
    *command = (host_command_t){0};
    cJSON *root = cJSON_ParseWithOpts(line, NULL, true);
    if (!cJSON_IsObject(root)) { cJSON_Delete(root); return "invalid JSON object"; }
    int id;
    if (integer(cJSON_GetObjectItemCaseSensitive(root, "id"), 1, INT_MAX, &id)) {
        command->has_id = true;
        command->id = (uint32_t)id;
    }
    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(root, "cmd");
    const char *error = NULL;
    if (!cJSON_IsString(cmd)) error = "invalid command";
    else if (strcmp(cmd->valuestring, "heartbeat") == 0) command->type = COMMAND_HEARTBEAT;
    else if (!command->has_id) error = "missing or invalid id";
    else if (strcmp(cmd->valuestring, "start") == 0) command->type = COMMAND_START;
    else if (strcmp(cmd->valuestring, "stop") == 0) command->type = COMMAND_STOP;
    else if (strcmp(cmd->valuestring, "cue") == 0) {
        command->type = COMMAND_CUE;
        error = parse_cue(root, command);
    } else if (strcmp(cmd->valuestring, "set") == 0) {
        command->type = COMMAND_SET;
        const cJSON *param = cJSON_GetObjectItemCaseSensitive(root, "param");
        if (!cJSON_IsString(param) || strcmp(param->valuestring, "tx_power") != 0 ||
            !integer(cJSON_GetObjectItemCaseSensitive(root, "value"), 2, 20, &command->tx_power))
            error = "invalid tx_power";
    } else error = "unknown command";
    cJSON_Delete(root);
    return error;
}

bool host_format_band(char *buffer, size_t size, const proto_status_t *status)
{
    proto_type_t type;
    if (!status || !proto_validate((const uint8_t *)status, sizeof(*status), &type) ||
        type != PKT_STATUS || status->state > PRESENCE_LEAVING) return false;
    const char *state = status->state == PRESENCE_IN ? "IN" :
                        status->state == PRESENCE_LEAVING ? "LEAVING" : "OUT";
    int written = snprintf(buffer, size,
        "{\"type\":\"band\",\"dev\":\"%04X\",\"rssi\":%d,\"state\":\"%s\","
        "\"offset_us\":%" PRId32 ",\"missed\":%u}", (unsigned)status->device_id,
        (int)status->rssi_f, state, status->offset_us, (unsigned)status->missed_frames);
    return written >= 0 && (size_t)written < size;
}

void show_state_init(show_state_t *state)
{
    *state = (show_state_t){.running = true, .fallback = true};
}

bool show_state_heartbeat(show_state_t *state, int64_t now_us)
{
    bool reconnected = !state->host;
    state->heartbeat_us = now_us;
    state->host = true;
    if (reconnected && state->fallback) {
        state->running = false;
        state->fallback = false;
    }
    return reconnected;
}

bool show_state_check_timeout(show_state_t *state, int64_t now_us)
{
    if (!state->host || now_us - state->heartbeat_us < 3000000) return false;
    state->host = false;
    state->fallback = true;
    state->running = true;
    return true;
}

void show_state_set_running(show_state_t *state, bool running)
{
    state->running = running;
    state->fallback = false;
}
