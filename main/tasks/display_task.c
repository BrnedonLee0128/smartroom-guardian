/*
 * Task 8 - Display Task (SSD1306 128x32, 4 lines x 21 chars)
 *
 * Wakes on display_kick() (task notification) or every 1 s for clock/rotation.
 *   Row 0 : T:28.4°C H:65% L:42%
 *   Row 1 : Lamp ON 70%A Fan 3A
 *   Row 2 : W:OK C:OK -55dBm  | Provisioning | net message
 *   Row 3 : OTA status > recent event (4 s) > active alert > rotating info
 */
#include <stdio.h>
#include <string.h>
#include "tasks.h"
#include "app_types.h"
#include "app_state.h"
#include "app_config.h"
#include "ssd1306.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "display";

#define EVENT_SHOW_US  4000000LL

static void display_task(void *arg)
{
    char    l[4][24];
    app_state_t st;
    uint32_t tick = 0;

    ESP_LOGI(TAG, "started");
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        tick++;
        if (!ssd1306_present()) {
            continue;
        }
        app_state_snapshot(&st);
        EventBits_t bits = xEventGroupGetBits(g_sys_events);
        int64_t now = esp_timer_get_time();

        /* row 0: measurements */
        if (st.have_sample) {
            snprintf(l[0], sizeof(l[0]), "T:%.1f\x7F""C H:%.0f%% L:%.0f%%",
                     st.last.temp_c, st.last.humidity, st.last.light_pct);
        } else {
            snprintf(l[0], sizeof(l[0]), "Reading sensors...");
        }

        /* row 1: actuators */
        char lamp[10];
        if (st.lamp_on) snprintf(lamp, sizeof(lamp), "ON%3d%%", st.lamp_brightness);
        else            snprintf(lamp, sizeof(lamp), "OFF   ");
        char fan[4] = "-";
        if (st.fan_on) {
            fan[0] = (char)('0' + (st.fan_speed % 10));
            fan[1] = '\0';
        }
        snprintf(l[1], sizeof(l[1]), "Lmp %s%c Fan %s%c",
                 lamp, st.lamp_auto ? 'A' : ' ', fan, st.fan_auto ? 'A' : ' ');

        /* row 2: connectivity */
        if (bits & EVT_PROVISIONING) {
            snprintf(l[2], sizeof(l[2]), "Provision via app");
        } else if (bits & EVT_IP_UP) {
            snprintf(l[2], sizeof(l[2]), "W:OK C:%s %ddBm",
                     (bits & EVT_MQTT_UP) ? "OK" : "--", st.rssi);
        } else {
            snprintf(l[2], sizeof(l[2]), "%s", st.net_msg);
        }

        /* row 3: priority message */
        if ((bits & EVT_OTA_ACTIVE) || st.ota_msg[0]) {
            snprintf(l[3], sizeof(l[3]), "%s", st.ota_msg[0] ? st.ota_msg : "OTA...");
        } else if (st.event_msg[0] && (now - st.event_us) < EVENT_SHOW_US) {
            snprintf(l[3], sizeof(l[3]), "%s", st.event_msg);
        } else if (st.alert_active) {
            snprintf(l[3], sizeof(l[3]), "!%s%s", st.alert, st.alarm_muted ? " (m)" : "");
        } else {
            uint32_t up = (uint32_t)(now / 1000000LL);
            switch ((tick / 3) % 3) {
            case 0:
                snprintf(l[3], sizeof(l[3]), "HI %.1f\x7F""C %s",
                         st.last.heat_index_c, comfort_to_str(st.last.comfort));
                break;
            case 1:
                snprintf(l[3], sizeof(l[3]), "%.0f lux %s A:%lu",
                         st.last.lux, st.last.is_day ? "Day" : "Night", (unsigned long)st.alert_count);
                break;
            default:
                snprintf(l[3], sizeof(l[3]), "Up %02lu:%02lu:%02lu v%s",
                         (unsigned long)(up / 3600), (unsigned long)(up / 60 % 60),
                         (unsigned long)(up % 60), st.fw_version);
                break;
            }
        }

        ssd1306_clear();
        for (int r = 0; r < 4; r++) {
            l[r][21] = '\0';
            ssd1306_text(0, r, l[r]);
        }
        if (ssd1306_flush() != ESP_OK) {
            ESP_LOGW(TAG, "I2C flush failed");
        }
    }
}

void display_task_start(void)
{
    xTaskCreate(display_task, "display", STACK_DISPLAY, NULL, PRIO_DISPLAY, &g_task_display);
}
