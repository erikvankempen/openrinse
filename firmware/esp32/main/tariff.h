// Tariff scheduling: two-tariff weekly hour mask and day-ahead forecast, plus cheapest-start search.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#define TARIFF_MASK_BYTES	21
#define TARIFF_MASK_HEX		42
#define TARIFF_SLOTS_MAX	96

enum tariff_source {
	TARIFF_SOURCE_OFF = 0,
	TARIFF_SOURCE_TWO = 1,

	TARIFF_SOURCE_MQTT = 2,
};

// 168 bits: Monday 00:00 first bit, hour index day*24+hour, MSB-first hex.
bool tariff_mask_valid(const char *hex);
bool tariff_mask_parse(const char *hex, uint8_t mask[TARIFF_MASK_BYTES]);
void tariff_mask_format(const uint8_t mask[TARIFF_MASK_BYTES], char hex[TARIFF_MASK_HEX + 1]);
// true when the local hour of t is marked cheap
bool tariff_mask_cheap(const uint8_t mask[TARIFF_MASK_BYTES], time_t t);
// Energy price for a start time: off-peak price during cheap hours when set, else peak
uint32_t tariff_price_e4(uint32_t peak_e4, uint32_t offpeak_e4, const uint8_t mask[TARIFF_MASK_BYTES],
			 time_t when);

struct tariff_slot {
	uint32_t start;
	uint32_t end;		// exclusive
	int32_t price_e4;	// EUR/kWh * 10000
};

struct tariff_forecast {
	uint8_t count;
	uint32_t updated_unix;
	struct tariff_slot slots[TARIFF_SLOTS_MAX];
};

struct tariff_plan {
	uint8_t source;		// enum tariff_source
	uint8_t mask[TARIFF_MASK_BYTES];
	struct tariff_forecast fc;
};

// Parses {"start":..., "step":..., "prices":[0.3529,...]} or {"prices":[{"start":...,"price":...},...]}.
// Valid input replaces the whole forecast. Returns true and fills out on success.
bool tariff_forecast_parse(const char *json, uint32_t now, struct tariff_forecast *out);

// Chooses a minute-aligned start whose displayed finish (sched_planned_finish) is <= deadline, minimising
// cost over [start, start+duration]; ties choose the latest start. False if no feasible start.
bool tariff_cheapest_start(const struct tariff_plan *plan, time_t now, time_t deadline, uint32_t duration_s,
			   time_t *start);
