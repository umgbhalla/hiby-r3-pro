# Draw budget: how much depth this chip can show at 60 frames/s

Date 2027-01-02. Nothing here was run on the player. Labels:
**measured** = on the player, from `MEASURED-DISPLAY.md`. **counted** = our device code run in an emulator that counts
instructions. **model** = counted numbers turned into milliseconds (section 2). **seen** = read in source. **inferred** = reasoning.

## 1. Answer

- Glass icons, soft shadows, a wallpaper, glossy bars and text shadows all fit. Every one must be **ready-made pixels**.
- A test Home page with a still wallpaper and six glass icons costs 1.2 to 1.3 million instructions per frame to draw while it
  slides. Today's flat Home costs 1.7 million (counted). It looks far better and draws for less.
- Drawing is no longer the limit. **Sending changed pixels to the screen is: 7.9 ms for a full screen** (measured). Section 6
  shows how to cut about 2.8 ms of it on the Home slide.
- Blending a pixel costs about 13 times as much as copying one. So: solid inside, soft only at edges and in shadows.
- Never live: blur, a dark veil over a whole page, scaled photos, a cross-fade of two pages on top of other work.
- **Biggest risk to smooth motion with 24/96 FLAC is not decoding speed but its rhythm**: see section 7.

```text
One frame, 16.7 ms: Home slide, still wallpaper, worst frame (model)

0        3.2     5.0              12.9    14.5   16.7 ms
|--draw--|compare|----send--------|-audio-|-free-|
 wallpaper what    172,800 pixels  FLAC     2.2 ms
 + icons   changed at 46 ns each   24/96+EQ
```

## 2. How the numbers were made

The real port, Halo and `hiby_display.c` were built for the player's CPU and run in `qemu-system-mipsel` with a counter. Four
scenes of `halobench` were also measured on the player, which gives the exchange rate:

| Scene | counted, draw | measured, draw | ns per instruction |
|---|---|---|---|
| Song list, full redraw | 1.54 M | 2.79 ms | 1.81 |
| Now playing, full redraw | 1.98 M | 3.26 ms | 1.64 |
| List to now playing | 2.01 M | 3.48 ms | 1.73 |
| Bar and time only | 0.12 M | 0.37 ms | 2.97 (too small to trust) |

Model used below:

- draw = 1.75 ns per instruction + 2.2 ns per byte of art read from main memory (the second figure is fitted, rough);
- compare = about 2.6 ns per instruction, 1.6 to 2.1 ms for a full screen;
- send = 46 ns per pixel written.

Expect plus or minus 20 %. The model gives 2.6 to 8.8 ms of drawing for today's full pages; the player shows 5 to 7.5 ms for a
page slide, so it lands in the right place.

Today's port, counted:

| Screen today | draw, full redraw | model |
|---|---|---|
| Home | 1.50 M | 2.6 ms |
| Songs | 3.12 M | 5.5 ms |
| Settings | 3.33 M | 5.8 ms |
| Now Playing | 4.38 M | 7.7 ms |
| Albums | 4.78 M | 8.4 ms |
| Back swipe over Albums, worst frame | 5.14 M | 9.0 ms, about 14.5 ms with compare and send |

## 3. Cost of each effect

| Effect | instructions per pixel | full screen, model |
|---|---|---|
| Solid fill | 0.9 | 0.3 ms |
| Vertical gradient with 4x4 pattern | 1.0 | 0.3 ms |
| Copy, source and target line up | 1.5 | 0.5 ms + 0.8 ms reading |
| Copy, shifted by an odd number of pixels | 3.3 | 1.0 ms + 0.8 ms reading |
| Darken to half, two pixels at once, no multiply | 2.4 | 0.7 ms |
| Scaled copy, nearest pixel | 8 | 2.4 ms + 0.8 ms reading |
| Shadow pixel (black + alpha) | 16 | 4.9 ms |
| Veil, one alpha for all | 16 | 4.9 ms |
| Soft picture pixel, colour already multiplied | 20 | 6.1 ms |
| Soft picture pixel, plain colour + 5-bit alpha | 23 | 7.0 ms |
| Letter and shadow in one mask, over a picture | 23 per box pixel | - |
| Cross-fade of two pages | 29 | 8.8 ms + 1.5 ms reading |
| Plain 565 + A8, three multiplies and divisions | 55 | 16.6 ms |
| **Halo today:** `halo_image` 1:1, solid pixels | 20 | 6.1 ms |
| **Halo today:** `halo_image` 1:1, soft pixels | 57 | 17 ms |
| **Halo today:** `halo_image` scaled | 131 | 40 ms |
| **Halo today:** veil (`halo_rrect`, alpha 0.5) | 20 to 25 | 6 to 7.6 ms |

Whole objects:

| Object | instructions | model |
|---|---|---|
| Glass icon with shadow and label, 128 x 148 | 0.13 to 0.14 M | 0.3 ms |
| The same icon with `ui2_pic_draw` as it was at 04:05 today | 0.26 M | 0.5 ms |
| Panel with soft shadow, 9 pieces, 320 x 229 | 0.28 M | 0.5 ms |
| Title, 210 px wide, no shadow, on a known colour | 0.055 M | 0.1 ms |
| The same title drawn twice for a hard 1 px shadow | 0.19 M | 0.34 ms |
| The same title with a soft shadow in one mask | 0.11 M | 0.2 ms |
| The same title scaled by 1.05 | 0.27 M | 0.5 ms |

A text shadow is nearly free. A soft one in a single mask is cheaper than a hard one made by drawing twice.

## 4. Whole frames

Draw / compare / send, in ms, model. "Mean" and "worst" are over one slide.

| Design | draw | compare | send | total |
|---|---|---|---|---|
| Home: still wallpaper, icons slide, mean | 3.4 | 1.7 | 6.2 | **11.3** |
| the same, worst frame | 3.2 | 1.8 | 7.9 | **12.9** |
| Two whole pages kept as pictures and shifted, mean | 1.8 | 1.9 | 5.4 | **9.1** |
| the same, worst frame | 1.8 | 1.6 | 7.9 | **11.3** |
| List, each row kept as a picture, mean | 1.2 | 1.9 | 3.6 | **6.7** |
| List, drawn live with glossy bar and sharp text | 1.4 | 2.1 | up to 4.8 | **8.3** |
| Dialog over a page darkened beforehand, first frame | 1.9 | 1.6 | 7.9 | **11.4** |
| Page under a live 50 % veil | 5.5 | 2.1 | 7.9 | **15.5** too much |
| Whole kept page, scaled (opening zoom) | 3.2 | 1.6 | 7.9 | **12.7** |

The still wallpaper is not what makes Home dear: it costs about 1 ms. Both Home designs are safe.

## 5. Banding and the best pattern

The panel takes RGB565 (seen: `docs/re/k02-ssd2805.md`), so better art formats cannot help. Colour error after a light blur that
stands in for the eye (host model, CIELAB, mean / worst 1 %; about 1 is just visible):

| Gradient | cut off | nearest | 2x2 | **4x4** | 8x8 | blue noise | error diffusion |
|---|---|---|---|---|---|---|---|
| Light title bar | 2.2 / 4.0 | 1.3 / 2.5 | 0.3 / 0.6 | **0.3 / 0.7** | 0.3 / 0.7 | 0.4 / 0.8 | 0.3 / 0.7 |
| Dark wallpaper | 2.5 / 4.5 | 1.6 / 3.3 | 0.3 / 0.8 | **0.3 / 0.8** | 0.3 / 0.8 | 0.4 / 0.9 | 0.3 / 0.7 |
| Navy panel | 2.4 / 4.4 | 1.6 / 3.3 | 0.5 / 1.3 | **0.4 / 1.1** | 0.5 / 1.1 | 0.5 / 1.3 | 0.5 / 1.2 |

- **Use the 4x4 pattern Halo already has.** Others are no better by a visible amount. A row then repeats every 4 pixels, which is why
  a gradient costs the same as a solid fill.
- **Every picture must get the pattern when it is packed.** `halo_assets.py` (`do_image`, line 331) only rounds. That gives
  stripes, and they look green and pink.
- Shadow alpha needs only 32 levels, and the pattern does not help there: error 0.58 rounded, 0.59 with pattern.
- Halo treats near-greys as one channel (`halo_draw.cpp:44`). Right for flat true greys. On a cool grey gradient it turns the bar
  slightly pink (error 2.1 against 0.3). Gradients and art should not use it.
- Put the pattern on **once**. A page with the pattern that is darkened again by dropping bits goes blotchy green in the dark
  greys (seen in our own test picture). Darken with a pattern too, or darken the 24-bit source.
- Nobody has looked at any of this on the panel.

## 6. What the port needs

Most important first. `ui/ui2_draw.*` (another agent, being written now) already has parts of 1, 3, 4 and 5.

1. **Picture made of runs.** Each row is a list of: skip, copy, blend, shadow. Copy runs use whole words; clipping to the band
   must not read skipped pixels. Blend with **one** multiply, not three:

```c
#define M 0x07E0F81Fu                                   /* green high, red and blue low, gaps between */
static inline uint32_t spread(uint32_t c) { return (c | c << 16) & M; }
/* src already multiplied by its alpha; k = 32 - alpha, 0..32 */
uint32_t t = ((spread(*d) * k + 0x02008010u) >> 5) & M;  *d = (uint16_t)(t | t >> 16) + src;
```

   Keep the alpha at 5 bits here: with more, red spills into blue. The packer must round `src` down so the sum cannot overflow.
2. **Send only what changed inside a row.** `hiby_display.c` keeps one run per row, first to last change. With a still wallpaper
   the gaps between icons are sent too. Counted on two slide frames: 133,000 to 145,000 pixels sent, 82,000 if marked in
   groups of 8 (45 bits per row and buffer). Correction by a second count over whole slides: 135,792 down to 114,632 pixels
   at 30 px per frame, **1.0 ms**; 135,296 down to 86,128 at 10 px per frame, **2.3 ms**. The first figure here, 2.8 ms, was too high.
3. **Background layer.** `render_bands()` clears each band to black first. Give it a 360 x 480 picture or a gradient to put there
   instead, so nothing is written twice.
4. **Gradient rectangle**, 4x4 pattern, optional round corners.
5. **Panel of 9 pieces** with its shadow. Corner pieces hold only shadow and rim; the inside comes from the row gradient. Baking
   the inside into the corners left a visible step in our test.
6. **Kept pages.** Draw a page once into a 345,600-byte buffer with the normal band code, then shift it. Used for push, back
   swipe and dialogs. `hiby_display_band()` can take a pointer straight into that buffer, no band in between: saves up to 1 ms.
   Live parts (time, bar) are drawn on top or stand still during the move.
7. **Kept list rows**: a ring of about 10 row pictures; one new row is drawn when it scrolls in.
8. **Letters with shadow in one mask**: 4 bits letter, 4 bits shadow, and a table of 256 ready colours per text colour. Fixed labels
   (Home) are baked into the icon picture.
9. **Fast path in `halo_image`** for solid pixels at scale 1: 20 down to 1.5 instructions per pixel. Cover art should be stored at
   its exact size, never scaled while moving.
10. **Own copy loop** in `hiby_display_band()`. The toolchain's `memcpy` takes 3.0 instructions per pixel, ours 1.5.
11. **Darkened copy of a page** for dialogs, made while the finger is still down or spread over 2 or 3 frames.
12. **Packer**: PNG to runs, 4x4 pattern, colour multiplied by alpha, compressed. Shadow gaps of up to 6 clear pixels stay one run.
13. Warm up at start: the first light text builds a table for about 0.9 M instructions (1.5 ms), and art must be read into memory
    once before the first slide.

Rules for the designer: whole-pixel positions for pictures; shadows up to about 14 px wide; the damage box includes the
shadow; do not put a soft picture on top of another soft picture over large areas.

## 7. While a 24/96 FLAC plays

Counted with our decoder on two made-up 4 s files: 26.7 to 29.2 M instructions per second of 24/96 music, 11.5 M for 16/44.1. Ten
EQ bands add about 25 M at 96 kHz. Together about 95 ms per second, or **1.6 ms per frame** (model). Card reading and the kernel's
audio work are not in this.

**The problem (seen in source, effect inferred).** The decode thread sleeps until half of its ring is empty, then fills it in one
go: 131,072 frames, about 40 M instructions, about 70 ms, at a higher priority than the UI (nice -10, `engine.c`,
`d_space()`). That would delay 4 to 5 frames every 1.4 s, whatever the design. At 192 kHz it would be twice as often.

**Fix (proposed).** While the screen is lit, top up in pieces of at most 4096 frames: 2.2 ms of work every 43 ms. Keep the big
bursts for when the screen is off; they save battery.

With that fix:

| Design | with audio | verdict |
|---|---|---|
| Kept pages, kept rows | 8 to 13 ms | **safe** |
| Still wallpaper, icons slide, today's sending | up to 14.5 ms, 2.2 ms free | works, thin |
| the same with item 2 of section 6 | about 12 to 13.5 ms | works, 3 ms free |
| Opening zoom from a kept page | 14.3 ms | works, thin; keep it short |
| Live veil, live scaling of photos, today's Albums | 17 ms and more | **drops frames** |

## 8. Memory and storage

| Art | in RAM | compressed (zlib) |
|---|---|---|
| Wallpaper, full screen, soft gradient | 346 KB | 14 KB |
| Photo wallpaper | 346 KB | up to about 300 KB (inferred) |
| One glass icon with shadow and label | 26 KB (57 KB as plain 565 + A8) | 10 KB |
| 12 icons | 315 KB | 125 KB |
| Two kept pages + one dark copy | 1,037 KB | none |
| 10 kept rows, 360 x 64 | 461 KB | none |
| Four corners of a panel | 5 KB | small |
| Cover 240 x 240 | 115 KB | none |
| **Sum with one wallpaper** | **about 2.3 MB** | **under 0.5 MB** |

That fits easily in the free space given for this job (28 MB RAM, 6 MB flash; not checked here).

## 9. Tricks in the owner's renderer

Read only, from PopkaStudio. Paths: H = `lib/Halo/src/`, W = `firmware/PopkaWatch/`, T = `tools/`.

| Trick | Where | Use here |
|---|---|---|
| Faces are drawn once into pictures when a switch starts, then only moved and scaled. Live it ran at 38 fps | W`face.h:1126-1185` | kept pages |
| Illustrations as palette + runs, decoded per band; 6 to 16 KB instead of 424 KB | T`scene_pack.py`, W`scene.h:68` | run pictures |
| 4x supersampling, averaged in linear light | T`scene_pack.py:33` | our packer |
| 4x4 pattern as two ready words per row | H`halo_draw.cpp:67` | gradients |
| Three channels with one multiply, 32 alpha levels | H`halo_draw.cpp:95`, `:996` | blending |
| Inside is filled, only edge pixels are computed | H`halo_draw.cpp:1-10` | everywhere |
| Text on a known colour: 16 ready colours, no blending | H`halo_draw.cpp:612` | lists, buttons |
| Gradient cover from a 256-colour table with a 2x2 pattern | W`player_rect.h:105`, `:303` | bars, covers |
| Glow and long shadow baked into letters, with the pattern | T`halo_assets.py:156`, `:167`, `:182` | text shadow |
| Glows made once as masks or depth tables | W`game_space.h:103`, `power.h:387`, `ui.h:197` | highlights |
| Chart with glow baked a few columns per frame | W`device.h:109` | spread big jobs over frames |
| Icon animations as ready frames (73 masks) | W`player.h:19` | button states |
| Up to 4 changed spans per band, gaps not drawn | H`halo_spans.h` | already used; also wanted inside rows |
| Nothing is written twice into slow memory | H`ports/p4_lcd7/halo_p4_frame.cpp:12` | background layer |
| Warning: red and blue in one 8-bit multiply gave a blue cast | H`ports/p4_lcd7/halo_p4_simd.cpp:5-7` | keep 5-bit alpha |
| Banding checker for screenshots | T`banding.py` | our picture tests |

## 10. Not done, and what to check on the player

Not done: no device run, no photo of the panel, no audio running next to drawing, no Now Playing page in the new style, no MXU
code. The emulator counts instructions but knows nothing about waiting for memory; that part is fitted from four measurements.

1. Time the Home test (still wallpaper, run pictures) and one kept-page slide. This checks the 2.2 ns per byte.
2. Play 24/96 FLAC, slide pages, log late frames before and after the decoder fix.
3. Show the three gradients with 4x4 and with 2x2, and let the owner choose at reading distance.
4. Try copying with 64-bit FPU loads and stores. Half the instructions; whether this chip gains is unknown.

All test art was drawn by our own script; the only outside material is Inter (OFL).
