/*
 * Task 2 - Cloud Communication Task
 *
 * Waits (event-driven) for EVT_MQTT_UP, then consumes the latest sample from
 * the g_q_cloud mailbox. Reports to RainMaker with a deadband + minimum
 * interval + heartbeat policy. While offline the mailbox keeps only the newest
 * sample, which is reported immediately after reconnection (EVT_RESYNC).
 */
#include <math.h>
#include <stdio.h>
#include "tasks.h"
#include "app_types.h"
#include "app_state.h"
#include "app_config.h"
#include "rmaker_app.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "cloud";

static bool changed(const sensor_sample_t *a, const sensor_sample_t *b)
{
    return fabsf(a->temp_c - b->temp_c)       >= REPORT_DB_TEMP_C  ||
           fabsf(a->humidity - b->humidity)   >= REPORT_DB_HUM_PCT ||
           fabsf(a->light_pct - b->light_pct) >= REPORT_DB_LIGHT_PCT ||
           a->is_day  != b->is_day ||
           a->comfort != b->comfort ||
           a->dht_ok  != b->dht_ok;
}

static void report_link(void)
{
    wifi_ap_record_t ap;
    int rssi = 0;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        rssi = ap.rssi;
    }
    uint32_t up = (uint32_t)(esp_timer_get_time() / 1000000ULL);

    app_state_lock();
    app_state_raw()->rssi = (int8_t)rssi;
    char status[48];
    snprintf(status, sizeof(status), "Online fw %s", app_state_raw()->fw_version);
    app_state_unlock();

    rmaker_report_link(rssi, up, status);
}

static void cloud_task(void *arg)
{
    sensor_sample_t s, last = {0};
    bool    have_last   = false;
    int64_t last_rep_us = 0, last_link_us = 0;

    ESP_LOGI(TAG, "started");
    for (;;) {
        /* 1. Block until the MQTT session is up (no polling) */
        xEventGroupWaitBits(g_sys_events, EVT_MQTT_UP, pdFALSE, pdTRUE, portMAX_DELAY);

        /* 2. Wait for a new sample; timeout drives the link heartbeat */
        bool got = xQueueReceive(g_q_cloud, &s, pdMS_TO_TICKS(LINK_REPORT_S * 1000)) == pdTRUE;

        EventBits_t bits = xEventGroupGetBits(g_sys_events);
        if (!(bits & EVT_MQTT_UP)) {
            if (got) {
                xQueueOverwrite(g_q_cloud, &s);   /* keep it for after reconnect */
            }
            continue;
        }

        bool    force = (bits & EVT_RESYNC) != 0;
        int64_t now   = esp_timer_get_time();

        if (force) {
            xEventGroupClearBits(g_sys_events, EVT_RESYNC);
            app_state_t st;
            app_state_snapshot(&st);
            rmaker_report_actuators_force(st.lamp_on, st.lamp_brightness, st.lamp_auto,
                                          st.fan_on, st.fan_speed, st.fan_auto,
                                          st.alarm_armed, st.alert, st.alert_count);
            if (!got && st.have_sample) {
                s   = st.last;
                got = true;
            }
            ESP_LOGI(TAG, "resync after reconnect");
        }

        if (got && !(bits & EVT_OTA_ACTIVE)) {
            bool due_min = (now - last_rep_us) >= (int64_t)REPORT_MIN_INTERVAL_S * 1000000LL;
            bool due_hb  = (now - last_rep_us) >= (int64_t)REPORT_HEARTBEAT_S * 1000000LL;
            if (force || !have_last || due_hb || (due_min && changed(&s, &last))) {
                rmaker_report_sample(&s);
                last        = s;
                have_last   = true;
                last_rep_us = now;
                ESP_LOGD(TAG, "reported #%lu", (unsigned long)s.seq);
            }
        }

        if (force || (now - last_link_us) >= (int64_t)LINK_REPORT_S * 1000000LL) {
            report_link();
            last_link_us = now;
        }
    }
}

void cloud_task_start(void)
{
    xTaskCreate(cloud_task, "cloud", STACK_CLOUD, NULL, PRIO_CLOUD, NULL);
}
