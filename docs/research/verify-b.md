# verify-b: check of the firmware, community and recovery findings

Date: 2027-01-01. I re-opened the cited files and pages, repeated the HiBy range requests, and read the unit's flash backup (mtd0, mtd2 and mtd3 only). Everything is static analysis. I did not use the device or run any firmware code.

Result: 59 claims: 51 confirmed, 7 corrected, 1 refuted, 0 unverified. "Confirmed" means the evidence supports the claim as labelled, not that it was tested on hardware.

"This unit" means the user's player. Its recovery partition may differ from the one in other units.

## What matters most

### 1. What the updater checks (observed, this unit)

Source: `dumps/2027-01-01-stock/mtd3-recovery.bin`, sha256 starts 7d3b95399b232d7f. It is a valid uImage, kernel built Jun 30 2020, with `/sbin/recoveryd` in its ramdisk.

In order:

1. Mounts the .upt from the SD card. If the image root has a file named `recovery`, runs it as root (0x407fb4). This happens before any check.
2. Compares `name` in VERSION.TXT with `r3pro` (0x4069dc). A different name stops the update.
3. Checks the `ver` date. It must be 2020-06-30 or later and must not start with "1" (kernel function sa_recovery_version_ok, 0x80282c50). Stock 1.0 to 1.3 are therefore refused.
4. For each part listed in UPDATE.TXT: checks MD5, erases, writes.

There is **no signature check**. Keep VERSION.TXT unchanged in custom images.

### 2. Ways a package could do serious damage

- The updater accepts `bootloader={}`, `splash={}` and `userfs={}` blocks and would write them. Never add one.
- **UBOOT.BIN inside HiBy's packages is not for this player.** Its board name is V1 (1.1, 1.2), n3pro (1.5) or A32 (1.7). Both real R3 Pro bootloaders say R3. Writing it to mtd0 would probably leave only boot ROM access (inferred).
- The kernel is written before the rootfs MD5 is checked. A bad rootfs MD5 leaves a new kernel with the old rootfs.
- The updater does not enforce U-Boot's 4 MiB kernel limit.

### 3. A likely cause of the "Updater V1.1" loop

Observed in this unit's U-Boot (0x80101cbc, 0x80101de4) and in the stock scripts:

- Before a normal boot, U-Boot sets a mark in a scratch register.
- Only the last init script, S99, clears it (`echo clear > /proc/jz/reset/reset`).
- If the unit resets before that, U-Boot starts the updater, which flashes the card again if the .upt is still there.
- `rcS` stops at the first init script that returns an error, so S99 can be skipped.

That this caused issue 7 or the 4PDA case is **inferred**. For custom builds: keep S99, make every init script return 0, keep file modes, and remove the .upt from the card after flashing.

### 4. The /ui_data/player hook needs its own safety net

The hook is real. But the stock player is the only thing that starts adb, so a broken replacement gives no screen and no adb. A factory reset clears /data, not /ui_data. The way back is Volume+ with a stock .upt. The hook script should fall back to the stock player after repeated failures and start adb itself during development.

### 5. Which versions suit which DAC (observed in kernels)

| Firmware | CS43131 | ES9218 | ES9219 |
|---|---|---|---|
| 1.1, 1.2 | yes | no | no |
| 1.3, 1.4, 1.6, 1.7 | yes | yes | no |
| 2.0, 2.2 | yes | yes | yes |

1.0 and 1.5 kernels were not inspected; advice covering them is inferred from their neighbours. Stay on 2.2 for every variant.

### 6. Buttons

- **Recovery: Volume+.** This unit's U-Boot treats ADC channel 7 at 100 or below as the recovery key, and the kernel key table gives Volume Up as 0 to 20. The manuals' other instruction (Play/Pause with Power) does not match.
- **USB boot: Previous.** It is wired to the chip's boot-select pin. Next is not.

## Evidence quality

- No fact from the R3 II, R1 or R3 Pro II was presented as an R3 Pro fact in the claims. One line in community.md repeats a statement about X1600 updaters that is false here.
- Two firmware claims used other boards' bootloaders as R3 Pro evidence. One conclusion survives on better evidence; the recovery-key claim does not.
- None of these claims covers 60 fps or changes verify-a's DAC findings.

## Sources added

- `firmware/verify-b/hiby-ota-parts/`: HiBy's 1.3, 1.4 and 1.6 kernels (MD5 matches UPDATE.TXT) and 1.5 UBOOT.BIN.
- UPDATE.TXT and VERSION.TXT for 1.1 to 1.6 and 2.2, read from HiBy by range request.

## Still open

- Do other units, especially the Saber 2022, have the same recovery build and checks?
- Which variant is this unit? Its U-Boot (Dec 2020) and recovery (Jun 2020) are older than the Saber 2022 dump (Sep 2022), which hints at a non-2022 unit (inferred). Read dac_choice to settle the DAC family.
- Does recovery actually start and flash on this unit?
- No tested way exists to restore mtd0 or mtd3.
- Does the scratch-register mark survive a 10-second power hold?
- Not read: Head-Fi, 4PDA attachments, the Audirvana page (404), thingino tool documentation.

## Verdicts

### firmware

| # | Claim | Verdict | Reason | Correction |
|---|---|---|---|---|
| 1 | HiBy OTA host serves r3pro.upt 1.0 to 2.2; 2.2 newest found; no separate Saber/2022 folder | **confirmed** | Repeated the HEAD requests: same ten versions return 200 with the same sizes; 1.9 (both locales), 2.1, 2.3 return 404. Newest-by-probing, as stated. |  |
| 2 | Unpacked 2.2, 1.1 and 1.2 mirrors match HiBy MD5s | **confirmed** | I range-fetched UPDATE.TXT and VERSION.TXT for 2.2, 1.2 and 1.1 from HiBy again and hashed the local files: kernel and rootfs MD5s all match; sha256 266ccc23... matches. The unit backup kernel (mtd2) is also the Feb 7 2023 build. |  |
| 3 | .upt is plain ISO9660 with one MD5 each for kernel and rootfs, no signature | **confirmed** | Listed 2.2, 1.1 and 1.2 and read the directories of 1.3 to 1.6. The updater binary also contains no signature check. |  |
| 4 | What the recovery updater checks beyond MD5 is unknown | **corrected** | This was honest when written. I disassembled /sbin/recoveryd from the unit backup (mtd3-recovery.bin). | On this unit the updater also requires VERSION.TXT name = r3pro and a ver date not earlier than 2020-06-30 (and not starting with 1), then MD5 per part. No signature. Other units may carry another recovery build. |
| 5 | Images 1.0 to 1.7 carry UBOOT.BIN but never list it, so a normal update probably never writes U-Boot | **corrected** | Conclusion holds and is stronger: I read UPDATE.TXT for 1.3 to 1.6 too, and it lists only kernel and rootfs. Two facts were missing. | (1) The updater does write a bootloader, splash or userfs block if one is listed. (2) The packaged UBOOT.BIN is for other boards: V1 (1.1, 1.2), n3pro (1.5), A32 (1.7). The real R3 Pro mtd0 says Board: R3. Never flash the packaged file. |
| 6 | Never downgrade a Saber: 1.1/1.2 have no ES9218 driver, 1.7 has ES9218 but no ES9219, only 2.0 and 2.2 have both | **corrected** | String counts reproduced. The headline and the related risk (below 2.0 loses the DAC on any Saber) are too broad. I fetched the 1.3, 1.4 and 1.6 kernels (MD5 ok): all have ES9218 and dac_choice, none has ES9219. | Never put 1.0 to 1.2 on any Saber, or anything before 2.0 on a Saber 2022. For a 2020 Saber, 1.3 to 1.7 do contain the driver. This unit updater refuses 1.0 to 1.3 by date. Staying on 2.2 remains the right advice. |
| 7 | Compiled-in partition table is the same in five kernels | **confirmed** | Found the same table in 1.1, 1.2, 1.3, 1.4, 1.6, 1.7, 2.0 and 2.2. The backup file sizes for mtd0 to mtd4 match it. |  |
| 8 | Replacement uImage must stay under 4 MiB because U-Boot reads 0x400000 bytes | **corrected** | The limit is right, but the cited UBOOT.BIN files belong to other boards. | Cite the real mtd0: this unit (Dec 12 2020) and the Saber 2022 dump (Sep 1 2022) both read 0x400000 at 0x300000. The updater checks only the 6 MiB partition size, so it would accept a kernel that U-Boot cannot boot. |
| 9 | S92 runs /ui_data/player instead of the stock wrapper if it exists; untested | **confirmed** | Script text and absence of /ui_data confirmed; identical in 1.1, 1.2 and 2.2. tierce-cf uses the same hook on the first-generation R3. Added hazard: the stock player is what starts adbd, so a broken replacement leaves no UI and no adb until a Volume+ reflash. |  |
| 10 | Stock wrapper reboots one second after hiby_player exits | **confirmed** | hiby_player.sh ends with /usr/bin/hiby_player; sleep 1; reboot. Same file in 1.1, 1.2 and 2.2. |  |
| 11 | Rootfs is bare UBIFS (LZO, LEB 126976, 374 used, max 480), remounted read-write | **confirmed** | Superblock and rcS re-read. The damage risk from a power cut is inferred. |  |
| 12 | Buildroot 2014.05, glibc 2.16, MIPS32r2 o32, no libstdc++ | **confirmed** | libc banner, os-release, ELF flags 0x70001005 and loader re-read; no libstdc++ found. |  |
| 13 | Linux 3.10.14 PREEMPT, no embedded config, no modules | **confirmed** | No IKCFG_ST in any of the eight kernels checked and no .ko in the 2.2 rootfs. |  |
| 14 | adbd present but not started at boot; K90adb starts it as 18d1:d002 | **confirmed** | rcS runs only S scripts; K90adb and the two calls in hiby_player confirmed. The bus reports it working on the unit; I did not touch the device. |  |
| 15 | Root shell without login on ttyS2 at 115200 | **confirmed** | inittab confirmed. The cited UBOOT.BIN files are for other boards, but the real mtd0 and the boot log also say console=ttyS2,115200n8. The shell was not tested. |  |
| 16 | sshd present, not started, shared host keys and a third-party authorized key | **confirmed** | All host keys and authorized_keys are identical in 1.1, 1.2 and 2.2; no init script starts sshd. |  |
| 17 | Recovery-key input differs by R3 Pro U-Boot build (gpio in 1.2, adc in 1.7) | **refuted** | The strings exist, but those files are bootloaders for other boards (V1 and A32), not two R3 Pro builds. | Both real R3 Pro mtd0 images use adc. On this unit ADC channel 7 at 100 or below means recovery, and the kernel key table gives Volume Up 0 to 20, so the key is Volume+. |
| 18 | hiby_player has no FPGA path; use ALSA for DAC and FPGA | **confirmed** | String search agrees, and the label is inferred. Keep verify-a warnings on port switching and rates below 32 kHz. |  |

### community

| # | Claim | Verdict | Reason | Correction |
|---|---|---|---|---|
| 1 | Modified firmware has run on the family, based on 1.5, 1.7 and 2.2; users confirmed R3 Pro and a 2022 unit | **confirmed** | Issues 1 and 3 support 1.7 and 2.2 on both models. The 1.5 case rests on the leftover.engineering and Reddit links in the report, not on the two cited issues. A 2025 comment adds another working R3 Pro repack. |  |
| 2 | Repacked 2.2 put a Saber in an Updater V1.1 loop; stock upt on SD recovered it | **confirmed** | Issue 7 says exactly this. A plausible mechanism now exists: see finding 3. |  |
| 3 | A Saber 2022 on official firmware looped and SD reflashing did not fix it; no outcome found | **confirmed** | 4PDA posts 1042 to 1048 read. The last post says he will try USB at the weekend. Post 1046 also says HiBy published a recovery-only Cloner package for non-2022 Sabers. |  |
| 4 | Some early units shipped with a missing recovery partition (leftover.engineering) | **corrected** | leftover.engineering says only that units had something missing from the flash. It does not name the recovery partition. | Cite HiBy staff at reddit 1sa6m6b, who name the missing recovery partition as the likely cause. This unit does have a valid recovery image (CRC ok, built Jun 30 2020). |
| 5 | 2.2 package contents, per-part MD5, no signature, no U-Boot or recovery image | **confirmed** | Listing, hashes and UPDATE.TXT re-read. |  |
| 6 | SYSTEM.UBI parameters; use mkfs.ubifs -c 480 | **confirmed** | Superblock re-read. 480 is the safe match to stock, not a proven requirement: 512 and 1024 images are reported working. |  |
| 7 | Firmware 2.2 serves CS43131, ES9218P and ES9219C revisions | **confirmed** | Rockbox topic text says so, and the 2.2 kernel has all three paths. |  |
| 8 | tierce-cf replaces UI and player on the unmodified R3 gen 1 kernel; Bar version only | **confirmed** | README lines 14, 137 and 218 and build_upt.sh at commit 7233aa3 agree. Use on the R3 Pro is inferred, as labelled. |  |
| 9 | tierce-cf ALSA control names also exist in the R3 Pro 2.2 kernel | **confirmed** | All five names found. tierce-cf relies on Hardware Mute, which does nothing on the ES9218 path, so its muting logic cannot be reused as is. |  |
| 10 | tierce-cf builder pins hash, keeps kernel, adds files only, has fallbacks that were only simulated | **confirmed** | Read build_upt.sh and boot/player; README line 228 states the simulation limit. |  |
| 11 | No Rockbox target for any original R3 Pro variant | **confirmed** | Target folders and tools/configure at ec6bc39 show R1 and R3 Pro II only. |  |
| 12 | sonix, compas, open_hiby_player, hiby-mods, hiby_os_crack do not apply | **confirmed** | READMEs name R1, R3 II 2025 and R3 Pro II; hiby_os_crack lines 36 and 37 exclude the R3 Pro and Saber. The report also repeats a sonix line that the updater does not check the model: that is for X1600 devices and is false for this unit. |  |
| 13 | Jepl4r/sonix-player is 404; project is at Tartarus6 | **confirmed** | GitHub API returns 404; the new README credits Jepl4r/M4ttia; licence GPL-3.0. |  |
| 14 | Cross-model userspace is unsafe (two examples) | **confirmed** | Both reports read. In the second, maintainers thought it recoverable and no fix is recorded. |  |
| 15 | Use the 7 Feb build of 2.2; 1.7-based build froze on a 2022 unit | **confirmed** | Issue 3 supports the first part well. The 1.7 part is one deleted Reddit account who later wrote that the issue was resolved, so treat it as weak. |  |
| 16 | USB boot key is disputed between Previous and Next | **corrected** | Accurate about the sources, but the hardware evidence decides it: GPIO60/PB28 is BOOT_SEL0 and BOOT_SEL0 low selects USB boot. Next is on the ADC ladder and cannot set that pin. | Use Previous. Both HiBy manuals agree. Not yet reported as tested on a unit. |
| 17 | No Cloner package for this family is in hand | **confirmed** | Google Drive link still returns 404. 4PDA lists named packages for both Saber generations; they need a login and were not obtained. |  |
| 18 | Three projects carry no licence | **confirmed** | GitHub API returns no licence for all three. This is not legal advice. |  |
| 19 | GPL code makes our player GPL; tierce-cf and koto are MIT | **confirmed** | Licence fields checked. Correctly labelled inferred. |  |
| 20 | Publish a builder, not a upt | **confirmed** | Reasonable and labelled inferred. I found no R3 Pro kernel source either. |  |

### recovery

| # | Claim | Verdict | Reason | Correction |
|---|---|---|---|---|
| 1 | Volume+ with Power forces upgrade and flashes automatically; Power 10 s exits | **confirmed** | Both manuals say so, and U-Boot on this unit matches. Both manuals also contain a conflicting line (Play/Pause with Power), which is wrong for this U-Boot. |  |
| 2 | r3pro.upt lists only kernel and rootfs, so bootloader and recovery are not replaced | **confirmed** | True for every list checked: 1.1 to 1.6 and 2.2 from HiBy, 1.7 from the recovery role's copy. The 2.0 list was not checked. It depends on the list, not on a limit in the updater. |  |
| 3 | USB boot key is Previous, not Next | **confirmed** | See the community USB key row. Label inferred is right. |  |
| 4 | Boot ROM is a108:1000, in mask ROM, fallback when flash and SD fail | **confirmed** | Rockbox wiki and X1000 manual sections agree. It is an access path, not a tested restore path. |  |
| 5 | Some units shipped without recovery; SD updates just reboot | **confirmed** | Reddit 1sa6m6b read. HiBy staff wrote that it sounds like this bug, so it is a likely diagnosis. This unit is not affected. |  |
| 6 | U-Boot loads recovery from 0x900000 and normal kernel from 0x300000 | **confirmed** | Repeated on this unit own mtd0 (Dec 12 2020): same addresses and logic. |  |
| 7 | Looping Saber was recovered with stock r3pro.upt | **confirmed** | Issue 7 read directly. |  |
| 8 | 10 taps on the About title starts adbd in 2.2 | **confirmed** | Handler 0x4ff220 counts to 10 and calls 0x46d9e0, which runs K90adb. The bus later reports it working on the unit. |  |
| 9 | adb shell should be root and off after reboot | **confirmed** | adbd contains no setuid-type import and K90adb is not run at boot. Still inferred: I saw no posted uid. |  |
| 10 | Turning on test mode copies the database to SD when accessible | **confirmed** | access check followed by the cp command at 0x4ff2f0 to 0x4ff30c. |  |
| 11 | Expected USB IDs | **confirmed** | Disassembly of 0x46dda0 shows 18D1:0D02, 32BB:0004 and 32BB:0101; K90adb shows 18d1:d002. The Audirvana page returned 404 for me. |  |
| 12 | 128 MiB NAND with six partitions | **confirmed** | Boot log and eight kernels agree, and the unit backup has the same mtd0 to mtd4 sizes. |  |
| 13 | Reading all partitions over adb from macOS is realistic, as an archive only | **confirmed** | The bus reports it done. I re-hashed mtd0 to mtd4 against the saved list. The warning that it is not a raw restorable clone still stands. |  |
| 14 | Boot ROM dump or restore from macOS is not ready today | **confirmed** | usbboot source has no NAND command and jztool has no R3 Pro target. I did not check the thingino tools. |  |
| 15 | No public Cloner package or board config was obtained | **confirmed** | Same evidence as the community row. |  |
| 16 | Secure-boot key area is all zero in the dump; eFuse not read | **confirmed** | Zero in the Saber 2022 dump and in this unit own mtd0. Still inferred until the eFuse is read. |  |
| 17 | Updates use MD5 only; recovery image not inspected | **corrected** | No signature is right. MD5 only is not, on this unit. | The updater also checks product name and a minimum date. Keep VERSION.TXT unchanged in custom images. |
| 18 | v1.7 contains an unlisted UBOOT.BIN; never add a bootloader entry | **confirmed** | Confirmed, and more serious than stated: the file is for board A32 and the updater would write it if listed. |  |
| 19 | UART is ttyS2 115200 with GND, Rx, Tx pads by the battery wire; voltage unverified | **confirmed** | Boot log and this unit U-Boot agree on the port. The pad names are the photographer overlay (verify-a), from one Saber 2022. |  |
| 20 | UART should give a root shell | **confirmed** | inittab confirmed; correctly labelled inferred. |  |
| 21 | A normal boot already writes to NAND | **confirmed** | rcS and S20urandom confirmed. |  |
