# ui3-r14-library — blue row fade after coming back (round 14 team B, item 3)

Role `ui3-r14-library` (subagent), ROUND 14 / UI3 round 1 item 3, starting from
HEAD `60a1ebf` (working tree also had concurrent team B edits from other agents).
Files written by this role (only these):

- `app/halo/port/ui/ui2_screens_library.cpp`
- `app/halo/port/reports/ui3-r14-library.md` (this report)

No edits to `ui2_app.*`, `ui2_screens_misc.cpp`, `ui2_widgets.*`, `ui2_screens.h`,
`ui2_screens_settings.cpp`, `halo_ui_data*`, hosttest, core, vendor, docs, assets
or `build.sh`. No commit/push, no device/adb/USB, no Apple art/fonts/screenshots,
no GPL/LGPL, no private data. `measured` = ran in this session; `observed` = read
in source/spec; `not run` = not exercised.

## Spec and behaviour

Sources: UI3-SPEC 7.3 item 1, UI3-SPEC section 8, NANO7-SPEC 9.4, UI2-SPEC 8,
`docs/design/ui3/r-gaps.md` section 5, `reports/ui2-r11-audit.md` item 4.

A row tapped to open a child library page or Now Playing now returns with the
blue row highlight fading out:

- **Words/row content at once**: while fading the row is drawn with normal
  `sel = false` content (`UI2_TS_ROW` black title, `UI2_TS_SUB` grey second line,
  normal arrow/icon/playing mark). Only the background calls
  `ui2_row_selected(y, fade, strip)` (full blue at `fade = 1.0` down to white
  at 0); after the fade the normal white row is drawn again.
- **Curve/time**: 300 ms, quad out. `fade = 1 - quad_out(u) = (1 - u)^2`,
  `u = clamp(elapsed_ms / 300, 0, 1)`, with `elapsed_ms = halo_ms() -
  ret_start_ms`. The first fade tick stores `fade = 1.0`; each later update
  recomputes from `halo_ms()` (no draw-time `halo_ms`, no `dt` drift). It stops
  completely at `elapsed_ms >= 300`.
- **Only real navigation pushes are recorded**: row taps in `library_update_impl`
  that actually push a child/NP (`nav && ui2_nav_top() != &page`, `v >= 0`), plus
  row-menu actions that push (`Go to Album`, playlist/other Play/Shuffle -> Now
  Playing). Plain taps, playing/queue actions, row-menu open/close or any
  non-navigating action record nothing. Album page header Play/Shuffle pushes
  Now Playing but selects no row, so no row fade exists there.
- **Starts only on top**: a recorded push is `ret_pending` while the child is on
  top or a slide is running. It starts only in this page's update when
  `ui2_nav_top() == &page && !app.push_wait && trans_mode == NONE`. Hidden
  pages are not updated, so the fade never advances under a child.
- **Cancelled push wait**: `ret_shown` is set only when the child really became
  visible (`group_library_tick` observes the child resting on top, a started
  `PUSH` slide, or the push-wait tick that resolves via ready rows / 80 ms
  deadline). A pop during push wait closes the child without `ret_shown`; the
  parent update clears the pending record with no fade and no dirty damage, so
  the restored parent is pixel-identical to before the tap and idle-clean.
- **Finger stops it**: any finger down (`f.down || f.pressed`) at the top of
  `library_update_impl` clears the fade/pending state. An active fade dirties
  one final frame so the row returns to normal white immediately; it never
  restarts. If a finger is still down when the parent returns, no fade starts.
- **Damage/idle**: `ui2_app_dirty` is called only while the fade is active and
  only when the computed fade changes (first frame, changed ms, final clear);
  unchanged ms frames skip damage. After the final clear there is no dirty
  state and idle frames are clean (0 bands, 0 dirty frames, 0 presents).
- **Row cache**: `RowPic`/`row_cached` is bypassed while the fading row is
  drawn (`!sel && fade > 0` in `draw_standard_row_kept` and the album-page row
  loop), so neither the cached normal row nor the cached pressed row can be
  shown stale during the fade. Normal non-fade frames keep the existing cache
  and keys (`look` bits + `content_no`, `aux_ready/aux_count` for All Songs).
  After fade end the normal cache path is used; final pixels equal the
  pre-push base page.
- **Coverage of row layouts**: Music Menu (including row 0 local playing and
  external live source), standard list rows (Artists/Albums/Album Artists/Songs/
  Favourites/Genres/Folders/Playlists/Search Results), virtual rows (All Songs,
  Shuffle), and Album page song rows. Row menu sheet itself is unchanged.

State added to `LibPriv` (fits the existing `priv[1024]` `static_assert`):
`menu_v`, `ret_row`, `ret_start_ms`, `ret_fade`, `ret_pending`, `ret_shown`,
`ret_active`; helpers `kRowFadeMs = 300u`, `ret_reset`, `ret_record_nav`,
`row_fade_for`. `lib_leave` resets the fade state. `ui2_group_library_tick`
(formerly empty) calls `library_pending_mark(app)` to set `ret_shown` for
pending library pages on the stack.

Hidden test hook (read-only, declared only in the `.cpp`; no header edited):

```c
extern "C" int ui2_group_library_test_selected_fade(float *fade);
```

Returns the fading row's virtual index `v` of the top library page, or `-1`
when no fade is active; `*fade` receives `1.0 .. 0.0`.

## Hosttest contract (also sent on trochia)

- Tap a navigating row -> child opens. No fade on the child.
- `ui2_nav_pop(true)` runs the existing 18-frame 300 ms pop slide; the fade
  starts on the **first normal parent tick after** the transition is `NONE` and
  depth is back at the parent. Frame 0 of the fade has `fade = 1.0` (full blue
  row, text already black/grey, sub grey); thereafter
  `fade = (1 - elapsed_ms/300)^2` measured from the `halo_ms()` of that first
  tick, ending when `elapsed_ms >= 300` (about 18 active frames at the host's
  16.667 ms frame step; `getter == -1` after that).
- At 60 Hz host frames the fade values are approximately 1.000, 0.892, 0.790,
  0.694, 0.604, 0.522, 0.446, 0.378, 0.316, 0.262, 0.213, 0.171, 0.134, 0.101,
  0.074, 0.051, 0.031, 0.016, then 0 / idle (depends on the 16/17 ms `halo_ms`
  step; use the formula / hook, not a hard-coded frame table).
- While fading: `blue_count` over the 360 x 64 row band is high at frame 0
  (> 5000 on the fake white row), falls to 0 by the end, row pixels change
  frame to frame; title black ink is present at frame 0 (no white title/sub
  text), and pixels outside that row are unchanged from the pre-push page.
- Finger down anywhere (including the bar/title area) stops the fade in that
  frame: hook returns `-1`, the row is back to normal white/black/grey
  (diff 0 versus base for that row), no fade restarts after lift, idle clean.
- Plain non-navigating tap (e.g. Music Menu row 0 with no track/live, or a
  row-menu `Play Next`) does not navigate and leaves no fade/pixel change.
- Push wait with delayed rows: during the wait the parent keeps its pressed
  blue row (existing r11 behaviour), hook is `-1`; after child settles and pop,
  the fade starts at 1.0 for that row. Delay > 80 ms deadline path also fades
  after pop.
- Pop while push wait is pending: parent is restored immediately with no fade,
  pixels equal to before the tap, idle clean for 30+ frames, hook `-1`.
- Back/reopen restarts the fade at full 1.0 (no stale value/cache).
- Rows: Music Menu row (incl. live AirPlay row 0 and local playing row 0),
  Songs row -> Now Playing, Album page song row -> Now Playing, Albums row ->
  Album page, Playlists row-menu Play -> Now Playing all fade; after fade the
  row/page equals the normal state and 8+ idle frames show 0 bands/dirty/presents.
- Transition-off mode (`ui2_app_test_set_transitions(0)`): push/pop instant,
  fade still runs once parent is on top and finishes idle-clean.
- Instrumentation: `extern "C" int ui2_group_library_test_selected_fade(float *fade)`
  is available in `ui2_screens_library.cpp` (declare it in hosttest if useful);
  pixel-only checks also work.

## Verification (measured on this Mac host build, not the player)

- **Strict host compile** (`c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic`,
  `-DHALO_BOARD_HIBY -DHALO_R3PRO`, syntax-only): rc=0, **0 warnings**.
- **Strict mips compile** (`zig c++ -target mipsel-linux-musleabihf -mcpu=
  mips32r2+nomadd4 -static`, same flags, one object): rc=0, **0 warnings**
  (333,964 B object).
- **Local compile-only builds**: `app/halo/port/build.sh host --compile-only`
  30 sources rc=0; `mips --compile-only` 30 sources rc=0 (30 after the concurrent
  `ui2_soft.cpp` landed; 29 earlier in the same session); only the pre-existing
  vendor `HALO_INLINE` macro note. `git diff --check` clean for the owned file.
- **Temporary host harness** outside the repo (host port objects + fake data +
  staged Halo host display, 60 Hz deterministic clock): **365 checks, 0 fails**
  (`RESULT checks=365 fails=0`). Covered:
  - 300 ms curve: frame 0 = 1.0, every active frame matches
    `(1 - elapsed/300)^2` within 2e-4, 18 active frames, ends at `elapsed >= 300`,
    hook `-1`; blue band > 5000 at frame 0 and ~0 at end; row pixels change
    every active frame; pixels outside the row equal base.
  - Text black at once: fade-0 title dark ink 99 px vs normal base 49 px (blue
    background makes antialiased dark edges count higher), 0 px with luma >= 190
    in the title band and 0 in the sub band (white selected text absent); sub
    stays normal grey `UI2_TS_SUB`.
  - Paused full-redraw parity mid-fade: `pause` + `redraw` + frame equals the
    incremental frame (diff 0), fade still completes, final page equals base,
    idle clean.
  - Finger down mid-fade (bar/title touch): hook `-1` same frame, row region
    diff 0 vs base, blue 0, no restart after lift, 12 idle frames clean.
  - Non-navigating tap (Music Menu row 0 with no track/live): no navigation, no
    fade, page unchanged, idle clean.
  - Push wait (delay 5): parent blue during wait (existing r11 contract), hook
    `-1`, no fade on child; after pop fade row = tapped row at 1.0 then ends
    page == base, idle clean. Delay 8 deadline path fades after pop.
  - Cancelled push wait by pop (delay 20): parent restored pixel-identical to
    base, no fade now or after 30 frames, 10 idle frames 0 bands/dirty/presents.
  - Back/reopen twice: both starts are 1.0, first fade frame changes cached row,
    final page == base both times, idle clean.
  - Transitions-off push/pop: fade starts on parent return, ends page == base,
    idle clean.
  - Row-menu no-navigation action (`Play Next`): no fade, idle clean. Row-menu
    `Playlist Play` -> Now Playing: fade starts at row 0, row restores to the
    normal Playlists row, idle clean.
  - Songs row -> Now Playing fade (row 4, title black at frame 0, final row not
    blue, post-fade paused/full redraw diff 0, idle clean); Album page song row
    -> NP fade (row 0 at y=188, final idle clean); Albums row 1 -> Album page
    fade, final page == base, idle clean.
  - Music Menu row 0 local playing (`music_menu_playing`) -> NP -> fade row 0,
    title black frame 0, final page == base, idle clean; AirPlay live row 0
    (Midnight Stream / Guest DJ) -> NP -> fade row 0, final page == live base,
    idle clean (live cleared afterwards).
  - Regression states all render nonblank, no active fade, and 8 idle frames
    clean (0 bands/dirty/presents): `music_menu`, `music_menu_playing`,
    `artists`, `albums`, `album_artists`, `songs`, `songs_index`, `genres`,
    `folders`, `playlists`, `playlist_songs`, `playlist_edit`,
    `playlist_edit_delete`, `playlist_add`, `favourites`, `recent`, `search`,
    `search_results`, `search_typed`, `row_menu`, `album_page`,
    `album_page_scrolled`, `library_loading_rows`, `library_loading`,
    `large_albums`, `large_library`, `empty_library_songs`.
  - Loading rows vs loading text distinction, index-strip region pixels, covers/
    thumbnails and pressed-row blue during push wait all remain present.

## Gaps / notes

- **Not run**: full hosttest suite (hosttest agent owns and updates checks),
  full repo `halo-hosttest` on Hyperion, `HIBY_CORE=1` hosttest, full mips
  link, device/adb/touch/panel timing. All numbers above are host harness /
  compiler in this session; the player was not touched.
- The fade bypasses `RowPic` while active (audit-allowed "bypass cache while
  fading"), so each active frame redraws the one fading row through the existing
  row draw path; per-frame cost on the player is not measured here (spec estimate
  1.5 ms for one row). Non-fade frames keep the row cache.
- The read-only test hook is declared only in `ui2_screens_library.cpp`; no
  shared header was edited (ownership). Hosttest can declare the extern in its
  own file or verify by tap/back/frame pixel measurements.
- Album page header Play/Shuffle buttons push Now Playing without a selected
  row, so there is no row highlight/fade to animate for those buttons. Row-menu
  pushes record the originating list row (`menu_v`) and fade it on return.
- Push-wait cancellation detection uses `ui2_group_library_tick` observation of
  the child/transition state (and the 80 ms deadline); the existing r11
  cancelled-wait pixel/idle checks pass unchanged in the temp harness.
