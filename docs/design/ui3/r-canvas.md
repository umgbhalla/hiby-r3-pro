# Artistic canvas: what makes an idle or playing screen beautiful

Research for an "ambient" mode, clock faces, wallpapers and cover art pages.
New material only; glass, lists and the basic clock numbers are in
`../ui2/NANO7-SPEC.md`. No Apple picture or font is in this repo.

## 0. Labels

| Label | Meaning |
|---|---|
| (seen) | I looked at a picture or at the unpacked nano 7 art and measured it |
| (read) | a manual or article says so, link given |
| (inferred) | worked out, not seen |
| (proposed) | our design; not drawn or run on the device |

Art numbers below (2908 and so on) are the last digits of the resource names in
the locally unpacked nano 7 art (NanoEmu, not in this repo). Sizes "ours" are
for 360 x 480. Width scales by 1.5; heights are laid out again.

## 1. Short answers

- The nano 6 and 7 have **no idle screensaver**. The screen dims after 20 s,
  then goes off (read: [nano 6 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1551_ipod_nano_6thgen_user_guide.pdf),
  [nano 7 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf)).
  The clock shows on wake if "Time On Wake" is on.
- The nearest real thing to an idle Now Playing is the **iPod classic screen
  saver**: after about a minute without a touch while music plays, it shows a
  large time, battery and play or pause on a plain ground (read:
  [PCMag](https://uk.pcmag.com/mp3-players/6942/apple-ipod-classic),
  [forum](https://forums.macrumors.com/threads/ipod-classic-screensaver.357504/)).
  Several users disliked it because it hid the song. Keep the song visible.
- The nano 7 ships **five clock styles** and **48 wallpapers** made of four
  patterns in twelve colours (seen). All of it can be drawn by code.

## 2. nano 7 clock faces (seen: previews 2908-3018, 3031, 3032, 240 x 432)

| Face | Colour sets | Layout on nano, px | Ours, px (proposed) |
|---|---|---|---|
| Analog | black; white with coloured numbers (10); coloured ground (12); each also with AM/PM | date caps y 40-59; ring x 6-233, y 102-329 (d 228, centre 120,215) | date y 24-52; ring d 342, centre 180,250; AM/PM y 450 |
| Small digital | 12 grounds | digits y 159-221 (63 high), x 22-219; date y 252-272 | digits 94 high, y 176-270, 296 wide; date y 306 |
| Stacked digital | black + 10 colours | date y 22-43; "10" y 74-211, "09" y 246-383 (138 high each), x 20-219 | digits 172 high, y 62-234 and 262-434 |
| Dot matrix | black ground, 11 dot colours | dot pitch 3; "SU  4-24" y 21-58; time y 168-267; shoe icon and step count y 389-412 | pitch 4 or 5; bottom row shows battery and song number |
| World clock | white | big dial about d 215 with city under it; two d 94 dials y 278-371; labels y 383-413 | skip: we have no city list (proposed) |

Details of the analog face (seen):

| Part | nano | Ours (x 1.5) |
|---|---|---|
| Numbers 12 3 6 9 | semibold, about 21 high | 32 |
| Ring marks | 60 dots; every fifth is a short dash | same |
| Hour hand | 8 wide, about 63 out + 12 tail, round ends | 12, 94 + 18 |
| Minute hand | 4 wide, about 112 + 12 | 6, 168 + 18 |
| Second hand | 2 wide, about 111 + 21 tail, red, or a tint of the ground | 3, 166 + 31 |
| Shadow under hands | soft, a few px (seen in the hand sprites 2845-2847) | same |

Tails and the pivot are read from hand sprites 34 x 161, pivot near row 128
(inferred). The world clock is also drawn in the
[nano 7 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf), chapter 9.

What moves: only the second hand (it glides, see NANO7-SPEC) and once a minute
the other hands or digits.

## 3. nano 6 clock faces (18 after software 1.2)

240 x 240 screen. Count read in
[Macworld](https://macworld.com/article/1162964/hands_on_with_the_new_ipod_nano_software.html):
9 analog, 4 digital, 1 analog plus digital, Mickey, Minnie, Kermit, Animal.
Looks below are (seen) in a strip of all 18 thumbnails of about 30 px and three
photos of a worn unit
([terrywhite.com](https://terrywhite.com/software-update-watch)), so fine
detail of most faces is not known. Nothing was measured in pixels.

| # | Face | Looks like | Moves |
|---|---|---|---|
| 1 | White classic | white, numbers 12 3 6 9, black hands, red second hand, small date window low | hands |
| 2 | Black classic | the same, black | hands |
| 3 | Silver Roman | silver ground, Roman numbers, small seconds dial low | hands |
| 4 | Dark with window | black, a 12, a small blue window low | hands |
| 5 | Case colour | plain tint (green here) with fine rays, thin hands, date at 9 | hands |
| 6 | Black gold | black, thin gold marks, no numbers | hands |
| 7 | Gears | blue, open round window with gear wheels behind the hands, date window at 3, small lower dial (photo) | hands, gears |
| 8 | Hybrid | rays, month in a top window, 12:05:41 in a lower window, analog hands over it (photo) | hands, digits each second |
| 9 | Big numbers | black, yellow-green numbers, round side dial | hands |
| 10 | Chronograph | black, date window top, three small white dials (also drawn in the guide, page 44) | four or more hands |
| 11 | Yellow blocks | huge yellow "09" inside a frame of segments | digits |
| 12 | Pixel | blue, "WE 10-5", big block digits, year and seconds below (photo) | digits each second |
| 13 | Orange dots | LED dot matrix, date top right | digits |
| 14 | Tall digits | white, very tall narrow "10", then 09, 26, AM stacked | digits each second |
| 15-18 | Mickey, Minnie, Kermit, Animal | character art; arms or hands tell the time | hands |

We copy no character art. Faces 7, 10 and 14 are the ones worth borrowing in
our own drawing.

## 4. Wallpapers (seen: 2215-2317)

Twelve colours (solid ground values):

`3B3B3B ABABA1 008A96 5BAD53 BFBF00 F76A52 BF6D93 C70007 898C80 DAC5A6 CE216C 4886D6`

```text
plain          rays               dots              rings
                 \   |   /         . . . . . .        )))  ((((
 one colour       \  |  /           . . . . .        )))    (((
                   \ | /           . . . . . .       ))       ((
                    \|/  focus below the screen       ((((  ))))
```

| Pattern | Recipe, nano px (240 x 432) | Ours |
|---|---|---|
| Plain | one flat colour | same |
| Rays | rays meet about 65 px under the screen, x centre; one light and one dark ray every 2.9 degrees (period 25 px at the top, 10 px at y 300); dark ray about 15 % darker (inferred from luminance 83 and 97) | focus at 180, 556 |
| Dots | round dots 6 px, 11.7 px apart, every second row shifted half; dot a little lighter than ground, patch of brighter dots near upper left | dots 8-9 px, 16 apart |
| Rings | several ring families centred at the corners; period 11 px (light 5, dark 6); a few extra 1 px faint circles crossing | period 16 |

All are still. A generator of about a page of code can make any of them in any
colour, **including the two strongest colours of the current cover** (proposed).
Draw once into a 360 x 480 565 buffer (345,600 bytes). After that it costs
nothing.

## 5. Cover art as a wall, a mix, a page

### 5.1 Genius Mix tile (seen: nano 7 guide page 24, picture 188 x 338)

Four covers in a 2 x 2 block with thin white gaps, a round play button in the
middle, dark glass title bar above, a dimmed **mirror image** of the lower
covers under the block with "Based on music by: ..." on it, page dots at the
bottom. Swipe sideways for the next mix (read: guide). Desktop iTunes 9 used the
same four-cover tile in a grid (seen:
[CNET](https://cnet.com/pictures/itunes-9-hands-on-with-home-sharing-itunes-lp-and-genius-mixes)).

Ours (proposed): the same tile for "Mixes" made from genre, most played, recently
added. Covers 172 x 172 at x 6 and 183, gap 5; block y 64-413; names under.
Static: 0 px per frame. A slow swap of one tile is 29,600 px per frame while it
fades.

### 5.2 Preview panel and drifting covers (iPod classic, nano 5)

- iPod classic: the right half of the main menu shows "a random, drifting
  close-up of cover artwork" (read:
  [CNET](https://cnet.com/reviews/apple-ipod-classic-6th-generation-review);
  seen in its product photos as a cover cropped much larger than the pane).
- nano 5: a panel at the bottom of the main menu shows cover art and photos,
  needs at least five items, can be turned off (read:
  [nano 5 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1194_ipod_nano_5th_gen_userguide.pdf)).

This is the "Ken Burns" look of the era: one cover, enlarged, moving slowly in a
straight line, then a fade to the next. The speed was not measured.

### 5.3 Wall of covers

Mac OS X had an "iTunes Artwork" screen saver: a grid of covers where single
tiles flip to another cover (read:
[kirkville](https://kirkville.com/use-the-itunes-artwork-screen-saver-to-cover-your-screen-with-album-art/));
Apple TV does the same with an "Music Albums" screen saver (read:
[Apple](https://support.apple.com/en-euro/guide/tv/atvbfa799b87/tvos)). Neither
is on an iPod, and I saw no picture I could measure.

Ours (proposed): 3 x 4 tiles of 120 x 120 = 360 x 480 exactly. Every 4 s one
tile turns over in 0.4 s (squeeze to 0 width, swap, open). Only that tile
changes: 14,400 px per frame. Uses the 120 px cover size we already ship.

### 5.4 Now Playing of other models

- nano 5: cover fills the screen width, thin time bar under it, "2 of 14"
  (seen: CNET product picture).
- nano 7 Genius and Now Playing: see NANO7-SCREENS.
- iOS 6.1 lock screen while playing: title block at top, transport in the
  middle, the cover filling the screen behind, volume slider low (seen:
  [iDownloadBlog](https://www.idownloadblog.com/2012/11/01/new-in-ios-6-1-lockscreen-music-controls/)).
- iTunes 11 album view: background and three text colours picked from the cover
  (read and seen: [Panic](https://blog.panic.com/itunes-11-and-colors)). Their
  method: most common colour along the left edge of the cover, prefer a colour
  over black or white, text colours distinct enough, saturated, with enough
  contrast. This is the recipe for "generated from cover colours".

### 5.5 iTunes LP and artist pages

iTunes LP (2009) was a web page inside iTunes: a photo fades in, a short audio
snippet plays, a text menu (Play All, Songs, Videos, Photos, Credits); the
lyrics page is a flat colour matched to the art with a framed text box beside a
photo (seen and read:
[Jay Robinson](https://jayrobinson.org/2009/09/11/some-notes-on-itunes-lp/),
[Engadget](https://engadget.com/2009/09/10/itunes-9-focus-itunes-lp)). It asked
for 1 GB RAM and never ran on an iPod
([Ars](https://arstechnica.com/gadgets/2009/09/a-peek-inside-an-itunes-lp-file)).

Ours (proposed), "Booklet" for an album or artist: flat cover colour, the cover,
framed track list, facts (year, genre, length, format), lyrics if the file has
them. Artist page: a header made of up to four of the artist's covers drifting
as one strip. Static except on scroll.

## 6. Visualizers

| Thing | How it looks | What moves |
|---|---|---|
| iTunes 8 visualizer, from Robert Hodgin's Magnetosphere (read: [CDM](https://cdm.link/flight404s-magnetosphere-the-new-visualizer-in-itunes-8/)) | black or dark ground, glowing balls, hundreds of sparks with faint trails, whole screen swells with the music (seen: [GIGAZINE](https://gigazine.net/gsc_news/en/20070512_magnetosphere/) captures of the plug-in) | everything, every frame |
| VU meter art in the nano 7 files (seen: 2107) | cream dial, red zone, thin needle, on black | needle. Where the nano uses it was not checked (voice memo, inferred) |
| Spotify Canvas, today | a 3 to 8 s vertical 9:16 loop that replaces the cover; loop styles: continuous, hard cut, forward-then-back (read: [Spotify](https://support.spotify.com/us/artists/article/canvas-guidelines)) | the whole screen |

Ours, no video files (proposed):

- **Sparks:** up to 150 soft dots of 12 px in the cover colours rising from a
  glow, brighter on loud parts. Integer maths, pre-made dot sprite, additive
  with a clamp.
- **Aurora (our Canvas):** 3 or 4 large soft blobs of cover colours drifting on
  a 45 x 60 grid, enlarged 8 times with the dithering we need anyway. A loop
  with no seam.
- **Needle:** two needles (left, right) on a dial we draw.
- Sound reacting needs a level value from the player engine. I did not check
  that one exists. Without it, move on a timer.

## 7. Charging and dock clock

Neither nano has a dock clock screen. The classic shows a large battery while
charging from power (read:
[classic guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1195_ipod_classic_160gb_user_guide.pdf)).
Ours (proposed): charger in and nothing touched for 30 s shows the chosen clock
face, a small battery and percent at the bottom, backlight low. Any touch or key
goes back. Our panel is an LCD, so burn-in is not a concern (inferred). The
charging page in UI2-SPEC stays as the first 5 s after plugging in.

## 8. Ambient Now Playing (ours, proposed)

```text
              no touch, no key                 "Screen off" setting
Now Playing ------- 30 s -------> Ambient -------- 2 to 30 min ------> dark
     ^                               |                                 |
     +------- any touch (eaten) -----+                                 |
     +------- power key ------------------------------------------------+
 play/pause, previous, next, volume: act at once and do NOT leave Ambient
```

```text
360 x 480, style "Cover"            style "Clock"
  y 20      9:41        78 %          analog face d 342
  y 60-400  cover 340 x 340           hands over the blurred cover
  y 425     Song title                y 440  Song title - Artist
  y 452     Artist
  y 474     thin progress line        thin ring = song progress
```

Styles, chosen in Settings: Off, Cover (still), Drift (5.2), Wall (5.3), Clock,
Sparks or Aurora. Track change: 0.4 s cross-fade. Default: Cover, because it is
free to draw and always shows the song.

Lock, wake and key behaviour belong to the lock study (`r-lock.md`); this page
only covers what is on the screen.

## 9. Cost per frame

Screen = 172,800 px. From `../MEASURED-DISPLAY.md`: with every pixel changing,
compare 2.3 ms + convert and write 7.9 ms, 59 fps, **before** drawing. The
display code writes only changed groups of 8 pixels. All figures here are
(inferred) from that; none is measured for these effects. "CPU" is share of
the one core, which also decodes audio.

| Effect | Changed px per frame | Share | Rate | CPU guess |
|---|---|---|---|---|
| Still cover, wallpaper | 0 | 0 % | none | 0 |
| Analog second hand | about 3,000 | 2 % | 20 fps (0.9 px per step) | under 3 % |
| Digital, once a minute | 28,000 small; 90,000 stacked | 16-52 % | once | 0 |
| Dot matrix digit change | 9,000 | 5 % | once a minute | 0 |
| Progress line | under 100 | 0 % | 1 fps | 0 |
| Wall, one tile turning | 14,400 | 8 % | 30 fps for 0.4 s | under 1 % average |
| Cover cross-fade | 115,600 | 67 % | 30 fps for 0.4 s | short burst |
| Needles | 3,000 | 2 % | 30 fps | under 5 % |
| Sparks | 30,000-60,000 | 17-35 % | 30 fps | 20-30 % |
| Drift (pan a cover) | 172,800 | 100 % | 15 fps | about 22 % |
| Aurora | up to 172,800 | 100 % | 12 fps | about 20 % |
| Backlight breathing | 0 | 0 % | sysfs writes | 0 |

Rules (proposed):

1. Pan a picture prepared once at 480 x 600 by copying rows (576,000 bytes). No
   live scaling, no zoom, whole-pixel steps.
2. Draw the second hand as short slices so each row damages only a few groups,
   never one big rectangle.
3. Any moving style stops below 20 % battery and after a set time.
4. Screen-on battery use is **not measured** on this device. Measure backlight
   and CPU draw before any moving style becomes a default.

## 10. Not seen or not done

- No video of nano 6 faces; gear motion and most face details are unknown.
- No picture of the classic screen saver or of the classic charging page.
- Speed and timing of the classic drift and of any flip wall: not measured.
- Second hand timing on the nano comes from NANO7-SPEC (emulator clock).
- iTunes LP animations and Magnetosphere motion: still pictures only.
- Nothing here was drawn or run on the HiBy R3 Pro.
