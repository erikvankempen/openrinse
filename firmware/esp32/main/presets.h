// Saved custom-cycle presets: compact codec stored in one internal settings string.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PRESET_MAX		6
#define PRESET_NAME_MAX		16
#define PRESETS_BUF_MAX		191

struct preset {
	char name[PRESET_NAME_MAX + 1];
	uint8_t minutes;
	uint8_t temp_c;
};

struct presets {
	uint8_t count;
	struct preset p[PRESET_MAX];
};

// Validates/trims a name into out (NUL terminated); false when empty, too long, unsupported char or separator.
bool preset_name_clean(const char *in, char out[PRESET_NAME_MAX + 1]);
void presets_clear(struct presets *p);
// False for malformed data; out is cleared on failure.
bool presets_decode(const char *text, struct presets *out);
// False if the result does not fit in len; buf is always NUL terminated when len > 0.
bool presets_encode(const struct presets *in, char *buf, size_t len);
// Returns the stored index, or -1 on error. index < 0 appends; existing index updates in place.
int presets_upsert(struct presets *p, int index, const char *name, uint8_t minutes, uint8_t temp_c);
// True when an index was removed.
bool presets_delete(struct presets *p, int index);
