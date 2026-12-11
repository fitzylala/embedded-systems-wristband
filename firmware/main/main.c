#include "esp_err.h"
#include "esp_log.h"
#include "radio.h"
#include "sdkconfig.h"

#if CONFIG_WB_ROLE_CONDUCTOR
#include "conductor.h"
#else
#include "wristband.h"
#endif

static const char *TAG = "main";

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
}
