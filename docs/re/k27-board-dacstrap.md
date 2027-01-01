# k27 — board init, machine drivers, GPIO19 `dac_choice` strap, buttons/boot, board version

Role: `k27-board-dacstrap`. Static RE only: the device, adb, USB and hardware were not used and no firmware code was executed.
Artifact: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (stock fw 2.2 Linux 3.10.14, symbols intact; `.kernel` base `0x80010000`).
Other files consulted read-only: stock rootfs `firmware/firmware/v2.2-mirror-extracted/` (`usr/bin/hiby_player` strings), `dumps/2027-01-01-stock/mtd0-uboot.bin` (strings only for the U-Boot board banner).
Labels: **[O]** observed in the artifact, **[I]** inferred/intepretation, confidence H/M/L. Prior reports `hw.md`, `audio.md`, `verify-a.md`, `verify-b.md`, `k06-hbc3000.md`, `k07-es9218.md`, `k13-touch.md` were read first; only corrections/new material are called out.

---

## 1. Short version

- The kernel has **no dynamic board-info/board-revision object**. Board setup is a set of hand-written init functions and compile-time tables: `board_base_init` (`0x806ea5e0`) registers 27 platform devices plus 3 I²C board-info arrays; `sound_info_register` (`0x8001219c`) registers six sound-related platform devices; `setup_gpio_pins` (`0x806eb810`) installs four X1000 GPIO chips and applies a 12-entry pin-mux table; `hw_version_detect` (`0x806ea690`) only hard-codes HBC version 3000 and drives GPIO62 high. **[O] H**
- GPIO19 is the DAC-family strap: **high (1) = CS43131**, **low (0) = ES9218/ES9219**. It is requested as an input, read and released independently **six times** (not three): in board helper `r3pro_dac_choice_by_io`, in both ES9218 probes, in `r3pro_platform_probe`, in `cs43131_i2c_probe`, and in the CS43131 machine `chip_probe`. **[O] H**
- `r3pro_dac_choice_by_io` (`0x80011cf0`) is used by the board `gpio-sw-regulators` callbacks: when the strap is 1 (CS43131), the ES9218 `GPIO_AMP_PWR` GPIO35 regulator setup/teardown is skipped and logs `CARD: es9218 platform regu not use`. **[O] H**
- Two independent read-only sysfs attributes named `dac_choice` exist (one in each machine driver); only the machine driver matching the strap reaches `sysfs_create_group`, so a normal boot exposes one `/sys/devices/platform/ingenic-r3pro-{es9218,cs43131}/dac_choice`. Shows `"1"` for CS43131, `"0"` for ES9218/ES9219. Literal mode is `0x1a4` = **0644**, not 0444; `store == NULL`. **[O] H** (correction to verify-a wording).
- Machine drivers: platform driver `ingenic-r3pro-es9218` (`0x806dfcd0`, probe `r3pro_platform_probe` `0x8040e69c`) and `ingenic-r3pro-cs43131` (`0x806df8f0`, probe `chip_probe` `0x8040dcf8`), both registered unconditionally as platform devices by `sound_info_register`; the wrong one returns `-EINVAL` after the strap check. **[O] H**
- ES9218 I²C platform data (`0x80697ac8`): reset 37, balanced reset 53, channel select 32, dual flag 1, two I²C addresses 0x48/0x49, plus flags. CS43131 I²C platform data (`0x80697aec`) is one int: 37. CS43131 machine platform data (`0x80697950`) is a 6-entry GPIO list (53,37,-1,35,32,54). ES9218 machine platform data (`0x80697250`) has one unused `"GPIO_AMP_PWR"` entry with GPIO -1; `r3pro_platform_probe` never reads `pdev->dev.platform_data`. **[O] H** (unused: [O]; reason unknown)
- Buttons: `gpio-keys` has 2 buttons — Previous at GPIO60/PB28, code 165, active low (`"prev key"`) and Power at GPIO63/PB31, code 116, active low, wakeup (`"power key"`). GPIO60/PB28 is X1000 `BOOT_SEL0`; kernel treats it only as a key; U-Boot/PM doc uses the same pin as USB-boot select (from verify-b/X1). ADC keys are a separate platform device (`adc_key`, pdata `0x806968a0`). **[O] for kernel data; boot-key link inferred/hardware-documented.**
- Board identity: `get_system_type` (`0x800108c0`) and `get_board_type` (`0x80011e74`) both return the same constant string `"r3pro"` (`0x80612d60`). `/proc/cpuinfo` prints it for `system type` and `Hardware`; there is no PCB revision/version field in the kernel. `hw_version_detect` is not a revision detector. **[O] H / [I] for `/proc` output not run**

---

## 2. Board init and board information

### 2.1 `board_base_init` @ `0x806ea5e0` (file: vmlinux.elf)

Observed flow (disassembly):

1. `jal sound_info_register` (`0x8001219c`).
2. Loop over **27** entries at `0x8071ef10` .. `0x8071f053`, stride `0xc`: `{struct platform_device *pdev; const void *pdata; size_t size;}`.
   - If `size != 0`: `platform_device_add_data(pdev, pdata, size)` (`0x26566c`).
   - `platform_device_register(pdev)` (`0x2659c0`).
3. `i2c_register_board_info(2, 0x8071f06c, count@0x80697ac0=3)`
4. `i2c_register_board_info(1, 0x8071f0e4, count@0x80697ac4=3)`
5. `i2c_register_board_info(0, 0x8071f15c, count@0x80697af0=3)`
6. `sa_set_sau_verify(1)` (`0x803c818c`).
7. Returns 0. **[O] H**

Initcall pointers: `board_base_init` at `0x8072960c`; `setup_gpio_pins` at `0x80729618`; `hw_version_detect` at `0x80729634` (same initcall table region as `reset_init`, `tcu_init`, `x1000_pm_init`). **[O] H**

### 2.2 The 27 board platform devices (`0x8071ef10`, stride 0xc)

| # | pdev | name | id | pdata | size |
|---:|---|---|---:|---:|---:|
| 0 | `0x806968f8` | `gpio-keys` | -1 | 0 | 0 |
| 1 | `0x8069a768` | `jz-uart` | 0 | 0 | 0 |
| 2 | `0x8069a5c0` | `jz-uart` | 2 | 0 | 0 |
| 3 | `0x8069bcf0` | `jzmmc_v1.2` | 0 | `0x80698244` | 0x34 |
| 4 | `0x8069bb48` | `jzmmc_v1.2` | 1 | `0x80698210` | 0x34 |
| 5 | `0x80698460` | `bt_power` | -1 | 0 | 0 |
| 6 | `0x8069b300` | `jz-asoc-aic` | -1 | 0 | 0 |
| 7 | `0x8069b4a8` | `jz-asoc-aic-dma` | -1 | 0 | 0 |
| 8 | `0x8069afb0` | `jz-asoc-pcm` | -1 | 0 | 0 |
| 9 | `0x8069b158` | `jz-asoc-pcm-dma` | -1 | 0 | 0 |
| 10 | `0x8069aab8` | `pcm dump` | -1 | 0 | 0 |
| 11 | `0x8069ac60` | `spdif dump` | -1 | 0 | 0 |
| 12 | `0x80699f20` | `jz-dwc2` | -1 | 0 | 0 |
| 13 | `0x80699bd0` | `jz-pwm` | -1 | 0 | 0 |
| 14 | `0x8069a910` | `jz-fb` | -1 | `0x8069c888` | 0x90 |
| 15 | `0x8069c6e0` | `pwm-backlight` | 0 | 0 | 0 |
| 16 | `0x8069be98` | `jz-dma` | -1 | 0 | 0 |
| 17 | `0x8069a0c8` | `jz-rtc` | 0 | 0 | 0 |
| 18 | `0x80699d78` | `jz-efuse-v13` | 0 | `0x8069654c` | 4 |
| 19 | `0x8069a270` | `jz-sfc` | 0 | `0x80696b40` | 0x1c |
| 20 | `0x8069b9a0` | `jz-i2c` | 0 | 0 | 0 |
| 21 | `0x8069b7f8` | `jz-i2c` | 1 | 0 | 0 |
| 22 | `0x8069b650` | `jz-i2c` | 2 | 0 | 0 |
| 23 | `0x80696150` | `gpio-sw-regulators` | -1 | `0x80696120` (static pdata) | 0 |
| 24 | `0x806962f8` | `sa-config` | -1 | 0 | 0 |
| 25 | `0x806966f8` | `adc_key` | 0 | `0x806968a0` (static pdata) | 0 |
| 26 | `0x80696550` | `earpods_adc` | 0 | `0x80696af8` (static pdata) | 0 |

Note: the `pdata` column is the table payload passed to `platform_device_add_data`; the pdevs for `gpio-keys`, `gpio-sw-regulators`, `adc_key` and `earpods_adc` already contain a static `dev.platform_data` pointer at pdev+`0x68` (shown in parentheses). **[O] H**

### 2.3 `sound_info_register` @ `0x8001219c`

`platform_add_devices(0x8071f054, 6)` (`0x800121ac`). Six platform devices, all registered on every boot: **[O] H**

| # | pdev | name (`pdev->name` ptr) | `dev.platform_data` @ pdev+0x68 |
|---:|---|---|---|
| 0 | `0x80697258` | `sa_sound_switch` (`0x806134c0`) | `0x80697910` |
| 1 | `0x80697400` | `ingenic-r3pro-cs43131` (`0x806134d0`) | `0x80697950` |
| 2 | `0x806975a8` | `cs43131-codec` (`0x806134e8`) | 0 |
| 3 | `0x806970a8` | `ingenic-r3pro-es9218` (`0x806134a8`) | `0x80697250` |
| 4 | `0x80696f00` | `es9218-codec` (`0x80613498`) | 0 |
| 5 | `0x80697750` | `hbc2500` (`0x806134f8`) | `0x80697958` |

`sa_sound_switch` pdata `0x80697910` = `{0x80697990, 2}`; two switch entries (headphone/headset and balance) with `switch_detect`/`switch_report` callbacks (`0x80011fdc`/`0x80011ea8`). `hbc2500` pdata is covered in `k06-hbc3000.md` (ops at `0x80697958`, JTAG/control GPIOs 46/44/45/47, 41/42/40/39). **[O] H**

### 2.4 I²C board info (`i2c_board_info`, 0x28 bytes each: type[20], flags u16, addr u16, platform_data ptr at +0x18)

| Bus | Array | Entry | type | addr | pdata |
|---:|---:|---:|---|---:|---:|
| 2 | `0x8071f06c` | `0x8071f06c` | `cw201x` | `0x62` | `0x80697b38` |
| 2 | | `0x8071f094` | `lp5562` | `0x30` | `0x80697b54` |
| 2 | | `0x8071f0bc` | `kx126` | `0x1e` | `0x80697b78` |
| 1 | `0x8071f0e4` | `0x8071f0e4` | `sau` | `0x3d` | `0x80697b94` |
| 1 | | `0x8071f10c` | `cs43131-codec` | `0x30` | `0x80697aec` |
| 1 | | `0x8071f134` | `es9218` | `0x48` | `0x80697ac8` |
| 0 | `0x8071f15c` | `0x8071f15c` | `ft6x06_ts` | `0x38` | `0x80697b20` |
| 0 | | `0x8071f184` | `gslX680_ts` | `0x40` | `0x80697b98` |
| 0 | | `0x8071f1ac` | `GT9XX-TS` | `0x5d` | `0x80697af4` |

All flags/irq fields are 0 in these entries. Touch pdata fields are decoded in `k13-touch.md` (reset GPIO99, INT GPIO87, regulator `axp_ldo4`). **[O] H**

### 2.5 `setup_gpio_pins` @ `0x806eb810` and the pin-mux table `gpio_ss_table` @ `0x8069c044`

- Initializes 4 `jz_gpio_chips` structs at `0x80699724` (size `0x110` each; banks PA/PB/PC/PD inferred from index and GPIO A..D strings).
- Count at `0x8069c040` = **12**. Each entry is 16 bytes: `{const char *name; int chip; int func; unsigned mask;}`.
- For each entry: validates `chip < 4`; checks/ORs the pin mask into `chip->requested_mask` (offset +0x1c), panics on overlap (`"same gpio already set before this line!"` at `0x80614d68`); calls `gpio_set_func(chip, func, mask)` (`0x80017e80`).
- Then requests 4 GPIO IRQ chains (IRQs `25..28` = `0x19 - bank`), registers 4 GPIO chips (`gpiochip_add`) and calls `gpio_ss_check` (`0x806eb51c`). **[O] H**

| # | name (`0x8069c044` + n*0x10) | chip | func | mask | Pins (inferred) |
|---:|---|---:|---:|---:|---|
| 0 | `msc0-pa-4bit` | 0 (PA) | 1 | `0x03f00000` | PA20–25 |
| 1 | `msc1` | 2 (PC) | 0 | `0x0000003f` | PC0–5 |
| 2 | `i2c0` | 1 (PB) | 0 | `0x01800000` | PB23–24 |
| 3 | `i2c1-pc` | 2 (PC) | 0 | `0x0c000000` | PC26–27 |
| 4 | `i2c2` | 3 (PD) | 1 | `0x00000003` | PD0–1 |
| 5 | `uart0` | 2 (PC) | 0 | `0x00003c00` | PC10–13 |
| 6 | `uart2-pc` | 2 (PC) | 1 | `0x80000000` | PC31 |
| 7 | `pcm` | 2 (PC) | 0 | `0x000002c0` | PC6,7,9 |
| 8 | `i2s` | 1 (PB) | 1 | `0x00000016` | PB1,2,4 |
| 9 | `slcd` | 0 (PA) | 1 | `0x0000ffff` | PA0–15 |
| 10 | `slcd` | 1 (PB) | 1 | `0x00160000` | PB17,18,20 |
| 11 | `sfc` | 0 (PA) | 1 | `0xfc000000` | PA26–31 |

The exact masks are **[O] H**; the human-readable pin translation is **[I] M**. Note the table's `i2s` mask covers PB1,2,4 only (not PB0/PB3), and `slcd` PB mask is PB17/18/20 only; compare hw.md's broader pin lists. Open question in §8.

---

## 3. GPIO19 `dac_choice` strap and sysfs

### 3.1 Strap helper `r3pro_dac_choice_by_io` @ `0x80011cf0`

File: vmlinux.elf, `.kernel`; strings `r3pro_dac_choice` @ `0x80613258`, `err r3pro dac choice by io\n` @ `0x8061326c`, `CARD: es9218 platform regu not use\n` @ `0x80613288`.

Flow (observed instructions):
1. `v0 = 19` (`0x13`); `gpio_request(19, "r3pro_dac_choice")`; the delay slot stores 19 into global **`0x80696130`** (this is the GPIO number, not return code).
2. If `gpio_request` returns 0: `gpio_direction_input(19)`; `__gpio_get_value(19)`; if non-zero store **1** at `0x80696134`, else store **0**; `gpio_free(19)`; return `0x80696134`.
3. If `gpio_request` fails: calls `gpio_free(19)` anyway (observed oddity), prints `err r3pro dac choice by io\n`, returns `-1`.

**[O] H.** The value variable `0x80696134` is read only inside this helper (to return it); the sysfs show functions use their own copies of the strap, not this global (see 3.3). If the request fails and returns `-1`, the GPIO-regulator caller treats it like the ES path (only exact value 1 skips). **[O]/[I]**

Callers (only): `gpio_regulator_gpio_init` @ `0x80011dd0` and `gpio_regulator_gpio_deinit` @ `0x80011d84` (both `jal 0x80011cf0`). **[O] H**

### 3.2 GPIO-sw-regulators and the CS43131 skip (`0x80696120`)

`gpio-sw-regulators` platform device (`0x80696150`) has static pdata at **`0x80696120`**:

| off | value | meaning |
|---:|---|---|
| +0x00 | `0x80011dd0` | per-regulator `init(entry)` callback (`gpio_regulator_gpio_init`) |
| +0x04 | `0x80011d84` | `deinit(entry)` callback (`gpio_regulator_gpio_deinit`) |
| +0x08 | `1` | regulator count |
| +0x0c | `0x80696138` | array of `count` entries (stride `0x18`) |

Entry 0 at `0x80696138`: `+0x00 = 0x8061331c` (`"GPIO_AMP_PWR"`), `+0x04 = 0`, `+0x08 = 35` (GPIO), `+0x0c = 0` (level), `+0x10 = 0`, `+0x14 = 0x806964a0` (regulator init-data/info pointer). **[O] H**

In `gpio_regulator_gpio_init` (`0x80011dd0`) / `deinit` (`0x80011d84`):
- Call `r3pro_dac_choice_by_io()`.
- If return **1** (CS43131): log `CARD: es9218 platform regu not use\n` and return 0 **without** requesting/freeing the GPIO.
- Otherwise (0 or -1): `gpio_request(entry->name, entry->gpio)`, `gpio_direction_output(gpio, entry->level)`, `__gpio_set_value(gpio, level)`, log `gpio_regulator_gpio_init %d` with readback; deinit calls `gpio_free(gpio)`. **[O] H**

So on a CS43131 unit the generic `GPIO_AMP_PWR` GPIO35 regulator callback is a no-op; on ES9218/ES9219 it claims and drives GPIO35. `gpio_regulators_probe` (`0x802386c0`) still registers the regulator; the callback returning 0 is treated as success. **[O]/[I]**

### 3.3 Six independent GPIO19 reads (all use label `"r3pro_dac_choice"`)

Every site opens GPIO19, reads it, stores its own cached value, and frees GPIO19. A change after probe does not update any cached value. **[O] H**

| # | Function | Addr | GPIO/value globals | Strap result | Log / action |
|---:|---|---|---|---|---|
| 1 | `r3pro_dac_choice_by_io` | `0x80011cf0` | `0x80696130` / `0x80696134` | returns 0/1 (or -1 on request error) | `err r3pro dac choice by io\n`; used by GPIO-regulator callbacks |
| 2 | `es9218_core_probe` | `0x80404560` | `0x806d0504` / `0x806d0508` | high (1) -> refuse `-EINVAL` (-22) | `es9218-i2c dac probe error,the dac is cs43131\n` @ `0x80679344` |
| 3 | `es9218_platform_probe` | `0x80405954` | `0x806d0838` / `0x806d083c` | high (1) -> refuse `-22` | `es9218 platform dac probe error,the dac is cs43131\n` @ `0x80679484` |
| 4 | `cs43131_i2c_probe` | `0x80403d9c` | `0x806d0330` / `0x806d0334` | low (0) -> refuse `-22` | `CARD: cs43131 platform dac error\n` @ `0x8067927c` |
| 5 | `r3pro_platform_probe` | `0x8040e69c` | `0x806dfec0` / `0x806dfebc` | high (1) -> refuse `-22`; low -> continue | on low: `gpio_request(54,"r3pro_mute")`, `gpio_direction_output(54,0)`, does not free 54; on high: `r3pro_es9218 r3pro_platform_probe the dac is cs43131\n` @ `0x8067c438` |
| 6 | CS43131 machine `chip_probe` | `0x8040dcf8` | `0x806dfadc` / `0x806dfae0` | high (1) -> continue; low (0) -> refuse `-22` | always calls `hbc3000_set_codec_type(high?4:3)` and `hbc3000_set_signal_type(high?0:1)` first; on low logs `CARD: es9218 platform card error\n` @ `0x8067c2dc` and returns `-22` |

Notes:
- Sites 5/6 also check `sysfs_create_group` only on the matching branch (see 3.4). **[O] H**
- `es9218_core_probe` and `es9218_platform_probe` also register their codec/DAI only on the ES branch. **[O] H**
- `chip_probe` sets HBC codec/signal type before deciding to fail; on an ES unit this call still occurs during the failed CS43131 driver probe. Impact not measured. **[O] H** (ordering), **[I]** (effect harmless/likely overwritten/confirmed by actual HBC driver setup; see open questions).

### 3.4 The two `dac_choice` sysfs attributes

Both are `struct device_attribute` (or attribute) entries with name `dac_choice`, literal mode `0x1a4` = 0644, a `show` callback and `store == NULL`. They are **not** the same object and are in different machine driver objects. **[O] H**

| Driver | Attribute struct | name | mode | show | attrs array | attribute_group | created by | cached value |
|---|---|---|---:|---|---|---|---|---|---|
| ES9218 machine | `0x806dff6c` | `0x8067c420` `"dac_choice"` | `0x1a4` | `r3pro_dac_get` @ `0x8040e9d0` | `0x806dfec4` -> `{0x806dff6c, 0}` | `0x805b8be0` | `r3pro_platform_probe` @ `0x8040e760` (after strap==0) | `0x806dfebc` |
| CS43131 machine | `0x806dfbe8` | `0x8067c420` `"dac_choice"` | `0x1a4` | `r3pro_dac_get` @ `0x8040dffc` | `0x806dfb40` -> `{0x806dfbe8, 0}` | `0x805b8ab0` | `chip_probe` @ `0x8040ddbc` (after strap==1) | `0x806dfae0` |

Both show functions format with `sprintf(out,"%s", value==1 ? "1" : "0")` (ES path uses `"1"` @ `0x80677500` / `"0"` @ `0x8062129c`, format `"%s"` @ `0x8061dfe8`; CS path writes byte `'1'`/`'0'` into a stack buffer then `sprintf("%s", ...)`). **[O] H**

Only one of the two groups is created on a given boot because the non-matching machine driver returns `-22` **before** `sysfs_create_group`. The kobject is `pdev->dev.kobj`; with platform device names, the expected paths are `/sys/devices/platform/ingenic-r3pro-es9218/dac_choice` (ES) or `/sys/devices/platform/ingenic-r3pro-cs43131/dac_choice` (CS43131) — path spelling inferred from the device names; userspace does not hard-code it. **[O] H** for one group per boot; **[I] M** for exact path.

Correction: prior `verify-a.md`/`hw.md` called the mode 0444. The literal field is `0x1a4` = octal **0644**. There is no store callback, so reads are the only implemented operation; write behavior of the sysfs core was not run. **[O] H**.

### 3.5 Userspace consumer (rootfs)

`hiby_player` contains the literal shell fragment and strings (file: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`, `strings -a`):
- `find /sys/devices/platform -name dac_choice > /tmp/dac_choice.txt`
- `/tmp/dac_choice.txt`
- `json cfg choice cs43131`, `/usr/resource/ot_devices_1.json`
- `json cfg choice es9218`, `/usr/resource/ot_devices_0.json`

This matches hw.md's read-only check and shows the player selects `ot_devices_1.json` for CS43131 / `ot_devices_0.json` for ES9218/ES9219 by finding the sysfs file rather than assuming a path. **[O] H** for strings; exact parser logic not traced here (player roles own it).

---

## 4. Platform data and machine drivers for ES9218 / CS43131

### 4.1 ES9218 I²C platform data @ `0x80697ac8` (bus 1, addr `0x48`, type `es9218`)

Observed words (0x24 bytes, `i2c_board_info.platform_data` @ `0x8071f14c`):

| Off | Value | Role seen in `es9218_core_probe` (`0x80404560`) |
|---:|---:|---|
| 0x00 | 37 (`0x25`) | reset GPIO; `devm_gpio_request(..., "es9218 reset")`, direction output 0, stored core+0x48 |
| 0x04 | 53 (`0x35`) | balanced reset GPIO; only if +0x0c==1: request label `"es9218 bal reset"` @ `0x80679384`, output 0, core+0x4c |
| 0x08 | 32 (`0x20`) | channel-select GPIO; only if +0x0c==1: request label `"es9218 channel sel"` @ `0x80679398`, output 0, core+0x50 |
| 0x0c | 1 | dual-DAC enable flag -> core+0x54; if !=1 core+0x50/+0x4c/+0x08/+0x58 are zeroed |
| 0x10 | 0 | initial HP/bal mode -> core+0x58 (0 = single-ended) |
| 0x14 | 1 | keep-rails flag -> core+0x64 = (value>0); when set, power-down returns `-11` after asserting reset/state 3 (`k07-es9218.md` §2) |
| 0x18 | 0x48 | primary DAC I²C address -> core+0x04 |
| 0x1c | 0x49 | second DAC I²C address -> core+0x08 |
| 0x20 | 1 | flag -> core+0x60 = (value==1); no traced consumer (k07 open question) |

Labels/offsets from disassembly at `0x80404680`–`0x804047b0`; **[O] H** for values/offset use; role names for +0x10/+0x14 are from `k07-es9218.md` and match the instructions. `es9218_core_probe` also does `devm_regulator_bulk_get` with 4 supply names `es9218-avdd` @ `0x80613358`, `es9218-vcca` @ `0x80613364`, `es9218-avcc33` @ `0x80613370`, `es9218-avcc18` @ `0x80613380`. **[O] H**

### 4.2 CS43131 I²C platform data @ `0x80697aec` (bus 1, addr `0x30`, type `cs43131-codec`)

- `0x80697aec` = **37 (`0x25`)**, the only word before the next global (`0x80697af0` is the bus-0 i2c count = 3). `i2c_board_info.platform_data` @ `0x8071f124`.
- `cs43131_i2c_probe` (`0x80403d9c`) reads `client->dev.platform_data` at `0x78(client)`, and after `snd_soc_register_codec` stores its first word at global `0x80780f80` (`sw $v1, 0xf80($s5)`, `0x80403ed4`). **[O] H**
- Opportunity: value 37 equals `dac_rst_hp` / ES9218 reset GPIO; the pdata is likely the CS43131 reset GPIO. No read of global `0x80780f80+0` in the traced functions was found; `cs43131_probe` writes other fields of that global (`+4`, `+0xc`, ...), and machine `chip_probe` independently owns GPIO37. **[O] H** for store; **[I] M** for purpose; open question.

### 4.3 Machine platform devices, drivers and cards

| Machine | Platform driver struct | Driver name | Probe / remove / pm | Card struct | DAI links |
|---|---|---|---|---|---|
| ES9218/ES9219 | `0x806dfcd0` | `ingenic-r3pro-es9218` (`0x806134a8`) | `r3pro_platform_probe` `0x8040e69c`; `r3pro_platform_shutdown` `0x8040e584`; suspend `0x8040ecc0`; resume `0x8040e57c`; no remove ptr | `0x806dfd24`, name `"r3pro"` @ `0x80612d60`, `dai_link` @ +0x84 = `0x806dfecc`, num_links @ +0x88 = 2 | `r3pro-es9218-i2s` @ `0x806dfecc`; `r3pro-es9218-pcm` @ `0x806dff1c` |
| CS43131 | `0x806df8f0` | `ingenic-r3pro-cs43131` (`0x806134d0`) | `chip_probe` `0x8040dcf8`; `chip_remove` `0x8040db58`; `chip_shutdown` `0x8040e4d4` | `0x806df944`, name `"r3pro"` @ `0x80612d60`, `dai_link` @ +0x84 = `0x806dfb48`, num_links @ +0x88 = 2 | `r3pro-cs43131-i2s` @ `0x806dfb48`; `r3pro-cs43131-pcm` @ `0x806dfb98` |

Driver registration: `r3pro_platform_driver_init` @ `0x8070bcd4` registers `0x806dfcd0`; `chip_drv_init` @ `0x8070bcb4` registers `0x806df8f0` (`platform_driver_register` @ `0x265bc4`). Both probe functions are called on every boot because `sound_info_register` registers both platform devices unconditionally. **[O] H**

DAI link contents (observed first words):
- CS43131 i2s (`0x806dfb48`): name/cpu_dai `"r3pro-cs43131-i2s"`; `platform_name` `"jz-asoc-aic-i2s"`; `codec_name` `"cs43131-codec"`; `codec_dai_name` `"cs43131-hifi"`; `platform_of_node`/dma name `"jz-asoc-aic-dma"`; ops at `0x806dfbf8`.
- CS43131 pcm (`0x806dfb98`): `"r3pro-cs43131-pcm"`, cpu `"jz-asoc-pcm"`, codec `"cs43131-codec"`, dai `"cs43131-hifi"`, platform `"jz-asoc-pcm-dma"`.
- ES9218 i2s (`0x806dfecc`): `"r3pro-es9218-i2s"`, cpu `"jz-asoc-aic-i2s"`, codec `"es9218-codec"`, dai `"es9218-hifi"`, platform `"jz-asoc-aic-dma"`, ops at `0x806dff7c`.
- ES9218 pcm (`0x806dff1c`): `"r3pro-es9218-pcm"`, cpu `"jz-asoc-pcm"`, codec `"es9218-codec"`, dai `"es9218-hifi"`, platform `"jz-asoc-pcm-dma"`.
Both cards use the same card name `"r3pro"`; only the strap-matching one registers. **[O] H**

Machine probe details:
- `r3pro_platform_probe` (`0x8040e69c`): after strap==0 it creates sysfs group, allocates 0x4c private data (`devm_kzalloc(&pdev->dev, 0x4c, 0xd0)`), stores `to_es9218_core()` (`0x80404ad8`, returns global core ptr `0x80780fe0`) at priv+0, card `0x806dfd24` at priv+4, default port 5 at priv+8, sets `card->dev` (card+0xc) = `&pdev->dev`, calls `snd_soc_register_card(card)` (`0x3f63b8`), then sets up delayed mute work/timer. It never loads `pdev->dev.platform_data` (`pdev+0x68`). **[O] H**
- CS43131 `chip_probe` (`0x8040dcf8`): first checks `pdev->dev.platform_data` non-NULL (else logs `CARD: null platform data error\n` @ `0x8067c324` and returns `-22`), reads GPIO19, sets HBC codec/signal type, refuses low strap, creates sysfs group, allocates 0x80d0? (driver private/card data via `kmem_cache_alloc` with flags `0x80d0`), stores pdata and card `0x806df944`, sets card->dev = `&pdev->dev`, calls `snd_soc_register_card`; on success, requests the pdata GPIO list (see 4.4), initializes timer/mutex, stores private ptr at card+0x194, prints device OK. **[O] H**

### 4.4 CS43131 machine platform data @ `0x80697950`

`ingenic-r3pro-cs43131` pdev `0x80697400`, `dev.platform_data` @ +0x68 = **`0x80697950`** = `{ int count=6; struct gpio_entry *list=0x80697a30; }`.

Six entries, stride `0x18`: `{char *name; int index; int gpio; int f3; int f4; int f5}`. `chip_probe` loops over them, validates `gpio < 0x100`, `gpio_request(gpio, name)`, and `gpio_direction_output(gpio, computed level)`; with `f4==0` the level is `(f3 < 1)` (all these entries have `f3=1`, so initial output = 0). Request failure releases previously requested entries and unregisters the card. **[O] H**

| entry | name | index | GPIO | f3 | f4 | note |
|---:|---|---:|---:|---:|---:|---|
| 0 | `dac_rst_bal` (`0x80613510`) | 0 | 53 | 1 | 0 | balanced DAC reset |
| 1 | `dac_rst_hp` (`0x8061351c`) | 1 | 37 | 1 | 0 | single-ended DAC reset |
| 2 | `bal_pwr` (`0x80613528`) | 2 | `-1` (0xffffffff) | 1 | 0 | skipped (`gpio<0x100` false) |
| 3 | `hp_pwr` (`0x80613530`) | 3 | 35 | 1 | 0 | amp/DAC power, same pin as ES `GPIO_AMP_PWR` |
| 4 | `sel_ch` (`0x80613538`) | 4 | 32 | 1 | 0 | channel select |
| 5 | `amp_mute` (`0x80613540`) | 5 | 54 | 1 | 0 | amp mute |

This list matches the audio role's GPIO table and gives the CS43131 machine driver its own GPIO set (note `bal_pwr` is disabled with -1). **[O] H**

### 4.5 ES9218 machine platform data @ `0x80697250` (unused)

`ingenic-r3pro-es9218` pdev `0x806970a8`, `dev.platform_data` @ +0x68 = **`0x80697250`** = `{ int count=1; ptr=0x806978f8; }`. Entry 0 at `0x806978f8` is `{ "GPIO_AMP_PWR" @0x8061331c, 0, -1, 1, 0, 0 }` (same 0x18 layout as CS43131 list, GPIO = -1). No instruction in `r3pro_platform_probe` reads pdev+0x68; no xref to `0x806978f8` other than this pointer. Likely legacy/vestigial platform data; purpose unknown. **[O] H** for data/no read; **[I] M** "unused/legacy".

---

## 5. Buttons, boot GPIOs and other board GPIO helpers

### 5.1 `gpio-keys` (`0x806968f8`, pdata `0x80696b1c`, buttons `0x80696aa0`)

Pdata: `{ buttons=0x80696aa0, nbuttons=2, poll_interval=0, ... }`. Button struct stride `0x2c`; fields observed: code, gpio, active_low, desc, type, wakeup, debounce, ... **[O] H**

| # | code | GPIO | active_low | desc string | type | wakeup | Line from hw.md |
|---:|---:|---:|---:|---|---:|---:|---|
| 0 | `0xa5` = 165 (KEY_PREVIOUSSONG) | 60 | 1 | `"prev key"` @ `0x806133b0` | 1 (EV_KEY) | 0 | Previous key = PB28 = BOOT_SEL0 |
| 1 | `0x74` = 116 (KEY_POWER) | 63 | 1 | `"power key"` @ `0x806133bc` | 1 (EV_KEY) | 1 | Power key = PB31 |

`gpio-keys` is registered by `board_base_init`; `gpio_keys_init` @ `0x806fe848` registers the platform driver. **[O] H**

Boot relations:
- GPIO60 is PB28 = X1000 `BOOT_SEL0` (X1000 PM, per hw.md/verify-b/X1; not a kernel function). The kernel uses it as the active-low Previous key. Holding Previous during boot is the documented USB-boot strap (verify-b); kernel itself does not configure or read a boot mode. **[I] H** (cross-source), **[O]** for the kernel pin mapping.
- Recovery key is not in this gpio-keys list: per verify-b, this unit's U-Boot uses AXP ADC channel 7 <= 100 = Volume+; the kernel key table gives Volume+ threshold 0..20 (also in adc_key below). **[O]** for kernel table; U-Boot detail cross-ref verify-b/b46.
- `adc_key` pdata @ `0x806968a0`: top-level `{num_groups=1, groups=0x806968a8}`; group 0 at `0x806968a8` is `{id=1, nkeys=4, 0, keys=0x806968b8}`. Four 16-byte key descriptors `{code, min, max, 0}`: `0xa4`=164 (PLAYPAUSE) 2400..2800; `0xa3`=163 (NEXT) 1600..2000; `0x73`=115 (VOLUMEUP) 0..20; `0x72`=114 (VOLUMEDOWN) 800..1200. `adc_key_probe` @ `0x80383978` reads pdev+0x68 (`0x803839a4`), copies descriptors, registers input capabilities, calls `axp_init_gpio_adc` per group. Detail/worker logic is in `k14-keys` scope. **[O] H**
- `earpods_adc` pdev `0x80696550`, static pdata `0x80696af8` (name `"earpods_adc"`, fields include flags/values at +8..); headset-button ADC handled by its own driver (k14 scope). **[O] H**

### 5.2 Board helper GPIOs in board.c-style code (`0x80011cf0`–`0x80012660`)

| Function | Addr | GPIO | Label/string | Direction/level / role |
|---|---|---:|---|---|
| `lp5562_setup` / `lp5562_enable` / `lp5562_release` | `0x800121fc` / `0x800121c0` / `0x800121e0` | 100 (`0x64`) | `"lp5562_en"` @ `0x8061354c` | setup requests; enable sets level `a1 & 0xff`; release frees |
| `sau_is_power` | `0x8001225c` | 61 (`0x3d`) | `"SAU_POWER"` @ `0x8061357c` | if arg !=0: request, direction_output 1, set 1, free |
| `bcm_ap6212_wlan_init` | `0x800122bc` | 81 (`0x51`) | `"wifi_reset"` @ `0x80613740` | request, direction_output 1; creates wakeup source `"wifi_wake_lock"` @ `0x80613778`; stores gpio at global 0x807520c0+0x88 |
| `bcm_wlan_power_on` / `off` | `0x8001234c` / `0x80012454` | 81 | same | toggles GPIO81 (mode-dependent), rtc32k_enable/disable, jzmmc |
| `get_host_wake_oob` | `0x800124ec` | 80 (`0x50`) | `"oob_irq"` @ `0x806137d4` | request input, return `__gpio_to_irq(80)` |
| `power_init` | `0x800125cc` | 82 (`0x52`), 84 (`0x54`), 83 (`0x53`) | `"bt_reg_on"` `0x806137f8`, `"bt_wake_host"` `0x80613804`, `"host_wake_bt"` `0x80613814` | 82 output 0, 84 input, 83 output 1 |
| `power_switch` | `0x80012520` | 82 | same | toggles BT power state (mutex, rtc32k enable/disable, msleep 10/100) |
| `hw_version_detect` | `0x806ea690` | 62 (`0x3e`) | `"TCS1421_CFG1"` @ `0x806132f0` | request, direction_output 1, free; error format `"%s gpio_request error\n"` @ `0x80613300` |
| `hbc2500_port_init` / `hw_enable` | `0x8001211c` / `0x8001207c` | 43 (`0x2b`), 72 (`0x48`) | `HBC2500_PWR` / `HBC2500_PWR_1V2` | 43/72 output low initially; `hw_enable` sequences 72 then 43 for on, 43 then 72 for off (cross-ref k06) |

Strings for labels at `0x8061354c` (`lp5562_en`), `0x8061357c` (`SAU_POWER`), `0x80613740` (`wifi_reset`), `0x80613778` (`wifi_wake_lock`), `0x806137d4` (`oob_irq`), `0x806137f8` (`bt_reg_on`), `0x80613804` (`bt_wake_host`), `0x80613814` (`host_wake_bt`), `0x806132f0` (`TCS1421_CFG1`). **[O] H**

HBC platform data @ `0x80697958` (cross-ref `k06-hbc3000.md`): ops ptrs `0x8001211c`/`0x80011ea0`/`0x8001207c`; GPIO words at +0x18..+0x34 = 46 (TDI), 44 (TDO), 45 (TMS), 47 (TCK), 41 (CS), 42 (CLK), 40 (SDO), 39 (RESET); power GPIOs 43/72 are in the board callbacks above, not the pdata table. **[O] H**

Touch pins GPIO87 (INT) / GPIO99 (reset) are in the three touch pdata structs (`0x80697b20`, `0x80697b98`, `0x80697af4`), decoded in `k13-touch.md`. **[O] H**

---

## 6. Board version / type

- `get_system_type` @ `0x800108c0`: `return 0x80612d60` = `"r3pro"`. **[O] H**
- `get_board_type` @ `0x80011e74`: `return 0x80612d60` = `"r3pro"`. Exactly the same string pointer. **[O] H**
- Cross-references: both functions are called only from `show_cpuinfo` (`0x80022ff8`): `get_system_type` at `0x8002304c` used with `"system type\t\t: %s\n"` @ `0x806163c4`; `get_board_type` at `0x800234bc` used with `"Hardware\t\t: %s\n"` @ `0x806165c4`. So `/proc/cpuinfo` would report `r3pro` for both `system type` and `Hardware` (not executed on hardware). **[O] H** for code, **[I] H** for rendered `/proc/cpuinfo`.
- `mips_set_machine_name` @ `0x806ebfb0` copies a caller-supplied name into `0x8069cc00` and prints `"MIPS: machine is %s\n"` @ `0x80615801`; no `jal` caller was found in the image (only its exported symbol). `"Board Information: %s\n"` @ `0x80616fe0` is used by `print_oops_end_marker` @ `0x800375b4` reading global `0x80752898` only when non-NULL; it is not `/proc/cpuinfo` and not a board-version API. **[O] H**
- `hw_version_detect` @ `0x806ea690`: calls `set_hbc_version(3000)` (`0x8040c288` writes `0x806dbc00`), then requests GPIO62 `"TCS1421_CFG1"`, drives it output-high, frees it. It reads **no** GPIO/efuse/ADC and takes no revision input; the name is misleading (it configures HBC version constant + TCS1421 CFG1). **[O] H**
- No PCB revision / board-version variable, sysfs file, or string exists in the kernel for this board. The only variant-dependent kernel choices are: GPIO19 (DAC family) and DAC register 0x40 check for ES9218 vs ES9219 inside `es9218_core_set_power_state` (see `k07-es9218.md`/hw.md). **[O] H** (absence in analyzed image; **[I]** for "this is the only one")
- External/context identifiers: U-Boot mtd0 banner strings contain `Board: R3 (Ingenic XBurst X1000 SoC)` (file `dumps/2027-01-01-stock/mtd0-uboot.bin`, `strings`); PCB silkscreen `R3-PRO-V3.0 20191230` is from teardown photos in hw.md (not in kernel). Rootfs `hostname`/`bt_name` are `HiBy_R3PRO`/`HiBy R3PRO`. **[O]** for strings/prior artifact context; no version-to-revision mapping in kernel.

---

## 7. Corrections / confirmations vs prior docs

1. **Six GPIO19 reads, not three** (k07 said three; verify-a listed four functions without the CS43131 machine count). Sites: `0x80011cf0`, `0x80404560`, `0x80405954`, `0x80403d9c`, `0x8040e69c`, `0x8040dcf8`. **[O] H**
2. **`dac_choice` mode is `0x1a4` = 0644, not 0444** (verify-a/hw wording). The attributes have no `store` callback, so they are read-only in practice. Both attributes are real objects (`0x806dff6c`, `0x806dfbe8`), not one shared object. **[O] H**
3. **Only one `dac_choice` group is created per boot** because the mismatching machine probe returns `-22` before `sysfs_create_group`. **[O] H**
4. **`r3pro_dac_choice_by_io` is not the source of the sysfs value.** It returns GPIO19 and caches in `0x80696134`; each probe re-reads GPIO19 into its own global. **[O] H**
5. **GPIO-regulator `GPIO_AMP_PWR` is skipped on CS43131 units** via `r3pro_dac_choice_by_io`; CS43131 has its own `hp_pwr` GPIO35 in machine pdata. **[O] H**
6. **`hw_version_detect` is not a board/hardware revision detector**; it hard-codes HBC version 3000 and sets GPIO62 high. **[O] H**
7. `get_board_type` and `get_system_type` both return `"r3pro"` (same pointer `0x80612d60`); there is no per-revision kernel board name. **[O] H**
8. ES9218 machine platform data `0x80697250` exists but is not read by `r3pro_platform_probe`; cs43131 machine pdata `0x80697950` is used (six GPIO descriptors). **[O] H**
9. Correction detail on `es9218` core probe: `pdata+0x0c` (dual flag) gates **both** `es9218 bal reset` (GPIO53) and `es9218 channel sel` (GPIO32) requests; `es9218 reset` (GPIO37) is requested unconditionally when `<0x100`. **[O] H**

---

## 8. Open questions / limits

1. **ES9218 machine pdata purpose**: `0x80697250` -> `{1, "GPIO_AMP_PWR", -1}` is never read by `r3pro_platform_probe` (nor by any traced xref). Could be dead data from an older layout or used only by an out-of-tree path; open.
2. **CS43131 I²C pdata word 37**: stored at `0x80780f80+0` by `cs43131_i2c_probe`, but where it is consumed (both the codec driver and the machine `chip_probe` have access to GPIO37) was not found in this pass; k08-cs43131 may close it.
3. **`r3pro_dac_choice_by_io` error path**: on `gpio_request(19)` failure it calls `gpio_free(19)` anyway and returns `-1`; `-1` is then treated like ES9218 by the gpio-regulator callback. Whether this is harmless/defensive is inferred only.
4. **`chip_probe` side effect on an ES unit**: the CS43131 machine probe writes HBC codec/signal type (3/1) before returning `-22`; the ES machine probe does not call `hbc3000_set_codec_type/signal_type` itself (only `chip_probe` has `jal` to them). Which code path leaves the HBC type correctly configured on a Saber 1.0/2.2 boot is not fully traced here; likely the CS43131 probe is the only caller and runs before rejection. Cross-check with k06/es9218 behavior.
5. **Exact sysfs path names** are inferred from platform device names; userspace uses `find`. Write behavior on a 0644 no-store attribute was not tested.
6. **Pin-mux masks vs hw.md pin list**: `gpio_ss_table` configures `i2s` mask `0x16` (PB1,2,4) and `slcd` PB mask `0x00160000` (PB17,18,20), while hw.md lists PB0-PB4 for I2S and PB16-20 for SLCD. Whether PB0/PB3/PB16/PB19 are GPIO-bit-banged or another function is not resolved here.
7. **Board revision** is not in the kernel; only U-Boot banner (`Board: R3`) and PCB silkscreen (`R3-PRO-V3.0 20191230`, hw.md) provide version-like strings. No runtime board-version API found.
8. `adc_key` AXP channel interpretation overlaps `k14-keys`; this report records only the board pdata thresholds.

---

## 9. Evidence map (addresses in `vmlinux.elf` unless noted)

| Area | Key addresses |
|---|---|
| Board init | `board_base_init` `0x806ea5e0`; platform device table `0x8071ef10`; sound list `0x8071f054`; `sound_info_register` `0x8001219c`; `setup_gpio_pins` `0x806eb810`; `gpio_ss_table` `0x8069c040` count / `0x8069c044` data; `hw_version_detect` `0x806ea690`; initcall slots `0x8072960c/0x80729618/0x80729634` |
| I²C board info | bus2 `0x8071f06c`/count `0x80697ac0`; bus1 `0x8071f0e4`/count `0x80697ac4`; bus0 `0x8071f15c`/count `0x80697af0` |
| GPIO19 / strap | `r3pro_dac_choice_by_io` `0x80011cf0`; globals `0x80696130/0x80696134`; `gpio_regulator_gpio_init` `0x80011dd0`; `gpio_regulator_gpio_deinit` `0x80011d84`; gpio-sw-regulators pdata `0x80696120`; entry `0x80696138`; strings `0x80613258/0x8061326c/0x80613288` |
| Strap re-reads | `es9218_core_probe` `0x80404560`; `es9218_platform_probe` `0x80405954`; `cs43131_i2c_probe` `0x80403d9c`; `r3pro_platform_probe` `0x8040e69c`; `chip_probe` `0x8040dcf8` |
| `dac_choice` sysfs | ES attr `0x806dff6c`, show `0x8040e9d0`, group `0x805b8be0`; CS attr `0x806dfbe8`, show `0x8040dffc`, group `0x805b8ab0`; name string `0x8067c420`; value strings `0x80677500`/`0x8062129c`; format `0x8061dfe8` |
| Machine data | ES pdata `0x80697ac8`; CS i2c pdata `0x80697aec`; CS machine pdata `0x80697950` + 6 entries `0x80697a30`; ES machine pdata `0x80697250` + entry `0x806978f8`; cards `0x806dfd24`/`0x806df944`; DAI links `0x806dfecc/0x806dff1c`, `0x806dfb48/0x806dfb98`; drivers `0x806dfcd0`/`0x806df8f0` |
| Buttons/boot | gpio-keys pdev `0x806968f8` pdata `0x80696b1c` buttons `0x80696aa0`; adc_key pdata `0x806968a0` keys `0x806968b8`; earpods pdata `0x80696af8`; labels `0x806133b0`/`0x806133bc`; board helper GPIOs via strings `0x8061354c`..`0x80613814` |
| Board type | `get_system_type` `0x800108c0`; `get_board_type` `0x80011e74`; string `0x80612d60`; `show_cpuinfo` `0x80022ff8`; formats `0x806163c4`/`0x806165c4`; oops string `0x80616fe0` used at `0x800375dc` |
| Rootfs / mtd0 | `hiby_player` strings (`dac_choice`, `ot_devices_0/1.json`, `json cfg choice ...`); `mtd0-uboot.bin` `Board: R3 (Ingenic XBurst X1000 SoC)` |
