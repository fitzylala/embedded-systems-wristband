#include "conductor.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "conductor_logic.h"
#include "lcd.h"
#include "protocol.h"
#include "sdkconfig.h"

static const char *TAG = "conductor";
#define BEACON_PERIOD_US 100000
#define CUE_REPEAT_US 20000
#define SHOW_PERIOD_US 1000000
#define LCD_PERIOD_US 100000
#define LINE_SIZE 512
#define QUEUE_LENGTH 8
#define BEACON_DEBUG_PIN GPIO_NUM_4 /* toggles each beacon, for the logic analyser */

static const uint8_t broadcast_mac[ESP_NOW_ETH_ALEN] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static QueueHandle_t cue_queue, status_queue, warning_queue;
static portMUX_TYPE counter_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t beacons_sent, cues_sent;

/* Broadcaster problems, sent to the host task to show on the LCD. */
typedef enum {
    WARNING_BEACON_FAILED,
    WARNING_BEACON_MISSED,
    WARNING_CUE_FAILED,
    WARNING_CUE_EXPIRED,
} warning_t;
static const char *const WARNING_TEXT[] = {
    [WARNING_BEACON_FAILED] = "! Beacon failed",
    [WARNING_BEACON_MISSED] = "! Beacon missed",
    [WARNING_CUE_FAILED] = "! Cue failed",
    [WARNING_CUE_EXPIRED] = "! Cue expired",
};

/* Never waits: if the queue is full, the LCD just misses this warning. */
static void send_warning(warning_t warning)
{
    xQueueSend(warning_queue, &warning, 0);
}

static bool IRAM_ATTR beacon_timer_isr(gptimer_handle_t timer,
                                       const gptimer_alarm_event_data_t *event, void *ctx)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR((TaskHandle_t)ctx, &woken);
    return woken == pdTRUE;
}

static void start_beacon_timer(void)
{
    gptimer_handle_t timer;
    const gptimer_config_t cfg = {.clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP, .resolution_hz = 1000000};
    const gptimer_event_callbacks_t callbacks = {.on_alarm = beacon_timer_isr};
    const gptimer_alarm_config_t alarm = {.alarm_count = BEACON_PERIOD_US,
        .reload_count = 0, .flags.auto_reload_on_alarm = true};
    ESP_ERROR_CHECK(gptimer_new_timer(&cfg, &timer));
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(timer, &callbacks, xTaskGetCurrentTaskHandle()));
    ESP_ERROR_CHECK(gptimer_set_alarm_action(timer, &alarm));
    ESP_ERROR_CHECK(gptimer_enable(timer));
    ESP_ERROR_CHECK(gptimer_start(timer));
}

static void broadcaster_task(void *arg)
{
    uint16_t seq = 0;
    unsigned beacon_number = 0, remaining = 0;
    int64_t next_repeat = 0;
    proto_cue_t cue = {0};
    bool debug_level = false;
    ESP_ERROR_CHECK(gpio_set_direction(BEACON_DEBUG_PIN, GPIO_MODE_OUTPUT));
    start_beacon_timer();
    for (;;) {
        uint32_t ticks = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
        if (ticks) {
            debug_level = !debug_level;
            gpio_set_level(BEACON_DEBUG_PIN, debug_level);
            proto_beacon_t beacon;
            proto_header_init(&beacon.hdr, PKT_BEACON, seq++);
            beacon.conductor_time_us = (uint64_t)esp_timer_get_time();
            beacon.reply_flag = (++beacon_number % 10 == 0) ? 1 : 0;
            if (esp_now_send(broadcast_mac, (const uint8_t *)&beacon, sizeof(beacon)) == ESP_OK) {
                portENTER_CRITICAL(&counter_lock); beacons_sent++; portEXIT_CRITICAL(&counter_lock);
            } else {
                ESP_LOGW(TAG, "beacon send failed");
                send_warning(WARNING_BEACON_FAILED);
            }
            if (ticks > 1) {
                ESP_LOGW(TAG, "missed %lu beacon ticks", (unsigned long)(ticks - 1));
                send_warning(WARNING_BEACON_MISSED);
            }
        }
        int64_t now = esp_timer_get_time();
        if (!remaining && xQueueReceive(cue_queue, &cue, 0) == pdTRUE) {
            if (cue.target_time_us <= (uint64_t)now) {
                ESP_LOGW(TAG, "cue %u expired in queue", (unsigned)cue.cue_id);
                send_warning(WARNING_CUE_EXPIRED);
            } else {
                proto_header_init(&cue.hdr, PKT_CUE, seq++);
                remaining = 3;
                next_repeat = now;
            }
        }
        if (remaining && now >= next_repeat) {
            esp_err_t error = esp_now_send(broadcast_mac, (const uint8_t *)&cue, sizeof(cue));
            if (error != ESP_OK) {
                ESP_LOGW(TAG, "cue send: %s", esp_err_to_name(error));
                send_warning(WARNING_CUE_FAILED);
            }
            if (remaining == 3 && error == ESP_OK) {
                portENTER_CRITICAL(&counter_lock); cues_sent++; portEXIT_CRITICAL(&counter_lock);
            }
            remaining--;
            next_repeat = now + CUE_REPEAT_US;
        }
    }
}

/* Called in the Wi-Fi task: leave validation and output to the host task. */
static void receive_callback(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (!info || !data || len != sizeof(proto_status_t)) return;
    status_report_t report;
    /* The sender's MAC address is its device ID, so STATUS does not carry one. */
    memcpy(report.device_id, info->src_addr, DEVICE_ID_SIZE);
    memcpy(&report.status, data, sizeof(report.status));
    xQueueSend(status_queue, &report, 0);
}

static void print_status(bool running, bool host)
{
    uint32_t beacons, cues;
    portENTER_CRITICAL(&counter_lock);
    beacons = beacons_sent; cues = cues_sent;
    portEXIT_CRITICAL(&counter_lock);
    printf("{\"type\":\"status\",\"show\":\"%s\",\"host\":%s,\"beacons_sent\":%" PRIu32
           ",\"cues_sent\":%" PRIu32 "}\n", running ? "running" : "stopped",
           host ? "true" : "false", beacons, cues);
}

static bool enqueue_cue(proto_cue_t cue, uint32_t delay_ms, int64_t received_at)
{
    static uint16_t next_id;
    if (received_at < 0 || !host_prepare_cue(&cue, next_id, delay_ms,
                                              (uint64_t)received_at, uxQueueMessagesWaiting(cue_queue))) {
        return false;
    }
    next_id++;
    return xQueueSend(cue_queue, &cue, 0) == pdTRUE;
}

/* Describe an accepted command on the LCD. */
static void add_command_event(event_line_t *events, const host_command_t *command)
{
    switch (command->type) {
    case COMMAND_START: event_line_add(events, "Show started"); break;
    case COMMAND_STOP: event_line_add(events, "Show stopped"); break;
    case COMMAND_CUE:
        event_line_add(events, "Cue #%u", (unsigned)command->id);
        break;
    case COMMAND_SET: event_line_add(events, "TX power %d dBm", command->tx_power); break;
    case COMMAND_HEARTBEAT: break;
    }
}

static void update_lcd(const show_state_t *state, band_list_t *bands, event_line_t *events, int64_t now)
{
    warning_t warning;
    while (xQueueReceive(warning_queue, &warning, 0) == pdTRUE) {
        event_line_warn(events, now, "%s", WARNING_TEXT[warning]);
    }
    uint8_t device_id[DEVICE_ID_SIZE];
    while (band_list_remove_quiet(bands, now, device_id)) {
        event_line_add(events, "Band %04X lost", device_short_id(device_id));
    }
    char status[LCD_TEXT_SIZE];
    lcd_format_status(status, state->running, state->host, bands->count);
    lcd_show(status, event_line_text(events, now));
}

static void host_task(void *arg)
{
    char line[LINE_SIZE];
    size_t length = 0;
    bool too_long = false;
    unsigned colour = 0;
    show_state_t state;
    show_state_init(&state);
    band_list_t bands = {0};
    event_line_t events = {0};
    event_line_add(&events, "Conductor ready");
    int64_t next_status = 0, next_show = 0, next_lcd = 0;
    for (;;) {
        int64_t now = esp_timer_get_time();
        if (show_state_check_timeout(&state, now)) {
            next_show = now;
            event_line_add(&events, "Host lost");
        }
        if (state.running && now >= next_show) {
            proto_cue_t cue = {
                .r = colour == 0 ? 255 : 0, .g = colour == 1 ? 255 : 0,
                .b = colour == 2 ? 255 : 0, .duration_ms = 1000};
            if (!enqueue_cue(cue, 300, now)) ESP_LOGW(TAG, "default cue queue full");
            colour = (colour + 1) % 3;
            next_show = now + SHOW_PERIOD_US;
        }
        if (now >= next_status) {
            print_status(state.running, state.host);
            next_status = now + 1000000;
        }
        status_report_t report;
        while (xQueueReceive(status_queue, &report, 0) == pdTRUE) {
            char band_line[128];
            if (!host_format_band(band_line, sizeof(band_line), &report)) continue;
            printf("%s\n", band_line);
            if (band_list_update(&bands, &report, now)) {
                event_line_add(&events, "Band %04X %s", device_short_id(report.device_id), lcd_presence_name(report.status.state));
            }
        }
        if (now >= next_lcd) {
            update_lcd(&state, &bands, &events, now);
            next_lcd = now + LCD_PERIOD_US;
        }
        uint8_t ch;
        if (uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, &ch, 1, pdMS_TO_TICKS(10)) != 1) continue;
        if (ch != '\n' && ch != '\r') {
            if (!too_long && length < sizeof(line) - 1) line[length++] = (char)ch;
            else too_long = true;
            continue;
        }
        if (too_long) ESP_LOGW(TAG, "serial line too long");
        else if (length) {
            line[length] = '\0';
            int64_t received_at = esp_timer_get_time();
            host_command_t command;
            const char *error = host_command_parse(line, &command);
            if (!error) {
                switch (command.type) {
                case COMMAND_HEARTBEAT:
                    if (show_state_heartbeat(&state, received_at)) {
                        print_status(state.running, state.host);
                        next_status = received_at + 1000000;
                        event_line_add(&events, "Host connected");
                    }
                    break;
                case COMMAND_START:
                    show_state_set_running(&state, true); next_show = received_at; break;
                case COMMAND_STOP: {
                    /* A cue with a duration of 0 ends at once, which turns the LEDs off. */
                    proto_cue_t off = {.duration_ms = 0};
                    if (!enqueue_cue(off, 300, received_at)) error = "cue queue full or busy";
                    else show_state_set_running(&state, false);
                    break;
                }
                case COMMAND_CUE:
                    if (!enqueue_cue(command.cue, command.delay_ms, received_at)) error = "cue queue full or busy";
                    break;
                case COMMAND_SET:
                    if (esp_wifi_set_max_tx_power(command.tx_power * 4) != ESP_OK) error = "tx_power failed";
                    break;
                }
            }
            if (command.has_id && (error || command.type != COMMAND_HEARTBEAT)) {
                if (error) printf("{\"type\":\"ack\",\"id\":%" PRIu32 ",\"ok\":false,\"error\":\"%s\"}\n", command.id, error);
                else printf("{\"type\":\"ack\",\"id\":%" PRIu32 ",\"ok\":true}\n", command.id);
                if (error) event_line_warn(&events, received_at, "! #%u refused", (unsigned)command.id);
                else add_command_event(&events, &command);
            }
        }
        length = 0; too_long = false;
    }
}

esp_err_t conductor_start(void)
{
    cue_queue = xQueueCreate(QUEUE_LENGTH, sizeof(proto_cue_t));
    status_queue = xQueueCreate(QUEUE_LENGTH, sizeof(status_report_t));
    warning_queue = xQueueCreate(QUEUE_LENGTH, sizeof(warning_t));
    ESP_RETURN_ON_FALSE(cue_queue && status_queue && warning_queue, ESP_ERR_NO_MEM, TAG, "create queues");
    esp_now_peer_info_t peer = {0};
    memcpy(peer.peer_addr, broadcast_mac, ESP_NOW_ETH_ALEN);
    peer.channel = ESPNOW_CHANNEL; peer.ifidx = WIFI_IF_STA;
    ESP_RETURN_ON_ERROR(esp_now_add_peer(&peer), TAG, "add broadcast peer");
    ESP_RETURN_ON_ERROR(esp_now_register_recv_cb(receive_callback), TAG, "register receiver");
    ESP_RETURN_ON_ERROR(uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 1024, 0, 0, NULL, 0), TAG, "install UART");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(broadcaster_task, "broadcaster", 4096, NULL, 10, NULL, 1) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "create broadcaster");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(host_task, "host", 6144, NULL, 2, NULL, 0) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "create host task");
    /* The show does not need the LCD, so carry on if it fails to start. */
    esp_err_t lcd_error = lcd_start();
    if (lcd_error != ESP_OK) ESP_LOGW(TAG, "LCD not started: %s", esp_err_to_name(lcd_error));
    return ESP_OK;
}
