# ui2-r12-library — filtered Albums "All Songs" row count/list fix + Music Menu live row

Owner: `ui2-r12-library` (Round 12 bug addendum from claude #936).
Files written (only these):

- `app/halo/port/ui/ui2_screens_library.cpp`
- `app/halo/port/reports/ui2-r12-library.md` (this report)

No edits to `ui2_app.*`, `ui2_screens.h`, other screen modules, `halo_ui_data*`,
hosttest, widgets/draw/art/fonts, Halo/vendor, app/core, `build.sh`, assets/ui2 or
docs/ui2. No commit/push, no device/adb. No Apple art/fonts/screenshots, no
GPL/LGPL, no private/secrets.

Labels: **measured** = ran in the temporary host harness on this Mac; **observed**
= read/checked in source; **not run** = not exercised on the player or in the full
hosttest.

## Problem

On a filtered Albums page (Artists -> one artist -> Albums), the "All Songs" row
counted the whole library (`12 songs` on the device) instead of the artist's
subset (`2`). The aux query in `open_screen_list` and `aux_reopen` always used
`kind=HUI_LIB_SONGS, parent_kind=HUI_LIB_SONGS, parent=0`, and the All Songs row
tap opened `default_query(UI2_SCR_SONGS)` (whole library).

## Fix (only `ui2_screens_library.cpp`)

Added one helper, `albums_songs_query(const Ui2Page &page)` (line 473):

- Builds a Songs query: `kind=HUI_LIB_SONGS`, `sort=HUI_SORT_NAME`, default
  `parent_kind=HUI_LIB_SONGS`, `parent=0` (plain whole-library Albums page).
- Reads the page scope from `page.launch.query` when `page.launch.has_query`
  (fallback `page.list.query` when open, then `page.launch.parent_kind/parent`
  if the query parent is 0).
- If the page carries a non-zero parent, the result copies **both**
  `parent_kind` and `parent` from the page query unchanged — so Artists, Album
  Artists, Genres, Composers and any other filtered Albums launch are supported
  generically. Only the plain Albums page (`parent_kind=HUI_LIB_SONGS,
  parent=0`, matching `default_query(UI2_SCR_ALBUMS)`) counts/opens every song.

Used in exactly three places:

1. `open_screen_list` (line 569): aux count list created from
   `albums_songs_query(page)`; existing `aux_handle`/`aux_count`/`aux_ready`
   setup and immediate ready check unchanged.
2. `aux_reopen` (line 636, called from `lib_event` on `HUI_EV_LIBRARY`):
   aux list reopened with `albums_songs_query(page)` so a library event keeps
   the filtered count instead of reverting to the whole library.
3. `activate_virtual_row` (line 2074): tapping the All Songs row on Albums
   pushes `UI2_SCR_SONGS` with `albums_songs_query(page)` (same `kind`,
   `parent_kind`, `parent`, sort; title "Songs" unchanged), so the opened list
   has the same subset and row count as the subtitle.

Album row activation was checked and is unchanged: `activate_data_row` ->
`open_album_page(hr.id, ...)` already builds `kind=HUI_LIB_SONGS,
parent_kind=HUI_LIB_ALBUMS, parent=album_id`. Aux handle lifecycle
(`aux_close` on leave/event reopen), `HUI_EV_LIST` handling, `aux_ready`,
draw row cache key `first = aux_ready << 3 | aux_count << 4` (line 1440),
pressed-row/highlight, prefetch/loading and existing test states were left
intact. No draw-time `hui_*` calls were added.

## Verification

## Addendum #945 — Music Menu row 0 with external live source

Source: claude #945 / trochia #936-style ask. During an external live source
(AirPlay/DLNA/USB DAC) `app.has_track` is false, so Music Menu row 0 previously
showed grey "Now Playing / Nothing playing" and did nothing on tap.

Changes in `ui2_screens_library.cpp` only:

- `music_menu_live_kind(app)` (line 1191) returns `app.live.kind` when not
  `HUI_LIVE_NONE`, else `app.pb.live` (snapshot-only, no data reads).
- `music_menu_live_playing(app, kind)` (line 1197) uses `app.live.playing` when
  the live snapshot is present, else `app.pb.state == HUI_ENG_PLAYING/LOADING`.
- `draw_music_menu_row` row 0 (line 1219): `app.has_track` branch is unchanged.
  Otherwise, if a live kind is present, the title line shows the source name
  from `hui_live_source_name(live_kind)` (AirPlay/DLNA/USB DAC, fallback "Now
  Playing"); the sub line shows live metadata with priority title+artist
  (`"Title, Artist"`), title, artist, format, then `Playing`/`Paused`;
  `mark_playing`/`mark_playing_sel` is drawn only while the live source plays.
  No `hui_get_*`/data-layer reads in draw: only `app.live`/`app.pb` snapshots
  and the pure `hui_live_source_name` name lookup. With no track and no live
  source the old grey "Now Playing / Nothing playing" row is unchanged.
- `activate_virtual_row` Music Menu case 0 (line 2033): opens
  `UI2_SCR_NOW_PLAYING` with `navigated = true` when `app.has_track` **or** a
  live kind is present (same result as Home Now Playing icon). No track/no live
  remains a no-op.
- Row cache invalidation relies on the existing `app.content_no` key: live
  kind/playing/metadata changes increment `content_no` in the app tick, so the
  cached row 0 redraws; no new cache fields or draw-time queries. Pressed-row
  styling (`sel`) uses the existing selected text/mark styles.

**Measured** in the temporary host harness (current tree, **218 checks, 0
fails**; main All Songs checks 150 + addendum checks 68):

- Idle Music Menu (no track, live cleared): row 0 title ink width matches
  `UI2_TS_ROW` "Now Playing", sub matches "Nothing playing", no playing mark
  pixels, tap (120,60) stays on Music Menu.
- AirPlay live playing (Midnight Stream / Guest DJ): `has_track` false,
  `app.live.kind=AIRPLAY, playing=1`, `pb.live=AIRPLAY`; row 0 title "AirPlay",
  sub "Midnight Stream, Guest DJ", playing mark present (>20 px in
  x328..351 y52..75); full-redraw parity 0 and 200 ms idle clean; tap opens
  `UI2_SCR_NOW_PLAYING` with live still AIRPLAY.
- Live metadata change while Music Menu is open (title/artist changed via fake
  hook): row 0 redraws (`content_no` invalidates cache), title "AirPlay", sub
  "Night Ferry, Harbour Lights", mark still present.
- AirPlay playing with empty metadata: title "AirPlay", sub "Playing", mark
  present. Paused with empty metadata: sub "Paused", mark absent (0 non-white
  px in the mark box). DLNA paused with metadata: title "DLNA", sub
  "Night Ferry, Harbour Lights", no mark. USB DAC playing with empty title/
  artist and format "FLAC 24 bit, 96 kHz": title "USB DAC", sub format, mark
  present, tap opens Now Playing.
- Clearing live (`hui_fake_clear_live` + refresh): row 0 returns to grey "Now
  Playing / Nothing playing", no mark, tap no-op.
- Normal local track (`state("music_menu_playing")`): unchanged title "Now
  Playing", sub `"<song>, <artist>"`, playing mark, tap opens Now Playing.

Hosttest contract for this addendum sent on trochia: set fake live with
`hui_fake_set_live_info(...)` (hooks are silent; app tick refreshes `app.live`),
open `state("music_menu")`, check row 0 title/sub ink widths and mark pixels,
tap (120,60) -> `UI2_SCR_NOW_PLAYING`, clear with `hui_fake_clear_live()` +
`ui2_refresh_playback(ui2_app())` after the live checks (fake live persists).

**Measured** — strict host compile (`-Wall -Wextra -Wpedantic`, gnu++17):

```sh
ST=app/halo/build/stage/host/app/halo/vendor
c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -fsyntax-only app/halo/port/ui/ui2_screens_library.cpp
# rc=0, 0 warnings (HOST_STRICT_OK)
```

**Measured** — strict mips compile (`zig c++`, `mips32r2+nomadd4`, static):

```sh
ST=app/halo/build/stage/mips/app/halo/vendor
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -c app/halo/port/ui/ui2_screens_library.cpp -o <tmp>/lib.o
# rc=0, 0 warnings, 318,016 B object after addendum (315,272 B before) (MIPS_STRICT_OK)
```

**Measured** — local compile-only builds (current r12 working tree):

- `app/halo/port/build.sh host --compile-only`: rc=0, 29 sources, only the
  pre-existing vendor `HALO_INLINE` note.
- `app/halo/port/build.sh mips --compile-only`: rc=0, 29 sources, only the
  pre-existing vendor `HALO_INLINE` note.

**Measured** — temporary host harness outside the repo (current app/library/
fake/home/widgets/draw/fonts/art2/assets + staged Halo host display; linked all
29 host objects): **checks=218 fails=0** (150 before addendum, 68 addendum
checks). Covers the prior r11 smoke/regression flow plus the new checks:

- Seed counts from the fake: whole library 56 songs / 6 albums; Mira Lakes 10
  songs / 1 album (Paper Lanterns).
- Plain Albums (`state("albums")`): `launch.query.parent_kind=SONGS, parent=0`;
  All Songs subtitle ink width matches `ui2_text_style_width(UI2_TS_SUB,
  "56 songs")`; tapping All Songs opens Songs with query/launch `SONGS/0`,
  actual list rows 56 (page `list.count` = 57 including Shuffle) and rows equal
  the direct whole-library `hui_query`.
- Artists -> Mira Lakes -> filtered Albums: screen `UI2_SCR_ALBUMS`,
  `launch.query` and `launch` both `parent_kind=ARTISTS, parent=Mira id`;
  actual album rows 1 (page count 2 incl All Songs); All Songs subtitle ink
  matches `"10 songs"` and differs from plain `"56 songs"` by >20 px in the
  subtitle band; tapping All Songs opens Songs with query/launch
  `parent_kind=ARTISTS, parent=Mira id`, actual rows 10 (page count 11 incl
  Shuffle), and every row id/title/subtitle equals the direct
  `HUI_LIB_SONGS` / `ARTISTS` query; full-redraw (`halo_damage_all` + tick)
  equals the framed pixels and 200 ms idle keeps pixels unchanged.
- Filtered Albums album row (v=1): still opens `ALBUM_PAGE` with
  `launch.query.parent_kind=ALBUMS, parent=Paper Lanterns id`, rows 10.
- `HUI_EV_LIBRARY` (`hui_set_favorite` on the first whole-library track) while
  filtered Albums is open: list answered, actual album rows still 1, All Songs
  subtitle still `"10 songs"` (aux_reopen kept the filter, not 56) and tapping
  All Songs still opens 10 artist songs with `ARTISTS/Mira`.
- Delayed aux (`hui_fake_set_delay_frames(8)`, filtered Albums pushed from
  Artists/Mira): at 50 ms subtitle band has no ink; after 300 ms page redraws
  with `"10 songs"`, and All Songs still opens the 10-song subset. This
  exercises `aux_ready`/`aux_count` row-cache key refresh via `HUI_EV_LIST`.
- Back to Artists then reopen filtered Albums: subtitle remains `"10 songs"`.
- Album Artists: first row -> filtered Albums with query `ALBUM_ARTISTS/id`;
  subtitle matches that artist's direct song count; All Songs opens Songs with
  `ALBUM_ARTISTS/id`, matching rows.
- Genres: catalogue Genres row still opens Songs directly with
  `parent_kind=GENRES, parent=genre id` and matching count (unchanged). A
  filtered Albums launch with `parent_kind=GENRES, parent=Indie Folk id`
  (Indie Folk = 10 songs) shows `"10 songs"` and opens Songs with
  `GENRES/Indie Folk id`, 10 matching rows. (In the UI2 catalogue Genres rows
  open Songs directly; a Genres-filtered Albums page is reachable only via an
  explicit launch, tested by pushing the launch directly.)
- Composers: push filtered Albums with `parent_kind=COMPOSERS, parent=4242`
  (fake has no composer data; fake `HUI_LIB_SONGS` query returns 0 for an
  unknown parent kind): subtitle `"0 songs"` (not `"56 songs"`), and All Songs
  opens Songs carrying `COMPOSERS/4242` with 0 rows (never the whole library).

Hosttest contract with exact checks sent on trochia to `hosttest` (#946) and
announced to `all` (#947).

## Gaps / notes

- **Not run**: full hosttest suite (hosttest role adds the checks above), full
  mips link on device, `HIBY_CORE=1` runtime, Hyperion heavy build, real
  core library on hardware, device/adb/touch test. Strict mips object compiled
  and local `build.sh mips --compile-only` rc=0.
- Fake fake-library caveats (observed in `halo_ui_data_fake.cpp`, not changed):
  `HUI_LIB_COMPOSERS` is absent from the fake `build_query` (song list returns
  0 for a non-zero unknown parent, and the fake Albums query returns all
  albums for an unknown parent kind). The library helper still passes the
  Composer `parent_kind`/`parent` through unchanged; real core library filtering
  for composers was not exercised here.
- The fake default catalogue has 6 albums, not 12 as in the device report; the
  fix is count-agnostic and the harness compares all counts against direct
  `hui_query` results rather than hardcoded whole-library values.
