# ui2-r11-safe-settings — round 11 safe settings fixes (claude #840)

Owner: `ui2-r11-safe-settings` (subagent). Date: 2027-01-02.
Base HEAD `aa6199e` plus concurrent round-11 working-tree edits.
Files written (only these):

- `app/halo/port/ui/ui2_screens_settings.cpp`
- `app/halo/port/reports/ui2-r11-safe-settings.md`

No edits to hosttest, data/core, other UI files, vendor, assets, docs, build.sh
or the r11 files of other owners. No commit/push, no device/adb/flashing, no
Apple art/fonts/screenshots, no GPL/LGPL, no private/secrets opened.
Labels: **verified** = ran on this Mac; **measured** = pixel/metric from the
temp host harness; **observed** = source; **not run** = not tested on player.

## 1. S4 — slider range labels and header value

Source: `draw_slider_page` (`ui2_screens_settings.cpp:2245`).

- Header value max width **80 -> 140** (right-aligned at x344, baseline 62,
  `:2255`). `UTC+00:00`, `UTC-12:00`, `120 min` all fit without ellipsis.
- `Player Off` and `Time Zone` range labels are now drawn **after** the slider
  block (`:2288-2307`) on the clear line above the knob.
- **Baseline 86, not 138:** measured `card_white` at 4,69,352,72 has its visible
  white interior at **y74..135** (dark top edge y72-73, bottom edge y136 and
  shadow below); knob is y87..124 and track y99..110. Baseline 138 would give
  ink y126..137 over the bottom card edge/shadow and stripes. Baseline 86 gives
  ink **y74..85**: inside the white card, one blank row (86) before the knob,
  and horizontally clear of the track/knob at every knob position.
- Left/right alignment, `UI2_TS_SUB` style, colours and max widths preserved
  (`Off`/`120 min` left x16/right x344 max 60/80; `UTC-12:00`/`UTC+14:00` left
  x16/right x344 max 90). Band guards preserved: card guard `band_touches(69,72)`
  plus `band_text(86)`; labels draw after slider so damage bands redraw in
  correct order.
- Balance (`L`/`R` baseline 116), Volume Limit (`0`/`100` baseline 112) and
  Brightness (separate `draw_brightness_card`) were left unchanged; their
  labels sit outside the track x56..304. Temp harness before/after renders of
  `balance`, `balance_left`, `max_volume`, `slider_page` were **0 pixel
  differences** (measured), and label positions are clear of track/knob.

Measured before/after (temp harness, 360x480 host framebuffer, UI2_TS_SUB ink
threshold luma < 150; expected `ui2_text_style_width` in parentheses):

| State / label | Before (baseline 112) | After (baseline 86) | Expected width |
|---|---|---|---|
| Player Off left `Off` | x17..39 y100..110, w23 | x17..39 y74..85, w23 | 25 |
| Player Off right `120 min` | x305..342 y100..110, w38 visible (`0 min`; x<=304 under track) | x287..342 y74..85, w56 | 58 |
| Time Zone left `UTC-12:00` | x18..54 y100..110, w37 visible (`UTC-`; rest under track) | x18..97 y74..85, w80 | 83 |
| Time Zone right `UTC+14:00` | x305..342 y100..110, w38 visible (`14:00`) | x257..342 y74..85, w86 | 89 |
| Time Zone header `UTC+00:00` | x266..343 y51..61, w78 (ellipsized `UTC+00:...`) | x260..342 y51..61, w83 (full) | 85 |
| Player Off header `Off` | x322..343 y51..61, w22 | same | 23 |

Header band is y51..61 in both cases; the Time Zone header region diff before
vs after is 735 px. Labels after are entirely inside card white y74..135 and
above knob y87..124 (no overlap with knob/track rows).

## 2. S7 — Time wheel measured selection band

Source: `draw_time_wheel_panel` (`ui2_screens_settings.cpp:4302`) and new
constants/helper (`:4042-4047`, `:4293-4301`).

NANO7-SPEC section 8 structure implemented exactly, clipped to card interior
x18..341, opaque fills (a free 255 fast path), drawn before the wheel text:

- 1 px top line `AFAFAF`
- upper gradient 26 rows `7A7B7C` -> `68696A` (row top+1 through center)
- hard step at center+1: lower gradient 25 rows `4F5051` -> `4A4B4D`
  (center+1 through bottom-1)
- 1 px bottom line `565758`
- 2 px shadow `272727` below

Band geometry: 53 rows high (top line through bottom line inclusive),
`top = center - 26`, `bot = center + 26`; panel centers unchanged
(time 91, date 207). Band early-out `band_touches(band_top, 53 + 2)` covers the
shadow rows too; outer panel guard, text/fade rows, selection logic, dirty/idle
behaviour and partial-band clipping are unchanged. No state/timer added.

Exact rows (measured at x20 from temp harness; RGB565 in parentheses):

| Panel | Rows | Content |
|---|---|---|
| Time | y65 | top line AFAFAF (0xAD75) |
| Time | y66..91 | upper gradient 7A7B7C (y66 0x7BCF) -> 68696A (y91 0x6B4D) |
| Time | y92 | hard step 4F5051 (0x4A8A) |
| Time | y93..116 | lower gradient -> 4A4B4D (y116 0x4A49) |
| Time | y117 | bottom line 565758 (0x52AB) |
| Time | y118..119 | shadow 272727 (0x2124) |
| Date | y181 | top line AFAFAF |
| Date | y182..207 | upper gradient 7A7B7C -> 68696A |
| Date | y208 | hard step 4F5051 |
| Date | y209..232 | lower gradient -> 4A4B4D |
| Date | y233 | bottom line 565758 |
| Date | y234..235 | shadow 272727 |

Before: time band rows 77..105 were 7 % white fill (`0x632d` line,
`0x5aec` bottom line, alpha blend), date 193..221; after both time_24h and
time_12h renders above match expected RGB565 at all sampled rows (measured).
Clipping checked: row65/181 at x17 and x342 differ from x20 (band only
x18..341); rows 80 vs 70 and 110 vs 100 vary (gradient present); 91 != 92 and
207 != 208 (hard step); 118 == 119 (shadow).

## 3. Hosttest companion coordinates (sent to ui2-r11-hosttest)

No hosttest edits by this role. Sent exact updates via trochia:

- **S4** (`hosttest.cpp` ~5882-5884): Player Off label baseline is **86**:
  `check_text_ink("Player Off slider left Off", ps, UI2_TS_SUB, "Off", 16, 86, 36);`
  and right `120 min` ink is x287..342 y74..85, e.g.
  `dark_count(ps, 280, 70, 350, 90, 228) > 5` (old box y90..118 misses it).
  Time Zone labels: `UTC-12:00` x16 baseline86 max90 (ink x18..97 y74..85),
  `UTC+14:00` right x344 baseline86 max90 (ink x257..342 y74..85); header
  `UTC+00:00` max_w 140 (ink x260..342 y51..61, no ellipsis). No Time Zone
  pixel check exists today.
- **S7** (`check_time_wheel_render`, `hosttest.cpp:5909-5935`): update the four
  `row_pixel_diff` pairs to time top **65 vs 64**, time bottom **117 vs 118**
  (or 116), date top **181 vs 180**, date bottom **233 vs 234** (or 232).
  Measured diffs over x18..341: 323/322/323/323 (>100). Text boxes rows
  77..105/193..221 still contain white text (measured bright counts 52..434,
  thresholds >8/>5).

## 4. Verification run

- **Strict single-file host compile** (verified, rc=0, **0 warnings** from the
  file; `-std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO
  -Wall -Wextra -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas`,
  temp object 528,784 B).
- **Strict single-file mips compile** (verified, rc=0, **0 warnings** from the
  file; `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static`
  same warning flags; temp object 679,164 B).
- **Local host compile-only** (verified): `HIBY_BUILD_DIR=<temp>
  app/halo/port/build.sh host --compile-only` -> compiled 29 sources, rc=0;
  only pre-existing vendor `HALO_INLINE` macro-redefined warning.
- **Temp host harness** (`<T>/ui2-r11-safe`, linked from a private build dir,
  fake data provider, deterministic clock 1798761601, states `player_off`,
  `time_zone`, `time_24h`, `time_12h`, `balance`, `balance_left`, `max_volume`,
  `slider_page`): **43 checks, 0 fails** (verified). Includes full-redraw parity
  (0 diff) and 40-frame idle-clean for all four target states, exact band row
  colors/clipping/gradient/hard step/shadow, and before/after pixel metrics in
  section 1. Before images were rendered by linking a temp object compiled
  from `git show HEAD:...ui2_screens_settings.cpp`; after images from the
  working-tree object. No repo files were changed for this harness.
- **Not run:** full hosttest (hosttest owner must update the 4 band row
  constants and 2 Player Off label lines first), full mips link,
  `HIBY_CORE=1`, smoke run, device/adb/on-device timing, visual compare on the
  panel. Balance/Volume/Brightness clear-check is host pixel-identical plus
  source geometry, not device-captured.
