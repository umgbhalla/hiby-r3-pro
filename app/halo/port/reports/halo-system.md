# halo-system — battery, backlight, idle sleep, prefs, clock/system glue

Role: `halo-system` (assignment 3, work item 4). Date: 2027-01-01.
Owned files: `app/halo/port/halo_system.h`, `app/halo/port/halo_system.cpp`, this report.
Static/host only: no device, adb, USB, emulator, flashing, or firmware execution; `~/hub/PopkaStudio`
was not touched; no LVGL/Rockbox/GPL code; no on-screen test buttons.

## 1. Files and ownership

| File | Contents |
|---|---|
| `app/halo/port/halo_system.h` | Clean C interface for core/UI: battery snapshot, paths overrides, clocks, brightness/display, idle/standby, prefs. |
| `app/halo/port/halo_system.cpp` | Implementation + Halo public ABI symbols + weak hooks for input/core. |
| `app/halo/port/reports/halo-system.md` | This report. |

Public Halo ABI symbols defined by `halo_system.cpp` (do **not** define them in `halo_hiby.cpp`/`halo_input.cpp`):
`halo_battery`, `halo_brightness`, `halo_display_on`, `halo_display_is_on`, `halo_sleep`,
`halo_woke`, `halo_wake`, `halo_asleep`, `halo_sleep_on_usb`, `halo_stay_awake`.

Not owned here: audio (`halo_audio_*`), touch/keys (`halo_touch_samples`, `halo_boot_click/long`,
`halo_pwr_event`, `halo_hiby_key_*`), frame loop/damage (`halo_hiby.cpp`), display backend
(`hiby_display.c`, claude-owned). `halo_system.cpp` calls the display backend only through
`hiby_display.h`.

Weak default definitions in `halo_system.cpp` (overridden by strong definitions in the full port,
and allow standalone host tests):
`halo_input_take_wake`, `halo_input_set_asleep(int)`, `halo_us`, `hu_swallow_touch`.

## 2. Hardware facts used

- **Battery**: CW2015 power_supply named literally `battery` (`docs/re/k12-cw2015.md`):
  `/sys/class/power_supply/battery/{capacity,voltage_now,status,present}` and
  `/sys/class/power_supply/usb/{online,voltage_now}`.
  **Never** reads `axp_battery` (its sysfs values are constants) and never opens AXP I2C.
- **Backlight**: `/sys/class/backlight/pwm-backlight.0/brightness`, raw range 0..255 (task/measured
  contract; `hiby_display_backlight()` is 0..255 too).
- **Display sleep**: `hiby_display_sleep(int on)` only. Never calls `ioctl(fd, 0x80044620)`
  (SET_SLEEP / FBIO_WAITFORVSYNC collision) or generic fbdev blank/pan ioctls.
- **Wake**: `hiby_display_sleep(0)` + `hiby_display_invalidate()`; backlight is restored by
  `hiby_display_backlight(level)` while asleep so claude's display backend lights it after the
  first present (RENDERING-PRINCIPLES section 9).
- **Idle**: UI-DESIGN-PRINCIPLES section 9 (dim after 15 s, off after 45 s, adjustable); stock
  p43-power 60 s standby only on battery, no real suspend in v1 (RENDERING-PRINCIPLES section 9).
- **Prefs**: `/data/hibyui/halo.prefs`, HPRF binary format identical to the proposal shim
  `Preferences.h`, atomic temp+fsync+rename.
- **Clocks**: `CLOCK_MONOTONIC` via the Linux shim's `esp_timer_get_time()` (same domain as touch
  `t_us`/`hf_finger_t`/`millis()`/`micros()`); `CLOCK_REALTIME` via `clock_gettime`, set with
  `clock_settime`/`settimeofday`.

## 3. Behaviour

### Battery (`HibyBattery`, `halo_battery()`)
- Reads `capacity` (0..100), `voltage_now` (µV → mV = /1000), `status` (`"Charging"` →
  `charging`), `present` (`1` or `mv>0`), `usb/online`, optional `usb/voltage_now` (`vbus_mv`).
- `ok` = capacity and voltage reads both succeeded; missing files → `ok=false`, `percent=-1`,
  all other fields 0. `vsys_mv=0`, `temp10=0`, `charge_limited=false` (no sysfs source / policy
  not applied in v1) — never fake 5040/4980/384 web constants.
- 2 s cache guarded by a mutex (`halo_system_battery_read`, `halo_system_battery_invalidate`);
  `halo_system_usb_online()` uses the same cache.

### Backlight / display
- `halo_brightness(level)` stores 0..255; when active applies immediately via
  `hiby_display_backlight(level)` (keeps claude backend's remembered level) and writes the
  overrideable backlight sysfs path. When dimmed applies `min(level, dim_brightness)`. When off
  stores only and applies on wake. Does not write prefs (safe to call every frame for smooth dim).
- `halo_display_on(false)` enters OFF: `hiby_display_sleep(1)`, remembered backlight 0, sysfs 0,
  `halo_display_is_on()=false`, starts the standby timer. `halo_display_on(true)` wakes:
  active state + `hiby_display_invalidate()` via the wake path.
- `halo_system_brightness_set/get`, `halo_system_display_is_on`, `halo_system_power_state`.

### Idle / standby
- Defaults: dim 15000 ms, off 45000 ms, standby 60000 ms, dim level 40. `0` disables a timer.
- `halo_system_tick(uint32_t now_ms)` (called by `halo_hiby.cpp` before update, `now_ms=0` uses
  the internal monotonic ms; wrap-safe uint32 differences):
  - ACTIVE → DIMMED at `dim_ms`; DIMMED/ACTIVE → OFF at `off_ms`; OFF → STANDBY at `standby_ms`
    only while `usb/online == 0` (battery path; USB online cancels standby); STANDBY → OFF when
    USB comes online.
  - Consumes `halo_input_take_wake()` when sleeping/off: sets `halo_woke()` bits, clears
    Halo-sleep state, restores display and invalidates on wake, calls `hu_swallow_touch()` for
    `HALO_WAKE_TOUCH`.
  - Keeps input asleep latch in sync: `halo_input_set_asleep(1)` when Halo `slept` or display
    OFF/STANDBY, else 0.
  - Returns the `HALO_WAKE_*` bits (also readable via `halo_woke()` until next tick).
- `halo_system_activity()`: resets idle timer, restores brightness from DIMMED or wakes
  OFF/STANDBY (invalidate + backlight), returns previous `HALO_SYSTEM_*` state so core can
  swallow the waking gesture. Core currently calls it when input stats change or on wake.
- `halo_system_set_idle/get_idle`; updates persist the four keys
  `display/dim_ms`, `display/off_ms`, `display/standby_ms`, `display/dim_bright`.
- Standby is **pretend** (no `echo mem` / kernel suspend, no `SET_SLEEP`, audio keeps running).
  KX126 is not a wake source; Power/touch wake through the input thread + system tick.

### Halo sleep/wake API (pretend sleep)
- `halo_sleep(ms)`: sets slept; `wake_at = halo_us() + ms*1000` (animation clock, falls back to
  monotonic if `halo_us` is weak-stubbed in host tests); input set asleep.
- `halo_wake()` clears slept + timer; `halo_asleep()` returns slept; `halo_sleep_on_usb(bool)`
  stored (no-op v1); `halo_stay_awake(bool)` refcounted (no-op effect in pretend sleep).
- `halo_system_tick` reports `HALO_WAKE_TIMER` when the animation deadline passes, and
  `HALO_WAKE_TOUCH/BOOT/PWR` from input wake bits.

### Prefs (`halo_prefs_*`)
- HPRF little-endian format: `"HPRF"` + u16 version=1 + u16 reserved + u32 count + entries
  `{u16 key_len, u32 val_len, key, value}` + u32 CRC32; caps 512 KiB file / 4096 entries /
  512-byte key / 256 KiB value. Compatible with `app/halo/proposal/halo-shim/Preferences.h`.
- Every mutation loads the current file (source of truth), updates, writes
  `<path>.tmp.<pid>` + `fsync` + `close` + `rename` (parent dirs best-effort created, never under
  `/sys`); bad magic/CRC/size/truncation logged once and treated as empty.
- API: `halo_prefs_get/put`, `_get_i32/put_i32`, `_get_str/put_str`, `remove`, `clear_all`,
  `halo_prefs_path`.
- Keys used/loaded by `halo_system_init`: `display/brightness` (0..255, otherwise
  `halo_system_set_default_brightness()` default 180), `display/dim_ms`, `display/off_ms`,
  `display/standby_ms`, `display/dim_bright`. UI owns other keys; `halo_brightness()` does not
  touch prefs (UI persists on commit with `halo_prefs_put_i32("display/brightness", ...)`).

### Clocks
- `halo_system_monotonic_us/ms`: `esp_timer_get_time()` (shim inline `CLOCK_MONOTONIC`, anchored)
  or injected test source; `halo_system_realtime_sec`: `CLOCK_REALTIME` or injected source;
  `halo_system_set_realtime_sec`: `clock_settime` fallback `settimeofday`.
- `halo_system_clock_valid`: > `HALO_CLOCK_VALID_MIN` (2025-01-01 UTC, matching HaloClock).
- `halo_system_format_clock(buf,n,h24)` (`"HH:MM"` / `"h:MM AM"`), `halo_system_format_date`
  (`"YYYY-MM-DD"`), localtime via `localtime_r` (honours `TZ`/`tzset`).
- Legacy browser-shim fallback: if `HALO_SHIM_CPU_MHZ` is undefined, defines
  `esp_timer_get_time/millis/micros` from `CLOCK_MONOTONIC`; the Linux proposal shim (used by
  build.sh) provides them inline, so nothing is duplicated.

### Host-test path overrides
`HibySystemPaths` via `halo_system_set_paths()` before `halo_system_init()`:
`battery_dir`, `usb_dir`, `backlight_path`, `prefs_path`, `sysfs_root`.
Environment overrides: `HALO_BATTERY_DIR`, `HALO_USB_DIR`, `HALO_BACKLIGHT`,
`HALO_SYSFS_ROOT`, `HALO_PREFS`. `halo_system_set_time_source(mono, real)` injects clocks.
Backlight writes outside `/sys/` create the file if needed (host override); `/sys/` is never
created/written unless the file already exists.

## 4. Verification (host + mips, static only)

Compile-only, warnings clean (plus pre-existing Halo `#pragma GCC` warnings):
```sh
clang++ -std=gnu++17 -O2 -Wall -Wextra -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -Wno-ignored-pragmas \
  -I app/halo/proposal/halo-shim -I <staged>/vendor/Halo/src -I app/halo/port/host -I app/halo/port \
  -c app/halo/port/halo_system.cpp -o halo_system_host.o
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -std=gnu++17 -O2 \
  -Wall -Wextra -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -Wno-ignored-pragmas \
  -I app/halo/proposal/halo-shim -I <staged>/vendor/Halo/src -I app/halo/port \
  -c app/halo/port/halo_system.cpp -o halo_system_mips.o
```
Output: both commands exit 0, no warnings from `halo_system.cpp` (MIPS ELF MIPS32 rel2 static).

Functional host test (temp harness linking `halo_system.cpp` + `app/halo/port/host/hiby_display_host.c`,
fake sysfs dirs/temp prefs/fake clocks):
- battery reads 57 %, 3921 mV, Charging, usb online, vbus 4980 mV; 2 s cache verified
  (write 58 %/Discharging/offline, still old until +2 s); `halo_battery()` maps fields and never
  touches `axp_battery`;
- prefs put/get i32/string, HPRF magic, missing key false; survives `halo_system_shutdown()` +
  `halo_system_init()` (brightness 77 and idle 1000/2000/3000/30 restored);
- idle: 14999 ms active, 15000 dim to level 40 (host + sysfs file), 45000 off
  (`hiby_display_sleep(1)`, backlight 0, `display_is_on=false`), 105000 standby on battery;
  `activity()` returns previous STANDBY, wakes (`sleep(0)`, backlight 200, invalidate +1);
  USB online keeps OFF instead of STANDBY;
- display on/off and `halo_brightness(123)` update backend + sysfs; `halo_display_on(true)`
  invalidates and restores 123;
- `halo_sleep(1000)` + +1 s monotonic → `halo_system_tick` returns `HALO_WAKE_TIMER`,
  `halo_woke()` same, `halo_asleep()` false;
- clock: UTC 2026-01-01 → `"00:00"`, `"12:00 AM"`, `"2026-01-01"`, valid; 2023 → invalid.
Output: `host system test OK`.

Full port build/link (all 11 sources incl. core + input + UI + assets + real mips display):
```sh
./app/halo/port/build.sh all
```
Output:
```
build.sh: compiled 11 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
build.sh: compiled 11 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
```
(exit 0; only pre-existing `HALO_INLINE` macro warning from Halo.h/halo_draw.cpp).

## 5. Notes / open items for device bring-up

- Backlight values are written raw 0..255, matching `hiby_display_backlight()` and the task's
  measured contract. The stock player maps 0..100% to `trunc(x/100*241)+14`; if the owner wants
  that curve the mapping belongs in the UI slider / `halo_brightness()` (currently direct).
- `hiby_display_sleep(0)` defers lighting the backlight until after the next present; a host
  display stub has no `light_due`, so host tests check the backend level, while sysfs shows the
  new value only when the device backend lights after present.
- Real kernel suspend (`echo mem > /sys/power/state`) is intentionally not used in v1; standby
  is a pretend state with no audio/panel state change. Wake sources are touch/Power/key events
  via `halo_input`.
- `halo_system_set_realtime_sec` needs the device process to have permission (root hook); the
  call returns -1 if both `clock_settime` and `settimeofday` fail. `TZ` is set by the shim's
  `halo_clock_begin`.
- Core currently also has its own `sync_display_state()` calling `hiby_display_sleep(0/1)`;
  those calls are idempotent with `halo_system`'s transitions (verified in source). System ticks
  own the idle/hibernate display transitions and `halo_system_activity()` resets them.
- Audio is not in this module (no `halo_audio_*` definitions here); `app/halo/port/halo_hiby.cpp`
  provides the weak honest stubs unless another audio file lands.
