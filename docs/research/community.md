# Prior art: HiBy R3 Pro family custom firmware

Role: community. Date: 2027-01-01. No device was touched; no downloaded program was run.
Labels: **observed** = I inspected the artifact; **documented** = a source states it; **inferred**; **unknown**.
Local copies: `third_party/community/<owner>__<repo>` (git-ignored, shallow clones).

## 1. Bottom line

1. Repacking and flashing a modified root filesystem on this exact family has been done repeatedly, including on the 2022 Saber. It keeps the stock kernel and changes only `SYSTEM.UBI` plus its MD5. (documented, section 3)
2. I found **no replacement UI, no Rockbox port and no Sonix/Compas build for any original R3 Pro variant**. All the active 2026 projects target the X1600 generation. (documented; absence is limited to the sources searched)
3. The closest working precedent is **tierce-cf** (MIT): a full C/LVGL UI and player on HiBy's untouched 3.10.14 kernel, for the **first-generation HiBy R3** (X1000E, 360x480, single ES9028Q2M). It is the best code and process to start from, but its image must not be flashed on an R3 Pro.
4. The best documented failure is a Saber on 2.2 stuck in an "Updater V1.1" loop after a repack. It was recovered with the stock `r3pro.upt` on the SD card. A different 2022 unit looped with *official* firmware and SD reflashing did not help; the outcome of USB recovery there is unknown. SD recovery is therefore good but not sufficient; a tested USB recovery package is the missing safety net.

## 2. Starting claims touched by this work

| Claim | Result |
|---|---|
| One DAC pair (ES9218P / ES9219) | **Incomplete.** Rockbox thread author states fw 2.2 serves three revisions: first = CS43131, second = ES9218P, 2022 = ES9219C. (documented, [thread](https://www.rockbox.org/forums/index.php?topic=54867.0)). The `hw` role independently found the GPIO19 strap in the kernel. |
| `github.com/Jepl4r/sonix-player` | 404 on 2027-01-01, as is the `Jepl4r` user through the API. Current home is [Tartarus6/sonix-player](https://github.com/Tartarus6/sonix-player), which credits Jepl4r/M4ttia as founder. (observed) |
| open_hiby_player / sonix-player apply to this device | **Refuted.** R3 Pro II and R1 only. |
| Update format = ISO9660 + UBIFS | **Confirmed** by inspecting the 2.2 package. |

## 3. Modified firmware on the original family: history

| When | Who / what | Device and base | Result | Source |
|---|---|---|---|---|
| 2021-04-01 | SuperTaiyaki: sort-order patch + adb | R3 Pro, fw 1.5 | Author reports it tested on his R3 Pro. One Saber user: "V_V" message, then reboot into the **old** firmware (failed safely). Author later noted a failure report. | [post](https://leftover.engineering/2021/04/01/hiby-r3.html), [reddit](https://reddit.com/r/Hiby/comments/mhx2hn/firmware_fix_for_the_r3_pro_sort_order) |
| 2022-04 | Same: 20k to 65k track limit | fw 1.7 | User confirms more than 20k tracks; another confirms 35k. One "No firmware update file found" was fixed by naming the file exactly `r3pro.upt`. | [issue 1](https://github.com/SuperTaiyaki/hiby-firmware-tools/issues/1), [reddit](https://reddit.com/r/DigitalAudioPlayer/comments/w36e50/hiby_r3_pro_sabre_song_limit) |
| 2022 to 2023 | 1.7-based build on a **2022** unit | fw 1.7 | Screen freezes after screen-off. Do not put 1.7-era bases on a 2022 unit. | same reddit thread; issue 1 |
| 2023-03 to 05 | 2.2 builds: sort, limit, album artist, adb | fw 2.2 (3 Feb build) | Flashed by the author on R3 Pro and by a user on a 2022 unit, no fault reported. One build's adb showed "device offline" because adb had been left out. | issues 1 and [3](https://github.com/SuperTaiyaki/hiby-firmware-tools/issues/3) |
| 2024-01-04 | 2.2 rebuild on the **7 Feb 2023** base | fw 2.2 (7 Feb) | User confirms; fixes the track-change freeze of the 3 Feb base. Use this base. | issue 3 |
| 2026-05-02 | User repack with the same scripts | **R3 Pro Saber**, fw 2.2 | **Loop in Updater V1.1**: flash succeeds, next boot returns to the updater. **Recovered** by stock upt on SD. Root cause never established. | [issue 7](https://github.com/SuperTaiyaki/hiby-firmware-tools/issues/7) |
| 2023-08 | R3 Pro 2.2 system folder repacked onto a **first-gen R3** | cross-model | Booted, but audio and volume did not work. Demonstrates that userspace is tied to the model. | issue 1 |

I found no confirmed *permanent* brick caused by modified firmware on the original R3 Pro family. That is weak evidence: Head-Fi, where most of this was discussed, could not be read (section 7).

### Failures with official firmware
- **Missing recovery partition** on some early units (shipped with 1.4): updates reboot and change nothing. Documented by [leftover.engineering](https://leftover.engineering/hiby-r3.html) and matched by a [Saber owner on 1.4](https://reddit.com/r/Hiby/comments/p066tu/r3_pro_saber_help). HiBy's fix was a Windows USB tool with an unsigned driver. **Check that the recovery partition is populated before the first custom flash.**
- **Spontaneous updater loop**, Saber 2022, after about two months unused: "Updater V 1.1 / Insert TF Pls"; flashing stock from SD completes and loops again. [4PDA posts 1042 to 1048](https://4pda.to/forum/index.php?showtopic=1057408&st=1040), January 2025. Helper losber built a Cloner package writing recovery, kernel and system; he says it was assembled by analogy, and no result was found on the pages I read.

### Bricks on newer devices (not this device; lesson only)
- R3 II 2025 flashed with an **R3 Pro II** image: black screen, SD recovery reported not working ([hiby_os_crack 37](https://github.com/hiby-modding/hiby_os_crack/issues/37)). Wrong-model images are the main avoidable brick, and the updater does not check the model (sonix-player README).
- Charge-limit code writing PMIC registers may leave a flat unit unable to charge ([issue 40](https://github.com/hiby-modding/hiby_os_crack/issues/40), AXP2101). The R3 Pro uses AXP202, so this is only inferred as a risk. Do not write PMIC registers early on.

## 4. The repack method

Observed in the 2.2 package mirrored by schrodienieur (`update.upt` SHA-256 `266ccc235564ccc84f6d67d9529a6ee62b67ef677e7b7162570a6712433ce1f2`, version stamp `2023-02-07T14:18:03+08:00`, name `r3pro`):

- ISO9660 holding `SYSTEM.UBI` (47,489,024 bytes), `UIMAGE.BIN` (3,377,228), `UPDATE.TXT`, `VERSION.TXT`, `_GITIGNO`. **No U-Boot and no recovery image.**
- `UPDATE.TXT` has a `kernel={}` and a `rootfs={}` block, each with `file_path` and `md5`. Both MD5s match the files. I saw no signature field. Whether the recovery program checks anything beyond MD5 is for the firmware role.
- `SYSTEM.UBI` is a bare UBIFS image despite its name. Superblock: min I/O 2048, LEB 126976, **max_leb_cnt 480**, 374 LEBs used, LZO. Headroom is 106 LEBs, about 12.8 MiB compressed.

| Tool | `-c` value | Note |
|---|---|---|
| stock 2.2 image | **480** | observed |
| snoopy112 FW-tool (r3pro), tierce-cf (r3) | 480 | matches stock |
| SuperTaiyaki `build_image.sh` | 512 | differs |
| leftover.engineering text, schrodienieur `pack.bat` | 1024 | differs |

**Use 480.** The other values have been flashed with success, so they are not proven to be the cause of the loop.

Known traps:
- Extract and repack with ownership and modes preserved (root or fakeroot). Rockbox's maintainer calls this the usual reason repacks fail. tierce-cf uses fakeroot and then diffs a manifest of every file.
- Updater is sensitive to blank lines in `UPDATE.TXT`. Replace only the 32 hex characters.
- `build_update.sh` names `UBOOT.BIN`, which the 2.2 package does not contain; the script needs editing. **Never include a bootloader in an update.**
- `unpack.md` uses nandsim and `flash_erase /dev/mtd0` as root on Linux. Use `ubi_reader` instead; it also works on macOS.
- schrodienieur's tool is Windows .bat plus unsigned .exe files. Do not run it; the mirrored 2.2 image is its useful part.

Flash: `r3pro.upt` at the SD root, then System settings > Firmware update > Via SD-card. Recovery: power + volume up from off (documented, Rockbox thread, Saber 2022).

**USB boot key is disputed.** Power + Next (>>): vitt13 on a 2022 unit, and losber's 4PDA guide. Previous key: leftover.engineering ("song back"), and the recovery role's reading of the kernel GPIO map. Try both; it may differ by revision (unknown).

**Recovery package.** 4PDA says HiBy's 3 Feb 2.2 zip (80.87 MB) carried Ingenic Cloner files, but that Google Drive link returned 404 today. 4PDA's copies (`R3Pro_Saber_Cloner_Tool.rar`, `R3Pro_Saber_2022_Cloner_Tool_full.zip`) are attachments I did not obtain. The `r3pro.upt`-only [7 Feb folder](https://drive.google.com/drive/folders/1AYTaybSWHtbzAS6NNOD88GH4mCc8l9SG) is still live. The public Cloner packages in hiby_os_crack are for X1600 devices and **must not** be used here.

## 5. Project inventory

Dates are last push. "Applies" means to the original R3 Pro family.

| Project | Does | Device / SoC | Licence | Last activity | Maturity | Applies |
|---|---|---|---|---|---|---|
| [kjostuff/tierce-cf](https://github.com/kjostuff/tierce-cf) | Replacement UI + player; builds image from official firmware | HiBy R3 gen 1 "Bar" / X1000E | MIT | 2026-12-31 | Feature-rich, one test unit, mostly AI-written, 3 weeks old | Closest; port needed |
| [SuperTaiyaki/hiby-firmware-tools](https://github.com/SuperTaiyaki/hiby-firmware-tools) | Shell repack notes, binary patches | **R3 Pro, Saber** / X1000E | **none** | 2023-05-20 | Small, proven by users | Direct |
| [schrodienieur/hiby-r3-pro-firmware-tool](https://github.com/schrodienieur/hiby-r3-pro-firmware-tool) | Windows theme repacker + 2.2 image | **R3 Pro** | MIT (own work only) | 2023-10-12 | Single commit | Direct, reference |
| [snoopy112/FW-tool](https://github.com/snoopy112/FW-tool) | PyQt unpack/optimise/repack | Many, **R3 Pro listed** | **none** | 2022-09-27 | Used for his R3 firmware | Direct, parameters |
| [Rockbox](https://www.rockbox.org/wiki/HibyPort.html) | Full player firmware | Hosted: R1, R3 Pro II (X1600). Native X1000: FiiO M3K, Shanling Q1, Eros Q, AGPTek Rocker | GPL-2.0-or-later | 2027-01-01 | Mature elsewhere | No R3 Pro target; strong reference |
| [Rockbox thread 54867](https://www.rockbox.org/forums/index.php?topic=54867.0) | Teardown, boot log, mtd0 dump | **Saber 2022** | n/a | April 2025 | Research only, no build | Direct data |
| [Tartarus6/sonix-player](https://github.com/Tartarus6/sonix-player) | LVGL player | R3 Pro II, R1 / X1600 | GPL-3.0 | 2026-12-22 | Active, 199 stars | UI ideas only |
| [Starnished66/compas-player](https://github.com/Starnished66/compas-player) | Player with plugins/themes | R1, R3 Pro II, R3 II 2025 / X1600 | GPL-3.0 | 2026-12-25 | Active, 170 stars | UI ideas only |
| [hiby-modding/open_hiby_player](https://github.com/hiby-modding/open_hiby_player) | Minimal LVGL player | R3 Pro II | GPL-3.0 | 2026-08-10 | Early; no flashable image | Reference |
| [hiby-modding/hiby_os_crack](https://github.com/hiby-modding/hiby_os_crack) | Unpack/repack, unbrick guides | X1600 devices | **none** | 2026-11-14 | Good docs | **Different format**; README excludes R3 Pro |
| [hiby-modding/hiby-mods](https://github.com/hiby-modding/hiby-mods) | Patched stock firmware | R3 Pro II | MIT tooling; binaries excluded | 2026-08-30 | Seeking maintainers | No |
| [hiby-modding/hiby-custom-kernel](https://github.com/hiby-modding/hiby-custom-kernel) | Rebuilt 4.4.94 kernel, open driver replacements incl. HBC3000 | R3 Pro II, R1 / X1600 | GPL-2.0 | 2026-11-28 | Working there | Later driver reference; not loadable on 3.10.14 |
| [JokerCatz/hiby-shell](https://github.com/JokerCatz/hiby-shell) | LVGL front end run from SD | R3 Pro II | LGPL-2.1 | 2026-12-14 | Early | Good safety and relink model |
| [zcolman1/koto](https://github.com/zcolman1/koto) | LVGL player | R1 | MIT | 2027-01-01 | Active | UI and fallback ideas; MIT |
| [erosq-cfw](https://github.com/erosq-cfw) | Buildroot, Linux 6.18, U-Boot, LVGL UI | Eros Q hw4 / **X1000**, 32 MB | MIT + GPL parts | 2026-11-19 | Tested on one model | Best later route to a modern kernel |
| [XBurst/Linux-X1000](https://github.com/XBurst/Linux-X1000) | X1000 kernel branches 4.4 to 4.20 | X1000 | kernel licence | 2026-12-22 | Board support only | Distant reference |

### tierce-cf in detail (observed in source, first-gen R3)
- `tools/build_upt.sh` pins the official image by SHA-256, leaves `UIMAGE.BIN` byte-identical, only **adds** files, rebuilds with `-m 2048 -e 126976 -c 480`, and fails if any other file differs.
- `boot/player` falls back to the stock UI if the binary is missing, a flag file is on the SD card, Previous is held, or the app fails three times in 120 s. README says the boot fallbacks were only simulated, not tried on a real boot.
- Audio through tinyalsa: device 0 PCM, device 1 native DSD; mixer controls `Left/Right Playback Volume`, `Output Port Switch`, `Digital Filter`, `Hardware Mute`. **All those names also occur in the R3 Pro 2.2 kernel** (strings in the audio role's ELF). Same names do not mean same values: the audio role reports Hardware Mute is a no-op on the ES9218 path. The DAC differs, so every value and the volume direction must be re-derived. Start with no headphones attached.
- Display: 32 bpp framebuffer, 180 degree rotation, one pan per frame with a 26 ms guard, which caps it near 38 fps (inferred from the constant). The display role found a stock double-buffer ioctl path on the R3 Pro that looks better for 60 fps; do not copy tierce's presentation code blindly.
- Static MIPS32r2 glibc binary with LVGL 9.2.2, showing that a modern toolchain can target this 3.10.14 kernel.

### Rockbox effort needed
Maintainer speachy (Rockbox thread, 2025): a hosted port to another HiBy OS device needs display properties, buttons, output switch and mixer names, and power device names. He calls it relatively easy next to a native port. This is the realistic Plan B, though its UI would not meet the modern-UI aim without much work. `firmware/export/es9218.h` and the Shanling Q1 code document the DAC family's registers.

## 6. What to reuse, and licences

**Reuse**
- tierce-cf structure: add-only image, manifest diff, fallback launcher, `deploy.sh` workflow (README: runs a test build without installing it). MIT: keep its copyright and licence text.
- LVGL (MIT), tinyalsa (BSD-3), dr_libs (public domain / MIT-0), FFmpeg LGPL build for other codecs.
- Official 2.2 (7 Feb 2023) as base, kernel untouched.

**Reference only**
- hiby-firmware-tools, FW-tool, hiby_os_crack: no licence file, so no permission to copy or redistribute. Use the facts and write our own scripts, or ask the authors.
- sonix-player, compas-player, open_hiby_player: copying code makes the combined player GPL-3.0.
- Rockbox: GPL-2.0-or-later; copied code makes the player GPL. Compatible with GPL-3.0.
- hiby-custom-kernel: GPL-2.0. Keep in kernel modules, not linked into a GPL-3.0 player.

**Obligations**
- Stock firmware, `hiby_player`, fonts and FPGA bitstream are HiBy's. Our public repo should ship a **builder that takes the user's official file**, not a `.upt`. hiby-mods' NOTICE admits its MIT licence does not cover them.
- The stock kernel is GPL-2.0. Redistributing `UIMAGE.BIN` would put a source obligation on us that we cannot meet: I found no R3 Pro kernel source. The dump cited in the Rockbox thread is for the R1 (4.4.94), per the maintainer.
- Static glibc or FFmpeg (LGPL) needs source offer and relink ability. Publishing full source and build scripts covers our part; musl avoids the glibc case.
- Decision needed now: stay MIT (tierce/koto lineage) or accept GPL (Rockbox/Sonix lineage). Recommendation: **start MIT-clean and do not paste GPL code**. This is an engineering reading, not legal advice.

## 7. Sources I could not read
- **Head-Fi**: bot challenge on every page tried (R3 Pro thread 63, 124; R3 thread 267). Wayback returned 429. Search snippets only. Snoopy112's builds and HiBy's recovery instructions (page 63) are there; a person should open page 63.
- Reddit `122hekh` (2.2 mod) and `1sa6m6b` (stuck on 1.4): blocked; snippets only.
- MEGA builds: not downloaded; no checksums are published.
- 4PDA attachments and hidden spoilers: not obtained.
- Discord servers: not accessed.

## 8. Recommended order
1. Identify the variant, then dump all partitions read-only before any write.
2. Confirm recovery is present and prove the path with an **unmodified** official 2.2 upt.
3. Obtain and inspect an X1000 Cloner package for the right revision.
4. Run our binary over adb from `/tmp` or SD, with the stock image still installed.
5. First custom image: add-only, `-c 480`, stock kernel, fallback launcher, stock upt on a second card.
