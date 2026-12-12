/*
 * Runs presence checks every 100 ms using a hardware timer and a task.
 * The interrupt wakes the task; the task reads the latest signal strength and
 * shares the resulting state so the cue task knows whether to show the LEDs.
 */
#include "presence.h"

#include "driver/gptimer.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "presence_logic.h"

#define PRESENCE_PERIOD_US 100000
#define TIMER_RESOLUTION_HZ 1000000
#define PRESENCE_TASK_STACK 3072
#define PRESENCE_TASK_PRIORITY 6
#define PRESENCE_TASK_CORE 1

static const char *TAG = "presence";

typedef struct {
    int8_t rssi;
    int64_t received_at_us;
} rssi_sample_t;

static QueueHandle_t rssi_mailbox;
static TaskHandle_t task_handle;
static gptimer_handle_t timer;
static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;
static presence_status_t status = {.state = PRESENCE_OUT, .rssi = -100};

presence_status_t presence_get_status(void)
{
    portENTER_CRITICAL(&state_lock);
    presence_status_t result = status;
    portEXIT_CRITICAL(&state_lock);
    return result;
}

bool presence_can_show(void)
{
    return presence_get_status().state != PRESENCE_OUT;
}

const char *presence_state_name(proto_presence_t state)
{
    switch (state) {
    case PRESENCE_IN: return "IN";
    case PRESENCE_LEAVING: return "LEAVING";
    default: return "OUT";
    }
}

static bool IRAM_ATTR timer_callback(gptimer_handle_t handle,
                                     const gptimer_alarm_event_data_t *event,
                                     void *user_ctx)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR((TaskHandle_t)user_ctx, &woken);
    return woken == pdTRUE;
}

static void presence_task(void *arg)
{
    presence_logic_t presence;
    presence_logic_init(&presence);
    unsigned updates = 0;
    ESP_LOGI(TAG, "state=%s RSSI_filtered=%ld dBm", presence_state_name(presence.state),
             (long)presence.filtered_rssi);

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        rssi_sample_t sample = {0};
        bool got_beacon = xQueueReceive(rssi_mailbox, &sample, 0) == pdTRUE;
        bool changed = presence_logic_update(&presence, got_beacon, sample.rssi,
                                              sample.received_at_us, esp_timer_get_time());
        portENTER_CRITICAL(&state_lock);
        status = (presence_status_t){presence.state, presence.filtered_rssi};
        portEXIT_CRITICAL(&state_lock);
        updates++;
        if (changed || updates % 10 == 0) {
            ESP_LOGI(TAG, "state=%s RSSI_filtered=%ld dBm", presence_state_name(presence.state),
                     (long)presence.filtered_rssi);
        }
    }
}

void presence_record_beacon(int8_t rssi, int64_t received_at_us)
{
    rssi_sample_t sample = {.rssi = rssi, .received_at_us = received_at_us};
    xQueueOverwrite(rssi_mailbox, &sample);
}

void presence_stop(void)
{
    gptimer_stop(timer);
    gptimer_disable(timer);
    gptimer_del_timer(timer);
    vTaskDelete(task_handle);
    vQueueDelete(rssi_mailbox);
}

esp_err_t presence_start(void)
{
    rssi_mailbox = xQueueCreate(1, sizeof(rssi_sample_t));
    if (rssi_mailbox == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCore(presence_task, "presence", PRESENCE_TASK_STACK, NULL,
                                PRESENCE_TASK_PRIORITY, &task_handle,
                                PRESENCE_TASK_CORE) != pdPASS) {
        vQueueDelete(rssi_mailbox);
        return ESP_ERR_NO_MEM;
    }

    const gptimer_config_t config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = TIMER_RESOLUTION_HZ,
    };
    /* As in the conductor, an unrecoverable timer setup error stops the app. */
    ESP_ERROR_CHECK(gptimer_new_timer(&config, &timer));
    const gptimer_event_callbacks_t callbacks = {.on_alarm = timer_callback};
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(timer, &callbacks, task_handle));
    const gptimer_alarm_config_t alarm = {
        .alarm_count = PRESENCE_PERIOD_US,
        .reload_count = 0,
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_set_alarm_action(timer, &alarm));
    ESP_ERROR_CHECK(gptimer_enable(timer));
    ESP_ERROR_CHECK(gptimer_start(timer));
    return ESP_OK;
}
