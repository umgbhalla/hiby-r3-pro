# app/ — custom HiBy R3 Pro player (hibyui)

Role: lead / design. Date: 2027-01-01. **Planned** layout and toolchain; no sources exist yet. This is the build tree for the single static MIPS userspace player designed in `docs/design/ARCHITECTURE.md` (read that first; `docs/design/TEST-HARNESS.md` for the first on-device binary). Prior-art pattern: `third_party/community/kjostuff__tierce-cf` (MIT) — reused as structure, not copied wholesale.

**Never touched by this codebase:** `emu/` (read-only HAL + SDL sim), `re/`, `dumps/`, `docs/re/`. The device is off-limits to the design role; on-device steps are run by the device-owning worker (ARCHITECTURE §7).

## Planned directory layout

```
app/
  Makefile            two goals from one tree: device (zig cc) + sim (host cc + SDL2)
  lv_conf.h           LVGL 9.2.2 config: LV_COLOR_DEPTH 32, heavy backends off, LV_MEM_SIZE 3MB
  build.zig           optional alternate multi-target build (Makefile is the proven default)
  src/
    main.c            thread setup (UI + SCHED_FIFO audio engine + workers), event loop
    platform/
      sys.c           /sys, /proc/jz, DAC family, backlight, jacks, power  (sys.h)   [never mtd*/PMIC]
      panel_fb.c      device display backend over fb0 ioctls; 180-rot shadow  (implements emu/panel.h)
      lv_panel.c      bridges LVGL flush_cb / indev to the panel backend
      input_evdev.c   open-by-name evdev, raw 16-byte records, gesture FSM   (input.h)
    audio/
      engine.c        SCHED_FIFO pull loop, ALSA hw, command queue, astatus_t publish  (audio.h)
      dac.c           per-family policy; port-switch sequence; refuse unknown  (dac.h)
      resample.c      resolve_rate() + integer-ratio polyphase (<32k, 64k)
      dec_*.c         dr_flac/dr_mp3/dr_wav + minimal-FFmpeg facade + DSF/DFF unpacker
      dsp.c           5-band EQ + ReplayGain (bypassed neutral / for DSD)
    lib/              lib.c  scan/index (worker), ref-counted track store       (lib.h)
    state/            state.c  nvlist settings + resume, atomic /data writes     (state.h)
    ui/               screens, virtualized recycled-row list, read-along reader, volume model  (ui.h)
    util/
  vendor/
    lvgl/             9.2.2 pinned + patches/ applied at checkout
    dr_libs/          dr_flac.h dr_mp3.h dr_wav.h (public domain)
    ffmpeg-min/       trimmed demuxers/decoders (LGPL — source offer + relink)
    readalong/        ipod-readalong core + package v1 (readalong_player.h boundary)
  tools/
    deploy.sh         DESIGN: SIGSTOP player → push+run from /tmp → SIGCONT (never flashes)
    run-sim.sh        make sim && ./build/sim
    gen_version.sh    version.h from git short hash + date (reused tierce pattern)
  boot/
    player            the /ui_data/player supervisor (full text in ARCHITECTURE §4)
    keyheld.c         read-only EVIOCGKEY helper for the held-key fallback
  build/              gitignored
```

(Packaging — `tools/build_upt.sh`, `ubifs_manifest.py`, `manifest_diff.py`, `fwcheck` — is the updater subsystem's add-only builder, re-targeted to name=r3pro; see ARCHITECTURE §7. It consumes the user's own stock `.upt` and is gated at M4.)

## Toolchain

- **Compiler:** `zig cc` (LLVM/clang driver), no SDK install. Verified to emit static musl MIPS32r2 o32 hard-float with device ELF flags 0x70001005 (verify-a).
- **Device target:** `-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static`. `+nomadd4` is **mandatory** (XBurst fused-multiply-add hazard; `-mno-madd4` alone is insufficient — verify-a). Audit the final link with `llvm-objdump -d` for `madd.s/madd.d` in prebuilt musl/compiler-rt (OPEN).
- **libc:** static musl (self-contained; sidesteps glibc 2.16 / LGPL relink).
- **Device CFLAGS:** `-O2 -ffunction-sections -fdata-sections -fno-strict-aliasing -std=gnu11 -pthread -DLV_CONF_INCLUDE_SIMPLE -Iapp -Iapp/vendor/lvgl -Iapp/vendor/lvgl/src -I../emu` (+ `-fwrapv` on jpeg TUs).
- **Device LDFLAGS:** `-static -Wl,--gc-sections -s -pthread -lm`.
- **Sim:** host `cc` + SDL2 at exactly 360x480, RGB565 output quantization, two-stale-buffer model, single-touch, real evdev codes; compiles `../emu/panel.h` + `../emu/panel_sdl.c` read-only.

## Budgets (hard caps — ARCHITECTURE §7)

RAM (~57 MB free): library index ≤8 MB, cover LRU ≤4 MB, glyph cache ≤1 MB, LVGL heap 3 MB, shadow 0.66 MB; caches evict, never grow. On-device RSS check at M3. Rootfs UBIFS headroom ≈12.8 MiB compressed at `max_leb_cnt=480`; `mkfs.ubifs -m 2048 -e 126976 -c 480 -x lzo` must fail loudly on overflow. uImage stays stock (<4 MiB, byte-identical).

## Status

Design only. Build order and milestones M0–M7 are in ARCHITECTURE §8 / RESEARCH.md §7. Nothing here has been compiled or run; no device access from this role.
