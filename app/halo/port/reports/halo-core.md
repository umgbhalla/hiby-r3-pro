# halo-core — assignment #3 item 2: halo_hiby.cpp main loop, bands, damage, timers, lifecycle

Role: `halo-core`. Owned files (only these modified):
- `app/halo/port/halo_hiby.cpp`
- `app/halo/port/halo_hiby.h`
- `app/halo/port/reports/halo-core.md`

Implemented against `docs/halo-port/ASSIGNMENT-3.md`, `render-model.md`, `PORT-SPEC.md` (with the
ASSIGNMENT-3 overrides from `docs/design/RENDERING-PRINCIPLES.md` and `UI-DESIGN-PRINCIPLES.md`):
measured panel 59-61 Hz, DMA 8.7 ms/frame, send-only 59 fps, one frame in flight, buffer 1 at
smem_len/2, 16-byte evdev records, touch ~33 Hz, wall-derived tick time. Static/host builds only:
nothing was run on the device, no adb/flashing, `~/hub/PopkaStudio` untouched.

## What is implemented

### 1. Entry points (`halo_hiby.h`, C linkage)

| Function | Purpose |
|---|---|
| `int halo_hiby_setup_app(void)` | Init display -> system -> input, `halo_music_ui_setup()`, then `halo_begin(app_update, app_draw, cfg)`; returns 0 / nonzero on failure. |
| `int halo_hiby_setup(void)` | Alias of `halo_hiby_setup_app()` for host mains. |
| `int halo_hiby_run(void)` | Frame loop until `halo_hiby_quit()`, SIGINT/SIGTERM or shutdown; returns 0 on clean quit, 1 if not started. |
| `int halo_hiby_main(void)` | `setup_app` + `run` + `shutdown` (what `main()` calls). |
| `int halo_hiby_frame(void)` / `int halo_hiby_frame_at(int64_t now_us)` | One frame iteration (clean = 0 bands, dirty = number of spans drawn); deterministic timestamp variant for host tests. |
| `int halo_hiby_command(const char *line)` | Dispatch `"name args"` through the command registry (same protocol as `web_command`). |
| `void halo_hiby_quit(void)` / `should_quit()` / `shutdown()` | Loop stop and idempotent teardown (input/system shutdown). |
| `halo_hiby_get_stats()` / `halo_hiby_reset_stats()` | Frames, dirty/clean frames, spans, pixels, presents, tick histograms 1..4, long frames, wake frames. |
| `halo_hiby_wall_us()`, `halo_hiby_clock_us()`, `halo_hiby_last_tick_us()` | Wall monotonic (same domain as touch) and virtual animation clock. |
| `halo_hiby_set_idle_ms()`, `halo_hiby_wake_at_us()` / `wake_in_ms()` | Idle sleep cap and optional animation-clock wake deadline. |

`main()` is defined in `halo_hiby.cpp` unless `-DHALO_HIBY_NO_MAIN` is given (host tests that supply
their own `main`).

App callback wiring (agreed with `halo_music_ui.h`):
`app_update(dt)`: consume `halo_hiby_key_take()` (if not a wake-only frame) -> `halo_music_ui_key(mask)`
-> `halo_music_ui_tick(dt)`. `halo_music_ui_tick()` itself calls `halo_finger_update()` first, so the
port does not double-call it. `app_draw()` -> `halo_music_ui_draw()`. `app_loop()` ->
`halo_music_ui_loop()`.

### 2. Halo ABI symbols defined here

`hb` (`HALO_TLS HaloBand`), `hf_finger_t`, `halo_damage`, `halo_damage_f`, `halo_damage_all`,
`halo_heavy` (no-op: no userspace scan-chase), `halo_us`, `halo_ms`, `halo_command` (96-entry
registry, update-or-append), `halo_quiet`, `halo_trace_on`, `halo_trace_put/name/pump`,
`halo_serial_binary`, `halo_logf`, `halo_begin`, `halo_loop`.

Owned by other port modules and only called here (no duplicate definitions):
- `halo_input.h`: `halo_touch_samples`, `halo_boot_click/long`, `halo_pwr_event`,
  `halo_hiby_key_take/keys_down`; plus `halo_input_init/shutdown/frame_tick/stats/now_us` and
  `halo_input_inject_boot/pwr`.
- `halo_system.h`: `halo_battery`, `halo_brightness`, `halo_display_on/is_on`, `halo_sleep`,
  `halo_woke/wake/asleep`, `halo_sleep_on_usb`, `halo_stay_awake`; plus
  `halo_system_init/tick/power_state/activity/shutdown/set_default_brightness`.
- `ui/halo_music_ui.h`: setup/tick/draw/loop/key.

Honest weak stubs in `halo_hiby.cpp` (overridden by any real strong implementation; currently only
needed for link of unused board APIs): audio (`halo_audio_begin` returns false = no sink,
`halo_audio_volume/get_volume` store 0..100, default 60), microphone/I2C/motion/steps/IMU (all
"no"), and weak fallbacks for battery/brightness/display-on if `halo_system.cpp` were absent.
No fake battery constants and no `axp_battery` accesses.

### 3. Damage -> band -> draw -> band_out (Halo contract)

- `HaloSpans dmg[HALO_BANDS]` (30 bands of 16 rows for 360x480), up to `HALO_SPANS=4` spans/band,
  48 px merge gap, `halo_spans_add`.
- `chords()` for the rectangle sets `chord_x0=0`, `chord_x1=359`, clears damage; round-only code
  is compiled out (`HALO_ROUND` undefined).
- Per frame: for each band snapshot `HaloSpans d = dmg[b]`, clear `dmg[b].n`, `halo_spans_sort(d)`;
  each span: even/odd expand (`&~1`, `|1`), clip to chord, skip empty; `hb = {band_buf, y, rows,
  x0, x1, 0, HALO_W}`; clear only `x0..x1` in each row of the 16-row scratch band; call `m_draw()`
  once per span; then `hiby_display_band(y, rows, x0, x1, band_buf, HALO_W)`.
- `band_out` is entirely behind `hiby_display.h`: `hiby_display.o` keeps the persistent XRGB8888
  shadow (180-degree fb orientation), converts/compares 565 pixels, and records per-kernel-buffer
  owed rows. `halo_hiby.cpp` never maps or writes `/dev/fb0` and keeps no second shadow.
- Clean frame (`bands == 0`): no `m_draw`, no `hiby_display_band`, no `hiby_display_present` /
  GET / START; `update(dt)` still runs so later damage can appear.
- One `hiby_display_present()` per dirty frame, only when `halo_display_is_on()`; a wake /
  `hiby_display_invalidate()` forces one full present even if the wake frame has 0 new spans.
- Display transitions: `sync_display_state()` compares `halo_display_is_on()` with the last seen
  state; off -> `hiby_display_sleep(1)`; on -> `hiby_display_sleep(0)` +
  `hiby_display_invalidate()` + force next present. (System's own off/on also calls
  sleep/invalidate; the calls are idempotent as confirmed by halo-system.)

### 4. Time step, clocks and timers (RENDERING-PRINCIPLES sections 5 and 7)

- Wall clock = `halo_input_now_us()` = raw `CLOCK_MONOTONIC` µs (same domain as evdev timestamps,
  `HaloTouchSample.t_us`, and input's host-test fake clock). `hf_finger_t = (uint32_t)(now - 15000)`
  (half of the ~30 ms GT9XX report; paired with the halo_ui extrapolation-cap patch).
- Tick quantisation from wall time: `ticks = (elapsed + 16667/2) / 16667`, clamped 1..4,
  `last_tick_us = now_us` (round to whole 1/60 s refreshes, drop remainder), `dt = ticks / 60.0f`.
  This is the RENDERING-PRINCIPLES/ASSIGNMENT-3 replacement for PORT-SPEC's floor+carry.
- Virtual animation clock `m_clock` starts 0 (board parity), advances `round(dt*1e6)` per updated
  frame; `halo_us()`/`halo_ms()` derive from it. Wall time never advances `m_clock`.
- `vt_paused` / `vt_steps` / `slowmo` / `clock fixed` implemented like `web_frame`; while paused
  `update` is skipped, render/loop still run; `step` runs one update per step; fixed clock uses
  `ticks=1`.
- `halo_hiby_run()` pacing: motion frames are paced by the display present path (blocking GET/EOF
  in `hiby_display.c`); if a present returns faster than the next 1/60 s boundary (host stub or a
  fast partial frame) the loop sleeps the remainder, capping at 60 fps and keeping animations
  wall-accurate. Idle frames sleep up to the idle cap (default 16 ms; >=50 ms when display off or
  pretend-asleep); `halo_hiby_wake_at_us()` shortens the wait toward an animation deadline.
  No busy spin; no GET/START when idle; SIGINT/SIGTERM set a quit flag (nanosleep retries on EINTR).
- Commands registered after `hu_begin()`: `pause`, `resume`, `step [n]`, `slow [x]`, `bright [n]`,
  `boot [long]`, `pwr [long]`, `redraw`, `clock fixed|real`, `log [off]`, `prof`, `battery`, `help`.
  `halo_loop()` pumps an optional `HIBY_CMD_FIFO` command FIFO non-blockingly and `halo_trace_pump`.

### 5. System / input integration (verified against landed headers + .cpp)

- `halo_hiby_setup_app`: `hiby_display_init()` -> `halo_system_set_default_brightness(cfg.brightness)`
  -> `halo_system_init()` -> `halo_input_init(cfg.touch)` -> `halo_music_ui_setup()` ->
  `halo_begin(app_update, app_draw, cfg)`. `halo_begin()` remains usable directly by a sketch
  (it runs the same idempotent `backend_init`).
- Per frame: `halo_input_frame_tick(now_us)` -> `halo_system_tick(0)` (consumes input wake bits,
  idle dim/off/standby, display restore, sets `halo_woke()`) -> detect input activity via
  `halo_input_stats()` deltas -> `halo_system_activity()` resets idle timers / wakes dim/off ->
  `hu_swallow_touch()` on touch wake and when waking from non-active power state -> update -
  render -> present -> `halo_music_ui_loop()` + `halo_loop()`.
- First touch/key while dimmed/off only wakes the screen: the waking touch is swallowed
  (`hu_swallow_touch`), and key edges on that wake frame are dropped before
  `halo_music_ui_key()` (UI-DESIGN-PRINCIPLES section 9).
- Display off still updates/renders the shadow, skips present (system holds presents and calls
  `hiby_display_sleep(1)`); wake invalidates and presents full.

## Verification (commands and output)

Build (host in-memory display + static mips device binary with the real `hiby_display.c`), using a
private build dir so concurrent agents' builds are not disturbed:

```sh
HIBY_BUILD_DIR=/private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo_final \
  ./app/halo/port/build.sh all
```

Output (tail):
```
build.sh: compiled 11 sources for host
build.sh: linked .../halo_final/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 11 sources for mips
build.sh: linked .../halo_final/mips/hibyui
```
`file .../mips/hibyui`: `ELF 32-bit LSB executable, MIPS, MIPS32 rel2 version 1 (SYSV),
statically linked, with debug_info, not stripped`. Only warning is the pre-existing
`HALO_INLINE` macro redefinition in vendored `halo_draw.cpp`; `-Wall -Wextra` on `halo_hiby.cpp`
produces no warnings from my file.

Host functional checks (temporary test drivers in the session temp dir, linked against the same
objects with `-DHALO_HIBY_NO_MAIN`; display uses `app/halo/port/host/hiby_display_host.c`,
system paths redirected to temp files):
- `core_test` — result `RESULT PASS` across: initial `halo_damage_all()` -> 30 bands / 1 present;
  clean frame -> 0 bands, 0 draw calls, no present, update still ran; partial damage (one band,
  one span) -> 1 draw call, red pixel in host fb, background preserved; tick histogram `k=1` at
  16.667 ms, `k=2` at 33.3 ms/26 ms, clamp 4 and `long_frames++` at 90 ms; pause/step/resume;
  display off -> no present and `hiby_display_sleep(1)`; display on -> invalidate + forced present
  with 0 new spans.
- `touch_test` — injected logical touch down/up through `halo_input_inject_touch_logical()`:
  `pressed=1 released=1 samples_frames=1` (verifies raw-monotonic `hf_finger_t` domain matches
  touch `t_us` and `halo_finger_update()` sees press/release).
- `app_test` (real `halo_music_ui` linked) — first frame 30 bands / 1 present, then clean frames
  with 0 bands and presents unchanged (`frame 1 bands=30`, `frame 2/3 bands=0`).
- `run_test` — `halo_hiby_run()` with idle music UI for ~200 ms: `frames=11 dirty=1 clean=10
  presents=1`, i.e. no busy spin and no extra presents while idle.

Not run: device/emulator/adb, real `/dev/fb0`, evdev hardware, audio output (audio is an honest
weak stub returning false in this milestone; music UI runs on fake data as assigned). Real
59-61 Hz pacing, display copy/wait times and the touch look-back need device verification.

## Notes / caveats

- The 16-byte raw evdev record and touch/key discovery live in `halo_input.cpp`; this file only
  consumes `halo_input_now_us()`/stats and injects command keys.
- The display shadow and per-buffer owed rows live in claude-owned `hiby_display.c`; this port
  calls only `hiby_display_init/band/present/invalidate/sleep` (no direct fb I/O, no
  `SET_SLEEP`/`FBIOPAN`, no `GET_EMPTY_BUF`/`START_DMA`).
- `halo_system_tick()` is called with `now_ms=0` (system's own monotonic clock) so idle timing
  stays independent of the frame timestamp used by host tests; `halo_hiby_frame_at()` uses the
  explicit timestamp for tick quantisation/touch look-back.
- Steady-30 fallback (running motion at k=2 when 60 fps does not hold) is not switched
  automatically; the round-to-refreshes clamp 1..4 implements the measured 59-61 Hz path. Tune on
  device if partial frames ever drop below ~50 fps.
- Audio is not implemented here (honest weak `halo_audio_begin` -> false, volume store); the
  assignment's music UI uses fake playback state. A real ALSA backend can provide strong
  definitions later without touching this file.
