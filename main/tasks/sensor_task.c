/*
 * Task 1 - Sensor Reading Task
 *
 * Period source : FreeRTOS software timer (interval changeable from cloud)
 * Sync          : timer callback -> xTaskNotifyGive -> ulTaskNotifyTake
 * Output        : sensor_sample_t to
 *                   g_q_cloud  (mailbox, xQueueOverwrite) -> Task 2
 *                   g_q_notify (mailbox, xQueueOverwrite) -> Task 3
 *                   g_q_cmd    (CMD_SAMPLE)               -> Task 4 automation
 *                 + shared state (mutex) + ESP Insights metrics
 */
#include <math.h>
#include <string.h>
#include "tasks.h"
#include "app_types.h"
#include "app_state.h"
#include "app_config.h"
#include "dht11.h"
#include "ldr.h"
#include "insights_app.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "sensor";

static TimerHandle_t s_period;

static void period_cb(TimerHandle_t t)
{
    (void)t;
    xTaskNotifyGive(g_task_sensor);
}

void sensor_set_interval(int seconds)
{
    if (seconds < 2)  seconds = 2;     /* DHT11 needs >= 1 s between reads */
    if (seconds > 60) seconds = 60;
    if (s_period) {
        xTimerChangePeriod(s_period, pdMS_TO_TICKS(seconds * 1000), pdMS_TO_TICKS(50));
        ESP_LOGI(TAG, "sample interval -> %d s", seconds);
    }
}

/* NOAA heat index (Rothfusz regression with adjustments) */
static float heat_index_c(float t_c, float rh)
{
    float T  = t_c * 9.0f / 5.0f + 32.0f;
    float hi = 0.5f * (T + 61.0f + (T - 68.0f) * 1.2f + rh * 0.094f);
    if ((hi + T) / 2.0f >= 80.0f) {
        hi = -42.379f + 2.04901523f * T + 10.14333127f * rh
             - 0.22475541f * T * rh - 0.00683783f * T * T
             - 0.05481717f * rh * rh + 0.00122874f * T * T * rh
             + 0.00085282f * T * rh * rh - 0.00000199f * T * T * rh * rh;
        if (rh < 13.0f && T >= 80.0f && T <= 112.0f) {
            hi -= ((13.0f - rh) / 4.0f) * sqrtf((17.0f - fabsf(T - 95.0f)) / 17.0f);
        } else if (rh > 85.0f && T >= 80.0f && T <= 87.0f) {
            hi += ((rh - 85.0f) / 10.0f) * ((87.0f - T) / 5.0f);
        }
    }
    return (hi - 32.0f) * 5.0f / 9.0f;
}

static comfort_t classify(float t, float h)
{
    if (t >= 28.0f) return COMFORT_HOT;
    if (t <  20.0f) return COMFORT_COLD;
    if (h >  70.0f) return COMFORT_HUMID;
    if (h <  30.0f) return COMFORT_DRY;
    return COMFORT_OK;
}

static void sensor_task(void *arg)
{
    uint32_t seq = 0, err_total = 0, err_consec = 0;
    float    last_t = 0, last_h = 0;
    bool     have_valid = false;
    bool     is_day = true;

    ESP_LOGI(TAG, "started");
    for (;;) {
        /* block until the software timer fires (or a manual kick) */
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        sensor_sample_t s;
        memset(&s, 0, sizeof(s));

        /* --- DHT11 --- */
        float t = 0, h = 0;
        esp_err_t e = dht11_read(&t, &h);
        if (e == ESP_OK) {
            err_consec = 0;
            last_t = t;
            last_h = h;
            have_valid = true;
            s.dht_ok = true;
        } else {
            err_total++;
            err_consec++;
            ESP_LOGW(TAG, "DHT11 read failed (%s), consecutive=%lu",
                     esp_err_to_name(e), (unsigned long)err_consec);
            s.dht_ok = false;
        }
        s.temp_c         = last_t;     /* hold last good value on failure */
        s.humidity       = last_h;
        s.dht_err_total  = err_total;
        s.dht_err_consec = err_consec;
        s.heat_index_c   = have_valid ? heat_index_c(last_t, last_h) : 0;
        s.comfort        = have_valid ? classify(last_t, last_h) : COMFORT_UNKNOWN;

        /* --- LDR --- */
        if (ldr_read(&s.light_pct, &s.lux, &s.ldr_mv) != ESP_OK) {
            ESP_LOGE(TAG, "ADC read failed");
        }

        /* --- day/night with hysteresis on user threshold --- */
        app_state_lock();
        int dark = app_state_raw()->dark_pct;
        app_state_unlock();
        if (is_day && s.light_pct < dark) {
            is_day = false;
        } else if (!is_day && s.light_pct > dark + LIGHT_HYST_PCT) {
            is_day = true;
        }
        s.is_day = is_day;
        s.seq    = ++seq;
        s.ts_us  = esp_timer_get_time();

        /* --- publish --- */
        app_state_lock();
        app_state_raw()->last        = s;
        app_state_raw()->have_sample = have_valid;
        app_state_unlock();

        xQueueOverwrite(g_q_cloud,  &s);
        xQueueOverwrite(g_q_notify, &s);

        cmd_msg_t m = { .id = CMD_SAMPLE, .src = SRC_AUTO };
        m.v.s = s;
        if (xQueueSend(g_q_cmd, &m, 0) != pdTRUE) {
            ESP_LOGW(TAG, "cmd queue full, automation skipped");
        }

        insights_app_record(&s);
        display_kick();

        ESP_LOGI(TAG, "#%lu T=%.1fC H=%.0f%% HI=%.1fC L=%.0f%% (%lumV, ~%.0f lux) %s %s",
                 (unsigned long)s.seq, s.temp_c, s.humidity, s.heat_index_c, s.light_pct,
                 (unsigned long)s.ldr_mv, s.lux, comfort_to_str(s.comfort), s.is_day ? "Day" : "Night");
    }
}

void sensor_task_start(void)
{
    app_state_lock();
    int interval = app_state_raw()->interval_s;
    app_state_unlock();
    if (interval < 2) interval = 2;

    xTaskCreate(sensor_task, "sensor", STACK_SENSOR, NULL, PRIO_SENSOR, &g_task_sensor);
    s_period = xTimerCreate("sense_tmr", pdMS_TO_TICKS(interval * 1000), pdTRUE, NULL, period_cb);
    configASSERT(s_period);
    xTimerStart(s_period, 0);
    xTaskNotifyGive(g_task_sensor);    /* first sample immediately */
}
