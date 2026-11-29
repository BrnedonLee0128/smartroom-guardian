/*
 * app_config.h - SmartRoom Guardian compile-time configuration
 * Board : Seeed Studio XIAO ESP32C3 (any ESP32-C3 works; edit pin map)
 */
#pragma once

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"

/* ------------------------------------------------------------------ */
/* Node identity                                                       */
/* ------------------------------------------------------------------ */
#define APP_NODE_NAME           "SmartRoom Guardian"
#define APP_NODE_TYPE           "Environment Monitor"

/* RainMaker device names (custom app uses the same strings) */
#define DEV_TEMP_NAME           "Room Temperature"
#define DEV_LAMP_NAME           "Lamp"
#define DEV_FAN_NAME            "Fan"
#define DEV_ALARM_NAME          "Alarm"
#define DEV_MON_NAME            "Climate Monitor"

/* ------------------------------------------------------------------ */
/* Pin map (XIAO label -> GPIO)                                        */
/* GPIO2/8/9 are strapping pins: only pulled-up signals are used there */
/* ------------------------------------------------------------------ */
#define PIN_DHT11               GPIO_NUM_2    /* D0  DHT11 DATA (10k pull-up)      */
#define PIN_LDR                 GPIO_NUM_3    /* D1  LDR divider, ADC1_CH3          */
#define LDR_ADC_UNIT            ADC_UNIT_1
#define LDR_ADC_CHANNEL         ADC_CHANNEL_3
#define PIN_LED_LAMP            GPIO_NUM_4    /* D2  Lamp LED (PWM brightness)      */
#define PIN_LED_FAN             GPIO_NUM_5    /* D3  Fan LED / relay (PWM speed)    */
#define PIN_BTN_NET             GPIO_NUM_6    /* D4  Reset / re-handshake button    */
#define PIN_BTN_LOCAL           GPIO_NUM_21    /* D6  Local lamp / alarm-mute button */
#define PIN_I2C_SDA             GPIO_NUM_8    /* D8  OLED SDA                       */
#define PIN_I2C_SCL             GPIO_NUM_9    /* D9  OLED SCL                       */
#define PIN_BUZZER              GPIO_NUM_10   /* D10 Buzzer (via NPN transistor)    */

#define BUZZER_IS_PASSIVE       0             /* 0 = active (on/off), 1 = passive (PWM tone) */
#define BUZZER_TONE_HZ          2700

/* ------------------------------------------------------------------ */
/* OLED                                                                */
/* ------------------------------------------------------------------ */
#define OLED_I2C_ADDR           0x3C
#define OLED_WIDTH              128
#define OLED_HEIGHT             32            /* 0.91" module; set 64 for 0.96" */
#define OLED_I2C_HZ             400000

/* ------------------------------------------------------------------ */
/* LDR divider: 3V3 -- LDR -- ADC -- R_FIXED -- GND (brighter = higher)*/
/* ------------------------------------------------------------------ */
#define LDR_VCC_MV              3300.0f
#define LDR_R_FIXED_OHM         10000.0f
#define LDR_R10_OHM             15000.0f      /* GL5528 resistance at 10 lux */
#define LDR_GAMMA               0.7f
#define LDR_OVERSAMPLE          16

/* ------------------------------------------------------------------ */
/* Defaults (overridden by persisted RainMaker params)                 */
/* ------------------------------------------------------------------ */
#define DEF_SAMPLE_INTERVAL_S   5
#define DEF_TEMP_HIGH_C         32.0f
#define DEF_HUM_HIGH_PCT        80
#define DEF_DARK_PCT            25
#define DEF_FAN_ON_TEMP_C       30.0f
#define DEF_LAMP_BRIGHTNESS     70

#define TEMP_HYST_C             1.0f
#define HUM_HYST_PCT            3
#define LIGHT_HYST_PCT          8
#define HEAT_INDEX_DANGER_C     31.0f
#define DHT_FAULT_LIMIT         3             /* consecutive failures -> alert */

/* ------------------------------------------------------------------ */
/* Cloud reporting policy (respects RainMaker rate limits)             */
/* ------------------------------------------------------------------ */
#define REPORT_MIN_INTERVAL_S   10
#define REPORT_HEARTBEAT_S      300
#define REPORT_DB_TEMP_C        0.3f
#define REPORT_DB_HUM_PCT       2.0f
#define REPORT_DB_LIGHT_PCT     4.0f
#define LINK_REPORT_S           60
#define ALERT_REMIND_S          600           /* re-notify while condition persists */

/* ------------------------------------------------------------------ */
/* Connectivity supervisor                                             */
/* ------------------------------------------------------------------ */
#define NET_BACKOFF_MIN_S       5
#define NET_BACKOFF_MAX_S       60
#define NET_OFFLINE_RESTART_S   900           /* soft-restart after 15 min offline */

/* ------------------------------------------------------------------ */
/* Buttons                                                             */
/* ------------------------------------------------------------------ */
#define BTN_DEBOUNCE_US         30000
#define BTN_WIFI_RESET_MS       3000
#define BTN_FACTORY_RESET_MS    10000
#define BTN_LOCAL_LONG_MS       1500

/* ------------------------------------------------------------------ */
/* FreeRTOS task priorities (higher = more urgent) and stacks          */
/* ------------------------------------------------------------------ */
#define PRIO_BUTTON             7
#define PRIO_CMD                6
#define PRIO_SENSOR             5
#define PRIO_CONN               5
#define PRIO_NOTIFY             4
#define PRIO_CLOUD              4
#define PRIO_OTA                3
#define PRIO_DISPLAY            2

#define STACK_BUTTON            3072
#define STACK_CMD               4096
#define STACK_SENSOR            3584
#define STACK_CONN              3584
#define STACK_NOTIFY            4096
#define STACK_CLOUD             4608
#define STACK_OTA               3584
#define STACK_DISPLAY           3072
