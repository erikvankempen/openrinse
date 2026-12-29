# Delayed start / delayed finish for a selected program

## Intent

Let the user run a program at a chosen clock time instead of right now — either a start
time ("Start at 23:00") or an expected finish time ("Finish at 07:00", start computed
from the program duration) — from the dishwasher's own menu and from Home Assistant.

## Goals

- Optional, explicit feature: a separate entry after Custom in the idle menu. Normal
  program selection is unchanged (immediate start, Do-not-disturb as before).
- Set start time or finish time for any visible program (Custom uses its saved
  minutes/temperature).
- Easy with the three buttons (prev / next / OK, prev-hold = back): no typing.
- Tank is filled at scheduling time when fixed supply is set and the tank is not full,
  reusing the Fill tank recipe; then the start is held.
- Survives a reboot / power blip: schedule stored in NVS, restored at boot.
- Available through HTTP API, web UI, MQTT and Home Assistant (two `datetime` entities).

## Non-goals

- No recurring schedules (one-shot only).
- DND ranges unchanged; they still only delay immediate starts.
- No change to the STM32 power-board firmware.

## Behaviour

- Planned start for "Finish at": `start = round_min(finish - duration)`;
  the shown finish is `round_min(start + duration)`, the same rounding `status.c`
  uses. Duration comes from `cycle_duration_s(&sel)` (includes fill slack).
- A scheduled hold is a distinct `cmd_wait` kind (`WAIT_KIND_SCHEDULE`) next to the
  DND hold (`WAIT_KIND_DND`):
  - DND hold releases when `wallclock_dnd_end()` becomes 0 (unchanged).
  - Schedule hold releases when `time(NULL) >= start`; at go time it launches when
    the STM32 is idle, the door is closed and the tank is full. If blocked by door or
    tank it keeps waiting (wait screen already shows the reason); a new fault ends it
    with `WAIT_END_FAULT`, a refused launch ends it with `WAIT_END_REFUSED`.
- Scheduling requires valid wall time (NTP), idle machine, no held start, door closed,
  not updating, and (remote) `remote_start` on; the target start must be in the future.
- At scheduling time: fixed supply and tank not full → run `LINK_RCP_TANK` first
  (same as the DND hold path and Fill tank); refusal aborts the schedule.
- `CMD_CANCEL` drops a scheduled hold (already drops any held start) and clears NVS.
- If the planned time passed while the device was off, the restored schedule starts
  as soon as the machine is idle and the clock is valid.
- `CMD_START_NOW` starts a held schedule immediately (existing behaviour).
- Event log: `EV_SCHEDULE_SET` (a: cycle id, b: source); end is logged by `EV_WAIT_END`.

## Device menu flow (after Custom)

1. Idle menu entry **Delayed start** (clock icon, shown when the clock is valid and
   no start is held).
2. **Program**: wrapping list of visible cycles, opening on the most recent one;
   Custom takes the saved minutes/temperature.
3. **Start at / Finish at**: prev/next toggles, OK confirms.
4. **Hour**: wrapping list of the next 24 hours, opening on the next full hour;
   holding next accelerates (key repeat in the input task, prev-hold stays back).
5. **Minutes**: 00 / 15 / 30 / 45.
6. Body shows the resulting pair live (`Start at 23:00` / `Finish at 23:40`). OK on
   minutes submits; a finish target whose computed start is already past is refused
   with a message and the screen stays.
7. On submit: fill if needed → held → existing wait screen (Start now / Cancel).

## Surfaces

- `commands.h`: `CMD_SCHEDULE` (append-only), `cmd_req.schedule = { sel, mode, target }`,
  `enum schedule_mode` lives in `schedule.h`; `CMD_ERR_TIME` for "clock not set".
- `schedule.c/h` (pure, host tested): `sched_planned_start()`, `sched_planned_finish()`,
  `sched_parse_time()` (unix epoch digits or ISO 8601 with Z / ±HH:MM offset).
- `settings.h/c`: internal `SET_SCHEDULE_CYCLE` (packed `cycle_sel`, like recent cycle)
  and `SET_SCHEDULE_START` (unix seconds, 0 = none), helpers
  `settings_schedule_get/set()`.
- `status.c`: waiting JSON gains `"scheduled": true` for a schedule hold.
- HTTP: `POST /api/schedule` `{"cycle": key, "minutes": n, "temp": n,
  "start_unix": n}` or `{"cycle": key, "finish_unix": n}`.
- Web UI Control tab: cycle select + mode select + `datetime-local` + Schedule button.
- MQTT: `cmd/schedule_start` and `cmd/schedule_finish`, payload ISO datetime or unix
  seconds (or JSON `{"cycle": ..., "start_unix" | "finish_unix": ...}`) for the
  MQTT-selected cycle; availability topic `schedule/available`.
- Home Assistant: two discovered `datetime` entities, **Scheduled start**
  (`cmd/schedule_start`) and **Scheduled finish** (`cmd/schedule_finish`), state read
  from the waiting state JSON `start_unix` / `finish_unix`, available when a schedule
  can be set (idle, no hold, door closed, no fault, remote start, clock valid, not
  busy); they render the planned pair while waiting. Cancel uses the existing button.

## Approaches considered

- **Reuse the DND hold with a target epoch only** — simplest, but DND release logic is
  driven by `wallclock_dnd_end()` and DND semantics (refuse at go time, no persistence);
  mixing kinds would break DND. Chosen: add a kind to `cmd_wait` and branch in
  `wait_tick`.
- **Schedule inside the STM32** — rejected: needs power-board firmware changes and a
  link protocol change; the ESP32 already owns wall time (NTP) and cycle metadata.
- **HA via script/automation on `cmd/schedule` only** — works but needs YAML in HA;
  two `datetime` entities use HA's native picker and show the planned times.

## Verification

- STM32 host suite (`firmware/stm32/test`): new `test_schedule.c`; `test_mqtt_ha.c`
  entity count and predicates.
- Installer suite unchanged but run (`node --check`, `node --test`) and web UI
  `<script>` syntax check.
- ESP sources without ESP-IDF: stub-header syntax checks for modified files.
