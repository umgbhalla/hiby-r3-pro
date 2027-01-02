# UI2 Now Playing + Queue module (round 8, screens 16/17)

Owner: `ui2-screens-now` (claude #711). Files written (only these):

- `app/halo/port/ui/ui2_screens_now.cpp` — strong module for screens 16 `Queue` and 17 `Now Playing` (normal, controls overlay, lyrics, no-cover, in-page queue, output sheet) plus the Queue row menu and edit toolbar.
- `app/halo/port/reports/ui2-now.md` — this report.

No edits were made to `ui2_app.*`, `ui2_screens.h`, `ui2_screens_home.cpp`, `ui2_widgets.*`, `ui2_fonts.*`, `ui2_art2.*`, `ui2_draw.*`, `ui2_demo.*`, other screen modules, `halo_music_ui.*`, `halo_ui_data*`, vendor Halo, assets/ui2, docs/ui2, hosttest, build.sh or app/core. No git commit/push, no device/adb. Labels: **measured** = ran in a temporary host harness on this Mac; **observed** = read in source; **proposed/not run** = not tested on the player.

## 1. Entry points (observed in source, measured host compile/link)

```cpp
const Ui2ScreenOps *ui2_group_nowplaying_ops(int screen); // 16 and 17
void ui2_group_nowplaying_tick(Ui2App &app, float dt);
int  ui2_group_nowplaying_test_state(Ui2App &app, const char *name);
```

Implemented strong, overriding the weak stubs in `ui2_app.cpp`. `now_state` uses `page.priv` directly (`alignas(16)`, zeroed by the app on enter) because `ui2_priv<T>` has a byte-array alignment static_assert that rejects structs containing floats/int64. State is ~400 B.

## 2. Now Playing (screen 17)

- **Cover**: whole 312 x 312 at **(24, 76)** per UI2-SPEC v2 `now_playing`. Module keeps an exact 312 x 312 RGB565 cache (`g_np_px`, 194,688 B): it asks `ui2_cover_get(app, art, 312)` first (future `pl_art` 312), then 240, then 360, and builds the 312 buffer once per song (native 312 copy; nearest-neighbour once for the 240/360 fallback). Nothing is live-scaled while drawing or moving. Missing/NULL cover (or `now_playing_no_cover`, `art == 0`, art unavailable) draws the shipped default record `cover_312` packed picture; Queue rows use `cover_64`. A second 312 buffer (`g_np_dark_px`, 194,688 B) holds the x0.62 dark cover for lyrics, built once when lyrics opens (or once per song change if lyrics is already open). Tile/cover changes are picked up from late `HUI_EV_ART` events; pending 240 px requests are not duplicated every frame.
- **Background/title/control panels**: drawn procedurally with `ui2_gradient_v`/`ui2_fill_alpha` from the average colour of the cached cover (dark tinted gradient + 16 % lit title panel y32..75, 1 px top line, dark/light lines at y388/389, lit control panel). No live blur and no premade `np_back` asset exists in the packed set. Title `UI2_TS_NP_TITLE` baseline 52 centre max 328, subtitle `UI2_TS_NP_SUB` baseline 70 centre max 328 (`artist – album`), both faded/clipped at 328. No-track/loading shows `Loading...` / `Nothing playing`.
- **Transport**: `sym_previous`, `sym_play`/`sym_pause` (live from `pb.state`), `sym_next` at (32/152/272, 385), 56 x 56. Touch columns 0/120/240, y 374..435 (spec's 388..436 plus the prompt's y374 top; volume owns y436..479). Press feedback circle; tap prev -> `ui2_do_prev` (fake/core `hui_prev` restarts when >3 s), play/pause -> `ui2_do_toggle_play`/`hui_play`, next -> `ui2_do_next`. Hold prev/next >= 500 ms enters rewind/fast-forward: seeks at 4x real time (100 ms seek steps) until release; release suppresses the tap action.
- **Volume line**: y436..479. Draws `sym_speaker_0` (8,442), `sym_speaker_3` (320,442), `ui2_slider_volume()` at 48,452 (track_dark/fill_white/knob), max-volume capped through `ui2_max_volume_frac`. Press anywhere on the line claims the finger and starts `Ui2SliderDrag` from the current fraction: **no jump**; drag delta / 234 px. Calls `ui2_do_set_volume(app, pct, false)` (no external panel on Now Playing). Tap with no movement does nothing. `volume_fixed` shows `Fixed volume` (dim speakers, no slider). Right speaker tap opens `output_sheet`; drag starting on the speaker still turns volume.
- **Controls overlay**: cover tap opens; `controls_anim` fades over 130 ms (8 frames) to 1; auto-hides after 5 s without a touch; cover tap below the overlay (and uncovered overlay area) fades out. Dark glass over y76..199 + top highlight + light foot line + `bar_shadow` at y200. Contents:
  - `1 of N` (`UI2_TS_NP_TIME` centre 180,96),
  - elapsed right at 58,128 and remaining (`-M:SS`) left at 302,128, equal-width digits,
  - scrubber at `ui2_slider_scrub()` (66,117 228x12, knob_small, fill; track_dark/fill), alpha-faded with the overlay,
  - 40 x 40 icons y152: `sym_repeat`/`sym_repeat_on`/`sym_repeat_one_on`, `sym_shuffle`/`_on`, `sym_heart`/`_on`, `sym_lyrics`/`_on`, `sym_list`; touch rows 72 x 52 at x0/72/144/216/288, y148..199.
  - Actions: repeat cycles off/all/one (`ui2_do_cycle_repeat`), shuffle (`ui2_do_toggle_shuffle`), heart (`ui2_do_toggle_favorite`), lyrics (opens lyrics mode and starts `ui2_lyrics_start`), queue (pushes screen 16 Queue with app's 300 ms slide-in transition; controls close so back returns to plain cover).
- **Scrubber**: press claims the finger in y102..147 and starts from the current position (no jump). Drag delta / 228 px of duration; moving the finger >40 px down switches to finer steps (0.25x, anchored to the coarse value, no jump on switch). Displays target elapsed/remaining; on release seeks once via `ui2_do_seek`. A click without movement does not seek. Updates `app.test_scrubbing`, `test_scrub_ms`, `test_progress_x` (knob centre from `ui2_slider_geom(ui2_slider_scrub(), frac).center_x`, 66..294).
- **Lyrics mode**: dark cover (`g_np_dark_px`), 7 visible lines `UI2_TS_LYRIC` / current `UI2_TS_LYRIC_ON`, baselines 113 + 42*i, centre 180 max 328, current line kept as the third visible line (`first = cur-2`), 42 px / 250 ms quad-out line-change slide (`lyrics_anim_px`), vertical drag scroll (clamped ±260 px), tap cover returns to controls, tap outer transport/volume still works. Uses `ui2_lyrics_start/capture/current_line`; handles loading / wait-track (includes delayed track-info wait -> restart), no lyrics (`No lyrics for this track` / `This track has no lyrics`), unavailable (`Lyrics unavailable`), and `UI2_NP_MODE_LYRICS_UNAVAILABLE` forcing unavailable when the track actually has lyrics. Track changes restart lyrics.
- **Output sheet** (`output_sheet`, opened by speaker sign/tap):
  - Draws darkened page top/title and slides the 388 px sheet up from y92 with 270 ms quad-out (closes in 200 ms / 12 frames). Header gradient `4A4D52→26282B` y92..135, title `Play On`, 5 `sheet_row` rows at 136..415 (Headphones, Balanced 2.5 mm, Line Out, USB DAC, Bluetooth device/Night Drive), `check_blue` at 322,y+16, footer `2C2E31→0E0F10` 416..479 with `btn_black` Cancel 16,424 328x48. Unavailable outputs are `row_off`/non-actionable; selected is `row_blue`; Headphones always selectable (current fake port). Selecting a different available output shows `busy_0..11` (83 ms/frame) for 600 ms, then closes and pushes toast `Output: <name>` (no `hui_set_port` exists in `halo_ui_data.h`; port switching is engine-side and not faked). Cancel or tap above closes; back gesture blocked while open. No live page veil (dedicated darkened backdrop).
- **No cover**: default record `cover_312`, title/sub from the track, `sym_play` when paused; `now_playing_no_cover` state also pauses to match the v2 mock. No-cover force persists across the queued track event until the page leaves.

## 3. Queue (screen 16) and in-page Queue mode

- **Layout**: dark bar is app-owned (time centred). Header y32..75: same title panel gradient, `Queue` baseline 52 `np_title` centre max 348, `N songs, M min` (floor minutes, sum of queue row durations computed once per queue change) baseline 70 `np_sub` centre max 348. `row_dark` charcoal rows 64 px from y76; 64 x 64 raw cached cover at x0 (or packed `cover_64` default record), row line `0B0C0D` at y+63 x0..63, title baseline y+27 x76 (`row_dark`, max 192 with playing mark else 216), artist baseline y+50 x76 (`sub_dark`, max 216), duration right x348 baseline y+39 (`dur_dark` equal-width, max 48), `mark_playing_dark` at 272,y+20 for `pb.index`. Visible rows clipped under the opaque header and to the band; raw cover copy is band-clipped. `bar_shadow` y76. Empty: `Queue is empty` / `Play a song to fill the queue`; loading (force or `pb.state == LOADING` with 0 rows): `Loading...` / `Preparing queue`.
- **Scrolling**: uses `page.list` + `halo_list_update` (single content item, rows*64, top y76/84), so drag 1:1, fling, rubber, list hooks (`ui2_app_test_list_scroll/fling_v/flinging/owned`) work. Queue row hits map through `roundf(list.scroll)`. Late covers use `HUI_EV_ART` damage and refresh on the next draw.
- **Tap row**: `ui2_do_queue_jump`; on screen 16 stays on Queue (playing mark moves); in in-page mode (`UI2_NP_MODE_QUEUE`, legacy `now_playing_queue`/`queue_panel`) jumps and returns to the Now Playing cover (old panel behaviour). Back from screen 16 pops to the Now Playing cover (screen 16 pushed from controls slides in from the right under the fixed dark bar through the app's kept-page transition).
- **Hold 0.5 s row menu**: darkens page once, gradient header y36..79 with row title, 6 `sheet_row` rows y80..415 (Play Next, Add to Queue, Add to Playlist, Favourite, Go to Album, Song Info), footer gradient + `btn_black` Cancel y424; row hit 56 px, cancel 416..479, tap above closes. Actions: Play Next (`hui_enqueue` NEXT + toast `Playing next`), Add to Queue (`hui_enqueue` LAST + toast `Added to queue`), Favourite (`ui2_do_toggle_favorite`), Go to Album (pushes `UI2_SCR_ALBUM_PAGE` with album id/title), Add to Playlist shows `Choose a playlist` (playlist picker is another module), Song Info closes.
- **Pull down**: vertical drag past the top >20 px opens the 52 px toolbar at y32..84 (`strip_tool`): `tool_slate` Clear x8..107 and `tool_blue` Edit x252..351, labels baseline 64; rows shift to y84. Pull state also available as `queue_pull` (toolbar non-edit); `queue_edit` opens in edit mode Clear/Done.
- **Edit mode** (Done ends edit mode and closes toolbar): charcoal rows with `sign_minus` x10, title/sub x54, `sign_grip` x320. Tap minus arms Delete button (`tool_red` 264, row_y+76 88x40, touch 256..359 / row_y+64..127); tap Delete calls `hui_queue_remove(row)`. Grip vertical drag moves by 64 px rows and calls `hui_queue_move(from,to)` on release. Clear calls `hui_queue_clear`; playback/queue summary refreshed through `ui2_refresh_playback`.

## 4. Test states handled (all return 0)

`now_playing`, `now_playing_playing`, `now_playing_paused`, `now_playing_no_cover`/`now_playing_nocover`/`np_no_cover`,
`now_playing_controls`/`now_playing_strip`/`now_playing_sheet`/`now_playing_overlay`/`sheet`/`now_playing_cover_tap`/`cover_tap`,
`now_playing_lyrics`/`lyrics`/`lyrics_ready`, `now_playing_lyrics_unavailable`/`lyrics_unavailable`/`lyrics_no_lyrics`/`no_lyrics`,
`now_playing_lyrics_loading`/`lyrics_loading`, `now_playing_queue`/`queue_panel`, `now_playing_queue_toolbar`,
`now_playing_night`, `now_playing_bright`, `now_playing_loading`/`np_loading`, `now_playing_no_track`,
`now_playing_volume`, `output_sheet`/`now_playing_output_sheet`/`np_output_sheet`,
`queue`, `queue_empty`, `queue_loading`/`queue_loading_late`, `queue_edit`/`queue_toolbar`/`queue_pull`,
`queue_late_cover`/`queue_no_cover`. Unknown names (including `volume`, owned earlier by the app shell) return -1.

Hidden motion hooks kept updated: `ui2_app_test_sheet_amount` (controls fade or output slide amount; set on enter for state tests too), `test_scrubbing`/`test_scrub_ms`/`test_progress_x`, `test_volume_frac`/`test_volume_x`/`test_volume_dragging`; cleared on leave.

## 5. Verification (temporary host harness; measured)

Built host object/links with the staged Halo vendor tree; no repo test files were added.

- Strict host compile: `c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO -Wno-unknown-pragmas` -> **rc=0, 0 warnings**, object 42,008 B.
- Strict MIPS compile: `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static` with same flags -> **rc=0, 0 warnings**, object 205,868 B.
- Full host build via `app/halo/port/build.sh host` with `HIBY_BUILD_DIR` in temp: **rc=0**, compiled 29 sources, linked `halo_host` (old flat UI still present and linked).
- Temporary host harness linked against all port objects + host display + real `halo_hiby_frame_at` / touch injection (outside repo):
  - **73/73 checks**: all 19 state names rc=0 and non-blank, controls/output sheet state hooks = 1 after settle, cover rect 97,344 non-black pixels, transport play/pause/next/prev (prev restarts at 5 s), volume drag delta and no-jump tap, controls open/hide via cover tap, repeat/shuffle actions, scrub delta seek and tap no-jump, lyrics tap -> controls -> queue icon push screen 16 -> back returns to Now Playing, output sheet open/cancel/unavailable row stays/selected row closes, no-cover differs from real cover (155,455 px), hold next fast forwards (1000->2024 ms), queue minus+delete removes a row (56->55), queue clear empties (0), queue long-press row menu Add to Queue works (56->57).
  - **39/39 extra checks**: full-redraw equality on 10 states (0 differing pixels), 30-frame idle clean (0 bands) on paused Now Playing, no-cover, controls, output sheet, lyrics, lyrics unavailable, queue, queue empty, queue edit, in-page queue; volume max cap stops at 40 when max=40; drag starting on speaker turns volume without opening sheet; speaker tap opens sheet; art unavailable -> restore (155,094 px difference) + full-redraw equality; delayed-art settle; delayed-lyrics settle + full-redraw equality.
- Not run: device/adb, full MIPS static link of the whole app (`build.sh mips`) — only our file's strict MIPS object compile was run; on-device timing/draw cost; old hosttest was not edited (still targets the old flat UI).

## 6. Limits / next steps

- `np_back`/`np_overlay`/`np_dark` are not shipped as pictures; the module reproduces them with gradients/alpha panels and the cached 312 cover (no blurred-cover background). The prompt allowed gradient/shadow helpers. If the owner later generates exact per-song pictures, this module can swap them in behind the same cache.
- Static module RAM adds 2 x 312 x 312 x 2 B = 389,376 B (cover + dark lyrics cover); with the app-core 1,819,392 B that is 2,208,768 B (2.106 MiB), under the 2.5 MiB description, but the app's own `static_assert` does not include these arrays.
- Output switching has no `hui_set_port` in `halo_ui_data.h`; the output sheet is UI-side only: available rows are chosen by ports/plugs/caps, selection shows the 12-frame busy strip for 600 ms then closes with a toast. Engine stop/switch/set-volume/play must be wired when the data API exposes it.
- Queue playlist-add and Song Info actions are placeholders (toast/close) because those pages belong to other modules; play next/add/favourite/remove/move/clear/jump work through `hui_*`.
- In-page Queue mode (`UI2_NP_MODE_QUEUE`) uses the app push transition only when opened as screen 16; the legacy in-page mode itself has no separate slide animation. It does support scroll, tap-jump-to-cover and edit/menu.
- Title scrolling (wait 2 s, slide at 40 px/s) from SPEC section 2 is not animated; long titles fade/ellipsis to 328 px. Lyrics slide (42 px / 10 frames quad-out) is implemented.
