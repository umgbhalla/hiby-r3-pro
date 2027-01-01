# k04-aic-i2s — Ingenic AIC/I2S (`jz-asoc-aic`) static RE

Role: `k04-aic-i2s`. Date: 2027-01-01. Stock firmware 2.2 kernel only; **no device, emulator or hardware was used**.

## 0. Inputs, labels and method

| Input | Path | Use |
|---|---|---|
| Kernel ELF (stock 2.2) | `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` | Primary evidence: `rizin` MIPS32 LE disassembly + `python3 -I` reads of ELF symbols/data. Kernel vaddrs; base `0x80010000`; loaded segment file offset = vaddr-`0x80010000`+`0x124`; addresses >=`0x8072c004` are BSS (no file bytes). |
| Stock rootfs | `firmware/firmware/v2.2-mirror-extracted/` | Not needed for kernel-side register path; no new userspace AIC evidence found. |
| Dumps | `dumps/2027-01-01-stock/` | Not needed; kernel ELF is stock 2.2 (audio.md). |
| SDK reference (NOT stock source) | `third_party/audio/kernel-hx/sound/soc/ingenic/asoc-v13/{asoc-i2s-v13.c,asoc-aic-v13.h}`, `.../asoc-v12/asoc-aic-v12.c`, `arch/mips/xburst/soc-x1000/common/{platform.c,clk/clk_softclk.c,clk/clk_cgu_audio.c}` | Used only to name bitfields/struct fields and to identify where stock binary **differs**. All stock behaviour claims below come from the ELF unless marked `source-ref`. |
| Boot log (Saber 2022) | `third_party/hw/rockbox/boot_log.txt` lines 292–294, 315–319 | Corroborates probe messages and ALSA mapping. |

Labels: **observed** = read from stock ELF bytes/disassembly/data or boot log; **source-ref** = SDK tree used as reference, not stock; **inferred** = reasoning from observed evidence; **documented** = prior docs (`docs/research/audio.md`).

---

## 1. Executive summary (high confidence)

1. **AIC core**: platform device `jz-asoc-aic` at `0x8069b300`, resources in table `0x8069c334`: MMIO **`0x10020000`..`0x1002009f`** (size `0xa0`, flags `0x200`), IRQ **9** (`IRQ_AIC0`; flags `0x410` = IRQ|SHAREABLE). Probe `jz_aic_probe`@`0x80406af0` maps it, takes clocks `"aic"` (gate) and `"cgu_i2s"` (audio clock), sets `cgu_i2s` to **24,000,000 Hz** (`0x16e3600`) at probe, requests the threaded IRQ, and creates child platform devices `jz-asoc-aic-i2s` and `jz-asoc-aic-spdif` with `pdata.dma_base = 0x10020000`. [observed]
2. **I2S DAI**: platform driver `jz-asoc-aic-i2s`@`0x806d0a60`, component name `"jz-i2s"` (`0x805b8154` → `0x80679b04`), DAI driver struct @`0x806d0ac8`, ops @`0x806d0b50`. **Formats (both playback and capture)**: `S8 | S16_LE | S24_LE | S20_3LE | S18_3LE` (`0x11000000045`). **Rate mask `0x1fefe`** on both: 8k, 11.025k, 16k, 22.05k, 32k, 44.1k, 48k, 88.2k, 96k, 176.4k, 192k, 352.8k, 384k, 705.6k, 768k; **64 kHz and 5.512 kHz absent**. Playback channels 1..2, capture 2..2. [observed]
3. **Master/slave**: DAI format setter @`0x80407410` sets AICFR.BCKD (bit2) and AICFR.SYNCD (bit1) to outputs only when `(fmt & 0xf000)==0x2000`, otherwise to inputs (SoC I2S slave). The stock machine driver `r3pro_hw_params`@`0x8040e5b0` calls `snd_soc_dai_set_fmt(cpu_dai, 0x1001)` and `snd_soc_dai_set_sysclk(cpu_dai, 1, eff_rate, 0)`. `0x1001` therefore selects **I2S format (AMSL=0) and AIC slave (BCLK/SYNC inputs)**, and `set_sysclk` selects **external codec (ICDC=0), sysclk input (SYSCLKD=1)**, and sets `cgu_i2s` to `eff_rate`. This agrees with audio.md that the HBC3000 FPGA is clock master. [observed]
4. **Stock differences from SDK source** (important if using SDK as a guide): `jz_i2s_probe` is a debug-only stub (no register writes); DAI rate mask adds 352.8/384/705.6/768 kHz bits; playback TFTH is `(trigger/2)-1 = 15` (not 16); start-of-play FIFO prefill count is width-dependent (`8/16/18/20/24`, not fixed 32); playback startup clears `I2SCR.RFIRST` (L-first) instead of setting R-first; startup clears `SPCTRL` bit10; stop-trigger polling loops use `udelay(1000)` and re-clear the status flag; hw_params accepts formats through mask and channels <=2 as source.
5. **Registers**: AIC register map is the standard Ingenic v13 map (`AICFR 0x00`, `AICCR 0x04`, `I2SCR 0x10`, `AICSR 0x14`, `I2SSR 0x1c`, `I2SDIV 0x30`, `AICDR 0x34`; SPDIF block `0x80..0x94`). The I2S path touches AICFR, AICCR, I2SCR, AICSR, I2SDIV, AICDR and SPCTRL bit10. See §6 for exact bit operations.
6. **Debugfs/sysfs**: `jz_i2s_regs_show`@`0x80407290` (attribute `i2s_regs`, mode 0444, at `0x806d0ab4`) dumps AICFR/CR/I2SCR/SR/I2SSR/I2SDIV/DR, plus direct reads of **`0xb0000060`** (CPM I2SCDR) and **`0xb0020014`** (AICSR KSEG1 alias).

---

## 2. Symbols / addresses used

| Symbol / object | Address | Evidence / note |
|---|---:|---|
| `jz_aic_probe` | `0x80406af0` | platform `.probe` at `0x806d0a00`; allocates `0x58` bytes |
| `jz_aic_remove` | `0x80406a50` | platform `.remove` |
| `jz_aic_suspend` / `jz_aic_resume` | `0x80407028` / `0x80406ab4` | platform `.suspend`/`.resume` |
| `jz_asoc_aic_init` / `exit` | `0x80406a30` / `0x80406a10` | registers `0x806d0a00` |
| `aic_work_mode_str` | `0x8040711c` | 1 i2s, 2 spdif, 3 ac97, default no mode |
| `aic_set_work_mode` | `0x80407164` | spinlock at jz_aic+0x30; mode field +0x40 |
| `aic_set_rate` | `0x804071f4` | calls `cgu_audio_set_aic_mode`, `clk_set_rate` |
| `jz_aic_irq_handler` / `jz_aic_irq_thread` | `0x80407064` / `0x80406e34` | threaded IRQ |
| `jz_i2s_platfrom_probe` / `remove` | `0x80408c4c` / `0x80407810` | platform driver `0x806d0a60` |
| `jz_i2s_init` / `exit` | `0x80408d9c` / `0x80407270` | `platform_driver_register(0x806d0a60)` |
| `jz_i2s_probe` | `0x80408dbc` | DAI `.probe`; **stub** (debug print only) |
| `jz_set_dai_fmt` | `0x80407410` | ops +0x0c |
| `jz_set_clkdiv` | `0x804076c8` | ops +0x08 |
| `jz_set_sysclk` | `0x80408ac0` | ops +0x00 |
| `jz_i2s_startup` | `0x80408684` | ops +0x24 |
| `jz_i2s_shutdown` | `0x80408580` | ops +0x28 |
| `jz_i2s_hw_params` | `0x80408104` | ops +0x2c |
| `jz_i2s_trigger` | `0x80407858` | ops +0x38; includes inlined start/stop substream |
| `jz_i2s_regs_show` | `0x80407290` | sysfs show |
| `jz_i2s_dai` | `0x806d0ac8` | DAI driver struct |
| `jz_i2s_dai_ops` | `0x806d0b50` | function table |
| `jz_i2s_component` | `0x805b8154` | first word = `0x80679b04` `"jz-i2s"` |
| `jz_i2s_plat_driver` | `0x806d0a60` | name `0x806796d0` `"jz-asoc-aic-i2s"` |
| `jz_aic_platform_driver` | `0x806d0a00` | name `0x80614e8c` `"jz-asoc-aic"` |
| `jz_aic_device` | `0x8069b300` | name `"jz-asoc-aic"`, id `-1` |
| `jz_aic_resources` | `0x8069c334` | mem `0x10020000..0x1002009f` flags `0x200`; irq `9..9` flags `0x410` |
| width lookup table | `0x805b8140` | `{8,16,18,20,24}` copied to stack in trigger |
| vendor PCM rate table | `0x806cb9fc` | `5512,8000,...,768000`; confirms rate bit numbering |
| format width table | `0x806cbb80` | indexed by format*12; byte0 width, byte1 physical width |
| `snd_pcm_format_width` | `0x803dcc54` | reads byte0 of table above |
| `snd_pcm_format_physical_width` | `0x803dcc88` | reads byte1 |
| `r3pro_hw_params` | `0x8040e5b0` | machine hw_params (caller of DAI ops) |
| `cgu_audio_set_aic_mode` | `0x800171c8` | stores current mode string |
| `i2s_start` / `i2s_stop` | `0x800176c0` / `0x80017740` | softclk ops; modify AICCR |

### 2.1 DAI driver struct `0x806d0ac8` (observed bytes)

```
0x806d0ac8 +0x00 name=0, id=0, ac97/other zeros
0x806d0ad8 +0x10 jz_i2s_probe (0x80408dbc)
0x806d0aec +0x24 ops = 0x806d0b50
0x806d0af0 capture: stream_name=0, (pad), formats=0x11000000045
   +0x10 rates=0x1fefe, rate_min=0, rate_max=0,
   +0x1c channels_min=2, +0x20 channels_max=2, sig_bits=0
0x806d0b18 playback: stream_name=0, (pad), formats=0x11000000045
   +0x10 rates=0x1fefe, rate_min=0, rate_max=0,
   +0x1c channels_min=1, +0x20 channels_max=2, sig_bits=0
```
- `ops` `0x806d0b50`: +0x00 `jz_set_sysclk`, +0x08 `jz_set_clkdiv`, +0x0c `jz_set_dai_fmt`, +0x24 `jz_i2s_startup`, +0x28 `jz_i2s_shutdown`, +0x2c `jz_i2s_hw_params`, +0x38 `jz_i2s_trigger`; all other slots 0. [observed]
- Component `.name` `"jz-i2s"` at `0x805b8154`; registered with `snd_soc_register_component(&pdev->dev, 0x805b8154, 0x806d0ac8, 1)` at `0x80408d6c`. [observed]

### 2.2 Formats / rates / widths (observed)

- 64-bit formats value `0x00000110_00000045`:
  - bit 0 `S8`; bit 2 `S16_LE`; bit 6 `S24_LE`; bit 36 `S20_3LE`; bit 40 `S18_3LE`. Matches `JZ_I2S_FORMATS` in source-ref.
- Rate mask `0x1fefe` = bits 1..7 and 9..16 of vendor rate table `0x806cb9fc`:
  - included: 8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000, **352800, 384000, 705600, 768000**;
  - excluded: 5512 (bit0) and **64000** (bit8).
  - **Stock differs from SDK source**, whose `JZ_I2S_RATE` (`SNDRV_PCM_RATE_8000_192000 & ~64000`) evaluates to `0x1efe` (no bits 13–16). Stock has the high-rate bits set. [observed; source-ref contrast]
  - Practical high-rate limit is still constrained by codec mask/FPGA clock table (see audio.md/verify-a; not re-tested here). The DAI itself will pass the mask check for 352.8/384/705.6/768 k.
- `snd_pcm_format_width`@`0x803dcc54` uses table `0x806cbb80` (entry stride 12): `S8` width 8; `S16_LE` 16; `S24_LE` width **24** (physical 32); `S20_3LE` width 20 (physical 24); `S18_3LE` width 18 (physical 24); format 53 width 16. This drives buswidth and OSS/ISS choices in hw_params. [observed]
- Format 53 (native DSD) is **not** in the I2S DAI mask (`bit 53` absent); it is accepted only by the `jz-asoc-pcm` DAI (separate k05 report). [observed]

---

## 3. AIC core (`jz-asoc-aic`)

### 3.1 Device resources and struct layout (observed)

- Platform device: `jz_aic_device` @`0x8069b300`, `.name` = `0x80614e8c` `"jz-asoc-aic"`, `.id` = `-1`.
- Resource table @`0x8069c334` (struct resource 0x1c bytes each):
  - entry 0: `start=0x10020000`, `end=0x1002009f`, `flags=0x200` (`IORESOURCE_MEM`) -> size `0xa0` covers AIC (`0x00..0x94`) incl. SPDIF block.
  - entry 1 @`0x8069c350`: `start=9`, `end=9`, `flags=0x410` (`IORESOURCE_IRQ|IORESOURCE_IRQ_SHAREABLE`). `IRQ_AIC0` = INTC base 8 + 1 = 9 (source-ref `soc-x1000/include/soc/irq.h`).
- `jz_aic_probe`@`0x80406af0` observed `struct jz_aic` layout (`devm_kzalloc(..., 0x58)` at `0x80406b00-0x80406b20`):

| Off | Field | Evidence |
|---:|---|---|
| 0x00 | `struct device *dev` | `sw s1,(v0)` |
| 0x04 | `res_start` (`0x10020000`) | resource start |
| 0x08 | `res_size` (`end+1-start = 0xa0`) | computed at `0x80406b88-0x80406b9c` |
| 0x0c | `vaddr_base` (`devm_ioremap_nocache`) | `0x80406b98` |
| 0x10 | `clk` = `devm_clk_get("cgu_i2s")` | string `0x80614a10`; `0x80406d78-0x80406d88` |
| 0x14 | `clk_gate` = `devm_clk_get("aic")` | string `0x80614e94`; `0x80406bb0-0x80406bbc` |
| 0x18 | `clk_rate` (init **24000000**) | `0x80406dac-0x80406dc4` |
| 0x1c | `irqno` (init -1; irq 9) | `0x80406de8`; request `0x80406c20` |
| 0x20 | `irqflags` (`0x80` IRQF_SHARED if resource flag bit0x10) | `0x80406bf0-0x80406c00` |
| 0x24 | `ror` counter | irq thread `0x80406e74` |
| 0x28 | `tur` counter | irq thread `0x80406ec4` |
| 0x2c | saved interrupt mask | handler `0x80407094`; thread `0x80406fdc` |
| 0x30 | `mode_lock` (spinlock, init name `0x80679744`) | `0x80406dd8-0x80406de0` |
| 0x40 | `aic_working_mode` | `aic_set_work_mode` `0x804071ac-0x804071d0` |
| 0x44 | previous mode (used by `aic_set_rate`) | `0x8040721c-0x80407258` |
| 0x48 | `subdev_pdata.dma_base` = `res_start` (`0x10020000`) | `0x80406c54-0x80406c64` |
| 0x4c | `psubdev_i2s` | register `0x80406c98-0x80406ca4` |
| 0x50 | `psubdev_spdif` | register `0x80406d08-0x80406d18` |

- Probe clock init: `clk_set_rate(cgu_i2s, 24000000)` (`a1=0x16e3600` at `0x80406dac`), `clk_rate=24000000`, then `clk_enable("aic")` then `clk_enable("cgu_i2s")` (`0x80406dbc-0x80406dcc`). [observed]
- Probe creates children with `platform_device_register_full`: name `0x806796d0` `"jz-asoc-aic-i2s"`, id `-1`, parent = AIC dev, `platform_data=&jz_aic->subdev_pdata` (`+0x48`), `size=4`; then `0x806796fc` `"jz-asoc-aic-spdif"` same pdata. Stores results at +0x4c/+0x50; failure logs `"add %s device errno %ld"` and stores NULL. Success logs `"Aic core probe success"` (`0x80679710`). [observed]
- `jz_aic_remove`@`0x80406a50` unregisters spdif (+0x50) then i2s (+0x4c), clears pointers, `dev_set_drvdata(NULL)`. [observed]
- `jz_aic_suspend`@`0x80407028`: `clk_disable(0x10 cgu_i2s)`, then `clk_disable(0x14 aic gate)`. `jz_aic_resume`@`0x80406ab4`: `clk_enable(0x14 aic gate)`, then `clk_enable(0x10 cgu_i2s)`. [observed]

### 3.2 Work-mode arbitration (observed)

- `aic_set_work_mode(dev, mode, enable)`@`0x80407164`: spinlocks `mode_lock`; if mode ∈ {1,2,3}: enable && working_mode==0 -> set mode; !enable && working_mode==mode -> set 0; returns current working_mode. Mode fields are 1=I2S, 2=SPDIF, 3=AC97. [observed; matches source-ref semantics]
- `aic_work_mode_str`@`0x8040711c`: 1→`0x80614850` `"i2s mode"`, 2→`0x8061480c` `"spdif mode"`, 3→`0x806148b0` `"ac97 mode"`, else `0x806148bc` `"no mode"`. [observed]
- Because all AIC subdevices share one `jz_aic`, I2S startup fails with `-EPERM` if SPDIF/AC97 is currently active; shutdown `BUG_ON`s if work mode was not released to `AIC_NO_MODE` (observed `tne zero,v0,0xc` after `sltu` at `0x804085f8-0x804085fc`).

### 3.3 Rate/clock update path (observed)

- `aic_set_rate(aic, freq)`@`0x804071f4`:
  1. `dev_get_drvdata(aic)` -> `jz_aic`.
  2. `cgu_audio_set_aic_mode(aic_work_mode_str(aic_working_mode))` @`0x800171c8`. That helper compares the string against `"i2s mode"`, `"spdif mode"`, `"ac97 mode"` and stores the matched literal (or `"no mode"`, logging `"sorry don't support this mode %s"` `0x806148c4`) into a CGU global (`0x807522c0`, BSS). It does **not** program AIC registers. [observed]
  3. If working_mode (`+0x40`) != previous mode (`+0x44`) **or** `clk_rate` (`+0x18`) != `freq`: `clk_set_rate(cgu_i2s, freq)`; on success `clk_rate = clk_get_rate(cgu_i2s)`.
  4. Stores previous mode `+0x44 = +0x40`, returns `clk_rate`. [observed]
- Consequence: every `snd_soc_dai_set_sysclk(..., freq, ...)` from the machine driver calls `clk_set_rate(cgu_i2s, freq)` with `freq` = ALSA rate (or ×32 for format 53, see §5.2). Stock CGU implementation (`cgu_audio_set_rate`@`0x80016d74`) differs from the SDK source and reads the stored mode string, so detailed CGU divider behaviour is out of scope here (k20/clocks). [observed call chain; CGU internals open]

### 3.4 Interrupts (observed)

- `jz_aic_irq_handler`@`0x80407064`:
  - reads AICCR (0x04): `mask = (AICCR & 0x78) >> 3`, stores in `jz_aic+0x2c`. If `mask==0` -> return `IRQ_NONE` (0).
  - reads AICSR (0x14): `(AICSR >> 3) & mask`; if 0 -> return `IRQ_NONE`.
  - clears AICCR bits 3..6 (`AICCR &= ~0x78`), returns `IRQ_WAKE_THREAD` (2). [observed]
- `jz_aic_irq_thread`@`0x80406e34`:
  - mask value `0x8` (ROR): AICSR & 0x40 -> increment `ror` (`+0x24`), `dev_printk` `"recieve fifo [overrun] interrupt time [%d]"` (0x80679764). [observed]
  - mask value `0x4` (TUR): AICSR & 0x20 -> increment `tur` (`+0x28`), `dev_printk` `"transmit fifo [underrun] interrupt time [%d]"` (0x80679790). [observed]
  - mask value `0x2` (RFS): AICSR & 0x10 -> `dev_printk` `"[recieve] fifo at or above threshold interrupt time"` (0x806797c0). [observed]
  - mask value `0x1` (TFS): AICSR & 0x08 -> `dev_printk` `"[transmit] fifo at or blow threshold interrupt time"` (0x806797f8). [observed]
  - `msleep(200)` (`0x80406f6c`, arg 0xc8).
  - Raw stock write sequence observed @`0x80406f74-0x80406fb8`: read AICSR (0x14), clear bits 3..6 (`& ~0x78`), then **set bit 6 (`| 0x40`)**, write AICSR. (SDK source macro `__aic_clear_all_irq_flag` would only clear bits 3..6; stock has an extra set of bit6. Whether this is a write-1-to-clear quirk or a vendor bug is not established — open question.) [observed bytes; semantic inferred]
  - re-enables AICCR interrupt bits from saved mask: `AICCR = (AICCR & ~0x78) | ((mask<<3)&0x78)` @`0x80406fbc-0x80407008`; returns `IRQ_HANDLED` (1). [observed]

---

## 4. I2S sub-device / platform wiring

### 4.1 Probe `jz_i2s_platfrom_probe`@`0x80408c4c` (observed)

- `devm_kzalloc(&pdev->dev, 0x28)` -> `struct jz_i2s`:
  - `+0x00` `aic` device pointer = `pdev->dev.parent` (`lw 0x10(pdev)` -> first word = parent, stored `(s0)`).
  - `+0x04` `i2s_mode = 0` (bit0 write/playback, bit1 read/capture).
  - `+0x08` `tx_dma_data` (12 bytes: +0 dma_addr, +4 buswidth, +8 max_burst): `dma_addr = pdata->dma_base + 0x34` = **`0x10020034`** (AICDR). Observed `lw v0,(s3); addiu v0,v0,0x34; sw v0,8(s0)`.
  - `+0x14` `rx_dma_data`: same `dma_addr = 0x10020034`.
  - `+0x20` `i2s_enable` clk from `clk_get(&pdev->dev, "i2s_enable")` (`0x80614ad0`); NULL/ERR -> `"Failed to get clock: %d"`, return error.
  - `+0x24` extra field written by `jz_set_dai_fmt` (see §5.1); no reads found in this driver.
- Creates sysfs attr at `0x806d0ab4`: name `0x80679af8` `"i2s_regs"`, mode `0x124` (0444), show `0x80407290`, store 0. Failure warns `"attribute %s create failed %x"` (`0x80679aac`). [observed]
- `snd_soc_register_component(&pdev->dev, 0x805b8154 ("jz-i2s"), 0x806d0ac8, 1)`; success logs `"i2s platform probe success"` (`0x80679acc`). [observed]
- `jz_i2s_platfom_remove`@`0x80407810`: `device_remove_file`, `dev_set_drvdata(NULL)`, `snd_soc_unregister_component`. [observed]

### 4.2 DAI `.probe` is a stub (observed; differs from SDK)

- `jz_i2s_probe`@`0x80408dbc` is only ~0x44 bytes: if global `jz_i2s_debug` (`0x80781030`, BSS, default 0) is nonzero, `printk("I2S: enter %s" ...)` with `__func__="jz_i2s_probe"`; always returns 0.
- **No AIC register writes** in stock DAI probe. Source-ref `asoc-i2s-v13.c` programs AICFR (`__i2s_select_sysclk_output`, `__aic_select_internal_codec`, `__aic_select_i2s`, `__aic_enable`) here; stock does that later in startup/set_sysclk. First AIC register writes in stock happen in `jz_i2s_startup` / `jz_set_sysclk` / `jz_i2s_hw_params`. [observed]

### 4.3 Sysfs register dump `jz_i2s_regs_show`@`0x80407290` (observed)

- Reads AIC base via `dev_get_drvdata(aic)` and offset `+0x0c` (`vaddr_base`); prints:
  - `AIC_FR` 0x00, `AIC_CR` 0x04, `AIC_I2SCR` 0x10, `AIC_SR` 0x14, `AIC_I2SSR` 0x1c, `AIC_I2SDIV` 0x30, `AIC_DR` 0x34.
  - Direct `lw a1, 0x60(0xb0000000)` = **`0xb0000060`** (CPM_I2SCDR; printed as `AIC_I2SCDR`).
  - Direct `lw a1, 0x14(0xb0020000)` = **`0xb0020014`** (AICSR via KSEG1 alias; printed as `AICSR`).
- Returns 0 (printk side effect). [observed]

---

## 5. DAI operations detail

### 5.1 `jz_set_dai_fmt`@`0x80407410` (observed)

Debug print (only if `jz_i2s_debug`): `"I2S: Set dai fmt: %x"` (`0x80679910`).

1. **Format** `fmt & 0xf`:
   - `== 3` -> I2SCR (0x10) bit0 (`AMSL`) = 1.
   - any other value (including 0) -> I2SCR bit0 = 0 (I2S).
   - Stock checks literal `3`, not `SND_SOC_DAIFMT_MSB` enum symbol; observed `addiu v0,3; beq v1,v0,...` at `0x80407460-0x804074a0`.
2. **Master/slave** `fmt & 0xf000`:
   - `== 0x2000` -> AICFR (0x00) bit2 `BCKD` = 1 and bit1 `SYNCD` = 1 (BCLK and SYNC **outputs**, SoC master).
   - any other value -> clears AICFR bit2 and bit1 (BCLK/SYNC **inputs**, SoC slave).
   - Observed `0x804074e4-0x804075f4`.
3. **Clock/edge field** `fmt & 0xf00`:
   - `== 0x500` -> I2SCR (0x10) bit17 `RFIRST` = 1, and stores 1 at `jz_i2s+0x24`.
   - otherwise -> clears I2SCR bit17, stores 0 at `jz_i2s+0x24`.
   - Observed `0x8040760c-0x804076a4`. `0x500` is not a standard NB/NF/IB/IF pair; treat as vendor-specific (open question).
4. Writes back AICFR and I2SCR; returns 0; never validates `fmt`.

**Effective machine setting**: `r3pro_hw_params` passes `0x1001`: format nibble 1 → `AMSL=0` (I2S); master nibble `0x1000` (≠0x2000) → AICFR.BCKD=0/SYNCD=0 (AIC slave); `fmt&0xf00 = 0x000` → I2SCR.RFIRST=0, `+0x24=0`. [observed]

### 5.2 `jz_set_sysclk`@`0x80408ac0` (observed)

Debug print: `"I2S: Set sysclk id: %d, freq: %d, dir: %d"` (`0x80679a80`).

- `clk_id == 0` (`JZ_I2S_INNER_CODEC`) -> sets AICFR (0x00) bit5 `ICDC` = 1; else clears ICDC = 0 (external codec). Observed `0x80408b14-0x80408b98`.
- Calls `aic_set_rate(aic, freq)` (see §3.3).
- `dir == 1` (`SND_SOC_CLOCK_OUT` per source-ref) -> clears AICFR bit11 `SYSCLKD` = 0 (sysclk output); else sets bit11 = 1 (sysclk input). Observed `0x80408ba4-0x80408c28`.
- Returns 0; return of `aic_set_rate` ignored.

**Machine call**: `r3pro_hw_params`@`0x8040e5b0` computes:
- `rate = params_rate(params)` (`lw s0,0x128(a1)`).
- if `params_format == 53` (native DSD) then `rate *= 32` (`xori v1,v1,0x35; sll v0,s0,5; movz s0,v0,v1` at `0x8040e61c-0x8040e628`).
- passes `snd_soc_dai_set_fmt(cpu_dai, 0x1001)` (`0x8040e660`) then `snd_soc_dai_set_sysclk(cpu_dai, clk_id=1, freq=rate, dir=0)` (`0x8040e674`, `a1=1`, `a2=s0`, `a3=0`).
- So stock selects **external codec (ICDC=0), sysclk input (SYSCLKD=1)**, and calls `clk_set_rate(cgu_i2s, effective_rate)`; for PCM effective_rate=sample rate, for format-53 effective_rate=32×rate (DSD bit clock). [observed]

### 5.3 `jz_set_clkdiv`@`0x804076c8` (observed)

- Debug print `"I2S: enter %s div_id %d div %d"` (`0x80679928`) with `__func__="jz_set_clkdiv"` (`0x805b81cc`).
- Accepts only `div ∈ {256, 384, 512, 768}` (`0x180/0x100/0x200/0x300`); any other returns `-EINVAL` (`-0x16`). Observed validation `0x80407720-0x8040774c`.
- `d = div / 64` = {4,6,8,12}; writes I2SDIV (0x30):
  - bits 0..8 `DV = d`, bits 16..24 `IDV = d` (read-modify-write; masks `~0x1ff` and `~0x01ff0000`). Observed `0x80407750-0x804077f0`.
- Returns 0.
- No caller other than the ops table was observed; `r3pro_hw_params` does **not** call `snd_soc_dai_set_clkdiv`. In stock AIC-slave mode I2SDIV therefore depends on whatever else (boot/reset) wrote it; not proven whether it matters with external BCLK/SYNC. [observed; effect inferred/unknown]

### 5.4 `jz_i2s_startup`@`0x80408684` (observed)

Arguments: `substream` (`s2`), `dai` (`a1`). Gets `jz_i2s` (from `dai->dev` drvdata) and `aic=jz_i2s->aic`.

1. Debug print (`jz_i2s_debug`) `"I2S: enter %s, substream = %s"` with `__func__="jz_i2s_startup"` (`0x805b81bc`), stream name `"playback"`/`"capture"` (`0x80674aa8`/`0x80674aa0`).
2. `aic_set_work_mode(aic, 1, true)`; if return !=1: `dev_warn("Aic now is working on %s mode, open i2s mode failed")` (`0x80679a20`) and return `-EPERM` (`-1`).
3. If `jz_i2s->i2s_mode == 0` (first stream):
   - **SPCTRL (0x84)**: clear bit10 (`SPCTRL &= ~0x400`) at `0x80408750-0x80408784`. (Not in SDK source; stock explicitly clears `SPCTRL.SPDIF_I2S`.)
   - **AICFR (0x00)**: set bit4 `AUSEL` = 1 (`0x80408798-0x804087d0`), set bit6 `LSMP` = 1 (`0x804087e4-0x8040881c`), set bit0 `ENB` = 1 (`0x80408830-0x80408864`).
4. If `substream->stream == 0` (playback; field at substream+0x30):
   - **I2SCR (0x10)**: clear bit17 `RFIRST` = 0 (`0x80408874-0x804088bc`). Note source-ref calls `__i2s_send_rfirst()` (sets bit17=1); stock clears it (L-first).
   - **AICCR (0x04)**: clear bit14 `TDMS` = 0 (`0x804088c4-0x80408904`) and clear bit1 `ERPL` = 0 (`0x80408908-0x8040894c`).
   - **AICSR (0x14)**: clear bit5 `TUR` = 0 (`0x80408950-0x80408990`).
   - `i2s_mode |= 1`.
5. Else (capture):
   - **AICCR (0x04)**: clear bit15 `RDMS` = 0 (`0x804089a0-0x804089e8`) and clear bit0 `EREC` = 0 (`0x804089ec-0x80408a30`).
   - **AICSR (0x14)**: clear bit6 `ROR` = 0 (`0x80408a34-0x80408a74`).
   - `i2s_mode |= 2`.
6. If `jz_i2s_debug`: `printk("I2S: I2S: Start set AIC register....")` (`0x80679a58`). (Source-ref prints unconditionally; stock gates it.) Returns 0.

**Not set here**: AICFR TFTH/RFTH threshold fields and I2SDIV; thresholds are deferred to hw_params. No CPOL/edge inversion bits observed except `RFIRST`.

### 5.5 `jz_i2s_hw_params`@`0x80408104` (observed)

Args: `substream` (`s5`), `params` (`s3`), `dai` (`s4`).

1. Computes:
   - `fmt_width = snd_pcm_format_width(params_format(params))` (`s0`); calls `snd_pcm_format_width`@`0x803dcc54` (`0x80408180`).
   - `channels = params_channels(params)` (`s6`, loaded from `params+0x11c`).
   - `rate = params_rate(params)` (`fp`, loaded from `params+0x128`).
   - `jz_i2s = dev_get_drvdata(dai->dev)` (`s2`), `aic = jz_i2s->aic` (`s1`).
2. Optional debug print: `"%s, rate:%d"` (`0x806799e4`) with `jz_i2s_hw_params` (`0x805b8198`) and rate.
3. Validation (`0x804081ec-0x804082a8`):
   - `format` must be in `JZ_I2S_FORMATS` (`0x11000000045`); `channels < 3` (≤2).
   - Error: `dev_err("hw params not inval channel %d params %x")` (`0x806799f4`), return `-EINVAL` (`-0x16`).
   - Note: rate is not validated here; only logged. Clocks are set by machine `r3pro_hw_params`→`set_sysclk`.
4. **Playback (`substream->stream == 0`)**:
   - `AICCR.CHANNEL` (bits24..26) = `channels - 1` (0 for mono, 1 for stereo); observed mask `0xF8FFFFFF` then `(channels-1)<<24` (`0x804082b8-0x8040830c`).
   - `buswidth`: `fmt_width==8 -> 1`, `==16 -> 2`, else `4` (`0x80408310-0x80408330`).
   - `jz_i2s->tx_dma_data.buswidth = buswidth` (`+0xc`); `tx_dma_data.max_burst = (64*buswidth)/2 = 32*buswidth` (`+0x10 = buswidth<<5`) (`0x8040833c-0x80408340`).
   - `trigger = 64 - max_burst/buswidth = 32` (`0x80408334-0x80408348`).
   - `AICCR.OSS` (bits19..21) = `width / 9` if width<19 else `width / 6` -> 8→0, 16→1, 18→2, 20→3, 24→4 (`I2S_SS2REG`); mask `0xFFC7FFFF` (`0x8040834c-0x804083bc`).
   - `AICFR.TFTH` (bits16..20) = `(trigger/2) - 1` = **15**; mask `0xFFE0FFFF` (`0x804083c4-0x8040841c`). **Stock differs from source-ref, which writes `trigger/2` (16).**
   - `snd_soc_dai_set_dma_data(dai, substream, &jz_i2s->tx_dma_data)` inlined as store at `dai+0x98` (`0x80408540`).
5. **Capture (stream != 0)**:
   - `buswidth` same mapping (`0x80408428-0x80408444`).
   - `jz_i2s->rx_dma_data.buswidth = buswidth` (`+0x18`); `rx_dma_data.max_burst = (32*buswidth)/2 = 16*buswidth` (`+0x1c = buswidth<<4`) (`0x80408448-0x80408450`).
   - `trigger = jz_i2s->tx_dma_data.max_burst / buswidth` (reads **tx** max_burst at `+0x10`; `0x8040844c-0x8040845c`). If playback hw_params ran first, this is `32*buswidth/buswidth = 32`; if capture is the first stream, `tx_dma_data.max_burst` is still 0 -> trigger 0 and RFTH becomes 31 (observed arithmetic; bug source-ref also has).
   - `AICCR.ISS` (bits16..18) = `width/9` or `width/6` shifted 16; mask `0xFFF8FFFF` (`0x80408460-0x804084d8`).
   - `AICFR.RFTH` (bits24..28) = `(trigger/2) - 1` = 15 normally (31 if trigger 0); mask `0xE0FFFFFF` (`0x804084dc-0x80408534`).
   - `snd_soc_dai_set_dma_data(dai, substream, &jz_i2s->rx_dma_data)` stored at `dai+0x9c` (`0x80408548`).
6. Returns 0.

DMA address/data summary (observed): both TX/RX `dma_addr = 0x10020034` (AICDR); `max_burst` in bytes is 32×buswidth (playback) / 16×buswidth (capture); DMA descriptor channel selection is handled by jz-asoc-dma (k05).

### 5.6 `jz_i2s_trigger`@`0x80407858` (observed)

This single function contains inlined `jz_i2s_start_substream` and `jz_i2s_stop_substream` (debug `__func__` strings at `0x805b8168`/`0x805b8180`).

Command dispatch (vendor ALSA trigger enum; numeric mapping verified from `snd_pcm_do_start`/`snd_pcm_do_stop`/`snd_pcm_do_pause`/`snd_pcm_do_resume` in the same ELF: START=1, RESUME=6, STOP=0, SUSPEND=5, PAUSE_PUSH/PAUSE_RELEASE=3/4):
- **Start group** = `{1,4,6}` = `START`, `PAUSE_RELEASE`, `RESUME` -> `0x804078f8`.
- **Stop group** = `{0,3,5}` = `STOP`, `PAUSE_PUSH`, `SUSPEND` -> `0x80407c5c`.
- `cmd==2` (`DRAIN`) and `cmd>=7` -> no-op return 0. Observed bitset dispatch `0x4a000000 << cmd` / `0x94000000 << cmd` at `0x804078d4-0x804078ec`.
- Both groups check `atomic_read(&prtd->stopped_pending)` (`prtd=substream->runtime->private_data`, offset `prtd+0x10`): start returns `-EPIPE` (`-0x20`) if nonzero; stop returns 0 if nonzero.

**Start path** (`stream==0` playback @`0x80407958`; capture @`0x80407bb0`):
- Playback:
  1. Reads `AICCR.OSS = (AICCR>>19)&7` (`0x80407958-0x80407974`).
  2. Copies width table `{8,16,18,20,24}` (`0x805b8140`) to stack; selects `count = table[OSS]` for OSS 0..4 (OSS 5..7 -> `count=0x10` via default `s3=16`).
  3. Loops `count` times: `AICDR (0x34) = 0` (`0x804079d0-0x804079ec`). **Stock count = 8/16/18/20/24, not fixed 32.**
  4. `AICSR (0x14) &= ~0x20` (clear TUR) (`0x804079f4-0x80407a38`).
  5. `AICCR (0x04) &= ~0x2; |= 0x2` (set ERPL=1, leave other bits) (`0x80407a3c-0x80407a80`).
  6. Busy-poll up to `0x249f0` (150000) iterations with no delay: `while (!(AICSR & 0x20) && --timeout)` (`0x80407aa4-0x80407ac8`). On timeout prints `"wait tansmit fifo under run error"` (`0x80679990`) and `"Check the audio signals with a oscilloscope??"` (`0x806799b4`), returns 0.
  7. On TUR set: `AICSR &= ~0x20` (`0x80407ad0-0x80407b18`), `AICCR |= 0x4000` (set TDMS enable TX DMA) (`0x80407adc-0x80407b18`), `AICSR &= ~0x20` (`0x80407b1c-0x80407b58`).
  8. If `jz_i2s_debug`: `AICCR |= 0x20` (enable ETUR interrupt, bit5) (`0x80407b68-0x80407ba4`); return 0.
- Capture:
  1. `AICCR (0x04) &= ~0x80; |= 0x80` (set RFLUSH bit7) then `udelay(1000)` (`0x80407bb0-0x80407bfc`).
  2. `clk_enable(jz_i2s->i2s_enable)` (`0x80407c04`, lw `0x20(s3)`). **Side effect** (source-ref `clk_softclk.c` + binary `i2s_start`@`0x800176c0`): softclk bit1; if aec bit off prints `"normal amic enable"` and calls `i2s_start`, which sets `AICCR |= 0x8000` (RDMS) and `AICCR |= 0x1` (EREC). [observed binary tables/strings + source-ref; call chain inferred]
  3. If debug: `AICCR |= 0x40` (enable EROR interrupt, bit6); return 0. Observed `0x80407c20-0x80407c58`.

**Stop path** (`stream==0` playback @`0x80407cbc`; capture @`0x80407ec0`):
- Playback:
  1. If debug: `AICCR &= ~0x20` (disable ETUR) (`0x80407cc4-0x80407d04`).
  2. If `AICCR & 0x4000` (TX DMA enabled): clear `AICCR.TDMS` (`&= ~0x4000`), clear `AICSR.TUR`, then loop up to 1000 iterations: `udelay(1000)`, clear `AICSR.TUR`, read `AICSR.TUR`; exit if TUR set (`0x80407d28-0x80407e28`). (Observed; differs from source-ref loop which has no delay/re-clear.)
  3. Clear `AICCR.ERPL` (bit1) and clear `AICSR.TUR` (`0x80407e2c-0x80407eb4`).
  4. If timeout counter reached 0: printk `"wait tansmit fifo under run error"` (`0x80679990`); return 0 (`0x804080c8-0x804080e0`).
- Capture:
  1. If debug: `AICCR &= ~0x40` (disable EROR) (`0x80407ec8-0x80407f08`).
  2. If `AICCR & 0x8000` (RX DMA enabled): clear `AICCR.RDMS`, clear `AICSR.ROR`, then loop up to 1000 iterations `{udelay(1000); clear AICSR.ROR; read AICSR.ROR}`; exit if ROR set (`0x80407f2c-0x80408030`).
  3. Clear `AICCR.EREC` (bit0) and clear `AICSR.ROR` (`0x80408034-0x804080bc`).
  4. `clk_disable(jz_i2s->i2s_enable)` (`0x804080c0`). Side effect via softclk: prints `"amic disable"` (`0x8061495c`) and `i2s_stop`@`0x80017740` clears `AICCR.EREC` (bit0).
  5. Same timeout printk if counter exhausted; return 0.

Always returns 0 except start-group with `stopped_pending` -> `-EPIPE`.

### 5.7 `jz_i2s_shutdown`@`0x80408580` (observed)

- Gets `jz_i2s`, `aic`; debug print `"I2S: enter %s, substream = %s"` with `__func__="jz_i2s_shutdown"` (`0x805b81ac`).
- `aic_set_work_mode(aic, 1, false)`; `BUG_ON(ret != 0)` (observed `sltu` + `tne zero,v0,0xc` at `0x804085f8-0x804085fc`).
- Clears `i2s_mode` bit0 for playback (stream==0), bit1 for capture (`0x80408600-0x8040861c`).
- If `i2s_mode` becomes 0: clears AICFR (0x00) bit0 `ENB` (`0x8040862c-0x80408668`). Return void. No AICCR/TDMS/ERPL cleanup here (done in trigger stop).

---

## 6. Register map as exercised by stock I2S

| Offset | Name | Bits used / operations observed |
|---:|---|---|
| 0x00 | AICFR | bit0 ENB set in startup, cleared in shutdown; bit1 SYNCD/bit2 BCKD set/clear in set_fmt (slave for 0x1001); bit4 AUSEL set in startup; bit5 ICDC set/clear in set_sysclk (0 for machine clk_id=1); bit6 LSMP set in startup; bit11 SYSCLKD set in set_sysclk (dir=0 -> 1 input); bits16..20 TFTH =15 in playback hw_params; bits24..28 RFTH=15 in capture hw_params. |
| 0x04 | AICCR | bit0 EREC: cleared startup capture, cleared stop capture, set by i2s_start softclk; bit1 ERPL: cleared startup playback, set in trigger start, cleared stop; bit5 ETUR IRQ enable: debug-only set in trigger start, cleared stop; bit6 EROR IRQ enable: debug-only set in trigger start capture, cleared stop; bit7 RFLUSH set in capture trigger start; bit14 TDMS: cleared startup playback, set in trigger start playback, cleared stop playback; bit15 RDMS: cleared startup capture, set by i2s_start, cleared stop capture; bits16..18 ISS = width code in capture hw_params; bits19..21 OSS = width code in playback hw_params; bits24..26 CHANNEL = channels-1 in playback hw_params. |
| 0x10 | I2SCR | bit0 AMSL: set to 1 only if `(fmt&0xf)==3`, else 0 (I2S); bit17 RFIRST: set if `(fmt&0xf00)==0x500`, else cleared; startup playback clears it. |
| 0x14 | AICSR | bit3 TFS/bit4 RFS/bit5 TUR/bit6 ROR status and IRQ flags; observed clears of TUR (playback start/stop) and ROR (capture start/stop); irq handler reads bits3..6; irq thread polls bits3..6 and writes clear-all+bit6 set. |
| 0x1c | I2SSR | read only in `jz_i2s_regs_show`; not used in control flow. |
| 0x30 | I2SDIV | bits0..8 DV and bits16..24 IDV set to `div/64` in `jz_set_clkdiv` (only valid div 256/384/512/768); not called by stock machine driver observed. |
| 0x34 | AICDR | TX FIFO writes: `0` written `8/16/18/20/24` times (indexed by AICCR.OSS) at playback trigger start; DMA slave address `0x10020034` for both TX/RX. |
| 0x84 | SPCTRL | bit10 `SPDIF_I2S` cleared in `jz_i2s_startup` when first stream opens (selects I2S path). |
| 0x80,0x88,0x8c,0x90,0x94 | SPENA/STATE/CFG1/CFG2/FIFO | SPDIF block, not used by I2S DAI (separate `jz-spdif` subdevice/k10). |

Bit names come from source-ref `asoc-aic-v13.h`; all stock read-modify-write sequences and values are observed in the disassembly addresses cited in §5.

---

## 7. Clocking and master/slave summary

- **AIC is I2S slave on R3 Pro**: machine `r3pro_hw_params` passes `fmt=0x1001`; `jz_set_dai_fmt` leaves `AICFR.BCKD=0` and `AICFR.SYNCD=0` (both clock inputs). [observed]
- **FPGA/HBC3000 is clock master**: machine `r3pro_hw_params` also calls `hbc2500_set_spdif_mode(0)` and `hbc2500_set_samplerate(effective_rate)` before `set_fmt`/`set_sysclk` when the pointer field `[rtd+4]+0x194` is non-null (`0x8040e62c-0x8040e658`; audio.md/verify-a cover the FPGA clock table). [observed call; FPGA details cross-ref]
- **`cgu_i2s`**: AIC probe sets it to 24 MHz at boot; `snd_soc_dai_set_sysclk(..., freq, ...)` → `aic_set_rate` → `clk_set_rate(cgu_i2s, freq)` updates it per stream. Effective `freq` from machine: PCM sample rate, or 32×rate for format 53. [observed]
- **AIC gate clock `"aic"`**: enabled at probe, disabled/enabled on system suspend/resume; not touched per-stream. [observed]
- **`"i2s_enable"` soft clock**: looked up in I2S probe; enabled only in capture trigger start and disabled only in capture trigger stop. Its softclk ops (`i2s_start`/`i2s_stop`) manipulate AICCR RDMS/EREC and print `"normal amic enable"`/`"amic disable"`; this is a surprising coupling worth remembering if capture is ever enabled. [observed binary code/strings + source-ref clk_softclk; exact runtime call chain inferred from clk framework]
- **CGU mode string**: `aic_set_rate` records current AIC mode string (`"i2s mode"` etc.) in a CGU global; stock `cgu_audio_set_rate` reads it to choose internal mode parameters. Detailed clock divider math is left to k20. [observed]

---

## 8. Deviations from the SDK source (stock ELF vs kernel-hx) — quick checklist

| Topic | SDK source-ref | Stock ELF (observed) | Confidence |
|---|---|---|---|
| DAI probe register init | writes AICFR SYSCLK/ICDC/AUSEL/ENB | no-op debug stub (`jz_i2s_probe` 0x80408dbc) | high |
| DAI rate mask | `0x1efe` (8k..192k minus 64k) | `0x1fefe` adds 352.8k, 384k, 705.6k, 768k bits | high |
| fmt selector | `SND_SOC_DAIFMT_*` switch; default/I2S vs MSB | literal test `(fmt&0xf)==3` -> AMSL=1, else 0 | high |
| fmt&0xf00 field | none | `==0x500` sets I2SCR.RFIRST + jz_i2s[0x24]=1 | high |
| startup SPCTRL | not touched | clears SPCTRL (0x84) bit10 | high |
| startup playback ordering | `__i2s_send_rfirst` (RFIRST=1) | clears I2SCR.RFIRST=0 (L-first) | high |
| startup printk | unconditional `printk("start set AIC register....")` | gated by `jz_i2s_debug`, string `"I2S: I2S: Start set AIC register...."` | high |
| playback TFTH | `trigger/2` = 16 | `(trigger/2)-1` = 15 | high |
| trigger prefill zeros | fixed 32 writes of AICDR | OSS-indexed count `{8,16,18,20,24}` (16 for OSS 5..7) | high |
| stop wait loop | busy `while(!test_tur && timeout--)` | 1000 iterations with `udelay(1000)`, re-clear flag each iteration | high |
| irq thread clear-all | clear AICSR bits3..6 | clear bits3..6 then set bit6 (0x40) | high; meaning uncertain |
| aic_set_rate | compares only clk_rate | also calls `cgu_audio_set_aic_mode`, tracks mode change +0x44 | high |
| hw_params validation | same format/channel check | same bitmask/channels check observed | high |
| capture trigger source | uses `tx_dma_data.max_burst` (source quirk) | same quirk observed (reads +0x10) | high |

---

## 9. Boot log corroboration (observed, Saber 2022 unit)

`third_party/hw/rockbox/boot_log.txt`:
- lines 292–294: `jz-asoc-aic jz-asoc-aic: Aic core probe success`, `jz-asoc-aic-i2s jz-asoc-aic-i2s: i2s platform probe success`, `jz-asoc-pcm ...`.
- lines 315/317: machine card `ingenic-r3pro-es9218`: `es9218-hifi <-> jz-asoc-aic-i2s mapping ok`, `es9218-hifi <-> jz-asoc-pcm mapping ok`.
- line 319: `sa_spdif sa_spdif.0: spdif dump dai <-> jz-asoc-aic-spdif mapping ok`.
- line 308? DMA request lines around 2.049/2.077 show channel requests for the machine streams (cross-ref k05/k06); DAI probe messages exactly match stock ELF strings. Note boot log kernel is `#1 Fri Jan 13 2023` vs stock 2.2 uImage built Feb 7 2023 (audio.md); probe strings match this ELF exactly, so use ELF as authority if versions differ.

---

## 10. Open questions / not proven

1. **High rate support on I2S DAI**: stock DAI rate mask advertises 352.8/384/705.6/768 kHz; SDK source mask does not. Whether the rest of the path (ES9218 rate mask 8–384k, HBC3000 clock table, cgu_i2s) accepts 705.6/768k is unresolved. audio.md/verify-a only analysed codec mask/FPGA table; DAI itself passes these rate bits. [open]
2. **Threshold encoding**: playback `AICFR.TFTH=15` and capture `RFTH=15` (or 31 if capture-first bug triggers). Whether hardware threshold field encodes N or N+1, and whether 15 is a deliberate vendor change from 16, is unknown without datasheet/hardware test. [open]
3. **AICFR.SYSCLKD=1 with slave mode**: machine sets dir=0 → bit11=1 and calls clk_set_rate(cgu_i2s, eff_rate). The actual role of `cgu_i2s` when AIC BCKD/SYNCD are inputs is not fully understood; CGU `cgu_audio_set_rate` in stock differs from SDK and needs its own analysis. [open]
4. **AICSR write-1/0 clear semantics**: IRQ thread writes bits3..6 cleared then bit6 set. Confirm whether bit6 set is a hardware quirk (W1C) or a driver bug; not observable statically without datasheet/register RTL. [open]
5. **`jz_i2s+0x24` / fmt&0xf00==0x500**: vendor-specific; no consumer found in I2S driver. Could be for another codec/format path or dead vendor code. [open]
6. **Capture path on R3 Pro**: card0 only has playback links for `jz-asoc-aic-i2s` in the boot log; capture code exists in DAI (channels 2..2) and has the `tx_dma_data.max_burst` quirk and `i2s_enable` softclk coupling. If someone opens a capture stream first, RFTH becomes 31; hardware impact untested. [inferred/open]
7. **I2SDIV**: `jz_set_clkdiv` exists but no stock machine call was found; I2SDIV probably stays at reset value. With AIC in slave mode (BCLK/SYNC from FPGA), likely irrelevant, not verified. [inferred]
8. **`i2s_enable` softclk runtime chain**: inferred from source-ref clk_softclk + matching binary ops/strings/table flags; clk framework ops pointer is initialised at boot in BSS/ops, so not directly visible in static file. [medium confidence]
9. **DAI name**: DAI driver name field is NULL (`0x806d0ac8` word 0), component name is `"jz-i2s"`, platform device `"jz-asoc-aic-i2s"`; exact ALSA DAI string used by machine links (`jz-asoc-aic-i2s` in boot log) comes from ASoC component/platform naming, not a literal in the DAI struct. [observed/implied]
10. **SPDIF/AC97 coexistence**: same AIC core/IRQ 9 and mode lock; I2S startup returns -EPERM if other mode active; interplay with `sa_spdif` not traced here (k10). [open]
