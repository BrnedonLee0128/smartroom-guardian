/*
 * tasks.h - FreeRTOS task entry points
 *
 *  #  Task            Prio  Trigger (event-driven, no polling delays)
 *  1  sensor_task       5   FreeRTOS software timer -> task notification
 *  2  cloud_task        4   g_q_cloud mailbox + EVT_MQTT_UP event bit
 *  3  notify_task       4   g_q_notify mailbox (threshold engine + push)
 *  4  cmd_task          6   g_q_cmd (RainMaker app / custom app / Alexa / Google / buttons / auto)
 *  5  ota_task          3   g_q_ota (RMAKER_OTA_EVENT)
 *  6  conn_task         5   g_q_net (Wi-Fi / IP / MQTT events, backoff timer)
 *  7  button_task       7   g_q_btn (GPIO ISR)
 *  8  display_task      2   task notification (display_kick) / 1 s refresh
 */
#pragma once

void sensor_task_start(void);
void sensor_set_interval(int seconds);

void cloud_task_start(void);
void notify_task_start(void);
void cmd_task_start(void);

void ota_register_handlers(void);
void ota_task_start(void);

void conn_register_handlers(void);
void conn_task_start(void);

void button_task_start(void);
void display_task_start(void);
