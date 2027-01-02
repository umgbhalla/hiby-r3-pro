# Round 15 Team B: Settings group lists, Screen Off time, switch slide, EQ off, date wheels

Role `ui3-r15-settings` (subagent). Worktree `r15-round2-wt` (base `bc08bba` + round-15 cover fix + new widget API). Date 2027-01-02.
Owned files written:

- `app/halo/port/ui/ui2_screens_settings.cpp`
- `app/halo/port/reports/ui3-r15-settings.md` (this report)

No edits to widgets/app/art/fonts/data/hosttest/core/vendor/docs, no commit/push,
no device/adb, no Apple art/fonts/screenshots. Concurrent round-15 changes by other
agents were present in the tree during builds and were not touched or claimed here.
Labels: **measured** = harness/compiler in this session; **observed** = read in
source; **not run** = not exercised.

## 1. Result

1. **Settings pages are group lists (UI3 4.1).** One `PageModel` + `build_page_model()`
   declares every settings page's cards and row keys once; `group_list_draw()` and
   `group_list_hit()` place, draw and hit-test from that same model. Migrated: top,
   Sound, Screen and Sleep cards, Library/Storage, General, local Screen Off choice,
   choice pages, toggle pages, confirm pages (Gain/USB), Listening Sliders, Rescan,
   About, Diagnostics, Time page card, and Bluetooth/Wi-Fi header/list/bottom cards
   and BT detail. Slider pages (Balance/Max Volume/Width/Speed/Fade/Time Zone/Tone
   slider/Player Off) were not card-group pages and are unchanged.
2. **Screen Off shows the real idle time.** `refresh_sleep()` reads
   `halo_system_get_idle()`'s `off_ms` and maps it to `Never / 15 s / 30 s / 1 min /
   5 min`; other values read as `N s` / `N min`. Choice taps still write
   `display/screen_off_choice` and call `halo_system_set_idle(..., kScreenOffMs[i],
   ...)`; default 30 s unchanged; no flash writes.
3. **Switch knob slides in 8 frames (UI3 7.3 #8).** Inline switches and toggle pages
   use `ui2_switch_draw_anim()` with state in `SState`; 8 frame steps, idle clean
   afterwards, disabled switches stay static/disabled.
4. **Equalizer Off (7.3 #13).** Off/disabled draws `vtrack_fill_off` and `knob_small`
   at alpha 153 (60 %); On keeps blue `vtrack_fill` and normal knob.
5. **Date & Time restyle (7.3 #10).** Dark gradient page, two 320 x 190 wheel boxes
   with 5 x 38 px rows, regular dark digits fading to 0E0E0E ends, 4 px 101010 column
   grooves, 38 px selection band with the specified stops, `hr`/`min` words, dark
   card 24-Hour Time/Time Zone + fixed Cancel/Save; scrollable page; editing,
   24-Hour Time, Time Zone, Cancel/Save and unix conversion preserved.
6. **Volume limit bar hook defined.** `ui2_group_settings_bar_dimmed()` exported in
   `settings.cpp`; Team A must add the weak call in `ui2_app.cpp` (section 6).
   Keyboard key balloon (#11) is app/widget work; reported, not edited.

**Measured:** strict host + MIPS compile of `ui2_screens_settings.cpp` -> 0 warnings;
`build.sh host --compile-only` and `build.sh mips --compile-only` -> rc 0, 32 sources,
only the pre-existing vendor `HALO_INLINE` warning; `git diff --check` clean; scratch
host harness (copy of hosttest topology with a custom main, not in worktree) 133
checks 0 fails. PNGs inspected: `r15_time_24h.png`, `r15_eq_off.png`,
`r15_settings_top.png`, `r15_bt.png` (paths under scratch `r15-settings/out/`).

## 2. Group-list engine and layout (UI3 4.1)

`struct ModelRow { key, snap, id, y, card, idx }`, `struct ModelCard { head, head_y,
foot1/2, y, n, row0, foot_y, foot_lines, fixed_h }`, `struct PageModel { rows[16],
cards[6], bottom, trailing_y }` in `ui2_screens_settings.cpp`. Each page's keys/cards
are declared once in `build_page_model()`; draw/update/tests all rebuild the same
model (no per-frame allocation; stack only).

Layout numbers used:

```text
 card art x 4..355 (visual x 8..351), row height 64, first card row y 40
 next card row y = previous rows*64 + 11 (no footnote)
 footnote line 1 baseline = card bottom + 28; line 2 = +19 (one per card)
 next card after footnote = last footnote baseline + 16
 last card bottom = row_y + rows*64 + 4; scroll content bottom = +12
 row title x 20, baseline row_y+39 (no sub) / row_y+27 (sub)
 sub/value x 20, baseline row_y+50
 arrow 328, row_y+22; switch 280, row_y+14 (62x36)
 footnote centre 180, NOTE style, max width 328
 touch x 8..351 (344 wide), whole row 64 high
```

Special declarative cards keep their old coordinates: Screen and Sleep first card
row y 177 (head Brightness y62, head When nobody touches it y166); General cards
40/691; Library memory card y73 with head y62 + meter row, auto-scan card y276,
buttons trailing_y 352, foot 426; Storage cards y73 / USB y307 (head 297) /
Internal y413 (head 403), note 505; Rescan cards y73/212, head y62, buttons 348,
foot 422; Diagnostics cards y70/244/738 with heads y60/234/728; BT/Wi-Fi header card
y40, list viewport card row y143 fixed height 200 (3 visible rows, inner scroll),
bottom card y346 (BT 1 row + foot 434; Wi-Fi 2 rows); Time card moved to y438
(unscrolled) as part of the wheel page.

**Intentional visual changes (hosttest-visible):**

- One-line row titles baseline `+40` -> `+39` (UI3 4.1). Sub lines unchanged.
- Footnotes now baseline `card bottom + 28` instead of `+24` (choice/toggle/confirm):
  choice/toggle notes 4 px lower; Confirm Gain note moves from fixed y340 to y281
  (card bottom 253 + 28), USB note y340 -> y345 (card bottom 317 + 28).
- Footnote max width 336 -> 328 (`draw_foot`/`wrap_note`; may rewrap a long note).
- Screen Off choice words changed to `Never / 15 s / 30 s / 1 min / 5 min` (UI3 4.2/4.3);
  Screen Off row value is now the live `halo_system_get_idle()` off_ms word.
- Date & Time page geometry/colours changed completely (section 5); old fixed
  y-based time tests (band colours, old 3-row panels, old card y272/button-only
  taps, old wheel taps at y119/235/304/368) must use the new geometry/keys.
- Bluetooth/Wi-Fi list cards keep exact old row y143/207/271 and bottom card 346;
  the scroll thumb and busy sign are now drawn after the model card.

No row ordering or actions changed; no Play From / Playback / round-3 rows added.

## 3. Test hook and row keys

Exported from `ui2_screens_settings.cpp` (declare in hosttest):

```c
int ui2_settings_test_row_rect(const char *key, int *x, int *y, int *w, int *h);
```

Returns 1 if the **current top settings page** has that row key and writes the stable
screen rectangle `x=8, w=344, h=64`, `y = unscrolled row y - sscroll(state)` (scroll
applied). It returns 1 even while the row is offscreen (`y` then lies outside
44..479; callers should check visibility or scroll first). Returns 0 for an unknown
key, non-settings top pages, and card-less pages (slider pages, EQ normal page,
Time's wheel columns are not rows). `ui2_settings_test_fade` is unchanged.

Keys (current page scope; prefix per page where shown):

- **Settings top:** `bluetooth`, `wifi`, `sound`, `display`, `library`, `general`,
  `switch_off`.
- **Sound:** `sound/equalizer`, `sound/digital_filter`, `sound/gain`,
  `sound/volume_limit`, `sound/balance`, `sound/gapless`, `sound/replay_gain`,
  `sound/dsd_mode`, `sound/stereo_width`, `sound/listening_sliders`, `sound/speed`,
  `sound/fade_on_skip`.
- **Screen and Sleep:** `screen_off`, `player_off`, `sleep_timer`,
  `charging_light`.
- **General:** `general/usb_mode`, `general/language`,
  `general/keys_screen_off`, `general/headset_keys`, `general/pause_on_unplug`,
  `general/next_folder`, `general/resume`, `general/time`, `general/about`,
  `general/diagnostics`, `general/reset_settings`, `general/restart`.
- **Library:** `library/meter`, `library/free`, `library/music`,
  `library/auto_scan`; unavailable: `library/unavailable`.
- **Storage:** `library/meter`, `library/free`, `library/music`,
  `storage/usb_disk`, `storage/internal`; unavailable: `storage/unavailable`.
- **Screen Off choice (SM_SCREEN_OFF):** `screen_off/never`, `screen_off/15s`,
  `screen_off/30s`, `screen_off/1min`, `screen_off/5min`.
- **Listening Sliders (SM_TONE):** `tone_on`, `tone_temperature`, `tone_deep_bass`,
  `tone_bass`, `tone_thickness`, `tone_vocal`, `tone_female`,
  `tone_sibilance_low`, `tone_sibilance_high`, `tone_impulse`, `tone_air`.
- **Choice pages:** `<setting>/<option_index>` 0-based: `eq_preset/N`,
  `dsd_mode/N`, `dac_filter/N`, `replaygain/N`, `repeat/N`, `language/N`,
  `bt_codec/N`, `resume/N`; Sleep Timer uses `sleep_timer/off`, `sleep_timer/15min`,
  `sleep_timer/30min`, `sleep_timer/45min`, `sleep_timer/60min`,
  `sleep_timer/90min`; unavailable/disabled single row use
  `<setting>/unavailable` or `<setting>/disabled`.
- **Toggle pages:** `gapless`, `shuffle`.
- **Confirm pages:** `gain/0`, `gain/1`; `usb_mode/0`, `usb_mode/1`, `usb_mode/2`.
- **Rescan:** `rescan/auto_scan`, `rescan/start_stop`, `rescan/progress`,
  `rescan/folder` (progress/folder are display rows, id -1, no tap action).
- **About:** `about/device`, `about/firmware`, `about/ui`, `about/core`,
  `about/dac`, `about/battery`, `about/serial`, `about/licences` (slug of label;
  absent labels have no key); unavailable: `about/unavailable`.
- **Diagnostics:** `diag/battery`, `diag/voltage`, `diag/memory`, `diag/cpu`,
  `diag/fps`, `diag/frames`, `diag/present`, `diag/uptime`, `diag/time`,
  `diag/buttons`, `diag/led_test`, `diag/sd_card`; unavailable:
  `diag/unavailable`. Row y: first section 70/134, second 244+64*i, third
  738/802/866 (cells 1-3).
- **Time page card:** `clock_24h`, `tz_minutes` (both at row_y 438/502 unscrolled;
  key may be offscreen at scroll 0).
- **Bluetooth:** `bt/header` (header switch/unavailable), `bt/device/<actual>`
  (visible 3-row viewport, `<actual>` 0-based in sorted list), `bt/sound_quality`
  (bottom card), `bt/detail/connect`, `bt/detail/forget`,
  `bt/detail/sound_quality`, `bt/detail/unavailable`; codec choice keys
  `bt_codec/N`.
- **Wi-Fi:** `wifi/header`, `wifi/net/<actual>` (visible 3-row viewport),
  `wifi/airplay`, `wifi/dlna`.

### Join notes for main 7f18e1e (Claude's new Screen and Sleep rows)

My base worktree predates 7f18e1e, so the keys above list only the four old
Screen-Sleep rows. Mapping to join Claude's rows into this same model on main:

- `refresh_sleep` on main has `rows_n = 9`; ViewSnap row indices are:
  `0 screen_off`, `1 player_off`, `2 sleep_timer`, `3 charging_light`,
  `4 clock_face`, `5 time_on_wake`, `6 idle_screen`, `7 clock_while_charging`,
  `8 wallpaper`. Visual page order on main is:
  - head "Brightness" baseline 62-s, brightness card 69-s 72 high (draw_brightness_card(app, s));
  - head "When nobody touches it" baseline 166-s;
  - card row_y 177: rows `0 screen_off`, `1 player_off`;
  - card row_y 316: rows `2 sleep_timer`, `3 charging_light`;
  - head "Clock and idle page" baseline 484-s;
  - card row_y 495 (5 rows, old base did not have this card): visual order
    `8 wallpaper` (key `wallpaper`), `4 clock_face` (`clock_face`),
    `5 time_on_wake` (`time_on_wake`), `6 idle_screen` (`idle_screen`),
    `7 clock_while_charging` (`clock_while_charging`).
  - content bottom 831 (card bottom 819 + 12); max scroll 351.
- Exact builder replacement for the `SM_SCREEN_SLEEP` branch in
  `build_page_model()` (use id = ViewSnap row index so main's update switch on
  `row == 4/5/6/7/8` works unchanged; draw callbacks index `v.rows[mr.snap]`):

```cpp
if (mode == SM_SCREEN_SLEEP) {
  int ci = model_card(m, 177);
  model_row(m, ci, "screen_off", 0, 0);
  model_row(m, ci, "player_off", 1, 1);
  int ci2 = model_card(m, 316);
  model_row(m, ci2, "sleep_timer", 2, 2);
  model_row(m, ci2, "charging_light", 3, 3);
  int ci3 = model_card(m, 495, "Clock and idle page", 484);
  model_row(m, ci3, "wallpaper", 8, 8);
  model_row(m, ci3, "clock_face", 4, 4);
  model_row(m, ci3, "time_on_wake", 5, 5);
  model_row(m, ci3, "idle_screen", 6, 6);
  model_row(m, ci3, "clock_while_charging", 7, 7);
  m.bottom = 831;
  m.trailing_y = 819;
  return;
}
```

- In `draw_screen_sleep_page()` keep `draw_brightness_card(app, s)` and heads
  at `62 - s` / `166 - s` / `484 - s`; draw the two old cards and the new
  `Clock and idle page` card through `group_list_draw(m, s, st, fill)` using the
  same fill as the other pages. `update_screen_sleep_page()` uses
  `group_list_hit(m, x, y, s)` with ids 0..8 and main's scroll-aware brightness
  hit; toggles for `time_on_wake` (id 5) and `clock_while_charging` (id 7) call
  `switch_anim_row(page, id, new_on)` (or literal keys) exactly like
  `charging_light`.
- `SM_IDLE_SCREEN = 20` local choice joins like `SM_SCREEN_OFF`: add a
  `build_page_model()` branch with card row_y 40 and 4 rows. Suggested stable keys:
  `idle_screen/off`, `idle_screen/cover`, `idle_screen/clock`, `idle_screen/wall`
  (snap/id 0..3 in `kIdleScreenOpts` order); bottom = 40 + 4*64 + 4 + 12 = 316.
  `draw_local_choice`/`update_local_choice` already use `build_page_model()` and
  `group_list_hit()` with ids 0..3, so no other change is needed once the builder
  branch exists.
- Our `screen_off_text(off_ms)` should stay for the Screen Off row value; main's dim-before-off change in `update_local_choice` is orthogonal
  and should be kept.

## 4. Switch 8-frame slide (UI3 7.3 #8)

`SState` additions: `char sw_key[32]`, `bool sw_on`, `int8_t sw_frame` (-1 at rest,
0..8 while moving). `switch_anim_start()` sets key/target/frame 0;
`switch_anim_update()` runs at the top of `ops_update()`:

```text
 toggle update frame: apply setting, start frame 0, dirty; draw at knob_t = 0 (target off)
 next update frames 1..7: frame++, dirty; t = frame/8 (on) or 1-frame/8 (off)
 update frame 8: frame++, dirty; t = 1 or 0 -> ui2_switch_draw_anim uses exact
                switch_on/switch_off picture + static label (matches static rest)
 next update: frame >= 8 -> clear sw_frame = -1, no dirty
 idle thereafter: 0 bands, 0 dirty; dt <= 0 does not advance
```

`knob_t` is 0 (left/off) .. 1 (right/on): animating ON goes 0 -> 1, OFF goes 1 -> 0;
frame 8 passes the exact 1/0 endpoint so the rest composite equals
`ui2_switch_draw()`. `group_list_draw()` injects anim state only when the model row
key matches `st.sw_key` and the row is not disabled; disabled rows call the static
disabled switch. Started on every switch toggle: Sound Gapless (`sound/gapless`),
Screen LED (`charging_light`), General 4 toggles (`general/keys_screen_off`,
`general/headset_keys`, `general/pause_on_unplug`, `general/next_folder`), Tone
`tone_on`, EQ header (`eq_on`), Bluetooth header (`bt/header`), Wi-Fi header
(`wifi/header`), AirPlay/DLNA (`wifi/airplay`/`wifi/dlna`), Time 24-Hour
(`clock_24h`), toggle pages (`gapless`, `shuffle`). Missing new art falls back inside
`ui2_switch_draw_anim` to static switches (no compile-time dependency on art names).

## 5. Equalizer Off (UI3 7.3 #13) and Date & Time (7.3 #10)

**EQ:** `draw_eq_normal()` selects fill/knob from `VF_EQ_ON` (false when EQ is off or
disabled): `ui2_nine("vtrack_fill_off", ...)` + `ui2_pic_draw_name_a("knob_small",
..., 153)`; on keeps `vtrack_fill` + full knob. Toggling EQ redraws via the switch
animation and refresh; off idle clean.

**Date & Time page geometry (measured; unscrolled):**

```text
 y 32..407   page gradient 6B6B6B (y32) -> 282828 (y407) via ui2_gradient_v (Bayer)
 y 408..479  fixed bottom strip solid 141414 (masks scrolled content)
 time box    x 20..339 (320), y 40..229 (190)
 date box    x 20..339 (320), y 239..428 (190)
 5 rows of 38 px centred in each box: row centres box_y + 19,57,95,133,171
 selection band y box_y+76 .. box_y+113 (38 high):
   y+76..94   ui2_gradient_v 8B8B8B -> 6A696E (19 rows)
   y+95..113  ui2_gradient_v 504F54 -> 4A494E (19 rows)
 box fill 0E0E0E; digits UI2_TS_SUB_DARK regular 20, centred per column,
   baseline round(yc)+6, alpha = 1 - |value - p|/2.5 (fades to 0E0E0E at ends)
 column grooves: 4 px 101010 full box height at column boundaries:
   24h time (2 cols) x 178..181
   12h time / date (3 cols) x 124..127 and x 231..234
 column centres: 24h 100,260; 12h and date 73,180,287
 hr/min words: UI2_TS_DIALOG_S regular16, baseline box_y+100 (time box),
   "hr" at hour centre+16, "min" at minute centre+16
 scroll content bottom 582; viewport bottom 408 -> max scroll 174
   at scroll 174: card rows clock_24h y264 (438-174), tz_minutes y328
 card: row_y 438 (visual 434..570), 2 rows: 24-Hour Time (switch), Time Zone (arrow)
 Cancel x8,y416,168x48 slate; Save x184,y416,168x48 navy (same as before)
   touch y408..472, x 0..179 / 180..360 (same as before)
 wheel drag/tap: centre y = 135 - scroll (time) or 334 - scroll (date);
   tap row offset steps = round((y0 - centre)/38); drag p = p0 - dy/38
 scroll gesture: drag outside wheel boxes/buttons (side margins x<20 or >=340,
   gap between boxes, or card area); wheel presses inside x20..339 claim the wheel
```

Time saving still computes `time_fields_to_unix(...)`, calls `hui_set_clock()`,
writes `HUI_SET_CLOCK_24H` and `HUI_SET_TZ_MINUTES`, toasts "Time set" and pops;
Cancel pops without changes; the old Time Zone pseudo-page list and 12h/24h wheel
columns are preserved (12h has 3 columns: hour, minute, AM/PM). No per-frame
allocation; both new gradients use `ui2_gradient_v` (screen-anchored Bayer dither).

## 6. Hooks / Team A items

**Volume limit dialog bar (7.3 #7):** defined in `ui2_screens_settings.cpp`:

```c
extern "C" int ui2_group_settings_bar_dimmed(const Ui2App &app, const Ui2Page &page);
```

Returns 1 when the top page is the volume-limit slider (`UI2_SCR_VOLUME_MAX`, or
settings `SM_SLIDER` with arg `HUI_SET_VOLUME_MAX`) and its `SState.pending_val >= 0`
(dialog open); 0 otherwise. Team A hook in `ui2_app.cpp` (currently only library and
nowplaying weak hooks are called):

```c
extern "C" int ui2_group_settings_bar_dimmed(const Ui2App &app, const Ui2Page &page)
    __attribute__((weak));
...
static bool page_bar_dimmed(Ui2App &app, Ui2Page &page) {
  ...
  if (ui2_group_settings_bar_dimmed) dim |= ui2_group_settings_bar_dimmed(app, page);
  return dim != 0;
}
```

**Keyboard key balloon (7.3 #11):** lives in `ui2_app.cpp` keyboard overlay (and
widget/art if a balloon picture/helper is added): needs a 61 x 118 balloon over the
pressed key (with stem), letter at double size, allowed to cover the field for the
top row; no `settings.cpp` change. Reported only, not implemented here.

## 7. Checks run (measured, host only)

1. Strict host compile: `cc -std=gnu++17 ... -Wall -Wextra -Wpedantic ...` -> rc 0,
   0 warnings.
2. Strict MIPS compile: `zig c++ -target mipsel-linux-musleabihf
   -mcpu=mips32r2+nomadd4 -static ... -Wall -Wextra -Wpedantic` -> rc 0, 0 warnings.
3. `HIBY_BUILD_DIR=.../r15-settings/final-host app/halo/port/build.sh host
   --compile-only` -> rc 0, 32 sources, only pre-existing vendor `HALO_INLINE`
   warning. Same for `mips --compile-only` -> rc 0. `git diff --check` clean.
4. Scratch harness (`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/
   r15-settings/custom.cpp`, copy of hosttest harness topology with a custom main;
   not committed, no hosttest edits): **133 checks, 0 fails**, including:
   - rects/keys on top, Sound, Home Screen/Sleep, General, Library, About, Rescan,
     Diagnostics, BT results, Wi-Fi results; tap by key opens Sound/Gain; unknown key
     returns 0.
   - Screen Off row text for idle off_ms 0/15 s/30 s/60 s/300 s (`Never`/`15 s`/
     `30 s`/`1 min`/`5 min`); Screen Off choice keys and 30 s tap sets
     `halo_system_set_idle` off_ms 30000.
   - Gapless animation: switch region changes across 8 moving frames, ends clean
     (`idle 30` frames: 0 bands, 0 dirty); toggle page key + animation idle clean.
   - EQ off toggle changes band pixels and is idle clean after 30 frames.
   - Time page: dark bg/band pixels, hour tap + Save -> 01:00, day tap + Save ->
     Jan 2, scroll (margin drag x6 y300->100) moves `clock_24h` rect y438->264,
     switch row + Save -> 24h off and same instant, Time Zone row opens and back,
     Cancel keeps clock 1798761600; PageModel keys/rects.
   - `ui2_group_settings_bar_dimmed` = 1 on `volume_limit_confirm`, 0 on
     `max_volume`.
   - Idle clean (20 frames 0 bands/0 dirty) on settings top, Sound, Screen/Sleep,
     Library, General, About, Rescan, BT results, Wi-Fi results, Time, EQ off.
     Diagnostics live state was skipped (known live keys/LED in fake provider).
   - PNGs inspected from scratch `r15-settings/out/`: time 24h (dark page, two tall
     wheel boxes, band, grooves, hr/min words, fixed Cancel/Save), EQ off (grey
     fills, faded knobs), settings top, Bluetooth results.
5. Existing unmodified worktree hosttest was also built/run once during WIP; its old
   time assertions fail by design (old geometry/band colours/old tap y), plus
   unrelated WIP failures from other agents' files. Existing settings action checks
   (top, Sound, General, Library, BT/Wi-Fi, About, Rescan, EQ, fades) were not among
   the failures outside old time/geometry tests. Hosttest owner will update tests to
   the new keys/geometry above.

## 8. Gaps / not run

- No device/adb/audio/timing/panel colour measurement; no full MIPS link, no
  HIBY_CORE build, no full-repo hosttest rerun (scratch harness only).
- `ui2_group_settings_bar_dimmed` is defined but **not yet called** from
  `ui2_app.cpp`; the volume-limit dialog bar stays bright until Team A adds the weak
  call above.
- Keyboard key balloon (#11) is not implemented here (app/widget owner).
- Time page rows: at scroll 0 both wheel boxes are visible (date box bottom 428 is
  masked below y408 by the fixed button strip); 24-Hour Time / Time Zone are below
  the fold and need a drag on side margins/gap/card to scroll (max 174 px). No scroll
  thumb is drawn on this page. The selection band uses `ui2_gradient_v` dither, so
  exact pixel rows are dithered around the stated stops; hosttest should check the
  dithered formula/endpoints rather than one flat RGB565 code per row.
- If art agent's `switch_track_on/off` + `switch_knob` or `vtrack_fill_off` are
  absent at runtime, the widget falls back to static switch/blue fill behavior; the
  final worktree art contains them.
