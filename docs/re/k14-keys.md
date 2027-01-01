# k14-keys: adc_key + gpio-keys input drivers (stock firmware 2.2)

Static RE only. Inputs (read-only): reconstructed kernel ELF
`/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`,
rootfs `firmware/firmware/v2.2-mirror-extracted/`, `dumps/2027-01-01-stock/mtd0-uboot.bin`,
and `third_party/hw/rockbox/boot_log.txt` (Saber 2022, fw 2.2). Nothing was
executed on hardware and no firmware code was run.

Symbol names and addresses below are from the ELF `.symtab` plus MIPS32r2 LE
disassembly with `rizin`. Confidence labels: **high** = direct constant table /
instruction decode; **medium** = derived from register/struct layout or a
cross-role claim; **low** = inference.

## Summary

- The stock kernel has two built-in platform input drivers for the physical
  buttons:
  - `adc_key` (platform device at `0x806966f8`, probe `0x80383978`, poll work
    `0x80383bb0`) polls AXP202 GPIO1 ADC (channel 1, regs `0x66`/`0x67`) every
    ~10 ms and implements a 4-key resistor ladder: Play, Next, Volume+,
    Volume-.
  - `gpio-keys` (platform device at `0x806968f8`, probe `0x80382628`) handles
    two active-low GPIO keys with edge IRQs: GPIO60 (Previous, keycode 165) and
    GPIO63 (Power, keycode 116). Power is wakeup-enabled; Previous is not.
- Neither driver participates in boot-mode selection. Boot selection is done
  before Linux by U-Boot (Vol+ ADC recovery check) and by the X1000 boot strap
  pin GPIO60=PB28=BOOT_SEL0 (Previous for USB boot). After boot the same
  physical keys become ordinary evdev input devices.

## 1. `adc_key` driver

### 1.1 Registration and object layout

| Object | Address / symbol | Evidence | Confidence |
|---|---|---|---|
| initcall | `0x806fe888` `adc_key_init` | `jal platform_driver_register` with `a0=0x806c8180` | high (observed) |
| `struct platform_driver` | `0x806c8180` | word0 `0x80383978` (`adc_key_probe`), word1 `0x8038392c` (`adc_key_remove`), name pointer at `0x806c8194` -> `0x8061339c` `"adc_key"` | high (observed) |
| platform_device | `0x806966f8` | pdev->name = `0x8061339c` (`"adc_key"`); pdev+0x68 (`dev.platform_data`) = `0x806968a0`; boot log line 234: `input: adc_key as /devices/platform/adc_key.0/input/input1` | high (observed) |
| platform_data | `0x806968a0` | `num_keys=1`, `keymap=0x806968a8` | high (observed) |
| keymap / ladder | `0x806968a8` / ranges `0x806968b8` | parsed from `.kernel` data | high (observed) |
| input name | `0x8061339c` `"adc_key"` | probe stores `pdev->name` into `input_dev->name` (offset 0) at `0x803839e4-0x803839ec` | high (observed) |
| input phys | `0x8066901c` `"adc_key/input0"` | `sw v0,4(s1)` at `0x803839f8` | high (observed) |
| input id | bus `0x19` (BUS_HOST), vendor `1`, product `0x10`, version `0x100` | halfwords stored at `input_dev+0xc..0x12`: `0x803839fc-0x80383a18` | high (observed) |

Probe detail (`adc_key_probe`, `0x80383978`):

- Requires non-NULL `pdev->dev.platform_data`; returns `-EINVAL` (`-0x16`) if
  absent (`0x803839a4-0x803839a8`, `0x80383b78`).
- Allocates zeroed per-instance state via `kmem_cache_alloc` with flags
  `0x80d0` (includes `__GFP_ZERO`), and `kmemdup`s the keymap with the same
  flags (`0x803839b4-0x80383a38`). The keymap is copied, so the `last_key` and
  `counter` words in the on-disk table are per-instance runtime state, not
  shared state.
- State layout (inferred from offsets): `+0x04` keymap copy, `+0x08`
  `num_keys`, `+0x0c` input_dev, `+0x10` delayed_work/work_struct with timer
  from `+0x20`, `+0x02c` timer function/data set to `delayed_work_timer_fn`
  (`0x800503f0`). The work callback is `0x80383bb0` (`adc_key_work`).
- For every ladder range it calls `input_set_capability(input_dev, EV_KEY(1),
  range->keycode)` (`0x80383aa0-0x80383acc`).
- Calls `axp_init_gpio_adc(entry->channel)` once per channel; here channel =
  `1` (`0x80383ad0`).
- Registers input via `input_register_device`; on success stores state in
  global pointer at `0x8078...-0x1420` (`0x80383b28-0x80383b30`) and schedules
  the first poll with `queue_delayed_work_on(1, system_wq,
  &state->work, msecs_to_jiffies(10))` (`0x80383b34-0x80383b50`).

### 1.2 ADC backend and channel mapping

`adc_key_probe` / `adc_key_work` do not read an SoC ADC; they call the HiBy
AXP202 helper functions:

- `axp_init_gpio_adc` at `0x8039fff0`, exported (`T`), called with `a0=1`
  from `adc_key_probe` at `0x80383ad0`.
- `axp_get_adc_value` at `0x803a069c`, exported (`T`), called from
  `adc_key_work` at `0x80383c1c` as `axp_get_adc_value(channel=1, &value)`.

Observed AXP helper behavior for channel 1:

- `axp_init_gpio_adc(channel)` first reads AXP reg `0x84`, keeps bits 0-5,
  clears bit 6 and sets bit 7 (`0x803a003c-0x803a0080`), then reads reg `0x85`
  and clears bit `1 << channel` (`bit 1`; `0x803a0090-0x803a00f0`).
- Channel lookup tables at `0x805b09c8` (register low byte):
  `[0x90, 0x92, 0x93, 0x95, 0x95, 0x9e]`, and `0x805b09e0` (length):
  `[2, 1, 1, 1, 1, 1]`; channel jump table at `0x805b09b0`. For channel 1 the
  handler (`0x803a0194` path) writes byte `4` to AXP register `0x92`, then
  reads reg `0x97`, clears bit 1, writes it back (`0x803a0194-0x803a0214`),
  and finally calls `pmu_set_adc_control(10, 1)` (`0x803a0298-0x803a02a4`).
- `pmu_set_adc_control` (`0x8039fbf0`) reads 2 bytes from reg `0x82` (regs
  `0x82`, `0x83`); for its argument `10` (`>=8`, `!=8`) it sets bit
  `12 - 10 = 2` in the second byte (reg `0x83`) and writes regs `0x82/0x83`
  back (`0x8039fc94-0x8039fcf4`).
- `axp_get_adc_value` (`0x803a069c`) maps its channel argument to a table
  index `channel + 6`: index 7 for channel 1. At `0x805b09f8` the bit-width
  table entry 7 is `0xc` (12 bits); the register table at `0x805b0a34`
  (4-byte stride, low byte) entry 7 is `0x66`. It reads 2 bytes from AXP
  registers `0x66`/`0x67` (`(bits+7)/8 = 2`) and decodes `value = (b0 << 4) |
  (b1 & 0xf)` (`0x803a0700-0x803a0770`). On success returns 0 and stores the
  12-bit value. The code checks `axp_is_adc_suspended()` and would return
  `-0x16` (-EINVAL) if nonzero (`0x803a06b0-0x803a06b8`, `0x803a0774`), but
  k11-axp202 confirms `axp_is_adc_suspended` (`0x8039d70c`) is a constant-0
  stub, so in this build that path is never taken.

So kernel "channel 1" is **AXP202 GPIO1 ADC**, table slot 7, 12-bit result in
registers `0x66`/`0x67` (k11-axp202 §5.3 independently reaches the same
channel-to-register map: channel 0=GPIO0 reg `0x64`, channel 1=GPIO1 reg
`0x66`). Confidence: high (observed in both drivers' disassembly, cross-role
consistent).

### 1.3 Ladder key map (observed data at `0x806968a8`)

One channel entry (16 bytes): `+0 channel`, `+4 range_count`, `+8 last_key`,
`+0xc range pointer`. Each range entry (16 bytes): `+0 keycode`, `+4 lo`,
`+8 hi`, `+0xc stable counter`.

Channel entry `0x806968a8`: `channel=1`, `count=4`, `last_key=0`,
`ranges=0x806968b8`.

| Range addr | keycode | Linux name | lo | hi | Match condition |
|---|---:|---|---:|---:|---|
| `0x806968b8` | 164 | `KEY_PLAYPAUSE` | 2400 | 2800 | `2400 <= value < 2800` |
| `0x806968c8` | 163 | `KEY_NEXTSONG` | 1600 | 2000 | `1600 <= value < 2000` |
| `0x806968d8` | 115 | `KEY_VOLUMEUP` | 0 | 20 | `0 <= value < 20` |
| `0x806968e8` | 114 | `KEY_VOLUMEDOWN` | 800 | 1200 | `800 <= value < 1200` |

- Bounds are half-open `[lo, hi)`: decoded at `0x80383c38-0x80383c60`
  (`slt value,lo` rejects; `slt value,hi` rejects when `value >= hi`).
- Ranges with no match (20..799, 1200..1599, 2000..2399, >=2800) emit no key.
- Default state is no key; the gaps are dead zones (observed from table and
  control flow).

### 1.4 Debounce, repeat, and event behavior (`adc_key_work`, `0x80383bb0`)

Control flow decoded from `0x80383bb0-0x80383da0`:

- Work starts with `next_delay_ms = 10` (`s6=0xa`, `0x80383bf0`); for every
  channel entry it reads the ADC with `axp_get_adc_value` (10 ms poll cadence).
  If the ADC call returns negative, that channel is skipped (`0x80383c24`).
- On a match, the matching range's `+0xc` counter is incremented and the match
  index is remembered (`0x80383c60-0x80383c74`). Other ranges' counters are
  cleared at the end of the channel processing (`0x80383d08-0x80383d3c`).
- Press test: counter must be `>= 4` (`slti v0,v0,4` at `0x80383c90-0x80383c94`)
  and `entry->last_key` must be 0 (`bnel a2,zero,...` at `0x80383c9c`).
  Therefore release-to-press requires 4 consecutive matched polls (~30-40 ms
  at 10 ms cadence) before the key-down event. On key-down it calls
  `input_event(input_dev, EV_KEY, keycode, 1)`, then
  `input_event(input_dev, EV_SYN, SYN_REPORT, 0)`, stores `last_key=keycode`
  and clears the counter (`0x80383ca4-0x80383cd4`).
- While the same key remains in range, `last_key != 0`, so the counter is
  cleared and no second press is emitted (no kernel autorepeat,
  `0x80383c98-0x80383ca0`).
- Release: when the ADC value is in no range (`s3==0`) and `last_key!=0`,
  it emits `input_event(EV_KEY, last_key, 0)` + `EV_SYN`, sets
  `next_delay_ms = 100` (`s6=0x64`), clears `last_key`, then requeues the work
  with `msecs_to_jiffies(100)` (`0x80383cd8-0x80383d04`, `0x80383d54-0x80383d70`).
  The next invocation resets `s6=10`, so 100 ms is a single post-release gap,
  then 10 ms polling resumes.
- The input device has no `EV_REP` bit and no open/close callbacks; the
  delayed work is queued from probe and keeps polling regardless of whether
  userspace has opened the evdev node (observed; power cost is inferred: 100
  AXP I2C reads/s in steady state).
- Suspend/resume: `adc_key_suspend` (`0x803838fc`) sets a byte flag at
  `state+0` to 1 and calls `cancel_delayed_work_sync(&state->work)`.
  `adc_key_resume` (`0x803838b0`) clears the flag and requeues the work after
  10 ms. `adc_key_remove` (`0x8038392c`) is present; no runtime unbind path was
  traced. (observed in disassembly; never tested on device)

## 2. `gpio-keys` driver

### 2.1 Registration, platform data, and buttons

| Object | Address / symbol | Evidence | Confidence |
|---|---|---|---|
| initcall | `0x806fe848` `gpio_keys_init` | calls `platform_driver_register` with driver at `0x806c8040` | high (observed) |
| platform_driver | `0x806c8040` | probe `0x80382628`, remove `0x80382560`, name ptr at `0x806c8054` -> `0x806133a4` `"gpio-keys"` | high (observed) |
| platform_device | `0x806968f8` | pdev->name = `0x806133a4` `"gpio-keys"`; pdev+0x68 = `0x80696960` -> platform_data `0x80696b1c`; boot log line 428: `input: gpio-keys as /devices/platform/gpio-keys/input/input5` | high (observed) |
| platform_data | `0x80696b1c` | `buttons=0x80696aa0`, `nbuttons=2`; fields at `+0x0/+0x4` | high (observed) |
| buttons array | `0x80696aa0` | two 0x2c-byte records; parsed below | high (observed) |
| input name | `0x806133a4` `"gpio-keys"` | pdata+0x18 (custom name) is 0; falls back to `pdev->name` at `0x803826e0-0x803826f4` | high (observed) |
| input phys | `0x80668e44` `"gpio-keys/input0"` | `0x803826f8-0x80382700`; string at `0x80668e44` | high (observed) |
| input id | bus `0x19` (BUS_HOST), vendor `1`, product `1`, version `0x100` | halfwords at `input_dev+0xc..0x12`, `0x8038271c-0x80382738` | high (observed) |

Buttons (observed bytes at `0x80696aa0` and `0x80696acc`, stride `0x2c`):

| Index | Address | code | Linux name | gpio | active_low | desc string | type | wakeup | debounce_interval | can_disable | +0x24 (irq?) / +0x28 (pull?) |
|---:|---|---:|---|---:|---:|---|---:|---:|---:|---:|---|---|
| 0 | `0x80696aa0` | 165 (`0xa5`) | `KEY_PREVIOUSSONG` | 60 | 1 | `0x806133b0` `"prev key"` | 1 (`EV_KEY`) | 0 | 0 | 0 | 0 / 0 |
| 1 | `0x80696acc` | 116 (`0x74`) | `KEY_POWER` | 63 | 1 | `0x806133bc` `"power key"` | 1 (`EV_KEY`) | 1 | 0 | 0 | 0 / 0 |

Field offsets used by `gpio_keys_probe`: `+0` code, `+4` gpio, `+8`
active_low, `+0xc` desc, `+0x10` type, `+0x14` wakeup, `+0x18`
debounce_interval, `+0x1c` can_disable, `+0x24` explicit irq fallback,
`+0x28` pull-config flag (vendor extended layout). All vendor extras are 0 for
these two buttons.

### 2.2 Probe, IRQ setup, and debounce

Decoded from `gpio_keys_probe` (`0x80382628-0x80382b3c`):

- Requires platform_data else returns `-0x13` (-ENODEV) (`0x80382654-0x8038265c`,
  `0x80382aec-0x80382af0`).
- Allocates `0x24 + nbuttons*0x50` bytes with `__kmalloc(..., 0x80d0)` (zeroed)
  and an input device (`0x80382664-0x80382688`); per-button state is at
  `state+0x24 + i*0x50`.
- For each button with valid gpio (`gpio < 0x100`, checked as unsigned):
  - `gpio_request_one(gpio, 1, desc)` (request as input) at
    `0x803827c4-0x803827cc`;
  - no hardware debounce call because `debounce_interval == 0`
    (`0x803827f8-0x8038281c`);
  - `__gpio_to_irq(gpio)` and `request_any_context_irq(irq, handler,
    flags, desc, bdata)` at `0x80382820-0x80382954`.
- For both buttons the valid-gpio, zero-debounce path sets:
  - timer/work pointers: work func `gpio_keys_gpio_work_func` at `0x80382e90`,
    timer func `gpio_keys_gpio_timer` at `0x80382d04`, timer data `bdata`;
  - handler `gpio_keys_gpio_isr` at `0x80382dfc`;
  - IRQ flags `0x83` = `IRQF_TRIGGER_RISING(1) | IRQF_TRIGGER_FALLING(2) |
    0x80` (`0x80` is `IRQF_SHARED` in 3.10; in probe the `0x80` is added when
    `can_disable == 0`: `ori a2,s0,0x80` at `0x8038293c`, `movn` at
    `0x80382944`). Confidence on exact `IRQF_SHARED` name: medium (constant
    bits observed; header naming from 3.10).
  - `input_set_capability(input, button->type ?: EV_KEY, button->code)` at
    `0x80382914-0x80382930`.
- `device_init_wakeup(&pdev->dev, can_wakeup)` is called with the OR of all
  button `wakeup` flags (`0x80382af4-0x80382b00`, `0x80382a80`); because Power
  has `wakeup=1`, the input device is wakeup-capable. Previous has
  `wakeup=0`.
- `sysfs_create_group` at `0x80382a1c` exposes `keys`, `switches`,
  `disabled_keys`, `disabled_switches`, `charge_enable`
  (attribute group/array at `0x806c8094` / `0x806c80a0`; strings at
  `0x80668f74..0x80668fbc`).
- `input_dev` open/close callbacks are `gpio_keys_open` (`0x80381e74`) and
  `gpio_keys_close` (`0x80381cb0`) (`0x80382704-0x80382718`).

No debounce for either key: `debounce_interval=0` and `bdata->timer_debounce`
(the word at `bdata+0x34`) remains 0, so `gpio_keys_gpio_isr`
(`0x80382dfc`) takes the immediate path:
`queue_work_on(1, system_wq, &bdata->work)` (`0x80382e58-0x80382e74`); it does
**not** use `mod_timer`/`gpio_keys_gpio_timer`. (observed; no hardware
debounce was configured)

### 2.3 Event path and wakeup

- `gpio_keys_gpio_work_func` (`0x80382e90`) calls
  `gpio_keys_gpio_report_event(bdata)` and, for wakeup buttons, calls
  `pm_relax(&pdev->dev)` after reporting.
- `gpio_keys_gpio_report_event` (`0x80381dd4`) reads
  `gpio_get_value_cansleep(button->gpio)` (`0x80381dfc`), computes
  `pressed = (raw != 0) ^ active_low` (`0x80381e04-0x80381e0c`), and emits
  `input_event(input, EV_KEY, code, pressed)` followed by
  `input_event(input, EV_SYN, SYN_REPORT, 0)` (`0x80381e34-0x80381e58`).
  For active_low=1, a low GPIO produces value 1 (pressed).
- IRQ handler `gpio_keys_gpio_isr` (`0x80382dfc`) also calls
  `pm_stay_awake(&pdev->dev)` for wakeup buttons (`0x80382e20-0x80382e38`).
- `gpio_keys_open` (`0x80381e74`) iterates buttons and calls
  `gpio_keys_gpio_report_event` for each valid GPIO button, then emits
  `EV_SYN` (`0x80381ed4-0x80381f1c`), so opening the device reports the
  initial state of Previous and Power.
- `gpio_keys_suspend` (`0x80381cf4`) / `gpio_keys_resume` (`0x80381f44`) walk
  buttons and call `irq_set_irq_wake(irq, 1/0)` for buttons with `wakeup=1`
  only when the device is wakeup-armed (`device_may_wakeup` logic).
  Thus only GPIO63 Power is a suspend wake source; GPIO60 Previous is not.
- No kernel autorepeat: `pdata->rep` (`pdata+0xc`) is 0, so `EV_REP` is not
  enabled (`0x8038273c-0x8038275c`), and report_event sends only
  press/release edges.
- `gpio_keys_remove` (`0x80382560`) frees IRQs/work/GPIOs and removes the
  sysfs group. `disabled_keys`/`disabled_switches` exist but both buttons have
  `can_disable=0`.

## 3. Related device: `earpods_adc` (event0, distinct from these two)

Not the subject of this area, but nearby and easy to confuse with `adc_key`:

- Separate platform driver `earpods_adc_probe` at `0x80382fa4` / work
  `0x80383478`, platform_device at `0x80696550` (name `0x80613390`
  `"earpods_adc"`), platform_data at `0x80696af8`.
- Uses AXP helper channel `0` (`*(pdata+4)=0`, passed to `axp_init_gpio_adc`
  at `0x80383200`); input name `"earpods_adc"`, phys `"earpods-adc/input0"`
  (`0x80668fbc`), input id bus `0x19`, vendor `1`, product `2`, version
  `0x100`; boot log line 233 shows input0.
- Its pdata has optional threshold block disabled (`pdata+0x14 == 0`), so probe
  only registers `EV_KEY` codes 163 (`KEY_NEXTSONG`), 165
  (`KEY_PREVIOUSSONG`), 164 (`KEY_PLAYPAUSE`), 208 (`KEY_FASTFORWARD`), 168
  (`KEY_REWIND`) (`0x80383040-0x80383154`); it polls on the same 10 ms work
  cadence. Confidence high for observed constants; not analyzed further.

## 4. Boot-key relevance

| Item | Evidence | Interpretation | Confidence |
|---|---|---|---|
| Kernel drivers are post-boot only | `adc_key`/`gpio-keys` are normal platform drivers initialized in `.init.text`; boot log shows `adc_key` input0/input1 at `[1.03]` and `gpio-keys` input5 at `[3.53]`; neither is called from early boot or U-Boot | Holding a key at power-on is acted on by U-Boot/boot ROM, not by these drivers | high (observed) |
| Previous = USB boot | gpio-keys button 0 is GPIO60 = PB28, the X1000 `BOOT_SEL0` pin (hw.md, verify-b); hardware samples it at reset; `adc_key` cannot select this pin | Hold **Previous** (song back) at power-on for Ingenic USB boot ROM `a108:1000`; the same pin reports `KEY_PREVIOUSSONG` (165) after Linux boots | high for pin/kernel; medium for boot-ROM behavior (cross-role/hardware docs) |
| Volume+ = recovery key | mtd0 strings `uboot:recovery key(adc) press` at file offset `0x47578` and `Mod:   Recovery boot mode.` at `0x475c4`. U-Boot boot-mode function at file offset `0x7de4` (link `0x80101de4` with the mapping file_off+`0x800fa000` used by b48-init) reads CPM scratch `0xb0000034`, accepts `0x1a1a`/`0xa1a1` as recovery, else calls the helper at file offset `0x7b88`; that helper calls U-Boot's AXP ADC function with `a0=7` and returns 1 iff `0 <= value < 0x65` (<=100). Its AXP helper at file offset `0x2c4e4` subtracts 6 (`s0 = a0-6`) and uses the same reg `0x84`/`0x85` bit-1 init path as kernel `axp_init_gpio_adc(channel=1)`, so U-Boot's argument 7 == kernel channel 1's AXP slot. Kernel `adc_key` gives Volume+ window `0 <= raw < 20` (`0x806968d8`, keycode 115). | Hold **Volume+** at power-on to enter recovery (mtd3/Updater); after boot the same physical key is `KEY_VOLUMEUP` | high (independently decoded in mtd0 and kernel; U-Boot link base cross-checked with b48-init) |
| Next is not a boot selector | Next is ADC range 1600..1999 (keycode 163) on `adc_key`; only GPIO60 is `BOOT_SEL0`, and no U-Boot ADC check for Next was found in this pass | The Power+Next USB-boot report does not match the kernel/pin mapping; Previous is the electrically supported USB-boot key | high for mapping; medium for community dispute resolution |
| Power key | gpio-keys button 1: GPIO63, active-low, `wakeup=1`; probe calls `device_init_wakeup(..., true)`; suspend/resume arms `irq_set_irq_wake` for it | Power wakes the SoC from suspend through gpio-keys; not a U-Boot recovery/USB-boot selection key in the kernel path | high (observed) |
| Threshold discrepancy | Kernel Vol+ range `0..19` (`0x806968d8`); U-Boot recovery helper `0x7b88` accepts `0 <= value < 0x65` (0..100) | Both select Volume+, but if the physical ladder's contact/ADC value were between 20 and 100, U-Boot would accept recovery while the kernel driver would see no key after boot. Electrical values are unmeasured | medium (static code differs; open question) |

Kernel user-space link: `hiby_player` (rootfs `usr/bin/hiby_player`) contains
the literal strings `adc_key`, `gpio-keys`, `/dev/input`, and
`earpods_adc_sw` (observed in strings), consistent with it resolving input
devices by name rather than fixed event numbers.

## 5. Open questions and caveats

1. **Electrical ladder values.** k11-axp202 confirms channel 1 = AXP202 GPIO1
   ADC with result in regs `0x66`/`0x67`, matching our decode. The physical
   resistor-ladder values and expected raw ADC codes on a real unit are still
   unmeasured (relevant to the kernel `<20` vs U-Boot `<=100` Volume+ window).
2. **Recovery threshold mismatch.** U-Boot's helper (`mtd0` file offset
   `0x7b88`, `slti ...,0x65`) accepts raw values 0..100, while the kernel
   `adc_key` table accepts only 0..19 for Volume+. Both use the same AXP slot
   (U-Boot argument 7 == kernel channel 1 after the helper's `-6`). Whether
   real hardware ever sits in 20..100 is unmeasured; check raw ADC values if
   recovery-key behavior is verified on a unit.
3. **No hardware verification.** All timings (4×10 ms press debounce, 10 ms
   polling, 100 ms post-release gap), GPIO polarity, and raw ADC readings are
   static-only. The kernel also has no software debounce on gpio-keys; bounce
   behavior on real GPIO60/63 is untested.
4. **Kernel repeat/long-press.** Both drivers emit edge press/release only
   (no `EV_REP`), so long-press/hold behavior (e.g., power menu, volume ramp)
   is implemented in `hiby_player`, not in these drivers.
5. **`earpods_adc` details** were only surveyed to separate it from `adc_key`;
   its callbacks and optional volume ranges were not fully reverse-engineered.
