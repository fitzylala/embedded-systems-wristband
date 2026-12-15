#include "leds.h"

#include <stdbool.h>

#include "esp_check.h"
#include "esp_log.h"
#include "sdkconfig.h"

#if CONFIG_WB_LED_MODULE
#include "driver/rmt_tx.h"

/* One WS2812 LED on IO25. RMT sends each bit with precise pulse timing. */
#define MODULE_PIN 25
#define RMT_RESOLUTION_HZ 10000000
#define MODULE_MAX_BRIGHTNESS 64 /* Limit brightness and current for the demo. */

static const char *TAG = "leds";
static rmt_channel_handle_t module_channel;
static rmt_encoder_handle_t module_encoder;
static bool initialised;
/* RMT can still read this buffer if a transmission times out. */
static rmt_symbol_word_t symbols[25];

static esp_err_t module_send(uint8_t r, uint8_t g, uint8_t b)
{
    /* WS2812 expects green, red, blue, with the most significant bit first. */
    const uint8_t colours[] = {
        (uint32_t)g * MODULE_MAX_BRIGHTNESS / 255,
        (uint32_t)r * MODULE_MAX_BRIGHTNESS / 255,
        (uint32_t)b * MODULE_MAX_BRIGHTNESS / 255,
    };
    size_t index = 0;
    for (size_t colour = 0; colour < 3; colour++) {
        for (int bit = 7; bit >= 0; bit--) {
            bool one = (colours[colour] & (1U << bit)) != 0;
            symbols[index++] = (rmt_symbol_word_t){
                .level0 = 1, .duration0 = one ? 9 : 3,
                .level1 = 0, .duration1 = one ? 3 : 9,
            };
        }
    }
    /* A low signal for 300 us latches the colour on WS2812 variants. */
    symbols[index] = (rmt_symbol_word_t){
        .level0 = 0, .duration0 = 1500, .level1 = 0, .duration1 = 1500,
    };
    const rmt_transmit_config_t tx = {.loop_count = 0};
    esp_err_t error = rmt_transmit(module_channel, module_encoder, symbols, sizeof(symbols), &tx);
    if (error == ESP_OK) error = rmt_tx_wait_all_done(module_channel, 20);
    return error;
}

esp_err_t leds_init(void)
{
    const rmt_tx_channel_config_t channel = {
        .gpio_num = MODULE_PIN,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .mem_block_symbols = 64,
        .trans_queue_depth = 1,
    };
    esp_err_t error = rmt_new_tx_channel(&channel, &module_channel);
    if (error != ESP_OK) return error;

    const rmt_copy_encoder_config_t encoder = {};
    error = rmt_new_copy_encoder(&encoder, &module_encoder);
    if (error != ESP_OK) goto delete_channel;
    error = rmt_enable(module_channel);
    if (error != ESP_OK) goto delete_encoder;
    error = module_send(0, 0, 0);
    if (error != ESP_OK) {
        rmt_disable(module_channel);
        goto delete_encoder;
    }
    initialised = true;
    ESP_LOGI(TAG, "digital RGB module on IO%d", MODULE_PIN);
    return ESP_OK;

delete_encoder:
    rmt_del_encoder(module_encoder);
delete_channel:
    rmt_del_channel(module_channel);
    return error;
}

void leds_set_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (!initialised) return;
    esp_err_t error = module_send(r, g, b);
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "digital LED send: %s", esp_err_to_name(error));
        initialised = false;
        rmt_disable(module_channel);
    }
}

#else
#include "driver/ledc.h"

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

typedef struct
{
    int pin;
    ledc_channel_t channel;
} led_channel_t;

static const led_channel_t CHANNELS[3] = {
    {PIN_RED, LEDC_CHANNEL_0},
    {PIN_GREEN, LEDC_CHANNEL_1},
    {PIN_BLUE, LEDC_CHANNEL_2},
};

static bool initialised = false;

/* Logical 0-255 value -> PWM duty. */
static uint32_t to_duty(uint8_t value)
{
    return (uint32_t)value * PWM_MAX_DUTY / 255;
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
        ledc_set_duty(PWM_MODE, CHANNELS[i].channel, to_duty(values[i]));
        ledc_update_duty(PWM_MODE, CHANNELS[i].channel);
    }
}

#endif

void leds_off(void)
{
    leds_set_rgb(0, 0, 0);
}
