# halo-build report (assignment #3, item 1)

Owner: `halo-build`. Files written (only these paths owned/touched):
- `app/halo/port/board.h`
- `app/halo/port/build.sh` (executable)
- `app/halo/port/host/hiby_display.h`
- `app/halo/port/host/hiby_display_host.c`
- `app/halo/port/reports/halo-build.md`

No device/adb/USB/emulator/flashing used; no edits to `app/halo/vendor/`, `hiby_display.{h,c}`,
`app/test/`, `docs/design/`, or other agents' files. Nothing committed.

## 1. `board.h`

`app/halo/port/board.h` defines:

- `HALO_W 360`, `HALO_H 480`
- `HALO_PX(c) ((uint16_t)(c))` — identity little-endian RGB565, matching `HALO_PX_LE=1` asset generation
- `HALO_COMPACT 1`, `HALO_R3PRO 1`
- `HALO_CPU_MHZ 1000` (X1000E CCLK ~1008 MHz; profiler/bench math only)
- Deliberately does **not** define `HALO_ROUND`, `HALO_SQUARE`, `HALO_FAST_VEIL`; it `#error`s if any are
  predefined.
- Selected by `-DHALO_BOARD_HIBY`; derived by `halo_board.h`: `HALO_ROWS 16`, `HALO_BANDS 30`,
  `HALO_HOT` = `IRAM_ATTR __attribute__((noinline))`, `HALO_TLS` default `__thread`.

`build.sh` injects the following branch into a **staged copy** of
`vendor/Halo/src/halo_board.h` (the vendored copy is never edited):

```c
#elif defined(HALO_BOARD_HIBY)  // added by app/halo/port/build.sh (staged copy only)
#include "board.h"
```

Quoted `board.h` resolves through `-I app/halo/port`. If the branch already exists and references
`ports/hiby_r3pro/board.h`, `build.sh` copies our `board.h` to that staged path.

## 2. Host display stub

`app/halo/port/host/hiby_display.h` mirrors claude's now-landed `app/halo/port/hiby_display.h`
exactly (same `HIBY_W/H`, `HibyDisplayStats`, and all 8 functions: `init`, `band`, `present`,
`invalidate`, `backlight`, `sleep`, `stats`, `shadow`), plus host-only test accessors:

```c
const uint16_t *hiby_display_host_fb(void);        /* upright RGB565: fb[y*360 + x] */
int hiby_display_host_sleeping(void);
int hiby_display_host_backlight_level(void);
unsigned hiby_display_host_invalidates(void);
```

`app/halo/port/host/hiby_display_host.c` is a pure memory framebuffer (no device I/O):

- `hiby_display_init()` returns 0, clears the upright RGB565 `360x480` framebuffer and the
  180-degree-rotated XRGB8888 shadow, resets stats, marks dirty.
- `hiby_display_band(y, rows, x0, x1, rgb565, stride)`: rows `y..y+rows-1`, columns `x0..x1`
  inclusive, `rgb565` points at column 0 of row `y`, stride in pixels; clamps to 360x480, writes
  changed pixels into both the upright RGB565 fb and the rotated XRGB8888 shadow (same 565->888
  `HI`/`LO` LUT math as the real backend).
- `hiby_display_present()`: no-op while asleep or clean; increments `presents`, alternates
  `stats.index[0/1]`.
- `hiby_display_invalidate()`: marks dirty, counts invalidations.
- `hiby_display_sleep(on)`: `on=1` = display off/asleep, presents held back; returns previous
  asleep state (matches real backend).
- `hiby_display_backlight(level)` stores clamped 0..255; `stats()` copies stats;
  `shadow()` returns the rotated XRGB8888 buffer.

## 3. `build.sh`

Run from anywhere (paths resolve from the script):

```sh
app/halo/port/build.sh host    [--display=auto|host] [--compile-only]
app/halo/port/build.sh mips    [--display=auto|real|host] [--compile-only]
app/halo/port/build.sh all     [--display=auto|real|host] [--compile-only]
app/halo/port/build.sh smoke     # host smoke run + mips static smoke link
```

- **Host**: native `cc`/`c++` (`-std=gnu++17 -O2 -g -pthread`), always compiles/links
  `host/hiby_display_host.c` and puts `host/` before `port/` on the include path so
  `hiby_display.h` resolves to the stub. `--display=real` is rejected on host.
- **Mips**: `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 -std=gnu++17 -pthread`
  (C files via `zig cc` same target/cpu `-static -O2`). Include order: shim, staged
  `Halo/src`, `port/host` only if stub chosen, `port`, `port/ui`, `port/assets`. Defines
  `-DHALO_BOARD_HIBY -DHALO_R3PRO -Wno-unknown-pragmas -Wno-ignored-pragmas`.
- **Display selection (mips)**: `auto` (default) uses the real `app/halo/port/hiby_display.c`
  when it and `hiby_display.h` exist; otherwise falls back to `host/hiby_display_host.c`.
  Force with `--display=host`/`HIBY_DISPLAY_SRC=host` or `--display=real`/`HIBY_DISPLAY_SRC=real`
  (`real` errors if the file is missing). Host always uses the stub.
- **Sources**: the five vendored Halo core files (`halo_draw.cpp`, `halo_ui.cpp`,
  `halo_list.cpp`, `halo_nav.cpp`, `halo_roll.cpp`) from the staged tree + every existing
  `.cpp/.cc/.c` under `app/halo/port` (recursive; `host/`, `patches/`, `reports/`,
  `hosttest*/`, `test*/`, `tools/`, `verify_*`, `*_test.*`, `test_*` excluded) + the selected
  display source. `HIBY_EXTRA_SOURCES` appends extra files.
- **Patches**: each build copies `app/halo/vendor` into
  `$HIBY_BUILD_DIR/stage/<target>/app/halo/vendor` (never edits the repo vendor tree), then
  applies every `app/halo/port/patches/*.patch` / `*.diff` in name order with strip-prefix
  auto-detection (`-p0..-p7` against staged roots; current patchset's `a/app/halo/vendor/...`
  paths match `-p1` from `$STAGE`). Then the board branch is added if absent.
- **Shim**: include path is the staged `vendor/shim`. Because the in-repo `vendor/shim` is still
  the browser shim, `build.sh` copies `app/halo/proposal/halo-shim/*.h` into the staged
  `vendor/shim` (with a note) until `vendor/shim` itself is updated to the Linux shim; override
  with `HIBY_SHIM_DIR`.
- **Outputs**: `app/halo/build/host/halo_host`, `app/halo/build/mips/hibyui` (override with
  `HIBY_BUILD_DIR`). `HIBY_VERBOSE=1` echoes every command. The two targets use separate stage
  and object directories, so host and mips builds may run concurrently.

### Measured facts / corrections reflected

Per assignment addendum and RENDERING-PRINCIPLES §10 (PORT-SPEC corrections noted there):
PORT-SPEC §3.3 present path is replaced by RENDERING-PRINCIPLES §5 (shadow diff, per-buffer owed
rows, 32-byte aligned grouped stores, wait for EOF after GET/copy and before START, never START
while a transfer is unfinished); PORT-SPEC §3.4 `struct input_event` is 16 bytes, not 24.
Facts treated as current: panel 59–61 Hz; DMA 8.7 ms/frame; send-only 59 fps; 60 fps reachable;
full fb copy musl `memcpy` 58 ms vs 8-word grouped stores 8.8 ms; fb buffer 1 at
`smem_len/2 = 692224` (not 691200); kernel queue is not FIFO / one transfer in flight;
`axp_battery` sysfs values are constants (not used); touch ~33 Hz; musl `sched_setscheduler`
ENOSYS; no inotify/swap; GET_EMPTY_BUF leak hang is uninterruptible (alarm guard useless; try
START_DMA at startup). Build uses the real `hiby_display.c` for mips; no build-time device access.

## 4. Verification (commands and outputs)

All commands from `/Users/zeus/hub/hiby-r3-pro`. `app/halo/build/` is build output only.

### 4.1 Smoke: board macros + host stub runtime + mips static smoke link

```sh
$ ./app/halo/port/build.sh smoke
  patch 0001-thick-arc-edge.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/smoke)
  patch 0002-utf8-overread.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/smoke)
  patch 0003-light-text-gamma.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/smoke)
  patch 0004-damage-gaps-whole-px.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/smoke)
build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage
build.sh: running /Users/zeus/hub/hiby-r3-pro/app/halo/build/smoke/smoke_host
smoke: ok HALO_W=360 HALO_H=480 HALO_BANDS=30 HALO_PX=identity host-stub=ok
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/smoke/smoke_mips (static mips)
$ echo $?
0
```

The smoke TU static-asserts `HALO_W/H/COMPACT/R3PRO/CPU_MHZ/ROWS/BANDS`, `HALO_PX` identity,
absence of `HALO_ROUND/SQUARE/FAST_VEIL`, and exercises `halo_565`, `band` clamping/copy,
rotated shadow white=0xFFFFFF, `present` dirty/clean, `invalidate`, `sleep` hold-back and
`backlight` via the host stub.

```sh
$ file app/halo/build/smoke/smoke_mips
app/halo/build/smoke/smoke_mips: ELF 32-bit LSB executable, MIPS, MIPS32 rel2 version 1 (SYSV), statically linked, with debug_info, not stripped
```

### 4.2 Host compile-only: patched staged vendor core + existing port sources

```sh
$ ./app/halo/port/build.sh host --compile-only
  patch 0001-thick-arc-edge.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/host)
  patch 0002-utf8-overread.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/host)
  patch 0003-light-text-gamma.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/host)
  patch 0004-damage-gaps-whole-px.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/host)
build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage
.../staged/Halo/src/halo_draw.cpp:612:9: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined]
.../staged/Halo/src/Halo.h:722:9: note: previous definition is here
1 warning generated.
build.sh: compiled 7 sources for host
build.sh: compile-only: /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/obj
```

7 = 5 vendored Halo core files + `assets/halo_assets.cpp` + `host/hiby_display_host.c`
(`assets/verify_assets.cpp` correctly excluded as a standalone test with its own `main`).

### 4.3 Mips compile-only: real `hiby_display.c` linked into the build surface

```sh
$ ./app/halo/port/build.sh mips --compile-only
  patch 0001-thick-arc-edge.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/mips)
  patch 0002-utf8-overread.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/mips)
  patch 0003-light-text-gamma.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/mips)
  patch 0004-damage-gaps-whole-px.patch (-p1 in /Users/zeus/hub/hiby-r3-pro/app/halo/build/stage/mips)
build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage
build.sh: mips display source: app/halo/port/hiby_display.c
.../staged/Halo/src/halo_draw.cpp:612:9: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined]
.../staged/Halo/src/Halo.h:722:9: note: previous definition is here
1 warning generated.
build.sh: compiled 7 sources for mips
build.sh: compile-only: /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/obj
$ echo $?
0
```

7 = 5 staged patched Halo core files + `assets/halo_assets.cpp` + real `hiby_display.c`
(compiled with `zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static`).

### 4.4 Mips fallback to host stub (`--display=host` / `HIBY_DISPLAY_SRC=host`)

```sh
$ HIBY_DISPLAY_SRC=host ./app/halo/port/build.sh mips --compile-only
...
build.sh: mips display source: app/halo/port/host/hiby_display_host.c (stub; HIBY_DISPLAY_SRC=host)
...
build.sh: compiled 7 sources for mips
build.sh: compile-only: /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/obj
```

### 4.5 Full application link

At the time of the final verification run, `halo_hiby.cpp`, `halo_input.cpp`, `halo_system.cpp`
and `ui/halo_music_ui.cpp` had not landed yet, so the normal link (`build.sh host`/`mips`)
compiles all current sources but stops at link with undefined port symbols (`halo_us`, `halo_ms`,
`hb`, `hf_finger_t`, `halo_trace_on`, `_main`, etc.). The script compiles those sources
automatically as soon as they land; re-run `./app/halo/port/build.sh all` (or `host --compile-only`
/ `mips --compile-only`) after the rest of the swarm writes them. No changes to `build.sh` are
needed for them; include dirs already cover `port`, `port/ui`, `port/assets`.

```sh
$ ./app/halo/port/build.sh host
...
ld: symbol(s) not found for architecture arm64
clang++: error: linker command failed with exit code 1 (use -v to see invocation)
build.sh: command failed (1): c++ ... -o /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
```

### 4.6 Incremental landing check (halo_system.cpp + halo_input.cpp)

After `halo_system.cpp` and `halo_input.cpp` landed they were picked up automatically:

```sh
$ ./app/halo/port/build.sh host --compile-only
...
/Users/zeus/hub/hiby-r3-pro/app/halo/port/halo_system.cpp:789:38: warning: address of function 'hu_swallow_touch' will always evaluate to 'true' [-Wpointer-bool-conversion]
build.sh: compiled 8 sources for host          # at the moment halo_system.cpp landed (before halo_input.cpp)
build.sh: compile-only: /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/obj

$ ./app/halo/port/build.sh mips --compile-only
...
build.sh: mips display source: app/halo/port/hiby_display.c
...
/Users/zeus/hub/hiby-r3-pro/app/halo/port/halo_system.cpp:789:38: warning: address of function 'hu_swallow_touch' will always evaluate to 'true' [-Wpointer-bool-conversion]
build.sh: compiled 9 sources for mips          # vendor 5 + assets + system + input + real hiby_display.c
build.sh: compile-only: /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/obj
```

(These warnings are in other agents' sources and do not fail the build.)
