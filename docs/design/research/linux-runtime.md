# Linux runtime for the Halo UI on the HiBy R3 Pro (X1000E, Linux 3.10.14, static musl)

Angle: linux-runtime. Date 2027-01-01. No device access, no builds run on device.

Labels: **[read]** = read in source or in this repo's RE reports; **[measured]** = measured by me on the host, or quoted from docs/design/MEASURED-DISPLAY.md (device, by a peer); **[infer]** = my reasoning, untested.

Local RE reports (docs/re/*.md) are static analysis by sibling agents. I did not re-disassemble them; I only re-checked symbol presence in the stock vmlinux with `nm`. Kernel source citations are vanilla v3.10; Ingenic's tree may differ.

## Sources and licences

| Source (commit) | Licence | Use |
|---|---|---|
| torvalds/linux v3.10 | GPL-2.0 | behaviour reference |
| musl (copy shipped in zig 0.17.1) | MIT | toolchain behaviour |
| MusicPlayerDaemon/MPD acbc58d6 | GPL-2.0 project; src/thread/Util.cxx is SPDX BSD-2-Clause | pattern; that file is reusable with notice |
| Rockbox/rockbox 27f5c967 | GPL-2.0+ | ideas only |
| koreader/koreader 0378a754, koreader-base 424e0a29 | AGPL-3.0 | ideas only |
| baskerville/plato 7da89f29 | AGPL-3.0 (LICENSE-AGPLv3) | ideas only |
| OnionUI/Onion 07505ea5 | GPL-3.0 | ideas only |
| shauninman/MinUI dbf89435 | no licence file | ideas only |

## Findings, strongest first

### 1. A leaked fb buffer hangs the UI unkillably; the alarm(2) guard cannot work
- GET_EMPTY_BUF loops `msleep(2)` while holding the driver mutex until a buffer is free, with no signal check [read: docs/re/k03-te-vsync.md:437-459, 544-547; docs/re/k01-lcdc.md:446]. msleep is `schedule_timeout_uninterruptible` [read: torvalds/linux kernel/timer.c:1661-1667, https://github.com/torvalds/linux/blob/v3.10/kernel/timer.c#L1661-L1667].
- So SIGALRM (and SIGKILL) are not delivered while it loops. The guards at app/player/port/disp.c:37, app/test/fbtest.c:59 and app/test/rdbg.c:104 never fire in the case they exist for [infer, follows from the two lines above].
- close/release does not free buffers; two leaks block the next GET forever [read: k03-te-vsync.md:544-547].
- START_DMA ignores its argument and acts on the driver-global `last_get` [read: k01-lcdc.md, START_DMA row and section 5.1]. So **one START_DMA at player start, before the first GET, should release a buffer leaked by a crashed predecessor** [infer, untested]. Side effect when nothing leaked: the last buffer is queued once more. After a double leak it frees only the most recent one, which is still enough to unblock GET.
- Adopt: render everything into cached memory first; GET, copy, START with nothing in between that can fault or allocate; START once at startup. The kernel reboot is the only other recovery.

### 2. Touch is limited to about 33 Hz by the stock driver, and Halo assumes about 100 Hz
- Goodix IRQ handler disables the IRQ and queues the read as delayed work of `msecs_to_jiffies(30)`; frames with 2+ contacts are dropped entirely [read: docs/re/k13-touch.md:107, 113, 128]. With HZ=100 that is 3 jiffies, roughly 20-30 ms delay before the read [infer]. Rate and latency are unmeasured.
- Halo interpolates between samples at `hf_finger_t` and extrapolates past the newest by at most 8 ms; its comment says reports arrive about 100 times a second [read: app/halo/vendor/Halo/src/halo_ui.cpp:182-191].
- At a ~30 ms report period and ~25 ms frame period, frames with no new sample will freeze the finger after 8 ms and then jump [infer]. Drag and fling will look uneven even with perfect rendering.
- Adopt in the HiBy port: set `hf_finger_t` far enough in the past to interpolate (about one report period), or raise the extrapolation cap to ~30 ms (vendor edit, owner's call). Estimate fling velocity over at least 60-90 ms.
- Also: call `EVIOCSCLOCKID CLOCK_MONOTONIC` (present since before 3.10: drivers/input/evdev.c:739-745, https://github.com/torvalds/linux/blob/v3.10/drivers/input/evdev.c#L739-L745) so `t_us` shares the frame clock. The stamp is taken at report time, so it is already late by the work delay. Synthesize a release on a timeout, because a second finger can leave a stuck touch (k13-touch.md, practical notes).
- [measured, host] With zig 0.17.1 `-target mipsel-linux-musleabihf`, `sizeof(time_t)=8` and `sizeof(struct input_event)=16`, which matches the 32-bit kernel ABI. Use `input_event_sec/usec`, not `ev.time`.

### 3. One blocking loop, and no frame timer while nothing moves
- Proposed loop: `epoll_wait` on evdev (touch, keys), a netlink uevent socket (power_supply, SD), an eventfd from the audio thread, signalfd, and one timerfd armed only while animating. Idle timeout = next real deadline (clock minute, screen-off). epoll, timerfd, signalfd and eventfd syscalls are in the stock kernel [measured, nm on stock vmlinux].
- **`inotify_init1` and `swapon` are `sys_ni_syscall` aliases in that vmlinux** [measured, nm: same address]. Library rescan must be driven by uevents or explicit triggers.
- Halo calls `update(dt)` every frame even when clean [read: docs/halo-port/render-model.md:18, 282-283]. The port needs an "is anything animating / when next" signal. Rule to start with: tick while the last update produced damage or a finger is down, plus a few grace frames; add a `halo_wake_at(ms)` for delayed effects (marquee start, toast expiry) [infer].
- Evidence: Plato blocks input in `poll(..., -1)` and uses 60 s / 299 s timer threads (baskerville/plato crates/core/src/input.rs:250, crates/plato/src/app.rs:62-64, https://github.com/baskerville/plato/blob/7da89f29/crates/core/src/input.rs#L250). KOReader waits in `select` with a computed timeout and timerfds (koreader-base input/input.c:448, input/timerfd-callbacks.h:127-142, https://github.com/koreader/koreader-base/blob/424e0a29/input/input.c#L448).
- Avoid: MinUI runs its loop every frame and calls `GFX_sync` when clean (workspace/all/minui/minui.c:1676), and polls every 200 ms in sleep (workspace/all/common/api.c:1678, https://github.com/shauninman/MinUI/blob/dbf89435/workspace/all/common/api.c#L1670-L1680). The existing player sleeps at most 30 ms forever (app/player/main.c).

### 4. The 40 fps ceiling may be partly msleep quantisation; test before treating it as the panel limit
- HZ=100 [read: k05-pcm-dma.md:142]. `msleep(2)` becomes `msecs_to_jiffies(2)+1 = 2` jiffies, so 10-20 ms per retry (timer.c:1663). Any GET that finds no free buffer pays that.
- MEASURED-DISPLAY reports ~40.6 fps with no copy and present latency ~25 ms [measured, peer]. A mix of 20 and 30 ms waits would produce that [infer]. The cause could equally be the panel transfer time.
- Test: histogram GET duration and the START-to-EOF interval (vsync IRQ count). Clusters at multiples of 10 ms mean quantisation; the fix is then to call GET only after the predicted EOF (absolute timerfd).
- User-space timers are a different path: epoll timeouts use hrtimers (fs/eventpoll.c:1605), and `tick_init_highres`/`tick_sched_timer` exist while no `tick_nohz_*` symbol does [measured, nm]. So high-resolution timers are probably active and the tick is probably not stopped when idle [infer; confirm with /proc/timer_list]. "Zero wakeups" can only mean zero user-space wakeups here.

### 5. Audio: own SCHED_FIFO thread, and set it with pthread_setschedparam
- **musl's `sched_setscheduler()` always returns ENOSYS** (musl src/sched/sched_setscheduler.c, https://git.musl-libc.org/cgit/musl/tree/src/sched/sched_setscheduler.c) [read]. `pthread_setschedparam` does issue the syscall (src/thread/pthread_setschedparam.c:10). A static musl player that uses the former silently gets no RT priority.
- MPD: output thread uses SCHED_FIFO priority 40 with SCHED_RESET_ON_FORK by raw syscall, continues if refused, and sets 100 us timer slack (MusicPlayerDaemon/MPD src/thread/Util.cxx:41,74-86; src/output/Thread.cxx:471-478, https://github.com/MusicPlayerDaemon/MPD/blob/acbc58d6/src/thread/Util.cxx#L74-L90).
- The kernel is PREEMPT [read: third_party/hw/rockbox/boot_log.txt:72, Saber 2022 log], so a FIFO thread can preempt the UI's slow fb memcpy. Default RT throttle is 950 ms per 1 s (kernel/sched/core.c:289,297), which leaves 5% if the audio thread spins.
- Adopt: decode+write thread FIFO; UI stays SCHED_OTHER; lock-free SPSC command/status queues plus eventfd; no shared mutex with UI (3.10 priority inversion); mlock only the audio thread's stack, ring and code if faults are seen.
- Avoid: Rockbox drives ALSA from a SIGIO async handler with `pthread_mutex_trylock` and an alternate signal stack (firmware/target/hosted/pcm-alsa.c:384-395, 560-574, https://github.com/Rockbox/rockbox/blob/27f5c967/firmware/target/hosted/pcm-alsa.c#L384). A thread blocked in poll/writei is simpler.

### 6. Supervisor with a crash counter, falling back to the stock player
- S92 runs `/ui_data/player` once, in the background, with no respawn and no fallback [read: docs/re/b48-init.md section 3]. A crash leaves a dead screen. S99 still clears the boot mark, so it does not by itself cause the updater loop (same section).
- KOReader's launcher loops while the exit code is non-zero, counts crashes less than 20 s apart and gives up at 5 (koreader/koreader platform/kobo/koreader.sh:423-509, https://github.com/koreader/koreader/blob/0378a754/platform/kobo/koreader.sh#L423-L510). MinUI respawns its UI in a `while` loop (skeleton/SYSTEM/miyoomini/paks/MinUI.pak/launch.sh:126).
- Adopt: `/ui_data/player` is a small supervisor; restart on abnormal exit; on N quick failures `exec /usr/bin/hiby_player.sh`. Keep the last log in /tmp (tmpfs), write to NAND only on crash. Persist resume position with write-to-temp + rename. Set audio volume on start, not from leftovers.

### 7. The kernel watchdog does not watch user space
- There is no /dev/watchdog. Writing `on` to /proc/jz/reset/wdt_control starts a kernel thread (SCHED_RR 99) that feeds the WDT itself; timeout defaults to 4 s, `wdt_time` accepts 1000-30000 ms [read: docs/re/k22-watchdog-reset.md:21, 123-137].
- So it only catches kernel-level stalls. A hung player needs a supervisor heartbeat (pipe from the player, kill after N seconds). A player stuck in GET (finding 1) cannot be killed, so the supervisor's only option there is `reboot` [infer].

### 8. No cpufreq: power is wakeups, backlight and suspend; suspend needs a device test
- No cpufreq driver; the CPU clock is fixed [read: docs/re/k20-clocks.md:199, 611]. Do not port MinUI-style governor/overclock code.
- Stock suspends with `echo mem > /sys/power/state` (docs/re/p43-power.md:21); the Power key is the gpio-keys wake source (docs/re/k14-keys.md).
- **RE suggests the FPGA, which clocks audio, is not re-enabled after resume** [read: docs/re/k06-hbc3000.md:206-207, marked inferred there]. Treat suspend as unsafe until tested; if it is real, cycle the output after resume.
- Policy [infer]: screen off = backlight 0, stop presenting, disarm the frame timer (no SET_SLEEP, per the project rule). Suspend only when paused, not charging, after a long idle.
- KOReader disables the `wakeup_count` handshake as broken on some old kernels (frontend/device/kobo/device.lua:1538-1564, https://github.com/koreader/koreader/blob/0378a754/frontend/device/kobo/device.lua#L1538). Onion fakes sleep by SIGSTOPping processes and blocking in `poll` on the key fd (src/keymon/keymon.c:136, 286); do not SIGSTOP anything that holds an fb buffer.

### 9. Memory: 64 MB, no swap; keep assets file-backed
- About 57212 kB available to Linux at boot [read: third_party/hw/rockbox/boot_log.txt:95; another firmware on the same SoC]. Free memory with our player is unmeasured.
- No swap (finding 3). Anonymous memory cannot be evicted; clean file pages can [infer, standard kernel behaviour].
- Computed sizes: one full RGB565 shadow 345,600 B; XRGB8888 shadow (current disp.c) 691,200 B; a Halo band is 360x16x2 = 11,520 B.
- Adopt: fonts and icons as pre-rasterised `const` data in the binary or `MAP_PRIVATE` read-only mmap (demand-paged, shareable, droppable); fixed-size caches for cover art and the library index; no per-frame allocation; set the supervisor's `oom_score_adj` low. Measure VmRSS on device before fixing budgets.

### 10. Boot: draw first, load later
- In the Saber 2022 log, init memory is freed at 3.89 s, the data volume mounts at 4.65 s and S99 runs at 6.26 s [read: boot_log.txt:451, 468, 495; different init set from stock 2.2, b48-init.md section 1.1]. Our unit is unmeasured. U-Boot already shows a logo.
- The player starts at S92, late in rcS. Present the first screen before scanning SD or opening the library; do both after the first START_DMA [infer]. Moving the start earlier means editing init scripts, which is not worth the risk now.

## Input-to-photon budget (composition only, unmeasured)
touch scan -> driver delayed work (~20-30 ms, finding 2) -> wake, update, draw to cached memory (unmeasured) -> GET wait (0 to tens of ms, finding 4) -> fb copy (negligible for small damage, ~86 ms full screen [measured, peer]) -> panel transfer (up to ~25 ms [measured, peer]).
Order in the loop: wake, drain all input, update, draw off-screen, then GET/copy/START. Keep one frame in flight. Do not claim a total until it is filmed with a high-speed camera.

## Adopt (short)
Startup START_DMA; shadow-render then short GET/START; epoll loop with conditional timerfd; monotonic evdev stamps; touch-rate-aware finger time; FIFO audio via pthread_setschedparam with a large ALSA buffer (period >= 4 KiB, periods <= 127, buffer <= 2 MiB: docs/re/k05-pcm-dma.md:16-17); supervisor with crash counter and stock fallback.

## Avoid
alarm() as an ioctl guard; `sched_setscheduler()` under musl; inotify or swap assumptions; fixed-rate polling loops; SIGIO audio; cpufreq code; suspend while playing or before the FPGA resume is tested.

## Open questions (all need the device)
1. Does START_DMA at startup recover a deliberately leaked buffer? (Test with one leak only, and have a reboot path.)
2. GET duration histogram: is 40 fps the panel or msleep?
3. Real touch report interval and latency.
4. Is `.hres_active` 1 in /proc/timer_list? Idle interrupt rate in /proc/interrupts.
5. Does audio work after `echo mem` and resume?
6. VmRSS and MemAvailable with stock player vs ours; underruns with a full-screen redraw loop at various ALSA buffer sizes.
7. Does /etc/sysctl.conf or anything at runtime change sched_rt_runtime_us? (The 2.2 sysctl.conf I read sets only vm.* values.)
