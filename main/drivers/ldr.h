/*
 * ldr.h - LDR light sensor on ADC1 (oneshot + curve-fitting calibration)
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"

esp_err_t ldr_init(void);

/* light_pct: 0..100 (% of supply), lux: estimated from LDR model */
esp_err_t ldr_read(float *light_pct, float *lux, uint32_t *millivolts);
