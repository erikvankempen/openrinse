// Delayed start: program, start at or finish at, hour and minute. The preview shows the resulting planned start
// and finish before OK submits.
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "input.h"
#include "layout.h"
#include "screen.h"
#include "settings.h"
#include "wallclock.h"

enum stage { ST_CYCLE, ST_MODE, ST_HOUR, ST_MIN, ST_CONFIRM };
enum { MINS = 6 };

static const uint8_t minute_val[MINS] = { 0, 10, 20, 30, 40, 50 };

static uint8_t stage;
static uint8_t cyc_pos;		// position in the visible cycle list
static uint8_t mode_sel;	// enum schedule_mode
static uint8_t hour_idx;	// 0..23 from the next full hour
static uint8_t min_idx;		// index into minute_val
static uint8_t confirm_sel;	// 0 = Schedule, 1 = Cancel
static struct cycle_sel sel;

static uint8_t list_cycles(uint8_t *list)
{
	uint8_t n = 0;

	for (uint8_t p = 0; p < CYC_COUNT; p++) {
		uint8_t c = cycle_at(p);

		if (!cycle_is_maintenance(c) && settings_cycle_visible(c))
			list[n++] = c;
	}
	return n;
}

static uint8_t hour_value(const struct tm *now)
{
	return (uint8_t)((now->tm_hour + 1 + hour_idx) % 24);
}

// Target time of the selected hour and minute: today, or tomorrow when the hour has passed
static bool target_time(time_t *out)
{
	struct tm now, t;
	time_t now_s = time(NULL);
	uint8_t hour;

	if (!wallclock_local(now_s, &now))
		return false;
	hour = hour_value(&now);
	memset(&t, 0, sizeof(t));
	t.tm_year = now.tm_year;
	t.tm_mon = now.tm_mon;
	t.tm_hour = hour;
	t.tm_min = minute_val[min_idx];
	t.tm_mday = now.tm_mday + sched_day_offset((unsigned)now.tm_hour * 60u + (unsigned)now.tm_min,
						   (unsigned)hour * 60u + t.tm_min);
	t.tm_sec = 0;
	t.tm_isdst = -1;
	*out = mktime(&t);
	return *out != (time_t)-1;
}

static void enter(void)
{
	struct cycle_sel recent;
	uint8_t list[CYC_COUNT], n;

	settings_recent_cycle(&recent);
	n = list_cycles(list);
	sel = recent;
	cyc_pos = 0;
	for (uint8_t i = 0; i < n; i++)
		if (list[i] == recent.id)
			cyc_pos = i;
	stage = ST_CYCLE;
	mode_sel = SCHEDULE_START;
	hour_idx = 0;
	min_idx = 0;
	confirm_sel = 0;
}

static bool target_ready(time_t *target)
{
	if (!target_time(target))
		return false;
	if (sched_planned_start(mode_sel, *target, cycle_duration_s(&sel)) <= time(NULL)) {
		lay_msg("%s", str(S_SCHED_TOO_SOON));
		return false;
	}
	return true;
}

static void key(uint8_t key, const struct app_state *s)
{
	uint8_t list[CYC_COUNT], n = list_cycles(list);
	int d = key == KEY_NEXT ? 1 : -1;
	time_t target;

	(void)s;
	if (stage == ST_CONFIRM) {
		if (key == KEY_PREV || key == KEY_NEXT) {
			confirm_sel = key == KEY_NEXT;
			return;
		}
		if (key != KEY_OK)
			return;
		if (confirm_sel) {
			nav_home();
			return;
		}
	} else {
		if (key == KEY_PREV || key == KEY_NEXT) {
			if (stage == ST_CYCLE) {
				struct cycle_sel recent;

				cyc_pos = (uint8_t)((cyc_pos + n + d) % n);
				settings_recent_cycle(&recent);
				sel = list[cyc_pos] == CYC_CUSTOM ? recent : (struct cycle_sel){ .id = list[cyc_pos] };
				sel.id = list[cyc_pos];
			} else if (stage == ST_MODE) {
				mode_sel = key == KEY_NEXT;
			} else if (stage == ST_HOUR) {
				hour_idx = (uint8_t)((hour_idx + 24 + d) % 24);
			} else {
				min_idx = (uint8_t)((min_idx + MINS + d) % MINS);
			}
			return;
		}
		if (key != KEY_OK)
			return;
		if (stage < ST_MIN) {
			stage++;
			return;
		}
		if (!target_ready(&target))
			return;
		stage = ST_CONFIRM;
		confirm_sel = 0;
		return;
	}
	{
		struct cmd_req rq = { .type = CMD_SCHEDULE };

		if (!target_ready(&target))
			return;
		rq.schedule.sel = sel;
		rq.schedule.mode = mode_sel;
		rq.schedule.target = target;
		if (ui_cmd(&rq))
			nav_home();
	}
}

static void render(const struct app_state *s)
{
	uint8_t list[CYC_COUNT], n = list_cycles(list);
	struct tm now = {0};
	bool clock_ok = wallclock_local(time(NULL), &now);
	time_t target, start = 0, finish = 0;
	char t1[8], t2[8];
	unsigned dur = cycle_duration_s(&sel);

	if (target_time(&target)) {
		start = sched_planned_start(mode_sel, target, dur);
		finish = sched_planned_finish(start, dur);
	}
	lay_icon(ICON_CLOCK);
	if (stage == ST_HOUR || stage == ST_MIN)
		lay_text(SL_OVER, "%s · %s", str(S_DELAY), str(stage == ST_HOUR ? S_DELAY_HOUR : S_DELAY_MINUTES));
	else
		lay_str(SL_OVER, S_DELAY);
	if (stage == ST_CYCLE) {
		lay_text(SL_TITLE, "%s", cycle_title(&sel));
		cycle_chips(&sel, 0);
		lay_list_wrap(cyc_pos, n);
		return;
	}
	if (stage == ST_CONFIRM)
		lay_text(SL_TITLE, "%s", cycle_title(&sel));
	else if (stage == ST_MODE)
		lay_str(SL_TITLE, mode_sel == SCHEDULE_START ? S_ACT_START_AT : S_ACT_FINISH_AT);
	else if (clock_ok)
		lay_time(hour_value(&now), minute_val[min_idx], stage == ST_HOUR);
	if (fmt_clock(t1, sizeof(t1), start))
		lay_text(SL_BODY, "%s %s", str(S_ACT_START_AT), t1);
	if (fmt_clock(t2, sizeof(t2), finish))
		lay_text(SL_DETAIL, "%s %s", str(S_ACT_FINISH_AT), t2);
	if (stage == ST_CONFIRM)
		lay_options(confirm_sel, S_ACT_SCHEDULE, S_ACT_CANCEL);
	else if (stage == ST_MODE)
		lay_options(mode_sel, S_ACT_START_AT, S_ACT_FINISH_AT);
	else if (stage == ST_HOUR) {
		if (clock_ok) {
			char labels[3][4];
			const char *lp[3];
			uint8_t h = hour_value(&now);

			for (int i = 0; i < 3; i++) {
				snprintf(labels[i], sizeof(labels[i]), "%02u", (uint8_t)((h + 23 + i) % 24));
				lp[i] = labels[i];
			}
			lay_segments(1, 3, lp);
		}
	} else if (stage == ST_MIN) {
		char labels[MINS][4];
		const char *lp[MINS];

		for (int i = 0; i < MINS; i++) {
			snprintf(labels[i], sizeof(labels[i]), "%02u", minute_val[i]);
			lp[i] = labels[i];
		}
		lay_segments(min_idx, MINS, lp);
		lay_ok(S_ACT_CONTINUE);
	}
	(void)s;
}

const struct screen scr_delay = {
	.enter = enter,
	.key = key,
	.render = render,
	.standby = true,
	.door_release = true,
};
