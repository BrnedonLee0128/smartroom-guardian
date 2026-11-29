/*
 * ssd1306.h - minimal SSD1306 I2C OLED driver (framebuffer, 5x7 text)
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"

esp_err_t ssd1306_init(gpio_num_t sda, gpio_num_t scl, uint8_t addr);
bool      ssd1306_present(void);
void      ssd1306_clear(void);
void      ssd1306_text(int col, int row, const char *s);   /* col: 0..20, row: 0..3 */
void      ssd1306_hbar(int x, int row, int width, int pct); /* progress bar in a text row */
esp_err_t ssd1306_flush(void);
