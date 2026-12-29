// Cycle history record ring and cumulative stats, recent cycle records and running totals.
// Pure module: storage (flash partition + NVS) is bound through callbacks so host tests can use a fake flash.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define HIST_REC_SIZE		64
#define HIST_SECTORS		16
#define HIST_SECTOR_SIZE	4096
#define HIST_REC_PER_SECTOR	(HIST_SECTOR_SIZE / HIST_REC_SIZE)
#define HIST_SLOTS		(HIST_SECTORS * HIST_REC_PER_SECTOR)

// Unknown health metric values
#define HIST_UNKNOWN_U16	0xffffu

struct hist_rec {
	uint16_t magic;
	uint8_t version;
	uint8_t flags;		// bit 0: clock valid at start, bit 1: fixed supply
	uint32_t seq;
	uint32_t start_unix;	// 0 if the clock was not valid
	uint32_t cost_e4;	// 0.0001 euro
	uint16_t duration_s;
	uint16_t energy_wh;
	uint16_t water_ml;
	uint16_t prefill_s;	// HIST_UNKNOWN_U16: not measured
	uint16_t heat_rate_c;	// K/min * 100, HIST_UNKNOWN_U16: not measured
	uint8_t cycle_id;	// 0xff unknown
	uint8_t minutes;	// custom only
	uint8_t temp_c;		// custom only
	uint8_t source;		// enum cmd_src, 0xff unknown
	uint8_t end_reason;	// enum link_end, 0xff unknown
	uint8_t fault;		// fault code, 0 not fault
	uint8_t reserved[30];
	uint16_t crc;
};

struct hist_io {
	void *ctx;
	bool (*read)(void *ctx, uint32_t addr, void *buf, size_t len);
	bool (*write)(void *ctx, uint32_t addr, const void *buf, size_t len);
	bool (*erase)(void *ctx, uint32_t addr, size_t len);
};

struct hist_ring {
	const struct hist_io *io;
	uint32_t newest_seq;
	int32_t newest_slot;	// -1: empty
	bool have;
};

bool hist_enc(const struct hist_rec *r, uint8_t out[HIST_REC_SIZE]);
bool hist_dec(const uint8_t in[HIST_REC_SIZE], struct hist_rec *out);
bool hist_rec_valid(const struct hist_rec *r);
void hist_rec_init(struct hist_rec *r);

// Scans the ring for the newest valid record. False only if the flash could not be read (empty ring is true).
bool hist_ring_init(struct hist_ring *r, const struct hist_io *io);
// Appends a record after the newest one (seq assigned), erasing the next sector when it rotates.
bool hist_ring_append(struct hist_ring *r, struct hist_rec *rec);
// Newest-first (index 0 = newest). Stops at the first invalid slot or n records.
unsigned hist_ring_latest(const struct hist_ring *r, struct hist_rec *out, unsigned n);
bool hist_ring_clear(struct hist_ring *r);

// Cumulative stats blob (versioned, CRC protected)
#define HIST_STATS_MAGIC	0x48533130u	// "HS10"
#define HIST_STATS_VERSION	1

struct hist_stats {
	uint32_t magic;
	uint8_t version;
	uint8_t health_warn;	// bitmask health warnings
	uint8_t maint_due_logged;
	uint8_t pad;
	uint32_t cycles;
	uint32_t water_ml;
	uint32_t energy_wh;
	uint32_t cost_e4;
	uint16_t maint_count;
	uint16_t pad2;
	uint32_t maint_reset_unix;
	uint32_t crc;
};

void hist_stats_init(struct hist_stats *s);
bool hist_stats_valid(const struct hist_stats *s);
void hist_stats_seal(struct hist_stats *s);
// Adds a completed cycle to totals and maintenance counter; returns true if added.
bool hist_stats_add_cycle(struct hist_stats *s, const struct hist_rec *r);
void hist_stats_reset_maintenance(struct hist_stats *s, time_t now);
void hist_stats_clear_totals(struct hist_stats *s);
