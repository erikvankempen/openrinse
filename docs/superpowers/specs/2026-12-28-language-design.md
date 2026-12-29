# Language setting and translations

## Intent

Let the user pick the interface language (English default, plus French, German, Dutch, Spanish, Italian)
from the device and the web UI; translate all human-facing display text.

## Decisions

- Setting `language` (enum en/fr/de/nl/es/it, `DEVICE | REMOTE`, group Display and sound, NVS key
  `language`, default en). Device redraws on change; web reloads.
- Device strings: `uistrings.c` keeps the English table; per-language tables (`uistrings_fr.c` ...) hold
  sparse designated entries, NULL falls back to English. `str()` selects by the setting.
- New string ids: cycle display names (`S_CYC_*`), command/cart/setting error strings (`S_ERR_*`,
  `S_CART_ERR_*`, `S_SET_ERR_*`), language labels (`S_LANG_*`, native names, untranslated), setting
  label/hint. `cmd_res_str`, `cart_res_str`, `settings_err_str` return `str()`.
- Cycle display names localise on device and web (`cycle_name(id)` in uistrings.c; `cycle_title`,
  scr_idle, scr_settings, api `add_cycle_names`); persisted/API/MQTT cycle names and keys, HA select
  options, HA entity names, state enum values, event log stay English.
- Web UI: dictionary `TX` in `index.html` keyed by the English source string, `T()`/`TF()` helpers,
  `data-i` / `data-ip` attributes for static HTML; status JSON gains `language`; dynamic status
  values (state, phase, pause, cycle names) mapped through the dictionary; server error strings come
  translated from the device.
- Web-only strings (update page, pumps, log, dialogs, display logic) are dictionary entries.
- Font: `font_hero` regenerated with Latin-1 (0xa0-0xff) so accented menu titles render; other text
  fonts already cover it. Diginums fonts unchanged.
- Technical codes stay English: link/STM32 step/update diagnostics, debug page, log names.

## Verification

- Python check: every non-English table entry has the same printf conversion specifiers as English.
- Host suite, installer checks, web script `node --check`.
- LVGL renders of key screens in German and French (overflow check with the wider hero glyphs).
