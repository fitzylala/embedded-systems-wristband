#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_now.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "protocol.h"

#define RECENT_CUES_LENGTH 16
/* Copy the packet and the measurements taken when it arrived. */
typedef struct {
    uint8_t bytes[sizeof(proto_cue_t)];
    size_t len;
    int8_t rssi;
    int64_t received_at_us;
    uint8_t sender[ESP_NOW_ETH_ALEN];
} received_packet_t;

/* A repeated cue has the same ID and target time as the original. */
typedef struct {
    uint16_t id;
    uint64_t target_time_us;
} cue_key_t;

/* State used only by the radio task, between received packets. */
typedef struct {
    bool clock_ready;
    uint64_t last_conductor_time_us;
    int64_t filtered_offset_us;
    uint32_t clock_generation;
    cue_key_t recent_cues[RECENT_CUES_LENGTH];
    size_t recent_count;
    size_t next_cue_slot;
    unsigned long beacon_count;
} radio_state_t;


void radio_handle_cue(const received_packet_t *packet, radio_state_t *state,
                      QueueHandle_t cue_queue, TaskHandle_t cue_task_handle);
