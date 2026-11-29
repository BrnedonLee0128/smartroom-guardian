/*
 * Task 7 - Button Task (GPIO ISR -> queue -> press-duration state machine)
 *
 * NET button (GPIO6, active LOW):
 *   short  < 3 s   : re-handshake  - disconnect + reconnect Wi-Fi, MQTT/TLS renegotiated
 *   3 s .. 10 s    : Wi-Fi reset   - erase credentials, reboot into provisioning
 *   >= 10 s        : factory reset - erase Wi-Fi + RainMaker user mapping
 *   Buzzer beeps when each stage is reached; OLED says what release will do.
 *
 * LOCAL button (GPIO7, active LOW):
 *   short  < 1.5 s : toggle lamp (manual override)
 *   long  >= 1.5 s : mute active alarm (or toggle fan if no alert)
 *
 * ISR only time-stamps the edge; all logic runs in task context.
 */
#include "tasks.h"
#include "app_types.h"
#include "app_state.h"
#include "app_config.h"
#include "buzzer.h"
#include "esp_rmaker_utils.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "button";

typedef struct {
    gpio_num_t pin;
    bool       down;
    int64_t    t_down;
    int64_t    last_edge;
    int        stage;
} btn_t;

static btn_t s_btn[2] = {
    { .pin = PIN_BTN_NET },
    { .pin = PIN_BTN_LOCAL },
};

static void IRAM_ATTR btn_isr(void *arg)
{
    gpio_num_t pin = (gpio_num_t)(intptr_t)arg;
    btn_evt_t e = {
        .pin   = pin,
        .level = gpio_get_level(pin),
        .t_us  = esp_timer_get_time(),
    };
    BaseType_t hp = pdFALSE;
    xQueueSendFromISR(g_q_btn, &e, &hp);
    if (hp) {
        portYIELD_FROM_ISR();
    }
}

static btn_t *find(gpio_num_t pin)
{
    for (int i = 0; i < 2; i++) {
        if (s_btn[i].pin == pin) return &s_btn[i];
    }
    return NULL;
}

static void send_cmd(cmd_id_t id)
{
    cmd_msg_t m = { .id = id, .src = SRC_LOCAL };
    xQueueSend(g_q_cmd, &m, 0);
}

static void on_release(btn_t *b, int64_t dur_ms)
{
    if (dur_ms < 50) {
        return;                                   /* glitch */
    }
    if (b->pin == PIN_BTN_NET) {
        if (dur_ms < BTN_WIFI_RESET_MS) {
            ESP_LOGI(TAG, "NET short press -> re-handshake");
            net_msg_t m = { .id = NET_EVT_USER_REHANDSHAKE };
            xQueueSend(g_q_net, &m, 0);
        } else if (dur_ms < BTN_FACTORY_RESET_MS) {
            ESP_LOGW(TAG, "NET %lld ms -> Wi-Fi reset + reprovision", dur_ms);
            app_state_set_event("WiFi reset...");
            buzzer_play(BEEP_ERROR);
            esp_rmaker_wifi_reset(0, 2);
        } else {
            ESP_LOGW(TAG, "NET %lld ms -> FACTORY reset", dur_ms);
            app_state_set_event("FACTORY reset...");
            buzzer_play(BEEP_ERROR);
            esp_rmaker_factory_reset(0, 2);
        }
    } else {
        send_cmd(dur_ms < BTN_LOCAL_LONG_MS ? CMD_LOCAL_TOGGLE_LAMP : CMD_LOCAL_MUTE);
    }
}

/* long-press stage feedback while held */
static void hold_feedback(btn_t *b, int64_t now)
{
    int64_t held = (now - b->t_down) / 1000;
    if (b->pin == PIN_BTN_NET) {
        if (held >= BTN_FACTORY_RESET_MS && b->stage < 2) {
            b->stage = 2;
            buzzer_play(BEEP_STAGE);
            app_state_set_event("Release:FACTORY RST");
        } else if (held >= BTN_WIFI_RESET_MS && b->stage < 1) {
            b->stage = 1;
            buzzer_play(BEEP_STAGE);
            app_state_set_event("Release: WiFi reset");
        }
    } else if (held >= BTN_LOCAL_LONG_MS && b->stage < 1) {
        b->stage = 1;
        buzzer_play(BEEP_STAGE);
        app_state_set_event("Release: mute/fan");
    }
}

static void button_task(void *arg)
{
    btn_evt_t e;
    ESP_LOGI(TAG, "started");
    for (;;) {
        bool any_down = s_btn[0].down || s_btn[1].down;
        TickType_t to = any_down ? pdMS_TO_TICKS(200) : portMAX_DELAY;

        if (xQueueReceive(g_q_btn, &e, to) == pdTRUE) {
            btn_t *b = find(e.pin);
            if (!b) continue;
            if (e.t_us - b->last_edge < BTN_DEBOUNCE_US) {
                continue;                          /* contact bounce */
            }
            b->last_edge = e.t_us;
            if (e.level == 0 && !b->down) {
                b->down   = true;
                b->t_down = e.t_us;
                b->stage  = 0;
                if (b->pin == PIN_BTN_NET) {
                    app_state_set_event("NET btn held...");
                }
            } else if (e.level == 1 && b->down) {
                b->down = false;
                on_release(b, (e.t_us - b->t_down) / 1000);
            }
        }

        /* periodic check while a button is held */
        int64_t now = esp_timer_get_time();
        for (int i = 0; i < 2; i++) {
            btn_t *b = &s_btn[i];
            if (!b->down) continue;
            if (gpio_get_level(b->pin) == 1 && (now - b->last_edge) > BTN_DEBOUNCE_US) {
                b->down = false;                   /* missed release edge (bounce) */
                on_release(b, (now - b->t_down) / 1000);
                continue;
            }
            hold_feedback(b, now);
        }
    }
}

void button_task_start(void)
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << PIN_BTN_NET) | (1ULL << PIN_BTN_LOCAL),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_ANYEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_BTN_NET,   btn_isr, (void *)(intptr_t)PIN_BTN_NET));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_BTN_LOCAL, btn_isr, (void *)(intptr_t)PIN_BTN_LOCAL));

    xTaskCreate(button_task, "button", STACK_BUTTON, NULL, PRIO_BUTTON, NULL);
}
