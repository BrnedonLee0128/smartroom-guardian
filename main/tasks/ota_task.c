/*
 * Task 5 - OTA Update Task
 *
 * RainMaker downloads the image in its own context (esp_rmaker_ota_enable_default,
 * OTA over MQTT topics, HTTPS download, rollback enabled). This task supervises:
 *   - RMAKER_OTA_EVENT_* -> g_q_ota -> OLED status, buzzer, EVT_OTA_ACTIVE bit
 *     (cloud task pauses sensor uploads while EVT_OTA_ACTIVE is set)
 *   - After reboot: detects a new firmware version (NVS) and pushes
 *     "Firmware updated: x -> y" once the cloud is connected.
 */
#include <stdio.h>
#include <string.h>
#include "tasks.h"
#include "app_types.h"
#include "app_state.h"
#include "app_config.h"
#include "buzzer.h"
#include "rmaker_app.h"
#include "insights_app.h"
#include "esp_rmaker_core.h"
#include "esp_rmaker_ota.h"
#include "esp_ota_ops.h"
#include "esp_event.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "ota";

static void ota_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    ota_msg_t m = { .event_id = id };
    xQueueSend(g_q_ota, &m, 0);
}

void ota_register_handlers(void)
{
    ESP_ERROR_CHECK(esp_event_handler_register(RMAKER_OTA_EVENT, ESP_EVENT_ANY_ID, ota_event_handler, NULL));
}

/* compare running version with the one stored at last boot */
static bool check_version_change(char *prev, size_t n, const char *cur)
{
    nvs_handle_t h;
    bool changed = false;
    if (nvs_open("app", NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    size_t len = n;
    if (nvs_get_str(h, "fw_ver", prev, &len) == ESP_OK) {
        changed = strcmp(prev, cur) != 0;
    } else {
        prev[0] = '\0';
    }
    if (changed || prev[0] == '\0') {
        nvs_set_str(h, "fw_ver", cur);
        nvs_commit(h);
    }
    nvs_close(h);
    return changed;
}

static void ota_task(void *arg)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    app_state_t st;
    app_state_snapshot(&st);
    ESP_LOGI(TAG, "running '%s' fw %s", run ? run->label : "?", st.fw_version);

    char prev[32];
    bool updated = check_version_change(prev, sizeof(prev), st.fw_version);
    if (updated) {
        /* wait (event-driven) for cloud before announcing */
        EventBits_t b = xEventGroupWaitBits(g_sys_events, EVT_MQTT_UP, pdFALSE, pdTRUE, pdMS_TO_TICKS(180000));
        char msg[96];
        snprintf(msg, sizeof(msg), "Firmware updated OTA: %s -> %s", prev, st.fw_version);
        if (b & EVT_MQTT_UP) {
            rmaker_push_alert(msg);
        }
        app_state_set_event("FW updated OK");
        insights_app_set_state("ota", "updated");
        buzzer_play(BEEP_OTA);
        ESP_LOGW(TAG, "%s", msg);
    }

    ota_msg_t m;
    for (;;) {
        if (xQueueReceive(g_q_ota, &m, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        switch (m.event_id) {
        case RMAKER_OTA_EVENT_STARTING:
            xEventGroupSetBits(g_sys_events, EVT_OTA_ACTIVE);
            app_state_set_ota_msg("OTA: starting");
            insights_app_set_state("ota", "starting");
            buzzer_play(BEEP_OTA);
            ESP_LOGW(TAG, "OTA starting");
            break;
        case RMAKER_OTA_EVENT_IN_PROGRESS:
            xEventGroupSetBits(g_sys_events, EVT_OTA_ACTIVE);
            app_state_set_ota_msg("OTA: downloading");
            insights_app_set_state("ota", "downloading");
            break;
        case RMAKER_OTA_EVENT_SUCCESSFUL:
            app_state_set_ota_msg("OTA: OK, rebooting");
            insights_app_set_state("ota", "success");
            buzzer_play(BEEP_OTA);
            ESP_LOGW(TAG, "OTA successful");
            break;
        case RMAKER_OTA_EVENT_FAILED:
        case RMAKER_OTA_EVENT_REJECTED:
            xEventGroupClearBits(g_sys_events, EVT_OTA_ACTIVE);
            app_state_set_ota_msg("");
            app_state_set_event(m.event_id == RMAKER_OTA_EVENT_FAILED ? "OTA FAILED" : "OTA rejected");
            insights_app_set_state("ota", "failed");
            buzzer_play(BEEP_ERROR);
            rmaker_push_alert("OTA update failed - device still running previous firmware");
            ESP_LOGE(TAG, "OTA failed/rejected");
            break;
        case RMAKER_OTA_EVENT_DELAYED:
            app_state_set_event("OTA delayed");
            break;
        case RMAKER_OTA_EVENT_REQ_FOR_REBOOT:
            app_state_set_ota_msg("OTA: reboot...");
            break;
        default:
            break;
        }
    }
}

void ota_task_start(void)
{
    xTaskCreate(ota_task, "ota", STACK_OTA, NULL, PRIO_OTA, NULL);
}
