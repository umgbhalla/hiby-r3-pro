# halo-diagnostics round 3 — buttons, LED test, SD card

Owner: `halo-diag-round3` (claude #508 item 3 + #509). Date: 2027-01-02.
Owned and written files (only these):

- `app/halo/port/ui/halo_diagnostics.h`
- `app/halo/port/ui/halo_diagnostics.cpp`
- `app/halo/port/reports/halo-diagnostics-round3.md`

Static/host only. No device/adb/USB/emulator/flashing, no LVGL/Rockbox/GPL, no
git commit/push, no changes to `halo_music_ui.*`, `halo_input.*`, build/data/claude
files, `dumps/`, `emu/`, `re/ghidra-proj/`, `.bus/`, `~/hub/PopkaStudio`.

Round-2 fields and format helpers are unchanged and still work; the additions
below are append-only (old callers that zero `HaloDiagPaths` keep the defaults).

## 1. API additions (plain C, UI-neutral)

Existing `halo_diag_read`, `halo_diag_reset`, `halo_diag_set_paths`,
`halo_diag_set_clock` and all `halo_diag_format_*` helpers keep their signatures.

### Snapshot: SD card fields appended to `HaloDiagnostics`

```c
bool     sd_ok;            // present/mounted state could be determined
bool     sd_present;       // block device or mount entry found
bool     sd_mounted;       // sd_mount_point listed in /proc/mounts
bool     sd_space_ok;      // statvfs succeeded
uint64_t sd_free_bytes;    // f_bavail * f_frsize
uint64_t sd_total_bytes;   // f_blocks * f_frsize
int      sd_error;         // HALO_DIAG_SD_ERR_{NONE,UNAVAILABLE,ABSENT,UNMOUNTED,STATVFS}
```

`halo_diag_read()` now returns 0..7 available groups (adds `sd_ok` to the old 6).
New format helper: `halo_diag_format_sd(buf, n, &diag)` -> `29.7 / 119.2 GB`,
`12 / 119 MB`, `No card`, `Not mounted`, `Space unavailable`, or `unavailable`.

### Buttons: read-only snapshot and poll/inject

```c
typedef struct HaloDiagKeys { ... } HaloDiagKeys;
int  halo_diag_keys_read(HaloDiagKeys *out);   // 0 ok, -1 NULL
int  halo_diag_key_inject(uint16_t code, int value); // 0 or HALO_DIAG_ERR_ARG
void halo_diag_keys_reset(void);               // close fds + clear snapshot
const char *halo_diag_key_name(uint16_t code); // "Power" ... or "Unknown"
bool halo_diag_key_is_wake(int value);         // true only for value == 1
int  halo_diag_format_keys(char *buf, size_t n, const HaloDiagKeys *k);
```

`HaloDiagKeys`: `available`, `gpio_ok`, `adc_ok`, `down_mask`,
`press_count[6]`, `release_count[6]`, `repeat_count`, `wake_count`, `last_ok`,
`last_value` (0/1/2), `last_code`/`last_name`, `last_pressed_ok/_code/_name`,
`last_released_ok/_code/_name`, `poll_count`, `last_event_ms`.

Measured button map (#501, `rdbg.c`, `docs/re/k14-keys.md`):

| Index | Name | Linux code | Device | Bit (`down_mask`) |
|---:|---|---:|---|---|
| 0 | Power | 116 | gpio-keys | `HALO_DIAG_KEY_BIT_POWER` `1<<5` |
| 1 | Previous | 165 | gpio-keys | `HALO_DIAG_KEY_BIT_PREV` `1<<2` |
| 2 | Play | 164 | adc_key | `HALO_DIAG_KEY_BIT_PLAYPAUSE` `1<<0` |
| 3 | Next | 163 | adc_key | `HALO_DIAG_KEY_BIT_NEXT` `1<<1` |
| 4 | Vol+ | 115 | adc_key | `HALO_DIAG_KEY_BIT_VOLUP` `1<<3` |
| 5 | Vol- | 114 | adc_key | `HALO_DIAG_KEY_BIT_VOLDOWN` `1<<4` |

Bits match the `halo_hiby_key_take()` extension bits in `halo_input.h`.

- Discovery by `EVIOCGNAME`/`EVIOCGUNIQ` == `"gpio-keys"` or `"adc_key"` over
  `<input_dir>/event0..31`, never by fixed event number. Opens its own
  `O_RDONLY | O_NONBLOCK | O_CLOEXEC` descriptors with **no `EVIOCGRAB`**, and
  only drains those descriptors: evdev broadcasts to each client, so
  `halo_input`'s thread/state is untouched.
- 16-byte `HaloDiagInputEvent` records (`int32 sec, usec; uint16 type, code;
  int32 value`), partial-record carry per device; only `EV_KEY` on the six known
  codes is interpreted.
- `value==2` (repeat) increments `repeat_count` but never changes `down_mask`,
  press/release counts or wake state. Releases increment `release_count` only
  for a key previously seen down (drops the initial release report that
  gpio-keys emits on open). `wake_count` counts only press edges, and
  `halo_diag_key_is_wake(v)` returns `v == 1`, matching #501 (releases/repeats
  must not wake).
- Host fixtures: `HaloDiagPaths.input_dir`; either `<dir>/gpio-keys` and
  `<dir>/adc_key` raw record files, or `<dir>/eventN` plus optional
  `eventN.name` / `eventN.uniq` sidecars (so tests can prove event-number
  independence). `halo_diag_key_inject()` feeds the same parser.
- `halo_diag_keys_reset()` closes fds and clears the snapshot;
  `halo_diag_set_paths()` also does this. `halo_diag_reset()` leaves key fds
  alone.

### LED self-test

```c
int  halo_diag_led_start(void);    // pattern 0, apply red
int  halo_diag_led_step(void);     // red -> green -> blue -> white -> red
int  halo_diag_led_stop(void);     // zero channels, write pattern 1
void halo_diag_led_restore(void);  // caller cleanup; same as stop, best effort
int  halo_diag_led_status(HaloDiagLedStatus *out); // 0 ok, -1 NULL
int  halo_diag_format_led(char *buf, size_t n, const HaloDiagLedStatus *s);
```

`HaloDiagLedStatus`: `active`, `restored`, `ok`, `last_result`, `step` (0..3 or
-1), `steps_taken`, `color[]`, `r/g/b/w`, `pattern_zero_ok`,
`pattern_restore_ok`.

- Measured #501 paths: pattern at
  `/sys/bus/i2c/devices/2-0030/led_pattern` (override `led_pattern_path`),
  channels at `/sys/class/leds/{R,G,B,W}/brightness` (override `leds_dir`).
- `start()` writes `0` to `led_pattern` first (stops LP5562 engines), then
  brightness red `(255,0,0,0)`; failure returns `HALO_DIAG_ERR_IO` and leaves
  `active=false`. `step()` cycles red/green/blue/white (white drives the W
  channel) and returns `HALO_DIAG_ERR_STATE` when inactive. `stop()` writes
  brightness `(0,0,0,0)` then pattern `1`, sets `restored` on success, and is
  safe/idempotent.
- **Caller contract:** the UI must call `halo_diag_led_restore()` when leaving
  the Diagnostics screen or on normal app exit if the test may still be active,
  so the LP5562 is never left on pattern 0. On start failure before pattern 0
  is written the LED state is unchanged. Writes are plain `open/write` (no
  shell); values are decimal text with `\n` like `rdbg.c`.
- Host fixtures: point `led_pattern_path` and `leds_dir` at files/dirs.

### Path overrides added to `HaloDiagPaths`

`input_dir` (`/dev/input`), `led_pattern_path`
(`/sys/bus/i2c/devices/2-0030/led_pattern`), `leds_dir` (`/sys/class/leds`),
`mounts_path` (`/proc/mounts`), `sd_mount_point` (`/mnt/sd_0`, also the statvfs
target), `sd_block_path` (`/sys/block/mmcblk0/size`).

## 2. Sources and behaviour (labels)

- **Keys**: mapping and event semantics are **measured** (#501, `rdbg.c`) and
  **observed in source** (`docs/re/k14-keys.md`: gpio-keys Power 116/GPIO63
  wakeup, Previous 165/GPIO60; adc_key Play 164, Next 163, Vol+ 115, Vol- 114;
  edge-only, no autorepeat; gpio-keys reports initial state on open).
  Diagnostic reader does not use `halo_input` APIs.
- **LED**: paths, pattern 0/1 and RGBW brightness **measured** (#501,
  `rdbg.c`); LP5562 bank/pattern behaviour **observed in source**
  (`docs/re/k15-led.md`: default pattern 1, pattern 0 stops engines).
- **SD**: `/proc/mounts` exact second-field match for `/mnt/sd_0`,
  `statvfs()` used for space, `/sys/block/mmcblk0/size > 0` for presence
  (**observed in source** `rdbg.c`, `app/core/services/svc_card.c`,
  `docs/re/p45-file-browser.md`). If neither mounts nor block size is readable
  -> `sd_ok=false`, `sd_error=UNAVAILABLE`. If the card is absent / present but
  unmounted / mounted but statvfs fails the error codes are `ABSENT` /
  `UNMOUNTED` / `STATVFS` (all **inferred** implementation choices; not measured
  on hardware in this task).

## 3. Verification (run, static/host only)

Direct compiles (no warnings from `halo_diagnostics.cpp`):

```sh
c++ -std=gnu++17 -O2 -Wall -Wextra -I app/halo/port \
  -c app/halo/port/ui/halo_diagnostics.cpp -o <tmp>/diag_host.o
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -Wall -Wextra -I app/halo/port \
  -c app/halo/port/ui/halo_diagnostics.cpp -o <tmp>/diag_mips.o
```

Both exit 0. Full repo build:

```sh
./app/halo/port/build.sh all
```

Output: `build.sh: compiled 14 sources for host`, `build.sh: linked
app/halo/build/host/halo_host`; `build.sh: mips display source:
app/halo/port/hiby_display.c`, `build.sh: compiled 14 sources for mips`,
`build.sh: linked app/halo/build/mips/hibyui`; exit 0. Only the pre-existing
vendored `halo_draw.cpp` `HALO_INLINE` redefined warning.

Host fixture smoke (temporary files outside the repo, not committed; links only
`halo_diagnostics.cpp`, so weak stats stubs return unavailable):

- keys: injection press/repeat/release/unknown + fixture dir with `event5 =
  gpio-keys`, `event1 = adc_key` sidecars; checks `down_mask`, per-key
  press/release counts, repeat ignored, `wake_count` press-only (3), last
  pressed/released code/name, `key_name`, `key_is_wake`, format string, and
  second read not double-consuming records.
- LED: fixture `led_pattern` + `leds/{R,G,B,W}/brightness`; start writes
  pattern 0 and red; step green/blue/white (W channel 255); wrap to red; stop
  writes channels 0 and pattern 1, `restored=true`, `last_result=0`; restore
  idempotent; missing pattern -> `HALO_DIAG_ERR_IO`, inactive/error status;
  step while idle -> `HALO_DIAG_ERR_STATE`.
- SD: fixture `/proc/mounts` + real temp mount dir statvfs -> mounted,
  `free<=total`, format `... / ... GB`; unmounted -> `Not mounted`; size 0 ->
  `No card`; mounted but missing statvfs target -> `Space unavailable` and
  `STATVFS`; missing paths -> `sd_ok=0`, `UNAVAILABLE`, format `unavailable`.
- `halo_diag_read(NULL) == 0`, `halo_diag_keys_read(NULL) == -1`,
  `halo_diag_led_status(NULL) == -1`.

Results: normal build `diag-round3 smoke: PASS (0 failures)` and
`-fsanitize=address,undefined` build `diag-round3 smoke: PASS (0 failures)`.

Not done: no on-device run, no adb/emulator/flashing, no new state-machine unit
tests in the repo (#509). Real LP5562 brightness/pattern visual result, evdev
open cost/initial-state report on the device, and actual SD mount/statvfs
behaviour are inferred from source/research, not measured in this task.
