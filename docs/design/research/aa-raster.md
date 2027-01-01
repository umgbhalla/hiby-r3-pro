# Anti-aliasing on a CPU: what Halo should do (agent ui-aa-raster)

Labels: **measured** = computed or compiled on the development Mac, not on the device. **read** = seen in source. **inferred** = my reasoning, unverified on hardware.
No device access. Halo paths are the vendored copy (app/halo/vendor/Halo/src/halo_draw.cpp). External code was read only.

## Summary
Halo already uses analytic (distance) coverage for its shapes. That is more accurate than 4x MSAA. Do not add MSAA or supersampling.
The jaggedness and font complaints are more likely (inferred; I have not seen the screen) from blending in code space, a dithered-interior/undithered-edge mismatch, integer glyph snapping, and on-device test code that is not Halo (`app/test/rdbg.c` is being fixed by another agent).

## Findings

### 1. Analytic coverage beats MSAA at lower cost (measured)
Alpha error against 32x32 supersampled area, circle edge pixels only, 4 sub-pixel centres, units of 1/255:

| method | rms (r = 3..80 px) | max |
|---|---|---|
| distance, exact sqrt | 4.6-5.0 | 12-13 |
| distance, (r2-d2)/2r, no sqrt (Halo) | 4.6-5.2 | 12-13 |
| 16x supersample (4x4) | 6.9-7.7 | 20-28 |
| 4x MSAA, rotated grid | 23-24 | 59-79 |
| 4x grid | 21-23 | 55-64 |
| no AA | 63-69 | 128-130 |

Read: tiny-skia gets AA by 4x supersampling in y and x (`SUPERSAMPLE_SHIFT = 2`, [path_aa.rs:21](https://github.com/linebender/tiny-skia/blob/3f723f61b2553fef01a515086a013369c5e2661b/src/scan/path_aa.rs#L21), BSD-3-Clause). LVGL builds its corner table at 4x ([lv_draw_sw_mask.c:1073](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/draw/sw/lv_draw_sw_mask.c#L1073), MIT). nanovg uses a rounded-rect distance function ([nanovg_gl.h:609](https://github.com/memononen/nanovg/blob/ce3bf745eb2d2dbc14a50bf2446783f691ac4353/src/nanovg_gl.h#L609), Zlib).
Halo: `rrect_cov` app/halo/vendor/Halo/src/halo_draw.cpp:163, circle app/halo/vendor/Halo/src/halo_draw.cpp:156.
Inferred: 4x MSAA would also need 4 samples per pixel (360 x 16 x 4 x 2 B = 46 KB per band, larger than the 16 KB D-cache in docs/research/display.md) plus a resolve.

### 2. Outlines: signed-area accumulation, and only at build time
Read: stb_truetype ([:3485](https://github.com/nothings/stb/blob/21866938dc8288aec83f31bb02e655a0d3847cd7/stb_truetype.h#L3485), MIT or public domain), font-rs ([raster.rs:44](https://github.com/raphlinus/font-rs/blob/297f749066f874a8e4b63e3824d9b4a79a6f7b69/src/raster.rs#L44), Apache-2.0) and libschrift ([schrift.c:1525](https://github.com/tomolt/libschrift/blob/20820ee2fa2f1cec2b1c60d87f149909e47b2e33/schrift.c#L1525), ISC) deposit per-edge area/cover deltas, then take a running sum, fabs, clamp. FreeType does the same with sparse integer cells at 1/256 px ([ftgrays.c:1751](https://github.com/freetype/freetype/blob/5474b5aa3fdf5e7d746bac2e957b82f533e4e627/src/smooth/ftgrays.c#L1751), FTL or GPLv2; take the FTL). AGG is the same cell model plus a coverage LUT ([agg_rasterizer_scanline_aa.h:143](https://github.com/ghaerr/agg-2.6/blob/c4f36b4432142f22c0bf82c6fbdb41567a236be2/agg-src/include/agg_rasterizer_scanline_aa.h#L143); the 2.x header is permissive, check `agg-src/copying`). ThorVG's rasterizer is derived from FreeType ([tvgSwRle.cpp:24](https://github.com/thorvg/thorvg/blob/c6756b9f348ba42cab8b9b9caa1993044747a3d7/src/renderer/cpu_engine/tvgSwRle.cpp#L24), MIT project, FreeType notice in that file). Blend2D is an analytic cell rasterizer with bit vectors ([analytic_rasterizer_p.h:21](https://github.com/blend2d/blend2d/blob/8f38fea608e7514f0007103f98a0e3ca76e95a43/blend2d/raster/analytic_rasterizer_p.h#L21), Zlib).
Adopt: nothing at runtime. Halo draws masks and images baked on the host (docs/halo-port/fonts-assets.md). If runtime vector icons are ever needed, the font-rs form is the smallest (one float per pixel of the icon box).

### 3. Blending ignores gamma; a coverage LUT fixes most of it for free
Read: Halo lerps 565 code values (`halo_blend`, Halo.h). FreeType says to blend in linear light and that an inverse gamma near 1.8 worked well in Adobe's tests ([freetype.h:3894](https://github.com/freetype/freetype/blob/5474b5aa3fdf5e7d746bac2e957b82f533e4e627/include/freetype/freetype.h#L3894)), with stem darkening as the companion at small sizes ([ftdriver.h:431](https://github.com/freetype/freetype/blob/5474b5aa3fdf5e7d746bac2e957b82f533e4e627/include/freetype/ftdriver.h#L431)). AGG remaps coverage through a table ([:143](https://github.com/ghaerr/agg-2.6/blob/c4f36b4432142f22c0bf82c6fbdb41567a236be2/agg-src/include/agg_rasterizer_scanline_aa.h#L143)). tiny-skia offers a blend colour space and defaults to Linear, meaning no conversion (painter.rs:51-56).
Measured: half coverage of white on black should be code 188, not 128.
Adopt: a 16-entry table for the 4-bit mask value, picked by polarity, used by `pix`, `make_lut` and `halo_paint` together. Values below are for gamma 1.8, alpha 0..256, computed by me; they are exact only for black/white and approximate for mid colours.
```c
static const uint16_t A4_light_on_dark[16] = {0,57,84,105,123,139,154,168,181,193,204,215,226,236,246,256}; /* a^(1/1.8) */
static const uint16_t A4_dark_on_light[16] = {0,10,20,30,41,52,63,75,88,102,117,133,151,172,199,256};       /* 1-(1-a)^(1/1.8) */
```
Generate for other gamma g: light = round(256*(v/15)^(1/g)), dark = round(256*(1-(1-v/15)^(1/g))). Let the owner compare g = 1.0, 1.4, 1.8; full linear can look too heavy or too thin (the FreeType note).

### 4. Edges and interiors disagree on dithered colours (read; visibility inferred)
`paint()` stores the nearest level in `P.c` (app/halo/vendor/Halo/src/halo_draw.cpp:53). `fill()` dithers the interior (`dith_span`, :67) but `put()` (:61) writes `P.c` or blends toward `r5/g6/b5`, including for fully covered pixels near rrect corners (:198 sets the fill run inset).
Example by hand: 0x1C1C1E is gray-path level 3.5; the interior alternates 3 and 4, edge pixels are always 4. That is a thin lighter rim on dark surfaces.
Fix: use the same Bayer colour for edge pixels (formula F4). Colours that are multiples of 8 (R, B) and 4 (G) are not affected.

### 5. Cost: coverage math is small next to presenting (measured counts + MEASURED-DISPLAY.md)
Static instruction counts, `zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2`, whole function including return. These are not cycles.

| routine | instructions |
|---|---|
| integer circle coverage (F1) | 23 |
| float (r2-d2)/2r coverage | 25 |
| float sqrt coverage | 25 (sqrt latency not measured) |
| spread-565 blend (F3) | 27 |
| Halo `halo_blend` | 34 |

A presented pixel costs about 0.50 us of uncached fb write (86 ms / 172800 px), about 500 CPU cycles at 1 GHz (derived). So (inferred) AA quality is nearly free; damage area decides frame rate. Integer coverage saves almost nothing over float here, since the X1000E has an FPU: do not rewrite Halo to integer for speed alone.

### 6. Integer glyph positions and the subpixel toggle (read; effect inferred)
`halo_text` rounds x to whole pixels (app/halo/vendor/Halo/src/halo_draw.cpp:887). y is rounded too unless `halo_subpixel`, which blends two mask rows (:779, mask_suby). halo_nav.cpp and halo_roll.cpp set it during motion, so text is soft while moving and snaps sharp on settle, and may step against shapes that move by fractions. This can read as shimmer. Check on device before changing; ui-fonts-text covers font rendering.

### 7. RGB565 banding and dithering
Read: panel link is RGB565 while fb is XRGB8888 (docs/research/display.md:33); the LCDC converts. So extra precision in the fb buys nothing unless the converter dithers (unknown).
Keep Halo's screen-anchored 4x4 Bayer: stateless, identical across bands and partial redraws. Extend it to gradients and large alpha fades (F5). Bake image/album-art dithering on the host or at load time.
Avoid random alpha dither as in TFT_eSPI's `alphaBlend(..., dither)` ([TFT_eSPI.cpp:5003](https://github.com/Bodmer/TFT_eSPI/blob/16e37595040eac69cd628e4bffb56fc30cad6299/TFT_eSPI.cpp#L5003), FreeBSD for original code): with damage redraw, the same pixel would change between frames (inferred: visible flicker). TFT_eSPI's integer `sqrt_fraction` ([:4034](https://github.com/Bodmer/TFT_eSPI/blob/16e37595040eac69cd628e4bffb56fc30cad6299/TFT_eSPI.cpp#L4034)) is useful only without an FPU.

### 8. Thin rings: min() overestimates (read)
`halo_ring` takes min(inner, outer) coverage (app/halo/vendor/Halo/src/halo_draw.cpp:363). For width under 1 px the right value is inner + outer - 1: a 0.5 px ring centred on a pixel gives 0.75 instead of 0.5. Same shape of error in `halo_arc` for half-width under 0.5. Low impact: UI rings are thicker.

## Exact integer formulas
Coordinates Q4 (1/16 px). Coverage 0..256. Pixel centre: dx = 16*x + 8 - cx.

F1. Circle and rounded corner. Precompute once: k = (8<<16) / r (r in Q4).
```c
diff = r*r - (dx*dx + dy*dy);                 /* Q8 */
cov  = clamp(128 + ((diff * k) >> 16), 0, 256);
```
Measured against float distance coverage, r 3..240 px, within 1 px of the edge: rms 0.67/255, max 11/255 (the max is the small-radius approximation). Valid only near the edge (use it on edge runs); far outside, diff*k overflows 32 bits.

F2. Rounded rect (half size hw, hh, radius r, all Q4).
```c
qx = abs(px - cx) - (hw - r);  qy = abs(py - cy) - (hh - r);
if (qx > 0 && qy > 0) cov = F1(qx, qy, r);
else                  cov = clamp(128 - ((max(qx, qy) - r) << 4), 0, 256);
```
Line or capsule (half width hw Q4; e = B-A, w = P-A in Q4; ilen = (1<<20)/length_q4, once):
```c
d_q8 = (int32_t)(((int64_t)(ex*wy - ey*wx) * ilen) >> 16);   /* perpendicular distance */
cov  = clamp(128 + (hw << 4) - abs(d_q8), 0, 256);           /* 0 < dot(e,w) < dot(e,e); else use the end cap */
```
Ring: cov = max(0, cov_outer + cov_not_inner - 256). (F2 tail and capsule are derived, not separately tested.)

F3. RGB565 source-over, 33 alpha steps, rounded. Measured: every channel within 0.5 LSB of exact over 2M random cases.
```c
a32 = (cov * A + 1024) >> 11;                 /* cov, A 0..256 -> 0..32 */
S = (src | (uint32_t)src << 16) & 0x07E0F81F;
D = (dst | (uint32_t)dst << 16) & 0x07E0F81F;
D = ((D*(32 - a32) + S*a32 + 0x02008010) >> 5) & 0x07E0F81F;
dst = (uint16_t)(D | D >> 16);
```
F4. Rim fix: src = col[x & 3] (the four colours `dith_span` already builds for row y); write src directly when a32 == 32. For translucent paint, replace the 0x02008010 rounding term with Halo's threshold (BAYER[y&3][x&3]*2+1)*0x00200801 (derived, not tested).

F5. Gradient dither, channel levels in Q4 as Halo's lv5/lv6 (v<<1, v<<2, clipped):
```c
t = BAYER[y & 3][x & 3];
px = min((R16+t)>>4, 31) << 11 | min((G16+t)>>4, 63) << 5 | min((B16+t)>>4, 31);
```
For near-gray colours keep Halo's rule (one level, G = 2*R).

## Adopt
1. Keep distance coverage. 2. Gamma LUT for masks (then optionally for shape coverage, 257 entries). 3. Dithered edge colour. 4. Bake icons supersampled on the host. 5. Dither gradients.

## Avoid
MSAA/SSAA buffers; a runtime path rasterizer; random dithering; linear-light per-channel decode/encode in the inner loop (6 more loads and 3 multiplies per pixel, inferred) before trying the LUT; LVGL as a base (studied only); copying FreeType under GPL.

## Open questions
- Does the LCDC 888 to 565 converter truncate, round or dither?
- Which binary did the owner see as jagged: Halo, `app/player` (LVGL) or `app/test/rdbg`?
- Panel gamma and viewing result of g = 1.0 / 1.4 / 1.8 on the device.
- Cycle cost of sqrt.s and of the routines above on XBurst (needs device timing).
- Flicker itself is mostly a present-path matter (see ui-halo-audit and ui-damage-present), not an AA one.
