# halo-data-round5 — delayed fake answers, large/empty library, scan controls (ROUND 5, #591)

Owner: `halo-data-round5`. Files changed (only owned paths):

- `app/halo/port/ui/halo_ui_data.h`
- `app/halo/port/ui/halo_ui_data_fake.cpp`
- `app/halo/port/ui/halo_ui_data_core.cpp`
- `app/halo/port/reports/halo-data-round5.md` (this report)

No changes to `halo_music_ui.*`, `halo_hiby.cpp`, hosttest, `app/core`, `build.sh`, `~/.claude*`, device/adb/emulator/dumps. No commit/push.
Static/host verification only. The silent default in `halo_ui_data_core.cpp`
(`/ui_data/sound_on`) was not touched.

## 1. Public API added (header, implemented by fake and core adapter)

Readiness helpers (meaningful in both providers):

```c
int hui_list_ready(uint32_t list);          /* 1 once HUI_EV_LIST arrived (even count 0) */
int hui_art_pending(uint32_t art, int px);  /* 1 while a cover load is in flight */
int hui_lyrics_pending(void);               /* 1 after load until HUI_EV_LYRICS */
```

Fake-provider test controls (core adapter has compile-safe no-ops; getters/stats
return 0):

```c
void hui_fake_set_delay_frames(int frames); /* 0 immediate (default), clamp 0..20 */
int  hui_fake_delay_frames(void);
void hui_fake_set_large_library(int albums, int songs); /* (0,0) default 56 */
void hui_fake_set_empty_library(int on);    /* convenience: 0 songs vs default 56 */
void hui_fake_set_scan_status(int running, uint32_t files, uint32_t tracks,
                              uint32_t failed, const char *folder);
void hui_fake_reset_stats(void);
uint32_t hui_fake_art_requests(void);       /* valid hui_art(art!=0, px) calls */
void hui_fake_set_power_result(int rc);     /* default HUI_ERR_UNSUPP */
void hui_fake_set_art_unavailable(int on);  /* hui_art always NULL, no ART event */
```

Configuration (`delay`, library mode, power result, art-unavailable) starts at
the back-compatible default (delay 0, 56-track fake, UNSUPP, available) and
persists across `hui_init()`; `hui_fake_set_large_library()` / `set_empty()`
rebuild immediately and clear open lists, queue, lyrics, track-info pending and
art cache, emitting `HUI_EV_LIBRARY`. `hui_init()` still clears all runtime
state (including lists, events, lyrics, art cache, request counter) and builds
from the configured library mode.

### 1.1 Delay semantics (`hui_fake_set_delay_frames`, 0..20; `hui_tick` = 1 frame)

Frame-derived, deterministic: each `hui_tick(dt_ms)` increments the fake frame
counter once; a delayed request due at `frame + delay` becomes ready inside the
`delay`-th tick (no dependence on `dt_ms` magnitude). Immediate mode (0) is
unchanged/back-compatible.

- **Lists**: `hui_list_open(q)` returns the handle at once. Before due:
  `hui_list_ready()==0`, `hui_list_count()==0`, `hui_list_rows()` returns 0,
  `hui_list_letter()` returns -1, and no `HUI_EV_LIST` is queued. On the due
  tick the query is built (`lib_row`-compatible fields), `ready=1`, and
  `HUI_EV_LIST(id=handle, value=count)` is emitted. `hui_list_close()` drops a
  pending list and also removes any queued `HUI_EV_LIST` for that handle, so
  immediate handle reuse (helpers opening/closing temporary lists) cannot see a
  stale event. Up to 8 open lists, as before.
- **Cover art**: with delay > 0, `hui_art(art, px)` returns NULL and marks
  `(art, px)` pending (`hui_art_pending()==1`), deduplicating repeated requests;
  on the due tick the deterministic RGB565 image is filled and
  `HUI_EV_ART(id=art, value=px)` is emitted. After that `hui_art(art, px)`
  returns the cached pixels. The per-size cache now has multiple slots (12x64,
  2x120, 2x240, 1x360) so several visible covers pending in one frame all
  become ready without starving each other (the UI copies pixels anyway).
  Immediate mode returns pixels synchronously and still emits no `HUI_EV_ART`
  (back-compatible). `art==0` or invalid px returns NULL. `hui_fake_set_art_unavailable(1)`
  forces NULL with no pending/event.
- **Lyrics**: `hui_lyrics_load(track)` returns HUI_OK, sets
  `hui_lyrics_pending()==1`, `hui_lyrics_count()==0`, and
  `hui_lyrics_line()` returns `HUI_ERR_NOENT`. On the due tick the 8
  deterministic lines are built and `HUI_EV_LYRICS(id=track, value=8)` is
  emitted. A newer load supersedes the old pending one. Invalid track still
  emits `HUI_EV_LYRICS(value=HUI_ERR_NOENT)` immediately and returns
  `HUI_ERR_NOENT`.
- **Track info**: `hui_get_playback().track_id` and `HUI_EV_TRACK` are
  immediate on `start_current_track` (play/list/next/prev/jump/remove). With
  delay > 0, `hui_get_track(current_id, out)` zeroes `out` and returns
  `HUI_ERR_BUSY` until the due frame after `HUI_EV_TRACK`, then returns
  `HUI_OK`. `hui_get_track()` for any other track id is immediate (list/row
  reads).
- **Other events**: `HUI_EV_STATE`, `QUEUE`, `QUEUE_END`, `VOLUME`, `SETTING`,
  `LIBRARY`, `SCAN` remain immediate.

### 1.2 Large library generator

`hui_fake_set_large_library(albums, songs)`:

- `(0, 0)` restores the seeded 56-track fake (6 albums/artists/genres, 7 folders,
  4 seeded playlists, seeded favourites/recent; rows unchanged).
- `albums` clamped 1..400, `songs` clamped 0..5000. `songs == 0` (or
  `hui_fake_set_empty_library(1)`) gives an empty library: 0 songs/albums/
  artists/genres/playlists, root `Music` folder with count 0.
- Effective albums = `min(albums, songs)`; songs are distributed contiguously
  across albums (so each nonempty album is a group). Artists = `min(effective
  albums, 64)`, genres = 10 fixed names. Titles/artist/album names and durations
  are generated deterministically from the index, with initial letters spread
  A..Z for the letter rail. `year`, `track_no` (position in album), `favorite`,
  `has_lyrics` (`ti % 5 == 0`, as default), art id = album id, and paths are
  coherent.
- IDs: tracks `1..songs`, albums `1001..1000+A`, artists `2001..`, genres
  `3001..`, folders `4001` (root Music) + `4002..4001+A` (album folders),
  playlists `5001..5004` (4 generated playlists, 16 tracks each max, indices
  within `0..songs-1`).
- Lists expose `lib_row` semantics up to the full active count (`hui_list_count`
  5000), arbitrary `first`/`n` (`hui_list_rows`), `hui_list_letter`, search
  (`hui_query.search` across title/artist/album), sorts (`NAME`, `NAME_DOWN`,
  `ADDED`, `ADDED_DOWN`) using `qsort` over the active entries (no fixed
  128-row cap; 5000-song open+sort measured ~milliseconds on host). Queue
  capacity raised to 5000 (`play_list` on row 4999 starts that song with queue
  count 5000); large scratch arrays are static (no 20 KB stack locals).
  Open list slots hold up to 5000 `ListEntry` (4 bytes each): ~160 KB BSS.
- Approximate fake BSS for worst-case generator + caches + lists: ~1.7 MB;
  seeded default touches only its active rows.

### 1.3 Empty library and scan running

- Empty library as above: `hui_list_ready()==1`, `hui_list_count()==0` for
  songs/albums/artists/genres/playlists; `hui_get_track()` returns
  `HUI_ERR_NOENT`; `hui_play()` returns `HUI_ERR_NOENT` (no crash).
- `hui_fake_set_scan_status(running, files, tracks, failed, folder)` sets
  `hui_scan_status` exactly and holds it (`g_scan_hold`) so ticks do not advance
  it; emits `HUI_EV_SCAN`. `hui_scan_cancel()` or a new status clears the hold.
  Normal `hui_scan(1)` clears hold and auto-progresses over the active track
  count, emitting `HUI_EV_SCAN` periodically and `HUI_EV_SCAN` + `HUI_EV_LIBRARY`
  with `running=0` at completion.

### 1.4 Fake statistics and power/reboot injection

- `hui_fake_reset_stats()` / `hui_fake_art_requests()`: counts valid
  `hui_art(art!=0, px in {64,120,240,360})` calls since reset, including cache
  hits (for large-list "did scrolling ask for covers already off screen"
  checks). Reset also happens in `hui_init()`.
- `hui_fake_set_power_result(rc)` controls `hui_power_off()` and
  `hui_reboot()` in the fake; default stays `HUI_ERR_UNSUPP` (back-compatible).
  Hosttest can set `HUI_OK` for confirm-sheet success or a negative error for
  the unavailable path.

## 2. Core adapter additions (no behavior change to core data path)

- `hui_list_ready()` reads the adapter's `OpenList.ready` set by `PL_EV_LIST`.
- `hui_art()` records `(art, px)` as pending when `pl_art()` returns NULL and
  clears it when `pl_art()` returns data or `PL_EV_ART` arrives;
  `hui_art_pending()` checks the table (64 entries).
- `hui_lyrics_load()` sets `g_lyrics_loading`; matching `PL_EV_LYRICS` clears
  it; failure clears it; `hui_lyrics_pending()` returns it.
- Fake test controls are no-ops (`hui_fake_delay_frames` / `hui_fake_art_requests`
  return 0). `hui_init`/`hui_shutdown` clear the pending tables/flags.
- Silent default unchanged; `app/core` API use unchanged.

## 3. Verification (exact commands/results)

Static/host only; nothing was run on device, no adb, no emulator, no flashing.
Only the pre-existing `halo_draw.cpp` `HALO_INLINE` warning in full builds.

### 3.1 Strict compiles (`-Wall -Wextra -Wpedantic -Werror`)

```text
$ clang++ -std=gnu++17 -Wall -Wextra -Wpedantic -Werror \
    -I app/halo/port/ui -c app/halo/port/ui/halo_ui_data_fake.cpp   -> HOST_FAKE_OK
$ clang++ -std=gnu++17 -Wall -Wextra -Wpedantic -Werror \
    -DHALO_UI_DATA_CORE_ADAPTER -I app/halo/port/ui -I app/core/include \
    -c app/halo/port/ui/halo_ui_data_core.cpp                       -> HOST_CORE_OK
$ zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 \
    -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Werror \
    -I app/halo/port/ui -c app/halo/port/ui/halo_ui_data_fake.cpp   -> MIPS_FAKE_OK
$ zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 \
    -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Werror \
    -DHALO_UI_DATA_CORE_ADAPTER -I app/halo/port/ui -I app/core/include \
    -c app/halo/port/ui/halo_ui_data_core.cpp                       -> MIPS_CORE_OK
```

Symbol parity on compiled objects: 86 `hui_*` defined in fake, 86 in core;
no missing/extra against `halo_ui_data.h`.

### 3.2 Fake smoke (throwaway temp harness, not in repo)

Ran default immediate library (56 songs/6 albums/root folder/track 1/art/lyrics),
delay=5 lists/art (3 concurrent covers)/lyrics/track info (`HUI_ERR_BUSY` zero →
OK), delay clamp 0..20, large 400/5000 library (counts, rows at 0/2500/4999,
search "Song 4999" → id 5000, letter A/Z, album/artist/genre/folder/playlist
coherence, play list row 4999 starts that track with count 5000, track info),
empty library (ready 0 counts, play NOENT), scan status hold/cancel, stale list
event drop on close (immediate and pending), stats, power result injection,
art unavailable:

```text
hui_r5_smoke: OK (0 failures)   (large library checks ~0.003-0.013 s host)
```

### 3.3 Full port builds (Hyperion via `third_party/remote/run`, nice -n 10)

```text
$ third_party/remote/run nice -n 10 env \
    HIBY_BUILD_DIR=.../scratchpad/claude/hibybuild-data-r5 \
    sh app/halo/port/build.sh all
build.sh: compiled 14 sources for host
build.sh: linked .../hibybuild-data-r5/host/halo_host
build.sh: compiled 14 sources for mips
build.sh: linked .../hibybuild-data-r5/mips/hibyui        # rc=0

$ third_party/remote/run nice -n 10 env HIBY_CORE=1 \
    CORE_OUT=.../scratchpad/claude/corewf/claude-hyp \
    HIBY_BUILD_DIR=.../scratchpad/claude/hibybuild-data-r5-core \
    sh app/halo/port/build.sh all
build.sh: compiled 13 sources for host
build.sh: linked .../hibybuild-data-r5-core/host/halo_host
build.sh: compiled 13 sources for mips
build.sh: linked .../hibybuild-data-r5-core/mips/hibyui  # rc=0
```

Both builds were run against the working tree including other round-5 agents'
current files; only the pre-existing `halo_draw.cpp` warning appeared. Not
run on device; host UI/hosttest behavior with the new controls is owned by
`halo-ui-round5` / `halo-hosttest-round5`.

## 4. Exact names for UI / hosttest

- Delay: `hui_fake_set_delay_frames(N)` (`hui_fake_delay_frames()`), N 0..20.
- Large: `hui_fake_set_large_library(400, 5000)`; default `(0, 0)`.
- Empty: `hui_fake_set_empty_library(1)` / `(0)`.
- Scan: `hui_fake_set_scan_status(1, files, tracks, failed, "/mnt/sd_0/Music")`.
- Art stats/bounds: `hui_fake_reset_stats()`, `hui_fake_art_requests()`.
- Power confirm: `hui_fake_set_power_result(HUI_OK)` or negative; default UNSUPP.
- Art unavailable: `hui_fake_set_art_unavailable(1)`.
- Readiness: `hui_list_ready(handle)`, `hui_art_pending(art, px)`,
  `hui_lyrics_pending()`.
- Event contract: `HUI_EV_LIST(id=handle, value=count)` when ready;
  `HUI_EV_ART(id=art, value=px)` after pixels cached; `HUI_EV_LYRICS(id=track,
  value=8)`; `HUI_EV_TRACK(id=track)` immediate with `track_id` set, track info
  busy for N frames after it.
