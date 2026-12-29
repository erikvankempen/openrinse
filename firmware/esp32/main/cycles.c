#include "cycles.h"

#include <string.h>

#define FILL_DELAY_S		5
#define PRIME_DOSE		10
#define PURGE_DOSE		200
#define CUSTOM_DRY_C		65
#define CUSTOM_EMPTY_0_S	20
#define CUSTOM_EMPTY_4_S	15
#define CUSTOM_EMPTY_5_S	8
// Fill pump flow, calibrated on the Daan Tech manual (2.9 L over the 79 s fill of Express, 3.8 L over 99 s)
#define FILL_ML_PER_S_X10	384u	// 38.4 mL/s

#define N(a)			(sizeof(a) / sizeof((a)[0]))

// Durations: STM32 built-in recipes, T + 1 s per phase, FILL T + 5 s. Water: fill pump time at 38.4 mL/s.
// Energy [Wh]: estimated from the model below, refitted on the measured Efficient run of 29 Dec 2026
// (356 Wh) and the measured Custom run of 27 Dec 2026 (318 Wh). Heated phases rounded to 10 Wh; Fruit/Flush
// run pumps only.
static const struct cycle_def cycles[CYC_COUNT] = {
	[CYC_DAILY]	  = { "Daily",		"daily",	LINK_RCP_DAILY,	3704, 70, true, true, false, 1, 3800, 450 },
	[CYC_EXPRESS]	  = { "Express",		"express",	LINK_RCP_EXPRESS,	1320, 70, true, true, false, 1, 3000, 280 },
	[CYC_GLASS]	  = { "Glass",		"glass",	LINK_RCP_GLASS,		 993, 70, true, true, false, 1, 1900, 220 },
	[CYC_ECO]	  = { "Eco",		"eco",		LINK_RCP_ECO,		11374, 70, true, true, false, 1, 3800, 450 },
	[CYC_INTENSIVE]	  = { "Intensive",	"intensive",	LINK_RCP_INTENSIVE,	6044, 70, true, true, false, 1, 3800, 720 },
	[CYC_FRUIT]	  = { "Fruit",		"fruit",	LINK_RCP_FRUIT,		 891, 0, false, false, false, 0, 3500, 6 },
	[CYC_MAINTENANCE] = { "Maintenance",	"maintenance",	LINK_RCP_MAINTENANCE,	3674, 72, true, false, true, 30, 4100, 690 },
	[CYC_FLUSH]	  = { "Flush",		"flush",	LINK_RCP_FLUSH,		 212, 0, false, false, false, 0, 4100, 1 },
	[CYC_CUSTOM]	  = { "Custom",		"custom",	LINK_RCP_UPLOADED,	   0, 0, true, true, false, 1, 0, 0 },
	[CYC_EFFICIENT]	  = { "Efficient",	"efficient",	LINK_RCP_EFFICIENT,	2400, 65, true, true, false, 1, 3000, 350 },
	[CYC_PRE_RINSE]	  = { "Pre-Rinse",	"prerinse",	LINK_RCP_PRE_RINSE,	 248, 0, false, false, false, 0, 800, 1 },
	[CYC_DELICATE]	  = { "Delicate",	"delicate",	LINK_RCP_DELICATE,	1529, 45, true, true, false, 1, 2800, 220 },
	[CYC_SANITIZE]	  = { "Sanitize",	"sanitize",	LINK_RCP_SANITIZE,	2700, 72, true, true, false, 1, 3000, 440 },
};

// Stock 4.0.6 custom time presets with the drain times of stock 10.2.2, rinse aid consistently moved to last bath; baths with fill
// and time 0 are not run
static const struct custom_time {
	uint8_t minutes;
	uint8_t fill[4];
	uint16_t bath[4];
	uint16_t detergent[4];
	uint16_t rinse[4];
	uint8_t empty[3];	// after baths 1..3
	uint16_t dry;
	uint8_t wait;
	uint16_t door;
} times[] = {
	{  15, { 0, 0, 20, 29 }, { 0, 0, 450, 286 }, { 0, 0, 34, 0 }, { 0, 0, 0, 8 }, { 0, 0, 15 }, 100, 15, 60 },
	{  20, { 0, 30, 20, 29 }, { 0, 607, 100, 250 }, { 0, 34, 0, 0 }, { 0, 0, 0, 8 }, { 0, 20, 15 }, 60, 15, 60 },
	{  25, { 0, 30, 20, 29 }, { 0, 857, 100, 300 }, { 0, 34, 0, 0 }, { 0, 0, 0, 8 }, { 0, 20, 15 }, 60, 15, 60 },
	{  30, { 0, 30, 20, 29 }, { 0, 1157, 100, 300 }, { 0, 34, 0, 0 }, { 0, 0, 0, 8 }, { 0, 20, 15 }, 60, 15, 60 },
	{  40, { 0, 30, 13, 29 }, { 0, 1600, 100, 408 }, { 0, 34, 0, 0 }, { 0, 0, 0, 8 }, { 0, 20, 15 }, 60, 15, 60 },
	{  50, { 29, 25, 13, 32 }, { 1169, 953, 100, 487 }, { 34, 0, 0, 0 }, { 0, 0, 0, 8 }, { 17, 17, 15 }, 100, 120, 0 },
	{  60, { 29, 25, 13, 32 }, { 1500, 1100, 100, 610 }, { 34, 0, 0, 0 }, { 0, 0, 0, 8 }, { 17, 17, 15 }, 100, 120, 0 },
	{  70, { 29, 25, 13, 32 }, { 1800, 1300, 100, 710 }, { 34, 0, 0, 0 }, { 0, 0, 0, 8 }, { 17, 17, 15 }, 100, 120, 0 },
	{  80, { 29, 25, 13, 32 }, { 2000, 1600, 100, 810 }, { 34, 0, 0, 0 }, { 0, 0, 0, 8 }, { 17, 17, 15 }, 100, 120, 0 },
	{ 100, { 29, 25, 13, 32 }, { 2600, 2100, 100, 910 }, { 34, 0, 0, 0 }, { 0, 0, 0, 8 }, { 17, 17, 15 }, 100, 120, 0 },
	{ 120, { 29, 25, 13, 32 }, { 3600, 2210, 100, 1000 }, { 34, 0, 0, 0 }, { 0, 0, 0, 8 }, { 17, 17, 15 }, 100, 120, 0 },
};

// Stock 4.0.6 custom temperature presets: setpoints of baths 1..4 [°C]
static const struct custom_temp {
	uint8_t temp_c;
	uint8_t bath[4];
} temps[] = {
	{ 30, { 30, 30, 30, 30 } },
	{ 40, { 40, 40, 40, 40 } },
	{ 50, { 50, 50, 50, 50 } },
	{ 60, { 60, 50, 60, 60 } },
	{ 70, { 68, 50, 70, 65 } },
};

// Menu and API order; stored ids stay append-only
static const uint8_t order[CYC_COUNT] = {
	CYC_PRE_RINSE, CYC_DAILY, CYC_EXPRESS, CYC_GLASS, CYC_DELICATE, CYC_ECO, CYC_INTENSIVE, CYC_SANITIZE,
	CYC_FRUIT, CYC_MAINTENANCE, CYC_FLUSH, CYC_EFFICIENT, CYC_CUSTOM,
};

const struct cycle_def *cycle_get(uint8_t id)
{
	return id < CYC_COUNT ? &cycles[id] : NULL;
}

bool cycle_is_maintenance(uint8_t id)
{
	return id == CYC_MAINTENANCE || id == CYC_FLUSH;
}

uint8_t cycle_at(uint8_t pos)
{
	return pos < CYC_COUNT ? order[pos] : CYC_COUNT;
}

uint8_t cycle_menu_count(void)
{
	uint8_t n = 0;

	for (uint8_t p = 0; p < CYC_COUNT; p++)
		if (!cycle_is_maintenance(cycle_at(p)))
			n++;
	return n;
}

int cycle_find(const char *key)
{
	for (int i = 0; i < CYC_COUNT; i++)
		if (!strcmp(cycles[i].key, key))
			return i;
	return -1;
}

const char *cycle_recipe_key(uint8_t recipe)
{
	if (recipe == LINK_RCP_DRAIN)
		return "drain";
	if (recipe == LINK_RCP_TANK)
		return "tank";
	for (int i = 0; i < CYC_COUNT; i++)
		if (cycles[i].recipe == recipe)
			return cycles[i].key;
	return "?";
}

const char *cycle_recipe_name(uint8_t recipe)
{
	if (recipe == LINK_RCP_DRAIN)
		return "Drain";
	if (recipe == LINK_RCP_TANK)
		return "Tank fill";
	for (int i = 0; i < CYC_COUNT; i++)
		if (cycles[i].recipe == recipe)
			return cycles[i].name;
	return "?";
}

static const struct custom_time *find_time(uint8_t minutes)
{
	for (size_t i = 0; i < N(times); i++)
		if (times[i].minutes == minutes)
			return &times[i];
	return NULL;
}

static const struct custom_temp *find_temp(uint8_t temp_c)
{
	for (size_t i = 0; i < N(temps); i++)
		if (temps[i].temp_c == temp_c)
			return &temps[i];
	return NULL;
}

bool custom_valid(uint8_t minutes, uint8_t temp_c)
{
	return find_time(minutes) && find_temp(temp_c);
}

uint8_t custom_next_minutes(uint8_t minutes)
{
	const struct custom_time *t = find_time(minutes);

	return t && t + 1 < times + N(times) ? t[1].minutes : times[0].minutes;
}

uint8_t custom_next_temp(uint8_t temp_c)
{
	const struct custom_temp *t = find_temp(temp_c);

	return t && t + 1 < temps + N(temps) ? t[1].temp_c : temps[0].temp_c;
}

static struct link_phase phase(uint8_t type, uint16_t time_s, uint8_t sp, uint16_t det, uint16_t rinse)
{
	return (struct link_phase){ .type = type, .setpoint_c = sp, .time_s = time_s, .detergent = det,
				    .rinse = rinse };
}

// Same structure as the STM32 built-in recipes: prime at EMPTY_0, purge at EMPTY_4 and EMPTY_5
uint8_t custom_build(uint8_t minutes, uint8_t temp_c, struct link_phase *ph)
{
	const struct custom_time *t = find_time(minutes);
	const struct custom_temp *k = find_temp(temp_c);
	uint8_t n = 0;

	if (!t || !k)
		return 0;
	ph[n++] = phase(LINK_PH_DRAIN | LINK_PHF_PRIME, CUSTOM_EMPTY_0_S, 0, PRIME_DOSE, PRIME_DOSE);
	for (int b = 0; b < 4; b++) {
		if (!t->fill[b] && !t->bath[b])
			continue;
		ph[n++] = phase(LINK_PH_FILL, t->fill[b], 0, 0, 0);
		// stock BATH_3 always pulses the wash pump
		ph[n++] = phase(b == 2 ? LINK_PH_BATH_PULSED : LINK_PH_BATH, t->bath[b], k->bath[b], t->detergent[b],
				t->rinse[b]);
		if (b < 3)
			ph[n++] = phase(LINK_PH_EMPTY, t->empty[b], 0, 0, 0);
	}
	ph[n++] = phase(LINK_PH_DRY, t->dry, CUSTOM_DRY_C, 0, 0);
	ph[n++] = phase(LINK_PH_EMPTY | LINK_PHF_PURGE, CUSTOM_EMPTY_4_S, 0, PURGE_DOSE, 0);
	ph[n++] = phase(LINK_PH_WAIT, t->wait, 0, 0, 0);
	ph[n++] = phase(LINK_PH_DRAIN | LINK_PHF_PURGE, CUSTOM_EMPTY_5_S, 0, 0, PURGE_DOSE);
	ph[n++] = phase(LINK_PH_DOOR_DRY, t->door, 0, 0, 0);
	return n;
}

uint16_t cycle_duration_s(const struct cycle_sel *s)
{
	struct link_phase ph[CUSTOM_PHASES_MAX];
	uint8_t n;
	uint32_t total = 0;

	if (s->id != CYC_CUSTOM)
		return s->id < CYC_COUNT ? cycles[s->id].duration_s : 0;
	n = custom_build(s->minutes, s->temp_c, ph);
	for (uint8_t i = 0; i < n; i++)
		total += ph[i].time_s + ((ph[i].type & LINK_PH_TYPE_MASK) == LINK_PH_FILL ? FILL_DELAY_S : 1);
	return (uint16_t)total;
}

uint8_t cycle_max_temp(const struct cycle_sel *s)
{
	struct link_phase ph[CUSTOM_PHASES_MAX];
	uint8_t n, max = 0;

	if (s->id != CYC_CUSTOM)
		return s->id < CYC_COUNT ? cycles[s->id].max_temp_c : 0;
	n = custom_build(s->minutes, s->temp_c, ph);
	for (uint8_t i = 0; i < n; i++)
		if (ph[i].setpoint_c > max)
			max = ph[i].setpoint_c;
	return max;
}

uint16_t cycle_water_ml(const struct cycle_sel *s)
{
	struct link_phase ph[CUSTOM_PHASES_MAX];
	uint8_t n;
	uint32_t fill_s = 0;

	if (s->id != CYC_CUSTOM)
		return s->id < CYC_COUNT ? cycles[s->id].water_ml : 0;
	n = custom_build(s->minutes, s->temp_c, ph);
	for (uint8_t i = 0; i < n; i++)
		if ((ph[i].type & LINK_PH_TYPE_MASK) == LINK_PH_FILL)
			fill_s += ph[i].time_s;
	// rounded to 100 mL, like the table values
	return (uint16_t)(((fill_s * FILL_ML_PER_S_X10 + 500u) / 1000u) * 100u);
}

// Energy model, refitted on the measured Efficient run of 29 Dec 2026 (356 Wh): heater 1.0 kW at the
// socket, effective bath heat capacity 5.4 Wh/K, standing loss 6.0 W/K above 25 °C, dry 3.8 Wh/K + 7.0 W/K,
// 20 °C fill water, 1.2 L residual water mixes into the next fill, 10 W non-heating electronics, 35 W
// circulation pump during BATH and 20 W average while BATH_PULSED.
#define EST_HEATER_W		1000.0
#define EST_BATH_WH_PER_K	5.4
#define EST_BATH_LOSS_W_K	6.0
#define EST_DRY_WH_PER_K	3.8
#define EST_DRY_LOSS_W_K	7.0
#define EST_INLET_C		20.0
#define EST_FIRST_C		20.0
#define EST_RESIDUAL_L		1.2
#define EST_IDLE_W		10.0
#define EST_PUMP_W		35.0
#define EST_PULSE_W		20.0

static uint16_t estimate_energy_wh(const struct link_phase *ph, uint8_t n)
{
	double wh = 0.0, prev_c = EST_FIRST_C, fill_s = 0.0;
	bool first = true;

	for (uint8_t i = 0; i < n; i++) {
		uint8_t type = ph[i].type & LINK_PH_TYPE_MASK;
		double t = ph[i].time_s, sp = ph[i].setpoint_c;

		if (type == LINK_PH_FILL) {
			fill_s = t;
			wh += EST_IDLE_W * t / 3600.0;
			continue;
		}
		if (type != LINK_PH_BATH && type != LINK_PH_BATH_PULSED) {
			if (type == LINK_PH_DRY) {
				double dt = sp > 22.0 ? sp - 22.0 : 0.0;
				double th = EST_DRY_WH_PER_K * dt / EST_HEATER_W * 3600.0;
				if (t <= th)
					wh += EST_HEATER_W * t / 3600.0;
				else
					wh += EST_DRY_WH_PER_K * dt + EST_DRY_LOSS_W_K * (sp > 25.0 ? sp - 25.0 : 0.0)
										* (t - th) / 3600.0;
			} else {
				wh += EST_IDLE_W * t / 3600.0;
			}
			continue;
		}
		double v = fill_s * FILL_ML_PER_S_X10 / 10000.0, t0;
		if (first) {
			t0 = EST_FIRST_C;
			first = false;
		} else {
			t0 = (EST_RESIDUAL_L * prev_c + v * EST_INLET_C) / (EST_RESIDUAL_L + v);
		}
		double dt = sp > t0 ? sp - t0 : 0.0, th = EST_BATH_WH_PER_K * dt / EST_HEATER_W * 3600.0;
		if (ph[i].type & LINK_PHF_HEAT_ONCE) {
			double e = EST_BATH_WH_PER_K * dt, cap = EST_HEATER_W * t / 3600.0;
			wh += e < cap ? e : cap;
			double reached = t0 + cap / EST_BATH_WH_PER_K;
			prev_c = reached < sp ? reached : sp;
		} else if (t <= th) {
			wh += EST_HEATER_W * t / 3600.0;
			prev_c = t0 + (EST_HEATER_W * t / 3600.0) / EST_BATH_WH_PER_K;
		} else {
			wh += EST_BATH_WH_PER_K * dt + EST_BATH_LOSS_W_K * (sp > 25.0 ? sp - 25.0 : 0.0)
									* (t - th) / 3600.0;
			prev_c = sp;
		}
		wh += ((ph[i].type & LINK_PH_TYPE_MASK) == LINK_PH_BATH ? EST_PUMP_W : EST_PULSE_W) * t / 3600.0;
		fill_s = 0.0;
	}
	return (uint16_t)(wh + 0.5);
}

uint16_t cycle_energy_wh(const struct cycle_sel *s)
{
	if (s->id == CYC_CUSTOM) {
		struct link_phase ph[CUSTOM_PHASES_MAX];
		uint8_t n = custom_build(s->minutes, s->temp_c, ph);
		return n ? estimate_energy_wh(ph, n) : 0;
	}
	if (s->id >= CYC_COUNT)
		return 0;
	return cycles[s->id].energy_wh;
}

// Cost in units of 0.0001 euro: energy [Wh] * price [e4/kWh] / 1000 + detergent doses * price [e4]
uint32_t cycle_cost_e4(const struct cycle_sel *s, uint32_t energy_price_e4, uint32_t detergent_price_e4)
{
	uint64_t e = (uint64_t)cycle_energy_wh(s) * energy_price_e4 / 1000u;
	const struct cycle_def *d = cycle_get(s->id);

	e += (uint64_t)detergent_price_e4 * (d ? d->doses : 0);
	return (uint32_t)e;
}

uint32_t cycle_cost_cents(const struct cycle_sel *s, uint32_t energy_price_e4, uint32_t detergent_price_e4)
{
	return (cycle_cost_e4(s, energy_price_e4, detergent_price_e4) + 50u) / 100u;
}
