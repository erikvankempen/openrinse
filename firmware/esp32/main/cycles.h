// Wash cycles offered on the device and the network APIs. Fixed cycles are built into the STM32; custom cycles are
// built here from the stock time and temperature presets and uploaded. No ESP-IDF dependencies (host tested).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "link_msg.h"

// Stored as bit positions (hidden_cycles, recent_cycle) and logged: append only.
enum cycle_id {
	CYC_DAILY,
	CYC_EXPRESS,
	CYC_GLASS,
	CYC_ECO,
	CYC_INTENSIVE,
	CYC_FRUIT,
	CYC_MAINTENANCE,
	CYC_FLUSH,
	CYC_CUSTOM,
	CYC_EFFICIENT,
	CYC_PRE_RINSE,
	CYC_DELICATE,
	CYC_SANITIZE,
	CYC_COUNT
};

struct cycle_def {
	const char *name;
	const char *key;	// API name
	uint8_t recipe;		// LINK_RCP_UPLOADED for custom
	uint16_t duration_s;	// fixed cycles: nominal, without prime or purge
	uint8_t max_temp_c;
	bool dosing;		// cassette or reservoir counted
	bool dose_scaled;	// dose settings apply: Classique cassette cycles, not Maintenance
	bool descaler;		// rinse-aid doses are descaler (Maintenance cassette)
	uint8_t doses;		// detergent taken from the reservoir, in doses of a normal cycle
	uint16_t water_ml;	// estimated fill water [mL], 0 unknown
	uint16_t energy_wh;	// estimated total energy [Wh], 0 unknown (from a measured run)
};

struct cycle_sel {
	uint8_t id;
	uint8_t minutes;	// custom only
	uint8_t temp_c;		// custom only
};

#define CUSTOM_PHASES_MAX	17
#define CUSTOM_DEFAULT_MIN	60
#define CUSTOM_DEFAULT_TEMP	50

const struct cycle_def *cycle_get(uint8_t id);
// Maintenance programs live in the Settings > Maintenance submenu, not in the normal cycle menus
bool cycle_is_maintenance(uint8_t id);
// Display order: cycle id at menu/API position 0..CYC_COUNT-1, or CYC_COUNT out of range
uint8_t cycle_at(uint8_t pos);
// Number of normal menu cycles (all ids except the Maintenance/Flush submenu programs)
uint8_t cycle_menu_count(void);
// Returns -1 for an unknown key
int cycle_find(const char *key);
// Fixed cycle name for a STATUS recipe id; "Custom" for uploaded recipes
const char *cycle_recipe_name(uint8_t recipe);
// Stable name for APIs
const char *cycle_recipe_key(uint8_t recipe);

bool custom_valid(uint8_t minutes, uint8_t temp_c);
// Next preset, wrapping; the first preset for an invalid value
uint8_t custom_next_minutes(uint8_t minutes);
uint8_t custom_next_temp(uint8_t temp_c);
// Returns the phase count, 0 for an invalid preset
uint8_t custom_build(uint8_t minutes, uint8_t temp_c, struct link_phase *ph);

uint16_t cycle_duration_s(const struct cycle_sel *s);
uint8_t cycle_max_temp(const struct cycle_sel *s);
// Estimated fill water [mL] and total energy [Wh] of a cycle: 0 unknown. Water is the fill pump time times
// FILL_ML_S, calibrated on Daan Tech's published litres per program; custom cycles sum their preset fills.
// Energy is the measured-run model below for both fixed cycles and custom preset phases (custom_energy_wh).
uint16_t cycle_water_ml(const struct cycle_sel *s);
uint16_t cycle_energy_wh(const struct cycle_sel *s);
// Estimated cost: e4 is 0.0001 euro (e.g. energy 0.3529 EUR/kWh = 3529)
uint32_t cycle_cost_e4(const struct cycle_sel *s, uint32_t energy_price_e4, uint32_t detergent_price_e4);
uint32_t cycle_cost_cents(const struct cycle_sel *s, uint32_t energy_price_e4, uint32_t detergent_price_e4);
