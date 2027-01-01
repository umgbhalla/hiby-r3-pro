# synth: how the summary was built

Date: 2027-01-01. Outputs: [RESEARCH.md](../RESEARCH.md) and [FIRST-CONTACT.md](../FIRST-CONTACT.md). I did not use the device.

## Inputs

All reports in this folder (hw, audio, display, firmware, community, recovery, verify-a, verify-b, opencode), team log messages 1 to 108, the README, and the dump inventory.

## What I checked myself (observed)

| Check | Result |
|---|---|
| `shasum -a 256 -c SHA256SUMS` in dumps/2027-01-01-stock | All six OK before the clean-up at 21:08 |
| After the clean-up | Full files gone from the folder. mtd2 to mtd5 rebuild from `parts/` with matching hashes. I found no local copy of mtd0 or mtd1 under the hub or scratch folders, so I downloaded both from old commit 522c918 into `firmware/synth/purge-rescue-mtd0-1/`; both hashes match |
| First bytes of the backup | mtd0 06 05 04 03 02 55 aa 55; mtd2 and mtd3 27 05 19 56; mtd4 and mtd5 "UBI#" |
| U-Boot in mtd0 | SPL 2013.07, Dec 12 2020; loads 0x400000 bytes at 0x300000 |
| GitHub repository | Public. `main` no longer lists the raw dumps, but old commit 522c918 still lists mtd0 to mtd5, including the 50,331,648-byte mtd5 file. Files from that commit still download (tried with mtd0 and mtd1 only) |
| Stock 2.2 init scripts | S92 hook, K90adb, S99 and the early exit in rcS are as reported |
| Commands used in the runbook | id, find, grep, dmesg, sleep, sha256sum, amixer exist in the 2.2 rootfs |
| Local adb | Google signature valid (team EQHXZ8M8AV), version 37.0.3; not run |
| Saber 2022 boot log | Contains error lines for both DAC types, so the runbook does not use them to decide |

I did not open the contents of mtd5. That it holds Wi-Fi passwords comes from the dump inventory and team log #79.

## Conflicts and how they were settled

| Topic | Earlier statement | Used |
|---|---|---|
| Changing output port | audio: set volume low, switch, restore | Stop, switch, set volume again (verify-a) |
| Low sample rates | audio: open at the file's rate | Resample below 32 kHz (verify-a) |
| Screen updates | display: union of the last two frames | Separate record per buffer (verify-a) |
| Frame transfer time | display: about 8.2 ms | Unproven (verify-a) |
| Kernel size | hw: 3,377,170 bytes | 3,377,228 including header (verify-a) |
| Serial pad labels | hw: labelled on the photo | Added by the photo's author, not printed on the board (verify-a) |
| Updater checks | firmware: unknown; recovery: MD5 only; community: no model check | Name, date and MD5 on this unit (verify-b) |
| Downgrades | firmware: no Saber below 2.0 | 1.0 to 1.2 never on a Saber; before 2.0 never on a Saber 2022 (verify-b) |
| Recovery key | firmware: differs by bootloader | Refuted; Volume+ (verify-b) |
| USB boot key | community: disputed | Previous is better supported, still untested (verify-b) |
| First version with ES9219 | verify-a: 2.0 not inspected | 2.0 has it; 1.7 does not (firmware, verify-b) |
| Device connection | brief: not connected | Connected and read later that day (team log #64, #75) |
| Testing through /ui_data/player | README: "without flashing anything" | No image is flashed, but creating the file writes the rootfs |

## Changes to the recovery role's runbook

- Removed comments after commands, because an interactive zsh can pass them on as arguments.
- Renamed the helper, because `r` is a built-in zsh command.
- Added a check that the output folder is ignored by git, because .gitignore now has exceptions.
- Added device-side hashes of mtd0 to mtd3, and the refresh-rate measurement.
- The DAC line can appear when an output is selected, so playback is not required.

These changes were not run against the device.

## Still unverified

- The unit's revision. The bootloader (Dec 2020) and recovery (Jun 2020) dates suggest it is not a Saber 2022 (inferred).
- Recovery start, USB boot, the start-up hook, frame rate, and all audio behaviour on hardware.
- The quoted owner request to publish mtd5. I saw it only in the commit message and team log.
