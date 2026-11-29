/*
 * buzzer.h - non-blocking buzzer patterns (esp_timer state machine)
 */
#pragma once

#include "esp_err.h"

typedef enum {
    BEEP_CLICK = 0,   /* 1 x 40 ms         - button feedback        */
    BEEP_ACK,         /* 2 x 60 ms         - command accepted       */
    BEEP_ALERT,       /* 3 x 250 ms        - threshold alert        */
    BEEP_ERROR,       /* 1 x 700 ms        - failure                */
    BEEP_STAGE,       /* 1 x 150 ms        - long-press stage reach */
    BEEP_OTA,         /* rising 3 beeps    - OTA start / done       */
} beep_t;

esp_err_t buzzer_init(void);
void      buzzer_play(beep_t pattern);  /* returns immediately */
void      buzzer_stop(void);
