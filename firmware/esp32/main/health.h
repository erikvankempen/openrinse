// Health rollups: per-cycle heating rate and tank fill time, compared with a locally learned baseline.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HEALTH_WARN_HEAT	0x01
#define HEALTH_WARN_FILL	0x02
#define HEALTH_WARN_FAULT	0x04

struct health_sample {
	uint16_t heat_rate_c;	// K/min * 100, 0xffff unknown
	uint16_t prefill_s;	// seconds, 0xffff unknown
	uint8_t end_reason;	// enum link_end
	uint8_t fault;		// fault code, 0 none
};

struct health_result {
	uint8_t warn;		// HEALTH_WARN_*
	uint16_t heat_rate_c;
	uint16_t heat_baseline_c;
	uint16_t prefill_s;
	uint16_t prefill_baseline_c;
	uint8_t heat_streak;
	uint8_t fill_streak;
	uint8_t faults;		// aborted ends in the last 10 samples
};

// samples are ordered oldest to newest; the last sample is the one just recorded.
void health_eval(const struct health_sample *samples, unsigned n, struct health_result *out);
