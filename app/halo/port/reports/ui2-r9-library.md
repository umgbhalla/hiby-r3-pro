# UI2 library — round 9 (claude #783 items 1, 2, 3)

Owner: `ui2-r9-library`. Files written (only these):

- `app/halo/port/ui/ui2_screens_library.cpp` (changes)
- `app/halo/port/reports/ui2-r9-library.md` (this report)

No edits to `ui2_app.*`, `ui2_widgets.*`, `ui2_screens.h`, other screen modules,
data/core, hosttest, vendor, display/system/core, build.sh, assets or docs. No
commit/push, no device/adb. Labels: **measured** = ran in the host harness on
this Mac; **observed** = read/checked in source; **not run** = not tested on the
player or full harness.

## 1. Loading: white rows first, words only after 300 ms

Changes in `ui2_screens_library.cpp`:

- `LibPriv` gains cached view state (`view_actual`, `view_total`, `view_data_ok`,
  `view_loading`, `loading_stage`, `list_opened_ms`, `list_timed`) at lines
  122-137.
- `sync_layout(Ui2App&, ...)` (line 381) is now the single update-time snapshot:
  it computes list state/counts, starts the 300 ms timer on open
  (`mark_list_opened`, line 376), sets `loading_stage` to 1 (<300 ms), 2 (>=300
  ms), or 0 and marks `app.dirty` when the stage/view changes. Timer threshold
  `kListLoadingDelayMs = 300u` (line 372). The timer restarts for every new list
  handle/query and for app `HUI_EV_LIBRARY` reopens (`lib_event`, line 2622).
- Every list open path marks the timer: normal enter (`open_screen_list`),
  search live queries (`search_apply_text`), playlist picker/list reopens
  (`activate_button` lines 2062/2091), and the `playlist_add` test state.
- Draw (`draw_query_page`, line 1689): while `loading_stage == 1` it draws only
  the white row strips from the page's correct top (`draw_loading_rows`, line
  1510; top 32 for normal lists, 84 for search/playlist toolbar, 188 for album
  page), no text/marks; stage 2 shows `Loading...` / `Reading library` (search
  shows `Searching...`); any answer (even <300 ms) makes stage 0 and switches
  to real rows / empty / scanning on that tick. Open failure keeps immediate
  `Library unavailable`; empty and scanning states are unchanged.
- `draw_empty_list` (line 1538) draws `page_empty`/white background in every
  content band, but builds its strings and snprintf only in the words' band
  (`band_hits(200,320)`).
- Named test states: `library_loading`, `loading_library`, `loading_songs` now
  force the >300 ms `Loading...` text state; new `library_loading_rows` and
  `loading_library_rows` force the <300 ms white-rows state (line 2809). All
  existing library test state names still return 0.

Measured in the host harness: delayed list (24 fake frames) has zero dark text
in the text region at 33 ms and 283 ms, shows Loading words at 383 ms, then
answers with 57 virtual rows and a frame equal to the immediate reference;
4-frame delayed list never shows loading words; forced named states draw rows
vs words and pass a single-band redraw equality check.

## 2. Search live results while typing

- `search_apply_text` (line 562) updates `search_text`/`kb_last`, the launch
  query/search and the generic `Ui2List`: non-empty text opens a new query and
  closes the old handle; empty text closes the list and resets count/scroll, so
  there are no stale rows and no query. `page.launch.has_query` is false while
  empty so app `HUI_EV_LIBRARY` does not reopen an empty/all-songs query.
- `library_update_impl` (line 2316) polls `ui2_keyboard_is_open` /
  `ui2_keyboard_text` every update while the Search page is top. Each changed
  text calls `search_apply_text` (latest text wins; intermediate keys are not
  queried if several arrived in one tick). Closing the previous handle drops
  old events, and app `ui2_list_on_event` ignores handles that no longer match.
  Updates mark dirty. Drag in y84..276 while keyboard open applies the latest
  text, closes the keyboard and keeps the live results on Search
  (`kb_done_fired=1`).
- Done callback `search_done_cb` (line 756) still sets `kb_done_fired`, keeps
  Search launch text in step and pushes Search Results with the typed query.
  Cancel still closes the keyboard through the app and hops the page via the
  existing `kb_was_open && !kb_done_fired` path; returning from Search Results
  resyncs the Search page query if the last text was not polled yet.
- Search draw (line 1707) now draws the strip/field/Cancel only in the 32..84
  band; empty Search text draws the idle white results area; pending live
  results use the same 300 ms rows/`Searching...` rule; live result rows render
  as before. Title bar y0..31 is app-owned and drawn by `ui2_bar_draw` (app
  round-9 change, confirmed via trochia #790; app verified it in #796).
  Search Results (15) states and row actions are preserved.

Measured with app round-9 working tree (`ui2_app.cpp` live update/draw-keyboard
changes): typing h/a/r while keyboard open keeps screen 14, updates keyboard
text and `page.list.query.search` to h/ha/har, shows live row ink and matching
row counts (har=12); erasing all closes the list (open=0,count=0) with zero
stale row ink; delayed 8-frame search keeps only the latest query and a cleared
query gets no late rows; Done -> Search Results `har`, 12 rows; Cancel paths and
drag-hide verified. Top bar title ink present over y0..31 while keyboard open.

## 3. Band early-out and lazy/cached reads in draw

- Added `band_hits(y0,y1)` (line 374) used per band in all draw paths:
  - album page background/header/rows (header cover/shadow/strings/buttons only
    when the scrolling header overlaps the band; rows skip outside band);
  - search header, loading/empty text, page_empty tile, result rows;
  - standard list loading/empty text, rows, index strip and index tile;
  - music menu rows via `row_in_band`;
  - toolbar only in 32..84; scroll thumb only in its 92..468 track and no
    `halo_ms()` read in draw (update already expires `thumb_shown` and dirties);
  - row-menu full dim fill in every band (required), header/sheet rows/bottom
    gradient/Cancel button only in bands they cover.
- Draw no longer calls `hui_list_count` (replaced by `pv.view_*` snapshot) or
  `halo_ms`; album header strings/snprintf only in its band; empty/loading
  strings/snprintf only in the words band; row labels/formatting only while
  building a row picture for a row that overlaps the band (existing row-picture
  cache from `dc87dab`).
- Row-menu song favourite label now uses the cached `pv.menu_fav` (set when the
  menu opens) instead of `hui_get_track` in draw; playlist chooser labels are
  cached in `pv.menu_pl_names` on open/update/event (`menu_pl_cache`, line 785)
  instead of `hui_list_rows` in draw.
- Cover warm-up moved to update: `prefetch_visible_covers` (line 2262) requests
  64 px covers for visible rows and 120 px for a visible album header, keyed on
  screen/handle/total/scroll/content_no, and stores results (including "not
  available" nulls) in a small `CoverRef` table (line 170) rebuilt before draw.
  `draw_thumb64`/`draw_cover120` (line 214) use that table first and only fall
  back to `ui2_cover_get` when no prefetched entry exists (kept-page/transition
  edge); normal band draws do not ask the data layer for covers.
- Damage/full-redraw exactness: all guards only skip work for pixels outside the
  band; background fills still run for every band that owns pixels (standard/
  search white fill, row-menu dim, album `page_empty` below y32 with the app bar
  covering y0..31). Harness checks a single-band redraw of forced loading rows
  and loading text equals a full frame (0 mismatched pixels).

## Verification

**Measured** (strict host compile):

```sh
ST=app/halo/build/stage/host/app/halo/vendor
c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -fsyntax-only app/halo/port/ui/ui2_screens_library.cpp
# rc=0, 0 warnings (HOST_STRICT_OK)
```

**Measured** (strict mips compile, zig, `+nomadd4`, static):

```sh
ST=app/halo/build/stage/mips/app/halo/vendor
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -c app/halo/port/ui/ui2_screens_library.cpp \
  -o <tmp>/lib.o
# rc=0, 0 warnings, 311,712 B object (MIPS_COMPILE_OK)
```

**Measured** (temporary host harness outside repo, `/private/.../T/opencode/ui2lib2`):
linked the current tree's `ui2_screens_library.cpp`, `ui2_app.cpp`,
`ui2_widgets.cpp`, `ui2_draw.cpp`, `ui2_fonts.cpp`, `ui2_art2.cpp`,
`ui2_screens_home.cpp`, `halo_ui_data_fake.cpp`, `halo_hiby.cpp`,
`halo_system.cpp`, staged Halo and host display/framebuffer with synthetic
clock. Result: **checks=74 fails=0**. Covered: all 56 library/state names
(internal catalogue, row menus, playlist edit/add, large/empty/scanning, loading
rows/text, search/results); delayed >300 ms loading words and <300 ms rows/no
words and final frame == immediate reference; forced loading states band-redraw
exact; live search typing query sync counts (h/ha/har=12), live row ink,
erase-all no query/no stale rows, delayed latest-query-wins + cleared query no
late rows, Done/Cancel/drag-hide; song tap/play, artist/folder navigation, hold
row menu Play Next, empty library, 401-row album list with limited visible-only
art requests. `git diff --check` clean; only the two owned files changed by me.

**Not run**: full `build.sh all` / `HIBY_CORE=1`, full `hosttest` (the
round-8 delayed-loading text check expects words after 2 frames and must be
updated by `ui2-r9-hosttest`; communicated in trochia #795 with the new timing
and named states), device/adb, on-player timing/visual, real core provider.
