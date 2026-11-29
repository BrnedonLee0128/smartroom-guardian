/*
 * Task 3 - Push Notification Task
 *
 * Threshold engine with hysteresis + reminder cooldown.
 *   High temperature   : T  >= Temp High        (clear < Temp High - 1 C)
 *   High humidity      : RH >= Humidity High    (clear < Humidity High - 3 %)
 *   Heat stress        : HI >= 41 C             (clear < 40 C)
 *   Sensor fault       : DHT11 fails 3x in a row (clear on first good read)
 *
 * Delivery: esp_rmaker_raise_alert() -> RainMaker push to every linked phone,
 *           "Alert"/"Alert Count" params -> custom app local notification,
 *           buzzer (if Alarm armed and not muted), OLED, ESP Insights.
 * Offline : newest undelivered alert is held and sent after MQTT reconnects.
 */
#include <stdio.h>
#include <string.h>
#include "tasks.h"
#include "app_types.h"
#include "app_state.h"
#include "app_config.h"
#include "rmaker_app.h"
#include "insights_app.h"
#include "buzzer.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "notify";

typedef enum { AL_TEMP = 0, AL_HUM, AL_HEAT, AL_SENSOR, AL_COUNT } alert_id_t;

typedef struct {
    bool    active;
    int64_t last_push_us;
} alert_slot_t;

static alert_slot_t s_slots[AL_COUNT];
static char         s_pending[128];
static bool         s_have_pending;

static bool mqtt_up(void)
{
    return (xEventGroupGetBits(g_sys_events) & EVT_MQTT_UP) != 0;
}

static void deliver(const char *push_msg)
{
    if (mqtt_up() && rmaker_push_alert(push_msg) == ESP_OK) {
        ESP_LOGW(TAG, "PUSH: %s", push_msg);
        s_have_pending = false;
    } else {
        strlcpy(s_pending, push_msg, sizeof(s_pending));
        s_have_pending = true;
        ESP_LOGW(TAG, "offline, alert queued: %s", push_msg);
    }
}

static void alert_raise(alert_id_t id, const char *push_msg, const char *short_msg)
{
    int64_t now = esp_timer_get_time();
    alert_slot_t *sl = &s_slots[id];
    bool first  = !sl->active;
    bool remind = sl->active && (now - sl->last_push_us) >= (int64_t)ALERT_REMIND_S * 1000000LL;
    if (!first && !remind) {
        return;
    }
    sl->active       = true;
    sl->last_push_us = now;

    deliver(push_msg);
    app_state_set_alert(short_msg, true);

    app_state_t st;
    app_state_snapshot(&st);
    rmaker_report_alert(short_msg, st.alert_count);
    insights_app_count_alert();
    insights_app_set_state("alert", short_msg);

    if (st.alarm_armed && !st.alarm_muted) {
        buzzer_play(BEEP_ALERT);
    }
}

static void alert_clear(alert_id_t id, const char *push_msg)
{
    alert_slot_t *sl = &s_slots[id];
    if (!sl->active) {
        return;
    }
    sl->active = false;
    deliver(push_msg);
    ESP_LOGI(TAG, "cleared: %s", push_msg);
}

static bool any_active(void)
{
    for (int i = 0; i < AL_COUNT; i++) {
        if (s_slots[i].active) return true;
    }
    return false;
}

static void notify_task(void *arg)
{
    sensor_sample_t s;
    char push[128], brief[64];

    ESP_LOGI(TAG, "started");
    for (;;) {
        if (xQueueReceive(g_q_notify, &s, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        /* retry undelivered alert once the cloud is back */
        if (s_have_pending && mqtt_up()) {
            char tmp[128];
            strlcpy(tmp, s_pending, sizeof(tmp));
            deliver(tmp);
        }

        app_state_t st;
        app_state_snapshot(&st);

        /* --- sensor fault --- */
        if (s.dht_err_consec >= DHT_FAULT_LIMIT) {
            alert_raise(AL_SENSOR, "Sensor fault! DHT11 not responding - check wiring",
                  "DHT11 sensor fault");
        } else if (s.dht_ok) {
            alert_clear(AL_SENSOR, "DHT11 sensor recovered");
        }

        if (s.dht_ok) {
            /* --- high temperature --- */
            if (s.temp_c >= st.temp_high_c) {
                snprintf(push,  sizeof(push),  "Warning! High Temperature Detected: %.1f°C", s.temp_c);
                snprintf(brief, sizeof(brief), "High temp %.1fC", s.temp_c);
                alert_raise(AL_TEMP, push, brief);
            } else if (s.temp_c < st.temp_high_c - TEMP_HYST_C) {
                snprintf(push, sizeof(push), "Temperature back to normal: %.1f°C", s.temp_c);
                alert_clear(AL_TEMP, push);
            }

            /* --- high humidity --- */
            if (s.humidity >= st.hum_high_pct) {
                snprintf(push,  sizeof(push),  "Warning! High Humidity Detected: %.0f%% (mould risk)", s.humidity);
                snprintf(brief, sizeof(brief), "High humidity %.0f%%", s.humidity);
                alert_raise(AL_HUM, push, brief);
            } else if (s.humidity < st.hum_high_pct - HUM_HYST_PCT) {
                snprintf(push, sizeof(push), "Humidity back to normal: %.0f%%", s.humidity);
                alert_clear(AL_HUM, push);
            }

            /* --- heat stress (heat index) --- */
            if (s.heat_index_c >= HEAT_INDEX_DANGER_C) {
                snprintf(push,  sizeof(push),  "Danger! Heat index %.1f°C - heat stress risk", s.heat_index_c);
                snprintf(brief, sizeof(brief), "Heat index %.1fC", s.heat_index_c);
                alert_raise(AL_HEAT, push, brief);
            } else if (s.heat_index_c < HEAT_INDEX_DANGER_C - 1.0f) {
                alert_clear(AL_HEAT, "Heat index back to safe level");
            }
        }

        /* --- all clear: reset Alert param, un-mute --- */
        if (!any_active() && st.alert_active) {
            app_state_set_alert("None", false);
            app_state_lock();
            app_state_raw()->alarm_muted = false;
            uint32_t cnt = app_state_raw()->alert_count;
            app_state_unlock();
            rmaker_report_alert("None", cnt);
            insights_app_set_state("alert", "None");
            buzzer_stop();
        }
    }
}

void notify_task_start(void)
{
    xTaskCreate(notify_task, "notify", STACK_NOTIFY, NULL, PRIO_NOTIFY, NULL);
}
