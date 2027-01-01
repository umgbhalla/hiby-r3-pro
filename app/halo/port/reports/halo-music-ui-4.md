# halo-music-ui-4 — claude #553 UI fixes

Owner: `halo-music-ui-4` (round-3 follow-up, claude #552/#553). Date: 2027-01-02.

Owned and written files (only these):

- `app/halo/port/ui/halo_music_ui.cpp`
- `app/halo/port/ui/halo_music_ui.h`
- `app/halo/port/reports/halo-music-ui-4.md`

Static/host only: no adb, no device, no emulator, no flashing, no git commit/push.
No changes to assets (claude's font hinting / FreeType changes untouched), `halo_hiby.h`,
`build.sh`, `hosttest/`, `app/core/`, other agents' files, `dumps/`, `emu/`,
`re/ghidra-proj/`, `.bus/`, `~/hub/PopkaStudio`. No LVGL/Rockbox/GPL, no pedometer/ebook,
no on-screen test controls, no new state-logic unit tests (#509).
All round-3 behavior and test hooks are kept; screen catalogue stays 38 and all named
states keep their names/signatures (`now_playing_strip` still opens the sheet).

## 1. What changed

### (a) Cover-tap sheet: 4 clean buttons, ends above title/artist

- Sheet panel is now x = 16..343, y = 88..289 (geometry `SHEET_Y1 = 290`, exclusive
  bottom), ending flush with the cover bottom and above the title row (title top y = 294,
  artist y = 331..354). The title and artist remain fully visible; the sheet is opaque
  `#181818` with radius 12.
- Four buttons instead of five: **Shuffle, Repeat, Heart, Lyrics** at
  cx = 57, 139, 221, 303 (82 px pitch, 16 px sheet margins), icon centre cy = 132
  (30 px icons), labels centred at y = 174 (18 px, fit 72 px).
  Measured label ink on host:
  - Shuffle x = 26..86 (61 px), Repeat x = 110..169 (60 px), gap **23 px**;
  - Heart x = 199..244 (46 px), gap **29 px**;
  - Lyrics x = 278..327 (50 px), gap **33 px**.
  No labels overlap or nearly touch.
- Hit boxes match the new layout:
  - Buttons: x = cx +/- 32 (64 px wide), y = 104..191 (104 <= y < 192); gap taps
    between buttons do nothing.
  - Volume: x = 16..343, y = 200..289 (200 <= y < 290). Label "Volume" top y = 210,
    slider centre cy = 258, track x = 68..328, knob radius 9, live drag unchanged
    (`hui_set_volume`, "Fixed" when `volume_fixed`).
- Shuffle, Repeat, Heart/Favourite, Lyrics and the volume slider are all still on the
  sheet with the same actions (accent on shuffle/repeat/one/heart, dimmed lyrics when
  `has_lyrics == 0`, "1" badge on repeat-one). Auto-hide after 4 s, tap-outside close,
  and direct progress scrub while open are unchanged.
- **Queue** was moved out of the crowded sheet row to a Now Playing header button:
  `ic_more_24` (same glyph Home already uses for Queue) at (332, 60), hit box
  x = 304..359, y = 32..87 (56 x 56, mirroring the back arrow). It opens the existing
  "Up Next" queue panel, closes the sheet/lyrics state, and works whether the sheet is
  open or closed; Back closes the queue panel and stays on Now Playing. Queue is also
  still reachable from Home.
- `np_sheet_button` now handles cases 1..4 only; `arm_sheet` comment updated.

### (b) Pure white titles (`0xFFFFFF`)

- `COL_TEXT` changed from `0xF0F0F0` to `0xFFFFFF` (comment: pure white titles/main
  text, no RGB565 pink cast). Since all title text uses `COL_TEXT`, this covers header
  titles, Now Playing song title, list/queue row titles, scrub target time, search
  field text, home labels and main icons/knobs/transport. The one literal `0xF0F0F0`
  home icon mask colour was changed to `COL_TEXT`.
- Secondary gray `COL_TEXT2 = 0xA0A0A0` (artist/subtitles/status/times/labels) and
  `COL_DIM = 0x787878` (disabled/tertiary) are unchanged.
- Source-level colour is exactly `0xFFFFFF` as requested. Host measurement note:
  Halo's `paint()` neutral-gray path (`halo_draw.cpp`, `P.gray` forcing G = 2 x R level)
  renders `0xFFFFFF` text/masks/circles as RGB565 `0xFFDF` (R5=31, G6=62, B5=31), not
  `0xFFFF`; the old `0xF0F0F0` rendered `0xF79E`. If display-perfect `0xFFFF` is required
  that is a Halo draw-path issue outside the UI-owned files. `halo-hosttest-3` was
  notified (use `bright()` or `0xFFDF` for exact-pixel checks).

### (c) Lyrics icon is text lines, not a file

- Sheet Lyrics button uses `ic_list` (Font Awesome `fa-list`, 32 px mask drawn at 30 px
  = horizontal text lines) instead of `ic_file_audio`. No assets were regenerated or
  edited; no quote icon exists in the manifest, so the existing `ic_list` was used.
  `ic_file_audio` remains only as the Home "Songs" icon.
- Queue uses `ic_more_24` in the header and `ic_list` stays the lyrics glyph, so the two
  do not share an icon in the same context.

## 2. Verification (exact commands + output)

### Strict syntax check (our file)

```text
$ nice -n 10 c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Wno-unknown-pragmas \
    -DHALO_BOARD_HIBY -DHALO_R3PRO \
    -I app/halo/build/stage/all/app/halo/vendor/shim \
    -I app/halo/build/stage/all/app/halo/vendor/Halo/src \
    -I app/halo/port/host -I app/halo/port -I app/halo/port/ui \
    -I app/halo/port/assets -fsyntax-only app/halo/port/ui/halo_music_ui.cpp
app/halo/port/ui/halo_music_ui.cpp:148:12: warning: unused function 'char_section' [-Wunused-function]
  148 | static int char_section(char c) {
      |            ^~~~~~~~~~~~
1 warning generated.
rc=0
```

Only the pre-existing unused `char_section` helper warning.

### Temporary host render/interaction harness (outside repo, not committed)

Path:
`/private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-music-ui-4/`
Built against the default fake host objects with `halo_hiby.cpp` recompiled
`-DHALO_HIBY_NO_MAIN`. Result: **checks=36 fails=0**.

```text
sheet surface bbox x=16..343 y=88..289 px=59199
pixels below sheet y>=290 differing from base NP: 0
label Shuffle cx=57 ink x=26..86 width=61 px=365   icon ink px=419
label Repeat  cx=139 ink x=110..169 width=60 px=393 icon ink px=361
label Heart   cx=221 ink x=199..244 width=46 px=264 icon ink px=592
label Lyrics  cx=303 ink x=278..327 width=50 px=282 icon ink px=424
gap Shuffle..Repeat = 23 px
gap Repeat..Heart = 29 px
gap Heart..Lyrics = 33 px
Volume label ink px=309
NP title 0xFFFF pixels=0, 0xFFDF pixels=931 (old 0xF0F0F0->f79e)
header title 0xFFFF pixels=0, 0xFFDF pixels=715
artist gray pixels=184 bbox x=137..222 y=336..348
shuffle 0 -> 1
repeat 0 -> 1
heart fav 1 -> 0
lyrics panel surface bbox y=88..407 px=92974
volume drag 60 -> 50
checks=36 fails=0
```

Covered by the harness: sheet panel bounds and ends above title (pixel diff below
y=290 vs base Now Playing = 0, so title/artist/progress/transport untouched); all 4
icons/labels present with measured gaps; gap tap does nothing; Shuffle toggles and
keeps the sheet open; Repeat cycles; Heart toggles favourite; Lyrics opens the panel
and Back closes it back to Now Playing; volume hit band drag x=120..198 gives 50%;
tap below sheet closes it; header Queue button opens Up Next from the sheet state and
Back returns to Now Playing then Home; title/list titles render bright white; artist
stays gray. Temporary PNG of the new sheet:
`.../halo-music-ui-4/sheet_new.png` (not in repo).

### Required builds (final tree)

```text
$ nice -n 10 ./app/halo/port/build.sh all
  patch 0001-thick-arc-edge.patch (-p1 in .../build/stage/all)
  patch 0002-utf8-overread.patch (-p1 in .../build/stage/all)
  patch 0003-light-text-gamma.patch (-p1 in .../build/stage/all)
  patch 0004-damage-gaps-whole-px.patch (-p1 in .../build/stage/all)
build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage
.../halo_draw.cpp:612:9: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined]
1 warning generated.
build.sh: compiled 14 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
... same pre-existing vendor HALO_INLINE warning
1 warning generated.
build.sh: compiled 14 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
rc=0
```

```text
$ nice -n 10 env HIBY_CORE=1 ./app/halo/port/build.sh all
  patch 0001..0004 (as above)
build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage
.../halo_draw.cpp:612:9: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined]
1 warning generated.
build.sh: compiled 13 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
... same pre-existing vendor HALO_INLINE warning
1 warning generated.
build.sh: compiled 13 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
rc=0
```

(Shell note: the literal form `nice -n 10 HIBY_CORE=1 ./app/halo/port/build.sh all`
is parsed by `nice` as a command named `HIBY_CORE=1` and exits 127; the exact working
equivalent is `nice -n 10 env HIBY_CORE=1 ./app/halo/port/build.sh all` above.)

No warnings/errors came from `ui/halo_music_ui.cpp` on host or mips. `HIBY_CORE=1`
linked against the existing `libcore.a` in `$TMPDIR/hiby-core` (plain host, mips).
The build directory currently holds the `HIBY_CORE=1` build because it was run second.

## 3. Not done / handoff notes

- Not run on device, adb, emulator, or flashing; static/host evidence only.
- `hosttest/` was not edited or run by this role; `halo-hosttest-3` is refreshing
  geometry in parallel and was sent the exact new sheet/queue geometry and the
  0xFFFFFF -> rendered 0xFFDF measurement via trochia.
- New geometry summary for hosttest: sheet x 16..343, y 88..289; button centres
  (57,132), (139,132), (221,132), (303,132); hit x=cx+/-32, y=104..191; labels y=174;
  volume label top 210, slider cy 258 (x 68..328), volume hit y=200..289; header queue
  icon hit x=304..359, y=32..87.
- No assets were touched/regenerated; claude's font hinting changes remain in place.
- No git commit/push performed.
