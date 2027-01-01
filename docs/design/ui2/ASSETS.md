# UI2 assets: fonts, glyphs, art tool

**Later decisions are in UI2-SPEC.md:** type is not enlarged 1.5 times; both Inter files are cut from the variable
font at optical size 20; letters use the font's pair table. **No icon set is used:** all signs are drawn by us in glyphs.py, so Phosphor and
Bootstrap below are only a comparison.

Date 2027-01-02. **Measured** = computed or rendered on the Mac. **Seen** = read in a file or page.
**Inferred** and **proposed** are untested. Nothing here ran on the player.

## Picks

| Need | Pick | Licence | Sample (scratch folder) |
|---|---|---|---|
| Font | Inter, Bold 700 and Regular 400 | OFL 1.1 | `fonts-sheet-2x.png` |
| Glyphs | Phosphor Fill, plus 2 Bootstrap shapes, plus our own | MIT | `glyphs-sheet.png` |
| Art tool | our own Python baker: numpy light model, resvg for glyph masks | tools: MIT, BSD | `glass-vs-real.png` |

Samples are in the session scratch folder `uiwf/asset-hunt/out/`, scripts in `uiwf/asset-hunt/scripts/`
(`fc.py`, `fit.py`, `samples.py`, `glyphs.py`, `glass.py`). Scratch is not permanent. Some samples hold
crops of Apple's screen for comparison: **never copy them into the repo**.

## 1. Font

### What the real one uses

The nano 7 uses **Helvetica**, not Helvetica Neue. Seen: its resources hold Helvetica and Helvetica Bold.
Measured: rendering words and matching them to real captures, Helvetica scores 0.93 to 0.97 on four
strings (1.0 is identical) and is first on three. Helvetica Neue scores 0.79 to 0.92.

Titles, list rows and home labels are **Bold**. We ship Medium and SemiBold now, which looks lighter.

| Role | Real em size, 240 wide | Times 1.5, for our 360 |
|---|---|---|
| Home label | 16.6 px Bold | 25 px |
| Screen title | 17 px Bold | 25 px |
| List row | 19.4 px Bold | 29 px |
| Second line | 14.4 px Regular | 22 px |

The left column is a fit (measured, about half a pixel). The right is plain scaling (proposed). For the
same size in millimetres use 0.93 instead of 1.5 (inferred from 202 and 187.5 pixels per inch).

### Candidates

Each font was scaled to Helvetica's capital height, then compared letter by letter over 64 characters.
"Shape" is shared area of the two letters (1.0 is identical). "Width" is the length of a test text.

| Font | Shape, regular / bold | Width, regular / bold | Licence | Verdict |
|---|---|---|---|---|
| TeX Gyre Heros | 0.90 / 0.94 | 0.99 / 0.99 | GUST Font License | best copy, **licence not on our list** |
| Nimbus Sans | 0.90 / 0.94 | 0.99 / 0.99 | AGPL 3 | reject |
| **Inter** | 0.80 / 0.86 | 1.02 / 1.00 | OFL 1.1 | **pick** |
| Heebo | 0.76 / 0.85 | 1.00 / 0.96 | OFL 1.1 | Roboto with Hebrew, no gain |
| Roboto | 0.76 / 0.85 | 1.00 / 0.96 | OFL 1.1 | second choice, narrower |
| Geist | 0.77 / 0.84 | 1.05 / 1.05 | OFL 1.1 | wider |
| Arimo, Liberation Sans | 0.77 / 0.81 | 1.04 / 1.05 | OFL 1.1 | Arial shapes |

Also measured and lower (shape 0.67 to 0.82): Albert, Archivo, Figtree, Hanken Grotesk, IBM Plex Sans,
Instrument Sans, Libre Franklin, Nunito Sans, Onest, Public Sans, Schibsted Grotesk, Source Sans 3,
Spline Sans, Work Sans.

The Helvetica look is closest with TeX Gyre Heros. It would need the owner to accept the GUST licence
(based on the LPPL). Until then Inter.

### Hinting at 16 to 34 px

Measured by eye on `fonts-hinting.png` (Inter, Liberation, Roboto at 16, 18 and 25 px): the autohinter
we use now, light hinting, no hinting and TrueType hinting differ very little. Keep the present
autohint setting. Samples draw without kerning, as a simple glyph renderer would.

Inter has an optical size axis. In the fits, 14 to 24 both work and 32 is not better for rows. Use the
static Inter files already in `app/halo/port/assets/fonts/` (Regular is already
there) and add Bold (proposed).

### Links

| What | Pinned |
|---|---|
| Inter | https://github.com/rsms/inter/tree/353b61b9f4430d5f420d56605a6e7993e0941470 |
| Google Fonts copies used here (Inter, Roboto, Geist, Arimo, others) | https://github.com/google/fonts/tree/d50d12f162efc7bde4ce60f64b03949c56c9f317/ofl |
| Liberation 2.1.5, tar sha256 `7191c669bf38899f73a2094ed00f7b800553364f90e2637010a69c0e268f25d0` | https://github.com/liberationfonts/liberation-fonts/releases/tag/2.1.5 |
| Nimbus Sans (rejected) | https://github.com/ArtifexSoftware/urw-base35-fonts/tree/3c0ba3b5687632dfc66526544a4e811fe0ec0cd9 |
| TeX Gyre Heros (not used; current CTAN copy, not pinned) | https://ctan.org/pkg/tex-gyre-heros |

## 2. Glyphs

Compared as drawn shapes, white on a disc (`glyphs-sheet.png`).

| Set | Pinned commit | Licence (seen) | Verdict |
|---|---|---|---|
| [Phosphor](https://github.com/phosphor-icons/core/tree/2b75f3ad12b420c9504ef05df8d2564a28f8500e/assets/fill) | `2b75f3ad` | MIT | **pick**: one rounded solid style, has transport, shuffle, repeat, tower |
| [Bootstrap Icons](https://github.com/twbs/icons/tree/6cfbca3118744b2f112eec7620aaf6fd0ec11465) | `6cfbca31` | MIT | take `film` (upright, two frames, like the real) and `music-note-beamed` (thin stems) |
| [Font Awesome Free](https://github.com/FortAwesome/Font-Awesome/tree/14c65a3747d0f3b751f15831fc719236aea8729d) | `14c65a37` | icons CC BY 4.0, font OFL | in use now; `podcast` is very close to the real shape. Credit required |
| [Ionicons](https://github.com/ionic-team/ionicons/tree/89cba595a74a36596b7e3a461474bb517a9685a1) | `89cba595` | MIT | good spare, rounded |
| [Material](https://github.com/google/material-design-icons/tree/10ecc14790612ca8fd164e3f4ffe9c16fc50d5b7) | `10ecc147` | Apache 2.0 | square, reads as Android |
| [Fluent](https://github.com/microsoft/fluentui-system-icons/tree/acc9fdaa5aa29883ff9acf9b5c944c18d2eb7331) | `acc9fdaa` | MIT | good spare |
| [Tabler](https://github.com/tabler/tabler-icons/tree/c85b1d2a4cb0ec82b50c72473d04876f6dcffe42) | `c85b1d2a` | MIT | mostly thin lines, weak under gloss |
| [game-icons](https://github.com/game-icons/icons/tree/82d948812bfe3f269ef8f731dcdb07b08160edc4) | `82d94881` | CC BY 3.0 or CC0, per author | not compared |
| [Remix Icon](https://github.com/Remix-Design/RemixIcon) | | own "Remix Icon License" | reject |
| [Breeze](https://github.com/KDE/breeze-icons) | | LGPL 2.1 | reject |

- **Draw ourselves**: the photos picture (two tilted prints with a landscape) and the lattice radio mast.
  No set has either shape. Also any running figure we prefer to Phosphor's.
- **Never use** brand marks, which some sets include (Phosphor `apple-podcasts-logo`, brand folders).
- Ship each set's licence text next to the baked masks.

## 3. Art tool

### Pick: a small light model in Python

`glass.py` (about 90 lines) draws a disc from its distance to the edge, then stacks layers. Drawn at
4x and scaled down. Colours and shapes are ours. Layers from back to front:

```text
 1  soft shadow      same circle, 0.09 radius lower, 45 % black
 2  body gradient    top 0.74 x colour  ->  bottom 1.08 x colour
 3  bottom glow      wide ellipse near the lower edge, lighter colour
 4  rim darkening    -30 % over the outer quarter
 5  lower lip        thin white arc, 30 %
 6  gloss cap        full width, ends in a shallow arc at the middle,
                     white 66 % at the top -> 16 % at the arc
 7  glyph shadow     blurred, 0.022 of the size lower, 40 %
 8  glyph            white, slightly greyer towards the bottom
```

The sample (`glass-vs-real.png`, measured by eye) is close to the real discs. Still different: the real
colours are more saturated at the top, and its glyphs have finer, custom detail.

Real discs are 87 px on 240, which is 130 px at 1.5x. Three rows of that do not fit in 480 px, so the
sample uses **112 px** (proposed).

Cost (computed, not measured on the player): a 112 px disc with shadow is a 143 x 143 sprite, about
61 KB as RGB565 plus 8-bit alpha, or 41 KB baked onto a flat background. The device only copies pixels.

### Other tools

| Tool | Licence | Verdict |
|---|---|---|
| [resvg](https://github.com/linebender/resvg/tree/d41a95de76ff69987529b0e1d1d04f510a613bb7) via `resvg-py` 0.6.0 | Apache 2.0 or MIT; wrapper MIT | **used** for SVG to mask |
| numpy, Pillow | BSD-style | **used** |
| [skia-python](https://github.com/skia-python/skia-python/tree/001b3ab7a1ff828aec01278c972924bfce4cd15c) | BSD 3-clause | fine if we need real vector gradients; not tried |
| [msdfgen](https://github.com/Chlumsky/msdfgen/tree/231498ffac0961fb444197c438363e5364aba200) | MIT | only if masks must scale at run time; not needed, not tried |
| Blender command line | GPL | not installed, not tried; a light model is enough for flat discs |

## 4. Methods to learn from

Read the idea, write our own code. Do not take their pictures.

| Source | What it teaches |
|---|---|
| [Cocoa with Love: gloss gradients](https://cocoawithlove.com/2008/09/drawing-gloss-gradients-in-coregraphics.html) | A whole gloss from one colour: white 0.6 to 0.2 on top, curved falloff, a warm "caustic" at the bottom |
| [Liquid glass lesson](https://elahimiavagh.com/liquid-glass) | Edge distance gives a normal and a bevel: use it for rims and rounded panels |
| [UIGlossyButton](https://github.com/waterlou/UIGlossyButton/tree/56cd52c6cfa96589974be6df9a02e027e70ec6c8) (MIT) | Glossy buttons with no images (code not studied here) |
| [ios-6-clone](https://github.com/mattvideoproductions/ios-6-clone/tree/90ffcb7de004f27e500e8f866fd3d3adc42dafa8) (Apache 2.0) | Linen, brushed metal, embossed text. Only its README was read; its icons imitate Apple's, so take none |

## 5. RGB565 dithering and packing

- Seen: `halo_assets.py` `do_image` rounds colour to RGB565 **without dithering**. Halo images carry
  4-bit alpha, so soft shadows can band too (inferred).
- Measured on the Mac: a flat grey of 59 turns **greenish** (58, 61, 58) in RGB565. Use flat greys that
  land near a real level in all channels, such as (58, 57, 58).
- Dither gradients when baking. Bayer 4x4 works but shows a fine check pattern on flat areas, so leave
  flat fills alone. Blue noise or error diffusion for fixed backgrounds is a proposal, not tried.
- Packing: the sprites are few. Our own span packer is enough; no library needed (inferred). If an atlas
  is ever wanted: [stb_rect_pack](https://github.com/nothings/stb/tree/21866938dc8288aec83f31bb02e655a0d3847cd7)
  (MIT or public domain), [shelf-pack](https://github.com/mapbox/shelf-pack/tree/26743f4c3d3caab2ea1a348c988f22f03a179fd8)
  (ISC), [free-tex-packer](https://github.com/odrick/free-tex-packer/tree/ce72fe90c5bd16400ab7da75d17c4894e2f86d6a) (MIT).
  None was tried.

## Not done

- Nothing on the player: no look at the real panel, no timing.
- No icon sheet for settings or clock against the real ones; only five real home shapes were compared.
- No transport buttons compared: the captures show none.
- No wallpapers, textures or 9-slice panels made here.
- Licences were read from the repositories' licence files or metadata, not checked by a lawyer.
