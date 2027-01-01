# ui2-draw — round 7 depth helpers and demo screen (claude #663)

Owner: `halo-ui2-draw`. Date: 2027-01-02. Base: main `1c1cca3`.
Everything here is host-tested only; **no device, adb or emulator was used**.

## Files (only these were written)

- `app/halo/port/ui/ui2_draw.h`, `ui2_draw.cpp` — all item (1) drawing helpers.
- `app/halo/port/ui/ui2_art_adapt.h`, `ui2_art_adapt.cpp` — adapter from
  `ui2_art.h` (`Ui2Sprite`/`Ui2Span`, owned by `halo-ui2-assets`) to the runtime
  `Ui2Pic`. No edits to `ui2_art.h/.cpp`, `assets/ui2`, tools or vendor.
- `app/halo/port/ui/ui2_demo.h`, `ui2_demo.cpp` — hidden `ui2_demo` screen.
- `app/halo/port/ui/ui2_draw_test.cpp` — self-test/reference (excluded from the
  normal build by build.sh's `*_test.cpp` rule).
- `app/halo/port/ui/halo_music_ui.cpp`, `halo_music_ui.h` — minimal wiring for
  `halo_music_ui_test_state("ui2_demo")` and test hooks; no normal UI changes.
- `app/halo/port/reports/ui2-draw.md` — this report.

No vendor edits, no new patches, no edits to assets/ui2, hosttest, data, core,
build.sh or other agents' files. No commit/push.

## Item (1): drawing helpers (`ui2_draw.h`)

All helpers draw only inside Halo's current band (`hb`): clipped to
`hb.x0..hb.x1` and `hb.y..hb.y+hb.rows-1` plus the 360x480 screen, whole pixels,
inside `draw()` only. They never read the framebuffer, so drawing any damaged
span gives the same pixels as a full redraw. Nothing blurs or scales live.
Colours are display-order RGB565 (`HALO_PX` identity), alpha 0..255.

| # | Helper | What it does |
|---|---|---|
| a | `ui2_pic_draw`, `ui2_pic_draw_alpha` | Premade 565+A8 picture, RLE row spans (`Ui2Pic`: `row_off`, `Ui2Run{x,len,px,a}`, `px[]`, `alpha[]`). Clear pixels are absent and skipped; opaque runs copy; alpha runs blend. Global alpha 0..255. |
| b | `ui2_fill`, `ui2_fill_565`, plus opaque paths in pic/nine/gradient | 32-bit aligned whole-word stores (leading 16-bit pixel if unaligned, 8-word = 32-byte unrolled loop). Opaque picture runs use packed pair copies; opaque gradients/flat rows use word fills. |
| c | `ui2_nine_draw`, `ui2_panel_draw` (`Ui2Panel`) | Premade 9-slice corners/edges/centre: edges and centre repeat the middle source column/row (no scaling); face 64x64 slice 20 + shadow 96x96 slice 28 uses `Ui2Panel{20,20,20,20, 28,28,28,28, pad=24, dx=dy=0}`. Shadow is a premade alpha 9-slice drawn first; no live blur. |
| d | `ui2_gradient_v` | Vertical gradient with fixed screen-anchored 4x4 Bayer dither; endpoint levels in 16ths (`min(r*2,496)`, `min(g*4,1008)`, `min(b*2,496)`), row interpolation rounded half away from zero. Solid rows take word fill. Formula is in the header for bit-exact hosttest reference. |
| e | `ui2_text` | Text with 1 px depth below: `UI2_TEXT_SHADOW` (shadow pass `halo_text` at `y+1`, default black alpha 0.5, before main text) or `UI2_TEXT_EDGE` (lighter pass at `y+1`, channels `(c+255)/2`); `UI2_TEXT_PLAIN` = one `halo_text` pass. Same align/fit/spacing/bg semantics as `halo_text`. |
| f | `Ui2Wall`, `Ui2Cover`, `ui2_cover_begin/add_pic/add_rect`, `ui2_wall_draw` | Fixed dithered gradient wallpaper; cover collects only OPAQUE picture runs (via `add_pic`) / opaque rects for the current 16-row band and the wallpaper fills only gaps. Covered pixels are counted as skipped; overflow falls back to full wallpaper (still exact). |
| g | `ui2_pic_draw_tint`, `ui2_pic_draw_state` | Tint at draw time: per 565 channel `(src*(256-amt) + tint*amt + 128)>>8`, amount 0..256. `UI2_STATE_PRESSED` = tint black amount 51 (~20% darker, matches NANO7-SPEC x0.76 direction); `UI2_STATE_DISABLED` = grey 50% + alpha 128. No second picture. |

Other API: `ui2_pic_build()` builds premade `Ui2Pic` spans once from raw 565+A8
(`Ui2Arena`); `ui2_pic_from_art()` converts a generated `Ui2Sprite` from
`halo-ui2-assets` into a `Ui2Pic` once at setup (keeps opaque spans opaque,
clear gaps clear; sizes via `ui2_art_pic_sizes`). `ui2_stats_reset/enable/get`
count pixels written, skipped, opaque/alpha runs and calls.

Exact blend used everywhere (documented in the header; same code-space blend as
Halo): `A = (pa*ga + 127)/255`; `A==255` replaces; else per channel
`dst + ((src-dst)*A + 128)>>8`.

## Item (5): hidden demo screen

`halo_music_ui_test_state("ui2_demo")` only. Not in the screen catalogue
(`halo_music_ui_screen_current()` returns -1 while active), not reachable from
Home, keys or touch outside the test hooks; media keys are ignored while active.
Leaving via another test state/screen resets it and damages all pixels.

- 2 sliding pages x 6 glass icons = 12 icons total, generated once by
  `ui2_demo.cpp` into premade `Ui2Pic` spans (96x96: opaque disc interior, alpha
  rim, baked drop shadow, vertical body gradient, rim, bottom glow, top specular
  highlight, procedural white glyph, glyph drop shadow). No external art; glyphs
  are original geometry. Pages: Music/Videos/Fitness/Podcasts/Photos/Radio and
  Settings/Clock/Notes/Weather/Favourites/Folder.
- Fixed wallpaper: vertical dithered gradient `#14213D` to `#16697A` over
  360x480, screen-anchored, never moves. Icons/labels slide over it at whole-pixel
  shifts; the wallpaper is drawn first and skips each icon's opaque runs via
  `Ui2Cover`. Labels use `ui2_text(..., UI2_TEXT_SHADOW)`; page dots use existing
  `halo_circle`; pressed icon uses `UI2_STATE_PRESSED`.
- Sliding uses Halo pager physics but **UI-owned** `demo_pager_update` in
  `ui2_demo.cpp` (same freeze-on-press / continuous re-grab / resume as the main
  home pager): a touch during a settle freezes `off` at its current value,
  drag-start re-anchors `pager_grab_off`/`pager_grab_x` there (no jump to the
  integer page), follow is 1:1, and a lift without drag resumes to the page
  target. Finger drag works; damage is issued for old and new icon/label rects
  when the whole-pixel shift changes, dot band when offset changes, and icon
  rect on press change; idle is clean (0 bands, 0 helper pixels).
- Round-7 hosttest regression fixed: grabbing mid-settle previously jumped ~50 px
  on drag-start because raw `halo_pager_update` did not re-anchor after release
  set `page=1`. Self-test regression checks added (touch-down freeze, frozen
  touch-slop, drag-start jump <=2 px, 40 px follow error <=2 px, tap-release
  resume step <=40 px/frame, settles to page 1); `ui2_draw_test` now 121 checks
  0 fails. Hosttest suite on the current tree: **frames=51914 checks=2939
  fails=0**, `// ui2_demo regrab ... dragstart_jump=0px follow_err=0.4px`.
- Test hooks in `halo_music_ui.h`: `_active`, `_offset`, `_set_offset(float 0..1)`
  (sets pager target, whole-pixel layout, issues damage), `_stats_reset`
  (enables text ink counting), `_stats(px_written, px_skipped, runs_opaque,
  runs_alpha, calls)`.
- PNGs from the self-test are saved under the scratch build dir (not committed):
  `/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-ui2draw/ui2test/out/`
  (`ui2_demo_off_000.png`, `_250`, `_500`, `_1000`, `ui2_after_home.png`).
  Hosttest can capture from `test_state("ui2_demo")` and `_set_offset()`.

## Item (2): pixels touched for the 12-icon page slide

Measured with the self-test via `Ui2Stats` and `HaloHibyStats` (host, exact
counts; **draw time in ms was not measured**). A page slide frame damages the old
and new icon/label rects; the wallpaper is skipped under opaque icon pixels.
`px_written` = helper pixel write operations for that frame (wallpaper gaps +
icon opaque/alpha pixels + label ink for shadow/main + dots not counted);
`px_skipped` = clear picture pixels inside icon rects + wallpaper pixels skipped
under opaque icon cover. A full-screen redraw also counts overlapping text
shadow/main ink twice (so `px_written` can exceed 172,800).

Page slide, 12 equal steps of 1/12 page (~30 px/frame), from offset 0 to 1:

| off | shift px | px_written | px_skipped | opaque runs | alpha runs | helper calls | damaged band px |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.08 | 30 | 114,904 | 50,640 | 492 | 1,026 | 750 | 105,920 |
| 0.17 | 60 | 115,308 | 50,640 | 582 | 1,044 | 1,612 | 106,240 |
| 0.25 | 90 | 115,754 | 50,640 | 738 | 1,044 | 1,674 | 106,496 |
| 0.33 | 120 | 115,758 | 50,640 | 702 | 1,047 | 1,674 | 106,496 |
| 0.42 | 150 | 116,002 | 50,640 | 492 | 1,026 | 1,350 | 106,496 |
| 0.50 | 180 | 104,386 | 50,640 | 492 | 1,026 | 1,250 | 94,880 |
| 0.58 | 210 | 104,386 | 50,640 | 492 | 1,026 | 1,250 | 94,880 |
| 0.67 | 240 | 116,570 | 50,640 | 702 | 1,047 | 1,674 | 107,040 |
| 0.75 | 270 | 116,464 | 50,640 | 738 | 1,044 | 1,674 | 107,040 |
| 0.83 | 300 | 116,376 | 50,640 | 582 | 1,044 | 1,674 | 107,040 |
| 0.92 | 330 | 116,378 | 50,640 | 492 | 1,026 | 1,275 | 107,072 |
| 1.00 | 360 | 116,314 | 50,640 | 492 | 1,026 | 750 | 107,008 |

Summary over the 12 moving slide frames (the tool's `UI2_SUMMARY` row also
includes the idle offset-0 frame with 0 pixels, giving 105,277 over 13 rows):
**max 116,570**, **avg 114,050** px written (66.0% of 172,800); damaged band
pixels max 107,072 (62.0%), avg 104,717; 30-54 damaged band spans.
Full-screen redraw (`damage_all`, 6 visible icons + wallpaper + labels):
**181,784** px written, 50,640 skipped, 492 opaque runs, 1,026 alpha runs, 750
calls, 172,800 band pixels (30 full-width 16-row spans).

Unchanged wallpaper is not redrawn outside damage; idle frames are clean (0
pixels). The gradient check over 480 rows showed a max adjacent-row average
green-level step of 1-2 (no visible banding).

## Tests and builds run

All heavy work on Hyperion via `third_party/remote/run`, `nice -n 10`:
`HIBY_BUILD_DIR=.../hibybuild-ui2draw`.

- `app/halo/port/build.sh all` (host + mips static, 18 sources): **rc=0**, linked
  `halo_host` and `hibyui` (only the pre-existing `HALO_INLINE` vendor warning).
- `app/halo/port/ui/ui2_draw_test.cpp` (built/linked against staged host objects):
  **checks=121 fails=0** (110 helper/demo checks + 11 mid-settle re-grab/resume
  checks). Covers, each against an independent slow reference:
  fill/word alignment at all 8 x offsets and clipping/overflow; picture alpha,
  clear/opaque/alpha runs, global alpha, tint 0/50/100%, pressed/disabled state,
  clipping at all four edges and narrow band spans; gradient full-screen from
  16-row bands, clipped rect, flat exact levels, banding step; 9-slice + panel +
  shadow at normal/smaller-than-slices/global alpha/outside band/all-edge clips;
  text shadow/edge/plain/align/bg/edge clips/split band spans; wallpaper+cover+pics
  exactness, skip counter, cover overflow fallback; `ui2_art` adapter equals the
  span decoder on `ui2_glass_music`, `ui2_panel_glass`, `ui2_shadow_panel` and
  `ui2_wall`; demo frame tests: idle clean, incremental vs `redraw` full redraw
  exact at offsets 0.37/0.62/0.0, 12-step slide metrics, finger drag moves pager,
  leaving demo restores Home (`screen_current()==0`) and Now Playing works.
- Existing `app/halo/port/hosttest/build.sh` + `halo-hosttest` (the existing
  pre-round-7 hosttest.cpp suite): **frames=51574 checks=2755 fails=0**, damage
  1771/0/0, states_rendered=98, 168 PNGs. Present UI still works.
- Not run: device build/run timing, adb, emulator; hosttest's new helper tests
  are owned by `halo-ui2-hosttest` (hooks and reference formulas handed over).

## Notes / limits

- Draw-time in milliseconds on the 1 GHz device was not measured (no device).
  Pixel counts above are exact host/helper counts. The alpha blend is the
  3-channel formula matching Halo's blend, not yet the single-multiply 5-bit
  variant suggested in `DRAW-BUDGET.md`; the formula is documented so hosttest
  can match it bit-exactly.
- `ui2_pic_from_art` conversion uses caller-owned memory once at setup; the demo
  icons use their own ~475 KiB static BSS arena built on first `ui2_demo` entry
  (hidden test screen; no normal UI cost).
- The demo glyphs/icons are original procedural shapes; no Apple pixels or crops
  are in the repo. The reference image was viewed for direction only.
