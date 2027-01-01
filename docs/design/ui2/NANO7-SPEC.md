# NANO7-SPEC: the real iPod nano 7 look and motion, in numbers

Numbers to copy the *feel* from, for our 360 x 480 screen. Text only: no Apple
picture, font or icon is in this repo, and none may be added. Our art must be
drawn from scratch; these numbers say how light, shadow and motion behave.

## 0. Where the numbers come from

| Label | Meaning |
|---|---|
| (M) | measured: read from the pixels of a capture |
| (F) | fitted: a formula fitted to measured pixels, error given |
| (E) | by eye on an enlarged capture, about +-2 px |
| (P) | proposed for our player, not measured |

- Source: screen captures, 240 x 432, of the real nano 7 software running in an
  emulator. They are 8 bits per colour, so they do not show what the real panel
  does to colour or brightness.
- Motion source: saved frames with the emulator's own clock. One frame is
  16.92 ms (59.1 Hz) (M). **The times are emulator time. Nobody has compared them
  with a real nano 7.** Positions per frame are exact.
- "y 133-144" means first and last pixel row, both included. "Baseline row" is the
  last row of a capital letter.
- Colours are RRGGBB. Gradients are written y:RRGGBB and are straight between
  stops. White or black "at 40 %" means that much opacity.
- Known emulator faults, not design: the small bite in the page dots, and a
  dialog drawn differently in one early session. Both were left out.

## 1. What makes it look deep

1. **Light comes from above, always.** Bright top edge, darker body, shadow below.
2. **Glass has a hard edge.** Gloss stops at one sharp curved line near the middle;
   it does not fade out. Round icons, tiles and dialogs use a curve, buttons a
   straight line.
3. **Every surface has a 1 px light line and a 1 px dark line** where it meets the
   next one.
4. **Colour glows from below.** Icons are brightest at the bottom centre and darkest
   at the sides in the middle.
5. **Shadows are short and soft:** 7 px down, about 7 px blur, 33 % black.
6. **Text is bold for names, regular for details.** White text on colour has a hard
   1 px dark line; black text on white has none.
7. **Two materials:** dark Home and Clock, bright lists and empty pages.

## 2. Screen frame and status bar

```text
240 x 432 (M)                        y
7:04 PM                  [batt]      0 - 26   bar, icons start at 36
   (Music)      (Videos)             36 - 123  disc 88, centres x 64 and 176
    Music        Videos              133 - 144 label capitals
   (Fitness)    (Podcasts)           164 - 251 row pitch 128
    Fitness      Podcasts            261 - 272
   (Photos)     (Radio)              292 - 379
    Photos       Radio               389 - 400
             o o                     418 - 424 dots, centre y 421
```

| Item (all M) | Value |
|---|---|
| Light bar, y 0-25 | 0:F0F1F2 5:E6E7E8 10:D9DBDC 15:CBCCCD 20:BFC1C2 25:B7B9BA |
| Line under light bar, y 26 | 525354; content starts at y 27 |
| Dark bar (Fitness, Stopwatch, Timer) | 000000, y 0-26, no line |
| Home and Clock | no bar fill; time or nothing over the page background |
| Title in bar | bold 16, left edge x 11, capitals y 7-18, no shadow |
| Title, light / dark bar | 000000 / FFFFFF; Stopwatch and Timer centre it |
| Home time | bold 16.5, centred, FFFFFF, 1 px black line below |
| Battery frame | x 209-232, y 7-18 (24 x 12), 1 px line, nub 2 px at x 233-234 |
| Battery on light bar, green fill | 8:A4D08A 9:DDF8C8 11:A5E07F 12:A1DE7D 13:6BAB46 14:4E932C 17:529830 |
| Battery light bar extras | frame 646364, 1 px light lip F5F5F5 below at y 19 |
| Battery on dark | frame and fill FFFFFF, 1 px gap 454545 |

The green battery is a mini glass object: light top half, hard step at y 12/13,
darker lower half.

## 3. Home

### 3.1 Grid

| Item | Value |
|---|---|
| Plain background | flat 3B3B3B (M). Depth comes from icons and wallpaper |
| Disc | 88 px with soft edge; 86 px fully solid (M) |
| Centres | x 64, 176; y 80, 208, 336; pitch 112 x 128 (M) |
| Picture of one icon with its shadow | 112 x 112; disc 12 px from left and right, 6 from top, 18 from bottom (M) |
| Label | bold 16, FFFFFF, centred on the disc, baseline row 21 px under the last disc row (M) |
| Label shadow, hard | straight down 1 px, black, 100 % (M) |
| Label shadow, soft | about 5 % darkening under the word, fading over about 20 px sideways (M, on a light wallpaper) |
| Page dots | 7 px round, pitch 14, centred on x 119.5, y 421 (M) |
| Dot colours | current FFFFFF; others white at 55 % (M) |

### 3.2 Glass icon as layers

Coordinates are inside the 112 x 112 picture: disc centre (56, 50), radius 44.
Draw in this order.

```text
6  glyph: near white, soft dark line under it
5  rim: 1.5 px light inside the edge, strong on top, weak at the sides
4  outer edge: 1 px darker than the body
3  gloss: white over the top half, hard curved lower end
2  glow: body colour from bottom centre outwards
1  drop shadow: 7 px down, 33 % black
```

**1. Drop shadow (F, error 0.6 of 255).** Black disc, radius 41, moved 7 px down,
gaussian blur sigma 7, opacity 33 %. It leaves 19 % right under the disc (y 96),
10 % at y 100 and 4 % at y 106. At the sides 9 %; above it almost nothing.

**2. Glow (F).** One radial gradient, flattened:

    t = sqrt( (x - 56)^2 + (0.6 * (y - 140))^2 )

The centre is far below the disc (y 140). Small t is the bright bottom, large t
the dark side. Colours at t:

| Hue family | 31 | 41 | 51 | 56 | 61 | 66 |
|---|---|---|---|---|---|---|
| orange | F7C400 | F5B306 | EB9006 | E27B02 | D36400 | C55000 |
| blue | 0AACF8 | 1B9DF7 | 267AF0 | 2666E8 | 2251DD | 1B3CD0 |
| violet | C970F2 | BC5CEA | A741DA | 9332CC | 8026BE | 6D1BAE |
| light blue | 3CE1FA | 35D4FB | 25B7F4 | 1EA3F0 | 188EE9 | 1179DF |
| red | EA655B | E2483C | CD2B20 | BC2116 | A9130A | 980B04 |
| sky blue | 3EC0F3 | 2CB2EC | 0F95E0 | 0585D6 | 0170C8 | 005FBA |
| slate | 6D84A1 | 637996 | 4F637D | 455970 | 3C4D63 | 334357 |
| near black | 334249 | 2F3B3F | 262E30 | 20272A | 1C2325 | 181F22 |
| brown | A65A38 | A05837 | 8C4B31 | 7F442D | 6F3925 | 602C1C |

Rule behind the table: brightness about doubles from side to bottom, **and the
hue moves**: orange goes from red-orange to yellow, blue from royal to cyan. A
plain lighter/darker version of one colour looks like plastic.

The white clock icon is the exception: EAEAE9 to F1F1F1 at the bottom, C0C0C0 at
the sides in the middle.

**3. Gloss (F).** White, opacity falling in a straight line with y:

    opacity = 0.67 - 0.0154 * (y - 12)        y 12: 67 %   y 30: 39 %   y 48: 11 %

- It is a few points weaker at the sides (y 26: 47 % near the centre, 45 % at the edge).
- It **stops at once** on this curve, lowest in the middle:
  ycut = 51.5 - 6 * ((x - 56) / 42)^2. That is y 51 at the centre, y 45 at the edge,
  an arc of radius about 150 px bulging down.
- The jump on that line is about 20 of 255 on coloured icons, 12 on the near black
  one and 28 on the white one (M).

**4. Outer edge (M).** The last pixel is darker than the body: bottom F2C600 to
DBB000, about 10 %. A few icons have a clearly tinted top edge (orange BE722D).

**5. Rim (M).** 1.5 px wide, just inside the edge.

| Place | Rim | Body next to it | White added |
|---|---|---|---|
| top centre | F9F5F1 | F1E2D2 then EFDDCA | 90 % falling to 80 % over 4 px |
| 60 degrees up | F3E8DE | E2C0A3 | about 60 % |
| 30 degrees up | D29C80 | D18B66 | about 15 % |
| side | B15E32 | BD4500 | about 16-20 % |
| lower half | none that can be seen | | 0 % |

**6. Glyph (M).** FFFFFF at the top, F3F8FE (very light blue) just above the gloss
line, a small drop to E5E9EE just below it, back to FFFFFF lower down. So the glass
lies over the glyph too. Shadow (F, rough): 1 px down, blur 1 px, 20-25 % black.
The glyph fills 45-55 % of the disc width.

**How good the recipe is.** Layers 2 and 3 alone, compared with nine real icons away
from the glyph: average error 1.2-4.4 of 255 in the lower half and 3.8-7.5 in the
upper half. Good enough to guide new art, not a copy.

### 3.3 Pressed

The whole icon, glyph too, is multiplied by **0.76** (M). The label, the shadow and
the other icons do not change. No scaling, no ring. This can be one table lookup.

## 4. Lists

### 4.1 Grouped (Settings)

| Item (M) | Value |
|---|---|
| Background | vertical stripes, period 7 px: 2 px CBD2DA, then C5CCD4 C6CDD5 C4CBD3 C5CCD4 C5CCD4 |
| Group box | x 5-234 (230 wide), 1 px line 9D9D9D, fill FFFFFF, radius 10 |
| First group | top line y 32, 5 px under the bar |
| Gap between groups | 10 px of background |
| Row | 57 px + 1 px separator = **58 px pitch** |
| Separator | D8D8D8, 1 px, full width inside the box |
| Title | bold 19, 000000, left x 17, capitals y +19 to +32 from the row top |
| Two lines | title capitals y +8 to +21; detail regular 16, 666970, y +32 to +44 |
| Chevron | 8 x 13 px, 727272, x 221-228, centred in the row, arms 3-4 px thick |
| Section header | bold, about 16 (E), 556574, x 17, capitals y 112-123, next box at y 134 |
| Disabled title | light grey, about B2B2B6 |
| Checked row (Language) | title and check mark 236CC4, check at the right |
| Shadow under the box | none. The 1 px grey line does the work |

**Selected row (M).** Full row, white title and white chevron:

    y 0:96C5DA (light line)  1:09A3E1  ...  56:0164D3  57:004386 (dark line)

Straight gradient between 09A3E1 and 0164D3. After coming back, the blue fades out
(section 9.4).

### 4.2 Plain (Music menu)

White page, same 58 px pitch, D8D8D8 line across the whole width, bold 19 title (M).
In the one capture we have, titles start at x 41, which leaves about 31 px for a
small picture that was missing there. Long song lists were not captured.

### 4.3 Header strip with a button (Language)

| Item (M) | Value |
|---|---|
| Strip y 27-74 | 27:CDD4DF (light line) 28:AFBBCC 38:9DADC1 49:899CB4 50:8397B0 62:778CA8 73:6D84A2 74:2D3642 (dark line) |
| Button box | x 125-235, y 33-66, radius 5 |
| Button blue | 33:2A354D 34:5F7BB8 35:769AE9 42:5785E5 49:3970E0 **50:2562DD** 65:2463DE 66:1B48B1, light lip A8B6C8 at y 67 |
| Button text | bold 16, FFFFFF, 1 px dark line **above** the letters |

The step between y 49 and 50 is the glass edge, straight here.

### 4.4 Switch

57 x 33 px, x 172-228, y 45-77 in a 57 px row (M). Blue track:
45:234D96 47:2B5EB2 51:3574D8 61:3F83E9 **62:4D8DEC** 75:6FA6F5 77:6090D7.
The dark top is an inner shadow; the left edge has it too. Knob: 15 px wide at the
right, 47:CFCFCF 62:E5E5E5 74:F7F7F7 (M), line 8D8E8E. "ON" is bold, about 14 (E), white.

## 5. Empty page

| Item (M) | Value |
|---|---|
| Background y 27-431 | FFFFFF to D5D6D7, straight |
| Picture | flat symbol pressed into the page, about 126 px wide, centre y about 190 |
| Picture fill | top CFD5DE to bottom B8C2CE |
| Picture edges | 1 px ACB7C5, next px BDC6D1 inside; 1 px F8F9F9 light lip below |
| Title | bold 16.5, 707F91, centred |
| Text | regular 14, 5E6B7E, centred, line pitch about 15.5 |
| Place | text block ends near y 405: picture high, words low |

## 6. Dialog

| Item (M) | Value |
|---|---|
| Page behind | multiplied by 0.395 (60 % black) |
| Box | x 11-228, y 152-270 (218 x 119), radius 9 |
| Rim | 2 px DADCE2 |
| Body | 202D4D, about 95 % solid (the page shows through faintly) |
| Gloss | 154:878E9F 160:777F92 169:555F77 then a hard end |
| Gloss end | curve: y 170 near the side, y 176 in the middle |
| Shadow | black, 54 % just below the box, 13 % 8 px lower; 25-30 % at the sides; 20 % on top. About 3 px down, sigma 4 |
| Text | regular 16.5, FFFFFF, line pitch 18, 1 px dark line **above** the letters |
| Button box | x 18-221, y 225-262, radius 4; gap to the rim 5 px |
| Button | 225:0A142E 226:ECEDF0 227:C1C5CD 235:9097AB 243:646F8B **244:444E67** 262:576382 263:060F27 264:4B566F |
| Button text | bold 16.5, FFFFFF, 1 px 3C3C3C line above |
| Button pressed | 227:6B6D72 243:313545 **244:212632** 260:2B2F3F: same shape, about half as bright |

Direction rule: on **Home** the 1 px text line is below the letters (they stand
out). In **dialogs and buttons** it is above (they are cut in).

## 7. Clock

All on 000000. Centre (120, 217).

| Item | Value |
|---|---|
| Date | regular 19.5, FFFFFF, centred, capitals y 41-54 (M) |
| AM/PM | regular 20, y 379-392 (M) |
| Hour mark | 3 x 7 px white, from 108 to 114 px from the centre (M) |
| Minute mark | about 2 x 3 px grey, same ring (E) |
| 12, 3, 6, 9 | 21 px tall, semi-bold, a softer face than the rest of the system (M height) |
| Hour hand | about 8 px wide, 62 long, rounded, F4F4F4 (E) |
| Minute hand | about 4 px wide, 113 long, FFFFFF (E) |
| Second hand | about 2 px, 112 long plus a 20 px tail, BF1900, hub 6 px D93E26 (E, colours M) |

The second hand glides; it does not tick (seen in the frames).

## 8. Other materials worth having

**Volume panel (M).** 148 x 148, x 46-193, radius 10, black at 58 %. White speaker
with a short shadow. Bar 132 x 11 with a 1 px C1C1C1 line and round ends, inner
fill 7 px tall F9F9F9, empty part 585858.

**Dark panel with a shelf (Stopwatch).** 27:737374 (light line) 28:636364 to
110:333334, **hard step to 111:141415**, then to 216:19191A. A ruled plate below:
a dark centre glow (282B2C at the edges, 3B3E41 in the middle) with grooves every
43 px: 1 px 1A1B1C, then 1 px 414243.

**Big glass button, green (M).** x 9-111, y 161-201: 162:C6FBC6 163:7BF27B 170:64CF64
181:399539 **182:09850B** 200:038C03 201:037703.
**Grey:** 162:F1F1F1 163:DCDCDC 181:999999 **182:828282** 200:979797.

**Picker wheel (Timer, M).** 42:090909 to 117:424344, mirrored below. Selection band
y 119-171: line AFAFAF, 120:7A7B7C 145:68696A **146:4F5051** 170:4A4B4D, line 565758,
then 272727 as its shadow.

**Square tile (Fitness, M).** 100 x 100, gap 12, radius about 11:
165:FFDACB 169:FDA18A 180:F08D73 205:D25D3B **207:C7350A** 214:C32E00 230:C92F00
259:E34806. The curved gloss end is about 8 px lower in the
middle (E, the glyph hides it).

Shared pattern for all glass: light line, 45-50 % of the height going from light to
medium, hard step down, then slowly lighter again to the bottom.

## 9. Motion

Frame = 16.92 ms of emulator time. "Quad out" is 1 - (1 - u)^2: fast start, soft end.

| Change | What moves | Time | Curve | Fit error |
|---|---|---|---|---|
| Home to app | page grows from the centre | 275 ms | quad out | 0.3 % |
| same | Home fades to black behind it | 270 ms | straight | 0.7 % |
| Home button | page shrinks to the centre | 245 ms | straight | 0.4 % |
| same | page fades out | 245 ms | straight | |
| same | icons fly in from outside | 320-340 ms | quad out | 0.4 % |
| Let go of a back or page swipe | rest of the way | about 200 ms for 67-74 px | nearly straight | 1.3 % |
| Blue row after coming back | fades to white | 300 ms | quad out | 0.3 % |
| Dialog in | dims, then pops | 270 + 330 ms | with overshoot | |
| Dialog out | fades, no scaling | 280 ms | straight | |

### 9.1 Home to app

```text
frame     6   7   8   9  10  11  12  13  14  15  16  17  18  19  20
width px 47  73  98 119 140 158 175 189 202 213 222 229 235 238 240
Home %   90  83  76  71  64  58  53  46  39  34  27  20  ..  ..  ..
```

Frame 0 is the pressed icon; growth starts near frame 4. ".." is covered by the
page; the straight line would reach 0 at frame 20. The page is solid the
whole time. It grows from the **screen centre**, not from the icon. Home does not
move, it only darkens. At the end the page meets a black surround, not Home.

### 9.2 Home button (and page closing)

```text
frame        1    2    3    4    5    6    7    8    9   10   11   12   13
page high  363  333  303  273  243  213  185  155  125   95   67   37    7
icon off    95   85   76   67   58   50   44   37   31   25   20   16   12

frame       14   15   16   17   18   19
icon off     8    6    3    2    1    0
```

- "icon off" is how far the middle-left icon is from its place, in px.
- All icons move on straight lines from outside the screen, away from the centre:
  position = centre + s * (place - centre). s is 2.70 at frame 1, 1.45 at frame 10,
  1.05 at frame 16, 1.00 at frame 19. Icons do not change size and do not fade.
- The page shrinks about 30 px per frame and is a ghost by the time icons arrive.
- Time, battery, background and dots are there from the first frame, at rest.

### 9.3 Back swipe

Top page follows the finger 1:1; Home lies still below and gets lighter:

    Home brightness = 0.5 + 0.5 * (page x / 240)

(M: x 11: 0.525, x 89: 0.678, x 166: 0.847, x 240: 1.) **No shadow at the page edge,
no movement of Home.** After letting go at x 173, per frame:
181 187 194 200 207 212 218 224 229 235 239 240. About 6 px per frame, then it stops.

### 9.4 Inside an app (Settings, one level back)

The two pages move **side by side**, touching, at the same speed. The title in the
bar changes at once, on the first frame, and the bar itself never moves. When the
page rests, the blue row stays for 1-2 frames, its text turns black at once, and the
blue fades (% left):

```text
frame  0  1  2  3  4  5  6  7  8  9 10 11 12 13 14 15 16 17
left  95 84 74 64 55 48 40 33 27 22 16 12  9  6  3  2 .4  0
```

Going forward was only seen in a small overview picture: the row turns blue, then
both pages move left together. No timing for it.

### 9.5 Page swipe on Home

Icons and labels follow the finger; time, battery, background and dots stay still.
After letting go: 5-7 px per frame (M: 37 32 25 18 11 4 for the edge of one icon), at
rest after 11 frames (185 ms). The dot changes **at the end**, when the page rests.

### 9.6 Dialog

```text
frame       37 . . 52 | 53  54  55  56  57  58  59  60  61  62  63  64 65-67 68-71
page %     100 . . 53 | 41  40  40  40  40  40  40  40  40  40  40  40    40    40
box width             | 94 118 146 175 196 213 224 230 232 228 224 220 218-213 216-220
```

First the page dims for 16 frames. Then the box grows from 43 % to 105 % (frame 61),
dips to 97 % (frame 67) and rests at 100 % (frame 71). It fades in during the same
time. Dismiss: box and dimming fade together in 16 frames.

## 10. From 240 x 432 to our 360 x 480

Our screen is 1.5 times wider but only 1.11 times taller. Its pixels are nearly the
same size: about 187 per inch against about 202 (diagonals 3.2 in from reviews and
2.5 in from the published nano size, not measured by us). So **a nano number used
unchanged is already 8 % larger to the eye.** Scaling everything by 1.5 gives a
clumsy screen and loses rows. All of "ours" below is (P).

| Thing | nano 7 | x 1.5 / x 1.11 | Ours | Use of the extra pixels |
|---|---|---|---|---|
| Bar height | 26 + 1 | 40 / 30 | 29 + 1 | track name or play mark on the left |
| Bar text | 16 bold | 24 / 18 | 17-18 bold | longer titles |
| Home columns, centres | 64, 176 | 96, 264 | **96, 264** | wallpaper between the columns |
| Home rows, centres | 80 208 336 | / 89 231 373 | **88 230 372** | 142 px pitch |
| Icon disc | 88 | 132 / 98 | **100** (96-104) | finer rim and glyph, not a bigger grid |
| Icon picture with shadow | 112 | / 124 | 128 x 128 | disc 14 left and right, 7 top, 21 bottom |
| Gloss end below disc top, centre / edge | 45 / 39 | / 50 / 43 | 51 / 44 | keep the curve, radius about 170 |
| Rim | 1.5 px | 2.2 / 1.7 | 1.5-2 px | do not make it thicker |
| Disc shadow | +7, sigma 7 | / 8, 8 | +8, sigma 8, 33 % | inside the picture |
| Label | 16 bold | 24 / 18 | 17-18 bold | baseline 22-23 px under the disc |
| Page dots | 7, pitch 14, y 421 | / 8, 16, 468 | 8, pitch 16, y 467 | |
| List row pitch | 58 | 87 / 64 | **58-60** | 7 to 8 rows; the nano shows 7 |
| List title | 19 bold | 28 / 21 | 20 bold | room for a value at the right |
| List detail | 16 regular | 24 / 18 | 16 regular | |
| Group box x | 5-234 | 7-352 | 8-351 | keep the margin small |
| Group radius | 10 | 15 / 11 | 10-11 | |
| Group gap | 10 | / 11 | 11 | |
| Title inset | 12 in the box | 18 | 14 | cover 44-48 px before the title in music lists |
| Chevron | 8 x 13 | 12 / 14 | 9 x 14 | |
| Stripes | 7 px | | 8 px | 8 divides evenly into whole words |
| Selected row | 58 | | row height | same gradient, dithered |
| Dialog box | 218 x 119 | 327 / 132 | 284 wide, height by text | text on fewer lines, dimmed page stays visible |
| Dialog button | 204 x 38 | 306 / 42 | 46 high | two buttons side by side |
| Dialog text | 16.5 | / 18 | 17-18 | |
| Clock ring radius | 114 | 171 / 127 | 150 | width allows it; date above, AM/PM below |
| Volume panel | 148 | 222 / 164 | 164 | add the number |
| Switch | 57 x 33 | / 63 x 37 | 62 x 34 | |
| Empty picture | 126 wide | 189 / 140 | 150 wide | |
| Swipe dimming | 0.5 + 0.5 x/240 | | 0.5 + 0.5 x/360 | |
| Settle speed | 6 px/frame | | 9 px/frame | same 200 ms |
| Icon fly-in, s | 2.70 to 1 | | same s | same 320 ms |

**Where the extra width should go:** values in settings rows, covers in lists,
longer titles, wallpaper. **Where it should not go:** thicker lines, a wider gloss
edge, larger text everywhere, more icon columns.

**Three columns also fit.** At nano size (88 px discs, 112 x 128 pitch) nine icons
need 336 x 384 px. It is denser and no longer looks like a nano 7. Keep 2 x 3.

### What this means for drawing (P)

- All of sections 2 to 8 can be ready-made pixels: icon pictures with their shadow
  inside, 9-slice boxes, 1 px wide gradient strips, a cached page background.
- Our screen has 5-6 bits per colour. The bar gradient has only about 8 steps of red
  in 26 rows, so **gradients need dithering when the art is made**.
- Pressed (x 0.76), swipe dimming (0.5 to 1) and the dialog (x 0.395) are one
  multiplication per pixel. Back swipe dims every visible Home pixel on each frame.
  If that costs too much, use 4-8 steps.
- Home to app needs a full-screen scaled picture each frame; the nano has graphics
  hardware for that. Measure before promising it. The icon fly-in needs no scaling
  and carries most of the feeling.
- Order of value, in my judgement: glass icons with shadow and label line;
  bright grouped lists with the blue row; glass bar and buttons; icon fly-in; blue
  fade; dialog pop; zoom.

## 11. Text face

Sizes were found by matching word widths with the system's own font, outside the
repo: Helvetica, bold and regular. They are right to about half a pixel. It may not
be shipped. Ours needs a free face with **similar width and weight**: capitals about
0.72 of the size, closed shapes, real bold. Arimo and Liberation Sans 2 are made to
the widths of Arial, which are close to these; check their licence files before use.
I did not test any replacement.

| Use | Weight | Size |
|---|---|---|
| bar title, icon label | bold | 16 |
| list title | bold | 19 |
| list detail | regular | 16 |
| empty page title / text | bold / regular | 16.5 / 14 |
| dialog text / button | regular / bold | 16.5 |
| clock date | regular | 19.5 |
| tile label (Walk, Run) | bold | 20 |

## 12. Not measured

- Now Playing, song lists, album lists with covers, keyboard, photos and video
  controls: the captures have no music library.
- Scrolling: friction, rubber band and scroll bar.
- Swipes that are let go early and go back.
- The real duration of anything on real hardware.
- Real panel colour and brightness, and how any of this looks on our player.
- Nothing here was drawn or run on the HiBy R3 Pro.
