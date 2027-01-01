# k19: SFC NAND, UBI and UBIFS (stock 2.2 kernel and rootfs)

Role: k19-nand-ubi. Date: 2027-01-01. Static analysis only; no device, adb, USB, emulator or firmware code was run.

Inputs read:
- `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` (stock 2.2 Linux 3.10.14, reconstructed ELF)
- `firmware/firmware/v2.2-mirror-extracted/` (rootfs scripts and binaries)
- `dumps/2027-01-01-stock/mtd{0,4,5}-*.bin` (unit dump; mtd4/mtd5 only for UBI/UBIFS headers and XREF via hashes, see `INVENTORY.md`)
- `firmware/firmware/schrodienieur-v2.2-mirror/iso/SYSTEM.UBI` (stock rootfs image)
- `third_party/hw/rockbox/boot_log.txt` (Saber 2022 boot log, Jan 13 2023 kernel) and `third_party/hw/rockbox/mtd0/r3pro_mtd0.bin` (Saber 2022 mtd0)
- `third_party/recovery/rockbox/tools/mkspl-x1000.c` (SPL header definition)

Labels: **observed** = bytes/instructions inspected; **inferred** = reasoning from those; confidence = high/medium/low. Addresses are virtual addresses in `vmlinux.elf`.

## 0. Bottom line

- The NAND driver is a custom Ingenic SFC-NAND driver (`drivers/mtd/nand/jz_sfcnand.c`, `jz_sfc_probe` @ `0x806fc274`, `jz_sfcnand_*` @ `0x802a44cc`-`0x802a5b9c`). It does **not** run the generic nand_base data/ECC path; it talks to the chip through SFC PIO/FIFO registers and uses the chip's **on-die ECC** status bits.
- **Chip and partition tables are stored inside mtd0 at offset `0x3c00`**, not only compiled in. The kernel reads a 2048-byte window at mtd0 `0x3c00` during probe, checks magic `0x6e616e64` (`"dnan"`), loads 9 flash descriptors (only the first is the GD5F1GQ5UEYIG) and then a 6-entry partition table at mtd0 `0x3ee0`. Compiled-in tables at `0x80696c30` and `0x80696b70` are fallbacks. **[observed, high]**
- The fallback flash table does **not** contain `c8:51` (GD5F1GQ5), so on this unit the mtd0 table is required for the driver to identify the chip. **[observed for table contents; probe consequence inferred, high]**
- Partition map is the known 6 partitions (uboot/logo/kernel/recovery/rootfs/data), sized 512K/2.5M/6M/7M/64M/remainder. The kernel parses `mtdparts=` via `cmdlinepart` if present, but stock bootargs has no `mtdparts=`; therefore the mtd0 table (or the identical compiled-in fallback) is used. **[observed, high]**
- ECC is on-die, reported via SPI-NAND status bits 4:5. The read path counts status 0/1 as success and logs status 2/3. Its error encoding is truncated to one byte, so `mtd_read` sees `0xb3` (179) and maps it to `-EUCLEAN`, not `-EBADMSG`; UBI consequently logs a "fixable bit-flip" rather than uncorrectable ECC. **[observed code path, high; runtime consequence inferred, medium]**
- UBI attaches mtd4 as ubi0 (`rootfs` volume, 488 PEBs reserved) and mtd5 as ubi1 (`data_vol` volume, 360 PEBs reserved), both dynamic volumes, layout PEBs 0/1 and 129/130. All EC/VID headers and volume-table CRCs in the unit dumps are valid. PEB=131072, VID header at 2048, data at 4096, LEB=126976. **[observed, high]**
- Rootfs is UBIFS mounted **rw** (`root=ubi0:rootfs`, bootargs `rw`, plus `rcS` remount rw). Stock image superblock has 374 LEBs / max 480; the device's rootfs superblock has 480/480 (grown on device). Data volume is UBIFS `rw`, 360 LEBs, LZO default compression. `S30_mount_userdata` mounts `ubi1_0` on `/data` (and creates `data_vol` with `ubimkvol -m` if `/dev/ubi1_0` is absent). **[observed, high]**
- Rootfs ships full mtd-utils 1.5.1 (`nanddump`, `nandwrite`, `flash_erase`, `ubiformat`, `ubinfo`, `ubiattach`, etc.) plus BusyBox. **[observed, high]**

## 1. Partition layout and partition parsing

### 1.1 Layout (observed)

U-Boot bootargs in `mtd0-uboot.bin` at file offset `0x463ec` (and boot log):

```
bootargs=console=ttyS2,115200n8 mem=32M@0x0 ... init=/linuxrc ubi.mtd=4 root=ubi0:rootfs ubi.mtd=5 rootfstype=ubifs ... rw
bootcmd=sfcnand read 0x300000 0x400000 0x80600000 ;bootm 0x80600000
```

Kernel boot log (Saber 2022) prints the six partitions created on `"sfc_nand"`:

| mtd | Name | Offset | Size | Dump size |
|---|---|---|---|---|
| 0 | uboot | 0x000000 | 0x80000 (512 KiB) | 524288 |
| 1 | logo | 0x080000 | 0x280000 (2.5 MiB) | 2621440 |
| 2 | kernel | 0x300000 | 0x600000 (6 MiB) | 6291456 |
| 3 | recovery | 0x900000 | 0x700000 (7 MiB) | 7340032 |
| 4 | rootfs | 0x1000000 | 0x4000000 (64 MiB) | 67108864 |
| 5 | data | 0x5000000 | remainder to 128 MiB (48 MiB) | 50331648 |

Offsets/sizes match the unit dump files and `dumps/2027-01-01-stock/INVENTORY.md`.

### 1.2 Compiled-in fallback table (observed)

- `0x80696b40` is the SFC platform-data block (cross-referenced from data at `0x8071eff8`; layout matches `0x806fc...` probe accesses):
  - `+0x14` -> `0x80696b5c`: `{ flash_table = 0x80696c30, count = 9, partitions = 0x80696b70, nr_parts = 6 }`
  - `+0x1c` via `0x80696b5c` -> partition array `0x80696b70`
- Partition array `0x80696b70`, `struct mtd_partition` 0x20 bytes each:
  - name pointers: `0x806133c8` "uboot", `0x806133d0` "logo", `0x80612788` "kernel", `0x80642014` "recovery", `0x806133d8` "rootfs", `0x80642664` "data"
  - sizes: `0x80000`, `0x280000`, `0x600000`, `0x700000`, `0x4000000`, `0` (`MTDPART_SIZ_FULL`)
  - offsets: entry 0 = 0; entries 1-5 = `0xffffffffffffffff` (`MTDPART_OFS_APPEND`)
  - `mask_flags` = 0 and `ecclayout` = NULL for all six; no kernel read-only mask
- Flash fallback table `0x80696c30`, `9` entries, stride `0x50`:
  - `+0x00`: manufacturer byte in the low byte of a u32 (`0xef`, `0xc8`, `0x9b`, `0xe5`, `0xc9`, `0xb2`, `0xa1`)
  - `+0x04`: device byte (`0xaa`, `0xd1`, `0x12`, `0x71`, `0xb1`, `0x51`, `0x48`, `0xe1`)
  - `+0x05`: name string (e.g. `GD5F1GQ4UBYIG`, `QPSYG01AW0A-A1`, `PN26G01AWSIUG-1Gbit`)
  - No entry has manufacturer `0xc8` + device `0x51`; the closest is entry `0xc9:0x51` (QPSYG01AW0A-A1).

### 1.3 Runtime tables read from mtd0 (observed, key finding)

`jz_sfc_probe` (`0x806fc274`) does this before probing/flash geometry:

1. Calls `jz_sfc_nandflash_read_ops(flash, buf100, page=0, col=0, len=100, &retlen)` and reads **byte 11** of the first 100 flash bytes: `lb s5,0xb(buf); s5 <<= 10`. In both mtd0 dumps byte `0x0b = 0x02` -> page size `0x800` (2048). This is `sig.bpp` from the Ingenic SPL header (`mkspl-x1000.c`: bytes 8-15 of `struct flash_sig` are `type, crc7, ppb, bpp, length`; `bpp=2` means 2 KiB pages). **observed, high**
2. Computes `0x3c00 / page_size = 7` and `0x3c00 % page_size = 0x400`, then reads `page_size` (2048) bytes at **mtd0 offset 0x3c00** into an allocated buffer (`0x806fc754`-`0x806fc780`).
3. Prints `nand_magic=0x%x` (`0x80647034`) with the first word; compares against `0x6e616e64` (bytes `64 6e 61 6e` = `"dnan"`).
4. If the magic matches, it builds replacement tables:
   - header at offset 0: `magic` u32, 4 zero bytes, `version=1` u32 at +8, `count=9` u32 at +12;
   - `9` flash descriptors of `0x50` bytes starting at `0x3c10` (ends `0x3ee0`);
   - at `0x3ee0`: `partition_count=6` u32, then `6` partition descriptors of `0x30` bytes starting `0x3ee4` (only fields through `+0x28` are inside page 7; the last unused `+0x2c` spills to `0x4000`).
   The code at `0x806fcbf0`/`0x806fc7dc`-`0x806fc96c` copies:
   - flash entries: runtime `id0 = flash byte 1` (manufacturer, e.g. `0xc8`), runtime `id1 = flash byte 0` (device, e.g. `0x51`), name `+5..+0x24` (0x20 bytes), fields `+0x28..+0x4d`. The resulting layout exactly matches the static table format read by `jz_sfc_nand_probe` (`0x802a588c`: compares u32 at +0 and byte at +4 against ID bytes 0 and 1).
   - partitions: allocates `count * 0x20`, copies each descriptor's first 0x20 bytes into a per-partition name blob (name is a NUL-terminated string at blob+0), then sets `mtd_partition` `+8` = u32 at desc `+0x20` (size), `+0xc` = 0, `+0x10` = u32 at desc `+0x24` (offset), `+0x14` = 0, `+0x18` = u32 at desc `+0x28` (mask_flags); `+0x1c` left zero (the allocation uses the `0x80d0` GFP mask, likely zeroed).
   - if magic does not match after retries (`0x806fc7b0`-`0x806fc7d8`), it falls back to the platform table (`0x80696b5c`, static `0x80696c30`/`0x80696b70`). If the flash table is missing on this GD5F1GQ5 unit (ID `c8 51`), the fallback has no matching entry and `jz_sfc_nand_probe` would print `ingenic: Unsupported ID %02x,%02x` and fail. **[observed code/tables; consequence inferred, high]**
5. The descriptor at `0x3c10` in both dumps is `GD5F1GQ5UEYIG` with flash bytes `[0]=0x51` (device), `[1]=0xc8` (vendor), which becomes runtime ID `0xc8 0x51`. **[observed, high]**

**Observed flash descriptor 0 contents (mtd0 `0x3c10..0x3c5f`):**

| field offset | unit mtd0 | Saber 2022 mtd0 | interpreted |
|---|---|---|---|
| +0x00 / +0x01 | 0x51 / 0xc8 | 0x51 / 0xc8 | device / manufacturer ID |
| +0x05 | `GD5F1GQ5UEYIG` | same | name |
| +0x20 | 0x400 | 0x700 | unknown (kernel copies into name blob but does not use; maybe U-Boot timing/ECC option) |
| +0x24 | 0 | 0 | ignored |
| +0x28 | 0x800 | 0x800 | page size (2048) |
| +0x2c | 0x40 | 0x40 | OOB size (64) |
| +0x30 | 0 | 0 | ignored |
| +0x34 | 0x20000 | 0x20000 | erase block size (128 KiB) |
| +0x38 | 0x08000000 | 0x08000000 | device size (128 MiB) |
| +0x3c | 0x40 | 0x40 | ignored by kernel |
| +0x40 | 0x78 | 0x78 | timing field (120) |
| +0x44 | 0x258 | 0x258 | 600; passed to `__udelay()` before program status poll |
| +0x48 | 0x2710 | 0x2710 | 10000; loaded to `s0+0x374` (use not traced) |
| +0x4c | 0x18 | 0x18 | 24; selects 3 dummy bytes for READ CACHE (vs 0x20 -> 4) |

Other entries in both mtd0 tables include `DS35Q1GA-IB-1Gbit` (`e5:0x71`), `GD5F1GQ4UBY1G-1Gbit` (`c8:0xb1`), `W25N01GVxxIG` (`ef:0xaa`), `PN26G01AWSIUG-1Gbit` (`a1:0xe1`); bytes at `+0x10..+0x1f` differ between the two mtd0 images and appear to be per-build metadata copied into the name blob but not interpreted by the kernel.

**Observed mtd0 partition descriptor examples:**

| idx | name | +0x10..+0x1f (unit) | size (+0x20) | offset (+0x24) | mask (+0x28) | +0x2c |
|---|---|---|---|---|---|---|
| 0 | uboot | `d2d02693 d0010088 01000000 07000000` | 0x80000 | 0 | 0 | 0 |
| 3 | recovery | `68ac0a01 00000000 00000400 803e7b01` | 0x700000 | 0x900000 | 0 | 0 |
| 4 | rootfs | `d2d02693 d0010080 00000000 04000000` | 0x4000000 | 0x1000000 | 0 | 1 |
| 5 | data | `68ac0a01 00000000 00000400 803e7b01` | 0 | 0x5000000 | 0 | 1 |

The `+0x2c` byte is 1 for rootfs and data (the two UBI partitions) and 0 for the other four; the kernel never reads it. It is likely consumed by U-Boot or the recovery updater; not confirmed here. **[inferred, medium]**

### 1.4 mtd_device_parse_register call (observed)

In `jz_sfc_probe` (`0x806fcb48`-`0x806fcb68`) the MTD device is registered with:

- `mtd_device_parse_register(mtd=s0, types=&stack[0x40], parser_data=NULL, parts=s5, nr_parts=s1)`
- `stack[0x40] = 0x80644140` ("cmdlinepart"), `stack[0x44] = NULL`; `s5` = partition array pointer, `s1` = 6.
- `parse_mtd_partitions` (`0x80292430`) tries `cmdlinepart` via `parse_cmdline_partitions` (`0x80294440`, `mtdparts=` variable at `0x80729168`, setup hook `mtdpart_setup` `0x806fc180`). On stock bootargs there is no `mtdparts=`, so it returns 0 and the supplied 6 partitions are added (`add_mtd_partitions` `0x80292248`).
- Note: if a bootloader/cmdline adds `mtdparts=...`, it takes precedence over the mtd0/compiled-in table. **[observed, high]**

## 2. SFC NAND driver, commands and ECC

### 2.1 Driver structure (observed)

- `jz_sfc_init` `0x806fc24c` (platform driver init), `jz_sfc_probe` `0x806fc274` (probe, table loading, MBT/MTD registration), `sfc_nand_plat_resource_init` `0x802a552c` (maps SFC registers, gets IRQ, clocks `cgu_ssi` and `sfc`, sets clock rate) **[observed]**
- String names in the kernel: `drivers/mtd/nand/jz_sfcnand.c` (`0x80646c54`), MTD name `"sfc_nand"` (`0x80647060`), platform driver/match `"jz-sfc"` (`0x80614e28`).
- Low-level transfer is `jz_sfc_pio_txrx` `0x802a4138` (SFC FIFO/register PIO with `request_threaded_irq`; no DMA helper call in this path). **[observed]**
- Chip detection: `jz_sfc_detect_id` `0x802a5718` sends SPI NAND `0x9f` READ ID, gets 4 bytes, compares table entries; `jz_sfc_nand_probe` `0x802a588c` runs a retry loop (prints `sfcnand num=%d`, `sfc nand probe: detect id again` / `ingenic: Unsupported ID %02x,%02x`) and returns the matching descriptor pointer.
- Probe chooses MIPI/SPI transfer clock phase based on SFC clock (`0x806fc3f4` etc.) and loads `mtd` geometry/ops from the matched descriptor (`0x806fc9c4`-`0x806fcb44`):
  - `mtd->erasesize` = descriptor `+0x34`, `mtd->writesize` = `+0x28`, `mtd->size` = `+0x38`, `mtd->oobsize` = `+0x2c`
  - private fields: `mtd+0x368` = `+0x4c` (dummy-cycle selector 0x18/0x20), `+0x36c` = `+0x40`, `+0x370` = `+0x44`, `+0x374` = `+0x48`
  - `mtd->ecc_strength` (`mtd+0x44`) = 2 and `mtd->bitflip_threshold` (`mtd+0x34`) = 2 (`0x806fca34`-`0x806fca3c`; `mtd_ecc_strength_show` `0x8028d9f8` reads +0x44, `mtd_bitflip_threshold_show/store` `0x8028d9bc`/`0x8028d95c` use +0x34)
  - MTD ops: `_erase` = `jz_sfcnand_erase` `0x802a5258`; `_read` = `jz_sfcnand_read` `0x802a5b9c`; `_write` = `jz_sfcnand_write` `0x802a4e40`; `_read_oob` = `jz_sfcnand_read_oob` `0x802a4bb8`; `_write_oob` = `jz_sfcnand_write_oob` `0x802a476c`; `_block_isbad` = `jz_sfcnand_block_bad_check` `0x802a4dc4`; `_block_markbad` = `jz_sfcnand_block_markbad` `0x802a4988`.
  - `nand_chip` is at `mtd+0xdc`; probe sets `mtd->name="sfc_nand"`, `mtd+4 flags |= 0x400`, `nand_chip->block_bad`/`block_markbad`, `nand_chip+0x3c` = `nand_default_bbt` (`0x802a2d40`), `nand_chip+0x90 = 8`, then invokes `nand_default_bbt(mtd)` (`0x806fcb48` -> `0x802a2d40` -> `nand_scan_bbt` `0x802a279c`). With `chip->options` (read at +0x58) not indicating an on-flash BBT option (bit `0x20000` is clear), it builds the bad-block table by scanning rather than storing a BBT in flash. Boot log confirms `"Scanning device for bad blocks"`. **[observed, high; RAM-only BBT inferred from options path, medium]**
- Sysfs attribute `sfc_write_protect` (store/show at `0x802a3758`/`0x802a3790`) writes/reads a global at `0x806c00b4`; the MTD write path `jz_sfcnand_write` checks it at `0x802a4e7c`-`0x802a4ea0` and returns `-EIO` (after `warn_slowpath_null`) if set. The erase path did not show the same global load. **[observed, high for write; erase observation from disassembly]**

### 2.2 SPI-NAND commands used (observed opcodes in disassembly)

| Operation | Symbol / address | SPI command / detail |
|---|---|---|
| Read ID | `jz_sfc_detect_id` `0x802a5718` | `0x9f`, reads 4 ID bytes |
| Get status | `jz_sfc_nandflash_get_status` `0x802a46fc` | `0x0f` GET FEATURE, address `0xc0`, reads 1 status byte |
| Write enable | `jz_sfc_nandflash_write_enable` `0x802a4560` | `0x06` |
| Page load to cache | `jz_sfc_nand_loadpage_cmd` `0x802a44cc` | `0x13` + 3-byte page address |
| Program load | `jz_sfc_nand_write_cmd` `0x802a45c0` | `0x32` (opcode field at transfer struct), address + length; buffer `flash+0x30c` |
| Program execute | `jz_sfc_nand_pro_en_cmd` `0x802a4668` | `0x10` + 3-byte page address |
| Read cache | `jz_sfc_nand_read_cmd` `0x802a4adc` | `0x6b`; dummy bytes selected by descriptor `+0x4c`: `0x18` -> 3, `0x20` -> 4; other values log and return `-EINVAL` (`-0x16`) |
| Block erase | `jz_sfcnand_erase` `0x802a5258` | `0xd8` (only when `mtd->erasesize == 0x20000`; all supported chips here are 128 KiB blocks) |

Other details:
- `jz_sfcnand_read` (`0x802a5b9c`) breaks reads into `min(len, writesize - col)` chunks, loads page via `jz_sfc_nandflash_read_ops` (`0x802a5a28`), copies through the per-device temp buffer at `mtd+0x30c`.
- `jz_sfc_nandflash_read_ops` (`0x802a5a28`): calls `loadpage`, polls status bit 0 (busy) up to 0x7d0 iterations, extracts `ecc = (status >> 4) & 3`, then calls `read_cmd`; `ecc 0/1` stored to a local byte and returned; `ecc 2/3` logs and stores `0xffffffb3` (low byte `0xb3`), then still calls `read_cmd`. On `read_cmd` failure returns the negative error; on success returns the byte via `lbu` (`0x802a5b50`, opcode 0x24 = `lbu`, confirmed from raw word `0x93a20020`).
- `jz_sfcnand_write` (`0x802a4e40`): requires `(to & (writesize-1)) == 0` (else logs and returns `-EINVAL`), copies each page chunk to the `+0x30c` buffer, write-enables, `write_cmd(0x32)`, `pro_en_cmd(0x10)`, `__udelay(mtd+0x370)` (600/700 us from descriptor), polls busy status up to 0x7d0, checks status bit 3 (`P_FAIL`/program fail) and returns `-EIO`, then **reads the page back**, checks ECC status 2/3, and compares readback bytes against the input buffer; ECC error or mismatch returns `-EIO` (`-5`). **[observed]**
- `jz_sfcnand_erase` (`0x802a5258`): checks `from` within size and aligned to `erasesize`; loops blocks, write-enable + `0xd8`, polls busy, checks status bit 2 (erase fail); on failure logs, calls `jz_sfcnand_block_markbad` and returns error. It sets an MTD erase state byte (`mtd_erase_callback` called at end). **[observed]**
- OOB: `jz_sfcnand_read_oob` (`0x802a4bb8`) loads page, checks the same ECC status, and reads main data via `read_cmd(column=0, writesize)` if `ops->datbuf`, and OOB via `read_cmd(column=writesize + ops->ooboffs, ops->ooblen)`. `jz_sfcnand_write_oob` (`0x802a476c`) loads page into cache, copies `ops->oobbuf`/`ooblen`, write-enables, `write_cmd(column=writesize, len=ooblen)`, `pro_en_cmd(page)`, waits and checks status bit 3 / bit0; it does not check ECC after programming. `ops->mode` is not inspected in either function, so `MTD_OPS_RAW` / `nanddump -n` likely does not bypass on-die ECC. **[observed code; tool consequence inferred, medium]**
- Bad block mark: `jz_sfc_nandflash_block_markbad` (`0x802a4988`) builds a 2-byte zero OOB buffer and calls `write_oob` at the block page offset (writes two zero bytes at OOB offset 0); then optionally `nand_update_bbt` if BBT options are active and increments a counter at `mtd+0xd0`.
- Bad block check: `jz_sfcnand_block_bad_check` (`0x802a4dc4`) reads 2 OOB bytes (`ooblen=2`, buffer initialised `0xAA 0xAA`) and returns 0/1. Disassembly: `lhu v0` of the two bytes; if `v0 == 0x00ff` return 0 (good); else return `(bit1(v0) == 0)`. So with two `0xFF` bytes (`0xFFFF`) it is good, with `0x00,0x00` it is bad, `0xFF,0x00` (`0x00FF`) is good, and `0x00,0xFF` (`0xFF00`) is bad. Also the `ops` stack structure fields `datbuf`/`ooboffs`/etc. are not all explicitly zeroed before the call in this function; the init-task zero stack likely makes it work at boot. **[observed instructions; uninitialized-stack risk inferred, medium/low]**

### 2.3 ECC summary and the -EUCLEAN quirk

- No software ECC/Hamming/BCH is used by `jz_sfcnand`: generic `__nand_calculate_ecc`/`__nand_correct_data` exist (`0x802a2ec0`/`0x802a337c`) but are not called from `jz_sfcnand_*` / `jz_sfc_*` (no call references in the disassembled path). The chip's internal ECC is enabled/used implicitly (SPI NAND on-die ECC); the driver only reads the ECC status field from GET_FEATURE/status byte bits 4:5. **[observed, high]**
- `mtd_ecc_strength` = 2 and `mtd->bitflip_threshold` = 2 are set by probe (not necessarily the chip's true 8-bit-correction strength; the field is simply 2 here). **[observed]**
- Read return path:
  - ECC status 0 or 1 -> `read_ops` returns 0/1 (positive); `jz_sfcnand_read` tests only `< 0`, so positive values pass through to `mtd_read` (`0x8028e510`).
  - `mtd_read` checks `mtd->ecc_strength != 0`, then compares `ret < mtd->bitflip_threshold(2)`; 0/1 -> 0, anything >= 2 -> `-0x87` (`-EUCLEAN` in MIPS errno; note `-0x4d` = `-EBADMSG`).
  - ECC status 2/3 -> `read_ops` logs and sets local byte to `0xb3` (179), then `read_cmd` succeeds and `lbu` returns 179. `mtd_read` sees 179 >= 2 -> `-EUCLEAN`.
  - UBI `ubi_io_read` (`0x802aff84`) handles `-EUCLEAN` by printing `"UBI: fixable bit-flip detected at PEB %d"` (string at `0x80649164`) and returning status code 5 when the full length was read (instead of the `-EBADMSG` / uncorrectable path). Practical effect: at the MTD/UBI boundary, on-chip uncorrectable ECC is not reported as `-EBADMSG`; UBI treats it as a fixable bit-flip. UBIFS node CRC/UBI EC/VID CRC will still reject corrupted headers/nodes, but raw UBI volume reads could pass corrupted bytes. **[observed code; runtime consequence inferred, medium-high]**
- Write path checks ECC status 2/3 after read-back and returns `-EIO` (`-5`), and compares readback bytes to input (mismatch -> `-EIO`). **[observed, high]**

## 3. UBI stack

### 3.1 Kernel attach path (observed)

- `ubi_mtd_param_parse` `0x806fcc6c` (parsed from `ubi.mtd=...` via `__setup`; up to 32 entries, stride 0x48): first comma token is MTD number/name (`0x80723570` array); optional second token stored at `+0x40` (`vid_hdr_offset`; parser supports K/M/G style suffixes), optional third at `+0x44` (`max_beb_per1024`). Stock bootargs only uses bare `ubi.mtd=4` and `ubi.mtd=5`, so both optional values are 0 (kernel defaults).
- `ubi_init` `0x806fcee8` loops the parsed entries in order, resolves MTD by number or name (`get_mtd_device`/`get_mtd_device_nm`; also a path fallback), and calls `ubi_attach_mtd_dev(mtd, ubi_num=-1, vid_hdr_offset, max_beb_per1024)` at `0x806fd170`. With `ubi_num=-1` the first is ubi0 and the second ubi1 -> **ubi0 = mtd4/rootfs, ubi1 = mtd5/data**; boot log confirms.
- `ubi_attach_mtd_dev` `0x802a9ba8` -> `ubi_attach` `0x802b5418`; `ubi_read_volume_table` `0x802a6668` reads the two layout PEBs (volume id `0x7fffefff`, LEB 0/1), validates records (172-byte records, max volume count = min(128, LEB size/172) = 128), `ubi_eba_init` `0x802af494`, `ubi_wl_init` `0x802b3eac`, starts `ubi_thread` (`0x802b3ce0`) for each device. Boot log: `ubi_bgt0d`/`ubi_bgt1d`.
- `ubi_io_read_ec_hdr` `0x802b04dc`, `ubi_io_read_vid_hdr` `0x802b073c`, `ubi_io_read` `0x802aff84`, `ubi_io_write` `0x802b1014`, `ubi_io_sync_erase` `0x802b19a4`; UBI has no on-flash BBT, only EC/VID headers and PEB scrub/erase.
- RW paths: `ubi_eba_read_leb` `0x802ad580`, `ubi_eba_write_leb` `0x802ad97c`, `ubi_eba_atomic_leb_change` `0x802ae6c8`, `ubi_eba_copy_leb` `0x802aeb68`, wear-leveling `ubi_wl_get_peb` `0x802b34b4` / `ubi_wl_put_peb` `0x802b3690`. UBI char device ioctls: `ubi_cdev_ioctl` `0x802aab94` (volume create/resize/update, etc.); `ubi_change_vtbl_record` `0x802a632c`.

### 3.2 Observed UBI state in unit dumps (observed, high)

Parameters: PEB = 131072 B (128 KiB), min I/O = 2048, VID header offset = 2048, data offset = 4096, LEB = 126976 B (131072-4096). All EC/VID header CRCs and both layout-volume record CRCs validate (kernel CRC = `crc32_le(~0)`; Python `zlib.crc32 ^ 0xffffffff`).

| | mtd4 (rootfs) | mtd5 (data) |
|---|---|---|
| PEB count | 512 | 384 |
| EC header magic / version | `UBI#`/1 all 512 | `UBI#`/1 all 384 |
| EC range | 5..62 | 1..24 |
| image sequence number | 0x400... (1074060313) | 2045658304 |
| layout PEBs (vol id `0x7fffefff`) | PEB 0 lnum 0, PEB 1 lnum 1 | PEB 129 lnum 0, PEB 130 lnum 1 |
| user volume | id 0, name `rootfs`, type 1 (dynamic), align 1, data_pad 0, flags 0, reserved_pebs 488 | id 0, name `data_vol`, type 1 (dynamic), align 1, data_pad 0, flags 0, reserved_pebs 360 |
| mapped data PEBs (vol 0) | 383 (lnum 0..418) | 53 (lnum 0..359) |
| lnum 0 map PEB | 427 | 132 |
| volume CRC copies | both layouts agree, CRC OK | both layouts agree, CRC OK |

The Saber 2022 boot log independently reports for its unit: mtd4 name "rootfs", 64 MiB, PEB 131072, LEB 126976, min/max I/O 2048/2048, VID 2048, data 4096, good PEBs 512, bad 0, corrupted 0, max/mean EC 18/10, image seq 1320591678; mtd5 name "data", 48 MiB, 384 good PEBs, max/mean EC 6/3, image seq 583306566. Both logs report 2 layout PEBs and 20 PEBs reserved for bad-PEB handling. Note user volumes use 488/512 and 360/384 PEBs; the 24-PEB overhead is 2 layout + 20 bad reserve + 2 not accounted for in this static read (open question). **[observed, high; 2 PEBs open]**

UBI semantics:
- mtd5 has 329 PEBs with valid EC headers but erased/empty VID headers (`0xffffffff`): free PEBs for UBIFS/UBI GC.
- UBI background threads and wear leveling are active; rootfs and data are attached **rw** (no `,ro` on `ubi.mtd=` and `rw` in cmdline).
- UBI updates volume table copies and writes new EC/VID headers; power loss during write can leave recovery state, normally handled by UBI attach/erase counters.

### 3.3 Mount/rootfs/data rules in the rootfs scripts (observed)

- Kernel cmdline (U-Boot): `ubi.mtd=4 root=ubi0:rootfs ubi.mtd=5 rootfstype=ubifs ... rw`; rootfs is mounted by the kernel from UBIFS volume `ubi0:rootfs` (boot log: `UBI: attaching mtd4 to ubi0` ... `VFS: Mounted root (ubifs filesystem) on device 0:11`, `/proc/mounts`: `ubi0:rootfs / ubifs rw,relatime 0 0`).
- `/etc/init.d/rcS` line 8: `/bin/mount -o remount,rw /`; then `mount -a` (fstab mounts proc/sys/tmpfs /dev,/tmp; `/dev/root` ext2 line is `noauto`). So rootfs is rw regardless of kernel mount state.
- `S20urandom`: writes `/etc/random-seed` on every boot (`dd if=/dev/urandom of=/etc/random-seed count=1`) -> writes to rootfs UBIFS at every boot. **[observed]**
- `S30_mount_userdata`:
  - `ubi1_0=/dev/ubi1_0`; if not a char device, runs `/usr/sbin/ubimkvol /dev/ubi1 -m -N data_vol` (create max-size dynamic volume named `data_vol`).
  - mkdir `/data` if absent; `/bin/mount -t ubifs ubi1_0 /data` (rw by default; no options).
  - Ends with `cat /proc/mounts | grep ubi0`; the script's exit status is that of grep (rootfs is present, so 0 even if the /data mount fails). Thus a missing/data mount failure does not stop rcS. **[observed script; failure consequence inferred, high]**
- `S39_recovery`: if `/data/recovery_all` exists, runs `/usr/bin/recovery_all.sh` and reboots (`echo clear > /proc/jz/reset/reset; reboot`). `recovery_all.sh` clears `/var/lib/bluetooth`, `/var/lib/dbus`, `/usr/var`, moves `factory_mode_c2/c3` if present, then deletes `/data` files (the arg-1 branch keeps `usrlocal_media.db`; the no-arg branch does `rm -rf /data/*` - though `$1` is unquoted in `[ $1 = 1 ]`, a shell quirk). Do not create `/data/recovery_all`. **[observed]**
- `S92_03_start_music_player`/`hiby_player.sh` are userspace; `S99` clears the U-Boot watchdog scratch mark (see other roles).

### 3.4 UBIFS superblocks observed (observed, high)

CRC32 of each superblock validates (`ubifs_ch` magic `0x06101831`, type 6). Fields from `SYSTEM.UBI` (rootfs image), mtd4 LEB0 (rootfs device), mtd5 LEB0 (data device):

| field | SYSTEM.UBI | mtd4 device | mtd5 device |
|---|---|---|---|
| min_io_size | 2048 | 2048 | 2048 |
| leb_size | 126976 | 126976 | 126976 |
| leb_cnt | 374 | 480 | 360 |
| max_leb_cnt | 480 | 480 | 360 |
| max_bud_bytes | 7491584 | 7491584 | 1904640 |
| log_lebs / lpt_lebs / orph_lebs | 4 / 2 / 1 | 4 / 2 / 1 | 3 / 2 / 2 |
| jhead_cnt / fanout / lsave_cnt | 1 / 8 / 256 | same | same |
| fmt_version | 4 (w4/r0) | 4 | 4 |
| default_compr | 1 (LZO) | 1 (LZO) | 1 (LZO) |
| reserved for root (rp_size) | 0 | 0 | 2222080 |
| UUID | `44096b79dd524d79b280d39bc063a138` | same `4409...a138` | `1ffedbba8d254bf39285157b12685b9b` |

- Rootfs image (`SYSTEM.UBI`) is a **bare UBIFS** image (no UBI EC/VID headers), 47,489,024 bytes (374 LEBs * 126976), max_leb_cnt 480, LZO. The device mtd4 superblock has the same UUID and filesystem settings but `leb_cnt = max_leb_cnt = 480`, consistent with UBIFS using the full rootfs volume after rw mount/grow (rootfs UBI volume reserves 488 PEBs, max volume LEBs 488; UBIFS max_leb_cnt 480). **[observed; growth mechanism inferred, medium-high]**
- Data device superblock has 360 LEBs, journal 3 LEBs, reserved-for-root 2,222,080 bytes, UUID distinct from rootfs. Boot log shows data UBIFS mounted after `recovery needed`/`recovery completed` (journal replay) on another unit; `ubifs_replay_journal` `0x8018e7e0` handles this automatically.
- Kernel compression: UBIFS default LZO; LZO routines present (`lzo1x_1_compress` `0x8021f150`, `lzo1x_decompress_safe` `0x8021f3d0`; `ubifs_compress` `0x801988d0`, `ubifs_decompress` `0x80198a00`). zlib/deflate symbols also present (`deflate_compress` `0x801ea610`, `zlib_deflate` etc.) but superblock default_compr=1 is LZO. **[observed]**
- UBIFS kernel entry points: `ubifs_mount` `0x8018327c`, `ubifs_read_superblock` `0x80184be4`, `ubifs_remount_fs` `0x80182510`, `ubifs_show_options` `0x80181748`, `ubifs_leb_read` `0x80186074`, `ubifs_leb_write` `0x80186118`, `ubifs_writepage` `0x8017de4c`, `ubifs_wbuf_write_nolock` `0x801872bc`, `ubifs_jnl_write_data` `0x8017adf8`, `ubifs_run_commit` `0x80191a70`, `ubifs_fsync` `0x8017e0cc`, `ubifs_sync_fs` `0x80181a08`, `ubifs_garbage_collect` `0x80192ab4`, `ubifs_bg_thread` `0x80191ba8`.
- Rootfs and data are rw; power loss during a rootfs or data write can cause UBIFS recovery/journal replay or corruption. `/data` is a separate UBI volume (mtd5), so factory-reset wiping `/data` does not reflash rootfs.

## 4. Flash tools in stock rootfs (observed)

Stock rootfs contains mtd-utils 1.5.1 binaries in `usr/sbin/` (version strings verified on `ubinfo`, `ubiformat`, `flash_erase`, `ubimkvol`; other binaries same build, all dynamically linked MIPS32r2 LE glibc ELF `/lib/ld.so.1`):

- `usr/sbin/nanddump`: options include `--oob/-o`, `--omitoob` (default omit OOB), `--noecc/-n`, `--bb=padbad|dumpbad|skipbad`, `--forcebinary/-a`, `-s`, `-l`, `-f`. It uses `ECCGETSTATS` ioctl and prints `ECC failed`/`ECC corrected` when available.
- `usr/sbin/nandwrite`: `-a/--autoplace`, `-m/--markbad`, `-n/--noecc`, `-o/--oob`, `-O/--onlyoob`, `-p/--pad`, `-s/--start`, `-b/--blockalign`.
- `usr/sbin/flash_erase` (MEMERASE; `-u/--unlock`), `flash_lock`, `flash_unlock`, `flashcp`, `mtd_debug`, `mtdinfo` (`--map`, `--ubi-info`, prints default UBI VID offset), `mkfs.jffs2`, `ftl_check`.
- UBI tools: `ubiformat` (formats an MTD and writes UBI images; supports VID header offset, min I/O, subpage, UBI version, image seq; default UBI version 1), `ubinize`, `ubinfo`, `ubiattach` (`-O vid-hdr-offset`, `-b max-beb-per1024`; warns kernel <3.7 unsupported reserved PEB change), `ubidetach`, `ubiblock`, `ubicrc32`, `ubimkvol`, `ubimkvol` (`-m` max available, `-N name`), `ubirmvol`, `ubirsvol`, `ubirename`, `ubiupdatevol`.
- No `mkfs.ubifs` was found in the rootfs (images must be built externally). `mkfs.jffs2` is present but irrelevant to this NAND/UBI setup.
- Device node access is through MTD char devices `/dev/mtd0..5` / `/dev/mtd0ro..` and UBI char nodes `/dev/ubi_ctrl`, `/dev/ubi0`, `/dev/ubi0_0`, `/dev/ubi1`, `/dev/ubi1_0`; kernel mtdchar entry points: `mtdchar_open` `0x8029279c`, `mtdchar_read` `0x80293ed0`, `mtdchar_write` `0x80293c68`, `mtdchar_ioctl` `0x80292d28`, `mtdchar_readoob` `0x80292ae8`, `mtdchar_writeoob` `0x80292948`; MTD core `mtd_read` `0x8028e510`, `mtd_write` `0x8028e5d0`, `mtd_read_oob` `0x8028e700`, `mtd_erase` `0x8028e2e4`, `mtd_block_isbad` `0x8028eda8`, `mtd_block_markbad` `0x8028edfc`.
- Because the SFC read/write paths ignore `mtd_oob_ops.mode`, `nanddump -n` / `nandwrite -n` likely cannot bypass the chip's internal ECC (unverified on hardware). `nandwrite`/`ubiformat`/`flash_erase` are dangerous on live rootfs/data/U-Boot partitions: all six MTD partitions are writable from Linux (`mask_flags=0`), and `/dev/mtd0` contains the kernel's flash/partition table at `0x3c00`/`0x3ee0` in addition to SPL/U-Boot.

## 5. Open questions and confidence limits

1. **mtd0 table provenance / +0x2c flag**: The `"dnan"` table at mtd0 `0x3c00` is present in both the unit (Dec 2020) and Saber 2022 (Sep 2022) mtd0 dumps; which build step writes it, and what partition `+0x2c=1` on rootfs/data and the per-partition `+0x10..+0x1f` metadata mean, are not established here (likely consumed by U-Boot/recoveryd; kernel ignores them). Do not overwrite mtd0 `0x3c00..0x3fff` without preserving these tables.
2. **Uncorrectable ECC path**: Code inspection shows the driver stores `0xb3` and `mtd_read` returns `-EUCLEAN`; UBI then logs "fixable bit-flip". The exact end-to-end behavior on a real ECC failure (does UBIFS catch it via node CRC; can raw volume reads return corrupt data?) is inferred, not tested. Also the chip's true ECC strength vs `mtd->ecc_strength=2` is not documented in the image.
3. **block_bad_check**: The exact marker rule `(u16 == 0x00ff) || (u16 & 2)` and the uninitialized `mtd_oob_ops` fields at `0x802a4dc4` look like a vendor bug/quirk; boot works because the init stack is zero and OOB bytes happen to be `0xFF/0xFF`, but runtime behavior after stack reuse is unverified.
4. **2 PEBs of UBI overhead**: 488/360 user PEBs + 2 layout + 20 bad reserve leaves 2 PEBs per device unexplained by the boot log; exact UBI 3.10 accounting (or reserved-PEB rounding) was not traced.
5. **Runtime state**: Unit dmesg/`/proc/mtd`/`/proc/cmdline` were not available to this static role; boot log is from a different Saber 2022 unit with a Jan 13 2023 kernel, while our ELF is the Feb 7 2023 2.2 kernel. Partition/U-Boot strings and both mtd0 dumps match the known layout, and the unit mtd4/mtd5 headers match the stock UBI format.
6. **`sfc_write_protect`**: It is a software flag checked in `jz_sfcnand_write`; whether the hardware WP pin or erase path is also protected by it was not established (erase disassembly showed no check of the same global).

Privacy: mtd5 contains personal Wi-Fi/media data; only UBI/UBIFS headers and metadata were read for this report, and no contents from mtd5 are reproduced.
