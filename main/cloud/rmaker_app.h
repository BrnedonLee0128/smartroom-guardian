/*
 * rmaker_app.h - ESP RainMaker node / device / parameter model
 *
 * Node  "SmartRoom Guardian" (type "Environment Monitor")
 *  +- Room Temperature (esp.device.temp-sensor) : Temperature          [voice: Alexa]
 *  +- Lamp             (esp.device.light)       : Power, Brightness, Auto
 *  +- Fan              (esp.device.fan)         : Power, Speed, Auto
 *  +- Alarm            (esp.device.switch)      : Power (= alarm armed)
 *  +- Climate Monitor  (esp.device.other)       : Humidity, Heat Index, Light, Lux,
 *                                                 Comfort, Daylight, Alert, Alert Count,
 *                                                 Temp High, Humidity High, Dark Level,
 *                                                 Fan On Temp, Interval, RSSI, Uptime,
 *                                                 Firmware, Status
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "app_types.h"

esp_err_t rmaker_app_init(void);            /* node, devices, services, OTA   */
void      rmaker_app_load_persisted(void);  /* NVS-persisted params -> state  */

void rmaker_report_sample(const sensor_sample_t *s);
void rmaker_report_lamp(bool on, int brightness, bool aut);
void rmaker_report_fan(bool on, int speed, bool aut);
void rmaker_report_alarm(bool armed);
void rmaker_report_alert(const char *msg, uint32_t count);
void rmaker_report_link(int rssi, uint32_t uptime_s, const char *status);

/* Unconditional re-report after MQTT reconnect (state changed while offline) */
void rmaker_report_actuators_force(bool lamp_on, int bri, bool lamp_auto,
                                   bool fan_on, int speed, bool fan_auto,
                                   bool armed, const char *alert, uint32_t alert_count);

/* Push notification to every phone linked to the node (RainMaker alert) */
esp_err_t rmaker_push_alert(const char *msg);
