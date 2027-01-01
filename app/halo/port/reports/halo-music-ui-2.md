# halo-music-ui-2 — nano 7 home, stock-parity screens, diagnostics, Now Playing spacing

Owner: `halo-music-ui-2` (claude message #454, round 2). Date: 2027-01-01.

Owned and written files (only these):

- `app/halo/port/ui/halo_music_ui.cpp`
- `app/halo/port/ui/halo_music_ui.h`
- `app/halo/port/reports/halo-music-ui-2.md`

Static/host only: no adb, no device, no emulator, no flashing, no commit/push.
`~/hub/PopkaStudio` was read-only and untouched; `.env`, `studio/secrets`, `dumps/`,
`emu/`, `re/ghidra-proj/`, `.bus/` untouched. No LVGL, no Rockbox/GPL code, no
pedometer/ebook, no on-screen test controls.

## 1. What changed

### Data and actions (item 3)

- All library, playback, queue, settings, service and capability data/actions go
  through `halo_ui_data.h` (`hui_*`). The UI has no fake track/artist/album table
  or fake playback clock of its own.
- `halo_music_ui_setup()` calls `hui_init()`, reads `hui_get_caps/services`,
  `hui_get_playback/track`, and primes diagnostics. `halo_music_ui_tick()` calls
  `hui_tick((uint32_t)(dt*1000+0.5f))`, drains `hui_poll_event()`, refreshes
  playback/services and calls `halo_nav_update()`.
- Playback: `hui_play/pause/toggle/next/prev/seek/set_volume/set_shuffle/set_repeat`;
  queue: `hui_queue_rows/jump`; library: `hui_list_open/count/rows/letter/close`
  over `hui_query` for Songs, Albums, Artists, Album Artists, Genres, Folders,
  Playlists, Favourites, Recently Played and search; play: `hui_play_list`.
- Settings: every row uses `hui_get_setting_def/get/set`; EQ presets/bands use
  `hui_setting_*` (`HUI_SET_EQ_*`, `hui_eq_preset_count`). Brightness is the one
  board/display setting outside `hui_*`: it uses `halo_system_brightness_set/get`
  and persists `display/brightness` via `halo_prefs_put_i32` on slider release.
- Capabilities: `hui_caps` gates Bluetooth, Wi-Fi, USB mode, card SD/UDisk,
  storage/about/diagnostics; `hui_setting_def.disabled` and `disabled_options`
  gate rows and options (e.g. DSD DoP/Native DSD). Disabled rows/options are
  greyed with an "Unavailable"/note label and never call their action.
- Diagnostics and status-bar battery come from `halo_diagnostics.h`
  (`halo_diag_read`, `halo_diag_format_*`). Poll interval is 250 ms while the
  Diagnostics screen is open and 1000 ms otherwise; entering Diagnostics calls
  `halo_diag_reset()` + a priming read. Missing values format as "unavailable",
  are dimmed and never invented. Fake-provider storage/about/diagnostics values
  show a "Preview data (fake provider)" note where applicable.

### Home (item 1)

- Home is three swipeable pages (`HaloPager` physics, whole-pixel page offset)
  of 2 x 3 round 96 px icons (`r = 48`) with 18 px labels, and three page dots.
- Each of the 18 home icons has its own colour (`kHomeColors`), not all blue.
- Pages: **Music** (Music, Artists, Albums, Songs, Playlists, Search), **Library**
  (Folders, Genres, Album Artists, Favourites, Recently, Queue), **System**
  (Settings, Equalizer, Diagnostics, Storage, Sleep, About).
- Back: left-edge swipe (Halo nav, kept), 56 x 56 header back arrow, and a
  600 ms long-press on the header (y 32..88) on every non-home screen, including
  Now Playing (closes the queue panel first, then leaves).

### Screens (item 2, no pedometer/ebook)

Screen catalogue (`halo_music_ui_screen_count() == 38`):

```text
0 Home                    1 Music Menu          2 Artists
3 Albums                  4 Album Artists       5 Songs
6 Genres                  7 Folders             8 Folder (root contents)
9 Folder Songs            10 Playlists          11 Playlist Songs
12 Favourites             13 Recently Played    14 Search (keyboard)
15 Search Results         16 Queue              17 Now Playing
18 Settings               19 Equalizer          20 DSD Mode
21 Gain                   22 Digital Filter     23 Balance
24 Max Volume             25 Gapless            26 Replay Gain
27 Shuffle                28 Repeat             29 USB Mode (disabled)
30 Bluetooth (disabled)   31 Wi-Fi (disabled)   32 Sleep Timer
33 Language               34 Storage            35 Library Rescan
36 About                  37 Diagnostics
```

- Music menu keeps Artists, Albums, Album Artists, Songs, Genres, Folders,
  Playlists, Favourites, Recently Played, Search and Now Playing.
- Folder browser descends folder -> folder -> songs (`HUI_LIB_FOLDERS` rows),
  songs play through `hui_play_list`.
- Search has a 6 x 5 on-screen keyboard (A-Z, space, del, clr, go) on the
  content grid: keys 52 x 54 px inside x=16..344 (3.2 px gaps), top y=162,
  bottom edge y=456 (24 px bottom margin); "go" opens a library list with
  `hui_query.search`.
- Settings list is scrollable: inline Brightness/Volume sliders plus Equalizer,
  Shuffle, Repeat, DSD mode, Gain, Digital filter, Balance, Max volume, Gapless,
  Replay gain, USB mode, Bluetooth, Wi-Fi, Sleep timer, Language, Storage,
  Rescan library, About, Diagnostics, Reset settings.
- Disabled proof points rendered from fake caps: DSD Mode (Convert to PCM active,
  DoP / Native DSD grey "Unavailable" + note), USB Mode (whole row grey "USB
  modes unavailable"), Bluetooth and Wi-Fi (grey "Unavailable on this hardware").
- Queue full screen uses `hui_queue_rows`/`hui_queue_jump`; Now Playing also keeps
  its 6-row in-place "Up Next" panel.
- Diagnostics shows Battery (%/status), Voltage (battery + USB/VBUS), Memory
  (used/total/pct), CPU (%/load), FPS (frame rate/loop/dirty), Frames
  (frames/dirty/clean), Present (copy/wait/eof), Uptime/clock.

### Now Playing (item 4)

- Back arrow has its own header row: status bar y 0..32, header y 32..88 with a
  56 x 56 back arrow at centre (28, 60) and "Now Playing" title. The cover tile is
  200 x 200 at y 90..290, so the arrow never sits beside or over the cover.
- Layout below: title 28 px top 294; artist 18 px top 331; 8 px progress bar
  centre y 366 (hit band y 350..390); times 18 px top 374; transport centres
  y 438 (prev 72 px hit, play 80 px hit, next 72 px hit; bottom 478 < 480).
- Art tap still toggles the 56 px strip (shuffle/repeat/queue) over the lower
  cover edge; marquee only for overlong titles, whole-pixel, stops when display
  off; scrubbing (with drag-down fine mode) seeks via `hui_seek`.

### Host/debug test hooks (item 6, declared in `halo_music_ui.h`)

Not drawn, not touch controls. Documented in the header:

```c
int         halo_music_ui_screen_count(void);
const char *halo_music_ui_screen_name(int index);
int         halo_music_ui_screen_show(int index);   // resets to Home, opens target one level up
int         halo_music_ui_screen_current(void);     // catalogue id or -1 for normal nav
int         halo_music_ui_test_state(const char *name);
```

`test_state()` names: `home`, `home_page1`, `home_page2`, `now_playing`,
`now_playing_playing`, `now_playing_paused`, `now_playing_strip`,
`now_playing_queue`, `queue_panel`, `queue`, `diagnostics`, `settings`, `search`,
`search_keyboard`, `search_results`, `rescan_running`, `eq`, `disabled_bt`,
`disabled_wifi`, `disabled_usb`, `disabled_dsd`, `storage`, `about`, `bluetooth`,
`wifi`, `usb_mode`, `dsd_mode`, `language`, `sleep_timer`, `folder`,
`folder_songs`, `playlist_songs`.

## 2. Display and interaction discipline

- 360 x 480, Inter 28/23/18 (plus `inter_64` letter-rail bubble), 64 px rows,
  transport 72/80 px, 56 px header arrow, 16 px margins, exact palette levels
  (`#000000/#181818/#303030/#F0F0F0/#A0A0A0/#48A4F8/#787878`); home circles use
  a per-icon nano 7 colour set.
- Flat rows on black, whole-pixel scroll offset (`lroundf`), sticker/cover tiles
  48 px radius 6, list rail only at >= 50 rows with 36 px drag strip.
- Touch coordinates are raw-upright logical 0..359 x 0..479 (no flip here;
  `.env`/input owned by halo-input). Event parsing stays in `halo_input.cpp`.
- Clean idle: idle Home 120 frames = 0 dirty / 0 presents; paused Now Playing
  (fitting title) 120 frames = 0 dirty; playing Now Playing 120 frames = 5 dirty
  (progress/time only, as designed).

## 3. Verification (exact commands + output)

### Full build (host + mips)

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

$ file app/halo/build/mips/hibyui
app/halo/build/mips/hibyui: ELF 32-bit LSB executable, MIPS, MIPS32 rel2 version 1 (SYSV), statically linked, with debug_info, not stripped
```

No warnings or errors were emitted from `ui/halo_music_ui.cpp` on host or mips.
(`./app/halo/port/build.sh host --compile-only` and `mips` also passed while iterating.)

### Host render harness (temporary, outside repo)

Built in the approved temp dir with the staged host Halo core + assets + real
`halo_hiby.cpp` (recompiled with `-DHALO_HIBY_NO_MAIN`) + host display stub;
captured `hiby_display_host_fb()` to PPM/PNG and inspected the images.

```text
$ <temp>/test   (all 38 catalogue screens + 32 named states)
screen_count=38
screen  0 rc=0 cur= 0 nonblack= 47680 Home
...
screen 37 rc=0 cur=37 nonblack= 17253 Diagnostics
bogus_state rc=-1
idle_home frames=120 dirty=0 presents=0
idle_np_paused frames=120 dirty=0 presents=0
np_playing frames=120 dirty=5 presents=5
fails=0
```

Every screen `rc=0`, `screen_current()==index`, nonblack pixels > 500 (all render
inside 360x480). Images reviewed: home pages 0/1/2 (distinct colours, dots,
"Album Artists"/"Recently" labels fit), Music menu, Artists, Albums, Genres,
Folders/Folder drill, Playlists, Favourites, Recently Played, Songs + scrolled +
letter-rail "B" bubble, Search keyboard/typed query/results ("rain" -> 5 rows),
Queue, Now Playing (plain, strip open, queue panel, paused/playing), Settings
+ scrolled (disabled USB/Bluetooth rows grey), Equalizer (toggle, preset,
bands), DSD Mode (disabled options), Gain/Filter/Balance/Max Volume/Gapless/
Replay Gain/Shuffle/Repeat/Language/Sleep Timer, Storage, Library Rescan, About,
Diagnostics (unavailable and live fixture), disabled Bluetooth/Wi-Fi/USB/DSD.

### Interaction + fixture checks (same temp harness, second binary)

```text
$ <temp>/test2
diag battery_ok=1 pct=87 mv=4020 cpu_ok=1 cpu=28.6 mem_ok=1 used_kb=28212 fps_ok=1 fps=4.0
ok: diagnostics fixture battery percent
ok: diagnostics fixture battery voltage
ok: diagnostics fixture memory
ok: diagnostics fixture cpu delta
ok: header back arrow tap returns home
ok: long-press header returns home
ok: left-edge swipe returns home
ok: USB mode setting disabled
ok: disabled USB mode row does not navigate
ok: DSD DoP option stays unavailable
ok: DSD screen stays open
ok: search GO opens results screen
ok: Gapless toggle changes setting
balance 0 -> 9
ok: Balance slider tap sets value
brightness 180 -> 143
ok: Settings brightness slider changes backlight level
volume 60 -> 50
ok: Settings volume slider changes volume
ok: Now Playing strip shuffle toggles
ok: Now Playing back arrow returns home
ok: NP queue panel back closes panel, stays on NP
ok: second back leaves Now Playing
queue index after tap row 2: 2
ok: Queue screen row tap jumps
test2 fails=0
```

Diagnostics fixture: battery 87%/4.02 V/Charging, VBUS 5.00 V, memory
27.6/55.9 MB (49% used, Linux 3.10-style meminfo without MemAvailable), CPU delta
28.6%, FPS 4.0/s in the harness; rendered screen showed 87%, 4.02 V, 49% used,
27.6/55.9 MB, frames dirty/clean, FPS/loop/dirty. (CPU/FPS need an advancing
`/proc/stat` and >= 200 ms real delta; a static fixture read twice correctly falls
back to "unavailable".)

```text
$ <temp>/test3   (scroll, rail, folder drill)
folder drill depth=3 current=-1
test3 done
```

Verified Songs drag scroll, letter-rail drag with "B" bubble, Settings scroll to
the lower rows including greyed "USB mode / USB modes unavailable", folder drill
(root -> album folder -> song -> Now Playing).

## 4. Notes / limits

- The UI relies on the fake provider for preview values; core adapter can replace
  it via `halo_ui_data_core.cpp` without UI changes. `hui_caps`/disabled bits are
  honoured; enabling BT/WiFi/USB or DSD DoP/Native later only needs provider caps
  plus matching options.
- Cover art is still the plain note tile (`hui_art` returns NULL in fake; no
  `HaloImage` alpha/ext table conversion is done yet).
- Search keyboard covers A-Z, space, delete, clear, go; no punctuation/numbers
  and no password entry for secured Wi-Fi (those rows are disabled, not faked).
- Brightness persistence writes `display/brightness` (0..255) via
  `halo_prefs_put_i32` on release; halo_system owns loading/backlight writes.
- Long-press back threshold is 600 ms, header area only (y 32..88), so row long
  presses/slider drags do not trigger back.
- Not run on the device (hard rules); all claims above are host build/harness and
  source observations only.
