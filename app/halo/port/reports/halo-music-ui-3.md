# halo-music-ui-3 — round 3 UI items (#508)

Owner: `halo-music-ui-3` (claude #508 UI items, #509). Date: 2027-01-02.

Owned and written files (only these):

- `app/halo/port/ui/halo_music_ui.cpp`
- `app/halo/port/ui/halo_music_ui.h`
- `app/halo/port/reports/halo-music-ui-3.md`

Static/host only: no adb, no device, no emulator, no flashing, no git commit/push.
No changes to `halo_ui_data*`, `halo_diagnostics*`, `build.sh`, assets, `app/core`,
hosttest, `dumps/`, `emu/`, `re/ghidra-proj/`, `.bus/`, `~/hub/PopkaStudio`.
No LVGL/Rockbox/GPL, no pedometer/ebook, no on-screen test controls, no new unit
tests for state logic.

## 1. What changed

### 1) EQ sliders fill from the 0 dB centre

- `SM_EQ` band rows set `RowDesc.bipolar`; the generic row builder draws the normal
  track, a centre tick at 0 dB (x = 180 for -120..120, 24 px tall so it shows above
  and below the knob), and fill **from the centre to the current value** left or
  right (accent; dim when disabled), with the knob at the value position.
- Drag mapping (`page_slider_from_x`) is unchanged and linear over x 16..344, so
  0 dB maps to the centre; labels, value text (`+7.0 dB` / `-7.0 dB`), preset row,
  toggle row and disabled state are unchanged. Non-EQ sliders keep left-to-right fill.

### 2) Now Playing: hidden status title, cover sheet, lyrics, volume, progress drag

- **Status bar**: `add_status_bar(s, show_title)` hides the repeated song title on
  Now Playing (also its queue panel and lyrics panel). The play-state dot and
  battery percentage/icon remain; other screens still show the playing title.
- **Cover tap** opens a nano-7 style control sheet over the cover/title area
  (panel x 16..344, y 88..340, `#181818`, radius 12, auto-hides after 4 s like the
  old strip). It leaves the progress bar (hit band y 350..390) and transport
  (y 396..478) uncovered and directly usable.
  - Row of five 64 x 64 hit targets at y 148:
    - **Shuffle**: toggles `hui_set_shuffle` + `HUI_SET_SHUFFLE` (accent when on).
    - **Repeat**: cycles off -> all -> one via `hui_set_repeat` + `HUI_SET_REPEAT`,
      shows "1" for one.
    - **Heart**: reads `hui_get_track`, toggles `hui_set_favorite`, refreshes the
      current track (accent when favourite).
    - **Lyrics**: opens the lyrics panel (below).
    - **Queue**: opens the existing 6-row "Up Next" panel.
  - **Volume slider** (y 282, track x 68..328, 56 px tall hit band): live drag via
    `hui_set_volume` / playback volume; shows percentage and volume icon; when
    `volume_fixed` it shows "Fixed", dims, and does not drag.
  - Tapping outside the sheet closes it without activating the control underneath.
- **Lyrics panel** (panel x 16..344, y 88..408, header "Lyrics" + back arrow):
  calls `hui_lyrics_load(track_id)` and reads lines with `hui_lyrics_line(i, &ms,
  text, size)` after the matching `HUI_EV_LYRICS` event (`value` = count or error);
  copies up to 128 lines into a bounded cache (text 96 chars). Shows 8 lines around
  the current timed line (position from `g_pb.position_ms`), current line in accent;
  untimed lines (`ms < 0`) show all without highlight. `has_lyrics == 0` shows
  "No lyrics for this track" + "This track has no lyrics"; zero lines/error shows
  "Lyrics unavailable"; waiting for an async provider shows "Loading lyrics...".
  Back arrow / long-press back closes the panel and stays on Now Playing; track
  changes while open reload the panel.
- **Progress bar**: the existing scrub hit band (y 350..390, x 4..356) is kept
  separate from cover (x 80..280, y 90..290), header (y 32..88) and transport
  (y >= 396). Dragging updates the bar and target time live and seeks on release;
  dragging down keeps the fine mode. Pressing the progress bar while the sheet is
  open closes the sheet and scrubs directly. No accidental transport/cover action.
- Existing Now Playing layout is preserved: back arrow in its own header row, 200 px
  cover at y 90..290, title/artist, progress/times, 72/80/72 transport at y 438.

### 3) Diagnostics: Buttons, LED test and SD card rows

Diagnostics rows are appended after Uptime (rows 0..10 when `caps.diagnostics`),
keeping the existing rows 0..7 order and labels. Live data comes only from
`halo_diagnostics.h`:

- **Row 8, Buttons** (`HaloDiagKeys`, `halo_diag_keys_read`,
  `halo_diag_format_keys`): polled every tick while Diagnostics is on top (read-only
  separate evdev client, no grab/drain of `halo_input`). Value = live down mask
  ("none down" / "Power+Next" / "unavailable"); sub = `Last: Play (164), N wakes`
  from the last press edge and `wake_count`, or "No key pressed yet". Pressed state
  highlights the title in accent. No key source -> value "unavailable", sub "No
  input device", row dimmed/disabled.
- **Row 9, LED test** (`halo_diag_led_start/step/stop/status/format_led`): shows
  `halo_diag_format_led` state ("idle" / "test: red" / "error" shown as
  "unavailable"). Tap while idle starts red (pattern 0 + red); each tap steps
  red -> green -> blue -> white; tapping at white stops (channels 0 + pattern 1).
  Failure sets `last_result < 0`, shows "unavailable" + "LED control unavailable"
  and greys the row. `halo_diag_led_restore()` is called whenever the Diagnostics
  screen stops being on top (back arrow/edge swipe/navigation), in
  `reset_to_home()`, and when the probe-level test state leaves the screen; the
  restore only runs if the test is active. No fake LED state is shown.
- **Row 10, SD card** (`HaloDiagnostics.sd_*`, `halo_diag_format_sd`): value is
  `29.7 / 119.2 GB` (or MB) when mounted; sub "Mounted, free / total". Absent ->
  "No card" / "No card inserted"; present unmounted -> "Not mounted" / "Card
  present, not mounted"; statvfs failure -> "Space unavailable" / "Mounted, space
  unavailable"; unreadable sources -> "unavailable" / "SD status unavailable";
  those error rows are dimmed/disabled. Never invents capacity.

`g_led`/g_keys are initialised in setup and on entering Diagnostics; LED status is
refreshed after actions so the row redraws immediately.

### 4) Rounded real cover art

- `hui_art(art, px)` is called with 64 px for list cover tiles and 240 px for the
  Now Playing 200 px tile (valid sizes are 64/120/240/360; the current UI has no
  120 or 360 px tile). Host-order RGB565 top-left row-major is used directly
  (`board.h` `HALO_PX` identity); no rotation is applied.
- **Pointer lifetime / multiple thumbs**: the fake provider has one buffer per
  size and overwrites it on each call for a different art id, and core pointers
  are valid only until the next poll. The UI copies into bounded static caches:
  10 LRU 64 x 64 RGB565 slots (8 visible rows + slack) and one 240 x 240 slot for
  Now Playing. No heap allocation/leak; total static storage ~223 KiB. A cache miss
  calls `hui_art` and copies immediately; `NULL` while loading keeps the placeholder.
- **Halo image alpha**: one rounded-corner 4-bit alpha mask + ext rows per source
  size (list 64 px -> 48 px screen radius 6 => source radius 8; NP 240 px -> 200 px
  screen radius 12 => source radius 14.4). Coverage uses the Halo rrect distance
  formula, 15 inside/0 outside, ext first/last non-empty column per row.
  `HaloImage` wrappers use `HI_IMAGE` via `add_image_c` with scale to the tile.
  `HaloItem.color` carries the art id (unused for `HI_IMAGE`, hashed by Halo) so an
  art change at a reused cache pointer damages the tile.
- List thumbnails (Albums/Playlists rows that already had cover tiles) draw the
  rounded 64 px cover in the 48 px tile (disabled rows alpha 0.45); missing/NULL
  art keeps the surface tile + disc/note mark. Now Playing draws the 240 px cover
  in the 200 px tile; NULL/loading keeps the existing surface tile + note mark.
  Folder rows keep the folder icon. 16 px panel margins, outer black border and
  existing row geometry are unchanged.

### 5) Test hooks

`halo_music_ui_screen_count()` stays **38** and all screen names/order are
unchanged. Existing hook signatures are unchanged. New/updated named states in
`halo_music_ui_test_state()` (also documented in `halo_music_ui.h`):

- EQ: `eq_center`, `eq_bands` (aliases of `eq`), `eq_curve` (sets a deterministic
  +/- curve across the 10 bands then shows Equalizer).
- Now Playing: `now_playing_sheet`, `now_playing_cover_tap`, `cover_tap` (same as
  existing `now_playing_strip`), `now_playing_lyrics` / `lyrics` (selects a track
  with lyrics if needed, opens the lyrics panel), `now_playing_lyrics_unavailable`
  / `lyrics_unavailable` (selects a track with `has_lyrics=0`), `album_covers`
  (Albums list with real covers).
- Diagnostics: `diagnostics_lower`, `diagnostics_buttons`, `diagnostics_led`,
  `diagnostics_sd`, `diagnostics_buttons_led_sd` (Diagnostics scrolled to the
  bottom showing Buttons/LED/SD), `diagnostics_led_active` (starts the LED test
  via the real API then scrolls; host fixtures via `HaloDiagPaths` drive it).
- `now_playing_strip` now renders the new cover-tap sheet; queue/panel states
  unchanged. Test hooks are not drawn and not touch controls.

## 2. Verification (exact commands + output)

### Required builds (final tree)

```text
$ ./app/halo/port/build.sh all
  patch 0001-thick-arc-edge.patch (-p1 in .../build/stage/all)
  patch 0002-utf8-overread.patch (-p1 in .../build/stage/all)
  patch 0003-light-text-gamma.patch (-p1 in .../build/stage/all)
  patch 0004-damage-gaps-whole-px.patch (-p1 in .../build/stage/all)
build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage
... halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined] (pre-existing vendor warning)
1 warning generated.
build.sh: compiled 14 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
... same pre-existing vendor HALO_INLINE warning
1 warning generated.
build.sh: compiled 14 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
rc=0

$ HIBY_CORE=1 ./app/halo/port/build.sh all
  patch 0001..0004 (as above)
build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage
... pre-existing vendor HALO_INLINE warning
1 warning generated.
build.sh: compiled 13 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
... pre-existing vendor HALO_INLINE warning
1 warning generated.
build.sh: compiled 13 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
rc=0

$ file app/halo/build/mips/hibyui
app/halo/build/mips/hibyui: ELF 32-bit LSB executable, MIPS, MIPS32 rel2 version 1 (SYSV), statically linked, with debug_info, not stripped
```

No warnings or errors were emitted from `ui/halo_music_ui.cpp` on host or mips.
`HIBY_CORE=1` linked against the existing `libcore.a` in `$TMPDIR/hiby-core`
(plain/mips, built by halo-core-build); the core adapter linked with no UI API
mismatches.

### Strict syntax check (our file)

```text
$ c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Wno-unknown-pragmas \
    -DHALO_BOARD_HIBY -DHALO_R3PRO -I <staged shim/Halo> -I app/halo/port/host \
    -I app/halo/port -I app/halo/port/ui -I app/halo/port/assets \
    -fsyntax-only app/halo/port/ui/halo_music_ui.cpp
app/halo/port/ui/halo_music_ui.cpp:148:12: warning: unused function 'char_section' [-Wunused-function]
1 warning generated.
```

Only the pre-existing unused `char_section` helper warning (not new code).

### Temporary host render/interaction harness (outside repo, not committed)

Built in the approved temp dir from the staged default host objects + real
`halo_hiby.cpp` (`-DHALO_HIBY_NO_MAIN`) + host display stub, deterministic clocks,
temp sysfs/SD/keys/LED fixtures. Checks: 37, fails: 0.

```text
led_pattern after active state: '0'
led_pattern after leaving diag: '1'
cover center before=a6f9 after=fc9d
volume 60 -> 70
seek old=1173 new=173753 expect=172646 dur=242000
diag sd_ok=1 present=1 mounted=1 space=1 free=47299473408 total=494332366848 err=0
keys formatted: 'Power' wake=1
checks=37 fails=0
EXIT=0
```

Covered: all 17 new named states return 0 and render without crash; LED start writes
pattern 0, normal back-arrow leaving Diagnostics restores pattern 1; EQ curve
positive fill is only right of centre, 0 dB has no side fill and shows the centre
marker/knob; NP cover art fills the tile, rounded top-left corner is black and the
edge starts at x=80, cover changes on next track; sheet shuffle/repeat/heart/volume
drag work (volume clamps at fake Max volume 70); progress drag from x=100..250 seeks
proportionally (173.8 s vs expected 172.6 s of 242 s); lyrics panel renders readable
lines and back closes it without leaving NP; unavailable lyrics message renders;
sheet Queue opens the panel and back closes it; SD fixture reads mounted/free/total;
injected Power key reads available with `Power` down and wake_count 1.

## 3. Notes / not verified

- Old `halo-hosttest` round-2 assertions that look for `COL_SURF` pixels across the
  NP cover / album cover tiles (e.g. `cover_miny` surface bbox, album tile column
  x=18 surface runs) will now see real RGB565 cover pixels instead of surface fill;
  hosttest was not modified per instructions. Screen catalogue/idle/damage logic is
  unchanged in shape; the new cover cache/alpha is deterministic per art id.
- Current tiles request 64 px (list) and 240 px (Now Playing); 120/360 are accepted
  API sizes but there is no 120/360 px tile in the existing layout.
- `halo_hiby_shutdown()` has no UI cleanup callback and `halo_music_ui.h` has no
  shutdown hook; LED restore is wired to leaving Diagnostics and `reset_to_home()`.
  Normal app exit does not call the UI cleanup path (not changed; halo_hiby is
  outside this task's files).
- No device/emulator was used; everything above is host/static evidence.
