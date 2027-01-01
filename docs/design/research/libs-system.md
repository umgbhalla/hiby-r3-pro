# Libraries for the non-audio parts, and tools that tie TLA+ to C (libs-system, 2027-01-02)

## Short answer

1. Add no runtime library for the database, D-Bus, Wi-Fi, HTTP, queues, crash or
   watchdog. The code in `app/core` already does these, or the device does.
2. Real gaps: pinyin order for Chinese names, wider accent folding, a crash
   record, and a hang check in the supervisor.
3. To tie TLA+ to the C code, use trace validation. It works with the
   `tla2tools.jar` we already have. Add CBMC for parsers and index arithmetic.
4. One code bug found in `lib_natcmp`; core-library has fixed it (below).

Model checking proves the model within its bounds. It does not prove the C code.
Trace validation only checks the runs that were traced.

## How to read this

- Licence: read from the repo's licence file or header on 2027-01-02.
- "Pushed": GitHub `pushed_at`, not a review of the history. "KB": GitHub repo size.
- "MIPS size": loadable non-BSS sections, `zig cc -Os`, mipsel musl, measured
  here. Nothing was linked or run. Other sizes were not measured.
- Verdicts: adopt, replace-current, ideas-only, reject.

## What we already have

`app/core/third_party`: dr_flac, minimp3, stb_image (JPEG only), tjpgd, ALAC,
libogg, libvorbis, libopus, libxaac, Monkey's Audio, WavPack. Own code: index,
tags, fold and natural sort (`lib_text.c`), PNG/BMP and progressive-DC JPEG
(`lib_art.c`), LRC (`lib_query.c`), HTTP client (`svc_http.c`), wpa_supplicant
socket (`svc_os_posix.c`), Bluetooth through stock `sys_server` (`svc_bt.c`),
atomics (`engine.c`), supervisor script (`app/test/ui_data_player.sh`).
Fonts are covered in [fonts-text.md](fonts-text.md).

## Bug found in app/core (fixed by core-library)

`lib_natcmp` tests for digits with ASCII only, but `lib_fold` turns full-width
digits into ASCII ones in the text branch. Measured on the host:
`"9" < "10" < "<U+FF11>5" < "9"`. A sort or binary search over such names is
undefined. core-library now tests for digits after folding; the same three names
compare consistently when rebuilt here. Its new test was not run here.

## 1. Text: folding, sort, pinyin, breaking

| Library | Licence | Pushed, size | Verdict | Why |
|---|---|---|---|---|
| [mozillazg/pinyin-data](https://github.com/mozillazg/pinyin-data) | MIT (data comes from Unihan) | 2026-12-13, 8490 KB | adopt, as generator input | Stock sorts by a `pinyin_charater` column (`docs/re/p34-media-db.md`); we have none and `lib_letter` gives `#` for every Chinese name |
| [JuliaStrings/utf8proc](https://github.com/JuliaStrings/utf8proc) | MIT, plus Unicode data terms | 2026-12-28; 353 KB MIPS | ideas-only | Correct, but 353 KB for what a generated table does |
| [sheredom/utf8.h](https://github.com/sheredom/utf8.h) | Unlicense | 2026-12-27 | reject | We have the UTF-8 functions |
| [uni-algo](https://github.com/uni-algo/uni-algo) | public domain or MIT | 2024-01-05 | reject | C++ library, large tables |
| [railgunlabs/unicorn](https://github.com/railgunlabs/unicorn) | GPL-3.0 | 2026-01-22 | reject | Licence |
| [wolfgitpr/cpp-pinyin](https://github.com/wolfgitpr/cpp-pinyin) | Apache-2.0 | 2027-01-01, 9511 KB | reject | Runtime dictionary files (about 350 KB), C++ std; phrase accuracy is not needed for sorting |
| [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC) | Apache-2.0 | 2026-12-31 | reject | Simplified/Traditional conversion; not a stock need we know of |
| [BYVoid/uchardet](https://github.com/BYVoid/uchardet) | MPL 1.1 tri-licence | 2024-04-27 | reject | Licence not on our list; `lib_detect` exists |
| [adah1972/libunibreak](https://github.com/adah1972/libunibreak) | zlib | 2026-11-24; about 90 KB MIPS (line break) | ideas-only | CJK may break between any two ideographs except around punctuation; a few rules serve lyrics |

Proposed work, no new runtime code from outside:

- Extend `gen_tables.py`. Fold table: NFKD, drop combining marks, casefold. Host
  Python gives 3502 one-to-one BMP mappings without Hangul, about 14 KB. Also
  skip U+0300..U+036F at run time, or names stored decomposed will not match.
- Pinyin rank for U+4E00..U+9FFF as `uint16_t`: about 41 KB, plus one initial
  letter for the A to Z rail. Unihan data is under the Unicode licence, which is
  not named in CORE-SPEC section 6; the owner should accept it first.
- Japanese kana (hiragana with katakana, half-width) is also not folded.

## 2. Database and search

| Library | Licence | Pushed, size | Verdict | Why |
|---|---|---|---|---|
| [sqlite/sqlite](https://github.com/sqlite/sqlite) (FTS5) | public domain | 2027-01-01 | reject for now | The own index exists, with a hard 8 MiB limit. Revisit only if queries outgrow it |
| [LMDB](https://github.com/LMDB/lmdb) | OpenLDAP 2.8 (BSD-like, not listed) | 2026-10-20, 2830 KB | reject | We rewrite one file atomically; no need for a B-tree |
| [unqlite](https://github.com/symisc/unqlite) | BSD-2 | 2026-11-02 | reject | Same reason |
| [sophia](https://github.com/pmwkaa/sophia) | BSD | 2026-03-03 | reject | Same reason |

Search: a linear scan of folded names is enough for tens of thousands of tracks
(inferred, not measured). No small C trigram index worth taking turned up.

## 3. Pictures, blur, colour

| Library | Licence | Pushed, size | Verdict | Why |
|---|---|---|---|---|
| tjpgd (current) | FatFs-style | vendored R0.03 | keep | 7.8 KB MIPS, 1/2 1/4 1/8 scaling |
| [bitbank2/JPEGDEC](https://github.com/bitbank2/JPEGDEC) | Apache-2.0 | 2026-12-04, 4786 KB | replace-current (candidate) | One decoder for baseline scaling and progressive DC-only; could replace tjpgd and our hand-written `jpeg_dc`. Needs a Linux include guard patch (`JPEGDEC.h` tests `__LINUX__`). It does not enable unaligned access for MIPS. Take only if the damaged-file fuzzing does as well or better |
| [bitbank2/PNGdec](https://github.com/bitbank2/PNGdec) | Apache-2.0, bundles zlib code | 2026-11-24 | reject | No interlace; our streaming reader exists |
| [kikuchan/pngle](https://github.com/kikuchan/pngle) | MIT, needs miniz | 2025-05-18 | ideas-only | Streaming PNG to compare against |
| [randy408/libspng](https://github.com/randy408/libspng) | BSD-2, needs zlib or miniz | 2026-11-23 | ideas-only | Same |
| [google/wuffs](https://github.com/google/wuffs) | MIT or Apache-2.0 | 2026-12-31 | ideas-only | Memory-safe by design, but no reduced-scale JPEG; a full-size picture does not fit (inferred) |
| [libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo) | IJG, BSD | 2027-01-01 | reject | Progressive still buffers all coefficients even when scaling down; large |
| [webmproject/libwebp](https://github.com/webmproject/libwebp) | BSD-3 | 2026-12-31, 14893 KB | reject for now | Can scale while decoding (`use_scaling`, `decode.h`), but WebP covers are not in CORE-SPEC |
| [simplewebp](https://github.com/MikuAuahDark/simplewebp) | BSD-3 | 2026-12-13 | ideas-only | Single file if WebP is wanted; no partial decode |
| [jebp](https://github.com/matanui159/jebp) | see repo | 2022-08-29 | reject | Lossless only |
| [material-color-utilities](https://github.com/material-foundation/material-color-utilities) `cpp/quantize/wu.cc` | Apache-2.0 | 2026-12-30 | ideas-only | The full path needs Abseil; Wu alone is C++ vectors. A small histogram on the 64 px thumbnail is enough |
| [libimagequant](https://github.com/ImageOptim/libimagequant) | GPL-3.0 | 2026-06-21 | reject | Licence |
| [flozz/StackBlur](https://github.com/flozz/StackBlur) | MIT | 2026-12-05 | ideas-only | JavaScript; the algorithm is short |

Blur for a Now Playing background (proposed): box-average the cover to about
12x16, scale up bilinearly, darken, dither for RGB565. No library, no blur pass.

## 4. Fonts and fallback

See [fonts-text.md](fonts-text.md): FreeType (FTL) with device fonts for CJK.
Added here:

| Library | Licence | Verdict | Why |
|---|---|---|---|
| [Tehreer/SheenBidi](https://github.com/Tehreer/SheenBidi) | Apache-2.0, pushed 2026-12-26 | ideas-only until right-to-left is wanted | FriBidi, the usual choice, is LGPL |
| [TakWolf/fusion-pixel-font](https://github.com/TakWolf/fusion-pixel-font) | OFL fonts, MIT tools | reject | Pixel style |
| [notofonts/noto-cjk](https://github.com/notofonts/noto-cjk) | OFL (`Sans/LICENSE`) | reject | The stock rootfs already has CJK and Hangul fonts |

Fallback needs no library: try each face in order with `FT_Get_Char_Index`.

## 5. Lyrics

Keep the own parser. Found C/C++ options are small or C++20
([libdlp](https://github.com/TypeDreamMoon/libdlp), MIT, reject). Gap: enhanced
LRC word stamps `<mm:ss.xx>` are not parsed, so they would be shown as text
(read in `parse_lyrics`).

## 6. D-Bus, BlueZ, Wi-Fi, HTTP

| Need | Verdict | Why |
|---|---|---|
| D-Bus client | reject all | Not needed: control goes through `sys_server`, track names through the `/var/run/bt_media_server` text socket (`docs/re/p40-bt-app.md`). libdbus is AFL/GPL, sd-bus is LGPL |
| BlueZ library | reject | Same; the stock BlueZ is 4.101 |
| wpa_supplicant control (hostap `wpa_ctrl.c`, BSD) | keep own | `os_wpa` already does it in about 40 lines |
| [h2o/picohttpparser](https://github.com/h2o/picohttpparser) (MIT or Perl) | ideas-only | Compare header and chunk handling with `svc_http.c` |
| [cesanta/mongoose](https://github.com/cesanta/mongoose) | reject | GPL-2.0 or commercial |
| [civetweb](https://github.com/civetweb/civetweb), [cpp-httplib](https://github.com/yhirose/cpp-httplib) | reject | We plan no server |
| [Mbed-TLS](https://github.com/Mbed-TLS/mbedtls) (Apache-2.0 or GPL) | ideas-only | Only if HTTPS radio is ever wanted |

## 7. Files, crashes, watchdog, queues

**exFAT and FAT.** No userspace library makes them safe. The card driver is in the
kernel; the repair tools are GPL. Keep state on UBIFS `/data`, as CORE-SPEC says.
For files written to the card (playlist export), assume a power cut can leave
either file damaged (inferred). Test idea: model write, fsync, rename, directory
fsync with a crash step in TLA+, and have the reader reject bad files.
[CrashMonkey](https://github.com/utsaslab/crashmonkey) (2022) and
[ALICE](https://github.com/madthanu/alice) (2018) are old: ideas-only.
[littlefs](https://github.com/littlefs-project/littlefs) (BSD-3) shows good
power-loss testing: ideas-only.

**Crash record.** Write our own in the signal handler that already has to mute:
signal, fault address, pc, ra, sp, a few hundred stack words and the load map,
with raw `write` to a prepared file. Resolve on the host against the unstripped
binary (proposed).
[libunwind](https://github.com/libunwind/libunwind) (MIT) and
[libbacktrace](https://github.com/ianlancetaylor/libbacktrace) (BSD): ideas-only.
[breakpad](https://github.com/google/breakpad) (BSD): reject, too large.

**Watchdog.** There is no `/dev/watchdog` (`docs/re/k22-watchdog-reset.md`), so
[watchdogd](https://github.com/troglobit/watchdogd) is useless here: reject. The
supervisor restarts after exit but does not notice a hang. Add a heartbeat
(proposed). `/proc/jz/reset/wdt_control` only catches kernel stalls.

**Queues.** Keep the own C11 code and model it.
[readerwriterqueue](https://github.com/cameron314/readerwriterqueue) (BSD),
[SPSCQueue](https://github.com/rigtorp/SPSCQueue) (MIT),
[ck](https://github.com/concurrencykit/ck) (BSD) and
[TPCircularBuffer](https://github.com/michaeltyson/TPCircularBuffer) (zlib):
ideas-only.

## 8. Tying TLA+ to the C code

| Tool | Licence | Pushed | Verdict | Use |
|---|---|---|---|---|
| Trace validation with our jar | n/a | | adopt | Below |
| [tlaplus/CommunityModules](https://github.com/tlaplus/CommunityModules) | MIT | 2026-12-16 | adopt later | `Json` and `IOUtils` read NDJSON logs directly; needs the 4.9 MB deps jar (release 202612160103) |
| [etcd-io/raft `tla/`](https://github.com/etcd-io/raft/tree/main/tla) | Apache-2.0 | 2026-12-11 | ideas-only | Best worked example: `Traceetcdraft.tla`, `validate.sh` |
| [microsoft/CCF](https://github.com/microsoft/CCF) | Apache-2.0 | 2026-12-31 | ideas-only, from history | Commit 3bab46ef "Remove TLA+ specifications and associated tooling (#8663)"; main has no `.tla` files now. The reason was not read |
| [SequencyLabs/tla-trace](https://github.com/SequencyLabs/tla-trace) | MIT or Apache-2.0 | 2026-12-16 | reject | Needs Python 3.10 and a Cargo-built checker |
| [Serpentian/tlac](https://github.com/Serpentian/tlac) | no licence file seen | 2026-02-26 | reject | Licence |
| [mongodb-labs/tla-trace-checker](https://github.com/mongodb-labs/tla-trace-checker) | none seen | archived, 2020 | reject | Old |
| [CBMC](https://github.com/diffblue/cbmc) 6.11.0 | BSD-4-Clause (tool only) | 2027-01-01 | adopt | Checks the C itself within loop bounds: `parse_lyrics`, header parsers, ring arithmetic, volume mapping. Its source has a `mipsel` config (`src/util/config.cpp`). Not installed or run here |
| [cbmc-starter-kit](https://github.com/model-checking/cbmc-starter-kit), [aws-c-common](https://github.com/awslabs/aws-c-common) proofs | MIT-0, Apache-2.0 | 2026 | ideas-only | Harness layout |
| [ESBMC](https://github.com/esbmc/esbmc) | mixed; check solvers | 2027-01-01 | ideas-only | Second opinion to CBMC |
| [GenMC](https://github.com/MPI-SWS/genmc) | MIT or Apache-2.0 | 2026-10-31 | ideas-only | Checks C11 memory orders; needs LLVM 19 to 22 |
| [Relacy](https://github.com/dvyukov/relacy) | BSD | 2026-11-27 | reject | Code must be rewritten for it |
| [Spin](https://github.com/nimble-code/Spin), [P](https://github.com/p-org/P), [Quint](https://github.com/quint-co/quint), [Apalache](https://github.com/apalache-mc/apalache) | BSD, MIT, Apache, Apache | 2026 to 2027 | ideas-only | We have chosen TLA+ and TLC |

**Memory order.** TLC interleaves whole steps. That does not check acquire and
release. The device has one core, so hardware reordering between our threads
should not show (inferred); the compiler can still reorder around a wrong or
missing order. Use TSan on the host, and GenMC if a ring bug survives.

**Counterexample to C.** TLC has `-dumpTrace <format> <file>` and
`-simulate file=X,num=Y` (seen in `-help` of our jar). A small replay program
can feed those steps to the C state machine (proposed, not tried).

### Trace validation recipe

1. In the named state-change functions, append one line per step to a buffer:
   event and values. Convert to a TLA+ module on the host (a sequence of records).
2. The trace spec takes one model action per line.
3. A `POSTCONDITION` requires that the whole log was consumed.

```tla
TInit == Init /\ i = 1
TNext == i <= Len(Trace) /\ i' = i + 1 /\
         \/ Trace[i].ev = "start" /\ Start
         \/ Trace[i].ev = "vol"   /\ Vol(Trace[i].v)    \* one line per action
Accepted == TLCGet("stats").diameter - 1 = Len(Trace)
```

Tried here on a toy model of the CORE-SPEC section 4 volume states, with two
hand-written traces (TLC 2026.09.17, 2 workers):

| Trace | Result | Distinct states | Depth | Time |
|---|---|---|---|---|
| 8 legal steps | accepted, no error | 9 | 9 | 0.9 s wall |
| writes sound straight after ARMING | rejected (postcondition false, exit 10) | 4 | 4 | 0.8 s wall |

This shows the method runs. No C code produced those traces. The files were
scratch and are not in the repo.

When a step of the C code is not logged, let the trace spec allow it as a hidden
step, and bound how many in a row. If the code and model disagree, decide which
one is wrong; do not loosen the model just to pass.

## Order of work (proposed)

1. Generated fold and pinyin tables.
2. Trace hooks for output and engine, checked against the models in
   `docs/design/tla/`.
3. Crash record and supervisor heartbeat.
4. CBMC harnesses for the parsers.
5. JPEGDEC trial against the current art tests.

## Limits of this survey

- GitHub search found little for several needs; that does not show nothing exists.
- Only the items marked as measured were built. Nothing ran on the device.
