# p36 — hiby_player ALSA output, gain/volume, DSD, jack/port logic

Static RE of stock firmware 2.2 `hiby_player` (SHA-256 and rootfs under `firmware/firmware/v2.2-mirror-extracted/`), plus a string check of the stock v2.2 kernel ELF. No device, adb, USB, emulation, or execution of firmware code was used.

Labels: **observed** = disassembly/data in the artifact; **inferred** = interpretation not proven at runtime; **documented** = earlier repo research. Addresses are virtual addresses in the `hiby_player` ELF (base `0x400000`, text `0x41bce0`, rodata `0x92a400`). The binary is stripped; names below are my own labels.

## 1. Short conclusions

1. **Analog, digital and USB-host output bypass libasound for PCM**: they implement a tiny raw-ALSA PCM client (`0x714580` open, raw `/dev/snd/pcmC*D*p`, `SNDRV_PCM_IOCTL_*`). libasound `snd_pcm_*` is used only for the A2DP plugin (`0x70f3e0`), USB-DAC capture (`0x703860`), and BT-sink/uac paths. *observed, medium-high.*
2. **All mixer/control traffic is also raw `/dev/snd/controlC*` using `SNDRV_CTL_IOCTL_ELEM_LIST/INFO/READ/WRITE` ioctls**, not `snd_mixer_*` (there are no `snd_ctl_*`/`snd_mixer_*` imports). *observed, high.*
3. **Gain is only the volume table/offset** (`HDB`/`MDB`/`LDB`); stock UI exposes a boolean gain that selects `HDB` (high) or `MDB` (mid); `LDB` is parsed and selectable only through the internal name API, not the stock setting. `ot_devices_0.json` (ES9218/ES9219) and `_1.json` (CS43131) differ only in the HW volume tables; the SW table and DSD gain list are identical. *observed, high.*
4. **`LO_VOLUME_INDEX` = 88 is a fixed line-out attenuation index**, not a general maximum: when the active port is line-out (event mask == 1), volume is forced to HW table index 88 (= register 12, 6.0 dB attenuation) with `HDB`. *observed, medium-high.*
5. **`Output Sample Format` and `Volume Chip` are written by the player but do not exist in the stock v2.2 kernel strings**, whereas `Left/Right Playback Volume`, `Digital Filter`, `DOP_EN`, `Hardware Mute`, `isDSD`, `Output Port Switch` do. On stock kernel those two writes therefore appear to be legacy/no-ops. *observed (string search + code), medium-high.*
6. **DAC-family selection** renames either `ot_devices_1.json` or `ot_devices_0.json` to `/usr/resource/ot_devices.json` at startup based on the first character of the `dac_choice` sysfs file (`"1"` → CS43131, else ES9218/ES9219). *observed, high.*
7. **Port switch hazard is real in the user code too**: `0x713b40` only writes `Output Port Switch` via the control interface; it does not set volume itself. `0x708e60` calls `0x708b60` after the switch (which may reapply volume if the active device mask matches), but the kernel reloads the ES9219 init table to volume=0 (loudest). Static code cannot prove the reapply wins in every ordering; keep the verify-a rule: stop stream, switch, then set volume. *observed + inferred.*

## 2. ALSA control interface (raw ioctl client)

### 2.1 Enumeration / open (`0x707060`)

- `0x707060` opens `/dev/snd/controlC%u` (format at `0x9b8ea4`; per-device card number comes from `0x709f60(device_name)`).
- Sequence (observed): `open(path, O_RDWR)`, `ioctl(fd, 0xc0485510, list[0x48])` = `SNDRV_CTL_IOCTL_ELEM_LIST` (`_IOWR('U',0x10, struct snd_ctl_elem_list)`), `ioctl(fd, 0x41785501, &card_info)` = `SNDRV_CTL_IOCTL_CARD_INFO` (`_IOR('U',1,...)`), then another `ELEM_LIST` with the allocated ID array, then per-control `ioctl(fd, 0xc1105511, ...)` = `SNDRV_CTL_IOCTL_ELEM_INFO`.
- For switch/integer controls it allocates value buffers; values are read/written with `ioctl(fd, 0xc2c85512, ...)` = `ELEM_READ` and `ioctl(fd, 0xc2c85513, ...)` = `ELEM_WRITE`; an extra TLV ioctl `0xc008551a` = `SNDRV_CTL_IOCTL_TLV_READ` appears in `0x707728`. Struct size in the MIPS ioctl encoding is 0x2c8 for `snd_ctl_elem_value` and 0x110 for `snd_ctl_elem_info`.
- Control records are kept at stride `0x120` in the allocated list; record helpers:
  - `0x7072e0` count, `0x707300` get element by index, `0x707340` find by name (`strcmp` on name at element+0x18), `0x7073e0` name pointer, `0x707400` info/type, `0x707420` read value, `0x707560` value normalisation, `0x707600` write with count.
  - `0x7077a0` writes `snd_ctl_elem_value` by value count (used for 2-channel volumes); `0x707920` writes a percentage-like integer control (used by USB mixer `Volume`); `0x7079a0` multi-value write; `0x706f60` free.
- `0x707b00` = **set two controls by name**: opens control card, finds control `a0`, writes `a1`, finds control `a2`, writes `a3`, frees. Called for `Left Playback Volume`/`Right Playback Volume`.
- `0x70d9c0(name, value)` and `0x707c60(name, value)` = set one control on the **analog card** (card number obtained with `0x709f60("analog")` = analog-ops +0x84). `0x70d9c0` is used for `isDSD` and `Output Port Switch`; `0x707c60` for `Output Sample Format` and `DOP_EN`/other.
- `0x709f60(device_name)` resolves a name to the device object and returns ops+0x84 (card index): analog default 0, digital default 1, usb default 3, etc. *observed.*

### 2.2 Control names used by the player

| Control | Where written | Kernel control in stock v2.2? | Notes |
|---|---|---|---|
| `Left Playback Volume` (`0x9b9794`) | `0x70dc98` via `0x707b00` | yes | target is `0..255` register value (0 = loudest), not UI percent |
| `Right Playback Volume` (`0x9b97ac`) | `0x70dc98` via `0x707b00` | yes | same |
| `Output Port Switch` (`0x9baa5c`) | `0x713b40` -> `0x70d9c0` | yes (card control) | values 0..5 written; see §6 |
| `Digital Filter` (`0x936720`) | `0x46c94c` -> `0x70d9c0` | yes | player value 0..3; UI strings map 0/1/2/3 to 4 filter labels (0x9366a0..0x9366ec) |
| `DOP_EN` (`0x9b97c4`) | `0x70df64` -> `0x70d9c0(...,0)` | yes | observed player only writes 0 |
| `Hardware Mute` (`0x936894`) | generic setter `0x46cf00` via wrapper `0x46d000(value)` (string `0x46d014`); callers set 1 at `0x429e70`, `0x42c200` and 0 at `0x42becc`, `0x42d9ec`; uac worker also writes 1 directly at `0x7033a4` | yes, no-op per verify-a | kernel handler only logs; player does write it outside the volume function |
| `isDSD` (`0x9b9750`) | `0x70db00`/`0x70dd00` in volume path; also `0x70df40` | yes, no-op per verify-a | player sets 0 normally, 1 on DSD callback |
| `Output Sample Format` (`0x9b9700`) | `0x70d380`/`0x70d588`/`0x70d640` via `0x707c60` | **no string in vmlinux** | candidate legacy control; writes fail/ignored on stock 2.2 |
| `Volume Chip` (`0x9b9788`) | `0x70dbec`/`0x70dc04` via `0x7079a0` | **no string in vmlinux** | only used if `USE_VOLUME_CHIP` config bit (analog+0x94) is non-zero; stock JSON lacks the key → 0 |

String-presence check on `/private/tmp/.../audio/out/vmlinux.elf`: positions found for Left/Right Playback Volume, Digital Filter, DOP_EN, Hardware Mute, isDSD, Output Port Switch; not found for `Output Sample Format` and `Volume Chip`. *observed, high confidence for this kernel image; the latter two are inferred to be dead/legacy on stock 2.2.*

## 3. Configuration: file selection, schema, defaults

### 3.1 Family selection (`0x46e500`)

- Runs `system("find /sys/devices/platform -name dac_choice > /tmp/dac_choice.txt")` (`0x936c00`), reads the path from `/tmp/dac_choice.txt` (`0x936c44`), opens that file, reads up to 10 bytes and compares the first character to `"1"` (`0x9b506c`).
- If `"1"`: prints `json cfg choice cs43131\n` (`0x936c58`) and calls `rename("/usr/resource/ot_devices_1.json", "/usr/resource/ot_devices.json")` (`0x936c74` -> `0x936c94`, stub `0xa6f4d0` = `rename`).
- Else (including read/open errors): prints `json cfg choice es9218\n` (`0x936cb4`) and renames `_0.json` -> `.json` (`0x936ccc`).
- Boot consequence: after first run the chosen file is moved to `ot_devices.json`; `0x70b720` then always loads `/usr/resource/ot_devices.json` with `0x711bc0`. *observed (rename call and paths), high.*

### 3.2 Parser and resulting struct (`0x711bc0`)

- Reads the whole JSON file, parses with statically linked JSON helpers (`0x41bd90` parse, `0x41bd20` get object member, `0x41bd70` string value/dup, `0x41bdc0` array size). Allocates a **0x128c** byte config struct (`malloc` at `0x711c68`), then frees it after `0x70b720` copies/prepares runtime state (free wrapper called at `0x70bc58` -> `0x7127e0`).
- Top-level fields mapped (offsets observed from the store sequence at `0x711dd8`-`0x711ed0`):
  - `+0x00 VERSION` (int; absent → 0)
  - `+0x04 SET_HW_SW_VOL_BOTH`
  - `+0x08 CHANGE_PRIORITY`
  - `+0x0c OLD_LIBSMART_AUDIO`
  - `+0x10 DOP_MAX_VOLUME`
  - `+0x14 USB_OUT_MAX_VOLUME`
  - `+0x18 SPDIF_MAX_VOLUME`
  - `+0x1c SPDIF_MAX_192K`
  - `+0x20 USE_VOLUME_CHIP`
  - `+0x24 LO_VOLUME_INDEX`
  - `+0x28 A2DP_FIXED_GAIN`
  - `+0x2c ANALOG_PCM_HW_SAMPLE_MAX`
  - `+0x30 SW_VOLUME_FILTER`
  - `+0x34 ports_count`; `+0x38` ports[ ] stride 0x48: name[32], port[32], +0x40 Enable, +0x44 Priority
  - `+0x308 devices_count`; `+0x30c` devices[ ] stride 0x44: name[32], +0x20 DSDMode, +0x24 AnalogDsdD2p, +0x28 AnalogDsdDop, +0x2c AnalogDsdNative, +0x30 WriteDelay, +0x34 CloseDelay, +0x38 SampleRate bitmask, +0x3c SampleBit bitmask, +0x40 CardIndex
  - `+0x5b4 volumes_count`; `+0x5b8` volumes[ ] stride 0x668: name[32] at +0, +0x10 gain_count, gain entries at +0x14 with stride 0x208 (name at +0x14+0x208*i, count at +0x24+0x208*i, values[125 max] at +0x28+0x208*i); DSDGain at +0x62c, count +0x63c, values +0x640
  - `+0x1288 SW_MIX_GAIN_ENABLE` (default 1 if key absent; overwritten with JSON value)
- Missing keys default to zero (zeroed struct) except `SW_MIX_GAIN_ENABLE` (code writes 1 then overwrites). Parse failure logs and returns NULL; `0x70b720` handles NULL config (branch `0x70cb88`). *observed.*

### 3.3 Stock JSON contents (`ot_devices_0.json` / `_1.json`)

Both files contain only: `CHANGE_PRIORITY=0`, `LO_VOLUME_INDEX=88`, `SPDIF_MAX_192K=1`, `A2DP_FIXED_GAIN=1`, `SW_MIX_GAIN_ENABLE=0`, `DEVICES` (analog DSDMode=1 WriteDelay=30 CloseDelay=30; digital Write/Close=30; a2dp Write/Close=30 SampleRate="44100,48000,88200,96000,176400,192000"; usb WriteDelay/CloseDelay=2147483648), `PORTS` (usb prio7, a2dp6, balance5, headset2, spdif1, default→port spdif prio0), `VOLUMES` (HW, SW). The keys `VERSION`, `SET_HW_SW_VOL_BOTH`, `OLD_LIBSMART_AUDIO`, `DOP_MAX_VOLUME`, `USB_OUT_MAX_VOLUME`, `SPDIF_MAX_VOLUME`, `USE_VOLUME_CHIP`, `ANALOG_PCM_HW_SAMPLE_MAX`, `SW_VOLUME_FILTER` are **absent** and therefore 0. *observed.*

### 3.4 Runtime application of config (`0x70b720` onward)

- Emits `analog`, `digital`, `a2dp`, `usb`, `sa_adb` and `radio` device ops (inits at `0x70e480`, `0x70eee0`, `0x70f880`, `0x710c60`, `0x7119c0`, `0x7060a0`), each with its own ops block in `.bss` around `0x11cfae4..0x11cfe..`.
- Copies generic device fields into matched ops: `WriteDelay` -> ops+0x24, `SampleRate` mask -> ops+0x30, `SampleBit` mask -> ops+0x34.
- Specific assignments (observed):
  - `ANALOG_PCM_HW_SAMPLE_MAX` -> analog+0xb8; `USE_VOLUME_CHIP` -> analog+0x94; `A2DP_FIXED_GAIN` -> a2dp+0xf0; `CardIndex` -> analog+0x84 (0 if negative) / digital+0x84 (default 1 if <0) / usb+0xac (default 3); `SPDIF_MAX_192K` nonzero trims digital rate mask ops+0x30 from `0xff7` to `0xf7` (removes >192k rates); `DOP_MAX_VOLUME` -> usb+0x98; `USB_OUT_MAX_VOLUME` -> usb+0x9c; `SPDIF_MAX_VOLUME` -> digital+0x9c as `(val==0)`.
  - analog+0x88 = DSDMode; calls `0x704080(DSDMode)` which logs `usb dac set native dsd:%d` and writes `on` (`0x936010`) / `off` (`0x93602c`) to `/sys/class/android_usb/f_uac_sa/dsd_native_enable` (`0x936010` length2 for on, `0x93602c` length3 off).
  - analog+0x98/+0x9c/+0xa0 from parsed `AnalogDsdD2p`/`AnalogDsdDop`/`AnalogDsdNative` (values mapped through a 3-entry table), leaving defaults 2 if absent; analog+0x98..+0xa4 initialize to 2.
  - `LO_VOLUME_INDEX` -> G+0x38 if `0 < val < G+0x37` else `G+0x37-1`; `SW_VOLUME_FILTER` -> G+0x61c; `SW_MIX_GAIN_ENABLE` -> G+0x860; `SET_HW_SW_VOL_BOTH` -> G+4.
  - G (runtime ot state) base = `0xad8f40` (`0xae0000-0x70c0`); active-source bitmask at `0x11cfe70`; per-port table at `0xad97a8` (9 entries stride 0x14); switch-name table at `0xad97a8`/`0xad986c` details below. *observed.*

## 4. Gain / volume tables

All tables are parsed from `VOLUMES[0]` = HW and `VOLUMES[1]` = SW. HW gains are parsed in JSON order HDB, MDB, LDB into `config+0x5b8+0x668*0+0x14+0x208*i`; runtime copy reverses mapping by name into G:
- `LDB` -> G+0x3c (selector 0)
- `MDB` -> G+0x230 (selector 1)
- `HDB` -> G+0x424 (selector 2)
- HW count (101) stored in byte at G+0x37.
- SW table (only `HDB` exists in stock JSON) -> G+0x620, count 101 at G+0x618; `SW_VOLUME_FILTER` at G+0x61c.
- DSDGain -> G+0x818, count at G+0x814.
*observed in the config copy loops 0x70ba14-0x70c8a0; exact base constants checked.*

### 4.1 Differences between `_0` (ES9218/ES9219) and `_1` (CS43131)

| Item | `ot_devices_0.json` (ES) | `ot_devices_1.json` (CS) |
|---|---|---|
| HW `HDB` | 101 values; `v[0]=255`, `v[1]=176`, `v[2]=166`, … `v[88]=12`, `v[100]=0`; max step 79 | `v[0]=255`, `v[1]=242`, `v[2]=230`, … `v[88]=12`, `v[100]=0`; max step 13 |
| HW `MDB` | for index 1..100 = `HDB+12` (register steps; 6 dB at 0.5 dB/step); index 0 = 255 | index 1..100 = `HDB+12`; index 0 = 255 |
| HW `LDB` | index 1..100 = `MDB+12` = `HDB+24`; index 0=255 | index 1..100 = `HDB+12`; index 0=255; **LDB == MDB** |
| SW `HDB` | 101 values, `-1500,-1200,-600,-510,-470,...,-3,0` | identical |
| DSDGain | `[0,-2,-4,-6,-8,-10,-12]` | identical |

Interpretation (inferred, medium-high): HW values are the register attenuation target written to DAC regs 0x0f/0x10 (0 = 0 dB/loudest, 255 = muted/max attenuation; 0.5 dB/step from Rockbox ES9218 definitions), so MDB is −6 dB and LDB −12 dB relative to HDB. At UI index 88 and HDB, both files give register 12 → 6.0 dB attenuation; this is the stock `LO_VOLUME_INDEX`/line-out setting. SW values are 0.1 dB units: `pow(10, value/200)` gives the linear gain (`-1500 → -150 dB`, `-1200 → -120 dB`, `-600 → -60 dB`, `-3 → -0.3 dB`, `0 → 0 dB`). *observed tables; dB conversion inferred from the `pow(10, val/200)` code and matches numeric values.*

### 4.2 Gain selector (`0x70afa0`, UI wrapper `0x469cc0`)

- `0x70afa0(const char *name)` sets G+0xc:
  - `"LDB"` → 0 (`0x9b92dc`)
  - `"MDB"` → 1 (`0x935d54`)
  - `"HDB"` (or any other) → 2 (`0x935d58`)
  - If changed, jumps to `0x708b60(G+0x2c)` to reapply.
- `0x469cc0(arg)`: if `arg != 0` calls `0x70afa0("HDB")`, else `0x70afa0("MDB")`; also records the boolean at `0xb924f0`. Stock UI therefore has high (`HDB`) vs mid (`MDB`), never selects `LDB` through this path. *observed, high.*

## 5. Volume / balance / DSD-gain algorithms

### 5.1 Runtime G fields and setters

| G offset | Meaning | Setter / evidence |
|---|---|---|
| +0x2c | active volume index (0..100) | `0x70a860` (set volume), `0x708b60` internals, volume/set functions |
| +0x30 | requested/pending volume | `0x70a860` stores `a0` before applying |
| +0x34 | update guard (non-zero blocks `0x70a860`) | read/checked at `0x70a860`; writer not conclusively traced |
| +0x35 | signed balance offset (byte) | `0x70aee0`; UI wrapper `0x469ca0` (sign-extends) |
| +0x36 | DSD gain index (0..count-1=6) | `0x70af00` “dsd vol:%d” (`0x9b92d0`), validates against G+0x814 |
| +0x37 | HW table count (101) | config copy (`0x70c7f8`) |
| +0x38 | line-out fixed index (`LO_VOLUME_INDEX`, 88) or count-1 | `0x70bc30`/`0x70c74c` |
| +0x0c | gain selector (0=LDB,1=MDB,2=HDB) | `0x70afa0` |
| +0x04 | SET_HW_SW_VOL_BOTH | config |
| +0x28 | HW tables present flag (set 1 in HW volume import) | `0x70c348` |
| +0x618/61c/620 | SW count / SW_VOLUME_FILTER / SW HDB values | config |
| +0x814/818 | DSDGain count / values | config |
| +0x860 | SW_MIX_GAIN_ENABLE | config |
| +0x864 | misc current state/pointer | `0x70d240` |

### 5.2 Hardware volume path (`0x70daa0`, analog ops+0x40)

Inputs: `a0` = analog device ops, `a1` = G. Observed flow (numeric disassembly `0x70daa0-0x70def0`):

1. Reads G+0xc (gain selector), G+0x35 (balance), G+0x36 (DSD index), G+0x2c (volume index), device+0x10 (sample size), device+0x88 (DSD mode), device+0x8c (offset), device+0x90/0x94, and `0x70b140()` (active source bitmask).
2. **Always writes `isDSD = 0`** via `0x70d9c0("isDSD",0)` first.
3. If active bitmask == 1 (line-out), device+0x8c == 0, and G+0x38 != 0: overrides volume index to G+0x38 and gain selector to 2 (`HDB`). If line-out and index invalid/0, falls into the table-index-zero special case (`0x70dc6c`, both channels = table[0], typically 255 = mute).
4. Balance split of the base index `s2` into two indices:
   - balance > 0: other index = clamp(`s2 + balance`, 0..100), base stays `s2`.
   - balance <= 0: other index = clamp(`s2 - balance`, 0..100) (= `s2 + |balance|`), base stays `s2`.
   - So one channel stays at the requested index, the other is shifted; in both signs the shifted index moves toward max attenuation (quieter) for HW table (higher register value).
5. Table lookup (PCM): `offset = 0x3c + 4*index + 500*gain_selector` bytes from G; reads two 32-bit register targets (one per channel). For DSD (`sample_size == 1`), writes `isDSD=1` and does the same lookup, then if device+0x88 (DSDMode) != 0 adds `G+0x818[G+0x36]` (DSDGain, negative values) to both register targets, logging `dsdl/dsdr gain %d, set to 0` if a sum goes below 0 and clamping to 0. *observed.*
6. Optional offset device+0x90 (if non-zero): added to both targets and clamped 0..255. In stock analog init this field and +0x8c are 0; +0x94 is `USE_VOLUME_CHIP` (0 in stock JSON).
7. If device+0x94 != 0 → open control card and write 2 values to control `Volume Chip` via `0x7079a0`; else call `0x707b00("Left Playback Volume", left, "Right Playback Volume", right)`.
8. Sets G+0x10 = 1 (volume update flag).

*Confidence: high for addresses/arithmetic; medium-high for channel mapping (Left/Right assignment is inferred from table ordering/balance sign; the exact L/R pairing is not named in the ABI).*

### 5.3 Software volume path (`0x708580` + `0x709860`)

- Used when active device is not the analog HW-volume path or when `SET_HW_SW_VOL_BOTH`; `0x708b60` dispatches:
  - If active bitmask has bit 0x10 and global `0x11cfe04` != 0 → call ops+0x40 and return.
  - Else if active bitmask & `0x87` and G+0x28 != 0 → call analog HW volume callback (`0x70daa0`); if G+4 (`SET_HW_SW_VOL_BOTH`) != 0 also call `0x708580`. Return.
  - If active bitmask has bit 0x08 (a2dp) and a2dp+0xf0 (`A2DP_FIXED_GAIN`) != 0 → force balance=0, gain selector=2 (HDB).
  - Otherwise call `0x708580(volume, gain_selector, balance)`; `SW_VOLUME_FILTER` path in `0x708b60` also uses it. *observed at 0x708b60-0x708e1c.*
- `0x708580(a0=volume index, a1=gain selector, a2=balance)`:
  - If volume == 0: sets all four 32-bit coefficient words at G+0x18..0x27 to zero and returns (true mute).
  - SW count = G+0x618 (101); index for channel A = volume, index for channel B = `volume ± 3*balance` depending on sign, clamped to `0..count-1`.
  - Gain offset selected by gain selector from `[-120, -60, 0]` (0.1 dB units: LDB −12 dB, MDB −6 dB, HDB 0 dB). If G+0x860 (`SW_MIX_GAIN_ENABLE`) != 0, offset is forced to 0.
  - Reads SW HDB values at G+0x620 + 4*index, adds offset, computes `pow(10, value/200)`, multiplies by `2^31` (double at `0x966cc8`), converts with `__fixdfdi` to two signed 64-bit Q31 coefficients, stores at G+0x18/0x1c and G+0x20/0x24. *observed.*
- `0x709860(format_sample_size, src, byte_len)` is called before device write (`0x70ac04`/`0x70ac2c`):
  - If G+0x2c == 0 → zeroes output buffer (`memset` of global staging buffer `0x11c7ae4`) and returns.
  - Else for each sample (alternating even/odd index; even uses G+0x18/1c, odd uses G+0x20/24) does signed 32×32→64 multiply by Q31 coefficient and takes the high part (`>>31` equivalent via `mflo/mfhi`/`sll/srl/or`), writes converted samples into global staging buffer `0x11c7ae4` for 16-bit (2 B), 24-bit (3 B), and 32-bit (4 B) sample sizes. *observed.*
- The sample-size argument is the stream sample size: 0x10 (16 bit), 0x18 (24 bit), 0x20 (32 bit). *observed.*
- Note: this SW volume is not merely a gain feed; it always stages/copies samples before `ops+0x44` write. *observed.*

### 5.4 Analog fixed-point volume ramp/pop guard (`0x709dc0`)

- `0x709dc0(a0)` (called from `0x46ebdc`): if `a0 <= 256` sets analog+0xbc = a0 and analog+0xc0 = `1.0 - a0/65536`; if `a0 > 256` sets +0xbc=0 and +0xc0=1.0. (float constants at `0x92b04c`=1.0, `0x9b9650`=1/65536). In analog write `0x70d700`, if analog+0xbc != 0, it multiplies negative 32-bit sample words by +0xc0. *observed; likely a crude fade/attenuation ramp to suppress commands; purpose inferred.*

### 5.5 Other player entry points (UI/settings wrappers)

- `0x469d20(volume)` stores byte at `0xb924f4` and calls `0x70a860(a0 & 0xff)` (set volume). Called from settings/UI update handlers (e.g. `0x42300c`, `0x423574`, `0x423610`, `0x42b8e0`, `0x442eec`, etc.). *observed.*
- `0x469ca0(balance_byte)` sign-extends and calls `0x70aee0` (sets G+0x35, reapplies). *observed; interpretation as balance medium-high.*
- `0x469cc0(gain_bool)` -> `0x70afa0(HDB/MDB)` (see §4.2).
- `0x469d60(value)` calls `0x70aec0`: if active bitmask & 8 (a2dp) writes a byte into a2dp ops+0x105; otherwise no-op. *observed; exact UI meaning unknown.*
- `0x46c8c0` = set Digital Filter: checks 0..3, updates global `0xb96850` and writes control `Digital Filter` via `0x70d9c0`; UI label array `0x9366a0..0x9366ec` = "Fast filter Low latency", "Fast filter Phase compensated", "Low filter Low latency", "Low filter Phase compensated". *observed.*
- `0x469c40` maps current source mask via a 64-byte table at `0x937404` to an output-source id (table entries: 1→1, 2→0, 3→3, 4→2, 8→5, 16→4, 64→6; default 3); called from UI/settings to display current port. *observed; output-id naming inferred.*

## 6. Port/jack detection and output switching

### 6.1 Jack/switch inputs

- `0x701640` reads `/sys/class/switch/%s/state` (`0x9b7dc8`) for 5 names in table `0xad8ecc`: `headset` (`0x92e7a4`), `lineout` (`0x92e7b4`), `balance` (`0x92e6b0`), `spdif` (`0x9b7e08`), `i2s` (`0x9b7e10`).
- `0x701500` parses uevents (`SWITCH_NAME=` `0x9b7da8`, `SWITCH_STATE=` `0x9b7db8`) and updates the same table; `0x7016c0(name)` returns the cached switch state (`-1` if unknown name).
- `0x701780+` handles switch/MMC/USB/etc uevents in general. *observed.*

### 6.2 Periodic port detect (`0x713a00`)

- Called from the ot_device event loop (`0x7092b0`) and loops the 5-entry port table `0xad986c` twice (once for removals state 0, once for insertions state 1):
  - entries {name, "Output Port Switch" (`0x9baa5c`), stored state (+8), switch-value (+0xc)}:
    - `spdif` → value 0
    - `headset` → value 2
    - `lineout` → value 1
    - `balance` → value 3
    - `i2s` → value 4
  - For each entry, queries `0x7016c0(name)` and compares with stored state; on change logs `output_port_detect` (`0x9ba9f8`) + `%s change:%d\n` (`0x9baa0c`), calls `0x70b340(name, state)` and `0x475a00(port_enum, state)`; uses `0x70b160` (`CHANGE_PRIORITY` global `0xad9860`) in removal handling and `0x70b180(name)` current-port test. *observed; exact policy branch in the change_priority==0 case is intricate and left partly inferred.*
- Port event-mask table used by routing (`0xad97a8`, 9 entries stride 0x14, fields {name, mask, state, enable, priority}):
  - `sa_adb` 0x40, `a2dp` 0x08, `headset` 0x02, `lineout` 0x01, `balance` 0x04, `i2s` 0x80, `spdif` 0x20, `usb` 0x10, `default` (entry 8, initial state 1); priorities in file are 8..0 in the same order.
  - These masks match device ops +0x28 masks: analog `0x87` (lineout|headset|balance|i2s), digital `0x20` (spdif), a2dp `0x08`, usb `0x10`, sa_adb `0x40`.
  - Caution: `0x70b180` contains hard-coded special comparisons for `"headset"` against mask 1 and `"lineout"` against mask 0x20, which do not match the names/masks in the table (observed code quirk / possible legacy bug). *observed; not fully resolved.*
- `0x708780(name)` searches the table and returns the mask (+4); `0x708940(name,value,flag)` updates state (+8), logs, bumps global priority counter (`0xae-0x679c`), sets global event bit 2 (`0x11d-0x174`), `sem_post(0x11d-0x170)`. `0x708840` is a related state/priority update helper. *observed.*

### 6.3 Selecting and switching an output port

- `0x708e60(device_ops, new_mask)`:
  - scans table to log selected port name (`0x708e60-0x708eb4`);
  - calls `ops->+0x50(device_ops, new_mask)`. For analog and digital this is `0x713b40`.
  - then re-reads G and, unless suppressed, calls `0x708b60(G+0x2c)` to reapply volume/gain. *observed.*

- `0x713b40(dev, input_flag)` maps internal flag to kernel `Output Port Switch` value and calls `0x70d9c0("Output Port Switch", value)`:
  - `1` → logs `ot_device_analog_switch_port lineout` (`0x9baa78`) → write **1**
  - `2` → logs `... headset` (`0x9baaa0`) → write **2**
  - `4` → logs `... balance` (`0x9baac8`) → write **3**
  - `0x20` → logs `%s spdif` (`0x9baa50`) → write **0**
  - `0x80` → logs `%s i2s` (`0x9baa70`) → write **4**
  - anything else (including 0, 3) → logs `%s none` (`0x9baaf0`) → write **5**
  - first logs `ot_device_analog_switch_port:%x` (`0x9baa2c`) with the input value. *observed.*
  - Kernel mapping from audio/verify-a: 0 S/PDIF, 1 line out, 2 3.5 mm headset, 3 2.5 mm balanced, 4–6 off (5 also forces supplies off). A port change drops DAC power, waits ≥30 ms and re-inits; ES9219 table writes volumes=0 (loudest). *documented kernel findings; user-side mapping observed.*
- `0x70b500/0x70b540`/`0x70b600` etc. maintain logging/current port state; `0x70b180(name)` decides whether named port is the current active source; `0x70b340(name,state)` updates switch state via `0x708940`. *observed.*

## 7. PCM output paths

### 7.1 Custom raw-ALSA PCM engine (`0x714580` + helpers)

Used by analog (`0x70d2e0`), digital (`0x70e5e0`), and USB-host output (`0x70fcc0`) paths. It links no libasound calls for these paths; it constructs ALSA structs manually.

- **Open/config (`0x714580`)**:
  - `sprintf(path, "/dev/snd/pcmC%uD%u%c", card, device, stream_char)` (`0x9bab64`); `stream_char = 'p'` unless arg a2 bit `0x1000` is set (`'c'` capture) — confirmed `0x7145c4-0x714648`.
  - `open64(path, O_RDWR)` (`0xa6edc0`).
  - `ioctl(fd, 0x41204101, &pcm_info)` = `SNDRV_PCM_IOCTL_INFO` (struct 0x120) at `0x714654`.
  - allocates a 0x25c-byte `snd_pcm_hw_params` (via `calloc` + init `0x713e60`), fills masks/intervals directly, and calls `ioctl(fd, 0xc25c4111, &hw_params)` = `SNDRV_PCM_IOCTL_HW_PARAMS` (`0x7147e4`).
  - reads back params (channels/rate/frame bytes) via helper fields; calls `ioctl(fd, 0xc0684113, &sw_params)` = `SNDRV_PCM_IOCTL_SW_PARAMS` (`0x714a54`) and optionally `ioctl(fd, 0x80044103, ...)` = `SNDRV_PCM_IOCTL_TTSTAMP` (`0x714b70`).
  - supports mmap (`mmap` at `0x714c5c`/`0x714b?`, `sysconf(_SC_PAGESIZE)` at `0x714c30`) or RW ioctl path; `0x714de0` writes frames with `ioctl(fd, 0x800c4150, &snd_xferi)` = `SNDRV_PCM_IOCTL_WRITEI_FRAMES`.
  - `0x714d40` = prepare (`ioctl 0x20004140`, `SNDRV_PCM_IOCTL_PREPARE`), `0x714100` = pause (`0x80044145`), `0x714180` = resume (`0x20004147`), `0x714080` = XRUN/recover (`0x20004148`, error text reuses "cannot pause" `0x9bab44`), `0x715240` = close (unmap, ioctl/close, free), `0x7144e0`/`0x714520` free helpers.
  - `0x7154c0` = “verify_fixed_output”: builds hw_params, calls `ioctl(fd, 0xc25c4110, &hw_params)` = `SNDRV_PCM_IOCTL_HW_REFINE`, checks requested fields via `0x715380` against returned masks, frees; called from open paths (e.g. `0x70d4e8`, `0x70e7bc`).
- **Format codes**: caller config has `cfg+0x10` internal code (0..7). Open maps:
  - code 0 → format bit 2 → `SNDRV_PCM_FORMAT_S16_LE` (2)
  - code 1 → format enum 10 = `S32_LE`
  - code 2 → 0 = `S8`
  - code 3 → 6 = `S24_LE` (4-byte container)
  - code 4 → 32 = `S24_3LE`
  - code 5 → 49 (HiBy extension/not in stock 3.10 header)
  - code 6 → 31 = `SPECIAL`
  - code 7 → 53 (HiBy custom DSD format; matches audio/verify-a format 53)
  - Bit-width table at `0x9bae80` indexed by code: `[16,32,32,32,24,16,32,16]` bits; `>>3` gives bytes/sample for buffer math (`0x713fe0`/`0x714040`). *observed in table 0x9bae64/0x9bae80 and code 0x7146b0-0x714700.*
- **Analog open (`0x70d2e0`, ops+0x38)**:
  - Stream request object fields: +4 format, +8 rate, +0xc channels, +0x10 sample size; reads log `"%s, format:0x%x, rate:%d, channel:%d, sample size:%d  dsd_mode:%d\n"` (`0x9b9654`/`0x9b99a4`).
  - Branches on sample size:
    - `0x10` → format code 0 (S16_LE), writes `Output Sample Format=0` via `0x707c60`.
    - `0x20` → format code 3 (S24_LE, 4-byte slots), writes `Output Sample Format=0`.
    - `1` (DSD) → DSD path:
      - if `device+0xa4 != 1`: format code 7 (format 53 native DSD), rate = `(rate + 31) >> 5` (DSD clock / 32, e.g. 2.8224 MHz → 88200), sets `Output Sample Format=2`.
      - if `device+0xa4 == 1`: format code 3 (S24_LE), rate = `((rate+31)>>5) * 2` (DoP-like 24-bit PCM at 2×), sample size 0x18 (24), sets `Output Sample Format=1`? (code at `0x70d5f4-0x70d644`; value `a1=1` in `0x70d644` delay slot—observed control value 1).
      - both write control `isDSD` via volume path later; `0x70df40` (ops+0x3c) manages DOP/D2P/native state and sets `DOP_EN=0` at entry.
    - other (e.g. 0x18) falls through with format code left at its previous/zero value and logs `Output Sample Format=0`; stock pipeline appears to use 16/32/DSD (open question).
  - Rate-dependent period value `s6` written to cfg+8: observed table: 8k/11.025k → 0x400; 16k/22.05k → 0x800; 32k/44.1k/48k → 0x1000; 88.2k/96k → 0x2000; 176.4k/192k/352.8k/384k → 0x8000; 705.6k/768k → likely 0x10000 (path `0x70d6d8`); >384k/µ? checks rate against a table for fixed mode. Channels = stream channels, fixed frame bytes 4 in cfg+0xc. *observed; role of s6 as period-size hint medium confidence.*
  - Open failure path logs `ot_tiny_alsa` and calls `0x714d20`/`0x713fc0`; success stores pcm handle at device+0x7c, initializes fields; close `0x70d2a0` calls `0x70d180` cleanup and `0x715240(dev+0x7c)`.
  - Write `0x70d700`: handles DSD/DoP/PCM special layouts:
    - if device+0xb4 (maybe DSD mode flag) logs `pcm_tiny_alsa_write`;
    - for normal path calls `0x715680` (shift/convert 32-bit to 24-bit? observed `sra 8` on words) or `0x7156c0` (byte swap/nibble conversion table) depending on format/DSD;
    - DSD branch builds DoP markers / packs 24-bit or 32-bit DSD data and calls `0x714de0` writei frames; `0x70d988` fallback etc.
  - Stop/xrun `0x70d260` calls `0x714080(dev+0x7c)`. *observed.*
- **Digital open (`0x70e5e0`, ops+0x38)**:
  - Same custom PCM flow; initializes ops+0x30 rate mask (`0xff7`, or `0xf7` if `SPDIF_MAX_192K`), card index default1. Logs `ot_digital_alsa`/`ot_digital`. Handles format/sample sizes similarly; writes via `0x70ece0` using same `0x714de0`; volume uses SW path because digital ops+0x40 is NULL. *observed.*
- **USB-host output (`ot_usb_alsa`, ops at `0x11cfd54`, init `0x710c60`, open `0x70fcc0`)**:
  - Same custom PCM engine (open called via `0x714580` at `0x70fdf4`), with card index default 3 stored at ops+0xac, device index at ops+0xa8.
  - Uses `/sys/bus/usb/devices/1-1/idVendor` (`0x9ba004`) and `idProduct` (`0x9ba028`) read in `0x710880`; special-cases vendor/product `0x0d8c`/`0x0319` with log `product is TEMPO eda3, do quirk` (`0x9ba04c`); waits for `/dev/snd/pcmC%dD%dp` (`0x9ba070`), opens `/dev/snd/controlC%d` (`0x9ba098`), enumerates controls, finds a control named `Volume` (`0x9b9e2c`) and stores its index.
  - Supports PCM + DSD/D2P/DoP/native selection; strings `usb format dop 24`, `usb format dop 32`, `usb format is dsd native`, `ot_usb.c sample_rate >384000 not support`, `d2p en`/`dop en`/`native en`; rejects >384000 and special path for `./usr/resource/dac_out_more_than_384k_fail` (`0x9b9ec8`).
  - Volume callback `0x70fa20` writes percentage into the external mixer control `Volume` (not the internal Left/Right playback controls), logs `usb vol percent:%d -> %d` (`0x9b9e34`), and `dsd set to max volume` (`0x9b9e14`) on DSD/max path. `0x707920` maps UI value 0..100 to percentage. *observed; exact DSD max mapping partly inferred.*

### 7.2 A2DP (Bluetooth) PCM via libasound plugin

- Device name `a2dp` (ops+0=`0x9b8e60`); ops init `0x70f880`; open `0x70f3e0`, write `0x70efc0`, close `0x70f200`, port switch `0x713d20`.
- Global ALSA PCM name buffer at `0x11cf64` (toward `0x11d0000-0x9c`) is set by `0x70f820(const char *name)` (strcpy + log `alsa_name = %s\n` at `0x9b9da0`). `0x70f820` is called from `0x46a740` in the asound.conf/bluetooth setup function: it reads `/etc/asound.conf` (`0x935f48`), generates `pcm.<name> { type bluetooth bdaddr <mac> profile a2dp }` and transforms `:` to `_` in the card/device name (`0x46a6d8-0x46a740`; template `0x935f68`). So A2DP output is an ALSA **bluetooth plugin** PCM (libasound module in rootfs `usr/lib/alsa-lib/libasound_module_pcm_bluetooth.so`). *observed path/strings, plugin behavior standard ALSA inferred.*
- `0x70f3e0`:
  - copies ALSA name (`strcpy` `0xa6fbb0` from `0x11cf64` into device+0x5c), logs `pcm_alsa_plugin_init`; `snd_pcm_open(&handle, dev+0x5c, SND_PCM_STREAM_PLAYBACK (0), 0)`.
  - checks if device+0x30 rate mask == 0 then requires rate 44100; requires sample size field device+0x10 == 0x20 (32-bit); logs `ot_a2dp, format...`; formats via `snd_pcm_hw_params_any`, `set_access(3=RW_INTERLEAVED)`, `set_format(2=S16_LE)`, `set_channels(2)`, `set_rate_near(rate)`, `set_period_size_near(period=s3=0x20)`, `snd_pcm_hw_params`, `get_period_size`, `get_period_time`; allocates `4*period_size` bytes; stores per-stream fields. It does not set buffer_time; this 32-frame period is startlingly small (observed code; why a2dp works / whether plugin expands it is an open question).
  - wait: the same `s3=0x20` is the sample-size check value, and also used as initial period_size argument — verify exact variable: `lw s3,0x10(a0)`; `bne s3,0x20,error`; `sw s3,0xac(fp)`; yes both. *observed, open question.*
  - write callback `0x70efc0` writes via `snd_pcm_writei` (`0x70f06c`), handles `-EPIPE`/`-ESTRPIPE` (`-0x20`/`-0x51`) by `snd_pcm_prepare` and retry; polls `snd_pcm_wait` in a loop with buffer/timeout fields; `0x70f280` recovers/prepare?; `0x70f200` close calls `snd_pcm_drain`/`snd_pcm_close`.
  - `0x70fa20`/USB? Wait `0x70fa20` is USB volume, not a2dp. A2DP volume: `0x708b60` forces HDB/no balance if `A2DP_FIXED_GAIN=1` and applies SW volume (`0x708580`), and `0x70a860` may forward volume to a2dp helper `0x70f900` if a2dp+0x105 set (not fully traced). *observed.*

### 7.3 USB DAC mode (`uac` module, `/dev/uac_sa`)

- This is a separate service in `hiby_player` (not an `ot_devices` output): `usb_dac_init` at `0x704140`, `usb_dac_done` at `0x7043c0`; called from system USB-state handler at `0x46a3a4`/`0x46a3ac`.
- `usb_dac_init` (observed):
  - waits for `/dev/uac_sa` (`0x9b86d8`) to appear (`access` loop), opens it `O_RDWR`, stores fd at `0x11c3d58`.
  - calls `pthread_create` for two workers: `0x703020` (`usb audio` thread; logs at `0x9b82b4`) and `0x703b80` (capture-to-uac thread). `pthread_attr` setup at `0x704234`/`0x7042fc`.
  - uses `/sys/class/android_usb/f_uac_sa/dsd_native_enable` (`0x9b8684`) via `0x704080`; writes `on`/`off` strings (`0x936010`/`0x93602c`) when DSD native mode is toggled.
- Worker `0x703020` (main USB-DAC playback side): queries `/dev/uac_sa` with ioctls, logs `usb dac format:%d, rate:%d, bits:%d` (`0x9b82f4`), sets native DSD sysfs, handles `DoP Data`, `audio_pp_open`, `ot_stream_open`, routes to `0x70a380`/`0x70ad20` (ot_device stream open/write) via helper around `0x7045c0`; error strings `uac out err`, `uac out prepare ok`, `audio_pp_open fail/success`, `ot_stream_open fail/success`, `SA_TYPE_CHANGE_PATH`. *observed code; direction inferred from `/dev/uac_sa` gadget semantics.*
- Worker `0x703b80`: opens ALSA `hw:0,0` (`0x9b841c`) with libasound in **capture** mode (`snd_pcm_open(..., stream=1, 0)`), configures S16_LE, 2 channels, rate 16000 (0x3e80) with `snd_pcm_hw_params_*`; reads frames via `snd_pcm_readi` and writes them to `/dev/uac_sa`; strings `dmic open failed` (`0x9b8424`), `resampler init failed` (`0x9b8628`), `uac write error` (`0x9b8640`), `dmic_read error` (`0x9b8654`). *observed.*
- `0x704080` sets global DSD mode and writes `on`/`off` to `dsd_native_enable`. *observed.*

## 8. Mute, DSD, and other flags

- **Hardware mute / auto mute**: kernel path mutes on stream stop and unmutes on start/resume (verify-a/audio). The player’s analog volume callback does not write a mute control, but it does have a generic control setter `0x46cf00(name,value)` that opens the analog control card, looks up the named control with `0x707340` and writes one value with `0x7077a0`; wrapper `0x46d000(value)` passes `"Hardware Mute"` (`0x936894`). Call sites set it to 1 at `0x429e70` and `0x42c200`, and to 0 at `0x42becc` and `0x42d9ec` (system/UI transition paths). The `/dev/uac_sa` worker `0x703020` also writes `Hardware Mute=1` on the analog card directly at `0x7033a4`. In stock v2.2 the kernel `Hardware Mute` control only logs (verify-a), so these writes do not mute the ES9219. Player’s `isDSD` writes are likewise no-ops in the stock kernel.
- **Volume=0**: HW table index 0 = 255 (max attenuation, effectively mute-ish); SW path volume=0 clears the staging buffer. For line-out with LO_VOLUME_INDEX=88, volume is fixed at index 88 regardless of UI value (unless `analog+0x8c` offset is non-zero, always 0 in stock).
- **DSD**:
  - Analog open chooses native format 53 at `dsd_clock/32` or DoP-like S24_LE at `2*(dsd_clock/32)` depending on `device+0xa4`; sets `Output Sample Format` (legacy) and `isDSD` controls.
  - HW volume adds `DSDGain[G+0x36]` to both register attenuation targets when analog+0x88 (`DSDMode`) != 0, clamping below 0 to 0 with log `dsdl/dsdr gain %d, set to 0`; `DSDGain` index 0..6 selected via `0x70af00`.
  - `DOP_EN` kernel control is written 0 in `0x70df40`; the player seems to implement DoP in software with 24-bit PCM frames rather than enabling kernel DoP. *observed; inferred for intent.*
  - Player sets USB gadget native DSD sysfs via `0x704080` when `DSDMode` config is active (analog device entry has `DSDMode:1` in stock JSON).
- **USB host quirk**: external USB DAC detection special-cases `0x0d8c:0x0319` and checks rate ≤384 kHz; uses external `Volume` mixer control rather than the internal DAC volume registers.
- **Missing controls**: writes to `Output Sample Format`/`Volume Chip` via `0x707c60`/`0x7079a0` likely fail silently on stock kernel; `SET_HW_SW_VOL_BOTH` and `SW_VOLUME_FILTER`/`USE_VOLUME_CHIP` are absent/0 in stock JSON, so their paths are dormant.

## 9. Confidence and open questions

High confidence:
- No `snd_ctl_*`/`snd_mixer_*` imports; fast-path ALSA control and PCM for analog/digital/usb are raw ioctl implementations (`0x707060`, `0x714580`). All addresses and ioctl constants above were read from code/data.
- Family-specific JSON selection by `dac_choice` (`"1"` → `_1.json`, else `_0.json`), then `rename` to `ot_devices.json`.
- Table layouts/counts/values and differences between `_0.json` and `_1.json`; `LO_VOLUME_INDEX=88` fixed line-out index behavior; HDB/MDB/LDB mapping and `0x469cc0` stock gain toggle.
- Output Port Switch mapping from player flags to values 0..5 and direct control write; `Output Sample Format`/`Volume Chip` absent from stock kernel strings.
- SW volume `pow(10, val/200)` Q31 coefficient generation and per-sample multiplication/staging.

Medium confidence / inferred:
- Exact Left/Right channel assignment for balance split (code reads/writes Left/Right controls; channel parity inferred from sample loop order).
- Role of `snd_xferi`/period value `s6` as period frames vs bytes; exact ALSA hw_params interval fields constructed by `0x715380`/`0x7154c0` (call sites and raw structures observed, but not every struct offset mapped).
- `device+0xa4` semantics as runtime DSD sub-mode (updated by `0x70df40`; only compare with value 1 is observed).
- `0x70a740`/`0x708b60` `CHANGE_PRIORITY`/auto-switch priority selection policy; `0x70b180` headset/lineout special-case mask mismatch.
- Whether 0x708e60's post-switch `0x708b60` reliably restores ES9219 volume after kernel table reload under every caller/order; verify-a's kernel warning remains the safe operational rule.
- A2DP 32-frame period value (observed but surprising; may be a code quirk or intentionally passed to plugin).

Open questions to test statically/on hardware (only claude/device lane):
- Does `snd_pcm_hw_params_set_period_size_near(32 frames)` in A2DP open fail or get expanded by the bluetooth plugin? What hw_params appear in `/proc/asound/card?/pcm?p/sub0/hw_params`?
- Which exact kernel controls exist on the weak/timeout control path (`Output Sample Format`, `Volume Chip`) — absent from v2.2 vmlinux strings; check actual `amixer -c 0 controls` on device.
- Exact `USB` host output enumeration: does card number 3 always match the external USB DAC? Role of `/dev/snd/pcmC3D0p`/`C4D0p` strings (`0x9b78bc`/`0x9b78d0`) in `uevent_manager` vs `ot_usb_alsa`.
- Direction split in USB DAC (`/dev/uac_sa`): `0x703020` host→DAC path vs `0x703b80` `hw:0,0` capture→host path (inferred from stream numbering and logs; confirm via device ioctls).
- Whether `0x70df40` (ops+0x3c) writes `Output Sample Format` in DOP/D2P branches and what exact control values are used on ES9218 vs ES9219 hardware (no control string in kernel for `Output Sample Format`, so likely dead regardless).
