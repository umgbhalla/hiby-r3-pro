# k10-spdif — sa_spdif (ALSA card 1) and the S/PDIF output path

Role: k10-spdif. Date: 2027-01-01. Static analysis only: nothing here was run on the device, and no firmware code was executed.

Inputs used:
- Kernel ELF `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (stock 2.2, base `0x80010000`, symbols from its kallsyms/symtab). All kernel addresses below are virtual addresses in that image.
- SDK reference source (not R3 Pro firmware): `third_party/audio/kernel-hx/sound/soc/ingenic/asoc-v13/asoc-spdif-v13.c`, `.../asoc-aic-v13.h`, `.../icodec/spdif_dump.c`. I used it only to name register bits/struct fields; binary behaviour below is what the v2.2 disassembly does.
- Stock rootfs string check: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`.

Labels: **observed** = read from the v2.2 ELF/rootfs; **inferred** = my conclusion from that; **documented/SDK** = from the Ingenic SDK source; **unknown** = not established.

## 1. Summary for decisions

1. Card 1 is `sa_spdif`: a machine driver around CPU DAI `jz-asoc-aic-spdif` (Ingenic AIC S/PDIF TX block) plus a dummy codec `spdif dump`/`spdif dump dai`. It is playback-only, S16_LE/S24_LE, 1–2 channels, rate mask `0x7efe`. It exposes **no ALSA mixer controls**. (observed)
2. Card 1's machine callbacks are almost all logging stubs. Only `sa_spdif_snd_hw_params` does anything: it reads the PCM rate and calls `hbc2500_set_spdif_mode(1)` then `hbc2500_set_samplerate(rate)` on the HBC3000 FPGA driver. Its startup/shutdown/prepare/hw_free/trigger only print `[SA_SPDIF]...` and return 0. (observed)
3. Selecting S/PDIF is **not** a card 1 control. It is card 0's `Output Port Switch` value 0 (`r3pro_set_output`): DAC power off, FPGA GPO `IOL11A`=0, FPGA `set_dsp_mode(1)` → `hbc2500_set_spdif_mode(1)` + `hbc2500_enable`. Port switching and card 0/card 1 use shared FPGA globals. (observed)
4. The FPGA has a dedicated 11-entry S/PDIF clock table at `0x805b8934` (32k, 44.1k, 48k, 88.2k, 96k, 176.4k, 192k, 352.8k, 384k, 705.6k, 768k). A rate change is a 12-bit bit-banged SPI word to the FPGA, bracketed by GPIO 39 low/high. Unlisted rates fall through to the **last** entry (768000). (observed)
5. In this v2.2 kernel the AIC S/PDIF DAI (`jz_spdif_hw_params`) does **not** call `clk_set_rate`/`aic_set_rate` and does **not** program SPCFG2's sample-frequency fields; only channel/width/DMA/signedness are set. AIC clock is set once to 24 MHz in `jz_aic_probe`. Rate selection is only visible in the FPGA clock word (and that word is identical for 176.4/352.8/705.6 and for 192/384/768). How the AIC S/PDIF bit clock is actually derived is an open question. (observed + inferred; see §7)
6. `jz_spdif_startup` takes the AIC controller's single work-mode slot (`AIC_SPDIF_MODE=2`). Card 0's I2S DAI takes `AIC_I2S_MODE=1`. Starting card 1 while card 0 I2S is active returns `-EPERM`; similarly a busy AIC blocks the other mode. (observed for the mode API; inferred for the cross-card consequence)
7. Card 1 advertises low rates 8k/11.025k/16k/22.05k (mask includes bits 1–4) but the FPGA S/PDIF table has no entries below 32k; those rates fall through to 768000. It also does not advertise 64k (bit 8 clear) though analog table has it. Avoid low-rate S/PDIF on stock 2.2. (observed table/mask; inferred consequence)
8. A 12-bit HBC SPI write costs ~24 ms: 12 bits × two `__udelay(1000)` calls (1 ms each). So a card-1 `hw_params` rate change can block ~24 ms in addition to the FPGA stop/start GPIO toggles. (observed constants; inferred duration)

## 2. Card 1 objects and ALSA topology (observed)

| Object | Address / symbol | Evidence / content |
|---|---|---|
| Platform driver | `0x806dffc0` (`platform_driver`), probe `0x8040eea0` `snd_sa_spdif_probe`, remove `0x8040ee64` `snd_sa_spdif_remove`, name ptr `0x806dffd4` → `"sa_spdif"` at `0x8067c4d8` | Pointer dump of `0x806dffc0`; registered by `0x8070bcf4` `snd_sa_spdif_driver_init` → `platform_driver_register(0x806dffc0)`. |
| Platform device | `0x806e01b0` (`platform_device`), name `"sa_spdif"` | Registered by `0x8070bd14` `sa_spdif_device_init` → `platform_device_register(0x806e01b0)`. |
| Card struct | `0x806e0014`, name `"sa_spdif"`, dai_link ptr at `+0x98` = `0x806e0358`, `num_links` at `+0x9c` = 1 | `snd_sa_spdif_probe` stores `&pdev->dev` into `card+0xc`, then `snd_soc_register_card(0x806e0014)`. No controls/DAPM entries in the struct. |
| DAI link | `0x806e0358` | `name`=`stream_name`=`"SA SPDIF Dummy"` (`0x8067c51c`); CPU DAI name `"jz-asoc-aic-spdif"` (`0x806796fc`); codec name `"spdif dump"` (`0x80614e54`); codec DAI name `"spdif dump dai"` (`0x80679ed4`); platform name `"jz-asoc-aic-dma"` (`0x80614e98`); ops ptr at link+0x48 = `0x806e03a8`. |
| Machine ops | `0x806e03a8` | startup `0x8040ede0`, shutdown `0x8040edb0`, hw_params `0x8040ee14`, hw_free `0x8040ed7c`, prepare `0x8040ed48`, trigger `0x8040ed10`. |
| Codec platform driver | `0x806d0f00`; probe `0x8040b7e0` `spdif_dump_platform_probe`, remove `0x8040b7c0`, name `"spdif dump"` at `0x806d0f14`; init `0x8040b810` `dump_modinit` / exit `0x8040b7a0` `dump_exit` | Probe calls `snd_soc_register_codec(dev, &codec_drv=0x807810e0, &dai_drv=0x806d0f58, 1)`. |
| Dummy codec driver | `0x807810e0` (BSS, all zero) | No codec ops/controls/regmap; therefore **zero mixer controls on card 1**. |
| Dummy codec DAI | `0x806d0f58`, name `"spdif dump dai"`, no ops | Playback capability words: `0x806d0fb0`=`0x44`, `0x806d0fb8`=`0x7efe`, channels `1`/`2` at `0x806d0fc4`/`0xc8`; capture zero. |
| CPU DAI platform driver | `0x806d0dc0`; probe `0x80409fa0` `jz_spdif_platfrom_probe`, remove `0x80409f58`, name `"jz-asoc-aic-spdif"` at `0x806d0dd4`; init `0x8040b738` `jz_spdif_init` | `platform_driver_register(0x806d0dc0)`. |
| CPU DAI component | `0x805b82b0` `{ .name = "jz-spdif" }`, DAI driver `0x806d0e28`, count 1 | `snd_soc_register_component(dev, 0x805b82b0, 0x806d0e28, 1)`. DAI driver has no explicit name word (0 at `0x806d0e28`), probe `0x8040b758` `jz_spdif_probe`, ops `0x806d0eb0`. |
| CPU DAI capability | `0x806d0e80`=`0x44`, `0x806d0e88`=`0x7efe`, channels `0x806d0e94`=1 / `0x806d0e98`=2 | Same formats/rates/channels as dummy codec; capture struct zero. |
| CPU DAI ops | `0x806d0eb0`: startup `0x8040ad84`, shutdown `0x8040ac5c`, hw_params `0x8040a728`, trigger `0x8040a064` | Only these four DAI ops. |

How the CPU DAI device gets created (observed): `jz_aic_probe` (`0x80406af0`) registers two child platform devices with `platform_device_register_full`:
- `"jz-asoc-aic-i2s"` (`0x806796d0`) at `0x80406c98` → stored in `aic+0x4c`.
- `"jz-asoc-aic-spdif"` (`0x806796fc`) at `0x80406d08` → stored in `aic+0x50`.
Both receive `platform_data = &aic->subdev_pdata` (`aic+0x48`, a `dma_base`). `jz_spdif_platfrom_probe` reads `pdev->dev.parent` as `jz_spdif->aic`, and sets `tx_dma_data.dma_addr = *(platform_data) + 0x94` (`SPFIFO`; offsets from `asoc-aic-v13.h`). It allocates a 0x10-byte private struct via `devm_kzalloc`, creates the sysfs attribute, and registers the component.

Interpreting capability masks (observed values, standard ASoC bit definitions):
- `0x44` = `SNDRV_PCM_FMTBIT_S16_LE (0x4) | SNDRV_PCM_FMTBIT_S24_LE (0x40)`.
- `0x7efe` = rates bits 1–7 and 9–14 = 8000, 11025, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000. Missing 64000 (bit 8); 705600/768000 (bits 15/16) are not advertised.
- Channels min/max 1/2; playback only (capture struct all zero).

Boot-log corroboration: `docs/research/audio.md` §4 records card 1 `sa_spdif` and `/proc/asound/card1/pcm0p/sub0/hw_params` as the S/PDIF path (observed there; matches the playback-only structures here).

## 3. Machine driver (`sa_spdif`) callbacks

All addresses below are in `0x8040ed10`–`0x8040eee0`.

| Callback | Address | Behaviour (observed) |
|---|---|---|
| `sa_spdif_snd_trigger` | `0x8040ed10` | `move a3,a1` (cmd), `printk("[SA_SPDIF]%s %s %d\n", "sa_spdif", "sa_spdif_snd_trigger", cmd)`, return 0. **No hardware action.** |
| `sa_spdif_snd_prepare` | `0x8040ed48` | `printk("[SA_SPDIF]%s %s\n", ...)` stub, return 0. |
| `sa_spdif_snd_hw_free` | `0x8040ed7c` | same logging stub, return 0. |
| `sa_spdif_snd_shutdown` | `0x8040edb0` | same logging stub, return 0. |
| `sa_spdif_snd_startup` | `0x8040ede0` | same logging stub, return 0. |
| `sa_spdif_snd_hw_params` | `0x8040ee14` | `s0 = *(u32 *)(params + 0x128)` (**params_rate**; same offset jz_spdif_hw_params logs as `rate:%u`); `printk("[SA_SPDIF]%s %s\n", "sa_spdif", "sa_spdif_snd_hw_params")`; `hbc2500_set_spdif_mode(1)`; `hbc2500_set_samplerate(s0)`; return 0. **No validation**, no DAC/GPIO/port action. |

`params + 0x128` is `snd_pcm_hw_params.rate` in this 3.10 ABI: `jz_spdif_hw_params` loads the same offset and prints it as `rate:%u`. (observed; inferred field name from ALSA 3.10 layout)

Strings: format `[SA_SPDIF]%s %s %d\n` at `0x8067c4c4`, `[SA_SPDIF]%s %s\n` at `0x8067c4e4`, module tag `"sa_spdif"` at `0x8067c4d8`, function names at `0x805b8c20`/`0x805b8c68` etc.

Consequences (inferred):
- Reading/writing card 1 PCM never enables the FPGA or selects output port 0. If the FPGA was never enabled (port 0 never selected / card 0 never powered it), `hbc2500_set_samplerate` still toggles GPIO 39 and bit-bangs a word, but the GW1N has no bitstream loaded and no `hbc2500_enable`; whether that has any effect is unknown.
- Machine driver `trigger` is a no-op; the CPU DAI's `jz_spdif_trigger` is the real trigger.
- Machine driver has no rate validation; arbitrary `params_rate` would be passed straight to the FPGA table lookup.

## 4. CPU DAI `jz-spdif` (AIC S/PDIF transmitter)

### 4.1 DAI probe `jz_spdif_probe` `0x8040b758` (observed)
It is only `if (jz_spdif_debug != 0) printk("SPDIF: Enter %s\n", __func__); return 0;`. `jz_spdif_debug` is global `0x807810d0` (also checked in all other jz_spdif functions). Unlike the SDK `jz_spdif_probe` (which wrote AIC registers), the v2.2 kernel does the S/PDIF AIC initialization in `jz_spdif_startup`.

### 4.2 `jz_spdif_startup` `0x8040ad84` (observed)
1. `jz_spdif = dev_get_drvdata(dai->dev)` (dai at `a1`), `aic = jz_spdif->aic`; `jz_spdif_debug` logging (uses `substream->stream` to print playback/capture).
2. Clears global flag at `0x807810d4`.
3. Calls `aic_set_work_mode(aic, 2 /*AIC_SPDIF_MODE*/, 1)`. If return != 2 → `dev_warn(..., "Aic now is working on %s mode, open spdif mode failed\n", aic_work_mode_str(ret))` at `0x8040ae40` (string `0x80679e44`) and returns `-EPERM` (`-1`).
4. If `substream->stream != 0` (capture) → prints `"SPDIF: SPDIF is not a capture device!\n"` (`0x80679d5c`) and returns `-EINVAL` (`-22`).
5. Configures the AIC S/PDIF transmitter (read-modify-writes on `jz_aic->vaddr_base`, offset 0xc of the AIC struct; register offsets from `asoc-aic-v13.h`):
   - `AICCR` (`+0x04`): clears bits 14,15 (TDMS/RDMS DMA disables), 1 (ERPL), 0 (EREC), 2 (ENLBF) — `0x8040ae64`–`0x8040af78`.
   - `AICFR` (`+0x00`): sets AUSEL bit4=1 (`0x8040afdc`–`0x8040b008`); clears ICDC bit5=0 (`0x8040b010` and repeated at `0x8040b050`); clears bit2 (BCKD) at `0x8040b0fc`; clears bit1 (SYNCD) at `0x8040b148`; at `0x8040b190`–`0x8040b1b8` clears then sets bit11 (SYSCLKD=1).
   - `I2SCR` (`+0x10`): at `0x8040b0a0`–`0x8040b0e0` clears bit17 then sets bit17 (RFIRST=1, send right first).
   - `SPCFG1` (`+0x8c`): clears CH1_NUM bits4–7 (`0x8040b25c`), CH2_NUM bits0–3 (`0x8040b2a4`), SRC_NUM bits8–11 (`0x8040b2ec`); sets TRIG bits12–13 = 3 (`0x8040b334`–`0x8040b34c`); clears bit17 (INIT_LVL) at `0x8040b380`–`0x8040b3a8`. (This differs slightly from the SDK source: binary sets TRIG=3 and leaves CH2_NUM cleared.)
   - `SPCFG2` (`+0x90`): clears bit0 (CON_PRO=0), clears bit1 (AUDIO_N=0; again at `0x8040b3c8`), clears bit2 then sets bit2 (COPY_N=1) at `0x8040b40c`–`0x8040b434`, clears bit3 (PRE=0) at `0x8040b454`, clears bits6–7 (CH_MD=0) at `0x8040b49c`, clears bits8–15 (CAT_CODE=0; mask `0xffff00ff` built as `0xffff7fff - 0x7f00`) at `0x8040b4e4`, clears bits16–17 (CLK_ACU=0) at `0x8040b528`, clears bits19–21 then sets bit19 (SAMPL_WL=1, 16-bit default) at `0x8040b56c`–`0x8040b5a0`. It does **not** write ORG_FRQ (bits22–25) or FS (bits26–29).
   - `SPCTRL` (`+0x84`): clears bit12 INVALID (`0x8040b5bc`–`0x8040b5e8`), sets bit1 M_TRIG (`0x8040b608`), sets bit0 M_FFUR (`0x8040b650`), sets bit10 SPDIF_I2S (`0x8040b698`–`0x8040b6c0`).
6. If `jz_spdif_debug != 0`, prints `"SPDIF: Start set AIC<SPDIF> register ...\n"` (`0x80679e7c`) at `0x8040b6f4`; returns 0.

Note: there is no write to `SPENA` (`+0x80`) in startup; SPENA is enabled in trigger.

### 4.3 `jz_spdif_shutdown` `0x8040ac5c` (observed)
1. Reads `SPENA` (`+0x80`) and clears bit0.
2. Calls `aic_set_work_mode(aic, 2, 0)`; then `tne zero, v0, 0xc` (kernel BUG trap) if the return is non-zero — i.e., it BUGs if AIC did not return to `AIC_NO_MODE(0)`. (matches SDK `BUG_ON(work_mode != AIC_NO_MODE)`)
3. Sets global `0x807810d4 = 1`.
4. Reads `AICFR` (`+0x00`) and clears bit0 (ENB=0).
5. No call to `jz_spdif_stop_substream` (unlike SDK source); shutdown itself does not drain/disable transmit DMA.

### 4.4 `jz_spdif_hw_params` `0x8040a728` (observed)
Arguments: `substream` (`a0`/s4), `params` (`a1`/s1), `dai` (`a2`/s3).
- `channels = params_channels(params)` read at `params+0x11c` into `s2`.
- `rate = params_rate(params)` loaded from `params+0x128` into `fp`, only used in a `printk`. **No rate-dependent code or clock call.**
- Reconstructs the ALSA format index from `params+0x24`/`+0x28`; calls `snd_pcm_format_width(fmt)` → `s7` (16 or 24). Calls `snd_pcm_format_signed(fmt)` later.
- Validation: `(1 << fmt_index) & 0x44` must be non-zero (S16_LE/S24_LE) and `channels < 3`; else `dev_err(..., "hw params not inval channel %d params %x\n")` (`0x80679e24`? actually format string at `0x806799f4`) and return `-EINVAL` (`-22`).
- If `substream->stream != 0` (capture) → `printk("SPDIF: SPDIF is not a capture device!\n")`, return `-EINVAL`.
- Always logs `jz_spdif_hw_params, rate:%u\n` (format `0x80679e14`, tail of `"SPDIF: Enter %s, substream(%p) = %s, rate:%u\n"`); if `jz_spdif_debug`, first logs the longer string (`0x80679de4`).
- `AICCR` (`+0x04`): bits24–26 = `(channels - 1)` (`0x8040a8f4`–`0x8040a93c`).
- Width:
  - 16-bit (`s7==0x10`): `SPCFG2` (`+0x90`) clears bit18 MAX_WL=0 and bits19–21, sets bit19 SAMPL_WL=1; `s2 = 2`.
  - 24-bit (`s7==0x18`): clears bit18, clears bits19–21, sets bit18 MAX_WL=1 and bits19–21=5 (24-bit); `s2 = 4`.
  - other widths: `dev_err` + `-EINVAL`.
- DMA/trigger setup: `jz_spdif` struct: `[+8] = buswidth = s2` (2 or 4), `[+0xc] = max_burst = s2 << 4` (32 or 64). It computes `div = max_burst / buswidth = 16`, `trigger = (32 - div)/2 - 1 = 7`, and writes `AICFR` bits16–20 (TFTH) = 7 (`0x8040aab8`–`0x8040ab24`). It sets `dai->playback_dma_data` (dai+0x98) to `&jz_spdif->tx_dma_data` (`jz_spdif+4`) (`0x8040ab28`–`0x8040ab34`). (`tx_dma_data.dma_addr` was set at probe to `dma_base + 0x94`.)
- Signedness: `snd_pcm_format_signed(fmt)`; if signed → clears `SPCTRL` (`+0x84`) bit13 SIGN_N; if unsigned → sets bit13 (`0x8040ab80`–`0x8040ac24`).
- Returns 0.
- **Not present in v2.2 binary** (compared with SDK source): `clk_set_rate(cgu_aic_clk, rate)`, `writel(0xa, I2C_CPM_VALID=0xb0000070)`, `__i2s_stop_bitclk/start_bitclk`, `spdif_select_ori_sample_freq` (SPCFG2 bits22–25), `spdif_select_sample_freq` (SPCFG2 bits26–29). I verified these are absent from the whole function's call list and register offsets.

### 4.5 `jz_spdif_trigger` `0x8040a064` (observed)
Uses `substream->runtime->private_data` (`prtd`, from `substream->runtime` + 0xe4) and `dev_get_drvdata(dai->dev)`. Switch on `cmd`:
- Start cases {1 START, 4 PAUSE_RELEASE, 6 RESUME} (compiler switch at `0x8040a0dc`–`0x8040a108`, masks `0x4a00`/`0x9400`; ALSA enum STOP=0, START=1, PAUSE_PUSH=3, PAUSE_RELEASE=4, SUSPEND=5, RESUME=6):
  - if `prtd->stopped_pending` (offset 0x10) != 0 → return `-EPIPE` (`-32`).
  - if `substream->stream != 0` → printk `"SPDIF: SPDIF is not a capture device!"` and return `-EINVAL`.
  - `SPCTRL` (`+0x84`) bit11 SFT_RST = 1 (`0x8040a174`–`0x8040a1b0`); poll `SPCTRL & 0x800` until clear, timeout loop count `0x1000`; on timeout logs `"\t*** spdif reset error state:0x%x\n"` (`0x80679dc0`).
  - `AICFR` (`+0x00`) bit0 ENB = 1 (`0x8040a1fc`–`0x8040a23c`).
  - `SPENA` (`+0x80`) bit0 = 1 (`0x8040a248`–`0x8040a284`).
  - `SPSTATE` (`+0x88`) bit0 F_FFUR cleared (`0x8040a290`–`0x8040a2cc`).
  - `SPCTRL` bit15 DMA_EN = 1 (`0x8040a2e0`–`0x8040a310`).
  - return 0.
- Stop cases {0 STOP, 3 PAUSE_PUSH, 5 SUSPEND}:
  - if `prtd->stopped_pending != 0` → return 0.
  - if `substream->stream != 0` → printk + return 0.
  - if `jz_spdif_debug` → clear `AICCR` bit5 ETUR interrupt (`0x8040a3a4`–`0x8040a3e4`).
  - if `SPCTRL & 0x8000` (DMA_EN) is set: clear bit15 (`0x8040a414`–`0x8040a448`), clear `SPSTATE` bit0, then loop up to 100× with `udelay(1000)` testing `SPSTATE & 1`; timeout prints `"\t*** spdif test underrun error\n"` (`0x80679da0`).
  - then `SPCTRL` bit11 SFT_RST set and polled clear (timeout 100× udelay 1000), timeout prints `"*** spdif reset error state:0x%x"`; source's SDK did not reset on stop, so this is a v2.2 difference.
  - conditionally clear `SPENA` bit0 only when global `0x807810d4 != 0` (`0x8040a614`–`0x8040a664`); that flag is set to 1 by `jz_spdif_shutdown` and cleared to 0 by `jz_spdif_startup`.
  - clear `SPSTATE` bit0 (`0x8040a668`–`0x8040a6ac`).
  - return 0.
- Other cmds (2 and >=7) fall through and return 0 (no-op).

### 4.6 Sysfs register dump (observed)
`jz_spdif_platfrom_probe` calls `device_create_file(dev, &dev_attr at 0x806d0e14)`:
- `0x806d0e14`: name ptr `0x80679ebc` `"spdif_regs"`, mode `0x124` (0444), show = `0x80409e00` `jz_spdif_regs_show`.
`jz_spdif_regs_show` ignores `buf`, reads AIC registers through `jz_aic->vaddr_base` (AIC_FR `0x00`, AIC_CR `0x04`, SPCTRL `0x84`, AICSR `0x14`, SPSTATE `0x88`, SPCFG1 `0x8c`, SPCFG2 `0x90`) and prints them with `pr_info` (so reading the file returns 0 bytes but dumps lines to dmesg). Path in sysfs is under the dynamically created `jz-asoc-aic-spdif` platform device (likely `/sys/devices/platform/jz-asoc-aic-spdif/spdif_regs`; exact parent path not runtime-verified).

### 4.7 AIC work-mode lock (`aic_set_work_mode` `0x80407164`, observed)
- `dev_get_drvdata(dev)` → `struct jz_aic`; spinlock at `jz_aic+0x30`; work-mode field at `jz_aic+0x40`.
- Modes: `0` no mode, `1` I2S, `2` S/PDIF, `3` AC97 (from `aic_work_mode_str` `0x8040711c` returning strings at `0x8061480c/0x80614850/0x806148b0/0x806148bc`; enum order confirmed by source `enum aic_mode`).
- On enable (`a2 != 0`): if a mode in 1..3 is requested and current mode == 0, set current = requested; otherwise leave unchanged and return current mode.
- On disable (`a2 == 0`): if current == requested, set current = 0; return current mode.
- `jz_i2s_startup` (`0x804086fc`) and `jz_spdif_startup` (`0x8040ad84`) are the only callers (plus their shutdowns). Therefore card 0 I2S and card 1 S/PDIF cannot both hold the AIC at once. (observed; cross-card consequence inferred)
- `jz_aic_probe` sets the AIC clock to `0x016e3600` = 24,000,000 Hz (`0x80406dac`–`0x80406dc4`, `clk_set_rate`/`clk_enable`) once at probe. `aic_set_rate` (`0x804071f4`) exists and is called only from `jz_set_sysclk` (`0x80408b9c`, I2S); the S/PDIF DAI never calls it. (observed)

## 5. HBC3000 FPGA S/PDIF path

### 5.1 State and register words (observed)
Global state in the HBC driver:
| Address | Meaning | Reset value |
|---|---|---|
| `0x807812e0` | `struct hbc_pdata *` stored by `hbc3000_probe` (`0x8040bf14`) | 0 (set at probe) |
| `0x807812e4` | enabled flag (bitstream loaded/powered) | 0 |
| `0x807812e8` | 16-bit shadow "group0"/clock control word (written by enable/suspend/resume paths) | 0 |
| `0x807812ea` | 16-bit GPO shadow word (`hbc2500_set_gpo_v2/v3`) | 0 |
| `0x807812ec` | `spdif_mode` byte: 0 = analog/I2S table, nonzero = S/PDIF table | 0 |
| `0x806dbc58` | `codec_type` (analog table selector) | 3 |
| `0x806dbc5c` | last requested samplerate (also used by `hbc2500_enable`/`set_spdif_rx_sample_rate`) | 44100 (`0xac44`) |
| `0x807810d0` | `jz_spdif_debug` (module param-like) | 0 |
| `0x80697958` | HBC platform_data (pointers + GPIOs) | — |

Platform data at `0x80697958` (observed):
- `+0x00` `0x8001211c` `hbc2500_port_init`, `+0x04` `0x80011ea0` `hbc2500_port_done`, `+0x08` `0x8001207c` `hbc2500_hw_enable` (callbacks).
- `+0x18`=46 TDI, `+0x1c`=44 TDO, `+0x20`=45 TMS, `+0x24`=47 TCK, `+0x28`=41 CS, `+0x2c`=42 CLK, `+0x30`=40 SDO, `+0x34`=39 RESET (mapping confirmed by the probe error strings at `0x8067be24`..`0x8067bfd4`).

### 5.2 Mode and rate functions
- `hbc2500_set_spdif_mode(arg)` `0x8040ca28`: `printk("[HBC3K] %s %s\n", "hbc2500_set_spdif_mode", arg ? "enable" : "disable")`; stores `(u8)arg` at `0x807812ec`; returns 0. **No hardware write.**
- `hbc2500_set_samplerate(rate)` `0x8040c448`:
  1. Prints `"[HBC3K] hbc2500_set_samplerate samplerate = %d spdif:%s\n"` (`0x8067c040` with string `0x80614ae0` "enable" or `0x8065a0d4` "disable").
  2. Stores `rate` at `0x806dbc5c`.
  3. If `spdif_mode != 0` (`0x807812ec`): selects table `0x805b8934`, count `11` (`0xb`), `imode=1`; prints `"[HBC3K] imode = %d cfg_count:%d codec_type: %d\n"` (`0x8067c068`) with imode=1, count=11, `codec_type` global.
  4. Linear search for `rate`; if not found, pointer remains at entry 10 (last entry, 768000) — fallback to 768000 (observed loop `0x8040c5f8`–`0x8040c61c`).
  5. Builds 12-bit word from the 8-byte entry `{ u32 rate; u8 f4; u8 f5; u8 f6; u8 f7; }`:
     `word = ((f4 & 3) << 10) | ((s8)f5 << 9) | ((f6 & 3) << 7) | ((f7 & 0xf) << 3) | s0`
     where `s0=1` for S/PDIF mode (analog branch uses other `s0` values).
  6. `printk("[HBC3K] %s samplerate:%d 0x%04x End\n")` after write (`0x8067c098`), naming the table entry rate.
  7. Hardware sequence: `hbc2500_stop()` (GPIO pdata+0x34 / GPIO 39 = 0), `hbc3000_spi_write(word)`, `hbc2500_start()` (GPIO 39 = 1).

S/PDIF table at `0x805b8934` (observed, 11 entries, 8 bytes each; all have f4=0, f6=0):

| Rate | bytes f4..f7 | 12-bit word | 44.1/48 family |
|---:|---|---:|---|
| 32000 | `00 01 00 02` | `0x211` | 48k |
| 44100 | `00 00 00 01` | `0x009` | 44.1k |
| 48000 | `00 01 00 01` | `0x209` | 48k |
| 88200 | `00 00 00 00` | `0x001` | 44.1k |
| 96000 | `00 01 00 00` | `0x201` | 48k |
| 176400 | `00 00 00 04` | `0x021` | 44.1k |
| 192000 | `00 01 00 04` | `0x221` | 48k |
| 352800 | `00 00 00 04` | `0x021` | 44.1k |
| 384000 | `00 01 00 04` | `0x221` | 48k |
| 705600 | `00 00 00 04` | `0x021` | 44.1k |
| 768000 | `00 01 00 04` | `0x221` | 48k |

Notes:
- The S/PDIF table is distinct from the analog table0 at `0x805b86b4` (13 entries, includes DSD rates and mode=1/3 encodings and max 384k); S/PDIF table has no DSD entries, adds 705.6/768k, and uses mode bits=0, imode=1.
- Words repeat exactly: 176400/352800/705600 all `0x021`; 192000/384000/768000 all `0x221`. The FPGA word therefore does not encode those three rates distinctly. (observed)
- The loop's out-of-table fallback is the last entry (`768000`, word `0x221`), so 8k/11.025k/16k/22.05k (advertised in `0x7efe`) and any other unlisted rate get the 768k word. (observed)
- `hbc2500_set_spdif_rx_sample_rate` (`0x8040cb98`) only stores its arg at `0x806dbc5c`; no callers found. `hbc2500_set_input_select` (`0x8040ca80`) compares `"I2S"`/`"SPDIF_RX0"`/`"SPDIF_RX1"` strings (`0x8067c134/138/144`) and writes `SPCTRL`/`SPCFG1`; no callers found. These belong to an unused S/PDIF RX/input-select API on this build. (observed)

### 5.3 `hbc3000_spi_write` `0x8040c17c` (observed)
- GPIOs from pdata `0x807812e0`: drives SDO (`+0x30` = GPIO 40) and CLK (`+0x2c` = GPIO 42), CS (`+0x28` = GPIO 41).
- Sequence: SDO=0, CLK=0, CS=0; loop 12 times: CLK=0; drive SDO to bit `word & 0x800`; `__udelay(1000)`; CLK=1; `word <<= 1`; `__udelay(1000)`; then SDO=0, CS=1.
- So it sends 12 bits MSB-first with a 1 ms half-period (2 ms/bit, ~24 ms per word) using `__udelay(1000)` (`0x3e8`), not a microsecond-scale delay. (observed constants; duration inferred assuming `__udelay` is microseconds as in Linux)
- `hbc2500_start` (`0x8040c2fc`) sets GPIO 39 high; `hbc2500_stop` (`0x8040c324`) sets GPIO 39 low. `hbc2500_disable` (`0x8040c34c`) clears GPIOs 40,42,41,39, calls pdata callback at +8 (`hbc2500_hw_enable`?) with 0, clears enabled flag, prints `[HBC3K] hbc3000 disable`. (observed)

### 5.4 `hbc2500_set_gpo_v2` `0x8040c918` (observed)
- Compares `a0` with string `"IOL11A"` at `0x8067c0fc`; only if equal: updates `GPO shadow` `0x807812ea` bit0 = `a1`, and calls `hbc3000_spi_write(0x400 | shadow)`. Returns 0 either way.
- `hbc2500_set_gpo_v3` (`0x8040c994`) uses a separate 10-entry name table (not used by the S/PDIF calls found).

### 5.5 `hbc2500_enable` `0x8040c6ac` (observed)
- Prints `"[HBC3K] hbc3000_enabled\n"` (`0x8067c0c0`).
- If `0x807812e4` (enabled flag) != 0: writes an updated group0 word derived from `0x807812e8` via `hbc3000_spi_write` and returns (fast path; exact shadow masking at `0x8040c6e8`–`0x8040c724`).
- First-time path:
  - sets pdata GPIOs `+0x30`(SDO)=0, `+0x2c`(CLK)=1, `+0x28`(CS)=1, `+0x34`(RESET/GPIO39)=0, calls `jz_gpio_set_func(0x24=36, 6)`, invokes pdata callback `+8` (`hbc2500_hw_enable`) with 1, waits loop 0x33 × `__udelay(1000)` (~51 ms).
  - Calls `hbc3000_program_ram` (`0x8040bc20`), up to 3 attempts, with `msleep(1000)` between attempts. `hbc3000_program_ram` reads JTAG IDCODE (expects `0x0900281b` at `0x8040bc74`), checks user code, and streams `0xac` (172) pages × `0x100` (256) bytes = 44,032 bytes from `0x806d1000` ("GW1N" bitstream) over JTAG bit-banged GPIOs (pdata +0x18 TDI, +0x1c TDO, +0x20 TMS, +0x24 TCK).
  - Sets `jz_gpio_set_func(0x24, 1)`.
  - Writes group0 shadow word `0x807812e8` (sets bits 10,11 `0xc00`, clears bits 7–9) via `hbc3000_spi_write`; writes GPO word `0x400 | 0x807812ea`; calls `hbc2500_set_samplerate(*(u32*)0x806dbc5c)` (uses current `spdif_mode` and last rate; initial 44100); sets `0x807812e4=1`; returns 1.
- `hbc3000_probe` (`0x8040bf14`) requests all GPIOs and installs `hbc3000_set_jtag_io`; it does not itself load the bitstream; `hbc3000_driver_init` (`0x8040bec8`) registers `platform_driver` at `0x806dbc04` (name `"hbc2500"` `0x806134f8`; platform device at `0x80697750`).

### 5.6 Interaction with card 0 port selection (`r3pro_set_output` `0x8040eb3c`, observed)
Card 0's `Output Port Switch` (`"Output Port Switch"` at `0x8067c40c`, put handler `0x8040ecec` `r3pro_output_put` → `r3pro_set_output`) has port value 0 = S/PDIF:
- waits while output-lock bit (`r3pro+0x18 & 1`) is set (msleep 10);
- if value changed, powers DAC down (`es9218_core_set_power_state(0)`), sleeps 30 ms;
- for port 0 (`s1==0`): `hbc2500_set_gpo_v2("IOL11A", 0)` (`0x8040ebf8`) then `set_dsp_mode(r3pro_priv, 1)` (`0x8040ec4c`).
- `set_dsp_mode` `0x8040e910`:
  - arg 1: `hbc2500_set_spdif_mode(1)` then `hbc2500_enable()` (`0x8040e960`–`0x8040e970`) → S/PDIF/FPGA enabled;
  - arg 2: `hbc2500_set_spdif_mode(0)`, `hbc2500_enable()`, `hbc2500_start()` (`0x8040e978`–`0x8040e994`) → analog path;
  - arg 0: `hbc2500_disable()` (`0x8040e998`).
- ports 1/2 (line/3.5 mm): `hbc2500_set_gpo_v2("IOL11A",0)`, `es9218_set_hp_bal_mode(0)`, `set_dsp_mode(2)`.
- port 3 (balanced): `hbc2500_set_gpo_v2("IOL11A",1)`, `es9218_set_hp_bal_mode(1)`, `set_dsp_mode(2)`.
- ports 4/6 (off) and 5 (off + supplies): `hbc2500_set_gpo_v2("IOL11A",0)`, `set_dsp_mode(0)`.

So the stock S/PDIF bring-up order is: select card 0 `Output Port Switch` 0 (loads bitstream if first time, sets GPO `IOL11A`=0, enables FPGA with `spdif_mode=1` and current last rate), then play on card 1 `sa_spdif` (sets AIC TX format + FPGA clock word for the requested rate). Conversely card 1 hw_params can flip the global `spdif_mode` byte to 1 and write a S/PDIF clock word even while port 0 was never selected; whether that has side effects on the analog path is untested. (observed + inferred)

Card 0's analog `r3pro_hw_params` (`0x8040e5b0`) calls `hbc2500_set_spdif_mode(0)` then `hbc2500_set_samplerate(rate)`, so opening/playing card 0 can also reset the shared `spdif_mode` byte to 0. (observed)

## 6. Formats, rates, controls, userspace notes

- Card 1 PCM: playback only; S16_LE/S24_LE (fmtbits 0x44), 1–2 channels, rate mask `0x7efe` (8k…384k except 64k; see §2). S24_LE in a 32-bit word is the only hi-res format; no S32_LE. Native DSD is not supported on card 1 (no DSD rate in S/PDIF table/DAI; DSD is card 0 device 1).
- `jz_spdif_hw_params` does not set a rate; `sa_spdif_snd_hw_params` passes the raw ALSA rate to the FPGA. No validation against the FPGA table.
- Controls: card 1 has **no mixer controls** (no snd_kcontrol_new entries in machine/codec structs; dummy codec_driver is zero-filled BSS). S/PDIF output is selected by card 0 `Output Port Switch`=0. I found no kernel volume/mute control for the S/PDIF path; stock `hiby_player` contains strings `"SPDIF Output"`, `"SPDIF_MAX_VOLUME"`, `"SPDIF_MAX_192K"` (observed in rootfs binary, logic not traced by this role), suggesting userspace caps/enables S/PDIF and handles software volume itself. Note kernel FPGA table supports up to 384k advertised (768k in table) despite that string.
- `jz_spdif` sysfs `spdif_regs` is 0444 and dumps to dmesg via `pr_info`, not to the read buffer; do not expect useful file contents.
- Boot log card name `sa_spdif` and `pcm0p` path: consistent with structures here (observed boot log in `docs/research/audio.md`).

## 7. Open questions / risks (all static, untested)
1. **AIC rate clock:** `jz_spdif_hw_params` never programs AIC clock/SPCFG2 FS fields. Where the S/PDIF bit clock comes from (fixed 24 MHz AIC clock, FPGA-supplied clock, or another path) is unknown. Do not assume card 1 S/PDIF will change pitch correctly across rates without an on-device test. This is the biggest functional gap in the static picture.
2. **High-rate encoding:** 176.4/352.8/705.6 share word `0x021` and 192/384/768 share `0x221`; whether the FPGA distinguishes them by another path (or whether only 44.1/48-family word matters) is unknown.
3. **Low-rate fallback:** advertised 8k–22.05k map to the 768000 table entry; testing/avoiding low-rate S/PDIF on card 1 is warranted. The 64k rate is not advertised even though analog table has it.
4. **Port ordering:** card 1 hw_params does not call `hbc2500_enable` or set GPO `IOL11A`; playing card 1 without card 0 `Output Port Switch`=0 may leave FPGA unpowered/unprogrammed or route wrong. The safe stock-like sequence is port 0 first, then card 1 PCM.
5. **Card 0/card 1 exclusivity and shared globals:** AIC work mode allows only one of I2S/S/PDIF; shared `spdif_mode`/last-rate globals have no apparent locking across the two machine drivers (only `aic_set_work_mode` has a spinlock). Concurrent hw_params or port switches may race. Whether card 0's PCM/DSD device uses the same AIC work-mode slot was not traced here.
6. **Trigger stop quirks:** stop conditionally clears SPENA only when global `0x807810d4 != 0` (set by shutdown), and adds an SPDIF soft-reset + underrun wait with timeouts that differ from the SDK source. Whether this is intentional low-power/idle behaviour or a bug is unknown.
7. **Duration:** 12-bit SPI writes use 1 ms `__udelay` per half-bit (~24 ms per `hbc2500_set_samplerate` call), plus start/stop GPIO toggles; this is a latency/CPU-stall concern in `hw_params`. `hw_params` has no rate validation and will accept any core-permitted value.
8. **`hbc2500_enable` fast path and shadow masking** were only partially decoded (the first-enable path and `set_samplerate` path are clear); suspend/resume of HBC (`hbc3000_suspend/resume`) and `hbc2500_disable` interactions with S/PDIF not exercised here.
9. `hbc2500_set_input_select` / `hbc2500_set_spdif_rx_sample_rate` are present but uncalled; likely S/PDIF input support or leftovers; no S/PDIF capture path found on cards 0/1.

## 8. Evidence index (addresses to symbol / file)

File for all kernel addresses: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (base `0x80010000`, symbols confirmed via `nm -n`).

Card 1:
- `0x8070bcf4 snd_sa_spdif_driver_init` → `platform_driver_register(0x806dffc0)`
- `0x8070bd14 sa_spdif_device_init` → `platform_device_register(0x806e01b0)`
- `0x806dffc0` platform_driver (`probe=0x8040eea0 snd_sa_spdif_probe`, `remove=0x8040ee64`, name `0x8067c4d8 "sa_spdif"`)
- `0x806e0014` snd_soc_card; `0x806e0358` dai_link; `0x806e03a8` ops table
- `0x8040ed10 sa_spdif_snd_trigger`, `0x8040ed48 prepare`, `0x8040ed7c hw_free`, `0x8040edb0 shutdown`, `0x8040ede0 startup`, `0x8040ee14 hw_params`
- `0x8067c4c4 "[SA_SPDIF]%s %s %d\n"`, `0x8067c4e4 "[SA_SPDIF]%s %s\n"`, `0x8067c4d8 "sa_spdif"`, `0x8067c51c "SA SPDIF Dummy"`, `0x8067c4f8 "snd_soc_register_card failed %d\n"`
- `0x806d0f58` dummy codec DAI driver; `0x807810e0` zero codec_driver; `0x806d0fb0=0x44`, `0x806d0fb8=0x7efe`, `0x806d0fc4=1`, `0x806d0fc8=2`
- `0x8040b7e0 spdif_dump_platform_probe`, `0x8040b7c0 remove`, `0x8040b810 dump_modinit`, `0x8040b7a0 dump_exit`, driver `0x806d0f00`, name `0x80614e54 "spdif dump"`

CPU DAI (`jz-asoc-aic-spdif`):
- `0x806d0dc0` platform_driver; `0x80409fa0 jz_spdif_platfrom_probe`; `0x80409f58 remove`; `0x8040b738 jz_spdif_init`
- `0x80406af0 jz_aic_probe` creates child platform devices `"jz-asoc-aic-i2s"` (`0x806796d0`, `0x80406c98`) and `"jz-asoc-aic-spdif"` (`0x806796fc`, `0x80406d08`); sets AIC clock 24 MHz at `0x80406dac`–`0x80406dc4`
- `0x805b82b0` component driver {name `"jz-spdif"`}; `0x806d0e28` DAI driver; `0x8040b758 jz_spdif_probe` (log-only); capability `0x806d0e80=0x44`, `0x806d0e88=0x7efe`, `0x806d0e94=1`, `0x806d0e98=2`
- `0x806d0eb0` DAI ops; `0x8040ad84 startup`, `0x8040ac5c shutdown`, `0x8040a728 hw_params`, `0x8040a064 trigger`
- `0x80409e00 jz_spdif_regs_show`; attr `0x806d0e14` (`"spdif_regs"` `0x80679ebc`, mode `0x124`)
- `0x80407164 aic_set_work_mode`, `0x8040711c aic_work_mode_str`, `0x804071f4 aic_set_rate` (only I2S caller `jz_set_sysclk` `0x80408b9c`)
- AIC register offsets (SDK `asoc-aic-v13.h`): AICFR `0x00`, AICCR `0x04`, I2SCR `0x10`, AICSR `0x14`, SPENA `0x80`, SPCTRL `0x84`, SPSTATE `0x88`, SPCFG1 `0x8c`, SPCFG2 `0x90`, SPFIFO `0x94`, I2S_CPM_VALID `0xb0000070`

FPGA/HBC:
- `0x8040ca28 hbc2500_set_spdif_mode`; `0x8040c448 hbc2500_set_samplerate`; `0x8040cb98 hbc2500_set_spdif_rx_sample_rate` (unused); `0x8040ca80 hbc2500_set_input_select` (unused)
- `0x8040c2fc start`, `0x8040c324 stop`, `0x8040c34c disable`, `0x8040c6ac enable`, `0x8040c918 set_gpo_v2`, `0x8040c994 set_gpo_v3`, `0x8040c17c hbc3000_spi_write`, `0x8040bc20 hbc3000_program_ram`, `0x8040bf14 hbc3000_probe`, `0x8040bec8 hbc3000_driver_init` (driver at `0x806dbc04`), `0x8040eb3c r3pro_set_output`
- Globals: `0x807812e0` pdata ptr; `0x807812e4` enabled; `0x807812e8` group0 shadow; `0x807812ea` GPO shadow; `0x807812ec` spdif_mode; `0x806dbc58` codec_type=3; `0x806dbc5c` last rate=44100
- Platform data `0x80697958`; GPIOs `46 TDI,44 TDO,45 TMS,47 TCK,41 CS,42 CLK,40 SDO,39 RESET`
- S/PDIF table `0x805b8934` (11 entries); analog table `0x805b86b4` (13 entries); strings `0x80614ae0 "enable"`, `0x8065a0d4 "disable"`, `0x8067c040/068/098` logs, `0x8067c0fc "IOL11A"`, bitstream `0x806d1000` (44,032 bytes)
- Card 0 port switch: control string `0x8067c40c "Output Port Switch"`, put `0x8040ecec r3pro_output_put`, `0x8040e910 set_dsp_mode`, `0x8040e5b0 r3pro_hw_params` (sets mode 0 for analog)
