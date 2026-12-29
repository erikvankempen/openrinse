# Bob features Implementation Plan

> **For agentic workers:** execute task-by-task. Spec: `docs/superpowers/specs/2026-12-29-bob-features-design.md`.

**Goal:** Native maintenance tracking, cycle history with running totals, saved custom presets, tariff-aware scheduling (two-tariff grid + MQTT day-ahead prices), health trends, and a recalibrated energy model for OpenRobert.

**Architecture:** Pure host-tested C modules for history codec/ring, health, presets and tariff logic; a 1 Hz monitor task for cycle capture and health sampling; raw flash ring in the unused `storage` partition plus an NVS stats blob; new settings/commands/events; HTTP API, web UI and MQTT/HA surfaces; small device UI additions. No STM32 or link protocol change.

**Tech Stack:** C (ESP-IDF 6.0.1 / LVGL 9.2.2 on target; host C11 test suite), cJSON, plain HTML/JS web UI, NVS/flash partition APIs.

## Global Constraints

- Append-only enums used in stored/logged data: `CMD_*`, `CMD_ERR_*`, `EV_*`, `EVLOG_SET_*`, `enum cycle_id` untouched. New `enum schedule_mode` value appended.
- Settings live by NVS key; add new rows without renaming/moving existing rows.
- Do not change the STM32 power-board firmware or link protocol.
- No new ESP-IDF component dependency.
- All new on-device labels/hints in en/fr/de/nl/es/it; web UI strings in the embedded `TX` maps for fr/de/nl/es/it (English keys in markup).
- Device text limits: `SHORT_MAX` 40 bytes on cycle caption; `lay_big` digits/`:./-` only.
- `Custom` remains the last built-in cycle in `order[]`; Device presets sit before it.
- Version stays `0.4.8.5-Erik` until release.
- Record analysis/design calls in code comments; keep README updated at the end.

## Review Focus

- History ring wrap and power loss: boot scans newest record, append never corrupts existing records, clearing history erases only the 64 KiB ring and zeroes totals (maintenance separate).
- No double counting: a cycle is recorded once at its CYCLE_END; cancelled/faulted runs never enter totals/maintenance; tank fill/drain excluded.
- Health: no warning during the first ~3 comparable runs; one noisy bath cannot trigger; clearing history resets the baseline.
- Tariff: off by default; two-tariff mask uses Monday-first local hours; DST handled via localtime; forecast parser rejects malformed/expired data without corrupting existing forecast; cheapest start shows finish ≤ deadline and refuses cleanly (`CMD_ERR_TARIFF`) when no slot works; existing Start at/Finish at unchanged.
- Settings: existing cycles/scheduling/DND logic unchanged; new default settings preserve current behaviour.
- Web UI: API JSON parse failure must not blank a tab; XML/HTML escaping not needed beyond existing helpers; all new labels translated in TX maps.
- Device UI: same LVGL memory budget (48 KB), no new large fonts; menu `ITEMS_MAX` sizing covers presets; existing screens unaffected.

---

### Task 1: Energy model recalibration

Files: `firmware/esp32/main/cycles.h`, `cycles.c`, `firmware/stm32/test/test_cycle.c`, README (consumption comments), skill reference note after verify.

- [ ] Update constants in `cycles.c`: `EST_HEATER_W 1000.0`, `EST_BATH_WH_PER_K 5.4`, `EST_BATH_LOSS_W_K 6.0`, `EST_INLET_C 20.0`, `EST_FIRST_C 20.0`, keep dry 3.8/7.0, add `EST_PUMP_W 35.0` and `EST_PULSE_W 20.0`.
- [ ] In `estimate_energy_wh()` add pump energy for `LINK_PH_BATH` and `LINK_PH_BATH_PULSED` (including `HEAT_ONCE` paths).
- [ ] Add pure `uint32_t cycle_cost_e4(const struct cycle_sel *s, uint32_t energy_price_e4, uint32_t detergent_price_e4)` = `wh * energy_price_e4 / 1000 + detergent_price_e4 * doses` and `uint16_t cycle_cost_cents(...)` rounding e4 to cents; use from `layout.c` caption.
- [ ] Recompute `cycles[].energy_wh` for all fixed cycles from the STM32 recipe phases with the new model (compute each from the recipe; expect Efficient ≈354 Wh, Eco literal `HEAT_ONCE` result ≈450 Wh; round per existing table convention) and update the table comment.
- [ ] Update `test_cycle.c` expectations (`cycle_estimates`) for all fixed cycles and Custom presets; add a check for Efficient ≈350–360 Wh and Custom 40/70 model value.
- [ ] Run host suite; commit.

### Task 2: History, stats and health pure modules + tests

Files: create `firmware/esp32/main/history.h`, `history.c`, `health.h`, `health.c`; create `firmware/stm32/test/test_history.c`, `test_health.c`; modify `firmware/stm32/test/CMakeLists.txt`, `test_main.c`.

- [ ] Define `struct hist_rec` (64 bytes exactly: 64 records per 4096-byte sector, 1,024 records in 64 KiB): magic/version, seq, start_unix, duration_s, energy_wh, water_ml, cost_e4, prefill_s (0xffff unknown), heat_rate_c (0.01 K/min, 0xffff unknown), cycle_id, custom minutes/temp, source, end_reason, fault, flags, CRC16. Static assert size; encode/decode with CRC using `link_crc16`.
- [ ] Pure ring bookkeeping: logical slot count (`sectors * 64`), slot→(sector, offset), append pointer and wrap; newest-selection by scanning slots for valid records (host fake flash); append callback contract and wrap behaviour.
- [ ] Pure stats struct encode/decode (version + CRC) for totals (`cycles`, `water_ml`, `energy_wh`, `cost_e4`), maintenance (`count`, `reset_unix`, `due_logged`), health warning bitmask; init/update helpers; add cycle totals only on DONE real cycles (exclude TANK/DRAIN/START_FAILED; cancelled/aborted record but no totals).
- [ ] Pure health evaluation: `health_eval(const struct health_sample *samples, unsigned n, struct health_result *out)` with median baselines and the valid-sample streak / fault-count rules from the spec; warning bit values (heat/fill/fault); skip invalid samples, count only `LINK_END_ABORTED` for fault rule.
- [ ] Host tests: record roundtrip/CRC/truncation/corruption; ring wrap, sector boundary skip, newest selection; stats roundtrip and counting; health thresholds incl. warmup period, median, consecutive requirement, unknown values, fault rule. Register tests in `test_main.c`.
- [ ] Run host suite; commit.

### Task 3: Preset codec + tariff engine (pure) + tests

Files: create `firmware/esp32/main/presets.h`, `presets.c`, `tariff.h`, `tariff.c`; create `firmware/stm32/test/test_presets.c`, `test_tariff.c`; modify test CMake/test_main.

- [ ] `presets.c`: decode/encode up to 6 presets from/to the compact string (name 1..16 UTF-8 bytes limited to printable ASCII + Latin-1, no `;`/`,`/control, trimmed, code-point boundary; minutes/temp valid via `custom_valid`); `preset_get`, `preset_set` (create/update by index), `preset_delete`; pure API returns count/error.
- [ ] `tariff.c`: mask parse/format/validate (42 lowercase/uppercase hex chars, 168 bits, Monday 00 first, MSB-first bit order), `tariff_mask_cheap(mask, time_t)` via localtime (day 0=Sunday → map Monday-first), forecast struct (up to 96 slots `{start, price_e4}` where price_e4 is EUR/kWh ×10000; JSON parsing accepts EUR floats like 0.3529 and lives in `tariff.c` with cJSON or in `mqtt.c`/`api.c` if cJSON is not in the host build), `tariff_cheapest_start(source, mask, forecast, now, deadline, duration_s, &start)` per spec (minute-aligned, finish ≤ deadline via `sched_planned_finish`, latest tie-break, full forecast coverage; returns false no slot).
- [ ] Host tests: preset codec roundtrip/max/rejections; mask bit/week/format; forecast scoring with hourly and 15-min slots; cheapest picks cheap window, crosses peak correctly, respects deadline rounding, latest tie, rejects uncovered/past deadline, negative prices; DST/local time via setting `TZ` in test (or deterministic helper).
- [ ] Run host suite; commit.

### Task 4: Settings schema, evlog, commands

Files: `settings.h`, `settings.c`, `evlog.h`, `evlog.c`, `commands.h`, `commands.c`, `schedule.h`/`schedule.c`, `mqtt_ha.h` (availability), `api.c` command table if needed.

- [ ] Pricing precision (§1b): change `SET_ENERGY_PRICE` / `SET_DETERGENT_PRICE` to e4 units (max 100000, new NVS keys `energy_pr4`/`det_pr4`), load-migrate old NVS keys ×100 once when the new key is absent, update hints/labels in all languages to €/kWh and €/dose; web settings render decimal euro fields later (task 8).
- [ ] Settings appended:
  - `SET_MAINT_INTERVAL` (`maintenance_interval`, uint, remote, 0..250, def 20, group Maintenance, label/hint strings)
  - `SET_TARIFF_SOURCE` (`tariff_source`, enum off/two_tariff/day_ahead, remote, def 0, group Tariff, labels/hints)
  - `SET_TARIFF_CHEAP_HOURS` (`tariff_cheap_hours`, string length 0..42, remote, default 42 zeros, validation hex, group Tariff)
  - `SET_CUSTOM_PRESETS` (`custom_presets`, string 0..191, internal, default "")
  Append `EVLOG_SET_*` ids and `defs[]` log ids; add group/label/hint `str_id`s to `uistrings.h/c` and translate in all five language files.
- [ ] `evlog.h`: append `EV_CYCLE_END`, `EV_MAINT_DUE`, `EV_MAINT_RESET`, `EV_HEALTH_WARN`, `EV_TARIFF_FORECAST`, `EV_HISTORY_CLEAR`, `EV_PRESETS_CHANGE`; add human names/format handling in `evlog.c`.
- [ ] `commands.h/c`: append `CMD_MAINT_RESET` and result `CMD_ERR_TARIFF`; add strings in `cmd_res_str`/`cmd_type_str`. Allow `CMD_MAINT_RESET` from all sources; call stats reset + evlog. Register `{"maintenance_reset", CMD_MAINT_RESET}` in API/MQTT command tables (API table task 6, MQTT task 7).
- [ ] `schedule.h/c`: append `SCHEDULE_CHEAPEST` to `enum schedule_mode`; keep `sched_planned_start` for START/FINISH; add documented helper or just compute cheapest start in commands using `tariff.c`.
- [ ] `commands.c`: for `CMD_SCHEDULE` with mode CHEAPEST, require tariff source configured and compute start via `tariff_cheapest_start(...)` using current time, target deadline, `cycle_duration_s`; on failure return `CMD_ERR_TARIFF`; otherwise continue existing fill/hold/persistence path. `params_valid()` accepts the new mode. Ensure the hold stores the computed epoch; existing `wait_tick` unchanged.
- [ ] Stub syntax-check modified ESP files; update any settings-schema tests if present; commit.

### Task 5: Flash ring, NVS stats, monitor task, command hooks

Files: create `firmware/esp32/main/hist_store.c` (ESP backend), `monitor.c`, `monitor.h`; modify `main.c`, `commands.c`, `api.c`/`mqtt.c` init as needed, `CMakeLists.txt`.

- [ ] `hist_store`: bind `history.c` ring to `esp_partition_find_first(DATA, ANY, "storage")` offset 0, 16 sectors (64-byte records, 1,024 slots); implement read/write/erase callbacks; load newest on init; NVS stats blob (`openrinse`/`stats`) load/save with error logging; implement history clear (erase 16 sectors, zero totals, reset baseline).
- [ ] `monitor.c`: 1 Hz task (3072 B stack, `PRIO_*` existing convention, CORE_APP) started after `settings_init`/`linkm_start` in `main.c`. Maintain RAM snapshot of stats + last 16 health samples; expose thread-safe getters/setters (`monitor_stats`, `monitor_cycle_note_start`, `monitor_health_eval` etc.).
- [ ] Cycle capture: `monitor_note_start(&sel, src)` called from `commands.c` `launch()` on successful start (only for real CMD_START; store pending sel/start epoch/src). Fallback: if running detected without pending (ESP reset mid-cycle), derive fixed cycle id from `link.recipe`, custom unknown.
- [ ] Monitor detects CYCLE_END via `linkm_snapshot` (`cycle_ends` change + `end_reason`, `end_active_s`), builds `hist_rec` only for real wash cycles (skip TANK/DRAIN recipes and `LINK_END_START_FAILED`; record cancelled/aborted without totals), (cycle/params, start/duration, source, result, fault, estimated energy/water/cost via cycles helpers, health metrics), appends ring record, updates stats totals and maintenance counter (DONE and non-tank/drain), evaluates maintenance due log (`EV_MAINT_DUE` once), evaluates health and logs `EV_HEALTH_WARN` on bit change, writes stats blob, bumps a stats sequence for MQTT.
- [ ] Health sampling in monitor: heater-on segment accumulation (`outputs & LINK_OUT_HEATER`, temp_dc, BATH/BATH_PULSED, ≥60 s), prefill seconds (PREFILL start → tank full), fault/end info; reset per cycle.
- [ ] `maintenance_reset` handler (from commands): zero count, set reset_unix, clear due_logged, log, persist.
- [ ] Ensure history clear resets ring/totals/baseline; `/api/history/clear` calls monitor/store.
- [ ] Update CMake source list; host suite unchanged; stub syntax-check; commit.

### Task 6: HTTP API

Files: `api.c`, `api.h`, `status.c`/`status.h` as needed, `web.c` route registration.

- [ ] `GET /api/history?n=20` (clamp 1..100; default 20): stream/build JSON `{totals:{cycles,water_ml,energy_wh,cost_e4}, maintenance:{cycles,interval,due,last_reset_unix}, health:{warning,issues,heat_rate_c,baseline_heat_rate_c,prefill_s,baseline_prefill_s}, records:[... newest first ...]}`. Fields for record: start_unix, duration_s, cycle key/name, minutes/temp for custom, result string, energy_wh, water_ml, cost_e4, source, fault. Ensure cJSON-free memory limits; build on heap; free.
- [ ] `POST /api/maintenance_reset` (or command auto-router via `commands[]` row) uses `CMD_MAINT_RESET`.
- [ ] `POST /api/history/clear` (auth, JSON) calls monitor/store clear; return `{ok:true}`; log `EV_HISTORY_CLEAR`.
- [ ] `GET /api/presets` and `POST /api/presets` (actions save/delete, validation, persist via settings string, log `EV_PRESETS_CHANGE`, return updated list or error).
- [ ] `GET /api/tariff`: returns source, cheap mask, forecast slots (`start`, `price_ct_kwh`) valid count/age, and maybe next slots; used by web/hints. (Settings save path already handles source/mask.)
- [ ] `POST /api/schedule` accepts `"cheapest": true` with `finish_unix`; builds `CMD_SCHEDULE` with `SCHEDULE_CHEAPEST`; returns `CMD_ERR_TARIFF` message on failure; existing start_unix/finish_unix behavior unchanged.
- [ ] Register routes in `api_register()`; syntax-check; commit.

### Task 7: MQTT + Home Assistant discovery

Files: `mqtt.c`, `mqtt_ha.c`, `mqtt_ha.h`, `status.c` (stats JSON builder or new `stats_json`), `firmware/stm32/test/test_mqtt_ha.c`, `test_mqtt_ha.c`/`test_*.c` as appropriate.

- [ ] Add `cmd/maintenance_reset` handler/table entry; `cmd/schedule_cheapest` handler like `schedule_finish` with mode CHEAPEST.
- [ ] Add `cmd/prices` subscription handling in `mqtt.c` `command()` before command lookup: accept payload up to `MQTT_PAYLOAD_MAX` (increase RX storage if needed or dedicated 1024 buffer); exempt this topic from the general drop of retained inbound messages; parse via `tariff`/cJSON into a **replacement** forecast (valid message replaces all slots), validate; log `EV_TARIFF_FORECAST` on accepted/rejected (code only, avoid log spam); ignore stale gracefully.
- [ ] Publish retained `~/stats` JSON on connect and whenever monitor stats sequence changes (like state publishing): totals, maintenance, health, last cycle summary. Ensure state JSON remains unchanged/within 1024 bytes.
- [ ] `mqtt_ha.c`: add entities (using a `STATS(tpl)` macro with `"stat_t":"~/stats"`): sensors `cycles_total`, `water_total` (L, total_increasing), `energy_total` (kWh, energy class, total_increasing), `cost_total` (€, value `cost_e4/10000`), `maintenance_cycles`, `heating_rate` (K/min, diagnostic), `fill_time` (s, diagnostic); binary sensors `maintenance_due`, `health_warning`; button `maintenance_reset` (`CMD("maintenance_reset")`, icon broom/water). Update entity count to 26 and `test_mqtt_ha.c` payload/topic/count expectations; add tests for stats templates and new commands if applicable.
- [ ] Update `mqtt_ha.h` availability constants if needed; no new availability topic for maintenance reset (allowed anytime) unless tests dictate.
- [ ] Run host suite; commit.

### Task 8: Web UI (index.html + TX translations)

Files: `firmware/esp32/main/web/index.html` (single file; HTML + CSS + JS + TX maps), `web.c` not needed.

- [ ] Add History nav link/section: load `/api/history?n=20`, render totals, maintenance progress + Reset button (`/api/maintenance_reset`), health warning list/metrics, recent-runs table, Clear history button (confirm → `/api/history/clear`), Refresh; handle offline/errors gracefully.
- [ ] Control tab: presets card (list from `/api/presets`, Start → `/api/start` custom, Edit populates form, Delete, Save/Create); extend delayed-start mode select with “Cheapest by” sending `{cycle, cheapest:true, finish_unix}` and showing planned start/finish from response; keep existing modes.
- [ ] Settings tab: special-case `tariff_cheap_hours` in `field()` as a 7×24 grid (Mon..Sun, hours 00..23, toggles) serializing the 42-char hex mask into the existing setting form save; special-case `energy_price` and `detergent_price` as decimal euro inputs (step 0.0001, four decimals, value = e4/10000, posted as rounded e4 integer), `cur()` comparing numeric strings correctly; tariff source enum renders via schema; show `/api/tariff` forecast status line near the grid (“Day-ahead prices: N slots, updated …” / “No price data”); History/Health cost display converts e4 to € with two decimals (total precision kept in e4).
- [ ] Add new strings to English markup and to `TX` maps for fr/de/nl/es/it (presets, history, maintenance, health, tariff grid, cheapest mode, errors); preserve existing style/helpers.
- [ ] Extract `<script>` and `node --check`; run existing web harness or quick local mock to verify rendering of new sections and non-blank tabs; commit.

### Task 9: Device UI + translations

Files: `ui/scr_idle.c`, `ui/scr_settings.c`, `ui/layout.c` maybe, `uistrings.h/c` + `uistrings_fr/de/nl/es_/it.c`, `ui.c`/CMake if new files, `presets.c` getters.

- [ ] `scr_idle.c`: extend item enum/array for preset items (fixed range before `ITEMS_MAX`); `items()` inserts each valid preset item immediately before `CYC_CUSTOM`; `position()` fallback unchanged; `key()` on preset item starts custom cycle with preset minutes/temp (`start_cycle`); render preset tile: custom icon, preset name as title, custom cycle description/chips/estimate using its sel (no overline or `S_PRESET` label); `ITEMS_MAX` array sizing updated. Ensure preset names wrap/fit as existing cycle names; verify via sim.
- [ ] Idle maintenance reminder: when `stats_due()` and door closed, `lay_meta(ICON_WARN, "%s", str(S_MAINT_DUE))` (door/wifi precedence per spec); add strings in six languages.
- [ ] Settings → Maintenance submenu: add Reset filter counter item with count detail and Reset/Cancel confirmation (`lay_options`), calling `CMD_MAINT_RESET`; add strings in six languages; keep Maintenance/Flush/Drain order and layout list sizes valid.
- [ ] Add `S_MAINT_DUE`, `S_MAINT_RESET`, `S_MAINT_RESET_CONFIRM`/progress format, `S_PRESET`, settings labels/hints/groups, enum labels for tariff source to all six language tables (`uistrings*.c`). Check escaped/UTF-8 lengths.
- [ ] Host sim screenshots (48 KB LVGL config) for idle with presets before Custom, idle maintenance due meta, maintenance reset confirm, settings labels; vision check text/overflow; syntax-check UI files; commit.

### Task 10: README, tests and final verification

Files: `README.md`, skill `openrinse-bob` references (`consumption-estimates.md` update), test CMake/TESTS as used.

- [ ] README Features: document maintenance counters, history/totals web + HA, presets, tariff settings/grid, MQTT day-ahead payload/topic and Cheapest-by, health warnings with limits, recalibrated estimates. Mention no device tariff UI.
- [ ] Run full host suite (ASan/UBSan), stub syntax checks for all touched ESP files not in host suite, web script `node --check`, installer `node --check` + `node --test`.
- [ ] Verify energy model against measured Efficient numbers in tests; ensure test count updated and no stale expectations.
- [ ] Update skill reference consumption estimates with the new constants/measurement note; commit docs + final code.
