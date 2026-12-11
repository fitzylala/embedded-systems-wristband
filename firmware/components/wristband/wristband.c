#include "wristband.h"

#include <inttypes.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "cue_schedule.h"
#include "leds.h"
#include "presence.h"
#include "protocol.h"
#include "sdkconfig.h"
#include "status_config.h"

static const char *TAG = "wristband";

#define RX_QUEUE_LENGTH 8
#define RADIO_TASK_STACK 4096
#define RADIO_TASK_PRIORITY 8
#define RADIO_TASK_CORE 1
#define CUE_QUEUE_LENGTH 8
#define CUE_TASK_STACK 4096
#define CUE_TASK_PRIORITY 10
#define CUE_TASK_PERIOD_MS 20
#define DEBUG_PIN GPIO_NUM_4
#define CUE_DEBUG_PIN GPIO_NUM_13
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

typedef struct {
    proto_cue_t cue;
    uint32_t clock_generation;
} queued_cue_t;

typedef struct {
    bool ready;
    int64_t offset_us;
    uint32_t generation;
} clock_snapshot_t;

typedef struct {
    bool solid_active;
    bool led_on;
    uint8_t r, g, b;
    uint64_t solid_end_us;
    bool cue_applied;
    uint64_t last_target_us;
} cue_output_state_t;

static QueueHandle_t rx_queue;
static QueueHandle_t cue_queue;
static TaskHandle_t cue_task_handle;
static uint8_t wristband_section;
static portMUX_TYPE clock_lock = portMUX_INITIALIZER_UNLOCKED;
static clock_snapshot_t shared_clock;
static portMUX_TYPE frame_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t missed_frames;

static clock_snapshot_t clock_read(void)
{
    portENTER_CRITICAL(&clock_lock);
    clock_snapshot_t snapshot = shared_clock;
    portEXIT_CRITICAL(&clock_lock);
    return snapshot;
}

bool wristband_get_clock_offset(int64_t *offset_us)
{
    clock_snapshot_t clock = clock_read();
    *offset_us = clock.offset_us;
    return clock.ready;
}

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
        clock_snapshot_t clock = clock_read();
        reset_cues_on_restart(clock, &generation, &schedule, &output);

        queued_cue_t queued;
        /* Leave later cues in the queue while the schedule is full. */
        while (schedule.count < CUE_SCHEDULE_CAPACITY &&
               xQueueReceive(cue_queue, &queued, 0) == pdTRUE) {
            clock = clock_read();
            reset_cues_on_restart(clock, &generation, &schedule, &output);
            if (queued.clock_generation != generation) {
                continue;
            }
            if (!cue_schedule_add(&schedule, &queued.cue)) {
                ESP_LOGW(TAG, "cue=%u dropped: invalid time",
                         (unsigned)queued.cue.cue_id);
            }
        }

        clock = clock_read();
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
    uint32_t clock_generation = 0;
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
                if ((cue.section_mask & (UINT32_C(1) << wristband_section)) == 0) {
                    continue;
                }
                cue_key_t key = {cue.cue_id, cue.target_time_us};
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
                if (!clock_ready || cue.target_time_us > INT64_MAX) {
                    ESP_LOGW(TAG, "cue=%u dropped: clock not ready or invalid time",
                             (unsigned)cue.cue_id);
                    continue;
                }
                if (cue.pattern == PATTERN_RIPPLE) {
                    uint64_t delay_us = (uint64_t)wristband_section * cue.ripple_step_ms * 1000;
                    if (cue.target_time_us > (uint64_t)INT64_MAX - delay_us) {
                        ESP_LOGW(TAG, "cue=%u dropped: invalid ripple time", (unsigned)cue.cue_id);
                        continue;
                    }
                    cue.target_time_us += delay_us;
                    cue.pattern = PATTERN_SOLID;
                }
                queued_cue_t queued = {.cue = cue, .clock_generation = clock_generation};
                if (xQueueSend(cue_queue, &queued, 0) != pdTRUE) {
                    ESP_LOGW(TAG, "cue=%u dropped: cue queue full", (unsigned)cue.cue_id);
                    continue;
                }
                xTaskNotifyGive(cue_task_handle);
                recent_cues[next_cue_slot] = key;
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
            presence_record_beacon(received.rssi, received.received_at_us);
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
                    clock_generation++;
                }
            } else {
                /* Move approximately one quarter of the way to the new sample. */
                filtered_offset_us += offset_us / 4 - filtered_offset_us / 4;
            }
            last_conductor_time_us = beacon.conductor_time_us;
            portENTER_CRITICAL(&clock_lock);
            shared_clock = (clock_snapshot_t){true, filtered_offset_us, clock_generation};
            portEXIT_CRITICAL(&clock_lock);
            xTaskNotifyGive(cue_task_handle);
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
    ESP_RETURN_ON_ERROR(status_config_load(&wristband_section), TAG, "load section");

    const gpio_config_t debug_pin = {
        .pin_bit_mask = (1ULL << DEBUG_PIN) | (1ULL << CUE_DEBUG_PIN),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&debug_pin), TAG, "configure debug pin");
    ESP_RETURN_ON_ERROR(gpio_set_level(CUE_DEBUG_PIN, 0), TAG, "reset cue debug pin");

    /* Initialise before the cue task starts; only that task changes the LEDs. */
    ESP_RETURN_ON_ERROR(leds_init(), TAG, "initialise LEDs");

    rx_queue = xQueueCreate(RX_QUEUE_LENGTH, sizeof(received_packet_t));
    ESP_RETURN_ON_FALSE(rx_queue != NULL, ESP_ERR_NO_MEM, TAG, "create receive queue");

    cue_queue = xQueueCreate(CUE_QUEUE_LENGTH, sizeof(queued_cue_t));
    if (cue_queue == NULL) {
        vQueueDelete(rx_queue);
        rx_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreatePinnedToCore(cue_task, "cue", CUE_TASK_STACK, NULL,
                                CUE_TASK_PRIORITY, &cue_task_handle, RADIO_TASK_CORE) != pdPASS) {
        vQueueDelete(cue_queue);
        vQueueDelete(rx_queue);
        cue_queue = NULL;
        rx_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = presence_start();
    if (err != ESP_OK) {
        vTaskDelete(cue_task_handle);
        vQueueDelete(cue_queue);
        vQueueDelete(rx_queue);
        cue_queue = NULL;
        rx_queue = NULL;
        return err;
    }

    TaskHandle_t task = NULL;
    if (xTaskCreatePinnedToCore(radio_task, "radio", RADIO_TASK_STACK, NULL,
                                RADIO_TASK_PRIORITY, &task, RADIO_TASK_CORE) != pdPASS) {
        presence_stop();
        vTaskDelete(cue_task_handle);
        vQueueDelete(cue_queue);
        vQueueDelete(rx_queue);
        cue_queue = NULL;
        rx_queue = NULL;
        return ESP_ERR_NO_MEM;
    }

    err = esp_now_register_recv_cb(receive_callback);
    if (err != ESP_OK) {
        vTaskDelete(task);
        presence_stop();
        vTaskDelete(cue_task_handle);
        vQueueDelete(cue_queue);
        vQueueDelete(rx_queue);
        cue_queue = NULL;
        rx_queue = NULL;
        return err;
    }

    ESP_LOGI(TAG, "Listening for beacons and cues on channel %d", ESPNOW_CHANNEL);
    ESP_LOGI(TAG, "Section: %u", (unsigned)wristband_section);
    ESP_ERROR_CHECK(status_config_start(wristband_section));
    xTaskNotifyGive(cue_task_handle);
    return ESP_OK;
}
