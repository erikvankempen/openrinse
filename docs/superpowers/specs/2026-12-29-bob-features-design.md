# Bob features: maintenance, history, presets, tariff scheduling, health, energy model

## Intent

Extend the OpenRobert fork on the ESP32 display board with the next set of useful
household features, without changing the STM32 power-board firmware or the link
protocol:

1. Native maintenance tracking (the existing Home Assistant 20-cycle filter/pad
   reminder moves into firmware).
2. Cycle history and running totals (water, energy, cost) in the web UI and HA.
3. Saved custom presets.
4. Tariff-aware delayed start, with a Dutch-friendly two-tariff weekly schedule and
   optional day-ahead prices over MQTT.
5. Health trends / predictive warnings from per-cycle rollups.
6. Recalibrate the cycle energy model against the measured 29 Dec Efficient run.

## Goals

- Everything works without Home Assistant, cloud, or an extra broker: the web UI and
  the device are complete on their own. HA gets optional sensors/buttons over the
  existing MQTT discovery.
- No new firmware dependency (no littlefs component, no extra libraries). Keep RAM
  and flash use small; the ESP32 already has ~89 KB free heap and an unused 7.5 MB
  `storage` partition.
- Append-only where ids are stored/logged (`CMD_*`, `CMD_ERR_*`, `EV_*`,
  `EVLOG_SET_*`). Settings are stored by NVS key, not enum value.
- New on-device strings in all six interface languages; new web UI strings in the
  embedded `TX` maps for fr/de/nl/es/it.
- Do not change cycle ids/order rules: Custom remains the last built-in cycle.
- Existing surfaces keep working: current schedules, DND, Fill tank, ignore cassette,
  remote start permission and the update/confirm flows.

## Non-goals

- No STM32 / recipe / link protocol changes.
- No tariff scheduling UI on the 320×240 device screens in v1 (web UI, HTTP and MQTT
  only); the existing device delayed-start screen still offers Start at / Finish at.
- No continuous waveform logging; health is stored as per-cycle rollups.
- No HA dashboard/card changes in this repository; the HA-side maintenance automation
  can later switch to the firmware's `maintenance_due` entity.
- No retroactive re-pricing of old history when the energy price changes.
- No littlefs / file export; no CSV download in this pass.

## Approaches considered

- **History storage**: raw ring in the existing unused `storage` data partition
  (`esp_partition_*`, like `evlog.c`) + an NVS totals blob, versus NVS-only records,
  versus adding `esp_littlefs`. Chosen: raw ring + NVS totals — no new dependency,
  ~1,360 records in 64 KiB, sector rotation spreads wear, and totals survive ring
  wrap/clear. NVS-only doesn't have room for a useful history length; littlefs adds a
  dependency and failure surface for no gain.
- **Cycle capture**: a small 1 Hz `monitor` task, versus deriving from `evlog` writes.
  Chosen: monitor task. Evlog records are 32 bytes with two payload words and rotate
  with all diagnostics; packing history there would be lossy. The monitor also samples
  health at 1 Hz, which evlog cannot.
- **Presets storage**: a compact codec in one internal string setting (NVS-backed),
  versus a new NVS blob module. Chosen: internal setting string; 6 presets fit in
  191 bytes and reuse the existing store/log/load path. Encoding is UTF-8 names with
  plain separators and a pure codec module.
- **Tariff input**: two-tariff as a 7×24 local-hour grid stored as a 42-hex-character
  string setting, rendered as a grid in the web UI (special-cased like `dnd`);
  day-ahead prices via `openrinse/<id>/cmd/prices` JSON. Chosen: no new settings type;
  web grid replaces a raw text input; the MQTT parser is isolated and unit-tested
  without a broker.
- **Health metrics**: per-cycle heater-rate and fill-time rollups with a locally
  learned baseline, versus hardcoded thresholds. Chosen: baseline median of the last
  valid runs, so unit-to-unit variation and water/ambient temperature don't cause
  false alarms. Hardcoded absolute thresholds rejected.
- **Energy model**: refit `cycles.c` constants from the two measured runs (27 Dec
  Custom and 29 Dec Efficient) and regenerate fixed-cycle table values, rather than
  switching to runtime measured energy (no energy meter in the machine).

---

## 1. Energy model recalibration

Measured data: 29 Dec Efficient run = 356 Wh (plug counter), model/table = 273/270 Wh.
The long 55 °C bath explains the gap: real effective heat capacity ≈ 5.4 Wh/K,
standing loss ≈ 6 W/K, circulation pump ≈ 35 W, and fill water starts around 20 °C.
The old 27 Dec calibration (318 Wh) matched by cancellation (main bath 50 °C
underpredicted, final 408 s bath overpredicted).

New constants in `firmware/esp32/main/cycles.c`:

```
EST_HEATER_W         1000.0   // electric heater at the socket (measured ~1035 incl pump)
EST_BATH_WH_PER_K     5.4    // effective water + tank + load heat capacity
EST_BATH_LOSS_W_K     6.0    // standing loss above 25 C
EST_DRY_WH_PER_K      3.8    // unchanged (dry matches measured)
EST_DRY_LOSS_W_K      7.0
EST_INLET_C          20.0    // measured fill water
EST_FIRST_C          20.0
EST_RESIDUAL_L        1.2    // keep
EST_IDLE_W           10.0    // non-heating phases
EST_PUMP_W           35.0    // circulation pump during BATH
EST_PULSE_W          20.0    // average during BATH_PULSED
```

Rules:

- `BATH`/`BATH_PULSED`: heating energy as before with the new constants, plus
  `EST_PUMP_W` / `EST_PULSE_W` × time. `HEAT_ONCE` keeps its min(capacity, power)
  rule; pump applies in both.
- Model result should be ≈354 Wh for Efficient (measured 356 Wh). The 27 Dec warm
  start (27.4 °C water) is an outlier; nominal 20 °C start is the documented basis.
- Regenerate the rounded `energy_wh` values in `cycles[]` from the STM32 recipe
  phases with the new model (compute each from the recipe, do not copy numbers from
  this document; expect Efficient ≈354 Wh; Eco's two consecutive `HEAT_ONCE` 50 °C
  phases literally evaluate to roughly 450 Wh under the existing no-loss branch, and
  that literal model result is what the table uses). Use the model output rounded per
  the table's existing 10 Wh convention for heated cycles. Update `test_cycle.c`
  expectations for fixed and Custom presets.
- Update the model comment and `references/consumption-estimates.md` in the skill
  after verification.

## 1b. Pricing precision (energy, detergent, tariff)

Prices must not be truncated to whole cents: real tariffs look like EUR 0.3529 per kWh
and detergent doses like EUR 0.1234. All price inputs accept four decimal places and
are stored as integers in units of **0.0001 €** (`e4`: €0.3529 = 3529).

- `SET_ENERGY_PRICE` (`energy_price`) and `SET_DETERGENT_PRICE` (`detergent_price`)
  keep their API/setting names and semantics (0 = unset), but their numeric value is
  now in `e4` units (0..100000, i.e. up to €10.00 per kWh/dose). Web settings special-
  case these two fields as decimal euro inputs (step 0.0001, four decimals shown) and
  convert to/from the integer e4 value; hints/labels in all languages say €/kWh and
  €/dose instead of "euro cents".
- NVS migration: new keys `energy_pr4` / `det_pr4`; on `settings_init()`, if the new
  key is absent and the old `energy_price` / `det_price` key holds a value, load old
  value × 100 into the new key (old max 1000 → 100000). If the new key exists, never
  migrate again. Keep old keys untouched.
- `cycle_cost_cents`: €e4 total = `wh * energy_price_e4 / 1000 + detergent_price_e4 *
  doses`, then round once to whole cents; the device caption still shows `€x.xx`.
  History stores exact `cost_e4` per record and sums totals in e4; APIs expose
  `cost_e4` plus a formatted euro string; UI shows two decimals.
- Tariff day-ahead prices use **EUR per kWh** floats (e.g. `0.3529`) in the MQTT
  payload, parsed and stored internally as int32 e4 (negative allowed). No cents-only
  inputs anywhere.

## 2. Native maintenance tracking

State lives in the stats blob (NVS, see §3): `maint_count` (uint16), `maint_reset_unix`
(uint32), `maint_due_logged` (bool). Setting `SET_MAINT_INTERVAL` (`maintenance_interval`,
uint, default 20, range 0..250, 0 = off, remote-only, group Maintenance).

- A **counted cycle** is a cycle end with `LINK_END_DONE` whose recipe is not
  `LINK_RCP_TANK` and not `LINK_RCP_DRAIN` (Pre-Rinse, Flush and Maintenance count,
  same as the HA automation). Cancelled/failed/faulted runs do not count.
- At each counted end, `maint_count` increments. `due = interval > 0 &&
  maint_count >= interval`.
- Log `EV_MAINT_DUE` once when due becomes true; `EV_MAINT_RESET` on reset with the
  old count. Reset sets count 0 and `maint_reset_unix = now` (if time valid).
- Reset surfaces: web button, HTTP `POST /api/maintenance_reset` (`CMD_MAINT_RESET`),
  MQTT `cmd/maintenance_reset`, HA button `maintenance_reset`, and device
  Settings → Maintenance → “Reset filter counter” (with Reset/Cancel confirm).
- Device idle screen: when due (and no door-open message), `lay_meta` shows a warning
  text `S_MAINT_DUE` instead of the Wi-Fi setup hint. Door-open still has priority.
- Web UI History tab shows `maint_count` / interval and a Reset maintenance button.
- HA: binary_sensor `maintenance_due`, sensor `maintenance_cycles` (attributes
  interval/reset), button `maintenance_reset` on the new stats topic.

## 3. Cycle history and running totals

### Storage

- **History ring** in the existing `storage` partition (label `storage`, subtype
  any), first 64 KiB reserved: 16 sectors × 64 records × 64 bytes = 1,024 records.
  Raw `esp_partition_read/write/erase_range`, sector erased before it is reused.
  Each record has magic/version, monotonic seq, fields and CRC16. Boot scans slots
  for the newest valid seq; append overwrites the oldest slot (ring). The rest of the
  partition stays unused and the reservation is documented in the code.
- **Stats blob** in NVS namespace `openrinse`, key `stats`, with version/CRC:
  all-time totals (completed cycles, water mL, energy Wh, cost e4), maintenance
  counters, health warning bitmask and `maint_due_logged`. Written after each recorded
  cycle end (frequent enough for wear levelling; small blob).
- **Pure module** `history.c/h`: record layout, encode/decode, CRC, ring logic over
  small I/O callbacks (read/write/erase) so host tests use a fake flash; ESP wrapper
  in `history_flash.c` (or `hist_store.c`) binds `esp_partition` and NVS. `stats`
  load/save is thin outside the pure aggregation functions.

### What is recorded

One record per ended real wash cycle (CMD_START), including cancelled/aborted
cycles, from the monitor task. Tank-fill and drain recipes (`LINK_RCP_TANK`,
`LINK_RCP_DRAIN`, including the automatic tanks fill before a scheduled/DND start)
are **not** recorded and do not enter totals; `LINK_END_START_FAILED` is likewise not
a history record or total (the event log keeps the failure). Fields: `seq`, `start_unix` (0 if clock invalid), `duration_s` (active seconds
from `end_active_s`/elapsed), `cycle_id`/`custom minutes`/`temp_c`, `source` (cmd_src),
`end_reason` (`link_end`), `fault` code, estimated `energy_wh`, `water_ml`,
`cost_e4` (0.0001 €; only for completed cycles; 0 otherwise), `heat_rate` and
`prefill_s` health fields (see §5), flags (e.g. clock was valid, fixed supply).

- Cycle start points are captured by the command layer on a successful launch
  (`hist_note_start(&sel, src)`), because the STM32 reports Custom as recipe 0xff and
  loses the custom minutes/temp. If the monitor sees a running state that was not
  started through this boot (e.g. ESP reset mid-cycle), it falls back to the recipe's
  fixed cycle id with unknown custom parameters; no crash, records what is known.
- Total/record counting: only `end_reason == LINK_END_DONE` adds to running totals
  and maintenance; cancelled/aborted entries show in the history table with their
  result and duration but do not add water/energy/cost.
- Use `cycle_water_ml`, `cycle_energy_wh` and a new pure `cycle_cost_cents(sel,
  energy_price_e4, detergent_price_e4)` helper (shared with `layout.c`) to fill the
  values; store its exact cost in `cost_e4` (see §1b).
- History ring reservation is cleared by `POST /api/history/clear`: erase the 16
  sectors, reset totals to zero, keep maintenance counters (separate reset) and
  recompute health basis. Log `EV_HISTORY_CLEAR`.

### Surfaces

- `GET /api/history?n=20` (max 100): JSON with totals, maintenance, health summary
  and newest-first records (`start`, `duration_s`, `cycle`, `custom minutes/temp`,
  `result`, `energy_wh`, `water_ml`, `cost_e4`, `source`).
- Web UI: new **History** nav tab/card with totals (completed cycles, water L,
  energy kWh, cost €), maintenance progress + Reset button, health block, and a
  recent-runs table with a Refresh button; “Clear history” with confirm.
- HA (new `~/stats` retained topic, published on change and connect, exposed through
  new `mqtt_ha.c` entities using `stat_t: "~/stats"`):
  - sensor `cycles_total` (Total cycles, total_increasing)
  - sensor `water_total` (Total water, L, total_increasing)
  - sensor `energy_total` (Total energy, kWh, energy class, total_increasing)
  - sensor `cost_total` (Total cost, €, total_increasing)
  - sensor `maintenance_cycles` (Cycles since cleaning)
  - binary_sensor `maintenance_due`
  - binary_sensor `health_warning`
  - sensor `heating_rate` (K/min, diagnostic)
  - sensor `fill_time` (s, diagnostic)
  - button `maintenance_reset`
  Total entity count rises from 16 to 26; update `test_mqtt_ha.c`.
- /api/status gains nothing mandatory; existing state JSON stays stable (keep
  `STATUS_API_VERSION` unless adding fields; additive only).

## 4. Saved custom presets

Up to **6** presets, each: name (1..16 UTF-8 bytes, printable ASCII U+0020–U+007E or
Latin-1 U+00A0–U+00FF so the device font has the glyphs; no `;`, `,` or control
characters; trimmed; never split a multi-byte code point), `minutes`, `temp_c`
validated with `custom_valid()`. Stored in internal string setting
`SET_CUSTOM_PRESETS` (`max 191`, default `""`), codec in pure `presets.c`: records
`minutes,temp,name` separated by `;` (names reject `;`, `,` and control chars);
`presets_encode/decode/add/update/delete/valid` host tested.

- Web UI Control tab: “Custom presets” card listing name + minutes/temp with
  Start / Edit / Delete, plus name/min/temp form to save (Create/Update). Start uses
  existing `POST /api/start` with `{cycle:"custom", minutes, temp}`.
- HTTP: `GET /api/presets` → array of `{name,minutes,temp}`; `POST /api/presets`
  with `{"action":"save","index":n?,"name":..,"minutes":..,"temp":..}` or
  `{"action":"delete","index":n}`; responses `{ok:true}` or an error message. Changes
  are validated and written through `settings_set_str(..., SETTING_SRC_NETWORK)`
  (needs `SETTING_REMOTE`).
- Device menu (`ui/scr_idle.c`): each preset is a carousel item placed immediately
  **before Custom** (Custom stays last). Item ids are a fixed preset range appended to
  the idle item enum; tile uses the custom-cycle icon, the preset name as title,
  custom chips/estimate for its minutes/temp; OK starts a custom cycle with those
  parameters. Hidden when no presets. No text entry on device.
- MQTT/HA cycle select unchanged in v1 (presets are not separate cycles; web/device
  start them). Document this.
- New on-device strings only where needed (`S_PRESET` overline/description as
  appropriate), translated in all six languages.

## 5. Health trends / predictive warnings

Feasible within ESP32 limits as per-cycle rollups; no waveforms. Monitor task samples
the link status at 1 Hz while running:

- **Heating rate** (effective bath heater response): accumulate `temp_dc` change
  across heater-on segments (`LINK_OUT_HEATER` set, state RUNNING) during phases
  whose type is `BATH`/`BATH_PULSED` and setpoint > 0. Use only segments ≥60 s total
  heater-on per cycle; store `rate_c = K/min × 100` (e.g. ~300 for 3 K/min). Expected
  to be independent of batch setpoint; baseline learned locally. Ignore cycles with
  no long heated phase (Fruit/Flush/Rinse).
- **Tank fill time** (`prefill_s`): when a cycle starts with fixed supply and the
  tank needs filling (PREFILL state observed, tank not full), measure seconds from
  PREFILL start until `LINK_IN_TANK_FULL`. Store up to 65534; 0xffff = not measured.
- **Faults/aborts**: record end reason + fault code; count in health summary.
- Existing per-pump coast-down warnings (`app.pump_warnings`) are surfaced in the
  health block, no new history storage.

Evaluation (pure `health.c/h`, host tested) after each recorded cycle, using the
last ≤16 history records (cached in RAM at boot):

- Heating warning: at least 3 prior valid samples; current rate < 80% of the median
  of prior valid samples for **2 consecutive valid samples**. Unmeasured cycles
  (Fruit/Flush/Pre-Rinse/cancelled/no valid read) are skipped and neither extend nor
  break the streak; a valid sample at or above the threshold resets it. (Long-term
  degradation, not a single noisy bath.)
- Fill warning: same valid-sample logic with at least 3 prior valid prefill samples
  (fixed supply only); current prefill > 150% of the prior median and > median+3 s
  for 2 consecutive valid samples.
- Fault warning: ≥2 `LINK_END_ABORTED` (fault) ends in the last 10 recorded cycles;
  cancellations and start failures do not count.
- Warning bitmask stored in stats blob; log `EV_HEALTH_WARN` on change. Report in
  web History/Health block (text codes + numeric metrics + baselines) and in
  `/api/history`; stats topic flags `health.warning` and `health.issues`.
- Limits stated in UI/README: rollups only, baseline needs ~5 comparable washes,
  temperature sensor resolution 0.1 °C and lag, no direct flow/power sensing.
- History clearing clears the baseline; existing health warnings clear until relearned.

## 6. Tariff-aware scheduling

### Settings

- `SET_TARIFF_SOURCE` (`tariff_source`, enum `off`/`two_tariff`/`day_ahead`, default
  `off`, remote-only, group Tariff): chooses the tariff source.
- `SET_TARIFF_CHEAP_HOURS` (`tariff_cheap_hours`, string length 42, remote-only,
  default 42 zeros): 168 bits, one per local hour, **Monday 00:00 first**, bit
  `day*24+hour`, hex MSB-first; 1 = cheap/off-peak. Validation in `settings.c`.
  Web UI special-cases this field (like `dnd`) as a 7×24 grid of hour buttons
  (Mon..Sun rows, 00..23 columns), storing the 42-char hex string.
- Default off, so existing behaviour is unchanged until the user opts in.
- `GET /api/tariff` (auth) for diagnostics: source, parsed mask, forecast slot count,
  age, effective slots covering now; used by the web hint/status line and tests.
  No custom setting UI beyond the grid and the normal Save button.

### Day-ahead prices over MQTT

- Topic: `openrinse/<id>/cmd/prices` (already matched by the `cmd/#` subscription).
  Payload is a JSON object, max `MQTT_PAYLOAD_MAX` (1024 B), parsed by
  `mqtt.c` into a RAM-only forecast (no NVS; cleared/stale after reboot):
  ```
  {"start": "2026-12-29T23:00:00+01:00" | <unix>, "step": 3600, "prices": [0.245, 0.211, ...]}
  ```
  - `prices` are **EUR per kWh** floats (e.g. `0.3529`, negative allowed; parsed into
    e4); `step` 300..3600 s; max 96 slots. Also accept
    `{"prices":[{"start": "...", "price": 0.211}, ...]}` with
    explicit starts (step inferred/optional 3600 for omitted), subject to the
  1024-byte payload limit (compact form is the one that carries a full 96-slot day).
  Invalid/oversize payloads are rejected and logged (`EV_TARIFF_FORECAST` with
  result/age). Retained `cmd/prices` messages **are accepted**: exempt this topic
  from `mqtt.c`'s general drop of retained inbound messages so a retained forecast
  survives reconnect/reboot. A valid new message **replaces** the whole forecast
  (no merging with old slots). `sched_parse_time`-style parsing reused; forecast
  validity requires slots covering the requested schedule window. Prices are never
  exposed as a writable web field.
- Web UI shows a small status text near the tariff grid/Control schedule:
  "Day-ahead prices: N slots, updated HH:MM" or "No price data"; it does not block
  saving.

### Cheapest-by scheduling

- Extend `enum schedule_mode` (append-only) with `SCHEDULE_CHEAPEST`: target is a
  finish deadline; cycle duration from `cycle_duration_s`.
- Pure `tariff.c/h`:
  - mask parse/format, local-hour week lookup (uses `localtime_r`; tests set TZ).
  - forecast parse/store: array of `{start, price_cent_kwh}`; merge/overwrite on new
    message; trim expired.
  - `tariff_cheapest_start(source, mask, forecast, now, deadline, duration_s,
    &start)`: choose minute-aligned start with displayed finish ≤ deadline, minimal
    sum of slot prices over the run (two-tariff uses 0=cheap / 1=peak weight; ties
    choose the latest start). Candidate starts are `now` rounded up and each price-
    change boundary (hour boundaries for the mask; slot starts for forecast); for
    forecast a run must be fully covered by valid slots, else that candidate is
    invalid. Return false if no candidate exists (deadline before now+duration or no
    coverage) → `CMD_ERR_TARIFF`.
- `CMD_SCHEDULE` carries the new mode; `schedule_start()` computes the planned start
  before the existing tank-fill/hold logic; persistence stays `SET_SCHEDULE_START`
  as the computed epoch. The planned start is computed once at scheduling time; a
  later price update does not move an active hold (documented).
- HTTP: extend `POST /api/schedule`: `{"cycle": key, "finish_unix": n, "cheapest":
  true}` (when source is off, return error). Response includes computed `start` and
  `finish` local HH:MM as existing.
- MQTT: add `cmd/schedule_cheapest` (payload same as `schedule_finish`); no new HA
  datetime entity in this pass (web/API/MQTT).
- Web UI Control schedule card: add third mode option “Cheapest by” in `#sm`; the
  same datetime input is the latest finish; posts `cheapest:true` + `finish_unix`;
  success message shows planned start/finish.
- New result `CMD_ERR_TARIFF` and error text; new event codes appended; existing
  scheduling/Reboot/DND semantics unchanged. Device delay screen remains start/finish.

## Verification

- Host suite (`firmware/stm32/test`): new tests `test_history`, `test_health`,
  `test_presets`, `test_tariff`; update `test_cycle` energy expectations, `test_mqtt_ha`
  entity count/templates; register every test in `test_main.c`. Host build uses
  ASan/UBSan.
- ESP source checks without ESP-IDF: `gcc -fsyntax-only` against existing scratch
  stubs for every modified/new ESP file (`history_flash`, `monitor`, `api`, `mqtt`,
  `settings`, `commands`, `presets`, `scr_idle`, `scr_settings`, etc.).
- Web UI: extract each `<script>` block and `node --check`; run the existing HTML
  harness/screenshot check for the new History tab, presets card, tariff grid;
  Turkish? no — all `TX` language maps updated.
- Device UI: host LVGL sim screenshots for preset tiles before Custom, maintenance
  due meta, maintenance reset confirm; check glyph coverage and CLIP/overflow like
  previous screens.
- Installer suite unchanged but run `node --check` + `node --test`.
- No local ESP-IDF build; a flashable image is produced by CI after review.

## Rollout notes

- `SET_TARIFF_SOURCE`/`maintenance_interval` defaults keep current behaviour; new
  history/presets start empty.
- `storage` partition is raw-reserved at offset 0 for 64 KiB; do not mount littlefs
  there later without moving the ring.
- Energy table changes alter displayed estimates; this is intentional and verified
  against the measured Efficient run (≈354 vs 356 Wh).
- Subsequent HA cleanup (not in this repo): replace the 20-cycle automation with a
  trigger on the new `maintenance_due`/`maintenance_cycles` entities.
