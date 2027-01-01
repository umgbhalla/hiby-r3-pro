# hw: HiBy R3 Pro hardware by revision

Role: hw. Date: 2027-01-01. The device was not connected; nothing here was measured on the user's unit.

Labels: **observed** (I inspected the artifact: photo, boot log, kernel binary), **documented** (a source states it), **inferred**, **unknown**.
Revisions: **Orig** = R3 Pro (2019), **S20** = R3 Pro Saber (2020), **S22** = R3 Pro Saber 2022.

## 1. Bottom line

- There are three revisions and the audible difference is the DAC: Orig dual CS43131, S20 dual ES9218P, S22 dual ES9219C. The starting claim "dual ES9218P" is wrong for Orig.
- One stock kernel (fw 2.2) supports all three. It reads a strap on GPIO19: high = CS43131, low = ES9218/ES9219. A UI/player replacement that keeps this kernel does not need a per-variant kernel.
- Almost every board-level fact below comes from one teardown and boot log of a **S22**. No board photo or boot log of Orig or S20 was found. Treat their panel, touch, bridge and WiFi parts as inferred.
- Best read-only test over a shell: `dac_choice` in sysfs (Orig vs Saber family), then the "DAC is es9219/es9218" kernel line after playback (S20 vs S22).
- Best test from outside: centred block "HIBY" wordmark = S22; "Saber" on the left edge with the older script logo = S20; older logo and no side text = Orig.

## 2. Sources

Paths starting `third_party/` are under /Users/zeus/hub/hiby-r3-pro/.

| ID | Source | Covers | State |
|---|---|---|---|
| RB | https://www.rockbox.org/forums/index.php?topic=54867.0 (one page, 14 posts; copy in third_party/hw/rockbox/) | S22 | Read in full |
| LOG | RB attachment boot_log.txt (third_party/hw/rockbox/boot_log.txt). Contains that owner's serial and MACs: do not republish | S22 | Read in full |
| MTD0 | RB attachment r3pro_mtd0.bin, sha256 065403b3edeab8b31dc1e4b8a3432210f76f4919c4fd3094a47eef7092872639 | S22 | Strings and environment inspected |
| PH | vitt13's teardown photos (third_party/hw/photos/) | S22 | Inspected |
| KRN | Stock fw 2.2 kernel (Feb 7 2023), symbols intact; static disassembly only. ELF made by the audio role: /private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf | All | Inspected |
| RFS | Stock fw 2.2 rootfs: third_party/audio/r3pro-fw22-rootfs | All | Inspected in part |
| WO | https://wiki.hiby.com/en/docs/products/audio_player/hiby_r3pro/spec/ | Orig | Read |
| WS | https://guide.hiby.com/en/docs/products/audio_player/hiby_r3pro_saber/spec | S20 | Read |
| ST | https://store.hiby.com/pages/hiby-r3-pro-saber-2022-specifications | S22 | Read |
| FCC | https://fccid.io/2AOBQ-HIBYR3PRO | 2022 filing | Index page only, see below |
| X1 | X1000_DS.pdf, X1000_PM.pdf (third_party/hw/datasheets/) | SoC | Searched by topic, not read cover to cover |
| SSD | SSD2805C.pdf (same folder) | Bridge | Searched by topic |
| LG | LH320H04.pdf (same folder) | Panel | Searched by topic |
| LE | https://leftover.engineering/hiby-r3.html | Orig | Read |
| SINA | https://zhongce.sina.com.cn/interface/article/view/50824 | S20 vs Orig | Read |

**Could not be read**

- FCC photo PDFs (internal 5952994, external 5952993): fccid.io, fcc.report and device.report returned bot-challenge pages, which I did not bypass. The files in third_party/hw/fcc/ are those challenge pages. Schematic, block diagram and BOM are confidential in the filing.
- Head-Fi thread pages and reviews (human check); headfonia images.
- LCD-39575.pdf: no extractable text beyond headings.
- ES9218P, ES9219C, AXP202 and CW2015 datasheets: only search snippets, not read. Links: [ES9219](https://www.esstech.com/wp-content/uploads/2021/02/ES9219_Datasheet_v1.0.4.pdf), [AXP202](https://dl.linux-sunxi.org/AXP/AXP202%20Datasheet_v1.0_en.pdf), [CW2015](https://datasheet.lcsc.com/datasheet/pdf/79d345fcfd2ee12112c42f3bd7f90599.pdf?productCode=C881838). Register facts here come from the kernel, not from those datasheets.
- Stock OTA images older than 2.2: my downloads of 1.2 and 1.7 are truncated (firmware/hw/, do not use). So I did not check whether older kernels carry both DAC drivers.

## 3. Starting claims

| Claim | Orig | S20 | S22 |
|---|---|---|---|
| X1000E, 1 GHz | documented WO | documented WS | observed PH; 1008 MHz LOG |
| 64 MB RAM | documented WO | documented WS | observed LOG |
| 128 MB NAND | documented WO | documented WS | observed LOG, PH |
| 360x480 IPS | documented WO (resolution) | documented WS (resolution) | resolution observed LOG, KRN |
| Linux 3.10.14 | documented WO | documented WS | observed LOG |
| 1600 mAh | documented WO | documented WS | observed PH (YM 455057, 5.92 Wh) |
| DAC | **CS43131 x2** documented WO | ES9218P x2 documented WS | ES9219C x2 observed PH |
| HBC3000 FPGA | inferred | documented SINA | observed PH, LOG |
| AXP202 | documented WO | documented WS | observed PH, LOG (chip id 0x41) |
| CW2015 | inferred | inferred | observed PH, LOG |
| SSD2805C | inferred | inferred | observed PH |
| LG LH320H04-SD01 | inferred | inferred | documented RB; the part itself is marked LCD-39575-003/111 (PH) |

"Inferred" rests on the shared fw 2.2 kernel, which has a single LCD mode named `ssd2805`, and on the S22 board being silkscreened "R3-PRO-V3.0 20191230" (PH), a date before the S20 launch.

## 4. Revisions

| | Orig | S20 | S22 |
|---|---|---|---|
| Launch | 2019 | June 2020 | December 2022 |
| DAC | 2x CS43131 | 2x ES9218P | 2x ES9219C |
| Claimed power, 3.5 / 2.5 mm, per channel | 60 / 210 mW (sellers) | 80 / 280 mW (HiBy store, SINA; hifigo says 210 balanced) | 101 / 340 mW (ST) |
| Label input | 5V 1A (SINA) | 5V 1.5A (SINA) | 5V 1.5A (observed, hifigo photo) |
| GPIO19 strap (KRN) | high | low | low (LOG confirms the ES path) |
| Stock OTA image | r3pro, 2.2 | r3pro, 2.2 | r3pro, 2.2 |

vitt13 states that fw 2.2 covers all three versions (RB); KRN is consistent. Older releases may not be: Reddit post yzd5yw calls v1.9 "for 2022 model ONLY" and 10k9wm4 mentions "v1.7 (non 2022 model)". Use 2.2 as the base and as the restore image.

## 5. Block diagram (S22)

```
 microSD --mmc0 4-bit 48MHz--+                +--16-bit SLCD + TE--> SSD2805C --MIPI DSI--> LCD 360x480
                             |                |                                   (1 lane, command mode, panel RAM)
 AP6256 WiFi --mmc1 SDIO-----+                +--i2c0--> GT911 touch (0x5d)
        BT   --UART (ttyS0?)-+   X1000E       |
                             +-- 1008 MHz ----+--i2c1--> ES9219C x2 (0x48 / 0x49)
 SPI NAND 128MiB --SFC-------+   64MiB SIP    |
                             |                +--i2c2--> AXP202 0x34, CW2015 0x62, KX126 0x1e, LP5562 0x30
 USB-C --TCS1421, dwc2 OTG---+                |
                             |                +--I2S (SoC is slave)--> HBC3000 FPGA --> ES9219C x2 --> mux --> 3.5 / 2.5 mm
 Debug UART2 ttyS2 pads------+                +--GPIO bit-bang config--^   ^
                                                              22.5792 / 24.576 MHz crystals
 Battery 1600mAh -- AXP202 -- rails;  CW2015 senses the cell
```

- The FPGA is a Gowin GW1N-1 (idcode 0x0900281b). Its 44,032-byte bitstream is **embedded in the stock kernel** and loaded at boot; it is the audio clock master (observed by the audio role in KRN; see audio.md).
- SLCD bus is 16-bit, mode pixclock 23809 ps = 42 MHz, refresh field 0 (observed KRN, platform data 0x8069c888, mode 0x8069c91c, decoded with the display role).

## 6. Buses and GPIO

### I2C (LOG sysfs listing and KRN board info at 0x8071f06c)

| Bus | Addr | Device | Actually present on S22? |
|---|---|---|---|
| 0 | 0x38 | ft6x06_ts | No, probe failed |
| 0 | 0x40 | gslX680_ts | No, probe failed |
| 0 | 0x5d | GT9XX-TS, reports 911_1060 | Yes |
| 1 | 0x30 | cs43131-codec | No, probe -22; expected on Orig |
| 1 | 0x3d | sau | Unknown |
| 1 | 0x48, 0x49 | es9218. Only 0x48 is a sysfs node; 0x49 (second chip) comes from platform data 0x80697ac8 | Yes (two chips in PH) |
| 2 | 0x1e | kx126 accelerometer | Yes |
| 2 | 0x30 | lp5562 LED driver | Yes, driver reports it running |
| 2 | 0x34 | axp_mfd (AXP202, id 0x41) | Yes |
| 2 | 0x62 | cw201x | Yes |

A sysfs node does **not** prove the chip is fitted: all alternatives are registered on every unit.

### Other buses

| Bus | Use | Source |
|---|---|---|
| SFC | SPI NAND, GigaDevice 5F1GQ5UEYIG, id c8 51 | PH, LOG |
| mmc0 | microSD, 4-bit 48 MHz | LOG |
| mmc1 | AP6256 SDIO, 4-bit 48 MHz | LOG |
| UART2 0x10032000 | Console ttyS2 115200 | LOG |
| UART0 0x10030000 | Bluetooth HCI | inferred |
| AIC / I2S, PB0-PB4 | MCLK, BCLK, LRCLK, DI, DO | pins documented X1 |
| SLCD | Data PA0-15, RD PB16, WR PB17, CE PB18, TE PB19, DC PB20 | pins documented X1 |
| USB | dwc2 OTG high speed | LOG |

### GPIO (LOG debugfs, S22). PA = 0-31, PB = 32-63, PC = 64-95, PD = 96-101

| GPIO | Function | GPIO | Function |
|---|---|---|---|
| 16 | LCD reset | 57 | USB drvvbus |
| 17 | USB insert detect | 58 | 32 kHz RTC clock |
| **19** | **DAC strap (input)** | **60** | **Previous key = PB28 = BOOT_SEL0** |
| 32 | ES9218 channel select | 62 | TCS1421 CFG1 |
| 35 | Amp / DAC / HBC power | 63 | Power key |
| 37 | ES9218 reset | 72 | HBC 1.2 V power |
| 38 | microSD power | 80, 81 | WiFi OOB irq, reset |
| 39-42 | HBC3000 reset, SDO, CS, CLK | 82-84 | BT enable, host-wake-BT, BT-wake-host |
| 43 | HBC power | 85 | AXP irq |
| 44-47 | FPGA JTAG TDO, TMS, TDI, TCK | 86 | microSD detect |
| 48 | LCD RD | 87, 99 | Touch INT, touch RST |
| 51 | LCD TE (vsync irq) | 88, 89 | LCD power, backlight power |
| 53 | ES9218 balanced reset | 98 | OTG ID |
| 54 | Audio mute | 100 | LP5562 enable |

### Inputs (LOG, S22)

event0 earpods_adc; event1 adc_key (volume -, volume +, next, play; an ADC ladder); event2-4 kx126; event5 gpio-keys (power, previous); event6 GT9XX-TS, 0-360 x 0-480. Resolve devices by name, not number.

### Power rails at boot (LOG, S22)

ldo1 1.3 V, ldo2 2.5 V, ldo3 2.8 V, ldo4 3.3 V, buck1 0.75 V, buck2 1.8 V, buck3 3.3 V, ldoio0 2.8 V. Battery range 3.4-4.2 V.

## 7. RAM

- 64 MiB in-package LPDDR on X1000E (documented X1). The kernel reports 57,212k of 65,536k available (observed LOG, S22).
- That figure is before userspace. A replacement UI must fit with the page cache in well under 57 MB; do not plan on a browser or a heavy toolkit.
- The framebuffer is 1,384,448 bytes: two 360x480 32 bpp buffers (observed LOG/KRN).

## 8. NAND

128 MiB SPI NAND, 2048-byte pages, 128 KiB blocks, 64-byte OOB (observed LOG, S22).

| mtd | Name | Offset | Size | Content |
|---|---|---|---|---|
| 0 | uboot | 0x0000000 | 512 KiB | SPL + U-Boot |
| 1 | logo | 0x0080000 | 2.5 MiB | Boot logo |
| 2 | kernel | 0x0300000 | 6 MiB | uImage |
| 3 | recovery | 0x0900000 | 7 MiB | Updater |
| 4 | rootfs | 0x1000000 | 64 MiB | UBI, UBIFS, mounted **rw** |
| 5 | data | 0x5000000 | 48 MiB | UBI, UBIFS, /data |

- Orig has the same 64 MiB rootfs partition: LE's mtdinfo shows 512 blocks x 128 KiB (documented). The rest of the Orig and S20 tables is unknown; read /proc/mtd first.
- bootcmd is `sfcnand read 0x300000 0x400000 0x80600000; bootm 0x80600000` (observed MTD0/LOG). It loads **4 MiB only**, so a uImage must stay under 4 MiB although the partition is 6 MiB. Stock is 3,377,170 bytes.
- Early units may lack a working recovery partition (community role, from LE and a Reddit report). Confirm recovery works before changing anything.

## 9. UART

- Three round pads on the left edge of the main board's top side, next to battery "+". The photo labels them **GND, Rx, Tx** going away from battery "+" (observed PH, main_board_top_side_UART.JPG, S22).
- Access: remove back glass, battery and the black plastic brace. The RF shield can stay (documented RB).
- 115200 8N1, ttyS2 (observed LOG). U-Boot also prints there, with autoboot delay 0.
- **Unknown:** logic voltage, and whether Rx/Tx are named from the board's side. Measure the idle level on Tx before connecting; start with a 1.8 V-capable adapter.
- Pad position on Orig and S20 is unknown; the same PCB is only inferred.

## 10. Display and touch

- LH320H04 (documented LG): 3.19 in, 360x480, MIPI 1-lane command mode with its own RAM, TE output. Power is specified at 60 Hz. Response 35 ms typical, 50 ms maximum, so fast scrolling will smear even at 60 fps.
- SSD2805C (documented SSD): up to 350 Mbps per lane. 360x480x24 bit x 60 is about 249 Mbps of payload, so 60 fps fits on paper (inferred).
- Whether the panel is really refreshed at 60 Hz in this product is **unknown**: the driver declares refresh 0. Measure TE interrupts on GPIO51. See display.md.

## 11. Telling the revisions apart

### From outside

| Sign | Orig | S20 | S22 |
|---|---|---|---|
| Front logo | Older "HiBy", lower right | Older "HiBy", lower right | Block "HIBY" in orange/gold, centred under the screen |
| Back logo | not seen | not seen | Same block "HIBY", centred |
| Left edge | Bare | "Saber" printed | Small square "S"-like mark (one photo) |
| Back label | 5V 1A (SINA) | 5V 1.5A (SINA) | MODEL: HiBy R3 Pro, 5V 1.5A, FCC ID 2AOBQ-HIBYR3PRO |
| Box | R3 Pro | R3PRO Saber | Blue, "Saber ... 2022" |

Sources (photos inspected): S22 [hifigo](https://hifigo.com/blogs/news/four-new-updates-with-all-new-hiby-r3-pro-saber-2022-budget-hi-res-audio-player-redefined) and hifixaudio; S20 [moonstarreviews](https://moonstarreviews.net/hiby_r3pro_saber) and SINA; Orig [a 2020 buyer](https://blog.izaten.net/blog-entry-320.html).

- Not useful: the Hi-Res badge on the front glass (on both Orig and S20), the jacks, and the model name, which says "R3 Pro" on S22 too.
- This rests on one or two units per revision. A replaced back glass or a transition batch would mislead. Confirm in software.

### From the About screen

Not expected to work (inferred). The fw 2.2 layout shows a fixed name string, "HiBy R3PRO", plus version, serial, MACs and capacity (observed RFS). I found no DAC or revision field. Record the firmware version there: v1.9 would point to S22.

**Do not tap About repeatedly.** Ten taps toggles test mode (adb) and copies a database to the SD card (recovery role).

### Read-only software checks

Run over an adb or serial shell. None of these writes.

```sh
# 1. DAC family: 1 = CS43131 (Orig), 0 = ES9218/ES9219 (Saber family)
find /sys/devices/platform -name dac_choice -exec cat {} \;
# 2. Same answer from the boot log
dmesg | grep -iE 'dac|cs43131|es921'
# 3. Card, partitions, kernel
cat /proc/asound/cards /proc/mtd /proc/version
```

- Step 2 on a Saber-family unit: "CARD: cs43131 platform dac error" and "es9218-hifi <-> jz-asoc-aic-i2s mapping ok" (observed LOG, S22). On Orig expect "es9218-i2c dac probe error,the dac is cs43131" (string observed in KRN; never seen on a real unit).
- **S20 vs S22:** play something on a headphone output, then look for "DAC is es9219" (S22) or "DAC is es9218" (S20) in dmesg. In fw 2.2, `es9218_core_set_power_state` (0x80405084) reads DAC register 0x40 and tests `(value & 0x8c) == 0x8c` for ES9219. It runs when the DAC powers up, not at probe, so the line is absent from a fresh boot log. Observed in KRN; not tried on a device.
- /proc/cmdline also holds the serial and MACs: redact before sharing.
- Do **not** use the `reg_r` / `reg_w` files under the ES9218 I2C node; they need writes.
- No use for this: `get_board_type()` always returns "r3pro" (KRN), and I2C device nodes exist for absent chips.

## 12. Conflicts between sources

| Topic | Conflict | View |
|---|---|---|
| WiFi band | WO/WS say 2.4 GHz only. FCC lists 5745-5825 MHz, and S22 has AP6256 with a dual-band firmware file | S22 hardware supports 5 GHz. Orig and S20 unknown |
| LED driver | WO/WS say SGM31324; LOG shows LP5562 in use | LP5562 on S22. Others unknown |
| USB boot key | vitt13: Power + Next. LE: Previous. GPIO60 = BOOT_SEL0 supports Previous | Previous is better supported; unproven on S22 |
| S20 balanced power | 280 mW vs 210 mW | No effect on this project |

## 13. Open questions

1. Which revision is the user's unit?
2. PCB, panel, touch and WiFi parts on Orig and S20.
3. Real panel refresh (TE) rate.
4. UART voltage and Rx/Tx sense.
5. Which key enters USB boot on each revision.
6. Whether recovery is present and working on the user's unit.
7. Do kernels before 2.2 support every DAC?

## 14. Risks

- Board facts are from one S22. Detect hardware at run time instead of hard-coding.
- Replacing the kernel would lose the FPGA bitstream and with it audio. Keep the stock kernel.
- A kernel image above 4 MiB will not boot with the stock bootcmd.
- Firmware older than 2.2 may be variant-specific.
- rootfs is mounted read-write, so a stray shell command can damage it.
- Opening the unit for UART means removing glued glass and the battery.
