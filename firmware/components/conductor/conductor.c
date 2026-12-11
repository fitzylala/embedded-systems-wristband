#include "conductor.h"

#include <string.h>

#include "driver/gptimer.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "protocol.h"

static const char *TAG = "conductor";

#define BEACON_PERIOD_US 100000 /* 100 ms */
#define TIMER_RES_HZ 1000000    /* 1 tick = 1 us */

#define BROADCASTER_PRIO 10
#define BROADCASTER_CORE 1
#define BROADCASTER_STACK 4096

static const uint8_t BROADCAST_MAC[ESP_NOW_ETH_ALEN] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

/* Beacon timer ISR: only wakes the broadcaster task. */
static bool IRAM_ATTR beacon_timer_isr(gptimer_handle_t timer,
                                       const gptimer_alarm_event_data_t *edata,
                                       void *user_ctx)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR((TaskHandle_t)user_ctx, &woken);
    return woken == pdTRUE; /* yield on ISR exit if the task should run now */
}

/* Set up the 100 ms timer. Called from the broadcaster task, so the
 * interrupt is allocated on the same core (core 1). */
static void beacon_timer_start(void)
{
    gptimer_handle_t timer;
    const gptimer_config_t cfg = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = TIMER_RES_HZ,
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&cfg, &timer));

    const gptimer_event_callbacks_t cbs = {.on_alarm = beacon_timer_isr};
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(timer, &cbs, xTaskGetCurrentTaskHandle()));

    const gptimer_alarm_config_t alarm = {
        .alarm_count = BEACON_PERIOD_US,
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_set_alarm_action(timer, &alarm));
    ESP_ERROR_CHECK(gptimer_enable(timer));
    ESP_ERROR_CHECK(gptimer_start(timer));
}

static void broadcaster_task(void *arg)
{
    uint16_t seq = 0;
    uint32_t sent = 0, send_errors = 0, overruns = 0;

    beacon_timer_start();

    for (;;) {
        /* Returns how many timer ticks arrived since the last wake. */
        uint32_t ticks = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (ticks > 1) {
            overruns += ticks - 1;
        }

        proto_beacon_t beacon;
        proto_header_init(&beacon.hdr, PKT_BEACON, seq++);
        beacon.conductor_time_us = (uint64_t)esp_timer_get_time();
        beacon.flags = 0;

        if (esp_now_send(BROADCAST_MAC, (const uint8_t *)&beacon, sizeof(beacon)) == ESP_OK) {
            sent++;
        } else {
            send_errors++;
        }

        if (seq % 10 == 0) { /* once a second */
            ESP_LOGI(TAG, "beacons sent %lu, errors %lu, overruns %lu",
                     (unsigned long)sent, (unsigned long)send_errors, (unsigned long)overruns);
        }
    }
}

esp_err_t conductor_start(void)
{
    /* ESP-NOW only sends to known peers, so register the broadcast address. */
    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, BROADCAST_MAC, ESP_NOW_ETH_ALEN);
    peer.channel = ESPNOW_CHANNEL;
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    ESP_RETURN_ON_ERROR(esp_now_add_peer(&peer), TAG, "add broadcast peer");

    BaseType_t ok = xTaskCreatePinnedToCore(broadcaster_task, "broadcaster", BROADCASTER_STACK,
                                            NULL, BROADCASTER_PRIO, NULL, BROADCASTER_CORE);
    ESP_RETURN_ON_FALSE(ok == pdPASS, ESP_ERR_NO_MEM, TAG, "create broadcaster task");

    ESP_LOGI(TAG, "started: beacon every %d ms", BEACON_PERIOD_US / 1000);
    return ESP_OK;
}
