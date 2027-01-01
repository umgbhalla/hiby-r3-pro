# UI2 app core + Home (round 8 step 1/2)

Owner: `ui2-app-core` (claude #711). Files added (only these):

- `app/halo/port/ui/ui2_app.h` — shared `Ui2App` state, lifecycle, nav/action/cache APIs, test hooks.
- `app/halo/port/ui/ui2_app.cpp` — app shell: state snapshots, event polling, navigation stack,
  transitions, kept pages, cover cache, system bar, gestures, toast/volume/confirm/battery/
  keyboard overlays, weak module stubs, hidden hooks.
- `app/halo/port/ui/ui2_screens.h` — screen IDs, groups, `Ui2ScreenOps`, `Ui2Page`/`Ui2Launch`/
  `Ui2List`, module entry points, bar flags.
- `app/halo/port/ui/ui2_screens_home.cpp` — complete Home (2 pages x 6 glass icons).
- `app/halo/port/reports/ui2-app-core.md` — this report.

No edits were made to `halo_music_ui.*`, data/diagnostics/system/vendor/assets/ui2/docs/
hosttest/core/build.sh. No commit/push, no device/adb, no pedometer/ebook.

Labels: **measured** = ran in the host harness on this Mac; **observed** = read in source;
**model/proposed** = design only; **not run** = not on the player.

## 1. What is built

- **Shared state/context** (`Ui2App`): `hui_playback/track`, `hui_caps/services`,
  `HaloDiagnostics`, `HaloDiagKeys/LedStatus`, scan status, brightness, lyrics cache (128 lines),
  clock string, battery bucket hysteresis. Refresh rules copied from `halo_music_ui.cpp`:
  services every 250 ms, diagnostics 1 s (250 ms on Diagnostics), playback/track every tick,
  scan every tick, `HUI_EV_LIST`/`HUI_EV_LIBRARY`/`HUI_EV_ART`/`HUI_EV_LYRICS`/`HUI_EV_TRACK`/
  `HUI_EV_PLAY_ERROR`/`HUI_EV_NOTICE`/`HUI_EV_SERVICES`/`HUI_EV_SLEEP_DUE`/`HUI_EV_POWER_OFF`.
  LED restore on leaving Diagnostics is kept.
- **Navigation**: stack of 8 `Ui2Page`s. 38 catalogue IDs/names in the exact old order
  (`ui2_app_screen_count()==38`, `ui2_app_screen_name()` same strings) plus internal
  `UI2_SCR_ALBUM_PAGE`, `CHARGING`, `BATTERY_EMPTY`, `EMPTY_LIBRARY`, `EMPTY_SCANNING`,
  `EMPTY_NO_CARD`, `LOCK` (IDs 38..44; `ui2_app_page_current()` returns them,
  `ui2_app_screen_current()` returns -1 for them).
- **Screen modules**: five group entry points (`home/library/settings/nowplaying/misc`) declared
  in `ui2_screens.h`. Strong module implementations override the weak placeholders in
  `ui2_app.cpp` (verified by the strong `ui2_group_home_ops` overriding its weak stub). Until a
  module lands its screens render a readable placeholder page with the real system bar/back;
  all 38 screens remain reachable via `screen_show()` / `test_state()`.
- **Screen ops**: `Ui2ScreenOps { enter, update, draw, leave, key, event, bar_tap, back_blocked }`.
  `draw()` draws page content only into the current Halo band; the app draws the system bar and
  overlays on top. Modules call `ui2_app_dirty(app)` (alias `ui2_app_damage`) or
  `halo_damage_all()` whenever anything they draw changes (pager, fling, slider, list answer...).
- **System bar** (uses `ui2_widgets` `ui2_bar_draw`): light/dark by screen table, back sign at
  8,8, title at 28/22 (or 12 without back), centred clock 180,22 for Home/Now Playing/Queue/
  Charging, signs at 304/286/268 (bolt charging, play when a track is loaded, Bluetooth when
  on), battery at 324,8 with `_0/_10/_20/_40/_60/_80/_100` buckets and 2 % hysteresis, light
  bar shadow at y 32. Per-page flags hide play/bt on empty pages and omit the bar on lock/
  battery empty.
- **Gestures**: app owns top 44 px: back zone 0..79 tap pops; title zone hold 0.5 s -> Home;
  play zone 280..359 tap -> Now Playing; dragging from the bar still scrolls (bar only acts on
  tap/hold). Universal rightward drag on any page depth>0 starts 1:1 back swipe unless the
  module claimed the finger (sliders, scrubber, EQ, strip, keyboard) or `back_blocked`; release
  past 1/3 width or >300 px/s completes, otherwise returns. Hold Previous 0.8 s = back outside
  Now Playing. New touch stops a page transition.
- **Transitions**: Home -> page zoom from screen centre (270 ms quad out, Home stays bright and
  still; both kept pages include their bar); inside-app push/pop side-by-side 300 ms (destination
  bar fixed and title changes first frame); back swipe over half-bright Home (`level =
  128 + 127*dx/360`); pop release <=200 ms; Hold-Home icon fly-in `s = 1 + 1.70*(1-u)^2`
  (320 ms), bar/time/dots/wallpaper fixed.
- **Kept pages**: 3 x 360 x 480 RGB565 (`A`, `B`, `DARK`). Pages are rendered in `update()` band by
  band with `hb` redirected into the buffer (single-threaded, before `draw`), then shifted as
  whole pixels with `memcpy`; dialog copies are dimmed once with `ui2_dim_page_buf(0.395)`,
  never live. `ui2_kept_draw_scaled()` does nearest-pixel zoom only for the Home opening.
- **Cover cache** (visible-only): `ui2_cover_get(app, art, px)` for px 64/120/240/312/360;
  slots 12/4/1/1/1 LRU, copies from `hui_art`; callers ask only for visible rows. No prefetch.
- **Overlays**: single 3 s FIFO toast (max 4, fallback text for empty `PLAY_ERROR`/`NOTICE`,
  two-line wrap for long text, 100 ms fade-out); volume panel on volume keys outside Now
  Playing (2 s, 5 px keys, never jumps, suppressed on Now Playing); confirm dialog for Switch
  Off/Restart (dark kept page, 130 ms fade, Cancel/Confirm hit rects exactly
  `38..180`/`180..322` x `263..323`, outside tap ignored, `hui_power_off()`/`hui_reboot()`
  called only on Confirm, negative code keeps dialog open with `<action> unavailable (code)`,
  dims the red button and sets `power_err_rc`/`reboot_err_rc`; Cancel/back closes); battery-low
  dialog (`10 % battery left`, once per discharge, OK/any key/8 s, auto-close); modal app
  keyboard (`ui2_keyboard_open/close/text`, QWERTY/123/ABC, shift, erase, space, Done, Cancel,
  full search-template layout using widget keys).

## 2. Home (`ui2_screens_home.cpp`, UI2-SPEC v2)

Observed/proposed geometry matches spec tables `home_1`, `home_2`, `home_swipe_half`,
`home_pressed`:

- Fixed `wall_graphite` at 0,0, 360 x 480, never moves.
- 140 x 140 icon pictures at x 31/189, y 28/170/312 (discs 108 px at +16,+8, centres 101/259,
  y 90/232/374); labels `Bold 17` white, black 100 % shadow below, baselines 164/306/448,
  centre x 101/259, max 156.
- Page 1: Music, Now Playing, Playlists, Folders, Equalizer, Settings.
  Page 2: Favourites, Recent, Search, Bluetooth, Wi-Fi, USB.
- Touch rects (both pages): col x 20..179 / 180..339, row y 44..165 / 166..307 / 308..449.
- Pressed icon: `ui2_icon_pressed` = tint black 61/256 (x 0.76), label unchanged.
- Dots `dot_on`/`dot_off` 12 x 12 at 166/182, y 461; dot follows the pager target and stays
  while dragging (so `home_swipe_half` keeps `dot_on` at 166).
- Pager: 2 pages, UI-owned motion copied from the round-6 audited Home (freeze settling page,
  continuous re-grab, 1:1 follow, rubber at ends, 0.33 page / 0.6 page/s release thresholds,
  `HALO_M3_PAGER` spring 0.1405 s), whole-pixel page shift (`lroundf(off*360)`, directional at
  rubber ends). Icons and labels of both pages draw while any part is on screen; wallpaper,
  time, battery and dots stand still.
- Swipe starts at y >= 44; taps < 10 px activate the icon under the touch-down position.
- Destinations: Music->Music Menu, Now Playing->Now Playing, Playlists/Folders/Favourites/
  Recent->library query screens, Equalizer->Equalizer, Settings->Settings, Search->Search,
  Bluetooth/Wi-Fi/USB->their pages. Nothing disabled/dead.

## 3. APIs for future screen modules

Lifecycle (`ui2_app.h`): `ui2_app_init/setup/tick/draw/loop/key` (C linkage); `tick` calls
`halo_finger_update()` first. Simpler wiring:

```text
setup():  ui2_app_setup(); halo_begin(update, draw, cfg);
update(): keys = halo_hiby_key_take(); if (keys) ui2_app_key(keys); ui2_app_tick(dt);
draw():   ui2_app_draw();
```

Module entry points to implement strong (weak defaults exist):

```cpp
const Ui2ScreenOps *ui2_group_library_ops(int screen);   // 1..15 + UI2_SCR_ALBUM_PAGE
const Ui2ScreenOps *ui2_group_settings_ops(int screen);  // 18..28 (and optionally 29..37)
const Ui2ScreenOps *ui2_group_nowplaying_ops(int screen);// 16 Queue, 17 Now Playing
const Ui2ScreenOps *ui2_group_misc_ops(int screen);      // 29..37 + internal charging/empty/lock
void ui2_group_<g>_tick(Ui2App&, float dt);
int  ui2_group_<g>_test_state(Ui2App&, const char *name); // 0 handled, -1 unknown
```

`Ui2Page`: `screen, group, launch { mode, arg, id, art, kind, parent_kind, parent, title,
subtitle, search, query, has_query }, title` (bar title), `list` (`Ui2List` with auto
`HUI_EV_LIST` and `HUI_EV_LIBRARY` reopen; helpers `ui2_list_open/close/row/set_count/on_event/
ensure_ready`), `pager`, `pressed_row`, `slider_drag/row/frac`, `priv[1024]` zeroed per entry
(`ui2_priv<T>(page)`). Screen routing: library 1..15+album page; nowplaying 16/17 (launch.mode
`UI2_NP_MODE_*` for controls/lyrics/queue); settings 18..28; misc tried first then settings for
29..37 and internal pages.

Shared helpers: `ui2_refresh_playback/track/services`, setting helpers
(`ui2_setting_force_disabled/value_text/format_slider_value/apply_setting`), actions
(`ui2_do_play_list/play_item/toggle_play/next/prev/seek/set_volume/volume_step/
toggle_shuffle/cycle_repeat/toggle_favorite/queue_jump`), `ui2_toast_push(_event)`,
`ui2_confirm_open/close/is_open` + `power_err_rc`/`reboot_err_rc`, `ui2_battery_low_show/close`,
`ui2_keyboard_open/close/text`, lyrics (`ui2_lyrics_start/capture/current_line`),
`ui2_cover_get`, `ui2_nav_push/push_library/pop/home/back`, `ui2_app_dirty`,
`ui2_kept_*`, and `ui2_app_pic(name)` (thin wrapper over `ui2_pic`).

Hidden hooks: `ui2_app_screen_count/name/show/current/page_current/test_state`,
`ui2_app_test_pager_offset/page/dragging/x(page)`, `ui2_app_test_list_scroll/fling_v/flinging/
owned`, `ui2_app_test_scrub_ms/scrubbing/progress_x`, `ui2_app_test_volume_frac/x/dragging`,
`ui2_app_test_sheet_amount/confirm_amount`, `ui2_app_test_slider_frac/row`,
`ui2_app_test_transition/t`, `ui2_app_test_kept_bytes`, `ui2_app_test_set_transitions`.
`test_state` handles app-owned states (`home`, `home_1/2`, `home_page1/2`, `home_swipe_half`,
`home_pressed`, `toast*`, `settings_confirm_*`, `battery_low`, `battery_empty`, `charging`,
`lock`, `volume`, `empty_*`, `album_page`) then asks each group hook for module states, then
falls back to the old names (`now_playing*`, `lyrics*`, `diagnostics*`, `eq*`, `disabled_*`,
`folder*`, `playlist_songs`, `rescan_running`, `scanning*`, `large_*`, `search*`, `settings_end`,
...). `settings_confirm_*`/`settings_end`/`diagnostics_lower*` open the page with
`launch.mode=1` so Settings/Diagnostics can scroll to the end; `playlist_edit` uses mode 1.

## 4. Memory budget (measured by `sizeof` static arrays)

```text
kept pages    3 x 360 x 480 x 2 B            1,036,800 B
cover cache   12x64 + 4x120 + 240 + 312 + 360   782,592 B
-----------------------------------------------------------
total                                       1,819,392 B = 1.735 MiB
limit 2.5 MiB                               2,621,440 B
headroom                                      802,048 B
```

`static_assert` enforces <= 2,621,440 B; `ui2_app_test_kept_bytes()` reports it. All other app
state is small (`Ui2App` + 8 `Ui2Page`s, ~8 KB).

## 5. Flow

```text
frame 16.7 ms, one core (observed/measured host):
halo_hiby_frame_at
  -> update (ui2_app_tick)
       halo_finger_update
       hui_tick + events -> snapshots (hui/diag/services/scan/clock)
       overlays (toast/volume/confirm/battery/keyboard)
       bar tap/hold; module update; group ticks; back drag; prev hold
       transitions/fly-in; kept render (pages) before draw
       changed ? halo_damage_all()
  -> draw (ui2_app_draw)        current band only
       transition kept pages | live page content
       system bar (ui2_widgets)
       volume / toast / dialog / keyboard overlays
```

Home slide pixel work stays inside `ui2_screens_home.cpp` (wallpaper picture + 2 x 6 icons +
labels + dots; `ui2_widgets`/`ui2_draw` word fast paths and opaque wallpaper).

## 6. Verification (host, this Mac / Hyperion)

Own harness (temporary in `$TMPDIR/opencode/ui2test`, not in repo; linked with the real
`halo_hiby_frame_at` frame driver, fake data provider, host display):

- **60/60 checks pass** (run 10x): Home/state geometry, console, 2-page swipe (offset, whole-px
  pager x, settle), all 12 Home icon destinations and bar-back returns, Home zoom mid, bar
  hold-Home fly-in, back swipe mid/complete, toast notice/long/error + expiry, volume panel,
  confirm Cancel/Confirm/error(HUI_ERR_UNSUPP)/OK(HUI_OK), battery-low OK, keyboard typing/
  erase/Done, internal states. Full-redraw equality (incremental screen vs `halo_damage_all`
  fresh redraw) passed with 0 differing pixels on every checked state (Home1/2, after back,
  Music menu fallback, toast, volume, confirm, confirm error, battery low, charging); idle
  frames clean (0 dirty frames) on Home and static overlays/modal states.
- **18/18 extra checks pass**: 3 s toast FIFO (`first`->`second`->gone), confirm modal blocks
  outside tap and back swipe, keyboard shift/123/space/Cancel, `ui2_list_*` opens 56-song fake
  list and rows, cover cache 64 px copy+cache hit, Home mid-settle re-grab freezes without
  jump and follows finger 20 px after the 10 px Halo slop, then settles.
- **Home vs UI2-SPEC v2 mockups** (scratch `uiwf/mock/home_*.png`, 565 compare): icon boxes
  83.4–88.2 % pixels bit-identical to the Mac mock; remaining icon pixels differ by at most 9 of
  255 (soft alpha/shadow edges); geometry/disc centres identical. Label placement/baseline/
  colour matches; 71–76 % glyph pixels identical, differences are FreeType-vs-baked glyph
  rasterization at edges (max 255). Wallpaper differences <= 1 RGB565 level. `home_swipe_half`
  shows both moving pages at -180/+180 with dot_on still at 166; `home_pressed` changes only the
  Music icon box `(47,36)-(155,144)`. Visual inspection of 20 generated PNG states (Home1/2,
  swipe half, pressed, zoom mid, back mid, fly-in mid, keyboard, volume, toast long, confirm,
  keys fallback, charging, lock, empty), no layout errors found.
- **Warning-free** strict compile of the four owned files (`-Wall -Wextra -Wpedantic`), except
  the vendor `#pragma` unknown-pragma warnings from `Halo.h`.
- **Builds on Hyperion via `third_party/remote/run`, nice -n 10**:
  - default `app/halo/port/build.sh all`: rc=0, 25 host + 25 mips sources linked
    (`halo_host`, `hibyui`), only the pre-existing `HALO_INLINE` vendor warning.
  - `HIBY_CORE=1` with `CORE_OUT=.../scratchpad/claude/corewf/claude-hyp`: rc=0, 24 host +
    24 mips sources linked. Note: used the existing scratch `libcore.a` (plain/host/mips);
    `app/core` was not rebuilt for this check and its current uncommitted tree was not exercised.
  - No device/adb/emulator, no git commit/push.

## 7. Limits / next steps

- Screen content beyond Home is still the weak placeholder until library/settings/nowplaying/
  misc modules implement their `ui2_group_*` entry points; the shell, routing, bar, overlays,
  caches and hooks are ready for them. No row/menu interaction is claimed for those screens yet.
- Transitions are implemented and pass full-redraw/idle checks, but not motion-captured against
  the Nano 7 timing beyond the chosen durations; push/pop bars are fixed except the Home zoom
  (proposed refinement: include bar in kept pages for Now Playing transitions).
- Dialog fade uses 8-frame opacity (`0.13 s`); dialog overshoot pop is not implemented (optional
  in UI2-SPEC section 8).
- Volume panel uses widget solid draw while shown; fade-out pixel alpha is applied only when
  fade starts (uses widget primitives with `_a` alpha).
- Typography: `ui2_fonts` texts and widget rules are used; labels still differ from the Mac
  mock rasterizer at glyph edges as noted above.
- On-device timing, draw cost per frame, and real audio coexistence were not measured here
  (`DRAW-BUDGET` model only); hosttest/host picture agent should add the new screens to its
  saved PNG set.
