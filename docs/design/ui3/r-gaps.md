# Our app versus the real thing

What still makes our screens look less real or less finished than a nano 7 or
an iOS 6 iPod, strongest first, with the fix in pixels and colours.

Marks: **[P]** seen or measured in a picture, **[S]** observed in our source,
**[R]** read in a reverse-engineering report, **[I]** inferred. Every "Fix" is
(proposed). Sizes are for our 360 x 480 page unless it says otherwise.

## 1. How this was checked

- Our pictures: the host test program, built in a scratch folder from the
  working tree (4e35ec7 plus uncommitted settings work of others). It wrote 212
  pictures; all distinct ones were looked at. **The run ended with rc=1**: some
  checks still expect the older settings rows (AirPlay, DLNA, Wi-Fi keyboard).
- Nothing was run on the player. Nobody here held a real nano.
- The test program has made-up data. Time 00:00, striped covers and an unknown
  battery are therefore not counted as faults of the player.
- Guide pictures are small (188 x 338) and compressed: trust places to about
  2 px and colours to about 5 steps.

| Short name | Source | To 360 wide |
|---|---|---|
| G7 | [Apple nano 7 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf), pictures 188 wide | x 1.915 |
| G6 | [Apple iPod touch guide, iOS 6](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1657_ipod_touch_ios6_user_guide.pdf), pictures 320 wide | x 1.125 |
| V1, V2 | real units on video: [NMDXhMMeg3w](https://www.youtube.com/watch?v=NMDXhMMeg3w), [XAIlzHaiWzw](https://www.youtube.com/watch?v=XAIlzHaiWzw) | look only |
| EM | captures of the nano software in an emulator, 240 wide | x 1.5 |

Already good, leave alone: blue dialog box, volume panel, white list rows,
title gradient, striped settings page, switch shape. Side by side they pass [P].

## 2. The ten that matter most

| # | Screen | What is wrong | Short fix | Cost |
|---|---|---|---|---|
| 1 | Now Playing | glass panels take the cover's colour and look muddy | neutral grey glass, fixed gradient | less than now |
| 2 | Now Playing | no grooves between the keys; signs flat white | 2 grooves, silver signs | ready picture |
| 3 | Now Playing | thin blue bar squeezed between the times | full-width silver bar, metal knob | ready picture |
| 4 | Lock, charging, empty battery | drawn, but nothing opens them | connect to real events | code only |
| 5 | Lists | blue row jumps to white after coming back | 300 ms fade, parameter exists | one row per frame |
| 6 | Output sheet, row menu | grey slabs edge to edge | one inset card, one gradient | ready picture |
| 7 | Letter tile | black box hides the list | see-through grey, at the left | 116 x 116 blend |
| 8 | Title bar | play sign grey, no pause sign | blue sign, two-bar pause | ready picture |
| 9 | Time page | wheels are 3 rows, band sticks out | one tall wheel, fading ends | ready picture |
| 10 | Everywhere | error toast shows a check mark and a number | warning sign, plain words | small picture |

## 3. Now Playing

Source: G7 "Now Playing" with controls; G6 "Now Playing" [P].

```text
Panels with controls showing (proposed; y of our 480 page, not to scale)

y   0  bar and title, one piece of glass    3B3B3B -> 2E2E2E
y  32  light line 1 px                      3F3F3F
y  33  times and position bar               343434 -> 232323
       0:42 ============O------------------ -3:10
       x 15 .......... bar .......... x 345
       cover stays clear here
y 388  light line 1 px                      4B4B4B
y 389  keys                                 3F3F3F -> 272727
            |<<      :      > ||     :      >>|
                   x 119           x 240   grooves, y 392-436
y 440  volume                               272727 flat
       ==================O------------------
```

| What is wrong | Exact fix | Source |
|---|---|---|
| Panel colour follows the cover. With a green cover ours runs 6B7973, 4A5D5A at the top and 7B8684 -> 212C29 at the bottom [P] | no cover colour in the panels. Top: 3B3B3B -> 2E2E2E, line 3F3F3F, 343434 -> 2A2A2A -> 232323. Bottom: 4B4B4B line, 3F3F3F, 333333, 2C2C2C, then flat 272727 | G7 |
| Keys float without separators | grooves at x 119 and 240, y 392-436: 1 px 171717 and, right of it, 1 px 2E2E2E. iOS 6 has the same pair (080808, 343434) over the full key height | G7, G6 |
| Signs are almost pure white | fill BEBEBE at the top to 9A9A9A, with one hard step at half height; iOS 6 range D6D6D6 to B5B5B5 | G7, G6 |
| Knob is a flat disc with an inner circle | turned metal: light and dark rays from the middle, FFFFFF to 9A9A9A, 1 px dark rim. Glow ring (white, about 30 %, 6 px) only while touched | G7, G6 |
| Bar is short, blue, beside its times | bar x 15-345; times above it at both ends. Fill, top to bottom: 787878 line, FFFFFF F2F2F2 DFDFDF CCCCCC B9B9B9 ADADAD. Keep blue for the light settings pages | G7, G6 |
| "1 of56": 7 px before "of", 3 px after it [P] | 6 px on both sides, or normal-width digits in this line | G6 |
| Speaker sign at both ends of the volume bar | none; bar x 15-345 like the one above | G7 |
| Repeat and shuffle lines look thin | about double the line width, same 24 px box | G7 |
| A tapped sign gives no answer before the page moves | white glow about 50 px wide behind the sign, 100 ms | V1 |
| Long lyric lines fade out ("...back to Aerial Li") | wrap to two lines, 24 px apart; count both in the scroll | G6 |

The real order is artist, **title**, album on three lines [P]. Ours has two
because our screen is shorter; keep that.

## 4. Title bar

| What is wrong | Exact fix | Source |
|---|---|---|
| Play sign 4A4F57 grey | blue: top 7699DB, middle 447FE7, low 315EB1, 1 px white under it. On dark bars keep it white | G7 |
| Nothing shows when paused | same blue, two bars, same place and size | V1 |
| Battery unknown is drawn as **empty** (`bucket < 0 ? 0`) [S] | draw no battery until the first reading | our own |

## 5. Lists

| Screen | What is wrong | Exact fix | Source |
|---|---|---|---|
| all | the lit row goes white at once. `ui2_row_selected` takes a fade amount, but every call passes 1.0 [S] | text black at once, blue fades over 300 ms (curve: NANO7-SPEC 9.4) | V2 |
| Songs, Artists | letter tile 4A494A -> 181C21, solid, x 122-238 | x 16-132, radius 19; 6B6B6B at 84 %, 868686 above a slanted gloss line, 1 px inner line CACACA; list text shows through; fade in and out 6 frames | G7, V1 |
| playing row | speaker sign is blue | 3A3A3A on white rows, white on the blue row | V2, EM |
| Songs | shuffle arrows far right | 8 px after the word "Shuffle" | G7 |
| Playlists | no list sign, no arrow | sign at x 16, text from x 48, arrow at the right | G7 |
| Queue | says "Queue", covers in rows | title = album or playlist name; time as second line | V1 |
| Search | no way to empty the field in one tap | round grey x, 20 px, 8 px from the field's right end | G6 |
| Search | songs have arrows, though a tap plays them | arrow only on rows that open a page | G6 |
| Search | blank white page before typing | the last 5 searches, grey head "Recent" | our own |

Toolbar of Playlists and its edit mode:

| Part | Ours | Real |
|---|---|---|
| Buttons | near-black slate, 100 px, hole between | two equal ones, x 8-172 and 188-352, 38 high |
| Normal colour | 424D5A | 95A7CB -> 678CB6, hard step, 597FAC -> 5681AE, border 526271 |
| Done in edit mode | at the right, 2161D6 | **at the left**, 85ADEA -> 3B8FEF, hard step, 1F7BDE -> 0F78E1 |
| Red minus, Delete open | stays level | turns a quarter, in about 200 ms (time [I]) |

An emulator capture of a Done button shows 2562DD instead. The two sources
disagree; the guide colours fit the other guide buttons better [P].

## 6. Sheets, dialogs, toast

```text
Output sheet (proposed)                            source: G7 picture

   x 0      21                                339      360
   cover .........................................    still visible
   glass band, 8 px: line 859C8A, then black
            Headphones                     v          FAFAFA
            --------------------------------
            Balanced 2.5 mm                            |
            --------------------------------           one gradient
            Bluetooth                                  |
            --------------------------------
            Line Out                                  B7B7B7
   black, 12 px
            Cancel                                    626262 | 000000
```

| Screen | What is wrong | Exact fix | Source |
|---|---|---|---|
| Output sheet, row menu | rows edge to edge; each row starts its own gradient F7F7F7 -> D6DBDE | one card x 21-339, radius 10, **one** gradient over all rows; row lines ACACAC + D3D3D3; rows 52 high | G7 |
| Output sheet | head bar "Play On", chosen name in blue | no head bar; chosen row keeps black text with a black check. Row menus keep the song name as head (our own) | G7 |
| Output sheet | with no Bluetooth device it offers **"Night Drive"**, an invented name [S] | "Bluetooth", grey, or leave the row out | our own |
| Output sheet | no S/PDIF row, though the core knows that jack [S] | add the row when the jack reports it | our own |
| Toast | check mark also on failures; raw numbers ("Can't play this file (-4)") | white ! in a triangle; "This file can't be played." | our own |
| Toast | covers the Home labels | y 372-420, above the page dots, or wait for the next page | our own |
| Volume limit dialog | title bar stays bright, page is dark | dim y 0-31 like the other dialogs | G7, EM |

## 7. Settings

| Screen | What is wrong | Exact fix | Source |
|---|---|---|---|
| Time and date | 3 rows, bold digits, grey band 2 px too wide each side and over half of the neighbours | one wheel box 320 x 190, 5 rows of 38, regular weight; ends fade to 0E0E0E; column groove 4 px 101010; band 38 high: 8B8B8B -> 6A696E, step, 504F54 -> 4A494E; small words "hr", "min" | G7 Timer |
| Time and date | wheels stand on light stripes | dark page: 6B6B6B falling to 282828 at the top, 141414 below | G7 Timer |
| Player Off, Time Zone | end labels cross the card's upper edge (y 69) | card 24 px taller, labels on baseline y 138, 18 px from the sides | G7 |
| Balance | L and R too low and at the edge | same centre line as the knob, 18 px from the sides | G7 |
| Wi-Fi, Bluetooth | scroll bar runs over the card's round corner | 3 px inside the card, stop 10 px before the corners | EM |
| Wi-Fi, Bluetooth | "Searching..." in an empty card 3 rows high | card as tall as its rows; small spinner beside the head word | G7 Bluetooth |
| Device page | Connect and Forget have arrows | they act at once: no arrow, words centred | G6 |
| all switches | change in one frame [S] | knob slides in 8 frames (time [I]) | G6 style |
| Equalizer Off | bars stay bright blue | fill A8ACB2, knobs at 60 % | our own |
| About | developer words ("UI Halo music UI", "Core") | Version, Songs, Space, Battery | G7 |

## 8. Home, empty pages, keyboard

| Screen | What is wrong | Exact fix | Source |
|---|---|---|---|
| Home | one flat dark wallpaper | 4 to 6 own wallpapers, light grey rays and stripes among them | V2 |
| Home | Settings icon mid-grey with a fat gear | near-black disc, blue sheen, thin ring with 14 teeth | EM |
| Home | stays bright while a page opens | fade to black in the same 270 ms; ready dark steps, no live blend | EM (NANO7-SPEC 9) |
| Empty pages | background flat to y 330, words in the middle | FFFFFF -> D5D6D7 straight down; picture at y 110-230; words from y 410 in 5E6B7E; 1 px white lip under the picture | G7, EM |
| Empty search, Albums, Artists, Loading | words only | same page with a magnifier, disc or person | our own |
| Keyboard | a pressed key only gets darker | balloon over the key: 61 wide, 118 high with its stem, letter 2x. Top row: let it cover the field | G6 |
| Keyboard | pad pale, keys without depth | pad 7C828E -> 565D6F; under every key 1 px 0D1218 and 1 px at half strength; space bar E4EDF4 -> B7B7BC | G6 |

## 9. Pages that exist but never show

Lock, Charging and Battery Empty are only opened by test names; no path from a
real event was found [S].

| Page | What opens it | What to repair first |
|---|---|---|
| Lock | screen on after screen off; see r-lock.md | with no song it shows an **invented song** ("Amber Hour"), 9:41 and 80 %. Show clock and date only |
| Lock | | its disc is cut at the top left: a 240 x 240 piece from (0,0) of a 312 picture. Use (36,36) or a 240 picture |
| Charging | charger plugged in while the screen is off | real percent; go dark after 10 s |
| Battery Empty | switching on, or any key, with an empty battery | nearly black page; glass battery about 228 x 109 with a thin red level (C1161C, glow 4A0000), dim mirror below, plug and bolt signs. Source: G6 |

iOS 6 lock bar, if the slider is taken: bottom glass from 777777 to 4B4B4B with
a 0C0C0C line above, trough radius 11, knob 65 x 51 (FFFFFF -> E9E9E9, step,
A5A5A5), a light that wanders through "slide to unlock". Source: G6 [P].

## 10. Screens the real ones have and we do not

| Screen | What it is | Source | Kind |
|---|---|---|---|
| Clock | round white face, more cities below | G7 | nano 7 |
| Stopwatch, Timer | big digits; wheel; what to do at the end | G7 | nano 7 |
| Mix | 2 x 2 covers as one picture, dots for more mixes | G7 | nano 7 |
| Track list behind the cover | cover turns over; number, title, time in columns, rows with soft grey gradients | G6 | iOS |
| Lock with sound controls | keys and volume under the clock | G6, [iOS 6.1](https://macrumors.com/2013/01/30/ios-6-1-tidbits-music-controls-on-lock-screen-maps-report-a-problem-button-diagonal-swiping-bug) | iOS |
| Quick controls | volume, output, Bluetooth, Wi-Fi, light in one panel | iOS 7 idea | our own look |
| USB connected | one still page while the card is lent to a computer; stock has a USB mode dialog (p39), a page was not found | our own | our own |

## 11. Missing motion, cheapest first

| Motion | Time | Area per frame |
|---|---|---|
| Blue row fades after coming back | 300 ms | 360 x 64 |
| Switch knob slides | 130 ms | about 80 x 34 |
| Glow behind a tapped sign | 100 ms | about 50 x 50 |
| Letter tile fades in | 100 ms | 116 x 116, must blend |
| Red minus turns | 200 ms | 28 x 28, 4 ready pictures |
| Home goes dark while a page opens | 270 ms | full page; only 2.2 ms spare in the UI2-SPEC model |
| Cover turns over to the track list | about 500 ms [I] | 360 x 330, needs ready columns |

## 12. Stock features with no screen yet

From docs/re. Not listed: pedometer, ebook reader. "Setting n" is the stock
player's own number. Whether our core could do it was mostly not checked.

**Worth a screen**

| Feature | What the stock player has | Report |
|---|---|---|
| Sort order | name or date added, up or down. Our core has the four orders [S]; no page offers them | p45 |
| Internet radio | 198 stations built in, own stations, own database | p41 |
| Browse network shares and USB sticks | beside card and internal storage | p45 |
| Lists by format or quality | DSD, MQA, each file type | p34 |
| Save and load playlists | on a name clash: skip, replace or keep both; .m3u | p45 |
| Start volume | last one, or a fixed one (18, 19) | p38 |
| Countdown before switching off | 9 to 0 with Cancel, for idle and sleep timer | p43 |
| Repeat part of a song | "repeater" (102); A-B use is [I] | p38 |
| Slider range and presets | small, middle, big (64); presets (66) | p37, p38 |
| DSD loudness | 0 to 6 (75) | p38 |
| S/PDIF output | on or off (62) | p38 |
| Bluetooth volume and receiver | own dialog; own page | p40 |
| Bluetooth quality steps | inside LDAC and UAT | p40 |
| No charging from the phone while used as DAC | setting 95 | p38 |

**Small switches**: battery percent in the bar (61), separate album and folder
skip (59, 34), which keys work with a dark screen (6, up to 4 values; ours is
on or off), digital volume at maximum (93), standby (69), MQA detection (110),
text size (71), screen saver (74), screen turned by 180 degrees (86).

**Only if wanted**: Tidal, Qobuz and Sony music (accounts needed), themes and
theme colour (4, 54-56), phone remote control, serial number as a QR picture.

**Do not copy as is**: the stock Wi-Fi song transfer page runs as root on port
4399 [R]. Any version of ours needs a password and only the music folder. The
stock update page writes flash; ours must not.

## 13. Not checked

- Nothing was timed, and no colour was seen on the real panel, which may show
  dark greys differently from a Mac.
- The stock pages themselves were not opened; features come from the reports.
- Times marked [I] need a slow-motion video of a real unit.
- Settings pages were still changing while the pictures were made; look again
  before fixing section 7.
