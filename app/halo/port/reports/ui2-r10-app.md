# ui2-r10-app — round 10 app and shared widget support (claude #810)

Owner: `ui2-r10-app` (subagent). Files changed (only these + this report):

- `app/halo/port/ui/ui2_app.cpp`
- `app/halo/port/ui/ui2_app.h`
- `app/halo/port/ui/ui2_screens.h`
- `app/halo/port/ui/ui2_widgets.cpp`
- `app/halo/port/ui/ui2_widgets.h`
- `app/halo/port/reports/ui2-r10-app.md` (this report)

No edits to `ui2_screens_settings.cpp`, library/now/misc modules, `halo_ui_data*`,
hosttest, `ui2_draw.*`, `ui2_art*`, fonts, Halo/vendor, display/system/core,
`build.sh`, assets/ui2, docs/ui2 or other reports. No commit/push. No device/adb.
No Apple art/fonts, no GPL/LGPL, no private/secrets opened.

Labels: **measured** = ran in the host build/harness on this Mac;
**observed** = read in source; **not run** = not exercised on the player or not
run in this agent's final tree.

## 1. Reset Settings confirm action (#810 item 1)

- `ui2_app.h:38`: `UI2_CONFIRM_RESET_SETTINGS = 3` added to the confirm enum;
  `Ui2App::reset_err_rc` added beside `power_err_rc` / `reboot_err_rc`.
- `ui2_app.cpp` `ui2_confirm_open`: refuses to open Reset while
  `reset_err_rc != 0` (same rule as Switch off / Restart).
- Dialog geometry, red/blue button pictures and hit boxes are the existing
  `dialog` box/cancel/confirm geometry (`kDlgX/Y/W/H`, `kDlgTouchY/H`,
  `kDlgCancelTouchX`, `kDlgConfirmTouchX`).
- `draw_confirm_dialog`: Reset state shows title `"Reset settings?"`, body
  `"All settings return to"` / `"their defaults."`, buttons `"Cancel"` (navy)
  and `"Reset"` (red). Failed state shows `"Reset unavailable (<rc>)"` and
  keeps the red button dimmed/disabled. Switch off / Restart text and buttons
  are unchanged.
- `update_confirm_dialog`: Confirm dispatches `hui_settings_reset()` for Reset.
  On `HUI_OK`: closes the dialog, refreshes playback/services snapshots and
  pushes the existing toast `"Settings reset"` (the old immediate-reset
  feedback). On a negative/error return: keeps the dialog open, sets
  `confirm_err_rc = rc < 0 ? rc : -1` and mirrors it into `reset_err_rc`, so the
  red button is disabled and re-opening is blocked while the error stands.
  Cancel closes with no action; a tap outside the buttons does nothing; the
  modal blocks page/bar/back input as before.
- `reset_home_state` clears `reset_err_rc` with the other per-visit errors.
  Settings module is asked to clear `app.reset_err_rc` on Settings SM_TOP leave
  alongside `power_err_rc` / `reboot_err_rc` (message #814).
- Named test states handled in `ui2_app_test_state` before module hooks:
  `settings_confirm_reset`, `confirm_reset`, `reset_settings_confirm`,
  `reset_confirm` (anim 1, action/shown action Reset, err 0) and
  `settings_error_reset` (sets `confirm_err_rc = reset_err_rc = HUI_ERR_IO`).
  Existing `settings_confirm_off` / `settings_switch_off_confirm` /
  `confirm_power_off` / `settings_confirm_restart` / `settings_restart_confirm`
  / `confirm_reboot` states and Switch off / Restart / battery-low behavior are
  preserved.

Text fits the 316 px dialog (measured with `ui2_text_style_width`): title
`"Reset settings?"` 136 px (max 256), line 1 137 px, line 2 92 px, red button
`"Reset"` 50 px (max 118), error `"Reset unavailable (-12)"` 154 px (max 256).

## 2. Internal `UI2_SCR_TIME` page support (#810 item 5)

- `ui2_screens.h`: internal id `UI2_SCR_TIME` appended after `UI2_SCR_LOCK`
  (value 45; `UI2_SCR_MAX = 46`). Catalogue `0..37` names/count (`38`) unchanged;
  existing internal ids Album 38 .. Lock 44 unchanged.
- `ui2_app.cpp`: `kInternalNames` adds `"Time"` at index 7;
  `screen_group_impl(UI2_SCR_TIME) = UI2_GROUP_SETTINGS`, so `ops_for_screen`
  first asks `ui2_group_settings_ops(UI2_SCR_TIME)` (settings module returns
  `&kOps` for its Time page), with the generic weak fallback until then.
  `bar_flags_impl` returns default `0` (silver/light bar with back sign, title,
  battery/signs, `bar_shadow`), matching UI2-SPEC v2 "Silver bar (browsing,
  settings)". `open_catalog` has a `UI2_SCR_TIME` case with default title
  `"Time"`; `ui2_nav_push` also accepts a `Ui2Launch.title` override such as
  `"Date & Time"`.
- Test-state aliases in `ui2_app_test_state`: `time`, `date_time`,
  `date_and_time`, `settings_time`, `time_wheel`, `time_page` -> open
  `UI2_SCR_TIME` through `open_catalog` (page 45, `ui2_app_page_current() ==
  UI2_SCR_TIME`, `ui2_app_screen_current() == -1`, title `"Time"`). Back/bar
  rules are the generic app bar/pop/back-swipe rules.
- Contract sent to `ui2-r10-settings` (#814); they own the wheel page content
  and return `&kOps` for `UI2_SCR_TIME`, handling it in refresh/update/draw/
  event/leave. Awaiting their final choice of launch mode/title override.

## 3. Busy sign helper (#810 item 2 support)

Added to `ui2_widgets.h/.cpp` for settings' Bluetooth/Wi-Fi pages (which own
the pages and read `app.services.bt_scanning` / `wifi_scanning`):

- `int ui2_busy_frame(uint32_t ms)` = `(ms / 83) % 12` (12 stills, one each
  83 ms per UI2-SPEC section 8).
- `const char *ui2_busy_picture(int frame)` returns the literal
  `"busy_0".."busy_11"` name (handles wrap/negative); no allocation.
- `void ui2_busy_draw(int x, int y, int frame)` draws the 24x24 picture with a
  band/x early-out before the art lookup. All 12 pictures are present in
  `ui2_art2` (24x24, measured).

Settings may use these helpers or their own snapshot of `"busy_%d"`; no app
behavior is forced.

## 4. Verification

- **Strict host compile (measured)**: `c++ -std=gnu++17 -O2 -g -pthread
  -DHALO_BOARD_HIBY -DHALO_R3PRO -Wall -Wextra -Wpedantic -Wno-unknown-pragmas`
  against the staged Halo tree: `ui2_app.cpp`, `ui2_widgets.cpp` rc=0, 0
  warnings (objects 356,176 / 173,720 B; app recompiled after the final alias
  addition).
- **Strict MIPS compile (measured)**: `zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static` with the same warnings flags: both rc=0, 0
  warnings (app 445,700 B, widgets 210,248 B).
- **Compile-only all sources (measured)**: local `HIBY_BUILD_DIR=<tmp>
  app/halo/port/build.sh host --compile-only` and `mips --compile-only`:
  29 sources each, rc=0, only the pre-existing vendor `HALO_INLINE` warning.
- **Custom host harness (measured)**: `$TMPDIR/r10-app-harness.cpp`, linked
  against the 29 host objects + fake data + host display (same frame driver as
  hosttest), **106 checks, 0 fails**. Covers: screen table/bar/group values for
  `UI2_SCR_TIME`; all Time aliases open page 45 with title `"Time"`, group
  settings, light bar, parity and back -> Home; all 12 busy pictures exist
  24x24 and `ui2_busy_frame`/`ui2_busy_picture` wrap; busy draw ink and
  off-band early-out; Reset confirm states/aliases open action 3; Reset dialog
  vs Restart dialog pixel diff 4105 with parity; Cancel/outside tap no action
  and settings untouched; Confirm success resets settings, closes, toasts
  `"Settings reset"`; `settings_error_reset` error state parity, red button
  inert, Cancel closes, re-open blocked, Home clears error; Switch off /
  Restart / battery-low dialogs parity/behavior preserved. Time page content
  was the app fallback placeholder in this harness because settings' Time page
  was not yet in the tree at the measured run; error path was exercised through
  `settings_error_reset` because the fake provider had no reset-error injection
  at that time.
- **Not run by this agent**: full hosttest suite (settings module was being
  edited concurrently; hosttest owner runs the final suite), MIPS link,
  `HIBY_CORE=1`, device/adb, on-device timing. API notes sent to
  `ui2-r10-settings` (#814), `ui2-r10-data` (#815) and `ui2-r10-hosttest`
  (#816).
