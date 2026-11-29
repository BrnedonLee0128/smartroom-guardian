/*
 * SmartRoom Guardian - Smart Environmental Monitor & Auto-Lighting Controller
 * EGB 4143 Real-Time Embedded Systems - September 2026
 *
 * MCU      : ESP32-C3 (Seeed XIAO ESP32C3), ESP-IDF v5.2+ (no Arduino)
 * Sensors  : DHT11 (temperature/humidity), LDR (light)
 * Outputs  : Lamp LED (PWM), Fan LED/relay (PWM), buzzer, SSD1306 OLED
 * Inputs   : NET button (reset / re-handshake), LOCAL button
 * Cloud    : ESP RainMaker (MQTT/TLS), OTA, push alerts, schedules,
 *            Alexa + Google Home, ESP Insights dashboard
 * App      : custom Flutter app (RainMaker REST API) - see /mobile_app
 *
 * Boot order follows the RainMaker reference examples:
 *   NVS -> drivers -> app_network_init -> event handlers -> node model ->
 *   Insights -> tasks -> esp_rmaker_start -> app_network_start
 */
#include <stdio.h>
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_rmaker_core.h"

#include "app_config.h"
#include "app_types.h"
#include "app_state.h"
#include "dht11.h"
#include "ldr.h"
#include "ssd1306.h"
#include "buzzer.h"
#include "actuators.h"
#include "rmaker_app.h"
#include "insights_app.h"
#include "tasks.h"

/* Wi-Fi + provisioning helper from esp-rainmaker/examples/common */
#if __has_include("app_network.h")
#include "app_network.h"
#define NET_INIT()   app_network_init()
#define NET_START()  app_network_start(POP_TYPE_RANDOM)
#else
#include "app_wifi.h"
#define NET_INIT()   app_wifi_init()
#define NET_START()  app_wifi_start(POP_TYPE_RANDOM)
#endif

static const char *TAG = "app_main";

/* ---------------- global RTOS objects ---------------- */
EventGroupHandle_t g_sys_events;
QueueHandle_t      g_q_cmd;
QueueHandle_t      g_q_cloud;
QueueHandle_t      g_q_notify;
QueueHandle_t      g_q_net;
QueueHandle_t      g_q_ota;
QueueHandle_t      g_q_btn;
TaskHandle_t       g_task_sensor;
TaskHandle_t       g_task_display;

static void create_rtos_objects(void)
{
    g_sys_events = xEventGroupCreate();
    g_q_cmd      = xQueueCreate(12, sizeof(cmd_msg_t));
    g_q_cloud    = xQueueCreate(1,  sizeof(sensor_sample_t));   /* mailbox */
    g_q_notify   = xQueueCreate(1,  sizeof(sensor_sample_t));   /* mailbox */
    g_q_net      = xQueueCreate(10, sizeof(net_msg_t));
    g_q_ota      = xQueueCreate(6,  sizeof(ota_msg_t));
    g_q_btn      = xQueueCreate(16, sizeof(btn_evt_t));
    configASSERT(g_sys_events && g_q_cmd && g_q_cloud && g_q_notify && g_q_net && g_q_ota && g_q_btn);
}

static void boot_splash(void)
{
    if (!ssd1306_present()) {
        return;
    }
    app_state_t st;
    app_state_snapshot(&st);
    char v[24];
    snprintf(v, sizeof(v), "fw %s", st.fw_version);
    ssd1306_clear();
    ssd1306_text(0, 0, "SmartRoom Guardian");
    ssd1306_text(0, 1, "ESP32-C3 RainMaker");
    ssd1306_text(0, 2, v);
    ssd1306_text(0, 3, "Booting...");
    ssd1306_flush();
}

void app_main(void)
{
    /* 1. NVS (Wi-Fi credentials, RainMaker params, claim data) */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    /* 2. Shared state + RTOS objects */
    app_state_init();
    create_rtos_objects();

    /* 3. Drivers */
    actuators_init();
    buzzer_init();
    ssd1306_init(PIN_I2C_SDA, PIN_I2C_SCL, OLED_I2C_ADDR);   /* optional: runs headless if absent */
    boot_splash();
    dht11_init(PIN_DHT11);
    ldr_init();

    /* 4. Network stack (netif, default event loop, Wi-Fi driver) */
    NET_INIT();

    /* 5. Event handlers (non-blocking: set bits + post to queues) */
    conn_register_handlers();
    ota_register_handlers();

    /* 6. RainMaker node model, services, OTA */
    if (rmaker_app_init() != ESP_OK) {
        ESP_LOGE(TAG, "RainMaker init failed - restarting");
        esp_restart();
    }
    rmaker_app_load_persisted();

    /* 7. ESP Insights (must be after node init, before esp_rmaker_start) */
    insights_app_init();

    /* 8. Restore actuators to their persisted state (power-outage recovery) */
    {
        app_state_t st;
        app_state_snapshot(&st);
        actuator_lamp_set(st.lamp_on, st.lamp_brightness);
        actuator_fan_set(st.fan_on, st.fan_speed);
    }

    /* 9. Application tasks */
    display_task_start();
    button_task_start();
    cmd_task_start();
    conn_task_start();
    notify_task_start();
    cloud_task_start();
    ota_task_start();
    sensor_task_start();

    /* 10. Start RainMaker agent, then Wi-Fi (provisioning if no credentials) */
    ESP_ERROR_CHECK(esp_rmaker_start());
    err = NET_START();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi start failed (%s) - restarting", esp_err_to_name(err));
        buzzer_play(BEEP_ERROR);
        esp_restart();
    }

    buzzer_play(BEEP_ACK);
    ESP_LOGI(TAG, "SmartRoom Guardian running. Free heap: %lu bytes",
             (unsigned long)esp_get_free_heap_size());
    /* app_main returns; FreeRTOS tasks keep running */
}
