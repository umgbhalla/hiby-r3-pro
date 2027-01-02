# look-check: do the new icons and letters pass as a nano 7?

Date 2027-01-02. A second pair of eyes on `r-icons.md` and `r-fonts.md`. I made
neither. Nothing ran on the player, and no code was changed.

(seen) = looked at or measured in a picture. (ran) = I ran the script again.
(read) = read in a licence or manual. (inferred) = my conclusion.
(proposed) = a number to try. All "change" sizes are pixels on our 360 x 480.

## 1. Verdict

| | Arm length, 60 cm | Close up, 30 cm |
|---|---|---|
| **Icons** (Home discs) | **pass** | **not yet.** Glass, colours and edge pass; the signs need the fixes in section 3 |
| **Icons** (small signs) | pass, except the play sign | **not yet**: play sign, list signs |
| **Letters** (TeX Gyre Heros) | **pass** | **pass** for letters and digits. Three style corrections, section 4 |

This is about the proof pictures. The player itself still shows the old icons and
Inter, so the owner's remark stays true until both are built in.

How arm length was tested: real capture and proof at their true size in the hand
(202 and 187.5 pixels per inch), blurred by about one arc minute (0.175 mm).

## 2. Real units I looked at

New pictures, not used by the two reports:

| Picture | Shows |
|---|---|
| [Video, Apple iPod nano (7th Generation): Unboxing & Review](https://www.youtube.com/watch?v=Yk3WmOBto3g), 1080p | 6:14 Music menu, 6:30 Now Playing, 7:40 Home |
| [Video, Using the iPod Nano 7 in 2026](https://www.youtube.com/watch?v=XAIlzHaiWzw), 1080p | 3:00 Music menu, 4:54 Settings, 7:18 Clock and Settings icons, 8:48 Now Playing, paused |
| [iLounge review photos](https://web.archive.org/web/2013/http://www.ilounge.com/index.php/reviews/entry/apple-ipod-nano-seventh-generation/) (archive copy, the live page is gone) | Home on a green unit, two angles |
| [IBTimes review photos](https://www.ibtimes.co.uk/ipod-nano-review-2012-398687) | Home, Now Playing, FM Radio |

I straightened seven video frames to 240 x 432 and measured them. Good to about 1 px,
and widths come out 1 to 3 % short. Camera colours are not exact, so colours below
come from the emulator capture or Apple's guide.

These frames settle three open points of the reports (all seen):

- **Now Playing letters are 16 and 13**, as in the capture, not 15 and 16 as in the
  2015 guide. "Charlie Brown" is 105 px wide (Bold 16: 106), "Panorama Pacifico"
  114 px (Bold 13: 115).
- **The play sign exists in the transport row** and is steel, like pause.
- **The Settings icon on a real unit** is the thin ring gear on a dark blue grey disc.

## 3. Icons: each difference and the change

### What is already right

| Point | Measured |
|---|---|
| Disc colours without the sign, six families (ran) | glass 1.7 to 3.5, lower half 1.5 to 5.3 of 255 |
| Shadow (ran) | 0.2 of 255 |
| Gloss line, rim, outline | no difference I can see at 3x |
| Gear | ring 5.4 % on both, tip radius 28.6 % on both; teeth 5.4 % long, real 4.8 % |
| Line weights | 3.0 to 5.8 %, real 2.4 to 5.8 % (from r-icons; I checked the stems and the gear only) |

### What still gives it away, most visible first

| # | Where | Real | Proof | Change |
|---|---|---|---|---|
| 1 | Play sign, transport | 37 x 38 on 240, as wide as high | 33 x 38 in the proof, 37 x 45 in the table | **44 x 45**. Pause at 32 x 45 is right |
| 2 | Music sign, height | 59 % of the disc | 54 % | **64 px high, not 58**; width 48 to 46 px |
| 3 | Music sign, note heads | 17 x 12 % | 18.5 x 15 % | heads **18 x 13 px**, not 20 x 16 |
| 4 | Music sign, beam | 15 % | 13 % | **16 px**, not 14. Stems stay 4 px |
| 5 | Folders | the six real signs cover 5 to 12 % of the disc | **16.8 %**, one big white slab | front sheet as a 4 px line too, or 20 % less area |
| 6 | Favourites | same | **17.6 %** | heart 48 x 41 px, not 53 x 46 (about 14 %) |
| 7 | List signs, shading | **lighter at the top**: about 9399A2 to 747A82 (guide, JPEG, +-5) | darker at the top: 6E737A to 858C96 | **turn it round**: 9399A2 top, 747A82 bottom |
| 8 | Artists sign | head from the **side**, facing a microphone on a stand | person from the front, like a phone contact | side view with nose and chin; stand 2 px |
| 9 | Gear in lists | small lists use a **solid gear, 8 fat teeth** (Smart playlists, guide) | the thin ring gear, 30 px | solid gear below 36 px |
| 10 | Clock | numerals 12, 3, 6, 9 | four bars | numerals, capitals about 11 % of the disc (12 px), 2A2C2F. Heros will do; the real digits are a softer face |
| 11 | Labels and time in the icon proof | Helvetica Bold 17 | Inter 18 | Heros **Bold 19**, as in r-fonts. Drawn again with Heros it looks right |
| 12 | Steel, top end | one white line, then E6E6E6 to B8B8B8, step to 8F8F8F, then A9A9A9 | smooth FFFFFF to BEBEBE | 1 px FFFFFF on top, then start at E6E6E6 |
| 13 | Settings gear | 13 teeth | 12 | keep 12, it is ours; teeth 0.6 px shorter |

Not faults, but seen at arm length:

- **Gaps between discs.** Discs take 73 % of the width on the nano and 60 % here. Our
  disc is already a third larger in the hand, so keep 108.
- **Flat dark wallpaper.** In all real photos found the wallpaper has a colour or soft
  rays; only the black unit in Apple's press picture is plain dark grey (about 444448
  there, print colours). Judge the icons once on a coloured wallpaper as well.

```text
Music sign, disc 108

            real share        proof           change to
height      59 %  64 px       58 px           64 px
width       42 %  45 px       48 px           46 px
beam        15 %  16 px       14 px           16 px
head      17x12 % 18 x 13     20 x 16         18 x 13
stem        3.4 %  4 px        4 px           keep
```

Measured on the capture at 4x, good to about 1 px. Draw this from numbers only. Keep our own slant and curves; do not lay our sign over
Apple's. Now the two signs share 55 % of their area, so the proof is not a copy.

## 4. Letters: each difference and the change

What is right: letter steps equal Helvetica's in whole pixels at 13, 16, 17, 18, 19,
20 and 22, Bold and Regular; the only miss is "@" in Bold 20 (ran). In the 3x words
of the proof I see no difference in shape. The signs that differ most are
`_ @ < > ~ } |`, which are rare in song names.

| # | Where | Real | Pick in r-fonts | Change |
|---|---|---|---|---|
| 1 | Second line in Settings ("Off") | **Regular 17, 666970**, error 0.046 (seen, capture) | Regular 18, 777777 for every second line | **split the style**: Settings, Bluetooth, Wi-Fi 666970. Regular 20 may stay (rule says 18.7) |
| 2 | Second line in music lists | Regular 18: "Paradise - Coldplay" 150 px wide, Regular 18 gives 155, 17 gives 144 | 777777 | right. The grey is good to about +-10 steps |
| 3 | Now Playing, artist and album | Bold 13, so 14.3 by our rule | Bold 16 | 12 % too large. **Bold 14** if one more face is fine, else keep 16 |
| 4 | Now Playing, title | Bold 16, so 17.6 | Bold 19 | 8 % too large. Bold 18 together with row 3, else keep 19 |
| 5 | Now Playing, number of lines | **three**: artist, title, album, 17 to 18 px apart (seen on both units) | two lines, title first | the most visible text difference left. Needs a panel of about 66 px |
| 6 | Row title in Settings | Bold 19, so 21 | Bold 22 | 5 % larger. Keep, not visible |
| 7 | Line box | | ascent 1.00 x size "highest letter needs 0.97" | true only for the 206 baked letters. Vietnamese capitals need **1.15** |

Row 7 matters: with a box of 1.00 the marks on letters like the capital O with circumflex and hook
lose up to 3 px at size 22. Let drawing go above the box, or make the box 1.15.

Our text is 19 % larger in the hand but takes the same share of a row. Side by side it
looks like the same screen, only bigger.

## 5. Are the reports true?

### Licences (I read the texts; I am not a lawyer)

| Claim | Result |
|---|---|
| Heros: GUST Font License, an LPPL 1.3c licence; renaming asked, not required | **true** (read, and the font file says the same) |
| Heros: three steps are enough | **one is missing.** LPPL clause 7: who gets a built product must also get the changed source. So a firmware or app download needs the cut font, the change note and the links with it, not only the repo |
| "Keep the two original files" | harmless, but two files are not "a complete copy" (clause 2). **The download link is what counts** (clause 6d, second option). Or keep the whole zip |
| Arimo: OFL 1.1, no reserved name | **true** (read) |
| Liberation: OFL, names reserved | **true**, also "Tinos" and "Cousine" |
| Nimbus Sans: AGPL 3, exception only for PostScript and PDF | **true** (read) |
| Nacelle: OFL | **true**, the OFL text is in the zip. Giphurs, Overused Grotesk: not checked |
| Icons are our own geometry | the script holds only plain shapes. Bluetooth's rune stays a trademark |

### Numbers

| Claim | Result |
|---|---|
| Error Heros 0.095, Arimo 0.173, Nacelle 0.378, Inter 0.457 and 0.527 | **true** (ran). Nimbus has 0.082, better than the pick; the chart leaves it out. Its licence rules it out anyway |
| Baked letters 180,734 bytes, other scripts 269,060 | **true** (ran) |
| sha256 of the zip and both fonts | **true** |
| Script in r-icons makes the proof | **true**: same text, runs, same `extra.png` and `small.png`. Home pictures differ because I gave it Heros |
| Glass 2.8, lower half 3.6, edge 8.6 | **true** (ran) |
| "the real disc is about half a pixel larger" | **false.** Tried 87 to 89.5: 88.0 fits best (8.6), 88.5 is worse (13.8). Keep 88 |
| Settings gear has 13 teeth | **true** (counted) |
| Near black comes from "a 3840 px press style sheet" | **misleading.** It is the picture in the README of NanoApps, a hobby project. The icon looks real, but it is not an Apple source |
| Play sign "not seen" | now seen, see section 2 |
| List signs "darkest about 6E737A" | right value, wrong end: it is the bottom |
| Second lines 777777 everywhere | **false for Settings**: 666970 |
| NANO7-SPEC 4.1: Settings second line "regular 16" | should be **17** |

All links in both reports open. Two licence downloads in the scratch folder are
"404" pages, but the link printed in r-fonts works.

## 6. Order of work (proposed)

1. Letters as in r-fonts, with the two greys of section 4. Largest gain.
2. Icons as in r-icons, with rows 1 to 7 of section 3 changed in the script first.
3. Artists, small gear, clock numerals, steel line.
4. Three lines on Now Playing, when the layout is touched anyway.
5. Look at both on the real panel next to these pictures.

## 7. Not done

- No nano 7 in hand; real units only through photos and two videos.
- The proofs were not seen on our panel. RGB565 steps and its brightness are unknown.
- Brown (iTunes U) and sky blue (Voice Memos) were not checked on a real unit.
- Repeat, shuffle and the volume knob were compared by eye only; I saw no fault.
- The new sizes in section 3 are worked out from measured shares, not drawn yet.

The pictures of this check hold crops of Apple pictures, so they are not in the repo.
