// Shared day-ahead forecast (RAM) and current tariff plan built from settings.
#pragma once

#include <stdint.h>
#include <time.h>

#include "tariff.h"

void tariff_state_init(void);
void tariff_state_set(const struct tariff_forecast *f);
bool tariff_state_get(struct tariff_forecast *out);
// Current source/mask/forecast from settings (source 0 when unconfigured)
void tariff_state_plan(struct tariff_plan *out);
uint32_t tariff_state_forecast_seq(void);
// Energy price at a start time for the configured tariff source (off-peak in cheap hours for Two-tariff)
uint32_t tariff_state_energy_price_e4(time_t when);
