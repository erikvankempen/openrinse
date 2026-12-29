#include <string.h>

#include "esp_log.h"
#include "esp_partition.h"
#include "nvs.h"

#include "hist_store.h"

static const char *TAG = "hist";
#define NVS_NS		"openrinse"
#define STATS_KEY	"stats"

static const esp_partition_t *part;

static bool p_read(void *ctx, uint32_t addr, void *buf, size_t len)
{
	(void)ctx;
	if (!part || addr + len > HIST_SECTORS * HIST_SECTOR_SIZE)
		return false;
	return esp_partition_read(part, addr, buf, len) == ESP_OK;
}

static bool p_write(void *ctx, uint32_t addr, const void *buf, size_t len)
{
	(void)ctx;
	if (!part || addr + len > HIST_SECTORS * HIST_SECTOR_SIZE)
		return false;
	return esp_partition_write(part, addr, buf, len) == ESP_OK;
}

static bool p_erase(void *ctx, uint32_t addr, size_t len)
{
	(void)ctx;
	if (!part || addr + len > HIST_SECTORS * HIST_SECTOR_SIZE)
		return false;
	return esp_partition_erase_range(part, addr, len) == ESP_OK;
}

static const struct hist_io io = { .read = p_read, .write = p_write, .erase = p_erase };

bool hist_store_init(void)
{
	part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
	if (!part) {
		ESP_LOGE(TAG, "no storage partition for history");
		return false;
	}
	if (part->size < HIST_SECTORS * HIST_SECTOR_SIZE) {
		ESP_LOGE(TAG, "storage partition too small: %u", (unsigned)part->size);
		part = NULL;
		return false;
	}
	return true;
}

const struct hist_io *hist_store_io(void)
{
	return part ? &io : NULL;
}

bool hist_store_stats_load(struct hist_stats *s)
{
	nvs_handle_t h;
	size_t len = sizeof(*s);
	bool ok = false;

	if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
		ok = nvs_get_blob(h, STATS_KEY, s, &len) == ESP_OK && len == sizeof(*s) && hist_stats_valid(s);
		nvs_close(h);
	}
	if (!ok)
		hist_stats_init(s);
	return ok;
}

bool hist_store_stats_save(const struct hist_stats *s)
{
	nvs_handle_t h;
	esp_err_t err;

	if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
		return false;
	err = nvs_set_blob(h, STATS_KEY, s, sizeof(*s));
	if (err == ESP_OK)
		err = nvs_commit(h);
	nvs_close(h);
	return err == ESP_OK;
}
