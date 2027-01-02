# r-icons: why our icons do not look like a nano 7, and the fix

Short answer: **the circle is right, the glass is nearly right, the signs and the
colours are wrong.** Our signs are soft and chunky, as on a phone of today. Five
of our twelve colours do not exist on a nano 7. And the light on our glass is
plain white, while the real light has a colour of its own.

Words used: *sign* = the white picture on a disc. *Gloss line* = the hard curved
line in the middle of the disc. All sizes in "%" are parts of the disc width.

**A second check found mistakes: where `look-check.md` differs, it wins.**

(seen) = measured or looked at in a picture. (read) = text of a manual.
(source) = read in our code. (inferred) = my conclusion. (ours) = our own choice.
Nothing here ran on the player. Apple pictures were only looked at and measured.

## 1. Pictures used

| Id | What | Used for |
|---|---|---|
| A | [Apple press photos 2012](https://archive.org/details/iPod_nano_7Up_PB_PF_wPods_PRINT), 2400 px, screen 489 px wide, disc 179 px | shapes, line weights. Colours are made for print, so not used |
| B | emulator capture of the real software, 240 x 432, as in NANO7-SPEC | colours |
| C | [nano 7 guide, 2015](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf), pages 4-6 (all 11 icons, status signs), later pages (screens 188 px wide) | icon list, small signs; good to about 1.5 px at 240 |
| D | [nano 6 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1551_ipod_nano_6thgen_user_guide.pdf), pages 6-7, icons 1035 px | sign style of Playlists, Artists, Albums, Songs, Genres |
| E | TechRadar photo ([review](https://www.techradar.com/reviews/gadgets/ipods-and-portable-audio/ipod-and-mp3-players/ipod-nano-7th-generation-1101062/review)), [Banal Leakage photos](http://www.banalleakage.com/2012/10/15/review-ipod-nano-7th-generation/) | check on real units, purple and slate |
| F | our screens, captured from the player | ours |

A, B, C and E show the same icons: same shapes, same colour per app (seen).

## 2. Circle or rounded square?

| | nano 7 | nano 6 |
|---|---|---|
| Outline | **circle** on all eleven icons (seen A B C E; Macworld says "round with simple, white iconography", read) | rounded square |
| Disc / screen width | 88 / 240 = 36.7 % (seen B, A agrees) | |
| Grid | 2 x 3, pitch 112 x 128, side margin 20, gap 24 (seen B) | 1 or 4 per page |

Ours: disc 108 / 360 = 30 %, side margin 47, gap 50. The gaps are wide because our
screen is wide. 132 px (the same share) does not fit: three rows plus labels would
need about 510 px. On glass ours is already larger (14.7 against 11.1 mm,
inferred from 187 and 202 ppi). **Keep 108 and keep the grid.** It is not the fault.

## 3. What is wrong, most visible first

| # | Ours today | Real nano 7 | Fix |
|---|---|---|---|
| 1 | Hues: crimson, green, teal, green, olive on 5 of 12 icons (source, seen F) | only orange, royal blue, red, violet, light blue, sky blue, slate, near black, brown, white. **No green, teal, pink or olive** (seen B C) | section 4 |
| 2 | Settings on light grey, 8 fat teeth and a second ring inside, ink 17 % of the disc | near black disc, **thin ring, 13 small round teeth, big empty hole** (seen C) | new sign, 12 teeth (ours) |
| 3 | Round line ends and round corners everywhere (source: `rx` = half of the line) | **cut square, sharp corners.** Only note heads, people and gear teeth are round (seen A D) | section 5 |
| 4 | Music note with two thin beams | one **solid beam**, 15.6 % thick, on slim 3.4 % stems (seen A) | new sign |
| 5 | Upper half: white laid over the body, so slate and black turn dead grey | the light has a hue: black goes to **blue grey 95A5BF**, blue to **cyan 95C6DE**, light blue to A4CFE6 (seen B) | measured table, section 4 |
| 6 | Colour above the gloss line is milky at the sides: orange BE6D30 | D26A1A, clean (seen B) | same table |
| 7 | Edge: the milky colour made 30 % darker, looks dirty | 1 px outline in the **pure body colour, without gloss** (seen A, B) | layer 5 |
| 8 | Extra layers of our own: dark sides -17 %, lit lower lip, brighter line on the gloss, second tight shadow (source) | none of them (seen A B) | delete |
| 9 | Averaging 4 x 4 in linear light: a half covered pixel, white on black, becomes 188 of 255 | a 2012 Mac averages coded values: 128 (inferred) | white signs get thinner and crisper |
| 10 | Transport, list and status signs, see section 6 | | |

Numbers for points 5 and 6, colour at the middle of the disc, from top to gloss line:

| Height, 0 = top, 50 = middle | 2 % | 10 % | 18 % | 25 % | near 48 % |
|---|---|---|---|---|---|
| real orange | F9F4EF | E8C9AF | E7BB99 | E1B793 | F2A32F |
| ours orange | F9F1ED | EBC3A1 | EBB789 | E9AD71 | AB7332 (under the sign's shadow) |
| real blue | DDEAF4 | 85B3DF | 74A3E1 | AEC4E7 (sign edge) | 5188F2 |
| ours blue | EDEFF6 | A9B6E2 | 91A5DF | sign | sign |
| real slate | D7DDE5 | 8D9DB7 | 7C8CA9 | 7284A2 | sign |
| ours black | EDEDEF | ADAEB1 | 98999B | 84868A | 46494E |

## 4. Which app has which colour

### The real eleven (seen C)

| App | Body | Sign |
|---|---|---|
| Music | orange | two joined notes, solid beam |
| Videos | royal blue | film strip, two frames, thin lines |
| Fitness | red | the sport brand's mark and a plus |
| Podcasts | violet | figure in two rings; the rings fade out downwards |
| Photos | light blue | two tilted prints, front one with a palm |
| Radio | slate | lattice mast with three waves on each side |
| Clock | white | black numerals 12 3 6 9, dots, hands. The only light disc |
| Settings | near black | thin ring gear |
| Audiobooks | orange | book with a thin line for the back cover |
| iTunes U | brown | student cap |
| Voice Memos | sky blue | old studio microphone |

On the nano 6 the library icons (Artists, Albums, Songs, Genres, Composers) are all
orange and Playlists is blue (seen D). Two apps may share a colour. Two
neighbours never do (seen C).

### Ours, new (ours, with real colours only)

~~~text
page 1                               page 2
Music      orange | Now Playing blue   Favourites red    | Recent    white
Playlists  violet | Folders light blue Search     violet | Bluetooth blue
Equalizer  slate  | Settings near black  Wi-Fi  sky blue | USB       slate
~~~

| More icons | Body | Sign |
|---|---|---|
| Lock | near black | padlock, flat body, keyhole |
| Cover Flow | light blue | front cover with a note, two tilted frames |
| Clock | white | four bars, eight dots, tapered hands, all near black |
| Artists, Albums, Songs, Genres | orange | singer and microphone; sheets with a note; one note; electric guitar |
| Spare | brown | for lyrics or radio plays |

If Clock and Recent stand side by side, make Recent orange.

### Body, below the gloss line (from NANO7-SPEC 3.2, checked again, error 3.6 of 255)

t = sqrt(u^2 + (0.6 (v - 90))^2), with u, v from the disc centre, disc 88 wide.
Straight mix between stops. The ten rows are `BODY` in the script.

### Glass, above the gloss line: new, measured (error 2.8 of 255)

Six heights, at the middle (u = 0) and near the side (u = 38). The script also has
the stop at u = 20. Mix by u squared, otherwise a crease shows in the middle.

| v | -42 mid | side | -32 mid | side | -22 mid | side | -12 mid | side | -2 mid | side |
|---|---|---|---|---|---|---|---|---|---|---|
| orange | EFE1CE | D1B3B7 | E9C3A6 | D09E90 | EBB482 | CF886A | F0AC59 | CF7541 | F5A52D | D26916 |
| blue | 95C6DE | 6B94C1 | 7DACE1 | 5981C7 | 6F9EE9 | 4A6ECC | 6797F3 | 3E5DD2 | 5B90FC | 324FD9 |
| red | EFC4C4 | CCACB1 | E19A99 | C38587 | DA756F | B96261 | D85045 | B1403C | D83121 | AD2118 |
| violet | DBACE7 | B17EC6 | CA91E0 | A568C3 | C37FE0 | 9854BF | BF70E2 | 8C42BC | BD5FE4 | 842FBB |
| light blue | A4CFE6 | 78A1CD | 86C4E9 | 609CD3 | 73C1F1 | 4B95D9 | 62C4FA | 3990DF | 4EC7FF | 268EE6 |
| sky blue | 86B7DF | 6E81BC | 67AAE1 | 5079C0 | 48A4E4 | 3873C4 | 2DA6EA | 2272C9 | 16ABEF | 0B75CE |
| slate | A0B0C9 | 7B85A1 | 8596B1 | 667290 | 7386A2 | 55627E | 697E99 | 485770 | 627A93 | 3E5066 |
| near black | 95A5BF | 7C8CA5 | 77889C | 617286 | 607080 | 4C5B6A | 4C5963 | 3A454F | 373F44 | 282F33 |
| brown | DEB1A5 | BA8481 | CC988C | AB716C | BE887B | 9C625B | B07E6D | 8B554A | A3755E | 7B4939 |
| white | F9F9F9 | E4E4E4 | ECECEC | DBDBDB | E5E5E5 | D4D4D4 | E6E6E6 | D2D2D2 | EBEBEB | D5D5D5 |

Six rows come from B. Near black comes from a 3840 px picture in the README of
NanoApps, a hobby project (not an Apple source), that shows the icon at about 100 px, sky, brown and white from the 53 px pictures in C. These four
are less exact (sky and brown: error 5 to 6).

## 5. The recipe

~~~text
v from centre, disc 88        what is there
-44   ____________            outline 1 px: body colour x 0.9, no gloss
-42  /  F9 light  \           crown light: 2-3 px, 62-93 % white
-38 /   table     \
-20 |  section 4   |          rim light 1 px: 45 % white at 60 degrees up,
    |              |          20 % at 30 degrees, 7 % at the side
 +1 |-.___    ___.-|  -4      gloss line: hard, sag 6, lowest in the middle
    |     ----     |          below: body colour only
+20 |   glow t     |
+42  \  brightest /           outline x 0.76 at the bottom
+44   \__________/
+51      shadow               black 33 %, 7 down, radius 41, sigma 7. Only one
~~~

| Layer, in this order | Numbers for a disc of 88; multiply by D / 88 |
|---|---|
| 1 shadow | disc r 41, +7 down, gaussian sigma 7, 33 % black |
| 2 body | glow table over t |
| 3 glass | the table above for v < 1.5 - 6 (u / 42)^2, edge 1.5 samples wide |
| 4 sign shadow | sign moved 0.9 down, sigma 0.9, 30 %; plus the sign itself, sigma 1.6, 14 % |
| 5 sign | FFFFFF at v -30, F2F7FD at the gloss line, jump to E4E8EE, FFFFFF at v 26 |
| 6 rim light | from 1.0 to 2.3 real px inside the edge, 3.4 px at the crown |
| 7 outline | outer 1.05 real px |
| white disc | sign 3C3F43 to 2A2C2F, then 17181A to 303337; 90 % white lip 1 px under it |
| sampling | draw at 4 x, average 4 x 4 in **coded** values |

Pressed stays x 0.76 (NANO7-SPEC 3.3).

### Rules for signs

| Rule | Real (seen A, half height of the edge) | New ours |
|---|---|---|
| Thin line | 2.4 to 3.8 %: stems 3.4, film 3.4, mast waves 3.0, print 2.8 | 3.0 to 3.8 % |
| Main line | 4.4 to 5.8 %: podcast rings 4.5, gear ring 5.7 | 4.0 to 5.8 % |
| Longest side | 48 to 65 %, mostly 57 | 42 to 63 %, mostly 55 |
| Sharp or round | flat ends, sharp corners | same |
| Mix | one solid part plus thin lines: beam and stems, book and back cover, figure and rings | same |
| Gaps | 2 to 3 % | 2 to 3 % |
| Place | optical middle, no more than 3 % off | same |

At 108 px, 1 % is 1.08 px. So a thin line is 3.5 to 4 px. Do not go under 2.8 px.

| Icon | Sign, w x h in % | Parts |
|---|---|---|
| Music | 44 x 53 | beam 13.5 thick, stems 3.8, heads 18.6 x 13.4 tilted -20 |
| Now Playing | 55 x 55 | ring 3.8, sharp triangle 24 x 28 |
| Playlists | 54 x 50 | four flat lines 3.7, one note in front |
| Folders | 57 x 39 | back sheet as a 3.7 line, front sheet solid and leaning |
| Equalizer | 57 x 52 | four lines 3.0, knobs 11.8 x 8.2 with a 1.0 slit, 2 % gap |
| Settings | 57 x 57 | ring 5.8 at r 20.6, 12 teeth 5.6 wide with round tips |
| Favourites | 49 x 43 | solid heart, deep notch, sharp point |
| Recent | 59 x 51 | ring 4.0 open at the left, solid arrow head, two hands |
| Search | 50 x 50 | ring 4.8, neck 4.4, handle 7 to 9 with flat end, glint 2.6 |
| Bluetooth | 31 x 59 | the rune (a trademark: use it only for Bluetooth), line 4.7, mitred |
| Wi-Fi | 54 x 42 | dot 9.8, three arcs 4.9, flat ends |
| USB | 28 x 58 | open shell, two contacts, solid body with two slits, cable |
| Lock | 34 x 50 | body 34 x 27, shackle 4.8 |
| Cover Flow | 63 x 39 | solid sheet 28 x 32, side frames 3.0 |
| Clock | 82 x 82 | bars 3 x 8, dots 2.6, hands 20 and 31 long |
| Songs, Albums, Artists, Genres | 30 x 56, 51 x 51, 57 x 48, 50 x 54 | see script |

All are our own shapes from plain geometry. Nothing was traced. The note, heart
and folder are common signs; our gear has another tooth count than Apple's.

## 6. Small signs

nano = pixels at 240 wide. "x 1.5" is the same share of our 360 px. "Use" is my
proposal; it follows the size rule in NANO7-SCREENS (same size in the hand).

| Sign (seen C) | nano | x 1.5 | Use | Look | Ours today (source, F) |
|---|---|---|---|---|---|
| Previous, next | 33 x 28 | 50 x 42 | 40 x 34 | **sharp** triangles and bar; steel: FFFFFF, BEBEBE, hard step at half height, 949494, A9A9A9 | rounded, nearly white (F7F8FA, DDE1E6) |
| Pause | 26 x 37 | 39 x 56 | 32 x 45 | two bars, sharp, same steel | rounded, nearly white |
| Play | 37 x 38 on a real unit (look-check) | | 44 x 45 | sharp, same steel | rounded |
| Button dividers | 1 px dark lines between the three buttons, x 80 and 161 | | x 120, 240 | dark line, faint light line beside it | none |
| Transport panel | | | | 3C3C3C at the top to 262626 at half, then flat | |
| Repeat | 28 x 22 | 42 x 33 | 30 x 24 | thick band, two big arrow heads, thin slit before each head | thin line, small heads |
| Shuffle | 31 x 21 | 47 x 32 | 33 x 23 | thick crossing bands, one passes under | thin line |
| Track list | 24 x 15 | 36 x 23 | 28 x 19 | square dots, flat lines | round |
| On state | | | | cyan blue (known, NANO7-SCREENS 8) | our heart turns red: make it blue |
| Scrubber knob | 21 (known) | 32 | 30 | **turned metal: light wedges around the centre**; the scrubber in C also has a thin white glowing ring 30 wide, probably while held (inferred) | wedges nearly hidden by a pale dish on top |
| List sign | about 24 x 24 | 36 | 30 in a 36 box | flat blue grey, darkest about 6E737A, sharp | rounded, 6A7078 to 868C94: colour fine |
| Artists in the list | person singing into a microphone | | | | leaning microphone |
| Albums in the list | sheet with a note, second sheet as a line behind | | | | sleeve with a record |
| Genres in the list | electric guitar | | | | acoustic guitar |
| "Now Playing" row | **no sign at the left**, text at the edge | | | speaker with waves at the right, near black 222222 | a sign at the left, speaker blue |
| Arrow | 8 x 13 (known) | | 9 x 14 | 7A7A7A, mitred | fine |
| Status: playing | 11 x 11 | 17 | 13 x 13 | **blue** glass triangle on the silver bar, white on dark | grey |
| Status: paused | two bars | | 12 x 13 | blue on silver | grey |
| Status: Bluetooth | 13 high | | 15 high | grey: on. Light blue: connected, white on the dark bar (read C, page 6) | one state |
| Battery | 24 x 12 (known) | | as now | square corners; charging: **dark bolt inside** the green (seen C page 6) | bolt beside the battery |
| Remove | red glass ball, white ring, white bar | | as now | bar turns upright after the tap | fine |
| Switch | 57 x 33 (known) | | as now | knob is a plain flat plate | we draw three grip lines: delete them |

Genius (the atom) stays unused; the heart takes its place, as decided before.

## 7. Proof

Made with the script below and looked at beside the real pictures. Session
scratch folder `claude/ui3/ui3-icons/proof/`, not in the repo.

| File | Shows |
|---|---|
| home_1.png, home_2.png | our two Home pages, 360 x 480, disc 108 |
| home_12.png | all 12 icons on one 360 x 480 screen, disc 78: the signs still read |
| before_after_real.png | old pages, new pages, real capture. Holds Apple pixels: never commit |
| home_1_teal.png | on the press picture's teal: the discs hold on a coloured wallpaper |
| extra.png, small.png | the other icons; transport, knobs, overlay, list and status signs |

Average difference to the real discs, without the sign, of 255: glass half 2.8,
lower half 3.6, shadow 0.2, outer 3 px 8.6. The edge is the weakest part. Making the disc
half a pixel larger was tried and is worse (13.8), so keep the size.

By eye: disc, light and weight now read as one family with the real icons. Rounds tried:
plain white gloss (slate and black went grey), then the table with a visible crease at the
top, then the table mixed by u squared. What still differs is the lettering (Inter
here; see r-fonts.md) and the wallpaper, which was left flat 3B3B3B on purpose.

## 8. What to change in our generator

In `app/halo/port/assets/ui2/` (proposed, nothing was changed):

1. `make_art.py`: replace `PAIRS` with BODY, UP and the colour choice; replace the inside of
   `glass_icon` with section 4 of the script. Keep size 140, disc 108 at +16, +8, and the
   RGB565 dither step. `ui2_screens_home.cpp` then needs only new colour hints
   (the third column of its icon table).
2. `glyphs.py`: replace the signs. Ours are in disc units -50..50, so `GSIZE` and
   `GSHIFT` go away for them.
3. `down()`: coded average for icons and signs.
4. `inked()`: style "steel" for transport; `knob()` from the script; no grip lines on the switch.
5. Status: blue play and pause for the silver bar, bolt inside the battery, two Bluetooth states.
6. Library menu: new artists, albums, genres, folder signs; no left sign on "Now Playing".
7. Update the pictures in UI2-SPEC section 6 and repack. Sizes stay, so the running cost
   stays (inferred; the player only copies pixels).

## 9. Not known

- No sharp photo of Settings, Clock or iTunes U on a real unit; the guide pictures are 53 px.
- I did not compare software 1.0 with 1.1. The 2012 press pictures, the 2015 guide and the
  capture show the same icons.
- The play sign of the transport row was not in these sources. `look-check.md` has since seen it: steel, like pause.
- No nano was in hand, and the new icons were not seen on our panel. RGB565 and the 32
  steps of transparency were not applied in the proof.
- The red heart or blue heart choice is the owner's.

## 10. Script

Run: `uv run --with numpy,pillow,resvg-py python nano7_icons.py OUT_DIR FONT.ttf` (about 2 s).

~~~python
#!/usr/bin/env python3
# nano7_icons.py OUT_DIR [FONT.ttf]   needs: numpy, pillow, resvg-py
# Every shape is our own geometry. Signs are in disc units: the disc is 100 wide, (0,0) its centre.
import io, math, sys
import numpy as np, resvg_py
from PIL import Image, ImageDraw, ImageFont
SS = 4
hx = lambda h: np.array([int(h[i:i+2], 16) for i in (0, 2, 4)], float)

# --- 1. bodies: colour at glow distance t (the disc is 88 units wide here) -------------------------
T = (31, 41, 51, 56, 61, 66)
BODY = {k: np.stack([hx(c) for c in v.split()]) for k, v in dict(
    orange="F7C400 F5B306 EB9006 E27B02 D36400 C55000", blue="0AACF8 1B9DF7 267AF0 2666E8 2251DD 1B3CD0",
    violet="C970F2 BC5CEA A741DA 9332CC 8026BE 6D1BAE", light="3CE1FA 35D4FB 25B7F4 1EA3F0 188EE9 1179DF",
    red="EA655B E2483C CD2B20 BC2116 A9130A 980B04",    sky="3EC0F3 2CB2EC 0F95E0 0585D6 0170C8 005FBA",
    slate="6D84A1 637996 4F637D 455970 3C4D63 334357",  black="334249 2F3B3F 262E30 20272A 1C2325 181F22",
    brown="A65A38 A05837 8C4B31 7F442D 6F3925 602C1C",  white="F1F1F1 EEEEEE E4E4E4 DADADA CFCFCF C4C4C4").items()}

# --- 2. glass half: colour above the gloss line. 6 heights v (rows) x 3 side distances u = 0, 20, 38 -----
UV = (-42, -38, -32, -22, -12, -2)
UP = {k: np.stack([hx(c) for c in v.split()]).reshape(6, 3, 3) for k, v in dict(
    orange="EFE1CE E0CAC2 D1B3B7 ECD4BD E0C2B2 D1ABA7 E9C3A6 E0B69B D09E90 EBB482 DFA175 CF886A F0AC59 E1924C CF7541 F5A52D E58621 D26916",
    blue="95C6DE 7FADD0 6B94C1 8CBBDF 78A6D2 638DC3 7DACE1 6D9CD6 5981C7 6F9EE9 5F89DC 4A6ECC 6797F3 547AE3 3E5DD2 5B90FC 486EEB 324FD9",
    red="EFC4C4 DEB7BA CCACB1 E9B3B3 DBA7A9 C89CA0 E19A99 D6908F C38587 DA756F CD6C68 B96261 D85045 C84A42 B1403C D83121 C32A1E AD2118",
    violet="DBACE7 C695D7 B17EC6 D4A1E4 C28CD6 AC75C5 CA91E0 BC7FD5 A568C3 C37FE0 B06CD2 9854BF BF70E2 A75AD0 8C42BC BD5FE4 A048CF 842FBB",
    light="A4CFE6 8DB9DA 78A1CD 98CAE7 83B7DC 6E9FD0 86C4E9 75B4E0 609CD3 73C1F1 60AEE7 4B95D9 62C4FA 4EABEE 3990DF 4EC7FF 3BAAF4 268EE6",
    slate="A0B0C9 8D9AB5 7B85A1 96A5BF 8492AF 727D9B 8596B1 7887A4 667290 7386A2 667794 55627E 697E99 5B6D87 485770 627A93 51667D 3E5066",
    white="F9F9F9 EEEEEE E4E4E4 F3F3F3 EAEAEA E0E0E0 ECECEC E5E5E5 DBDBDB E5E5E5 DFDFDF D4D4D4 E6E6E6 DDDDDD D2D2D2 EBEBEB E1E1E1 D5D5D5",
    brown="DEB1A5 CC9A92 BA8481 D6A79B C6918A B47C78 CC988C BE867D AB716C BE887B AE776C 9C625B B07E6D 9E6B5C 8B554A A3755E 8E5F4B 7B4939",
    sky="86B7DF 799CCD 6E81BC 7AB2E0 6C98CF 627EBE 67AAE1 5994D1 5079C0 48A4E4 408ED5 3873C4 2DA6EA 298EDB 2272C9 16ABEF 1191E0 0B75CE",
    black="95A5BF 8898B2 7C8CA5 8999B1 7C8EA5 718299 77889C 6C7E92 617286 607080 576676 4C5B6A 4C5963 44505B 3A454F 373F44 323B3F 282F33").items()}
def upper(fam, u, v):
    i = np.clip(np.interp(v, UV, range(6)), 0, 4.999); j = np.clip(np.interp(u*u, (0, 400, 1444), range(3)), 0, 1.999)   # by u squared: no crease in the middle
    a, b = i.astype(int), j.astype(int); p, q = (i - a)[..., None], (j - b)[..., None]; t = UP[fam]
    return (t[a, b]*(1-q) + t[a, b+1]*q)*(1-p) + (t[a+1, b]*(1-q) + t[a+1, b+1]*q)*p
RIMA, RIMW = (0, 15, 30, 45, 60, 75, 90), (.05, .07, .14, .18, .30, .45, .62)     # light line by angle

# --- 3. signs ------------------------------------------------------------------------------------
def poly(p, x=""): return '<path d="M' + " L".join("%g %g" % q for q in p) + 'Z" %s/>' % x
def line(p, w, x=""): return '<path d="M%s" fill="none" stroke="#fff" stroke-width="%g" stroke-miterlimit="8" %s/>' % (" L".join("%g %g" % q for q in p), w, x)
def rect(x, y, w, h, r=0, e=""): return '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" %s/>' % (x, y, w, h, r, e)
def circ(x, y, r): return '<circle cx="%g" cy="%g" r="%g"/>' % (x, y, r)
def ring(x, y, r, w): return '<circle cx="%g" cy="%g" r="%g" fill="none" stroke="#fff" stroke-width="%g"/>' % (x, y, r, w)
def ell(x, y, a, b, t=-20): return '<ellipse cx="%g" cy="%g" rx="%g" ry="%g" transform="rotate(%g %g %g)"/>' % (x, y, a, b, t, x, y)
def g(s, t): return '<g transform="%s">%s</g>' % (t, s)
def arc(x, y, r, a, b, w):
    f = lambda q: (x + r*math.cos(math.radians(q)), y + r*math.sin(math.radians(q)))
    return '<path d="M%g %g A%g %g 0 %d 1 %g %g" fill="none" stroke="#fff" stroke-width="%g"/>' % (*f(a), r, r, (b-a) > 180, *f(b), w)
_n = [0]
def cut(s, holes):
    _n[0] += 1
    return ('<mask id="c%d" maskUnits="userSpaceOnUse" x="-60" y="-60" width="120" height="120"><rect x="-60" y="-60" width="120" height="120" fill="#fff"/>'
            '<g fill="#000">%s</g></mask><g mask="url(#c%d)">%s</g>' % (_n[0], holes.replace('"#fff"', '"#000"'), _n[0], s))
def note(x, top, bot, w=3.8, s=1.):          # one note with a pointed flag, stem right edge at x
    q = [c*s for c in (1, 8.5, 5.5, 11.5, 9, 15.5, 5.2, 6, 5.6, 12, 1.8, 20, .8, -8.5, -4, -13.5, -12.6, -16)]
    f = '<path d="M%g %g c%g %g %g %g %g %g c%g %g %g %g %g %g c%g %g %g %g %g %gZ"/>' % (x-.3, top, *q)
    return rect(x-w, top, w, bot-top) + f + ell(x-8.4*s, bot+.4*s, 8.9*s, 6.5*s)

def music():
    return (poly([(-10, -17.5), (19.5, -27), (19.5, -13), (-10, -3.5)]) + rect(-10, -16, 3.8, 35) + rect(15.7, -24, 3.8, 34)
            + ell(-15.4, 19.4, 9.3, 6.7) + ell(10.1, 10.4, 9.3, 6.7))
def nowplaying(): return ring(0, 0, 25.5, 3.8) + poly([(-8.2, -14), (16, 0), (-8.2, 14)])
def playlists():
    return "".join(rect(-27, y, w, 3.7) for y, w in ((-17, 26), (-8, 26), (1, 24), (10, 15))) + note(14, -26, 17)
def folders():
    return (line([(-25.2, 18.5), (-25.2, -18.6), (-9.5, -18.6), (-4.5, -13.2), (20.2, -13.2), (20.2, -9)], 3.7)
            + poly([(-14.2, -5.8), (30, -5.8), (23.4, 18.5), (-20.6, 18.5)]))
def equalizer():
    s = ""
    for x, y in ((-22.5, 9), (-7.5, -9), (7.5, 4), (22.5, -14)):
        s += cut(rect(x-1.5, -26, 3, 52), rect(x-7, y-6.3, 14, 12.6)) + cut(rect(x-5.9, y-4.1, 11.8, 8.2, .8), rect(x-4, y-.5, 8, 1))
    return s
def settings():
    teeth = "".join(g(rect(-2.8, -28.6, 5.6, 8, 1.9), "rotate(%g)" % (i*30)) for i in range(12))
    return ring(0, 0, 20.6, 5.8) + teeth
def favourites():
    return '<path d="M0 22.5 C-4 18 -24.5 4.5 -24.5 -8.5 C-24.5 -16.5 -19 -21 -12.8 -21 C-7 -21 -2 -17.4 0 -12 C2 -17.4 7 -21 12.8 -21 C19 -21 24.5 -16.5 24.5 -8.5 C24.5 4.5 4 18 0 22.5Z"/>'
def recent():
    return (arc(2, 0, 23.5, -168, 145, 4) + poly([(-31.5, -6), (-11.5, -6), (-21.5, 8)])
            + poly([(.2, -15.5), (3.8, -15.5), (4.4, 2), (-.4, 2)]) + g(poly([(-1.8, -12.5), (1.8, -12.5), (2.4, 1.5), (-2.4, 1.5)]), "translate(2 0) rotate(118)") + circ(2, 0, 3))
def search():
    return (ring(-5.5, -6, 16.8, 4.8) + g(rect(-2.2, 18.5, 4.4, 5.5) + poly([(-3.4, 23), (3.4, 23), (4.5, 40), (-4.5, 40)]), "translate(-5.5 -6) rotate(-45)")
            + arc(-5.5, -6, 10.6, 185, 262, 2.6))
def bluetooth(): return line([(-13.5, -12.4), (12.6, 11.4), (0, 24), (0, -24), (12.6, -11.4), (-13.5, 12.4)], 4.7)
def wifi(): return circ(0, 16.5, 4.9) + "".join(arc(0, 16.5, r, -137, -43, 4.9) for r in (14.3, 24.6, 34.9))
def usb():
    shell = cut(rect(-10.5, -28, 21, 19), rect(-7, -24.6, 14, 19) ) + rect(-4.6, -21, 3.3, 5.4) + rect(1.3, -21, 3.3, 5.4)
    body = '<path d="M-14 -7.2 H14 V8 C14 14 9 16 5 17.4 V21.5 H-5 V17.4 C-9 16 -14 14 -14 8Z"/>'
    return shell + cut(body, rect(-8.5, -2.6, 17, 1.7) + rect(-8.5, 1.2, 17, 1.7)) + rect(-1.9, 21, 3.8, 9)
def lock():
    return (cut(rect(-17, -3, 34, 27, 1.6), circ(0, 7.4, 3.6) + poly([(-1.5, 8), (1.5, 8), (2.4, 17), (-2.4, 17)]))
            + '<path d="M-10.6 -2 V-12.6 A10.6 10.6 0 0 1 10.6 -12.6 V-2" fill="none" stroke="#fff" stroke-width="4.8"/>')
def coverflow():
    side = [(-30, -17.5), (-17.5, -12.5), (-17.5, 12.5), (-30, 17.5)]
    s = line(side + side[:2], 3)
    return s + g(s, "scale(-1 1)") + cut(rect(-14, -16, 28, 32), g(note(6.3, -11.5, 8, 2.6, .58), "translate(-1 0)"))
def songs(): return note(4, -28, 20.5)
def albums():
    return line([(-25, 17), (-25, -24), (15, -24)], 3.7) + cut(rect(-18.5, -17.5, 43, 43), g(note(7.5, -12.5, 12.4, 3, .82), "translate(0 1)"))
def artists():
    head = ell(9, -11.5, 9.8, 12.5, 0) + poly([(4.4, -2), (13.6, -2), (15.5, 7), (2.5, 7)]) + '<path d="M-11 24 C-11 11.5 -7.5 9.5 3 5.5 H15 C25.5 9.5 29 11.5 29 24Z"/>'
    mic = line([(-24, 24), (-24, -2)], 3) + g(rect(-9, -1.6, 13, 3.2) + ell(7, 0, 5, 3.9, 0), "translate(-19 -3.4) rotate(-18)")
    return head + mic
def genres():
    b = '<path d="M-5 -6 C-7 -1 -11 -9 -15 -13 C-17.5 -8.5 -14 -3 -13.6 1.6 C-13.2 7 -18 9 -17 17.5 C-16 25.5 -8 28 0 28 C8 28 16 25.5 17 17.5 C18 9 12.4 7 12 1.6 C11.7 -2.4 15 -6 13.5 -10.5 C9.5 -7.5 6.5 -2 5 -6Z"/>'
    return g(cut(b, rect(-6, 3.4, 12, 2.6) + rect(-6, 13.4, 12, 2.6)) + rect(-2.1, -34, 4.2, 30) + poly([(-3.4, -45), (4.6, -42.6), (3, -33), (-2.6, -33)]), "translate(-2.4 3.8) rotate(42) scale(.86)")
def clock():
    s = "".join(g(rect(-1.5, -41, 3, 8) if i % 3 == 0 else circ(0, -37, 1.3), "rotate(%g)" % (30*i)) for i in range(12))
    s += g(poly([(-2.9, 0), (2.9, 0), (1.5, -20), (-1.5, -20)]), "rotate(-58)") + g(poly([(-2.9, 0), (2.9, 0), (1.1, -31), (-1.1, -31)]), "rotate(62)")
    return cut(s + circ(0, 0, 4.9), circ(0, 0, 2.4))

ICON = dict(music=("orange", music), now_playing=("blue", nowplaying), playlists=("violet", playlists), folders=("light", folders),
            equalizer=("slate", equalizer), settings=("black", settings), favourites=("red", favourites), recent=("white", recent),
            search=("violet", search), bluetooth=("blue", bluetooth), wifi=("sky", wifi), usb=("slate", usb),
            lock=("black", lock), cover_flow=("light", coverflow), clock=("white", clock), songs=("orange", songs),
            albums=("orange", albums), artists=("orange", artists), genres=("orange", genres))

# --- 4. one icon ---------------------------------------------------------------------------------
def mask(fn, size, n, cx, cy):
    """Sign as 0..1 on an n x n field; 'size' = pixels for 100 units."""
    w = int(round(size * 1.2)); svg = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="-60 -60 120 120" fill="#fff">%s</svg>' % fn()
    m = np.asarray(Image.open(io.BytesIO(bytes(resvg_py.svg_to_bytes(svg_string=svg, width=w, height=w)))).convert("RGBA"), float)[..., 3] / 255
    o = np.zeros((n + 2*w, n + 2*w)); x, y = int(round(cx - w/2)) + w, int(round(cy - w/2)) + w
    o[y:y+w, x:x+w] = m
    return o[w:w+n, w:w+n]
def blur(a, s):
    r = int(3*s) + 1; k = np.exp(-np.arange(-r, r+1)**2 / (2*s*s)); k /= k.sum()
    for _ in range(2): a = np.apply_along_axis(lambda v: np.convolve(v, k, "same"), 0, a).T
    return a
def down(a):
    h, w = a.shape[0]//SS, a.shape[1]//SS
    return a.reshape(h, SS, w, SS, -1).mean((1, 3))            # plain average of coded values, as a Mac of 2012 does
def icon(name, D=108, pic=140, ox=16, oy=8):
    fam, fn = ICON[name]; k = D / 88.; n = pic*SS
    y, x = (np.mgrid[0:n, 0:n] + .5) / SS
    u, v = (x - ox - D/2)/k, (y - oy - D/2)/k                  # measured units
    r = np.hypot(u, v); dep = (44 - r)*k                       # dep: real pixels inside the edge
    t = np.hypot(u, .6*(v - 90))
    col = np.stack([np.interp(t, T, BODY[fam][:, i]) for i in range(3)], -1)
    pearl = fam == "white"; pure = col.copy()
    m = mask(fn, D*SS, n, (ox + D/2)*SS, (oy + D/2)*SS)
    sh = blur(np.roll(m, int(round(.9*k*SS)), 0), .9*k*SS)*.30 + blur(m, 1.6*k*SS)*.14     # short soft shadow
    top = np.clip((1.5 - 6*(u/42)**2 - v)*k*SS/1.5 + .5, 0, 1)[..., None]                  # hard, curved lower end
    col = col*(1 - top) + upper(fam, u, v)*top
    if not pearl: col *= (1 - sh*(1 - m))[..., None]
    if pearl: ink = np.stack([np.interp(v, (-44, 1.4, 1.5, 40), q) for q in zip(hx("3C3F43"), hx("2A2C2F"), hx("17181A"), hx("303337"))], -1)
    else: ink = np.stack([np.interp(v, (-30, -4, 1.4, 1.5, 12, 26), q) for q in zip(*map(hx, ("FFFFFF", "F7FAFE", "F2F7FD", "E4E8EE", "F2F4F7", "FFFFFF")))], -1)
    if pearl: col += (255 - col)*(blur(np.roll(m, int(k*SS), 0), .4*SS)*(1 - m)*.9)[..., None]   # white lip under dark ink
    col += (ink - col)*m[..., None]
    ang = np.degrees(np.arcsin(np.clip(-v/np.maximum(r, 1e-6), -1, 1)))
    wid = np.clip((dep - 1.0)/.3, 0, 1)*np.clip((np.interp(ang, (0, 55, 90), (2.2, 2.3, 3.4)) - dep)/np.interp(ang, (50, 90), (.5, 1.4)), 0, 1)
    col += (255 - col)*(np.interp(ang, RIMA, RIMW)*(ang > -4)*wid*1.5)[..., None]
    edge = np.clip((1.05 - dep)/.3, 0, 1)[..., None]                                        # 1 px outline: body without gloss
    col = col*(1 - edge) + pure*np.interp(ang, (-90, -20, 90), (.76, .90, .90))[..., None]*(.88 if pearl else 1)*edge
    disc = np.clip(.5 + dep*SS, 0, 1)
    s = blur(np.clip(.5 + (41 - np.hypot(u, v - 7))*k*SS, 0, 1), 7*k*SS)*.33                # the only drop shadow
    al = disc + s*(1 - disc)
    c = col*disc[..., None]                                                                # shadow is black: premultiplied
    o = down(np.dstack([c, al*255])); A = o[..., 3:]/255
    return np.dstack([np.where(A > 0, o[..., :3]/np.maximum(A, 1e-6), 0), A*255])

# --- 5. small signs ------------------------------------------------------------------------------
def small(fn, size, pic, top, bot, step=None, shadow=0.):
    """One flat or steel sign. step=(c1, c2): hard change of colour at half height, as the transport has."""
    n = pic*SS; m = mask(fn, size*SS, n, n/2, n/2); v = (np.mgrid[0:n, 0:n][0] + .5)/n
    y0 = np.nonzero(m.max(1) > .5)[0]; lo, hi = y0[0]/n, (y0[-1] + 1)/n; q = (v - lo)/(hi - lo)
    st = [(0, top), (1, bot)] if not step else [(0, top), (.495, step[0]), (.505, step[1]), (1, bot)]
    c = np.stack([np.interp(q, [s[0] for s in st], [hx(s[1])[i] for s in st]) for i in range(3)], -1)
    s = np.roll(m, -SS, 0)*shadow; al = m + s*(1 - m)
    o = down(np.dstack([c*m[..., None], al*255])); A = o[..., 3:]/255
    return np.dstack([np.where(A > 0, o[..., :3]/np.maximum(A, 1e-6), 0), A*255])
def s_prev(): return rect(-33, -28, 9, 56) + poly([(4, -28), (4, 28), (-23, 0)]) + poly([(33, -28), (33, 28), (6, 0)])
def s_next(): return g(s_prev(), "scale(-1 1)")
def s_pause(): return rect(-26, -37, 18, 74) + rect(8, -37, 18, 74)
def s_play(): return poly([(-27, -37), (37, 0), (-27, 37)])
def s_repeat():
    h = '<path d="M-29 10 C-37 -4 -30 -17.5 -17 -17.5 H16" fill="none" stroke="#fff" stroke-width="11"/>' + poly([(13, -32.5), (38, -16.5), (13, -.5)])
    one = cut(h, line([(-41, 24), (-16, 5)], 5)); return one + g(one, "rotate(180)")
def s_shuffle():
    up = '<path d="M-41 18 H-30 C-10 18 -7 -18 13 -18 H22" fill="none" stroke="#fff" stroke-width="11.5"/>' + poly([(20, -33), (43, -18), (20, -3)])
    dn = '<path d="M-41 -18 H-30 C-10 -18 -7 18 13 18 H22" fill="none" stroke="#fff" stroke-width="11.5"/>' + poly([(20, 3), (43, 18), (20, 33)])
    return cut(dn, '<path d="M-41 18 H-30 C-10 18 -7 -18 13 -18 H22" fill="none" stroke="#fff" stroke-width="20"/>') + up
def s_list(): return "".join(rect(-38, y-3.5, 7, 7) + rect(-22, y-3.5, 60, 7) for y in (-22, 0, 22))
def s_heart(): return g(favourites(), "scale(1.55)")
def s_chevron(): return line([(-13, -26), (13, 0), (-13, 26)], 13)
def s_speaker(w): return lambda: poly([(-40, -11), (-25, -11), (-6, -28), (-6, 28), (-25, 11), (-40, 11)]) + "".join(arc(-8, 0, 15 + 13*i, -48, 48, 6) for i in range(w))
def knob(D=32, pic=40):
    """Turned metal: light wedges around the centre, dark line, short shadow."""
    n = pic*SS; y, x = (np.mgrid[0:n, 0:n] + .5)/SS - pic/2; y = y + 2; r = np.hypot(x, y); a = np.arctan2(y, x)
    l = 205 + 34*np.cos(2*(a - math.pi/2))**3 + 10*np.cos(6*a + .6) - 14*(y/(D/2))
    l = l*(1 - .35*np.clip((r - D/2 + 1.3)/.6, 0, 1)) + 30*np.exp(-((r - D/2 + 2.3)/.6)**2)*(y < 0)
    d = np.clip((D/2 - r)*SS + .5, 0, 1); s = blur(np.clip((D/2 - np.hypot(x, y - 2))*SS + .5, 0, 1), 1.6*SS)*.55
    al = d + s*(1 - d); o = down(np.dstack([np.repeat((np.clip(l, 0, 255)*d)[..., None], 3, 2), al*255])); A = o[..., 3:]/255
    return np.dstack([np.where(A > 0, o[..., :3]/np.maximum(A, 1e-6), 0), A*255])
STEEL = dict(top="FFFFFF", bot="A9A9A9", step=("BEBEBE", "949494"), shadow=.75)     # transport
LIST = dict(top="6E737A", bot="858C96")                                             # Music menu
BLUE = dict(top="7FAAF2", bot="2A62D8")                                             # play, pause in the light bar

# --- 6. proof pictures ---------------------------------------------------------------------------
def put(cv, p, x, y, mul=1.):
    h, w = p.shape[:2]; d = cv[y:y+h, x:x+w]; a = p[:d.shape[0], :d.shape[1], 3:]/255
    d[:] = d + (p[:d.shape[0], :d.shape[1], :3]*mul - d)*a
def home(names, labels, font, bg, page=0):
    cv = np.ones((480, 360, 3))*hx(bg)
    for i, nm in enumerate(names): put(cv, icon(nm), (31, 189)[i % 2], 28 + 142*(i//2))
    im = Image.fromarray(np.clip(cv + .5, 0, 255).astype(np.uint8)); d = ImageDraw.Draw(im); f = ImageFont.truetype(font, 18)
    def text(s, x, y):
        for dy, c in ((1, (0, 0, 0)), (0, (255, 255, 255))): d.text((x, y + dy), s, font=f, fill=c, anchor="ms")
    for i, s in enumerate(labels): text(s, (101, 259)[i % 2], 164 + 142*(i//2))
    text("9:41 AM", 180, 21)
    d.rectangle((324, 9, 347, 20), outline=(255, 255, 255)); d.rectangle((326, 11, 345, 18), fill=(255, 255, 255)); d.rectangle((348, 12, 349, 17), fill=(255, 255, 255))
    for i in (0, 1): d.ellipse((168 + 16*i, 463, 175 + 16*i, 470), fill=(255,)*3 if i == page else tuple(int(v*.45 + 255*.55) for v in hx(bg)))
    return im
if __name__ == "__main__":
    out, font = sys.argv[1], sys.argv[2]
    P1 = (["music", "now_playing", "playlists", "folders", "equalizer", "settings"], ["Music", "Now Playing", "Playlists", "Folders", "Equalizer", "Settings"])
    P2 = (["favourites", "recent", "search", "bluetooth", "wifi", "usb"], ["Favourites", "Recent", "Search", "Bluetooth", "Wi-Fi", "USB"])
    home(*P1, font, "3B3B3B").save(out + "/home_1.png"); home(*P2, font, "3B3B3B", 1).save(out + "/home_2.png")
    home(*P1, font, "2F9EA1").save(out + "/home_1_teal.png")
    cv = np.ones((480, 360, 3))*59; im = None                         # all 12 on one 360 x 480 screen, smaller discs
    for i, nm in enumerate(P1[0] + P2[0]): put(cv, icon(nm, 78, 102, 12, 6), 9 + 120*(i % 3), 26 + 113*(i//3))
    im = Image.fromarray(np.clip(cv + .5, 0, 255).astype(np.uint8)); d = ImageDraw.Draw(im); f = ImageFont.truetype(font, 14)
    for i, s in enumerate(P1[1] + P2[1]):
        for dy, c in ((1, (0, 0, 0)), (0, (255,)*3)): d.text((60 + 120*(i % 3), 125 + 113*(i//3) + dy), s, font=f, fill=c, anchor="ms")
    for dy, c in ((1, (0, 0, 0)), (0, (255,)*3)): d.text((180, 18 + dy), "9:41 AM", font=f, fill=c, anchor="ms")
    im.save(out + "/home_12.png")
    cv = np.ones((300, 1000, 3))*59
    for i, nm in enumerate(["lock", "cover_flow", "clock", "songs", "albums", "artists", "genres"]): put(cv, icon(nm), 140*i + 10, 10)
    Image.fromarray(cv.astype(np.uint8)).crop((0, 0, 1000, 150)).save(out + "/extra.png")
    cv = np.ones((190, 640, 3))*255; cv[:70] = np.linspace(60, 36, 70)[:, None, None]; cv[70:120] = (76, 72, 70)
    for i, f in enumerate((s_prev, s_pause, s_play, s_next)): put(cv, small(f, 52 if i in (1, 2) else 60, 56, **STEEL), 20 + 90*i, 8)
    put(cv, knob(), 400, 16); put(cv, knob(26, 34), 460, 18)
    for i, f in enumerate((s_repeat, s_shuffle, s_heart, s_list)): put(cv, small(f, 38, 40, "FFFFFF", "FFFFFF", shadow=.5), 20 + 70*i, 75)
    for i, f in enumerate((s_repeat, s_shuffle, s_heart)): put(cv, small(f, 38, 40, "8FD8FF", "2FA4F0", shadow=.5), 320 + 70*i, 75)
    for i, f in enumerate((playlists, artists, albums, songs, genres, folders, settings, favourites, recent, search)): put(cv, small(f, 52, 40, **LIST), 10 + 46*i, 135)
    put(cv, small(s_chevron, 26, 24, "7A7A7A", "7A7A7A"), 480, 143); put(cv, small(s_speaker(3), 30, 32, "2A2A2A", "2A2A2A"), 510, 139); put(cv, small(s_play, 18, 20, **BLUE), 550, 145); put(cv, small(s_pause, 16, 20, **BLUE), 580, 145)
    Image.fromarray(np.clip(cv, 0, 255).astype(np.uint8)).save(out + "/small.png")
~~~
