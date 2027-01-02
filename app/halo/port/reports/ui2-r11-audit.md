# ui2-r11-audit — round 11 full screen/state/motion audit (claude #840 item 4)

Owner: `ui2-r11-audit` (subagent, opencode `ses_d2b9`). Date: 2027-01-02.
Base HEAD `aa6199e` ("Lists run A to Z first, numbers and other scripts after").
Read-only audit: I wrote only this report. No UI/hosttest/data/core edits, no
commit/push, no device/adb/flashing, no Apple art/fonts/crops. No mockup or
render image was copied into the repo (all comparison sheets are in the private
scratch dir `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui2-r11-audit/`).

Concurrent round-11 work was present in the shared tree while I audited (and is
not mine): `ui/ui2_app.cpp`, `ui/ui2_app.h`, `ui/ui2_screens_library.cpp`,
`ui/ui2_screens_now.cpp`, `ui/halo_ui_data.h`, `ui/halo_ui_data_fake.cpp` (plus
`reports/ui2-r11-fake.md`). Sum checks below are anchored to the tree at
~09:05; function names + line numbers are given because those edits can shift
lines. Renders in this report were produced from the tree snapshot at 08:54
(before those r11 edits landed) and match the round-10 counts exactly. None of
the top-10 items below is in the r11 files' changed logic except where noted.

Labels: **measured** = pixel/metric from the fresh hosttest PNGs or a pixel
scan of them; **observed** = read in source; **inferred** = computed from a
source formula; **spec** = number in `docs/design/ui2/*.md`.

## 1. Inputs and method

Read: `AGENTS.md`, trochia #840, `docs/design/ui2/{UI2-SPEC,NANO7-SPEC,NANO7-SCREENS,ASSETS,DRAW-BUDGET}.md`,
`reports/{nano7-motion,ui2-look,ui2-polish,ui2-r9-app,ui2-r9-library,ui2-r9-now,ui2-r9-settings,ui2-r9-misc,ui2-r10-app,ui2-r10-data,ui2-r10-settings}.md`,
`reports/halo-hosttest.md` (R1-R10), `reports/ui2-now.md`, `reports/ui2-library.md`,
`reports/ui2-settings.md`, `reports/ui2-switch.md`, `reports/ui2-widgets.md`,
and the current UI sources (app, home, library, now, settings, misc, widgets,
draw, fonts, data header/fake).

Fresh hosttest (private scratch, Hyperion via `third_party/remote/run`, `nice -n 10`,
no repo hosttest edits):

```text
HIBY_HOSTTEST_WORK=.../scratchpad/claude/hibybuild-r11-audit-ht sh app/halo/port/hosttest/build.sh
  -> patches 0001..0005, 29 host sources, linked halo-hosttest, rc=0
.../hibybuild-r11-audit-ht/halo-hosttest .../hibybuild-r11-audit-ht/out
  -> states_rendered=195 pngs=210
     damage: checks=2174 total_shadow_mismatch=0 total_fb_mismatch=0
     idle: frames=13323 static_states=199 static_dirty=0 live_states=19 live_dirty=19 live_presents=707
     frames=51959 checks=6178 fails=0
```

All 38 catalogue screens, 157 named states, and the internal screens were
compared with UI2-SPEC section 11 tables, NANO7-SPEC/NANO7-SCREENS numbers,
and the scratch mockups (`.../scratchpad/claude/uiwf/mock/`, generated art, not
Apple) using Pillow metrics (`mad`, `<=8%`, `>48%`) and side-by-side/diff sheets.
Expected differences were excluded from the bug list: fake names/counts/clock
(`00:00` vs mock `9:41`), fake striped cover art vs mock generated covers,
battery/signs, fake settings values, USB unavailable in fake, radio-off state,
and the deliberate deviations in UI2-SPEC section 13.

Key fresh metrics vs mock (mad / <=8% / >48%):

| Pair | mad | <=8% | >48% | Note |
|---|---:|---:|---:|---|
| screen_00_Home vs home_1 | 2.53 | 96.97 | 1.52 | matches |
| screen_18_Settings vs settings | 5.67 | 95.91 | 3.28 | matches (fake counts) |
| screen_14_Search vs search | 8.55 | 88.04 | 4.68 | fixed vs R8 11.29 |
| state_search_typed vs search | 7.91 | 88.39 | 4.63 | live rows now present |
| state_row_menu vs row_menu | 5.53 | 93.59 | 3.00 | fixed vs R8 13.66 |
| state_settings_confirm_off vs dialog_switch_off | 7.76 | 78.45 | 4.72 | dimmed page, fixed vs R8 68.11 |
| state_battery_low vs battery_low | 8.36 | 79.71 | 10.07 | dimmed page |
| state_output_sheet vs output_sheet | 5.26 | 82.93 | 5.41 | 2.5 mm deliberate |
| state_now_playing_no_cover vs mock | 3.63 | 89.35 | 1.72 | blurred default-record panels |
| state_now_playing_lyrics vs lyrics | 33.82 | 10.20 | 25.62 | fake cover/hue dominates (was 53.40 R8) |
| state_empty_library / scanning / no_card | 1.29 / 1.17 / 1.30 | 97.6 / 98.0 / 97.7 | ~1 | matches |
| state_charging / battery_empty | 2.22 / 2.15 | 97.1 / 97.3 | ~1.5 | matches |
| screen_22_Digital_Filter vs choice_page | 7.84 | 93.32 | 4.86 | labels fixed |

## 2. Old report items already fixed (honest status)

These items from `ui2-look.md` / `ui2-polish.md` / earlier module reports are
**no longer differences** in the fresh renders/source:

- Confirm/battery-low pure-black backdrop: fixed (`ensure_kept_dark` in
  `ui2_app.cpp` dims a filled `UI2_KEEP_DARK`); fresh state renders show the
  dimmed page (`state_settings_confirm_off` mad 7.76, Reset dialog likewise).
- Row-menu bright top bar: fixed (app dims the bar over the sheet); fresh
  `state_row_menu` mad 5.53. (Background is still a live 60 % fill rather than a
  pre-dimmed page copy — wording/perf note only, visually matching.)
- Digital Filter unspec/ellipsized labels + DSD "Native DSD": fixed (short spec
  strings fit).
- Keyboard lowercase keycaps: fixed (uppercase).
- EQ pre-amp clipping: fixed (max width 140; `Pre -10.0 dB` fits).
- Queue loading text over rows: fixed.
- NP no-track stale cover: fixed (default record now).
- Lyrics unavailable branch: fixed (`Lyrics unavailable` renders).
- EQ presets order/names: fixed (`Custom, Pop, Blues, Classic, Jazz, Rock, Dance, Metal, Voice, Flat`).
- In-page queue toolbar arg: fixed (`state_now_playing_queue_toolbar`).
- Search live results under the open keyboard: fixed (round 9; typed state
  shows 3 live result rows above the keyboard).
- Blurred Now Playing / controls / lyrics / Queue header backdrop: fixed in
  round 9 (`ui2_screens_now.cpp` cached blurred panels; queue header uses the
  title panel). Residual `screen_17`/`controls` diff is fake cover art and hue,
  not layout; `state_now_playing_no_cover` matches the mock at mad 3.63.
- One-line row centring (Switch Off / Replay Gain): fixed.
- Round 10 features present and rendering: Reset confirm dialog + error state,
  General toggles/Resume/Time row, Time wheel page (24h/12h, date, TZ subpage),
  BT/Wi-Fi radio-off/scanning/results/connected/detail pages, saved Wi-Fi
  out-of-range (0 signal bars, `Saved, not in range`), General Time row ==
  Time page clock agreement, 12h/24h and timezone settings wired.
- Note: Lock backdrop still uses `wall_graphite` instead of `np_dark` (the one
  part of old `ui2-look` 4.2 not addressed by round 9; see section 5).

## 3. Top 10 most visible remaining differences (biggest first)

### 1. Wi-Fi / Bluetooth lists grow without a viewport limit and push fixed cards/footer off-screen — NEEDS DECISION (medium edit; hosttest row/tap updates)

- **Screens/regions**: `Wi-Fi` (screen 31; fresh `state_wifi_results.png`,
  `state_wifi_connected.png`) and `Bluetooth` (screen 30; `state_bt_results.png`,
  `state_bt_connected.png`), list card + bottom card/note.
- **Evidence**:
  - spec (UI2-SPEC section 11 `bluetooth`/`wifi` tables): list card is fixed
    `card_white` at 4,139, 352 x 200 (3 rows, rows 143/207/271); Sound Quality
    card at 4,342, 352 x 72; note `"Visible as HiBy R3 Pro"` baseline 180,434;
    Wi-Fi AirPlay/DLNA card at 4,342, 352 x 136. Touch table also lists 3 rows
    (8,143..8,271).
  - observed source (`ui2_screens_settings.cpp`): `draw_bt_screen` line 3026
    sets `dev_n = v.list_n`, list `card_group(dy, dev_n)` at 3028, and
    `sq_y = 143 - s + dev_n * 64 + 11` at 3031 (footer at `sq_y+64+4+20`,
    line 3036); `draw_wifi_screen` lines 3307-3313 use `net_n` and
    `sw_y = 143 - s + net_n * 64 + 11`. Both grow the first card instead of
    clipping to 3 rows.
  - measured fresh renders (pixel scan, x=180):
    - `state_wifi_results.png` / `state_wifi_connected.png`: 5 seeded networks
      -> list card y139..466 (5*64+8 = 328 high), bottom card top y470
      (`sw_y=474` -> card y470); only white pixels y475..479 at x=180 (5 px of
      the card, ~10 px incl. border); its first title baseline is 474+27=501,
      so **AirPlay and DLNA rows are completely off-screen** at rest (only a
      sliver of card edge visible). Mock/spec have them at y385/385+64 with the
      card fully on-screen at 342..477.
    - `state_bt_results.png` / `state_bt_connected.png`: 4 seeded devices ->
      list card y139..402, Sound Quality card y406..477 (title baseline 437,
      sub 460) instead of y342..413, and footer note baseline is
      `143+4*64+11+64+4+20 = 498 > 479`, so the footer is **not visible**.
      With >4 devices the Sound Quality card itself leaves the screen.
- **Why visible**: on the default Wi-Fi screen with fake/real networks the
  bottom card is gone; on Bluetooth the Sound Quality row is jammed against the
  bottom edge and its footer is missing. The page looks clipped/broken, and more
  networks/devices push controls farther away. Whole-page scroll exists
  (`st.max_scroll`), but the spec puts the bottom card at a fixed y.
- **Exact proposed fix** (`ui2_screens_settings.cpp`, settings owner):
  make the list card a fixed 3-row viewport: keep list card at y=143 (card
  139..338), clip rows to y143..334, add a per-page list scroll index/offset
  in `SState` (e.g. `list_scroll`), draw only rows covering the 3-row window
  (with scrollbar/edge cue if wanted), and keep `sq_y`/`sw_y` fixed at spec
  y=346 (card top 342) so Sound Quality (y342..413), note (434) and
  AirPlay/DLNA card (y342..477) never move. Update `update_bt_screen` /
  `update_wifi_screen` hit testing (`group_hit(..., 143, 3, ...)`) to add the
  list scroll offset, and auto-reveal the connected/saved row where useful.
  This also matches spec touch rows `8,143..8,271`.
- **Risk**: medium. Changes scroll/hit geometry; round-10 hosttest taps rows by
  y (e.g. Cabin forget / row connects, lines ~5469-5650), so those tests must
  scroll or select by row id; do together with hosttest owner.
- **Safe?** **No (needs decision)** — biggest visible issue but not a tiny
  local change; dispatch only with settings+hosttest owners together.

### 2. Slider pages `Player Off` and `Time Zone`: range labels hidden under the slider track and header value ellipsized — SAFE (settings; 2 hosttest y-checks need update)

- **Screens/regions**: Screen and Sleep -> `Player Off` (`state_player_off.png`)
  and General -> Time -> `Time Zone` (`state_time_zone.png`), header value at
  x344,62 and card range labels at baseline 112.
- **Evidence**:
  - measured fresh renders:
    - `state_player_off.png`: right range label intended `120 min` renders as
      only `0 min` (the leading `12` is covered by the slider track); left
      `Off` is readable.
    - `state_time_zone.png`: header value `UTC+00:00` renders as `UTC+00:...`
      (ellipsis); left range label `UTC-12:00` renders as `UTC-`; right
      `UTC+14:00` renders as `14:00` (the parts under the track are hidden).
  - observed source (`ui2_screens_settings.cpp` `draw_slider_page`, lines
    2245-2299): header value uses `ui2_text_style(UI2_TS_HEAD, v.valtxt, 344,
    62, 2, 80)` (line 2255) — 80 px max is narrower than `UTC+00:00` at Bold
    14, so Halo ellipsizes it. Range labels are drawn at baseline 112 (lines
    2273-2279), i.e. text top 112-17=95 / cap ink ~101..112, while the slider
    is drawn afterwards (lines 2283-2297): track `ui2_slider_page()` is
    x56..304, y99..111 and knob is y87..125. The right label `120 min` is
    right-aligned at 344 and spans ~x279..344, so track covers x279..304; left
    `UTC-12:00` spans across x56; right `UTC+14:00` starts <x304. Because the
    slider paints after the labels, it hides the overlapping glyph pixels.
    Balance (`L`/`R`) and Volume Limit (`0`/`100`) are outside the track span,
    so they happen to be unaffected.
- **Why visible**: two newly added, reachable settings pages show obviously
  broken/clipped text (`0 min`, `UTC-`, `14:00`, `UTC+00:...`).
- **Exact proposed fix** (`ui2_screens_settings.cpp`, `draw_slider_page`):
  move the range labels to a clear line inside the 72 px card, e.g. baseline
  138 (below knob bottom 125, ink ~127..138, card y69..141) or baseline 84-86
  (above knob top 87), and draw them after the slider (or keep order once they
  are clear). Widen the header value max width from 80 to ~140 (right-aligned
  at x344, head at x16 max 260 leaves room; `Time Zone` head width ~90).
  Hosttest companion: `ui2-r10` checks lines 5882-5884 expect left `Off` at
  baseline 112 and dark pixels for `120 min` in box x318..350, y90..118; change
  those to the new baseline/band (e.g. baseline 138 and box y125..140). No
  pixel check currently covers the Time Zone labels, so the Time Zone half is
  safe immediately.
- **Risk**: low; local drawing coordinates, full-redraw damage checks cover it.
- **Safe?** **SAFE** (settings owner; hosttest 2-line y update for the shared
  Player Off label change).

### 3. Home pager settle uses a fast critical spring, not the measured ~9 px/frame + 4 soft frames (~185 ms) glide — NEEDS DECISION (medium motion edit)

- **Screen/region**: Home, page-swipe release (every swipe between the two Home
  pages).
- **Evidence**:
  - spec (UI2-SPEC section 8 Home pages): "let go: 9 px per frame, then 4 soft
    frames, about 185 ms. The dot changes at the end"; NANO7-SPEC section 9.5:
    "After letting go: 5-7 px per frame (M: 37 32 25 18 11 4 for the edge of
    one icon), at rest after 11 frames (185 ms)." NANO7 section 6.4 frame table
    in `nano7-motion.md` gives ~6 px/frame then soft stop (their page is 240 px
    wide; ours is 360 px).
  - observed source: `ui2_screens_home.cpp:59-66` `pager_spring_k()` =
    `halo_spring(0.1405f, 1.0f)` (HALO_M3_PAGER); `home_pager_update` line 143
    calls `halo_spring_run(p.off, pager_spring_k(), dt)`. Vendor
    `halo_ui.cpp:7-28` implements a critically damped spring with response
    0.1405 s (w = 44.7 rad/s, e^-0.745 per 16.7 ms frame).
  - inferred from that formula (measured *model*, not device): releasing at
    `off=0.33` page toward page 1 (241 px remaining), per-frame displacement is
    **+41.4, +64.5, +51.9, +34.7, +21.3, +12.3, +7.0, +3.8, +2.0, +1.1,
    +0.6 px**. That is 65 % of the travel in the first 3 frames (~50 ms) with a
    peak ~64 px/frame (~3.9 k px/s), then a multi-frame crawl under the 0.0015
    page snap threshold. The spec's main phase is ~9 px/frame (~540 px/s), an
    order of magnitude lower peak speed, followed by 4 soft frames. From a
    smaller 55 px remainder the same spring still peaks ~15 px/frame vs 9.
- **Why visible**: every Home swipe feels snappy/rocket-like at release then
  creeps; the nano's measured settle is a steady glide with a soft end. This
  is the most noticeable motion difference left in normal use.
- **Exact proposed fix** (`ui2_screens_home.cpp`, home owner): in
  `home_pager_update`, replace the spring settle with a time-based settle from
  the release offset to the target page: main phase linear at ~540 px/s
  (9 px/frame at 60 Hz), final ~4 frames ease out (quad-out tail, e.g.
  power 1.2 / 4-frame soft tail), total duration proportional in the same way
  as spec; drop the M3 spring kernel for pager release (or keep it only for an
  overscroll settle if desired). Store settle start/target/elapsed in a small
  Home private state in `Ui2Page::priv` (fits 1024 B), keep existing
  `pager_frozen` / `pager_regrab` freeze-on-new-touch and the 0.33/0.6 release
  thresholds, and end exactly at `pager.off.x = page` (snap so idle is clean).
  Update `halo_ui.cpp` pager? No — pager is UI-owned here; no vendor edit.
- **Risk**: medium. Hosttest has Home pager drag/partial/rubber/fling/regrab
  motion checks (lines 7349-7510); they check follow, thresholds, final rest,
  damage and idle, not the spring law, so a compliant tween should pass after
  re-run, but regrab/freeze must be preserved.
- **Safe?** **No (needs decision)** — medium motion edit, spec-backed, local to
  home.

### 4. Lit-row blue fade after coming back is not implemented on any list/settings page — NEEDS DECISION (medium; row-cache + idle caveat)

- **Screens/regions**: every list back/pop: Songs/Albums/Artists/Playlists/
  Folders/Queue and Settings pages returning from a child or Now Playing.
- **Evidence**:
  - spec (UI2-SPEC section 8): "Lit row after coming back | text black at
    once, blue fades | 300 ms, quad out". NANO7 section 9.4 measured blue fade
    frames 0..17: 95, 84, 74, 64, 55, 48, 40, 33, 27, 22, 16, 12, 9, 6, 3, 2,
    0.4, 0 % left (about 288 ms), text black immediately, bar title already
    changed.
  - observed source: the widget supports it —
    `ui2_widgets.h:226-229` documents `ui2_row_selected(y, fade, strip)` as a
    300 ms quad-out fade cross-fading `row_white` to `row_selected`; the
    comments at `ui2_widgets.cpp:754-784` implement the fade and hosttest
    verifies `ui2_row_selected` at fade 0/0.5/1. But every library caller
    passes only the touch-pressed state at full fade: `ui2_screens_library.cpp`
    lines 1176, 1257, 1272, 1302, 1437, 1462, 1480 all pass `1.0f`; there is no
    stored “last tapped row” in `LibPriv` and no fade timer. Settings
    `draw_row_content` (`ui2_screens_settings.cpp:378-399`) has only a
    `pressed` bool and no fade; `RowSpec` has no selected-fade field. When a
    page is popped, parent `pressed_row` is cleared (`ui2_app.cpp`
    `clear_parent_pressed_row`) and the returned page has no blue row at all.
    (Round 11's library edit keeps the tapped row blue only during the *push*
    wait/slide, not after returning.)
- **Why visible**: every time you pick an album/song/settings row and come
  back, the nano/NANO7 signature blue row fade (95 %→0 over ~0.3 s) is absent;
  the return feels abrupt. It is one of the few remaining measured nano motion
  cues completely missing.
- **Exact proposed fix** (library owner, then settings owner):
  - Library: add a small `ReturnRow` record to `LibPriv` (screen, row/visible
    index, start_ms, active) written just before pushing a child/Now Playing
    from a row tap; on `lib_update` when this page is top again, run a 300 ms
    quad-out fade `fade = 1 - quad_out(clamp(t/0.3))`, set dirty while active,
    and draw the row with `ui2_row_selected(y, fade, strip)` while its text
    uses base black `UI2_TS_ROW`/`UI2_TS_SUB` (not `_SEL`), then set fade 0
    and stop dirtying so idle is clean. `row_cached` key must include a fade
    step (or bypass cache while fading); add a hosttest check for 95→0-ish
    fade frames and idle clean after 300 ms.
  - Settings: add `float selected_fade`/selected bool to `RowSpec` and draw
    `ui2_row_selected(y, fade)` for a returning row on the parent settings page
    similarly.
- **Risk**: medium. Row cache/redraw cost during 300 ms; adds dirty frames
  only while fading; needs hosttest coverage for idle clean/regression.
- **Safe?** **No (needs decision)** — spec-backed and local per module, but
  row cache + animation lifecycle is not a one-line safe fix.

### 5. Home page dots switch on finger release, not when the page rests — SAFE (tiny, home)

- **Screen/region**: Home, page dots at (166,461)/(182,461) during page-swipe
  settle.
- **Evidence**:
  - spec (UI2-SPEC section 8): "**The dot changes at the end**"; NANO7-SPEC
    section 9.5: "The dot changes at the end, when the page rests." Fresh
    `state_home_swipe_half.png` (mid-drag) keeps page-1 dot, as specified, but
    nothing checks the post-release settle.
  - observed source: `ui2_screens_home.cpp:352-361` computes
    `cur_page = clampf((float)page.pager.page, ...)` and draws `dot_on` from
    it; on finger release `home_pager_update` calls `halo_pager_go(p, to)`
    (`ui2_app`/vendor `halo_ui.cpp:604-607`) which sets `p.page = to`
    immediately while `off.x` still animates from the old page. Therefore the
    dot flips at release (frame 0 of the ~185 ms settle), not at rest.
- **Why visible**: every Home page swipe shows the page-2 dot before the page
  arrives (and vice versus); small but constant motion mismatch.
- **Exact proposed fix** (`ui2_screens_home.cpp`): keep a settled page value
  updated in `home_update` only when the pager is at rest (e.g.
  `if (!pager.drag && fabsf(pager.off.x - (float)pager.page) < 0.0015f) shown =
  (int)lroundf(pager.off.x);`, initialised in `home_enter`), and use `shown`
  for `dot_on` in `home_draw`; keep `pager.page` for thresholds/hooks. Store in
  a small Home state inside `page.priv` or a module static for the single Home
  page.
- **Risk**: very low; no hosttest text/pixel check changes for existing states
  (`home_1/2`/`home_swipe_half` unchanged); verify hosttest motion + damage.
- **Safe?** **SAFE**.

### 6. Back-swipe release completion is far too fast (40 ms floor) — SAFE (small, app)

- **Screen/region**: back swipe from any page to Home/previous page; the
  release-to-rest portion (not the 1:1 finger drag).
- **Evidence**:
  - spec: UI2-SPEC section 8 "Back to Home by swipe | ... rest of the way in
    200 ms at most, straight"; NANO7-motion (`nano7-motion.md`) measured
    release completion 200→240 px: 132-137 ms (near-linear / power ~1.2,
    RMSE 1.3 px, ~8 frames), total active 0.51-0.58 s with 0.44 s drag.
  - observed source (`ui2_app.cpp:2596-2633` `back_gesture_update`, line 2623):
    `app.trans_dur = 0.20f * fmaxf(0.2f, fabsf(target - dx) / 360.0f)` with
    linear progress in `draw_transition` (POP uses raw `u`). At `dx=300` (the
    360 px equivalent of the measured nano release at 200/240 = 83 %), the
    remainder is 60 px = 1/6 page; `max(0.2, 0.1667) = 0.2`, so
    `dur = 0.040 s` = **2.4 frames** at 60 Hz. Measured nano equivalent is
    ~132 ms (~8 frames) — current is ~3.3x faster. Any release >80 % gets the
    same 40 ms floor. (At `dx≈108` or less it reaches 200 ms only for very
    small progress.)
- **Why visible**: letting go past 1/3 after a normal swipe slams the page to
  rest in 2-3 frames instead of a smooth ~0.13 s glide; it feels like a jump,
  especially compared to the measured nano back-swipe.
- **Exact proposed fix** (`ui2_app.cpp`, `back_gesture_update`): replace the
  duration line with a speed-based duration capped by 200 ms, e.g.
  `const float rem = fabsf((go_back ? (float)HALO_W : 0.0f) - dx);`
  `app.trans_dur = fminf(0.20f, fmaxf(0.05f, rem / 450.0f));`
  (60 px -> 133 ms, matching the 132-137 ms measurement; long remainder capped
  at 200 ms per spec; linear progress already in `draw_transition`). Keep the
  >1/3 or >300 px/s release rule unchanged.
- **Risk**: low; local constant/formula; hosttest motion checks only require
  POP progress to advance and settle (settle loop is 150 frames), so 6 extra
  frames are fine; re-run full hosttest.
- **Safe?** **SAFE**.

### 7. Toast stays 3 s instead of the spec's 2 s — SAFE (one constant, app)

- **Screen/region**: toast overlay, bottom panel y388..467 (all notices, e.g.
  `state_toast_notice.png`, "Time set", "Settings reset", "Added to queue").
- **Evidence**:
  - spec (UI2-SPEC section 8): "Volume panel, toast, letter tile | there at
    once; gone 2 s after the last key ... out: 6 frames"; section 11 `toast`
    Touch: "gone after 2 s, the list below stays usable".
  - observed source: `ui2_app.cpp:372-374` `toast_start()` sets
    `app.toast_until_ms = halo_ms() + 3000u`; `toast_tick` fades with
    `dt / 0.1f` (100 ms ≈ 6 frames at 60 Hz) — fade matches spec, hold time is
    1 s too long. Old hosttest round-5 log recorded 180 visible frames (3 s).
- **Why visible**: every toast (volume note, queue, reset, time set, error,
  output change) lingers a full extra second over content, and queued toasts
  are delayed accordingly.
- **Exact proposed fix** (`ui2_app.cpp:374`): change `3000u` to `2000u` (keep
  the 100 ms out fade and FIFO queue). No other code depends on the constant;
  current hosttest settles toast by `advance_frames(210)` (>2 s + fade) and
  checks visible immediately after `state_ok("toast_notice")`, so it remains
  green.
- **Risk**: tiny; no perf/idle impact.
- **Safe?** **SAFE**.

### 8. Time wheel selection band is half height and barely visible vs the measured nano picker wheel — SAFE colour/contrast immediately; 53 px height needs hosttest row update

- **Screen/region**: new `Time` page (`UI2_SCR_TIME`; fresh `state_time.png`,
  `state_time_12h.png`, `state_time_24h.png`), both dark wheel panels
  (y36..145 and y152..261), selection band around the centre row.
- **Evidence**:
  - spec/measured (NANO7-SPEC section 8 "Picker wheel (Timer, M)"): gradient
    panel 42:090909 to 117:424344 mirrored; selection band y119–171 = **53 px
    high**: top line AFAFAF, 120:7A7B7C 145:68696A **146:4F5051** 170:4A4B4D,
    bottom line 565758, then 272727 shadow.
  - observed source (`ui2_screens_settings.cpp:4031-4037, 4281-4298`):
    `kTimeRowH = 28`, `kTimePanelH = 110`, `kTimePanelY = 36`,
    `kTimeDateY = 152`; `draw_time_wheel_panel` makes the band only
    `center ± kTimeRowH/2` = **28 px high** (rows 77..105 in time panel),
    overlay is `ui2_fill_alpha(..., 0xFFFFFF, 18)` = 7 % white, top/bottom
    lines `0x9AA3AD` / `0x8A9098` at alpha 150. Fresh renders: the centre
    digits are white, but there is no visible glass band/gradient around them
    (only a faint tint), so the wheel reads like a flat 3-row list, unlike the
    measured nano wheel.
- **Why visible**: the Time page is the main new screen of round 10; its picker
  wheels are the key visual, and the selection band is the nano's most
  recognisable wheel affordance. Both panels currently look almost unbanded.
- **Exact proposed fix** (`ui2_screens_settings.cpp`, `draw_time_wheel_panel`):
  draw a ~52-56 px high band centred on `center` (e.g. `top = center - 26`,
  `bot = center + 26`), clipped inside the card x18..341: vertical gradient
  with stops 7A7B7C at top+1 -> 68696A near middle-? -> 4F5051 at `146`-style
  hard step -> 4A4B4D to bottom-1, 1 px AFAFAF top line, 1 px 565758 bottom
  line, 1-2 px 272727 shadow below; keep text white/faded as now. The
  immediate contrast-only version (same 28 px geometry, use the measured
  gradient/lines) needs no test changes. Full 53 px height: update hosttest
  `check_time_wheel_render` rows 77/105 (time) and 193/221 (date) to the new
  band top/bottom lines (round-10 test lines ~5918-5935; it checks row-to-row
  pixel diff >100 at band line rows).
- **Risk**: low; local drawing, band-guarded, full-redraw damage checks cover
  it. Changing height requires the four hosttest row constants updated.
- **Safe?** **SAFE** (colour/contrast version now; height version safe with
  the 4-line hosttest update).

### 9. Now Playing long title/album does not slide (fade/clip only) — NEEDS DECISION (new motion; perf/idle/hosttest)

- **Screen/region**: Now Playing title panel y32..75 (title baseline 180,52
  max 328; subtitle baseline 180,70 max 328).
- **Evidence**:
  - spec (UI2-SPEC section 2 "Long titles"): "Now Playing: wait 2 s, slide
    **once** to the left at 40 px/s, wait 2 s, jump back. Strip 336 x 32, under
    2 ms per frame (model). Not while the finger is down." NANO7-SCREENS
    section 7 lists long title movement (medium confidence).
  - observed source: `ui2_screens_now.cpp:1305-1322` `draw_np_titles()` calls
    `ui2_text_fade(UI2_TS_NP_TITLE, title, 180, 52, 1, 328)` and the same for
    subtitle; there is no marquee state/timer (`NowState` has no title phase).
    `ui2-now.md` limit line 79 explicitly records "Title scrolling (wait 2 s,
    slide at 40 px/s) from SPEC section 2 is not animated; long titles
    fade/ellipsis to 328 px." Fresh fake library contains
    `"The Longest Drive Home Through The Night"` (visible clipped in
    Search Results row 4), so real long titles hit this.
- **Why visible**: long song titles / long artist-album subtitles are cut at
  328 px with an 18 px fade; the user cannot read the rest, and there is no
  motion where the nano/spec says there should be a slow one-way marquee.
- **Exact proposed fix** (`ui2_screens_now.cpp`, now owner): add per-page
  marquee fields to `NowState` (title/sub offsets, phase start ms, whether
  overflow) reset on track change/enter; in `now_update_np` when title/sub
  width `ui2_text_style_width(UI2_TS_NP_TITLE/SUB, text) > 328`, run phases
  hold 2 s -> slide left at 40 px/s over `width-328`+margin clipped to strip
  x12..347 (336 x 32), hold 2 s -> jump back; mark dirty only on whole-pixel
  offset change and phase change; stop while finger down. Draw via
  `ui2_text_style` clipped (not fade) with whole-pixel shift. Keep static
  short-title states unchanged.
- **Risk**: medium; adds periodic dirty frames on Now Playing (already live
  while playing, but paused long-title state would become live every 2 s),
  and hosttest idle/live state expectations/bypass may need updating; cost is
  model <2 ms per frame but not measured on player.
- **Safe?** **No (needs decision)** — new motion + idle/perf/test impact.

### 10. Sound page: four promised settings are permanent grey `Unavailable` rows — NEEDS DECISION (data + UI + core plumbing)

- **Screen/region**: `Sound` page, accessed from Settings -> Sound; below the
  first screenful, rows 8-11 at card card y517.. (scroll bottom): `Stereo
  Width`, `Listening Sliders`, `Speed`, `Fade on Skip`.
- **Evidence**:
  - spec (UI2-SPEC section 10, "Settings groups -> Sound"): Sound holds
    "Equalizer, Digital Filter, Gain / Volume Limit, Balance, Gapless / Replay
    Gain, DSD Mode, **Stereo Width** (slider `stereo_width` 0 to 200),
    **Listening Sliders** (equalizer page with `tone_*`), **Speed** (slider 50
    to 200), **Fade on Skip**".
  - observed source (`ui2_screens_settings.cpp:1025-1032`, `refresh_sound`):
    rows 8..11 are hardcoded `{"Stereo Width", "Listening Sliders", "Speed",
    "Fade on Skip"}` with `RF_DIS`, sub `"Unavailable"`, `END_NONE`; drawn in
    the last card (`draw_sound_page`, gy 521, gn 5). They are non-actionable.
  - observed core/data: the core keys already exist in
    `app/core/include/settings_keys.h` (`CFG_WIDTH "stereo_width"` 0..200,
    `CFG_SPEED "speed"` 50..200, `CFG_FADE_MS "fade_ms"` 0..3000, `CFG_TONE_ON`
    + `CFG_TONE_0..9` listening sliders); the UI data layer has no matching
    `HUI_SET_*` ids (`halo_ui_data.h` ends at 42 `HUI_SET_DLNA_ON`, count 43),
    so the UI cannot read/write them.
- **Why visible**: scrolling Sound exposes four dead grey rows (`Unavailable`)
  where the design promises sliders/switches; features simply cannot be
  adjusted from the UI. (The first view matches `sound.png`; this is the
  scrolled bottom of the same page.)
- **Exact proposed fix**:
  - data owner (`halo_ui_data.h/.cpp` fake+core): append HUI ids for
    stereo_width (slider 0..200, def 100), speed (slider 50..200, def 100),
    fade_ms/Fade on Skip (probably toggle 0..1 or slider 0..3000; spec calls
    it toggle/switch? group table says Fade on Skip without kind; existing
    `CFG_FADE_MS` 0..3000), tone_on+tone_* (10 sliders or Listening Sliders
    equalizer page), map to CFG_* in `cfg_for_setting`; mirror fake==core.
  - settings owner: replace hardcoded rows with real settings rows/actions:
    Stereo Width -> slider page (0..200, default 100, e.g. "Stereo Width" head
    "100%"); Speed -> slider page (50..200, "100%"); Fade on Skip -> toggle or
    slider; Listening Sliders -> equalizer-style page for tone_* (or at least
    toggle/list per spec); update `refresh_sound` and `update_sound_page`
    action cases; hosttest Sound action/no-dead-row coverage.
- **Risk**: medium/high (touches core adapter, settings keys, UI, possibly
  player apply hooks); not a look-only fix.
- **Safe?** **No (needs decision)** — data/API + UI feature work; spec-backed
  but beyond a safe local edit.

## 4. Other remaining differences (below the top 10)

Ordered roughly by visibility/effort; additions/edge states not gating the
top 10:

1. **Now Playing controls format line never replaces "N of M"** — spec
   (UI2-SPEC section 10) says Song info/format takes the place of "1 of 11"
   for 2 s after each song change (`FLAC 24 bit, 96 kHz` style; data fields
   `codec/file_bits/file_rate` exist and library Song Info already formats
   `"FLAC 24 bit, 96 kHz"`). Fresh `state_now_playing_controls.png` and
   `draw_controls_overlay` (`ui2_screens_now.cpp:1440` function, count block at
   1462) always draws `%d of %d` at 180,96; no timer/format. Needs timer
   + idle/hosttest handling (paused NP static-state idle tests would dirty for
   2 s) — needs decision.
2. **Queue row menu placeholders / Song Info facts page missing** — observed
   `ui2_screens_now.cpp` `queue_menu_action` (~line 2162; case 5 at 2207):
   option 2 "Add to Playlist" only toasts `"Choose a playlist"` (no playlist
   chooser); option 5 "Song Info" does nothing (empty case, sheet closes).
   Library row menu `ui2_screens_library.cpp` case 5 "Song Info" (line 1009)
   toasts
   `"FLAC 24 bit, 96 kHz"` instead of the UI2-SPEC §10 Song Info facts page
   with all tags in full. Both are real dead-end menu actions. Needs UI work
   (chooser sharing library's picker + facts page) — needs decision.
3. **Bluetooth Sound Quality choice first option says `Auto`, spec says
   `Automatic`** — observed `halo_ui_data_fake.cpp:362` and
   `halo_ui_data_core.cpp:159` both `kOptBtCodec = {"Auto", ...}`; choice page
   displays options verbatim (`state_bt_codec.png` row 0 reads `Auto`), while
   spec §10 says "Automatic, SBC, AAC, LDAC, UAT" and `bt_codec_quality()`
   already maps `Auto` to `Automatic` for the sub line. Fix: change option 0
   strings in both providers (keeps fake/core parity; choice width fits) or
   map in choice display. Safe tiny (data owner), hosttest has no `Auto`
   pixel assertion.
4. **Player Off row sub wording `5 min` vs mock `After 5 minutes idle`** —
   fresh `state_settings_screen.png` vs `slider_page.png`: Screen Off uses
   `After 30 seconds`, Player Off shows `5 min` (`player_off_value_text`,
   `ui2_screens_settings.cpp:1152-1168`); mock shows `After 5 minutes idle`.
   Fix is a wording change in `player_off_value_text`; hosttest checks `"5 min"`
   at line 5855 (and slider header maybe) so requires a hosttest text update.
   Optional/low.
5. **Wi-Fi AirPlay/DLNA rows always grey disabled `Unavailable`** — fresh
   `state_wifi_results/connected` show `AirPlay`/`DLNA` with grey `Unavailable`
   sub and OFF switches; spec table `wifi` shows normal black titles + OFF
   switches. Round-10 settings deliberately held them disabled until services
   exist (`app.caps.airplay/dlna=0`, defs `disabled=1`). Needs owner/data
   decision; not a safe UI-only change.
6. **Bluetooth/Wi-Fi radio-off pages are switch-only** — fresh catalogue
   `screen_30_Bluetooth.png` / `screen_31_Wi-Fi.png` show only the header
   switch card on stripes (no Devices/Networks header, no Sound Quality card,
   no `Visible as HiBy R3 Pro`, no AirPlay/DLNA). Spec tables show those fixed
   cards regardless of radio state; round 10 intentionally made radio-off
   switch-only and hosttest asserts it. Needs owner confirmation (would also
   be resolved cleanly by the fixed-card layout in top item 1 if desired).
7. **Lock backdrop uses `wall_graphite`, not dark blurred cover** — fresh
   `state_lock.png` vs `lock_screen.png` mad 56.90 / 0.81 % <=8; spec table
   says `np_dark` first/last row repeated; `ui2_screens_misc.cpp` `lock_draw`
   calls `full_bg()` (wall_graphite) and `cover_312` crop. Remaining half of
   old `ui2-look` 4.2; lock is optional and currently not pushed by any normal
   UI path (only test state/catalogue), so visible only if lock is wired later.
   Needs shared `np_dark`/memory decision with now module.
8. **Charging page is never auto-opened on charger plug; `battery_empty` never
   shown on power-off event** — observed app: no code pushes `UI2_SCR_CHARGING`
   except catalogue/test state (`ui2_app.cpp` `open_catalog`); `HUI_EV_POWER_OFF`
   (value 1) calls `ui2_battery_low_show()` (10 % dialog) rather than
   `battery_empty` page; spec says charging page "Shown when a charger is
   plugged in while nothing else happens" and `On SVC_EV_POWER_OFF: page
   battery_empty`. Screens themselves render and match the mocks (mad 2.22 /
   2.15). Needs visual event semantics core/app flow decision; battery_low at
   <=10 % works in tick. Device-only behaviour (not host-testable fully).
9. **Push to Now Playing changes the bar instantly instead of moving/turning
   silver -> dark with the page** — UI2-SPEC §8 row "To Now Playing | as one
   page deeper, but the bar moves too: it turns from silver to dark | 18
   frames"; NANO7-SCREENS §1 "Silver and dark bars slide with their page when
   the colour changes." Observed `ui2_app.cpp` `draw_transition`/`ui2_app_draw`
   (~lines 3290-3340 current): kept pages are rendered with `with_bar=false`
   for non-Home pushes; the destination bar (`pages[depth]`) is drawn fixed on
   top from frame 1, so pushing from a silver list page to dark Now Playing
   flips bar colour/title immediately while pages slide. Pushing between
   silver pages is correct per spec (title changes first frame, bar stands
   still). Fix needs bar-in-kept-page transition (like Home zoom) — medium,
   needs decision.
10. **Lyrics line-change slide is linear, not quad-out** — spec §8 "Lyrics |
     moving on by 42 px | 10 frames, quad out"; observed
     `ui2_screens_now.cpp` (`now_update_np`, currently lines ~1979-1988):
     `step = dt * 252.0f; // 42 px in 10 frames` applied linearly to
     `lyrics_anim_px` (old `ui2-now.md` claimed 250 ms quad-out, code is
     166.7 ms linear). Tiny easing change; visible as slightly mechanical line
     slide. Safe local easing change (now owner; current file has concurrent
     r11-now edits; verify no hosttest timing check depends on 252 px/s).
11. **Long second lines/settings rows ellipsize instead of 18 px fade** — spec
     §2 "A longer one fades out over its last 18 px"; library titles use
     `ui2_text_fade` (good) but subtitles (e.g. album artist meta, queue row
     subtitle, search row sub) and settings rows use `ui2_text_style` (halo
     ellipsis / three dots). `ui2_text_fade` exists and hosttest verifies it;
     only titles were switched. With default fake names widths fit; real long
     artist/album names show `...` instead of fade. Safe-ish systematic swap
     for text lines with `max_w`; verify measured widths/hosttest.
12. **Search/keyboard letter preview tile above finger and key-press slide**
     — NANO7-SCREENS §16 suggests "Show the letter in a tile above the finger
     and take the letter on lift"; current keyboard marks the pressed key and
     writes the letter on lift but shows no floating keycap preview. UI2-SPEC
     search table/mock do not include it; lower priority.
13. **Home open: 50 ms lit icon hold** — UI2-SPEC §8 "Open from Home | icon
     lit 50 ms; page grows from screen centre"; current tap release starts the
     270 ms zoom immediately; the lit icon is only visible while the finger is
     down. Subtle; adding a 50 ms delay touches navigation timing and tests.
14. **Output sheet / Queue row menu backdrop is a procedural darkened strip /
     live 60 % fill rather than a pre-dimmed page copy** — spec §11 says the
     page behind is the ready dark copy (not live); visually row menu matches
     mock (mad 5.53) and output sheet mad 5.26; only the spec/performance
     wording differs (live full-page 5-bit fill costs ~4.9 ms model per
     damaged frame while a menu is open if whole screen damages). Low visible,
     perf cleanup.
15. **Queue row Add to Playlist / Song Info** same as section 4 item 2 (in
     queue menu); queue row menu "Play Next/Add to Queue/Favourite/Go to
     Album" work.
16. **Search results header bar & Search page:** matches now (live results,
     uppercase keys, top bar/shadow). Search Results row long title uses fade
     clip (fresh `screen_15`/`state_search_results` show `...`? actually
     `"The Longest Drive Home Throu"` fading out over last 18 px, good).
17. **Catalogue screens 34 Storage / 35 Library Rescan** use older split
     layouts (Storage: Memory card + USB disk + Internal storage; Rescan:
     Automatic Scan/Start Scan/Progress/Folder/buttons), while the reachable
     Settings -> Library page matches `info_page` mock (fresh
     `state_settings_library` / `state_info_page` mad 3.93). Catalogue-only
     difference; if screen 34/35 are ever reached directly they diverge from
     the spec's single `info_page` table. Note for catalogue/test completeness.
18. **Catalogue screen 25 Gapless / 27 Shuffle / 28 Repeat** exist as
     standalone pages though UI2-SPEC §10 says no page of their own; they are
     not reachable from Settings (Sound has inline Gapless toggle, shuffle/
     repeat are in controls) and are kept only for the 38-screen catalogue
     contract. Deliberate; no action.
19. **Home 3-page/12-icon layout and all 12 icons** match; play/Bluetooth
     signs on Home and the always-present back sign are intentional
     UI2-SPEC §13 deviations (fresh home mad 2.53).

## 5. Deliberate deviations checked (not counted as bugs)

Checked UI2-SPEC section 13 against fresh renders/source: play + Bluetooth
signs on Home (Home shows both when active), small back sign in every browsing
bar (`bar_back_*` at 8,8; titles at x28), Album page head with cover+Play/
Shuffle (rows start y188), controls overlay 5 icons (repeat, shuffle, heart,
lyrics, list — NANO7-SCREENS lists heart in place of Genius), cover 312 at
(24,76) with title panel y32..75, battery full/charging disc pages, keyboard/
output sheet/row menu/EQ bands, darker status signs (sprites in `ship/`),
"Balanced 2.5 mm" (spec v2 vs mock's old 4.4 mm), radio-off switches and
disabled AirPlay/DLNA (round-10 product choices; see section 4 items 5-6).

## 6. Safe fixes to dispatch now (parent → file owners)

Exact criteria: small, local, spec-backed, no Apple asset, no perf/idle risk.

| # | Owner/file | Fix | Evidence / spec | Test note |
|---|---|---|---|---|
| S1 | `ui/ui2_app.cpp` (`toast_start`, line 374) | `3000u` -> `2000u` | UI2-SPEC §8/§11 toast gone after 2 s; out fade 100 ms already 6 frames | hosttest waits 210 frames; no exact-duration check |
| S2 | `ui/ui2_screens_home.cpp` (`home_draw` dot lines 352-361, `home_update`/`home_enter`) | track settled page when pager rests; draw dot from settled page, not `pager.page` at release | UI2-SPEC §8 bold "dot changes at the end"; NANO7 §9.5; `halo_pager_go` sets page at release | hosttest home_1/2/swipe_half unchanged; re-run motion/damage |
| S3 | `ui/ui2_app.cpp` (`back_gesture_update`, line 2623) | speed-based release duration `fminf(0.20f, fmaxf(0.05f, rem_px/450.0f))` (60 px -> 133 ms) | UI2-SPEC §8 "rest 200 ms at most straight"; nano-motion measured 132-137 ms vs current 40 ms floor | hosttest transition checks monotonic + 150-frame settle; re-run |
| S4 | `ui/ui2_screens_settings.cpp` (`draw_slider_page`, lines 2255, 2273-2279) | move Player Off/Time Zone range labels clear of slider (e.g. baseline 138 below knob, or 84 above), draw after slider; widen header value max_w 80 -> 140 | measured `state_player_off` `0 min`, `state_time_zone` `UTC-`/`14:00`/`UTC+00:...`; track x56..304 y99..111 painted after labels | Time Zone half no test change; Player Off update hosttest lines 5882-5884 y/baseline |
| S5 | `ui/ui2_screens_now.cpp` (`now_update_np` lyrics anim, current ~1979-1988) | make 42 px line-change slide quad-out over its 10 frames (store progress/eased offset; currently linear `dt*252`) | UI2-SPEC §8 lyrics 10 frames quad out; reported 250 ms quad-out in old report not in code | coordinate with r11-now edits; re-run now/idle tests |
| S6 | `ui/halo_ui_data_fake.cpp:362` + `ui/halo_ui_data_core.cpp:159` (`kOptBtCodec[0]`) | `"Auto"` -> `"Automatic"` (both providers together; or map in choice display) | UI2-SPEC §10 options Automatic, SBC, AAC, LDAC, UAT; fresh `state_bt_codec` shows `Auto` | no hosttest "Auto" ink check; fake/core parity preserved |
| S7 | `ui/ui2_screens_settings.cpp` (`draw_time_wheel_panel`, lines 4281-4298) | immediate: strengthen band gradient/lines at measured colours inside existing 28 px geometry; optional full step: 52-56 px band + shadow using NANO7-SPEC §8 stops (7A7B7C/68696A/4F5051/4A4B4D, AFAFAF/565758/272727) | NANO7-SPEC §8 measured 53 px glass band vs 28 px 7 % white; fresh `state_time*` band nearly invisible | colour-only keeps rows 77/105 test; 53 px height needs hosttest `check_time_wheel_render` rows updated |

Not safe now (hold for owner decision): top items 1, 3, 4, 9, 10; section 4
items 1-2 (format line, Song Info/Add to Playlist), 5-6 (AirPlay/DLNA, radio-off
switch-only), 7 (lock backdrop), 8 (charging/battery-empty auto-show), 9 (push
to NP bar transition), 14 (pre-dimmed row-menu copy). Optional wording tweaks
(Section 4 item 3/4) require hosttest text updates.

## 7. Coverage and limits

- Host-only: no device/adb/flashing/emulator/audio. Touch/physics, 60 fps,
  panel colours and real hardware services were not exercised. Fresh hosttest
  ran on Hyperion with the default fake provider; `HIBY_CORE=1` was not run.
- Renders are from the 08:54 tree snapshot (round-10 state + `aa6199e`); during
  the audit other round-11 agents edited `ui2_app.cpp/.h`,
  `ui2_screens_library.cpp`, `ui2_screens_now.cpp`, `halo_ui_data.h/fake`.
  Findings anchored to current source by function names were re-read at ~09:05;
  line numbers may shift and no safe fix was applied by me.
- Comparisons against mockups use the scratch generated UI2 mocks (not Apple
  images). Fake data (names, counts, covers, clock, caps, radio state) accounts
  for expected metric differences; only layout/text/motion gaps are counted.
- Motion items 3, 4, 5, 6 and section 4 item 9 are inferred from source
  formulas/hosttest frames, not measured on the player. Round-11 hosttest
  updates (blank-first-page, sort order, 312 art) were not yet in hosttest at
  the time of my fresh run; hosttest owner will re-run the final suite.
