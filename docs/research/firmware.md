# firmware: HiBy R3 Pro stock firmware, container and root filesystem

Role: firmware. Date: 2027-01-01. Static inspection only; nothing was executed and the device was not used.

Labels: **observed** (I inspected the artifact), **documented** (a source states it), **inferred**, **unknown**.
Revisions: **Orig** = R3 Pro 2019 (CS43131), **S20** = R3 Pro Saber (ES9218P), **S22** = R3 Pro Saber 2022 (ES9219C). The mapping comes from the hw role.

Paths starting `firmware/` are under /Users/zeus/hub/hiby-r3-pro/. `V22` = `firmware/firmware/v2.2-mirror-extracted`.

## 1. Bottom line

- HiBy still serves stock R3 Pro images from its OTA host. There is one product folder, "HiBy R3PRO", and one image name, `r3pro`. I found no separate Saber or 2022 folder.
- Use **2.2** (build 2023-02-07) as the base. It is the newest version I found, and its kernel drives all three DAC families.
- **Do not downgrade.** Kernels 1.1 and 1.2 have no ES9218 driver. 1.7 has ES9218 but no ES9219 string. ES9219 handling is present in 2.0 and 2.2.
- The update is a plain ISO9660 with a kernel, a rootfs and an MD5 for each. I found no signature field. The program that applies it is in the recovery partition, which no image contains, so its exact checks are **unknown** to me.
- Replacing the UI needs no kernel change and no binary patch: the boot script runs `/ui_data/player` instead of the stock player if that file exists.
- adbd, a passwordless root console and sshd are all in the stock image. Only the console starts by itself.

## 2. What was obtained

Base URL: `http://ota.hiby.com:8080/hiby_ota/upload/version/HiBy%20R3PRO/<locale>/<version>/r3pro.upt` (plain HTTP). The pattern came from a Reddit post (https://reddit.com/r/Hiby/comments/11fu3z7) and a Head-Fi search snippet; `http://ota.hiby.com:8080/hiby_ota/app/ota/getOtaInfo` is hardcoded in hiby_player.

| Version | Locale | Size (bytes) | Build time | U-Boot in ISO | What I hold |
|---|---|---|---|---|---|
| 1.0 | zh-cn | 50,679,808 | 2019-10-16 22:48 | yes | directory and MD5 list |
| 1.1 | zh-cn | 50,552,832 | 2019-11-23 15:47 | yes | full image (mirror), MD5 verified |
| 1.2 | en-us | 50,806,784 | 2019-12-23 11:02 | yes | full image (mirror), MD5 verified |
| 1.3 | zh-cn | 50,927,616 | 2020-04-21 19:18 | yes | directory |
| 1.4 | en-us | 51,580,928 | 2020-07-14 17:07 | yes | directory |
| 1.5 | en-us | 51,709,952 | 2020-12-12 11:40 | yes | directory |
| 1.6 | en-us | 51,077,120 | 2021-06-28 14:23 | yes | directory |
| 1.7 | en-us | 54,251,520 | 2021-12-03 17:56 | yes | directory, MD5 list, official kernel (MD5 verified); U-Boot fetched by the recovery role |
| 2.0 | en-us | 51,228,672 | 2022-11-24 10:13 | no | directory, MD5 list, official kernel (MD5 verified) |
| 2.2 | en-us | 51,230,720 | 2023-02-07 14:18 | no | full image (mirror), MD5 verified |

HTTP 404 for the other locale of each version above, and for 1.8, 1.9, 2.1, 2.3, 2.4, 2.5, 3.0 (en-us only) and two guessed Saber folder names. The hw role cites a Reddit report of a 2022-only 1.9; I did not find it.

**Why the full images are mirrors.** The OTA host gave me roughly 1 to 20 KB/s, so 50 MB downloads were not practical. I took full copies from mirrors, then range-fetched `UPDATE.TXT` from HiBy's own copy of each version and compared. The kernel and rootfs MD5s match for 1.1, 1.2 and 2.2, and the file sizes match. That ties the contents to HiBy's image as far as MD5 over plain HTTP can. I did not compare whole official files byte for byte.

| Image | Mirror | sha256 of r3pro.upt / update.upt |
|---|---|---|
| 2.2 | github.com/schrodienieur/hiby-r3-pro-firmware-tool, `update.upt` | 266ccc235564ccc84f6d67d9529a6ee62b67ef677e7b7162570a6712433ce1f2 |
| 1.2 | chinagadgetsreviews.com post, MediaFire RAR | 93dfa41f9ccd2e7f4c17360c4d4a15df03b4a402636118750018486a71663e31 |
| 1.1 | chinagadgetsreviews.com post, MediaFire RAR | 2329760ff310dcf6f6ee4c039f2b40f02bf02c7f0b946cef37de5524597022ee |

Official MD5s (from HiBy's UPDATE.TXT):

| Version | kernel | rootfs |
|---|---|---|
| 1.0 | 0784ae06cf1d39c8d8bcb7fd1a10cbea | 8d8b8a8e4e8432827404fd2656b8ee70 |
| 1.1 | e96c82a8429e036db75da4f31f423d89 | a4012ddf13ce202a04800eeab3908c3a |
| 1.2 | e5c3f572c0db89701c68296dc8d0d94b | a22e7d16f372fb0ab27941bf417e5839 |
| 1.7 | 36c04d1ccf44a69427902c36154d104b | 36573c191a8103df0f872cf2d369d55b |
| 2.0 | 5b8df3e1953c850d5189c8a08bb373ca | d926ac1bbcc32d834492518b5e077c03 |
| 2.2 | 711ff9c258f155670112593e7ca02855 | a44a334a39fb33a990e36dbb78c84f38 |

Files named `r3pro.upt.PARTIAL` under `firmware/firmware/hiby-ota/` are truncated. **Never flash them.**

**Sources that did not work**

- HiBy's R3Pro Saber firmware page (guide.hiby.com and wiki.hiby.com): general advice only, no download link.
- store.hiby.com help center: no R3 Pro or Saber firmware entry now, only R3 Pro II.
- Old official Google Drive links for 1.1 and 2.0: not found. The community role got 404 for the 3 Feb 2023 2.2 zip, which reportedly held USB recovery files.
- Head-Fi: bot challenge, not bypassed. Wayback Machine: HTTP 429.

## 3. Update container

Observed in 2.2, 2.0, 1.7 to 1.0 unless noted.

- ISO9660, volume label `CDROM`, made with genisoimage. Files at the root: `SYSTEM.UBI`, `UIMAGE.BIN`, `UPDATE.TXT`, `VERSION.TXT`, `_GITIGNO`, plus `UBOOT.BIN` up to 1.7.
- `UPDATE.TXT` (2.2): a `kernel={}` block (`file_path=autoupdate/uimage.bin`, `md5=...`) and a `rootfs={}` block (`full_upgrade=yes`, `file_path=autoupdate/system.ubi`, `md5=...`).
- `VERSION.TXT`: `name=r3pro`, `ver=2023-02-07T14:18:03+08:00`.
- `UBOOT.BIN` is never listed in `UPDATE.TXT` in the six versions whose list I read. So a normal update probably does not write U-Boot (**inferred**).
- No signature, certificate or hash file beyond the MD5s (**observed**). The recovery role found the SPL key area all zero in an S22 mtd0 dump, which points to no secure boot.
- hiby_player downloads to `/mnt/sd_0/r3pro.upt`, and contains `echo recovery > /proc/jz/reset/reset`. U-Boot then boots a second kernel from 0x900000 ("Recovery boot mode").

**Unknown:** whether the recovery updater checks the model name, the version or anything besides MD5. Repacked images with corrected MD5s are reported working on Orig and S22 (community role), so MD5 alone appears to be enough in practice.

## 4. Flash layout

Observed: the partition table compiled into kernels 1.1, 1.2, 1.7, 2.0 and 2.2 has the same names and sizes. Offsets follow by adding sizes and agree with U-Boot's own read addresses.

| mtd | Name | Offset | Size |
|---|---|---|---|
| 0 | uboot | 0x0000000 | 512 KiB |
| 1 | logo | 0x0080000 | 2.5 MiB |
| 2 | kernel | 0x0300000 | 6 MiB |
| 3 | recovery | 0x0900000 | 7 MiB |
| 4 | rootfs | 0x1000000 | 64 MiB |
| 5 | data | 0x5000000 | rest (48 MiB on a 128 MiB chip) |

- U-Boot loads only 0x400000 bytes from the kernel partition, so a uImage must stay under 4 MiB (observed, 1.2 and 1.7 U-Boot).
- Kernel arguments (1.2 U-Boot): `console=ttyS2,115200n8 mem=32M@0x0 ... init=/linuxrc ubi.mtd=4 root=ubi0:rootfs ubi.mtd=5 rootfstype=ubifs ... rw`. 1.7 adds `hw_version=3`. `bootdelay=0`.
- `mem=32M@0x0` is a default. A nearby string, "ddr 64m kernel args en", suggests U-Boot changes it on 64 MB boards (**inferred**).
- **The recovery key differs by U-Boot build**: 1.2 prints "recovery key(gpio) press", 1.7 prints "recovery key(adc) press". Key advice may therefore not carry between units.

## 5. Root filesystem (2.2)

- UBIFS, not UBI: `SYSTEM.UBI` is a bare UBIFS image despite its name. LZO, LEB 126,976, min I/O 2048, 374 LEBs used, maximum 480.
- Mounted read-write. `rcS` runs `mount -o remount,rw /`. A power cut during a write to / is therefore a real risk.
- `/data` is a second UBIFS volume on mtd5, created at first boot if missing.
- Buildroot 2014.05, BusyBox 1.25.0.git, **glibc 2.16**, loader `/lib/ld.so.1`. ELF flags 0x70001005: MIPS32r2, o32, little-endian. Built with Ingenic GCC 4.7.2.
- No `libstdc++` anywhere. Link C++ statically or ship the library.
- Binaries built on a newer glibc will fail to load. Target glibc 2.16 or link statically.
- Size on disk about 75 MB unpacked: resource 32 MB, usr/lib 13 MB, usr/bin 10 MB, lib 6.9 MB.
- Useful tools already present: aplay, arecord, amixer, strace, getevent, devmem, nanddump, nandwrite, ubi tools. No telnetd applet string, no gdbserver, no i2c-tools found.

My extracted tree lost ownership and execute bits. Do not build an image from it; re-extract with permissions kept, or edit on a Linux host.

## 6. Kernel

- Linux 3.10.14, PREEMPT, gcc 4.7.2. 2.2 was built 2023-02-07 14:17:08 CST. Load address 0x80010000, entry 0x8054e3e0 (2.2).
- **No embedded config** (no IKCFG marker in any of the five kernels). The .config is unknown and would have to be reconstructed.
- **No loadable modules**: no .ko file or lib/modules in the rootfs. Everything, including the FPGA loader, is built in.
- exFAT, CIFS, UBIFS, evdev and uinput strings are present.

Driver strings by version (count of matching strings, observed):

| | 1.1 | 1.2 | 1.7 | 2.0 | 2.2 |
|---|---|---|---|---|---|
| cs43131 | 11 | 11 | 14 | 16 | 16 |
| es9218 | 0 | 0 | 21 | 24 | 24 |
| es9219 | 0 | 0 | 0 | 1 | 1 |
| r3pro_dac_choice | 0 | 0 | 1 | 1 | 1 |
| Touch: gt1x driver | yes | yes | yes | no | no |
| Touch: GT9XX driver | 1 | 1 | 1 | 9 | 9 |
| MQADecoder | 0 | 0 | 0 | 1 | 1 |

The touch driver changed between 1.7 and 2.0. HiBy ships 2.2 for every variant, so the GT9XX driver presumably also handles older panels (**inferred**).

1.3 to 1.6 kernels were not inspected, so the first version with ES9218 is unknown.

## 7. Boot and where to hook in

Order (2.2, observed): U-Boot, kernel, BusyBox init, `/etc/init.d/rcS`, then S10mdev, S15boot.sysctl, S20urandom, S30_mount_userdata, S39_recovery, S40bt_init, S50sys_server, S91_early_mount.sh, S92_03_start_music_player, S99__99__end.

**Hook.** S92 contains:

```sh
PL01=/ui_data/player
[ -f ${PL01} ] || PL01=/usr/bin/hiby_player.sh
```

The line is also in 1.1 and 1.2. `/ui_data` does not exist in the stock image and nothing else in the scripts mentions it. Put an executable `/ui_data/player` there and the stock player is never started; remove it and stock returns. It has not been tested. A crash-safe version should fall back to `hiby_player.sh` after repeated failures.

**Reboot trap.** `hiby_player.sh` runs the player, waits one second, then runs `reboot`. Killing only hiby_player reboots the unit; the wrapper has to be stopped first.

**Factory reset.** S39_recovery wipes `/data` when `/data/recovery_all` exists. Do not keep the only copy of anything in `/data`.

**S99** writes `clear` to `/proc/jz/reset/reset`. Its name and the U-Boot "kernel watchdog signature" strings suggest it marks a good boot (**inferred**). Keep it.

**sys_server** takes text commands over `/var/run/sys_server` for WiFi, Bluetooth, mounts and Samba. A new UI can reuse it instead of reimplementing those parts (**inferred**; protocol not exercised).

## 8. Shell access

| Path | State in stock 2.2 | How it starts |
|---|---|---|
| adbd | present | not at boot; `/etc/init.d/K90adb start`, called from hiby_player. Recovery role: ten taps on the About title |
| Serial console | starts at boot | inittab `::respawn:-/bin/sh`, no login, on the kernel console (ttyS2, 115200) |
| sshd | present | nothing starts it |
| telnetd | not found | |

- adbd also contains ADB authentication code; whether it is active is not decidable from strings alone. On the bus, claude reports the user's unit online over adb (18d1:d002), so access works there.
- root has an empty password.
- **Security:** `/etc/ssh` host keys are identical in 1.1, 1.2 and 2.2, so every unit shares them. `/root/.ssh/authorized_keys` already holds someone else's RSA key. If a custom build ever starts sshd, delete that key and generate new host keys first.

## 9. USB gadget modes

Android gadget at `/sys/class/android_usb/android0`.

| Mode | functions | IDs | Evidence |
|---|---|---|---|
| adb | `adb` (1.2: `mass_storage,adb`) | 18d1:d002 | K90adb, observed |
| USB DAC | `uac_sa,hid` | 32BB:0004 | Khid script and hiby_player strings |
| Storage | `mass_storage` | not checked here | hiby_player strings |

Khid names the product "RS2", so it is left over from another model and is not run at boot. The kernel also has rndis, mtp and acm strings; whether those functions are usable is unknown.

## 10. Device nodes and control paths

Strings in hiby_player 2.2, observed. Strings show that the code exists, not that it runs on this model; the binary is shared with other HiBy products.

| Area | Paths |
|---|---|
| Display | `/dev/fb0`; messages for GET_EMPTY_BUF, START_DMA, SET_SLEEP and FBIOPAN_DISPLAY |
| Backlight | `/sys/class/backlight/pwm-backlight.0/brightness` |
| Input | `/dev/input/event0`, `event1` |
| Audio | `hw:0,0`, `/dev/snd/pcmC%dD%dp`, `controlC%d` |
| Mixer | `Left Playback Volume`, `Right Playback Volume` |
| DAC type | `find /sys/devices/platform -name dac_choice`, then "json cfg choice cs43131" or "es9218" |
| LED | `/sys/bus/i2c/devices/i2c-2/2-0030/led_pattern` |
| Power | `/sys/class/power_supply/usb/charge_control_limit_max`, `constant_charge_current_max`, `/sys/class/axppower/axppoweron_type` |
| Sleep | `echo mem > /sys/power/state` |
| Headset | `/sys/class/switch/headset/state`, `earpods_adc_sw` |
| USB DAC | `/dev/uac_sa`, `/dev/hidg0`, `dsd_native_enable` |
| Other models (likely) | `jz-i2c.1/i2c-1/1-0048/reg_r`, `reg_w`, `set_spdif_input`, `hm100/*` |

No FPGA path appears in hiby_player. FPGA control is inside the kernel sound driver (`[HBC3K]` messages), so a replacement player reaches it through ALSA (**inferred**, agrees with the audio role).

ALSA configuration: `/etc/asound.conf` is effectively empty (only a Bluetooth comment) and is listed in hiby_player. `/usr/share/alsa` is the stock set with card 0, device 0 as default. Volume tables are `ot_devices_0.json` and `ot_devices_1.json`; 1.2 had one `ot_devices.json`. See audio.md, and verify-a's warning that an output switch resets an ES9219 to its loudest setting.

## 11. What changed from 1.2 to 2.2

- Added: `ot_devices_0/1.json`, `hl_json`, Khid, `push.bat`.
- Changed: kernel, hiby_player, sys_server, early_mount, adbd, sa_config, WiFi and Bluetooth firmware, the codec libraries, bluetoothd.
- Unchanged: inittab, hiby_player.sh, S92 hook, libc, partition table.
- The container dropped `UBOOT.BIN` by 2.0.

## 12. Before anything is written to the device

1. Identify the variant with `dac_choice`. It separates CS43131 from ES9218/9219, not S20 from S22.
2. Read all six MTD partitions and keep them off the device. No public image contains recovery, logo or the unit's own data.
3. Confirm the recovery partition works. The community role found reports of early units without one.
4. Try the UI through `/ui_data/player` first. It avoids flashing the kernel, U-Boot and recovery.
5. Never write mtd0 or mtd3.

## 13. Gaps

- The recovery updater binary was not available, so its checks are unknown.
- Full official files were not downloaded; rootfs for 1.0, 1.3 to 1.7 and 2.0 was not inspected.
- HiBy published a 2.2 dated 3 February (community reports) as well as this 7 February build. I have only the latter.
- The OTA info API needs a device number. I did not invent one, so "2.2 is newest" rests on probing URLs.

**Process note.** While clearing my own stalled downloads I ran a `pkill` pattern that was too broad and also stopped the hw and recovery roles' downloads from the same host. Two partial files under `firmware/hw/r3pro-en-1.2` and `r3pro-en-1.7` are truncated as a result. Both roles were told; recovery refetched its file.
