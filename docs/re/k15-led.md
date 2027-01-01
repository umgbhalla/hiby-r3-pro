# k15-led: LP5562 status LED (kernel driver + hiby_player interface)

Static analysis only. No device, adb, USB or hardware was used. All addresses are for the two local inputs:

- Kernel: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (stock fw 2.2, not stripped)
- Rootfs: `firmware/firmware/v2.2-mirror-extracted/` (`usr/bin/hiby_player`, 7.2 MB MIPS32r2 LE, stripped)
- UI text/layout files under `firmware/firmware/v2.2-mirror-extracted/usr/resource/`

Labels: **observed** = read/disassembled in the artifact, **inferred** = interpretation of observed code/data. Confidence is high unless stated.

## 1. Bottom line

- The status LED is a TI **LP5562** 4-channel RGBW LED driver at **I2C bus 2, address 0x30**, enabled by **GPIO100** (`lp5562_en`). Kernel driver: `drivers/leds/leds-lp5562.c` + `leds-lp55xx-common.c` (observed; matches the earlier boot-log finding in `docs/research/hw.md`).
- The kernel exposes four LED class devices `R`, `G`, `B`, `W` with per-channel current control, plus a vendor-patched pattern interface: `/sys/bus/i2c/devices/i2c-2/2-0030/led_pattern` (observed).
- The stock player controls the LED **only** through `led_pattern`, using a shell command (`system()`), not by direct writes to `/sys/class/leds/*` (observed). Rootfs-wide search finds no other process referencing `led_pattern` or `/sys/class/leds`.
- The kernel platform data embeds **10 pre-defined patterns** (each a small LP5562 engine program for R/G/B). Pattern 1 (all-red) is the probe/startup default; 2/3/4 are selected by sample-rate bands; 5/6/8/9 by other statuses; 10 only appears in the USB-DAC MQA map and is **rejected by the player's own range check** (`0..9`) (observed code, semantics inferred).
- The settings page has a "Status LED" On/Off toggle (`sys_settings_iv_led`), persisted via `sys_set.ini` (observed UI files); its value is read in the LED update path via an opaque status-query function id `0x44`; 0 forces pattern 0 (LED off) (inferred, medium confidence).
- User-space UI code that owns the LED must compete with the still-running `hiby_player` thread `system_lister`, which re-writes `led_pattern` whenever its computed pattern changes. A replacement player should keep the same sysfs path (or use `/sys/class/leds/{R,G,B,W}/brightness`) and not expect the stock player to be gone (inferred).

## 2. Kernel binding and platform data

### 2.1 I2C board info and driver

| Item | Value / address | Evidence | Confidence / kind |
|---|---|---|---|
| I2C board info entry | bus 2, type `"lp5562"`, addr `0x0030`, platform_data `0x80697b54` | Entry at `0x8071f094` in the bus-2 array at `0x8071f06c`: ASCII `lp5562` at `0x8071f094`, flags=0 at `0x8071f0a8`, addr bytes `30 00` at `0x8071f0aa`, pdata ptr `0x80697b54` at `0x8071f0ac`; registered by `board_base_init` `0x806ea5e0` via `i2c_register_board_info(2, 0x8071f06c, count)` at `0x806ea634-0x806ea63c` | High / observed |
| Kernel driver init | `lp5562_driver_init` `0x806ffae4`, i2c_driver object around `0x806ca4e4`: probe `0x803ba50c`, remove `0x803ba08c`, suspend `0x803ba03c`, resume `0x803b9f9c`; driver name `"lp5562"` at `0x80670f20`; i2c_device_id `{ "lp5562", 0 }` at `0x806ca540`/`0x805b1858` | `nm`, data dump at `0x806ca4e0..0x806ca550`, `lp5562_probe` | High / observed |
| Bus / address | I2C2, 0x30 | Board info above; consistent with boot log in `docs/research/hw.md` | High / observed |

### 2.2 Platform data (`struct lp55xx_platform_data` at `0x80697b54`)

| Offset | Value | Meaning (observed from use) | Evidence |
|---|---|---|---|
| `+0x00` | `0x80697bf0` | `led_config` pointer (4 entries × 0xc bytes) | loaded in `lp55xx_register_leds` `0x803b96f0..0x803b9810` |
| `+0x04` | `0x04` | `num_leds` = 4 (byte) | `lbu 4(s1)` in `lp5562_probe` `0x803ba570`; also byte at `0x80697b58` |
| `+0x05` | `0x00` | clock mode byte = 0 (driver actually checks devm_clk_get("32k_clk"), not this byte, in this build) | byte at `0x80697b59`; `lp55xx_is_extclk_used` `0x803b9380` |
| `+0x08` | `0x00000000` | unused/zero in this build | data |
| `+0x0c` | `0x00000001` | unknown; not read in the inspected lp55xx/lp5562 functions | data; open question |
| `+0x10` | `0x800121fc` | `setup_resources` = `lp5562_setup` | `lp55xx_init_device` `0x803b94e0` |
| `+0x14` | `0x800121e0` | `release_resources` = `lp5562_release` | `lp55xx_deinit_device` `0x803b946c..0x803b947c` |
| `+0x18` | `0x800121c0` | `enable(state)` = `lp5562_enable` | `lp55xx_init_device` `0x803b9510..0x803b9540`, called `enable(0)` then `enable(1)` |
| `+0x1c` | `0x80697c20` | vendor pattern table pointer (10 entries × 16 bytes) | `lp5562_run_predef_led_pattern` `0x803b9e10..0x803b9e20`, `lp5562_store_pattern` `0x803ba25c..0x803ba270` |
| `+0x20` | `0x0000000a` | `num_patterns` = 10 | `lp5562_store_pattern` `0x803ba270..0x803ba284` |

### 2.3 Board GPIO callbacks (`0x800121c0..0x80012258`)

| Function | Address | Behavior | Evidence |
|---|---|---|---|
| `lp5562_setup` | `0x800121fc` | `gpio_request(100, "lp5562_en")` (name string `0x8061354c`), on failure `printk("lp5562: gpio(%d) request error!\n")` (`0x80613558`), then `gpio_direction_output(100, 0)` | full disasm |
| `lp5562_enable(state)` | `0x800121c0` | `__gpio_set_value(100, state & 0xff)` | full disasm; symbol `lp5562_enable` |
| `lp5562_release` | `0x800121e0` | `gpio_free(100)` | full disasm |

GPIO100 = PA100 per the Ingenic PA/PB/PC/PD numbering in `docs/research/hw.md` ("GPIO 100 LP5562 enable"): matches this code (all indices are raw Ingenic Linux GPIO numbers).

## 3. LP5562 init sequence, channels, registers

### 3.1 Init / detection / post-init

All register writes are `i2c_smbus_write_byte_data(client, reg, val)` (`lp55xx_write` `0x803b92a0`); reads are `i2c_smbus_read_byte_data` (`lp55xx_read` `0x803b92c4`). All values below are bytes observed directly in code (datasheet register names are inferred; raw numbers are observed).

`lp55xx_init_device` `0x803b9490`:
1. Call `pdata->setup_resources()` (`lp5562_setup`, requests GPIO100 and drives it low).
2. Call `pdata->enable(0)` → GPIO100=0; `usleep_range(1000,2000)`; call `pdata->enable(1)` → GPIO100=1; `usleep_range(1000,2000)`.
3. Write **reg `0x0d` = `0xff`** (LP5562 reset), then `usleep_range(10000,20000)`.
4. Write **reg `0x00` = `0xc0`** (enable), `usleep_range(1000,2000)`, read reg `0x00`, compare to `0xc0`; mismatch returns `-ENODEV` (chip detection). (Strings: `device detection err: %d`, `setup resoure err: %d`, `post init device err: %d` at `0x80670d00..0x80670d40` region.)

`lp5562_post_init_device` `0x803ba698` (called from init_device via cfg+0x08):
- Write **reg `0x01` = `0x3f`**; sleep 200–300 µs.
- `lp55xx_is_extclk_used` (`0x803b9380`): `devm_clk_get(dev, "32k_clk")` (string `0x80670cac`), tries `clk_enable`, `clk_get_rate == 0x8000` (32768 Hz) → external clock used (logs `%dHz external clock used`), else internal (`internal clock used`). On this board no 32k clk is supplied → internal.
- Write **reg `0x08` = `0x61`** if internal clock, `0x60` if external clock (observed `movn a2,0x60,v0` with default `0x61`).
- Write **reg `0x04` = 0**, **reg `0x03` = 0**, **reg `0x02` = 0**, **reg `0x0e` = 0** (R/G/B/W PWM duty registers — see channel table below).
- Write **reg `0x70` = 0** (LED map / engine-output mapping).

### 3.2 Channels (`led_config` at `0x80697bf0`, structure size 0xc)

Fields decoded from `lp55xx_register_leds` `0x803b96c4`:
- `+0x0` u32 name pointer (`cdev.name`; if null a name is built as `"%s:channel%d"`)
- `+0x4` u32 copied to `led->cdev+0x28` (looks like `default_trigger`; all 0)
- `+0x8` u8 channel index (0..3; compared against `cfg+4` = 4, error `Use channel numbers between 0 and %d`)
- `+0x9` u8 `led_current` (initial current register value; if 0 the channel is skipped)
- `+0xa` u8 `max_current` (upper bound for sysfs `led_current`)

| Name (string) | chan | initial `led_current` | `max_current` | PWM reg (brightness table `0x805b1854`) | current reg (table `0x805b1850`) |
|---|---|---|---|---|---|
| `R` (`0x8062a018`) | 0 | `0x02` | `0x60` | `0x04` | `0x07` |
| `G` (`0x80628c38`) | 1 | `0x01` | `0x60` | `0x03` | `0x06` |
| `B` (`0x80677558`) | 2 | `0x01` | `0x60` | `0x02` | `0x05` |
| `W` (`0x806661f0`) | 3 | `0x20` | `0x60` | `0x0e` | `0x0f` |

Evidence: bytes at `0x80697bf0..0x80697c1f`; register tables at `0x805b1850` (`07 06 05 0f`) and `0x805b1854` (`04 03 02 0e`); `lp5562_set_led_current` `0x803b9a20`, `lp5562_led_brightness_work` `0x803b9b6c`, `lp55xx_store_current` `0x803b91e8`, `lp55xx_show_current` `0x803b91ac`. Raw current numbers are observed; physical mA scale not established (open question).

During probe, after init_device, `lp55xx_register_leds` registers one `led_classdev` per config entry (names `R`,`G`,`B`,`W`, so `/sys/class/leds/R` etc.), sets `brightness_set = lp55xx_set_brightness` (`0x803b917c`, stored at `0x803b97fc..0x803b9800`), queues `lp5562_led_brightness_work` on `system_wq` via `queue_work_on(1, system_wq, &led->brightness_work)` (`0x803b9198`), and calls `cfg->set_led_current(led, initial_current)` for each channel (`0x803b98ec..0x803b98f8`) → writes the initial current value to reg `0x07/0x06/0x05/0x0f`.

Per-LED sysfs group (created by `sysfs_create_group` at `0x803b988c`, group `0x806ca470`, attrs array `0x806ca47c`):
- `led_current` (0644): show `0x803b91ac`, store `0x803b91e8`; store parses unsigned, rejects value > `max_current`, locks, calls `lp5562_set_led_current`; show prints current value.
- `max_current` (0444): show `0x803b9140`, prints `max_current` (0x60).

### 3.3 Device-level sysfs under `/sys/bus/i2c/devices/i2c-2/2-0030/`

Created by `lp55xx_register_sysfs` `0x803b9964`:
- group `0x805b1840` attrs array `0x806ca488`: **`select_engine`** (0644: show `0x803b9104`, store `0x803b8f54`), **`run_engine`** (0200: store `0x803b8ea0`).
- group `0x805b1888` attrs array `0x806ca574`: **`led_pattern`** (0644: show `0x803ba2fc`, store `0x803ba22c`), **`engine_mux`** (0200: store `0x803ba0e8`).

`select_engine` store: accepts `1..3`; stores `chip->engine`; calls `request_firmware_nowait(module=0, uevent=0, name=client->name="lp5562", dev=&client->dev, gfp=0xd0, ctx=chip, cont=lp55xx_firmware_loaded 0x803b9058)` (`0x803b8fb4..0x803b8fe8`). The stock rootfs `/lib/firmware/` contains only `BCM4345C5.hcd` — **no `lp5562` firmware file** (observed). So the firmware/engine path only works if `/lib/firmware/lp5562` is added (rootfs is rw). Firmware format: size must be `< 0x42` bytes (error `firmware data size overflow: %zu` otherwise); parsed in ≤32 hex-byte tokens with `sscanf` formats `"%2s%n "` (`0x80670e9c`) and `"%2x"` (`0x80670ea4`), then written to program memory base `0x10` (engine1), `0x30` (engine2), `0x50` (engine3) by `lp5562_firmware_loaded` `0x803ba33c`.

`run_engine` store: parses 0/nonzero; writes `chip->engine`? No — calls `cfg->run_engine` `0x803b9c84` with start=0 or 1.

`engine_mux` store (`lp5562_store_engine_mux` `0x803ba0e8`): `sysfs_streq` against `RGB1`/`RGB2`/`RGB3`/`RGB` and `W`:
- `RGB1` → update_bits reg `0x70`, mask `0x3f`, value `0x15`
- `RGB2` → mask `0x3f`, value `0x2a`
- `RGB3` → mask `0x3f`, value `0x3f`
- `RGB` → mask `0x3f`, value `0x1b`
- `W` → mask `0xc0`, value depends on current `chip->engine`: 1→`0x40`, 2→`0x80`, 3→`0xc0`
- anything else → `-EINVAL`, logs `choose RGB or W\n` (`0x80670e64`).

`led_pattern` store (`lp5562_store_pattern` `0x803ba22c`):
- Parses unsigned with `_kstrtoul` base 0.
- Accepts **0..10 inclusive**: rejects only if `num_patterns(10) < value` (`sltu s4,s4,v0` at `0x803ba27c..0x803ba288`); 0 means stop/disarm, 1..10 index `patterns[value-1]`.
- Requires `pdata->patterns != NULL`; locks `chip->lock`; only calls `lp5562_run_predef_led_pattern(chip, value)` when `value != chip->pattern`; on success stores `chip->pattern = value` (`chip+0x50`); returns count or `-EINVAL`.
- Show prints decimal current pattern with `scnprintf(..., "%d\n", chip->pattern)` (format `%d\n` at `0x8064b03c`; `lp5562_show_pattern` `0x803ba2fc`).

`led_pattern` semantics (`lp5562_run_predef_led_pattern` `0x803b9dfc`):
- `pattern == 0` → `lp5562_run_engine(chip, start=0)` (stop engines).
- `pattern != 0` → `entry = patterns + (pattern-1)*16`; validate entry non-null and byte lengths `entry[0xc]`, `entry[0xd]`, `entry[0xe]` all `< 0x21` (≤32); otherwise `-EINVAL` + `invalid pattern data\n` (`0x80670e30`).
- `lp5562_stop_engine`: write reg `0x01` = 0; sleep 200–300 µs.
- Write reg `0x70` = `0x1b` if `entry[0xf] == 0`, else `0x40` (observed).
- For engine 1, 2, 3: set `chip->engine` and call `lp5562_load_engine` (`0x803b9c10`), which does `update_bits(reg 0x01, mask,val)` = engine1 mask `0x30` val `0x10`; engine2 mask `0x0c` val `0x04`; engine3 mask `0x03` val `0x01`; sleep 200–300 µs each.
- Write regs `0x10,0x11,0x30,0x31,0x50,0x51` = 0 (clear program starts).
- `lp5562_write_program_memory` `0x803b9a80` for `(addr=0x10, entry[0], len entry[0xc])`, `(0x30, entry[1], entry[0xd])`, `(0x50, entry[2], entry[0xe])`: parses ASCII hex pairs to bytes and writes them to consecutive registers starting at addr.
- `lp5562_run_engine(chip, start=1)` `0x803b9c84`: reads regs `0` and `1`, switches the three engine fields in reg `0x01` from load to run state (bit patterns observed 0x30/0x0c/0x03), writes reg `0x01`, sleep 200–300 µs, `update_bits(reg 0x00, mask 0x3f, val)`, sleep 500–600 µs. (Raw register bits observed; exact datasheet bit names inferred.)

Probe default: `lp5562_probe` sets `chip->pattern = 1` at `0x803ba5b0` and calls `lp5562_run_predef_led_pattern(chip, 1)` at `0x803ba658..0x803ba660` after registering LEDs/sysfs. So boot default is pattern 1.

Power management:
- `lp5562_suspend` `0x803ba03c`: lock, `lp55xx_deinit_device` (calls `enable(0)` and `release_resources` → GPIO100 freed / driven? `lp55xx_deinit_device` at `0x803b9434` calls clock disable, `enable(0)`, release), unlock.
- `lp5562_resume` `0x803b9f9c`: lock, `lp55xx_init_device`, for each LED restore `led_current` via `lp5562_set_led_current`, then `lp5562_run_predef_led_pattern(chip, chip->pattern)`, unlock. So pattern is re-applied after resume.

`state`/`name` sysfs attribute templates exist in kernel data/code (`state_show` `0x803ba760` at attr `0x806ca5a0`; `name_show` `0x803ba7c8` at attr `0x806ca5b0`), but no static pointer to those attribute structs was found in the image; they are not referenced by the registered groups above. Likely legacy/unused in this build (observed absence; open question).

## 4. Predefined pattern table (`0x80697c20`, 10 × 16 bytes)

Entry layout observed from `lp5562_run_predef_led_pattern`:
- `+0`: pointer to ASCII-hex bytes for engine1/program memory `0x10` (pattern drives R under map 0x1b)
- `+4`: pointer for engine2 (`0x30`, G)
- `+8`: pointer for engine3 (`0x50`, B)
- `+0xc`: length (hex-character pairs / output bytes) for channel 1
- `+0xd`: length channel 2
- `+0xe`: length channel 3
- `+0xf`: flag (0 → reg `0x70` = `0x1b` RGB map; nonzero → `0x40` W/engine1 map)

Every string is 2 or 32 bytes of LP5562 program-memory hex; `40 xx` is `SET_PWM` with immediate `xx` (0x00=off, 0xFF=max, intermediate = partial duty). Opcode meaning inferred from LP5562 program-memory command format; the raw values and table are observed.

| # | R program (0x10) | G program (0x30) | B program (0x50) | lens | flag | Color if 0x40=SET_PWM (inferred) | Notes |
|---|---|---|---|---|---|---|---|
| 1 | `40FF` | `4000` | `4000` | 2,2,2 | 0 | red full | boot default |
| 2 | `40FF` | `4080` | `4000` | 2,2,2 | 0 | orange/amber | ≤48 kHz in USB DAC/sample-rate map |
| 3 | `4000` | `40A0` | `4090` | 2,2,2 | 0 | teal | ≤192 kHz |
| 4 | `40FF` | `4040` | `4000` | 2,2,2 | 0 | dark orange/red | >192 kHz, <2.8224 MHz |
| 5 | `40FF` | `40A0` | `4080` | 2,2,2 | 0 | warm white | ≥2.8224 MHz in sample-rate map / status override |
| 6 | `0A00E000331314310831043108310C310CB108B104B108B1229D229D5A00E000` | `4000` | `4000` | 32,2,2 | 0 | animated red program (32 bytes) | only non-trivial program; triggered when system_lister flag `ctx+0x5c` nonzero |
| 7 | `40FF` | `4000` | `4000` | 2,2,2 | 0 | red (same as 1) | |
| 8 | `4000` | `4080` | `4000` | 2,2,2 | 0 | green | |
| 9 | `4000` | `4000` | `4080` | 2,2,2 | 0 | blue | |
| 10 | `4080` | `4000` | `4080` | 2,2,2 | 0 | purple/magenta | accepted by kernel, **rejected by player** |

Notes:
- No stock pattern uses the W channel or flag=1; all 10 entries have flag 0 and R/G/B only (observed).
- Pattern 6 string length is 64 ASCII chars = 32 bytes, matching length byte `0x20` (observed). Its bytes are non-`40xx` loop/branch instructions (blink/fade program); exact effect not decoded (inferred/open).
- Pattern 10 is unreachable from `system_if_set_led` (see §5) because that function allows only `0..9`.

## 5. hiby_player: the only LED client in the stock rootfs

### 5.1 Sysfs path and shell-based writer

- The only LED sysfs path in `hiby_player` is `/sys/bus/i2c/devices/i2c-2/2-0030/led_pattern` (string file offset `0x535dc0`, vaddr `0x935dc0`). Search of the whole extracted rootfs found no other binary/script referencing `led_pattern` or `/sys/class/leds`.
- Shell template at file offset `0x535d84` (vaddr `0x935d84`):
  `file="%s"; if [ -f ${file} ]; then echo %d > ${file}; fi`
- Writer function `system_if_set_led` (no symbol; identified by log tag string `system_if_set_led` at `0x937460`, function entry `0x469da0`):
  - Input `pattern` in `a0`. Validates `pattern >= 0` and `pattern < 10` (`bltz` + `sltiu 0xa` at `0x469dc8..0x469dd4`). Invalid → logs `%s invalid state %d\n` (`0x935d5c`) and returns `-1`.
  - Logs `system_if state %d` (`0x935d74`), format `%s state %d\n`.
  - Uses global cache at `0xb924e8`: if cached value == requested, returns 0 without executing anything (`0x469df8..0x469e00`).
  - Writes cache = requested (`sw s0,0x24e8(v0)` at `0x469e20`, before executing the command), formats the shell string with `sprintf` (`0xa6f240`) into 0x100-byte stack buffer, calls helper `0x469780`, which calls libc `0xa6fb90` (`system()`) and returns 0 if `WIFEXITED && exit==0`, else `-1` (`0x469780..0x4697c0`).
  - On command failure logs `%s exec cmd error\n` (`0x935df0`) and returns `-2`; note the cache was already updated, so a retry of the same value does nothing (observed quirk).
- Two callers only:
  1. `system_main_thread` (`0x476e20`, log tag at `0x9389cc`) calls `system_if_set_led(1)` at `0x476ea4` during startup, before creating/starting the player UI. This is the stock player's initial red status LED (inferred colour).
  2. `system_lister` thread body at `0x477700` (log tag `0x938ae8`, string `before system_lister_do_sleep` `0x938b7c`) calls `system_if_set_led(s6)` at `0x477924` when the computed pattern differs from cache at context `+0xa8` (initialized `-1` in the lister constructor `0x47844c`). Thread context object created in the constructor around `0x478320` (`0x4681a0` thread create with entry `0x477700`, arg context).

### 5.2 `system_lister` pattern state machine (`0x477700`, LED block `0x47785c..0x47792c`)

Observed code path (some status globals are anonymous because the binary is stripped):

1. Base pattern from `ctx+0xb0` (inferred sample rate in Hz; constants 48000/192000/2822400 are exact):
   - `0` → pattern **1**
   - `1..48000` → **2**
   - `48001..192000` → **3**
   - `192001..2822399` → **4**
   - `>=2822400` → **5**
   Evidence: `0x47785c..0x4778b0` and `0x4780d8..0x4780f0`; an equivalent helper function at `0x4781c0` (called from USB-DAC updater at `0x50195c`) returns the same mapping (`0`→1, ≤48k→2, ≤192k→3, <2.8224M→4, ≥2.8224M→5; `movz` semantics checked).
2. Status overrides:
   - Query `*ptr1`, where `ptr1` is the static object `0xae7388` returned via `0x42ac60(0x18, 0, &ptr)` (handler `0x42af54`): if first word == 1 → pattern **5** (`0x4778b4..0x4778c8`).
   - Query `*(ptr2+4)`, where `ptr2` is the static object `0xae7e80` returned via `0x42ac60(0x1c, &ptr, 0)` (handler `0x42afc4`): ==1 → pattern **8**; ==2 → pattern **9** (`0x4778cc..0x4778e0`, branch `0x477f9c`). Semantics of these two status objects are not identified (open question).
3. USB-DAC path: `0x501c40` returns global `0x1194a6c`; if nonzero, `0x501c60` returns global `0xab530c` (pattern computed by the USB-DAC UI updater, below), used as `s6` (`0x4778e4..0x477cf8`).
4. Global `0x423920(0x44)` result `fp`: if `fp == 0` → `s6 = 0` (LED off) (`0x4778f4 -> 0x477cfc`); if `s6 == -1` → set `1` (`0x4778fc..0x477904`). The same id `0x44` is used in the settings-screen handler for `sys_settings_iv_led` (`0x4bf104`); inferred to be the "Status LED" on/off setting. Confidence medium.
5. Flag `ctx+0x5c`: if nonzero, `s6` is forced to **6** (the animated red program) (`0x477908..0x477914`). Exact meaning of `ctx+0x5c` not identified (also drives timing code at `0x4777bc`); open question.

### 5.3 USB-DAC LED patterns (`0x501760` periodic 500 ms task, `0x501de0` registration)

- The "DAC" screen task `0x501760` is registered with a 0x1f4 ms (500 ms) timer at `0x501e80..0x501e94`; it updates the `dac_tv_info` sample-rate text and writes the LED pattern global `0xab530c`:
  - `s0 = *(0x1194a64)` (state set by event handler `0x501a60` on event ids `0x540`/`0x543`).
  - state **1** → pattern **8**; UI wide string at `0x958b40` = `L"MQA"`.
  - state **2** → pattern **9**; UI wide string at `0x95a62c` = `L"MQA Studio"`.
  - state **3** → pattern **10**; UI wide string at `0x95a644` = `L"OFS"`.
  - otherwise pattern = `0x4781c0(*(0x1194a68))` where `0x1194a68` is formatted as KHz into `dac_tv_info` (`%d.%d%s` + `"KHz"` strings at `0x95a5e8`/`0x95a5f0`), i.e. sample-rate map 1..5 above.
  - Evidence: `0x50195c..0x5019cc`, `0x501a00..0x501a14`, `0x5018cc..0x5018d8`; state/rate writes at `0x501adc..0x501b50`. Mapping of state 1/2/3 to MQA strings is observed; the precise MQA protocol meaning is inferred.
- `0x1194a6c` is set to 1 when this DAC-screen object is created (`0x501eb4`, `sw v1,0x4a6c(v0)`) and cleared to 0 on teardown (`0x501678`); it gates the system_lister USB-DAC LED path above.
- Note the player's own `system_if_set_led` accepts only `0..9`, so state 3 (`pattern 10`) would fail its range check and log invalid state; this looks like a stock-player inconsistency/bug (observed code paths; on-device effect untested).

### 5.4 UI settings row

- `usr/resource/layout/theme1/hiby_sys_settings.view` lines ~606–628 and `theme2/.../hiby_sys_settings.view` lines ~607–634 define a row:
  - textview `sys_settings_tv_led`, text `"led"`, `ini: sys_set.ini`
  - imageview `sys_settings_iv_led`, images `settings\off.png` / `settings\on.png` (toggle)
  - viewgroup `sys_settings_vg_led`
- Label text in `usr/resource/str/english/sys_set.ini`: `Status LED` (`<led>Status LED</led>`). `usr/resource/hl_json/hl_sys_set_a.json` lists the row link `_hl_led_t`.
- Player code handling the key `sys_settings_iv_led`: string at vaddr `0x953e08`; in the big settings-update function (`~0x4be000`), match path `0x4bef54..0x4bef64` → `strcmp` at `0x4bf320` → match handler `0x4bf384` calling view lookup `0x4852e0(obj, key, "imageview")` and event id `0x44` at `0x4bf104`; LED thread queries id `0x44` via `0x423920` (see §5.2 step 4). Conclusion (medium/inferred): this toggle controls whether the status LED pattern updates are applied (`0` → pattern 0).
- No `sys_set.ini` default file is present in the extracted stock rootfs (`/data` contains only `btmac.txt`); the setting is created at runtime in user data.

## 6. Other LED code

- Kernel LED class core (`drivers/leds/led-class.c`, `leds_init` `0x806ffa80`) + lp55xx/lp5562 are the only LED-class driver registration found (only `led_classdev_register` calls are in lp55xx; `nm` scan). `axp_chgled_flash/on/off` exist in the AXP202 driver (`0x803a07a4..0x803a0884`) for the PMIC's own charger LED, but no Linux LED class/sysfs entry for it was found in the analyzed kernel; player never references it.
- No other rootfs process writes `/sys/class/leds` or `led_pattern`; `pwm-backlight` used by the player is the LCD backlight (`/sys/class/backlight/pwm-backlight.0/brightness`), not the status LED.
- Audio strings `Light goes Valid` / `Light goes TEST STREAM` / `Light goes OFF` (`0x975730`, `0x975744`, `0x97575c`) are referenced by audio/DAC status code (`0x604c40`, `0x604da8`, `0x604dec`), not by the LED sysfs writer; no code path links them to `led_pattern` (observed; they are unrelated to LP5562 despite the wording).

## 7. Open questions

1. Site of the `0x5c` flag in `system_lister` context (forces pattern 6, animated red); likely charging/notification but not proven.
2. Identity/semantics of status objects `0xae7388` (first word ==1 → pattern 5) and `0xae7e80` (field +4 ==1/2 → patterns 8/9), and mapping of event id `0x44` to the `Status LED` setting.
3. Whether player state 3 (`L"OFS"`, pattern 10) is ever generated in practice and whether the `0..9` vs `0..10` range mismatch is an intended-off bug or dead path.
4. Physical LED colours/structure: four LED class channels R/G/B/W exist; W is never used by stock patterns. Raw current values 2/1/1/0x20 and max 0x60 physical mA not confirmed.
5. Exact LP5562 bitfield names for regs 0x01/0x08/0x70 are inferred from the public part; register numbers/values themselves are observed.
6. Whether the unreferenced `state`/`name` sysfs attribute templates are dead code or registered through an unexamined pointer path.
7. On-device effect of pattern 0 and of animated pattern 6, and whether shell writes fail if the driver node is absent (the shell command exits 0 when file missing, while the player caches the value as if written).
