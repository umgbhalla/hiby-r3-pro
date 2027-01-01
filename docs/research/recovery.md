# Recovery and read-only first contact: HiBy R3 Pro

Role: recovery. Date: 2027-01-01. No device was accessed for this report. Everything here comes from public sources and static inspection of firmware files.

## 1. Short answer

- **Everyday recovery exists and has been used.** Put a stock "r3pro.upt" in the SD root, hold Volume + and press Power. It rewrites kernel and rootfs only.
- **There is a deeper recovery path in mask ROM.** The X1000E boot ROM appears as USB **a108:1000**. Hold **Previous**, not Next. We do not have a verified flashing package for this model, so treat this path as emergency access, not as a ready restore.
- **A root shell looks reachable without flashing.** Stock firmware 2.2 has the "tap About 10 times" switch that starts adbd. Found by disassembly; not yet tried on this device.
- **A full NAND read is realistic over adb from a Mac.** A dump or restore through the boot ROM from macOS is not ready to use today.
- **No signing was found.** Updates carry MD5 sums only. The one bootloader dump available has an empty secure-boot key area.
- **Gate for any flashing:** own dumps of mtd0 to mtd3 saved and hashed, stock .upt in hand, and Volume + recovery seen to start on this unit.

Labels: **observed** = I inspected the artifact. **documented** = a source states it. **inferred** = reasoning. **unknown** = not established.

## 2. Revisions and what the evidence covers

| Revision | DAC | Evidence used here |
|---|---|---|
| Original R3 Pro | dual CS43131 | HiBy Chinese manual and spec; shared firmware 2.2 |
| R3 Pro Saber (2020) | dual ES9218P | HiBy Saber manual and spec; shared firmware 2.2 |
| R3 Pro Saber 2022 | dual ES9219C | Rockbox topic 54867: UART log, mtd0 dump, board photos |

One v2.2 image is stated to serve all three (documented, Rockbox topic 54867 reply 1). **Older packages are not interchangeable by assumption**: the hw role found a Reddit report that v1.9 was for the 2022 model only and v1.7 for non-2022 units. Identify the unit before choosing any file.

## 3. Buttons and modes

Viewed from the front. Right side, top to bottom: Power, LED, Previous, Play/Pause, Next. Left side: Volume +, Volume -.

| Action from fully off | Result | Evidence |
|---|---|---|
| Power 2 s | Normal boot | documented, HiBy manuals, original and Saber |
| Power held 10 s or more | Hardware reset | documented, same |
| **Volume + and Power** | Forced upgrade. **Starts writing automatically if a .upt is found** | documented, same; also leftover.engineering and Rockbox topic |
| **Previous and power/USB** | "Burn mode", the boot ROM USB mode | documented, same; electrical evidence below |

Manual sources: [original](https://guide.hiby.com/docs/products/audio_player/hiby_r3pro/guide/), [Saber](https://guide.hiby.com/en/docs/products/audio_player/hiby_r3pro_saber/guide/).

### Conflict: Previous or Next for USB boot

The Rockbox author says Power + Forward on a Saber 2022, and a 4pda post repeats that (relayed by the community role, not tested by its author). I rate **Previous** as correct, with high confidence:

1. HiBy's manuals for the original and Saber both say Previous. [leftover.engineering](https://leftover.engineering/hiby-r3.html) says "song back (top)".
2. The Saber 2022 GPIO listing in the same Rockbox topic shows "gpio-60 (prev key)". GPIO 60 is port B bit 28. The X1000 data sheet names that pin **BOOT_SEL0**, and BOOT_SEL1=1 with BOOT_SEL0=0 selects USB boot.
3. In the same topic Next is an ADC key ("adc_key"), so it is not wired to a boot-select pin.
4. The [HiBy R2](https://lp0.ink/hiby-r2-doom.html), also X1000-based, gives a108:1000 with Previous. This is a different model, so supporting evidence only.

HiBy's newer R1 and R3 II (X1600E) use Next and USB ID a108:eaef. Do not copy their instructions.

## 4. Recovery layers

### 4.1 SD-card upgrade mode

- The file is named **r3pro.upt** and sits in the SD root. The string "/mnt/sd_0/r3pro.upt" is in hiby_player 2.2 (observed).
- The package is an ISO9660 image. Its UPDATE.TXT lists uimage.bin and system.ubi with MD5 sums (observed, v2.2 and v1.7).
- U-Boot handles the choice. For recovery it reads 5 MiB at NAND 0x900000 and boots that kernel; for normal boot it reads 4 MiB at 0x300000 (observed, disassembly of the Saber 2022 mtd0 dump).
- A bad kernel or rootfs should therefore leave recovery intact, as long as mtd0 and mtd3 are intact (inferred).
- Real case: an R3 Pro Saber on 2.2 boot-looped after a repacked update and was recovered with the stock file ([issue 7](https://github.com/SuperTaiyaki/hiby-firmware-tools/issues/7), relayed by the community role).
- U-Boot also has an automatic path. Before a normal boot it stores a "kernel watchdog" mark in a register that should survive a warm reset. The last init script clears it. If the unit resets before that, the next boot goes to recovery (observed code; behaviour inferred). It will not catch a player that crashes later, because the mark is already cleared.

**Known exception: some units shipped without a working recovery partition.** HiBy staff describe it in a [Reddit reply](https://www.reddit.com/r/Hiby/comments/1sa6m6b/hiby_r3_pro_saber_stuck_on_14_firmware/) about a Saber stuck on 1.4. The symptom is that an update reboots straight back to the player. Such units need the boot ROM tool. **Check mtd3 on this unit before relying on SD recovery.**

### 4.2 Boot ROM USB mode

- IDs **a108:1000**. Six vendor requests: get CPU info, set address, set length, flush caches, start stage 1, start stage 2 (documented, X1000 Programming Manual 27.5).
- It is in mask ROM, so flash writes cannot remove it. Rockbox says the same ([IngenicX1000](https://rockbox.org/wiki/IngenicX1000)).
- The manual also says a failed flash boot falls through to SD and then to USB boot (sections 27.7, 27.8). A wiped bootloader should therefore appear as a108:1000 by itself (documented for the chip, untested on this model). A bootloader that is valid but broken would still need the Previous key.
- The screen stays black. Rockbox advises holding the key while plugging in USB, and holding Power 10 s first to be sure the unit is off.

Tools:

| Tool | macOS on Apple Silicon | R3 Pro status |
|---|---|---|
| Rockbox utils/ingenic_tools/usbboot | C and libusb; should build natively (inferred, not built) | Has an x1000 profile. Talks to ROM and RAM. Has no NAND command |
| Rockbox jztool | Same | No R3 Pro target |
| Ingenic USB Cloner 2.5.x | No macOS build found; Windows and Ubuntu builds exist | Supports X1000. Changelog 2.5.45 adds reading flash to a file. Needs a board config we do not have |
| thingino-dfu, ingenic-flash-tool | macOS supported | X1000 is not in the supported lists |

HiBy's 2.2 download reportedly contained Cloner files, but that Google Drive link returned 404 (community role). **Ask HiBy support for the R3 Pro recovery package before any flashing.** An X1600 package from the R1 or R3 II must never be used.

### 4.3 UART console

- **Pads:** GND, Rx, Tx at the board edge beside the battery + wire, on board "R3-PRO-V3.0 20191230" (observed in the Rockbox author's labelled photo, Saber 2022). Other revisions unknown.
- **Settings:** ttyS2, 115200 8n1. The kernel command line says "console=ttyS2,115200n8" (observed, boot log and U-Boot).
- **Shell:** inittab runs "::respawn:-/bin/sh" under the comment "no login" (observed, 2.2 rootfs). That should be an open root shell (inferred).
- **U-Boot prompt:** bootdelay is 0. On the HiBy R2 the author could not interrupt autoboot. Assume no prompt.
- **Level:** unknown. Measure first; expect 3.3 V or lower, never 5 V. Do not connect the adapter's VCC.
- It requires opening the unit next to a live battery, so it is not for session 1.

### 4.4 adb

Observed by disassembling stock 2.2 /usr/bin/hiby_player:

- The widget "about_dev_tv_title" counts 10 taps, shows "Test mode turn on", and runs "/etc/init.d/K90adb start". Ten more taps turn it off.
- The title is at x=52, y=35 on the 360x480 screen. The Back button covers x 0 to 80, so tap the title **right of x=80**.
- Ten taps on the logo or build date open another page, "hiby_staff". Back out of it.
- When test mode turns on, the handler also runs "cp /data/usrlocal_media.db /mnt/sd_0/" if the SD path is accessible. **Remove the SD card first** and the copy should be skipped.
- K90adb sets USB 18d1:d002 and starts adbd. The stock adbd imports no setuid call, so the shell should be root (inferred).
- K90adb is not run at boot, so adb should be off again after a restart (inferred).
- Applies to 2.2. Older versions are unknown: leftover.engineering added its own adb to 1.5 and 1.7.

The **Dock** USB mode only selects the adb USB function as 18d1:0d02. Alone it may show a device with no working shell. Changing USB mode is probably saved to NAND, so leave it for later.

The rootfs also contains sshd and an authorized_keys file with one RSA key that is not ours. No init script starts sshd (observed). Remove the key and the shared host keys from any custom build.

## 5. USB identities to expect

| Mode | VID:PID | Function | Evidence |
|---|---|---|---|
| USB DAC | 32bb:0004 | uac_sa,hid | observed in hiby_player 2.2; an [Audirvana log](https://community.audirvana.com/t/multi-device-management/34403) shows R3PRO with this ID |
| Storage | 32bb:0101 | mass storage | observed in hiby_player 2.2 |
| Dock | 18d1:0d02 | adb function | observed in hiby_player 2.2 |
| Test mode | 18d1:d002 | adb with adbd | observed in K90adb |
| Boot ROM | a108:1000 | vendor-specific, bulk 1 IN/OUT | documented |
| Upgrade mode | unknown | HiBy R2 showed no USB device | inferred |
| Off or charging | probably nothing | charging only | inferred |

**If the Mac shows nothing:** make sure the player is fully booted, try a known data cable, then a USB-A to C cable or hub. The HiBy R2 author found it would not power on through C-to-C once its battery was removed. That is a weak hint for this model. macOS may also ask to allow the accessory.

## 6. NAND map, dump and restore

From the Saber 2022 boot log (observed). Older revisions must be confirmed from their own /proc/mtd.

| Dev | Range | Size | Name | Updated by v2.2 .upt |
|---|---|---|---|---|
| mtd0 | 0x0000000-0x0080000 | 512 KiB | uboot | no |
| mtd1 | 0x0080000-0x0300000 | 2.5 MiB | logo | no |
| mtd2 | 0x0300000-0x0900000 | 6 MiB | kernel | **yes** |
| mtd3 | 0x0900000-0x1000000 | 7 MiB | recovery | no |
| mtd4 | 0x1000000-0x5000000 | 64 MiB | rootfs (UBI) | **yes** |
| mtd5 | 0x5000000-0x8000000 | 48 MiB | data (UBI) | no |

NAND: 128 MiB, 2048-byte pages, 128 KiB blocks, 64-byte OOB. The Saber 2022 uses GD5F1GQ5UEYIG.

| Job | From macOS now? | Notes |
|---|---|---|
| Read all partitions over adb | **Realistic** | The R2 author states /dev/mtd* can be pulled. Stock 2.2 also has nanddump |
| Byte-perfect restorable clone | No | mtd4 and mtd5 are mounted read-write while read. Bad blocks and OOB need care. Good as an archive, not as a raw restore |
| Restore kernel and rootfs | **Yes**, by stock .upt on SD | Writes flash |
| Restore mtd0 or mtd3 from Linux | Possible in principle with nandwrite | One mistake on mtd0 leaves only the boot ROM path |
| Read NAND through the boot ROM | Not off the shelf | Needs RAM init and a NAND reader for this board, or Cloner on x86 Windows/Linux |

On the R2, its author found the uboot partition held only the first-stage loader. The Saber 2022 dump does contain full U-Boot strings. Check the dump for "U-Boot 2013.07" before calling it complete.

## 7. Signing and secure boot

- **Updates:** MD5 only in UPDATE.TXT. Modified packages have installed on R3 Pro and Saber. No signature file was found in the v2.2 package. The recovery image itself has not been inspected, so "no signature check" is inferred.
- **Boot:** in the Saber 2022 dump, bytes 0x200 to 0x7ff, where Rockbox says the security key sits, are all zero (observed). This suggests secure boot is off. The actual eFuse bit SECBOOT_EN has not been read on any R3 Pro.
- **Kernel:** U-Boot loads a legacy uImage and checks its checksum (observed in the boot log). That is not a signature.
- **OTA:** HiBy serves these files over plain HTTP. Record SHA-256 and compare several sources.

v2.2 mirror SHA-256: 266ccc235564ccc84f6d67d9529a6ee62b67ef677e7b7162570a6712433ce1f2. It is from a GitHub mirror; compare it with the HiBy OTA copy before use.

## 8. What could brick it

| Failure | Severity | Way back | Prevention |
|---|---|---|---|
| Bad player or rootfs | Low | Volume + with stock .upt | Keep the stock player as fallback |
| Bad kernel | Low to medium | Same | Do not change the kernel at first |
| Recovery partition missing or damaged, then a bad update | **High** | Boot ROM tool and a package we lack | Dump and check mtd3 first |
| Writing mtd0, or a bootloader for another NAND or board | **High** | Boot ROM only | Never write mtd0 or mtd3 |
| Wrong model or revision package | **High** | Depends on what was written | Identify first; use only matching r3pro files |
| Power loss while updating | Medium | Volume + again | Battery above 50 %, do not touch |
| Wrong permissions in a repacked rootfs | Medium | Volume + with stock | Repack with correct ownership |
| Full or worn UBI, heavy logging | Medium | Reflash rootfs | Log to RAM or SD |
| Bad PMIC (AXP202) or eFuse writes | **Possibly permanent** | None certain | Never write I2C, devmem or eFuse |
| Opening the unit: battery short, torn flex | Permanent | Hardware repair | Defer UART |

HiBy's v1.7 package contains a 354,964-byte UBOOT.BIN, but its UPDATE.TXT does not list it (observed). v2.2 has none. Do not add a bootloader entry to any package.

The manual sets "recovery_all" flags in /data for factory reset. Never create /data/recovery_all.

---

## 9. Runbook: session 1, read-only

**Goal:** identify the unit, get a shell, save facts and a backup to the Mac. Nothing is sent to the device except read commands.

**Honest limit:** a normal boot already writes a little. Stock rcS remounts the root read-write and updates a random seed. "Read-only" here means **we add no deliberate writes**.

Tags: **[R]** reads only. **[H]** writes on the Mac only. **[RAM]** changes device state until restart. **[W]** writes to the device or card: **not in session 1**.

### Stop at once if

- The unit gets hot, smells, swells or shows a charging fault.
- The screen shows "Updater", "Upgrading" or "Insert TF". Do not pull power while a progress bar is moving.
- USB shows **a108:1000** unexpectedly. Send nothing. Hold Power 10 s and boot normally.
- The model is not R3PRO, or the SoC is not X1000/X1000E. X1600, R3 II or R3 Pro II means this runbook does not apply.
- /proc/mtd differs from section 6. Save it and stop before any dump.
- Any command asks to erase, format, repair, remount or update. On macOS always choose **Eject** or **Ignore**, never Initialize.
- The shell is not root, or the device resets twice.
- mtd3 is blank or does not start with 27 05 19 56. Record it; **all flashing is then blocked**.

### Phase 0: prepare

1. [R] Photograph front, back, left side and ports. Note "Saber" text and the logo style.
2. [R] Power on normally. Photograph Settings > About. Note firmware version, model and USB mode. Hide serial and MAC in anything shared.
3. Check the battery is above 50 %.
4. Power off and **remove the SD card**. Boot again without it.
5. [H] Get Google's official platform-tools zip into an ignored folder and use that adb by full path. adb is not installed on this Mac.
6. [H] Create the record folder. It is git-ignored:

~~~sh
S=/Users/zeus/hub/hiby-r3-pro/dumps/session-01
mkdir -p "$S" && cd "$S"
ADB=/path/to/platform-tools/adb
~~~

### Phase 1: USB before test mode

[R] Run once unplugged and once plugged in, with the player fully booted:

~~~sh
system_profiler SPUSBHostDataType > usb-before.txt
ioreg -p IOUSB -l -w0            > ioreg-before.txt
# plug in, wait 10 s
system_profiler SPUSBHostDataType > usb-after.txt
ioreg -p IOUSB -l -w0            > ioreg-after.txt
diff usb-before.txt usb-after.txt
diskutil list                    > disks.txt
~~~

Expect 32bb:0101 (storage) or 32bb:0004 (DAC). With no card, no disk should appear. Record VID, PID, strings, speed and current. Nothing at all: see section 5.

### Phase 2: turn on adb

1. Confirm the SD card is out.
2. [RAM] Settings > About. Tap the title "About" 10 times, right of the Back button. Expect "Test mode turn on".
3. [H] Check:

~~~sh
system_profiler SPUSBHostDataType > usb-adb.txt   # expect 18d1:d002
"$ADB" devices -l
"$ADB" shell id                                   # expect uid=0
~~~

If nothing appears: replug once, then try another cable. Do not change USB mode in this session, because that is probably saved [W]. Do not run adb root, remount, install, push, sync, sideload or reboot.

### Phase 3: read facts

[R] on the device, [H] on the Mac:

~~~sh
r(){ n=$1; shift; "$ADB" shell "$*" > "$n.txt" 2>&1; }
r uname     'uname -a; cat /proc/version'
r cpuinfo   'cat /proc/cpuinfo'
r cmdline   'cat /proc/cmdline'           # holds serial and MACs: keep private
r mem       'cat /proc/meminfo; free; df'
r mtd       'cat /proc/mtd; ls -l /dev/mtd*'
r partitions 'cat /proc/partitions'
r mounts    'cat /proc/mounts'
r modules   'cat /proc/modules; ls /lib/modules'
r devices   'cat /proc/devices; cat /proc/interrupts; cat /proc/iomem'
r fb        'for f in name modes mode virtual_size bits_per_pixel stride; do echo $f; cat /sys/class/graphics/fb0/$f; done'
r input     'cat /proc/bus/input/devices; ls -l /dev/input'
r asound    'cat /proc/asound/cards; cat /proc/asound/devices; cat /proc/asound/pcm; ls -l /dev/snd'
r mixer     'amixer -c 0 contents'
r i2c       'for f in /sys/bus/i2c/devices/*/name; do echo $f; cat $f; done'
r power     'for f in /sys/class/power_supply/*/uevent; do echo $f; cat $f; done'
r usb       'for f in idVendor idProduct functions enable state; do echo $f; cat /sys/class/android_usb/android0/$f; done'
r ps        'ps'
r init      'cat /etc/inittab; ls -l /etc/init.d'
r dmesg     'dmesg'
~~~

Check first: Hardware/system type, MTD table, kernel build date, touch driver, and the DAC lines in dmesg. "cs43131" that probes cleanly means the original. "es9218" means a Saber. "DAC is es9218" or "DAC is es9219" separates the 2020 and 2022 Sabers, but the hw role found it may be logged only after playback, so its absence proves nothing.

**Do not touch:** /proc/jz/reset, eFuse nodes, devmem, i2cset, debugfs register files, any "echo ... >", fb ioctls, mixer changes, flash_erase, nandwrite, ubi* tools, mount, or killing hiby_player (its wrapper reboots the unit).

### Phase 4: backup by reading

Only if /proc/mtd matches section 6 and the battery is above 50 %. Prefer the read-only nodes ("mtd0ro" and so on). If they do not exist, a pull of the plain node is still a read. **Double-check every command says pull, never push.**

~~~sh
mkdir -p nand
for i in 0 1 2 3; do "$ADB" pull /dev/mtd${i}ro nand/mtd$i.a.bin; done
for i in 0 1 2 3; do "$ADB" pull /dev/mtd${i}ro nand/mtd$i.b.bin; done
shasum -a 256 nand/*.bin | tee nand/SHA256SUMS
stat -f '%z %N' nand/*.bin
~~~

Accept when copies a and b match and sizes are 524288, 2621440, 6291456 and 7340032. Then check on the Mac:

~~~sh
xxd -l 16 nand/mtd0.a.bin      # expect 06 05 04 03 02 55 aa 55
strings nand/mtd0.a.bin | grep 'U-Boot 2013'
xxd -l 64 nand/mtd2.a.bin      # expect 27 05 19 56
xxd -l 64 nand/mtd3.a.bin      # expect 27 05 19 56: recovery exists
~~~

Then, as an archive only, pull mtd4 (67108864 bytes) and mtd5 (50331648 bytes) once each. They are live, so two copies may differ. mtd5 can hold Wi-Fi passwords and account tokens: **never publish it**.

If a pull stops with an I/O error, record the offset and stop. Do not retry with erase or repair tools.

### Phase 5: finish

1. [RAM] Tap the About title 10 times again: "Test mode turn off".
2. [H] "$ADB" kill-server. Unplug. Power off from the button and boot once to confirm the player is normal.
3. [H] Copy the folder to a second disk. Share only redacted text.

### Record sheet

Variant and photos; firmware version and build date; each VID:PID; adb yes/no and uid; kernel string; MTD table; NAND ID from dmesg; DAC driver; touch driver; fb geometry; dump hashes; whether mtd3 is valid; anything unexpected.

## 10. Later sessions: everything that writes

Each needs a separate decision by the owner.

| Step | Writes | Needed before it |
|---|---|---|
| Boot ROM visit: hold Previous while plugging in, check for a108:1000 | No flash write; sends nothing | Session 1 done |
| usbboot --cpu x1000 --cpuinfo | No; one ROM query, expect "X1000" | Tool built from reviewed source |
| usbboot stage1/stage2 | RAM only if the code is safe; **code could write NAND** | Reviewed loader |
| Change USB mode | [W] settings | Session 1 done |
| Use storage mode with a card on macOS | [W] card: macOS adds hidden files | Spare card |
| adb push to /tmp | [RAM] | Dumps saved |
| adb push elsewhere | [W] | Dumps saved |
| Volume + with **no** .upt on the card | Probably none; proves recovery starts. Leave with Power 10 s | Valid mtd3 |
| Volume + with stock .upt | **[W] kernel and rootfs** | Matching file, hash checked, battery above 50 % |
| Custom .upt | **[W]** | Stock recovery proven on this unit |
| nandwrite, Cloner, U-Boot commands | **[W] high risk** | Not planned |

## 11. Sources I could not read

- Head-Fi R3 Pro thread pages 63, 64, 96, 137 and 141: bot check, and no archive copy for those tried. Only search snippets were seen. Page 96 mentions holding the previous-track button while plugging in.
- HiBy's Cloner package for R3 Pro: not obtained.
- The recovery partition image: not in any package seen, so its checks are unverified.
- Jepl4r/sonix-player: repository not found at that address; a Tartarus6 copy exists.

## 12. Main artifacts

- UART log and mtd0 dump, Saber 2022: third_party/hw/rockbox/ (from [Rockbox topic 54867](https://www.rockbox.org/forums/index.php?topic=54867.0)). The log holds another owner's serial and MAC: do not publish it.
- UART pad photo: third_party/hw/photos/p/Internal photo/main_board_top_side_UART.JPG
- Firmware 2.2: firmware/firmware/schrodienieur-v2.2-mirror/; my rootfs extraction: third_party/recovery/fw/root/
- v1.7 parts from HiBy OTA: firmware/recovery/v1.7/parts/
- X1000 manuals: third_party/hw/datasheets/. Boot select and USB boot: Programming Manual chapter 27. eFuse: chapter 18.
- Rockbox source inspected at commit ec6bc3929ee6ce5305385844922139621de66a4e.
- hiby_player 2.2 addresses: adb tap handler 0x4ff220, adb start/stop 0x46d9e0, USB mode select 0x46dda0.
