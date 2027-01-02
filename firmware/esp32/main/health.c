#include <string.h>

#include "health.h"
#include "link_msg.h"

#define UNKNOWN	0xffffu

static uint16_t median(const uint16_t *v, unsigned n)
{
	uint16_t tmp[8];
	unsigned i, j;

	if (n > 8)
		n = 8;
	memcpy(tmp, v, n * sizeof(uint16_t));
	for (i = 1; i < n; i++) {
		uint16_t x = tmp[i];

		for (j = i; j > 0 && tmp[j - 1] > x; j--)
			tmp[j] = tmp[j - 1];
		tmp[j] = x;
	}
	if (!n)
		return UNKNOWN;
	return n & 1 ? tmp[n / 2] : (uint16_t)(((unsigned)tmp[n / 2 - 1] + tmp[n / 2]) / 2);
}

uint16_t health_heat_rate_c(int32_t delta_dc, uint32_t dur_ms)
{
	uint64_t r;

	if (delta_dc <= 0 || dur_ms < 60000u)
		return UNKNOWN;
	r = (uint64_t)delta_dc * 600000u / dur_ms;
	if (!r)
		return UNKNOWN;
	return r > 0xfffeu ? 0xfffeu : (uint16_t)r;
}

static bool heat_valid(uint16_t v)
{
	return v != UNKNOWN && v != 0;
}

static bool fill_valid(uint16_t v)
{
	return v != UNKNOWN && v > 1;
}

void health_eval(const struct health_sample *samples, unsigned n, struct health_result *out)
{
	uint16_t prior[5];
	unsigned np = 0;
	unsigned faults = 0;

	memset(out, 0, sizeof(*out));
	out->heat_rate_c = UNKNOWN;
	out->heat_baseline_c = UNKNOWN;
	out->prefill_s = UNKNOWN;
	out->prefill_baseline_c = UNKNOWN;

	for (unsigned i = 0; i < n; i++) {
		const struct health_sample *s = &samples[i];
		uint16_t base = UNKNOWN;

		if (!heat_valid(s->heat_rate_c))
			continue;
		out->heat_rate_c = s->heat_rate_c;
		if (np)
			base = median(prior, np);
		out->heat_baseline_c = base;
		if (np >= 3 && s->heat_rate_c < (uint32_t)base * 80u / 100u)
			out->heat_streak++;
		else
			out->heat_streak = 0;
		if (np < 5) {
			prior[np++] = s->heat_rate_c;
		} else {
			for (unsigned j = 0; j < 4; j++)
				prior[j] = prior[j + 1];
			prior[4] = s->heat_rate_c;
		}
	}
	if (out->heat_streak >= 2)
		out->warn |= HEALTH_WARN_HEAT;

	np = 0;
	for (unsigned i = 0; i < n; i++) {
		const struct health_sample *s = &samples[i];
		uint16_t base = UNKNOWN;

		if (!fill_valid(s->prefill_s))
			continue;
		out->prefill_s = s->prefill_s;
		if (np)
			base = median(prior, np);
		out->prefill_baseline_c = base;
		if (np >= 3 && (uint32_t)s->prefill_s > (uint32_t)base * 150u / 100u &&
		    s->prefill_s > (uint32_t)base + 3u)
			out->fill_streak++;
		else
			out->fill_streak = 0;
		if (np < 5) {
			prior[np++] = s->prefill_s;
		} else {
			for (unsigned j = 0; j < 4; j++)
				prior[j] = prior[j + 1];
			prior[4] = s->prefill_s;
		}
	}
	if (out->fill_streak >= 2)
		out->warn |= HEALTH_WARN_FILL;

	for (unsigned i = n > 10 ? n - 10 : 0; i < n; i++)
		if (samples[i].end_reason == LINK_END_ABORTED)
			faults++;
	out->faults = (uint8_t)faults;
	if (faults >= 2)
		out->warn |= HEALTH_WARN_FAULT;
}
