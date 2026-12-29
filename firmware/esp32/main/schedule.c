#include <stdint.h>
#include <string.h>

#include "schedule.h"

#define DAY_S	86400

static time_t round_min(time_t t)
{
	return (t + 30) / 60 * 60;
}

time_t sched_planned_start(enum schedule_mode mode, time_t target, unsigned duration_s)
{
	if (mode == SCHEDULE_FINISH)
		return round_min(target - (time_t)duration_s);
	return target;
}

time_t sched_planned_finish(time_t start, unsigned duration_s)
{
	return round_min(start + (time_t)duration_s);
}

int sched_day_offset(unsigned now_minutes, unsigned target_minutes)
{
	return target_minutes < now_minutes ? 1 : 0;
}

// Days since 1970-01-01 of a proleptic Gregorian date (Howard Hinnant's days_from_civil)
static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
	int era, yoe, doy, doe;

	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (int)((153u * (m + (m > 2 ? -3u : 9u)) + 2u) / 5u + d - 1u);
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return (int64_t)era * 146097 + doe - 719468;
}

static bool leap(int y)
{
	return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}

static int month_days(int y, int m)
{
	static const uint8_t days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

	return m == 2 && leap(y) ? 29 : days[m - 1];
}

// Exactly n digits at s
static bool digits(const char *s, int n, int *out)
{
	int v = 0;

	for (int i = 0; i < n; i++) {
		if (s[i] < '0' || s[i] > '9')
			return false;
		v = v * 10 + s[i] - '0';
	}
	*out = v;
	return true;
}

static bool parse_iso(const char *s, time_t *out)
{
	int y, mo, d, h, mi, sec = 0, off_h = 0, off_m = 0, sign = 0;
	int64_t t;

	if (!digits(s, 4, &y) || s[4] != '-' || !digits(s + 5, 2, &mo) || s[7] != '-' || !digits(s + 8, 2, &d))
		return false;
	if (s[10] != 'T' && s[10] != 't' && s[10] != ' ')
		return false;
	if (!digits(s + 11, 2, &h) || s[13] != ':' || !digits(s + 14, 2, &mi))
		return false;
	s += 16;
	if (*s == ':') {
		if (!digits(s + 1, 2, &sec))
			return false;
		s += 3;
	}
	if (*s == 'Z' || *s == 'z') {
		s++;
	} else if (*s == '+' || *s == '-') {
		sign = *s == '-' ? -1 : 1;
		if (!digits(s + 1, 2, &off_h) || s[3] != ':' || !digits(s + 4, 2, &off_m))
			return false;
		s += 6;
	}
	if (*s)
		return false;
	if (y < 1970 || y > 2105 || mo < 1 || mo > 12 || d < 1 || d > month_days(y, mo))
		return false;
	if (h > 23 || mi > 59 || sec > 59 || off_h > 23 || off_m > 59)
		return false;
	t = days_from_civil(y, (unsigned)mo, (unsigned)d) * DAY_S + h * 3600 + mi * 60 + sec;
	t -= sign * (off_h * 3600 + off_m * 60);
	if (t < 0 || t > 0xffffffffLL)
		return false;
	*out = (time_t)t;
	return true;
}

static bool parse_epoch(const char *s, time_t *out)
{
	uint64_t v = 0;
	size_t n = strlen(s);

	if (!n || n > 19)
		return false;
	for (size_t i = 0; i < n; i++) {
		if (s[i] < '0' || s[i] > '9')
			return false;
		v = v * 10 + (uint64_t)(s[i] - '0');
		if (v > 0xffffffffULL)
			return false;
	}
	*out = (time_t)v;
	return true;
}

bool sched_parse_time(const char *s, time_t *out)
{
	if (s[0] >= '0' && s[0] <= '9' && !strchr(s, '-'))
		return parse_epoch(s, out);
	return parse_iso(s, out);
}