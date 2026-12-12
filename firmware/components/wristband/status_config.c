/*
 * Handles serial status, section and load-test commands on the wristband.
 * A saved section is stored in NVS and becomes active after a restart.
 * The optional load task helps check whether frame timing holds under load.
 */
#include "status_config.h"

#include <stdbool.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "presence.h"
#include "radio_sync.h"
#include "sdkconfig.h"
#include "wristband.h"

static const char *TAG = "status";
static uint8_t active_section;
static TaskHandle_t load_task_handle;

esp_err_t status_config_load(uint8_t *section)
{
    *section = CONFIG_WB_SECTION;
    nvs_handle_t nvs;
    esp_err_t error = nvs_open("wristband", NVS_READONLY, &nvs);
    if (error == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (error != ESP_OK) return error;

    uint8_t saved;
    error = nvs_get_u8(nvs, "section", &saved);
    nvs_close(nvs);
    if (error == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
    if (error != ESP_OK) return error;
    if (saved <= 31) *section = saved;
    else ESP_LOGW(TAG, "invalid saved section; using configured default");
    return ESP_OK;
}

static esp_err_t save_section(uint8_t section)
{
    nvs_handle_t nvs;
    esp_err_t error = nvs_open("wristband", NVS_READWRITE, &nvs);
    if (error != ESP_OK) return error;
    error = nvs_set_u8(nvs, "section", section);
    if (error == ESP_OK) error = nvs_commit(nvs);
    nvs_close(nvs);
    return error;
}

static void show_status(void)
{
    presence_status_t presence = presence_get_status();
    clock_snapshot_t clock = radio_sync_read_clock();
    if (clock.ready) {
        ESP_LOGI(TAG, "section=%u state=%s RSSI=%ld dBm offset=%" PRId64 " us missed=%" PRIu32,
                 (unsigned)active_section, presence_state_name(presence.state), (long)presence.rssi,
                 clock.offset_us, wristband_get_missed_frames());
    } else {
        ESP_LOGI(TAG, "section=%u state=%s RSSI=%ld dBm clock=waiting missed=%" PRIu32,
                 (unsigned)active_section, presence_state_name(presence.state), (long)presence.rssi,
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
    } else if (strncmp(line, "section ", 8) == 0 && line[8] >= '0' && line[8] <= '9') {
        char *end_of_number;
        unsigned long section = strtoul(line + 8, &end_of_number, 10);
        if (*end_of_number != '\0' || section > 31) {
            ESP_LOGW(TAG, "section must be 0 to 31");
            return;
        }
        esp_err_t error = save_section((uint8_t)section);
        if (error == ESP_OK) {
            ESP_LOGI(TAG, "section %lu saved; restart to apply", section);
        } else {
            ESP_LOGE(TAG, "save section: %s", esp_err_to_name(error));
        }
    } else {
        ESP_LOGI(TAG, "commands: status, section 0-31, load on/off");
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

esp_err_t status_config_start(uint8_t section)
{
    active_section = section;
    esp_err_t error = uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 256, 0, 0, NULL, 0);
    if (error != ESP_OK) return error;
    if (xTaskCreatePinnedToCore(status_task, "status", 4096, NULL, 2, NULL, 0) != pdPASS) {
        uart_driver_delete(CONFIG_ESP_CONSOLE_UART_NUM);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "commands: status, section 0-31, load on/off");
    return ESP_OK;
}
