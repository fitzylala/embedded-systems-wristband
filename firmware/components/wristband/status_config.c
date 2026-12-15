/*
 * Handles serial status and load-test commands on the wristband.
 * The optional load task helps check whether frame timing holds under load.
 */
#include "status_config.h"

#include <stdbool.h>
#include <inttypes.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "presence.h"
#include "radio_sync.h"
#include "sdkconfig.h"
#include "wristband.h"

static const char *TAG = "status";
static TaskHandle_t load_task_handle;

static void show_status(void)
{
    presence_status_t presence = presence_get_status();
    clock_snapshot_t clock = radio_sync_read_clock();
    if (clock.ready) {
        ESP_LOGI(TAG, "state=%s RSSI=%ld dBm offset=%" PRId64 " us missed=%" PRIu32,
                 presence_state_name(presence.state), (long)presence.rssi,
                 clock.offset_us, wristband_get_missed_frames());
    } else {
        ESP_LOGI(TAG, "state=%s RSSI=%ld dBm clock=waiting missed=%" PRIu32,
                 presence_state_name(presence.state), (long)presence.rssi,
                 wristband_get_missed_frames());
    }
}

static void load_task(void *arg)
{
    bool running = false;
    uint32_t command;
    for (;;) {
        /* When running, pause for one tick so the idle task can also run. */
        if (xTaskNotifyWait(0, UINT32_MAX, &command, running ? 1 : portMAX_DELAY) == pdTRUE) {
            running = command != 0;
        }
        if (running) {
            /* Keep this low-priority task busy for 100 ms. */
            int64_t busy_until_us = esp_timer_get_time() + 100000;
            while (esp_timer_get_time() < busy_until_us) { }
        }
    }
}

static void handle_command(char *line)
{
    if (strcmp(line, "status") == 0) {
        show_status();
    } else if (strcmp(line, "load on") == 0 || strcmp(line, "load off") == 0) {
        bool enable = strcmp(line, "load on") == 0;
        if (enable && load_task_handle == NULL &&
            xTaskCreatePinnedToCore(load_task, "load", 2048, NULL, 1, &load_task_handle, 1) != pdPASS) {
            ESP_LOGE(TAG, "could not start load task");
            return;
        }
        if (load_task_handle != NULL) {
            xTaskNotify(load_task_handle, enable, eSetValueWithOverwrite);
        }
        ESP_LOGI(TAG, "load %s", enable ? "on" : "off");
    } else {
        ESP_LOGI(TAG, "commands: status, load on/off");
    }
}

static void status_task(void *arg)
{
    char line[32];
    size_t length = 0;
    bool too_long = false;
    for (;;) {
        uint8_t character;
        if (uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, &character, 1, portMAX_DELAY) != 1) continue;
        if (character == '\r' || character == '\n') {
            if (too_long) {
                ESP_LOGW(TAG, "command too long");
            } else if (length > 0) {
                line[length] = '\0';
                handle_command(line);
            }
            length = 0;
            too_long = false;
        } else if (!too_long && length < sizeof(line) - 1) {
            line[length++] = (char)character;
        } else {
            too_long = true;
        }
    }
}

esp_err_t status_config_start(void)
{
    esp_err_t error = uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 256, 0, 0, NULL, 0);
    if (error != ESP_OK) return error;
    if (xTaskCreatePinnedToCore(status_task, "status", 4096, NULL, 2, NULL, 0) != pdPASS) {
        uart_driver_delete(CONFIG_ESP_CONSOLE_UART_NUM);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "commands: status, load on/off");
    return ESP_OK;
}
