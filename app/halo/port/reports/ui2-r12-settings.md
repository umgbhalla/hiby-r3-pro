# ui2-r12-settings — round 12 settings (AirPlay/DLNA, Wi-Fi/BT sort + viewport, Sound rows)

Owner: `ui2-r12-settings`. Base HEAD `76111de`. Files written (only these):

- `app/halo/port/ui/ui2_screens_settings.cpp`
- `app/halo/port/reports/ui2-r12-settings.md` (this report)

No edits to `ui2_app.*`, `ui2_screens.h`, `ui2_widgets.*`, data (`halo_ui_data*`),
other screen modules, hosttest, vendor, build.sh, assets/ui2 or docs/ui2. No
commit/push, no device/adb. No real network names/passwords in tests or this
report (fake seeds `Home`, `Cabin`, `Attic`, `Guest`, `Studio`, fake devices
`Nova Buds`, `Harbour Speaker`, `Kite Phone`, `Work Laptop`). No Apple art/fonts/screenshots.

Labels: **verified** = ran on this host; **measured** = pixel/ink number from a
host render; **observed** = read in source/contract; **not run** = untested on player.

## 1. AirPlay / DLNA real switches + status (Wi-Fi page)

Source: `refresh_wifi` (rows `1+net_n` / `1+net_n+1`), `update_wifi_screen`
(row 5/6 tap), `draw_wifi_screen` (fixed card).

- `HUI_SET_AIRPLAY_ON` / `HUI_SET_DLNA_ON` are now real toggle rows (defaults off,
  from data agent: defs `disabled=0`, fake caps follow Wi-Fi cap, fake services
  `airplay/dlna` = setting on && Wi-Fi link `CONNECTED`).
- Row title normal `UI2_TS_ROW`; status cached in `RowSnap.sub` at update time
  (draw reads only the snapshot). Status precedence when on:
  1. `Playing` — `(app.live.kind == kind && app.live.playing)` or
     `(app.pb.live == kind && app.pb.state == HUI_ENG_PLAYING)`.
  2. `Ready as R3PRO` — `app.services.airplay` / `app.services.dlna` is nonzero
     (receiver running).
  3. `Needs Wi-Fi` — `app.services.wifi != HUI_LINK_CONNECTED`.
  4. `Unavailable` — `!app.caps.airplay` / `!app.caps.dlna`.
  5. `Starting...` — on + connected + supported but service flag still 0.
  Off shows `Off`. Disabled only when `!app.caps.wifi` or
  `ui2_setting_force_disabled(app, id)` (def note or `Unavailable`).
- Tap rows: AirPlay hit x8..351 y346..409; DLNA y410..473; calls
  `ui2_apply_setting(app, id, cur ? 0 : 1)` then `ui2_refresh_services(app)`.
- Fixed geometry: AirPlay/DLNA card `card_white` at 4,342 size 352x136; rows
  y=346 and y=410; two-line existing row geometry: title baselines 373/437,
  status sub baselines 396/460, switches y360/424. Never pushed by long lists.
- Radio-off page stays switch-only (round 10 choice preserved); disabled Wi-Fi
  page still single unavailable row (old `disabled_wifi` behavior preserved).

## 2. Wi-Fi / Bluetooth sorting (stable, in refresh_*_list, not draw)

- Bluetooth `sort_bt_list`: stable insertion sort, tier connected > paired >
  others; within a tier `audio != 0` before `audio == 0`; equal keeps provider
  order. Audio=0 rows remain grey (`RF_DIS`, `END_NONE`), left tap no-op, arrow
  still opens detail. Round-10 status texts preserved (`Connected, <codec>` /
  `Connected` blue, `Paired`, `Not connected`).
- Wi-Fi `sort_wifi_list`: stable insertion sort, tier connected > saved >
  others; within tier valid RSSI (`rssi != 0 && rssi > -128`) stronger first,
  out-of-range (0 / <= -128) last, equal keeps provider order.
- Fake seed order after scan (not connected): `Home` (saved, -52), `Cabin`
  (saved, rssi 0 out-of-range), `Attic` (-67), `Guest` (-79), `Studio` (-86):
  top 3 = Home y143, Cabin y207, Attic y271. Pre-scan saved rssi0 order is
  Home, Cabin (stable). Round-10 out-of-range sub rules preserved
  (`Saved, not in range` / `Not in range`, 0 bars from `wifi_bars_for`).
- Bluetooth fake scan initial: Nova Buds row0, Harbour Speaker row1, Kite Phone
  row2 grey, Work Laptop row3 grey (scroll row1). Connected Harbour -> Harbour
  row0, Nova row1, Kite row2. Paired/disconnected Nova + connected Harbour ->
  Harbour row0, Nova row1 `Paired`, Kite row2.

## 3. Fixed 3-row list viewport + inner scroll (Bluetooth / Wi-Fi)

- List card fixed `card_white` 4,139 352x200; visible rows y=143/207/271
  (height 64, 3 visible); list hit zone x8..351 y143..334. Row separators only
  between visible present rows (y206 / y270).
- `SState` additions: `list_top`, `list_drag_candidate`, `list_drag_active`,
  `list_moved`, `list_y0`, `list_top0`.
- Inner scroll only when `n > 3` (placeholder counts as 1): finger starts in
  list card, vertical drag (`dragging && !horiz`) claims finger (`halo_finger_claim(&st)`);
  integer row top =
  `clamp(start_top + lround((y0 - y) / 64), 0, n - 3)`; rows snap, no momentum;
  drag release never taps (`owner` + `list_moved`). A simple 3 px indicator at
  x349..351 (y143..334 proportional thumb) is drawn only when `n > 3`.
- Visible row i maps to actual list row `top + i`; pressed-row encoding kept:
  0 switch, `10 + actual` list row, BT `5` Sound Quality, Wi-Fi `5` AirPlay / `6`
  DLNA. Long-press forget maps through `top + dh`; detail arrow zone unchanged.
- `list_top` clamped every update/draw and reset to 0 on enter, radio off,
  successful list connect/pair/disconnect, and keyboard close. Whole-page
  scroll removed on these list pages (`max_scroll = 0`).
- Fixed bottom geometry:
  - Bluetooth: Sound Quality card 4,342 352x72 (row y346, title baseline 373,
    sub 396), footer `Visible as HiBy R3 Pro` baseline 434.
  - Wi-Fi: AirPlay/DLNA card 4,342 352x136 (rows y346/410 as above).
  - Empty/scanning placeholders stay at row y143 (Searching non-sub baseline
    182; No devices/networks title 170 / sub 193); bottom cards stay fixed.
  - Devices/Networks heads stay baseline 132; busy signs unchanged (BT 84,115;
    Wi-Fi 92,115).

```text
Bluetooth (radio on)                Wi-Fi (radio on)
0..31 bar                            0..31 bar
switch card     40..103              switch card     40..103
"Devices"       132                  "Networks"      132
list card       139..338             list card       139..338
 rows            143 / 207 / 271      rows            143 / 207 / 271
Sound Quality   342..413              AirPlay/DLNA    342..477
 footer          434                   rows            346 / 410
```

## 4. Sound rows 8..11 + Listening Sliders page

- `sound_bottom()` remains 857 and card groups stay y40/243/446/521: first
  screen layout unchanged (rows 0..7).
- Rows 8..11 are real settings (data agent ids, observed):
  | row | label | setting | sub |
  |---|---|---|---|
  | 8 | Stereo Width | `HUI_SET_WIDTH` slider 0..200 step1 def100 `%` | `100%` |
  | 9 | Listening Sliders | `HUI_SET_TONE_ON` toggle def0 | `Off` / `On` |
  | 10 | Speed | `HUI_SET_SPEED` slider 50..200 step1 def100 `%` | `100%` |
  | 11 | Fade on Skip | `HUI_SET_FADE_MS` slider 0..3000 step100 def0 | `Off` at 0 else `N ms` |
  All normal `UI2_TS_ROW` / arrow, no hard-coded grey `Unavailable` rows.
- Taps: row8/10/11 open generic slider page: `UI2_SCR_SETTINGS` mode
  `SM_SLIDER = 18`, `launch.arg = setting id`, title label. Row9 opens
  `SM_TONE = 19` page title `Listening Sliders`.
- Generic slider page (`refresh_slider`/`draw_slider_page` existing layout):
  explicit heads Stereo Width / Speed / Fade on Skip; value shown right x344
  max140: new sliders use generic `ui2_format_slider_value` (`100%`, `200%`;
  tones plain signed int), fade uses `fade_value_text` (`Off` at 0 else `N ms`,
  bypasses data unit leading space `" ms"` to avoid double space). Slider drag
  uses existing step/min/max clamp and live apply; back returns Sound.
- Tone page (`refresh_tone`/`draw_tone_page`/`update_tone_page`): one 11-row
  card at y40, scroll max 280 (`tone_bottom = 760`); row0 y40 switch
  `Listening Sliders` (`HUI_SET_TONE_ON` toggle), rows1..10 y104+64*i labels
  Temperature, Deep Bass, Bass, Thickness, Vocal, Female, Sibilance Low,
  Sibilance High, Impulse, Air with numeric subs and arrow. Tapping row0
  toggles `HUI_SET_TONE_ON`; rows1..10 push `SM_SLIDER` with
  `HUI_SET_TONE_0..9` and label title.
- New test-state aliases in `ui2_group_settings_test_state`:
  `sound_bottom` / `sound_end` / `settings_sound_bottom` (Sound scrolled max
  377; rows 7..11 at y144/208/272/336/400); `stereo_width` / `sound_width` /
  `width`; `speed` / `sound_speed`; `fade_on_skip` / `fade_ms` / `sound_fade`;
  `listening_sliders` / `tone` / `tone_page`; `tone_slider` /
  `tone_temperature`. Existing state names preserved.

## 5. Verification

- **Strict single-file host compile** (`c++ -std=gnu++17 -O2 -g -pthread
  -DHALO_BOARD_HIBY -DHALO_R3PRO -Wall -Wextra -Wpedantic -Wno-unknown-pragmas
  -Wno-ignored-pragmas -c ui2_screens_settings.cpp`): **verified** rc=0,
  **0 warnings** from the file (temp object 560,024 B).
- **Strict single-file mips compile** (`zig c++ -target
  mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static` same warning flags):
  **verified** rc=0, **0 warnings** from the file (temp object 711,288 B).
- **Local build.sh compile-only** (`HIBY_BUILD_DIR=<temp> app/halo/port/build.sh
  host --compile-only`, and separately `mips --compile-only`): **verified**
  29 sources rc=0 each; only pre-existing vendor `HALO_INLINE` macro warning.
- **Temp host harness** (`<temp>/r12-settings-harness`, linked current host
  objects + fake data + host display; deterministic clock): **verified 259
  checks, 0 fails**. Covered:
  - Sound: first-screen rows unchanged; `sound_bottom` rows 8..11 black normal
    titles and correct subs; no dead grey rows; Stereo Width slider drag
    changes setting + header; Speed drag -> `200%`; Fade drag -> `N ms` (step
    100) and row sub updates; Listening Sliders page toggle/10 rows/scroll to
    Air/tone slider drag + back; actual drag-scroll on Sound taps new row;
  - Wi-Fi: pre-scan saved order/out-of-range; scan results sorted Home/Cabin/
    Attic top3 with Cabin out-of-range row1 0 bars; fixed AirPlay/DLNA card
    visible; inner drag scroll1 -> Cabin/Attic/Guest, scroll max -> Attic/
    Guest/Studio, drag release does not connect/open keyboard, row tap after
    scroll connects Cabin and resets top; long-press forget at scrolled row;
    empty placeholder + fixed card; keyboard state; disabled wifi page;
  - AirPlay/DLNA: default Off; toggle on via tap when Wi-Fi on idle ->
    `Needs Wi-Fi`; connect Home -> `Ready as R3PRO`; fake live AirPlay playing
    -> `Playing`; DLNA playing -> `Playing` (AirPlay back ready); paused ->
    ready; off -> `Off`, service stops; damage/idle clean;
  - Bluetooth: initial sorted rows/fixed SQ/footer; inner scroll clamp and drag
    release no connect; row tap after scroll connects Harbour and sorts it top;
    paired tier ordering/sub; audio=0 left tap no-op and arrow detail; detail
    Sound Quality; scanning placeholder/fixed bottom card;
  - Full-redraw damage parity (`pause/redraw` diff 0) and idle clean
    (no dirty frames) for `sound_bottom`, `stereo_width`, `speed_200`,
    `fade_set`, `tone_page`, `tone_temp_slider`, `wifi_pre`, `wifi_results_fixed`,
    `wifi_scrolled`, `wifi_airplay_needs_wifi`, `wifi_airplay_ready`,
    `wifi_airplay_playing`, `bt_results_fixed`.
- Hosttest contract with exact geometry/scroll formula/aliases/tap changes sent
  to `ui2-r12-hosttest` via trochia (#938, #939).
- **Not run:** full hosttest (hosttest owner updating old AirPlay grey taps /
  Wi-Fi row y / BT row3 / Sound disabled row expectations), `HIBY_CORE=1`
  hosttest, full mips link, smoke run, device/adb/on-device timing/real
  AirPlay/DLNA receivers. Data/app files (`halo_ui_data*`, `ui2_app*`) are
  concurrent agents' work observed in the tree, not edited here.
