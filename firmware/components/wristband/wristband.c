#include "wristband.h"

#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_now.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "protocol.h"

static const char *TAG = "wristband";

#define RX_QUEUE_LENGTH 8
#define RADIO_TASK_STACK 4096
#define RADIO_TASK_PRIORITY 8
#define RADIO_TASK_CORE 1

/* Each queue item owns its copy of the packet and its signal strength. */
typedef struct {
    uint8_t bytes[sizeof(proto_beacon_t)];
    int8_t rssi;
} received_beacon_t;

static QueueHandle_t rx_queue;

/* ESP-NOW calls this in the Wi-Fi task. Copy the packet and return quickly. */
static void receive_callback(const esp_now_recv_info_t *info,
                             const uint8_t *data, int len)
{
    if (info == NULL || info->rx_ctrl == NULL || data == NULL ||
        len != (int)sizeof(proto_beacon_t)) {
        return;
    }

    received_beacon_t received;
    memcpy(received.bytes, data, sizeof(received.bytes));
    received.rssi = info->rx_ctrl->rssi;
    /* A full queue drops this packet rather than blocking the Wi-Fi task. */
    xQueueSend(rx_queue, &received, 0);
}

static void radio_task(void *arg)
{
    unsigned long count = 0;
    received_beacon_t received;

    for (;;) {
        /* Sleep until the callback puts a packet in the queue. */
        if (xQueueReceive(rx_queue, &received, portMAX_DELAY) == pdTRUE) {
            proto_type_t type;
            if (!proto_validate(received.bytes, sizeof(received.bytes), &type) ||
                type != PKT_BEACON) {
                continue;
            }

            proto_beacon_t beacon;
            memcpy(&beacon, received.bytes, sizeof(beacon));
            count++;

            /* Report the first beacon, then about once a second. */
            if (count == 1 || count % 10 == 0) {
                ESP_LOGI(TAG, "beacons=%lu seq=%u RSSI=%d dBm",
                         count, (unsigned)beacon.hdr.seq, (int)received.rssi);
            }
        }
    }
}

esp_err_t wristband_start(void)
{
    rx_queue = xQueueCreate(RX_QUEUE_LENGTH, sizeof(received_beacon_t));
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

    ESP_LOGI(TAG, "Listening for beacons on channel %d", ESPNOW_CHANNEL);
    return ESP_OK;
}
