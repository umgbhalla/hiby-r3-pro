# HiBy R3 Pro custom player — consolidated architecture

Role: lead / design. Date: 2027-01-01. Status: **static design only** (nothing built or run on hardware; device is owned by another worker). This file consolidates the subsystem designs and resolves the critic's must-fix conflicts. Evidence is cited as `RESEARCH.md §N`, `FIRST-CONTACT.md`, `research/<file>.md`, `verify-a/-b #N`. Anything needing on-device measurement is marked **OPEN**.

Prior art: `third_party/community/kjostuff__tierce-cf` (MIT, first-gen R3) is the closest working LVGL-on-HiBy player. We reuse its *structure and patterns* (hook supervisor, flush_cb shadow, nvlist, build_upt pipeline, recycled-row list) but re-target every device-specific fact to the R3 Pro fw 2.2 (RESEARCH.md §5).

---

## 0. Target & hard constraints

- SoC Ingenic X1000E, MIPS32r2 LE o32 hard-float, single ~1 GHz core; ~57 MB RAM free; stock Linux 3.10.14 (fw 2.2, 7 Feb 2023) kept (RESEARCH.md §4).
- Display: 360x480 command-mode SLCD, 32bpp XRGB8888 fb, stride 1440, two buffers (buf0 @0, buf1 @692224), panel mounted 180° vs touch (display.md; verify-a #5).
- Audio: dual DAC behind HBC3000 FPGA; family varies per unit (CS43131 / ES9218 / ES9219C) — one kernel, three DACs (RESEARCH.md §3).
- Userspace replaced **only** via the stock `/ui_data/player` hook. Kernel/bootloader/recovery untouched. No runtime flash/PMIC writes.
- We never touch `emu/`, `re/`, `dumps/`, `docs/re/`.

The five **hard safety facts** (FIRST-CONTACT, verify-a/-b) are invariants, repeated in §6.

---

## 1. Process & thread model

**One static MIPS binary, one process** (name: `hibyui`), static musl (toolchain §7; firmware.md §5 — glibc 2.16 / missing libstdc++ make dynamic linking hostile). Single address space so the audio engine shares decode/DSP buffers with no IPC (arch design).

Threads:

| Thread | Sched | Owns | Never touches |
|---|---|---|---|
| **UI** | SCHED_OTHER | LVGL, display backend, evdev input | ALSA hw |
| **Audio engine** (1) | **SCHED_FIFO prio ~10** + RLIMIT_RTTIME ~3 s, degrade to SCHED_OTHER if refused | ALSA hw, decoder, DSP, mixer/DAC state | LVGL |
| Workers (detached) | SCHED_OTHER | library scan, cover decode/pre-scale, net | LVGL, ALSA hw |

**Resolution of critic must-fix #3 (scheduler):** the real-time audio engine uses **SCHED_FIFO, priority ~10**, guarded by `RLIMIT_RTTIME` (~3 s) and `mlock` of the audio buffers only (not `mlockall`). FIFO chosen for determinism; the audio engine owns this policy and declares it in `audio.h`. Forked children (BT `aplay`, wifi scripts) reset to SCHED_OTHER before `exec` (tierce audio.c:541). **OPEN:** whether this 3.10 kernel permits userspace RT at all, and whether prio ~10 on one core starves the UI/watchdog while FLAC+EQ approach ~100% CPU at 176.4/192k — measure at M3; the SCHED_OTHER degrade path is mandatory.

Golden rules (enforced by module boundaries): LVGL only on the UI thread; ALSA hw only behind the audio engine; all `/sys` & device nodes behind `platform`; all DAC-family divergence behind `dac` (refuse unknown family); all persistence behind `state` writing `/data` atomically.

---

## 2. Module map

```
platform/   sys.h   — ONLY code that reads/writes /sys, /proc/jz; DAC family, backlight, jacks, power. Never mtd*/PMIC.
display/    disp.h  — LVGL display + fb backend (panel_fb.c on device, panel_sdl.c in sim). UI thread only.
input/      input.h — evdev open-by-name, 16-byte raw records, gesture FSM, global media-key router.
audio/      audio.h — THE async boundary; only code touching ALSA hw/mixer. SCHED_FIFO engine thread.
audio/dac/  dac.h   — per-family volume direction/scale, port list, filters, enforced port-switch sequence.
lib/        lib.h   — library scan/index (worker), ref-counted track store, browse queries.
state/      state.h — nvlist settings + resume; atomic write to /data; force_stock / nowifi flags.
ui/         ui.h    — screens, widgets, virtualized list, read-along reader, volume model (UI<->att inversion).
hook+pkg            — /ui_data/player supervisor (§4) + offline add-only .upt builder (§7, updater subsystem).
```

The HAL contract is `emu/panel.h` (read-only, shared by device and sim builds). Device backend `app/src/platform/panel_fb.c` implements the same five functions against the kernel fb ioctls; the sim uses `emu/panel_sdl.c` unchanged.

---

## 3. Display / input / audio / back-end interfaces

### 3.1 Display (disp.h) — **orientation model is fixed here (critic must-fix #1)**

**Resolution:** there is ONE orientation pipeline, and the two apparent designs were the same pipeline seen from different altitudes:

- **Above `disp.h` everything is upright, logical 360x480.** LVGL renders upright into its *own* draw buffer (partial/direct render). UI code, damage at the widget level, scroll and transitions all reason in upright logical coordinates. (This is what `arch` and `ui` meant by "upright shadow".)
- **Inside the device backend the RAM shadow is held in fb orientation (180° baked in).** `flush_cb` is the single place rotation is paid: it copies LVGL's draw buffer into the shadow applying `FB(x,y) = (SH-1-y)*stride/4 + (SW-1-x)`, and unions the mapped (fb-space) damage rect into a **per-kernel-buffer-index** accumulator. (This is what `display` meant by "rotation baked into shadow".)
- **`present()` is then a pure linear `memcpy`** of one buffer index's accumulated rect — no per-pixel math — MXU-optimizable later.

Because rotation lives entirely inside the backend below `disp.h`, the sim backend is identity (desktop window, upright) and only `panel_fb.c` rotates. This resolves all four consequences the critic listed: damage-rect space, scroll-blit space and transition compositing are **fb-space inside the backend, upright above disp.h**; and LVGL renders into its own draw buffer (not the shadow), so "direct-render into the shadow" is not used — ui's open question is closed this way.

Key calls:
- `disp_init()` → open `/dev/fb0` O_RDWR, assert `FBIOGET_VSCREENINFO` (32bpp, 360x480, stride 1440, smem_len 1384448), `mmap`, `fbbase[0]=m`, `fbbase[1]=m+692224`, alloc rotated shadow (691200 B, cached RAM), zero `pending[0]/pending[1]`. Returns <0 → hook falls back to stock+adb (§4).
- `flush_cb(disp, area, px_map)` → rotate-copy into shadow, union fb-space damage into BOTH `pending[i]`, `lv_display_flush_ready()`.
- `present()` → if both `pending` empty and no forced resend, return (idle; panel holds its own GRAM). Else: `sigprocmask(SIG_BLOCK, &all, &old)`; `ioctl(GET_EMPTY_BUF=0x80044660, &idx)`; linear `memcpy` of `pending[idx]` rows shadow→fbbase[idx]; clear `pending[idx]`; `ioctl(START_DMA=0x80044661, &zero)` (arg ignored); restore mask. The GET..START window is allocation/callback/longjmp-free.
- `disp_blank(on)` via `FBIOBLANK` (+ `FB_BLANK_UNBLANK` on every exit path). Backlight via platform PWM. **NEVER ioctl 0x80044620 (SET_SLEEP) or 0x80044630 (wait-idle).**
- Optional backend-internal `disp_scroll_region()` (shadow memmove in fb space) and the 80/300/900 ms resend are **off by default** pending M2 (display.md §67 stale-third fault).

Pacing is `GET_EMPTY_BUF` blocking (TE-paced, ≤2 frames in flight). fps target is config-driven (RESEARCH.md §7 M2 rule). **OPEN:** real TE rate, rotated-copy bandwidth, whether `GET_EMPTY_BUF` returns only {0,1} lowest-free, and whether the stale-third fault recurs.

### 3.2 Input (input.h)

Non-blocking drain in the UI loop, **outside** the present() GET..START critical section. Raw 16-byte records `struct {int32 sec,usec; u16 type,code; int32 value}` — **never** libc `struct input_event` (musl 64-bit time_t = 24 B mismatch; display.md §7). Open by `EVIOCGNAME` with capability fallback (verify-a #15: event numbers vary by batch). Accept protocol A and B, **single contact only** (verify-a #14: Goodix drops frames with ≥2 contacts), with a ~250 ms stale-touch watchdog that synthesizes release. Self-paced repeat + per-code debounce (no kernel autorepeat). Emits two streams: raw pointer (for LVGL scroll) + discrete gestures (TAP/LONG_PRESS/SWIPE/EDGE_SWIPE/DRAG). Key map (verify-a #15): VOL- 114, VOL+ 115, NEXT 163, PLAYPAUSE 164, PREV 165, POWER 116. Touch passes through upright (NOT flipped; display.md §6/§69). Input emits **intents only** — never writes ALSA volume or switches ports. Stock gesture→action map (swipe-left=play, swipe-right=settings, edge-swipe=quick-panel) is **config-driven and UNVERIFIED** (its RE lives in `docs/re/`, off-limits) — **OPEN**.

### 3.3 Audio (audio.h) — **the async boundary; single shared snapshot (critic must-fix #4)**

Only code touching ALSA hw/mixer. Pull model: decode → optional DSP → blocking `pcm_writei` (the write paces the loop), 4 periods × 4096 frames (8192 if rate>48k). PCM = card0/dev0 S24_LE; native DSD = card0/dev1 format 53, rate = DSD_clock/32, idle pattern `0x3CC33CC3` (audio.md; verify-a audio 12).

UI↔audio contract:
- UI→audio: mutex+condvar command queue, typed wrappers.
- audio→UI: ONE mutex-guarded `astatus_t` snapshot + an `eventfd` the UI `poll()` loop watches; `audio_lock(on)` blocks with ≤4 s ack before sleep/shutdown/SD-eject.

**The single shared `astatus_t` (unified — this struct is authoritative in audio.h):**
```
typedef struct {
  int      state;          /* stopped/playing/paused/locked */
  int      qlen, qpos;
  int      att, att_cap;   /* ALSA attenuation 0..255, 0 = LOUDEST, 0.5 dB/step; att >= att_cap */
  int      shuffle, repeat, locked;
  char     title[128], artist[128], album[128], path[512];
  uint32_t dur_ms, pos_ms; /* pos_ms: monotonic, from ALSA hw pointer (snd_pcm_delay) */
  uint32_t rate; int bits; int fmt;
  int      rg_db;          /* applied ReplayGain, tenths of dB, for display */
  char     err[96];
  uint64_t rev;            /* monotonic publish counter */
} astatus_t;
```
**Unified volume/output API (engine speaks ONLY attenuation; UI owns the human inversion):**
- `audio_vol_set(int att)` — absolute attenuation, clamped to `[att_cap, 255]`.
- `audio_vol_step(int loud_steps)` — signed **loudness** steps (0.5 dB each; +1 = louder → `att -= 1`), clamped. (Resolves the unspecified unit: the argument is loudness, the engine inverts internally.)
- `audio_set_cap(int att_cap)`.
- `audio_set_output(int port)` — 0=SPDIF, 1=line, 2=3.5mm, 3=2.5mm balanced (drops the duplicate `audio_set_out` name).
- `audio_set_filter(int mode)`, `audio_set_shuffle/repeat/timer`.
- Transport: `audio_play_queue/queue_add/next/prev/toggle/pause/resume/stop/jump/seek_ms/restore`.
- `audio_get_status(astatus_t*)`, `audio_event_fd()`, `audio_drain_events()`.
- **Read-along feed:** `audio_get_position(uint64_t *frames, uint32_t *rate)` — low-latency monotonic sample position across gapless segment boundaries (the reader calls this once per UI frame; the same value backs `astatus_t.pos_ms`). **OPEN:** sample-accuracy across gapless MP3/AAC segment joins (encoder delay) bounds reader highlight drift.

The UI volume model presents human-normal (0=silent…max=loud), inverts to attenuation, and calls `audio_vol_set`; output change is a Settings action that stops the stream first (§6 safety).

Mixer ctl names (card0): `Left/Right Playback Volume` (0..255), `Digital Filter` (0..7), `Output Port Switch`. **Not used:** `Hardware Mute`, `isDSD` (no-ops on ES9218/9219) — mute = `pcm_stop` / explicit volume write.

Sample-rate policy — `resolve_rate()` is the **single source of truth** shared with any subsystem reasoning about rates. Supported PCM set = {32, 44.1, 48, 88.2, 96, 176.4, 192, 352.8, 384} kHz. Software-resample 8/11.025/16/22.05/24 kHz **and 64 kHz** (64k is in the FPGA table but absent from the I2S DAI mask, verify-a audio 11 — a justified extension of hard-fact #2, folded into the one table). DSD → clock/32.

### 3.4 Back-end / platform (sys.h)

`plat_dac_family()` → {CS43131|ES9218|ES9219|UNKNOWN} via `/sys .../dac_choice` (1=CS43131, 0=ES; GPIO19 selects — verify-a #2). ES9218-vs-9219 only appears in dmesg after an analog port powers the DAC (audio.md §135) — **treat all ES as ES9219 (worst case)**, degrade CS43131 conservatively. `plat_backlight_set`, `plat_headset_state`, `plat_sleep`, `plat_reset_mark(clear)`. The ONLY code reading/writing `/sys` & `/proc/jz`; never mtd*/PMIC. **OPEN:** exact `dac_choice` node path & this unit's family (blocks all audio; one read, M0).

---

## 4. The /ui_data/player hook (full text)

POSIX `/bin/sh` supervisor. Adapted from tierce-cf `boot/player`, hardened: adbd (not sshd) first in dev builds, **self-backgrounds the supervise loop so rcS reaches S99 regardless of whether S92 runs us foreground or background** (the OPEN S92 blocking-mode question, verify-b #3/#9), five stock-fallback triggers. A broken hibyui must never cost UI **and** adb (verify-b §4/#9). Clean `exit 0` = intentional; the stock-fallback `exec "$STOCK"` path reproduces the known-good no-hook stock boot exactly, so it is safe whatever S92 does.

```
#!/bin/sh
# /ui_data/player - supervisor for the custom player (hibyui).
# Run by /etc/init.d/S92_03_start_music_player; installed ADD-ONLY by tools/build_upt.sh.
#
# Falls back to the stock HiBy UI (/usr/bin/hiby_player.sh) when:
#   1. hibyui missing / not executable;
#   2. one-shot flag $FLAG present (consumed): power-menu "stock UI" or crash-loop recovery;
#   3. persistent SD flag /mnt/sd_0/hiby_stock present (needs no working software at all);
#   4. Previous key held at boot (needs no SD);
#   5. hibyui exits abnormally >=3 times in <120 s: write $FLAG + reboot to stock.
# hibyui exit code: 0 = intentional (power menu / firmware update / signal); nonzero = abnormal.
# Wi-Fi: only the stock player started it, so we do (unless $NOWIFI).
# Public image ships NO adbd marker and NO keys. HBY_* env vars are for tests only.

D=${HBY_DIR:-/data/hibyui}
HY=${HBY_BIN:-/usr/bin/hibyui}
KEYCHK=${HBY_KEYCHK:-/usr/bin/keyheld}
STOCK=${HBY_STOCK:-/usr/bin/hiby_player.sh}
SDFLAG=${HBY_SDFLAG:-/mnt/sd_0/hiby_stock}
FLAG=${HBY_FLAG:-$D/force_stock}
BLOG=${HBY_LOG:-/tmp/hibyui_boot.log}
REBOOT=${HBY_REBOOT:-reboot}
WIFI=${HBY_WIFI:-/sbin/wifi_on.sh}
NOWIFI=${HBY_NOWIFI:-$D/nowifi}
ADBD=${HBY_ADBD:-/usr/bin/adbd}
DEVMARK=${HBY_DEV:-/ui_data/devmode}   # dev-build marker; absent in public image
KEYCODE=165                             # KEY_PREVIOUSSONG (Linux stage; distinct from U-Boot Volume+)
MAXCRASH=3
WINDOW=${HBY_WINDOW:-120}

log()   { echo "$(cut -d' ' -f1 /proc/uptime) player: $*" >> "$BLOG"; }
stock() { log "stock HiBy UI ($1)"; exec "$STOCK"; }

# --- run BEFORE backgrounding so adb + fallback never depend on our supervise loop ---

# dev builds only: start adbd FIRST so a crash of hibyui never loses adb.
if [ -f "$DEVMARK" ] && [ -x "$ADBD" ]; then ( "$ADBD" ) >/tmp/devadbd.log 2>&1 & log "adbd (dev) started"; fi

[ -x "$HY" ] || stock "hibyui missing"
if [ -f "$FLAG" ]; then rm -f "$FLAG"; stock "one-shot flag consumed"; fi
[ -f "$SDFLAG" ] && stock "SD flag present"
if [ -x "$KEYCHK" ] && "$KEYCHK" $KEYCODE 1500; then stock "Previous held at boot"; fi

# Wi-Fi as stock did (backgrounded, never blocks start).
if [ ! -f "$NOWIFI" ] && [ -x "$WIFI" ]; then ( "$WIFI" ) >/tmp/wifi_on.log 2>&1 & log "Wi-Fi started"; fi

# --- supervise loop, self-backgrounded so S92 returns and rcS reaches S99 (clears the good-boot mark) ---
supervise() {
    c1=; c2=; c3=
    while :; do
        log "launching hibyui"
        "$HY" >/dev/null 2>&1
        rc=$?
        if [ $rc -eq 0 ]; then log "hibyui exit 0 (intentional): done"; exit 0; fi
        now=$(cut -d. -f1 /proc/uptime)
        log "hibyui abnormal exit (code $rc) at t=${now}s"
        c1=$c2; c2=$c3; c3=$now
        if [ -n "$c1" ] && [ $((now - c1)) -lt $WINDOW ]; then
            log "$MAXCRASH abnormal exits in <${WINDOW}s: flag + reboot to stock"
            mkdir -p "$(dirname "$FLAG")" 2>/dev/null
            : > "$FLAG"
            $REBOOT
            exit 0
        fi
        sleep 1
    done
}

supervise </dev/null >/dev/null 2>&1 &
exit 0
```

A companion `keyheld` helper (read-only `EVIOCGKEY`, from tierce-cf `boot/keyheld.c`, built with our toolchain) backs trigger #4. **OPEN:** does S92 run the hook foreground or background (verify-b, confirm by reading the full S92 via a rootfs inspection outside `dumps/`); exact clean-exit semantics (poweroff vs sleep vs reboot) per exit code; whether to start adbd via stock `K90adb` or directly, and whether adbd here honors auth.

---

## 5. Safety invariants each module must hold

| # | Invariant | Owner module | Evidence |
|---|---|---|---|
| S1 | Set a capped safe **attenuation before the first pcm open** and **re-write both L/R volumes after every port switch, before unmute**; attenuation 0 = LOUDEST | audio + dac | verify-a audio 1/13; RESEARCH.md §5 |
| S2 | **Never switch output port during playback**: stop stream → switch → re-write Digital Filter + both volumes → restart | dac (single enforcement point) | verify-a audio 13 |
| S3 | Never rely on `Hardware Mute`/`isDSD`; mute via `pcm_stop` | audio | audio.md |
| S4 | `GET_EMPTY_BUF`/`START_DMA` **paired 1:1, signals blocked between**; window trivial | display | verify-a #5 |
| S5 | **Never** ioctl 0x80044620 (SET_SLEEP) or 0x80044630 | display + platform | display.md trap 5 |
| S6 | No runtime write to mtd*/PMIC; the only flash writer is the offline .upt builder | all / updater | firmware.md §8 |
| S7 | Resample <32 kHz (and 64 kHz); FPGA table floors at 32 kHz | audio `resolve_rate` | verify-a audio 8/11 |
| S8 | Persistence only under `/data/hibyui/` via temp+rename; never the only copy (S39 wipes /data); logs size-capped in /tmp | state | verify-b #11 |
| S9 | Refuse unknown DAC family; treat all ES as ES9219; never assume CS43131 semantics | dac | RESEARCH.md §5, audio.md §11 |
| S10 | Every init script and the hook **exit 0**; keep S99; hook self-backgrounds | hook | verify-b #3 |
| S11 | Broken binary ⇒ hook falls back to stock + (dev) adbd; single most dangerous failure | hook | verify-b §4/#9 |
| S12 | Signal handlers set only a `volatile sig_atomic_t` quit flag | all threads | verify-a #5 |
| S13 | Input emits intents only; never writes mixer / switches port | input | input design |
| S14 | Read raw 16-byte evdev records, never libc `struct input_event` | input | display.md §7 |

---

## 6. The five hard safety facts (verbatim shaping constraints)

1. ALSA volume 0 = LOUDEST; ES9219 port switch reloads the DAC table to volume 0 **unmuted** → stop, switch, set volume, never switch during playback (S1/S2).
2. FPGA clock table starts at 32 kHz; resample 8/11.025/16/22.05/24k (and 64k) in software (S7).
3. `GET_EMPTY_BUF(0x80044660)` = lowest free index (not alternating); `START_DMA(0x80044661)` ignores its arg; transfers latch on panel TE (gpio51); pair each GET with one START, block signals between, track damage per buffer index (S4). `0x80044620` is SET_SLEEP, **never call** (S5).
4. Never write mtd0/mtd3; updater has no signature check and WILL flash bootloader/splash/userfs if UPDATE.TXT lists them or a file named `recovery` runs as root — our `.upt` lists **kernel+rootfs only**; kernel written before rootfs md5 check; uImage < 4 MiB; keep S99 + every init script exit 0 (S6/S10).
5. A broken `/ui_data/player` = no UI and no adb; the hook MUST fall back to the stock player and start adbd (S11).

---

## 7. Build & deploy

**Toolchain (toolchain subsystem):** `zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static` (verified ELF flags 0x70001005; `+nomadd4` removes the XBurst fused-multiply-add hazard). Static musl. LVGL 9.2.2 vendored, heavy backends excluded (~544 KB label build). `-O2 -ffunction-sections -fdata-sections -Wl,--gc-sections -s`; `-fwrapv` on jpeg. **OPEN:** audit final link with `llvm-objdump` for stray `madd.s/madd.d` in prebuilt musl/compiler-rt; the o32 `eabihf` triple is verified only by readelf, never executed.

**Budgets (critic must-fix #5 — hard caps, enforced):**

RAM (~57 MB free). Caps the index/caches so the quantified consumers fit with margin:

| Consumer | Cap | Note |
|---|---|---|
| LVGL heap | 3 MB | `LV_MEM_SIZE` |
| Rotated shadow | 0.66 MB | 691200 B |
| LVGL draw buffer | ≤0.66 MB | partial/direct |
| Audio working set (mlocked) | ~4 MB | history + obuf + decode scratch |
| FFmpeg+dr+code RSS | ~6 MB | demand-paged |
| **Library index (RAM)** | **≤8 MB hard cap** | compact record; spill full DB to `/data`; at ~300 B/track ≈ 25k tracks resident, more paged from the on-disk DB |
| **Cover/thumbnail LRU** | **≤4 MB hard cap** | pre-scaled XRGB, bounded eviction |
| **Tiny-TTF glyph cache** | **≤1 MB hard cap** | visible page pre-rasterized off the audio path |

Total budgeted ≈ 27 MB, leaving headroom for FS cache and decode buffers. **Require an on-device RSS check at M3** (OPEN: real numbers). Any cache that cannot honor its cap must evict, never grow unbounded.

Rootfs UBIFS headroom ≈ 12.8 MiB compressed at `max_leb_cnt=480` (106 free LEBs). Static `hibyui` + fonts + pre-scaled assets must fit. `mkfs.ubifs -m 2048 -e 126976 -c 480 -x lzo` must **fail loudly** (not truncate) on overflow; track with `ls -l` the stripped binary + a UBIFS manifest diff before any flash. If assets overflow, shrink assets first; raising `max_leb_cnt` is deferred.

**Dev iteration loop (/tmp, RAM; critic must-fix #2):** the primary loop pushes `hibyui` to `/tmp` with the stock image intact and **never flashes**. The stock UI must be paused without letting `hiby_player` **exit**, because `hiby_player.sh` is `/usr/bin/hiby_player; sleep 1; reboot` (firmware.md; verify-b #10): killing the player reboots the unit and drops adb + the `/tmp` binary. **Unified fleet rule: SIGSTOP the `hiby_player` process (its wrapper stays blocked in `wait()` and never reaches `reboot`), run hibyui, then SIGCONT to restore** — identical to the TEST-HARNESS enter/exit sequence. `tools/deploy.sh` (run by the device worker) therefore:

```
# DESIGN ONLY - run by the device-owning worker, through a rex pane (see below). Never flashes.
make player                                         # zig cc static build
adb push app/build/hibyui /tmp/hibyui && adb shell chmod +x /tmp/hibyui
# backstop FIRST so the player can never be left frozen:
adb shell 'nohup sh -c "sleep 120; kill -CONT $(pidof hiby_player) 2>/dev/null" >/dev/null 2>&1 &'
adb shell 'kill -STOP $(pidof hiby_player)'          # pause stock UI; DO NOT kill it
adb shell 'setsid /tmp/hibyui >/tmp/hibyui.log 2>&1 </dev/null &'
# ... observe ...
adb shell 'kill -CONT $(pidof hiby_player)'          # restore stock UI, no reboot, no flash
```
Never `adb push` over a frozen prior run; ensure exactly one `hiby_player`. **OPEN:** confirm the live process tree (that `hiby_player` is the direct foreground child whose `wait()` stays blocked under SIGSTOP) before the first run; exact stock process names.

**rex directive resolution (lead):** the relayed user request "use the rex cli" has no code surface in this static, device-free design (no terminals to drive here). The coherent fleet reading — endorsed by the critic over the four subsystems that no-op'd it — is the **testharness** reading: the device-owning worker drives the M2/M3 adb push/launch/observe loop through a **Rex pane/tab** (e.g. `rex window new Device -- adb shell`, split a log pane, `rex capture` to read metrics). This is an execution-environment choice that does not alter any interface above. For this design step, rex is used to open/review the deliverables; it changes no design decision.

**Final install (updater subsystem, gated at M4→M5):** host-side `tools/build_upt.sh` consumes the user's own stock 2.2 `r3pro.upt` (sha256 pin 266ccc23…), ADD-ONLY installs `/usr/bin/hibyui` + `/ui_data/player` under fakeroot, repacks `-c 480 -x lzo`, emits an ISO with UPDATE.TXT listing **kernel (md5 unchanged) + rootfs (only its 32-hex md5 rewritten) ONLY**, and self-verifies three ways (ISO cmp, manifest diff, host `fwcheck` re-targeted to name=r3pro + date gate ≥2020-06-30). Never a file named `recovery` at ISO root; never bootloader/splash/userfs blocks. Rollback = unmodified stock 2.2 `r3pro.upt` on SD via Volume++Power (M4).

---

## 8. Ranked build order

Gated by RESEARCH.md §7 milestones; no persistent write before M0+M1 pass and the owner approves.

1. **M0 — identify & measure** (FIRST-CONTACT). DAC family, panel TE rate, backup hashes, second backup copy. Answers the #1 blocker (DAC) and the fps blocker.
2. **Toolchain + sim scaffold.** `app/` tree, `zig cc` static build, SDL sim at 360x480 on `emu/panel.h`. Validate orientation-agnostic UI logic off-device. (No device.)
3. **M1 — see recovery start** (no card). Gate for every persistent write.
4. **TEST-HARNESS fbtest → M2.** First `/tmp` binary: fb+touch+fps via the real ioctls and the SIGSTOP enter/exit. Sets the fps target and the 60/30 cutover; confirms display facts (S4/S5), `GET_EMPTY_BUF` index behavior, touch protocol.
5. **platform + dac + audio engine (minimal).** Safe-volume-before-open, port-switch sequence, 16/44.1 FLAC via dr_flac, blocking writei. Tested without headphones (S1/S2).
6. **display backend + LVGL + input** on device; virtualized list.
7. **M3 — small player from /tmp.** List scrolls at M2 target while 16/44.1 FLAC plays 60 min, no underruns; volume safe; on-device RSS check vs §7 caps.
8. **lib + state + ui screens**; cover cache + pre-scaler; read-along reader on `readalong_player.h`.
9. **M4 — prove stock restore** (flash unmodified stock). Then **M5 — /ui_data/player at boot**: test all five fallbacks + dev adbd.
10. **M6 daily-use**, **M7 reproducible builder**.

---

## 9. Consolidated OPEN items (need device measurement)

Display: real TE rate (M0); rotated-copy bandwidth idle vs 192k playback (M2); `GET_EMPTY_BUF` returns only {0,1} lowest-free (M2); stale-third fault & resend schedule (M2). Audio: which DAC (M0); userspace RT permitted + prio safety (M3); native-DSD format-53 path & DC/pop hazard; ES9219 port-switch audible effect/duration/pop (M3, no headphones); gapless MP3/AAC position accuracy for read-along. Input: touch controller/protocol/report-rate, true coord range, touch-not-flipped (M2); stock gesture map (docs/re, off-limits). Boot: S92 foreground/background + clean-exit semantics (rootfs inspection). Recovery: Volume+ actually flashes on this unit + mtd3 recoveryd date gate (M4). Toolchain: `madd4` in prebuilt objects; o32 triple runs on device (/tmp loop). Hook: adbd via K90adb vs direct + auth.
