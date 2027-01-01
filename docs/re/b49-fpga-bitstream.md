# b49 — HBC3000 / Gowin GW1N-1 FPGA bitstream format and loader

Role: `b49-fpga-bitstream`. Date: 2027-01-01. Static analysis only; no device, adb, USB, network, or firmware execution.

Labels used below: **observed** = read directly from the binary/ELF; **inferred** = conclusion from observed bytes/code; **unknown** = not established.

## 0. Bottom line

1. **Observed:** every stock kernel carries one raw 44,032-byte (`0xAC00`) FPGA bitstream for the Gowin GW1N-1 (`IDCODE 0x0900281b`) at kernel VMA `0x806d1000` in v2.2. It is plaintext (no encryption/keying found), not a separate file in the rootfs, and has no compression wrapper inside the kernel.
2. **Observed:** the kernel loader is `hbc3000_program_ram()` (`0x8040bc20` in v2.2), called by `hbc2500_enable()` (`0x8040c6ac`). It bit-bangs JTAG over GPIOs, checks IDCODE and USERCODE, then clocks the whole 44,032-byte buffer into the FPGA (172 pages × 256 bytes), with interrupts disabled. It is invoked lazily when an output/DSP mode is selected, not at driver probe.
3. **Observed:** there are exactly **two** embedded bitstream variants across all complete kernels available locally:
   - fw **1.1 / 1.2**: USERCODE `0xd87c`, SHA-256 `8b19c0417743a29a4122873078838e5bfb23396e41f077e691c4840b2be2f842`.
   - fw **1.3 / 1.4 / 1.6 / 1.7 / 2.0 / 2.2** and the mtd3 recovery kernel: USERCODE `0xf387`, SHA-256 `b962dd00fe64b883e37a004ed4aa9c10a656004f51f847f7224b13b9a52338be`.
   The change happens exactly at the first 1.3 kernel (also the first kernel with the ES9218 driver), but no causal link is proven.
4. **Observed:** the bitstream container is parseable: **48-byte header + 274 fixed 160-byte frame records + 144-byte footer**. A frame is `6-byte prefix + 152-byte payload + 2-byte CRC16` (little-endian). Frames 1–273 validate with CRC-16/ARC-style polynomial `0x8005` (reflected `0xA001`), init `0x0000` over prefix+payload (equivalent to init `0x8F01` over the 152-byte payload only). Frame 0 is special (see §3.3). **Observed:** all 274 frames validate in both variants. The footer also carries the Gowin `0x0a 00 00 00 <32-bit big-endian USERCODE>` command; this matches the parsing rule in the independent open R3 Pro II HBC3000 driver (`third_party/audio/hck/.../sa_sound_hbc3000.c`, different model, protocol-level reference only).
5. **Scope of parsing:** extraction, header/footer fields, framing, and CRCs are fully recoverable. Meaning of the 152-byte payload config bits and the exact bit-to-fabric mapping are **not** decoded here; that needs Gowin's device database (not present locally). The bitstream identifies the architecture as GW1N-family/GW1N-1 via magic `"GW1N"` and IDCODE `0x0900281b`.

## 1. Inputs and locations

All paths under `/Users/zeus/hub/hiby-r3-pro/` unless noted.

| Artifact | Role | Relevant fact |
|---|---|---|
| `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf` | reconstructed unstripped v2.2 kernel | `.kernel` VMA `0x80010000`, file offset `0x124`, size `0x71c004`; bitstream VMA `0x806d1000`, **ELF file offset `0x6c1124`** |
| `firmware/firmware/schrodienieur-v2.2-mirror/iso/UIMAGE.BIN` | stock 2.2 uImage | uImage header 64 B; payload gzip (uImage `comp=1`), decompresses to 7,454,724 B; decompressed bitstream offset **`0x6c1000`** |
| `dumps/2027-01-01-stock/mtd2-kernel.bin` | on-device 2.2 kernel dump | identical decompressed kernel SHA-256 prefix `3a9f76d8b0a81376…`; bitstream identical |
| `firmware/firmware/hiby-ota-ranges/v2.0/UIMAGE.BIN` | fw 2.0 kernel | same bitstream bytes as 2.2 |
| `firmware/firmware/hiby-ota-ranges/v1.7/UIMAGE.BIN`, `firmware/verify-b/hiby-ota-parts/v1.3-UIMAGE.BIN`, `v1.4`, `v1.6` | fw 1.3–1.7 kernels | same bitstream bytes as 1.3/2.2 |
| `firmware/firmware/mediafire-1.1/iso/UIMAGE.BIN`, `firmware/firmware/mediafire-1.2/iso/UIMAGE.BIN` | fw 1.1/1.2 kernels | the older bitstream variant |
| `dumps/2027-01-01-stock/mtd3-recovery.bin` | recovery uImage | gzip-compressed recovery kernel; contains same `0xf387` bitstream at decompressed offset `0x6caf80` (VMA `0x806daf80`) |
| `firmware/firmware/v2.2-mirror-extracted/` | rootfs | no separate 44,032-byte or `GW1N`-named bitstream file found; bitstream lives only in the kernel |
| `third_party/audio/hck/boards/r3proii/modules/sa_sound_hbc3000/sa_sound_hbc3000.c` | open R3 Pro II HBC3000 driver (X1600, 4.4.94; **different model**, not stock R3 Pro) | protocol-level corroboration only: JTAG instruction names/values, GW1N-1 USERCODE-mismatch behavior, Gowin `0x0a` USERCODE command at end of configuration |

**Extraction formula (observed):** for a decompressed kernel image loaded at `0x80010000`, the bitstream is `image[0x6c1000 : 0x6c1000 + 0xac00]` (v2.2/2.0/1.4 etc.); check for the `"GW1N"` magic because link offsets shift slightly between firmware versions. In the reconstructed ELF, `file_offset = 0x124 + 0x6c1000 = 0x6c1124`, length `0xac00`.

## 2. Firmware version comparison

All complete kernels checked were decompressed from uImage. For each, the `GW1N` magic found at rawoffset below gives VMA `0x80010000 + raw_offset`. Driver addresses are from the v2.2 symbol table (for v2.2 only); older-kernel id-check addresses were found by instruction-pattern scan.

| Kernel | `GW1N` raw offset | Bitstream VMA | USERCODE (header+4) | Bitstream SHA-256 | Loader expected USERCODE (code) |
|---|---:|---:|---|---|---|
| fw 1.1 | `0x6ba810` | `0x806ca810` | `0xd87c` | `8b19c041…2be2f842` | `0xd8 0x7c` (at `0x8040a4c0/0x8040a4c8`) |
| fw 1.2 | `0x6bc360` | `0x806cc360` | `0xd87c` | same as 1.1 | `0xd8 0x7c` (at `0x8040a6f0/0x8040a6f8`) |
| fw 1.3 | `0x6bed70` | `0x806ced70` | `0xf387` | `b962dd00…9a52338be` | `0xf3 0x87` (at `0x8040c380/0x8040c388`) |
| fw 1.4 | `0x6c0d70` | `0x806d0d70` | `0xf387` | same as 1.3 | `0xf3 0x87` (`0x8040c510/0x8040c518`) |
| fw 1.6 | `0x6c0d80` | `0x806d0d80` | `0xf387` | same as 1.3 | `0xf3 0x87` (`0x8040c790/0x8040c798`) |
| fw 1.7 | `0x6beed0` | `0x806ceed0` | `0xf387` | same as 1.3 | `0xf3 0x87` (`0x8040c900/0x8040c908`) |
| fw 2.0 | `0x6c0ff0` | `0x806d0ff0` | `0xf387` | same as 1.3 | `0xf3 0x87` (`0x8040bb40/0x8040bb48`) |
| fw 2.2 / mtd2 | `0x6c1000` | `0x806d1000` | `0xf387` | same as 1.3 | `0xf3 0x87` (`0x8040bca0/0x8040bca8`, `0x8040be00/0x8040be0c`) |
| recovery mtd3 | `0x6caf80` | `0x806daf80` | `0xf387` | same as 1.3 | strings present; identical bytes |

- **Observed:** fw 1.1 and 1.2 are byte-identical (full bitstream SHA-256 equal). fw 1.3, 1.4, 1.6, 1.7, 2.0, 2.2, and recovery are byte-identical to each other.
- **Observed:** old vs new differ in 6,076 bytes. Inside the container, only header offset `0x04–0x05` (USERCODE) and footer offset `0xab90–0xab91` (repeated USERCODE) differ outside the frame area; 251 of 274 frame records differ, 23 are identical.
- **Inferred:** the 1.3 change is a real FPGA logic update (design bitstream), not just a user-code stamp. Its coincidence with the first ES9218-capable kernel is suggestive but not proven.
- Not checked: fw 1.0 and 1.5 kernels (only partial OTA downloads present locally).

## 3. Bitstream container format (observed, 44,032 bytes)

### 3.1 Overall layout

| Range | Size | Content |
|---|---:|---|
| `0x0000–0x002f` | 48 B | Header |
| `0x0030–0xab6f` | 274 × 160 B (43,840 B) | Frame records, each 6 B prefix + 152 B payload + 2 B CRC16 |
| `0xab70–0xabff` | 144 B | Footer/trailer |

Total = `48 + 274*160 + 144 = 44,032` bytes = `0xAC00`.

### 3.2 Header (48 bytes, offsets relative to `GW1N`)

Values are common to both variants except offset `0x04–0x05`.

| Offset | Bytes (v1.3+/v2.2) | Notes |
|---:|---|---|
| `0x00` | `47 57 31 4e` | ASCII `GW1N` magic; family identifier |
| `0x04` | `f3 87` (old: `d8 7c`) | 16-bit USERCODE, big-endian byte order; matches JTAG `read_code(0x13)` result |
| `0x06` | `ff ff` | constant |
| `0x08` | `a5 c3 06 00` | constant; semantics unknown |
| `0x0c` | `00 00` | constant |
| `0x0e` | `09 00 28 1b` | 32-bit device IDCODE `0x0900281b` (GW1N-1), big-endian; matches JTAG `read_code(0x11)` check |
| `0x12` | `10 00` | constant |
| `0x14` | `00 00 00 00 00 00` | constant |
| `0x1a` | `51 00` | constant |
| `0x1c` | `ff ff ff ff ff ff` | constant 6-byte filler/sync token |
| `0x22` | `0b 00 00 00 d2 00` | constant; semantics unknown |
| `0x28` | `ff ff ff ff ff ff` | constant 6-byte filler/sync token |
| `0x2e` | `12 00` | constant |

All header bytes other than USERCODE are identical from fw 1.1 through 2.2 and recovery; treat them as fixed GW1N-1 header/toolchain constants.

### 3.3 Frame records (274 × 160 bytes)

Frame `k` (0..273) starts at `0x30 + k*0xa0`.
- record offset `0x00–0x05`: prefix.
  - **frame 0** (`0x30–0x35`): `00 00 3b 80 01 12`.
  - **frames 1–273**: `ff ff ff ff ff ff`.
- record offset `0x06–0x9d`: 152-byte configuration payload.
- record offset `0x9e–0x9f`: 16-bit CRC, stored little-endian.

**CRC rule (observed):**
- Algorithm: CRC-16/ARC-style, reflected polynomial `0x8005` (shift-right implementation with reflected constant `0xA001`), initial value `0x0000`, no final XOR.
- Over the 158 bytes **prefix+payload** with init `0x0000`, frames **1–273** validate exactly against the stored little-endian CRC. Because `CRC(ff*6, init=0) = 0x8f01`, this is algebraically identical to `CRC(payload_152, init=0x8f01)`.
- **Frame 0 exception:** the prefix-included init-0 CRC does not match. Frame 0 validates exactly if the CRC is computed over its 152-byte **payload only** with init `0xd7a0`. This anomaly is identical in both 1.1/1.2 and 1.3+/2.2 bitstreams, so it is a format/tool property, not a bitstream bug. The actual generation rule (e.g., first-frame special seed/span) is **unknown**.
- **Result:** 274/274 frame CRCs verify in both variants using the frame-0 exception; 273/274 using the uniform prefix+payload rule.

**Payload statistics on the two variants:**

| Variant | Nonzero payload bytes | All-zero payload frames | Frames differing old↔new |
|---|---:|---:|---:|
| fw 1.1/1.2 | 1,202 | 102 | — |
| fw 1.3+/2.2 | 5,403 | 23 | 251 (23 identical) |

The payloads are not compressed: zero runs repeat at the 160-byte frame period, and frame CRCs cover plaintext bytes. The 274 records likely correspond one-to-one with GW1N-1 configuration frames/rows (**inferred**; consistent with device size, but no vendor map is available to prove bit positions).

### 3.4 Footer (144 bytes, `0xab70–0xabff`)

| Offset | Bytes | Notes |
|---:|---|---|
| `0xab70` | `ff` × 24 | padding |
| `0xab88` | `34 73` | constant across variants; semantics unknown |
| `0xab8a` | `0a 00 00 00` | Gowin `0x0a` command (set USERCODE); same command documented in open R3 Pro II driver |
| `0xab8e` | `00 00 f3 87` (old: `00 00 d8 7c`) | 32-bit big-endian USERCODE `0x0000f387` / `0x0000d87c`; this is the value read back by JTAG `0x13` |
| `0xab92` | `ff` × 8 | padding |
| `0xab9a` | `08 00 00 00` | constant |
| `0xab9e` | `ff` × 98 | padding |

Old vs new footer differs only in the 32-bit USERCODE value (bytes `0xab90–0xab91`). The `0x0a 00 00 00` command at `0xab8a` matches the usercode extraction rule in `third_party/audio/hck/.../sa_sound_hbc3000.c` (`hbc3000_fw_usercode`: find last `0a 00 00 00` within final 1 KiB, read next 4 bytes big-endian, followed by `0xff` padding); the header's 2-byte USERCODE at `0x04–0x05` is another copy of the same value.

### 3.5 Encryption / parseability

- **Observed:** plaintext, not encrypted. There is no AES ciphertext structure or key material; config frames show device-typical sparse/zero patterns and all CRCs validate. The loader writes the bytes directly without decrypting.
- **Observed:** container framing, header fields, USERCODE/IDCODE fields, and per-frame CRC are parseable with a short script (below).
- **Unknown / not parseable locally:** semantics of the opaque header/footer constants and the bit-level mapping of the 152-byte payloads to GW1N-1 LUT/FF/IO/routing configuration. That requires Gowin's bitstream database (e.g., open-source `apicula` tables, not present in this workspace).

## 4. Kernel loader (observed in v2.2 ELF; labels from kallsyms)

### 4.1 Driver/data structures

- Driver: platform driver named `hbc2500` (string at `0x806134f8`; `platform_driver` struct at `0x806dbc04`, probe `0x8040bf14`, remove `0x8040be90`; registered by `hbc3000_driver_init` `0x8040bec8`, called as initcall).
- Platform device data: pointer at `0x806977b8` → `0x80697958`. `hbc3000_probe` reads `pdev->dev.platform_data` (`0x68(a0)`) into global `0x807812e0`.
- **Platform-data layout at `0x80697958`** (observed from probe accesses, values at file raw offset `addr-0x80010000`):

| Offset | Value / GPIO | Meaning |
|---:|---|---|
| `+0x00` | `0x8001211c` (`hbc2500_port_init`) | function pointer called by probe |
| `+0x04` | `0x80011ea0` (`hbc2500_port_done`) | function pointer |
| `+0x08` | `0x8001207c` (`hbc2500_hw_enable`) | power enable/disable function pointer |
| `+0x18` | GPIO `0x2e` = 46 | JTAG TDI (output, init 0) |
| `+0x1c` | GPIO `0x2c` = 44 | JTAG TDO (input) |
| `+0x20` | GPIO `0x2d` = 45 | JTAG TMS (output, init 0) |
| `+0x24` | GPIO `0x2f` = 47 | JTAG TCK (output, init 0) |
| `+0x28` | GPIO `0x29` = 41 | `GPIO_HBC3000_PIN_CS` |
| `+0x2c` | GPIO `0x2a` = 42 | `GPIO_HBC3000_PIN_CLK` |
| `+0x30` | GPIO `0x28` = 40 | `GPIO_HBC3000_PIN_SDO` |
| `+0x34` | GPIO `0x27` = 39 | `GPIO_HBC3000_PIN_RESET` |

Probe requests all eight GPIOs with strings at `0x8067be24`/`0x8067be5c`/`0x8067be94`/`0x8067becc` (JTAG TDI/TDO/TMS/TCK) and `0x8067bf04`/`0x8067bf48`/`0x8067bf84`/`0x8067bfc0` (RESET/SDO/CLK/CS), sets directions (TDO input; all others outputs, CS initialized high), then calls `hbc2500_port_init` (requests GPIO43 and GPIO72 as outputs low), installs JTAG pin numbers via `hbc3000_set_jtag_io` (`0x8040bbf0`), which saves TDO/TDI/TCK/TMS at globals `0x807812c0/c4/c8/cc` and lights a direct-GPIO base `0xb0010000` at `0x807812d0`.
- `jtag_gpio_set_value` (`0x8040b830`) writes the GPIO set/clear registers directly at `0xb0010000 + (gpio/32)*0x100 + 0x44` (set) or `+0x48` (clear) rather than using gpiolib. `jtag_tms` (`0x8040b880`), `jtag_reset` (`0x8040b990`), `jtag_write_inst` (`0x8040ba00`), `jtag_read_code` (`0x8040bb1c`) are bit-banged on these GPIOs.

### 4.2 Call path and when the bitstream is loaded

- `hbc2500_enable` (`0x8040c6ac`) is the only caller of `hbc3000_program_ram` (direct `jal` at `0x8040c7bc`).
- Callers of `hbc2500_enable` (xrefs): `0x8040c900` (`hbc3000_resume`), `0x8040da00` and `0x8040da18` (`set_dsp_mode` at `0x8040d9a4`, reached from `set_output` at `0x8040e0e4`), `0x8040e968` and `0x8040e980` (`set_dsp_mode` at `0x8040e910`, reached from `r3pro_set_output` at `0x8040eb3c`). In both output selectors, mode 0 calls `hbc2500_disable`; modes 1/2 call `hbc2500_enable` (+ `hbc2500_start` for mode 2). So the first output/DSP selection that needs the FPGA triggers programming; **nothing is programmed in probe**.
- `hbc2500_enable` behavior (observed):
  1. Prints `[HBC3K] hbc3000_enabled` (`0x8067c0c0`) and if global enabled byte `0x807812e4 != 0`, skips programming and only writes control register(s) (`hbc3000_spi_write`).
  2. On first enable: drives pins to idle (CS=1, CLK=1, SDO=0, RESET=0), sets pinmux of GPIO36 (`0x24`) to function 6 (`jz_gpio_set_func(0x24,6)`), calls platform `hw_enable(1)`.
  3. `hbc2500_hw_enable` (`0x8001207c`): for enable=1, sets GPIO72 (HBC 1.2 V) high, waits 11 × 1000 µs, then sets GPIO43 (HBC power) high; for enable=0 reverses order with the same delay. GPIO43/72 were requested as outputs by `hbc2500_port_init`.
  4. Waits 51 × 1000 µs (`s1=0x33` loop) then attempts up to **3** calls to `hbc3000_program_ram`, printing `[HBC3K] hbc3000_program_ram %d` (`0x8067c0dc`) with attempt index. On nonzero return it toggles `hw_enable(0)`, `msleep(1000)`, `hw_enable(1)`, waits ~51 ms, and retries. On success it breaks out; after 3 failures it leaves the FPGA powered off and returns 0.
  5. Restores GPIO36 pinmux to function 1. On success (`s1 != 3`) it programs HBC control words via `hbc3000_spi_write` (`0x8040c17c`), calls `hbc2500_set_samplerate(global)`, sets enabled flag `0x807812e4 = 1`, returns 1.
- `hbc2500_disable` (`0x8040c34c`) drives CS/CLK/SDO/RESET low, calls `hw_enable(0)`, clears enabled flag `0x807812e4 = 0`, prints `[HBC3K] hbc3000 disable`. `hbc3000_suspend` (`0x8040c404`) calls `hbc2500_disable` if enabled; `hbc3000_resume` (`0x8040c8d4`) calls `hbc2500_enable` only if the enabled flag is still 1. Since disable clears the flag, a suspend→resume cycle will not re-enable it unless something later sets it; this static quirk is worth guarding in custom power code (**observed code; runtime effect unverified**).
- `hbc2500_start` (`0x8040c2fc`) sets the RESET pin field (+0x34, GPIO39) high; `hbc2500_stop` (`0x8040c324`) sets it low.

### 4.3 `hbc3000_program_ram` (`0x8040bc20`) step by step

1. `arch_local_irq_save` (interrupts disabled for the entire transfer); save IRQ state in `s3`.
2. `jtag_reset()` (`0x8040b990`): TMS high, 8 TCK pulses, then TMS low/idle.
3. `jtag_read_code(0x11)` (JTAG IDCODE): prints `hbc3000 id code:0x%x` (`0x8067bd34`); requires value `0x0900281b`, else prints `id code error` (`0x8067bd4c`), returns `-1`.
4. `jtag_read_code(0x13)` (USERCODE, 16-bit result): prints `pre check user code ok:%x` (`0x8067bd5c`) if it equals the expected variant value (`0xf387` in v2.2; `0xd87c` in 1.1/1.2). **If already equal, returns 0 without reprogramming.**
5. Otherwise clears state, calls `jtag_reset`, and writes JTAG instruction bytes in order via `jtag_write_inst`: **`0x3c, 0x3c, 0x15, 0x05, 0x05, 0x3a, 0x15, 0x17`**. Per the open R3 Pro II driver's Gowin instruction definitions, these are `REPROGRAM, REPROGRAM, CONFIG_ENABLE, ERASE_SRAM, ERASE_SRAM, CONFIG_DISABLE, CONFIG_ENABLE, WRITE_SRAM`; `jtag_write_inst` shifts 8 bits LSB-first with 300 µs/500 µs delays and drives TMS on bit 7.
6. `idle_to_shift_dr()` then 500 µs delay. Program loop: constant bitstream base `0x806d1000` (loaded by `lui v0,0x806d; addiu v0,v0,0x1000` at `0x8040bd1c–0x8040bd24`). For `page = 0..0xab` (172 pages), for each of 256 bytes, shifts each byte **MSB-first (bit7→bit0)** into TDI with TCK low→high transitions via `jtag_gpio_set_value` (direct MMIO). Total = `0xac * 0x100 = 0xac00` bytes = 44,032.
7. 500 µs delay, TMS exit sequence (1,1,0), `jtag_write_inst(0x3a)`, `jtag_write_inst(0x02)`, `jtag_reset()`, then reads USERCODE (`jtag_read_code(0x13)`) and checks again against `f387`/`d87c`. Logs `user code ok:%x` (`0x8067bd78`) or `user code error::%x, should be:%x%x` (`0x8067bd8c`).
8. Reads `jtag_read_code(0x41)` and logs `status code: %x` (`0x8067bdb4`).
9. Restores IRQ state and returns 0. **Observed code quirk:** both success and post-program USERCODE mismatch converge on `move s0, zero` at `0x8040be50`, so a post-program USERCODE error still returns 0; only an IDCODE mismatch returns -1. Therefore `hbc2500_enable`'s 3-retry loop is triggered only by IDCODE failure, not by a post-program USERCODE error. Corroboration: the independent open R3 Pro II driver has the comment *"The GW1N-1 reports a user code that does not match and works"* and likewise returns success for `IDCODE_GW1N_1`, so this is expected GW1N-1 behavior rather than a simple R3 Pro coding slip (still static-only; hardware consequence untested).

### 4.4 JTAG command summary

Instruction names below are from the open R3 Pro II `sa_sound_hbc3000.c` definitions; observed R3 Pro v2.2 code uses the same instruction numbers/sequence.

| Instruction | Direction | Meaning |
|---:|---|---|
| `0x11` | read | IDCODE (expect `0x0900281b`, GW1N-1) |
| `0x13` | read | USERCODE (expect `0xf387` or `0xd87c`) |
| `0x41` | read | STATUS, printed only (`status code: %x`) |
| `0x15` | write | `CONFIG_ENABLE` |
| `0x05` | write | `ERASE_SRAM` |
| `0x3a` | write | `CONFIG_DISABLE` |
| `0x3c` | write | `REPROGRAM` |
| `0x17` | write | `WRITE_SRAM` |
| `0x02` | write | `NOOP` |

Sequence before shifting the 44,032 bytes: `0x3c, 0x3c, 0x15, 0x05, 0x05, 0x3a, 0x15, 0x17`; sequence after shifting: `0x3a, 0x02`, then `jtag_reset` and USERCODE/STATUS reads.

The instruction bytes are shifted LSB-first (8 bits); 32-bit reads shift out LSB-first and sample TDO; payload bytes are shifted MSB-first. Timing uses `__udelay(0x1f4)` (500 µs) around the stream and 300 µs (`0x12c`) around instruction writes.

## 5. Reproducible extraction / parse check

Static Python example (run with `python3 -I`; no firmware execution):

```python
import gzip, struct, hashlib, sys
uimage = open(sys.argv[1], 'rb').read()          # or raw extracted kernel
d = gzip.decompress(uimage[64:64 + struct.unpack('>I', uimage[12:16])[0]]) if uimage[:4] == b'\x27\x05\x19\x56' else uimage
o = d.index(b'GW1N')
bs = d[o:o + 0xac00]

def crc16(data, init):
    c = init
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ (0xA001 if c & 1 else 0)
    return c & 0xffff

assert bs[:4] == b'GW1N'
assert struct.unpack('>I', bs[0x0e:0x12])[0] == 0x0900281b
for k in range(274):
    s = 0x30 + k * 0xa0
    rec = bs[s:s + 160]
    got = int.from_bytes(rec[0x9e:0xa0], 'little')
    payload = rec[0x06:0x9e]
    want = crc16(payload, 0xd7a0) if k == 0 else crc16(payload, 0x8f01)
    assert got == want, k
print(hashlib.sha256(bs).hexdigest(), len(bs))
# -> b962dd00fe64b883e37a004ed4aa9c10a656004f51f847f7224b13b9a52338be 44032  (fw 1.3+)
# -> 8b19c0417743a29a4122873078838e5bfb23396e41f077e691c4840b2be2f842 44032  (fw 1.1/1.2)
```

The extracted bytes are not committed to the repo (boundary: no raw vendor dump edits); only this report records the offset/length/hash.

## 6. Confidence summary

| Claim | Evidence | Confidence | Label |
|---|---|---|---|
| v2.2 bitstream is 0xAC00 bytes at VMA `0x806d1000` (ELF file offset `0x6c1124`, decompressed raw offset `0x6c1000`) | `GW1N` magic at raw offset; driver literal `0x806d1000`; loop `172×256`; SHA-256 | high | observed |
| Device is Gowin GW1N-1, IDCODE `0x0900281b` | header bytes `0x0e–0x11`; kernel IDCODE check; `GW1N` magic | high | observed (IDCODE), documented (part mapping via audio role) |
| Two bitstream variants: 1.1/1.2 (`0xd87c`) vs 1.3+ (`0xf387`) | SHA-256 per firmware kernel; USERCODE checks in each loader; recovery bitstream identical to 1.3+ | high | observed |
| Container = 48 B header + 274×160 B frames + 144 B footer | size math; `ff` sync runs; CRC validation 274/274 | high | observed |
| Frame CRC is reflected poly 0x8005, init 0 over prefix+payload (or init 0x8f01 over payload), little-endian; frame 0 uses init 0xd7a0 over payload | exact matches for all frames in both variants | high | observed |
| Loader is bit-banged JTAG, interrupts off, lazy first enable, powered via GPIO72→GPIO43, 3 attempts | disassembly of `hbc3000_program_ram`/`hbc2500_enable`/`hbc2500_hw_enable`; call graph | high | observed |
| JTAG instruction meanings and footer `0x0a` USERCODE command | observed stock code plus open R3 Pro II `sa_sound_hbc3000.c` definitions/parser (different model, protocol-level) | high for command/format, medium for exact naming transfer across models | observed/corroborated |
| Payload frames map to GW1N-1 configuration rows/bits | frame count/format consistency only | medium | inferred |
| Header/footer constant semantics; frame-0 CRC seed reason; bit-level config layout | not decoded; no vendor database | low/unknown | unknown |
| 1.3 bitstream change was for ES9218 support | timing coincidence with 1.3 driver addition | low | inferred |

## 7. Open questions

1. What do the remaining fixed header/footer constants (`a5 c3 06 00`, `51 00`, `0b 00 00 00`, `d2 00`, `12 00`, `34 73`, `08 00 00 00`) mean? (The `0a 00 00 00` field at `0xab8a` is now identified as the Gowin USERCODE command; the others are not decoded.) Are they toolchain version, device configuration options, or serial protocol tokens?
2. Why is frame 0's CRC seed `0xd7a0` (payload-only) / why does its 6-byte prefix differ (`00 00 3b 80 01 12` vs `ff×6`)? Is frame 0 a header/start-up frame rather than a normal config frame?
3. What is the exact bit order/packing and row mapping of the 152-byte payloads? Can they be decoded with an apicula/Gowin database to recover the FPGA design (audio clock/DSD logic)? Not attempted offline.
4. Were fw 1.0 and 1.5 kernels using the 1.1/1.2 (`0xd87c`) or 1.3+ (`0xf387`) bitstream? Not checked (only partial OTA files locally).
5. What functional difference do the 251 changed frames make? No netlist-level diff possible here.
6. Static quirk: suspend clears the enabled flag via `hbc2500_disable`, while resume only calls `hbc2500_enable` if the flag is set — confirm on hardware whether audio re-enables through another path after suspend.
7. Redistribution/legal status of the extracted Gowin bitstream is unknown (vendor IP); same caution as audio role's kernel-replacement risk.
