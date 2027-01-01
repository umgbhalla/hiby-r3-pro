# k13-touch: GT911/GT9XX, gslx680 and ft6x06 touch drivers

Static RE of the stock firmware 2.2 kernel, with the device logs already in the tree used only as corroboration. No device, adb, USB or hardware was used by this role.

Files read:
- Kernel: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (symbolised stock 2.2 kernel; all kernel addresses below are from this ELF).
- Stock rootfs: `firmware/firmware/v2.2-mirror-extracted/`.
- Observed S22 logs: `third_party/hw/rockbox/boot_log.txt`, `third_party/hw/rockbox/topic54867.txt`.
- Prior reports: `docs/research/hw.md`, `display.md`, `verify-a.md`, `synth.md`.

Labels: **observed-static** = decoded from the kernel ELF; **observed-log** = present in the posted S22 boot/evdev log; **inferred** = reasoning from the code; **unknown**.

## 1. Bottom line

1. All three touch drivers are built into the single 2.2 kernel and are mutually exclusive at runtime through a one-shot software gate (`touchscreen_get_verification` / `touchscreen_verify`). On the one S22 unit with logs, gslx680 (bus 0, `0x40`) and ft6x06 (bus 0, `0x38`) get no I2C ACK and fail probe; GT9XX (bus 0, `0x5d`) succeeds and reports a GT911, giving `GT9XX-TS` as `/dev/input/event6` (**observed-log**; boot log lines 235-248, 432-439; topic lines 386, 436-449).
2. All three are wired to the same board pins: Linux GPIO 99 = reset, GPIO 87 = interrupt, regulator `axp_ldo4` (**observed-static** from `board_base_init` and the three platform-data structs; matches boot log GPIO request lines).
3. Goodix is a single-contact driver in practice: `goodix_ts_work_func` accepts only 0 or 1 contact (`status & 0xf < 2`) and drops frames with 2+ contacts entirely, including any release. It emits `BTN_TOUCH` plus `ABS_MT_POSITION_X/Y` (0..360 / 0..480), `ABS_MT_TOUCH_MAJOR`, `ABS_MT_WIDTH_MAJOR` and `ABS_MT_TRACKING_ID`, with `SYN_MT_REPORT` + `SYN_REPORT`. It does **not** emit `ABS_X/ABS_Y` or `ABS_MT_SLOT`; it has no `ABS_MT_PRESSURE` (**observed-static**, with the evdev capability dump in topic lines 436-449 and sample events in lines 470-520).
4. gslx680 and ft6x06 are classic single-touch devices: they expose `ABS_X` (0..360), `ABS_Y` (0..480), `ABS_PRESSURE` (0..255) and `BTN_TOUCH`, with **no** `ABS_MT_*` capabilities and no `INPUT_PROP_DIRECT`. Userspace must handle both an MT-only Goodix device and an ST-only gslx680/ft6x06 device (**observed-static**).
5. All three drivers debounce in a delayed work item rather than reporting directly from the IRQ: Goodix 30 ms, gslx680 30 ms, ft6x06 10 ms on release / 30 ms while touching. That caps report cadence to roughly 33 Hz (inferred; measure on hardware) and adds ~10-30 ms latency (**observed-static**, **inferred**).
6. Orientation transforms are implemented in Goodix but all three transform flags in this board's platform data are 0; gslx680/ft6x06 have no swap/invert logic in their report path. Kernel coordinates are raw panel coordinates 0..360 x 0..480. Combined with `display.md` (panel mounted 180 degrees relative to touch; stock player rotates pixels, not touch), a replacement UI should rotate its pixel output 180 degrees and use touch x/y directly (**observed-static** + prior `display.md`; the S22 evdev tap log confirms top-left = small x,y and bottom-right = large x,y, topic lines 470-520).
7. The LCD power hooks call only the Goodix and ft6x06 open/close wrappers (`lcd_power_off` at `0x80019f3c` calls `goodix_ts_close` @`0x80019f88` and `ft6x06_ts_close` @`0x8001a04c`; `lcd_power_on` at `0x8001a0a0` calls `ft6x06_ts_open` @`0x8001a1f8` and `goodix_ts_open` @`0x8001a200`). `gslx680_ts_open/close` have no call sites in this kernel (**observed-static**).

## 2. Board registration, bus and platform data

`board_base_init` at `0x806ea5e0` registers three bus-0 I2C board entries with `i2c_register_board_info(0, 0x8071f15c, 3)` at `0x806ea658`-`0x806ea668` (count loaded from `0x80697af0` = 3). Each entry is 0x28 bytes; the `addr` field is at +0x16 and `platform_data` at +0x174 of the entry (observed-static byte layout).

| Entry | Type string | I2C bus/addr | Entry addr | platform_data | Evidence |
|---|---|---|---|---|---|
| 1 | `ft6x06_ts` | bus 0, `0x38` | `0x8071f15c` | `0x80697b20` | observed-static; sysfs name in topic 226-227 |
| 2 | `gslX680_ts` | bus 0, `0x40` | `0x8071f184` | `0x80697b98` | observed-static; sysfs name in topic 228-229 |
| 3 | `GT9XX-TS` | bus 0, `0x5d` | `0x8071f1ac` | `0x80697af4` | observed-static; boot log 432, topic 230-231 |

Platform-data fields (observed-static, decoded against the probe functions):

| Driver | pdata address | Fields |
|---|---|---|
| Goodix (`goodix_ts_probe` @`0x80384968`) | `0x80697af4` | +0x00 = 0 (unused in probe); +0x04 = 360 (`x_max`, copied to data+0xc8); +0x08 = 480 (`y_max`, data+0xca); +0x0c = 0 (->data+0xcc); +0x10 = 0 (->data+0xcd); +0x14 = 0 (->data+0xce); +0x18 = 99 (reset GPIO); +0x20 = 87 (INT GPIO); +0x28 = pointer `0x80613588` = `"axp_ldo4"` |
| gslx680 (`gsl_ts_probe` @`0x80388458`) | `0x80697b98` | +0x00 = 360 (`x_max`); +0x04 = 480 (`y_max`); +0x08 = 2 (IRQ flags passed to `request_threaded_irq`, `IRQF_TRIGGER_FALLING`); +0x0c = 87 (INT GPIO); +0x10 = 99 (reset GPIO); +0x14 = `"axp_ldo4"` |
| ft6x06 (`ft_ts_probe` @`0x8039077c`) | `0x80697b20` | same layout as gslx680: 360, 480, IRQ flags 2, INT 87, reset 99, `"axp_ldo4"` |

The `x_max/y_max` values are also seen in the Goodix probe log `X_MAX: 360, Y_MAX: 480, TRIGGER: 0x00` (boot log 436; observed-log) and in the evdev ABS ranges (topic 447-456; observed-log). The Goodix transform fields are all zero on this board, and the Goodix report code confirms no swap/inversion for the S22 coordinates (topic 470-520).

GPIO request names (observed-static; corroborated by boot log):
- Goodix: `"GTP_INT_IRQ"` @`0x806694e0` for GPIO 87, `"GTP_RST_PORT"` @`0x80669524` for GPIO 99 (boot log 435-436).
- gslx680 and ft6x06: both use `"gslx680 reset"` @`0x8066bed0` for GPIO 99 and `"gslx680 int"` @`0x8066bf0c` for GPIO 87. ft6x06 does not have its own GPIO names (boot log 235-236 and 242-243; observed-log).

Rootfs check: no touch controller firmware/calibration/config file was found in the 2.2 rootfs. `usr/resource/coordinate/` is UI layout `.ini` data (`de_vol.ini`, `dialog.ini`, `list.ini`, `topbar.ini`), not touch calibration (**observed-static**, file/directory inspection). Touch is therefore self-contained in the kernel drivers.

## 3. One-shot driver gate and init order

- `touchscreen_get_verification` @`0x80011e80` returns the u32 at `0x807520a0`; `touchscreen_verify` @`0x80011e8c` writes it. Both are tiny leaf functions (**observed-static**).
- Each probe calls `touchscreen_get_verification` first. If non-zero: Goodix prints `The touch screen has been found.` (`0x80669394`) and returns `-EINVAL`; gslx680/ft6x06 call `dev_warn` with the same string and return `-EINVAL` (**observed-static** at `0x80384994`, `0x80388478`, `0x8039079c`).
- On success: gslx680 and ft6x06 call `touchscreen_verify(1)` (`0x803888a8`, `0x80390c10`); Goodix calls `touchscreen_verify(2)` (`0x80384f54`/`0x80384f64`). Only one touch driver can bind per boot.
- Initcall functions: `goodix_ts_init` @`0x806fe8a8` (creates workqueue `goodix_wq` @`0x80669058`, then `i2c_register_driver` with driver struct `0x806c82d4`); `gsl_ts_init` @`0x806fe914` (driver struct `0x806c8b60`); `ft_ts_init` @`0x806fe938` (driver struct `0x806c8be0`). Boot order observed-log is gslx680 → ft6x06 → Goodix (boot log 235-248 then 432-439).

## 4. Goodix GT9XX / GT911

### 4.1 Probe, reset and config (observed-static)

- `goodix_ts_probe` @`0x80384968`:
  - Checks the verification gate, prints driver version `V2.2<2014/01/14>` (`0x806693f0`), I2C address `0x5d`, registers `"GT9XX-TS"`.
  - Allocates a 0xe8-byte data object; sets up two delayed works: the touch work at data+0x50 (function `goodix_ts_work_func` @`0x803852ac`) and the reset/reinitialise work at data+0x84 (function `goodix_ts_reset_work_func` @`0x80384784`). It also sets up an hrtimer at data+0x20 with callback `goodix_ts_timer_handler` @`0x80383e54` as the non-IRQ polling fallback.
  - Requests GPIO 87 (`GTP_INT_IRQ`) as input and GPIO 99 (`GTP_RST_PORT`) as input; obtains the IRQ with `__gpio_to_irq(87)` and stores it at client+0x1a8. The interrupt is active-low/level? No: trigger comes from data+0xd0 (see below), and the observed boot log says `TRIGGER: 0x00`.
  - The regulator name at pdata+0x28 (`axp_ldo4`) is optional: if non-NULL, probe does `regulator_get(NULL, name)` and enables the regulator before the chip transaction; it is put afterwards.
  - Calls `gtp_reset_guitar(client, 20)` @`0x8038419c`.
- Reset sequence (`gtp_reset_guitar` @`0x8038419c`, `gtp_int_sync` @`0x80384154`):
  1. RST GPIO 99 output low; `msleep(delay)` (20 ms from probe; 15 ms from reset_work).
  2. INT GPIO 87 output low when client address != `0x14` (here 0x5d, so low); 2 ms.
  3. RST GPIO 99 output high; 6 ms; then RST as input (release).
  4. `gtp_int_sync(50)`: INT GPIO 87 output low for 50 ms, then input (release).
  This is the standard Goodix address-select/reset pulse for I2C address 0x5d (**observed-static**; the timing values are explicit literals `20`/`2`/`6`/`50` ms).
- After reset probe performs a 3-byte I2C read test (up to 5 attempts, 10 ms apart; `gtp_i2c_read` @`0x803842e4`), prints `GTP i2c test failed time %d` on failure, then calls `gtp_read_version` @`0x80384848`.
- Version read: `gtp_i2c_read` writes the register address `0x81 0x40` (=0x8140) and reads 6 data bytes into `sp+0x22..0x27` (`gtp_read_version` sets buf[0..1]=`0x81 0x40`, len 8). It logs `IC Version: %c%c%c_%02x%02x` (`0x80669314`) on success, sees product bytes `911`, logs `version id is 911` (`0x80669340`) and stores `0x038f` (=911) at data+0xe2. Observed log: `IC Version: 911_1060`, `version id is 911`, `GTP I2C Address: 0x5d` (boot log 432-435).
- `gtp_init_panel` @`0x80384590`:
  - Reads `0xf2` bytes from register 0x80 0x47 (=0x8047, Goodix config block 0xf0 bytes) into the global buffer at `0x806c81e0` (initial header bytes `80 47`, remainder initially zero in the image).
  - If the read fails, logs `Read Config Failed, Using Default Resolution & INT Trigger!` (`0x80669254`), uses x/y=4096 and trigger=1; if platform `x_max` is zero it would parse config bytes for x/y and trigger (`config[1..6]`, trigger=`config[8]&3`). On this board platform `x_max=360` is non-zero, so it keeps 360x480 and trigger stays 0 (**observed-static**; matches log `TRIGGER: 0x00`).
  - `gtp_send_cfg` @`0x80383f38` is a stub (`return 2`). `gtp_init_panel` does not call it, and the only call found (`0x8038818c`) is inside the unused Goodix firmware-update/tool code. So the driver does not push a config table to the controller during normal probe/reset.
- `/proc/gt9xx_config` is created by probe (`proc_create_data` at `0x80384d44`, name `0x80669648` = `gt9xx_config`, mode `0x1b6` = 0666, ops at `0x805a6804` with read `gt91xx_config_read_proc` @`0x803843c0` and write `gt91xx_config_write_proc` @`0x80383ec0`). It is world-readable/writable and dumps the init and live config blocks; writes copy up to 0xf0 bytes into the RAM buffer at `0x806c81e2`, but because `gtp_send_cfg` is a stub this does not reach the chip. Use it for diagnosis only; do not assume it changes touch behavior (**observed-static**; mode inference: 0x1b6 = 0666).
- The Goodix source also contains a firmware-update/GUP block (`gup_*` @`0x8038614c`-... `gup_update_proc` @`0x80386be0`) and tool handlers (`goodix_tool_read` @`0x80385ef8`, `goodix_tool_write` @`0x80385988`), but `init_wr_node`/`uninit_wr_node` have no callers in this kernel (**observed-static**: no `jal`/data references found). Treat them as dead/unused code in stock 2.2.

### 4.2 Input device and capabilities (observed-static)

`goodix_ts_probe` allocates the input device with `input_allocate_device` at `0x80384d78` and registers it with `input_register_device` at `0x80384efc`:

- `name` = `"GT9XX-TS"` (`0x80669700`), `phys` = `"input/ts"` (`0x806696ec`), `uniq` = `"main_ts"` (`0x806696f8`).
- `input_id` set at input_dev+0xc: bus `0x18` (BUS_I2C), vendor `0xdead`, product `0xbeef`, version `0x28bb` (`sh` stores at `0x80384ec8`-`0x80384ef8`; observed-log topic 438).
- `INPUT_PROP_DIRECT` set via word at input_dev+0x14 |= 2 (`0x80384db8`-`0x80384dc4`); observed-log property type 1 (topic 459).
- Event bits (input_dev+0x18) = `0xb` = EV_SYN(0)|EV_KEY(1)|EV_ABS(3).
- Key bit: input_dev+0x44 |= 0x400 -> BTN_TOUCH (330).
- Three extra key capabilities through `input_set_capability(dev, EV_KEY, code)` from the u16 table at `0x805a6870`: `139` KEY_MENU, `102` KEY_HOME, `158` KEY_BACK. They are declared in the evdev capability dump (topic 440-445); the report path's use is the virtual-key quirk below.
- `input_set_abs_params` calls:
  - `ABS_MT_POSITION_X` (0x35), min 0, max `x_max` (from data+0xc8 = 360)
  - `ABS_MT_POSITION_Y` (0x36), min 0, max `y_max` (data+0xca = 480)
  - `ABS_MT_TOUCH_MAJOR` (0x30), 0..255
  - `ABS_MT_WIDTH_MAJOR` (0x32), 0..255
  - `ABS_MT_TRACKING_ID` (0x39), 0..255
  - No ABS_X, ABS_Y, ABS_MT_SLOT, ABS_MT_PRESSURE, or ABS_MT_TOOL_TYPE.

Note on the `phys`/`uniq` order: probe stores name pointer at input_dev+0 and `"main_ts"` at +8; the evdev name string shown is `GT9XX-TS`.

### 4.3 IRQ, work queue and filtering (observed-static)

- `gtp_request_irq` @`0x80383f9c` copies a 4-byte table from `0x805a6800` = `{1,2,8,4}` and selects byte index `data+0xd0` (trigger). With trigger 0 the flags are 1 = `IRQF_TRIGGER_RISING`. It calls `request_threaded_irq(client->irq, NULL, goodix_ts_irq_handler @0x803840e0, flags, client->name, data)`. On success it calls `gtp_irq_disable(data)` (which sets `data+0xb8=1` and `disable_irq_nosync(client->irq)`) and sets `data+0xbc=1` (IRQ mode flag). On failure it logs an error and arms the hrtimer polling fallback (`hrtimer_init` at data+0x20, callback `goodix_ts_timer_handler`; 16 ms = `0xf42400` ns period) and returns -1.
- `goodix_ts_irq_handler` @`0x803840e0` (threaded handler, runs as a kthread because handler=NULL):
  - `gtp_irq_disable(data)`;
  - if work already pending (`data+0x50 & 1`), just `gtp_irq_enable(data)` and return IRQ_HANDLED;
  - otherwise queue `data+0x50` on `goodix_wq` with delay `msecs_to_jiffies(30)` = 30 ms, return handled.
- `goodix_ts_work_func` @`0x803852ac`:
  - early return if flag at `data+0xd2` is non-zero (no code writes this byte; it stays 0 from memset);
  - reads 10 bytes from 0x814E (`gtp_i2c_read` length 0xc; status byte at `sp+0x12`; point 0 at `sp+0x13..0x1a`; one extra byte at `sp+0x1b` from 0x8157);
  - if the I2C read fails, logs `I2C transfer error...` and calls `goodix_ts_close()` + `goodix_ts_open()` as recovery, returning without re-enabling IRQ directly;
  - if status byte is 0, skip; if `(status & 0x80)==0` (not ready), skip;
  - `count = status & 0x0f`; **if `count >= 2`, skip all touch/key reporting** (branch at `0x80385388`), then still ack and re-enable;
  - for `count == 0` or `1`: compute virtual-key byte `b = byte at sp+0x13 + 8*count` (for count=0 this is point0 byte0 at 0x814F; for count=1 this is the extra byte at 0x8157). If `b != 0` or the saved key state (`0x8077ec0c`) is non-zero, and previous touch-down state (`0x8077ec0e`) is 0, report EV_KEY `{139,102,158}` with value `(b >> i) & 1` for i=0..2, then save b. This is a generic Goodix key/button mechanism; on the R3 Pro board no such button bits are produced in the observed log (the observed capabilities include them, but no key events appear in the taps in topic 470-520).
  - `count == 0`: if previous touch-down flag (`0x8077ec0e`) was non-zero, emit `EV_KEY BTN_TOUCH 0`; then `EV_SYN SYN_REPORT 0`; set touch-down flag 0.
  - `count == 1`: read point0: `id = sp[0x13] & 0xf`; `x = LE16(sp+0x14)`; `y = LE16(sp+0x16)`; `weight = LE16(sp+0x18)`. Transform flags: if data+0xcd (pdata+0x10) non-zero, invert x = x_max - x; if data+0xce (pdata+0x14) non-zero, invert y = y_max - y; if data+0xcc (pdata+0xc) non-zero, swap x/y. On this board all three are 0, so coordinates are reported unchanged. Then emit in order:
    - `EV_KEY BTN_TOUCH 1`
    - `EV_ABS ABS_MT_POSITION_X x`
    - `EV_ABS ABS_MT_POSITION_Y y`
    - `EV_ABS ABS_MT_TOUCH_MAJOR weight`
    - `EV_ABS ABS_MT_WIDTH_MAJOR weight`
    - `EV_ABS ABS_MT_TRACKING_ID id`
    - `EV_SYN SYN_MT_REPORT 0x2`
    - `EV_SYN SYN_REPORT 0`
    and set touch-down flag 1.
    No pressure event and no ABS_X/ABS_Y event are emitted. The observed evdev log shows exactly this sequence with both TOUCH_MAJOR and WIDTH_MAJOR equal to the weight value (topic 473-483).
  - At the end, if `data+0xd4 == 0` (always, probe writes 0), it writes 3 bytes `{0x81,0x4e,0x00}` via `gtp_i2c_write` to clear the 0x814E status byte. If `data+0xbc != 0`, it re-enables IRQ with `gtp_irq_enable`.
  - The 30 ms delayed-work step is observable as the minimum latency/cadence; the topic log shows bursts with `SYN_REPORT` around them, and the same work/timer path is used in the IRQ and polling modes. The actual touch sampling/report rate is **unknown** until measured, but the driver cannot report faster than the 30 ms work delay (~33 Hz ceiling) unless multiple IRQs were already queued; it is not a 60/100 Hz report path (**inferred** from the fixed 30 ms literal).

### 4.4 Power/open/close hooks (observed-static)

- `goodix_ts_open` @`0x80385050` (called from `lcd_power_on` @`0x8001a200`, `ft_ts_resume` @`0x80385138`, and `extern_goodix_ts_open` @`0x803855d0`): returns immediately if the global client is NULL or if `data+0xe0` is 0; otherwise queues the delayed reset work (data+0x84) immediately (or after 50 ms if it is still pending) and clears `data+0xe0`. So the normal probe path does not go through `open`; the open hook is the post-LCD-power-up reinitialise path.
- `goodix_ts_close` @`0x80385158` (called from `lcd_power_off` @`0x80019f88` and suspend wrapper): if not already closed, cancels reset work, disables/frees the IRQ if `data+0xbc`, drives INT GPIO 87 and RST GPIO 99 low, disables the regulator, and sets `data+0xe0=1`.
- `goodix_ts_reset_work_func` @`0x80384784` (queued by `goodix_ts_open`): optionally re-enables the regulator, `gtp_reset_guitar(client, 15)`, `gtp_init_panel`, then if `data+0xbc` is set calls `gtp_request_irq` again and clears `data+0xb8` (the IRQ-disable bookkeeping flag) before returning. On this path `gtp_request_irq` re-requests the IRQ after the close freed it.
- `ft_ts_resume` @`0x8038510c` and `ft_ts_suspend` @`0x8038525c` are symbol names attached to Goodix's suspend/resume wrappers in this ELF; they print `resume`/`suspend` (`0x8066978c`/`0x806697a4`) and call `goodix_ts_open`/`goodix_ts_close`. Their only observed callers are `lcd_power_on/off` (no PM pointer found in the i2c_driver struct at `0x806c82d4`), so LCD sleep/wake is the practical suspend/resume path.

## 5. gslx680

### 5.1 Probe, GPIO and reset (observed-static)

- `gsl_ts_probe` @`0x80388458`:
  - Verification gate; `dev_warn` and `-EINVAL` if already taken.
  - I2C functionality check via `client->adapter->algo->functionality` (`0x803884a0`-`0x803884b4`); `-EIO` if unsupported. Null platform data -> log `GSLX680: failed to handle null platform data!` (`0x8066be80`) and `-EIO`.
  - Allocates data object; stores client at data+0, IRQ at data+8 from `__gpio_to_irq(pdata+0xc=87)`, pdata at data+0x10.
  - Requests reset GPIO 99 (`pdata+0x10`, name `"gslx680 reset"` @`0x8066bed0`) and drives it high; requests INT GPIO 87 (`pdata+0xc`, name `"gslx680 int"` @`0x8066bf0c`).
  - Success path at `0x803887a4`: `gsl_power_on(data)` @`0x803883c8` (regulator `pdata+0x14` = `axp_ldo4`), `gsl_reset(pdata)` @`0x80388410`, then reads 4 bytes from register `0xB0` with `i2c_smbus_read_i2c_block_data`. If the read returns <0 or `gsl_reset`/power fails it logs `GSLX680: failed to detect device` / `GSLX680: init device error with -19` (observed boot log 240-241, because no chip ACKs at 0x40).
  - `gsl_reset(pdata)` @`0x80388410` drives reset GPIO 99 low for 50 ms (`msleep(0x32)`), then high for 30 ms (`msleep(0x1e)`).
  - On successful checksum path (`0x803885ac`): logs `GSLX680: device checksum(0x%08X)` (`0x8066bf40`), calls `gsl_power_off` (`0x803885b8`), allocates/registers input device, creates workqueue `gsl_ts` @`0x8066c034`, queues reset work `data+0x14` after 500 ms (`msecs_to_jiffies(0x1f4)`), calls `touchscreen_verify(1)`, stores data pointer at `0x8077ec80`, and logs `GSLX680: init device OK` (`0x8066c03c`).
  - The driver prints `GSLX680: init device error with %d` (`0x8066c010`) on failures.
- `gsl_ts_do_reset_work` @`0x80388f58`:
  - INT GPIO 87 output low; reset GPIO 99 set 0 via `__gpio_set_value`; `gsl_power_on(data)`; `gsl_reset(pdata)`; `gsl_init_chip(client)`; `msleep(30)`.
  - Reads 4 bytes from register `0xB0` and expects the constant `0x5A5A5A5A` (literal `lui 0x5a5a` + `addiu 0x5a5a`). On mismatch logs `GSLX680: check 0x%08X not pass` (`0x8066c098`) and retries reset+init once.
  - INT GPIO 87 direction input; `request_threaded_irq(data+8, gsl_ts_do_irq @0x80388c28, NULL, flags=pdata+8=2, name="gsl irq" @0x8066c0bc, dev=data)`; on success sets `data+0xc=1` (IRQ flag), on failure logs `GSLX680: failed to request irq` and clears `data+0xc`.
- `gsl_init_chip` @`0x80388e0c`:
  - Sends I2C writes through `i2c_smbus_write_i2c_block_data` (`gsl_write_i2c` @`0x803888ec`): reg `0xE0`=0x88, 1 ms; reg `0x80`=0x03, 1 ms; reg `0xE4`=0x04, 1 ms; reg `0xE0`=0x00, 1 ms; reg `0xE0`=0x88? (second sequence uses `s2=-0x78` in sp+0x14), 1 ms; reg `0xE4`=0x04, 1 ms; reg `0xBC` 4 bytes (stack buffer zeroed), 1 ms.
  - Calls `gsl_load_fwx680` @`0x80388c9c`: streams the static table at `0x805a6a90` in 8-byte records up to `0x9690` bytes (`0x9690/8` records) via `i2c_transfer`, with a batching/sleep mechanism and special handling for records whose first byte is `0xF0`; then writes reg `0xE0`=0, calls `gsl_DataInit(0x806c8360)` @`0x8038c6ac`, and `msleep(1)`.
  - The table at `0x805a6a90` is embedded data in the kernel (not rootfs), 0x9690 bytes of 8-byte records (`observed-static`; contents not fully interpreted). This is the only touch-controller firmware blob in the kernel.

### 5.2 Input device, IRQ and report path (observed-static)

- Input device setup in `gsl_ts_probe` (`0x803885c4`-`0x80388720`):
  - name `gslX680_ts` (`0x8066bfb4`), uniq `main_ts` (`0x806696f8`), bus 0x18; sets the embedded `input_dev->dev` at input_dev+0x1a8 with parent `&client->dev` (client+0x20) and calls `dev_set_drvdata(&input_dev->dev, data)` (same pattern as ft6x06).
  - event bits 0x18 = EV_SYN|EV_KEY|EV_ABS (`0xb`); keybit offset 0x44 |= 0x400 = BTN_TOUCH; absbit offset 0x80 |= 0x01000000|1|2 = ABS_PRESSURE(0x18)|ABS_X(0)|ABS_Y(1).
  - `input_set_abs_params`: ABS_X min0 max360, ABS_Y min0 max480, ABS_PRESSURE min0 max255. **No ABS_MT capabilities and no INPUT_PROP_DIRECT**.
  - `input_register_device` at `0x80388720`; no input_dev open callback set.
- `gsl_ts_do_irq` @`0x80388c28`:
  - `disable_irq_nosync(data+8)`; if work `data+0x48` pending (`&1`), `enable_irq(data+8)` and return handled (1); else queue `data+0x48` on private wq `data+0x7c` with delay 30 ms (`0x1e`), return handled (1).
- `gsl_ts_do_data_work` @`0x80388a40`:
  - Reads 1 byte from register `0x80` into `data+0xb2` (finger count). If non-zero, clamps count to 10 and reads `count*4` bytes from register `0x84` into `data+0xb3` (`0x80388a88`-`0x80388ab4`).
  - For each 4-byte record: id byte = `byte3 >> 4` stored in `data+0xa8+i`; x = LE16(bytes0..1) & 0xfff stored `data+0x80+2*i`; y = LE16(bytes2..3) & 0xfff stored `data+0x94+2*i`.
  - Calls `gsl_ts_anti_shake(data)` @`0x80388910`, which packs x[0..], y[0..], id[0..] into a 0x7c-byte buffer and calls the in-kernel GSL algorithm `gsl_alg_id_main` @`0x8038d5fc` (plus `gsl_mask_tiaoping`, and command writes via `gsl_write_i2c` to registers `0xF0`/`0x08` when its condition triggers) and writes the filtered result back to `data+0x80` (x[0]), `data+0x94` (y[0]), `data+0xa8` (id[0]). The algorithm library includes `SortBubble`, `Sqrt`, `PointRange`, `PointDistance`, `DistanceMin`, `GetPointNum`, `PointMOne`, `FilterOne`, `PointMedian`, `ScreenResolution`, `PointRound`, `PointEdge`, `PointStretch`, `PointSlope`, `gsl_id_reg_init`, `CC128`, `CCO`, `CoordinateCorrect`, `PointDelayAvg`, `PointId`, `gsl_PressMove`, `gsl_ReportPressure`, `gsl_TouchNear`, `gsl_DataInit`, etc. Its detailed tuning was not fully reversed (open question).
  - Reporting (single-touch): if finger count == 0, emits `EV_KEY BTN_TOUCH=0` + `EV_SYN SYN_REPORT=0` (at `0x80388bb8`-`0x80388be0`). If count != 0, it bounds-checks x[0] against pdata x_max (360) and y[0] against pdata y_max (480); if out of range it **skips the report** (no touch event), then emits `EV_ABS ABS_X(0)=x0`, `EV_ABS ABS_Y(1)=y0`, `EV_ABS ABS_PRESSURE(0x18)=0x7f`, `EV_KEY BTN_TOUCH=1`, `EV_SYN SYN_REPORT=0` (`0x80388b6c`-`0x80388bdc`). Only point 0 is reported; additional points parsed into the buffer are discarded for the evdev interface.
  - Always calls `enable_irq(data+8)` at the end (`0x80388be0`).
- PM/open/close functions `gsl_ts_suspend` @`0x80389070`, `gsl_ts_resume` @`0x80388290`, `gslx680_ts_open` @`0x803891b0`, `gslx680_ts_close` @`0x80389108` exist and manage regulator/IRQ/work. No direct `jal` call sites were found for them; a small pointer table at `0x805b0128` contains three `{gsl_ts_suspend, gsl_ts_resume}` pairs (and `0x805a6880` similarly holds three `{goodix suspend wrapper, resume wrapper}` pairs), but the i2c_driver structs at `0x806c8b60`/`0x806c82d4` do not point to those tables and `lcd_power_on/off` only call the ft6x06 and Goodix open/close wrappers. The gslx680 open/close/suspend/resume path therefore appears unreached in stock 2.2 (observed-static; could be invoked only through a hook not present in this kernel).

## 6. ft6x06

### 6.1 Probe, reset and firmware read (observed-static)

- `ft_ts_probe` @`0x8039077c`:
  - Same verification gate (`-EINVAL` after `dev_warn`), I2C functionality check, null-pdata check, data allocation.
  - pdata fields: 360/480, IRQ flags 2 (`IRQF_TRIGGER_FALLING`), INT GPIO 87, reset GPIO 99, regulator `axp_ldo4`.
  - Requests reset GPIO 99 with name `"gslx680 reset"` and drives high; requests INT GPIO 87 with name `"gslx680 int"` (copy-paste naming from gslx680; boot log confirms these names at lines 242-243). Stores IRQ from `__gpio_to_irq(87)` at data+8.
  - `ft_power_on(data)` @`0x80390348` (`regulator_enable(axp_ldo4)`); `ft_reset(pdata)` @`0x803903a8`: reset GPIO high 5 ms, low 10 ms, high 15 ms.
  - Detection reads registers `0xA3`, `0xAF`, `0xA6` (1 byte each via `i2c_smbus_read_i2c_block_data`; read order in code: 0xA3 at `0x80390b20`, 0xAF at `0x803908d8`, 0xA6 at `0x803908f4`), logs `FT6X06: device id(0x%02X) version(0x%02X) firmware(0x%02X)` (`0x8066c2a0`) on success. On failure logs `FT6X06: failed to detect device` and returns `-EIO` (observed boot log 247-248 for no ACK at 0x38).
  - `ft_power_off` @`0x803901b0` is called before input allocation; then input device setup; `__alloc_workqueue_key` with name `ft_ts` @`0x8066c3b8`; queues reset work `data+0x10` after 500 ms; stores global data pointer `0x80780640`; calls `touchscreen_verify(1)`; logs `FT6X06: init device OK` (`0x8066c3c0`).
- `ft_ts_do_reset_work` @`0x80390404`:
  - INT GPIO 87 output 0, reset GPIO 99 set 0, `msleep(1)`, `ft_power_on(data)`, `ft_reset(pdata)`, `msleep(150)` (`0x96`), reads register `0xA6` and logs `FT6X06: fw version 0x%02X` (`0x8066c16c`) or `failed to get fw version`; INT GPIO direction input; `request_threaded_irq(data+8, ft_ts_do_irq @0x803906f8, NULL, flags=pdata+8=2, name="gsl irq" @0x8066c0bc, dev=data)`. Note the IRQ name is also `"gsl irq"`, another copy-paste artifact (observed-static). Error logs `FT6X06: failed to request irq`.
- No firmware download path is present for ft6x06 (unlike gslx680); only register reads and reset sequence.

### 6.2 Input device, IRQ and report path (observed-static)

- Input setup in `ft_ts_probe` (`0x80390958`-`0x80390a7c`):
  - name `ft6x06_ts` (`0x8066c330`), uniq `main_ts` (`0x806696f8`), bus 0x18; input_dev->dev at +0x1a8 gets parent `&client->dev` and drvdata set to the driver data (same pattern as gslx680).
  - event bits 0xb = EV_SYN|EV_KEY|EV_ABS; keybit+0x44 |= 0x400 = BTN_TOUCH; absbit+0x80 |= 0x01000000|1|2 = ABS_PRESSURE|ABS_X|ABS_Y.
  - `input_set_abs_params`: ABS_X 0..360, ABS_Y 0..480, ABS_PRESSURE 0..255. No ABS_MT, no INPUT_PROP_DIRECT.
  - `input_register_device` @`0x80390a7c`.
- `ft_ts_do_irq` @`0x803906f8`:
  - `disable_irq_nosync(data+8)`; if work `data+0x44` pending, `enable_irq(data+8)` and return handled.
  - Otherwise delay is 10 ms if the global no-touch flag at `0x806c8c54` is non-zero, else 30 ms (`0x80390724`-`0x80390750`); queues work `data+0x44` on wq `data+0x78`, returns handled.
- `ft_ts_do_data_work` @`0x80390504`:
  - Reads 1 byte from register `0x02` into `data+0x84` (touch count), then reads 6 bytes from register `0x03` into `data+0x85` (only one 6-byte point record is read; even if the count is >1, only one record is fetched).
  - On read failure logs `FT6X06: failed to read finger`/`failed to read touch` and re-enables IRQ.
  - Takes `count = data+0x84 & 0xf`, replaces `data+0x84` with a boolean presence (0/1), sets global `0x806c8c54` = 1 when no touch and 0 when touch is present.
  - Parses only record 0: event = byte0 >> 6 stored `data+0x7c`; touch id = byte2 >> 4 stored `data+0x7d`; x = ((byte0&0xf)<<8)|byte1 stored `data+0x7e`; y = ((byte2&0xf)<<8)|byte3 stored `data+0x80`; weight = byte4 stored `data+0x82`; misc = byte5 stored `data+0x83`. These fields are parsed but the event byte/id/misc are not used for the report decision.
  - If presence==0: `EV_KEY BTN_TOUCH=0` + `EV_SYN SYN_REPORT=0`.
  - If presence!=0: bounds-check x against pdata x_max 360 and y against y_max 480; if out of range skip reporting; otherwise emit `EV_ABS ABS_X=x`, `EV_ABS ABS_Y=y`, `EV_ABS ABS_PRESSURE=weight`, `EV_KEY BTN_TOUCH=1`, `EV_SYN SYN_REPORT=0`. Only one point is ever reported.
  - Always `enable_irq(data+8)` at end.
- `ft_ts_suspend` @`0x80390210`: if not already suspended (`data+0x8c==0`): if touch is active (`data+0x84 !=0`) emit `BTN_TOUCH=0` + `SYN_REPORT` and clear it; `disable_irq_nosync`/`free_irq` on data+8; cancel works at data+0x44 and data+0x10; drive INT/reset GPIOs low (`gpio_direction_output`/`__gpio_set_value` GPIO 99); `ft_power_off(data)`; set data+0x8c=1.
- `ft_ts_resume` @`0x80390140`: if `data+0x8c !=0`, if reset work pending print `FT6X06: reset work pending!` (`0x8066c114`), else queue reset work immediately; clear data+0x8c.
- `ft6x06_ts_open` @`0x80390c78` / `ft6x06_ts_close` @`0x80390c4c` are thin wrappers that look up global data at `0x80780640` and call `ft_ts_resume`/`ft_ts_suspend` on `&client->dev` (using `dev_get_drvdata`); open returns `-EINVAL` if no global data. They are called by `lcd_power_on/off` (`0x8001a1f8`/`0x8001a04c`).

## 7. Event interface and userspace consequences

| Property | Goodix (S22 active) | gslx680 (alternate) | ft6x06 (alternate) |
|---|---|---|---|
| Input name | `GT9XX-TS` | `gslX680_ts` | `ft6x06_ts` |
| phys/uniq | `input/ts` / `main_ts` | unset / `main_ts` | unset / `main_ts` |
| Bus/ID | bus 0x18, dead:beef:28bb (observed-log) | bus 0x18, rest unset | bus 0x18, rest unset |
| Properties | `INPUT_PROP_DIRECT` | none | none |
| Key capabilities | BTN_TOUCH, KEY_MENU, KEY_HOME, KEY_BACK | BTN_TOUCH | BTN_TOUCH |
| ABS capabilities | ABS_MT_POSITION_X 0..360, ABS_MT_POSITION_Y 0..480, ABS_MT_TOUCH_MAJOR 0..255, ABS_MT_WIDTH_MAJOR 0..255, ABS_MT_TRACKING_ID 0..255 | ABS_X 0..360, ABS_Y 0..480, ABS_PRESSURE 0..255 | ABS_X 0..360, ABS_Y 0..480, ABS_PRESSURE 0..255 |
| Report type | BTN_TOUCH + MT_* + SYN_MT_REPORT + SYN_REPORT, only when 0/1 contacts | BTN_TOUCH + ABS_X/ABS_Y/ABS_PRESSURE + SYN_REPORT; only point 0 | BTN_TOUCH + ABS_X/ABS_Y/ABS_PRESSURE + SYN_REPORT; only point 0 |
| Multi-contact | count >=2 frame dropped entirely | count up to 10 parsed/filtered, only point 0 reported | only one record read/reported |
| Coordinate transform | flags in pdata (all 0 here): optional invert X/Y, swap | none | none |
| IRQ work delay | 30 ms (hrtimer fallback 16 ms if IRQ request fails) | 30 ms | 10 ms no-touch / 30 ms touching |
| Event device number | event6 on the observed S22 (not stable) | variant-dependent | variant-dependent |

Practical notes for a replacement UI / test code:
- Open by evdev name (`EVIOCGNAME`) or capability, not by event number. The same kernel can present `GT9XX-TS` or `gslX680_ts`/`ft6x06_ts` depending on the fitted controller; the driver probe gate means only the fitted one binds.
- Support both protocols: Goodix gives `ABS_MT_*` (no `ABS_X/ABS_Y`), gslx680/ft6x06 give `ABS_X/ABS_Y` (no `ABS_MT_*`). Goodix single-finger taps also produce `SYN_MT_REPORT` before `SYN_REPORT`; userspace should treat it as one contact.
- Do not design pinch/gesture multitouch: Goodix explicitly discards 2+ contact frames (even if one finger rests and another moves, no updates are emitted and a stuck touch can persist until a 0/1-contact frame arrives); gslx680/ft6x06 only emit point 0.
- Touch orientation: coordinates on the only observed unit increase left→right and top→bottom in visible screen orientation (topic taps: top-left 13,16; top-right 353,16; bottom-left 16,459; bottom-right 340,458). The panel is mounted 180° relative to the framebuffer/upright view (`display.md`); rotate pixel output, not touch coordinates, in the UI. Older revisions are untested (same kernel/board data, but no log/photo).
- Expect ~30 ms touch latency / max ~33 Hz report cadence from the delayed-work design; measure with timestamps on hardware. The stock `getevent` in rootfs can be used if someone with device access wants to verify timing; this role did not touch the device.
- LCD sleep/wake is coupled to touch close/open for Goodix and ft6x06: waking re-runs reset/init (Goodix: reset 15 ms + 50 ms sync + 10 ms panel init; ft: 1+5+10+15+150 ms reset/init) and may take a short time before the first touch is reported. gslx680 is not wired into `lcd_power_on/off` in this kernel (observed-static; potential bug on gsl boards).

## 8. Open questions / unverified

1. Actual report rate, latency and jitter on hardware; static code shows 30 ms delayed work for Goodix/gslx680 and 10/30 ms for ft6x06, but no timing was measured here.
2. Whether `/proc/gt9xx_config` writes can affect anything indirectly (the write path only updates RAM and `gtp_send_cfg` is `return 2`; reset/reinit reads config from chip again at 0x8047). Confirm no other path consumes that buffer on real device.
3. Semantics of the three Goodix transform flags and virtual key bytes: all three flags are zero on this board, and the virtual key bits are not seen in the S22 log; exact intent on other revisions is inferred from the generic Goodix code.
4. gslx680 `gsl_alg_id_main` / `gsl_ts_anti_shake` algorithm details and whether the 0x9690-byte table at `0x805a6a90` is used on any shipped revision; no gsl chip was observed (only failed probe at 0x40). Also verify the apparent absence of `gslx680_ts_open/close` call paths on a gsl unit (the small PM pointer tables at `0x805b0128`/`0x805a6880` have no obvious owner found).
5. ft6x06 detection registers (`0xA3/0xA6/0xAF`) and no-multitouch limitation were not tested on a real ft6x06 board; only the failed-probe log exists.
6. Goodix reset/reinit after LCD wake: verify that the re-requested IRQ is actually enabled after `goodix_ts_reset_work_func` (code clears the software disable flag `data+0xb8` without calling `gtp_irq_enable`, relying on the fresh IRQ request being unmasked and the prior close having set `b8=1`). Static analysis says it is consistent when coming from `close`, but not tested on hardware.
7. Older/original/Saber 2020 touch controller and orientation: the same kernel image has all three drivers and this board data is static, but no boot log/board photo exists for those revisions.
8. Goodix firmware-update/GUP code and `init_wr_node` have no call sites in this kernel; whether any userspace tool or boot script expects them was not found (rootfs has no touch tool config).

## 9. Address index (all in `vmlinux.elf`)

| Area | Symbol | Address |
|---|---|---|
| gate | `touchscreen_get_verification` / `touchscreen_verify` | `0x80011e80` / `0x80011e8c` |
| board | `board_base_init` (bus-0 `i2c_register_board_info` calls) | `0x806ea5e0`, calls `0x806ea658`-`0x806ea668` |
| board | bus-0 board_info entries / count | `0x8071f15c` (ft), `0x8071f184` (gsl), `0x8071f1ac` (gt), count at `0x80697af0` |
| board | platform_data | `0x80697b20` (ft), `0x80697b98` (gsl), `0x80697af4` (gt) |
| LCD PM | `lcd_power_off` / `lcd_power_on` | `0x80019f3c` / `0x8001a0a0` |
| Goodix | `goodix_ts_init` / `goodix_ts_probe` | `0x806fe8a8` / `0x80384968` |
| Goodix | `gtp_reset_guitar` / `gtp_int_sync` | `0x8038419c` / `0x80384154` |
| Goodix | `gtp_i2c_write` / `gtp_i2c_read` | `0x80384228` / `0x803842e4` |
| Goodix | `gtp_init_panel` / `gtp_read_version` / `gtp_send_cfg` | `0x80384590` / `0x80384848` / `0x80383f38` |
| Goodix | `goodix_ts_irq_handler` / `gtp_request_irq` / `gtp_irq_disable` / `gtp_irq_enable` | `0x803840e0` / `0x80383f9c` / `0x80383f40` / `0x80384088` |
| Goodix | `goodix_ts_work_func` / `goodix_ts_timer_handler` / `goodix_ts_reset_work_func` | `0x803852ac` / `0x80383e54` / `0x80384784` |
| Goodix | `goodix_ts_open` / `goodix_ts_close` / suspend / resume wrappers | `0x80385050` / `0x80385158` / `0x8038525c` / `0x8038510c` |
| Goodix | config proc read/write / tool handlers | `0x803843c0` / `0x80383ec0`; `0x80385ef8` / `0x80385988` |
| gslx680 | `gsl_ts_init` / `gsl_ts_probe` | `0x806fe914` / `0x80388458` |
| gslx680 | `gsl_power_on` / `gsl_power_off` / `gsl_reset` | `0x803883c8` / `0x80388300` / `0x80388410` |
| gslx680 | `gsl_init_chip` / `gsl_load_fwx680` / `gsl_ts_do_reset_work` | `0x80388e0c` / `0x80388c9c` / `0x80388f58` |
| gslx680 | `gsl_ts_do_irq` / `gsl_ts_do_data_work` / `gsl_ts_anti_shake` | `0x80388c28` / `0x80388a40` / `0x80388910` |
| gslx680 | `gsl_alg_id_main` / `gsl_DataInit` | `0x8038d5fc` / `0x8038c6ac` |
| gslx680 | `gsl_ts_suspend` / `gsl_ts_resume` / `gslx680_ts_open` / `gslx680_ts_close` | `0x80389070` / `0x80388290` / `0x803891b0` / `0x80389108` |
| ft6x06 | `ft_ts_init` / `ft_ts_probe` | `0x806fe938` / `0x8039077c` |
| ft6x06 | `ft_power_on` / `ft_power_off` / `ft_reset` | `0x80390348` / `0x803901b0` / `0x803903a8` |
| ft6x06 | `ft_ts_do_reset_work` / `ft_ts_do_irq` / `ft_ts_do_data_work` | `0x80390404` / `0x803906f8` / `0x80390504` |
| ft6x06 | `ft_ts_suspend` / `ft_ts_resume` / `ft6x06_ts_open` / `ft6x06_ts_close` | `0x80390210` / `0x80390140` / `0x80390c78` / `0x80390c4c` |
