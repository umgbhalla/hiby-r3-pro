# Device dumps

Raw device dumps are local-only and git-ignored. They can contain personal data
(serial, MAC addresses, Wi-Fi credentials, media library) and third-party
binary code (U-Boot, vendor rootfs, recovery, kernel without corresponding
source). Only checksums and sanitized inventory notes belong in this repo.

Tracked files under this directory:

- `2027-01-01-stock/SHA256SUMS` — SHA-256 of the six stock MTD partitions.
- `2027-01-01-stock/INVENTORY.md` — partition sizes, validation results and
  publishing notes.

Raw files stay under the same filenames locally so `shasum -a 256 -c` works.
The `parts/` directory holds redundant 1 MiB verification chunks and is not
needed in the repo.
