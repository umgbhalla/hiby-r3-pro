# ui3-r15-library — round 2 Team B parts in Library (inset sheets, letter tile, playlist buttons)

Role `ui3-r15-library` (subagent), UI3-SPEC round 2 / section 10 Team B items in
Library, in worktree `r15-round2-wt` (`bc08bba` + round-15 cover fix + new widget
API). Files written by this role (only these):

- `app/halo/port/ui/ui2_screens_library.cpp`
- `app/halo/port/reports/ui3-r15-library.md` (this report)

No edits to `ui2_widgets.*`, art/assets, `ui2_screens_now/settings/misc/home`,
`ui2_app.*`, `halo_ui_data*`, hosttest, `app/core`, vendor, docs or `build.sh`.
No commit/push, no device/adb/USB, no Apple art/fonts/screenshots.
`measured` = ran in this session; `observed` = read in source/spec; `not run` =
not exercised.

## What changed

### 1. Library row menu / playlist chooser / playlist row menu → inset card (UI3 7.2)

All three menus (`menu_open == 1` row menus, `menu_open == 2` playlist chooser,
Playlists screen edit-mode row menu) now use the shared widget:

- `draw_row_menu` (`ui2_screens_library.cpp:2055`) still draws the dark backdrop
  `ui2_fill_alpha(0, 0, 359, 479, 0x000000, 153)` over the page (app bar dim hook
  `ui2_group_library_bar_dimmed` and `lib_back_blocked` unchanged), then builds
  `Ui2SheetRow rows[7]` + `Ui2InsetSheet` and calls `ui2_inset_sheet_draw(s)`.
  The old full-width header / `sheet_row` / footer gradient / black Cancel
  draws are gone.
- Row 0 is always the grey head (`rows[0].label = pv.menu_title`,
  `rows[0].grey = true`): song name for the song row menu, playlist name for the
  playlist row menu, `"Add to Playlist"` for the chooser.
- Rows 1..n are the same actions as before from `menu_item_count` /
  `menu_item_label` (up to 6): song `Play Next / Add to Queue / Add to Playlist /
  Favourite|Unfavourite / Go to Album / Song Info`; playlist `Play / Shuffle /
  Rename / Export / Delete`; other rows `Play / Shuffle / Play Next / Add to
  Queue`; chooser playlist names (or `No Playlists`). Selected/pressed action is
  blue via `Ui2SheetRow.blue = (pv.menu_sel == i)`; no tick.
- `menu_update` (`ui2_screens_library.cpp:1227`, hit helper `menu_hit` at
  `ui2_screens_library.cpp:1221`) uses `ui2_inset_hit` with `nrows = n + 1`:
  - card row 0 (head) → treated like outside/cancel: arm `100`, tap closes.
  - card row `i + 1` (action `i`, 0-based) → arm `i + 1`, `menu_sel = i`; during
    drag the hit is recomputed at `(f.x, f.y)`, outside clears `menu_sel`;
    release activates only when it is a tap and the recomputed hit is still the
    same action row `i + 1`. Otherwise menu stays open, selection clears.
  - Cancel (`UI2_INSET_HIT_CANCEL == -2`) and outside/above/gap/below
    (`UI2_INSET_HIT_OUTSIDE == -1`) arm `100`; a tap closes, a drag does not.
  - All `menu_activate` behaviour, toasts (`Play next`, `Added to queue`,
    `Added to playlist`, `No album`, song info codec), navigation (`Go to
    Album`, play/shuffle → Now Playing), rename keyboard, export, delete, retest
    hooks and menu hold-release stay unchanged.

#### Exact hit geometry (integer screen pixels after `(int)` truncation of finger x/y)

Shared widget geometry (`ui2_inset_hit` / `ui2_inset_sheet_draw`):

| Part | X | Y |
|---|---|---|
| Inset card | 21..338 (318 wide; `x < 21` or `x >= 339` = outside) | bottom exclusive 404; rows 52 high; top `404 - 52 * nrows` |
| Card row `k` | 21..338 | `top + 52*k` .. `top + 52*k + 51` |
| Cancel card | 21..338 | 416..467 |
| Gap / above / below / outside x | any x outside 21..338, or anywhere | `y < top`, `404 <= y < 416`, `y >= 468` = outside |

For the library menus `nrows = n_actions + 1` (head + actions), `n_actions =
menu_item_count(pv)` clamped 1..6:

| Menu | Actions `n` | Card rows | Card top..403 | Head row 0 | Action rows `i = 0..n-1` |
|---|---|---|---|---|---|
| Songs row menu | 6 | 7 | 40..403 | 40..91 | `92 + 52*i .. 143 + 52*i` (Play Next 92..143, Add to Queue 144..195, Add to Playlist 196..247, Favourite 248..299, Go to Album 300..351, Song Info 352..403) |
| Playlists row menu | 5 | 6 | 92..403 | 92..143 | `144 + 52*i .. 195 + 52*i` (Play 144..195, Shuffle 196..247, Rename 248..299, Export 300..351, Delete 352..403) |
| Other row menu (album/artist/genre/folder) | 4 | 5 | 144..403 | 144..195 | `196 + 52*i .. 247 + 52*i` |
| Playlist chooser, `m` playlists | `k = min(6, max(1, m))` | `k + 1` | `404 - 52*(k+1) .. 403` | `top..top+51` | `top + 52 + 52*i .. top + 103 + 52*i`; with default 4 playlists (`k=4`): top 144, head 144..195, Focus 196..247, Late Night 248..299, Road Trip 300..351, Sunday Morning 352..403. With `No Playlists` (`k=1`): top 300, head 300..351, row 352..403 |
| Cancel | — | — | — | — | 416..467 (y 448 text baseline) |

Head row 0, Cancel, any outside/above/gap/below tap all close the menu without
an action; action `i` activates on tap only inside its own row `i + 1` and x
21..338.

### 2. Letter tile (UI3 7.3 #4; r-gaps section 5)

- Draw (`ui2_screens_library.cpp:2042`) now calls
  `ui2_index_tile_draw_a(letter, true, alpha)` where the widget handles the new
  116x116 tile at (16,182), letter centred x74 baseline 263.
- Alpha: `tile_list_moving(page, pv) ? 255 : 214` (`tile_list_moving` at
  `ui2_screens_library.cpp:193`): solid 255 while
  `hl.moving || hl.flinging || hl.back_on || page.rail_active ||
  pv.grip_drag != 0 || (f.down && f.dragging)`; once standing (and for the
  `force_rail` test states / `rail_apply_jump` resting state) 214 = 84 %
  (6B6B6B at 84 % per r-gaps).
- Update (`ui2_screens_library.cpp:2771`) keeps the existing per-frame dirty
  for `moving || flinging || back_on` and adds a `tile_moving` state flip check
  (`LibPriv.tile_moving`, 1 byte; struct still passes the 1024 B
  `static_assert`) that calls `ui2_app_dirty` exactly when the moving state
  changes, so the last frame of a drag/the first standing frame redraws at
  alpha 214. Finger dragging / held rail / grip also hold opaque 255; when the
  state is static no dirty is added (idle stays clean).
- `force_rail` test states still show the tile; with the list not moving they
  draw at 214.

### 3. Playlist buttons (UI3 7.3 #9 + r-gaps section 5)

- `draw_toolbar` (`ui2_screens_library.cpp:1806`) now draws two equal buttons
  with the new widget kinds: left `UI2_BTN_PLAYLIST` at x=8, w=164, y=39, h=38
  (pixels x 8..171, y 39..76); right `UI2_BTN_PLAYLIST_LIT` when `right_blue`
  else `UI2_BTN_PLAYLIST` at x=188, w=164, y=39, h=38 (pixels x 188..351).
  Labels default to white (`UI2_TS_BUTTON`, widget default); old 100 px
  `tool_slate/tool_blue` draws are gone. Labels/actions unchanged: Playlist
  Songs `Add` + `Edit`/`Done` (picker `Add` + `Done`), Playlists `New` +
  `Edit`/`Done`, and pull-down/empty/loading variants. Queue toolbar (now
  module) is not touched.
- Touch hit tests (`ui2_screens_library.cpp:2641` for Playlist Songs,
  `ui2_screens_library.cpp:2669` for Playlists) use strict button rects with
  the existing y rule: only `f.y0 >= 44 && f.y0 < 84` then
  `f.x0 >= 8 && f.x0 < 172` → left, `f.x0 >= 188 && f.x0 < 352` → right.
  x 172..187 (gap), x < 8 and x >= 352 are ignored (no button armed, no
  action). Pressed visual still requires `f.down && !f.dragging && !f.owner &&
  y0 44..84` and matching `press_btn`.
- **Done stays on the right** in our two-button toolbar: UI3-SPEC 7.3 #9 only
  specifies two equal normal buttons (x 8..172 and 188..352, normal colour
  95A7CB→678CB6); the `right_blue` button is the lit Done/Edit
  (`UI2_BTN_PLAYLIST_LIT`, 85ADEA→3B8FEF). r-gaps' "Done in edit mode at the
  left" is **not applied** because it conflicts with keeping Add/New on the
  left and Done/Edit on the right in the current toolbar actions and with the
  round-2 task wording; noted here for the owner if they want the r-gaps swap
  in a later round.

### 4. Round-15 cover fallback preserved

The round-15 Album header fallback (`g_cover120_fb`, `ui2_cover64_scale` in
`draw_cover120`, 64 cover prefetch while 120 is pending, hook
`ui2_group_library_test_cover120_builds`) is untouched (`ui2_screens_library.cpp`
lines 238-318, 2461+, 3046). No record flash while a 64 cover is ready remains
as before.

## Verification (measured on this Mac, not the player)

- **Strict single-file host compile** (`c++ -std=gnu++17 -O2 -Wall -Wextra
  -Wpedantic -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO`, `-c
  app/halo/port/ui/ui2_screens_library.cpp`): rc=0, **0 warnings from the
  library** (only the pre-existing vendor `Halo.h` unknown-pragma note under
  `-Wpedantic`). Object 538,003 B.
- **Strict single-file mips compile** (`zig c++ -target
  mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static`, same flags): rc=0,
  **0 warnings from the library** (same 3 vendor `#pragma` notes under
  `-Wpedantic`), object 343,144 B.
- **Full compile-only builds with real vendor + patches** (scratch copy of the
  worktree under `.../r15-library/tree`, because `app/halo/vendor` in the
  worktree is a symlink and `build.sh host --compile-only` cannot safely stage
  it here): `build.sh host --compile-only` compiled **32 sources** rc=0,
  `build.sh mips --compile-only` compiled **32 sources** rc=0; only the
  pre-existing vendor `HALO_INLINE` macro note. `git diff --check` clean for
  the owned file.
- **Scratch harness** (`.../r15-library/hosttest/r15-hosttest`, hosttest copy
  with a small extra `check_r15_library_scratch`, 26 new checks, **0 fails**):
  row menu (7-row card top 40) head tap closes and restores baseline; x=18
  outside action row closes; y=410 gap closes; y=448 Cancel closes; y=118
  action 0 Play Next shows `Play next` toast; chooser (5-row card top 144) y=222
  action 0 shows `Added to playlist` toast and settles back to the Songs
  baseline; y=170 head closes without toast and restores baseline; chooser
  Cancel restores baseline; Playlists toolbar x=180 gap tap leaves pixels
  unchanged; left New tap at (90,58) shows `Playlist created`. Scratch PNGs
  `row_menu`, `row_menu_add_to_playlist`, `playlists_menu`,
  `playlists_toolbar`, `playlist_edit`, `songs_index` inspected: inset card,
  grey head, Cancel, two 164x38 buttons (Add normal, Done lit), and standing
  116x116 letter tile at x16,y182 all present.
- Existing stale hosttest expectations in that scratch run (136 fails) are from
  old-geometry/other round-2 work not owned here; idle baseline unchanged
  (`static_dirty=20` before and after) and damage checks 2296 with 0 shadow/0
  fb mismatches.
- **Not run**: device/adb/touch/panel timing or visual check on the player;
  full hosttest green (hosttest agent updates expectations); mips link;
  HIBY_CORE build.

## Widget notes (no widget edits made)

- `ui2_inset_sheet_draw` is sufficient for the library; the library passes
  `Ui2InsetSheet.cancel_pressed = (menu_arm == 100)` but the widget currently
  ignores `cancel_pressed` (`(void)s.cancel_pressed`) — no pressed Cancel
  visual is required by the task, just noting the unused field if the owner
  wants it later.
- New playlist button sprites (`btn_playlist`, `btn_playlist_down`,
  `btn_playlist_lit`, `btn_playlist_lit_down`) and the new 116x116
  `index_tile` are looked up at runtime; the library compiles without the art
  files and inherits whatever the art agent ships.
