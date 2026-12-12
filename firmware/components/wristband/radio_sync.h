/* Shared radio types and functions: start reception and read the clock.
 * A clock generation identifies cues from before or after a conductor restart. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "protocol.h"

typedef struct {
    proto_cue_t cue;
    uint32_t clock_generation;
} queued_cue_t;

typedef struct {
    bool ready;
    int64_t offset_us;
    uint32_t generation;
} clock_snapshot_t;

/* Start receiving and send accepted cues to the cue task. */
esp_err_t radio_sync_start(QueueHandle_t cue_queue, TaskHandle_t cue_task, uint8_t section);
clock_snapshot_t radio_sync_read_clock(void);
