/*
 * insights_app.c - ESP Insights
 *
 * Built-in : heap, Wi-Fi RSSI, reboot reason, crash/core-dump, error/warning logs
 * Custom   : climate.temp, climate.hum, climate.hi, light.pct, light.lux,
 *            sensor.dht_err, alerts.count  (metrics, graphed on dashboard)
 *            state.net, state.ota, state.alert                (variables)
 * Transport: RainMaker MQTT (node credentials, no separate auth key)
 */
#include "insights_app.h"
#include "esp_log.h"
#include "sdkconfig.h"

#if __has_include("app_insights.h")
#include "app_insights.h"
#define HAVE_APP_INSIGHTS 1
#endif

#if CONFIG_DIAG_ENABLE_METRICS
#include "esp_diagnostics_metrics.h"
#endif
#if CONFIG_DIAG_ENABLE_VARIABLES
#include "esp_diagnostics_variables.h"
#endif

static const char *TAG = "insights_app";
static uint32_t s_alerts;

void insights_app_init(void)
{
#ifdef HAVE_APP_INSIGHTS
    esp_err_t err = app_insights_enable();
    ESP_LOGI(TAG, "ESP Insights %s", err == ESP_OK ? "enabled" : "FAILED");
#else
    ESP_LOGW(TAG, "app_insights component not found - Insights disabled");
#endif

#if CONFIG_DIAG_ENABLE_METRICS
    esp_diag_metrics_register("Climate", "temp",    "Temperature (C)",    "climate.temp",   ESP_DIAG_DATA_TYPE_FLOAT);
    esp_diag_metrics_register("Climate", "hum",     "Humidity (%)",       "climate.hum",    ESP_DIAG_DATA_TYPE_FLOAT);
    esp_diag_metrics_register("Climate", "hi",      "Heat index (C)",     "climate.hi",     ESP_DIAG_DATA_TYPE_FLOAT);
    esp_diag_metrics_register("Light",   "lightp",  "Light level (%)",    "light.pct",      ESP_DIAG_DATA_TYPE_FLOAT);
    esp_diag_metrics_register("Light",   "lux",     "Illuminance (lux)",  "light.lux",      ESP_DIAG_DATA_TYPE_FLOAT);
    esp_diag_metrics_register("Sensor",  "dhterr",  "DHT11 read errors",  "sensor.dht_err", ESP_DIAG_DATA_TYPE_UINT);
    esp_diag_metrics_register("Alerts",  "alerts",  "Alerts raised",      "alerts.count",   ESP_DIAG_DATA_TYPE_UINT);
#endif
#if CONFIG_DIAG_ENABLE_VARIABLES
    esp_diag_variable_register("App", "net",   "Network state", "state.net",   ESP_DIAG_DATA_TYPE_STR);
    esp_diag_variable_register("App", "ota",   "OTA state",     "state.ota",   ESP_DIAG_DATA_TYPE_STR);
    esp_diag_variable_register("App", "alert", "Last alert",    "state.alert", ESP_DIAG_DATA_TYPE_STR);
#endif
}

void insights_app_record(const sensor_sample_t *s)
{
#if CONFIG_DIAG_ENABLE_METRICS
    if (s->dht_ok) {
        esp_diag_metrics_add_float("temp", s->temp_c);
        esp_diag_metrics_add_float("hum",  s->humidity);
        esp_diag_metrics_add_float("hi",   s->heat_index_c);
    }
    esp_diag_metrics_add_float("lightp", s->light_pct);
    esp_diag_metrics_add_float("lux",    s->lux);
    esp_diag_metrics_add_uint("dhterr",  s->dht_err_total);
#else
    (void)s;
#endif
}

void insights_app_set_state(const char *key, const char *val)
{
#if CONFIG_DIAG_ENABLE_VARIABLES
    esp_diag_variable_add_str(key, val);
#else
    (void)key; (void)val;
#endif
}

void insights_app_count_alert(void)
{
    s_alerts++;
#if CONFIG_DIAG_ENABLE_METRICS
    esp_diag_metrics_add_uint("alerts", s_alerts);
#endif
}
