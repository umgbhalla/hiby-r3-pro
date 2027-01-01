# Audio-side libraries (agent libs-audio, 2027-01-02)

Host-side reading and compiling only. Nothing ran on the device.
Labels: **read** = I opened the file or the GitHub API; **measured** = I built or ran it on the host; **inferred**.

## 1. What matters

1. **libxaac is bigger than the whole size budget.** Linked alone for MIPS it is 1.59 MB of code (measured).
   CORE-SPEC asks for a stripped core under 1.5 MB.
2. **DST now has a permissive decoder**: orpheic-decoders (MIT, C++17). CORE-SPEC and `dsd.md` say none is known.
3. **SACD ISO has a permissive description to write from**: dsd-toolbox/sacd-spec (CC BY 4.0, test corpus CC0).
4. **WMA still has no usable decoder.** Everything complete that I opened is GPL or LGPL.
5. **"MIPS DSP ASE" code does not help.** The X1000E has MXU1 and no DSP ASE
   (`docs/design/research/mips-efficiency.md`).
6. The decoders already vendored are the right ones.

## 2. Already in the tree

`app/core/third_party`: alac (notice only, C rewrite), dr_flac, libogg, libopus (fixed point), libvorbis,
libxaac, minimp3, monkeys_audio (notice only, C rewrite), stb_image, tjpgd, wavpack.
Own code: resampler, EQ and tone, speed change, DSD to PCM and DoP, CUE, tags, MP4, gapless trimming.
The dr_libs and WavPack commits recorded in their READMEs equal the upstream heads on this date (read).

## 3. Verdicts

Sizes are repository sizes from the GitHub API unless a line says measured.

| Library | Need | Licence (read) | Last commit | Size or cost | Verdict |
|---|---|---|---|---|---|
| [orpheic/orpheic-decoders](https://github.com/orpheic/orpheic-decoders) `dstdecoder` | DST | MIT | 2026-11-18 | 56 KB MIPS object (measured); about 8 KB table per filter | **adopt** (trial) |
| [dsd-toolbox/sacd-spec](https://github.com/dsd-toolbox/sacd-spec) | SACD ISO reader, DST | CC BY 4.0; corpus CC0 | 2026-12-24 | spec, no code | **adopt** as reference |
| [libxaac](https://github.com/ittiam-systems/libxaac) (vendored) | AAC | Apache 2.0 | 2026-10-01 | 1.59 MB linked (measured); about 14 MB mapped (`aac.c`) | keep, but see 4.1 |
| [PacketVideo AAC in AOSP](https://github.com/aosp-mirror/platform_external_opencore/tree/master/codecs_v2/audio/aac/dec) | AAC, HE-AAC v1/v2 | Apache 2.0 (file headers) | 2010-04-02, archived | 186 KB linked, 108 KB state (measured) | **ideas-only** until it passes 4.1 |
| TTA decoder in [Rockbox](https://github.com/Rockbox/rockbox/tree/master/lib/rbcodec/codecs/libtta) `ttadec.c` | TTA | 3-clause BSD header, True Audio Software | 2027-01-01 | 17 KB source | adopt only if TTA is wanted (not in stock) |
| libmusepack in [Rockbox](https://github.com/Rockbox/rockbox/tree/master/lib/rbcodec/codecs/libmusepack) | Musepack | BSD 3-clause (COPYING and header) | 2027-01-01 | about 150 KB source | adopt only if wanted (not in stock) |
| [libtremor in Rockbox](https://github.com/Rockbox/rockbox/tree/master/lib/rbcodec/codecs/libtremor) | Vorbis, integer only | BSD (Xiph) | 2027-01-01 | small | ideas-only: fallback if libvorbis is too slow |
| [Snesnopic/libtak](https://github.com/Snesnopic/libtak) | TAK | MIT; says no code from other TAK code | 2026-12-31 | 327 KB repo, C++20 | ideas-only: two days old, not in stock |
| [jiixyj/libebur128](https://github.com/jiixyj/libebur128) | R128 scan of untagged files | MIT | 2026-11-19 | one 60 KB C file | adopt only if we add a loudness scan |
| [libbs2b (alexmarsev)](https://github.com/alexmarsev/libbs2b) | crossfeed | MIT | 2014-10-17 | one 30 KB C file | adopt only if crossfeed is wanted (not in stock) |
| [dbry/audio-resampler](https://github.com/dbry/audio-resampler) | resampler, biquad, dither, stretch | BSD 3-clause | 2026-03-08 | 16 to 219 KB RAM for its two small presets (its README) | ideas-only: first choice if ours sounds or costs wrong |
| [xiph/speexdsp](https://github.com/xiph/speexdsp) `resample.c` | resampler with a fixed-point build | BSD 3-clause | 2026-12-01 | one file | ideas-only: fallback if float is too slow |
| [libsamplerate](https://github.com/libsndfile/libsamplerate) | resampler | BSD 2-clause | 2026-08-13 | large coefficient tables (inferred) | reject: no gain over ours |
| [r8brain-free-src](https://github.com/avaneev/r8brain-free-src) | resampler | MIT | 2026-11-11 | C++, double precision | reject: too heavy |
| [waywardgeek/sonic](https://github.com/waywardgeek/sonic) | speed change | Apache 2.0 | 2026-03-14 | small C | reject: tuned for speech |
| [CMSIS-DSP](https://github.com/ARM-software/CMSIS-DSP) | biquads | Apache 2.0 | 2026-12-16 | 98 MB repo | reject: made for ARM; our 13+10 biquads need no library |
| [otoya-studio/dsd-dst](https://github.com/otoya-studio/dsd-dst) | DST | Apache 2.0 or MIT | 2026-11-29 | 28 KB, Rust | ideas-only: short source to port if orpheic fails |
| [dsd-toolbox/scarletbook-rs](https://github.com/dsd-toolbox/scarletbook-rs) | SACD reader with C interface | Apache 2.0 or MIT | 2026-12-26 | Rust | ideas-only: we have no Rust toolchain in this build |
| [bleggett/dst-decoder](https://github.com/bleggett/dst-decoder) | DST | says Apache 2.0, is a port of the MPEG reference code | 2026-06-12 | Rust | reject: doubtful licence |
| [ocean-feng/libdstdec](https://github.com/ocean-feng/libdstdec) | DST | no LICENSE; ISO/MPEG header limits use to conforming products | 2014-08-21 | C | reject |
| Rockbox `dst_decoder.h`, `libwma`; [sacd](https://github.com/Sound-Linux-More/sacd); sacd-ripper | DST, WMA, SACD | LGPL (from FFmpeg) or GPL | | | reject |
| [OxideAV/oxideav-wma](https://github.com/OxideAV/oxideav-wma), [oxideav-tta](https://github.com/OxideAV/oxideav-tta) | WMA, TTA | MIT | 2027-01-01, 2026-12-27 | Rust | reject: Rust; WMA unfinished, tables taken from the vendor DLL |
| [xOpenLee/wmaDecode](https://github.com/xOpenLee/wmaDecode) | fixed-point WMA | GPL (Rockbox header) | | | reject |
| [fdk-aac](https://github.com/mstorsjo/fdk-aac), [faad2](https://github.com/knik0/faad2), [libhelix](https://github.com/ultraembedded/libhelix-mp3) | AAC, MP3 | own Fraunhofer terms; GPL; RPSL | | | reject |
| [libcue](https://github.com/lipnitsk/libcue) | CUE | GPL 2 | 2026-11-26 | | reject: ours stays |
| [TagLib](https://github.com/taglib/taglib) | tags | LGPL 2.1 or MPL 1.1 | 2027-01-01 | | reject: neither is on our list |
| [ldacBT](https://github.com/EHfive/ldacBT) | LDAC encoder | Apache 2.0 | 2026-06-27 | build script over AOSP libldac | reject: stock Bluetooth already encodes LDAC |
| [AOSP aptX encoder](https://android.googlesource.com/platform/packages/modules/Bluetooth/+/refs/heads/master/system/embdrv/encoder_for_aptx/) | aptX | Apache 2.0 ([copy](https://github.com/Sujant-h/android_external_aptxenc)) | 2023-01-05 (copy) | small C | ideas-only, see 4.3 |
| [arkq/openaptx](https://github.com/arkq/openaptx), [libfreeaptx](https://github.com/regularhunter/libfreeaptx), [libopenaptx](https://github.com/pali/libopenaptx) | aptX | MIT but README forbids binary redistribution (patents); LGPL; GPL 3 | | | reject |
| [shairport-sync](https://github.com/mikebrady/shairport-sync) | AirPlay receiver | per file | 2026-12-24 | needs several system libraries (inferred) | reject: keep the stock receiver |
| [gmrender-resurrect](https://github.com/hzeller/gmrender-resurrect); [pupnp](https://github.com/pupnp/pupnp) | DLNA renderer | GPL 2; BSD 3-clause | 2026-12 | GStreamer; large | reject; keep the stock `dmrd` |

Kept as they are, no better candidate found: dr_flac, minimp3, libopus, libvorbis and libogg, WavPack,
the ALAC and APE rewrites, own DoP packing, own DSD-to-PCM (integer, tested, `dsd.md`), own CUE, tag and
gapless code.

## 4. Details

### 4.1 AAC: size against trust

Same flags (`mipsel-linux-musleabihf`, `mips32r2+nomadd4`, `-O2`, `--gc-sections`, stripped), each linked
with a stub that calls the decode entry point (measured):

~~~text
                          code         data + bss        a program with no codec
libxaac (vendored)   1,592,568 B       66 KB (stub)      3,844 B of code
PacketVideo AAC        186,448 B      120 KB (stub)
~~~

Limits of the small one: 16-bit output only (its API header), no USAC or LD profiles (no such sources),
last changed in 2010, so it needs fuzzing before it sees files from a card.

My host test was **not** a pass. Input: 30 s from macOS `afconvert`, my own 60-line ADTS driver.

| Stream | Result |
|---|---|
| HE-AAC v1 | decoded; one channel 28.6 dB against Apple's decoder, the noise channel 7.4 dB |
| AAC-LC | all frames "ok", output all zero, at -O0 and -O1 alike |
| HE-AAC v2 | the driver died with no output |

I did not find the cause. It may well be my driver. So: do not swap today. If core size matters, the first
step is to make LC and v2 work in a harness. The other way is to cut libxaac's USAC and surround files,
which means editing it (inferred that this is possible; not tried).

### 4.2 DST and SACD ISO

- orpheic's header says it was written from ISO/IEC 14496-3 Subpart 10, with FFmpeg used only to compare
  output. That is the author's claim. The repo has two commits and 2 stars.
- Comments are partly in Greek. It uses `std::vector`, so it needs the C++ runtime we already link.
- It has SSE2 and NEON paths and a plain 64-bit-word path. We would run the last one on a 32-bit core.
  **Speed on the X1000E is unknown and is the deciding test.** I compiled it; I did not run it.
- sacd-spec's `corpus/` has synthetic images with expected results: something to test a reader and a DST
  decoder against without a disc. Its PROVENANCE says the authors checked it against GPL and LGPL readers.
- CC BY 4.0 needs a credit line.

### 4.3 aptX

The stock bridge `libbt-aptx-bridge.so` needs `libavm.so` and `libbt-aptx.so`, which are not in the image
(`docs/re/k24-bt.md`). The AOSP encoder is Apache 2.0, so a replacement library is legally possible. It
would have to be a glibc shared object that satisfies the stock bridge: reverse engineering first, and no
promise it loads (inferred).

### 4.4 What other players do (ideas only)

- [tierce-cf](https://github.com/kjostuff/tierce-cf) (original R3, **MIT**, 2026-12-31): FFmpeg LGPL for the
  extra formats, own 5-band EQ with a bypass when flat, and a DLNA **client** (`app/dlna.c`: browse a server
  and stream FLAC and MP3). We have no DLNA browsing; this one may be copied with its notice.
- [Rockbox](https://github.com/Rockbox/rockbox): fixed-point codecs for weak cores; its DSD and DST path is
  GPL over LGPL code.
- [squeezelite](https://github.com/ralph-irving/squeezelite) (GPL 3) and [moOde](https://github.com/moode-player/moode)
  (GPL 3): read only the licence and description; nothing taken.

## 5. Suggested order

1. core-dsd: try orpheic's `dstdecoder` on the host against the sacd-spec corpus, then time it on the device.
2. core-dsd: write the SACD ISO reader from sacd-spec.
3. core-decode-lossy: measure the linked size of the core with libxaac and decide (4.1).
4. WMA: leave out, or the owner decides on another route. No library solves it.

## 6. Limits of this survey

- GitHub search is rate limited and misses things; "none found" is not "none exists".
- For Rockbox and single files I read file headers, not every file in a directory.
- Patents are not assessed. A copyright licence is not a patent licence.
- No model checking here: this is a library survey.
