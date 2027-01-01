# p37-eq-dsp — hiby_player EQ / MSEB / DSP / DSD-to-PCM / MQA / ReplayGain

Role: `p37-eq-dsp` (static RE only, stock firmware 2.2). Nothing here was executed on a device, emulator or host;
binaries were only read/disassembled/decompiled. All addresses are virtual addresses in the stock files unless
noted. Confidence: **observed** = read in binary/data; **inferred** = my interpretation; **documented** = external
source. No repo files changed except this report; scratch artifacts live in
`/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/p37-eq-dsp/`.

Artifacts inspected:
- `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player` (7,236,200 B, stripped, PIE MIPS32r2 LE;
  sha256 `d468ed2c281538469a6b28d33dcf545b7b79ec84dda906d462364814f8a5eb74`).
- `firmware/firmware/v2.2-mirror-extracted/usr/lib/libdsd2pcm.so` (105,548 B; sha256
  `2dfac135d9800e3ce309e52b811c38c175d72ae8245abe632f671361957594f8`).
- `usr/resource/hl_json/*`, `usr/resource/layout/theme*/...`, `usr/resource/str/*/mseb.ini`, `eq.ini`,
  `ot_devices_0.json`/`ot_devices_1.json` (read only).
- Ghidra 12.2 headless in private project `.../p37-eq-dsp/ghidra-hp2` (analysis capped at 60 s, then targeted
  `DumpAddrs` decompilation of named address/string-xref functions) and `.../p37-eq-dsp/ghidra-dsd` (full
  decompile of `libdsd2pcm.so`). Rizin 0.9.1 for raw disassembly; Python `-I` for ELF/data decoding.

---

## 1. Executive map

1. All HiBy audio DSP is **inside `hiby_player`**, not the kernel and not a separate `.so`, except DSD→PCM,
   which is the separate module `usr/lib/libdsd2pcm.so` (loaded through the HiBy module loader, not linked). The
   kernel exposes only DAC volume/filter/DoP/port selection (`docs/research/audio.md`). **(observed)**
2. HiBy Engine uses a linked list of in-process modules that exchange fixed messages:
   - **`0x400` = process PCM block** (payload struct: `+0x0 format/u16`, `+0x8 sample rate`, `+0xc buffer ptr`,
     `+0x14 offset`, `+0x18 byte count`, plus other format fields); each module processes in place and forwards
     `0x400` to the next module (`[module_state+0x4c]`).
   - **`0x40c` = set format / configure** (copies a 0x20-byte format blob into module state, sets `+0x88..` and
     format byte `+0x8b`/`+0x6b`; modules that do not support a format set bypass flag and forward).
   - **`0x40a` = query current format** from the downstream module; **`0x409`** and **`0x402`/`0x407`/`0x413`**
     are control/lifecycle messages; unknown messages are forwarded to the child.
   Evidence: decompiled module message handlers at `0x471ee0` (GEQ), `0x5fa9a8` (Sound Field), `0x472a00`
   (Balance), `0x6a8228` (MSEB), `0x605190` (parser/decoder module). **(observed)**
3. Module descriptors found in rodata (name, init/done, construct/destruct, param_get/param_set, msg handler):
   - **MSEB** at `0x9a40b0` (header1) / `0x9a412c` (header2): construct `0x6a8e08`, destroy `0x6a8894`,
     param_get `0x6a9df0`, param_set `0x6a9378`, msg/process `0x6a8228`, object size `0x1c10`.
   - **graphic_equalizer** at `0x937c5c` / `0x937c6c`: construct `0x471c40`, destroy `0x471ea0`,
     param_get `0x472600`, param_set `0x472440`, msg/process `0x471ee0`, object size `0x2124`.
   - **Balance_external** at `0x9380ac` / `0x9380bc`: construct `0x472760`, destroy `0x4727c0`,
     param_get `0x472d80`, param_set `0x472e80`, msg/process `0x472a00`, object size `0xbc`.
   - **Sound Field** at `0xa71218` / `0xa71228`: construct `0x5fa740`, destroy `0x5fa7b0`,
     param_get `0x5fade0`, param_set `0x5facec`, msg/process `0x5fa9a8`, object size `0xb4`.
   - **DSD Converter** at `0x9382b0` / `0x9382d0`: construct `0x473520`, destroy `0x473900`,
     msg `0x4736e0`, object size `0x94`, references `/usr/lib/libdsd2pcm.so` (`0x938298`).
   - **Format Adapter** at `0x975eb0`; **ALSA** name at `0x937a50`; **MSEB**/`graphic_equalizer`/`Balance_external`/
     `Format Adapter`/`ALSA`/`Sound Field` string-pointer table at `0xa96860..0xa96874`.
   Module chain builder in `0x7048a0` walks a chain-name table (`0x9b8820`: `"AAC Parser"`, `"Format Adapter"`,
   …, see `0x9b8820..0x9b8828`) and links modules through `0x649168`/`0x6498f8`. Exact runtime order of all
   modules in the stock graph was not fully reconstructed (see open questions). **(observed/inferred)**
4. The graphic equalizer (`graphic_equalizer`) is a **10-band filterbank** engine object (`0x8a34fc` create,
   `0x8a4038` process) with automatic headroom pre-gain. **MSEB** is a **32-band × 2-channel biquad cascade** (64
   sections, 13 preset bands actually mapped to the 10 UI sliders). Balance is per-channel float gain; Sound Field
   is mid/side stereo width. All four run on the CPU in `hiby_player` in the `0x400` message path. **(observed)**
5. All custom DSP code is scalar FPU except for **Ingenic MXU SIMD** use in `libdsd2pcm.so` stereo paths and in
   the MQA core; the main hot loops are described in §10. **(observed via opcode 0x1c SPECIAL2 analysis)**

---

## 2. MSEB (32-band biquad cascade)

**Parameter set (`0x6a9378`, get `0x6a9df0`)** — observed names in rodata:
- `"enable"` (`0x9379ac`, suffix-shared with `geq_enable`) → `state+0xa8`.
- `"index"` (`0x975ff8`, suffix inside `"sample_rate_index"`) → current band index `+0xd4`, clamped 0..31.
- `"on"` → toggle current band's active bit in 32-bit mask `+0xd8`.
- `"freq"` (`0x9a28c0`) → band descriptor `+0x18e0 + 0x18*index` (field 1), float Hz.
- `"boost"` (`0x9a28c8`) → `+0x18e4 + 0x18*index` (field 2), dB.
- `"Q"` (checked by first char `'Q'` + NUL) → `+0x18e8 + 0x18*index` (field 3).
- `"mode"` (`0x9c545c`, filter type: 0/1/2) → `+0x18f0 + 0x18*index` (field 5).
- `"preamp"` (`0x9a28d0`) → `+0xc0` dB and `+0xbc = 10^(dB/20)` (uses `pow(10, x/20)`; constants `0x92be08=10.0`,
  `0x955a20=20.0`).
- `"en_preamp"` (`0x9a28d8`) → `+0xb8` enable flag.
- `"max_samplerate"` (`0x9379dc`) → `+0xb0` (stored only; no clamp seen in `0x6a8228`).
- `"all_settings"` (`0x937c38`) → bulk copy of a `0x34c`-byte (211-word) blob (get_param returns size `0x34c`):
  words `[0]=+0xa8 enable`, `[1]=+0xb8 preamp enable`, `[2]=+0xc0 preamp dB`, `[3]=+0xd8 active-band mask`,
  `[4..0xc3]` = 32 × 6-float band descriptors copied to `+0x18dc`, then `[0xc4..0xd0]` = 13 words copied to
  `+0x1bdc..+0x1c0c`; dirty mask `+0xb4` is set to `0xffffffff`.
- `"master_temp"` (`0x937a64`): applied to bands 0..3: gain (`field[2]`) = `slider * -0.06` dB
  (`0x9a4208 = -0.06f`); sets active bits 0..3; marks dirty bits 0..3.
- 9 MSEB sliders mapped by table at `0x9a40c0` (12-byte entries `{name ptr, band index, gain scale}`):
  `bass0`→band4 scale 0.25 (`0x3e800000`), `bass1`→5 scale 0.2 (`0x3e4ccccd`), `thickness`→6 scale 0.12
  (`0x3df5c28f`), `vocal`→7 scale 0.125, `female`→8 scale 0.1, `male_vocal`→9 scale 0.1,
  `female_vocal`→10 scale 0.1, `instruments`→11 scale 0.1, `air`→12 scale 0.25.
  Setting a slider writes `gain_dB = slider_int * scale` into `band[index].field[2]`, sets active bit and dirty
  bit, then calls `0x6a9044` to recompute auto-preamp. **(observed)**
  (Strings for these sliders are at `0x937a64..0x937aac`, `0x95c954` (`thickness`), `0x95c9cc` (`air`); translations
  in `usr/resource/str/*/mseb.ini`, presets path `/data/mseb_list` string `0x92aad4`.)

**Band object layout** (filter section stride `0x60` bytes = 24 floats, 64 sections at `state+0xdc`, i.e.
32 bands × up to 2 channels; constructor loops 64× calling `0x6aac94`). The separate 6-float band descriptor
lives at `state+0x18dc + 0x18*band`: `[0]=Fs, [1]=freq, [2]=gain dB, [3]=Q, [4]=extra/trim (default 0, used by
`pow(10, x/20)`), [5]=mode` (0 low shelf, 1 peaking, 2 high shelf). The 0x60-byte filter section:
- `+0x00..+0x2c` design parameters: `+0x08` frequency, `+0x0c` Fs, `+0x10` gain dB (nonzero test), `+0x14`
  secondary linear gain, `+0x18` mode/type, `+0x1c` omega, `+0x20` alpha, `+0x24` sin, `+0x28` cos, `+0x2c` A =
  `10^(gain/40)`.
- Coefficients after `0x6aafa8`: feed-forward `b0 +0x3c`, `b1 +0x40`, `b2 +0x44`; feedback `a1 +0x34`,
  `a2 +0x38`, normalization `a0 +0x30` (set to 1 after division). `0x6aad08` computes `A=10^(dB/40)`
  (`_UNK_0095cb30=40.0`, `_UNK_0092be08=10.0`) and `pow(10, gain2/20)` (`_UNK_00955a20=20.0`), `omega=2π f/Fs`
  (`0x9a4218` = double `2π`), `alpha=sin(omega)/(2Q)` (`0x6aad08` writes `+0x20`). **(observed)**
- `0x6aafa8` implements standard RBJ cookbook biquads; type `0` = low shelf, `1` = peaking EQ, `2` = high shelf
  (formulas visible in decomp; `K = 0x9a42e0 = -2.0`; `sqrt(A)`, `(A±1)`, `2√A·alpha` terms; divides all
  coefficients by `a0`). **(observed)**

**Default 13 bands** (initialized at `0x6a8e08`; others 13..31 zero/inactive):
| band | freq Hz | type | Q | controlled by |
|---|---|---|---|---|
| 0 | 33 | high shelf (2) | 0.4425 | master_temp |
| 1 | 231 | high shelf (2) | 0.4425 | master_temp |
| 2 | 1617 | high shelf (2) | 0.4425 | master_temp |
| 3 | 11319 | high shelf (2) | 0.4425 | master_temp |
| 4 | 70 | low shelf (0) | 0.7289 | bass0 |
| 5 | 100 | peaking (1) | 0.8571 | bass1 |
| 6 | 200 | peaking (1) | 0.6667 | thickness |
| 7 | 650 | peaking (1) | 0.4041 | vocal |
| 8 | 3000 | peaking (1) | 1.414 | female |
| 9 | 5800 | peaking (1) | 0.9991 | male_vocal |
| 10 | 9200 | peaking (1) | 0.9991 | female_vocal |
| 11 | 7500 | peaking (1) | 0.4041 | instruments |
| 12 | 10000 | high shelf (2) | 0.7289 | air |

Constants read from rodata: `0x9a41b0..0x9a41f0` (frequencies/Q), `0x9a41f4=-100`, `0x9a41f8=29`,
`0x9a41fc=0.0078125`, `0x9a4200=1e-6`, `0x9a4204=0.2`, `0x9a4208=-0.06`, `0x933660=100`,
`0x95d3d4=3000`. **(observed; table match inferred from constructor stores)**

**Process (`0x6a8228`, message `0x400`)**:
1. If `state+0xac == 0` and `state+0xa8 != 0`: apply pending dirty mask `+0xb4` (per band bit; per channel up to
   `state+0x6a` channels, normally 1 or 2): set descriptor[0] = (float)Fs (`+0x70`), call `0x6aad08`, `0x6aafa8`.
2. Convert input `int32` samples to float in place (`*f = (float)(int)*p`); if `+0xb8` preamp enabled multiply by
   `+0xbc`.
3. For each of 32 bands whose bit in `+0xd8` is set and each channel: call `0x6ab49c` (IIR direct-form-I:
   `y = b0*x + b1*x1 + b2*x2 − a1*y1 − a2*y2`, state `x1 +0x4c, x2 +0x50, y1 +0x58, y2 +0x5c`; strides 8 bytes
   across interleaved stereo float buffer; in-place). Note `0x6ab49c` has no MXU instructions; scalar FPU.
4. Clamp/convert float back to int32: compare against `0x92d624 = 2^31` and `0x9a41a0 = -2^31` and store
   saturated int; then forward `0x400` to child module. **(observed)**

**Auto pre-amp (`0x6a9044`, called on every MSEB parameter change)**:
- Builds 128 log-spaced analysis frequencies over 1..?; uses `0x6a88f0` (computes magnitude response in dB of a
  biquad at frequency from coefficients, using `cos`, `log10`, `20*log10`; constants `0x9a4218=2π`,
  `0x92be10=20.0`) and sums response over all active bands.
- Iteratively searches preamp offset (10 iterations, constants `0x9a41f8=29`, `0x9a41fc=0.0078125`,
  `0x9a4204=0.2`, `0x9a4200=1e-6`, `0x92d758=3.0`, `0x955a20=20.0`) to keep peaks below clipping and balance
  positive/negative headroom; stores `+0xb8=1`, `+0xc0` dB, `+0xbc=10^(dB/20)`.
- `0x6a8a30` is the non-destructive response-curve helper (fills `param_3`/`param_4` arrays for UI graph);
  `0x6a9920`/`0x6a9b64` are line-drawing helpers for the MSEB graph. **(observed)**

---

## 3. graphic_equalizer (GEQ, 10-band filterbank)

**Control (`0x472440` set, `0x472600` get)**:
- `"geq_band_gain"` (`0x9379b4`): float array (`param_3`, count `param_4`), stores gains at `state+0xc4`
  (up to 10 floats); tracks positive max `>=0`; sets preamp `state+0xc0 = -max - 3.0 dB`
  (`0x92d758` float 3.0, `0x937cd8=-3.0`); sets dirty flags `+0xbc |= 3`.
  There is no lower bound clamp except default 0; gain array itself is not clamped in this handler.
- `"geq_pre_gain"` (`0x9379c4`): accepted no-op in set (get returns `+0xc0`).
- `"geq_enable"` (`0x9379a8`) / `"enable"` (`0x9379ac`): stores pointer/value at `+0xb0`; if changed,
  notifies child with message `0x40d`.
- `"all_settings"` (`0x937c38`): returns/sets 0x30-byte struct `[enabled int, preamp float, 10 × band gain float]`
  (get_param also returns size `0x30` for `"all_setting_size"` `0x937c48`). **(observed)**

**Engine object (`0x8a34fc` create, size `0x2734` bytes; `0x8a3e58` free; `0x8a3ea0` set preamp;
`0x8a3f40` set band gain index 0..9; `0x8a4038` process)**:
- Create validates `param_1` sample rate ∈ {11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400,
  192000} (`0x2b11, 0x3e80, 0x5622, 0x7d00, 0xac44, 0xbb80, 0x15888, 0x17700, 0x2b110, 0x2ee00`), `param_2` = 1
  or 2 channels, `param_3` = 0/1 mode; initializes 10-band filterbank object with frequency grids at
  `0xa03040..0xa03248` (10-band rows:
  `[31,62,125,250,500,1000,2000,3000,4000,5500]`, `[31,62,125,250,500,1000,2000,3000,5000,7950]`,
  `[31,62,125,250,500,1000,2000,4000,8000,11000]`, `[31,62,125,250,500,1000,2000,4000,8000,12000]`,
  `[60,170,310,600,1000,3000,6000,12000,14000,16000]`, `[31,62,125,250,500,1000,2000,4000,8000,16000]`;
  plus 15/25/31-band grids at `0xa03130..0xa03248`, and rate list at `0xa032a0`). Constants near
  `0xa032c0`: `0.666667`, `0.333333`, `4.0`, `0.05`, `-1000.0`, `5e-5`, `2.14745e9`, `0.25` (double). It fills
  a coefficient table pointer at `+0x232c` and per-band state arrays (offsets `0x140`, `0xa0`, `0x1e0`, ...).
  `0x8a3130` builds coefficient/state setup; many fields are initialized with `lrand48` (dither/noise seeds
  `+0x2334`, 0x400 bytes). **(observed)**
- Process `0x8a4038(handle, float* buffer, frames)`:
  - `channels = handle+0x2324`; 10 bands (`handle+9000`); sample rate at `+0x2320`; `+0x201c` dirty flag;
    `+0x2318` preamp linear; `+0x2310`/`+0x2308` channel scale arrays; `+0x2118` band gains.
  - When dirty, smooths per-band gain states toward target with minimum step `5e-5` (`0xa032d8`) and copies
    target→current when settled.
  - For each channel: input `x` → two cascaded 10-band filterbank passes (second pass only when
    `sample_rate < 0x2af80` = 176000), using `cos/sin`-derived 3-coefficient sections per band; sums band outputs
    weighted by gains; then mixes with `0.25` (`double` at `0xa03280`) and clamps output to
    `[-2^31, 2.14745e9]` (`0xa032dc`). In-place float buffer. **(observed; algorithm summary inferred from
    decomp — exact filterbank transfer function not derived)**
- **Module buffering**: in `0x471ee0` msg `0x400`, GEQ converts input `int32` pairs to floats and appends to
  internal buffer at `state+0xf8` (capacity `0x1000` bytes, `state+0xfc`); only when ≥ `0x1000` bytes
  (512 stereo frames, `(bytes+7)>>3` frames) does it call `0x8a4038` on that block, then converts outputs from
  `state+0x114`/`+0x120` to `int32` (or `int16` for format byte `0x10`: `(int)float >> 16`) and forwards. This
  introduces a block-processing latency of up to 512 frames (~11.6 ms @44.1 k) plus filter latency. **(observed)**

---

## 4. Balance (`Balance_external`)

- Descriptor `0x9380bc`, construct `0x472760`, param_set `0x472e80`, param_get `0x472d80`, msg `0x472a00`.
- Parameter names: `"enable"` (`0x9379ac`) → `+0xa8`; `"balance"` (`0x92e6b0`? actually `0x937c?` pointer in
  handler; getter compares string at `0x9379ac` etc; UI dialog in `hl_balance_d` range -10..+10; settings dialog
  resource layout says -20..+20 dB 0.5 step) → `+0xb0` float; `"all_settings"` 8-byte blob
  `{int enabled, float balance}`. Setting balance calls `0x472ca0`.
- `0x472ca0` gain computation (constants `0x92be08=10.0`, `0x92be10=20.0`, `0x938128=-20.0`):
  - `balance == 0`: left gain `+0xb4` =1.0, right `+0xb8`=1.0 (`0x92b04c`).
  - `balance > 0`: `left = 10^(-balance/20)`, `right = 1.0`.
  - `balance < 0`: `left = 1.0`, `right = 10^(balance/20)`.
- Message `0x400` process (`0x472a00`): only when `+0xac==0` and `+0xa8!=0`; bypasses (forwards unprocessed) if
  format is DSD (`0xd5d0`), non-2-channel, or unsupported; handles:
  - bits byte `0x10`: interleaved `int16` stereo pairs: `L = (short)((int)L * gainL)`, same R.
  - otherwise (`0x20`): interleaved `int32`: `L = (int)((float)L * gainL)`, same R.
  No dither/ramp; truncation only. **(observed)**
- Independent from kernel volume; gain is linear amplitude attenuation on one side up to −20 dB.

---

## 5. Sound Field (`Sound Field`)

- Descriptor `0xa71228`; construct `0x5fa740`, destroy `0x5fa7b0`, param_set `0x5facec`, param_get `0x5fade0`,
  msg/process `0x5fa9a8`.
- Parameters: `"enable"` (`0x9379ac`) → `+0xa8`; `"width"` (`0x9379d4`, UI float 0..2 step 0.05) → `+0xb0`;
  `"all_settings"` 8-byte `{enabled, width}`. Constructor default width `+0xb0 = 1.5` (float at `0x974b00`)
  (observed; descriptor construct `0x5fa740` stores constant loaded via GOT base 0x970000 + 0x4b00).
  UI strings `"Sound field settings"`, `"Enable"`, `"Width"` at `0x974ac0..0x974ae6`.
- Message `0x40c` accepts PCM format id 1, 2 channels, sample bits byte `0x10` or `0x20`; DSD (`0xd5d0`) or
  other formats/log bits cause bypass flag `+0xac=1` and forward.
- Message `0x400` process (`0x5fa9a8`, constants `0x92b04c=1.0`, `0x974b08=-1.0`, `0x92d624=2^31`,
  `0x974b04=1/2^31`, `0x92d08c=0.5`): for each interleaved `int32` stereo frame:
  `L = xL/2^31`, `R = xR/2^31`; `mid=(L+R)/2`; `side=(R-L)/2`; `L' = mid − width*side`;
  `R' = mid + width*side` (equivalently `L'=(L+R)/2 − (width/2)(R−L)`); clamps each to `[-1,1]`
  (`±2^31` scale) with output clamp `0x7ffff780` / `-0x80000000`, writes int32 in place. Width 0 = mono,
  1 = normal, 2 = extreme widening/swap. **(observed; formula from decompiled `0x5fa9a8`)**

---

## 6. ReplayGain

Observed strings/constants:
- Vorbis-comment parser `0x63339c` (called from tag parser) matches prefix `"replaygain_"` (`0x988184`, 11 bytes,
  case-insensitive via `0x471500` on lowercased copy), then suffix against `"track_gain"` (`0x92e828`),
  `"track_peak"` (`0x988190`), `"album_gain"` (`0x92e834`), `"album_peak"` (`0x98819c`); also compares non-RG
  keys `"encoder"` (`0x9881a8`) and `"originalsamplerate"` (`0x9881b0`). It parses signed decimal with optional
  fraction (ASCII path at `0x633414`; UTF-16 path at `0x6336a4`), ignores trailing text (e.g. `dB`), and emits
  metadata event IDs `0x8=track_gain`, `0xb=track_peak`, `0xc=album_gain`, `0xf=album_peak` through callback
  `0x6321f4`. **(observed)**
- Other tag/decoder path `0x5fe8b8` looks up metadata keys `"aac_param_replaygain"` (`0x95f824`),
  `"ape_param_replaygain"` (`0x95f83c`) and copies 4-word (16-byte) structs into state `+0x10c4` (AAC) and
  `+0x10d4` (APE), setting flag `+0x1099=0xff` when both present.
- Engine parameter handler `0x60407c` (module descriptor header `0x9757d0`, init `0x603fcc`, destruct `0x604b40`,
  param_get `0x604340`, msg `0x605190`) handles names: `"aac_param_pregain"` (`0x97568c`), `"ape_param_pregain"`
  (`0x9756a8`), `"m_p_i_m"` (`0x9756a0`), `"bal_param_lr_gain"` (`0x9756bc`), `"aac_param_replaygain"`
  (`0x95f824`), `"ape_param_replaygain"` (`0x95f83c`), `"m_app_notify"`, `"m_app_data"`, `"m_data_align"`,
  `"peq_param_set_gvalue"`, `"peq_param_set_channel"`. It stores `aac_param_replaygain` at global `0xabb0a0`
  (`0x60424c..0x60425c`), switches a config pointer between `module+0x6c` and global `0x119563c` on
  ape/aac replaygain/pregain changes, and stores `bal_param_lr_gain` at `0x1195638`. **(observed)**
- Chain init `0x7048a0` sends initial module params: `ape_param_replaygain=0`, `bal_param_lr_gain=1`,
  `ape_param_pregain=0`, `m_p_i_m=...`, `m_app_notify/app_data` callbacks. `0x5368e0` builds a config name list
  `"parser"`, `"sony_select"`, `"aac_param_replaygain"`, `"ape_param_replaygain"` (strings `0x92bfcc`,
  `0x95f818`, `0x95f824`, `0x95f83c`) handed to decoder creation.
- Settings/UI: key `replaygain_type` string `0x92e6d0`, dialog `hl_replaygain_type_d.json` (3 radio values),
  settings key `track_gain`/`album_gain`/`track_peak` in SQLite schema `usr/resource` and SQL strings; Tidal
  table has `replayGain`/`peak` columns; MSEB/settings keys etc.
- **Assessment:** stock player parses and stores ReplayGain metadata (Vorbis/FLAC + AAC/APE paths) and exposes
  replaygain/pregain engine parameters. I did **not** conclusively trace the final per-sample multiplication
  point for FLAC/track vs album selection (see open questions); likely applied in decoder/output engine stage.
  Confidence: parser/storage **high (observed)**; final gain application **medium/inferred**.

---

## 7. DSD-to-PCM: `libdsd2pcm.so` (module `"DSD Converter"`)

### 7.1 Wrapper in `hiby_player`
- Descriptor `0x9382b0` (`"DSD Converter"` at `0x938288`), header2 `0x9382d0`; construct `0x473520` sets
  callbacks (`msg` at `+0x40` pointer `0x4736e0`, etc); destroy `0x473900`.
- `0x4736e0` asks downstream for current format via message `0x40a`; reads format code: `0xd5d0` = DSD (uses
  converter entry 0), `0` = PCM (entry 1), else returns `-2`. It looks up an entry in table at `0xa968e4`/`0x9382c0`,
  checks/loads `/usr/lib/libdsd2pcm.so` (`0x938298`, table `+0x8` pointer at `0xa968ec`) with module loader
  `0x471040` (which resolves exported `HiByModule`, string `0x937984`), calls the library's module init if
  present with host callbacks (`0xb92950/0xb92954`), wraps the resulting object via `0x64902c`, stores at
  `state+0x68`, and forwards messages to it (`+0x40` method). `0x473580` is a quick support check: DSD format
  `0xd5d0`, rate `0x2b1100` (DSD64 2.8224 MHz) or `0x562200` (DSD128 5.6448 MHz), one channel → returns `0x58`
  (looks like a probe/format-negotiation helper).
- Player strings `"dsd_output"` (`0x92e5b4`: choices `d2p`,`dop`,`native` at `0x92e80c..0x92e814`),
  `"dsd_gain"` (`0x92e5d0`), UI `hl_dsd_output_d.json`/`hl_dsd_gain_d.json` (gain slider 0..6);
  device code logs `"DSD%d"`, `"DSD Converter"`, `"dsd_bypass"` (`0x975fe0`), `"DSDGain"` (`0x9b94c0`),
  `"dsd vol:%d"` (`0x9b92d0`), `"Analog d2p_mode dsd output:%d"` (`0x9b9348`), `"Analog dop_mode..."`,
  `"Analog native_mode..."`, `"Digital card %d ,dsd2dop=%d,analog_dsd_dop=%d"` (`0x9b93bc`).
  Interpretation: D2P (decoded by `libdsd2pcm`) is chosen when the selected output path cannot take native DSD
  or DoP (analog path/port and user `dsd_output` setting); DoP is used for S/PDIF/digital outputs; native DSD uses
  ALSA format 53 packet path. Exact per-port decision branches are in `ot_device` code around `0x70af..0x713d`
  and were not fully re-traced (audio.md has the kernel side). **(observed + inferred)**

### 7.2 `libdsd2pcm.so` internals (all addresses from full Ghidra decompile, `dsd.decomp.txt`)
Exports (dynsym): C++ classes `dsdpcm_converter_t`, `dsdpcm_converter_i`, `dsdpcm_fir_i`, `pcmpcm_fir_i`;
global `HiByModule` at `0x275c0` (struct pointing to module descriptor `0x275d0` name `"DSD Converter"`
`0x14e88`); helper wrapper functions at `0x6f60` (format/rate support probe: DSD + DSD64/DSD128 + 1ch → 0x58),
`0x6fb8`/`0x6fd4` (HiBy module init/done), `0x6ff4` (module msg handler for 0x400/0x402/0x40a), `0x74cc`.
- `dsdpcm_converter_t::init(int channels, int dsd_rate, int pcm_rate, conv_type_t, double* fir, int taps, bool)`:
  caches/creates `dsdpcm_converter_i`; conv_type `0` standard built-in DSD converter; conv_type 5/6 install a
  user FIR (`param_6`/`param_7`) via `set_fir`.
- `dsdpcm_converter_i::init(int channels, int dsd_rate, int pcm_rate)` maps input/output pairs to one of **16
  state indices** (`state = dsd_index*4 + pcm_index`), accepted DSD rates {2,822,400; 5,644,800; 11,289,600;
  22,579,200} and PCM rates {44,100; 88,200; 176,400; 352,800}; any other pair returns `-2/-1`. **observed**
- Each state selects a cascade of a decimating `dsdpcm_fir_i` (one of four table sets) followed by 0–5
  `pcmpcm_fir_i` half-band 2:1 FIR stages. Decoded from `0x5d58` dispatch table at `0x14db0` (targets
  `0x6030`, `0x60c4`, `0x6130`, `0x614c`, `0x629c`, `0x6304`, `0x63b8`, `0x63f4`, `0x6410`, `0x64e0`, `0x6578`,
  `0x6764`, `0x68f0`, `0x6a24`):

| state (DSD→PCM) | ratio | first DSD FIR (ctables, taps, decim) | following pcmpcm FIR stages | total decim |
|---|---|---|---|---|
| 0 (64→44.1) | 64 | 16× q0, 160, 16 | Q0 27-tap, PCMFIR3_2 151-tap | 16·2·2=64 |
| 1 (64→88.2) | 32 | 16× q0, 160, 16 | Q0 27-tap | 32 |
| 2 (64→176.4) | 16 | 8×, 80, 8 | Q0 27-tap | 16 |
| 3 (64→352.8) | 8 | 8×, 80, 8 | — | 8 |
| 4 (128→44.1) | 128 | 16× q0, 160, 16 | Q0 27, Q0 27, 151 | 128 |
| 5 (128→88.2) | 64 | 32× q2, 120, 32 | Q2 13-tap | 64 |
| 6 (128→176.4) | 32 | 16× q0, 160, 16 | 151-tap | 32 |
| 7 (128→352.8) | 16 | 16× q0, 160, 16 | — | 16 |
| 8 (256→44.1) | 256 | 16× q0, 160, 16 | Q0 27 ×3, 151 | 256 |
| 9 (256→88.2) | 128 | 64× q2, 180, 64 | 151-tap | 128 |
| 10 (256→176.4) | 64 | 16× q0, 160, 16 | Q0 27, 151 | 64 |
| 11 (256→352.8) | 32 | 16× q0, 160, 16 | 151-tap | 32 |
| 12 (512→44.1) | 512 | 16× q0, 160, 16 | Q0 27 ×4, 151 | 512 |
| 13 (512→88.2) | 256 | same as state 8 | Q0 27 ×3, 151 | 256 |
| 14 (512→176.4) | 128 | 16× q0, 160, 16 | Q0 27 ×2, 151 | 128 |
| 15 (512→352.8) | 64 | same as state 0 | Q0 27, 151 | 64 |

  (rates in Hz; `Q0`/`Q2` are coefficient-table variants; PCMFIR3_2 = 151-tap half-band; PCMFIR2_2 Q0 = 27 tap,
  Q2 = 13 tap; all stages decimate by 2.) Four of the five prebuilt ctables are used (`8×`, `16× q0`, `32× q2`,
  `64× q2`; `16× q2` exists at `0x31ac0` but unused by the 16-state table). **(observed via dispatch/block
  disassembly; mapping inferred from init args)**
- **CTABLEs / coefficients** (all in `.rodata` of libdsd2pcm; `set_ctables` at `0x5bec` turns each 8-bit chunk
  into a 256-entry signed sum of ±coefficients for the 8 bits, `sum = Σ (bit?+1:-1)*coef`):
  - `DSDFIR1_8_COEFS` `0x14c60` (80 ints, sum=268,436,000 ~2^28, uses `dsd_fir1_8_ctables` `0x3a6c0`, 10 rows)
  - `DSDFIR1_16_COEFS_Q0` `0x149e0` (160 ints, sum 268,436,008, ctables `0x356c0`, 20 rows)
  - `DSDFIR1_16_COEFS_Q2` `0x14800` (120 ints, sum 268,435,458, ctables `0x31ac0`, unused in state table)
  - `DSDFIR1_32_COEFS_Q2` `0x14620` (120 ints, sum 268,435,454, ctables `0x2dec0`, 15 rows)
  - `DSDFIR1_64_COEFS_Q2` `0x14350` (180 ints, sum 268,435,462, ctables `0x282c0`, 23 rows)
  - `DSDFIR1_64_COEFS` `0x1394c` (641 ints, sum 2^31, not referenced by preinit)
  - `PCMFIR2_2_COEFS_Q0` `0x138e0` (27 ints, half-band, sum ≈2^31; e.g. `349146,0,-2503287,...,668365690,1073741824,...`),
    `PCMFIR2_2_COEFS_Q2` `0x138ac` (13 ints, sum ≈2^31), `PCMFIR3_2_COEFS` `0x13650` (151 ints, sum ≈2^31).
  All DSD FIR coefficient sets sum to unity in Q28-ish scale (2^28), while pcmpcm tables sum to 2^31; observed
  symmetry (palindromic) in all tables. **(observed)**
- `dsdpcm_fir_i::init/run` (`0x4f78/0x5048`): ring history of 8-bit DSD bytes per channel; each output sample
  consumes `decim/8` bytes per channel (stored in ring, 10..23 rows); output = sum over history rows of
  `ctable[row*256 + byte]`; stereo path uses **MXU SPECIAL2 SIMD instructions** (`special2` at `0x5098..0x5484`,
  e.g. `special2(...,0x14/0x15/0x18/0x2c/0x2d/0x2e)`); non-stereo path scalar lookup.
- `pcmpcm_fir_i::init/run` (`0x5264/0x5328`): stereo path (`channels==2`) is MXU SIMD; 5/6-channel paths unrolled
  scalar; generic scalar otherwise. FIR with 13/27/151 taps, decimation factor 2; coefficients in 2^31 Q;
  `y = round((Σ coeff*sample + 0x7fffffff) / 2^31)` (param_8 rounding, param_9 shift 31), double-precision
  accumulator. **(observed)**
- `fracmul` (`0x6b9c`): final gain multiply `(sample * gain_fixed) >> 22`, saturating to int32; `set_gain`
  (`0x4f00`) computes `gain_fixed = base * 10^(dB/20)` where `base` double `0x14e80 = 47172609.39222364`
  (`0x41867e600b234626`), i.e. ~11.246× after >>22, and DSD gain slider is 0..6 dB. `convert(unsigned char*,
  float*, int)` outputs float = int32 × `4.66e-10` (`1/2^31`, float `0x14e70`). **(observed)**
- Delay (`get_delay`): `dsdpcm_fir_i`: `(taps-1)*0.5*0.125 / (decim/8)` output samples (decomp `0x5008`,
  constants `0x14e68=0.5`, `0x14e6c=0.125`); `pcmpcm_fir_i`: `(taps-1)*0.5/2 = (taps-1)/4` output samples
  (`0x52f4`); converter caches total delay at `+0x1c` minus `1.0` (`0x4ec8`). **(observed)**
- `get_gibbs_scale`/`degibbs` (`0x4a08/0x4cf8`): optional Gibbs/ringing correction for impulse/step transitions,
  using FIR coefficients and `ceil/floor/sqrt` (not enabled in the default state path?—called by converter when
  configured; open question). **(observed/inferred)**
- Conversion of stereo DSD256→44.1k is the heaviest: 64× DSD FIR (180 taps, 64:1) then 27-tap Q0 stages at
  705.6/352.8/176.4 k + 151-tap at 88.2 k, all per channel in double + MXU; roughly **>40M MAC/s/channel** at
  full rate (inferred from tap counts/rates; not benchmarked). Even DSD64→44.1 uses 160-tap lookup + 27-tap at
  176.4 k + 151-tap at 88.2 k.

---

## 8. MQA

- **MQA SDK classes are statically linked** in `hiby_player`; RTTI strings at `0x989e48..0x989f30`:
  `N3Mqa12IMqaListenerE`, `N3Mqa14IAudioListenerE`, `N3Mqa8IDecoderINS_13NativeDecoder14ImplementationEE9IListenerE`,
  `N3Mqa16IDecoderRendererINS_21NativeDecoderRenderer14ImplementationEE9IListenerE`, plus log/typeinfo tags
  `20mqa_decoder_listener`, `28mqa_decoderrenderer_listener`. RTTI typeinfo objects at `0x989de0..0x989e40`
  point to listener vtables at `0x989d18..0x989d78`; wrapper methods at `0x64d900..0x64ddf0`
  (`0x64d9bc..0x64dd8c` listener adapters, `0x64de00` concrete renderer/decoder constructor, `0x64e0d4`
  destructor, `0x64e17c` decode/process wrapper; caller sites include `0x605114/0x605304/0x605498/0x6056b4`). **(observed)**
- **MQA core implementation** sits in a large symbol/string-free code gap between exported FDK-AAC symbols
  (`0x65aa80`) and `sonic*` (`0x671708`): `0x65aa80..0x671708`, ~93 KB. Functions called by the MQA wrapper
  (`0x66f710` allocates `0x9c60` bytes; `0x664210/0x664234/0x66434c/0x664944/0x665248/0x66528c` configure; etc.)
  are inside this gap. **1,853 Ingenic MXU SPECIAL2 SIMD instructions** are concentrated in
  `0x65b3fc..0x65e36c` (funct values 0x0a/0x18/0x1b/0x2a/0x2b/0x2c/0x2d/0x2e) — this is the MQA DSP core.
  **(observed)**
- Player status/integration:
  - Module init `0x603fcc` logs tag `"MQA"` (`0x975670`) with message `"AAC Parser module init"` (`0x975674`),
    module descriptor header `0x9757d0` (name `"AAC Parser"` at `0x9757bc`) — tag/module naming is confusing;
    `0x604c4c..0x604df8` log `"Light goes Valid"` (`0x975730`), `"Light goes TEST STREAM"` (`0x975744`),
    `"Light goes OFF"` (`0x97575c`) when MQA stream status changes. **(observed)**
  - `report_mqa_info` (`0x46ec40` region): `access("/dev/hidg0", F_OK)`, if absent `open("/dev/hidg0", O_WRONLY)`,
    `write()`s MQA report and logs `report_mqa_info: access/open/write ... error` (strings `0x9371fc`, `0x937228`,
    `0x937254`); `/dev/hidg0` is the USB HID gadget (HID report to host). **(observed)**
  - Settings key/dialog `settings_update_type_...mqa_decoder` (`0x95459c/0x954600`), DAC MQA icons
    `dac_tv_mqa`/`dac_iv_mqa` (`0x95a608/0x95a614`), SQLite `mqa` columns (album/artist info) and Tidal
    `isMqa` JSON field (`0xa49ec0`), Tidal track `replayGain`/`peak`.
- **Assessment:** real MQA decoder/renderer code and listener plumbing are present and reachable, with heavy
  MXU DSP; the actual unfold math/output-rate decision was not reverse-engineered. Whether stock firmware
  unlocks MQA only for MQA-tagged streams and what unfold factor is used is not established from static data
  (open question). **(observed presence; MQA behavior inferred/unknown)**

---

## 9. DSP settings/resources and configuration keys

Observed resource files under `usr/resource`:
- `hl_json/hl_balance_d.json`: slider `min=-10,max=10,step=1,int32` (engine field is float dB; settings dialog
  layout `settings_balance` uses `min=-20,max=20,step=0.5,float` — two UI variants exist).
- `hl_json/hl_dsd_gain_d.json`: slider 0..6 (int dB), labels `0`..`6`; `hl_json/hl_dsd_output_d.json`: 3 radio
  options (D2P/DoP/native titles from str resources).
- `hl_json/hl_replaygain_type_d.json`: 3 radio options (off/track/album; matches `settings_replaygain_iv_*`).
- `hl_json/hl_digital_filter_d.json`: 8 filter options; `hl_max_vol_d.json`, `hl_default_vol_d.json` etc.
- MSEB/equalizer layouts: `layout/theme2/hiby_equalizer.view`, `hiby_mseb_name.view`, `hiby_tune.view`,
  `dialog/equalizer_menu.dlg`, `mseb_cover.dlg`, `mseb_remove.dlg`; translations `str/*/mseb.ini`/`eq.ini`;
  preset path string `/data/mseb_list` (`0x92aad4`) referenced by UI; `mseb.ini` string `0x92e548` referenced by
  settings/UI code.
- Settings keys observed as strings: `mseb.ini`, `dsd_output` (`0x92e5b4`), `dsd_gain` (`0x92e5d0`), `balance`
  (`0x92e6b0`), `replaygain_type` (`0x92e6d0`), `digital_filter` etc; `mode` values `d2p`/`dop`/`native`
  (`0x92e80c..0x92e814`).
- `usb/resource` etc outside scope; volume tables `ot_devices_0/1.json` covered in audio.md.

---

## 10. Where DSP runs and CPU-relevant loops

- **Thread/process:** all DSP runs inside the single `hiby_player` process in the engine message path for
  `0x400` PCM blocks; no dedicated audio DSP core and no kernel DSP. Modules are linked into a chain and each
  `0x400` handler runs synchronously before forwarding to the next module (observed call structure in
  `0x471ee0`, `0x5fa9a8`, `0x472a00`, `0x6a8228`, `0x605190`). Whether the engine invokes this from a
  SCHED_FIFO audio thread vs decode thread is covered by playback/ALSA roles; likely one reader/decoder thread
  feeds a writer stage (inferred).
- **Hot loops** (static instruction counts/C-level estimates; no benchmark run):
  1. **MSEB** (`0x6ab49c` × active bands × channels per frame): direct-form-I biquad, 5 mul + 4 add/sub per
     output sample (scalar FPU `mul.s/add.s/sub.s`), plus float↔int conversion per frame (2×2 ops). Worst case
     32 active bands × 2 channels = 64 biquads = ~576 FP ops/frame (≈25M FP ops/s at 44.1k stereo; ≈111M at
     192k) plus loads/stores. Only bands whose active bit in `d8` is set are processed; default/neutral sliders
     that are zero may clear bits (param_set clears active bit when pointer/param is null; UI behavior inferred).
     `0x6a9044` auto-preamp recompute uses `cos`/`log10` over 128 points × active bands × up to 10 iterations —
     very heavy (~hundreds of thousands of expensive ops) on each slider move, inside the same module param
     path; likely causes UI/audio hiccup if called live (inferred).
  2. **GEQ** (`0x8a4038`): 10-band filterbank scalar FPU, per channel/sample two filter passes when
     `Fs < 176000` (one pass at 176.4/192k), each band ~4 mul + 4 add, plus mixing/limiting; 512-frame block
     processing adds latency; about 80–160 FP ops/channel/sample (≈7–14M ops/s at 44.1k stereo, ~30–60M at
     192k). Gain smoothing loop runs only while dirty.
  3. **Balance** (`0x472a00`): 2 float mul + 2 conversions per stereo frame (trivial).
  4. **Sound Field** (`0x5fa9a8`): ~10 float ops + conversions per stereo frame (trivial).
  5. **DSD→PCM** (`libdsd2pcm.so`): dominant cost; per state table in §7.2; stereo paths use Ingenic MXU
     SIMD (`special2`) for `dsdpcm_fir_i::run` and `pcmpcm_fir_i::run`, non-stereo scalar; pcmpcm uses double
     accumulation. DSD256/512→44.1/88.2 are tens of millions of MAC/s per channel.
  6. **MQA core** (`0x65aa80..0x671708`): 1,853 MXU SIMD ops in hot region `0x65b3fc..0x65e36c`; scalar
     filtering/decoding code also present.
  7. **AAC/FDK** decoder (not EQ but in same binary): Ingenic MXU instructions cluster ~0x65b... wait that is
     MQA gap; FDK AAC functions in `0x654830..0x65aa74` and `0x671708..` are mostly scalar/optimized C; earlier
     whole-file SPECIAL2 histogram also showed a big MXU cluster around `0x65b3xx..0x65c7xx` (the MQA gap) and
     some MXU in `0x674xxx-0x68xxxx`? (Actually whole file count includes libc etc; only `libdsd2pcm` and MQA
     gap were confirmed as dedicated MXU clusters; exact FDK SIMD attribution not audited.)
- **No benchmark**: `docs/research/audio.md` cites Rockbox X1000 "192 kHz with all DSP/EQ enabled nearly 100%
  CPU"; consistent with MSEB 32-band + GEQ double-pass both on one 1 GHz XBurst core. Recommend measuring on
  device before relying on 60 fps UI with hi-res + MSEB/GEQ.

---

## 11. Confidence / observed vs inferred summary

| Finding | Evidence | Confidence | Label |
|---|---|---|---|
| HiBy Engine module message protocol (0x400 process / 0x40c format) and forwarding chain | handlers `0x471ee0`, `0x6a8228`, `0x5fa9a8`, `0x472a00`, `0x605190` | high | observed |
| MSEB = 32-band × 2ch biquad cascade, 64 sections, 13 mapped default bands, 10 sliders + master_temp | `0x6a8228`, `0x6aad08`, `0x6aafa8`, `0x6a8e08`, `0x6a9378`, tables `0x9a40c0`, constants `0x9a41a0..` | high | observed (formula from decomp; exact frequency-to-slider association inferred from index table) |
| MSEB RBJ biquad coefficient math (low shelf/peaking/high shelf, A=10^(gain/40), auto preamp) | `0x6aad08`, `0x6aafa8`, `0x6a9044`, `0x6a88f0` | high | observed / formula inferred |
| GEQ = 10-band filterbank object, auto preamp = −maxgain−3 dB, 512-frame block buffering, extra pass below 176 kHz | `0x8a34fc`, `0x8a4038`, `0x471ee0`, `0x472440`, tables `0xa03040..` | high for controls/object; medium for exact filter transfer function | observed/inferred |
| Balance = independent L/R float gain, 10^(-|bal|/20) opposite channel, 16/32-bit paths | `0x472a00`, `0x472ca0`, `0x472d80`, `0x472e80` | high | observed |
| Sound Field = mid/side width processor, default width 1.5, clamp ±2^31, int32 stereo | `0x5fa9a8`, `0x5fa740` | high | observed |
| ReplayGain Vorbis tag parsing (prefix/suffix, float parse, event IDs), DB columns, engine params available | `0x63339c`, `0x5fe8b8`, `0x60407c`, `0x7048a0`, SQL/resource strings | high for parse/store; medium for final gain application | observed / open |
| `libdsd2pcm.so` is the DSD→PCM engine; 16 rate states and stage chains; ctables/tap counts; set_gain base; delay | full decompile of lib, `0x4736e0` loader | high | observed |
| MQA SDK wrapper + statically linked core gap `0x65aa80..0x671708` with MXU SIMD; status/HID reporting | RTTI strings/vtables, wrappers `0x64d9xx..0x64e0d4`, SPECIAL2 scan, `0x603fcc` logs, `0x46ec40` HID | high for presence; medium/low for behavior/unfolding | observed/inferred |
| All this DSP executes on CPU in `hiby_player`, not kernel/DSP offload | kernel audio.md + message/process decomp | high | observed/inferred |

---

## 12. Open questions

1. **Exact chain order / thread** of HiBy Engine modules (which order MSEB, GEQ, Balance, Sound Field, DSD
   Converter, Format Adapter run; and whether the 0x400 stream is one thread or split reader/writer). The
   chain-builder `0x7048a0`/name table `0x9b8820` is only partially traced; `0x9b8820` lists `"AAC Parser"` →
   `"Format Adapter"`; other names likely added elsewhere. Cross-check with p35/p36 roles.
2. **ReplayGain final application**: where `replaygain_type` (off/track/album) selects `track_gain`/`album_gain`
   from DB, computes preamp, and multiplies samples (engine param names `aac_param_replaygain`/
   `ape_param_replaygain`/`aac_param_pregain`/`ape_param_pregain` were found, but consumer not fully traced;
   possibly decoders or `libsmartaudio`-equivalent internal stage). Also whether ReplayGain affects DSD paths.
3. **MQA**: whether real unfolding (2×/4×/8×) is active on R3 Pro 2.2, how the decoder module (`0x603fcc`/`0x605190`)
   couples to MQA core `0x65aa80..0x671708`, what `/dev/hidg0` report format is, and what `settings_update_type_...
   mqa_decoder` toggles. Could compare with MQA stream test or inspect 0x604xxx wrapper further.
4. **GEQ internal filterbank math**: exact transfer function (cascade of band filters vs polyphase/FIR bank) and
   the role of 10/15/25/31 frequency grids; the 0x8a4038 code is obfuscated by unrolled loops/double constants;
   full coefficient derivation not completed.
5. **MSEB auto-preamp exact algorithm**: 10-iteration search constants/threshold; whether it is identical to
   −max peak method; how default neutral sliders affect active mask.
6. **DSD output routing**: exact conditions in `ot_device` (`0x70af..0x713d`) selecting D2P vs DoP vs native per
   port and DSD rate caps (DSD512 present in lib but codec/audio.md rate mask says max DSD256; string
   `OPT_JZ_MXU ... DSD2PCM_DSD512_Q=1` differs). Also `degibbs` enablement and actual output bit depth of D2P
   (float→int16/int32 conversion outside lib).
7. **MSEB/GEQ config persistence format**: exact fields of `/data/mseb_list` and user.ini keys; MSEB `all_settings`
   blob size `0x34c`; GEQ `all_settings` 0x30 — cross-check with settings-store role if available.

---

## 13. Key address index (quick reference)

### `hiby_player`
| Address | Meaning |
|---|---|
| `0x471c40` | GEQ construct / state init |
| `0x471ee0` | GEQ msg handler (`0x400` process, `0x40c` format) |
| `0x472440` | GEQ param_set (`geq_band_gain` → auto preamp −max−3 dB) |
| `0x472600` | GEQ param_get |
| `0x8a34fc` | GEQ engine create (0x2734 bytes, 10-band filterbank) |
| `0x8a3ea0` / `0x8a3f40` | GEQ set preamp / band gain |
| `0x8a4038` | GEQ process (float block, filterbank + limiter) |
| `0x472a00` | Balance msg/process |
| `0x472ca0` | Balance gain calc (pow10, ±20 dB) |
| `0x5fa740` | Sound Field construct (default width 1.5) |
| `0x5fa9a8` | Sound Field msg/process (mid/side width) |
| `0x5facec` | Sound Field param_set |
| `0x6a8228` | MSEB msg/process (biquad cascade) |
| `0x6a8e08` | MSEB construct (64 sections, 13 default bands) |
| `0x6a9378` | MSEB param_set (sliders/index/all_settings) |
| `0x6a9df0` | MSEB param_get |
| `0x6aad08` / `0x6aafa8` | MSEB biquad coefficient calc (RBJ) |
| `0x6ab49c` | MSEB biquad sample loop (DF-I) |
| `0x6a88f0` / `0x6a9044` | MSEB response magnitude / auto-preamp |
| `0x6a8a30` | MSEB frequency-response helper |
| `0x63339c` | ReplayGain Vorbis-comment parser |
| `0x5fe8b8` | apply aac/ape replaygain metadata into decoder state |
| `0x60407c` | engine param_set (replaygain/pregain/balance/PEQ names) |
| `0x603fcc` | module init logging `"MQA"` / `"AAC Parser module init"` |
| `0x605190` | module msg handler (AAC/decoder path) |
| `0x604bc0..0x604df8` | MQA status logs (`Light goes Valid/TEST STREAM/OFF`) |
| `0x46ec40` | `report_mqa_info` → `/dev/hidg0` |
| `0x7048a0` | engine module chain builder / initial params |
| `0x5368e0` | decoder config key list (`parser`, `sony_select`, replaygain names) |
| `0x473520` / `0x4736e0` / `0x473900` | DSD Converter module construct / msg+load lib / destroy |
| `0x64d900..0x64e0d4` | MQA listener / decoder wrapper methods |
| `0x65aa80..0x671708` | MQA core code gap (MXU-heavy at `0x65b3fc..0x65e36c`) |

### `libdsd2pcm.so`
| Address | Meaning |
|---|---|
| `0x45cc` | `dsdpcm_converter_t::init` (channels, dsdRate, pcmRate, convType, fir, taps, bool) |
| `0x4a08` / `0x4cf8` | `get_gibbs_scale` / `degibbs` |
| `0x4f00` | `dsdpcm_converter_i::set_gain` (pow10, shift 22) |
| `0x4f78` / `0x5048` | `dsdpcm_fir_i::init` / `run` (ctables, MXU stereo) |
| `0x5264` / `0x5328` | `pcmpcm_fir_i::init` / `run` (half-band stages) |
| `0x5bec` / `0x5d58` | `set_ctables` / `dsdpcm_converter_i::init` (16-state dispatch) |
| `0x6b9c` | `fracmul` (int64*int32 >>22 saturation) |
| `0x6ea4` | `convert(uchar*, float*, int)` (×4.66e-10) |
| `0x6f60`/`0x6fb8`/`0x6ff4`/`0x74cc` | HiByModule probe/init/msg/done wrapper |
| `0x13650..0x14c60` | FIR coefficient tables (PCMFIR3_2, PCMFIR2_2, DSDFIR1_*) |
| `0x282c0..0x3a6c0` | DSD ctables (64/32/16/8) |
| `0x275c0` / `0x275d0` | `HiByModule` export / module descriptor (`"DSD Converter"`) |
