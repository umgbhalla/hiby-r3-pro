# halo-hosttest - host UI render, clipping and damage harness

Owner: `halo-hosttest` (assignment 3 item 7 + round-2 UI verification). Date: 2027-01-02.

Static/host only: no adb, no device, no emulator, no flashing, no on-screen test controls.
`~/hub/PopkaStudio` was read-only and untouched; `.env`, `studio/secrets`, `dumps/`, `emu/`,
`re/ghidra-proj/` and `.bus/` were not modified. No LVGL, no Rockbox/GPL code copied,
no pedometer/ebook. No git commit/push.

Files owned and written (only these):

- `app/halo/port/hosttest/build.sh` - builds the host test binary from the same staged
  sources as `app/halo/port/build.sh` (isolated `HIBY_BUILD_DIR`; never edits build.sh).
- `app/halo/port/hosttest/hosttest.cpp` - the harness: drives the real host port stack,
  renders all states to PNG, runs geometry/edge/clipping/touch/damage/idle checks.
- `app/halo/port/hosttest/png.h` - dependency-free RGB565 -> RGB8 PNG writer (stored
  DEFLATE blocks, 360x480).
- `app/halo/port/reports/halo-hosttest.md` - this report.

PNG images are written to the temp/scratch directory, not the repository.

## 1. What the harness runs

The harness links the staged Halo core + all four port patches, `halo_hiby.cpp` (recompiled
with `-DHALO_HIBY_NO_MAIN` so the harness supplies `main`), `halo_input.cpp`,
`halo_system.cpp`, `ui/halo_music_ui.cpp`, `ui/halo_ui_data_fake.cpp`,
`ui/halo_diagnostics.cpp`, assets and `host/hiby_display_host.c` (the host display stub and
its upright `host_fb` + 180-degree rotated XRGB shadow).

Determinism/safety in the harness:

- Fake monotonic clock: 16,667 us per frame; injected into input, system and diagnostics
  clocks. All frames are driven with `halo_hiby_frame_at(now_us)`.
- Temp fixture paths for system battery/usb/backlight/prefs and diagnostics sysfs/proc
  files (no `/sys`, `/proc` or `/data` writes). `halo_system_set_idle(0,0,0,40)` keeps the
  panel awake during long deterministic frame runs; this is a host harness setting, not a UI
  change.
- Screens via `halo_music_ui_screen_show(index)` (38) and
  `halo_music_ui_test_state(name)` (32 named states). Taps via
  `halo_input_inject_touch_logical()` through the real input ring and `halo_finger_update()`.
- Settling: keep driving frames until four consecutive clean frames after navigation.
- Damage check: snapshot `host_fb` + `hiby_display_shadow()`, then pause virtual time
  (`halo_hiby_command("pause")`), issue `halo_hiby_command("redraw")` (full 30-band
  `halo_damage_all`), run one paused frame (no `update`, full redraw of current items), and
  compare the new shadow and framebuffer pixel-for-pixel with the snapshot; then resume.
  This is done after settle and again after 60 idle frames for every rendered state, and for
  every screen switch pair.
- Touch hit tests verify header back arrow, Music menu rows, transport boxes, disabled rows
  and the Search keyboard.

## 2. Exact commands and output

### Harness build (host, isolated work dir)

```text
$ HIBY_HOSTTEST_WORK=/private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-hosttest \
    ./app/halo/port/hosttest/build.sh
  patch 0001-thick-arc-edge.patch (-p1 in .../halo-hosttest/build/stage/host)
  patch 0002-utf8-overread.patch (-p1 in .../halo-hosttest/build/stage/host)
  patch 0003-light-text-gamma.patch (-p1 in .../halo-hosttest/build/stage/host)
  patch 0004-damage-gaps-whole-px.patch (-p1 in .../halo-hosttest/build/stage/host)
build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage
... halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined] (pre-existing vendor warning)
build.sh: compiled 14 sources for host
build.sh: compile-only: .../halo-hosttest/build/host/obj
build.sh: linked .../halo-hosttest
rc=0
```

No warnings from `hosttest/*.cpp` or `hosttest/png.h`.

### Harness run (all screens/states + PNG + checks)

```text
$ /private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-hosttest/halo-hosttest \
    /private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-hosttest/out
halo: started on hiby r3pro (hiby)
setup rc=0
screen_count=38
catalogue: 0=Home 1=Music Menu 2=Artists 3=Albums 4=Album Artists 5=Songs 6=Genres 7=Folders 8=Folder 9=Folder Songs 10=Playlists 11=Playlist Songs 12=Favourites 13=Recently Played 14=Search 15=Search Results 16=Queue 17=Now Playing 18=Settings 19=Equalizer 20=DSD Mode 21=Gain 22=Digital Filter 23=Balance 24=Max Volume 25=Gapless 26=Replay Gain 27=Shuffle 28=Repeat 29=USB Mode 30=Bluetooth 31=Wi-Fi 32=Sleep Timer 33=Language 34=Storage 35=Library Rescan 36=About 37=Diagnostics
state screen_00            cur= 0 nonblack= 47680 border=0 bright=[18..342,9..465] arrow=0 title=191 idle(d=0 p=0) dmg=(0,0)/(0,0) png=.../out/screen_00_Home.png
...
state state_playlist_songs cur=11 nonblack= 11571 border=0 bright=[14..342,9..396] arrow=200 title=835 idle(d=0 p=0) dmg=(0,0)/(0,0) png=.../out/state_playlist_songs.png
// albums cover tile centers: 119 183 247 311 375 439
// settings slider track centers: 134 198
// long title row3 title ink x=17..340 y max=314 px=1604 raw_w=600 fit_w=325
// NP back arrow bbox x=14..41 y=48..71; cover surface bbox x=80..279 y=90..289; header surf px=0
// NP centre play/pause accent bbox x=165..193 y=421..454 px=614
// NP prev center=(84,437) px=478 next center=(276,437) px=478
// settings scrolled: first_bright=317 ink_clusters=7
//   cluster y=115..131
//   cluster y=141..154
//   cluster y=179..195
//   cluster y=205..218
//   cluster y=242..259
//   cluster y=269..282
//   cluster y=316..316
diag unavailable: battery_ok=0 mem_ok=0 cpu_ok=0 fps_ok=1 stats_ok=1 disp_ok=1 bright_in_rows0..3=0
diag fixture: battery=87%/4020 mV/Charging charge=1 usb=1 vbus=5000 mem_ok=1 used=28212 pct=49 cpu_ok=1 cpu=28% fps_ok=1 fps=4.0 fps stats_ok=1 disp_ok=1 up=1h 02m clock=2027-01-01 05:31 load=0.42 0.31 0.25
all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0

states_rendered=70 pngs=75
damage: checks=1659 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=4200 static_states=63 static_dirty=0 live_states=7 live_dirty=7 live_presents=16
frames=43344 checks=1303 fails=0
UI-FINDING: screen_14 search keyboard spans x=14..357 (design grid asks 16 px side margins; keys sit 2 px from edges, not clipped)
UI-FINDING: state_search search keyboard spans x=14..357 (design grid asks 16 px side margins; keys sit 2 px from edges, not clipped)
UI-FINDING: state_search_keyboard search keyboard spans x=14..357 (design grid asks 16 px side margins; keys sit 2 px from edges, not clipped)
rc=0
```

Full harness stdout is also at `.../out/run.log` (99 lines, one per state plus checks).
The 70 `state ...` lines all have `border=0` and `dmg=(0,0)/(0,0)`; nonblack pixels range
2,981 (Repeat) to 118,430 (Search keyboard), all well above the >500 non-blank floor.

Live states (expected to update on idle, not failures): `screen_17` Now Playing playing
(d=1/p=1 per 60 frames), `screen_37` Diagnostics (d=4/p=4), `state_now_playing` (d=2/p=2),
`state_now_playing_playing` (d=2/p=2), `state_now_playing_strip` (d=2/p=2),
`state_diagnostics` (d=4/p=4), `state_rescan_running` (d=1/p=1). Paused Now Playing,
queue panel, Queue list, Settings and all other 63 states are static: 0 dirty frames and
0 presents over 60 idle frames each. (Progress/time in Now Playing, the 250 ms diagnostics
poll, and scan progress are the only idle updates.)

### PNG validation (all 75 files decode as 360x480 RGB PNGs)

```text
$ python3 <inline decoder over out/*.png>
pngs=75 bad=0 min_size=518983 max_size=518983
```

### Existing full build (host + static MIPS linkage)

```text
$ ./app/halo/port/build.sh all
  patch 0001-thick-arc-edge.patch ... (4 patches)
  ... halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined (pre-existing vendor warning)
build.sh: compiled 14 sources for host
build.sh: linked .../app/halo/build/host/halo_host
  ... same pre-existing vendor warning
build.sh: compiled 14 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
rc=0

$ file app/halo/build/mips/hibyui
app/halo/build/mips/hibyui: ELF 32-bit LSB executable, MIPS, MIPS32 rel2 version 1 (SYSV), statically linked, with debug_info, not stripped
```

## 3. PNG output list

Directory (temp/scratch, not committed):
`/private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-hosttest/out/`
Manifest: same dir `pngs.txt` (75 absolute paths). All files are 360x480 RGB PNG.

38 catalogue screens:

```text
screen_00_Home.png                 screen_19_Equalizer.png
screen_01_Music_Menu.png           screen_20_DSD_Mode.png
screen_02_Artists.png              screen_21_Gain.png
screen_03_Albums.png               screen_22_Digital_Filter.png
screen_04_Album_Artists.png        screen_23_Balance.png
screen_05_Songs.png                screen_24_Max_Volume.png
screen_06_Genres.png               screen_25_Gapless.png
screen_07_Folders.png              screen_26_Replay_Gain.png
screen_08_Folder.png               screen_27_Shuffle.png
screen_09_Folder_Songs.png         screen_28_Repeat.png
screen_10_Playlists.png            screen_29_USB_Mode.png
screen_11_Playlist_Songs.png       screen_30_Bluetooth.png
screen_12_Favourites.png           screen_31_Wi-Fi.png
screen_13_Recently_Played.png      screen_32_Sleep_Timer.png
screen_14_Search.png               screen_33_Language.png
screen_15_Search_Results.png       screen_34_Storage.png
screen_16_Queue.png                screen_35_Library_Rescan.png
screen_17_Now_Playing.png          screen_36_About.png
screen_18_Settings.png             screen_37_Diagnostics.png
```

32 named test states:

```text
state_home.png                     state_disabled_usb.png
state_home_page1.png               state_disabled_dsd.png
state_home_page2.png               state_storage.png
state_now_playing.png              state_about.png
state_now_playing_playing.png      state_bluetooth.png
state_now_playing_paused.png       state_wifi.png
state_now_playing_strip.png        state_usb_mode.png
state_now_playing_queue.png        state_dsd_mode.png
state_queue_panel.png              state_language.png
state_queue.png                    state_sleep_timer.png
state_diagnostics.png              state_folder.png
state_settings.png                 state_folder_songs.png
state_search.png                   state_playlist_songs.png
state_search_keyboard.png          state_eq.png
state_search_results.png           state_disabled_bt.png
state_rescan_running.png           state_disabled_wifi.png
```

5 extra interaction/fixture captures:

```text
settings_scrolled.png
search_typed.png
diag_unavailable.png
diag_fixture.png
diag_fixture_scrolled.png
```

## 4. Edge, clipping, geometry and interaction findings

- **Blank/content:** all 70 states render non-blank (>500 nonblack pixels; min 2,981).
- **Outer canvas:** 0 non-background pixels in the outer 2 px border on all 75 PNG
  captures (70 states + 5 extra/scroll/fixture PNGs): x<2, x>=358, y<2, y>=478. The host
  display stub also clips to 360x480. No content drawn outside the canvas or clipped at
  the screen edge.
- **Margins:** all non-search states keep bright content inside x=14..342 (one 343 at
  Gapless/Rescan values); no text touches the outer edge. **One UI finding** below for the
  Search keyboard.
- **Headers/back arrows:** all non-home states have the 56 px header, a visible back arrow
  (200 bright glyph pixels, bbox x=14..41, y=48..71 on every one) and a visible title
  (bbox inside x=64..344, y=40..80); Home header titles are visible. Tapping (28,60)
  returns to Home from all 37 non-home catalogue screens.
- **Long text:** Search Results row 3 renders "The Longest Drive Home Th..." (raw width
  600 px, fit width 325 px, ink x=17..340, not clipped at the right margin); Albums
  subtitle "Rowan and the Sea - 8 son..." also ellipsizes. `halo_text_fit_width` <= 328
  and raw 600 > fit 325.
- **64 px row rhythm:** Albums cover tiles at x=18/cx=36 centers y=119,183,247,311,375,439
  (pitch 64); Settings slider track centers y=134 and 198 (pitch 64); Music menu tap at
  y=120 (row 0) renders Artists identical to `screen_02_Artists`, and y=184 (row 1)
  renders Albums identical to `screen_03_Albums` (fb diff 0).
- **Transport (Now Playing):** prev icon center (84,437), play/pause accent bbox
  x=165..193 y=421..454 center (179,437) 30x36, next icon center (276,437), all within
  the nominal 72/80 px positions around y=438. Hit tests: play toggles at (180,438) and
  (180,477) inside the 80 px box, and does nothing at (180,479); next acts at x=245
  inside the 72 px box and not at x=239; prev acts at x=49 inside and not at x=47.
- **Now Playing back arrow vs cover:** arrow bbox y=48..71, x=14..41; cover surface bbox
  x=80..279, y=90..289 (200x200 at y 90..290); zero surface/cover pixels in header
  y=32..87; ≥18 px gap between arrow ink and cover. Back arrow tap returns Home.
- **Sliders/settings:** Settings slider tracks centered y=134 (Brightness 71%) and y=198
  (Volume 60%), 64 px pitch; scrolling Settings to the disabled block shows USB mode,
  Bluetooth, Wi-Fi as three dim-only two-line rows (title clusters y=115,179,242, pitch
  64; no bright pixels in y=88..316; dim pixels present). Tapping the middle of that
  disabled band is a no-op (screen stays Settings, pixel diff 0).
- **Disabled/unavailable:** fake caps report BT/WiFi/USB/DoP/native DSD unavailable
  (`hui_setting_get` invalid for USB/BT/WiFi). Bluetooth, Wi-Fi and USB Mode screens show
  only COL_DIM text in content rows y=88..152 (0 bright >135 px); taps are no-ops. DSD
  Mode has row 0 active (bright text + blue check icon) and rows 1/2 all-dim; taps on
  DoP/Native DSD leave the setting and screen unchanged. Named `disabled_*` aliases map to
  the expected screen ids.
- **Diagnostics availability/values:**
  - Missing sysfs fixture: battery/mem/cpu flags false; rows 0..3 only dim pixels (0
    bright in y=88..344), visible "unavailable"; FPS/Frames remain enabled because
    `halo_hiby_get_stats`/`hiby_display_stats` are linked and valid (honest available
    flags). Status bar shows `--` + empty battery icon.
  - Full fixture (with Linux 3.10 meminfo without MemAvailable and advancing `/proc/stat`):
    battery 87% / 4020 mV / Charging, USB online / VBUS 5000 mV, mem 28,212/57,242 kB
    (49%), CPU 28%, FPS 4.0 fps (loop 60/s, dirty 4/s), frames/present stats valid, uptime
    1h 02m, clock 2027-01-01 05:31, load 0.42 0.31 0.25. Formatted strings match `87%`,
    `4.02 V`, `27.6 / 55.9 MB`, not `unavailable`; all six visible rows show bright
    enabled text; status bar battery area changes from the unavailable state to `87%` +
    filled icon. Scrolled lower rows (Present, Uptime) render enabled and bright.
    (CPU/FPS are delta measurements: with a static `/proc/stat` fixture CPU correctly
    returns to unavailable; the harness advances the fixture each frame so the screenshot
    and direct read show 28%.)
- **Search interaction:** typing R,A,I,N on the keyboard changes the field (`rain`), GO
  opens a normal-nav (depth 2) results screen identical pixel-for-pixel to catalogue
  `screen_15_Search_Results`; damage mismatch 0.

## 5. Damage and idle results

```text
damage: checks=1659 total_shadow_mismatch=0 total_fb_mismatch=0
all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=4200 static_states=63 static_dirty=0 live_states=7 live_dirty=7 live_presents=16
```

- 1,659 shadow/framebuffer-vs-full-redraw comparisons, **0 mismatched pixels** in both the
  360x480 XRGB shadow and the upright host framebuffer. This includes:
  - 70 states (38 catalogue + 32 named) after settle and after 60 idle frames;
  - all 38 catalogue screens switched sequentially forward and 37 in reverse;
  - every non-home screen (37) tapped back (arrow) to Home, checking Home damage and 20
    idle frames;
  - all 38 x 37 = 1,406 ordered screen show() pairs, each after settling;
  - Search interaction result screen.
- Static idle: 63/63 states/60 frames = 0 dirty bands and 0 presents. Paused Now Playing
  and menu/list/settings/screen states are truly clean. The 7 live states update only from
  documented live sources (playing progress/time, diagnostics 250 ms poll, rescan
  progress); 16 presents total across 7 x 60 frames, as expected.

## 6. UI finding / bug report

1. **Search keyboard uses 2 px side/bottom margins instead of the 16 px design grid
   (low severity, no clipping).** In `app/halo/port/ui/halo_music_ui.cpp`
   `search_layout()` keys are centered at `cx = col * 60.0f + 30.0f` with width 56 px, so
   the 6 columns span x=2..358 and the bottom row reaches y=478 (2 px from the screen
   edge); bright text/GO accent reaches x=357. `UI-DESIGN-PRINCIPLES.md` section 2 asks
   for 16 px side margins (content 328 px wide). All keys are fully visible and inside
   360x480 (outer 2 px border is black), so this is a layout/grid deviation, not a stuck
   or clipped row. Suggested fix for `halo-music-ui-2`: fit 6 keys inside x=16..344 (e.g.
   52 px keys with ~3 px gaps or reduce column pitch) or explicitly document the keyboard
   as a full-bleed exception. Captured in `screen_14_Search.png`, `state_search.png`,
   `state_search_keyboard.png`, `search_typed.png`.
   **Status: fixed after this report** in `halo_music_ui.cpp` (52x54 px keys on the
   16 px grid, x=16..344, bottom y=456); hosttest re-run still PASS (1303 checks,
   0 fails, 0 damage mismatches).

No other UI bugs found: no damage/stale-region mismatches, no clipped/overflowing text
beyond the Search keyboard margin note, no missing headers/arrows, no disabled-row
actionability, no diagnostics flag/value rendering errors, and no transport/row-rhythm
failures.

## 7. Limits / what was not run

- Static host-only harness; nothing was run on the device or in the emulator. The MIPS
  binary was built/linked (`build.sh all` rc=0) but not executed.
- Renders use the fake `hui_*` provider and the host display stub shadow/framebuffer; the
  real kernel framebuffer, panel gamma/contrast at arm's length, audio path and physical
  touch/keys were not tested.
- Diagnostics fixtures are synthetic (87%/4020 mV/Charging, 3.10-style meminfo, advancing
  `/proc/stat`); host timing does not measure real performance or 60 fps.
- PNGs are in the temp directory only (not committed); full log at
  `.../out/run.log` and manifest at `.../out/pngs.txt`.

---

# Round 3 update (halo-hosttest-3) - real covers, EQ centre, sheet, lyrics, diagnostics, progress

Owner: `halo-hosttest-3` (round 3, 2027-01-02). This section supersedes the round-2
counts above. Files owned/written: `app/halo/port/hosttest/hosttest.cpp` and
`app/halo/port/reports/halo-hosttest.md` only. Static/host only: no adb, no device,
no emulator, no flashing, no git commit/push; PopkaStudio read-only; no UI files
modified.

## R3.1 What changed in the harness

- Real RGB565 cover art (`hui_art` 64/240) is now detected as pixels that are neither
  background (`0`) nor `COL_SURF`; old surface-fill scans were replaced.
- List covers (Albums, Playlists) and the 200 px Now Playing cover are checked for
  expected bboxes, 48/200 px geometry, centre art pixel vs dark rounded corners
  (2x2 corner patch max channel <= 48, top-edge inset >= 2 for 64 px / >= 4 for 240 px
  source radius, no square-corner bleed), and cover change on track change.
- Gear adapted to the new hinted font assets and UI round-4 fixes: `COL_TEXT` source is
  `0xFFFFFF` and Halo's neutral-gray paint stores it as `0xFFDF` on host, so exact
  text/knob checks use `0xFFDF` or `bright()`. Sheet geometry now expects the 4-button
  sheet (Shuffle/Repeat/Heart/Lyrics at cx=57,139,221,303, cy=132, labels ymid=174,
  panel x=16..343 y=88..289, volume track y=258) and the header Up Next icon at
  (332,60); the old sheet Queue button is gone.
- Named-state catalogue extended from 32 to 49 (17 round-3 names/aliases), keeping all
  38 catalogue screens: `now_playing_sheet`, `now_playing_cover_tap`, `cover_tap`,
  `now_playing_lyrics`, `lyrics`, `now_playing_lyrics_unavailable`,
  `lyrics_unavailable`, `diagnostics_lower`, `diagnostics_buttons`,
  `diagnostics_led`, `diagnostics_sd`, `diagnostics_buttons_led_sd`,
  `diagnostics_led_active`, `eq_center`, `eq_bands`, `eq_curve`, `album_covers`.
- Touch drags for exact-position tests now hold the final position >60 ms so the
  `HALO_HIBY_TOUCH_LOOKBACK_US=5000` finger lookback sees zero velocity; scroll drags
  keep the original fling behavior.
- New diagnostics fixtures under the temp output dir: empty read-only `gpio-keys` /
  `adc_key` files, writable LP5562 pattern + R/G/B/W brightness files, mounted /
  unmounted / absent SD mounts + block fixture. `set_diag_missing()` now also routes
  input/LED/SD paths to missing temp paths (no host `/sys` or `/dev/input` access).

## R3.2 Exact commands and output (final tree)

### Host harness build (staged default fake provider + Halo + 4 patches)

```text
$ nice -n 10 env HIBY_HOSTTEST_WORK=/private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-hosttest \
    ./app/halo/port/hosttest/build.sh
  patch 0001..0004 (...)
build.sh: compiled 14 sources for host
build.sh: compile-only: .../halo-hosttest/build/host/obj
build.sh: linked .../halo-hosttest
rc=0
```

Only the pre-existing vendor `HALO_INLINE` macro warning. No warnings from
`hosttest/hosttest.cpp`.

### Harness run (38 screens + 49 states + round-3 checks)

```text
$ nice -n 10 /private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-hosttest/halo-hosttest \
    /private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-hosttest/out
setup rc=0
screen_count=38
all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0
states_rendered=87 pngs=104
damage: checks=1693 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=5220 static_states=67 static_dirty=0 live_states=20 live_dirty=16 live_presents=47
frames=45873 checks=1786 fails=0
rc=0
UI-FINDING: sheet-open first tap on transport (180,438) closes the sheet but does not toggle
play/pause (state stayed 3); progress bar is directly draggable, transport needs a second tap
```

All 104 PNGs in `pngs.txt` (87 state captures + 17 extra/fixture captures) decode as
360x480 PNGs (`pngs 104 bad 0`). Temp directory only, not committed.

### Existing full builds (both providers)

```text
$ nice -n 10 ./app/halo/port/build.sh all
build.sh: compiled 14 sources for host
build.sh: linked .../app/halo/build/host/halo_host
build.sh: compiled 14 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
rc=0

$ nice -n 10 env HIBY_CORE=1 ./app/halo/port/build.sh all
build.sh: compiled 13 sources for host
build.sh: linked .../app/halo/build/host/halo_host
build.sh: compiled 13 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
rc=0
```

Both only emit the pre-existing vendor `HALO_INLINE` warning.

## R3.3 Round-3 check results

- **Real rounded covers:** Albums found 6 tiles at x=12..59, y=96..143 + 64*i
  (centres 119,183,247,311,375,439; pitch 64; art_px 2290-2292). Playlists found 4
  tiles same geometry. Every tile passes rounded-corner checks (corner patch dark,
  centre cover non-background, top-edge inset, no square bleed). Now Playing cover
  bbox x=80..279 y=90..289 (200x200, 39,922 art px), below header/back arrow
  (arrow y=48..71), header surface px=0, passes the same rounded check. Track change
  2 -> 3 changed 39,915 cover pixels and kept the 200x200 rounded bbox.
  *Not host-testable:* the NULL-art placeholder fallback (`hui_art` returns NULL) has no
  public test hook and the fake provider always returns nonzero art for valid rows;
  the fallback path remains source-inspected only, not exercised.
- **EQ centre fill:** At 0 dB all 4 visible band rows (2..5) have track_px=310,
  knob x=179 (centre 180), 0 accent pixels left/right, and a visible dim centre tick.
  `eq_curve` top rows +70/+45/+20/0 put knobs at 275/241/207/179 with accent fill only
  right of centre (left=0; visible widths 87/52/18 after the radius-9 knob covers the
  outer ~9 px). Dragging band 0 from +70 to -70 gives value -70, knob x=84, fill only
  left of centre (right=0) and width 87 (= +70 width 87). Dragging to x=180 gives
  value 0, knob 179, 0 fill, centre tick visible.
- **Cover-tap sheet:** panel surface x=16..343 y=88..289 (59,199 surface px); all 4
  buttons have icon ink (361-592 px) and labels (160-243 bright px); volume track at
  y=258 with fill meeting knob (knob 223 vs expected 224, gap 9 px). Title row remains
  uncovered (1,308 bright px below y=290), progress/transport visible (2,584 / 614
  accent px), 0 surface px below y=290. Shuffle toggles 0->1 with icon redraw (419 px);
  repeat cycles 0->1->2; heart toggles favourite 1->0 with icon redraw (592 px);
  volume drag 60->50; Lyrics opens the x=16..343 y=88..407 panel and back returns to
  NP; header Up Next button opens the queue panel pixel-identical to
  `state_now_playing_queue` (diff 0) and back closes it staying on NP; tapping outside
  closes with no track/state/position change; progress drag while sheet-open closes
  the sheet and seeks directly.
- **Lyrics:** 8 rendered line clusters at pitch 32 (y=146..387); current-line accent is
  index 2 at 25 s and index 0 at 0.5 s; panel surface x=16..343 y=88..407, header/
  border clean; back closes panel and stays NP (no surface left). has_lyrics=0 state
  renders 2 dim/text messages (y=223..245, 257..274), 0 accent pixels, no lyric list.
- **Diagnostics round 3:** scrolled bottom shows rows 8/9/10 (Buttons/LED test/SD card)
  at y=288/352/416 with bright enabled text (1,411-1,417 / 1,119 / 1,401 px).
  Mounted SD fixture reads `ok=1 present=1 mounted=1 space=1 err=0`, formats
  `46.4 / 494.3 GB`; input fixtures make keys available (`none down`); LED idle.
  Injected Power press updates the row (`Power`, wake=1, down=0x20), redraws row 8
  (3,047 px changed, accent title 0->352 px). LED row tap starts red (pattern 0,
  R=255, files verified; row active accent=377, 1,952 px diff), second tap steps green
  (R=0 G=255), leaving Diagnostics via back arrow restores pattern 1 and zero channels
  (status active=0 restored=1). Named `diagnostics_led_active` also starts red and
  restores on back. SD absent fixture renders `No card` / dim disabled row (0 bright,
  781 dim px); unmounted renders `Not mounted` / dim disabled (0 bright, 1,049 dim px).
- **Status bar:** Now Playing paused/playing/sheet/lyrics/queue panels have 0 pixels in
  the status song-title area x=28..249 y=4..28, while battery/state area still has 425
  px; Settings with the same track playing still shows the title (540 px).
- **Draggable progress:** paused drag x=100..250 at y=366 seeks to 152,671 ms (expected
  152,671 of 214,000 ms), track and paused state unchanged, accent bar x=17..248
  (expected right ~250). With sheet open, drag x=100..200 closes the sheet and seeks to
  120,049 ms (expected 120,049), no transport/cover action.
- **Damage/idle:** 1,693 shadow/framebuffer-vs-full-redraw comparisons, 0 mismatches;
  all 1,406 screen pairs 0 mismatches; 67/67 static states 60 idle frames 0 dirty; 20
  live states only expected progress/diagnostics/rescan/scan updates.

## R3.4 UI findings for halo-music-ui-3 / ui-4 / opencode

1. **Sheet-open first transport tap only closes the sheet (low severity, behavior/docs
   mismatch).** With the cover sheet open, tapping play/pause at (180,438) closes the
   sheet but leaves playback paused (state 3 -> 3); a second tap is required. The
   progress bar is explicitly special-cased to close-and-scrub directly, and the round-4
   sheet comment says title/artist/progress/transport stay "visible and usable", while
   `np_update()`'s `strip_open` branch routes all non-sheet/non-progress taps to
   `arm_sheet=7` (close only). Suggested fix: either document transport as needing a
   second tap after the sheet, or route `f.y0 >= 396` to `arm_btn` like the progress
   branch. Not changed by this task (UI files owned elsewhere).
2. No other UI bugs found in round 3. The earlier Search keyboard 2 px margin finding
   stays fixed (rechecked in all 38-screen passes).

## R3.5 Limits / not run

- Static host-only; no device, adb, emulator, flashing, audio or panel measurement.
- `HIBY_CORE=1` was compile/link verified only (host + static MIPS); the core adapter
  was not run in the harness (default fake provider renders all states).
- NULL-art placeholder fallback is source-inspected only (no injectable NULL from the
  fake provider / test hooks).
- Host LED fixture files are opened without truncation by the diagnostics writer (like
  sysfs); the harness reads the first line/value of the fixture file as the current
  value.
- PNG captures: 104 files in the temp output dir (87 state captures + 17 extras:
  `settings_scrolled`, `search_typed`, `diag_unavailable`, `diag_fixture`,
  `diag_fixture_scrolled`, `cover_sheet`, `lyrics_panel`, `lyrics_unavailable`,
  `eq_center`, `eq_curve_top`, `eq_curve_negative`, `diag_round3_bottom`,
  `diag_round3_buttons`, `diag_round3_led_active`, `diag_round3_led_state`,
  `diag_sd_absent`, `diag_sd_unmounted`).

---

# Round 5 update (halo-hosttest-round5) - delayed answers, toast, Settings power, empty/scan, large library

Owner: `halo-hosttest-round5` (round 5, claude #591). Date: 2027-01-02. This section
supersedes the counts above. Files owned/written: `app/halo/port/hosttest/hosttest.cpp` and
`app/halo/port/reports/halo-hosttest.md` only. Static/host only: no adb, no device, no
emulator, no flashing, no git commit/push; no UI/data/core/build files modified. No new
unit tests for state logic (#509); all additions are render/integration/geometry checks.

## R5.1 What changed in the harness

- Named-state table extended 49 -> 60 (existing 49 kept, 11 round-5 names added):
  `settings_end`, `settings_confirm_off`, `settings_confirm_restart`, `toast_notice`,
  `toast_error`, `toast_long`, `empty_library`, `library_loading`, `large_library`,
  `large_albums`, `scanning`. All aliases are checked separately:
  `toast`, `settings_switch_off_confirm`, `confirm_power_off`, `settings_restart_confirm`,
  `confirm_reboot`, `loading_library`, `large_songs`, `scanning_library`, `scanning_empty`.
- New round-5 states that need data configuration are configured with the `halo-data-round5`
  fake controls before the state hook and restored to defaults afterwards (`empty_library`:
  0 songs; `large_library`/`large_albums`: 400 albums/5000 songs; `scanning`: 0 songs + held
  scan status 12 files / 3 tracks / 1 failed / `/mnt/sd_0/Music`). `library_loading` uses a
  custom flow: open Songs settled with delay 0, then rebuild (HUI_EV_LIBRARY) with delay 20
  so the loading frame is captured on a settled screen, then filled at frame 20.
- Delayed answers use `hui_fake_set_delay_frames()` and the real frame loop (`frame_once()`),
  deterministic per frame, never wall-clock sleeps.
- Toast states are treated as live (3 s auto-dismiss); `library_loading` does a custom
  loading -> filled check with 60 idle frames on the filled state so idle accounting stays
  exact.
- All existing 38 catalogue screens, 49 old states, covers/EQ/sheet/lyrics/diag/geometry/
  damage/all-pairs/idle checks remain unchanged and passing.

## R5.2 Exact commands and output (final tree)

### Host harness build (local, nice -n 10)

```text
$ nice -n 10 env HIBY_HOSTTEST_WORK=/private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-hosttest-r5 \
    ./app/halo/port/hosttest/build.sh
  patch 0001..0004 applied (.../stage/host)
  .../halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined (pre-existing vendor warning)
build.sh: compiled 14 sources for host
build.sh: compile-only: .../halo-hosttest-r5/build/host/obj
build.sh: linked .../halo-hosttest-r5/halo-hosttest
rc=0
```

No warnings from `hosttest/hosttest.cpp`.

### Harness run (38 screens + 60 states + round-5 checks)

```text
$ nice -n 10 .../halo-hosttest-r5/halo-hosttest .../halo-hosttest-r5/out
setup rc=0
screen_count=38
all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0
// round5 logs:
// toast notice event toast: present=1 bbox x=16..343 y=412..471 surface_px=17762 bright=1519
// toast notice event visible frames=180
// toast error fallback toast: present=1 bbox x=16..343 y=412..471 surface_px=18530 bright=854
// toast queue first toast: present=1 bbox x=16..343 y=412..471 surface_px=18677 bright=724
// toast queue first->second change_at=178 overlapped=0
// toast queue second toast: present=1 bbox x=16..343 y=412..471 surface_px=17762 bright=1519
// toast queue second visible frames=180
// toast long toast: present=1 bbox x=16..343 y=412..471 surface_px=16583 bright=2510
// settings_end rows: switch_off bright=1004 restart bright=765
// settings confirm off card x=24..335 y=136..335 px=45677
// settings confirm off: accent_px=6376 cancel_bg=6657 card_bright=9249
// settings off error: card_px=44430 accent=0 errline=6720 diff=10195
// settings off error row: switch_off bright=0 ink=1431 restart bright=765
// settings restart error: accent=0 errline=6720 card_px=44765
// scanning progress update diff=1569
// scanning auto done diff vs empty=0
// large songs rows: first='A00 Song 0000' id=1 last='Z99 Song 2599' id=2600
// large albums row0 'A00 Album 000' id=1001 art=1001
// large songs: art_requests=0 visible_bright_rows=6/6
// large albums top: art_requests=7 (expected 7 visible rows)
// large albums slow 1-row scroll: +1 requests (total 8)
// large albums rail tail: +7 requests (total 15, 400 albums)
// large albums placeholder: tile art_px=344 surface=1940 pending=1
// large albums cover ready: tile art_px=2292 pending=0 diff_vs_top=0
// delay np {1,2,5,12,20} placeholder: art_px=1816 surface_px=38092 bbox=80..279,90..289
// delayed Home status title: load=0 ready=656 base=570
// delay lyrics {1,2,5,12,20}: lines=8 accent_line=2
// art unavailable NP: art_px=1816 surface_px=38092
// delayed queue screen: bright rows px=7732
UI-FINDING: sheet-open first tap on transport (180,438) closes the sheet but does not toggle
play/pause (state stayed 3); progress bar is directly draggable, transport needs a second tap
states_rendered=98 pngs=168
damage: checks=1749 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=5880 static_states=75 static_dirty=0 live_states=23 live_dirty=16 live_presents=47
frames=50130 checks=2498 fails=0
rc=0
```

No `failures:` block.

### PNG validation

```text
$ python3 <inline IHDR decoder over .../halo-hosttest-r5/out/*.png>
pngs=168 bad=0
```

All 168 files decode as 360x480 8-bit RGB PNGs (98 state captures + 70 extra/fixture/
round-5 captures), all listed in `out/pngs.txt` (168 lines). Temp output only, not committed.

### Required full builds (Hyperion via third_party/remote/run, nice -n 10)

```text
$ nice -n 10 third_party/remote/run nice -n 10 env \
    HIBY_BUILD_DIR=/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-hosttest-r5-default \
    sh app/halo/port/build.sh all
  patch 0001..0004 applied
  .../halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined (pre-existing vendor warning)
build.sh: compiled 14 sources for host
build.sh: linked .../hibybuild-hosttest-r5-default/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
  ... same pre-existing HALO_INLINE warning
build.sh: compiled 14 sources for mips
build.sh: linked .../hibybuild-hosttest-r5-default/mips/hibyui
rc=0

$ nice -n 10 third_party/remote/run nice -n 10 env HIBY_CORE=1 \
    CORE_OUT=/private/tmp/claude-501/s/856056528683/scratchpad/claude/corewf/claude-hyp \
    HIBY_BUILD_DIR=/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-hosttest-r5-core \
    sh app/halo/port/build.sh all
  patch 0001..0004 applied
  ... same pre-existing HALO_INLINE warning
build.sh: compiled 13 sources for host
build.sh: linked .../hibybuild-hosttest-r5-core/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
  ... same pre-existing HALO_INLINE warning
build.sh: compiled 13 sources for mips
build.sh: linked .../hibybuild-hosttest-r5-core/mips/hibyui
rc=0
```

Both builds used only the pre-existing vendor `HALO_INLINE` warning. The `HIBY_CORE=1`
build links the core adapter against the existing working `claude-hyp` core library; the
harness itself still runs the fake provider (the fake controls are compile-safe no-ops in
the core adapter, so the delayed/large/empty tests are fake-provider integration checks).

## R5.3 Round-5 check results

### Delayed answers 1..20 frames

- **All 13 list screens** (`Artists`, `Albums`, `Album Artists`, `Songs`, `Genres`, `Folders`,
  `Folder`, `Folder Songs`, `Playlists`, `Playlist Songs`, `Favourites`, `Recently Played`,
  `Search Results`): HUI_EV_LIBRARY reopen with delay 12 shows the `Loading...` title (no
  rows, width matches `Loading...` not `No songs`), stays loading on frames 1..11, and fills
  on frame 12. Filled screen is pixel-identical to the immediate-answer reference
  (`diff=0`) for every screen; damage full-redraw mismatch 0. Loading/filled PNG pairs saved
  as `delay_list_<name>_loading.png` / `_filled.png` (26 files). `Albums`/`Playlists` covers
  come from the existing 10-slot UI cache when already viewed; the delayed placeholder ->
  `HUI_EV_ART` path is checked separately below with new/evicted art ids.
- **Full deterministic range 1..20 on Songs**: for every N in 1..20, `Loading...` on the
  reopen frame, no rows on frames 1..N-1, rows exactly on frame N, filled list pixel-identical
  to the immediate reference (`diff=0`). PNG samples `delay_range_songs_01_*` and
  `delay_range_songs_20_*`.
- **Track info + Now Playing cover delays {1,2,5,12,20}**: `hui_get_track(new_id)` returns
  `HUI_ERR_BUSY` with zeroed struct for frames < N, `HUI_OK` on frame N; NP shows `Loading...`
  / `Opening track` before N; from frame N through 2N-1 the 200x200 cover area is the
  placeholder (`surface_px=38092`, `art_px=1816` note mark, `hui_art_pending(art,240)==1`);
  on frame 2N `HUI_EV_ART` redraws the full rounded cover (`art_px>10000`, 200x200), pending
  0, damage 0. PNGs `delay_np_loading`, `delay_np_placeholder`, `delay_np_cover_ready`.
- **Home status bar late track info** (delay 12): old title is cleared while `HUI_EV_TRACK`
  track info is busy (`0` ink px), remains empty through frame 11, and the new title appears
  on frame 12 (`656` ink px; old title was 570). PNGs `delay_home_trackinfo_loading/ready`.
- **Queue screen under delay 12**: rows come from the immediate queue and render normally
  (`7732` bright px in content), damage 0, no stuck `Loading...`. PNG `delay_queue_ready`.
- **Lyrics delays {1,2,5,12,20}**: activation frame shows 8-line lyrics panel with
  `Loading lyrics...` text width match and 0 accent lyric lines; after exactly N frames the
  8 lines (pitch 32) fill with current line accent index 2; pixel-identical to the immediate
  reference (`diff=0`); damage 0. PNGs `delay_lyrics_loading/ready`.
- **Art unavailable fallback**: with `hui_fake_set_art_unavailable(1)` on a new art id, Now
  Playing keeps the placeholder tile (`surface_px=38092`, `art_px=1816`), 30 idle frames have
  0 dirty bands/presents; restoring art produces the cover and damage 0.
- **No stuck `No songs` / missed redraw**: every loading-text width check includes a guard
  that the title is wider than `No songs` + 20 px; every filled snapshot matches the
  immediate reference pixel-for-pixel; every fill/art event has a 0/0 damage check.

### Event toast (`PLAY_ERROR` / `NOTICE`)

- **Event path `HUI_EV_NOTICE`** via `hui_playlist_export(5001)`: one bottom panel bbox
  x=16..343 y=412..471 (surface 17,762 px, bright text 1,519 px), no changed pixels outside
  the bottom band, visible for 180 frames (~3 s at 60 Hz), then auto-dismisses and restores
  Home pixel-identically; damage 0.
- **Empty-text `HUI_EV_PLAY_ERROR` fallback** via named state `toast_error` (calls the same
  `toast_push_event(HUI_EV_PLAY_ERROR, "", HUI_ERR_CORRUPT)` helper): panel renders the
  fallback text `Can't play this file (-4)` (ink left x~33, width 190 vs expected 193), auto-
  dismisses and restores Home. (The fake provider has no public API to inject a raw
  `HUI_EV_PLAY_ERROR` event into its queue; this is the UI test-hook mirror of that path.)
- **Queue behavior / never two at once**: `toast_notice` ("Playlist exported") active; a
  second event (`hui_playlist_export`) is queued behind it; the visible toast is unchanged
  until frame 178, then the second message replaces it (no overlap, still one panel), stays
  180 frames, then restores Home. Long notice wraps inside x~32..328, y412..471 without
  clipping. Named states `toast_notice`, `toast_error`, `toast_long` are also rendered in the
  state table (`state_toast_*.png`).

### Settings end: Switch off / Restart + confirm sheet

- `settings_end` renders `Switch off` (row 22, y=352..415) and `Restart` (row 23,
  y=416..479) with bright text (1,004 / 765 px) and the existing rows unchanged.
- Confirm sheet `settings_confirm_off`: card surface bbox x=24..335 y=136..335 (45,677 px),
  Confirm accent 6,376 px, Cancel press surface 6,657 px, card text 9,249 bright px. The
  `settings_confirm_restart` named state renders the same card geometry/size.
- With default `HUI_ERR_UNSUPP`: Cancel closes the sheet locally with no API call and returns
  pixel-identically to `settings_end`; outside tap `(180,400)` leaves the sheet pixel-
  identical (no action); back arrow cancels back to `settings_end` pixel-identically.
- With `hui_fake_set_power_result(HUI_OK)`: Confirm on Switch off closes the sheet and
  returns to `settings_end` (base diff 0); Restart row opens its sheet and Confirm also closes
  to base diff 0.
- With `HUI_ERR_UNSUPP` / `HUI_ERR_IO`: Confirm keeps the sheet open, removes the Confirm
  accent (0 px), shows the error line (6,720 ink px) and re-draws (>10k px changed); Cancel
  closes and marks only that row dim `Unavailable` (bright 0, ink 1,431 px; other row remains
  bright); tapping the unavailable row does not reopen the sheet; leaving and re-entering
  Settings resets the error state (pixel-identical to base). PNGs
  `settings_confirm_restart.png`, `settings_error_switch_off.png`,
  `settings_error_restart.png`.

### Empty library and scanning

- Empty library (0 songs, Songs screen): title `Library is empty` and sub
  `Insert a card or start a scan` match expected widths/centres; no bright content above the
  title; title width is > `No songs` width + 20 px; damage 0. PNG `empty_library.png`.
- Empty library with delayed reopen (delay 12): `Loading...` on the reopen frame, still
  loading at frame 11, `Library is empty` exactly at frame 12, pixel-identical to empty
  reference; damage 0. PNG `empty_library_loading.png`.
- Held scan status (0 songs, running=1, 12 files / 3 tracks / 1 failed / `/mnt/sd_0/Music`):
  `Scanning...` title, progress and folder lines match expected widths/centres; no rows or
  surface box above; live update to `120 files, 40 tracks` changes 1,569 px; damage 0.
  Completion clears back to `Library is empty` pixel-identically. PNGs
  `scanning_held_progress.png`, `scanning_held_progress2.png`.
- Auto scan on empty library with delay 5: `Scanning...` on the first frame, then scan
  completion + `HUI_EV_LIBRARY` reopen settles to `Library is empty` (empty ref diff 0),
  damage 0. PNG `scanning_auto_start.png`.

### Large library (5000 songs / 400 albums)

- Data API: Songs count 5000, row0 `A00 Song 0000` id 1, row4999 `Z99 Song 2599` id 2600;
  Albums count 400, row0 `A00 Album 000` id 1001 art 1001.
- 5000-song Songs screen: 6/6 visible row bands have bright text; `hui_fake_art_requests()`
  is 0 on top, 0 after drag scroll, 0 after letter-rail jump to tail; damage 0. PNG
  `large_songs_top.png`.
- 400-album Albums screen (after evicting the 10-slot UI thumbnail cache so the top view
  really asks the provider): initial visible-only cover requests = **7**; slow one-row drag =
  **+1** (total 8); letter-rail jump to tail = **+7** (total 15, not 400; rows that left the
  screen are not requested); 6 visible cover tiles render; 30 idle frames clean with stats
  unchanged; damage 0. PNGs `large_albums_top.png`, `large_albums_tail.png`.
- Delayed covers after evicting top ids (delay 12, HUI_EV_LIBRARY reopen): `Loading...` ->
  rows with placeholder tile (`art_px=344`, `surface=1940`, `hui_art_pending(top_art,64)==1`)
  -> after `HUI_EV_ART` full cover (`art_px=2292`, pending 0), pixel-identical to the top
  reference (`diff_vs_top=0`), damage 0. PNGs `large_cover_loading.png`,
  `large_cover_placeholder.png`, `large_cover_ready.png`.

### Regression results

- 38 catalogue screens + 60 named states rendered (`states_rendered=98`), all outer-border,
  margin, header/arrow/title and non-blank checks pass; 168 PNGs valid 360x480.
- Damage full-redraw comparisons: **1,749 checks, 0 shadow / 0 fb mismatches**; all 1,406
  ordered screen pairs: 0/0 mismatches.
- Idle: 75/75 static states 0 dirty bands / 0 presents over 60 frames; 23 live states update
  only from known live sources (playing progress/time, diagnostics poll, rescan, toasts),
  16 dirty states / 47 presents. `library_loading` idle check runs on its filled state.
- Existing round-3 UI finding (sheet-open first transport tap only closes the sheet) is
  still observed and logged exactly as before; Search keyboard margin fix stays fixed. No
  new round-5 UI bugs were found.

## R5.4 Limits / not run

- Static host-only; no device, adb, emulator, flashing, audio or panel measurement.
- `HIBY_CORE=1` was compile/link verified only (host + static MIPS); the harness runs the
  fake provider, where `hui_fake_*` controls are real. Core adapter no-ops them.
- `HUI_EV_PLAY_ERROR` raw event injection is not exposed by the fake provider; the event
  shape is covered by the UI named state `toast_error` calling the same helper, while
  `HUI_EV_NOTICE` is exercised through `hui_playlist_export()`'s queued event.
- The UI's 10-slot 64 px art cache intentionally serves previously viewed covers without a
  provider call; delayed placeholder/`HUI_EV_ART` behavior was therefore checked with new
  art ids (new albums/tracks and evicted cache). This is expected UI caching, not a missing
  event.
- PNGs are in the temp output directory only (not committed). Full log:
  `.../halo-hosttest-r5/out/run.log`, manifest `.../out/pngs.txt`.

---

## R6. Motion tests, every-frame checks, mutation and draw cost (#620)

Owner: `halo-motion-hosttest`. Date: 2027-01-02. Tested tree: main `f90bd95` plus
`halo-motion-ui-audit`'s working-tree UI motion changes in `app/halo/port/ui/` (uncommitted
at test time; `halo_music_ui.cpp` / `halo_music_ui.h` / `halo_ui_data_core.cpp`). Only
`app/halo/port/hosttest/hosttest.cpp`, new `app/halo/port/hosttest/mutation_check.sh` and
this report were written by this role. No UI/data/core/vendor/claude files were edited by
this role; no git commit/push; static host-only (no device, adb, emulator, flashing).

### R6.1 Harness model

- **100 Hz finger, 60 Hz frames, every frame inspected.** Logical touch samples are
  injected with `halo_input_inject_touch_logical()` at 10 ms spacing (down/stationary/
  release timestamps on the frame wall clock); frames are driven with
  `halo_input_set_now_us(g_now_us)` + `halo_hiby_frame_at(g_now_us)` at the existing
  16,667 us cadence. All samples due at a frame time are injected before that frame, so the
  real input ring, `hf_finger_t = now - HALO_HIBY_TOUCH_LOOKBACK_US (5000)`, and Halo's
  finger interpolation (`halo_ui.cpp`) are exercised. No sleeps and no synthetic busy loops.
- **Black-box pixel trackers (primary), UI live hooks (cross-check).** Home page offset is
  measured from rendered pixels: a full-visible home icon is tracked by its 4-colour dither
  palette run on row `cy+30` (glyph/label-free chord), giving integer page dx; title ink in
  y40..84 is compared against the three rest-reference bright masks shifted by each page's
  dx (catches fixed/swap titles and missing pages). List offset is tracked by exact
  per-row pixel hashes across x16..315 (scrollbar/rail excluded), accumulating integer dy.
  `halo_nav` is measured by the red Music-icon centroid (lower home) and the leftmost child
  ink column (upper screen). Seek/volume/Settings knobs are measured from exact white
  (`col_text`) pixel extents; cover-sheet open uses the surface panel top edge and the
  volume knob y. The UI audit's hooks (`halo_music_ui_test_pager_offset/pager_x`,
  `list_scroll/fling_v/flinging`, `scrub_ms/progress_x`, `volume_x/frac`, `sheet_amount`,
  `slider_frac/row`) are used only as cross-checks/log values, so layout ignoring scroll/
  pager state still fails the pixel trackers.
- **Lookback + touch slop.** Content position is compared with the frame's interpolated
  finger position (already at `now - 5000 us`), tolerance 1.5 px. Halo's intentional
  ~10 px drag threshold is explicit: home-from-rest maps touch-down `x0` so the first active
  drag frame catches up the slop (that frame is exempt from the per-frame step check;
  every following active frame is checked); list maps `drag_start` anchor so the drag-start
  frame does not move then follows finger delta; re-grab tests check the drag-start frame
  separately.
- **Per-frame checks (aggregated, with counts in failure text):** content vs finger max
  error; missing position frames; direction reversals / tracker disagreement / overshoot;
  frames with no content motion while the finger moved; per-frame step larger than finger
  speed allows; hold drift; title-mask mismatch/unexplained bright ink; both pages visible
  at half-slide (both pages' full icons on screen near off=0.500 and both titles present
  together during the slide); list touch-down/drag-start/no-move-after-settle; fling
  trajectory against the analytic `v*dt`, `exp(-3.2 dt)` decay; nav dx against the Material
  standard ease + whole-pixel offset model; sheet open panel/knob against the 180 ms /
  24 px smoothstep model; slider knobs against the continuous finger x; final rest frame
  pixel-identical to the rest reference in y>=36 (status-bar clock excluded); and a
  settled damage full-redraw check after each motion (22 motion damage checks, 0 mismatch).

### R6.2 Exact commands and outputs

#### Hosttest build (final tree, Hyperion via remote/run, nice -n 10)

```text
$ nice -n 10 third_party/remote/run nice -n 10 env \
    HIBY_HOSTTEST_WORK=/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-motion-final \
    sh app/halo/port/hosttest/build.sh
  patch 0001..0004 applied (.../hibybuild-motion-final/build/stage/host)
  .../halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined (pre-existing vendor warning)
build.sh: compiled 14 sources for host
build.sh: compile-only: .../hibybuild-motion-final/build/host/obj
build.sh: linked .../hibybuild-motion-final/halo-hosttest
rc=0
```

No warnings from `hosttest/hosttest.cpp` or `png.h`.

#### Hosttest run (final tree)

```text
$ nice -n 10 third_party/remote/run nice -n 10 env \
    HIBY_HOSTTEST_WORK=/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-motion-final \
    sh -c '.../halo-hosttest .../out > .../run.log 2>&1; rc=$?; echo rc=$rc; tail ...'
rc=0

states_rendered=98 pngs=168
damage: checks=1771 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=5880 static_states=75 static_dirty=0 live_states=23 live_dirty=16 live_presents=47
frames=51574 checks=2755 fails=0
```

All previous 2,498 checks/screens/states still pass (total checks 2,755 = 2,498 existing
+ 257 round-6 checks; 22 extra damage full-redraw checks -> 1,771; 168 PNGs unchanged).
`run.log` is `.../hibybuild-motion-final/run.log`; out is `.../hibybuild-motion-final/out`.

#### PNG validation

```text
$ python3 <IHDR validation over .../hibybuild-motion-final/out/*.png and pngs.txt>
pngs 168 bad 0 dims {(360, 480)}
manifest 168 lines
```

#### Required full builds (final tree, Hyperion via remote/run, nice -n 10)

```text
$ nice -n 10 third_party/remote/run nice -n 10 env \
    HIBY_BUILD_DIR=.../hibybuild-motion-final-default sh app/halo/port/build.sh all
  patch 0001..0004 applied
  .../halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined (pre-existing vendor warning)
build.sh: compiled 14 sources for host
build.sh: linked .../hibybuild-motion-final-default/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 14 sources for mips
build.sh: linked .../hibybuild-motion-final-default/mips/hibyui
rc=0

$ nice -n 10 third_party/remote/run nice -n 10 env HIBY_CORE=1 \
    CORE_OUT=.../corewf/claude-hyp HIBY_BUILD_DIR=.../hibybuild-motion-final-core \
    sh app/halo/port/build.sh all
  patch 0001..0004 applied
  ... same pre-existing HALO_INLINE warning
build.sh: compiled 13 sources for host
build.sh: linked .../hibybuild-motion-final-core/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 13 sources for mips
build.sh: linked .../hibybuild-motion-final-core/mips/hibyui
rc=0
```

Both builds used only the pre-existing vendor `HALO_INLINE` warning.

#### Mutation check (old home_layout swap-in-place line, private temp copy, not repo UI)

`mutation_check.sh` copies `app/halo` to a private temp dir, replaces in that copy:

```c
- const float dx = floorf(halo_pager_x(s.pager, p) + 0.5f);  // whole pixels: text stays sharp while it slides
+ const float dx = floorf((float)p - s.pager.off.x) * (float)HALO_W;  // MUTATION: old swap-in-place
```

then builds and runs the full hosttest. Exact command and result:

```text
$ nice -n 10 third_party/remote/run nice -n 10 env \
    HIBY_HOSTTEST_WORK=/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-motion-mutation/work \
    sh app/halo/port/hosttest/mutation_check.sh /tmp/halo-motion-mutation-hosttest
  build: patch 0001..0004, compiled 14 sources, linked .../work/halo-hosttest (rc=0 build)
mutation_rc=1
FAIL: motion home_slow_0to1: content-vs-finger max err 349.00 px (expected <=1.5 px)
FAIL: motion home_slow_0to1: 47 frames without content motion while finger moved
FAIL: motion home_slow_0to1: both pages not visible halfway (frames=0 mid_off=1.000 icons=0)
FAIL: motion home_slow_1to0: content-vs-finger max err 200.20 px (expected <=1.5 px)
FAIL: motion home_flick_0to1: content-vs-finger max err 342.50 px (expected <=1.5 px)
...
frames=51579 checks=2755 fails=37
```

Mutation failure count: **37 failures** (all new fire on the home motion scenarios;
existing static/rendered/PNG/damage checks still pass at rest, which is why round-5 missed
it). The fixed tree has the same 2,755 checks with **0 failures** (`mutation_rc=1` vs
`rc=0`).

### R6.3 Motion scenario results (final tree)

```text
home_slow_0to1   frames=75 active=54 slop=3 target=1 max_err=0.50px max_step=5.0 max_post=43.0
                 both_icon_frames=23 mid_off=0.500 mid_both=1 both_title_frames=16 title_pages=2 final_diff=0
home_slow_1to0   frames=75 active=54 slop=3 target=0 max_err=0.50px max_step=5.0 max_post=43.0
                 both_icon_frames=23 mid_off=0.500 mid_both=1 both_title_frames=2 title_pages=2 final_diff=0
home_flick_0to1  frames=26 active=8 slop=1 target=1 max_err=0.50px max_step=25.0 max_post=44.0 mid_off=0.467 final_diff=0
home_flick_1to0  frames=26 active=8 slop=1 target=0 max_err=0.50px max_step=25.0 max_post=44.0 mid_off=0.533 final_diff=0
home_release20_0 frames=45 active=25 slop=4 target=0 max_err=0.33px max_step=4.0 max_post=20.0 final_diff=0
home_release20_1 frames=45 active=25 slop=4 target=1 max_err=0.33px max_step=4.0 max_post=20.0 final_diff=0
home_release50_0 frames=61 active=40 slop=3 target=1 max_err=0.50px max_step=5.0 max_post=48.0 mid_both=1 final_diff=0
home_release50_1 frames=61 active=40 slop=3 target=0 max_err=0.50px max_step=5.0 max_post=48.0 mid_both=1 final_diff=0
home_rubber_first frames=33 active=16 slop=2 target=0 max_err=0.32px max_step=4.0 max_post=9.0 final_diff=0
home_rubber_last frames=33 active=16 slop=2 target=2 max_err=0.32px max_step=4.0 max_post=9.0 final_diff=0
home_regrab      frames=70 releases=2 dragstart_jump=0.0px max_frame_jump=48.0px pixel_err=0.50px follow_err=0.52px
list_drag        frames=55 active=45 max_err=0.50px max_fling_err=0.00px zero=0 nonmono=0 step_excess=0
                 track_bad=0 hook_bad=0 touch_jump=0 dragstart_jump=0 post_move=0
list_fling       frames=109 active=8 max_err=0.50px max_fling_err=1.00px zero=0 nonmono=0 step_excess=0
                 track_bad=0 hook_bad=0 touch_jump=0 dragstart_jump=0 post_move=0
list_regrab      frames=49 active=25 max_err=0.91px max_fling_err=0.83px zero=0 nonmono=0 step_excess=0
                 track_bad=0 hook_bad=0 touch_jump=0 dragstart_jump=0 post_move=0
nav_push         frames=18 damage_frames=17 missing_motion=0 max_upper_err=1.00 max_lower_err=0.00 final_diff=0
nav_pop          frames=17 damage_frames=14 missing_motion=0 max_upper_err=0.00 max_lower_err=0.00 final_diff=0
nav_back_drag    frames=33 damage_frames=24 missing_motion=0 max_upper_err=0.00 max_lower_err=1.00 final_diff=0
sheet_open       frames=19 anim_frames=15 max_top_err=0.69 max_knob_err=0.81 bad_top=0 bad_knob=0
sheet_control    frames=11 press_px=0->1637 shuffle=0->1
sheet_volume     frames=34 active=27 max_err=1.00 max_hook_err=1.00 vol=89 final_knob=299
seek_drag        frames=32 active=27 max_err=1.00 max_hook_err=1.00 pos=172244 exp=172244
settings_volume  frames=30 active=25 max_err=1.00 max_hook_err=0.00 vol=81 final_knob=281
```

Notes:
- Home both-pages mix at half-slide: both pages' full icons are present at off 0.500
  (`mid_both=1`, 16-23 frames with both full icons for slow/release50; both page titles
  are matched simultaneously for 2-16 frames during the slide). Flick/release20 are
  shorter/partial slights so no half-slide mix assertion was required, but their title
  masks and rest pages still matched (`title_bad=0`, `final_diff=0`). Rubber drags are
  monotonic, match the rubber formula (max 0.32 px error), and spring back one way.
- List: touch-down/drag-start frames are pixel-static, drag follows finger within 0.50 px
  (re-grab 0.91 px), fling matches analytic decay within 1.00 px, re-grab during fling
  stops with 0 jump and then follows the new drag; final scroll stable.
- Nav: push open (0.30 s) and pop (0.26 s) match the shared-axis ease model within 1 px
  and settle to the exact rest frame. A time-based ease frame may have expected dx step up
  to ~19 px (whole-pixel `floor(30*a+0.5)`), so the time-based step bound is 22 px; a tail
  frame whose alpha change is below visual quantization (`<2/128`) is exempt from the
  damage-must-change-every-frame check. Edge-back drag follows the finger through the
  same model (max 1 px) and closes to home rest.
- Sheet open: panel top and volume knob y follow the 180 ms / 24 px smoothstep slide
  (max 0.69 / 0.81 px error, monotonic, every animating frame damaged); control press
  shows the COL_PRESS circle (1637 px) and release toggles shuffle; volume drag knob
  matches finger and hook within 1.0 px, value 89%, final knob 299 (expected 68+0.89*260
  = 299.4).
- Seek drag knob matches finger/hook within 1.0 px, continuous, monotonic; release seeks
  exactly to expected 172244 ms. Settings volume slider knob matches within 1.0 px
  (continuous, hook frac 0 error); final volume 81%, final knob 281. Both volume tests
  temporarily set `HUI_SET_VOLUME_MAX=100` to exercise the full 0..100 track; see findings.

### R6.4 Draw cost per frame (damaged pixels, sorted largest first)

Definitions: `changed` = exact RGB565 pixels that changed in the host framebuffer between
consecutive frames (fb diff); `band` = `HaloHibyStats.pixels` delta = pixels drawn into
band buffers and handed to the display shadow (damage span area, including unchanged
pixels inside spans; render + copy work proxy). Median is over non-zero-damage frames
inside each motion; `zero` counts frames in the scenario with no damage (slop/hold/idle).
Full screen = 172,800 px.

```text
motion               frames active   zero  med_chg  max_chg  med_band  max_band
home_regrab              70     54     16    18620    67915     86864    143008
home_release50_0         61     49     12    18622    67915     86880    143008
home_release50_1         61     49     12    18123    67580     89536    142944
sheet_open               19     11      8     9346    66464     74816     74816
home_flick_0to1          26     19      7    47703    64856    113856    128096
home_flick_1to0          26     19      7    45986    64571    113600    127456
home_slow_0to1           75     61     14    17133    64325     86272    126016
home_slow_1to0           75     61     14    15706    64009     89248    125312
nav_push                 18     18      0    12537    57357     85504    172800
nav_back_drag            33     24      9    34283    53881     85376    172800
nav_pop                  17     14      3    48504    52281     87552    172800
home_release20_0         45     29     16    15559    41344     84832    112736
home_release20_1         45     29     16    14146    39285     86080    113152
home_rubber_last         33     19     14    15159    28909     83648     88160
home_rubber_first        33     19     14    15363    28683     83872     88672
list_regrab              49     32     17    19089    22228     69376    101472
list_fling              109     86     23    12435    22095     63568    101472
list_drag                55     42     13    14187    22095     66080    100480
seek_drag                32     27      5      945     2374     13120     19136
sheet_control            11      2      9     1978     2188     44928     44928
sheet_volume             34     26      8      435      957      7936     10432
settings_volume          30     23      7      437      548      6592      8128
```

Relation to the tight budget (full page slide render 7 ms + copy 7 ms = 14 ms of 16.7 ms;
**inferred/illustrative linear scaling from the stated full-page figures, NOT measured on
the device**):
- Home slide/flick/release worst band 143,008 px = 82.8% full screen (~5.8 ms render +
  5.8 ms copy inferred); classic slow drag worst band 126,016 px = 72.9% (~5.1 + 5.1 ms);
  median active band ~86-89k px = 50-52% (~3.6 + 3.6 ms). Worst changed pixels 67,915 =
  39.3% full screen (median active changed 15.7-47.7k = 9-28%). All home slide frames
  stay below full-screen band area; the tight 14 ms budget is why span-area reduction
  still matters for the ~50% median band cost.
- Nav push/pop/edge-back worst band is full screen 172,800 (100%, ~14 ms inferred) from
  the transition's `halo_damage_all` / full-frame redraw frames; median band ~85-88k
  (49-51%). Changed max 52-57k (30-33%).
- List drag/fling/regrab: worst band 101,472 px = 58.7% (~4.1 + 4.1 ms inferred), median
  band 63.6-69.4k = 37-40%; worst changed 22,095 px = 12.8% (median 12.4-14.2k = 7-8%).
- Sheet open: worst changed 66,464 px = 38.5% full screen, band 74,816 = 43.3% (~3.0 +
  3.0 ms inferred), median band 74,816 (all active frames are the sliding panel).
- Seek: worst changed 2,374 px = 1.4%, band 19,136 = 11.1% (~0.8 + 0.8 ms inferred);
  median band 13,120 = 7.6%.
- Sheet volume / Settings volume: worst changed 957 / 548 px (0.55% / 0.32%), band 10,432
  / 8,128 px (6.0% / 4.7%, ~0.4 ms / ~0.3 ms inferred); median band 7,936 / 6,592.
- Sheet control press: worst changed 2,188 px (1.3%), band 44,928 px (26%) for the
  pressed-circle/toggle frame.

### R6.5 UI motion bugs found and reported (UI owned by halo-motion-ui-audit)

1. **Stale home page-dot edge pixels after a page slide (fixed in UI).** Home dots used
   continuous `r = 3.2 + 1.3*near`; `halo_item_commit` hashes r at 1/16 px while
   `halo_circle` draws the exact float. The last sub-1/16 px radius change was skipped as
   no-damage, leaving 12 px (20 px with rubber) of stale antialias at dot edges: after
   settle the damage full-redraw check showed shadow/fb mismatch 12/20 and final rest
   differed from the reference at y457..463. Reported to audit; fixed by q16-quantizing dot
   radius and animated geometry; final tests now show `final_diff=0` and damage 0 mismatch.
2. **Volume slider cap snap at default Max volume 70 (reported, fixed in UI).** Sheet
   volume dragged past 70% and Settings volume row dragged past 70% showed the knob
   following the finger past the achievable cap (value stayed 70%) and then snapping back
   ~50 px (sheet: 300->250 in one frame because `np_vol_show` step dt/0.08=0.208 >= 0.192)
   / ~35 px (Settings: 281->245 on release). Reported to audit; UI now clamps continu-
   ous volume/slider fractions to `max_volume_frac()`. Full-range tests raise
   `HUI_SET_VOLUME_MAX=100` to exercise the whole track (expected 89% / 81%).
3. **Home pager re-grab while settling (fixed in UI-owned pager).** Vendor
   `halo_pager_update` snapped a new drag to the integer `p.page` (`page - (f.x-f.x0)/W`),
   ignoring the current settle offset; grabbing mid-settle jumped. Audit added a UI-owned
   home pager with touch freeze on press, drag-start continuity and resume-to-target on
   release-without-drag. Test verifies drag-start jump 0.0 px (expected <=3 px) and
   follow error 0.52 px. (An intermediate audit formula for last-page rubber also jumped
   to off=2.169/61 px for a 17 px finger move; caught at 02:58, fixed by audit before
   final; final rubber errors 0.32 px.)
4. **Search for the same class of bug in `ui/halo_music_ui.cpp` (item 2 of #620).**
   - `home_layout`: no rounding-before-scaling remains; page dx is whole-pixel via patched
     `halo_pager_x` (max 0.5 px error observed); titles are drawn per page with that dx
     (title mask matches exactly; no fixed-header title); dots use q16 radius + lerp color
     (no threshold color swap). Residual: whole-pixel dx means 0/1 px quantization, ≤0.5 px.
   - `page_layout` / `build_row_items` / `halo_list`: list top is rounded once with
     `lroundf(list.scroll)` then rows are `top + i*64` (no integer divide/multiply of a
     rounded scroll); first-row `floorf((CONTENT_Y-top)/64)` is index-only. Max content
     error 0.50-0.91 px, drag-start/touch-down jump 0, re-grab continuous. `layout()` in
     patched Halo floors the base once; no scale/fade on rectangular screen.
   - Seek/sliders: continuous `q16(frac*CONTENT_W)` while dragging; Settings/EQ sliders
     use continuous `slider_frac` while dragging; release snaps to the stored integer
     value/step (≤ half step, observed ≤1.3 px). No page/scroll `(int)` in draw positions
     elsewhere. `np_layout` long-title marquee still uses integer 1 px
     `floorf((u-wait)*speed)` steps and restarts at offset 0 (not in the required motion
     set; noted low).
   - `home_icon_at` / tap activation uses `lroundf(pager.off.x)` only for hit-testing
     (no visual swap). Nav shared-axis uses whole-pixel offsets from patch 0004, not
     rounded-before-scale; no `(int)` swap of pages/covers/dots found in the motion paths.
5. **Vendor/patched nav residual (reported to opencode by audit, not a UI bug):**
   shared-axis transitions are time-based Material ease; a tail frame can have zero pixel
   damage when the whole-pixel dx has landed and the alpha step is below the commit
   quantisation; the test exempts that sub-quantised tail while still checking the measured
   dx/alpha against the ease model and requiring damage on visually-changing frames.

### R6.6 Limits / not run

- Static host-only: no device, adb, emulator, flashing, audio, or panel timing measurement.
  Render/copy ms figures above are inferred linear illustrations from the stated 7+7 ms
  full-page budget, not measured on the R3 Pro.
- The motion tests ran against the audit's working-tree UI motion changes in
  `app/halo/port/ui/` (uncommitted when tested); the core `HIBY_CORE=1` build is
  compile/link verified only, while the harness runs the fake provider (hooks are core-safe
  no-ops).
- Pixel trackers depend on rendered layout geometry (home icon chord row, nav red-icon box,
  knob rows); they are self-calibrated from rest frames each run, and assert calibration
  recovery. Navigation measurement relies on the red Music icon remaining visible at the
  lower-home slide offset (-30..0 px); covers/list art had no motion inside the tested
  transitions.
- Existing round-3 sheet transport tap finding remains logged by the old checks; no new
  motion bug remains in the final tree.

---

# Round 7 (#663): UI2 depth helpers, compact art and hidden demo verification

Owner: `halo-ui2-hosttest` (round 7). Date: 2027-01-02. Base: main `1c1cca3` +
uncommitted round-7 work. Static host only: **no device, adb or emulator was used**.
No UI, helper, asset, data, core or vendor file was edited; no commit/push.

Files written by this role only:

- `app/halo/port/hosttest/hosttest.cpp` - added round-7 checks (184 new checks:
  `checks=2755 -> 2939`), includes for `ui2_draw.h`, `ui2_art.h`, `ui2_art_adapt.h`,
  `ui2_demo.h`. Existing checks/motion code unchanged.
- `app/halo/port/reports/halo-hosttest.md` - this section.
- `app/halo/port/reports/ui2-demo/state_ui2_demo_{off_000,off_250,off_500,off_750,off_1000,pressed}.png`
  - 6 original generated demo renders copied from the hosttest output (no Apple art).

## R7.1 What was added

All helpers were compared against an independent slow per-pixel reference written from
the `ui2_draw.h` contract (straight RGB565 + A8, `(pa*ga+127)/255`, per-channel
`dst + (((src-dst)*A + 128) >> 8)`, tint `(src*(256-amt)+tint*amt+128)>>8`, Bayer 4x4
gradient, 9-slice edge-repeat mapping, `halo_text` two-pass text contract). Every full
comparison is 360x480 assembled from 16-row Halo bands, plus split band spans (x=137
and x=1/359) and a narrow direct-band sentinel buffer that fails on any write outside
`hb.x0..x1` / `hb.rows`. Clipping is exercised at top, bottom, left, right and all
corners/off-screen; scenes cross 16-row band boundaries.

| Helper / item | Coverage added in hosttest | Result |
|---|---|---|
| `ui2_fill` / `ui2_fill_565` opaque fast path | all 8 x alignments, lengths 1..40, rects clipped all edges, split/narrow bands, direct band sentinel, stats 20x4 = 80 px / 1 call | exact, 0 diff |
| `ui2_pic_draw` / `_alpha` (A8+565 whole-pixel) | mixed clear/opaque/A8 picture + opaque-only picture, clipped all edges, band sentinel, ga=0/1/128/255, ga=0 writes 0 px | exact, 0 diff |
| tint / pressed / disabled | tint amounts 0/37/128/256 (white/red/green/0x123456, ga 200/255), NORMAL/PRESSED/DISABLED with ga 0/200/255, opaque and A8 pics, clipped tint | exact, 0 diff |
| `ui2_nine_draw` / `ui2_panel_draw` soft shadow | art `panel_light`/`panel_glass` slice 20 + `shadow_panel` slice 28 pad 24, synthetic 24/28 face+shadow with dx=2/dy=4, smaller-than-slices, global alpha 160/200, clipped all edges, band sentinel | exact, 0 diff |
| `ui2_gradient_v` ordered dither | full-screen 360x480 bands + split + 1px split, all-edge clipped rects, flat endpoints, x1<x0/y1<y0 no-op, band sentinel; no-bands metrics | exact, 0 diff; metrics below |
| `ui2_text` shadow / light edge | SHADOW, EDGE, PLAIN, align 0/1/2, spacing, bg, alpha 0.7/0, fit ellipsis, top/left/right/bottom clips, split band, sentinel; reference = direct `halo_text` pass sequence | exact, 0 diff |
| fixed wallpaper + cover skip | 4 art icons over `Ui2Wall` at shift 0 and 37, clipped all edges, split bands; uncovered wallpaper sample points unchanged; old-icon area no ghost; direct cover stats equal independent opaque-cover pixel count; opaque pixel untouched by wall (`0x5A5A`), alpha-edge pixel gets wall, final band exact; cover overflow fallback exact | exact, 0 diff |
| `ui2_pic_from_art` vs `Ui2Sprite` decode | all 12 sprites: sizes, adapted runs decoded vs independent span decode (all pixels), FNV-1a RGBA8 hash vs stored hash, `opaque` flag, all 12 drawn clipped vs independent decoder; too-small arena rejected | exact, 0 diff / 12/12 |
| art size < 2 MB | runtime/static sizes from `ui2_art.h/.cpp` + `check_ui2_art.sh` | below |

Gradient no-bands measured on the full 480-row 360x480 gradient (not just a spot check):

```text
ui2_gradient no-bands: max_row_avg_g6_step=0.500, nonuniform_rows=472/480, max_adjacent_channel_step=(r5=1,g6=1,b5=1)
```

Art binary/data size (also enforced by the generated `static_assert` and the tool):

```text
ui2_art: sprites=12 spans=3295 data=477520 B sprites_tbl=336 B spans_tbl=39540 B
         total=517396 B (505.3 KiB) budget=2097152 B (2048 KiB) headroom=1579756 B
```

## R7.2 Damage equals full redraw (shadow/fb vs fresh full redraw)

Each helper scene was run through the real host display band backend (`hiby_display_band`,
same upright `host_fb` + rotated XRGB8888 `shadow` as the port): paint scene A, redraw only
the damaged 16-row bands/x span with scene B, compare `host_fb` and `host_shadow` against
a fresh full B and compare damaged-vs-full buffers. All 7 scenes are 0/0/0:

```text
ui2 damage-scene fill       damaged-vs-full=0 host_fb=0 host_shadow=0 rect=(0,21)-(359,455)
ui2 damage-scene pic_alpha  damaged-vs-full=0 host_fb=0 host_shadow=0 rect=(37,13)-(295,125)
ui2 damage-scene tint_state damaged-vs-full=0 host_fb=0 host_shadow=0 rect=(30,50)-(248,66)
ui2 damage-scene nine_panel damaged-vs-full=0 host_fb=0 host_shadow=0 rect=(6,16)-(117,127)
ui2 damage-scene gradient   damaged-vs-full=0 host_fb=0 host_shadow=0 rect=(13,21)-(337,455)
ui2 damage-scene text       damaged-vs-full=0 host_fb=0 host_shadow=0 rect=(0,21)-(359,150)
ui2 damage-scene wall_fixed damaged-vs-full=0 host_fb=0 host_shadow=0 rect=(0,70)-(155,175)
```

The hidden demo goes through the real Halo damage path (`pause` + `redraw` full 30-band
redraw vs incremental frame, comparing both `host_fb` and `host_shadow`): offsets
0.00, 0.25, 0.50, 0.75, 1.00 and leave-to-Home all `shadow_diff=0 fb_diff=0`.
Overall suite damage checks: `checks=1777 total_shadow_mismatch=0 total_fb_mismatch=0`
(was 1771; +6 demo checks).

## R7.3 Hidden `ui2_demo` screen verification and metrics

Entry/route: `halo_music_ui_test_state("ui2_demo")` returns 0, active=1,
`halo_music_ui_screen_current()==-1`, catalogue still 38 screens without `ui2_demo`,
media keys ignored (active/offset/current unchanged), leaving via `"home"` restores
screen 0, inactive and damage 0/0. Idle at rest page 0 and page 1: single frame
`bands=0 px_written=0`, 60 idle frames `dirty=0 presents=0 display_presents=0`.
Content: icon interior boxes at rest, 0.25/0.50/0.75/1.00 and every slide frame match
the fixed page rest snapshots exactly; 6 fixed wallpaper sample points (top/bottom
margins) match the gradient every frame. Both pages visible halfway (offset 0.50):
page 0 left-side icons (right column) 5,043/5,043 px and page 1 right-side icons (left
column) 5,043/5,043 px of the 3 x 41x41 interiors (`both pages visible`). Pressed icon
box luma 299,783 -> 240,501 (darker) and PNG saved.

### Page-slide pixels touched per frame (12-step sweep, 12 icons over wallpaper)

`px_written`/`px_skipped`/runs/calls from `Ui2Stats`; `band_px` from `HaloHibyStats`;
`fb_changed` from exact host framebuffer diff (new in this report):

| off | shift | px_written | px_skipped | opaque | alpha | calls | band_px | spans | fb_changed | bands |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.00 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 0.08 | 30 | 114,904 | 50,640 | 492 | 1,026 | 750 | 105,920 | 30 | 52,210 | 30 |
| 0.17 | 60 | 115,308 | 50,640 | 582 | 1,044 | 1,612 | 106,240 | 52 | 52,268 | 52 |
| 0.25 | 90 | 115,754 | 50,640 | 738 | 1,044 | 1,674 | 106,496 | 54 | 52,449 | 54 |
| 0.33 | 120 | 115,758 | 50,640 | 702 | 1,047 | 1,674 | 106,496 | 54 | 52,436 | 54 |
| 0.42 | 150 | 116,002 | 50,640 | 492 | 1,026 | 1,350 | 106,496 | 54 | 52,508 | 54 |
| 0.50 | 180 | 104,386 | 50,640 | 492 | 1,026 | 1,250 | 94,880 | 50 | 52,665 | 50 |
| 0.58 | 210 | 104,386 | 50,640 | 492 | 1,026 | 1,250 | 94,880 | 50 | 52,662 | 50 |
| 0.67 | 240 | 116,570 | 50,640 | 702 | 1,047 | 1,674 | 107,040 | 54 | 52,666 | 54 |
| 0.75 | 270 | 116,464 | 50,640 | 738 | 1,044 | 1,674 | 107,040 | 54 | 52,597 | 54 |
| 0.83 | 300 | 116,376 | 50,640 | 582 | 1,044 | 1,674 | 107,040 | 54 | 52,279 | 54 |
| 0.92 | 330 | 116,378 | 50,640 | 492 | 1,026 | 1,275 | 107,072 | 51 | 52,198 | 51 |
| 1.00 | 360 | 116,314 | 50,640 | 492 | 1,026 | 750 | 107,008 | 30 | 52,177 | 30 |

```text
ui2_demo slide summary: moving_frames=12 px_written max=116570 avg=114050.0 min=104386
(66.0% of 172800) px_skipped max=50640 band_px max=107072 avg=104717.3
fb_changed max=52666 avg=52426.2
```

Comparison with `app/halo/port/reports/ui2-draw.md`: **identical** per-frame `px_written`
(max 116,570, avg 114,050.0), `px_skipped` (50,640), `damaged band px` max 107,072 /
avg 104,717.3, runs and calls; the offset-0 row is idle (0). New exact fb diff:
max 52,666 changed pixels (30.5% of 172,800), avg 52,426.2; fb changed is lower than
band area because damaged bands include unchanged pixels and wallpaper gaps. Each moving
frame had `fb_changed>0`, `band_px>0`, `px_written>0`, so 0 frames without motion.

Finger drag (slow 180 px drag, release): 62 frames, 40 active drag frames, 1 release,
rendered whole-pixel content matched `round(320 - fx)` with `max_follow_err=0.0 px`,
final offset 1.000, `zero=0` motion-less frames, released idle clean.

### Re-grab continuity (bug found, fixed by halo-ui2-draw, verified final)

The first round-7 run caught a real demo bug: `ui2_demo_tick()` called vendor
`halo_pager_update(g.pager, dt, true)` directly. After a 50% release, `halo_pager_go`
set `pager.page = 1`; a new touch-down 50 ms later mid-settle made
`halo_pager_update` compute `off = page - (fx - fx0)/360` from the new `fx0`, jumping
50 px on the first drag frame. `halo-ui2-draw` fixed it in `ui2_demo.cpp` with a
UI-owned demo pager (freeze-on-press, continuous re-anchor on drag-start, 1:1 follow
and release spring, same as the home pager; not edited by this role). The rerun on
the fixed tree passes the continuity check and all other checks:

```text
// ui2_demo regrab frames=74 releases=2 dragstart_jump=0px follow_err=0.4px final_off=0.000
```

The mid-settle re-grab jumps 0 px on drag-start (expected <=3 px), follows the new
finger with 0.4 px error (<=2 px), has 0 content mismatches and 0 motion-less frames,
and settles cleanly at page 0 (the test's second drag moves right past 1/3; final
offset 0.000). All 2,755 existing checks and 22 motion tests still pass.

## R7.4 Saved PNGs

Written by hosttest into the run output and copied to `app/halo/port/reports/ui2-demo/`
(original generated renders only; each 518,983 B, 360x480 RGB8 stored-DEFLATE, sha256
prefix):

```text
state_ui2_demo_off_000.png  e6d90b07c3837c1b
state_ui2_demo_off_250.png  20c13d2f32133e11
state_ui2_demo_off_500.png  4292deb0a705cd04
state_ui2_demo_off_750.png  a5ab2fd2d2a10e4a
state_ui2_demo_off_1000.png d60b105c74a191a7
state_ui2_demo_pressed.png  3337f95aadab8519
```

New hosttest output PNG names (6): `state_ui2_demo_off_000`, `_250`, `_500`, `_750`,
`_1000`, `state_ui2_demo_pressed`. All 174 PNGs generated by the harness (168 existing +
6 new) were validated with a stdlib Python PNG reader: signature, IHDR 360x480 depth 8
colour type 2, every chunk CRC, zlib inflate, raw length 480*(1+360*3), row filter 0 for
all rows, non-blank -> `png_validated=174 bad=0`. The 6 saved `reports/ui2-demo/` PNGs
are byte-identical to the final regenerated output (hashes above match). No new
`run_state` entries were added (98 old screen/state PNGs unchanged); demo states are
rendered by the dedicated round-7 check.

## R7.5 Exact commands and outputs (Hyperion, nice -n 10, via third_party/remote/run)

All heavy runs used
`third_party/remote/run nice -n 10 env HIBY_HOSTTEST_WORK=<scratch>/hibybuild-hosttest-r7-final/work HIBY_BUILD_DIR=<scratch>/hibybuild-hosttest-r7-final/build sh -c ...`
(scratch under `/private/tmp/claude-501/s/856056528683/scratchpad/claude/`; final rerun
after the `ui2_demo.cpp` pager fix).

1) Harness build + full existing/new suite (final tree):

```text
$ ./app/halo/port/hosttest/build.sh
  patch 0001..0004 applied; only pre-existing HALO_INLINE warning
build.sh: compiled 18 sources for host
build.sh: linked .../hibybuild-hosttest-r7-final/work/halo-hosttest
$ .../work/halo-hosttest .../hibybuild-hosttest-r7-final/out
HOSTTEST_RC=0
motion draw cost entries=22 active_entries=22
states_rendered=98 pngs=174
damage: checks=1777 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=6000 static_states=75 static_dirty=0 live_states=23 live_dirty=16 live_presents=47
frames=51914 checks=2939 fails=0
```

All 2,755 existing checks + 184 new checks (2,939 total) and all 22 motion tests pass;
0 failures. Output PNG count 168 -> 174, all 174 validated (`png_validated=174 bad=0`).
Demo metrics unchanged: slide max 116,570 / avg 114,050.0 written, skipped 50,640,
band max 107,072 / avg 104,717.3, fb_changed max 52,666 / avg 52,426.2; finger drag
follow 0.0 px; regrab `dragstart_jump=0px follow_err=0.4px final_off=0.000`.

2) Compact art check:

```text
$ nice -n 10 ./app/halo/port/tools/check_ui2_art.sh
ui2_assets: 12 sprites, 3295 spans, payload 477520 B, tables 336+39540 B,
            total 517396 B (505.3 KiB) / budget 2097152 B (2048 KiB)
ui2_art.h and ui2_art.cpp match the generator output
verify_ui2_art: ... total=517396 B (budget 2097152 B, headroom 1579756 B)
verify_ui2_art: pixels=262144 opaque_px=181125 alpha_px=54487 solid_spans=248 word_spans=1043
RESULT: PASS (host + sanitizers + mips compile; ui2_art_mipsel.o size=521336)
ART_RC=0
```

3) Default port build (reconfirmed on the fixed tree):

```text
$ nice -n 10 ./app/halo/port/build.sh all
build.sh: compiled 18 sources for host; linked .../host/halo_host
build.sh: compiled 18 sources for mips; linked .../mips/hibyui
BUILD_DEFAULT_RC=0   (only pre-existing HALO_INLINE warning)
```

4) Core build (reconfirmed on the fixed tree):

```text
$ nice -n 10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 ./app/halo/port/build.sh all
build.sh: compiled 17 sources for host; building app/core plain (262 objects, 8 programs);
linked .../host/halo_host
build.sh: compiled 17 sources for mips; building app/core mips (262 objects, 8 programs);
linked .../mips/hibyui
BUILD_CORE_RC=0
```

## R7.6 Limits

- Host-only: no device/adb/emulator; draw time in ms and panel timing were not measured
  (pixel/band/stat counts only). `hosttest` final exit code is 0, all 2,939 checks and
  22 motion tests pass; the demo re-grab bug found in the first run was fixed by
  halo-ui2-draw in `ui2_demo.cpp` and re-verified here.
- Helper damage scenes use the host display backend directly (real `hiby_display_band`
  shadow/fb path); demo damage/idle/motion uses the real Halo frame/damage/input stack.
- No Apple captures or crops were opened or copied; saved demo PNGs are the hidden
  demo's original procedural renders. No GPL/LGPL code was used.

---

# Round 8 (claude #711): UI2 look host test update and full UI2 verification

Owner: `ui2-hosttest`. Date: 2027-01-02. Base HEAD: `274a7fb` (step 1 `0207158` +
library/nowplaying/settings/misc modules); working tree also carried uncommitted UI
edits from other roles during this run (`ui/halo_music_ui.cpp/h` switch,
`ui/ui2_draw.cpp/h` new 5-bit `mix5` picture blend, `ui/ui2_widgets.cpp` text-fade LUT,
`ui/ui2_screens_home.cpp` band-clipped labels). Files written by this role only:
`app/halo/port/hosttest/hosttest.cpp` and this report. Static host only: **no device,
adb, emulator, flashing or audio**; no UI/app/asset/vendor/core/build.sh edits; no
git commit/push. No Apple pictures/fonts/crops, no GPL/LGPL, no private/secrets dirs.

## R8.1 What changed in the harness

The old flat-UI sections (old header boxes/margins, old 3-page coloured Home, old
transport/sheet/lyrics/search/queue geometry, round-5/6 old-layout checks) were
replaced with UI2-SPEC v2 coverage. Generic infrastructure remains: PNG writer,
deterministic clocks/fixtures, headless host paths, snapshots, check/log, damage==fresh
full-redraw comparison, idle counters, touch/motion scripts, and the complete round-7
`ui2_draw`/art/helper + hidden `ui2_demo` verification (hidden demo stays out of the
38-screen catalogue, ignores keys, passes slide/drag/regrab metrics unchanged).

New coverage added:

- **All 38 catalogue screens + 145 named states** rendered and checked for expected
  `screen_current`/`page_current`, non-blank/detail ink, shadow==rotated-fb, settled
  damage parity, 60-frame idle clean (169 static states 0 dirty; 17 live states update
  from documented clocks/scan/diagnostics), plus PNG output.
- **UI2 bars**: light/dark fill, no-fill Home/charging, no-bar battery-empty/lock,
  back/title/centred-clock/signs/battery pixels, bar touch rects (0..79 back,
  80..279 title, 280..359 play, reach 44), signs order 304/286/268, battery buckets +
  2 % hysteresis, bar shadow tile.
- **Home**: 2 pages x 6 glass icon pictures over fixed `wall_graphite` (composited
  against independent picture references), page dots (on/off positions, swipe-half
  keeps page-1 dot), `home_swipe_half` shifted columns, `home_pressed` tint black 61
  darker, wallpaper fixed at margin samples, labels ink, all 12 icon tap targets,
  wallpaper-gap no-op.
- **Screens/layout**: Music menu disabled Now Playing row + 6 live rows; Albums All
  Songs + flush-left 64x64 covers + 64 px row rhythm/separator; Artists/Album Artists
  covers, Genres text-only x16; Songs Shuffle first row; Album page 120 cover/shadow/
  Play/Shuffle/row actions/hold menu; Search Results rows; Settings 6-card layout and
  disabled BT/Wi-Fi; playlist toolbars; queue rows/covers/dark rows; Now Playing 312
  cover, controls, lyrics, no-cover, in-page queue, output sheet; misc internal pages
  (charging, battery empty, empty library/scanning/no-card, lock).
- **Widget exact/slow-reference tests** (`check_ui2_widgets`): `ui2_fill_alpha`,
  `ui2_pic_draw_name/_a`, `ui2_icon_pressed`, `ui2_tile_pic`, 9-slice `ui2_nine_a`
  (cards/dialog/well/field/buttons/tools/keys/cover shadow), rows/cards/arrows/
  separators/page backgrounds, buttons/tools/keys/switches, all three sliders
  (geom/draw/clipping/no-jump drag), EQ geom/draw/grid, dialog (dim page + buttons +
  touch/fade), toast (face/check/text/touch/alpha), volume panel levels/touch, index
  strip/tile/touch mapping, scroll thumb, cover shadows, `ui2_dim_page_buf`, all 33
  text style metadata + exact non-tabular styles, tabular digit widths, ellipsis,
  fade, alpha and all-edge clipping. Round-7 helper references were updated to the
  current `ui2_draw.h` contract: `A==255` replaces, else 5-bit `a=(A+4)>>3`,
  `dst += ((src-dst)*a+16)>>5` per channel (equal to `mix5`).
- **Interactions/actions (no dead active rows)**: Home icons both pages; bar back from
  every non-home catalogue screen, title hold 0.5 s Home (short hold no-op), play
  zone pushes NP, back boundary x=79 vs x=80; search keyboard type/erase/space/123/
  shift/Done/Cancel + typed query pushed to Results; music menu rows; Album page
  Play/Shuffle/row; queue row jump/hold menu/Clear/Edit/Delete; library row menu Add
  to Queue/Cancel/playlist chooser; playlist edit minus+Delete, picker Add, toolbar
  New/Edit; Now Playing play/pause/next/prev restart/hold next fast-forward; controls
  repeat/shuffle/heart/lyrics/queue icons, cover open/hide; output sheet unavailable
  row no-op, selected row close, Cancel; settings Sound all active rows + disabled
  extras no-op, Filter choice, DSD disabled options no-op, Gain confirm Set, USB
  disabled rows/Set + Cancel, BT/Wi-Fi disabled rows no-op + password keyboard Cancel,
  Screen/Sleep brightness drag no-jump + Screen Off/Player Off/Sleep Timer, General
  Language/disabled rows/About/Diagnostics/Reset/Restart confirm, EQ switch/band drag
  +6.0 dB/double-tap reset/Presets/Flat, Max Volume >70 confirm Cancel keep/Set apply;
  misc empty-library Scan Now -> scanning -> Cancel, empty_scanning meter 150 px fill,
  charging tap return, battery-low OK, lock key/swipe wake, confirm Cancel/error OK,
  toast auto-dismiss to Home, volume key change + panel stays, diagnostics missing vs
  full fixture values/rendering + lower/LED/SD states + LED test restore, delayed
  list loading -> filled equals immediate, delayed Now Playing art loading -> ready,
  9 empty list states, scanning centered page, large 400 albums/5000 songs index strip
  + scroll.
- **Motion tests**: Home slow drag follow/partial snap/rubber/fling/re-grab (freeze +
  follow, 0.00 px error); list drag follow/final scroll/fling hook/title tap reset;
  controls and output-sheet open/close animation steps; scrub no-jump on touch,
  smooth target, knob==target, release seek; NP volume no-jump/delta/knob/cap;
  push/pop transition progression and kept-memory budget; back swipe drag follow,
  >1/3 pop, partial return, row-menu block.
- All 38 x 37 = 1406 `show()` switch pairs and forward/reverse switches: damage
  parity 0 shadow/fb mismatches; all 37 catalogue back arrows -> Home damage/idle
  clean.

## R8.2 Exact commands and output (Hyperion via `third_party/remote/run`, nice -n 10)

Scratch dir: `/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-hosttest-r8`
(remote mirror `/Users/umang/hyp-build/scratch/hibybuild-hosttest-r8`).

```text
$ third_party/remote/run nice -n 10 env \
    HIBY_HOSTTEST_WORK=.../hibybuild-hosttest-r8/work \
    HIBY_BUILD_DIR=.../hibybuild-hosttest-r8/build \
    ./app/halo/port/hosttest/build.sh
  patch 0001..0005 applied; pre-existing vendor HALO_INLINE warning only
  build.sh: compiled 29 sources for host
  build.sh: compile-only: .../build/host/obj
  build.sh: linked .../work/halo-hosttest
build_rc=0

$ third_party/remote/run nice -n 10 env \
    HIBY_HOSTTEST_WORK=.../hibybuild-hosttest-r8/work \
    HIBY_BUILD_DIR=.../hibybuild-hosttest-r8/build \
    .../work/halo-hosttest .../out
setup rc=0
screen_count=38
states=145
// bar kinds seen: light=36 dark=3 nofill=2 none=2
diag fixture: battery=87%/4.02 V, mem=27.6 / 55.9 MB cpu=28% fps=4.0 fps up=1h 02m clk=2027-01-01 05:30
all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0
states_rendered=183 pngs=198
damage: checks=1926 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=11915 static_states=169 static_dirty=0 live_states=17 live_dirty=17 live_presents=683
frames=43709 checks=5120 fails=0
run_rc=0

$ third_party/remote/run nice -n 10 ./app/halo/port/build.sh all
  pre-existing vendor HALO_INLINE warning only
build.sh: compiled 29 sources for host
build.sh: linked .../app/halo/build/host/halo_host
build.sh: compiled 29 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
default_rc=0

$ third_party/remote/run nice -n 10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 \
    CORE_OUT=.../hibybuild-hosttest-r8/core ./app/halo/port/build.sh all
  == plain: 262 objects, 8 programs
build.sh: compiled 28 sources for host
build.sh: linked .../app/halo/build/host/halo_host
  == mips: 262 objects, 8 programs
build.sh: compiled 28 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
core_rc=0
```

PNG validation (stdlib Python reader over all 198 files in `.../out`):
`png_validated=198 bad=0` - every file signature/CRC/IHDR 360x480 depth 8 colour 2,
zlib inflate, raw length 480*(1+360*3), filter 0 each row; all 518,983 bytes.

## R8.3 Check counts

```text
checks=5120 fails=0   (round 7 baseline: 2939 checks; switched-UI baseline: 2723/746 fails)
damage checks=1926 total_shadow_mismatch=0 total_fb_mismatch=0
all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=11915 static_states=169 static_dirty=0 live_states=17 live_dirty=17 live_presents=683
states_rendered=183 (38 catalogue + 145 named states), pngs=198
```

Live states (17): Now Playing playing/controls/lyrics/lyrics-unavailable/lyrics-loading/
in-page queues/output sheet/now-playing-volume (position clock), Diagnostics states and
Rescan running (poll/scan progress). All 169 static states render 0 dirty bands and 0
presents over 60 idle frames.

## R8.4 Screenshots (temp scratch only, original UI2 renders)

Directory: `/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-hosttest-r8/out/`
Manifest: same dir `pngs.txt` (198 absolute paths; round 7 report PNGs are not
duplicated under `reports/` because this role owns only `hosttest/` and this report).
All 198 PNGs are valid 360x480 RGB8 (518,983 B each). Example sha256:
`screen_00_Home.png 18daededf0081295...`, `state_home_pressed.png db0af797a503a99f...`.

- 38 catalogue PNGs: `screen_00_Home.png` through `screen_37_Diagnostics.png` (same
  names/order as the catalogue: Home, Music Menu, Artists, Albums, Album Artists,
  Songs, Genres, Folders, Folder, Folder Songs, Playlists, Playlist Songs, Favourites,
  Recently Played, Search, Search Results, Queue, Now Playing, Settings, Equalizer,
  DSD Mode, Gain, Digital Filter, Balance, Max Volume, Gapless, Replay Gain, Shuffle,
  Repeat, USB Mode, Bluetooth, Wi-Fi, Sleep Timer, Language, Storage, Library Rescan,
  About, Diagnostics).
- 145 named state PNGs (`state_<name>.png`): home/home_1/home_2/home_swipe_half/
  home_pressed; music_menu(+playing), artists(+index), albums(+covers/index),
  album_artists, songs(+index/index_drag), genres, folders/folder/folder_songs,
  playlists(+toolbar/edit/menu/rename_menu/rename/export), playlist_songs(+edit/edit_delete/
  toolbar/add), favourites, recent(+added), album_page(+scrolled), search/keyboard/
  typed/results/no_results, queue(+empty/loading/edit/pull), now_playing(+playing/paused/
  no_cover/controls/lyrics/lyrics_unavailable/lyrics_loading/no_track/queue/queue_toolbar/
  output_sheet/volume), settings(+end/sound/screen/slider_page/library/info_page/general/
  screen_off/player_off/confirm_off/confirm_restart/error_off), eq(+center/curve/off/on/
  presets/drag), disabled_dsd/dsd_mode, gain(+high), filter/digital_filter/choice_page,
  balance(+left), max_volume/volume_limit_confirm, gapless, replay_gain, shuffle,
  repeat, usb_mode/disabled_usb, bluetooth/disabled_bt/bt_scanning/bt_codec,
  wifi/disabled_wifi/wifi_scan/wifi_keyboard, sleep_timer, language, storage,
  rescan_running/idle, about, diagnostics(+lower/buttons_led_sd/led_active),
  charging, battery_empty, empty_library/scanning/no_card/lock, empty_artists/albums/
  genres/folders/playlists/favourites/recent/search_results/library_songs,
  large_library/large_albums, scanning, toast_notice/error/long, volume, battery_low,
  row_menu(+add_to_playlist/album/artist/playlist/genre/folder).
- Extra captures (15 beyond the 183 state renders): `state_ui2_demo_{off_000,off_250,
  off_500,off_750,off_1000,pressed}.png`, `state_library_loading.png`,
  `state_delay_np_loading.png`, `state_delay_np_ready.png`, `diag_unavailable.png`,
  `diag_fixture.png`, `diag_lower.png`, `diag_led_active.png`,
  `empty_scanning_meter.png`, `toast_notice.png`.

## R8.5 UI findings / remaining gaps (no UI files edited)

1. **`ui2_dim_page_buf` ignores nonzero `x0`/`y0`** (`app/halo/port/ui/ui2_widgets.cpp`
   ~974): pointer advances by `j*stride + i`, not `(y0+j)*stride + x0+i`, so a sub-rect
   call writes at 0,0. The app only calls it full-screen (0,0,360,480), where it is
   exact (checked pixel-for-pixel); logged as `UI-FINDING`.
2. **`test_state("now_playing_queue_toolbar")` renders identical to
   `now_playing_queue`**: the mode-queue enter path ignores the `arg` bit that would
   open the in-page toolbar; tested via pull-down/`queue_pull` instead. Test-hook gap
   only; logged as `UI-FINDING`.
3. **Working-tree UI changes arrived during verification**: `ui2_draw.cpp/h` switched
   picture blend to the 5-bit `mix5` formula, `ui2_widgets.cpp` replaced the text-fade
   float path with a 16-entry LUT, `ui2_screens_home.cpp` clips home labels to the
   current band. Hosttest references were updated to the new blend contract and the
   final run above is green on that tree; if those edits change further, re-run.
4. **Inherited UI2 module limits still open** (from `ui2-switch.md`/module reports,
   observed again here, not fixed): Search keyboard is modal (typing and Done ->
   Search Results work; live per-keystroke results are hidden under the full-page
   keyboard; drag-hide not exercised); row-menu behind dim is a static 5-bit fill with
   bright bar (not kept-page dark copy); output port sheet is UI-only (no
   `hui_set_port` stop/switch/set-volume/play hook); Queue Add to Playlist/Song Info
   are placeholders; Now Playing long title scroll animation absent; Settings
   Stereo Width/Listening Sliders/Speed/Fade on Skip and General key/time rows remain
   disabled for missing setting IDs (BT/Wi-Fi/USB hardware-enabled branches not
   exercised with fake caps=0); lock backdrop uses `wall_graphite` instead of blurred
   `np_dark`; charging auto-open on plug and battery-empty power-off timing are
   app/core event concerns; in-page queue has no separate slide animation.

## R8.6 Limits / not run

Host-only: no device, adb, emulator, audio, panel timing or physical touch; `HIBY_CORE=1`
built and linked through a fresh scratch core (not committed) but not run on device.
Direct MIPS timing/60 fps was not measured. All geometry/widget/motion claims are
from the host framebuffer/shadow and hooks with the fake data provider.

# R9. Round 9 (#783): harness flake, UI2 update tests and verification

Owner: `ui2-r9-hosttest`. Date: 2027-01-02. Files written by this role only:
`app/halo/port/hosttest/hosttest.cpp` and this report. No UI/data/module/vendor/core/
`build.sh`/docs edits, no commit/push, no device/adb. Parallel module agents' edits
were present in the working tree when the final runs were made.

## R9.1 Intermittent "home pager drag not observed (0 frames)" - root cause and fix

Reproduced deterministically from the reused output directory, not wall-clock time.
On a fresh output directory the old harness failed:
`frames=43891 checks=5120 fails=2`:
`FAIL: home pager drag not observed (0 frames)` and
`FAIL: home drag release page=0 off=0.000 expected page 1`.
Rerunning the same binary in the same output directory passed:
`frames=43793 checks=5120 fails=0`.

Fixture isolation found the persisted file `out/fixtures/sys/halo.prefs` as the
cause. Specifically only `display/screen_off_choice=1` made the difference.

```text
fresh out dir (no halo.prefs)
  check_settings_actions: Settings / Screen Off choice is 2 -> tap row 1 ("After 15 seconds")
  settings handler: halo_system_set_idle(dim, 15000, standby, dim_bright)  // off_ms = 15 s
  check_navigation_and_damage drives > 15 s of virtual time with no touch activity
  halo_system_tick -> enter_off -> halo_display_is_on() == false
  motion_home first drag touch: wakes display, hu_swallow_touch() eats the gesture
  drag frames = 0, pager stays page 0

stale out dir (halo.prefs had display/screen_off_choice=1)
  Settings test taps row 1 again: i == choice -> settings code takes no action
  off_ms stays 0 from main's halo_system_set_idle(0,0,0,40) -> drag passes
```

This is a run-order/first-run fixture-state bug, not a real-time dependency: the
harness uses `g_now_us` + `HALO_HIBY_TICK_US` deterministically, `halo_ms()` is the
virtual animation clock, input/system/diagnostics clocks are fake or fixed, and the
hosttest path has no real `sleep/usleep/clock_gettime`. Fix in `hosttest.cpp` only:
1. `setup_fixtures()` unlinks `fixtures/sys/halo.prefs` before `halo_hiby_setup_app()`
   so every invocation starts with default prefs (all other fixture files are
   rewritten by `setup_fixtures`).
2. Immediately after the Screen Off choice test restores the harness awake setting
   with `halo_system_set_idle(0, 0, 0, 40)`.

Repeated-run evidence after the fix (Hyperion, final tree): 20/20 runs in the same
output directory and 5/5 fresh output directories all
`frames=45594 checks=5564 fails=0`; the 20 same-directory run logs are byte-identical
(md5 `4190ddd3d4fca1f2e9e5efca6b725d06`). The 5 fresh logs differ only in their PNG
output path strings and have identical counts/frames/checks.

## R9.2 Hosttest updates for the round 9 UI rules

- **List loading 300 ms rule (#783 item 1).** Replaced the old 2-frame loading check
  with a deterministic delay sweep `hui_fake_set_delay_frames(0..20)` on Songs.
  Every frame is compared to the immediate reference. `<300 ms` shows only empty
  `row_white` rows at all 64 px row slots (no text/marks), and `0..18` frame answers
  never flash loading words (`fast_no_flash=19`). Answers at frames 19 and 20 show
  `Loading...`/`Reading library` only at/after the 300 ms threshold
  (`after300_text=2`, 3 text frames total). Every loading frame is also checked with
  paused full-redraw damage parity; filled screens equal the immediate reference
  pixel-for-pixel (`snap_diff==0`), damage clean and idle clean.
  Log: `// list loading delays 0..20: fast_no_flash=19 after300_text=2
  white_frames=187 text_frames=3`.
- **Search live results and top bar (#783 item 2).** `check_bars_screens()` now
  validates Search's own light bar over y 0..31 (fill/back/title/battery; bar light
  count 37) in addition to the keyboard keys below. Live keyboard typing
  `h` -> `ha` -> `har` updates result rows while the keyboard stays open; `z`
  changes to the no-match view; erase returns the exact previous result-row pixels
  and text; the top bar rows y 0..31 remain byte-identical while typing. Top-bar
  back at (30,20) closes the keyboard and pops Home. Tapping the first live result
  row while the keyboard is open starts playback, closes the keyboard and opens Now
  Playing (17).
- **One-line row centring (#783 item 3).** Measured title ink boxes in the 64 px
  rows: Switch Off (`settings_end`, row y 400..463): ink y 423..438, center sum 861
  vs row want 863 (diff -2), 287 ink px. Replay Gain (`settings_sound` scrolled to
  bottom, row y 69..132): ink y 92..111, sum 203 vs want 201 (diff +2), 334 ink px.
  Both one-line rows have no second-line ink; two-line layout stays via the shared
  row renderer.
- **Bar play sign (#783 item 5).** Playing Music-menu bar matches the opaque pixels
  of `stat_play_light` at (304,8) and its zone opens Now Playing (17). Paused bar
  has no play-sign match, the rest of the light bar outside the sign is unchanged,
  and tapping the right zone while paused stays on the screen. (No pause sprite
  ships in `ui2_art2`, so paused renders nothing.)
- **Now Playing blurred-cover cached backdrop (#783 item 4).** Real-cover paused NP
  differs from the no-cover default-record backdrop in the side panels, title panel
  and control panel (`side_diff=14968`, `top_diff=12650`, `bot_diff=24089` px). Side
  panels are a smooth non-flat blur (`avg_step=1.49`, luma range 28..75, span 47).
  A full 30-band paused redraw and 20 idle frames cause 0 cover-art requests; next
  track art 1001->1002 reads the cover 1 time (`art_requests=1`); after the new art
  settles, the full redraw is 0 art requests, damage 0/0 and the side backdrop
  changed. Renders/damage/idle remain exact for all NP states.
- **Lazy reads / update-not-draw (#783 item 7).** Paused full-redraw snapshot tests:
  changing Gapless via `hui_setting_set()` without an update leaves Sound's paused
  redraw byte-identical (0 changed px), then the next update refreshes the row;
  changing scan tracks (`42` songs) without an update leaves Settings paused redraw
  unchanged, then updates the Library row. Misc pages (`charging`, `battery_empty`,
  `empty_library`, `empty_scanning`, `empty_no_card`, `lock`) full 30-band redraw
  with 0 cover-art requests and damage 0/0 (lock cover is cached in update; misc
  pages have band guards). All existing 38 catalogue screens/145 named states still
  render, all 1406 ordered screen pairs have damage 0/0, idle static states remain
  clean, and motion tests remain unchanged.
- **Existing checks:** 5120 -> 5564 checks; damage 1926 -> 2144 checks; idle frames
  11915 -> 12095, static idle states 169 -> 189 (new delay/idle checks). 183 state
  renders and 198 PNGs unchanged (all 38 catalogue screens/states still 360x480).

## R9.3 Exact final commands and outputs (Hyperion via `third_party/remote/run`, nice -n10)

All heavy runs used `third_party/remote/run nice -n10 ...`; work/scratch directory
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-hosttest-r9-final`.

Hosttest build + 20 same-dir cycles + 5 fresh-dir cycles:

```text
$ third_party/remote/run nice -n10 sh -c '... build.sh; for 1..20 run; for fresh 1..5 ...'
  patch 0001-thick-arc-edge.patch .. patch 0005-glyph-fallback.patch applied
  pre-existing vendor halo_draw.cpp HALO_INLINE warning only
build.sh: compiled 29 sources for host
build.sh: linked .../hibybuild-hosttest-r9-final/work/halo-hosttest
hosttest_build_rc=0
cycle 1..20: rc=0 frames=45594 checks=5564 fails=0  (all 20 identical)
fresh 1..5: rc=0 frames=45594 checks=5564 fails=0
// bar kinds seen: light=37 dark=3 nofill=2 none=2
// NP blurred backdrop vs no-cover: side_diff=14968 top_diff=12650 bot_diff=24089
// NP side blur: avg_step=1.49 luma_range=28..75 (span=47)
// NP new art song: art 1001->1002 art_requests=1
// row centre Switch Off: ink_y=423..438 sum=861 want=863 (diff=-2) px=287
// row centre Replay Gain: ink_y=92..111 sum=203 want=201 (diff=2) px=334
// list loading delays 0..20: fast_no_flash=19 after300_text=2 white_frames=187 text_frames=3
all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0
states_rendered=183 pngs=198
damage: checks=2144 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=12095 static_states=189 static_dirty=0 live_states=17 live_dirty=17 live_presents=683
frames=45594 checks=5564 fails=0
```

Output files: `.../hibybuild-hosttest-r9-final/out/` (198 PNGs, `pngs.txt` 198 lines,
`run.log`), all 198 validated by the stdlib Python PNG reader: signature/CRC/IHDR
360x480 depth 8 colour 2, zlib inflate, raw length 480*(1+360*3), filter 0 each row;
`png_validated=198 bad=0`, every file 518,983 B.

Required builds (final tree):

```text
$ third_party/remote/run nice -n10 env HIBY_BUILD_DIR=.../hibybuild-r9-default \
    ./app/halo/port/build.sh all
build.sh: compiled 29 sources for host
build.sh: linked .../hibybuild-r9-default/host/halo_host
build.sh: compiled 29 sources for mips
build.sh: linked .../hibybuild-r9-default/mips/hibyui
default_rc=0
$ third_party/remote/run nice -n10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 \
    CORE_OUT=.../hibybuild-r9-core HIBY_BUILD_DIR=.../hibybuild-r9-corebuild \
    ./app/halo/port/build.sh all
== plain: 262 objects, 8 programs
build.sh: compiled 28 sources for host
build.sh: linked .../hibybuild-r9-corebuild/host/halo_host
== mips: 262 objects, 8 programs
build.sh: compiled 28 sources for mips
build.sh: linked .../hibybuild-r9-corebuild/mips/hibyui
core_rc=0
```

Both builds emitted only the pre-existing vendor `HALO_INLINE` macro warning.

## R9.4 Limits / gaps

- Host-only as before: no device/adb/emulator, no on-device timing, no physical
  touch; `HIBY_CORE=1` was compile/link verified through a fresh scratch core, not
  run with hosttest on device.
- Early-out checks are behavioural/render checks (full vs band-redraw damage parity
  for all states/pairs, idle clean, paused-redraw snapshot tests, art-request counts)
  plus the module agents' own harnesses. Hosttest does not count individual
  `hui_*`/format calls inside draw; `hui_get_storage()` fake output is fixed at
  18 GB so the storage value itself could not be varied, only the scan-count sibling
  row field was changed for the snapshot-staleness check.
- `hui_fake_art_requests()` counts misses into the fake data provider, not app-level
  cover-cache reads; the NP zero-read result plus the observed source (draw blits
  cached panels only) is the evidence for the no per-frame whole-cover-read rule.
  The new-art change path was exercised (art 1001->1002, 1 request); the same-art
  next-track branch was not hit because the first next track already changed art.
- Parallel agents' working-tree edits (`ui2-r9-app/library/settings/now/misc` plus
  core and vendor patches) were present during final runs; this role did not edit or
  commit them.

## R10. Round 10 hosttest coverage, exact final runs and gaps

Owner: `ui2-r10-hosttest`. Files written (only these):

- `app/halo/port/hosttest/hosttest.cpp`
- `app/halo/port/reports/halo-hosttest.md` (this section)

No edits to `app/halo/port/ui/*` (UI/data/module owners), `app/core`, `app/halo/vendor`, `assets`, `docs`, `build.sh`; no commit/push, no device/adb/emulator, no Apple art, no GPL/LGPL, no private/secrets. The working tree contained the landed round-10 UI/data edits and claude's `app/core/services/*` changes; hosttest was linked/run against that tree. Labels: **verified** = ran on Hyperion/this host; **observed** = read in source; **not run** = not exercised on the player.

### R10.1 What changed in hosttest

Preserved all round 1–9 checks (38 catalogue screens/order, states, damage pairs 38x37 = 1406, idle clean, loading-delay 0..20, live search, delayed answers, NP blurred cover/queue, motion, ui2_demo, widgets/draw/art references). Updated existing expectations that round 10 intentionally changed and added rendering/integration checks (no new state-logic unit tests, #509):

- **Reset Settings confirm (#810 item 1).** General Reset row tap opens `UI2_CONFIRM_RESET_SETTINGS` (no tap wipe; Cancel/outside change nothing; settings snapshot identical before/after tap/Cancel; no immediate toast). Verifies dialog dim/card region, Reset vs Restart dialog distinct only inside the shared card box, Cancel, Confirm success restores every enabled setting default + toasts `Settings reset` + refreshes services (Wi-Fi link returns Off), failure (`hui_fake_set_reset_result(HUI_ERR_IO)`) keeps dialog open with `confirm_err_rc/reset_err_rc == HUI_ERR_IO`, red button inert/repeat tap snapshot-identical, Cancel greys the row with `Unavailable` (title no longer dark), re-open blocked while error stands, and leaving the top Settings page clears `reset_err_rc`. Test-state aliases checked: `settings_confirm_reset`, `confirm_reset`, `reset_settings_confirm`, `reset_confirm`, `settings_error_reset`. Fixed the old single-tap-wipe expectation in `check_settings_actions` and `check_screen_geometry`/caps=0 disabled expectations.
- **Bluetooth / Wi-Fi scanning, busy sign, search results (#810 item 2).** Fake caps default 1/1 with radios off; explicit `hui_fake_set_radio_caps(0,0)` then restore `(1,1)` covers the disabled rows. Radio off is switch-only (no list/busy; list-area tap no-op; idle 60 frames clean). Switch-on starts the 12 s search: `Searching...` + busy sign visible; busy sign animates across frames (`BT scanning busy anim: dirty=3 presents=3 busy_diff=267 total_diff=267`, same 267/267 for Wi-Fi) with all changed pixels inside the 24x24 busy box; no result/action before the end (tap at a result row before 12 s is a no-op; `hui_fake_*_scan_ms()` near 12000 and only 300 ms later still scanning/Searching); after the fake tick reaches 12000 ms results appear and scan flags/remaining ms clear. BT header tap cancels scan and leaves empty `No devices` + `Tap Devices to scan` (busy sign gone; idle clean); BT radio off during scan and Wi-Fi off during scan clear scanning/ms and return to switch-only. Wi-Fi idle empty (saved networks forgotten) renders `No networks` + `Tap Networks to scan`. Tests use state/pixel text-width checks (`UI2_TS_*` widths on card rows) so the expected labels are verified, not just screen nonblank.
- **Bluetooth rows, pair-only, sorting/greying (#810 item 3).** After a finished scan the UI list is audio-first (`Nova Buds`, `Harbour Speaker`, then grey `Kite Phone`, `Work Laptop` with `ROW_OFF` title style). Audio row left tap pairs and connects (`Nova Buds`, `Connected, SBC`) with no `Bluetooth is busy` toast; the fake pair-auto-connect busy pattern is also checked at the data boundary (`hui_bt_pair` connects, an immediate same-frame `hui_bt_connect` returns `HUI_ERR_BUSY`). Audio=0 row left tap does nothing; its arrow opens detail with Connect disabled/`Not an audio device` (tap no-op) while `Forget Device`/`Sound Quality` remain present and Sound Quality opens. `bt_detail` audio Connect works without busy toast and shows Disconnect. Existing Wi-Fi keyboard checks preserved.
- **Status text + saved out-of-range Wi-Fi (#810 item 4).** Top Settings shows `Not Connected` (pixel width matches exactly, not Idle/On) for on+idle BT/Wi-Fi, device name/SSID when connected, and `Off` when off. BT connected/pairs sub `Connected, SBC`; Wi-Fi connected row shows `Connected` with signal bars. Wi-Fi scan results render `Home, Attic, Guest, Studio, Cabin` in strongest-first order; `Cabin` (rssi 0 saved, not seen) is last, draws **0** dark pixels in its signal-icon box, and its sub text width matches `Saved, not in range`; `Home` is `Saved` with signal bars. Pre-scan saved `Home`/`Cabin` both show rssi 0 with no signal bars and `Saved, not in range`.
- **General / Screen and Sleep wiring + removed rows (#810 item 5).** General rows 2–5 toggle only their own settings (`Keys with Screen Off`/`keys_screen_off`, `Headset Keys`/`headset_keys`, `Pause on Unplug`/`unplug_pause`, `Next Folder`/`folder_skip`) and render their labels; Resume opens the choice page (`launch.arg == HUI_SET_RESUME`, rows Off/Track/Track and position) and applies only Resume; Time row opens `UI2_SCR_TIME`. Screen and Sleep `Player Off` opens the `idle_off_min` slider page (`launch.arg == HUI_SET_IDLE_OFF_MIN`, left `Off`, right `120 min`, drag changes only idle_off_min to Off; old choice page/pref gone), `Charging Light` toggles only `HUI_SET_LED`, Sleep Timer still opens screen 32. Full-screen old `player_off`/`screen` states still render. Removed old Player Off choice labels are not present (slider page now); all previously-dead General key/time rows are actionable (no dead `Unavailable` rows for existing settings).
- **Date/time wheel page (`UI2_SCR_TIME`, internal id 45) (#810 item 5).** Verifies group/settings/bar ops, screen/current hooks, 24h (2-column hour/minute) and 12h (3 columns with AM/PM) renders, day/month/year wheel text, selection band lines in both panels, 24h vs 12h time-panel difference while date panel stays byte-identical. Interactions: 24h hour tap `00→01` + Save calls `hui_set_clock(1798765200)` (2027-01-01 01:00 UTC), toast `Time set`, pop; hour drag Save same instant; Cancel changes neither fake clock nor settings and no toast; 12h minute drag Save `00:59`; 12h AM→PM drag Save `12:00`; day/month/year taps Save `2028-02-02 00:00`; 24-Hour Time row pending + Save writes `clock_24h=0` keeping instant; Time Zone row opens `SM_TIMEZONE` (`launch.arg == tz_minutes`), slider drag changes only tz to +14h (840), back shifts the shown local time, Save writes `clock_24h=1`/`tz_minutes=840` and keeps the instant; test-state aliases `time/date_time/date_and_time/settings_time/time_wheel/time_page` open page 45 (`screen_current=-1`, title `Time`), and `time_12h/time_24h/time_zone` set/open correctly. Fake clock range/formatting is deterministic via the host fixed clock (`2027-01-01 00:00:01 UTC`).
- **General > Time row vs Time page clock agreement (claude follow-up after #833).** Added after the `ui2_app.cpp` clock fix: General Time row (`app.clock_buf`) and the Time wheel page are verified to agree for **24h ON + nonzero tz** (`tz_minutes=+330` -> row `05:30` and page hour `05`/minute `30`, date `1 January 2027`), **12h OFF** (`5:30 AM`, page hour `5`/minute `30`/`AM`), a **tz shift via setting** (`tz_minutes=-300` -> row `7:00 PM`, page `7 00 PM`, date `31 December 2026`; 24h ON -> row `19:00`, page `19 00`), with the row refreshing live while the General page stays open. Also forces the invalid-realtime fallback path (`halo_system_clock_valid()` false and `diag.clock_ok` false) and checks `hui_set_clock` refreshes the open row and page (`05:34` -> `18:07`; 12h `6:07 PM`), then restores the normal host clocks. Wheel label checks use bright-pixel bounding boxes inside each wheel cell (center/width against shipped font metrics), not just nonblank renders.
- **Every row-reachable settings page opened by tapping its row (#824).** Real finger path from Settings top → Sound / Screen and Sleep / Library / General → child pages: titles and owning `launch.arg`/action checked, and every actionable page change verified to land in exactly one setting id (`settings_only_changed` compares all 43 `HUI_SET_*` values). Covers BT/Wi-Fi switches, EQ, Digital Filter, Gain, Volume Limit, Balance, Gapless inline, Replay Gain, DSD (disabled options no-op), Screen Off, Player Off, Sleep Timer, Charging Light, Library Auto Scan + Scan Now→Rescan, General Language, Resume, Time, About, Diagnostics, Reset/Restart confirms. Direct-push `launch.arg=0` checks for catalogue-only setting pages without a row (`Gapless`, `Shuffle`, `Repeat`, `USB`) verify `state_enter()` derives the right setting (and disabled USB remains inert).
- **Stale-state handling in tests.** `settings_reset_clean()` now calls `hui_init()` (after restoring caps/reset-result) so fake paired devices, forgotten saved Wi-Fi seeds and radio flags do not leak between radio scenarios; radio kStates use `CFG_RADIO` cleanup after rendering so `bt_scanning`/`wifi_scan`/finished-result states do not affect later screens/pairs. `fake_restore_defaults()` also restores `hui_fake_set_reset_result(HUI_OK)` and `hui_fake_set_radio_caps(1,1)`.

New rendered states (+12, total 157 named states + 38 screens = 195 renders / 210 PNGs): `bt_results`, `bt_connected`, `bt_detail`, `wifi_results`, `wifi_connected` (static, radio cleaned after render); `settings_confirm_reset`, `settings_error_reset`, `resume`, `time_zone`, `time`, `time_12h`, `time_24h` (static/internal page 45); `bt_scanning` and `wifi_scan` are now marked live (busy sign animation, idle dirty=12/presents=12 each, damage 0/0). All PNGs are 360x480.

### R10.2 Exact final commands and outputs (Hyperion via `third_party/remote/run`, nice -n10)

Final reruns below are on the tree with claude's `ui2_app.cpp` clock fix and the new General-Time-row/page agreement checks.

Hosttest build + 20 same-dir cycles + 5 fresh-output-dir cycles:

```text
$ third_party/remote/run nice -n10 sh -c '...'
  patches 0001..0005 applied; only pre-existing vendor halo_draw.cpp HALO_INLINE warning
build.sh: compiled 29 sources for host
build.sh: compile-only: .../hibybuild-hosttest-r10-final/work/build/host/obj
build.sh: link .../hibybuild-hosttest-r10-final/work/halo-hosttest
hosttest_build_rc=0
cycle 1..20: rc=0 frames=51959 checks=6178 fails=0  (all 20 identical)
fresh 1..5:  rc=0 frames=51959 checks=6178 fails=0
```

Key final-run log lines (`.../hibybuild-hosttest-r10-final/run-20.log`):

```text
// bar kinds seen: light=37 dark=3 nofill=2 none=2
// NP blurred backdrop vs no-cover: side_diff=14968 top_diff=12650 bot_diff=24089
// NP side blur: avg_step=1.49 luma_range=28..75 (span=47)
// NP new art song: art 1001->1002 art_requests=1
// BT scanning busy anim: dirty=3 presents=3 busy_diff=267 total_diff=267
// WiFi scanning busy anim: dirty=3 presents=3 busy_diff=267 total_diff=267
// row centre Switch Off: ink_y=423..438 sum=861 want=863 (diff=-2) px=287
// row centre Replay Gain: ink_y=92..111 sum=203 want=201 (diff=2) px=334
// list loading delays 0..20: fast_no_flash=19 after300_text=2 white_frames=187 text_frames=3
all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0
states_rendered=195 pngs=210
damage: checks=2174 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=13323 static_states=199 static_dirty=0 live_states=19 live_dirty=19 live_presents=707
frames=51959 checks=6178 fails=0
```

Output validation: `.../hibybuild-hosttest-r10-final/out/` has 210 PNGs (`pngs.txt` 210 lines) + `run.log`; all 210 validated with the stdlib Python PNG reader (signature/CRC/IHDR 360x480 depth 8 colour 2, zlib inflate, raw length 480*(1+360*3), filter 0 each row): `pngs_txt=210 validated=210 bad=0 sizes={518983}`. New state renders included `state_settings_confirm_reset/error_reset`, `state_resume/time_zone`, `state_time/time_12h/time_24h`, `state_bt_results/bt_connected/bt_detail`, `state_wifi_results/wifi_connected`, and live `state_bt_scanning`/`state_wifi_scan`.

Required builds (final tree, Hyperion `nice -n10`):

```text
$ third_party/remote/run nice -n10 env HIBY_BUILD_DIR=.../hibybuild-r10-default \
    ./app/halo/port/build.sh all
build.sh: compiled 29 sources for host
build.sh: linked .../hibybuild-r10-default/host/halo_host
build.sh: compiled 29 sources for mips
build.sh: linked .../hibybuild-r10-default/mips/hibyui
default_rc=0
$ third_party/remote/run nice -n10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 \
    CORE_OUT=.../hibybuild-r10-core-final HIBY_BUILD_DIR=.../hibybuild-r10-corebuild-final \
    ./app/halo/port/build.sh all
build.sh: compiled 28 sources for host
build.sh: building app/core plain -> .../hibybuild-r10-core-final/plain/libcore.a
== plain: 262 objects, 8 programs
build.sh: linked .../hibybuild-r10-corebuild-final/host/halo_host
build.sh: compiled 28 sources for mips
build.sh: building app/core mips -> .../hibybuild-r10-core-final/mips/libcore.a
== mips: 262 objects, 8 programs
build.sh: linked .../hibybuild-r10-corebuild-final/mips/hibyui
core_rc=0
```

Both builds emitted only the pre-existing vendor `HALO_INLINE` warning. Strict single-file host compile of `hosttest.cpp` also returns rc=0 with only pre-existing unused-variable/function warnings (none from the round-10 additions).

### R10.3 Limits / gaps

- Host-only as before: no device/adb/emulator, no on-device timing, no physical touch, no audio, no commit/push.
- `HIBY_CORE=1` was compile/link verified through a fresh scratch core output; hosttest itself ran on the fake data provider, not the core adapter. Reset success was verified through `hui_settings_reset()` fake return plus UI refresh/toast; actual core `pl_settings_reset` persistence was not executed.
- Text labels are verified by pixel ink bounding widths against the shipped font metrics plus row/tap behavior, not an OCR pass. Dialog labels/geometry use card-box/region diff and existing dialog geometry; no separate mock exists for the new Reset dialog or Time wheel page.
- Wi-Fi “done + empty” after a **completed** search is not reachable with the current fixed fake seed (a completed scan always yields the seeded networks); hosttest covers idle empty `No networks` after forgetting saved networks (scanning false, list empty) and BT cancel-empty `No devices`. Busy animation dirty counts are checked for both radios; live `bt_scanning`/`wifi_scan` kStates intentionally show idle dirty=12/presents=12 while the search runs (damage remains 0/0).
- All row-reachable settings pages were opened by real row taps; catalogue pages without any Settings row (`Shuffle`, `Repeat`, `Gapless` page, `USB`, `Storage`) were verified by direct push/`state_enter` arg checks and existing catalogue renders, not by tapping a non-existent row. Time wheel interaction covers hour tap/drag, 12h minute/AM-PM drag, day/month/year taps, 24h switch, timezone slider, Save/Cancel, and aliases; exhaustive wrap/leap-year boundary combinations were not enumerated.
- Parallel agents' working-tree edits (`ui2/*`, `halo_ui_data*`, `app/core/services/*`) were present during final runs; this role edited only `app/halo/port/hosttest/hosttest.cpp` and this report.

# R11. Round 11 hosttest coverage and exact final runs (#840, #889/#890 keyboard addendum)

Owner: `ui2-r11-hosttest`. Date: 2027-01-02. Base HEAD `aa6199e` plus the
round-11 working-tree edits (app/library/now/fake/keyboard/settings/home) and
claude's concurrent `app/core` edits. Files written by this role only:
`app/halo/port/hosttest/hosttest.cpp` and this report (`hosttest/build.sh`,
`png.h` and every UI/data/core/vendor/build/assets/doc file were not edited).
No commit/push, no device/adb/emulator/flashing, no Apple art/fonts/screenshots,
no GPL/LGPL, no private/secrets. Only fake seed names (`Attic`, `Home`,
`Test Network`) appear in keyboard tests/report.

Labels: **verified/measured** = ran on Hyperion or this host; **observed** =
read in source/reports; **not run** = not exercised on the player.

## R11.1 What the harness now covers

Preserved every round 1-10 contract (38 catalogue screens, 157 named states =
195 renders, 210 PNGs, all-pairs 1406, render/damage/idle, widgets/draw/art,
motion, delayed answers, etc.). No new named states/PNGs were added and no
existing check was removed; expectations intentionally updated for S4/S7 and
the 3-page keyboard cycle.

- **Blank first page (#840 item 1).** Fresh Music Menu taps to Songs (y=320)
  for delay frames 0..4 and to Artists (y=192) for delay 2, plus a Home ->
  Playlists zoom tap for delay 2. Uses `ui2_app_test_transition_pending()`,
  `_push_wait()`, `_transition_tap_ms()`, `_transition_wait_ms()` and the
  existing transition hooks. Delay 0 starts PUSH on the tap tick (0 pending
  frames); delays 1..4 wait exactly 1..4 pending frames on the parent (settings
  stack top is the child, parent kept blue tapped row with `pressed_row` 3/4/2,
  outside-row pixels unchanged across wait frames, `wait_ms == halo_ms -
  tap_ms` and `<80`). Every one of the 17 PUSH frames has `list.answered`, its
  kept child (`ui2_keep_B`) rows y>=38 pixel-identical to the immediate child
  reference (real row content, no white loading rows), kept parent blue row
  preserved, framebuffer equal to the parent/child kept-page blit for the
  computed ease `s=1-(1-t)^2`, and `trans_mode`/`pressed_row` correct; after
  finish parent `pressed_row==-1`, final screen equals the immediate reference,
  damage/idle clean. Deadline delay 8: pending 5 frames, max wait 66 ms, slide
  returns at 83 ms; first slide frame kept child has loading rows (dark text ink
  <60, differs from reference >5000), slide 17 frames, final rows equal
  reference. Cancel paths while pending (delay 20): `ui2_nav_pop` restores the
  parent pixels/title; `ui2_nav_home` clears to Home; new `ui2_nav_push` cancels
  old wait and clears the old parent pressed row; `halo_music_ui_screen_show(0)`
  reset clears to Home; no late slide after 20 frames. `ui2_app_test_set_transitions(0)`
  while pending jumps to the child immediately; transitions-off fresh tap shows
  the child on the tap tick with parent pressed cleared and no PUSH frames;
  turning transitions back on for later checks.
- **Late covers (#840 item 1 cover rule).** With fake delay 8 and cleared
  fake/app art caches, Albums first album row (y96) and Artists row 0 (y32, bar
  shadow rows 32..37 excluded) answer at frame 8, show the shipped `cover_64`
  picture pixel-exact for exactly 8 frames (cols 0..62, never blank/white), then
  update at frame 16 to the real `ui2_cover_get(...,64)` pixels and stay stable.
  Album page opened with `art=0` (`album_page`) header (16,50) shows shipped
  `cover_120` at frames 8..15 then real art at frame 16. `hui_fake_set_art_unavailable(1)`
  keeps rows and header on the shipped default record every checked frame (no
  real art, no blank). The library 12-album/200-song scroll case checks every
  visible cover cell during 10 drag frames + before/after has >1000 non-white
  pixels (no blank square). Row cache invalidation is proved by the pixel
  change + `damage_check()` 0/0 + 10-frame idle clean after arrival.
- **Sort order / letters (#840 item 2).** `hui_fake_set_sort_test_tracks(1)`
  checked at data level for Songs/Artists/Albums, ascending and
  `HUI_SORT_NAME_DOWN`: exact 18-title order (Aerial, Ångström, APPLE, Apple,
  apple, eclair, Éclair, Zebra, !Bang, (Intro), 1 One, 01 Zero, 2 Track,
  10 Track, 100 Hundred, Дом, Яблоко, 月光), per-row letters, exact reverse on
  down, `hui_list_letter` A=0/E=5/Z=7/#=8/M=-1/B=-1/lowercase a=-1 on up,
  #=0/A=13/M=-1 on down; UI rows show Aerial top on Artists/Albums/Songs (with
  All Songs/Shuffle rows intact). Index strip pop-up tested on
  `artists_index`/`albums_index`/`songs_index` with drag to top, tap y45, drag
  to bottom y479 and tap y479: rail char `A`/`S`/`#`, dark tile + bright glyph
  ink counts (A ~7025-7033, S 7317, # ~7015-7336 dark ~12k), scroll top=32 or
  bottom expected, last data row 月光/# visible with ink. Reset
  (`hui_fake_set_sort_test_tracks(0)`) restores default 56 songs / 6 artists /
  6 albums, top Aerial Lines (A), last Zebra Skies (Z), `hui_list_letter('#')==-1`,
  and seeded Songs re-renders.
- **312 art (#840 item 3).** Fake checks: 312 immediate returns pixels/pending
  0; delayed returns NULL/pending 1, repeat keeps one pending but counts calls;
  due tick clears pending, emits `HUI_EV_ART id/312`, cached read succeeds;
  unavailable returns NULL/pending 0 and counts 1. NP old-cover case: choose a
  new track with different art (track info immediate via delay 0, then delay 20,
  paused), first frame requests exactly 1 art (312), `hui_art_pending(312)=1`,
  pending 240/360=0, old cover and side panels pixel-identical; 19 waiting
  frames keep request count 1 and old pixels; decode frame requests total 2,
  cover changes and interior (1..310) equals 312 source pixels exactly; idle
  frames 0 reads/0 pixel change. Startup no-old-cover with cached 240 + delayed
  312: first frame one 312 request, 240 placeholder pixels exact for 4 frames,
  then 312 exact upgrade once (total requests 2). Stock both-pending startup
  (312+240 delay 5): enter requests 2, wait 0 extra, decode frame total 3 (312
  only; 240 never fetched even after its late event). Fallback tests using app
  cache preload + fake unavailable: 312 fail -> 240 stretched pixels exact
  (requests 1); 312+240 fail -> 360 stretched exact (requests 2); all fail ->
  default record matching `now_playing_no_cover` (requests 3, pending clear).
  No-cover/no-track clear old cover region (>20k px change) and no-track cover
  equals default record region; damage/idle clean.
- **S1 toast.** Direct push check: `toast_until_ms - halo_ms() == 2000`;
  second push queues (`qn=1`, active stays first); overlay pixels present after
  first frame and at elapsed 1900 ms; fade starts at 2000 ms (anim drops below 1,
  6 fade frames); second starts at 2083 ms and is gone 2084 ms later (~125
  frames); Home restored, damage/idle clean; queue cap 4 drops oldest in order
  (T3..T6). Existing 2 s auto-dismiss checks and comments updated.
- **S2 Home dots.** Slow 0->1 and 1->0 swipes (20 drag frames + hold/release):
  dot stays old on every drag and release frame while `pager.page` is the target
  and `off` is still moving (including off<1.0>,<0.0>), flips only when
  `|off - page| < 0.0015` at rest (flip frame log off=1.0000 / 0.0000); partial
  drag snaps back keeping page-0 dot; damage/idle clean.
- **S3 back swipe.** Albums swipe 40->340 (dx300, rem60): `trans_start_dx=300`,
  `trans_dur=0.1333`, 8 POP frames with constant linear step 0.125, settles
  Home; 40->300 (dx260, rem100): `trans_dur=0.2000` cap, 13 POP frames step
  0.0833, settles Home; damage/idle clean.
- **S5 lyrics quad-out.** Paused `now_playing_lyrics`, pre-idle 5/5 clean,
  `hui_seek(12500)` 0->1: shifts vs settled rest measured 34 27 21 15 11 7 4 2
  0 0 px, 10 dirty frames, settled frame equals post-idle frame, post-idle
  5 bands clean; backward `hui_seek(0)` shifts -34 -27 -21 -15 -10 -7 -4 -2
  0 0; damage/idle clean.
- **S4/S6/S7 settings.** Player Off page labels at baseline 86 (`Off` x17..39,
  `120 min` x287..342, header `5 min` then `Off` after drag) with width/ink
  boxes; Time Zone page labels at baseline 86 (`UTC-12:00` x18..97,
  `UTC+14:00` x257..342) and header `UTC+00:00` full right-aligned (width 83,
  x260..342, max_w 140), all clear of knob row; BT codec choice row 0 ink
  width ~101 px matches `Automatic` (not old `Auto` 47 px), row 1 selection
  changes only `bt_codec`. Time wheel `check_time_wheel_render` updated to the
  53 px band: row diffs at time 65/64 and 117/118, date 181/180 and 233/234,
  exact RGB565 rows 65/66/91/92/116/117/118/119 and +116 date, upper/lower
  gradient variation, hard step, shadow pair, clip x18..341; existing text
  boxes 77..105/193..221 still pass.
- **Keyboard addendum (#889/#890).** Hook geometry on all 3 pages: counts
  32/33/33, zero pairwise rect overlaps, zero out-of-screen keys, unique codes,
  `key_at` agrees at center and three corners of every rect and returns -1 in
  white area/invalid page. (a) Shift off/on A label ink 79 px y348..358 vs
  105 px y344..358, all letter rows change 5215 px, Shift key lit diff 1702 px
  while latched; typing A then B gives `Ab`, unshifted H gives `h`, Shift/label
  return to off/lowercase after one letter. (b) 3-page cycle 0->1->2->0 via
  code 202, labels change >20 px each step, @ . : 1 and ? and z type exactly
  `@.:1?z`, erase works, page1/2 have no Shift key, page cycle clears latched
  Shift and typing yields lowercase `a`. Existing round-8 search typing updated
  from 2-tap toggle to 3-tap cycle and still produces query `har `. (c)/(d)
  `wifi_keyboard` opens with page title/heading fake `Attic`, icon `sign_lock`
  (sprite opaque/matched 114/106 vs search sign_find 85/53; icon box differs
  from search magnifier), hint `Enter the Wi-Fi password` centered baseline
  204 (white-area ink 1424 px, lower y220..275 ink 0), heading centered baseline
  172, top bar differs from `wifi_results` >100 px; Cancel restores exact
  `wifi_results` pixels/title/icon/heading/hint; secured row tap at (180,240)
  opens same page and Cancel restores exact list pixels; Done after `a` closes,
  restores Wi-Fi title/icon/hint and connects fake `Attic`
  (`services.wifi=CONNECTED`, ssid Attic); bar back after open, `ui2_nav_back(false)`
  leave and reset clear keyboard/title; search magnifier present and icon/
  heading setters ignored pixel-for-pixel on Search; playlist rename shows no
  search magnifier (sign_find opaque/matched 85/1 vs search 85/53). No real
  network names/passwords used.

## R11.2 Exact final commands and outputs (Hyperion via `third_party/remote/run`, nice -n10)

Final tree: HEAD `aa6199e` + current working-tree edits (including concurrent
`app/core` changes). Scratch base:
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/`;
remote mirror `/Users/umang/hyp-build/scratch/...`.

### Hosttest build + 10 same-directory cycles + 3 fresh output directories

```text
$ third_party/remote/run nice -n10 sh -c '... hosttest/build.sh;
    for i in 1..10: halo-hosttest $BASE/out > $BASE/run-same-$i.log;
    for f in 1..3: halo-hosttest /tmp/r11-hosttest-fresh-$f > $BASE/run-fresh-$f.log;
    validate PNGs with stdlib Python ...'
  patch 0001-thick-arc-edge.patch .. patch 0005-glyph-fallback.patch applied
  ... halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined (pre-existing vendor only)
build.sh: compiled 29 sources for host
build.sh: compile-only: .../hibybuild-hosttest-r11-final/build/host/obj
build.sh: linked .../hibybuild-hosttest-r11-final/work/halo-hosttest
hosttest_build_rc=0
cycle 1..10: rc=0  states_rendered=195 pngs=210
  damage: checks=2226 total_shadow_mismatch=0 total_fb_mismatch=0
  idle: frames=13598 static_states=225 static_dirty=0 live_states=19
        live_dirty=19 live_presents=707
  frames=54784 checks=8760 fails=0        (all 10 identical)
fresh 1..3:  rc=0  states_rendered=195 pngs=210
  damage: checks=2226 total_shadow_mismatch=0 total_fb_mismatch=0
  idle: frames=13598 static_states=225 static_dirty=0 live_states=19
        live_dirty=19 live_presents=707
  frames=54784 checks=8760 fails=0
same_log_sha_unique=1
png_validated=210 bad=0  (all 518,983 B, 360x480 RGB8)
```

All 10 same-directory logs are byte-identical (SHA-256 unique count 1); fresh
logs differ only by output paths and have identical counts. Output files:
`.../hibybuild-hosttest-r11-final/out/` (210 PNGs, `pngs.txt` 210 lines,
`run-same-1.log` .. `run-same-10.log`), `run-fresh-{1,2,3}.log`,
`build.log`; summary log lines:

```text
// ROUND 11 key log lines (same in every cycle)
// push deadline delay8: pending_frames=5 max_wait=66 slide_at=83 ms
// covers Albums delayed art delay8: answered=8 default_frames=8 real_at=16 art=1006
// covers Artists delayed art delay8: answered=8 default_frames=8 real_at=16 art=2003
// covers album header delay8: answered=8 default_frames=8 real_at=16 art=1006
// index tile artists_index 'A': dark=12104 glyph_ink=7033
// index tile artists_index '#': dark=12117 glyph_ink=7023
// index tile albums_index 'A': dark=12124 glyph_ink=7025
// index tile albums_index '#': dark=12137 glyph_ink=7015
// index tile songs_index 'S': dark=12068 glyph_ink=7317
// index tile songs_index '#': dark=12066 glyph_ink=7336
// NP 312 old-cover wait: wait_frames=19 total_snap_requests=2
// NP 312 startup placeholder: wait_frames=4 requests=2
// NP 312 startup both-pending: wait_frames=4 requests=3
// toast timing: frame1=0 at1900=1900ms fade_start=2000ms (frames=6)
// toast timing: fade_start=2000 switch=2083 ms (waited 5 frames)
// toast timing: second gone after 2084 ms (125 frames)
// home dots 0->1: drag_frames=20 release_frames_to_flip=14 off=1.0000
// home dots 1->0: release_frames_to_flip=14 off=0.0000
// back swipe 60px remainder: start_dx=300.0 trans_dur=0.1333 expected 0.1333
// back swipe 60px remainder: pop_frames=8 min_step=0.1250 max_step=0.1250
// back swipe 100px remainder cap: start_dx=260.0 trans_dur=0.2000 expected 0.2000
// back swipe 100px remainder cap: pop_frames=13 min_step=0.0833 max_step=0.0833
// lyrics forward 0->1 shifts: 34 27 21 15 11 7 4 2 0 0 (bands 30..30)
// lyrics backward 1->0 shifts: -34 -27 -21 -15 -10 -7 -4 -2 0 0 (bands 30..30)
// keyboard pages=3
// keyboard page 0: keys=32 overlap=0 outside=0 key_at_bad=0
// keyboard page 1: keys=33 overlap=0 outside=0 key_at_bad=0
// keyboard page 2: keys=33 overlap=0 outside=0 key_at_bad=0
// keyboard search sign_find: opaque=85 matched=53
// keyboard shift: A ink off=79 (y348..358) on=105 (y344..358) letters_diff=5215 shift_diff=1702
// wifi keyboard sign_lock: opaque=114 matched=106
// wifi keyboard white area ink=1424 lower_rows_ink=0
// playlist rename sign_find: opaque=85 matched=1 (search matched=53)
states=157 (catalogue=38, named=157; 195 renders, 210 PNGs)
UI-FINDING: ui2_dim_page_buf ignores nonzero x0/y0 (writes at 0,0; app only calls 0,0 full-screen)
```

The only `UI-FINDING` log line is the existing round-7/8 widget note (not a
round-11 regression); no failure lines were emitted.

### Required builds (fresh scratch outputs, Hyperion, nice -n10)

```text
$ third_party/remote/run nice -n10 env \
    HIBY_BUILD_DIR=/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-hosttest-r11-default \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor halo_draw.cpp HALO_INLINE warning
build.sh: compiled 29 sources for host
build.sh: linked .../hibybuild-hosttest-r11-default/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 29 sources for mips
build.sh: linked .../hibybuild-hosttest-r11-default/mips/hibyui
default_rc=0

$ third_party/remote/run nice -n10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 \
    CORE_OUT=.../claude/hibybuild-hosttest-r11-core \
    HIBY_BUILD_DIR=.../claude/hibybuild-hosttest-r11-corebuild \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor HALO_INLINE warning
build.sh: compiled 28 sources for host
build.sh: building app/core plain -> .../hibybuild-hosttest-r11-core/plain/libcore.a
== plain: 262 objects, 8 programs
build.sh: linked .../hibybuild-hosttest-r11-corebuild/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 28 sources for mips
build.sh: building app/core mips -> .../hibybuild-hosttest-r11-core/mips/libcore.a
== mips: 262 objects, 8 programs
build.sh: linked .../hibybuild-hosttest-r11-corebuild/mips/hibyui
core_rc=0
```

Strict single-file host syntax check of `hosttest.cpp` (`-Wall -Wextra
-Wpedantic`) returns rc=0 with only the 16 pre-existing unused-variable/function
warnings (none from the round-11 additions); `git diff --check` is clean.

## R11.3 Limits / gaps

- Host-only: no device/adb/emulator, no on-device timing, no physical touch,
  no audio, no commit/push. Hosttest ran on the fake data provider; the
  `HIBY_CORE=1` build was compiled/linked only (core adapter not run under
  hosttest).
- Stock fake has no per-size art failure or negative `HUI_EV_ART` hook. The
  312-unavailable fallback checks simulate selective failure by preloading the
  fallback size into the app cover cache while `hui_fake_set_art_unavailable(1)`
  makes the other sizes fail; the negative-event path is implemented by the now
  module and covered by its temp harness, not by this repo fake. Staged
  240-before-312 startup is likewise exercised with cached 240 + delayed 312;
  the stock both-pending case verifies 312-first/no-240-fetch.
- Index-tile glyph checks use tile/glyph pixel counts plus rail-char and row
  data verification (an exact whole-tile wref comparison is not used because
  the glass tile composites over the page background).
- Keyboard checks use the canonical geometry hooks (`rects`/`key_at`) for
  overlap/bounds and rendered pixel checks for lowercase/uppercase/shift-lit/
  lock/heading/hint; no real Wi-Fi SSIDs or passwords are used. Docs/tests use
  fake names only.
- Concurrent `app/core` edits were present and built in fresh scratch
  `core`/`corebuild`; hosttest itself did not exercise the core provider (fake
  provider only). All rows in the safe-fix/label checks are pixel-ink width
  checks against shipped fonts, not OCR.
- This role edited only `app/halo/port/hosttest/hosttest.cpp` and this report;
  UI/data/core/vendor/build/assets/docs files remain the other owners' work.

## R12. Round 12 hosttest coverage, exact final runs and gaps

Owner: `ui2-r12-hosttest`. Files written (only these): `app/halo/port/hosttest/hosttest.cpp`
and this report. Base: current round-12 working tree (task base HEAD `76111de`;
tree later moved to `4b9eb40` by concurrent docs commits; hosttest and all app work
files were present). No commit/push, no device/adb/emulator, no edits to UI/data/
core/vendor/build/assets/docs. Labels: **measured** = ran on Hyperion via
`third_party/remote/run`; **observed** = read in source/contract; **not run** =
not exercised on the player.

### R12.1 What the harness now covers

Preserved all existing coverage (38 catalogue screens, all old checks and
expectations except the legitimate round-12 changes below). Added 17 named
states (named states 157 -> **174**, renders 195 -> **212**, PNGs 210 -> **227**):
`now_playing_airplay`, `now_playing_dlna`, `now_playing_usb_dac`,
`now_playing_airplay_controls`, `now_playing_dlna_controls`,
`now_playing_usb_dac_controls`, `now_playing_live_long`,
`now_playing_long_title`, `queue_menu`, `queue_menu_playlist`,
`queue_song_info`, `sound_bottom`, `stereo_width`, `speed`, `fade_on_skip`,
`listening_sliders`, `tone_slider`. Live-fixture states clear the fake live
snapshot after their render; the long-title state stops/clears local playback
after its render. Existing tests updated only where the contract changed:
AirPlay/DLNA grey/no-op checks -> real switches/Off status; Wi-Fi/BT row
positions -> sorted fixed 3-row viewport and inner scroll; Wi-Fi keyboard Attic
row tap y240 -> y303; Sound disabled-row tap y380 -> active slider/tone row;
BT fixed Sound Quality sub follows codec ("Automatic" unconnected, "SBC"
connected).

Measured round-12 coverage (all passing):

1. **AirPlay/DLNA real switches (Settings Wi-Fi page).** Defs `airplay_on` /
   `dlna_on`, toggle 0/1 default off, disabled=0, no note; default fake caps
   wifi/airplay/dlna 1/1/1; fixed card rows y346/410, title baselines 373/437,
   status baselines 396/460, labels `AirPlay`/`DLNA`; default `Off`; taps
   x8..351 on y346..409 / y410..473 change only that setting via
   `ui2_apply_setting` (snapshot-all + `hui_setting_get`; fake emits
   `HUI_EV_SETTING`/`HUI_EV_SERVICES`; core `CFG_AIRPLAY_ON`/`CFG_DLNA_ON`
   mapping verified by data report/core build, not executed by hosttest).
   Statuses measured: Wi-Fi on idle + on -> `Needs Wi-Fi`; connect Home ->
   `Ready as R3PRO`; fake AirPlay/DLNA playing -> `Playing`; paused/clear ->
   `Ready as R3PRO`; `Starting...` and `Unavailable` via held one-frame
   service/cap snapshots; `hui_settings_reset()` clears both settings/flags and
   rows return `Off`; `hui_fake_set_radio_caps(1,0)` makes all three caps 0
   and keeps the old single disabled Wi-Fi row, restoring `(1,1)` restores
   the list. Old round-10 grey `Unavailable`/no-op expectations replaced.

2. **Wi-Fi/BT stable sorting + fixed 3-row viewport.** Wi-Fi fake scan sorted
   top3 Home y143 (saved, bars), Cabin y207 (`Saved, not in range`, 0 bars),
   Attic y271; inner drag top1 -> Cabin/Attic/Guest, top2 -> Attic/Guest/Studio
   (max n-3=2, clamped); fixed AirPlay/DLNA card verified at every scroll and
   placeholder/empty/scanning state (y373/396/437/460 unchanged); drag release
   never taps (Home would connect); tap maps top+visible (top1 row1 -> Attic
   password keyboard; Cancel resets top0; top1 row0 -> saved Cabin connects and
   resets top0, connected tier first); `wifi_connected` Home connected row0;
   placeholders remain y143; radio-off unchanged (old tests). Bluetooth sorted
   initial Nova row0, Harbour row1, Kite row2 grey (`UI2_TS_ROW_OFF`, min luma
   >110 vs normal dark <80, left tap no-op, arrow opens detail), Work Laptop
   row3 only after inner scroll1; top clamp at1; top1 row0 tap connects Harbour
   and resets top0; paired/disconnected Nova + connected Harbour -> Harbour row0,
   Nova row1 `Paired`, Kite row2 grey; fixed Sound Quality card baseline 373 /
   sub 396 (`Automatic` then `SBC` when connected) and centered footer
   `Visible as HiBy R3 Pro` baseline 434 at scroll and scanning. Old row-y
   checks updated. Stable tie order is observed in source; no equal-RSSI seed
   exists to exercise it (gap).

3. **External-source Now Playing (AirPlay/DLNA/USB DAC).** Fake hooks
   `hui_fake_set_live_info`/`hui_fake_clear_live` + settle tick drive
   `app.live`; fixtures/aliases tested: `now_playing_live`/`np_live`/
   `now_playing_external`, `now_playing_airplay`/`np_airplay`,
   `now_playing_dlna`/`np_dlna`, `now_playing_usb_dac`/`now_playing_usb`/
   `np_usb_dac`, controls and long aliases. Measured: source-name title
   (`AirPlay`/`DLNA`/`USB DAC`), sub priority artist – title, title, artist,
   format, `Playing`/`Paused` (widths checked against shipped font metrics),
   cover/backdrop x24..336 y76..387 pixel-equal to `now_playing_no_cover`
   (0 px); transport ink AirPlay/USB/stock-caps DLNA 0/603/0 and can_pause=0
   or caps=0 0/0/0; hidden prev/next taps and unsupported hold-seek change no
   pixels and leave local track/index/position unchanged after clearing live;
   controls overlay top format or `Playing`/`Paused`, AirPlay elapsed only /
   no scrubber (press `test_scrubbing=0`), DLNA time elapsed+remaining,
   icon-row ink 0 and taps inert, scrubber ink 794, press starts scrubbing,
   release ends; DLNA can_seek=0 and duration=-1 draw no scrubber and press
   inert; volume drag changes volume with live source unchanged; live end
   restores local cover (>20,000 px vs live, 0 px vs pre-live cover) and
   no-track end equals `now_playing_no_track` (0 px); static live idle 30f clean.
   Home with live has no new strip (pixels y>=32 identical and bar x0..280
   identical) and the Now Playing icon opens the live page; Music Menu row 0
   shows live title/sub/mark, metadata change redraws, empty metadata shows
   `Playing`/`Paused` with mark only while playing, USB row tap opens live NP,
   clear returns grey no-mark no-op; live bar play sign visible (opaque 60 /
   matched 48) and tap opens Now Playing, paused sign hidden (matched 0) and
   tap inert. Note: UI honors `can_prev`/`can_next` flags; stock-like caps=0
   hidden/inert checked manually for all three sources (the `now_playing_dlna`
   fixture, per its contract, sets all caps 1).

4. **Long-title/subtitle marquee.** local long title width 529, dist 193;
   first move 117 frames after settle (2.0 s hold including 5 settle frames),
   pre-move dirty 0; 193 changed frames for 193 px offsets, every change a
   whole-pixel left shift, no changes outside strip x12..347, 0 dirty frames
   without offset change; slide rate 40.00 px/s, last slide frame 405, end
   hold 120 frames, jump back at frame 525, jump dirty, post-jump 100 frames
   idle with pixels equal initial; damage parity 0. Finger held 60 frames
   freezes pixels; release resumes same phase (delta 0 px). Short title/sub
   (widths <=336) idle 200 frames dirty 0 / pixels identical; paused long
   title animates; live long subtitle width 746 dist 410, first move 117,
   title band y33..54 and outside strip unchanged over 150 frames; aliases
   `np_long_title`/`now_playing_long_title` and `np_live_long_subtitle`/
   `now_playing_live_long` render screen 17. Existing cover/backdrop/312 flow
   checks still pass.

5. **Queue menu placeholders + Song Info.** Queue menu 6 labels verified;
   option 2 opens Add to Playlist chooser with header, sorted playlist rows
   Focus/Late Night/Road Trip/Sunday Morning; select row0 adds queue row0 song
   to playlist (count +1, exact song id), toast `Added to playlist`, menu
   closes, after 150 frames pixels equal Queue baseline; Cancel and
   header/outside close with no add and exact baseline; Loading... -> names
   with delay 5 frames; empty playlists shows grey `No Playlists`, row tap
   closes without add; existing Play Next (`Playing next`, count+1), Add to
   Queue (`Added to queue`, count+1), Favourite (toggles), Go to Album (page
   38) checked. Song Info (`queue_song_info`/`song_info`): screen 16, page 16,
   top launch.mode 5, depth +1, header Song Info + track title; simulated facts
   layout content_h 966, max_scroll 626, Path wraps 2 lines; scrolling in
   200 px 1:1 steps shows all 14 labels (Title..Path) and wrapped Format/Path
   values; opaque header y32..75 and footer y424..479 pixel-identical; bottom
   clamp stable; Close, bar back and menu option 5 return exact Queue baseline
   (0 px). UI finding below for translucent shadow rows y76..83.

6. **Sound rows 8..11 + Listening Sliders.** First screen rows 0..7 and card
   groups unchanged; `sound_bottom` rows y144/208/272/336/400 are real normal
   dark rows (no grey Unavailable): Stereo Width 100%, Listening Sliders
   Off/On, Speed 100%, Fade on Skip Off/N ms; row taps open mode 18/19 and
   back returns Sound. Sliders: Stereo Width 0..200 % (drag writes only
   HUI_SET_WIDTH, header 100%/200%/0%); Speed 50..200 % (50%/200%);
   Fade on Skip 0..3000 step 100 (`Off`, `3000 ms`, mid value multiple of 100,
   no double space); tone page mode 19 row0 toggle (only HUI_SET_TONE_ON) plus
   10 labels Temperature..Air numeric subs; bottom scroll shows Sibilance
   Low/High/Impulse/Air; Air row opens HUI_SET_TONE_9, drag writes 200/-200
   plain signed int, back returns Listening Sliders then Sound. Settings
   values reflected on Sound rows (150%, On, 125%, 500 ms). All state aliases
   verified: `sound_bottom`/`sound_end`/`settings_sound_bottom` pixel-equal
   Sound mode 10; `stereo_width`/`sound_width`/`width`; `speed`/`sound_speed`;
   `fade_on_skip`/`fade_ms`/`sound_fade`; `listening_sliders`/`tone`/`tone_page`;
   `tone_slider`/`tone_temperature`. Actual drag-scroll on Sound still works
   and the old dead-band tap now opens a real slider/tone page and returns.

7. **Filtered Albums All Songs bug.** Plain Albums: All Songs subtitle ink
   matches `56 songs`, tap opens Songs query/launch `SONGS/0`, list.count 57,
   56 rows identical to direct whole-library query. Artists -> Mira Lakes
   filtered Albums: query/launch `ARTISTS/<id>`, All Songs subtitle `10 songs`
   (band differs >20 px from plain `56 songs`), actual rows 1 (Paper Lanterns),
   list.count 2; tap All Songs opens Songs `ARTISTS/<id>`, list.count 11,
   10 rows id/title/subtitle equal direct query; back/reopen keeps 10 songs;
   filtered album row still opens ALBUM_PAGE with `ALBUMS/<Paper Lanterns id>`
   and 10 rows; `HUI_EV_LIBRARY` (favorite) keeps `10 songs` and 10 artist rows;
   delayed aux (delay 8, transitions off) at ~50 ms shows no subtitle ink, at
   ~300 ms redraw shows `10 songs` and All Songs 10 rows. Album Artists first
   row -> `ALBUM_ARTISTS/<id>`, subtitle/All Songs match direct count/rows;
   catalogue Genres row still opens Songs filtered `GENRES/<Indie Folk id>`
   (10 rows); explicit Genres-filtered Albums launch shows `10 songs`, opens
   Songs `GENRES/<id>` 10 rows; explicit Composers-filtered Albums launch
   subtitle `0 songs` (not 56), All Songs opens `COMPOSERS/4242` with 0 rows
   (fake has no composer data/albums query is unfiltered: documented gap).
   Full-redraw parity and 20-frame idle clean on filtered Songs.

### R12.2 Exact final commands and outputs (Hyperion via `third_party/remote/run`, nice -n10)

Final tree: HEAD `4b9eb40` + current round-12 working tree (only hosttest/report
edited by this role). Scratch base:
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/` (remote mirror
`/Users/umang/hyp-build/scratch/...`).

Hosttest build + 10 same-dir cycles + 3 fresh output dirs + PNG validation:

```text
$ third_party/remote/run nice -n10 env \
    HIBY_HOSTTEST_WORK=.../claude/hibybuild-hosttest-r12-final/work \
    HIBY_BUILD_DIR=.../claude/hibybuild-hosttest-r12-final/work/build \
    sh -c './app/halo/port/hosttest/build.sh; 10 cycles -> out; 3 fresh dirs; validate PNGs'
  patches 0001..0005; only pre-existing vendor halo_draw.cpp HALO_INLINE warning
build.sh: compiled 29 sources for host
build.sh: linked .../hibybuild-hosttest-r12-final/work/halo-hosttest
hosttest_build_rc=0
cycle 1..10: rc=0 states_rendered=212 pngs=227
  damage: checks=2265 total_shadow_mismatch=0 total_fb_mismatch=0
  idle: frames=14878 static_states=238 static_dirty=0 live_states=27
        live_dirty=19 live_presents=707
  frames=61030 checks=9938 fails=0       (all 10 identical)
fresh 1..3: rc=0 states_rendered=212 pngs=227
  damage: checks=2265 total_shadow_mismatch=0 total_fb_mismatch=0
  idle: frames=14878 static_states=238 static_dirty=0 live_states=27
        live_dirty=19 live_presents=707
  frames=61030 checks=9938 fails=0
same_log_sha_unique=1
png_validated=227 bad=0 min_size=518983 max_size=518983
manifest_lines=227
states=174 (catalogue=38, named=174; 212 renders, 227 PNGs)
```

Key measured log lines (identical in every cycle):

```text
// live NP AirPlay transport ink L/C/R=0/603/0
// live NP USB DAC transport ink L/C/R=0/603/0
// live NP caps(prev0,pause1,next0) kind=2/3/1 transport ink L/C/R=0/603/0
// live NP can_pause0 transport ink L/C/R=0/0/0
// live DLNA controls icon row ink=0 scrubber ink=794
// Music Menu live mark box non-bg ink=96 (base diff=132)
// live bar play sign: opaque=60 matched=48
// marquee title width=529 dist=193
// marquee first change after 117 frames (expected ~117 after settle), pre-dirty=0
// marquee: changes=193 last_slide=405 return=525 rate=40.00 px/s hold_after=120 frames
// marquee freeze 60f: resume shift delta=0 (bad=0)
// live long subtitle width=746 dist=410
// live long subtitle first move=117 changes=23 bad=0
// Song Info layout content_h=966 max_scroll=626 path_lines=2
UI-FINDING: Song Info translucent bar shadow y76..83 shows scrolled facts (264 px, rows 76..83, scroll=626)
UI-FINDING: ui2_dim_page_buf ignores nonzero x0/y0 (writes at 0,0; app only calls 0,0 full-screen)
```

Required builds (fresh scratch outputs, Hyperion, nice -n10):

```text
$ third_party/remote/run nice -n10 env \
    HIBY_BUILD_DIR=.../claude/hibybuild-hosttest-r12-default-final \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor HALO_INLINE warning
build.sh: compiled 29 sources for host
build.sh: linked .../hibybuild-hosttest-r12-default-final/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 29 sources for mips
build.sh: linked .../hibybuild-hosttest-r12-default-final/mips/hibyui
default_rc=0

$ third_party/remote/run nice -n10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 \
    CORE_OUT=.../claude/hibybuild-hosttest-r12-core-final \
    HIBY_BUILD_DIR=.../claude/hibybuild-hosttest-r12-corebuild-final \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor HALO_INLINE warning
build.sh: compiled 28 sources for host
build.sh: building app/core plain -> .../hibybuild-hosttest-r12-core-final/plain/libcore.a
== plain: 262 objects, 8 programs
build.sh: linked .../hibybuild-hosttest-r12-corebuild-final/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 28 sources for mips
build.sh: building app/core mips -> .../hibybuild-hosttest-r12-core-final/mips/libcore.a
== mips: 262 objects, 8 programs
build.sh: linked .../hibybuild-hosttest-r12-corebuild-final/mips/hibyui
core_rc=0
```

Strict single-file host syntax check (`-Wall -Wextra -Wpedantic
-Wno-unknown-pragmas -Wno-ignored-pragmas`) returns rc=0 with the 16 pre-existing
unused-variable/function warnings (none from round 12); `git diff --check` is
clean.

### R12.3 Limitations / gaps

- Host-only: no device/adb/emulator/commit/push, no physical touch/audio or
  on-device timing. Hosttest ran on the fake provider; `HIBY_CORE=1` was built
  and linked only (fresh plain+mips core, 262 objects/8 programs each) and not
  run under hosttest. AirPlay/DLNA status wiring uses the fake provider; core
  `CFG_AIRPLAY_ON`/`CFG_DLNA_ON`/`pl_get_live_info` paths are covered by data/
  core reports and build, not executed here.
- Fake live snapshots are static and fake transport calls do not mutate live
  metadata/caps; UI hit zones, guards, caps gating, scrubber claim/release and
  live-end snapshots were verified, not real AirPlay/DLNA/USB transport, seek
  or receiver startup. `Starting...`/`Unavailable` rows were rendered by
  holding a service/cap snapshot for one frame (fake naturally yields Ready
  when connected+on and Needs Wi-Fi when disconnected), so they check the UI
  status precedence/string only.
- `now_playing_dlna`/`now_playing_dlna_controls` fixtures set all transport
  caps true (existing contract fixture); stock UI hiding/inertness of
  `can_prev`/`can_next` was verified with manual hook caps 0 for all three
  sources, matching core's always-0 flags.
- Wi-Fi stable tie ordering (equal RSSI) is observed in source; fake seeds have
  no equal-RSSI pair, so hosttest checks connected/saved/rest tiers, stronger
  before weaker, out-of-range last and provider-order stability on pre-scan.
- Composers: fake library has no composers and its Albums query ignores an
  unknown parent kind; hosttest verifies filtered Albums All Songs subtitle
  `0 songs` and Songs `COMPOSERS/4242` with 0 rows (never whole library), not
  real composer album filtering.
- UI finding (logged, not a failure): Song Info draws content lines before the
  fixed header using only band-text bounds, so scrolled glyphs can show through
  the translucent `bar_shadow` rows y76..83 (264 px at scroll=626, rows 76..83);
  opaque header y32..75 and footer y424..479 stay fixed. This is a minor
  rendering gap in `ui2_screens_now.cpp`'s Song Info fact viewport clip.
- Labels are verified by rendered ink widths/positions against shipped font
  metrics and state/geometry checks, not OCR; no real network names/passwords
  or secrets were used.

## R13. Round 13 hosttest coverage, exact final runs and gaps

Owner: `ui3-r13-hosttest` (subagent, round 13). Base HEAD `7d94c86` + current
round-13 fonts/icons/Now Playing/UI working tree, date 2027-01-02. Files written
by this role (only these): `app/halo/port/hosttest/hosttest.cpp` and this report
(`hosttest/build.sh` and `hosttest/png.h` unchanged). No UI/fonts/art/assets/
core/vendor/docs edits; no commit/push, device/adb, emulator, network or secrets.
`measured` = final Hyperion hosttest/build output below; `observed` = read in
source; `not run` = not exercised on device.

### R13.1 What the harness now covers

1. **Fonts/styles compile and expectations.**
   - Removed the deleted `inter_18` symbol and all old font/style references;
     reference text rendering now uses `ui2_font("reg16")`. The 35-entry style
     expected table matches `ui2_widgets.cpp` by name: `bold22/bold19/bold16/
     reg20/reg16`, large digits `bold40/bold64/reg76`, new `UI2_TS_BAR_DARK_NP`
     and `UI2_TS_SUB_SETTINGS`; greys `777777`/`666970`; `ROW_BLUE 236CC4`,
     `ROW_OFF B2B4B7`, `HEAD 556574` and `NOTE 5E6B7E` with no shadow, button/
     dialog black-100%-above shadows, `EMPTY 707F91`/`EMPTY_S 5E6B7E`,
     `NP_TITLE` Bold19 white and `NP_SUB` Bold16 A9A9A9 above-100% shadows.
   - Checks all 8 faces (size/line/ascent/glyph count), rejects removed names
     (`bold12/14/17/20`, `reg15/17`, `inter_*`, `gl_r_*` negative lookups),
     rejects old rounded colours in the style table, measures the new width
     growth and fixed-label fits (`Now Playing` 115, `Recently Played` 149,
     `All of the People` 169, `Rowan…` 264 <=268, `Quiet songs…` 329 <=332,
     `Unavailable…` 256, `When nobody touches it` 225, NP time 55/60,
     DUR 50/67, Frames 332, About 282, Wi-Fi hint 225, toast 596 >552).
   - Ellipsis/fade fits at new limits 268/294/332/306/280/58 (tabular DUR
     included), renders row helper baselines (one-line y+40, two-line
     y+27/+50) exact against direct text, and checks actual rendered core
     colours (Halo neutral-grey quantised `777777` vs `666970`, `236CC4`,
     `B2B4B7`, `556574`, `5E6B7E`, `707F91`) plus NP title shadow above.
   - Updated widget references: bar baseline 23, light/dark/NP dark variants,
     `show_pause`/`bt_connected`, charging `battery_*_charge_*` and no bolt sign
     slot, dynamic toast geometry for the wider face, Pct→bucket battery
     conversion (`ui2_battery_draw`), fixed icon-pressed reference, and the
     round-13 ui2_demo slide metrics (`114,422 / 112,079`, skipped `50,640`,
     band max `105,568`).

2. **Now Playing 3-line panel and cropped 312x290 cover.**
   - Default fixture (`Nova Field` / `Aerial Lines` / `Open Skies`) lines checked
     at measured ink boxes/precision: artist baseline 51 rows 39..50 x141..219
     mid180 luma<=171; title baseline 70 rows 56..69 x126..233 mid180 max255;
     album baseline 88 rows 76..91 x138..222 mid180 luma<=171; max width 328.
     Shadow row y55 has dark pixels, y72..74 none.
   - 66 px title panel y32..97; cropped cover exact: `ui2_cover_get(...,312)`
     interior rows 12..299/cols 1..310 matches 0 mismatch, 30% dark edge rows/
     cols exact (`w_blend(...,77)`), panel y97 not cover row, cover starts y98;
     full-redraw damage clean with 0 art reads.
   - Fixed-slot metadata states added to the catalogue: `now_playing_missing_meta`
     / `np_missing_meta` / `now_playing_no_artist_album`, `now_playing_no_album`
     / `np_no_album`, `now_playing_no_artist` / `np_no_artist`, and live
     `now_playing_long_meta` / `np_long_meta`. Checks empty slots stay empty,
     title stays baseline70, aliases return 0, `now_playing_paused` restores
     metadata, long artist/album marquee independently with title band static
     (first move frame 118, 22 shifts per line, 0 outside-strip/title diffs).
   - Live AirPlay/DLNA/USB 3-line mapping rechecked: line 1 empty y33..53 (0
     bright px), line 2 source baseline70 (y56..73), line 3 combined sub
     baseline88 (y76..91); cover/backdrop parity region y98..388 to
     `now_playing_no_cover` 0 diff; live controls shifted +22 and touch/scrub
     press/seek/icon taps rechecked; no-track restore checks.
   - Controls: title-panel tap no-op; first changed row 98, title panel y32..97
     0 diff, sheet y98..221 + shadow y222..227, top/time/icon ink rows, new
     y194 icon taps/repeat toggle and lower-cover close. Lyrics: title panel
     y32..97 untouched, dark panel y98..387, text ink bounds ~119..349, words
     tap returns controls. Queue: headers 53/71 on 44 px panel, queue duration
     right edge ~348 at y+40 max58; Song Info 53/71 headers and facts/scroll/
     Close rechecked. Long-title marquee bands updated (title rows 52..75;
     live long subtitle line3 rows 75..91; title band 0 diff).
   - App kept+cache constant checked at runtime: `ui2_kept_memory_bytes() ==
     1,819,392`.

3. **194-sprite icon set and UI wiring.**
   - Validates all 194 packed sprite names/meta dimensions and budget macros
     (`UI2_ART2_SPRITE_COUNT 194`, packed `1,904,115` B, module `1,917,623` B,
     headroom `179,529` B), key sizes (Home 12 icons 140x140 disc108 at16,8,
     transport 56x56, list 36x36, status/batteries, switch, knob, tracks, mark).
   - `list_now_playing`/`_sel` are 36x36 fully transparent (0 runs/px);
     `list_settings`/`_sel` ship 36x36 with 28x28 ink; `mark_playing` bbox
     x2..17 y5..19 max luma<=45 (near-black), selected white, dark blue;
     `list_playlists`/`list_shuffle` flat blue-grey lighter top vs bottom;
     transport ink boxes exact 44x45 play, 32x45 pause, 40x34 prev/next;
     repeat/shuffle/list/heart boxes, `sym_heart_on` blue vs white heart;
     `stat_play/pause_{light,dark}` blue glass vs white; Bluetooth light grey
     vs connected light blue, dark white; 14 `battery_*_charge_*` sprites have
     the dark bolt inside the level; switch knob interior has no grip lines.
   - Music Menu row0: left sign absent x12..15 matches row background, text
     x16 max294, speaker `mark_playing` matches 56/56 solid pixels at 328,y+20.
     Bar wiring: dark NP play/pause 60/60 and 96/96, connected Bluetooth light
     26/26 at x304 and dark 26/26 at x286 beside play, grey Bluetooth 26/26,
     charging Home dark and Music Menu light and lock `battery_*_charge_80`
     194/194 with no separate bolt sign at 304/286/268.
   - Width/ellipsis sweep representative library rows (Artists/Playlists/Folders/
     Songs/Search) fit/render; keyboard Wi-Fi hint `666970` dominates old
     `777777` (403 vs 47 anti-alias px); search caret and playlist picker plus
     use `236CC4` (old `2466BE` absent); toasts: `toast_long` clipped within
     max width (line2 x67..337), balanced 2-line phrase renders both lines
     fully (265/255 ink vs 267/257 advances); diagnostics FPS both unavailable
     -> `unavailable` and one missing -> `n/a`, Buttons injected key lower-case
     `last:`, SD mounted dynamically from fixture, Frames representative 332 px
     string fits x16 max332, diagnostics row x16 width ok.
   - Home fallback colours are source-only (all 12 packed `icon_*` present so
     fallback path is not reachable); packed Home composite checks (round 8)
     cover all 12 icons/pages/swipes/pressed. `list_settings` is packed/validated
     but no current Settings list row draws it.

4. **Regression coverage preserved.** All r1–12 states/checks remain (catalogue
   38 screens, 183 named states now vs 174 in r12); updated for round 13:
   one-line baseline +40, Settings/BT/Wi-Fi second-line `SUB_SETTINGS`, time zone
   max width 110, NP cover regions y98..388, live bands/controls +22, marquee
   bands, diagnostics x16/max332/FPS/SD/Buttons, toast widget width, widget bar
   reference, icon-pressed reference and demo sweep. New logging line for r13
   UI finding: `ui2_bar_draw` passes `Ui2BarSpec::battery_pct` to
   `ui2_battery_draw_bucket_state` (bucket API; raw pct 72 would normalize to 0)
   while app callers pass `app.battery_bucket`; widget tests use normalized
   buckets like the app and `ui2_battery_draw` pct conversion separately tested.

### R13.2 Exact final commands and outputs (Hyperion via `third_party/remote/run`, nice -n10)

Final tree: HEAD `7d94c86` + working tree with only hosttest/report edited by
this role. Hosttest work dir and output PNGs left at
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r13-final/ht`
(`out/` plus `fresh1..3/`, logs `cycle1..10`, build log); mirrored back locally
at the same path. Build dirs ran on Hyperion via the wrapper's scratch mirror
`/Users/umang/hyp-build/scratch/ui3/r13-final/{default,core,corebuild,strict}`
and locally at `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/
r13-final/{default,core,corebuild,strict}`.

Hosttest build + 10 same-dir cycles + 3 fresh dirs + PNG validation:

```text
$ third_party/remote/run nice -n10 sh -c '<final script: build hosttest, 10
    cycles into .../ui3/r13-final/ht/out, 3 fresh dirs .../fresh1..3, validate>'
hosttest_build_rc=0
--- build warnings ---
.../stage/host/app/halo/vendor/Halo/src/halo_draw.cpp:612:9: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined]
build.sh: compiled 29 sources for host
build.sh: linked .../ui3/r13-final/ht/work/halo-hosttest
cycle 1..10: rc=0 states_rendered=221 pngs=236
  damage: checks=2284 total_shadow_mismatch=0 total_fb_mismatch=0
  idle: frames=15418 static_states=245 static_dirty=0 live_states=29
        live_dirty=19 live_presents=707
  frames=62559 checks=10726 fails=0          (all 10 identical)
fresh 1..3: rc=0 states_rendered=221 pngs=236
  damage: checks=2284 total_shadow_mismatch=0 total_fb_mismatch=0
  idle: frames=15418 static_states=245 static_dirty=0 live_states=29
        live_dirty=19 live_presents=707
  frames=62559 checks=10726 fails=0
cycle_unique_log_sha=1
fresh_unique_log_sha=3   (fresh logs differ only embedded png= output paths; same summaries)
all_unique_log_sha=4
out: pngs=236 manifest_lines=236 manifest_missing=0 bad=0 min_size=518983 max_size=518983
fresh1..3: pngs=236 manifest_lines=236 manifest_missing=0 bad=0 sizes=518983
png_validate_all=ok   (360x480, depth8 colour2, stored filter0, CRC+zlib inflate)
states=183 (catalogue=38, named=183; 221 renders, 236 PNGs)
```

Key measured r13 log lines (cycle 10, identical cycles):

```text
// r13 widths: NP=115 Recent=149 People=169 Rowan=264 Quiet=329 Unavail=256 Head=225 NPtime=55/60 DUR=50/67 Frames=332 About=282 KbHint=225 Toast=596
// r13 NP fixture artist='Nova Field' title='Aerial Lines' album='Open Skies'
// r13 long_meta widths artist=557 album=531
// r13 long_meta first=118 line1=22 line3=22 title_bad=0 outside_bad=0
// r13 Music Menu row0 mark_playing match=56/56
// r13 dark NP play match=60/60
// r13 dark NP pause match=96/96
// r13 BT connected light match=26/26
// r13 dark NP playing bar play match=60/60
// r13 BT connected dark match=26/26 at x286
// r13 BT grey light match=26/26
// r13 Home charging battery dark match=194/194
// r13 Music Menu charging battery light match=194/194
// r13 lock charging battery match=194/194
// r13 toast_long line ink 66..330 / 67..337
// r13 two-line toast ink widths 265/255 x=66..330 / 67..321 expected ~267/257
// r13 diag sy strings buttons='none down · last: Vol- (114), 1 wakes'
// r13 diag SD string '184.0 / 994.7 GB · Mounted' width=249 err=0
// r13 diag Frames string '62203 frames · 29097 drawn, 33106 clean' width=376 (max332)
UI-FINDING: Song Info translucent bar shadow y76..83 shows scrolled facts (309 px, rows 76..83, scroll=626)
UI-FINDING: ui2_bar_draw expects Ui2BarSpec::battery_pct as a bucket value (unknown pct normalizes to 0); app passes app.battery_bucket
UI-FINDING: ui2_dim_page_buf ignores nonzero x0/y0 (writes at 0,0; app only calls 0,0 full-screen)
```

New named states rendered to PNGs: `now_playing_missing_meta`,
`np_missing_meta`, `now_playing_no_artist_album`, `now_playing_no_album`,
`np_no_album`, `now_playing_no_artist`, `np_no_artist`,
`now_playing_long_meta`, `np_long_meta` (9 new; +9 renders/+9 PNGs). All static
states idle clean; the 27+2 live states are `now_playing*`/`diagnostics*`/
`rescan_running`/radio scanning etc plus the two `long_meta` marquee states.

### R13.3 Required builds, strict compiles, binary sizes and RAM

Default build (fresh scratch output, Hyperion, nice -n10):

```text
$ third_party/remote/run nice -n10 env \
    HIBY_BUILD_DIR=/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r13-final/default \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor Halo.h/halo_draw.cpp HALO_INLINE warning
build.sh: compiled 29 sources for host
build.sh: linked .../ui3/r13-final/default/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 29 sources for mips
build.sh: linked .../ui3/r13-final/default/mips/hibyui
default_rc=0
```

Core build (fresh scratch outputs, Hyperion, nice -n10):

```text
$ third_party/remote/run nice -n10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 \
    CORE_OUT=/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r13-final/core \
    HIBY_BUILD_DIR=/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r13-final/corebuild \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor HALO_INLINE warning
build.sh: compiled 28 sources for host
build.sh: building app/core plain -> .../ui3/r13-final/core/plain/libcore.a
== plain: 262 objects, 8 programs
build.sh: linked .../ui3/r13-final/corebuild/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 28 sources for mips
build.sh: building app/core mips -> .../ui3/r13-final/core/mips/libcore.a
== mips: 262 objects, 8 programs
build.sh: linked .../ui3/r13-final/corebuild/mips/hibyui
core_rc=0
```

Strict host and strict MIPS compile of `hosttest.cpp` (`-Wall -Wextra
-Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas`, Hyperion):

```text
strict_host_rc=0 warnings=0 size=4333032
strict_mips_rc=0 warnings=0 size=4725748
git diff --check: clean
```

Exact binary sizes before (round-12 final scratch artifacts) -> after (round-13
final builds, bytes):

| Binary | Before (r12) | After (r13) | Delta |
|---|---:|---:|---:|
| default `host/halo_host` | 4,138,680 | 3,896,904 | -241,776 |
| default `mips/hibyui` | 9,907,896 | 9,706,528 | -201,368 |
| core `host/halo_host` | 6,079,944 | 5,838,184 | -241,760 |
| core `mips/hibyui` | 16,916,464 | 16,715,108 | -201,356 |

Final RAM constants (measured; runtime check + `nm -S` on round-13 MIPS
`ui2_screens_now.cpp.o`):

```text
app kept pages + cover cache (ui2_kept_memory_bytes)   1,819,392 B
NP g_np_px (312*312*2)                                   194,688 B
NP g_np_soft + g_np_soft_tmp (2*45*60*3)                  16,200 B
NP g_np_title_px (360*66*2)                               47,520 B
NP g_np_ctrl_px (360*92*2)                                66,240 B
NP g_np_side_px (2*24*290*2)                              27,840 B
NP g_np_big_px (360*290*2)                               208,800 B
NP module arrays total                                   561,288 B  (+ g_pow_lut 256 = 561,544 B)
Total app + NP                                          2,380,680 B = 2.271 MiB (< 2.5 MiB, 2,621,440 B)
```

### R13.4 Limitations / gaps

- Host-only as before: no device/adb/emulator; no panel timing/colour,
  physical touch/audio, or on-device MIPS execution; `HIBY_CORE=1` built and
  linked only (fresh plain/mips core, 262 objects/8 programs each), not run
  under hosttest.
- Home fallback colours (Music E27B02, Now Playing 267AF0, Playlists A741DA,
  Folders 25B7F4, Equalizer 4F637D, Settings 262E30, Favourites CD2B20, Recent
  E4E4E4, Search A741DA, Bluetooth 267AF0, Wi-Fi 0F95E0, USB 4F637D) are
  observed in `ui2_screens_home.cpp`; all 12 packed `icon_*` sprites are
  present so the fallback path is not exercised in renders (existing packed
  Home composite/idle checks pass).
- `list_settings`/`_sel` sprites are packed and validated (solid 28x28 gear in
  36x36) but current UI has no Settings list row to draw them (per icons/
  integration reports).
- `ui2_bar_draw` expects a normalized bucket in `Ui2BarSpec::battery_pct`
  (passing raw 72 draws bucket 0); app callers pass `app.battery_bucket`, so
  app bars are correct. This is logged as a UI-FINDING; hosttest passes bucket
  values to bar cases and tests `ui2_battery_draw` pct conversion separately.
- Diagnostics SD mounted text contains host statvfs values (Hyperion run showed
  `184.0 / 994.7 GB · Mounted`, width 249; earlier local run `43.x / 494.3 GB`);
  the check computes the expected string dynamically and verifies fit/ellipsis.
  Frames at 62,203 harness frames is 376 px > max332 and would ellipsize; the
  representative 1,394-frame fixture string is 332 px and fits (verified).
  Diagnostics FPS unavailable/n/a checks mutate the snapshot within the poll
  window; the full fixture/key injection uses Vol- (114) for lower-case `last:`.
- The existing Song Info bar-shadow translucency finding y76..83 remains
  (309 px at scroll=626 in the 3-line header layout) and the existing
  `ui2_dim_page_buf` nonzero x0/y0 note remains; neither is a failure.
- No OCR/image comparison is performed; layout/text is verified by
  rendered ink boxes/widths against shipped font metrics, exact cover/sprite
  pixel checks, and state interactions.

## R14. Round 14 hosttest coverage, exact final runs and gaps

Role `ui3-r14-hosttest` (ROUND 14 TEAM B, UI3 round 1). Tree base `6d9f13f`
(Team A lock page + core output API on main) + round-14 Team B working edits.
Owned and edited files only:

- `app/halo/port/hosttest/hosttest.cpp` (+1,982/-117 lines)
- `app/halo/port/reports/halo-hosttest.md` (this section)

No edits to UI/data/art/core/vendor/build.sh/docs, no commit/push, no
device/adb/emulator, no Apple art/fonts/screenshots, no GPL/LGPL, no private
data. Host only; `HIBY_CORE=1` was built and linked only (hosttest uses the
fake provider through its own `hosttest/build.sh`). Scratch refs consulted:
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/ui3-final/out/heros/`
(15 files, 360x480 except layout.json) and `.../ui3/NEW-SCREENS.png` (2244x996);
the harness verifies pixels/formulas, not OCR/image equality against them.

### R14.1 What the harness now covers

**Shared soft field (`ui2_soft`, UI3 2.2/9 item 13).** `UI2_SOFT_W/H` 45x60;
field/scratch byte constants 8,100 + 8,100 = 16,200 B; art-keyed field and
`ui2_soft_art`; `ui2_soft_field(0)` NULL and never returns the art-0 default
record; immediate 240 build, delayed/pending 240 (NULL while pending, zero
`hui_art` calls per frame, one fetch after pending clears via `hui_tick`),
unavailable art remembered (no retry), other art never returns the stale field;
`ui2_soft_build` 312 accepted without a `hui_art` call, NULL/0 px rejected
without changing the stored field; field differs by art; `ui2_soft_row` fills
360 ints and NULL writes zeros; `ui2_soft_clear` resets art/field (NULL on next
lookup); lock usage API (`ui2_soft_field`/`ui2_soft_row` with lock state render,
damage clean, then clear).

**Now Playing 7.1 (neutral glass, silver, Output sign, dither).** Exact
screen-anchored Bayer 565 formula on:
- title glass: y32 line 3F3F3F, y33..97 343434 -> 2A2A2A (all x on clear rows;
  47 distinct row means, max same run 10);
- key panel y388..479 stops 4B4B4B/3F3F3F/333333/2C2C2C/272727, flat 272727
  dither varies over 4 px; grooves x119=171717, x120=3A3A3A, x240=171717,
  x241=3A3A3A exactly y392..436 and not outside; title/key identical with and
  without cover (old cached title/control panels gone);
- controls sheet y98..205 stops 2A2A2A/232323/1C1C1C + `bar_shadow` y206..211
  (exact alpha tile over the base cover), lower cover/key panel unchanged;
- times base 118: elapsed x15, centre "N of M" x180, remaining x345 right
  (ink widths/positions); seek x15 y128 330x14, metal_knob 26 at y122,
  progress centre = `ui2_slider_geom(scrub, frac).center_x`;
- five signs at pictures (16+72i,158) / centres (36+72i,178), icon taps at
  y178; transport sprites at x32/152/272 y385 and touches y410;
- volume line x15 y452 276x14 + metal_knob_big 30 y444 (v=0/0.25/1 geometry
  centre 30/92/276), no left speaker, Output `sym_speaker_3` at 320,442
  (solid 96/96) and blue tint 236CC4 on Bluetooth (245 blue px, 0 white);
- cover 312x290 at 24,98 bit-exact 1:1 source rows 11..300 (interior + crop
  edges + samples; no redither/rescale);
- fixed volume rendered via paused full redraw with `app.pb.volume_fixed=1`:
  4,141 px changed inside slider box only, 0 outside (no words), mean luma
  85 -> 50 (40% alpha 102);
- touch geometry: volume edge x299 no sheet, drag from Output x330->260 turns
  volume and no sheet, Output boundary (300,436) opens, Cancel closes, seek
  y130 starts/releases scrub, cover tap opens / lower cover hides controls;
- side strips and lyrics dark panel: exact Bayer formula on every pixel, side
  mean pixel error 2.707 / row mean error 1.030, dark 2.786 / 1.101 (no
  banding);
- lyrics/controls/queue/live/312/marquee regressions all 0 failures in the
  full suite (existing r1-13 + r11 312 + r12 live/marquee + r13 checks).

**Output sheet real switching.** Uses `hui_output`/`hui_get_output`/
`HUI_EV_OUTPUT`/`HUI_EV_PORT` and fake hooks with 17 ms `hui_tick` frames:
- default jacks 0: 1 row Headphones y0=316, row 360..415, footer 416..479,
  `check_black` tick at (300,y+12), Cancel; tapping current row closes with
  status IDLE (no `hui_output`);
- jacks BALANCED|LINEOUT|SPDIF|USB_DAC + connected BT "Desk Speaker": 6 rows
  y0=36 rows 80..415, exact order/labels Headphones, Balanced 2.5 mm, Line Out,
  S/PDIF, USB DAC, Desk Speaker (no Night Drive); 5-row jacks-only order; BT
  on/not connected row "Bluetooth" navigates to screen 30 without calling
  `hui_output` and returns to NP with sheet closed after settle;
- switch Balanced with fake delay 900 ms: status WORKING/wanted
  BALANCED/port HEADPHONE, header "Switching...", old tick retained, busy
  spinner animates (5 slot changes, dirty frames 6/25 only on spinner ticks);
  at 40 frames (>600 ms) still WORKING/open with no toast (no fake 600 ms
  timer); completion DONE/port BALANCED closes, playback port/tick move to
  row 1, reopen shows tick on Balanced; idle clean when closed;
- failure: forced `HUI_ERR_NOENT`, delay 100 ms -> FAILED error -6, old port
  HEADPHONE, sheet stays open, old tick, header "Not connected", toast
  "Not connected"; forced `HUI_ERR_UNSUPP` with delay 0 -> FAILED, header
  "Output unavailable"; Cancel closes, idle clean after toast reset;
- 5 s timeout (fake delay 600000): fired after 299 frames (~5 s), sheet open,
  old tick, header/toast "Timed out", pending row blank, spinner stopped (0
  slot changes over 12 frames), status still WORKING in fake;
- Cancel and outside tap both close while WORKING; late completion does not
  reopen the sheet; idle clean after; 900 ms switch idle clean;
- Line Out from PLAYING: completion pauses playback (HUI_ENG_PAUSED), stays
  paused 60 frames (no auto-resume/`hui_play`), then transport Play resumes on
  Line Out (HUI_ENG_PLAYING, port LINEOUT);
- invalid `hui_output(99)` returns HUI_ERR_ARG synchronously and leaves output
  status/port unchanged.

**Blue return-row fade (library + settings).** Both hooks read-only
(`ui2_settings_test_fade`, `ui2_group_library_test_selected_fade`):
- Settings top row 2 Sound -> tap (180,211) -> back pop: first top frame row 2
  fade 1.0, blue px 22,649 (>5000), dark core ink 151, 0 white text px; curve
  (1-i/18)^2 matches within 0.004 for 18 active frames, final 0.0031 then
  hook 0; blue -> 0; final page == base; damage clean; 12 idle frames clean;
- Settings finger down mid-fade (bar/title area): hook 0 same frame, row band
  diff 0 vs base, blue 0, no restart after lift, damage + idle clean; paused
  full-redraw parity mid-fade diff 0;
- Settings non-nav Gapless toggle: no fade/hook, depth unchanged, idle clean;
  following pop fades row 2 (original navigation) and returns to base;
- Library Music Menu row 1 Playlists -> back pop: fade row 1 = 1.0, frame0
  blue px 22,393 (>5000), dark ink 266, 0 white text px; formula
  `(1-elapsed/300)^2` checked every frame (17 curve frames, 18 active, last
  0.0032), blue -> 0, final page == base, damage + idle clean;
- Library finger down mid-fade (bar area): hook -1, row band diff 0, blue 0,
  no restart, page == base, damage/idle clean;
- Library disabled row 0 tap: no nav, no fade, pixels unchanged;
- Library push-wait cancelled by pop (delay 20 pending): parent restored
  pixel-equal, hook -1, no fade in 30 frames, damage + idle clean; delayed
  push (delay 5) resolving then pop fades row 1 and returns to base;
- Library transitions-off return still fades row 1 and returns to base.

**Bar/widgets/art.**
- `ui2_bar_draw` battery hidden for bucket 0 and -1 exact against no-battery
  reference; bucket 10..100 and charging exact; direct `ui2_battery_draw(0)`
  still draws bucket 0 and -1 hides (existing exact tests); app Home/screens
  battery area has 0 diff with unknown bucket; pause/connected BT/charging
  sprites still verified in r13 checks;
- slider widgets updated: volume/scrub new geometry, `metal_knob`/
  `metal_knob_big`, crop flag, fill_extra 0; `ui2_slider_draw_a` exact at
  alpha 102/128/255/0 for volume/scrub and page; page slider unchanged and
  exact; scrub/volume drag tests use new travel 330/246 and geometry;
- art: 214 sprites, packed 2,036,314 B, module 2,051,176 B <= 2,097,152
  (headroom 45,976), old 194 names preserved + 20 new names, precomposed
  `q_bt_*`/`q_wifi_*` etc absent; new sprite sizes/opaque counts validated,
  silver 9-slice insets 7/7/14/0; `bar_dark` 8x32 opaque neutral (row mean
  57.3 -> 46.7, max channel diff 7, max row step 3.33, no inner line);
- art dither: exact samples lock_well(100,20)=3/7/3, tile_on(30,40)=5/25/27,
  silver_track(100,7)=3/7/3, metal_knob_big(10,10)=22/44/22; every interior
  row of lock_well/silver_track/silver_fill/tile_off/tile_on/q_lock_0 passes
  the screen-anchored threshold interval with 0 bad rows and fails when the
  origin is ignored (sprite-local phase fails 37/48, 18/10, 21/10, 65/36,
  67/36, 20/24 row/channels); rows mixing 565 levels 40/48, 8/10, 10/10,
  30/36, 33/36, 22/24; max identical-row run <=2.

### R14.2 Exact final commands and outputs (Hyperion via `third_party/remote/run`, nice -n10)

Hosttest build (final scratch work dir
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r14-final/ht`,
remote mirror `/Users/umang/hyp-build/scratch/ui3/r14-final/ht`):

```text
$ third_party/remote/run nice -n10 env \
    HIBY_HOSTTEST_WORK=/private/tmp/.../ui3/r14-final/ht/work \
    HIBY_BUILD_DIR=/private/tmp/.../ui3/r14-final/ht/build \
    ./app/halo/port/hosttest/build.sh
  patches 0001..0005; only pre-existing vendor Halo_draw.cpp HALO_INLINE warning
build.sh: compiled 31 sources for host
build.sh: compile-only: .../r14-final/ht/build/host/obj
build.sh: linked .../r14-final/ht/work/halo-hosttest
rc=0
```

10 same-directory cycles + 3 fresh directories (script `final_run.sh`;
`OUT` mirror copied PNGs/logs back to local
`.../scratchpad/claude/hibybuild-r14-htout`, then copied to
`.../ui3/r14-final/ht/{out,cycles}`):

```text
cycle1..10 rc=0 states_rendered=221 pngs=246
  damage: checks=2296 total_shadow_mismatch=0 total_fb_mismatch=0
  idle: frames=15604 static_states=255 static_dirty=0 live_states=34
        live_dirty=19 live_presents=707
  frames=65979 checks=11351 fails=0
fresh1..3 rc=0 (same counts/summaries)
out:   pngs=246 bad=0 min_size=518983 max_size=518983 manifest_lines=246 manifest_missing=0
fresh1..3: pngs=246 bad=0 min_size=518983 max_size=518983 manifest_lines=246 manifest_missing=0
cycle_unique_log_sha=1
fresh_unique_log_sha=3   (fresh logs differ only in embedded png= paths)
all_unique_log_sha=4
```

PNG validation checked signature, 360x480, depth 8, colour type 2, stored
zlib inflate length 480*(1+360*3), filter byte 0, CRC32. Local copies of the
246 `out/*.png` files were re-validated locally: 246 bad=0, all 518,983 B
(`out/pngs.txt` has 246 lines; paths inside the manifest are the remote
scratch mirror). New r14 PNGs in `out/`: `r14_np_plain.png`,
`r14_np_controls.png`, `r14_np_fixed.png`, `r14_np_bt_output.png`,
`r14_output_6rows.png`, `r14_output_working.png`, `r14_output_failed.png`,
`r14_output_timeout.png`, `r14_settings_fade_f0.png`,
`r14_library_fade_f0.png`.

Key measured r14 log lines (cycle 10, identical cycles):

```text
// r14 bar_dark neutral: top=57.3 bottom=46.7 max_step=3.33 max_ch_diff=7 nonopaque=0
// r14 art dither lock_well rows=48 origin_bad=0 local_enabled_bad=37 mix=40/48 max_run=2
// r14 art dither silver_track rows=10 origin_bad=0 local_enabled_bad=18 mix=8/10 max_run=1
// r14 art dither silver_fill rows=10 origin_bad=0 local_enabled_bad=21 mix=10/10 max_run=1
// r14 art dither tile_off rows=36 origin_bad=0 local_enabled_bad=65 mix=30/36 max_run=2
// r14 art dither tile_on rows=36 origin_bad=0 local_enabled_bad=67 mix=33/36 max_run=1
// r14 art dither q_lock_0 rows=24 origin_bad=0 local_enabled_bad=20 mix=22/24 max_run=1
// r14 title glass rows distinct=47 max_same_run=10 vals=57..49
// r14 NP volume volume=60 centre=178 knob=163 match=613/624
// r14 NP Output normal solid=96/96
// r14 NP fixed volume: inside_changed=4141 outside_changed=0 luma 85 -> 50
// r14 NP side dither: bad=0 mean_px_err=2.707 row_mean_err=1.030
// r14 NP dark panel dither: bad=0 mean_px_err=2.786 row_mean_err=1.101
// r14 NP BT Output sign blue=245 white=0
// r14 output working: slot_changes=5 dirty_frames=6/25 (delay 900ms)
// r14 output timeout fired after 299 frames (expect ~300 for 5 s)
// r14 settings fade frame0 blue=22649 dark=151 white=0
// r14 settings fade active_frames=18 last_fade=0.0031
// r14 library fade frame0 blue=22393 dark=266 white=0
// r14 library fade active_frames=18 curve_frames=17 last_fade=0.0032
UI-FINDING: ui2_app_test_volume_x fallback still 185 (old 48+264*f); new geom centre 158 (ui2_app.cpp not owned by ui3-r14-hosttest)
UI-FINDING: ui2_bar_draw expects Ui2BarSpec::battery_pct as a bucket value (unknown 0 or -1 hides; 10..100 drawn); app passes app.battery_bucket
UI-FINDING: ui2_dim_page_buf ignores nonzero x0/y0 (writes at 0,0; app only calls 0,0 full-screen)
```

### R14.3 Strict compiles and required builds (Hyperion, nice -n10)

Strict host and strict MIPS compile of `hosttest.cpp` (`-std=gnu++17 -O2 -g
-pthread -DHALO_BOARD_HIBY -DHALO_R3PRO -Wall -Wextra -Wpedantic
-Wno-unknown-pragmas -Wno-ignored-pragmas`; staged Halo):

```text
host_rc=0 host_warnings=0 hosttest_host.o=4,748,752 B
mips_rc=0 mips_warnings=0 hosttest_mips.o=5,180,232 B
git diff --check: clean
```

Default build (fresh scratch output, Hyperion, nice -n10):

```text
$ third_party/remote/run nice -n10 env \
    HIBY_BUILD_DIR=/private/tmp/.../ui3/r14-final/default \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor HALO_INLINE warning
build.sh: compiled 31 sources for host
build.sh: linked .../ui3/r14-final/default/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 31 sources for mips
build.sh: linked .../ui3/r14-final/default/mips/hibyui
default_rc=0
```

Core build (fresh scratch outputs, Hyperion, nice -n10):

```text
$ third_party/remote/run nice -n10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 \
    CORE_OUT=/private/tmp/.../ui3/r14-final/core \
    HIBY_BUILD_DIR=/private/tmp/.../ui3/r14-final/corebuild \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor HALO_INLINE warning
build.sh: compiled 30 sources for host
build.sh: building app/core plain -> .../ui3/r14-final/core/plain/libcore.a
== plain: 262 objects, 8 programs
build.sh: linked .../ui3/r14-final/corebuild/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 30 sources for mips
build.sh: building app/core mips -> .../ui3/r14-final/core/mips/libcore.a
== mips: 262 objects, 8 programs
build.sh: linked .../ui3/r14-final/corebuild/mips/hibyui
core_rc=0
```

Binary sizes before (round-13 final scratch artifacts) -> after (round-14
final builds, bytes):

| Binary | Before (r13) | After (r14) | Delta |
|---|---:|---:|---:|
| default `host/halo_host` | 3,896,904 | 4,078,264 | +181,360 |
| default `mips/hibyui` | 9,706,528 | 9,975,908 | +269,380 |
| core `host/halo_host` | 5,838,184 | 6,019,656 | +181,472 |
| core `mips/hibyui` | 16,715,108 | 17,012,188 | +297,080 |

Core archives (current): `core/plain/libcore.a` 2,863,960 B,
`core/mips/libcore.a` 13,697,020 B.

Final RAM constants (measured; runtime `ui2_kept_memory_bytes()` check +
`nm -S` on round-14 MIPS objects `ui2_screens_now.cpp.o` / `ui2_soft.cpp.o`):

```text
app kept pages + cover cache (ui2_kept_memory_bytes)   1,819,392 B
NP g_np_px (312*312*2)                                   194,688 B
NP g_np_side_px (2*24*290*2)                              27,840 B
NP g_np_big_px (360*290*2)                               208,800 B
NP module arrays total                                   431,328 B (was 561,288)
NP g_np_title_px / g_np_ctrl_px                          absent (old 47,520 + 66,240 = 113,760 B gone)
ui2_soft g_field (45*60*3)                                 8,100 B
ui2_soft g_tmp (45*60*3)                                   8,100 B
ui2_soft field + scratch                                16,200 B
ui2_soft g_pow_lut                                           256 B
app + NP arrays + soft field+scratch                   2,266,920 B = 2.162 MiB
  (was 2,380,680 B in r13; -113,760 B)
```

### R14.4 Limits / gaps

- Host-only, same as previous rounds: no device/adb/touch/audio/panel
  timing; `HIBY_CORE=1` built/linked only, not run under hosttest (hosttest
  links the fake provider). No commit/push.
- Synchronous negative `hui_output` return from the sheet path cannot be
  injected through the fake provider (its only synchronous negative is an
  invalid enum). Verified directly: `hui_output(99)` -> `HUI_ERR_ARG` with
  output status unchanged. The sheet's failure path is covered by forced
  completion results `HUI_ERR_NOENT` / `HUI_ERR_UNSUPP`, including delay 0
  (fails on the next tick), keeping sheet/old tick/reason/toast.
- Fixed-volume rendering is drawn through a paused full redraw with
  `app.pb.volume_fixed` forced to 1 because the fake always reports
  `volume_fixed=0`; the no-reaction touch branch and fixed-volume `hui_get_playback`
  path are observed in source, not exercised on the fake.
- Line Out switch "never auto-resumes" is verified against the fake's
  completion behaviour (PLAYING -> PAUSED, stays paused 60 frames, UI does not
  call `hui_play`; listener Play resumes). Real core/audio order/volume reset
  on hardware was not run; headphones-out rule applies before any device
  listening.
- BT-nav row closes the sheet state and pushes screen 30; on returning to Now
  Playing the state leaves `output_anim` at 1, so the sheet can fade out over
  200 ms before settling (observed in source; return test waits for settle and
  asserts closed/idle clean). Not added as a failing check in this round.
- Settings push-wait cancellation does not occur (settings pages do not use
  library pending rows); push-wait cancel/no-fade is tested on Music Menu.
- `ui2_app_test_volume_x()` fallback when not dragging still returns the old
  `48 + 264*f` formula (ui2_app.cpp, Team A file); the drag path and
  `ui2_slider_geom` use the new 15/276/30 geometry. Logged as UI-FINDING; the
  motion test uses `ui2_slider_geom` and logs the old fallback value.
- Scratch reference images were used as layout references; no screenshot/OCR
  image-equality test against the scratch refs is performed. All r14 pixel
  checks are exact formulas/tiles/sprite matches derived from the UI3 spec and
  reports.
- Existing findings unchanged: Song Info translucent shadow y76..83 (309 px
  at scroll=626) and `ui2_dim_page_buf` ignoring nonzero x0/y0; `ui2_bar_draw`
  now hides bucket <= 0 (UI-FINDING updated accordingly).

## R15. Covers load on demand hosttest coverage, final runs and gaps

Role `ui3-r15-cover-hosttest`, base HEAD `bc08bba` + current uncommitted
cover-on-demand working tree (`ui2_widgets.{h,cpp}` `ui2_cover64_scale`;
`ui2_screens_library.cpp` 64->120 fallback + build hook; `ui2_screens_now.cpp`
64 px NP placeholder; `halo_ui_data_fake.cpp` 64 px immediate; `halo_ui_data.h`
comment). Owned and edited files only:

- `app/halo/port/hosttest/hosttest.cpp`
- `app/halo/port/reports/halo-hosttest.md` (this section)

No edits to UI/data/art/core/vendor/build.sh/docs, no commit/push, no
device/adb/emulator. Host only; `HIBY_CORE=1` was built/linked only (hosttest
links the fake provider). `git diff --check: clean`.

### R15.1 What the harness now covers

**Intentionally changed old expectations (no record flash).** With the fake
serving every 64 px cover at once like core `lib_thumb`, the old r11/r14
expectations that delayed rows/headers/NP showed the default record for 8
frames were replaced by the new intended behaviour; record fallback checks for
art unavailable / art 0 / no cover remain:
- Delayed Albums (y96) and Artists (y32, bar shadow rows 32..37 excluded) rows
  with delay 8 now answer at frame 8 with **real 64 px art** pixel-exact
  (`default_frames=0`, `real_at=8`, no default `cover_64` frame).
- Album page header (16,50) with delay 8: rows/art resolve at frame 8; every
  placeholder frame 8..15 is the **64 px cover scaled to 120x120** compared
  pixel-exact against an independent harness reference (`r15_cover64_ref`,
  bilinear + screen-anchored Bayer at origin 16,50), never `cover_120`; real
  120 art appears at frame 16. Build counter hook
  `ui2_group_library_test_cover120_builds()`: delta exactly 1 while the header
  stands, 0 on 10 idle frames, 0 on real 120 arrival; art change (second album
  row tapped with delay 8) builds exactly once more for the new art
  (`builds_delta=1`, placeholder 8 frames, real 120 at +8); art unavailable
  builds 0 and keeps the `cover_120` default record.
- NP startup with delay 6 and no old cover: the 64 px cover is enlarged once
  into `g_np_px` (`ui2_cover64_scale(src64, g_np_px, 312, 24, 87)`), shown at
  (24,98) crop rows 11..300 with the usual 30 % edge darkening; every wait
  frame pixel-exact against the independent reference (interior + crop edges),
  never the default record. Enter requests 2 (`64 ready + 312` only; no 240
  request even with app 240 preloaded), waits 4 frames unchanged, upgrades to
  exact 312 at requests 3. Stock fake delay 5 startup: same 64 placeholder
  (first frame + each wait frame), pending 312 only (240/360 0), requests 2 ->
  3, exact 312. Old-cover-up wait unchanged (old cover held 19 frames, 1
  request then 2 at decode, exact 312).
- Larger-size fallback tests kept: 312 fail -> 240 (from app cache, old cover
  up, requests 1) and 312+240 fail -> 360 (requests 2) unchanged; all sizes
  unavailable with old cover -> default record (requests 3). New no-old-cover
  art-unavailable startup: 64 also unavailable -> requests 4
  (64/312/240/360), `record_mismatch=0` default record. New all-big-sizes-fail
  keeps 64 placeholder: app 64 cache preloaded for the new art, fake then
  unavailable so 312/240/360 all fail (3 requests, 64 from app cache); inner
  + edge pixels match the 64-scaled reference, differs from default record
  (>10000 px), `record_mismatch>0`, idle 8 frames stable. No-track still
  clears to default record.
- Queue rows delay 8: rows visible from frame 1, 20 frames x 6 rows = 120
  cells match real 64 art every frame, `record_frames=0` (compare skips row 0
  top 6 px under `bar_shadow` y76..81 and every row's bottom y+63 separator);
  art unavailable draws `cover_64` record (6 rows mismatch 0,
  `hui_art(art,64)==NULL`). Art 0/no-cover record path remains covered by NP
  no-cover/no-track states.
- Library list rows explicit scan: Albums and Artists with delay 8, every
  frame from open (including loading rows) through 20 frames; rows answer at
  frame 8, 13 answered frames, 78 cover cells each, real 64 art exact and
  `record_frames=0`.
- Explicit checks named `in no frame the record is drawn while a 64 cover is
  ready` cover Album page, library Albums/Artists rows, NP startup/startup2/
  all-big-fail and Queue; record is only allowed when no cover exists
  (art unavailable / art 0 / no cover).
- `ui2_cover64_scale` direct unit checks against the independent reference:
  sizes 120 and 312 (plus 64/240/360), origins (16,50), (0,0), (24,87),
  (37,41), (7,9), (13,14), (20,54), (4,4), (17,50), (16,51);
  `ref_bad=0`, deterministic (`det_bad=0`), source untouched (`src_bad=0`).
  Midpoint size 120 (x=y=7, num=840, den=240, s=3 rem=120 exactly half):
  channels 65/133/172, B=6 screen (23,57), want=got=4435. Edge clamp top-left
  =2939, bottom-right=df21. Origin phase: +4 period diff 0, (0,0) vs (4,4)
  diff 0, shift x+1 diff 1821, y+1 diff 3229, shifted reference bad 0.
  Threshold solid expanded 82/129/164: B0=(9,31,19), B15=(10,32,20),
  16-phase bad 0; white clamps 0xFFFF (bad 0). Invalid size 361/0/null writes
  0 px; source still equal after units.

Key final log lines (identical in all 10 same-dir cycles):

```text
// covers album header delay8: answered=8 placeholder_frames=8 real_at=16 builds=1 art=1006
// NP 312 old-cover wait: wait_frames=19 total_snap_requests=2
// NP 312 startup placeholder (64 scaled): wait_frames=4 requests=3 record_frames=0
// NP 312 startup both-pending: wait_frames=4 requests=3 record_frames=0
// NP art-unavailable startup: requests=4 record_mismatch=0
// ROUND 15 covers load on demand: no record while a 64 cover is ready
// ROUND 15 ui2_cover64_scale unit checks (bilinear, clamp, anchored Bayer, 120/312)
// r15 cover64 midpoint: src(3..4,3..4) -> channels 65/133/172 B=6 want=4435 got=4435
// r15 cover64 edge clamp: tl=2939 br=df21
// r15 cover64 origin phase: period4_diff=0 origin0_diff=0 shift_x_diff=1821 shift_y_diff=3229 shift_ref_bad=0
// r15 cover64 threshold: expanded=82/129/164 B0=(9,31,19) B15=(10,32,20) phases_bad=0
// r15 cover64 white clamp: bad=0 sample=ffff
// ROUND 15 no record while 64 ready: queue first_rows_frame=1 frames=20 cells=120 record_frames=0
// ROUND 15 queue art unavailable: rows=6 record_mismatch=0 unavailable_bad=0
// ROUND 15 no record while 64 ready: r15 library Albums rows first_answered=8 frames=13 cells=78 record_frames=0
// ROUND 15 no record while 64 ready: r15 library Artists rows first_answered=8 frames=13 cells=78 record_frames=0
// ROUND 15 album header art change: rows_at=8 answered=8 placeholder_frames=8 real_at=16 builds_delta=1
```

### R15.2 Exact final commands and outputs (Hyperion via `third_party/remote/run`, nice -n10)

Scratch dir
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-cover/ht`
(remote mirror `/Users/umang/hyp-build/scratch/ui3/r15-cover/ht`; logs,
`cycles/`, `out/` copied back locally to the same path). Hosttest build:

```text
$ third_party/remote/run nice -n10 env \
    HIBY_HOSTTEST_WORK=/private/tmp/.../ui3/r15-cover/ht/work \
    HIBY_BUILD_DIR=/private/tmp/.../ui3/r15-cover/ht/build \
    ./app/halo/port/hosttest/build.sh
  patches 0001..0005; only pre-existing vendor Halo_draw.cpp HALO_INLINE warning
build.sh: compiled 32 sources for host
build.sh: linked .../ui3/r15-cover/ht/work/halo-hosttest
hosttest_build_rc=0
```

10 same-directory cycles into `.../ui3/r15-cover/ht/out` + 3 fresh dirs
(`fresh1..3`, script logic in `final_cycles.log`; `OUT` mirror
`/private/tmp/claude-501/.../hibybuild-r15-htout` copied back then copied to
`.../ui3/r15-cover/ht/{out,cycles}`):

```text
cycle1..10 rc=0 states_rendered=221 pngs=249
  damage: checks=2303 total_shadow_mismatch=0 total_fb_mismatch=0
  idle: frames=15664 static_states=261 static_dirty=0 live_states=34
        live_dirty=19 live_presents=707
  frames=66293 checks=11836 fails=0
fresh1..3 rc=0 (same counts/summaries; fails=0)
out:   pngs=249 bad=0 min_size=518983 max_size=518983 manifest_lines=249 manifest_missing=0
fresh1..3: pngs=249 bad=0 min_size=518983 max_size=518983 manifest_lines=249 manifest_missing=0
cycle_unique_log_sha=1
fresh_unique_log_sha=3   (fresh logs differ only in embedded png= paths)
all_unique_log_sha=4
```

Counts vs r14: checks 11351 -> 11836 (+485), PNGs 246 -> 249 (+3 new r15
proofs), states_rendered 221 unchanged, frames 65979 -> 66293, damage checks
2296 -> 2303, idle frames 15604 -> 15664, static_states 255 -> 261 (live
34/19/707 unchanged). PNG validation checks signature, 360x480, depth 8,
colour type 2, stored zlib inflate length 480*(1+360*3), filter byte 0 and
CRC32; local copies of the 249 `out/*.png` re-validated locally (249 bad=0,
all 518,983 B; `out/pngs.txt` 249 lines; manifest paths are the remote
scratch mirror).

PNG directory (final): `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-cover/ht/out`

New proof PNGs saved and viewed:

```text
r15_album_placeholder64.png  518,983 B 360x480  sha256 fe524e20f7754c4be4f5ff909d83fabfb38d7a8b012ba07452998be181a9232c
r15_np_placeholder64.png     518,983 B 360x480  sha256 aba7175753377ef909b2ce3da8fe14146de95fc18b5e904331d3e29e711f37c8
r15_queue_ready64.png        518,983 B 360x480  sha256 8f2833c5b4408a6532539837fd610e53e51fd13616f2e263c099b61669b2806f
```

Viewed: `r15_album_placeholder64.png` shows the Northbound album header with
the scaled 64 px cover (not the record); `r15_np_placeholder64.png` shows Now
Playing with the 64-scaled cover at (24,98) and 30 % dark edges (not the
record); `r15_queue_ready64.png` shows Queue rows with their real 64 px covers
and no record cells.

### R15.3 Strict compiles and required builds (Hyperion, nice -n10)

Strict host and strict MIPS compile of `hosttest.cpp` (`-std=gnu++17 -O2 -g
-pthread -DHALO_BOARD_HIBY -DHALO_R3PRO -Wall -Wextra -Wpedantic
-Wno-unknown-pragmas -Wno-ignored-pragmas`; staged Halo includes; host `c++`,
MIPS `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4
-static`):

```text
host_rc=0 host_warnings=0 hosttest_host.o=4,893,768 B
mips_rc=0 mips_warnings=0 hosttest_mips.o=5,326,792 B
git diff --check: clean
```

Default build (fresh scratch output, Hyperion, nice -n10; base `bc08bba`
therefore 32 sources for default, 31 for core: includes `lib_thumb.c` +
`ui3_lockctl`):

```text
$ third_party/remote/run nice -n10 env \
    HIBY_BUILD_DIR=/private/tmp/.../ui3/r15-cover/default \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor HALO_INLINE warning
build.sh: compiled 32 sources for host
build.sh: linked .../ui3/r15-cover/default/host/halo_host
build.sh: compiled 32 sources for mips
build.sh: linked .../ui3/r15-cover/default/mips/hibyui
default_rc=0
default host/halo_host = 4,097,704 B
default mips/hibyui    = 10,037,804 B
```

Core build (fresh scratch outputs, Hyperion, nice -n10):

```text
$ third_party/remote/run nice -n10 env HIBY_CORE=1 HIBY_CORE_BUILD=1 \
    CORE_OUT=/private/tmp/.../ui3/r15-cover/core \
    HIBY_BUILD_DIR=/private/tmp/.../ui3/r15-cover/corebuild \
    ./app/halo/port/build.sh all
  patches 0001..0005; only pre-existing vendor HALO_INLINE warning
build.sh: compiled 31 sources for host
build.sh: building app/core plain -> .../ui3/r15-cover/core/plain/libcore.a
== plain: 263 objects, 8 programs
build.sh: linked .../ui3/r15-cover/corebuild/host/halo_host
build.sh: compiled 31 sources for mips
build.sh: building app/core mips -> .../ui3/r15-cover/core/mips/libcore.a
== mips: 263 objects, 8 programs
build.sh: linked .../ui3/r15-cover/corebuild/mips/hibyui
core_rc=0
core host/halo_host     = 6,039,720 B
core mips/hibyui        = 17,101,096 B
core plain/libcore.a    = 2,872,992 B
core mips/libcore.a     = 13,743,556 B
```

(The r14 size table was measured at `4f09b47`, before `bc08bba` added
`lib_thumb.c` and `ui3_lockctl`; these are the current-tree sizes, not a pure
cover-fix delta.)

Memory note (measured `nm -S` on default MIPS
`ui2_screens_library.cpp.o` + source): album 64->120 fallback buffer
`g_cover120_fb` = 120*120*2 = **28,800 B** (`0x7080`); 11 B bookkeeping
(art 4, builds 4, valid 1, ox/oy 1+1) beside it = 28,811 B module statics.
`ui2_cover64_scale` stack scratch is `3 * 360 * 4 = 4,320 B` per call (source,
not a static). NP reuses the existing `g_np_px` (194,688 B; no new NP array,
`g_np_side_px`/`g_np_big_px` unchanged); fake provider unchanged (no new
buffers).

### R15.4 Limits / gaps

- Host-only, same as previous rounds: no device/adb/touch/audio/panel timing.
  `HIBY_CORE=1` was built/linked only, not run under hosttest.
- The fake `hui_fake_set_art_unavailable(1)` is global (all sizes including
  64), so the "all larger sizes fail while 64 ready" path is exercised by
  preloading the app 64 px cache for the new art, then setting the fake
  unavailable (only 312/240/360 hit the fake and fail; 64 is served from the
  app cache). No UI edit was made for a per-size fake failure hook.
- 240/360 startup fallback is no longer reachable with no old cover when 64 is
  ready (intended: 64 placeholder sets old-cover-up and only 312 is requested);
  the existing 240/360 fallback blocks remain covered with an old cover up and
  preloaded app caches + art unavailable, and are unchanged.
- NP `np_record_mismatch` checks the whole visible cover rect (interior +
  darkened 1 px edges) against the shipped `cover_312` record; no screenshot/
  OCR comparison is used. All cover checks compare against the independent
  reference implemented in hosttest or exact source/output pixels.
- No new UI bug/mismatch found in the cover-on-demand changes; all explicit
  no-record-while-64-ready checks pass in every frame tested.

## R15B. Round 15 Team B + cover-on-demand + Claude join hosttest coverage, final runs and gaps

Role `ui3-r15-hosttest` (opencode), main checkout `/Users/zeus/hub/hiby-r3-pro`
(`2d72f3d` cover-on-demand + uncommitted Team B round-2 and Claude join work).
Owned files only: `app/halo/port/hosttest/hosttest.cpp` and this report.
No UI/art/data/core/vendor/build.sh/docs edits, no commit/push, no device/adb.
`measured` = Hyperion runs below; `observed` = read in source; `not run` =
not exercised.

### R15B.1 What the harness now covers (and expectations intentionally updated)

Widgets/art:

- `w_blend` reference follows the screen-anchored 4x4 Bayer blend (Claude's
  uncommitted diff); verified by every widget/reference pixel test. Removed
  three helpers left unused by the round-2/join edits (`w_alpha5`,
  `row_pixel_diff`, `check_wheel_text`) so strict compile is warning-free.
- Art catalogue: **223 sprites**, `UI2_ART2_PACKED_BYTES=2,054,130`,
  `UI2_ART2_BYTES=2,069,639 <= 2,097,152` (headroom **27,513**); five
  `batt_*` pictures are manifest-only (not packed); new `index_tile` 116x116,
  `switch_track_on/off` 62x36, `switch_knob` 24x36 (20 px visible),
  `btn_playlist*` 40x40 with 9-slice `(18,18,40,0)`, `toast_error` 32x32,
  `vtrack_fill_off` 12x24 with `(12,0,10,10)` cover all old names + 9 new
  names. New screen-anchored origins checked phase-exact (origin passes,
  sprite-local fails) for `index_tile (16,182)` and all four playlist buttons
  `(8,39)`. Soft-shadow alpha dither checks 6 old sprites (18,523 soft dark
  pixels, 503 rows varying by phase); 63 boundary pixels whose 565-quantized
  RGB falls under 0.1 while pre-quantized RGB was above 0.1 are not
  multiples of 8 and are allowed by a <2 % guard; all remaining soft pixels
  are 32-step multiples of 8.
- Inset sheet widget exact slow reference: x21..338 card, `404-52*n` top,
  one `FAFAFA->B7B7B7` gradient over all rows, radius 10/8C8C8C edge,
  ACACAC/E2E2E2 separators, centred 230-max words baseline row+33, grey/blue
  rows, black tick/busy at 300,row+12, Cancel card 416..467 gradient/black
  edge/white baseline 448; hit rows/head/Cancel/outside/gap/clamp checks.
  `cancel_pressed` currently ignored by the widget is covered as a no-op
  against the same reference.
- Switch: old static `switch_on/off` references stay exact; new
  `ui2_switch_draw_anim` checks frames 0..8 exact against
  `switch_track_*` + `switch_knob` (visible 20 px, travel 40 px) + ON/OFF
  label; ON t=1 and OFF t=0 match the old static pictures exactly, no-label
  variant covered. New button kinds/labels/pressed states exact against
  `btn_playlist*`; `toast_error` exact and 32x32 triangle/cutout checks;
  `vtrack_fill_off` and alpha-153 knob checked.
- `index_tile` widget reference moved from old `106,182` 148x148 slab to
  `16,182` 116x116 + letter `UI2_TS_TILE` at `74,263`, alpha 255 and 214
  exact (`ui2_index_tile_draw_a`).

Now Playing output sheet (UI3 7.2):

- Old full-width header / 56 px rows / 64 px footer geometry replaced by the
  inset card: card top `404-52n` (1 row 352, 3 rows 248, 5 rows 144, 6 rows
  92), x21..338, rows 52, no header (old header band checked empty), chosen
  row black words + `check_black` at 300,row+12 (checked no blue words),
  Cancel card 416..467 white baseline 448. Taps above card, gap 404..415,
  x outside, below Cancel and Cancel all close, including while working
  (5 close modes); current row closes without `hui_output`, other row calls
  it; WORKING spinner pending row only / DONE tick moves / PORT refresh /
  5 s timeout; immediate and delayed failures keep old tick, no pending
  tick/spinner, and show the reason toast text (no header); BT navigation
  row closes+opens screen 30; Line Out pauses and never auto-resumes; closed
  sheet idle/damage clean; backdrop dark + `ui2_group_nowplaying_bar_dimmed`
  bar dim checked by pixels; `ui2_app_test_sheet_amount` and
  `ui2_now_output_sheet_open` hook exercised.
- Saved new proofs `r15_output_1row.png`, `r15_output_3rows.png`,
  `r14_output_6rows.png` (existing name).

Queue / library inset menus and buttons:

- Queue row menu/chooser tests updated to inset card: 7 rows top 40 (grey
  song head row0 + 6 actions), 5 rows top 144 (4 playlists + head), 2 rows
  top 300 (No Playlists + head), head tap closes without action,
  action i on row i+1 (Play Next/Add to Queue/Add to Playlist/Favourite/Go
  to Album/Song Info, chooser playlist select), Cancel/gap/x-outside close,
  pressed row blue; both the Queue page and **Now Playing in-page queue
  mode** (hold row opens menu, head/outside/gap/Cancel/actions/chooser) are
  tested. Queue chooser/loading/no-playlists existing coverage preserved.
- Library menus: Songs row menu 7 rows top 40 (grey song head + 6 actions),
  other/album menu 5 rows top 144 (grey album head + Play/Shuffle/Play
  Next/Add to Queue), Playlists menu 6 rows top 92 (grey playlist head +
  Play/Shuffle/Rename/Export/Delete), playlist chooser k+1 rows (4
  playlists -> top 144, no playlists -> 2 rows top 300); head/outside/gap/
  Cancel close; action mapping incl Rename keyboard, Play -> Now Playing,
  Add to Queue toast/queue growth, chooser add song/toast; pressed row blue.
- Playlist toolbar: exact pixel reference for `strip_tool` + two equal
  buttons x8..171 / x188..351, y39..76 (w164 h38); left normal
  `btn_playlist`, right lit `btn_playlist_lit`; `New/Edit` and `Add/Done`
  states; pressed left/right uses `_down` sprites; gap 172..187 is
  strip background; strict touch x8..172 left / x188..352 right / y43
  ignored, x7/x172/x187/x352 ignored (no pressed pixels), y44/60 accepted;
  New toast and Edit row menu preserved.
- Letter tile: exact screen reference over the un-tiled list proves standing
  force_rail states (`albums_index`, `songs_index`) draw alpha 214 at
  16,182 with white letter; rail press proves alpha 255 moving exact art;
  moving flip/release dirties and then idle clean; old `106,182` glyph
  checks replaced with new 16,182 tests; album/cover fallback tests kept.

Settings (UI3 4.1 / 7.3):

- Read-only `ui2_settings_test_row_rect(key,x,y,w,h)` used for stable keys:
  top (`bluetooth/wifi/sound/display/library/general/switch_off`), Sound
  (all 12), Screen&Sleep 9 (`screen_off/player_off/sleep_timer/
  charging_light/wallpaper/clock_face/time_on_wake/idle_screen/
  clock_while_charging`), General 12, Library/Storage, Rescan, About,
  Diagnostics 12, BT/WiFi including bt inner viewport scroll; scroll-applied
  rects checked for Screen&Sleep (max scroll 351 -> wallpaper 144 etc),
  General (355), Time (174). Unknown keys rejected.
- Layout retests: one-line title baseline +39, footnote +28 (Gain note
  baseline 281; USB disabled note at 345, no second line), group cards, keys.
- Claude join rows: Screen&Sleep 9 rows, head "Clock and idle page",
  Wallpaper/Clock Face values + navigation to `UI2_SCR_WALLPAPER` /
  `UI2_SCR_CLOCK_FACE` and back; Time On Wake toggles
  `display/time_on_wake`; Clock While Charging toggles `display/charge_clock`;
  Charging Light switch; Idle Screen row -> 4-choice page keys
  `idle_screen/{off,cover,clock,wall}` writes `display/idle_screen` and
  updates the row sub; Screen Off row reads live `halo_system_get_idle`
  off_ms (`Never/15 s/30 s/1 min/5 min`), choice page keys and words, 30 s
  sets off 30000/dim 15000, 15 s sets off 15000/dim 7500 (dim = off/2 when
  <15 s).
- Switch 8-frame slide on settings: Charging Light, Gapless toggle page,
  Sound inline Gapless, EQ toggle each measure exactly **8 dirty frames**,
  8 region changes, old static sprite at frame 8/rest, damage/idle clean;
  disabled BT switch stays pixel-static; old static switch sprites still
  exact at rest.
- EQ Off: blue on-fill count 567 -> 0; grey `vtrack_fill_off` pixels 696;
  knob centre luma 216 -> 198 (alpha 153); toggle back restores blue/idle.
- Date & Time page completely new tests: dark 6B6B6B->282828 page gradient
  + 141414 fixed strip; two 320x190 boxes x20..339 y40/y239, 0E0E0E fill,
  4 px 101010 grooves (24 h one; 12 h/date two), 38 px selection band
  gradients 8B8B8B->6A696E / 504F54->4A494E one-step/dither/hard step,
  regular-20 fading digits on 38 px rows with hr/min words, max scroll 174,
  card rows y438/502 unscrolled -> 264/328 scrolled, fixed Cancel/Save y416,
  hour/day/month/year taps, 38 px drags, 12 h AM/PM, 24 h switch after
  scroll, Time Zone subpage/save, Cancel, aliases. Old time geometry/colour
  tests were intentionally replaced; old action semantics preserved.
- `ui2_group_settings_bar_dimmed` unit check returns 1 on
  `volume_limit_confirm` and 0 on `max_volume`/settings top. App hook
  remains unwired (see R15B.4).
- Return-row fade tests (library/settings) kept passing.

Lyrics (UI3 7.3 #12):

- Independent wrap reference and screen tests: long spaced line wraps to at
  most 2 lines <=328 px, current white style, baselines 219/243 (second
  +24), short line stays single, non-current wrapped lines grey, unbroken
  long word char-cuts with `...` on line 2 (x within 16..344, two-line y
  span), drag at y80 does not scroll, drag at y360 scrolls, key panel
  y388..479 unchanged, title panel y32..95 unchanged; existing 42 px
  quad-out animation tests kept.

Existing Claude features: wallpapers, clock faces, idle page, real sleep
tests stay green without pixel expectation changes.

### R15B.2 UI finding (not edited; reported to main)

`app/halo/port/ui/ui2_screens_now.cpp:1848-1857` `lyric_draw_clipped` used to
save `hb`, set `hb.y = y0` (clamped to 98) and `hb.rows` without adjusting
`hb.buf`. `halo_row(y)` indexes `hb.buf + (y - hb.y) * hb.w`, so in the
y96..111 band the clipped rows were drawn 2 px too high. Found in round 15:
**32 pixels** of lyric ink leaked into title panel rows 96..97 (x=160..221)
with expected clip y98..387. **FIXED** in the owner's working tree: line
1854 now shifts `hb.buf += (size_t)(y0 - hb.y) * (size_t)hb.w` before
changing `hb.y/hb.rows`. The hosttest UI-FINDING log was removed and the
strict check (no diff in y32..97 including 96..97 and y388..479 for normal,
wrapped, non-current and scrolled wrapped lyrics) now passes; see R15C.

### R15B.3 Exact final commands and outputs (Hyperion via `third_party/remote/run`, nice -n10)

Scratch scripts/logs:
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-r15final/`
and `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-final/ht/`.

Hosttest build (Hyperion nice -n10): patches 0001..0005, only pre-existing
vendor `HALO_INLINE` warning, `compiled 36 sources for host`,
`hosttest_build_rc=0`.

10 same-directory cycles into one output dir (`cycle1..10 rc=0`) and 3 fresh
dirs (`fresh1..3 rc=0`), every run:

```text
states_rendered=226 pngs=340
damage: checks=2363 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=16194 static_states=283 static_dirty=0 live_states=37 live_dirty=21 live_presents=709
frames=74227 checks=12992 fails=0
```

Cycle/fresh log SHA: `cycle_unique_log_sha=1` (10 same-dir logs identical);
`fresh_unique_log_sha=3`; `all_unique_log_sha=4`. PNG validation on final
out: **340 PNGs, 0 bad, all 360x480, all 518,983 B**, `pngs.txt` 340 lines,
all local basenames present (manifest paths remain the remote scratch
mirror). Counts vs R15 cover-only: checks 11836 -> 12992 (+1156), PNGs
249 -> 340 (+91), states_rendered 221 -> 226 (Claude join states), frames
66293 -> 74227, damage checks 2303 -> 2363, idle frames 15664 -> 16194,
static_states 261 -> 283, live 34/19/707 -> 37/21/709 (join states).

Final hosttest PNG directory:
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-final/ht/out`

Session side-by-side (required path, 2,957,266 B at write time):
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-final/side_by_side.png`
(small preview `.../r15-final/side_by_side_small.png`, viewed). Ours vs
`ui3/ui3-final/out/heros/{np_plain,panel_child,panel_half,sheet}.png` and
`ui3/NEW-SCREENS.png`: our new inset cards match the spec card geometry/one
gradient/black tick/Cancel card; queue/library menus, two equal playlist
buttons, alpha-214/255 tile, Screen&Sleep scrolled rows, dark 5-row time
boxes with band/grooves/hr-min and fixed Cancel/Save, grey EQ off, two-line
lyrics/ellipsis and cover64 placeholder all match the round-2 intent. The
heros references are the earlier mock look; our app deliberately uses the
UI3 7.1 neutral Now Playing glass and the spec's own inset/time/EQ widgets,
so no unexpected new-item mismatch was seen. Switch crop frames 0..8 show
the knob sliding; `r15_lyrics_scrolled.png` is the proof for the clipping
finding above.

Viewed full-res: `r15_lyrics_ellipsis.png`, `r15_output_3rows.png`,
`r15_settings_screen_sleep_scrolled.png`, plus side-by-side preview.

### R15B.4 Strict compiles, builds, sizes and memory accounting (Hyperion, nice -n10)

Strict compile of `hosttest.cpp` (`-std=gnu++17 -O2 -g -pthread
-DHALO_BOARD_HIBY -DHALO_R3PRO -Wall -Wextra -Wpedantic
-Wno-unknown-pragmas -Wno-ignored-pragmas`, staged Halo includes; host
`c++`, MIPS `zig c++ -target mipsel-linux-musleabihf
-mcpu=mips32r2+nomadd4 -static`):

```text
host_rc=0 host_warnings=0 hosttest_host.o=5,813,512 B
mips_rc=0 mips_warnings=0 hosttest_mips.o=6,314,732 B
git diff --check: clean
```

Default build (`build.sh all`, fresh scratch dirs, patches 0001..0005, only
pre-existing vendor `HALO_INLINE` warning):

```text
build.sh: compiled 36 sources for host
build.sh: linked .../r15-final/default/host/halo_host
build.sh: compiled 36 sources for mips
build.sh: linked .../r15-final/default/mips/hibyui
default_rc=0
default host/halo_host = 4,235,896 B
default mips/hibyui    = 10,404,140 B
```

Core build (`HIBY_CORE=1 HIBY_CORE_BUILD=1 CORE_OUT=.../core
HIBY_BUILD_DIR=.../corebuild build.sh all`, fresh scratch dirs):

```text
build.sh: compiled 35 sources for host
build.sh: building app/core plain -> .../r15-final/core/plain/libcore.a
== plain: 263 objects, 8 programs
build.sh: linked .../r15-final/corebuild/host/halo_host
build.sh: compiled 35 sources for mips
build.sh: building app/core mips -> .../r15-final/core/mips/libcore.a
== mips: 263 objects, 8 programs
build.sh: linked .../r15-final/corebuild/mips/hibyui
core_rc=0
core host/halo_host     = 6,161,368 B
core mips/hibyui        = 17,470,616 B
core plain/libcore.a    = 2,876,112 B
core mips/libcore.a     = 13,754,384 B
```

RAM constants / module arrays (measured from headers/source, unchanged by
this role except art module): art2 223 sprites, packed arrays 2,054,130 B,
module 2,069,639 B (27,513 B headroom); library album 64->120 fallback
`g_cover120_fb` 28,800 B (+11 B bookkeeping); NP arrays unchanged
`g_np_px` 194,688 B, `g_np_side_px` 27,840 B, `g_np_big_px` 208,800 B
(NP reuses `g_np_px` for the 64 placeholder); soft field 45*60*3 = 8,100 B
(2 buffers 16,200 B); kept pages `UI2_KEEP_COUNT=3` x 360*480*2 =
1,036,800 B total. Hosttest adds no device static RAM (stack/static test
scratch only).

### R15B.5 Hooks / not run

- `ui2_group_settings_bar_dimmed` is defined in
  `ui2_screens_settings.cpp` and unit-tested (1 on `volume_limit_confirm`,
  0 otherwise), but **not called** from `ui2_app.cpp:2063-2066`; app bar dim
  for the volume-limit dialog was not asserted (do not claim app-side #7).
- Team A app-side items 7.3 #5 error toast sign/text, #6 toast on Home y and
  #11 key balloon are not applied here; hosttest tests widget/art support
  (`Ui2ToastSpec.error` / `toast_error` 32x32) and keeps existing app toast
  semantics; it does not assert new app-side behavior.
- `Ui2InsetSheet::cancel_pressed` is passed by callers but ignored by the
  widget; unit reference passes with both values, no blocker.
- Not run: device/adb/touch/audio/panel timing, `HIBY_CORE=1` hosttest
  execution (only core build/link), on-device idle/sleep timing, mips
  hosttest execution (hosttest links host only). No commit/push.

## R15C. Follow-up: 70721a5 press rule join, lyric clip fix, final current-tree runs

Role `ui3-r15-hosttest` (opencode), same owned files only (`hosttest.cpp` +
this report). Current tree: `dff4322` ("UI3 round 15 ...") on top of `70721a5`
("Nothing lights up under a finger that swipes or scrolls") + `26d34c7`, plus
the owner's working-tree fixes in `ui2_screens_now.cpp` (`hb.buf` clip shift)
and `ui2_widgets.cpp` (inset-sheet blue label gated by `ui2_press_shown`).
No UI/art/data/core/vendor/docs edits by this role; no commit/push/device.

### R15C.1 70721a5 press-rule join and `check_press_look()`

- Joined Claude's press rule: `ui2_press_tick()` / `ui2_press_shown()` in
  `ui2_widgets.cpp`, called from `ui2_app_tick()`; `ui2_button_draw` /
  `ui2_tool_button_draw` obey it; library pressed row visual now requires
  `ui2_press_shown()`; now-playing controls circle and queue pressed row
  wash require it; settings `row_to_spec()` sets
  `r.pressed = pressed && ui2_press_shown()`; owner's working-tree fix gates
  `ui2_inset_sheet_draw` blue label on `ui2_press_shown()`.
- `check_press_look()` existing `at[]` list kept and extended with round-2
  pages/points:
  `output_sheet (180,378)`, `queue_menu (180,118)`, `row_menu (180,118)`,
  `settings_screen (180,210)`, `playlists_toolbar (90,58)`,
  `time (90,440)`.
  For every state and each of rest/scroll/swipe: first 4 touch frames change
  nothing (0 changed frames), resting 100 ms shows a pressed look (changed
  pixels >200 on all states incl new ones), and scroll/swipe never sets
  `ui2_press_shown()` (lit count 0 across 25 move frames). All existing and
  new entries pass.
- Round-2 tests previously expecting an immediate pressed look were updated
  for 70721a5: Songs/queue menu pressed-blue checks now verify **not blue**
  before 100 ms, then blue after 6 more rest frames; playlist-toolbar press
  checks verify normal `New/Edit` toolbar early, exact `_down` sprite after
  100 ms rest, and gap/outside unchanged; actions/toasts unchanged.
- Direct inset-sheet pressed-row check on `output_sheet`:
  - first 4 frames: 0 changed pixels, 0 blue, `ui2_press_shown()==false`;
  - after 6 more rest frames: `ui2_press_shown()==true`, **1202 blue px** on
    the row, >80 changed pixels;
  - tap/up on the current row closes the sheet and leaves 0 blue;
  - a drag starting before the threshold stays black (0 blue) through the
    moves;
  - moving after the 100 ms rest and non-tap drag releases were the three
    findings in R15C.3; the owner fixed all three and R15D replaces the
    temporary logs with direct passing checks.

### R15C.2 Lyric clip fix verification

- Owner fix in `app/halo/port/ui/ui2_screens_now.cpp` `lyric_draw_clipped`:
  adds `hb.buf += (size_t)(y0 - hb.y) * (size_t)hb.w;` before setting
  `hb.y = y0; hb.rows = ...` (keeps `halo_row` aligned with the clipped
  band). The old UI-FINDING log was removed from hosttest and the report
  entry is marked fixed.
- Strict checks now pass: scrolled lyrics changed only inside y98..387;
  title panel **y32..97** (including rows 96..97) and key panel y388..479
  are byte-identical to the unscrolled page for normal, wrapped current,
  non-current wrapped, and scrolled wrapped/unbroken lyrics. All other
  round-15 lyric wrap/ellipsis/scroll/anim tests and Claude's wall, clock,
  idle and sleep tests stay green.

### R15C.3 UI findings from R15C (all fixed in R15D)

Status: all three are fixed by owner working-tree edits; see R15D.2. The
temporary non-fatal `UI-FINDING` logs are removed from hosttest.

1. `app/halo/port/ui/ui2_widgets.cpp:947-962` `ui2_press_tick()` only clears
   `g_press_shown` when it is already false (`!was ... delta > 4`). After a
   100 ms rest has made it true, moving the finger >4 px leaves it true and
   the pressed look stays lit. Measured: inset output row still appears blue
   (1202 px) after a post-rest move. Expected `(proposed)` clear on move
   away. Hosttest logs `UI-FINDING: ui2_widgets.cpp:947-962 ...`.
2. `app/halo/port/ui/ui2_screens_now.cpp:2382-2394` (`np_output_touch`) only
   clears `out_arm` when `fm.tap`; a non-tap drag release that leaves the
   output sheet open leaves `out_arm` set, so with only `ui2_press_shown()`
   true again after lift the pressed row label stays blue (**1202 px** at
   draw use line 2099). Expected clear on release/drag. Logged as
   `UI-FINDING: output sheet drag release leaves pressed row blue ...`.
3. `app/halo/port/ui/ui2_screens_now.cpp:2903-2918` (`queue_menu_touch`) only
   clears `menu_arm` on a tap; a non-tap drag release that leaves the queue
   row menu open leaves the action row pressed blue (**881 px** via line
   1434) after lift. Expected clear on release/drag. Logged as `UI-FINDING:
   queue row menu drag release leaves pressed action row blue ...`.
These issues did not affect the new rule's primary case (a swipe/scroll that
starts on a touch never lights up); they occurred only after a 100 ms rest
or on a non-tap drag release. In R15C hosttest logged them non-fatally so
the suite stayed green until the UI owner fixed them. R15D verifies the
fixes and found no regression or remaining mismatch.

### R15C.4 Final current-tree commands/results (Hyperion, `nice -n10`)

Hosttest build: patches 0001..0005, only pre-existing vendor `HALO_INLINE`
warning, `compiled 36 sources for host`, `hosttest_build_rc=0`.

10 same-directory cycles + 3 fresh dirs all `rc=0`; every run:

```text
states_rendered=226 pngs=340
damage: checks=2363 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=16194 static_states=283 static_dirty=0 live_states=37 live_dirty=21 live_presents=709
frames=81418 checks=13210 fails=0
```

Cycle/fresh log SHA: `cycle_unique_log_sha=1` (10 identical same-dir logs),
`fresh_unique_log_sha=3`, `all_unique_log_sha=4`. PNG validation on final
out: **340 PNGs, 0 bad, all 360x480, all 518,983 B**, `pngs.txt` 340 lines,
0 local basename missing. Counts vs prior R15B run: frames 74227 -> 81418
(+7191), checks 12992 -> 13210 (+218), states 226, PNGs 340, damage checks
2363, idle frames/states/live unchanged. Final PNG dir (same path):
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-final/ht/out`
(refreshed; `r15_lyrics_scrolled.png` now shows no rows 96..97 leak).
Side-by-side refreshed and re-viewed:
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-final/side_by_side.png`
(2,958,106 B) — static contents visually unchanged; helper preview
`side_by_side_small.png` viewed.

Strict hosttest compiles (same flags/include setup as R15B):

```text
host_rc=0 host_warnings=0 hosttest_host.o=5,910,008 B
mips_rc=0 mips_warnings=0 hosttest_mips.o=6,411,732 B
git diff --check: clean
```

Default `build.sh all` (fresh scratch, patches 0001..0005, vendor warning
only): `compiled 36 sources for host/mips`, `default_rc=0`;
host `4,236,424 B`, MIPS `10,409,108 B`.

Core `HIBY_CORE=1 HIBY_CORE_BUILD=1` fresh scratch build:
`compiled 35 sources for host/mips`, 263 core objects / 8 programs,
`core_rc=0`; host `6,178,408 B`, MIPS `17,475,584 B`, plain `libcore.a`
`2,876,112 B`, MIPS `libcore.a` `13,754,384 B`.

Memory/module accounting unchanged: art module `2,069,639 B` (223 sprites,
packed `2,054,130 B`, headroom `27,513 B`), album 64->120 fallback
`28,800 B` + 11 B bookkeeping, NP `g_np_px` 194,688 B / sides 27,840 B /
big 208,800 B, soft field 8,100 B (2 buffers 16,200 B), 3 kept pages
1,036,800 B.

### R15C.5 Hooks / not run (unchanged)

- App-side hooks still not applied: volume-limit dialog bar dim call
  (`ui2_group_settings_bar_dimmed` unit-tested 1/0 only),
  7.3 #5 error toast sign/text, #6 toast on Home y, #11 key balloon.
  Hosttest tests only widget/art support and keeps existing app semantics.
- `Ui2InsetSheet::cancel_pressed` remains ignored by the widget.
- Not run: device/adb/touch/audio/panel timing, `HIBY_CORE=1` hosttest
  execution (core build/link only), mips hosttest execution. No commit/push.

## R15D. Follow-up: owner fixes for press clear and drag release; final checks

Role `ui3-r15-hosttest` (opencode), same owned files only (`hosttest.cpp` +
this report). Current tree: `dff4322` plus owner's working-tree fixes in
`ui2_widgets.cpp` and `ui2_screens_now.cpp`; no UI/art/data/core/vendor/docs
edits by this role, no commit/push/device.

### R15D.1 Changes to hosttest

- `check_press_look()` kept all existing and new-round states:
  `output_sheet`, `queue_menu`, `row_menu`, `settings_screen`,
  `playlists_toolbar`, `time` all still pass early/rest/scroll/swipe rules.
- Direct checks for the owner's fixes (all pass):
  - **Rest / move clear / stop / release** on inset output row, queue
    action row, and toolbar button. 4 early frames change nothing; 6 more
    rest frames show pressed (`output_sheet`: 1202 blue px; `queue_menu`:
    881 blue px; toolbar: >200 changed px).
  - Halo input eases the first jump from a rested finger over the first two
    reports, so the test drives a continuous drag and asserts on the first
    frame where the measured finger is >4 px from rest: output row clears at
    step 2 x=189.14 (`shown=0 blue=0`), queue action row clears at step 2
    x=189.14 (`shown=0 blue=0`), toolbar button clears at step 2 x=80.86
    (baseline restored). Following moving frames never relight; 10 stopped
    frames (>100 ms) while `halo_finger.dragging` is true stay off; release
    restores baseline.
  - **Output sheet** drag release over the action row and release outside
    the card both leave the sheet open (`sheet_amount>0.99`, screen 17),
    row blue 0, snapshot equal to baseline, damage clean and idle 10f clean
    (0 bands/dirty/presents). Cancel still closes (`amount<0.01`).
  - **Queue row menu** drag release over an action row and release outside
    the card both leave the menu open (screen 16), action row blue 0,
    snapshot equal to baseline, damage clean and idle 10f clean. Head row
    and Cancel still close to the Queue page snapshot.
  - **Playlists toolbar** left button rest -> move clears -> more moves
    stay off -> stop while dragging stays off -> drag release over the same
    button restores baseline without activating New (screen 10, no toast).
    The drag moves leftward so it does not start the rightward back-swipe.
- The lyric clip checks from R15C.2 stay strict and green.

### R15D.2 UI fixes verified (working tree, not edited by me)

1. `ui2_widgets.cpp` `ui2_press_tick()` (`947-962`): removed the `!was`
   guard on `>4 px` movement, so a post-rest move clears `g_press_shown`
   and resets the rest timer/position; pressed look only returns after
   another 100 ms rest while not dragging. Measured: early frames 0 changed,
   rest 1202/881 blue px, first >4 px moved frame `shown=0 blue=0`.
2. `ui2_screens_now.cpp` `np_output_touch()` (`2382-2394`): any release
   captures then clears `out_arm` and dirties when non-tap with an armed
   row. Non-tap drag release over the row or outside leaves the sheet open
   with 0 blue px and baseline pixels.
3. `ui2_screens_now.cpp` `queue_menu_touch()` (`2903-2918`): any release
   captures then clears `menu_arm` and dirties when non-tap with an armed
   row. Non-tap drag release over an action row or outside leaves the menu
   open with 0 blue px and baseline pixels.
All three prior `UI-FINDING` logs are removed; no new UI mismatch/regression
was found.

### R15D.3 Final current-tree commands/results (Hyperion, `nice -n10`)

Hosttest build (fresh scratch, patches 0001..0005, vendor `HALO_INLINE`
warning only): `compiled 36 sources for host`, `hosttest_build_rc=0`.

10 same-directory cycles + 3 fresh cycles all `rc=0`; every run:

```text
states_rendered=226 pngs=340
damage: checks=2368 total_shadow_mismatch=0 total_fb_mismatch=0
idle: frames=16244 static_states=288 static_dirty=0 live_states=37 live_dirty=21 live_presents=709
frames=81093 checks=13292 fails=0
```

Delta vs R15C (previous follow-up run): checks 13210 -> 13292 (+82),
damage checks 2363 -> 2368 (+5), idle frames 16194 -> 16244 (+50),
static states 283 -> 288 (+5), frames 81418 -> 81093 (-325); states/PNGs
unchanged (226/340). Same-directory log SHA `unique=2` only because the
diagnostics SD free-space line changed `177.1 / 994.7 GB` -> `177.2 /
994.7 GB` after cycle 7; all counters/checks/fails identical (fails=0).
Fresh log SHA `unique=3` because selected output paths are logged; all
counts/checks final lines identical, fails=0.

PNG validation on refreshed final out (`.../ui3/r15-final/ht/out`):
**340 PNGs, 0 bad, all 360x480, all 518,983 B**, `pngs.txt` 340 lines,
0 manifest basenames missing, 0 extra PNGs. New logs/artifact dirs:
`.../ui3/r15-final/ht/hyperion_hosttest_r15fix.log`,
`.../ui3/r15-final/ht/strict_hyperion_r15fix.log`,
`.../ui3/r15-final/ht/builds_hyperion_r15fix.log`,
`.../ui3/r15-final/ht/cycles_summary_r15fix.txt`, and
`.../hibybuild-r15fix/` (mirrored cycles/fresh logs).

Strict hosttest compiles (same flags/include setup as R15B/R15C):

```text
host_rc=0 host_warnings=0 hosttest_host.o=6,076,248 B
mips_rc=0 mips_warnings=0 hosttest_mips.o=6,567,624 B
git diff --check: clean
```

Default `build.sh all` (fresh scratch, vendor warning only):
`compiled 36 sources for host/mips`, `default_rc=0`; host `4,236,248 B`,
MIPS `10,409,296 B`.

Core `HIBY_CORE=1 HIBY_CORE_BUILD=1` fresh scratch build:
`compiled 35 sources for host/mips`, 263 core objects / 8 programs,
`core_rc=0`; host `6,161,720 B`, MIPS `17,475,784 B`, plain `libcore.a`
`2,876,112 B`, MIPS `libcore.a` `13,754,384 B`.

Memory/module accounting unchanged (no art/data/core edits): art module
`2,069,639 B` (223 sprites, packed `2,054,130 B`, headroom `27,513 B`),
album 64->120 fallback `28,800 B` + 11 B bookkeeping, NP `g_np_px`
194,688 B / sides 27,840 B / big 208,800 B, soft field 8,100 B (2 buffers
16,200 B), 3 kept pages 1,036,800 B.

### R15D.4 Hooks / not run (unchanged)

- App-side hooks still not applied: volume-limit dialog bar dim call
  (`ui2_group_settings_bar_dimmed` unit-tested 1/0 only), 7.3 #5 error toast
  sign/text, #6 toast on Home y, #11 key balloon. `Ui2InsetSheet::cancel_pressed` remains ignored by the widget.
- Not run: device/adb/touch/audio/panel timing, `HIBY_CORE=1` hosttest
  execution (core build/link only), MIPS hosttest execution. No commit/push.
