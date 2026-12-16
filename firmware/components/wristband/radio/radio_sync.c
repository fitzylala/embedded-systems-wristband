/*
 * Receives conductor packets and keeps the wristband clock in sync.
 * Beacons update the clock and signal strength; accepted cues go to the cue task.
 * Repeated cues are ignored, and a conductor restart resets the old clock state.
 */
#include "radio_sync.h"
#include "band_status.h"
#include "radio_internal.h"

#include <inttypes.h>
#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_now.h"

#include "esp_timer.h"
#include "presence.h"
#include "wb_config.h"


#define RX_QUEUE_LENGTH 8
#define RADIO_TASK_STACK 4096
#define RADIO_TASK_PRIORITY 8
#define RADIO_TASK_CORE 1

/* A large backwards jump in the conductor clock suggests a restart. */
#define RESTART_JUMP_US 1000000ULL

static const char *TAG = "wristband";

static QueueHandle_t rx_queue;
static QueueHandle_t cue_queue;
static QueueHandle_t status_requests;
static TaskHandle_t cue_task_handle;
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
    if (info == NULL || info->rx_ctrl == NULL || info->src_addr == NULL || data == NULL ||
        (len != (int)sizeof(proto_beacon_t) && len != (int)sizeof(proto_cue_t))) {
        return;
    }

    received_packet_t received = {0};
    received.len = (size_t)len;
    memcpy(received.bytes, data, received.len);
    received.rssi = info->rx_ctrl->rssi;
    received.received_at_us = received_at_us;
    memcpy(received.sender, info->src_addr, sizeof(received.sender));
    /* A full queue drops this packet rather than blocking the Wi-Fi task. */
    xQueueSend(rx_queue, &received, 0);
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

    if (beacon.reply_flag) {
        /* Only the newest request matters if the status worker is busy. */
        xQueueOverwrite(status_requests, packet->sender);
    }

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
            radio_handle_cue(&received, &state, cue_queue, cue_task_handle);
        } else if (type == PKT_BEACON) {
            handle_beacon(&received, &state);
        }
    }
}

esp_err_t radio_sync_start(QueueHandle_t output_queue, TaskHandle_t output_task)
{
    cue_queue = output_queue;
    cue_task_handle = output_task;

    rx_queue = xQueueCreate(RX_QUEUE_LENGTH, sizeof(received_packet_t));
    status_requests = xQueueCreate(1, ESP_NOW_ETH_ALEN);
    ESP_RETURN_ON_FALSE(rx_queue && status_requests, ESP_ERR_NO_MEM, TAG, "create queues");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(band_status_task, "band_status", 3072, status_requests, 3,
                                                NULL, RADIO_TASK_CORE) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "create status task");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(radio_task, "radio", RADIO_TASK_STACK, NULL,
                                                RADIO_TASK_PRIORITY, NULL, RADIO_TASK_CORE) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "create radio task");
    return esp_now_register_recv_cb(receive_callback);
}
