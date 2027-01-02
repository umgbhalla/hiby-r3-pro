# Core test kit

Date: 2027-01-02. Owner: core-testkit, last changed by core-integrate. Covers `app/core/build.sh` and `app/core/test/`.
Nothing here has run on the player. "Builds for MIPS" is not "works on the device".

## Use

~~~sh
export CORE_OUT=<scratch>/build CORE_AUDIO=<scratch>/audio   # never inside the repository
app/core/build.sh all            # host, mips, test audio, tests, fuzz, size
app/core/build.sh test           # ASan + UBSan
app/core/build.sh fuzz 100000 2 decoders
~~~

Each variant leaves `$CORE_OUT/VARIANT/libplayercore.a` and `$CORE_OUT/VARIANT/bin/corecli`. `libcore.a` is a link to it, for `app/halo/port/build.sh`.

Also `host`, `plain` (no sanitizers), `mips`, `audio`, `size`. Needs clang, zig, ffmpeg; python3 for the lying-header files and the size table; Homebrew libvorbisenc for the Vorbis file.

`build.sh` now forwards to a remote build host when `third_party/remote/run` exists and `CORE_OUT` is set (added by the coordinating agent on 2027-01-02, not by this owner). `REMOTE_BUILD=off` builds here.

Conventions for other directories: `*.c` and `*.cpp` directly in the directory are compiled with `-Wall -Wextra -Wpedantic -Werror`; `third_party` with `-w` and its own `build.flags`. The MIPS build also links every object into one binary, so a missing symbol fails even when no program uses it.

## Programs

| Program | What it checks |
|---|---|
| `test_decoders` | lossless bit-exact against ffmpeg; lossy level, offset and length; DSF and DFF bytes against the generator; seek; 13-byte reads; no seek; truncated and corrupted files; at most 2 MiB of memory written to; no allocation in `read` or `seek`; no leaks (after one warm-up pass) |
| `test_safety` | CORE-SPEC section 4 from outside, with a fake mixer and sink: starts at 255, no sound outside RUNNING, fade, ramp rate, volume rewrite, underrun, line out, and one failure injected at each call |
| `test_engine` | decoder, engine and output into a WAV file: gapless join, seek and CUE range to the frame, bad file, random transport, queue edits against a model |
| `test_library` | scan, lists, search, tags, CUE, lyrics, art, favourites, playlists, reload, settings clamps and boot volume |
| `test_player` | `player_api` with WAV output: scan, play, lyrics, art, volume cap, wrong requests, time spent in UI calls |
| `test_e2e` | the whole way, see below |
| `fuzz` | mutation fuzzer: decoders, mp4, tags, playlists/CUE/lyrics/cover art, library index, settings, DSD conversion, SACD |
| `corecli` | info, tags, decode, play (WAV or null), api, scan, list |

`test_e2e` runs each stage as a process of its own and compares the WAV files with what ffmpeg made, frame by frame:

~~~text
play   scan, open album, volume, play 7 tracks   flac flac | wav alac | flac | mp3 flac
                                                 44.1 kHz  | 48 kHz   | 96   | 44.1 kHz
seek   last track, paused, seek to 1.234 s       first frame heard is frame 54419
die1   silent, real speed: volume, next, next    kill -9 while playing
die2   back on that track, volume 30; seek       kill -9 while paused
back   same track, same ms, silent until play    rest of the track, no frame wrong
~~~

Test audio (301 manifest rows and that album) is made by `gen_audio.sh` and `tkgen.c`.

## Results

Host, ASan and UBSan:

| Test | Result |
|---|---|
| test_decoders | 0 failed of 4428. AAC passes only because the check was changed, see problem 1 |
| test_safety | 0 failed, about 24000 checks, about 250 injected failures |
| test_engine | 0 failed of 636 |
| test_library | 0 failed of 119 |
| test_player | 0 failed of 49 |
| test_e2e | 0 failed of 37, and 97 more inside the stages. Also clean under ThreadSanitizer |

`build.sh all` exits 0.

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

After the integration, and again after the review fixes of 2027-01-02: 40000 rounds of decoders, mp4 and tags, 20000 of SACD and the index, 10000 of playlists and settings, 1000 of DSD conversion with seed 11. No failures.

The 100000-round runs were made while other owners were still editing, so not all of them are against the final sources. `build.sh all` repeats a short run (2000 rounds) against what is there.

Found by this kit and since fixed by the owner: WavPack signed overflow on damaged files and allocation in `read`.

## Open problems

1. **AAC asks for 9.8 MB per decoder and writes to 1.2 to 1.35 MB of it** (host, 64-bit, 16 KiB pages). `decoder.h` allows 2 MiB. The check used to count what was asked for and failed. It now counts pages that were written to, because Linux gives no RAM to the others. The test prints both numbers. It holds only while nothing locks memory (`mlockall`). On a Mac the whole 9.8 MB becomes resident, because the code also reads those pages. Measured on the player by the coordinating agent: the whole app used 4.9 MB while playing AAC. One decoder is open at a time.
2. **Size.** `corecli` for MIPS is 2.0 MB stripped; CORE-SPEC asks for under 1.5 MB for the core. libxaac is the largest part. The Halo UI is not included.
3. WMA has no decoder. SACD ISO and DST are not built.
4. After a crash or a pulled battery the track comes back from its start. Its place is saved on pause, stop and track change only.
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
| libxaac | 1061646 |
| libopus | 200894 |
| library | 195658 |
| libvorbis | 162969 |
| services | 128366 (+57531 bss) |
| dr_flac | 108210 |
| engine | 107844 (+22336 bss) |
| WavPack, lossy, lossless, output, ogg, stb, dsd, tjpgd | 65413, 66591, 57338, 40931, 24153, 22996, 17210, 8192 |

Whole core linked and stripped: 2010664 bytes. `corecli`: 2002104.

## Memory and CPU

Peak resident memory of `corecli` without sanitizers, **host** (macOS, 64-bit): decoding FLAC, ALAC, WavPack, MP3, DSF 1.6 to 1.8 MB, Opus and Vorbis 2.0 to 2.3 MB, **AAC 11.4 MB**, engine playing FLAC 4.1 MB, the whole player in `test_e2e` (scan, album, 7 tracks) 4.8 MB. The device figure is not measured; 32-bit pointers make it somewhat smaller (inferred). The library index limit (8 MiB) and art cache (4 MiB) of CORE-SPEC section 3 were not filled here.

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
