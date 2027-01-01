# k23-rtc: RTC driver, alarm/wake, timekeeping and the 32 kHz clock source

Role: **k23-rtc**. Date: 2027-01-01. Static analysis only; no device, adb, USB or firmware execution.
Labels: **observed** = read in the binary/rootfs/datasheet text I inspected; **documented** = stated in a datasheet/manual; **inferred** = reasoned from the above; **unknown** = not settled statically.

## Inputs

- Kernel ELF (not stripped, symbols intact): `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`.
  Addresses below are ELF virtual addresses (kernel runs at `0x80000000`, KSEG0).
- Stock fw 2.2 rootfs: `firmware/firmware/v2.2-mirror-extracted/` (notably `usr/bin/hiby_player`, `sbin/hwclock` -> `../bin/busybox`, `etc/localtime`).
- Boot log from an R3 Pro Saber 2022 unit: `third_party/hw/rockbox/boot_log.txt` (read-only; do not republish its IDs).
- Ingenic X1000/E Programming Manual text extract: `third_party/hw/datasheets/X1000_PM.pdf`, chapter 17 (RTC) and chapter 19 (GPIO).
- Disassembly was done with rizin; scratch extracts are under `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/k23-rtc/`.

## 1. Bottom line

- **The only Linux RTC is the X1000 on-chip `jz-rtc` block** at **0x10003000**, IRQ **40** (`0x28`), registered as **rtc0**. It is driven by `jz-rtc` (`platform_driver` at `0x806c8ed0`, `platform_device` at `0x8069a0c8`).
- **AXP202 is not used as an RTC.** The AXP202 driver in this kernel contains no RTC registration, no RTC class ops and no RTC register access; it provides regulators, charger/battery, IRQ, GPIO/ADC and power-off only. `/dev/rtc0` and `/sys/class/rtc/rtc0` belong only to `jz-rtc`.
- **The SoC RTC timebase is the RTC's own 32.768 kHz domain** (dedicated RTCLK/XRTCLK crystal pins, or EXCLK/512). The driver programs `RTCGR.NC1HZ=0x7fff` (32768 cycles per 1 Hz) and leaves `RTCCR.SELEXC=0` (select OSC32K/RTCLK). It does not use the Linux clk framework and does not touch the CPM clock gates.
- **`rtc32k` (GPIO58 / PB26) is a separate gated 32 kHz output pin**, X1000 pin function `PB26 FUNCTION0 = rtc32k(o)`. It is reference-counted and muxed on/off by the **AP6256 Wi-Fi/Bluetooth power code**, not by the RTC driver. It is *not* the on-chip RTC timebase.
- **Boot timekeeping**: the kernel `rtc_hctosys` path reads **hardcoded `rtc0`** and sets the system clock (boot log: `setting system clock to 2018-07-02 19:26:32 UTC`). On a power-on reset of the RTC domain the driver initialises the time to the compiled-in default **2014-08-21 12:00:00 UTC** (`0x806c8f24`).
- **Userspace timekeeping** is done via busybox shell commands: `hiby_player` calls `system("hwclock -w --utc")` after `date -s ...` in date/time settings, and at startup if the year is before 2018 runs `date 2018-07-01` then `hwclock -w --utc`.
- **Alarm/wake**: hardware has one second-resolution alarm (`RTCSAR` + `RTCCR.AE/AIE/AF`), delivered as IRQ 40. The driver registers a wakeup source (`device_init_wakeup`) and enables IRQ wake in suspend. Sysfs `/sys/class/rtc/rtc0/wakealarm` exists from the RTC core. There are driver quirks in `alarm_irq_enable` (see §6) and the hibernate helper writes `HWCR=8` which leaves `EALM=0` (see §7).

## 2. Driver and platform registration

### 2.1 Platform objects (observed)

| Object | Address | Contents / evidence |
|---|---|---|
| `jz_rtc_init` | `0x806feba0` | `platform_driver_register(&jz_rtc_driver)` |
| `jz-rtc` platform driver | `0x806c8ed0` | probe `0x80397e14`, remove `0x80397ab0`, suspend `0x80397758`, resume `0x803977b0`; `driver.name` pointer at `0x806c8ee4` -> string `0x80614e20` `"jz-rtc"` |
| `jz-rtc` platform device | `0x8069a0c8` | name ptr = `0x80614e20` `"jz-rtc"`, id = 0 (`jz-rtc.0`); num_resources at `0x8069a260` = 2; resource ptr at `0x8069a264` = `0x8069c13c`. Device pointer table entry at `0x8071efdc` = `0x8069a0c8` |
| resource 0 | `0x8069c13c` | start `0x10003000`, end `0x100030ff`, flags `0x200` (`IORESOURCE_MEM`) |
| resource 1 | `0x8069c158` | start = end = `0x28` (40), flags `0x400` (`IORESOURCE_IRQ`) |
| `rtc_class_ops` | `0x805b0654` | 11 pointers, see §2.3; following words belong to unrelated I2C jump-table data |

- Note the resource declares only 0x100 bytes, but `jz_rtc_probe` calls `ioremap(base, 0x400)` (observed at `0x80397efc`: `addiu a2,zero,0x400`). Registers used go up to offset 0x48.
- `request_region` uses `pdev->name` (`"jz-rtc"`); `platform_get_irq(pdev,0)` returns 40.
- The extracted X1000 PM chapter 17 confirms `RTC` base **0x10003000** and the register offsets used by this driver.

### 2.2 Probe / remove / suspend / resume (observed)

`jz_rtc_probe` (`0x80397e14`):

1. `kmem_cache_alloc` private struct.
2. `platform_get_irq(pdev,0)` -> stored at drvdata+0; error string `"no irq for rtc tick"` (`0x8066cc18`).
3. `platform_get_resource(pdev, IORESOURCE_MEM, 0)`; `__request_region`; `ioremap(start, 0x400)` -> drvdata+0x38. Error strings: `"failed to get memory region resource"`, `"failed to reserve memory region"`, `"failed ioremap()"`.
4. `device_init_wakeup(&pdev->dev, 1)` (`0x80397f30`).
5. `rtc_device_register("jz-rtc", &pdev->dev, ops=0x805b0654, owner=NULL)` (`0x80397f3c`) -> drvdata+0x88; error string `"Failed to register rtc device: %d"`.
6. Initialises mutexes at drvdata+0x3c and +0x58; `work_struct` at +0x78 with function `0x803981c0` (`jzrtc_irq_work`).
7. `request_threaded_irq(irq=40, handler=0x80398180, thread_fn=NULL, flags=0x28, name="rtc 1Hz and alarm" (0x8066ccd8), dev_id=drvdata)`.
8. Reads/initialises RTC state (§4) and `HWCR` (§7).
9. Boot log evidence (line 253): `[1.311925] jz-rtc jz-rtc.0: rtc core: registered jz-rtc as rtc0`.

`jz_rtc_remove` (`0x80397ab0`): writes `RTCCR=0` (`jzrtc_writel(reg0,0)`), calls `rtc_device_unregister`, then `clk_disable(drvdata+4)` and `clk_put(drvdata+4)`, `__iounmap`, `release_resource`, `kfree`. **Quirk (observed):** probe never calls `clk_get`, so drvdata+4 is not initialised by probe; this mirrors an old driver that assumes a clock pointer. There is no module unload path in the stock image.

`jz_rtc_suspend` (`0x80397758`) / `jz_rtc_resume` (`0x803977b0`): get drvdata from `&pdev->dev` (pdev+0x10); check `device_may_wakeup(&pdev->dev)` (fields at pdev+0x70 bit0 and pdev+0xa8) and call `irq_set_irq_wake(drvdata->irq, 1)` in suspend and `irq_set_irq_wake(irq, 0)` in resume.

### 2.3 `rtc_class_ops` table (observed)

`struct rtc_class_ops` at `0x805b0654` (this kernel's layout starts with open/release/ioctl; table index 10 is used by core `rtc_alarm_irq_enable` at offset 0x28):

| Index | Address | Symbol | Behaviour |
|---|---|---|---|
| 0 | `0x80397740` | `jz_rtc_open` | `return 0` (stub) |
| 1 | `0x80397748` | `jz_rtc_release` | `return` (stub) |
| 2 | `0x80397750` | `jz_rtc_ioctl` | `return 0` (stub; all ioctls are handled by RTC core) |
| 3 | `0x80397d84` | `jz_rtc_read_time` | read RTCSR -> `struct rtc_time` |
| 4 | `0x80397c8c` | `jz_rtc_set_time` | `rtc_tm_to_time` -> write RTCSR |
| 5 | `0x80397cf8` | `jz_rtc_read_alarm` | read RTCSAR -> `rtc_wkalrm`; enabled/pending from RTCCR |
| 6 | `0x80397bd0` | `jz_rtc_set_alarm` | `rtc_tm_to_time` -> write RTCSAR; set/clear RTCCR bits |
| 7 | `0x80397b44` | `jz_rtc_proc` | proc callback; prints RTCGR and 1Hz/alarm interrupt state |
| 8 | `0x0` | NULL | — |
| 9 | `0x0` | NULL | — |
| 10 | `0x80397a10` | `jz_rtc_alarm_irq_enable` | RTCCR alarm bits (quirk in §6) |

## 3. Register map and access protocol

### 3.1 Registers (documented in X1000 PM ch.17 §17.5; offsets match driver)

Base `0x10003000`. Names are from X1000_PM.

| Off | Name | Driver use |
|---|---|---|
| `0x00` | RTCCR | bit7 WRDY (read-only ready), bit6 1HZ flag, bit5 1HZIE, bit4 AF alarm flag, bit3 AIE alarm IRQ enable, bit2 AE alarm enable, bit1 SELEXC (0=OSC32K/RTCLK), bit0 RTCE |
| `0x04` | RTCSR | 32-bit seconds counter; time read/write |
| `0x08` | RTCSAR | 32-bit alarm seconds |
| `0x0c` | RTCGR | bit31 LOCK, bits25:16 ADJC, bits15:0 NC1HZ; driver writes `0x7fff` (NC1HZ=32767) and tests low 16 bits == `0x7fff` |
| `0x20` | HCR | bit0 PD (power down/hibernate trigger) |
| `0x24` | HWFCR | hibernate wakeup-pin glitch filter |
| `0x28` | HRCR | hibernate reset assertion time |
| `0x2c` | HWCR | bits31:3 EPDET, bit0 EALM (RTC alarm wakeup enable) |
| `0x30` | HWRSR | wakeup status: bit8 APD, bit5 HR, bit4 PPR, bit1 PIN, bit0 ALM |
| `0x34` | HSPR | scratch pattern; driver uses `0x52544356` (`"RTCV"`) as RTC-initialised marker |
| `0x3c` | WENR | write-enable pattern: write `0xa55a`; bit31 WEN read-only indicates registers writable |
| `0x48` | WKUPPINCR | WKUP pin long-press reset config; touched by `reset_keep_power` (§7) |

### 3.2 Access helpers (observed)

- `jzrtc_readl(drv, off)` (`0x80397808`): reads `RTCCR` and polls bit 7 (`WRDY==1`) up to `0x10` times; on timeout prints `"RTC : rtc_read_reg timeout!"` (log string at `0x8066cb90`), then returns `__raw_readl(base+off)`. No mutex is taken on this path.
- `jzrtc_writel(drv, off, val)` (`0x80397870`): takes mutex at drvdata+0x3c; writes `0xa55a` to WENR (`base+0x3c`); polls RTCCR.WRDY; polls WENR until bit31 `WEN` is 1 (signed value < 0) with timeout; polls WRDY again; writes target register raw; polls WRDY again; unlocks. Timeout strings: `"RTC : %s timeout!"`, `"RTC : wait_writable timeout!"`.
- The write path matches X1000 PM §17.6.1.2 (write WENR=0xa55a, wait WEN, wait WRDY, write target, wait WRDY).
- **Read quirk (observed):** X1000 PM §17.5.2/§17.6.1.1 recommends reading RTCSR/RTCSAR several times until two adjacent reads match; `jz_rtc_read_time`/`read_alarm` do a single `jzrtc_readl` only. Risk of reading across a second rollover is inferred, low probability.

## 4. Probe initialisation, timekeeping and reset detection (observed)

`jz_rtc_probe` after IRQ setup:

- Reads `RTCGR` (`0x0c`) and `HSPR` (`0x34`). Reset heuristic:
  - saved if `(RTCGR & 0xffff) == 0x7fff` **and** `HSPR == 0x52544356` (`"RTCV"`).
- If the heuristic fails, prints `"jz-rtc: rtc power on reset !"` (`0x8066ccec`) and initialises:
  - `RTCGR = 0x7fff` (NC1HZ=32767; 1 Hz at 32768 cycles, ADJC=0, LOCK=0)
  - `HWFCR = 0xc80`
  - `HRCR = 0`
  - `RTCSR = rtc_tm_to_time(default_tm at 0x806c8f24) = 1408622400` = **2014-08-21 12:00:00 UTC**. Observed bytes at `0x806c8f24` are nine little-endian u32: `{0,0,12,21,7,114,0,0,0}` = sec,min,hour,mday,mon(0-based=7=Aug),year(1900+114=2014),wday,yday,isdst. Decoded with `datetime` -> epoch 1408622400.
  - `RTCSAR = 0`
  - `RTCCR = 1` (RTCE=1, SELEXC=0 => OSC32K/RTCLK, AF=AIE=AE=0)
  - `HSPR = 0x52544356` (`"RTCV"`)
- Regardless of reset heuristic, every probe:
  - writes `HWRSR = 0` (clears wakeup status bits APD/HR/PPR/PIN/ALM),
  - preserves low 3 bits of `HWCR` and writes `HWCR = 0x2d52d2d0 | (old & 7)` (0x2d52d2d0 = `0x5aa5a5a << 3`, i.e. EPDET=0x5aa5a5a power-detect enabled, bit0 EALM preserved).

Time functions:
- `jz_rtc_read_time` (`0x80397d84`): `jzrtc_readl(0x04)` -> `rtc_time_to_tm`; calls `rtc_valid_tm`; if invalid, calls `jz_rtc_set_time(dev, &default_tm@0x806c8f24)`, then rereads and converts again. Returns 0.
- `jz_rtc_set_time` (`0x80397c8c`): validates non-NULL dev/tm; `rtc_tm_to_time` into stack; on success `jzrtc_writel(0x04, seconds)`; returns 0 or error.
- There is no `set_mmss`, no periodic update-irq callbacks, no per-second software timer.

### 4.1 Boot timekeeping (observed + documented)

- RTC core `rtc_hctosys_show`/`is_rtc_hctosys` compare the device name against hardcoded string at `0x8066c7b4` = **`"rtc0"`**. `is_rtc_hctosys` (`0x80396ed0`) formats `"rtc%d"` (`0x8066c904`) and compares with `"rtc0"`.
- `rtc_device_register` logs `"rtc core: registered %s as %s\n"` (`0x8066c90c`), matches boot log line 253.
- `drivers/rtc/hctosys.c` strings exist: `"hctosys: unable to read the hardware clock"`, `"hctosys: invalid date/time"`, `"setting system clock to %d-%02d-%02d %02d:%02d:%02d UTC (%u)"` (`0x8066c7e4`..`0x8066c844`).
- Boot log line 440: `[3.756565] jz-rtc jz-rtc.0: setting system clock to 2018-07-02 19:26:32 UTC (1530559592)`. This proves hctosys ran and that the unit's RTC domain was already initialised (not the 2014 default) and held 2018-07-02 19:26:32 UTC.
- Note `rtc_hctosys` only reads RTC at boot; if the driver probe is late the kernel still reads rtc0 after class init (observed log order).

### 4.2 Userspace time sync (observed in rootfs `usr/bin/hiby_player`)

`hiby_player` is stripped; addresses are ELF virtual addresses.

- `0x46c500`: helper `run_cmd_then_save_rtc(a0)`: `system(a0)` (PLT `0xa6fb90`) then `system("hwclock -w --utc")` (string at `0x936520`). It returns 0.
- `0x46e2e0`: startup clock sanity helper, called from `0x476e9c` (startup path near other init): calls `time()`/`localtime()`, checks `tm_year < 118` (year < 2018); if true executes `system("date 2018-07-01")` (`0x936bd0`) then `system("hwclock -w --utc")`. (If RTC was on 2014-08-21 or epoch, this resets system+RTC to 2018-07-01.)
- Date/time settings UI:
  - `0x4c7f44` calls the wrapper with buffer formatted by `snprintf` with format at `0x954ac0` = `"date -s %02d:%02d:00"` (setting clock hour/minute).
  - `0x4ca0e0` and `0x4ca104` call the wrapper after formatting with `0x954dd4` = `"date -s %02d-%02d-%02d"` and `0x954dec` = `"date -s %02d:%02d:%02d"` (date and time set).
  - Each `date -s` is immediately followed by `hwclock -w --utc`, writing system time (UTC) into the RTC through busybox hwclock/ioctl.
- `/sbin/hwclock` is a symlink to `../bin/busybox`; `/etc/localtime` is a TZif2 file. No `/etc/init.d/*` script or shell script found calling hwclock/rtc.
- No strings for `/dev/rtc`, `/sys/class/rtc`, `wakealarm`, or RTC ioctls were found in `hiby_player` (only the `hwclock` shell string); userspace alarm scheduling / RTC wake alarms are not used by the stock player. (Confidence: high for strings; maybe shell command invoked indirectly not found.)

## 5. Register access evidence summary (observed)

- `jzrtc_readl` expects and checks RTCCR.WRDY before reads (`0x803978c8` tests `0x80`).
- `jzrtc_writel` sequence at `0x803978a8`..`0x803979ec`:
  - `sw 0xa55a, 0x3c(base)` (WENR),
  - wait RTCCR.WRDY (`readl(0)` bit 7),
  - read WENR (`0x3c`) until bit31 set (value `< 0`),
  - wait WRDY (`readl(0)` bit 7),
  - write target `sw val, off(base)`,
  - wait WRDY (`readl(0)` bit 7).
  - `jz_rtc_probe`'s `request_threaded_irq` flags `0x28` = `IRQF_TRIGGER_LOW|IRQF_DISABLED` in 3.10 (observed literal; trigger polarity not verified in hardware).

## 6. Alarm, IRQ and wakeup (observed, with quirks)

### 6.1 Alarm registers/ops

- `jz_rtc_read_alarm` (`0x80397cf8`):
  - `jzrtc_readl(0x08)` -> `rtc_time_to_tm` -> stored in drvdata+0x8c (cached `struct rtc_time`), then `memcpy(wkalrm+4, cached, 0x24)`.
  - `alarm->enabled = (RTCCR >> 3) & 1` (uses AIE bit, not AE)
  - `alarm->pending = (RTCCR >> 4) & 1` (AF)
- `jz_rtc_set_alarm` (`0x80397bd0`):
  - If `alarm->enabled` (byte 0 of `rtc_wkalrm`):
    - `rtc_tm_to_time(&alarm->time)` -> `jzrtc_writel(0x08, sec)` (RTCSAR)
    - read RTCCR, write `(RTCCR & ~0x10) | 0xc` => clears AF, sets AIE(bit3)=1 and AE(bit2)=1.
  - If disabled:
    - read RTCCR, write `RTCCR & ~0x1c` => clears AF, AIE, AE.
  - It does **not** update the cached alarm `rtc_time` at drvdata+0x8c (only `read_alarm` does).
- `jz_rtc_alarm_irq_enable` (`0x80397a10`):
  - Takes mutex at drvdata+0x3c.
  - If `enabled != 0`: reads RTCCR, writes `RTCCR & ~0x1c` (clear AF/AIE/AE), then falls through.
  - Both paths then read RTCCR and write `(RTCCR & ~0x10) | 0xc` (clear AF, set AIE and AE).
  - **Observed quirk / likely bug:** the `enabled == 0` path ends with AIE=AE=1 just like enable; it skips only the preceding clear. Only `jz_rtc_set_alarm(enabled=0)` truly clears alarm bits. Impact depends on which core ioctl path is used (`RTC_AIE_OFF` calls `alarm_irq_enable(0)`; `rtc_sysfs_set_wakealarm` uses `rtc_set_alarm` and via core may also invoke alarm IRQ enable). Hardware behaviour untested.

### 6.2 IRQ handling

- IRQ resource = 40; `request_threaded_irq` handler `0x80398180`, thread_fn NULL, flags `0x28`, name `"rtc 1Hz and alarm"`.
- Hard IRQ handler `jz_rtc_interrupt` (`0x80398180`):
  - `disable_irq_nosync(drvdata->irq)`
  - `queue_work_on(cpu=1, system_wq? at 0x80692780, work=&drvdata->work)` ; returns `IRQ_HANDLED` (1).
- Work `jzrtc_irq_work` (`0x803981c0`):
  - Reads RTCCR; if AF (`0x10`) set:
    - validates cached alarm time at drvdata+0x8c (fields year/month/day/hour/min/sec range checks; year == -1 special case);
    - if valid, clears AE/AIE/AF (`RTCCR & ~0x1c`) and reports alarm event `0xa0` (RTC_IRQF|RTC_AF);
    - if invalid, reports event without clearing? (observed code path sets event 0xa0, leaves RTCCR bits except eventual bit4 handling).
  - If 1HZ flag (`0x40`) set: clears bit6 and reports update event `0x90` (RTC_IRQF|RTC_UF).
  - Calls `rtc_update_irq(rtc, 1, events)` when events nonzero.
  - Writes RTCCR back via `jzrtc_writel(0, new)` if changed.
  - `enable_irq(drvdata->irq)`.
- `jz_rtc_proc` (`0x80397b44`): reads RTCGR (`0x0c`) and RTCCR bit5 (`0x20` 1HZIE); prints `"RTC regulator"`+`": 0x%08x"` and `"update_IRQ"`+`: yes/no` (`yes` at `0x80622914`, `no` at `0x80623760`). This is the driver's `/proc/driver/rtc` contribution.

### 6.3 Wakeup / sysfs

- `device_init_wakeup(&pdev->dev, 1)` in probe creates the wakeup source (`/sys/devices/platform/jz-rtc.0/power/wakeup`); no device-tree wakeup property needed.
- `jz_rtc_suspend`/`resume` call `irq_set_irq_wake(irq,1/0)` whenever `device_may_wakeup(&pdev->dev)` is true (fields observed pdev+0x70 bit0 and pdev+0xa8). So IRQ 40 alarm can be an interrupt wake source in suspend, assuming the platform suspend/INTC path is used.
- RTC core sysfs handlers present at `0x80397310` (max_user_freq), `0x8039733c` (name), `0x803973bc` (time), `0x8039740c` (date), `0x80397464` (since_epoch), `0x803974b4` (wakealarm show), `0x8039750c` (wakealarm store), `0x80397600` (hctosys). `rtc_device_register` calls `rtc_dev_prepare`, `device_register`, `rtc_dev_add_device`, `rtc_sysfs_add_device`, `rtc_proc_add_device` (`0x80394d94`..`0x80394dd8`).
- `rtc_sysfs_set_wakealarm` (`0x8039750c`): reads current time; parses wakealarm string, supports `+seconds` prefix (`'+' = 0x2b`); if time is in past/zero adjusts to `now+0x12c` (300 s) in some paths; calls `rtc_read_alarm`, `rtc_time_to_tm`, `rtc_set_alarm`. This is standard core behaviour, not driver-specific.
- `/dev/rtc0` created by `rtc_dev_prepare`/`rtc_dev_add_device`; RTC core creates `/sys/class/rtc/rtc0/*`.

## 7. Hibernate and RTC reset helpers outside the driver

### 7.1 `setup_init` / `reset_keep_power` / `rtc_is_enabled` (observed)

- `setup_init` (`0x806ea85c`, called from `0x806ea8d0`) calls `cpm_reset` and `reset_keep_power` (`0x800138f8`), then stores its return value at global `0x80752180`.
- `reset_keep_power` (`0x800138f8`) talks directly to RTC base `0x10003000`:
  - reads `WKUPPINCR` (`0x10003048`), clears bit0 (`& ~1`),
  - waits RTCCR.WRDY, writes WENR=0xa55a at `0x1000303c`, waits WEN bit31, waits WRDY,
  - writes modified `WKUPPINCR` at `0x10003048`, waits WRDY, returns 0 (or -1 on WRDY timeout).
  - X1000 PM §17.5.12: `WKUPPINCR[3:0] P_RST_EN`: `0xB` enables WKUP long-press chip reset, other values disable. So clearing bit0 changes 0xB->0xA and disables/extinguishes that reset setting (inferred from doc).
- `rtc_is_enabled` (`0x80012660`): `return *(u32*)(0x80752180) == 0` (via `sltiu v0,v0,1`). Since `setup_init` stores `reset_keep_power()`'s result (0 on success), this returns true after successful init. It is stored in a board function-pointer table at `0x805c09a8`; no direct in-kernel `jal` caller was found. It is **not** used by the RTC driver itself; likely a board/BSP helper exposed to Wi-Fi/BT or other board code.

### 7.2 `jz_hibernate` (observed)

- `jz_hibernate` (`0x800134b4`) directly manipulates the RTC hibernate registers (base `0x10003000`, KSEG1):
  - waits WRDY;
  - writes `HWFCR (0x24) = 0x7fe0` via WENR sequence (field HWFCR=0x3ff => glitch filter ≈ 0x3ff*32 RTCLK cycles);
  - writes `HRCR (0x28) = 0x800` (field HRCR=1 => 125 ms hibernate reset assert);
  - writes `HWRSR (0x30) = 0`;
  - writes `HWCR (0x2c) = 8` (EPDET field=1, **EALM=0**);
  - writes `HCR (0x20) = 1` (PD=1, trigger power-down);
  - calls `jz_notifier_call(2,5,0)`, then writes `RTCCR |= 1` through the RTC write protocol and loops on `HCR` printing (observed infinite print loop at `0x800138e0` if it returns).
- **Important inference:** hibernate wake by RTC alarm requires `HWCR.EALM=1` (X1000 PM §17.5.8). This helper writes `HWCR=8` which sets **EALM=0**, so this specific path does not enable alarm wake from core-power-down hibernate. The driver probe preserves whatever EALM was present (`HWCR = 0x2d52d2d0 | (old&7)`). No direct in-kernel caller of `jz_hibernate` was found; its pointer appears in a board function-pointer table at `0x805c09e4` (`reset_keep_power` at `0x805c09e8`). Whether actual hibernation is ever entered from stock userspace is unknown (likely not).

## 8. The 32 kHz clock source(s) and `rtc32k`

### 8.1 SoC RTC timebase

- X1000 PM RTC chapter: RTC has dedicated `RTCLK` (32.768 kHz input/OSC) and `XRTCLK` (osc output) pins plus `PPRST_`, `WKUP_`, `PWRON`; "need external 32768Hz oscillator for 32KHz clock generation"; `RTCLK` can also be divided from `EXCLK` via `RTCCR.SELEXC=1` (and CPM.OPCR.ERCS=0).
- The Linux `jz-rtc` driver writes `RTCCR=1` (bit1 SELEXC = 0), so it selects the **OSC32K/RTCLK path**, and programs `RTCGR.NC1HZ=0x7fff` (32768 cycles per 1 Hz) with `ADJC=0`. It **never** enables SELEXC or uses EXCLK/512. Confidence: high from disasm + manual; actual board crystal presence inferred from R3 Pro having working RTC across power cycles (boot log old time).
- The driver does **not** call `clk_get`/`clk_enable` for an RTC clock; `clk_disable/clk_put` in remove reference an unset field. X1000 PM CPM chapter says an RTC clock gate exists in the clock-gate register (bit 27 in the CLKGR table line), but this kernel does not touch it; whether the bootloader leaves it enabled or it is always-on is **unknown** (observed that RTC works, so APB access is enabled in practice).
- No DT clock/regulator properties; platform resources only memory + IRQ.

### 8.2 `rtc32k` pin helper (observed; separate from RTC timebase)

- `rtc32k_init` (`0x800197c0`):
  - calls `gpio_request(58, "rtc32k")` (string `0x80614f2c`; failure printk `"[Error] request rtc32k gpio fail!\n"` `0x80614f34`);
  - zeroes refcount at `0x80752320`; on success sets inited flag `0x80752324=1`.
  - Boot log line 374: `[2.778435] gpio_request GPIO 58 , name rtc32k` (during Wi-Fi power-up).
- `rtc32k_enable` (`0x80019810`):
  - lazy-calls `rtc32k_init` if not inited;
  - atomic `ll/sc` increments refcount at `0x80752320`;
  - if old refcount == 0, calls `jzgpio_set_func(port=1, func=0, mask=0x04000000)` => port B bit 26 = **PB26 = GPIO58**, function 0.
- `rtc32k_disable` (`0x80019868`):
  - lazy-init; if refcount > 0 decrements atomically;
  - if old refcount == 1, calls `jzgpio_set_func(port=1, func=6, mask=0x04000000)`.
- GPIO mux semantics (observed in `gpio_set_func` `0x80017e80` + X1000 PM §19.4.1):
  - `jzgpio_set_func(port, func, mask)` treats the `func` argument as a bitmask written to the port's `INT (8), MSK (4), PAT1 (2), PAT0 (1)` selection bits. `func=0` sets INT=MSK=PAT1=PAT0=0; X1000 PM table 19-3 says PB26 **FUNCTION0 = `rtc32k(o)`** (output). `func=6` sets MSK=1,PAT1=1 => GPIO input (high-Z). So enable selects the `rtc32k` clock output; disable tri-states the pin as GPIO input.
  - X1000 PM confirms GPIO58=PB26 and FUNCTION0 is `rtc32k(o)`; PB27 is `exclk(o)`.
- Consumers (all observed in vmlinux):
  - `bcm_wlan_power_on` (`0x8001234c`) calls `rtc32k_enable()` unconditionally before powering the AP6256 (also calls `jzmmc_clk_ctrl` / GPIO reset logic).
  - `bcm_wlan_power_off` (`0x80012454`) stores wlan power state and calls `rtc32k_disable()` only if `get_ap6212_bt_power_state()` returns 0.
  - `power_switch` (`0x80012520`, BT power path controlled via GPIO82/83/84 and mutex) calls `rtc32k_enable()` when on; when off calls `rtc32k_disable()` only if `get_ap6212_wlan_power_state()` returns 0.
  - `rtc32k_enable/disable/init` pointers appear in a board function-pointer table at `0x805c0c14/0x805c0c18/0x805c0c1c` (exported/board ops; Wi-Fi driver uses them).
- **Conclusion (confidence high for wiring, inferred function):** this is a shared reference-counted 32.768 kHz clock output to the AP6256 Wi-Fi/BT combo (LPO/sleep clock), enabled whenever either WLAN or BT is powered and disabled when both are off. It is independent of the SoC RTC timebase (dedicated RTCLK/XRTCLK pins). It is *not* used to clock the RTC counter.

## 9. AXP202 RTC check (observed)

- Full symbol scan of `vmlinux.elf` for `axp` shows only AXP MFD/regulator/battery/charger/GPIO/ADC/power-off (`axp_mfd_probe 0x8039cc5c`, `axp_battery_init 0x8039e8a4`, `axp_power_off 0x8039d630`, etc). No AXP RTC symbols, no AXP RTC class registration, no strings tying AXP to rtc.
- `rtc_device_register` is called only from `jz_rtc_probe` (observed single call site in RTC core usage; boot log registers only `jz-rtc` as `rtc0`).
- AXP202 I2C node `2-0034` (drivers/mfd/axp_mfd) is present on i2c2 per hw.md/boot log; its RTC hardware, if present on the PMIC, is not exposed or programmed by this kernel. Whether the AXP202 RTC domain supplies backup power to the X1000 RTC or is battery-backed is **unknown** from kernel code (no register access).
- AXP202 power-off (`axp_power_off`) only controls PMIC rails; wake from AXP IRQ (GPIO85) is separate from the RTC alarm path.

## 10. Sysfs / proc surface (observed from core code, not device-tested)

- `/dev/rtc0` (character device; from `rtc_dev_prepare`/`rtc_dev_add_device`).
- `/sys/class/rtc/rtc0/` standard entries (handlers exist in vmlinux):
  - `name` (`0x8039733c`), `date` (`0x8039740c`), `time` (`0x803973bc`), `since_epoch` (`0x80397464`), `max_user_freq` show/set (`0x80397310`/`0x80397368`), `wakealarm` show/set (`0x803974b4`/`0x8039750c`), `hctosys` (`0x80397600`, returns yes when device name matches `rtc0`).
  - `device` symlink to platform device `jz-rtc.0`; `/sys/devices/platform/jz-rtc.0/power/wakeup` from `device_init_wakeup(true)`.
- `/proc/driver/rtc` via `rtc_proc_add_device`/`rtc_proc_show`; `jz_rtc_proc` adds `RTC regulator: 0x........` and `update_IRQ: yes|no` lines (IC regulator/1HZIE state).
- No rootfs script or stock app was found reading/writing `/sys/class/rtc*` or `/dev/rtc*`; user time setting is only through `hwclock` shell calls (§4.2).

## 11. Open questions / static limits

1. **Alarm disable quirk** in `jz_rtc_alarm_irq_enable(0)` (observed code sets AIE/AE=1). Whether this breaks `RTC_AIE_OFF` or whether core paths mostly use `set_alarm` was not tested on hardware; verify with a read-only register dump if possible.
2. **IRQ trigger flag 0x28** (low-level + disabled) and IRQ 40 to INTC mapping: resource is observed, but actual hardware alarm interrupt behaviour and wake from deep sleep are untested.
3. **Hibernate alarm wake**: X1000 needs `HWCR.EALM=1`; `jz_hibernate` sets `HWCR=8` (EALM=0). It is unknown whether any other path sets EALM=1 or whether hibernate is reachable in stock firmware.
4. **CPM RTC clock gate**: driver does not enable a clock; bootloader/always-on state not verifiable statically.
5. **32 kHz source on the PCB**: X1000 PM says external 32.768 kHz crystal on RTCLK/XRTCLK or EXCLK/512; the kernel selects oscillator (SELEXC=0). Board photos/dumps do not show crystal; assume fitted because RTC kept 2018 time across power cycle (boot log).
6. **`rtc32k` consumers**: inferred AP6256 LPO 32 kHz sleep clock from call sites and PM PB26 FUNCTION0 name; actual AP6256 clock requirement/net connection not confirmed from schematic (not available).
7. **AXP202 RTC hardware**: not used by kernel; I2C RTC registers/alarm/backup wiring unknown (datasheet not inspected).
8. **`rtc_is_enabled`** semantic is odd (returns 1 if `reset_keep_power()` returned 0 and clearing WKUPPINCR bit0); intended consumer is outside the static kernel (board ops table). Not needed for RTC timekeeping.
9. **Time zone**: `hiby_player` runs `date` and `hwclock --utc`; behavior depends on `/etc/localtime`/TZ environment not fully traced. Boot log prints UTC; default reset time is UTC.
10. **Read stability**: single read of RTCSR/RTCSAR instead of the datasheet-recommended double read; potential 1-second boundary race inferred, not observed.

## 12. Confidence summary

| Claim | Confidence | Kind |
|---|---|---|
| On-chip jz-rtc at 0x10003000, IRQ 40, mem resource 0x10003000..0x100030ff | high | observed |
| `jz-rtc.0` platform device/driver addresses & ops table 0x805b0654 | high | observed |
| Registers offsets/bits & WENR 0xa55a write protocol | high | observed + documented (X1000 PM) |
| Reset default 2014-08-21 12:00:00 UTC (0x806c8f24), HSPR "RTCV" marker | high | observed |
| Boot hctosys uses hardcoded rtc0; boot log time 2018-07-02 19:26:32 UTC | high | observed |
| hiby_player `hwclock -w --utc` on date/time set and startup <2018 reset to 2018-07-01 | high | observed |
| Alarm bits/quirk in `alarm_irq_enable(0)`; IRQ work & debug prints | high for code; impact unknown | observed |
| Suspend/resume IRQ wake via device_may_wakeup + irq_set_irq_wake | high | observed |
| rtc32k is PB26/GPIO58 func0 output, refcounted, used by AP6256 WLAN/BT power | high for kernel wiring; AP6256 purpose inferred | observed/inferred |
| RTC timebase is OSC32K/RTCLK, SELEXC=0, RTCGR NC1HZ=0x7fff | high | observed + documented |
| No AXP202 RTC driver/registration | high | observed |
| Hibernate helper sets HWCR=8 (EALM=0) | high for code; practical reachability unknown | observed |
