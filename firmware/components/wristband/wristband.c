/*
 * Starts the wristband and runs cues at their scheduled times.
 * The cue task uses the shared clock, checks presence, and controls the LEDs.
 * IO4 marks frames; IO13 marks accepted cues for later timing measurements.
 */
#include "wristband.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "cue_schedule.h"
#include "leds.h"
#include "presence.h"
#include "radio_sync.h"
#include "protocol.h"
#include "status_config.h"

static const char *TAG = "wristband";

#define CUE_TASK_CORE 1
#define CUE_QUEUE_LENGTH 8
#define CUE_TASK_STACK 4096
#define CUE_TASK_PRIORITY 10
#define CUE_TASK_PERIOD_MS 20
#define DEBUG_PIN GPIO_NUM_4
#define CUE_DEBUG_PIN GPIO_NUM_13

typedef struct {
    bool solid_active;
    bool led_on;
    uint8_t r, g, b;
    uint64_t solid_end_us;
    bool cue_applied;
    uint64_t last_target_us;
} cue_output_state_t;

static QueueHandle_t cue_queue;
static TaskHandle_t cue_task_handle;
static portMUX_TYPE frame_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t missed_frames;

uint32_t wristband_get_missed_frames(void)
{
    portENTER_CRITICAL(&frame_lock);
    uint32_t result = missed_frames;
    portEXIT_CRITICAL(&frame_lock);
    return result;
}

static void wake_cue_task(void *arg)
{
    xTaskNotifyGive((TaskHandle_t)arg);
}

static void reset_cues_on_restart(clock_snapshot_t clock, uint32_t *generation,
                                  cue_schedule_t *schedule, cue_output_state_t *output)
{
    if (clock.generation != *generation) {
        /* The old conductor's scheduled and active cues no longer apply. */
        schedule->count = 0;
        *generation = clock.generation;
        if (output->led_on) {
            leds_off();
        }
        *output = (cue_output_state_t){0};
    }
}

static void cue_task(void *arg)
{
    /* Wait until startup has completed before creating the timer. */
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    esp_timer_handle_t wake_timer;
    const esp_timer_create_args_t timer_args = {
        .callback = wake_cue_task,
        .arg = xTaskGetCurrentTaskHandle(),
        .name = "cue_wakeup",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &wake_timer));

    cue_schedule_t schedule = {0};
    uint32_t generation = 0;
    cue_output_state_t output = {0};
    int64_t next_frame_us = esp_timer_get_time();
    bool debug_level = false;
    bool cue_debug_level = false;

    for (;;) {
        int64_t now_us = esp_timer_get_time();
        if (now_us >= next_frame_us) {
            /* Keep the debug signal at 20 ms, even when cues wake the task. */
            debug_level = !debug_level;
            gpio_set_level(DEBUG_PIN, debug_level);
            int64_t period_us = CUE_TASK_PERIOD_MS * 1000;
            int64_t skipped = (now_us - next_frame_us) / period_us;
            if (skipped > 0) {
                portENTER_CRITICAL(&frame_lock);
                missed_frames += (uint32_t)skipped;
                portEXIT_CRITICAL(&frame_lock);
            }
            next_frame_us += (skipped + 1) * period_us;
        }
        clock_snapshot_t clock = radio_sync_read_clock();
        reset_cues_on_restart(clock, &generation, &schedule, &output);

        queued_cue_t queued;
        /* Leave later cues in the queue while the schedule is full. */
        while (schedule.count < CUE_SCHEDULE_CAPACITY &&
               xQueueReceive(cue_queue, &queued, 0) == pdTRUE) {
            clock = radio_sync_read_clock();
            reset_cues_on_restart(clock, &generation, &schedule, &output);
            if (queued.clock_generation != generation) {
                continue;
            }
            if (!cue_schedule_add(&schedule, &queued.cue)) {
                ESP_LOGW(TAG, "cue=%u dropped: invalid time",
                         (unsigned)queued.cue.cue_id);
            }
        }

        clock = radio_sync_read_clock();
        reset_cues_on_restart(clock, &generation, &schedule, &output);
        bool colour_changed = false;
        if (clock.ready) {
            proto_cue_t cue;
            now_us = esp_timer_get_time();
            if (output.solid_active &&
                cue_time_reached(output.solid_end_us, now_us, clock.offset_us)) {
                output.solid_active = false;
            }
            while (cue_schedule_pop_due(&schedule, now_us, clock.offset_us, &cue)) {
                if (cue.pattern != PATTERN_OFF && cue.pattern != PATTERN_SOLID) {
                    ESP_LOGW(TAG, "cue=%u: pattern not implemented", (unsigned)cue.cue_id);
                    continue;
                }
                if (output.cue_applied && cue.target_time_us < output.last_target_us) {
                    ESP_LOGW(TAG, "cue=%u dropped: older than current cue", (unsigned)cue.cue_id);
                    continue;
                }
                /* Mark when an accepted cue is applied, for timing measurements. */
                cue_debug_level = !cue_debug_level;
                gpio_set_level(CUE_DEBUG_PIN, cue_debug_level);
                output.cue_applied = true;
                output.last_target_us = cue.target_time_us;
                if (cue.pattern == PATTERN_OFF) {
                    output.solid_active = false;
                } else {
                    /* End time stays tied to the cue, even if it arrived late. */
                    output.solid_end_us = cue.target_time_us + (uint64_t)cue.duration_ms * 1000;
                    if (cue_time_reached(output.solid_end_us, now_us, clock.offset_us)) {
                        output.solid_active = false;
                    } else {
                        output.r = cue.r;
                        output.g = cue.g;
                        output.b = cue.b;
                        output.solid_active = true;
                        colour_changed = true;
                    }
                }
            }
        }
        /* LEAVING still plays cues; OUT hides them until the wristband returns. */
        if (presence_can_show() && output.solid_active) {
            if (!output.led_on || colour_changed) {
                leds_set_rgb(output.r, output.g, output.b);
                output.led_on = true;
            }
        } else if (output.led_on) {
            leds_off();
            output.led_on = false;
        }
        /* Wake for the next frame, cue, or end of the current colour. */
        now_us = esp_timer_get_time();
        uint64_t delay_us = now_us < next_frame_us ? (uint64_t)(next_frame_us - now_us) : 1;
        if (clock.ready) {
            for (size_t i = 0; i < schedule.count; i++) {
                uint64_t cue_delay = cue_time_until(schedule.cues[i].target_time_us,
                                                    now_us, clock.offset_us);
                if (cue_delay < delay_us) delay_us = cue_delay;
            }
            if (output.solid_active) {
                uint64_t end_delay = cue_time_until(output.solid_end_us, now_us, clock.offset_us);
                if (end_delay < delay_us) delay_us = end_delay;
            }
        }
        esp_timer_stop(wake_timer); /* It may already have fired. */
        ESP_ERROR_CHECK(esp_timer_start_once(wake_timer, delay_us > 0 ? delay_us : 1));
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}

esp_err_t wristband_start(void)
{
    uint8_t wristband_section;
    ESP_RETURN_ON_ERROR(status_config_load(&wristband_section), TAG, "load section");

    const gpio_config_t debug_pin = {
        .pin_bit_mask = (1ULL << DEBUG_PIN) | (1ULL << CUE_DEBUG_PIN),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&debug_pin), TAG, "configure debug pin");
    ESP_RETURN_ON_ERROR(gpio_set_level(CUE_DEBUG_PIN, 0), TAG, "reset cue debug pin");

    /* Initialise before the cue task starts; only that task changes the LEDs. */
    ESP_RETURN_ON_ERROR(leds_init(), TAG, "initialise LEDs");

    cue_queue = xQueueCreate(CUE_QUEUE_LENGTH, sizeof(queued_cue_t));
    ESP_RETURN_ON_FALSE(cue_queue != NULL, ESP_ERR_NO_MEM, TAG, "create cue queue");
    esp_err_t error = ESP_ERR_NO_MEM;

    if (xTaskCreatePinnedToCore(cue_task, "cue", CUE_TASK_STACK, NULL,
                                CUE_TASK_PRIORITY, &cue_task_handle, CUE_TASK_CORE) != pdPASS) {
        goto delete_cue_queue;
    }

    error = presence_start();
    if (error != ESP_OK) {
        goto delete_cue_task;
    }

    error = radio_sync_start(cue_queue, cue_task_handle, wristband_section);
    if (error != ESP_OK) {
        goto stop_presence;
    }

    ESP_LOGI(TAG, "Listening for beacons and cues on channel %d", ESPNOW_CHANNEL);
    ESP_LOGI(TAG, "Section: %u", (unsigned)wristband_section);
    ESP_ERROR_CHECK(status_config_start(wristband_section));
    xTaskNotifyGive(cue_task_handle);
    return ESP_OK;

    /* On failure, undo only the resources created so far. */
stop_presence:
    presence_stop();
delete_cue_task:
    vTaskDelete(cue_task_handle);
delete_cue_queue:
    vQueueDelete(cue_queue);
    cue_queue = NULL;
    return error;
}
