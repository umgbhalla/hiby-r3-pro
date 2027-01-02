# UI2 settings group (screens 18..37) — round 8

Owner: `ui2-screens-settings` (claude #711). Files added (only these):

- `app/halo/port/ui/ui2_screens_settings.cpp`
- `app/halo/port/reports/ui2-settings.md` (this report)

No edits to `ui2_app.*`, `ui2_screens.h`, `ui2_screens_home.cpp`, `ui2_widgets.*`,
`ui2_art2/*`, `ui2_fonts/*`, other screen modules, vendor/Halo, `halo_music_ui.*`,
`halo_ui_data*`, `halo_diagnostics.*`, core, hosttest, build.sh, assets/ui2 or
docs/ui2. Old flat UI still links and is untouched. No commit/push, no device/adb,
no Apple pictures/fonts. Labels: **verified** = ran in the host harness on this Mac;
**observed** = read in source; **proposed/not run** = not tested on the player.

## 1. What is built

`ui2_group_settings_ops(screen)` returns one ops table for catalogue screens 18..37;
`ui2_group_settings_tick` is a no-op; `ui2_group_settings_test_state` answers all
owned hidden states. All data and actions go through `hui_*`, `halo_diag_*`,
`halo_system_*` and `ui2_*` helpers; draws go through `ui2_widgets.h` only.
State lives in a small per-stack-slot `SState` (keyed by `app.pages[]` index) so
parent/child pages keep independent scroll/drag state during transitions.

- **18 Settings** — six v2 group cards on stripes: Bluetooth, Wi-Fi / Sound,
  Screen and Sleep, Library, General / Switch Off. Second line only when useful
  (BT/Wi-Fi state, song count + free space). Switch Off opens the app confirm
  dialog (`ui2_confirm_open(app, UI2_CONFIRM_POWER_OFF)`); error keeps the dialog
  open via app code and greys the row. Subpages push the same screen with
  `launch.mode`:
  - **Sound** — Equalizer / Digital Filter / Gain, Volume Limit / Balance /
    Gapless, Replay Gain, then scrollable DSD Mode, Stereo Width, Listening
    Sliders, Speed, Fade on Skip (latter four unavailable/greyed; no hui data).
  - **Screen and Sleep** — brightness card with sun icons and no-jump slider
    (`halo_system_brightness_set`, prefs `display/brightness` on release),
    Screen Off / Player Off local choice pages (prefs), Sleep Timer choice.
  - **Library** — v2 info_page: memory card meter, Free / Music lines,
    Automatic Scan switch (`HUI_SET_SCAN_AUTO`), Scan Now, Eject Card, last scan.
  - **General** — USB Mode, Language, Keys with Screen Off, Headset Keys, Pause
    on Unplug, Next Folder, Resume, Time (unavailable), About, Diagnostics,
    Reset Settings (`hui_settings_reset`), Restart (`UI2_CONFIRM_REBOOT`).
- **19 Equalizer** — dark page; on/off header switch with preset/“Custom” line
  and auto pre-amp label (`-max positive band -3.0 dB`); 10 bands at 31 Hz..16 kHz,
  centre fill from 0 dB, 0.5 dB drag steps, double-tap band resets to 0, top card
  shows `125 Hz   +2.5 dB` while held; Presets opens a choice page for
  `HUI_SET_EQ_PRESET`; Flat selects the Flat preset (or zeros all bands); header
  toggles `HUI_SET_EQ_ON`. All values use `hui_setting_get/set` (`-120..120`).
- **Choice pages** (20 DSD, 22 Filter, 26 Replay Gain, 28 Repeat, 32 Sleep,
  33 Language) — stripes + one card; selected blue + `check_blue`; disabled
  options (`disabled_options`, e.g. DSD DoP/Native) `row_off`/non-actionable with
  reason as foot note; Filter foot matches v2; Language (7 rows) scrolls; Sleep
  shows remaining time on the selected row's second line. Whole disabled setting
  renders one grey row + note.
- **21 Gain / 29 USB Mode** — confirm-choice template: tool strip Cancel/Set (blue),
  option card with second lines, foot notes. Gain applies `HUI_SET_GAIN` only on
  Set. USB selects locally, Set calls `hui_stop()` + refresh first for Storage/USB
  DAC, then `hui_set_usb_mode()`, refresh services and pop on `HUI_OK`; failure
  stays with a toast; unavailable caps/executable option disabled, Set greyed,
  Cancel always works.
- **23 Balance / 24 Max Volume** — slider page template with card, track/fill/knob
  from `ui2_slider_drag_*` (never jumps on tap); Balance has L/R signs, centre
  mark, double-tap resets 0, dB value. Max Volume (head “Volume Limit”) shows `%`;
  raising above 70 opens a modal local dialog Cancel/Set (settings not changed
  before Set; lowering works directly); applied via `HUI_SET_VOLUME_MAX`.
- **25 Gapless / 27 Shuffle** — switch-row pages using `HUI_SET_GAPLESS` /
  `ui2_apply_setting(HUI_SET_SHUFFLE)` (shuffle also calls `hui_set_shuffle`).
- **30 Bluetooth** — disabled card if `!caps.bt`/force-disabled; otherwise switch
  row, Devices header + busy spinner (12 frames, 83 ms) with header tap to
  start/stop scan, device cards (tap row pair/connect/disconnect, tap `go_blue`
  arrow opens device page), Sound Quality card opening `HUI_SET_BT_CODEC` choice
  (`Automatic/SBC/AAC/LDAC/UAT`); device page Connect/Disconnect, Forget
  (`hui_bt_forget` + pop), Sound Quality; list refresh 500 ms, list event refresh.
- **31 Wi-Fi** — disabled card if `!caps.wifi`/force-disabled; otherwise switch
  row, Networks header + spinner (header tap scan), network rows with lock +
  signal bars, tap connects (secured unsaved opens `ui2_keyboard_open`, Done
  callback calls `hui_wifi_connect(ssid, password)`), long-press 600 ms forgets a
  saved/connected network (`hui_wifi_forget`), AirPlay/DLNA rows disabled when
  caps absent; refresh 800 ms / list event.
- **34 Storage** — scrollable facts: memory card meter + Free/Music, USB disk and
  internal storage cards with capacities/Unsupported/Not inserted states;
  `caps.storage_info` false renders unavailable card.
- **35 Library Rescan** — info page: Automatic Scan switch, Start/Cancel Scan row
  and button (`hui_scan(1)` / `hui_scan_cancel()`), Progress counts, Folder path,
  Eject Card; live status from `app.scan` / `hui_get_scan_status`.
- **36 About** — facts rows Device, Firmware, UI, Core, DAC, Battery %, Serial
  (when present), last row Licences; unavailable card if `!caps.about`; synthetic
  preview note; scrollable.
- **37 Diagnostics** — section cards Power (Battery, Voltage), System (Memory,
  CPU, FPS, Frames, Present, Uptime, Time), Screen (Buttons, LED Test, SD Card)
  using `halo_diag_format_*` and `app.diag/keys/led`; unavailable values greyed/
  non-actionable. Buttons row formats live down mask + last press + wakes and
  marks dirty on key changes; LED Test row starts red → steps green/blue/white →
  stops (zero + pattern 1) via `halo_diag_led_*`, and leaving Diagnostics calls
  `halo_diag_led_restore()`; SD card row shows format + mount/error reason.
  LED/keys signatures mark dirty so live changes repaint; disabled when
  `!caps.diagnostics`.
- Header/rows/common scroll: vertical drag scrolling (clamped, whole-pixel),
  row tap after 44 px guard, pressed-row highlight (`card_selected`/row_sel),
  horizontal back swipe left to app, controls claim finger on press (sliders, EQ
  bands, modal dialog).

Old semantics preserved: `hui_setting_get/set/def`, `disabled` and
`disabled_options`, `ui2_setting_force_disabled` (caps + def disabled), disabled
options non-actionable, EQ preset/band mapping (`0.1 dB`), gain low/high, repeat
off/all/one, sleep timer options, language list, scan auto, USB stop-before-switch,
LED restore on leave, fake preview notes for Storage/About.

## 2. Hidden test states implemented (`ui2_group_settings_test_state`)

Returns 0 handled (unknown returns -1):

`settings`, `settings_cards`, `settings_end`, `settings_sound`, `sound`,
`sound_page`, `settings_screen`, `screen_sleep`, `screen_and_sleep`,
`slider_page`, `settings_library`, `library_info`, `info_page`,
`settings_general`, `general`, `screen_off`, `player_off`,
`settings_confirm_off`, `settings_switch_off_confirm`, `confirm_power_off`,
`dialog_switch_off`, `settings_error_off`, `settings_confirm_restart`,
`settings_restart_confirm`, `confirm_reboot`, `settings_error_restart`,
`eq`, `eq_center`, `eq_bands`, `eq_curve`, `eq_off`, `eq_on`, `eq_presets`,
`eq_preset`, `eq_drag`, `equalizer_drag`, `equalizer`,
`disabled_dsd`, `dsd_mode`, `dsd`, `gain`, `gain_confirm`, `gain_high`,
`filter`, `digital_filter`, `choice_page`, `balance`, `balance_left`,
`max_volume`, `volume_max`, `volume_limit`, `max_volume_confirm`,
`volume_limit_confirm`, `gapless`, `replaygain`, `replay_gain`, `shuffle`,
`repeat`, `usb_mode`, `disabled_usb`, `usb_confirm`, `bluetooth`, `disabled_bt`,
`bt_scanning`, `bluetooth_scanning`, `bt_detail`, `bluetooth_devices`,
`bt_codec`, `sound_quality`, `wifi`, `disabled_wifi`, `wifi_scan`,
`wifi_scanning`, `wifi_keyboard`, `wifi_password`, `sleep_timer`, `language`,
`storage`, `disabled_storage`, `storage_info`, `rescan`, `scan_auto`,
`rescan_running`, `scan_running`, `scanning_rescan`, `rescan_idle`, `about`,
`disabled_about`, `about_page`, `diagnostics`, `disabled_diagnostics`,
`diagnostics_lower`, `diagnostics_buttons`, `diagnostics_led`,
`diagnostics_sd`, `diagnostics_buttons_led_sd`, `diagnostics_rows`,
`diagnostics_led_active`.
(The app shell still handles `settings_confirm_*` first and `battery_low`;
group aliases remain usable directly.)

## 3. Verification (host, this Mac)

**Compile (verified, strict `-Wall -Wextra -Wpedantic`):**

```text
host c++ -std=gnu++17 -O2 ... -c ui2_screens_settings.cpp -> rc=0, 0 warnings, 117,408 B
zig c++ mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static ... -> rc=0, 0 warnings, 483,148 B
full host build.sh host in a temp build dir (nice -n 10) -> compiled 29 sources,
  linked halo_host, rc=0 (only pre-existing vendor HALO_INLINE warning)
```

**Temporary host harness** (in `$TMPDIR/opencode/ui2-settings`, linked with the
real `halo_begin`/`halo_hiby_frame_at` driver, fake data provider and host display):

- **187/187 checks pass**:
  - all catalogue screens 18..37 open via `screen_show` and draw;
  - Settings card/subpage navigation, Switch Off confirm open/Cancel/error/Cancel,
    restart state, General restart confirm, Sound scroll to DSD, Language scroll
    select last option, General scroll to Restart;
  - choice taps (Filter, DSD with disabled option, Repeat, Language, Sleep),
    toggles (Gapless, Shuffle), Gain Select/Cancel (not applied before Set),
    USB disabled stays and Cancel backs, Balance drag + tap-no-jump + double-tap 0,
    Max Volume >70 confirmation Cancel/Set and lowering, EQ drag/quantize,
    double-tap 0, Presets page, Flat, on/off header toggle;
  - Rescan running/cancel/start via buttons, Storage/About/Library/Screen pages;
    Diagnostics states incl. LED active + restore on leave; disabled BT/WiFi;
    Wi-Fi keyboard opens; unknown state returns -1;
  - **full-redraw parity** on 22 representative states (`halo_damage_all` vs
    incremental: 0 differing framebuffer pixels);
  - **idle clean** 40 frames no damage on Settings, Equalizer, About (with sleep
    timer off).
- Not exercised here: hardware-enabled Bluetooth / USB / Wi-Fi branches because
  the fake provider reports `caps.bt = caps.wifi = caps.usb_* = 0` and setting
  defs disabled; paths were read/reviewed only (all calls via `hui_bt_*`,
  `hui_wifi_*`, `hui_set_usb_mode`). LED/button fixture paths were not driven
  with HaloDiagPaths fixtures in this harness (enter/leave restore exercised;
  APIs are the standard `halo_diag_*` calls).
- No on-device run, no timing measurement, no PNG comparison against mockups
  (coordinates taken from UI2-SPEC v2 tables/mock code).
- Notes/limits: Max Volume confirmation is a local modal because the app confirm
  overlay only owns power/restart; its dim is a local 60 % fill over content
  (proposed; rare modal). Screen Off/Player Off are local persisted choices since
  `hui_setting_*` has no IDs for them; brightness uses `halo_system_*`. Additional
  Sound rows (Stereo Width, Listening Sliders, Speed, Fade on Skip) and General
  key/time rows are shown greyed/unavailable because the current data interface
  has no setting IDs/actions for them. Wi-Fi forget is a 600 ms long-press on a
  saved/connected network; Bluetooth scan is a tap on the Devices header (plus
  enable auto-scan) since v2 has no scan row. All these are documented here and
  can be remapped if the final spec text changes.
