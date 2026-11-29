/*
 * rmaker_app.c - ESP RainMaker integration
 *
 * Data path : device --MQTT/TLS--> RainMaker cloud --HTTPS REST--> mobile app
 * Control   : app / Alexa / Google --> cloud --MQTT--> write_cb() --> g_q_cmd
 *
 * write_cb() runs in the RainMaker work-queue task. It never touches GPIO;
 * it only converts the request into a cmd_msg_t and posts it to the command
 * task (Task 4), keeping the cloud stack responsive.
 */
#include <string.h>
#include "rmaker_app.h"
#include "app_config.h"
#include "app_state.h"

#include "esp_log.h"
#include "esp_rmaker_core.h"
#include "esp_rmaker_standard_types.h"
#include "esp_rmaker_standard_params.h"
#include "esp_rmaker_standard_devices.h"
#include "esp_rmaker_ota.h"
#include "esp_rmaker_schedule.h"
#include "esp_rmaker_scenes.h"
#include "esp_rmaker_utils.h"

static const char *TAG = "rmaker_app";

/* devices */
static esp_rmaker_device_t *s_dev_temp, *s_dev_lamp, *s_dev_fan, *s_dev_alarm, *s_dev_mon;

/* params */
static esp_rmaker_param_t *p_temp;
static esp_rmaker_param_t *p_lamp_pwr, *p_lamp_bri, *p_lamp_auto;
static esp_rmaker_param_t *p_fan_pwr,  *p_fan_spd,  *p_fan_auto;
static esp_rmaker_param_t *p_alarm_pwr;
static esp_rmaker_param_t *p_hum, *p_hi, *p_light, *p_lux, *p_comfort, *p_daylight;
static esp_rmaker_param_t *p_alert, *p_alert_cnt;
static esp_rmaker_param_t *p_th_temp, *p_th_hum, *p_th_dark, *p_th_fan, *p_interval;
static esp_rmaker_param_t *p_rssi, *p_uptime, *p_fw, *p_status;

#define RW_PERSIST (PROP_FLAG_READ | PROP_FLAG_WRITE | PROP_FLAG_PERSIST)

/* ------------------------------------------------------------------ */
/* value helpers                                                       */
/* ------------------------------------------------------------------ */
static float val_as_float(const esp_rmaker_param_val_t v)
{
    switch (v.type) {
    case RMAKER_VAL_TYPE_FLOAT:   return v.val.f;
    case RMAKER_VAL_TYPE_INTEGER: return (float)v.val.i;
    case RMAKER_VAL_TYPE_BOOLEAN: return v.val.b ? 1.0f : 0.0f;
    default:                      return 0.0f;
    }
}

static int val_as_int(const esp_rmaker_param_val_t v)
{
    switch (v.type) {
    case RMAKER_VAL_TYPE_INTEGER: return v.val.i;
    case RMAKER_VAL_TYPE_FLOAT:   return (int)(v.val.f + 0.5f);
    case RMAKER_VAL_TYPE_BOOLEAN: return v.val.b ? 1 : 0;
    default:                      return 0;
    }
}

static bool val_as_bool(const esp_rmaker_param_val_t v)
{
    switch (v.type) {
    case RMAKER_VAL_TYPE_BOOLEAN: return v.val.b;
    case RMAKER_VAL_TYPE_INTEGER: return v.val.i != 0;
    case RMAKER_VAL_TYPE_FLOAT:   return v.val.f != 0.0f;
    default:                      return false;
    }
}

/* report only when value actually changed (saves MQTT bandwidth) */
static void rep_bool(esp_rmaker_param_t *p, bool v)
{
    esp_rmaker_param_val_t *cur = esp_rmaker_param_get_val(p);
    if (cur && cur->type == RMAKER_VAL_TYPE_BOOLEAN && cur->val.b == v) return;
    esp_rmaker_param_update_and_report(p, esp_rmaker_bool(v));
}

static void rep_int(esp_rmaker_param_t *p, int v)
{
    esp_rmaker_param_val_t *cur = esp_rmaker_param_get_val(p);
    if (cur && cur->type == RMAKER_VAL_TYPE_INTEGER && cur->val.i == v) return;
    esp_rmaker_param_update_and_report(p, esp_rmaker_int(v));
}

static void rep_float(esp_rmaker_param_t *p, float v)
{
    esp_rmaker_param_val_t *cur = esp_rmaker_param_get_val(p);
    if (cur && cur->type == RMAKER_VAL_TYPE_FLOAT && cur->val.f == v) return;
    esp_rmaker_param_update_and_report(p, esp_rmaker_float(v));
}

static void rep_str(esp_rmaker_param_t *p, const char *v)
{
    esp_rmaker_param_val_t *cur = esp_rmaker_param_get_val(p);
    if (cur && cur->type == RMAKER_VAL_TYPE_STRING && cur->val.s && strcmp(cur->val.s, v) == 0) return;
    esp_rmaker_param_update_and_report(p, esp_rmaker_str(v));
}

static float round1(float x) { return (float)((int)(x * 10.0f + (x >= 0 ? 0.5f : -0.5f))) / 10.0f; }

/* ------------------------------------------------------------------ */
/* param factories                                                     */
/* ------------------------------------------------------------------ */
static esp_rmaker_param_t *ro_float(esp_rmaker_device_t *d, const char *name, const char *type, float v)
{
    esp_rmaker_param_t *p = esp_rmaker_param_create(name, type, esp_rmaker_float(v), PROP_FLAG_READ);
    esp_rmaker_param_add_ui_type(p, ESP_RMAKER_UI_TEXT);
    esp_rmaker_device_add_param(d, p);
    return p;
}

static esp_rmaker_param_t *ro_int(esp_rmaker_device_t *d, const char *name, const char *type, int v)
{
    esp_rmaker_param_t *p = esp_rmaker_param_create(name, type, esp_rmaker_int(v), PROP_FLAG_READ);
    esp_rmaker_param_add_ui_type(p, ESP_RMAKER_UI_TEXT);
    esp_rmaker_device_add_param(d, p);
    return p;
}

static esp_rmaker_param_t *ro_str(esp_rmaker_device_t *d, const char *name, const char *type, const char *v)
{
    esp_rmaker_param_t *p = esp_rmaker_param_create(name, type, esp_rmaker_str(v), PROP_FLAG_READ);
    esp_rmaker_param_add_ui_type(p, ESP_RMAKER_UI_TEXT);
    esp_rmaker_device_add_param(d, p);
    return p;
}

static esp_rmaker_param_t *rw_slider_f(esp_rmaker_device_t *d, const char *name, const char *type,
                                       float v, float mn, float mx, float step)
{
    esp_rmaker_param_t *p = esp_rmaker_param_create(name, type, esp_rmaker_float(v), RW_PERSIST);
    esp_rmaker_param_add_ui_type(p, ESP_RMAKER_UI_SLIDER);
    esp_rmaker_param_add_bounds(p, esp_rmaker_float(mn), esp_rmaker_float(mx), esp_rmaker_float(step));
    esp_rmaker_device_add_param(d, p);
    return p;
}

static esp_rmaker_param_t *rw_slider_i(esp_rmaker_device_t *d, const char *name, const char *type,
                                       int v, int mn, int mx, int step)
{
    esp_rmaker_param_t *p = esp_rmaker_param_create(name, type, esp_rmaker_int(v), RW_PERSIST);
    esp_rmaker_param_add_ui_type(p, ESP_RMAKER_UI_SLIDER);
    esp_rmaker_param_add_bounds(p, esp_rmaker_int(mn), esp_rmaker_int(mx), esp_rmaker_int(step));
    esp_rmaker_device_add_param(d, p);
    return p;
}

static esp_rmaker_param_t *rw_toggle(esp_rmaker_device_t *d, const char *name, const char *type, bool v)
{
    esp_rmaker_param_t *p = esp_rmaker_param_create(name, type, esp_rmaker_bool(v), RW_PERSIST);
    esp_rmaker_param_add_ui_type(p, ESP_RMAKER_UI_TOGGLE);
    esp_rmaker_device_add_param(d, p);
    return p;
}

/* ------------------------------------------------------------------ */
/* write callback (cloud / app / voice / schedule -> command queue)    */
/* ------------------------------------------------------------------ */
static esp_err_t write_cb(const esp_rmaker_device_t *device, const esp_rmaker_param_t *param,
                          const esp_rmaker_param_val_t val, void *priv, esp_rmaker_write_ctx_t *ctx)
{
    const char *pn = esp_rmaker_param_get_name(param);
    cmd_msg_t m = { .src = SRC_CLOUD };
    bool have_cmd = true;

    if (ctx) {
        if (ctx->src == ESP_RMAKER_REQ_SRC_SCHEDULE) m.src = SRC_SCHEDULE;
        else if (ctx->src == ESP_RMAKER_REQ_SRC_INIT) m.src = SRC_INIT;
    }

    if (strcmp(pn, ESP_RMAKER_DEF_NAME_PARAM) == 0) {
        have_cmd = false;                                   /* rename only */
    } else if (device == s_dev_lamp) {
        if (strcmp(pn, ESP_RMAKER_DEF_POWER_NAME) == 0)           { m.id = CMD_LAMP_POWER;      m.v.b = val_as_bool(val); }
        else if (strcmp(pn, ESP_RMAKER_DEF_BRIGHTNESS_NAME) == 0) { m.id = CMD_LAMP_BRIGHTNESS; m.v.i = val_as_int(val); }
        else if (strcmp(pn, "Auto") == 0)                          { m.id = CMD_LAMP_AUTO;       m.v.b = val_as_bool(val); }
        else have_cmd = false;
    } else if (device == s_dev_fan) {
        if (strcmp(pn, ESP_RMAKER_DEF_POWER_NAME) == 0)            { m.id = CMD_FAN_POWER;  m.v.b = val_as_bool(val); }
        else if (strcmp(pn, ESP_RMAKER_DEF_SPEED_NAME) == 0)       { m.id = CMD_FAN_SPEED;  m.v.i = val_as_int(val); }
        else if (strcmp(pn, "Auto") == 0)                          { m.id = CMD_FAN_AUTO;   m.v.b = val_as_bool(val); }
        else have_cmd = false;
    } else if (device == s_dev_alarm) {
        if (strcmp(pn, ESP_RMAKER_DEF_POWER_NAME) == 0)            { m.id = CMD_ALARM_ARM;  m.v.b = val_as_bool(val); }
        else have_cmd = false;
    } else if (device == s_dev_mon) {
        if (strcmp(pn, "Temp High") == 0)          { m.id = CMD_SET_TEMP_HIGH;   m.v.f = val_as_float(val); }
        else if (strcmp(pn, "Humidity High") == 0) { m.id = CMD_SET_HUM_HIGH;    m.v.i = val_as_int(val); }
        else if (strcmp(pn, "Dark Level") == 0)    { m.id = CMD_SET_DARK;        m.v.i = val_as_int(val); }
        else if (strcmp(pn, "Fan On Temp") == 0)   { m.id = CMD_SET_FAN_ON_TEMP; m.v.f = val_as_float(val); }
        else if (strcmp(pn, "Interval") == 0)      { m.id = CMD_SET_INTERVAL;    m.v.i = val_as_int(val); }
        else have_cmd = false;
    } else {
        have_cmd = false;
    }

    ESP_LOGI(TAG, "write %s.%s (src=%d)", esp_rmaker_device_get_name(device), pn, ctx ? (int)ctx->src : -1);

    if (have_cmd && xQueueSend(g_q_cmd, &m, 0) != pdTRUE) {
        ESP_LOGE(TAG, "command queue full - request dropped");
        return ESP_FAIL;
    }
    /* acknowledge to cloud immediately */
    esp_rmaker_param_update_and_report(param, val);
    return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* init                                                                */
/* ------------------------------------------------------------------ */
esp_err_t rmaker_app_init(void)
{
    esp_rmaker_config_t cfg = { .enable_time_sync = false };
    esp_rmaker_node_t *node = esp_rmaker_node_init(&cfg, APP_NODE_NAME, APP_NODE_TYPE);
    if (!node) {
        ESP_LOGE(TAG, "esp_rmaker_node_init failed");
        return ESP_FAIL;
    }

    /* 1. Temperature sensor (standard type -> Alexa "what's the temperature") */
    s_dev_temp = esp_rmaker_temp_sensor_device_create(DEV_TEMP_NAME, NULL, 0.0f);
    p_temp     = esp_rmaker_device_get_param_by_name(s_dev_temp, ESP_RMAKER_DEF_TEMPERATURE_NAME);
    esp_rmaker_node_add_device(node, s_dev_temp);

    /* 2. Lamp (standard light -> "Hey Google, turn on the lamp / set lamp to 40%") */
    s_dev_lamp = esp_rmaker_lightbulb_device_create(DEV_LAMP_NAME, NULL, false);
    esp_rmaker_device_add_cb(s_dev_lamp, write_cb, NULL);
    esp_rmaker_device_add_param(s_dev_lamp,
        esp_rmaker_brightness_param_create(ESP_RMAKER_DEF_BRIGHTNESS_NAME, DEF_LAMP_BRIGHTNESS));
    p_lamp_pwr  = esp_rmaker_device_get_param_by_name(s_dev_lamp, ESP_RMAKER_DEF_POWER_NAME);
    p_lamp_bri  = esp_rmaker_device_get_param_by_name(s_dev_lamp, ESP_RMAKER_DEF_BRIGHTNESS_NAME);
    p_lamp_auto = rw_toggle(s_dev_lamp, "Auto", "custom.param.auto", true);
    esp_rmaker_node_add_device(node, s_dev_lamp);

    /* 3. Fan (standard fan -> "Alexa, turn on the fan / set fan speed to 3") */
    s_dev_fan = esp_rmaker_fan_device_create(DEV_FAN_NAME, NULL, false);
    esp_rmaker_device_add_cb(s_dev_fan, write_cb, NULL);
    esp_rmaker_device_add_param(s_dev_fan, esp_rmaker_speed_param_create(ESP_RMAKER_DEF_SPEED_NAME, 3));
    p_fan_pwr  = esp_rmaker_device_get_param_by_name(s_dev_fan, ESP_RMAKER_DEF_POWER_NAME);
    p_fan_spd  = esp_rmaker_device_get_param_by_name(s_dev_fan, ESP_RMAKER_DEF_SPEED_NAME);
    p_fan_auto = rw_toggle(s_dev_fan, "Auto", "custom.param.auto", true);
    esp_rmaker_node_add_device(node, s_dev_fan);

    /* 4. Alarm (switch: Power = armed -> "Alexa, turn off the alarm") */
    s_dev_alarm = esp_rmaker_switch_device_create(DEV_ALARM_NAME, NULL, true);
    esp_rmaker_device_add_cb(s_dev_alarm, write_cb, NULL);
    p_alarm_pwr = esp_rmaker_device_get_param_by_name(s_dev_alarm, ESP_RMAKER_DEF_POWER_NAME);
    esp_rmaker_node_add_device(node, s_dev_alarm);

    /* 5. Climate Monitor (custom device: analytics + thresholds) */
    s_dev_mon = esp_rmaker_device_create(DEV_MON_NAME, "esp.device.other", NULL);
    esp_rmaker_device_add_cb(s_dev_mon, write_cb, NULL);
    esp_rmaker_device_add_param(s_dev_mon, esp_rmaker_name_param_create(ESP_RMAKER_DEF_NAME_PARAM, DEV_MON_NAME));

    p_hum       = ro_float(s_dev_mon, "Humidity",    "custom.param.humidity",   0);
    p_hi        = ro_float(s_dev_mon, "Heat Index",  "custom.param.heatindex",  0);
    p_light     = ro_int  (s_dev_mon, "Light",       "custom.param.light",      0);
    p_lux       = ro_int  (s_dev_mon, "Lux",         "custom.param.lux",        0);
    p_comfort   = ro_str  (s_dev_mon, "Comfort",     "custom.param.comfort",    "Unknown");
    p_daylight  = ro_str  (s_dev_mon, "Daylight",    "custom.param.daylight",   "Unknown");
    p_alert     = ro_str  (s_dev_mon, "Alert",       "custom.param.alert",      "None");
    p_alert_cnt = ro_int  (s_dev_mon, "Alert Count", "custom.param.alertcount", 0);

    p_th_temp   = rw_slider_f(s_dev_mon, "Temp High",     "custom.param.th.temp", DEF_TEMP_HIGH_C,   25, 50, 0.5f);
    p_th_hum    = rw_slider_i(s_dev_mon, "Humidity High", "custom.param.th.hum",  DEF_HUM_HIGH_PCT,  40, 95, 1);
    p_th_dark   = rw_slider_i(s_dev_mon, "Dark Level",    "custom.param.th.dark", DEF_DARK_PCT,       5, 80, 1);
    p_th_fan    = rw_slider_f(s_dev_mon, "Fan On Temp",   "custom.param.th.fan",  DEF_FAN_ON_TEMP_C, 24, 45, 0.5f);
    p_interval  = rw_slider_i(s_dev_mon, "Interval",      "custom.param.interval", DEF_SAMPLE_INTERVAL_S, 2, 60, 1);

    p_rssi      = ro_int(s_dev_mon, "RSSI",     "custom.param.rssi",    0);
    p_uptime    = ro_int(s_dev_mon, "Uptime",   "custom.param.uptime",  0);
    app_state_t st;
    app_state_snapshot(&st);
    p_fw        = ro_str(s_dev_mon, "Firmware", "custom.param.fw",      st.fw_version);
    p_status    = ro_str(s_dev_mon, "Status",   "custom.param.status",  "Booting");

    esp_rmaker_device_assign_primary_param(s_dev_mon, p_hum);
    esp_rmaker_node_add_device(node, s_dev_mon);

    /* Services */
    esp_rmaker_ota_enable_default();          /* OTA via RainMaker MQTT topics      */
    esp_rmaker_timezone_service_enable();     /* needed by schedules                */
    esp_rmaker_schedule_enable();             /* time-based automation              */
    esp_rmaker_scenes_enable();               /* scenes                             */
    esp_rmaker_system_serv_config_t sys = {
        .flags                = SYSTEM_SERV_FLAGS_ALL,
        .reboot_seconds       = 2,
        .reset_seconds        = 2,
        .reset_reboot_seconds = 2,
    };
    esp_rmaker_system_service_enable(&sys);   /* remote reboot / reset              */

    ESP_LOGI(TAG, "RainMaker node model created (5 devices)");
    return ESP_OK;
}

void rmaker_app_load_persisted(void)
{
    app_state_lock();
    app_state_t *st = app_state_raw();
    esp_rmaker_param_val_t *v;
    if ((v = esp_rmaker_param_get_val(p_lamp_pwr)))  st->lamp_on         = val_as_bool(*v);
    if ((v = esp_rmaker_param_get_val(p_lamp_bri)))  st->lamp_brightness = val_as_int(*v);
    if ((v = esp_rmaker_param_get_val(p_lamp_auto))) st->lamp_auto       = val_as_bool(*v);
    if ((v = esp_rmaker_param_get_val(p_fan_pwr)))   st->fan_on          = val_as_bool(*v);
    if ((v = esp_rmaker_param_get_val(p_fan_spd)))   st->fan_speed       = val_as_int(*v);
    if ((v = esp_rmaker_param_get_val(p_fan_auto)))  st->fan_auto        = val_as_bool(*v);
    if ((v = esp_rmaker_param_get_val(p_alarm_pwr))) st->alarm_armed     = val_as_bool(*v);
    if ((v = esp_rmaker_param_get_val(p_th_temp)))   st->temp_high_c     = val_as_float(*v);
    if ((v = esp_rmaker_param_get_val(p_th_hum)))    st->hum_high_pct    = val_as_int(*v);
    if ((v = esp_rmaker_param_get_val(p_th_dark)))   st->dark_pct        = val_as_int(*v);
    if ((v = esp_rmaker_param_get_val(p_th_fan)))    st->fan_on_temp_c   = val_as_float(*v);
    if ((v = esp_rmaker_param_get_val(p_interval)))  st->interval_s      = val_as_int(*v);
    if (st->interval_s < 2) st->interval_s = 2;
    ESP_LOGI(TAG, "restored: lamp=%d/%d%% auto=%d fan=%d/%d auto=%d alarm=%d Th=%.1f Hh=%d dark=%d fanT=%.1f int=%ds",
             st->lamp_on, st->lamp_brightness, st->lamp_auto, st->fan_on, st->fan_speed, st->fan_auto,
             st->alarm_armed, st->temp_high_c, st->hum_high_pct, st->dark_pct, st->fan_on_temp_c, st->interval_s);
    app_state_unlock();
}

/* ------------------------------------------------------------------ */
/* reporting                                                           */
/* ------------------------------------------------------------------ */
void rmaker_report_sample(const sensor_sample_t *s)
{
    if (s->dht_ok) {
        rep_float(p_temp, round1(s->temp_c));
        rep_float(p_hum,  round1(s->humidity));
        rep_float(p_hi,   round1(s->heat_index_c));
        rep_str(p_comfort, comfort_to_str(s->comfort));
    }
    rep_int(p_light, (int)(s->light_pct + 0.5f));
    rep_int(p_lux,   (int)(s->lux + 0.5f));
    rep_str(p_daylight, s->is_day ? "Day" : "Night");
}

void rmaker_report_lamp(bool on, int brightness, bool aut)
{
    rep_bool(p_lamp_pwr, on);
    rep_int(p_lamp_bri, brightness);
    rep_bool(p_lamp_auto, aut);
}

void rmaker_report_fan(bool on, int speed, bool aut)
{
    rep_bool(p_fan_pwr, on);
    rep_int(p_fan_spd, speed);
    rep_bool(p_fan_auto, aut);
}

void rmaker_report_alarm(bool armed)
{
    rep_bool(p_alarm_pwr, armed);
}

void rmaker_report_alert(const char *msg, uint32_t count)
{
    rep_str(p_alert, msg);
    rep_int(p_alert_cnt, (int)count);
}

void rmaker_report_link(int rssi, uint32_t uptime_s, const char *status)
{
    rep_int(p_rssi, rssi);
    rep_int(p_uptime, (int)uptime_s);
    rep_str(p_status, status);
}

void rmaker_report_actuators_force(bool lamp_on, int bri, bool lamp_auto,
                                   bool fan_on, int speed, bool fan_auto,
                                   bool armed, const char *alert, uint32_t alert_count)
{
    esp_rmaker_param_update_and_report(p_lamp_pwr,  esp_rmaker_bool(lamp_on));
    esp_rmaker_param_update_and_report(p_lamp_bri,  esp_rmaker_int(bri));
    esp_rmaker_param_update_and_report(p_lamp_auto, esp_rmaker_bool(lamp_auto));
    esp_rmaker_param_update_and_report(p_fan_pwr,   esp_rmaker_bool(fan_on));
    esp_rmaker_param_update_and_report(p_fan_spd,   esp_rmaker_int(speed));
    esp_rmaker_param_update_and_report(p_fan_auto,  esp_rmaker_bool(fan_auto));
    esp_rmaker_param_update_and_report(p_alarm_pwr, esp_rmaker_bool(armed));
    esp_rmaker_param_update_and_report(p_alert,     esp_rmaker_str(alert));
    esp_rmaker_param_update_and_report(p_alert_cnt, esp_rmaker_int((int)alert_count));
}

esp_err_t rmaker_push_alert(const char *msg)
{
    esp_err_t err = esp_rmaker_raise_alert(msg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "raise_alert failed: %s", esp_err_to_name(err));
    }
    return err;
}
