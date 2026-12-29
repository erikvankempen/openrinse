// Cycle watermark art for compact cycle screens (RGB565, drawn from flash).
#pragma once

#include "lvgl.h"

struct cycle_icon_art {
	const char *icon;
	const lv_image_dsc_t *img;
	int16_t x;
	int16_t y;
};

const struct cycle_icon_art *cycle_icon_art(const char *icon);
