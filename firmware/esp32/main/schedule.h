// Delayed start helpers: planned start/finish times and parsing of schedule times. No ESP-IDF dependencies
// (host tested).
#pragma once

#include <stdbool.h>
#include <time.h>

// Schedule target: a start time or an expected finish time
enum schedule_mode {
	SCHEDULE_START,
	SCHEDULE_FINISH,
	SCHEDULE_CHEAPEST,	// finish by target, start chosen by tariff_cheapest_start
};

// Planned start (Unix time) for a target: the target itself, or the target minus the cycle duration rounded to
// the nearest minute
time_t sched_planned_start(enum schedule_mode mode, time_t target, unsigned duration_s);
// Planned finish (Unix time) for a planned start, rounded to the nearest minute (same as status.c)
time_t sched_planned_finish(time_t start, unsigned duration_s);

// Unix epoch seconds (digits) or ISO 8601 "YYYY-MM-DDTHH:MM[:SS]" with optional "Z" or "+HH:MM"/"-HH:MM"
// offset (no offset: UTC)
bool sched_parse_time(const char *s, time_t *out);

// Days to add to the local date for a chosen time of day: 0 when it is still ahead today, 1 otherwise
int sched_day_offset(unsigned now_minutes, unsigned target_minutes);
