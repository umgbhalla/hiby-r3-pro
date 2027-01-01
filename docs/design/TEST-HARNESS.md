# TEST-HARNESS.md — fbtest, the first on-device /tmp binary

Role: lead / design. Date: 2027-01-01. Status: **static spec only** — built and run by the device-owning worker at **M2** (RESEARCH.md §7), never by this design session. Cites `display.md`, `verify-a/-b`, `FIRST-CONTACT.md` step 5, and the testharness subsystem design.

**Purpose.** `fbtest` is the first program we run on the device. It takes over `/dev/fb0` through the **real** HiBy ioctls, renders test content from a rotated RAM shadow, reads touch, measures the true panel TE/refresh rate, achieved FPS and per-stage copy cost — then **guarantees restore**. It validates the display facts (ARCHITECTURE S4/S5), the orientation pipeline (ARCHITECTURE §3.1), the `GET_EMPTY_BUF` index behaviour, and the touch protocol/mapping, producing the numbers that set the M2 fps target (RESEARCH.md §7 frame-rate rule). It writes nothing to flash.

---

## 1. Core safety invariant (why the enter/exit sequence is what it is)

`hiby_player.sh` is `/usr/bin/hiby_player; sleep 1; reboot` (firmware.md; verify-b #10). The player is a foreground child, so the wrapper is blocked in `wait()`. **If the player EXITS, the wrapper runs `reboot`, which drops adb** (K90adb is not a boot script). Therefore:

- **SIGSTOP** the player — it freezes without delivering an exit, so the wrapper never reaches `reboot`. **SIGCONT** restores the exact stock UI, no reboot, no state write. Fully reversible even if `fbtest` dies.
- **Never kill** the player or its wrapper.

This is the same rule ARCHITECTURE §7 mandates for `deploy.sh`; fbtest and the player deploy share it.

---

## 2. Enter / run / exit sequence (exact)

**Enter:**
1. **Backstop guard FIRST** (detached, survives an fbtest hard-kill):
   ```
   nohup sh -c 'sleep 90; kill -CONT $(pidof hiby_player) 2>/dev/null' >/dev/null 2>&1 &
   ```
2. `pid=$(pidof hiby_player)`; assert exactly one. `kill -STOP "$pid"`.
3. Launch fbtest detached from the adb pty so an adb disconnect's SIGHUP cannot kill it mid-run and strand the player:
   ```
   setsid /tmp/fbtest --duration 30 >/tmp/fbtest.log 2>&1 </dev/null &
   ```

**Run:** fbtest opens `/dev/fb0`, validates geometry, mmaps, then loops: draw into shadow → `present()` (signal-blocked GET/START pair) → sample metrics, until `--duration` elapses.

**Exit (triple-guaranteed restore):**
- (a) in-binary signal handlers (INT/TERM/HUP/SEGV/BUS/ABRT/ALRM) + `atexit` run `restore()`;
- (b) a self-imposed wall-clock `--duration` after which it auto-restores;
- (c) the detached companion guard SIGCONTs the player unconditionally at +90 s.

`restore()` = leave the LCD **unblanked** (never SET_SLEEP), `munmap`/close fb, `kill -CONT "$pid"`. SIGKILL/SIGSTOP of fbtest itself cannot be caught; in that window the player stays **frozen (screen static, NOT asleep, adb alive)** and the guard (or a manual `kill -CONT $(pidof hiby_player)`) recovers it. The device can never be left asleep or adb-dead.

**Forbidden in fbtest:** ioctl `0x80044620` (SET_SLEEP) and `0x80044630` (kernel busy-wait-idle); any reboot; `FBIOBLANK` POWERDOWN without a matching UNBLANK on every exit path; any write to flash; reading back from the fb mmap.

---

## 3. fb takeover — the real driver contract

Validate geometry before use (FBIOGET_VSCREENINFO/FSCREENINFO), assert and abort+restore on mismatch:

| Field | Expected |
|---|---|
| xres, yres | 360, 480 |
| bits_per_pixel | 32 (XRGB8888) |
| line_length (stride) | 1440 |
| smem_len | 1384448 |
| buffer N base | N × 692224 (buf0 @0, buf1 @692224 — NOT 691200; verify-a #5) |
| full frame | 691200 bytes |

`mmap(NULL, smem_len, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)`. The mapping is write-accelerated/uncached-like: **write the shadow→fb sequentially, NEVER read back from fbbase[i]** (a read corrupts both data and timing).

Present (one GET per START, signals blocked between, matching ARCHITECTURE §3.1):
```
sigset_t old; sigprocmask(SIG_BLOCK, &block_restore_set, &old);
int idx = 0; ioctl(fd, 0x80044660 /*GET_EMPTY_BUF*/, &idx);   /* lowest free index, blocks ~2ms */
for (y = dmg.y1; y <= dmg.y2; y++)
    memcpy(fbbase[idx] + y*1440 + dmg.x1*4, shadow + y*1440 + dmg.x1*4, (dmg.x2-dmg.x1+1)*4);
int zero = 0; ioctl(fd, 0x80044661 /*START_DMA*/, &zero);     /* arg ignored; latches on next TE */
sigprocmask(SIG_SETMASK, &old, NULL);
```
The window between GET and START is allocation/callback/longjmp-free. Guard the blocking GET with `alarm()`/EINTR (SA_RESTART off) so a pre-leaked buffer cannot hang it forever — on timeout, abort and restore. The shadow holds content in **fb orientation** (180° baked in): shadow index for logical `(x,y)` is `(SH-1-y)*stride/4 + (SW-1-x)`.

---

## 4. Test content (drawn from the shadow)

1. **Moving pattern** — a box sweeping the full frame (partial-update FPS; exercises small damage rects).
2. **Scrolling virtualised list** — a recycled-row list scrolled continuously (the list-scroll budget that decides widget feasibility; display.md list-vs-roller 1–4 fps vs 57 fps).
3. **Tear bar** — a high-contrast horizontal bar moving top↔bottom (visual tearing check against TE latching).
4. **Test card** — static grid + colour ramps + corner markers (orientation, colour order, RGB565 banding, stale-region check).
5. **Touch mark** — a dot at the raw touch coordinate, to measure the true touch↔display mapping (confirm touch is NOT flipped vs the 180° panel; display.md §6/§69).

Each mode renders for a fixed slice of `--duration`; metrics are tagged per mode.

---

## 5. Input

Open `/dev/input/event*` `O_RDONLY|O_NONBLOCK|O_CLOEXEC`, match by `EVIOCGNAME` (touch: GT9XX-TS/goodix/gslx680/ft6x06; keys: adc_key, gpio-keys), capability fallback on `EVIOCGBIT`. Parse **raw 16-byte records** `{int32 sec,usec; u16 type,code; int32 value}` — never libc `struct input_event` (musl 64-bit time mismatch). Touch: `BTN_TOUCH` + `ABS_MT_POSITION_X/Y` (accept `ABS_X/ABS_Y`), single contact, coords 0..359 / 0..479. Record per-event timestamps to derive the touch report rate.

---

## 6. Metrics → /tmp/fbtest.json (also echoed to the log)

| Key | How measured | Feeds |
|---|---|---|
| `te_still_hz` | Δ of the `lcd vsync` line in `/proc/interrupts` over 10 s on a **still** screen, ÷ Δ CLOCK_MONOTONIC | is TE free-running when idle? (OPEN) |
| `te_active_hz` | same, while animating | **the panel refresh rate** → M2 fps target (RESEARCH.md §7) |
| `fps_partial` | presented frames/s, moving-box mode | 60-everywhere vs 60-partial decision |
| `fps_fullscreen` | presented frames/s, full-frame redraw | the 30 fps cutover for transitions |
| `copy_full_ms`, `copy_partial_ms` | CLOCK_MONOTONIC around the shadow→fb memcpy, full vs damage-rect | the ~6 ms full-copy cutover (RESEARCH.md §7); idle vs — see below |
| `copy_ms_under_load` | copy cost while the guard is... (OPEN: fbtest alone cannot play audio; note it) | bandwidth contention estimate |
| `get_jitter_ms`, `missed` | inter-GET interval distribution, skipped periods | frame pacing |
| `get_index_hist` | histogram of indices returned by GET_EMPTY_BUF, idle vs under load | confirms {0,1} lowest-free → per-index damage scheme (OPEN) |
| `touch_rate_hz`, `touch_range` | event timestamps + min/max coords | inertia/scroll tuning, coord range (OPEN) |
| `touch_mark_offset` | rendered mark vs reported touch | confirms touch-not-flipped mapping (OPEN) |
| `stale_region` | visual note + optional resend (80/300/900 ms) A/B | does display.md §67 fault recur? resend schedule (OPEN) |
| `list_scroll_ms`, `transition_ms` | per-frame time in modes 2/4 | widget feasibility |

Report `fps_*` both with and without the resend so numbers are not silently inflated/deflated.

---

## 7. Build & launch

Build with the project toolchain (ARCHITECTURE §7): `zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static`, stripped single file. Audit the link with `llvm-objdump -d` for `madd.s/madd.d` (OPEN). Deploy (device worker, **through a rex pane per the user directive** — e.g. `rex window new Device -c ~ -- adb shell`, a split log pane, `rex capture` to read `/tmp/fbtest.json`):
```
adb push fbtest /tmp/fbtest && adb shell chmod +x /tmp/fbtest
# guard FIRST, then stop player, then run (see §2)
```

---

## 8. OPEN questions this harness exists to answer (need the device)

- Real panel TE rate, still and active (is TE free-running when idle, or only during an active DMA?).
- TE-to-end-of-frame transfer time and the DSI lane rate (the 8.2 ms figure is inferred from the first-gen R3; verify-a #13).
- RAM→fb memcpy bandwidth, full vs partial; cost during audio+DSP (fbtest alone cannot play — flag the gap; the M3 player measures the loaded case).
- Does `GET_EMPTY_BUF` return only {0,1}, lowest-free, under load and idle?
- Does the stale-third-of-frame fault recur with the real GET/START path, and which resend schedule clears it?
- Touch controller/protocol (type A vs B), SYN_REPORT cadence, report rate, true coord range, and the exact touch↔display mapping (touch not flipped).
- Confirm before the first run: `hiby_player` is the direct foreground child of the wrapper, its `wait()` stays blocked under SIGSTOP, a stopped player's held fb buffer does not deadlock our GET, and exactly one `hiby_player` exists.
