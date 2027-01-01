# halo-diagnostics — Diagnostics screen data module (item 2)

Owner: `halo-diagnostics` (round 2, claude message #454 item 2). Date: 2027-01-01.
Owned and written files (only these):

- `app/halo/port/ui/halo_diagnostics.h`
- `app/halo/port/ui/halo_diagnostics.cpp`
- `app/halo/port/reports/halo-diagnostics.md`

No git commit/push, no device/adb/USB/emulator/flashing, no LVGL, no Rockbox/GPL code,
no on-screen test controls, no pedometer/ebook. `~/hub/PopkaStudio`, `dumps/`, `emu/`,
`re/ghidra-proj/`, `.bus/`, `.env` untouched.

## 1. API (plain C, UI-neutral, header at `app/halo/port/ui/halo_diagnostics.h`)

```c
int  halo_diag_read(HaloDiagnostics *out);   // fill snapshot; returns # ok groups 0..6
void halo_diag_reset(void);                  // forget CPU/FPS deltas and window
void halo_diag_set_paths(const HaloDiagPaths *paths);   // host test fixture dirs/files
void halo_diag_set_clock(const HaloDiagClock *clock);   // host deterministic clocks
```

`HaloDiagnostics` groups (`app/halo/port/ui/halo_diagnostics.h`):

| Group | Fields (each value has an explicit ok flag) |
|---|---|
| battery | `battery_ok`; `battery_percent` 0..100 / -1; `battery_mv` / `battery_mv_ok`; `battery_status[16]` / `battery_status_ok`; `battery_charging` / `battery_charging_ok`; `battery_present` / `_ok`; `usb_online` / `_ok`; `vbus_mv` / `vbus_ok` |
| memory | `mem_ok`; `mem_total_kb`, `mem_avail_kb`, `mem_used_kb`, `mem_used_pct` |
| CPU | `cpu_ok`; `cpu_percent` 0..100 / -1; `cpu_cores`; `load_ok`, `load1/5/15` |
| frames/fps | `stats_ok`; `frames`, `clean_frames`, `dirty_frames`, `spans`, `drawn_pixels`, `presents`, `long_frames`; `display_stats_ok`; `display_presents`, `display_pixels`, `eof_timeouts`, `copy_ms`, `wait_ms`; `fps_ok`, `fps`, `loop_fps_ok`, `loop_fps`, `dirty_fps_ok`, `dirty_fps` |
| time | `uptime_ok`, `uptime_s`; `clock_ok`, `clock_unix` |

CPU % and FPS are deltas: the first `halo_diag_read()` primes counters, the second read
at least `HALO_DIAG_WINDOW_US` (200 ms) later produces values. A zero `/proc/stat`
delta or a missing provider stays `ok=false` / `-1.0f`, never a fake 0%. Reads within
the 200 ms window return the previous valid CPU%/FPS while frame counters stay live.
Call repeatedly while the Diagnostics screen is open (e.g. 250-1000 ms) or let the UI
poll; first call shows "unavailable" for CPU/FPS.

Formatting helpers (return length, NUL-terminate, print `"unavailable"` when unavailable):

- `halo_diag_format_percent(buf,n,ok,percent)` -> `87%`
- `halo_diag_format_voltage(buf,n,ok,mv)` -> `4.02 V`
- `halo_diag_format_status(buf,n,d)` -> `Charging` / `Discharging` / ...
- `halo_diag_format_mem(buf,n,d)` -> `28.5 / 55.9 MB`
- `halo_diag_format_cpu(buf,n,d)` -> `25%`
- `halo_diag_format_fps(buf,n,d)` -> `59.0 fps`
- `halo_diag_format_uptime(buf,n,d)` -> `1h 02m` / `3m 12s` / `2d 3h`
- `halo_diag_format_clock(buf,n,d)` -> `2027-01-01 00:00`
- `halo_diag_format_load(buf,n,d)` -> `0.42 0.31 0.25`

## 2. Sources and behaviour (observed in source / design)

- **Battery**: reads the CW2015 sysfs files directly through overridable paths:
  `battery/capacity`, `battery/voltage_now` (uV / 1000 -> mV), `battery/status`,
  `battery/present`, `usb/online`, `usb/voltage_now`. Default dirs
  `/sys/class/power_supply/{battery,usb}`; never `axp_battery`. This is the fallback
  path allowed by the task (same files as `halo_system`), with no link dependency on
  `halo_system.cpp` so the module links standalone.
- **Memory**: parses `/proc/meminfo` `MemTotal:` and `MemAvailable:`. When
  `MemAvailable` is absent (Linux 3.10.14 on this kernel), computes available as
  `MemFree + Buffers + Cached + SReclaimable` (no swap accounting; used = total - avail).
  Missing/unparseable MemTotal -> `mem_ok=false`.
- **CPU**: parses the `cpu` line of `/proc/stat` (`user..steal` sum = total,
  `idle + iowait` = idle) and computes `100*(dtotal-didle)/dtotal` from the previous
  200 ms+ sample. Counts `cpuN` lines for `cpu_cores`. `/proc/loadavg` gives
  `load1/5/15`. Zero/backwards delta -> unavailable.
- **FPS / frame stats**: calls the existing `halo_hiby_get_stats()` (`halo_hiby.h`) and
  `hiby_display_stats()` (`hiby_display.h`) when linked. `fps` is display presents
  delta/s, `loop_fps` is `HaloHibyStats.frames` delta/s, `dirty_fps` is
  `dirty_frames` delta/s. Weak default stubs in `halo_diagnostics.cpp` return zeros and
  set flags so a standalone build reports `stats_ok=false`/`fps_ok=false` (strong
  definitions in `halo_hiby.cpp` / display backend override them in the full port;
  verified linked host+mips).
- **Uptime/clock**: `/proc/uptime` first float -> whole seconds; wall clock via
  `CLOCK_REALTIME` (overridable) considered valid after 2025-01-01 UTC
  (`HALO_DIAG_CLOCK_VALID_MIN`, same as `halo_system`). `localtime_r` for formatting.
- **Host safety**: all reads are plain `open/read`/`fgets`-free small buffers, missing
  paths simply return false. Path overrides and deterministic clocks let host tests
  point at fixture files. Single-threaded UI use, no globals shared across threads.
- **No fake data**: e.g. unavailable battery -> `battery_percent=-1`,
  `battery_status="Unavailable"`, format helpers return `"unavailable"`.

## 3. Verification (run)

Direct compile (Warnings clean, no warnings emitted for this file):

```sh
c++ -std=gnu++17 -O2 -Wall -Wextra -I app/halo/port \
  -c app/halo/port/ui/halo_diagnostics.cpp -o <tmp>/diag_host.o
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -Wall -Wextra -I app/halo/port \
  -c app/halo/port/ui/halo_diagnostics.cpp -o <tmp>/diag_mips.o
```

Both exit 0. Full repo build:

```sh
./app/halo/port/build.sh all
```

Output: `build.sh: compiled 12 sources for host`, `build.sh: linked
app/halo/build/host/halo_host`; `build.sh: mips display source:
app/halo/port/hiby_display.c`, `build.sh: compiled 12 sources for mips`,
`build.sh: linked app/halo/build/mips/hibyui`; exit 0. Only pre-existing warning from
vendored `halo_draw.cpp` (`HALO_INLINE` redefined). Full build confirms the weak
diagnostics stubs are overridden by the strong `halo_hiby`/display definitions (no
duplicate-symbol errors).

Host functional tests (temporary files outside the repo, not committed):

- `test_standalone` (links only `halo_diagnostics.cpp`): `standalone: PASS (0 failures)`
  — fixture `battery/{capacity=87,voltage_now=4020000,status=Charging,present=1}`,
  `usb/{online=1,voltage_now=5000000}`, Linux-3.10-style `meminfo` without
  `MemAvailable` -> avail 28000/used 29212, then with `MemAvailable=30000` ->
  used 27212 (47%); `/proc/stat` delta -> 25%; identical stat -> unavailable;
  `/proc/loadavg`; `/proc/uptime` 3725 s -> `1h 02m`; clock 2027-01-01; missing
  fixture dirs -> all groups false and every formatter returns `"unavailable"`;
  `halo_diag_read(NULL)` returns 0.
- `test_providers` (adds strong fake `halo_hiby_get_stats` / `hiby_display_stats`
  overrides): `providers: PASS (0 failures)` — 59 presents/s, 60 frames/s, 30 dirty
  frames/s over a 1 s window, cached values inside a 50 ms re-read, frame counters
  live, `copy_ms`/`eof_timeouts` propagated.
- Same providers test under `-fsanitize=address,undefined`: PASS, exit 0.

Not done: no on-device run (static/host only per assignment); diagnostics screen
rendering belongs to `halo-music-ui-2`. Real-device `/proc/stat` change rate, CW2015
sysfs read cost and whether `MemAvailable` exists on this 3.10 kernel are inferred
from the kernel version/docs, not measured here.
