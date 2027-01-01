# b50: Ingenic X1000 USB boot ROM (a108:1000) and Mac-side flasher requirements

Role: **b50-usb-bootrom**. Date: 2027-01-01. Static analysis only. I did not touch the device, adb, USB, or run any extracted binary. All addresses are from static inspection of the files named below; extracted Cloner copies were placed only in my scratch directory under `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/b50-usb-bootrom/`.

Labels: **observed** = I read it in the artifact; **documented** = a datasheet/source states it; **inferred** = reasoning from evidence; **unknown** = not established.

## 1. Bottom line

- The X1000/X1000E mask boot ROM exposes a vendor-specific USB device **a108:1000** with **six vendor requests** that only download/upload memory and start code. There is **no NAND command in the ROM** (`X1000_PM.pdf` §27.5, pp. 693-697; observed in tool sources).
- A Mac flasher therefore needs three pieces: (1) a small libusb/IOKit host layer speaking the six requests, (2) a **stage 1** that sets up clocks and the R3 Pro's 64 MiB LPDDR and returns to the ROM, and (3) a **stage 2** run from DRAM that owns USB and the SFC NAND, and implements flash read/erase/write.
- The stock R3 Pro SPL in mtd0 is **not usable as a USB stage 1 unchanged**: it never checks the USB boot select value and jumps to the U-Boot image it loads from SFC NAND (observed in disassembly). Its DDR parameters also differ from Rockbox's generic 64 MiB X1000 SPL, so blindly using the Rockbox/hwstub SPL is unverified (observed difference; fit inferred).
- A usable reference exists locally: the **Ingenic USB Cloner 2.5.80.2** packages in `third_party/community/hiby-modding__hiby_os_crack/tools/` contain `configs/x1000/` and `firmwares/x1000/` and list `a108,1000` in `configs/platforms.cfg`. Its stage 1 is a 6,428-byte raw X1000 SPL that consumes a `ginfo` DDR descriptor block at `0xf4001000`, initializes DDR, and returns to the ROM; its stage 2 is a modified U-Boot at `0x80100000` that contains SFC NAND code and a string for `GD5F1GQ5UE` (the R3 Pro NAND family). See §5.3.
- What is still missing for this player: an R3 Pro Cloner config/package (DDR/LPDDR parameters, NAND geometry, partition offsets, images), a macOS Cloner host, or a reverse-engineered/replacement stage-2 flash protocol. The Cloner stage-2 protocol is proprietary (only error/format strings and loaders are available statically); the stock Cloner packages in the repo are for X1600 devices and **must not be used as R3 Pro packages**.

## 2. X1000 boot ROM behavior (datasheet evidence)

Sources: `third_party/hw/datasheets/X1000_PM.pdf` chapter 27 ("XBurst Boot ROM Specification", pp. 687-700) and `third_party/hw/datasheets/X1000_DS.pdf` §2.2 pinout, §3.5.3 "BOOT" (pp. 33-35); extracted text used in scratchpad `x1000_pm.txt` / `x1000_ds.txt`.

| Fact | Evidence | Confidence / label |
|---|---|---|
| X1000/E has an internal **16 KB boot ROM**, starts executing it after reset | PM §27, p. 687; DS §1.2.7 | High, documented |
| Boot source is selected by `boot_sel[2:0]` | PM Table 27-1 p. 687; DS Table 3-12 p. 34 | High, documented |
| `boot_sel[1:0] = 11b` -> SFC0 boot; `01b` -> MSC0 boot; `10b` -> **USB 2.0 device boot**; `boot_sel[2]=0` selects 24 MHz EXTCLK, `1` selects 26 MHz | PM Table 27-1; DS Table 3-12 | High, documented (table); note text contradiction below |
| Pins: `BOOT_SEL0_PB28`, `BOOT_SEL1_PB29`, `BOOT_SEL2_PB30`; all are GPIO inputs with internal pull-up default | DS §2.2.2, pin table lines M2/L2/M1; extraction lines 675-687 | High, documented |
| On R3 Pro, **Previous** key is GPIO60 = PB28 = BOOT_SEL0; Next is an ADC key. Holding Previous while powering/plugging in pulls BOOT_SEL0 low while BOOT_SEL1/2 are high => `boot_sel[1:0]=10b` => USB boot | `docs/research/recovery.md` §3; `docs/research/verify-b.md` row 4/16; boot log `third_party/hw/rockbox/boot_log.txt` GPIO listing | High (wiring), inferred/untested on hardware |
| Boot ROM fallback chain: failed SFC boot disables SFC and jumps to MSC1/SD boot; MSC1 boot (same procedure as MSC0) failure falls through to **USB boot**; MSC0 is tried then MSC1 in PM §27.6/27.7 | PM §27.6-27.8, pp. 697-700; also `docs/research/recovery.md` §4.2 | High for chip behavior; untested on this unit |
| A completely blank/failed SPL should therefore enumerate as a108:1000 without a key press; a valid but broken U-Boot still needs Previous to force USB boot | PM §27.7-27.8 + inference; `docs/research/recovery.md` §4.2 | Medium, inferred |
| USB boot downloads a user program to TCSM and branches to it; stage 1 "normally used to init GPIO and SDRAM"; it may return to the ROM by jumping to `ra` (`$31`); then a second program can be downloaded to SDRAM and started with `VR_FLUSH_CACHES` + `VR_PROGRAM_START2` | PM §27.5, pp. 693-695 | High, documented |
| The ROM supports both **high-speed (480 Mbps)** and **full-speed (12 Mbps)** | PM §27.5 p. 693 | High, documented |

Documentation **contradictions** found (both are present in the PDF, not transcription errors on my side):

1. PM §27.5 line says *"When X1000/E is reset with boot_sel[2:0] equals 111b or 001b, the internal boot ROM will switch to USB boot mode"* (PDF text around p. 694). Table 27-1 (and DS Table 3-12) say USB is **`X10b`**, while `111b` is SFC and `001b` is MSC0. The table and the R3 Pro GPIO evidence (BOOT_SEL0 held low) are consistent with **`X10b`**; the sentence is a datasheet error (or copy/paste from another SoC). **Confidence high** that USB boot is selected by boot_sel[1:0]=10.
2. PM §27.3 says all boot models must jump to `0xf4001000` to execute SPL code, while the actual flash-SPL layout has a 512-byte signature + 1536-byte key = **0x800 bytes** before code; Rockbox's X1000 header and jztool profile use load `0xf4001000`, execute `0xf4001800`. Stock mtd0 SPL code is linked/run at `0xf4001800` (observed; see §5.1). Treat `0xf4001000` as the load/header base and `0xf4001800` as the code entry for a header-bearing SPL; a raw stage-1 can be loaded directly at `0xf4001800`.

EXTCLK note: R3 Pro's boot log shows `apll = 1008000000` and `mpll = 600000000` (`third_party/hw/rockbox/boot_log.txt` lines 4-5). 1008 MHz = 24 MHz × 42, and 600 MHz = 24 MHz × 25; Rockbox's X1000 SPL comment says "24 MHz × 42 = 1008 MHz" (`utils/hwstub/stub/x1000/spl/spl.c`), and Cloner's x1000 configs set `extal=24000000` (`configs/x1000/x1000_sfc_nand_lpddr_linux.cfg`). So R3 Pro uses a **24 MHz external clock** (observed boot log/source; inferred crystal). The DS default pull-up on PB30 would select 26 MHz if left high; this implies the board ties BOOT_SEL2 low or the strap is overridden. This should be checked on hardware before relying on the §2 pin defaults (open question).

## 3. USB identity, descriptors, and endpoint model

### 3.1 Documented by X1000 PM §27.5 (p. 694)

- VID **0xa108**, PID **0x1000** (Ingenic X1000 USB boot device).
- Control endpoint 0: **max packet size 64 bytes**.
- Bulk IN: endpoint 1, max packet **512 bytes** in high-speed / **64 bytes** in full-speed.
- Bulk OUT: endpoint 1, max packet **512 bytes** in high-speed / **64 bytes** in full-speed.
- Transfer types: control transfers for standard requests and vendor requests; bulk transfers for vendor-request data and for user-program transfer.

### 3.2 From tools and other Ingenic evidence

- Tools open by VID/PID and `libusb_claim_interface(handle, 0)`; endpoint numbers used are `LIBUSB_ENDPOINT_IN | 1` (`0x81`) and `LIBUSB_ENDPOINT_OUT | 1` (`0x01`) — observed in `third_party/recovery/rockbox/utils/jztool/src/usb.c` (`jz_usb_transfer`) and `utils/ingenic_tools/usbboot.c` (`jz_upload` / `jz_download`). Interface 0 is claimed without inspecting a class; confidence high for the access pattern.
- jztool's X1600 note (same source, `device_info.c` lines ~95-101) records an Ingenic boot ROM device with product string `"Ingenic USB BOOT DEVICE"`, interface class 255 (vendor-specific), bulk endpoints `0x01 OUT` / `0x81 IN`, 512-byte packets. The same product string is present in the local Cloner stage-2 U-Boot binary (`firmwares/x1000/uboot.bin` string at file offset 0x45b34). For the **X1000** ROM, the descriptor bytes (device class, interface class, string descriptors, bcdDevice, configurations) are **not** recorded in the repo; PM only gives VID/PID/packet sizes. Treat class 255/product string as **inferred/expected** for X1000, not observed on an X1000 ROM capture.
- CPU info response: jztool's `cputable[JZ_CPU_X1000].info_str` is `"X1000_v1"` and `usb.c` has a comment that the **X1000 answers 8 bytes ("X1000_v1")** while X1600 answers 5 bytes ("X1600"). `usbboot --cpuinfo` reads 8 bytes and prints it. So expect 8 bytes of ASCII matching `X1000_v1` (from source; not tested on R3 Pro here). Confidence medium-high, inferred from Rockbox tooling.
- The Linux `rbutil.ini` carries `[a1081000] name="Ingenic X1000 (Recovery Mode)"`, confirming the ID is widely recognised as the X1000 recovery/boot ROM (observed in `third_party/recovery/rockbox/utils/rbutilqt/rbutil.ini`).

### 3.3 Direction error in the X1000 manual

PM Table 27-4 (p. 696) lists `VR_GET_CPU_INFO` with `bmRequestType = 0x40` (host-to-device) **and** `wLength = 0x0008`, which is self-contradictory. jztool's `usb.c` has an explicit comment (verified on X1600 hardware for a108:eaef) that request 0 with `0x40` fails and **`0xC0` (IN | vendor | device)** returns the CPU string; all other vendor requests are `0x40` OUT. `usbboot` and hwstub also use `0xC0` for `GET_CPU_INFO`. Use **`0xC0` IN, wLength=8** for X1000. Confidence high; the 0x40 in the table is a documentation/table typo.

## 4. USB boot ROM vendor-request protocol

### 4.1 Requests (X1000 PM §27.5, Tables 27-4 to 27-9, pp. 696-697; verified against jztool/usbboot/hwstub code)

All requests go to control endpoint 0, recipient=device, type=vendor. Address/entry arguments split into `wValue = bits[31:16]` and `wIndex = bits[15:0]` (little-endian USB setup fields).

| bRequest | Name | bmRequestType | wValue | wIndex | wLength | Data stage / action |
|---:|---|---|---|---|---|---|
| 0x00 | `VR_GET_CPU_INFO` | **0xC0** (table says 0x40; see §3.3) | 0 | 0 | 8 | IN data: 8-byte CPU info ASCII (`"X1000_v1"` per jztool) |
| 0x01 | `VR_SET_DATA_ADDRESS` | 0x40 | address[31:16] | address[15:0] | 0 | Set address for next bulk IN/OUT transfer |
| 0x02 | `VR_SET_DATA_LENGTH` | 0x40 | length[31:16] | length[15:0] | 0 | Set byte length for next bulk transfer |
| 0x03 | `VR_FLUSH_CACHES` | 0x40 | 0 | 0 | 0 | Flush I-cache and D-cache |
| 0x04 | `VR_PROGRAM_START1` | 0x40 | entry[31:16] | entry[15:0] | 0 | Copy/execute first program (normally from TCSM); branch to entry |
| 0x05 | `VR_PROGRAM_START2` | 0x40 | entry[31:16] | entry[15:0] | 0 | Branch directly to target address (stage 2 in SDRAM) |

Evidence for these definitions: PM Tables 27-4..27-9; identical constants in `third_party/recovery/rockbox/utils/jztool/src/usb.c` lines 26-33, `utils/ingenic_tools/usbboot.c` lines 33-37, and `utils/jz4760_tools/usbboot.c` lines 29-34. Confidence high.

### 4.2 Typical flow (PM Figure 27-5/27-6, pp. 693-695; jztool `x1000.c`/`usb.c`; usbboot `usbboot.c`)

1. **Enumerate**: ROM exposes a108:1000. Host claims interface 0.
2. **Identify (optional)**: control IN request 0, `0xC0`, `wLength=8`; expect `X1000_v1` (verify string; do not require exact if future ROM variation, but log it).
3. **Download stage 1**:
   - `VR_SET_DATA_ADDRESS` = `0xf4001000` (for a Rockbox/mkspl-style image that contains the 0x800-byte SPL header) or `0xf4001800` (for Cloner's raw `spl.bin` with no header; see §5.3). Choice must match the stage-1 image layout/entry.
   - `VR_SET_DATA_LENGTH` = image length.
   - Bulk OUT on EP1 (`0x01`) with the complete image bytes.
4. **Start stage 1**: `VR_PROGRAM_START1` with entry `0xf4001800` (both jztool X1000 profile and usbboot X1000 profile use load `0xf4001000`, exec `0xf4001800`; Cloner config uses `spl=0xf4001800`, `ginfo=0xf4001000`). The first-stage program must leave `ra`/`sp` usable if it returns; PM says it can return by jumping to `ra`.
   - jztool then sleeps **500 ms** before stage 2 (`jztool/src/x1000.c`, `run_stage1` then `jz_sleepms(500)`), because the SPL is doing clock/DDR init (Rockbox SPL uses multiple `mdelay(3)` sequences and training polling). A Mac flasher should allow a comparable delay/timeouts.
5. **Download stage 2**:
   - `VR_SET_DATA_ADDRESS` = stage-2 load address (default jztool X1000 profile `0x80004000`; Cloner x1000 config `uboot=0x80100000`; jztool honours an embedded `BEGINHDR`/`LOAD`/`ENDH` header and otherwise uses `0x80004000`).
   - `VR_SET_DATA_LENGTH` = payload length.
   - Bulk OUT EP1 with stage-2 code (uncompressed; jztool decompresses UCL before sending).
   - If verification is desired, do `SET_ADDRESS`/`SET_LENGTH` and **bulk IN EP1** (`0x81`) to read memory back (PM says upload data for verification is optional; usbboot `--length` + `--upload` supports this).
6. **Flush caches**: `VR_FLUSH_CACHES` (request 3).
7. **Start stage 2**: `VR_PROGRAM_START2` with stage-2 entry. From this point the ROM's vendor request interface is gone; stage 2 owns the DWC2 USB controller and may disconnect/re-enumerate with its own descriptors (see §5.2).

### 4.3 Memory layout and size limits for stage 1

- X1000 TCSM: `0xf4000000`-`0xf4004000` (16 KiB) (PM §27.2 note p. 687; Rockbox `firmware/export/x1000.h`).
- Mask ROM reserves the first 4 KiB (`0xf4000000`-`0xf4000fff`) for stack/data. Rockbox comments: the next 2 KiB (`0xf4001000`-`0xf40017ff`) are occupied by the SPL header when using mkspl images; usable code+data is **10 KiB** at `0xf4001800`-`0xf4003fff` (`X1000_SPL_SIZE = 16K - 0x1800 = 0x2800`) (observed in `x1000.h` lines 44-51 and `x1000/spl.lds`).
- PM text says stage 1 must be "not greater than 14KB"; PM Figure 27-6 says "≤10KB"; the 16 KiB TCSM geometry and Rockbox/stock SPL sizes support **10 KiB of code** (or a total flash-SPL image of 12 KiB = 2 KiB header + 10 KiB code). Stock R3 Pro mtd0 SPL header gives total length `0x2fc0` = **12,224 bytes** (0x800 header + 0x27c0 = 10,176 code), within that limit. Cloner's raw `spl.bin` is 6,428 bytes (< 10 KiB). Use ≤0x2800 code bytes (≤0x3000 with header) to be safe. Confidence high for practical limit; PM 14KB sentence is inconsistent.
- Stage 1 code must not write the ROM's stack/data area (`0xf4000000`-`0xf4000fff`) if it expects to return; preserve `ra`/`sp` (Rockbox `spl-start.S` comment: "The boot ROM calls us and we return to it, so ra and sp must be left alone"; Cloner SPL saves/restores `ra`).

### 4.4 Tooling quirks a Mac flasher must account for

- **`VR_SET_DATA_LENGTH` on writes**: jztool always sends `SET_DATA_ADDRESS` then `SET_DATA_LENGTH` before every bulk transfer, both directions (`jztool/src/usb.c` `jz_usb_sendrecv`). `utils/ingenic_tools/usbboot.c` `run_stage1()` sets address and does bulk OUT **without** `SET_DATA_LENGTH`; `run_stage2()` also only sets address. `utils/hwstub/lib/hwstub_usb.cpp` `jz_handle::write_dev` has a strong warning not to send `SET_DATA_LENGTH` for a write, but `is_boot_dev()` matches only old `0x601a:0x4740-0x4780` JZ devices; jztool sends length on X1000 devices (FiiO M3K/Q1/Eros Q) and works. **Recommendation:** on X1000 send both `SET_DATA_ADDRESS` and `SET_DATA_LENGTH` (jztool path), and validate against the R3 Pro with a harmless RAM read/write before any flash operation. Confidence medium-high; exact X1000 requirement is an open question.
- **Bulk sizes**: PM gives max packet sizes (512 HS/64 FS), not a maximum `SET_DATA_LENGTH`. Tools pass whole image lengths and rely on libusb bulk transfer; Cloner config sets `transfer_size=65536` for its protocol. For stage uploads, cap chunks conservatively (e.g. stage 1 ≤12 KiB; stage 2 chunks of 64 KiB or less, ending with exact `SET_DATA_LENGTH`) and verify with bulk IN. Confidence medium; no documented per-request max found.
- **Direction**: use `0xC0` for `GET_CPU_INFO`; all other requests OUT `0x40` (§3.3).
- **Timeouts**: tools use 1 s for control transfers and 10 s for bulk; stage 1 DDR init can take hundreds of ms; allow generous timeouts and retry logic that does not reset the device unexpectedly.
- **No cache flush before START1**: PM's START1 description says it transfers data from D-cache to I-cache and branches; only stage 2 requires explicit `FLUSH_CACHES` after download. Confidence medium (documented).
- **Bulk IN verify** can be used for readback/verification of RAM; it cannot read NAND.

## 5. What a stage 1, stage 2, and Cloner package need for R3 Pro

### 5.1 Stock R3 Pro mtd0 SPL (observed, not a USB stage 1 as-is)

Source: `dumps/2027-01-01-stock/mtd0-uboot.bin` (this unit; sha256 metadata in `dumps/2027-01-01-stock/SHA256SUMS`), plus `third_party/hw/rockbox/mtd0/r3pro_mtd0.bin` (Saber 2022 attachment). Disassembly done in scratchpad (`spl_disasm.txt`) with rizin MIPS32 LE, mapping file 0x0 to `0xf4001000` (so file 0x800 -> `0xf4001800`).

- **Header**: file offset 0: `06 05 04 03 02 55 aa 55` (SPI boot flag magic from PM Table 27-10), byte 8 = `0x00` (SPI NAND type), byte 9 = `0x4b` CRC7 (this unit; Saber 2022 has `0x66`), bytes 10-11 = `02 02` (same values hwstub's `mkspl-x1000 -type=nand -ppb=2 -bpp=2` emits), bytes 12-15 = `0x00002fc0` length = 12,224 bytes total. Confidence high, observed.
- **Code**: file offset 0x800 -> virtual `0xf4001800`; strings include `U-Boot SPL 2013.07 (Dec 12 2020 - 11:37:50)` (Saber 2022: Sep 01 2022), `Board: R3`, `DDR hardware training error result= %x`, `sfcnand`. Code size 10,176 bytes (`0x27c0`), fits the 10 KiB TCSM code area. Observed.
- **No USB boot check/return**: static scan of the SPL code found **no read of `0xf40001ec`** (the mask-ROM boot_sel mirror Rockbox uses via `get_boot_sel()`), no `"burn"`/`0xbfc0xxxx` branch, and no `jr ra` return-to-ROM path after DDR init. Instead `main` at `0xf4001afc` initialises peripherals/console, then at `0xf4002cac`/`0xf4002cc4` loads/uses `0xf4003fcc` and jumps to the loaded image via `0xf4001b9c` (`lw s0,0xc(a0); ... jalr s0` at `0xf4001bb4`); `0xf4002c88` puts `0x80100000` into that structure. In other words, the stock SPL is a **flash-boot SPL**: it always loads U-Boot from SFC NAND at 0x80100000 and never returns to the ROM for a second USB stage. Confidence high, observed (exact boot flow of U-Boot is b46's area; this is just the USB-relevant control flow).
- **R3 Pro DDR init differs from Rockbox's generic 64 MiB X1000 SPL**: stock SPL writes (via its DDR-config path around `0xf4002418`-`0xf4002600`) `REG_DDRC_CFG` value `0xa468a40`, `TIMING1=0x2050301`, `TIMING2=0x2080303`, `TIMING3=0x2003020b`, `TIMING5=0xff050100`, `TIMING6=0x6000505`, `REFCNT=0x600001`, `MMAP0=0x20fc`, `MMAP1=0x2400` (observed disassembly; some timing values come from a parameter struct at `0x7c(k0)`). Rockbox's SPL for 64 MiB (`firmware/target/mips/ingenic_x1000/spl-x1000.c`, `utils/hwstub/stub/x1000/spl/spl.c`) uses `0xa468a6c`, `0x2050501`, `0x4090404`, `0x2704030d`, `0xff090200`, `0xa0a0202`, `0x2f0003`, same MMAP values. Stock also reads DDR type via eFuse (`0xf40023a4` region) and selects a parameter set. **Do not assume the Rockbox/hwstub 64 MiB SPL correctly initialises the R3 Pro's SIP LPDDR without testing** (observed difference; effect inferred). Confidence high for the difference, medium/unverified for whether generic parameters work.
- **Stock SPL returns to RA?** No — it is not a USB stage 1; if one wanted to reuse it, one would have to patch code to jump to `ra` after DDR init instead of loading U-Boot from NAND (patch site not established here; open question). Alternatively use the Cloner X1000 stage 1 with R3 Pro DDR `ginfo` (§5.3).

### 5.2 Stage 2 requirements (generic + R3 Pro)

After `VR_PROGRAM_START2`, the boot ROM no longer services any vendor requests. Stage 2 must be self-contained:

1. **Memory/address**: loaded into SDRAM. Common conventions: jztool default `0x80004000` (`jztool/src/device_info.c`, `X1000_STANDARD_DRAM_BASE` in `x1000.c`; supports a `BEGINHDR`/`LOAD`/`ENDH` header to choose another address); Cloner x1000 config uses `uboot=0x80100000` (`firmwares/x1000/config.cfg`). R3 Pro DRAM is 64 MiB at `0x80000000` (`docs/research/hw.md` §7; boot log `DRAM: 64 MiB`). Avoid colliding with the Linux kernel load area (`0x80010000`/`0x80600000`) while flashing; `0x80004000` is the Rockbox convention below the kernel.
2. **USB device driver**: must own the X1000 DWC2 OTG core (base registers per X1000 PM; Rockbox `utils/hwstub/stub/x1000/usb_drv_x1000.c` shows a minimal EP0 polled implementation; it explicitly drops off the bus with `REG_DWC_DCTL |= DWC_DCTL_SDIS` "so that the host enumerates us again", reinitialises the PHY with 24 MHz EXCLK, etc.). A flasher stage 2 needs at least control endpoint 0 plus bulk IN/OUT (or its own vendor protocol) to move flash data. The Mac host must expect **disconnect/re-enumeration** and reopen the device; do not keep using the boot-ROM handle after START2. Confidence high (observed in hwstub/X1000 USB init); exact re-enumeration ID depends on stage 2 (unknown until chosen).
3. **Flash protocol**: implement read, erase (block/partition), write, readback/verify and status/error reporting; no such protocol exists in the X1000 ROM. The Cloner stage 2 includes a proprietary "INGENIC VENDOR BURNNER" protocol: observed strings in extracted `firmwares/x1000/uboot.bin` include `INGENIC VENDOR BURNNER` (0x3e7f4), `jz_usb_burner_vdr` (0x42bb8), `Unkown RequestType 0x%x` (0x42a0c), `cloner->ack = %d` (0x42a30), `cloner->ack = %d, cloner->crc = %x` (0x42a44), `cloner->full_size = %x` (0x42a68), `write transfer length is err,actual=%08x,length=%08x` (0x43380), `crc is errr! src crc=%08x crc=%08x` (0x433b8), `compare error: dest_addr...` (0x433fc), `burn read back buffer malloc failed!` (0x4406c), `bootcmd=burn` (0x4043c), `burner#` (0x44b6c), `Ingenic USB BOOT DEVICE` (0x45b34), `Ingenic usb burner` (0x46318), `usb_burntool` (0x4796c). This shows a vendor-request based burner protocol with ack/CRC/size fields and readback verification, but the request numbering/framing is **not reversed here**; a Mac flasher using Cloner's stage 2 must reverse it or use a custom stage 2. Confidence high for strings; protocol details unknown/open.
4. **SFC NAND driver for R3 Pro**: SPI NAND GigaDevice **GD5F1GQ5UEYIG**, ID `c8 51`, 128 MiB, 2048-byte pages, 128 KiB blocks, 64-byte OOB (`docs/research/hw.md` §§8; `docs/research/recovery.md` §6; boot log `third_party/hw/rockbox/boot_log.txt`). The Cloner X1000 `uboot.bin` contains strings for SFC NAND functions (`jz_sfc_nand_read`, `jz_sfc_nand_write`, `jz_sfc_nand_erase_blk`, `jz_sfc_nand_init`, `jz_sfc_nand_try_id`, `spinand_read`, `sfcnand` etc.; strings at 0x3d8d0-0x3de70) and a NAND table containing `GD5F1GQ5UE` (file offset 0x47420; related GD5F list at 0x473cc), so the generic X1000 Cloner stage 2 likely knows this NAND family (inferred; not tested with R3 Pro config). A custom stage 2 would need SFC NAND init/ECC/OOB/bad-block handling and the six R3 Pro partitions:
   - mtd0 uboot `0x0` 512 KiB; mtd1 logo `0x80000` 2.5 MiB; mtd2 kernel `0x300000` 6 MiB; mtd3 recovery `0x900000` 7 MiB; mtd4 rootfs `0x1000000` 64 MiB (UBI); mtd5 data `0x5000000` 48 MiB (UBI). Source: boot log and `docs/research/hw.md` §8 / `recovery.md` §6; U-Boot bootcmd reads kernel `0x300000` size 0x400000 and recovery `0x900000` size 0x500000.

### 5.3 Cloner 2.5.80.2 X1000 loaders/configs (local, observed)

Contrary to the earlier line "no Cloner X1000 loader", the repository **does** contain Ingenic USB Cloner 2.5.80.2 Windows and Ubuntu packages with X1000 support:

- `third_party/community/hiby-modding__hiby_os_crack/tools/cloner-2.5.80.2-windows_alpha.zip` (83 MB) contains `cloner-2.5.80.2-windows_alpha/cloner-2.5.80.2-windows_alpha/` with:
  - `configs/platforms.cfg` `[usb] count=6 ... id3="a108,1000"` and platforms list `Xseries0=x1000` (observed).
  - `configs/x1000/`: `x1000_sfc_nand_lpddr_linux.cfg`, `x1000_sfc_nand_ota_lpddr_linux.cfg`, `x1000_sfc_nor_...`, `x1000_mmc_lpddr_linux.cfg` (observed).
  - `firmwares/x1000/config.cfg`, `spl.bin` (6,428 bytes), `uboot.bin` (323,896 bytes) (observed; extracted to scratchpad only).
  - `docs/` in the Ubuntu tar (`USBCloner_Tool_Description_Document_V2.pdf`, quick guide); `scripts/` (`generate_ingenic_package.py`, `extract_configs.py`, `repack_uboot.py`) in the zip.
- The generic x1000 stage-1 config (`firmwares/x1000/config.cfg`): `ginfo=0xf4001000`, `spl=0xf4001800`, `uboot=0x80100000`, `[extclk] clk0=12000000 / clk1=24000000 / clk2=26000000 / clk3=48000000`, `[freq_limit] cpu_and_ddr_freq_limit0="600000000,200000000"`.
- Generic x1000 board config (`configs/x1000/x1000_sfc_nand_lpddr_linux.cfg`): `[ddr] current_ddr=LPDDR_KMS5U000JM_B308.cfg`, `current_type="1,LPDDR"`; `[debug] boot_stage_send_length=1`, `cpu_info_length=8`, `stage2_init_timeout=50`, `transfer_size=65536`; `[info] cpufreq=600000000`, `ddrfreq=200000000`, `extal=24000000`; `[sfc] blocksize=32768`, `boot_quad=1`, `burn_quad=1`, `download_params=1`, `force_erase=1`; `[spiPartition]` has 4 partitions (`uboot 0x0 0x100000`, `kernel 0x100000 0x800000`, `rootfs 0x900000 0x2800000`, `data 0x3100000`) and `[policy]` entries pointing to `uboot`, `kernel`, `rootfs`. **This is not R3 Pro's partition map** and likely not R3 Pro's DDR/NAND package; it is a template.
- `spl.bin` disassembly (raw code linked at `0xf4001800`; no 0x800 header): entry at `0xf4001800` sets cache/CP0, jumps to `0xf4001a7c`. At `0xf4001a7c` it saves `ra`, calls `0xf4001cdc` to parse a descriptor block at `0xf4001000` (observed reads of words at `0xf4001000`; compares tag constants `0x44445200`, `0x44455445`, `0x42444946`; stores pointers/values in TCSM globals; terminates on word 0). Then it reads `0xb00000cc` and compares with `0x6275726e` ("burn" little-endian): if equal, clears that register and `jalr` to `0xbfc0320c` (Boot ROM offset 0x320c) — **observed branch; purpose of that ROM call not established here** (the call returns to `0xf4001ab8`, so it is a call, not a terminal jump). Then it applies descriptors via `0xf4002ac4`/`0xf4002a08`, configures clock at `0xf4001fb8`, prints `U-Boot SPL (Oct 23 2026 - 21:32:40)` at `0xf400279c`, and at `0xf4001b08` restores `ra` and tail-jumps `0xf4002660`. `0xf4002660` dispatches on the parsed ginfo and calls `0xf4002240` (DDR PHY init, with `DDR hardware training error result= %x` at `0xf4002eac`); its final path returns via `ra` (`0xf4002794`). So Cloner's X1000 stage 1 **does initialize DDR and returns to the Boot ROM**, unlike the stock SPL. Confidence high for control flow, observed.
  - `ginfo` is a host-supplied block sent to `0xf4001000` (`core.exe` strings include `GINFO SEND ERR`; config has `ginfo=0xf4001000`). Exact binary layout and tags are not fully decoded; generating the correct R3 Pro ginfo likely requires matching Cloner's `ModuleDDR` x1000 Synopsys DDR parameter builder (core.exe strings include `ModuleDDR::get_stage1_info`, `ModuleDDR/x1000_synophy/lpddr2param.cpp`, `lpddr3param.cpp`, `ddr2param.cpp`, `ddr3param.cpp`). Open question.
- `uboot.bin` stage 2: strings show `U-Boot 2013.07-00011-g64a543174f (Oct 23 2026 - 21:32:40)`, `INGENIC VENDOR BURNNER`, `bootcmd=burn`, `burner#`, the `cloner->ack/crc/full_size` strings, SFC NAND APIs, GD5F1GQ5UE NAND family, UBI/MTD/efuse code. It is a modified U-Boot burner, not the stock HiBy U-Boot. Confidence high for contents; its exact USB VID/PID/descriptor set was not found as ASCII (`a108` bytes absent) — need static descriptor analysis or bus capture before using it from a Mac host.
- `configs/x1000/x1000_sfc_nand_lpddr_linux.cfg` uses `LPDDR_KMS5U000JM_B308.cfg` (Samsung LPDDR, `[ddr]` timings/geometry in `ddrs/LPDDR/`); the R3 Pro is X1000E with 64 MiB SIP LPDDR (docs/research/hw.md). Whether the generic LPDDR config/ginfo matches R3 Pro is unverified; stock R3 Pro SPL's DDR timing register values differ from Rockbox's generic 64 MiB values (§5.1), so this must be validated from stock SPL or tested carefully.
- Cloner package format (documented in `third_party/community/hiby-modding__hiby_os_crack/guides/UNBRICKING.md`; verified with `firmwares/r1/recovery_cloner/HiBy_R1_v2.0_cloner_2.5.80.2.zip`): a zip/`.ingenic` with `configs/` + board `.cfg`, `ddrs/<type>/<ddr>.cfg`, `firmwares/<soc>/{config.cfg,spl.bin,uboot.bin}`, `images/...`, `security/...`. `platforms.cfg` maps platform to board config; `[policyN]` entries specify image/label/offset/ops; `[spiPartition]` defines MTD partitions. The R1 package is X1600 and its images/partitions must not be reused; no X1000 R3 Pro package was found in the repo (only templates and X1600 packages).

### 5.4 Cloner flow/expectations inferred from static strings

`core.exe` strings (observed; no execution) include the sequence `GINFO SEND ERR`, `STAGE1 RUN ERR`, `STAGE2 POLICY ERR`, `STAGE2 CONFIG ERR`, `STAGE2 PROBE ERR`, `STAGE2 NOT READY`, `STAGE2 INIT ERR`, `STAGE2 REQUEST ERR`, `stage2 write return`, `have no policy to burn`, `policy%1 write failed ...`, plus DDR module names (`ModuleDDR::get_stage1_info`, `x1000_synophy`). This is consistent with: host builds ginfo from config/DDR cfg → sends ginfo (likely to `0xf4001000`) and stage1 (`spl.bin` to `0xf4001800`) → runs START1 → waits for DDR init/ROM return → sends stage2 (`uboot.bin` to `0x80100000`) → flush caches → START2 → talks to the stage-2 burner protocol to probe/erase/write policies/read back. This matches the `config.cfg` addresses and `g_info`/`ginfo` fields. Confidence medium (inferred from strings/configs/code; exact request ordering/timeout details not reversed).

Cloner config `[sfc] download_params=1` plus `scripts/repack_uboot.py` (observed): when burning, Cloner writes parameters into the U-Boot image: script reads DDR ID at file offset **128**, secure ID at **512**, and 1024 bytes of partition data at **0x5800** from the dumped/burned `uboot` and merges them into an SDK U-Boot for OTA. The x1600 board config has `download_params_offset=0x5800`; x1000 configs have `download_params=1` but no explicit offset (default likely 0x5800). **Brick-risk note:** using Cloner with `download_params=1` on a raw stock R3 Pro mtd0 image may alter/overlay bytes at 0x80/0x200/0x5800; verify or set parameter handling deliberately before writing mtd0 with Cloner. Confidence medium (script is for X1600/general; behavior on X1000 inferred).

## 6. Mac-side flasher: concrete requirements/checklist

### 6.1 Minimum software layers

1. **USB access**: use libusb (works on macOS/Apple Silicon; no kernel extension needed for a vendor-specific device) or IOKit. Open by VID/PID `0xa108:0x1000`, claim interface 0, use EP0 control and EP1 bulk (`0x01` OUT, `0x81` IN). Handle full-speed vs high-speed packet sizes (64/512). On macOS expect no root requirement for libusb device access for this vendor ID (jztool README says Linux needs root, Mac does not; inferred/untested for this unit). No system driver normally claims `a108:1000`.
2. **ROM protocol implementation**: constants/requests as in §4; `GET_CPU_INFO` with `0xC0` IN 8 bytes; `SET_ADDRESS`/`SET_LENGTH` high/low halves; bulk transfers; `START1`/`START2` entry split; `FLUSH_CACHES`; optional bulk-IN readback verify. Include timeouts, retries, and explicit "device disappeared" handling.
3. **Stage 1 image for R3 Pro** (the missing piece): must init 24 MHz PLL/clock and 64 MiB LPDDR with **R3 Pro-correct parameters**, then return to `ra` without clobbering ROM data, or otherwise transition to stage 2. Viable paths:
   - Reverse the Cloner `ginfo` format and send Cloner `spl.bin` with a ginfo built for R3 Pro's LPDDR (use stock SPL parameters as ground truth; compare with Cloner `LPDDR_KMS5U000JM_B308` generic values). Cloner `spl.bin` is already raw and returns to ROM after DDR init (observed).
   - Build Rockbox/hwstub X1000 SPL for 64 MiB with R3 Pro DDR parameters, or patch stock SPL to return to `ra` after DDR init (must not leave the stock `jalr s0` U-Boot load path). Do not assume Rockbox's generic 64 MiB values work (observed timing conflicts).
   - Do **not** send the stock mtd0 SPL unchanged: it will try to boot from NAND and not return to the ROM (observed control flow).
4. **Stage 2 image for R3 Pro**: must be loaded to DRAM and own USB + SFC NAND. Options:
   - Obtain/adapt a Cloner X1000 stage 2 (`uboot.bin`) plus R3 Pro board config/partitions; Cloner's U-Boot already has SFC NAND read/write/erase code and `GD5F1GQ5UE` NAND table strings; need determine exact USB descriptors and reverse/implement the Cloner burner protocol to drive it from a Mac, or run the existing Cloner on Linux/Windows with a custom R3 Pro package.
   - Or build a custom stage 2 (small USB vendor-bulk device + SFC NAND driver; hwstub's X1000 USB stack is a useful minimal reference but supports EP0 only and is not a flasher; Rockbox's usb-x1000/usb-designware code is another reference). Implementing SFC NAND for GD5F1GQ5UEYIG (2 KiB page, 128 KiB block, 64 B OOB, ECC) is non-trivial; validate read-only first.
   - Or use an existing Linux/U-Boot kernel? Not practical: stock U-Boot has only `sfcnand read` and no USB gadget/DFU (observed strings in mtd0; `bootcmd=sfcnand read ... ;bootm`), and a Linux kernel is far larger/slower and needs USB gadget configuration. A purpose-built stage 2 is simpler.
5. **Flash operation policy**: read all six partitions first (or use existing adb/root backup; recovery.md §9), verify hashes; write mtd2/mtd4 via stock `.upt` where possible; treat mtd0/mtd3 writes as high risk; never write mtd5 personal data; preserve VERSION.TXT/UPDATE.TXT rules if using SD recovery. For boot ROM recovery of a brick, only restore mtd partitions with a known-good full dump of the same revision/unit; do not use X1600 bootloaders/U-Boot (`docs/research/verify-b.md` corrections).

### 6.2 Cloner route on non-macOS (practical fallback)

- The local Cloner packages are Windows/Ubuntu (`cloner-2.5.80.2-ubuntu_alpha.tar.bz2`, `cloner-2.5.80.2-windows_alpha.zip`); no macOS build was found in the repo. A Mac user could run the Ubuntu build on Linux (VM/another machine) if an R3 Pro Cloner package existed; the guide says boot with the boot ROM key, Cloner detects the SoC, loads first/second preloaders, checks config, erases NAND, flashes policies, reboots (`third_party/community/hiby-modding__hiby_os_crack/guides/UNBRICKING.md`). But **no R3 Pro Cloner package** is present (only R1/R3II/TempoTec X1600 recovery packages), and the generic X1000 config is not matching R3 Pro partitions/NAND. HiBy's 2.2 download reportedly included Cloner files but the link was 404 (community.md); 4PDA hosts named R3 Pro/Saber Cloner packages requiring login (community.md/verify-b.md). Obtaining the R3 Pro package (or asking HiBy support) is the lowest-effort path to a known-good stage1/stage2/config; still verify contents before use (no X1600 loaders).

### 6.3 First safe validation sequence for a future Mac flasher (no flash writes)

(Static analysis only in this report; for later hardware work.)
1. Enter USB boot with Previous while plugging in; confirm a108:1000 in system USB listing. If nothing shows, check cable/port; do not write anything.
2. `GET_CPU_INFO` (`0xC0`, 8 bytes); expect `X1000_v1`; log raw bytes.
3. Test RAM write/read via `SET_ADDRESS`/`SET_LENGTH` + bulk OUT/IN in spare DRAM/TCSM only after DDR is initialized? Before DDR, only TCSM is safe: write/read a few bytes in TCSM region not used by ROM (`0xf4001800`+? avoid clobbering ROM stack; maybe write to `0xf4002000` if safe, or use read-only bulk IN of `0xf4001000` to read ginfo/ROM data). Avoid writing registers/SLPC/`0xb00000cc` until understood.
4. Load a reviewed stage 1 (Cloner or Rockbox with R3 Pro DDR params) and verify it returns to ROM (USB control request succeeds after wait; do not yet start stage 2). Probe memory readback at `0x80000000` after DDR init to confirm DRAM works (read-only).
5. Only after stage 1/DDR is verified, load stage 2 and verify read-only flash ID/partition read before any erase/write. Keep battery charged and do not interrupt.

## 7. Open questions / things not established

1. **USB descriptors on X1000 ROM**: exact device/interface/string descriptors and interface class (255 is inferred from X1600); only VID/PID/endpoints from PM. No X1000 `lsusb -v` / descriptor dump exists in the repo.
2. **R3 Pro USB boot key on hardware**: Previous (PB28/BOOT_SEL0) is strongly supported by wiring/manuals, but not tested in this static report; Next is an ADC key. Also BOOT_SEL2/PB30 strap vs 24 MHz boot log (§2) needs a board check.
3. **Automatic fallback to USB** on this unit when SPL/NAND is corrupt is documented for the chip (SFC fail → MSC1 → USB) but untested; depends on the exact boot ROM version and board pull-ups.
4. **GET_CPU_INFO string/direction** on X1000: `"X1000_v1"`/0xC0 comes from jztool source (verified only on X1600 hardware per its comment); confirm on the R3 Pro by one harmless request.
5. **`SET_DATA_LENGTH` semantics on X1000**: jztool sends it; usbboot omits it in stage1; hwstub warning applies to old JZ IDs. Determine whether length is required/ignored for bulk OUT and any max transfer length/alignment.
6. **Cloner `ginfo` layout/tags** at `0xf4001000` not fully decoded; tag constants `0x44445200`, `0x44455445`, `0x42444946`; how `ModuleDDR` builds it from `ddrs/LPDDR/*.cfg`; how to encode R3 Pro's 64 MiB LPDDR parameters (stock SPL values vs Cloner generic `LPDDR_KMS5U000JM_B308`/`JEDEC`).
7. **Purpose of the Cloner stage-1 `0xb00000cc` ("burn") check and Boot ROM call `0xbfc0320c`**: observed branch; whether host must set `0x6275726e`, what ROM routine does, and whether it is required for R3 Pro burn flow.
8. **Cloner stage-2 USB protocol and descriptors**: proprietary Ingenic burner (ack/CRC/full_size, vendor request type, `jz_usb_burner_vdr`); request numbers, bulk framing, USB VID/PID/descriptors, and readback/verify commands not reversed. Also whether Cloner X1000 `uboot.bin` handles R3 Pro NAND geometry/partition map with the right config.
9. **R3 Pro Cloner package**: absent from the repo; existing R1/R3II/TempoTec packages are X1600; HiBy R3 Pro Cloner download missing (404 at earlier research). Need obtain/verify or build.
10. **`download_params` effects on mtd0**: Cloner `[sfc] download_params=1` and `repack_uboot.py` offsets (0x80 DDRID, 0x200 secureID, 0x5800 partition) — does X1000 Cloner write those into the flashed mtd0 U-Boot? Confirm before using Cloner to write a raw mtd0 image.
11. **Patching stock R3 Pro SPL to return after DDR init**: exact safe patch point / whether stock SPL's `ra` is intact at that point; not attempted here.
12. **Secure boot/eFuse**: stock mtd0 key area is all zero and eFuse SECBOOT_EN not read (prior docs); whether USB boot stage upload is gated by secure boot on this unit is unknown. Cloner's `security/x1000/key.bin` exists but is a 220-byte placeholder; do not assume.

## 8. Sources inspected (paths and anchors)

- `third_party/hw/datasheets/X1000_PM.pdf`: §27 (pp. 687-700), especially §27.1 Table 27-1, §27.2, §27.3, §27.5 pp. 693-697 Tables 27-3..27-9, §27.6-27.8; §11.1.2.20 / §11.2.2 (CPM scratch/SLPC registers) for register context; extracted text in scratchpad `x1000_pm.txt`.
- `third_party/hw/datasheets/X1000_DS.pdf`: §2.2 pinout BOOT_SEL0/1/2 (PB28/29/30), §3.5.3 Table 3-12 and boot flow (pp. 33-35); extracted text in scratchpad `x1000_ds.txt`.
- `dumps/2027-01-01-stock/mtd0-uboot.bin`: header at 0x0, SPL code at file 0x800 (`0xf4001800`), main `0xf4001afc`, DDR config around `0xf4002418`-`0xf4002600`, banner/boot jump path, jump to `0x80100000`; `strings` for U-Boot/SFC. (Read-only; not modified.)
- `third_party/hw/rockbox/mtd0/r3pro_mtd0.bin`: Saber 2022 mtd0 header/SPL comparison.
- `third_party/hw/rockbox/boot_log.txt`: 64 MiB DRAM, APLL 1008 MHz, MPLL 600 MHz, bootcmd, NAND strings, partition reads, logs; GPIO debug. (Contains another owner's serial/MAC; not quoted.)
- `third_party/recovery/rockbox/utils/ingenic_tools/usbboot.c` (requests, X1000 profile, flow); `utils/jz4760_tools/usbboot.c` (request definitions/flow); `utils/jztool/src/usb.c`, `src/device_info.c`, `src/x1000.c`, `README.md` (X1000/X1600 IDs, CPU info, addresses, delays, implementation comments); `tools/mkspl-x1000.c` (SPL header layout/magic/CRC7); `firmware/target/mips/ingenic_x1000/spl-x1000.c`, `spl.lds`, `export/x1000.h` (TCSM/stage addresses, clock/DDR init, USB boot return path); `utils/hwstub/stub/x1000/spl/spl.c`, `spl.lds`, `spl-start.S`, `hwstub.lds`, `Makefile`, `target-config.h`, `usb_drv_x1000.c`, `crt0.S` (raw stage1 + DDR init + EP0 USB + LOAD header); `utils/hwstub/lib/hwstub_usb.cpp` (request warnings/old JZ scope).
- `third_party/community/hiby-modding__hiby_os_crack/tools/cloner-2.5.80.2-windows_alpha.zip`: `configs/platforms.cfg`, `configs/x1000/*.cfg`, `firmwares/x1000/config.cfg`, `firmwares/x1000/spl.bin`, `firmwares/x1000/uboot.bin`, `scripts/repack_uboot.py`, `scripts/generate_ingenic_package.py`, `scripts/extract_configs.py`, `core.exe` strings. Extracted copies in scratchpad: `cloner_x1000_spl.bin`, `cloner_x1000_uboot.bin`, `cloner_core.exe`, `cloner_spl_disasm_full.txt`.
- `third_party/community/hiby-modding__hiby_os_crack/firmwares/r1/recovery_cloner/HiBy_R1_v2.0_cloner_2.5.80.2.zip` (package structure/config examples only, X1600; not to be used on R3 Pro); `guides/UNBRICKING.md`.
- `docs/research/recovery.md` §3-§5, `hw.md` §7-§8, `verify-b.md` corrections, `community.md` Cloner notes; `docs/re/SWARM-BRIEF.md` task 50.

No device, adb, USB, network, or firmware execution was used for this report. No repository files other than this report and scratchpad files were written.
