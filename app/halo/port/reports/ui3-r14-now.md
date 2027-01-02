# ui3-r14-now — ROUND 14 team B pages (UI3 round 1 items 1-4)

Owner: ui3-r14-now (HEAD 60a1ebf + round-14 team B changes).
Files changed (only owned paths):

- `app/halo/port/ui/ui2_soft.h`, `ui2_soft.cpp` (new)
- `app/halo/port/ui/ui2_screens_now.cpp`
- `app/halo/port/ui/ui2_widgets.h`, `ui2_widgets.cpp`
- this report

No edits to `ui2_app.*`, `ui2_screens_misc/library/settings/home.cpp`, `halo_*`,
`ui3_shade.*`, `ui2_art2.*`, `halo_ui_data*`, hosttest, app/core, docs, vendor.
No commit, push, device or adb. No Apple assets/fonts/screenshots.

## 1. Shared blurred cover field (`ui2_soft.*`, UI3 2.2 / 9 item 13)

API (C++ linkage, includes only `stdint.h` + `halo_ui_data.h` in the .cpp):

```c
#define UI2_SOFT_W 45
#define UI2_SOFT_H 60
const uint8_t *ui2_soft_field(uint32_t art);   // 45*60x3 RGB or NULL
bool ui2_soft_build(uint32_t art, const uint16_t *cover, int px);
uint32_t ui2_soft_art(void);
void ui2_soft_clear(void);
const uint8_t *ui2_soft_current_field(void);   // raw field incl. art 0 default
void ui2_soft_row(const uint8_t *field, int screen_y, int *r, int *g, int *b); // 360 ints each
```

- Memory: field 8,100 B + scratch 8,100 B = 16,200 B in `ui2_soft.cpp`.
  Now Playing module arrays are now `g_np_px` 194,688 + `g_np_side_px` 27,840 +
  `g_np_big_px` 208,800 = 431,328 B (was 561,288 B: `g_np_title_px` 47,520
  and `g_np_ctrl_px` 66,240 removed, `g_np_soft/tmp` moved out). Net -113,760 B
  of Now Playing static RAM.
- Algorithm: full square cover (240 or 312) sampled 4x4 per 8 px cell into a
  45x60 grid mapped to the 360x480 frame (no crop, no mirror), same separable
  13-tap blur, grey + 1.1 chroma mix, ^1.45 LUT curve, 92nd-percentile
  normalize <= 0.26 as before.
- `ui2_soft_field(art)` returns only the field for `art`. Pending/new art returns
  NULL. While `hui_art_pending(art,240)` it does not call `hui_art` again; once
  the pending load clears (after `HUI_EV_ART`) the next call fetches 240 px once
  and builds. Unavailable art is remembered as failed (no per-frame calls).
  `art == 0` always returns NULL; the Now Playing default-record field is built
  under art 0 so the lock page never sees it as the song's field.
- `ui2_soft_build(art, cover, px)` builds from a full square 240/312 cover the
  caller owns; Now Playing calls it with its 312 cover when stored.
- Lock page usage: call `ui2_soft_field(art)` from update/event (also dark, on
  `HUI_EV_TRACK`), draw gradient until non-NULL, apply 62 % + clip 90; use
  `ui2_soft_row(field, y, r, g, b)` for screen-aligned rows (cell centres 8 px,
  360x480 offsets as before) or the 45x60 array directly. Never call from draw.

Now Playing cover flow was kept: 312 first, 240/360 fallback, old cover stays
up while 312 is pending, default record media under art 0, `ensure_np_cover`
now builds media via `ui2_soft_build` (no extra `hui_art` call from draw).

## 2. Now Playing neutral glass (UI3 7.1)

`ui2_screens_now.cpp` draws fixed neutral surfaces band-clipped, no cover colour
and no per-song stored panels:

- Title glass: y0..31 is the app bar (`bar_dark` art now neutral 3B3B3B->2E2E2E);
  page draws y32 line 3F3F3F, y33..97 gradient 343434 -> 2A2A2A.
- Controls sheet over cover y98..205 (108 px): stops 98/99 2A2A2A, 158 232323,
  205 1C1C1C, with alpha fade; `bar_shadow` at y206..211.
- Key panel y388..479: 388 4B4B4B, 389 3F3F3F, 408 333333, 439 2C2C2C,
  440..479 flat 272727; grooves x119 (171717) + x120 (3A3A3A) and x240 + x241,
  y392..436.
- Cover: 312 cover cropped rows 11..300 (312x290) at 24,98; sides from the
  shared soft field with the old shadow falloff; lyrics dark = shared field
  *0.62 (neutral dark fallback).
- Times: base 118; elapsed left x15 max 60, remaining right x345 max 60;
  centre "N of M" max 160, live format max 320. Seek line x15 y128 330x14
  `silver_track`/`silver_fill`, `metal_knob` 26 centre y135.
- Five signs: centres 36+72i, y178, 40x40 pictures at (16+72i, 158); pressed
  circle at (36+72i, 178) r24.
- Transport: `sym_*` 56x56 at x32/152/272, y385.
- Volume row: `sym_speaker_3` 32x32 at 320,442 (blue tint 0x236CC4 when
  `app.pb.port == HUI_PORT_BLUETOOTH`; no `sym_speaker_3_blue` sprite shipped);
  no left speaker. Volume slider: x15 y452 276x14 `silver_track`/`silver_fill`
  (9-slice r7 caps), `metal_knob_big` 30 at y444, margin 15: centre 30..276,
  knob ends at x291, fill_extra 0. Fixed volume draws the same line at 40 %
  alpha (102/255), no reaction, no "Fixed volume" words, Output sign stays.
- Touch zones: cover normal y98..388 opens; cover with sheet y206..388 hides;
  seek x0..360 y108..154; five signs x72i y154..206; transport x120i y388..436;
  volume x0..300 y436..480 (drag anywhere in y436..480 won), Output x300..360
  y436..480 (drag from Output still turns volume; only a tap opens the sheet).
- Queue and Song Info headers use the same neutral stops clipped to y32..75.
- Lyrics/marquee/queue/Song Info/live caps and scrub fine-drag (travel now 330)
  preserved. State size static_assert <= 1024 still passes.

## 3. Output sheet real switching (UI3 7.2, 9 items 1-2)

Uses data API: `hui_output(port)`, `hui_get_output` (data header also read for
semantics), `HUI_EV_OUTPUT` (id=port, value `HUI_OUT_WORKING`/`HUI_OUT_DONE` or
negative `HUI_ERR_*`, text reason), `HUI_EV_PORT`. No fake 600 ms timer.

- Options built from the app snapshot in order: Headphones (always); Balanced
  2.5 mm, Line Out, S/PDIF, USB DAC only when `app.services.jacks` has the bit;
  connected Bluetooth device name (`services.bt_name` or "Bluetooth") when
  `services.bt == CONNECTED`; else "Bluetooth" when BT is on (`bt_setting_on`
  or link not OFF/UNAVAILABLE) which navigates to `UI2_SCR_BT` and closes the
  sheet. "Night Drive" removed.
- Tick drawn with packed `check_black` at (300, y+12) on the row whose port
  equals `app.pb.port` (Headphones also matches `HUI_PORT_OFF`).
- Tapping a different available row calls `hui_output(port)`. Immediate
  negative return -> failed: sheet stays open, old tick, reason
  `ui2_err_label(rc)` in the sheet header and toast. Accepted -> working:
  `busy_0..11` spinner (83 ms, dirty only while working) on the pending row,
  old tick stays; 5 s timeout -> failed with old tick + "Timed out" + toast.
  `HUI_EV_OUTPUT DONE` or `HUI_EV_PORT` -> refresh playback snapshot, close
  sheet, tick follows the new port; `HUI_EV_OUTPUT` negative -> stay open, old
  tick, event text (or `ui2_err_label`) in header + toast. Cancel and tap
  outside close at any time including working. State is cleared and no dirty
  frames when closed.
- Round-1 geometry remains the round-13 sheet shape (44 px header, 56 px rows,
  64 px footer with Cancel) with dynamic row count; default header "Output",
  "Switching..." while working, failure reason when failed. Inset card is
  round 2.
- `void ui2_now_output_sheet_open(Ui2App &app)` declared in `ui2_widgets.h`,
  implemented in now.cpp: opens the sheet on Now Playing or pushes Now Playing
  with the sheet open. This is the round-2 panel hook.

## 4. Widgets bar (UI3 7.3 item 2-3)

- `ui2_bar_draw` now draws no battery when `battery_pct <= 0` (unknown -1 or
  empty bucket 0). `ui2_battery_draw` / `_state` / `_bucket` direct behaviour
  unchanged (pct < 0 hides, pct 0 draws bucket 0).
- Pause sign (`stat_pause_*`), BT connected (`stat_bluetooth_connected_*`),
  charging battery (`battery_*_charge_*`) were verified already wired from
  round 13.
- Sliders: `Ui2Slider` gained `knob` picture name, `crop` flag (silver 9-slice
  path) and `ui2_slider_draw_a`; `ui2_slider_page` unchanged for settings.

## Geometry contract for hosttest (exact)

- `ui2_slider_volume`: x=15 y=452 w=276 h=14 knob_w=30 knob_dy=-8 margin=15
  round_center=1 track=silver_track fill=silver_fill fill_extra=0
  knob=metal_knob_big crop=1. Geom: v0 center=30 knob_x=15 knob_y=444 fill=15;
  v1 center=276 knob_x=261 knob_y=444 fill=261.
- `ui2_slider_scrub`: x=15 y=128 w=330 h=14 knob_w=26 knob_dy=-6 margin=0
  track=silver_track fill=silver_fill fill_extra=0 knob=metal_knob crop=1.
  Geom: v0 center=15 knob_x=2 knob_y=122 fill=0; v1 center=345 knob_x=332
  knob_y=122 fill=330.
- Controls sheet: icons centres (36+72i, 178), touch y154..206; seek y108..154;
  cover hide y206..388; cover open y98..388; transport y388..436 (x120i);
  volume touch x0..300 y436..480; Output x300..360 y436..480.
- Output sheet: y0 = 480 - (44 + 56*n + 64); rows_y0 = y0+44, row i
  56 px, footer fy = rows_y0+56*n. Tick/spinner slot (300, row_y+12).
- Now Playing header/pixels: title line y32 3F3F3F, y33 343434 -> y97 2A2A2A;
  key rows 388 4B4B4B, 389 3F3F3F, 408 333333, 439 2C2C2C, 440..479 272727;
  grooves x119/120 and x240/241 y392..436.
- Bar battery hidden for bucket -1 and 0; drawn for 10..100.

## 5. Team A hooks (not edited here)

1. `ui2_app.cpp` `ui2_app_test_volume_x()` fallback when not dragging still
   returns `48.0f + frac * 264.0f`; change to
   `ui2_slider_geom(ui2_slider_volume(), frac).center_x` (or return
   `app.test_volume_x`). Dragging path already uses the new value.
2. `ui2_app.cpp` bar caller `s.battery_pct = bucket < 0 ? 0 : bucket;` now works
   because `ui2_bar_draw` hides <= 0; no change required unless the app wants to
   preserve a real 0 % bucket separately from unknown later (both hidden now).
3. Bar y0..31 neutral comes from the updated `bar_dark` art; no app change.
4. Panel / settings opening the output sheet (round 2): call
   `ui2_now_output_sheet_open(Ui2App&)` from `ui2_widgets.h`. Current sheet
   state lives on the Now Playing page; making it a child of the panel and the
   inset card remains round 2.
5. Lock page: include `ui2_soft.h`, call `ui2_soft_field(art)` in update/event
   (including while dark on `HUI_EV_TRACK`), draw gradient while NULL, and use
   `ui2_soft_row()` or the 45x60 array for the 360x411 ground with 62 % + clip 90.
6. `HUI_EV_OUTPUT`/`HUI_EV_PORT` are already forwarded to page `event`
   callbacks by `handle_event`; `now_event` refreshes playback on PORT. No app
   change needed for round 1.

## 6. Checks run / not run

Run:

- Strict host and MIPS (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4`, `-Wall -Wextra -Wpedantic`) compile of `ui2_soft.cpp`,
  `ui2_widgets.cpp`, `ui2_screens_now.cpp`: 0 warnings both targets.
- `app/halo/port/build.sh host --compile-only`: 31 sources rc 0 (only the
  pre-existing vendor HALO_INLINE warning).
- `app/halo/port/build.sh mips --compile-only`: 31 sources rc 0 (same vendor
  warning only).
- Temp host harness (not committed) linked against the built port objects:
  114 checks, 0 fails. Covers `ui2_soft` pending/NULL/other-art/no-per-frame
  calls/240/312/art ownership/build/clear; neutral title/key/queue/Song Info
  pixels and exact gradient stops, grooves, cover crop 312x290 match, no-cover
  neutral title, no cover colour; controls/scrub/volume geometry, hit zones,
  icons repeat/shuffle/lyrics/queue, scrub drag, output sign tap and drag,
  fixed-volume dim + no words + sign kept; output sheet options (jacks, BT
  connected name, BT on -> BT page), working spinner animation, success close
  and port/tick update, failure stay-open old tick + reason/toast, 5 s timeout,
  cancel while working, idle clean, hook from Home; bar battery hidden for -1/0
  and drawn for 80, pause sign, direct `ui2_battery_draw` pct 0/-1; BT blue
  Output sign; idle NP 0 dirty frames.
- Visually inspected temp PNGs: `np_plain`, `np_controls`, `np_no_cover`,
  `np_lyrics`, `np_fixed`, `np_bt_output`, `queue`, `sheet_rows`,
  `sheet_failed`, `sheet_timeout` (in temp `opencode/nowout/`).

Not run:

- Full hosttest (hosttest agent updating for new geometry; contract above).
- `HIBY_CORE=1` build/link (data core adapter changes are by data agent).
- Device/adb/flashing/timing/audio; Hyperion.
- Immediate negative `hui_output` return cannot be produced by the fake (its
  only negative is invalid enum); the code path is handled and reported.
- Fixed-volume drag cannot be simulated through the fake because
  `hui_get_playback` always reports `volume_fixed = 0`; visual fixed draw was
  verified by direct draw with `pb.volume_fixed = 1`.
- Round-2 inset output sheet card / panel child; round-2 q_* tiles not packed.

## 7. Follow-up #1067: colour banding fix (screen-anchored Bayer dither)

Changed only `ui2_screens_now.cpp` (no widget/soft changes needed). Output contract
was already implemented per #1067; switching to Line Out does not call
`hui_play` or auto-resume, so the player stays stopped/paused and the listener
presses Play.

### What changed

- Replaced undithered `pack565()` with `pack565_dither(r,g,b,sx,sy)` using the
  fixed 4x4 Bayer table from `ui2_draw.cpp:279`
  `{{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}}`, indexed by SCREEN
  `sx & 3, sy & 3`, threshold `t = ((2*B + 1) * 255) / 32`, levels
  `r5 = (r*31+t)/255`, `g6 = (g*63+t)/255`, `b5 = (b*31+t)/255`, clamped to
  31/63/31. No new arrays: only the 16-byte const table; static RAM unchanged
  (g_np_px + g_np_side_px + g_np_big_px = 431,328 B; ui2_soft field+scratch
  16,200 B).
- `build_side_panels`: dithers the 8-bit values with screen coordinates
  `(ix, y)` for the left strip and `(336+ix, y)` for the right strip; built
  once per song/art, no per-frame cost.
- `build_dark_panel` (lyrics dark): dithers `field*158/255` with screen
  coordinates `(x, y)` for every screen pixel; built once per art/mode.
- New neutral gradients drawn in code (`draw_vstops_a` used by title glass,
  controls sheet, key panel and queue/Song Info headers): each row now writes
  the same screen-anchored Bayer-dithered 565 colours (4-column phase from
  screen x&3, row from screen y&3; `blend565_a` uses the `ui2_draw.h` 5-bit
  alpha blend for the sheet fade). No undithered constant gradient rows remain.
  Grooves stay exact solid 1 px lines; backgrounds/shadows use `ui2_gradient_v`
  (already screen-anchored Bayer).
- Cover pixels are not dithered or rescaled again: `draw_np_cover` still blits
  the 312 cover rows 11..300 (cropped 312x290) 1:1; the soft field still
  averages the full square 312/240 source for blur only.

### Measurements (temp host harness)

- Strict host and MIPS compile of `ui2_soft.cpp`, `ui2_widgets.cpp`,
  `ui2_screens_now.cpp` (`-Wall -Wextra -Wpedantic`): 0 warnings.
- `build.sh host --compile-only` and `build.sh mips --compile-only`: 31
  sources rc 0 (only pre-existing vendor `HALO_INLINE` warning).
- Temp host harness: 155 checks, 0 fails (all 114 earlier checks still pass
  plus 41 new dither/cover checks):
  - Exact formula match at sample pixels with screen coordinates: left/right
    side strips at 5 rows x 2 sides; lyrics dark panel at 6 rows x 2 columns;
    title glass row 40; key panel flat 272727 row 460 (also verified 4 px
    variation, i.e. dithering is active).
  - Side strip smoothness (x 0..23, y 110..370): mean per-pixel r error
    2.628 (specified dither theoretical 2.73); mean row-mean error 1.069 vs
    2.669 for old undithered 8->5 truncation.
  - Lyrics dark panel (x 0..13, y 110..370): mean per-pixel r error 2.741;
    mean row-mean error 1.040 vs 3.256 for old undithered truncation.
  - Cover 1:1 bit-exact against `hui_art(art,312)` rows 11..300 at inner
    left/mid/right samples and corners (no re-dither/rescale).
  - Existing idle-clean (0 dirty frames on settled NP and after sheet close),
    output working/done/fail/timeout/cancel, geometry and soft-field checks all
    still pass.
- Temp PNGs re-rendered and viewed (`np_plain`, `np_lyrics`): dark sides and
  lyrics dark show smooth dithered gradients with no 8-step banding.

Not run: full hosttest (hosttest notified of the dither rule/pixel change),
HIBY_CORE=1, device/adb/timing.
