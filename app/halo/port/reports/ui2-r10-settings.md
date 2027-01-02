# ui2-r10-settings — round 10 settings module (claude #810 items 1–6)

Owner: `ui2-r10-settings`. Files written (only these):

- `app/halo/port/ui/ui2_screens_settings.cpp`
- `app/halo/port/reports/ui2-r10-settings.md` (this report)

Preserved the concurrent app/data work and Claude's `7fa4f32` fix
(`setting_of_screen()` in `state_enter`) in this file. No edits to `ui2_app.*`,
`ui2_widgets.*`, `ui2_screens.h`, data (`halo_ui_data*`), other screen modules,
hosttest, vendor, display/system/core, build.sh, assets/ui2 or docs/ui2. No
commit/push, no device/adb, no Apple art, no GPL/LGPL, no private/secrets opened.

Labels: **verified** = ran on this host or via Hyperion; **measured** = pixel /
ink number from a host render/harness; **observed** = read in source;
**not run** = not tested on the player.

## 1. Reset Settings confirm (item 1)

- General → Reset Settings (`update_general_page`, `ui2_screens_settings.cpp:1916`)
  now calls `ui2_confirm_open(app, UI2_CONFIRM_RESET_SETTINGS)`; it never calls
  `hui_settings_reset()` directly.
- Cancel/outside/back changes nothing; only Confirm reaches the app action
  (`ui2_app.cpp`, owned by `ui2-r10-app`), which calls `hui_settings_reset()`,
  refreshes playback/services and toasts `Settings reset`.
- Error state: `app.reset_err_rc != 0` greys Reset Settings with sub
  `Unavailable` in `refresh_general` (`:1800`) and in the live guarded draw fill
  for error states (`draw_general_page`), mirroring Restart. `ops_leave`
  (`:4722`) clears `power_err_rc`, `reboot_err_rc` and `reset_err_rc` when the
  top Settings page is left.
- Preserved aliases: `settings_confirm_reset`, `confirm_reset`,
  `reset_settings_confirm`, `settings_error_reset` (app handles them first;
  group fallback also answers them at `:4958`). `settings_error_reset` uses the
  app's `hui_fake_set_reset_result(HUI_ERR_IO)` path.

## 2. Bluetooth / Wi-Fi scan UI (item 2)

Data source: `app.services.bt_scanning` / `wifi_scanning` (already refreshed by
the app every 250 ms and on `HUI_EV_SERVICES` / list events).

- Busy sign is shown **only** while `scanning = radio_on &&
  app.services.*_scanning` (`refresh_bt:2929`, `refresh_wifi:3226`). Busy name
  is `ui2_busy_picture(ui2_busy_frame(halo_ms()))` stored in the ViewSnap; the
  snapshot changes once per 83 ms only while scanning, so animation dirties
  the frame only then. When not scanning the busy field is empty and snapshots
  are stable (idle-clean **verified** in harness).
- List/placeholder text:
  - BT empty + scanning → `Searching...`; empty + idle → `No devices` (sub
    `Tap Devices to scan`).
  - Wi-Fi empty + scanning → `Searching...`; empty + idle → `No networks` (sub
    `Tap Networks to scan`).
  - Non-empty list keeps its rows (and busy sign) throughout a new search.
- Radio off: `refresh_bt` / `refresh_wifi` set a snapshot flag `VF_BT_ON` /
  `VF_WIFI_ON`; `draw_bt_screen` / `draw_wifi_screen` return after the switch
  card when off. No device/network list, no Devices/Networks header, no busy
  sign, no Sound Quality/AirPlay/DLNA rows; only the page bar and switch card.
- Results wait for the end of the search: while `services.*_scanning` is set,
  `refresh_bt_list:577` / `refresh_wifi_list:598` return **without calling**
  `hui_bt_devices` / `hui_wifi_networks`; the previous list (or empty) stays.
  When scanning falls (end event `HUI_EV_BT_LIST` / `HUI_EV_WIFI_LIST` or the
  500/800 ms refresh + scan-edge check in `update_bt_screen` / `update_wifi_screen`),
  the list is fetched once. `ops_event` refreshes the snapshot on list/services
  events. Header tap starts/stops the BT search (`hui_bt_scan`) and starts a
  Wi-Fi search (`hui_wifi_scan`); errors toast `ui2_err_label`.
- Switching a radio on turns it on via `hui_bt_enable`/`hui_wifi_enable`, sets
  the setting, starts a search (BT scan / Wi-Fi scan) and refreshes services so
  the busy sign appears as soon as the flag is set; switching off cancels/clears
  lists and services refresh.

## 3. Bluetooth rows (item 3)

- Pair no longer followed by connect:
  - list row (`update_bt_screen`, `:3180`): `paired ? hui_bt_connect :
    hui_bt_pair`; pair-only path never calls connect.
  - device detail (`update_bt_screen`, `:3080`): same rule; detail's connected
    check now also requires `services.bt_addr == g_bt_detail_addr`.
- Errors (including `HUI_ERR_BUSY`) toast via `bt_result_toast` (`:643`):
  busy → `Bluetooth is busy`, other errors → `ui2_err_label(rc)`. No retry loop.
- `refresh_bt_list` (`:577`) stably partitions fetched devices: `audio != 0`
  keep their order first, `audio == 0` stay in original order at the end.
  `refresh_bt` sets `RF_DIS` and `END_NONE` for `audio == 0` (grey `row_off`
  title, faded sub, no go arrow) and `update_bt_screen` skips connect on left
  tap; the arrow zone still opens the detail page where Connect is disabled
  with sub `Not an audio device`, while Forget/Sound Quality stay available.
  Audio devices keep order, paired/connected/blue state and codec line.
- Detail page `Forget Device` only pops on success; errors toast.

## 4. Status text / saved Wi-Fi out of range (item 4)

- `link_text` (`:630`) no longer returns `Idle` anywhere (`HUI_LINK_IDLE` →
  `On`). Settings top rows (`refresh_settings_top:700`) show:
  - Bluetooth: connected name, else `Not Connected` when link is idle, else
    Connecting/Starting/Failed, else `On` (setting on) or `Off`.
  - Wi-Fi: connected SSID, else `Not Connected` when idle, else
    Connecting/Starting/Failed, else `On` or `Off`.
- Wi-Fi rows (`refresh_wifi:3212`):
  - `rssi == 0` (saved, not seen in the search) → `wifi_bars_for(0) == 0` (no
    signal picture) and sub `Saved, not in range` (or `Not in range` if not
    saved). In the harness render on `wifi_results` the out-of-range row's
    signal-icon box had **0** dark pixels (**measured**).
  - Saved and seen → sub `Saved` with normal bars; connected → blue `Connected`
    with bars; normal bars thresholds unchanged (`< -80` 1, `< -65` 2, else 3).
- Chain: `wifi_bars_for` → RowSnap.bars=0 → `row_to_spec` leaves `r.wifi` null.

## 5. General / Screen and Sleep / Time wheel (item 5)

### General page (`refresh_general:1718`, `update_general_page:1853`)

Same 12-row layout (10 + 2 cards), all previously unavailable rows now wired
to the round-10 data ids; labels/ranges come from `settings_keys.h` and
`ui2-r10-data` defs:

| row | label | binding |
|---|---|---|
| 2 | Keys with Screen Off | Toggle `HUI_SET_KEYS_SCREEN_OFF` (CFG_KEYS_SCREEN_OFF) |
| 3 | Headset Keys | Toggle `HUI_SET_HEADSET_KEYS` (CFG_HEADSET_KEYS) |
| 4 | Pause on Unplug | Toggle `HUI_SET_UNPLUG_PAUSE` (CFG_UNPLUG_PAUSE) |
| 5 | Next Folder | Toggle `HUI_SET_FOLDER_SKIP` (CFG_FOLDER_SKIP) |
| 6 | Resume | Choice page (`SM_RESUME`) `HUI_SET_RESUME` (CFG_RESUME: Off/Track/Track and position) |
| 7 | Time | Opens `UI2_SCR_TIME` (nano-style wheel page) |

USB Mode, Language, About, Diagnostics, Reset Settings and Restart keep their
existing behavior; no General row is left unavailable. `HUI_SET_LED` is the
Screen and Sleep `Charging Light` switch; Player Off uses
`HUI_SET_IDLE_OFF_MIN`. No rows were removed from General because all listed
rows now have a real binding.

### Screen and Sleep (`refresh_sleep:1174`, `draw_screen_sleep_page:1225`, `update_screen_sleep_page:1292`)

- Brightness card unchanged; second card now has 2 rows at y=316: Sleep Timer
  (row 2) and Charging Light (row 3, switch `HUI_SET_LED`, default on, grey if
  forced disabled). Screen Off (local display preference) and Player Off
  (row 1) stay at the same coordinates; all fit on one screen (`bottom=460`).
- Player Off row sub is `Off` at 0 else `N min`; tapping opens `SM_PLAYER_OFF`,
  a generic slider page over `HUI_SET_IDLE_OFF_MIN` (0..120 min, step 1,
  range endpoints `Off` / `120 min`, live apply). The old local
  `player_off_choice` pref and choice list were removed.
- Charging Light row toggles LED setting on row tap.

### Time wheel page (`UI2_SCR_TIME`, internal id 45; `init_time_state:4191`,
`refresh_time:4218`, `draw_time_page:4312`, `update_time_page:4372`,
`save_time_page:4334`)

- Registered in settings group ops (`:4861`) and wired in `refresh_view`,
  `state_enter`, `ops_update`, `ops_draw`, `ops_event`; light bar title `Time`
  (launch override accepted).
- Layout (360×480): stripes page; two nano-style dark wheel panels
  (`card_dark` 9-slice at x12 w336, h110): time wheels at y36 (hour + minute,
  plus AM/PM in 12-hour mode; centered 2 or 3 columns), date wheels at y152
  (day, month name, year 2000..2099); 28 px row pitch with a selection band
  (fill + light lines) and faded neighbour rows; white `24-Hour Time` switch
  and `Time Zone` arrow row in a 2-row card at y272 (`UTC±HH:MM` sub); Cancel
  (`btn_slate`) and Save (`btn_navy`) buttons at y416 (48 high).
- Touch: pressing a wheel claims the finger and drags continuously
  (whole-pixel row offset); release snaps to the nearest value with wrap
  (hour 0..23 or 1..12 AM/PM, minute 0..59, AM/PM, day clamped to month length,
  month 1..12, year 2000..2099); tap on a wheel row moves by the tapped row
  delta. 24-Hour row toggles the pending mode (AM/PM column hides/shows);
  Time Zone row opens the `SM_TIMEZONE` slider page (step 15 min, -720..840,
  range labels UTC-12:00 / UTC+14:00). Returning from Time Zone shifts the
  wheel local time by the new offset while keeping the shown instant.
- Data: init reads `HUI_SET_CLOCK_24H` / `HUI_SET_TZ_MINUTES`, current Unix
  time from `halo_system_realtime_sec()` when `halo_system_clock_valid()`,
  fallback `app.diag.clock_ok/clock_unix`, then `hui_get_clock()`, then default
  2027-01-01 00:00 UTC; fields computed as UTC + timezone offset (per data
  report: core has no apply hook for CFG_CLOCK_24H / CFG_TZ_MIN, the UI applies
  the offset/format). Cancel pops without changing clock or settings. Save
  computes Unix seconds from the selected fields using the selected timezone,
  calls `hui_set_clock(unix)`, then `hui_setting_set(HUI_SET_CLOCK_24H, ...)`
  and `hui_setting_set(HUI_SET_TZ_MINUTES, ...)`, refreshes services, toasts
  `Time set` and pops. Errors from `hui_set_clock` toast and keep the page.
- Draw purity: all labels, month names, timezone text, wheel positions and
  rows are built in `refresh_time` / SState snapshots; `draw_time_page` only
  reads snapshot strings/positions and does no `hui_*`, formatting or layout
  lookups. Band guards cover panels, selection band, wheel text, card rows and
  buttons; `ops_draw` keeps its top-bar early-out. Idle-clean and full-redraw
  parity **verified** in harness.

## 6. AirPlay / DLNA (item 6)

`refresh_wifi` renders both rows always disabled (`RF_DIS`), off, with sub
`Unavailable`; taps are non-actionable regardless of caps (caps stay 0 and data
defs are disabled as well). Rows remain visible grey on the Wi-Fi page when the
radio is on; not enabled.

## 7. Verification

**Strict single-file compile (verified on this Mac):**

```text
c++ -std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wall -Wextra -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas ... \
  -c ui2_screens_settings.cpp -> rc=0, 0 warnings from the file
  (host object 525,280 B)
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wall -Wextra -Wpedantic ... -c ui2_screens_settings.cpp
  -> rc=0, 0 warnings from the file (mips object 676,280 B)
```

Only the 3 pre-existing vendor `Halo.h` `#pragma GCC` warnings are printed
when `-Wpedantic` is combined with `-Wno-unknown-pragmas`.

**Local host compile-only:** `HIBY_BUILD_DIR=<scratch>/r10-settings-build
app/halo/port/build.sh host --compile-only` → compiled 29 sources, rc=0 (only
pre-existing vendor `HALO_INLINE` macro warning). This is what the harness
linked against.

**Hyperion (`third_party/remote/run`, `nice -n 10`):**
`HIBY_BUILD_DIR=<scratch>/hibybuild-r10-settings-mips app/halo/port/build.sh
mips --compile-only` → compiled 29 sources for mips, rc=0 (only pre-existing
vendor `HALO_INLINE` warning). Full host+MIPS link / full hosttest not run by
this role (hosttest owner updating expected states).

**Temporary host harness** (`$TMPDIR/opencode/r10-settings-harness`, linked
with the staged current objects, fake data provider, host display, injected
deterministic clocks 1798761601 s / monotonic):
**157 checks, 0 fails (verified)**:

- screens 18..37 open, draw and have 0-pixel full-redraw parity;
- General: toggles rows 2–5 change only their setting; Resume row opens choice
  and `Track` applies; scrolled Time row opens `UI2_SCR_TIME`; Reset Settings
  opens confirm, Cancel leaves settings unchanged, success resets + toast
  `Settings reset`, error (`HUI_ERR_IO`) stays open with `reset_err_rc`, row
  disabled/grey, error cleared on leaving Settings;
- Screen and Sleep: Player Off opens slider, drag changes
  `HUI_SET_IDLE_OFF_MIN`; Charging Light toggles `HUI_SET_LED`; parity;
- Bluetooth: off shows switch-only page and taps in the list area do nothing;
  switch starts a 12 s scan; header tap stops scan and idle-clean holds with no
  busy sign; `bt_scanning` animates (dirty frames > 0 only while scanning);
  `bt_results` scan ends, audio devices sorted first, non-audio row tap does
  not connect, first audio row connects without busy toast, second audio row
  connects, detail opens and Connect works (using pair-only/connect rules);
- Wi-Fi: off switch-only page; `wifi_scanning` with fake remaining ms; after
  12000 ms fake tick results appear; Home connects; Cabin out-of-range row
  renders **0 px** in the signal-icon box; AirPlay/DLNA taps change no setting;
  long press forgets Cabin; connected and keyboard states plus parity;
- Time: parity and 40-frame idle-clean on `time`; 24h hour drag `00→01` +
  Save sets clock `1798765200` (2027-01-01 01:00 UTC); 12h minute drag Save
  `00:59`; 12h AM→PM drag Save `12:00`; 24-Hour switch pending + Save writes
  `HUI_SET_CLOCK_24H`; Time Zone subpage slider changes
  `HUI_SET_TZ_MINUTES` (dragged to +14h), back shifts display, Save keeps the
  same instant and writes tz; Cancel changes neither clock nor settings.

**Not run / gaps:** no device/adb/on-device timing; no full hosttest run
(hosttest owner notified of the new state names/changed General/Screen rows);
the Time wheel page has no shipped mock table, so its look was host-rendered
and parity/idle checked but not pixel-compared to a mock; Sound page's four
pre-existing unavailable rows (Stereo Width, Listening Sliders, Speed, Fade on
Skip) were left as before because `ui2-r10-data` exposes no hui ids for them.

## 8. Test states for hosttest

Sent to `ui2-r10-hosttest` via trochia; all legacy names remain. New/updated
semantics:

- Reset: `settings_confirm_reset`, `confirm_reset`, `reset_settings_confirm`,
  `settings_error_reset` (app-handled, group fallback too).
- General: `settings_general`/`general` (rows 2–5 toggles, row 6 Resume,
  row 7 Time, row 10 Reset confirm/error grey, row 11 Restart); `resume`;
  `time_zone`/`timezone`.
- Screen/Sleep: `screen_sleep`/`slider_page` (row 2 Sleep Timer y348, row 3
  Charging Light y412); `player_off` (slider over `HUI_SET_IDLE_OFF_MIN`).
- Bluetooth: `bluetooth`/`disabled_bt`/`bt_off`/`bluetooth_off` (radio off,
  switch only); `bt_scanning` (on + 12 s scan, empty list → `Searching...`,
  busy animates); `bt_results`/`bt_list`/`bt_on`/`bluetooth_on` (on + finished
  scan: audio first, audio=0 grey at end); `bt_connected`; `bt_detail`
  (first audio device); `bt_codec`/`sound_quality` unchanged.
- Wi-Fi: `wifi`/`disabled_wifi`/`wifi_off` (radio off, switch only);
  `wifi_scanning` (on + scan); `wifi_results`/`wifi_list`/`wifi_on` (Home,
  Attic, Guest, Studio, Cabin `Saved, not in range` last); `wifi_connected`;
  `wifi_keyboard`/`wifi_password` (on + scan results + keyboard).
- Time: app aliases `time`, `date_time`, `date_and_time`, `settings_time`,
  `time_wheel`, `time_page` (plus group fallback) → `UI2_SCR_TIME`; new
  `time_12h` / `time_24h` set `HUI_SET_CLOCK_24H` and open the same page.
- Fake radio defaults changed in data: caps bt/wifi=1, radios off. For the old
  disabled-radio expectations call `hui_fake_set_radio_caps(0, 0)` then restore
  `hui_fake_set_radio_caps(1, 1)`. Reset error injection:
  `hui_fake_set_reset_result(HUI_ERR_IO)` / `HUI_OK`.
