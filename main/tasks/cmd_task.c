/*
 * Task 4 - Voice Assistant / Remote Command Task
 *
 * Single owner of every actuator. All control paths converge here through
 * one queue, so no actuator mutex is needed and commands are serialised:
 *
 *   Alexa / Google Home --+
 *   RainMaker app        --+--> RainMaker cloud --MQTT--> write_cb --+
 *   Custom Flutter app   --+    (HTTP REST)                          |
 *   RainMaker schedules  ------------------------------------------- +--> g_q_cmd --> cmd_task
 *   Push buttons (Task 7) ------------------------------------------ +
 *   Automation (CMD_SAMPLE from Task 1) ---------------------------- +
 *
 * Voice examples (device names come from RainMaker):
 *   "Hey Google, turn on the lamp"         "Alexa, set lamp to 40 percent"
 *   "Alexa, turn on the fan"               "Hey Google, set fan speed to 3"
 *   "Alexa, what's the room temperature?"  "Alexa, turn off the alarm"
 *
 * Automation:
 *   Lamp Auto : light < Dark Level -> lamp ON, brightness scaled to darkness
 *               light > Dark Level + 8 % -> lamp OFF   (daylight harvesting)
 *   Fan  Auto : T >= Fan On Temp -> fan ON, speed 1..5 by +1 C steps
 *               T <  Fan On Temp - 1 C -> fan OFF
 *   A manual command (cloud/voice/button) on Power disables that Auto mode.
 */
#include <stdio.h>
#include <stdlib.h>
#include "tasks.h"
#include "app_types.h"
#include "app_state.h"
#include "app_config.h"
#include "actuators.h"
#include "buzzer.h"
#include "rmaker_app.h"
#include "esp_log.h"

static const char *TAG = "cmd";

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static bool is_manual(cmd_src_t s) { return s == SRC_CLOUD || s == SRC_LOCAL || s == SRC_SCHEDULE; }

static const char *src_name(cmd_src_t s)
{
    switch (s) {
    case SRC_CLOUD:    return "cloud/voice";
    case SRC_SCHEDULE: return "schedule";
    case SRC_LOCAL:    return "button";
    case SRC_AUTO:     return "auto";
    default:           return "init";
    }
}

/* automation rules - called with state locked */
static void run_automation(app_state_t *st, const sensor_sample_t *s, bool *lamp_chg, bool *fan_chg)
{
    if (st->lamp_auto) {
        float L    = s->light_pct;
        int   dark = st->dark_pct;
        if (!st->lamp_on && L < dark) {
            st->lamp_on = true;
            *lamp_chg   = true;
        } else if (st->lamp_on && L > dark + LIGHT_HYST_PCT) {
            st->lamp_on = false;
            *lamp_chg   = true;
        }
        if (st->lamp_on && dark > 0) {
            int target = 30 + (int)((dark - clampf(L, 0, (float)dark)) * 70.0f / dark);
            target = clampi(target, 30, 100);
            if (abs(target - st->lamp_brightness) >= 10) {
                st->lamp_brightness = target;
                *lamp_chg = true;
            }
        }
    }

    if (st->fan_auto && s->dht_ok) {
        float T  = s->temp_c;
        float on = st->fan_on_temp_c;
        if (!st->fan_on && T >= on) {
            st->fan_on = true;
            *fan_chg   = true;
        } else if (st->fan_on && T < on - TEMP_HYST_C) {
            st->fan_on = false;
            *fan_chg   = true;
        }
        if (st->fan_on) {
            int spd = clampi(1 + (int)(T - on), 1, 5);
            if (spd != st->fan_speed) {
                st->fan_speed = spd;
                *fan_chg = true;
            }
        }
    }
}

static void cmd_task(void *arg)
{
    cmd_msg_t m;
    char ev[24];

    ESP_LOGI(TAG, "started");
    for (;;) {
        if (xQueueReceive(g_q_cmd, &m, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        bool lamp_chg = false, fan_chg = false, alarm_chg = false;
        int  new_interval = 0;
        ev[0] = '\0';

        app_state_lock();
        app_state_t *st = app_state_raw();
        switch (m.id) {
        case CMD_LAMP_POWER:
            st->lamp_on = m.v.b;
            if (st->lamp_on && st->lamp_brightness == 0) st->lamp_brightness = DEF_LAMP_BRIGHTNESS;
            if (is_manual(m.src)) st->lamp_auto = false;
            lamp_chg = true;
            snprintf(ev, sizeof(ev), "Lamp %s", st->lamp_on ? "ON" : "OFF");
            break;
        case CMD_LAMP_BRIGHTNESS:
            st->lamp_brightness = clampi(m.v.i, 0, 100);
            st->lamp_on = st->lamp_brightness > 0;
            if (is_manual(m.src)) st->lamp_auto = false;
            lamp_chg = true;
            snprintf(ev, sizeof(ev), "Lamp %d%%", st->lamp_brightness);
            break;
        case CMD_LAMP_AUTO:
            st->lamp_auto = m.v.b;
            lamp_chg = true;
            snprintf(ev, sizeof(ev), "Lamp auto %s", m.v.b ? "ON" : "OFF");
            break;
        case CMD_FAN_POWER:
            st->fan_on = m.v.b;
            if (st->fan_on && st->fan_speed == 0) st->fan_speed = 3;
            if (is_manual(m.src)) st->fan_auto = false;
            fan_chg = true;
            snprintf(ev, sizeof(ev), "Fan %s", st->fan_on ? "ON" : "OFF");
            break;
        case CMD_FAN_SPEED:
            st->fan_speed = clampi(m.v.i, 0, 5);
            st->fan_on    = st->fan_speed > 0;
            if (is_manual(m.src)) st->fan_auto = false;
            fan_chg = true;
            snprintf(ev, sizeof(ev), "Fan speed %d", st->fan_speed);
            break;
        case CMD_FAN_AUTO:
            st->fan_auto = m.v.b;
            fan_chg = true;
            snprintf(ev, sizeof(ev), "Fan auto %s", m.v.b ? "ON" : "OFF");
            break;
        case CMD_ALARM_ARM:
            st->alarm_armed = m.v.b;
            st->alarm_muted = false;
            alarm_chg = true;
            snprintf(ev, sizeof(ev), "Alarm %s", m.v.b ? "ARMED" : "OFF");
            break;
        case CMD_SET_TEMP_HIGH:
            st->temp_high_c = clampf(m.v.f, 25, 50);
            snprintf(ev, sizeof(ev), "TempHigh %.1fC", st->temp_high_c);
            break;
        case CMD_SET_HUM_HIGH:
            st->hum_high_pct = clampi(m.v.i, 40, 95);
            snprintf(ev, sizeof(ev), "HumHigh %d%%", st->hum_high_pct);
            break;
        case CMD_SET_DARK:
            st->dark_pct = clampi(m.v.i, 5, 80);
            snprintf(ev, sizeof(ev), "Dark lvl %d%%", st->dark_pct);
            break;
        case CMD_SET_FAN_ON_TEMP:
            st->fan_on_temp_c = clampf(m.v.f, 24, 45);
            snprintf(ev, sizeof(ev), "FanOn %.1fC", st->fan_on_temp_c);
            break;
        case CMD_SET_INTERVAL:
            st->interval_s = clampi(m.v.i, 2, 60);
            new_interval   = st->interval_s;
            snprintf(ev, sizeof(ev), "Interval %ds", st->interval_s);
            break;
        case CMD_LOCAL_TOGGLE_LAMP:
            st->lamp_on   = !st->lamp_on;
            st->lamp_auto = false;
            if (st->lamp_on && st->lamp_brightness == 0) st->lamp_brightness = DEF_LAMP_BRIGHTNESS;
            lamp_chg = true;
            snprintf(ev, sizeof(ev), "Btn: Lamp %s", st->lamp_on ? "ON" : "OFF");
            break;
        case CMD_LOCAL_MUTE:
            if (st->alert_active) {
                st->alarm_muted = true;
                snprintf(ev, sizeof(ev), "Alarm muted");
            } else {
                st->fan_on   = !st->fan_on;
                st->fan_auto = false;
                if (st->fan_on && st->fan_speed == 0) st->fan_speed = 3;
                fan_chg = true;
                snprintf(ev, sizeof(ev), "Btn: Fan %s", st->fan_on ? "ON" : "OFF");
            }
            break;
        case CMD_SAMPLE:
            run_automation(st, &m.v.s, &lamp_chg, &fan_chg);
            if (lamp_chg) snprintf(ev, sizeof(ev), "Auto: Lamp %s", st->lamp_on ? "ON" : "OFF");
            else if (fan_chg) snprintf(ev, sizeof(ev), "Auto: Fan %s", st->fan_on ? "ON" : "OFF");
            break;
        default:
            break;
        }
        bool lamp_on = st->lamp_on, lamp_auto = st->lamp_auto;
        int  bri = st->lamp_brightness;
        bool fan_on = st->fan_on, fan_auto = st->fan_auto;
        int  spd = st->fan_speed;
        bool armed = st->alarm_armed, muted = st->alarm_muted;
        app_state_unlock();

        /* --- apply to hardware --- */
        if (lamp_chg) actuator_lamp_set(lamp_on, bri);
        if (fan_chg)  actuator_fan_set(fan_on, spd);
        if ((alarm_chg && !armed) || (m.id == CMD_LOCAL_MUTE && muted)) buzzer_stop();
        if (new_interval) sensor_set_interval(new_interval);

        /* --- report back to cloud (also reflects Auto turned off) --- */
        if (lamp_chg)  rmaker_report_lamp(lamp_on, bri, lamp_auto);
        if (fan_chg)   rmaker_report_fan(fan_on, spd, fan_auto);
        if (alarm_chg) rmaker_report_alarm(armed);

        /* --- user feedback --- */
        if (ev[0]) {
            app_state_set_event(ev);
            ESP_LOGI(TAG, "[%s] %s", src_name(m.src), ev);
        }
        if (m.src == SRC_CLOUD || m.src == SRC_SCHEDULE) {
            buzzer_play(BEEP_ACK);          /* audible confirmation of voice/app command */
        } else if (m.src == SRC_LOCAL) {
            buzzer_play(BEEP_CLICK);
        }
    }
}

void cmd_task_start(void)
{
    xTaskCreate(cmd_task, "cmd", STACK_CMD, NULL, PRIO_CMD, NULL);
}
