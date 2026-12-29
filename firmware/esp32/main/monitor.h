// 1 Hz monitor: cycle capture into history, maintenance counters and health rollups.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "cycles.h"
#include "health.h"
#include "history.h"

void monitor_init(void);
void monitor_note_start(const struct cycle_sel *sel, uint8_t src);
void monitor_maintenance_reset(uint8_t src);
void monitor_history_clear(uint8_t src);
void monitor_snapshot(struct hist_stats *st, struct health_result *hr, uint16_t *interval, bool *due);
unsigned monitor_latest(struct hist_rec *out, unsigned n);
uint32_t monitor_seq(void);
