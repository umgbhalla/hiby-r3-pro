# Halo audit: anti-aliasing, blending, damage, text and scrolling (agent ui-halo-audit)

Labels: **measured** = host test on the development Mac, compiled from a scratch copy of the vendored code. **read** = seen in source. **inferred** = reasoning, not checked on the device. No device was used.

Halo paths are relative to `app/halo/vendor/Halo/src/`. This is local code, so there is no public URL to cite. The vendored copy has no licence file (`library.properties` names an author only); the project treats it as the owner's own code. Confirm that before redistributing it.

Times in ms use the measured framebuffer rate of about 8 MB/s (`docs/design/MEASURED-DISPLAY.md`), so 1000 px is about 0.5 ms. They cover the write only, not drawing or DMA. `mips-efficiency.md` argues that the rate may improve with a better copy loop; the ratios below would still hold.

## Summary

1. **Do not add MSAA.** Halo's shape edges are already closer to exact than 4x or 8x MSAA (measured).
2. **One primitive really is jagged: `halo_arc` when thick.** A two-line fix cuts its mean edge error from 0.228 to 0.016 (measured).
3. **Most "could look better" in text** comes from integer letter spacing without kerning, whole-pixel X placement, and blending without gamma.
4. **Flicker risk is in presenting, not in drawing.** Halo's two-buffer repair assumes strict alternation. With an irregular buffer order it showed stale pixels in 393 of 400 frames; a pending list per buffer showed none (measured).
5. **Smoothness is limited by bytes written.** In the list scenes only 20-47% of the marked pixels changed (measured). Compare with a RAM shadow before writing.
6. **Springs stutter at 40 fps**, because they advance in whole 1/60 s steps (measured).

Not known: which program the owner saw flicker and look jagged. `app/test/rdbg.c` and `app/player` do not use Halo's drawing code, so a Halo fix will not change them.

## 1. Anti-aliasing

### Shapes
Does well:
- Coverage comes from distance to the edge, one value per pixel: circle `halo_draw.cpp:134-160`, rounded rectangle `:163-214`, ring `:287-374` (read).
- Mean coverage error on circle edge pixels, against 32x32 samples (measured):

| method | r = 12 | r = 40 | worst |
|---|---|---|---|
| Halo | 0.014 | 0.014 | 0.047 |
| 4x4 grid (16 samples) | 0.022 | 0.024 | 0.104 |
| MSAA 8x | 0.048 | 0.046 | 0.188 |
| MSAA 4x | 0.068 | 0.068 | 0.267 |
| no AA | 0.201 | 0.202 | |

Would look jagged:
- **Thick arcs.** `halo_draw.cpp:437` uses `|d2 - r2| / 2r`, which is right only near the centre line. The error grows roughly as half-width squared over 2r, and `:433` then cuts the inner edge off at about half coverage. Measured mean / worst error, and after the fix:

| arc | now | fixed |
|---|---|---|
| r 30, width 10 | 0.228 / 0.500 | 0.016 / 0.044 |
| r 80, width 16 | 0.240 / 0.468 | 0.018 / 0.053 |
| r 80, width 10 | 0.116 / 0.212 | 0.017 / 0.050 |
| r 150, width 12 | 0.094 / 0.175 | 0.017 / 0.050 |
| r 20, width 4 | 0.076 / 0.166 | 0.019 / 0.062 |

  The zoomed render shows a stepped inner edge before and a smooth one after. `halo_ring` (`:362`) already does it correctly.
```c
const float ro = r + hw, ri = fmaxf(r - hw, 0.01f), ko = 0.5f / ro, ki = 0.5f / ri;   // before the loop (rename: ro is taken)
cov = fminf((ro * ro - d2) * ko, (d2 - ri * ri) * ki) + 0.5f;                          // replaces line 437
```
- **Partial ring without a track:** one-pixel errors up to 0.26 where the round end meets the ring (measured). Minor.
- **Lines thinner than 1 px or placed at half pixels:** a 1 px line becomes two half-bright rows; a 0.5 px rectangle gives up to 52% too much light (measured). Snap hairlines and dividers to whole pixels.
- **Clipping is a hard pixel edge** (`halo_ui.cpp:503-539`, `halo_nav.cpp:994-1011`, read). Fine for straight edges, stepped for anything curved. Use `clip_circle` (`halo_draw.cpp:495-522`) or draw the rounded edge as a shape.

### RGB565 edges
- The fill is dithered but the edge is not: `put()` at `halo_draw.cpp:61-64` writes the nearest level, `dith_span` at `:67-90` dithers (read). A 0x1C1C1E card has mean green level 7.00 inside and 7.55 on fully covered corner pixels, of 63 (measured). With contrast raised, the render shows this as a light rim. Use the dithered colour in `put()` too.
- Low-contrast edges have few steps: 0x2C2C2E over 0x1C1C1E gives only 7 distinct values, against 72 for white on black (measured). More samples cannot add steps. Dither the edge, or separate surfaces with more contrast.
- Neutral edges pick up a slight tint, at most 9 of 255 between red and green (measured).
- White differs between primitives: `halo_rect` gives 0xFFFF, rounded shapes give 0xFFDF (measured). Use one rule so they match when adjacent.
- Drawing in 565 loses nothing on this panel: the link itself is RGB565 (`docs/re/k02-ssd2805.md:129`, read).

### Text edges
- Masks have 16 levels. That is enough: rounding exact coverage to 4 bits costs 0.016-0.017 mean error (measured).
- Scaled text uses bilinear sampling of the 4-bit mask (`halo_draw.cpp:695-769`, read). Bake each resting size; scale only in motion.

### Image edges
- Images carry 4-bit alpha, so rounded covers can be smooth if the corner is baked into the alpha (read).
- Shrinking has no prefilter (`halo_draw.cpp:1026-1096`, read). One-pixel stripes that should average to a flat 31 gave 1..59 of 63 at scale 0.9 and 1..61 at 0.6 (measured). Covers would shimmer while scaling. Resize covers once, with a box or area filter, to each size used.
- Images are not dithered (read), so smooth gradients in covers can band. Dither once when the cover is converted to 565.

## 2. Blending and gamma

Does well:
- One multiply per pixel on spread 565 (`Halo.h:202-218`), and a 16-colour table over known solid backgrounds (`halo_draw.cpp:612-621`) (read).
- The dither pattern is tied to screen position, so a still area does not shimmer (read).

Problem: it blends stored colour values, not light. Light shown compared with true area, assuming a gamma 2.2 panel (measured by calculation; the real panel gamma is unknown):

| shape | white on black, now | black on white, now | white on black, linear | black on white, linear |
|---|---|---|---|---|
| ring, 1.5 px line | -27.6% | +24.8% | -3.6% | -0.2% |
| ring, 3 px line | -15.4% | +12.0% | -3.6% | -0.2% |
| disc r 4 | -13.0% | +10.2% | -3.4% | +0.1% |

The remaining -3.6% is about what the 62/63 white explains.

What I saw in the renders: linear 2.2 makes white text on black fuller and steadier, but makes 14 px black text on white too thin and uneven. A 1.5 setting is a mild version of both.

Change: remap coverage with a small table, chosen by polarity. Lift light-on-dark text; leave dark-on-light close to as it is. Apply it in `pix`, `make_lut` and `put` together, or the same text will change weight between paths. Tables are in `aa-raster.md`, section 3. Let the owner choose the strength on the device.

## 3. Damage tracking and two buffers

Does well:
- Each item hashes its state and marks its old and new bounds (`halo_ui.cpp:447-473`); each 16-row band keeps up to 4 column spans (`halo_spans.h:12-52`) (read).
- For ordinary movement of text, rectangles, circles, rings and arcs, a partial redraw matched a full redraw in all 3000 random frames per kind. With scaling, 1 pixel was wrong in 1 frame (measured).

Would flicker or leave marks:
- **Very slow movement.** The hash rounds position to 1/16 px but drawing uses the exact value. A smaller move marks nothing, and a later partial redraw then draws part of the item at its new place. Measured: 1901 of 2000 frames had wrong pixels; with positions snapped to 1/16 px before commit, none. This is a stress case with overlapping items, but slow drifts and spring tails do it.
- **Letters that overhang.** Bounds use the advance width plus 2 px. An italic serif at 28 px stuck out 5 px and left marks in 36 of 3000 frames (measured). Upright Montserrat mostly fits. Compute bounds from ink.
- **Buffer repair.** `ports/p4_lcd7/halo_p4_frame.cpp:366-387` redraws this frame's damage plus the last frame's. That is right only if buffers strictly alternate. Our kernel hands out the lowest free buffer (`docs/re/k01-lcdc.md:437-466`, read). Simulated stale frames of 400 (measured):

| method | always 0 | alternates | irregular |
|---|---|---|---|
| this frame's damage only | 0 | 399 | 399 |
| plus last frame (P4 port) | 0 | 0 | 393 |
| pending list per buffer | 0 | 0 | 0 |

- **Buffer 1 offset.** The second buffer starts at 692,224 bytes, not 691,200 (`docs/re/k01-lcdc.md:31-33`). The wrong offset shifts that buffer's image by 256 px. Details and the present loop are in `damage-present.md`.

### Marked pixels compared with changed pixels (measured)
Averages per frame, one buffer, with `halo_subpixel` on:

| scene | marked | changed | share |
|---|---|---|---|
| plain rows on black, 4 px a frame | 41.3 ms | 15.0 ms | 36% |
| cards 0x1C1C1E, 1 px a frame | 79.4 ms | 16.1 ms | 20% |
| cards 0x1C1C1E, 4 px a frame | 82.2 ms | 26.3 ms | 32% |
| cards 0x1C1C1E, 12 px a frame | 82.8 ms | 39.1 ms | 47% |
| page slide with a 220 px cover | 31.8 ms | 25.2 ms | 79% |
| scrolling title, 1 px a frame | 8.6 ms | 1.2 ms | 14% |
| now playing, one-second tick | 2.9 ms | 0.1 ms | 2% |

Limits:
- A list frame splits into about 2300-8300 separate runs. The cost of many short runs was not measured, so join runs across small gaps and tune the gap on the device.
- If buffers alternate, the comparison is with a picture two frames old, so more pixels change.
- The cover images are synthetic. Real covers will differ.

Design consequence: plain rows on black mark about half as much as cards, and after comparison write 15 ms against 26 ms at 4 px a frame. Dithered card colours are part of the cost, because the pattern stays on the screen while the card moves. Colours that are exact 565 levels avoid that (inferred).

### What to change
1. Draw bands into a cached 565 shadow. Never draw straight into the framebuffer.
2. Keep `HaloSpans pending[2][30]`. Add each frame's damage to both; copy and clear only the list of the buffer that GET returned. Start both as full screen, and reset them after wake.
3. Compare before writing, using a cached copy of what each buffer holds (345,600 bytes per copy in 565).
4. One GET and one START per frame. Never present an erase and its redraw separately.
5. Convert to XRGB8888 and rotate 180 degrees in that same copy.
6. Retune `HALO_SPAN_GAP` (48 px, `halo_spans.h:14`). It was chosen for another bus.

## 4. Text layout

Does well: fast lookup, ellipsis (`halo_draw.cpp:839-861`), vertical subpixel movement within 0.009 px (measured).

Needs work:
- **Spacing.** Advances are whole pixels and there is no kerning (`Halo.h:262-281`, `halo_draw.cpp:829-836`, `:897`, read). Compared with kerned layout (measured, Montserrat Medium): "AVATAR Wave To You" at 20 px is 224 px wide instead of 215.3; "Everything In Its Right Place" at 14 px is 206 instead of 201.9. Typical mixed-case titles are off by 1-3 px.
- **X is always rounded**, even with `halo_subpixel` (`:773-781`, `:887`, read).
- **Change:** store advances and kerning in 1/64 px and bake 4 horizontal phases of each Latin glyph. Do both together; `fonts-text.md` found that fractional advances with whole-pixel glyphs give uneven gaps. Give digits equal widths for times.
- **Limits** (read): at most 64 glyphs per string (`:871-904`). `utf8_next` (`:795-808`) does not check continuation bytes, so a cut-off tag can read past the end of the string. Clean tags before they reach Halo. This is a memory-safety bug, not only a visual one.

## 5. Scrolling and movement

Does well: the list follows the finger 1:1, with rubber ends and a smooth fling (`halo_list.cpp`, read).

Would wobble or stutter:
- **Parts of a row move out of step.** Shapes follow fractional positions within 0.009 px. Text and images round to whole pixels in X, and images in Y as well, even with `halo_subpixel` (measured: -0.44 to +0.5 px). Text in Y rounds too unless the flag is on, and a source search shows that only navigation and `halo_roll` set it; the list does not. So a cover and its label can move against their card by up to about 1 px.
  - Change: round the list offset to a whole pixel once and place the whole row from it. Rows stay sharp and more pixels stay equal. Very slow movement will then step by 1 px (inferred to be acceptable; check by eye).
- **Sideways page slide.** `halo_nav.cpp:819` turns on `halo_subpixel` to stop letters trembling, but the slide is horizontal and the flag only helps vertically. Use whole-pixel offsets, or the 4 glyph phases.
- **Flag drop.** Turning `halo_subpixel` off does not mark the text as changed: 0 px were redrawn while 640 px differed from a fresh frame (measured). Navigation covers this with a full redraw after each transition (`halo_nav.cpp:839`, read). Put the flag in the text item's hash instead.
- **Full redraws.** That settle frame, and every frame of the grow transition (`halo_nav.cpp:804`), mark the whole screen: 86 ms of writing if not compared. Do not use the grow transition here. Comparison makes the settle frame cheap to write.
- **Springs.** `halo_spring_run` (`halo_ui.cpp:19-29`) rounds each frame to whole 1/60 s steps. At 40 fps with 0.8 ms of jitter it mixes 1-step and 2-step frames (24 and 16 of 40) and is up to 20% of the path away from the true curve; at 40.6 fps, 25% (measured). That looks like uneven speed.
  - Change: build the matrix for the real frame time. That matched the exact curve (error 0.000%, measured). Cache it while the frame time is unchanged, or hold a steady 30 fps, where the present code is within 0.4%.
- **Edge shrink.** `halo_list.cpp:58` sets `edge = 0.6`, which scales rows near the ends. Set it to 1 on this rectangular screen: scaled text is softer and changes more pixels.

## 6. Order of work

| # | Change | Where | Gain |
|---|---|---|---|
| 1 | Shadow, pending list per buffer, correct offset, one present a frame | Linux port | removes the known causes of stale or shifted frames |
| 2 | Compare before writing | Linux port | 53-80% fewer pixels written in the list scenes |
| 3 | Whole-pixel list and page offsets | `halo_list.cpp`, `halo_nav.cpp` | stops wobble |
| 4 | Spring matrix from real frame time | `halo_ui.cpp` | even speed at 40 fps |
| 5 | Arc fix | `halo_draw.cpp:437` | removes the jagged arc edge |
| 6 | Coverage table for light text | `halo_draw.cpp` | fuller text on black |
| 7 | Kerning, fractional advances, 4 phases | asset tool, `halo_text` | better spacing |
| 8 | Snap positions to 1/16 px at commit; ink bounds; flag in the hash | `halo_ui.cpp` | no marks left behind |
| 9 | Dithered edge colour; one white | `halo_draw.cpp:61` | no light rim |
| 10 | Prefiltered, dithered covers; valid UTF-8 | loader | no shimmer, no overread |

Only the arc fix, position snapping, the per-frame spring matrix and the per-buffer pending list were tested here, all in scratch code. Linear blending was tested as an experiment, not as the proposed table. Nothing in the repository's code was changed.

## 7. Check on the device
1. Which program showed the flicker and jagged edges?
2. The GET index sequence, starting from `idx = -1`. `fbtest` starts at 0, so its result cannot separate "returned 0" from "wrote nothing".
3. Cost of comparing and of many short writes, to set the gap for joining runs.
4. Panel gamma: show the same text at 1.0, 1.4 and 1.8.
5. Draw time per band on the X1000E. Nothing here measures CPU time on the device.

## Evidence
Tests `t1.cpp` to `t8.cpp`, `port.h` and the renders in `out/` are in `/private/tmp/claude-501/s/856056528683/scratchpad/claude/uiwf/ui-halo-audit/` (temporary). Renders viewed: `scene_cmp.png` (now and gamma 2.2), `scene_cmp2.png` (now and 1.5 with dithered edges), `arc.png` (before and after), `rim.png`, `suby.png`, `ring.png`, `lists.png`. Test font: Montserrat Medium (OFL); the italic case used a system font, for testing only. No outside repository was used for this report.
