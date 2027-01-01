# Swarm assignment #2 — map PopkaStudio/Halo for a HiBy R3 Pro Linux/MIPS port

Owner pivoted: we are NOT using LVGL. We are porting the owner's own from-scratch renderer **Halo** (`~/hub/PopkaStudio/lib/Halo`) to the HiBy R3 Pro and running its existing apps (Music player, Radio, Settings). Halo is immediate-mode, damage-tracked, 16-row **bands**, "only changed rows go to the panel" — which matches our measured fb (40fps partial / 11fps full, docs/design/MEASURED-DISPLAY.md). It already builds to WASM via a non-ESP32 **host port** (`studio/engine/halo_web.cpp` + `studio/engine/shim/`); our Linux port mirrors that but targets /dev/fb0.

## Goal
Produce (a) a precise understanding of Halo's render model + port contract, and (b) a concrete **HiBy port spec** + proposed port code, so claude can implement `ports/hiby_r3pro` and build the music UI. Static analysis only.

## HARD BOUNDARIES
- **Static only.** No device, adb, USB, emulator, no building on device, no running firmware binaries. claude owns the device + app/player + emu/ + re/ghidra-proj/.
- **`~/hub/PopkaStudio` is READ-ONLY.** Do NOT modify, build, or commit anything there (it is the owner's separate repo, shared with other agents). Read it; write all outputs into THIS repo (~/hub/hiby-r3-pro) under `docs/halo-port/<area>.md` and proposed port code under `app/halo/proposal/` (clearly marked "proposal, unbuilt").
- Respect measured hw facts: 360x480 XRGB8888 fb, 180° rotation baked in, ioctls GET_EMPTY_BUF 0x80044660 / START_DMA 0x80044661, never SET_SLEEP 0x80044620, panel link RGB565; touch = evdev event6 GT9XX; audio = ALSA card0 es9218; battery/backlight via sysfs. See docs/design/RE-FINDINGS.md, MEASURED-DISPLAY.md, docs/re/k01/k03/k07/k13.
- trochia: unique `--me halo-<role>`, `--root ~/hub/hiby-r3-pro`, post status+done only.

## Work items (one agent each)
1. **render-model** — halo_spans.h, halo_internal.h, the band loop in halo_web.cpp (lines ~118-181) and ports/s3_lcd4b/halo_lcd4b_frame.cpp: the exact damage→band→draw()→band_out sequence a port must reproduce; HALO_ROWS/BANDS, dmg spans, clean-frame skip.
2. **draw-primitives** — lib/Halo/src/halo_draw.cpp: full primitive list (text, circle, rect, image, gradients, blending), the pixel/color format (confirm RGB565 uint16 HALO_PX), alpha handling. What buffer format + conversions a 32bpp-fb port needs.
3. **ui-items** — halo_ui.cpp: the HaloItem system (items tracking own damage), item kinds (HP_PARTS), springs/animation, touch→item hit-testing.
4. **lists-nav-roll** — halo_list.cpp, halo_roll.cpp, halo_nav.cpp + firmware upager.h/ui.h: the list/roller/nav kit the apps sit on (Wear-OS scrolling, pages, page dots), their public API.
5. **port-contract** — enumerate EVERY function/symbol halo_web.cpp implements that the core/sketch calls (frame driver web_frame, halo_damage*, touch samples, display on/off, battery, boot/pwr keys, audio, i2c, clock, steps, sleep). The exact mandatory-vs-optional porting surface for a MUSIC PLAYER (watch/motion/round-only = optional).
6. **shim** — studio/engine/shim/{Arduino.h,esp_timer.h,HaloClock.h,Preferences.h,esp_partition.h}: what each provides and a **Linux/musl adaptation spec** (millis/micros/delay/Serial/String/min/max, Preferences→a file, clock). zig c++ compatible.
7. **hw-port-reference** — ports/s3_lcd4b/{frame,display,touch,system,audio}.cpp + esp32_common: the real-hardware half pattern (rectangular board), to cross-check the web port and inform ours (esp. frame pacing + touch).
8. **apps-inventory** — firmware/PopkaWatch: PopkaWatch.ino include order + the Music player app, Radio, Settings .h files, their deps and hardware needs. Define a **minimal rectangular music-player sketch subset** for the HiBy (drop watch faces, motion, round-only).
9. **build-pipeline** — studio/studio.py write_sketch + tools/halo_assets.py + tools/scene_pack.py: how a buildable sketch (layers.h, config.h, fonts) is produced for a board WITHOUT the GUI; the rectangular/compact path; what a new "hiby" board passport/board.h needs.
10. **fonts-assets** — tools/halo_assets.py, gen_icons.py, the font/image binary format halo_assets.cpp consumes; the font set needed for 360x480.
11. **PORT-SPEC (synthesis)** — combine 1-10 into: `board.h` for hiby_r3pro (HALO_W 360, HALO_H 480, HALO_PX 565, HALO_COMPACT, CPU/TLS), and a function-by-function spec for `halo_hiby.cpp` (frame push with 565→XRGB8888 + 180 rot + our ioctls + per-band damage; evdev GT9XX→halo_touch_samples; gpio-keys→boot/pwr; sysfs battery/backlight; ALSA es9218 audio fill), plus the exact **zig c++ static-mipsel build command** (mips32r2+nomadd4, musleabihf, -I shim -I Halo) and file list. Write docs/halo-port/PORT-SPEC.md.

Deliver each as docs/halo-port/<item>.md; claude implements + builds + tests on device.
