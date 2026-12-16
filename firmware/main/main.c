// #include <stdio.h> /* only for the CPU load measurement below */

#include "esp_err.h"
#include "esp_log.h"
// #include "freertos/FreeRTOS.h"
// #include "freertos/task.h"
#include "radio.h"
#include "sdkconfig.h"

#if CONFIG_WB_ROLE_CONDUCTOR
#include "conductor.h"
#else
#include "wristband.h"
#endif

static const char *TAG = "main";

/* CPU load measurement, used for the resource summary and now commented out.
 * To use it again, uncomment it here (with its includes and the part at the end
 * of app_main) and in Kconfig.projbuild, then turn on "Print CPU load per task". */
// #if CONFIG_WB_CPU_STATS
// #define STATS_PERIOD_MS 10000
//
// /* Print each task's CPU time since boot. Percentages are of one core, so the
//  * two cores add up to about 200%. The 32-bit microsecond counter wraps after
//  * about 71 minutes, after which the figures are wrong. */
// static void stats_task(void *arg)
// {
//     static char table[2048]; /* about 40 bytes per task */
//
//     for (;;) {
//         vTaskDelay(pdMS_TO_TICKS(STATS_PERIOD_MS));
//         vTaskGetRunTimeStats(table);
//         /* One call, so the conductor's JSON lines cannot land inside the table. */
//         printf("\nTask            Time (us)       CPU\n%s\n", table);
//     }
// }
// #endif

void app_main(void)
{
    /* Wi-Fi and ESP-NOW, shared by both roles. */
    ESP_ERROR_CHECK(radio_init());

    /* The role is chosen at build time in menuconfig:
     * "Wristband project" -> "Board role". */
#if CONFIG_WB_ROLE_CONDUCTOR
    ESP_LOGI(TAG, "Role: conductor");
    ESP_ERROR_CHECK(conductor_start());
#else
    ESP_LOGI(TAG, "Role: wristband");
    ESP_ERROR_CHECK(wristband_start());
#endif

// #if CONFIG_WB_CPU_STATS
//     if (xTaskCreatePinnedToCore(stats_task, "stats", 4096, NULL, 1, NULL, 0) != pdPASS) {
//         ESP_LOGW(TAG, "CPU stats not started");
//     }
// #endif
}
