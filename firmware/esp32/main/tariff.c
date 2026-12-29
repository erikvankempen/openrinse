#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "schedule.h"
#include "tariff.h"

// ---- mask ----

static int hexval(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

bool tariff_mask_valid(const char *hex)
{
	if (!hex || strlen(hex) != TARIFF_MASK_HEX)
		return false;
	for (int i = 0; i < TARIFF_MASK_HEX; i++)
		if (hexval(hex[i]) < 0)
			return false;
	return true;
}

bool tariff_mask_parse(const char *hex, uint8_t mask[TARIFF_MASK_BYTES])
{
	if (!tariff_mask_valid(hex))
		return false;
	memset(mask, 0, TARIFF_MASK_BYTES);
	for (int i = 0; i < TARIFF_MASK_HEX; i++) {
		int v = hexval(hex[i]);

		if (i & 1)
			mask[i / 2] |= (uint8_t)v;
		else
			mask[i / 2] = (uint8_t)(v << 4);
	}
	return true;
}

void tariff_mask_format(const uint8_t mask[TARIFF_MASK_BYTES], char hex[TARIFF_MASK_HEX + 1])
{
	static const char d[] = "0123456789abcdef";

	for (int i = 0; i < TARIFF_MASK_BYTES; i++) {
		hex[i * 2] = d[mask[i] >> 4];
		hex[i * 2 + 1] = d[mask[i] & 15];
	}
	hex[TARIFF_MASK_HEX] = 0;
}

// bit index: Monday=0 ... Sunday=6, hour 0..23; index bit 0 is the MSB of mask[0] (format matches hex)
static bool bit_get(const uint8_t mask[TARIFF_MASK_BYTES], unsigned idx)
{
	if (idx >= 168)
		return false;
	return mask[idx / 8] >> (7 - (idx % 8)) & 1;
}

bool tariff_mask_cheap(const uint8_t mask[TARIFF_MASK_BYTES], time_t t)
{
	struct tm tm;

	if (!localtime_r(&t, &tm))
		return false;
	unsigned day = tm.tm_wday == 0 ? 6 : (unsigned)tm.tm_wday - 1;	// Mon=0
	return bit_get(mask, day * 24 + (unsigned)tm.tm_hour);
}

uint32_t tariff_price_e4(uint32_t peak_e4, uint32_t offpeak_e4, const uint8_t mask[TARIFF_MASK_BYTES],
			 time_t when)
{
	if (!offpeak_e4 || when <= 0)
		return peak_e4;
	return tariff_mask_cheap(mask, when) ? offpeak_e4 : peak_e4;
}

// ---- forecast JSON (only the two documented shapes) ----

static const char *skip_ws(const char *p)
{
	while (p && *p && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
		p++;
	return p;
}

static const char *parse_string(const char *p, char *out, size_t len)
{
	size_t n = 0;

	p = skip_ws(p);
	if (*p != '"')
		return NULL;
	p++;
	while (*p && *p != '"') {
		char c = *p++;

		if (c == '\\') {
			if (!*p)
				return NULL;
			c = *p++;
			if (c == 'n') c = '\n';
			else if (c == 't') c = '\t';
		}
		if (out && n + 1 < len)
			out[n++] = c;
	}
	if (*p != '"')
		return NULL;
	if (out && len)
		out[n] = 0;
	return p + 1;
}

static const char *parse_number(const char *p, double *out)
{
	char *end;
	double v;

	p = skip_ws(p);
	if (!*p || !strchr("+-0123456789", *p))
		return NULL;
	v = strtod(p, &end);
	if (end == p)
		return NULL;
	*out = v;
	return end;
}

static const char *parse_time(const char *p, uint32_t *out)
{
	double d;

	p = skip_ws(p);
	if (*p == '"') {
		char buf[40];
		const char *q = parse_string(p, buf, sizeof(buf));
		time_t t;

		if (!q || !sched_parse_time(buf, &t) || t < 0)
			return NULL;
		*out = (uint32_t)t;
		return q;
	}
	p = parse_number(p, &d);
	if (!p || d < 0 || d > 4294967295.0)
		return NULL;
	*out = (uint32_t)d;
	return p;
}

static int32_t eur_to_e4(double v)
{
	if (!isfinite(v) || v < -10000.0 || v > 10000.0)	// -1..+1 EUR per token guard, real tariffs inside
		return 0;
	return (int32_t)llround(v * 10000.0);
}

static int slot_cmp(const void *a, const void *b)
{
	const struct tariff_slot *x = a, *y = b;

	return x->start < y->start ? -1 : x->start > y->start ? 1 : 0;
}

static bool forecast_parse(const char *json, uint32_t now, struct tariff_forecast *f, double *vals)
{
	uint32_t start = 0, step = 3600;
	bool have_start = false, have_prices = false;
	const char *p = skip_ws(json);

	memset(f, 0, sizeof(*f));
	f->updated_unix = now;
	if (!p || *p != '{')
		return false;
	p++;
	for (;;) {
		char key[24];
		const char *q = skip_ws(p);

		q = parse_string(q, key, sizeof(key));
		if (!q)
			return false;
		q = skip_ws(q);
		if (*q != ':')
			return false;
		q = skip_ws(q + 1);
		if (!strcmp(key, "start")) {
			q = parse_time(q, &start);
			if (!q)
				return false;
			have_start = true;
		} else if (!strcmp(key, "step")) {
			double d;

			q = parse_number(q, &d);
			if (!q || d < 300 || d > 3600)
				return false;
			step = (uint32_t)d;
		} else if (!strcmp(key, "prices")) {
			if (*q != '[')
				return false;
			q++;
			have_prices = true;
			if (skip_ws(q)[0] == ']')
				return false;
			if (skip_ws(q)[0] == '{') {
				for (;;) {
					uint32_t st = 0;
					double pr = 0;
					bool hs = false, hp = false;

					q = skip_ws(q);
					if (*q != '{')
						return false;
					q++;
					for (;;) {
						char k[24];

						q = parse_string(skip_ws(q), k, sizeof(k));
						if (!q || !(q = skip_ws(q)) || *q != ':')
							return false;
						q = skip_ws(q + 1);
						if (!strcmp(k, "start")) {
							q = parse_time(q, &st);
							hs = true;
						} else if (!strcmp(k, "price")) {
							q = parse_number(q, &pr);
							hp = true;
						} else {
							return false;
						}
						if (!q)
							return false;
						q = skip_ws(q);
						if (*q == ',') {
							q++;
							continue;
						}
						if (*q == '}') {
							q++;
							break;
						}
						return false;
					}
					if (!hs || !hp || f->count >= TARIFF_SLOTS_MAX)
						return false;
					f->slots[f->count++] = (struct tariff_slot){ .start = st, .price_e4 = eur_to_e4(pr) };
					q = skip_ws(q);
					if (*q == ',') {
						q++;
						continue;
					}
					if (*q == ']') {
						q++;
						break;
					}
					return false;
				}
				if (!f->count)
					return false;
				for (unsigned i = 0; i < f->count; i++)
					f->slots[i].end = i + 1 < f->count ? f->slots[i + 1].start : f->slots[i].start + step;
			} else {
			
				for (;;) {
					double v;

					q = parse_number(q, &v);
					if (!q || f->count >= TARIFF_SLOTS_MAX)
						return false;
					vals[f->count++] = v;
					q = skip_ws(q);
					if (*q == ',') {
						q++;
						continue;
					}
					if (*q == ']') {
						q++;
						break;
					}
					return false;
				}
				if (!have_start || !f->count)
					return false;
				for (unsigned i = 0; i < f->count; i++) {
					f->slots[i].start = start + i * step;
					f->slots[i].end = f->slots[i].start + step;
					f->slots[i].price_e4 = eur_to_e4(vals[i]);
				}
			}
		} else {
			return false;
		}
		p = skip_ws(q);
		if (*p == ',') {
			p++;
			continue;
		}
		if (*p == '}') {
			p++;
			break;
		}
		return false;
	}
	if (!have_prices || !f->count || *skip_ws(p))
		return false;
	qsort(f->slots, f->count, sizeof(f->slots[0]), slot_cmp);
	for (unsigned i = 0; i < f->count; i++)
		if (f->slots[i].end <= f->slots[i].start)
			return false;
	return true;
}


bool tariff_forecast_parse(const char *json, uint32_t now, struct tariff_forecast *out)
{
	struct tariff_forecast *f = calloc(1, sizeof(*f));
	double *vals = malloc(TARIFF_SLOTS_MAX * sizeof(*vals));
	bool ok;

	if (!f || !vals) {
		free(f);
		free(vals);
		return false;
	}
	ok = forecast_parse(json, now, f, vals);
	if (ok)
		*out = *f;
	free(f);
	free(vals);
	return ok;
}

// ---- cheapest start ----

static bool mask_cost(const uint8_t mask[TARIFF_MASK_BYTES], time_t s, uint32_t dur, int64_t *cost)
{
	time_t t = s, end = s + (time_t)dur;
	int64_t peak = 0;

	while (t < end) {
		struct tm tm;
		time_t next;
		long chunk, left;

		if (!localtime_r(&t, &tm))
			return false;
		chunk = 3600L - (tm.tm_min * 60L + tm.tm_sec);
		if (chunk <= 0)
			chunk = 1;
		left = (long)(end - t);
		if (chunk > left)
			chunk = left;
		if (!tariff_mask_cheap(mask, t))
			peak += chunk;
		t += chunk;
		next = t;
		(void)next;
	}
	*cost = peak;
	return true;
}

static bool forecast_cost(const struct tariff_forecast *f, time_t s, uint32_t dur, int64_t *cost)
{
	time_t t = s, end = s + (time_t)dur;
	int64_t total = 0;

	while (t < end) {
		bool found = false;

		for (unsigned i = 0; i < f->count; i++) {
			const struct tariff_slot *sl = &f->slots[i];
			time_t a, b;

			if (t < (time_t)sl->start || t >= (time_t)sl->end)
				continue;
			a = t;
			b = (time_t)sl->end < end ? (time_t)sl->end : end;
			total += (int64_t)sl->price_e4 * (int64_t)(b - a);
			t = b;
			found = true;
			break;
		}
		if (!found)
			return false;
	}
	*cost = total;
	return true;
}

bool tariff_cheapest_start(const struct tariff_plan *plan, time_t now, time_t deadline, uint32_t duration_s,
			   time_t *start)
{
	time_t first, last, s, best_t = 0;
	int64_t best = 0;
	bool found = false;

	if (!plan || !duration_s || deadline <= now + (time_t)duration_s)
		return false;
	first = ((now + 59) / 60) * 60;
	last = deadline - (time_t)duration_s;
	last = (last / 60) * 60;
	while (last > first && sched_planned_finish(last, duration_s) > deadline)
		last -= 60;
	if (last < first)
		return false;
	for (s = first; s <= last; s += 60) {
		int64_t cost;

		if (sched_planned_finish(s, duration_s) > deadline)
			continue;
		if (plan->source == TARIFF_SOURCE_TWO) {
			if (!mask_cost(plan->mask, s, duration_s, &cost))
				continue;
		} else if (plan->source == TARIFF_SOURCE_MQTT) {
			if (!forecast_cost(&plan->fc, s, duration_s, &cost))
				continue;
		} else {
			return false;
		}
		if (!found || cost <= best) {
			found = true;
			best = cost;
			best_t = s;
		}
	}
	if (found && start)
		*start = best_t;
	return found;
}
