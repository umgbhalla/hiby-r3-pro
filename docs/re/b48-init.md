# b48-init: init scripts (rcS/S92/S99) and the updater-loop mechanism

Role: `b48-init`. Date: 2027-01-01. Static analysis only: no device, adb, USB, network, or firmware execution. Inputs were the extracted 2.2 rootfs `firmware/firmware/v2.2-mirror-extracted/` (cross-checked against `firmware/firmware/v1.1-extracted/` and `v1.2-extracted/`), this unit's `dumps/2027-01-01-stock/mtd0-uboot.bin`, the reconstructed kernel ELF `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`, and the public Saber-2022 UART log `third_party/hw/rockbox/boot_log.txt` (used only where noted).

Labels: **observed** = read from a file/disassembly; **inferred** = conclusion from evidence not directly tested; **unknown** = not established. Confidence is High/Medium/Low.

## Summary

1. Stock boot order is U-Boot → kernel → `init=/linuxrc` (BusyBox) → `/etc/init.d/rcS` → `S10…S99` → `/etc/inittab` respawns a root shell on the serial console. `S92` backgrounds the player; `S99` is the last script and clears the boot mark.
2. `rcS` checks the exit status **only of non-`.sh` S-scripts** and exits 1 at the first non-zero one, so `S92` and `S99` can be skipped. `*.sh` scripts (only `S91_early_mount.sh`) are sourced in a subshell and their status is ignored.
3. `S92` runs `/ui_data/player` if it is a regular file, otherwise `/usr/bin/hiby_player.sh`. The hook bypasses the reboot wrapper and does **not** start `adbd`, but `S92` still returns 0, so a crashing custom player does **not** itself skip `S99`/cause the updater loop.
4. The stock wrapper `hiby_player.sh` ends with `sleep 1; reboot`; exit/crash of `hiby_player` reboots the unit. `/usr/bin/batd` is absent from 2.2, so the batd branch is dead in stock 2.2.
5. `adbd` is not started at boot by stock 2.2. `K90adb` is not in the `S??*` glob. It is started at runtime by `hiby_player` (test mode, 10 taps on About) or manually via the `/etc/profile` aliases `adbon`/`adboff`.
6. Watchdog/reset mark: U-Boot arms CPM scratch low16 `0xa1a1` (`0xb0000034`) before a normal boot; `/proc/jz/reset/reset` write `clear` clears it (S99, and also S39 before a factory-reset reboot); U-Boot treats either `0x1a1a` or `0xa1a1` as recovery mode. A skipped S99 leaves `0xa1a1` in place, and the next warm reset boots recovery, which re-flashes an SD `r3pro.upt` if present — the plausible updater-loop mechanism.
7. Rootfs is mounted rw from the kernel command line; `rcS`'s `mount -o remount,rw /` runs before `/proc` exists (and `/etc/mtab → /proc/mounts`), so that remount attempts are mtab-dependent; `mount -a` then mounts `/proc`, `/sys`, `/dev` (tmpfs) and `/tmp` (tmpfs). Every stock boot writes NAND via `/etc/random-seed`.
8. Factory reset is `S39_recovery`: if `/data/recovery_all` exists, it runs `recovery_all.sh` (preserving `usrlocal_media.db` only when the content is not exactly `recovery_all`), clears the watchdog mark, and reboots. It wipes `/data` contents (not dotfiles) and some rootfs Bluetooth/dbus state; `/ui_data` and the rest of the rootfs are untouched.

---

## 1. Boot order and script invocation

### 1.1 From reset to userspace

| Stage | What happens | Evidence | Label |
|---|---|---|---|
| 1 | Boot ROM → SPL in mtd0 (`06 05 04 03 02 55 aa 55` at mtd0 offset 0) → U-Boot (`U-Boot 2013.07 (Dec 12 2020 …)` in this unit's mtd0) | `dumps/2027-01-01-stock/mtd0-uboot.bin` strings at 0x2c7d/0x50c98; `strings`; `docs/research/firmware.md` §4 | observed |
| 2 | U-Boot chooses normal vs recovery: boot mode function `0x80101de4` returns 2 for recovery, 1 for normal; caller `0x80101eb8` sets `bootargs`/`bootcmd` and prints `Mod:   Recovery boot mode.` or `Mod:   Normal boot mode.` | U-Boot disasm, functions `0x80101de4`, `0x80101eb8`; strings in mtd0 at file offsets 0x475c4 (recovery) / 0x47624 (normal). Mapping used: U-Boot proper file offset 0x6000 = vaddr `0x80100000` (so vaddr = file_off + `0x800fa000`) | observed |
| 3 | Recovery boot reads mtd3: `sfcnand read 0x900000 0x500000 0x80600000 ;bootm 0x80600000` (`0x801415e8`); normal boot reads mtd2: `sfcnand read 0x300000 0x400000 0x80600000 ;bootm 0x80600000` (`0x80141640`) | U-Boot strings; same results in `docs/research/verify-b.md` | observed |
| 4 | Normal boot: before reading the kernel U-Boot writes `0xa1a1` to CPM scratch `0xb0000034` and prints `set KERNEL WATCHDOG SIGNATURE` | U-Boot function `0x80101cbc`; boot log lines 51–56 | observed |
| 5 | Kernel mounts rootfs (UBIFS, mtd4) with `rw` from cmdline, runs `/linuxrc` → BusyBox init, reads `/etc/inittab` | `/etc/inittab`; kernel cmdline in boot log line 91; `/linuxrc` is an ELF copy of BusyBox | observed |
| 6 | `::sysinit:/etc/init.d/rcS`; then `::respawn:-/bin/sh` (serial root shell, no login) | `etc/inittab` lines 17, 22 | observed |
| 7 | `rcS` runs `S10mdev`, `S15boot.sysctl`, `S20urandom`, `S30_mount_userdata`, `S39_recovery`, `S40bt_init`, `S50sys_server`, `S91_early_mount.sh`, `S92_03_start_music_player`, `S99__99__end` in lexical order | `etc/init.d/rcS:20-42`; directory listing; 1.1/1.2/2.2 scripts identical (diff) | observed |
| 8 | `S92` starts the player (hook or wrapper) in background; `S99` creates `/tmp/start.ok` and writes `clear` to `/proc/jz/reset/reset` | `S92:6-16`, `S99:10-13` | observed |

**Caveat on the public UART log.** `third_party/hw/rockbox/boot_log.txt` is **not** stock 2.2's rootfs: its `S99` has at least 40 lines and refers to `/mnt/sd_0/key_settings.conf` (boot log line 635), while stock 2.2 `S99` is 25 lines; it also shows `Starting network...` and `Starting adb...` at boot (lines 478–480), which the 2.2 scripts cannot produce (`K40network`/`K90adb` do not match `S??*`). Use that log for U-Boot ordering, kernel messages (`clear SIGNATURE`, line 495) and mount ordering (line 452), not as evidence for the 2.2 init script set. Confidence in the mismatch: High (observed text diff); the log's firmware version is unknown.

### 1.2 All 2.2 init scripts and their success behaviour

`rcS` glob is `/etc/init.d/S??*`, sorted. Directory contents in 2.2 (also 1.1/1.2 except `Khid` and `K90adb`'s `functions` line):

| Script | Kind | `start` behaviour / last status | Can stop rcS before S99? |
|---|---|---|---|
| `S10mdev` | non-.sh | writes `/proc/sys/kernel/hotplug`, runs `/sbin/mdev -s`; exits with `mdev` status (`exit $?`) | **Yes** if `mdev -s` fails (or `/proc` missing) |
| `S15boot.sysctl` | non-.sh | `sysctl -e -p /etc/sysctl.conf` if present; then `echo end`, exit 0 | No (echo resets 0) |
| `S20urandom` | non-.sh | loads `/etc/random-seed`, then deletes and rewrites 512 bytes to `/etc/random-seed` on the rootfs; exit status 0 on success | No |
| `S30_mount_userdata` | non-.sh | if `/dev/ubi1_0` absent: `ubimkvol /dev/ubi1 -m -N data_vol`; mkdir `/data`; `mount -t ubifs ubi1_0 /data`; `cat /proc/mounts | grep ubi0`; then `echo end`, exit 0 | No (mount failure ignored; echo returns 0) |
| `S39_recovery` | non-.sh | if `/data/recovery_all` exists: runs `recovery_all.sh`, `echo clear > /proc/jz/reset/reset`, `reboot`, then `exit 1`; otherwise `echo end`, exit 0 | Only on the factory-reset path, after clearing and rebooting |
| `S40bt_init` | non-.sh | `/usr/bin/bt_init &`, exit 0 | No |
| `S50sys_server` | non-.sh | `rm -rf /mnt/*`, `/usr/bin/sys_server &`, exit 0 | No |
| `S91_early_mount.sh` | sourced `.sh` | `rmdir /mnt/sd_0`, `sync`, `/usr/bin/early_mount` in a subshell with `set start`; exit status **not checked** | No (even if it exits non-zero) |
| `S92_03_start_music_player` | non-.sh | selects `/ui_data/player` or `/usr/bin/hiby_player.sh`, launches it in background `( $PL01 & )`, then `echo end`; exit 0 | No normally (echo 0); would require string-level modification |
| `S99__99__end` | non-.sh | `mkdir -p /tmp`, `echo > /tmp/start.ok`, `echo clear > /proc/jz/reset/reset`, `echo end`; exit 0 | It is the script that gets skipped if rcS exits early |

Not run at boot: `K40network`, `K90adb`, `Khid`, `N0101logging` (K/N prefixed), `rcK` (only from inittab shutdown, `etc/inittab:28`). `rcK` runs `$i stop` for `S??*` in reverse order (`rcK:7-26`); it does not check statuses; stop actions of S92/S99 only echo and remove `/tmp/start.ok`.

---

## 2. rcS exit-code handling (exact semantics)

`etc/init.d/rcS:20-42`:

```sh
for i in /etc/init.d/S??* ;do
    [ ! -f "$i" ] && continue
    case "$i" in
        *.sh)
            (
            trap - INT QUIT TSTP
            set start
            . $i
            )
            ;;
        *)
            $i start
            if [ "$?" != "0" ]; then
                exit 1
            fi
            ;;
    esac
done
```

| Claim | Evidence | Label / confidence |
|---|---|---|
| `*.sh` scripts are sourced in a subshell; rcS never inspects their status, and an `exit` in one only leaves the subshell | `rcS:26-33` | observed / High |
| Non-`.sh` scripts are forked as `$i start`; a non-zero return exits rcS with 1 immediately | `rcS:34-39` | observed / High |
| A non-executable script in the glob yields shell status 126, also causing `exit 1` (mode-dependent hazard for repacked rootfs) | shell semantics + `rcS:36-38`; extracted tree modes are unreliable (`firmware.md` §5) | inferred / High |
| `S99` is last lexically, so any early rcS exit skips the watchdog clear, `/tmp/start.ok`, and therefore the `/tmp/start.ok` + `/tmp/set.use_new_path` PATH setup in `etc/profile:71` | `rcS:20`; listing; `S99:10-13`; `etc/profile:68-78` | observed / High |
| `S91_early_mount.sh` failure cannot break rcS; `S10mdev` failure can; S30/S39/S92/S99 normal paths end in `echo`/background (`0`) | script bodies above | observed / High |
| BusyBox init still continues to the `respawn` shell even when `sysinit` rcS exits 1 (no `S92`/`S99`) | `/etc/inittab:17,22`; BusyBox init semantics | inferred / Medium (not tested on device) |
| `rcS` ignores errors of its own mount commands (no `set -e`; first commands unchecked) | `rcS:8-14` | observed / High |

---

## 3. `/ui_data/player` hook (`S92_03_start_music_player`)

`S92:6-16,28`:

```sh
PL01=/ui_data/player
[ -f ${PL01} ] || PL01=/usr/bin/hiby_player.sh
...
    [ -f $PL01 ] && ( $PL01 & ) || echo " file <$PL01> don't exist."
...
exit $?
```

| Claim | Evidence | Label / confidence |
|---|---|---|
| If `/ui_data/player` is a regular file (or symlink to one), S92 runs it instead of `hiby_player.sh`; otherwise stock wrapper | `S92:6-7,13`; identical in 1.1/1.2/2.2 (diff) | observed / High |
| Check is `-f` only: executable bit is not checked, and there is no fallback if the binary is broken/non-executable/missing interpreter | `S92:13`; no `-x`, no retry | observed / High |
| Launched in a background subshell `( $PL01 & )`; S92 returns `echo` status 0 regardless of the custom player's fate | `S92:13-15,28` | observed / High |
| Hook bypasses `hiby_player.sh`, so it bypasses the `sleep 1; reboot` wrapper | `S92:13` vs `hiby_player.sh:12-14` | observed / High |
| Hook does not start `adbd`; stock player is the only boot-time path known to start it via test mode | no `K90adb`/`adbserver` in S92 or rcS; `K90adb` not in `S??*`; hiby_player strings at 0x536a08/0x536a24 | observed / High |
| `/ui_data` does not exist in stock 2.2 (`ls`); creating it and the file writes the rootfs UBIFS (NAND) | rootfs listing; `S92` path; rootfs mounted rw | observed / High |
| Factory reset does not remove `/ui_data/player` (only `/data` content and selected Bluetooth/dbus paths are removed); a stock `.upt` reflash overwrites the rootfs and removes it | `S39_recovery`; `recovery_all.sh`; `.upt` updates rootfs per `verify-b` | observed / High |
| A broken custom player leaves no UI and no adb, but **does not** itself skip S99 or trigger the updater loop; the unit stays running with the serial console root shell (`::respawn:-/bin/sh`) and no player | `S92` returns 0; `S99` runs; `inittab:22` | inferred / High |
| Recovery from a broken custom player: Volume+ with stock `.upt`, or UART shell / adb if started by the custom player | U-Boot recovery key code §6; `verify-b` | inferred / High |
| Recommended hook safety: fallback to `/usr/bin/hiby_player.sh` after repeated failures and start adb itself during development | engineering advice based on above | inferred |

`S92 stop` only prints `Stopping… OK`; it does not kill the player (`S92:17-20`). Killing the stock player alone lets the wrapper's `reboot` fire; killing the wrapper first is required to stop the player without reboot.

---

## 4. Reboot wrapper (`/usr/bin/hiby_player.sh`)

`usr/bin/hiby_player.sh` (identical in 1.1, 1.2, 2.2):

```sh
killall    hiby_player    &>/dev/null
killall -9 hiby_player    &>/dev/null
if [ -f "/usr/bin/batd" ]; then
killall    batd    &>/dev/null
killall -9 batd    &>/dev/null
/usr/bin/batd -v -s -t5 -o /mnt/sd_0/batlog.txt &
fi
/usr/bin/hiby_player
sleep 1
reboot
```

| Claim | Evidence | Label / confidence |
|---|---|---|
| Wrapper kills any existing player, starts `/usr/bin/hiby_player`, sleeps 1 s, then `reboot` unconditionally when the player exits (normal exit, crash, or kill) | `hiby_player.sh:3-14` | observed / High |
| `/usr/bin/batd` is **absent** in stock 2.2; the batd branch does nothing | `ls usr/bin/batd` → missing; `firmware.md` mentions batd conditionally | observed / High |
| Killing only `hiby_player` causes the wrapper to reboot the unit after 1 s; the wrapper (`hiby_player.sh`) must be killed first | script flow | observed / High |
| Because S99 has already cleared the CPM signature before the player starts, a normal wrapper `reboot` goes to normal boot (kernel reboot sets `0x3535`, which U-Boot treats as non-recovery; see §6) | `S92`/`S99` ordering; kernel `jz_wdt_restart`; U-Boot `0x80101de4` | inferred / High |
| Under `/ui_data/player`, exiting does nothing (no reboot); S92 has already returned 0 | `S92:13`; no wrapper | observed / High |

---

## 5. adb startup

| Claim | Evidence | Label / confidence |
|---|---|---|
| `K90adb` is not run by rcS: filenames must match `S??*`; `K90adb` starts with `K` | `rcS:20`; `etc/init.d/K90adb`; `docs/research/verify-b.md` #14 | observed / High |
| No other stock init script invokes `K90adb` or `adbserver.sh` | grep of all `etc/init.d/*`; only `hiby_player` strings and `/etc/profile:63-64` aliases | observed / High |
| `K90adb start` configures `/sys/class/android_usb/android0`: `enable=0`, `idVendor=18d1`, `idProduct=d002`, `functions=adb`, `enable=1`, `cd -`, then `/sbin/adbserver.sh &` | `K90adb:9-16` | observed / High |
| `adbserver.sh` loops `/sbin/adbd; sleep 1` forever after killing old adbd; `K90adb stop` runs `/sbin/kill_adbserver.sh &` which killalls `adbserver.sh` and `adbd` | `sbin/adbserver.sh`; `sbin/kill_adbserver.sh`; `K90adb:18-20` | observed / High |
| `hiby_player` toggles test mode by running `system("/etc/init.d/K90adb start")` / `stop`; strings at file offsets 0x536a08/0x536a24 (vaddr 0x536a08 etc; p42 reports tap handler 0x4ff220 → 0x46d9e0, call at 0x46da40 area) | `strings -t x hiby_player`; trochia #171 | observed / High (handler details cross-ref p42) |
| `/etc/profile` defines `adbon='/etc/init.d/K90adb start'`, `adboff='/etc/init.d/K90adb stop'`, so UART shell users can start/stop adb | `etc/profile:63-64` | observed / High |
| In 1.1/1.2 K90adb used `echo mass_storage,adb > functions`; 2.2 changed to `echo adb > functions` | diff 1.1/1.2 vs 2.2 `K90adb` | observed / High |
| `early_mount` contains USB manager code with `system("/sbin/adbserver.sh &")` (in `usb_mgr_set_functions`, around `0x404110`) and legacy `mass_storage,adb` string, but its `main`/boot path only handles mount/SD and does not call it at boot; it is reachable through runtime mount/USB manager commands | `usr/bin/early_mount` symbols/strings/disasm; boot log does not show adb on stock 2.2 scripts | observed for code; inferred for no-boot-call / Medium |
| The public UART log showing `Starting adb...` at boot belongs to another firmware rootfs (see §1 caveat), not stock 2.2 | boot log lines 480/483, 635 vs 2.2 scripts | observed / High |

---

## 6. S99 watchdog clear and the updater-loop mechanism

### 6.1 S99 and S39 clear calls

`S99__99__end:10-13`:

```sh
mkdir -p /tmp
echo   > /tmp/start.ok
echo clear > /proc/jz/reset/reset
echo "Starting $0 : end "
```

`S39_recovery:22-24` (factory-reset path only):

```sh
echo clear > /proc/jz/reset/reset
reboot
exit 1
```

S99 is the normal-boot clear site; S39 is an additional clear site before its forced reboot (it runs **before** S99, while the U-Boot `0xa1a1` mark is still present). `/tmp/start.ok` is consumed only by `etc/profile:71` together with the alias-created `/tmp/set.use_new_path` to add `/etc/md_*` directories to `PATH`; those dirs do not exist in stock 2.2.

### 6.2 Kernel side: `/proc/jz/reset/reset`

The proc node is created in `wdt_probe` (`0x800132ec`): `jz_proc_mkdir("reset")` then `jz_proc_create_data` entries with file operations:

| Node | fops (vaddr) | Evidence |
|---|---|---|
| `/proc/jz/reset/reset` | `reset_show` `0x80012838`, `reset_write` `0x80012bf4` | ops at file offset 0x698840 = vaddr `0x80698840`: `[0x80012838, 0x80012bf4, …]`; string "reset" at `0x8066bed8` |
| `wdt_control` | `wdt_control_show` `0x800127fc`, `wdt_control_write` `0x800128c0` | ops at `0x8069884c` |
| `wdt_time` | `wdt_time_show` `0x800127d4`, `wdt_time_write` `0x80012740` | ops at `0x80698858` |

`reset_show` (`0x80012838`) prints the four command names using the pointer table at `0x8055c1b0` (strings at `0x80613974 "wdt"`, `0x80613978 "hibernate"`, `0x80642014 "recovery"`, `0x8066c770 "clear"`) with format `"%s\t"` and a trailing newline: output `wdt\thibernate\trecovery\tclear\t\n`. `reset_write` (`0x80012bf4`) matches the input against those four strings by comparing only `strlen(command)` leading bytes (so trailing `\n` or extra characters after the command are accepted), returns `-EINVAL` (-22) for no match, disables local IRQs, and dispatches:

| Command | Kernel action | Evidence | Label |
|---|---|---|---|
| `recovery` | `jz_wdt_restart("recovery")` (`0x80012a80`): sets CPM scratch `0xb0000034` low16 = `0x1a1a` using unlock `0x5a5a` at `0xb0000038`, prints `set RECOVERY_SIGNATURE\n` (`0x80613880`), programs watchdog (`wdt_start_count(4)` at `0x80012670`), then busy-loops printing `check wdt.\n` (`0x80613898`) until watchdog resets | `reset_write` branch at `0x80013298→0x80013214`; `jz_wdt_restart` `0x80012b2c-0x80012b58`, `0x80012bd0-0x80012bf0` | observed / High |
| `clear` | Reads `0xb0000034` low16; if zero returns. Otherwise prints `clear SIGNATURE\n` (`0x806138e0`), writes `0x5a5a` to `0xb0000038`, clears low16 of `0xb0000034` (keeps high half), delays 100 µs, writes 0 to `0xb0000038`, loops until low16 reads 0 | `reset_write` `0x8001325c-0x80013288`; boot log line 495 confirms kernel printk `[6.261851] clear SIGNATURE` | observed / High |
| `wdt` | Calls `jz_wdt_restart(NULL)`: if scratch low16 is `0xa1a1` or `0x3535`, leaves it and starts watchdog; otherwise writes `0x3535` (unlock `0x5a5a`, then `0xa5a5`), then starts watchdog and loops printing `check wdt.` | `reset_write` `0x8001321c` (a0=0); `jz_wdt_restart` `0x80012b68-0x80012bc0` | observed / High |
| `hibernate` | Enters hardware hibernate/reset sequence at `0x80012c98` using registers at base+`0x10003004…0x1000303c` (different block from CPM scratch; detailed by k22) | `reset_write` index 1 falls through `0x800132a4-0x800132c4` to `0x80012c98` | observed / Medium (scope of this report is dispatch; k22 covers hibernate) |

`jz_wdt_restart` is also installed as the kernel restart callback: `reset_init` (`0x806ea910`) stores `jz_wdt_restart` (`0x80012a80`) into `0x807523a8` (machine restart pointer, used by `machine_restart` `0x8001dec0`) and `jz_hibernate` (`0x800134b4`) into `0x807523a0` (power-off pointer). Thus a normal `reboot`/BusyBox `reboot` reaches `jz_wdt_restart(cmd)`; with no command string (NULL) it writes `0x3535` if the scratch is neither `0xa1a1` nor `0x3535`. Confidence: High for code paths; Medium that BusyBox `reboot` passes NULL/cmd so the `0x3535` path is taken (standard `reboot()` syscall semantics).

Signature low16 in CPM scratch `0xb0000034` (physical 0x10000034; kernel reaches it via `base + 0x10000034` with `base = 0xa0000000` KSEG1 mapping, inferred from effective address matching U-Boot's absolute `0xb0000034`):

| Value | Set by | Meaning in U-Boot boot mode `0x80101de4` |
|---|---|---|
| `0x1a1a` | Kernel `/proc/jz/reset/reset` write `recovery` (e.g., `hiby_player` string `echo recovery > /proc/jz/reset/reset` at hiby_player file offset 0x536594) | Recovery boot (calls helper `0x80101bdc` which caches value and clears hardware mark with `clear SIGNATURE`, prints `uboot:set recovery signature`, returns 2) |
| `0xa1a1` | U-Boot normal boot (`0x80101cbc`) just before reading the kernel; also U-Boot's pre-boot mark | Recovery boot (helper clears mark, prints `uboot:set kernel watchdog signature`, returns 2) |
| `0x3535` | Kernel `jz_wdt_restart(NULL)` on normal reboot when mark is not `0xa1a1` | **Normal** (not treated as recovery; U-Boot later overwrites to `0xa1a1` in `0x80101cbc`) |
| `0` / other | Cleared by `/proc/jz/reset/reset` `clear` (S99/S39), U-Boot helper on recovery boot, or initial boot | Check ADC key (ch7 ≤ 100 → recovery, prints `uboot:recovery key(adc) press`); otherwise normal (returns 1) |

### 6.3 U-Boot side (corrected mapping and addresses)

Important disassembly note: mtd0 is a single flash image; the U-Boot-proper code/data mapping is vaddr = file_offset + `0x800fa000` (equivalently, the U-Boot-proper region starts at file offset 0x6000 and is linked at `0x80100000`; this offset is inferred from GOT pointers: file 0x54090 stores `0x80100000`/string base `0x80140000`, and function pointers such as `0x80101de4` match code at file 0x7de4). Disassembling the whole 512 KiB file at base `0x80100000` without this offset gives addresses 0x6000 too high; with the mapping, the boot-mode function is at vaddr **`0x80101de4`**, matching `verify-b`. The strings are in the block pointed to by GOT slot at file 0x54090 (value `0x80140000`), and offsets map as: +0x14fc `clear SIGNATURE`, +0x1510 `set KERNEL WATCHDOG SIGNATURE`, +0x1530 `uboot:set recovery signature`, +0x1550 `uboot:set kernel watchdog signature`, +0x1578 `uboot:recovery key(adc) press`, +0x15c4 `Mod:   Recovery boot mode.`, +0x1624 `Mod:   Normal boot mode.`, +0x15e8/+0x1640 recovery/normal bootcmds.

| Function | Evidence | Behaviour | Label |
|---|---|---|---|
| `0x80101b88` ADC check | calls function pointer GOT[-0x7efc(gp)] with a0=7, &value; returns 1 iff call succeeded and `0 <= value < 0x65` (100) | Volume+ on ADC ch7 at boot selects recovery | observed / High |
| `0x80101bdc(sig)` mark helper | if arg is 0x1a1a or 0xa1a1 stores it in RAM at GOT[-0x7fa4]-0x41e0; reads 0xb0000034; if nonzero prints `clear SIGNATURE` and clears low16 with unlock `0x5a5a`/`0xa5a5` loop; returns 1 when cleared | Consumes and clears a pending hardware mark at boot | observed / High |
| `0x80101de4` boot-mode decision | reads scratch low16; if 0x1a1a → helper, print `uboot:set recovery signature`, return 2; else if 0xa1a1 → helper, print `uboot:set kernel watchdog signature`, return 2; else ADC check → print key message, return 2; else return 1 | 2 = recovery, 1 = normal | observed / High |
| `0x80101eb8` caller | if result == 2 sets `bootargs` to `console=ttyS2,115200n8 mem=32M@0x0 ip=off` and `bootcmd` to the 0x900000/5 MiB recovery command, prints `Mod: Recovery boot mode.`; else sets normal bootcmd (`0x300000`/4 MiB), prints `Mod: Normal boot mode.` | Selects recovery kernel vs normal kernel | observed / High |
| `0x80101cbc` arm mark | reads cached/hardware signature; if cached is 0x1a1a/0xa1a1 sets target 0; else checks ADC key (key pressed → target 0, otherwise target `0xa1a1`); if hw != target prints `set KERNEL WATCHDOG SIGNATURE` and writes target to `0xb0000034` with unlock loop | On a normal boot writes `0xa1a1` before kernel read | observed / High (ordering also shown in boot log lines 51–56) |

### 6.4 The loop mechanism (end-to-end)

Observed pieces: U-Boot arms `0xa1a1` on every normal boot; only `/proc/jz/reset/reset` write `clear` disarms it (S99 normally, S39 before factory-reset reboot); U-Boot treats `0xa1a1` as recovery at the next reset; rcS exits early on any non-zero non-`.sh` S-script, skipping S99; recovery boot loads mtd3 and (from `verify-b`, `recovery.md`, b47 scope) `recoveryd` auto-flashes `/mnt/sd_0/r3pro.upt` if present, with name/date/MD5 checks and kernel written before rootfs MD5 check; the flash then reboots.

Inferred failure chain (high-level plausible cause of the "Updater V1.1" / SD-reflash loop; **not tested on hardware**, confidence Medium):

1. A repacked/new rootfs has an init script that returns non-zero before S99 (e.g., a non-executable `S??` file → 126; `S10mdev` failure; a custom script; or rootfs/kernel mismatch).
2. `rcS` exits 1 before S99; U-Boot's `0xa1a1` mark remains in CPM scratch.
3. Any warm reset/reboot of the unit while the mark is present (including an explicit `reboot` if signature is still `0xa1a1`: kernel `jz_wdt_restart(NULL)` deliberately leaves `0xa1a1` intact) boots U-Boot recovery, not normal Linux.
4. If the SD card still contains `r3pro.upt`, recoveryd re-flashes kernel/rootfs and reboots; the freshly flashed rootfs repeats step 1, so the card/SD updater appears to loop.
5. Removing the `.upt` from the card (or booting without the card) breaks the auto-reflash loop; fixing any failing init script so every non-`.sh` script returns 0, keeping S99, and keeping executable modes prevents it. For custom builds also avoid relying on BusyBox' non-checked `.sh` semantics.

Caveats/open questions:
- Whether CPM scratch survives a full power-off (battery removal / 10 s power hold) vs only warm resets is unknown (also open in `verify-b`). A cold power loss may clear `0xa1a1` and avoid recovery.
- Whether the SD updater loop needs a reset or whether recoveryd itself resets after a failed/flash cycle: mtd3 recoveryd detail is in b47/`verify-b`; not re-derived here.
- U-Boot helper `0x80101bdc` clears the hardware mark while booting recovery; whether U-Boot's second-stage `0x80101cbc` re-arms `0xa1a1` when booting the recovery kernel depends on the cached recovery signature / key state (we see target 0 if cached was `0x1a1a`/`0xa1a1`; label inferred). This affects whether recovery itself can loop on reset before flashing finishes.
- Custom rootfs missing `/etc/init.d/S99` or using an `.sh` script that returns non-zero will not be caught by rcS (status ignored), but `.sh` scripts can still leave the mark if they run before S99? No — rcS continues after a failed `.sh`, so S99 still runs; only hard hangs/kernel crashes before S99 leave the mark.

---

## 7. Mount / rw behaviour

| Claim | Evidence | Label / confidence |
|---|---|---|
| Kernel cmdline in boot log ends with `rw` and root is UBIFS (`ubi.mtd=4 root=ubi0:rootfs ubi.mtd=5 rootfstype=ubifs … rw`); root mounts rw (`ubi0:rootfs / ubifs rw,relatime 0 0`) | boot log lines 91, 473; `/etc/fstab`; `docs/research/firmware.md` §5 | observed / High |
| `rcS:8` runs `/bin/mount -o remount,rw /` **before** `/proc` is mounted; `/etc/mtab` is a symlink to `/proc/mounts`, so this remount can fail with `mount: can't read '/proc/mounts': No such file or directory` | `rcS:8`, `etc/mtab -> /proc/mounts`; boot log line 452 (from other-firmware rootfs, but same rcS idiom) | observed for files; inferred that line 452 is this command (Medium-High) |
| `rcS:9` `/bin/mount -a` uses `/etc/fstab`: proc on `/proc`, sysfs on `/sys`, tmpfs `mode=1777` on `/dev`, tmpfs on `/tmp` | `rcS:9`; `etc/fstab:4-8`; boot log shows `/proc/mounts` present later and `/sys`/`/dev` working | observed / High |
| Then `rcS:10-13` creates/mounts `/dev/pts` (devpts) and `/dev/shm` (tmpfs); `/dev` is tmpfs, so device nodes are populated by `S10mdev` (`mdev -s`) and `/proc/sys/kernel/hotplug` | `rcS:10-13`; `S10mdev:9-10`; `etc/fstab:7` | observed / High |
| `S10mdev` runs before `/proc`? No: mount -a precedes loop; if mount -a fails, S10mdev's write to `/proc/sys/kernel/hotplug` fails and its `mdev -s` status controls rcS early exit | `rcS:9,20-38`; `S10mdev:9-10` | observed / High |
| `S20urandom` rewrites `/etc/random-seed` (512 B) on the rw rootfs every boot; stock `/etc/random-seed` exists (512 B). This is a NAND write on every normal boot | `S20urandom:20-33`; rootfs file listing; `verify-b` #21 | observed / High |
| `S30_mount_userdata` creates UBI volume `data_vol` on `/dev/ubi1` if `/dev/ubi1_0` is missing, then mounts `ubi1_0 /data`; failures do not fail rcS; boot log shows UBIFS recovery and mount of `ubi1:data_vol` | `S30:13-26`; boot log lines 464–474 | observed / High |
| `S50sys_server` does `rm -rf /mnt/*` and starts `/usr/bin/sys_server &`; `S91_early_mount.sh` does `rmdir /mnt/sd_0; sync; /usr/bin/early_mount`; `early_mount` main waits for SD/UDISK and mounts via mount service (boot log: `mount /dev/mmcblk0 -> /mnt/sd_0 success`) | `S50:10-11`; `S91:8-10`; `early_mount` strings/main; boot log lines 483–493 | observed / High |
| `/mnt`, `/mnt/sd_0`, `/ui_data` are directories on the rw rootfs; `/data` is the mtd5 UBIFS mountpoint (rootfs also contains `data/btmac.txt` underneath the mountpoint) | rootfs tree; `S30`; `S92` | observed / High |
| `/tmp` is tmpfs from fstab, so `/tmp/start.ok`, `/tmp/set.use_new_path`, `/var/run` sockets (`var/run -> tmp` → `/tmp`) and `/var/log` are RAM-backed | `etc/fstab:8`; `var` symlinks; `rcS:9` | observed / High |

Practical consequence: stock 2.2 is **not** truly read-only at boot even before S92 — rootfs remount is attempted, `/etc/random-seed` is rewritten, UBI data volume may be created/mounted, and mounting `/dev`/`/tmp` tmpfs changes the mount table. For custom images keep the kernel cmdline `rw` (or mount `/proc` before remounting `/`); do not rely on rcS line 8 to make root rw.

---

## 8. Factory reset

Trigger file: `/data/recovery_all` (checked by `S39_recovery:12`; `[ -f ]`, so must be a regular file).

| Step | Evidence | Label / confidence |
|---|---|---|
| `S39` runs early in rcS (before S40/S50/S91/S92/S99) and only acts if `/data/recovery_all` exists | `rcS:20`; `S39:6,12` | observed / High |
| Reads file content via `recovery_mode=$(cat /data/recovery_all)` (command substitution strips trailing newline); if exactly `recovery_all` runs `/usr/bin/recovery_all.sh` with no argument; any other content (e.g., `recovery_data`) runs `/usr/bin/recovery_all.sh 1` | `S39:14-20`; `hiby_player` strings at 0x536650/0x536678 (`echo recovery_all > /data/recovery_all`, `echo recovery_data > /data/recovery_all`); p42 reports restore dialog confirm calls these and then `reboot` | observed / High |
| `recovery_all.sh` always removes `/var/lib/bluetooth`, `/var/lib/dbus`, `/usr/var` (rootfs paths; only existing ones are removed) | `recovery_all.sh:3-6`; rootfs has `/var/lib/*`; `/usr/var` absent | observed / High |
| It saves `/data/factory_mode_c2` and `/data/factory_mode_c3` to `/usr/resource/` before wipe if present, then restores them from `/usr/resource` to `/data/` afterwards; comment says special to SMSL_DP5 project; neither file is in stock `/usr/resource` | `recovery_all.sh:8-18,35-46`; `ls usr/resource` no factory_mode files | observed / High |
| `recovery_all.sh 1` (any content except exact `recovery_all`): iterates `ls /data/` (no `-a`) and deletes every entry except `usrlocal_media.db`; dotfiles are preserved, whitespace in names splits | `recovery_all.sh:22-30` | observed / High |
| No-arg branch (content exactly `recovery_all`): `rm -rf /data/*`; removes all non-hidden entries including `usrlocal_media.db`; dotfiles and `/data` mountpoint remain | `recovery_all.sh:31-33` | observed / High |
| `if [ $1 = 1 ]` is unquoted; with no argument the test is malformed, but the `if` is false and the `else` branch (`rm -rf /data/*`) still executes (shell traces/error may appear on stderr) | `recovery_all.sh:22` | inferred / Medium (BusyBox test edge case not executed) |
| After cleanup, `S39` writes `clear` to `/proc/jz/reset/reset`, runs `reboot`, then `exit 1` | `S39:22-24`; kernel clear semantics §6.2 | observed / High |
| The pre-reboot clear is required because S39 runs before S99 while U-Boot's `0xa1a1` mark is still armed; without it the factory-reset reboot would enter U-Boot recovery/updater | §6; `S39` ordering | inferred / High |
| Factory reset does **not** touch `/ui_data/player`, rootfs files outside `/var/lib/{bluetooth,dbus}` and `/usr/var`, `/etc/random-seed`, or the `/data` filesystem itself (no reformat; only file deletion). Hidden files in `/data` survive | `S39`; `recovery_all.sh`; `S92`; rootfs layout | observed / High |
| The UI writes `/data/recovery_all` and calls `reboot`; that reboot is a normal reboot (S99 already cleared the mark earlier if boot completed) → U-Boot normal → S39 performs cleanup and reboots again; final boot normal | `hiby_player` strings; p42 tap/dialog handler report; §6 kernel reboot path | inferred / High |
| Never create `/data/recovery_all` during development unless a factory reset is intended; a file left in `/data` triggers deletion on next boot | script logic | observed |

---

## 9. Quick answers / corrections to earlier research

- **Correction/extension to `verify-b` #3 (updater loop):** "only S99 clears" is true for normal boot, but **S39 also clears** on the factory-reset path before its reboot. The failure mode still requires S99/S39 to be skipped (e.g., rcS early exit before S39/S99) for `0xa1a1` to remain.
- **Correction to "S99 is skipped if any script fails":** only non-`.sh` scripts are checked; `S91_early_mount.sh` is sourced and exempt. `S10mdev` and custom non-`.sh` scripts matter.
- **Correction/nuance to `/ui_data/player` hazard:** a broken custom player does **not** skip S99 or cause the updater loop, because S92 backgrounds it and returns 0; it leaves no UI and no adb, but the UART shell remains. Only stock `.upt`/Vol+ is needed if the custom player doesn't start adb; UART shell is an alternative.
- **New detail:** kernel reboot (`jz_wdt_restart(NULL)`) writes `0x3535` when the mark is cleared; U-Boot treats `0x3535` as normal and overwrites it with `0xa1a1`. When the mark is `0xa1a1`, kernel reboot leaves `0xa1a1`, so an explicit `reboot` after an early rcS failure also enters recovery.
- **Mount nuance:** rcS's `mount -o remount,rw /` occurs before `/proc` exists; root is rw from the kernel cmdline. `mount -a` is what mounts proc/sys/dev/tmp. `S20urandom` writes rootfs on every boot.
- **Boot log provenance:** the public Rockbox boot log is from a different rootfs (not stock 2.2 scripts); do not cite its boot-time adb/network or S99 key_settings lines as 2.2 behavior.
- **adb in 2.2:** not started at boot; K90adb not in rcS glob; only player test mode / profile aliases / runtime `early_mount` USB manager.

## 10. Open questions

1. Does CPM scratch `0xb0000034` survive a cold power-off/battery disconnect (vs warm reset / 10 s power hold)? This decides whether an early rcS failure can trigger recovery on a cold boot or only on a warm reset/reboot.
2. Exact busybox `[ $1 = 1 ]` behavior for empty `$1` in `recovery_all.sh` (the else branch is almost certainly taken, but stderr text may differ).
3. Whether U-Boot's boot-mode helper clears the mark, then the later `0x80101cbc` re-arms `0xa1a1` when booting the recovery kernel depending on ADC-key timing; affects whether recovery itself can repeatedly re-enter recovery before recoveryd finishes.
4. Does `machine_restart` pass NULL or the user cmd pointer to `jz_wdt_restart` for BusyBox `reboot` (we assume NULL; code inspection of sys_reboot/kernel_restart would close this; the `0x3535` write path is observed for the NULL case).
5. File modes/ownership of `etc/init.d/*` in the real UBI were not recoverable from the extracted tree; stock scripts clearly must be executable for non-`.sh` invocation, but exact modes on a real unit are unverified here.
6. Whether `early_mount`'s `usb_mgr_set_functions` path is ever called by `sys_server` at boot on 2.2 (no init script calls it; runtime USB/mount commands may reach it; out of scope for this report).
7. Which exact firmware version produced `third_party/hw/rockbox/boot_log.txt` (kernel Jan 13 2023, extra init scripts) — relevant only as a hint for other revisions' init layout.

## 11. Artifacts / reproducible references

- Rootfs scripts: `firmware/firmware/v2.2-mirror-extracted/etc/init.d/{rcS,S10mdev,S15boot.sysctl,S20urandom,S30_mount_userdata,S39_recovery,S40bt_init,S50sys_server,S91_early_mount.sh,S92_03_start_music_player,S99__99__end,rcK,K90adb,K40network,Khid,N0101logging}`, `etc/inittab`, `etc/fstab`, `etc/profile`, `usr/bin/hiby_player.sh`, `usr/bin/recovery_all.sh`, `sbin/adbserver.sh`, `sbin/kill_adbserver.sh`, `sbin/adbd`, `usr/bin/hiby_player`.
- Diffs: relevant scripts in `v1.1-extracted`, `v1.2-extracted`, `v2.2-mirror-extracted` are byte-identical for rcS, S39, S92, S99, S30, S91, inittab, profile, hiby_player.sh; `K90adb` differs only `mass_storage,adb` (1.1/1.2) vs `adb` (2.2); 2.2 adds `Khid`; S40bt_init differs only commented `bt_aptx_init`.
- U-Boot: `dumps/2027-01-01-stock/mtd0-uboot.bin`; relevant vaddrs `0x80101b88` (ADC ch7 <0x65), `0x80101bdc` (consume/clear scratch, cache), `0x80101de4` (boot-mode), `0x80101eb8` (caller/print/bootcmd), `0x80101cbc` (arm `0xa1a1`); string block base `0x80140000` from GOT slot `0x8014e090` (file 0x54090); U-Boot proper file offset 0x6000 ↔ vaddr `0x80100000`.
- Kernel: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`: `reset_write` `0x80012bf4`, `reset_show` `0x80012838`, `jz_wdt_restart` `0x80012a80`, `wdt_start_count` `0x80012670`, `wdt_probe` `0x800132ec`, `reset_init` `0x806ea910`, `machine_restart` `0x8001dec0`, proc command table `0x8055c1b0`, strings `0x80613854` (`%s\t`), `0x80613880`, `0x80613898`, `0x806138e0`, `0x806138bc`; ops table `0x80698840`.
- Public UART log (other rootfs caution): `third_party/hw/rockbox/boot_log.txt` lines 51–56 (U-Boot mode/signature), 91 (cmdline), 452 (mount error), 495 (`clear SIGNATURE`), 464–474 (data mount).
- Scratch files used only for decoding: `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/b48-init/{elfstr.py,reset_write.clean.txt,uboot_watchdog.txt,uboot_correct.txt}`.
