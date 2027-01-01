# nano 7 screens, and where our features go

What the real iPod nano 7 shows with music on it, screen by screen, and which
of its screen types each feature of our player should use. The captures in the
emulator come from an empty iPod, so this file fills the gap from Apple's guide
and from video of a real unit.

Other files: pixels, colours and light are in `NANO7-SPEC.md`, fonts and tools
in `ASSETS.md`. No picture, icon or font of Apple is in this repo. The numbers
here come from looking and measuring only.

## How sure, and where from

| Word | Meaning |
|---|---|
| high | measured in Apple's own screen pictures, or two sources agree |
| medium | seen once, or read in one source |
| low | put together from art sizes or from iOS habits; not seen |
| (proposed) | our choice for 360 x 480; not tested on the device |

| Source | What it gave |
|---|---|
| S1 [Apple user guide, 2015](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf) | screen pictures, gestures. The pictures are 170 to 188 px wide, so sizes scaled up to 240 are good to about 2 px |
| S2 art sizes of the unpacked system (NanoEmu) | exact sizes of bars, overlay, knobs |
| S3 video of a real unit, YouTube `NMDXhMMeg3w`, 2:08 to 3:25 | motion, lists with covers, lyrics |
| S4 Macworld review, 2012 | no swipe to change track, 202 ppi |
| S5 TechRadar review, 2012 | no lock screen |
| S6 emulator captures (NanoEmu) | Bluetooth page, alert, settings, volume panel |
| S7 firmware notes `NanoApps-platform/docs/platform/P2b.md` | volume panel: 2 second timer; one press is 8 of 256 |
| S8 Apple community answers, through a search summary only | no search on the nano 7 |

## Three surprises

1. **There is no lock screen.** The nano wakes on the last screen, or on the
   clock if "Time On Wake" is on (S1, S5; high).
2. **There is no search and no letter keyboard.** Only a number pad for the
   passcode (S1 never mentions them, S8; medium to high). Ours must be our own
   design in the same material.
3. **The album page has no cover header and no track numbers.** It is a plain
   white list (S3; high for what was filmed).

## Size rule: same size in the hand, not 1.5 times

```text
              pixels      density               finger target
nano 7        240 x 432   202 ppi (read, S4)    row 58 px = 7.3 mm
ours          360 x 480   187 ppi (inferred)    row 64 px = 8.7 mm

width  x 1.50     more room for text, not bigger text
height x 1.11     seven rows fit on both:
                  27 + 7 x 58 = 433       32 + 7 x 64 = 480
```

187 ppi assumes a 3.2 inch panel, which we did not measure. 32 and 64 are already
`STATUS_H` and `ROW_H` in `halo_music_ui.cpp`. The separate 56 px header row we
have today goes away: the title moves into the status bar, as on the nano, and
the list gains almost one row.

## Gestures that hold everywhere

| Action | Result on the nano | How sure | Ours (proposed) |
|---|---|---|---|
| Tap a row | row turns blue, page slides in from the right, 0.30 to 0.35 s | high, S3 | same |
| Swipe right | back one level; the old row is blue and fades in about 0.2 s | high, S1 S3 | same, from anywhere except on a slider |
| Swipe left | next page, where there are pages | high, S1 | same |
| Flick | list runs on; a touch stops it and opens nothing | high, S1 | same |
| Tap the title bar | back to the top of the list | high, S1 | same |
| Pull a list down | shows a hidden toolbar (playlists) | high, S1 S3 | same |
| Hold an icon on Home | icons can be moved | medium, S4 | leave out at first |
| Home button once | last Home page; again: first page | high, S1 | we have no such key: hold the title bar 0.5 s |
| Home button twice | Now Playing | high, S1 | tap the play sign in the title bar |
| Play key x1, x2, x3 | play or pause, next, previous | high, S1 | keys exist for each; x1 only |
| Hold a key on x2, x3 | fast forward, rewind | high, S1 | hold Next or Previous |
| Long press on a list row | nothing found | medium | row menu, see "Row menu" |

Today a long press on our header means back. Hold for Home replaces that.

## 1. Title bar (every screen)

```text
nano y 0-27, ours y 0-32

browsing, silver      Songs                          play  bt  battery
                      x 10 bold, left                right edge, ends 6 px in

playing, dark         bt            9:41             play      battery
                      left          centre, white    right
```

- The battery picture is 26 x 13 on the nano (S2): green level, a bolt while
  charging, a plug when full. Ours 30 x 15 (proposed).
- A long title is cut with three dots. How sure: high.
- Now Playing, Home and Clock use the dark bar. Silver and dark bars slide with
  their page when the colour changes (S3).

## 2. Music menu

```text
nano y     ours y
0-27       0-32      Music                                     battery
27-85      32-96     [note]   Now Playing                      speaker
                              song name, grey
85-143     96-160    [list]   Playlists                              >
143-201    160-224   [mic]    Artists                                >
201-259    224-288   [disc]   Albums                                 >
...        ...       [note]   Songs                                  >

x nano     icon 8-37 (29 px)     label 44      chevron 8 x 13 at right
x ours     icon 14-46 (32 px)    label 60      chevron at 336
```

- White rows, 1 px light line under each. Grey line icons turn white on the
  blue selected row.
- "Now Playing" is there only when something plays.
- Tap: opens. Swipe right: Home. Long press: nothing.
- How sure: high.

## 3. Songs

```text
nano y     ours y
0-27       0-32      Songs                                     battery
27-85      32-96     Shuffle                        crossed arrows
85-143     96-160    Title, bold black                               .
                     Artist, grey                                    .
143-201    160-224   Title                                    speaker .
                     Artist                                          .

index strip    nano x 222-240     ours x 336-360, touch from x 328
letter tile    nano 103 x 103     ours 116 x 116, at x 16, middle of list
```

- The strip is a column of small grey dots, not letters (S1, S3; high).
- Finger on the strip: a grey glass tile with one big white letter fades in over
  0.10 to 0.15 s. **The list does not move while you drag. It jumps when you
  lift the finger** (S1 and S3; high). This is cheap for us: one tile per frame
  instead of a whole list.
- Tap a song: plays it, Now Playing slides in. Tap Shuffle: plays all, mixed.
- No covers in the song list. The playing song has a speaker sign at the right.

## 4. Albums and artists

```text
nano y     ours y
0-27       0-32      Albums                                    battery
27-85      32-96     [icon]  All Songs
                             97 songs
85-143     96-160    [cover] Album title, bold, fades out at right   .
                             Artist, grey                            .

cover   nano 57 x 57, x 0-57, touches the left edge and both row lines
        ours 64 x 64, x 0-64   (size 64 exists in hui_art)
text    nano x 66              ours x 76, soft fade x 312-328
```

- No chevron where the index strip is. Artists look the same, with a cover of
  that artist and "15 albums" as the second line.
- Artist page: title is the artist, rows are that artist's albums.
- During a fling a dark square with a note is shown. Real covers appear when the
  list slows down (S3; high). Our loader can do the same without looking wrong.
- How sure: high.

## 5. Album page

```text
nano y     ours y
0-27       0-32      Album name ...                            battery
27-85      32-96     Shuffle                        crossed arrows
85-143     96-160    Song title, one line, bold                speaker
143-201    160-224   Song title
```

- Tap: plays from that song. Swipe right: albums.
- Songs by several artists get the grey second line.
- How sure: high. The owner may want a cover header here. That would be our
  addition, not nano 7. If wanted: one 64 px row with the cover, year and
  number of songs (proposed).

## 6. Playlists

```text
at rest                                 after a pull down

0-27     Playlists                      0-27     Playlists
27-85    [list] Name               >    27-75    ( Add )          ( Edit )
                85 songs                75-133   [list] Name            >

toolbar          nano 48 px high, blue glass, two buttons of 110 x 33
                 ours 52 px high (y 32-84), two buttons of 164 x 38

edit mode        (-) Name                                grip
                 red minus 32 x 32 at left, grip 19 x 16 at right
after tap on -   (|) Name                     ( Delete ) red, 67 x 33
```

- Add makes "New Playlist 1", then you walk through the lists and tap songs;
  each has a blue plus. Done ends it. A name cannot be typed (S1; high).
- Drag a grip to move a row. Motion of the edit mode was not seen (medium).
- The toolbar springs back a little and then stays open (S3; high).

## 7. Now Playing

```text
nano y      ours y
0-27        0-32      bt            9:41          play     battery
27-87       32-92                Artist, light grey
                                 Title, white, bold
                                 Album, light grey
87-327      92-372               C O V E R
                      nano 240 x 240, edge to edge
                      ours 280 x 280 at x 40-320
327-432     372-480     |<<      |      ||      |      >>|
                      =======O------------------------------   [out]

centres     previous     pause        next         volume
nano        38, 363      120, 363     201, 363     y 411, x 10-229
ours        60, 410      180, 410     300, 410     y 456, x 16-344
```

The numbers of the nano come from the guide and agree with the art: title
panel 240 x 104 with its shadow, control panel 240 x 125 with its shadow
(S1, S2; high).

**Our screen is too short for a full-width cover.** 480 - 360 leaves 120 px for
all bars; the nano uses 192. Two ways (both proposed, compare them in a mockup):

| | A: whole cover | B: full width |
|---|---|---|
| Cover | 280 x 280, x 40-320 | 360 x 360, 40 px hidden at top and bottom |
| Sides | the same cover, stretched, darkened and blurred once per song | none |
| For | nothing is cut off | the nano's edge-to-edge look |
| Against | new cover size 280, not in hui_art | cuts 22 % of the picture |

I would start with A. Both are still pictures, made once when the song changes.

What each touch does:

| Touch | Result | How sure |
|---|---|---|
| Tap the cover | controls overlay, section 8 | high |
| Previous: tap; tap twice | start of song; song before | high, S1 |
| Hold previous or next | rewind, fast forward | high, S1 |
| Drag the volume knob | volume; the knob looks like turned metal, 21 px | high |
| Tap the output sign | output sheet, section 11; only with two or more outputs | high, S1 |
| Swipe right | back to the list | high, S4 |
| Swipe left or right on the cover | does **not** change the song | high, S4 |
| Long title | moves sideways by itself or with a light swipe | medium |

Ours: make the finger area of the volume slider 44 px high, although it looks
like 11 px. Hide the slider and say "Fixed volume" when `volume_fixed` is set.

## 8. Controls overlay (tap on the cover)

```text
nano y      ours y
87-99       92-106                 3 of 14
115         122       1:12                                 -3:11
137         146       =========O------------------------------
178         190        repeat     heart      shuffle      list
207         216       ---- end of the dark glass ----
207-327     216-372   lyrics, if the song has them

icon centres    nano 29, 92, 154, 215       touch 42 x 44
                ours 45, 135, 225, 315      touch 60 x 52
glass           black at 59 % (alpha 150 of 255)
```

- Fades in over 0.10 to 0.15 s. Tap again to hide (inferred). It did not hide by
  itself during the seconds filmed.
- Icons are white when off and cyan blue when on. Repeat: off, all, one (a small
  "1"). A touched icon gets a soft white glow.
- The second icon is Genius on the nano. We have no such thing: use the heart.
- Scrubber: drag the knob. Move the finger down and it goes slower (S1; high).
- With lyrics the **whole** cover goes dark and the text scrolls under the icons
  (S3; high). On the nano lyrics are plain text; ours are timed, so light the
  current line (proposed).
- How sure: high, except how it hides.

## 9. Track list behind Now Playing (our queue)

```text
nano y      ours y
0-27        0-32      dark bar, stays still
27-87       32-92               Album name, white
                                 *  *  *  *  *
87-145      92-156    Song title, white, bold                  speaker
                      3:39, grey
145-203     156-220   Song title
```

- Opened by the list icon. Slides in from the right in 0.27 to 0.33 s while the
  title bar stays (S3; high). Charcoal, not white. Five stars rate the song.
- Ours: one heart in place of the stars; "Queue" as the title when the songs are
  not one album. Pull down for Edit: minus removes, grip moves, Clear empties.

## 10. Volume panel (volume keys, outside Now Playing)

```text
                    nano                          ours (proposed)
panel               148 x 148, x 46, y 142        164 x 164, x 98, y 158
                    the middle of the screen      the same
look                black at 58 %, round r 10     same
speaker sign        76 x 68, white, above         84 x 75
level bar           132 x 12, x 54, y 267         146 x 13, x 107, y 297
                    thin light outline, white     same
                    filling, smooth, no steps
stays               2 s after the last press      same
```

- Seen and measured in an emulator capture (S6, `A4-Radio.png`; high). The 2
  seconds were read in S7 (medium).
- It does not block the page below (inferred).
- On Now Playing the slider itself should move instead (inferred).
- Show the percent from the engine, as a small number if wanted. Never show the
  raw hardware number: there 0 is the loudest.

## 11. Output sheet (from Now Playing)

```text
nano y      ours y
87-174      92-216    cover, darkened
174-        216-280   Headphones                               check
            280-344   Bluetooth speaker
            400-468   ( Cancel )  black glass button, x 16-344
```

- Slides up from the bottom. Silver glass rows, one check mark (S1; high for the
  look, medium for the timing).
- Ours: headphone, balanced, line out, S/PDIF, USB DAC, Bluetooth. Grey rows
  with a reason for what is not plugged in. The engine must stop, switch, set the
  volume and then play; the sheet shows a spinner until it says "done".

## 12. Bluetooth (and our Wi-Fi)

```text
nano y      ours y     pinstripe background, white cards with round corners
0-27        0-32      Bluetooth                            bt  battery
33-89       40-104      Bluetooth                            [ON |]
~118        ~130        Devices   (spinner)
134-191     148-212     Headphone name, blue when paired       (>)
                        Connected

card        nano x 5-235, r 10        ours x 8-352, r 12
switch      nano 57 x 33              ours 62 x 34, whole row is the target
(>)         nano 31 x 32, blue        ours 34 x 34, touch 64 x 64
```

- Tap a device: connect. Tap (>): its page with "Forget this Device". The bottom
  line says "Now Discoverable" (S1, S6; high).
- Spinner: 12 still pictures, not a live turn.
- Wi-Fi uses the same page with a lock and signal bars. A network with a password
  opens the keyboard, section 16.

## 13. Settings, choices and sliders

```text
link row        General                                            >
value row       Volume Limit
                Off                                                >
switch row      Sound Check                                  [ON |]
slider card     small speaker  =======O-----------   large speaker
choice page     Flat
                Rock          blue text, blue check            check
button card     ( Reset Settings )   text centred

row height      nano 58, ours 64      slider knob   nano 25, ours 30
```

- Groups of rows share one white card with round outer corners.
- The value stands **below** the label on the nano, not at the right.
- A choice applies at once and stays on the page. When it must be confirmed, a
  toolbar shows Cancel (grey) and Set (bright blue) (S1; high).
- Slider cards: drag only the knob or the track; a swipe right elsewhere is back.

## 14. Alert

```text
nano        x 11-228   y 152-270   navy glass, 2 px light rim, shadow
            page behind falls to 40 % brightness
ours        x 38-321   height by text, in the middle (proposed)

                     Text, white, centred, up to four lines
                  (             OK              )     38 high, ours 46
```

- Tap the button: closes with a fade. A tap outside does nothing (inferred).
- Size and light are measured in `NANO7-SPEC.md`, section 6 (high). A taller one
  with a title, "Connection Failed", x 13-229, y 145-289, is in an older capture.
- Two buttons side by side, a dangerous one red (proposed).

## 15. Wake, lock and charging

```text
nano    key -> last screen, or the clock face if Time On Wake is on
        dim -> off; a touch while dim makes it bright again

ours    key -> last screen                                   (default)
        key -> clock, cover, title, battery                  (option)

        y 0-32      dark bar
        y 32-120    9:41, large and thin; date below
        y 130-370   cover 240 x 240 at x 60
        y 384-432   title, artist
        y 440-470   "swipe to open", or press the key again
```

- A lock screen with a cover is our addition (proposed). Keep it optional.
- Charging on the nano: only the small bolt in the battery during normal use
  (high). On a computer a full page says "Connected" or "Sync in Progress" with a
  large glass battery or turning arrows. The parts exist (battery 142 high, cable
  115 x 194, arrows 120 x 120); their places were **not seen** (low).
- Ours, USB storage (proposed): full page, glass battery 150 high in the middle,
  "Connected", "Eject before unplugging", one button. No music while it shows.
- Low battery: alert at 10 %, full page with the yellow sign before power off
  (proposed).

## 16. Search and keyboard (ours, no nano model)

The nano's number pad is the model for the material: pinstripe page, blue
toolbar with Cancel, slate blue glass keys of 80 x 49, from y 238 down (S1).

```text
ours y     (all proposed)
0-32       Search                                            battery
32-84      (  rain|                         x )   ( Cancel )
84-276     three result rows of 64, same as the song list
276-480    Q W E R T Y U I O P      keys 36 x 51 pitch, four rows
           A S D F G H J K L
           ^  Z X C V B N M  del
           123     space          Done
```

- Results change while typing. Scrolling the results hides the keyboard and
  gives seven rows less the field.
- 36 px is 4.9 mm, small for a finger. Show the letter in a tile above the finger
  and take the letter on lift. The present 6-column pad has larger keys (about 54
  px); keep it as the fallback if typing tests fail.
- The same keyboard names playlists and takes Wi-Fi passwords.

## 17. Other types worth using

| Type | Look on the nano | How sure |
|---|---|---|
| Radio, playing | dark panel, large number in blue glow, no cover | high, S1 |
| Timer | dark wheel picker, green Start; "Sleep iPod" is an end action | high, S1 |
| Empty page | silver page, large pale icon about 126 px wide, bold grey line | high, S6 |
| About | white cards, label with the value below | high, S6 |
| Home | wallpaper, glass icons, page dots | see `NANO7-SPEC.md` |

## Row menu (ours)

The nano has no "play next" and no menu on a row (none found; medium). We need
one. Long press of 0.5 s on a song opens the sheet of section 11 with: Play next,
Add to queue, Add to playlist, Favourite, Go to album, Go to artist (proposed).

## Every feature of our player

"Now" is what `halo_music_ui.cpp` has today, observed in source.

### Music

| Feature | Now | nano 7 type to use |
|---|---|---|
| Songs | dark list | Songs, 3 |
| Albums, album artists, artists | dark list, chevrons | list with covers, 4 |
| Genres (composers and formats have no page yet) | text list | Music menu row without icon, 2, plus index strip |
| Album, genre, folder songs | song list | Album page, 5 |
| Folders | list with folder icon | Music menu row, 2, folder icon at left |
| Playlists: new, delete, add, remove, move | show only | Playlists with toolbar and edit mode, 6 |
| Playlist rename | not in the UI | keyboard, 16 |
| Playlist export | not in the UI | button card on the playlist's edit page, 13 |
| Favourites | list, heart | Songs, 3; heart in the overlay, 8 |
| Recently played (recently added has no page yet) | list | Songs, 3, without index strip |
| Sort order | not in the UI | toolbar on pull down, 6, then choice page, 13 |
| Search | own pad and results page | 16 |
| Radio stations | not in the UI | list, 2; playing: Radio, 17 |
| Queue: jump, move, remove, clear | list | Track list, 9 |
| Play next, add to queue | not in the UI | Row menu |

### Playing

| Feature | Now | nano 7 type to use |
|---|---|---|
| Now Playing | 200 px cover, bar, three buttons | 7 |
| Seek | bar under the cover | scrubber in the overlay, 8 |
| Shuffle, repeat | sheet and settings rows | overlay icons, 8; remove from settings |
| Lyrics | own page | overlay, 8 |
| Volume | sheet and settings row | slider, 7; keys: panel, 10; remove from settings |
| Output | not in the UI | sheet, 11 |
| USB DAC, AirPlay, DLNA as input | not in the UI | Radio type, 17: source name large, format below, no seek |
| Format line (FLAC 24/96, DSD64) | not in the UI | replaces "3 of 14" for 2 s, or a line on the track list page |
| Play error, notices | 3 s toast | small text in a panel like 10; alert only if the user must act |

### Sound settings

| Feature | Now | nano 7 type to use |
|---|---|---|
| Equalizer on or off | switch | switch card, 13 |
| EQ presets (10) | link | choice page, 13, as the nano's own EQ page |
| EQ bands (10) | ten sideways sliders | dark panel in the material of 7 with ten upright sliders, 34 px apart; opened by "Custom" |
| DSD mode | choice | choice page; DoP and Native stay grey with the reason below |
| Gain | choice | choice page with Cancel and Set, because High is louder |
| Digital filter (4) | choice, names cut | choice page, name on line 1, the rest in grey on line 2 |
| Balance | slider | slider card with L and R in place of the speakers, mark at 0 |
| Max volume | slider | slider card, as Volume Limit |
| Gapless | own page with a switch | switch row |
| Replay gain | choice | choice page |

### Connections, system

| Feature | Now | nano 7 type to use |
|---|---|---|
| USB mode | link | choice page with Cancel and Set; storage opens the page in 15 |
| Bluetooth on, scan, devices | list | Bluetooth, 12 |
| Bluetooth codec | in the data layer, no row | value row on the Bluetooth page, then choice page |
| Wi-Fi, networks | list | Bluetooth type, 12 |
| Wi-Fi password | not entered | keyboard, 16 |
| AirPlay, DLNA on or off | not in the UI | switch rows on the Wi-Fi page |
| Brightness | slider | slider card with a small and a large sun |
| Sleep timer | choice | choice page, time left below the label; the wheel is more work |
| Language | choice | choice page |
| Storage, eject | info rows | About type: bar of used space, then rows; button card "Eject" |
| Rescan, auto rescan | four rows | switch row, button card "Scan now", progress bar card |
| First scan, empty library | text on black | Empty page, 17, with progress |
| About | info rows | About, 17 |
| Diagnostics: battery, voltage, memory, CPU, fps, frames, present, uptime | 11 rows | About type in groups: Power, System, Screen |
| Diagnostics: button test, LED test, SD card | rows | value row, button card, value row |
| Reset settings, switch off, restart | rows, sheet | button cards, then alert with a red button, 14 |
| Clock on wake, lock page | none | 15 |
| Low battery, sleep due | notice | alert, 14, then the page in 15 |

Left out on purpose: pedometer, ebook reader, Genius, podcasts, stars, photos,
video and voice memos.

### Settings in groups, as on the nano (proposed)

One list of 24 rows becomes six short pages:

```text
Settings    Bluetooth          Off
            Wi-Fi              Off
            Sound              EQ, gain, filter, DSD, balance, limit,
                               replay gain, gapless
            Screen             brightness, wake, sleep timer
            Library            storage, scan
            General            USB mode, language, about, diagnostics,
                               reset, restart, switch off
```

## Where this differs from `NANO7-SPEC.md`

That file had no captures with music in them. For music screens use this one.

| Point | There | Here, and why |
|---|---|---|
| Bar height, ours | 30 | 32: with rows of 64 it fills 480 exactly, and both are in the code |
| Row height, ours | 58 to 60 | 64: seven rows, as the nano; 60 is fine if more rows are wanted |
| Cover in lists | 44 to 48 px, inset | 64 px, flush left: that is what the nano does (S1, S3) |
| Title x in the Music menu | 41, from an empty capture | about 44, from the guide, good to 2 px |

## What this costs us

- White lists are full-screen opaque pictures: same pixels as today's black ones,
  but every row line and round corner must come ready made.
- The overlay at 59 % black can be made once per song as a second, darkened cover
  strip (360 x 124), so showing it is a copy, not a blend. The fade needs a blend
  for about 7 frames.
- The index tile, the volume panel and the alert stand still: blend once.
- None of this was timed. See `DRAW-BUDGET.md` when it is there.

## Not done

- Not seen: the charging and "Connected" pages, edit mode in
  motion, auto-hide of the overlay.
- No real nano 7 was in hand. Video timing is good to about one frame of the
  sheets looked at, 0.05 to 0.07 s.
- Nothing was run on the R3 Pro. All 360 x 480 numbers are (proposed).
- The source UI was read, not changed.
