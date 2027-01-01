# Lossless decoders (app/core/decode_lossless)

Owner: core-decode-lossless. Table: `dec_lossless[]` (FLAC, WAV, AIFF, ALAC, APE, WavPack) and `mp4.h`.
Nothing here has run on the device. Timings marked "host" are from an Apple M5 and say nothing direct about the X1000E.

## Files

| File | Holds |
|---|---|
| `dec_table.c` | the table, in probe order |
| `dec_flac.c` | FLAC and Ogg FLAC over `third_party/dr_flac` (public domain or MIT-0) |
| `dec_pcm.c` | WAV, RF64, BW64, W64, AIFF, AIFF-C (own code) |
| `dec_mp4.c` | the `mp4.h` reader (own code) |
| `dec_alac.c` | ALAC, a C rewrite of Apple's reference (Apache 2.0, `third_party/alac`) |
| `dec_ape.c` | Monkey's Audio, a C rewrite of SDK 13.74 (3-clause BSD, `third_party/monkeys_audio`) |
| `dec_wv.c` | WavPack over `third_party/wavpack` (BSD) |
| `test/` | `build.sh`, `run.sh`, `dectest.c` |

## What is handled

| Format | Handled | Not handled |
|---|---|---|
| FLAC | 4 to 32 bits, 1 to 8 channels, to 768 kHz, with or without seek table, Ogg | chained Ogg streams (not tested) |
| WAV family | integer 8 to 32, float 32 and 64, A-law, mu-law, extensible; truncated and never-finalised files | ADPCM, MP3 or DTS inside WAV |
| AIFF, AIFF-C | NONE, twos, sowt, in24, in32, raw, fl32, fl64, alaw, ulaw | compressed types (IMA, MACE) |
| ALAC | in M4A: 16, 20, 24, 32 bits, 1 to 8 channels (reordered to WAV order), packets to 16384 frames | ALAC in CAF; fragmented MP4 |
| APE | file versions 3950 to 3990 (MAC 3.95 and later), 8, 16, 24 bits, mono and stereo, all five levels | older than 3.95, 32-bit, float, more than 2 channels, files over 4 GB |
| WavPack | 8 to 32 bits, float, hybrid without the correction file, to 8 channels | DSD WavPack, `.wvc`, files before WavPack 4 |

Output is always `SAMPLE_S32`, left-justified, so 16- and 24-bit files reach the engine unchanged. Float is rounded to the nearest step and clipped; NaN becomes silence.

## Design

* **Seek** is sample-accurate everywhere. WAV and AIFF compute the byte. ALAC goes to the packet and drops the rest. FLAC uses dr_flac. APE goes to the frame through the seek table and decodes up to the target.
* **Gapless and trim.** ALAC honours the edit list and `iTunSMPB`. The other formats have no encoder delay.
* **Damage.** ALAC puts a packet of silence in place of a bad one, so the position stays right; 64 in a row is an error. APE puts silence from the first impossible value to the end of the frame, and gives up after 64 bad frames. A cut-off APE file ends with the last frame that starts inside it; the missing part of that frame is silence.
* **Hearing safety.** These decoders produce samples only; volume is the output's job. APE has one CRC per frame and streams before it is checked, so a damaged APE file can produce a burst of noise before the range check stops it. The same holds for any damaged PCM file.
* **MP4 for the AAC and tag owners.** `mp4_info.meta_pos/meta_size` is the whole `ilst` box, header included. `frames` and `skip_start` are in media time units (the sample rate for AAC-LC; an HE-AAC reader has to double them). `config` is the AudioSpecificConfig, or the 24-byte ALACSpecificConfig.

## Limits against the rules in decoder.h

* **Allocation.** FLAC, PCM, ALAC and APE allocate only in `open()`; the test counts it with ASan's hooks. WavPack allocates inside one arena made in `open()` (its malloc is renamed by `build.flags`). The exception: a FLAC seek that fails, or goes past the end of a stream of unknown length, reopens dr_flac.
* **Memory per open decoder** (host, measured at open): PCM 16 KB; FLAC 37 KB (16/44.1) to 529 KB (8 channels); ALAC 74 to 187 KB; APE 26 to 57 KB; WavPack 1.9 MB reserved, mostly never touched, so not resident on Linux (inferred). The limit is 2 MiB.
* **Skip after 64 bad frames.** dr_flac and libwavpack have their own handling of damaged frames and do not count to 64.

## APE 24-bit "interim" files

Some 24-bit files need 64-bit sums in the filters. The SDK finds out by decoding a frame, seeing the CRC fail and decoding it again. This decoder streams and cannot go back: when a frame fails its CRC *and* its sums overflowed, it switches mode for the frames after it (and for a later seek back). So **the first such frame is wrong once**. The three `24bit-interim-*` files of FFmpeg's test set do this on first play; forced into the wide mode, all three match the SDK bit for bit. In those files the wrong output was at the level of the real signal, which is one observation and not a guarantee.

## Build

```sh
app/core/decode_lossless/test/build.sh OUTDIR          # host (ASan, UBSan) and mips dectest
MAC=/path/to/mac APE_SAMPLES=dir app/core/decode_lossless/test/run.sh OUTDIR 3000
```

Our files use `-Wall -Wextra -Wpedantic -Werror`. Third-party files use `-w` plus their `build.flags`. `-DNDEBUG` matters for dr_flac: without it a hostile file could reach an `assert`. libwavpack needs `-fwrapv`: UBSan found signed overflow in `unpack.c` on damaged input.

`mac` is the SDK's console encoder, compiled for the host with our own command line. It is not in the repository.

## Test results (host)

All on the final source, macOS host.

| What | Result |
|---|---|
| `run.sh` with `MAC` and `APE_SAMPLES`, 3000 fuzz rounds | builds clean with `-Werror` for host and mips; `passed 127, failed 0` |
| Bit-exact against ffmpeg's decode | every generated WAV, RF64, W64, AIFF, AIFC, FLAC, Ogg FLAC, ALAC (ffmpeg and Apple `afconvert` encoders) and WavPack file; float files within one step of 2^-31 |
| APE levels 1 to 5, mono, 8 and 24 bit, generated with the SDK encoder | same as ffmpeg's decode |
| Real APE files (`luckynight.ape`, FFmpeg's `sine-24bit-*`) | same as the SDK's decode. ffmpeg itself differs from the SDK on the two sine files |
| 200 random seeks per file (8 for insane APE) | every read equals the straight decode |
| Gapless join of two ALAC halves, edit list trim, `iTunSMPB` trim | exact to the frame |
| Damaged copies and random bytes under ASan and UBSan | 3000 rounds for each of 22 short files (151 for insane APE), 500 for random data behind 7 magic numbers; no report |
| `app/core/build.sh test` (core-testkit) | 299 files, 10 failed checks: 8 are the AAC decoder's memory, 2 are "16 bytes left after close" on `a/edge16.wv` and `a/tone.ogg`. Likely the macOS thread-local block made on first use (inferred: `a/edge24.wv` right after is clean); the static musl build has no such allocation |
| `app/core/build.sh fuzz 5000 1 decoders` | 0 failures |

FLAC seek checks ran on files with known length and on Ogg. Reading from a source that cannot seek was not tested.

**MIPS.** An earlier build of the mips test tool ran under `qemu-mipsel` in a container and gave the same samples as the host, with seeks passing, for `alaw.wav`, three Apple ALAC files and APE levels 1 to 4. The run hit its time limit there, and the container service was gone when the final build was to be repeated. **The final mips binary has been built but not executed**, and FLAC and WavPack have not been run on MIPS at all.

## CPU

Host timings, `-O2`, no sanitizers, 9.5 s of stereo, one run each:

| Stream | Share of real time (host) |
|---|---|
| WAV 24/44.1 | 0.03% |
| FLAC 16/44.1 | 0.08% |
| FLAC 24/192 | 0.31% |
| ALAC 16 or 24/44.1, WavPack 16/44.1 | 0.25% |
| APE fast, normal, high, extra high, insane, 16/44.1 | 0.38, 0.54, 0.57, 0.84, 2.19% |

Device estimate, **inferred and not measured**: FLAC, ALAC, WavPack and WAV should be well inside the budget of check L3. APE is the risk, because its filters are long and this build has no SIMD for MIPS. Counting about 9 instructions per filter tap: "high" is about 10% of a 1 GHz core at 44.1 kHz, "extra high" about 25% (above 50% at 96 kHz), and **"insane" needs more than the whole core** and will not play in real time. A seek in APE decodes up to 294912 frames first (1179648 for insane), which may take seconds on the device.

Size: the static mips test tool, with libc and all six decoders, is about 290 KB stripped.

## Open device checks

0. Run `dectest.mips dump` on one file of each format and compare with the host output.
1. L3: time `dectest.mips time FILE` on FLAC 16/44, 24/96, 24/192, ALAC, and APE normal, high, extra high, insane. This decides whether the player refuses the top APE levels with a message.
2. Seek time in a long APE file, and in a large FLAC without seek table, from the SD card.
3. Open time of a long M4A from the card (the size table is read once to find the largest packet).
4. Peak resident memory of two open decoders (gapless), WavPack in particular.
