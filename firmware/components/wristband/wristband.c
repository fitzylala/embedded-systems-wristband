#include "wristband.h"

#include <inttypes.h>
#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "protocol.h"

static const char *TAG = "wristband";

#define RX_QUEUE_LENGTH 8
#define RADIO_TASK_STACK 4096
#define RADIO_TASK_PRIORITY 8
#define RADIO_TASK_CORE 1
#define RECENT_CUES_LENGTH 16
/* A large backwards jump in the conductor clock suggests a restart. */
#define RESTART_JUMP_US 1000000ULL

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

static void radio_task(void *arg)
{
    unsigned long count = 0;
    received_packet_t received;
    bool clock_ready = false;
    uint64_t last_conductor_time_us = 0;
    int64_t filtered_offset_us = 0;
    cue_key_t recent_cues[RECENT_CUES_LENGTH];
    size_t recent_count = 0;
    size_t next_cue_slot = 0;

    for (;;) {
        /* Sleep until the callback puts a packet in the queue. */
        if (xQueueReceive(rx_queue, &received, portMAX_DELAY) == pdTRUE) {
            proto_type_t type;
            if (!proto_validate(received.bytes, received.len, &type)) {
                continue;
            }

            if (type == PKT_CUE) {
                proto_cue_t cue;
                memcpy(&cue, received.bytes, sizeof(cue));
                bool duplicate = false;
                for (size_t i = 0; i < recent_count; i++) {
                    if (recent_cues[i].id == cue.cue_id &&
                        recent_cues[i].target_time_us == cue.target_time_us) {
                        duplicate = true;
                        break;
                    }
                }
                if (duplicate) {
                    continue;
                }
                recent_cues[next_cue_slot] = (cue_key_t){cue.cue_id, cue.target_time_us};
                next_cue_slot = (next_cue_slot + 1) % RECENT_CUES_LENGTH;
                if (recent_count < RECENT_CUES_LENGTH) {
                    recent_count++;
                }
                ESP_LOGI(TAG, "cue=%u pattern=%u RGB=(%u,%u,%u) target=%" PRIu64
                         " us duration=%u ms",
                         (unsigned)cue.cue_id, (unsigned)cue.pattern,
                         (unsigned)cue.r, (unsigned)cue.g, (unsigned)cue.b,
                         cue.target_time_us, (unsigned)cue.duration_ms);
                continue;
            }
            if (type != PKT_BEACON) {
                continue;
            }

            proto_beacon_t beacon;
            memcpy(&beacon, received.bytes, sizeof(beacon));
            /* The local timer is signed; reject an unusable clock value. */
            if (beacon.conductor_time_us > INT64_MAX) {
                continue;
            }
            int64_t offset_us = (int64_t)beacon.conductor_time_us - received.received_at_us;
            bool restarted = clock_ready && beacon.conductor_time_us < last_conductor_time_us &&
                             last_conductor_time_us - beacon.conductor_time_us > RESTART_JUMP_US;
            if (!clock_ready || restarted) {
                filtered_offset_us = offset_us;
                clock_ready = true;
                if (restarted) {
                    /* A restarted conductor may reuse cue IDs. */
                    recent_count = 0;
                    next_cue_slot = 0;
                }
            } else {
                /* Move approximately one quarter of the way to the new sample. */
                filtered_offset_us += offset_us / 4 - filtered_offset_us / 4;
            }
            last_conductor_time_us = beacon.conductor_time_us;
            count++;

            /* Report the first beacon, then about once a second. */
            if (count == 1 || count % 10 == 0) {
                ESP_LOGI(TAG, "beacons=%lu seq=%u RSSI=%d dBm offset=%" PRId64
                         " us filtered=%" PRId64 " us",
                         count, (unsigned)beacon.hdr.seq, (int)received.rssi,
                         offset_us, filtered_offset_us);
            }
        }
    }
}

esp_err_t wristband_start(void)
{
    rx_queue = xQueueCreate(RX_QUEUE_LENGTH, sizeof(received_packet_t));
    ESP_RETURN_ON_FALSE(rx_queue != NULL, ESP_ERR_NO_MEM, TAG, "create receive queue");

    TaskHandle_t task = NULL;
    if (xTaskCreatePinnedToCore(radio_task, "radio", RADIO_TASK_STACK, NULL,
                                RADIO_TASK_PRIORITY, &task, RADIO_TASK_CORE) != pdPASS) {
        vQueueDelete(rx_queue);
        rx_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = esp_now_register_recv_cb(receive_callback);
    if (err != ESP_OK) {
        vTaskDelete(task);
        vQueueDelete(rx_queue);
        rx_queue = NULL;
        return err;
    }

    ESP_LOGI(TAG, "Listening for beacons and cues on channel %d", ESPNOW_CHANNEL);
    return ESP_OK;
}
