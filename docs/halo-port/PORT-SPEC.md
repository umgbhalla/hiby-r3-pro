# Halo → HiBy R3 Pro port specification (item 11 synthesis)

Role: `halo-port-spec`. Date: 2027-01-01. **Static synthesis only**: no device/adb/USB/emulator, no build on
device, no firmware run; `~/hub/PopkaStudio` was read only and never modified. This document is the
implementation contract for `claude` to build `ports/hiby_r3pro` + `halo_hiby.cpp` and the HiBy music sketch.

Sources synthesised (all under `docs/halo-port/` unless noted):
`render-model.md`, `draw-primitives.md`, `ui-items.md`, `lists-nav-roll.md`, `port-contract.md`, `shim.md`,
`hw-port-reference.md`, `apps-inventory.md`, `build-pipeline.md`, `fonts-assets.md`,
`docs/design/RE-FINDINGS.md`, `docs/design/MEASURED-DISPLAY.md`, `docs/design/ARCHITECTURE.md`,
`docs/re/k01-lcdc.md`, `k03-te-vsync.md`, `k05-pcm-dma.md`, `k07-es9218.md`, `k09-alsa-mixer.md`,
`k12-cw2015.md`, `k13-touch.md`, `k14-keys.md`, `p32-fb-backend.md`, `p33-touch-input.md`, `p36-alsa-gain.md`,
`p43-power.md`, plus a read-only check of `app/halo/vendor/`, `app/player/port/`, `app/test/fbtest.c`,
`docs/design/research/damage-present.md`, and the existing proposal dirs under `app/halo/proposal/`.

Confidence labels: **[measured]** = device-measured (MEASURED-DISPLAY.md), **[obs]** = read in source /
decompiled binary / repo docs, **[prop]** = proposal/decision in this spec, **[open]** = needs device
measurement or owner decision (listed in §8).

Proposal skeletons (unbuilt, clearly marked): `app/halo/proposal/halo-port-spec/`
(`board.h`, `halo_hiby_keys.h`, `halo_hiby.cpp`, `build.sh`, `README.md`, `vendor-patch.md`).

---

## 0. TL;DR — decisions in this spec

| Topic | Decision |
|---|---|
| Board | `HALO_W 360`, `HALO_H 480`, `HALO_PX(c) ((uint16_t)(c))` identity RGB565, `HALO_COMPACT 1`, **no** `HALO_ROUND`, **no** `HALO_SQUARE`, **no** `HALO_FAST_VEIL` v1, `HALO_CPU_MHZ 1000`, `HALO_TLS` default `__thread` (try local-exec if needed). |
| Board selection define | `-DHALO_BOARD_HIBY` (requires one branch line in the **vendored** `halo_board.h`; PopkaStudio stays untouched). Add `-DHALO_R3PRO` for sketch layout branches. |
| Rendering | Halo 565 band scratch (`16*360` uint16) → per damaged span: clear black → `m_draw()` → convert 565→`0x00RRGGBB` → write into a cached **fb-oriented 32-bit shadow** (691200 B) at `(359-x, 479-y)`; mark the rotated span in **per-buffer owed damage for both kernel buffers**. |
| Present | One `GET_EMPTY_BUF (0x80044660)` + copy owed spans → `START_DMA (0x80044661)` per damaged frame, signals blocked across GET..START, alarm guard. Never call `SET_SLEEP 0x80044620`, never `0x80044630`; never read back fb memory; `fbbase[1] = map + 692224` (0xA9000), **not** `+691200`. Clean frame = no GET/START, no present. |
| Pacing | 60 Hz logical tick quantised from wall time (`ticks=floor(elapsed/16667µs)` clamped 1..4, `dt=ticks/60`), exactly like `web_frame`; when damaged the blocking GET naturally caps at **~40 Hz partial** [measured 40.5]. Idle = timerfd/poll at 16.7 ms tick; no busy spin. `halo_us/ms` = virtual `m_clock` (starts 0, advances by `dt`); wall `CLOCK_MONOTONIC` µs is used for `esp_timer_get_time()`, touch `t_us`, `hf_finger_t`. |
| Touch | Single input thread polls evdev devices; finds touch by `EVIOCGUNIQ == "main_ts"`; parses raw 16-byte records; `BTN_TOUCH` + `ABS_MT_POSITION_X/Y` (plus fallback `ABS_X/Y` for ST variants); maps raw→logical with 180° flip `clamp(360-x)` / `clamp(480-y)` to match the rotated pixels (compile-time switch to disable if device tap test says otherwise); 8-sample newest-first ring; lift/timeout clears ring; optional stationary repeats. |
| Keys | `gpio-keys` Power 116 → `HALO_PWR_CLICK`/`HALO_PWR_LONG` (1.5 s hold, port-timed); Previous 165 → Halo BOOT (`halo_boot_click` on press, `halo_boot_long` at 1000 ms hold); `adc_key` PlayPause 164 / Next 163 / Vol+ 115 / Vol− 114 → HiBy extension bitmask `halo_hiby_key_take()` (input emits intents only; never writes mixer). |
| Display / backlight | sysfs `/sys/class/backlight/pwm-backlight.0/brightness`; stock 0..100 → `trunc(x/100*241)+14`; `halo_display_on(false)` = backlight 0 + suppress presents (panel GRAM holds image); **never SET_SLEEP**. |
| Battery | sysfs `/sys/class/power_supply/battery/{capacity,voltage_now,status,present}` + `/sys/class/power_supply/usb/online`, cached 2 s; unknown fields 0, never fake constants. |
| Audio | `HaloAudioFill` mono int16 callback runs on a dedicated pthread feeding ALSA card0/dev0 stereo S16_LE at **44100 Hz** (2× exact upsample from Halo's 22050; any rate < 32 kHz must be resampled; avoid 64000); mixer via `controlC0` controls `Left/Right Playback Volume` (0..255, **0 = loudest**), `Digital Filter`; map Halo 0..100 → attenuation, re-apply both volumes before start and after any port switch; never switch port during playback. Use vendored tinyalsa (or raw ALSA ioctls). |
| Startup / main | `halo_hiby.cpp` provides `main()` calling `extern void setup()` then the frame loop calling `loop()`; `halo_begin()` initialises fb/touch/keys/backlight, `chords()`, commands, `hu_begin()`, `halo_damage_all()`; returns false on failure. |
| Build | `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 -std=gnu++17 -pthread` with `-I` shim before Halo, `-I` Halo src, `-I` sketch, `-DHALO_BOARD_HIBY -DHALO_R3PRO`; exact command and file list in §5. |
| Assets | Vendor `halo_assets.py` + `tools/fonts` into `app/halo/tools/` (never run PopkaStudio's copy in place; it writes previews/downloads into PopkaStudio). Run `HALO_PX_LE=1 python3 -I app/halo/tools/halo_assets.py app/halo/sketch` over a hand-written `assets/halo.conf` (start from `app/halo/proposal/halo-fonts-assets/halo.conf`). |

---

## 1. `board.h` for `hiby_r3pro`

File to install (in our vendored Halo copy): `app/halo/vendor/Halo/src/ports/hiby_r3pro/board.h`.
Exact content is in `app/halo/proposal/halo-port-spec/board.h`; the normative values:

```c
// ports/hiby_r3pro/board.h  (Halo port contract: lib/Halo/src/ports/README.md)
#pragma once

// Logical upright screen. Measured fb is 360x480 XRGB8888, stride 1440; panel link RGB565.
#define HALO_W 360
#define HALO_H 480

// Native little-endian RGB565 in band buffers. The port converts 565 -> 0x00RRGGBB in software.
// MUST match the asset generator: run halo_assets.py with HALO_PX_LE=1 (no byte swap) and
// the studio passport "px":"le". Round/AMOLED boards use __builtin_bswap16; do not mix.
#define HALO_PX(c) ((uint16_t)(c))

// Small rectangular layout class for PopkaWatch-style sketches (RK(v)=0.7, compact fonts).
// Do NOT define HALO_ROUND (round-only nav/pager/face paths) or HALO_SQUARE (360 != 480).
#define HALO_COMPACT 1

// Sketch-side layout discriminator for our own 360x480 music/volume layout branch.
#define HALO_R3PRO 1

// X1000 CCLK ~1008 MHz (docs/re/k20-clocks.md); used only in profiler/bench log math.
#define HALO_CPU_MHZ 1000

// HALO_TLS: halo_board.h defaults to `__thread` (Halo.h declares extern HALO_TLS HaloBand hb).
// Zig static musl mipsel supports TLS; keep the default first. If linking TLS fails, override:
//   #define HALO_TLS __thread __attribute__((tls_model("local-exec")))
// Only if the port is strictly single-threaded for hb/damage may HALO_TLS be empty (not default).
```

Compile-time facts derived by `halo_board.h` (do not redefine):
`HALO_ROWS 16`, `HALO_BANDS ((480+15)/16) = 30`, `HALO_HOT IRAM_ATTR __attribute__((noinline))`,
`HALO_SPANS 4` (default in `halo_spans.h`), `HALO_SPAN_GAP 48`.

Defines that must **not** be set for the HiBy firmware build:
`HALO_ROUND`, `HALO_SQUARE`, `HALO_P4_TALL`, `__EMSCRIPTEN__`, `ES8311/ES7210` audio boards,
`HALO_SD_MOSI/SCK/MISO/CS`, `HALO_WIFI_KEEP`, and v1 `HALO_FAST_VEIL` (if defined later the port must
provide `void halo_fast_veil(uint16_t *p, int n, uint16_t color, int A)`; skip it initially so the generic
dithered path in `halo_draw.cpp` is used, exactly like web without the define).

Routing (one line in **our** vendored copy, not PopkaStudio):
`app/halo/vendor/Halo/src/halo_board.h` add before the P4/EMSCRIPTEN fallbacks:
```c
#elif defined(HALO_BOARD_HIBY)
#include "ports/hiby_r3pro/board.h"
```
The vendored tree at `app/halo/vendor/Halo/src` currently matches `~/hub/PopkaStudio/lib/Halo/src`
byte-for-byte and has no such branch; patch the vendored copy (or shadow a copy of the Halo sources in
`app/halo/src/halo/`). Do not edit `~/hub/PopkaStudio`.

---

## 2. Port architecture, files, threads, lifecycle

### 2.1 Files (all in this repo)

```
app/halo/
  vendor/Halo/src/                 # read-only mirror copy of PopkaStudio lib/Halo/src (already present)
    halo_board.h                   # add HALO_BOARD_HIBY branch
    ports/hiby_r3pro/board.h       # new (proposal board.h)
    Halo.h halo_draw.cpp halo_ui.cpp halo_list.cpp halo_nav.cpp halo_roll.cpp
    halo_spans.h halo_internal.h
  vendor/shim/                     # currently the OLD web shim; replace contents with proposal shim
  src/
    halo_hiby.cpp                  # this spec's function-by-function implementation
    halo_hiby_keys.h               # media-key extension API (proposal header)
    hiby_sketch*.cpp/.h            # minimal music sketch (item 8) or adapted PopkaWatch subset
  tools/
    halo_assets.py                 # vendored copy + fonts/ (OFL) from PopkaStudio tools (read-only source)
  sketch/
    assets/halo.conf               # hand-written HiBy font config
    src/halo_assets.{h,cpp}        # generated by halo_assets.py
  build/                           # generated objects/binary/previews (gitignored)
```
Shim: `app/halo/vendor/shim/{Arduino.h,esp_timer.h,HaloClock.h,Preferences.h,esp_partition.h}` must be
replaced by the item-6 proposal (`app/halo/proposal/halo-shim/*`) — the current vendor copy is the browser
shim (no real `millis`, no `String`, tasks are no-ops so `halo_audio_begin` would never be called by
`sound.h`). Either copy proposal files over `vendor/shim/` or put `-I app/halo/proposal/halo-shim` first.
The port must **not** also define `millis`/`micros`/`esp_timer_get_time`/`esp_random`/`Serial` if the proposal
shim is used (they are inline there); see §4.4.

### 2.2 Threads

- **Main/frame thread** (the `main()` thread): `setup()` → frame loop (§3.3). Owns `dmg[]`, `hb`, `band_buf`,
  `shadow`, `owed[2]`, `m_clock`, `m_update`/`m_draw` calls, present ioctls, backlight/display writes, battery
  cache, command dispatch from the sketch loop. Only this thread calls `halo_damage*` (from `update`,
  `draw`, commands) and `m_draw`.
- **Input thread** (pthread): polls evdev fds (`poll()` with timeout 50 ms) for touch (`main_ts`), `adc_key`,
  and `gpio-keys`; maintains the touch ring (mutex), key edge state, hold timers, wake flags. It never
  calls Halo core, never draws, never touches fb/ALSA mixer (invariant S13: input emits intents only).
- **Audio thread** (pthread, started lazily by `halo_audio_begin`): tinyalsa PCM write loop calling the
  sketch's `HaloAudioFill` mono callback, resampling to 44.1 kHz stereo S16_LE. Only this thread owns the
  PCM device handle; `halo_audio_volume` is the only mixer writer (port helper called from frame/sketch
  thread, guarded by an audio mutex).
- No helper/second render core (`cfg.two_cores` ignored ≈ false); single MIPS core ~1 GHz.

### 2.3 Startup (`halo_begin`) and `main`

`halo_hiby.cpp` defines `int main(int, char**)` (unless a separate `main.cpp` owns it):
```cpp
extern void setup(); extern void loop();
int main() { setup(); halo_hiby_run_loop(); return 0; }
```
`halo_begin(update, draw, cfg)` steps:
1. Store `m_update=update`, `m_draw=draw`, `cfg`, `brightness=cfg.brightness`, `disp_on=true`.
2. Open `/dev/fb0` O_RDWR; `FBIOGET_VSCREENINFO` + `FBIOGET_FSCREENINFO`; assert `xres==360`,
   `yres==480`, `bits_per_pixel==32`, `line_length==1440`, `smem_len>=2*691200` (expect 1384448); abort
   (`return false`, log) on mismatch. `mmap(NULL, fx.smem_len, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)`.
   `buf_bytes = fx.smem_len / 2` (aligned down `& ~3`; expected 692224 = 0xA9000);
   `fbbase[i] = (uint8_t*)map + ((buf_bytes * i) & ~3)`.
3. Allocate/zero `shadow` (691200 B, cached RAM), zero `owed[2][30]`, `valid[0]=valid[1]=false`;
   `chords()` (rect: all bands full width, `dmg[b].n=0`); `halo_damage_all()`.
4. Start input thread: discover/open touch by `EVIOCGUNIQ=="main_ts"` and keys by `EVIOCGNAME`
   (`adc_key`, `gpio-keys`); if fb ok but touch missing, continue with touch absent (log) only if
   `cfg.touch==false`, else `return false` so supervisor can fall back.
5. Load initial backlight mapping and write `cfg.brightness` (unless 0); `m_clock=0`; initialise wall
   clock anchor; `hu_begin()` (creates springs, registers core commands, calls `halo_trace_name`);
   register port commands (§3.9); `halo_damage_all()`; log `halo: started (hiby r3pro ...)`.
   (Order mirrors `halo_web.cpp:386-434`; `hu_begin` after `chords`.)
6. Return true. Audio is **not** started here; the sketch starts it via `halo_audio_begin`.

---

## 3. `halo_hiby.cpp` — function-by-function specification

All Halo core files (`halo_draw/ui/list/nav/roll.cpp`) are compiled unchanged. The port implements the board
half (the `halo_web.cpp` + `ports/esp32_common` equivalent). Symbols split:

- **Defined by Halo core (do NOT define in port):** all `halo_draw` primitives, `halo_item_commit/draw`,
  `halo_view_commit`, `halo_list_*`, `halo_roll_*`, `halo_nav_*`, `halo_finger`, `halo_finger_update`,
  `halo_finger_claim`, `halo_touch_on/is_on/finger_blocked`, `halo_subpixel`, `hp_on`, `hp_cyc`,
  `hu_begin`, `hu_swallow_touch`, `hu_item_clip`, `halo_screen`/nav APIs.
- **Defined by shim (proposal `app/halo/proposal/halo-shim`):** `millis()`, `micros()`,
  `esp_timer_get_time()`, `esp_random()`, `Serial` (`WebSerial`), `String`, `delay*`, `yield`, FreeRTOS
  pthread wrappers, `heap_caps_*`, `Preferences` file store, `HaloClock` system clock, `esp_partition`
  stubs. If the shim is the older web copy, the port must define the missing timing/Serial symbols once;
  never both. **This spec assumes the proposal shim is in use.**
- **Defined by `halo_hiby.cpp`:** all symbols in §3.1–§3.10.

### 3.1 The 13 mandatory ABI symbols (link-level contract)

Checked against `halo_ui.cpp`, `halo_nav.cpp`, `halo_draw.cpp` object references and `ports/README.md:42-46`;
a missing symbol = undefined reference or broken input/time.

| Symbol | Definition in `halo_hiby.cpp` |
|---|---|
| `HALO_TLS HaloBand hb;` | Thread-local band descriptor set before every `m_draw()`: `hb = {band_buf, y, rows, x0, x1, 0, HALO_W}` (full-width 16*360 scratch, `bx=0,w=360`). Matches `halo_web.cpp:171`; `halo_row()`/`halo_hits` then work. |
| `uint32_t hf_finger_t;` | Set before each `m_update(dt)` to the wall-clock µs time the frame is sampled for: v1 `now_us - 8000` (web parity); optional lead EMA `show_est - (lead_avg + 8000)` (board parity). Must be same `CLOCK_MONOTONIC` µs domain as touch sample `t_us`. |
| `int halo_touch_samples(HaloTouchSample *out, int max)` | Copy up to `min(ring_n, max)` samples newest-first from the 8-entry touch ring under mutex; return count; 0 when finger up (ring cleared on lift). Core asks for 8. Coordinates already in **Halo logical** 0..359 / 0..479, timestamps monotonic µs. Details §3.4. |
| `void halo_damage(int x0,int y0,int x1,int y1)` | Clamp `x0,y0>=0`, `x1<=359`, `y1<=479`; return if empty; for `b=y0/16 .. y1/16` call `halo_spans_add(dmg[b], x0, x1)` (HALO_SPANS=4, gap 48, `halo_spans.h`). Same as `halo_web.cpp:86-90`/`halo_frame_common.h:19-25`. Single frame thread; add a mutex only if commands/other threads ever call it. |
| `void halo_damage_f(float x0,float y0,float x1,float y1)` | `halo_damage(floor(x0)-1, floor(y0)-1, floor(x1)+2, floor(y1)+2)` (outward 1/2 px margin, exactly `halo_web.cpp:92-94`). Mandatory: `halo_ui.cpp` item commit uses it. |
| `void halo_damage_all()` | `halo_damage(0,0,HALO_W-1,HALO_H-1)`. |
| `void halo_heavy()` | No-op v1 (web parity). Symbol required (`halo_nav.cpp`, `halo_list.cpp`). No scan-chasing mechanism in userspace; never force full redraw. |
| `bool halo_display_is_on()` | Returns `disp_on`; core checks it to suppress touch while dark (`halo_ui.cpp:230`). |
| `uint32_t halo_us()` | `(uint32_t)m_clock` — virtual animation clock (µs), advanced only by frame `dt`, never wall time. Use `halo_ui`/`halo_list` timers/taps on this. |
| `uint32_t halo_ms()` | `(uint32_t)(m_clock / 1000)`. |
| `void halo_command(const char *name, void (*fn)(const char*))` | Registry of up to 96 `{const char *name; void (*fn)(const char*);}` entries (static strings; update fn if name exists; append if room; no heap needed). Core registers commands in `hu_begin()` (`tap/press/drag/fling/swipe/back/face`, etc.). Port registers its own in `halo_begin` (§3.9). |
| `volatile bool halo_trace_on = false;` | Symbol must exist; core reads it around `halo_trace_put`. Leave false. |
| `void halo_trace_put(uint8_t,uint32_t,uint16_t,uint16_t)` | No-op (leave trace optional; must link). |
| `void halo_trace_name(uint8_t,const char*,char)` | No-op; **called unconditionally** by `hu_begin()` at startup, must be defined. |
Also mandatory and referenced by core/shim/port (see following sections): `halo_quiet`, `halo_serial_binary`,
`halo_logf`, `halo_begin`, `halo_loop`, `halo_trace_pump`, `halo_audio_*`, `halo_brightness`,
`halo_display_on`, `halo_boot_*`, `halo_pwr_event`, `halo_battery`, `halo_sleep/woke/wake/asleep/...`,
`halo_mic_*`, `halo_i2c_*`, `halo_motion/steps/imu_*`, (see tables).

### 3.2 Internal frame state

```cpp
static HaloSpans dmg[HALO_BANDS];       // logical damage spans (n==0 clean), 30 bands of 16 rows
static HaloSpans owed[2][HALO_BANDS];   // fb-oriented owed damage per kernel fb buffer index
static uint16_t band_buf[HALO_ROWS * HALO_W]; // 16*360 uint16 = 11520 B, 64-byte aligned
static uint32_t shadow[HALO_W * HALO_H];      // 691200 B, fb orientation (180 deg baked)
static uint32_t *fbbase[2];             // map + i*692224 (0xA9000), write-only
static bool valid[2];                   // false => next present of that index copies full screen
static uint64_t m_clock;                // virtual animation µs, starts 0
```
Invariants (from `render-model.md` §9, `damage-present.md` §4, `RE-FINDINGS.md` §1):
- `dmg[]` is consumed exactly once per frame; snapshot+clear+sort before drawing.
- `shadow` is the persistent screen image (fb orientation); only damaged spans are written to it.
- `owed[b]` tracks damage in **fb space** for each kernel buffer independently (GET is lowest-free, not
  alternating). Every damaged span is added to **both** `owed[0]` and `owed[1]`, so whichever buffer GET
  returns always receives all changes since it was last copied (handles stale buffer 1 indefinitely).
- No draw/present on a clean frame.

### 3.3 Frame driver (the core of `halo_hiby.cpp`)

#### 3.3.1 `chords()` and band mapping
For rectangle (`#ifndef HALO_ROUND`, mandatory): for `b=0..29`: `chord_x0[b]=0; chord_x1[b]=359; dmg[b].n=0;`
(web parity; chord clip is a no-op). Logical band `b` occupies screen rows `y=b*16 .. b*16+15`;
after 180° rotation its fb band is `fb_b = HALO_BANDS - 1 - b = 29 - b` (because 480 = 30*16 exactly),
and a logical column span `[x0,x1]` becomes fb columns `[fb_x0, fb_x1] = [359-x1, 359-x0]`.

#### 3.3.2 Per-frame algorithm (web order: update → render → present; matches `halo_web.cpp`)
```
frame_once():
  now = wall_us()                                   # CLOCK_MONOTONIC µs (shim esp_timer_get_time)
  # 1. 60 Hz tick quantisation from wall time (web_frame equivalence)
  ticks = (now - last_tick_us) / 16667; clamp ticks to 1..4
  last_tick_us += ticks * 16667                     # keep fractional remainder; if behind >4 ticks, resync
  dt = ticks / 60.0f
  # 2. Pre-update state
  hf_finger_t = (uint32_t)(now - 8000)              # or lead-adjusted; same wall µs domain as touch t_us
  touch_repeat_if_held(now)                         # optional stationary repeats (see §3.4)
  wake_check()                                      # sets woke for this update; may hu_swallow_touch()
  halo_subpixel = false
  frame_new = !vt_paused || vt_steps > 0
  if (vt_paused && frame_new) vt_steps--
  if (frame_new) {
    m_clock += (uint64_t)(ticks * 1e6f/60.0f + 0.5f)  # exactly ticks/60 s
    m_update(vt_paused ? 1.0f/60 : dt * slowmo)
  }
  # 3. Render damaged bands into shadow + owed
  bands = render_bands()
  # 4. Present once if damaged, display on
  if (bands > 0 && disp_on) present()
  else if (bands > 0) { /* display off: leave owed intact; present on wake */ }
  apply_display_requests()                          # backlight sysfs changes, ordered after present
  loop()                                            # sketch loop() (calls halo_loop())
```
Idle pacing: when the previous iteration drew 0 bands, wait for the next tick with
`timerfd_create(CLOCK_MONOTONIC)`/`poll` until `last_tick_us + 16667` (or `clock_nanosleep` absolute);
when drawing, the blocking `GET_EMPTY_BUF` (~25 ms partial) paces the loop at ~40 Hz and the accumulated
wall time yields `ticks` alternating 1/2 so simulated time still tracks wall time (springs step
`round(dt*60)=ticks` exactly, avoiding the 1-vs-2 step spring jitter in `ui-items.md` §4.1). Do **not**
run a separate 60 Hz update while blocked in GET; one loop thread is enough for v1.

`render_bands()` (exact Halo contract):
```
bands = 0
for b in 0..29:
  HaloSpans d = dmg[b]; dmg[b].n = 0; halo_spans_sort(d)
  for sp in 0..d.n-1:
    x0 = max(d.x0[sp] & ~1, 0); x1 = min(d.x1[sp] | 1, HALO_W-1)   # even/odd expand (web parity)
    if x0 > x1: continue
    y = b * 16; rows = min(16, HALO_H - y)                         # always 16 for 480
    hb = { band_buf, y, rows, x0, x1, 0, HALO_W }
    for r in 0..rows-1: memset(band_buf + r*HALO_W + x0, 0, (x1-x0+1)*2)   # clear span black
    m_draw()                                                        # pure, clipped to hb, may be called per span
    band_out(b, y, rows, x0, x1)
    bands++
return bands
```
`band_out(b, y, rows, x0, x1)`:
```
fb_b = HALO_BANDS - 1 - b
fb_x0 = 359 - x1; fb_x1 = 359 - x0
for r in 0..rows-1:
  sy = y + r; fy = 479 - sy
  src = band_buf + r*HALO_W
  for x in x0..x1:
    c = src[x]                                   # native 565 (HALO_PX identity)
    shadow[fy*360 + (359 - x)] = xrgb(c)         # 0x00RRGGBB; see conversion below
halo_spans_add(owed[0][fb_b], fb_x0, fb_x1)
halo_spans_add(owed[1][fb_b], fb_x0, fb_x1)
```
Conversion (cheap LUT or shifts; api colors already 565):
```cpp
static inline uint32_t xrgb(uint16_t c) {
  uint32_t r=(c>>11)&31, g=(c>>5)&63, b=c&31;
  uint32_t r8=(r<<3)|(r>>2), g8=(g<<2)|(g>>4), b8=(b<<3)|(b>>2);
  return (r8<<16)|(g8<<8)|b8;   // top byte 0 (XRGB8888; LCDC ignores transp byte; 0x00 matches XRGB)
}
```
(Optionally precompute `uint32_t lut[65536]`? 256 KB too large; use 3 small 32/64-entry LUTs or shifts.)
Performance: per damaged pixel ~6 shifts + one cached 32-bit store; dominant cost is the later uncached
fb copy (~8 MB/s [measured], full frame 86 ms ⇒ 11.2 fps, small 40×40 span negligible ⇒ 40.5 fps).

`present()` (exactly one GET/START per damaged frame):
```
if (!any_owed) return
sigset_t block {SIGINT,SIGTERM,SIGHUP}; sigprocmask(SIG_BLOCK,&block,&old)
install SIGALRM handler (volatile sig_atomic_t flag) once; alarmed=0; alarm(2)
int idx = -1;
int rc = ioctl(fb_fd, 0x80044660u, &idx)        // GET_EMPTY_BUF, blocks in 2ms sleep until a buffer is free
alarm(0)
if (rc != 0 || alarmed || idx < 0 || idx > 1) {
  sigprocmask(SIG_SETMASK,&old,nullptr);        // keep owed intact; do NOT START; retry next frame
  return
}
int seen = 0;
for fb_b in 0..29:
  HaloSpans o = valid[idx] ? owed[idx][fb_b] : full_band_span
  for each span in o:
    for r in 0..15:
      y = fb_b*16 + r
      memcpy(fb_row(idx,y) + x0, shadow_row(y) + x0, (x1-x0+1)*4)  // shadow already fb orientation
  owed[idx][fb_b].n = 0
valid[idx] = true; any_owed = true (cleared iff both owed empty)
int zero = 0; ioctl(fb_fd, 0x80044661u, &zero)  // START_DMA; arg ignored (pass &zero)
last_present_us = now; sigprocmask(SIG_SETMASK,&old,nullptr)
```
- `fb_row(idx,y) = (uint32_t*)(fbbase[idx] + y*1440)`; always copy from cached shadow; **never read fb**.
- `GET_EMPTY_BUF` scans states 0..1 for state==0 (lowest free), marks chosen state=1, returns it;
  if both held it loops `msleep(2)` forever ⇒ alarm guard + signals not SA_RESTART is the only escape
  (leaked index can hang; never leak between GET and START; unmask only after START/abort).
- `START_DMA` marks last-GET buffer queued and increments pending; EOF IRQ frees it and TE latches transfer.
- First use of each index (`valid[idx]==false`) must copy the full screen (all bands full span) from
  shadow; same after wake/display-on if desired (shadow is always current so only owed matters, but
  full copy on first use covers unknown initial memory and any earlier fb user).
- Never call `ioctl(fb_fd, 0x80044620, ...)` (SET_SLEEP/FBIO_WAITFORVSYNC trap: suspends panel) or
  `0x80044630` (WAIT_IDLE busy-loop). Never use Generic fbdev helpers (`FBIOPAN_DISPLAY`, blank ioctls).
- Do not issue GET/START when `bands==0`; do not issue >1 GET per frame (avoids B2/B3 kernel queue races,
  `damage-present.md`).

#### 3.3.3 Clocks, pause/step/slow, `halo_us/ms`
- `m_clock` starts at 0 (board parity; web starts 1 s). `halo_us()=(uint32_t)m_clock`,
  `halo_ms()=(uint32_t)(m_clock/1000)`. Wrap at ~71.6 min / ~49.7 days as designed; sketches use
  differences.
- Commands `pause` (`vt_steps=0, vt_paused=true`), `resume` (`vt_paused=false`), `step [n]`
  (`vt_steps+=max(1,atoi), vt_paused=true`), `slow [x]` (`slowmo=1/clamp(atof(x),1,100)`), `redraw`
  (`halo_damage_all()`), `bright [n]`, `boot [long]`, `pwr [long]`, `help`, plus optional `clock fixed`
  (dt=1/60). `frame_new` semantics exactly as `halo_web.cpp:470-477`: paused with step still renders once
  per step with dt=1/60; paused without step still calls render (no update) and loop.
- Wall clock: `esp_timer_get_time()` from shim `CLOCK_MONOTONIC`; touch `t_us` and `hf_finger_t` use
  the same call. `millis()/micros()` from shim; never redefine.

### 3.4 Touch — evdev GT9XX → `halo_touch_samples`

Reference: `k13-touch.md` §4, `p33-touch-input.md` §1, `hw-port-reference.md` §3.3, `halo_touch_ring.h`.

Discovery (input thread, at `halo_begin` and optionally on 2 s rescan if missing):
- Scan `/dev/input/event0..31` with `open(O_RDONLY|O_NONBLOCK|O_CLOEXEC)`. For each, `ioctl(fd,
  EVIOCGUNIQ(16), buf)` (0x41004508 using `EVIOCGUNIQ(16)` macro); match `buf == "main_ts"` (all three
  kernel touch drivers set uniq `main_ts`; observed event6 `GT9XX-TS` for Goodix). Also record
  `EVIOCGNAME` for keys (`"adc_key"`, `"gpio-keys"`). Never hardcode event number; never open touch by
  name alone (`ft6x06_ts` is also a touch name and skipped by stock key scanner). Keep fallback: if no
  `main_ts`, accept name containing `"GT9"`/`"gt9"`/`"TS"` and log.
- Kernel capabilities from `k13` §4.2: Goodix emits `EV_KEY BTN_TOUCH(330)`, `EV_ABS ABS_MT_POSITION_X
  (0x35)`/`ABS_MT_POSITION_Y (0x36)` (range 0..360 / 0..480), `ABS_MT_TOUCH_MAJOR`, `ABS_MT_WIDTH_MAJOR`,
  `ABS_MT_TRACKING_ID`, `SYN_MT_REPORT`, `SYN_REPORT`; **no ABS_X/Y, no ABS_MT_SLOT, no pressure**; drops
  frames with ≥2 contacts including release. gslx680/ft6x06 variants emit `ABS_X(0)/ABS_Y(1)` +
  `ABS_PRESSURE` + `BTN_TOUCH` and no MT. Parse both. Ignore `EV_KEY` other than BTN_TOUCH; ignore
  `SYN_MT_REPORT`; commit only on `EV_SYN SYN_REPORT`.
- Read raw records: `struct { int32_t sec, usec; uint16_t type, code; int32_t value; }` = 16 bytes
  (**never** libc `struct input_event`: musl 64-bit `time_t` makes it 24 B); read in chunks, loop offset.
  Kernel timestamps can be used or `now_us = clock_gettime(CLOCK_MONOTONIC)` at SYN_REPORT; use the
  shim's `esp_timer_get_time()` for one domain.

State and parsing:
```
pending_down=false; have_xy=false; rawx=rawy=0; last_report_us=0;
on EV_KEY BTN_TOUCH: pending_down = (value != 0)
on EV_ABS ABS_MT_POSITION_X | ABS_X: rawx = value; have_xy = true
on EV_ABS ABS_MT_POSITION_Y | ABS_Y: rawy = value; have_xy = true
on EV_SYN SYN_REPORT:
  t = wall_us()
  if (pending_down && have_xy) {
     int lx = clamp(360 - rawx, 0, 359);
     int ly = clamp(480 - rawy, 0, 479);
     ring_push(lx, ly, t)      // newest-first 8-entry ring, strictly increasing t
     down=true; last_report_us=t
  } else if (!pending_down && down) {
     ring_clear(); down=false    // ONE release clears ring immediately -> halo_touch_samples returns 0
  }
```
Coordinate transform: raw kernel coordinates are panel-native 0..360 × 0..480; the stock player rotates
pixel output 180° (`p32` §6.2 blitter `(xres-1-x, yres-1-y)`) **and** flips touch `360-x`/`480-y` (`p33`
§1.3 observed constants 0x168/0x1e0). Our port also rotates the fb copy 180°, so it must apply the same
flip: `lx = clamp(360-rawx,0,359)`, `ly = clamp(480-rawy,0,479)` (for raw∈[0,359] that is `359-raw`,
clamp makes `360-x` exact). Keep `#define HIBY_TOUCH_FLIP 1` compile switch; if the device corner-tap
test contradicts (ARCHITECTURE.md says "touch passes through upright (NOT flipped)" and k13 says "use
touch x/y directly" — conflicting static claims, see §8), set 0 and re-test. **Never mix pixel rotation
and touch transform independently.**

Debounce / ring / repeats:
- Kernel Goodix worker debounces 30 ms (≈33 Hz ceiling); no extra move debounce needed. Ignore duplicate
  identical samples within 5 ms (replace newest), enforce strictly increasing timestamp
  (`if (t <= ring[0].t_us) t = ring[0].t_us + 1`) so velocity math never divides by zero
  (`ui-items.md` §5.3 edge case).
- Stale-touch watchdog in input thread poll timeout (50 ms) or in `halo_touch_samples`: if `down &&
  now - last_report_us > 150000` synthesize release (`ring_clear(); down=false`), because a ≥2-contact
  frame drops the lift event.
- Optional stationary repeats (web parity, recommended): in frame loop before `m_update`, if ring
  non-empty and `now - ring[0].t_us > 50000`, push up to 2–3 repeats of the newest sample stamped
  `+10000 µs` each (kept ≤ now, monotonic), so velocity decays to 0, the hold filter sees `still`
  samples and no fling occurs while holding still. Harmless with GT9XX; test scroll feel.
- `ring_push`: clamp coordinates, push front, cap 8 (`HIST=8`, core reads up to 8). Thread-safe with
  `pthread_mutex_t` (or atomic index; mutex fine at 33 Hz).
- `halo_touch_samples(out,max)`: lock; `n=min(ring_n,max)`; memcpy newest-first; unlock; return n. Never
  return stale samples after lift (return 0 ⇒ core generates release).
- Waking touch: when asleep and a new down/sample arrives, set `woke_touch=true`; `wake_check()` maps to
  `HALO_WAKE_TOUCH` and calls `hu_swallow_touch()` so the waking touch is ignored until release.

### 3.5 Keys (evdev `adc_key` + `gpio-keys`) and sleep/wake

Kernel facts (`k14-keys.md`): `adc_key` (AXP202 ADC ch1 polled ~10 ms, 4-sample debounce, emits one
press/release per touch): PlayPause `KEY_PLAYPAUSE` 164, Next `KEY_NEXTSONG` 163, VolUp
`KEY_VOLUMEUP` 115, VolDown `KEY_VOLUMEDOWN` 114. `gpio-keys` (active-low edge IRQ, no kernel
debounce): Previous `KEY_PREVIOUSSONG` 165 GPIO60 (not wakeup-capable), Power `KEY_POWER` 116 GPIO63
(wakeup-enabled). Kernel auto-repeat? adc_key no autorepeat; ignore evdev value==2 (autorepeat) anyway.

Input thread key state (all edges timestamped from wall clock; debounce own 20 ms stable filter for
gpio-keys since `debounce_interval=0`, and edge-only for adc_key):
- **Power 116 → Halo `halo_pwr_event()`** (`HALO_PWR_CLICK=1`, `HALO_PWR_LONG=2`): on press record
  `pwr_t0=now`; while held at `now>=pwr_t0+1500 ms` and long not fired: set `pwr_pending |= LONG`
  (fires once while held); on release: if long not fired set `pwr_pending |= CLICK`; reset. `halo_pwr_event()`
  atomically returns and clears `pwr_pending` masked to CLICK|LONG. On press also set `woke_pwr=true` if
  asleep.
- **Previous 165 → Halo BOOT**: `halo_boot_click()` returns true once on press edge (return-and-clear
  `boot_click_pending`); `halo_boot_long()` (rect non-round signature, no args) returns true once when
  held ≥ `HALO_BOOT_LONG_MS`=1000 ms (`boot_long_pending`); reset on release. If a press started while
  asleep and woke the device, suppress its click/long (`hf_swallow_boot` equivalent) and report
  `HALO_WAKE_BOOT` once.
- **adc_key media keys → HiBy extension** (no Halo API on rectangle): queue pressed edges into a bitmask
  (same enum as proposal `halo_hiby_keys.h`):
  `HALO_HIBY_KEY_PLAYPAUSE=1<<0` (164), `NEXT=1<<1` (163), `PREV=1<<2` (165), `VOLUP=1<<3` (115),
  `VOLDOWN=1<<4` (114), `POWER=1<<5` (116). Expose:
  ```cpp
  uint8_t halo_hiby_key_take();   // one-shot pressed-edge bitmask, clears returned bits
  uint8_t halo_hiby_keys_down();  // currently held bitmask
  ```
  The music sketch calls `halo_hiby_key_take()` in its `update()` each frame and maps
  PlayPause→`pl_set_playing(!pl_playing)`, Next/Prev→`pl_change_track(±1)`, Vol±→adjust `vol_level` and
  call `halo_audio_volume()` via its volume code. The port itself never changes audio volume or switches
  port on key input (architecture invariant S13). Previous is also BOOT; the sketch should not treat
  PREV bit as transport prev when holding Previous is boot fallback — mapping optional (documented
  conflict, §8).
- Key commands for tests: `boot`, `boot long`, `pwr`, `pwr long` set the same pending flags from the
  command handler (web parity).

Sleep/wake (`Halo.h:122-141`):
- `halo_sleep(ms=0)`: set `slept=true`, `woke_touch=woke_boot=woke_motion=woke_pwr=false`,
  `wake_at = ms ? m_clock + ms*1000ull : 0` (animation clock, same as web `339-341`).
- `halo_wake()`: `slept=false` (sketch woke itself; next touch/BOOT is a press).
- `halo_asleep()`: returns `slept`.
- `halo_woke()`: returns `woke` (set by the last `wake_check()`, 0 if not woken this update).
- `halo_sleep_on_usb(bool)`: store flag, no-op (on HiBy USB does not prevent pretend sleep unless the
  product wants it; keep param stored for API).
- `halo_stay_awake(bool)`: refcount +/-; no-op effect in pretend sleep (audio keeps running).
- `wake_check()` (called before `m_update` each frame, web `wake_check` `342-359`):
  ```
  woke = 0
  if (!slept) return
  if (woke_touch)      { woke = HALO_WAKE_TOUCH;  hu_swallow_touch(); }
  else if (woke_boot)  { woke = HALO_WAKE_BOOT;  boot_click_pending=false; boot_long_pending=false; }
  else if (woke_pwr)   { woke = HALO_WAKE_PWR; }   // power click/long still delivered via pwr_pending
  else if (woke_motion)woke = HALO_WAKE_MOTION;
  else if (wake_at && m_clock >= wake_at) woke = HALO_WAKE_TIMER;
  woke_touch=woke_boot=woke_pwr=woke_motion=false;
  if (woke) { slept=false; wake_at=0; }
  ```
  Wake flags are set by the input thread only when `slept` was true at event time (or keep them
  latched and cleared here; ensure a touch already down does not immediately re-wake: arm-only-after-release
  rule like `halo_lcd4b_system.cpp` — when entering sleep, only allow touch wake after ring has been
  empty/no new down). Simplest: input thread sets `woke_touch` on a transition to `down` while `asleep` is
  observed true; frame captures state under mutex.
- Sleep behaviour: **pretend sleep only** (frames/update continue, audio continues, no `echo mem`).
  Backlight off is driven by the sketch calling `halo_display_on(false)`; port never writes fb suspend.
  While display off, render may update shadow but `present()` is skipped (see §3.6); on wake the first
  present copies owed spans (or full if shadow/panel unknown) then restores backlight.

### 3.6 Display / backlight — `halo_brightness`, `halo_display_on`, `halo_display_is_on`

- `static bool disp_on=true; static uint8_t bright_req=180, bright_shown=0; static bool backlight_dirty;`
- `halo_brightness(uint8_t level)`: `bright_req=level; backlight_dirty=true;` (does not touch fb, does not
  inject damage into `dmg[]`; applied in `apply_display_requests()`).
- `halo_display_on(bool on)`: `disp_on=on; backlight_dirty=true; if (!on) request_backlight(0);`
  `halo_display_is_on()` returns `disp_on`.
- Mapping (stock `p32` §11 / `p43` §5): write decimal text (e.g. `"128\n"`) to
  `/sys/class/backlight/pwm-backlight.0/brightness` with open(O_WRONLY)/write/close (cache path/fd or
  reopen; handle missing file by log-once and continue). Stock maps 0..100 → `trunc(x/100*241)+14`;
  for Halo 0..255: if off or level==0 → write `0`; else `pct = (level*100 + 127)/255` clamp 1..100;
  `raw = (pct*241)/100 + 14` (14..255). Cache last raw written; skip unchanged. Apply rate-limit
  (write immediately on change; sysfs tiny).
- Ordering: on turn-off write backlight 0 immediately and skip further presents. On turn-on: do not
  write backlight until after the next present (`pending_bl_on=true`); in `apply_display_requests()`,
  if `disp_on && pending_bl_on && bands_presented_this_iter` write brightness; if no damage was owed
  (panel still holds GRAM) write immediately. Avoids lighting a stale/black fb (damage-present B8).
- **Never** call `ioctl(fd, 0x80044620, ...)` (SET_SLEEP; FBIO_WAITFORVSYNC collision) or use stock's
  screen-off sequence (`backlight 0 + SET_SLEEP(1)`). Do not use `FBIOPAN_DISPLAY`/blank ioctls.
  Whether the panel itself goes dark from backlight 0 alone is to be verified on device (§8); if the
  panel stays lit (black image is still acceptable initially), revisit only after measuring, never with
  the trap ioctl by accident.

### 3.7 Battery — `halo_battery()`

`HaloBattery {bool ok, present, usb, charging; int8_t percent; uint16_t mv, vbus_mv, vsys_mv; int16_t
temp10; bool charge_limited;}`. Poll lazily with a 2 s cache (wall ms), mutex-protected:
- Read `/sys/class/power_supply/battery/capacity` (int 0..100), `/voltage_now` (µV), `/status`
  (string: `"Charging"`, `"Full"`, `"Not charging"`, `"Discharging"`), `/present` (0/1), and
  `/sys/class/power_supply/usb/online` (0/1); optionally `/sys/class/power_supply/usb/voltage_now`
  (µV) if present.
- Map: `ok = all required reads succeeded` (battery capacity+voltage at least); `percent =
  capacity>100 ? 100 : capacity` (or -1 if unreadable/battery absent); `mv = voltage_now/1000`
  (clamp uint16); `charging = strcmp(status,"Charging")==0`; `usb = online==1`; `present = present==1
  || mv>0`; `vbus_mv = usb_mv_uv/1000` if read else 0; `vsys_mv = 0`; `temp10 = 0`;
  `charge_limited = false`. `ok=false` with zero fields is honest when no files exist. Never fake
  5040/4980/384 (web constants must not be copied). Do not touch AXP I2C; only sysfs files. Poll from
  `halo_battery()` only (sketch's settings/battery screen calls it once per frame; cache prevents
  sysfs spam). Note CW2015 updates at 1 s (k12), so 2 s cache matches.

### 3.8 Audio — `halo_audio_begin`, `halo_audio_volume`, `halo_audio_get_volume` + stubs

Public contract (`Halo.h:96-104`): `typedef int (*HaloAudioFill)(int16_t *buf, int n);` returns mono
int16 samples filled; port calls it repeatedly on the audio thread with n=256 and pads remainder with
silence if return < n (if fill returns <=0 treat as 0/all silence; optional 150 ms silence idle). Rate
parameter default 22050.

Implementation (mandatory for music; real audio required, no fake success):
1. `halo_audio_begin(fill, sample_rate)`:
   - Under audio mutex: if already running: update fill/rate? Halo board keeps first rate and only sets
     fill if absent (`halo_es_audio.cpp:168`); simplest: if running, replace fill if non-null, return
     true; if failed before, retry.
   - Choose output rate: `OUT_RATE = 44100` for source 22050 (exact 2×); general: pick 44100 unless
     source == 48000 (then 48000) or source in allowed set ≥32000 {44100,48000,88200,96000,176400,192000,
     352800,384000} (and not 64000 — I2S DAI mask lacks 64 kHz); otherwise resample to 44100. Never
     open PCM below 32000 Hz: FPGA HBC clock table floors at 32 kHz and falls through to the DSD256 row
     (`RE-FINDINGS.md:49,52`; verify-a #68). 44100 is exact 2× for Halo's native 22050, cheapest/clean.
   - Resampler: mono int16 source; for 22050→44100 insert midpoint `(a+b)>>1` per sample (linear
     interpolation); general source use fixed-point phase accumulator (`phase += src_rate; while phase >=
     out_rate { emit linear interp }`) with uint32/uint64 accumulator. Mono→stereo duplicate sample to
     L and R (S16_LE interleaved 4 B/frame).
   - PCM open: use vendored tinyalsa (`third_party/hw/tierce-cf/third_party/tinyalsa/include` +
     `src/*.c`) or raw `/dev/snd/pcmC0D0p` ioctls; card 0, device 0 (I2S/ES9218), playback, format
     `PCM_FORMAT_S16_LE` (S16_LE is in both AIC/CPU and codec masks; S24_LE also possible — design uses
     S24_LE/S16_LE; S32_LE is **not** accepted by I2S CPU DAI), channels 2, rate 44100, period_size
     e.g. 1024 frames (4096 B, meets period_bytes_min=0x1000), period_count 4 (16 KB ≈ 93 ms buffer;
     must be 4..≤127 — JZ DMA cyclic desc limit 128, k05 §3.3). Check `pcm_is_ready()`; on failure log
     and return false.
   - Mixer open `/dev/snd/controlC0` (tinyalsa `mixer_open(0)`): cache controls by name:
     `Left Playback Volume`, `Right Playback Volume` (INTEGER 0..255, **0 = loudest**, 255 = muted/max
     attenuation), `Digital Filter` (0..7) — write filter default 0 or leave; `Output Port Switch`
     (ENUM 0..6: 0 SPDIF, 1/2 = 3.5 mm LO/HP, 3 = 2.5 mm balanced, 4-6 off; stock default analog port
     probably 1/2; read current value, do not change unless product needs port selection; for HiBy
     headphone/line output choose the stock default and **never switch while playing**). Do **not** rely
     on `Hardware Mute`/`isDSD` (no-op on ES9218/9219). `Output Sample Format`/`Volume Chip` controls do
     not exist on stock kernel.
   - Safe volume sequence (S1/S2): set a safe attenuation **before** starting playback: map current
     `audio_volume` (default 60; may already have been set by `vol_build` before begin) to att and write
     both L/R volumes, then write filter, then start thread/PCM. After opening and before first data,
     rewrite volumes once more (driver's stored volumes start 0 = loudest; port switch/unmute worker
     anomaly can also write 0 on unmute). Check `/sys/devices/platform/.../dac_choice` if easy; target
     unit is ES (dac_choice=0); if `1` (CS43131) log warning (volume semantics differ; controls names
     still exist but map may differ; ES path is the contract). Refuse unknown/no card.
   - Spawn pthread (audio thread; default stack; try `sched_setscheduler(0, SCHED_FIFO, prio 10)` and
     `setrlimit(RLIMIT_RTTIME, 3s)`, fall back to SCHED_OTHER on EPERM; never block UI). Store running
     state. Return true.
2. Audio thread loop:
   ```
   int16_t mono[256]; int32_t acc_phase; stereo buffer out[1024*2] etc.
   while (running) {
     fill mono with fill_cb(mono, 256) samples; zero remainder
     resample mono -> frame chunk at OUT_RATE; interleave L=R
     accumulate frames into out buffer; when >= period_size (or chunk ready) pcm_writei(out, frames)
       blocking write paces loop; on -EPIPE (underrun) pcm_prepare/continue, never exit; on error log & sleep 10ms
     optional: if silence >150 ms, write zeros / drop to lower CPU; no amp on ES analog path
   }
   ```
   `fill_cb` is called only from this thread; keep the sketch contract (`mu_cmd/mu_play` volatile fields
   assumed lock-free by music.h). Never call fill from UI thread. On shutdown `halo_audio_begin` not
   needed to stop; process exit closes PCM (call pcm_stop/close if clean exit wanted).
3. `halo_audio_volume(int v)` (called before or after begin; default 60): clamp 0..100, store
   `audio_volume`; compute `att = (100 - v) * 255 / 100` (v=100 → 0 loudest, v=0 → 255 muted approx);
   under mixer mutex, if mixer open, write both `Left Playback Volume` and `Right Playback Volume`
   (write both even if same). If begin later, applied before PCM start. `halo_audio_get_volume()`
   returns stored. Note `volume.h`'s `vol_codec()` is a codec-specific formula from the ESP speaker
   codec; mapping is by Halo 0..100 → ES attenuation at the port; if the sketch passes values outside
   0..100 clamp. Safe cap (e.g. clamp att to ≥ some floor? stock default max?) — v=100 gives 0 dB
   loudest; acceptable per design; mention owner decision optional.
4. Port switch (only if a future Settings screen changes `Output Port Switch`): stop PCM (`pcm_stop`),
   write `Output Port Switch`, sleep 30–50 ms, re-write `Digital Filter` and both volumes, restart.
   Never switch during playback (ES9219 init table reloads to 0 = loudest/unmuted; ES9218 reloads
   muted 0xff). No Halo API exposes port switch; no need in v1 music player.
5. Microphones (optional honest stubs, mandatory symbols if recorder headers compiled):
   `halo_mic_begin(int)=0; halo_mic_read(int16_t*,int)=0; halo_mic_db()=-90; halo_mic_db2(float&,float&)=
   -90,-90; halo_mic_end() {}`.

Caveats: I2S uses card0/dev0 S16_LE/S24_LE; DSD is card0/dev1 format 53 and not part of Halo's 16-bit
contract (future); Halo fill is mono; audio thread must tolerate `halo_audio_begin` never called (music
muted/no thread). If the minimal sketch's `sound.h` uses `xTaskCreatePinnedToCore` to call
`halo_audio_begin`, the proposal shim's pthread wrapper makes that work; alternatively the sketch calls
`halo_audio_begin` directly from `setup()` (preferred; avoid hidden thread start order). Note
`halo_audio_begin` may be called from a task/worker; it must be thread-safe.

### 3.9 Log, commands, trace

- `void halo_command(const char *name, void (*fn)(const char*))` (§3.1): registry capacity 96.
  `void halo_loop()` calls (a) optional command input pump: if env `HIBY_CMD_FIFO`/`/tmp/hibyui.cmd` exists,
  read non-blocking whole lines and dispatch; stdin only if explicitly enabled (supervisor gives
  /dev/null; never block); (b) `halo_trace_pump()`; no frame work. Dispatch splits first token as name
  and remainder (trim spaces) as args, like `web_command`/`hc_loop`; unknown name logs once.
- Port registers commands in `halo_begin` (after `hu_begin` so core commands exist): `pause`, `resume`,
  `step`, `slow`, `bright`, `boot`, `pwr`, `redraw`, `help` (list names), optional `battery` (logs
  `halo_battery` fields), `clock fixed|slow`, `prof` (toggle hp_on; print summary optional), `log`.
  `pwr` args `long` → `pwr_pending|=LONG` else `CLICK`; `boot` args contain `long` → `boot_long_pending`
  else `boot_click_pending`.
- `volatile bool halo_quiet=false;` defined in port; `void halo_serial_binary(bool on)` sets
  `halo_quiet = on` (or no-op; web no-op). `void halo_logf(const char *fmt, ...)`:
  `char line[512]; vsnprintf;` if `halo_quiet` return; write `line` to stdout/stderr (choose stdout like
  web; supervisor redirects both) and flush when newline present (`fputs`+`fflush`); optional millis
  prefix not needed (web prints raw). `void halo_trace_pump(){}`; `halo_trace_on=false`, trace_put/name
  no-ops (§3.1). `halo_quiet`/`halo_trace_on` are `volatile bool` definitions (do not duplicate in
  stubs file if split).

### 3.10 Optional stubs and rect-only omissions

Implement these honest "no" values in `halo_hiby.cpp` (or keep `halo_hiby_optional_stubs.cpp` from item 5
and compile it; do not duplicate definitions):
- Motion/steps/IMU: `halo_motion_begin(int)=false`, `halo_steps_begin()=false`, `halo_steps()=0`,
  `halo_motion_count()=0`, `halo_imu_begin()=false`, `halo_imu_read(HaloImu&)=false`, `halo_imu_end(){}`.
- I2C: `halo_i2c(uint8_t)=nullptr`, `halo_i2c_write(...)=false`, `halo_i2c_read(...)=false`.
- Mic stubs as §3.8.5. `halo_fast_veil` only if `HALO_FAST_VEIL` defined (do not define in v1).
- Not compiled / do not define on rectangle (`HALO_ROUND` undefined): `halo_boot_short`,
  `halo_boot_edges`, `halo_take_palm`, `halo_pwr_key_event`, `halo_boot_long(bool)`, `halo_charge_limit_set`,
  `halo_power_off` (absent from `Halo.h` in rect build). If the app needs power off later, add a
  separate extension (not by enabling round).
- Browser-only `web_*` symbols are not ported; reuse their logic (frame/touch/command) above.
- `halo_audio_get_volume` trivial stored value; `halo_sleep_on_usb`/`halo_stay_awake` per §3.5;
  `halo_boot_click`/`halo_boot_long()`/`halo_pwr_event`/`halo_battery` mandatory if the PopkaWatch-style
  wrapper (`power.h`/`settings.h`) is kept, otherwise still link-safe to implement (cheap).
- `halo_i2c*` returning false keeps watch sensors off; music doesn't call them.

---

## 4. Zig build: exact command, file list, asset generation

### 4.1 Toolchain / flags (verified toolchain facts)

`zig 0.17.1` on this Mac (host) builds static MIPS32r2 o32 hard-float ELF (flags 0x70001005) for the
device; `+nomadd4` is **mandatory** (XBurst FMA hazard; `-mno-madd4` and `-ffp-contract=off` did not
remove madd instructions; `-mcpu=mips32r2+nomadd4` did — verify-a #18). Target triple
`mipsel-linux-musleabihf`; static musl (no glibc 2.16 dependency). C++17 is required for the proposal shim
(inline variables); `-pthread` for threads and static musl pthread; `-s` / `--gc-sections` for size
optional. Include order **must** put the shim before Halo (`HaloClock.h` shadowing, `Arduino.h`).
Do **not** define `__EMSCRIPTEN__`. Do not pass `-ffast-math` unless matching web (Halo has
`#pragma GCC optimize("O3","fast-math")` inside core files; zig/clang may warn — add
`-Wno-unknown-pragmas -Wno-ignored-pragmas` to silence, verify-a used it). Don't strip before debugging
first bring-up.

### 4.2 Prerequisites (all in-repo, PopkaStudio untouched)

1. **Board header + branch:** copy `app/halo/proposal/halo-port-spec/board.h` to
   `app/halo/vendor/Halo/src/ports/hiby_r3pro/board.h`; add the `HALO_BOARD_HIBY` branch to
   `app/halo/vendor/Halo/src/halo_board.h` (see §1 / `vendor-patch.md`). Verify no PopkaStudio edits.
2. **Shim:** replace `app/halo/vendor/shim/*` with the proposal shim files
   (`app/halo/proposal/halo-shim/{Arduino.h,esp_timer.h,HaloClock.h,Preferences.h,esp_partition.h}`)
   or include `-I app/halo/proposal/halo-shim` **before** `-I app/halo/vendor/shim`. (Confirm the
   shim files compile with zig c++; item 6 compiled the proposal headers with zig 0.17.1.)
3. **Assets tool:** copy the asset compiler + fonts to a private root in our repo (PopkaStudio's copy
   writes previews to `PopkaStudio/build` and downloads fonts into `PopkaStudio/tools/fonts`, which is
   read-only for us):
   ```sh
   mkdir -p app/halo/tools/fonts app/halo/sketch/assets app/halo/sketch/src
   cp ~/hub/PopkaStudio/tools/halo_assets.py app/halo/tools/halo_assets.py
   cp ~/hub/PopkaStudio/tools/gen_icons.py app/halo/tools/gen_icons.py   # only if weather images used
   cp ~/hub/PopkaStudio/tools/fonts/*.ttf ~/hub/PopkaStudio/tools/fonts/*-OFL.txt app/halo/tools/fonts/
   cp app/halo/proposal/halo-fonts-assets/halo.conf app/halo/sketch/assets/halo.conf
   ```
   (`halo_assets.py` computes `ROOT=dirname(dirname(__file__))` = `app/halo`, `FONTS=app/halo/tools/fonts`,
   previews `app/halo/build/halo_assets/<sketch>`; requires Python3 + numpy + Pillow, fontTools optional.)
   Generate assets (identity `HALO_PX` requires `HALO_PX_LE=1` so `HaloImage.px` is not byte-swapped;
   `HALO_PX_LE=1` must match `board.h` identity):
   ```sh
   HALO_PX_LE=1 python3 -I app/halo/tools/halo_assets.py app/halo/sketch
   # outputs app/halo/sketch/src/halo_assets.{h,cpp}
   ```
   The proposed `halo.conf` covers Music + Settings + About + Gallery compact fonts (plus Radio lines
   you can delete if Radio is not in the sketch); prune unused lines to keep `.rodata` small
   (measured ~216–244 KiB for Music+Settings+About; ~508 KiB with Radio; unpruned compact 672 KiB +
   GALLERY_FONTS 706 KiB — `fonts-assets.md`). If using a HiBy-specific sketch that only uses the 7
   music fonts (`gl_r_title`, `gl_r_t28`, `gl_r_t32`, `gl_r_t56`, `gl_r_n24`, `gl_r_ic36`, `gl_ic24`),
   keep only those lines (drop gl_rr_* radio, settings/about fonts). Media keys: images not required
   (no weather/album art in Halo v1; HaloImage not used by player).
4. **Tinyalsa (if chosen over raw ALSA):** use the already-vendored copy
   `third_party/hw/tierce-cf/third_party/tinyalsa` (BSD; include + src; sources `pcm.c pcm_hw.c
   pcm_plugin.c mixer.c mixer_hw.c mixer_plugin.c snd_card_plugin.c limits.c` and `-I .../include`).
   Compile C sources with `zig cc -target ... -mcpu=mips32r2+nomadd4 -O2 -c` into objects, then link
   with the C++ command. Alternatively implement raw ALSA ioctls in `halo_hiby.cpp` using
   `<sound/asound.h>` (present in zig's linux headers, e.g. used by tinyalsa) — no extra library. Either
   is acceptable; tinyalsa is proven on the sibling project and has mixer name lookup.

### 4.3 Exact link/build command (proposal, unbuilt)

Paths assume the final file layout from §2.1. Objects for tinyalsa are built first.

```sh
ROOT=/Users/zeus/hub/hiby-r3-pro
HALO=$ROOT/app/halo/vendor/Halo/src
SHIM=$ROOT/app/halo/vendor/shim            # after replacing with proposal shim
SKETCH=$ROOT/app/halo/sketch               # assets + generated src/halo_assets.cpp (+ sketch headers)
PORT=$ROOT/app/halo/src
OUT=$ROOT/app/halo/build
mkdir -p "$OUT"

# --- optional: tinyalsa C objects (skip if raw ALSA in port) ---
TINY=$ROOT/third_party/hw/tierce-cf/third_party/tinyalsa
for f in pcm pcm_hw pcm_plugin mixer mixer_hw mixer_plugin snd_card_plugin limits; do
  zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -static \
    -I "$TINY/include" -c "$TINY/src/$f.c" -o "$OUT/tiny_$f.o"
done

# --- Halo core + port + sketch (one g++ invocation) ---
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 \
  -std=gnu++17 -pthread \
  -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -I "$SHIM" -I "$HALO" -I "$SKETCH" -I "$PORT" -I "$TINY/include" \
  -Wno-unknown-pragmas -Wno-ignored-pragmas \
  "$HALO/halo_draw.cpp" "$HALO/halo_ui.cpp" "$HALO/halo_list.cpp" \
  "$HALO/halo_nav.cpp" "$HALO/halo_roll.cpp" \
  "$PORT/halo_hiby.cpp" \
  "$SKETCH/src/halo_assets.cpp" \
  "$PORT/hiby_sketch.cpp" \
  "$OUT"/tiny_*.o \
  -lm -o "$OUT/hibyui"
```

Notes:
- If you keep optional stubs in a separate `halo_hiby_optional_stubs.cpp`, add it to the source list
  (and ensure no duplicate definitions with `halo_hiby.cpp`). If `HALO_TLS` needs local-exec, add
  `-include`/patch board.h or `-D'HALO_TLS=__thread __attribute__((tls_model("local-exec")))'` (quote
  carefully) rather than editing PopkaStudio.
- Sketch entry: `$PORT/hiby_sketch.cpp` (or `.ino` compiled as C++ with `#include <Arduino.h>` first)
  defines `void setup()`, `void loop()` and calls `halo_begin(update,draw,cfg)`; `halo_hiby.cpp` defines
  `main()` (§2.3). Add `-s`/`-Wl,--gc-sections` for final size; build a debug binary without `-s` first.
- Include order: `-I SHIM` first so `Arduino.h`, `esp_timer.h`, `HaloClock.h`, `Preferences.h`,
  `esp_partition.h` resolve to the Linux shim; then Halo; then sketch (generated `config.h`/`layers.h` if
  reusing PopkaWatch subset); then port headers.
- Do not link libasound; no dynamic libs (`file` should report statically linked MIPS32 rel2 o32
  hard-float). Audit with `llvm-objdump` for `madd.s`/`madd.d` if paranoid (verify-a #18).
- Host build sanity without running: compile a small `main` on host? Not required; follow repo.
- Artifact placement/deploy (`/ui_data/player` hook, supervisor, adb fallback) is claude's lane
  (`docs/design/ARCHITECTURE.md`, brief §7); this spec only builds the binary.

### 4.4 File list summary (complete compile surface)

| Kind | Files |
|---|---|
| Halo core | `vendor/Halo/src/halo_draw.cpp`, `halo_ui.cpp`, `halo_list.cpp`, `halo_nav.cpp`, `halo_roll.cpp` (+ headers `Halo.h`, `halo_board.h`, `halo_spans.h`, `halo_internal.h`, `halo_internal.h` and `ports/hiby_r3pro/board.h`) |
| Port | `src/halo_hiby.cpp` (+ optional `halo_hiby_optional_stubs.cpp`, `src/halo_hiby_keys.h` header only) |
| Sketch | `src/hiby_sketch.cpp` (adapted minimal music sketch from item 8: music backend, sound, volume, player, player_rect + `music_common.h`; or PopkaWatch subset), plus its headers (`halo_assets.h`, `config.h`/`layers.h` if used, `player.h`, `player_rect.h`, `volume.h`, `sound.h`, `music.h` Linux backend) |
| Generated | `sketch/src/halo_assets.cpp` (+ `.h`), optional `sketch/src/scenes.cpp` **not used** (scene_pack is round-only) |
| Shim | proposal `Arduino.h`, `esp_timer.h`, `HaloClock.h`, `Preferences.h`, `esp_partition.h` (header-only/inline; no `.cpp`) |
| Audio lib | optional tinyalsa `pcm.c pcm_hw.c pcm_plugin.c mixer.c mixer_hw.c mixer_plugin.c snd_card_plugin.c limits.c` objects, or none (raw ALSA) |
| Libs | `-lm -pthread` (static musl/libc++ via zig) |

Platform caveat list for sketch include: `music.h` source uses `esp_partition_*` + `Preferences` +
`sound.h` uses `xTaskCreatePinnedToCore`; item 8 says replace `music.h` storage with Linux file/SD backend
(`/mnt/sd_0` or `/data`) and keep `MuTrack/mu_*` API; the Linux sketch should drop `settings.h`/`face.h`
machinery, use `music_common.h` helpers, add `HALO_R3PRO` 360×480 layout branches (proposal
`halo-apps-inventory/r3pro_music_layout.h`), and use `assert`/no PSRAM (heap_caps shim maps to malloc).
`music.h`'s `Prefs` (`Preferences("music")`) persists via shim to `/data/hibyui/halo.prefs`. `music_sd.h`
(stock MP3/WAV SD backend) needs a Linux POSIX/SD + Helix (or dr_mp3/dr_wav from
`third_party/hw/tierce-cf/third_party/dr_libs`) backend; item 8 §7.6 lists options (HWM1 file minimal
vs real SD MP3/WAV). Port spec does not depend on which; audio callback signature stays mono int16.

---

## 5. Implementation order / checklist for claude

Work bottom-up; each step is testable on device without flashing (run binary from `/tmp` or `/data` with
the stock player SIGSTOP'd as in TEST-HARNESS, or install via hook only after headless runs pass).

**Phase 0 — local/vendored wiring (no device):**
- [ ] Create `app/halo/vendor/Halo/src/ports/hiby_r3pro/board.h` from proposal; add `HALO_BOARD_HIBY`
      branch to vendored `halo_board.h`; confirm `#error` no longer triggers with `-DHALO_BOARD_HIBY`.
- [ ] Copy proposal shim over `app/halo/vendor/shim/`; compile a tiny TU including `<Halo.h>` +
      `Arduino.h` with the §4.3 command (no link yet) to verify no `__EMSCRIPTEN__` leaks, `String`,
      `Serial`, `Preferences`, `millis` resolve, C++17 inline vars work.
- [ ] Vendor `halo_assets.py` + fonts; copy `halo.conf`; run `HALO_PX_LE=1 python3 -I ...`; verify
      `halo_assets.h` declares the expected `gl_r_*`/`gl_ic24` fonts and no Rockbox/PopkaWatch-only
      symbols are required by player.
- [ ] Minimal sketch with `setup/loop` + `halo_begin` + static draw (e.g. a colored rounded rect +
      text) builds with §4.3 command; inspect `file` (static MIPS32 rel2 hard-float), check no
      `madd` (optional), collect `.rodata` size.
- [ ] Sketch adapted: add `HALO_R3PRO` 360×480 layout branch in player/volume (from proposal
      `r3pro_music_layout.h`), Linux `music.h` backend (file/HWM1 or SD MP3/WAV), include order
      `Halo.h → config/assets → music_common → sound → volume → music → player`; ensure `setup()` order
      `music_begin(); K_PRESS/K_RELEASE init; player_build(); halo_begin(update,draw,cfg); player_enter();`
      and `update()`: `halo_finger_update(); vol_tick(dt); player_tick(dt); player_update(dt);
      player_layout(HaloView());`; `draw()`: `player_draw();`.

**Phase 1 — display bring-up (device, run from /tmp under TEST-HARNESS):**
- [ ] `/dev/fb0` open/assert/mmap; shadow + owed arrays; `render_bands` with one solid test rect;
      present with signals blocked + alarm; verify index 0/1 offsets (`fbbase[1]=+692224`) on first
      use; test full-screen clear on valid=false; verify colors/gamma (`xrgb` LUT produces correct RGB
      white/grey/primaries); verify 180° orientation with corner markers (top-left Halo pixel appears
      bottom-right physical? remember panel mounting stock rotates; verify against expected physical
      upright screen, using stock UI as reference).
- [ ] Present loop with `GET_EMPTY_BUF`/`START_DMA` one frame in flight; measure partial fps (~40)
      and full fps (~11); confirm no blank/flicker; test alarm guard by intentional GET timeout (do not
      leak a buffer permanently — recover by process exit? A leaked held buffer persists across process
      exit until kernel? k03 §5.1 says held buffer lost across processes? Be careful: test only when
      able to reboot/restore; prefer not to deliberately leak).
- [ ] Backlight sysfs write and mapping; `halo_brightness`/`display_on(false/true)` test; never
      touch 0x80044620; confirm off/on wake ordering.
- [ ] Frame timing with `ticks` accumulator: animation speed matches wall time at 40 Hz; springs
      smooth (no 1/2-step jitter); clean frame issues zero ioctls (trace strace or counters).
- [ ] Halo damage→band→span correctness: text/mask/image (565 endianness), alpha/dither, item commit
      damage, partial updates leave rest of shadow/panel untouched; full-screen redraw works.

**Phase 2 — input:**
- [ ] Touch discovery via `EVIOCGUNIQ=="main_ts"`; raw record parsing (both MT Goodix and ST fallback);
      corner tap test resolves transform (`HIBY_TOUCH_FLIP`); ring newest-first, release clears;
      coordinate clamp; timestamp monotonic; stale timeout; tap/drag/fling in a test button; scroll
      list; verify no stuck touch after multi-finger frame.
- [ ] Keys: discover `adc_key`/`gpio-keys`; Power click/long timing; Previous boot click/long;
      media key bitmask via `halo_hiby_key_take`; debounce stable; wake from pretend sleep on touch/
      power/timer; `hu_swallow_touch` works (no accidental tap).

**Phase 3 — audio:**
- [ ] Open card0/dev0 via tinyalsa/raw ALSA; choose rate 44100; configure S16_LE stereo 1024×4;
      fill callback 256 mono → stereo resample; hear clean tone/sine from a test fill at 22050 input
      (verify no DSD256 pitch/speed defect = rate path right); measure CPU.
- [ ] Mixer open; set safe attenuation before PCM start; verify `halo_audio_volume` mapping (0..100)
      monotonic, 0 quiet/255; both L/R written; default 60; no reliance on Hardware Mute; test after
      pcm stop/start. Check `dac_choice` sysfs/log actual DAC type; note ES9218 vs ES9219 behavior.
- [ ] Start/stop music, underrun handling (-EPIPE prepare), thread priority, no UI stalls while
      presenting (audio thread separate), silence behavior.

**Phase 4 — integration:**
- [ ] Music sketch full flow: library/list (or HWM1 track), playback, m4a/mp3/wav/flac as chosen,
      seek/timeline, volume overlay, play/pause/next/prev via touch and keys, battery readout;
      scroll/list fps; 40 Hz partial sustained; idle clean frames zero cost; persistent prefs.
- [ ] Sleep/wake/dim; screen timeout; exit codes for supervisor; adb fallback still works (outside
      this spec but do not break supervisor assumptions).
- [ ] Memory/RSS check vs budgets; verify no writes to `/data` outside `/data/hibyui`; stdout log
      under `/tmp` size cap; no mtd access.

---

## 6. Known gaps, open questions, and device measurements still required

Ordered by impact:

1. **Touch orientation/transform (`HIBY_TOUCH_FLIP`)** [open]: static sources conflict — p33 §1.3
   observed stock flips `360-x/480-y` while p32 §6.2 rotates the blitter 180°; ARCHITECTURE.md line 80
   says "touch passes through upright (NOT flipped)" and k13 says "use touch x/y directly". Our
   consistency derivation (rotate pixels + flip touch, mirror stock) is the default; resolve with a
   one-tap corner test on device. Also verify physical vs logical screen orientation of Halo output
   (does top-left Halo text appear top-left to the user holding the player upright?).
2. **Touch report rate/timing** [open]: Goodix worker has 30 ms debounce (≈33 Hz) — measure actual
   cadence/latency with timestamps; decide whether stationary repeats (web parity) and `hf_finger_t`
   lead (`now-8ms` vs lead EMA) give acceptable drag/fling. Verify GT9XX sends stationary reports or
   needs synthesized repeats for velocity decay/hold filter.
3. **`GET_EMPTY_BUF` index behaviour** [measured partially]: fbtest observed `{0: all}` with one
   in-flight; verify with idx sentinel/rapid double-GET whether index 1 ever returns; our per-index
   `owed[2]` + `valid[2]` handles both (test both indices by forced rapid-GET in a /tmp probe if safe).
4. **TE/render pacing & 40 Hz ceiling** [measured 40.6/40.5/11.2]: confirm partial fps with Halo bands
   and text/images; confirm `dt`/tick quantisation gives correct animation speed; measure fps during
   audio playback + list scroll; determine if the ~40 Hz cap is bus/panel limit (open question) and
   whether full-frame transitions need mitigation. Check full-screen copy cost from cached shadow
   (measured 86 ms via uncached fb; our extra shadow write negligible? measure).
5. **Real `GET`/`START` failure recovery** [open]: alarm timeout path, leaked-buffer behavior and
   recovery discipline (never START after failed GET; if both leaked reboot needed). Decide whether
   process should `_exit` and let supervisor relaunch on repeated GET timeout to avoid permanent hang.
6. **Panel space-off appearance** [open]: with backlight 0 only (no SET_SLEEP), does panel stay dark or
   visibly grey? Confirm acceptable and verify no panel watchdog reset (TE idle 0.2 Hz; kernel 500 ms
   vsync_monitor resets panel if TE dies only when enabled? check behavior while display off; k03 §2.5).
7. **DAC family and ES9218 vs ES9219** [open]: target unit recorded Saber ES9218 path (`dac_choice=0`,
   driver logs `es9218`?), confirm actual dmesg `DAC is ...` after first analog port power-up; ES9218
   vs ES9219 volume init/mute differences (ES9219 unmuted loudest after port switch; ES9218 muted
   0xff). Our safe-volume-before-open + reapply after start covers both; verify audible. CS43131 units
   (dac_choice=1): port should warn/refuse or implement CS volume semantics (out of scope; Halo music
   player targets ES; clarify product requirement).
8. **Audio path details** [open]: whether S16_LE on card0/dev0 works identically to S24_LE (stock uses
   raw S24_LE; p36; our S16_LE is in both masks); whether 44.1 kHz resample from 22.05 is clean;
   `pcm_writei` blocking behavior/latency; period/periods choice; volume mapping curve audible quality
   and safe max (0 = loudest; maybe cap attenuation max at 0 dB is too loud for IEMs — owner/product
   decision); default output port (`Output Port Switch` value 1/2/3?) and whether stock leaves it at a
   default; no mixer control for Sample Format/Volume Chip; `DAC is es...` detection at boot vs first
   port selection.
9. **Keys mapping/extension** [open]: Previous is both USB-boot key at power-on and BOOT/PREV after
   boot; how should sketch treat PREV (transport prev vs home/back)? Volume keys: should port or sketch
   handle (S13 says sketch); define `halo_hiby_key_take` consumption in music sketch; long-press
   durations (Power ~1.5 s, BOOT 1.0 s) verify; adc_key debounce already ~4 samples (~40 ms).
10. **Battery fields** [open]: `vbus_mv`/`vsys_mv`/`temp10` have no direct CW2015 attrs (k12: no temp,
    only battery voltage/capacity/status/present; AXP usb voltage may exist); mapping sets 0/unknown;
    confirm sysfs path `/sys/class/backlight/pwm-backlight.0/brightness` exists on device (stock
    string) and actual max_brightness/acceptable floor; confirm `/sys/class/power_supply/battery`
    exists and `status` strings.
11. **Persistence & clock** [open]: shim `Preferences` path `/data/hibyui/halo.prefs` (dir creation,
    writable UBIFS); `HaloClock` validity threshold (2025 vs RTC 2014/2018 default) product decision;
    `settimeofday` on kernel 3.10/musl time64; `pthread_create` static musl on 3.10 (planned but not
    yet proven on device); TLS `__thread` static link on mips musl.
12. **Sketch/layout & music backend** [open]: 360×480 layout coordinates unverified visually; HWM1 file
    vs SD MP3/WAV decoder choice; `music.h`/`music_sd.h` Linux adaption; `player_rect.h`/`volume.h`
    branch; `spacing` hash omission; `HaloPager` y=448 watch geometry if used; list/nav full-frame
    grow transitions at 11 fps (avoid `halo_nav_open_from`/rect grow with `halo_damage_all` per frame);
    full-screen transitions slow.
13. **Fonts/characters** [open]: English/ASCII+baked Latin/Cyrillic subset vs localized UI; missing
    glyphs silently skip; generated `.rodata` size vs rootfs headroom; no runtime font loader.
14. **Power off** [open]: no `halo_power_off` on rectangle; if needed, app/supervisor clean exit
    semantics (ARCHITECTURE), not PMIC writes.
15. **`halo_begin` partial failure / display absent** [open]: return false if fb0 fail; if touch
    missing with cfg.touch true return false (supervisor fallback); decide behavior for audio failure
    (begin false) and whether sketch retries/fake.
16. **Panel power & AOD** [open]: brightness 0 vs display off; whether to implement pixel-level
    dimming; fake sleep vs real suspend (`echo mem` kills audio; not for music).

---

## 7. Cross-references

- Contract & mandatory/optional matrix: `docs/halo-port/port-contract.md` §2, §9.
- Render/damage exact sequence: `docs/halo-port/render-model.md` §3–§10.
- Pixel/color conversion: `docs/halo-port/draw-primitives.md` §6; proposal helper
  `app/halo/proposal/halo-draw-primitives/hiby_565_to_fb.h` (note: that helper lacks per-buffer owed
  bookkeeping; use §3.3 here).
- Frame loop proposal (superseded by §3.3 here): `app/halo/proposal/halo-render-model/hiby-band-loop.md`.
- Items/springs/finger: `docs/halo-port/ui-items.md`; lists/nav: `docs/halo-port/lists-nav-roll.md`.
- Hardware reference port: `docs/halo-port/hw-port-reference.md`; measured display:
  `docs/design/MEASURED-DISPLAY.md`; display RE: `docs/re/k01-lcdc.md`, `k03-te-vsync.md`,
  `docs/design/research/damage-present.md`.
- Touch/keys/battery/audio/display sysfs: `docs/re/k13-touch.md`, `k14-keys.md`, `k12-cw2015.md`,
  `k07-es9218.md`, `k09-alsa-mixer.md`, `k05-pcm-dma.md`, `p32-fb-backend.md`, `p33-touch-input.md`,
  `p36-alsa-gain.md`, `p43-power.md`.
- Shim: `docs/halo-port/shim.md` + `app/halo/proposal/halo-shim/`.
- Build/generator: `docs/halo-port/build-pipeline.md`; fonts/assets: `docs/halo-port/fonts-assets.md`.
- Sketch subset/layout: `docs/halo-port/apps-inventory.md` + `app/halo/proposal/halo-apps-inventory/r3pro_music_layout.h`.
- Proposal skeletons: `app/halo/proposal/halo-port-spec/` (unbuilt).
