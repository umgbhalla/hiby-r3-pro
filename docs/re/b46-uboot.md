# b46-uboot: mtd0 U-Boot boot flow, boot select, env layout

Role: `b46-uboot` (static RE swarm item 46). Date: 2027-01-01.
Scope: static analysis of `dumps/2027-01-01-stock/mtd0-uboot.bin`
(sha256 `547c9046...`), with cross-checks against `mtd1`/`mtd3` metadata and
`docs/research/*`. No device, adb, USB, emulator or firmware was run.
Labels: **observed** = inspected bytes/code; **documented** = boot log or
datasheet/report says so; **inferred** = reasoning; **unknown**.

Stripped binary: symbols below are descriptive names assigned by this report
(`FUN_...` style where unlocated/ambiguous).

---

## 1. Short answer

1. **SPL** lives at mtd0 file `0x0000..~0x2fc0` (header/key area `0x0000..0x07ff`,
   code starts `0x0800`). It initialises DDR, then reads a 0x2000-byte block at
   flash `0x4000` into TCSM and loads the U-Boot image from flash **0x6000** to
   DDR **0x80100000**. The image has no legacy uImage magic, so SPL takes its
   raw-image fallback path (size 0x80000, entry 0x80100000). **Observed** code;
   SPL entry address and the purpose of the 0x4000 block are open questions
   (section 2).
2. **U-Boot proper** runs at **0x80100000** (file offset **0x6000**). Runtime
   address for this image is `file_offset + 0x800fa000` for file `>= 0x6000`
   (verified from the PIC `gp` value `0x80156060` stored at file `0x6008` and
   GOT/string pointers). It relocates to `0x83ed4000` per the Saber 2022 boot
   log.
3. **Boot-mode selector** `FUN_80101eb8` (file `0x7eb8`) sets `bootargs` and
   `bootcmd` according to a **recovery-mode decision** `FUN_80101de4`
   (file `0x7de4`) and prints `Mod:   Recovery boot mode.` or
   `Mod:   Normal boot mode.` (**observed**).
4. **Recovery handshake** is a 16-bit value in CPM register **0xb0000034**
   (with `0xa5a5` written to **0xb0000038** before each update):
   - **0x1a1a** = recovery signature -> one-shot Recovery boot mode; U-Boot
     clears the low 16 bits and prints `uboot:set recovery signature`.
   - **0xa1a1** = "kernel watchdog" boot-progress mark -> Recovery boot mode;
     U-Boot clears it and prints `uboot:set kernel watchdog signature`.
   - **ADC channel 7 <= 100** at boot = recovery key (`uboot:recovery key(adc)
     press`) -> Recovery boot mode. This is Volume+ on this unit.
   - After a completed normal autoboot, U-Boot **arms 0xa1a1** and prints
     `set KERNEL WATCHDOG SIGNATURE`. Only the final init script `S99` clears
     it; if it survives a reset, the next boot enters Recovery boot mode.
   **Observed** in U-Boot; kernel side (`/proc/jz/reset/reset`) is cross-ref.
5. **Recovery/upgrade branch**: recovery mode sets `bootcmd` to
   `sfcnand read 0x900000 0x500000 0x80600000 ;bootm 0x80600000` (5 MiB from
   mtd3 recovery) and `bootargs` to `console=ttyS2,115200n8 mem=32M@0x0 ip=off`.
   Normal mode sets `bootcmd` to
   `sfcnand read 0x300000 0x400000 0x80600000 ;bootm 0x80600000` (4 MiB from
   mtd2 kernel). U-Boot itself does **not** parse `.upt`; recovery image does.
   **Observed** strings/code.
6. **bootdelay**: default env has `bootdelay=0`; main loop reads `bootdelay`
   and `bootcmd`, prints `Hit any key to stop autoboot: %2d `, and only after an
   uninterrupted countdown arms 0xa1a1 and runs `bootcmd`. Prompt is
   `r3-sfcnand# `. **Observed** code; boot log confirms.
7. **Environment is in mtd1 (logo), not mtd0.** The SFC-NAND env driver reads
   and writes **two 0x20000-byte copies at absolute flash offsets 0xc0000 and
   0xe0000** (CRC + 1-byte valid/sequence flag in a 5-byte header; CRC over
   `0x1fffb` bytes). Both lie inside the **logo partition** (mtd1 starts
   0x80000) and inside the 0xa8c00-byte boot-logo read (0x80000..0x12ac00).
   Stock env is invalid (boot log: `*** Warning - bad CRC, using default
   environment`).
8. **Safe-write warning (high):** do **not** run U-Boot `saveenv`, `env save`,
   or `setenv` with persistent save. It erases/programs two 128 KiB blocks at
   flash `0xc0000` / `0xe0000`, corrupting the boot logo. Do not write mtd0/mtd1;
   do not set the scratch handshake values unless deliberately entering
   recovery/updater. Do not interrupt normal boot to reach the U-Boot prompt
   (not reachable with stock `bootdelay=0` anyway; see section 6).

---

## 2. mtd0 layout and address mapping

Observed in `dumps/2027-01-01-stock/mtd0-uboot.bin` (512 KiB, `0x80000`):

| File offset | Runtime / content | Evidence |
|---|---|---|
| `0x0000..0x000f` | SPL header/params first 16 bytes: `06 05 04 03 02 55 aa 55 00 4b 02 02 c0 2f 00 00`; rest of `0x0000..0x07ff` is zero (13 nonzero bytes total in `0x0000..0x07ff`) | **observed** hexdump. X1000 SPL has 1.5K `SC_Boot KEY` + 512B SPL signature + SPL text (PM §27.3), key area here is zero -> no SPL secure-boot key/signature material **observed** |
| `0x0800..~0x2b20` | SPL text (MIPS32 LE) | **observed**; strings/references resolve with **SPL runtime = file + 0xf4001000** (code at `0x0800` -> `0xf4001800`) |
| `~0x2b23..0x2fc0` | SPL rodata/strings (`ddr autosr:%d`, PLL/CPC logs, `U-Boot SPL 2013.07 (Dec 12 2020 - 11:37:50)`, NAND messages) + small tables; 0xff after ~0x2fc0 | **observed** |
| `0x3c00..0x3ee0` | NAND chip ID/name table (`GD5F1GQ5UEYIG`, `DS35Q1GA-IB-1Gbit`, `GD5F1GQ4UBY1G-1Gbit`, `ATO25D1GA-1Gbit`, `W25N01GVxxIG-1Gbit`, `PN26G01AWSIUG-1Gbit`, `GD5F2GQ4U`, `QPSYG01AW0A-A1`, `GD5F1GQ4UBY1G`) | **observed** strings/table; 0x24-byte records |
| `0x3ee0..0x4000` | Partition table, 6 × 0x30-byte records at `0x3ee0`, names at +4: `uboot` (size `0x80000`, offset 0), `logo` (`0x280000`, `0x80000`), `kernel` (`0x600000`, `0x300000`), `recovery` (`0x700000`, `0x900000`), `rootfs` (`0x4000000`, `0x1000000`), `data` (offset `0x5000000`) | **observed** fields at record +0x24 = size, +0x28 = offset; matches MTD layout |
| `0x4000..0x6000` | 0x2000-byte block: 8-byte header-like words `01 00 00 00 28 2f 42 b3`, then code at `0x4008` saving regs through a pointer at `0xb34230a0`; strings `=====`, `Stop reason: %d`, `0123456789ABCDEF`; zeros from ~`0x50b4` to `0x6000` | **observed**; SPL copies this block to TCSM (`0xb3422000` alias) — purpose unresolved (section 11) |
| `0x6000..0x56000` | U-Boot proper image; entry at file `0x6000` = **0x80100000**; end ~`0x56000` (rest of mtd0 mostly zero/FF) | **observed**; runtime = file + `0x800fa000` |
| `0x56000..0x80000` | padding/erased (mostly 0x00/0xFF), no code | **observed** |

**Mapping verification (important for anyone re-running tools):**
- U-Boot proper is loaded at **0x80100000** from flash **0x6000**.
  `sp = 0x80156060` is the PIC global pointer (embedded at file `0x6008`; all
  PIC prologues compute `gp = t9 + offset` to this value). GOT entries resolve
  strings/pointers exactly with `runtime = file_offset + 0x800fa000`
  (e.g. file `0x50c98` "U-Boot 2013.07..." -> true address `0x8014ac98`;
  pointer entries at file `0x54000` hold these true addresses). **Observed**.
- If a Ghidra raw import starts the slice at file `0x4000` with base
  `0x80100000`, every address in that project is **+0x2000** relative to real
  U-Boot addresses. All addresses in this report have been corrected to the
  real mapping above. (This bit me when first reading strings at
  `0x801435xx`; the real strings are at `0x801415xx`.)

---

## 3. SPL first stage (mtd0 `0x0000`)

- **Runtime mapping**: `SPL_addr = file_offset + 0xf4001000` for the loaded
  image (verified by `lui 0xf400; addiu` string references: file `0x2b34`
  "set clk id error" is referenced as `0xf4003b34`; file `0x2c74` "U-Boot"
  as `0xf4003c74`). **Observed**. This puts the text at file `0x0800` at
  runtime **0xf4001800**.
  - Manual §27.3 says SPL is loaded to TCSM and execution is entered at
    `0xf4001000`; TCSM is 16 KiB `0xf4000000..0xf4003fff` (first 4 KiB
    stack/data). Our resolved references imply either the header (0x800 bytes)
    is loaded at `0xf4001000` and text at `0xf4001800`, or loader relocates.
    **Open question**; do not assume on-target entry without checking.
- **SPL banner**: `U-Boot SPL 2013.07 (Dec 12 2020 - 11:37:50)` at file
  `0x2c7d` (runtime `0xf4003c7d`). Matches INVENTORY.md.
- **SPL U-Boot handoff code** (`FUN_True 0xf40031fc`, file `0x21fc`; caller at
  `0xf40034e0`): **observed**
  - Calls uImage magic parser (`FUN_True 0xf4002b3c`, file `0x1b3c`) which tests
    magic `0x27051956` at `a0`; there is **no `0x27051956` anywhere in mtd0**
    (nor match in mtd0), so the raw fallback is always taken.
  - Fallback writes a boot-param struct at TCSM `0xf4003fcc`:
    load address `0x80100000`, entry `0x80100000`, size `0x80000`, tag byte
    `0x11`, name `U-Boot`. **Observed** (file `0x1c80..0x1ca8`).
  - Then tail-calls `FUN_True 0xf40030f8` with `a0=0x6000` (flash offset),
    `a1=0x80000` (size), `a2=0x80100000` (destination) — **`sfcnand` read
    flash 0x6000 -> DDR 0x80100000** (file `0x220c..0x221c`). **Observed**.
    - Quirk: 0x80000 bytes from flash `0x6000` reaches flash `0x86000`,
      crossing the mtd0/mtd1 boundary by 0x6000; U-Boot image itself ends
      ~`0x56000`, so the extra read is harmless padding/logo bytes **inferred**.
  - Before that, the caller zeroes 0x2000 bytes at `0xb3422000` (TCSM alias,
    PA `0x13422000`; KSEG1 alias of TCSM) and reads flash `0x4000` length
    `0x2000` there (file `0x24e8..0x2510`, true `0xf40034e8..`). **Observed**.
    - It then calls the magic analyzer with `a0=0x80100000` (delay slot
      `lui a0,0x8010` at file `0x2510`). This looks inconsistent with the TCSM
      destination; recorded as **open question** rather than rationalised.
  - The loaded entry is invoked through the TCSM param struct at `0xf4003fcc`
    (`FUN_True 0xf4001b9c` loads `*(a0+0xc)` and `jalr`s it, file
    `0x0b9c`). **Observed**.
- **No custom recovery/key/ADC logic in SPL**: key/recovery selection happens
  later in U-Boot proper. SPL only prints DDR/PLL diagnostics and loads U-Boot.

---

## 4. U-Boot proper: environment, default env, init sequence

### 4.1 Default environment (compiled-in)

At file `0x463ec..0x46542` (true `0x801403ec..0x80140542`), raw
NUL-separated entries **observed**:

```
bootargs=console=ttyS2,115200n8 mem=32M@0x0 no_console_suspend lpj=5009408 ip=off init=/linuxrc ubi.mtd=4 root=ubi0:rootfs ubi.mtd=5 rootfstype=ubifs sn_no=@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@ bt_mac=xxxxxxxxxxxx wifi_mac=xxxxxxxxxxxx rw
bootcmd=sfcnand read 0x300000 0x400000 0x80600000 ;bootm 0x80600000
bootdelay=0
baudrate=115200
loads_echo=1
```

- The `sn_no`/`bt_mac`/`wifi_mac` placeholders are literal in stock default
  env; whether U-Boot later patches them from OTP/efuse was **not** traced
  (open question). Strings `sn_no`, `bt_mac` also appear near file `0x50c24`.
- Other build strings: `console=...` template at file `0x50b40`/`0x51e24`
  (true `0x8014ab40` / `0x8014be24`). Not needed for boot flow.
- No signature of boot command in default env: normal boot reads 4 MiB
  (`0x400000`) from kernel offset `0x300000` to `0x80600000`, then `bootm`.
  Kernel partition is 6 MiB; last 2 MiB are never read by U-Boot (**observed**
  default env; matches firmware.md).

### 4.2 Environment storage in SFC NAND (logo overlap)

Two stripped functions implement the env backend (`env_sfcnand.c` string at
file `0x4b358`, true `0x80145358`):

| Function (true) | File | Role | Evidence |
|---|---|---|---|
| `FUN_8010f784` | `0x15784` | env save/write path | **observed**: prints `Erasing SPI NAND flash...` (`0x80145368`), `Writing to SPI NAND flash...` (`0x80145384`), `done` (`0x801453a4`), `Valid environment: %d` (`0x801453ac`). Erases and writes **both** offsets `0xc0000` and `0xe0000`; order depends on `gd->env_valid`; 0x20000 buffer; header first 4 bytes + 1 byte flag |
| `FUN_8010f9d8` | `0x159d8` | env load / relocate_spec | **observed**: allocs two 0x20000 buffers; `FUN_8010f664(0, 0xc0000, bufA)` and `(0, 0xe0000, bufB)` (op 0 = read); CRC over `buf+5`, length `0x1fffb`; compares stored 4-byte CRC at `buf[0]`; checks `bufA[4]==1`, `bufB[4]==0`; picks valid copy; calls `FUN_8010ee6c(buf,0)` (env_import); on failure prints `env_import failed` (`0x801453f4`) and falls back |
| `FUN_8010f664`/`FUN_8010f670` | `0x15664`/`0x15670` | SFC read/erase/write helper used by env driver | **observed** call convention: `(0,off,buf)` read, `(1,off,buf)` write, `(2,off,0)` erase; size fixed 0x20000 (matches boot log) |
| `FUN_8010ed34` | `0x14d34` | env fallback/warn | **observed**: prints `Using default environment` (`0x80145120`) or `*** Warning - %s, using default environment` (`0x801450f0`) and runs import/CRC path |

- **Offsets are absolute NAND byte offsets**: `0xc0000` and `0xe0000`, 128 KiB
  (`0x20000`) each. **Observed** in code and boot log:
  `NAND read: device 0 offset 0xc0000, size 0x20000` and `offset 0xe0000,
  size 0x20000` → `*** Warning - bad CRC, using default environment`.
- **Overlap with logo**: mtd1 (logo) is `0x80000..0x300000`. Env copies are at
  mtd1 offsets `0x40000` and `0x60000`, i.e. inside the 0xa8c00-byte boot-logo
  blob read/displayed from `0x80000` to `0x12ac00` (boot log: `NAND read:
  device 0 offset 0x80000, size 0xa8c00`). **Observed** arithmetic + boot log.
  Consequence:
  - Stock logo bytes at those offsets are not valid env → CRC fail → default env
    (matches boot log).
  - `saveenv`/persistent `setenv` erases 128 KiB blocks at `0xc0000`/`0xe0000`
    and programs them, **destroying a band of the boot logo**; no partition
    boundary check in the env driver (**observed**).
  - Do not "repair" env by saving; this is a high-impact write trap
    (**inferred**, high confidence).
- **Writes to flash by U-Boot**: only this env save path and boot logo reads are
  observed; `bootcmd` uses `sfcnand read` + `bootm` which are reads (**observed**
  strings; search found no other write path in U-Boot boot flow). The `bootcmd`
  command implementation `sfcnand read from(offs) size dst_addr` is at strings
  file `0x49fc0` etc.

### 4.3 Init sequence and boot mode selector call

- A function-pointer table lives around true `0x8014e6xx..0x8014e8a4`, NULL
  terminated at `0x8014e8a4`; the **boot-mode selector pointer
  0x80101eb8** is at true **0x8014e894** (file `0x54894`), preceded by
  `0x8013e7a0` and followed by `0x80115cac` (**observed**). This strongly
  resembles an `init_sequence_r` table (**inferred**; function pointers are
  called during board init).
- Boot log order (Saber 2022, **documented**) matches code/strings:
  1. env read at `0xc0000`/`0xe0000` → bad CRC → default env.
  2. logo read/display (`NAND read 0x80000 0xa8c00`, `lcd res: 360*480`,
     `pixel_clock = 1728000`, `draw logo`).
  3. `Mod:   Normal boot mode.` (or recovery) from `FUN_80101eb8`.
  4. `ddr 64m kernel args en` (`0x80141424`; printed by board-init code; boot
     log; static ref at true `0x80101430`).
  5. `Hit any key to stop autoboot:  0` from `FUN_80111e14`.
  6. `set KERNEL WATCHDOG SIGNATURE` from `FUN_80101cbc`, then `sfcnand read
     0x300000 0x400000 0x80600000`, `bootm 0x80600000`.
- Exact dispatch site of pointer `0x80101eb8` (which init loop calls it) was
  not resolved; **open question**.

---

## 5. Boot mode selector and recovery handshake

All addresses below are real U-Boot runtime addresses; file offsets are mtd0
offsets (`runtime - 0x800fa000`).

### 5.1 Strings (file → true address)

| String | File | True address |
|---|---|---|
| `clear SIGNATURE` | `0x474fc` | `0x801414fc` |
| `set KERNEL WATCHDOG SIGNATURE` | `0x47510` | `0x80141510` |
| `uboot:set recovery signature` | `0x47530` | `0x80141530` |
| `uboot:set kernel watchdog signature` | `0x47550` | `0x80141550` |
| `uboot:recovery key(adc) press` | `0x47578` | `0x80141578` |
| `console=ttyS2,115200n8 mem=32M@0x0 ip=off` | `0x47598` | `0x80141598` |
| `Mod:   Recovery boot mode.` | `0x475c4` | `0x801415c4` |
| `bootcmd` | `0x475e0` | `0x801415e0` |
| recovery bootcmd | `0x475e8` | `0x801415e8` |
| `Mod:   Normal boot mode.` | `0x47624` | `0x80141624` |
| normal bootcmd | `0x47640` | `0x80141640` |

### 5.2 ADC recovery key: `FUN_80101b88` (file `0x7b88`)

**Observed** decompilation:

```
bool FUN_80101b88(void) {
    int v;
    if (adc_read_fn(7, &v) != 0) return false;   // GOT func ptr, channel 7
    return v < 0x65;                             // <= 100
}
```

- Only **ADC channel 7** is tested, one sample, threshold **< 101**.
- This matches the kernel key table (Volume+ = ADC ch7, 0..20) reported in
  verify-b; identifies Volume+ as hardware recovery key at U-Boot stage
  (**inferred** from channel/range; unit-specific threshold observed).
- No GPIO key scan here; `Next`/`Previous` are not checked by U-Boot. USB boot
  is earlier, in boot ROM via BOOT_SEL0/PB28/GPIO60 = Previous (**documented**
  hw/recovery/PM; not visible in mtd0).
- If key is held at power-on, `FUN_80101de4` sees it and enters Recovery mode;
  it also suppresses arming 0xa1a1 later (`FUN_80101cbc`).

### 5.3 Mode decision: `FUN_80101de4` (file `0x7de4`)

**Observed** logic:

```
int FUN_80101de4(void) {
    uint16_t mark = *(volatile u32*)0xb0000034 & 0xffff;
    if (mark == 0x1a1a) {
        FUN_80101bdc(0x1a1a);                 // clear mark, prints "clear SIGNATURE"
        print("uboot:set recovery signature"); // 0x80141530
        return 2;                             // Recovery mode
    }
    if (mark == 0xa1a1) {
        FUN_80101bdc(0xa1a1);                 // clear mark
        print("uboot:set kernel watchdog signature"); // 0x80141550
        return 2;                             // Recovery mode
    }
    if (FUN_80101b88() != 0) {                // ADC ch7 key pressed
        print("uboot:recovery key(adc) press"); // 0x80141578
        return 2;                             // Recovery mode
    }
    return 1;                                 // Normal mode
}
```

- Priority: scratch mark `0x1a1a` > `0xa1a1` > ADC key > normal.
- `0x1a1a`/`0xa1a1` both cause **one-shot** recovery because `FUN_80101bdc`
  clears the low 16 bits of `0xb0000034` while the print loop runs.
- How `0x1a1a` is set by kernel/userspace is not in mtd0; likely the
  `echo recovery > /proc/jz/reset/reset` path (firmware.md). Cross-ref
  `k22-watchdog-reset`/`b48-init`; **open question** (inferred).

### 5.4 Clear signature: `FUN_80101bdc` (file `0x7bdc`)

**Observed** logic:

```
undefined4 FUN_80101bdc(int val) {
    if (val == 0x1a1a || val == 0xa1a1)
        *(int*)(global - 0x41e0) = val;      // cached marker
    while ((0xb0000034 & 0xffff) != 0) {
        print("clear SIGNATURE");            // 0x801414fc
        delay(0x3fff);
        0xb0000038 = 0xa5a5;                 // companion register
        0xb0000034 = old & 0xffff0000;       // clear low 16
    }
    return 1;
}
```

- Writes `0xa5a5` to `0xb0000038` then rewrites `0xb0000034` with high half
  preserved and low 16 cleared. `0x3fff` busy-wait between attempts
  **observed**.
- Prints `clear SIGNATURE` in the loop (observed string reference).
- `0xb0000038 = 0xa5a5` looks like an unlock/commit companion; register field
  semantics not checked in PM (**unknown**).

### 5.5 Arm watchdog mark: `FUN_80101cbc` (file `0x7cbc`)

Called from main loop (`FUN_80111e14`) just before running `bootcmd` after
successful autoboot. **Observed** logic:

```
void FUN_80101cbc(void) {
    if (cached_marker == -1) cached_marker = scratch & 0xffff;
    if (cached_marker == 0x1a1a || cached_marker == 0xa1a1) target = 0;
    else {
        target = 0xa1a1;
        if (FUN_80101b88()) target = 0;      // recovery key suppresses arming
    }
    while ((scratch & 0xffff) != target) {
        print("set KERNEL WATCHDOG SIGNATURE"); // 0x80141510
        delay(0x3fff);
        0xb0000038 = 0xa5a5;
        0xb0000034 = target | (old & 0xffff0000);
    }
}
```

- **Normal boot arms `0xa1a1`** (boot log line `set KERNEL WATCHDOG SIGNATURE`
  confirms this ran). **Evidence: observed code + boot log**.
- If the ADC recovery key is somehow still held at this point, U-Boot writes 0
  instead of arming; mode already selected earlier, so this only affects
  leftover signature.
- The kernel `S99` script `echo clear > /proc/jz/reset/reset` must clear this
  mark; if not, the next reset sees `mark == 0xa1a1` and enters Recovery boot
  mode, re-running the updater if `r3pro.upt` is present (cross-ref
  verify-b/firmware.md; **inferred** for kernel side, U-Boot branch observed).
  `rcS` stops at first failing init script, so any non-zero script before S99
  creates this loop.

### 5.6 Boot mode selection: `FUN_80101eb8` (file `0x7eb8`)

**Observed** logic:

```
int mode = FUN_80101de4();
if (mode == 2) {                        // recovery
    setenv("bootargs", "console=ttyS2,115200n8 mem=32M@0x0 ip=off"); // 0x80141410/0x80141598
    print("Mod:   Recovery boot mode.");                    // 0x801415c4
    setenv("bootcmd", "sfcnand read 0x900000 0x500000 0x80600000 ;bootm 0x80600000"); // 0x801415e0/0x801415e8
} else {                                // normal
    print("Mod:   Normal boot mode.");                      // 0x80141624
    setenv("bootcmd", "sfcnand read 0x300000 0x400000 0x80600000 ;bootm 0x80600000"); // 0x801415e0/0x80141640
}
```

- `FUN_8010c240` is called with name/value; it is presumed `setenv`-style env
  setter (two string args, returns; **inferred**, high confidence from usage).
- Normal branch does **not** overwrite `bootargs`; it keeps the env/default
  full bootargs (with ubifs root). Recovery branch **replaces** bootargs with
  the short console-only string (no root/init args). **Observed**.
- This function is called during board init before main loop (pointer table
  at true `0x8014e894`; boot log order). **Observed/inferred**.

---

## 6. Main loop, bootdelay, bootcmd, interactive prompt

`FUN_80111e14` (file `0x17e14`, true `0x80111e14`) — **observed** decompile:

- `getenv("bootdelay")` (string at true `0x80145aec`), `simple_strtoul(...,10)`;
  if missing => 0. (`bootdelay=-1` would skip autoboot.)
- `getenv("bootcmd")` (string at true `0x801415e0`, also `bootcmd` in default
  env).
- If `bootdelay != -1 && bootcmd != NULL`:
  - If `bootdelay >= 0`: prints `Hit any key to stop autoboot: %2d `
    (`0x80145af8`) and for each second prints `%2d ` (`0x80145b1f`), polling
    console (`FUN_8010f048`/`FUN_8010f004` etc.); if key detected, sets
    `aborted=true`, decrements delay to 0 and leaves loop.
  - After loop: `FUN_8010f08c(10)`; if **not aborted**:
    - **`FUN_80101cbc()`** (arm `0xa1a1`, print `set KERNEL WATCHDOG
      SIGNATURE`)
    - run `bootcmd` via `FUN_80111c9c(bootcmd, -1, 0)` (command parser/run).
  - If aborted (or bootcmd missing/bootdelay=-1): skip signature arming and
    drop to interactive loop.
- Interactive loop prints `r3-sfcnand# ` (`0x80145b24`) / `<INTERRUPT>`
  (`0x80145b34`), reads commands; not reachable with stock default
  `bootdelay=0` + valid default `bootcmd` because countdown loop does not run
  (`while (0 < delay)` skipped) and it proceeds directly to signature + bootcmd.
  **Observed**.
- Boot log (`Saber 2022`, **documented**) confirms exact sequence:
  `Mod: Normal...` → `ddr 64m kernel args en` → `Hit any key to stop autoboot:
  0` → `set KERNEL WATCHDOG SIGNATURE` → `NAND read: ... 0x300000 0x400000` →
  `## Booting kernel from Legacy Image at 80600000 ... Verifying Checksum ...
  OK ... Uncompressing ... Starting kernel ...`.
- `bootm` is legacy uImage loader; log checks CRC ("Verifying Checksum ...
  OK"). No signature verification string/path observed in U-Boot; matches
  zero SPL key/signature and verify-b "MD5 only"/no signature at kernel
  loader level (**observed** strings/log; signature check absence inferred).

---

## 7. Upgrade / recovery branch summary

- **U-Boot does not read `r3pro.upt`, ISO9660 or `UPDATE.TXT`**; no such
  strings/code in mtd0 (search found none). Its "upgrade branch" is:
  1. detect recovery (scratch `0x1a1a`/`0xa1a1` or Volume+ ADC key);
  2. set `bootargs` to short console string;
  3. set `bootcmd` to load 5 MiB from flash **0x900000** (mtd3 recovery,
     7 MiB partition) to **0x80600000** and `bootm`.
- The recovery kernel (`mtd3`) then runs `/sbin/recoveryd`, which parses the
  SD-card `.upt` (MD5/name/date checks, optional bootloader/splash/userfs
  blocks) per verify-b/recovery.md. That code is outside mtd0.
- Normal branch loads 4 MiB from flash **0x300000** (mtd2 kernel, 6 MiB
  partition) to **0x80600000** and `bootm`. 4 MiB limit is fixed in
  `bootcmd`, matching firmware.md/verify-b.
- No U-Boot flash write happens in either branch; `sfcnand read` only reads.

---

## 8. Hardware `boot_sel` vs software recovery signature

- **Hardware boot_sel[2:0]**: X1000 boot ROM samples pins at reset (PM §27.1,
  **documented**): `boot_sel[1:0]=11` → SFC0 (NAND), `01` → MSC0 (SD/MMC),
  `10` → USB 2.0 device; `boot_sel[2]` selects EXTCLK 26/24 MHz. On this board
  PB28/GPIO60 = BOOT_SEL0 is wired to the **Previous** key
  (hw/recovery/verify-b, **documented/inferred**). **mtd0 contains no
  `boot_sel` reader/strings** (search: none) — USB boot is decided in mask ROM
  before SPL/U-Boot, so Previous+reset appears as USB `a108:1000`; it is not a
  U-Boot branch.
- **Software boot select** in this U-Boot is the CPM scratch handshake
  (`0x1a1a`/`0xa1a1`) + ADC key described in section 5. It is distinct from
  hardware boot_sel.
- Boot ROM's own fallback: on SFC boot failure it disables SFC and tries MSC1/USB
  (PM §27.8, **documented**); not in mtd0 code.

---

## 9. Safe-write / do-not-run warnings (high priority)

1. **Never run U-Boot `saveenv`, `env save`, or persistent `setenv`/`setenv -f`
   from any console/automation.** `env_sfcnand` erases/programs two 128 KiB
   blocks at absolute NAND offsets `0xc0000` and `0xe0000`, which lie inside
   **mtd1 logo** (logo offsets `0x40000`/`0x60000`). This corrupts the displayed
   boot logo and writes outside mtd0. **Observed** code/offsets + boot log;
   hardware effect inferred.
2. **Do not write mtd0 or mtd1.** Env lives in mtd1; mtd0 has SPL/U-Boot. There
   is no tested restore for mtd0 except boot ROM; recovery updater can rewrite
   mtd0 only if a package adds a `bootloader={}` block (verify-b) — never do
   that. Logo damage from env writes has no stock recovery path from U-Boot.
3. **Do not rely on U-Boot prompt as safe access.** Stock `bootdelay=0` runs
   normal bootcmd immediately; interactive prompt `r3-sfcnand# ` is only
   reached if autoboot is aborted or `bootcmd` missing. Do not alter `bootdelay`
   or `bootcmd` in persistent env (see #1).
4. **Do not touch the CPM scratch register `0xb0000034`** (or companion
   `0xb0000038`) from kernel/userspace unless knowingly testing recovery:
   - leaving `0xa1a1` causes next boot to enter Recovery boot mode (updater
     loop if SD `.upt` present);
   - `0x1a1a` requests recovery; `0xa5a5` is written to `0xb0000038` before each
     U-Boot update loop.
   - Normal boot's `S99` clear (`echo clear > /proc/jz/reset/reset`) is required
     to avoid the loop; keep it and ensure all init scripts exit 0 (verify-b).
5. **Do not run U-Boot `bootm` with an image from untrusted media** without
   understanding this only checks legacy uImage CRC (not signature). Keep stock
   `/mnt/sd_0/r3pro.upt` recovery path.
6. **Do not rely on ADC key for recovery if battery/power is unstable**: key is
   sampled once in U-Boot before bootcmd; if key is not held at that sample,
   normal bootcmd runs (and if it fails/reset before S99, next boot may enter
   recovery via `0xa1a1` instead).
7. Firmware/updater warnings from other reports still apply: no `bootloader{}`
   block, no `recovery` script in ISO, remove `r3pro.upt` after flashing, keep
   S99/modes (verify-b, recovery.md).

---

## 10. Evidence index / key addresses

U-Boot runtime = file offset + `0x800fa000` (file >= `0x6000`).

| Item | File offset | Runtime address | Confidence |
|---|---:|---:|---|
| SPL header/params | `0x0000` | `0xf4001000` (mapping; entry `0xf4001800` at file `0x0800` inferred/open) | **observed** bytes; mapping **observed** |
| SPL version string | `0x2c7d` | `0xf4003c7d` | **observed** |
| U-Boot entry | `0x6000` | `0x80100000` | **observed** (code, gp `0x80156060` at `0x6008`, SPL read) |
| ADC key `FUN_80101b88` | `0x7b88` | `0x80101b88` | **observed** |
| clear signature `FUN_80101bdc` | `0x7bdc` | `0x80101bdc` | **observed** |
| arm watchdog `FUN_80101cbc` | `0x7cbc` | `0x80101cbc` | **observed** (boot log confirms print) |
| mode decision `FUN_80101de4` | `0x7de4` | `0x80101de4` | **observed** |
| boot mode + env set `FUN_80101eb8` | `0x7eb8` | `0x80101eb8` | **observed**; pointer in init table at `0x54894` -> `0x8014e894` |
| main loop `FUN_80111e14` | `0x17e14` | `0x80111e14` | **observed** |
| env load `FUN_8010f9d8` | `0x159d8` | `0x8010f9d8` | **observed** |
| env save `FUN_8010f784` | `0x15784` | `0x8010f784` | **observed**; writes `0xc0000`/`0xe0000` |
| env warn/fallback `FUN_8010ed34` | `0x14d34` | `0x8010ed34` | **observed** |
| default env blob | `0x463ec..0x46542` | `0x801403ec..0x80140542` | **observed** |
| normal bootcmd string | `0x47640` | `0x80141640` | **observed** |
| recovery bootcmd string | `0x475e8` | `0x801415e8` | **observed** |
| recovery bootargs string | `0x47598` | `0x80141598` | **observed** |
| `bootcmd`/`bootargs` var names | `0x47410`, `0x475e0` | `0x80141410`, `0x801415e0` | **observed** |
| `Hit any key...` / prompt | `0x4baf8`, `0x4bb24` | `0x80145af8`, `0x80145b24` | **observed** |
| env offsets | immediate `0xc0000`, `0xe0000` in env code / boot log | absolute NAND | **observed** |
| env block size | `0x20000` (CRC over `0x1fffb`, 5-byte header) | — | **observed** code + boot log |
| mtd1 logo partition | `0x80000..0x300000` (from table at file `0x3ee0`, boot log) | — | **observed** |
| logo read size/range | 0xa8c00 at `0x80000` (boot log) | — | **documented** (Saber 2022) / layout arithmetic |
| partition table pointer fields | names at `0x3ee4..`, size +0x24, offset +0x28 | — | **observed** |

---

## 11. Open questions / limits

1. **SPL entry/loading**: references resolve with SPL address = file + `0xf4001000`
   (text file `0x800` at `0xf4001800`), while PM says "jump to `0xf4001000`".
   Confirm whether boot ROM loads the 0x800-byte header/signature to TCSM at
   `0xf4001000` and enters text at `0xf4001800`, or our mapping reflects a
   relocation. The 0x2000-byte block at flash `0x4000` copied to TCSM
   `0xb3422000`, and the magic-check call with `a0=0x80100000` before the
   `0x6000->0x80100000` read, are not fully explained. No uImage magic exists
   in mtd0, so raw fallback always runs.
2. **Kernel side of handshake**: confirm `/proc/jz/reset/reset` maps
   `recovery` -> `0x1a1a` and `clear` -> clearing `0xa1a1`/`0x1a1a`, and whether
   `0xa1a1` survives warm reset/power hold. U-Boot's consumer side is fully
   observed; kernel producer side is cross-ref `k22-watchdog-reset`/`b48`.
3. **0xb0000034/0xb0000038**: exact CPM register names/lock semantics and why
   `0xa5a5` is written before each low-16 update (seems like an unlock/commit
   companion; PM CPM register chapter not checked here).
4. **Boot mode selector dispatch**: pointer `0x80101eb8` is in a function
   pointer table near `0x8014e894`; exact init table and caller loop not
   resolved (likely `init_sequence_r`, invoked before main loop).
5. **sn_no/bt_mac/wifi_mac placeholders**: default bootargs contains `@`/`x`
   placeholders; whether U-Boot patches them (and from what OTP/efuse) was not
   traced.
6. **0x4000-0x6000 block**: appears to be exception/stop-reason code or a
   TCSM monitor; exact role and why it is copied to TCSM while `a0=0x80100000`
   is used for the uImage check are unresolved.
7. **NAND chip table** at `0x3c00` and partition table at `0x3ee0` consumers
   were not identified in U-Boot code; likely used by SFC driver/MTD layer
   (match boot log `sfcnand param num=9` / partition map).
8. **`bootm` checksum only**: legacy uImage CRC check confirmed by log/strings;
   no signature check code found in this U-Boot, consistent with zero SPL key
   area, but a full binary-wide audit of bootm for signature paths was not
   done here (verify-b already found no signature in recovery updater).
