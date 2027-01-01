# Embedded software UI renderers: what to take into Halo on the R3 Pro

Static source reading only. Nothing was built, run or benchmarked. The only timing numbers used are the ones already in `docs/design/MEASURED-DISPLAY.md` (about 8 MB/s into fb, 86 ms full copy, about 40 fps DMA ceiling). Repos were cloned shallow on 2027-01-01 and links are pinned to those commits. "Read" = seen in source. "Infer" = my conclusion.

## Licences

| repo | licence | use |
|---|---|---|
| slint-ui/slint | GPL-3.0-only OR Slint royalty-free (excludes embedded) OR commercial (file headers, LICENSE.md) | ideas only, never copy |
| lvgl/lvgl | MIT | ideas (not a base) |
| juj/fbcp-ili9341 | MIT | code reusable |
| rxi/lite, rxi/microui | MIT | reusable |
| Immediate-Mode-UI/Nuklear | MIT or public domain | reusable |
| embedded-graphics | MIT OR Apache-2.0 | reusable (Rust) |
| Bodmer/TFT_eSPI | FreeBSD for original code; MIT and BSD parts (license.txt) | reusable with notices |
| lovyan03/LovyanGFX | BSD-style with MIT/BSD parts (license.txt) | reusable with notices |

## Halo today (read in the vendored copy)

- Per damaged span: memset black, call `draw()` for the whole scene, `band_out` (`app/halo/halo_web_ref.cpp:149-175`). No test for "something opaque hides what is below".
- Shapes already use analytic coverage with solid interior fill (`vendor/Halo/src/halo_draw.cpp:175-214`).
- Text: origin rounded to a whole pixel (`halo_draw.cpp:887`), pen advances by integer `g->adv` (`halo_draw.cpp:897`). Vertical subpixel exists (`mask_suby`), horizontal does not.
- Glyphs and icons are prebaked 4-bit masks, so a runtime glyph cache is not needed.
- Text and masks over a known solid colour use a 16-entry LUT instead of blending (`halo_ui.cpp:481`).
- Items hash their state and damage old and new bounds (`halo_ui.cpp:461-473`).

## Findings, strongest first

### 1. Diff the finished span against a RAM shadow; write only changed pixel runs (high)
Read: fbcp-ili9341 compares the new and previous framebuffers, builds per-scanline spans, absorbs short unchanged gaps into a span (threshold tuned to the bus cost), and copies the sent pixels into the previous-frame buffer. [juj/fbcp-ili9341 diff.cpp:361](https://github.com/juj/fbcp-ili9341/blob/d0ebacf7c1f30b19b50997ebb67ba4f70ab95368/diff.cpp#L361), merge threshold [juj/fbcp-ili9341 diff.cpp:420](https://github.com/juj/fbcp-ili9341/blob/d0ebacf7c1f30b19b50997ebb67ba4f70ab95368/diff.cpp#L420), [juj/fbcp-ili9341 diff.h:27-33](https://github.com/juj/fbcp-ili9341/blob/d0ebacf7c1f30b19b50997ebb67ba4f70ab95368/diff.h#L27-L33), previous-frame update [juj/fbcp-ili9341 fbcp-ili9341.cpp:516](https://github.com/juj/fbcp-ili9341/blob/d0ebacf7c1f30b19b50997ebb67ba4f70ab95368/fbcp-ili9341.cpp#L516).
Infer: on this device fb writes are the limit, so comparing RGB565 in cached RAM before converting to XRGB8888 should cut written bytes whenever damage boxes are larger than the real change (moving text in a wide row, progress bar, list scroll over black). It does nothing for a change where every pixel differs. The gain is unmeasured.
Apply: in `band_out`, compare each row with the shadow 32 bits at a time, write the first..last differing run (later: several runs), update the shadow. The shadow costs 360x480x2 = 345,600 bytes. Never read the uncached fb to compare.

### 2. With two fb buffers, carry damage over to the other buffer (high)
Read: LVGL keeps a list of areas drawn last frame, subtracts what this frame redraws, and copies the remainder from the on-screen to the off-screen buffer before rendering. [lvgl/lvgl src/core/lv_refr.c:576-686](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/core/lv_refr.c#L576-L686) (called at [lvgl/lvgl src/core/lv_refr.c:397-399](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/core/lv_refr.c#L397-L399)).
Infer: any damage-only write into a buffer that missed an earlier frame shows stale pixels, which looks like flicker. The measured kernel always returned index 0 with one frame in flight, so this may not be the cause of the owner's flicker. `render-model.md` §11 already proposes per-buffer pending lists; keep that, and copy from the RAM shadow, not fb to fb. With finding 1, keep one pending rect set per kernel buffer.

### 3. Place glyphs at quarter-pixel horizontal positions (high, fonts)
Read: Slint rasterises each glyph into one of 4 horizontal subpixel bins, and its comment says snapping the pen to whole pixels makes spacing visibly uneven. [slint-ui/slint internal/renderers/software/fonts/vectorfont.rs:25-31](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/renderers/software/fonts/vectorfont.rs#L25-L31).
Apply: bake advances in fixed point (for example 1/64 px) in the asset tool, and for UI text sizes bake 4 phase variants of each 4-bit mask (about 4x glyph bytes; ASCII at a few sizes is small; CJK should stay at 1 phase). Infer: this is the cheapest visible font improvement. Gamma and hinting belong to the AA and fonts angles.

### 4. Keep analytic coverage; do not add MSAA (high)
Read: Slint computes edge coverage from the arc tangent per line and touches only partial pixels; TFT_eSPI uses distance-to-shape alpha with early row termination and solid runs; LovyanGFX blends only the fringe pixels and fills the rest. [slint-ui/slint internal/renderers/software/draw_functions.rs:470-545](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/renderers/software/draw_functions.rs#L470-L545), [Bodmer/TFT_eSPI TFT_eSPI.cpp:4476-4560](https://github.com/Bodmer/TFT_eSPI/blob/16e37595040eac69cd628e4bffb56fc30cad6299/TFT_eSPI.cpp#L4476-L4560), [lovyan03/LovyanGFX src/lgfx/v1/LGFXBase.cpp:1158-1210](https://github.com/lovyan03/LovyanGFX/blob/a22ee9ff4afc77bc2622d3681c8de44e137ffde9/src/lgfx/v1/LGFXBase.cpp#L1158-L1210).
Infer: coverage AA already gives more edge levels than 4x MSAA and costs only the fringe. Halo does this for shapes, so remaining jaggies need a specific repro: which screen, which primitive. Candidates are 565 edge quantisation (edges use nearest level while fills are dithered, `halo_draw.cpp` header and `paint()`), blending without gamma, or the separate `app/test/rdbg.c`, which is not Halo.

### 5. Skip hidden layers when one opaque shape covers the span (medium)
Read: Slint finds the frontmost opaque item covering a line range and draws from it upward, skipping background and everything below; LVGL searches for the top object that fully covers the area. [slint-ui/slint internal/renderers/software/lib.rs:1402-1418](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/renderers/software/lib.rs#L1402-L1418), [slint-ui/slint internal/renderers/software/scene.rs:272](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/renderers/software/scene.rs#L272), [lvgl/lvgl src/core/lv_refr.c:437-470](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/core/lv_refr.c#L437-L470).
Infer: Halo is immediate mode, so it needs a hint, for example `bool halo_covers(x0,y0,x1,y1)` that lets the sketch skip the page under an opaque sheet, and lets the port skip the memset. This saves CPU only, not fb writes, so measure draw time first.

### 6. Retune span merging for fb cost (medium)
Read: LVGL joins two dirty areas only if the union is smaller than the sum; Slint keeps at most 3 rects and merges the pair that grows least. [lvgl/lvgl src/core/lv_refr.c:528-570](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/core/lv_refr.c#L528-L570), [slint-ui/slint internal/core/partial_renderer.rs:273-315](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/core/partial_renderer.rs#L273-L315).
Infer: Halo's 48 px gap was chosen for another bus. Here a 48 px by 16 row gap is 48x16x4 = 3,072 fb bytes, about 0.4 ms at 8 MB/s, against the cost of one more full `draw()` pass on a 1 GHz single core. With finding 1 the fb cost of a wide span disappears, so fewer spans (`HALO_SPANS` 1 or 2) may win. Measure both.

### 7. Keep 16-row bands with retained pixels; no line renderer, no command-buffer rewrite (medium, avoid)
Read: Slint renders line by line from a sorted retained scene; LVGL's partial mode cuts each dirty area into buffer-height strips ([lvgl/lvgl src/core/lv_refr.c:723-757](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/core/lv_refr.c#L723-L757)). rxi/lite hashes draw commands into a cell grid, Nuklear suggests memcmp of the whole command buffer, Nuklear rawfb clears the whole screen when asked, and microui only clips and emits commands. [rxi/lite src/rencache.c:202-232](https://github.com/rxi/lite/blob/38bd9b3326c02e43f244623f97a622b11f074415/src/rencache.c#L202-L232), [Immediate-Mode-UI/Nuklear nuklear.h:1135-1165](https://github.com/Immediate-Mode-UI/Nuklear/blob/b61721ef8eb4ea3991100a4b48a5fc1399931eae/nuklear.h#L1135-L1165), [Immediate-Mode-UI/Nuklear demo/rawfb/nuklear_rawfb.h:1033-1043](https://github.com/Immediate-Mode-UI/Nuklear/blob/b61721ef8eb4ea3991100a4b48a5fc1399931eae/demo/rawfb/nuklear_rawfb.h#L1033-L1043), [rxi/microui src/microui.c:266](https://github.com/rxi/microui/blob/0850aba860959c3e75fb3e97120ca92957f9d057/src/microui.c#L266).
Infer: line rendering exists to save RAM that we have (64 MB). Halo's per-item hash plus a pixel diff covers what command hashing would give. Do not copy the full-clear pattern.

### 8. Cache or prebake shadows (medium)
Read: LVGL computes one blurred corner and reuses it while size and radius match; Slint evaluates a Gaussian analytically per line, with no texture. [lvgl/lvgl src/draw/sw/lv_draw_sw_box_shadow.c:98-125](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/draw/sw/lv_draw_sw_box_shadow.c#L98-L125), [slint-ui/slint internal/renderers/software/box_shadow.rs:1-5](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/renderers/software/box_shadow.rs#L1-L5), [slint-ui/slint internal/renderers/software/box_shadow.rs:530-600](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/renderers/software/box_shadow.rs#L530-L600).
Apply: Halo's primitive list (`docs/halo-port/draw-primitives.md`) has no shadow. If the design needs one, prebake a 9-patch A4 corner and edge mask per (radius, blur) and draw with `halo_mask`. Use the shadow sparingly: it enlarges damage boxes.

### 9. Batch opaque and empty runs in glyph and image blits (low to medium)
Read: TFT_eSPI collects runs of background and full-coverage pixels into line fills and blends only partial ones. [Bodmer/TFT_eSPI Extensions/Smooth_font.cpp:480-500](https://github.com/Bodmer/TFT_eSPI/blob/16e37595040eac69cd628e4bffb56fc30cad6299/Extensions/Smooth_font.cpp#L480-L500).
Apply: Halo's `mask_1x_t` already trims by `ext` and skips zero, but handles set pixels one at a time. Profile before changing; glyph strokes are short.

### 10. Do the 180 degree rotation inside the final convert, writing fb addresses in ascending order (medium)
Read: LVGL's fbdev driver rotates in software into a temporary buffer and then memcpys it; Slint applies rotation while building raster commands. [lvgl/lvgl src/drivers/display/fb/lv_linux_fbdev.c:385-397](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/drivers/display/fb/lv_linux_fbdev.c#L385-L397), [lvgl/lvgl src/drivers/display/fb/lv_linux_fbdev.c:464-513](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/drivers/display/fb/lv_linux_fbdev.c#L464-L513), [slint-ui/slint internal/renderers/software/lib.rs:117-200](https://github.com/slint-ui/slint/blob/7fe9d64d731f5fd24e2cb570358d9eea992aa238/internal/renderers/software/lib.rs#L117-L200).
Apply: one pass, no temporary: destination ascending, RGB565 source reversed, aligned 32-bit stores (try 64-bit FPU stores). Infer: ascending writes are the friendly case for write buffers; whether the mapping is uncached or write-combined is not known.

## Considered and not adopted
- TFT_eSPI sprites and LovyanGFX's framebuffer panel: an off-screen copy with one bounding box of modifications ([lovyan03/LovyanGFX src/lgfx/v1/panel/Panel_FrameBufferBase.inl:156-199](https://github.com/lovyan03/LovyanGFX/blob/a22ee9ff4afc77bc2622d3681c8de44e137ffde9/src/lgfx/v1/panel/Panel_FrameBufferBase.inl#L156-L199)). Weaker than Halo's per-band spans.
- embedded-graphics: useful API shape (`fill_solid`, `fill_contiguous` so a target can do runs: [embedded-graphics/embedded-graphics core/src/draw_target/mod.rs:388-415](https://github.com/embedded-graphics/embedded-graphics/blob/91f2fa1ac8712c24b6f01550ea507ada62a608d9/core/src/draw_target/mod.rs#L388-L415)); nothing faster than Halo's span fills.
- LVGL as a base: excluded by the brief. Slint code: licence.

## Open questions
1. Can the fb be mapped write-combined, or can DMA memory be used? This could matter more than any renderer change (kernel side, not studied here).
2. How long does `draw()` take per span on the X1000E? Findings 5 and 6 depend on it.
3. How much do diffed runs save on real screens? Log bytes damaged against bytes differing.
4. Is the reported flicker in Halo or in `app/test/rdbg.c`? Does GET_EMPTY_BUF ever return index 1?
5. Does the asset tool keep fractional advances and hinting control?
