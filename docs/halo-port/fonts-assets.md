# Halo fonts & assets for HiBy R3 Pro (360×480)

Scope: static analysis only (no device, no build/run of firmware, `~/hub/PopkaStudio` read-only). Sources read:
`~/hub/PopkaStudio/tools/{halo_assets.py,gen_icons.py,gen_icons.conf,halo_pixels.py}`,
`~/hub/PopkaStudio/studio/studio.py`, `~/hub/PopkaStudio/studio/engine/{studio_api.h,build.sh}`,
`~/hub/PopkaStudio/lib/Halo/src/{Halo.h,halo_board.h,halo_draw.cpp,ports/*/board.h}`,
`~/hub/PopkaStudio/firmware/PopkaWatch/{assets/halo.conf,src/halo_assets.{h,cpp},*_rect.h,*_font users}`,
and generated build artifacts under `~/hub/PopkaStudio/build/PopkaStudio/engine-{wt32sc01p,lcd4b}/rect/`
(parsed read-only with `python3 -I`). No PopkaStudio file was modified.

Confidence labels: **[high]** = read directly from source/generated output; **[medium]** = derived by
calculation/cross-check; **[open]** = needs on-device/owner decision.

---

## 0. TL;DR for the HiBy port

1. **There is no runtime font/image loader in Halo.** `tools/halo_assets.py` is a host-side
   Python/Pillow/numpy compiler from `<sketch>/assets/halo.conf` into plain C++ arrays in
   `<sketch>/src/halo_assets.{h,cpp}` (`halo_assets.py:386-410`; generated header guard/comment at
   `firmware/PopkaWatch/src/halo_assets.h:1`). `halo_assets.cpp` *is* the generated C++ data, whose
   structs (`HaloMask`/`HaloFont`/`HaloImage`, `Halo.h:258-281`) are consumed by `halo_draw.cpp`.
   **[high]**
2. **Glyph/icon format**: 4-bit alpha masks (`0..15`), row-major, `(w+1)/2` bytes/row, high nibble = left
   pixel, plus 2-byte `ext` `[first,last]` non-zero column per row (`halo_assets.py:47-69`,
   `Halo.h:258-267`, `halo_draw.cpp:525-526,628-634`). Icons and letters are the same `HaloMask`.
   **[high]**
3. **Font format**: `HaloFont{size,line,ascent,count,codes,glyphs}` with `codes[]` sorted ascending
   `uint32_t` Unicode codepoints, looked up by binary search (`Halo.h:268-273`,
   `halo_draw.cpp:810-819`). No fallback at runtime; characters absent from the subset are silently
   skipped (`halo_draw.cpp:829-835,871-904`). **[high]**
4. **Image format**: color is **premultiplied** RGB565 (`rgb * alpha` computed at asset build time,
   `halo_assets.py:331-345`) plus a 4-bit alpha mask (`stride=(w+1)/2`), with an `ext` pair per row;
   `HaloImage{w,h,px,alpha,ext}` (`Halo.h:274-281`). Byte order is controlled by `HALO_PX(c)` on the
   board and `HALO_PX_LE=1` in the asset generator (`halo_assets.py:315-323,342-343`,
   `studio.py:1975`, `s3_lcd4b/board.h:7`, `s3_wt32sc01p/board.h:15`). **[high]**
5. **For 360×480**: model the board as a **compact rectangle** (`HALO_W 360`, `HALO_H 480`,
   `HALO_COMPACT 1`, no `HALO_SQUARE`/`HALO_ROUND`; compare
   `ports/s3_wt32sc01p/board.h:12-16`, `ports/s3_lcd4b/board.h:5-9`). In `studio.py` the compact path
   scales `RECT_FONTS` and `RECT_APP_FONTS` by `COMPACT_K=0.7` (min 10 px) and adds `COMPACT_FONTS`
   (`studio.py:526-544,1782-1793`), but `GALLERY_FONTS` and per-layer fonts are **not** scaled. On a
   320×480 compact WT32 reference build the compact-only font block measures **672,038 B (~656 KiB)**
   of 32-bit ABI data; the always-emitted 42-font `GALLERY_FONTS` block adds **722,616 B (~706 KiB)**.
   A pruned HiBy music+radio+settings+About font set is ~**500 KB** (table in §4). **[high]**
6. **Practical gotcha**: `halo_assets.py` always writes previews to
   `~/hub/PopkaStudio/build/halo_assets/<sketch>` (`halo_assets.py:391-392`) and its `font_path()` may
   download missing fonts into `~/hub/PopkaStudio/tools/fonts` (`halo_assets.py:122-131`). Running it
   unmodified against PopkaStudio would write into the read-only repo; for HiBy, vendor/copy the
   generator (or redirect `ROOT`) into our repo or generate from a private copy. **[high]**
7. **Open layout issue affecting fonts**: `player_rect.h` has branches only for `HALO_SQUARE`,
   `HALO_P4_TALL`, else 1024×600 coordinates (`player_rect.h:5-82`); it has **no `HALO_COMPACT`
   branch**, unlike `settings_rect.h:149-190`, `gallery_rect.h:43-64`, `device_rect.h:130-166`, and the
   compact-aware `RK()` macro in `face.h:235-243`. On a 360×480 compact build the Music screen's
   layout numbers (420 px cover at x=48, text at x=510) overflow the screen and need a compact variant.
   **[high for missing branch; layout work item for §8/§11]**

---

## 1. `tools/halo_assets.py` — asset compiler

### 1.1 Input grammar (`halo_assets.py:1-25`, `do_line():357-383`)

`assets/halo.conf`, one resource per line, `shlex.split(raw, comments=True)` (so `#` starts a comment
outside quotes):

| kind | syntax | handler |
|---|---|---|
| `font` | `font NAME FILE.ttf SIZE CHARSET… [@wght=…,ROND=…] [+glow=sd1:sd2 \| +shadow=n:power] [+else=FILE.ttf[:weight]]` | `do_font():225-285` |
| `icon` | `icon NAME FILE.ttf SIZE 0xCODE` | `do_icon():300-305` (Font Awesome glyph → mask) |
| `mask` | `mask NAME FILE.png [WIDTH]` | `mask_out():288-297` (PNG alpha channel only) |
| `image` | `image NAME FILE.png [WIDTH]` | `do_image():331-354` (color + alpha) |

`CHARSET` tokens are either a named set (`SETS`: `digits`, `latin` = 0x20–0x7E, `cyrillic`, `punct`;
`halo_assets.py:39-44`), a literal word (including quoted strings), or `0xHEX` codepoints.
`+else=` fallback regex requires `.ttf` (`halo_assets.py:371`), so a `.otf` fallback is not accepted by
the shortcut. **[high]**

Fonts used by the repo are all in `tools/fonts/` (OFL): `GoogleSansFlex.ttf` 3.91 MB (variable:
`wght`, `wdth`, `ROND`, `opsz`, `slnt`), `fa-solid-900.ttf` 426 KB, `Nunito.ttf` 277 KB (Cyrillic
fallback), `InstrumentSerif-{Regular,Italic}.ttf`, `JetBrainsMono.ttf` (clock looks only).
`KNOWN_FONTS`/`LICENSES` (`halo_assets.py:99-131`) auto-download from GitHub if absent; the files are
present locally, so no network is needed for the HiBy subset. **[high]**

### 1.2 Mask/quantization helpers

- `q4(a)`: 8-bit alpha → 4-bit with rounding: `(a*15+127)//255` (`halo_assets.py:47-49`). **[high]**
- `nibbles(a4)`: row padding to even width; left pixel is the **high** nibble of each byte
  (`(pad[:,0::2]<<4)|pad[:,1::2]`; `halo_assets.py:52-57`). **[high]**
- `pack4(a4)`: returns flat nibble bytes and per-row `ext` pairs: `[min(first_nz,254), last_nz if
  last_nz<255 else 255]`, empty row = `[1,0]` (`halo_assets.py:60-69`; consumer `halo_draw.cpp:626-634`;
  `ext[2r+1]==255` means "to end of row", `ext[0]>ext[1]` means empty). **[high]**
- `trim(a)`: crop zero border, returning x/y shift (`halo_assets.py:80-85`). **[high]**
- `dither(a)`: 4×4 Bayer offset (`BAYER4` at lines 179, `dither()` 182-188) used only for `+glow`/
  `+shadow` to avoid banding in 16 levels. **[high]**
- Effects: `glow(a,sd1,sd2)` = two Gaussian blurs combined like SVG feMerge (`156-164`);
  `long_shadow(a,n,power)` = n diagonal copies with brightness `1-(d/n)^power` (`167-176`). Applied
  after glyph render, before `q4`, and their padding is added back into glyph `ox,oy`
  (`do_font():247-255`). Advance width still comes from the unmodified font. **[high]**

### 1.3 Glyph rendering (`render_glyph():72-77`, `do_font():225-285`)

- Pillow `ImageFont.truetype(path,size)`; variable axes via `set_axes()` (`halo_assets.py:134-154`)
  using `@Axis=value` and `opsz=size` by default; unknown/new axes default to font default.
- `render_glyph(font,ch)` measures `font.getbbox(ch, anchor="ls")` (left/baseline), creates an `"L"`
  canvas of `max(1,w)×max(1,h)`, draws at `(-x0,-y0)` with `anchor="ls"`, returns `(array, x0, y0)`.
  `trim()` then finds non-zero bbox; glyph entry is
  `(cp, w, h, x0+tx, ascent+y0+ty, round(f.getlength(ch)), bits_off, ext_off)` (`259`).
- `line = ascent + descent`, `ascent = font.getmetrics()[0]` (`231-232`); exported in `HaloFont`.
- Fallback `+else=FILE.ttf[:WEIGHT]` (`fallback_font():204-222`): resizes fallback so cap height
  (`font.getbbox("H",anchor="ls")` height, `200-201`) matches the main font, optionally sets `wght`;
  `font_cmap()` (`191-197`) uses `fontTools.ttLib` if installed to avoid `.notdef` boxes; if a glyph
  is blank or missing in the main cmap, uses fallback if it has the glyph; otherwise records it in
  `missing` and skips it (`239-244`, print `272-273`). Missing chars do **not** fail the build. **[high]**
- Space: `ch == " "` bypasses the blank check; `render_glyph` yields 1×1 zero mask, `ext=[1,0]`, with
  a real advance (`259`; `halo_text_mid`/`fit_glyphs` treat 1×1 as blank at `halo_draw.cpp:858,910`).
- Outputs per font: `{name}_bits` uint8 array, `{name}_ext` uint8 array, `{name}_codes` uint32 array
  sorted codepoints (`codes = sorted(set(ord(c)...))`, line 233), `{name}_glyphs[]` of `HaloMask`
  initializers `{w,h,ox,oy,adv,bits+off,ext+off}`, and `const HaloFont {name} = {size,line,ascent,count,
  codes,glyphs}` (`263-269`); declared `extern const HaloFont` in the header (`270-271`).
- Note: `do_icon()` calls `mask_out()` on the **trimmed** glyph, so output is placed at `(0,0)` with
  `ox=oy=0`, `adv=w` (`mask_out():288-297`). Icons meant to be drawn with text advances use `font`
  with hex codepoints instead (the Font Awesome convention in `halo.conf`). **[high]**

### 1.4 Images (`do_image():331-354`, `load_png():308-312`)

1. `Image.open(path).convert("RGBA")`; optional resize to `WIDTH` preserving aspect with `LANCZOS`.
2. Crop to non-transparent alpha bbox (`ys.min()..`), note: `do_image` does not handle an all-zero
   alpha image (would raise on `ys.min()`), unlike `trim()` for masks. **[high]**
3. Premultiply: `rgb = rgb * alpha/255` ("as on black", line 337); quantize per channel with rounding:
   `r5 = round(r*31/255)`, `g6 = round(g*63/255)`, `b5 = round(b*31/255)` (`338-341`);
   `pack565(r,g,b)=(r<<11)|(g<<5)|b`.
4. Byte order: unless env `HALO_PX_LE` is set, `swap565(px)=((px&0xFF)<<8)|(px>>8)` (`320-323,342-343`).
   This matches `studio.py:1975`: boards whose passport has `"px":"le"` (lcd4b/p4 — `HALO_PX` identity)
   generate memory-order 565; round/`wt32` boards (`HALO_PX = __builtin_bswap16`) generate high-byte-
   first display order. The asset's `px` array and the board's `HALO_PX` macro must be chosen together
   (§5). **[high]**
5. Alpha: `a4=q4(alpha)`, `px[a4==0]=0`, `pack4(a4)` for nibble alpha + ext. **[high]**
6. Output: `{name}_px` uint16 array (16 values/line), `{name}_alpha`, `{name}_ext`, and
   `const HaloImage {name} = {w,h,px,alpha,ext}` (`348-352`). Header `extern const HaloImage`. **[high]**

`mask_out()` (used by `icon`/`mask`) uses only alpha, `q4`+`pack4`, writes a single
`const HaloMask {name} = {w,h,0,0,w,bits,ext}` (`294`). **[high]**

### 1.5 CLI / `main()` (`halo_assets.py:386-410`)

- `python3 tools/halo_assets.py <sketch_dir>` reads `<sketch>/assets/halo.conf`, writes
  `<sketch>/src/halo_assets.h` and `.cpp` with header comment "generated — do not edit by hand".
- Previews `font_*`, `mask_*`, `image_*.png` written to `ROOT/build/halo_assets/<basename(sketch)>/`
  (`391-392`, `284,296,353`). Prints per-resource estimated bytes (`285,297,354`; totals include
  `20*glyphs` + `4*codes` + 16 B font header, matching 32-bit ABI `HaloMask`=20 B, `HaloFont`=16 B).
- `do_line()` is reusable and is called directly by `studio.py:1600` for the web engine's `Capture`
  output (`studio.py:1584-1617`). **[high]**

---

## 2. `tools/gen_icons.py` — weather icon painter

`gen_icons.py` is a **host-side PNG painter** imported by `studio.py` (`studio.py:79`); it imports
`halo_assets as ha` only to share font rendering/font path/q4/nibble cuts (`gen_icons.py:24-25`).
It never runs on the firmware. **[high]**

### 2.1 Geometry / functions

- Constants: `SS=8` supersampling (`gen_icons.py:28`), mockup-scale constants (`29-44`), base palette
  `SUN=0xFCC425`, `CLOUD=0xF9F4F8` (`36-37`), face palette (`203-206`), wear palette/body path
  (`262-269`).
- `cloud()/icon_img()/weather_icon_img()` draw shapes 8× larger on an RGBA canvas and downsample with
  `Image.LANCZOS` → antialiased colored alpha PNGs (`51-64,84-91,152-194`).
  - `icon_img(scale)`: "sun behind a cloud" (current big Weather icon) using sun circle, cloud cut-out
    gap, cloud fill; canvas cropped with 2 px margin (`84-91,152-158`).
  - `weather_icon_img(kind,scale)`: `sun`, `cloud` (gray back cloud + white front), `snow` (cloud + 3
    flakes), `rain` (cloud + slanted drops) (`165-194`).
- `digit_band(name,ref="14")` (`109-125`): reads **`tools/gen_icons.conf`** (not the sketch's
  `halo.conf`) for `font NAME file size [@axes]`, renders the reference digits, applies `ha.q4` to
  alpha, and returns the surviving row band height. This is how `w_now` digits define the icon's
  target ink height. `fit_height(make,target,scale)` (`128-149`) binary-searches the drawing scale
  until the 4-bit ink height equals `target` (`ink_h()` `103-106`).
- `face_icon(kind,path)` (`233-259`): 54×54 box at `FACE_SCALE=1.2` (default 65×65), kinds
  `partly/sun/cloud/rain`, used by the watch-face pill.
- `wear_icon_img(kind,scale)` (`298-366`): five flat vector-ish icons (`jacket,glasses,hoodie,
  umbrella,hat`) on a 220×156 canvas around origin (110,90); only called by `studio.py make_icons()`.
- Standalone `__main__` (`369-380`) writes `wx_big.png`, `wx_small.png`, `wx_{sun,cloud,rain}[_sm].png`,
  `face_{partly,sun,cloud,rain}.png` to `HERE` (= `tools/`), **not** `assets/` as the docstring says
  (`27,374-380`). This path is not used by `studio.py`; treat the docstring as stale. **[high]**

### 2.2 Integration with studio (`studio.py:650-657,1533-1581,1804-1806`)

- Icon sets: `WEATHER_ICONS=("partly","sun","cloud","rain")`; `WX5_ICONS` adds `snow`;
  `WEAR_ICONS=("jacket","glasses","hoodie","umbrella","hat")` (`studio.py:650-657`).
- `make_icons(iset,scale,folder,prefix)` (`1554-1581`): for `face` sets `gi.FACE_SCALE=1.2*scale`;
  for `big` uses `target=round(gi.digit_band("w_now")*scale)`; calls `face_icon` / `wear_icon_img` /
  `icon_img` / `weather_icon_img`, saves RGBA PNGs into the sketch `assets/`, then `write_sketch`
  appends `image <name> assets/<file>` lines (`1804-1806`). `halo_assets.py` then runs `do_image()`
  on them. **[high]**
- Because `gen_icons.py` only produces RGBA PNGs, the **HiBy music-only build needs no gen_icons
  output**; only if weather/live-card images are kept do we run `make_icons` or generate static PNGs
  on the host. **[high]**

---

## 3. Consumed binary formats (generated C++ + web blob)

### 3.1 `HaloMask` / `HaloFont` / `HaloImage` structs (`Halo.h:258-281`)

```c
struct HaloMask {                 // 32-bit ABI: 20 bytes (mipsel / esp32)
  int16_t w, h, ox, oy, adv;      // ox,oy from pen/line top; adv pen step
  const uint8_t *bits;            // 4-bit, stride=(w+1)/2, high nibble = left pixel
  const uint8_t *ext;             // 2 bytes/row: first,last non-zero col; empty=[1,0], 255=to end
};
struct HaloFont {                 // 16 bytes
  int16_t size, line, ascent;     // px: em size, ascent+descent, top→baseline
  uint16_t count;                 // number of glyphs/codes
  const uint32_t *codes;          // strictly ascending codepoints
  const HaloMask *glyphs;         // parallel array
};
struct HaloImage {                // 16 bytes
  int16_t w, h;
  const uint16_t *px;             // w*h premultiplied RGB565 in HALO_PX order
  const uint8_t *alpha;           // 4-bit, stride=(w+1)/2
  const uint8_t *ext;             // 2 bytes/row
};
```

Refs: struct comments `Halo.h:258-281`; nibble decode `halo_draw.cpp:525-526`; ext decoding
`628-634`; glyph binary search `810-819`; UTF-8 decode `795-808,825-827`; text width/fit/marquee
`829-869,871-904`; `halo_text_mid()` `906-914`; dynamic arc mask `halo_text_arc()` `917-990`;
image blend `993-1024`, `halo_image()` `1026-1095`. **[high]**

Important semantics for port authors:
- **Missing codepoint = draw nothing** (`glyph()` returns `nullptr`; `halo_text_width` simply skips;
  `halo_text` uses the precomputed glyph list). There is no runtime fallback and no `.notdef`.
  **[high]**
- `halo_text()` takes up to 64 glyphs per line (`gs[64]`, `halo_draw.cpp:864,875,878`); longer lines
  are truncated at 64 glyphs by `fit_glyphs(max=64)`. This is a core limit, not an asset limit.
  **[high]**
- Ellipsis for `fit` is synthesized at runtime as 3 filled circles (`ell_r/ell_w` 839-844,
  `halo_text` 899-903); no "…" glyph is required. **[high]**
- Mask scaled rendering uses bilinear interpolation over the 4-bit mask with `ext` clipping
  (`mask_scaled_t` 695-766); image scaled rendering uses pre-multiplied color + alpha separately
  (`halo_image` 1046-1095). **[high]**
- `halo_text_arc()` builds a `HaloMask` at runtime with `calloc`ed `bits`/`ext` (`943-945`, frees
  old mask at 984-986); for non-round rectangles this is only used if arc text layers exist. **[high]**

### 3.2 32-bit data size formula (measured against generated files)

For a font with `G` glyphs and `B` bytes in `bits` + `E` bytes in `ext`:
`data = B + E + 4*G(codes) + 20*G(HaloMask) + 16(HaloFont)` bytes. For an image `w×h`:
`data = 2*w*h + h*ceil(w/2) + 2*h + 16` bytes. Measured with a `python3 -I` parser over the generated
`halo_assets.cpp` files (evidence, not estimates):
- WT32 compact rect build (`build/PopkaStudio/engine-wt32sc01p/rect/src/halo_assets.cpp`, 38 fonts):
  **672.0 KiB** (688,167 B) total font data; source `.cpp` is 1,558,540 B because array literals are
  ASCII decimal.
- Round template (`firmware/PopkaWatch/src/halo_assets.cpp`, 95 fonts): **2,564.95 KiB** fonts +
  **36.0 KiB** for 4 weather images (`icons0_partly` 63×64 10,256 B; `sun` 57×57 8,281 B; `cloud`
  63×60 9,616 B; `rain` 57×60 8,716 B, incl. 16 B struct each).
- For reference, a 65×65 face icon = `2*4225 + 65*33 + 130 + 16 = 10,741 B` (~10.5 KiB). **[medium,
  derived from the formula and verified on template images]**

### 3.3 Web-engine blob formats `HFNT` / `HIMS` (not required for a static C++ Linux port)

The browser engine does not compile generated C++ for dynamic projects; `studio.py` packs the same
`halo_assets.py` output into binary blobs (`font_blob():1604-1617`, `image_entry():1620-1628`,
`icons_blob():1631-1636`):
- `HFNT`: magic `"HFNT"` (`0x544E4648`), then `<4s h h h H I I` = `size,line,ascent,count,nbits,
  next`, `count` uint32 codes, `count` records `{int16 w,h,ox,oy,adv,pad=0; uint32 bo,eo}`, `bits`
  bytes, `ext` bytes (`studio.py:1612-1617`; reader `studio_api.h:79-98`).
- `HIMS`: magic `"HIMS"` (`0x534D4948`), uint32 count (4 or 5), each image
  `{int16 w,h; uint32 npx,nal,next}` + uint16 `px[]` + `alpha[]` + `ext[]` padded to 4 bytes
  (`studio.py:1626-1628`, `studio_api.h:102-118`).
These are only for `studio_font()`/`studio_icons()` in `studio_api.h`; a HiBy C++ port can link the
generated `halo_assets.cpp` directly (smaller, no parser). **[high]**

---

## 4. Font set needed for 360×480

### 4.1 Board geometry / compact choice

- HiBy logical screen is 360×480 (portrait 3:4), XRGB8888 fb, 180° baked in
  (`docs/design/MEASURED-DISPLAY.md`, `docs/re/p32-fb-backend.md`). Halo's core uses only
  `HALO_W`, `HALO_H`, `HALO_PX`, `HALO_ROWS=16` (`halo_board.h:22-26`), so assets are independent of
  fb depth; the port converts 565 band pixels to XRGB8888 as it pushes (`halo_draw` always writes
  `uint16_t` 565).
- Recommended board defines (proposal for §11):
  `HALO_W 360`, `HALO_H 480`, `HALO_PX(c) ((uint16_t)(c))` (identity, easier for 565→XRGB8888),
  `HALO_COMPACT 1`, no `HALO_SQUARE`, no `HALO_ROUND`.
  If `HALO_PX` is identity then generate images with `HALO_PX_LE=1`; if instead using
  `HALO_PX(c)=__builtin_bswap16(c)` (WT32 style) omit `HALO_PX_LE`. Do not mix. **[high for
  consistency requirement; proposed choice medium]**
- Compact scaling is hard-coded `COMPACT_K=0.7` in `studio.py:526-544` and `RK(v)=v*0.7` in
  `face.h:235-243`. It was calibrated for a 320×480 board; 360×480 keeps the same height and adds
  40 px width, so the same 0.7 font sizes and rect layouts (`DR_WIDE`/`RG_WIDE` use `HALO_W`
  dynamically) remain valid; a 360/480=0.75 scale is **not** wired into the rect layout constants
  (`RK` stays 0.7), so don't raise font sizes unless all `RK()` metrics are adjusted too. **[medium;
  visual tuning open]**

### 4.2 What `studio.py write_sketch()` emits for a compact rect board

Order in `write_sketch()` (`studio.py:1731-1808`):
1. `font_spec(layer, rect)` / `font2_spec` / `more_fonts` for every layer (`1487-1530,1765-1772`):
   **not compact-scaled**; the project's layer `size`/`weight`/`width` is used verbatim (`1487-1501`),
   with `+else=Nunito.ttf:700` for radio words (`1501`) and characters from `CHARS`/`CHARS_RECT`
   (`studio.py:629-649`). Scalar fonts (clock looks `sclock`) come from `SC_LOOKS` (`146-197`) sized by
   board variant `q` (rect column) times layer scale (`210-222`).
2. `GALLERY_FONTS` (`412-466`), always appended, **unscaled**: 42 fonts, **722,616 B (705.7 KiB)**.
   They include the round apps' fonts (`gl_mu_*`, `gl_up_*`, `gl_ln_*`, `gl_ra_*`, `gl_wx_*`) and
   common ones (`gl_title`, `gl_t24`, `gl_t20`, `gl_ic24`, `gl_back_ic`, `gl_row_lab`, `gl_row_sub`,
   `gl_cf_ic`). For a pure HiBy music/radio/settings build most are dead weight; prune (below).
3. If rect (`studio.py:1783-1793`):
   - `fit = compact_fonts` when passport `compact:true`; `compact_fonts()` regex scales the **size
     number in the `font` line** by `0.7`, floored at 10 (`541-544`).
   - `fit(RECT_FONTS)` (`482-488`): base rect gallery/app titles; compact sizes generated:
     `gl_r_title 25`, `gl_r_t28 20`, `gl_r_ic28 20`, `gl_r_n64 45`, `gl_r_t32 22`.
   - `COMPACT_FONTS` (`530`): `gl_c_t14 14`.
   - `SQUARE_FONTS` only if `HALO_SQUARE` (not HiBy).
   - `fit(RECT_APP_FONTS[key])` for keys whose layer kind exists (`490-525,1789-1793`; note
     `RECT_APP_FONTS["radio"]` is added separately at `618-624`). Compact sizes generated (exact
     from `build/PopkaStudio/engine-wt32sc01p/rect/assets/halo.conf`, lines 1-34):
     - `gl_r_ic36 25` (from 36), `gl_r_t56 39` (from 56), `gl_r_n24 17` (from 24)
     - `gl_r_n72 50` (from 72), `gl_r_t44 31` (from 44)
     - `gl_r_n110 77` (from 110), `gl_r_n36 25` (from 36)
     - `gl_rr_n48 34`, `gl_rr_t24 17`, `gl_rr_t18 13`, `gl_rr_t15 10`, `gl_rr_t12 10`, `gl_rr_ic48 34`
     - Video/Recorder/Pomodoro/Shade lines are also in the generic compact engine conf (lines
       9-23,35-38) but not needed by a music-only HiBy.
   - `COMPACT_APP_FONTS` override for Pomodoro only (`533-538`); not needed.
4. `SETTINGS_FONTS` (`469-480,1798-1801`) are appended for layers of kind `display`/`battery`/
   `recorder`/`devcard`/`device`/`charge` (*unless* building inside `firmware/PopkaWatch`). They are
   the **round** HaloWatch fonts (`gl_t16`, `gl_n44`, `gl_rc32`, `gl_n80`, `gl_n34`, `gl_c16`); on a
   rect sketch with an About/device layer this can pull extra unused full-size fonts in addition to
   `RECT_APP_FONTS["device"]`. This is a quirk to prune for HiBy. **[high]**

The engine helper `--compact-conf` (`studio.py:3401-3406`, used by `build.sh:43-47`) emits compact
`RECT_FONTS` + compact all `RECT_APP_FONTS` (excluding `COMPACT_APP_FONTS` keys) + `COMPACT_FONTS` +
`COMPACT_APP_FONTS` = the 38-line file measured at **672.0 KiB**, without `GALLERY_FONTS`. A real
`write_sketch()` sketch adds `GALLERY_FONTS` and any layer fonts on top. **[high]**

### 4.3 Minimal font set for a rectangular HiBy Music/Radio/Settings/About build

The actual extern references in the rectangle app code (all take **compact** sizes above):
- **Music** (`player.h:44-52`, `player_rect.h:120,238-239,291,345-347`): `gl_r_t56` (title, 39),
  `gl_r_t32` (artist, 22), `gl_r_n24` (times, 17), `gl_r_ic36` (volume/heart/play/pause icons, 25).
- **Settings/Display** (`settings.h:130-136`, `settings_rect.h:203-260`): `gl_r_title` (25),
  `gl_r_t32` (22), `gl_r_ic36` (25), `gl_r_n72` (percent, 50), `gl_r_t44` (label, 31), `gl_t24`
  (hint text, GALLERY_FONTS fixed 24 px — or replace with a compact font in a HiBy fork).
- **About/Device** (`device_rect.h:128-166,224-301`): `gl_r_title` 25, `gl_r_t32` 22, `gl_r_ic36` 25,
  `gl_r_n110` 77, `gl_r_n36` 25, `gl_c_t14` 14.
- **Gallery/home cards** if used (`gallery_rect.h:10,41-65,133-143,304-365`): `gl_r_title` 25,
  `gl_r_t28` 20, `gl_r_t32` 22, `gl_r_ic28` 20, `gl_r_n64` 45, `gl_c_t14` 14.
- **Radio** if included (`radio.h:69-71`, `radio_rect.h:366-378,575,595,613,621-634,698-724,818-823`):
  `gl_rr_n48` 34 (station, 260 chars with Cyrillic fallback Nunito), `gl_rr_t24` 17, `gl_rr_t18` 13,
  `gl_rr_t15` 10, `gl_rr_t12` 10, `gl_rr_ic48` 34, `gl_r_n24` 17 (time).
- **Battery screen** if included non-square (`settings.h:741-786`): additionally `gl_row_lab` 28,
  `gl_row_sub` 22 (from `GALLERY_FONTS`, fixed sizes, 55.3 KB + 44.4 KB).
- **Confirm dialog**: `confirm.h` has `#ifdef HALO_ROUND` around the UI (`confirm.h:7-158`); on
  rect `ui_tick()` is empty, so `gl_cf_ic`/`gl_title`/`gl_t20`/`gl_t24`/`gl_row_sub` are not needed
  unless the HiBy build uses the round UI or stubs. **[high]**

Measured exact sizes from the WT32 compact generated build (same compact sizes for 360×480; 32-bit
ABI including codes/glyphs/header):

| Group | Font (name) | px | glyphs | bytes | ref |
|---|---|---|---:|---:|---|
| core rect | `gl_r_title` | 25 | 104 | 28,716 | `halo.conf:1`, `game/gallery/settings/device` |
| core rect | `gl_r_t28` | 20 | 104 | 24,823 | `halo.conf:2` |
| core rect | `gl_r_ic28` | 20 | 63 | 23,954 | `halo.conf:3` |
| core rect | `gl_r_n64` | 45 | 12 | 6,432 | `halo.conf:4` |
| core rect | `gl_r_t32` | 22 | 104 | 26,223 | `halo.conf:5` |
| compact | `gl_c_t14` | 14 | 103 | 20,558 | `halo.conf:34` |
| Music | `gl_r_ic36` | 25 | 9 | 4,253 | `halo.conf:6` |
| Music | `gl_r_t56` | 39 | 104 | 45,640 | `halo.conf:7` |
| Music | `gl_r_n24` | 17 | 11 | 2,442 | `halo.conf:8` |
| Settings | `gl_r_n72` | 50 | 11 | 8,141 | `halo.conf:24` |
| Settings | `gl_r_t44` | 31 | 9 | 3,089 | `halo.conf:25` |
| About | `gl_r_n110` | 77 | 16 | 17,637 | `halo.conf:26` |
| About | `gl_r_n36` | 25 | 35 | 8,898 | `halo.conf:27` |
| Radio | `gl_rr_n48` | 34 | 260 | 107,120 | `halo.conf:28` |
| Radio | `gl_rr_t24` | 17 | 260 | 58,878 | `halo.conf:29` |
| Radio | `gl_rr_t18` | 13 | 260 | 51,314 | `halo.conf:30` |
| Radio | `gl_rr_t15` | 10 | 10 | 1,928 | `halo.conf:31` |
| Radio | `gl_rr_t12` | 10 | 260 | 48,293 | `halo.conf:32` |
| Radio | `gl_rr_ic48` | 34 | 5 | 2,837 | `halo.conf:33` |
| Settings hint | `gl_t24` (fixed, not compact) | 24 | 104 | 28,381 | `studio.py:414`, `settings_rect.h:206` |

Totals (measured from generated data, `python3 -I`): core+compact+Music+Settings+About+Radio+`gl_t24`
= 519,557 B (**~508 KiB**); dropping Radio leaves ~244 KiB (with `gl_t24`) or ~216 KiB (without
`gl_t24`) for Music+Settings+About. Adding `gl_row_lab` + `gl_row_sub` for Battery = +~100 KB. The
unpruned compact block alone is **672 KB**
and the always-emitted `GALLERY_FONTS` is **706 KB**; pruning saves ~0.5–1.4 MB of `.rodata`
(images optional, see §4.4). **[high measured; medium recommendation]**

### 4.4 Images

- Weather images are only needed for Weather/live-card/gallery features; the music player does not
  use `HaloImage`. The stock round template carries 4 images (`icons0_*`, 36 KB total; 63×64 /
  57×57 / 63×60 / 57×60). `gen_icons.py` sets (`face`/`big`/`small`/`wx5`/`wear`) depend on layer
  kinds; a HiBy music build supplies no `image` lines unless weather is kept. **[high]**
- If included, remember premultiplied color + 4-bit alpha and the `HALO_PX_LE` byte-order rule
  (§1.4/§5). **[high]**

### 4.5 Character coverage / localization

- The compact rect fonts use `latin` (0x20–0x7E) + `punct` + `"é"` for titles/labels, `digits` for
  numbers. `GoogleSansFlex` has no Cyrillic; Radio's `gl_rr_*` lines explicitly add Cyrillic chars and
  `+else=Nunito.ttf:700` (`studio.py:585,619-623`; `gen_icons.py`/`halo_assets.py` fallback logic
  `204-244`). On-device there is no fallback, so anything outside the baked char set disappears.
  **[high]**
- The HiBy stock UI uses `/usr/resource/fonts/{default.otf,...,Korean.ttf,msyh.ttf}` via FreeType
  (`docs/re/p31-theme-res.md:188-192`, `docs/re/p44-i18n.md:118-136`), which is unrelated to Halo's
  baked subsets. A Halo HiBy player is English/ASCII+accented Latin unless new subsets are baked
  (Cyrillic via Nunito is already supported by Radio lines; CJK would require a new `+else` font and
  much larger baked fonts; not recommended for v1). **[high]**
- Missing glyphs are silent (`halo_assets.py:272-273` only prints a warning); strings must be
  checked against the char lists when adding locales. **[high]**

---

## 5. Byte-order / board macro contract (must match)

`HALO_PX(c)` (`Halo.h:201-205`; used in `halo_draw.cpp:54,619,997-1002,1019-1023`) is applied to
colors that Halo generates in code and to stored image pixels. `halo_assets.py` does the same
transformation for image assets via `HALO_PX_LE`:

| board | `board.h` `HALO_PX` | passport `"px"` | asset generator env | image `px[]` memory order |
|---|---|---|---|---|
| `s3_amoled175` | `__builtin_bswap16(c)` (`board.h:7`) | absent | no `HALO_PX_LE` (default `swap565`) | high-byte-first display order |
| `s3_wt32sc01p` | `__builtin_bswap16(c)` (`board.h:15`) | absent | default `swap565` | high-byte-first |
| `s3_lcd4b` | identity (`board.h:7`) | `"le"` (`boards/lcd4b/board.json`) | `HALO_PX_LE=1` (`studio.py:1975`) | memory-order RGB565 |
| HiBy proposal | identity (recommended, port does 565→XRGB8888) | add `"px":"le"` if using studio | `HALO_PX_LE=1` | memory-order RGB565 |

If HiBy board.h uses `bswap16`, generate assets without `HALO_PX_LE`; whichever is chosen, all
assets and the core must agree. Fonts/masks are byte-oriented and independent of `HALO_PX`.
**[high for contract; medium for recommendation]**

---

## 6. Gaps / open questions

1. **`player_rect.h` has no regular-compact branch** (`player_rect.h:5-96`): square (480×480) and
   P4-tall (600×1024) are handled; the `#else` uses 1024×600 positions. A 360×480 compact rect port
   must add a compact media layout (and per-screen checks for `gallery_rect`/`settings_rect`/
   `radio_rect`/`device_rect` are already compact-aware). Affects which fonts are actually kept;
   needs visual device test. **[open, static fact high]**
2. **Actual free space in HiBy rootfs** (mtd4 UBI 64 MiB, `docs/re/k19-nand-ubi.md:42-46`) and
   whether HiBy binary is installed to rootfs vs /data is determined by `app/halo` build packaging
   (other work items); fonts are 0.2–1.4 MB `.rodata` in the binary, negligible vs 64 MiB but not
   measured against current rootfs usage. **[open]**
3. **HiBy-specific character set**: are localized UI strings required (stock has 12 languages)? If
   yes, bake needed chars/fallback fonts per string table (Nunito for Cyrillic supported; CJK not in
   PopkaStudio fonts); check missing-glyph warnings. **[open]**
4. **Image usage for HiBy**: whether any weather/album-art (`HaloImage`) is needed. Album covers on
   stock are decoded from files (`p31-theme-res`/`p45-file-browser`), not HaloImage; Halo has no
   runtime JPEG/PNG decoder in `lib/Halo` (only `HaloPixels` generated from GIF via
   `halo_pixels.py`). Cover art would need a separate decode/pre-scale path or pre-baked assets.
   **[open, inferred from absence of decoder in Halo core]**
5. **`gen_icons.py` standalone path writes into `tools/`** (`HERE`, lines 27, 369-380) and
   `halo_assets.py` writes previews / downloads fonts into PopkaStudio; a hermetic HiBy asset tool
   should copy the two scripts and `tools/fonts/` or patch `ROOT`/preview. **[high observation]**
6. **`halo_assets.py`/`gen_icons.py` dependency availability on build host**: requires Python 3,
   numpy, Pillow, optional `fontTools` (only for cmap/fallback detection; falls back to trusting
   Pillow if absent, `halo_assets.py:191-197`). Our repo has no vendored copies yet; proposal notes
   in `app/halo/proposal/halo-fonts-assets/` list the minimal files. **[high]**

---

## 7. Proposal artifacts

See `app/halo/proposal/halo-fonts-assets/` (clearly marked **proposal, unbuilt**):
- `README.md` — how to generate the HiBy asset `.cpp/.h` on the host without writing to
  PopkaStudio, byte-order choice, prune strategy.
- `halo.conf` — proposed 360×480 compact rect font set (Music + Radio + Settings + About + Gallery
  base; optional Battery lines commented) with the same names/sizes as the compact studio output so
  existing `*_rect.h` users resolve unchanged. No generated C++ is checked in (unbuilt).
