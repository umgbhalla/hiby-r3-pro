# k05-pcm-dma — `jz-asoc-pcm` device 1 (DSD/native PCM port) and its DMA link

Role: `k05-pcm-dma`. Static analysis only; no device/adb/USB, no binaries executed, no repo edits outside this file.
Inputs used: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (stock 2.2 kernel, base `0x80010000`, with kallsyms); `third_party/hw/rockbox/boot_log.txt` (Jan-2023 build log from a Saber 2022 unit, used only for probe/request order and DMA channel numbers); reference source `third_party/audio/kernel-hx` (same Ingenic asoc-v13/jzdma lineage, **not** byte-identical to stock 2.2); cross-checks with `docs/re/k06-hbc3000.md`, `docs/re/k07-es9218.md`, `docs/re/k08-cs43131.md`.

Labels: **[O]** observed in the v2.2 ELF/boot log; **[I]** inferred from reading; confidence Low/Med/High.

## 1. Executive summary

- **Card 0 device 1** is the `r3pro-es9218-pcm` (or `r3pro-cs43131-pcm`) DAI link: CPU DAI **`jz-asoc-pcm`** (Ingenic PCM port controller), platform/DMA **`jz-asoc-pcm-dma`** (DMA type `0x20` = PCM0), codec DAI **`es9218-hifi`** / `es9218-codec` (or `cs43131-hifi` / `cs43131-codec`). **[O] High**
- The CPU DAI is a component registered by `jz_pcm_platfrom_probe` (`0x80409924`); the DMA/PCM ring driver is a separate ASoC platform driver registered by `jz_pcm_platform_probe` (`0x80405b5c`) using platform driver name **`jz-asoc-dma`** and id-table entries `jz-asoc-aic-dma`, `jz-asoc-pcm-dma`, `jz-asoc-dmic-dma`. **[O] High**
- **Format 53** is a vendor-private ALSA format entry in `pcm_formats` at `0x806cbdfc`: **width 16 bits, physical 16, little-endian, unsigned, silence pattern bytes `0x69,0x69`**. It is not in the standard `snd_pcm_format_name` table (which covers only formats `< 50`), so userspace must pass the raw number 53. **[O] High**
- Effective playback formats for device 1 on ES9218 units are `{S8, S16_LE, format 53}`; effective rates are `8000..384000` (vendor rate bits 1..14) because the ES9218 codec DAI rate mask `0x7ffe` intersects the CPU-DAI/platform masks; channels `1..2`. **[O] High**
- The machine `.hw_params` (`r3pro_hw_params`, `0x8040e5b0`) detects format 53 and programs the HBC3000 clock with **`rate << 5` (rate × 32)** instead of the raw ALSA rate. For DSD64/128/256 this maps ALSA `88200/176400/352800` to HBC table entries `2822400/5644800/11289600`. **[O] High** for the code; the rate choice in userspace is cross-checked by `k08-cs43131.md`.
- The PCM controller itself has **no dedicated DSD bit** in this driver: format 53 (width 16) is programmed identically to a 16-bit PCM stream (`OSS=1`, `TFTH=8`, DMA bus width 2 bytes, max burst 16). DSD differs in the machine/HBC clock and in platform-trigger buffer handling: on STOP/PAUSE the driver fills the whole ALSA ring with `0x69` for format 53 and **does not terminate the cyclic DMA** (it sets a deferred-stop flag in `prtd+0x50`; `close` later performs the deferred terminate). **[O] High**
- **Buffer constraints (platform `snd_pcm_hardware` at `0x805b8078`):** `buffer_bytes_max = 0x200000` (2 MiB), `period_bytes_min = 0x1000` (4 KiB), `period_bytes_max = 0x80000` (512 KiB), `periods_min = 4`, `periods_max = 512`, channels 1..2. `jz_pcm_new` preallocates `0x200000` bytes (min=max) of `SNDRV_DMA_TYPE_DEV` per substream. **[O] High**
- **DMA-engine cyclic limit:** `jz_dma_prep_dma_cyclic` rejects `periods >= desc_max`, and `desc_max = 0x80` (128 descriptors of 32 bytes in one coherent 4 KiB page). Usable periods therefore are at most **127** (descriptor ring writes `periods+1` entries), even though the ALSA hardware advertises `periods_max = 512`. **[O] High** (rejection + desc_max observed; consequence inferred)
- The PCM port's playback DMA is a cyclic JZ DMA channel of type `0x20` (PCM0), mapped to physical channel 5 on stock (boot log: `dma0chan2 ... phy id 5,type 0x20`); the DE has coherent descriptor buffers and 1-period link interrupts that call `jz_asoc_dma_callback` → `snd_pcm_period_elapsed`. **[O]/[I] High/Med**

## 2. Registration and topology

### 2.1 Platform devices and resources (ELF data)

| Object | ELF address | Fields / resources | Evidence |
|---|---|---|---|
| platform device `jz-asoc-pcm` | `0x8069afb0` | name ptr `0x80614e70` (`"jz-asoc-pcm"`), id `-1`; `num_resources=2` at `+0x198`, resources ptr `0x8069c2d8` | [O] High |
| PCM CPU-DAI resources | `0x8069c2d8` | res0 MEM `0x10071000..0x10071017`, flags `0x200`; res1 IRQ `0x30` (48), flags `0x400` | [O] High |
| platform device `jz-asoc-pcm-dma` | `0x8069b158` | name ptr `0x80614e7c` (`"jz-asoc-pcm-dma"`), id `-1`; `num_resources=1`, ptr `0x8069c318` | [O] High |
| PCM DMA resource | `0x8069c318` | IORESOURCE_DMA (`0x800`), start=end=`0x20` (32) → `GET_MAP_TYPE(0x20)` = JZDMA_REQ_PCM0 | [O] High |
| platform device `jz-asoc-aic` (device 0 sibling) | `0x8069b300` | name `"jz-asoc-aic"`, 2 resources at `0x8069c334` (MEM `0x10020000..0x1002009f`, IRQ `0x09`) | [O] High |
| platform device `jz-asoc-aic-dma` | `0x8069b4a8` | name `"jz-asoc-aic-dma"`, DMA resource start=`0x06` (I2S0) at `0x8069c36c` | [O] High |
| platform driver `jz-asoc-pcm` | `0x806d0ba0` | probe `0x80409924` (`jz_pcm_platfrom_probe`), remove `0x80408fc0`, driver.name `0x80614e70` | [O] High |
| platform driver `jz-asoc-dma` | `0x806d0920` | probe `0x80405b5c` (`jz_pcm_platform_probe`), remove `0x80405b24`, driver.name `0x8067969c` `"jz-asoc-dma"`, id_table ptr `0x806d0970` → `0x805b80b8` (entries `jz-asoc-aic-dma`, `jz-asoc-pcm-dma`, `jz-asoc-dmic-dma`) | [O] High |

- `jz_pcm_platfrom_probe` (`0x80409924`) allocates `0x34` bytes private `struct jz_pcm` (layout matches `asoc-pcm-v13.h`: dev, res_start, res_size, ioremap base at `+0xc`, clk `cgu_pcm` at `+0x10`, clk_gate `pcm` at `+0x14`, pcm_mode at `+0x18`, tx_dma_data at `+0x1c..+0x24`, rx_dma_data at `+0x28..+0x30`). It maps the 0x18-byte PCM register block non-cached, gets clocks `"pcm"`/`"cgu_pcm"` (`0x80614e78`, `0x806149c4`), creates sysfs `pcm_regs`, and calls `snd_soc_register_component(dev, component="jz-pcm" @0x805b8210, dai_driver @0x806d0c08, 1)`. **[O] High**
- `jz_pcm_platform_probe` (`0x80405b5c`) allocates `0xc` bytes (`struct jz_dma_pcm { dma_chan *chan[2]; int dma_type; }`), reads the DMA resource start with `lhu` (`0x80405ba8`) and stores it at `+8`, then calls `snd_soc_register_platform(dev, &jz_pcm_platform @0x806d09ac)`. **[O] High**
- `jz_pcm_platform` structure at `0x806d09ac`: `pcm_new = 0x80405dc8` (`jz_pcm_new`), `pcm_free = 0x80405d10` (`jz_pcm_free`), `ops = 0x806d0974`. `snd_pcm_ops` at `0x806d0974`: open `0x8040674c`, close `0x80406620`, ioctl `0x803dc1f8` (`snd_pcm_lib_ioctl`), hw_params `0x80406464`, hw_free `0x803dd2c0` (`snd_pcm_lib_free_pages`), prepare `0x80406400`, trigger `0x804060bc`, pointer `0x80405ab0`. **[O] High**

### 2.2 Cards and the device-1 DAI link

- ES9218 card `snd_soc_card` at `0x806dfd24`: name `"r3pro"` (`0x80612d60`), `dai_link` pointer at `+0x84` = `0x806dfecc`, `num_links` `+0x88` = 2, controls list `+0xac`=`0x805b8bec`, `num_controls` `+0xb0`=1. **[O] High**
- Device-1 DAI link (ES9218) at **`0x806dff1c`** (`r3pro-es9218-pcm`):
  - `name`/`stream_name` = `0x8067c4b0` `"r3pro-es9218-pcm"`
  - `cpu_dai_name` (+0x10) = `0x80614e70` `"jz-asoc-pcm"`
  - `codec_name` (+0x14) = `0x80613498` `"es9218-codec"`, `codec_dai_name` (+0x1c) = `0x806794b8` `"es9218-hifi"`
  - `platform_name` (+0x20) = `0x80614e7c` `"jz-asoc-pcm-dma"`
  - `ops` pointer (+0x48) = `0x806dff7c` (`snd_soc_ops`: hw_params `0x8040e5b0` at +8, trigger `0x8040eaac` at +0x14). **[O] High**
- Device-0 ES link (`0x806dfecc`, `r3pro-es9218-i2s`) has the same `ops` and `platform_name = "jz-asoc-aic-dma"` (`0x80614e98`), `cpu_dai_name = "jz-asoc-aic-i2s"` (`0x806796d0`). CS43131 card (`0x806df944`) has analogous links at `0x806dfb48` (I2S) and `0x806dfb98` (PCM, CPU `jz-asoc-pcm`, platform `jz-asoc-pcm-dma`, codec `cs43131-codec`/`cs43131-hifi`, ops `0x806dfbf8`). **[O] High**
- `r3pro_platform_probe` (`0x8040e69c`) rejects a unit when GPIO19 `dac_choice` is 1 (CS43131) with `-0x16` (-EINVAL); on GPIO19=0 it registers the ES9218 card. Boot log lines 310–317 show exactly `ingenic-r3pro-cs43131 probe ... failed with error -22` then `es9218-hifi <-> jz-asoc-aic-i2s` and `es9218-hifi <-> jz-asoc-pcm mapping ok`. **[O] High** (ELF + boot log; boot log is Jan-2023 build, same flow)

### 2.3 DMA engine platform (JZ DMA)

| Object | Address | Content | Confidence |
|---|---|---|---|
| platform device `jz-dma` | `0x8069be98` | name `0x80614ebc` `"jz-dma"`, id `-1`, `num_resources=5` at `+0x198`, resources ptr `0x8069c580`, platform_data ptr `0x8069c558` (via `dev.platform_data` at device `+0x68`) | [O] High |
| resources at `0x8069c580` | | res0 MEM `0x13420000..0x1342ffff` flags `0x200`; res1 `"irq"` = 0x12 (18); res2 `"pdmam"` = 0x45 (69); res3 `"mcu"` = 0xe8 (232); res4 `"irq_desc"` = 0x13 (19) | [O] High |
| platform_data `0x8069c558` | | `irq_base=0xe8`, `irq_end=0xec`, `map[8]` at `0x8069c560..0x8069c57c` = `{0x08,0x08,0x06,0x06,0x20,0x20,0x2e,0x00}` | [O] High |
| driver `jz-dma` | `0x806b6ad0` | name `0x806b6ae4` `"jz-dma"`, init `jzdma_module_init` `0x806f8f80`, probe `0x806f8fa8` | [O] High |
| IRQ handlers | | IRQ 18 `"irq"` → `jzdma_int_handler` `0x80232e24`; IRQ 19 `"irq_desc"` → `jzdma_link_int_handler` `0x80231f04` | [O] High (probe disasm + resource names) |

- `map[4]=0x20`, `map[5]=0x20`: physical channel 4 and 5 are both type `JZDMA_REQ_PCM0` (the engine adds `+1` for RX direction in the descriptor `DRT` field). Boot log: `dma dma0chan2: Channel 2 have been requested.(phy id 5,type 0x20 desc a2192000)`. **[O] High** for ELF map; boot log line is from the Jan-2023 unit and confirms channel 5 used for PCM playback.
- `jzdma_probe` sets each channel `iomem = master_iomem + id*0x20` (disasm `0x806f92e8..0x806f9300`: `i*0x20` added to `master->iomem`), so channel 5 registers are at `0x134200a0 + {CH_DSA..CH_DSD}`. **[O] High** (disasm) / [I] for physical channel 5 instance.
- Register offsets from `asoc-pcm-v13.h`/stock constants: `CH_DSA 0x00`, `CH_DTA 0x04`, `CH_DTC 0x08`, `CH_DRT 0x0c`, `CH_DCS 0x10`, `CH_DCM 0x14`, `CH_DDA 0x18`, `CH_DSD 0x1c`; master `DIRQP 0x1004`, `DDRS 0x100c`, `DESIRQP 0x1010`, `DIC 0x1014`, `DMACP 0x101c`, `DMAC 0x1000`, `DMCS 0x1030`. **[O] High** (source + stock disasm offsets).

## 3. Capabilities, formats and constraints

### 3.1 CPU DAI `jz_pcm` (`snd_soc_dai_driver` at `0x806d0c08`)

Component name `"jz-pcm"`; DAI driver name is zero (NULL) at `+0`; probe `0x80408e08` (returns 0); ops pointer at `+0x24` = `0x806d0c90` (`set_sysclk` stub `0x80408e00`, `set_fmt` `0x80408e30`, `startup` `0x804096ec`, `shutdown` `0x80409334`, `hw_params` `0x8040903c`, `trigger` `0x80409b8c`). **[O] High**

| DAI stream | formats (u64) | rates mask | channels | Evidence |
|---|---|---|---|---|
| capture (+0x28, `0x806d0c30`) | bits 0,2,53 = `S8,S16_LE,fmt53` (low word `0x5`, high `0x00200000`) | `0xfe` (bits 1..7 = 8000..48000) | 1..2 (`0x806d0c4c=1`, `0x806d0c50=2`) | [O] High |
| playback (+0x50, `0x806d0c58`) | same bits 0,2,53 | `0x1fffe` (bits 1..16 = 8000..768000; vendor numbering bit15=705600, bit16=768000) | 1..2 (`+0x1c=1`, `+0x20=2`) | [O] High |

- On ES9218 units the codec DAI playback formats are bits `{2,6,10,53}` (S16_LE,S24_LE,S32_LE,fmt53) and rates `0x7ffe` (bits 1..14 = 8000..384000); capture is all zero. Therefore **effective device-1 playback on ES9218 = formats `{S8,S16_LE,53}` ∩ `{S16,S24,S32,53}` → `{S8,S16_LE,53}`; rates `{8000..384000}`; channels 1..2; no capture substream**. **[O] High** (k07 report has codec DAI dump at `0x806d07f8..0x806d0820`; our ELF dump agrees).
- **No format/rate/channel validation is present in stock `jz_pcm_hw_params`** (unlike the SDK source): it calls `snd_pcm_format_width` and branches only on `width == 8`. Any restrictions come solely from ASoC DAI/hardware capability masks. **[O] High** (full disasm `0x8040903c..0x80409330`).

### 3.2 Vendor format 53

- `pcm_formats[]` table used by `snd_pcm_format_width` (`0x803dcc54`, entry size 12, base `0x806cbb80`) entry 53 at **`0x806cbdfc`**: bytes `10 10 01 00 69 69 00 00 00 00 00 00` → `width=16`, `phys=16`, `le=1`, `signd=0`, `silence={0x69,0x69}`. **[O] High**
- Standard named entries 48/49 are `DSD_U8`/`DSD_U16_LE` with width 8/16 and no silence pattern; entries 50–52 are zero; `snd_pcm_format_name` (`0x803d2cb8`) only accepts formats `< 0x32` (50) and returns `"Unknown"` for 53. Format 31 is also repurposed in this kernel as width 32, unsigned LE, silence `0x39 x4` (`0x806cbcf4`), possible second vendor format. **[O] High**
- Because format 53 width == 16, `snd_pcm_format_width(53)==16`; `jz_pcm_hw_params` therefore treats it as a 2-byte bus width (identical path to `S16_LE`). **[O] High**
- **Rate/data-rate caveat:** `r3pro_hw_params` multiplies the ALSA rate by 32 for format 53, and the HBC3000 table has exact entries at `2822400`, `5644800`, `11289600` (matching ALSA `88200`, `176400`, `352800`). `k08-cs43131.md` independently observed the CS43131 codec hw_params branching on `rate<<5` against those same three values. With a 16-bit ALSA frame, a 2-channel stream consumes `4 bytes/frame × rate`; at 88200 that is 352800 B/s, while a standard DSD64 stereo bitstream (2×2.8224 Mbit/s) is 705600 B/s. The static kernel does not explain this factor 2 (possibly DSD packing/FPGA clock semantics, or the userspace rate choice differs); see Open questions. **[O] High for table/width; [I] Low for how the factor is resolved.**
- DSD512 / 705600 Hz is excluded at the ALSA cap level on ES9218 (codec DAI rates `0x7ffe` has no bit 15/16); even if forced, `rate<<5 = 22579200` is above the last HBC table entry and would fall through to the last entry (`11289600`, DSD256 row). **[O] High / [I] High**

### 3.3 Platform ring hardware (`snd_pcm_hardware` at `0x805b8078`)

Decoded with the 3.10 `struct snd_pcm_hardware` layout (8-byte aligned `u64 formats`) and corroborated by the disassembly of `jz_pcm_open` (`snd_soc_set_runtime_hwparams` arg `0x805b8078`):

| Field | Offset | Value | Meaning |
|---|---|---|---|
| `info` | `0x00` | `0x000d0103` | bits 0 MMAP, 1 MMAP_VALID, 8 INTERLEAVED, 16 BLOCK_TRANSFER, 18 RESUME, 19 PAUSE |
| `formats` | `0x08` | `0x0020011000000055` | format bits `{0,2,4,6,36,40,53}` = S8,S16_LE,U16_LE,S24_LE,S20_3LE,S18_3LE,fmt53 (DAI intersect leaves S8,S16_LE,53) |
| `rates` | `0x10` | `0x0001fffe` | vendor bits 1..16 = 8000..768000 |
| `rate_min/max` | `0x14/0x18` | 0/0 | use mask |
| `channels_min/max` | `0x1c/0x20` | 1/2 | mono or stereo |
| `buffer_bytes_max` | `0x24` | `0x00200000` | 2 MiB |
| `period_bytes_min` | `0x28` | `0x00001000` | 4 KiB |
| `period_bytes_max` | `0x2c` | `0x00080000` | 512 KiB |
| `periods_min/max` | `0x30/0x34` | 4/512 | |
| `fifo_size` | `0x38` | 0 | unused |

Evidence: [O] High (data words + `jz_pcm_open` disasm).

- `jz_pcm_new` (`0x80405dc8`) loops substreams; for each existing substream it requests a DMA channel with capability mask bits `DMA_SLAVE|DMA_CYCLIC` (`0x400|0x800` bits set in local `dma_cap_mask_t`), filter `0x80405ad0`, filter arg `&jz_dma_pcm` (compares `chan->private` at chan+0x28 with `jz_dma_pcm.dma_type` at +8); then `snd_pcm_lib_preallocate_pages(substream, SNDRV_DMA_TYPE_DEV=2, chan->device->dev, size=0x200000, max=0x200000)` (`lui s6,0x20`, `lui a3,0x20`). **[O] High**
- ES9218 has only a playback substream (codec capture caps zero); boot log confirms exactly one PCM channel request (`phy id 5,type 0x20`). **[O]/[I] High**
- `snd_pcm_hw_constraint_integer(runtime, SNDRV_PCM_HW_PARAM_PERIODS=0xf)` is applied in `jz_pcm_open` (`0x804067d0`). **[O] High**
- `jz_pcm_new`/`jz_pcm_free` use `snd_pcm_lib_preallocate_free_for_all`; `jz_pcm_free` releases `chan[0]`/`chan[1]`. Field `jz_dma_pcm` layout from disasm: chan[0] at +0, chan[1] at +4, dma_type at +8. **[O] High**
- **Periods vs descriptor limit:** ALSA allows up to 512 periods (`snd_pcm_hardware`), but JZ DMA cyclic prep returns NULL when `periods >= desc_max`; `desc_max=0x80` (128), so `periods` must be ≤127 for playback. With `period_bytes_max=512 KiB` a 127-period buffer would exceed 2 MiB, so practical max periods for 2 MiB buffer is lower (`2 MiB/period_bytes`); this is an interaction/constraint worth exposing to userspace. **[O] High for limit; [I] High for consequence.**

## 4. Formats → PCM controller registers → DMA setup

All register writes in the CPU DAI go through `priv->vaddr_base` (`virt = ioremap(0x10071000, 0x18)`); register offsets from `asoc-pcm-v13.h`: `PCMCTL 0x00`, `PCMCFG 0x04`, `PCMDP 0x08`, `PCMINTC 0x0c`, `PCMINTS 0x10`, `PCMDIV 0x14`. **[O] High**

### 4.1 `jz_pcm_set_dai_fmt` (`0x80408e30`)

- Masks `fmt & 0xf000`; if equal `0x2000` it clears `PCMCFG.PCMMOD` (bit0 = 0, master), otherwise sets bit0 = 1 (slave per `asoc-pcm-v13.h`). `r3pro_hw_params` calls `snd_soc_dai_set_fmt(cpu_dai, 0x1001)` (I2S + codec master `CBM_CFM`), so the PCM port is configured **slave** (`PCMMOD=1`). **[O] High** (confirmed with ALSA `SNDRV_PCM_DAIFMT_CBM_CFM = 1<<12`; FPGA is clock master per k06).

### 4.2 `jz_pcm_hw_params` (`0x8040903c`, CPU DAI)

Order observed in disassembly:

1. Computes `fmt_width = snd_pcm_format_width(format)` by extracting the lowest set format bit from `params->masks[1]` (format mask at `params+0x24` for formats 0..31, `params+0x28` for 32..63). No validation of width/rate/channels.
2. `buswidth = (fmt_width == 8) ? 1 : 2`; `max_burst = 8 * buswidth` (16 for 16-bit).
3. `PCMCFG` (0x04): `|= 0x1` (PCMMOD slave). **[O] High**
4. `PCMCTL` (0x00): sets `0x80` (LSMP last-sample), `0x1` (PCMEN), `0x2` (CLKEN), `0x10` (FLUSH). **[O] High**
5. Playback:
   - `PCMCFG`: clear `OSS` (bit11), set it iff `fmt_width != 8`; set `TFTH` bits 4..1 = 8 (`0x10`) preserving bit0 and other bits. **[O] High**
   - `tx_dma_data` (`priv+0x1c`): `dma_addr = res_start + 8 = 0x10071008` (PCMDP), `buswidth` at `+0x20`, `max_burst` at `+0x24`; store pointer `priv+0x1c` to `dai->playback_dma_data` (dai+0x98). **[O] High**
6. Capture: `ISS` bit12 = (width!=8), `RFTH` bits 8..5 = 8 (`0x100`); `rx_dma_data` at `priv+0x28..0x30` stored to `dai+0x9c`. **[O] High**

For format 53: width=16 → `buswidth=2`, `max_burst=16`, `OSS=1`, `TFTH=8`, `dma_addr=0x10071008`. There is no separate DSD flag; it is indistinguishable from `S16_LE` at the PCM controller level. **[O] High**

### 4.3 Platform `jz_pcm_hw_params` (`0x80406464`)

- Gets `prtd = runtime->private_data` (`runtime+0xe4`), direction from `substream->stream` (0 playback): builds `struct dma_slave_config` on stack:
  - playback: `direction=DMA_MEM_TO_DEV` (1), `dst_addr = dma_params->dma_addr = 0x10071008`; capture: `direction=DMA_DEV_TO_MEM` (2), `src_addr = 0x10071008`.
  - `src_addr_width = dst_addr_width = dma_params->buswidth` (2 for format 53 / S16_LE; 1 for S8).
  - `src_maxburst = dst_maxburst = dma_params->max_burst` (16 for width 16; 8 for width 8).
- Calls `dmaengine_slave_config` via `chan->device->device_control(chan, DMA_SLAVE_CONFIG=3, &cfg)` (inc. `0x80232898` → sets `tx_dcm_def` to `0xa000 = DCM_SP_16|DCM_DP_16` for 2-byte bus, `0x5000` for 1-byte; stores config copy in `dmac->config` (chan+0xb4) and `CHFLG_SLAVE` flag). **[O] High**
- Computes `prtd->delayed_jiffies` at `prtd+0x4c` = `2 * period_size * HZ / rate` with HZ=100 (`mul v1,0x64,v0; divu ...; sll v0,a0,1`), using params interval `PERIOD_SIZE` at `params+0x140` (`.min`) and `RATE` at `params+0x128` (`.min`). **[O] High**
- Calls `snd_pcm_lib_malloc_pages(substream, params_buffer_bytes)`; `params_buffer_bytes` from interval `BUFFER_BYTES` at `params+0x17c`. Returns its result. **[O] High**

### 4.4 CPU DAI startup / trigger / shutdown

- `jz_pcm_startup` (`0x804096ec`):
  - if `pcm_mode (priv+0x18) == 0`: `clk_enable(priv->clk_gate "pcm")`, `PCMCFG &= ~(IMSBPOS 0x400 | OMSBPOS 0x200)` (normal MSB; note stock differs from SDK's `msb_one_shift`), then per-stream disable/clear:
  - playback: `PCMCTL` clear `ETDMA 0x100` and `ERPL 0x40`; `PCMINTS` clear `TUR 0x80`; `pcm_mode |= PCM_WRITE(2)`.
  - capture: `PCMCTL` clear `ERDMA 0x200`, `EREC 0x20`; `PCMINTS` clear `ROR 0x1`; `pcm_mode |= PCM_READ(1)`. **[O] High**
- `jz_pcm_trigger` (`0x80409b8c`, CPU DAI):
  - START(1)/PAUSE_RELEASE(4)/RESUME(6): if `prtd->stopped_pending != 0` return `-EPIPE` (`-0x20`); playback sets `PCMCTL |= ETDMA(0x100)|ERPL(0x40)`; capture sets `PCMCTL |= EREC(0x20)|ERDMA(0x200)`; returns 0.
  - STOP(0)/PAUSE_PUSH(3)/SUSPEND(5): loads `prtd->stopped_pending`, returns 0; **no register writes** in stock. **[O] High**
- `jz_pcm_shutdown` (`0x80409334`):
  - playback: if `PCMCTL & 0x100`: clear `ETDMA`, clear `PCMINTS.TUR`; then poll up to 1000 times with `udelay(1000)` waiting for `PCMINTS.TUR(0x80)` to read 0; clear `PCMCTL.ERPL(0x40)`; clear `PCMINTS.TUR` again.
  - capture analogous with `ERDMA 0x200`, `EREC 0x20`, `ROR 0x1`.
  - clears the corresponding `pcm_mode` bit; if `pcm_mode == 0`, clears `PCMCTL.PCMEN(0x1)|CLKEN(0x2)` and `clk_disable(clk_gate)`. **[O] High**

### 4.5 Machine `r3pro_hw_params` and DSD rate path (`0x8040e5b0`)

- Reads `card`/`cpu_dai` from `substream->private_data` (`rtd+0x4`, `rtd+0x57c`), extracts format from `params->masks[1]` (`params+0x24/0x28`), and XORs the computed format with `0x35` (53): if format == 53, `s0 = params_rate(params) << 5`; else `s0 = rate`. Rate is read from interval `RATE` at `params+0x128`. **[O] High**
- If the card has machine drvdata (`rtd->card` at `+0x4`; `card+0x194` nonzero), calls `hbc2500_set_spdif_mode(0)`, `hbc2500_set_samplerate(s0)`, busy-waits `11 × udelay(1000)` (~11 ms), and stores `s0` at `machine_priv+0x10`. **[O] High**
- Then calls `snd_soc_dai_set_fmt(cpu_dai, 0x1001)` and `snd_soc_dai_set_sysclk(cpu_dai, 1, s0, 0)`. For device 1 `jz_pcm_set_sysclk` is the stub `0x80408e00` returning 0; only `set_fmt` touches hardware (`PCMCFG.PCMMOD=1`). **[O] High**
- DSD table lookup in `hbc2500_set_samplerate` (`0x8040c448`): active codec type byte at `0x806dbc58` initializes to **3** (observed data byte `0x03`; `hbc3000_set_codec_type` not called from ES9218 path), table for type 3 at **`0x805b86b4`** (13 entries of `{u32 rate; u8 reg, xtal, mode, div}`); DSD entries:
  - index 10: `2822400` (0x2b1100), raw `[0,0,1,1]` → reg0, xtal0, mode1, div1
  - index 11: `5644800` (0x562200), raw `[0,0,0,0]`
  - index 12: `11289600` (0xac4400), raw `[0,0,3,4]`
  - Loop searches exact `rate`; on no match it falls out using the last entry (`11289600`, DSD256 row) — same fallback behavior as k06/verify-a describe. **[O] High** (see k06 §5 for full HBC word construction; stock `hbc2500_set_samplerate` builds 16-bit word from entry bytes + low `imode` bits and writes via `hbc3000_spi_write` between `hbc2500_stop`/`hbc2500_start`; logs via `printk`).
- On a CS43131 unit, the CS machine hw_params (`snd_hw_params` at `0x8040dbd0`, not `r3pro_hw_params`) also special-cases format 53; k08 covers the CS codec side. Device-1 CPU DAI/platform link is the same.

## 5. Trigger path, DSD idle/stop behaviour, callback, pointer

### 5.1 Platform trigger `jz_pcm_trigger` (`0x804060bc`)

`substream = a0`, `cmd = a1`; commands 0..6 dispatched by bitmasks `0x4a000000 << cmd` (START=1, PAUSE_RELEASE=4, RESUME=6) and `0x94000000 << cmd` (STOP=0, PAUSE_PUSH=3, SUSPEND=5); `cmd >= 7` returns `-EINVAL`. **[O] High**

**START/PAUSE_RELEASE/RESUME path (`0x8040617c`):**
- If `prtd->stopped_pending (prtd+0x10) != 0` → return `-EPIPE` (`-0x20`). (DECLARED in stock; same as SDK.)
- Clears `prtd->pos = 0` (`+0xc`).
- `direction = (substream->stream == 0) ? DMA_MEM_TO_DEV(1) : DMA_DEV_TO_MEM(2)`; `flags = DMA_CTRL_ACK (2)`; `context=NULL`.
- Calls `chan->device->device_prep_dma_cyclic(chan, runtime->dma_addr (runtime+0x240), buffer_bytes, period_bytes, direction, flags, NULL)`:
  - `buffer_bytes = runtime->buffer_size (runtime+0x4c) * runtime->frame_bits (runtime+0x58) >> 3`
  - `period_bytes = runtime->period_size (runtime+0x44) * frame_bits >> 3`
  - Device function offset in stock `dma_device` = `+0x60`.
- If returns NULL, dev_err and returns `-EINVAL` (`-0x16`).
- On success: sets `desc->callback = 0x80405f3c` (`jz_asoc_dma_callback`), `desc->callback_param = substream`, calls `desc->tx_submit` (0x80232b6c via descriptor ops), stores returned cookie at `prtd+8`, then calls `chan->device->device_issue_pending(chan)` (device op offset `+0x70`). Returns 0. **[O] High**

**STOP/PAUSE_PUSH/SUSPEND path (`0x80406290`, `0x804062d8`):**
1. Computes `buffer_bytes = buffer_size * frame_bits >> 3` and **memsets the whole ALSA DMA area** (`runtime->dma_area` at runtime+0x23c) with:
   - **`0x69` if `runtime->format (runtime+0x34) == 53`**
   - `0x00` otherwise.
   This is the kernel-side DSD idle-pattern fill; it occurs on every stop/pause/suspend trigger. **[O] High** (addresses `0x804062d8..0x80406304`).
2. If playback (`substream->stream == 0`) and `runtime->format == 53`:
   - sets `prtd+0x50 = 1`, returns 0 **without calling `dmaengine_terminate_all`** (cyclic DMA keeps running through the idle-filled buffer). **[O] High** (`0x80406314..0x80406348`).
3. Otherwise calls `chan->device->device_control(chan, DMA_TERMINATE_ALL=0, 0)` (device op `+0x68`):
   - `jzdma_control` returns `-EPIPE` when the channel was `CYCLIC_ACTIVE` (it clears `CYCLIC_ACTIVE` and `CH_DCM` bit0 first); if non-zero result, stock sets `prtd->stopped_cmd (prtd+0x14) = cmd`, `prtd->stopped_pending (prtd+0x10) = 1`, and queues delayed work at `prtd+0x18` with `prtd->delayed_jiffies` (`prtd+0x4c`) on CPU1 (`queue_delayed_work_on(1, ..., prtd+0x18, jiffies)`). **[O] High**
   - If `device_control` returns 0, returns 0 immediately.
4. Capture branch never takes the format-53 early exit; it always goes to terminate path. **[O] High**

### 5.2 Deferred stop (`dma_stop_watchdog` `0x80405c1c`)

Delayed work function (bound to work at `prtd+0x18`, timer function `0x80053f0`): decrements `prtd->stopped_pending` atomically; when it reaches 0, calls `device_control(chan, DMA_TERMINATE_ALL=0, 0)` (now `CYCLIC_ACTIVE` was cleared, so normal terminate runs) and then calls the CPU DAI `trigger(substream, prtd->stopped_cmd, cpu_dai)` if present (`cpu_dai->driver->ops->trigger`, ops offset layout observed at `0x80406020..0x8040604c`). **[O] High**

### 5.3 DMA callback `jz_asoc_dma_callback` (`0x80405f3c`)

- Data = `substream`; `prtd = runtime->private_data` (`runtime+0xe4`); calls `chan->device->get_current_trans_addr(chan, NULL, NULL, direction)` with `direction = stream==0 ? DMA_MEM_TO_DEV(1) : DMA_DEV_TO_MEM(2)` (device op at `+0x38`). **[O] High**
- Atomically decrements `prtd+0x10` (`stopped_pending`); if the decrement yields 0 (`old == 1`), takes stop-real path:
  - `cancel_delayed_work(prtd+0x18)`, `device_control(chan, DMA_TERMINATE_ALL=0, 0)`, then calls `cpu_dai->driver->ops->trigger(substream, prtd->stopped_cmd, cpu_dai)`; returns. **[O] High**
- Otherwise:
  - playback: computes `pos = (dma_addr_returned - runtime->dma_addr)`, aligns down to `period_bytes = runtime->period_size * runtime->frame_bits / 8`; if `pos != prtd->pos (prtd+0xc)`, stores `pos` and calls `snd_pcm_period_elapsed(substream)`.
  - capture: raw `pos = addr - runtime->dma_addr`, same change check → `snd_pcm_period_elapsed`. **[O] High**

### 5.4 Other platform ops

- `jz_pcm_open` (`0x8040674c`): set runtime hwparams `0x805b8078`; constrain PERIODS integer; alloc `prtd` (fields through `+0x7c`), init delayed_work (`+0x18`, func `0x80405c1c`), timer fn `0x80053f0`; tries to open debug file `"/tmp/replayd1s0.pcm"` / `record...` (`sprintf "%s/%sd%is%i.pcm"`, `/tmp` string at `0x80679668`), stores file at `+0x5c`, file_name at `+0x6c`, `dev_warn "open debug %s success (Poor performance)"`, inits `debug_work` at `+0x70` (func `0x80406974`); stores `prtd` at `runtime->private_data (runtime+0xe4)`. **[O] High**
- `jz_pcm_prepare` (`0x80406400`): while `prtd+0x10 != 0` logs and `msleep(10)` (waits for deferred DMA stop); returns 0. **[O] High**
- `jz_pcm_close` (`0x80406620`): if `prtd+0x50 != 0`, calls `device_control(chan, DMA_TERMINATE_ALL=0, 0)`; if that returns nonzero queues delayed work with `stopped_cmd=0`, `stopped_pending=1`, delay `prtd+0x4c`; clears `prtd+0x50=0`; then `flush_delayed_work(prtd+0x18)`, clears `runtime+0xe4=0`, closes debug file/flushes work, frees `file_name`/prtd. **[O] High**
- `jz_pcm_pointer` (`0x80405ab0`): returns `((prtd->pos << 3) / runtime->frame_bits)` frames; `pos` is updated only by the DMA callback, not a direct MMIO read at pointer time. **[O] High**
- Machine `r3pro_trigger` (`0x8040eaac`): START/RESUME/PAUSE_RELEASE call `r3pro_queue_mute_work(card, 0)`; STOP calls `r3pro_queue_mute_work(card, 1)`; other commands ignore; it logs via printk and returns 0; called after codec/platform/CPU-DAI trigger in stock `soc_pcm_trigger` (`0x803ff450`: codec_dai -> platform -> cpu_dai -> machine ops). **[O] High** (see k07 for mute work details)

## 6. JZ DMA engine and descriptor format (`jz-dma`)

### 6.1 Channel/descriptor structures and allocation

- `struct jzdma_channel` stride **0xc8** (disasm `jzdma_int_handler` loop `mul ... 0xc8`, channel array at `master+0xe8`); methods take `struct dma_chan *chan` = `dmac+8`.
  - `desc` pointer at chan+0x94 (`dmac+0x9c`), `desc_phys` at chan+0x98 (`dmac+0xa0`), `desc_nr` u16 at chan+0x9c (`dmac+0xa4`), `desc_max` u16 at chan+0x9e (`dmac+0xa6`), `status` at chan+0x8e, `flags` at chan+0x8c, `cyclic` at chan+0xaa, `tx_dcm_def` at chan+0xac, `rx_dcm_def` at chan+0xb0, `config` at chan+0xb4, `iomem` at chan+0xb8, `master` at chan+0xbc, `dcs_saved` at dmac+0x98, tasklet at dmac+0x5c (chan+0x54), tx_desc at chan+0x30. **[O] High** (cross-checked against `jz_dma_v13.c` layout + disasm)
- `jzdma_alloc_chan_resources` (`0x80232bf8`): `dma_alloc_coherent(dev, PAGE_SIZE=0x1000, &desc_phys, GFP)`; virtual result stored at chan+0x94, physical at chan+0x98; `desc_max = 0x80` (128 entries × 32 bytes); `dma_async_tx_descriptor_init(chan+0x30, chan)`; `tx_submit = 0x80232b6c`. **[O] High**
- Descriptor `struct dma_desc` (32 bytes = 8 words): `dcm` @0, `dsa` @4, `dta` @8, `dtc` @0xc, `sd` @0x10, `drt` @0x14, `reserved[2]` @0x18..0x1c. **[O] High** (source + stock writes: `sw a1,4(v0)` dsa, `sw t2,8(v0)` dta, `sw ...0` dcm, `sw ...0xc` dtc, `sw ...0x14` drt)
- `jzdma_control` (`0x80232898`):
  - `DMA_TERMINATE_ALL=0`: if `signed short (chan+0xaa) < 0` (bit15 `CYCLIC_ACTIVE` set): clear `chan+0xaa`, atomically clear bit0 (`DCM_LINK`) in `CH_DCM (iomem+0x14)`, return `-EPIPE (-0x20)`. Else: status=0, desc_nr=0, residue = `CH_DTC * get_current_tsz(CH_DCM)`, write `0` to `CH_DCS (iomem+0x10)`, return 0. **[O] High**
  - `DMA_SLAVE_CONFIG=3`: validates nonzero `src/dst_addr_width`, `src/dst_maxburst`, and src/dst_addr; sets `tx_dcm_def` (chan+0xac) from `dst_addr_width`: 1 byte → `0x5000` (`DCM_SP_8|DCM_DP_8`), 2 bytes → `0xa000` (`DCM_SP_16|DCM_DP_16`); `rx_dcm_def` from `src_addr_width`; sets `CHFLG_SLAVE` bit0 at chan+0x8c; copies 0x24-byte `dma_slave_config` to chan+0xb4 (allocates if null). Extra channel-1 NEMC checks exist (not relevant to PCM channel 5). **[O] High**
- `jzdma_tx_submit` (`0x80232b6c`): if status != 2 (PREPED) return -EINVAL; spin_lock(chan+0x7c); cookie = chan+4 +1 (wrap negative→1); store cookie at `chan+4` (chan cookie) and at `chan+0x30` (tx_desc.cookie); status=1 (SUBED); residue=-1. Returns cookie. **[O] High**
- `jzdma_issue_pending` (`0x80232fd8`): if status != SUBED(1) return; sets status=RUNNING(3); last descriptor = `desc + (desc_nr-1)*32`; clears `DCM_LINK` (bit0) and sets `DCM_TIE` (bit1) in its `dcm`; if `cyclic & CYCLIC_POSSIBLE(0x4000)` and `tx_desc.callback` exist → `cyclic = CYCLIC_ACTIVE(0x8000)`, else 0; if `id != 1`: writes `desc_phys (chan+0x98)` to `CH_DDA` (master iomem+0x18) and writes `1 << id` to master `DDRS` (`0x100c`); atomically sets bit0 (`CTE`) in `CH_DCS`. **[O] High**

### 6.2 `jzdma_prep_dma_cyclic` (`0x80231be0`)

Observed disassembly matches the source logic with stock offsets:

- `periods = buf_len / period_len` (`divu` at entry, `a2`); `desc = chan+0x94` (pointer), `desc_nr` initially zeroed (chan+0x9c).
- `direction` from stack arg (`t5`), derived into base DCM: MEM_TO_DEV → `DCM_SAI (0x800000)`; DEV_TO_MEM → `DCM_DAI (0x400000)`; OR with `tx_dcm_def` (chan+0xac) / `rx_dcm_def` (chan+0xb0) and `DCM_TIE|DCM_LINK` (`0x3`). For 2-byte PCM playback: base `0x800000 | 0xa000 | 0x3 = 0x80a003` plus TSZ bits. **[O] High**
- If `periods >= desc_max` (chan+0x9e, 128) returns NULL (0). **[O] High**
- Loop `i = 0 .. periods` inclusive (loop condition at `0x80231db0` is `i <= periods`):
  - `desc_i = desc + i*32` (desc_nr increments each iteration).
  - Computes `tsz` via `get_max_tsz(dma_addr | period_len | max_burst, &dcm)`: `dcm_tsz[7]={1,2,0,0,3,4,5}`, chooses largest power-of-two ≤ maxburst etc and sets `dcm[10:8]` (`DCM_TSZ`) to table encoding; `cnt = period_len / tsz` (for aligned 16-byte case, tsz=16, cnt=period_len/16). **[O] High / [I] for typical values**
  - Playback: `dsa = dma_addr` (advancing by `period_len` each iteration), `dta = config->dst_addr` (`0x10071008`), `drt = dmac->type` (`0x20`). Capture: `dsa = config->src_addr`, `dta = dma_addr`, `drt = dmac->type + 1` (`0x21`). **[O] High**
  - `dcm_i = dcm`; `dtc_i = (((desc pointer >> 4) << 24) + cnt)` for normal/next descriptor, but for `i == periods-1` the high byte uses `desc[0]` (`(desc_base>>4)<<24`), forming the cyclic link back to descriptor 0. Note addresses used in `dtc` are the descriptor **virtual** pointer high nibble (same formula as reference source); `CH_DDA` uses `desc_phys` at issue time. **[O] High**
- After loop writes `0x40000000` (`1<<30`, 8-word descriptor mode) to `CH_DCS` (iomem+0x10), clears `DMA_CTRL_ACK` in tx_desc flags, sets `cyclic = CYCLIC_POSSIBLE (0x4000)` at chan+0xaa, `status = STAT_PREPED (2)` at chan+0x8e, returns `&tx_desc` (chan+0x30). **[O] High**
- `jzdma_prep_slave_sg`/`memcpy`/`add_desc` also exist; not used by the PCM path (platform trigger uses only cyclic). **[O] High**

### 6.3 Interrupt handlers and current address

- `jzdma_int_handler` (`0x80232e24`, IRQ 18 "irq"): reads `DIRQP` (`master iomem+0x1004`); for each channel bit i: reads `CH_DCS` (iomem+0x10), stores in `dmac->dcs_saved` (dmac+0x98 / chan+0x90), writes 0 to `CH_DCS`; if `status == RUNNING(3)` schedules tasklet at dmac+0x5c (chan+0x54); after loop clears `DMAC` bits except HLT/AR and writes 0 to `DIRQP`. **[O] High**
- `jzdma_link_int_handler` (`0x80231f04`, IRQ 19 "irq_desc"): reads `DESIRQP` (master iomem+0x1010); for each pending channel, if status == RUNNING and `cyclic & CYCLIC_ACTIVE` (bit15 at chan+0xaa), calls `tx_desc.callback(tx_desc.callback_param)`; clears `DIC` (master iomem+0x1014) bits with `readl(DIC) & ~pending`. This is the per-period link callback into `jz_asoc_dma_callback` during cyclic playback. **[O] High**
- `jzdma_chan_tasklet` (`0x80232cc8`): reads `dcs_saved`; logs `DCS_AR (bit4)` / `DCS_HLT (bit2)` as notices; spin_lock(chan+0x7c); if `DCS_TT (bit3)` updates last_good; if not `CYCLIC_ACTIVE` (signed short chan+0xaa >=0) sets status=STOPED and desc_nr=0; unlocks; calls `tx_desc.callback` if set. **[O] High**
- `jzdma_get_current_trans_addr` (`0x80232f20`): returns 0 when status STOPED(0) or PREPED(2); for `DMA_MEM_TO_DEV(1)` returns `readl(iomem+CH_DSA=0)` (and optionally DTA=4); for `DMA_DEV_TO_MEM(2)` returns `CH_DTA=4` (and optionally DSA=0). Called by `jz_asoc_dma_callback` for position reporting. **[O] High**
- `jzdma_tx_status` (`0x80231e08`) computes residue from `CH_DTC * get_current_tsz(CH_DCM)` when `residue == -1`; not used by PCM path directly. **[O] High**

### 6.4 DMA channel request for device 1

- `jz_pcm_new`: mask includes `DMA_SLAVE|DMA_CYCLIC`; filter `0x80405ad0` returns `(chan->private == jz_dma_pcm->dma_type)`. `chan->private` is initialized in `jzdma_probe` from `map[i]` (`GET_MAP_TYPE`), so both physical channels 4 and 5 match type `0x20`. On the boot log, channel 2 (engine `chan_id=2`) was assigned physical id **5** and type `0x20`, with coherent descriptor buffer at `0xa2192000` (PAGE_SIZE allocation). **[O]/[I] High** (source+ELF map; boot log runtime line from Jan-2023 build)
- Since the ES9218 codec exposes no capture substream, only one PCM channel is requested at card registration; `chan[0]` is used for playback (substream index stream 0), `chan[1]` would be used if a capture substream existed. **[I] High**

## 7. End-to-end DSD native path (static reconstruction)

1. Userspace opens card 0 device 1 (playback) and passes `hw_params` with format bit 53 (raw ioctl; tinyalsa cannot name it), 2 channels, and an ALSA rate among the effective codec DAI mask (`8000..384000`; DSD64/128/256 expected `88200/176400/352800` per `audio.md`/`k08`). **[O] High for caps/format; [I]/Med for chosen rate mapping**
2. `r3pro_hw_params` sees format 53, computes `rate*32`, calls `hbc2500_set_spdif_mode(0)` + `hbc2500_set_samplerate(rate*32)` (selects HBC clock table entry 2822400/5644800/11289600 on type-3 table), waits ~11 ms, then `snd_soc_dai_set_fmt(cpu_dai, 0x1001)` → `jz_pcm_set_dai_fmt` sets `PCMCFG.PCMMOD=1` (slave; FPGA master). **[O] High**
3. `jz_pcm_hw_params` (CPU DAI) sees width 16 (format 53), programs `PCMCFG` OSS=1/TFTH=8, `PCMCTL` LSMP/PCMEN/CLKEN/FLUSH, fills `tx_dma_data={dma_addr=0x10071008 (PCMDP), buswidth=2, max_burst=16}` at `jz_pcm+0x1c` and exposes it via `dai->playback_dma_data`. **[O] High**
4. Platform `hw_params` copies those into `dma_slave_config` (direction MEM_TO_DEV, dst=0x10071008, widths=2, maxburst=16), `jzdma_control` records `tx_dcm_def=0xa000`, computes delayed-stop jiffies `2*period_size*100/rate`, and allocates the ALSA ring pages. **[O] High**
5. Trigger START: platform `jz_pcm_trigger` calls `jzdma_prep_dma_cyclic` over the ALSA ring (`buffer_bytes`, `period_bytes`); the engine fills `periods+1` descriptors (requires periods<128) with DCM `0x80a003 | TSZ`, DSA advancing ring address, DTA=0x10071008, DRT=0x20; links descriptors cyclically; sets `CYCLIC_POSSIBLE`; assigns callback; submits (`SUBED`) and calls `issue_pending` which programs `CH_DDA=desc_phys`, `DDRS=1<<5`, `CH_DCS.CTE=1`, `CYCLIC_ACTIVE` if cyclic. CPU-DAI trigger then sets `PCMCTL.ETDMA|ERPL`. **[O] High**
6. Each period/descriptor link interrupts on IRQ 19 (`jzdma_link_int_handler`) → `jz_asoc_dma_callback` → `get_current_trans_addr` reads `CH_DSA` → aligns to period → `snd_pcm_period_elapsed`. (IRQ 18 `jzdma_int_handler`/tasklet also invokes the descriptor callback for channel status/DCS_TT handling.) **[O] High**
7. On STOP/PAUSE/SUSPEND: platform trigger memsets the **entire ring** with `0x69` for format 53 (DSD idle pattern); for playback format 53 it sets `prtd+0x50=1`, returns 0 and leaves cyclic DMA running (keeps idle pattern flowing); normal PCM instead goes through `DMA_TERMINATE_ALL` → `-EPIPE` due to `CYCLIC_ACTIVE` → `stopped_pending=1` + delayed work `prtd->delayed_jiffies` → `dma_stop_watchdog` terminates and calls CPU-DAI trigger(STOP). `jz_pcm_prepare` blocks while `stopped_pending != 0`. **[O] High**
8. `close`: if `prtd+0x50 != 0` (DSD early-stop case), it issues `DMA_TERMINATE_ALL`, sets `stopped_cmd=0`/`stopped_pending=1` and queues deferred work if still cyclic-active, clears `0x50`, `flush_delayed_work`, then releases the substream. CPU-DAI `shutdown` disables ETDMA/ERPL, waits for TUR clear (up to 1 s), clears PCMEN/CLKEN and disables the `pcm` clock gate when no stream mode remains. **[O] High**

## 8. Differences from the reference Ingenic SDK source (stock 2.2 specifics)

All below are **[O] High** from disassembly unless noted:
- Stock `jz_pcm_hw_params` has **no** format/channel/rate validity check and accepts any format in DAI hw_params; format handled only by width (`width==8` vs else). SDK rejected non-S8/S16, non-mono, non-8k.
- Stock DAI caps: playback/capture formats include custom format 53; playback rates up to vendor bit16 (`0x1fffe`) vs SDK 8000..192000; capture rates `0xfe`; channels 1..2.
- Stock platform hardware: 2 MiB buffer, 4 KiB/512 KiB period bounds, periods 4..512, info flags include MMAP_VALID/RESUME/PAUSE; SDK 32 KiB buffer, different period limits, periods 4..64.
- Stock `jz_pcm_startup` clears `IMSBPOS/OMSBPOS` (normal MSB) whereas SDK sets one-bit shift; stock `hw_params` sets PCMEN/CLKEN/FLUSH/LSMP (SDK startup did).
- Stock `jz_pcm_shutdown` performs the stream stop/wait (poll TUR/ROR up to 1000×1ms) and disables PCMEN/CLKEN; stock CPU-DAI trigger STOP is a no-op and only START sets DMA enable bits. SDK stopped in DAI trigger.
- Stock platform trigger on stop memset-fills the ring with `0x69` for format 53 vs `0x00`; and has the `prtd+0x50` DSD early-return path. SDK has optional zero-memset config and no 0x69 / format-53 branch.
- Stock `jz_pcm_open` attempts to create a debug PCM file at `/tmp/replayd1s0.pcm` (format `%s/%sd%is%i.pcm`, `/tmp`) and warns on success; SDK same but path `/data` under CONFIG_ANDROID or `/tmp`.
- Stock JZ DMA channel layout stride `0xc8` and fields offsets match mostly the newer kernel-hx layout, but stock `jz_dma_prep_dma_cyclic` and `jzdma_control` include local changes (seen in disasm; e.g., `dtc` uses descriptor pointer, `CH_DCS=0x40000000` on prep); reference source used for structure/field semantics, always confirmed against disasm.

## 9. Open questions / suggested verification

1. **Format-53 width vs DSD data rate (High priority):** kernel table says width=16 and machine multiplies rate by 32; ALSA rate candidates from `k08`/`audio.md` are 88200/176400/352800. At 16-bit stereo frames, 88200 gives 352800 B/s, half of standard DSD64 stereo byte rate (705600 B/s). Possibilities: (a) DSD data is packed differently by the player/FPGA (16-bit sample semantics, or the usable DSD rates are actually 176400/352800 and the “DSD128/256” labels in k08 are clock-value labels), or (b) a stock/heritage quirk. Verify with a real `cat /proc/asound/card0/pcm1p/sub0/hw_params` during DSD64/128/256 playback (read-only on device by owner) and by checking `hiby_player` hw_params construction (p35/p36 agents). This report keeps the static facts separate from the mapping inference.
2. **DSD256 feasibility with rate mask 0x7ffe** (max 384000): if userspace opens 16-bit format 53 at 705600, the codec DAI rejects it; if the player uses 352800 for DSD256, HBC gets 11289600. Need confirm the exact rate userspace passes for each DSD tier; a forced 705600 would fall through HBC's table to the last entry (11289600), not 22579200.
3. **`prtd+0x50` semantics:** observed set on stop only for playback+format53, consumed in `jz_pcm_close`; whether it is “DSD keep-clock/idle” and whether stock ALSA ever triggers START again without close (which could leave the flag set) should be checked from player trigger sequence/hardware.
4. **Physical channel choice 4 vs 5:** both `map[4]` and `map[5]` are type `0x20`; boot log shows phy id 5 used for PCM playback on the logged unit. Whether the other channel is reserved for capture/other driver, and why channel 4 was not selected first, is not resolved statically (could depend on channel list order/earlier reservations).
5. **Format 31 / U16_LE advertisement:** platform hardware advertises U16_LE (bit4) and format31 table entry exists; DAI masks exclude them for device 1. Verify whether these are dead vendor leftovers or used by another PCM (e.g., DMIC/other codec).
6. **DSD mode in HBC/codec:** PCM controller and DAI only see 16-bit; ES9218 codec has no DSD-specific DAI ops/register path (`k07`), only HBC clock table rate/mode and FPGA pins can distinguish DSD. Confirm whether HBC low `imode` bits (3/7) encode DSD vs PCM and what DSD signal lines the PCM port drives (requires k06/hardware/bitstream analysis; see k06 §6 open questions).
7. **DMA link regressions vs SDK:** exact effect of `desc->dtc` high-byte computed from virtual descriptor pointer (not `desc_phys`) and `CH_DDA` from `desc_phys`; likely works because coherent buffer address bits align, but worth noting if porting/allocating descriptors differently.
8. **`periods_max=512` vs descriptor max 128:** any userspace requesting `periods >= 128` will fail at trigger (`-EINVAL`); verify whether HiBy player/tierce uses 4 or 8 periods (tierce uses 4/8, so unaffected).

## 10. Confidence summary

| Finding | Confidence | Basis |
|---|---|---|
| Device-1 topology `jz-asoc-pcm` + `jz-asoc-pcm-dma` + `es9218/cs43131` link | High | ELF data/strings/platform devices/drivers/disasm |
| Format 53 = width16, unsigned LE, silence 0x6969; unnamed | High | `pcm_formats` table `0x806cbdfc`, `snd_pcm_format_width` `0x803dcc54`, `snd_pcm_format_name` `0x803d2cb8` |
| DAI caps and effective format/rate/channel constraints | High | ELF `0x806d0c08..`, ES codec DAI `0x806d07f8..`; cross-check k07 |
| Hardware buffer/period limits (2 MiB, 4K/512K, 4..512 periods) | High | `0x805b8078` data + prealloc disasm `0x80405dc8` |
| Cyclic descriptor count limit (periods < 128) | High | `jzdma_prep_dma_cyclic` `0x80231be0`, `desc_max=0x80` `0x80232bf4` |
| Machine format-53 rate ×32 and HBC table DSD entries | High | `0x8040e5b0`, `0x8040c448`, table `0x805b86b4`; cross-check k06/k08 |
| PCM controller programming for format53 (identical to S16_LE) | High | `0x8040903c`, `0x80408e30` |
| DSD idle fill 0x69 + early-stop flag `prtd+0x50` | High | `0x804062d8..0x80406348`, `0x80406664..0x804066dc` |
| DMA channel type 0x20 / physical channel 5 / IRQ 18/19 mapping | High/Med | ELF map+resources+probe disasm; boot log from Jan-2023 unit |
| Descriptor layout/fields, cyclic ring, issue_pending, callbacks | High | `jzdma_*` disasm + reference source |
| Exact DSD rate userspace mapping / width-vs-bitrate reconciliation | Low/Open | Static contradiction noted; needs runtime/player evidence |
