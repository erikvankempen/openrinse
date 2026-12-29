#include <string.h>

#include "test.h"
#include "history.h"
#include "cycles.h"
#include "link_msg.h"

static uint8_t fake_flash[HIST_SECTORS * HIST_SECTOR_SIZE];
static uint32_t erase_calls;

static bool io_read(void *ctx, uint32_t addr, void *buf, size_t len)
{
	(void)ctx;
	if (addr + len > sizeof(fake_flash))
		return false;
	memcpy(buf, fake_flash + addr, len);
	return true;
}

static bool io_write(void *ctx, uint32_t addr, const void *buf, size_t len)
{
	(void)ctx;
	if (addr + len > sizeof(fake_flash))
		return false;
	memcpy(fake_flash + addr, buf, len);
	return true;
}

static bool io_erase(void *ctx, uint32_t addr, size_t len)
{
	(void)ctx;
	if (addr + len > sizeof(fake_flash))
		return false;
	memset(fake_flash + addr, 0xff, len);
	erase_calls++;
	return true;
}

static const struct hist_io io = { .read = io_read, .write = io_write, .erase = io_erase };

TEST(history_record)
{
	struct hist_rec r, d;
	uint8_t buf[HIST_REC_SIZE];

	hist_rec_init(&r);
	r.seq = 1;
	r.start_unix = 1234;
	r.duration_s = 2400;
	r.energy_wh = 356;
	r.water_ml = 3000;
	r.cost_e4 = 12557;
	r.heat_rate_c = 300;
	r.prefill_s = HIST_UNKNOWN_U16;
	r.cycle_id = CYC_EFFICIENT;
	r.end_reason = 0;
	r.source = 1;
	hist_enc(&r, buf);
	CHECK(hist_dec(buf, &d));
	CHECK(hist_rec_valid(&d));
	CHECK_EQ(d.energy_wh, 356);
	CHECK_EQ(d.cost_e4, 12557);
	CHECK_EQ(d.cycle_id, CYC_EFFICIENT);
	CHECK_EQ(d.prefill_s, HIST_UNKNOWN_U16);
	buf[10] ^= 0x40;
	CHECK(!hist_dec(buf, &d));
	CHECK(!hist_rec_valid(&d));
}

TEST(history_ring)
{
	struct hist_ring ring;
	struct hist_rec r, out[4];

	memset(fake_flash, 0xff, sizeof(fake_flash));
	erase_calls = 0;
	CHECK(hist_ring_init(&ring, &io));
	CHECK(!ring.have);
	CHECK_EQ(hist_ring_latest(&ring, out, 4), 0);
	for (uint32_t i = 0; i < 130; i++) {
		hist_rec_init(&r);
		r.start_unix = 1000 + i;
		r.energy_wh = (uint16_t)i;
		CHECK(hist_ring_append(&ring, &r));
	}
	CHECK_EQ(ring.newest_seq, 130);
	CHECK(erase_calls >= 2);
	CHECK_EQ(hist_ring_latest(&ring, out, 4), 4);
	CHECK_EQ(out[0].energy_wh, 129);
	CHECK_EQ(out[1].energy_wh, 128);
	CHECK_EQ(out[2].energy_wh, 127);
	CHECK_EQ(out[3].energy_wh, 126);
	// re-init finds the newest record
	memset(&ring, 0, sizeof(ring));
	CHECK(hist_ring_init(&ring, &io));
	CHECK_EQ(ring.newest_seq, 130);
	CHECK(hist_ring_clear(&ring));
	CHECK(!ring.have);
	CHECK_EQ(hist_ring_latest(&ring, out, 4), 0);
}

TEST(history_stats)
{
	struct hist_stats s;
	struct hist_rec r;

	hist_stats_init(&s);
	CHECK(hist_stats_valid(&s));
	struct hist_stats bad;

	memset(&bad, 0, sizeof(bad));
	CHECK(!hist_stats_valid(&bad));
	hist_rec_init(&r);
	r.end_reason = LINK_END_DONE;
	r.water_ml = 3000;
	r.energy_wh = 356;
	r.cost_e4 = 12345;
	CHECK(hist_stats_add_cycle(&s, &r));
	CHECK_EQ(s.cycles, 1);
	CHECK_EQ(s.water_ml, 3000);
	CHECK_EQ(s.energy_wh, 356);
	CHECK_EQ(s.cost_e4, 12345);
	CHECK_EQ(s.maint_count, 1);
	r.end_reason = LINK_END_CANCELLED;
	CHECK(!hist_stats_add_cycle(&s, &r));
	CHECK_EQ(s.cycles, 1);
	hist_stats_reset_maintenance(&s, 555);
	CHECK_EQ(s.maint_count, 0);
	CHECK_EQ(s.maint_reset_unix, 555);
	hist_stats_clear_totals(&s);
	CHECK_EQ(s.cycles, 0);
	CHECK_EQ(s.water_ml, 0);
	hist_stats_seal(&s);
	CHECK(hist_stats_valid(&s));
}
