# Stock flash dump inventory (2027-01-01)

Read-only full MTD backup taken over adb from the user's HiBy R3 Pro before any
boot-ROM work. mtd0–5 and checksums are tracked in git at the owner's request;
the redundant `parts/` chunks stay local and ignored.

## Files

| mtd | Name | Offset | Size | SHA-256 | Content | Tracked? |
|---|---|---|---|---|---|---|
| 0 | uboot | 0x0000000 | 512 KiB (524,288 B) | `547c9046a57205110c15f18eb7e0493eb834c861c841697d5c641e53bfa0d54a` | U-Boot SPL 2013.07 (Dec 12 2020) + U-Boot; bootargs placeholders, no device serial/MAC found in strings | Yes |
| 1 | logo | 0x0080000 | 2.5 MiB (2,621,440 B) | `61e3e8d3ce1da6fcf6b23f749eec09959c27e7d3df843c6fe7c8911b30e7cb7c` | Boot logo image (no readable personal strings) | Yes |
| 2 | kernel | 0x0300000 | 6 MiB (6,291,456 B) | `c197da174fd31bc8a3398d4b85453e6ba8f8b6c936178304baaf46b19b763e21` | Linux 3.10.14 uImage; first 3,377,228 B identical to stock 2.2 mirror `UIMAGE.BIN`, rest 0xFF padding | Yes |
| 3 | recovery | 0x0900000 | 7 MiB (7,340,032 B) | `7d3b95399b232d7fd766525cc271dcad849359ccab87e61f6199fd3070de42b7` | Linux 3.10.14 uImage, stock Updater (not present in public OTA packages) | Yes |
| 4 | rootfs | 0x1000000 | 64 MiB (67,108,864 B) | `7a74abb23b0b54a21058c1ec6a38a7e251c1798ae103eff753719a024640a17c` | UBI/UBIFS stock 2.2 rootfs; contains vendor binaries, shared SSH host keys and a foreign `authorized_keys` | Yes |
| 5 | data | 0x5000000 | 48 MiB (50,331,648 B) | `e8519499688f08698c726d4e3dc0cf8d0f48b5f039a48941552203550370157b` | UBI/UBIFS `/data`; contains personal Wi-Fi SSIDs, PSKs, BSSID/MAC data and media database | Yes (owner request) |

`parts/` contains 125 MiB of 1 MiB chunks plus `.ok` markers. Concatenating the
chunks for mtd2, mtd3, mtd4 and mtd5 reproduces the full-file SHA-256 values
above, so the chunks are redundant local verification data and are not tracked.

## Validation performed

- `shasum -a 256 -c SHA256SUMS`: all six files OK.
- Concatenated `parts/mtd{2,3,4,5}/*.bin` hashes match the full partitions.
- `mtd2-kernel.bin` prefix equals stock 2.2 mirror `UIMAGE.BIN`
  (`f93e7bf62aa73a05598718a119ee9dc1afac08ff6ef5d4b8fabc479625a5f941`),
  differing only by 0xFF fill to the 6 MiB partition end.
- Partition sizes total exactly 128 MiB, matching the NAND layout in
  `docs/research/hw.md` and `docs/research/firmware.md`.

## Privacy note

`mtd5-data.bin` contains personal Wi-Fi SSIDs/PSKs and media data and is
published here at the owner's explicit request. Anyone who can read the repo
can read those credentials; rotate them if the repo is made private again.
The ignored `parts/` chunks are redundant local verification data.
