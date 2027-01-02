# UI2 library screens (round 8, claude #711)

Owner: `ui2-screens-library`. Files written (only these):

- `app/halo/port/ui/ui2_screens_library.cpp` — library group module (new file).
- `app/halo/port/reports/ui2-library.md` — this report.

No edits to `ui2_app.*`, `ui2_screens.h`, `ui2_screens_home.cpp`, `ui2_widgets.*`,
`ui2_art2/*`, `ui2_fonts/*`, other modules, vendor Halo, `halo_music_ui.*`,
data/core/hosttest/build.sh/assets-ui2/docs-ui2. No commit/push, no device/adb.
Labels: **measured** = ran in the host harness on this Mac; **observed** = read in
source; **not run** = on-device timing/visual not tested.

## API implemented (strong symbols)

```cpp
const Ui2ScreenOps *ui2_group_library_ops(int screen);
void ui2_group_library_tick(Ui2App &app, float dt);
int  ui2_group_library_test_state(Ui2App &app, const char *name); // 0 handled, -1 unknown
```

`ops` claims screens 1..15 and internal `UI2_SCR_ALBUM_PAGE` (38). All page state is
in `Ui2Page::priv` through `ui2_priv<LibPriv>`; `LibPriv` is packed (align 1) and
`static_assert(sizeof(LibPriv) <= 1024)`. It uses the existing app `Ui2List`,
`ui2_list_*`, cover cache `ui2_cover_get`, `ui2_keyboard_*`, `ui2_nav_*`,
`ui2_do_*`, `ui2_toast_*`, widgets/text/font/art APIs and `ui2_pic`/`ui2_font` via
widgets only.

## What is implemented (UI2-SPEC v2 + old data behaviour)

- **Music Menu (1)**: 11 scrolled rows, white rows, `list_*` 36x36 icon at 12,+14,
  title at 60; Now Playing first with second line (`Title, Artist`, or greyed
  `Nothing playing` non-actionable without a track) and `mark_playing` at 328,+20;
  Playlists, Artists, Albums, Songs, Genres, Folders, Album Artists, Favourites,
  Recently Played, Recently Added (opens `RECENT` with `HUI_LIB_RECENT_ADDED`).
  Other rows show 1 line + `row_arrow` at 334,+22. Pressed row uses `row_selected`
  and `_sel` sprites. All rows navigate (Now Playing only with a track).
- **Artists (2), Album Artists (4), Albums (3)**: cover rows (`cover_64` / visible-only
  `ui2_cover_get(art,64)` + 1 px 14 % dark right line), title/sub at x 76, baselines
  +27/+50, max 246 (222 with playing mark), `mark_playing` at 304,+20 using current
  track artist/album. Albums adds the fixed **All Songs** row (`list_songs` 14,+14,
  count from a background song-list handle) and opens Songs on tap. Long lists
  (>=30 virtual rows) show `index_strip` at 336,32.
- **Songs (5)**: fixed **Shuffle** row (`list_shuffle` 292,+14; plays all mixed via
  `hui_play_list(handle,0,1)`), 2-line song rows x 16 (+27/+50, 306/282 max), no
  covers, playing mark 304,+20, index strip for >=30 rows. Tap plays list row and
  pushes Now Playing.
- **Favourites (12)**: same song rows without strip, fixed Shuffle row, play -> NP.
- **Recently Played (13)**: song rows, no strip, newest-first order from backend.
- **Genres (6)**: text rows at x 16, title + "N songs", no covers/strip; tap opens
  songs filtered by genre.
- **Folders (7), Folder (8), Folder Songs (9)**: `HUI_LIB_FOLDERS` query with folder
  rows first (`list_folders` 12,+14, text x 60, "N songs") then song rows (text x 16,
  2 lines, playing mark); folder tap pushes deeper `FOLDER`; song tap plays + NP.
- **Playlists (10)**: song-template rows (title + description/count), pull-down
  reveals `strip_tool` toolbar with New/Edit at 8/252,39 (100x40); New creates
  "New Playlist N" via `hui_playlist_new`; Edit enables playlist row menus on tap.
- **Playlist Songs (11) / Playlist edit**: normal song list; pull-down reveals
  Add/Edit toolbar (top y 84). Edit mode matches `playlist_edit`: strip_tool, slate
  Add 8,39, blue Done 252,39, rows at y 84, `sign_minus` 10,+16, title/sub x 54
  (+27/+50), `sign_grip` 320,+16; tapping minus selects a row for blue/red `tool_red`
  Delete at 264,+12 (title max 170), tapping Delete calls `hui_playlist_remove`;
  grip drag (claimed finger) calls `hui_playlist_move`; Add enters song picker with
  blue plus, tapping adds via `hui_playlist_add`, Done restores playlist query.
  Edit mode launch (`mode=1`) works; `playlist_edit` state preselects delete row 1
  (mock state) and `playlist_edit_delete` alias.
- **Album page (internal 38)**: `page_empty` background, scrolling head
  (`hdr_y = scroll - 156`): `cover_shadow_light` 8,+10 136x136, 120 px cover
  (`ui2_cover_get(art,120)` / `cover_120` fallback) 16,+18, album title/artist/year
  + count lines (from launch meta and first track tags), small Play/Shuffle buttons
  at 150/254,+96 (42 high) with nearby 104/110 x 62 touch rows; 1 px B9BDC2 divider;
  rows start y 188: track number right x 34 (+39), title x 48 (+39), duration right
  x 344 (+39, `dur`), playing mark 270,+20; Play starts from song 1, Shuffle mixed,
  row tap plays from that song; hold opens row menu.
- **Search (14) / Search Results (15)**: strip_tool field (find icon 16,45, query text
  46,65 max 196, blue cursor), slate Cancel 262,39; results rows y 84 (no strip,
  title/sub max 300, `row_arrow` 334,+22, sub is `Kind, artist`). Search opens the
  app keyboard via `ui2_keyboard_open(app, "Search", ..., search_done_cb)`; Done
  pushes Search Results with the typed query, Cancel closes keyboard and the page
  pops back. Results screen opens the query without keyboard; Cancel/back returns.
  Empty/no-match shows "Nothing Found" below the field.
- **Row menu (`row_menu`)**: hold 0.5 s on song/album/artist/genre/folder/playlist
  rows (and playlist row tap in Playlists Edit) opens the sheet: dark static overlay,
  header gradient 4A4D52->26282B with title baseline sheet_top+28, `sheet_row` rows
  360x56 (title x 20 baseline +35, selected `row_blue` + `check_blue` 322,+16),
  bottom gradient 2C2E31->0E0F10 and black Cancel button 16,424 328x48. Song menu:
  **Play Next, Add to Queue, Add to Playlist, Favourite/Unfavourite, Go to Album,
  Song Info** (same labels/order as mock). Actions use `hui_enqueue(NEXT/LAST)`,
  `hui_playlist_add` (chooser sheet, temp playlist handle with late-answer event
  support), `hui_set_favorite`, album page push, format toast. Album/artist/genre/
  folder menu: Play, Shuffle, Play Next, Add to Queue. Playlist menu: Play, Shuffle,
  Rename (app keyboard + `hui_playlist_rename`), Export (`hui_playlist_export`),
  Delete (`hui_playlist_delete`). Cancel/outside tap closes; back swipe blocked while
  open; opening hold ignores the lifting finger.
- **Disabled / loading / empty / scanning / late events**: missing rows greyed
  (`row_off` + "Missing") and non-actionable; missing Now Playing row disabled;
  loading placeholder "Loading... / Reading library"; open failure "Library
  unavailable / Could not open list"; event error "Error N"; scanning "Scanning... /
  N files, M tracks, K failed" + folder; wide empty "Library is empty / Insert a card
  or start a scan"; per-list empty texts (No Playlists, No Favourites, Nothing Found,
  No Artists/Albums/Genres, Nothing Played Yet, No Songs). Late list answers handled
  by app event + `ui2_list_ensure_ready`; layout resyncs extra fixed rows; HUI_EV_LIST
  for aux/chooser handles handled in module event; HUI_EV_LIBRARY reopens aux list
  and marks dirty; HUI_EV_ART/TRACK/STATE/QUEUE damage.
- **Lists / gestures**: Halo list physics for scroll/fling/back-at-edge via
  `halo_list_update`; pressed row lights after 50 ms; 44 px top bar rules (row/strip/
  control touches require y0 >= 44; vertical drag from the top still scrolls);
  title bar tap scrolls list to top; scroll thumb 4 px at x 353, 8A9098 60 %, at
  least 60 high, hidden 0.6 s after scroll stops (and hidden under letter strip).
  Letter strip drag shows `index_tile` + letter (`ui2_index_tile_draw`), list stands
  still, jump applies on lift to `index_row_from_y`; strip letters from `hui_row.letter`
  or title first letter. 64/120 covers only requested for visible rows through
  `ui2_cover_get` (visible-only cache).
- **Test states** handled (0 = handled): `music_menu`, `music`, `music_menu_playing`,
  `menu_playing`, `artists`, `artists_index`, `albums`, `album_covers`,
  `albums_index`, `album_artists`, `songs`, `songs_index`, `songs_index_drag`,
  `genres`, `folders`, `folder`, `folder_songs`, `playlists`, `playlists_toolbar`,
  `playlists_edit`, `playlists_menu`, `playlist_menu`, `playlist_rename_menu`,
  `playlist_songs`, `playlist_edit`, `playlist_edit_delete`, `playlist_toolbar`,
  `playlist_add`, `playlist_rename`, `playlist_export`, `favourites`, `favorites`,
  `recent`, `recently`, `recently_played`, `recent_played`, `recent_added`,
  `recently_added`, `search`, `search_keyboard`, `keyboard`, `search_typed`,
  `search_results`, `search_no_results`, `search_results_empty`, `album_page`,
  `album`, `album_page_scrolled`, `row_menu`, `row_menu_open`, `row_menu_song`,
  `row_menu_add_to_playlist`, `row_menu_album`, `row_menu_artist`,
  `row_menu_playlist`, `row_menu_genre`, `row_menu_folder`, `large_songs`,
  `large_library`, `large_albums`, `library_loading`, `loading_library`,
  `scanning`, `scanning_library`, `scanning_empty`, `empty_library_songs`,
  `library_empty`, `empty_songs`, `loading_songs`, `empty_artists`, `empty_albums`,
  `empty_genres`, `empty_folders`, `empty_playlists`, `empty_favourites`,
  `empty_recent`, `empty_search_results`. Unknown names return -1. (`empty_library`
  itself is intercepted by `ui2_app_test_state` as the app-owned internal page.)

## Verification run (host, measured this Mac; temp harness outside repo)

Strict host compile (`-Wall -Wextra -Wpedantic`), rc=0, 0 warnings:

```sh
ST=app/halo/build/stage/host/app/halo/vendor
c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -fsyntax-only app/halo/port/ui/ui2_screens_library.cpp
# rc=0, 0 warnings, HOST_STRICT_OK
```

Strict mips compile (zig, target mipsel musl static, `+nomadd4`), rc=0, 0 warnings:

```sh
ST=app/halo/build/stage/mips/app/halo/vendor
ZIG_LOCAL_CACHE_DIR=<tmp>/zigcache ZIG_GLOBAL_CACHE_DIR=<tmp>/zigcache \
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -c app/halo/port/ui/ui2_screens_library.cpp \
  -o <tmp>/ui2_screens_library_mips.o
# rc=0, 0 warnings, MIPS_COMPILE_OK, object 277488 bytes
```

Temporary host harness (in `$TMPDIR/opencode/ui2lib`, not in repo) linked my module
with the real `ui2_app`, `ui2_screens_home`, widgets/draw/fonts/art2, fake data
provider, staged Halo and host display; used real `halo_hiby_frame_at` with synthetic
clock and `halo_input_inject_touch_logical`. Result: **checks=59 fails=0** plus a
second smoke over 51 named states (all rc=0). Checked (measured):
- all listed states open and draw without crash; state list includes row menus,
  playlist edit/picker/toolbar, search/keyboard/results, index states, delayed list,
  empty library, 400-album/5000-song library, album page;
- song tap plays queue of 56, opens Now Playing; Shuffle row plays all; All Songs
  opens Songs; album row opens Album page; Play/Shuffle buttons play album;
  artist opens filtered Albums; genre opens Songs; folder opens Folder; music menu
  Playlists/Artists rows navigate;
- hold 0.5 s opens row menu; Play Next and Add to Queue bump the queue by one;
  Add to Playlist chooser adds one song to the first playlist; `Add to Playlist`
  temp handle works (delayed answers handled by event);
- Search keyboard prefilled `har`, Done pushes Search Results with query `har`
  and 12 results; keyboard Cancel closes and page pops to Home;
- Playlist Songs pull-down sets toolbar/top y 84; Edit -> minus -> Delete removes
  one track; Add -> picker -> tap adds one track; grip drag reorders (first title
  changes); Playlists New/Edit states open; Rename/Export states open;
- index strip drag from y 44 to 420 jumps the songs list (scroll decreases >100 px)
  and releases rail; songs_index shows tile 'H';
- delayed list (fake delay 4) still answers late and ends with 56 rows; empty
  library gives 0 rows; 400-album/5000-song list shows 401 virtual rows and makes
  **5 art requests** for visible covers only (visible-only cache check);
- Album page row tap plays and pushes Now Playing; header scroll state draws.
Not run: full `build.sh all` (other agents editing other modules), device/adb,
on-device timing, pixel comparison against the v2 PNG mocks, real core adapter.

## Limits / notes

- The app's `ui2_keyboard_*` is modal and freezes page `update()` while open, so
  live per-keystroke search results and "drag hides the keyboard" cannot run in the
  module while the app overlay is open. Typing still works end-to-end: Done copies
  the final `app.kb_text` through `search_done_cb` into Search Results; Cancel closes
  the keyboard and the next non-modal tick pops the Search page. (Observed in app
  source and checked with synthetic input.)
- Row-menu behind-page darkening is a static 5-bit black overlay in the module
  (kept page buffers are app-internal); it is not the pre-darkened kept-page copy of
  the spec, and the live app bar stays bright above it.
- "Song Info" in the row menu shows a format toast (codec/bits/kHz) because no
  catalogue screen id exists for a facts page in this module's scope. "Go to Artist"
  is omitted from album menus (album rows carry artist name only, not id in the
  old hui_row interface). Row menu sheet supports 4/5/6 rows dynamically.
- Album page uses the track's tags for year/artist/album; if the first track info is
  late/busy it refreshes on later ticks; launch metadata from the Albums row is used
  as fallback. Covers request 120 only while the header is visible.
- Playlists "Edit" mode opens the playlist row menu (Rename/Export/Delete) on row
  tap; the v2 table defines no further playlist-list edit visuals. Playlist edit
  Rename/Export are also reachable through the Playlists row menu and dedicated
  test states.
- Index threshold follows v2 section 4 (30+ virtual rows), so small Artists/Albums
  test lists hide the strip unless `*_index` states force it.
