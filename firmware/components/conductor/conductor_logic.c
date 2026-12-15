#include "conductor_logic.h"

#include <inttypes.h>
#include <limits.h>
#include <stdarg.h>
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

bool host_format_band(char *buffer, size_t size, const status_report_t *report)
{
    proto_type_t type;
    if (!report || !proto_validate((const uint8_t *)&report->status, sizeof(report->status), &type) ||
        type != PKT_STATUS || report->status.state > PRESENCE_LEAVING) return false;
    const proto_status_t *status = &report->status;
    const char *state = status->state == PRESENCE_IN ? "IN" :
                        status->state == PRESENCE_LEAVING ? "LEAVING" : "OUT";
    int written = snprintf(buffer, size,
        "{\"type\":\"band\",\"dev\":\"%02X%02X%02X%02X%02X%02X\",\"rssi\":%d,\"state\":\"%s\","
        "\"offset_us\":%" PRId32 ",\"missed\":%u}",
        report->device_id[0], report->device_id[1], report->device_id[2],
        report->device_id[3], report->device_id[4], report->device_id[5],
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

bool band_list_update(band_list_t *list, const status_report_t *report, int64_t now_us)
{
    unsigned i = 0;
    while (i < list->count &&
           memcmp(list->bands[i].device_id, report->device_id, DEVICE_ID_SIZE) != 0) i++;
    if (i == MAX_BANDS) return false;
    bool is_new = i == list->count;
    if (is_new) list->count++;
    bool changed = is_new || list->bands[i].state != report->status.state;
    memcpy(list->bands[i].device_id, report->device_id, DEVICE_ID_SIZE);
    list->bands[i].state = report->status.state;
    list->bands[i].seen_us = now_us;
    return changed;
}

bool band_list_remove_quiet(band_list_t *list, int64_t now_us, uint8_t device_id[DEVICE_ID_SIZE])
{
    for (unsigned i = 0; i < list->count; i++) {
        if (now_us - list->bands[i].seen_us < BAND_QUIET_US) continue;
        memcpy(device_id, list->bands[i].device_id, DEVICE_ID_SIZE);
        list->bands[i] = list->bands[--list->count];
        return true;
    }
    return false;
}

unsigned device_short_id(const uint8_t device_id[DEVICE_ID_SIZE])
{
    return ((unsigned)device_id[DEVICE_ID_SIZE - 2] << 8) | device_id[DEVICE_ID_SIZE - 1];
}

void event_line_add(event_line_t *line, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(line->event, sizeof(line->event), format, args);
    va_end(args);
}

void event_line_warn(event_line_t *line, int64_t now_us, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(line->warning, sizeof(line->warning), format, args);
    va_end(args);
    /* It is also the newest event, so it stays until something else happens. */
    memcpy(line->event, line->warning, sizeof(line->event));
    line->warning_until_us = now_us + WARNING_HOLD_US;
}

const char *event_line_text(const event_line_t *line, int64_t now_us)
{
    return now_us < line->warning_until_us ? line->warning : line->event;
}

void lcd_format_status(char text[LCD_TEXT_SIZE], bool running, bool host, unsigned bands)
{
    snprintf(text, LCD_TEXT_SIZE, "%s Host:%s B:%u", running ? "RUN" : "OFF",
             host ? "OK" : "--", bands);
}

const char *lcd_pattern_name(uint8_t pattern)
{
    switch (pattern) {
    case PATTERN_OFF: return "OFF";
    case PATTERN_SOLID: return "SOLID";
    case PATTERN_RIPPLE: return "RIPPLE";
    default: return "?";
    }
}

/* Shorter than the names in host_format_band, to fit the LCD. */
const char *lcd_presence_name(uint8_t state)
{
    switch (state) {
    case PRESENCE_IN: return "IN";
    case PRESENCE_LEAVING: return "LEAVE";
    default: return "OUT";
    }
}
