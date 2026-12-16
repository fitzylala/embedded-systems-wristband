/* Sends wristband status replies to the conductor. */
#include "band_status.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "esp_now.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "presence.h"
#include "protocol.h"
#include "radio_sync.h"
#include "wb_config.h"
#include "wristband.h"

static const char *TAG = "wristband";
void band_status_task(void *arg)
{
    uint8_t conductor[ESP_NOW_ETH_ALEN];
    uint8_t previous[ESP_NOW_ETH_ALEN] = {0};
    bool have_previous = false;
    uint16_t seq = 0;
    for (;;) {
        if (xQueueReceive((QueueHandle_t)arg, conductor, portMAX_DELAY) != pdTRUE) continue;
        /* Spread replies from the small demo group over the next 80 ms. */
        vTaskDelay(pdMS_TO_TICKS(esp_random() % 81));
        if (have_previous && memcmp(previous, conductor, sizeof(previous)) != 0) {
            esp_now_del_peer(previous);
            have_previous = false;
        }
        if (!esp_now_is_peer_exist(conductor)) {
            esp_now_peer_info_t peer = {0};
            memcpy(peer.peer_addr, conductor, sizeof(conductor));
            peer.channel = ESPNOW_CHANNEL;
            peer.ifidx = WIFI_IF_STA;
            esp_err_t error = esp_now_add_peer(&peer);
            if (error != ESP_OK) {
                ESP_LOGW(TAG, "status peer: %s", esp_err_to_name(error));
                continue;
            }
        }
        memcpy(previous, conductor, sizeof(previous));
        have_previous = true;
        presence_status_t presence = presence_get_status();
        clock_snapshot_t clock = radio_sync_read_clock();
        proto_status_t status = {0};
        proto_header_init(&status.hdr, PKT_STATUS, seq++);
        status.rssi_f = (int8_t)presence.rssi;
        status.state = (uint8_t)presence.state;
        uint32_t offset_low = (uint32_t)clock.offset_us;
        memcpy(&status.offset_us, &offset_low, sizeof(offset_low));
        status.missed_frames = (uint16_t)wristband_get_missed_frames();
        esp_err_t error = esp_now_send(conductor, (const uint8_t *)&status, sizeof(status));
        if (error != ESP_OK) ESP_LOGW(TAG, "status send: %s", esp_err_to_name(error));
    }
}

