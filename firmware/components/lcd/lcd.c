/*
 * Drives the LCD in 4-bit mode: each byte is sent as two halves on D4-D7.
 * The LCD's RW pin must be tied to GND. That means we can't read its busy flag,
 * so we wait long enough after each byte instead.
 */
#include "lcd.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define PIN_RS GPIO_NUM_13
#define PIN_E GPIO_NUM_18
#define PIN_D4 GPIO_NUM_19
#define PIN_D5 GPIO_NUM_23
#define PIN_D6 GPIO_NUM_21
#define PIN_D7 GPIO_NUM_22

#define LCD_ROWS 2
#define LCD_TASK_STACK 3072
#define LCD_TASK_PRIORITY 1 /* below the conductor's other tasks */
#define LCD_TASK_CORE 0     /* the broadcaster has core 1 */

#define BYTE_WAIT_US 100 /* most commands and characters need about 40 us */

static const char *TAG = "lcd";
static const gpio_num_t DATA_PINS[4] = {PIN_D4, PIN_D5, PIN_D6, PIN_D7};

/* Both rows, padded with spaces. No terminators. */
typedef struct {
    char rows[LCD_ROWS][LCD_COLUMNS];
} lcd_text_t;

static QueueHandle_t text_queue;

/* Sleep for at least this long: round up to whole ticks, then add one because
 * the current tick is already partly over. */
static void sleep_ms(unsigned ms)
{
    vTaskDelay((ms + portTICK_PERIOD_MS - 1) / portTICK_PERIOD_MS + 1);
}

/* Put four bits on D4-D7, then pulse E so the LCD reads them. */
static void send_nibble(uint8_t nibble)
{
    for (int i = 0; i < 4; i++) {
        gpio_set_level(DATA_PINS[i], (nibble >> i) & 1);
    }
    esp_rom_delay_us(1);
    gpio_set_level(PIN_E, 1);
    esp_rom_delay_us(1);
    gpio_set_level(PIN_E, 0);
    esp_rom_delay_us(1);
}

static void send_byte(uint8_t value, bool is_text)
{
    gpio_set_level(PIN_RS, is_text);
    send_nibble(value >> 4);
    send_nibble(value & 0x0F);
    esp_rom_delay_us(BYTE_WAIT_US);
}

/* The standard HD44780 start-up sequence. It works whatever mode the LCD was
 * left in, e.g. if the ESP32 was reset but the LCD kept its power. */
static void init_lcd(void)
{
    sleep_ms(50);
    gpio_set_level(PIN_RS, 0);
    for (int i = 0; i < 3; i++) {
        send_nibble(0x3);
        sleep_ms(5);
    }
    send_nibble(0x2); /* switch to 4-bit mode */
    esp_rom_delay_us(BYTE_WAIT_US);
    send_byte(0x28, false); /* 4-bit, two rows */
    send_byte(0x08, false); /* display off */
    send_byte(0x01, false); /* clear */
    sleep_ms(2);
    send_byte(0x06, false); /* move right after each character */
    send_byte(0x0C, false); /* display on, no cursor */
}

static void lcd_task(void *arg)
{
    init_lcd();
    lcd_text_t shown, wanted;
    memset(&shown, ' ', sizeof(shown)); /* the LCD was just cleared */
    for (;;) {
        if (xQueueReceive(text_queue, &wanted, portMAX_DELAY) != pdTRUE) continue;
        for (int row = 0; row < LCD_ROWS; row++) {
            if (memcmp(shown.rows[row], wanted.rows[row], LCD_COLUMNS) == 0) continue;
            send_byte(row == 0 ? 0x80 : 0xC0, false); /* go to the start of the row */
            for (int i = 0; i < LCD_COLUMNS; i++) {
                send_byte((uint8_t)wanted.rows[row][i], true);
            }
        }
        shown = wanted;
    }
}

void lcd_show(const char *line1, const char *line2)
{
    if (text_queue == NULL) return;
    const char *lines[LCD_ROWS] = {line1, line2};
    lcd_text_t text;
    memset(&text, ' ', sizeof(text));
    for (int row = 0; row < LCD_ROWS; row++) {
        memcpy(text.rows[row], lines[row], strnlen(lines[row], LCD_COLUMNS));
    }
    xQueueOverwrite(text_queue, &text); /* only the newest text matters */
}

esp_err_t lcd_start(void)
{
    gpio_config_t pins = {
        .pin_bit_mask = (1ULL << PIN_RS) | (1ULL << PIN_E),
        .mode = GPIO_MODE_OUTPUT,
    };
    for (int i = 0; i < 4; i++) {
        pins.pin_bit_mask |= 1ULL << DATA_PINS[i];
    }
    ESP_RETURN_ON_ERROR(gpio_set_level(PIN_E, 0), TAG, "set E low");
    ESP_RETURN_ON_ERROR(gpio_config(&pins), TAG, "configure pins");

    text_queue = xQueueCreate(1, sizeof(lcd_text_t));
    ESP_RETURN_ON_FALSE(text_queue != NULL, ESP_ERR_NO_MEM, TAG, "create queue");
    if (xTaskCreatePinnedToCore(lcd_task, "lcd", LCD_TASK_STACK, NULL, LCD_TASK_PRIORITY,
                                NULL, LCD_TASK_CORE) != pdPASS) {
        vQueueDelete(text_queue);
        text_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
