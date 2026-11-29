/*
 * dht11.c - DHT11 single-wire driver
 *
 * Protocol:
 *   host  : pull LOW >= 18 ms, release (pull-up -> HIGH)
 *   sensor: LOW 80 us, HIGH 80 us, then 40 bits
 *   bit   : LOW 50 us, then HIGH 26-28 us ("0") or 70 us ("1")
 *   frame : RH_int, RH_dec, T_int, T_dec, checksum
 */
#include "dht11.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "dht11";

static gpio_num_t          s_pin = GPIO_NUM_NC;
static SemaphoreHandle_t   s_start_done;
static esp_timer_handle_t  s_start_timer;
static portMUX_TYPE        s_mux = portMUX_INITIALIZER_UNLOCKED;

#define DHT_START_LOW_US   20000
#define DHT_BIT_THRESH_US  45

/* esp_timer callback: start pulse elapsed -> wake the reading task */
static void start_timer_cb(void *arg)
{
    xSemaphoreGive(s_start_done);
}

/* Busy-wait while line == level. Returns elapsed us or -1 on timeout. */
static inline int32_t IRAM_ATTR wait_while(int level, int32_t timeout_us)
{
    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(s_pin) == level) {
        int64_t dt = esp_timer_get_time() - t0;
        if (dt > timeout_us) {
            return -1;
        }
    }
    return (int32_t)(esp_timer_get_time() - t0);
}

esp_err_t dht11_init(gpio_num_t pin)
{
    s_pin = pin;
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << pin,
        .mode         = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    gpio_set_level(pin, 1);

    s_start_done = xSemaphoreCreateBinary();
    configASSERT(s_start_done);

    const esp_timer_create_args_t targs = {
        .callback = start_timer_cb,
        .name     = "dht_start",
    };
    ESP_ERROR_CHECK(esp_timer_create(&targs, &s_start_timer));
    ESP_LOGI(TAG, "DHT11 on GPIO%d", pin);
    return ESP_OK;
}

esp_err_t dht11_read(float *temp_c, float *humidity)
{
    uint8_t  d[5] = {0};
    esp_err_t err = ESP_OK;

    /* 1. Host start signal: LOW for 20 ms, timed by esp_timer (non-busy) */
    xSemaphoreTake(s_start_done, 0);            /* clear stale token */
    gpio_set_level(s_pin, 0);
    esp_timer_start_once(s_start_timer, DHT_START_LOW_US);
    if (xSemaphoreTake(s_start_done, pdMS_TO_TICKS(100)) != pdTRUE) {
        gpio_set_level(s_pin, 1);
        return ESP_ERR_TIMEOUT;
    }

    /* 2. Time-critical part (~4.5 ms) */
    portENTER_CRITICAL(&s_mux);
    gpio_set_level(s_pin, 1);                   /* release line */

    if (wait_while(1, 100) < 0) { err = ESP_ERR_TIMEOUT; goto out; } /* wait response LOW  */
    if (wait_while(0, 100) < 0) { err = ESP_ERR_TIMEOUT; goto out; } /* 80 us LOW          */
    if (wait_while(1, 100) < 0) { err = ESP_ERR_TIMEOUT; goto out; } /* 80 us HIGH         */

    for (int i = 0; i < 40; i++) {
        if (wait_while(0, 80) < 0) { err = ESP_ERR_TIMEOUT; goto out; }   /* 50 us LOW  */
        int32_t high_us = wait_while(1, 100);                             /* data HIGH  */
        if (high_us < 0) { err = ESP_ERR_TIMEOUT; goto out; }
        d[i / 8] <<= 1;
        if (high_us > DHT_BIT_THRESH_US) {
            d[i / 8] |= 1;
        }
    }
out:
    portEXIT_CRITICAL(&s_mux);
    gpio_set_level(s_pin, 1);

    if (err != ESP_OK) {
        return err;
    }

    uint8_t sum = (uint8_t)(d[0] + d[1] + d[2] + d[3]);
    if (sum != d[4]) {
        ESP_LOGD(TAG, "CRC %02x != %02x", sum, d[4]);
        return ESP_ERR_INVALID_CRC;
    }

    float h = d[0] + d[1] * 0.1f;
    float t = d[2] + (d[3] & 0x7F) * 0.1f;
    if (d[3] & 0x80) {
        t = -t;
    }
    if (h > 100.0f || t < -20.0f || t > 80.0f) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *humidity = h;
    *temp_c   = t;
    return ESP_OK;
}
