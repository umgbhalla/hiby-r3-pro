# hw-port-reference — Halo's real-hardware half (s3_lcd4b + esp32_common)

Work item 7 of `docs/halo-port/SWARM-BRIEF-2.md`. **Static only**; no device, no build.
Sources in `~/hub/PopkaStudio` (READ-ONLY), lines as of the current checkout:
`lib/Halo/src/ports/s3_lcd4b/*`, `lib/Halo/src/ports/esp32_common/*`, shared headers,
and the browser port `studio/engine/halo_web.cpp`. Cross-checked against
`docs/design/RE-FINDINGS.md`, `docs/design/MEASURED-DISPLAY.md`, `docs/re/{k01,k09,k13,k14,k20,p32,p33,p43}`.

Labels used below: **[obs]** observed in source/RE, **[meas]** measured on device
(MEASURED-DISPLAY), **[inf]** inference, **[open]** needs device or owner decision.

---

## 0. TL;DR for the HiBy port

1. **Halo is split in two halves.** The port provides only the hardware half
   (display, frame engine, touch, sleep/keys/battery, audio, log/commands/trace)
   and the 13 shared symbols listed in `ports/README.md:35-38`. Drawing, items,
   lists, nav, springs are board-independent and compile unchanged.
2. **The LCD-4B frame engine is a free-running-scan engine.** The ESP32-S3 RGB
   peripheral blasts a 480×480 frame at 60.3 Hz continuously; a "TE" is the start
   of a pass over Halo's persistent frame buffer (`halo_lcd4b_display.cpp:13-16,
   221-226,283-294`). HiBy has no free-running scan (TE idle ≈ 0.2 Hz, **[meas]**)
   and **40 Hz present-blocking pacing** via `GET_EMPTY_BUF`. The frame loop must
   therefore be rewritten for HiBy: pacing comes from the blocking fb ioctl pair,
   not from a TE edge; the idle tick comes from a timerfd, not from a panel scan.
3. **Bands/spans stay the same.** 16-row bands (`HALO_ROWS 16`), up to 4 spans
   per band (`HALO_SPANS 4`, gap 48), per span: clear to black, call `draw()`,
   write only that span to the panel. On HiBy the write is a 565→XRGB8888
   conversion + 180° rotation into the current `/dev/fb0` buffer. Damage area
   directly sets fb bandwidth: partial stays at the 40 Hz ceiling, full frame
   drops to 11 fps (`11` **[meas]**) — avoid full-screen animation.
4. **The web port is a simplified board:** synchronous render per rAF, fixed
   `ticks/60` dt, no TE/behind-pass pacing, no two-core split, no touch-chip
   timing, no sleep/audio. Useful as a pixel/hit-test reference, **not** as a
   timing reference. HiBy must copy the board's *contract* (virtual clock,
   `hf_finger_t`, newest-first touch samples, damage model), not the web's
   timing shortcuts.
5. **Touch on the LCD-4B is a polled GT911** (`halo_lcd4b_touch.cpp:1-11`,
   `esp32_common/halo_gt911.h`), reports ~10 ms, ring of 8 newest-first samples,
   identity axes. **HiBy touch is GT9XX on evdev event6**, single-contact,
   30 ms kernel debounce (≈33 Hz ceiling), MT-only fields, and **must be
   flipped 180°** (x=359−x, y=479−y) to match the 180°-rotated fb copy
   (`docs/re/p33-touch-input.md`, `docs/re/p32-fb-backend.md` §6.2).
6. **Sleep on the LCD-4B is fake** (backlight off, frames continue) because the
   panel has no GRAM; wake is checked once per frame after release
   (`halo_lcd4b_system.cpp:40-63`). HiBy's panel *does* hold GRAM and must
   **never** get `SET_SLEEP` (`0x80044620` is a trap, `RE-FINDINGS.md:13`).
   HiBy can use backlight sysfs 0 and optionally stop presenting while asleep;
   never mirror stock's `SET_SLEEP(1)` screen-off path.
7. **Audio** on the LCD-4B is a continuation-callback I2S task for ES8311/ES7210
   (`esp32_common/halo_es_audio.cpp`). HiBy is ALSA card0 es9218 (`S16_LE`,
   mono-duplicated stereo, rate ≥32 k or software resample; volume register
   0x0F is *0 = loudest*; no microphone).
8. **Commands/log/trace** come from `esp32_common/halo_core.cpp` (Serial +
  RAM log + trace ring + `shot`/`bench`/`rec`). HiBy needs Linux equivalents
  for the mandatory symbols, but trace/shot can be null implementations like
  the web port if no host consumes them.

---

## 1. The two-half architecture and the port surface

### 1.1 Contract (`ports/README.md`)

- Board number file `ports/<board>/board.h`: `HALO_W`, `HALO_H`, `HALO_ROWS`
  (derived 16 in `halo_board.h:24-25`), `HALO_BANDS`, `HALO_PX`, optional
  `HALO_ROUND`, `HALO_SQUARE`, `HALO_COMPACT`, `HALO_FAST_VEIL`, `HALO_CPU_MHZ`,
  `HALO_TLS` (`ports/README.md:27-34`, `halo_board.h:22-32`).
- LCD-4B passport (`s3_lcd4b/board.h:5-10`):
  ```c
  #define HALO_W 480
  #define HALO_H 480
  #define HALO_PX(c) ((uint16_t)(c))   // LCD peripheral reads LE 16bpp as stored
  #define HALO_COMPACT 1
  #define HALO_SQUARE 1
  ```
  No `HALO_ROUND` → rectangle path in `halo_s3_frame.h:41-45` (`chords()` sets
  every band to full width) and `halo_nav.cpp` uses its `#ifndef HALO_ROUND`
  branches.
- Required symbols the common half links against (`ports/README.md:35-38`):
  `hb`, `hf_finger_t`, `halo_touch_samples`, `halo_damage_f`, `halo_damage_all`,
  `halo_heavy`, `halo_display_is_on`, `halo_us`, `halo_ms`, `halo_command`,
  `halo_trace_put`, `halo_trace_name`, `halo_trace_on` (plus `halo_damage`,
  public Halo.h symbols).
- The common half calls the port at runtime for: touch ring data, damage,
  timing, Display power/brightness requests (see below), and `hu_begin()`/`hp_on`
  from `halo_internal.h:8-23`.

For **HiBy**: `HALO_W 360`, `HALO_H 480`, `HALO_COMPACT 1`, **no `HALO_SQUARE`**
(it is not square), no `HALO_ROUND`, `HALO_PX(c)` identity for an internal RGB565
shadow buffer (the port converts to fb XRGB8888 itself), `HALO_CPU_MHZ` ≈ 1000
(X1000/1008 MHz CPU per `k20`, used only for profiler print math),
`HALO_TLS` = `__thread` if zig/musl MIPS TLS works, else empty on a single
render thread **[open]**.

### 1.2 File roles in the reference port

| File | What it provides |
|---|---|
| `s3_lcd4b/halo_lcd4b_frame.cpp` | `HF_FRAME_BUFFER`, include of shared `halo_s3_frame.h`, BOOT button debounce/long-press, `halo_begin`/`halo_loop` (lines 30-31,36-58,60-70) |
| `esp32_common/halo_s3_frame.h` | The actual frame engine for all S3 boards: chords, rec, helper task, `frame_task` (308-588), cmd shot/bench/rec, `halo_heavy`, `hf_begin_display` (671-681), `hf_begin_tasks` (683-706), `hf_report` (708-723) |
| `esp32_common/halo_frame_common.h` | Shared frame state/definitions: `hb`, `hf_finger_t`, damage lists + APIs (19-33), animation clock (36-46), brightness/display requests (49-62), common commands (86-96) |
| `s3_lcd4b/halo_lcd4b_display.cpp` | I2C bus+expander, ST7701 init over 3-wire SPI, continuous RGB stream via 2 bounce buffers + GDMA, band-write GDMA queue, TE/pass counters (`hd_read`, `hd_wait_te`), brightness PWM, `hd_begin` |
| `s3_lcd4b/halo_lcd4b_touch.cpp` | GT911 reset/poll task + AXP2101 PWR/battery polling, `halo_i2c` wrapper |
| `s3_lcd4b/halo_lcd4b_system.cpp` | sleep state machine (`halo_sleep/woke/wake/asleep`), `hp_frame_end` wake checks, motion/IMU stubs |
| `s3_lcd4b/halo_lcd4b_audio.cpp` | Board data for shared `halo_es_audio.cpp` (pins, amp via expander, stack size) |
| `esp32_common/halo_core.cpp` | boot stages/safe mode, log ring, command registry, trace ring, shot/sys/help |
| `esp32_common/halo_te.h` | TE counter/snapshot/wait helpers (`hd_wait_te`, `hd_te_*`) |
| `esp32_common/halo_touch_ring.h` | 8-sample newest-first touch ring (`halo_touch_samples`), release clears ring |
| `esp32_common/halo_gt911.h` | Polled GT911 state machine (`gt911_task`) |

### 1.3 Startup order

`halo_begin(update, draw, cfg)` (`halo_lcd4b_frame.cpp:60-64`):
1. `hf_begin_display` (`halo_s3_frame.h:671-681`): copy cfg/callbacks, `hc_begin(name)`,
   safe-mode check, `hd_begin(bus_hz,buffers,brightness)`, stage 4, `ht_begin()`
   (if `cfg.touch`).
   - `hd_begin` (`halo_lcd4b_display.cpp:499-601`) does: backlight dark, I2C bus +
     expander, PSRAM frame buffer calloc, `stream_task` on `HD_ISR_CORE` (starts
     GDMA channels + RGB panel with `no_fb=1`, 16-row bounce buffers, registers
     `on_vsync`/`on_bounce_empty`), allocate band buffers, reset panel and run
     `st7701_init()` (~0.9 s, bit-banged 3-wire SPI through expander), set
     brightness.
   - `ht_begin` (`halo_lcd4b_touch.cpp:92-128`) resets GT911 via expander pins,
     probes 0x5D/0x14, configures AXP2101 PWR interrupts, spawns `touch_task` on
     core 0 priority 12.
2. `pinMode(BOOT, INPUT_PULLUP)`.
3. `hf_begin_tasks` (`halo_s3_frame.h:683-706`): stage 5/6, `hc_boot_done`,
   `hu_begin()`, create semaphores, register `shot/bench/rec` + common commands
   (`hf_commands`), spawn helper if `cfg.two_cores`, spawn `frame_task` on core 1.
4. `halo_loop()` (`halo_lcd4b_frame.cpp:66-70`): `hc_loop()` (serial commands +
   trace tick), `hf_report()` (print stats), `delay(5)`.

HiBy equivalent: no `hc_begin` Serial stage machine, no core pinning, no
`stream_task`; open `/dev/input` + `/dev/fb0`, spawn touch thread, spawn frame
thread (or run in main loop) after drawing assets are ready. If a 5 s crash
watchdog/safe-mode guard is wanted, implement it with a small state file instead
of RTC_NOINIT **[optional]**.

---

## 2. Frame engine and pacing (the important part)

### 2.1 LCD-4B physical pipeline

- **Panel**: 480×480 ST7701 over 16-bit RGB bus, 520×510 clocks/frame, 16 MHz PCLK
  → 60.3 Hz (`halo_lcd4b_display.cpp:46-49,458-473`). It keeps no GRAM; `no_fb=1`
  mode means the LCD_CAM peripheral reads PSRAM through **two 16-row bounce
  buffers in internal RAM** (`BB_ROWS 16`, `HD_BURST 64`, `HD_SPAN 32`;
  `38-39,464-473`).
- **One PSRAM frame buffer** owned by Halo (`fb`, 480×480×2 = 450 KB,
  `527-533`). A GDMA M2M pair (`bm`) fills each bounce buffer from `fb` when the
  LCD finishes the other (`on_bounce_empty`, `268-306`, `fill_start 232-243`).
  A second GDMA M2M pair (`wm`) copies each drawn band from its staging buffer
  into `fb` (`355-373`). Two DMA engines are needed because PSRAM is one bus:
  writing PSRAM while the LCD reads it would blink the screen (`5-12`).
- **Band staging buffers**: `MAX_BUFS 4`, each `HALO_ROWS*HALO_W*2` bytes internal
  DMA memory; free/used via counting semaphore (`free_sem`, `379-417`).
- **"TE" = start of a pass** over `fb`, i.e. `on_bounce_empty` with
  `pos_px == 0` (`283-294`). `te_count++`, `te_rise`, `te_period`; waiters get
  `vTaskNotifyGiveFromISR`. This TE is **not** the panel's VSYNC pin; panel VSYNC
  (`on_vsync 312-326`) only measures `te_blank` (pass start → LCD first row,
  `1480 us` default, measured with `ACTIVE_LEAD_US=634`).
- **Behind-pass writing / no tearing**: the pass reads `fb` top-to-bottom, 16
  rows per fill; `fill_start` updates `read_rows/fill_pass` and `bm_eof`
  timestamps `read_at[chunk]` (`232-257`). `hd_read(pass, rows)` returns true
  once the current pass has read rows `< rows` or a new pass started
  (`328-330`); `hd_read_eta(rows)` predicts when via `read_at` (`332-336`).
  The frame engine waits for a band's rows to be read, then queues its copy via
  `hd_send` (`424-461`, `read_wait 297-303` in `halo_s3_frame.h`). Thus every
  band of one frame lands in `fb` behind the same pass and the next pass shows
  the whole frame together (`16-18`).

### 2.2 `frame_task` sequence (`esp32_common/halo_s3_frame.h:308-588`)

1. Init: wait task/timer, `band_cost[]=300`, `chords()`, `halo_damage_all()`,
   `halo_subpixel=false`, `m_update(1.0f/60)` (the first update happens before
   the first frame, `312-320`), init `plan_te/plan_show/show_t`.
2. **Wait for TE**: `hd_wait_te(plan_te, 50)` (`337`, impl `halo_te.h:15-22`).
   Under `HF_FRAME_BUFFER` `plan_chase` is always true (`326-327,355-356`).
3. Apply queued brightness/power requests between frames (`342-343`).
4. **Snapshot damage**: copy `dmg[]` under `dmg_mux`, clear bands, sort spans
   (`345-350`).
5. Per band, clamp spans to chord and (for `HF_FRAME_BUFFER`) round x to
   `HD_SPAN` blocks and merge touching spans (`367-383`). This rounding exists
   because the DMA writes PSRAM in 64-byte bursts; **HiBy does not need it**.
6. Per span:
   - acquire staging buffer (`hd_buffer` or `hd_buffer2`; blocks on `free_sem`
     when all are queued, `379-396`);
   - set `hb = {buf, y, rows, x0, x1, x0, w}`, clear span to black, call
     `m_draw()` (`169-181` helper / `424-453` main). Optional second core
     (`cfg.two_cores`) splits wide spans at an adaptive boundary and runs the
     right half on `helper_task` (169-181, 394-446). **HiBy is single core** →
     `two_cores=false` path (`447-453`).
   - under `HF_FRAME_BUFFER`: `read_wait(te, y+rows)` (`297-303`, called at
     `414,456`), then `hd_send(x0,y,w,rows)` queues the band copy (`460`);
   - update `band_cost[b]` EWMA (`463`).
7. If any bands: `hd_wait_idle()` (`469`, impl `414-417`), compute `frame_us`,
   missed/late stats (`465-480`). If no bands: `still++`; after 6 empty frames
   re-allow ahead/behind mode changes on non-frame-buffer boards (`486-493`;
   irrelevant when `HF_FRAME_BUFFER`).
8. `hp_frame_end()` (`507`) — sleep request/wake logic, once the frame is on
   screen.
9. **Plan next frame** (`509-541`): snapshot `(te_now, te_now_t)`; `plan_te` =
   next TE not earlier than `te_now` (or `te_now+1`), never two frames in one
   pass (`517-519`); `plan_show = plan_te + plan_chase`; compute
   `show_t = te_now_t + (plan_show-te_now)*te_period + te_blank` (or now if no
   TE signal, `521-522`). Update `lead_avg` EWMA of `(show_t - p0)` (`524-526`);
   set **`hf_finger_t = show_t - (lead_avg + 8000)`** (`527`) so the finger is
   sampled at a fixed distance before the frame is displayed.
10. **Animation clock** (`528-541`): `dt = constrain((show_t - show_prev)/1e6,
    0.001f, 0.1f)`; if paused/fixed `dt=1/60`; `m_clock += dt`; `halo_subpixel=false`;
    `m_update(dt)` (after drawing the current frame, preparing the next).
    `update_us` tracked; damage created by this update will be drawn on the next
    loop iteration.
11. Non-frame-buffer "ahead vs behind" adaptation (`542-564`) and `heavy_req`
    handling (`466`); **with `HF_FRAME_BUFFER` always behind**, so none of the
    plan_chase heuristics apply. `halo_heavy()` sets `heavy_req=4`
    (`666-668`), effectively a no-op for LCD-4B / HiBy.
12. `shot_req` copies `hd_fb()` behind cache sync (`565-574`); report every
    `cfg.report_ms` (`576-585`); `halo_trace_pump()` (`586`).

### 2.3 Timing/clock key facts (for parity on HiBy)

- **Animation time is display time**, not update time: `dt` comes from the
  planned show instant of a pass (board) and `hf_finger_t` from the same instant
  minus measured lead minus 8 ms (`halo_s3_frame.h:521-527`). This is why
  `halo_ui.cpp:182-212` can interpolate touch samples at `hf_finger_t` without
  jitter.
- **Virtual time** lives in `halo_frame_common.h:36-46`: `m_clock` µs counter;
  `halo_us()`/`halo_ms()` are virtual (reset/pause/step/slowmo aware), while
  `trace_now()`/touch `t_us`/`hf_finger_t` are the hardware monotonic µs clock
  (`Halo.h:720-722` → `esp_timer_get_time()`).
- **Pause/step/slow/fixed**: `vt_paused/vt_fixed/vt_steps/slowmo` and commands
  `pause/resume/step/clock slow|fixed/slow/bright/boot/redraw/prof`
  (`halo_frame_common.h:86-96`). The web port implements a subset and lacks
  `clock fixed` / `prof` (`halo_web.cpp:396-429`).

### 2.4 What the web port does differently (`studio/engine/halo_web.cpp`)

- **No hardware pacing.** `web_frame(now_ms, ticks)` is called by the page's
  rAF (at most 60 Hz); `ticks` (1..4) = number of 1/60 s periods since last call
  (`halo_web.cpp:8-10,456-482`). `dt = ticks/60` (or 1/60 when paused) — fixed
  nominal display periods, no TE, no measurement, no behind-pass logic.
- **Render is synchronous** in the same call after `m_update`: `render()`
  (`159-180`) loops bands, clears span in a single reusable `band_buf`, draws,
  and `band_out` (`145-157`) writes into a persistent `panel[]` RGB565 array
  and converts to RGBA for the page. It returns `last_bands` so the page can
  skip repainting; dirty rect (`dirty[]`) is the union of drawn spans; a
  brightness change forces a full dirty frame (`shade 131-143`).
- **One core**, no 2-band split, no DMA, no staging ring.
- **Touch** (`182-211,486-495`): page sends `web_touch(down,x,y,t_ms)`; samples
  in `ts[16]` newest-first; `TS_GAP=8000` collapses moves faster than 8 ms into
  the newest sample; while held, `web_frame` synthesizes repeats every 10 ms
  after a report is 40 ms old (`465-466`), matching the board chip idea. On
  button-up it clears `ts_n=0` immediately (`493-494`). `hf_finger_t =
  page_us - 8000` (`468`) — same "now − 8 ms" flavour as the board's
  lead-compensated constant, without a lead average.
- **Time base divergence**: web `m_clock` starts at `1000000` (`103`); board
  `m_clock` starts 0 (`halo_frame_common.h:36`). Irrelevant to absolute times
  but means portable sketches should not assume `halo_ms()` origin.
- **Sleep**: fake sleep also on web; `wake_check()` runs inside `web_frame`
  before `m_update` (`351-359,475`), touching sets `woke_touch`; boot/motion
  commands wake. No touch-release arming/boot-swallow sophistication of the
  board, though `hu_swallow_touch` is called on touch wake (`354`).
- **Missing board features** (callers get honest "no"): I2C, audio, mic, real
  battery (constant, `300-302`), IMU (false), display backlight is simulated in
  pixels not hardware (`shade`), trace is a no-op (`237-240`), `halo_loop()`
  empty (`436`).
- **Same across both**: `Halo.h` public API shape, `halo_spans.h` damage→span
  algorithm, `halo_ui.cpp` finger interpolation driven by `hf_finger_t`,
  `HALO_ROWS 16`, `HALO_SPANS 4`, clear-span-then-draw per span.

### 2.5 Consequence for HiBy: replace TE pacing with present-blocking pacing

Measured HiBy facts (`docs/design/MEASURED-DISPLAY.md`, `docs/design/RE-FINDINGS.md`
§1, `docs/re/k01-lcdc.md`):
- fb is 360×480 XRGB8888, stride 1440, 2 buffers of 692,224 B (`0xA9000`),
  `smem_len=1,384,448`, mmap whole range, per-buffer base
  `mmap + ((smem_len/2)*idx & ~3)` (`p32 §6.2` lines 174-177).
- Two private ioctls: `GET_EMPTY_BUF 0x80044660` (returns buffer index, blocks
  in a 2 ms `msleep` scan loop until one is free) and `START_DMA 0x80044661`
  (marks last-get buffer queued, arg ignored). EOF IRQ frees it. **Never**
  `SET_SLEEP 0x80044620` (FBIO_WAITFORVSYNC number = panel suspend).
  `WAIT_IDLE 0x80044630` busy-waits. `GET_INFO` returns `-EFAULT`.
  (`RE-FINDINGS.md:5-22`, `k01-lcdc.md:428-435,488-515`.)
- Enter/leave critical pair must block signals (a death between GET and START
  leaks a held buffer; two leaks hang every future GET forever). Validate
  `idx ∈ {0,1}`; never START after a failed GET; consider an alarm/timeout
  guard like `app/test/fbtest.c:52-73`.
- **TE is event-driven per DMA** (`te_active ≈30-40 Hz` while presenting,
  `te_idle ≈0.2 Hz`), **not** a free-running signal. Do **not** wait for TE.
- Ceiling **≈40.6 fps** with no copy, **≈40.5 fps** with small (40×40) damage;
  present latency partial ≈25 ms = the blocking GET wait; **full-screen ≈11.2 fps**
  (copy 86 ms dominated by ~8 MB/s uncached fb writes); fb write bandwidth is the
  enemy; idle draw cost is zero because the panel holds its own GRAM.

Recommended HiBy frame-slide (port-local, do **not** include `halo_s3_frame.h`
unchanged; reuse `halo_frame_common.h` ideas and `halo_spans.h`):

```
state: monotonic_us clock clk = CLOCK_MONOTONIC;
       uint32_t m_clock (virtual, starts 0), virt flags (pause/step/slowmo/fixed);
       uint16_t shadow[360*480];          // persistent RGB565 "upright panel memory"
       fb = mmap(/dev/fb0, smem_len);     // XRGB8888, stride 1440, 2 buffers
       for each buffer b in 0,1: pending[b] spans list (starts = full screen)
       m_update(1/60); halo_damage_all();

loop:
  now = mono_us();
  // 1) snapshot damage under mutex, clear dmg[] (like halo_s3_frame.h:345-350)
  // 2) draw each damaged band/span into shadow IN PLACE under hb:
  //      hb = { shadow + y*360, y, rows, x0, x1, 0, 360 }   (row pointer math works:
  //      halo_row(y)=buf+(y-hb.y)*w-bx); clear x0..x1 to 0 then m_draw()
  //    (single core; no helper; no HD_SPAN rounding needed)
  // 3) if there was any damage:
  //      block SIGINT/SIGTERM/SIGHUP [+ SIGALRM guard]
  //      ioctl(GET_EMPTY_BUF, &idx)         // blocks until previous DMA EOF (~25 ms)
  //        check rc==0 && 0<=idx<=1; on failure back off and retry without START
  //      copy all pending[idx] spans from shadow -> fb_buf(idx), converting
  //        565 -> XRGB8888 and rotating 180°; clear pending[idx]
  //      ioctl(START_DMA, &zero)            // arg ignored, pass &zero
  //      unblock signals
  //      last_show = now (or now + small lead estimate)
  //      mark same damage pending for the *other* buffer too (so a later idx
  //        switch catches up without a permanent stale region)
  //    else:
  //      no GET/START at all; panel holds GRAM, zero bus cost
  // 4) hp_frame_end() analog (sleep request / wake check) once per iteration
  // 5) animation clock for the next frame:
  //      dt = clamp((show_est - last_show)/1e6, 0.001, 0.1)  (board clamp)
  //      m_clock += dt; halo_subpixel=false;
  //      hf_finger_t = show_est_us - (lead_avg + 8000)   // or mono_us()-8000
  //      m_update(dt)   // produces next frame's damage
  // 6) if no damage was pending/drawn: sleep to next idle tick via
  //      timerfd/clock_nanosleep (~16.7 ms, 60 Hz update semantics as board's
  //      free-running TE; poll evdev fds for touch/keys), then loop.
```

Details/pitfalls:
- **Band draw target**: the board uses transient band buffers because it must
  feed a DMA queue; HiBy can draw directly into a persistent full RGB565
  shadow, then convert only damaged spans. Keep the board's "clear damaged span
  to black, then `draw()`" semantics exactly (web `render()` does the same,
  `halo_web.cpp:171-174`) — Halo's damage contract requires every sketch to
  damage old+new bounds.
- **565→XRGB8888 pixel word**: `jzfb_check_var` sets fmt_order 1 ⇒ red offset16
  len8, green offset8 len8, blue offset0 len8, transp offset24 len8, 32 bpp
  (`k01-lcdc.md:347-352`). Use word `0x00RRGGBB`; expand 5/6/5 like the web
  converter (`x5[i]=i*255/31`, `x6[i]=i*255/63`, `halo_web.cpp:391-392`), i.e.
  `r8 = (c>>11)*255/31`, `g8=((c>>5)&63)*255/63`, `b8=(c&31)*255/31`,
  word `(r8<<16)|(g8<<8)|b8` (alpha/transp byte irrelevant to LCDC; using 0
  matches XRGB naming; stock blitter copies words without alpha,
  `p32 §6.2`). Panel link is RGB565 but kernel converts the 32bpp fb internally
  (`RE-FINDINGS.md:5-18`); do not try to write RGB565 to `/dev/fb0`.
- **180° rotation** (same as stock blitter and fbtest): source band pixel
  `(x, y+r)` → fb pixel `(359-x, 479-(y+r))`; row stride 1440 bytes; write
  rows descending, columns descending. `p32 §6.2` lines 186-199 confirms stock
  maps `(i,j)->(xres-1-x-i, yres-1-y-j)`; `app/test/fbtest.c:42-44` uses
  `(SH-1-y)*PXROW + (SW-1-x)`. No clipping hazards if spans are clamped to
  `[0,359]x[0,479]`.
- **Double-buffer staleness** (`p32 §7 lines 285-293`, §10 #1): the kernel
  returns the *lowest free* index, and after idle both are free; fbtest
  measured `get_index_hist {0: all}` (`MEASURED-DISPLAY.md:16`) meaning its
  tight GET/START loop always got buffer 0 in practice, but the kernel state
  machine allows index 1 when a second GET happens before EOF/free
  (`k01-lcdc.md:444-455,488-503`) and `p32` explicitly warns a partial update
  written to only one buffer can leave the other stale. The `pending[2]` span
  bookkeeping in the sketch above is the robust fix; it costs a copy to both
  buffers only when both are actually used. **[open]** confirm on device with
  a modified fbtest printing raw GET index on every call (single-frame loop and
  a rapid double-GET variant).
- **Pacing/update cadence**: while animating, each loop iteration blocks in GET
  (~25 ms with partial damage) → natural ≈40 Hz; `dt` tracks real elapsed
  microseconds clamped like board (`1ms..100ms`). While idle, no GET/START;
  use timerfd/poll at ~60 Hz for `m_update` so timers/clock-driven sketches
  still tick and produce damage (board's free-running TE does this implicitly).
  Don't spin: if the last present completed with no new damage, sleep until
  next tick or wake event.
- **Latency alignment**: board's `show_t` is the pass that displays the frame
  (one pass later). On HiBy the frame becomes visible after `START_DMA` + SLCD
  DMA (~up to 25 ms); simplest parity is `hf_finger_t = mono_us() - 8000` just
  before `m_update` (same as web line 468); optional smarter version maintains
  `lead_avg` EMA of estimated present/show latency and sets
  `show_est - (lead_avg + 8000)` like `halo_s3_frame.h:524-527`. Keep touch
  `t_us` and `hf_finger_t` on the same monotonic µs base (`trace_now()`).
- **Full-screen damage**: 86 ms copy (~11 fps). Halo's nav transitions
  (`halo_nav.cpp`) damage large areas; music UI should avoid full-screen
  slide/fade loops; static full-screen redraw on page change is acceptable.
- **Never call** `0x80044620` (SET_SLEEP/FBIO_WAITFORVSYNC), and avoid writing
  `SET_SLEEP` through any generic fbdev helper. `0x80044630` WAIT_IDLE is a
  busy-wait loop; not needed when GET already blocks for EOF.
- **`halo_heavy()`**: on `HF_FRAME_BUFFER` boards `heavy_req` only decrements
  when bands are drawn (`halo_s3_frame.h:466`) and does not change `chase`
  (always true); on HiBy make it a no-op (web also no-op, `halo_web.cpp:100`).
- **`HALO_SPANS` rounding**: board `HF_FRAME_BUFFER` rounds spans to HD_SPAN
  only for DMA burst alignment; HiBy can keep `& ~1` like web (`halo_web.cpp:168`)
  or exact pixels; merging spans already done by `halo_spans_add`.

---

## 3. Touch

### 3.1 LCD-4B reference

- Hardware: GT911 at I2C 0x5D (fallback 0x14), INT/RST on TCA9554 expander
  pins, so **polled, not interrupt-driven** (`halo_lcd4b_touch.cpp:1-8,92-104`).
  Shared polling state machine in `esp32_common/halo_gt911.h`:
  - report cadence **~10 ms** while a finger is down; after a report wait 8 ms
    (`REPORT_AFTER_US 8000`) then poll until next report; when asked 200+ times
    without answer sleep 1 ms (`halo_gt911.h:13-14,33-40`);
  - status reg `0x814E`: bit7 new report, bits0-3 finger count; 8 bytes/finger
    from `0x814F` (track id, x lo/hi, y lo/hi, size); write 0 to `0x814E` to
    take report (`halo_gt911.h:3-5,21-24`);
  - count 0 → release ring; count 1..5 → follow `track` id across reports;
    if tracked finger gone and another remains, treat as `release("finger
    changed")` instead of jumping (`69-78`); timeout `RELEASE_US 100000` with
    no new report releases (`52-56`); lift (`n<1`) clears ring immediately
    (`58-64`); coordinates clamped to `HALO_W-1/HALO_H-1` (`79-82`);
  - `point(&x,&y)` callback for board orientation; LCD-4B passes identity
    `[](int*,int*){}` (`halo_lcd4b_touch.cpp:84`, "the panel's own axes").
- Ring (`esp32_common/halo_touch_ring.h`): `HIST 8`, `hist_head`, newest first;
  `halo_touch_samples(out,max)` copies up to max newest-first under IRQ-critical
  (`11-17`); `touch_put` increments head and logs down/move (`32-41`);
  `release(why)` clears `hist_n=0` (`23-30`). Note: **empty ring = no finger**;
  Halo core's `halo_finger_update` interprets only the samples, not a separate
  down flag (`halo_ui.cpp:162-223`).
- Task: `touch_task` pinned core 0, priority 12, stack 4096; `gt911_task` passes
  `pmu_poll(),battery_poll()` as idle hook (`halo_lcd4b_touch.cpp:83-85,125`).
- Halo core side (`halo_ui.cpp:162-223`): computes velocity from latest samples
  within 60 ms, interpolates between samples bracketing `hf_finger_t`,
  extrapolates at most 8 ms ahead, synthesizes press/release/tap/drag/swipe
  from sample presence/history; `hu_swallow_touch()` suppresses a wake touch
  until release (`halo_ui.cpp:226-238`).

### 3.2 Web touch reference (`halo_web.cpp:182-211,465-495`)

- Page sends down/move with event timestamp; `ts[16]` newest-first.
- `TS_GAP=8000` µs: moves closer than 8 ms to the previous-oldest sample only
  replace the newest (`ts[0]`), approximating the ~10 ms chip report cadence;
  while held, `web_frame` synthesizes repeats every 10 ms once the newest report
  is >40 ms old (`465-466`), keeping velocity 0 (no fling) while stationary.
- `ts_push` never moves backwards in time (`ts[0].t_us+1` clamp), clamps
  coordinates; up event clears both `ts_n` and `ts_reps` immediately.
- `hf_finger_t = page_us - 8000` every frame. No lead average.
- Note the web's ring is 16, not 8; only `max` requested by `halo_ui` (8) is
  returned (`193-197`).

### 3.3 HiBy touch port spec (evdev GT9XX → Halo ring)

Evidence: `docs/re/k13-touch.md` §1/§4, `docs/re/p33-touch-input.md` §1,
`docs/re/p32-fb-backend.md` §6.2.

- Device: `/dev/input/event6` on the known unit (`GT9XX-TS`, uniq `"main_ts"`),
  but **discover by `EVIOCGUNIQ == "main_ts"`** across `/dev/input/event*`, not
  hardcoded number (`p33` §1.1; kernel sets uniq at `goodix_ts_probe`,
  `k13` §4.2). Open `O_RDONLY` (blocking) in a dedicated touch thread or
  register fd in the main `poll/epoll` set with timerfd.
- Kernel driver capabilities (`k13` §4.2): single-contact only; accepts 0 or
  1 contact, **drops frames with ≥2 contacts including release**; emits
  `EV_KEY BTN_TOUCH(330)`, `EV_ABS ABS_MT_POSITION_X/Y` (0..360 / 0..480),
  `ABS_MT_TOUCH_MAJOR`, `ABS_MT_WIDTH_MAJOR`, `ABS_MT_TRACKING_ID`, then
  `EV_SYN SYN_MT_REPORT` and `SYN_REPORT`; **no `ABS_X/ABS_Y`, no `ABS_MT_SLOT`**.
  Also has virtual-key capability bits KEY_MENU/HOME/BACK declared but
  observed never emitted on this board; ignore EV_KEY events other than
  `BTN_TOUCH`.
  - Also parse `ABS_X`/`ABS_Y` as fallback for gslx680/ft6x06 (ST-only
    devices, `k13` §1/§5) in case touchscreen variant differs; they emit
    `ABS_X/Y`, `ABS_PRESSURE`, `BTN_TOUCH` and no `ABS_MT_*`.
- Debounce/cadence: 30 ms delayed work in kernel (`msecs_to_jiffies(30)`),
  ≈33 Hz ceiling, adds up to ~30 ms latency (`k13` §4.3/§1 line 5). Do not
  expect >33 Hz reports; parse every `SYN_REPORT` batch.
- **Coordinate transform**: raw kernel coordinates are panel-native 0..360 /
  0..480 (transform flags all 0, `k13` §4.1). Stock userspace flips to UI
  coordinates `x' = 360 - x`, `y' = 480 - y` (`p33` §1.1, observed high:
  `0x473e..` constants 0x168/0x1e0). Because our fb copy is also rotated 180°
  (same convention as stock blitter, p32 §6.2), the Halo port must apply the
  same 180° mapping with in-range values: **`x_ui = 359 - x_raw`, `y_ui =
  479 - y_raw`**, then clamp to `[0,359]x[0,479]`. `k13` §1 bullet 6 says
  "rotate pixel output 180 and use touch x/y directly"; that assumes UI coords
  are panel coords. For Halo (upright UI coordinates) use the flip as `p33`
  observed in stock; keep the display-copy rotation and touch flip consistent
  — **[open]** verify touch corner orientation on device (tap known corner).
- Evdev parsing loop (thread):
  ```
  pending_down=false; have_xy=false; x=y=0; last_report=now;
  read(evfd, evs...) in chunks; for each input_event:
    EV_KEY BTN_TOUCH: pending_down = (value != 0)
    EV_ABS ABS_MT_POSITION_X | ABS_X: x = value
    EV_ABS ABS_MT_POSITION_Y | ABS_Y: y = value
    EV_SYN SYN_REPORT:
       t = mono_us();                      // hardware monotonic clock, same as hf_finger_t
       if (pending_down && have_xy):
          xf = clamp(359 - x_raw, 0, 359); yf = clamp(479 - y_raw, 0, 479);
          touch_put({xf,yf,t});            // ring newest-first (same as halo_touch_ring.h)
          down=true; last_report=t;
       else if (!pending_down):
          if (down) release("lift"); down=false;  // hist_n=0 immediately
       // ST devices may omit BTN_TOUCH? treat presence of ABS after prior down; not expected
    EV_SYN SYN_MT_REPORT: ignore
  ```
  - Ring: same 8-entry newest-first structure as `halo_touch_ring.h`; protect
    with pthread_mutex/atomic; `release()` clears `hist_n=0`. Optional
    watchdog: if `down && mono_us()-last_report > 100000` (100 ms, matching
    gt911 `RELEASE_US`) call `release("timeout")` — needed because a dropped
    ≥2-finger frame can lose the lift event (`k13`).
  - Do **not** synthesize repeats while stationary unless you want exact web
    parity: Halo's `halo_ui` treats `hist_n>0` as finger-down indefinitely and
    velocity computes from sample timestamps; kernel sends reports every 30 ms
    while touching anyway. (Adding stationary repeats with same x,y is harmless
    and makes velocity fall to 0 cleanly; web does it. **[optional]**)
  - Timestamp `t_us` must be on the same monotonic µs clock as `hf_finger_t`
    (`trace_now()`/`esp_timer_get_time()` shim = `clock_gettime(CLOCK_MONOTONIC)`).
- **Wake/sleep touch interaction**: mirror `hp_frame_end`
  (`halo_lcd4b_system.cpp:40-63`): when asleep, arm only after seeing no finger
  (`hist_n==0` / no touch), then first down wakes with `HALO_WAKE_TOUCH` and
  calls `hu_swallow_touch()` so that press is not a tap until release
  (`halo_ui.cpp:226-238`). If sleep is implemented by stopping presents, make
  sure touch thread still runs/polls so it can wake.
- Definition of done for touch: tap/drag/fling in a Halo list at ≥30 Hz input
  with correct corner mapping; lift clears ring within one report; no stuck
  finger after ≥2-contact frame; wake swallow works.

---

## 4. Buttons, battery, sleep/system (`halo_lcd4b_system.cpp`, `_touch.cpp`, `_frame.cpp`)

### 4.1 Reference behaviour

- **BOOT button** (GPIO0): read once per frame in `halo_boot_click()`
  (`halo_lcd4b_frame.cpp:44-52`); 2-sample stable filter (`hist & 3 == 0`
  pressed after two frames down following two up), tracks `boot_down_ms`;
  `halo_boot_long()` fires once after `HALO_BOOT_LONG_MS` (1000 ms,
  `Halo.h:52`) while held (`54-58`); command `boot`/`boot long` injected via
  `boot_cmd`/`boot_long_cmd`; `hf_swallow_boot()` marks the wake press as
  already counted (`40-42,48`).
- **PWR button** (AXP2101 on I2C): polled every 100 ms register 0x49 bits 3
  (click after release) / 2 (long while held), cleared by writing same bits,
  ORed atomically into `pwr_ev` (`halo_lcd4b_touch.cpp:66-80`); `halo_pwr_event`
  returns-and-clears (`78-80`). Comment: long ~1.5 s; holding 6-10 s hardware
  power-off. `pwr`/`pwr long` command also injects (`122-124`).
- **Battery** (AXP2101): polled every 2 s in touch task idle; registers 0x00,
  0x01, 0xA4, 0x34/35, ADC 0x38/3A/3C; snapshots under critical section
  (`halo_lcd4b_touch.cpp:43-64`); `halo_battery()` returns copy (`59-64`);
  command `battery` logs it (`116-121`).
- **Motion/steps/IMU**: honest false/0 stubs (`halo_lcd4b_system.cpp:65-85`).
- **Sleep** = fake (see TL;DR). `halo_sleep(ms)` sets request; `halo_wake()`
  cancels; `hp_frame_end` runs after each frame:
  - if `wake_req` → cancel sleep/request (`42`);
  - if `sleep_req` → enter asleep, reset `boot_armed=touch_armed=false`,
    record `asleep_at_us` (`43-47`);
  - while asleep: `gone_ms` since asleep, read BOOT level and
    `halo_touch_samples(&s,1)`; arm BOOT once released, arm touch once no
    finger; wake when timer elapsed (`HALO_WAKE_TIMER`), or armed BOOT pressed
    (`HALO_WAKE_BOOT` + `hf_swallow_boot()`), or armed touch down
    (`HALO_WAKE_TOUCH` + `hu_swallow_touch()`); sets `woke` for next update's
    `halo_woke()` (`40-63`).
- **Brightness / screen on-off**: `halo_brightness(level)` / `halo_display_on(on)`
  only set request variables (`halo_frame_common.h:49-62`); frame task applies
  them between frames via `hd_set_brightness`/`hd_set_power` (`halo_s3_frame.h:342-343`).
  Display on-off on LCD-4B only controls backlight; panel stream continues
  (`halo_lcd4b_display.cpp:431-433`). `halo_display_is_on()` returns flag.

### 4.2 HiBy mapping

- **Brightness**: `/sys/class/backlight/pwm-backlight.0/brightness`
  (`p32` §11 line 325, `p43` §5); stock 0..100 maps raw PWM
  `trunc(x/100*241)+14` (14..255), screen-off writes 0 (`p43` §5/p32 §11).
  Choose one canonical mapping for Halo 0..255: either `raw = 14 +
  (level*241+127)/255` for level>0 and 0 for off, or convert to 0..100 stock
  scale then same formula; write as decimal, cache last value, apply between
  frames (bright_req/power_req pattern). **[open]** confirm max_brightness and
  acceptable floor; stock clamps UI to 1..100 with default 50.
- **Screen off / sleep**: write backlight 0; **never** call `SET_SLEEP`
  (`0x80044620`) or stock's screen-off sequence (`p43`: backlight 0 +
  `SET_SLEEP(1)`; screen-on `SET_SLEEP(0)` + `FBIOPAN_DISPLAY` + 100 ms +
  restore brightness). For Halo display-off: set `disp_on=false`, backlight 0,
  and (optionally) stop issuing GET/START while off; keep frame loop/timer
  running for wake checks and updates (the panel holds GRAM). On wake, force
  `halo_damage_all()` (or keep shadow valid and present pending spans) before
  turning backlight on. Note Halo's `halo_ui` hides finger while
  `!halo_display_is_on()` (`halo_ui.cpp:226` comment/block).
- **Fake vs real sleep**: HiBy could genuinely stop presenting while asleep
  (idle TE 0.2 Hz; GRAM holds picture), unlike LCD-4B. If you keep `m_update`
  running while asleep (Halo's fake-sleep contract used by apps that draw dim
  clock/Always-On), you would still not present unless sketch damages; simplest
  and safest first version is LCD-4B-style fake sleep: update loop continues
  with backlight off, plus optionally skip presenting while asleep until
  wake+redraw **[open design choice]**.
- **Keys**: HiBy physically has (k14): ADC key resistor ladder on AXP202
  ADC ch1 polled ~10 ms: PlayPause ADC 2400-2799 (keycode 164), Next 1600-1999
  (163), VolUp 0-19 (115), VolDown 800-1199 (114), 4-sample debounce; GPIO
  keys (active-low, edge IRQ): Previous GPIO60 keycode 165 (not wakeup),
  Power GPIO63 keycode 116 (wakeup). Kernel exposes them on evdev
  (`adc_key`, `gpio-keys`) alongside touch device.
  - Halo non-round public API only has `halo_boot_click()`/`halo_boot_long()`
    and `halo_pwr_event()` (`Halo.h:49-68`). Map **Power → HALO_PWR_CLICK/LONG**
    (like LCD-4B AXP PWR), with debounce/long logic in port (~1.5 s long,
    click on release). Use **Previous** (or another key) as the "BOOT" button
    for `halo_boot_click`/`long` (edge-based; press/release). PlayPause/Next/
    Vol keys have **no Halo API** on rectangular boards — music sketches either
    need an added port API/commands or ignore them **[open; belongs to item 8/11
    apps + PORT-SPEC]**. Volume keys could be handled directly by the audio
    port (adjusting ALSA volume) and Play/Next by sketch commands; decide in
    synthesis item 11.
  - Wake sources on HiBy: touch evdev, Power key (wakeup-enabled), timer.
    Previous is not a wakeup source per k14. PWR wake should report
    `HALO_WAKE_PWR` or wake plus `HALO_WAKE_PWR` flag (`Halo.h:131` defines
    HALO_WAKE_PWR; non-round path lacks pwr_key_event edges; simplest: set
    `woke = HALO_WAKE_PWR` and deliver press via `halo_pwr_event`).
- **Battery**: read `/sys/class/power_supply/` (prefer dir named `battery`,
  CW2015, `p43`/`p34` context; fields capacity/voltage_now/status/present into
  `HaloBattery` structure `Halo.h:71-83`), cache 2 s; `percent`/`mv`/`usb`/
  `charging`; `temp10` optional. Don't touch AXP/I2C for this.
- **Motion/IMU/steps**: no use in music player; honest stubs returning
  false/0 like LCD-4B (`halo_lcd4b_system.cpp:65-85`) and web.

---

## 5. Audio (`halo_lcd4b_audio.cpp`, `esp32_common/halo_es_audio.cpp`)

### 5.1 Reference pattern

- Board config struct `HaloEsAudio` (`halo_es_audio.h:10-17`): I2S pins,
  `device(addr)` lookup, `amp_init()`, `amp(bool)`, audio task stack. LCD-4B
  passes pins MCLK5/BCLK16/LRCK7/DOUT6/DIN15, expander-controlled speaker amp,
  stack 3072 (`halo_lcd4b_audio.cpp:11-17`).
- Shared driver (`halo_es_audio.cpp`):
  - I2S standard stereo 16-bit, ESP32 master, `FRAMES 256` DMA frames, 6 DMA
    descriptors, `auto_clear=true` (`35-38,168-215`);
  - audio task (`121-145`): loop calls sketch `fill_cb(mono, 256)` → duplicates
    mono into stereo buffer → `i2s_channel_write` up to 200 ms; if fill returns
    0 for >150 ms silence, turns speaker amp off and sleeps 10 ms (DMA sends
    zeros); if data resumes turns amp on;
  - `halo_audio_begin(fill, sample_rate)` starts bus/chip once; if already running
    keeps rate and only sets fill if absent (`168-219`); volume 0..100 maps to
    ES8311 reg 0x32 (`76-78,221+`); microphones via ES7210 on same I2S pair,
    ring in PSRAM 16384 samples (~1 s at 16 k), `halo_mic_*` (`252-295`).
- Halo public audio API is deliberately tiny (`Halo.h:96-115`): `fill(buf,n)`
  returns count mono int16; `halo_audio_volume/get_volume`; mic API.

### 5.2 HiBy audio port notes

- Hardware: ALSA card0 es9218 (headphone/line DAC; no speaker amp, no mic);
  playback S16_LE/S8/vendor-53 formats; wide rate mask; **rates < 32000
  misclock / fall through HBC table** (`RE-FINDINGS.md:49`) → if sketch asks
  `sample_rate=22050` (Halo default!), software-resample to 44100/48000 or run
  hbc2500 at 32 k+; simplest port: require/open 44100/48000 output and linear
  resampler from requested rate (or resample in fill). **[open: decide with
  item 11]**.
- Buffer: ALSA period/buffer e.g. 4×1024 frames at 44.1 k; dedicated audio
  thread calls the same `HaloAudioFill` (if the music app uses Halo's audio
  API at all; the stock-style player might use ALSA directly — items 8/11).
  Duplicate mono to left/right; fill gaps with silence; on underrun just pad.
- Volume: mixer `Left Playback Volume` / `Right Playback Volume` (regs 0x0F /
  0x10, range 0..255, **0 = loudest**, `RE-FINDINGS.md:32`, `k09` lines 92-93).
  Map Halo 0..100: raw = `(100 - v) * 255 / 100` (or use stock gain table if
  matching stock loudness); write both channels; **re-apply both volumes (+
  filter reg 0x07 if used) after any output-port switch** because power-cycle
  reloads init table and does not restore 0x0F; never switch port during
  playback (`RE-FINDINGS.md:28-37`). Hardware mute/DOP are no-ops/quirk
  (`k09`).
- No mic: implement `halo_mic_begin=0`, `halo_mic_read=0`, `halo_mic_db=-90`,
  `halo_mic_db2` -90, `halo_mic_end` no-op (same as web `halo_web.cpp:326-338`).
- `halo_audio_begin` returning false is a valid honest stub if the music app
  owns ALSA itself; if it returns true, fill callback runs on port thread as
  above.

---

## 6. `esp32_common/halo_core.cpp` and cross-cutting port obligations

- **Boot stages / safe mode** (`47-61`): RTC_NOINIT counter; two crashes in a
  row → safe mode (no display/touch/frames, log only) to keep USB flashable.
  HiBy equivalent optional (needs persistent marker, e.g. file in `/tmp` won't
  survive reboot; a small file in `/data` if writable) — not required for the
  port contract, nice for bring-up **[optional]**.
- **Log** (`89-108`): timestamped ring buffer 8 KB + `Serial.print`, quiet flag
  for binary transfers (`halo_quiet`, `halo_serial_binary` 69-82). HiBy:
  `fprintf(stderr, ...)` / syslog + optional ring; implement `halo_logf`,
  `halo_quiet`, `halo_serial_binary` as no-op.
- **Commands** (`149-185`): fixed table `HC_COMMANDS`, `halo_command`
  registers/updates by name; `hc_loop` reads lines from Serial, `run_command`
  splits name/args; `help` lists names; `log` prints ring; `sys` prints
  memory/trace info; `trace on/off/dump`, `bench`, `shot`, `rec`
  (`641-664`? see `cmd_shot 591-603`, `cmd_bench 652-664`, `cmd_rec 99-155`).
  Common port commands in `halo_frame_common.h:86-96`:
  `pause resume step clock slow bright boot redraw prof`. Board-specific:
  `lcd` (`halo_lcd4b_display.cpp:565-597`), `battery`, `pwr`
  (`halo_lcd4b_touch.cpp:116-124`), `shot/bench/rec`, `log/help/trace/sys`.
  HiBy: implement the command registry and the common commands; feed commands
  from stdin/a FIFO/log if a host talks to it (web uses `web_command`,
  `halo_web.cpp:498-513`); `bright/boot/pwr/redraw/pause/resume/step` are cheap
  parity wins. `shot` could dump PPM/raw to file for host diffing **[nice to
  have]**; `trace` can be null ops.
- **Trace** (`242-525`): per-core hot ring 256 + PSRAM archive 64k, format
  `(t, a/m)`; `halo_trace_put/name/pump/on`; `TR_*` enums in `Halo.h:709-725`;
  frame task emits TR_TE/SCAN/BAND/WAIT_HALF/FINISH/REC/STEP/CLOCK/FINGER;
  macros `trace_now/mark/span/count` in `Halo.h:720-735`. HiBy can implement
  no-op trace (web does) or a small ring; mandatory symbols must exist.
- **`hc_send_image`** (`134-145`): binary `SHOT w h / pixels / SHOT END sum`
  for tools/screenshot.py. Web implements equivalent via `web_rgba/panel`
  exports; HiBy can skip or write screenshot files.
- **13 mandatory symbols reminder** (README lines 35-38): don't forget
  `halo_trace_on` (volatile bool), `halo_trace_name`, `halo_trace_put` even if
  no-ops; `halo_command` used by sketches/commands; `hf_finger_t` is a plain
  `uint32_t` global set by frame engine before `m_update` and read by
  `halo_finger_update` (`halo_internal.h:15-17`, `halo_ui.cpp:186`).

---

## 7. Board vs web vs HiBy comparison

| Concern | s3_lcd4b (real board) | studio web (`halo_web.cpp`) | HiBy R3 Pro (proposed) |
|---|---|---|---|
| Display transport | 16-bit RGB stream 60.3 Hz from PSRAM `fb` via 2×16-row bounce + GDMA | none; `panel[]` array copied to RGBA for canvas | `/dev/fb0` XRGB8888 mmap, 2 buffers, private GET/START ioctls; panel link RGB565 converted by kernel |
| Pixel format | RGB565 LE in `fb`/band buffers (`board.h:7`) | RGB565 internal, RGBA8888 canvas via lookup tables | RGB565 shadow internally → `0x00RRGGBB` words in fb; 565→888 per channel 0..255 |
| Orientation | native; touch identity axes | screen coords direct | fb rotated 180° on copy (p32 §6.2); touch flipped 359−x/479−y (p33); `HALO_PX` identity |
| Frame trigger | TE = pass start from `on_bounce_empty(pos=0)` at ~60.3 Hz | page rAF `web_frame(now,ticks)` | blocking `GET_EMPTY_BUF` (~25 ms, ≈40 Hz) when damaged; timerfd idle tick when not |
| Frame clock `dt` | `(show_t-show_prev)` from TE period+blank, clamp 1..100 ms | `ticks/60` fixed | real elapsed µs between presented updates, clamp 1..100 ms; idle timer dt |
| Pacing strategy | always "behind the pass" (`HF_FRAME_BUFFER`, `plan_chase=true`); band written after pass read rows (`hd_read`) | none; draws all bands then returns | single in-flight; render before/after GET, copy damaged spans to selected fb buffer, START_DMA; no TE wait |
| Two cores | helper task core 0 splits wide bands; frame task core 1 | single | single CPU; `two_cores=false` |
| Span alignment | spans rounded/merged to `HD_SPAN=32` px | spans rounded to even x (`&~1`) | exact or even spans; clamp to screen |
| Clear/draw | clear span black → `m_draw()` per band | same, in reusable `band_buf` | same, into persistent 360×480 RGB565 shadow |
| Idle (no damage) | still waits TE/pass each 16.6 ms, no DMA; `m_update` each pass | still called at rAF; `render()` returns 0 bands | no GET/START; timerfd/poll tick ~16.7 ms drives `m_update` & wake checks |
| Full-frame cost | 1 pass 450 KB RGB565 writes PSRAM | cheap in browser | ~86 ms copy → 11.2 fps; keep damage small |
| Touch | GT911 I2C polled ~10 ms; track id; ring 8 newest-first; release clears; identity axes | page events + repeats; ring 16; 8 ms merge; `hf_finger_t=now−8ms` | GT9XX evdev only when changed (~33 Hz, 30 ms debounce); MT-only + ST fallback; parse SYN_REPORT; ring 8; flip 180°; release on BTN_TOUCH 0/lift/100 ms timeout |
| Touch time base | `trace_now()` = `esp_timer_get_time()` µs; `hf_finger_t` predicted show−lead−8 ms | `page_us`; `hf_finger_t=page_us−8 ms` | `CLOCK_MONOTONIC` µs; `t_us` & `hf_finger_t` same base; `hf_finger_t≈now−8 ms` or lead-adjusted |
| Buttons | GPIO0 BOOT 2-frame filter + long 1000 ms; AXP2101 PWR click/long polled 100 ms | commands `boot`/`pwr` only | evdev gpio-keys (Power→pwr click/long; Previous→boot click/long) + adc_key; key mapping open for music |
| Battery | AXP2101 I2C regs 2 s poll | constant fake full | `/sys/class/power_supply` (prefer `battery`, CW2015), 2 s poll |
| Sleep | fake: backlight off, frames continue; wake=armed touch/BOOT/timer + swallow | fake: `wake_check` before update; touch/boot/motion/timer; swallow touch | fake or stop-present; backlight sysfs 0; **never SET_SLEEP 0x80044620**; wake touch/Power/timer; swallow touch/boot; panel GRAM holds |
| Display on/brightness | requests applied between frames; PWM LEDC (inverted duty) | simulated in canvas pixels | sysfs brightness map 0..255→PWM (stock 0..100→14..255, off=0); requests applied between frames |
| Audio | ES8311 speaker I2S + ES7210 mic task, mono fill duplicated stereo; amp muting after 150 ms silence | honest false/no mic | ALSA card0 es9218 S16_LE stereo duplicate mono; rate ≥32 k or resample; vol map 0..100→reg 0x0F inverted + reapply after port switch; no mic stubs |
| Log/commands/trace | `halo_core`: Serial/ring log, command registry, trace, shot/bench/rec | stdout log, command table from JS, trace no-op | libc log/ring, command registry (stdin/file optional), trace no-op or ring |
| `halo_heavy` | sets `heavy_req=4`; no effect under `HF_FRAME_BUFFER` (always chase) | no-op | no-op (or optional hint; nothing to chase) |
| `halo_loop` | `hc_loop`, `hf_report`, delay 5 ms | empty (commands from page) | command pump/log flush; frame loop in own thread or main loop |

---

## 8. Evidence / confidence summary

| Finding | Evidence | Confidence |
|---|---|---|
| LCD-4B uses free-running RGB stream, single PSRAM fb, bounce fills, TE=pass start | `halo_lcd4b_display.cpp:1-20,283-294`; `halo_s3_frame.h:326-327,355-356` | high |
| Halo band contract: 16 rows, ≤4 spans/band, gap 48, clear span→`draw`→output span | `halo_spans.h:11-61`; `halo_s3_frame.h:367-383,404-460`; `halo_web.cpp:163-178` | high |
| Board timing uses show-time clock and lead-compensated `hf_finger_t` | `halo_s3_frame.h:509-541`; `halo_ui.cpp:182-212` | high |
| Web port lacks pacing/two-core/real touch chip; fixed rAF dt | `halo_web.cpp:1-16,159-180,458-495` | high |
| HiBy fb geometry, ioctls, GET/START semantics, SET_SLEEP trap | `RE-FINDINGS.md:5-22`; `k01-lcdc.md:428-435,488-515` | high (static) |
| HiBy 40.6/40.5/11.2 fps + 86 ms full copy + idx0 hist + TE idle 0.2 Hz | `MEASURED-DISPLAY.md` table | measured |
| HiBy fb pixel layout/XRGB8888 fields + 180° stock blit + stale-buffer risk | `k01-lcdc.md:347-352`; `p32 §6.2, §7, §10`; `fbtest.c:42-44` | high |
| Touch LCD-4B GT911 poll cadence/report format/ring | `halo_gt911.h:1-84`; `halo_touch_ring.h:1-41`; `halo_lcd4b_touch.cpp:1-11,83-85` | high |
| HiBy GT9XX single-contact, MT-only, 30 ms debounce, uniq main_ts, event6 | `k13-touch.md` §1, §4.2-4.3 | high (static) |
| HiBy stock touch flip `360-x/480-y` and `main_ts` discovery | `p33-touch-input.md` §1.1, §6 | high (static) |
| HiBy keys: Previous GPIO60/165, Power GPIO63/116(wake), ADC keys | `k14-keys.md` summary/§1-2 | high (static) |
| HiBy audio es9218 regs/volume polarity/rate floor | `RE-FINDINGS.md:24-37`; `k09-alsa-mixer.md:92-97` | high (static) |
| HiBy brightness sysfs path and stock mapping | `p32 §11`; `p43 §5` | high (static) |
| Exact GET-index alternation in a tight loop | fbtest measured idx0 only, but kernel logic allows idx1; open question | low/unknown |

---

## 9. Open questions / device tests (for claude or item 11)

1. **GET index under tight loop**: modify fbtest (or a tiny static probe) to
   print every `GET_EMPTY_BUF` return; test (a) GET→START→GET immediately,
   (b) GET→GET without START (leak check? second GET would get 1 then maybe
   block), (c) after idle. Decide whether `pending[2]` dual-buffer catch-up is
   needed or single-buffer assumption holds. (Do not leak two buffers!)
2. **mmap cache behavior**: writes via mmap then START without explicit
   `cacheflush`; fbtest worked, but test partial-span many-frame writes for
   stale cache lines; if needed use `msync`/`cacheflush`? [from p32: stock does
   none; rely on WA mapping].
3. **Touch corners/orientation**: tap each corner and confirm `359-x,479-y`
   matches Halo hit test; verify raw range 0..360/0..480 boundary handling.
4. **Actual touch report cadence/latency** with 30 ms debounce (k13 inferred
   ≈33 Hz) and whether stationary finger repeats arrive; adjust optional
   repeat/watchdog.
5. **Touch ≥2-finger drop**: does lift after a 2-finger frame get lost?
   Verify 100 ms timeout release is needed/sufficient.
6. **Wake sources**: does touch/evdev wake a stopped-present loop (yes process
   still polls); confirm Power key wake behavior from userspace and whether
   probe/close of touch driver on LCD sleep affects touch (don't use SET_SLEEP).
7. **Key mapping** for Halo music player: which physical keys map to
   `halo_boot_click/long`, `halo_pwr_event`, and whether an extra port API is
   needed for PlayPause/Next/Vol (coordinate with items 8/11).
8. **Audio**: rate floor behavior at 22.05 k on unit, best volume mapping
   (0=loudest), whether app uses `halo_audio_begin` callback or drives ALSA
   itself; confirm re-apply volume after output-port switch.
9. **Frame pacing under load**: copy/GET latency with audio/DSP playing and
   partial damage; measure actual achievable UI fps; validate `dt`/lead logic.
10. **Full-screen transition budget**: Halo nav transitions may damage full
    screen → ~11 fps; decide whether to reduce transition area or accept.
11. **2000/2001 pixel format**: confirm XRGB8888 word order (R at bits16-23,
    G 8-15, B 0-7) with a known color patch; alpha/transp byte value in
    canvas words is ignored by panel; use 0x00RRGGBB.
12. **Web parity of clock origin/pause commands**: board supports `clock
    fixed` and `prof`; web doesn't. If host tooling compares traces, align
    command set in HiBy port.

---

## 10. Handoff

- **Item 11 (PORT-SPEC)** should take from this document:
  - frame loop model §2.5 (`GET_EMPTY_BUF` pacing, `pending[2]` dual-buffer
    span catch-up, shadow RGB565, rotated 565→888 blit, timerfd idle tick,
    virtual clock + `hf_finger_t` timebase);
  - touch parser §3.3 (evdev `main_ts`, SYN_REPORT batching, MT+ST fields,
    30 ms debounce, 180° flip, ring 8, release/timeout, wake swallow);
  - system mapping §4.2 (brightness sysfs map, never SET_SLEEP, fake/stop
    sleep, keys, battery sysfs);
  - audio mapping §5.2 (ALSA card0 es9218, S16_LE stereo duplicate mono,
    ≥32 k/resample, inverted volume reg 0x0F + reapply after port switch, no
    mic);
  - mandatory symbol + command list §1.1, §6.
- Optional proposal notes (pseudocode constants/structures, not buildable):
  `app/halo/proposal/halo-hw-port-reference/`.
