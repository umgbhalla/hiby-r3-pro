# port-contract — Halo's board↔core interface (work item 5)

Role: `halo-port-contract`. Date: 2027-01-01. **Static analysis only.** No device, adb, USB, emulator, build or firmware run.
`~/hub/PopkaStudio` was read only; nothing was modified or built there.

This document enumerates **every function/symbol implemented by `studio/engine/halo_web.cpp`** that the Halo core
(`halo_draw.cpp`, `halo_ui.cpp`, `halo_list.cpp`, `halo_nav.cpp`, `halo_roll.cpp`) or a sketch calls, and turns the
list into the exact **mandatory vs optional porting surface for a HiBy R3 Pro music player**.

Sources read (all line numbers below are 1-based in these files):

- `~/hub/PopkaStudio/studio/engine/halo_web.cpp` (543 lines; the browser board half of Halo)
- `~/hub/PopkaStudio/lib/Halo/src/Halo.h` (public API + contract comments)
- `~/hub/PopkaStudio/lib/Halo/src/halo_internal.h`, `halo_spans.h`, `halo_board.h`
- `~/hub/PopkaStudio/lib/Halo/src/ports/README.md` (Halo's own port contract, lines 31-64)
- `~/hub/PopkaStudio/lib/Halo/src/ports/esp32_common/halo_frame_common.h`, `halo_core.cpp`, `halo_touch_ring.h`,
  `halo_gt911.h`, `halo_es_audio.cpp`, `halo_s3_frame.h`
- `~/hub/PopkaStudio/lib/Halo/src/ports/s3_lcd4b/` (rectangular close board: `board.h`,
  `halo_lcd4b_frame.cpp`, `halo_lcd4b_system.cpp`, `halo_lcd4b_touch.cpp`, `halo_lcd4b_audio.cpp`)
- `~/hub/PopkaStudio/studio/engine/shim/{Arduino.h,esp_timer.h,HaloClock.h,esp_partition.h}`
- `~/hub/PopkaStudio/studio/engine/build.sh`, `studio/engine/studio_api.h`, `studio/web/js/engine.js`
- `~/hub/PopkaStudio/firmware/PopkaWatch/{player.h,player_rect.h,music.h,music_sd.h,sound.h,volume.h,power.h,settings.h,PopkaWatch.ino}`
- Existing HiBy RE/design docs: `docs/design/RE-FINDINGS.md`, `docs/design/MEASURED-DISPLAY.md`,
  `docs/re/k13-touch.md`, `docs/re/k14-keys.md`, `docs/re/k12-cw2015.md`, `docs/re/p43-power.md`,
  `docs/design/ARCHITECTURE.md`.
- Corroboration: `nm -u -C` on the existing ESP32 object files in
  `~/hub/PopkaStudio/build/watch-flash-out/libraries/Halo/*.cpp.o` (read only, no build performed).

Confidence labels used below: **observed** = read directly in source/object symbols; **inferred** = derived from
those sources/RE docs; **open** = needs a device measurement or a decision in item 11 / claude's implementation.

---

## 1. The split Halo expects

Halo is two halves (`ports/README.md:5-11`, `halo_web.cpp:1-16`):

- **Common core** — `halo_draw`, `halo_ui`, `halo_list`, `halo_nav`, `halo_roll`. Hardware-independent.
- **Board port** — display/frame/touch/buttons/power/battery/audio/log/time/commands. `studio/engine/halo_web.cpp`
  is the browser's board port; `ports/s3_lcd4b/*` is a real rectangular board port; `ports/esp32_common/*` holds
  code shared by ESP32 ports.

Halo's own contract (`ports/README.md:31-64`) says a port must provide:

1. `board.h` (HALO_W/H, HALO_ROWS/BANDS, HALO_PX, HALO_COMPACT/HALO_SQUARE, optional HALO_FAST_VEIL).
2. All public non-drawing API of `Halo.h`: start/loop, brightness/display power, buttons, battery, I2C, audio,
   microphones, sleep, motion, damage, time, log, commands — with an **honest stub** (answer "no") for what the
   board cannot do.
3. Exactly these **13 names used by the common half** (checked by object files, `ports/README.md:42-46`):

   `hb`, `hf_finger_t`, `halo_touch_samples`, `halo_damage_f`, `halo_damage_all`, `halo_heavy`,
   `halo_display_is_on`, `halo_us`, `halo_ms`, `halo_command`, `halo_trace_put`, `halo_trace_name`,
   `halo_trace_on`.

The port calls back into the common half (`halo_internal.h:8-23`; `ports/README.md:48-50`):
`hu_begin()`, `hu_swallow_touch()`, `hu_item_clip()`, and reads `hp_on`/`hp_cyc`; the frame engine also resets the
core's `halo_subpixel = false` before each `update(dt)` (`halo_web.cpp:476`, `halo_s3_frame.h:536`).

Object-file check (read-only `nm -u -C`, ESP32 build — names are demangled C++):
`halo_ui.cpp.o` has undefined `hb`, `hf_finger_t`, `halo_touch_samples`, `halo_damage_f`,
`halo_display_is_on`, `halo_us`, `halo_ms`, `halo_command`, `halo_trace_put`, `halo_trace_name`, `halo_trace_on`,
`HWCDCSerial`; `halo_nav.cpp.o` has `halo_damage_all`, `halo_heavy`, `halo_command`, `hb`; `halo_draw.cpp.o` has `hb`;
`halo_core.cpp.o` has undefined `esp_timer_get_time` and `millis`. This confirms the README list and adds the
`Serial`/`esp_timer_get_time` Arduino-shim symbols.

`halo_web.cpp` implements **72 functions and 5 globals**. They are enumerated in §2; not all are board-port
contract: the `web_*` family is the **browser/editor bridge**, not something a Linux board port needs to export.
Also, some `Halo.h` functions are **not** in `halo_web.cpp` at all because the core provides them:
`halo_touch_on`, `halo_touch_is_on`, `halo_finger_blocked`, `hu_swallow_touch` (`halo_ui.cpp:206-222`),
`halo_finger` (`halo_ui.cpp:53`), `halo_subpixel` (`halo_draw.cpp:771`), and all `halo_*` drawing/UI/nav/list/roll
functions. Do **not** re-implement those in a port.

### 1.1 Music-player column legend

For a HiBy R3 Pro **music player** (rectangular 360×480, no watch faces / round layouts), the tables use:

| Code | Meaning |
|---|---|
| **M0** | **Mandatory link/ABI surface** — the common core itself references it; missing symbol = link failure, broken input/time/command core. Must behave per contract. |
| **M1** | **Mandatory music-player feature** — called by the music player/player wrapper or needed for a usable device (real Linux implementation required, not a fake success). |
| **M2** | **Required if the PopkaWatch-style player wrapper is kept** (`power.h` / `settings.h` / `device.h` semantics: screen timeout, keys, battery readout). A bare `player.h + music.h` screen build can stub these, a real device player should implement them. |
| **O** | **Optional / honest "no" stub** — watch, motion, steps, IMU, microphone/recorder, I2C sensors, raw serial/trace, round-only, or browser-only. Stub returns the web/board "nothing here" answer. |
| **X** | **Not board contract** — browser/editor bridge; do not port as Halo API (item 11 replaces it with a Linux main/frame driver). |

A symbol must still be *declared/defined* if some retained sketch file calls it (`power.h`, `settings.h`, etc.).
For HiBy **do not define `HALO_ROUND`** (it is rectangular): every `HALO_ROUND`-guarded overload disappears from the
compile, and the non-round `halo_boot_long()` signature is the one required.

---

## 2. Complete inventory of `halo_web.cpp` symbols

Line refs are `halo_web.cpp:<line>`. "Decl" is the `Halo.h` / shim declaration. Notes cite web behavior and the
board-port counterparts used for porting semantics. All rows are **observed** unless noted.

### 2.1 Frame driver, damage, band and animation clock

| Symbol | web.cpp | Signature / decl | Music | Evidence, behavior and porting notes |
|---|---|---|---|---|
| `hb` | 23 | `extern HALO_TLS HaloBand hb` and `Halo.h:193`, `halo_internal.h` | **M0** | The band being drawn `{buf,y,rows,x0,x1,bx,w}` (`Halo.h:187-199`). Core `halo_draw.cpp` (141 refs), `halo_ui.cpp`, `halo_nav.cpp` read it; port sets it before `m_draw()` (`halo_web.cpp:171`). Board equivalent: `halo_frame_common.h:8`. Must be TLS (`HALO_TLS`); for a single-thread Linux port define `HALO_TLS` as empty or `thread_local`. |
| `hf_finger_t` | 24 | `uint32_t hf_finger_t`, `halo_internal.h:17` | **M0** | Time (µs) at which the finger is sampled for this frame; `halo_ui.cpp:186` interpolates touch reports to this instant. Web sets `page_us - 8000` (`halo_web.cpp:468`); board sets `show_t - (lead_avg + 8000)` (`halo_s3_frame.h:527`). Must be in the **same monotonic clock domain** as `HaloTouchSample.t_us`. |
| `halo_damage` | 86 | `void halo_damage(int x0,int y0,int x1,int y1)`; `Halo.h:175` | **M1** (M0 via `_f`) | Clamps to screen, adds `[x0..x1]` to every touched 16-row band's `HaloSpans` (`halo_spans_add`, `halo_spans.h:27`). Web `86-90`; board `halo_frame_common.h:19-25` (mutex around spans for multi-task). HiBy damage spans per band are the heart of partial updates. |
| `halo_damage_f` | 92 | `void halo_damage_f(float,float,float,float)`; `Halo.h:176` | **M0** | Rounds outward by one pixel: `floor(x0)-1 … floor(x1)+2` then `halo_damage` (`halo_web.cpp:92-94`; `halo_frame_common.h:27-29`). Called by `halo_ui.cpp:396`, `player.h:551-552`, `player_rect.h` (`pl_damage`). |
| `halo_damage_all` | 96 | `void halo_damage_all()`; `Halo.h:177` | **M0** | `halo_damage(0,0,W-1,H-1)`. Core `halo_nav.cpp:534,804` uses it; `halo_begin` calls it (`halo_web.cpp:430`). |
| `halo_heavy` | 100 | `void halo_heavy()`; `Halo.h:184` | **M0** | Hint that heavy motion starts, used by frame pacing (`halo_nav.cpp:897`, `halo_list.cpp:138,189`). Web no-op; board sets `heavy_req` (`halo_s3_frame.h`). Linux port may no-op if using damage-only scheduling; symbol required. |
| `halo_us` | 108 | `uint32_t halo_us()`; `Halo.h:697` | **M0** | **Animation clock** in µs, advanced only by frame `dt` (`m_clock`, starts at `1000000` in web line 103; board starts at 0 `halo_frame_common.h:36`). Used by artificial finger/synthetic gestures `halo_ui.cpp:145,148`. Not wall clock. |
| `halo_ms` | 111 | `uint32_t halo_ms()`; `Halo.h:698` | **M0** | `halo_us()/1000`. Used by `halo_ui.cpp:239,251` (tap timeout) and many sketches/apps (e.g. `power.h:186`). |
| `halo_fast_veil` | 58 | `void halo_fast_veil(uint16_t*,int,uint16_t,int)`; `Halo.h:220` | **O** | Only compiled/required if `board.h` defines `HALO_FAST_VEIL` (`Halo.h:219`, `halo_draw.cpp:101-102`). Web provides the per-channel formula `58-67`; without the define core uses its portable fallback. Optional MIPS optimisation; not needed initially. |

Internal static helpers in this area (not contract): `chords()` (`70`), `shade()` (`131`), `band_out()` (`145`),
`render()` (`159`), plus `dmg[]`, `chord_x0/x1[]`, `panel[]`, `rgba[]`, `band_buf[]`, `m_clock`, `vt_*`, `slowmo`.
The web frame algorithm they implement is specified in §3.

### 2.2 Touch, display, buttons, battery, sleep

| Symbol | web.cpp | Signature / decl | Music | Evidence, behavior and porting notes |
|---|---|---|---|---|
| `halo_touch_samples` | 193 | `int halo_touch_samples(HaloTouchSample*,int)`; `Halo.h:361` | **M0** | Returns newest-first reports; web copies up to `max_n` from `ts[]` (`193-197`). Core reads up to 8 (`halo_ui.cpp:162`). `HaloTouchSample {int16_t x,y; uint32_t t_us}` (`Halo.h:356-359`). Board equivalent `halo_touch_ring.h:11-17` (8-entry ring). Linux port must fill this from evdev event6 (GT911); see §4. |
| `halo_brightness` | 252 | `void halo_brightness(uint8_t level)`; `Halo.h:44` | **M1** | Web stores 0..255 and re-shades the viewport (`252-254`, `shade()` 131-143). Sketch calls it (`power.h:590`, Display slider). Linux: write `/sys/class/backlight/pwm-backlight.0/brightness`; map Halo 0..255 → stock 0..100 → PWM `trunc(x/100*241)+14` (`p43-power.md:266,346`). Open: whether to also dim pixels for AOD (see §5). |
| `halo_display_on` | 255 | `void halo_display_on(bool)`; `Halo.h:47` | **M1** | Web sets `disp_on`; `shade()` forces level 0 for off (`255-257,131-143`). Halo semantics: panel off, board keeps running, touches ignored while off (`halo_ui.cpp:230`). Linux: backlight 0 / restore. **Never `ioctl(0x80044620)` SET_SLEEP to wait vsync**; SWARM-BRIEF forbids it, RE-FINDINGS:13 calls it a trap. Whether to use it at all for screen-off is open (stock uses it, `p43-power.md:269`, but our measured/design rule says never). |
| `halo_display_is_on` | 258 | `bool halo_display_is_on()`; `Halo.h:48` | **M0** | Core checks it to suppress touch input while dark (`halo_ui.cpp:230`); sketch `power.h:171,189,...` also checks. Web returns `disp_on` (`258-260`). Board `halo_frame_common.h:60-62`. |
| `halo_boot_click` | 261 | `bool halo_boot_click()`; `Halo.h:49` | **M2** | Web consumes `boot_cmd` (`261-263`); command `boot` sets it (`401-409`). Board polls BOOT with 2-frame debounce (`halo_lcd4b_frame.cpp:44-52`). Halo BOOT is one physical button; HiBy has several keys — see §6. |
| `halo_boot_long` (round) | 282 | `bool halo_boot_long(bool physical=true)`; `Halo.h:54` | **O / not compiled** | `#ifdef HALO_ROUND` only; web consumes `boot_long_cmd` (`282-283`). HiBy rectangular build uses the no-arg overload instead. |
| `halo_boot_long` (rect) | 284 | `bool halo_boot_long()`; `Halo.h:62` | **M2** | Web consumes `boot_long_cmd` (`284-287`); board fires after `HALO_BOOT_LONG_MS` = 1000 ms (`Halo.h:52`, `halo_lcd4b_frame.cpp:54-58`). Called `power.h:481/487`. |
| `halo_boot_short` | 267 | `bool halo_boot_short(bool count_wake)`; `Halo.h:56` | **O / round-only** | `#ifdef HALO_ROUND` only; web sets `palm_cmd` alongside (`264-279`). Not available/needed in rectangular build. |
| `halo_boot_edges` | 270 | `uint8_t halo_boot_edges()`; `Halo.h:58` | **O / round-only** | `#ifdef HALO_ROUND`; returns/clears `boot_edges` (`270-274`). |
| `halo_take_palm` | 275 | `bool halo_take_palm()`; `Halo.h:60` | **O / round-only** | `#ifdef HALO_ROUND`; consumes `palm_cmd` (`275-279`). |
| `halo_pwr_event` | 288 | `uint8_t halo_pwr_event()`; `Halo.h:68` | **M2** | Web returns `pwr_cmd & (HALO_PWR_CLICK\|HALO_PWR_LONG)` and clears (`288-292`). Board reads PMIC flags every 100 ms (`halo_lcd4b_touch.cpp:64-78`). On HiBy, Power is GPIO63/`KEY_POWER` 116 (k14-keys.md:186-187); short/long must be synthesized from evdev edge (no PMIC long-click flag). |
| `halo_pwr_key_event` | 294 | `uint8_t halo_pwr_key_event(bool prompt)`; `Halo.h:59` | **O / round-only** | `#ifdef HALO_ROUND`; returns raw bits + `HALO_KEY_*` edges (`294-298`), consumed by round `power.h`. Not compiled for HiBy. |
| `halo_battery` | 300 | `HaloBattery halo_battery()`; `Halo.h:83` | **M2** | Web returns a fixed fake: `{ok,present,usb,charging,100,4140,5040,4980,384}` (`300-302`) — **not** a model for the port. Struct fields at `Halo.h:71-82`. Linux: read `/sys/class/power_supply/battery/{capacity,voltage_now,status}` (CW2015, `k12-cw2015.md:19-23,286`, `p43-power.md:17,306`), `/sys/class/power_supply/usb/online`; map fields; see §6. |
| `halo_charge_limit_set` | 304 | `void halo_charge_limit_set(int)`; `Halo.h:86` | **O / round-only in Halo.h** | Web no-op (`304`). Declared only under `HALO_ROUND` (`Halo.h:84-88`); round `settings.h:292,299` calls it. Rect HiBy build cannot call it without extending Halo.h; battery charge limiting is optional/watch feature. |
| `halo_power_off` | 305 | `bool halo_power_off()`; `Halo.h:87` | **O / round-only in Halo.h** | Web returns true (`305`). Also `HALO_ROUND`-only declaration though real HiBy poweroff is useful — API gap/open question (§10 #4). |
| `halo_sleep` | 339 | `void halo_sleep(uint32_t ms=0)`; `Halo.h:134` | **M2** | Web sets pretend-asleep state, timer `wake_at = ms?clock+ms*1000:0` (`339-341`); frames continue. Board/IPC equivalent `halo_lcd4b_system.cpp:24-63`. Waking touch is swallowed via `hu_swallow_touch()` (`354`; `halo_ui.cpp:206`). Called from `update()` (`power.h:141` via `pw_sleep`). |
| `halo_woke` | 342 | `uint8_t halo_woke()`; `Halo.h:135` | **M2** | Returns `HALO_WAKE_*` (touch/boot/motion/timer/PWR, `Halo.h:131`) for first update after sleep. Web `wake_check()` computes it before update (`342-359`); board `hp_frame_end()` after present (`halo_s3_frame.h` / `halo_lcd4b_system.cpp:39-63`). |
| `halo_wake` | 345 | `void halo_wake()`; `Halo.h:138` | **M2** | Sketch woke itself (e.g. button/command): clear asleep so next touch/BOOT is a press not a wake (`345-347`; `power.h:169`). |
| `halo_asleep` | 348 | `bool halo_asleep()`; `Halo.h:139` | **M2** | Pretend-asleep state, used by `power.h:565,576` to avoid repeated sleep requests. |
| `halo_sleep_on_usb` | 360 | `void halo_sleep_on_usb(bool)`; `Halo.h:140` | **O** | Web no-op (`360`); real boards sleep-on-USB only when tests ask. Honest no-op acceptable on HiBy (USB keeps device alive); symbol required if `power.h` kept. |
| `halo_stay_awake` | 361 | `void halo_stay_awake(bool)`; `Halo.h:141` | **O/M2** | Web no-op (`361`); board refcount keeps awake while Wi-Fi/audio active (`power.h`/`HaloClock.h:64,72,89,129`). Music player should keep audio playing while screen sleeps — the Linux port's pretend sleep can just leave the process/audio running, so no-op is safe. |
| `halo_boot_click` / `pwr` commands | 401-424 | web `halo_command("boot")` / `"pwr"` | **O** | Browser command injection for the simulated buttons; a Linux port may provide them on its CLI but they are not required by core. |

Internal static state in this area (not contract): `boot_cmd`, `boot_long_cmd`, `pwr_cmd`, `motion_count`, `slept`,
`woke_touch`, `woke_motion`, `wake_at`, `woke`, `palm_cmd`, `boot_edges`, `disp_on`, `brightness`, `shown_level`,
`x5/x6/lv5/lv6`, `audio_volume`, `web_steps`, `wake_check()`.

### 2.3 Audio, microphones, I2C, motion/steps/IMU

| Symbol | web.cpp | Signature / decl | Music | Evidence, behavior and porting notes |
|---|---|---|---|---|
| `halo_audio_begin` | 316 | `bool halo_audio_begin(HaloAudioFill,int rate=22050)`; `Halo.h:102` | **M1** | **Music requires real implementation.** Web returns false (`316-318`). `HaloAudioFill = int(*)(int16_t *buf, int n)` mono 16-bit, returns samples written (`Halo.h:96-101`); board task calls it with 256 frames (`halo_es_audio.cpp:133,217-219`). `sound.h:37` starts it from a worker thread at 22050 Hz. HiBy Linux: ALSA card0 es9218, resample because rates <32 kHz misclock the FPGA (`RE-FINDINGS.md:49,52`, verify-a); mono fill → both stereo channels; volume policy §7. |
| `halo_audio_volume` | 320 | `void halo_audio_volume(int v)`; `Halo.h:103` | **M1** | Web stores `audio_volume = v` (`319-321`), default 60. `volume.h:45,57` calls with `vol_codec(0..10)` mapped to 0..100. Linux must map 0..100 to ES9218 L/R playback volume (register 0..255, **0 = loudest**) and re-apply after any output-port switch (`RE-FINDINGS.md:24-37`). |
| `halo_audio_get_volume` | 323 | `int halo_audio_get_volume()`; `Halo.h:104` | **M2/O** | Web returns `audio_volume` (`323-325`). Trivial to implement (store last value); only `device.h:760` debug info calls it, not player/volume. |
| `halo_mic_begin` | 326 | `int halo_mic_begin(int rate=16000)`; `Halo.h:111` | **O** | Web returns 0 (`326-328`); recorder only (`recorder.h`/`device.h`). HiBy has no ES7210 path in the Halo contract; honest stub. |
| `halo_mic_read` | 329 | `int halo_mic_read(int16_t*,int)`; `Halo.h:112` | **O** | Web returns 0; stub. |
| `halo_mic_db` | 332 | `float halo_mic_db()`; `Halo.h:113` | **O** | Web returns −90; stub. |
| `halo_mic_db2` | 335 | `void halo_mic_db2(float&,float&)`; `Halo.h:114` | **O** | Web sets both −90; stub. |
| `halo_mic_end` | 338 | `void halo_mic_end()`; `Halo.h:115` | **O** | Web no-op; stub. |
| `halo_i2c` | 307 | `HaloI2c halo_i2c(uint8_t)`; `Halo.h:93` | **O** | Web returns `nullptr` (`307-309`). No core or sketch calls it (only port internals use it for PMIC/sensors). Linux port may expose `/dev/i2c-*` if needed but the music player uses sysfs/evdev/ALSA; honest null/false stub is correct and safer. |
| `halo_i2c_write` | 310 | `bool halo_i2c_write(HaloI2c,uint8_t,uint8_t)`; `Halo.h:94` | **O** | Web returns false; stub. |
| `halo_i2c_read` | 313 | `bool halo_i2c_read(HaloI2c,uint8_t,uint8_t*,int)`; `Halo.h:95` | **O** | Web returns false; stub. |
| `halo_motion_begin` | 362 | `bool halo_motion_begin(int mg=150)`; `Halo.h:147` | **O** | Web returns true (`362-364`). Watch raise-to-wake only (`power.h:641`; `steps.h`). HiBy has KX126 accel/step chip (k16) but not needed for music; honest false or no-op allowed. |
| `halo_steps_begin` | 367 | `bool halo_steps_begin()`; `Halo.h:153` | **O** | Web returns true and registers command `steps N` to fake `web_steps=6233` (`365-370`) — do not copy fake. Watch step counter only; stub false/0 or implement KX126 sysfs later. |
| `halo_steps` | 371 | `uint32_t halo_steps()`; `Halo.h:154` | **O** | Web returns fake `web_steps` (`371-373`). Stub 0. |
| `halo_motion_count` | 374 | `uint32_t halo_motion_count()`; `Halo.h:155` | **O** | Web increments via `shake` command (`374-376,425`); watch raise detection only. Stub 0. |
| `halo_imu_begin` | 377 | `bool halo_imu_begin()`; `Halo.h:168` | **O** | Web returns false (`377-379`). Not used by music; stub. |
| `halo_imu_read` | 380 | `bool halo_imu_read(HaloImu&)`; `Halo.h:169` | **O** | Web returns false (`380-382`); stub. |
| `halo_imu_end` | 383 | `void halo_imu_end()`; `Halo.h:170` | **O** | Web no-op (`383`); stub. |

Web registers debug commands for these in `halo_begin` (`396-426`: pause/resume/step/slow/bright/boot/palm/pwr/shake/
redraw/help). The common board port keeps a similar command set (`halo_frame_common.h:86-96`), but commands are
optional for the music player (core registers its own `tap/press/swipe/...` and `back/face/...` regardless).

### 2.4 Log, commands, trace, time and Arduino-shim globals

| Symbol | web.cpp | Signature / decl | Music | Evidence, behavior and porting notes |
|---|---|---|---|---|
| `halo_command` | 221 | `void halo_command(const char*,void(*)(const char*))`; `Halo.h:701` | **M0** | Registers/replaces command in a 64-entry table (`221-225`); core registers commands (`halo_ui.cpp:257-297`, `halo_nav.cpp:195,282`) and music adds `music`/`sd` (`music.h:73,79`, `music_sd.h:408`). Linux port must keep a registry and dispatch commands from its input source (stdin/UART) if used. Web dispatcher is `web_command` (`498-513`). Board capacity 96 (`HC_COMMANDS`, `halo_core.cpp:154-165`). |
| `halo_logf` | 227 | `void halo_logf(const char*,...)`; `Halo.h:703`, macro `LOG` `704` | **M0/M1** | Formats into 512-byte line, writes stdout (`227-235`). Core `LOG` and sketch/music rely on it (`music.h:73`, `power.h`). Web ignores `halo_quiet`; real board checks it and prefixes time (`halo_core.cpp:89-112`). Linux: `vsnprintf` + write to stderr/stdout/log ring; gate on `halo_quiet`. |
| `halo_quiet` | 25 | `volatile bool halo_quiet=false`; `Halo.h:702` | **O/M0 link** | Web defines it (`25`) but `halo_logf` does not consult it. Board `halo_serial_binary` toggles it (`halo_core.cpp:29,69-85`). Define it so `Halo.h`/port log can use it; behavior optional. |
| `halo_serial_binary` | 237 | `void halo_serial_binary(bool)`; `Halo.h:705` | **O** | Web no-op (`237`). Board switches log quiet/serial wait (`halo_core.cpp:69-85`). No core/sketch music caller; stub acceptable. |
| `halo_trace_on` | 26 | `volatile bool halo_trace_on=false`; `Halo.h:714` | **M0** | Defined web `26`; core checks it (`halo_ui.cpp:198`) and inline `trace_*` helpers read it (`Halo.h:723-733`). Stub value false is fine; symbol must exist. |
| `halo_trace_put` | 238 | `void halo_trace_put(uint8_t,uint32_t,uint16_t,uint16_t)`; `Halo.h:715` | **M0** | Web no-op (`238`). Core calls when trace on (`halo_ui.cpp:198`); inline macros call it (`Halo.h:724,729,732`). Stub no-op fine. |
| `halo_trace_name` | 239 | `void halo_trace_name(uint8_t,const char*,char)`; `Halo.h:734` | **M0** | Web no-op (`239`). Called unconditionally by `hu_begin()` (`halo_ui.cpp:647`) at start, so **must be defined even if tracing is not implemented**. |
| `halo_trace_pump` | 240 | `void halo_trace_pump()`; `Halo.h:735` | **O** | Web no-op (`240`). Not called by core; board `halo_loop`/frame calls it (`halo_core.cpp:290-296`). Stub optional. |
| `millis` | 36 | `uint32_t millis()`; `Arduino.h` (shim) | **M2** | Web derives from `page_us/1000` (`34-38`). Shim declares; used by `power.h`, `settings.h`, `device.h`, board ports. Linux: monotonic clock ms (uint32 wrap is fine); define once. |
| `micros` | 39 | `uint32_t micros()`; `Arduino.h` (shim) | **O** | Web returns `page_us` (`39-41`). Shim declares; no core/sketch call found (only `esp_cpu_get_cycle_count` in shim uses it). Define for shim completeness. |
| `esp_timer_get_time` | 42 | `int64_t esp_timer_get_time()`; `esp_timer.h` | **M0** | Web returns `page_us` (`42-44`). `Halo.h:721` inline `trace_now()` calls it; `power.h`, `music_sd.h:362`, board ports call it. Linux: `CLOCK_MONOTONIC` µs as int64. |
| `esp_random` | 45 | `uint32_t esp_random()`; `Arduino.h` (shim) | **O** | Web deterministic xorshift (`45-49`). Only `face.h` (watch faces) uses it; honest deterministic stub or `rand()` for music. |
| `Serial` | 22 | `WebSerial Serial` global; `Arduino.h` extern | **M0 link** | Core `halo_ui.cpp:269,277,297` calls `Serial.println()` in artificial-finger command help (`drag/fling/swipe`); shim's `Arduino.h` defines `WebSerial`. On ESP32 the symbol was `HWCDCSerial`. Linux shim/port must provide a global `Serial` with at least `println/print/printf/write/flush/available/read` mapping to stdout/CLI. |

### 2.5 Start, lifecycle and browser bridge

| Symbol | web.cpp | Signature / decl | Music | Evidence, behavior and porting notes |
|---|---|---|---|---|
| `halo_begin` | 386 | `bool halo_begin(HaloUpdate,HaloDraw,const HaloConfig&)`; `Halo.h:42` | **M1** | Sketch entry called from `setup()` (`PopkaWatch.ino:137`, `Halo.h:18`). Web: stores callbacks/config, sets `brightness=cfg.brightness`, builds 5/6-bit lookup tables, initializes RGBA alpha, `chords()` (rectangle: full width; resets damage), `hu_begin()`, registers preview commands, `halo_damage_all()`, `m_started=true`, returns true (`386-434`). Board `halo_lcd4b_frame.cpp:60-64` starts display/touch then `hf_begin_tasks()` (which calls `hu_begin()` too). Linux port must call `hu_begin()` once, init damage/frame/touch/audio/backlight, damage all, and must ignore ESP32-only cfg fields (`bus_hz/buffers/two_cores/report_ms`, `Halo.h:31-39`) except name/brightness/touch. |
| `halo_loop` | 436 | `void halo_loop()`; `Halo.h:43` | **M1** | Sketch `loop()` calls it (`PopkaWatch.ino:190`). Web no-op (`436`). Board runs commands/log/profiler each iteration (`halo_core.cpp:183-206`; `halo_lcd4b_frame.cpp:66-70` delays 5 ms). Linux: drain CLI commands/log/timers; do not block audio/frame threads. |
| `main` | 449 | `int main()` | **X** | Web entry: calls `setup()` only, returns (`449-452`); JS then calls `web_frame`. A Linux port needs its own `main` (`setup()` + frame loop + `loop()` loop); see §8 and open question #1. |
| `web_loop` | 440 | `void web_loop(HaloUpdate,HaloDraw)` | **X** | Editor map preview pinning a screen (`studio_api.h:33,269`). Not board contract. |
| `web_frame` | 458 | `int web_frame(double now_ms,int ticks)` | **X** (reference frame driver) | Browser per-display-refresh entry (`studio/web/js/engine.js:128,155,225`). Sets `page_us`, clamps `ticks` 1..4, synthesizes 10 ms held-touch repeats, sets `hf_finger_t=page_us-8000`, advances `m_clock` by `dt=ticks/60`, runs `wake_check`, clears `halo_subpixel`, calls `m_update(dt*slowmo)`, `render()`, `loop()`, returns drawn band count (`458-482`). **This is the reference semantics for the Linux frame driver**, except the browser bridge itself is not a required symbol. Full algorithm in §3. |
| `web_touch` | 486 | `void web_touch(int down,float x,float y,double t_ms)` | **X** (reference touch input) | Browser input injection (`engine.js:195`). Advances `page_us`, pushes sample (sets `woke_touch` if asleep), or clears ring on up (`486-495`). Reference for Linux evdev touch ingestion (§4). |
| `web_command` | 498 | `int web_command(const char*)` | **X** (reference command pump) | Parses `"name args"`, dispatches registered command table, prints unknown (`498-513`). Linux port's stdin/UART command loop can mirror this. |
| `web_rgba` | 515 | `uint8_t *web_rgba()` | **X** | Exposes browser RGBA canvas shadow (`515-517`; `engine.js:111`). Linux port writes `/dev/fb0` directly (XRGB8888 rotated); do not port. |
| `web_dirty` | 518 | `int *web_dirty()` | **X** | Exposes last-frame dirty rect `{x0,y0,x1,y1}` for canvas partial paint (`518-520`; `engine.js:131-133,112`). Useful concept only; Linux port tracks damage per fb buffer index (verify-a: GET returns lowest free). |
| `web_panel` | 521 | `uint16_t *web_panel()` | **X** | Exposes 565 panel shadow (`521-523`). Browser screenshot/compare only. |
| `web_last_px` | 524 | `int web_last_px()` | **X** | Exposes pixel count drawn last frame (`524-526`). Editor/debug only. |
| `web_brightness` | 527 | `int web_brightness()` | **X** | Editor readout (`527-529`). |
| `web_display_on` | 530 | `int web_display_on()` | **X** | Editor readout (`530-532`). |
| `web_clock_ms` | 533 | `uint32_t web_clock_ms()` | **X** | Editor clock readout = `halo_ms()` (`533-535`). |
| `web_finger_y` | 537 | `float web_finger_y()` | **X** | Editor gesture check: `halo_finger.down ? y : -1` (`537-539`). |
| `web_nav_pull` | 540 | `float web_nav_pull()` | **X** | Editor gesture check: `halo_nav_pull()` (`540-542`). |

The remaining statics in `halo_web.cpp` (`cfg`, `m_update`, `m_draw`, `m_started`, `page_us`, `ts[]`, `ts_n`,
`ts_reps`, `ts_down`, `commands[]`, `command_count`, etc.) are implementation details, not contract.

---

## 3. Frame driver contract (the part a Linux port must reproduce)

Evidence: `halo_web.cpp:51-180,456-482`; board `halo_frame_common.h:8-46`; `halo_s3_frame.h:527,536`
(web vs board timing/animations); `halo_spans.h`; `halo_internal.h:17`; `ports/README.md:42-46`;
measured HiBy display `MEASURED-DISPLAY.md:8-24`.

### 3.1 The damage → band → draw → output sequence

1. **Damage is per band, spans of columns.** `HaloSpans dmg[HALO_BANDS]`, `HALO_ROWS=16`, `HALO_BANDS=ceil(H/16)`
   (`halo_board.h:24-25`; `halo_web.cpp:52`). Each band holds up to `HALO_SPANS=4` column spans merged when within
   `HALO_SPAN_GAP=48` px (`halo_spans.h:11-52`). `halo_damage(x0,y0,x1,y1)` clamps and adds the x-range to each
   touched band (`halo_web.cpp:86-90`); `halo_damage_f` expands outward by 1 px (`92-94`); all = full screen (`96-98`).
2. **Screen shape.** Web `chords()` (`70-84`): for a rectangle (`#ifndef HALO_ROUND`) `chord_x0[b]=0`,
   `chord_x1[b]=W-1` and `dmg[b].n=0`. For round it computes the circle chord per band and aligns x0 even / x1 odd.
   **HiBy must not define `HALO_ROUND`** → full-width rectangular bands.
3. **Per frame (`render()`):**
   - Web first calls `shade()`: if brightness or display-on changed, it repaints **everything** (dirty full screen),
     otherwise clear dirty (`159-162`). On HiBy brightness is hardware backlight; pixel shading can be skipped unless
     pixel-level dimming is desired (open question §10 #2).
   - For each band `b`, take a copy of `dmg[b]`, reset `dmg[b].n=0`, sort spans left-to-right (`halo_spans_sort`,
     `163-166`).
   - For each span: clip `x0 = max(span.x0 & ~1, chord_x0[b])`, `x1 = min(span.x1 | 1, chord_x1[b])` (even/odd
     alignment, `168`). If empty skip.
   - `y = b*HALO_ROWS`, `rows = min(HALO_ROWS, HALO_H-y)`. Set the band descriptor
     `hb = {band_buf, y, rows, x0, x1, 0, HALO_W}` (`171`); clear the band's columns `x0..x1` to black
     (`memset(...,0,2*w)`, `172`); call `m_draw()` (`173`) — the **same** `draw()` covers every damaged span in
     the band, core clips drawing with `halo_hits` / `hb.x0/x1`; then convert/copy the damaged columns out
     (`band_out`, `174`, `145-157`).
   - Accumulate the frame dirty rect (`176`); count `bands++`, `pixels += (x1-x0+1)*rows`.
   - Return `last_bands` (`481`). **0 bands = clean frame; draw nothing, present nothing** (web returns 0 and the
     page does not repaint; `engine.js:128`). This matches the panel idle-zero-cost property (`MEASURED-DISPLAY.md:24`).
4. **Band buffer / pixel format.** `hb.buf` is `uint16_t*` in **Halo RGB565 with `HALO_PX` byte order**
   (`Halo.h:187-205`; `s3_wt32sc01p/board.h:15-16` uses bswap16 for big-endian panel). For HiBy, `HALO_PX(c)` should
   be `(uint16_t)c` or bswap depending on the chosen internal 565 order; the port's fb output is **XRGB8888 32bpp,
   360×480, stride 1440, rotated 180°** (`MEASURED-DISPLAY.md:8`; `k13-touch.md` §1 item 6). Halo's `band_out` in web
   writes a `panel[360*480]` 565 shadow and an RGBA view; a Linux port should convert 565→XRGB8888 and write only
   the damaged spans into the shadow, then copy the damaged rectangle(s) to the fb buffer obtained by `GET_EMPTY_BUF`.

### 3.2 Frame pacing / time (important for Linux)

- Web `web_frame(now_ms, ticks)` requires JS to compute `ticks` from elapsed 60 Hz periods: clamped **1..4**
  (`halo_web.cpp:461`); `dt = ticks / 60.0f` (`472`); each frame (unless paused/step) advances animation clock
  `m_clock += dt*1e6` (rounded, `474`); calls `update(dt*slowmo)` (`477`), then `render()` (`479`), then `loop()`
  (`480`). `halo_us()/halo_ms()` come from `m_clock`; `millis()/micros()/esp_timer_get_time()` come from
  `page_us` (wall clock), lines `34-44,108-113`.
- On the real board the order is: wait for TE/present → draw damaged bands → present → call `update(dt)` for next
  frame (`ports/s3_lcd4b/halo_lcd4b_frame.cpp:5-18`; `halo_s3_frame.h`); `hf_finger_t` is set ahead of update
  (`halo_s3_frame.h:527`); `halo_subpixel=false` before update (`536`).
- **HiBy measured reality:** display DMA ceiling ~40.6 fps, partial 40.5, full-screen 11.2; TE is per-DMA and idle TE
  ~0.2 Hz (`MEASURED-DISPLAY.md:8-17`). Therefore a Linux **frame driver must derive `ticks` from wall-clock elapsed
  time** (e.g. 40 fps → alternating 1 and 2 ticks, dt averages 1/60) rather than treating every present as one
  1/60 tick, or animations run 2/3 speed. `halo_heavy`/pacing hint should not force full redraws. (Inferred; open
  question #1.)
- **Two clocks must not be mixed:** touch sample `t_us`, `hf_finger_t` and `millis/esp_timer_get_time` are wall
  monotonic time; `halo_us/ms` are animation time (`halo_web.cpp:34-44,103-113`; `halo_frame_common.h:35-46`). Board
  frame engine uses `show_t`/`lead_avg` real clock for `hf_finger_t`; web uses `page_us`. A Linux port must use one
  monotonic source for `t_us`/`hf_finger_t`/`esp_timer_get_time` and advance `m_clock` separately.
- Web calls `render()` and `loop()` even when `frame_new` is false (paused); `update` is skipped. A clean frame
  still consumes zero panel DMA if the port skips present. Web starts `m_clock` at `1,000,000` µs (line 103) while
  board starts at 0 (`halo_frame_common.h:36`); sketches should not depend on the epoch (observed).

### 3.3 Core callbacks/obligations a port must honour

- Call `hu_begin()` once during `halo_begin` (web `395`; board `halo_s3_frame.h:686`) — it creates springs and
  registers `tap/press/drag/fling/swipe` commands and `halo_trace_name(TR_FINGER,...)` (`halo_ui.cpp:641-648`).
- Keep `hb` updated per band; set `hf_finger_t` before `update(dt)`; clear `halo_subpixel=false` before each
  `update(dt)` (`halo_web.cpp:476`; `halo_s3_frame.h:536`).
- Call `m_update(dt)` then draw damaged bands with `m_draw()`; maintain `hf_finger_t`.
- On a touch that wakes from sleep call `hu_swallow_touch()` so the waking touch is not a press until release
  (`halo_web.cpp:354`; `halo_ui.cpp:206-208`; `halo_lcd4b_system.cpp:61`).
- Provide `hp_on`/`hp_cyc` from core (`halo_ui.cpp`) if profiler is used; optional.

---

## 4. Touch contract (mandatory for music player)

Evidence: `halo_web.cpp:182-211,456-467,486-495`; `halo_ui.cpp:123-255`; `halo_touch_ring.h`;
`halo_gt911.h`; HiBy `k13-touch.md:9-27,122-160`; `MEASURED-DISPLAY.md:14,28`.

- **API:** `int halo_touch_samples(HaloTouchSample *out, int max)` returns up to `min(history,max)` samples,
  **newest first**; a lifted finger returns 0 (ring cleared). `HaloTouchSample` is `{int16_t x,y; uint32_t t_us}`.
  Core asks for 8 (`halo_ui.cpp:162`) and reads between last two reports for velocity over 60 ms, interpolating to
  `hf_finger_t` with at most 8 ms extrapolation (`halo_ui.cpp:160-200`).
- **Web behavior:** `web_touch(down,x,y,t_ms)` (`486-495`) on down pushes `(x,y,t_us)` clamped to
  `0..HALO_W-1 / 0..HALO_H-1` (`205-206`), sets `ts_down=true`, `ts_reps=0`; if asleep sets `woke_touch`.
  While held, `web_frame` synthesizes repeats stamped +10 ms once the newest report is >50 ms old, up to 3 per frame
  (`465-466`), and `ts_push` merges moves closer than `TS_GAP=8000 µs` to the report before last, keeping timestamps
  strictly increasing (`199-211`). On up clears the ring.
- **Board behavior:** ESP32 boards push real chip reports with `trace_now()` timestamps (`halo_touch_ring.h:11-17`;
  `halo_gt911.h`), clear on lift, and clamp x/y to `HALO_W/HALO_H`.
- **HiBy hardware facts:** `/dev/input/event6` is `GT9XX-TS` (GT911), single-contact only, reports `BTN_TOUCH` +
  `ABS_MT_POSITION_X/Y` 0..360×0..480 (no ABS_X/Y, no pressure), kernel debounce 30 ms → ceiling ≈33 Hz
  (`k13-touch.md:9-27`). Kernel raw coordinates are panel coordinates; stock rotates pixels 180° and uses touch
  x/y directly (`k13-touch.md` §1 item 6). Therefore the Linux port should feed Halo logical screen coordinates that
  match its rotated pixel output — if the port rotates Halo's 360×480 image 180° when copying to fb, pass GT911
  x,y directly to Halo (no touch rotation); if instead it does not rotate pixels, it must rotate touch instead.
  `README.md` / SWARM-BRIEF says "180° rotation baked in" — keep the two consistent (open question #12).
- **Timestamp domain:** `t_us` must use the same monotonic µs clock as `hf_finger_t`/`esp_timer_get_time`. With
  evdev, use the time the event was read (or `clock_gettime(CLOCK_MONOTONIC)`) and set `hf_finger_t` = frame sample
  time minus ~8000 µs lead like web/board. If only 33 Hz reports arrive, Halo's velocity/fling math still works but
  will be coarser than the 100 Hz chip web simulates; synthesizing 10 ms held repeats like `web_frame:465-466` is
  optional and should be tested on device (open question #3).
- **Not port symbols:** `halo_touch_on/is_on/finger_blocked` are core (`halo_ui.cpp:210-222`) and gate `halo_finger`
  using `halo_display_is_on()` and swallow state.

---

## 5. Display / backlight contract

Evidence: `halo_web.cpp:115-162,252-260,527-532`; `RE-FINDINGS.md:5-22`; `MEASURED-DISPLAY.md`;
`p43-power.md:266-273`; `SWARM-BRIEF-2.md:11`.

- **Halo API:** `halo_brightness(0..255)`, `halo_display_on(bool)`, `halo_display_is_on()`. `display_on(false)`
  makes the panel dark but the sketch may keep running; Halo core ignores touch while off. Web simulates both by
  shading its RGBA canvas (`shade()`, `131-143`, gamma `(level/start)^(1/2.2)`); it is not a hardware panel.
- **HiBy hardware:** fb `/dev/fb0`, two 360×480 XRGB8888 buffers (`stride 1440`, smem 1384448), ioctls
  `GET_EMPTY_BUF 0x80044660` / `START_DMA 0x80044661`; **never call `SET_SLEEP 0x80044620`** (FBIO_WAITFORVSYNC
  collision; suspends LCD) (`RE-FINDINGS.md:9-22`; SWARM-BRIEF:11). Wait for `GET_EMPTY_BUF` returns index 0/1;
  render into `fb + idx*...`; block signals between GET and START (death leaks index; two leaks hang next GET);
  completion TE frees buffer (`RE-FINDINGS.md:11-22`). Measured: only index 0 used single-in-flight; target 40 fps;
  avoid full-frame copies (86 ms full vs negligible small damage) (`MEASURED-DISPLAY.md:8-24`).
- **Backlight:** sysfs `/sys/class/backlight/pwm-backlight.0/brightness`; stock maps 0..100 → PWM
  `trunc(x/100*241)+14` (`p43-power.md:266,346`). Port must map Halo 0..255 → that range and cache last value.
  Open: whether `display_on(false)` should only set backlight 0 (safe, recommended) or also use panel suspend
  (`SET_SLEEP(1)` — stock does it, `p43-power.md:269-270`, but forbidden by our measured rule; see §10 #2).
- **Band output:** convert 565 bands → XRGB8888 with 180° rotation and write only damage; keep a cached 32-bit
  shadow frame (691200 B) so untouched pixels stay; track per-fb-buffer damage (verify-a: GET returns lowest free,
  not alternating). Do not copy the web's `panel[]/rgba[]` model into the port except as reference.

---

## 6. Buttons, battery, sleep on HiBy

Evidence: `halo_web.cpp:242-306,339-361,401-425,537-539`; `Halo.h:49-88,131-141`; `k14-keys.md` summary and
tables; `p43-power.md:17-25,266-273`; `k12-cw2015.md:19-23,286`; `power.h`.

### 6.1 Keys

- **Halo API only models two logical buttons:** BOOT (`halo_boot_click`, `halo_boot_long`; on round also
  `halo_boot_short`/`halo_boot_edges`) and PWR (`halo_pwr_event` returns `HALO_PWR_CLICK=1`, `HALO_PWR_LONG=2`;
  round adds `halo_pwr_key_event`). Web synthesizes them from `boot`/`pwr` commands
  (`401-424`) and consumes them on poll. `HALO_BOOT_LONG_MS=1000` (`Halo.h:52`). Halo does **not** expose a generic
  media-key API.
- **HiBy keys (stock 2.2):**
  - `adc_key` (AXP202 GPIO1 ADC, polled 10 ms, 4-sample ~30-40 ms debounce, one event per press, no autorepeat, no
    release until value leaves range): PlayPause = `KEY_PLAYPAUSE` 164 (ADC 2400..2799), Next = `KEY_NEXTSONG` 163
    (1600..1999), VolUp = `KEY_VOLUMEUP` 115 (0..19), VolDown = `KEY_VOLUMEDOWN` 114 (800..1199)
    (`k14-keys.md:118-159`).
  - `gpio-keys`: Previous = `KEY_PREVIOUSSONG` 165 on GPIO60 (not wakeup), Power = `KEY_POWER` 116 on GPIO63
    (wakeup-enabled) (`k14-keys.md:20-24,186-187`).
  - Earpods/headset keys also exist on earpods_adc (p33) — optional.
- **Port gap:** the music player needs play/pause, next/prev, volume +/-, power, plus touch. The current Halo contract
  can only map two of these (e.g. BOOT = PlayPause/Home, PWR = Power click/long), while the others need either
  sketch-side evdev reading (outside Halo) or a small HiBy extension API (proposal in
  `app/halo/proposal/halo-port-contract/`). Do **not** silently overload BOOT with two buttons in a way that breaks
  `power.h` semantics; decide in item 8/11 (open question #4).
- **Rect build:** `halo_boot_long()` (no args) is the only overload; `halo_boot_short/edges/take_palm/
  pwr_key_event` do not exist (`Halo.h:53-63`). `halo_pwr_event()` is available rect and returns click/long bits;
  since HiBy Power is a GPIO edge with no PMIC long flag, the port must time the hold itself (≥1000–1500 ms) and
  emit `HALO_PWR_LONG` while held / `HALO_PWR_CLICK` on release. Also `power.h` checks `halo_boot_long(!pw_locked)`
  only under round; rect uses no-arg.

### 6.2 Battery

- `HaloBattery` fields: `ok, present, usb, charging, percent(int8, -1 none), mv, vbus_mv, vsys_mv, temp10,
  charge_limited` (`Halo.h:71-82`). Web's values are fake (`300-302`) and must not be copied.
- HiBy sysfs: CW2015 exposes `/sys/class/power_supply/battery/{capacity,status,voltage_now,health,present,
  time_to_empty_now}`; AXP202 exposes `usb`/`ac`/`axp_battery`; stock player selects the directory literally named
  `battery` for capacity/voltage/status and reads `/sys/class/power_supply/usb/online` (`k12-cw2015.md:286`,
  `p43-power.md:17,33-34,306`). Map: `percent`←capacity, `mv`←voltage_now/1000, `charging`←status=="Charging",
  `usb`←usb/online, `present`←voltage>0; `vbus_mv`/`vsys_mv`/`temp10` have no direct power_supply equivalent in this
  kernel (open question #6; set 0/unknown rather than fake 5040/4980/384). Poll no more than every 1–2 s
  (stock CW2015 updates at 1 s, `k12-cw2015.md:20`; board ports poll 2 s `halo_lcd4b_touch.cpp:39`).

### 6.3 Sleep / wake

- Halo sleep contract (`Halo.h:122-141`): sketch calls `halo_sleep(ms)` from `update`; port "sleeps" after the frame
  is shown; wakes on touch (swallowed as a press), BOOT (not a press), motion (if enabled), or timer; next update
  gets `halo_woke()`. On USB boards normally "pretend sleep" (frames continue, same wake reporting) unless
  `halo_sleep_on_usb(true)`. `halo_wake()` clears pretend sleep when the sketch wakes itself; `halo_asleep()`
  reports it (`web 339-359`; `halo_lcd4b_system.cpp:24-63`).
- **HiBy mapping:** simplest safe implementation mirrors `s3_lcd4b_system.cpp`: keep the process/ALSA/UI threads
  alive (frames can be skipped when fully idle), turn backlight off via `halo_display_on(false)`, watch evdev
  touch/power and a timer; on wake restore display and set `woke`. Real Linux suspend (`echo mem > /sys/power/state`,
  stock `p43-power.md:21`) tears down audio/ALSA and wake sources are limited (KX126 not a wake source per p43);
  not recommended for a music player unless playing is stopped (open question #7). `hu_swallow_touch()` must be
  called on a wake-by-touch (`halo_lcd4b_system.cpp:61`, `halo_web.cpp:354`). `halo_stay_awake(true/false)` can be
  a refcount no-op if pretend sleep keeps audio running; `halo_sleep_on_usb` no-op is acceptable.

---

## 7. Audio contract (mandatory for music player)

Evidence: `halo_web.cpp:316-338`; `Halo.h:96-115`; `halo_es_audio.cpp:14-18,133,168-229`; `sound.h:1-45`;
`volume.h:40-58`; `RE-FINDINGS.md:24-52`; `docs/re/p36-alsa-gain.md`; `p43-power.md`.

- **Call shape:** sketch supplies `HaloAudioFill fill(int16_t *buf, int n)` returning how many **mono 16-bit samples**
  it filled; a port-owned audio task repeatedly calls it (`FRAMES=256` on ESP32, `halo_es_audio.cpp:133`) and
  writes to the DAC. If fill returns <n, rest is silence; long silence lets the port stop/idle the amplifier
  (there is no separate amp on HiBy ES9218 path). `halo_audio_begin(fill,sample_rate)` default 22050; `sound.h:37`
  calls it from a worker because it takes ms. `halo_audio_volume(0..100)` sets codec volume (60 default);
  `halo_audio_get_volume()` returns it (`Halo.h:102-104`, `halo_web.cpp:316-325`).
- **HiBy mapping (mandatory, real implementation):**
  - ALSA card 0 (es9218 machine), dev 0 PCM S24_LE/S16_LE; ports drive ALSA directly per design
    (`ARCHITECTURE.md:84`, `RE-FINDINGS.md:24-52`). Do not touch FPGA/JTAG; stock kernel loads bitstream.
  - **Rate hazard:** HiBy FPGA clock table's floor is 32 kHz; rates below 32k fall through to the DSD256 clock
    (`RE-FINDINGS.md:49,52`; verify-a). The Halo music sketch's native rate is **22050 Hz** (`music.h:1-15`,
    `sound.h:37`). The Linux port must **resample 22050 → ≥32 kHz** (e.g. 44100/48000) before ALSA, or the audio
    clock is wrong. This is a required part of the HiBy audio port even though the Halo API accepts `sample_rate`
    (`halo_audio_begin(...,22050)`).
  - **Mono → stereo:** Halo fill is mono (`Halo.h:96-101`; ES8311 path duplicates to both channels); ES9218 expects
    stereo S24_LE (or format chosen); duplicate sample to L/R. Buffer periods per design (`ARCHITECTURE.md:84`).
  - **Volume:** Halo 0..100 maps to ES9218 L/R playback volume where register 0 = loudest
    (`RE-FINDINGS.md:31-37`); choose a monotonic curve with 0 → mute/silence and 100 safe (stock gain table can be
    consulted, p36). Because ES9219/init-table reload resets volume, stop stream → do port switch (if ever) →
    rewrite both volumes and filter before resuming (`RE-FINDINGS.md:32-37`; verify-a). `volume.h:40-45` computes
    its own 0..100 codec value; port only sees 0..100.
  - **Threading:** `halo_audio_begin` may spawn the audio thread/task and return; `fill` is called from that audio
    thread. The sketch's `music.h` uses volatile fields (`mu_cmd/mu_play/mu_pos`) for lock-free handoff — keep the
    same rule. If using musl/pthread, create the audio loop with realtime priority if available; never block the
    UI frame thread. The `xTaskCreatePinnedToCore` call in `sound.h:30-44` must be adapted by the shim/Linux port
    to a real thread (the web shim makes it fail/no-op and skips audio via `#ifdef __EMSCRIPTEN__`).
  - **DSD / hires:** Halo API is 16-bit mono; DSD native (PCM dev1 fmt53) is not exposed by this contract. Not needed
    for the music subset; note as future extension.
- **Microphones** (`halo_mic_*`) are recorder-only: honest stubs returning 0/0/−90/false are correct for music
  (`halo_web.cpp:326-338`). `halo_i2c_*` is likewise optional stub.

---

## 8. Start / lifecycle / threading for a Linux port

Reference: `halo_web.cpp:386-452,458-482`; `halo_lcd4b_frame.cpp:60-70`; `PopkaWatch.ino:113-194`;
`ports/README.md`.

- **`setup()`** (`PopkaWatch.ino:113-187`) runs once: `layers_alloc`, fonts, app init, `music_begin()`, nav init,
  `halo_begin(update,draw,cfg)`, `power_build()`, etc. **`halo_begin`** must return true and initialize the board
  (display/fb, touch evdev, backlight, audio optional, damage-all, `hu_begin()`).
- **`loop()`** (`PopkaWatch.ino:189-194`) repeatedly calls `halo_loop()` plus periodic housekeeping (settings poll,
  steps write, etc.). Web calls `loop()` once per `web_frame`; board Arduino calls `loop()` in the main loop task
  while the frame task is separate (`halo_lcd4b_frame.cpp:66-70`). For Linux either:
  1. a main thread runs `setup();` then a loop interleaving frame-driver ticks and `loop()`; or
  2. a dedicated frame/present thread runs `update(dt)`/`render()` while the main thread runs `loop()`/commands.
  In both, **`halo_loop()` must not block for long** and must not own frame presentation. `serial`/stdin command input
  is optional. (Inferred; item 11 decides.)
- **`halo_begin` cfg:** `HaloConfig.bus_hz/buffers/two_cores/report_ms` are ESP32-only; ignore. `name` used in logs;
  `brightness` initial backlight level; `touch` enables touch device (music requires true). `two_cores` irrelevant
  (single CPU on X1000; `halo_heavy`/two-core profiler are no-ops).
- **Clean frame skip:** if no damage, `render()` returns 0 bands and the port should not call `GET_EMPTY_BUF/
  START_DMA` (no TE idle cost, `MEASURED-DISPLAY.md:24`). When there is damage, present one DMA per logical frame with
  signals blocked between GET and START (`RE-FINDINGS.md:22`). Do not wait for vsync via `0x80044620`.
- **`main()`:** web's `main()` (`449-452`) only runs `setup()`; a Linux executable needs its own loop as above.

---

## 9. Mandatory vs optional matrix for the HiBy music player (quick checklist)

**Must implement for real (link + behavior):**

1. **Core ABI (M0):** `hb`, `hf_finger_t`, `halo_touch_samples`, `halo_damage`, `halo_damage_f`, `halo_damage_all`,
   `halo_heavy`, `halo_display_is_on`, `halo_us`, `halo_ms`, `halo_command`, `halo_trace_on`, `halo_trace_put`,
   `halo_trace_name`, `Serial`, `esp_timer_get_time`.
2. **Frame/lifecycle (M1/M0):** `halo_begin` (call `hu_begin`, init damage/frame), `halo_loop`, frame driver
   (equivalent of `web_frame` logic — not a `web_*` export), `halo_logf`/`LOG`, display output (`/dev/fb0` ioctls,
   565→XRGB8888, 180° rotation, per-buffer damage), touch ingestion (evdev GT911 → `halo_touch_samples`).
3. **Music features (M1):** `halo_audio_begin` (real ALSA card0 es9218 + 22.05k→≥32k resample + mono→stereo),
   `halo_audio_volume` (0..100 → ES9218 attenuation, re-apply after port switch), `halo_brightness` and
   `halo_display_on` (backlight sysfs; screen timeout), `halo_touch_samples` (touch), `halo_command`/`halo_logf`
   (commands/log), `esp_timer_get_time`/`millis` time base, `halo_damage_f`/`all` (music/player damage), `halo_ms/us`.
4. **Device wrapper if kept (M2):** `halo_boot_click`, `halo_boot_long()` (rect), `halo_pwr_event` (key events;
   plus HiBy mapping for 5 keys — extension/open), `halo_battery` (CW2015/AXP sysfs), `halo_sleep`/`halo_woke`/
   `halo_wake`/`halo_asleep`/`halo_sleep_on_usb`/`halo_stay_awake` (pretend sleep + backlight off), `millis`.
5. **Shim globals/helpers:** `Serial` object, `millis`/`micros`/`esp_timer_get_time`/`esp_random` (can be minimal
   but must link), `Preferences` shim (player.h uses it for Repeat/Background), `xTaskCreatePinnedToCore` shim or
   Linux pthread replacement for `sound.h`, and Linux file/storage replacement for `music.h`'s `esp_partition_*`
   (item 8/9/11; the current `music.h` flash-partition API is ESP32-specific).

**Optional — honest "no" stub allowed (O):**

- `halo_motion_begin`, `halo_steps_begin`, `halo_steps`, `halo_motion_count`, `halo_imu_begin`, `halo_imu_read`,
  `halo_imu_end` (watch/raise/steps/IMU; music player does not use; KX126 exists on HiBy if later wanted).
- `halo_mic_begin`, `halo_mic_read`, `halo_mic_db`, `halo_mic_db2`, `halo_mic_end` (recorder only).
- `halo_i2c`, `halo_i2c_write`, `halo_i2c_read` (no core/sketch caller; return `nullptr`/false).
- `halo_serial_binary`, `halo_quiet` (defined; no-op), `halo_trace_pump` (no-op), `halo_trace_put/name` no-op bodies
  with `halo_trace_on=false` (symbols still mandatory), `halo_fast_veil` only if `HALO_FAST_VEIL` is defined
  (omit define initially).
- `halo_audio_get_volume` (trivial getter; only debug device.h), `esp_random` (watch faces only), `micros` (no
  caller), `web_loop` (editor preview).
- **Round-only / not compiled on rectangular HiBy (`HALO_ROUND` undefined):** `halo_boot_short`, `halo_boot_edges`,
  `halo_take_palm`, `halo_pwr_key_event`, `halo_boot_long(bool)`, `halo_charge_limit_set`, `halo_power_off`
  (the last two are also absent from `Halo.h` in a rect build — if HiBy wants charge limit/poweroff, extend the
  port API rather than enabling round mode).
- **Browser-only (`web_*`)**: `web_frame`, `web_touch`, `web_command`, `web_rgba`, `web_dirty`, `web_panel`,
  `web_last_px`, `web_brightness`, `web_display_on`, `web_clock_ms`, `web_finger_y`, `web_nav_pull`, `web_loop`,
  `main()` as written, `WebSerial` as a browser console. Reuse their **logic** in a new Linux `halo_hiby.cpp`
  (frame/touch/command), not their symbol names.

---

## 10. Open questions / risks (needs item 11 or device measurement)

1. **Frame clock at 40 fps vs Halo's 60 Hz model.** Web `web_frame` requires `ticks` from elapsed wall time,
   clamped 1..4; a naive Linux loop tied to present would run 1 tick per 40 Hz frame and slow all animations 33 %.
   Decide whether the frame driver is fixed 60 Hz tick driver decoupled from present, or present-paced with
   accumulated `ticks = elapsed/16.667ms`; verify animation speed, fling physics and `halo_heavy` on device. Also
   decide whether `update(dt)` runs at 60 Hz while presenting only when damage occurs. (**open**, inferred from
   `halo_web.cpp:458-481` + `MEASURED-DISPLAY.md:8-24`).
2. **`halo_display_on(false)` implementation & SET_SLEEP conflict.** Stock screen-off writes backlight 0 then
   `SET_SLEEP(1)` (`p43-power.md:269`), but measured/design rules forbid calling `0x80044620` at all
   (`RE-FINDINGS.md:13`; SWARM-BRIEF:11). Start with backlight 0 only (plus stop presenting); test whether panel
   remains dark and wake restores. Decide whether pixel-level dimming (web `shade()` gamma) is needed for Always-On
   or whether backlight-only suffices; map brightness 0..255 → PWM 14..255. (**open**).
3. **Touch cadence at ~33 Hz and timestamp/lead.** GT911 kernel work has 30 ms debounce (`k13-touch.md` §1.3/§4.3;
   `p33-touch-input` used 32 ms timerfd) while Halo/web models ~100 Hz reports with 8 ms lead. Test scroll/fling
   quality from evdev event6; decide whether to synthesize held repeats as `web_frame:465-466` does, whether to
   bypass kernel debounce via `/dev/i2c-1` (not recommended; kernel driver owns chip) and exact coordinate
   orientation (raw touch + rotated pixels per k13 §1 item 6). (**open**).
4. **Physical key mapping / missing Halo API.** Halo exposes only BOOT and PWR; HiBy has 5 keys
   (PlayPause 164, Next 163, Prev 165, Vol+ 115, Vol- 114, Power 116) on two evdev devices (`k14-keys.md`).
   Decide mapping to `halo_boot_click/boot_long` and `halo_pwr_event` or add a HiBy extension (proposal header
   includes a minimal suggested `halo_hiby_key_event` idea — not final). Also `halo_power_off`/charge-limit are
   round-only in `Halo.h`; if the HiBy player needs poweroff, add an extension and pick a safe mechanism (stock
   `poweroff`/hibernate? architecture says never PMIC directly). (**open**).
5. **Audio:** 22050 Hz mono fill must be resampled to ≥32 kHz (`RE-FINDINGS.md:49,52`) and converted mono→stereo
   S24_LE; choose resampler (linear/polyphase), buffer/period size and thread priority; map Halo volume 0..100
   to ES9218 L/R volume (0=loudest) and test on the actual ES9218 unit (unit recorded as ES9218 path, `dac_choice=0`,
   bus #112; but es9218 vs es9219 only via reg 0x40). Never switch output port during playback; if ever switched,
   re-write filter + both volumes (`RE-FINDINGS.md:24-37`). The existing `music.h` uses ESP32 flash partition
   (`esp_partition_*`) and `Preferences`; storage path for HiBy (SD `/mnt/sd_0` or rootfs) is item 8/9/11.
   (**open/inferred**).
6. **Battery fields.** `HaloBattery.vbus_mv`, `vsys_mv`, `temp10` have no direct CW2015 power_supply attrs
   (AXP202 supplies expose `usb` online/voltage/current and `axp_battery`, but `ARCHITECTURE.md:42,123` says never PMIC);
   decide whether to set them 0 or read `/sys/class/power_supply/usb/voltage_now` if present. Also poll cadence and
   `charging` mapping from `status` string. (**open**).
7. **Sleep model.** Pretend sleep (backlight off, process/audio alive, touch/boot/timer wake) vs real suspend
   (`echo mem > /sys/power/state`, stock `p43-power.md:21`). For a music player, pretend sleep is recommended so
   playback and wake-on-touch remain responsive; real suspend may stop ALSA/UI and PWR key is the only wake source.
   Confirm screen-off/on sequence and whether audio should keep playing with screen off (`music.h` comment: music
   keeps playing when screen closed). (**open**).
8. **Build integration with read-only PopkaStudio.** `halo_board.h:16-19` has no HiBy branch and errors for
   unknown boards; PopkaStudio is read-only. Item 9/11 must decide whether to vendor/copy `lib/Halo` into
   `app/halo` (or use a wrapper header/`-include` override) and supply a `hiby_r3pro/board.h` with `HALO_W=360`,
   `HALO_H=480`, `HALO_PX`, `HALO_COMPACT 1`, **no `HALO_ROUND`**, **no `HALO_SQUARE`** (360×480 is tall like
   `wt32sc01p` compact, not square like LCD4B). Also `player_rect.h`'s non-round/non-square layout defaults are tuned
   for the 7″ P4 (1024×600 coordinates) — HiBy 360×480 needs its own compact layout branch or a new sketch layout
   (item 8/11). (**open**).
9. **`halo_loop` / `main` / threading.** Web calls `loop()` inside `web_frame`; ESP32 runs `loop()` in a separate
   Arduino task from the frame task. Choose the Linux architecture (single loop vs frame thread + audio thread +
   input thread) and make sure `halo_loop` is non-blocking, `setup()` runs once, and `main()` drives frames
   (unlike web's `main()` which only calls `setup()`). (**open**).
10. **Clock epoch / 32-bit wrap.** Web animation clock starts at 1,000,000 µs; board starts at 0. `halo_us/ms`
    and `millis/micros` are uint32 and wrap (~71 min for µs, ~49 days for ms). Apps should use differences; Linux
    port should use monotonic clocks, keep `m_clock` separate from wall time, and confirm no app stores `t0` across
    wrap incorrectly. (**open/low risk**).
11. **`halo_begin` behavior on failure & `cfg.touch=false`.** Web always returns true and ignores `cfg.touch`.
    Linux port should return false if `/dev/fb0`, evdev or audio init fails, and honor `cfg.touch` if a headless
    build is ever made. Decide whether `halo_begin` blocks while opening devices (`halo_begin` is called in
    `setup()` before first frame; audio can be lazy as in `sound.h`). (**open**).
12. **Display rotation vs touch orientation consistency.** k13 says kernel coordinates are raw panel (0..360 ×
    0..480) and the replacement UI should rotate pixels 180° and use touch x/y directly; SWARM-BRIEF says "180°
    rotation baked in" for fb. Confirm on device with a tap test that Halo logical (0,0) top-left and touch raw
    (0,0) coincide when the port rotates its XRGB8888 copy 180°; if the port instead pre-rotates rendering, rotate
    touch too. (**open, needs device**).

---

## 11. Proposed code (optional, unbuilt)

Under `app/halo/proposal/halo-port-contract/`:

- `README.md` — what the proposal is and is not.
- `halo_hiby_port.h` — a checklist header (board constants suggestion, contract symbol classes, optional HiBy
  media-key extension idea).
- `halo_hiby_optional_stubs.cpp` — honest "no" stubs for the optional surface (motion/steps/IMU, microphones,
  I2C, trace/serial-binary, round-only disabled), intended to be compiled only in the Linux port after reviewing
  definitions/conflicts.

These are **proposals, unbuilt and untested**; item 11 (`PORT-SPEC.md`) and claude own the final implementation.
