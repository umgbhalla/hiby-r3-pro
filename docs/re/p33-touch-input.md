# p33-touch-input — hiby_player touch / input handling (static RE)

Role: `p33-touch-input`, HiBy R3 Pro stock firmware 2.2 static-RE swarm. Date: 2027-01-01.
Static analysis only; no device, adb, USB or hardware was touched.

Input inspected:

- `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`
  (ELF32 LSB MIPS32r2 o32, PIE, stripped, glibc 2.16, 7,236,200 bytes,
  sha256 `d468ed2c281538469a6b28d33dcf545b7b79ec84dda906d462364814f8a5eb74`).
- Read-only cross-check of kernel strings/disassembly in the reconstructed kernel ELF
  `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`
  (`earpods_adc_probe` etc.) where noted; the kernel drivers themselves belong to the k* roles.

Tools: manual MIPS disassembly with capstone 5 (`python3 -I`), raw-word xref scans, and a
private Ghidra 12.2 import under my scratchpad only (no shared `re/ghidra-proj`). No file outside
`docs/re/p33-touch-input.md` and my scratchpad was modified.

**Address convention:** all addresses below are the un-relocated link-time VAs in the ELF as
loaded by Ghidra/readelf (`.text` 0x41bce0, `.rodata` 0x92a400, PIE base 0x400000 in the load
view). Strings quoted with their VA (file offset + 0x400000 for the first PT_LOAD).

---

## 0. Short answer

- **Touch is read by `hgl_ts` inside hiby_player**, not by the generic LG input module:
  it identifies the panel by evdev **`EVIOCGUNIQ` == `"main_ts"`** (not by device name), opens
  `/dev/input/eventN` O_RDONLY, polls it with a 32 ms `timerfd` (poll timeout 33 ms), reads
  16-byte `input_event`s, handles **EV_ABS ABS_X/ABS_Y and ABS_MT_POSITION_X/Y,
  EV_KEY BTN_TOUCH (330), EV_SYN SYN_REPORT**, flips coordinates as **`x' = 360 - x`,
  `y' = 480 - y`**, and emits a small 5-word event struct with types
  **1 = 32 ms tick, 2 = touch active (SYN_REPORT with coordinates), 3 = touch release
  (BTN_TOUCH=0)**.
- **Keys (adc_key, gpio-keys, earpods_adc, anything EV_KEY/EV_REL) are handled by the
  `lg_event_x1000` module** ("lg_event_source", category 3, object size 0x3b0). It scans
  `/dev/input/event*` once at startup and re-scans only on hotplug, by `EVIOCGNAME`, skips
  `ft6x06_ts`, and maps device names to three handlers:
  `sa-ring-keys`, `gpio-keys`, `adc_key` (default for any unrecognised name).
  Each handler translates Linux key codes through a per-device table into a **32-bit
  key bitmask**; the module returns `{type=1, keymask}` to the LG input thread, which turns
  it into press/release/repeat/long-press messages on the root activity's 20-byte message queue.
- **Gestures/tap/long-press/drag/fling are synthesised in a shared layer**
  (`0x8b43a0` wrapper + `0x8b4b60` recogniser): raw types 1/2/3 → UI event types
  **4=down, 5=up, 6=move, 7=tap(click), 8=long-press (400 ms), 9=drag delta, 10=fling/drag-end
  with velocity floats**; then dispatched through the LG view tree with hit-testing and
  child-coordinate translation.
- **Hotplug**: kernel uevent subsystem `input` (callback `0x701320`) posts
  `INPUT:ADD:/dev/input/eventN` / `INPUT:REMOVE:...` text over `/var/run/sys_client`; the
  LG message thread queues add/remove into the event module, which opens newer devices with
  the adc_key handler and drops removed ones (10 idle polls ≈ 250 ms later).
- **Earpods**: the kernel `earpods-adc` input device advertises EV_KEY
  163/165/164/208/168 (+114/115 conditionally), so hiby_player picks it up through the
  generic unmatched-name path with the **adc_key handler**. Separately the player writes
  `on`/`off` to `.../earpods_adc_sw` sysfs ("line control") and reads
  `/sys/class/switch/headset/state` for the FM-radio headset dialog.

---

## 1. HGL touch driver (`hgl_ts`)

All four hgl_ts functions are in the .text block 0x473a40–0x474144. Logs use prefix
`(hgl_ts: ...)`. Related strings: 0x938338 `"main_ts"`, 0x938340 `"(hgl_ts: D) Got Name %s"`,
0x93835c `"(hgl_ts: I) Found %s(%s)"`, 0x938378 `"(hgl_ts: I) Capture the time changes, elapses %ld msec"`,
0x9383b0 `"(hgl_ts: E) Poll error!"`, 0x9383cc `"(hgl_ts: E) event0 init fail"`,
0x9383ec `"(hgl_ts: E) event1 init fail"`, 0x93840c `"(hgl_ts: I) ts is ready"`.

### 1.1 Touch device discovery — `0x473a40` `hgl_ts_find(a0 = name_or_NULL)`

**Observed, high confidence.**

- `opendir("/dev/input")` (string 0x9356b4), `readdir64`; accepts only entries matching
  prefix `"event"` (inlined compare against 0x9356c0; names shorter than 5 mostly rejected;
  `strncmp(name+0x13,"event",5)` / `strcmp` paths).
- Builds `"/dev/input/"+d_name` (0x9356c8), `openat64(dirfd, name, 0)` (O_RDONLY), then
  `ioctl(fd, 0x40044520, &evbits)` — on MIPS `_IOC(dir=2<<29, size=4)` this is
  **EVIOCGBIT(0, 4)** (linux/mips `_IOC_SIZEBITS=13`, `_IOC_DIRSHIFT=29`; `0x40044520` =
  read('E',0x20,4)). Its result is only checked for `<0`.
- If `a0 != 0`: `ioctl(fd, 0x41004506, buf)` = **EVIOCGNAME(256)**, prints
  `Got Name %s`, `strcmp(name, buf)`; on match prints `Found %s(%s)` (fd, device name,
  `eventN`) and returns fd.
- If `a0 == 0` (the only way callers use it): `ioctl(fd, 0x41004508, buf)` = **EVIOCGUNIQ(16)**
  (nr 0x08), compares buf with `"main_ts"` (0x938338); match → returns fd.
- No match → -1 (`0x473c6c`), caller logs `event0 init fail`.
- **Cross-check (k13-touch, observed there):** all three built-in touch drivers
  (GT9XX name `"GT9XX-TS"`, gslx680 name `"gslX680_ts"`, ft6x06 name `"ft6x06_ts"`) set
  `uniq = "main_ts"` (kernel string 0x806696f8; also seen at 0x65981c in the reconstructed
  ELF near `"GT9XX-TS"` 0x659824). So the uniq match is driver-agnostic and matches the
  `EVIOCGUNIQ(16)` call exactly. The `a0!=0` branch is dead in the stock callers (both
  call sites pass 0).

### 1.2 Init — `0x474060` `hgl_ts_init(void)`

**Observed, high confidence.**

```
if (g_ts_ready [0xb92968] != 0) return 0
fd = hgl_ts_find(0)                  ; 0x473a40 with a0 left 0 by both callers
if (fd < 0) { printf("(hgl_ts: E) event0 init fail"); return -1 }
g_ts_fd = fd                         ; 0xb92960
tfd = timerfd_create(CLOCK_REALTIME=0, 0)
if (tfd < 0) { printf("(hgl_ts: E) event1 init fail"); return -2 }
g_ts_timerfd = tfd                   ; 0xb92964
timerfd_settime(tfd, 0, {it_value = 0x1e84800 ns = 32 ms,
                         it_interval = 0x1e84800 ns = 32 ms}, 0)
g_ts_ready = 1                       ; 0xb92968
printf("(hgl_ts: I) ts is ready")
return 0
```

- `0x1e84800` ns = 32,000,000 ns = 32 ms exactly (constructed `lui 0x1e8; addiu 0x4800`).
- Callers: `0x476f0c` and `0x4772e8`, both inside the main-scene/first-screen setup
  function(s) (they pass `move a0,zero`), immediately after fb init (`0x474680`), scene
  setup (`0x8b0780 "main_scene"`, `0x8b08e0`, `0x8b0960 "render_all"`), and before
  `0x441080`, `0x468840`, `0x457160`, `0x456f00`. Error string `"event init fail"` at
  0x938a84 is logged if init fails (the app continues without touch).
- **Observed:** `0x474060` does not clear `a0`, but preceding code at 0x476f0c passes
  `move a0,zero` (and 0x4772e8 same); the `a0` argument is the optional name. So uniq
  matching is used.

### 1.3 Poll — `0x473da0` `hgl_ts_poll(out5)` returns 0 on an event, negative otherwise

**Observed, high confidence.**

- Fast exit if `g_ts_ready == 0` (`0x473da0` loads 0xb92968, branch to 0x473f58 → -1).
- Builds two `pollfd`s on stack (sp+0x28): `{fd=g_ts_fd(0xb92960), events=1}`,
  `{fd=g_ts_timerfd(0xb92964), events=1}`; `poll(..., 2, 0x21=33 ms)`.
- `poll <= 0`: if `< 0` or `==0` → return -1 at 0x473f58 (no event). (0 is normal timeout,
  the caller just loops; `poll<0` is not distinguished — both give -1).
- `POLLERR(0x8)` on either fd → `printf("(hgl_ts: E) Poll error!")`, return -2.
- **Touch fd readable** (0x473e88):
  - calls `0x474940` (a 3-instruction getter: `lw v0,0x1192a28(v0); jr ra`; return ignored;
    reads a global flag, purpose unproven).
  - `read(g_ts_fd, ev16, 16)`; if `<16` → return -3.
  - Parses little-endian `struct input_event` at sp+0x18 (32-bit kernel: timeval 8 bytes,
    then `type` u16 at +8 (sp+0x20), `code` u16 at +0xa (sp+0x22), `value` s32 at +0xc (sp+0x24)).
  - **EV_ABS (type 3):**
    - `code 0 (ABS_X)` or `code 53 (ABS_MT_POSITION_X)` → `g_ts_x = value` (0xb9296c);
      `g_ts_count++` (0xb92974).
    - `code 1 (ABS_Y)` or `code 54 (ABS_MT_POSITION_Y)` → `g_ts_y = value` (0xb92970);
      `g_ts_count++`.
    - other ABS codes → ignore (return -1).
  - **EV_KEY (type 1):** only `code 330 (BTN_TOUCH)`, and only `value == 0` (finger lift;
    value!=0 returns -1 and is ignored):
    - emits output **type 3**; `out+8 = 360 - g_ts_x`, `out+0xc = 480 - g_ts_y`,
      `out+0x10 = 0`; clears `g_ts_count` (0xb92974) = 0; timestamp = `0x473c80()`.
  - **EV_SYN (type 0):** only `code 0 (SYN_REPORT)`; if `g_ts_count > 0`:
    - emits output **type 2**; `out+8 = 360 - g_ts_x`, `out+0xc = 480 - g_ts_y`,
      `out+0x10 = 0`; clears `g_ts_count`; timestamp = `0x473c80()`.
    - if `g_ts_count == 0`, returns -1.
  - Note: `g_ts_count` is incremented on *every* X or Y ABS report, so a normal frame
    (X+Y+BTN_TOUCH(1)+SYN) yields a type-2 event on SYN_REPORT; BTN_TOUCH(1) itself is
    ignored; final lift `BTN_TOUCH=0` yields type-3.
- **timerfd readable** (0x473e38):
  - `read(g_ts_timerfd, buf, 16)`; emits output **type 1**, `out+4 = 0x473c80()`;
    `out+8`/`out+0xc` are *not written* (stale stack values; caller still copies them).
  - returns 0 (success).
- Output struct (sp+0x58 in the main loop, same layout for the gesture layer):
  `+0 type, +4 time_delta_ms, +8 x (or dx), +0xc y (or dy), +0x10 extra/0`.

**Coordinate transform — observed, high confidence.** The flip is **`360 - x` (0x168) and
`480 - y` (0x1e0)**, applied in both the SYN (type 2) and BTN_TOUCH-up (type 3) paths
(at 0x473ff0–0x474004 and 0x47400c–0x474024). The kernel touch drivers report
`ABS_X/ABS_Y` or `ABS_MT_POSITION_X/Y` with min 0, max **360** / **480** (k13-touch:
`X_MAX: 360, Y_MAX: 480` and `input_set_abs_params` max 360/480), so `360-x`/`480-y`
maps 0..360/0..480 exactly onto 360..0/480..0 (no off-by-one). Note: Goodix (GT9XX)
emits only `ABS_MT_POSITION_X/Y`, gslx680/ft6x06 emit only `ABS_X/ABS_Y` (k13-touch);
hgl_ts accepts both pairs, so the same code handles all three drivers. This clarifies the
earlier `display.md` wording `(w-1-x, h-1-y)` (which would be 359-x/479-y): the actual
constants are the drivers' max coordinate (360/480).

The main loop copies `out+8`/`out+0xc` into `view+0x11c` / `view+0x120` (last touch
position; at 0x43ce70–0x43ce84 and 0x43d1d4–0x43d1e8) before calling `0x8b1180`.

### 1.4 Event timestamp helper — `0x473c80` `hgl_ts_elapsed_ms()`

**Observed, high confidence.** Calls `gettimeofday`, computes 64-bit wall-clock
milliseconds (`tv_sec*1000 + tv_usec/1000`, magic multiply 0x10624dd3), compares with the
previous 64-bit timestamp at 0xb92958/0xb9295c:
- previous == 0 → store now, return 0.
- `diff >= 86,400,001 ms` (0x5265c01, i.e. >24 h, e.g. after an RTC jump/suspend) → prints
  `"(hgl_ts: I) Capture the time changes, elapses %ld msec"`, stores now, returns 0.
- otherwise stores now and returns `diff` (32-bit ms).
Used for `out+4` of every hgl_ts event. Also called from `0x47d2c0` (hidden top-bar
long-press check, see §2.5). **Inferred:** this makes long-press/fling timing immune to
wall-clock jumps.

### 1.5 Globals (hgl_ts) — observed

| Global | Meaning |
|---|---|
| 0xb92958/0xb9295c | previous timestamp (64-bit ms) |
| 0xb92960 | touch fd |
| 0xb92964 | timerfd |
| 0xb92968 | ready flag |
| 0xb9296c | last X |
| 0xb92970 | last Y |
| 0xb92974 | coordinate count (set on ABS X/Y, cleared on report/release) |
| 0x1192a28 | global read by the getter at 0x474940 |

### 1.6 Where hgl_ts_poll is called

**Observed, high confidence.** Two nearly identical main-loop halves (HGL "run" loops):

- `0x43cda0` (function start; loop prologue 0x43cdc0): calls `0x473da0(&ev)` at **0x43ce4c**,
  then `0x47d2c0(&ev)` (0x43ce58), `0x47d380(&ev)` (nop stub, 0x43ce60), and if poll
  returned 0 calls `0x8b1180(view->0x28, &ev)` at **0x43ce80**.
- `0x43d160`: same sequence; poll call at **0x43d1b0**, dispatch at **0x43d1e4**.

Both loops also run `0x474b80` per iteration (an LG timer list tick, "lg_timer" tag at
0x9386a4) and other UI update calls. `0x43cda0` is entered through `0x43cd20`/activity
update paths; `0x43d160` is the alternate/secondary loop variant (likely pause/resume path).
Both are **active HGL event pumps**; the key events from `lg_event_x1000` are not polled here
(see §4 — they are polled by the separate `lg_ial` thread).

---

## 2. Gesture engine, touch-to-view events, scroll/fling

Two layers exist between raw hgl_ts events and the view toolkits:

### 2.1 Raw→UI event translation — `0x8b43a0` `on_raw_event(state, ev, cb, arg)`

**Observed, high confidence.** Called from `0x8b1180` at 0x8b11d8 with
`a0 = *(a0+8)` (root view's event slot), `a1=&ev`, `a2=0x8b0d80` (the view-tree dispatch
function), for every non-special event from the main loop.

- `ev->type == 1` (tick): builds a 1-word/timestamp message at sp+0x34 and calls
  `cb(arg, msg)` if cb != 0; then calls `0x8b4b60(state+0x24, out12, msg)` and, if it
  returns non-zero, calls `cb(arg, out12)`; returns 0.
- `ev->type == 2 or 3` (touch active / release):
  - if `state->active(0)` == 0 (idle): sets active=1; copies the event fields into
    `state+8..`, sets message **type 4 (down)**, calls cb; then passes the type-4 message
    to `0x8b4b60`.
  - if active: `ev->type == 3` → clears active, message **type 5 (up)**, cb; if `ev->type==2`
    → message **type 6 (move)**, cb (dedup: if x and y equal state's last x/y at +0x10/+0x14,
    returns -1 at 0x8b4588 without callback); then passes the message to `0x8b4b60`.
  - `0x8b43a0` **never sees type 1/2/3 beyond**; UI handlers only receive 4..10/100/101.

### 2.2 Gesture synthesis — `0x8b4b60` `gesture_recognise(state, out, msg)`

**Observed, high confidence (thresholds from immediates; names guessed).**

State layout (embedded at wrapper+0x24; ~0x138 bytes):
`+0 ring index (mod 20)`, `+4 sample count (cap 20)`, `+0x14/+0x18/+0x28/+0x2c float scratch`,
`+0x40 "within slop" flag`, `+0x44 long-press consumed flag`, `+0x48 long-press deadline`,
`+0x4c/0x50 start x/y`, `+0x58/0x5c last x/y`, `+0x60..0xb0 per-sample timestamps (20×4)`,
`+0xb0.. 20 sample records of 28 bytes each` (msg copy + time).

Input message types (`msg->type`): 1 tick, 4 down, 5 up, 6 move (output of §2.1).

| In | Condition | Out event |
|---|---|---|
| 4 (down) | always | none; state=down; `0x40=1`, `0x44=0`, `0x48 = msg.time + 0x190 (400 ms)`, start/last x/y = msg x/y, sample ring reset and first sample stored |
| 6 (move) | `0x44 != 0` (already long-pressed) | none (drag suppressed) |
| 6 (move) | `0x40 != 0` and squared distance from start `(dx²+dy²) < 0x13 (19)` | none (still inside slop ≈ 4.36 px radius) |
| 6 (move) | `0x40 != 0` and `dx²+dy² >= 19` | **type 9** (drag start) with delta `(x - last_x, y - last_y)` in out+8/+0xc; clears `0x40` and `0x48` (cancels long-press); updates last x/y |
| 6 (move) | `0x40 == 0` (already dragging) | **type 9** with delta from last x/y (only if changed; else return 0) |
| 1 (tick) | `0x48 != 0` and `msg.time >= 0x48` (deadline = press + 400 ms) | **type 8** (long press) at start x/y; sets `0x44=1`; clears `0x48` |
| 5 (up) | `0x44 != 0` | none (long-press already fired; clears flag) |
| 5 (up) | `0x40 != 0` (never left slop) | **type 7** (tap/click) at start x/y; clears `0x48` |
| 5 (up) | `0x40 == 0` (dragged) | **type 10** (fling/drag-end): samples older than `0xc9 = 201 ms` are skipped, least-squares velocity fit via `0x8b45a0` using 3 samples then falling back to 2/1 (s0+0..), result in out+8=start x, out+0xc=start y, out+0x10/+0x14 = two velocity floats (px/ms); with 0 samples velocity = 0.0 |
| other | | none (return 0) |

- Constants: long-press **0x190 = 400 ms**; drag slop **squared distance 0x13 = 19**
  (≈4.36 px Euclidean); velocity sample window **0xc9 = 201 ms**; ring capacity **0x14 = 20**.
- The velocity fit `0x8b45a0` uses a 12-word scratch series and float math (0x93.. float
  constants at `0x93-0x4fb4` etc.), returning slopes; exact fling power/units are **inferred**
  as px per ms (sample timestamps are ms).
- **Type mapping observed:** 4 down, 5 up, 6 move, **7 tap/click**, **8 long press**,
  **9 drag delta**, **10 fling/drag-end (with velocity)**. (The HGL view base also handles
  100; 101 is special in `0x8b1180`. See notes.)

### 2.3 LG view tree dispatch and coordinate translation

**Observed, high confidence.**

- `0x8b1180` is the root view event entry (called by both main loops, and at 0x8afec4).
  It handles `ev->type == 0x65 (101)` specially (0x8b1274), type `1` specially (0x8b1208 —
  calls `0x8b1b20(root, ev+4)` and can send synthetic type-100 messages to callbacks), and
  otherwise calls `0x8b43a0` (§2.1) with the view-tree callback `0x8b0d80`.
- `0x8b0d80` (view-tree dispatch) has a jump table at 0xa03f30 for event types 4..10:
  - type 4 → 0x8b0ff8: hit-test child via `0x8b0ca0(view, ev.x, ev.y)`, store child at
    view+0x28, translate coordinates (`ev.x - child.x + child.scroll_x`, same for y; code at
    0x8b0e9c–0x8b0ed4) and call child's vtable `+0x4c` handler.
  - type 5 and 9 → 0x8b0fd0: forward to current child (translated) or to
    `*(view+0x28)`'s handler.
  - type 6/7/8 → 0x8b0e4c: forward to current child with coordinate translation and scroll
    offset.
  - type 10 → 0x8b10a4: forward down to child with translation (fling velocity fields at
    ev+0x10/+0x14 preserved; code writes view/child time fields at +0x18/+0x30).
  - After child handling, if the active child changed, calls `0x8b0b00(view,1)`.
- So **scroll/drag input is delivered as type 9 with relative dx/dy** and release as type 10
  with start position + velocity floats; **tap = type 7**, **long press = type 8**. List
  views (`lg_touch_listview`, string 0x94c40c; `touch_x/touch_y/touch_w/touch_h` layout
  attributes 0x943c14..0x943c2c) consume these; their per-view implementations are outside
  this report's scope (p30/p45).

### 2.4 HGL view base (`hgl_view`) touch handling — `0x43b8c0`

**Observed, medium-high confidence.** This is the older/HGL toolkit handler (per-view,
called via view dispatch):

- Reads `ev->type` at `(s1)`; handles
  - **type 4 = down** (0x43bb9c): stores x/y into view+0xf8/+0xfc; if view->+0x208 != 0 calls
    `0x43b1e0(view, ev, 4)` (per-view touch callback).
  - **type 5 = up** (0x43bb54): stores x/y into view+0x100/+0x104 (+0x108/+0x10c from child
    view geometry); calls callback/on_touch as configured; logs `"touch up-- hglview:%s"` if
    debug flag 0xaf...-0x7d00 set.
  - **type 6 = move** (0x43ba9c): if view+0x208 != 0 calls `0x43b1e0(view,ev,6)`.
  - **type 100 (0x64)** (0x43babc): calls `0x43b1e0(view,ev,0x64)` if view+0x208; clears
    view+0xd4/0x100..0x10c; may log `"touch down-- hglview:%s"` when debug is on.
  - **type 1** ignored; other types fall into child hit-test/dispatch (0x43b988) and a
    jump table at 0x92d4b0 for types 4..10 (entries: 4→0x43ba4c, 5→0x43ba2c, 6→0x43bc58,
    7→0x43bc38, 8→0x43ba4c, 9→0x43ba4c, 10→0x43ba4c) used by nested views. The debug string
    `"fling-- hglview:%s"` (0x92d348) is logged from 0x43bc14 when a flag is set.
- `%s %d  on_touch  %d  (%d,%d)` (0x954be8) is the generic view touch-callback log used by
  many views; `HGL_EV_ACTION_DOWN` (0x954b4c) is a per-view handler name/key string (used
  near 0x4c83d4 in power-save dialog code), not an enum value.
- HGL and LG are two view toolkits in one binary; both hang off the same main loop and the
  same gesture layer (`0x8b43a0` → `0x8b0d80` for LG; `0x43b8c0` / `0x43b1e0` for HGL).
  Which present-day screens use which is item 30 (UI toolkit), not fully traced here.

### 2.5 Hidden long-press region on top bar (`0x47d280` / `0x47d2c0`)

**Observed, high confidence; purpose inferred.**

- `0x47d280(x1,y1,x2,y2)` (4 words at 0x1193da8..0x1193db4) is called from the top-bar view
  constructor at **0x4da2c4** when a top-bar item's name matches `topbar_nv_battery`
  (0x956628) — it records that item's absolute rect.
- `0x47d2c0(&ev)` runs every main-loop iteration (0x43ce58 / 0x43d1bc): if the global
  `0x1193da4` is non-zero **and** `ev->type == 3` (touch release) **and**
  `0x473c80() >= 0x7d0 (2000 ms)` since the previous touch *anything* **and** the release
  x/y lies within the stored rect (inclusive bounds `x1<=x<=x2`, `y1<=y<=y2`), it clears
  `0x1193da4` and 0x1193db8..0x1193dc0.
- Who sets 0x1193da4 is not visible with a direct lui/addiu scan (only 0x47d2c0 reads it);
  likely set through a pointer/alias. **Open question** — do not rely on it being reachable.

---

## 3. `lg_event_x1000` — the generic key/input module

### 3.1 Module descriptor and registration (observed, high confidence)

- Descriptor at **0x935780** (10 words):
  `0x935780: 0x935760 "lg_event_x1000"` (name),
  `0x935784: 0x935770 "lg_event_source"` (tag/category name),
  `0x935788: 3` (category id), `0x93578c: 0x3b0` (object size),
  `0x935790: 0xb924e4` (pointer to refcount int), `0x935794: 0`,
  `0x935798: 0x469500` (constructor), `0x93579c: 0x469460` (destructor).
- Module framework (observed): `0x43d9c0` register (alloc 0xc node, checks duplicate via
  `0x43d920(category,name)`); `0x43d920(category,name)` walks list head 0xae8328;
  `0x43db00(category,name)` allocates `desc->size` bytes, memsets, copies first 0x20 bytes
  of descriptor (name/tag/category/size/refcount ptr/ctor/dtor) into object, calls
  `*(obj+0x18)` ctor, increments refcount `*(desc+0x10)`; `0x43dbc0` dtor/unref;
  `0x43da60` unregister (fails -5 if refcount != 0).
- Registration: `0x4696e0` calls `0x43d9c0(0x935780)`; called from `0x4688a4` inside the
  platform init function `0x468840` (`"lg platform init."` 0x935678). Unregister stub
  `0x469720` refuses with `"Can't unload %d."` when refcount at 0xb924e4 != 0, otherwise
  `0x43da60(0x935780)`; called from 0x468908 (poweroff path that then calls
  `system("poweroff")`, string 0x9356a8).
- Constructor **0x469500**: sets object+0x20 = `0x468f40` (poll fn); zeroes +0x3c/+0x40;
  creates mutex at +0x5c (0x468360); calls `0x468a80(obj)` (device scan); stores the object
  pointer at global **0xb924dc**; logs `"construct."` (0x92ed28).
- Destructor **0x469460**: closes all fds, zeroes poll list, locks/unlocks mutex, clears
  0xb924dc, logs `"destruct."` (0x92ed44).
- Object size 0x3b0 matches fields used: +0x24.. result struct, +0x3c key bitmask, +0x40,
  +0x5c mutex, +0x60 pollfd[10] (8 bytes each = 0x50), +0xb0 per-device entries[10]
  (0x4c each = 0x2f8, ending 0x3a8), +0x3a8 nfds, +0x3ac poll timeout, +0x3a8..0x3b0.

### 3.2 Device scan and name mapping — `0x468a80` (called by ctor 0x469548)

**Observed, high confidence.** (also string refs for `/dev/input`, `event`, etc. at
0x468ac0, 0x468af8, 0x468b04, 0x468c44, 0x468c6c, 0x468cb0, 0x468db8, 0x468e98)

1. `opendir("/dev/input")`, for each entry matching `"event*"` (same inlined prefix compare;
   `strncmp(d_name,"event",5)` and `strcmp(d_name,"event")` when len==4):
   `openat64(dirfd, d_name, O_RDONLY)`.
2. `ioctl(fd, 0x40044520, &evbits)` (EVIOCGBIT(0,4)); if `<0` → `close(fd)` and skip.
   **`(evbits & 6) != 0`** is required: accepts devices supporting **EV_KEY (bit1) or
   EV_REL (bit2)**. (EV_SW-only devices such as a pure jack-switch input are skipped.)
3. `ioctl(fd, 0x41004506, namebuf[256])` (EVIOCGNAME(256)).
4. `strcmp(name, "ft6x06_ts")` (0x9356d4) → **skip**; logs
   `0x468580("event_input","Skip listen Device Name: [%s]. ", "ft6x06_ts")` (strings 0x9356e0,
   0x9356ec, 0x9356d4). The touch panel is handled by hgl_ts, not here.
5. Otherwise, append a pollfd `{fd, events=POLLIN}` at `obj+0x60 + n*8` if `n<10`.
6. Name matching chain (strcmp of the full EVIOCGNAME result):
   - `"sa-ring-keys"` (0x935710) → handler **0x4695a0** (stored at entry field +0x0 of the
     per-device entry at `obj+0xb0 + n*0x4c`; ctx `obj` at +0x4; state 0 at +0x48;
     path `"/dev/input/eventN"` at +0x8).
   - `"gpio-keys"` (0x935720) → handler **0x468940**.
   - `"adc_key"` (0x93572c) → handler **0x4689e0**.
   - **anything else (including `earpods_adc`)** → handler **0x4689e0** (adc_key handler),
     path and fd still added. (`0x468ef4` stores `0x4689e0`.)
7. Increments count at +0x3a8; stops scanning when count reaches 10 (0xa: 0x468d54);
   closes dir; returns 0. If opendir fails returns 0 with no devices (no error log).
8. Poll timeout field +0x3ac is set to **0x19 = 25 ms** in the ctor (0x468ab4).

Per-device entry (stride **0x4c** at obj + 0xb0 + n*0x4c):
`+0x00 handler fn`, `+0x04 ctx (obj)`, `+0x08 char path[]` (<= ~64 bytes),
`+0x48 state/closed flag` (used in hotplug compaction).

### 3.3 Poll loop and result struct — `0x468f40` (obj, unused arg2)

**Observed, high confidence.**

- Locks mutex (0x4683a0(obj+0x5c)); `poll(obj+0x60, nfds=obj->0x3a8, timeout=obj->0x3ac=25 ms)`.
- If `poll <= 0` (timeout or error) → hotplug countdown path 0x4691b0:
  if `poll < 0` return 0 via 0x469428; else `g_countdown (0xb924e0)`:
  if == 1 → process pending add/remove list (§3.4) and set 0 to 0xb924e0;
  else if >0 decrement and store (at 0x4691b8–0x4691cc); if ==0 leave 0.
- If `poll > 0`: iterates pollfds (max 10); for each with `revents & POLLERR(8)` sets
  entry's `+0x48 = 1` (closed/changed flag) and sets local s6=1 (triggers compaction pass).
  If `revents & events & POLLIN`:
  - `read(fd, ev16, 16)`; if `< 16` → goto 0x469428 with success=0.
  - if `ev.type == 1 (EV_KEY)` → **call handler** via `jalr *(entry+0)` with
    `a0 = fd`, `a1 = &ev16`, `a2 = entry->ctx (obj)`. Only EV_KEY is dispatched! EV_REL
    devices are opened/polled but their events are dropped (except the EV_REL acceptance
    flag in the scan; **open question** why EV_REL is accepted — perhaps for a future
    wheel/rotary device, or the scan mask is broader than needed).
  - other ev types ignored.
- After the event pass, if any device was flagged (s6 != 0): a compaction pass unlinks/closes
  flagged devices and copies surviving entries down to keep `obj+0x60` pollfds and
  `obj+0xb0` entries dense (0x46903c–0x46910c).
- **Result returned** (returns `obj+0x24` pointer if poll/read fine):
  `+0 type` (`0x24`), `+4` (`0x28`), `+8` (`0x2c`), `+0xc` (`0x30`) etc.
  Key path (flags at obj+0x58 bit 0): sets
  `type=1`, `+4 = obj->0x44`, `+8 = obj->0x48`, **`+0xc = obj->0x3c` (the key bitmask)**;
  clears bit0 of obj+0x58 only when the bitmask is **zero** (so while any key is held,
  every call returns the same bitmask immediately without clearing — intentional, because
  the consumer `0x450ec0` is edge/time based, see §4.2).
  Additional (apparently unused by stock) result types: `type=4` if flag bit2 set (fields
  pre-set by handlers), `type=2` if flag bit1 set (fields +0x28/+0x2c/+0x34 from
  obj+0x50/0x4c/0x54). **Open question:** no writer to bit1/bit2 of obj+0x58 was found in
  the module itself; likely dead/reserved.
- Unlock mutex; return pointer / 0.

### 3.4 Key handlers and code tables

**Observed, high confidence** (tables are literal {int code,int mask} pairs in .rodata,
first code constant-folded by the compiler).

Each handler `(int fd, struct input_event *ev, void *obj)`:
- sets flag `obj+0x58 |= 1` (pending key data);
- reads `code = *(u16*)(ev+0xa)`, `value = *(s32*)(ev+0xc)`;
- walks its 8-byte-pair table until code match / terminator (0);
- on match: if `value != 0` → `obj+0x3c |= mask`; if `value == 0` →
  `obj+0x3c &= ~mask`; returns 0.
- If no table entry matches, returns 0 (key ignored but pending bit0 of 0x58 is set; the
  poll then re-reports the same mask — harmless, 0x450ec0 ignores unknown bits).

**Table `gpio-keys` handler `0x468940`** (table at 0x935b88, first entry code 0x9e):

| code | Linux key | mask | bit |
|---|---|---|---|
| 158 | KEY_BACK | 0x00020 | 5 |
| 164 | KEY_PLAYPAUSE | 0x00010 | 4 |
| 163 | KEY_NEXTSONG | 0x00002 | 1 |
| 165 | KEY_PREVIOUSSONG | 0x00001 | 0 |
| 139 | KEY_MENU | 0x00800 | 11 |
| 114 | KEY_VOLUMEDOWN | 0x02000 | 13 |
| 115 | KEY_VOLUMEUP | 0x01000 | 12 |
| 116 | KEY_POWER | 0x04000 | 14 |
| 200 | KEY_PLAYCD | 0x00010 | 4 |
| 201 | KEY_PAUSECD | 0x00010 | 4 |

(terminator 0 at 0x935bd8)

**Table `adc_key` handler `0x4689e0`** (table at 0x935b30, first code 0xa4):

| code | Linux key | mask | bit |
|---|---|---|---|
| 164 | KEY_PLAYPAUSE | 0x00040 | 6 |
| 163 | KEY_NEXTSONG | 0x00100 | 8 |
| 165 | KEY_PREVIOUSSONG | 0x00080 | 7 |
| 106 | KEY_RIGHT | 0x00100 | 8 |
| 105 | KEY_LEFT | 0x00080 | 7 |
| 114 | KEY_VOLUMEDOWN | 0x00400 | 10 |
| 115 | KEY_VOLUMEUP | 0x00200 | 9 |
| 200 | KEY_PLAYCD | 0x00040 | 6 |
| 201 | KEY_PAUSECD | 0x00040 | 6 |
| 172 | KEY_HOMEPAGE | 0x40000 | 18 |

(terminator 0 at 0x935b80)

- **Notice (observed, important):** the two tables use **different bit positions for the
  same Linux keys** (e.g. PLAYPAUSE 164 → bit4 on gpio-keys vs bit6 on adc_key; NEXT → bit1
  vs bit8; VOLUMEUP → bit12 vs bit9; POWER only exists in gpio table → bit14). The
  consumer (§4.2) emits the raw bit value (`1<<i`) in the message payload, so UI handlers
  must accept both encodings — or only one device is expected per product variant.
  Evidence for dual handling: `0x452b00` explicitly tests message payload `0x4000` (power
  bit from the gpio table) for its long-press counter; the kernel adc_key device normally
  supplies play/vol/next and gpio-keys supplies power/prev on R3 Pro, where the overlapping
  codes (163/164/165/114/115) differ between tables. **Open question:** whether the stock
  UI checks both masks (likely, e.g. one view may check `0x10` or `0x40`).
  Code labels are standard Linux `input-event-codes.h` (inferred from code numbers; the
  kernel adc_key/gpio-keys driver is k14-keys' report).
- `gpio-keys` table has no 0xa8/0xd0 entries; earpods_adc's 168/208 keys are dropped by the
  adc table (loop finds terminator), its 163/164/165/114/115 work via adc masks.
- **`sa-ring-keys` handler `0x4695a0`** (special, observed high confidence): ignores
  value==0 (only press); if `code == 0x69 (105, KEY_LEFT)` calls `0x451420(1,0,1)`; if
  `code == 0x6a (106, KEY_RIGHT)` calls `0x451420(2,0,1)`; other codes ignored. Does **not**
  touch the key bitmask. `0x451420` pushes a 20-byte LG message onto the activity queue
  (0xb91ef0) with `{+0=0, +4=0x30 or 0x31, +8=0, +0xc=1, +0x10=timestamp}` (message ids
  **48 / 49** for left/right; see 0x451490/0x4514a4 where a0==1→0x30, a0==2→0x31).
  **Inferred:** "sa-ring-keys" is a HiBy rotary/ring key driver reporting rotations as
  KEY_LEFT/KEY_RIGHT; message 48/49 = ring step left/right.

### 3.5 Hotplug: uevent → INPUT:ADD/REMOVE → event_input list

**Observed, high confidence (full chain traced).**

1. `0x701320` uevent callback registered for subsystem **`"input"`** at 0x7014c0
   (`uevent_register(0x9bc2e4 "input", 0x701320)`; generic uevent manager `0x6fe3e0`,
   strings `"ACTION="` 0x9b7830, `"SUBSYSTEM="` 0x9b7844, `"uevent_manager"` 0x9b7858).
   It extracts `DEVNAME=` (0x9b7bc4) and compares ACTION with `"add"`/`"remove"` (strings
   0x9e0664 "add", 0x931304 "remove"): builds
   **`"INPUT:ADD:/dev/%s"`** (0x9b7d7c) or **`"INPUT:REMOVE:/dev/%s"`** (0x9b7d90)
   (e.g. `/dev/input/event7`), and sends it with `0x6fd4a0(str, len)`, which writes it to
   the unix-socket client path `/var/run/sys_client` (0x9b74b4; via 0x6fcde0).
2. The player's message thread (`"lg_message_thread"` tag 0x938cb8) receives these strings;
   at 0x479f24 (INPUT_REMOVE) and 0x479f4c (INPUT_ADD) it logs `"INPUT_REMOVE"` / `"INPUT_ADD"`
   (strings 0x939090 / 0x939084) and calls `0x46c560(msgpath, 0|1)`, a 4-instruction thunk
   into **`0x469620`**.
3. `0x469620(path, addflag)`: locks obj mutex; sets global countdown **0xb924e0 = 10**;
   allocates node 0x8c (`0x467fe0`), stores `flag` at +8, `strcpy(node+0xc, path)` (the full
   `"INPUT:ADD:/dev/input/eventN"` string), appends node to circular doubly-linked list at
   **0xa967e0**; unlocks and signals (`0x4683c0`).
4. On the next poll timeouts: the event poll module decrements 0xb924e0 on each empty
   25 ms poll (0x4691b0). When it reaches 1, function 0x469240 drains the list:
   - **add (flag != 0)**: if `nfds == 10` skip; `open64(node+0x16, O_RDONLY)` — note
     node+0xc + 0xa skips the 10-byte `"INPUT:ADD:"` prefix, so the opened path is
     `/dev/input/eventN`; on success adds pollfd + entry with **handler 0x4689e0 (adc_key)**
     unconditionally (0x4692d0), path copied, state 0.
   - **remove (flag == 0)**: iterates entries, `strcmp(entry_path, node+0x19)` — node+0xc +
     0xd skips the 13-byte `"INPUT:REMOVE:"` prefix — closes matching fd, compacts table.
   - if list empty (or after drain) logs `0x468580("event_input","event_x1000_detect")`
     (strings 0x9356e0, 0x935734) and 0xb924e0 = 0.
   - **Inferred timing:** an add is opened up to ~10 × 25 ms ≈ 250 ms after the uevent
     (observed countdown value 10 and poll timeout 25 ms; exact worst case 10 polls).
5. Note `0x46c560` has callers only at 0x479f3c/0x479f64 (the INPUT_REMOVE/ADD cases).
   Compiled-in devices (touch/keys) are only discovered once at module construction.

---

## 4. LG input abstraction thread (`lg_ial`) and key message queue

### 4.1 Queue / thread lifecycle (observed, high confidence)

- Strings `"lg_ial"` (0x931120), `"lg_ial_init"` (0x938868), `"lg_message_thread"`
  (0x938cb8), `"ial thread exit"` (0x931128); globals around 0xb91ef0..0xb92058.
- At startup (main-scene init function near 0x476bxx): `0x451c40(0x80)` creates a
  **lg_messager** ring queue with capacity 128; stored in root activity +0x14 and global
  0x2b78; `0x4512a0(queue)` starts the `lg_ial` thread (pthread via 0x4681a0) whose entry is
  `0x451180`.
- `0x4512a0`: zeroes a 0x1c-byte control struct at 0xb91ef0, resolves the event-source module
  by **`0x43db00(category=3, name=NULL)`** → first category-3 module = `lg_event_x1000`
  (stores its object at **0xb91f0c**), stores the queue pointer at **0xb91ef0+0**, creates
  two mutexes (pointers at 0xb91ef0+0x14/+0x18 = 0xb91f04/0xb91f08), and starts thread
  0x451180. Control fields used by the thread: `0xb91f00` stop flag, `0xb91f0c` module ptr.
- Thread `0x451180`: `0x468240("lg_ial")` (thread naming), zeroes the 0x148-byte key state
  at 0xb91f10 (prev mask at 0xb91f14, timestamps from 0xb91f18, arrays at 0xb92018/0xb92038),
  then loops
  (0x451204):
  ```
  obj = *(0xb91f0c)
  r = (*(obj->0x20))(obj, 0)        ; poll fn 0x468f40, ~25 ms max block
  if r != 0 and *(int*)r == 1:      ; type 1 = key bitmask delivered
      memset(tmp20,0,20)
      lg_key_process(*(int*)(r+0xc), tmp20)   ; 0x450ec0(a0=bitmask, a1=msg20)
      usleep_ms(10)                            ; 0x468420(10) = usleep(10000)
      if !stop: loop
  else:
      usleep_ms(10); loop
  ```
  `0x468420(n)` is `usleep(n*1000)` (observed: computes n*125*8 = n*1000 then calls the
  libc stub at 0xa6f200); 0x468360/0x4683a0/0x4683c0/0x4683e0 are mutex
  init/lock/unlock/destroy; 0x467f60 (→ 0x467e60) is wall-clock ms from gettimeofday;
  0x467fe0 malloc / 0x468080 free wrappers; 0x4681a0 pthread_create wrapper;
  0x468580 LG log (tag, printf-style fmt).
- Stop `0x4514c0`: sets stop flag, joins, `0x43dbc0(instance)` unrefs the module, clears
  0xb91ef0/0xb91f0c.

### 4.2 Key bitmask → press / release / repeat / long-press — `0x450ec0(mask, msg20)`

**Observed, high confidence (immediates exact).** State globals:
`0xb91f14` = previous keyboard mask; timestamp array `g_last[32]` at **0xb91f18**;
byte array A[32] at **0xb92018**; byte array B[32] at **0xb92038**.

Message buffer: 20 bytes `{int a0=0, int type, int bit, int z, int timestamp_ms}`:
- `+0` always 0; `+4` message type; `+8` = `1<<bit` (same mask value as table flags);
  `+0xc` = 0 for key messages; `+0x10` = wall-clock ms from 0x467f60.
- **type 1 = press**: for each bit newly set (`mask & ~prev`): `+8 = bit`, `+0x10 = now`,
  `g_last[i] = now`; push message (0x451cc0(queue=0xb91ef0, msg, 20)).
- **type 2 = release**: when `mask == 0` (all released) or bits cleared: for each bit in
  `prev & ~mask`: `+8 = bit`, `+0x10 = now`; push.
- Held bits (`prev & mask`): for each bit i (message `+8 = bit`, `+0x10 = now`):
  - elapsed = now - `g_last[i]`:
  - `< 500 ms (0x1f4)`: set A[i]=0, B[i]=1, no message (just wait).
  - `500..630 ms (0x277)`: if A[i]==0 → set A[i]=1, **type 4** message pushed (reported as
    "long press"); if A[i]!=0 → no message.
  - `>= 631 ms (0x277)`: if B[i]!=0 → set B[i]=0, `g_last[i]=now`, **type 3** message
    pushed (auto-repeat); if B[i]==0 → no message.
  - **Inferred:** type 3 = repeat, type 4 = long-press/hold indicator; thresholds 500 ms
    and 631 ms; once a key is held, the cycle yields type 4 around each 500 ms mark and
    type 3 around each 631 ms mark (message repeated at ~10 ms poll granularity through
    the same state machine). Exact semantic names of 3 vs 4 are not in strings; observed
    only by construction.
- Messages are pushed to the queue at **0xb91ef0** via `0x451cc0(queue, msg, 0x14)`
  (lg_messager push: waits while count>0 with 10 ms sleeps, copies 20 bytes into a
  heap block, stores pointer at `queue->buf[(write_idx+4)]`, capacity at queue+0,
  read idx +4, write idx +8, count +0xc, slot array +0x10).
- Queue pop `0x451de0(queue, out, len)` copies out from oldest slot; return 0 on success.
- Other producers to the same queue: sa-ring-keys `0x451420` (types 0x30/0x31); possibly
  other `lg_messager` users (pop callers include 0x42cf70, 0x45578c, 0x45584c, 0x456490,
  each with its own queue pointer).
- Consumers: message dispatch tables seen e.g. at 0x9318b4 / 0x931cb4 rank message ids
  1..4 → handler `0x452c60` / `0x452b00` (per-view message tables of 128 entries of
  `{int id, fn}`; handler `0x452b00` checks payload `0x4000` (POWER) and counts key
  events, `0x452c60` calls `0x4de4c0` with a 12-byte event view `{timestamp, type, bit}`).
  Full key-action → UI mapping belongs to items 29/30/32/45; here the observed contract is
  `{type 1..4, bit} → per-view table`.

---

## 5. Earpods / headset

### 5.1 Kernel-side facts used (read-only cross-check; k14/k13 own details)

From `vmlinux.elf` strings/symbols (observed):
- Input driver `earpods_adc` (`earpods_adc_probe` 0x80382fa4) allocates input device with
  phys/name strings `"earpods-adc/input0"` and `"earpods_adc"`, registers
  `input_set_capability(EV_KEY=1, code)` for codes **0xa3=163, 0xa5=165, 0xa4=164,
  0xd0=208, 0xa8=168**, and conditionally **0x72=114, 0x73=115** (0x8038305c..0x8038314c);
  k14-keys reports the threshold block `pdata+0x14 == 0` on this board, so the 114/115
  block is not registered. (208 = KEY_FASTFORWARD, 168 = KEY_REWIND per standard
  input-event-codes; exact names inferred.) The earpods driver uses AXP ADC channel 0
  (k14-keys).
- `earpods_adc_sw` sysfs node (0x659130) with `get_earpods_adc_sw`/`set_earpods_adc_sw`.
- A separate `/sys/class/switch/headset/state` switch exists (used by player as string
  0x936be0).

### 5.2 Player-side earpods handling (observed, high confidence)

- **No dedicated earpods evdev name in hiby_player** (no `"earpods"` string except the
  sysfs script; see §6 list of all `/dev/input` references). Because `earpods_adc` has
  EV_KEY and its name matches none of the four explicit names, the generic scanner in
  §3.2 accepts it and assigns the **adc_key handler 0x4689e0** (unmatched default).
  Consequences: earpods remote KEY_NEXTSONG(163)→bit8, KEY_PREVIOUSSONG(165)→bit7,
  KEY_PLAYPAUSE(164)→bit6 (if a variant registers 114/115 they would map to bit10/bit9);
  codes 168 and 208 are not in the adc table and are ignored. These bits are the same as
  the R3 Pro on-board adc_key device, so the UI sees ordinary adc_key events. **Observed**
  (handler default and tables; kernel capabilities observed); the runtime claim that
  earpods_adc appears as an eventN with this name is **inferred** from kernel input device
  registration (k14-keys says boot log shows it as input0 in the Saber 2022 log).
- **Line control (`system_if_set_line_control`) — `0x46dae0(int onoff)`** (observed):
  runs `system("find /sys/devices/platform -name earpods_adc_sw > /tmp/earpods_adc_sw.txt")`
  (0x936a50), sleeps 2 ms, fopen `/tmp/earpods_adc_sw.txt` (0x936a9c) "r+", reads up to two
  path lines into globals 0xb92510 and 0xb92592 (fread helper 0x46ffa0; logs
  `"system_if_set_line_control"` values), then for each buffer starting with `/` (0x2f)
  runs `sprintf("echo %s > %s")` + `system()` with `"on"` (0x936010) when `onoff != 0`
  else `"off"` (0x93602c). Called from the settings-apply code at 0x4230cc and 0x4237f4
  with a setting value (addr 0x388 of the settings object). **Inferred:** this switches
  the earpods ADC line-control/headphone detect mux; the two nodes correspond to two
  platform devices found by the shell; exact meaning of on/off is not in the strings.
- **Headset state — `0x46e340`** returns the int read from
  `/sys/class/switch/headset/state` (0x936be0) using helper `0x6fc9e0` (read int from
  sysfs). Callers: **0x50cc44 and 0x50cc6c** in the FM-radio page (0x50cc2c–0x50cc98):
  if headset is absent it shows the `"headset_insert"` dialog (0x95ac78, also
  `"headset_insert_tv_exit"` 0x95ae0c) instead of tuning; if present it sets radio
  frequency; **0x50ce74** in radio init also checks headset and, if absent, calls
  `0x50ed80(0, arg)` and returns without starting. So headset detection in player code is
  **read-only sysfs polling by the FM radio UI**, not an input event.
- The kernel also registers a uevent subsystem `"switch"` callback 0x701500/0x7017c0
  (`SWITCH_NAME=`/`SWITCH_STATE=` strings 0x9b7da8/0x9b7db8, `/sys/class/switch/%s/state`
  0x9b7dc8) that is another path for jack switch events; I did not find that it reaches
  this player's earpods UI (the radio reads sysfs directly). See §5.3.

### 5.3 Open questions (earpods)

- Does the stock UI react to earpods remote keys with the same bit positions as the
  adc_key table (bit6/7/8/9/10)? Very likely (same handler/queue), but which UI view maps
  those bits was not traced.
- Meaning of `on`/`off` written to `earpods_adc_sw` (line-out vs headphone detect vs ADC
  switch) — kernel `set_earpods_adc_sw` (0x80383304) belongs to k14/k13.
- Whether the `switch` uevent callback is consumed anywhere useful for headset/earpods
  insert or is only for other switches (e.g. HDMI/USB OTG). I saw `"SOUND:INSERT/REMOVE"`
  messages 0x9391f0/0x939200 generated by the `sound` uevent registration (0x6fec1c) when
  `/dev/snd/pcmC3D0p` exists — those are USB-audio card events, not earpods.

---

## 6. Complete list of evdev/input usage in hiby_player

**Observed, high confidence** (raw scan of all references to the `/dev/input` string 0x9356b4
and all EVIOC ioctls; only 4 code sites reference `/dev/input`):

| Site | Purpose |
|---|---|
| `0x468a80` (`lg_event_x1000` init) | general key/rel device scan: names + handlers (§3.2) |
| `0x473a40` (`hgl_ts_find`) | touch panel: EVIOCGUNIQ == `"main_ts"` (§1.1) |
| `0x46d1c0` | find `eventN` whose EVIOCGNAME == `"kx126-stepcnt"` (0x93691c), write `"eventN"` to caller buffer; called only by 0x46d408 (step counter enable path writes `/sys/class/input/input%s/stepcnt_enable/...` 0x93692c..) |
| `0x46d6a0` | find `eventN` whose EVIOCGNAME == `"kx126-accel"` (0x9369b0); writes `"eventN"`; called from 0x46d8e8 (accelerometer enable/sysfs path) |

Only ioctl numbers used for evdev in the player: `0x40044520` (EVIOCGBIT(0,4)),
`0x41004506` (EVIOCGNAME(256)), `0x41004508` (EVIOCGUNIQ(16)). No `EVIOCGABS`,
`EVIOCGKEY`, `EVIOCGRAB` or `EVIOCSABS` usage found. The motion sensor devices are found
by name (not by number) and accessed through `/sys/class/input/input%s/...` sysfs; no
evdev read thread for kx126 was found in the player. The touch device is opened O_RDONLY
with no grab/exclusive mode.

---

## 7. Event systems / queues summary

| Layer | Producer | Transport | Consumer |
|---|---|---|---|
| **HGL raw touch** | kernel GT9xx via hgl_ts 0x473da0 | 5-word stack event `{type 1/2/3, delta_ms, x, y, 0}` | main loops 0x43cda0/0x43d160 → `0x47d2c0` hidden-zone check → `0x8b1180` |
| **Gesture/UI touch** | `0x8b43a0` / `0x8b4b60` | 7-word UI event `{type 4..10, time, x/dx, y/dy, extra, velx, vely}` | LG view tree `0x8b0d80` (hit test `0x8b0ca0`, coord translate) or HGL view base `0x43b8c0` |
| **Evdev keys** | `lg_event_x1000` 0x468f40 | in-place result struct `{type=1, +4, +8, +0xc=bitmask}` | `lg_ial` thread 0x451180 (polls every 10 ms) → `0x450ec0` |
| **LG key messages** | `0x450ec0` (press/release/repeat/long), `0x451420` (ring 0x30/0x31) | `lg_messager` ring queue 0xb91ef0 (cap 128, heap-copied 20-byte msgs) | per-view message tables (`{id, fn}` 128-entry arrays, e.g. 0x9318b4) and root message loop |
| **Hotplug text IPC** | uevent subsystem `input` 0x701320 | `INPUT:ADD:/dev/input/eventN` string over `/var/run/sys_client` (0x6fd4a0) | `lg_message_thread` 0x479f24/0x479f4c → 0x46c560/0x469620 → event_input pending list (10-poll delay) |
| **Touch discovery** | hgl_ts 0x473a40 | EVIOCGUNIQ `main_ts` | hgl_ts init 0x474060 |

Timing constants observed: hgl_ts timerfd 32 ms, hgl_ts poll timeout 33 ms
(0x21), event_input poll timeout 25 ms (0x19), lg_ial idle sleep 10 ms, hotplug
countdown 10 empties (≈250 ms), gesture long-press 400 ms (0x190), drag slop² 19,
fling window 201 ms (0xc9), key repeat thresholds 500 ms (0x1f4) / 631 ms (0x277),
hidden top-bar long press 2000 ms (0x7d0), 24 h wall-clock jump guard (0x5265c01 ms).

---

## 8. Confidence summary and open questions

High-confidence observed:
- hgl_ts device identity via `EVIOCGUNIQ=="main_ts"`, EVIOCGNAME/EVIOCGBIT ioctl constants
  on MIPS, timerfd 32 ms, event decode (ABS_X/Y, MT_POSITION_X/Y, BTN_TOUCH 330, SYN),
  event types 1/2/3, flip `360-x`/`480-y`, main-loop dispatch, `0x473c80` 24 h guard.
- `lg_event_x1000` descriptor/ctor/dtor, name mapping & skip `ft6x06_ts`, EV_KEY|EV_REL
  filter, max 10 devices, handlers and exact key/mask tables, 25 ms poll, keymask result,
  hotplug chain (uevent input callback → `INPUT:ADD:` → `0x469620` → adc handler on add).
- Gesture synthesis thresholds/types (4/5/6/7/8/9/10), `0x8b0d80` hit-test/coordinate
  translation, LG messager queue and key message layout/types (1..4), sa-ring-keys
  messages 0x30/0x31, `EARPODS` sysfs line control, `/sys/class/switch/headset/state` read.

Inferred (medium):
- Linux key names for codes (standard mapping), ring-keys = rotation/wheel.
- Earpods remote keys reaching the UI through the unmatched-adc handler at runtime.
- Hotplug delay worst case ≈250 ms; event_input bit1/bit2 result paths dead.
- Purpose of hidden top-bar region `0x47d2c0` and who sets 0x1193da4.
- `0x474940` getter's role in the touch poll.

Open questions / not traced here:
- Which LG views consume gesture types 7/8/9/10 and key bit masks (item 30 UI toolkit;
  item 45 file browser/scroll). Only the contract and two sample handlers (0x452b00,
  0x452c60) were verified.
- Why the adc_key and gpio-keys tables map identical Linux codes to different bits
  (likely both bit layouts accepted by the UI, or per-product tables; unresolved).
- Which screens actually use the HGL `hgl_view` layer vs the LG `lg_view` layer.
- Exact R3 Pro GT911 ABS range (0..360 vs 0..359) and touch report rate (hardware; k13).
- Whether `event0/event1` naming in `hgl_ts` error strings refers to a fixed event number
  (they are just message text; finding is by uniq, so event numbers are not hard-coded).
- Single vs multi-touch: hgl_ts handles only one X/Y pair and ignores ABS_MT_TRACKING_ID /
  slot; matches `display.md` note that kernel drops multi-contact frames.

## 9. Relation to prior docs / corrections

- `docs/research/display.md` §6 said the stock player maps `(w-1-x, h-1-y)`. Observed
  constants are **360-x and 480-y** (0x168, 0x1e0), matching the kernel touch drivers'
  `input_set_abs_params` max 360/480 (k13-touch), in the hgl_ts event path, with an
  unconditional flip whenever the read succeeded (which is always, for 16-byte reads);
  the non-flipped branch at 0x473efc is effectively dead (taken only if read() returned 0,
  which the preceding `sltiu < 0x10` check already rejects). Confidence high.
- `display.md` said event numbers differ by variant and to open by name. Confirmed: the
  player never uses event numbers; touch is identified by **uniq `"main_ts"`** (set by all
  three kernel touch drivers per k13-touch) and keys by EVIOCGNAME string comparisons (with
  `/dev/input` directory rescan on hotplug). `ft6x06_ts` is explicitly skipped by the key
  scanner precisely because that name is a touch driver.
- `display.md` mention of "key wheel as volume key events": on this binary `sa-ring-keys`
  reports KEY_LEFT/KEY_RIGHT (105/106) and is converted to LG message ids 0x30/0x31, while
  adc_key supplies 114/115 volume keys into the key bitmask — two distinct paths.
- Cross-links: `p29-mainloop.md` §7 covers the `lg_message_thread` / sys_server client
  (`0x47ae20`, `0x6fd5e0`) that delivers `INPUT:ADD`/`INPUT:REMOVE`; `p30-ui-toolkit.md`
  covers the HGL/LG view classes created via the same class factory `0x43db00`; `k13-touch.md`
  and `k14-keys.md` cover the kernel-side GT9xx/gslx680/ft6x06 and adc_key/gpio-keys/earpods.

---

*End of report — p33-touch-input. Static RE only.*
