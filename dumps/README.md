# Device dumps

Stock flash backup from the test unit, taken read-only over adb before any
boot-ROM work.

Tracked here:

- `2027-01-01-stock/mtd0-uboot.bin` — U-Boot SPL + U-Boot (512 KiB)
- `2027-01-01-stock/mtd1-logo.bin` — boot logo (2.5 MiB)
- `2027-01-01-stock/mtd2-kernel.bin` — stock 2.2 kernel uImage padded to 6 MiB
- `2027-01-01-stock/mtd3-recovery.bin` — recovery/Updater uImage (7 MiB)
- `2027-01-01-stock/mtd4-rootfs.bin` — stock rootfs UBI (64 MiB)
- `2027-01-01-stock/mtd5-data.bin` — `/data` UBI (48 MiB; contains personal
  Wi-Fi credentials/MAC data/media metadata, committed at owner's request)
- `2027-01-01-stock/SHA256SUMS` — SHA-256 of all six stock MTD partitions
- `2027-01-01-stock/INVENTORY.md` — partition sizes, validation and notes

**Not tracked:**

- `parts/` — redundant 1 MiB verification chunks of mtd2–5. Not needed; the
  full partitions and checksums are sufficient.

mtd0–5 contain vendor binaries (bootloader, logo, recovery, rootfs, user data)
and the stock kernel without matching HiBy kernel source. They are included
here as a unit-specific backup/reference; see the repository licence note
before redistributing them further.
