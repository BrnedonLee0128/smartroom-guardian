/*
 * app_state.c - mutex-protected shared system state
 */
#include <string.h>
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "app_state.h"
#include "app_config.h"

static app_state_t        s_state;
static SemaphoreHandle_t  s_mutex;

void app_state_init(void)
{
    s_mutex = xSemaphoreCreateMutex();
    configASSERT(s_mutex);

    memset(&s_state, 0, sizeof(s_state));
    s_state.lamp_brightness = DEF_LAMP_BRIGHTNESS;
    s_state.lamp_auto       = true;
    s_state.fan_auto        = true;
    s_state.alarm_armed     = true;
    s_state.temp_high_c     = DEF_TEMP_HIGH_C;
    s_state.hum_high_pct    = DEF_HUM_HIGH_PCT;
    s_state.dark_pct        = DEF_DARK_PCT;
    s_state.fan_on_temp_c   = DEF_FAN_ON_TEMP_C;
    s_state.interval_s      = DEF_SAMPLE_INTERVAL_S;
    s_state.rssi            = 0;
    s_state.last.comfort    = COMFORT_UNKNOWN;
    strlcpy(s_state.alert,   "None",    sizeof(s_state.alert));
    strlcpy(s_state.net_msg, "Booting", sizeof(s_state.net_msg));
    strlcpy(s_state.fw_version, esp_app_get_description()->version,
            sizeof(s_state.fw_version));
}

void app_state_lock(void)   { xSemaphoreTake(s_mutex, portMAX_DELAY); }
void app_state_unlock(void) { xSemaphoreGive(s_mutex); }
app_state_t *app_state_raw(void) { return &s_state; }

void app_state_snapshot(app_state_t *out)
{
    app_state_lock();
    memcpy(out, &s_state, sizeof(*out));
    app_state_unlock();
}

void app_state_set_net_msg(const char *msg)
{
    app_state_lock();
    strlcpy(s_state.net_msg, msg, sizeof(s_state.net_msg));
    app_state_unlock();
    display_kick();
}

void app_state_set_ota_msg(const char *msg)
{
    app_state_lock();
    strlcpy(s_state.ota_msg, msg, sizeof(s_state.ota_msg));
    app_state_unlock();
    display_kick();
}

void app_state_set_alert(const char *msg, bool active)
{
    app_state_lock();
    strlcpy(s_state.alert, msg, sizeof(s_state.alert));
    s_state.alert_active = active;
    if (active) {
        s_state.alert_count++;
    }
    app_state_unlock();
    display_kick();
}

void app_state_set_event(const char *msg)
{
    app_state_lock();
    strlcpy(s_state.event_msg, msg, sizeof(s_state.event_msg));
    s_state.event_us = esp_timer_get_time();
    app_state_unlock();
    display_kick();
}

const char *comfort_to_str(comfort_t c)
{
    switch (c) {
    case COMFORT_OK:    return "Comfortable";
    case COMFORT_HOT:   return "Hot";
    case COMFORT_COLD:  return "Cold";
    case COMFORT_HUMID: return "Humid";
    case COMFORT_DRY:   return "Dry";
    default:            return "Unknown";
    }
}

void display_kick(void)
{
    if (g_task_display) {
        xTaskNotifyGive(g_task_display);
    }
}
