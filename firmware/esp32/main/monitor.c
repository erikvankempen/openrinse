#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "board.h"
#include "commands.h"
#include "evlog.h"
#include "health.h"
#include "hist_store.h"
#include "link_master.h"
#include "monitor.h"
#include "settings.h"
#include "tariff_state.h"
#include "wallclock.h"

static const char *TAG = "mon";

static SemaphoreHandle_t lock;
static struct hist_ring ring;
static struct hist_stats stats;
static uint16_t maint_interval;
static bool maint_due;
static struct health_sample hsamp[16];
static unsigned hsamp_n;
static struct health_result hres;
static uint32_t seq;

static struct {
	bool active;
	bool from_cmd;
	bool fixed_supply;
	bool seen;
	struct cycle_sel sel;
	uint8_t src;
	uint32_t start_unix;
	uint8_t flags;
	uint32_t heat_ms;
	int32_t heat_delta;
	bool heater_on;
	int16_t seg_temp;
	uint32_t seg_ms;
	uint8_t seg_phase;
	bool prefill_active;
	bool prefill_done;
	uint32_t prefill_ms;
	uint16_t prefill_s;
} cyc;
static uint32_t seen_ends;

static void lock_take(void) { xSemaphoreTake(lock, portMAX_DELAY); }
static void lock_give(void) { xSemaphoreGive(lock); }

static uint16_t cycle_fixed_for_recipe(uint8_t recipe)
{
	for (uint8_t i = 0; i < CYC_COUNT; i++) {
		const struct cycle_def *d = cycle_get(i);

		if (d && d->recipe == recipe && recipe != LINK_RCP_UPLOADED)
			return i;
	}
	return 0xffff;
}

static uint32_t now_ms(void)
{
	return (uint32_t)(esp_timer_get_time() / 1000);
}

static void close_heat_segment(int16_t temp)
{
	uint32_t dur_ms = now_ms() - cyc.seg_ms;

	if (cyc.heater_on && cyc.seg_temp != LINK_TEMP_INVALID && temp != LINK_TEMP_INVALID && temp > cyc.seg_temp) {
		cyc.heat_delta += temp - cyc.seg_temp;
		cyc.heat_ms += dur_ms;
	}
	cyc.heater_on = false;
}

static void persist_stats(void)
{
	hist_stats_seal(&stats);
	if (!hist_store_stats_save(&stats))
		ESP_LOGW(TAG, "stats save failed");
}

static void clear_cycle(void)
{
	memset(&cyc, 0, sizeof(cyc));
	cyc.prefill_s = HIST_UNKNOWN_U16;
}

static void finish_cycle(const struct linkm_snapshot *s)
{
	struct hist_rec rec;
	struct cycle_sel sel;
	bool abort = s->end_reason == LINK_END_ABORTED;

	lock_take();
	if (!cyc.active) {
		lock_give();
		return;
	}
	sel = cyc.sel;
	if (cyc.heater_on)
		close_heat_segment(s->st.temp_dc);
	if (s->end_reason == LINK_END_START_FAILED || sel.id >= CYC_COUNT) {
		clear_cycle();
		lock_give();
		return;
	}
	{
		const struct cycle_def *d = cycle_get(sel.id);

		if (d && (d->recipe == LINK_RCP_TANK || d->recipe == LINK_RCP_DRAIN)) {
			clear_cycle();
			lock_give();
			return;
		}
	}
	hist_rec_init(&rec);
	rec.flags = cyc.flags;
	rec.start_unix = cyc.start_unix;
	rec.duration_s = s->end_active_s;
	rec.cycle_id = sel.id;
	rec.minutes = sel.id == CYC_CUSTOM ? sel.minutes : 0;
	rec.temp_c = sel.id == CYC_CUSTOM ? sel.temp_c : 0;
	rec.source = cyc.src;
	rec.end_reason = (uint8_t)s->end_reason;
	rec.fault = abort ? s->st.fault : 0;
	if (s->end_reason == LINK_END_DONE) {
		time_t when = rec.start_unix ? (time_t)rec.start_unix : time(NULL);

		rec.energy_wh = cycle_energy_wh(&sel);
		rec.water_ml = cycle_water_ml(&sel);
		rec.cost_e4 = cycle_cost_e4(&sel, tariff_state_energy_price_e4(when),
					    settings_get(SET_DETERGENT_PRICE));
	}
	if (cyc.flags & 2 && cyc.prefill_s != HIST_UNKNOWN_U16)
		rec.prefill_s = cyc.prefill_s;
	if (cyc.heat_ms >= 60000 && cyc.heat_delta > 0) {
		uint16_t rate = health_heat_rate_c(cyc.heat_delta, cyc.heat_ms);

		if (rate != HIST_UNKNOWN_U16)
			rec.heat_rate_c = rate;
	}
	if (hist_ring_append(&ring, &rec)) {
		uint8_t before = stats.health_warn;
		uint16_t interval = settings_get(SET_MAINT_INTERVAL);

		hist_stats_add_cycle(&stats, &rec);
		maint_interval = interval;
		maint_due = interval > 0 && stats.maint_count >= interval;
		if (maint_due && !stats.maint_due_logged) {
			stats.maint_due_logged = 1;
			evlog_esp(EV_MAINT_DUE, stats.maint_count, interval);
		} else if (!maint_due) {
			stats.maint_due_logged = 0;
		}
		if (hsamp_n == 16) {
			memmove(hsamp, hsamp + 1, 15 * sizeof(hsamp[0]));
			hsamp_n = 15;
		}
		hsamp[hsamp_n++] = (struct health_sample){
			.heat_rate_c = rec.heat_rate_c, .prefill_s = rec.prefill_s,
			.end_reason = rec.end_reason, .fault = rec.fault,
		};
		health_eval(hsamp, hsamp_n, &hres);
		if (hres.warn != before)
			evlog_esp(EV_HEALTH_WARN, before, hres.warn);
		stats.health_warn = hres.warn;
		persist_stats();
		seq++;
		evlog_esp(EV_CYCLE_END, (uint32_t)rec.cycle_id << 8 | rec.end_reason,
			  (uint32_t)rec.energy_wh << 16 | rec.duration_s);
	} else {
		ESP_LOGW(TAG, "history append failed");
	}
	clear_cycle();
	lock_give();
}

static void sample_health(const struct linkm_snapshot *s)
{
	bool running = s->status_valid && s->st.state == LINK_ST_RUNNING;
	uint8_t type = s->st.phase_type & LINK_PH_TYPE_MASK;
	bool phase_bath = type == LINK_PH_BATH || type == LINK_PH_BATH_PULSED;
	bool heat = running && phase_bath && s->st.setpoint_c > 0 &&
		    (s->st.outputs & (1u << LINK_OUT_HEATER));

	if (cyc.heater_on && (!heat || cyc.seg_phase != type))
		close_heat_segment(s->st.temp_dc);
	if (heat && !cyc.heater_on) {
		cyc.heater_on = true;
		cyc.seg_temp = s->st.temp_dc;
		cyc.seg_ms = now_ms();
		cyc.seg_phase = type;
	}
	if (cyc.fixed_supply) {
		bool in_prefill = s->status_valid && s->st.state == LINK_ST_PREFILL;
		bool full = s->status_valid && (s->st.inputs & LINK_IN_TANK_FULL);

		if (in_prefill && !cyc.prefill_done) {
			if (cyc.prefill_active) {
				if (full) {
					uint32_t d = (now_ms() - cyc.prefill_ms) / 1000;

					if (d > 0 && d <= 0xfffd)
						cyc.prefill_s = (uint16_t)d;
					cyc.prefill_active = false;
					cyc.prefill_done = true;
				}
			} else if (full) {
				cyc.prefill_done = true;	// tank was already full: no fill time to measure
			} else {
				cyc.prefill_active = true;
				cyc.prefill_ms = now_ms();
			}
		} else if (cyc.prefill_active) {
			uint32_t d = (now_ms() - cyc.prefill_ms) / 1000;

			if (s->status_valid && s->st.state == LINK_ST_RUNNING && full &&
			    d > 0 && d <= 0xfffd)
				cyc.prefill_s = (uint16_t)d;
			cyc.prefill_active = false;
			cyc.prefill_done = true;
		}
	}
}

static void monitor_task(void *arg)
{
	struct linkm_snapshot s;

	(void)arg;
	for (;;) {
		linkm_get(&s);
		if (s.cycle_ends != seen_ends) {
			seen_ends = s.cycle_ends;
			finish_cycle(&s);
		}
		if (s.status_valid && s.st.state != LINK_ST_IDLE) {
			lock_take();
			if (!cyc.active) {
				uint16_t id = cycle_fixed_for_recipe(s.st.recipe);

				clear_cycle();
				cyc.active = true;
				cyc.from_cmd = false;
				cyc.src = 0xff;
				cyc.fixed_supply = settings_get(SET_FILL) == LINK_FILL_YV;
				cyc.start_unix = wallclock_valid() ? (uint32_t)time(NULL) : 0;
				cyc.flags = (cyc.start_unix ? 1 : 0) | (cyc.fixed_supply ? 2 : 0);
				if (id != 0xffff) {
					cyc.sel.id = (uint8_t)id;
					cyc.sel.minutes = 0;
					cyc.sel.temp_c = 0;
				} else {
					cyc.sel.id = 0xff;
				}
			}
			cyc.seen = true;
			sample_health(&s);
			lock_give();
		} else {
			lock_take();
			if (cyc.active && cyc.heater_on)
				close_heat_segment(s.status_valid ? s.st.temp_dc : LINK_TEMP_INVALID);
			lock_give();
		}
		// due flag follows interval changes between cycles
		lock_take();
		{
			uint16_t interval = settings_get(SET_MAINT_INTERVAL);
			bool due = interval > 0 && stats.maint_count >= interval;

			maint_interval = interval;
			if (due && !stats.maint_due_logged) {
				stats.maint_due_logged = 1;
				evlog_esp(EV_MAINT_DUE, stats.maint_count, interval);
				persist_stats();
			} else if (!due && stats.maint_due_logged) {
				stats.maint_due_logged = 0;
				persist_stats();
			}
			maint_due = due;
		}
		lock_give();
		vTaskDelay(pdMS_TO_TICKS(1000));
	}
}

void monitor_init(void)
{
	struct hist_stats load;
	unsigned n;

	lock = xSemaphoreCreateMutex();
	clear_cycle();
	hist_store_init();
	if (hist_store_io())
		hist_ring_init(&ring, hist_store_io());
	hist_store_stats_load(&load);
	stats = load;
	maint_interval = settings_get(SET_MAINT_INTERVAL);
	maint_due = maint_interval > 0 && stats.maint_count >= maint_interval;
	hsamp_n = 0;
	{
		struct hist_rec recs[16];

		n = hist_ring_latest(&ring, recs, 16);
		for (unsigned i = n; i > 0; i--) {
			const struct hist_rec *r = &recs[i - 1];

			hsamp[hsamp_n++] = (struct health_sample){
				.heat_rate_c = r->heat_rate_c, .prefill_s = r->prefill_s,
				.end_reason = r->end_reason, .fault = r->fault,
			};
		}
		if (hsamp_n)
			health_eval(hsamp, hsamp_n, &hres);
		else
			memset(&hres, 0, sizeof(hres));
	}
	{
		struct linkm_snapshot s;

		linkm_get(&s);
		seen_ends = s.cycle_ends;
	}
	xTaskCreatePinnedToCore(monitor_task, "monitor", 4096, NULL, PRIO_CMD, NULL, CORE_APP);
}

void monitor_note_start(const struct cycle_sel *sel, uint8_t src)
{
	lock_take();
	clear_cycle();
	cyc.active = true;
	cyc.from_cmd = true;
	cyc.sel = *sel;
	cyc.src = src;
	cyc.fixed_supply = settings_get(SET_FILL) == LINK_FILL_YV;
	cyc.start_unix = wallclock_valid() ? (uint32_t)time(NULL) : 0;
	cyc.flags = (cyc.start_unix ? 1 : 0) | (cyc.fixed_supply ? 2 : 0);
	lock_give();
}

void monitor_maintenance_reset(uint8_t src)
{
	lock_take();
	evlog_esp(EV_MAINT_RESET, stats.maint_count, src);
	hist_stats_reset_maintenance(&stats, wallclock_valid() ? time(NULL) : 0);
	maint_due = false;
	persist_stats();
	seq++;
	lock_give();
}

void monitor_history_clear(uint8_t src)
{
	lock_take();
	hist_ring_clear(&ring);
	hist_stats_clear_totals(&stats);
	hsamp_n = 0;
	memset(&hres, 0, sizeof(hres));
	persist_stats();
	seq++;
	evlog_esp(EV_HISTORY_CLEAR, 0, src);
	lock_give();
}

void monitor_snapshot(struct hist_stats *st, struct health_result *hr, uint16_t *interval, bool *due)
{
	lock_take();
	if (st)
		*st = stats;
	if (hr)
		*hr = hres;
	if (interval)
		*interval = settings_get(SET_MAINT_INTERVAL);
	if (due)
		*due = maint_due;
	lock_give();
}

unsigned monitor_latest(struct hist_rec *out, unsigned n)
{
	unsigned got;

	lock_take();
	got = hist_ring_latest(&ring, out, n);
	lock_give();
	return got;
}

uint32_t monitor_seq(void)
{
	uint32_t v;

	lock_take();
	v = seq;
	lock_give();
	return v;
}
