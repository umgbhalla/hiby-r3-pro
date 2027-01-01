# halo-input — item 3: evdev touch + keys for the HiBy R3 Pro port

Owner: `halo-input`. Files owned and written: `app/halo/port/halo_input.h`,
`app/halo/port/halo_input.cpp`, `app/halo/port/reports/halo-input.md`.
Static/host only: no device, adb, emulator, flashing or on-device run.

Evidence base: `docs/re/k13-touch.md` (GT9XX/GT911, gslx680, ft6x06),
`docs/re/k14-keys.md` (adc_key + gpio-keys), `docs/halo-port/PORT-SPEC.md` §3.4/§3.5,
`docs/design/RENDERING-PRINCIPLES.md` §7/§9, `docs/design/UI-DESIGN-PRINCIPLES.md`,
`docs/halo-port/ASSIGNMENT-3.md` addendum (16-byte evdev record, research docs override
PORT-SPEC), and `app/halo/vendor/Halo/src/{Halo.h,halo_ui.cpp}`.

---

## 1. What landed

`halo_input.h` / `halo_input.cpp` implement the HiBy input half of the Halo port:

- **Touch**: discover `/dev/input/eventN` by `EVIOCGUNIQ == "main_ts"` (fallback: name
  containing `GT9`/`gt9`/`Goodix`/`TS`/`_ts`, logged); parse 16-byte evdev records with
  single-contact `BTN_TOUCH` + `ABS_MT_POSITION_X/Y` + `SYN_MT_REPORT` + `SYN_REPORT`,
  plus the gslx680/ft6x06 `ABS_X/ABS_Y/ABS_PRESSURE` single-touch form; drop frames with
  `>= 2` contacts (like the GT911 kernel driver, including their release); raw coordinates
  are upright on the device (measured; `docs/design/MEASURED-DISPLAY.md` "Touch direction"):
  default `HIBY_TOUCH_FLIP` is **0** and raw→logical passes through with clamping only,
  `logical = clamp(rawx, 0, 359)`, `clamp(rawy, 0, 479)`; only the pixels are rotated 180°
  on the way to the framebuffer. The optional `359-x`/`479-y` flip is opt-in legacy/debug
  only; 8-entry newest-first ring served through the Halo ABI `halo_touch_samples()`.
- **Keys**: `adc_key` PlayPause 164, Next 163, VolUp 115, VolDown 114 (accepted
  immediately, kernel already debounces 4×10 ms and emits edges only); `gpio-keys`
  Previous 165 (also Halo BOOT) and Power 116 (wakeup) with our own 20 ms stable filter
  (kernel `debounce_interval=0`); evdev autorepeat `value==2` ignored; every press and
  release handled.
  - Previous → Halo BOOT: `halo_boot_click()` on press, `halo_boot_long()` at
    `HALO_BOOT_LONG_MS` (1000 ms) while held; also visible as media bit `PREV`.
  - Power → Halo PWR: `halo_pwr_event()` returns `HALO_PWR_CLICK` on release or
    `HALO_PWR_LONG` once while held at 1.5 s; also visible as media bit `POWER`.
  - Media bitmask via `halo_hiby_key_take()` (one-shot pressed edges, clears) and
    `halo_hiby_keys_down()` (held level).
- **Lifecycle**: `halo_input_init(enable_touch)` discovers/opens devices on Linux, sets
  each fd's evdev clock to `CLOCK_MONOTONIC` with `EVIOCSCLOCKID`, and starts the
  background poll thread (only when a device was opened; non-Linux host = injection-only,
  returns 0). `halo_input_shutdown()` stops the thread, closes fds and resets state.
  `halo_input_poll(timeout_ms)` is the one poll iteration (used by the thread; tests may
  call it with 0). `halo_input_frame_tick(now_us)` is called by halo-core before
  `hf_finger_t`/update(): stationary repeats, key hold/debounce timers, stale watchdog.
- **Sleep/wake hooks**: `halo_input_set_asleep(bool)` / `halo_input_take_wake()` (C ABI,
  as agreed with halo-system's weak defaults). While asleep, only NEW events latch:
  new touch down → `HALO_WAKE_TOUCH`; Previous/BOOT press → `HALO_WAKE_BOOT` with that
  press's click/long/`PREV` edge suppressed until release; Power press → `HALO_WAKE_PWR`
  (its click/long still delivered). `set_asleep(true)` on transition clears stale flags.
- **Synthetic injection hooks** (host tests and `boot`/`pwr` commands):
  `halo_input_inject_event`, `halo_input_inject_raw` (16-byte record buffer),
  `halo_input_inject_touch` (GT9XX-style raw frame), `halo_input_inject_touch_st`
  (ft6x06-style), `halo_input_inject_touch_logical`, `halo_input_inject_key`,
  `halo_input_inject_boot`, `halo_input_inject_pwr`; fake clock
  `halo_input_set_now_us` / `halo_input_advance_us` / `halo_input_clear_now`;
  config `halo_input_set_touch_flip`, `halo_input_set_stale_timeout_us`,
  `halo_input_set_gpio_debounce_us`; diagnostics `halo_input_info`, `halo_input_stats`.

**Symbols defined in `halo_input.cpp` (do not define elsewhere):**
`halo_touch_samples`, `halo_boot_click`, `halo_boot_long`, `halo_pwr_event`,
`halo_hiby_key_take`, `halo_hiby_keys_down` (the last two with C linkage, matching the
proposal header and `halo_music_ui.h` bits). halo-core confirmed it will not define them;
halo-system verified the C-ABI link with its weak defaults. The music UI should use the
bits in `halo_input.h` / its own `HALO_MUSIC_KEY_*` (identical values); do not include the
proposal `halo_hiby_keys.h` together with `halo_input.h` in one TU (same enumerators).

---

## 2. Touch ring semantics (the part that must not lose taps)

```text
evdev record (16 B) -> parser state (btn_down, tid_down, rawx/rawy, mt_reports)
   SYN_REPORT: multi? drop frame (>=2 contacts)
               active && have_xy -> map (default upright pass-through; opt-in flip 359-x,479-y) -> ring push (newest first, max 8)
               !active && down   -> lift: down=false, freeze ring (lift_pending)
halo_touch_samples() (once per frame from halo_ui finger_now):
   lift_pending && !served -> return frozen ring once   (frame sees pressed)
   lift_pending &&  served -> clear ring, return 0      (next frame sees released/tap)
   down                    -> return ring newest first
   else                    -> 0
```

- **A tap is never collapsed inside one frame.** If down and up both arrive between two
  `halo_touch_samples()` calls, the frozen ring is served for one frame (press visible,
  `halo_finger.pressed`), and the following call returns 0 (`released` → `tap`). A new
  down arriving before the frozen ring is served replaces the old gesture (the newer tap
  wins; two taps cannot both be shown in one frame).
- **Timestamp ordering**: strictly increasing `t_us`; duplicates at the same position
  closer than 5 ms replace the newest sample instead of adding one; an out-of-order
  timestamp is clamped to newest+1 (velocity math never divides by zero).
- **Stationary repeats** (web parity): while down, once the newest sample is >50 ms old,
  up to 3 repeats stamped +10 ms are pushed per tick; velocity decays to 0 and
  `hold_track` sees `still`. No repeats after lift.
- **Stale-touch timeout**: implemented (`halo_input_set_stale_timeout_us`, counted in
  stats, covered by host test) but **default OFF** (`HALO_INPUT_STALE_TIMEOUT_DEFAULT_US
  = 0`), per `RENDERING-PRINCIPLES.md` §7: GT911 may report only on change, so a 150 ms
  stuck-finger timeout would lift a still finger and break long press. The kernel also
  drops frames with ≥2 contacts including the release (k13), so enable it (`150000`) only
  after a device measurement shows a still finger keeps reporting; the macro lets a
  build turn it on without editing the file.
- **Device event timestamps**: `EVIOCSCLOCKID(CLOCK_MONOTONIC)` on open. A record's
  `sec/usec` is used only when within ±5 s of our monotonic clock (same domain as
  `hf_finger_t`); otherwise read time is used (protects against a CLOCK_REALTIME stamp).
  Injected timestamps are used as given.
- **Measured touch direction / opt-in flip**: the owner confirmed on the device that raw
  GT9XX coordinates are already upright and only the pixels are rotated 180°
  (`docs/design/MEASURED-DISPLAY.md` "Touch direction"). Default `HIBY_TOUCH_FLIP=0`
  therefore passes raw 0..359 / 0..479 through unchanged (clamped to the screen); no
  `359-x` / `479-y` transform is applied in the default path. `halo_input_set_touch_flip(1)`
  (or `-DHIBY_TOUCH_FLIP=1`) enables the legacy/debug 180° flip
  `clamp(359-rawx, 0, 359)`, `clamp(479-rawy, 0, 479)`; it is off by default and not
  needed on device.
- **Multi-contact**: `SYN_MT_REPORT` counts contacts per frame; >1 drops the whole frame
  (same as `goodix_ts_work_func`, k13 §4.3). A later 0/1-contact frame recovers state.
- **ST variants**: `ABS_X/ABS_Y/ABS_PRESSURE` + `BTN_TOUCH` (no `SYN_MT_REPORT`) parsed
  by the same parser, so gslx680/ft6x06 units work if the Goodix probe loses the gate.

---

## 3. Keys matrix

| Linux keycode | evdev device | Halo / HiBy output | Timing |
|---|---|---|---|
| `KEY_PLAYPAUSE` 164 | `adc_key` | `HALO_HIBY_KEY_PLAYPAUSE` (1<<0) | immediate, kernel debounced; edge on press |
| `KEY_NEXTSONG` 163 | `adc_key` | `HALO_HIBY_KEY_NEXT` (1<<1) | immediate |
| `KEY_VOLUMEUP` 115 | `adc_key` | `HALO_HIBY_KEY_VOLUP` (1<<3) | immediate; input never writes volume/mixer |
| `KEY_VOLUMEDOWN` 114 | `adc_key` | `HALO_HIBY_KEY_VOLDOWN` (1<<4) | immediate |
| `KEY_PREVIOUSSONG` 165 | `gpio-keys` GPIO60 | `HALO_HIBY_KEY_PREV` (1<<2) + `PREV` media edge; `halo_boot_click()` on press; `halo_boot_long()` at 1000 ms held | own 20 ms stable filter (edge timing from raw contact time) |
| `KEY_POWER` 116 | `gpio-keys` GPIO63 (wakeup) | `HALO_HIBY_KEY_POWER` (1<<5) + `POWER` media edge; `halo_pwr_event()` CLICK on release / LONG while held 1.5 s | own 20 ms stable filter |

Every press and every release updates the held mask and pending flags; debounced
`gpio-keys` edges are committed once the raw state is stable for 20 ms, glitches shorter
than that are ignored. A long hold that exceeds its threshold with no timer tick in
between is still classified as LONG when the release is committed (never as a click).
Waking BOOT press: `PREV` media edge, click and long are all suppressed until release
(PORT-SPEC 3.5; note the ESP32 board port lets a waking BOOT become a long press, this
port follows the port spec). Waking PWR press still delivers click/long.

Input emits intents only: it never touches the mixer, backlight, framebuffer or Halo
core. The music UI consumes `halo_hiby_key_take()` in its update and decides actions.

---

## 4. Integration notes

- **halo-core** (already wired in `halo_hiby.cpp`): calls `halo_input_init(cfg.touch?1:0)`
  in backend init, `halo_input_frame_tick(now_us)` at frame start, `halo_input_stats()`
  for activity, `halo_input_inject_boot/pwr` for `boot`/`pwr` commands, `halo_input_now_us()`
  as the wall clock, `halo_input_shutdown()` on quit. `halo_input_init` returns `-1` on
  Linux if touch was requested and no touch device opened (PORT-SPEC 3.4 fallback
  behavior); on a host build it returns 0 (injection-only).
- **halo-system**: weak `extern "C"` defaults `void halo_input_set_asleep(int)` /
  `uint8_t halo_input_take_wake(void)` match the strong definitions here. System sets
  asleep when Halo slept or display OFF/STANDBY; input latches wakes only then; system
  consumes `take_wake()` every tick and calls `hu_swallow_touch()` for `HALO_WAKE_TOUCH`.
  For `HALO_WAKE_BOOT` the waking press is already suppressed inside input.
- **halo-music-ui**: use the `HALO_HIBY_KEY_*` bits from `halo_input.h` (same as
  `HALO_MUSIC_KEY_*`); PREV bit is not delivered for a waking press.
- **Constants**: `HALO_W 360`, `HALO_H 480` from the staged `board.h`; `HALO_BOOT_LONG_MS`,
  `HALO_PWR_CLICK/LONG`, `HALO_WAKE_*` from `Halo.h`.

---

## 5. Checks run (host + mips, no device)

All commands run from `/Users/zeus/hub/hiby-r3-pro`.

### 5.1 Full port compile + link (halo-build `build.sh`, staged vendor + patches + shim)

```sh
HIBY_BUILD_DIR=/private/var/folders/w4/_pd1qs2x6z96c1rzpc6y8gz80000gn/T/opencode/halo-input-test/build \
  ./app/halo/port/build.sh all
```

Output (tail):

```text
build.sh: compiled 11 sources for host
build.sh: linked .../build/host/halo_host
build.sh: compiled 11 sources for mips
build.sh: linked .../build/mips/hibyui
build rc=0
```

(Only pre-existing warning: `HALO_INLINE` macro redefined in `halo_draw.cpp`/`Halo.h`.)

### 5.2 Direct mips cross-compile of `halo_input.cpp`

```sh
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -std=gnu++17 -pthread \
  -Wall -Wextra -Wno-unused-parameter -Wno-unknown-pragmas -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -I app/halo/port -I <staged Halo src incl. ports/hiby_r3pro/board.h> \
  -I app/halo/proposal/halo-shim -c app/halo/port/halo_input.cpp -o halo_input_mips.o
```

Result: `rc=0`, no warnings; `file`: `ELF 32-bit LSB relocatable, MIPS, MIPS32 rel2 version 1 (SYSV)`.
Host compile of the same source (`c++ -std=gnu++17 -Wall -Wextra -DHALO_BOARD_HIBY ... -c`)
also `rc=0`, no warnings.

### 5.3 Host functional test (204 checks, raw-upright expectations)

A temporary harness (in the approved temp dir, not committed — only the three owned
files are in the repo) compiles `halo_input.cpp` against the vendored `Halo.h` with a
staged `HALO_BOARD_HIBY` board header and links a test main:

```sh
c++ -std=gnu++17 -Wall -Wextra -Wno-unused-parameter -Wno-unknown-pragmas \
  -I app/halo/port -I <temp hostinc> -I app/halo/vendor/shim -DHALO_BOARD_HIBY \
  -c app/halo/port/halo_input.cpp -o halo_input_host.o
c++ ... halo_input_test.cpp halo_input_host.o -o halo_input_test && ./halo_input_test
```

Output:

```text
halo_input host tests: 204 checks, 0 failures
```

Covered cases:

- raw-upright pass-through (default `HIBY_TOUCH_FLIP=0`), four corners, out-of-range
  clamp, opt-in legacy/debug flip `359-x`/`479-y` on and back off;
- tap whose down+up both land before the next frame: first call returns the down sample,
  next call returns 0 (never collapsed); move+up in one frame; ring cap 8 newest-first;
- pure move sequence timestamps strictly decreasing newest-first;
- multi-contact frame (two `SYN_MT_REPORT`) dropped and counted; single-contact ST
  (`ABS_X/ABS_Y/BTN_TOUCH`) path;
- stale-touch timeout: default off (finger still down after 10 s), opt-in 150 ms lifts
  and counts, new down works after timeout;
- stationary repeats at >50 ms, up to 3/tick, none after lift;
- duplicate identical sample within 5 ms merged/replaced, >5 ms added, out-of-order
  timestamp clamped;
- all four adc_key media keys press/release, one-shot edge, held mask, autorepeat 2
  ignored, two keys held at once;
- Power: 20 ms gpio debounce boundary, click on release, long at 1.5 s while held, no
  click after long, long classified on release even with no intermediate tick;
- Previous/BOOT: click on press after debounce, long at 1.0 s, glitch <20 ms ignored;
- wake: touch new-down wakes, continued finger does not, re-down wakes, arming clears;
  waking BOOT sets `HALO_WAKE_BOOT` and suppresses click/long/PREV edge until release;
  waking PWR sets `HALO_WAKE_PWR` and still delivers click;
- 16-byte `HaloInputEvent` static_assert + raw buffer injection path (MT frame, ST
  records with per-record sec/usec, adc key record, bad-length rejected);
- logical injection tap/up frozen-then-0, clamps; `inject_boot/pwr` command hooks;
  `halo_input_info` / `halo_input_stats` counters.

---

## 6. Device verification checklist (NOT run here; for claude/hosttest on device)

1. `getevent -lt` / our log on `/dev/input/eventN`: check `uniq main_ts`, device name
   `GT9XX-TS`, and that `EVIOCGUNIQ` selects the touch node (not `earpods_adc`).
2. Corner-tap orientation: **resolved on device** — raw coordinates are upright
   (top-left is small x,y), `HIBY_TOUCH_FLIP=0` passes them through, and only the pixels
   are rotated 180° (`docs/design/MEASURED-DISPLAY.md` "Touch direction"). Re-check after
   any input/display change that a top-left tap still hits top-left; the opt-in
   `halo_input_set_touch_flip(1)` is legacy/debug only and not used on device.
3. Long press / still finger: log `halo_touch_samples` report cadence and hold a finger
   still for 2 s; confirm the kernel still reports or that long-press works with stale
   timeout at default 0. Only then decide whether to enable
   `HALO_INPUT_STALE_TIMEOUT_DEFAULT_US=150000`.
4. Two-finger/palm touch: confirm frames are dropped as expected and that recovery works
   (or enable the stale timeout if a dropped release sticks).
5. Keys: PlayPause/Next/Vol±, Previous (BOOT click + 1 s long), Power (click, 1.5 s
   long), key bounce on GPIO60/63, and wake from display OFF via touch/Previous/Power.
6. Dragging: check 33 Hz touch feel with `hf_finger_t = now - 15000 us` in halo-core
   (RENDERING-PRINCIPLES §7); adjust lookback if needed.
7. Do not call `halt`/`reboot` tests without owner; nothing in this file touches fb
   ioctls, mixer, PMIC or sysfs.

---

## 7. Open items / notes

- **Stale timeout default**: intentionally 0 (see §2). This is the one place PORT-SPEC
  §3.4 (`150 ms watchdog`) was adjusted to follow the newer `RENDERING-PRINCIPLES.md`
  §7; it is a one-line macro or runtime call when the device says still-finger reports.
- **Waking BOOT long**: PORT-SPEC says suppress both click and long for the waking press;
  the ESP32 lcd4b port allows a waking hold to become a long press. Followed PORT-SPEC
  here; easy to change in `key_commit_locked` if the owner prefers board parity.
- **Frozen tap has no expiry**: if the frame loop stops calling `halo_touch_samples` for
  a long time after a lift, the frozen down sample stays available until the next call
  (ensures the tap is not lost). On device the loop always calls it each frame; display
  OFF wake is covered by `hu_swallow_touch` from halo-system.
- **No EVIOCGRAB**: the device is not grabbed, so other readers (`getevent`, stock
  player if still alive) also receive events; harmless for evdev broadcast and useful
  for diagnostics.
- **No hotplug/inotify**: not present in this kernel; discovery is at init only.
  Missing touch on device returns `-1` from `halo_input_init(1)` as halo-core expects.
- **Absolute paths**: `/dev/input/event0..31`; touch selection by `EVIOCGUNIQ` then name
  fallback; never by event number.
