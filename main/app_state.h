/*
 * app_state.h - mutex-protected shared system state
 */
#pragma once

#include "app_types.h"

typedef struct {
    /* latest measurement */
    sensor_sample_t last;
    bool            have_sample;

    /* actuators (owned by Task 4: command/voice task) */
    bool     lamp_on;
    int      lamp_brightness;   /* 0..100 */
    bool     lamp_auto;
    bool     fan_on;
    int      fan_speed;         /* 0..5   */
    bool     fan_auto;
    bool     alarm_armed;
    bool     alarm_muted;

    /* thresholds / configuration */
    float    temp_high_c;
    int      hum_high_pct;
    int      dark_pct;
    float    fan_on_temp_c;
    int      interval_s;

    /* alerts */
    char     alert[64];
    uint32_t alert_count;
    bool     alert_active;

    /* system */
    char     net_msg[22];
    char     ota_msg[22];
    char     event_msg[22];     /* transient OLED line (commands, buttons) */
    int64_t  event_us;
    int8_t   rssi;
    char     fw_version[32];
} app_state_t;

void app_state_init(void);
void app_state_lock(void);
void app_state_unlock(void);
app_state_t *app_state_raw(void);             /* only between lock/unlock */
void app_state_snapshot(app_state_t *out);    /* thread-safe copy */

void app_state_set_net_msg(const char *msg);
void app_state_set_ota_msg(const char *msg);
void app_state_set_alert(const char *msg, bool active);
void app_state_set_event(const char *msg);

const char *comfort_to_str(comfort_t c);

/* wake the display task (non-blocking) */
void display_kick(void);
