/*
 * actuators.c - LEDC PWM outputs
 *   CH0 -> Lamp LED (gamma-corrected brightness)
 *   CH1 -> Fan LED / MOSFET (speed 1..5 = 20..100 % duty)
 */
#include "actuators.h"
#include "app_config.h"
#include "driver/ledc.h"
#include "esp_log.h"

static const char *TAG = "act";

#define ACT_TIMER      LEDC_TIMER_0
#define ACT_MODE       LEDC_LOW_SPEED_MODE
#define ACT_RES        LEDC_TIMER_10_BIT
#define ACT_MAX_DUTY   1023
#define CH_LAMP        LEDC_CHANNEL_0
#define CH_FAN         LEDC_CHANNEL_1

static void set_duty(ledc_channel_t ch, uint32_t duty)
{
    ledc_set_duty(ACT_MODE, ch, duty);
    ledc_update_duty(ACT_MODE, ch);
}

esp_err_t actuators_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode      = ACT_MODE,
        .duty_resolution = ACT_RES,
        .timer_num       = ACT_TIMER,
        .freq_hz         = 5000,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&t));

    ledc_channel_config_t c = {
        .speed_mode = ACT_MODE,
        .timer_sel  = ACT_TIMER,
        .intr_type  = LEDC_INTR_DISABLE,
        .duty       = 0,
        .hpoint     = 0,
    };
    c.channel  = CH_LAMP;
    c.gpio_num = PIN_LED_LAMP;
    ESP_ERROR_CHECK(ledc_channel_config(&c));
    c.channel  = CH_FAN;
    c.gpio_num = PIN_LED_FAN;
    ESP_ERROR_CHECK(ledc_channel_config(&c));

    ESP_LOGI(TAG, "Lamp GPIO%d, Fan GPIO%d", PIN_LED_LAMP, PIN_LED_FAN);
    return ESP_OK;
}

void actuator_lamp_set(bool on, int brightness_pct)
{
    if (brightness_pct < 0)   brightness_pct = 0;
    if (brightness_pct > 100) brightness_pct = 100;
    /* perceptual (gamma 2) mapping */
    uint32_t duty = on ? (uint32_t)(ACT_MAX_DUTY * brightness_pct * brightness_pct / 10000) : 0;
    if (on && brightness_pct > 0 && duty < 8) {
        duty = 8;
    }
    set_duty(CH_LAMP, duty);
}

void actuator_fan_set(bool on, int speed)
{
    if (speed < 0) speed = 0;
    if (speed > 5) speed = 5;
    uint32_t duty = (on && speed > 0) ? (uint32_t)(ACT_MAX_DUTY * speed / 5) : 0;
    set_duty(CH_FAN, duty);
}
