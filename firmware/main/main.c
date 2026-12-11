#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "main";

void app_main(void)
{
    /* The role is chosen at build time in menuconfig:
     * "Wristband project" -> "Board role". */
#if CONFIG_WB_ROLE_CONDUCTOR
    ESP_LOGI(TAG, "Role: conductor");
#else
    ESP_LOGI(TAG, "Role: wristband");
#endif
}
