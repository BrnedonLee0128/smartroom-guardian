/*
 * actuators.h - lamp LED and fan (LED / relay driver) via LEDC PWM
 * Only Task 4 (command task) calls the setters -> single owner, no mutex.
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

esp_err_t actuators_init(void);
void      actuator_lamp_set(bool on, int brightness_pct);  /* 0..100 */
void      actuator_fan_set(bool on, int speed);             /* 0..5   */
