# core/library

Date: 2027-01-02. Owner: core-library. Code: `app/core/library/`. Contract: `app/core/include/library.h`.

**Status.** Builds with no warnings for the host and for mips. Host tests pass under ASan and UBSan.
Nothing has run on the device. All timings below are **host** timings (Apple silicon Mac).

## 1. Files

| File | Does |
|---|---|
| `lib_scan.c` | walk, unchanged-file reuse, CUE, carry-over of missing cards, `lib_add_file` |
| `lib_tags.c` | ID3v1, ID3v2.2/2.3/2.4, APEv2, Vorbis comments, ReplayGain, R128 |
| `lib_formats.c` | FLAC, Ogg (Vorbis, Opus, FLAC), MP4, MPEG, ADTS, RIFF, AIFF, DSF, DFF, APE, WavPack headers |
| `lib_text.c`, `lib_tables.c` | UTF-8/16, GBK, Shift-JIS, CP1251, CP1252; folding, natural order. Tables come from `gen_tables.py` |
| `lib_art.c` | JPEG, PNG, BMP to square RGB565 |
| `lib_cue.c` | CUE, M3U, M3U8 |
| `lib_index.c` | the index in RAM and `library.bin` |
| `lib_query.c` | browse, search, track facts, art, lyrics, most played |
| `lib_user.c` | favourites, play counts, playlists |

Third party: `third_party/tjpgd` (ChaN's own permissive terms, BSD-1-clause in effect; it is not one of the
named licences, so the project owner may want to look), `third_party/stb_image` (MIT or public domain).
Both are built with `-fwrapv` (`build.flags`).

## 2. Design

**Index.** One array of 100-byte records, a folder table, and one pool of interned strings. Artist,
album and genre text is stored once. Lookups by id and by path are sorted arrays. The title order
is computed after a scan and saved, so a start does not sort. Albums, artists and other groups are
computed per query; their ids are hashes of the folded names, so they survive rescans and restarts. After a
scan the names are checked for two with the same hash. If there are any, the hash starts from another number,
which is saved in `library.bin`.

**Incremental scan.** There is no inotify. A scan lists every folder, and a file is not opened when
its size and modification time (and those of its CUE sheet) are unchanged. Ids are kept. Ids of
removed files are not given out again.

**Threads.** A scan builds a second index and swaps it in under a write lock held only for the
pointer. Queries go on during a scan. `lib_add_file` returns 0 for a file not yet indexed while a
scan runs. Nobody holds the read/write lock while writing to flash.

**Files in `<dir>`.** All writes are temporary file, fsync, rename, directory fsync.

| File | Holds | Written |
|---|---|---|
| `library.bin` | the index, with a version and CRC-32 | after a scan |
| `userdata.bin` | favourites, play counts, last-played order, **by path** | on each change |
| `playlists/pl<n>.m3u8` | one playlist each | on each change |
| `radio.m3u8` | stations (read only here); shown by `LIB_RADIO` | by others |

A bad length, checksum or reference in a file means "no file". Losing `library.bin` costs only a
full scan. This differs from CORE-SPEC section 7, which puts favourites and counts inside
`library.bin`: a separate small file is not rewritten 3.5 MB at a time after every song.
A start cannot tell a missing file from a damaged one, and the next change overwrites a damaged
`userdata.bin`.

**Rules worth knowing.**
- Embedded art wins over the folder picture (`cover`, `folder`, `front`). A bad embedded picture falls back to it.
- An album is album + album artist, or album + folder when there is no album artist. A song without
  one takes the album artist its folder neighbours agree on.
- A CUE sheet hides the audio file and shows its tracks. A sheet that does not fit the file is ignored.
  The sheet may name `.flac` or `.wav` while the file has another extension.
- A card that is not there (no root, or an empty mount point) keeps its tracks, marked `missing`.
  So does a cancelled scan and an unreadable folder.
- A file that is there but gives a read error keeps what we knew of it. It is not "gone".
- A scan that runs out of memory changes nothing: the old index stays, in RAM and on flash.
- A cancel that comes just before a scan begins stops that scan. `lib_scan_arm` (`lib_extra.h`) forgets an old one.
- "Recently added" orders by the scan that first saw a file, then by file time. "Recently played" is a
  counter. Neither depends on the clock.
- Card playlists are listed and played, never rewritten.
- Encodings: valid UTF-8 is taken as such. Otherwise one legacy encoding is guessed for the whole file.

## 3. Limits

| What | Limit |
|---|---|
| Tracks, folders, string pool | 30000, 8000, 4 MiB. Over: the rest is not indexed, `lib_scan` returns `CORE_ERR_NOSPC` |
| Folder depth, entries in one folder | 10, 40000. Over: what is left out is not counted as deleted |
| Path | 511 bytes; longer files are counted as failed |
| `library.bin` | 10 MB |
| Playlists, entries in one, file size | 500, 10000, 1 MiB |
| Favourite and play records | 40000 (never pruned) |
| Card playlists, radio stations | 1000, 500 |
| Recently played, recently added | 200, 500 |
| Art | 4096 px a side, 8 MB in the file; `lib_art` takes 1..480 px |

## 4. Memory and CPU

Measured on the host with 20,000 generated tracks in 2,085 folders (short ASCII tags):

| What | Result |
|---|---|
| Index in RAM | 3845 KiB, 196 bytes a track. The record is 100 B; a 32-bit build has the same layout |
| `library.bin` | 3455 KiB |
| First scan | 0.9 to 4.3 s across runs (machine shared with other builds) |
| Rescan, nothing changed | 0.2 to 2.0 s |
| Open (load) | 23 to 212 ms |
| Songs / albums / artists list | 2 to 31 / 8 to 35 / 2 to 11 ms |
| Search | 9 to 29 ms |

- **Peak during a rescan is two indexes, about 8 MB** at 20,000 tracks. CORE-SPEC allows 8 MiB, so
  30,000 tracks would go over it while a scan runs. Long or CJK tags grow the pool.
- Art decode: the compressed picture, plus at most 2 MB of sums at 360 px; baseline JPEG adds 16 KB (one with an odd chroma layout that is too big for stb_image is decoded at a quarter of its size),
  PNG about 32 KB and two lines. Progressive JPEG uses stb_image under a 6 MiB cap (about 0.75 megapixel);
  above that only its DC values are decoded (1/8 size, soft at 240 px). The cap is above the 4 MiB
  in CORE-SPEC.
- Device CPU (**inferred**, taking the 1 GHz in-order MIPS as 15 to 30 times slower): lists and search
  0.1 to 1 s at 20,000 tracks, load 0.5 to 3 s, so all must stay on the worker thread. The albums list
  can exceed the 100 ms that `library.h` mentions. A first scan is bound by the SD card; at a guessed
  5 to 20 ms a file it is 2 to 7 minutes. None of this is measured.

## 5. Tests

~~~sh
sh app/core/library/test/build.sh <outdir>      # FUZZ_ITERS, BENCH_TRACKS set the sizes
~~~

The last run, 2027-01-02, after the review fixes:

~~~text
compile host+mips: ok
link host+mips: ok
  36 scans ran out of memory
  974 of 1500 altered indexes with a good checksum passed the checks and were browsed
test_library: 26798 checks, 0 failures
fuzz_library: 3000 runs over 59 seed files, 1202 parsed as audio, 537 as pictures, no sanitizer report
~~~

`test_trouble` makes each allocation of a scan fail once (`test/fail_alloc.c`), takes the right to read files away,
and scans a folder with 7000 songs. The limit of 40000 entries itself is not reached by a test.

- `test_library` covers the four legacy encodings, each tag format, real files written by ffmpeg
  (FLAC, Vorbis, Opus, AAC, ALAC, MP3, AIFF, WavPack), baseline and progressive JPEG from cjpeg (also 4:4:4 and 4:2:2 as ffmpeg lays them out), PNG,
  BMP, truncated pictures, CUE, playlists, lyrics, missing card, reopen, damaged and altered files of
  our own, and reads during a scan. An earlier build of the same test also passed under ThreadSanitizer.
- The fuzzer mutates whole files with a fixed seed. It is **not coverage guided**, and it does not run
  the directory walk over damaged input. It found one signed overflow in TJpgDec (now `-fwrapv`).
- core-testkit's `app/core/test/test_library.c`: 119 checks, 0 failed, on the host build.
- Without ffmpeg or cjpeg, `gen_files.py` skips those files.

## 6. Not done

- `LIB_MOST_PLAYED` is not in `lib_kind` (asked core-contract on the bus). `lib_most_played()` in
  `lib_extra.h` gives the ids; the UI cannot reach it until the contract and `player.c` do.
- SACD ISO: the code calls `dsd_iso_tracks`, which returns "unsupported" today.
- WMA/ASF tags are not read (listed by file name). FLAC's binary CUESHEET block is not read; the
  `CUESHEET` comment is. Interlaced PNG and CMYK JPEG are not decoded. No thumbnail cache on flash.
- No pinyin or kana sorting: non-Latin titles sort by code point, in the "#" group before A.
- Encoding guess limits: very short strings, Russian in all capitals, and Japanese without kana can be
  read as the wrong legacy encoding. Big5 and EUC-KR are not detected.
- A first scan cut by power loss starts again from nothing; there is no checkpoint.
- A changed folder picture is picked up by the next scan. A file rewritten with the same size and
  time is not noticed without a forced scan.

## 7. Open device checks

1. Time of a first scan and a rescan on a real card of several thousand files.
2. Free RAM and peak use during a rescan with playback going on; underruns while scanning (the worker runs at nice 15).
3. Free space on `/data`, and time to write `library.bin` (3.5 MB) to the NAND.
4. That `/mnt/sd_0` is an empty folder or absent with no card in, which the missing-card rule relies on.
5. FAT/exFAT modification times stay the same across reboots and time-zone changes (otherwise every file is read again).
6. Time of query, open and art decode on the X1000E.
7. The rename-over-existing write pattern survives pulling power on the `/data` filesystem.
