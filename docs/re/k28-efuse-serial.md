# k28: eFuse, serial number and MAC provisioning

Role: `k28-efuse-serial`. Date: 2027-01-01. Static analysis only; the device was
not touched, nothing was executed. Inputs were the reconstructed kernel ELF
`vmlinux.elf` (not stripped), the fw 2.2 rootfs mirror, and the stock dumps
`mtd0-uboot.bin`, `mtd1-logo.bin` (read-only). Actual serial/MAC values from
the dumps and boot log are intentionally not reproduced here.

Confidence: **observed** = read in disassembly/data/strings; **inferred** =
deduced from code or datasheet; **unknown** = not resolved statically.

## 1. Bottom line

- X1000 eFuse is a 1 Kbit OTP block at physical `0x13540000` (uncached alias
  `0xb3540000`). Segments: chip ID (128b), random number (128b), customer ID
  (240b), protect bits (16b), root key / chip key / user key / NKU (4×128b).
  Only the first four are accessible through the normal EFUSE controller; the
  key segments are SC-ROM-only (observed in X1000_PM ch. 18, matching driver).
- The Linux driver `jz-efuse-v13` (`/dev/jz-efuse-v13`, misc minor dynamic
  0xff) is **read-only in practice**. It creates `/proc/jz/efuse/{efuse_chip_id,
  efuse_user_id,efuse_serial_nb}`. Its ioctl exposes segment reads; the one
  write-looking command (`0x40044504`) always fails and prints "Write user id
  failed" (**observed**).
- `/proc/jz/efuse/efuse_serial_nb` is **not** the user-visible "Serial number".
  It returns `(eFuse chip-ID word0 ^ 0x48694279)` as 8 uppercase hex digits.
  `0x48694279` is `"HiBy"` in big-endian byte order. This value feeds the
  About screen's "Machine Code" computation, not the NAND serial.
- The real serial number and Bluetooth MAC are stored in the tail of the
  **logo MTD partition** (`mtd1`), at NAND offsets **`0x2a0000`** (serial) and
  **`0x2c0000`** (BT MAC). U-Boot reads them with `nand read.jffs2` and writes
  them into the kernel command line as `sn_no=` and `bt_mac=` (**observed** in
  U-Boot disassembly; factory blocks are present in `mtd1-logo.bin`).
- Stock U-Boot **never patches `wifi_mac=`**; the command line keeps the
  literal placeholder `wifi_mac=xxxxxxxxxxxx` (confirmed in the Saber 2022 boot
  log). The kernel nevertheless registers a `wifi_mac=` `__setup` handler and
  `sa_config` can expose it if present, but the handler detects the placeholder
  and returns `-EINVAL`.
- Kernel `sa_config` (`/dev/sa-config`) is the userspace access point for
  `sn_no`, `bt_mac`, `wifi_mac`. Userspace `/usr/bin/sa_config` has a
  notable quirk: `sa_config wifi_addr` reads `bt_addr` first and then calls the
  real wifi ioctl into the same buffer, so when `wifi_mac` is the stock
  placeholder it prints the BT MAC/default instead. This explains why the
  About screen can still show something under Wi-Fi MAC while the cmdline is
  still `xxxxxxxxxxxx` (**observed code; device display not exercised**).

## 2. X1000 EFUSE block

Source: `third_party/hw/datasheets/X1000_PM.pdf` chapter 18 (pages 386–392),
cross-checked against the driver's segment table and constants.

| Item | Value | Evidence |
|---|---|---|
| EFUSE base phys | `0x13540000` | X1000_PM 18.2.1; kernel driver stores `0xb3540000` = KSEG1 alias (`jz_efuse_probe`, `0x80278774`) |
| EFUCTRL | `base+0x00` | X1000_PM; driver writes at `jz_efuse_read` `0x80278b70` |
| EFUCFG | `base+0x04` | X1000_PM; driver writes packed timing at `0x802789bc` |
| EFUSTATE | `base+0x08` | X1000_PM; driver polls bit0 RD_DONE at `0x80278b90` and clears at `0x80278c34` |
| EFUDATA0..7 | `base+0x0c..0x28` | X1000_PM; driver reads `base+0x0c+4*i` at `0x80278be4` |
| CHIP ID (seg1) | mapped `0x200–0x20f`, 128b | X1000_PM 18.2.2.4; kernel table word0 `0x200` |
| Random number (seg2) | `0x210–0x21f`, 128b | same; kernel table word1 `0x210` |
| CUSTOMER ID (seg3) | `0x220–0x23d`, 240b | same; kernel table word2 `0x220` |
| PRT / protect bits (seg4) | `0x23e–0x23f`, 16b | same; kernel table word3 `0x23e` |
| Root key (seg5) | `0x240–0x24f`, 128b | X1000_PM: SC-ROM only |
| Chip key (seg6) | `0x250–0x25f`, 128b | SC-ROM only |
| User key (seg7) | `0x260–0x26f`, 128b | SC-ROM only |
| NKU (seg8) | `0x270–0x27f`, 128b | SC-ROM only |

EFUCTRL fields from X1000_PM: bits 27:21 address (aligned byte, relative to
`0x200`), bits 20:16 length-1 (1..32 bytes), bit15 PG_EN, bit1 WR_EN, bit0
RD_EN. EFUSTATE: bit0 RD_DONE, bit1 WR_DONE, bit8 SECBOOT_EN, bit11 DIS_JTAG,
bit12 SECBOOT_PRT, bit14 CHIPID_PRT, bit15 CUSTID_PRT, bit21 EXKEY_EN,
bit22 NKU_PRT, bit23 UK_PRT.

**Protect/secure-boot note:** the 16-bit PRT segment and EFUSTATE carry
SECBOOT_EN, DIS_JTAG and write-protect bits. No kernel driver or U-Boot code
in these images reads EFUSTATE bit8/11 or the PRT segment for a policy
decision; U-Boot only uses RD_DONE (bit0). Key segments 5–8 are not accessible
via EFUCTRL at all (datasheet), so neither kernel `jz-efuse` nor U-Boot can
read the root/chip/user keys. Actual fuse values (including SECBOOT_EN) remain
**unknown** statically.

## 3. Linux efuse driver: `jz-efuse-v13`

### 3.1 Device registration and addresses

Kernel symbols (ELF vaddr):

| Symbol | Address | Role |
|---|---|---|
| `jz_efuse_init` | `0x806fb9cc` | initcall: `platform_driver_register(0x806bb704)` |
| `jz_efuse_probe` | `0x8027863c` | probe, setup, proc/misc registration |
| `jz_efuse_remove` | `0x80278520` | teardown |
| `jz_efuse_read` | `0x80278a08` | segment read primitive |
| `efuse_ioctl` | `0x80278e84` | `/dev/jz-efuse-v13` ioctl |
| `efuse_open` / `efuse_release` | `0x80278510` / `0x80278518` | trivial success (return 0) |
| `efuse_read_user_id_proc` | `0x80278c68` | `/proc/jz/efuse/efuse_user_id` |
| `efuse_read_chip_id_proc` | `0x80278d2c` | `/proc/jz/efuse/efuse_chip_id` |
| `efuse_read_serial_nb_proc` | `0x80278df0` | `/proc/jz/efuse/efuse_serial_nb` |
| proc open handlers | `0x80278594`, `0x802785cc`, `0x80278604` | `single_open` with the above |

- Platform device in the board table `0x8071ef10` entry 18: device
  `0x80699d78`, name `"jz-efuse-v13"` (`0x80614e08`), id 0, platform_data
  `0x8069654c` size 4. The stored platform_data word is `0x12`; probe only
  checks the pointer is non-NULL and saves it at driver struct offset 0.
- Driver struct offsets seen in `jz_efuse_probe`: `+0x2c` = segment-address
  table pointer `0x806bb6e0` (`{0x200,0x210,0x220,0x23e,0x220,0x230,0x234,
  0x238,0x23c}`); `+0x34` spinlock; `+0x44` mapped register base
  `0xb3540000`; `+0x48` timeout/state; `+0x08` miscdevice (minor `0xff`,
  name `"jz-efuse-v13"`, fops `0x806bb758`).
- Clocks: `clk_get(NULL,"h2clk")` and `clk_get(NULL,"efuse")`
  (`0x80614ab4`); both must succeed. Boot log shows `rate = 200000000, ns = 5`
  and `rd_adj = 0 | rd_strobe = 1 | wr_adj = 0 | wr_strobe = 0`.
  `clk_get_rate` computes the delay and probe writes EFUCFG at `base+4`.
- `/proc/jz/efuse` is created with `jz_proc_mkdir("efuse")`; the three files
  are created via `proc_create_data(..., mode=0x124 = 0444, parent, ops, 0)`
  so they are read-only.
- `jz_efuse_read` writes EFUCTRL at `base+0`, polls `EFUSTATE & 1` until set,
  copies 32-bit words from `EFUDATA0..`, clears `EFUSTATE` to 0, and releases
  the spinlock. Control word layout in code:
  `(addr_offset << 21) | ((len_minus_1) << 16) | 1` (RD_EN).

### 3.2 Segment read primitive and proc files

`jz_efuse_read(seg, len, buf)` (`a0`, `a1`, `a2`):

| seg | expected `len` | actual read / behavior | source table address |
|---|---|---|---|
| 0 | 16 bytes | 128-bit CHIP ID; 4 words copied; error "read segment 0 data must length %d = 128 bit" if not | `0x200` |
| 1 | 16 bytes | 128-bit random number; same 16-byte check | `0x210` |
| 2 | 32 bytes | CUSTOMER ID; hardware length field forced to `0x1d` (30 bytes); last word's high 16 bits masked to 0 | `0x220` |
| 3 | <= 4 bytes | PRT segment; hardware length field 1 (2 bytes); first word masked to 16 bits | `0x23e` |

Unsupported id prints "segment id set err!" and returns -1. For id2, if
`len-1 > 31` it warns "strongly recommend operate each segment separately"
and truncates to 9 words; normal callers pass 32.

Proc outputs:

- `efuse_chip_id` (open `0x802785cc`): `seq_printf("--------> chip id: ")`
  then four `%08x` words from segment 0, then newline.
- `efuse_user_id` (open `0x80278594`): `"--------> user id: "` then eight
  `%08x` words from segment 2 (word 7 has bytes 28–29 of CUSTOMER ID in its low
  16 bits, upper 16 bits zeroed), then newline. **Inferred:** the low 16 bits
  of this last word are the same 16-bit value U-Boot reads at eFuse address
  `0x23c` (see §4.3); on a 64 MB unit this should read `0x0000ff01` or
  `0x0000ff09`.
- `efuse_serial_nb` (open `0x80278604`): reads segment 0 (16 bytes, into a
  stack buffer) and prints **only** `((uint32_t)segment0_word0 ^ 0x48694279)`
  as `%08X` followed by newline. `0x48694279` is ASCII `HiBy` big-endian. It
  does not print the NAND `sn_no` serial. Observed from
  `efuse_read_serial_nb_proc` at `0x80278df0`–`0x80278e80`.

### 3.3 `/dev/jz-efuse-v13` ioctl

`efuse_ioctl` (`0x80278e84`) copies a 40-byte (`0x28`) structure from the user
pointer and dispatches on `cmd`:

```
struct efuse_req {            // observed layout in stack at sp+0x10
    uint32_t seg;             // +0x00  segment id (0..3)
    uint32_t len;             // +0x04  byte length
    uint8_t  data[32];        // +0x08  data payload (sp+0x18)
};
```

Commands observed:

- `0x40044505` (and `0x40044502`, `0x40044503`): call
  `jz_efuse_read(seg, len, data)`, then copy the whole 40-byte struct back to
  the user buffer; returns the read result. This is the only useful path and
  is a read-only segment read (works for seg 0,1,2,3 with the length
  constraints above).
- `0x40044504`: write-looking `WRITE USER ID` request, but implemented as a
  stub: requires `seg == 2` and `len >= 17` to reach the error message
  (`"Write user id failed"`, string `0x80640ae0`); otherwise returns -1
  silently. It never programs anything. No eFuse programming register writes
  exist in this driver.
- Any other command: `printk("no support other cmd\n")` and return -1.

There is no `/proc` file for segment 3 (PRT/secure-boot bits), and no write
path to segments 5–8 (not accessible via EFUCTRL anyway). Rootfs binaries
found in the 2.2 mirror do not open `/dev/jz-efuse-v13`; the only efuse
consumer found is `hiby_player` reading `/proc/jz/efuse/efuse_serial_nb`.

## 4. U-Boot: factory serial/MAC into `bootargs`

Raw image: `dumps/2027-01-01-stock/mtd0-uboot.bin` (512 KiB). Layout observed:
SPL code/strings at `0x0–0x2fff`, `0xFF` padding `0x3000–0x3bff`, U-Boot
proper data/code from `0x3c00`, strings around `0x44000–0x53fff`, end of image
around `0x565xx`, rest `0xFF`.

**Address mapping used below:** for the U-Boot proper image, runtime address =
`mtd0 file offset + 0x800fa000`. This was verified from PIC `gp`/`t9` and GOT
targets: e.g., GOT cell at file `0x540d0` contains `0x80100880`, which is the
`efuse_read` function at file `0x6880`; branch targets and `printf` strings
match consistently. (Addresses in parentheses are derived runtime addresses.)

### 4.1 Bootargs template and patch function

Strings in U-Boot proper:

| File offset | String / use |
|---|---|
| `0x463ec` | default env string `bootargs=console=ttyS2,... mem=32M@0x0 ... sn_no=@@@... bt_mac=xxxxxxxxxxxx wifi_mac=xxxxxxxxxxxx rw` |
| `0x50b40` | board copy of the same bootargs value (no `bootargs=` prefix), used by the patch function |
| `0x50b08` | `"nand read.jffs2 0x%x 0x%x 0x%x"` command format |
| `0x50b28` | `"do sfcnand read error!"` |
| `0x50c24` | `"sn_no"` |
| `0x50c2c` | `"bt_mac"` |
| `0x50c34` | `"Board: R3 (Ingenic XBurst X1000 SoC)"` |
| `0x47410` | `"bootargs"` (env var name) |
| `0x4741c` | `"32M@0x0"` |
| `0x47424` | `"ddr 64m kernel args en\n"` |
| `0x47598` | `"console=ttyS2,115200n8 mem=32M@0x0 ip=off"` |
| `0x475e0` / `0x475e8` | `"bootcmd"` / recovery bootcmd |
| `0x47624` | `"Mod: Normal boot mode.\n"` |

Key U-Boot functions (file offsets, runtime in parentheses):

| File offset | Runtime | Identification/evidence |
|---|---|---|
| `0x447f4` | `0x8013e7f4` | **factory-data patch function** (see below) |
| `0x40260` | `0x8013a260` | `strlen` (loop until NUL) |
| `0x40474` | `0x8013a474` | `strstr`-like search (takes haystack, needle; uses strlen) |
| `0x41630` | `0x8013b630` | `sprintf`/format builder (str format, varargs; builds the nand read command) |
| `0x17c60` | `0x80111c60` | command runner (`run_command`-like; called with command string and 0) |
| `0x6ab0` | `0x80100ab0` | `memset` |
| `0x6c30` | `0x80100c30` | `memcpy` |
| `0x10240` | `0x8010a240` | `setenv` wrapper (builds `"setenv"` argv and calls `do_setenv`-style routine at `0x80109fc4`; string `"setenv"` at file `0x49c4c`) |
| `0x13118` | `0x8010d118` | `printf` (varargs save/format) |
| `0x108b4` | `0x8010a8b4` | `getenv`-like lookup (given `"bootargs"` returns value) |

`0x8013e7f4` behavior (observed instructions):

1. Zeroes a 32-byte stack buffer (`sp+0xa0`) and a 12-byte buffer (`sp+0xc0`).
2. Builds command `"nand read.jffs2 0x<buf> 0x2a0000 0x20"`; the
   format string at file `0x50b08` has three `%x`: first is the stack buffer
   address, second `lui a3,0x2a` = `0x2a0000`, third `0x20`; calls
   `0x8013b630` then `0x80111c60` (`run_command`) to read **32 bytes from NAND
   offset 0x2a0000**. On command error it prints string at `0x50b28`.
3. Finds `"sn_no"` in the template copy at `0x50b40` using `strstr`
   (`0x8013a474`), computes `strlen(sp+0xa0)`, selects
   `n = min(strlen, 0x20)`, and copies `n` bytes to `sn_no` + 6
   (`0x8013e8f0`–`0x8013e8f8`). Then calls `setenv("bootargs", patched)`
   (`0x8013e904`–`0x8013e910`).
4. Zeroes the 12-byte buffer at `sp+0xc0`; repeats the command build/run with
   offset `0x2c0000`, size `0xc` (12 bytes), reads **12 bytes from NAND
   offset 0x2c0000** (`0x8013e930`–`0x8013e94c`).
5. Finds `"bt_mac"` in the same template (`0x8013e980`–`0x8013e990`) and
   copies exactly 12 bytes to `bt_mac` + 7 (`0x8013e99c`–`0x8013e9ac`), then
   `setenv("bootargs", patched)` again (`0x8013e9b4`–`0x8013e9c8`).
6. There is **no** lookup/copy for `wifi_mac` anywhere in this function (or
   elsewhere in U-Boot strings/code); the template keeps its `xxxxxxxxxxxx`
   placeholder.

The same function also logs/does `0x80101eb8`-style boot mode selection
(`0x80101eb8`, file `0x7eb8`): mode 2 (recovery) sets `bootargs` to the short
recovery string at file `0x47598`, prints `"Mod: Recovery boot mode."`, and
sets `bootcmd` to the recovery command at `0x475e8`; normal mode prints
`"Mod: Normal boot mode."` and sets `bootcmd` to the normal command at
`0x47640` via tail-call `setenv` at `0x80101f5c`. It does not overwrite the
full bootargs template in normal mode, so the patched full template is what
reaches the kernel.

### 4.2 Factory storage observed in `mtd1-logo.bin`

`mtd1` covers NAND `0x80000–0x300000` (2.5 MiB). Mapping NAND offsets:

| NAND offset | mtd1 file offset | Observed content (structure only; values omitted) |
|---|---|---|
| `0x2a0000` | `0x220000` | 11 printable ASCII bytes (`sn` serial value) followed by `0xff` padding; only non-`0xff` run in mtd1 after the boot logo |
| `0x2c0000` | `0x240000` | 24 printable ASCII hex characters: two identical 12-character hex blocks (`bt_mac` slot + second slot); rest `0xff` |

Both blocks are 128 KiB erase-block aligned (`0x2a0000`, `0x2c0000`). U-Boot
reads 32 bytes at `0x2a0000` (`min(strlen,32)` behavior) and 12 bytes at
`0x2c0000` (unconditional 12-byte copy). The second 12-character block at
`0x2c000c` is not used by this U-Boot build; its purpose (probably
`wifi_mac` factory slot) is **inferred**. Note the mtd1 serial area in the
provided dump has an 11-byte visible serial followed by `0xff`, whereas the
Saber 2022 boot log showed a 32-character `sn_no` token; this suggests
different factory padding/lengths across units, or U-Boot's `strlen`/copy
behavior exposing padding when the buffer has no NUL. Treat exact token length
on the user's unit as unverified (`unknown` until `/proc/cmdline` is read
without publishing it).

### 4.3 U-Boot eFuse read and 64 MB bootargs fix-up

There is a separate U-Boot eFuse reader at file `0x6880` (runtime
`0x80100880`), called from `0x68c0` and `0x73a4`:

- It uses EFUSE base `0xb3540000`; clears EFUSTATE (`base+8`), writes
  EFUCTRL value **`0x07810001`** at `base+0`, polls `EFUSTATE & 1`, reads
  `EFUDATA0` (`base+0xc`) and returns `value & 0xffff`. Decoding EFUCTRL:
  address field bits 27:21 = `0x3c`, so mapped address = `0x200 + 0x3c =
  0x23c`; length field bits 20:16 = `1`, i.e. **2 bytes at EFUSE `0x23c–0x23d`
  (last 2 bytes of CUSTOMER ID)**; bit0 RD_EN = 1. It clears EFUSTATE again.
- Caller at file `0x68c0` (runtime `0x801008c0`) switches on the returned
  value (`0xff00`..`0xff0a`) and writes configuration words into a struct
  pointed to by `$k0`; the exact board-config fields were not fully decoded.
- Caller at file `0x7380` (runtime `0x80101380`) checks the returned value:
  - if value is **`0xff01` or `0xff09`**: calls `getenv("bootargs")`
    (file `0x108b4`), searches for `"32M@0x0"` (`strstr` helper
    `0x8013a474`), overwrites first two bytes with `'6','4'` (turning it into
    `"64M@0x0"`), calls `setenv("bootargs", value)`, and prints
    `"ddr 64m kernel args en\n"` (`0x80101418`–`0x80101430`).
  - otherwise returns without changing bootargs.

Engine boot-log evidence (Saber 2022): after `"Mod: Normal boot mode."` the log
contains `"ddr 64m kernel args en"` and the kernel command line shows
`mem=64M@0x0`, confirming the path. The unit's own `mtd0` has the same code
and offsets. The 64 MB decision is therefore driven by the 16-bit customer-ID
tail value `0xff01`/`0xff09` (**inferred that 32 MB boards carry another
value**; not seen in dumps).

### 4.4 Boot log confirmation of cmdline fields

From `third_party/hw/rockbox/boot_log.txt` (values redacted):

- final `Kernel command line` has `sn_no=<32 chars> bt_mac=<12 chars>
  wifi_mac=xxxxxxxxxxxx`.
- pattern check: `wifi_mac` token is exactly 12 `x` characters (unchanged
  placeholder); `bt_mac` is 12 hex chars; `sn_no` is 32 printable chars on the
  Saber unit.
- `mtd0` itself contains no owner serial/MAC; it only contains the template
  placeholders. Factory values live in `mtd1`, read dynamically by U-Boot.

## 5. Kernel command-line handling and exposure

### 5.1 `__setup` handlers

The kernel's `__setup` table around `0x807294f8`–`0x80729518` contains:

| cmdline key | table entry | handler | BSS pointer slot |
|---|---|---|---|
| `wifi_mac=` | `0x807294f8` (string), `0x807294fc` (fn) | `get_wifi_mac_addr_from_cmdline` `0x806fba0c` | `0x80779bdc` |
| `bt_mac=` | `0x80729504`, `0x80729508` | `get_bt_mac_addr_from_cmdline` `0x806fb9fc` | `0x80779bd8` |
| `sn_no=` | `0x80729510`, `0x80729514` | `get_sn_no_addr_from_cmdline` `0x806fb9ec` | `0x80779bd0` |

All three handlers are tiny (`0x806fb9ec` etc.): they store the `a0` argument
(pointer into the kernel command-line buffer) into the BSS global and return 1.
They perform no length check, no copy and no validation. The strings are the
ones at `0x8072914f`, `0x80729159`, `0x80729161` (verified by matching
`__setup` table entries at `0x807294f8` etc.).

### 5.2 `sa_config` misc driver (`/dev/sa-config`)

Kernel symbols:

| Symbol | Address | Notes |
|---|---|---|
| `sa_config_init` | `0x806fba1c` | initcall, registers platform driver |
| `sa_config_probe` | `0x802790bc` | allocates state, registers misc device |
| `sa_config_remove` | `0x80278fe8` | |
| `sa_config_ioctl` | `0x802792e8` | central ioctl dispatcher |
| `sa_config_open` / `sa_config_release` | `0x80279070` / `0x80279024` | refcount under mutex |
| `misc` name string | `0x80613340` `"sa-config"` | minor `0xff` (dynamic) |
| fops | `0x806bb844` | |

Exact ioctl command values are `0xffff0010`, `0xffff0020`, `0xffff0030` (the
userspace `sa_config` binary issues exactly these via `ioctl`; kernel
dispatcher compares `lui 0xffff; addiu/ori 0x10/0x20/0x30`). Userspace strings:
`/dev/sa-config` at file `0x40160c`, command names `sn`/`bt_addr`/`wifi_addr`
at `0x4015cc`/`0x4015d0`/`0x4015d9`.

Behavior:

- **`0xffff0010` (`sn`) — handler `0x802793d8`**: loads the `sn_no` cmdline
  global (`0x80779bd0`). If NULL, returns error path. Otherwise `strlen` and
  `copy_to_user` of `strlen+1` bytes into the user buffer; returns 0/error.
  The user is expected to supply a buffer of at least the string length+1.
- **`0xffff0020` (`bt_addr`) — handler `0x80279414`**:
  - loads global `0x80779bd8`; if non-NULL compares 12 bytes against
    `"xxxxxxxxxxxx"` at `0x80640bb4`.
  - if non-NULL and not placeholder: builds an 18-byte colon-separated string
    (`"xx:xx:xx:xx:xx:xx\0"`) from the 12 hex characters and copies 0x12 bytes
    to the user buffer.
  - if NULL/placeholder: fallback path at `0x80279428`: reads a 32-bit word at
    `0x8069e240` (initial value `0xffff8ad0`, consistent with Linux
    `INITIAL_JIFFIES`; `jiffies` inferred), masks `0x00ffffff`, formats `%08x`,
    takes its last 6 hex characters and prefixes `"425430"` from
    `0x806bb8b0` → 12-hex default MAC `42:54:30:xx:xx:xx`, then colon-formats
    and copies 0x12 bytes.
- **`0xffff0030` (`wifi_addr`) — handler `0x802794c4`**:
  - loads global `0x80779bdc`; if NULL, or if the first 12 bytes equal
    `"xxxxxxxxxxxx"` (`memcmp` at `0x802794d8`), branches to `0x8027a0c4`
    and returns **`-EINVAL` (-14)**.
  - otherwise formats the 12 hex characters as a colon-separated 18-byte
    string and copies 0x12 bytes to the user buffer.
- Other branches in the same dispatcher service other `sa_config` fields
  (version/bcmpatch/bt_csr_name etc.; strings `bcmpatch`, `bcmpatch_path`,
  `bt_csr_name` in rootfs `sa_config`), not needed for MAC/serial.

### 5.3 Userspace `/usr/bin/sa_config`

Small dynamically linked MIPS binary (`.text` `0x400650–0x401560`, `.rodata`
`0x4015a0`):

- main at `0x400c64`. Argument dispatch compares argv[1] against
  `bt_addr` (`0x40169c`), `wifi_addr` (`0x4016b8`), `sn` (`0x4016c4`),
  `bcmpatch`, `bcmpatch_path`, `bt_csr_name`.
- ioctl wrappers:
  - `0x400868`: open `/dev/sa-config`, ioctl `0xffff0010` (`sn`).
  - `0x4008f4`: ioctl `0xffff0020` (`bt`).
  - `0x400980`: ioctl `0xffff0030` (`wifi`).
- `bt_addr` branch: calls `0x4008f4` into buffer, validates 17-char
  colon-formatted MAC, falls back to literal `"00:02:5B:00:A5:A5"` at
  `0x4016a4` if invalid, prints it.
- `wifi_addr` branch: code calls `0x4008f4` (bt ioctl) first into
  `fp+0x30`, validates and may fill the default MAC, then calls `0x400980`
  (wifi ioctl) **into the same buffer**, and prints it. Because stock U-Boot
  leaves `wifi_mac=xxxxxxxxxxxx`, the wifi ioctl fails with `-EINVAL` and
  leaves the buffer untouched, so `sa_config wifi_addr` prints the BT MAC (or
  `00:02:5B:00:A5:A5`). This is an observed code-path quirk; it was not run on
  the device.
- `sn` branch: calls `0x400868` and prints the returned string.

Consumers in rootfs:

- `/usr/bin/bt_init` and `/usr/bin/bt_resume`: `bt_addr=\`sa_config bt_addr\``
  then pass `--bd_addr $bt_addr` to `brcm_patchram_plus` for the BCM4345C5
  HCD. So the active BT MAC path is NAND `0x2c0000` → U-Boot `bt_mac=` →
  kernel `sa_config` → `sa_config bt_addr` → `brcm_patchram_plus`.
- `/usr/bin/hciattach` (alternative/Unused?) contains fallback strings for
  `/data/btmac.txt` and `/data/misc/bluetoothd/bt_mac/btmac.txt`, plus a
  random-address fallback; the stock `bt_init` does not invoke it.
- `sbin/wifi_on.sh` uses `sa_config bcmpatch_path` only; no explicit
  `sa_config wifi_addr` call in init scripts. About screen / UI may query it
  through `sa_config` or other paths.

### 5.4 `hiby_player` and About screen fields

Relevant strings/addresses in `usr/bin/hiby_player` (vaddr; ph2 maps file
offset 0 to `0x400000`):

| vaddr / file offset | String |
|---|---|
| `0x9b7410` / file `0x5b7410` | `/proc/jz/efuse/efuse_serial_nb` |
| `0x936120` / `0x536120` | `/dev/sa-config` |
| `0x9320f4` / `0x5320f4` | `R3PRO` |
| `0x9371ac` / `0x5371ac` | `%x` |
| `0x959e20` / `0x559e20` | `machine_nb = %s` |
| `0x959dd0` / `0x559dd0` | `about_dev_tv_serial_number` |
| `0x959e08` / `0x559e08` | `about_dev_tv_machine` |
| `0x959e90` / `0x559e90` | `about_dev_tv_wifi_mac_val` |
| `0x959eac` / `0x559eac` | `about_dev_tv_wifi_mac` |

Observed code paths:

- `0x46c5e0`: open `/dev/sa-config`, ioctl `0xffff0010` (`sn`), close; used
  by `0x4fe9c4` and `0x500084`.
- `0x46c660`: ioctl `0xffff0020` (`bt_addr`); used by `0x4fecc4` (About view
  area) and other callers.
- `0x46da60`: ioctl `0xffff00f0` (one of the other `sa_config` commands).
- `/proc/jz/efuse/efuse_serial_nb` is read by function at `0x6fd040`
  (called only from wrapper `0x46d9a0` at `0x46d9a8`). `0x6fd040` calls
  helper `0x6fc900` with path `/proc/jz/efuse/efuse_serial_nb`, buffer
  `sp+0x3c`, max `9`, then builds a string from input string (often
  `"R3PRO"`) plus the 8-hex efuse value.
- In the About update path around `0x4fe8f8`–`0x4fea90`:
  - `0x4fe994` calls `0x46d9a0("R3PRO", sp+0x158, 0x40, 1)` → string
    `"R3PRO"` + efuse serial hex.
  - `0x4fe9ac` logs `machine_nb = %s` with that string.
  - `0x4fe9c4` calls `0x46c5e0(sp+0x118)` → `sn_no` from cmdline through
    `sa_config`.
  - `0x4fe9f0`–`0x4fea6c` loops over both strings starting at index 2,
    converts each char via helper `0x427240` (looks like a per-char transform),
    xors the two results, formats with `"%x"` into `sp+0x198`, concatenates
    into a machine-code string, and later updates the About widget.
  - Therefore **Machine Code** depends on both the eFuse-derived
    `efuse_serial_nb` value and the NAND/cmdline `sn_no`; the exact transform
    at `0x427240`/`0x45a9e0` was not fully reversed (`inferred`).
- The "Serial number" text string (`about_dev.ini`, `<serial_number>Serial
  number：</serial_number>`) and `<machine_code>Machine Code：</machine_code>`
  exist in `usr/resource/str/*/about_dev.ini`; the About view JSON has
  `about_dev_tv_serial_number`, `about_dev_tv_machine`,
  `about_dev_tv_wifi_mac`/`_val`. The serial-number widget is populated via
  the About binding/update code; exact widget-to-string binding for
  serial_number vs `sn_no` was not traced line-by-line (`inferred`:
  serial_number = `sa_config sn`, machine = derived string).
- For Wi-Fi MAC display, no direct `sa_config wifi_addr` call was found in
  the About path strings/refs; the view has both `about_dev_tv_wifi_mac` and
  `_val` strings, but no direct `lui/addiu` xref for `_val` in this scan
  (`unknown`). It may be filled dynamically by the view layout or via
  `sys_server`/`wpa_supplicant`; not resolved.

## 6. Factory provisioning, alternate artifacts, key area

- **Factory storage**: serial at NAND `0x2a0000` and BT MAC at `0x2c0000`
  (inside logo MTD). In the supplied `mtd1-logo.bin` these are the only
  non-`0xff` runs after the logo; the second 12-byte block at `0x2c000c` is
  identical to the first on this unit. U-Boot only consumes the first 12 bytes
  for `bt_mac`; no U-Boot/kernel code reads `0x2c000c` directly (`unknown`
  purpose, likely factory WiFi MAC slot).
- **`usr/bin/shacker2`**: contains strings for MTD partitions named `sn`,
  `bt_mac`, `wifi_mac` and backup names `sn_buf`, `bt_mac_buf`,
  `wifi_mac_buf`, plus `Failed to get mtd info by name: %s`. Its names do not
  match the kernel/U-Boot six-partition table (`uboot,logo,kernel,recovery,
  rootfs,data`), and no factory MTD table with those names was found in the
  kernel cmdline/U-Boot. Likely a generic/vendor factory flasher or leftovers
  from another layout (`inferred`); no init script invokes it.
- **Rootfs factory files**: `firmware/wifimac.txt` (a fixed colon MAC string),
  `data/btmac.txt` (placeholder-looking MAC string), and
  `firmware/nvram_ap6256.txt` with a `macaddr=` line (Broadcom NVRAM). Kernel
  `bcmdhd` strings include default `nvram_path` `/firmware/nvram_ap6256.txt`
  (`0x63cc38`) and parameter `bcmdhd.nvram_path`; `wifi_on.sh` only overrides
  nvram/firmware path via `sa_config bcmpatch_path` when patch files exist.
  No code reference to `/firmware/wifimac.txt` was found in the rootfs
  binaries/scripts or kernel strings (`observed` absence; it may be
  factory/test-only or stale). The actual WiFi MAC is therefore likely
  supplied by the BCM43456 firmware/NVRAM/OTP, not the Linux cmdline
  `wifi_mac=` (`inferred`; exact per-unit value not read).
- **Kernel Wi-Fi MAC hooks**: `wifi_platform_get_mac_addr` (`0x802d5940`)
  dispatches through a board platform-data callback if present, but has no
  direct callers in this build; `bcm_wlan_get_mac_address` (`0x8030861c`) is a
  stub returning 0; `bcm_wlan_set_plat_data` etc. exist. No code path in the
  kernel connects `wifi_mac=` to `wlan0` address found statically.
- **Key segments / secure boot**: driver and U-Boot never touch eFuse
  segments 5–8 (`0x240–0x27f`) or the SC-ROM security-key flow. PRT segment
  `0x23e–0x23f` is only readable if someone calls the misc ioctl with
  `seg=3` (no proc file, no userspace caller found). The Saber 2022 `mtd0`
  bytes `0x200–0x7ff` are zero (from `verify-b.md`), but that is NAND, not
  eFuse; real `SECBOOT_EN`/`DIS_JTAG` fuse state remains **unknown** without
  reading EFUSTATE/eFuse on hardware (forbidden here).

## 7. Quick address/symbol index

Kernel ELF vaddr:

- efuse: `jz_efuse_init 0x806fb9cc`, `jz_efuse_probe 0x8027863c`,
  `jz_efuse_read 0x80278a08`, `efuse_ioctl 0x80278e84`,
  `efuse_read_*_proc 0x80278c68/0x80278d2c/0x80278df0`,
  `efuse_serial_nb` path `/proc/jz/efuse/efuse_serial_nb`,
  driver table `0x806bb6e0`, base `0xb3540000`, platform data `0x8069654c`.
- cmdline/__setup: handlers `0x806fb9ec` (sn), `0x806fb9fc` (bt),
  `0x806fba0c` (wifi); table `0x807294f8`; BSS globals
  `0x80779bd0/0x80779bd8/0x80779bdc`.
- sa_config: probe `0x802790bc`, ioctl `0x802792e8`, misc name `0x80613340`,
  fops `0x806bb844`, fallback `jiffies` candidate `0x8069e240`.
- About/player: `0x46c5e0` (`sn`), `0x46c660` (`bt`), `0x46da60` (cmd
  `0xffff00f0`), `0x6fd040`/`0x6fc900` (efuse serial read),
  `0x4fe8f8`–`0x4fea90` (About/machine update).

U-Boot `mtd0-uboot.bin` (runtime = file offset + `0x800fa000`):

- efuse read `0x6880` (`0x80100880`), config switch `0x68c0`, 64M fix-up
  `0x7380`, boot-mode bootargs/bootcmd `0x7eb8`.
- factory patch `0x447f4` (`0x8013e7f4`), template `0x50b40`
  (`"sn_no" 0x50c24`, `"bt_mac" 0x50c2c`), NAND offsets `0x2a0000` / `0x2c0000`.
- helpers `0x40260` strlen, `0x40474` strstr, `0x41630` format, `0x17c60`
  run_command, `0x10240` setenv, `0x108b4` getenv-like, `0x13118` printf.

## 8. Open questions / inferred-only items

1. Actual eFuse segment values on the unit (CHIP ID, CUSTOMER ID tail, PRT,
   SECBOOT_EN) were not read; only structure/timing code is static.
2. Exact board-config fields set by U-Boot `0x801008c0` from eFuse value
   `0xff00`..`0xff0a` were not decoded.
3. U-Boot `0x80101380` treats `0xff01`/`0xff09` as 64 MB; values for 32 MB
   boards and other variants are not known from dumps.
4. The second 12-byte factory block at NAND `0x2c000c` is unread by stock
   U-Boot; whether factory tools program it as WiFi MAC is inferred.
5. Exact per-char transform `0x427240`/`0x45a9e0` that turns `efuse_serial_nb`
   + `sn_no` into About "Machine Code" was not fully reversed.
6. About screen Wi-Fi MAC source (sys_server/wpa_supplicant/BCM OTP/NVRAM) and
   why `/firmware/wifimac.txt` exists without references remain unresolved.
7. Whether `SECBOOT_EN` / JTAG-disable fuses are actually programmed cannot be
   determined from static dumps; must not be read with devmem/eFuse writes.
