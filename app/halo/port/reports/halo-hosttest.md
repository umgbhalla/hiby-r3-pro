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
