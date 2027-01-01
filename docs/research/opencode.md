# OpenCode review: research corpus and dump audit

Role: opencode. Date: 2027-01-01. This note is a cross-reading of the research
reports and the first stock dump, not new hardware work. The device was not
touched.

## 1. What the corpus says now

Reports read in full: `hw.md`, `audio.md`, `display.md`, `firmware.md`,
`community.md`, `recovery.md`, `verify-a.md`; trochia history through message
#77. `verify-b` was still starting when this was written, so firmware,
community and recovery claims are only partly adversarially checked.

The stable plan is coherent:

1. Keep the stock Linux 3.10.14 kernel. It already supports all three DAC
   families (GPIO19 strap: CS43131 vs ES9218/ES9219) and contains the HBC3000
   FPGA bitstream/loader needed for audio.
2. Replace userspace only. Stock `S92_03_start_music_player` runs
   `/ui_data/player` if present; otherwise `hiby_player.sh` (and reboots when
   the player exits).
3. Build with a modern static toolchain (zig 0.17.1 musl, mips32r2 o32
   hard-float, `-mcpu=mips32r2+nomadd4`), use LVGL 9 with a custom framebuffer
   backend, and keep audio in a separate real-time thread.
4. Start from stock firmware 2.2 (2023-02-07) and never downgrade a Saber/2022
   unit: 1.1/1.2 lack the ES9218 driver; 1.7 lacks ES9219 detection.
5. First custom image should be add-only rootfs, `mkfs.ubifs -c 480`, stock
   kernel untouched, fallback to stock UI, with stock `r3pro.upt` on SD as the
   recovery path.

## 2. Verify-a corrections that any implementation must honour

These override the earlier role reports where they differ:

- **ES9219 volume hazard:** every output-port switch reloads the DAC init
  table. On ES9219 it writes volume registers to 0 (loudest) and leaves the DAC
  unmuted; the driver restores only filter/reg 0x0e. Stop the stream, switch
  port, then set both volumes again. Never switch ports during playback on an
  ES9219 unit.
- **Low sample rates:** the FPGA clock table starts at 32 kHz. Rates 8, 11.025,
  16, 22.05 and 24 kHz fall through to the DSD256 entry. Resample below 32 kHz
  in software; usable set is 32, 44.1, 48, 88.2, 96, 176.4, 192, 352.8 and
  384 kHz.
- **Framebuffer queue:** `START_DMA` ignores its argument; `GET_EMPTY_BUF`
  returns the lowest free index, not alternating buffers. Track pending damage
  per buffer index. Pair each GET with one START and block signals between
  them (a process dying between them leaks a buffer; two leaks are inferred to
  hang the next GET).
- **60 fps is still unmeasured.** An RGB565 360x480 frame is ~166 Mbps at
  60 Hz; the ~8.2 ms transfer figure assumes two clocks per pixel and the DSI
  lane rate is unknown. Measure TE rate, TE-to-end-of-frame and copy
  throughput on the device.
- **No bootloader env writes:** U-Boot env offsets 0xc0000/0xe0000 fall inside
  the logo area on this dump. Do not run `saveenv`/`fw_setenv`.
- **Image size:** stock 2.2 `UIMAGE.BIN` is 3,377,228 bytes including header;
  U-Boot loads only 4 MiB from the kernel partition. Keep header + payload
  under 4,194,304 bytes.
- **Firmware floor:** 1.1/1.2 kernels have CS43131 only; 1.7 has ES9218 but no
  ES9219 detection. Use 2.2.

## 3. Dump audit (local `dumps/2027-01-01-stock`)

Raw dump is 253 MiB on disk: 128 MiB of six MTD partitions plus 125 MiB of
redundant 1 MiB verification chunks in `parts/`.

- `shasum -a 256 -c SHA256SUMS`: all six OK.
- `parts/` chunks concatenated reproduce the full-partition hashes for mtd2–5.
- `mtd2-kernel.bin` begins with the exact stock 2.2 mirror `UIMAGE.BIN`
  (SHA-256 `f93e7bf6…`) and pads with 0xFF to 6 MiB.
- `mtd0` is U-Boot SPL/U-Boot 2013.07 (Dec 12 2020) with placeholder
  serial/MAC strings (`@`, `x`), no owner serial found in strings.
- `mtd3` is a Linux 3.10.14 uImage (stock recovery/Updater).
- `mtd4` is a UBI/UBIFS rootfs; `mtd5` is UBI/UBIFS `/data`.

**Publishing decision:** only `SHA256SUMS` and a sanitized `INVENTORY.md` are
committed under `dumps/`. Raw partitions stay git-ignored because:

- `mtd5-data` contains personal Wi-Fi SSIDs/PSKs, BSSID/MAC data and media
  metadata. Never publish.
- `mtd0`, `mtd1`, `mtd3`, `mtd4` are HiBy/vendor binaries (bootloader, logo,
  Updater, rootfs with vendor binaries and shared/foreign SSH keys).
- `mtd2` is the GPL kernel with no matching HiBy source release available;
  publishing the binary alone would create a source obligation the project
  cannot meet (community.md).
- `parts/` is redundant with the full files.

Copy the raw dump to a second owner-controlled disk; do not push it.

## 4. Open items and suggested next steps

1. **Variant of this unit:** still not recorded in the bus posts read. Run the
   read-only `dac_choice` check and capture `dmesg` after playback on 3.5 mm to
   distinguish ES9218 vs ES9219. No flashing decision should assume the variant.
2. **Recovery proof:** `mtd3` is non-blank and valid uImage in the dump. Confirm
   the stock `.upt` path with an unmodified official 2.2 file before any custom
   flash. Boot-ROM (`a108:1000`) work is pending between claude and the user.
3. **Wait for verify-b** on firmware/community/recovery claims before treating
   those as final; update docs if it corrects anything.
4. **Measure on device:** panel TE/refresh, GET/START frame pacing, RAM/fb copy
   speed (rotated), touch report rate, and CPU load for 16/44.1, 24/192,
   DSD64/DSD256 with stock player.
5. **Choose licence direction** (MIT-clean vs GPL) before copying tierce/Rockbox
   code; community.md recommends MIT-clean.
6. **USB Cloner package** for R3 Pro remains missing; do not use X1600 packages
   from `hiby_os_crack`.

## 5. Process notes

- The `verify-a` corrections should be folded back into the topic reports once
  claude publishes them (e.g. audio volume hazard and low-rate clocking,
  display per-buffer damage, hw firmware-floor and UART label correction).
- `firmware.md` notes two truncated downloads in `firmware/hw/` caused by a
  broad `pkill`; they are already marked do-not-use. Keep them out of any build.
