# b47 — mtd3 recovery/Updater (`sbin/recoveryd`) static RE

Date: 2027-01-01. Static analysis only (no device, emu, USB, adb, or execution of firmware code). Inputs were read-only: `dumps/2027-01-01-stock/mtd3-recovery.bin`, `dumps/2027-01-01-stock/mtd0-uboot.bin`, and the stock v2.2 firmware tree (for `UPDATE.TXT`/`VERSION.TXT` examples). Scratch work is under `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/b47-recoveryd/`.

Labels: **observed** = directly read in the artifact; **inferred** = reasoning from observed code/data; confidence is stated per section.

## 0. Artifact map and extraction

| Item | Value | Evidence |
|---|---|---|
| `mtd3-recovery.bin` | 7,340,032 bytes, sha256 `7d3b95399b232d7fd766525cc271dcad849359ccab87e61f6199fd3070de42b7` | hashed locally |
| uImage | at offset `0x0`, magic `27051956`, type kernel, compression gzip, data size 4,369,054, load `0x80010000`, entry `0x80558660`, header date Tue Jun 30 09:56:44 2020 | uImage header; rest of mtd3 is `0xff` padding |
| Kernel payload | gzip stream at mtd3 `0x40`; decompresses to 8,464,296 bytes (`vmlinux.bin`) | observed |
| Initramfs | xz stream inside the decompressed kernel at `0x725600`; decompresses to 2,793,472-byte newc cpio (`initramfs.cpio`) | observed (xz magic `fd377a585a00`; cpio `070701`) |
| `sbin/recoveryd` | cpio data offset `0x2678dc`, size 270,348 bytes, sha256 `84afa707a8d3b0308ef1f9c5944c29b017133b7f056da8b16205854f5349ca51`; MIPS32r2 LE, dynamically linked glibc 2.16, stripped, flags `0x70001005` | observed |
| Recovery kernel `sa_recovery_version_ok` | recovery vmlinux vaddr `0x80282c50`, decompressed file offset `0x272c50` | observed |
| Recovery kernel compile date | `"Jun 30 2020"` at vaddr `0x8064c670` / offset `0x63c670` | observed |
| Recovery kernel product string | `"r3pro"` at vaddr `0x8061dd3c` / offset `0x60dd3c` | observed |
| Main fw2.2 kernel cross-check | `sa_recovery_version_ok` at `0x802791a0`, compile date `"Feb  7 2023"` at `0x80640b68`, product `"r3pro"` at `0x80612d60` (`/private/tmp/.../audio/out/vmlinux.elf`) | observed |

`recoveryd` ELF is load-base `0x400000` for `.text`/`.rodata` (file offset = vaddr − `0x400000`); the data segment (`.data`/`.got`) maps file offset = vaddr − `0x410000`. Unless noted, addresses below are recoveryd vaddrs.

The initramfs is a small Buildroot image: BusyBox + libc, `/etc/init.d/S10mdev`, `S20mount`, `S90user`, no getty; `inittab` has `::respawn:-/bin/sh` on the console. `S90user` starts `/sbin/recoveryd &` after clearing `/dev/fb0`; `S20mount` attempts `mount -t yaffs /dev/mtdblock4 /mnt/rootfs` and `/dev/mtdblock5 /mnt/mtdblock` (yaffs on stock UBI partitions is very likely to fail and is not checked). `S90user~` is a commented-out copy.

## 1. Top findings

1. **The package is untrusted root code before any check.** After a `.upt` is loop-mounted, the recovery thread looks for `/mnt/autoupdate/autoupdate/recovery` on the mounted ISO and runs `system(path)` if `access(path, R_OK)` succeeds — before UPDATE.TXT/VERSION.TXT parsing, before name/date/MD5 checks (`0x407f74–0x407fc8`, observed). Whether the file is executable depends on its ISO permissions; a crafted ISO can set `0755` (inferred; stock ISO files are mode `0400`).
2. **UPDATE.TXT `name=` values are attacker-selected MTD partition names with no whitelist.** Every block (`kernel`, `rootfs`, `bootloader`, `splash`, `userfs`) stores its `name=` string and later passes it to `get_mtd_info_by_name` (`0x40e248`), which does `strcmp` against the `mtd_info` name. A `kernel={name=uboot,...}` or `bootloader={name=uboot,...}` block would target `mtd0`; `rootfs={name=...}` can target any partition (observed code path; underlying effect inferred). Official packages omit bootloader/splash/userfs, but the updater honours them.
3. **Checks:** VERSION.TXT `name` is compared against kernel-reported product `"r3pro"` (`strcmp @ 0x4069dc`); `ver` is passed to `/dev/sa-config` ioctl `0xffff00f3` (`0x406a50`), where recovery-kernel `sa_recovery_version_ok @ 0x80282c50` rejects versions beginning with `'1'` and requires the version date ≥ kernel compile date `2020-06-30`. No signature exists; MD5 in UPDATE.TXT is the only per-file integrity check.
4. **Check bypasses found:** if `/dev/sa-config` open returns fd 0 (`0x406afc`) or ioctl returns `< 0` (`0x4072a8`), recoveryd prints an error and **continues to flash** (`0x406b0c`). Only a successful ioctl whose returned buffer is not `"ok"` aborts (`0x406a5c–0x406a64`). The product-name compare is skipped if VERSION.TXT `name` is empty or if ioctl `0xffff00f0` fails.
5. **Flash-write order:** bootloader → kernel → splash → rootfs → userfs, each part MD5-checked then erased then written, with no transactional rollback. A bad rootfs MD5 occurs **after the kernel was already erased/written** (and after any bootloader/splash). For full rootfs/userfs on names `rootfs`/`data`, the erase method is a no-op and the write method builds a fresh UBI image (bare UBIFS image inside) via an embedded ubinize-style writer (`0x41298c`); other partition names take the raw MTD erase+write path (`0x410164`/`0x40e758`).
6. **Automatic card logic:** netlink uevent listener (`0x403af8`) filters `subsystem=block`, `mmcblk*`, `DEVTYPE=disk|partition`, and sets handler flag `+0x28` on insert/add (`0x405904` → `0x404fb8`). Recovery thread (`0x407e14`) wakes, waits ~0.5 s, checks `/mnt/sdcard` then `/mnt/sdcard1` in `/proc/mounts`, and tries loop-mounting (in order) a kernel-supplied name via ioctl `0xffff00f1`, `<mount>/r3pro.upt`, then `<mount>/update.upt` into `/mnt/autoupdate/autoupdate` (`0x406040`/`0x405ec8`). On success it runs the hook then updates and finally reboots (success or failure).

## 2. Startup / object wiring (observed, high confidence)

- `main @ 0x401730` prints `"Linux recovery updater. Version: 1.0-alpha. Build: Aug 23 2018 16:30:07"` (string `0x43cadc`), initialises the display library (`0x4029cc`), constructs netlink manager (`0x403af8`, object size `0x20`) and recovery handler (`0x408540`, object size `0xf0`), then loops checking `/sys/block` with `sleep(1000)` (`0x40189c–0x4018d8`).
- Recovery handler constructor `0x408540` initialises:
  - `+0x78 = "/mnt/sdcard"`, `+0x7c = "/mnt/sdcard1"`, `+0x80 = "/mnt/autoupdate"`, `+0x84 = "/mnt/rootfs"`, `+0x88 = "/mnt/mtdblock"`;
  - `+0xe0 = "wlan0"`, `+0xe4 = "194.169.2.59"` (network fallback);
  - event bus subscriber `0x404428` with callback `0x405904` and context = handler;
  - config parser object `0x40be5c` at `+0x20` (buffer `0xa700` bytes);
  - flash manager object `0x410bd0` at `+0x24`;
  - signal object at `+0x1c`, installs SIGALRM handler `0x406688`.
- Main calls handler `+0x10` (`0x404c20`, returns subobject pointer for event bus), passes it to netlink manager `+0x18` (`0x403940`, delegates to listener `+0x10`), then starts recovery thread (`0x405200` → `pthread_create` routine `0x407e14` at `0x40523c`), then starts netlink listener (`0x403960` → `0x403e88` creates pipe and thread `0x404000`). Error strings at `0x43cb7c`/`0x43cba0` correspond to the two start failures.
- Thread `0x407e14` calls `alarm(600)` (`0x407e60`, seconds `0x258`), then waits on cond `+0x30`/mutex `+0x60` while byte `+0x28 == 0`. TIMEOUT handler `0x406688` logs `"Upgrade wait %ds timeout, restarting system..."` with 600 and calls the reboot routine.

## 3. Automatic card / update trigger (observed, high confidence; timing inferred)

- Netlink manager (`0x403af8`) creates `socket(AF_NETLINK=16, SOCK_DGRAM=1, NETLINK_KOBJECT_UEVENT=15)` at `0x403b88`, binds group 1 (`bind` at `0x403bc4`), and starts listener object (`0x404360`/`0x403e88`).
- Event callback `0x405904` (registered as `"all sub-system"`):
  - requires `subsystem == "block"`, `DEVTYPE == "disk"` with `DEVNAME` prefixed `"mmcblk"`, reads `NPARTS`; or `DEVTYPE == "partition"` with `DEVNAME` prefixed `"mmcblk"`, reads `PARTN` (`0x405904–0x405aa4`);
  - ACTION `add` (1) → flag `1`; ACTION `remove` (2) → flag `0` (for disk events only when NPARTS == 0; partition events always notify). Notify helper `0x404fb8(handler, flag)` writes byte `+0x28`, signals cond `+0x30`.
  - Also handles `subsystem == "net"`, `INTERFACE == "wlan0"` add/remove by creating/destroying a network monitor whose callback `0x40500c` sets handler `+0x94` (cable/network state) and wakes `+0x98` cond.
- Mdev scripts (`/etc/mdev.conf`, `/etc/hotplug/sdcard/{sdcard_top,sdcard_part,sdcard_top1,sdcard_part1}.sh`) mount card partitions onto `/mnt/sdcard` or `/mnt/sdcard1` after `sleep 1`. The `_auto.sh` variants that themselves mount `update.upt` exist in the ramdisk but are **not** referenced by `mdev.conf` (observed). Recoveryd’s own netlink path is what mounts the package.
- Recovery thread loop (`0x407e14–0x407f70`, `0x408450–0x408470`):
  1. waits until byte `+0x28` is nonzero (media add/partition found);
  2. sleeps 500 ms (`nanosleep` timespec `0x1dcd6500`); if `/mnt/sdcard` is in `/proc/mounts` (`0x4052f0`), calls `0x406040("/mnt/sdcard")`; else tries `/mnt/sdcard1`; if neither yields a mounted package, sleeps 1 s and loops;
  3. calls the `recovery` root hook (section 6), then `0x406700`, then reboots.
- Package mount routine `0x406040` (observed):
  1. if `/proc/mounts` does not contain the mountpoint, logs `"Please mount available partition at %s."` and returns 0;
  2. open `/dev/sa-config` O_RDWR; if fd != 0, `ioctl(fd, 0xffff00f1, buf)`; if return 0, close and `system("mount -o loop %s/%s /mnt/autoupdate/autoupdate", dir, buf)`; return 1 if system status exit code 0;
  3. fallback: `ioctl(fd, 0xffff00f0, buf)` via `0x40545c` gets product name (`"r3pro"`); if OK, `system("mount -o loop %s/%s.upt /mnt/autoupdate/autoupdate", dir, product)`; return 1 on success;
  4. fallback: `system("mount -o loop %s/update.upt /mnt/autoupdate/autoupdate", dir)`; return 1 on success else 0.
  - Note `open` return `0` is treated as failure and `-1` is not explicitly handled before the ioctl, but the subsequent ioctl fails and the code falls through to the next candidate.
- Open question (inferred risk): if the card is already present before recoveryd binds its netlink socket, the `add` uevent may have been missed; how this is handled on hardware is untested (kernel mmc rescan timing/uevent replay is outside this static pass). Mdev mounting the card plus the 0.5 s/1 s retry makes the observed flow robust once any add event arrives.

## 4. UPDATE.TXT / VERSION.TXT parsing (observed, high confidence)

Parsing is triggered only inside `0x406700` after one of the mounted packages is selected.

- Paths (`0x4067c0–0x4067f4`):
  - `sprintf("%s/%s", handler+0x80, "autoupdate/update.txt")` with `handler+0x80 = "/mnt/autoupdate"` gives `/mnt/autoupdate/autoupdate/update.txt`;
  - the same with `"autoupdate/version.txt"` gives `/mnt/autoupdate/autoupdate/version.txt`.
  - The `/mnt/autoupdate/autoupdate` namespace is the ISO loop mount; because the prefix string `autoupdate/` overlaps the mountpoint, these resolve to `UPDATE.TXT`/`VERSION.TXT` at the ISO root under Linux `iso9660` lowercase mapping (inferred; stock ISO stores uppercase names and code opens lowercase).
- Config reader class: constructor `0x40be5c` allocates `0xa700` bytes at `+0x10`; parse method `0x40b234` (called via `0x4050f4` after `"Going to parse configure file."`) opens update file then version file and calls block parser `0x4094e8` on each; it then flattens into the `0xa700` buffer with `strcpy` and returns that buffer. `0x4087a0` frees temporary parsed arrays; `0x408c24` is a debug dumper.
- Line parser `0x4092c4`: `fgets(buf, 0x200, f)` (max 511 chars), skips blank/comment lines (`#`), trims leading/trailing whitespace, handles `#` and quote stripping. `0x4094b0` splits `key=value`; empty RHS returns NULL.
- Block parser `0x4094e8`:
  - Recognises exact top-level blocks: `version={`, `bootloader={`, `kernel={`, `splash={`, `rootfs={`, `userfs={`; blocks end with a line `}`. Unknown lines/blocks cause error and the parse method returns NULL.
  - `version={}` keys: `name=`, `ver=`. Both required.
  - `bootloader/kernel/splash={}` keys: `name=`, `file_path=`, `md5=`. All required; parser requires `file_path=` to have been seen before `md5=` (checks in md5 branch). `name` is the MTD partition name used later, not merely a label.
  - `rootfs={}` keys: `name=`, `full_upgrade=`, `file_path=`, `md5=`. All required; `full_upgrade` must be exactly `yes` or `no` (`0x409c…` comparisons); anything else fails parsing.
  - `userfs={}` same four keys as rootfs.
  - Stock `UPDATE.TXT` blocks observed: `kernel={name=kernel,file_path=autoupdate/uimage.bin,md5=…}` and `rootfs={name=rootfs,full_upgrade=yes,file_path=autoupdate/system.ubi,md5=…}`. Stock `VERSION.TXT`: `version={name=r3pro,ver=2023-02-07T14:18:03+08:00}`. No bootloader/splash/userfs blocks in 1.0–2.2 lists checked earlier.
- Flattened config layout (offsets from returned buffer; parse `0x4094e8` + flatten `0x40b234`; dumper `0x408c24`):
  | Offset | Meaning |
  |---|---|
  | `0x0000` | VERSION.TXT `name` string |
  | `0x00ff` | VERSION.TXT `ver` string |
  | `0x01fe` | bootloader `name` |
  | `0x02fd` | bootloader present flag (set by flattener) |
  | `0x02fe` | bootloader `file_path` |
  | `0x12fe` | bootloader `md5` |
  | `0x22fe` | kernel `name` |
  | `0x23fd` | kernel present flag |
  | `0x23fe` | kernel `file_path` |
  | `0x33fe` | kernel `md5` |
  | `0x43fe` | splash `name` |
  | `0x44fd` | splash present flag |
  | `0x44fe` | splash `file_path` |
  | `0x54fe` | splash `md5` |
  | `0x64fe` | rootfs `name` |
  | `0x65fd` | rootfs present flag |
  | `0x65fe` | rootfs `full_upgrade` (1 iff exact `"yes"`) |
  | `0x65ff` | rootfs `file_path` |
  | `0x75ff` | rootfs `md5` |
  | `0x85ff` | userfs `name` |
  | `0x86fe` | userfs present flag |
  | `0x86ff` | userfs `full_upgrade` (1 iff exact `"yes"`) |
  | `0x8700` | userfs `file_path` |
  | `0x9700` | userfs `md5` |
  `+0x80` remains `/mnt/autoupdate`; image paths are `sprintf("%s/%s", handler+0x80, file_path)` (e.g. `/mnt/autoupdate/autoupdate/uimage.bin`).
- Parsing strictness / overflow note: each flattener field is copied with unbounded `strcpy` from a ≤511-char line into fixed-size fields (e.g. `name` buffer ~255 bytes before the present flag). Stock fields are short; a crafted UPDATE.TXT can overwrite adjacent config fields/flags (inferred from code; not exploited).
- If update file access fails, recoveryd takes a network fallback path: waits for cable/network (`+0x94` flag), pings `194.169.2.59`, downloads `http://194.169.2.59:8008/autoupdate/update.txt` (and per-part files) with `wget -c %s -O %s` (`0x405780`), setting error bits on failure. This appears to be a factory/OTA path; it is observed statically but not tested.

## 5. Version/name/MD5 checks (observed unless labelled inferred)

Order in `0x406700` after successful config parse (`0x406998` onward):

1. **Product-name check** (`0x4069ac–0x4069e8`, `0x40713c`):
   - if `config[0]` (`VERSION.TXT name`) is empty, the entire check is skipped (`0x4069bc beqz`);
   - otherwise calls `0x40545c` → open `/dev/sa-config`, `ioctl(fd, 0xffff00f0, buf)`, close. If return is 0, `strcmp(config[0], buf)`; mismatch prints `"product name:%s, version name:%s"`, sets display state 3 and returns 0 (no update).
   - `0x40545c` returns `-1` on open/ioctl failure; caller treats nonzero as “skip compare”.
   - Kernel side (recovery kernel): static product string `"r3pro"` at `0x8061dd3c`; main-kernel analogue copies it from `0x80612d60` in ioctl `0xFFFF00F0` handler (`0x8027953c`).
2. **Version-date check** (`0x4069f0–0x406a74`, `0x40728c–0x4072b8`):
   - copies `config+0xff` (`ver` string) to stack; prints `name:`/`ver:`;
   - opens `/dev/sa-config` O_RDWR; calls `ioctl(fd, 0xffff00f3, ver_buf)` (`0x406a50`);
   - if ioctl returns `< 0`: prints `"ioctl error"`, closes, and **falls through to flashing** (`0x4072a8 → 0x407298 → 0x406b0c`); if open returns `0`: prints `"open error"` and also **falls through** (`0x406afc → 0x406b0c`);
   - if ioctl succeeds, kernel overwrites the buffer with `"ok"` only when version is accepted; recoveryd checks bytes `'o','k'` (`0x406a5c–0x406a64`, second byte at `0x40728c`). Anything else: close, display state 0, return 0 (no update).
   - Recovery-kernel `sa_recovery_version_ok @ 0x80282c50` (decompressed off `0x272c50`) observed:
     * returns 0 if arg NULL; if first byte is `'1'` (0x31) prints `"version too old:%s"` (`0x8064c65c`) and returns 0 — rejects all 1.x;
     * `sscanf("Jun 30 2020", "%s %d %d", month_name, &day, &year)` (`0x80282c90`), converts month via `strstr("JanFeb…", …)/3+1`;
     * `sscanf(ver, "%d-%d-%d", &year, &day, &month)` (`0x80282c94` usage) and prints `"compile:%d, %d, %d, version:%d, %d, %d"`;
     * accepts if version year > compile year, or equal year and month > compile month, or equal year/month and day ≥ compile day; otherwise 0.
     * `sscanf` return counts are not checked; malformed `ver` leaves stack variables uninitialised (inferred possible bypass / undefined result; not tested). Also note kernel `sa_recovery_version_ok` checks date only; the `r3pro` name check is only in recoveryd.
   - Main fw2.2 kernel has the same code with compile date `Feb  7 2023` (`0x80640b68`), so if a future recovery build uses it, older-but-2.x packages would be rejected by date.
3. **Per-part MD5 check** (`FUN_004061c4 @ 0x4061c4`):
   - `open(path, O_RDONLY)`; `fstat`; reads 1024-byte chunks, feeds custom MD5 (`0x419900` init / `0x41a50c` update / `0x41a64c` final), updates display progress via `0x404c30`; builds 32-char lowercase hex (`snprintf("%02x")`) and `strcmp` with the config MD5 string. Exact case-sensitive equality; read/open/stat errors fail. Returns boolean.
   - No signature/certificate verification exists anywhere in this path (observed; matches earlier findings).
   - File existence before MD5 uses `0x406100` → `access(path, R_OK=4)`.

## 6. Flash-write order, partition selection, and dangerous hooks

### 6.1 Root hook (highest-impact)
Before `0x406700` is called, thread `0x407e14`:
- copies 0x24 bytes from `0x422250` = `"/mnt/autoupdate/autoupdate/recovery"` onto stack (`0x407f74–0x407fb0`);
- calls `0x406100(path)` (`access(path, R_OK)`); if true (`v0 != 0`) calls `system(path)` at `0x407fc4` (observed).
- This runs as root from the mounted ISO, **before** any UPDATE.TXT/VERSION.TXT check, before name/date/MD5, and before the version status bits are touched. `system()` return value is ignored. Stock ISOs contain no `recovery` file; a crafted ISO with an executable `recovery` file is arbitrary root code execution (exec permission caveat above).

### 6.2 Per-part update sequence in `0x406700`
For every present part the pattern is: path = `<handler+0x80>/<file_path>`; existence via `0x406100`; MD5 via `0x4061c4`; partition lookup via flash manager method `+0x28` (`0x40e248`) using the block’s `name=`; then erase via method `+0x18` (`0x410164`) and write via method `+0x10` (`0x40e758`). Calls are unrolled in fixed order. `FUN_00405670` drops caches (`echo 3 > /proc/sys/vm/drop_caches` + `sync`) between parts.

| Order | Block / presence check | Checks before write | Actions (addresses) |
|---|---|---|---|
| 1 | bootloader: `+0x2fd` at `0x406b24` | access `0x406b44`, MD5 `0x406b60` (error bit 4) | mtd lookup `0x406c34` (load at `0x406c24`) on `name` at `+0x1fe`; log; erase `0x406c9c`; write `0x406cb4`; error bit 4 |
| 2 | kernel: `+0x23fd` at `0x406ce0` | access `0x406cfc`, MD5 `0x406d20` (error bit 0x10) | mtd lookup `0x406d40` (load at `0x406d38`) on `name` at `+0x22fe`; erase `0x406da8`; write `0x406dc0`; error bit 0x10 |
| 3 | splash: `+0x44fd` at `0x406dec` | access `0x406e08`, MD5 `0x406e24` (bit 0x40) | mtd lookup `0x406ea0` on `name` at `+0x43fe`; erase `0x406f08`; write `0x406f20`; bit 0x40 |
| 4 | rootfs: `+0x65fd` at `0x406f48` | access `0x406f70`; if `full_upgrade` (`+0x65fe`) is 0: require `/mnt/rootfs` mounted (`0x4052f0`), then MD5 (bit 0x100), then `system("tar -xvf %s -C /mnt/rootfs")`; if full: unmount `/mnt/rootfs` via `0x405870` at `0x406fdc`, then MD5 `0x406ffc` (bit 0x100) | full: mtd lookup `0x40701c` on `name` `+0x64fe`, erase `0x407034`, write `0x40704c`; partial: tar into `/mnt/rootfs`; error bit 0x100 |
| 5 | userfs: `+0x86fe` at `0x40707c` | access `0x4070b0`; MD5 `0x4061c4(path,+0x9700,0)` at `0x4070d0` (bit 0x400); then if `full_upgrade` (`+0x86ff`) is 0: require `/mnt/mtdblock` mounted, `system("tar -xvf %s -C /mnt/mtdblock")`; else unmount `/mnt/mtdblock` (`0x405870`) then mtd lookup on `name` `+0x85ff`, erase, write | error bit 0x400; no userfs block → returns 1 (success) |

- Error status bitmask at handler `+0xe8` maps to thread messages (`0x407fe0–0x408458`): `0x1` download configure, `0x2` parse configure, `0x8` download bootloader, `0x4` upgrade bootloader, `0x20` download kernel, `0x10` upgrade kernel, `0x80` download splash, `0x40` upgrade splash, `0x200` download rootfs, `0x100` upgrade rootfs, `0x800` download userfs, `0x400` upgrade userfs. MD5/mtd/erase/write failures set the “upgrade” bit for that part (observed).
- Return handling in thread: `0x406700` returning 1 (`0x407fd8`) jumps to `0x408468` → `FUN_00406540(1)` (success log, sleep 3, sync, sleep 3, `reboot(0x1234567)` at `0x4065f8`). Returning 0 logs bits, sleeps 1, then `FUN_00406540(0)` (failure path, also sleeps/syncs/reboots with the same `0x1234567`). After a failed `reboot` call the code loops logging `"Should not come here..."` every second (`0x406600–0x406654`).
- Consequence (observed): kernel is written before rootfs MD5 is checked; with a bad rootfs MD5 the new kernel stays flashed while old rootfs remains (and recoveryd reboots). More generally earlier parts are not rolled back if any later part fails; for full rootfs/userfs the UBI writer can detach/rewrite the partition before later failures.

### 6.3 Flash manager details relevant to risk (observed)
- `get_mtd_info_by_name @ 0x40e248`: linear `strcmp` of requested name against cached `mtd_info.name` (offset `+0x51`) for each cached MTD device; exact string, no allow-list, no name-vs-block-type validation.
- `erase @ 0x410164`: calls `0x40e6dc` which maps current target name `"rootfs"` or `"data"` to `"ubifs"` via table at `0x43bb20` (`{"rootfs","ubifs"}`, `{"data","ubifs"}`). For `"ubifs"` (`0xd3`) it returns 0 immediately at `0x4101f8` (no raw erase). All other names (kernel, uboot, logo, recovery, splash, etc.) take the MTD erase path (ioctl MEMERASE loop; open `/dev/mtdN`).
- `write @ 0x40e758`: if target name maps to ubifs (`rootfs`/`data`), branches at `0x40e83c` to `0x40f3d0` → `0x41298c` (with `0x411548`), which builds a UBI volume config in memory (`[<name>-volume] mode=ubi image=<path> vol_id=0 vol_type=dynamic vol_name=<name>`; strings at `0x43bbcc` etc), detaches MTD from UBI via `/dev/ubi_ctrl`, scans and writes a new UBI image with `libmtd` (`0x40e500` loads mtd info; `0x41298c` is an embedded ubinize-style writer). For other names it takes the raw MTD writer path: logs `"Image %lld bytes, NAND page %d bytes, OOB area %d bytes, device size %lld bytes"` (`0x40f088`), rejects oversized images at `0x40f0d8` (`"Input file does not fit into device"`), then erases/writes blocks. Because erase precedes write in `0x406700`, an oversized/invalid image causes a raw partition to be erased before the write rejects it (observed code order; failure consequence inferred).
- `rootfs={full_upgrade=no}` and `userfs={full_upgrade=no}` require existing mountpoints `/mnt/rootfs` / `/mnt/mtdblock` and extract an attacker-supplied tar archive with busybox `tar -xvf %s -C %s` via `system()` as root; `file_path` is shell-interpolated without quoting, so a crafted UPDATE.TXT can also command-inject via `;`/substitution in `file_path` (observed command construction; depends on shell metacharacters and file path passing access/MD5). This is a second root-code path even before considering raw partition writes.
- `fstab`/init in the ramdisk attempts `mount -t yaffs /dev/mtdblock4 /mnt/rootfs` and mtdblock5 → `/mnt/mtdblock`; stock mtd4/mtd5 are UBI, so partial rootfs/userfs updates likely fail unless those mountpoints are otherwise mounted (inferred; stock UPDATE.TXT uses `full_upgrade=yes`).

## 7. Confidence and open questions

High confidence (observed instruction/data paths): extraction chain and hashes; config file names and parser grammar/layout; product-name strcmp; kernel version-date check algorithm and `2020-06-30` threshold; MD5 implementation use; flash part order; presence/selection of bootloader/splash/rootfs/userfs hooks; `name=` → arbitrary mtd lookup; root `recovery` hook via `system()`; netlink filters and mount candidate order; reboot paths and 600 s alarm.

Inferred / needs hardware or dynamic confirmation:
- Whether `/dev/sa-config` exists in the recovery ramdisk at runtime (devtmpfs/mdev); if not, the observed error paths bypass name/date checks and proceed to flash.
- Exact ISO mount name mapping for lowercase `update.txt`/`version.txt` and whether stock ISO modes let an ISO-root `recovery` file be executable under `system()`; crafted ISO mode `0755` should be executable.
- Kernel `sscanf` failure handling in `sa_recovery_version_ok` (unchecked return; stack variables uninitialised) and whether a malformed `ver` can pass/fail unpredictably.
- Behaviour of the UBI writer on a live/corrupt/mounted mtd4/mtd5, power loss during UBI rewrite, and whether any unit's recovery image differs from this Jun 30 2020 build (only this mtd3 analyzed).
- Whether recoveryd receives a uevent when the SD card is already inserted before it binds netlink; mdev hotplug timing race.
- The purpose/initial value of the `/dev/sa-config` ioctl `0xffff00f1` string used as the first mount candidate (not set by any code in recoveryd; may be an update filename stored by the kernel/other component; initial value unknown).
- Whether the network fallback server `194.169.2.59:8008` is reachable/relevant on this hardware (static code only; not tested).
- The embedded display library/progress-bar functions (`0x401f00`–`0x405e00`) and `FUN_00406540` reboot magic `0x1234567` semantics were only inspected as far as needed for update/reboot flow; not fully reversed (low relevance to updater decisions).
