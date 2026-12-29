#include <string.h>

#include "test.h"
#include "health.h"
#include "link_msg.h"

TEST(health_eval)
{
	struct health_sample s[16];
	struct health_result out;

	// warm-up: fewer than 3 prior valid heat samples never warns even when low
	memset(s, 0, sizeof(s));
	for (int i = 0; i < 16; i++) {
		s[i].heat_rate_c = 300;
		s[i].prefill_s = 20;
		s[i].end_reason = LINK_END_DONE;
	}
	s[3].heat_rate_c = 200;
	health_eval(s, 4, &out);
	CHECK_EQ(out.warn, 0);
	CHECK_EQ(out.heat_baseline_c, 300);
	// valid baseline and 2 consecutive low readings
	memset(s, 0, sizeof(s));
	for (int i = 0; i < 6; i++) {
		s[i].heat_rate_c = 300;
		s[i].prefill_s = 20;
		s[i].end_reason = LINK_END_DONE;
	}
	s[6].heat_rate_c = 200;
	s[7].heat_rate_c = 210;
	health_eval(s, 8, &out);
	CHECK(out.warn & HEALTH_WARN_HEAT);
	CHECK_EQ(out.heat_baseline_c, 300);
	// unmeasured cycles skipped: low, unmeasured, low still warns
	s[6].heat_rate_c = 200;
	s[7].heat_rate_c = 0xffff;
	s[8].heat_rate_c = 210;
	health_eval(s, 9, &out);
	CHECK(out.warn & HEALTH_WARN_HEAT);
	// valid recovery resets streak
	s[6].heat_rate_c = 200;
	s[7].heat_rate_c = 300;
	s[8].heat_rate_c = 210;
	health_eval(s, 9, &out);
	CHECK(!(out.warn & HEALTH_WARN_HEAT));
	// fill: baseline 20, 2x 31s (>150% and >+3) warns
	memset(s, 0, sizeof(s));
	for (int i = 0; i < 5; i++) {
		s[i].heat_rate_c = 0xffff;
		s[i].prefill_s = 20;
		s[i].end_reason = LINK_END_DONE;
	}
	s[5].prefill_s = 35;
	s[6].prefill_s = 36;
	health_eval(s, 7, &out);
	CHECK(out.warn & HEALTH_WARN_FILL);
	CHECK_EQ(out.prefill_baseline_c, 20);
	// faults: 2 aborted in last 10; cancels don't count
	memset(s, 0, sizeof(s));
	for (int i = 0; i < 12; i++)
		s[i].end_reason = LINK_END_DONE;
	s[10].end_reason = LINK_END_ABORTED;
	s[11].end_reason = LINK_END_ABORTED;
	health_eval(s, 12, &out);
	CHECK(out.warn & HEALTH_WARN_FAULT);
	CHECK_EQ(out.faults, 2);
	s[11].end_reason = LINK_END_CANCELLED;
	health_eval(s, 12, &out);
	CHECK(!(out.warn & HEALTH_WARN_FAULT));
}
