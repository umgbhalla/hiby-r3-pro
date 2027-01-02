# decode_lossy: MP3, AAC, Vorbis, Opus

Code: `app/core/decode_lossy/`. Libraries: `app/core/third_party/` (each has a README
with URL, commit and changes). Everything below was run on a Mac (Apple M5) or only
cross-compiled for MIPS. Nothing has run on the player or under a MIPS emulator.

## Design

```text
file -> dec_io -> dec_lossy[] (table.c)
                  |-- ogg.c  -> libogg pages  -> libvorbis 1.3.7 | libopus 1.6.1
                  |-- aac.c  -> MP4 (mp4.h) or ADTS -> libxaac
                  '-- mp3.c  -> own framing and index -> minimp3
```

| Format | Library, licence | Output | Gapless from | Seek |
|---|---|---|---|---|
| MP1/2/3 | minimp3, CC0 | float to 24 bit | Xing/LAME, Lavc, iTunSMPB | frame index, preroll |
| AAC LC, HE v1/v2 | libxaac, Apache 2.0 | 16 bit | MP4 edit data + 962 for SBR | preroll 2, SBR 40 units |
| Vorbis | libvorbis, libogg, BSD | float to 24 bit | granule positions | bisection |
| Opus | libopus fixed, BSD | 24 bit | pre-skip, granule | bisection, 80 ms preroll |

- The AAC decoder question: libxaac (ittiam-systems) is Apache 2.0 and decodes
  AAC-LC and HE-AAC v1/v2, so there is a usable non-GPL decoder.
- The MP4 demuxer is `decode_lossless/dec_mp4.c` behind `mp4.h` (already written there).
- All allocation happens in `open`. The tests count 0 allocations in 40 seeks per file.
- libogg and libvorbis allocate from a capped per-decoder heap (1792 KiB).
- libxaac blocks are mapped with mmap, so pages it never writes cost address space only.
- MPEG Surround, USAC and eSBR transposer sources are left out (`hiby_stubs.c`).
- A damaged unit is skipped; 64 in a row ends the track.

**Seek in a long MP3.** With one bit rate the place is calculated, and the frame there is the right one. With a
variable bit rate the frame headers are counted, up to 16 MB from the nearest known place. Farther away the
table in the Xing header is used: then the place, and the time shown after it, are about right (`exact_seek` is 0).
A file without that table is counted to the end, which takes long on a card.

**Junk in an Ogg file.** 1 MB without a page, or 8 MB of pages of other streams, ends the track.

## Limits

- **AAC asks for more than the 2 MiB of `decoder.h`:** 9.8 MB (host, 64-bit). It writes
  to 1.2 MB of it, HE-AAC to 1.35 MB (measured page by page in `test_decoders`, 16 KiB
  pages). Linux gives no RAM to pages that are only read. On the player the whole app used
  4.9 MB while playing AAC (measured by the coordinating agent). The engine holds one
  decoder at a time. Every other format is within the limit as it is.
- **Mono HE-AAC differs from Apple's decoder**: about 11 dB agreement (stereo HE-AAC:
  30 dB, mono LC: 84 dB against ffmpeg). The error is a short stretch once per frame.
  Upstream libxaac built whole gives the same figure. Audibility not checked.
- No WMA: no decoder with an allowed licence was found.
- At most 2 channels. 5.1 AAC and Opus are refused.
- No free-format MP3. No AAC other than Main, LC, LTP, HE v1/v2.
- Chained Ogg: only the first stream plays.
- A pipe-like source (no seek) loses under a second at the start of Ogg files.
- AAC output is 16 bit.
- ADTS has no gapless information. Raw AAC and MP3 without an info header keep the
  encoder padding.
- iTunSMPB in MP3 has 529 samples added as for LAME (inferred, no iTunes MP3 tested).
- The libraries run without two sanitizer checks: `shift-base` (libvorbis) and `shift`
  (libxaac, which also trips a shift-exponent report). Those shifts are undefined C.

## Test results (host)

```sh
OUT=<scratch> sh app/core/decode_lossy/test/run.sh test      # ASan + UBSan
OUT=<scratch> sh app/core/decode_lossy/test/run.sh fuzz 150 7
OUT=<scratch> sh app/core/decode_lossy/test/run.sh mips      # link only
CORE_OUT=<scratch> app/core/build.sh host                    # and mips
```

- Own tests: 20 files, 0 failures. Files come from ffmpeg, LAME and Apple `afconvert`.
- Four tests for long and damaged files, made in memory: a 43 minute MP3 with one bit rate (a seek reads less
  than 1 MB and lands on the exact frame), a 53 MB one with a variable bit rate (less than 18 MB), silence at the start of a
  file without an info header, and 30 MB of junk in an Ogg file. Each fails on the code of before.
- Fuzzing after the review fixes: 1500 inputs per file, seed 77, 0 failures.
- Fuzzing: seeds 1, 5, 7, 99, 4242, 12345 at 150 inputs per file, 0 failures. One hang
  after a failed seek was found this way and fixed.
- `test_decoders` (testkit): 4416 checks, 7 failed, all the AAC memory limit.
- Agreement with ffmpeg: MP3 127 dB, Layer II 87 dB, AAC-LC 83 dB, Opus 74 dB.
  Vorbis agrees with Apple's decoder to 138 dB (ffmpeg's own Vorbis decoder differs in
  one channel of the test file).
- Seeking is sample exact for MP3, Vorbis and AAC-LC. After a seek the worst match was
  40 dB (Opus music), 16 dB (Opus voice), 34 dB (HE-AAC), 13 dB (HE-AAC v2).

## Code size (MIPS, static, stripped)

A program that calls all three decoders is 1,165 KB; an empty one is 20 KB.

| Part | KB (symbol sizes) |
|---|---|
| libxaac | 660 |
| libvorbis | 130 |
| libopus | 128 |
| this directory and the MP4 demuxer | 80 |
| libogg | 12 |
| C library and other | 122 |

## CPU

Host timings (Apple M5, one thread, `-O2`, 5 s test files, times real time):

| MP3 | Vorbis | Opus | Opus voice | AAC-LC | HE-AAC | HE-AAC v2 |
|---|---|---|---|---|---|---|
| 2660 | 937 | 731 | 1424 | 930 | 577 | 553 |

Device estimate (assumption, not measured): if the X1000E is 30 to 100 times slower
than this host, HE-AAC runs at 5 to 19 times real time (5 to 20 % of the CPU), AAC-LC
at 9 to 31 times, MP3 at 27 to 89 times. libopus is built without its MIPS assembly.

## Open device checks

- The MIPS binary has never been executed: run `test_lossy` on the device.
- CPU use per format, above all HE-AAC, and the delay of a seek (40 SBR units).
- Resident memory of one and two AAC decoders (`VmRSS`).
- `mmap` with `MAP_FIXED` (used to reset libxaac) on the stock kernel.
- Decode thread stack: tests pass with 128 KB on the host (without ASan).
- Seek and first-scan time for long MP3 files on the SD card.
