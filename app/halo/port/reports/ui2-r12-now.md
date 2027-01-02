# ui2-r12-now — ROUND 12: external source Now Playing, long-title marquee, queue menu Add to Playlist + Song Info

Owner: `ui2-r12-now` (subagent, round 12). Base HEAD `76111de` + concurrent
round-12 tree. Files written (only these):

- `app/halo/port/ui/ui2_screens_now.cpp`
- `app/halo/port/reports/ui2-r12-now.md` — this report.

No edits to `ui2_app.*`, `halo_ui_data*`, other screen modules, widgets/draw,
hosttest, core, vendor, `build.sh`, assets/docs. No commit/push, no device/adb.
No Apple art/fonts/screenshots, no GPL/LGPL, no real network names/passwords.
Labels: **measured** = ran on this host; **observed** = read in source;
**not run** = not tested on the player.

## 1. External source Now Playing (AirPlay / DLNA / USB DAC)

Reads only `Ui2App::live` / `Ui2App::pb` snapshots (no draw-time `hui_*`
calls). Active when `app.live.kind != HUI_LIVE_NONE` or
`app.pb.live != HUI_LIVE_NONE`.

- **Layout / cover**: same `now_playing_no_cover` layout. `ensure_np_cover`
  takes the default-record/default-panel path while live (`no_cover_forced ||
  live`), even with no local track; no library cover is shown. Measured: live
  cover+backdrop region x24..336 y76..387 equals `now_playing_no_cover` with
  **0 differing pixels** for AirPlay, DLNA and USB DAC. When the source ends,
  `ensure_np_cover` returns to the local track cover (measured >20,000 changed
  pixels vs no-cover) or normal no-track clearing.
- **Title panel**: main line = source name from `hui_live_source_name`:
  `AirPlay`, `DLNA`, `USB DAC`. Second line priority: `artist – title`, title
  only, artist only, `format`, then `Playing` / `Paused`. No "Nothing playing"
  while live. Example fixtures: AirPlay `Guest DJ – Midnight Stream`; DLNA
  `Harbour Lights – Night Ferry`; USB DAC (no title/artist) -> its format
  `FLAC 24 bit, 96 kHz`; empty metadata + playing -> `Playing`, paused ->
  `Paused`.
- **Transport**: fixed spec icon positions x32/152/272 y385 nav/play/next and
  fixed hit zones x0..119/120..239/240..359, y374..435; only buttons allowed
  by `can_prev` / `can_pause` / `can_next` are drawn and hit-tested. With only
  `can_pause` the play/pause icon is already centred (x152, centre 180);
  hidden zones do nothing. Release guards re-check caps before calling
  `ui2_do_prev` / `ui2_do_toggle_play` / `ui2_do_next`. Hold-seek runs only
  when `can_seek` and duration > 0 and position >= 0; an unsupported long
  press suppresses the tap without seeking. Measured: AirPlay (pause only)
  prev/play/next ink 0/595/0 vs no-cover reference 548/631/550; hidden prev
  and next taps leave the queue index unchanged; USB same hidden prev/next;
  caps=0 all transport boxes 0 ink. Measured caps=0 transport L/C/R all <20.
- **Controls overlay** (tap cover, unchanged fade/timeout/auto-hide):
  - Top line (centre 180, baseline 96): live `format` if provided, else
    `Playing` / `Paused`.
  - Time line baseline 128: elapsed shown when position >= 0 (or while
    scrubbing); remaining shown only when position >= 0 and duration > 0.
    Unknown times draw nothing.
  - Scrubber y117: drawn/hit-testable only when `can_seek` and duration > 0;
    scrubbing cancels if caps/duration disappear. Measured: DLNA controls
    icon-row bright ink **0**, top/time-left/time-right ink **641/110/155**,
    scrubber-centre ink **293**, scrubber press sets `test_scrubbing=1`;
    AirPlay (no duration/can_seek=0) scrubber-centre bright ink **0** and
    press leaves `test_scrubbing=0`.
  - 5-icon row y152..191 (repeat/shuffle/heart/lyrics/queue) is not drawn or
    hit-tested for live; tapping it changes nothing (measured repeat/shuffle
    unchanged).
  - Volume row, speaker tap/output sheet unchanged and work for live.
- **Test states** (all return 0):
  `now_playing_live` / `np_live` / `now_playing_external` (uses current fake
  live snapshot without overwriting it), `now_playing_airplay` / `np_airplay`,
  `now_playing_dlna` / `np_dlna`, `now_playing_usb_dac` / `now_playing_usb` /
  `np_usb_dac`, `now_playing_airplay_controls` / `np_airplay_controls`,
  `now_playing_dlna_controls` / `np_dlna_controls`,
  `now_playing_usb_dac_controls` / `np_usb_dac_controls`,
  `now_playing_live_long` / `np_live_long_subtitle` (long live sub fixture).
  AirPlay fixture: playing, `can_pause=1`, others 0, title `Midnight Stream`,
  artist `Guest DJ`, format `ALAC 16 bit, 44 kHz`, pos 65000, dur -1.
  DLNA fixture: all caps 1, `Night Ferry` / `Harbour Lights`,
  `FLAC 24 bit, 96 kHz`, pos 72000, dur 210000. USB fixture: playing,
  `can_pause=1`, others 0, no title/artist, format `FLAC 24 bit, 96 kHz`,
  pos/dur -1. **Hosttest note**: fake live persists until
  `hui_fake_clear_live()`; clear it plus `ui2_refresh_playback(ui2_app())`
  after live state entries.

## 2. Long-title marquee (UI2-SPEC section 2)

- Independent title (bold20, baseline 52) and subtitle (reg17, baseline 70)
  marquee state in `NowState` (`Marquee`: active, t, whole-px offset, dist,
  measured width, text hash). Width measured in update with
  `ui2_text_style_width`; text fits -> existing centered `ui2_text_fade` path
  unchanged, no timer/state/dirty frames.
- Overflow threshold: width > **336** px (the strip width). Overflow draws in
  the strip **x12..347** (clip via temporary `hb.x0/x1`, restored), whole-
  pixel left edge `12 - offset`, baseline unchanged. Slide distance =
  `width - 336`, so offset 0 shows the start and offset `dist` ends at x347.
- Timeline: hold 2.0 s at offset 0 -> slide left at 40 px/s (whole-pixel
  offset `floor((t-2.0)*40)`) -> hold 2.0 s at offset `dist` -> jump back to
  offset 0; cycle = `4 + dist/40` s. Timer/offset freeze while
  `halo_finger.down`; resumes from the same phase on release. Dirty only when
  active/overflow state or whole-pixel offset changes; jump back dirties once.
  Short text stays idle-clean (measured 200 idle frames, 0 dirty, pixels
  identical).
- Measured with fake default long title `The Longest Drive Home Through the
  Rain at Midnight` (width **529**, dist **193**, slide ~289 frames at 60 Hz):
  first slide change ~2 s after enter, full cycle return to initial marquee
  frame, no pixel changes outside the title strip (x12..347, y32..75), hold
  after jump 100 frames 0 dirty; long live subtitle moves while source title
  region stays static; long->short on same open page resets to idle clean
  (160 frames 0 dirty) and shows ink; paused local long title animates.
- **Hosttest note**: state `now_playing_long_title` / `np_long_title` plays
  the fake long-title song paused; its first 2 s are idle clean, then the
  slide dirties until jump (~8.8 s cycle), so mark it live for long idle runs.
  All other existing NP states use short text and stay static idle-clean.

## 3. Queue menu: Add to Playlist chooser + Song Info facts page

### Add to Playlist (in-menu chooser)

- Queue row menu option 2 opens a chooser inside the same modal sheet
  (`menu_pl_open`). Header `Add to Playlist`; opens
  `hui_list_open` kind `HUI_LIB_PLAYLISTS`, parent kind songs, sort name; waits
  `hui_list_ready`/`HUI_EV_LIST` (cached in update/event, max 6 names, no data
  calls in draw). Rows use `sheet_row` at y80 + 56*i (up to 6), y80..415,
  footer Cancel y424..471 (touch y416..479), header/outside closes. Placeholder
  row 0 shows `Loading...` before ready and `No Playlists` when ready with 0
  rows (grey, non-actionable). Selecting a playlist calls
  `hui_playlist_add(pid, HUI_LIB_SONGS, menu_song_id)` where `menu_song_id` is
  the long-pressed queue row's `row.id`, shows toast `Added to playlist`,
  closes the menu and frees the list handle. Cancel/outside closes and closes
  the list handle; page leave also closes it. Existing options Play Next / Add
  to Queue / Favourite / Go to Album unchanged.
- Measured: chooser pid 5003 playlist song count 5 -> 6, added song id equals
  queue row 0 id, toast text correct, page remains Queue, menu closed after
  toast expiry (pixels match queue baseline <500); Cancel adds 0 and returns
  to baseline; header/outside closes; empty playlists shows `No Playlists`
  row ink and row tap closes without add; delayed list (5 frames) visibly
  changes Loading -> names.
- **Test states**: `queue_menu` / `queue_row_menu` (row 0 menu open),
  `queue_menu_playlist` / `queue_add_to_playlist` / `queue_chooser` (chooser
  open for row 0). Measurement for row 0 chooser selection y108, Cancel y448.

### Song Info facts view

- Implemented as a pushed view inside this module using the existing
  `UI2_SCR_QUEUE` id with `launch.mode = 5` (no new screen id, no app/screens.h
  change). Opens from queue menu option 5 for the selected row's song, and is
  reachable from screen 16 Queue and in-page queue. `hui_get_track` is read
  once in enter/update into a module snapshot/layout (no data calls in draw).
- Layout: dark charcoal page; fixed header y32..75 (`Song Info` at 180,52 and
  song title at 180,70), bar shadow y76..81; scrollable facts viewport
  y84..423; fixed footer gradient y424..479 with `btn_black` `Close` at
  16,432 328x48 (touch y424..479). Facts rendered in bold20 white values with
  reg17 grey labels, wrapped to max width 328 (no ellipsis), all in full:
  `Title`, `Artist`, `Album`, `Album Artist`, `Genre`, `Composer`, `Year`,
  `Track`, `Disc`, `Duration` (m:ss or h:mm:ss), `Format` (e.g.
  `FLAC 24 bit, 96 kHz`, `16 bit`/`kHz` from file bits/rate), `Bitrate`
  (`NNN kbps`), `File Size` (`ui2_fmt_bytes`), `Path`. Missing values show
  `—`. Content height computes `max_scroll = max(0, content_h - 340)`.
- Touch: vertical drag anywhere y76..423 claims finger and moves content 1:1
  whole pixels clamped [0, max_scroll]; no fling; Close button arm shows
  pressed state and pops on tap; top-bar back and back swipe pop to the Queue
  page (normal pushed page). Header/footer repaint over content each band so
  scroll never bleeds into them.
- Measured: `queue_song_info` renders body ink, drag up changes >500 px,
  header (y32..82) and footer (y424..479) stay pixel-identical while scrolling,
  bottom clamps (further drag 0 diff) with bottom ink present; Close returns
  to exact Queue baseline; `song_info` state then bar back (30,20) returns to
  Queue depth 1/exact baseline; queue menu option 5 (y388) opens the facts
  view.
- **Test states**: `queue_song_info` / `song_info`.

## 4. Verification (host; no device/adb)

- **Strict host compile** (`c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic
  -Wno-unknown-pragmas -Wno-ignored-pragmas -DHALO_BOARD_HIBY -DHALO_R3PRO`,
  staged Halo/shim): **rc=0, 0 warnings**, object 89,080 B.
- **Strict MIPS compile** (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static`, same flags): **rc=0, 0 warnings**, object
  349,660 B.
- **Local `app/halo/port/build.sh host --compile-only`**: 29 sources rc=0
  (only pre-existing vendor `HALO_INLINE` warning).
- **Temp host harness** (outside repo, linked against real port/UI2/fake
  provider, deterministic host clock): **122 checks, 0 fails**:
  - live: default-record region pixel-equal to `now_playing_no_cover` for all
    three sources; title/sub ink; AirPlay transport 0/595/0 vs ref
    548/631/550; hidden prev/next taps leave queue index; DLNA icons 0 ink,
    top/time ink, scrubber ink 293, scrubber press/drag/release; AirPlay
    no-scrubber and can_seek=0 press no-op; caps=0 empty metadata shows
    Playing/Paused with zero transport/icon ink; live end restores local cover
    (>20,000 px diff) and live-end-with-no-track title region equals
    `now_playing_no_track` (0 px); static live idle 30 frames 0 dirty/pixels
    same.
  - marquee: short title 200 idle frames 0 dirty; width 529/dist 193; slide
    starts ~2 s, changes only in title strip, returns to initial frame, hold
    after jump 100 frames 0 dirty; finger-down 60 frames 0 pixel change;
    long live subtitle moves while source title static; long->short resets to
    0 dirty on same page; full-redraw parity 0.
  - queue menu: chooser add exact playlist/song/toast/close, Cancel no add,
    outside close, empty playlists/Loading placeholder, delayed answer,
    song info open/scroll/header-footer fixed/bottom clamp/Close/bar back,
    menu option 5, full-redraw parity 0 for live/controls/chooser/info/scrolled
    info/long title.
- **Existing local hosttest** (unmodified current tree, temp build): frames
  54,799, checks 8,759, 15 fails — all in concurrently changed settings/data
  areas (Sound rows, BT/WiFi row sort/viewport, AirPlay/DLNA settings statuses
  and keyboard taps), none in Now Playing/Queue. Existing NP/Queue checks
  (including queue hold menu Add to Queue/Cancel, NP controls/lyrics/cover
  flows, idle/damage) passed.
- **Not run**: device/adb; HIBY_CORE=1 link/run; full MIPS static app link
  (only strict MIPS object + host compile-only); on-device timing/marquee draw
  cost (model/observed only); real core live source transport; hosttest new
  assertions (owned by hosttest agent; contract sent via trochia).

## 5. Gaps / notes

- Live transport/seek calls rely on the core honoring `can_*`; the fake
  transport hooks do not mutate the live snapshot, so harness verified hit
  zones/guards and that hidden caps are not called (queue index unchanged),
  not real AirPlay/DLNA/USB transport.
- Chooser back gesture is blocked (as with the existing queue menu); Cancel,
  header/outside tap close the chooser/menu and free its list handle; top-bar
  back leaves the page and `now_leave` frees the handle. Song Info supports
  top-bar back, back swipe and the Close button.
- Marquee starts left-aligned in the strip (offset 0 at x12) only when width
  exceeds 336 px; width 329..336 keeps the existing centered fade. Draw cost
  was not timed on the player (<2 ms is the spec model only).
- Library row-menu Song Info (toast) was not changed; outside this task's
  files.
