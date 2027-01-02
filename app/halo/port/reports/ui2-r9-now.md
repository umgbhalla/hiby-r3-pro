# ui2-r9-now — ROUND 9: Now Playing blurred cover backdrop + band early-out

Owner: `ui2-r9-now` (subagent, claude #783). Base `dc87dab` + working tree.
Files written (only these):

- `app/halo/port/ui/ui2_screens_now.cpp`
- `app/halo/port/reports/ui2-r9-now.md` — this report.

No edits to `ui2_app.*`, `ui2_widgets.*`, `ui2_draw.*`, other screen modules,
hosttest, vendor, display/system/core/build.sh/assets-ui2/docs-ui2. No
commit/push, no device/adb, no Apple art, no GPL/LGPL, no private/secrets.
Labels: **measured** = ran on this host; **observed** = read in source;
**not run** = not tested on the player.

## 1. Task 4 — blurred cover background once per song, never in draw

Implemented the UI2-SPEC v2 section 5 recipe from `mock_base.py song_art()` in
`ui2_screens_now.cpp`.

Recipe (observed in source, built in update/enter/event, not draw):

- Input: sharp 312 cover from `ui2_cover_get(app, art, 312)` (fallback 240 then
  360, same order as before) or decoded packed `cover_312` for no-cover.
- Mirror the cover symmetrically into the 360x480 field (cover at 24,76,
  312x312), average onto a 45x60 low-res grid (16 samples per cell = 43,200
  cover reads), separable Gaussian blur sigma 15/8 = 1.875 (fixed Q12 kernel
  `{5,25,90,242,494,756,872,756,494,242,90,25,5}`, sum 4096), curve
  `grey + (r-grey)*1.1`, `^1.45` (256-entry LUT), scale by
  `0.26 / max(0.26, p92*0.74)` using a 256-bin histogram of max channel.
- Expand cached panels from the 45x60 soft field with bilinear interpolation
  during the once-per-song build. All RGB565 output is cached:
  - `np_title` 360x44 at y32..75 (lit top panel), also used for Queue header.
  - `np_controls` 360x92 at y388..479 (bottom darkening `1-.22*smooth`,
    y388 55% black line, y389 white foot).
  - side strips 2 x 24x312 at x0..23 / x336..359, y76..387 with the cover
    shadow `0.62*exp(-d/5.5)`; the sharp cover is drawn separately and its
    1 px edge darkened 30% (`song_art() d==0`).
  - shared big panel 360x312: `np_overlay` rows 76..199 (`soft*0.50` + 10%
    glass + 24% foot line) when controls are visible, or `np_cover_dark`
    rows 76..387 (`soft*0.62`) when lyrics are open. The two are mutually
    exclusive; the big panel is built lazily on the mode change.
- Sharp 312 cover is still copied 1:1 into `g_np_px` and drawn band-clipped.
  No live scaling, no live blur, no whole-cover read in draw.

Cache lifecycle:

- Tracked by `g_np_art` + `g_np_panel_art/default/big_kind` + `g_np_probe`.
- Rebuilds once when track art changes, when a page enters, or when
  `HUI_EV_ART` arrives (`g_np_probe = true`). While valid, `ensure_np_cover()`
  returns before calling `ui2_cover_get`/`hui_art` at all; no per-frame probe.
- Late art (`delay_np` state) upgrades once; native 312 upgrades 240/360 once.
- No track: clears previous song's cover and panels, falls back to gradients +
  default record (no stale cover).
- Track with no cover / `no_cover_forced` / art missing: drops old real cover
  and builds the default-record blur (`cover_312` decoded once), matching the
  mock's `now_playing_no_cover` (measured mad vs mock **3.78**, <=8
  **89.26%**, >48 **1.79%**).
- Queue header (`screen 16` and in-page queue) draws the current song's cached
  `np_title`; Queue update/enter ensures it once. Queue empty/no track falls
  back to the previous dark gradient.
- Output sheet uses the cached average colour for its darkened backdrop as
  before.

### Memory (static, documented)

| Array | Bytes |
|---|---:|
| `g_np_px` 312x312 RGB565 (kept) | 194,688 |
| `g_np_title_px` 360x44 | 31,680 |
| `g_np_ctrl_px` 360x92 | 66,240 |
| `g_np_side_px` 2x24x312 | 29,952 |
| `g_np_big_px` 360x312 shared overlay/dark | 224,640 |
| `g_np_soft` + `g_np_soft_tmp` 2x45x60x3 | 16,200 |
| `g_pow_lut` 256 | 256 |
| **Module arrays total** | **563,656** |

Old module arrays were 389,376 B (`g_np_px` + `g_np_dark_px`). New total with
app core kept pages + cover cache 1,819,392 B = **2,383,048 B = 2.273 MiB**,
under the 2.5 MiB limit by 238,392 B. (App core's static_assert does not include
module arrays; same as round 8.) The dark 312 cover array is gone; the shared
longer-lived 360x312 big panel replaces it and also holds `np_overlay`.

### Cost (counted in source; not measured on the player)

- Once per song/art: one cover read (43,200 samples, ~86 KB of 565 reads) +
  low-res blur (~210,600 mul-adds) + 2,700 px curve + 8,100 px scale + base
  panel expand 63,936 px (title 15,840 + ctrl 33,120 + sides 14,976). Sharp
  cover copy 97,344 px once.
- Once on controls open: `np_overlay` 44,640 px expand. Once on lyrics open:
  `np_cover_dark` 112,320 px expand. Rebuilt only if the other replaced it.
- Per frame draw: only band-clipped raw RGB565 copies from the cached arrays
  (at most 16 screen rows per band): title, side strips, sharp cover rows,
  bottom panel, overlay/dark rows; controls fade blends the overlay for the 8
  fade frames (~44,640 px each) with the 5-bit one-multiply blend. No live
  scale, no blur, no whole-cover read. During fully opaque controls open,
  bands wholly inside y80..191 skip the under-cover blit because the opaque
  overlay covers them.

## 2. Task 7 — band early-out / lazy state reads

All draw paths now test the current band (`band_hits(y0,y1)`) before lookups,
formatting, `snprintf` or text layout:

- Now Playing: title panel y32..75; mid y76..387; dark/overlay only their
  bands; bottom y388..479; titles split title [28,65] / subtitle [49,83] so
  `np_subtitle` only runs for the sub band; lyrics text gates force/loading/
  unavailable lines and each visible line individually (with a quick-out
  before `ui2_lyrics_current_line`); controls overlay gates panel, bar shadow,
  `N of M` (only then `snprintf`), time/scrubber (format only if either is in
  band), and 5 icons; transport only y385..441; volume row only y438..478 with
  per-element sub-gates.
- Output sheet: backdrop only y32..479; title/sub split; header gradient/text
  split; `output_options()` only when the row block is in the band; per row
  tile/text/icon gates (24x24 check/busy only in their band); footer/button
  gated.
- Queue: rows already checked against band before `hui_queue_rows`; inside a
  row, tile, cover, line, title, subtitle, playing mark, duration format,
  edit sign/grip/Delete button each gate their own y range. Toolbar strip vs
  buttons; header panel + title + `snprintf` count line; empty/loading lines
  split; row menu header/title, each of 6 rows (tile/text split), footer and
  Cancel button gated.
- Damage/full-redraw exactness preserved: hosttest damage checks 1926, 0
  mismatches; UI2 widget band tests and all 5134 hosttest checks pass.

## 3. Verification (host; on Hyperion `nice -n 10` for heavy builds)

- Strict host compile (`c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic
  -DHALO_BOARD_HIBY -DHALO_R3PRO`, staged Halo/shim): **rc=0, 0 warnings**,
  object 57,584 B.
- Strict MIPS compile (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static`, same flags): **rc=0, 0 warnings**, object
  255,552 B.
- Full host build + hosttest via `third_party/remote/run` + `nice -n 10`
  (`HIBY_HOSTTEST_WORK=.../hibybuild-r9-now`): host compiled 29 sources, linked;
  final run **5134 checks, 0 fails**; `states_rendered=183 pngs=198`;
  damage 1926 checks 0 shadow/framebuffer mismatch; idle 169 static states
  clean 0 dirty (17 live states as expected); only pre-existing
  `ui2_dim_page_buf` finding line.
- Host renders inspected (PNG, not copied into repo): `screen_17_Now_Playing`,
  `state_now_playing_controls`, `state_now_playing_lyrics`,
  `state_now_playing_no_cover`, `state_now_playing_no_track`,
  `state_now_playing_lyrics_unavailable`, `state_output_sheet`,
  `screen_16_Queue`, `state_queue_empty`, `state_queue_edit`,
  `state_delay_np_ready`. Now Playing/controls/lyrics/queue header show the
  warm/dark blurred cover panels; no-track cleared; default-record no-cover
  matches mock (mad 3.78 vs mock; other screens use the fake striped cover art
  versus the mock's generated art, so whole-image mad vs mock is dominated by
  cover art, not layout).
- Not run: device/adb, full MIPS static link of the whole app (only strict
  MIPS object compile), on-device timing/photo, audio/headphones.
