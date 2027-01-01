# halo-core-build — core adapter + HIBY_CORE build mode (#508 item 5, #509)

Owner: `halo-core-build` (round 3). Files changed (only owned paths):

- `app/halo/port/ui/halo_ui_data.h`
- `app/halo/port/ui/halo_ui_data_fake.cpp`
- `app/halo/port/ui/halo_ui_data_core.cpp`
- `app/halo/port/build.sh`
- `app/halo/port/reports/halo-core-build.md` (this report)

Static/host only: no adb, no device, no emulator, no flashing. `app/core` was not
modified; its `build.sh` was only run with temp `CORE_OUT` to produce `libcore.a`
for link checks. No LVGL/Rockbox/GPL code; `~/hub/PopkaStudio`, `.env`, secrets,
`dumps/`, `emu/`, `re/ghidra-proj/` and `.bus/` were not modified. No commit/push.

## 1. Core adapter against current `player_api.h`

`halo_ui_data_core.cpp` (compiled with `-DHALO_UI_DATA_CORE_ADAPTER -I
app/core/include`) already matched the current `app/core/include/player_api.h`
and `core_types.h`/`settings_keys.h`: no missing, renamed or wrong APIs, types
or fields were found, and both host clang++ and mips zig c++ compile with
`-Wall -Wextra -Wpedantic -Werror` and no warnings from our files.

All 74 `hui_*` functions declared in `halo_ui_data.h` are defined by both
providers (verified with `nm -g --defined-only` on the compiled objects:
`header 74 / defined 74`, missing `[]`, extra `[]` for fake and core).

Added to the adapter (matching `player_api.h` exactly):

- `hui_lyrics_load(track)` -> `pl_lyrics_load(track)`; resets the cached line
  count, remembers `track`, returns the `pl_*` result. `pl_lyrics_load(0)`
  gives `CORE_ERR_ARG` (same numeric value as `HUI_ERR_ARG`).
- `hui_poll_event()`: on `PL_EV_LYRICS` for the currently loading track stores
  `value >= 0 ? value : 0` as the line count (value is the line count or a
  negative `CORE_ERR_*`); the event is still returned to the UI.
- `hui_lyrics_line(i, int64_t *ms, text, size)`: calls
  `pl_lyrics_line(i, int32_t *ms32, text, size)` and widens `ms32` to `int64_t`
  on `CORE_OK`; `ms` may be NULL (passes NULL to `pl_lyrics_line`). Return codes
  pass through unchanged (`CORE_OK`, `CORE_ERR_ARG`, `CORE_ERR_NOENT`,
  `CORE_ERR_STATE`). Input index/text/size checks are done by `pl_lyrics_line`.
- `hui_lyrics_count()` returns the cached count from the last matching
  `PL_EV_LYRICS` (0 after init/shutdown, on a failed load, or before the event is
  polled).
- `hui_art(art, px)` remains a direct pass-through to `pl_art(art, px)`.

`hui_init`/`hui_shutdown` clear the adapter lyric state alongside the list table.

## 2. Data API additions for round 3

### 2.1 Lyrics (`hui_lyrics_*`)

Header:

```c
int hui_lyrics_load(uint32_t track);            /* pl_lyrics_load */
int hui_lyrics_line(int i, int64_t *ms, char *text, size_t size);
int hui_lyrics_count(void);
```

Fake provider (`halo_ui_data_fake.cpp`):

- `hui_lyrics_load(track)` for a valid fake track (IDs 1..56) builds 8
  deterministic lines (`i * 12000` ms, `i = 0..7`; texts from 8 fixed
  templates with the track title substituted, max 127 chars), stores them,
  emits `HUI_EV_LYRICS` with `id = track`, `value = 8`, and returns `HUI_OK`.
  Works for every valid fake track (even where `hui_track.has_lyrics` is 0).
- Invalid/nonexistent track: clears the count, emits `HUI_EV_LYRICS` with
  `value = HUI_ERR_NOENT`, returns `HUI_ERR_NOENT`.
- `hui_lyrics_count()` returns 8 after a valid load, 0 initially or after a
  failed load.
- `hui_lyrics_line(i, ms, text, size)`: `HUI_ERR_ARG` for `i < 0`, NULL text or
  `size == 0`; `HUI_ERR_NOENT` for `i >= count`; else writes `*ms` (if non-NULL)
  and NUL-terminated text and returns `HUI_OK`.
- `hui_shutdown` and `hui_init` clear the lyric state.

### 2.2 Fake cover art (`hui_art`)

`hui_art(art, px)` in the fake provider now returns a deterministic RGB565
image for `px` in `{64, 120, 240, 360}` and any nonzero `art` id; `art == 0`
or any other `px` returns NULL. Pattern: pastel/dark diagonal stripes with a
bright 2 px border and an accent centre disc; colours are derived from `art`
(`r = art*73`, `g = art*151+64`, `b = art*199+128` mod 256), so different art
ids produce different images and the same `(art, px)` always produces the same
pixels. Static buffers: 64² + 120² + 240² + 360² = 205,696 pixels = 411,392
bytes BSS total (one buffer per size, rebuilt lazily when the art id changes for
that size). Pointer is valid until the next `hui_art` call for the same `px`.

To let the UI and hosttest exercise covers, fake rows/tracks now carry nonzero
`art` ids: track rows and `hui_get_track().art` use the album id
(`1001..1006`); album rows use the album id; artist/album-artist and genre rows
use their group id (`2001+`/`3001+`); folder rows use the album id for album
folders (root/plain folders use the folder id); playlist rows use the first
track's art id (or playlist id when empty). Fake `hui_get_track().has_lyrics`
and all other fake data remain unchanged.

## 3. `HIBY_CORE=1` build mode (`app/halo/port/build.sh`)

Default (`HIBY_CORE` unset/`0`) is unchanged: `halo_ui_data_fake.cpp` is
compiled and linked, `halo_ui_data_core.cpp` is the empty TU, no `app/core`
include path or library is used.

With `HIBY_CORE=1` (env) or `--core` (flag):

- `halo_ui_data_fake.cpp` is excluded from `collect_sources`.
- `-DHALO_UI_DATA_CORE_ADAPTER` and `-I $ROOT/app/core/include` are added to the
  C++ compile flags (so `halo_ui_data_core.cpp` is the active provider).
- `--compile-only` still works without any core library.
- Full link adds `libcore.a` after the port objects (plus existing `-lm` and
  `-pthread`). No extra libraries were needed.

Library discovery (without modifying `app/core`):

```text
CORE_OUT default = ${TMPDIR:-/tmp}/hiby-core   (same default as app/core/build.sh)
  host:  $CORE_OUT/plain/libcore.a   (falls back to $CORE_OUT/host/libcore.a,
                                      adding -fsanitize=address,undefined
                                      -fno-sanitize-recover=all for that variant)
  mips:  $CORE_OUT/mips/libcore.a

Overrides:
  HIBY_CORE_LIB=<path to libcore.a>       explicit library path
  HIBY_CORE_VARIANT=plain|host|mips       force a variant directory
  HIBY_CORE_SAN=1                         force sanitizer link flags
  HIBY_CORE_BUILD=1                       run app/core/build.sh <variant> into
                                          CORE_OUT when libcore.a is missing
```

If `libcore.a` is missing (and `HIBY_CORE_BUILD` is not 1), the build stops
before link with an actionable message, e.g.:

```text
HIBY_CORE=1: missing .../hiby-core/plain/libcore.a (build it:
CORE_OUT=.../hiby-core app/core/build.sh plain; or set HIBY_CORE_LIB=<libcore.a>
or HIBY_CORE_BUILD=1)
```

Typical use:

```sh
CORE_OUT=/tmp/hiby-core app/core/build.sh plain
CORE_OUT=/tmp/hiby-core app/core/build.sh mips
CORE_OUT=/tmp/hiby-core HIBY_CORE=1 ./app/halo/port/build.sh all
# or: HIBY_CORE_BUILD=1 HIBY_CORE=1 ./app/halo/port/build.sh all
```

## 4. Verification (exact commands and results)

All host/mips compile checks and links done statically; nothing was run on a
device. Only pre-existing warning observed: vendored `halo_draw.cpp` redefines
`HALO_INLINE`; no warnings from our files.

### 4.1 Direct strict compiles (host clang++, mips zig c++, `-Werror`)

```text
$ clang++ -std=gnu++17 -Wall -Wextra -Wpedantic -Werror \
    -I app/halo/port/ui -c app/halo/port/ui/halo_ui_data_fake.cpp
HOST_FAKE_OK
$ clang++ -std=gnu++17 -Wall -Wextra -Wpedantic -Werror \
    -DHALO_UI_DATA_CORE_ADAPTER -I app/halo/port/ui -I app/core/include \
    -c app/halo/port/ui/halo_ui_data_core.cpp
HOST_CORE_OK
$ zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 \
    -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Werror \
    -I app/halo/port/ui -c app/halo/port/ui/halo_ui_data_fake.cpp
MIPS_FAKE_OK
$ zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 \
    -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Werror \
    -DHALO_UI_DATA_CORE_ADAPTER -I app/halo/port/ui -I app/core/include \
    -c app/halo/port/ui/halo_ui_data_core.cpp
MIPS_CORE_OK
```

### 4.2 Fake provider smoke (throwaway temp harness, not in repo)

Checked `hui_art` non-null/pattern/determinism for 64/120/240/360, art-id
separation, NULL for `art=0`/invalid px, nonzero row/track art, lyrics
load/count/event/lines/error paths, and track 2 load:

```text
$ clang++ -std=gnu++17 -O2 -Wall -Wextra -Werror -I app/halo/port/ui \
    <temp>/hui_r3_smoke.cpp app/halo/port/ui/halo_ui_data_fake.cpp \
    -o <temp>/hui_r3_smoke && <temp>/hui_r3_smoke
hui_r3_smoke: 0 failures
```

### 4.3 Core library build (temp `CORE_OUT`, app/core unmodified)

```text
$ CORE_OUT=<temp>/hiby-core-build app/core/build.sh plain
== plain: 315 objects, 6 programs
$ CORE_OUT=<temp>/hiby-core-build app/core/build.sh mips
== mips: 315 objects, 6 programs
CORE_BUILD_RC=0
libcore.a sizes: plain 3,708,824 bytes; mips 18,176,348 bytes
```

### 4.4 Full port builds

Default fake path (`./app/halo/port/build.sh all`, exact command):

```text
build.sh: compiled 14 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
build.sh: compiled 14 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
EXACT_DEFAULT_ALL_RC=0
```

Host symbol check on the default build: fake `_hui_lyrics_load` is present and
`_pl_lyrics_load` is absent (core is not linked).

Core adapter path (`HIBY_CORE=1 ./app/halo/port/build.sh all`), using the
`plain`/`mips` libcore.a outputs placed at the default `$CORE_OUT` path (also
tested with explicit `CORE_OUT=<temp>/hiby-core-build` in a separate build dir):

```text
$ HIBY_CORE=1 ./app/halo/port/build.sh all
build.sh: compiled 13 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
build.sh: compiled 13 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
EXACT_CORE_ALL_RC=0
```

The core-mode host binary links `_pl_lyrics_load` and `_hui_lyrics_load` (adapter)
and contains no fake provider; the mips binary is a static MIPS32 rel2 ELF
(`file`: `ELF 32-bit LSB executable, MIPS, MIPS32 rel2 version 1 (SYSV),
statically linked, with debug_info, not stripped`). `--core --compile-only`
compiled 13 sources with no fake file and the verbose command showed
`-DHALO_UI_DATA_CORE_ADAPTER -I .../app/core/include` on the core TU.

Missing-lib behavior checked with `CORE_OUT=<empty temp> HIBY_CORE=1` host:
compile of 13 sources succeeds, then link exits 1 with the missing `libcore.a`
message above (no link gap remains when the library is present).

## 5. For `halo-music-ui-3`

- Lyrics: call `int rc = hui_lyrics_load(track_id);`, keep polling
  `hui_poll_event()`; wait for `HUI_EV_LYRICS` with matching `id` (`value` is
  line count or negative error), then `int n = hui_lyrics_count();` and read
  lines with `hui_lyrics_line(i, &ms, text, sizeof text)`. `ms` is `int64_t`
  (core API is `int32_t`; the adapter widens it). Fake lines are 8 deterministic
  lines at 0, 12000, ..., 84000 ms with the track title in each.
- Cover art: read `hui_track.art` / `hui_row.art`; call `hui_art(art, px)` with
  `px` 64/120/240/360 (otherwise NULL). Fake rows/tracks have nonzero art ids
  and return deterministic RGB565 covers at all four sizes, so rounded-corner
  drawing can be exercised on host and in fake builds. Draw/hold the pointer
  only until the next poll in core mode (fake: until the next `hui_art` call for
  the same `px`).
- Build: default remains fake data. For core data: build app/core to a `CORE_OUT`
  (`plain` for host, `mips` for mips), then
  `CORE_OUT=<dir> HIBY_CORE=1 ./app/halo/port/build.sh all` (or
  `HIBY_CORE_BUILD=1 HIBY_CORE=1 ...` to build core automatically).
