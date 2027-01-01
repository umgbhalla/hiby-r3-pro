# Proposal (unbuilt) — minimal PopkaStudio routing edits for a `hiby` board

PopkaStudio (`~/hub/PopkaStudio`) is read-only to this swarm; these are the edits that a **full upstream integration**
would need. Alternatively keep them in our repo's vendored copy (`app/halo/vendor/Halo/...`) and drive generation with
`build_sketch.py` (passport injected in memory, `studio.ROOT` redirected to a private copy of `tools/`).

## 1. `lib/Halo/src/halo_board.h` (lines 8-20)

Add before the P4/EMSCRIPTEN fallbacks:

```c
#elif defined(HALO_BOARD_HIBY)
#include "ports/hiby_r3pro/board.h"
```

Why: `Halo.h:28` includes `halo_board.h`; without a branch, `-DHALO_BOARD_HIBY` falls to
`__EMSCRIPTEN__/ESP32S3` (round AMOLED port) or `#error "Halo: no port for this board yet"`.

## 2. `firmware/PopkaWatch/hello.h` (lines 10-26, `#ifndef POPKA_BOARD` fallback)

Add:

```c
#elif defined(HALO_BOARD_HIBY)
#define POPKA_BOARD "hiby"
```

Why: `hello.h` falls back to compile-time defines only when `write_sketch(..., meta=None)` (no `POPKA_*` block in
`config.h`); a `meta={}` build writes `POPKA_BOARD "hiby"` directly.

## 3. Optional: `lib/Halo/src/ports/README.md` table row

| `hiby_r3pro` | HiBy R3 Pro, 360×480 (rectangular, XRGB8888 fb, Linux/MIPS) | `ports/hiby_r3pro/` |

## 4. Optional: `boards/hiby/board.json`

Copy `boards/hiby/board.json` from this proposal directory into `PopkaStudio/boards/hiby/`.

Consequences to be aware of (observed in `studio/studio.py`):
- `main()` builds the browser engine for every `BOARDS` entry unless `--build <id…>` filters (`studio.py:3419-3423`);
  it will try `engine/build.sh hiby build/hiby compact HALO_BOARD_HIBY` (`2023-2026`, `build.sh:19-25`) when Emscripten
  is available, so `ports/hiby_r3pro/board.h` must exist and compile under em++ too (identity `HALO_PX` is fine).
- `/api/flash` refuses when `"load": false` (`studio.py:3351`); `fqbn`/`chip` are therefore not required for HiBy.
- `BOARDS` is sorted by `"order"` (`2208-2209`); unknown board strings silently fall back to `BOARDS[0]` = `amoled175`
  (`2212-2213`) — always verify `known_board("hiby")` in headless runs.

## 5. No change needed

- `studio/engine/build.sh` passes arbitrary `ID ENGINE FONTS [DEFINE…]` and validates `FONTS` in
  `round|rect|compact|square` (`19-25`); `compact` is the class for this passport.
- `build_defines()` reads the passport `"defines"` (`studio.py:2708-2712`).
