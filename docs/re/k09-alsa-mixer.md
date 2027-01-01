# ALSA mixer / card controls -> register map (HiBy R3 Pro stock 2.2 kernel)

Role: `k09-alsa-mixer`. Date: 2027-01-01. Scope: static RE of the stock v2.2
kernel ELF only.

Inputs:
- Kernel ELF: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`
  (32-bit MIPS LE, non-stripped, has `.symtab` + kallsyms; base 0x80010000).
- Rootfs: `firmware/firmware/v2.2-mirror-extracted/` (strings only; no binaries executed).
- Existing context: `docs/research/audio.md`, `verify-a.md`.

Labels used below:
- **observed** = instruction/data inspected in this ELF.
- **inferred** = conclusion from code structure / ALSA semantics.
- **unknown** = not established statically.
- Confidence: high/medium/low.

No device, emulator, adb/USB, network, or dynamic execution was used.

---

## 1. Top-line result

There are **16 `struct snd_kcontrol_new` templates** in 4 tables for the R3 Pro
cards. All use `info = snd_soc_info_volsw` (0x803f51ec), interface MIXER (2),
index 0, count 1, access 0 in the template (ALSA default read/write, no TLV,
no VOLATILE; step is left at ALSA default 1). Ranges/steps are therefore raw
integers from `struct soc_mixer_control`; there is no kernel dB/TLV mapping
(observed, high).

| Card / path | ALSA card | Codec controls | Card controls | Effective controls |
|---|---|---|---|---|
| CS43131 (`chip_probe` 0x8040dcf8, card 0x806df944) | `r3pro` | 3 (added in `cs43131_probe` 0x80404298) | 6 in table 0x805b8abc, but only entry 0 registers (see §4) | Left/Right Playback Volume, Digital Filter, Output Port Switch = **4** |
| ES9218/ES9219 (`r3pro_platform_probe` 0x8040e69c, card 0x806dfd24) | `r3pro` | 6 (codec driver controls at 0x806d0744 -> 0x805b7eb4) | 1 in table 0x805b8bec | Left/Right Playback Volume, Digital Filter, Hardware Mute, isDSD, DOP_EN, Output Port Switch = **7** |
| S/PDIF (`snd_sa_spdif_probe` 0x8040eea0, card 0x806e0014) | `sa_spdif` | none | none (card+0xac = 0, card+0xb0 = 0) | **0** |

The two `r3pro` cards are mutually exclusive: `r3pro_platform_probe` returns
`-EINVAL` when GPIO19 `dac_choice == 1` (CS43131), and `chip_probe` / the
codec drivers fail when `dac_choice == 0` (ES9218). Evidence: GPIO19 reads at
0x8040e6b8-0x8040e734 (string 0x8067c438) and 0x8040dd50-0x8040dda4; cs43131
i2c probe 0x80403df4-0x80403e68; es9218 platform probe 0x80405980-0x804059f8.
(observed, high).

Address/table summary:
- `snd_soc_info_volsw` = 0x803f51ec; private value is a pointer to
  `struct soc_mixer_control` (fields used: `min +0`, `max +4`,
  `platform_max +8`, `reg +0xc`, `rreg +0x10`, `shift +0x14`,
  `rshift +0x18`). All R3 Pro `platform_max` values are already non-zero, so
  the lazy `platform_max = max` write in `snd_soc_info_volsw` does not occur.
- `snd_ctl_add` = 0x803cca9c; duplicate id returns `-EBUSY` (-0x10) at
  0x803ccad4/0x803ccae0.
- `snd_soc_add_controls` = 0x803f49a8 stops at the **first** failing control
  and returns its error (dev_err at 0x803f4a20; no continue).
- `snd_soc_add_card_controls` = 0x803f4df0 passes `data = card`.
- `snd_soc_add_codec_controls` = 0x803f4a70 passes `data = codec`, prefix =
  `codec->name_prefix` (`+4`).
- `snd_soc_register_card` = 0x803f63b8 probes codecs (calls `soc_probe_codec`
  at 0x803f6cb0/0x803f6ce4/0x803f729c) before adding card controls at
  0x803f7314 (observed, high).

---

## 2. Control tables (all observed, high confidence)

Table entry = 12 words / 0x30 bytes:
`iface(0), device(4), subdevice(8), name(12), index(0x10), access(0x14),
count(0x18), info(0x1c), get(0x20), put(0x24), private_data? (0x28),
private_value (0x2c)`. In this kernel the `soc_mixer_control *` is at +0x2c
(used by `snd_soc_info_volsw` via kcontrol+0x5c).

### 2.1 CS43131 codec table @ 0x805b7b78 (3 entries; registered in `cs43131_probe`)

`cs43131_probe` 0x80404218 calls `snd_soc_add_codec_controls(codec,
0x805b7b78, 3)` at 0x80404294-0x8040429c. CS43131 codec_driver (`0x806d022c`)
has `controls` field (+0x10) = 0, so this manual add is the only registration.

| # | Entry | Name | get | put | private_value (mc: min,max,pmax,reg,rreg,shift,rshift) | Type/range |
|---|---|---|---|---|---|---|
| 0 | 0x805b7b78 | Left Playback Volume | `left_vol_get` 0x80403948 | `left_vol_put` 0x80403c88 | 0x806d0338 = [0,255,255,0,0,0,0] | INTEGER 0..255, count 1 |
| 1 | 0x805b7ba8 | Right Playback Volume | `right_vol_get` 0x8040395c | `right_vol_put` 0x80403c34 | 0x806d0358 = [0,255,255,0,0,0,0] | INTEGER 0..255, count 1 |
| 2 | 0x805b7bd8 | Digital Filter | `cs43131_digital_get_filt` 0x80403970 | `cs43131_digital_set_filt` 0x8040417c | 0x806d0378 = [0,3,3,0,0,0,0] | INTEGER **0..3**, count 1 |

### 2.2 ES9218/ES9219 codec table @ 0x805b7eb4 (6 entries)

Registered automatically by `soc_probe_codec` because codec_driver 0x806d0734
has controls at +0x10 = 0x806d0744 -> 0x805b7eb4, count +0x14 = 6
(0x806d0734+0x14 = 0x806d0748 = 6). `soc_probe_codec` adds them at 0x803f4cf0
after calling codec probe (so `es9218_codec_probe` has already set drvdata).

| # | Entry | Name | get | put | private_value (min,max,pmax,reg,rreg,shift,rshift) | Type/range |
|---|---|---|---|---|---|---|
| 0 | 0x805b7eb4 | Left Playback Volume | `es9218_get` 0x804053d0 | `es9218_vola_put` 0x80405628 | 0x806d0848 = [0,255,255,0x0f,0x0f,0,0] | INTEGER 0..255 |
| 1 | 0x805b7ee4 | Right Playback Volume | `es9218_get` | `es9218_volb_put` 0x804055c4 | 0x806d0868 = [0,255,255,0x10,0x10,0,0] | INTEGER 0..255 |
| 2 | 0x805b7f14 | Digital Filter | `es9218_get` | `es9218_filter_put` 0x80405564 | 0x806d0888 = [0,7,7,7,7,5,5] | INTEGER 0..7 |
| 3 | 0x805b7f44 | Hardware Mute | `es9218_get` | `es9218_mute_put` 0x804054b4 | 0x806d08a8 = [0,1,1,7,7,0,0] | BOOLEAN 0..1 (max 1, name lacks " Volume") |
| 4 | 0x805b7f74 | isDSD | `ctr_get_is_dsd` 0x804053a8 | `ctr_set_is_dsd` 0x804053a0 | 0x806d08c8 = [0,1,1,0,0,0,0] | BOOLEAN 0..1 |
| 5 | 0x805b7fa4 | DOP_EN | `es9218_get` | `es9218_dop_enable_put` 0x80405508 | 0x806d08e8 = [0,1,1,6,6,3,3] | BOOLEAN 0..1 |

The names 0x806792d0/0x806792e8/0x80679300/0x806794c4/0x806794d4/0x806794dc
are the ASCII strings (`Left Playback Volume`, `Right Playback Volume`,
`Digital Filter`, `Hardware Mute`, `isDSD`, `DOP_EN`).

### 2.3 r3pro CS-card table @ 0x805b8abc (6 entries, count 6)

Card 0x806df944; card+0xac = 0x806df9f0 -> table, card+0xb0 = 6.
Registered by `chip_probe` 0x8040dcf8 -> `snd_soc_register_card` 0x8040df28.
Names of card/links: "r3pro", "r3pro-cs43131-i2s"/"r3pro-cs43131-pcm",
codec "cs43131-codec" (observed in data at 0x806dfb48).

| # | Entry | Name | get | put | private_value (min,max,pmax,...) |
|---|---|---|---|---|---|
| 0 | 0x805b8abc | Output Port Switch | `dummy_show` 0x8040d8c0 (no fill, returns 0) | `output_store` 0x8040e48c -> `set_output` 0x8040e0e4 | 0x806dfc10 = [0,6,6,0,0,0,0] |
| 1 | 0x805b8aec | Left Playback Volume | `dummy_show` | `left_volume_store` 0x8040d8c8 (returns 0, no-op) | 0x806dfc30 = [0,255,255,...] |
| 2 | 0x805b8b1c | Right Playback Volume | `dummy_show` | `right_volume_store` 0x8040d8d0 (returns 0, no-op) | 0x806dfc50 = [0,255,255,...] |
| 3 | 0x805b8b4c | Digital Filter | `dummy_show` | `filter_store` 0x8040dba4 (calls `snd_soc_dai_set_fmt`, see §4) | 0x806dfc70 = [0,3,3,...] |
| 4 | 0x805b8b7c | Hardware Mute | `dummy_show` | `hardware_mute_store` 0x8040d8d8 (no-op, returns 0) | 0x806dfc90 = [0,1,1,...] |
| 5 | 0x805b8bac | isDSD | `dummy_show` | `dummy_store` 0x8040d8e0 (no-op, returns 0) | 0x806dfcb0 = [0,1,1,...] |

### 2.4 r3pro ES-card table @ 0x805b8bec (1 entry, count 1)

Card 0x806dfd24; card+0xac = 0x806dfdd0 -> table, card+0xb0 = 1.
Registered by `r3pro_platform_probe` 0x8040e69c -> `snd_soc_register_card`
0x8040e7b4. DAIs: "r3pro-es9218-i2s"/"r3pro-es9218-pcm", codec
"es9218-codec".

| # | Entry | Name | get | put | private_value |
|---|---|---|---|---|---|
| 0 | 0x805b8bec | Output Port Switch | `r3pro_get` 0x8040e550 | `r3pro_output_put` 0x8040ecec -> `r3pro_set_output` 0x8040eb3c | 0x806dff94 = [0,6,6,0,0,0,0] |

`sa_spdif` card 0x806e0014 has controls=0/num=0 (observed), so `amixer -c 1`
has no controls from this kernel.

---

## 3. ES9218/ES9219 handler semantics (observed, high unless noted)

Private data at runtime for ES9218 codec controls is the 0x30-byte object
allocated in `es9218_codec_probe` 0x80405874 (dev_set_drvdata on
`codec->dev`), call it `pdata`. `es9218_get` gets it via
`kcontrol->private_data` = codec -> `codec->dev` (+0xc) ->
`dev_get_drvdata`. `pdata+0` is the es9218 core pointer; relevant caches:
`pdata+8` filter, `pdata+0xc` left vol, `pdata+0x10` right vol,
`pdata+0x18` Hardware Mute cache, `pdata+0x2c` DOP_EN. The core struct
(0x78 bytes, allocated in `es9218_core_probe` 0x80404618) has at least:
`core+0xc` regmap, `core+0x14` power state, `core+0x68` left vol cache,
`core+0x6c` right vol cache, `core+0x70` muted flag, `core+0x74` is_es9219.
(observed, high; some core fields inferred by use).

### 3.1 `es9218_get` 0x804053d0

Reads **cached values**, never hardware. Dispatches on `mc->reg` (`+0xc`) and
`mc->shift` (`+0x14`):
- reg 0x0f -> `pdata+0xc` (Left Vol)
- reg 0x10 -> `pdata+0x10` (Right Vol)
- reg 7, shift 5 -> `pdata+8` (Digital Filter)
- reg 7, shift 0 -> `pdata+0x18` (Hardware Mute; initialized 0, no writer)
- reg 6, shift 3 -> `pdata+0x2c` (DOP_EN)
- anything else -> returns `-EINVAL` (-0x16) and does not write value.
  `ucontrol->value.integer.value[0]` is at +0x48.

Consequence: `Hardware Mute` reads 0 forever on ES path (its put is a no-op).
All control gets return 0 (success) and return 0 even if the stored value is 0.

### 3.2 ES9218 puts

- **Left `es9218_vola_put` 0x80405628**: value = `ucontrol->value[0]`
  (+0x48), no bounds check in handler. Always stores full 32-bit value to
  `pdata+0xc` and `core+0x68`. Then `lw v0,0x70(core)`: if **muted flag is
  nonzero**, skips hardware write; if 0, calls
  `es9218_snd_soc_write(codec, 0x0f, value)` (0x80404c60). The write path
  masks value to 8 bits (`a2 & 0xff`) at 0x80404c88; it writes the low byte to
  primary I2C path `core+4` and, if `core+0x58 == 1`, also to secondary path
  `core+8` (balanced/dual-DAC mirroring). Returns 0 (no change notify).
- **Right `es9218_volb_put` 0x804055c4**: same with `pdata+0x10`,
  `core+0x6c`, register 0x10.
- **Digital Filter `es9218_filter_put` 0x80405564**: checks `value < 8`
  (`sltiu`) else returns `-EINVAL` (-0x16). Stores `value` to `pdata+8`.
  Calls `es9218_snd_soc_update_bits(codec, 7, 0xe0, value<<5)` (reg 0x07
  bits 7:5, preserving bit 0 mute and other bits). Does **not** check muted
  flag. Returns 0.
- **Hardware Mute `es9218_mute_put` 0x804054b4**: only calls
  `dev_get_drvdata` (ignored) and `printk("[R3PRO]es9218_mute_put %s",
  value ? "mute" : "unmute")` (format 0x80679458; strings "mute" 0x80613544,
  "unmute" 0x80679450). No register/cache mutation. Returns 0. **No-op.**
- **isDSD `ctr_set_is_dsd` 0x804053a0 / `ctr_get_is_dsd` 0x804053a8**:
  `jr ra; v0=0`. No access to ucontrol/caches/hardware. **No-op both ways**
  (get does not fill value).
- **DOP_EN `es9218_dop_enable_put` 0x80405508**: coerces value with
  `sltu s0,zero,s0` (0/1), calls `es9218_regmap_update_bits(reg=6, mask=8,
  val=bit<<3)` (reg 0x06 bit 3), stores 0/1 in `pdata+0x2c`. Returns 0.

### 3.3 ES mute/auto-mute side effects (affects mixer hardware state)

- `es9218_snd_soc_write` / `update_bits` / `regmap_update_bits` (0x80404c60,
  0x80404b30, 0x80404bc8) use the global core pointer at 0x80780fe0, not the
  `codec`/`regmap` argument (incoming a0 is overwritten); register writes go
  through `es9218_base_i2c_write_reg` and may be mirrored to the second path
  based on `core+0x58 == 1`.
- `es9218_core_set_power_state(core, state)` 0x80405084: state 0 powers the
  DAC down; state 1 powers up and, when transitioning, applies a register
  patch table selected by `core+0x74` (ES9219 table 0x806d050c len 0x28, or
  ES9218 table 0x806d064c len 0x0d) via `es9218_regmap_register_patch`
  (0x80405258-0x80405288). Per `verify-a`, these tables set regs 0x0f/0x10 to
  0 (loudest), so a power-up can reset hardware volume even though PIDs keep
  the cached value in `pdata/core`.
- `r3pro_trigger` 0x8040eaac: for trigger commands 1 (START), 4, 6 it queues
  `r3pro_queue_mute_work(chip, request=0)`; for command 0 (STOP) it queues
  request=1 (0x8040eaf8-0x8040eb24). `r3pro_queue_mute_work` 0x8040ea1c stores
  request at chip+0x14, sets global 0x80781310=1, and queues delayed work at
  chip+0x18 (delay passed as 0).
- `r3pro_schedule_mute_work` 0x8040e83c: on request!=0 writes regs 0x0f/0x10
  = 0xfe, sets reg 0x07 bit 0 = 1, sets muted flag at offset 0x70; on
  request==0 clears reg 0x07 bit 0, clears muted flag, and writes cached
  volumes from offsets 0x68/0x6c to regs 0x0f/0x10. (observed, high for
  register writes).
  **Open discrepancy:** this work function computes its base from
  `work-0x18`, which is the 0x4c-byte card-private wrapper allocated in
  `r3pro_platform_probe` 0x8040e76c (`devm_kzalloc(dev, 0x4c, ...)`), then
  uses offsets 0xc/0x68/0x6c/0x70 that match `struct es9218_core`, not the
  wrapper. Either an implicit core deref is missing from this static reading
  or there is a latent out-of-bounds access. Confidence in the exact
  muted-cache object is medium; verify on device if relying on
  "write-while-muted is restored on unmute". See §8.

### 3.4 ES9218 register map for controls (observed)

| ALSA control | Range | Cache | Hardware reg/bits | Get source |
|---|---|---|---|---|
| Left Playback Volume | 0..255 (INTEGER) | pdata+0xc, core+0x68 | reg 0x0f (byte) when core+0x70==0 | pdata+0xc |
| Right Playback Volume | 0..255 | pdata+0x10, core+0x6c | reg 0x10 (byte) when core+0x70==0 | pdata+0x10 |
| Digital Filter | 0..7 (INTEGER), put rejects >=8 | pdata+8 | reg 0x07 bits 7:5 (mask 0xe0) | pdata+8 |
| Hardware Mute | 0..1 (BOOLEAN) | pdata+0x18 (never written) | none | pdata+0x18 (=0) |
| isDSD | 0..1 (BOOLEAN) | none | none | no-op get |
| DOP_EN | 0..1 (BOOLEAN) | pdata+0x2c | reg 0x06 bit 3 (mask 0x08) | pdata+0x2c |

Note: the kernel does not expose analog volume / amp mode / LowFi as mixer
controls; those come from the init/patch tables at power-up (consistent with
`docs/research/audio.md`).

---

## 4. CS43131 handler semantics (observed, high unless noted)

CS43131 codec state is the 23-entry 8-byte table at 0x806d0100 (entry i:
u32 register address + byte data at +4; `cs43131_i2c_write` 0x80403b80 takes
entry index, builds a 5-byte packet `addr_hi, addr_mid, addr_lo, 0, data`
via `cs43198_i2c_write_reg` 0x80403acc). Table base 0x806d0100 is memset to 0
at probe and then `cs43131_mode_init` / control functions fill/write it.

Dual-chip address gating: `cs43131_i2c_write` reads global 0x80780f8c
(`state+0xc`, init 2 at 0x804042a0):
- 0 -> write I2C slave address 0x30 only
- 1 -> write 0x33 then 0x30
- other (2 after probe/off/SPDIF) -> skip I2C write.
`cs43131_mode_init` 0x80404328 sets 0x80780f8c = arg; sets global 0x80780f90
(arg==2) i.e. "block control writes" flag; for arg 0 or 1 writes all 23
entries via `cs43131_i2c_write(0..0x16)`, and for arg 1 also performs extra
writes to I2C addr 0x33 toggling entry 0x10/0x11 data bits 0xc (0x80404384-
0x804043f0). Both global flags live in CS43131 state struct 0x80780f80
(0x50-byte zeroed area, probe 0x804042a0-0x804042fc).

### 4.1 CS43131 gets/puts

- **Left `left_vol_get` 0x80403948**: loads cached entry 9 data at 0x806d014c
  and writes `ucontrol->value[0]`. Returns 0.
  **`left_vol_put` 0x80403c88**: `lbu` (low byte) from `value[0]`, stores to
  entry 14 data (0x806d0174) and entry 9 data (0x806d014c). If global
  0x80780f90 == 0, calls `cs43131_i2c_write(9)` and `cs43131_i2c_write(0xe)`
  (writes entries 9, 14 using mode gating). Returns 0.
- **Right `right_vol_get` 0x8040395c**: reads entry 8 data at 0x806d0144.
  **`right_vol_put` 0x80403c34**: stores byte to entry 13 data (0x806d016c)
  and entry 8 data (0x806d0144); if 0x80780f90==0 calls i2c_write(8) and
  i2c_write(0xd). Returns 0.
  Values are truncated to 8 bits by `lbu`; no range check in driver; no change
  notify.
- **Digital Filter get `cs43131_digital_get_filt` 0x80403970**: `jr ra;
  v0=0`, does **not** fill ucontrol value. **No-op read** (defect: read back
  does not reflect written filter; likely shows 0/stale).
  **put `cs43131_digital_set_filt` 0x8040417c**: reads `value[0]`, masks `&3`;
  updates entry 12 (0xc) data at 0x806d0164: clears bits 7:6 (`& ~0xc0`) and
  ORs `(v&3)<<6`. If v is 2 or 3 sets entry 21 data (0x806d01ac) = 0xc0 and
  entry 22 data (0x806d01b4) = 0x08; else sets them to 0xf0 and 0x0c. If
  0x80780f90==0, calls `cs43131_i2c_write(0xc)`, `(0x15)`, `(0x16)`. Returns 0.
- Entry/register map (from table dump at 0x806d0100; register = 3-byte big
  endian from the u32 stored in each entry):
  - entry 8 addr `00 07 00`, entry 9 `00 07 01` (right/left volume primary)
  - entry 13 addr `00 09 01`, entry 14 `00 09 02` (right/left volume second)
  - entry 12 addr `00 09 00` data bits7:6 (filter), entries 0x15/0x16 addr
    `00 09 0a` / `00 09 0b` (filter-dependent data)
  - default init table values at reset: entry 8/9/13/14 data = 0x55 (85), so
    CS `amixer cget` volume defaults to 85 (unlike ES path default 0).
  Direction/scale (dB per unit) of CS43131 volume is **unknown** from this
  kernel; no TLV/dB mapping is exposed.

### 4.2 Card table duplicate-name effect (important)

Both r3pro cards have `codec_conf = NULL` (card+0x94 = 0, card+0x98 = 0), so
`soc_probe_codec` (0x803f4ad8-0x803f4b4c) leaves `codec->name_prefix` unset/
zero; codec control names are unprefixed. Codec controls are added before
card controls in `snd_soc_register_card`. On the CS43131 card the card table
0x805b8abc is added after cs43131's 3 codec controls:
1. entry 0 "Output Port Switch" -> unique, added.
2. entry 1 "Left Playback Volume" -> duplicate of codec control id -> 
   `snd_ctl_add` returns `-EBUSY` (-0x10); `snd_soc_add_controls` logs
   "ASoC: Failed to add ..." and returns immediately.
3. entries 2..5 (Right Playback Volume, Digital Filter, Hardware Mute, isDSD)
   are **never added** on CS path. Thus the no-op volume/mute/isDSD card stubs
   and `filter_store` are unreachable via ALSA in the normal case.
(observed + inferred from ALSA ordering; confidence high; see open question on
name_prefix initialization).

If `filter_store` were reached: 0x8040dba4 loads card chip pointer global
0x80781300, does `lw a0,0x8(chip)` and calls `snd_soc_dai_set_fmt(dai=that,
fmt=value)`—not a DAC filter write. That looks like a placeholder/dead path.

---

## 5. Output Port Switch / card control side effects

### 5.1 ES9218/ES9219 card (0x805b8bec): `r3pro_get` / `r3pro_output_put`

- `r3pro_get` 0x8040e550: requires `mc->reg == 0` (else -EINVAL); reads
  `card->drvdata` (`private_data + 0x194`) -> 0x4c wrapper, then `wrapper+8`
  (current output, initialized 5 = off at probe 0x8040e798-7a0) into
  `value[0]`. Returns 0.
- `r3pro_output_put` 0x8040ecec: `lw a0,0x194(kcontrol->private_data)`
  (wrapper) and `lw a1,0x48(ucontrol)` (signed int value), tail-jumps to
  `r3pro_set_output` 0x8040eb3c. Returns 0; no validation in put beyond info
  range 0..6.
- `r3pro_set_output(wrapper, port)` observed behavior:
  1. Spins (10 ms sleeps) while `wrapper+0x18` (delayed work pending bit)
     is set (0x8040eb64-0x8040eb6c).
  2. If port == current (`wrapper+8`): skips power/GPO switching, but for
     port-1 (unsigned) < 3 i.e. ports **1,2,3** still calls
     `es9028_codec_start_powerup_init` (0x8040ec8c-0x8040eca0). So "same
     port returns at once" is only true for port 0 and 4..6 on this path.
  3. New port: gets `core = *(wrapper)`; for port==5 if `core+0x64 != 0`,
     clears it, powers off, restores it to 1 (0x8040eb80-0x8040eba4); otherwise
     calls `es9218_core_set_power_state(core, 0)`; sleeps 30 ms
     (0x8040ebb0-0x8040ebb8).
  4. Port routing:
     - port 0: `hbc2500_set_gpo_v2("IOL11A", 0)`; `set_dsp_mode(wrapper, 1)`
       (0x8040ebf8-0x8040ec08); no powerup init.
     - ports 1,2: `hbc2500_set_gpo_v2("IOL11A", 0)`;
       `es9218_set_hp_bal_mode(0)`; `set_dsp_mode(wrapper, 2)`; then
       `es9028_codec_start_powerup_init` (0x8040ec1c-0x8040ec38, 0x8040ec9c).
     - port 3: `hbc2500_set_gpo_v2("IOL11A", 1)`;
       `es9218_set_hp_bal_mode(1)`; `set_dsp_mode(wrapper, 2)`; then
       `es9028_codec_start_powerup_init` (0x8040ec0c-0x8040ec38, 0x8040ec9c).
     - ports 4,5,6 and negative/unexpected: `hbc2500_set_gpo_v2("IOL11A", 0)`;
       `set_dsp_mode(wrapper, 0)` (disable path) (0x8040ec3c-0x8040ec50).
  5. Stores `wrapper+8 = port`; if `core+0x54 == 1`, drives GPIO `core+0x50`
     high if `core+0x58 == core+0x54` else low (0x8040ec54-0x8040ec88).
  6. Calls `es9028_codec_start_powerup_init` if port in 1..3 (see above).
     That function (0x80405a2c) calls `es9218_core_set_power_state(core,1)`
     (which may apply the ES9218/ES9219 patch table and reset volume regs to
     0=loudest if a power transition occurs), then re-applies cached filter
     (`pdata+8`) to reg 7 mask 0xe0 and cached byte `pdata+0x20` to reg 0x0e
     mask 0x9f. It does **not** re-apply cached volume regs. (This matches
     verify-a's port-switch volume-reset warning; observed.)
  7. Returns 0 always (even when port changed -> no ALSA change notify).

`set_dsp_mode` (0x8040e910) writes wrapper+0xc=mode and drives the FPGA:
mode 1 -> `hbc2500_set_spdif_mode(1)` + `hbc2500_enable()`; mode 2 ->
`hbc2500_set_spdif_mode(0)` + `hbc2500_enable()` + `hbc2500_start()`;
mode 0 -> `hbc2500_disable()`. `hbc2500_set_gpo_v2` 0x8040c918 compares the
string argument with "IOL11A" (0x8067c0fc) and writes FPGA GPO bit 0 (0x400
command) only for that codec string.

### 5.2 CS43131 card (0x805b8abc): `output_store` / `dummy_show`

- get `dummy_show` 0x8040d8c0: `jr ra; v0=0`, does not fill value -> ALSA
  read does not return the actual cached output; userspace likely sees 0.
- put `output_store` 0x8040e48c: loads `value[0]` (+0x48) and tail-jumps to
  `set_output` 0x8040e0e4. Internal current port is `cs_chip+0x14` at global
  card drvdata/global 0x80781300, initialized 5 (off) at 0x8040df04-0x8040df18.
- `set_output` 0x8040e0e4: mutex lock `cs_chip+0x18`; if new == current
  returns immediately (unlock/return 0, no work). Otherwise sequences GPIOs
  (`set_gpio_state` 0..5 with 5 ms sleeps), `set_dsp_mode`, and
  `cs43131_mode_init`:
  - port 0: path 0x8040e14c -> `set_dsp_mode(1)`, `cs43131_mode_init(2)`.
  - ports 1,2: path 0x8040e2ec -> `set_dsp_mode(2)`,
    `cs43131_mode_init(0)`.
  - port 3: path 0x8040e1fc -> `set_dsp_mode(2)`, `cs43131_mode_init(1)`.
  - ports 4..6 and negative: path 0x8040e3d0 -> `set_dsp_mode(0)`,
    `cs43131_mode_init(2)`.
  Stores `cs_chip+0x14 = port`; unlocks; returns 0 (no change notify).
  `cs43131_mode_init(0/1)` also writes all 23 init entries (resetting the
  cached table data including volume defaults 0x55), while mode 2 writes none
  and sets the block-write flag 0x80780f90=1. So selecting port 1/2/3 resets
  CS43131 cached volume/filter values to table defaults; subsequent volume
  writes update the table only if 0x80780f90==0 (true after mode 0/1).
- Other card table entries: see §4.2; they do not register, and their put
  handlers are no-ops (except `filter_store` which is a DAI-format stub).

---

## 6. No-op / defective controls (summary)

| Path | Control | Behavior |
|---|---|---|
| ES9218 | Hardware Mute | get returns cached `pdata+0x18` (always 0); put only `printk`; no register change. |
| ES9218 | isDSD | get/put immediate `return 0`, no ucontrol fill, no state change. |
| ES9218 | all controls | puts return 0 even on change -> no ALSA change notification; `isDSD`/`Hardware Mute` type BOOLEAN; no TLV. |
| CS43131 | Digital Filter get | `jr ra; v0=0`, does not write value; reads back stale/user buffer (usually 0) even after a successful put. |
| CS43131 | card table entries 1..5 | Left/Right Volume, Hardware Mute, isDSD no-op stubs; `filter_store` writes DAI fmt; **not registered** due duplicate abort at entry 1. |
| CS43131 | Output Port Switch get | `dummy_show` no fill; actual state is `cs_chip+0x14`. |
| sa_spdif | (none) | no controls table. |

---

## 7. Validation / edge cases worth knowing

- No handler clamps ES9218 volume to 255 in `es9218_vola_put`/`volb_put`
  (they store full 32-bit into caches and mask only the I2C byte with
  `& 0xff`); filter put explicitly rejects >=8; DOP_EN normalizes nonzero to
  1; Output Port Switch puts rely on ALSA info range 0..6 but `r3pro_set_output`
  and `set_output` branch defensively (negative -> off branch). Whether ALSA
  core rejects out-of-range user writes before put was not traced. (observed;
  inference medium)
- All template `access=0` becomes ALSA default read/write (3) in
  `snd_ctl_new1`; `count=0` becomes 1. No TLV, no dB scale; ES9218 0.5 dB/step
  is external (Rockbox es9218.h), CS43131 scale unknown. (observed + inferred)
- All puts return 0; ALSA's "changed" notification (put >0) is never emitted
  by these handlers. (observed, high)
- ES volume writes while muted are cached in `pdata/core` and skipped at the
  I2C write if `core+0x70 != 0`; unmute work restores from `core+0x68/0x6c`
  (subject to §3.3 object discrepancy). Port switch power-up applies patch
  table which may reset reg 0x0f/0x10 to 0 = loudest and restores only reg 7
  filter and reg 0x0e, not volume. (observed; verify-a confirmed table
  values; high for register writes)
- CS43131 control I2C writes are gated twice: global 0x80780f90 (mode 2 / off
  blocks all) and global 0x80780f8c (0 -> 0x30 only, 1 -> 0x33+0x30, 2 ->
  skip). So `amixer cset` can update the cached table while no I2C traffic
  occurs if DAC is off/SPDIF/uninitialized. (observed, high)

---

## 8. Open questions / limits

1. **r3pro_schedule_mute_work base pointer discrepancy** (§3.3): disassembly
   derives base as `work-0x18` (the 0x4c card wrapper) but uses es9218_core
   offsets 0x68/0x6c/0x70. Need either a second look with a decompiler/human
   or device verification to confirm whether write-while-muted caching works
   as described or whether this is an OOB bug. Confidence medium.
2. `codec->name_prefix` (+4 in struct snd_soc_codec) is not explicitly
   initialized by `snd_soc_register_codec`; with `codec_conf == NULL` it is
   expected to be 0 (fresh slab) making CS card duplicate names fail. Confirm
   with `amixer -c 0 contents` on a CS43131 unit. (inferred, medium-high)
3. CS43131 volume/register semantics and dB scale (regs 00 07 00/01,
   00 09 01/02; default byte 0x55) are raw addresses only; no datasheet
   semantics established here.
4. What exactly is `core+0x64` toggled only for port 5 in `r3pro_set_output`?
   (probe sets it from platform data; likely related to DAC/analog power or
   balanced flag; unknown).
5. Whether ALSA core enforces value range before calling kcontrol put (the
   presence of `es9218_filter_put`'s own <8 check suggests not necessarily);
   not traced here.
6. ES9218 balanced/dual DAC mirroring condition `core+0x58 == 1` is inferred
   from `es9218_regmap_write`/`es9218_snd_soc_write` dual-path writes and
   `es9218_set_hp_bal_mode`; exact meaning of core+0x54/0x58 (has_balance vs
   hp/bal mode) is for k07 to confirm.

---

## 9. Key addresses quick reference

| Symbol / object | Address |
|---|---|
| `snd_soc_info_volsw` | 0x803f51ec |
| `snd_soc_add_controls` | 0x803f49a8 |
| `snd_soc_add_codec_controls` | 0x803f4a70 |
| `snd_soc_add_card_controls` | 0x803f4df0 |
| `snd_soc_register_card` | 0x803f63b8 |
| `snd_ctl_add` | 0x803cca9c |
| cs43131 codec control table (3) | 0x805b7b78 |
| es9218 codec control table (6) | 0x805b7eb4 |
| r3pro CS-card control table (6) | 0x805b8abc |
| r3pro ES-card control table (1) | 0x805b8bec |
| `cs43131_probe` / `snd_soc_add_codec_controls` call | 0x80404218 / 0x80404298 |
| `es9218_codec_probe` / codec_driver | 0x80405874 / 0x806d0734 |
| `chip_probe` (CS card) / card 0x806df944 | 0x8040dcf8 |
| `r3pro_platform_probe` (ES card) / card 0x806dfd24 | 0x8040e69c |
| `snd_sa_spdif_probe` / card 0x806e0014 | 0x8040eea0 |
| `left_vol_get` / `left_vol_put` | 0x80403948 / 0x80403c88 |
| `right_vol_get` / `right_vol_put` | 0x8040395c / 0x80403c34 |
| `cs43131_digital_get_filt` / `cs43131_digital_set_filt` | 0x80403970 / 0x8040417c |
| `cs43131_i2c_write` / `cs43198_i2c_write_reg` | 0x80403b80 / 0x80403acc |
| `cs43131_mode_init` | 0x80404328 |
| CS43131 23-entry table / state globals | 0x806d0100 / 0x80780f80 (+0xc=0x80780f8c, +0x10=0x80780f90) |
| `es9218_get` | 0x804053d0 |
| `ctr_set_is_dsd` / `ctr_get_is_dsd` | 0x804053a0 / 0x804053a8 |
| `es9218_mute_put` | 0x804054b4 |
| `es9218_dop_enable_put` | 0x80405508 |
| `es9218_filter_put` | 0x80405564 |
| `es9218_volb_put` / `es9218_vola_put` | 0x804055c4 / 0x80405628 |
| `es9218_snd_soc_update_bits` / `es9218_regmap_update_bits` | 0x80404b30 / 0x80404bc8 |
| `es9218_snd_soc_write` / `es9218_regmap_write` | 0x80404c60 / 0x80404cec |
| `es9218_core_set_power_state` | 0x80405084 |
| `es9028_codec_start_powerup_init` | 0x80405a2c |
| `r3pro_get` / `r3pro_output_put` | 0x8040e550 / 0x8040ecec |
| `r3pro_set_output` | 0x8040eb3c |
| `r3pro_trigger` / `r3pro_queue_mute_work` / `r3pro_schedule_mute_work` | 0x8040eaac / 0x8040ea1c / 0x8040e83c |
| `output_store` / `set_output` (CS) | 0x8040e48c / 0x8040e0e4 |
| `dummy_show` / `dummy_store` | 0x8040d8c0 / 0x8040d8e0 |
| `left_volume_store` / `right_volume_store` / `hardware_mute_store` | 0x8040d8c8 / 0x8040d8d0 / 0x8040d8d8 |
| `filter_store` | 0x8040dba4 |
| `hbc2500_set_gpo_v2` / `set_dsp_mode` | 0x8040c918 / 0x8040e910 |
