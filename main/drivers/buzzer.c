/*
 * buzzer.c - non-blocking buzzer driver
 * A pattern is a list of {on_ms, off_ms} steps advanced by a one-shot
 * esp_timer. No task ever sleeps waiting for the buzzer.
 */
#include "buzzer.h"
#include "app_config.h"
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "buzzer";

#define BZ_MODE    LEDC_LOW_SPEED_MODE
#define BZ_TIMER   LEDC_TIMER_1
#define BZ_CH      LEDC_CHANNEL_2
#define BZ_RES     LEDC_TIMER_10_BIT

typedef struct { uint16_t on_ms, off_ms, hz; } step_t;

static const step_t P_CLICK[] = { {40, 0, 3000} };
static const step_t P_ACK[]   = { {60, 60, 2700}, {60, 0, 2700} };
static const step_t P_ALERT[] = { {250, 150, 2700}, {250, 150, 2700}, {250, 0, 2700} };
static const step_t P_ERROR[] = { {700, 0, 900} };
static const step_t P_STAGE[] = { {150, 0, 2000} };
static const step_t P_OTA[]   = { {90, 60, 1800}, {90, 60, 2400}, {120, 0, 3000} };

static const struct { const step_t *s; uint8_t n; } s_patterns[] = {
    [BEEP_CLICK] = { P_CLICK, 1 },
    [BEEP_ACK]   = { P_ACK,   2 },
    [BEEP_ALERT] = { P_ALERT, 3 },
    [BEEP_ERROR] = { P_ERROR, 1 },
    [BEEP_STAGE] = { P_STAGE, 1 },
    [BEEP_OTA]   = { P_OTA,   3 },
};

static esp_timer_handle_t s_timer;
static portMUX_TYPE       s_lock = portMUX_INITIALIZER_UNLOCKED;
static const step_t      *s_cur;
static uint8_t            s_len, s_idx;
static bool               s_phase_on;

static void tone(bool on, uint16_t hz)
{
#if BUZZER_IS_PASSIVE
    if (on) {
        ledc_set_freq(BZ_MODE, BZ_TIMER, hz);
        ledc_set_duty(BZ_MODE, BZ_CH, 512);      /* 50 % */
    } else {
        ledc_set_duty(BZ_MODE, BZ_CH, 0);
    }
    ledc_update_duty(BZ_MODE, BZ_CH);
#else
    (void)hz;
    gpio_set_level(PIN_BUZZER, on ? 1 : 0);
#endif
}

/* runs in esp_timer task context */
static void step_cb(void *arg)
{
    for (;;) {
        bool     start_tone = false;
        uint16_t hz         = 0;
        uint32_t wait_ms    = 0;

        portENTER_CRITICAL(&s_lock);
        if (!s_cur) {
            portEXIT_CRITICAL(&s_lock);
            tone(false, 0);
            return;
        }
        if (s_phase_on) {                    /* ON phase finished -> OFF gap */
            s_phase_on = false;
            wait_ms    = s_cur[s_idx].off_ms;
        } else {                             /* OFF gap finished -> next step */
            s_idx++;
            if (s_idx >= s_len) {
                s_cur = NULL;
                portEXIT_CRITICAL(&s_lock);
                tone(false, 0);
                return;
            }
            s_phase_on = true;
            start_tone = true;
            hz         = s_cur[s_idx].hz;
            wait_ms    = s_cur[s_idx].on_ms;
        }
        portEXIT_CRITICAL(&s_lock);

        tone(start_tone, hz);
        if (wait_ms > 0) {
            esp_timer_start_once(s_timer, wait_ms * 1000ULL);
            return;
        }
        /* zero-length gap: advance immediately */
    }
}

esp_err_t buzzer_init(void)
{
#if BUZZER_IS_PASSIVE
    ledc_timer_config_t t = {
        .speed_mode      = BZ_MODE,
        .duty_resolution = BZ_RES,
        .timer_num       = BZ_TIMER,
        .freq_hz         = BUZZER_TONE_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&t));
    ledc_channel_config_t c = {
        .speed_mode = BZ_MODE,
        .channel    = BZ_CH,
        .timer_sel  = BZ_TIMER,
        .gpio_num   = PIN_BUZZER,
        .duty       = 0,
        .hpoint     = 0,
        .intr_type  = LEDC_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&c));
#else
    gpio_reset_pin(PIN_BUZZER);
    gpio_set_direction(PIN_BUZZER, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_BUZZER, 0);
#endif
    const esp_timer_create_args_t a = { .callback = step_cb, .name = "buzzer" };
    ESP_ERROR_CHECK(esp_timer_create(&a, &s_timer));
    ESP_LOGI(TAG, "Buzzer GPIO%d (%s)", PIN_BUZZER, BUZZER_IS_PASSIVE ? "passive" : "active");
    return ESP_OK;
}

void buzzer_play(beep_t p)
{
    if (p > BEEP_OTA) {
        return;
    }
    esp_timer_stop(s_timer);                 /* pre-empt running pattern */
    portENTER_CRITICAL(&s_lock);
    s_cur      = s_patterns[p].s;
    s_len      = s_patterns[p].n;
    s_idx      = 0;
    s_phase_on = true;
    uint16_t on_ms = s_cur[0].on_ms;
    uint16_t hz    = s_cur[0].hz;
    portEXIT_CRITICAL(&s_lock);
    tone(true, hz);
    esp_timer_start_once(s_timer, on_ms * 1000ULL);
}

void buzzer_stop(void)
{
    esp_timer_stop(s_timer);
    portENTER_CRITICAL(&s_lock);
    s_cur = NULL;
    portEXIT_CRITICAL(&s_lock);
    tone(false, 0);
}
