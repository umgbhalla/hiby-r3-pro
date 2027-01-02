# UI2 misc internal screens (round 8, claude #711)

Owner: `ui2-screens-misc`. Files added (only these):

- `app/halo/port/ui/ui2_screens_misc.cpp` — strong group module for internal
  screens `UI2_SCR_CHARGING`, `UI2_SCR_BATTERY_EMPTY`, `UI2_SCR_EMPTY_LIBRARY`,
  `UI2_SCR_EMPTY_SCANNING`, `UI2_SCR_EMPTY_NO_CARD`, `UI2_SCR_LOCK`.
- `app/halo/port/reports/ui2-misc.md` — this report.

No edits to `ui2_app.*`, `ui2_screens.h`, `ui2_screens_home.cpp`,
`ui2_widgets.*`, `ui2_art2/*`, `ui2_fonts/*`, other modules, vendor Halo,
`halo_music_ui.*`, data/core, hosttest, `build.sh`, assets/ui2 or docs/ui2.
No commit/push, no device/adb. No Apple pictures/fonts. Old flat UI untouched.

Labels: **verified** = ran on the Mac host; **observed** = read in source/spec;
**not run** = not tested on the player.

## Scope

I claimed only the internal screens above. `ui2_group_misc_ops()` returns
`nullptr` for catalogue screens 29..37 so `ui2-screens-settings` owns
USB/BT/Wi-Fi/Sleep/Language/Storage/Rescan/About/Diagnostics (coordinated via
trochia message #746). Search belongs to library, `row_menu`/`output_sheet` to
the owning modules, toast/dialog overlays to the app shell: this module does not
duplicate their symbols or states. `ui2_group_misc_ops()`, `ui2_group_misc_tick()`
and `ui2_group_misc_test_state()` are strong definitions matching the contract
in `ui2_screens.h`.

## What is built (UI2-SPEC.md v2)

All drawing goes through `ui2_widgets.h` (`ui2_text_style`, `ui2_pic_draw_name`,
`ui2_page_empty`, `ui2_nine`, `ui2_button_draw`, `ui2_crop_draw`,
`ui2_cover_shadow_draw`, `ui2_battery_draw_bucket`) and art/font lookups from
the widgets; page content only (the app draws the system bar and overlays).

### Charging (`UI2_SCR_CHARGING`, verified)

- `wall_graphite` 0,0 360x480, `charge_empty` 52,84 256x256.
- `charge_full` cut-out: full disc is cut at `y = 300 - 200 * level` with
  `level = battery_percent / 100`; crop source `(0, y-84)` height `300-y`
  drawn at `(52, y)` (78 % -> y 144, source 0,60, 256x156, matches the spec
  table). Liquid surface line: chord half-width `sqrt(100^2-(y-200)^2)-2`,
  2 px high, `E6FFD0` at 55 % (5-bit blend).
- Huge percent `"78 %"` (Bold 40, `UI2_TS_HUGE`) centred at 180,242 max 348;
  `"Charging"` `np_title` 180,356; `"Music keeps playing"` `np_sub` 180,380.
- Battery percent from diagnostics first, then services battery; 78 only when
  both are unknown.
- Page touch 0,44 360x436: tap returns the previous screen; any key
  (`key` callback) returns the previous screen; bar title tap (`bar_tap`)
  returns too. Unplug/auto-show policy stays with app/core events (not
  duplicated here) so test states and idle frames are not hijacked.
- Bar flags come from the app table (`dark | no_fill | no_back | time_center`);
  the bolt sign shows because `page.screen == CHARGING`.

### Battery empty (`UI2_SCR_BATTERY_EMPTY`, verified)

- `wall_graphite` + `charge_empty` 52,84 256x256 (level 0, no full disc).
- `"Empty"` `np_title` 180,250 max 160; `"Switching off"` `np_title` 180,356;
  `"Your place in the song is kept"` `np_sub` 180,380.
- No bar (`UI2_BARF_NONE`), no touch action. The app-level `battery_low`
  dialog and the power-off timer/event remain in the app/core; this screen
  does not add a duplicate dialog or call `hui_power_off()`.

### Empty library (`UI2_SCR_EMPTY_LIBRARY`, verified)

- `page_empty` 0,32 360x448; `press_note` 78,58 204x204; `"No Music"`
  `empty` 180,312; `"Copy songs to the memory card,"` / `"then scan it."`
  `empty_s` 180,336/355; `btn_slate` 80,392 200x48 `"Scan Now"` (pressed
  `_down` picture while finger is down).
- Touch 72,386 216x60: calls `hui_scan(1)`, refreshes `app.scan` via
  `hui_get_scan_status`, and pushes `UI2_SCR_EMPTY_SCANNING` instantly with bar
  title `"Music"`. On scan error it shows the error toast and stays.
- If a scan starts while this page is open from elsewhere (`!saw_running &&
  app.scan.running`), it follows onto `empty_scanning`; a scan already running
  when the page opens keeps the explicit Scan Now button (test-state safe).
- Enter sets the bar title `"Music"` even if a caller pushes without a title.

### Empty scanning (`UI2_SCR_EMPTY_SCANNING`, verified)

- `page_empty` + `press_note` 78,58; `"Scanning"` `empty` 180,312;
  `"{N} songs found"` `empty_s` 180,336 (comma-grouped count, singular for 1);
  `meter` 9-slice 60,352 240x16 with `meter_fill` 60,352 150x16 while running
  (empty_scanning table) and 240x16 once stopped with counts, none at 0.
  `btn_slate` 80,392 200x48 `"Cancel"`.
- Live updates: update polls `hui_get_scan_status` into `app.scan` and calls
  `ui2_app_dirty` on change (the app also polls every tick and redraws on scan
  changes). Count text and meter follow `running/files/tracks/failed`.
- Cancel touch 72,386 216x60: `hui_scan_cancel()`, refresh `app.scan`, pop
  back instantly (songs found stay in the provider).

### Empty no card (`UI2_SCR_EMPTY_NO_CARD`, verified)

- `page_empty` 0,32 360x448; `press_card` 92,74 176x176; `"No Memory Card"`
  `empty` 180,312; `"Put in a card with music."` / `"It is read by itself."`
  `empty_s` 180,336/355. No button/touch; bar title `"Music"` without play/BT
  signs via the app table.

### Lock screen (`UI2_SCR_LOCK`, optional page, verified)

- Spec table `lock_screen`: dark full-page backdrop, clock `"9:41"` (uses
  `app.clock_buf`, fallback `"9:41"`) `clock` style centre 180,92 max 300;
  cover shadow call at 46,114 268x268; cover 240x240 at 60,128; title `np_title`
  180,400 max 336 and artist `np_sub` 180,422 max 336 (current track when one
  is loaded, otherwise mock defaults `Amber Hour` / `Copper & Pine`);
  `"Swipe to open"` `np_time` 180,462; `battery_dark_*` at 324,8 (80 bucket
  when battery unknown).
- Cover: real 240 px pixels from `ui2_cover_get(app, app.tr.art, 240)` drawn
  raw into the Halo band (clipped), else `cover_312` cropped 0,0 240x240 as the
  default record.
- Wake: rightward swipe uses the app's universal back gesture (pops to last
  screen); power key (or any key) in `key` callback pops instantly.
- Not shipped in the art set: `np_dark` (per-song blurred cover), `wall_dusk`
  and `cover_shadow`; the backdrop uses shipped `wall_graphite`, the shadow
  helper is the safe widget no-op. No live blur is done.

## Test states

`ui2_app_test_state()` handles the base names before group hooks and returns 0:
`empty_library`, `empty_scanning`, `empty_no_card`, `charging`,
`battery_empty`, `lock`, `lock_screen`. In addition
`ui2_group_misc_test_state()` returns 0 for aliases and direct module calls:
`charging`, `charge`, `charging_page`, `charge_page`, `battery_empty`,
`battery_empty_page`, `empty_library`, `empty_library_page`, `empty_scanning`,
`empty_scan`, `empty_scanning_page`, `empty_no_card`, `empty_card`, `no_card`,
`lock`, `lock_screen`, `lock_page`. Other names (including 29..37 such as
`usb_mode`) return -1.

## Verification (host, this Mac)

Temp harness in `$TMPDIR/opencode/ui2_misc_test.cpp` (not in repo), linked with
the real UI2 app/widgets/draw/art2/fonts, fake provider, Halo draw/UI/list/nav/
roll, halo_system/diagnostics/input/halo_hiby (main disabled) and host display
stub:

```text
MISC_TEST checks=51 fails=0
```

Checks cover: all 6 states open with the expected internal page id and draw
>20,000 non-black pixels; full-screen draw equals 16-row band draw with 0
differing pixels for each state (and charging at 0 %, 50 %, 100 %); idle update
leaves `app.dirty` false; charging tap and any key return to the previous
screen; empty_library Scan Now starts scan and moves to empty_scanning; Cancel
stops the scan and pops back; lock power key returns to the previous screen;
group test_state aliases return 0 and 29..37 stay unclaimed (`usb_mode` -> -1);
charging percent/level crop and line render at 0/50/100 %.

Also rendered temporary PNGs for all six states (with 78 % battery and fake
scan 1,240 songs) and inspected them: layout matches the UI2-SPEC v2 tables
(charging disc/percent/line/labels; scanning title/count/meter/Cancel; empty
library/no card; battery empty; lock clock/cover/title/artist/swipe/battery).

## Compiles

- Strict host compile of `ui2_screens_misc.cpp`
  (`c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY
  -DHALO_R3PRO`): rc=0, 0 warnings; object 14,592 B.
- Strict mips compile (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static ...`): rc=0, 0 warnings; object 100,940 B.
- `app/halo/port/build.sh host --compile-only` and `mips --compile-only` with
  a temp `HIBY_BUILD_DIR`: rc=0, 26 sources compiled each; only the pre-existing
  vendor `HALO_INLINE` redefinition warning.
- Not run: full host/mips link with the complete app (other screen modules were
  landing concurrently), hidden hosttest/host harness, device/adb, on-player
  timing. The old flat UI was not modified and still builds.

## Limits / notes

- Charging page auto-open on charger insertion and battery_empty power-off
  timing are app/core/event-loop concerns; this module owns the screens and
  their taps/keys. The app's existing `battery_low` dialog is preserved.
- Lock backdrop uses `wall_graphite` instead of a per-song blurred `np_dark`
  (np_dark/wall_dusk/cover_shadow are not in the shipped art budget).
- Scanning meter is 150 px while running (matches the spec mock; core scan
  status exposes no total) and full after counts exist.
