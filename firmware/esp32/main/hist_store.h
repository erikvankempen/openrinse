// Storage binding for the history ring and stats blob (ESP partition / NVS).
#pragma once

#include <stdbool.h>

#include "history.h"

bool hist_store_init(void);
const struct hist_io *hist_store_io(void);
bool hist_store_stats_load(struct hist_stats *s);
bool hist_store_stats_save(const struct hist_stats *s);
