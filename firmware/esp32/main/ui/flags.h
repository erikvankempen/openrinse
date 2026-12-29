// Language selection flags (RGB565, 28x18, drawn from flash in the segmented setting row).
#pragma once

#include "lvgl.h"
#include "uistrings.h"

#define LANG_FLAG_W	28
#define LANG_FLAG_H	18

extern const lv_image_dsc_t flag_gb, flag_fr, flag_de, flag_nl, flag_es, flag_it;
// Indexed by enum lang (en, fr, de, nl, es, it)
extern const lv_image_dsc_t *const lang_flags[LANG_COUNT];
