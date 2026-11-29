/*
 * app_types.h - shared data types, RTOS object handles, event bits
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/event_groups.h"
#include "freertos/timers.h"
#include "driver/gpio.h"

/* ------------------------------------------------------------------ */
/* System event-group bits (g_sys_events)                              */
/* ------------------------------------------------------------------ */
#define EVT_WIFI_UP         BIT0   /* associated with AP                 */
#define EVT_IP_UP           BIT1   /* DHCP lease obtained                */
#define EVT_MQTT_UP         BIT2   /* RainMaker MQTT session established */
#define EVT_OTA_ACTIVE      BIT3   /* OTA download in progress           */
#define EVT_RESYNC          BIT4   /* force full cloud report            */
#define EVT_PROVISIONING    BIT5   /* device waiting for provisioning    */
#define EVT_RMAKER_READY    BIT6   /* RainMaker core initialised         */

/* ------------------------------------------------------------------ */
/* Sensor sample (produced by Task 1)                                  */
/* ------------------------------------------------------------------ */
typedef enum {
    COMFORT_OK = 0,
    COMFORT_HOT,
    COMFORT_COLD,
    COMFORT_HUMID,
    COMFORT_DRY,
    COMFORT_UNKNOWN,
} comfort_t;

typedef struct {
    float     temp_c;
    float     humidity;
    float     heat_index_c;
    float     light_pct;
    float     lux;
    uint32_t  ldr_mv;
    bool      dht_ok;
    uint32_t  dht_err_total;
    uint32_t  dht_err_consec;
    comfort_t comfort;
    bool      is_day;
    uint32_t  seq;
    int64_t   ts_us;
} sensor_sample_t;

/* ------------------------------------------------------------------ */
/* Command message (RainMaker write-cb / voice / buttons / auto logic) */
/* ------------------------------------------------------------------ */
typedef enum {
    CMD_LAMP_POWER = 0,
    CMD_LAMP_BRIGHTNESS,
    CMD_LAMP_AUTO,
    CMD_FAN_POWER,
    CMD_FAN_SPEED,
    CMD_FAN_AUTO,
    CMD_ALARM_ARM,
    CMD_SET_TEMP_HIGH,
    CMD_SET_HUM_HIGH,
    CMD_SET_DARK,
    CMD_SET_FAN_ON_TEMP,
    CMD_SET_INTERVAL,
    CMD_LOCAL_TOGGLE_LAMP,
    CMD_LOCAL_MUTE,
    CMD_SAMPLE,              /* new sample -> run automation rules */
} cmd_id_t;

typedef enum {
    SRC_CLOUD = 0,           /* RainMaker app / custom app / Alexa / Google */
    SRC_SCHEDULE,            /* RainMaker schedule or scene                */
    SRC_LOCAL,               /* physical button                            */
    SRC_AUTO,                /* automation rule                            */
    SRC_INIT,                /* restored at boot                           */
} cmd_src_t;

typedef struct {
    cmd_id_t  id;
    cmd_src_t src;
    union {
        bool            b;
        int32_t         i;
        float           f;
        sensor_sample_t s;
    } v;
} cmd_msg_t;

/* ------------------------------------------------------------------ */
/* Connectivity messages (event handlers / button -> Task 6)           */
/* ------------------------------------------------------------------ */
typedef enum {
    NET_EVT_WIFI_UP = 0,
    NET_EVT_WIFI_DOWN,
    NET_EVT_IP_UP,
    NET_EVT_IP_LOST,
    NET_EVT_MQTT_UP,
    NET_EVT_MQTT_DOWN,
    NET_EVT_BACKOFF_TICK,
    NET_EVT_USER_REHANDSHAKE,
    NET_EVT_PROV_START,
} net_evt_id_t;

typedef struct {
    net_evt_id_t id;
    int32_t      reason;
} net_msg_t;

/* ------------------------------------------------------------------ */
/* OTA messages (RMAKER_OTA_EVENT handler -> Task 5)                   */
/* ------------------------------------------------------------------ */
typedef struct {
    int32_t event_id;
} ota_msg_t;

/* ------------------------------------------------------------------ */
/* Button edge (GPIO ISR -> Task 7)                                    */
/* ------------------------------------------------------------------ */
typedef struct {
    gpio_num_t pin;
    int        level;
    int64_t    t_us;
} btn_evt_t;

/* ------------------------------------------------------------------ */
/* Global RTOS objects (created in app_main.c)                         */
/* ------------------------------------------------------------------ */
extern EventGroupHandle_t g_sys_events;
extern QueueHandle_t      g_q_cmd;      /* cmd_msg_t,       depth 12        */
extern QueueHandle_t      g_q_cloud;    /* sensor_sample_t, mailbox depth 1 */
extern QueueHandle_t      g_q_notify;   /* sensor_sample_t, mailbox depth 1 */
extern QueueHandle_t      g_q_net;      /* net_msg_t,       depth 10        */
extern QueueHandle_t      g_q_ota;      /* ota_msg_t,       depth 6         */
extern QueueHandle_t      g_q_btn;      /* btn_evt_t,       depth 16        */

extern TaskHandle_t       g_task_sensor;
extern TaskHandle_t       g_task_display;
