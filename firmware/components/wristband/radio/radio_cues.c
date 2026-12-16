/* Validates, de-duplicates and queues incoming cues. */
#include "radio_internal.h"
#include "radio_sync.h"

#include <inttypes.h>
#include <string.h>
#include "esp_log.h"
#include "presence.h"
#include "wb_config.h"

static const char *TAG = "wristband";
/* How long this wristband waits before showing a ripple cue: the weaker its
 * signal from the conductor, the longer. */
static uint64_t ripple_delay_us(uint16_t ripple_delay_ms)
{
    int32_t span_db = RIPPLE_NO_DELAY_DBM - RIPPLE_FULL_DELAY_DBM;
    int32_t weaker_db = RIPPLE_NO_DELAY_DBM - presence_get_status().rssi;
    if (weaker_db < 0) weaker_db = 0;
    if (weaker_db > span_db) weaker_db = span_db;
    return (uint64_t)ripple_delay_ms * 1000 * (uint64_t)weaker_db / (uint64_t)span_db;
}

void radio_handle_cue(const received_packet_t *packet, radio_state_t *state, QueueHandle_t cue_queue, TaskHandle_t cue_task_handle)
{
    proto_cue_t cue;
    memcpy(&cue, packet->bytes, sizeof(cue));
    cue_key_t key = {cue.cue_id, cue.target_time_us};
    for (size_t i = 0; i < state->recent_count; i++) {
        if (state->recent_cues[i].id == key.id &&
            state->recent_cues[i].target_time_us == key.target_time_us) {
            return;
        }
    }
    if (!state->clock_ready || cue.target_time_us > INT64_MAX) {
        ESP_LOGW(TAG, "cue=%u dropped: clock not ready or invalid time",
                 (unsigned)cue.cue_id);
        return;
    }
    if (cue.ripple_delay_ms > 0) {
        /* The duplicate key above keeps the original time, so repeats still match. */
        uint64_t delay_us = ripple_delay_us(cue.ripple_delay_ms);
        if (cue.target_time_us > (uint64_t)INT64_MAX - delay_us) {
            ESP_LOGW(TAG, "cue=%u dropped: invalid ripple time", (unsigned)cue.cue_id);
            return;
        }
        cue.target_time_us += delay_us;
    }
    queued_cue_t queued = {.cue = cue, .clock_generation = state->clock_generation};
    if (xQueueSend(cue_queue, &queued, 0) != pdTRUE) {
        ESP_LOGW(TAG, "cue=%u dropped: cue queue full", (unsigned)cue.cue_id);
        return;
    }
    xTaskNotifyGive(cue_task_handle);
    /* Keep the last 16 accepted cue keys in a circular buffer. */
    state->recent_cues[state->next_cue_slot] = key;
    state->next_cue_slot = (state->next_cue_slot + 1) % RECENT_CUES_LENGTH;
    if (state->recent_count < RECENT_CUES_LENGTH) {
        state->recent_count++;
    }
    ESP_LOGI(TAG, "cue=%u RGB=(%u,%u,%u) target=%" PRIu64
             " us duration=%u ms",
             (unsigned)cue.cue_id,
             (unsigned)cue.r, (unsigned)cue.g, (unsigned)cue.b,
             cue.target_time_us, (unsigned)cue.duration_ms);
}

