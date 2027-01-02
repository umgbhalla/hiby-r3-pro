# Lettering: what the nano uses, and what we should use

Date 2027-01-02. Research only: no code was changed and nothing ran on the player.

**A second check found mistakes: where `look-check.md` differs, it wins.** One licence step is missing here:
every firmware or app download must also offer the cut font and the change note, not only the repo.

**seen** = read from the pixels of a picture. **manual** = measured in a picture of Apple's guide.
**source** = read in a file or licence. **inferred** and **(proposed)** are not checked.

## 1. Short answer

1. The nano 7 draws **Helvetica**, Bold for names and Regular for details. We can now repeat its text
   pixel for pixel (error 1 to 2 %), so sizes below are exact, not estimates.
2. It uses **no hinting, no pair correction (kerning), no letter spacing, no gamma, no thickening**.
   Every letter step is rounded to a whole pixel. That is what our drawing code already does.
3. Our text looks foreign for four reasons: another typeface (Inter), **hinting** in our bake, second
   lines too small, and the dark 1 px line on the **wrong side** in Now Playing.
4. Pick: **TeX Gyre Heros**. At the same size its letter steps are **the same whole pixels as the
   nano's** in every size checked. Greek and Cyrillic come from **Arimo**, drawn 4 % larger.
5. Cost: one new baked file, +3 KB of letters, +78 KB for other scripts, no extra time per frame.

```text
pixel error against nine real words (0 = same picture)

0.095  ##            TeX Gyre Heros, the nano's way        <- pick
0.173  ###           Arimo or Liberation Sans, same way
0.378  ########      Nacelle
0.457  #########     Inter, without hinting
0.527  ###########   Inter as we ship it today
```

The proof pictures hold crops of Apple pictures, so they are not in the repo.

## 2. What the nano 7 draws

Method: words cut out of 240 x 432 emulator captures, compared with the same words drawn by FreeType
from the Mac's own Helvetica, whole sizes 11 to 22, five hinting modes, three ways to place letters.
"No hinting, whole-pixel steps" won every time. With hinting the error is 10 times larger.

| Text | Face, size | Colour | Dark or light line | Error | From |
|---|---|---|---|---|---|
| Bar title | Bold 17 | 000000 | white below, about 20 % (weak fit) | 0.02 | seen |
| Time on Home | Bold 17 | FFFFFF | black 1 px **below**, 100 % | 0.30 * | seen |
| Time on Now Playing | Bold 17 | FFFFFF | black 1 px **above**, about 60 % | 0.06 | seen |
| Home label | Bold 17 | FFFFFF | black 1 px **below**, 100 % | 0.31 * | seen |
| Row title, music lists | Bold 20 | 000000 | none | 0.01 | seen |
| Row title, settings | Bold 19 | 000000 | none | 0.01 | seen |
| Connected device | Bold 19 | 236CC4 | none | 0.01 | seen |
| Row not available | Bold 19 | B2B4B7 | none | 0.01 | seen |
| Row second line | Regular 18 | about 777777 | none | 0.06 to 0.25 ** | manual p. 18, 22, 53 |
| Section header | Bold 17 | 556574 | **none** | 0.02 | seen |
| Foot line ("Now Discoverable") | Regular 17 | about 58616F | none visible | 0.18 ** | manual p. 53 |
| Now Playing title | Bold 16 | FFFFFF | black 1 px **above**, 100 % | 0.06 | seen |
| Now Playing artist, album | **Bold 13** | A9A9A9 | black 1 px **above**, 100 % | 0.09 to 0.14 | seen |
| Song times | Bold 14 or 15 | FFFFFF | dark, side not clear | 0.10 ** | manual p. 18 |
| "3 of 14" | Regular 15, Bold 15 as close | FFFFFF | dark, side not clear | 0.20 ** | manual p. 18 |
| Toolbar button | Bold 16 or 17 | FFFFFF | dark above | 0.17 to 0.22 ** | manual p. 22 |
| Dialog text, dialog button | **Bold 17** | FFFFFF | black 1 px **above**, 100 % | 0.18 * | seen |
| Empty page title | Bold 17 | 707F91 | none | 0.02 | seen |
| Empty page text | Regular, about 14.3 | 5E6B7E | none | 0.03 | seen |

\* The dark line under or over the word is part of this error; with it drawn the picture matches.
\*\* The guide's pictures are shrunk to 188 px and JPEG, so the size is good to about 1 px.

Two notes:

- The guide of 2015 shows the three Now Playing lines at almost one size (title 15, artist and album
  16, all Bold). The capture shows 16 and 13. The capture is exact, so I follow its order; why they
  differ is unknown.
- "You can sync music from iTunes" has word gaps about 2 px narrower than normal. I think the nano
  squeezes a line that is too long before it shrinks or cuts it (inferred from this one line).

**Corrections to `NANO7-SPEC.md`:** label and bar are 17, not 16; music rows are 20, only settings
rows are 19; dialog text is Bold, not Regular; Now Playing was not measured there.

### Shape in numbers (measured on the font, share of capital height)

| | Bold | Regular |
|---|---|---|
| Capital height / size | 0.720 | 0.717 |
| Small letter height | 0.738 | 0.729 |
| Stem of n and l | 0.193 | 0.122 |

In a 58 px row: title capitals 14.4 px (25 % of the row), second line 12.9 px (22 %), title stems
2.8 px. Base lines, as share of the row: one line 0.63, two lines 0.42 and 0.78.

### nano 6

Same face and same habits. [Guide, 2010](https://9to5mac.com/wp-content/uploads/sites/6/2010/09/ipod_nano_6thgen_user_guide.pdf),
pictures of about 250 px for a 240 px screen, sizes good to about 1 px (manual).

| Text | Size | Text | Size |
|---|---|---|---|
| Bar title | Bold 17 | Settings row | Bold 18 to 19 |
| Music row | Bold 20 | Toolbar button | Bold 16 |
| Second line | Regular 17 to 18 | Home label | Bold 14, by word width only |

Large workout numbers are Regular, digits about 51 px high, on both models (closest of 13 faces).

## 3. Free fonts compared

Each font was brought to the same capital height. "Shape" is shared area over total area for 62 letters
and digits (1.0 = identical). "Width" is the length of 15 real screen texts. "Step" is the mean
error of one letter step at 20 px.

| Font, Bold | Shape | a | g | R | G | t | 1 | 7 | Width | Step |
|---|---|---|---|---|---|---|---|---|---|---|
| **TeX Gyre Heros** | **0.94** | .92 | .93 | .94 | .92 | .93 | .93 | .95 | -1.3 % | 0.15 px |
| Nimbus Sans | 0.95 | .94 | .86 | .94 | .94 | .91 | .93 | .95 | -1.3 % | 0.15 px |
| Inter (now) | 0.87 | .92 | .94 | **.72** | .83 | .88 | .82 | .75 | -0.7 % | 0.67 px |
| Nacelle | 0.87 | .90 | .87 | .86 | .92 | .89 | .81 | .80 | -0.2 % | 0.51 px |
| Roboto | 0.86 | .89 | .85 | .71 | .73 | .92 | .84 | .73 | -4.2 % | 0.71 px |
| Inter Display | 0.86 | .84 | .88 | .74 | .85 | .82 | .81 | .76 | -4.4 % | 0.68 px |
| Arimo = Liberation Sans | 0.83 | .80 | .87 | .82 | .83 | .85 | **.63** | .83 | +4.6 % | 0.56 px |
| Giphurs | 0.83 | .79 | .56 | .83 | .89 | .71 | .91 | .75 | -0.4 % | 0.76 px |
| Overused Grotesk | 0.79 | .80 | .78 | .87 | .82 | .77 | .81 | .76 | +5.3 % | 0.97 px |

Regular gives the same order at the top: Heros 0.90, Nimbus 0.90, Nacelle 0.83, Inter 0.83, Arimo 0.79.
In Inter Regular the **R (0.52)** and the **7 (0.62)** are the letters that give it away.

- At the **same size** (not the same capital height) the steps of Heros, rounded to whole pixels, equal
  the nano's for every ASCII character at 13, 16, 17, 18, 19, 20 and 22 px. One exception: "@" in Bold 20.
- Tight letter spacing does not rescue Inter: its text is already the right length. The single letters
  are wrong (M, r, t, 1), and R, G, a, 7 have another form.
- `helmet` on GitHub (OFL) has one weight and is 30 % too wide. Common Sans ships no ready font file.
- Arimo at the same size also has nearly the right steps, because Arial copied Helvetica's widths. Its
  slanted stroke ends (t, a, 1, R) show at 20 px, but far less than Inter does.

By eye in the proof, on a Mac screen: I see no difference between Heros and the guide picture without
zooming in; Inter looks wider, rounder and more spaced; Nacelle is good in capitals but loose in "Composers".

### Licences (I read each text; I am not a lawyer)

| Font | Licence | May be in our public repo |
|---|---|---|
| TeX Gyre Heros 2.004 | [GUST Font License 1.0](https://www.gust.org.pl/projects/e-foundry/licenses/GUST-FONT-LICENSE.txt), which is [LPPL 1.3c](https://www.latex-project.org/lppl/lppl-1-3c.txt) | **yes, with the three steps below** |
| Arimo | [OFL 1.1](https://github.com/google/fonts/tree/main/ofl/arimo), no reserved name in its notice | yes, a cut version may keep its name |
| Liberation Sans 2.1.5 | OFL 1.1, "Liberation" and "Arimo" reserved | yes, but a cut version must be renamed |
| Nacelle 1.000, Giphurs 3.120, Overused Grotesk, Inter | OFL 1.1 | yes |
| Nimbus Sans | [AGPL 3](https://github.com/ArtifexSoftware/urw-base35-fonts/blob/master/LICENSE); exception only for PostScript and PDF | **no** |

LPPL, clauses 6 and 7, in plain words, for a cut or baked Heros:

1. Keep the two original files unchanged in the repo and add the licence text and the download link.
2. Add a short note that says what we changed: "cut to N letters, drawn as 4-bit pictures".
3. Do not suggest that the authors support our version. New names for changed fonts are asked for, not
   required: call ours `ui-heros`.

If the owner does not want this licence: **Arimo for everything**, same sizes, OFL. Second best on
pixels, and then there is no mixing of fonts at all.

## 4. The pick in our pixels

Rule (proposed): the nano's size x **1.10**, because our row is 64 and its row is 58. So each word takes
the same share of its row. It is about 19 % larger in the hand than on the nano, if our panel has
187 pixels per inch (inferred).

```text
one list row          nano 58 px      now 64 px         pick 64 px

title capitals        14.4  25 %      14.6  23 %        16.0  25 %
second line capitals  12.9  22 %      12.4  19 %        14.6  23 %
title stem            2.8 px          2.9 px            3.1 px
"Alone In My Home"    174 px          174 px            188 px
```

Five text faces do everything:

| Face | Styles of UI2-SPEC section 2 | nano x 1.10 |
|---|---|---|
| **Bold 22** | row, row_sel, row_blue, row_dark, row_off, key, lyric, lyric_on | 22.0; settings rows would be 21 |
| **Bold 19** | bar, bar_dark, label, head, button, button_dark, dialog, empty, np_title | 18.7; np_title 17.6 |
| **Bold 16** | np_sub, np_time, switch_on, switch_off, scale | 14 to 16.5 |
| **Regular 20** | sub, sub_sel, sub_dark, dur, dur_dark | 19.8 |
| **Regular 16** | note, dialog_s, empty_s | 15.8; the foot line would be 18.7 |

Bold 40, Bold 64 and Regular 76 keep their size and character list, in Heros.

Everything below is the same for **all** styles, as on the nano:

| Setting | Value |
|---|---|
| Hinting | off (`FT_LOAD_NO_HINTING`). Today: forced autohint |
| Letter step | font width x size, rounded to a whole pixel. Not the hinted step |
| Letter spacing, pair table | 0, none. The three extra fields planned in UI2-SPEC "Placing letters" are not needed |
| Gamma, thickening | none. Heros Regular has 3 % less ink than Helvetica; +0.06 px only moves the error from 0.117 to 0.112 |
| Equal-width digits | free: all ten digits have one width |
| Line box | ascent 1.00 x size, line 1.25 x size. The font's own 1.43 is too tall; the highest letter needs 0.97, the lowest 0.23 |

Colours and lines to change:

| Style | Today | Change to |
|---|---|---|
| sub, dur | 62666C | 777777 in music lists, 666970 in Settings, Bluetooth and Wi-Fi |
| head | 3E495B, white 75 % below | 556574, **no line** |
| note | 3E495B, white 75 % below | 5E6B7E, **no line** |
| row_blue | 2466BE | 236CC4 |
| row_off | 80858C | B2B4B7 |
| np_title | black 80 % below | black 100 % **above** |
| np_sub | Regular 17, E2E5EA, below | Bold 16, **A9A9A9**, black 100 % **above** |
| bar_dark on Now Playing | black 80 % below | black 60 % **above** |
| bar_dark on Home | black 80 % below | black 100 % **below** |
| button, dialog | black 70 % above | black 100 % above |
| empty, empty_s | 56647A, 56637A | 707F91, 5E6B7E |

Rule to remember: on **Home** the dark line is below (words stand out). On **Now Playing, buttons and
dialogs** it is above (words are cut in). On **light pages** there is none.

B2B4B7 and 707F91 are pale on white. Keep them for rows that cannot be tapped and for large words only.

Base lines:

| Place | Base line, px from the top of its box | Today |
|---|---|---|
| Bar of 32 | 23 | 22 |
| Row of 64, one line | 40 | 39 |
| Row of 64, two lines | 27 and 50 | same |
| Title panel of 44 at y 32, two lines | screen y 53 and 71 | 52 and 70 |
| Three lines as on the nano | steps of 19, needs a panel of about 66 | |

The title panel stays two lines unless the layout work makes room for three.

## 5. Other scripts stay even

```text
asked in this order                                     size

1  baked Heros, 206 letters                             x 1.00
2  Heros file, the rest of Latin                        x 1.00
3  Arimo file, Greek, Cyrillic, signs                   x 1.04
4  the player's own fonts: Chinese, Japanese,           as today
   Korean, Thai
```

- **Why 1.04:** Arimo has lower capitals (0.688 against 0.729 of the size) but taller small letters. Factor
  1.06 evens the capitals, 1.02 the small letters; 1.04 sits between. Stems then are 0.142 against 0.139 of
  the size in Bold, and 0.092 against 0.084 in Regular.
- Seen in `proof-styles.png`: "Кино & Tide 1988" and "Μάνος Χατζιδάκις, Live" read as one line of text.
- Heros has no Cyrillic and only 54 Greek letters, so take **all** Greek and Cyrillic from Arimo. Borrowing
  the look-alike letters (А, О, с) from Heros was tried: no visible gain, so do not build it.
- Polish, Czech, Turkish and Vietnamese sample names are in Heros itself.
- Korean and Japanese need nothing new: `halo_fallback.cpp` measures the stem of "l" and thickens to match.
- `stb_truetype`, already in the port, draws the Heros file: 529 letters at 20 px, same box for all, no
  pixel more than 15 % away from FreeType (tested on the Mac). So the file can stay OTF.

## 6. Files, sizes, memory

Download: [TeX Gyre Heros 2.004, OTF zip](https://www.gust.org.pl/projects/e-foundry/tex-gyre/heros/qhv2.004otf.zip),
517,667 bytes. Arimo: [Google Fonts](https://github.com/google/fonts/tree/main/ofl/arimo), version 1.341.

```text
sha256
755954b7349b803fc1c3d82fe9d9c4f7cf66467af718eaaf4f78ae1a09bf265d  qhv2.004otf.zip
b170162835f4efc288886dd4231406dc47e19b614cf4416836635599d44a7d60  texgyreheros-bold.otf     135,204
6ae1a09d5a940367b7aaaa91ee8bd8a2c333bfe193e7096e23f931357d62081f  texgyreheros-regular.otf  133,600
```

| Cut file, one weight (Bold / Regular) | Letters | Bytes |
|---|---|---|
| Heros, all its Latin with Vietnamese | 529 | 49,260 / 48,784 |
| Arimo, Greek and Cyrillic | 672 | 50,492 / 50,028 |
| **Latin + Greek + Cyrillic together** | 1,201 | **about 100 KB per weight** |

Baked for the screen (4-bit pictures, counted with the packing of `tools/ui2_fonts.py`, 206 letters):

| Face | Bytes | Face | Bytes |
|---|---|---|---|
| Bold 22 | 31,225 | Regular 20 | 26,561 |
| Bold 19 | 25,489 | Regular 16 | 20,065 |
| Bold 16 | 20,849 | Bold 40, 64, Regular 76 | 56,545 |

| | Today | Pick |
|---|---|---|
| Baked letters | 177,379 (9 faces) | 180,734 (8 faces) |
| Built-in fonts for other scripts, same ranges as now | 190,884 | 269,060 |
| Together | 360 KB | 439 KB, **+80 KB** |
| Letters drawn on demand, memory limit | 450 KB | same |

This is read-only program data, loaded page by page, so much of it never takes memory. Time per frame
should not change: same picture format, same loop, letters about 10 % larger (inferred, not timed).

## 7. What to build, in order (proposed)

1. `tools/ui2_fonts.py`: new files, sizes, no hinting, rounded true steps, fixed line box. About 15 lines.
   This alone removes most of the wrong look.
2. Style table in `ui2_widgets.cpp`: face names, colours and line side from section 4. The bar needs two
   kinds of dark line, Home and Now Playing.
3. `tools/fallback_inter.py` and `halo_fallback.cpp`: Heros for Latin, Arimo for the rest, factor 1.04.
4. Base lines, then check long texts: titles are 5 to 8 % wider, second lines about 10 to 15 %.
5. Licence files for both fonts next to the fonts.

Tests with fixed text widths or pictures will need new numbers.

## 8. Not done

- Nothing was seen on our real panel. Grey 777777 in Regular 20 should be looked at there first.
- The second line (Regular 18) and its grey come from shrunken guide pictures, not from exact pixels.
- No sharp photo of a real nano 7 was used: the emulator captures have better pixels. They show the real
  software, but not the real panel's colour.
- ON and OFF on the switch fit no Helvetica size well (error 0.42); they may be pictures.
- The clock face digits, the letter tile and the radio numbers were not matched to a font.
