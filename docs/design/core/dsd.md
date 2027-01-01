# DSD: readers, packing, conversion (`app/core/dsd/`)

Owner: core-dsd. Date: 2027-01-01. Everything here was tested on the host only. **Nothing has run on the device**, and the MIPS binaries were built but not executed.

## 1. What is there

| File | Holds |
|---|---|
| `dsd_file.c` | DSF and DFF readers, the `dec_dsd[]` table |
| `dsd2pcm.c` | DSD to PCM converter |
| `dsd_pack.c` | DoP and native packing |
| `dsd_iso.c` | SACD stub: `dsd_iso_tracks` returns `CORE_ERR_UNSUPP` |
| `test/` | host tests, `dsd_tool` (timing, L3, D2 test file), `run.sh` |

No third-party code is used. Linking needs `-lm`.

## 2. Readers

- Accepted: DSF (both bit orders, 4096-byte blocks) and uncompressed DFF, stereo, 2822400, 5644800 or 11289600 Hz.
- Refused with `CORE_ERR_UNSUPP`: DST-packed DFF, mono and multichannel, DSD512, the 48 kHz family (3.072 MHz and up; the HBC clock tables have no entry for it, k06).
- A file with no sound data is `CORE_ERR_CORRUPT`. A truncated file plays up to the cut.
- A frame is one byte per channel. Seeking is exact. A source without `seek` can be read from start to end only.
- `read` fills `max_frames` except at the end of the file.
- DSF: the unused bits of the last byte are replaced by DSD silence (0x69 pattern).
- Not read here: the ID3 tag that DSF files carry at the offset in their header, and DFF `DIIN` text. Tags belong to `library/`.
- Memory: 8 KiB for DSF, under 200 bytes for DFF. Nothing is allocated after `open`.

## 3. Conversion

Output: 44100, 88200 or 176400 Hz, stereo, `int32_t` left-justified. Integer arithmetic only in `dsd2pcm_run`; the filter tables are computed in floating point in `dsd2pcm_new`.

| Stage | Rate | Filter (Kaiser windowed sinc, 120 dB design) |
|---|---|---|
| 1 | DSD to 352.8 kHz | table lookup per input byte: 10, 20 or 40 bytes (DSD64, 128, 256), cutoff 176.4 kHz |
| 2 | to 88.2 kHz | 103 taps, cutoff 44.1 kHz, flat to 30 kHz |
| 2 | to 176.4 kHz | 59 taps, cutoff 60 kHz, flat to 36 kHz |
| 3 | 88.2 to 44.1 kHz | half-band, 169 taps of which 85 are not zero, flat to 20 kHz |

- The corner frequencies are design values. Measured: gain at 1, 10, 19 and 3 kHz, and rejection of the tones in the table below.
- Level: 100% modulation is full scale, no make-up gain. The SACD reference level (50%) is -6 dBFS. More than full scale clips, it does not wrap.
- Delay is a whole number of output frames: 48 at 44.1 kHz, 13 at 88.2 kHz, 16 at 176.4 kHz, for every DSD rate.
- `in_frames` must be a multiple of `dsd_rate / 8 / pcm_rate` (2 to 32).
- 176.4 kHz output lets through much of the shaped noise of DSD64 above 30 kHz. 88.2 kHz (the default, as in CORE-SPEC) is the better choice.

## 4. Packing

- **DoP**: one 24-bit word per channel from two DSD bytes, marker 0x05 and 0xFA in turn, left-justified in `int32_t`. 176400 Hz for DSD64, 352800 Hz for DSD128. DSD256 does not fit.
- **Native**: a pure reordering set by `dsd_native_layout` (2 or 4 bytes a word, byte order, bit order). **The layout for this device is not known.** k05 shows format 53 as a 16-bit format, while the expected ALSA rate (88200 for DSD64) carries only half of the DSD64 data. Device check D1 decides. Native stays off until then.
- Rules for the sink: DSD silence is 0x69, never zero. In DoP mode silence is DoP frames of 0x69 with the marker running on, and the words must not be scaled, faded or dithered.

## 5. SACD ISO and DST

Not built. No permissively licensed reader or DST decoder is known to us, and there is no disc image here to test our own reader against. `.iso` files do not open. This is a gap against stock.

## 6. Test results (host, macOS, clang)

`sh app/core/dsd/test/run.sh OUTDIR`

- 207106 checks, 0 failed, under ASan and UBSan. 13 injected allocation failures, no crash, no leak.
- Readers: exact bytes, exact seek, short reads, streams, truncation at 400 lengths, a read error at each of the first 40 calls, 40000 rounds of damaged headers and random bytes (20000 from a DSF file, 20000 from a DFF file, each offered to both readers).
- Converter: split calls give the same samples as one call; DSD silence stays below -120 dBFS; full modulation saturates.

Signals come from a 5th order 1-bit modulator in `test/dsd_mod.h`, -6 dBFS sine.

| DSD | gain error at 1 to 19 kHz | THD+N below 20 kHz |
|---|---|---|
| 64 | under 0.001 dB | -102.6 to -103.1 dB |
| 128 | under 0.001 dB | -135 dB |
| 256 | under 0.001 dB | -152 dB |

The same at all three output rates. The figures are the sum of modulator noise and converter error. At DSD64 the modulator probably sets the floor **(inferred)** from the drop at higher rates. These are numbers, not a listening test, and say nothing about the DAC.

Alias rejection (tone above the output Nyquist, -10 dBFS): -119.9 to -150.7 dB over the tested cases.

## 7. CPU and memory

**Host** timing, Apple silicon, `-O2`: 0.3 to 1.1% of one core for any rate pair. This says little about the X1000E.

**Device estimate (inferred, not measured)**, from counting instructions in the MIPS disassembly (about 6 per stage 1 byte, about 10 per FIR tap, because clang moves HI/LO around every `madd`):

| To 88.2 kHz | million instructions a second | share of 1 GHz at 1 to 2 cycles each |
|---|---|---|
| DSD64 | about 135 | 15 to 30% |
| DSD128 | about 175 | 20 to 35% |
| DSD256 | about 260 | 25 to 50% |

176.4 kHz costs about the same. 44.1 kHz adds about 35 million. Cache misses could make DSD256 worse: its table is 40 KB. Check L3 decides which rates are offered. If it is too slow, the first thing to try is a hand-written `madd` loop for stage 2 (about a quarter fewer instructions there), once it can be run on the target.

Heap for one converter: about 20 to 50 KB. Code: about 17 KB of text for the four MIPS objects.

## 8. Open device checks

- **L3** (speed): `dsd_tool.mips bench` times the converter for all nine rate pairs; `dsd_tool.mips decode FILE` times a real file to 88.2 kHz. Neither makes sound.
- Also run `test_dsd.mips` once: it repeats the host tests on the target (it takes a while).
- **D1** (native layout), **D2** (DoP through the FPGA), **D3** (noise at DSD stop) are as in DEVICE-CHECKS.md. **SOUND** checks: ask the owner, headphones out.
- D2 file: `dsd_tool dop dop.raw` writes 10 s of 1 kHz DSD64 at -40 dB as DoP, S24_LE, stereo, 176400 Hz (14 MB).
