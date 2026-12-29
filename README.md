<p align="center"><img src="docs/banner.jpg" alt="OpenRobert — open-source smart integration & control for compact smart dishwashers" width="100%"></p>

# OpenRobert

Open firmware for the Daan Tech Bob dishwasher with carefully curated UX/UI and [plenty of new and improved features](#features).  
Fixes known safety flaws and bugs of stock firmware, more on that [below](#safety).

> [!NOTE]
> This project is not affiliated with, endorsed by or supported by Daan Tech. This repository does not contain any proprietary Daan Tech software, firmware, or copyrighted assets. 
> All product names, trademarks, and registered trademarks are the property of their respective owners.

## About OpenRobert

**OpenRobert** is a hard fork of [openrinse](https://github.com/openrinse/openrinse) by **Matthias Hermeling**. It started as a personal fork and has since been renamed and rebranded: name, UI text and assets were changed so it is not presented as the original project. The code base stays MIT licensed, and the firmware, safety fixes and UI design are his work.

This fork is developed independently and may diverge further from upstream; it is not affiliated with or endorsed by the openrinse project. Upstream changes can be merged when they make sense, but there is no commitment to stay in sync, and features, behaviour and release versions (`v0.4.8.2-Erik` and similar) differ from the original. Fork additions are Copyright (c) 2026 Erik van Kempen and are covered by the same MIT licence (see `LICENSE`).

Thank you to Matthias Hermeling for creating openrinse.

**Main additions in this fork:**

- **Delayed start / expected finish** — schedule a program for a specific start or finish time with a preview of both times, a final Schedule / Cancel step, tank filling at scheduling time (fixed supply) and persistence across reboots. Available on the device, in the web UI, over HTTP (`POST /api/schedule`) and in Home Assistant (`scheduled_start` / `scheduled_finish` datetime entities).
- **Interface languages** — English, French, German, Dutch, Spanish and Italian for the device screen, web UI and messages, switchable in Settings → Language.
- **Efficient cycle** — an extra 40-minute, 65 °C wash program.
- **Pre-Rinse, Delicate and Sanitize cycles** — a cold pre-rinse to stop food drying on, a gentle 25-minute program for glasses and plastics, and a 45-minute 72 °C hygiene program.
- **Cycle descriptions, icons and compact cycle screen** — every program has a one-line description and themed icon, shown on the device cycle screen with water/energy/cost pills and larger readable time/temperature chips.
- **Maintenance submenu** — Maintenance, Flush and Drain moved to Settings → Maintenance; Daily, Glass and Fruit are hidden by default and can be enabled under Cycles.
- **Ignore cassette** — setting for using detergent blocks in the tub with the (empty) cassette still fitted; skips cassette dosing/read prompts and hides the cassette counter and menu entry.
- **Fill the tank** — main-menu action for a fixed water supply to fill the tank until the float reads full, without starting a cycle.
- **Cycle history and totals** — history ring of the last 1,024 cycles with water, energy and cost totals on the device and in the web UI.
- **Maintenance and health tracking** — filter/heating-pad maintenance counter with due warnings, plus rolling health trends and predictive heater/fill/fault warnings.
- **Custom presets** — up to six saved custom cycle presets on the device and in the web UI.
- **Flexible pricing and tariff scheduling** — four-decimal € prices, separate peak and off-peak €/kWh prices with an easy-to-edit two-tariff weekly schedule (drag to paint hours, day toggles, Dutch preset), optional day-ahead prices over MQTT, and cheapest-start scheduling.
- **Phone setup QR onboarding** — Settings → Phone setup shows a QR code to join the open setup AP on first install (captive portal opens `/setup`) and a LAN-IP QR code to open the web UI once connected to home Wi-Fi.
- **Illustrated setup guide** — full hardware, installer and onboarding walkthrough in `GUIDE.md`.

## Device interface

<table>
  <tr>
    <td align="center"><img src="docs/screenshots/efficient-cycle.png" width="320" height="240" alt="Efficient cycle screen"><br><sub>Efficient cycle</sub></td>
    <td align="center"><img src="docs/screenshots/delayed-start.png" width="320" height="240" alt="Delayed start confirmation screen"><br><sub>Delayed start</sub></td>
    <td align="center"><img src="docs/screenshots/fill-tank.png" width="320" height="240" alt="Fill the tank menu tile"><br><sub>Fill the tank</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/screenshots/tank-fill.png" width="320" height="240" alt="Tank filling screen"><br><sub>Tank fill</sub></td>
    <td align="center"><img src="docs/screenshots/language.png" width="320" height="240" alt="Language setting with flags"><br><sub>Language</sub></td>
    <td align="center"><img src="docs/screenshots/running-wash.png" width="320" height="240" alt="Running wash screen"><br><sub>Running a wash</sub></td>
  </tr>
</table>

<sub>Rendered from the firmware's LVGL screens at 320 × 240. Values are sample state.</sub>

## Status

Early release. Firmware has been tested extensively on a reference machine and development rig.

Support is tied to stock firmware versions, which are automatically identified by the installer.

| Item | Supported | Unsupported |
|---|---|---|
| ESP32 (shown as stock version) | 8.0.2, 8.0.3, 10.2.2 | 6.1.6, 6.1.0 |
| STM32 | 4.0.3, 4.0.6, 6.1.1 | |
| ESP32 board revision | V2.4 | V1.1 |

Versions listed as supported: These versions have been analyzed for full hardware compatibility with OpenRobert.

Versions listed as unsupported: The early pre-order/launch units don't have a functional STM32 update path, so OpenRobert cannot be installed. Upgrading to newer boards with the "Kit Evolution V10" is recommended.

Versions not listed: The installer generates a shareable debug package (logs and version details only, no firmware), attach it to a GitHub issue on this repository so support can be added.  
If you're feeling lucky: Units from OS version 8.x.x onwards all appear to be compatible, and the installer lets you force an install. If the backup was successful, you can restore it later if there are any problems.

## Installation

> [!WARNING]
> Provided as is, without warranty (see `LICENSE`). Use at your own risk. Installing OpenRobert may void the dishwasher manufacturer's warranty.

The OpenRobert installer will automatically create a backup, allowing you to restore your dishwasher to factory firmware.  
Aborting at any point before the install step leaves your dishwasher unmodified.  
The installer backs up both controllers before writing anything; a saved backup can be used to restore the stock firmware.

For a complete illustrated walkthrough from opening the front panel and wiring the UART adapter through phone onboarding and home Wi-Fi, see **[GUIDE.md](GUIDE.md)**. Use the [OpenRobert web installer](https://erikvankempen.github.io/openrobert/) (Chrome or Edge on a computer with a 3.3 V USB-UART adapter). It is hosted on GitHub Pages with the latest release's firmware served next to the page (`.github/workflows/pages.yml` shows the site layout). The original project's installer at `openrinse.github.io` installs upstream openrinse, not OpenRobert.

## Features

**Cycles**
- All stock cycles
- Accurate remaining and finish time from the power board's cycle state, not an estimate
- Stock cycles contain various obvious mistakes depending on version, all fixed here
- Stock uses rinse aid wrong in most cycles, OpenRobert always doses rinse aid in the last bath before drying
- Do not disturb (instead of "delayed start")
  - One or more do-not-disturb time ranges, set in the web UI
  - Starting a cycle will automatically delay it until the end of the range and show the predicted finish time
  - Water tank is filled right away since some people might use a tap diverter. If you have a continuous water supply, the end-of-cycle fill will effectively skip this.
  - "Start now" override available
  - You can open the door during the delay, but don't forget to close it or the cycle will fail to start
- Delayed start / expected finish
  - Optional, separate from the normal flow: an entry after Custom in the main menu (also web UI and Home Assistant)
  - Pick a program, then "Start at" or "Finish at" and a time in 10-minute steps with prev/next/OK (hold next to scroll); the edited hour or minute is highlighted above a value strip, and a final confirmation offers Schedule / Cancel. "Finish at" derives the start from the program duration and the screen previews both times
  - Fills the tank at scheduling time if it is not full (fixed supply), then holds the start; the schedule survives a reboot
  - Starts at the planned time once the machine is idle, the door is closed and the tank is full; "Start now" or cancel any time
  - Home Assistant: "Scheduled start" and "Scheduled finish" datetime entities (MQTT `cmd/schedule_start`, `cmd/schedule_finish`); HTTP `POST /api/schedule`
  - Cheapest-by tariff scheduling (web UI: mode "Cheapest by" / MQTT `cmd/schedule_cheapest` / HTTP `{"cheapest":true,"finish_unix":...}`) picks the cheapest minute-aligned start before a finish deadline
- Tariff settings (web UI only): two-tariff weekly schedule (`tariff_cheap_hours`, 42-char hex mask; drag to paint or click a day) with peak and off-peak energy prices used for cycle/history cost estimates, or day-ahead prices via MQTT
- Saved custom-cycle presets (web UI, device main menu before Custom, and `/api/presets`)
- Browser history page: totals for cycles/water/energy/cost (prices in €0.0001 units, shown as euro decimals in settings), recent runs, maintenance counter/reset and health warnings
- Filter and heating-pad maintenance reminder: cycle counter with configurable interval (`maintenance_interval`, default 20), idle-screen warning and one-click reset; also Home Assistant button/sensors
- Cycle history (1,024-run ring in the `storage` partition) and health trends: heating-rate and fill-time baselines with predictive warnings, plus fault streaks
- Recalibrated cycle energy estimates (measured Efficient and Custom 40/70 runs, heater/pump/loss model)
- MQTT day-ahead prices: publish retained JSON to `<prefix>/cmd/prices` (e.g. `{"start":"2026-12-29T00:00:00Z","step":3600,"prices":[0.3529,...]}` or slots with `start`/`price`); stored in RAM, no device tariff UI
- HA stats entities via retained `<prefix>/stats`: total cycles/water/energy/cost, maintenance cycles/due, reset button, health warning, heating rate and fill time

**Interface**
- Modern, clean Material 3 style UI
- Optimized for responsiveness and framerate
- Customizable melodies via RTTTL
- Adjustable beeper volume (can also go louder than stock)
- Light customization and smooth fades
- UX approach minimizes interaction for everyday tasks
- Interface languages: English, French, German, Dutch, Spanish and Italian (Settings → Language; device screen, web UI and messages)
- 24 h time

**Cassette and dosing**
- Cassette support
- Built-in rewinder: You can reset the cassette directly from the main menu
- External reservoir mode (for external detergent & rinse-aid reservoirs)
  - No cassette or EEPROM hack needed
  - Configurable cycle counter
  - Maintenance cycle reuses detergent with a 30-cycle dose
  - Configurable maintenance descaler source: pause and add manually / skip / swap reservoir
- Dose scaling per pump, 0..200 %; intended for external reservoir mode and water hardness fine-tuning
- Disconnected or seized dosing pump warning (experimental)

**Network**
- Local only except for update check which can be disabled
- Web UI: status, start, all settings, log, debug
- Device Settings → Phone setup: QR code to join the setup access point (captive portal opens setup) after first install, or QR code opening the web UI on the local network once connected to Wi-Fi
- Home Assistant autodiscovery via MQTT
- Remote start (disabled by default)
- Optional web password

**Updates and recovery**
- OTA from this fork's GitHub releases (default `erikvankempen/openrobert`) or by upload
- Update repository/URL can be changed at any time
- Insecure OTA sources or changes to OTA settings need physical confirmation by default
- Power board firmware is bundled and managed by OpenRobert
- Automatic rollback, manual rollback and safe mode

**Web installer**
- Web app (Web Serial); needs a 3.3 V USB-UART adapter
- Full backup of both controllers before anything is written
- Identifies supported versions
- Restore to stock from the private zip
- Relies on ESP32 and STM32 ROM bootloader: Recovery always possible

**Safety & Diagnostics**
- STM32 handles all output logic and safety
- Monitoring and hardened checks for detectable faults like a failed or stuck-on heater
- Debug UI let's you test all inputs and outputs for easy troubleshooting and repairs
- Only aborts a cycle if required
- See Safety section for full overview

**Missing a feature?**
- Request it and be clear about how and why you are going to use it. Good UX decisions need to come from somebody using the feature.
- UV will be added if there's evidence of it actually working. The effectiveness of UV-C during a cycle is questionable and the test of one user in the dry cycle came back with zero ozone smell.

## Safety

The safety analysis below comes from the upstream [openrinse](https://github.com/openrinse/openrinse) project by **Matthias Hermeling**, based on analysis and measurements of stock firmware versions ESP32 8.0.x / 10.2.2 and STM32 4.0.3 / 4.0.6 / 6.1.1, and is reproduced with attribution. OpenRobert carries these findings forward.

> This is what initially started this project. The stock firmware my unit was shipped with is quite buggy. Most of those bugs affect day to day usability, but one of them is significantly worse: The firmware can freeze with the outputs latched, running the pump and heater indefinitely. I came home to a burning enamel smell, realizing that my dishwasher must have been running for over 8 hours straight, far beyond the rated duty cycle. I contacted the manufacturer, and they sent me a new identical board, with a newer firmware version. I swapped it and the same issue happened again, many months later. My trust in their software is pretty much gone.
>
> — Matthias Hermeling, openrinse

> [!NOTE]
> The manufacturer started shipping new units with seemingly completely reworked v10 firmware end of 2023, which appears to fix the lockup described above, and mitigates other safety concerns.  
> For previous owners it's only available as an upgrade kit where both boards have to be fully replaced.

Stock behaviour from the upstream analysis and measurements. Instead of a clear root cause for the lockup, this revealed many possible causes, because of an architecture that lacks even the most basic hardening.

The upstream analysis also notes that the 10.2.2 firmware is a 2023 build, found on a unit connected to Wi-Fi in late 2026; even with functional OTA, updates and security patches do not appear to be regular.

| Situation | Stock (ESP32 8.0.x, STM32 4.0.3/4.0.6) | Stock (ESP32 10.2.2, STM32 6.1.1) | OpenRobert |
|---|---|---|---|
| Watchdog | Not used | STM32: not used, ESP: interrupt watchdog only, effectively no task watchdog | Both chips have hardware watchdog configured to resolve any stall |
| Blocking receive | Message receive blocks without timeout (ESP lockup causes STM32 to lock up) | STM32 receive has timeouts, ESP can still lock up (but is no longer safety relevant) | Everything has a timeout |
| Link loss during cycle | Same as above: Power board stops with all outputs as they were | All outputs off when a step ends | ESP is irrelevant for safety. Cycle continues with safety intact and the event is logged. ESP does not attempt to reset STM during a cycle and will attempt recovering communication afterwards |
| Phase and cycle duration | No limit | ESP sends each step with a duration and STM32 enforces it, no additional limits | Phase duration is monitored and triggers a fault if exceeded. Cycle: 4 h, then cancel and drain |
| Outputs at phase ends | Output of circulation pump and heater isn't cleanly managed during phase transitions, multiple conditional loops | All outputs off when a step ends | Cycle is defined in one table, one supervisor sets outputs |
| Door opened | Only hardware interlock for all mains loads; fill pump (might depend on revision), dosing pumps, door actuator are firmware only | Same hardware interlock; STM32 only reports door, ESP has to send pause | All outputs off within 50 ms in any state; resume needs user interaction |
| Heater without effect (failed disk, open thermofuse) | Not detected; cycle runs cold | Not detected; cycle runs cold | Detected via temperature slope: heater off, fault reported, cycle completes cold |
| Invalid custom cycle values | Can cause lockup | no clamping for temperature | Validated against fixed limits |
| Remaining time | Independent timer; stays at 00:01 when communication fails | Independent timer; stays at 00:00 when communication fails | Read from STM state |
| STM update | no read-back; failed writes can softbrick | Read-back added but ineffective; vector table written first; no retry or repair | Read-back verify, vector table written last; automatic repair with up to 3 attempts |
| Network | *Undisclosed* | - | No cloud service; Default physical confirmation for updates; Dependency updates |

> [!NOTE]
> Based on the observations above, the upstream author recommends keeping stock firmware disconnected from the cloud. These observations apply to the tested stock versions; later releases may differ.

Additional checks in OpenRobert:
- Water overtemperature: heater off above 80 °C or setpoint + 10 °C, fault, cancel and drain
- Heater requires: door closed, valid temperature, water present, circulation pump running
- Temperature sensor plausibility (range, open/short)
- Invalid output combinations are refused
- Unexpected reset or power loss during cycle: detected, fault, drain offered
- All faults and resets logged, shown on device, web UI, Home Assistant

Heater disk overtemperature is only covered by safety thermostat and thermal fuse.

## Hardware tips

If you hear a cheap rattle from the beeper: that's actually the keypad and easily fixed if you're opening your front panel anyways.  
Attach ~2mm thick pieces of foam (as soft as possible, cut thinner strips if it's firm) to gently preload the button assembly:

2.54mm standard pin headers neatly fit the debug header, and a jumper can be used for GPIO0. Soldering them is a little tricky and wires remain the recommended method.

## Building

| Part | Toolchain | Command |
|---|---|---|
| Power board (`firmware/stm32`) | CMake 3.20+, Arm GNU Toolchain 14.2.rel1 | `cmake -S . -B build -DARM_TOOLCHAIN_DIR=<toolchain> && cmake --build build` |
| Power board host tests | gcc/any | `cmake -S test -B build-test && cmake --build build-test && build-test/core_test` |
| Display board (`firmware/esp32`) | ESP-IDF 6.0.1 (`espressif/idf:v6.0.1`); requires STM32 build output | `docker run --rm -v <repo>:/openrobert -w /openrobert/firmware/esp32 -u $(id -u):$(id -g) -e HOME=/tmp espressif/idf:v6.0.1 idf.py build` |
| stubby (`firmware/stubby`) | Same as above | `docker run --rm -v <repo>:/openrobert -w /openrobert/firmware/stubby -u $(id -u):$(id -g) -e HOME=/tmp espressif/idf:v6.0.1 idf.py build` |
| Installer (`installer`) | Node.js 22 for tests | `node --test` |

## Repository

| Path | Content |
|---|---|
| `firmware/stm32` | Power board firmware |
| `firmware/esp32` | Display board firmware |
| `firmware/common/link` | Link protocol between STM and ESP |
| `firmware/stubby` | ESP installer stub for backup / recon / install |
| `firmware/cmake` | Version and build id |
| `installer` | Web Serial installer |
| `GUIDE.md` | Illustrated setup guide from hardware wiring to home Wi-Fi onboarding |
| `THIRD_PARTY.md` | Third-party components and licences |
| `LICENSES/` | Licence texts of third-party components |

## Licence

See `LICENSE`. Third-party components: `THIRD_PARTY.md`.
