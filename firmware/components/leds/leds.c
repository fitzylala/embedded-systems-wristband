#include "leds.h"

#include <stdbool.h>

#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"
#include "sdkconfig.h"

#if CONFIG_WB_LED_MODULE
#error "Addressable module backend not written yet: set LED type to Discrete in menuconfig"
#endif

/* Discrete backend: three LEDs on LEDC PWM. Wiring is pin -> resistor ->
 * LED -> GND, so a higher duty means a brighter LED. */

static const char *TAG = "leds";

#define PIN_RED 25
#define PIN_GREEN 26
#define PIN_BLUE 27

#define PWM_MODE LEDC_LOW_SPEED_MODE
#define PWM_TIMER LEDC_TIMER_0
#define PWM_FREQ_HZ 5000              /* far above visible flicker */
#define PWM_RES LEDC_TIMER_10_BIT
#define PWM_MAX_DUTY ((1 << 10) - 1)  /* 1023 */

/* Per-channel gain in percent. Green and blue are dim from a 3.3 V pin, so
 * red is turned down to match them. Starting values: tune by eye until
 * white looks white. */
#define GAIN_RED 60
#define GAIN_GREEN 100
#define GAIN_BLUE 100

typedef struct
{
    int pin;
    ledc_channel_t channel;
    uint32_t gain;
} led_channel_t;

static const led_channel_t CHANNELS[3] = {
    {PIN_RED, LEDC_CHANNEL_0, GAIN_RED},
    {PIN_GREEN, LEDC_CHANNEL_1, GAIN_GREEN},
    {PIN_BLUE, LEDC_CHANNEL_2, GAIN_BLUE},
};

static bool initialised = false;

/* Logical 0-255 value -> PWM duty, with the channel's gain applied. */
static uint32_t to_duty(uint8_t value, uint32_t gain)
{
    return (uint32_t)value * gain * PWM_MAX_DUTY / (255 * 100);
}

esp_err_t leds_init(void)
{
    /* One timer drives all three channels at the same frequency. */
    const ledc_timer_config_t timer = {
        .speed_mode = PWM_MODE,
        .timer_num = PWM_TIMER,
        .duty_resolution = PWM_RES,
        .freq_hz = PWM_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "timer config");

    for (int i = 0; i < 3; i++) {
        const ledc_channel_config_t ch = {
            .gpio_num = CHANNELS[i].pin,
            .speed_mode = PWM_MODE,
            .channel = CHANNELS[i].channel,
            .timer_sel = PWM_TIMER,
            .intr_type = LEDC_INTR_DISABLE,
            .duty = 0, /* start off */
            .hpoint = 0,
        };
        ESP_RETURN_ON_ERROR(ledc_channel_config(&ch), TAG, "channel %d config", i);
    }

    initialised = true;
    ESP_LOGI(TAG, "discrete RGB on IO%d/IO%d/IO%d, %d Hz PWM",
             PIN_RED, PIN_GREEN, PIN_BLUE, PWM_FREQ_HZ);
    return ESP_OK;
}

void leds_set_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (!initialised) {
        return;
    }

    const uint8_t values[3] = {r, g, b};
    for (int i = 0; i < 3; i++) {
        /* set_duty stages the new value; update_duty makes it take effect. */
        ledc_set_duty(PWM_MODE, CHANNELS[i].channel, to_duty(values[i], CHANNELS[i].gain));
        ledc_update_duty(PWM_MODE, CHANNELS[i].channel);
    }
}

void leds_off(void)
{
    leds_set_rgb(0, 0, 0);
}
