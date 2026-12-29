#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "settings.h"
#include "tariff_state.h"

static SemaphoreHandle_t lock;
static struct tariff_forecast forecast;
static uint32_t seq;

void tariff_state_init(void)
{
	lock = xSemaphoreCreateMutex();
	memset(&forecast, 0, sizeof(forecast));
}

void tariff_state_set(const struct tariff_forecast *f)
{
	if (!lock)
		return;
	xSemaphoreTake(lock, portMAX_DELAY);
	forecast = *f;
	seq++;
	xSemaphoreGive(lock);
}

bool tariff_state_get(struct tariff_forecast *out)
{
	if (!lock)
		return false;
	xSemaphoreTake(lock, portMAX_DELAY);
	*out = forecast;
	xSemaphoreGive(lock);
	return out->count > 0;
}

uint32_t tariff_state_forecast_seq(void)
{
	uint32_t v = 0;

	if (lock) {
		xSemaphoreTake(lock, portMAX_DELAY);
		v = seq;
		xSemaphoreGive(lock);
	}
	return v;
}

void tariff_state_plan(struct tariff_plan *out)
{
	char hex[TARIFF_MASK_HEX + 1];

	memset(out, 0, sizeof(*out));
	out->source = (uint8_t)settings_get(SET_TARIFF_SOURCE);
	settings_get_str(SET_TARIFF_CHEAP_HOURS, hex, sizeof(hex));
	if (!tariff_mask_parse(hex, out->mask))
		memset(out->mask, 0, sizeof(out->mask));
	tariff_state_get(&out->fc);
}

uint32_t tariff_state_energy_price_e4(time_t when)
{
	uint32_t peak = settings_get(SET_ENERGY_PRICE), offpeak = settings_get(SET_ENERGY_OFFPEAK_PRICE);
	char hex[TARIFF_MASK_HEX + 1];
	uint8_t mask[TARIFF_MASK_BYTES];

	if (settings_get(SET_TARIFF_SOURCE) != TARIFF_SOURCE_TWO || !offpeak)
		return peak;
	settings_get_str(SET_TARIFF_CHEAP_HOURS, hex, sizeof(hex));
	if (!tariff_mask_parse(hex, mask))
		return peak;
	return tariff_price_e4(peak, offpeak, mask, when);
}
