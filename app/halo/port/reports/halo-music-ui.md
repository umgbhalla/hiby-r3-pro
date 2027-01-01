# halo-music-ui — iPod nano 7 style Halo music UI on fake data (item 6)

Owner: `halo-music-ui`. Files owned and written:

- `app/halo/port/ui/halo_music_ui.h`
- `app/halo/port/ui/halo_music_ui.cpp`
- `app/halo/port/reports/halo-music-ui.md`

Static/host only by this agent: no adb, no device, no emulator, no flashing. No
LVGL, no Rockbox/GPL code, no on-screen test buttons, no pedometer/ebook.
`~/hub/PopkaStudio` was read-only and unmodified.

## 1. Interface with halo-core (as wired in `halo_hiby.cpp`)

`halo_music_ui.h` exports four plain C-linkage entry points:

```c
void halo_music_ui_setup(void);       // build fake library, item slots, register nav root
void halo_music_ui_tick(float dt);    // halo_finger_update() then app state, halo_nav_update(dt)
void halo_music_ui_draw(void);        // halo_nav_draw() (called per damaged band)
void halo_music_ui_loop(void);        // optional per-loop hook (currently no-op)
void halo_music_ui_key(uint8_t mask); // media key pressed-edge bitmask (HALO_MUSIC_KEY_*)
```

All five are `extern "C"` in `halo_music_ui.cpp`; core includes `ui/halo_music_ui.h`
and calls them from `halo_hiby.cpp` (`halo_music_ui_setup()` before `halo_begin()`,
`halo_music_ui_key()` from `halo_hiby_key_take()`, `halo_music_ui_tick()` as the
Halo update callback, `halo_music_ui_draw()` as the draw callback, and
`halo_music_ui_loop()` as the sketch loop hook). `tick()` calls
`halo_finger_update()` itself first; core does not double-call it.

Key bits (`halo_music_ui.h`): PLAYPAUSE 1<<0, NEXT 1<<1, PREV 1<<2, VOLUP 1<<3,
VOLDOWN 1<<4, POWER 1<<5 (matches `halo_input.h` / `halo_hiby_key_take()`).
Mapping: PLAYPAUSE toggles fake playback (starts track 0 if none), NEXT/PREV change
track, VOL± +/-5% through `halo_audio_volume()`.

Halo APIs used: `HaloItem` (`HI_TEXT`, `HI_MASK`, `HI_RRECT`, `HI_CIRCLE`) with
`halo_item_commit/draw` + `halo_view_commit`; `HaloList` (single tall item physics
with manual flat 64 px row rendering, any length, whole-pixel scroll offset, no edge
shrink/fade — `edge=1`, `gap=0`); `halo_nav_begin/open/update/draw/back/bottom_back`
(rect shared-axis stack, 4 open levels, left-edge swipe back); `halo_finger`;
`halo_battery()`, `halo_brightness()`, `halo_audio_volume()`,
`halo_audio_get_volume()`, `halo_display_is_on()`, `halo_ms()`.

Fonts/icons from `app/halo/port/assets/halo_assets.h` (halo-assets, written while
we worked): `inter_28` (titles), `inter_23` (list rows), `inter_23_sb` (screen
titles), `inter_18` (secondary/times/status), `inter_64` (letter-rail bubble);
masks `ic_music`, `ic_mic`, `ic_disc`, `ic_file_audio`, `ic_list`, `ic_gear`,
`ic_back`, `ic_chevron_right`, `ic_play_40`, `ic_pause_40`, `ic_prev_40`,
`ic_next_40`, `ic_shuffle`, `ic_repeat`, `ic_play_24`, `ic_battery_24`,
`ic_battery_75_24`, `ic_battery_50_24`, `ic_battery_25_24`,
`ic_battery_empty_24`.

## 2. Screens and behaviour

- **Home**: status bar (left current-track chip, right battery glyph + percent),
  header "Music", 2 x 3 grid of 96 px round accent icons with 18 px labels:
  Music, Artists, Albums, Songs, Playlists, Settings. Tap arms on press (pressed
  circle `#303030`), opens on tap.
- **Library lists** (Music menu, Artists, Albums, Songs, Playlists, artist/album/
  playlist songs): 56 px header with 56 px back arrow hit box + 23 px Semibold
  title; black shield over status+header so scrolled rows never draw under chrome;
  64 px flat rows on black (pressed row `#303030`), 23 px title at y+7, 18 px
  secondary at y+35, ellipsis via Halo `fit`; album/playlist rows have a 48 px
  radius-6 tile with accent disc; rows opening a sublist show a chevron; the
  current track title is accent with a small play glyph. Lists >= 50 rows (Songs,
  56) show a right 36 px letter-rail drag strip (A-Z/#) with a 112 px surface and
  64 px accent letter bubble while dragging; other long lists get a 3 px
  right-edge scrollbar. List scroll uses `HaloList` physics as one tall item,
  whole-pixel row placement, scroll position preserved on back.
- **Now Playing**: status bar; left back arrow (56 px hit) beside 240 x 240 art
  tile at x 60..300, y 32..272 with a geometric accent note (no cover art); title
  28 px at y 278 (centred with ellipsis when it fits; marquee when wider: 1.5 s
  wait, 30 px/s, whole-pixel offset, 1 s pause, only while display is on);
  artist 18 px `#A0A0A0` at y 312; 8 px progress bar y 350..358 x 16..344 with
  accent fill and hit band y 338..390; scrubbing claims the finger, shows the
  target time at 28 px in place of the artist, finer scrubbing when dragging
  down > 40 px, seeks on release; times 18 px equal-width digits elapsed left,
  `-m:ss` right at y 364; transport at y 436: prev centre 84 (72 px hit), play/
  pause centre 180 (80 px hit, accent), next centre 276 (72 px hit), pressed
  circle `#303030`; play/pause icon swaps in place with fake state.
  Tapping the art toggles the 56 px strip over the lower art edge (y 216..272,
  x 60..300, `#303030` surface): shuffle, repeat (cycles Off/All/One; "1" badge
  for One), queue; auto-hides after 4 s. Queue opens an in-place "Up Next" panel
  (5 rows, tap a row to play it; back arrow closes the panel). Back arrow
  otherwise pops nav; left-edge swipe back is handled by `halo_nav`.
- **Settings** (list view, 6 x 64 px rows): Brightness slider 0..100 (calls
  `halo_brightness(v*255/100)`), Volume slider 0..100 (calls
  `halo_audio_volume(v)`), Shuffle toggle (moves knob + accent, not colour alone),
  Repeat choice (Off/All/One, tap cycles), Auto Off choice (15 s/30 s/45 s/Off,
  fake/local only), About info row "Halo Music 1.0". Sliders claim the finger on
  press so nav edge-back cannot steal the drag; tapping a slider row sets the
  value from x, dragging updates live.

Design values follow `docs/design/UI-DESIGN-PRINCIPLES.md`: black bg, `#F0F0F0`/
`#A0A0A0`/`#48A4F8`/`#303030`/`#181818`/`#787878` exact panel levels, 16 px
margins (328 px content), 52 px minimum hit floor, 64 px rows, 72/80 px transport,
Inter 28/23/18 with equal-width digits, no test buttons, no motion unless state
changes (marquee only).

Fake data: 56 invented tracks (sorted alphabetically, incl. one long title for
marquee/ellipsis), 6 artists, 6 albums, 4 playlists; fake playback clock advances
`g_pos` by `dt` while playing, ends/repeats per repeat/shuffle state. No audio
backend is started by the UI.

Damage/idle: every layout re-authors all public `HaloItem` fields each frame and
leaves tracker fields to `halo_item_commit`; unused pool entries are hidden by
committing alpha 0; item text pointers only point at static data or per-slot
buffers. Verified on the host harness: 120 idle frames on Home produced 0 dirty
frames (`dirty=1 clean=3 presents=1` before, `dirty=1 clean=123 presents=1`
after). An idle Now Playing screen only changes the progress pixel (~1.8/s) and
the time text once a second, as designed.

## 3. Build verification (exact commands + output)

```text
$ app/halo/port/build.sh host
... (staged vendor + applied 0001..0004 patches; one warning from vendored
    halo_draw.cpp:612 HALO_INLINE macro redefined, not from UI)
build.sh: compiled 11 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
rc=0

$ app/halo/port/build.sh mips
build.sh: mips display source: app/halo/port/hiby_display.c
... (same single vendor warning)
build.sh: compiled 11 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
rc=0
$ file app/halo/build/mips/hibyui
app/halo/build/mips/hibyui: ELF 32-bit LSB executable, MIPS, MIPS32 rel2 version 1 (SYSV), statically linked, with debug_info, not stripped
```

The build used the Linux shim from `app/halo/proposal/halo-shim`, the staged
vendored Halo copy, `app/halo/port/assets/halo_assets.cpp`, `halo_hiby.cpp`,
`halo_input.cpp`, `halo_system.cpp` and `ui/halo_music_ui.cpp`.

No warnings or errors were emitted from `ui/halo_music_ui.cpp` on host or mips.

## 4. Host visual check (temporary harness, outside repo)

Built a throwaway host harness in the approved temp directory using the same
staged host Halo core + assets + `hiby_display_host.c` (with `-DHALO_HIBY_NO_MAIN`
for the core main) and injected logical touch samples through
`halo_input_inject_touch_logical()`. Captured `hiby_display_host_fb()` (upright
RGB565 360x480) to PNG and looked at these screens: home, Music menu, Songs
(top and scrolled), Songs letter rail (bubble "T", list jumped to title "The
Longest Drive Home..."), Albums, album songs, Artists, artist songs, Playlists,
playlist songs, Now Playing (playing, paused, next/prev, strip open, repeat
One badge, queue "Up Next"), Settings (initial and after toggle/choice/slider
changes), long-title marquee at 0/2/3.5/5 s, scrubbing with target time 1:57.
All rendered inside 360x480 with no clipping at edges, no missing glyph boxes,
and no overlap of status/header with list rows. Device was not used by this
agent.

## 5. Notes / open items for later

- Fake playback/settings only: no audio backend, no persistence; `Auto Off` is
  a fake local choice (not wired to halo-system idle timeout because the Halo
  public API has no idle-timeout setter). Brightness/Volume call the existing
  Halo APIs; settings reset at boot.
- Status battery shows `--` when `halo_battery().ok` is false (host stub); on
  device `halo_system` supplies real CW2015 values.
- Marquee scrolls the full title across the 328 px window using whole pixels and
  clips at the physical screen edges (Halo has no rect clip primitive); it stops
  while `halo_display_is_on()` is false.
- Queue is an in-place panel inside the Now Playing slot (avoids exceeding
  `halo_nav`'s 4-open-screen depth for Home -> Music -> Artists -> songs -> NP).
- Settings slider rows claim the finger on press so `halo_nav` edge-back cannot
  steal a horizontal drag that starts near x < 60; transport buttons rely on the
  tap-arm pattern (only prev's left edge overlaps the 60 px back zone).
- Touch coordinate transform / touch flip is owned by halo-input/system, not
  this UI; all hit boxes assume logical upright 360x480 coordinates.
