/*
 * Task 6 - Connectivity Supervisor (event-driven Wi-Fi / cloud recovery)
 *
 * Event handlers (default event loop) only set event-group bits and post a
 * net_msg_t - they never block. This task reacts:
 *
 *   WIFI_DOWN      -> start one-shot backoff timer (5,10,20,40,60 s ...)
 *   BACKOFF_TICK   -> still offline? esp_wifi_connect(), double backoff,
 *                     soft-restart after NET_OFFLINE_RESTART_S offline
 *   IP_UP          -> stop timer, reset backoff
 *   MQTT_UP        -> set EVT_RESYNC so Task 2 re-publishes full state
 *   USER_REHANDSHAKE (short press of reset button)
 *                  -> esp_wifi_disconnect() + reconnect (fresh DHCP + TLS/MQTT)
 *
 * Power-outage recovery: credentials live in NVS; on boot app_network
 * reconnects automatically. If the router boots slower than the ESP32-C3,
 * the backoff timer keeps retrying without blocking any other task.
 */
#include <stdio.h>
#include "tasks.h"
#include "app_types.h"
#include "app_state.h"
#include "app_config.h"
#include "buzzer.h"
#include "insights_app.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_rmaker_core.h"
#include "esp_rmaker_common_events.h"

#if __has_include("network_provisioning/manager.h")
#include "network_provisioning/manager.h"
#define PROV_EVT_BASE  NETWORK_PROV_EVENT
#define PROV_EVT_START NETWORK_PROV_START
#define PROV_EVT_END   NETWORK_PROV_END
#elif __has_include("wifi_provisioning/manager.h")
#include "wifi_provisioning/manager.h"
#define PROV_EVT_BASE  WIFI_PROV_EVENT
#define PROV_EVT_START WIFI_PROV_START
#define PROV_EVT_END   WIFI_PROV_END
#endif

static const char *TAG = "conn";

static TimerHandle_t s_backoff_tmr;

static void post(net_evt_id_t id, int32_t reason)
{
    net_msg_t m = { .id = id, .reason = reason };
    xQueueSend(g_q_net, &m, 0);
}

static void backoff_cb(TimerHandle_t t)
{
    (void)t;
    post(NET_EVT_BACKOFF_TICK, 0);
}

/* ---------------- event handlers (non-blocking) ---------------- */
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_CONNECTED) {
            xEventGroupSetBits(g_sys_events, EVT_WIFI_UP);
            post(NET_EVT_WIFI_UP, 0);
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)data;
            xEventGroupClearBits(g_sys_events, EVT_WIFI_UP | EVT_IP_UP | EVT_MQTT_UP);
            post(NET_EVT_WIFI_DOWN, d ? d->reason : 0);
        }
    } else if (base == IP_EVENT) {
        if (id == IP_EVENT_STA_GOT_IP) {
            xEventGroupSetBits(g_sys_events, EVT_IP_UP);
            post(NET_EVT_IP_UP, 0);
        } else if (id == IP_EVENT_STA_LOST_IP) {
            xEventGroupClearBits(g_sys_events, EVT_IP_UP | EVT_MQTT_UP);
            post(NET_EVT_IP_LOST, 0);
        }
    } else if (base == RMAKER_COMMON_EVENT) {
        if (id == RMAKER_MQTT_EVENT_CONNECTED) {
            xEventGroupSetBits(g_sys_events, EVT_MQTT_UP | EVT_RESYNC);
            post(NET_EVT_MQTT_UP, 0);
        } else if (id == RMAKER_MQTT_EVENT_DISCONNECTED) {
            xEventGroupClearBits(g_sys_events, EVT_MQTT_UP);
            post(NET_EVT_MQTT_DOWN, 0);
        }
    } else if (base == RMAKER_EVENT) {
        if (id == RMAKER_EVENT_INIT_DONE) {
            xEventGroupSetBits(g_sys_events, EVT_RMAKER_READY);
        }
#ifdef PROV_EVT_BASE
    } else if (base == PROV_EVT_BASE) {
        if (id == PROV_EVT_START) {
            xEventGroupSetBits(g_sys_events, EVT_PROVISIONING);
            post(NET_EVT_PROV_START, 0);
        } else if (id == PROV_EVT_END) {
            xEventGroupClearBits(g_sys_events, EVT_PROVISIONING);
        }
#endif
    }
}

void conn_register_handlers(void)
{
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(RMAKER_COMMON_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(RMAKER_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
#ifdef PROV_EVT_BASE
    ESP_ERROR_CHECK(esp_event_handler_register(PROV_EVT_BASE, ESP_EVENT_ANY_ID, on_event, NULL));
#endif
}

/* ---------------- helpers ---------------- */
static bool wifi_provisioned(void)
{
    wifi_config_t c;
    if (esp_wifi_get_config(WIFI_IF_STA, &c) != ESP_OK) {
        return false;
    }
    return c.sta.ssid[0] != 0;
}

static void arm_backoff(int seconds)
{
    xTimerChangePeriod(s_backoff_tmr, pdMS_TO_TICKS(seconds * 1000), 0); /* also starts it */
}

/* ---------------- task ---------------- */
static void conn_task(void *arg)
{
    net_msg_t m;
    int       backoff_s     = NET_BACKOFF_MIN_S;
    int64_t   offline_since = esp_timer_get_time();
    char      buf[24];

    ESP_LOGI(TAG, "started");
    for (;;) {
        if (xQueueReceive(g_q_net, &m, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        EventBits_t bits = xEventGroupGetBits(g_sys_events);

        switch (m.id) {
        case NET_EVT_PROV_START:
            app_state_set_net_msg("Provisioning...");
            insights_app_set_state("net", "provisioning");
            break;

        case NET_EVT_WIFI_UP:
            app_state_set_net_msg("WiFi associated");
            break;

        case NET_EVT_IP_UP:
            xTimerStop(s_backoff_tmr, 0);
            backoff_s     = NET_BACKOFF_MIN_S;
            offline_since = 0;
            app_state_set_net_msg("WiFi OK");
            insights_app_set_state("net", "wifi_up");
            ESP_LOGI(TAG, "network up");
            break;

        case NET_EVT_WIFI_DOWN:
        case NET_EVT_IP_LOST:
            if (offline_since == 0) {
                offline_since = esp_timer_get_time();
            }
            snprintf(buf, sizeof(buf), "WiFi lost r=%ld", (long)m.reason);
            app_state_set_net_msg(buf);
            insights_app_set_state("net", "wifi_down");
            if (wifi_provisioned() && !(bits & EVT_PROVISIONING) && !xTimerIsTimerActive(s_backoff_tmr)) {
                arm_backoff(backoff_s);
            }
            ESP_LOGW(TAG, "network down (reason %ld), retry in %d s", (long)m.reason, backoff_s);
            break;

        case NET_EVT_MQTT_UP:
            app_state_set_net_msg("Cloud OK");
            insights_app_set_state("net", "cloud_up");
            ESP_LOGI(TAG, "RainMaker MQTT connected");
            break;

        case NET_EVT_MQTT_DOWN:
            app_state_set_net_msg("Cloud lost");
            insights_app_set_state("net", "cloud_down");
            ESP_LOGW(TAG, "RainMaker MQTT disconnected");
            break;

        case NET_EVT_BACKOFF_TICK:
            if (bits & EVT_IP_UP) {
                break;                               /* recovered meanwhile */
            }
            if (!wifi_provisioned() || (bits & EVT_PROVISIONING)) {
                break;
            }
            if (offline_since &&
                (esp_timer_get_time() - offline_since) > (int64_t)NET_OFFLINE_RESTART_S * 1000000LL) {
                ESP_LOGE(TAG, "offline > %d s, soft restart", NET_OFFLINE_RESTART_S);
                esp_restart();
            }
            {
                esp_err_t e = esp_wifi_connect();
                ESP_LOGI(TAG, "reconnect attempt (%s), next in %d s", esp_err_to_name(e), backoff_s);
            }
            snprintf(buf, sizeof(buf), "Retry in %ds", backoff_s);
            app_state_set_net_msg(buf);
            backoff_s = backoff_s * 2 > NET_BACKOFF_MAX_S ? NET_BACKOFF_MAX_S : backoff_s * 2;
            arm_backoff(backoff_s);
            break;

        case NET_EVT_USER_REHANDSHAKE:
            ESP_LOGW(TAG, "user re-handshake requested");
            app_state_set_net_msg("Re-handshake...");
            buzzer_play(BEEP_ACK);
            if (!wifi_provisioned()) {
                app_state_set_net_msg("Not provisioned");
                break;
            }
            backoff_s = NET_BACKOFF_MIN_S;
            esp_wifi_disconnect();                   /* -> DISCONNECTED -> reconnect */
            arm_backoff(2);                          /* guarantee a fresh connect   */
            break;

        default:
            break;
        }
    }
}

void conn_task_start(void)
{
    s_backoff_tmr = xTimerCreate("net_backoff", pdMS_TO_TICKS(NET_BACKOFF_MIN_S * 1000), pdFALSE, NULL, backoff_cb);
    configASSERT(s_backoff_tmr);
    xTaskCreate(conn_task, "conn", STACK_CONN, NULL, PRIO_CONN, NULL);
}
