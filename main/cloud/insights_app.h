/*
 * insights_app.h - ESP Insights dashboard integration
 */
#pragma once

#include "app_types.h"

void insights_app_init(void);                        /* call after node init, before rmaker start */
void insights_app_record(const sensor_sample_t *s);  /* custom metrics per sample                */
void insights_app_set_state(const char *key, const char *val);  /* custom string variables       */
void insights_app_count_alert(void);
