# Core test kit

Date: 2027-01-02. Owner: core-testkit. Covers `app/core/build.sh` and `app/core/test/`.
Nothing here has run on the player. "Builds for MIPS" is not "works on the device".

## Use

~~~sh
export CORE_OUT=<scratch>/build CORE_AUDIO=<scratch>/audio   # never inside the repository
app/core/build.sh all            # host, mips, test audio, tests, fuzz, size
app/core/build.sh test           # ASan + UBSan
app/core/build.sh fuzz 100000 2 decoders
~~~

Also `host`, `plain` (no sanitizers), `mips`, `audio`, `size`. Needs clang, zig, ffmpeg; python3 for the lying-header files and the size table; Homebrew libvorbisenc for the Vorbis file.

`build.sh` now forwards to a remote build host when `third_party/remote/run` exists and `CORE_OUT` is set (added by the coordinating agent on 2027-01-02, not by this owner). `REMOTE_BUILD=off` builds here.

Conventions for other directories: `*.c` and `*.cpp` directly in the directory are compiled with `-Wall -Wextra -Wpedantic -Werror`; `third_party` with `-w` and its own `build.flags`. The MIPS build also links every object into one binary, so a missing symbol fails even when no program uses it.

## Programs

| Program | What it checks |
|---|---|
| `test_decoders` | lossless bit-exact against ffmpeg; lossy level, offset and length; DSF and DFF bytes against the generator; seek; 13-byte reads; no seek; truncated and corrupted files; 2 MiB heap limit; no allocation in `read` or `seek`; no leaks (after one warm-up pass) |
| `test_safety` | CORE-SPEC section 4 from outside, with a fake mixer and sink: starts at 255, no sound outside RUNNING, fade, ramp rate, volume rewrite, underrun, line out, and one failure injected at each call |
| `test_engine` | decoder, engine and output into a WAV file: gapless join, seek and CUE range to the frame, bad file, random transport, queue edits against a model |
| `test_library` | scan, lists, search, tags, CUE, lyrics, art, favourites, playlists, reload, settings clamps and boot volume |
| `test_player` | `player_api` with WAV output: scan, play, lyrics, art, volume cap, wrong requests, time spent in UI calls |
| `fuzz` | mutation fuzzer: decoders, mp4, tags, playlists/CUE/lyrics/cover art, library index, settings, DSD conversion, SACD |
| `corecli` | info, tags, decode, play (WAV or null), api, scan, list |

Test audio (299 manifest rows) is made by `gen_audio.sh` and `tkgen.c`.

## Results

Host, ASan and UBSan:

| Test | Result |
|---|---|
| test_decoders | **7 failed** of 4416 checks. All seven are AAC memory, see below |
| test_safety | 0 failed, about 24000 checks, about 250 injected failures |
| test_engine | 0 failed of 636 |
| test_library | 0 failed of 119 |
| test_player | 0 failed of 48 |

Because of the AAC failure `build.sh test` and `build.sh all` **exit 1**.

Fuzzing, no failures at the end:

| Target | Rounds, seeds |
|---|---|
| decoders | 100001 each with seeds 1 and 2 |
| mp4 | 100001 with seeds 1 and 5 |
| tags | 100001 with seeds 1 and 3 |
| playlists, CUE, lyrics, art | 25001 with seeds 1 and 7 |
| library index | 50001 with seeds 1 and 9 |
| settings | 25001 with seed 1, 5001 with seed 4 |
| DSD conversion | 25001 with seed 1, 2501 with seed 2 |
| SACD | 50001, **nothing accepted**: `dsd_iso_tracks` is not built |

The 100000-round runs were made while other owners were still editing, so not all of them are against the final sources. `build.sh all` repeats a short run (2000 rounds) against what is there.

Found by this kit and since fixed by the owner: WavPack signed overflow on damaged files and allocation in `read`.

## Open problems

1. **AAC uses 9.8 MB of heap per decoder** (host, 64-bit; 13.3 MB before libxaac was trimmed). `decoder.h` allows 2 MiB. Gapless opens two. Owner: core/decode_lossy.
2. **Size.** `corecli` for MIPS is 1.98 MB stripped; CORE-SPEC asks for under 1.5 MB for the core. libxaac is the largest part. The Halo UI is not included.
3. WMA has no decoder. SACD ISO and DST are not built.
4. `out_set_volume(1000)` gives silence, as spec rule 5. The comment in `output.h` says it is cut to 100. Fix the comment.
5. The library names an imported playlist `mine.m3u8`, with the extension.

## Limits of these tests

- ffmpeg is the only reference. APE has **no** test file (ffmpeg cannot write it); its owner's tests are the only cover. SACD likewise.
- DSD files are made by our generator, so reader and writer could share a misreading of the format.
- ffmpeg's own Vorbis encoder made a file that two decoders read differently; the kit uses libvorbisenc.
- The kernel unmute job, real ALSA, Bluetooth, USB and services are not exercised here.
- macOS ASan has no leak checker; leaks are counted for decoders and mp4 only.
- The fuzzer has no coverage feedback.

## Size (MIPS, before dead-code removal)

| Part | Bytes in flash |
|---|---|
| libxaac | 1771570 |
| libopus | 200894 |
| library | 190455 |
| libvorbis | 162969 |
| services | 124130 (+57483 bss) |
| dr_flac | 108210 |
| engine | 103902 (+22272 bss) |
| WavPack, lossy, lossless, output, ogg, stb, dsd, tjpgd | 65413, 65191, 57338, 40227, 24153, 22996, 17210, 8192 |

Whole core linked and stripped: 1993076 bytes.

## Memory and CPU

Peak resident memory of `corecli` without sanitizers, **host** (macOS, 64-bit): decoding FLAC, ALAC, WavPack, MP3, DSF 1.6 to 1.8 MB, Opus and Vorbis 2.0 to 2.3 MB, **AAC 11.4 MB**, engine playing FLAC 4.1 MB. The device figure is not measured; 32-bit pointers make it somewhat smaller (inferred). The library index limit (8 MiB) and art cache (4 MiB) of CORE-SPEC section 3 were not filled here.

Decode speed, **host** (Apple M4 Max), multiples of real time, very short files so rough: FLAC 1100, MP3 1450, Vorbis 1100, AAC 370, Opus 370.

Device estimate, **inferred and unmeasured**: if one X1000E core at 1 GHz is 15 to 50 times slower than this host, FLAC 16/44.1 takes 1 to 5% of the CPU, MP3 1 to 3%, Opus and AAC 4 to 14%. High rates, EQ, resampling and DSD conversion cost much more and have no estimate. Only check L3 settles this.

## Open device checks

All are silent: they use the null or WAV output. Copy `build/mips/bin/*` and some audio to `/tmp`.

| Id | Do | Expect |
|---|---|---|
| L3 | `time ./corecli decode FILE null` for each format; `time ./corecli play null FILE` for DSD; again with `CORECLI_EQ=1` on FLAC 24/96 | faster than real time with room for the UI |
| L5 | peak memory: `grep VmHWM /proc/<pid>/status` while `corecli play null` runs, AAC included | inside about 27 MiB with the UI |
| TK1 | `./test_safety` and `./test_engine AUDIO /tmp/w`: fake or WAV output only | 0 failed on MIPS |
| TK2 | `./test_decoders AUDIO /tmp/w` (heap and leak checks do nothing without ASan) | bit-exact on MIPS too |
| TK3 | `./corecli scan /tmp/lib /mnt/sd_0` with a large card | time and memory of a real scan |
