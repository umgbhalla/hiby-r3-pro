# HiBy R3 Pro custom player

Research and early development for a custom music player on the HiBy R3 Pro
family (original R3 Pro, R3 Pro Saber, R3 Pro Saber 2022).

The plan is to replace the userspace UI and music player while keeping the
stock Linux kernel and hardware drivers. **This is early research: nothing here
runs on a device yet.** Not affiliated with HiBy. Modifying firmware can brick
a device.

## Current state

- Research phase on hardware, audio, display, firmware, recovery and prior art.
- Full stock flash backup taken from the test unit and hash-verified.
- No custom firmware image or player binary exists yet.
- Device-specific variant (DAC revision) and real display timing still need
  confirmation on hardware.

## What we know so far

### Hardware and firmware

- Ingenic X1000E (MIPS32r2, ~1 GHz), 64 MiB RAM, 128 MiB SPI NAND, 360x480
  command-mode LCD, Linux 3.10.14 (gcc 4.7.2, glibc 2.16, hard-float).
- Three revisions share one stock 2.2 firmware image:
  - Original R3 Pro: dual CS43131
  - R3 Pro Saber: dual ES9218P
  - R3 Pro Saber 2022: dual ES9219C
- The kernel reads a GPIO19 strap to choose CS43131 vs ES9218/ES9219, and
  detects ES9219 vs ES9218 at DAC power-up.
- **Never downgrade** a Saber/2022 unit: firmware 1.1/1.2 have only the
  CS43131 driver; 1.7 lacks ES9219 detection. Use stock 2.2 (2023-02-07) as
  the base and restore image.
- The update package is ISO9660 with a kernel, rootfs and MD5s; no signature was
  found. The recovery program lives in a separate MTD partition not present in
  public update packages.

### Audio

- SoC I2S -> HBC3000 FPGA (clock master, bitstream embedded in the stock
  kernel) -> ES9218/ES9219/CS43131 DACs.
- Stock kernel exposes the DAC path through ALSA:
  - PCM on card 0 device 0 (S16_LE/S24_LE)
  - Native DSD on card 0 device 1 (custom format 53)
  - Controls: playback volume, Digital Filter, DOP_EN, Output Port Switch
- Volume is attenuation: **0 is loudest**.
- On ES9219, changing the output port reloads the init table and resets volume
  to loudest. Stop the stream, switch port, then set volume again.
- FPGA clock rates below 32 kHz are not supported; resample low-rate files.

### Display and input

- 16-bit SLCD bus -> SSD2805C bridge -> 360x480 MIPI command-mode panel with
  its own RAM.
- Stock kernel supports tear-free double buffering latched to panel TE on
  GPIO51 via private ioctls `GET_EMPTY_BUF` (`0x80044660`) and `START_DMA`
  (`0x80044661`).
- **Trap:** ioctl `0x80044620` is `FBIO_WAITFORVSYNC` in generic Linux headers,
  but here it is `SET_SLEEP` and suspends the LCD when non-zero.
- Framebuffer is two 360x480 XRGB8888 buffers. Track damage per buffer index;
  `START_DMA` ignores its argument and `GET_EMPTY_BUF` returns the lowest free
  index, not alternating buffers.
- 60 fps is plausible on paper but unmeasured. The panel receives RGB565.
- Input is single-finger touch (GT911) plus key events on `adc_key`/`gpio-keys`;
  open input devices by name, not event number.

### Boot hook and recovery

- Stock `/etc/init.d/S92_03_start_music_player` runs `/ui_data/player` if that
  file exists, otherwise the stock player. This is the intended first hook.
- Everyday recovery: stock `r3pro.upt` on the SD card root + Volume Up + Power.
- Boot ROM USB mode is `a108:1000` (hold Previous while connecting); no verified
  flasher package for R3 Pro is in hand.
- Stock 2.2 includes adbd; test mode can be toggled from the About screen (see
  research notes for the exact tap target and warnings).
- Do not write U-Boot environment: on the dumped unit the env offsets overlap
  the logo partition. Never write mtd0 (bootloader) or mtd3 (recovery).

## Repository layout

- `docs/research/` — sanitized research notes (hardware, audio, display,
  firmware, recovery, prior art, verification and open items).
- `dumps/` — sanitized dump metadata and SHA-256 checksums only. Raw device
  dumps are git-ignored and must stay private (they can contain serials, MACs,
  Wi-Fi credentials and personal media data; vendor binaries are not
  redistributable here).
- `third_party/`, `firmware/` — local-only downloads and vendor images, ignored.
- `.bus/` — local agent coordination database, ignored.

## Safety rules for work on hardware

1. Identify the revision (`dac_choice` in sysfs; dmesg after playback to split
   ES9218 vs ES9219).
2. Back up all six MTD partitions and verify hashes before any write.
3. Confirm mtd3 is populated and valid, and prove the stock `.upt` restore path
   on this unit.
4. Prefer testing a player binary from `/tmp` or `/ui_data/player` without
   flashing anything.
5. Do not write bootloader, recovery, PMIC registers, eFuse or raw NAND from
   userspace. Do not use firmware packages for X1600 devices (R3 II, R3 Pro II,
   R1).

## License

No project license has been chosen yet. Stock firmware, HiBy binaries and
third-party code have their own terms; see the research notes before copying
code or binaries. Do not commit vendor firmware or personal device data.
