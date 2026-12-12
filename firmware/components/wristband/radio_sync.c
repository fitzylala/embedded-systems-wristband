/*
 * Receives conductor packets and keeps the wristband clock in sync.
 * Beacons update the clock and signal strength; accepted cues go to the cue task.
 * Repeated cues are ignored, and a conductor restart resets the old clock state.
 */
#include "radio_sync.h"

#include <inttypes.h>
#include <string.h>

#include "esp_log.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "presence.h"

#define RX_QUEUE_LENGTH 8
#define RADIO_TASK_STACK 4096
#define RADIO_TASK_PRIORITY 8
#define RADIO_TASK_CORE 1
#define RECENT_CUES_LENGTH 16
/* A large backwards jump in the conductor clock suggests a restart. */
#define RESTART_JUMP_US 1000000ULL

static const char *TAG = "wristband";

/* Copy the packet and the measurements taken when it arrived. */
typedef struct {
    uint8_t bytes[sizeof(proto_cue_t)];
    size_t len;
    int8_t rssi;
    int64_t received_at_us;
} received_packet_t;

/* A repeated cue has the same ID and target time as the original. */
typedef struct {
    uint16_t id;
    uint64_t target_time_us;
} cue_key_t;

static QueueHandle_t rx_queue;
static QueueHandle_t cue_queue;
static TaskHandle_t cue_task_handle;
static uint8_t wristband_section;
static portMUX_TYPE clock_lock = portMUX_INITIALIZER_UNLOCKED;
static clock_snapshot_t shared_clock;

clock_snapshot_t radio_sync_read_clock(void)
{
    portENTER_CRITICAL(&clock_lock);
    clock_snapshot_t snapshot = shared_clock;
    portEXIT_CRITICAL(&clock_lock);
    return snapshot;
}

/* ESP-NOW calls this in the Wi-Fi task. Copy the packet and return quickly. */
static void receive_callback(const esp_now_recv_info_t *info,
                             const uint8_t *data, int len)
{
    /* Timestamp before queueing: task scheduling may add extra delay. */
    int64_t received_at_us = esp_timer_get_time();
    if (info == NULL || info->rx_ctrl == NULL || data == NULL ||
        (len != (int)sizeof(proto_beacon_t) && len != (int)sizeof(proto_cue_t))) {
        return;
    }

    received_packet_t received = {0};
    received.len = (size_t)len;
    memcpy(received.bytes, data, received.len);
    received.rssi = info->rx_ctrl->rssi;
    received.received_at_us = received_at_us;
    /* A full queue drops this packet rather than blocking the Wi-Fi task. */
    xQueueSend(rx_queue, &received, 0);
}

/* State used only by the radio task, between received packets. */
typedef struct {
    bool clock_ready;
    uint64_t last_conductor_time_us;
    int64_t filtered_offset_us;
    uint32_t clock_generation;
    cue_key_t recent_cues[RECENT_CUES_LENGTH];
    size_t recent_count;
    size_t next_cue_slot;
    unsigned long beacon_count;
} radio_state_t;

static void handle_cue(const received_packet_t *packet, radio_state_t *state)
{
    proto_cue_t cue;
    memcpy(&cue, packet->bytes, sizeof(cue));
    if ((cue.section_mask & (UINT32_C(1) << wristband_section)) == 0) {
        return;
    }
    cue_key_t key = {cue.cue_id, cue.target_time_us};
    bool duplicate = false;
    for (size_t i = 0; i < state->recent_count; i++) {
        if (state->recent_cues[i].id == key.id &&
            state->recent_cues[i].target_time_us == key.target_time_us) {
            duplicate = true;
            break;
        }
    }
    if (duplicate) {
        return;
    }
    if (!state->clock_ready || cue.target_time_us > INT64_MAX) {
        ESP_LOGW(TAG, "cue=%u dropped: clock not ready or invalid time",
                 (unsigned)cue.cue_id);
        return;
    }
    if (cue.pattern == PATTERN_RIPPLE) {
        uint64_t delay_us = (uint64_t)wristband_section * cue.ripple_step_ms * 1000;
        if (cue.target_time_us > (uint64_t)INT64_MAX - delay_us) {
            ESP_LOGW(TAG, "cue=%u dropped: invalid ripple time", (unsigned)cue.cue_id);
            return;
        }
        cue.target_time_us += delay_us;
        cue.pattern = PATTERN_SOLID;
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
    ESP_LOGI(TAG, "cue=%u pattern=%u RGB=(%u,%u,%u) target=%" PRIu64
             " us duration=%u ms",
             (unsigned)cue.cue_id, (unsigned)cue.pattern,
             (unsigned)cue.r, (unsigned)cue.g, (unsigned)cue.b,
             cue.target_time_us, (unsigned)cue.duration_ms);
}

static void handle_beacon(const received_packet_t *packet, radio_state_t *state)
{
    proto_beacon_t beacon;
    memcpy(&beacon, packet->bytes, sizeof(beacon));
    /* The local timer is signed; reject an unusable clock value. */
    if (beacon.conductor_time_us > INT64_MAX) {
        return;
    }
    presence_record_beacon(packet->rssi, packet->received_at_us);
    /* Offset converts wristband time to conductor time. */
    int64_t offset_us = (int64_t)beacon.conductor_time_us - packet->received_at_us;
    bool restarted = state->clock_ready && beacon.conductor_time_us < state->last_conductor_time_us &&
                     state->last_conductor_time_us - beacon.conductor_time_us > RESTART_JUMP_US;
    if (!state->clock_ready || restarted) {
        state->filtered_offset_us = offset_us;
        state->clock_ready = true;
        if (restarted) {
            /* A restarted conductor may reuse cue IDs. */
            state->recent_count = 0;
            state->next_cue_slot = 0;
            state->clock_generation++;
        }
    } else {
        /* Move approximately one quarter of the way to the new sample. */
        state->filtered_offset_us += offset_us / 4 - state->filtered_offset_us / 4;
    }
    state->last_conductor_time_us = beacon.conductor_time_us;
    portENTER_CRITICAL(&clock_lock);
    shared_clock = (clock_snapshot_t){true, state->filtered_offset_us, state->clock_generation};
    portEXIT_CRITICAL(&clock_lock);
    xTaskNotifyGive(cue_task_handle);
    state->beacon_count++;

    /* Report the first beacon, then about once a second. */
    if (state->beacon_count == 1 || state->beacon_count % 10 == 0) {
        ESP_LOGI(TAG, "beacons=%lu seq=%u RSSI=%d dBm offset=%" PRId64
                 " us filtered=%" PRId64 " us",
                 state->beacon_count, (unsigned)beacon.hdr.seq, (int)packet->rssi,
                 offset_us, state->filtered_offset_us);
    }
}

static void radio_task(void *arg)
{
    radio_state_t state = {0};
    received_packet_t received;

    for (;;) {
        /* Sleep until the callback puts a packet in the queue. */
        if (xQueueReceive(rx_queue, &received, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        proto_type_t type;
        if (!proto_validate(received.bytes, received.len, &type)) {
            continue;
        }
        if (type == PKT_CUE) {
            handle_cue(&received, &state);
        } else if (type == PKT_BEACON) {
            handle_beacon(&received, &state);
        }
    }
}

esp_err_t radio_sync_start(QueueHandle_t output_queue, TaskHandle_t output_task, uint8_t section)
{
    cue_queue = output_queue;
    cue_task_handle = output_task;
    wristband_section = section;

    rx_queue = xQueueCreate(RX_QUEUE_LENGTH, sizeof(received_packet_t));
    if (rx_queue == NULL) return ESP_ERR_NO_MEM;

    TaskHandle_t radio_task_handle;
    if (xTaskCreatePinnedToCore(radio_task, "radio", RADIO_TASK_STACK, NULL,
                                RADIO_TASK_PRIORITY, &radio_task_handle, RADIO_TASK_CORE) != pdPASS) {
        vQueueDelete(rx_queue);
        return ESP_ERR_NO_MEM;
    }

    esp_err_t error = esp_now_register_recv_cb(receive_callback);
    if (error != ESP_OK) {
        vTaskDelete(radio_task_handle);
        vQueueDelete(rx_queue);
    }
    return error;
}
