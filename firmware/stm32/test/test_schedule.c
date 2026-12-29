// Delayed start helpers (esp32/main/schedule.c)
#include "schedule.h"
#include "test.h"

TEST(schedule_times)
{
	// 2026-12-28 07:00:00 UTC
	const time_t t = 1798441200;

	CHECK_EQ(sched_planned_start(SCHEDULE_START, t, 2400), t);
	CHECK_EQ(sched_planned_start(SCHEDULE_FINISH, t, 2400), t - 2400);
	CHECK_EQ(sched_planned_start(SCHEDULE_FINISH, t, 2401), t - 2400);	// rounds to the nearest minute
	CHECK_EQ(sched_planned_finish(t - 2400, 2400), t);
	CHECK_EQ(sched_planned_finish(sched_planned_start(SCHEDULE_FINISH, t, 2345), 2345), t);
	CHECK_EQ(sched_planned_finish(t, 90), t + 120);			// 01:30 rounds up
	CHECK_EQ(sched_planned_finish(t, 29), t);			// 00:29 rounds down
	CHECK_EQ(sched_planned_finish(t, 30), t + 60);
}

TEST(schedule_day_offset)
{
	// Chosen HH:MM is later today when it is still ahead, otherwise the next occurrence is tomorrow
	CHECK_EQ(sched_day_offset(8 * 60 + 39, 8 * 60 + 45), 0);	// 08:45 at 08:39 is still today
	CHECK_EQ(sched_day_offset(8 * 60 + 45, 8 * 60 + 45), 0);	// same minute is today (rejected as too soon later)
	CHECK_EQ(sched_day_offset(8 * 60 + 50, 8 * 60 + 45), 1);	// 08:45 at 08:50 is tomorrow
	CHECK_EQ(sched_day_offset(23 * 60 + 59, 0), 1);			// midnight is tomorrow's date at 23:59
	CHECK_EQ(sched_day_offset(0, 23 * 60 + 59), 0);			// 23:59 at 00:00 is still today
	CHECK_EQ(sched_day_offset(9 * 60, 9 * 60 + 15), 0);		// 09:15 at 09:00
	CHECK_EQ(sched_day_offset(9 * 60 + 16, 9 * 60 + 15), 1);	// 09:15 at 09:16
}

TEST(schedule_parse)
{
	time_t t;

	CHECK(sched_parse_time("1798441200", &t));
	CHECK_EQ(t, 1798441200);
	CHECK(!sched_parse_time("", &t));
	CHECK(!sched_parse_time("0x10", &t));
	CHECK(!sched_parse_time("-5", &t));
	CHECK(!sched_parse_time("4294967296", &t));
	CHECK(sched_parse_time("4294967295", &t));
	CHECK_EQ(t, 4294967295LL);

	CHECK(sched_parse_time("2026-12-28T07:00:00Z", &t));
	CHECK_EQ(t, 1798441200);
	CHECK(sched_parse_time("2026-12-28T07:00Z", &t));
	CHECK_EQ(t, 1798441200);
	CHECK(sched_parse_time("2026-12-28T08:00:00+01:00", &t));
	CHECK_EQ(t, 1798441200);
	CHECK(sched_parse_time("2026-12-28T06:30:00-00:30", &t));
	CHECK_EQ(t, 1798441200);
	CHECK(sched_parse_time("2026-12-28 07:00", &t));
	CHECK_EQ(t, 1798441200);
	CHECK(sched_parse_time("2026-12-28T08:00:00+0100", &t) == false);	// colon required

	CHECK(sched_parse_time("1970-01-01T00:00:00Z", &t));
	CHECK_EQ(t, 0);
	CHECK(sched_parse_time("2024-02-29T12:00:00Z", &t));			// leap day
	CHECK(sched_parse_time("2023-02-29T12:00:00Z", &t) == false);
	CHECK(sched_parse_time("2026-13-01T00:00:00Z", &t) == false);
	CHECK(sched_parse_time("2026-12-28T24:00:00Z", &t) == false);
	CHECK(sched_parse_time("2026-12-28T07:60:00Z", &t) == false);
	CHECK(sched_parse_time("2026-12-32T07:00:00Z", &t) == false);
	CHECK(sched_parse_time("2026-12-28T07:00:00Zjunk", &t) == false);
	CHECK(sched_parse_time("2026-12-28T07:00:00+24:00", &t) == false);
	CHECK(sched_parse_time("2026-12-28", &t) == false);
	CHECK(sched_parse_time("abc", &t) == false);
}
