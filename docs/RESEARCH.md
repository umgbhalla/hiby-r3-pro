# HiBy R3 Pro custom firmware: decision summary

Date: 2027-01-01. Role: synth. This combines the topic reports in [docs/research](research/) with two verification passes. Where they disagree, the verifiers win ([verify-a](research/verify-a.md) for hardware, audio and display; [verify-b](research/verify-b.md) for firmware, community and recovery).

**How to read it**

- **observed**: someone inspected the file, photo or log. **documented**: a source says so. **inferred**: reasoned from evidence. **unknown**: not established.
- Nearly all software findings come from reading firmware 2.2 without running it. "Observed in code" does not mean "tested on a player".
- Revisions: **Original** (2019), **Saber** (2020), **Saber 2022**. "This unit" is the owner's player.

## 1. The decision

**Go ahead with a userspace replacement on the stock firmware 2.2 kernel.** No finding blocks it, and the stock kernel already provides the display, touch and DAC control we need.

| Question | Answer | Confidence |
|---|---|---|
| Can the UI and player be replaced without touching the kernel? | Yes. A stock boot script runs `/ui_data/player` if that file exists. Observed in code, untested here | High |
| Is DAC control kept? | Yes, through normal ALSA controls: volume, filter, output port, native DSD. Analog gain is not exposed | High for both Sabers; Original only partly traced |
| Will the UI run at 60 fps? | Plausible, **not proven**. The panel's refresh rate and the memory speed have not been measured | Medium |
| Can a mistake be undone? | A bad player or rootfs: probably, with a stock update file on SD. A damaged bootloader or recovery partition: no tested way | Medium |
| Should we build our own kernel? | No. Audio needs an FPGA image that we have only inside HiBy's kernel, and no R3 Pro kernel source was found | High |

### Needs the owner's attention now

**1. Treat the Wi-Fi password as public. Change it.** A full copy of the player's data partition was pushed to this public repository on 2027-01-01. The project's own inventory says it holds Wi-Fi names, passwords, hardware addresses and the media database.

- The file was later removed from `main`. **That did not end the exposure:** when I checked afterwards, GitHub still listed `mtd5-data.bin` under the old commit 522c918.
- After changing the password, make the repository private or delete and recreate it, or ask GitHub Support to remove the old commit.
- The commit message says the owner asked for this upload. I could not confirm that.
- The same commit exposes HiBy's binaries, including a GPL kernel for which we have no source. [community.md](research/community.md) advises against redistributing these.

**2. Put the flash backup back together and copy it to a second disk.** The same clean-up removed the full backup files from this Mac's project folder.

| Partition | Where it is now | Hash matches the original list |
|---|---|---|
| mtd0, mtd1 | `firmware/synth/purge-rescue-mtd0-1/`, which I re-downloaded from the old commit | Yes |
| mtd2 to mtd5 | As 1 MiB pieces in `dumps/2027-01-01-stock/parts/` | Yes, when joined in order |

Do this before deleting anything on GitHub.

## 2. Status of this unit

The research brief said the device was not connected. The team log shows that it was connected later the same day, and one agent read its flash.

| Item | State | Evidence |
|---|---|---|
| adb | Works after ten taps on the About title | Reported in team log #64; I did not test it |
| Flash backup | All six partitions recoverable, but now in two places (section 1) | Observed: every hash matches the original list |
| Installed kernel | Stock 2.2, 7 Feb 2023 build | Observed: first 3,377,228 bytes equal the stock file ([inventory](../dumps/2027-01-01-stock/INVENTORY.md)) |
| Recovery partition | Present, valid image, built 30 June 2020 | Observed in the backup (verify-b) |
| Bootloader | U-Boot dated 12 Dec 2020 | Observed in the backup |
| **Revision** | **Unknown.** The 2020 dates suggest it is not a Saber 2022 | Inferred; one command gives the DAC family |
| Recovery actually starts | Not tested | |
| USB boot mode actually starts | Not tested in anything I read | |

## 3. What is known per revision

| | Original | Saber | Saber 2022 |
|---|---|---|---|
| DAC | 2x CS43131 (documented) | 2x ES9218P (documented) | 2x ES9219C (observed in photos) |
| Kernel's DAC choice, GPIO 19 | High (from code) | Low (from code) | Low (log shows this path) |
| `dac_choice` reads | 1 | 0 | 0 |
| SoC, RAM, NAND, screen | X1000E, 64 MB, 128 MB, 360x480 (documented) | Same (documented) | Same (observed) |
| LCD bridge SSD2805C | Inferred, medium to high | Inferred | Observed |
| Board layout, serial pads, touch chip | Unknown | Unknown | Observed |
| Wi-Fi | Likely 2.4 and 5 GHz (inferred) | 2.4 and 5 GHz (documented) | AP6256, 2.4 and 5 GHz (observed) |
| Firmware with full DAC support | 2.2 | 2.2 (driver present from 1.3) | **2.0 or later only** |
| From outside | Old logo, bare left edge | Old logo, "Saber" on left edge | Block "HIBY" centred under the screen |

Sources: HiBy specs for the [Original](https://wiki.hiby.com/en/docs/products/audio_player/hiby_r3pro/spec/), [Saber](https://guide.hiby.com/en/docs/products/audio_player/hiby_r3pro_saber/spec) and [Saber 2022](https://store.hiby.com/pages/hiby-r3-pro-saber-2022-specifications); the [Rockbox teardown thread](https://www.rockbox.org/forums/index.php?topic=54867.0); [hw.md](research/hw.md). Outside marks rest on one or two photographed units each.

**Use firmware 2.2 (7 Feb 2023) for every revision.**

- Versions 1.0 to 1.2 must never go on any Saber. 1.1 and 1.2 were checked and have no ES9218 driver; 1.0 is inferred.
- Nothing before 2.0 should go on a Saber 2022.
- This unit's updater refuses 1.0 to 1.3 by date.

## 4. Corrections to the starting claims

| Starting claim | Verdict |
|---|---|
| Ingenic X1000E, 1 GHz MIPS | Correct. 1008 MHz in the Saber 2022 log |
| 64 MB RAM | Correct. About 57 MB is available before any app starts |
| 128 MB NAND | Correct. The rootfs partition is 64 MiB |
| 360x480 IPS | Resolution correct. The panel receives 16-bit colour, so gradients can band |
| Linux 3.10.14 | Correct |
| 1600 mAh | Correct |
| **Dual ES9218P** | **Wrong as a general statement.** True only for the 2020 Saber. The Original has dual CS43131 |
| ES9219 or ES9219C in 2022 | Correct; the chips are marked ES9219C |
| HBC3000 FPGA | Correct. It is a Gowin GW1N-1 and the audio clock master |
| AXP202 PMIC | Correct |
| CW2015 gauge | Observed on the Saber 2022; inferred for the others |
| SSD2805C bridge | Observed on the Saber 2022; inferred for the others |
| LG LH320H04-SD01 panel | Plausible. The part is marked LCD-39575-003/111; the LG match is the teardown author's |

**Seed sources**

- `Jepl4r/sonix-player` returns 404. The project is now [Tartarus6/sonix-player](https://github.com/Tartarus6/sonix-player).
- sonix-player and open_hiby_player target newer HiBy players with a different chip (X1600). Their images and unpack scripts do not apply here.
- leftover.engineering and SuperTaiyaki's tools do cover this family.

## 5. Recommended architecture

```
stock U-Boot -> stock 2.2 kernel -> stock init
                                      |
                       /ui_data/player  (our launcher)
                         |                       |
                    our player            stock hiby_player.sh
                         |                (fallback after crashes,
          +--------------+-------------+   held key, or SD flag)
          |              |             |
     UI thread     audio thread    scanner / decoder
     LVGL 9        real-time       low priority
     fb0 ioctls    ALSA hw:0,0
```

### Base and packaging

- Keep the stock kernel, bootloader and recovery unchanged.
- Start a clean MIT codebase. [tierce-cf](https://github.com/kjostuff/tierce-cf) (MIT) is the closest working example: a full LVGL player on HiBy's own kernel, for the **first-generation R3**. Reuse its structure. Never flash its image here.
- Treat Rockbox and the Sonix family as references only, because copying their code makes the player GPL. SuperTaiyaki's tools carry no licence, so do not copy those either.
- Publish a builder that takes the user's own official update file, not a finished `.upt`.

### Display

| Rule | Why |
|---|---|
| Use LVGL 9 with our own display backend | The stock driver already does tear-free double buffering through private calls |
| Pair each `GET_EMPTY_BUF` (0x80044660) with one `START_DMA` (0x80044661) | A crash between them loses a buffer; losing two probably hangs the next call until reboot |
| **Never call `FBIO_WAITFORVSYNC`** | On this kernel the same number (0x80044620) puts the LCD to sleep |
| Track changed areas separately for each buffer | The driver does not strictly alternate buffers |
| Second buffer starts at byte 692,224 | Not at 691,200 |
| Draw in normal RAM, then copy rotated by 180 degrees | The panel is mounted upside down relative to touch |
| Move cached content when scrolling; avoid full-screen blur or fades | One CPU core, and no 2D engine was found |

The old estimate of 8.2 ms to send a frame rests on an assumption and on a first-generation R3. Treat it as a guess until measured.

### Audio

| Rule | Why |
|---|---|
| Detect the DAC at start; refuse to play on an unknown one | Three DAC types, one kernel |
| **Volume 0 is the loudest value** | The control is attenuation. The driver's stored volume also starts at 0 after boot |
| Set a safe volume before opening any stream, and cap it | Protects ears and headphones |
| **To change output: stop the stream, switch, then set both volumes again** | On an ES9219 the switch resets volume to loudest and unmuted |
| Do not rely on `Hardware Mute` | It does nothing on the ES9218/ES9219 path |
| Play 32 kHz and above at the real rate; resample lower rates | The FPGA clock table starts at 32 kHz |
| PCM: card 0 device 0, S16_LE or S24_LE. DSD64 to DSD256: device 1, format 53 | From the kernel's own tables |
| Limit EQ at 176.4 and 192 kHz | Rockbox reports nearly 100% CPU at 192 kHz with all effects on other X1000 players |

These rules come from the ES9218/ES9219 path. If `dac_choice` reads 1, the CS43131 path must be traced before any playback code is written.

### Toolchain

- `zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static`. It built a static LVGL test of 544 KB with a matching binary format. Nothing has been run on the device.
- `+nomadd4` is required. Buildroot documents wrong results from this CPU's fused multiply-add instructions.
- Open question: ALSA library linked statically, or a small direct PCM layer.

### Reuse from the owner's projects

- `ipod-readalong`: read-along core, package format, packer, scroll model and presentation code.
- `NanoApps-platform`: the recycled-row list.
- Screens need a new layout, from 240x432 to 360x480.

Details: [display.md](research/display.md), [audio.md](research/audio.md), [community.md](research/community.md).

## 6. Flashing and recovery rules

**What this unit's updater checks (observed in its recovery image):** the product name is `r3pro`, the package date is 30 June 2020 or later, and the MD5 of each part. There is no signature check. Other units may carry a different recovery build.

Rules for any package we build:

1. List only the kernel and rootfs. The updater would also write a bootloader, splash or user-data block if listed.
2. **Never use the UBOOT.BIN found in HiBy's packages.** The ones checked (1.1, 1.2, 1.5, 1.7) are for other boards.
3. Never put a file named `recovery` in the image root. The updater runs it as root before any check.
4. Leave `VERSION.TXT` unchanged.
5. Keep every stock init script, make each new one return 0, and keep `S99__99__end`. If init stops early, the next reset can re-enter the updater. This is the likely cause of the "Updater V1.1" loop (inferred).
6. Remove `r3pro.upt` from the card after flashing.
7. Keep ownership and permissions when repacking, and use `mkfs.ubifs -c 480` to match stock.
8. Never write mtd0, mtd3, the PMIC, eFuses or the U-Boot environment.

**Buttons**

| Keys, from off | Result | Status |
|---|---|---|
| Volume+ and Power | Recovery. **Flashes a `.upt` on the card without asking** | Documented; matches this unit's bootloader; not tested |
| Previous while connecting USB | Chip's USB boot mode, a108:1000 | Well supported by wiring and manuals; not tested |

SD recovery has worked for one looping Saber ([issue 7](https://github.com/SuperTaiyaki/hiby-firmware-tools/issues/7)). It did not fix one Saber 2022 ([4PDA](https://4pda.to/forum/index.php?showtopic=1057408&st=1040)). USB boot is only an entry point: we have no R3 Pro recovery package for it.

## 7. Milestones

| # | Milestone | Writes to flash? | Done when |
|---|---|---|---|
| M0 | Identify and measure, using [FIRST-CONTACT.md](FIRST-CONTACT.md) | No deliberate writes | DAC family known, panel refresh measured, backup hashes still match, a second copy of the backup stored elsewhere |
| M1 | See recovery start | None expected | Volume+ and Power shows the updater **with no card inserted**, and a 10 s Power hold returns to normal boot |
| M2 | Benchmark from `/tmp` | No, RAM only | Our test program runs; refresh rate, frame pacing, copy speed and touch rate recorded; the frame-rate target is set from the numbers |
| M3 | Small player from `/tmp` | No, RAM only | A list scrolls at the M2 target while 16/44.1 FLAC plays for 60 minutes with no underruns; volume is safe at start and after every port change, checked without headphones on |
| M4 | Prove the stock restore | **Yes**, kernel and rootfs | An unmodified 2.2 file flashes through recovery, and the unit boots and plays |
| M5 | Start at boot through `/ui_data/player` | **Yes**, rootfs | Real-boot tests pass: missing binary, three crashes, held key and SD flag all return to the stock player; adb starts in development builds |
| M6 | Daily-use player | Yes | Library, balanced output, DSD, sleep and battery work; one week of use without a forced recovery |
| M7 | Reproducible builder | Yes, when flashed | Built from the official file; only added files differ; installs and reverts to stock twice |

**Gates**

- No persistent write before M0 and M1 pass, and the owner approves it.
- M4 comes before M5. Creating `/ui_data/player` is a flash write, even though no image is flashed.
- M2 and M3 must stop the stock wrapper script before the stock player, because the wrapper reboots the unit when the player exits.
- A custom kernel is outside this plan.

**Frame-rate rule for M2**

| Result | Target |
|---|---|
| Panel near 60 Hz and a full rotated copy takes 6 ms or less | 60 fps everywhere |
| Panel near 60 Hz, copy slower than 6 ms | 60 fps for lists and partial updates, 30 fps for full-screen transitions |
| Panel clearly below 60 Hz | Use the panel's rate, or an even fraction of it |

The 6 ms limit is a proposal from display.md, not a measurement.

## 8. Open questions, most blocking first

| Rank | Question | Blocks | How to answer |
|---|---|---|---|
| 1 | Which DAC family is in this unit? | All audio code | `dac_choice`, one read |
| 2 | Does recovery start on this unit? | Every persistent write | M1 |
| 3 | What is the panel's real refresh rate? | The 60 fps goal | Count display interrupts, M0 |
| 4 | How fast are memory copies, idle and while playing? | UI design | M2 |
| 5 | Where can we get an R3 Pro USB recovery package? | Recovery from a damaged bootloader | Owner asks HiBy support and names the exact revision |
| 6 | Does `/ui_data/player` work, including fallback? | M5 | M5 tests, after M4 |
| 7 | If CS43131: what are the volume scale, filters and behaviour on port change? | Audio on an Original | Static trace of the 2.2 kernel |
| 8 | What do FLAC and DSD cost in CPU time? | EQ and high-rate features | M3 |
| 9 | MIT or GPL? | Which code we may copy | Owner decides; MIT recommended |
| 10 | Serial pad voltage and position on older boards | Only needed if adb and recovery fail | Measure on an opened unit; defer |

## 9. Gaps in this research

- No finding about our own code, frame rate or sound has been tested on a player.
- No board photo or boot log of an Original or 2020 Saber was found. Most board facts come from one Saber 2022.
- Not readable: Head-Fi, FCC internal photos, and 4PDA attachments, which reportedly include USB recovery packages.
- The CS43131 driver was only partly traced.
- Firmware 1.0 and 1.5 kernels were not inspected. Version 1.9 was not found on HiBy's server.
- The full 2.2 image came from a GitHub mirror. Its kernel and rootfs MD5s and its file size match HiBy's copy.
- Secure boot appears to be off, because the key area is empty in two bootloader dumps. The chip's own fuse has not been read.
