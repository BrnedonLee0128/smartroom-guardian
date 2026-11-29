/*
 * ldr.c - LDR light sensor (GL5528 class) on ESP32-C3 ADC1
 *
 * Circuit: 3V3 -- LDR -- ADC pin -- 10k -- GND
 *   V = Vcc * Rf / (Rldr + Rf)  ->  Rldr = Rf * (Vcc - V) / V
 *   lux = 10 * (R10 / Rldr)^(1/gamma)
 */
#include <math.h>
#include "ldr.h"
#include "app_config.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"

static const char *TAG = "ldr";

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t         s_cali;
static bool                      s_cali_ok;

esp_err_t ldr_init(void)
{
    adc_oneshot_unit_init_cfg_t ucfg = {
        .unit_id  = LDR_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&ucfg, &s_adc));

    adc_oneshot_chan_cfg_t ccfg = {
        .atten    = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, LDR_ADC_CHANNEL, &ccfg));

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cal = {
        .unit_id  = LDR_ADC_UNIT,
        .chan     = LDR_ADC_CHANNEL,
        .atten    = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    s_cali_ok = (adc_cali_create_scheme_curve_fitting(&cal, &s_cali) == ESP_OK);
#endif
    ESP_LOGI(TAG, "LDR on GPIO%d, calibration %s", PIN_LDR, s_cali_ok ? "ON" : "OFF");
    return ESP_OK;
}

esp_err_t ldr_read(float *light_pct, float *lux, uint32_t *millivolts)
{
    int32_t acc = 0;
    for (int i = 0; i < LDR_OVERSAMPLE; i++) {
        int raw = 0;
        esp_err_t e = adc_oneshot_read(s_adc, LDR_ADC_CHANNEL, &raw);
        if (e != ESP_OK) {
            return e;
        }
        acc += raw;
    }
    int raw_avg = acc / LDR_OVERSAMPLE;

    int mv = 0;
    if (s_cali_ok) {
        adc_cali_raw_to_voltage(s_cali, raw_avg, &mv);
    } else {
        mv = (raw_avg * 3300) / 4095;
    }
    if (mv < 1) {
        mv = 1;
    }

    float v   = (float)mv;
    float pct = v * 100.0f / LDR_VCC_MV;
    if (pct > 100.0f) pct = 100.0f;

    float r_ldr = LDR_R_FIXED_OHM * (LDR_VCC_MV - v) / v;
    if (r_ldr < 1.0f) r_ldr = 1.0f;
    float lx = 10.0f * powf(LDR_R10_OHM / r_ldr, 1.0f / LDR_GAMMA);
    if (lx > 100000.0f) lx = 100000.0f;

    *light_pct  = pct;
    *lux        = lx;
    *millivolts = (uint32_t)mv;
    return ESP_OK;
}
