# HiBy R3 Pro: audio path and DAC control

Role: audio. Research date 2027-01-01. Everything here is static analysis or reading; **nothing was run on a device**.

Labels: **observed** = I inspected the artifact. **documented** = a source states it. **inferred** = my reading. **unknown** = not established.

## 1. What matters for decisions

1. Keep the stock kernel and the whole audio path can be driven through ordinary ALSA: two PCM devices plus six codec/card controls. A replacement player does not need HiBy's closed userspace to reach the DAC. (observed in the v2.2 kernel; not yet tested on hardware)
2. The volume, filter, DoP and output-select controls are in the kernel. EQ, MSEB, ReplayGain, MQA, DSD-to-PCM and the "gain" setting are in \`hiby_player\`. (observed / gain: inferred)
3. Replacing the kernel is much harder than replacing the UI. The FPGA bitstream and its driver are inside the stock kernel image, and I found no published source for them for this model.
4. One v2.2 kernel image contains drivers for CS43131, ES9218P and ES9219C and picks at boot. Software should detect the DAC, not assume it. The user's variant is **unknown**.
5. Two "obvious" controls do nothing on the ES9218/ES9219 path: \`Hardware Mute\` and \`isDSD\`. Mute with volume, or by stopping the stream.
6. Volume is **attenuation**: 0 is the loudest value. Writing 0 by mistake gives full output.

## 2. Evidence base

| Artifact | Identity | Covers |
|---|---|---|
| Stock firmware 2.2, \`uimage.bin\` | SHA256 f93e7bf62aa73a05598718a119ee9dc1afac08ff6ef5d4b8fabc479625a5f941 | name=r3pro, ver=2023-02-07. Linux 3.10.14, gcc 4.7.2 (Ingenic 2015.02), built 7 Feb 2023 |
| Stock firmware 2.2, \`system.ubi\` | SHA256 848bb2bcf1de69f0aed5329e2ea6434a97edb652a3dbba2ac1aac30931da7286 | same |
| Source of both | github.com/schrodienieur/hiby-r3-pro-firmware-tool @136f5ecb99f3b903312898fc6233025298e3fc0b, \`autoupdate/\` | community mirror, not fetched by me from HiBy |
| Extracted rootfs | \`third_party/audio/r3pro-fw22-rootfs\` | |
| Boot log | \`third_party/hw/rockbox/boot_log.txt\`, from https://www.rockbox.org/forums/index.php?topic=54867.0 | a unit that selects the ES9218 driver; thread is about a Saber 2022 |
| Rockbox | ec6bc3929ee6ce5305385844922139621de66a4e | |
| tierce-cf | 7233aa3e05d7c1b88d27e7a674663f60be6c642c | **original R3**, not R3 Pro |
| Ingenic kernel copy | github.com/hx1056211238/ingenic-linux-kernel3.10.14-x1000-v6.0-20170428 @4f1a99e1a644dbc2b8d5cfa47e844decc5b690f0 | generic X1000 SDK |

Kernel addresses below are virtual addresses in the v2.2 image (base 0x80010000), with names from its own kallsyms table.

**Version caution.** Everything kernel-side is v2.2. The firmware role reports (bus #23, community post) that v1.9 was for the 2022 model only and v1.7 for earlier models, so older kernels may differ.

## 3. Starting claims

| Claim | Verdict | Basis |
|---|---|---|
| X1000E, 64 MB, 128 MB NAND | consistent, documented | HiBy Saber spec page (X1000E, 64 MB, 1 Gbit). Rockbox FiioM3K wiki: X1000E is 1.0 GHz XBurst with 64 MB in-package |
| Linux 3.10.14 | confirmed, observed | kernel version string |
| 1600 mAh | documented | https://store.hiby.com/pages/hiby-r3-pro-saber-2022-specifications (Saber and Saber 2022) |
| Dual ES9218P | confirmed for the **Saber** | HiBy spec page. Kernel supports two chips, I2C 0x48 and 0x49 (observed) |
| ES9219 on 2022 | confirmed | HiBy 2022 page "Dual ES9219"; kernel has a separate ES9219 init table; hw role reports 2x ES9219C in photos |
| "R3 Pro" always has ES9218P | **refuted** | Kernel has a CS43131 path; hw role assigns it to the original R3 Pro |
| HBC3000 FPGA | confirmed | kernel driver and boot log |
| AXP202 | consistent | HiBy spec page; kernel reads jack state through AXP PMIC inputs |
| CW2015, panel, SSD2805C | not checked here | see hw and display reports |

## 4. Signal path

\`\`\`
player -> ALSA card 0 "r3pro"
   device 0  jz-asoc-aic-i2s  (PCM)  --\
   device 1  jz-asoc-pcm      (DSD)  ---> HBC3000 FPGA --I2S/DSD--> DAC 0x48 -> 3.5 mm
                                          | clock master   \------> DAC 0x49 -> added for 2.5 mm balanced
                                          | 22.5792 / 24.576 MHz
                                          \--> S/PDIF on USB-C
         ALSA card 1 "sa_spdif" -> jz-asoc-aic-spdif
\`\`\`

- **Cards** (observed in boot log): \`#0: r3pro\`, \`#1: sa_spdif\`. Links: \`es9218-hifi <-> jz-asoc-aic-i2s\` and \`es9218-hifi <-> jz-asoc-pcm\`.
- **The FPGA is clock master and the SoC is slave** (observed). \`r3pro_hw_params\` calls \`hbc2500_set_spdif_mode(0)\`, \`hbc2500_set_samplerate(rate)\`, then \`snd_soc_dai_set_fmt(0x1001)\` = I2S, codec-side master. This is the reverse of Rockbox's Shanling Q1, where the X1000 is master.
- The exact roles of the two DAC chips in balanced mode (one per channel, or one per polarity) are **unknown**.

### 4.1 HBC3000 (observed unless marked)

- It is a Gowin GW1N-1: driver checks IDCODE 0x0900281b. The part name for that ID comes from the hiby-custom-kernel header (documented).
- The 44,032-byte bitstream is **embedded in the kernel image** at 0x806d1000. The driver loads it into FPGA SRAM by bit-banged JTAG on enable, with interrupts off and up to 3 tries.
- GPIOs: TDI 46, TDO 44, TMS 45, TCK 47, reset 39, SDO 40, CS 41, CLK 42, power 43, 1.2 V power 72. Several also appear in the boot log.
- Control is by short serial words with 1 us delays. Clock word: \`reg<<10 | xtal<<9 | mode<<7 | div<<3 | imode\`.
- Loading with interrupts off could cause a visible UI stall when output is enabled. **inferred**; duration not measured.

### 4.2 Clock selection (table at 0x805b86b4, default codec type 3; observed)

| Rate | xtal,mode,div | | Rate | xtal,mode,div |
|---|---|---|---|---|
| 44100 | 0,1,3 | | 48000 | 1,1,3 |
| 88200 | 0,0,1 | | 96000 | 1,0,1 |
| 176400 | 0,3,0 | | 192000 | 1,3,0 |
| 352800 | 0,3,4 | | 384000 | 1,3,4 |
| DSD64 2822400 | 0,1,1 | | 32000 | 1,1,5 |
| DSD128 5644800 | 0,0,0 | | 64000 | 1,0,2 |
| DSD256 11289600 | 0,3,4 | | | |

xtal 0 is used for every 44.1k-family rate and 1 for every 48k-family rate. HiBy's store text states separate 22.5792 MHz and 24.576 MHz oscillators (documented, search snippet). **The app only has to open the PCM at the file's real rate**; the kernel selects the clock. There is no user clock control.

## 5. Formats and devices

| | Device 0 (I2S) | Device 1 (PCM port) |
|---|---|---|
| CPU DAI playback formats | S8, S16_LE, S24_LE, S20_3LE, S18_3LE | S8, S16_LE, custom format 53 |
| ES9218 codec formats | S16_LE, S24_LE, S32_LE, format 53 | same |
| **Usable** (inferred from the overlap) | **S16_LE, S24_LE** | **S16_LE, format 53 (DSD)** |

- Codec rates: 8 to 384 kHz (mask 0x7ffe, observed).
- Use S24_LE in a 32-bit word for hi-res. S32_LE should be refused on device 0 (inferred).
- **Native DSD:** device 1, ALSA format number 53, rate = DSD clock / 32: 88200 for DSD64, 176400 for DSD128, 352800 for DSD256. The kernel multiplies by 32 to choose the FPGA clock (observed). tierce-cf uses the same method on the original R3 (\`app/audio.c\`, \`dsd_force\` and \`open_pcm\`).
- Format 53 is not a standard ALSA name here. tierce-cf opens the device as 16-bit and then sets the hardware parameters by ioctl, because tinyalsa does not know the format.
- **DSD512 is outside the R3 Pro codec's rate mask** (it needs 705600). HiBy lists DSD64 to DSD256. tierce-cf offers DSD512 on the original R3, which does not carry over.
- **DoP:** reg 0x06 bit 3 is set in both init tables and by the \`DOP_EN\` control. Whether DoP frames pass the FPGA unchanged is **unknown**. Native DSD makes DoP unnecessary for local files.
- \`/etc/asound.conf\` contains only a comment, so there is no stock dmix or resampling plugin in the way (observed).

## 6. Controls

### 6.1 Kernel/ALSA controls, ES9218/ES9219 path (observed)

| Control | Range | Effect |
|---|---|---|
| \`Left Playback Volume\` | 0-255 | reg 0x0f. **0 = loudest**, 0.5 dB per step (step size from Rockbox es9218.h) |
| \`Right Playback Volume\` | 0-255 | reg 0x10, same |
| \`Digital Filter\` | 0-7 | reg 0x07 bits 7:5 |
| \`DOP_EN\` | 0/1 | reg 0x06 bit 3 |
| \`Hardware Mute\` | 0/1 | **No effect**: \`es9218_mute_put\` (0x804054b4) only logs |
| \`isDSD\` | 0/1 | **No effect** |
| \`Output Port Switch\` (card) | 0-6 | see 7 |

Filter names, from Rockbox \`firmware/export/es9218.h\` lines 147-154: 0 linear fast, 1 linear slow, 2 minimum fast, 3 minimum slow, 4 apodizing 1, 5 apodizing 2, 6 hybrid fast, 7 brick wall. That they hold for the ES9219C is **inferred**.

Mute is automatic: stream start, resume and unpause unmute; stop mutes by writing 0xfe to both volumes and setting reg 0x07 bit 0. Volume writes made while muted are kept and applied on unmute.

The CS43131 path has Left/Right Playback Volume and Digital Filter (three controls). I did not fully trace it; do not assume the same scale or filter order.

### 6.2 What is not exposed (observed)

No ALSA control exists for analog gain, amplifier mode, or LowFi/bypass. The driver sets them once from an init table each time the DAC powers up.

| Register | Meaning | ES9218 table (0x806d064c) | ES9219 table (0x806d050c) |
|---|---|---|---|
| 0x03 | analog volume | 0x40 = 0 dB | 0x41 = -1 dB |
| 0x20 | amp mode, bits 1:0 | 0x03 = 2 Vrms HiFi | 0x1b = 2 Vrms HiFi |
| 0x0a | master/slave | 0x02 = slave | 0x02 = slave |
| 0x06 | DoP, volume ramp | 0x7e, DoP on | 0x0a, DoP on |
| 0x07 | filter, mute | 0x81 (filter 4, muted) | 0x00 (filter 0) |

Meanings use the Rockbox ES9218 names; applying them to the ES9219 is inferred. The stored filter setting is restored after the table is written.

Chip detection: \`es9218_core_set_power_state\` (0x80405084) reads reg 0x40. \`(val & 0x8c) == 0x8c\` logs \`DAC is es9219\`, otherwise \`DAC is es9218\`. This runs when an analog output powers the DAC, not at probe.

### 6.3 HiFi versus low-power bypass

The chip supports LowFi, 1 Vrms and 2 Vrms modes (Rockbox es9218.h lines 123-126) and a low-power bypass selected by reset and mode pins (LG driver, LineageOS android_kernel_lge_msm8996 @0bbb9ed38a95284d7a7f3dfd1336a54ab36b5f29, \`sound/soc/codecs/es9218p.c\`, comment above \`es9218_power_gpio_H\`). **The stock HiBy driver always uses 2 Vrms HiFi when powered.** Bypass also needs an analog source on the chip's aux input; whether the board has one is **unknown**. Treat bypass as unavailable.

### 6.4 Direct register access

The stock driver provides \`reg_r\` and \`reg_w\` under \`/sys/devices/platform/jz-i2c.1/i2c-1/1-0048/\`, and \`hiby_player\` contains both strings (observed). This could allow 1 Vrms mode or analog volume without a new kernel, but \`reg_w\` is a hardware write with real output-level risk. Not for the research phase.

### 6.5 Kernel versus proprietary userspace

| Kernel | \`hiby_player\` and its libraries |
|---|---|
| volume registers, filter, DoP bit | volume curve and limits |
| port switch, DAC power, auto mute | choosing the port from jack state |
| clock family, FPGA | EQ, MSEB, balance, sound field, ReplayGain |
| jack state | MQA, DSD to PCM (\`libdsd2pcm.so\`) |
| USB gadget function \`uac_sa\` | USB DAC data loop through \`/dev/uac_sa\` |

**Stock "gain" is only a volume offset (inferred).** In \`/usr/resource/ot_devices_0.json\` the high, mid and low tables end at 0, 12 and 24, i.e. 0, -6 and -12 dB. Nothing in the kernel controls sets analog gain. File \`_0\` is for ES9218/9219 and \`_1\` for CS43131 (from string order in the binary; the boot log prints \`json cfg choice es9218\`).

## 7. Outputs and jack detection (observed, \`r3pro_set_output\` 0x8040eb3c)

| Value | Port | Notes |
|---|---|---|
| 0 | S/PDIF | DAC off, FPGA in S/PDIF mode |
| 1 | line out | same hardware settings as 2 |
| 2 | 3.5 mm headphone | DAC 0x48 only; balanced DAC held in reset |
| 3 | 2.5 mm balanced | both DACs, GPIO32 = 1 |
| 4-6 | off | 5 also forces the supplies off |

Port names come from tierce-cf (original R3); 2 and 3 also match Rockbox.

- **A port change powers the DAC down, waits at least 30 ms and re-initialises it.** Stop playback, set volume low, switch, then restore. Selecting the current port returns at once.
- There is no automatic routing in the kernel path I traced. The app must watch the jack and set the port.
- GPIOs: DAC reset 37, balanced DAC reset 53, channel select 32, amp/FPGA supply 35, mute 54, DAC choice strap 19. Platform data at 0x80697ac8 holds 37, 53, 32 and addresses 0x48/0x49 (found by the hw role; I re-read it and agree).
- Jack state: \`/sys/class/switch/headset/state\` and \`/sys/class/switch/balance/state\`, plus uevents. They are read from AXP PMIC inputs 2 and 3 with a three-sample debounce. Headset buttons come from \`earpods_adc\`.
- HiBy's ratings for the **Saber 2022** at 32 ohm: 3.5 mm 101 mW, 1.8 Vrms max; 2.5 mm 340 mW, 3.3 Vrms max (documented). The older Saber is 80 and 280 mW.

## 8. Rockbox on comparable hardware

I found **no R3 Pro target** in the Rockbox tree.

**Hosted on HiBy OS** (closest model for this project): \`firmware/target/hosted/hiby/hibylinux_codec.c\`
- line 65-66: reads the same two \`/sys/class/switch\` files
- line 100: \`Output Port Switch\`; line 112: \`DOP_EN\`; line 160: \`Digital Filter\`
- lines 141-148: volume = -vol/5 (Rockbox tenths of a dB into 0.5 dB steps), same direction as here
- line 55: \`Mute Output\`, **a control this driver does not have**
- PCM and control helpers: \`firmware/target/hosted/pcm-alsa.c\`, \`alsa-controls.c\`. \`hosted/xduoo/xduoolinux_codec.c\` uses a similar scheme.
- These targets are newer or different devices. That the code would need only small changes here is **inferred**.

**Native X1000 with ES9218** (Shanling Q1): \`firmware/drivers/audio/es9218.c\`, \`firmware/export/es9218.h\`, \`firmware/target/mips/ingenic_x1000/shanlingq1/audiohw-shanlingq1.c\`
- line 34, 68-69: SoC is I2S master. Line 189: DAC has its own 38.4 MHz clock.
- lines 92-101: DAC clock gear reduced at low rates. Lines 153-159: user-selectable 1 Vrms or 2 Vrms.
- I2S and DMA: \`aic-x1000.c\`, \`pcm-x1000.c\`.
- Useful as register reference only: it has no FPGA and the clock direction is opposite.

## 9. Kernel source

| Source | Has | Lacks |
|---|---|---|
| hx1056211238 X1000 3.10.14 SDK copy | Ingenic AIC, I2S, PCM, S/PDIF and DMA drivers (\`sound/soc/ingenic/asoc-v13\`) | ES9218, HBC3000, r3pro machine driver |
| github.com/XBurst/Linux-X1000 @4557987565be95f54cd6ebc0e321e98d675d5259 | newer X1000 kernel | same |
| hiby-custom-kernel @80db6993a3db48b0b56dc019ffc6446d74fdeacc | open HBC3000 driver, \`boards/r3proii/modules/sa_sound_hbc3000/\` | targets **R3 Pro II** (X1600, 4.4.94); register match with this model unknown |
| LG es9218p.c (above) | ES9218P register comments, bypass and DoP sequences | Qualcomm platform |

"Lacks" is from a case-insensitive search of sparse checkouts, not full trees.

HiBy staff posted a kernel link on Reddit; a reply there calls it an X2000 kernel and asks for the R3 Pro version, with no answer shown (https://www.reddit.com/r/Hiby/comments/1i5q7ac/comment/m85skc5/, documented). **I found no HiBy source release for the R3 Pro.** The v2.2 kernel differs from the SDK copy: its I2S DAI accepts rates above 192 kHz and its PCM port does far more than the SDK's 8 kHz voice setting (observed).

## 10. CPU cost of decoding

**I found no published FLAC or DSD decode benchmark for an X1000.** What exists:

| Evidence | Device | Label |
|---|---|---|
| "Playback at 192 KHz with all DSP / EQ settings enabled puts the CPU to almost 100% usage, with frequent UI slowdown and audio underruns" (https://rockbox.org/wiki/IngenicX1000) | native X1000 Rockbox | documented |
| Code comment: DSD converted to PCM, the processor keeps up only at DSD64 (\`tierce-cf/app/audio.c\` line 107). README: converted DSD is DSD64 only; native DSD is DSD64 to 512, checked with test signals only | original R3 | documented |
| LDAC 990 kbps encode about 15-20% CPU (\`erosq-buildroot\`, \`bt_audio_up.sh\`) | EROS Q, X1000 | documented |
| MP3 320k needs 57.19 MHz, Vorbis 350k 49.62 MHz (https://rockbox.org/wiki/CodecPerformanceComparison, 2010). **No FLAC row** | Jz4732, older XBurst | documented |
| FLAC level 8, 16/44.1, needs 8.26 MHz (same page) | ARM9E, **not MIPS** | documented |

Reading (inferred):
- 16/44.1 FLAC is a small load on a 1 GHz part. In the ARM results FLAC costs about a third of MP3.
- 24/192 has 4.35 times the samples of 44.1 kHz, and every DSP stage scales with it. EQ at 176.4/192 kHz is the real risk to a 60 fps UI on this single core.
- Native DSD needs no decoding, only data movement: 0.71 MB/s for DSD64 and 2.82 MB/s for DSD256.
- DSD to PCM is expensive. Stock uses a library with Ingenic SIMD (\`OPT_JZ_MXU\` in the boot log).

Design consequence: audio thread at real-time priority, large buffers, DSP off or limited at high rates, and a benchmark on the device before promising 60 fps during hi-res playback. tierce-cf uses SCHED_FIFO and 4 periods of 4096 frames (8192 above 48 kHz).

## 11. Read-only commands for the real device

Run over a shell on stock firmware. \`/usr/bin\` in the v2.2 rootfs includes \`amixer\`, \`aplay\`, \`strace\` and \`getevent\` (observed). These read state only, except where marked.

| Question | Command |
|---|---|
| Which DAC family? | \`find /sys/devices/platform -name dac_choice -exec cat {} \;\` |
| | \`dmesg \| grep -iE 'es92\|cs43\|hbc\|dac'\` |
| ES9218 or ES9219? | play a track on 3.5 mm, then \`dmesg \| grep 'DAC is'\` |
| Firmware and kernel | \`cat /proc/version\` |
| Cards and devices | \`cat /proc/asound/cards /proc/asound/pcm /proc/asound/devices\` |
| Controls and values | \`amixer -c 0 contents\` and \`amixer -c 1 contents\` |
| Format, rate, buffers used by stock | during playback: \`cat /proc/asound/card0/pcm0p/sub0/hw_params\` and \`.../status\` |
| How stock plays DSD | during DSD playback: \`cat /proc/asound/card0/pcm1p/sub0/hw_params\` |
| S/PDIF path | during coax playback: \`cat /proc/asound/card1/pcm0p/sub0/hw_params\` |
| Jack state (repeat for each plug) | \`cat /sys/class/switch/headset/state /sys/class/switch/balance/state\` |
| Port per jack | \`amixer -c 0 cget name='Output Port Switch'\` |
| Is stock "gain" only volume? | change gain in the UI, compare \`amixer -c 0 cget name='Left Playback Volume'\` |
| I2C devices bound | \`cat /sys/bus/i2c/devices/*/name\` |
| Decode cost | during FLAC 16/44, 24/96, 24/192, DSD64, DSD256: \`top -b -n 3\`; \`cat /proc/stat\` twice, 10 s apart |
| Interrupt load | \`cat /proc/interrupts\` twice, 10 s apart |
| CPU and memory | \`cat /proc/cpuinfo /proc/meminfo\` |
| GPIO levels | \`cat /sys/kernel/debug/gpio\` (only if debugfs is already mounted; mounting it changes state) |
| DAC registers | during playback: \`cat /sys/kernel/debug/regmap/1-0048/registers\` (same condition; the forum dump shows I2C errors when the DAC is unpowered) |

**Not read-only, needs approval:** \`reg_r\` needs a write to select the register (it does not write the DAC); \`reg_w\`, \`amixer cset\`, \`aplay\` and \`strace -p\` change or disturb the running system. Do any first write with headphones unplugged.

## 12. Open questions

1. Which DAC is in the user's unit? Everything in sections 5 and 6 about ES9218 depends on it.
2. CS43131 path: volume scale, filter meanings, DSD handling.
3. Real decode and DSP cost at each rate.
4. Does DoP pass through the FPGA?
5. Port-switch time, and any pop.
6. Role of each DAC chip in balanced mode.
7. Do pre-2.x kernels expose the same controls?

## 13. Risks

- **Hearing and headphone damage:** 0 means full volume, and both init tables use the 2 Vrms mode. A new player should set volume before opening the stream, cap it, and refuse unknown DACs.
- **Silent mute failure:** code relying on \`Hardware Mute\` will keep playing on ES9218/ES9219 units.
- **Kernel replacement loses audio** unless the FPGA driver and bitstream are carried over. Redistribution rights for the bitstream are unknown.
- **DSD silence** must be a DSD idle pattern, not zeros (tierce-cf uses 0x3CC33CC3).
- **Single core:** high-rate DSP can starve the UI or the audio.

## 14. Limits of this work

Static analysis of one firmware version. The CS43131 driver was only partly read. The ES9218P datasheet was not read beyond one page (absolute maximum ratings). Register meanings come from Rockbox and the LG driver. The TempoTec V3 thread (topic 54868) was fetched but not reviewed in detail. Some kernel trees were sparse checkouts.
