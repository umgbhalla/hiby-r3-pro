# Libraries: what to take (libs-decide, 2027-01-02)

## Short answer

1. **Nothing new goes into the player binary now.** No candidate is clearly better than what we have.
2. **Adopt** the SACD description to write our own ISO reader, and CBMC on the host to check C parsers.
   CommunityModules is optional. The pinyin data is good, once the owner accepts the Unicode licence.
3. **Do not plan on live DST.** The only permissive decoder is correct, but too slow for this CPU.
4. **Keep our JPEG code.** JPEGDEC is faster, but it reads outside its buffer and can hang.
5. Our cover code can lose up to a quarter of its work with two small edits, and can open four more JPEG types.

Nothing here ran on the device. This replaces the verdicts in
[libs-audio.md](research/libs-audio.md) and [libs-system.md](research/libs-system.md) for these ten items.

## Verdicts

| Candidate | Licence (read in the pinned commit) | Verdict | Why |
|---|---|---|---|
| [sacd-spec](https://github.com/dsd-toolbox/sacd-spec) | CC BY 4.0; test images CC0 | **adopt**, as a document | A frame reader written from it matched all 203 audio areas we compared |
| [CBMC](https://github.com/diffblue/cbmc) 6.11.0 | BSD 4-clause | **adopt**, host tool | Checked two of our functions in full within bounds, and caught a planted bug |
| [pinyin-data](https://github.com/mozillazg/pinyin-data), `kMandarin.txt` only | MIT; the data is Unihan, Unicode licence v3 | **adopt after the owner says yes** | 41,984 bytes give Chinese names a sort order and an A to Z letter |
| [CommunityModules](https://github.com/tlaplus/CommunityModules) | MIT | **adopt, optional**, host tool | Reads log lines straight into TLC. Take the small jar, not the `deps` jar |
| [libbs2b](https://github.com/alexmarsev/libbs2b) | MIT | only if the owner wants crossfeed | Small and cheap; not a stock feature |
| [libebur128](https://github.com/jiixyj/libebur128) v1.2.6 | MIT, plus BSD 3-clause `queue.h` | only if we add a loudness scan | Works; the newest commit does not compile for MIPS |
| [Rockbox libtta](https://github.com/Rockbox/rockbox/tree/master/lib/rbcodec/codecs/libtta) | BSD 3-clause for the C files; the `.S` files are **GPL** | only if the owner wants TTA | Lossless in our test, but it can open one file at a time |
| [orpheic dstdecoder](https://github.com/orpheic/orpheic-decoders) | MIT | **ideas only**; was "adopt" | Correct on valid frames, too slow (below) |
| [JPEGDEC](https://github.com/bitbank2/JPEGDEC) | Apache 2.0 | **reject**; was "replace" | Out-of-bounds read, endless loop, reports success on pictures it did not decode |
| [Rockbox libmusepack](https://github.com/Rockbox/rockbox/tree/master/lib/rbcodec/codecs/libmusepack) | BSD 3-clause, but `minimax.h` is **LGPL 2.1** | **reject** | `mpc_decoder.c` includes the LGPL file. Not a stock format either |

Replace: none.

## Pinned versions

| What | Commit or release |
|---|---|
| sacd-spec | `57ee114e4c12c1599a05810ca79a7ba5f0c60e77` |
| CBMC | tag `cbmc-6.11.0`, `820ff0f555b43fb78e0cd9332e498461bd14244b` |
| pinyin-data | `5294a278fbb187bd8fe966b7e83151e0416f22b3` (Unihan 18.0) |
| CommunityModules | release `202612160103`, `1208ecff78e617762ca5d85d2bcdd75a06cc7a13` |
| libbs2b, if wanted | `5ca2d59888df047f1e4b028e3a2fd5be8b5a7277` |
| libebur128, if wanted | tag `v1.2.6`, `67b33abe1558160ed76ada1322329b0e9e058b02` |
| Rockbox libtta, if wanted | `0978dd815afa32068f332d72f5bd69332ca0a637` |
| Tested, not taken | orpheic `780a96f7753aeec74f3d668b1657906b4701f154`; JPEGDEC `ff585f2fd2bdc2c5776a368aaae818071e1b60a5` |

## How the numbers were made

- **Code size**: code and constants of the library's own object file, built with the device flags at -O2.
  The linked size is smaller when parts are unused. libc and the C++ runtime are not counted.
- **Work**: instructions counted by a small MIPS interpreter written for this test. It ran the real device
  binaries. Where I compared the output (DST, JPEG, TTA) it was byte for byte the same as on the host.
- A 1 GHz core finishes at most about 1000 million instructions a second, and really fewer, because it waits
  for memory (inferred). So **read every figure as a lower limit**, not as a device timing.
- **Mac speed**: best of several runs while the machine was busy.

| | MIPS code | Heap (on the Mac) | Work on MIPS | Mac time per second of sound |
|---|---|---|---|---|
| orpheic DST | 56.3 KB | 48 to 73 KB for stereo | 524 to 907 M per second of stereo | 24 to 40 ms |
| JPEGDEC | 63.2 KB | 18 KB, plus the same 2.0 MB grid | see "Covers" | 8.0 ms for a 1000 px cover |
| ours: `lib_art.c` + tjpgd + stb_image | 15.2 + 8.2 + 23.0 KB | 2.0 MB at 360 px (averaging grid); up to 5.6 MB for progressive | see "Covers" | 15.8 ms for the same cover |
| libbs2b | 15.3 KB | 104 bytes | 1.5 M (float) to 2.3 M (int32) per second at 44.1 kHz | about 0.1 ms |
| libebur128 | 20.6 KB | 1.1 MB | 7.5 M per second at 48 kHz; 82 M with true peak | 1 ms; 3 to 5 ms with true peak |
| libtta | 7.0 KB | none; 21 KB static | 25 M per second at 44.1/16; 57 M at 96/24 | 3 ms; 6 ms |

## DST and SACD ISO

```text
million instructions per second of stereo sound (counted, not timed)

DST, 17-32 tap filters      608  ############
DST, 113-128 tap filters    907  ##################
DSD64 to 88.2 kHz (ours)    155  ###
core at its very best      1000  ####################
```

- **Correct on good data:** all 73 frames that the test set marks as valid were accepted, and 188 of 208 tracks
  matched. The other 20 tracks all hold damaged, short or invalid frames, where it differs from the SACD text.
  On the Mac it ran about 25 to 40 times faster than playback.
- **Too slow here:** long filters plus our DSD conversion need about 1060 M, more than the core has.
  Short filters need about 760 M, before any waiting. I expect real discs to use long filters (inferred).
- **A rewrite does not look like a rescue.** A bare 32-bit loop with 128 taps and byte tables, fed random data,
  also cost about 900 M. It is an estimate of the shape, not a decoder.
- **Damaged frames:** it accepts 58 of 74 frames that the test set marks as invalid, and turns them into noise.
  18,000 altered frames under ASan and UBSan gave no fault.
- Its README says an AI model wrote the code and that copying cannot be fully ruled out.

What to do:

1. Write `app/core/dsd/dsd_iso.c` from sacd-spec parts 1 to 4, for **plain DSD** areas only.
2. If an area holds DST frames, return `CORE_ERR_UNSUPP`, and let the UI say "compressed SACD".
   The sector flag decides this, not the disc's table of contents.
3. Users can convert such discs to DSF on a computer.
4. Revisit only if a device timing shows room. Then use orpheic on the host as the reference.

Wiring: keep a clone in git-ignored `third_party/sacd-spec` (190 MB of images). The test reads
`corpus/manifest.json` and skips when the clone is missing. Put this line in the file header and the About
text: "Written from sacd-spec by its contributors, CC BY 4.0".

One thing to know: the authors of sacd-spec read GPL and LGPL code to write it, and say so in their
PROVENANCE file. We take facts from it, no code. We must not open the code they read.

## Covers (JPEG)

Work for one cover, in millions of instructions. "Edited" is our code with the two edits below.

| Picture to size | ours now | ours edited | JPEGDEC, same two edits |
|---|---|---|---|
| 1000 px 4:2:0 to 360 | 277 | 207 | 97 |
| 1000 px 4:4:4 to 360 | 318 | 247 | 125 |
| 3000 px 4:2:0 to 360 | 506 | 462 | 130 |
| 600 px 4:2:0 to 64 | 39 | 38 | 9 |

Why JPEGDEC is still rejected (all seen here, built without SIMD as on MIPS):

- A heap read outside the buffer in `JPEGDecodeMCU_P`, from a slightly altered progressive file.
  Upstream issue 147 describes this kind of fault and is open.
- An altered file with restart markers kept it busy until I stopped it: 15 s, and 12 s in a second build.
- 4:1:1 and 4:1:0 pictures: "success", nothing drawn. CMYK: "success", wrong colours.
- Progressive pictures come out at 1/8 size only. A 600 px cover drops from 28.5 to 21.0 dB.

Our code passed 9000 altered files (30 runs of 300) with no fault. Look at JPEGDEC again when those issues are closed.

**Better: three edits to our own `lib_art.c`** (tried on a scratch copy; sent to core-library):

1. `sink_px` does two 64-bit divisions per pixel. Use a table made once in `sink_init`.
2. `sink_finish` blends even when no scaling is needed (`n == px`). Write the pixels directly.
3. `jpeg()` gives up when tjpgd refuses a baseline file. Fall through to stb_image instead. Then 4:4:0, 4:1:1,
   4:1:0 and CMYK covers open too, if they fit the 6 MB limit (about 880 x 880).

Edits 1 and 2 gave the same pixels as before in all five cases compared.

## Pinyin order

- Use `kMandarin.txt` only. Do **not** use `pinyin.txt`, `zdic.txt` or `cc_cedict.txt`: they mix in data
  collected from a website and from CC-CEDICT, which have other terms.
- Measured: 20,924 of 20,992 characters have a reading, and all of GB2312 is covered. There are 1312
  syllables with tone, so a `uint16_t` rank per character takes 41,984 bytes.
- One reading per character, so a few names sort in the wrong place: 重庆 under Z, 长江 under Z, 曾 as a
  surname under C. A short list of surnames would fix the common ones (proposed).
- If the owner says no: the first 3755 GB2312 characters are already in pinyin order (3699 of them agree) and
  `lib_tab_gbk` holds them. That covers common simplified characters, not traditional ones.

Wiring: `gen_tables.py` reads the file and writes `lib_tab_pinyin[20992]`. The name comparison uses the rank
for two Han characters. `lib_letter` finds the letter from 23 rank limits. Add the Unicode licence text and the
MIT text under `app/core/third_party/unihan/`.

## CBMC

CBMC checks the C code itself, for every input up to a size limit. TLA+ checks a model. Both are needed:

- **TLC proves the model within its bounds, not the C code.**
- **CBMC proves the C function within its bounds, not larger inputs, threads or the device.**

| Function, built for mipsel | Bound | Result | Time |
|---|---|---|---|
| `lib_b64`, also in place | 12 input bytes | passed, 56 checks | 0.4 s |
| `lib_b64`, output buffer one byte too small (planted) | 12 bytes | caught | 0.3 s |
| `jpeg_sof` | 4 to 40 bytes | passed, 93 checks | 28 s |
| `lib_natcmp`, order of three names | up to 2 characters each | **not finished**, stopped at 240 s | |

The last one used about 2.9 GB. Keep runs small or use the remote build machine.

Wiring: one file per function in `app/core/test/cbmc/`, run by hand, not in the normal build.

```sh
# clang on the Mac refuses the 32-bit ABI: preprocess first and name the file .i
cbmc harness.i --arch mipsel --bounds-check --pointer-check \
     --unwind 13 --unwinding-assertions --object-bits 12
```

Good next targets: `parse_lyrics`, the ID3 and MP4 header readers, ring index arithmetic, `out_volume_att`.

## CommunityModules

Tried with a toy model of the volume states and hand-written logs, 2 workers. No C code made these logs.

| Log | Result | States found | Depth | Time |
|---|---|---|---|---|
| 7 legal steps | accepted | 8 | 8 | 47 s, on a busy machine |
| one illegal step | rejected | 2 | 2 | 9 s |
| 3 legal steps, small jar + gson | accepted | 4 | 4 | under 1 s in TLC |

Take `CommunityModules-202612160103.jar` (145 KB) and `gson-2.8.6.jar` (Apache 2.0). The `deps` jar also bundles
JGraphT (LGPL 2.1 or EPL 2.0), so keep it out. Put both in git-ignored `third_party/tla/` and add them to `-cp`.

## If the owner wants the extras

- **Crossfeed:** copy `bs2b.c`, `bs2b.h`, `bs2btypes.h`, `COPYING`. Run it after the EQ, off by default. It turns
  bit-perfect off.
- **Loudness scan:** copy `ebur128.c`, `ebur128.h`, `queue/sys/queue.h`, `COPYING`. Use histogram mode and sample
  peak. Our -23 LUFS test tone read -23.009. Run it in the worker thread, on power only (proposed).
- **TTA:** copy `ttadec.c`, `ttadec.h`, `ttalib.h`, `filter.h`, `README`. Never the `.S` files. Its state is global,
  so move it into a struct first: gapless needs two open files. It stops at about 68 minutes at 44.1 kHz. It was
  not tested with damaged files.

## Not done

- No device run, so no real timing.
- No real SACD image; only the synthetic test set.
- JPEG tests used one photo in many sizes and formats.
- Patents were not looked at.
