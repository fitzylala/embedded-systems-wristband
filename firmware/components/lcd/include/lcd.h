#pragma once

#include "esp_err.h"

/*
 * A 16x2 character LCD (HD44780 type), used only by the conductor.
 *
 * Writing to the LCD is slow, so a low-priority task does it. Other tasks
 * only hand over text and never wait for the LCD.
 */

#define LCD_COLUMNS 16

/* Set up the pins and start the LCD task. Call once at boot. */
esp_err_t lcd_start(void);

/* Show two lines of plain ASCII text, cut to 16 characters each. Returns at
 * once. Does nothing if lcd_start() has not succeeded. Not for use in an ISR. */
void lcd_show(const char *line1, const char *line2);
