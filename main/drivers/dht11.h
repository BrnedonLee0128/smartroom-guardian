/*
 * dht11.h - DHT11 single-wire driver (ESP-IDF, FreeRTOS friendly)
 */
#pragma once

#include "esp_err.h"
#include "driver/gpio.h"

esp_err_t dht11_init(gpio_num_t pin);

/*
 * Blocking read (~25 ms total, of which only ~5 ms is a critical section).
 * The 20 ms host start pulse is timed by an esp_timer + semaphore, so the
 * calling task yields the CPU instead of busy-waiting.
 * Returns ESP_OK, ESP_ERR_TIMEOUT (no response) or ESP_ERR_INVALID_CRC.
 */
esp_err_t dht11_read(float *temp_c, float *humidity);
