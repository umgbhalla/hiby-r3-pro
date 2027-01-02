# ui2-r12-app — round 12 app live-source snapshot and bar support

Owner: `ui2-r12-app` (formerly `ui2-r11-app`). Files written:

- `app/halo/port/ui/ui2_app.cpp`
- `app/halo/port/ui/ui2_app.h`
- `app/halo/port/reports/ui2-r12-app.md` (this report)

No edits to `ui2_screens_home.cpp`, other screen modules, `halo_ui_data*`,
hosttest, widgets/draw/art/fonts, Halo/vendor, display/system/core, `build.sh`,
assets/ui2 or docs/ui2. No commit/push. No device/adb. No Apple art/fonts/
screenshots, no GPL/LGPL, no private/secrets opened.

Labels: **measured** = ran on the host build / custom harness; **observed** =
read in source; **not run** = not exercised here.

## 1. Live snapshot in `Ui2App`

- `app/halo/port/ui/ui2_app.h:54`: `hui_live_info live{};` added beside `pb`
  (public snapshot: kind, playing, can_pause/can_prev/can_next/can_seek,
  title/artist/format, position_ms, duration_ms). Draw paths read only this
  snapshot; no draw-time `hui_get_live_info` call.
- `ui2_app.cpp:454-455`: `ui2_refresh_playback()` calls
  `hui_get_live_info(&app.live)` right after `hui_get_playback(&app.pb)`.
  `ui2_refresh_playback` runs every tick, `ui2_app_init` (after clearing
  `app.live`, `:3007`) and action helpers (`ui2_do_*`).
- `ui2_app.cpp:3061`: `ui2_app_setup` also refreshes `hui_get_live_info` when
  it runs its setup block.
- `ui2_app.cpp:3130-3134`: `handle_event` handles `HUI_EV_LIVE` (the mirror of
  `PL_EV_LIVE` in `halo_ui_data.h:174`): refreshes playback/live and services
  before the module event callbacks loop, so `ops->event` and the top page see
  the fresh `app.live`.

### Changed / dirty logic (`ui2_app.cpp:3207-3234`)

- `live_info_changed()` (`:3084-3091`) compares kind, playing, all four
  transport caps, duration_ms, and title/artist/format strings. Any change
  sets `changed = true`, which at the end of the tick increments
  `content_no` and triggers `halo_damage_all()` (metadata start/change/end
  damage all; no draw-time data calls).
- Position: when `on_np && live.kind != HUI_LIVE_NONE && live.playing &&
  old_live.position_ms != app.live.position_ms`, `changed = true` (live time
  display redraw). Position changes on other pages do not dirty. The existing
  `pb.position_ms` check on Now Playing remains for file playback.
- Playback transitions: `playback_other_changed()` already compares
  `pb.live`, `pb.state`, `track_id`, `index`, `duration_ms`, etc.;
  `live_info_changed` catches source/meta/caps changes. When `live.kind` or
  `pb.live` changes in the tick, `ui2_refresh_services()` runs (`:3232-3233`)
  so service/cap snapshots (e.g. USB DAC cap) refresh with live start/end.
- `HUI_EV_LIVE` refreshes playback + services immediately in `handle_event`;
  the event poll loop already marks `changed = true` and forwards `HUI_EV_LIVE`
  to module `event` callbacks.
- No idle dirty: an unchanged paused or constant-position live snapshot marks
  no changed bits (measured; see harness below).

### App bar support (`ui2_app.cpp:1986-1996`, `:2594`)

- `live_playing(app)` = `live.kind != HUI_LIVE_NONE && live.playing`.
- `bar_shows_play()` shows the bar play sign for file playback/loading as
  before, and also while `live_playing(app)` (external source has no
  `has_track`). Paused live hides the sign (consistent with paused file).
- Bar play-zone tap (`bar_arm == 3`) pushes Now Playing when `has_track ||
  live_playing(app)` and not already on Now Playing.
- No bar title/source change was needed here; source title/format are the Now
  Playing module's content from `app.live`.

### Home mini state

Held per instruction: no Home mini UI was invented and
`ui2_screens_home.cpp` was not edited. No layout clarification from claude was
posted on trochia during this run (checked through #925). If claude clarifies
later, Home can read `ui2_app().live` (refreshed every tick) without new app
calls.

### Coordination sent on trochia

- `ui2-r12-data` (#914, #924): consumed final `hui_live_info` fields /
  `hui_get_live_info` / `hui_live_source_name`; confirmed fake hooks do not
  push `HUI_EV_LIVE` (tick diff covers all fields).
- `ui2-r12-now` (#915, #917 reply, #919, #925): exact field `app.live`,
  refresh semantics/dirty rules, HUI_EV_LIVE ordering, and live bar play
  sign/tap support.
- `ui2-r12-settings` (#923): `ui2_app().live` snapshot field/refresh semantics
  for AirPlay/DLNA status in update-time refresh.

## 2. Verification

- **Strict host compile (measured)**: `c++ -std=gnu++17 -O2 -g -pthread
  -DHALO_BOARD_HIBY -DHALO_R3PRO -Wall -Wextra -Wpedantic -Wno-unknown-pragmas
  -Wno-ignored-pragmas` against staged Halo headers: `ui2_app.cpp` rc=0, 0
  warnings (object 384,240 B).
- **Strict MIPS compile (measured)**: `zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static` same strict flags: rc=0, 0 warnings (object
  476,980 B).
- **Compile-only builds (measured)**: local `app/halo/port/build.sh host
  --compile-only` 29 sources rc=0; `mips --compile-only` 29 sources rc=0 (only
  pre-existing vendor `HALO_INLINE` warning).
- **Custom host harness (measured, temporary outside repo)**: copied r11
  harness (155 prior checks) + live/bar tests = **227 checks, 0 fails**:
  - Previous r11 regression all pass: pending push wait delays 1..4 real rows
    / deadline 83 ms / cancel paths / Home zoom / cover cache 312; toast 2 s
    hold + fade/FIFO; back-swipe 0.1333/0.2000 durations; parity/idle checks.
  - Live direct refresh (`ui2_refresh_playback`) fills all fields, caps,
    times, strings and mirrors `pb.live`/`pb.state`/track_id 0/index -1;
    `has_track` false.
  - Metadata mutations each mark changed once (content_no delta > 0) and then
    idle clean: title, artist, format, can_pause, can_prev, can_next, can_seek,
    duration, playing, kind; same values repeated -> no change/dirty.
  - Position change while live plays off Now Playing -> no dirty
    (content_no unchanged, idle clean); on Now Playing position change marks
    changed, repeated constant position -> no extra dirty, title change ->
    changed; static live on NP idle clean.
  - Kind change AirPlay -> USB refreshes services/caps (`caps.usb_dac == 1`);
    live end clears snapshot strings/kind/pb.live, `caps.usb_dac == 0`, changed
    once, source names `"USB DAC"/"AirPlay"/"DLNA"/""`.
  - Live playing shows bar play sign (bar pixels differ from no-live), live
    paused hides it (bar pixels equal no-live baseline), tapping bar play zone
    launches Now Playing even with no track; cleanup home idle clean.
- **Not run**: full hosttest suite (hosttest role owns updating for round 12),
  `HUI_EV_LIVE` inline event injection (fake `hui_fake_set_live_info` does not
  push events; the tick diff path was measured, event branch observed/
  compiled), real core live source, `HIBY_CORE=1`, Hyperion build for this
  follow-up, device/adb/on-device timing.

## 3. Gaps / notes

- Home mini state/layout is awaiting claude's clarification; no Home UI
  changed in this run.
- `HUI_EV_LIVE` event handler is implemented (refresh playback + services
  before module callbacks) but the stock fake has no event-push hook, so the
  event branch was not runtime-exercised here; the same refresh occurs in the
  tick from `hui_get_live_info`.
- Fake `hui_get_playback` mirrors `g_live` position/duration; position is driven
  in harness via `hui_fake_set_live_info`; no fake tick auto-advance of live
  position was present.
- `ui2_app.h` also corrected the toast comment to 2 s hold + 100 ms fade to
  match the landed r11 S1 code (no behavioral change).
