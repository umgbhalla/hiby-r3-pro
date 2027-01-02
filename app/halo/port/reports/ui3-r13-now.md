# ui3-r13-now — ROUND 13: Now Playing three-line title panel + 66 px glass + cropped cover

Owner: `ui3-r13-now` (subagent, round 13). Base HEAD `7d94c86` + concurrent
round-13 fonts/styles tree (`ui3-r13-fonts`). Files written (only these):

- `app/halo/port/ui/ui2_screens_now.cpp`
- `app/halo/port/reports/ui3-r13-now.md` — this report.

No edits to widgets/fonts/assets/app/other screen modules/hosttest/core/vendor/docs
or `build.sh`. No commit/push, no device/adb, no Apple art/fonts/screenshots,
no GPL/LGPL, no private/secret data. Labels: **measured** = ran on this host;
**observed** = read in source; **not run** = not tested on the player.

## 1. What changed (UI3-SPEC 7.1 + r-fonts/look-check)

- **Three centred title lines** in order artist, title, album, fixed slots with
  empty lines omitted (title stays on line 2 when artist/album are missing):
  - line 1 artist: baseline **51**, `UI2_TS_NP_SUB` (Bold16 `A9A9A9`, black
    100 % line above), max width 328, centred x 180.
  - line 2 title: baseline **70**, `UI2_TS_NP_TITLE` (Bold19 `FFFFFF`, black
    100 % line above).
  - line 3 album: baseline **88**, `UI2_TS_NP_SUB`.
  Measured on default fixture (`Nova Field` / `Aerial Lines` / `Open Skies`):
  ink rows clusters y39..50 (x141..219, mid 180, max luma 171), y56..69
  (x126..233, mid 179, max luma 255), y76..91 (x138..222, mid 180, max luma
  171). Widths 81/109/87 px (all <=328).
- **Black line above the words**: `UI2_TS_NP_TITLE`/`UI2_TS_NP_SUB` are shadow
  `dy=-1`, black alpha 255 (font agent); measured rendered dark pixels just
  above the title glyphs: **6** at y55 vs **0** dark pixels below at y72..74.
- **Title panel y32..97 (66 px)**: cached `g_np_title_px` is now 360 x 66
  (built once per song/art in update/enter/event; same blurred-cover glass
  design with the top veil spread over 66 px, white top line y32). No cover
  colour redesign / neutral grey panel from UI3 7.1 was done in this round
  (round 13 asked text/panel ~66 px; existing blurred-cover panels preserved).
- **Cover 24,98 312 x 290**: draw the 312 cover cropped without its first and
  last 11 rows (source rows 11..300) at x24..335 y98..387, 1:1 not scaled;
  1 px 30 % black edge on the cropped top/bottom/sides. Measured interior
  x25..334 y99..386 matches source rows 12..299 with **0** differing pixels;
  edge rows y98/y387 darken source rows 11/300; panel ends at y97.
- **Caches/blur updated to the crop**: `g_np_soft` mirrors the visible
  312 x 290 crop; side panels x0..23 / x336..359 y98..387 (290 rows);
  `g_np_big_px` 360 x 290 for controls overlay (y98..221) and lyrics dark
  panel (y98..387); background colour average samples visible crop rows 11..300.
  Control panel y388..479 unchanged. No draw-time `hui_*` reads added; panels
  are still built only in update/enter/event.
- **Missing metadata / streams**: fixed line slots; empty artist/album skip
  drawing but title remains baseline 70. No-track: `Nothing playing` line 2
  (baseline 70), `Tap play to start` line 3 (baseline 88); loading uses
  `Loading...` / `Opening track`. Live AirPlay/DLNA/USB DAC keeps the round 12
  text mapping adapted to the three lines: line 2 = source name
  (`hui_live_source_name`) at baseline 70, line 3 = round 12 combined
  subtitle (`artist – title`, title, artist, format, `Playing`/`Paused`) at
  baseline 88, line 1 empty; never `Nothing playing`. Live cover/backdrop
  region x24..336 y98..387 is pixel-equal to `now_playing_no_cover` (0 diff).
- **Long-title marquee**: independent marquee state for artist, title and
  album/subtitle; width measured in update (`ui2_text_style_width`); fits path
  stays the idle-clean centred `ui2_text_fade`; overflow (>336 px) keeps the
  round 12 strip x12..347, hold 2 s, 40 px/s, hold 2 s, jump back, finger
  freeze. Title line baseline 70 changes rows 54..74 (fixture width 500,
  dist 164, first move frame 117); live long subtitle line 3 baseline 88
  changes rows 75..91; long artist line 1 / album line 3 both marquee
  independently while title line stays static.
- **Controls sheet shifted below the 66 px panel**: y98..221 (was y76..199,
  same 124 px height); shadow y222..227; top line baseline 118 (local `N of M`
  ink y106..117; live format y106..120), time baseline 150 (DLNA `1:12` x27..56
  y138..149; `-2:18` x302..338 y138..149), scrubber track y139..150 (knob
  y132..157), icon row y174..213 (circle cy194). Touches: scrub y124..170,
  icons y170..222, cover tap y98..387; title panel y32..97 taps do nothing.
  Transport icons/hit zones (x32/152/272 y385, hit y374..435) and volume row
  unchanged; live caps gating preserved.
- **Lyrics**: dark panel y98..387; text top baseline 135, pitch 42, 6 visible
  lines (ink y119..349); title panel remains visible/untouched y32..97; words
  tap returns controls at y98..387; drag starts y98..374.
- **Queue / Song Info**: headers updated to r-fonts base lines 53/71 on the same
  44 px panel y32..75 (queue shadow y76, rows y76); queue row duration baseline
  y+40 (title/sub two-line y+27/+50 unchanged); Song Info facts/scroll/Close
  unchanged.
- **Test states** (all return 0): all r1-12 NP/Queue states preserved and now
  render three lines; added metadata edge states `now_playing_missing_meta` /
  `np_missing_meta` / `now_playing_no_artist_album`, `now_playing_no_album` /
  `np_no_album`, `now_playing_no_artist` / `np_no_artist`, and
  `now_playing_long_meta` / `np_long_meta` (long artist+album marquee, title
  static; live for idle). `test_open_np` calls `ui2_refresh_track()` so a
  metadata-mutating state is restored on the next NP state open.

## 2. Memory (measured symbol sizes in strict MIPS object)

`nm -S strict_mips.o` (ELF): `g_np_px` 194,688 B; `g_np_title_px` 47,520 B
(360x66x2); `g_np_ctrl_px` 66,240 B; `g_np_side_px` 27,840 B (2x24x290x2);
`g_np_big_px` 208,800 B (360x290x2); `g_np_soft/tmp` 16,200 B; `g_pow_lut`
256 B. Module arrays 561,288 B (561,544 with LUT). App kept pages + cover cache
1,819,392 B -> **2,380,680 B = 2.271 MiB (< 2.5 MiB)**, 2,112 B less than
round 12 (title panel +15,840, sides -2,112, big -15,840).

## 3. Verification (host; no device/adb)

- **Strict host compile** (`c++ -std=gnu++17 -O2 -g -pthread -Wall -Wextra
  -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas -DHALO_BOARD_HIBY
  -DHALO_R3PRO`, staged Halo/shim): **rc=0, 0 warnings**, object **284,128 B**.
- **Strict MIPS compile** (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static`, same flags): **rc=0, 0 warnings**, object
  **355,108 B**.
- **Local `build.sh host --compile-only`** (temp `HIBY_BUILD_DIR`): 29 sources
  **rc=0**, only the pre-existing vendor `HALO_INLINE` macro warning.
- **Local `build.sh mips --compile-only`** (temp `HIBY_BUILD_DIR`): 29 sources
  **rc=0**, only the same vendor `HALO_INLINE` warning.
- **Temp host harness** (outside repo, copied current hosttest helpers +
  custom main, linked with real port/UI2/fake provider and round-13
  fonts/styles): **424 checks, 2 fails**, where both fails are the reused old
  round-12 queue-chooser `r12_check_text_ink` placeholder checks expecting
  `UI2_TS_ROW_OFF` to be darker than luma 160 (r-fonts changes row_off to B2B4B7;
  not an NP change). All 422 other checks pass:
  - 3-line artist/title/album ink boxes, centring, widths, grey/white max luma,
    shadow-above dark pixels, panel 66 px boundary (y97 vs y98), exact cropped
    312 cover interior match, no-cover difference, missing artist/album and
    new metadata states, long artist/album marquee.
  - controls sheet first changed row 98, title panel y32..97 untouched
    (0 diff), top/time/scrubber/icons positions, taps at new centres, cover
    tap/fixed title tap, output sheet open/Cancel; lyrics panel/text bounds/tap
    and unavailable/loading; queue header/rows/menu chooser/Song Info open,
    scroll, Close; live AirPlay/DLNA/USB cover parity (0 diff), empty line 1,
    source/sub lines, transport 0/603/0, hidden prev/next inert, idle 30 f
    clean, DLNA controls shifted geometry + scrub press, live end restores
    local cover and no-track parity.
  - marquee: short text 200 idle frames 0 dirty; long title first move frame
    117/dirty 0 during hold, whole-pixel shifts, outside-strip 0 differences,
    changed rows only 54..74, cycle returns to initial, damage clean after
    jump, finger freeze/resume; live long subtitle moves rows 75..91 with
    title static and nothing outside strip; long artist/album move their own
    lines while title line untouched.
  - 312 flow: full redraw/idle 0 art requests, cropped source match, backdrop
    diffs; new song keeps old cover while 312 pending (0 changed pixels in
    cover/sides), decodes new cropped 312 once, damage clean; 312 unavailable
    falls back to cropped 240 mapping.
  - damage parity clean for now_playing_paused, now_playing_no_cover,
    now_playing_controls, now_playing_airplay/dlna, queue, queue_song_info;
    paused idle 60 frames 0 dirty/bands/presents.
  - Re-ran round-11 lyrics quad-out suite unchanged: **passes** (34,27,21,15,
    11,7,4,2,0,0 forward and negative backward over 10 frames, idle clean).
  - Re-ran round-12 queue menu Add to Playlist + Song Info facts suite:
    layout/scroll/Close pass; only the two old `row_off` luma<160 placeholder
    checks noted above fail due the font colour change; one existing
    UI-FINDING for translucent bar shadow y76..83 unchanged.
- **Not run**: device/adb; full repo hosttest (owned by hosttest agent; current
  tree's `hosttest.cpp` still references removed `inter_18` and old NP y76
  geometry — round-13 contract sent in trochia #1012); HIBY_CORE=1 link/run;
  full MIPS static app link; on-device timing. Hybrid panel/cover redraw cost
  not timed on the player.

## 4. Gaps / notes

- UI3 7.1's neutral grey glass panels / "no cover colour in any panel" and
  key/volume/seek sheet visual redesign were not implemented: this round kept
  the round 9/11 cached blurred-cover glass panels (now 66 px title and
  cropped cover) to preserve the cached panels/memory/idle contract. Control
  panel y388..479 and key/volume rows remain as round 12; only title panel,
  cover crop, controls sheet y position, lyrics region and text were changed.
- Live AirPlay/DLNA lines keep round-12 source+combined metadata text on lines
  2/3 (line 1 empty) rather than splitting artist/title/album; this preserves
  round-12 strings/checks. USB DAC empty metadata shows source name on line 2
  and format/Playing/Paused on line 3.
- Marquee overflow threshold remains 336 px (strip x12..347) as in round 12;
  fits text is drawn centred with max width 328 (existing fade path).
- Existing hosttest NP geometry assertions (cover y76, title/sub baselines,
  round-12 live region boxes, marquee band) need the contract updates in #1012;
  hosttest is owned by another agent.
