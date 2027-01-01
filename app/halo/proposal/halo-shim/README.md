# halo-shim — PROPOSAL, UNBUILT

Static-analysis proposal for item 6 of `docs/halo-port/SWARM-BRIEF-2.md`.
Full rationale, evidence and open questions: `docs/halo-port/shim.md`.

Drop-in replacements for `~/hub/PopkaStudio/studio/engine/shim/` for a Linux/musl
HiBy R3 Pro build with `zig c++`:

| file | what it does |
|---|---|
| `Arduino.h` | real monotonic `millis/micros`, sleeping `delay`, stdout `Serial`, minimal Arduino `String`, `min/max`, pthread-backed FreeRTOS tasks, `heap_caps_*` and ESP-IDF helpers used by the sketch |
| `esp_timer.h` | `esp_timer_get_time()` from `CLOCK_MONOTONIC` (macro `HALO_SHIM_CLOCK` to switch to `CLOCK_BOOTTIME`) |
| `HaloClock.h` | system clock + `TZ` (no WiFi/SNTP), valid after 2025-01-01, inert `hclk_*` vars for non-Emscripten sketch paths |
| `Preferences.h` | same API, persisted to one file `/data/hibyui/halo.prefs` (env `HALO_PREFS` overrides), atomic temp+fsync+rename, plus `getString/putString` |
| `esp_partition.h` | compile fix (`DATA_SPIFFS`); null by default (no tracks), optional read-only file backing via `HALO_PART_FFAT` / `HALO_PART_SPIFFS` / `HALO_PART_FILE` |

Suggested compile flags (see `docs/halo-port/shim.md` §4):

```
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 \
  -std=gnu++17 -pthread \
  -I app/halo/proposal/halo-shim -I <PopkaStudio>/lib/Halo/src ...
```

Notes:
- Do **not** define `__EMSCRIPTEN__` on Linux; it selects wrong paths in the sketch/board.
- The Linux port's `halo_hiby.cpp` must **not** re-define `millis`, `micros`,
  `esp_timer_get_time`, `esp_random` or `Serial` (they are inline here). It still owns
  `halo_us`/`halo_ms` (virtual frame clock), `halo_command`, `halo_logf`, etc.
- Requires C++17 (inline variables / inline state). Not compiled on device or anywhere
  by this role; see the doc for the static checks performed.
