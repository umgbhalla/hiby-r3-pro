# Font fallback plan: Chinese, Japanese, Korean and Cyrillic titles

Date 2027-01-02. Role `halo-font-fallback`, round 3. **Plan only:** no font assets, generator,
Halo patches or UI code were changed. Static/host work only (no device, adb, USB, emulator or
flashing); `~/hub/PopkaStudio` was read-only and its `.env`/`studio`/secrets were not touched.

Labels: **measured** = computed on the host with the repo's own `halo_assets.py` rendering and
packing functions (and cross-checked against a real generator run); **observed** = read from
this repo or the cited docs/font tables; **estimated / proposed** = derived or a design choice
not yet tested on the 360x480 panel or the 1 GHz X1000E.

## 0. Short answer

1. **Cyrillic is nearly free.** The baked Inter faces already include the 66 Cyrillic glyphs of
   Russian (`А-Я а-я Ёё`). Adding the 32 missing Slavic letters (Ukrainian, Belarusian, Serbian,
   Macedonian, Bulgarian; U+0400–045F except the basic set, plus `Ґґ` U+0490–0491) to all four
   title/body Inter faces (28 SemiBold, 23 Medium, 23 SemiBold, 18 Medium) costs **23.6 KiB**
   of `.rodata` (**measured**). Full Inter Cyrillic (all 249 codepoints in U+0400–052F) costs
   144.4 KiB; that also buys archaic/historic letters and combining marks, so the 32-glyph set
   is the sensible one.
2. **A fallback chain is needed either way.** Halo today has one `HaloFont` per draw call and
   silently drops absent codepoints. A small Halo patch (proposed `0005`) plus a generated
   replacement box makes missing glyphs visible and lets one title mix Inter Latin, Cyrillic,
   Han, kana and Hangul. Replace all single-font lookups (`halo_text`, width/fit/mid, items and
   roll) so measurement, ellipsis and drawing agree.
3. **Embedded CJK is countable and fits only as subsets.** At 3 sizes (18/23/28 px), measured
   on `NotoSansCJKsc-Regular.otf` v2.004 (SC face; same CFF outlines/metrics family for
   JP/KR, whose regional files were not measured locally):
   - Chinese 3,500 common + CJK punctuation: **3.35 MiB** raw `.rodata`
   - Japanese 2,136 Joyo-style kana+kanji + kana + punctuation: **2.19 MiB**
   - Korean 2,350 KS X 1001 Hangul + punctuation: **1.96 MiB**
   - All three common subsets together: **7.50 MiB** raw (~3.8–4.9 MiB estimated in LZO UBIFS)
   - All 20,976 Han + all 11,172 Hangul + kana + punctuation at 3 sizes: **29.48 MiB**
     (**estimated** from >1,000-glyph samples), which does not fit the ~12.8 MiB stock UBIFS
     headroom and should not be baked.
4. **Recommendation.** Phase 0 now: add the 32-glyph Slavic Cyrillic extension (+23.6 KiB) and
   the fallback/notdef infrastructure with Inter only. For CJK: prefer runtime rasterising
   (FreeType, OFL/Apache fonts already on rootfs or SD-loaded Noto) with a ≤1 MiB LRU glyph
   cache if full coverage is wanted; if self-contained SD-free CJK titles are required, bake
   **one target language's common subset only** (1.96–3.35 MiB raw) at 28/23/18, or all three
   (7.50 MiB raw) only if the owner accepts ~1/3 of the UBIFS free space. Do not embed full
   CJK and do not compress baked masks in `.rodata` (Halo needs direct pointers; UBIFS already
   LZO-compresses on flash).

## 1. What exists today

Observed in `app/halo/port/assets/halo.conf`, `halo_assets.h/.cpp` and generator output:

- Faces: Inter SemiBold 28, Inter Medium 23, Inter SemiBold 23, Inter Medium 18, Inter SemiBold
  64 (letter rail `A-Z # ? 0-9 space` only). 399 glyphs each on the four text faces.
- Charset: ASCII 0x20–0x7E, Latin-1 0xA0–0xFF, Latin Ext-A 0x100–0x17F, **basic Cyrillic
  0x0410–0x044F plus `Ё` U+0401 and `ё` U+0451 = 66 codepoints**, punctuation and symbols.
  Inter lacks NBSP U+00A0 (generator skips it with a warning).
- Exact generated data on the 32-bit target ABI (`HaloMask` 20 B, `HaloFont` 16 B, alias 16 B),
  parsed from `halo_assets.cpp` (**measured**):

| extern | source | px | glyphs | bits | ext | codes | masks | hdr | total | avg B/glyph |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `inter_28` | Inter SemiBold | 28 | 399 | 68,123 | 16,970 | 1,596 | 7,980 | 16 | 94,685 B (92.5 KiB) | 237.3 |
| `inter_23` | Inter Medium | 23 | 399 | 45,775 | 13,918 | 1,596 | 7,980 | 16 | 69,285 B (67.7 KiB) | 173.4 |
| `inter_23_sb` | Inter SemiBold | 23 | 399 | 46,485 | 13,918 | 1,596 | 7,980 | 16 | 69,995 B (68.4 KiB) | 175.4 |
| `inter_18` | Inter Medium | 18 | 399 | 28,174 | 10,678 | 1,596 | 7,980 | 16 | 48,444 B (47.3 KiB) | 121.4 |
| `inter_64` | Inter SemiBold | 64 | 39 | 34,303 | 3,632 | 156 | 780 | 16 | 38,887 B (38.0 KiB) | 996.4 |

  Font total 321,296 B (313.8 KiB) + 6 aliases × 16 B = 96 B + 96 icon masks 38,164 B
  (37.3 KiB) = **359,556 B (351.1 KiB)** of asset data. The generator's own summary line
  prints 351,016 B / 342.8 KiB because `do_font`/`do_icon` returns omit `codes[]`, font
  headers and icon `HaloMask` structs; the parsed value above is the actual `.rodata` cost.

### 1.1 Format and byte formula

Observed in `Halo.h` / `halo_draw.cpp` and `tools/halo_assets.py`:

- Mask: 4-bit alpha, row-major, stride `ceil(w/2)` bytes, high nibble = left pixel; per-row
  `ext` two bytes `[first,last]` non-zero columns (empty `[1,0]`). Sorted ascending `uint32_t`
  `codes[]`, binary search per codepoint.
- For a font with `G` glyphs and `B` total bit bytes, `E` total ext bytes:
  `data = B + E + 4*G + 20*G + 16` bytes. Per glyph fixed overhead is **24 bytes**
  (4 code + 20 `HaloMask`), plus `2*h` ext bytes, plus `h*ceil(w/2)` bit bytes.
- At 23 px a full-width Han glyph averages `w=22.1, h=22.7`, `bits=257.7 B`,
  `ext=45.4 B`, fixed 24 B = **327.1 B/glyph** (**measured**). At 28 px it is 444.9 B; at
  18 px it is 219.2 B. A glyph's cost is therefore dominated by its ink box and height, not
  by the font file size.
- Halo has no runtime font loader. Missing codepoints are silently skipped by `glyph()`
  (`halo_draw.cpp` binary search returns `nullptr`); `halo_text_width`, `fit_glyphs` and
  `halo_text` just omit them. Patch `0002-utf8-overread.patch` validates UTF-8 and returns
  U+FFFD on malformed bytes, but Inter has no U+FFFD mask, so it is skipped too.

### 1.2 Current Cyrillic coverage and gaps

Measured by parsing the Inter cmap (2,852 codepoints total) and `inter_*_codes[]`:

- Already baked (66): U+0410–044F (А–Я, а–я) + U+0401 `Ё`, U+0451 `ё`. This covers Russian
  and Bulgarian-style basic Cyrillic. `inter_64` has no Cyrillic at all.
- Inter contains **249** codepoints in U+0400–052F. The 32 modern Slavic extras missing today
  are: `Ѐ Ђ Ѓ Є Ѕ І Ї Ј Љ Њ Ћ Ќ Ѝ Ў Џ ѐ ђ ѓ є ѕ і ї ј љ њ ћ ќ ѝ ў џ Ґ ґ`
  (U+0400, U+0402–040F, U+0450, U+0452–045F, U+0490–0491). They cover Ukrainian
  (`Є І Ї Ґ`), Belarusian (`Ў І`), Serbian (`Ђ Љ Њ Ћ Џ`), Macedonian (`Ѓ Ќ Ѕ Ј`) and the
  remaining Slavic Cyrillic letters. No new font file or license is needed.
- The other 151 Inter Cyrillic codepoints are historic/archaic letters and combining marks
  (U+0460–052F, U+0483–0489). They are available if wanted, but combining marks need shaping
  and are not useful for titles.
- No CJK coverage in Inter: 0 Han U+4E00–9FFF, 0 kana, 0 Hangul, 0 CJK punctuation in the
  local cmap.

## 2. Measured per-glyph costs

Method (**measured**): imported `render_glyph`, `trim`, `q4`, `pack4` from
`app/halo/port/assets/tools/halo_assets.py` and used `NotoSansCJKsc-Regular.otf` (v2.004,
16,437,364 B, SIL OFL 1.1) with Pillow, exact same blank-glyph skip and metrics. Cross-check:
a 9-glyph test generated through `halo_assets.py` gave 2,593 B, identical to the measurement
formula. Each row includes `codes` 4 B + `HaloMask` 20 B + bits + ext; font header 16 B is
included in set totals.

| script / set | px | glyphs | bits/glyph | ext/glyph | avg w×h | total B/glyph |
|---|---:|---:|---:|---:|---|---:|
| Han (GB2312 L1) | 18 | 3,755 | 159.4 | 35.8 | 17.6×17.9 | 219.2 |
| Han (GB2312 L1) | 23 | 3,755 | 257.7 | 45.4 | 22.1×22.7 | 327.1 |
| Han (GB2312 L1) | 28 | 3,755 | 366.0 | 54.9 | 26.3×27.4 | 444.9 |
| Hangul (KS X 1001) | 18 | 2,350 | 138.0 | 35.5 | 15.2×17.7 | 197.5 |
| Hangul (KS X 1001) | 23 | 2,350 | 213.2 | 44.3 | 18.7×22.1 | 281.5 |
| Hangul (KS X 1001) | 28 | 2,350 | 304.6 | 52.5 | 23.0×26.2 | 381.1 |
| Kana (hiragana+katakana) | 18 | 178 | 121.5 | 31.1 | 15.1×15.5 | 176.6 |
| Kana (hiragana+katakana) | 23 | 178 | 190.4 | 38.8 | 19.0×19.4 | 253.2 |
| Kana (hiragana+katakana) | 28 | 178 | 276.6 | 46.9 | 22.9×23.4 | 347.5 |
| CJK punctuation (U+3000–303F) | 18 | 63 | 83.1 | 29.0 | 10.6×14.5 | 136.1 |
| CJK punctuation (U+3000–303F) | 23 | 63 | 130.7 | 36.3 | 13.1×18.2 | 191.0 |
| CJK punctuation (U+3000–303F) | 28 | 63 | 185.8 | 44.3 | 15.7×22.1 | 254.0 |

Notes:

- U+3000 ideographic space renders blank and is skipped by the generator (same blank rule as
  NBSP); 63 of 64 punctuation codepoints bake. If a title contains U+3000, the wrapper should
  map it to an ASCII space advance instead of relying on a mask.
- CJK punctuation is duplicated if each language font carries it; it is only 0.035 MiB across
  all 3 sizes, negligible.
- JP/KR regional faces were not present locally; numbers above come from the pan-CJK SC face
  that still contains all kana/Hangul (20,976 Han, 11,172 Hangul, 184 kana in cmap). The same
  format math applies to official `NotoSansJP`/`NotoSansKR`/`NotoSansSC` faces; expect within
  a few percent, not separately measured here.
- Weight: a Noto Medium/SemiBold face may have slightly heavier strokes but the same box
  dimensions, so byte size stays close; only Regular was measured. If both `23` and `23_sb`
  need CJK masks, that is a second full 23 px copy (see table below).

### 2.1 Extended Cyrillic cost (measured, Inter)

| extension | glyphs added per face | 28 SB | 23 Medium | 23 SemiBold | 18 Medium | total |
|---|---:|---:|---:|---:|---:|---:|
| Slavic 32 (modern extras) | 32 | 8,163 B | 5,884 B | 5,939 B | 4,158 B | **24,144 B = 23.6 KiB** |
| Full Inter Cyrillic 183 extras | 183 | 50,408 B | 36,127 B | 36,476 B | 24,902 B | **147,913 B = 144.4 KiB** |
| 33 Cyrillic capitals in `inter_64` | 33 | — | — | — | — | **39,184 B = 38.3 KiB** |

Average per added Cyrillic glyph (28/23M/23SB/18): 254.6 / 183.4 / 185.1 / 129.4 B. The
64 px rail addition is nearly as large as the whole existing rail font (38 KiB for 39 glyphs)
for questionable gain; keep the rail ASCII `A-Z # ?` and group Cyrillic/CJK beginnings under
`#` (**proposed**). Adding the Slavic 32 to all four Inter faces costs **0.02 MiB** — no
reason to defer it.

## 3. Language subset sizes at 18/23/28 px (embedded, raw)

All totals include `codes[]`, `HaloMask[]`, 16 B font header per generated font, bits and ext.
SC/JP common subsets and Punct are **measured** on exact/sampled sets; full-Unicode rows are
**estimated** from >1,000-glyph samples; arithmetic is exact.

| plan (per language) | glyphs | 18 px | 23 px | 28 px | 3-size total |
|---|---:|---:|---:|---:|---:|
| Kana only (hiragana+katakana) | 178 | 30.7 KiB | 44.0 KiB | 60.4 KiB | 0.13 MiB |
| CJK punctuation only | 63 | 8.4 KiB | 11.8 KiB | 15.6 KiB | 0.03 MiB |
| **SC common 3,500** + punct | 3,500 + 63 | 750.0 + 8.4 KiB | 1,119.7 + 11.8 KiB | 1,523.4 + 15.6 KiB | **3.35 MiB** |
| **SC full GB2312 6,763** + punct | 6,763 + 63 | 1,449.2 + 8.4 KiB | 2,163.5 + 11.8 KiB | 2,943.3 + 15.6 KiB | **6.44 MiB** |
| **JP 2,136 Joyo-style** + kana + punct | 2,136 + 178 + 63 | 457.4 + 30.7 + 8.4 KiB | 684.7 + 44.0 + 11.8 KiB | 930.4 + 60.4 + 15.6 KiB | **2.19 MiB** |
| JP JIS X 0208 Level 1 2,965 + kana + punct | 2,965 + 178 + 63 | 634.9 + 30.7 + 8.4 KiB | 950.0 + 44.0 + 11.8 KiB | 1,291.8 + 60.4 + 15.6 KiB | **2.98 MiB** |
| **KR KS X 1001 2,350** + punct | 2,350 + 63 | 453.2 + 8.4 KiB | 646.1 + 11.8 KiB | 874.7 + 15.6 KiB | **1.96 MiB** |
| **All three common** (SC 3,500 + JP 2,136 + KR 2,350, each + kana/punct as needed) | ~8,350 | 1,716 KiB | 2,530 KiB | 3,436 KiB | **7.50 MiB** |
| All three common, 23/28 px only (skip 18 px) | ~8,350 | — | 2,530 KiB | 3,436 KiB | **5.83 MiB** |
| All three common + separate `23_sb` CJK copies | +~8,350 | — | +2.47 MiB | — | **9.97 MiB** |
| **Full CJK union**: Han 20,976 + Hangul 11,172 + kana + punct | 32,389 | 6.57 MiB | 9.71 MiB | 13.19 MiB | **29.48 MiB** |
| Full Hangul 11,172 alone (extra, for reference) | 11,172 | 2.13 MiB | 3.06 MiB | 4.12 MiB | 9.31 MiB |

Details and assumptions:

- "SC 3,500" and "JP 2,136" are evenly spread samples from the measured GB2312/GB L1 and JIS
  X 0208 L1 lists (3,500 of 3,755 and 2,136 of 2,965), not the official PRC 通用规范汉字表 or
  Japanese Joyo list (those files were not present locally). Per-glyph averages are stable
  across Han subsets (219.2–220.2 B at 18 px, 327.1–330.1 B at 23 px, 444.9–449.4 B at
  28 px), so a real Joyo/3,500 list will land within ~1–2%.
- GB2312 full 6,763 = 3,755 Level 1 + 3,008 Level 2; measured exact from the codec table.
- KS X 1001 2,350 = all EUC-KR Hangul syllables; modern precomposed Hangul needs no jamo
  (U+3131 compatibility jamo / old Hangul are not covered).
- Full Han 20,976 extrapolated from a 1,049-glyph evenly spaced sample plus kana/punct;
  full Hangul 11,172 from an 1,118-glyph evenly spaced sample. Extension A (6,582 in the SC
  font) and Ext B+ are not included and would add more.
- Each language font is a separate `HaloFont`: +16 B header, separate sorted code array.
  There are no aliases needed for fallback fonts.
- Separate weight copies: the UI currently uses `inter_28` (SemiBold), `inter_23_sb`
  (SemiBold headers), `inter_23` (Medium rows) and `inter_18` (Medium). If CJK fallback must
  match both 23 weights, add 1.10 MiB (SC), 0.72 (JP) and 0.64 (KR) at 23 px; mapping both
  23 roles to one CJK weight avoids +2.47 MiB.

## 4. Memory, flash and budget

### 4.1 Device envelope

- RAM: 57 MB free at boot (observed: `ARCHITECTURE.md`, stock boot log `57212k avail`).
- Current app RSS: **1.1 MB** (measured on device in round 2, `docs/design/ARCHITECTURE.md`
  budgets total ~27 MB of 57 MB including audio/cover/index).
- Current assets: 351.1 KiB `.rodata` (measured); current MIPS build artifact
  `app/halo/build/mips/hibyui` is 5,244,980 B (5.0 MiB) **unstripped** (measured on host;
  stripped on-device size not measured here).
- Rootfs: mtd4 UBIFS 64 MiB, stock image uses 374 of max 480 LEBs; headroom **~12.8 MiB**
  (106 free LEBs × 126,976 B according to `docs/design/ARCHITECTURE.md`/`docs/re/k19-nand-ubi.md`;
  UBIFS compression LZO). Current install's exact free LEBs were not measured in this static
  task; treat 12.8 MiB as the upper bound.

```
asset bytes in .rodata (uncompressed, 3 sizes)       MiB     note
current Inter 4 text + rail + 96 icons               0.34   measured (351.1 KiB)
+ 32 Slavic Cyrillic in 4 Inter faces                 0.02   measured (23.6 KiB)
+ SC 3,500 Han + CJK punct (18/23/28)                 3.35   measured sample
+ JP 2,136 kanji + kana + punct (18/23/28)            2.19   measured sample
+ KR 2,350 Hangul + punct (18/23/28)                  1.96   measured exact
= all three common subsets                            7.50   measured-ish sum
full CJK union (Han 20,976 + Hangul 11,172, 3 sz)   29.48   estimated, does not fit
UBIFS stock free headroom (compressed)              12.8    architecture/k19
```

### 4.2 `.rodata` is file-backed, not heap

Baked `HaloFont` arrays are `const` in the binary. On Linux the executable is mapped from
UBIFS; untouched pages are not resident and clean touched pages are reclaimable. Adding
7.50 MiB of font tables adds **0 bytes of heap** (only a few bytes of lookup table/statics).
Worst case, after browsing titles covering most glyphs, clean file-backed pages for all three
common fonts could show up in `VmRSS` as +7.50 MiB (total RSS ~8.6 MiB vs 1.1 MB today), still
well within the 57 MB envelope and 27 MB architecture budget, but it is page-cache pressure
that did not exist before. A single-language SC 3,500 subset is +3.35 MiB worst case; Cyrillic
extension is +24 KiB.

### 4.3 Compressed storage?

Measured `zlib -9` as a proxy (not actual LZO/UBIFS): current Inter bits+ext compress to
**26.0%** of raw (281,976 → 73,364 B); dense SC GB2312 L1 at 23 px bits+ext compress to
**48.2%** (1,137,996 → 548,600 B). LZO typically gives larger output than zlib, so estimate
the CJK common sets at **~50–65% of raw** on UBIFS (3.8–4.9 MiB for the 7.50 MiB plans;
1.7–2.2 MiB for SC 3,500 alone). Full CJK 29.48 MiB would be ~15–19 MiB compressed — above
the 12.8 MiB headroom and leaving no room for the app or updates.

Do **not** add another compression layer in `.rodata`: Halo expects direct pointers to
`codes`, `glyph`, `bits` and `ext`; per-glyph decompression would need a decompressor in RAM
plus a glyph cache and would lose the sharing/demand-paging of plain `.rodata`. UBIFS already
compresses the binary on flash.

### 4.4 Embedded vs SD-loaded vs runtime rasteriser

| option | rootfs `.rodata` cost | RAM cost | pros | cons |
|---|---:|---:|---|---|
| Embedded common subsets (all 3) | 7.50 MiB raw, ~3.8–4.9 MiB compacted est | 0 heap; up to 7.5 MiB clean file pages | SD-free, no rasteriser, exact Halo masks, fast | eats ~30–38% of 12.8 MiB headroom; 3× duplication across sizes |
| Embedded one language (e.g. SC 3,500) | 3.35 MiB raw, ~1.7–2.2 MiB compacted est | 0 heap; 3.35 MiB clean pages max | fits comfortably, SD-free | only that language/level |
| Full CJK embedded | 29.48 MiB raw; >headroom | up to 29.5 MiB pages | full offline | does not fit rootfs |
| SD-loaded Halo-mask files per language | ~0 (small loader) | ≤1 MiB LRU cache if precompiled masks read on demand | rootfs free; full subsets; no FreeType | SD card must be present; file format/loader work; SD read latency unmeasured |
| Runtime FreeType on stock fonts | 0 font bytes; FreeType code est 250–500 KiB uncompressed (unmeasured) | ≤1 MiB glyph cache cap (architecture); stock fonts 8.3 MB + 4.3 MB mapped/read | full Han/Hangul already on device; arbitrary titles; no SD | new rasteriser/cache/fallback work; CPU raster time unmeasured on X1000E; stock `default.otf` is SC glyph forms and Apache-2.0 Noto, `Korean.ttf` NanumGothic; `msyh.ttf` license unclear, do not redistribute |

SD-loaded Halo-format masks would be the cheapest runtime if a loader is written: precompile
with the same generator, store a small header + sorted codes + glyph records + bits/ext on SD
(or `/data/hibyui/fonts`), `pread` on miss into an LRU cache with HaloMask-compatible buffers,
and fall back to the replacement box when no card/file is present. Runtime FreeType is the
more general option already recommended in `docs/design/research/fonts-text.md`, but its
static MIPS size and raster speed are open (no device work in this task).

## 5. Fallback chain and missing-glyph handling (proposed)

```
UTF-8 title
   |
   v
validate UTF-8 (patch 0002) --bad--> U+FFFD
   |
   v
lookup in primary Inter face: inter_28 / inter_23_sb / inter_23 / inter_18
   | hit: Latin, digits, punctuation, 98 Cyrillic cp
   | miss
   v
locale chain (chosen by UI language / script):
   zh -> noto_sc_<px> ; ja -> noto_jp_<px> ; ko -> noto_kr_<px>
   (if all three baked: try preferred first, then others; kana -> JP, Hangul -> KR)
   | hit: CJK glyph mask, baseline-aligned to primary ascent
   | miss all
   v
tofu replacement box (advance 11 / 14 / 17 px at 18 / 23 / 28), counted in width/fit/draw
```

Concrete design points:

1. **One resolver for all text APIs.** Halo draws item text, `halo_roll`, `halo_text_width`
   and `halo_text_fit_width` through the same internal `glyph(f, cp)`. Add one patch
   (proposed `0005-font-fallback.patch`, never edit `app/halo/vendor/` in place; add under
   `app/halo/port/patches/`) that changes `glyph()` to a chain lookup and returns the final
   `HaloMask*` including a synthetic `notdef` mask. Do not duplicate logic only in UI helpers:
   `HaloItem` `HI_TEXT` draws through Halo's internal text path, so width, fit ellipsis and
   drawing would otherwise disagree.
2. **Metrics.** Each fallback `HaloFont` must share the primary line metrics: `line` and
   `ascent` = 35/28 (28 px), 29/23 (23 px), 23/18 (18 px), and each glyph's `oy` must be
   computed from that baseline (`oy = primary_ascent + y0 + ty`), not from Noto's own ascent.
   Then mixed Latin+CJK lines sit on one baseline and `halo_text_mid`/item centring stay
   correct. Proposed generator extension: `+ascent=`/`+line=` or `+match=inter_28` on `font`
   lines (no implementation here). Keep `size` equal to the pixel size so Halo's synthesized
   ellipsis radius matches.
3. **Chain selection.** Store a small port-side table mapping each primary font pointer/size
   class to an ordered array of fallback `const HaloFont*`. `inter_28` → `{noto_*_28}`;
   `inter_23_sb`/`inter_23` → `{noto_*_23}` (or separate weights if baked);
   `inter_18` → `{noto_*_18}`. Locale decides order: `zh` → SC, `ja` → JP, `ko` → KR,
   `ru`/`uk`/`sr`/etc. → none (Inter extended). For mixed titles, try preferred then any
   remaining baked CJK faces (kana/Hangul codepoints only exist in the matching face).
   Fast-path codepoint ranges before binary search (ASCII/Latin/Cyrillic → Inter; U+2E80–9FFF
   → CJK; U+AC00–D7A3 → KR) to avoid wasted searches on every frame.
4. **Missing glyph.** Bake or draw a `notdef` tofu mask per text size (hollow rounded box,
   ~0.55 em square, 1 px stroke) with advance ≈ 0.6 em (11/14/17 px at 18/23/28). Return it
   whenever invalid UTF-8 (U+FFFD) or no chain font has the codepoint. Treat U+3000 as an
   ASCII-space advance; keep normal space semantics. This makes missing characters visible
   (e.g. "Can't play..." titles) instead of silently collapsing the string. Width/fit/mid/draw
   all include the tofu advance so ellipsis math stays consistent.
5. **Generator/asset changes needed (when implemented later):** (a) charset-file or named-set
   token for large codepoint lists instead of putting 3,500 chars on one `halo.conf` line;
   (b) accept `.otf` for `+else` if ever used (regex currently accepts only `.ttf`; separate
   `font` lines do not use `+else`, Pillow reads OTF fine); (c) baseline/ascent/line override
   to match Inter; (d) optional `notdef` mask; (e) copy/ship the OFL license text next to the
   new font and include a build manifest entry. `#509` is unrelated state logic; no new
   state-machine unit tests are proposed.
6. **Known limits.** Halo's 64-glyph line cap and `fit` ellipsis remain; CJK at 28 px yields
   ~12 full-width chars in 328 px, so titles will often ellipsize; fixed width no kerning is
   unchanged; emoji/Devanagari/Arabic/Thai are out of scope (Devanagari needs a shaper, see
   `docs/design/research/fonts-text.md` §3.1). Letter rail stays `A-Z # ? 0-9` (non-Latin
   titles group under `#`); 38.3 KiB for Cyrillic capitals at 64 px is not recommended.

## 6. Recommended phased plan

- **Phase 0 (now, no language selection needed):** Add the 32 Slavic Cyrillic codepoints
  (`U+0400–045F` minus basic + `U+0490–0491`) to `halo.conf` Inter 28/23/23_sb/18 and
  regenerate; +24,144 B (23.6 KiB) fonts. Add patch `0005` with chain resolver + per-size
  `notdef` box, initially with no CJK fallback fonts (so missing CJK shows tofu rather than
  disappearing). Keep UTF-8 validation patch 0002. Verify on host that existing screens are
  pixel-identical for Latin and that `Привет`, `Київ`, `Београд`, `Мкд` render with Inter and
  that a CJK title draws tofu boxes with correct width/fit. Update `docs/halo-port/fonts-assets.md`
  or the asset README when actually implemented (not in this plan task).
- **Phase 1 (choose based on owner library; self-contained CJK):** Pick the language(s)
  actually needed. Recommended embedded minimum: **one** language's common subset at 18/23/28
  — SC 3.35 MiB raw / ~1.7–2.2 MiB UBIFS, JP 2.19 MiB raw, KR 1.96 MiB raw — generated from
  official `NotoSansSC-Regular`, `NotoSansJP-Regular`, `NotoSansKR-Regular` (OFL 1.1, separate
  files for correct regional Han shapes), with Inter-matched ascent/line. If all three are
  wanted, **7.50 MiB raw** (~3.8–4.9 MiB on UBIFS, 30–38% of stock headroom) still fits on
  paper but choose 23/28 only (5.83 MiB) or skip separate `23_sb` CJK copies (+2.47 MiB) to
  preserve update/build headroom. Ship CJK fallback only for sizes users see titles on; start
  with 28/23 and add 18 only if artist/status names need it.
- **Phase 2 (arbitrary/full CJK or zero-rootfs-bloat):** Runtime path instead of `29.48 MiB`
  embedded. Either (a) FreeType + ≤1 MiB LRU Halo-mask cache over stock rootfs
  `/usr/resource/fonts/default.otf` (Noto Sans SC, Apache-2.0, 20,945 Han + kana) and
  `Korean.ttf` (NanumGothic, full 11,172 Hangul) — measure static size and 1 GHz raster time
  on device first; or (b) SD-loaded precompiled Halo-format language files with a ≤1 MiB cache
  (and replace with tofu if no card). Both remove the rootfs headroom risk; both need the same
  fallback resolver from Phase 0. Do **not** bake full CJK or compress masks in `.rodata`.

## 7. Licences and boundaries

- **Inter:** SIL OFL 1.1, already shipped with `LICENSE-Inter.txt`; adding codepoints from the
  same font file creates no new licence obligation; keep the copyright/OFL notice with the
  binary assets.
- **Noto Sans SC/JP/KR / Noto Sans CJK:** SIL OFL 1.1 (local `NotoSansCJKsc-Regular.otf` and
  `NotoSansCJK-Demo.otf` both carry the OFL 1.1 text in `LICENSE`/`LICENSE-NotoSansCJK.txt`).
  If baked glyphs or font files are committed, copy the official
  `OFL.txt` from the Noto CJK/fonts repo into `app/halo/port/assets/fonts/` with the font;
  retain the copyright statement; do not use font files without their OFL text.
- **Stock device fonts:** `default.otf` is Noto Sans S Chinese DemiLight (Apache 2.0 per
  `docs/re/p44-i18n.md`), `Korean.ttf` is NanumGothic Bold (OFL-family; keep attribution if
  ever copied), `Thai.ttf` CS ChatThaiUI (CC BY 4.0), `msyh.ttf` is an unnamed HeitiUI build
  with unclear redistribution terms — never copy stock rootfs fonts into the repo/image; only
  read them at runtime on the device.
- **No GPL/LGPL code** copied (no LVGL, Rockbox, sonix-player); `~/hub/PopkaStudio` was
  read-only and its `.env`/`studio`/secrets were not touched; no writes to `app/halo/port/assets`,
  `emu/`, `re/`, `dumps/` or `.bus/` besides the two owned docs.
- **Assumptions and open items:** numbers measured on host with Pillow/FreeType and the repo's
  generator math, not on the 1 GHz MIPS panel; JP/KR regional Noto faces not locally measured;
  UBIFS LZO compression ratio on these tables estimated from zlib; exact free rootfs LEBs after
  current install and stripped binary size not measured here; no UI locale setting for script
  order exists yet; CJK fallback weight/size matching and raster timing on device remain open.
