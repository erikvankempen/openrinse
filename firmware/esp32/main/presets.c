#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "cycles.h"
#include "presets.h"

void presets_clear(struct presets *p)
{
	memset(p, 0, sizeof(*p));
}

bool preset_name_clean(const char *in, char out[PRESET_NAME_MAX + 1])
{
	const unsigned char *s = (const unsigned char *)in, *e;
	size_t o = 0;

	if (!in)
		return false;
	while (*s == ' ')
		s++;
	e = s + strlen((const char *)s);
	while (e > s && e[-1] == ' ')
		e--;
	if (e == s)
		return false;
	while (s < e) {
		if (*s < 0x80) {
			unsigned char c = *s++;
			if (c < 0x20 || c == 0x7f || c == ';' || c == ',')
				return false;
			if (o + 1 > PRESET_NAME_MAX)
				return false;
			out[o++] = (char)c;
		} else if (*s == 0xc2 && s + 1 < e && s[1] >= 0xa0) {
			if (o + 2 > PRESET_NAME_MAX)
				return false;
			out[o++] = (char)*s++;
			out[o++] = (char)*s++;
		} else if (*s == 0xc3 && s + 1 < e && s[1] >= 0x80 && s[1] <= 0xbf) {
			if (o + 2 > PRESET_NAME_MAX)
				return false;
			out[o++] = (char)*s++;
			out[o++] = (char)*s++;
		} else {
			return false;
		}
	}
	out[o] = 0;
	return o > 0;
}

bool presets_decode(const char *text, struct presets *out)
{
	const char *p = text;

	presets_clear(out);
	if (!text || !*text)
		return true;
	while (*p) {
		char name[PRESET_NAME_MAX + 1], clean[PRESET_NAME_MAX + 1];
		unsigned min, temp;
		int used = 0;
		const char *end = strchr(p, ';');
		size_t len = end ? (size_t)(end - p) : strlen(p);

		if (out->count >= PRESET_MAX || len >= PRESETS_BUF_MAX)
			goto bad;
		if (sscanf(p, "%u,%u,%16[^;]%n", &min, &temp, name, &used) != 3 ||
		    (size_t)used != len || !preset_name_clean(name, clean) ||
		    !custom_valid((uint8_t)min, (uint8_t)temp)) {
			goto bad;
		}
		out->p[out->count].minutes = (uint8_t)min;
		out->p[out->count].temp_c = (uint8_t)temp;
		strcpy(out->p[out->count].name, clean);
		out->count++;
		if (!end)
			break;
		p = end + 1;
	}
	return true;
bad:
	presets_clear(out);
	return false;
}

bool presets_encode(const struct presets *in, char *buf, size_t len)
{
	size_t n = 0;

	if (!len)
		return false;
	for (unsigned i = 0; i < in->count && i < PRESET_MAX; i++) {
		int w = snprintf(buf + n, len - n, "%s%u,%u,%s", i ? ";" : "", in->p[i].minutes,
				 in->p[i].temp_c, in->p[i].name);

		if (w < 0 || (size_t)w >= len - n)
			goto bad;
		n += (size_t)w;
	}
	if (n > PRESETS_BUF_MAX)
		goto bad;
	return true;
bad:
	if (len)
		buf[0] = 0;
	return false;
}

int presets_upsert(struct presets *p, int index, const char *name, uint8_t minutes, uint8_t temp_c)
{
	char clean[PRESET_NAME_MAX + 1];

	if (!preset_name_clean(name, clean) || !custom_valid(minutes, temp_c))
		return -1;
	if (index >= 0) {
		if (index >= p->count)
			return -1;
	} else {
		if (p->count >= PRESET_MAX)
			return -1;
		index = p->count++;
	}
	p->p[index].minutes = minutes;
	p->p[index].temp_c = temp_c;
	strcpy(p->p[index].name, clean);
	return index;
}

bool presets_delete(struct presets *p, int index)
{
	if (index < 0 || index >= p->count)
		return false;
	for (int i = index; i + 1 < p->count; i++)
		p->p[i] = p->p[i + 1];
	p->count--;
	return true;
}
