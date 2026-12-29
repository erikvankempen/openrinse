#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "test.h"
#include "schedule.h"
#include "tariff.h"

static time_t tm_utc(int y, int mon, int d, int h, int mi)
{
	struct tm tm = { .tm_year = y - 1900, .tm_mon = mon - 1, .tm_mday = d, .tm_hour = h, .tm_min = mi };

	setenv("TZ", "UTC0", 1);
	tzset();
	return mktime(&tm);
}

TEST(tariff_mask)
{
	uint8_t mask[TARIFF_MASK_BYTES], back[TARIFF_MASK_BYTES];
	char hex[TARIFF_MASK_HEX + 1], zeros[TARIFF_MASK_HEX + 1];

	memset(zeros, '0', TARIFF_MASK_HEX);
	zeros[TARIFF_MASK_HEX] = 0;
	CHECK(tariff_mask_valid(zeros));
	CHECK(!tariff_mask_valid("00"));
	CHECK(!tariff_mask_valid("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz"));
	CHECK(tariff_mask_parse(zeros, mask));
	memset(back, 0, sizeof(back));
	// Monday 23:00 cheap = bit index 23 = byte 2 bit 0 (byte 2 holds bits 16..23, 23 is LSB)
	mask[2] = 0x01;
	tariff_mask_format(mask, hex);
	CHECK(hex[4] == '0' && hex[5] == '1');
	memset(back, 0xff, sizeof(back));
	CHECK(tariff_mask_parse(hex, back));
	CHECK(!memcmp(mask, back, sizeof(mask)));
	setenv("TZ", "UTC0", 1);
	tzset();
	// 2026-12-28 is a Monday
	CHECK(tariff_mask_cheap(mask, tm_utc(2026, 12, 28, 23, 0)));
	CHECK(!tariff_mask_cheap(mask, tm_utc(2026, 12, 28, 22, 59)));
	CHECK(!tariff_mask_cheap(mask, tm_utc(2026, 12, 28, 0, 0)));
	// Monday 00:00 is byte 0 bit 7
	uint8_t m2[TARIFF_MASK_BYTES];

	memset(m2, 0, sizeof(m2));
	m2[0] = 0x80;
	CHECK(tariff_mask_cheap(m2, tm_utc(2026, 12, 28, 0, 0)));
	// Tuesday 00:00 is bit 24 = byte 3 bit 7
	memset(m2, 0, sizeof(m2));
	m2[3] = 0x80;
	CHECK(tariff_mask_cheap(m2, tm_utc(2026, 12, 29, 0, 0)));
}

TEST(tariff_forecast)
{
	struct tariff_forecast f;
	time_t now = tm_utc(2026, 12, 29, 0, 0);
	char json[1024];

	CHECK(!tariff_forecast_parse("", now, &f));
	CHECK(!tariff_forecast_parse("{}", now, &f));
	CHECK(!tariff_forecast_parse("{\"prices\":[0.3,0.2]}", now, &f));
	CHECK(!tariff_forecast_parse("{\"start\":1,\"step\":60,\"prices\":[0.3]}", now, &f));
	CHECK(tariff_forecast_parse("{\"start\":1000,\"step\":3600,\"prices\":[0.3529,0.1234,0.5]}", now, &f));
	CHECK_EQ(f.count, 3);
	CHECK_EQ(f.slots[0].price_e4, 3529);
	CHECK_EQ(f.slots[1].price_e4, 1234);
	CHECK_EQ(f.slots[0].start, 1000);
	CHECK_EQ(f.slots[0].end, 4600);
	CHECK_EQ(f.slots[2].end, 1000 + 3 * 3600);
	CHECK(tariff_forecast_parse("{\"prices\":[{\"start\":\"2026-12-29T00:00:00Z\",\"price\":0.25},"
				     "{\"start\":\"2026-12-29T01:00:00Z\",\"price\":0.20}]}", now, &f));
	CHECK_EQ(f.count, 2);
	CHECK_EQ(f.slots[0].start, (uint32_t)now);
	CHECK_EQ(f.slots[1].price_e4, 2000);
	CHECK_EQ(f.slots[0].end, (uint32_t)now + 3600);
	// explicit starts without step use 3600 for the last end
	snprintf(json, sizeof(json), "{\"prices\":[{\"start\":%lu,\"price\":0.3},{\"start\":%lu,\"price\":-0.05}]}",
		 (unsigned long)now, (unsigned long)now + 1800);
	CHECK(tariff_forecast_parse(json, now, &f));
	CHECK_EQ(f.slots[0].end, (uint32_t)now + 1800);
	CHECK_EQ(f.slots[0].price_e4, 3000);
	CHECK_EQ(f.slots[1].price_e4, -500);
}

TEST(tariff_cheapest)
{
	uint8_t mask[TARIFF_MASK_BYTES];
	struct tariff_plan plan;
	time_t now, deadline, start;

	setenv("TZ", "UTC0", 1);
	tzset();
	memset(&plan, 0, sizeof(plan));
	plan.source = TARIFF_SOURCE_TWO;
	memset(mask, 0, sizeof(mask));
	// cheap Monday-Friday 23:00-07:00 and all weekend
	for (int d = 0; d < 5; d++)
		for (int h = 0; h < 24; h++)
			if (h >= 23 || h < 7)
				mask[d * 3 + h / 8] |= (uint8_t)(0x80 >> (h % 8));
	for (int d = 5; d < 7; d++)
		for (int h = 0; h < 24; h++)
			mask[d * 3 + h / 8] |= (uint8_t)(0x80 >> (h % 8));
	memcpy(plan.mask, mask, sizeof(mask));
	// Tuesday 22:30 now, deadline Wednesday 08:00, 2h run: cheapest fully cheap starts 05:00 (ends 07:00)
	now = tm_utc(2026, 12, 29, 22, 30);
	deadline = tm_utc(2026, 12, 30, 8, 0);
	CHECK(tariff_cheapest_start(&plan, now, deadline, 7200, &start));
	CHECK_EQ(start, tm_utc(2026, 12, 30, 5, 0));
	// deadline too close
	CHECK(!tariff_cheapest_start(&plan, now, now + 1800, 7200, &start));
	// forecast: starts at 23:00, prices 0.30, 0.10, 0.40; 1h run, deadline 03:00 -> 00:00 slot
	plan.source = TARIFF_SOURCE_MQTT;
	CHECK(tariff_forecast_parse("{\"start\":\"2026-12-29T23:00:00Z\",\"step\":3600,"
				    "\"prices\":[0.30,0.10,0.40,0.20]}", (uint32_t)now, &plan.fc));
	CHECK(tariff_cheapest_start(&plan, now, tm_utc(2026, 12, 30, 3, 0), 3600, &start));
	CHECK_EQ(start, tm_utc(2026, 12, 30, 0, 0));
	// 2h run needs contiguous coverage: 00+01 cost .10+.40 vs 01+02 .40+.20 vs 02+03 .20+? -> best 00:00 (0.50/2)
	CHECK(tariff_cheapest_start(&plan, now, tm_utc(2026, 12, 30, 3, 0), 7200, &start));
	CHECK_EQ(start, tm_utc(2026, 12, 29, 23, 0));
	// after the forecast ends there is no coverage
	CHECK(!tariff_cheapest_start(&plan, tm_utc(2026, 12, 30, 4, 0), tm_utc(2026, 12, 30, 7, 0), 7200, &start));
	// source off refuses
	plan.source = TARIFF_SOURCE_OFF;
	CHECK(!tariff_cheapest_start(&plan, now, deadline, 3600, &start));
}

TEST(tariff_price)
{
	uint8_t mask[TARIFF_MASK_BYTES];

	setenv("TZ", "UTC0", 1);
	tzset();
	memset(mask, 0, sizeof(mask));
	mask[2] = 0x01;	// Monday 23:00 cheap
	CHECK_EQ(tariff_price_e4(3500, 2100, mask, tm_utc(2026, 12, 28, 22, 0)), 3500);
	CHECK_EQ(tariff_price_e4(3500, 2100, mask, tm_utc(2026, 12, 28, 23, 0)), 2100);
	CHECK_EQ(tariff_price_e4(3500, 0, mask, tm_utc(2026, 12, 28, 23, 0)), 3500);
	CHECK_EQ(tariff_price_e4(3500, 2100, mask, 0), 3500);
}
