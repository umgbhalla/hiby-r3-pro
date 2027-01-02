# ui2-switch — final UI2 switch (round 8, claude #711)

Owner: `ui2-switch`. Date: 2027-01-02. HEAD base: `66b56e4` (step 1 `0207158` +
library/nowplaying/settings/misc modules). No commit/push, no device/adb/emulator.

Files changed (only these):

- `app/halo/port/ui/halo_music_ui.cpp` — replaced the old flat nano-style UI (4816
  lines) with a 133-line thin adapter over the UI2 app. No old flat screen layouts,
  state, palette, items, nav or fallback remain; there is no runtime look switch.
- `app/halo/port/ui/halo_music_ui.h` — API unchanged (all `HALO_MUSIC_KEY_*` bits
  and hooks kept); comments updated to describe the UI2 app look and forwarding.
- `app/halo/port/reports/ui2-switch.md` — this report.

## 1. Wrapper API (`halo_music_ui.cpp`)

`halo_hiby.cpp` wiring is untouched:

```text
halo_music_ui_setup()  -> ui2_demo_reset(); ui2_app_init(); ui2_app_setup()
halo_music_ui_tick(dt) -> if demo: halo_finger_update(); ui2_demo_tick(dt)
                          else: ui2_app_tick(dt)  (calls halo_finger_update first)
halo_music_ui_draw()   -> if demo: ui2_demo_draw(); else ui2_app_draw()
halo_music_ui_loop()   -> if demo: no-op; else ui2_app_loop()
halo_music_ui_key(mask)-> if demo: ignored; else ui2_app_key(mask)
```

Key bits in `HALO_MUSIC_KEY_*` are identical to `HALO_HIBY_KEY_*` (halo_input.h),
so the mask is forwarded directly. `halo_music_ui_tick` keeps the old contract:
the UI calls `halo_finger_update()` itself before state; `ui2_app_tick` does the
same.

Screen/hook forwarding:

```text
screen_count/name/show -> ui2_app_screen_count/name/show (range check; bad index -1)
screen_current         -> -1 while ui2_demo active, else ui2_app_screen_current()
test_state("ui2_demo") -> reset demo; ui2_app_test_state("home"); ui2_demo_enter()
test_state(other)      -> leave demo; ui2_app_test_state(name)
motion hooks           -> ui2_app_test_{pager_offset,pager_page,pager_dragging,pager_x,
                          list_scroll,list_fling_v,list_flinging,list_owned,scrub_ms,
                          scrubbing,progress_x,volume_frac,volume_x,volume_dragging,
                          sheet_amount,confirm_amount,slider_frac,slider_row}
ui2_demo hooks         -> ui2_demo_{active,offset,set_offset,stats_reset,stats_get}
```

Round 7 hidden `ui2_demo` stays compiled and works: not in the 38-screen
catalogue, `screen_current()` returns -1, keys ignored, own tick/draw/stats/offset.
The existing hosttest `ui2_demo` checks produced no failures.

## 2. Builds (Hyperion via `third_party/remote/run`, `nice -n 10`)

Default build (`HIBY_CORE=0`, fake data), exact command:

```text
$ third_party/remote/run nice -n 10 ./app/halo/port/build.sh all
  patch 0001..0005 applied
  build.sh: note: vendored vendor/shim is still the browser shim; staged ...
  1 warning (pre-existing vendor HALO_INLINE macro redefinition in halo_draw.cpp)
  build.sh: compiled 29 sources for host
  build.sh: linked /Users/umang/hyp-build/hiby-r3-pro/app/halo/build/host/halo_host
  build.sh: mips display source: app/halo/port/hiby_display.c
  build.sh: compiled 29 sources for mips
  build.sh: linked /Users/umang/hyp-build/hiby-r3-pro/app/halo/build/mips/hibyui
rc=0
```

`HIBY_CORE=1`: the existing `scratchpad/claude/corewf/claude-hyp` libcore
(plain/host/mips) is stale and fails link with
`Undefined symbols: _pl_screen, referenced from _hui_screen in
halo_ui_data_core.cpp` because the current `app/core` working tree added
`pl_screen` (core-fix #710/#761) after that archive was built. I did not edit
`app/core`; instead I built the current working tree's core library on Hyperion
into a separate scratch dir (plain + mips, both rc=0: `== plain: 262 objects, 8
programs`, `== mips: 262 objects, 8 programs`), symlinked `libcore.a ->
libplayercore.a`, then:

```text
$ HIBY_CORE=1 CORE_OUT=/private/tmp/claude-501/s/856056528683/scratchpad/claude/corewf/ui2-switch-core \
    third_party/remote/run nice -n 10 ./app/halo/port/build.sh all
  1 warning (pre-existing vendor HALO_INLINE)
  build.sh: compiled 28 sources for host
  build.sh: linked /Users/umang/hyp-build/hiby-r3-pro/app/halo/build/host/halo_host
  build.sh: compiled 28 sources for mips
  build.sh: linked /Users/umang/hyp-build/hiby-r3-pro/app/halo/build/mips/hibyui
rc=0
```

Fresh core libs are in scratch (not committed); `app/core` remains the
uncommitted core-fix working tree. Strict wrapper compile with
`-Wall -Wextra -Wpedantic` was clean host and mips (`STRICT_HOST_OK`,
`STRICT_MIPS_OK`).

Host boot/link check (the HIBY_CORE=1 host binary above):

```text
$ third_party/remote/run timeout -s INT 2 ./app/halo/build/host/halo_host
core: pl_init 0, SILENT, volume limit 0, music cards
halo: started on hiby r3pro (hiby)
rc=124 (timeout stopped the normal run loop after 2 s; startup reached halo_hiby_run)
```

The real player was not touched.

## 3. Hosttest compatibility (not edited)

Hosttest still compiles and links against the switched API on Hyperion:
`HIBY_HOSTTEST_WORK=/tmp/ui2-switch-ht ./app/halo/port/hosttest/build.sh` rc=0
(29 host sources + harness, only the pre-existing vendor warning).
Run result: `frames=34983 checks=2723 fails=746`, `screen_count=38` with the
same 38 catalogue names, `states_rendered=98 pngs=140`,
`all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0`,
`damage: checks=1763 total_shadow_mismatch=0 total_fb_mismatch=0`.
All `ui2_demo` checks passed. The 746 failures are expected old-flat vs new-UI2
expectations, not wrapper/API breakage. Expected hosttest updates:

- **Geometry/reference pixels**: old flat black border/margins, 32 px header,
  back-arrow bbox `x=8..48 y=40..80`, title `x=56..351`, 64 px rows, old disabled
  dim colour, old 72/80 px transport hit boxes, old black toast panel
  (`16..344, 412..472`), old confirm card/sheet geometry, old search keyboard
  grid/coords, old album cover tiles/rounded corners and old text sizes. New UI2
  geometry is in UI2-SPEC v2 (bar touches back 0..79/title 80..279/play 280..359,
  wallpaper fills screen, card rows x4..356, toast/dialog/volume widget rects,
  new margins/dims).
- **Home model**: old 3 pages × 6 round colour icons with page titles; new UI2
  Home is 2 pages × 6 glass icon pictures over fixed graphite wallpaper, no page
  titles. `home_page2` clamps to page 1 (2 pages); old icon palette/tracker
  motion tests need new icon/background references and 2-page offsets.
- **States**: new internal screens return `screen_current() == -1` while
  `page_current()` gives the internal id (`empty_library`, `empty_scanning`,
  `empty_no_card`, `charging`, `battery_low`, `lock`, `album_page`); old test
  expected catalogue screen 5 for `empty_library` etc. UI2 adds states
  `home_1`, `home_pressed`, `home_swipe_half`, `empty_no_card`, `empty_scanning`,
  `battery_low`, `charging`, `lock`, `volume`, `row_menu`, `output_sheet`,
  `songs_index`, `playlist_edit`, `album_page`; hosttest still has many old
  Now Playing/sheet/lyrics/queue/transport tap coordinates and old motion
  expectations (sheet animation, knob x, transition timing/damage).
- **Idle/live classification**: all Now Playing and in-page queue states are
  correctly live (position clock dirties while playing); old hosttest treated
  queue panel as static. Some delayed-list/art expectations (`Loading...`
  wording/geometry, large albums scroll) differ because UI2 list/art modules
  use new list/placeholder/art flow.

## 4. Old-feature gaps found in UI2 modules (for opencode; not edited)

From module reports and code inspection, these are weaker than old flat UI or
still placeholders:

- **Search** (`ui2_screens_library.cpp`): app keyboard is modal and freezes page
  updates, so live per-keystroke search results and drag-to-hide keyboard are not
  available; typing works via Done -> Search Results, Cancel pops. Row-menu
  behind-page dim is a static 5-bit fill (not kept-page dark copy) and app bar
  stays bright above it. Row-menu "Song Info" shows a format toast (no facts
  page), "Go to Artist" omitted from album menus.
- **Now Playing / Queue** (`ui2_screens_now.cpp`): output port switch sheet is
  UI-only (toast/busy strip) because `halo_ui_data.h` has no `hui_set_port` /
  stop-switch-set-volume-play hook; Queue "add to playlist" and Song Info are
  placeholders; long title scrolling (2 s delay/slide) not animated (fades/
  ellipsis instead); `np_back`/`np_overlay`/`np_dark` are reproduced by
  gradients/panels (no pre-made pictures/blurred cover); module static cover
  arrays (389,376 B) are outside the app's 2.5 MB static_assert (total ~2.106
  MiB); in-page Queue mode has no separate slide animation.
- **Settings** (`ui2_screens_settings.cpp`): Max Volume confirmation is a local
  modal with 60 % dim (app confirm covers only power/restart); Screen Off/Player
  Off are local persisted choices because no setting IDs exist; extra Sound rows
  (Stereo Width, Listening Sliders, Speed, Fade on Skip) and some General
  key/time rows are greyed/unavailable for lack of `hui_setting_*` IDs; hardware-
  enabled BT/WiFi/USB branches were not exercised with fake caps=0 (source
  reviewed only).
- **Misc** (`ui2_screens_misc.cpp`): charging auto-open on charger insertion and
  battery_empty power-off timing are app/core/event-loop concerns (module only
  owns screens/taps); lock backdrop uses `wall_graphite` instead of a per-song
  blurred `np_dark` (not in art budget); scanning meter is 150 px while running
  because core scan status has no total.
- **Global**: on-device timing/draw cost and real audio coexistence not measured
  here; hosttest needs the update above; `HIBY_CORE=1` needs a freshly built
  `libcore` containing `pl_screen` (current `app/core` working tree; existing
  `corewf/claude-hyp` scratch lib is stale).

No Apple pictures/fonts/crops, no GPL/LGPL, no private/secrets dirs opened.
