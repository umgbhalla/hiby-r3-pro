# Halo draw primitives, pixel format and 32bpp-fb conversion

Static analysis of `~/hub/PopkaStudio/lib/Halo/src/halo_draw.cpp` (1500 lines), plus its
declarations/contract in `Halo.h`, resource builders in `tools/halo_assets.py`, and the
reference host/board frame outputs (`studio/engine/halo_web.cpp`, `ports/s3_lcd4b/`,
`ports/p4_lcd7/`). No code was built or run, and `~/hub/PopkaStudio` was only read.

Paths below are relative to `~/hub/PopkaStudio/lib/Halo/src/` unless prefixed otherwise.
Line numbers are from the files as read on 2027-01-01.

## TL;DR

* **Pixel format is RGB565 packed in `uint16_t`, with a per-board memory byte-order macro
  `HALO_PX(c)`.** The core stores/loads pixels only through `uint16_t` pointers (`HaloBand.buf`,
  `HaloImage.px`, `halo_span`, `halo_blend`), so Halo **cannot render directly into the HiBy
  32bpp XRGB8888 framebuffer** by redefining `HALO_PX`.
* **Recommended HiBy port:** render each damaged band/span into a cached **RGB565 `uint16_t`
  scratch band** (`HALO_PX(c) = (uint16_t)c`, assets built with `HALO_PX_LE=1` / board passport
  `"px": "le"`), then expand **565 → XRGB8888** and write the damaged span, **rotated 180°**,
  into the `/dev/fb0` buffer obtained with `GET_EMPTY_BUF`. This matches how every existing board
  works (they all draw into a `uint16_t` band/tile before sending to the panel).
* **Color/alpha model is 100% 565.** Colors are `0xRRGGBB` in the API, quantized to 565 levels;
  opaque fills can use a fixed 4×4 Bayer dither for colors that do not fall on 565 levels;
  semi-transparent fills use a 32-step alpha with Bayer thresholding and a 32-bit lane trick;
  edges/masks/images use per-pixel source-over `halo_blend` (0..256 alpha) or 4-bit coverage
  (0..15). There is no 8888 blending, no gamma correction, and **no dedicated gradient
  primitive** (gradients are made by the caller with per-row `HaloPaint` + `halo_mask_rows`).
* **Performance warning:** the measured HiBy fb writes are uncached (~8 MB/s; full 691200 B
  copy ≈ 86 ms). Damage-targeted spans are cheap (a 40x40 span is ~0.8 ms of writes); full
  frames are not. Halo's damage model matches this, provided the fb buffer retains its previous
  pixels between frames (see §7.5).

---

## 1. Pixel and color format

### 1.1 RGB565 `uint16_t` and `HALO_PX`

Evidence:

* `Halo.h:201-205`:
  ```cpp
  // ---------- Цвет: RGB565 в порядке дисплея (старший байт первым) ----------
  static inline uint16_t halo_565(uint32_t rgb) {
    const uint16_t c = ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F);
    return HALO_PX(c);
  }
  ```
* `Halo.h:187-196`: `HaloBand { uint16_t *buf; int y, rows, x0, x1, bx, w; }` and
  `halo_row(y) = hb.buf + (y - hb.y) * hb.w - hb.bx`.
* `Halo.h:262-302`: `HaloImage.px` is `const uint16_t *`; `HaloPixels` uses `uint16_t` palette
  indices/spark metadata, but its colors are `uint32_t` `0xRRGGBB`.
* `ports/s3_lcd4b/board.h:7` and `ports/p4_lcd7/board.h:22`:
  `#define HALO_PX(c) ((uint16_t)(c))` ("the LCD peripheral reads the frame buffer as it is").
* `ports/s3_amoled175/board.h:6` and `ports/s3_wt32sc01p/board.h:15`:
  `#define HALO_PX(c) __builtin_bswap16(c)` ("the panel takes the high byte first").
* `studio/engine/halo_web.cpp:116-118` stores a `uint16_t panel[HALO_W*HALO_H]` and a
  `uint16_t band_buf[HALO_ROWS*HALO_W]`.
* `tools/halo_assets.py:315-346`: `pack565` builds numeric RGB565 (`r<<11 | g<<5 | b`);
  `swap565` swaps bytes for high-byte-first display order; `do_image` runs with default
  big-endian asset order unless `HALO_PX_LE=1` is set (line 342). `studio/studio.py:1975`
  sets `HALO_PX_LE=1` when the board passport has `"px": "le"` (lcd4b/p4lcd7 board.json).
* Higher-level `HALO_W`/`HALO_H` and `HALO_PX` come from the board header selected by
  `halo_board.h:8-20`; `HALO_ROWS=16`, `HALO_BANDS=(HALO_H+15)/16` in `halo_board.h:24-25`.

**Confidence: high** (declared contract + used consistently in every read/write path).
For the HiBy port, use `HALO_PX(c) = (uint16_t)c` and build image assets with
`HALO_PX_LE=1` (board passport `"px": "le"`), because the MIPSEL host is little-endian like
the lcd4b/p4 boards and we will render into native little-endian RGB565 scratch.

### 1.2 Canonical RGB565 bit layout and byte order

Canonical numeric value used by all arithmetic: bits 15..11 = R (5 bits), bits 10..5 = G
(6 bits), bits 4..0 = B (5 bits). `HALO_PX(c)` wraps only the memory representation.
Derived facts:

* `halo_blend` (`Halo.h:211-218`) loads `HALO_PX(*p)`, splits via `v>>11`, `(v>>5)&63`,
  `v&31`, blends, repacks, then applies `HALO_PX` again.
* `dith_span` (`halo_draw.cpp:67-90`) builds `col[]` through `HALO_PX` and writes pairs via
  a 32-bit store (`col[x] | col[x+1] << 16`) after aligning `row+x` to a 4-byte boundary
  (`if ((uintptr_t)(row + x) & 2) row[x] = ...` at line 81). This relies on little-endian
  16-bit halfword order inside the 32-bit store; HiBy is `mipsel` (little-endian), so this is
  compatible. `halo_span` (`Halo.h:223-233`) makes the same assumption.
* `img_put` (`halo_draw.cpp:1013-1024`) and `spread565`/`pack565` (`996-1002`) wrap both
  destination and source pixels with `HALO_PX`, so `HaloImage.px` is stored in the same
  `HALO_PX` display order as the framebuffer. This is why asset endianness (`HALO_PX_LE`)
  must match the board's `HALO_PX`.

**Confidence: high** for layout, endianness assumption, and asset coupling.

### 1.3 The `Paint` and `HaloPaint` color objects

`halo_draw.cpp:31-60` defines an internal per-call `Paint`:

* `r16/g16/b16` = 565 channel values × 16 in a fixed-point `0..15` fractional space
  (`lv5(v)=min(v<<1,31*16)`, `lv6(v)=min(v<<2,63*16)`, lines 24-29). This means RGB565 levels
  are kept exact if the 8-bit channel is a multiple of 8 (R/B) or 4 (G); otherwise low bits
  are retained for dithering.
* `r5/g6/b5` = rounded 565 channel values; `c = HALO_PX(r5<<11 | g6<<5 | b5)`.
* Near-neutral optimization: if `max(r,g,b)-min(r,g,b) <= 12` and not pure black,
  R/G/B are dithered as one luminance value (`(r+2g+b)>>2`, `g16=2*r16`) to avoid color tint
  from independent per-channel rounding (`halo_draw.cpp:44-52`).
* `A = (int)(clamp01(alpha)*256 + 0.5f)` → 0..256 (`line 55`). `a5 = (A+4)>>3` → 0..32
  (`line 57`). `fa` is the 565 color × `a5` in the 32-bit lane packing `0x07E0F81F`
  (B bits 0..4, R bits 11..15, G bits 21..26), used by the semi-transparent fill loop
  (`line 58`).
* `dith = ((r16|g16|b16) & 15) != 0` (`line 56`): true when the color is not exactly on a
  565 level, i.e. an opaque fill must dither to preserve hue/brightness.
* `lut` is set by `halo_mask`/`halo_text` when `bg >= 0` (`lines 612-621, 773-777, 883-885`)
  to precompute all 16 mask-edge colors over a solid background.

`HaloPaint` (`Halo.h:318-322`, filled by `halo_paint` at `halo_draw.cpp:547-555`) is the
public per-screen-row color object used by `halo_mask_rows`: stores `c`, `r5/g6/b5/A`, and
`blk[16]` (color blended over black for each 4-bit mask value, used to avoid blending when
`*p == 0`). `HaloPaint` is also how callers build **vertical gradients**: one `HaloPaint`
per screen row (`firmware/PopkaWatch/sclock.h:1423-1471`, `wxwidgets.h:600-603`), not a
drawing primitive inside `halo_draw.cpp`.

### 1.4 Opaque fill dithering (4×4 Bayer)

`halo_draw.cpp:21`: fixed Bayer matrix
`{{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}}`. `dith_span` (`67-90`) repeats a 4-pixel
color pattern across the row using `y & 3` and `x & 3`, where `y` is the absolute screen
row and `x0..x1` are screen columns; `row` is already shifted by `-hb.bx` in `halo_row()`,
so `row[x]` addresses screen column `x` and `col[x & 3]` is keyed on the absolute screen
column. Therefore the dither pattern is **independent of band/span splitting** — important
because Halo redraws only damaged spans.
`col[i] = HALO_PX(min(31,(r16+t[i])>>4)<<11 | min(63,(g16+t[i])>>4)<<5 | min(31,(b16+t[i])>>4))`,
with the near-neutral special case `v=min(31,(r16+t)>>4); col=HALO_PX(v<<11 | (2*v)<<5 | v)`
(`73-78`).

`fill()` (`95-125`) is the central span filler:
* `P.A >= 256`: if `P.dith` → `dith_span`, else solid `halo_span(..., P.c)`.
* Optional `#ifdef HALO_FAST_VEIL` (`101-104`): calls the port's `halo_fast_veil(row+x0, n,
  P.c, P.A)` and returns. This **bypasses the Bayer alpha dither path** below; existing
  implementations are `ports/p4_lcd7/halo_p4_simd.cpp:21-65` and
  `studio/engine/halo_web.cpp:58-67`. If HiBy does not define `HALO_FAST_VEIL`, the generic
  path is used and remains pixel-identical to boards without the macro.
* `P.A < 256` generic path (`105-125`): `na = 32 - P.a5`; per-x `fb[i] = P.fa + (t[i]*2+1)
  * 0x00200801` (threshold 1..31 in each 5/6/5 lane); for each pixel
  `d = HALO_PX(row[x]); d = (d | d<<16) & 0x07E0F81F; d = ((d*na + fb[x&3]) >> 5) &
  0x07E0F81F; row[x] = HALO_PX((uint16_t)(d | d>>16));`. This is a 32-step (5-bit alpha)
  ordered-dithered source-over blend of color and destination in 565. Special case `!P.fa`
  (black or A=0, `109-118`) skips `row[x] == 0` (black stays black) and otherwise applies the
  same multiply.
* Note the `HALO_FAST_VEIL` formula (e.g. web lines 58-67) computes per channel
  `dst*(256-A)/256 + color*A/256` flat without the 4×4 dither, and is rounded down per
  channel. It is not bit-identical to the generic dither path.

**Confidence: high** (code is direct integer arithmetic); caveat that `fast-math` and
`-O3` may reorder float edge coverage slightly, but integer output paths are deterministic.

---

## 2. Alpha and blending model (summary)

* API colors are `uint32_t 0xRRGGBB`; API `alpha` is `float` 0..1, clamped in `paint()`
  (`Halo.h:755-758`, `halo_draw.cpp:55`) to `A` 0..256. `halo_rect` has **no alpha**
  (`Halo.h:237`, `halo_draw.cpp:127-131`) and is always opaque.
* Full-alpha geometry:
  * interior spans of shapes go through `fill()` → solid `halo_span` or Bayer-dithered
    `dith_span` for non-565-exact colors.
* Anti-aliased shape edges: per-pixel float coverage `cov` clamped 0..1, multiplied by `P.A`
  as integer 0..256 and sent to `put()` (`halo_draw.cpp:61-64`):
  `a >= 256` writes `P.c`; otherwise `halo_blend(p, P.r5, P.g6, P.b5, a)`.
* `halo_blend` (`Halo.h:211-218`): source-over per channel on 565,
  `R += ((r5-R)*a + 128) >> 8` (same for G/B), with `a` 0..256. No dithering here; this is
  the 8-bit-alpha per-pixel path used by edges, masks, text, images and polygonal edges.
* 4-bit coverage resources (`HaloMask` glyphs/icons, `HaloImage` alpha, `HaloPixels`
  palette-cell colors):
  * Mask `pix()` (`halo_draw.cpp:531-534`): `a = v==15 ? P.A : (v*17*P.A)>>8`; if `P.lut`
    (solid bg given) uses precomputed `lut[v]`, else `put()`/`halo_blend`. So coverage 0..15
    scales alpha by `v*17/256` (15→15/15=1 exact).
  * Mask-over-black `HaloPaint` path (`537-545`): if destination `*p == 0`, writes
    `P.blk[v]` directly; otherwise same `a` formula + `halo_blend`.
  * Images (`1013-1024`): `k = (a*17*A)>>8` (background removal amount 0..256); channels
    `R = ((dstR)*(256-k) + srcR*A) >> 8` etc, where `src` is **premultiplied by its own
    alpha** at asset build (`tools/halo_assets.py:334-345`) and `a` is the 4-bit image
    alpha. Fully-opaque fast path `a==15 && A>=256` copies `src` directly. Scaled images
    use a 32-bit lane variant `img_put5` (`1004-1011`) with 5-bit bilinear weights.
  * Pixel art (`halo_pixels`, `1399-1500`): palette colors `0xRRGGBB`, cell values 0..15
    (0 = nothing, bit 0 of `hide` is forced on at line 1428); with `alpha < 1` it either
    blends with `halo_blend` per pixel (`blend = A<255 && !on_black`) or with `on_black`
    dims the palette color (`halo_dim`, `Halo.h:207-209`) and draws opaque (no blend).
* `P.A == 0`: shapes/edges mostly no-op through `put` / `fill`; note `halo_circle`,
  `halo_rrect`, etc. do not always early-return on `alpha <= 0` (only some, e.g.
  `halo_mask`/`halo_text`/`halo_image` check `alpha <= 0`), so `fill()` must behave; with
  `A=0`, `P.fa=0` and the black special case keeps pixels unchanged (verified algebraically:
  `d*32 + (t*2+1)` shifted `>>5` returns the same lanes for each 5/6/5 field).
* No alpha in the panel/fb target: Halo output is always opaque RGB565 pixels (XRGB8888
  written by the port will have an opaque/unused top byte).

**Confidence: high** on formulas and conditions; see open question about whether any sketch
depends on the exact `HALO_FAST_VEIL` vs generic-dither pixel difference.

---

## 3. Full primitive inventory (`halo_draw.cpp`)

Public declarations are in `Halo.h:235-353`. All draw functions clip against the current
band `hb` (via `halo_row` / `halo_hits` / direct `hb.x0..x1`, `hb.y..hb.y+hb.rows-1`).

| # | Function / API (Halo.h line) | `halo_draw.cpp` lines | What it draws / alpha / notes |
|---|---|---|---|
| 1 | `halo_rect(x0,y0,x1,y1,rgb)` (`237`) | `127-131` | Inclusive integer rect; clips to `hb`; opaque only (`halo_565`, `halo_span` per row); no anti-alias, no dither. |
| 2 | `halo_circle(cx,cy,r,rgb,alpha)` (`239`) | `134-160` | Filled circle; float center/radius; AA edge coverage by quadratic approximation; interior `fill()`; ends clamped to band. |
| 3 | `halo_rrect(x0,y0,x1,y1,r,rgb,alpha)` (`238`) | `163-214` (cov helper `163-173`) | Filled rounded rect with fractional edges; radius clamped to half sizes; AA corners/edges; interior `fill()`. |
| 4 | `halo_edge(cx,cy,R,top,hw,rc,pad,f,rgb,alpha)` (`249-250`) | `224-274` | "EdgeButton"/edge sheet: intersection of top-rounded plate and ellipse (screen edge), SDF-ish edge, binary-search solid middle + `fill()`, per-pixel AA edges. Not in `HALO_HOT`. |
| 5 | `halo_ring(cx,cy,r,w,frac,rgb,track,alpha)` (`242`) | `280-285` (helper), `287-374` | Filled ring (annulus) with arc fraction from 12 o'clock clockwise; optional track color (`track==0` none); round caps drawn with `halo_circle` (`370-373`); per-row segment fill + AA ring edges; sin/cos cached per core (`296-309`). `frac` clamped 0..1. |
| 6 | `halo_arc(cx,cy,r,hw,a0,a1,rgb,alpha)` (`245`) | `378-390` (sin/cos cache), `395-447` | Round-capped arc from angle a0 to a1 (radians from 12 o'clock clockwise, a1>a0); ring-band per-row scan; per-pixel coverage by distance to centerline or end caps; per-pixel `put` (no `fill`). |
| 7 | `halo_fade_circle(cx,cy,r,k)` (`256`) | `453-458` (`fade_px`), `460-492` | Darkens existing pixels inside circle by factor `k` (0..1; `k>=32/32` no-op); 32-step multiply with Bayer bias on 565 lanes, AA edge blends the fade amount; skips black pixels. |
| 8 | `halo_clip_circle(cx,cy,r)` (`252`) | `495-522` | Fills everything **outside** circle with black (`0`) via `halo_span`; AA edge blends existing pixel toward black via `halo_blend(...,0,0,0, (1-cov)*256)`; does not touch interior. |
| 9 | `halo_mask(m,x,y,rgb,alpha,scale,bg)` (`315`) | `525-792` (helpers), `773-781` | Draws a 4-bit coverage mask (glyph or icon) in one color; scale==1 uses `mask_1x` or `mask_suby` if `halo_subpixel`; scale≠1 uses bilinear `mask_scaled` (1/16 per-axis weights); with `bg>=0` uses 16-entry solid-bg LUT; `alpha<=0` early out; clips by ext runs. |
| 10 | `halo_paint(p,rgb,alpha)` (`322`) | `547-555` | Fills public `HaloPaint` (color, alpha, `blk[16]` over-black table) for per-row mask drawing. Not a draw call itself. |
| 11 | `halo_mask_rows(m,x,y,scale,rows,y0,n,full)` (`325-326`) | `557-792` (`RowPaints` 564-572, `halo_mask_full` 589-608, `mesh` 785-792) | Same mask rasterization as `halo_mask` but color/alpha per screen row (`rows[y-y0]`); optional `full` runs (from `halo_mask_full`, max 4 runs/row, runs length ≥6) let full-alpha rows use `halo_span` on solid runs (`full_fill` 580-587). This is the gradient/multi-color mask path. |
| 12 | `halo_mask_full(m,out)` (`329`) | `589-608` | Precomputes per-row solid runs of mask value 15 into `m.h*8` bytes (4 runs × `[start,end]` bytes; empty = start>end). Not drawing. |
| 13 | `halo_text(f,s,x,y,rgb,alpha,align,scale,spacing,bg,fit)` (`311-312`) | `795-904` | UTF-8 text via glyph masks; align 0/1/2 (left/center/right); `fit>0` truncates at glyphs and draws 3-dot ellipsis via `halo_circle` (`899-903`); max 64 glyphs per call; scale==1 uses `mask_1x`/`mask_suby`, else scaled per glyph; optional `bg` LUT fast path; `alpha<=0` + band row/height early-out. |
| 14 | `halo_text_fit_width`, `halo_text_width`, `halo_text_mid`, `halo_glyph`, `halo_utf8_next` (`304-314, 342`) | `795-869`, `906-914` | Text measurement/lookup helpers (no pixels); `glyph()` binary searches `codes[]`; `fit_glyphs` computes ellipsis width; `halo_text_mid` uses glyph bounds; UTF-8 supports 1–4 byte sequences. |
| 15 | `halo_text_arc(m,...)` (`352-353`) | `917-990` | Renders text around a circle into a new 4-bit `HaloMask` (caller draws with `halo_mask`); max 48 glyphs; bilinear rotated glyph sampling into 8-bit temp buffer, quantizes to 4-bit; allocates `bits`/`ext` with `calloc`/`malloc`, frees previous mask's `bits`/`ext` if replacing (assumed owned by this function); uses `HALO_W/2` as circle x center. |
| 16 | `halo_image(im,x,y,alpha,scale)` (`330`) | `996-1024` (helpers), `1026-1096` | Premultiplied-color `HaloImage` with 4-bit alpha; scale==1 `img_put` (integer 8-bit blend), scale≠1 bilinear 1/32 weights `img_put5` with solid-interior shortcut; clips via `ext`; `alpha<=0` early out. |
| 17 | `halo_pixels(p,frame,x,y,cell,angle,alpha,hide,on_black,trail,tile)` (`335-336`) | `1098-1500` | Pixel-art frame(s): 4-bit cell grid, 16-color palette (`0` = nothing), cell size/rotation/scale, optional repeating trail, tile copies with sparks, spark frame lists; flat path uses `halo_span` per run; rotated path uses run-length cell stepping (`px_rot_rows` for `DU>0`, generic 16.16 stepping otherwise); `on_black` dims colors instead of blending. |

### Helper / performance structures (not public primitives, but part of draw behavior)

* `ceil_i` (`12-14`), `lv5`/`lv6` (`24-29`), `BAYER` (`21`), `Paint`/`paint` (`31-60`),
  `put` (`61-64`), `dith_span` (`67-90`), `fill` (`95-125`).
* `ring_run` (`280-285`), `sincos_cached` (`378-390`) — use static caches sized `[2][4]` /
  `[2][8]` indexed by `xPortGetCoreID()`; a single-core port must return core id 0 and
  never index out of range. These caches are not reset; float equality keys are used.
* `nib` (`525-528`), `mask_1x_t`/`mask_suby_t`/`mask_scaled_t` (templates with `OnePaint` /
  `RowPaints`), `make_lut` (`612-621`), `ext_end`/`ext_of` (`628-634`), `ZERO[257]`
  (`624`), `HALO_FULL_RUNS=4` (`574`).
* `spread565`/`pack565` (`996-1002`), `img_put5`/`img_put` (`1004-1024`).
* `pixels_span` (`1104-1115`), `PxLook` (`1121-1152`), `px_row` (`1156-1160`),
  `PxStep` (`1165-1178`), `PxRot`/`px_rot_rows` (`1183-1252`),
  `pixels_sparse` (`1257-1397`).
* `halo_subpixel` global (`771`, declared `Halo.h:346`) enables vertical fractional glyph
  positioning in scale==1 masks/text; reset per update by the UI/frame layer.

### Gradients

There is **no gradient primitive** (no linear/radial/shader function) in `halo_draw.cpp`.
Gradients are achieved by:

1. Precomputing a `HaloPaint` per screen row with `halo_paint(rowp, interpolated_rgb, alpha)`
   and calling `halo_mask_rows` (`halo_draw.cpp:547-555, 785-792`); examples in
   `firmware/PopkaWatch/sclock.h:1423-1471`, `wxwidgets.h:600-603`.
2. Fill dithering (`dith_span`) and alpha dithering (`fill`) reducing visible banding at
   565 levels.
3. `halo_fade_circle` darkening an already-drawn region; `halo_clip_circle` blackening the
   outside. Neither is a color-gradient shader.

**Confidence: high.** Cross-reference: `HaloItem.color2` in `halo_ui.cpp` is used for
ring/arc track or gradient-like UI effects, but the actual drawing still goes through the
above primitives.

---

## 4. Resource formats consumed by draw

* `HaloMask` (`Halo.h:262-267`): `int16 w,h,ox,oy,adv`; `bits`: 4-bit coverage, row stride
  `(w+1)/2` bytes, **left pixel in high nibble** (`nib` at `halo_draw.cpp:525-528`); `ext`:
  2 bytes per row `[first,last]` non-empty columns, empty if `first > last`; byte 255 in
  `ext[2*r+1]` means "to end of row" for masks wider than 256 (`628-630`).
* `HaloFont` (`Halo.h:268-273`): `size,line,ascent`; sorted `codes[]`, `glyphs[]`; binary
  search in `glyph()` (`810-819`). No fallback glyph: missing codepoint is skipped.
* `HaloImage` (`Halo.h:274-281`): `w,h`; `px` = premultiplied RGB565 in display order
  (`HALO_PX`, built by `tools/halo_assets.py:334-345`); `alpha` = same 4-bit nibble layout
  as masks; `ext` same layout. Fully transparent pixels have `px=0`.
* `HaloPixels` (`Halo.h:289-302`): `w,h,frames,ms,ax,ay`; `palette[16]` `0xRRGGBB`;
  `cells` 4-bit nibbles per frame (stride `(w+1)/2`), frames contiguous; `apart` bitmask of
  background/spark colors; trail `tp,tn`; main-body bbox `bx0..by1`; optional `sparks` +
  `spark_at` frame index table. 0 is "nothing" (and bit 0 of `hide` is forced on).
* `HaloPaint` (`Halo.h:318-322`): public per-row color, filled by `halo_paint`.

---

## 5. Dependencies of `halo_draw.cpp` on the port/shim

Observed includes and external symbols in `halo_draw.cpp` (static read):

* `halo_internal.h` (`line 8`) → `Halo.h` → `Arduino.h`, `esp_timer.h`, `halo_board.h`.
* Uses `min`/`max`, `HALO_PI`, `halo_sqrt`, `halo_floor`, `halo_clamp01` from `Halo.h` /
  Arduino shim; `sinf/cosf/fabsf/fminf/fmaxf/sqrtf` from math; `calloc/malloc/free` from
  stdlib; `xPortGetCoreID()` for caches (`298, 381`); `HALO_HOT`, `HALO_INLINE`, `HALO_PX`,
  `HALO_W`, `HALO_TLS`.
* No direct ESP-IDF calls in `halo_draw.cpp` (no logging/I2C/DMA there). The `#pragma GCC
  optimize("O3","fast-math")` at line 10 is a GCC pragma; zig/clang ignores or warns, keep
  `-Wno-unknown-pragmas`/`-Wno-ignored-pragmas` as in the web build
  (`studio/engine/build.sh:44-46`).

**Confidence: high** for symbols found by grep; port shim must provide
`xPortGetCoreID()` returning 0 on the single-core HiBy (and the Halo math helpers are
header-inline).

---

## 6. What a 32bpp-fb HiBy port needs

### 6.1 Hardware facts (from this repo, static + measured)

* `/dev/fb0` is 360x480, **32bpp XRGB8888**, stride 1440, smem 1384448 (two buffers of
  691200), `GET_EMPTY_BUF 0x80044660` / `START_DMA 0x80044661`, never `SET_SLEEP
  0x80044620` (`docs/design/MEASURED-DISPLAY.md:8-17`,
  `docs/design/RE-FINDINGS.md:7-22`).
* Kernel `jzfb_check_var` sets XRGB8888 bitfields: red offset16/len8, green offset8/len8,
  blue offset0/len8, transp offset24/len8, bpp 32 (`docs/re/k01-lcdc.md:349-351`). On
  little-endian MIPS the 32-bit word is `0x00RRGGBB` (bytes B,G,R,X). The LCDC/SLCDC format
  converter sends RGB565 to the panel (`docs/research/display.md:19,32-33`), so the
  565→888 expansion is lossless relative to the panel link.
* 180° rotation is required between Halo screen coordinates and the fb/touch orientation
  (`SWARM-BRIEF-2.md:11,25`; `docs/design/RE-FINDINGS.md`/display research).
* Measured fb write bandwidth is ~8 MB/s uncached: full-frame present ~86 ms (~11 fps),
  partial ~40 fps, no copy cost for small spans (`MEASURED-DISPLAY.md:8-24`).

### 6.2 Why Halo cannot draw straight into 32bpp

Every public draw function and every helper assumes a `uint16_t*` pixel buffer:
`hb.buf`, `halo_row()`, `halo_span()`, `halo_blend()`, `dith_span()`, `fill()`,
`img_put()`, etc. (`Halo.h:187-233`, `halo_draw.cpp` throughout). `HALO_PX(c)` is defined
as a `uint16_t` expression; making it return a 32-bit pixel would not compile and would
require changing the type of `HaloBand.buf`, all masks/images/spans/tables and the
`Halo.h` inline API. That is a large, invasive fork of Halo and is **not recommended** for
the port.

### 6.3 Recommended two-stage architecture: cached 565 band → XRGB8888 fb span

Mirror the existing boards' band flow (e.g. `studio/engine/halo_web.cpp:116-181`,
`ports/esp32_common/halo_s3_frame.h:163-175, 403-450`):

1. **Scratch band buffer** in normal cached RAM: `uint16_t band[HALO_ROWS * HALO_W]`
   (`16 * 360 * 2 = 11,520 B`; align at least 4 bytes, e.g. 64). One per drawing thread.
2. For each damaged band/spans from the damage tracker (render-model agent's contract):
   * set `hb = { band_buf, y, rows, x0, x1, 0, HALO_W }` (or `bx=x0,w=span_w` if using a
     narrow band buffer; simplest is full-width band buffer with `bx=0,w=HALO_W` as in
     `halo_web.cpp:171`),
   * **clear only the damaged columns** of the band rows to `0` (black) with `memset` of
     `(x1-x0+1)*2` bytes per row, exactly as `halo_web.cpp:172` / `halo_s3_frame.h:163-166`,
   * call the sketch `draw()` (it draws all shapes intersecting that band/span into the
     565 band buffer),
   * **convert and flush** the damaged rows/columns `x0..x1, y..y+rows-1` from `band_buf`
     to the `XRGB8888` fb target (see §6.4-6.5), applying 180° rotation.
3. Only damaged spans are converted/written; the fb buffer must already contain the
   previous frame everywhere else (see §7.5). Halo's dithering and masks use absolute
   screen x/y (`BAYER[y&3]`, `col[x&3]`), so splitting into bands/spans does not change
   pixels.

Alternative (more invasive, not recommended): refactor Halo to a 32bpp pixel type. If ever
needed, it touches `Halo.h`, `halo_draw.cpp`, `halo_ui.cpp` and all asset tables
(`HaloImage.px`, mask paths) and loses the tested 565 behavior.

### 6.4 565 → XRGB8888 conversion

With `HALO_PX(c)=(uint16_t)c` the scratch word is canonical `0bRRRRRGGGGGGBBBBB`.
Convert each pixel to a little-endian 32-bit word `0x00RRGGBB` (or `0xFFRRGGBB` if the
driver wants an opaque X byte; the LCDC bitfields ignore bits 24..31 — see open question):

```cpp
// Expand 565 to 888 by replicating high bits into low bits (endpoints exact 0/255),
// or by precomputed 32/64-entry LUTs (rounded i*255/(2^n-1)).
uint32_t xrgb_from_565(uint16_t c) {
  uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
  uint32_t r8 = (r << 3) | (r >> 2);
  uint32_t g8 = (g << 2) | (g >> 4);
  uint32_t b8 = (b << 3) | (b >> 2);
  return (r8 << 16) | (g8 << 8) | b8;      // adjust top byte if required
}
```

Notes:
* `studio/engine/halo_web.cpp:389-392` uses `x5[i] = i*255/31`, `x6[i] = i*255/63`
  (truncating scaling) for page pixels; `tools/halo_assets.py:325-328` uses bit replication
  in `unpack565`. Either is visually equivalent; pick one and keep it consistent (a 96-byte
  LUT is cheap and avoids six shifts per pixel).
* No alpha blending is done at conversion: 565 alpha was already resolved inside Halo.
* Performance: per damaged pixel this is a few shifts/ORs + one 32-bit store; the dominant
  cost is the **uncached fb write** (~8 MB/s measured). A 40x40 damaged rect = 1600 px ×
  4 B = 6.4 KB (~0.8 ms); a full frame = 691,200 B (~86 ms). Halo's partial damage keeps
  this small; avoid full-screen transitions unless prepared for ~11 fps.
* If `HALO_FAST_VEIL` is left undefined, the generic 32-bit-lane `fill()` path works
  unchanged on `uint16_t` scratch and is deterministic. If defined, the port must supply
  `void halo_fast_veil(uint16_t *p, int n, uint16_t color, int A)` (see
  `ports/p4_lcd7/halo_p4_simd.cpp:21-65` / `studio/engine/halo_web.cpp:58-67`); not
  required for correctness.

### 6.5 180° rotation and span mapping

For a Halo pixel `(x, y)` in `[0..359] × [0..479]`, the fb pixel is
`(HALO_W-1-x, HALO_H-1-y) = (359-x, 479-y)` (verify rotation sign against the existing
display contract; this is the brief's stated 180° rotation). A damaged row segment
`x0..x1` at Halo row `y` maps to fb row `fb_y = HALO_H-1-y` and fb columns
`x0' = HALO_W-1-x1` through `x1' = HALO_W-1-x0`. Write contiguous 32-bit words into
`fb[fb_y * stride/4 + x0' .. x1']`. Because rotation reverses x, either:

* loop source `x` from `x0..x1` and write `fb[x' = HALO_W-1-x]` (descending destination), or
* loop destination ascending and read source descending.

Either way each row's destination is contiguous and 4-byte-aligned (stride 1440 B is a
multiple of 4). Cache `stride` from `FBIOGET_VSCREENINFO`/`FBIOPUT`? (do not call PUT; use
`fix.line_length=1440`, `var.bits_per_pixel=32`).

### 6.6 Framebuffer buffer persistence, first frame, double buffering

Halo's damage model assumes that **undamaged pixels remain in the destination** between
frames. On HiBy:

* The fb has two buffers (idx 0/1; measured `GET_EMPTY_BUF` always returned 0 when the
  stock player was stopped — `MEASURED-DISPLAY.md:16`). If the same buffer index is reused,
  only damaged spans need writing and the model works directly.
* On the **first frame** the fb memory contents are unknown: clear the target fb buffer
  (or draw every band with `halo_damage_all()` and clear full-width band rows) before the
  first present. Also clear full screen if the display was re-enabled/resumed or the UI
  switched from another framebuffer user (fallback/diagnostic).
* If `GET_EMPTY_BUF` ever returns the **other** buffer index (e.g. because of an in-flight
  DMA/queue state or double buffering), that buffer lacks the last frame's undamaged
  pixels. The port should track `last_idx` and if `idx != last_idx`, either rebuild the
  whole frame (`halo_damage_all()` and treat all bands dirty) or copy/patch the unchanged
  area from the other buffer/shadow. Use of a cached full-screen 565 or XRGB shadow is
  optional; the simplest robust policy is single-buffer reuse + full redraw on index
  change.
* Never present a band before clearing it to black in the scratch buffer: Halo draws only
  what the sketch draws; the port supplies the black background (as `halo_web.cpp:171-172`
  and `halo_s3_frame.h:163-166` do).

### 6.7 Board header / build flags for HiBy (draw-related)

* `HALO_W 360`, `HALO_H 480`, `HALO_PX(c) ((uint16_t)(c))`, `HALO_COMPACT` (rectangular
  layout; no `HALO_ROUND`), `HALO_ROWS`/`HALO_BANDS` inherited from `halo_board.h:24-25`
  (`HALO_ROWS=16`, `HALO_BANDS=30`).
* Build `halo_assets` with `HALO_PX_LE=1` (or board passport `"px": "le"`) so
  `HaloImage.px` matches `HALO_PX` identity. **If assets are built with swapped bytes and
  `HALO_PX` is identity, images will have R/B/byte-swapped colors.**
* `HALO_TLS`: `__thread` for Zig/musl (MIPS static TLS); `HALO_HOT`: empty or
  `__attribute__((noinline))` (port choice; see build/render-model agents).
* Single core: `xPortGetCoreID()` should return 0; `HaloConfig.two_cores=false`; caches
  `[2][...]` remain safe.

---

## 7. Evidence and confidence summary

| Claim | Evidence | Confidence |
|---|---|---|
| Pixel storage is RGB565 `uint16_t` with board-order `HALO_PX` | `Halo.h:187-233,262-302`; board.h files; `halo_draw.cpp` all pixel I/O | High |
| Canonical channel layout R5G6B5, little-endian halfword pairs in span/dither stores | `Halo.h:202-233`; `halo_draw.cpp:54,74-89,454-457,996-1023` | High |
| Color API `0xRRGGBB` + alpha 0..1; 32-step dithered fills; 8-bit blend edges; 4-bit mask/image alpha | `halo_draw.cpp:21-125,134-214,531-555,612-621,773-792,871-904,1013-1096` | High |
| Primitive list is exactly those 17 public entry points + helpers | `halo_draw.cpp` function map; `Halo.h:235-353` | High |
| No built-in gradient primitive; per-row `HaloPaint` + `halo_mask_rows` is the gradient mechanism | `Halo.h:316-326`; `halo_draw.cpp:547-555,785-792`; firmware usages | High |
| HiBy fb is XRGB8888 32bpp, stride 1440, two buffers; panel link is RGB565 | `MEASURED-DISPLAY.md:8-17`; `k01-lcdc.md:31,107,349-351`; `research/display.md:19,32-33` | High (measured/static) |
| Halo cannot draw directly into 32bpp without core type changes | pixel types in `Halo.h:187-233`, `halo_draw.cpp`; all boards use `uint16_t` buffers | High |
| 565→888 LUT/expansion + 180° rotated span flush is the required conversion | derived from pixel format + brief/design; no existing HiBy implementation yet | Medium (design inference) |
| Exact top X byte of XRGB8888 and exact SLCDC conversion rounding | not found in static sources read so far | Open (low risk) |

---

## 8. Open questions / verification items

1. **X byte in XRGB8888 words** — kernel varinfo sets transp offset24/len8, format order
   `FORMAT_X8R8G8B8`; whether the SLCDC converter ignores bits 24..31 or expects 0xFF must
   be checked against the kernel `jzfb` / `slcd` converter or a single-pixel device test.
   Stock player uses XRGB8888; either 0x00 or 0xFF top byte should not affect RGB output,
   but confirm before making it an invariant.
2. **Exact 565→888 rounding** — bit-replication vs `i*255/31` vs other tables; panel sees
   565 anyway, but to match the web screenshot tool (`x5 = i*255/31`) use the same table if
   pixel-exact comparison is desired. No functional difference expected.
3. **Framebuffer buffer index / persistence** — measured `GET_EMPTY_BUF` returned index 0
   only with the player stopped; determine whether the port can rely on index 0 always
   (single-buffer persistence) or needs the full-redraw-on-index-change policy. Also verify
   first-frame memory content is undefined and must be zeroed.
4. **180° rotation sign and touch mapping** — confirm Halo's `(0,0)` maps to fb `(359,479)`
   (and the touch layer maps evdev coords consistently) with the display/touch agents.
5. **`HALO_FAST_VEIL`** — decide whether HiBy defines it (needs a port implementation; no
   dither in semi-transparent fills) or leaves it undefined (generic dither path). Existing
   boards differ; sketches may not care, but pixel layout vs web preview can differ slightly.
6. **Cost of 565→XRGB expansion + rotated write vs direct 32bpp draw** — estimate is
   dominated by uncached fb stores; measure on device once the port exists (small span vs
   full band vs full frame). Keep the 565 scratch in cached RAM (not fb).
7. **`halo_text_arc` allocation** — uses libc heap (`calloc/malloc/free`) and frees previous
   `m.bits/m.ext` on each rebuild; ensure the HiBy heap is fine and caller masks are
   heap-owned or only used via this function; also `HALO_W/2` center is correct for 360.
8. **Asset endianness coupling** — confirm the build pipeline passes `HALO_PX_LE=1` (or
   board passport `"px": "le"`) for the HiBy build, otherwise `HaloImage.px` byte order will
   clash with `HALO_PX` identity.

---

## 9. Proposal notes

Optional unbuilt conversion/reference snippets are under
`app/halo/proposal/halo-draw-primitives/` (`notes.md`, `hiby_565_to_fb.h`). They are
proposal-only and not wired into the build.
