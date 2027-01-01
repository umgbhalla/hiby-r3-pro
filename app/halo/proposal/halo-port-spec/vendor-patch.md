# PROPOSAL, UNBUILT — vendored Halo routing patch (our repo only)

`~/hub/PopkaStudio` is read-only. Apply these changes to **our copy** under `app/halo/vendor/`.

## 1. `app/halo/vendor/Halo/src/halo_board.h`

Add before the P4/EMSCRIPTEN fallbacks (lines 8-20):

```c
#elif defined(HALO_BOARD_HIBY)
#include "ports/hiby_r3pro/board.h"
```

## 2. `app/halo/vendor/Halo/src/ports/hiby_r3pro/board.h`

Copy `app/halo/proposal/halo-port-spec/board.h` there.

## 3. `app/halo/vendor/shim/`

Replace the web shim files with `app/halo/proposal/halo-shim/`:
`Arduino.h`, `esp_timer.h`, `HaloClock.h`, `Preferences.h`, `esp_partition.h`.

## 4. `app/halo/vendor/Halo/src/ports/README.md` (optional)

Add a table row: `hiby_r3pro | HiBy R3 Pro, 360x480 rect, Linux/MIPS XRGB8888 fb | ports/hiby_r3pro/`.

No edits to `~/hub/PopkaStudio` at any time.
