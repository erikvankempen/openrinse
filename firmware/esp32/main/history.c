#include <string.h>

#include "history.h"
#include "link_msg.h"

// link_crc16 lives in the link protocol; implement the same CRC-16/CCITT used by evlog here so this
// module stays independent and host-testable.
static uint16_t crc16(const void *data, size_t len)
{
	const uint8_t *p = data;
	uint16_t crc = 0xffff;

	while (len--) {
		crc ^= (uint16_t)*p++ << 8;
		for (int i = 0; i < 8; i++)
			crc = crc & 0x8000 ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
	}
	return crc;
}

void hist_rec_init(struct hist_rec *r)
{
	memset(r, 0, sizeof(*r));
	r->magic = 0x4849;
	r->version = 1;
	r->cycle_id = 0xff;
	r->source = 0xff;
	r->end_reason = 0xff;
	r->prefill_s = HIST_UNKNOWN_U16;
	r->heat_rate_c = HIST_UNKNOWN_U16;
}

bool hist_rec_valid(const struct hist_rec *r)
{
	uint16_t crc;

	if (r->magic != 0x4849 || r->version != 1 || r->seq == 0 || r->seq == 0xffffffffu)
		return false;
	crc = crc16(r, offsetof(struct hist_rec, crc));
	return crc == r->crc;
}

bool hist_enc(const struct hist_rec *r, uint8_t out[HIST_REC_SIZE])
{
	struct hist_rec copy = *r;

	_Static_assert(sizeof(struct hist_rec) == HIST_REC_SIZE, "record size");
	copy.magic = 0x4849;
	copy.version = 1;
	copy.crc = crc16(&copy, offsetof(struct hist_rec, crc));
	memcpy(out, &copy, HIST_REC_SIZE);
	return true;
}

bool hist_dec(const uint8_t in[HIST_REC_SIZE], struct hist_rec *out)
{
	memcpy(out, in, HIST_REC_SIZE);
	return hist_rec_valid(out);
}

static uint32_t slot_addr(uint32_t slot)
{
	return (slot / HIST_REC_PER_SECTOR) * HIST_SECTOR_SIZE + (slot % HIST_REC_PER_SECTOR) * HIST_REC_SIZE;
}

bool hist_ring_init(struct hist_ring *r, const struct hist_io *io)
{
	struct hist_rec rec;
	uint32_t slot, newest = 0;

	memset(r, 0, sizeof(*r));
	r->io = io;
	r->newest_slot = -1;
	for (slot = 0; slot < HIST_SLOTS; slot++) {
		if (!io->read(io->ctx, slot_addr(slot), &rec, sizeof(rec)))
			return false;
		if (hist_rec_valid(&rec) && (!r->have || rec.seq > newest)) {
			r->have = true;
			r->newest_slot = (int32_t)slot;
			newest = rec.seq;
		}
	}
	r->newest_seq = newest;
	return true;
}

bool hist_ring_append(struct hist_ring *r, struct hist_rec *rec)
{
	uint32_t slot, addr;

	if (!r->io)
		return false;
	if (!r->have) {
		slot = 0;
	} else {
		slot = ((uint32_t)r->newest_slot + 1) % HIST_SLOTS;
	}
	if (slot % HIST_REC_PER_SECTOR == 0) {
		if (!r->io->erase(r->io->ctx, (slot / HIST_REC_PER_SECTOR) * HIST_SECTOR_SIZE, HIST_SECTOR_SIZE))
			return false;
	}
	rec->magic = 0x4849;
	rec->version = 1;
	rec->seq = r->have ? r->newest_seq + 1 : 1;
	rec->crc = crc16(rec, offsetof(struct hist_rec, crc));
	addr = slot_addr(slot);
	if (!r->io->write(r->io->ctx, addr, rec, sizeof(*rec)))
		return false;
	r->have = true;
	r->newest_slot = (int32_t)slot;
	r->newest_seq = rec->seq;
	return true;
}

unsigned hist_ring_latest(const struct hist_ring *r, struct hist_rec *out, unsigned n)
{
	unsigned got = 0;

	if (!r->io || !r->have)
		return 0;
	for (unsigned i = 0; i < n && i < HIST_SLOTS; i++) {
		int32_t slot = (int32_t)(((uint32_t)r->newest_slot - i + HIST_SLOTS) % HIST_SLOTS);
		struct hist_rec rec;

		if (!r->io->read(r->io->ctx, slot_addr((uint32_t)slot), &rec, sizeof(rec)) || !hist_rec_valid(&rec))
			break;
		out[got++] = rec;
	}
	return got;
}

bool hist_ring_clear(struct hist_ring *r)
{
	if (!r->io)
		return false;
	for (uint32_t s = 0; s < HIST_SECTORS; s++)
		if (!r->io->erase(r->io->ctx, s * HIST_SECTOR_SIZE, HIST_SECTOR_SIZE))
			return false;
	r->have = false;
	r->newest_slot = -1;
	r->newest_seq = 0;
	return true;
}

void hist_stats_init(struct hist_stats *s)
{
	memset(s, 0, sizeof(*s));
	s->magic = HIST_STATS_MAGIC;
	s->version = HIST_STATS_VERSION;
	hist_stats_seal(s);
}

void hist_stats_seal(struct hist_stats *s)
{
	s->magic = HIST_STATS_MAGIC;
	s->version = HIST_STATS_VERSION;
	s->crc = crc16(s, offsetof(struct hist_stats, crc));
}

bool hist_stats_valid(const struct hist_stats *s)
{
	if (s->magic != HIST_STATS_MAGIC || s->version != HIST_STATS_VERSION)
		return false;
	return crc16(s, offsetof(struct hist_stats, crc)) == s->crc;
}

bool hist_stats_add_cycle(struct hist_stats *s, const struct hist_rec *r)
{
	if (r->end_reason != LINK_END_DONE)
		return false;
	if (s->cycles != 0xffffffffu)
		s->cycles++;
	s->water_ml += r->water_ml;
	s->energy_wh += r->energy_wh;
	s->cost_e4 += r->cost_e4;
	if (s->maint_count != 0xffffu)
		s->maint_count++;
	return true;
}

void hist_stats_reset_maintenance(struct hist_stats *s, time_t now)
{
	s->maint_count = 0;
	s->maint_reset_unix = now > 0 ? (uint32_t)now : 0;
	s->maint_due_logged = 0;
}

void hist_stats_clear_totals(struct hist_stats *s)
{
	s->cycles = 0;
	s->water_ml = 0;
	s->energy_wh = 0;
	s->cost_e4 = 0;
	s->health_warn = 0;
}
