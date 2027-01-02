# ui2-polish — round 8 look fixes after ui2-look.md (claude #711)

Owner: `ui2-polish` (subagent, opencode session ses_d2c1). Date: 2027-01-02.
Started from `154f37d` + working tree; during the task another worker committed
`6f93d21` and was editing shared files concurrently. I preserved those edits and
left the files claude asked to hold (`ui2_app.cpp/.h`, `ui2_widgets.cpp`,
`ui2_draw.*`, `ui2_screens_library.cpp`) alone after reporting the one conflict
below. No commit/push, no device/adb/emulator/audio. No edits to
`hiby_display.c`, `halo_system.cpp`, `app/core`, `hosttest/`, `halo_music_ui.*`,
`build.sh`, `assets/ui2`, `docs/design/ui2`, `ui2_art2` or tools. No Apple
pictures/fonts/crops, no GPL/LGPL, no private/secrets dirs opened.

Files changed by `ui2-polish` (only these + this report):

- `app/halo/port/ui/ui2_app.cpp` — dialog dark slot, bar-overlay dim support, uppercase keycaps.
- `app/halo/port/ui/ui2_widgets.cpp` — `ui2_dim_page_buf` x0/y0 indexing fix.
- `app/halo/port/ui/ui2_screens_library.cpp` — row-menu bar-dim signal.
- `app/halo/port/ui/ui2_screens_now.cpp` — output-sheet/queue-menu bar-dim signal, queue loading, stale NP cover, lyrics unavailable, in-page queue toolbar arg.
- `app/halo/port/ui/ui2_screens_settings.cpp` — EQ pre-amp width.
- `app/halo/port/ui/halo_ui_data_fake.cpp` — filter/DSD short labels, spec EQ presets (names/order/bands).
- `app/halo/port/ui/halo_ui_data_core.cpp` — filter/DSD short labels, spec EQ preset names.
- `app/halo/port/reports/ui2-polish.md` — this report.

Labels: **measured** = computed from round-8 hosttest PNGs and compared with the
mockups in the scratch `uiwf/mock/` directory; **observed** = read in source;
**not run** = not exercised on the player. Lines are from the working tree at
the time of writing (concurrent claude edits can shift them).

## 1. Fixes (ui2-look.md section 4)

### 4.1 [HIGH] Confirm / battery-low dialog pure-black backdrop — fixed

- `ui2_app.cpp:2503-2511` `ensure_kept_dark()` now renders the whole current page
  (content + bar) directly into `UI2_KEEP_DARK`
  (`render_kept_chrome(app, UI2_KEEP_DARK, *top, true)`) and then dims that
  filled buffer with `ui2_dim_page_buf(g_keep[UI2_KEEP_DARK], ..., 0.395f)`.
  Previously it rendered into `UI2_KEEP_B` and dimmed untouched `UI2_KEEP_DARK`.
- `ui2_widgets.cpp:974-1000` `ui2_dim_page_buf()` now indexes `row = fb + y * stride`
  and `row[x]` instead of ignoring `x0/y0` (wrote at `(0,0)`). Full-screen call
  stays byte-identical to the documented reference.
- Measured (new render / old render / mock):
  - `state_settings_confirm_off.png`: pure-black pixels **0.71 %** (old 72.43 %,
    mock 1.19 %); mad vs mock **7.76** (old 68.11), <=8 **78.02 %** (old 26.77 %).
  - `state_battery_low.png`: pure-black **1.23 %** (old 75.06 %, mock 1.49 %);
    mad **8.36** (old 66.07), <=8 **79.71 %** (old 25.36 %).
  - Visually inspected crop: Settings/Albums page is evenly darkened including
    the bar/time/back/card content; dialog box coordinates unchanged.
- Note on hosttest `UI-FINDING: ui2_dim_page_buf ignores nonzero x0/y0`: its
  heuristic checks whether anything in `[0..63, 0..47]` changed after dimming
  rect `(40,20,64,48)`. A correct dim now changes the intersection
  `x40..63, y20..47` (672 px > 100), so the non-failing log line still prints;
  the function itself now dims the requested origin.

### 4.3 [MED] Row-menu top bar stayed bright silver — fixed (also output sheet / queue menu)

- App-side overlay bar dim without touching headers/input:
  - `ui2_app.cpp:24-25` weak hooks `ui2_group_library_bar_dimmed` /
    `ui2_group_nowplaying_bar_dimmed`; `ui2_app.cpp:1852-1866`
    `page_bar_dimmed()` + `draw_page_bar()` draw the bar then, only for modules
    reporting a dark overlay, apply the same `000000 60 %` (`ui2_fill_alpha ... 153`)
    over `y 0..31`. Used by `draw_page_full()` (`:1873`) and `render_kept_chrome()`
    (`:1898`).
  - `ui2_screens_library.cpp:2414-2422` reports row menu open (screen-guarded to
    library screens + album page so other pages' private state is never read).
  - `ui2_screens_now.cpp:1942-1951` reports queue row menu open (Queue screen and
    Now Playing in-page queue) and output sheet open (`output_open`/`output_anim`).
- Touch/back unchanged: a press above the sheet still closes it through the
  module's existing claim (library `menu_update`, now `queue_menu_touch`); the
  dimmed bar is not a dead image. Row menu Add to Queue/Cancel, queue hold/Cancel
  and back-swipe blocking still pass hosttest.
- Measured:
  - `state_row_menu.png`: full-frame mad vs mock **5.53** (old 13.66), <=8
    **93.59 %** (old 87.97 %); 11,354 bar pixels changed. Pixel `(200,10)` new
    `(90,93,90)` vs mock `(90,89,90)` (old `(222,227,231)`). Sheet body unchanged.
  - `state_output_sheet.png`: mad **5.85** (old 7.54), <=8 **82.43 %** (old 78.93 %);
    bar pixels at y10/20/31 now equal mock (`(16,20,16)`, `(0,4,8)`, `(0,0,0)`).

### 4.4 [MED] Digital Filter labels / truncation + DSD label — fixed

- `halo_ui_data_fake.cpp:293-297` and `halo_ui_data_core.cpp:151-155`:
  - `kOptFilter` = `Fast, low latency`, `Fast, phase corrected`, `Slow, low latency`,
    `Slow, phase corrected` (UI2-SPEC v2 section 10 / choice_page mock).
  - `kOptDsd[2]` = `Native` (spec table; was `Native DSD`). `disopts` unchanged
    (`0x6`), so DoP/Native stay grey/disabled.
- Verified renders: `screen_22_Digital_Filter.png` / `state_choice_page.png` rows
  fit with no ellipsis (mad vs mock 10.05 -> **7.84**, <=8 93.32 %); Sound row
  summary shows `Slow, low latency`; DSD page shows `Convert to PCM` blue +
  grey `DoP`, `Native` and foot note.

### 4.5 [MED-LOW] Keyboard lowercase keycaps — fixed

- `ui2_app.cpp:2222-2225` removed the lowercase/shift label rewriting in
  `draw_keyboard()`; keycaps now render the spec/mock uppercase rows
  `Q W E R T Y ...` always. `kb_activate()` (`:2150-2160`) still types lowercase
  with shift off, so search/rename behavior is unchanged.
- Measured: `screen_14_Search.png` mad vs mock 12.91 -> **11.29**, <=8 82.24 ->
  82.96 %; 3,513 px changed in keyboard region. Visual crop confirms uppercase.
  Hosttest typed `"har"` and search flow still pass.

### 4.7 [LOW] EQ pre-amp clipped to `Pre -10.0...` — fixed

- `ui2_screens_settings.cpp:1974-1981`: subtitle max width 110 (left), pre-amp
  remains right-anchored at x264 with max width **140** (was 90). Rendered
  `state_eq_curve.png` / `state_eq_on.png` now show `Pre -10.0 dB` fully readable
  next to `Custom`; 904 header pixels changed; visual crop checked.

### 4.8 [LOW] Queue loading text overlapped rows — fixed

- `ui2_screens_now.cpp:584-616`: compute `loading = force_loading || (count==0 &&
  state==LOADING)` once; when loading, skip drawing queue rows and draw only the
  header + `Loading... / Preparing queue` (or empty words when not loading).
- Measured: `state_queue_loading.png` 143,534 px changed from old render; row-0
  bright pixels 4,030 -> **0**, loading text still present (1,271 bright pixels);
  visual crop shows no collision. `queue_empty` words unchanged.

### 4.9 [LOW] Now Playing no-track kept stale cover — fixed

- `ui2_screens_now.cpp:207-220` `ensure_np_cover()` clears `g_np_valid /
  g_np_show_cover / g_np_dark_valid / g_np_art / g_np_src_px` when
  `!app.has_track` and reports the change; `:804` `with_cover` also requires
  `app.has_track`.
- Measured: `state_now_playing_no_track.png` cover region `(24,76)-(336,388)` is
  now byte-identical to the default-record `state_now_playing_no_cover.png`
  (old was identical to the stale striped playing cover); titles show
  `Nothing playing / Tap play to start`.

### 4.10 [LOW] Lyrics unavailable, EQ presets, in-page queue toolbar — fixed

- **Lyrics unavailable**: `ui2_screens_now.cpp:1666` sets
  `lyrics_force_unavailable` whenever the page is opened in
  `UI2_NP_MODE_LYRICS_UNAVAILABLE`, independent of `has_lyrics`; `:1878-1886`
  keeps `now_playing_lyrics_unavailable`/`lyrics_unavailable` on that branch
  and preserves `lyrics_no_lyrics`/`no_lyrics` on the provider "No lyrics"
  branch. Rendered state shows `Lyrics unavailable`.
- **EQ preset names/order** (`halo_ui_data_fake.cpp:277-292`,
  `halo_ui_data_core.cpp:147-151`): now match UI2-SPEC v2 section 10 and
  `app/core/engine/eng_dsp.c` (`eng_eq_preset_names/eng_eq_presets`):
  `Custom, Pop, Blues, Classic, Jazz, Rock, Dance, Metal, Voice, Flat`; fake
  preset bands copied in the same order (row 0 user/Custom, row 9 Flat). Fixes
  both the fake look and a real device mismatch where core bands/names follow
  the spec order while the UI data layer still had the old order. Flat button
  still finds `Flat` by name (index 9); `state_eq_presets.png` shown correct.
- **In-page queue toolbar hook**: `ui2_screens_now.cpp:1659-1671` now treats
  NP-queue `arg & 2` as toolbar-open (not output sheet) and `toolbar_open =
  (arg & 2) != 0`; `state_now_playing_queue_toolbar` renders the Clear/Edit
  toolbar and rows at y84 instead of being identical to `now_playing_queue`;
  hosttest's non-failing `UI-FINDING: ... toolbar (arg ignored)` line is gone.

## 2. Verification

- **Strict host + MIPS compile** (local `c++` clang and `zig c++ -target
  mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4`, `-std=gnu++17 -O2 -Wall
  -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO`, staged Halo/shim headers)
  of all 7 changed source files: rc=0, **0 warnings**.
- **Full build on Hyperion** (`third_party/remote/run`, `nice -n 10`):
  - default `./app/halo/port/build.sh all`: compiled 29 host + 29 mips, linked
    both, rc=0 (only pre-existing vendor `HALO_INLINE` warning).
  - `HIBY_CORE=1 CORE_OUT=.../corewf/ui2-switch-core ./app/halo/port/build.sh all`:
    28 host + 28 mips, rc=0 (same vendor warning).
- **Hosttest** (rebuilt in scratch `hibybuild-polish-ht`, not edited):
  - build rc=0; two runs on this fix tree (before claude's next in-progress
    edit): run #1 5120 checks / 2 known flaky Home-pager failures, run #2
    **5120 checks, 0 fails**, damage 1926 checks 0 mismatches, idle 169 static
    clean, 198 PNGs. `screen_count=38`, search keyboard, queue/row-menu, EQ
    presets, lyrics, phase-1 UI2 widget references all pass.
  - After my small screen-guard addition to the two bar-dim hooks, claude was
    mid-edit adding an early text-outside-band return in `ui2_widgets.cpp`; a
    rebuild at 06:46 showed 4 failures in the widget text-width checks
    (`tabular style returned width 0`, `ellipsis width 0 > max_w 120`, `fade
    visible width 0 expected 120`, `tabular ellipsis width 0 > 60`) caused by
    that concurrent early return (they call text helpers outside a covering
    band), reported to claude (#778). No failure came from the bar-dim hooks;
    strict host/mips compile after the guard was clean.
- **Measured renders** used the hosttest PNGs (`hibybuild-polish-ht/out`) and
  Python/Pillow against `uiwf/mock` (no images copied into the repo). Visual
  crops inspected: confirm dialog, battery low, row menu, filter, DSD, Sound,
  search keyboard, EQ pre-amp, lyrics unavailable, queue loading, NP no-track,
  queue toolbar, EQ presets.

## 3. Remaining gaps / not done

- **4.2 [HIGH art gap] NP / controls / lyrics / lock / queue-header backdrops**
  — intentionally not changed (perf/art risk, documented precisely):
  - Current renders use procedural cover-average gradients and darkened cover /
    `wall_graphite`, not premade blurred-cover panels (`np_back`, `np_overlay`,
    `np_dark`, `cover_shadow` are not in the shipped 174 sprites). Layout and
    bars match; measured unchanged: Now Playing mad **57.50**, <=8 8.79 %, >48
    63.95 %; controls 45.69 / 10.34 / 50.99; lyrics 53.40 / 10.03 / 47.05;
    lock 55.60 / 0.89 / 67.13; queue header (y32..76) mad 41.92 / 1.67 %; NP bar
    mad 12.30 / 92.77 %. Mock blurs the cover per song.
  - Why not in this pass: live blur/scaling is forbidden and the first-open
    budget is ~2.2 ms; app kept pages + cover cache use 1,819,392 B (1.735 MiB)
    plus module cover arrays 389,376 B = **2,106,768 B (2.009 MiB)**; a single
    360x480 RGB565 per-song panel is 345,600 B (total 2,554,368 B = 2.436 MiB,
    only one panel fits and no queue/lock or second blurred panel), and
    per-song blur cost is unmeasured on the player. Needs either generated
    per-song premade panels (spec/art budget decision) or an updated mock/spec.
  - Related long-title behavior remains fade/ellipsis rather than the spec's
    2 s wait / 40 px/s slide.
- **4.6 Search typed live results while keyboard is open** remains the known
  modal-keyboard gap: the app keyboard freezes page update; results appear on
  Done (`search_results`) as before. Not changed here.
- Row menu background is still the module's live 60 % fill (bar now dimmed with
  the same fill) rather than a kept pre-dimmed page copy; visually matches mock
  (mad 5.53) and causes no idle redraw, but the spec wording "copy darkened
  before" is only fully met by the dialog path. Moving row menu onto the app
  kept-dark page is a later cleanup.
- Hardware-enabled Bluetooth/Wi-Fi/USB render branches still not exercisable
  with fake caps=0 (unchanged); no on-device timing/touch/audio was run.
