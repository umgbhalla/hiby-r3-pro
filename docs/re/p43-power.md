# p43-power — hiby_player power, battery, charge limits, sleep/standby, screen-off, auto-power-off, kx126 wake, AXP sysfs

Role: `p43-power`. Date: 2027-01-01. Static analysis only; no firmware, binary, device, adb, USB or network was run.

Inputs:
- `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player` (7,236,200 bytes; MIPS32r2 LE; stripped; `vaddr = file_offset + 0x400000` for text/rodata/data below `0xa70000`).
- Kernel symbols/strings/disassembly from `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (stock 2.2 kernel, 3.10.14).
- Cross-checks from sibling reports: `docs/re/k11-axp202.md`, `docs/re/k12-cw2015.md`, `docs/re/k14-keys.md`, `docs/re/k16-kx126.md`, `docs/re/p29-mainloop.md`, `docs/re/p30-ui-toolkit.md`, `docs/re/p32-fb-backend.md`, `docs/re/p33-touch-input.md`.
- Quick Ghidra 12.2 decompiles were made in the private project `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/p43-power/ghproj`.

Labels: **observed** = read directly from ELF/disassembly/string bytes; **inferred** = conclusion from control flow/constants; confidence noted where non-obvious.

---

## 1. Bottom line

- **Battery source.** `hiby_player` reads the standard `power_supply` class directly from sysfs. It locates a supply whose `/type` is `Battery`, preferring the directory literally named `battery` (CW2015) over AXP202's `axp_battery`; it also locates `USB` and `Mains` supplies. It caches status/voltage/capacity/online and also listens to `power_supply` uevents. **[observed, high]**
- **Charge limits.** `system_if` writes three sysfs files: `/sys/class/power_supply/usb/charge_control_limit_max`, `/sys/class/power_supply/usb/constant_charge_current_max`, `/sys/class/android_usb/android0/MaxPower`. Values depend on Android-USB gadget state, `/sys/class/power_supply/usb/online`, and settings `0x08` and `0x5f` (`dac_charge_disable` = "USB current limited"). Typical tuples are `(MaxPower, limit_max, current_max)` = `(500,500,500)`, `(500,0,1200)`, `(10,100,100)` or `(10,100,0)`. **[observed, high]**
- **Software timers run in the `system_lister` thread (`0x477700`, 10 ms loop, time from `0x4687e0` = `sysinfo.uptime` in seconds).** It implements (a) backlight/auto-screen-off idle timeout, (b) "Idle shutdown" power-save timer, (c) "Sleep shutdown" sleep timer, and (d) standby-to-RAM timer after screen-off. **[observed for fields/timers; exact naming inferred from UI strings/settings]** 
- **Idle shutdown / sleep timer hit** posts UI message `0x104` subcode 1/2; the UI opens `power_save_shutdown_timer` or `sleep_shutdown_timer` dialogs with a 9→0, 1 Hz countdown. Timeout, Sure, or closing at zero calls the shutdown path `0x43d600`, which ultimately makes the activity manager exit and the main cleanup execute `system("poweroff")` (`0x468900`). Cancel closes without shutdown. **[observed, high]**
- **Suspend-to-RAM** is a direct `system("echo mem > /sys/power/state")` in `0x46be80`, reached from the lister after the "standby" idle timeout or power-save timer. It turns the backlight/LCD off, prepares storage/WiFi/BT, and resumes with `/usr/bin/bt_resume` + backlight restore. **[observed, high]**
- **Screen-off** = backlight sysfs `0` + LCD `SET_SLEEP(1)` ioctl `0x80044620` (`0x469f20`); screen-on = `SET_SLEEP(0)` + `FBIOPAN_DISPLAY`, 100 ms wait, then restore cached brightness (`0x469ea0`). Brightness 0..100 maps to raw PWM `trunc(x/100*241)+14` (14..255). **[observed, high; fb side cross-checked in p32]**
- **Power key** (gpio-keys, GPIO63/KEY_POWER, wakeup-enabled) toggles screen off/on via the message handler `0x452b00`; long-press repeat counter >10 triggers the separate `system_if_reboot_machine` path `0x469fc0` (`system("reboot")`). **[observed; hold semantics inferred from p33]**
- **KX126 is neither a wake source nor used for wake gestures.** Kernel probe uses polling mode (`irq_enable=0`, see k16), suspend/resume only toggles KX126 reg `0x1a` bit7 (`0x80392288`/`0x80392228`), and `hiby_player` only uses `kx126-stepcnt`/`kx126-accel` sysfs attributes for step counting and 0/180° orientation. Only gpio-keys Power is wakeup-armed in the kernel drivers surveyed. **[observed, high]**
- **AXP sysfs.** `/sys/class/axppower/axppoweron_type` is provided by the kernel AXP battery driver (`axp_poweron_type_show` `0x8039e8c4`: `VBUS` if AXP reg0 bit0 set, else `KEY`), but the string in `hiby_player` (`0x9b7aa4`) has **no code reference** found — dead/leftover on this build. The real AXP sysfs controls used by the player are the `/sys/class/power_supply/usb/*` properties backed by `axp_usb_set_property` (`0x8039f168`) → AXP regs `0x30`/`0x33`. **[observed, high; matches k11/k12]**

---

## 2. Power supply reads (system_if, `0x6fe..`/`0x6ff..`)

Initialisation is called from `system_if` init (`0x6fe4e0`, invoked by `0x476e94`; see p29) → `0x6ffb40`:

- Scans `/sys/class/power_supply` (`0x9b78ec`), reads each child's `type` file (`"%s/%s/type"`, `0x9b7904`), and stores directory names:
  - `0xad8ebc` = **battery** name: matches type `Battery`; if a directory is literally named `battery` (matching the lowercase comparison at `0x6fed88`) it is preferred over other `Battery` supplies, so on stock kernels this selects CW2015's `battery` supply rather than AXP202's `axp_battery`. **[observed, high]**
  - `0xad8ec4` = **USB** name (type string `USB` at `0x9b7920`).
  - `0xad8ec0` = **Mains** name (type string `Mains` at `0x9b7924`).
- Reads initial cached values and registers callback `0x6fefe0` for uevent class `power_supply` (`0x9b7a94`) via `0x6fe3e0`; sets init flag `0x11b701c = 1`.
- Helpers:
  - `0x6fc900`: read text file into buffer (trims trailing newline, NUL-terminates).
  - `0x6fc9e0`: read + `strtol` integer file (requires only whitespace/newline after digits).
  - `0x6fcb20`: write integer as decimal + NUL via `0x6fca80` (open/write).
  - `0x6fe320`: `substr-after-key` parser used on uevent text.
  - `0x6fd4a0` → `0x6fcde0(&DAT_009b74b4, msg, len)`: send a system message (e.g. `CHARGE:USB_INSTD`).
  - `0x468580`: `system_if` log helper (`"%s"` with tag `system_if` at `0x935d14`).

### 2.1 Lazy getters and caches

Global cache block starts at `0x11b701c` (`+0x00` init flag, `+0x04` status, `+0x08` voltage, `+0x0c` capacity, `+0x10` AC-online, `+0x14` USB-online):

| Function | File read | Validation / return | Cache |
|---|---|---|---|
| `0x6ff500` | `"%s/%s/capacity"` (`0x9b79f8`) | -1 if read error or `>100` | — |
| `0x6ff580` | wraps `0x6ff500` if init flag 0 | returns capacity | `0x11b7028` |
| `0x6ff5e0` | `"%s/%s/voltage_now"` (`0x9b7a08`) | -1 if error or `>5,000,000` (µV) | — |
| `0x6ff660` | wraps `0x6ff5e0` | stores voltage | `0x11b7024` |
| `0x6ff6a0` | `"%s/%s/status"` (`0x9b7a1c`) | `Charging`→1, `Full`→4, `Not charging`→2, `Discharging`→3, other/error→0 (logs unknown) | — |
| `0x6ff920` | wraps `0x6ff6a0` if init flag 0 | returns status enum | `0x11b7020` |
| `0x6ff980` | `"%s/%s/online"` (`0x9b7a50`) using `0xad8ec0` | valid values `0..2`, else -1 | — |
| `0x6ffa00` | wraps `0x6ff980` | **AC/Mains online** | `0x11b702c` |
| `0x6ffa60` | same path using `0xad8ec4` | valid `0..2`, else -1 | — |
| `0x6ffae0` | wraps `0x6ffa60` | **USB online** | `0x11b7030` |

`0x46a040(&charging,&full)` calls `0x6ff920`; status `1` (Charging) sets `charging=1`, status `4` (Full) sets `full=1`, else both 0. **[observed, high]**
`0x46a0c0(&capacity)` calls `0x6ff580`; stores raw capacity at `*out` and returns bucket: `<20→0`, `<40→1`, `<60→2`, `<80→3`, `<100→4`, else `5`; negative/invalid writes `100` and returns `5`. **[observed, high]**
`0x46a160(&ac_online,&usb_online)` calls `0x6ffa00` and `0x6ffae0`. **[observed, high]**

### 2.2 Uevent handler `0x6fefe0`

Registered for uevents whose subsystem name is `power_supply`; parses `KEY=` lines using `0x6fe320`:

- `POWER_SUPPLY_NAME=` (`0x9b792c`):
  - matches `0xad8ebc` (battery): reads `POWER_SUPPLY_STATUS=` (`0x9b7940`), `POWER_SUPPLY_VOLTAGE_NOW=` (`0x9b7958`), `POWER_SUPPLY_CAPACITY=` (`0x9b7974`); updates `0x11b7020` (status enum), `0x11b7024` (`strtol` µV), `0x11b7028` (`strtol` %).
  - matches `0xad8ec4` (USB): reads `POWER_SUPPLY_ONLINE=` (`0x9b79bc`), tests for exact `"1"`; on 0→1 sends `CHARGE:USB_INSTD` (`0x9b79d4`), on 1→0 sends `CHARGE:USB_RMVD` (`0x9b79e8`); updates `0x11b7030`.
  - matches `0xad8ec0` (Mains/AC): same online test; on 0→1 sends `CHARGE:AC_INSTD` (`0x939338`), on 1→0 sends `CHARGE:AC_RMVD` (`0x939348`); updates `0x11b702c`.
- Note: `0x6ff980`/`0x6ffa60` read the `online` files directly; the handler keeps the same cache variables updated from uevents. **[observed, high]**

### 2.3 Consumers of battery state

- `system_lister` (`0x477700`) calls `0x46a040` at the top of each loop (`0x4777a0`) and keeps `+0x5c` = charging, `+0x60` = full; `0x46a0c0` updates `+0x70` = raw capacity (`%`) and `+0x74` = bucket (`0..5`). Get params 11/12 expose charging; 14/15 expose raw capacity / bucket. **[observed, high]**
- `system_lister` also polls AC/USB online (`0x46a160`) at `0x477a78`: while either is online it skips the battery-only standby-suspend path; while on battery it additionally checks `0x46d9c0` → `0x7020c0` which returns the cached contents of `/sys/devices/platform/jz-dwc2/dwc2/otg_id` (loaded by `0x7020e0`, cache `0x11c3aa4`). Standby evaluation runs only when both online flags are not 1 and this `otg_id` value is 0. **[observed; OTG-ID semantics inferred from path]**
- Charge-screen activity `lg_activity_charge` (`0x51fa40` / `0x51ff40`, name at `0x92d300`): on show it posts `lg_activity_charge`, calls `system_lister_set_param(6,0)` and `set_param(10,0)` (disabling idle-shutdown and sleep timers), and sets `param 1 = 1`, `param 2 = 5` (backlight timer on with a 5 s timeout). **[observed, high]**
- Charge LED: `0x469da0(index)` logs state, builds a shell command (`file="/sys/bus/i2c/devices/i2c-2/2-0030/led_pattern"; if [ -f ${file} ]; then echo %d > ${file}; fi`, string at `0x935d84`) and runs it via `0x469780`; index `0..9`, invalid returns -1. The lister computes the LED pattern index from charging/full/battery bucket/player state; `0x469ea0`/`0x469f20` gate backlight changes during PM suspend via `0xa967f0` and log `Discard backlight on/off message` (`0x935e04`/`0x935e24`). **[observed]**

---

## 3. Charge limits (system_if)

### 3.1 Writer `0x469ae0`

`0x469ae0(a0=max_power, a1=limit_max, a2=current_max)`:

1. Reads existing integers from:
   - `/sys/class/android_usb/android0/MaxPower` (`0x935c78`)
   - `/sys/class/power_supply/usb/charge_control_limit_max` (`0x935ca4`)
   - `/sys/class/power_supply/usb/constant_charge_current_max` (`0x935cdc`)
2. Logs `"%d:set max_power=%d,limit_max=%d current_max=%d\n"` (`0x935d20`, line `0xf91`) with the three requested values.
3. Writes only files whose current integer differs, using `0x6fcb20` decimal writer. **[observed, high]**

No callers are direct `jal`/`j` targets; it is tail-called from `0x46e4a0` (at `0x46e4c8`/`0x46e4d8`) and from `0x46e820` (`0x46e86c`, `0x46e890`, `0x46e8a4`). **[observed]**

### 3.2 Policy `0x46e820` and `0x46e4a0`

`0x46e6c0()` reads `/sys/class/android_usb/android0/state` (`0x936d20`) and returns 1 for `CONFIGURED`, 2 for `CONNECTED` (log format `"usb %s\n"` at `0x936d48`; strings `0x936d50`/`0x936d5c`), else 0.
`0x46e660()` reads `/sys/class/power_supply/usb/online` (`0x936cec`), logs `"usb online %d"` (`0x936d10`).
`0x46e820()` policy (observed, high):

```
state = 0x46e6c0()
if state == 0:                         # USB gadget not configured
    if 0x46e660() == 1:                 # usb online (charger)
        0x469ae0(500, 0, 1200)
    else:
        0x469ae0(10, 100, 0)
elif state in (1, 2):                   # CONFIGURED / CONNECTED
    if setting_get(8) != 0 or setting_get(0x5f) != 1:
        0x469ae0(500, 500, 500)
    else:                               # dac_charge_disable == 1 ("USB current limited")
        0x469ae0(10, 100, 0)
```

`0x46e4a0()` policy:
```
if setting_get(0x5f) == 1: 0x469ae0(10,100,0)   # dac_charge_disable
else:                      0x469ae0(10,100,100)
```
- Setting `0x5f` is confirmed as `dac_charge_disable` by `0x423c68`/string `"sys->dac_charge_disable=%d"` at `0x92aa7c` and the UI key `dac_charge_disable` (`0x95401c`; English label `"USB current limited"` in `sys_set.ini`). **[observed, high]**
- Setting `0x08` is read here but its key name was not mapped; it forces the 500/500/500 branch when non-zero. **[observed read; name unknown]**
- `0x46e820` is called from lister startup (`0x477a40`, once when its type-change cache `+0xd0` differs from `0x46ec00()==1`) and from the 500 ms post-INSERT timer callback `0x478cc0`, which then deletes timer `0x1d`. **[observed]**
- `0x46e4a0` is called from the `CHARGE_REMOVE_MSG` branch at `0x479ec8`. **[observed]**

### 3.3 Charger insert/remove event handling (UI message side)

- `CHARGE_INSERT_MSG` (`0x9390a0`, ref `0x479efc`) schedules a one-shot `lg_timer` id `0x1d`, 500 ms, callback `0x478cc0` (`0x474ee0`), logs, calls `0x439cc0`, and wakes/opens the screen via `0x43cba0`. After 500 ms, `0x478cc0` runs `0x46e820` and deletes timer `0x1d`. **[observed, high]**
- `CHARGE_REMOVE_MSG` (`0x9390b4`, ref `0x479ea0`) calls timer helper `0x474ce0(0x1d)` (cancel pending insert callback), runs `0x46e4a0`, and wakes the screen via `0x43cba0`. **[observed, high]**
- The `system_if` lister/UI menu itself is in the message thread (`lg_message_thread`, p29). **[observed]**

### 3.4 Kernel side (cross-reference)

AXP202 `usb` power_supply implements the two writable properties in k11:
- `constant_charge_current_max` = property `0x1c` → `axp_usb_set_property` `0x8039f168` at `0x8039f1c8` calls `axp_set_chargecurrent` (`0x8039e928`), which manipulates AXP reg `0x33` bit7 (charge enable) and bits3:0 (300..1800 mA step 100; other values only toggle enable).
- `charge_control_limit_max` = property `0x20` → maps 0/100/500 mA to `axp_usb_curlim` (`0x8039f044`) which writes AXP reg `0x30` bits1:0 (`00=900`, `01=500`, `10=100`, `11=0 mA`).
- `MaxPower` is the android_usb gadget attribute (kernel attributes `MaxPower_show` `0x80369b58` / `MaxPower_store` `0x8036a270`); consumers should treat it as gadget-descriptor/charging-request state, not a PMIC register. **[observed by symbol; exact kernel subdriver inferred]**
- The actual PMIC charge current configured at boot is 1000 mA from board pdata `0x80698174` (k11); player writes override it while running. **[observed in k11]**

---

## 4. Sleep, standby, auto-power-off and idle timers

### 4.1 `system_lister` context and timebase

`0x478900` → `0x4782e0` allocates a 0xdc-byte context at global `0x1193900`, creates 3 mutexes, initialises fields, and starts thread `0x477700` with stack 0x20000; thread name `system_lister` (`0x468240`, string `0x938ae8`). It loops with `0x468420(10)` = `usleep(10 ms)`. **[observed; matches p29]**

Timebase: `0x4687e0` calls `sysinfo(&buf)` and returns the first word (`buf.uptime`), i.e. **seconds**, not milliseconds (this corrects the "ms" wording in p29). All lister accumulators/timeouts are therefore in seconds; settings in minutes are multiplied by 60 when applied (`0x422a60`, `sll 6 - sll 2 = *60`). **[observed, high]**

Context fields (from `0x4787c0`/`0x478620` switch tables and disassembly):

| Field | Set/Get param | Meaning | Initial value |
|---|---|---|---|
| `+0x1c` | set 4 / get 4 | **Idle-shutdown timeout** (s) | 0 |
| `+0x20` | set 5 / get 5 | Idle-shutdown accumulator (s) | 0 |
| `+0x24` | set 6 / get 6 | Idle-shutdown enable | 0 |
| `+0x2c` | set 7 / get 7 | **Sleep timer timeout** (s) | 0 |
| `+0x30` | set 8 / get 8 | Sleep timer accumulator (s) | 0 |
| `+0x34` | set 10 / get 10 | Sleep timer enable | 0 |
| `+0x38` | set 1 / get 1 | Backlight timer enable | 1 |
| `+0x40` | set 2 / get 2 | **Backlight timeout** (s) | 0 |
| `+0x44` | set 3 / get 3 | Backlight accumulator (s) | 0 |
| `+0x5c` / `+0x60` | get 11/12 / — | battery charging / full flags | refreshed |
| `+0x70` / `+0x74` | get 14/15 / — | raw capacity % / bucket 0..5 | refreshed |
| `+0x98` | set 16 / get 16 | **Standby timeout** (s) | `0x3c` = 60 |
| `+0x9c` | set 17 / get 17 | Standby accumulator (s) | 0 |
| `+0xa0` | set 18 / get 18 | Standby enable (likely UI "Standby" switch) | 1 |
| `+0xa4` | set 19 / get 19 | auxiliary flag | 1 |
| `+0xb8` | set 20 | idle-guard flag | 0 |
| `+0xac` | set 21 | auxiliary value | 0 |

Get param 9 returns remaining sleep time `+0x2c - +0x30`; get param 13 returns `(+0x2c > 0)`. **[observed, high; semantic names inferred from UI strings]**

### 4.2 Settings → lister mapping (`0x422a60`, called at startup `0x476ffc`)

`0x422a60()` applies the settings object `DAT_00ae6470` to lister params:

- `param 2` (backlight timeout +0x40) ← `settings[+0x10]`
- `param 1` (backlight enable +0x38) ← `settings[+0x3d4]`
- `param 4` (idle shutdown timeout +0x1c) ← `settings[+0x14] * 60`
- `param 6` (idle shutdown enable +0x24) ← `settings[+0x26c]`
- `param 7` (sleep timer timeout +0x2c) ← `settings[+0x0c] * 60`
- `param 10` (sleep timer enable +0x34) ← `settings[+0x270]` (see note)

UI setters observed in the settings dialogs:
- Brightness: setting id `0x0d`, value = slider+1 (`0x4c2cac`) → applied to backlight via `0x422dbc`/`0x4236dc` → `0x469d80` → `0x469940`.
- Backlight time dialog: toggle setting id `0x0e` (`0x4c2560`, toggles boolean) and slider setting id `0x0f` (`0x4c27cc`, value = slider+10); display at `0x4c26a0` uses get(0x0f). Dialog strings `settings_bkl_time*` (`0x9542a0..0x954353`).
- Idle shutdown dialog: toggle setting id `0x0b` (`0x4c313c`) and slider setting id `0x0c` (`0x4c336c`, value = slider+1); label `%d(min)` (`0x95444c`), so powersave time is stored in minutes. (`settings_powersave_time*` at `0x9543d0..0x954474`.)
- Sleep timer dialog: toggle setting id `0x09` (`0x4c3f80` toggles get(9), calls set(9, !=1)); slider setting id `0x0a` (`0x4c4020`, value = `(int)(slider*115.0)+5` → **5..120 minutes**); remaining-time label fetched via get_param(9) (`0x4c3818`). (`settings_sleep_time*` at `0x95448c..0x954538`.) **[observed, high]**
- Note: `0x422a60` explicitly writes `settings[+0x270] = 0` immediately before passing it as `param 10`; this means the startup apply passes sleep-timer enable 0. Whether another path re-applies `param 10` after the sleep switch is toggled was not traced; the charge activity also sets param 10=0. Treat live re-apply of changed timer settings as an open question. **[observed code; implication open]**
- Settings keys in the English `sys_set.ini`: `bkl_time` = "Backlight time", `powersave_switch` = "Idle shutdown", `powersave_time` = "Idle timer", `sleep_switch` = "Sleep shutdown", `sleep_time` = "Sleep timer", `standby` = "Standby", `dac_charge_disable` = "USB current limited". **[observed files]**

### 4.3 Timeout functions

- **Backlight/auto-screen-off timer** (in lister main body `0x477bf4..0x477c68`):
  - Conditions: `0x478da0()==0` (no pending async events 8..18), `+0x40 > 0`, `0x4dedc0()!=0` (main activity running), `+0x38 != 0`, `0x457100()==0` (no active flag slots), and elapsed >0.
  - Accumulates elapsed seconds into `+0x44`; when `>= +0x40`, resets `+0x44 = 0` and calls `0x43cc00()` (screen off). **[observed, high]**
- **Power-save/idle timer** `0x477440(handle)`:
  - Requires `+0x1c > 0` and `+0x24 != 0`; checks idle guards: `0x475c00()`, `0x42be20()`, `0x4dedc0()`, `0x478d60()`, `0x478da0()`, `0x47b600()`, `0x449280(0) != 1`, `0x4447e0()`, `handle+0xb8 != 1`, `0x457100()`. If any guard is busy, resets accumulator `+0x20 = 0` and returns 0.
  - Otherwise accumulates `now - last` (seconds) into `+0x20`; when `>= +0x1c`, logs `system_lister_power_saving` (`0x938b24`) and returns **1**. **[observed, high]**
- **Sleep timer** `0x4773a0(handle)`:
  - Requires `+0x2c > 0` and `+0x34 != 0`; accumulates into `+0x30`; when `>= +0x2c`, logs `system_lister_sleeping` (`0x938b0c`) and returns **2**. **[observed, high]**
- **Standby-to-suspend timer** (battery path `0x477db8..0x477e84`):
  - Only evaluated when AC and USB online are both not 1 and `otg_id` is 0; requires `+0xa0 != 0`, `+0x98 > 0` (default 60 s), and all idle guards clear. Crucially `0x46a020()` returns 1 while the backlight is **on**; if the backlight is on, the code jumps to `0x477e10` (no accumulation). Thus standby accumulation (`+0x9c`) only runs while the screen is already off. When `+0x9c >= +0x98`, it logs `"the standby time has reached"` (`0x938b5c`), returns 1, then the lister logs `"before system_lister_do_sleep"` (`0x938b7c`), calls `0x46be80()` (suspend), resets accumulators/timestamps, and logs `"after system_lister_do_sleep"` (`0x938b9c`). **[observed, high; inferred that this is the standby feature]**
- **Timer dispatch in lister** (`0x477ab4..0x477ae8`): calls `0x4773a0` (returns 2) and `0x477440` (returns 1); `fp = sleep_ret | powersave_ret`:
  - `fp == 1` → `0x475900(0x104, 1, 0)` (idle-shutdown dialog)
  - `fp == 2` → `0x475900(0x104, 2, 0)` (sleep-timer dialog)
  - otherwise loops/sleeps 10 ms. On the battery path, the standby timer is OR'd into the same flag and, if nonzero without `fp`, calls `0x46be80()` directly. **[observed, high]**

### 4.4 Shutdown dialogs (`0x104` subcode 1/2)

`0x475900(id, a1, a2)` builds a 20-byte message and posts it to the UI queue (`0x451cc0`). The handler at `0x454e00` reads `type = *(msg+8)`:

- **type 1** → calls `0x43cba0()` (wake screen), `system_lister_set_param(5, 0)` (reset idle accumulator), creates dialog **`power_save_shutdown_timer`** via `0x4c8ec0` (`0x954c08`, layout `theme*/dialog/power_save_shutdown_timer.dlg`, warning text key `power_shutdown` = "Power saving timeout shutdown").
- **type 2** → calls `0x43cba0()` (wake screen), `set_param(8, 0)` (reset sleep accumulator), creates dialog **`sleep_shutdown_timer`** via `0x4c94e0` (`0x954ca8`, layout `sleep_shutdown_timer.dlg`, warning text key `sleep_shutdown` = "Sleep timer reached.  Shut down?").
- Both dialogs allocate a 4-byte countdown state initialised to **9** and arm a 1 Hz timer (`0x47e8c0(obj, 2, 1000)`):
  - **Tick callback** (`0x4c8a60` / `0x4c8fc0`): if count `< 1`, send close event `1` (`0x47e8c0(obj,1)`); else format the count into the dialog's time text field and decrement. Display sequence 9…1, then close on the next second (~10 s total).
  - **Close callback** (`0x4c8ba0` / `0x4c9100`): if count `< 1`, call `0x43d600()` (shutdown sequence); otherwise just free state. Closing at zero is therefore a poweroff.
  - **Buttons**: power-save `save_timer_tv_sure` (`0x954b94`) handler `0x4c8d80` sets count=0 then closes → shutdown; `save_timer_tv_cancel` (`0x954ba8`) handler `0x4c8e20` closes without setting count → no shutdown. Sleep `sleep_timer_tv_sure` (`0x954c58`) handler `0x4c9460` calls shared `0x4c9300(..., param4=1)` which sets count=0 on press; `sleep_timer_tv_cancel` (`0x954c6c`) handler `0x4c93e0` calls `0x4c9300(..., param4=0)` (no shutdown). **[observed, high; button name mapping from layout string refs]**

### 4.5 Shutdown path and `system("poweroff")`

`0x43d600()` (activity-manager shutdown request):

1. `0x422b80(0x68, 0)` (settings setter; key unknown), `0x435d80(4)`, `0x469ea0()` (screen on), `0x46c6e0(0)` (system `hcitool ... 0x08 0x000A 00` command, i.e. BT scan/off), `0x4499e0()` (stop/close player; waits up to 31×100 ms for `*(0xb91bc4+0x298)`), `0x468420(1000)` (1 s), `0x4deee0()` (signal main activity to exit/wait).
2. Calls `0x43d580()`: formats `"/mnt/sd_0/%s"`-style path via `"%sota"` with `"/mnt/sd_0/"` → **`/mnt/sd_0/ota`**. If that file exists (`access==0`), logs `lg_test_program start` (`0x92d500`) and **`system("/mnt/sd_0/ota")`**; this is an arbitrary SD-card executable hook run as root on shutdown. **[observed, high; security-relevant]**
3. If `/mnt/sd_0/ota` does not exist: sets `DAT_00ae8324=1` and `*(DAT_00ae8318+0x134)=1`, logs `lg_power_off` (`0x92d518`).
4. `0x43d6e0` (activity manager loop) polls those flags and returns.
5. Main cleanup path (p29 §4) calls `0x468900()`: `0x469720()`, `0x43dc60()`, **`system("poweroff")`** (string `0x9356a8`). Then `killall hiby_player.sh` etc. **[observed; matches p29]**

Reboot path (separate): `0x469fc0()` sets setting `0x3c = 1`, logs `system_if_reboot_machine` (`0x937444`), turns screen off via `0x469f20()`, and executes **`system("reboot")`** (`0x935e44`). It is called only by the power-key event handler `0x452b00` when the long-press counter exceeds 10 (`0x452c3c`). **[observed, high]**

Low-battery dialogs: layouts `power_low.dlg` and `power_low_off.dlg` exist (`theme1/theme2`), language keys `power_low`, `please_charge`, `power_exhaust`, `shutdowning` exist in `system_ui.ini`, and the compiled dialog descriptor table at `0xa96908` contains `power_low.dlg`/`vg_dialog_power_low` (`p30`). However, no direct code reference to the `power_low`/`vg_dialog_power_low` strings or descriptor entry was found by Ghidra reference analysis or LUI/ADDIU scan, and no low-battery auto-shutdown call site was established; lister's `<20%` bucket only feeds the LED/topbar state. Treat low-battery auto-poweroff as **unconfirmed** in `hiby_player`. **[observed strings/layouts; trigger inference open]**

### 4.6 Suspend-to-RAM (`system("echo mem > /sys/power/state")`)

`0x46be80()` — called from lister `0x477e3c` when the standby/power-save path decides to suspend:

1. Logs `PM: sleep` (`0x936278`); locks a global mutex/ref (`0xa967e8`, created by `0x468360`; `0x4683a0`/`0x4683c0` lock/unlock).
2. `0x46bc20()` **early suspend**:
   - logs `PM: early suspend` (`0x93622c`);
   - calls `0x469f20()` (backlight 0 + LCD `SET_SLEEP(1)`), sets `DAT_00a967f0 = 1` (PM-suspend flag that makes `0x469ea0`/`0x469f20` discard later backlight on/off requests with the log strings at `0x935e04`/`0x935e24`);
   - checks mounted storage via `0x46b8c0` (`sdcard0`/`sdcard1` strings at `0x92e050`/`0x92e058`), logs `PM: sd0_msg %s` with `normal`/`discard` (`0x936240`, `0x93621c`, `0x936224`);
   - if WiFi/BT state helpers report active, calls `0x46a5e0`/`0x46b300` (WiFi/BT suspend-off hooks; log strings near `0x937538`/`0x9376d8`) and waits up to 11×100 ms for completion;
   - executes `system("/usr/bin/bt_suspend")` (`0x936250`).
3. Logs `PM: suspend` (`0x936284`), executes **`system("echo mem > /sys/power/state")`** (`0x936294`). This blocks until Linux resumes.
4. Logs `PM: resume` (`0x9362b0`), calls `0x478240()` to reset lister idle/sleep/standby accumulators and refresh battery bucket, logs `PM: late resume` (`0x9362bc`).
5. `0x46bd80()` **late resume**:
   - clears `DAT_00a967f0=0`, calls `0x469ea0()` (restore screen/brightness), executes `system("/usr/bin/bt_resume")` (`0x936264`);
   - handles SD card/BT/WiFi state restoration (`0x46b8c0`, `0x46b280`, `0x46a5a0`; settings `0x33`/`0x23` queried via `0x423920`);
   - logs `PM: sleep out` (`0x9362d0`).
6. Unlocks/refcounts and returns. **[all observed from `0x46be80`, `0x46bc20`, `0x46bd80` decompiles]**

Wake source: kernel `gpio-keys` Power (GPIO63, KEY_POWER 116) has `wakeup=1`, `device_init_wakeup(...,true)`, and suspend/resume arms `irq_set_irq_wake` for it (k14). KX126 has no `device_init_wakeup`/IRQ wake path (k16 + our probe scan; only `wake_up_process` call, polling mode). **[observed, high]**

---

## 5. Screen-off / backlight / brightness

- **Brightness setter `0x469940(level_0_100)`**:
  - copies the path `/sys/class/backlight/pwm-backlight.0/brightness` (`0x935be0`) to a stack buffer;
  - computes raw PWM = `trunc((float)level / 100.0 * 241.0) + 0xe` (level 0→14, 100→255);
  - compares with `DAT_00b924f8` then writes decimal text via `0x6fcb20`; stores `DAT_00b924f8 = level`. **[observed, high; matches p32]**
- **Screen-off `0x469f20()`**: if `DAT_00b924ec == 1` (already off) return; if `DAT_00a967f0 != 0` log `Discard backlight off message` and return; otherwise write `0` to the brightness sysfs path, call `0x467ee0()` → `hgl_hw_fb_suspend` `0x474a60` (ioctl `0x80044620` = `SET_SLEEP(1)`, LCD suspend), set `DAT_00b924ec = 1`. **[observed, high; fb path cross-checked p32]**
- **Screen-on `0x469ea0()`**: if `DAT_00b924ec == 0` return; if `DAT_00a967f0 != 0` log `Discard backlight on message` and return; otherwise call `0x467f00()` → `hgl_hw_fb_resume` `0x474960` (`SET_SLEEP(0)` then `FBIOPAN_DISPLAY`), sleep 100 ms (`0x468420(100)`), restore cached brightness via `0x469940(DAT_00b924f8)`, set `DAT_00b924ec = 0`. **[observed, high]**
- `0x46a020()` returns `1` when `DAT_00b924ec < 1` (backlight on), `0` when off. It is used as "screen off?" gate throughout lister and key handling. **[observed, high]**
- **Screen-off entry `0x43cc00()`**: returns if `0x46a020()==0` (already off). If setting `0x4a != 0` and `0x4dedc0()!=0` posts message `0x151` (`0x4759a0`); calls `0x469f20()` (backlight 0 + LCD suspend); arms `lg_timer` id `0x19`, 3000 ms, callback `0x438dc0` (`0x474ee0`). `0x438dc0` clears `DAT_00a95054` and deletes timer `0x19`. **[observed, high]**
- **Screen-on/wake entry `0x43cba0()`**: if backlight already on, just sets `DAT_00a95054=1`; if off, deletes timer `0x19` (`0x475040`), posts message `0x134` (`0x4759a0`), calls `0x424200()`, sets `DAT_00a95054=1`. Called from CHARGE_INSERT/REMOVE_MSG, message `0x104` handler, `lg_activity_charge`/other UI wake events, and power-key toggle. **[observed, high]**
- **Power-key handler `0x452b00`** (per-view message dispatch table at `0x931cb4`: ids 1..4 → `0x452b00`, id `0x134` → `0x453fe0`; see p33):
  - input message carries `{+4 type, +8 key bitmask, +0x10 timestamp}`;
  - if `type == 2` and flag `0xb92058 == 0` and key bitmask == `0x4000` (KEY_POWER bit from gpio-keys table, p33): if backlight off (`0x46a020()==0`) calls `0x43cba0()` (wake), else calls `0x43cc00()` (screen off). If flag was set, clears it.
  - if `type` is 2..4 and key mask == `0x4000`: sets `0xb92058=1`, increments `0xb9205c`; when `>10`, clears counter and calls `0x469fc0()` (reboot). **[observed; long-press interpretation inferred from p33]**
- **Lister backlight timeout** decides auto screen-off using params 1/2/3 (enable, timeout seconds, accumulator) as described in §4.3. UI setting names are `bkl_time`/backlight-time dialog (ids 0x0e/0x0f). **[observed]**
- Other screen-off call sites of `0x43cc00`: `0x453fb0` (UI action) and `0x477c5c` (timer path); `0x469f20` is also called by `0x43cc40`/`0x469ff0` (reboot path) and suspend early path. **[observed call graph]**

---

## 6. KX126 in `hiby_player` and "wake" conclusion

- **Device discovery**: `0x46d1c0` scans `/dev/input` entries matching `event*`, opens them with `openat64` and `ioctl(fd, 0x41004506, namebuf)` (EVIOCGNAME 0x41004506), matching name `kx126-stepcnt` (`0x93691c`) and storing the numeric suffix after `event` into `0xa96854`. An equivalent scanner named `kx126-accel` (`0x9369b0`) at `0x46d6c0`/0x46d6a0 stores the accel input number in `0xa9685c`. **[observed, high]**
- **Step-counter sysfs**:
  - `0x46d3e0(value)` writes `/sys/class/input/input%s/stepcnt_enable` (`0x93692c`) via `0x6fcb20`.
  - `0x46d460()` reads `/sys/class/input/input%s/stepcnt_steps` (`0x936954`).
  - `0x46d4c0()` logs and writes `/sys/class/input/input%s/stepcnt_clear` (`0x93697c`) = 1.
  - `0x46d520()` reads `/data/step` (`0x9369a4`); `0x46d580()` sums saved + hardware steps and writes back `/data/step`; `0x46d620()` clears hardware count and zeroes `/data/step` (and resets cached total `0xa96858=-1`).
  - Step UI/helper `0x4775a0` uses settings ids `0x49`/`0x59` and date formatting (`%d%02d%02d` / `%d-%02d-%02d`) for daily rollover bookkeeping; it calls `0x46d620`/`0x46d580`/`0x46d520`. **[observed; exact daily-rollover semantics not fully traced]**
- **Accelerometer sysfs**:
  - `0x46d8c0(value)` writes `/sys/class/input/input%s/enable` (`0x9369bc`) for `kx126-accel`; called from settings apply at `0x42376c` (likely rotation setting). **[observed]**
  - `0x46d940()` reads `/sys/class/input/input%s/orientation_status` (`0x9369dc`) for `kx126-accel`. The lister polls it every 30 iterations (counter `+0xc4` initialised 30; each loop sleeps ≥10 ms, so nominally ~300 ms+), and when the value changes posts UI message `0x153` (`0x4759a0`) so screen rotation 0/180 can update. **[observed, high]**
  - `0x46d9c0` is **not** KX126: it wraps `0x7020c0`, which returns the `otg_id` file value described in §2.3. **[observed]**
- **Wake**: no userspace code configures KX126 as a wake source; there is no wake/tap/double-tap sysfs use. Kernel: `kx126_probe` (`0x803926c8`) uses polling mode (`pdata+0x18==0`, so GPIO59/IRQ not requested), has no `device_init_wakeup`/`enable_irq_wake`; `kx126_resume` (`0x80392228`) clears reg `0x1a` bit7 (0x80) and `kx126_suspend` (`0x80392288`) sets it. Therefore **KX126 cannot wake the R3 Pro from `echo mem` suspend on stock 2.2**; only the gpio-keys Power key is wakeup-armed in the drivers surveyed. **[observed, high; matches k16/k14]**

---

## 7. AXP sysfs / PMIC userspace interfaces

- **`/sys/class/axppower/axppoweron_type`**: string at `0x9b7aa4` in `hiby_player`; Ghidra reference analysis and LUI/ADDIU scan found **no code references** (dead/leftover string in this build). Kernel provider: class `axppower` (created in `axp_battery_probe`, k11) includes `axp_poweron_type_show` `0x8039e8c4` which reads AXP register `0x00` bit0 via `axp_read` and returns `"VBUS"` (`0x8066e04c`) if set, else `"KEY"` (`0x80668b98`); attrs list created by `axp_charger_create_attrs` `0x8039f500` includes `chgmillicur`, `chgmilliearcur`, `chgmillisuscur`, `chgmilliclscur`, `axpdebug`, `axpreg`, `axpregs`, `axppoweron_type`. `axp_poweron_type_show` has no newline format string; actual sysfs read content is the literal `VBUS`/`KEY` via `sprintf`. **[observed from kernel + k11; dead-string conclusion for player high]**
- **`/sys/class/power_supply/usb/charge_control_limit_max`** → AXP power_supply property `0x20`; `axp_usb_set_property` (`0x8039f168`) accepts 0/100/500 mA (default 500) and calls `axp_usb_curlim` (`0x8039f044`), which writes AXP reg `0x30` bits1:0 (`00=900`, `01=500`, `10=100`, `11=0`; returns 0 for other values). **[observed; k11]**
- **`/sys/class/power_supply/usb/constant_charge_current_max`** → property `0x1c`; `axp_usb_set_property` calls `axp_set_chargecurrent` (`0x8039e928`): arg 0 clears reg `0x33` bit7; nonzero sets bit7; 300..1800 mA maps to `(mA-201)/100` in reg `0x33` bits3:0; values outside that range (e.g. 100) do not update the current field. **[observed; k11]**
- **`/sys/class/power_supply/usb/online`**: read by `0x46e660` and `0x6ffa60`; AXP USB `get_property` `0x8039e0fc` supplies present/online/voltage/current; CW2015 separately reads this + `constant_charge_current_max` to compute charge status (k12). **[observed; k11/k12]**
- **Battery sysfs used by player**: `battery/capacity`, `voltage_now`, `status` (CW2015 `battery` supply selected by name; AXP supplies are `axp_battery`, `ac`, `usb`). CW2015/ AXP ownership and in-kernel behavior are detailed in k12/k11. **[observed]**
- **`/sys/class/android_usb/android0/MaxPower`**: written by `0x469ae0`; part of android_usb gadget class (kernel symbols `MaxPower_show` `0x80369b58`, `MaxPower_store` `0x8036a270` near android_usb; exact binding inferred). **[observed write; kernel mapping inferred]**
- **`MAXPower` and `charge_control_limit_max` values are raw integers written as decimal text plus NUL (via `0x6fcb20`); no unit conversion in player.** **[observed]**

---

## 8. Evidence index (quick lookup)

| Address / string | Meaning | Evidence |
|---|---|---|
| `0x6ffb40` | power_supply init: scan dir, warm caches, register uevent handler, set init flag | decompiled |
| `0x6feca0` | scan `/sys/class/power_supply` `/type`, choose battery (prefer dir `battery`), USB, Mains | decompiled |
| `0x6fefe0` | `power_supply` uevent parser + CHARGE:USB/AC INSTD/RMVD events | decompiled |
| `0x6ff500/580/5e0/660/6a0/920/980/6ffa00/6ffa60/6ffae0` | battery capacity/voltage/status/AC/USB online getters/caches | decompiled |
| `0x935c78/0x935ca4/0x935cdc` | MaxPower / charge_control_limit_max / constant_charge_current_max paths | rodata |
| `0x935d20` | log `"%d:set max_power=%d,limit_max=%d current_max=%d"` | rodata |
| `0x469ae0` | charge-limit writer (read-compare-write 3 sysfs files) | decompiled |
| `0x46e6c0` | read android_usb `state` → 1 configured / 2 connected / 0 | decompiled |
| `0x46e660` | read `usb/online` | decompiled |
| `0x46e820` | charge-limit policy (state, setting 8, setting 0x5f) | decompiled |
| `0x46e4a0` | charge-limit on CHARGE_REMOVE (setting 0x5f) | decompiled |
| `0x9b79d4/0x9b79e8`, `0x939338/0x939348` | CHARGE:USB_INSTD/RMVD, CHARGE:AC_INSTD/RMVD | rodata + handler |
| `0x9390a0/0x9390b4` | CHARGE_INSERT_MSG / CHARGE_REMOVE_MSG (UI side) | rodata + handler |
| `0x478cc0` | 500 ms post-insert callback: `0x46e820`, cancel timer 0x1d | decompiled |
| `0x6ff660`, `0x6ff5e0` | voltage_now read (limit 5,000,000) | decompiled |
| `0x46a040`, `0x46a0c0`, `0x46a160` | charging/full flags, capacity bucket, AC/USB online pairs | decompiled |
| `0x478900/0x4782e0` | system_lister init/thread start (0x477700, 0xdc context) | decompiled |
| `0x4773a0` / `0x477440` | sleep timer (log `system_lister_sleeping`, ret 2) / idle power-save timer (log `system_lister_power_saving`, ret 1) | decompiled |
| `0x4687e0` | `sysinfo()` uptime seconds | decompiled |
| `0x477700` | system_lister main loop (battery status every iteration, timers, guard checks, 10 ms sleep) | decompiled |
| `0x477db8..0x477e84` | battery standby-to-suspend path (`the standby time has reached`, `before/after system_lister_do_sleep`, 0x46be80) | decompiled |
| `0x422a60` | settings→lister params (backlight/idle/sleep timers; minutes×60) | decompiled |
| `0x475900(0x104,1/2)` + `0x454e00` | post idle/sleep shutdown dialogs; wake screen, reset accumulator | decompiled |
| `0x4c8ec0` / `0x4c94e0` | create `power_save_shutdown_timer` / `sleep_shutdown_timer` dialogs (count 9, 1 Hz) | decompiled |
| `0x4c8a60/0x4c8ba0/0x4c8c00/0x4c8d80/0x4c8e20` | power dialog tick/close/show/sure/cancel | decompiled |
| `0x4c8fc0/0x4c9100/0x4c9180/0x4c9300/0x4c9460/0x4c93e0` | sleep dialog tick/close/show/sure/cancel | decompiled |
| `0x43d600`, `0x43d6e0`, `0x468900` | shutdown sequence, activity manager exit, `system("poweroff")` | decompiled |
| `0x43d580` | `/mnt/sd_0/ota` check + `system()` hook | decompiled |
| `0x469fc0` | `system_if_reboot_machine`: setting 0x3c=1, backlight off, `system("reboot")` | decompiled |
| `0x46be80`, `0x46bc20`, `0x46bd80` | suspend `echo mem`, early suspend, late resume | decompiled |
| `0x469940` | brightness sysfs write, PWM `trunc(x/100*241)+14` | decompiled |
| `0x469f20` / `0x469ea0` | screen off (`0` + SET_SLEEP1) / on (SET_SLEEP0 + PAN + 100 ms + restore) | decompiled, p32 |
| `0x43cc00` / `0x43cba0` | screen off entry (+3 s timer 0x19) / screen wake entry (cancel timer 0x19, msg 0x134) | decompiled |
| `0x452b00` | key-message handler: power bit 0x4000 toggles screen; long-press count>10 → reboot | decompiled, p33 |
| `0x46d1c0/0x46d3e0/0x46d460/0x46d4c0/0x46d520/0x46d580/0x46d620` | KX126 step-counter discovery/sysfs/persistence | decompiled |
| `0x46d6c0`/`0x46d8c0`/`0x46d940` | KX126 accel discovery/enable/orientation polling | decompiled |
| `0x7020e0`/`0x7020c0` | caches `/sys/devices/platform/jz-dwc2/dwc2/otg_id` (`0x11c3aa4`) | decompiled |
| kernel `0x8039e8c4` (`axp_poweron_type_show`) | AXP `axppoweron_type` = `VBUS`/`KEY` from reg0 bit0 | vmlinux, k11 |
| kernel `0x8039f168`/`0x8039e928`/`0x8039f044` | AXP usb charge-limit properties → regs 0x33/0x30 | vmlinux, k11 |
| kernel `0x80392228`/`0x80392288` | KX126 resume/suspend reg0x1a bit7; no wake setup | vmlinux, k16 |

---

## 9. Confidence and open questions

High-confidence observed facts:
- power_supply discovery/selection, uevent events, getters/caches, charge-limit writer and exact tuples;
- lister field/param maps, timer algorithms, 60 s standby timer, `echo mem` path, dialog creation/countdown and shutdown path;
- brightness/PWM formula and screen-off/on ordering;
- kx126 userspace sysfs use and no kernel wake support (with k16);
- AXP sysfs names and kernel handlers (with k11/k12).

Open / inferred items:
1. **Setting `0x08`** read in `0x46e820` was not mapped to a key name; likely a USB-mode/charge-related flag but not proven.
2. **Setting id `0x3c`** written by reboot path `0x469fc0` was not mapped to its UI/key meaning.
3. **Sleep-timer enable at startup**: `0x422a60` zeroes `settings[+0x270]` immediately before passing it as lister param 10 (sleep timer enable). The live path that re-enables it when the UI sleep switch is toggled (if any) was not traced; `get_param(9)` / setter usage in the sleep dialog shows the UI control itself works on setting 9.
4. **Units of `bkl_time`**: UI slider stores `slider_value + 10`; `0x422a60` passes it unchanged into a seconds-based lister timeout (unlike idle/sleep which are `*60`). It is very likely seconds, but the slider max/label text was not fully decoded.
5. **`0x43cc00` message `0x151` / `0x43cba0` message `0x134`** target views were not traced; they are UI lock/screen messages, not power state themselves.
6. **Low-battery auto-poweroff**: layouts/strings/dialog descriptors exist, but no trigger/call site was proven in `hiby_player`; lister's capacity buckets and `0x469c80` (a no-op returning 0) do not establish a low-battery shutdown. Verify on device or with other modules before relying on it.
7. **Kernel wake sources beyond Power key** (touch/USB/charger/AXP IRQ) were not exhaustively audited here; only gpio-keys Power is confirmed wakeup-enabled and KX126 is confirmed not wake-capable.
8. **Exact effect of `charge_control_limit_max` values 10/100 on AXP202**: kernel `axp_usb_curlim` only recognizes 0/100/500/900 (other values return 0 without changing reg 0x30); `0x46e4a0`/`0x46e820` write 500/100/0/10/1200 values. Note `10` is passed as MaxPower, `100` as limit, and `0/100/500/1200` as constant current; `axp_set_chargecurrent` ignores 100/1200 for its 300..1800 mA field range while still toggling enable bit7. This mismatch is observed in code; hardware effect of writing 10 or 1200 should be tested only with appropriate care.
