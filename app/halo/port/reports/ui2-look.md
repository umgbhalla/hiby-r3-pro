# UI2 look compare — all screens vs mockups (round 8, claude #711)

Owner: `ui2-look-compare` (subagent). Date: 2027-01-02. Base commit:
`154f37d` ("UI2 live: switch to new nano 7 look"). During this task other roles
made concurrent uncommitted edits in the shared working tree (`hiby_display.c`,
`tools/ui2_pack2.py`, one Home redraw hunk in `ui2_app.cpp`, `ui2_art2.*`,
`ui2_draw.*`, `ui2_screens_home.cpp`); they were not made by me and none changed
the cited code lines/findings below (re-checked). Files written by this role:

- `app/halo/port/reports/ui2-look.md` — this report.
- `app/halo/port/reports/ui2-screens/` — new directory: 38 compressed catalogue
  screen PNGs, 110 compressed key state/internal PNGs, 4 labeled contact sheets
  (152 files, 5,480,794 bytes = 5.23 MiB; `du` 5.5M).

No edits to UI/app/modules/widgets/art/fonts/hosttest/core/build.sh/assets-ui2/
docs-ui2, no commit/push, no device/adb/emulator/audio. No Apple pictures, fonts
or crops were copied into the repo; all saved pictures are our own UI2 host
renders from the round-8 hosttest output. The mockups I compared against are our
own generated art in the scratch `uiwf/mock/` directory (never copied into the
repo; `compare.png` was not used or copied).

Labels: **measured** = computed from the round-8 hosttest PNGs and/or pixels
read from source rendered on this host; **observed** = read in source;
**not run** = not exercised on the player. Host-only: no panel timing or touch.

## 1. Inputs and method

- Renders: `/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-hosttest-r8/out/`
  (38 `screen_*.png`, 145 `state_*.png`, extras; all 360x480 RGB8; hosttest
  report `reports/halo-hosttest.md` round 8, 5120 checks / 0 fails).
- Mockups: `/private/tmp/claude-501/s/856056528683/scratchpad/claude/uiwf/mock/*.png`
  (`home_1/2`, `home_pressed`, `home_swipe_half`, `music_menu`, `artists`,
  `albums`, `album_page`, `songs`, `songs_index`, `playlist_edit`,
  `now_playing`, `now_playing_controls`, `now_playing_no_cover`, `lyrics`,
  `queue`, `output_sheet`, `volume`, `toast`, `row_menu`,
  `dialog_switch_off`, `settings`, `sound`, `choice_page`, `slider_page`,
  `info_page`, `battery_low`, `equalizer`, `equalizer_drag`, `usb_mode`,
  `bluetooth`, `wifi`, `search`, `charging`, `battery_empty`, `empty_library`,
  `empty_scanning`, `empty_no_card`, `lock_screen`).
- Spec/source read: `docs/design/ui2/UI2-SPEC.md` v2,
  `reports/ui2-switch.md`, `reports/halo-hosttest.md` R8,
  `reports/ui2-app-core.md`, `ui2-library.md`, `ui2-now.md`, `ui2-settings.md`,
  `ui2-misc.md`, `ui2-widgets.md`, and the relevant UI source lines cited below.
- Metrics (measured with Pillow/numpy on 360x480 RGB images, per-channel):
  `mad` = mean absolute channel difference (0..255, lower is better);
  `<=8%` = percentage of pixels whose largest channel difference is <= 8;
  `>48%` = percentage of pixels with a large difference (> 48 in any channel,
  i.e. visibly wrong/missing content or colour); `bbox` = bounding box of
  large-diff (>48) pixels `[x0,y0,x1,y1]`. A ±2 px shift search was also run;
  no screen was explained by a 1-2 px global offset (best shifts were within
  noise of the unshifted score).
- Visual inspection: side-by-side render | mock | red/yellow diff sheets and
  1x/2x/3x crops of every pair, plus contact sheets of all 38 screens and all
  state renders (the hosttest out directory has 145 state names; the full set
  was scanned in 9 grids and key ones inspected full-size).

### Expected differences (not bugs)

These inflate `mad`/`>48%` on otherwise matching screens and are expected:

- **Live/fake data**: clock (mock 9:41 vs host 5:30 / 5:30 AM), battery bucket
  (mock full vs host unknown/`_0` outline), Bluetooth/play status signs, song/
  album/artist/playlist names, fake cover art vs mock cover art, counts/lengths,
  current settings values, scan counts, diagnostics values, fake lyrics text.
- **Fake provider caps = 0**: Bluetooth, Wi-Fi, USB Mode and their sub-states
  render their disabled card/rows ("unavailable on this hardware" / "USB modes
  unavailable") where the mock shows the hardware-enabled page. Per the
  settings report these enabled branches were never exercised in host renders.
- **Mock pressed/playing demo state**: `music_menu` mock shows the Albums row
  pressed and a playing track; `now_playing` mock shows playing/paused demo
  values; `songs` mock shows a playing mark; `home_*` mock uses demo time/signs.
- **Intentional SPEC v2 deviations**: output sheet says "Balanced 2.5 mm"
  (mock says 4.4 mm); no back sign/extra signs per bar flags; etc.
- **Documented module limits** (still real visual gaps, listed in section 4):
  `np_back`/`np_overlay`/`np_dark`/`cover_shadow` are not shipped as art, so
  Now Playing/Queue/Lyrics/Lock use procedural gradients/darkened cover and
  `wall_graphite` instead of blurred-cover pictures. Layout matches; look is
  visually far from those mockups.

## 2. Screen-to-mockup mapping and per-screen verdicts (38 catalogue screens)

Verdicts: **match** = layout/colour match with only expected data/raster diff;
**minor expected diff** = matches the spec/template, differences are fake data/
caps/mock demo state/template row-count variants; **needs-fix** = real visible
bug/mismatch (section 4).

Screens with no direct mockup (compared to the nearest template and checked not
to be placeholders): 06 Genres (artists without covers, text x16), 07 Folders /
08 Folder / 09 Folder Songs (songs rows, folder icon + text x60), 10 Playlists
(songs rows + description, pull-down toolbar), 11 Playlist Songs (songs rows,
no strip), 12 Favourites / 13 Recently Played (songs rows), 25 Gapless / 27
Shuffle / 28 Repeat (spec says no page of its own; the catalogue keeps
standalone switch/choice pages built from the same card/swatch templates),
23 Balance / 24 Max Volume (slider template), 34 Storage / 35 Library Rescan /
36 About / 37 Diagnostics (facts/info template).

| # | Screen (render) | Mockup / reference | mad | <=8% | >48% | bbox>48 | Verdict | Notes (measured/observed) |
|---:|---|---|---:|---:|---:|---|---|---|
| 00 | Home | `home_1.png` | 2.64 | 96.88 | 1.62 | 63,8,342,450 | match | Icon boxes 96.0–97.6% within 8 (only alpha/edge rasterisation); clock/battery/status only. |
| 01 | Music Menu | `music_menu.png` | 20.99 | 83.88 | 15.50 | 0,8,359,454 | minor expected diff | Layout/rows/icons match; mock has pressed Albums row (13.3% of screen) and demo track; host fake has no track so Now Playing row is greyed "Nothing playing". |
| 02 | Artists | `artists.png` | 29.60 | 73.81 | 23.34 | 0,8,349,479 | minor expected diff | Template exact; fake covers/names + no playing mark vs mock demo. |
| 03 | Albums | `albums.png` | 25.28 | 75.51 | 21.89 | 0,8,349,479 | minor expected diff | All Songs + rows exact; fake count (56 vs 412), covers, playing mark. |
| 04 | Album Artists | `artists.png` | 29.92 | 73.61 | 23.51 | 0,8,349,479 | minor expected diff | Same artists template, title "Album Artists". |
| 05 | Songs | `songs.png` | 10.91 | 92.23 | 6.34 | 16,8,341,468 | minor expected diff | Shuffle row + 64 px rows + strip exact; fake song text and no playing mark. |
| 06 | Genres | no mock (artists w/o covers) | — | — | — | — | match (template) | Text rows x16, "N songs"; real content, not placeholder. |
| 07 | Folders | no mock (songs/folder rows) | — | — | — | — | match (template) | `list_folders` 12,+14, text x60; real rows. |
| 08 | Folder | no mock (folder template) | — | — | — | — | match (template) | Same template; folders + song rows. |
| 09 | Folder Songs | no mock (songs no strip) | — | — | — | — | match (template) | 2-line song rows at x16; real rows. |
| 10 | Playlists | no mock (songs template) | — | — | — | — | match (template) | Title + description line; real playlists. |
| 11 | Playlist Songs | `songs.png` (template) | 13.92 | 90.07 | 8.02 | 16,8,349,468 | minor expected diff | No Shuffle row by design (Add/Edit via pull-down); fake data; no direct mock. |
| 12 | Favourites | `songs.png` (template) | 11.63 | 91.44 | 6.82 | 16,8,349,468 | minor expected diff | Shuffle + rows, no strip; fake data. |
| 13 | Recently Played | `songs.png` (template) | 15.32 | 89.35 | 8.90 | 16,8,349,468 | minor expected diff | No Shuffle row; newest-first data; mock differences from content/row offset. |
| 14 | Search | `search.png` | 12.91 | 82.24 | 8.06 | 0,8,359,457 | **needs-fix (minor)** | Layout/field/Cancel/keys match; keyboard letters lowercase vs mock/spec uppercase (section 4.5); typed state has no live result rows (known modal-keyboard gap); empty query is expected for catalogue state. |
| 15 | Search Results | `search.png` (keyboard-hidden variant) | 38.28 | 57.12 | 28.80 | 0,8,359,479 | minor expected diff | Spec variant: keyboard hidden, title "Search Results", field keeps Cancel; rows y84 match search template; fake results; whole-image mad dominated by absent mock keyboard. |
| 16 | Queue | `queue.png` | 27.68 | 66.11 | 24.09 | 0,8,359,479 | **needs-fix (known art gap)** | Rows/covers/columns/mark/durations match; header background is procedural gradient vs mock's blurred-cover title panel (header region mad 41.9, 1.7% <=8); fake covers/text. |
| 17 | Now Playing | `now_playing.png` | 57.50 | 8.79 | 63.95 | 0,8,359,472 | **needs-fix (known art gap; visually far)** | Cover 312 at 24,76, title/sub baselines 52/70, transport 32/152/272 y385, volume line all match; background/title panel is dark gradient instead of blurred cover `np_back`, cover is fake art vs mock art. Bar 92.8% <=8; cover/background drive mad. |
| 18 | Settings | `settings.png` | 5.59 | 94.96 | 3.73 | 20,8,341,472 | minor expected diff | 6 cards/positions match; fake caps show "Bluetooth unavailable"/"Wi-Fi unavailable" and fake library counts vs mock enabled rows. |
| 19 | Equalizer | `equalizer.png` | 7.90 | 92.05 | 5.38 | 14,8,344,448 | minor expected diff | Grid/bands/switches/buttons match; fake setting Off/0 dB vs mock On/Custom curve. |
| 20 | DSD Mode | `choice_page.png` (template) | 14.13 | 80.98 | 15.70 | 8,8,351,346 | minor expected diff | 3-row card adapts height; grey DoP/Native + foot note match rule; data label "Native DSD" vs spec table "Native" (minor). |
| 21 | Gain | `usb_mode.png` (confirm template) | 13.39 | 78.60 | 16.43 | 0,8,359,362 | match (template) | Cancel/Set strip, 2-row card, foot note fit and match confirm template; fake value Low. |
| 22 | Digital Filter | `choice_page.png` | 10.05 | 92.17 | 5.93 | 21,8,341,345 | **needs-fix** | Card/rows/note geometry match, but row labels are data strings "Fast filter Low latency" / "Fast filter Phase compensat..." / "Low filter ..." instead of spec/mock "Fast, low latency" etc.; 2 rows ellipsized. See 4.4. |
| 23 | Balance | `slider_page.png` (template) | 22.97 | 56.98 | 35.89 | 8,8,351,379 | match (template) | Head/value, card, L/R slider, hint match slider template (mock is Screen and Sleep with extra cards, so whole-image mad not meaningful); real controls. |
| 24 | Max Volume | `slider_page.png` (template) | 22.37 | 57.84 | 35.36 | 8,8,351,379 | match (template) | "Volume Limit" head/value 0..100, hint "Above 70% asks first."; matches slider template. |
| 25 | Gapless | `sound.png` (nearest rows) | 40.40 | 25.37 | 64.61 | 8,8,351,479 | minor expected diff | Spec says no page of its own (switch row in Sound); catalogue screen renders a valid 1-row switch card page, not placeholder; whole-image mad vs sound not meaningful. |
| 26 | Replay Gain | `choice_page.png` (template) | 13.48 | 81.42 | 15.36 | 8,8,351,346 | match (template) | Off/Track/Album rows, blue + check, 3-row card. |
| 27 | Shuffle | `sound.png` (nearest rows) | 39.61 | 25.64 | 64.08 | 8,8,351,479 | minor expected diff | Spec says sign in controls/no page; catalogue screen renders valid 1-row switch card page, not placeholder. |
| 28 | Repeat | `choice_page.png` (template) | 13.50 | 81.45 | 15.35 | 8,8,351,346 | minor expected diff | Spec says sign in controls/no page; catalogue screen renders Off/All/One choice page matching template. |
| 29 | USB Mode | `usb_mode.png` | 6.72 | 89.02 | 5.54 | 0,8,359,362 | minor expected diff | Strip/head/card/note geometry match; fake caps disable all rows + Set ("USB modes unavailable") vs mock enabled/Storage selected. |
| 30 | Bluetooth | `bluetooth.png` | 30.67 | 43.86 | 47.03 | 8,8,351,436 | minor expected diff | Disabled card is correct for caps=0; enabled layout (switch, Devices spinner, rows/arrows, Sound Quality) not exercised in host renders. |
| 31 | Wi-Fi | `wifi.png` | 34.52 | 32.19 | 57.33 | 8,8,351,473 | minor expected diff | Disabled card correct for caps=0; enabled networks/locks/bars/AirPlay/DLNA branch not exercised in host renders. |
| 32 | Sleep Timer | `choice_page.png` (template) | 21.07 | 69.54 | 26.57 | 8,8,351,423 | match (template) | 6 rows Off/15/30/45/60/90, card height adapts; fake selection Off. |
| 33 | Language | `choice_page.png` (template) | 26.64 | 58.71 | 36.60 | 8,8,351,479 | match (template) | 7 rows, scrollable; row spacing 64; selected English. |
| 34 | Storage | `info_page.png` (facts template) | 26.79 | 63.65 | 30.92 | 8,8,351,476 | match (template) | Memory card meter, Free/Music, USB disk Unsupported, Internal storage cards; real facts template, fake values. |
| 35 | Library Rescan | `info_page.png` (facts template) | 19.74 | 75.65 | 16.59 | 8,8,351,428 | match (template) | Automatic Scan, Start Scan, Progress/Folder, Scan Now/Eject Card, last-scan note; fake data. |
| 36 | About | `info_page.png` (facts template) | 37.88 | 53.07 | 40.60 | 8,8,351,479 | match (template) | Device/Firmware/UI/Core/DAC/Battery/Licences facts rows; fake provider values. |
| 37 | Diagnostics | `info_page.png` (facts template) | 37.80 | 49.51 | 42.63 | 8,8,351,479 | match (template) | Power/System/Screen groups, test rows; catalogue render shows many unavailable values (fake fixture not populated in that capture); state captures show values; template matches. |

## 3. Key internal / state screens vs mockups (measured)

| State render | Mockup / reference | mad | <=8% | >48% | Verdict | Notes |
|---|---|---:|---:|---:|---|---|
| `state_home_2.png` | `home_2.png` | 2.41 | 97.07 | 1.48 | match | Icons/labels/dots match; clock/battery only. |
| `state_home_pressed.png` | `home_pressed.png` | 2.64 | 96.36 | 1.57 | match | Music icon pressed bbox 47,36–154,143 differs from home_1 exactly as mock does. |
| `state_home_swipe_half.png` | `home_swipe_half.png` | 2.58 | 96.90 | 1.58 | match | Shifted columns exact. |
| `state_album_page.png` | `album_page.png` | 18.19 | 84.61 | 13.43 | minor expected diff | Head 71.57% <=8 (fake cover/title); rows y188+ 93.0% <=8 (fake songs); Play/Shuffle/divider match. |
| `state_album_page_scrolled.png` | scroll variant | — | — | — | match (variant) | Header scrolled away cleanly; rows 2..8 under bar. |
| `state_playlist_edit.png` | `playlist_edit.png` | 10.77 | 91.47 | 6.57 | minor expected diff | Add/Done strip, minus/grip, Delete position y160 match; fake playlist/title. |
| `state_playlist_edit_delete.png` | `playlist_edit.png` | 10.77 | 91.47 | 6.57 | minor expected diff | Delete armed; same geometry. |
| `state_songs_index.png` | `songs_index.png` | 10.77 | 92.12 | 6.32 | minor expected diff | Tile "H" at 106,182 148x148 and baselines match; fake list data. |
| `state_now_playing_controls.png` | `now_playing_controls.png` | 45.69 | 10.34 | 50.99 | **needs-fix (known art gap)** | Overlay structure/icons/times/scrubber align; background/cover art gap dominates. |
| `state_now_playing_no_cover.png` | `now_playing_no_cover.png` | 7.20 | 74.69 | 2.61 | minor expected diff | Default vinyl record + transport/volume geometry match; fake title/sub/volume and dark gradient backdrop. |
| `state_now_playing_lyrics.png` | `lyrics.png` | 53.40 | 10.03 | 47.05 | **needs-fix (known art gap)** | 7 lines at 42 px pitch, current line white at 3rd visible line, fade at 328 max all match; `np_dark` is darkened cover (stripes visible) vs mock blurred cover; fake lyric text. |
| `state_output_sheet.png` | `output_sheet.png` | 7.54 | 78.93 | 6.41 | minor expected diff | Sheet body y92+ 94.24% <=8; "Balanced 2.5 mm" is the intentional SPEC v2 correction; Line Out grey vs mock black from fake port/plug data. |
| `state_volume.png` | `volume.png` | 21.03 | 78.07 | 19.41 | minor expected diff | Panel 82,142 196x196 region 92.77% <=8 (6.18 mad); background page fake data, level differs from mock 50%? (fake volume). |
| `state_toast_notice.png` | `toast.png` | 149.90 | 5.89 | 88.28 | minor expected diff | Whole-image mad is background page Home vs mock Songs; toast panel 80 high at y388–468 aligned, check/text centred; message differs ("Playlist exported"). |
| `state_toast_error.png` / `state_toast_long.png` | `toast.png` | — | — | — | match (variants) | Long toast widens to fit two lines (up to 344 face; stays on-screen); error shows standard toast + text. |
| `state_row_menu.png` | `row_menu.png` | 13.66 | 87.97 | 9.37 | **needs-fix** | Sheet body y36–480 94.25% <=8 (5.64 mad), but top bar y0–32 is bright: 126.16 mad, 0.94% <=8, 98.17% >48. See 4.3. |
| `state_settings_confirm_off.png` | `dialog_switch_off.png` | 68.11 | 26.77 | 71.35 | **needs-fix** | Dialog box itself aligns (box region 69.97% <=8); background is pure black (72.43% of pixels RGB 0) vs dimmed Settings in mock (1.19% pure black). Same for `settings_error_off`, `settings_confirm_restart`. See 4.1. |
| `state_battery_low.png` | `battery_low.png` | 66.07 | 25.36 | 69.21 | **needs-fix** | Box aligns; background pure black 75.06% vs mock dimmed Albums 1.49%. See 4.1. |
| `state_volume_limit_confirm.png` | local modal (not mock) | — | — | — | match (variant) | Settings-local Max Volume confirm dims its page correctly (0.2% pure black), box text/buttons fit. Contrasts with 4.1. |
| `state_charging.png` | `charging.png` | 2.26 | 97.09 | 1.51 | match | Disc, cut level, 78 %, labels match; clock/battery signs data only. |
| `state_battery_empty.png` | `battery_empty.png` | 2.15 | 97.32 | 1.35 | match | Text/glyph raster only. |
| `state_empty_library.png` | `empty_library.png` | 1.29 | 97.56 | 0.99 | match | Note/button geometry exact; clock/battery only. |
| `state_empty_scanning.png` | `empty_scanning.png` | 1.17 | 97.97 | 0.87 | match | Meter 150 px; "3 songs found" fake vs 1,240 mock. |
| `state_empty_no_card.png` | `empty_no_card.png` | 1.30 | 97.69 | 1.03 | match | Geometry exact. |
| `state_lock.png` | `lock_screen.png` | 55.60 | 0.89 | 67.13 | **needs-fix (known art gap)** | Clock 180,92; cover 240 at 60,128; texts 400/422/462 match; backdrop is `wall_graphite` grey vs blurred dark `np_dark`, cover is default record vs mock art; visually far. |
| `state_eq_drag.png` | `equalizer_drag.png` | 2.70 | 96.50 | 1.45 | match | Header "125 Hz +2.5 dB" + curve exact. |
| `state_choice_page.png` | `choice_page.png` | 10.05 | 92.17 | 5.93 | **needs-fix** | Same Digital Filter label mismatch as 4.4. |
| `state_slider_page.png` | `slider_page.png` | 4.48 | 95.70 | 2.95 | match | Brightness slider + rows match; fake timeout values. |
| `state_info_page.png` / `state_settings_library.png` | `info_page.png` | 3.93 | 95.16 | 3.29 | match | Meter/rows/buttons/note match; fake data. |
| `state_settings_sound.png` | `sound.png` | 3.66 | 96.57 | 2.35 | match (data) | Rows/cards/switch match; fake values incl. long data label on Digital Filter row. |
| `state_settings_screen.png` | `slider_page.png` | 5.36 | 94.36 | 3.91 | match (data) | Fake brightness/timeouts. |
| `state_search_keyboard.png` / `state_search_typed.png` | `search.png` | 12.91 / 12.54 | 82.24 / 82.53 | 8.06 / 7.80 | **needs-fix (minor)** | Keyboard lowercase vs mock uppercase; typed state has empty results area vs mock 3 result rows. |
| `state_eq_off/on/center/curve.png` | `equalizer.png` | 6.37–7.46 | 92.56–93.30 | 4.17–4.92 | minor expected diff / needs-fix (header) | `eq_curve`/`eq_on` show clipped pre-amp "Pre -10.0..." (4.6); others fit. |
| `state_eq_presets.png` | none | — | — | — | minor expected diff | Preset names/order Flat, Rock, Pop, Jazz, Classical, Dance, Bass, Treble, Vocal, Custom vs spec list (4.13). |
| Other states (row_menu_*, output_sheet, queue_*, playlist_*, settings_*, diagnostics_*, rescan_*, storage, language, sleep, about, disabled_*, bt/wifi/gain/balance/max_volume, delay_np_*, large_*, empty_* list states, library_loading, scanning) | no mock or template only | — | — | — | minor expected diff / match (template) | Visually inspected in state grids; no blank pages or placeholders; findings in section 4. |

## 4. Real UI bugs / mismatches (prioritized; for opencode/modules)

These are real visible issues in the current tree; no UI files were edited by this
role.

### 4.1 [HIGH] Confirm and battery-low dialogs draw a pure-black backdrop, not the dark page copy

- **Evidence (measured)**: `state_settings_confirm_off.png`,
  `state_settings_error_off.png`, `state_settings_confirm_restart.png`,
  `state_battery_low.png` are 72.4% / 72.4% / 72.4% / 75.1% RGB(0,0,0).
  The region above/below the dialog box is mad 89.6–94.4 vs mock, only ~2%
  within 8. Mock `dialog_switch_off.png`/`battery_low.png` show the Settings /
  Albums page darkened to 39.5 % (1.2–1.5% pure black). The dialog box itself
  aligns with the mock (box region 70–71% <=8; only glyph raster and corner
  differences; text/buttons at spec coordinates 22,141 316x200 / 22,150 316x184).
- **Cause (observed in source)**: `app/halo/port/ui/ui2_app.cpp:2485-2486`,
  `ensure_kept_dark()` renders the current page into `UI2_KEEP_B`
  (`render_kept_chrome(app, UI2_KEEP_B, *top, true)`) and then calls
  `ui2_dim_page_buf(g_keep[UI2_KEEP_DARK], ...)`. `UI2_KEEP_DARK` is never
  filled (still zero -> black). (Separately, `ui2_dim_page_buf` dims its own
  buffer in place and ignores nonzero x0/y0, already noted in hosttest R8.5.)
- **Fix**: render into `UI2_KEEP_DARK` directly, or copy B->DARK before dimming
  (or pass `g_keep[UI2_KEEP_B]` to `ui2_dim_page_buf`).
- Affects every app-level confirm (Switch Off/Restart/error) and battery-low
  dialog. Settings' local Max Volume confirm is unaffected (dims correctly).

### 4.2 [HIGH, known art gap; visually far] Now Playing / Controls / Lyrics / Lock / Queue header backdrops do not match mock art

- **Evidence (measured)**: `screen_17_Now_Playing.png` mad 57.50, 8.79% <=8,
  63.95% >48; `state_now_playing_controls.png` 45.69 / 10.34 / 50.99;
  `state_now_playing_lyrics.png` 53.40 / 10.03 / 47.05; `state_lock.png`
  55.60 / 0.89 / 67.13; Queue header y32–76 mad 41.92, 1.7% <=8.
  Layout is right: cover 312x312 at (24,76), titles baselines 52/70,
  transport (32/152/272, y385), volume line (48,452 264x12, knob 173,440),
  controls overlay y76–200 + icons y152, queue rows 64 px, lock clock 92,
  cover 240 at (60,128), texts 400/422/462 all match mock coordinates.
- **Why**: `np_back`, `np_overlay`, `np_dark`, `cover_shadow` are not in the
  shipped art set; modules draw procedural gradients/fills and a darkened cover
  (`ui2_screens_now.cpp` draw_np_background/draw_cover_frame/build_np_dark;
  `ui2_screens_misc.cpp` lock uses `wall_graphite` + `cover_312` crop). The mock
  blurs the cover per song (`song_art()`), giving a warm blurred title panel and
  dark lyrics backdrop; the render is a flat grey/green gradient and the stripes
  of the cover stay visible under lyrics.
- **Verdict**: honest "visually far from mockup" for Now Playing, controls,
  lyrics and lock; Queue rows/columns match. Needs the per-song blur/art
  pipeline or a spec update. (Also reported in `ui2-now.md` §6 and
  `ui2-misc.md` limits.)
- Related: long-title behaviour is fade/ellipsis, not the spec's wait-2 s /
  40 px/s single slide (`ui2-now.md` §6).

### 4.3 [MED] Row menu leaves the top bar bright instead of dimmed

- **Evidence (measured)**: `state_row_menu.png` top bar y0–32 region mad 126.16
  vs `row_menu.png`, 0.94% <=8, 98.17% >48. Pixel at (200,10): render
  RGB(222,227,231) = normal silver bar; mock RGB(90,89,90) = darkened bar.
  Sheet body y36–480 does match (mad 5.64, 94.25% <=8). Same for all
  `state_row_menu_*` variants (album/artist/folder/genre/playlist).
- **Cause (observed)**: library/now modules darken only the content band with
  `ui2_fill_alpha(0,0,359,479, black,153)` inside ops->draw (e.g.
  `ui2_screens_library.cpp:1583`, `ui2_screens_now.cpp` draw_queue_menu); the
  app draws the system bar afterwards live on top (`ui2_app.cpp` draw order),
  so y0–32 is untouched. Spec row_menu table requires the whole page copy
  (including bar) darkened before, not a live veil.
- **Fix**: app-level kept dark page for row menu, or dim the bar too; and use
  the 5-bit dark copy (spec 60 % -> 0.6 keep factor vs current 153/255 =
  40% black fill inside content).

### 4.4 [MED] Digital Filter choice rows use unspec labels and ellipsize

- **Evidence (measured + visual)**: `screen_22_Digital_Filter.png`,
  `state_choice_page.png`, `state_filter.png`: rows at x20 baselines
  79/143/207/271 show
  `Fast filter Low latency`,
  `Fast filter Phase compensat...`,
  `Low filter Low latency`,
  `Low filter Phase compensat...`
  Mock `choice_page.png` / UI2-SPEC v2 §10 shows
  `Fast, low latency`, `Fast, phase corrected`, `Slow, low latency`,
  `Slow, phase corrected`. Row-1 label area mad 19.50 (86.9% <=8); two rows
  lose text to ellipsis (max width 292).
- **Cause (observed)**: option strings come from `kOptFilter` in
  `app/halo/port/ui/halo_ui_data_fake.cpp:293-294` and
  `halo_ui_data_core.cpp:151-152`; `ui2_setting_value_text` and the choice page
  display `d->options[i]` verbatim. (Same strings appear on Sound row summary:
  "Low filter Low latency", which fits.)
- **Fix**: use the short SPEC v2 labels in the data layer or map them in the UI
  settings module (also makes Sound row match the mock's "Slow, low latency").
  Minor related label: DSD option 3 is "Native DSD" vs spec table "Native".

### 4.5 [MED-LOW] On-screen keyboard renders lowercase letters by default

- **Evidence (measured)**: `screen_14_Search.png`, `state_search_keyboard.png`,
  `state_search_typed.png`, `state_wifi_keyboard.png` show `q w e r t y ...`;
  mock `search.png` / SPEC table show uppercase `Q W E R T Y ...`. Keyboard
  region (0,276–360,480): mad 8.65, 84.0% <=8, 4.2% >48; diff is localized to
  the glyphs (keys/geometry match).
- **Cause (observed)**: `ui2_app.cpp:2202-2203` (draw_keyboard) converts labels
  to lower case when shift is off: `if (!g_kb.sym && !g_kb.shift && label[0]
  >= 'A' && label[0] <= 'Z') label[0] = label[0] - 'A' + 'a';`. Input
  semantics (lowercase typing with shift off) can stay; only the keycap labels
  should match the mock/spec (or make the spec/mock agree on lowercase).

### 4.6 [MED-LOW] Search with a typed query shows no result rows while keyboard is open (known gap); Search mock has live results

- **Evidence**: `state_search_typed.png` (and `screen_14_Search.png`) show the
  keyboard page with field "har" but an empty white area y84–276 (192 px),
  whereas `search.png` has 3 result rows ("Harbour Lights" x2, "Hard Rain")
  under the field while the keyboard is up. `state_search_results.png` (after
  Done, keyboard hidden) does show rows.
- **Cause (observed/documented)**: the app keyboard is modal and freezes page
  update, so per-keystroke results and drag-to-hide cannot run
  (`ui2-library.md` limits, `ui2-switch.md` §4, hosttest R8.5). Left as known
  functional/look gap; rows appear only after Done pushes Search Results.

### 4.7 [LOW] EQ pre-amp label clips to "Pre -10.0..." at lower pre-amp values

- **Evidence**: `state_eq_curve.png`, `state_eq_on.png` header card second line
  right shows `Pre -10.0...` (ellipsis) next to "Custom"; at -8.0 dB
  (`state_eq.png`) and -3.0 dB (`state_eq_center.png`) it fits. Mock/spec
  equalizer header has only "Custom" (no pre-amp text at all).
- **Cause (observed)**: `ui2_screens_settings.cpp:1980`
  `ui2_text_style(UI2_TS_SUB_DARK, pre, 264, 92, 2, 90)` — right-aligned max
  90 px; "Pre -10.0 dB" is slightly wider. Fix: widen/adjust position (space to
  the left of the switch exists to ~x150, or abbreviate), or drop the addition
  to match spec.

### 4.8 [LOW] Queue loading text overlaps visible queue rows

- **Evidence**: `state_queue_loading.png`: "Loading..." (baseline 236) and
  "Preparing queue" (baseline 264) are drawn centered over rows ("Amber Hour /
  Juniper Vale" collision; diff bbox 115,220–246,266).
- **Cause (observed)**: `ui2_screens_now.cpp:601-604` draws rows for
  `app.pb.count` and then always calls `draw_queue_empty(true)` when
  `st.force_loading || (count==0 && state==LOADING)`. With a non-zero stale
  count while loading, both paint. Fix: hide rows when loading, or show the
  loading text only when count==0.

### 4.9 [LOW] Now Playing "no track" keeps the previous cover art

- **Evidence**: `state_now_playing_no_track.png` shows "Nothing playing / Tap
  play to start" over the striped Aerial Lines cover (cover pixels identical to
  `state_now_playing_playing.png`, mad 0.0) instead of the default record or an
  empty cover.
- **Cause (observed)**: `ui2_screens_now.cpp:792` computes `with_cover` from
  `!no_cover_forced && g_np_show_cover && g_np_valid` without checking
  `app.has_track`; the cached cover from before clearing the queue stays
  visible. Fix: drop `with_cover`/clear cache when `!app.has_track`.

### 4.10 [LOW] Test-hook gaps / minor spec list differences (no player effect)

- `now_playing_lyrics_unavailable` state renders "No lyrics for this track /
  This track has no lyrics" instead of "Lyrics unavailable": `ui2_screens_now.cpp:1871-1876`
  sets `test_ensure_track_with_lyrics(app,false)` (has_lyrics=0), while
  `test_open_np` sets `lyrics_force_unavailable` only if `app.tr.has_lyrics != 0`
  (`:1654-1656`). The "Lyrics unavailable" branch is therefore not exercised by
  any rendered state.
- `now_playing_queue_toolbar` renders identical to `now_playing_queue`
  (inherited hosttest R8.5 finding; in-page toolbar arg ignored).
- EQ preset list order/names from the data layer (`Flat, Rock, Pop, Jazz,
  Classical, Dance, Bass, Treble, Vocal, Custom`, `halo_ui_data_fake.cpp:277`,
  `halo_ui_data_core.cpp:147`) differ from the SPEC v2 §10 list ("Custom, Pop,
  Blues, Classic, Jazz, Rock, Dance, Metal, Voice, Flat"). `state_eq_presets.png`
  shows the data list. Check whether spec text or core data should win.
- `state_playlist_export.png` toast "Playlist export unavailable in preview"
  is a preview/fake response (placeholder text, module uses `hui_playlist_export`).

## 5. Coverage / limits

- Host only: no device/adb/emulator/audio; panel timing, touch physics and
  real hardware services were not tested. All metrics are from round-8 hosttest
  renders on the committed tree.
- Fake provider reports `caps.bt = caps.wifi = caps.usb_* = 0`, so the
  hardware-enabled Bluetooth/Wi-Fi/USB pages, BT codec/device page, Wi-Fi
  network rows and password flow were not rendered in the state set beyond
  their disabled cards/notes. Their enabled look cannot be verified from these
  PNGs; source-only (observed) and flagged as unexercised.
- 145 state names exist in hosttest output; all were scanned in contact grids
  and the ones with mocks or visible issues were inspected full-size. The
  extras (`diag_*.png`, `empty_scanning_meter.png`, `toast_notice.png`,
  `state_ui2_demo_*`) were not added to the repo pictures (hidden old-look demo
  and duplicate captures).
- Data-driven differences (song/album names, covers, counts, time, battery
  bucket, settings values) are expected and are not counted as UI bugs; real
  bugs are section 4.

## 6. Saved pictures (`app/halo/port/reports/ui2-screens/`)

- **4 labeled contact sheets** (renders only, no mockups/Apple images):
  - `contact_1.png` — catalogue screens 00–12
  - `contact_2.png` — catalogue screens 13–25
  - `contact_3.png` — catalogue screens 26–37
  - `contact_4.png` — 25 key states/internal screens (Home 2/pressed/swipe,
    Album page, Playlist edit, Songs index, NP controls/no-cover/lyrics,
    Output sheet, Queue edit, Search keyboard/results, Volume, Toast, Row menu,
    Confirm off, Battery low, Charging, Battery empty, Empty library/scanning/
    no-card, Lock, EQ drag)
- **38 catalogue screen PNGs** (compressed, original hosttest names):
  `screen_00_Home.png` … `screen_37_Diagnostics.png`.
- **110 state/internal PNGs** (compressed): home_1/2/pressed/swipe_half,
  music_menu_playing, artists/albums/songs indexes, album_page(+scrolled),
  playlist/playlists edit/add/export/rename_menu, search keyboard/typed/
  results/no_results, empty library/scanning/no_card/list variants, loading/
  large lists/scanning, row_menu variants, now_playing playing/paused/no_cover/
  controls/lyrics/loading/unavailable/no_track/delay/queue/volume, queue
  empty/loading/edit/pull, output_sheet, volume, volume_limit_confirm, toast
  notice/error/long, battery_low, confirm/error/restart, charging, battery_empty,
  lock, settings sound/general/library/screen/end, eq drag/curve/off/presets,
  choice/slider/info pages, disabled dsd/usb/bt/wifi, bt scanning/codec, wifi
  scan/keyboard, gain/high, balance_left, max_volume, sleep_timer, language,
  storage, rescan running/idle, about, diagnostics(+lower/buttons-led-sd/
  led-active), player_off, screen_off.
- Size check: 152 files, 5,480,794 bytes = 5.23 MiB (`du -sh` 5.5M), under the
  8 MB target.

## 7. Verification

- Ran Pillow/numpy metric script over all 59 mock-paired renders (38 catalogue
  + 21 state pairs) plus region metrics; generated diff sheets and zooms in
  scratch outside the repo; visually inspected all 38 catalogue screens, all
  key states and all 145 state names in grids.
- Inspected `ui2_app.cpp`, `ui2_screens_now.cpp`, `ui2_screens_settings.cpp`,
  `ui2_screens_library.cpp`, `halo_ui_data_{fake,core}.cpp` only to confirm
  causes for section 4 (no edits).
- `git status --short`: my owned new paths are `app/halo/port/reports/ui2-screens/`
  and `app/halo/port/reports/ui2-look.md` (untracked). Also present but not mine:
  the concurrent working-tree edits listed in the header and pre-existing
  `dumps/2027-01-01-stock/parts/`. No commit/push; no UI/app/module/data edits by me.
