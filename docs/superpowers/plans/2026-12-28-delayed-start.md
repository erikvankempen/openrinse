# Delayed start Implementation Plan

> **For agentic workers:** execute task-by-task. Spec: `docs/superpowers/specs/2026-12-28-delayed-start-design.md`.

**Goal:** Optional delayed start / expected-finish scheduling for a selected cycle from the device menu, HTTP/web UI, MQTT and Home Assistant.

**Architecture:** Pure helpers in `schedule.c` (host tested); schedule state lives in the existing held-start machinery (`cmd_wait` with a kind) plus two internal NVS-backed settings; surfaces are CMD_SCHEDULE (API), MQTT topics, two HA `datetime` entities and a new LVGL screen `scr_delay`.

**Tech Stack:** C (ESP-IDF / LVGL 9), cJSON, plain HTML/JS web UI, host C test suite.

## Global Constraints

- Append-only enums and ids: `CMD_SCHEDULE`, `CMD_ERR_TIME`, `EV_SCHEDULE_SET`, `SET_SCHEDULE_CYCLE`, `SET_SCHEDULE_START` at the end of their enums.
- No STM32 firmware change; no link protocol change.
- English UI, 24 h clock; `lay_big` only digits/`:`/`.`/`-`.
- Version stays `0.4.8.1-Erik` on this branch.

## Review Focus

- Target in the past (API/MQTT) or finish-mode start already past (device) → refused, nothing stored.
- Clock invalid (NTP not synced) → scheduling refused; restored schedule waits until time is valid.
- Door open at scheduling when a fill is needed → refused; door open at go time → keeps waiting; tank not full at go time → keeps waiting.
- Reboot with a schedule: restored from NVS; schedule time already passed → starts when idle.
- Cancel during a scheduled hold or during its fill → clears the hold and NVS.

---

### Task 1: schedule helper module + tests

Files: create `firmware/esp32/main/schedule.h`, `schedule.c`; create `firmware/stm32/test/test_schedule.c`; modify `firmware/stm32/test/CMakeLists.txt` (add `test_schedule.c`, `${ESP}/schedule.c`) and `firmware/esp32/main/CMakeLists.txt` (add `"schedule.c"`).

- [ ] Write failing tests for:
  - `sched_planned_start(SCHEDULE_START, t, d) == t`
  - `sched_planned_start(SCHEDULE_FINISH, t, d) == (t - d + 30) / 60 * 60`
  - `sched_planned_finish(s, d) == (s + d + 30) / 60 * 60` and round trip `sched_planned_finish(sched_planned_start(FINISH, t, d), d) == t` for minute-aligned `t`
  - `sched_parse_time("1798425600") == 1798425600`; ISO `"2026-12-28T07:00:00Z"`, `"2026-12-28T07:00:00+01:00"` (== 06:00Z), `"2026-12-28T07:00:00-00:30"`, `"2026-12-28T07:00"` (no seconds, UTC); rejects `""`, `"abc"`, `"2026-12-28"`, month 13, hour 24, minute 60, garbage tail.
- [ ] Signatures: `enum schedule_mode { SCHEDULE_START, SCHEDULE_FINISH };` `time_t sched_planned_start(enum schedule_mode mode, time_t target, unsigned duration_s);` `time_t sched_planned_finish(time_t start, unsigned duration_s);` `bool sched_parse_time(const char *s, time_t *out);`
- [ ] ISO parser computes days from civil (Howard Hinnant algorithm) so no `timegm` dependency; digits-only path accepts 1..19 digits.
- [ ] Run host suite (cmake build + `core_test`), commit.

### Task 2: settings + evlog

Files: `settings.h`, `settings.c`, `evlog.h`, `evlog.c`.

- [ ] `SET_SCHEDULE_CYCLE` (`name="schedule_cycle"`, `nvs_key="sched_cyc"`, UINT, `SETTING_INTERNAL`, max `0xffffff`, def 0, log id `EVLOG_SET_SCHEDULE_CYCLE` appended to `enum evlog_setting`, entry in `evlog.c` names), `SET_SCHEDULE_START` (`"schedule_start"`, `"sched_start"`, UINT, internal, max `0xffffffff`, def 0, `EVLOG_SET_SCHEDULE_START`).
- [ ] Helpers `void settings_schedule_get(struct cycle_sel *sel);` and `void settings_schedule_set(const struct cycle_sel *sel);` using the same pack/unpack as recent cycle; `settings_schedule_set` with `id >= CYC_COUNT` stores 0.
- [ ] `evlog.h`: append `EV_SCHEDULE_SET` (a: cycle id, b: cmd_src); `evlog.c` name `"SCHEDULE_SET"`.
- [ ] Commit.

### Task 3: command layer

Files: `commands.h`, `commands.c`, `status.c`.

- [ ] `commands.h`: `CMD_SCHEDULE` after `CMD_FILL`; `CMD_ERR_TIME` (`"clock not set"`); `cmd_req` union adds `struct { struct cycle_sel sel; time_t target; uint8_t mode; } schedule;`; `enum cmd_wait_kind { WAIT_KIND_DND, WAIT_KIND_SCHEDULE };` and `cmd_wait.kind`.
- [ ] `commands.c`:
  - `check()`: treat CMD_SCHEDULE as `start` for `SET_REMOTE_START` (log refusal with `sel.id`); require `wallclock_valid()` (`CMD_ERR_TIME`), `idle(&s)`, `!cmd_waiting(NULL)`, door closed (`CMD_ERR_STATE`); target start `sched_planned_start(...) > time(NULL)` else `CMD_ERR_PARAM`.
  - `params_valid()`: CMD_SCHEDULE validates sel (custom `custom_valid`) and mode ∈ {0,1}.
  - Extract `static bool tank_fill(struct cmd_done *d, uint8_t fill)` from `start()` (fixed supply, tank not full → `LINK_RCP_TANK`); reuse in `start()` and `schedule_start()`.
  - `schedule_start()`: compute start, `tank_fill()`, store `held = *it` rewritten as CMD_START with `CMD_FILL_SETTING` fill, `held_fault = s.st.fault`, `wait_set({ .active, .kind = WAIT_KIND_SCHEDULE, .sel, .start })`, persist `SET_SCHEDULE_START` + `settings_schedule_set`, `evlog_esp(EV_SCHEDULE_SET, sel.id, it->src)`, `d->held = true`.
  - `wait_end()`: when the ended wait was `WAIT_KIND_SCHEDULE`, clear both settings; `evlog_esp(EV_WAIT_END, ...)` unchanged.
  - `wait_tick()`: branch on `w.kind`. Schedule: fault change ends wait; not idle / updating → return; `time(NULL) < w.start` → return; door open or tank not full → return (keep waiting); else zero `d`, `d->type = CMD_START`, `d->src = held.src`, launch `held.rq`; ok → `wait_end(WAIT_END_TIME)`; refused → `wait_end(WAIT_END_REFUSED, d->res)` + ticket + publish.
  - `cmd_init()`: restore: `START = settings_get(SET_SCHEDULE_START)`, sel from `settings_schedule_get`; valid (id < CYC_COUNT, custom valid, start != 0) → set waiting SCHEDULE, `held` as CMD_START, `held.src = CMD_SRC_DEVICE`, `held_fault = 0`.
  - `cmd_res_str()` / `cmd_type_str()` entries.
- [ ] `status.c` `add_wait()`: add `"scheduled": true` when kind is schedule; comment update.
- [ ] Host suite still green (commands.c not compiled there; verify by stub syntax check).
- [ ] Commit.

### Task 4: MQTT + Home Assistant

Files: `mqtt_ha.h`, `mqtt_ha.c`, `mqtt.c`, `firmware/stm32/test/test_mqtt_ha.c`.

- [ ] `mqtt_ha.h`: `MQTT_SCHEDULE_AVAIL "schedule/available"`; `mqtt_machine.time_valid`; `bool mqtt_ha_can_schedule(const struct mqtt_machine *m)` — `valid && time_valid && !busy && state == LINK_ST_IDLE && !waiting && !fault && remote_start && !(inputs & LINK_IN_DOOR_OPEN)`.
- [ ] `mqtt_ha.c`: entities after `fill`: `datetime` `"scheduled_start"` name `"Scheduled start"`, avail `MQTT_SCHEDULE_AVAIL`, `CMD("schedule_start")`, state template from `value_json.start_unix` when `activity == 'waiting'`, ICON calendar-clock; `datetime` `"scheduled_finish"` same with `finish_unix` and `CMD("schedule_finish")`. Count becomes 16. Template: `{{ (value_json.start_unix|int|timestamp_custom('%Y-%m-%dT%H:%M:%S+00:00', false)) if value_json.activity == 'waiting' and value_json.start_unix is defined else None }}`.
- [ ] `mqtt.c`: `get_machine` sets `.time_valid = wallclock_valid()` (include `wallclock.h`); `publish_avail(&can_schedule, ...)` with `can_schedule = -1` reset in `announce()`; handlers in `command()`:
  - `"schedule_start"` / `"schedule_finish"`: payload JSON (`{"cycle":..., "start_unix"|"finish_unix": ...}`, cycle optional → MQTT-selected cycle) or raw ISO/unix time with the MQTT-selected cycle; build `CMD_SCHEDULE` request (mode by command name; JSON may override), submit via `cmd_submit(CMD_SRC_MQTT)` with `pending` bookkeeping like `start`.
- [ ] `test_mqtt_ha.c`: count 16; tests for the two datetime payloads (`"cmd_t":"~/cmd/schedule_start"` etc., availability topic) and `mqtt_ha_can_schedule` truth table.
- [ ] Run host suite, commit.

### Task 5: HTTP API + web UI

Files: `api.c`, `web/index.html`.

- [ ] `api.c`: `schedule_post()` at `/api/schedule`: body via `parse_start()` (cycle required) plus `"start_unix"` or `"finish_unix"` (number, > 0; exactly one); build `CMD_SCHEDULE`, `cmd_run(CMD_SRC_WEB)`, reply JSON with `ok/result` and `start`/`finish` (planned, `HH:MM` local via `wallclock_local`) when accepted; register `web_register("/api/schedule", HTTP_POST, schedule_post, WEB_AUTH | WEB_JSON)`.
- [ ] `web/index.html` Control tab: row with `<select id="sc">` (cycle names from settings `hidden_cycles` cycle list names/labels — reuse `cycles(s)` data), `<select id="sm">` Start at / Finish at, `<input type="datetime-local" id="st">`, `<button id="sb">Schedule</button>` hidden unless `remote_start`; posts `{cycle, start_unix}` or `{cycle, finish_unix}` (seconds from `Date`), shows `err(r)` or message; status already shows `waiting until HH:MM`. `node --check` the extracted script.
- [ ] Commit.

### Task 6: Device UI

Files: `ui/input.c`, `ui/scr_delay.c` (new), `ui/scr_idle.c`, `ui/screen.h`, `uistrings.h`, `uistrings.c`, `ui.c`, `firmware/esp32/main/CMakeLists.txt`.

- [ ] `input.c`: NEXT hold repeat: after `HOLD_REPEAT_MS` 500 ms held, emit `KEY_NEXT` every `REPEAT_MS` 120 ms (counters in `input_task`); PREV hold stays Back.
- [ ] `uistrings`: append `S_DELAY` ("Delayed start"), `S_DELAY_HINT` ("Choose a program and a start or finish time"), `S_ACT_START_AT` ("Start at"), `S_ACT_FINISH_AT` ("Finish at"), `S_SCHED_TOO_SOON` ("Start would already have passed"); header enum entries in the same order.
- [ ] `scr_delay.c`: stages cycle → mode → hour → minute; wrapping lists (`lay_list_wrap`), mode via `option_key`/`lay_options`; hour list value `(next_hour + idx) % 24`; minute values {0,15,30,45}; target computed with `mktime` on local `struct tm` (tm_min, tm_sec 0, hour, today; if <= now add 24 h and recompute via `mktime`); body/detail preview `Start at HH:MM` / `Finish at HH:MM` using `sched_planned_start/finish`; OK on minutes: finish mode with start <= now → `lay_msg("%s", str(S_SCHED_TOO_SOON))`, else `ui_cmd(&rq)` and `nav_home()` on accept.
- [ ] `scr_idle.c`: `ITEM_DELAY` before `ITEM_FILL` in the items enum; included after cycles when `s->time_valid && !s->wait.active`; OK pushes `scr_delay`; render tile icon clock, title `S_DELAY`, body `S_DELAY_HINT`, `lay_ok(S_ACT_OPEN)`.
- [ ] `screen.h`: `extern const struct screen scr_delay;`; `ui.c`: `exclusive()` includes `CMD_SCHEDULE`.
- [ ] ESP CMake: add `"ui/scr_delay.c"`.
- [ ] Stub syntax check changed ESP files; commit.

### Task 7: README + final verification

- [ ] README Features → **Cycles** (or new **Scheduling** bullet): delayed start/finish after Custom in the main menu, start-at or finish-at, fills the tank at scheduling when fixed supply, survives reboot, Home Assistant `datetime` entities, MQTT `cmd/schedule_start` / `cmd/schedule_finish`, HTTP `POST /api/schedule`. Note the difference from Do not disturb (separate, explicit, not applied to normal starts).
- [ ] Run: host suite (ASan/UBSan), installer `node --check` + `node --test`, web `<script>` `node --check`; stub syntax checks.
- [ ] Commit docs and README.
