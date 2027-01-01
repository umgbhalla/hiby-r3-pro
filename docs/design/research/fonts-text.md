# Fonts and text for the 360x480 Halo UI (ui-fonts-text)

Labels: **[read]** = source read, **[measured]** = run on the Mac host (not the device), **[inferred]** = my reasoning.
Nothing here was run on the X1000E. No speed claim for the device is made.
Halo paths below are the vendored copy, `app/halo/vendor/Halo/src/`. Companion: `docs/halo-port/fonts-assets.md` (current asset format).
Comparison sheet: `docs/design/research/fonts-sheet.png` (360x480).

## 1. Recommendation

1. **Inter** (OFL) for all Latin UI text, weights 600 (title) and 400/500 (body), `opsz` = pixel size (axis starts at 14), with `tnum` frozen into the digit glyphs. **[inferred from the sheet and the table below]**
2. Fallback if you want no baker changes: **Roboto** (OFL). It has tabular digits by default, TrueType hinting (`fpgm`), no missing Latin Extended-A, and is about 7% narrower than Inter at 17 px. **[measured]**
3. **Noto Sans Devanagari** (OFL) plus a shaper for Devanagari. For CJK and Hangul, load the fonts already on the player at run time.
4. Keep 4-bit alpha. Fix blending polarity, kerning and the UTF-8 decoder before changing bit depth.

## 2. Candidates [measured with fontTools + Pillow/raqm]

Fonts from https://github.com/google/fonts/tree/main/ofl (each directory carries `OFL.txt`).

| font | x-height/em | px per char, 17 px | digits tabular by default | `tnum` | Latin-1 + Ext-A set, missing | 4-bit bitmap bytes at 17 / 22 px |
|---|---|---|---|---|---|---|
| Inter | .546 | 8.65 | no | yes | 2 | 24,165 / 37,268 |
| Roboto | .528 | 8.03 | yes | yes | 0 | 20,561 / 34,648 |
| Source Sans 3 | .478 | 7.01 | yes | not needed | 0 | 17,354 / 29,574 |
| Figtree | .500 | 8.08 | no | yes | 20 | 19,943 / 31,316 |
| Google Sans Flex (current) | .510 | 8.02 | no | yes | 23 | 20,172 / 33,211 |
| Arimo | .528 | 8.18 | yes | no | 0 | 21,267 / 34,870 |
| Nunito Sans | .484 | 8.04 | yes | no | 1 | 19,681 / 34,980 |
| Atkinson Hyperlegible Next | .496 | 7.85 | no | yes | 37 | 18,584 / 28,360 |
| Noto Sans | .536 | 8.33 | yes | yes | 0 | 21,773 / 35,872 |

- Bitmap bytes exclude Halo's per-glyph overhead (ext + code + `HaloMask`), which adds about 14 to 19 KB per size.
- Looks, from the sheet: Inter and Roboto hold up best at 14 to 21 px. Source Sans 3 fits the most text but reads small. Figtree is light and airy in grey. Google Sans Flex is wide with loose digits. This is my eye on a Mac, not on the panel.
- Source Sans 3 declares the Reserved Font Name "Source" (its OFL.txt): a subsetted or modified font *file* must be renamed. Baked bitmaps are a grey area I did not resolve.
- iPod nano 7 used an Apple Helvetica-family face (recollection, not verified). Inter is my nearest open substitute. **[inferred]**
- The sheet simulates the recommended pipeline (raqm kerning, 4-bit alpha, RGB565), not today's Halo output (no kerning, integer advances).

## 3. Findings

### 3.1 Devanagari cannot work with a codepoint lookup
`halo_text` maps one codepoint to one mask by binary search and advances by `g->adv` (`halo_draw.cpp:810-819, 871-898`). **[read]** The sheet's bottom strip shows the same string shaped (black) and per-codepoint (red): the i-matra lands on the wrong side and conjuncts do not form. **[measured]**
Options:
- `kb_text_shape.h`, single header, zlib, segmentation + OpenType shaping including Indic, no rasteriser: https://github.com/JimmyLefevre/kb/blob/bb4b226e3343f13e3043f3291193f180d54c5c76/README.md and https://github.com/JimmyLefevre/kb/blob/bb4b226e3343f13e3043f3291193f180d54c5c76/LICENSE. Version 2.34a (https://github.com/JimmyLefevre/kb/blob/bb4b226e3343f13e3043f3291193f180d54c5c76/kb_text_shape.h#L1). The header is 1.95 MB of source; compiled size on MIPS is **unmeasured**.
- HarfBuzz, "Old MIT" (https://github.com/harfbuzz/harfbuzz/blob/main/COPYING). Mature; a C++ build of unmeasured size.
Either returns glyph IDs and offsets, so Halo needs a glyph-run draw path (loop over `halo_mask`, `halo_draw.cpp:773`), not only `halo_text`.

### 3.2 Song titles need run-time rasterising; UI labels can stay baked
- CJK baked at 17 px in Halo's format: about 204 B/glyph over a 525-glyph sample of Noto Sans SC, so about 4.3 MB for 20,976 ideographs **per size and weight**. **[measured sample, extrapolated]**
- The stock rootfs already has `/usr/resource/fonts/default.otf` (Noto Sans S Chinese DemiLight, 20,945 ideographs U+4E00-9FFF, 8.3 MB) and `Korean.ttf` (NanumGothic Bold, full Hangul): `docs/re/p44-i18n.md:124-125`, counts re-checked with fontTools. Open them from the device; ship nothing. Neither has Devanagari or Arabic. **[read + measured]**
- `HaloMask` is a plain struct of pointers (`Halo.h:258-267`), so a run-time LRU cache can produce the same 4-bit masks and `ext` rows and reuse the existing blitters. **[read, inferred]**
- Rasteriser: **FreeType** (choose the FTL licence, https://github.com/freetype/freetype/blob/master/LICENSE.TXT). Reasons: hinting, CFF (needed for `default.otf`), stem darkening.
  - `stb_truetype` states it does no range checking and must not be used on untrusted files: https://github.com/nothings/stb/blob/21866938dc8288aec83f31bb02e655a0d3847cd7/stb_truetype.h#L5-L10. Public domain / MIT.
  - libschrift (ISC) has no hinting: https://github.com/tomolt/libschrift/blob/20820ee2fa2f1cec2b1c60d87f149909e47b2e33/README.md (Features list).
- Prior art on this vendor's players: Tartarus6/sonix-player builds no font in, uses static FreeType with a 256-glyph cache (`sonix-player/lv_conf.h:60-69`, `Makefile:160-168`, local clone in `third_party/community/`). **GPL-3.0: ideas only.** https://github.com/Tartarus6/sonix-player

### 3.3 Kerning is absent today
- Halo adds `adv + spacing` only (`halo_draw.cpp:897`); the baker stores one rounded advance per glyph (`docs/halo-port/fonts-assets.md` section 1.3). **[read]**
- At 17 px, Inter on a 63-character test line: 536.1 px kerned, 549.2 unkerned, 554 with per-glyph rounding. Roboto: 498.2 / 505.6 / 505. **[measured]**
- None of the 11 fonts measured has a legacy `kern` table; kerning is in GPOS. **[measured]** FreeType's `FT_Get_Kerning` reads GPOS pairs only if built with `TT_CONFIG_OPTION_GPOS_KERNING`, which is commented out by default: https://github.com/freetype/freetype/blob/24de5e56389e38eb60a0e6cd31d639d4028129bf/include/freetype/config/ftoption.h#L809-L820, https://github.com/freetype/freetype/blob/24de5e56389e38eb60a0e6cd31d639d4028129bf/include/freetype/freetype.h#L1326-L1331.
- So: for baked fonts, emit a pair table at bake time; for run-time text, take positions from the shaper.
- lv_font_conv (MIT) does the bake-time version: pair values scaled from font units, not from hinted `FT_Get_Kerning`: https://github.com/lvgl/lv_font_conv/blob/24b94aefc751539f5c476b6f22e357500d1ab2c7/lib/collect_font_data.js#L126-L146.

### 3.4 Blending polarity (gamma) and stem darkening
- Halo blends 565 code values linearly (`Halo.h:211-219`, `make_lut` `halo_draw.cpp:612-621`). **[read]**
- FreeType documents that this makes dark-on-light look blotchy and light-on-dark frail, and recommends linear-light blending with about 1.8: https://github.com/freetype/freetype/blob/24de5e56389e38eb60a0e6cd31d639d4028129bf/include/freetype/freetype.h#L3849-L3897.
- Stem darkening is meant to pair with linear blending; without it darkened glyphs look "heavy and fuzzy". It is off by default in the auto-hinter: https://github.com/freetype/freetype/blob/24de5e56389e38eb60a0e6cd31d639d4028129bf/include/freetype/ftdriver.h#L423-L456.
- Host test, Inter 14 px: linear 1.8 made light-on-dark visibly bolder and dark-on-light slightly lighter. Enabling auto-hinter darkening added 9.7% total coverage (152,176 to 166,865). **[measured, FreeType 2.13.2]** My visual comparison of darkening on/off was inconclusive.
- Cheap implementation **[inferred]**: `make_lut` already builds 16 colours per call when `bg >= 0`. Compute those in linear light: no extra per-pixel work. It only applies where callers pass a solid `bg`. For the other path, remap the 4-bit coverage with a 16-entry table chosen by text lighter/darker than background. Coordinate with ui-aa-raster.

### 3.5 Hinting and subpixel positioning
- `FT_LOAD_TARGET_LIGHT` snaps vertically only and keeps spacing: https://github.com/freetype/freetype/blob/24de5e56389e38eb60a0e6cd31d639d4028129bf/include/freetype/freetype.h#L3548-L3575. lv_font_conv defaults to it and notes that strong hinting breaks kerning: https://github.com/lvgl/lv_font_conv/blob/24b94aefc751539f5c476b6f22e357500d1ab2c7/lib/freetype/index.js#L185-L196.
- The current baker uses Pillow, whose render path uses `FT_LOAD_DEFAULT` (https://github.com/python-pillow/Pillow/blob/main/src/_imagingft.c, `font_render`). For baked UI fonts, bake with freetype-py or Pillow-independent code if LIGHT is wanted. **[read, inferred]**
- Do **not** accumulate fractional advances while snapping bitmaps to whole pixels: my test of that gave visibly uneven gaps ("Wher ever"). **[measured, host render]** `halo_mask`/`halo_text` round x (`halo_draw.cpp:780, 887`). True subpixel x needs 3 or 4 phase bitmaps per glyph (that many times the cache). Not worth it at first. **[inferred]**
- Vertical subpixel scrolling already exists (`mask_suby`, `halo_subpixel`). It blends two mask rows, so text is softer while between pixels; snap to integer y when the scroll stops. **[read, inferred]**
- LCD (RGB-stripe) antialiasing: avoid. The panel is mounted rotated 180 degrees, its subpixel order is unverified, and coloured fringes need per-channel linear blending (https://github.com/freetype/freetype/blob/24de5e56389e38eb60a0e6cd31d639d4028129bf/include/freetype/freetype.h#L3900-L3913).

### 3.6 4-bit against 8-bit alpha
- 8-bit bitmaps are about 1.9x the bytes (Inter 17 px: 46,320 against 24,165). **[measured]**
- 16 levels give a worst coverage error of 1/30, about one step of a 5-bit channel at full contrast. **[calculated]** Keep 4-bit. The visible "jagged" problem is more likely scaled text, integer positions or non-text shapes than bit depth. **[inferred]**
- Avoid drawing text with `scale != 1` at rest: it goes through bilinear resampling of a 4-bit mask (`mask_scaled`, `halo_draw.cpp:695-766`), which blurs. Bake or rasterise each resting size. **[read, inferred]**
- `app/test/font.h` uses 8-bit Nunito, ASCII only; it is a test asset, not the Halo path. **[read]**

### 3.7 Tabular digits
`HaloRoll` already has fixed digit cells (`halo_roll.cpp:25-34, 55`); plain `halo_text` does not. Inter's default "1" is 9.8 px against 15.1 for "0" at 24 px; Google Sans Flex 8.8 against 15.5. Times drawn with `halo_text` will shift. **[read + measured]** Fix in the baker: map digit codepoints to the `tnum` glyphs.

### 3.8 Untrusted tag text
`utf8_next` reads continuation bytes without checking them or the terminator (`halo_draw.cpp:795-808`), so a truncated sequence in a tag reads past the string. **[read]** Validate and replace bad sequences before Halo sees them. Also, `fit_glyphs` is capped at 64 glyphs (`halo_draw.cpp:875-878`) and missing glyphs are skipped silently (`halo_draw.cpp:829-835`): draw a replacement box so gaps are visible.

## 4. Adopt
1. Inter, tnum frozen, baked kerning pairs, Latin-1 + Latin Extended-A + punctuation at 3 or 4 fixed sizes.
2. Polarity-aware coverage (linear-light `make_lut`).
3. FreeType (FTL) + a shaper + LRU cache of Halo-format masks for tag strings only. Rasterise when the track or list row changes, never inside `draw()`, which runs per damaged span.
4. Device fonts for CJK/Hangul; bundled Noto Sans Devanagari (642 KB variable file; subset or instance it).

## 5. Avoid
- Baking CJK. Subpixel LCD AA. 8-bit atlases as a first fix. stb_truetype on files you did not ship. Scaled text at rest.
- Redistributing the stock `msyh.ttf` or other rootfs fonts (`docs/re/p44-i18n.md:127`); only read them on the device.
- Copying code from sonix-player (GPL-3.0).

## 6. Open questions
1. FreeType raster time per glyph on the 1 GHz XBurst, especially CFF ideographs. Measure before choosing cache size. I have no number.
2. Static binary size of FreeType + kb_text_shape or HarfBuzz with zig cc for mipsel, and unaligned-access safety there.
3. Is linear-light text better on this panel? Needs a photo of both on the device; panel gamma is unmeasured.
4. Does `default.otf` give Japanese text acceptable shapes? It is the Simplified Chinese variant, with 189 kana.
5. `halo_item` damage hashing is string-based; how a shaped glyph run reports changes needs design.
6. Is Arabic/Hebrew/Thai needed? That adds bidi and more fallback fonts.

## Reproduction
Scripts and downloaded fonts (session scratch, may be cleaned): `/private/tmp/claude-501/s/856056528683/scratchpad/claude/uiwf/ui-fonts-text/scripts/{measure,sheet,hint,dark}.py`.
