# ui3-r15-now — ROUND 2 Team B Now Playing / Queue items

Owner: ui3-r15-now (worktree `r15-round2-wt`, base bc08bba + round-15 cover
fix + new widget API). Files changed by me:

- `app/halo/port/ui/ui2_screens_now.cpp` (only source file)
- this report

`ui2_widgets.*`, art, data, library/settings, hosttest, app/core, docs and
vendor were not edited by me. No commit, push, device or adb. The round-15
64 px cover-placeholder code already present in the worktree before I started
is left untouched.

## 1. Output sheet as inset card (UI3 7.2)

Replaced the old full-width header + `sheet_row` rows + footer sheet in
`draw_output_sheet` with `ui2_inset_sheet_draw(Ui2InsetSheet)`:

- No header bar at all. Dynamic rows still come from `out_build_options` in the
  same order (Headphones always; Balanced 2.5 mm, Line Out, S/PDIF, USB DAC per
  jack bits; connected BT device name; else Bluetooth nav row that closes the
  sheet and pushes `UI2_SCR_BT`; no "Night Drive", no invented names).
- Card geometry is `ui2_inset_card_y(n)` = `404 - 52*n`, x21..338, one
  gradient card, row words centred x180 baseline row+33, black
  `check_black` at `300,row+12` on the output in use, `busy_<frame>` at
  `300,row+12` on the pending row while working (widget draws busy instead of
  tick), Cancel card x21 y416..467 with white "Cancel" baseline 448.
  Examples: 1 row top 352, 3 rows top 248, 6 rows top 92.
- Chosen row keeps black words + black tick (`grey=false`, `blue=false`,
  `tick=current`). Pressed row is passed as `pressed_row` (blue label while the
  finger is down). `cancel_pressed` is passed (the widget currently ignores it,
  see hook note).
- Backdrop unchanged from r14: neutral dark gradient/title fade over the page
  and `ui2_group_nowplaying_bar_dimmed` still returns 1 for output open/anim,
  so the app bar is dimmed by the same 60 % black fill. Bottom key panel stays
  dark behind the backdrop.
- `app.test_sheet_amount` / `out_working` / 5 s timeout / spinner dirty-only-
  working / immediate negative / event failure / done+PORT close+refresh /
  `out_reset_transient` idle clean are unchanged. `out_fail` still stores the
  reason for the toast (`ui2_toast_push`) and leaves the sheet open on the old
  tick with no pending tick/spinner. No 600 ms timer.
- `ui2_now_output_sheet_open(Ui2App &)` hook kept.
- Slide animation value `output_anim` and open/close/blocking timing kept;
  the card is drawn at final inset geometry once the sheet is open/closing
  (simplest fixed-card choice allowed by the task). `app.test_sheet_amount`
  still sweeps 0..1.

### Output sheet touches (`np_output_touch`)

Hit test uses `ui2_inset_hit` with `nrows = n` from `out_build_options`:

- x21..338, row i at `[top+52*i, top+52*i+52)` -> arm `i+1` -> action on tap
  release:
  - current row: close, reset transient, **no** `hui_output` call;
  - other row: `hui_output(port)`; negative return -> `out_fail`; accepted ->
    working with spinner + 5 s timeout; BT nav row closes and opens BT page.
- Cancel card x21..338, y416..467 (`UI2_INSET_HIT_CANCEL`) -> arm 20 -> closes
  on tap release even while working.
- Everything else (`UI2_INSET_HIT_OUTSIDE`: above card, gap y404..415, x
  outside 21..338, below Cancel) -> arm 21 -> closes on tap release, also
  while working.

## 2. Queue row menu / playlist chooser inset card (UI3 7.2)

`draw_queue_menu` and `queue_menu_touch` now drive the same `Ui2InsetSheet`
(shared by the Queue page and Now Playing's in-page queue mode through
`draw_queue_content` / `queue_update`).

- Backdrop unchanged: `ui2_fill_alpha(0,0,359,479,0x000000,153)` and the same
  `ui2_group_nowplaying_bar_dimmed` hook (returns 1 while `menu_row >= 0`).
- No full-width title/header bar, no `sheet_row`, no black footer button.
- Rows: head row 0 is the grey song name (`grey=true`, `st.menu_title` or
  "Song"; in the playlist chooser `st.menu_title` is "Add to Playlist"), then
  up to six action rows (Play Next, Add to Queue, Add to Playlist, Favourite,
  Go to Album, Song Info) or playlist chooser rows. `Loading...` / `No
  Playlists` placeholders and leftover "Playlist" names use `grey=true`
  (UI2_TS_ROW_OFF); real playlist names are black. Action i is sheet row i+1;
  `pressed_row = st.menu_arm` (i+1) shows the blue label on the pressed row.
  Cancel is the widget Card at y416 (`Cancel` baseline 448, white).
- Card top = `ui2_inset_menu_top(actions, true)` = `404 - 52*(actions+1)`:
  6 actions + head = 7 rows -> top 40; 4 playlists + head = 5 rows -> top 144.
- Existing action semantics preserved: Play Next / Add to Queue refresh queue
  + toast, Add to Playlist opens the in-menu chooser, Favourite toggles,
  Go to Album pushes Album, Song Info pushes the facts page; choosing a
  playlist adds the queue-row song and toasts "Added to playlist"; chooser
  loading polls via `queue_pl_poll` and redraws when names arrive.

### Queue menu touches (`queue_menu_touch`)

Hit test uses `ui2_inset_hit` with `nrows = queue_menu_rows(st) + 1` (head +
action rows):

- head row 0 (y `[top, top+52)`, x21..338) -> arm 22: **tap closes the menu**
  (chosen reasonable behaviour for the inside-card grey head: back to page;
  it never runs an action).
- action row `i >= 1` on sheet -> arm `i` -> action index `i-1` (same mapping
  as before: chooser `queue_pl_select(arm-1)` or `queue_menu_action(opt)`).
  Tapping a `Loading...` / `No Playlists` placeholder closes without adding.
- Cancel card x21..338 y416..467 -> arm 20: closes.
- Outside (`UI2_INSET_HIT_OUTSIDE`: above card, gap y404..415, x outside,
  below Cancel) -> arm 21: closes.
- All closing paths (`20`, `21`, `22`) call `queue_pl_close`, set
  `menu_row = -1`, clear `menu_arm`, mark dirty; existing pressed/pressed_row
  clearing on selection kept.

## 3. Long lyric lines wrap to two lines (UI3 7.3 #12)

Added local helpers in `ui2_screens_now.cpp` (no new globals):

- `lyric_wrap_two(style, text, l1, l2, 328)`: if `ui2_text_style_width` <= 328
  returns 1 unchanged line. Otherwise tries word wrap at spaces, requiring both
  lines <= 328 and choosing the most balanced valid space split. If no word
  split fits (single long word / remainder too wide), falls back to a UTF-8
  codepoint-boundary character cut for line 1; line 2 is the remainder if it
  fits, else truncated to fit with trailing `...` (or plain `...` when nothing
  fits).
- `lyric_draw_clipped(style, text, baseline)`: saves `hb`, clamps `hb.y/rows`
  to the 360 x 290 lyrics area y98..387, calls `ui2_text_fade(..., 180,
  baseline, 1, 328)`, restores `hb`.
- In `draw_lyrics_text` timed lines: both wrapped lines use the current line
  style (`UI2_TS_LYRIC_ON` when current, else `UI2_TS_LYRIC`); second baseline
  is exactly first + 24 px; normal line pitch stays 42 and scroll/anim/current
  highlight/selection logic is untouched.
- Band early-out extended by +24+13 (base_last + 37) and each line has its own
  band hit check. Wrapped second lines are clipped to y98..387 so they cannot
  draw into the key panel or outside the cover area. Status branches
  (loading/unavailable/no lyrics) unchanged. Local buffers 96 bytes each on
  the stack; state struct unchanged (`static_assert <=1024` still passes).

Measured in scratch harness: a long space-separated line renders ink bbox
x17..342, y119..163 (first baseline 135, second baseline 159, 24 px apart,
within x<=344 / 328 max width and y98..387); an unbroken 85-char word renders
the same bbox with ellipsis on line 2. Scrolling lyrics 240 px down produces
0 changed pixels in y388..479 and y32..97 vs the unscrolled lyrics frame.

## 4. Lyrics scroll starts at y98 (verified, comment only)

Searched all lyric drag/tap paths. The only lyric vertical drag is in
`np_touch_update`:

```text
f.drag_start && !f.horiz && !f.owner && f.y0 >= (float)kCoverY && f.y0 < 374.0f
```

with `kCoverY = 98` (round 14). The lyrics tap arm also uses `y0 >= kCoverY`.
No other lyric drag path exists; the remaining `76.0f` in the file is Song
Info page drag, not lyrics. No behaviour change; updated the comment to record
that the quick-panel pull zone is y0..97 and the only lyric scroll drag starts
at y >= 98.

## 5. Geometry / hit contract summary

- Inset card: x21..338 (318 wide), rows 52 high, bottom y404, top =
  `ui2_inset_card_y(n)` = 404-52n; separators/tick/busy/words drawn by widget;
  Cancel card x21, y416..467, white "Cancel" baseline 448.
- Output sheet `n` rows: top 404-52n (n=1 352, n=3 248, n=6 92). Hit row i
  x21..338, y `top+52i .. top+52i+51`; Cancel y416..466; outside closes.
- Queue row menu: nrows = actions+1; 7 rows top 40; 5 rows top 144. Head row 0
  closes on tap; action row i>=1 maps to action i-1; Cancel/outside close.
- Lyrics: normal baseline pitch 42, top base 135; wrapped pair +24 px, max
  line width 328, clip y98..387; scroll drag starts y>=98.

## 6. Verification

Run (scratch copies under
`/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-now/`):

- Strict host compile of `ui2_screens_now.cpp` (`c++ -std=gnu++17 -O2
  -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO`): 0 warnings, rc 0.
- Strict MIPS compile (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -std=gnu++17 -O2 -Wall -Wextra -Wpedantic ...`):
  0 warnings, rc 0.
- `app/halo/port/build.sh host --compile-only`: 32 sources rc 0, only the
  pre-existing vendor `HALO_INLINE` warning.
- `app/halo/port/build.sh mips --compile-only`: 32 sources rc 0, same vendor
  warning only.
- Scratch host harness linked against the real host port objects (fake data,
  host display) at `r15-now/harness.cpp`: **119 checks, 0 fails**, 2469
  frames, 14 PNGs. Covered:
  - output 6-row/1-row card inset x21..338, card top, tick row0 only,
    check_black sprite match, white Cancel, no bright old header, dark page
    and bar dim hook, current-row close without hui_output, outside above
    card, gap y410, Cancel close;
  - BT nav row opens screen 30 and back leaves sheet closed (when BT on row
    present);
  - working switch: status WORKING, sheet stays open, old tick, busy spinner
    ink on pending row, spinner-only dirty frames (dirty >0, <18/25), done
    closes and moves tick to Balanced row, old tick gone;
  - failed switch (NOENT): sheet stays open, old tick, no pending tick/spinner,
    toast "Not connected"; timeout after ~300 frames with old tick/no spinner
    and toast "Timed out"; Cancel during work closes, late completion does not
    reopen;
  - queue row menu: 7-row card top 40, grey head ink, 6 action labels, head tap
    closes, outside y20 closes, Cancel closes, Add to Queue row adds + toasts;
  - playlist chooser: 5-row card top 144, head/outside close, row 0 adds and
    toasts then settles back; delayed chooser Loading... -> names redraw;
  - lyrics: normal state, long spaced line wraps to y119..163 (24 px second
    baseline), unbroken long word ellipsizes within same bounds, title panel
    unchanged, scroll clip keeps y388..479 and y32..97 unchanged, drag from
    y70 (above y98) does not scroll.
- PNGs: `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-now/out/`
  (`r15_output_1row.png`, `r15_output_6rows.png`, `r15_output_bt.png`,
  `r15_output_working.png`, `r15_output_moved_tick.png`,
  `r15_output_failed.png`, `r15_output_timeout.png`, `r15_queue_menu.png`,
  `r15_queue_playlist.png`, `r15_queue_playlist_loading.png`,
  `r15_lyrics_normal.png`, `r15_lyrics_wrap2.png`,
  `r15_lyrics_ellipsis.png`, `r15_lyrics_scrolled.png`).

Build note: in this worktree `app/halo/vendor` is a symlink. The worktree
`build.sh` does `cp -R "$VENDOR" "$STAGE/app/halo/vendor"`; on macOS that
copied the symlink itself, then the patch loop ran `patch` through the stage
symlink and modified the shared main `app/halo/vendor/Halo/src` in place
(duplicated gamma block + .orig/.rej). I restored the shared vendor to clean
raw by reverse-applying patches 0005..0001 from the existing clean staged copy
in main, removing `*.orig`/`*.rej`, and verifying gamma=0/fallback=0; I also
removed the broken `app/halo/build` my run created in the worktree. The
compile-only runs above were therefore done on a scratch copy with a real
vendor directory (sources byte-identical to the worktree). I posted this
hazard on trochia for other worktrees.

Not run: full hosttest (its old queue-menu/output geometry expectations are
still pre-round-2 in this worktree; hosttest agent owns updates), HIBY_CORE
build, device/adb/audio/timing.

## 7. Widget hook requests

No blocking widget change needed. Two small optional notes for `ui2_widgets`:

- `ui2_inset_sheet_draw` currently ignores `Ui2InsetSheet::cancel_pressed`
  (`(void)s.cancel_pressed;`); old code showed a pressed Cancel button. If a
  pressed Cancel visual is wanted, the widget would need to draw it (callers
  already pass the flag).
- Output sheet tick uses black `check_black` only, matching the spec; the old
  `check_blue` fallback was removed with the full-width sheet.
