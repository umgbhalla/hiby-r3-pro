# Round 13 integration: UI font/width sweep and icon wiring

Role `ui3-r13-integration` (subagent), base HEAD `7d94c86` + concurrent round-13
fonts/icons/now working tree, date 2027-01-02. Files written by this role:

- `app/halo/port/ui/ui2_app.cpp`
- `app/halo/port/ui/ui2_widgets.cpp`, `ui2_widgets.h`
- `app/halo/port/ui/ui2_screens_home.cpp`
- `app/halo/port/ui/ui2_screens_library.cpp`
- `app/halo/port/ui/ui2_screens_misc.cpp`
- `app/halo/port/ui/ui2_screens_now.cpp`
- `app/halo/port/ui/ui2_screens_settings.cpp`
- `app/halo/port/reports/ui3-r13-integration.md` (this report)

No edits to assets/fonts, assets/ui2 generator, tools, `ui2_fonts.*`,
`halo_fallback*`, `ui2_art2.*`, hosttest, app/core, docs/design/ui3, vendor or
`build.sh`. No commit/push, no device/adb/USB, no Apple art/fonts/screenshots,
no GPL/LGPL, no private data. `measured` = host harness/compiler in this
session; `observed` = read in source/docs; `not run` = not exercised.

## 1. Result

- Audited every text call in `ui/*.cpp` / `ui/*.h` for the new Heros faces
  (Bold22/19/16, Regular20/16, large digits), the two second-line greys,
  shadows and base lines. Fixed every new ellipsis found in the rendered key
  states: music-list cover/playlist/song rows, Now Playing/Queue time widths,
  diagnostics rows, Wi-Fi keyboard hint grey, old `y+39` one-line rows.
- Wired the round-13 art into the UI: Home fallback colours, Music Menu row 0
  (no left sign, text x16, speaker mark at right), bar pause / connected
  Bluetooth / charging battery (bolt inside) sprites, lock charging battery,
  Music Menu/list signs via the regenerated sprites, new switch/knob/transport/
  list/status art used through the existing names.
- No UI file references old font names (`bold12/14/17/20`, `reg15/17`), Inter
  files or `inter_18`; no UI file calls old text hex colours (`2466BE`,
  `3E495B`, `56647A`, `56637A`, `62666C`, `80858C`, `E2E5EA`) except the
  untouched decorative slider centre mark `62666C` and non-text art colours.
- All r1–12 states, damage/band early-outs, live snapshots, NP 3-line/queue/
  lyrics/marquee/312-cover behaviour and test-state names are preserved.
- Strict host + mips compile of all 7 changed UI translation units: rc=0, 0
  warnings. Local `build.sh host --compile-only` and `mips --compile-only`:
  29+29 sources rc=0 (only the pre-existing vendor `HALO_INLINE` warning).
- Temp host render of 112 named states (PNG) and 99-state damage/idle harness:
  all 95 static states full-redraw parity 0 diff and idle clean (0 bands/fb
  change); the 4 failures are the known live animated states (`rescan_running`,
  `diagnostics*`), same as hosttest's live list. All 112 states rendered, key
  screens visually inspected.

## 2. Measured font width sweep (old face -> new face, px)

Measured with `/private/tmp/hiby-r13-int/{old,new}_measure` using the baked
font arrays (old `bold17/20`, `reg15/17` vs new `bold19/22`, `reg16/20`).

| Text (style) | Old | New | Max before -> after | Where fixed |
|---|---:|---:|---|---|
| Home label "Recently Played" (label) | 138 | 149 | 156 -> 156 | fits (label pic 160) |
| Bar title "Recently Played" (bar) | 138 | 149 | 246..292 -> same | fits with/without signs |
| Row title "Playlists" (row) | 82 | 88 | 250 -> 250 | fits |
| Row title "Screen and Sleep" (row) | 173 | 181 | 298 -> 298 | fits |
| Sub "Rowan and the Sea - 8 songs" (sub) | 231 | 264 | 246 -> **268** (222 when playing) | cover rows Artists/Albums |
| Sub "Quiet songs for after hours - 5 songs" | 292 | 329 | 306 -> **332** | Playlists rows |
| Sub "Long drives, open windows - 6 songs" | 295 | 329 | 306 -> **332** | Playlists rows |
| Sub "Unavailable on this hardware" | 229 | 256 | 298 (arrow) | fits; checked every use |
| Slider range "UTC-12:00" (sub_settings) | 83 | 97 | 90 -> 110 (font agent) | fits left range label |
| Slider range "UTC+14:00" (sub_settings) | 89 | 102 | 110 | fits right range label |
| Slider range "120 min" (sub_settings) | 58 | 71 | 80 | fits right range label |
| Head "When nobody touches it" | 172 | 225 | 300 | fits |
| Head "When plugged into a computer" | 217 | 283 | 300 | fits |
| Choice "Play the computer's sound" | 263 | 275 | 292 (END_CHECK) | fits |
| Dialog title "Raise volume limit?" | 165 | 180 | 256 | fits |
| Button "Switch Off" | 89 | 94 | 118 (130 px button, -12) | fits |
| NP_TIME "1:23:45" (Bold16 tab) | 51 | 55 | 46 -> **58** | controls time |
| NP_TIME "-1:23:45" | 58 | 60 | 58 -> still >58 by 2 px (edge) | see gaps |
| DUR "12:59" (Reg20) | 40 | 50 | 48 -> **58** | Queue rows |
| DUR "1:23:45" | 55 | 67 | 58 -> still >58 (rare >1 h) | see gaps |
| Diagnostics "1394 frames · 1079 drawn, 315 clean" | 287 | 332 | 320 -> **332** (x16..347) | Diagnostics |
| Diagnostics "copy 0.00 ms, wait 0.00 ms, eof 0" | 264 | 302 | 332 | fits |
| Diagnostics "44.8 / 494.3 GB · Mounted, free / total" | 306 | 341 | >320 -> text shortened to "… · Mounted" (238) | Diagnostics |
| Diagnostics "unavailable · loop unavailable, dirty unavailable" | 368 | 414 | >332 -> both unavailable shows "unavailable"; one missing uses "n/a" | Diagnostics |
| Diagnostics "unavailable · last: Home (1), 0 wakes" | 285 | 329 | 320 -> 332, "Last:" -> "last:" | Diagnostics |
| About "Heros (GUST), Arimo (OFL)" | 185 | 197 | 298 (arrow) | fits |
| Keyboard hint "Enter the Wi-Fi password" | 201 | 225 | 320 | fits; style now SUB_SETTINGS |
| Toast fixture "The library scan finished and all 120 songs are ready to play now" | 551 | 596 | two-line capacity 2x276=552 | still ellipsis (see gaps) |

Also checked literal call sweep: 70 direct literal `ui2_text_style/fade` calls
with numeric `max_w` -> 0 overflows. Row-sub/title literals in Settings:
all <= their `end_max_w` limits except the diagnostics cases fixed above;
`Drawing`/`Echo`/`About` values fit. Time wheel: month "September" 113 <= 120,
day/year <= 100, clock digits/AM/PM fit. Keyboard key labels (bold22) fit
their 34 px keys; page/Done/Cancel/Space labels fit their 70/92/192 widths.

## 3. Screen-by-screen audit and changes

### App shell, bar, keyboard, toasts, dialogs, volume (ui2_app.cpp)

- Bar: added `bar_shows_pause()` and `s.show_pause`; `s.bt_connected` for
  connected Bluetooth; `s.show_charge` now draws the charging battery sprite
  inside the battery and no longer draws `stat_bolt_*` as a separate sign.
  Hide/show: play while `PLAYING`/`LOADING` or live playing; pause while local
  `PAUSED` or live paused (same slot); stopped/no track hidden; `UI2_BARF_NO_PLAY`
  hides both. Round-9 touch semantics kept: the right bar zone (x>=280) remains
  the Now Playing shortcut only while playing/loading/live playing; a paused
  pause sign is visual and the right zone stays title zone (old paused tests
  unchanged). Charging removes the old bolt slot, so play/pause moves from 286
  to 304 and Bluetooth from 268 to 286 while charging (no gap rule).
- Keyboard: Wi-Fi password hint style changed from `UI2_TS_SUB` (777777) to
  `UI2_TS_SUB_SETTINGS` (666970); heading bold22 / hint reg20 max 320 unchanged.
  Caret x/cap and borrow colour changed from old `0x2466BE` to `UI2_COL_BLUE`
  (`0x236CC4`). Field placeholder stays bold19 `8A8F96`, max 196/224.
- Toast overlay: two-line wrap now first searches for a word break where both
  lines fit 276 px (new wider letters could make greedy line 1 leave an
  overflowing line 2); falls back to greedy + ellipsis. Toast vertical
  baselines/face sizing unchanged; alpha/fade/FIFO untouched.
- Dialog/confirm/battery-low/volume overlay widths checked against new faces:
  all titles/lines fit `d.w-60` and button labels fit (`Switch Off` 94 <=118,
  `Raise volume limit?` 180 <=256, etc.). No geometry changes.
- Fallback screen direct `ui2_text` uses `bold19`/`reg16` (font agent edit).

### Library (ui2_screens_library.cpp)

- Music Menu row 0: no left sign is drawn; title/sub start at **x=16** (was 60)
  with max width **294** (was 250); speaker mark stays at (328, y+20)
  (`mark_playing`, `mark_playing_sel` when selected); local track and live
  playing/paused sub logic preserved.
- All other Music Menu rows stay x=60 and baseline **y+40** (was y+39).
- Shuffle row baseline **y+40** (was y+39); Album song row number/title/
  duration baselines **y+40** (was y+39); positions unchanged (num right x34
  max30, title x48 max216, duration right x344 max52).
- Row max widths widened for new font: cover rows 246->268 when not playing
  (222 kept while playing for the mark at 304); folder rows 266->280; genre,
  playlist, non-playing song and fallback rows 306->332; search rows 300->306
  (arrow at 334). Playing song rows stay 282 (mark at 304). All titles still
  use fade, all second lines ellipsis; second lines remain `UI2_TS_SUB` 777777.
- List sign draw uses the regenerated same-name sprites; Music Menu row 0
  skips `list_now_playing`; `list_shuffle` now flat list style; marks follow
  icon agent placement (menu 328, cover/song 304, album song/pick 270, queue
  272). Pick-row plus and search caret use `UI2_COL_BLUE` 236CC4.
- Album page header/buttons, row menu, search field, empty/loading words,
  playlist edit/pick rows checked: "Rowan and the Sea - 8 songs" 264 fits 268,
  playlist subs 329 fit 332, "Play"/"Shuffle" small buttons fit, empty words
  max 262 <=328, "Playing"/"Paused" etc fit.

### Now Playing / Queue / Song Info (ui2_screens_now.cpp)

- Kept all `ui3-r13-now` layout: NP 3-line baselines 51/70/88, 66 px panel,
  cropped 312x290 cover at 24,98, controls sheet y98..221, queue/Song Info
  baselines 53/71, queue duration y+40.
- Controls time widths raised: elapsed right x58 max 46->58, remaining left
  x302 max 50->58 (fixed short times unchanged; fixes H:MM:SS/3-digit minutes).
- Queue duration max 48->58 (fixes new "12:59" width 50); title/sub widths and
  mark positions unchanged. Song Info wrap/measure already uses
  `UI2_TS_ROW_DARK` width 328; lyrics fade/queue/menu widths checked.

### Misc screens (ui2_screens_misc.cpp)

- `band_hits_text` metrics updated to the new font ascents/lines so partial-band
  damage redraws cannot clip glyphs: HUGE 40/46, NP_TITLE 19/22, NP_SUB 16/18,
  NP_TIME 16/18, EMPTY 19/22, EMPTY_S 16/18, CLOCK 76/87 (old values were
  tuned to Inter). Full-screen visuals unchanged.
- Lock battery uses `ui2_battery_draw_bucket_state(..., charging)` so a charging
  lock shows the dark bolt-inside battery; charging/battery-empty/empty pages
  text widths verified ("100 %" 113 <=348; "Your place..." 209 <=348;
  empty texts <=348; clock "12:59 PM" 210 <=300; "Swipe to open" 108 <=348).
- Lock `title`/artist fallbacks and invented words left as r1–12 behaviour
  (UI3 lock page is a later team task).

### Settings / EQ / Time / BT / WiFi / about / diagnostics (ui2_screens_settings.cpp)

- Settings/BT/WiFi rows use `UI2_TS_SUB_SETTINGS` 666970 (font agent changed
  draw_row_content; remaining direct range/header values already updated);
  music lists stay `UI2_TS_SUB` 777777. All row second lines stay baseline
  y+50, one-line title y+40; comments updated to +40.
- Verified fixed heads/labels/controls: "When nobody touches it" 225 <=300,
  "When plugged into a computer" 283 <=300, USB choice "Play the computer's
  sound" 275 <=292, "Keys with Screen Off" 217 <=248 (switch), "Listening
  Sliders" 174 <=248, timezone sliders `UTC-12:00` 97 <=110 and `UTC+14:00`
  102 <=110, Player Off `120 min` 71 <=80, "0"/"100" <=30/36, EQ scale/labels
  <=30/32 (16k 27), time wheel month September 113 <=120, dialog 220 <=256.
- Diagnostics rows now use `title_x=16`, `max_w=332` (was 20/320) so the
  regular-20 line "1394 frames · 1079 drawn, 315 clean" (332) fits without
  ellipsis. Shortened only overflowed diagnostics strings:
  FPS when both loop/dirty unavailable shows `tmp` ("unavailable"), one
  missing uses `n/a`; SD Card mounted shows `"<free> / <size> · Mounted"`, other
  SD errors show the formatter's own status ("No card", "Not mounted",
  "Space unavailable", "unavailable"); Buttons last-pressed uses lowercase
  `"last:"` (329 <=332). No data semantics changed.
- Slider centre mark decorative colour 62666C left as-is (non-text).

### Home (ui2_screens_home.cpp)

- Fallback disc colours updated to r-icons body colours: Music E27B02,
  Now Playing 267AF0, Playlists A741DA, Folders 25B7F4, Equalizer 4F637D,
  Settings 262E30, Favourites CD2B20, Recent E4E4E4, Search A741DA,
  Bluetooth 267AF0, Wi-Fi 0F95E0, USB 4F637D. Packed 140x140 icons are used
  first; fallback only if art missing. Recent stays white because Home has no
  Clock icon next to it. Labels use UI2_TS_LABEL bold19 max 156; "Recently
  Played" 149 fits; label picture height/base unchanged.

## 4. Icon wiring summary (round 13 art, final agent sha per #1033)

- Home: fallback colours above; used sprites `icon_*` unchanged names.
- Music Menu: row 0 no left sign, x16; `mark_playing` near-black speaker at
  328; other rows keep `list_*` names now flat blue-grey `9399A2->747A82`;
  `list_shuffle` flat list style; marks `mark_playing_sel` white / `_dark`
  blue unchanged names.
- Bar: `stat_play_{light,dark}` (blue glass / white), new
  `stat_pause_{light,dark}` when paused, `stat_bluetooth_connected_{light,dark}`
  when connected else `stat_bluetooth_*`, `battery_{light,dark}_charge_<bucket>`
  at 324,8 when charging (same 28x16 battery with dark bolt inside); old `stat_bolt_*`
  and non-charging `battery_*` kept for compatibility/fallbacks.
- Lock: dark charge battery when charging.
- Transport `sym_play/pause/next/previous` (steel 44x45 / 32x45 / 40x34 in
  56x56 pictures) unchanged names/x/y; control icons `sym_heart_on` now blue;
  list/overlay/knob/scrubber sprites updated by art agent and used through
  unchanged names (`knob` 38, `knob_small` 26, `switch_on/off` 62x36 without
  grip lines, `toast_check`, `big_speaker_*`, `sym_speaker_*`).
- `list_settings`/`_sel` are packed and available but the current UI has no
  Settings list row to draw them (optional per icons report). `icon_clock` /
  `icon_lock` / `icon_cover_flow` / `icon_spare` are not packed; no UI uses
  them yet (UI3 pages deferred).

## 5. Hosttest contract / state changes

- No test-state names or hooks changed; all r12 states still return 0.
- Pixel/text changes hosttest should expect:
  1. Music Menu row 0: no left sign; title/sub x16 (was 60), max294; other
     Music Menu rows title y+40 (was +39); Shuffle y+40; Album song row
     y+40.
  2. New max widths: cover rows nonplaying 268 (playing 222); folder 280;
     genre/playlist/nonplaying song/fallback 332; search 306.
  3. Bar: paused shows `stat_pause_light/dark` at x304 (or shifted by
     Bluetooth to 286; play/pause left of Bluetooth). Connected Bluetooth
     uses `stat_bluetooth_connected_*`; charging draws
     `battery_*_charge_<bucket>` at 324,8 and no separate bolt sign, so with
     charging the play/pause moves to 304 and Bluetooth to 286 (no gap).
     Paused bar touch zone remains title zone (old paused tap(320,20) checks
     unchanged); old `outside` diff regions exclude 280..320.
  4. Keyboard Wi-Fi hint style now UI2_TS_SUB_SETTINGS 666970 (baseline/ink
     box same); caret colour 236CC4 (also search/pick plus).
  5. Diagnostics rows x16 max332; FPS/SD/Buttons text shortened as in §3
     (state PNGs diagnostics* change text, no layout/row count changes).
  6. Now Playing controls/Queue time max widths 58 (normal strings render at
     same right/left edges; e.g. DLNA 1:12 ink unchanged).
  7. Toast two-line wrap may choose an earlier word break when a balanced
     split fits; `toast_long` fixture still ellipsizes on line 2.
- Widget tests for `ui2_bar_draw`: add `show_pause` and `bt_connected`
  (`Ui2BarSpec` defaults false); `show_charge` now expects the charge battery
  sprite and no `stat_bolt_*` sign slot.

## 6. Tests run (host only; measured)

1. `HIBY_BUILD_DIR=/private/tmp/hiby-r13-int/build-host app/halo/port/build.sh
   host --compile-only` -> rc=0, 29 sources, only vendor `HALO_INLINE` warning.
2. Same `mips --compile-only` -> rc=0, 29 sources, only vendor warning.
3. Strict host (`c++ -std=gnu++17 -O2 -g -pthread -Wall -Wextra -Wpedantic
   -Wno-unknown-pragmas -Wno-ignored-pragmas -DHALO_BOARD_HIBY -DHALO_R3PRO`)
   and strict zig MIPS (`-target mipsel-linux-musleabihf
   -mcpu=mips32r2+nomadd4 -static`, same warning flags) on 7 changed UI TUs
   (`ui2_app`, widgets, home, library, misc, now, settings) -> rc=0, 0
   warnings, 14 objects.
4. Temp host render harness (`/private/tmp/hiby-r13-int/render`, linked real
   port + fake provider + host display): 112 named states -> PNGs in
   `/private/tmp/hiby-r13-int/final/`; inspected Home, Music Menu (playing),
   Now Playing (3-line/paused/controls/live/lyrics), Queue, Song Info, output
   sheet, Search keyboard/typed/results, row menus, playlists, settings pages
   (sound/screen/slider/time/sound/BT/WiFi/dialogs/error), EQ, time/12h, EQ,
   misc/lock/charging/empty, toasts, volume/battery-low.
5. Temp damage/idle harness (`/private/tmp/hiby-r13-int/verify`): 99 static
   named states, paused full-redraw comparison 0 diffs, 20 idle frames 0 bands
   and 0 fb change for all 95 static states; only the 4 known live states
   (`rescan_running`, `diagnostics`, `diagnostics_lower`,
   `diagnostics_buttons_led_sd`) animate by design.
6. Literal width sweep (`audit.py`, `literals.py`, `measure`, `old_measure`):
   70 literal calls with numeric max 0 overflow; old/new widths table in §2.
7. `git diff --check app/halo/port/ui/` clean.

Not run: full repo hosttest (hosttest agent owns/updates expected text/styles;
contract sent), `HIBY_CORE=1` build/run, full MIPS static link (strict objects
only), device/adb, on-device timing/brightness/panel colours, Hyperion remote
run.

## 7. Gaps / notes

- Very long toast copy that genuinely cannot fit in two 276 px lines still
  ellipsizes line 2 (the `toast_long` fixture is 596 px vs 552 px capacity);
  the standard toast face/height is unchanged. Balanced wrapping prevents new
  cases where an earlier word break would have fit.
- NP_TIME/Queue duration widths now 58 px; strings wider than 58 px (e.g.
  "-1:23:45" at 60 px or a >1 h queue duration at 67 px) still cut at the
  2-px/side edges; normal <1 h times fit. Shorter format or smaller large-time
  face would be needed for >59-minute remaining times.
- Diagnostics strings with very large runtime values (5+ digit frame counts,
  very long key lists) can still ellipsize at max332; fixture states fit.
- `list_settings` sprite is packed but unused (no Settings row with icons);
  `icon_clock`/`icon_lock`/`icon_cover_flow`/`icon_spare` are not packed and
  have no UI yet. UI3 lock/clock/Cover Flow pages remain future work.
- `ui2_screens_settings.cpp` diagnostics wording shortened (FPS n/a, SD status,
  lowercase last) as above; hosttest should not assert old literal text.
- This round did not redesign lock/charging text or NP panel styling; existing
  round 9/11/12 layouts and caches were kept apart from the listed width/grey/
  base-line fixes.
