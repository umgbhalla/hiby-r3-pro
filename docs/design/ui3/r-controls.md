# ui3 research: quick controls

How to reach brightness, Bluetooth, gain and the rest from any page, in the look of 2012.
Date 2027-01-02. Nothing here was run on the player.

Marks: **[S]** seen in a picture by me. **[M]** read in a manual or page (link at the end).
**[C]** read in our code or in the stock player's files. **[I]** inferred. **(proposed)** our choice.
"x 360" means scaled so that the screen is 360 px wide.

## 0. Answer

- The nano 7 has **no quick panel**. It has a Home button that does four things, a Play key that counts
  presses, and everything else sits in Settings [M1].
- Apple's answer of that time was the **switcher tray** of iOS 4 to 6: a strip of dark cloth with a lock tile, three
  round keys, the music icon and the song name under them [S]. Control Center came a year later and looks different.
- Proposed: **pull the title bar down.** A dark glass panel of 360 x 360 comes out from under it: eight tiles,
  brightness, and the old tray as its last strip. Second way in: **hold Play** for 0.6 s.
- No volume slider in it. We have keys for volume, a reviewer of the stock player warns about it [M9], and a
  slip there can hurt ears.
- It fits the frame budget as a ready-made picture that slides: about 8 ms per frame (estimated, section 6).

## 1. What the nano 7 has instead

| Action | Result | Source |
|---|---|---|
| Home once, again | last Home page, then first Home page | known, NANO7-SCREENS |
| Home twice, quickly | Now Playing | [M1] p. 11, [M10] |
| **Home three times** | VoiceOver or inverted colours on or off. Off until a shortcut is chosen in Accessibility | [M1] p. 48, 51, [M10] |
| Home and Power for 6 s | restart | [M1] |
| Play x1, x2, x3; hold on x2, x3 | play, next, previous; fast forward, rewind | [M1] p. 53 |
| **Hold the headset button** | speaks title and artist. Keep holding: speaks playlists, + and - step through them | [M1] p. 53 |
| Speaker sign next to the volume | list of outputs. Three forms: waves = two wired outputs; grey Bluetooth = wired chosen; **blue** = Bluetooth chosen | [M1] p. 54, [S] |
| "Now Playing bar" above lists | none. Only a small play sign in the title bar, and a first row in the Music menu | [S] |
| Swipe from an edge | nothing described | [M1], by absence |
| Brightness, Bluetooth, sleep timer | Settings, or Clock for the timer. Several taps | [M1] |

Two older answers to "no Home button", both useful for us:

| Player | Trick | Source |
|---|---|---|
| nano 6 (touch, no Home button) | **hold anywhere** that is not an icon or control: Home | [M2] p. 12 |
| nano 6 | double press Power: next song, or play and pause, by choice | [M2] p. 21, [S] |
| nano 6, Now Playing | one tap shows keys; swipe left shows a second page of controls, two dots at the foot | [S], [M2] p. 21 |
| nano 5 (wheel) | hold the centre button: a small menu for the thing on screen | [M3] |
| nano 5 | Hold switch; a lock sign takes the place of the title | [M3] |

## 2. The iOS 4 to 6 tray, measured

Opens with two presses of Home, then one swipe to the right [M4]. With the screen locked, two presses show play
keys and volume at the top of the lock screen [S, M4].

| Part | iOS 6 guide picture, 320 wide [S] | x 360 |
|---|---|---|
| Strip | 320 x 94, at the foot of the screen | 106 high |
| Lock tile | x 17-74, y 14-72 (58), silver rim, radius about 9 | 65 |
| Three round keys | 42 across, centres x 113, 161, 208 | 47, pitch 53 |
| Music icon | x 246-303 (58); opens the app that plays | 65 |
| Song name | bold 11 or so, white, centred, base line about 10 above the edge | 12 |
| Cloth | y 0:212528 (shadow) 15:3A3D46 45:363942 88:2C2F34, threads +-4 | |
| Key, top to bottom | FAFDFF, then C0C3C6 under a slanted gloss line, foot A9ADB0; black sign; 2 px shadow | |
| Second page (swipe again) | volume line and a round AirPlay key, same height | [S] video |
| iPad strip, 768 wide | 116 high, **adds a brightness line** left of the keys, knob 24 | |

Details that are easy to miss:

- **The name line is also the answer line.** After a tap on the lock tile it says "Portrait Orientation
  Locked" for a moment, then the song name returns [S]. No pop-up is needed.
- The page behind is grey, pale and pushed up by the strip; it does not stay in place [S].
- First version (iOS 4, beta 3, May 2010) has the same order of five things [S]. The iOS 6 guide still shows the same five.
- Motion: the strip takes about 7 frames at 30 fps, **0.23 s**, fast at first [S, video, medium].

**AirPlay list** [S, video]: a sheet from below. Silver keys 307 x 47 (x 360), pitch 60, sign at the left, name centred, tick
at the right, then a gap and a black Cancel. Page behind dark. Same idea as our `output_sheet`.

**SBSettings** (not Apple; an add-on for unlocked iPhones, 2011) is the closest thing to a quick panel of that time [S]:

| Part | 320 wide | x 360 |
|---|---|---|
| Tile | 54 x 54, pitch 60, silver glass E5E8ED to A4A9AC, grey sign | 61, pitch 68 |
| State | a small bar switch **inside** the tile, 46 x 9, blue 295EBA to 70B2FF when on | 52 x 10 |
| Name | under the tile, white, regular | |
| Place | top of the pull-down page; three ridges at the foot as a handle | |

## 3. iOS 7 Control Center, the break in style

| Part | Apple's first picture, June 2013 [S], x 360 | What we take |
|---|---|---|
| Panel | from below, 477 of 638 high, **75 %** of the screen | ours 75 % too |
| Order | five toggles, brightness, song with keys and volume, AirDrop and AirPlay, four tools | nearly the same |
| Toggles | rings of 53, pitch 68, no names | tiles **with** names |
| On and off | white ring against black ring | easy to misread [I]. Ours: blue against black |
| Strips | brightness 51 high, song 166, AirPlay 51, lines across the full width | grooves, like the nano's Stopwatch |
| Handle | a wide arrow at the top edge | three ridges at the lower edge |

- Apple's first picture against beta 2: the timer sign went from a filled to a drawn clock [S, M5]; I see no other change of design. In September 2013 the
  order is still the same [S]. With no song it shows "--:--" and keeps the keys [S].
- **It opened by accident** in games and lists, and iOS 7 has a switch, "Access Within Apps", to stop that [M6]. In full
  screen apps the first swipe only showed a small tab, the second opened it [M7, search summary].
- Blur, thin lines and pale colours are 2013, not our year. We take the order of things, not the look.

## 4. Quick panels of other players

| Player | How it opens | What is in it | Source |
|---|---|---|---|
| **HiBy R3 Pro, stock**, from the top | pull down | 360 x **152**, tiles 60 at x 32, 114, 196, 278 and y 35, 95: Wi-Fi, Bluetooth, DLNA, AirPlay; gain, replay gain, output | [C] |
| **the same**, from below | pull up, rests at y 140 | 360 x **340**: tiles 60, pitch 80, two rows (adds sleep); two upright sliders 60 x 140, brightness and volume; box 140 x 140 with title and three keys | [C], photo [S] |
| same | tap switches; **hold** Bluetooth or Wi-Fi opens its settings page | tiles can be exchanged in System, Shortcut menu | [M8] |
| Astell & Kern KANN Ultra | pull down | five round tiles a page with names and dots, blue when on; 14 in all: Wi-Fi, Bluetooth, amplifier, EQ, crossfeed, gapless, replay gain, line out, wheel lock...; brightness line; "remove SD card" | [S], [M11] |
| same | **hold opens the settings page** | | [M11] p. 26 |
| FiiO M6 | pull down in **two steps** | first a thin row of five signs, then brightness, six tiles with names (Wi-Fi, Bluetooth, PO, Storage, Filter, AirPlay), gear | [S], [M12] |
| Sony NW-A55 | no edge swipe | four round tiles on top of Settings: brightness, noise cancelling, ambient sound, Bluetooth | [S], [M13] |
| same, playing | swipe up, down, left, right | sound page, library, queue, bookmarks. Three play keys stay at the foot of nearly every page | [S] |
| Shanling M0 | swipe up, **only in the main menu** | brightness, Bluetooth, play mode, play keys | [M14], not seen |

What they agree on: brightness, Bluetooth, gain, output. Wi-Fi where there is one. Hold a tile for its page.

What a reviewer of our player says [M9]: likes the pull-down; the pull-up repeats the keys on the side; the volume slider is
crude and easy to push by mistake; would rather have **EQ, gain and replay gain**.

"Pull down" is also what an R3 Pro owner already knows from the stock player. So pull down it is.

## 5. Proposal: the quick panel

### 5.1 Why from the top

| Way in | For | Against |
|---|---|---|
| **Pull the title bar down** | the bar has no up or down action; the finger starts on glass, not on a control; known from the stock player | the thumb must reach up (a small player, fine) [I] |
| Swipe up from below | easy: there is a wide black chin under the screen [S] | Now Playing has **volume at y 436 to 479**, the keyboard its last row, lists their last row, Home its dots. This is the iOS 7 accident again |
| Swipe in from the side | free on the left edge | right is "back" everywhere, left is "next page" on Home |
| Hold the title | easy to draw | taken: Home after 0.5 s [C] |
| Tap the battery | visible | x 280 and up is taken: play sign, Now Playing [C] |
| Two fingers | | the touch driver drops every report with two fingers [C, k13] |
| **Hold Play 0.6 s** | works blind, in any page, and answers "no Home button" | Play must then act when the key is **let go**, not when pressed, about 0.1 s later [I] |

Use the first and the last. Both open the same panel.

### 5.2 Layout

```text
x     0       90       180      270     360
y 0   .............. 9:41 ..........  play batt   dark bar, stands still
  32  -- light line -----------------------------
  42  [ Blue  ] [ Wi-Fi ] [ Out   ] [ Gain  ]     tiles 64 x 64
 122  Bluetooth   Wi-Fi  Headphones Low Gain      names, base line
 134  [ EQ    ] [ Sleep ] [ USB   ] [ Home  ]
 214   EQ Rock   24 min    Storage    Home
 224  == groove ================================
 250   sun  ===============O-------------   SUN   brightness
 274  == groove ================================
 282  [lock]     |<<      ||      >>|    [cover]  the old tray
 358          Amber Hour - Copper & Pine          name line = answer line
 370                   =====                      handle, three ridges
 391  -- dark line, shadow below ----------------
      the page, darkened; a tap here closes       88 px
 480
```

All (proposed), x, y as top left in the picture, like `UI2-SPEC.md`:

| Element | x, y | w x h | How |
|---|---|---|---|
| dark bar, time in the middle | 0, 0 | 360 x 32 | `bar_dark`, swapped in one frame |
| panel | 0, 32 | 360 x 360 | gradient 3C3F45 to 1B1C1F; row 32 white 16 %; row 391 black 80 % |
| shadow | 0, 392 | 360 x 6 | `bar_shadow` |
| tile, picture 72 x 72 | 9, 38, pitch 90 and 92 | visible 64 x 64, radius 12 | new, two pictures: off and on |
| sign in the tile | middle of the tile | 36 | white. New: headphones, gain dial, house |
| name | centres 45, 135, 225, 315; base lines 122, 214 | max 86 | Bold 14, `np_time` |
| groove | 0, 224 and 0, 274 | 360 x 2 | 0F1012, then 4A4D53 |
| small sun, big sun | 8, 234 and 320, 234 | 32 x 32 | `sign_sun_*` |
| brightness line | 48, 244 | 264 x 12 | `track_dark`, `track_fill_white` |
| knob | middle on y 250 | 38 x 38 | `knob` |
| lock tile | 12, 278 | 64, visible 56 | new, same glass |
| previous, pause, next | 88, 152, 216; y 282 | 56 x 56 | `sym_*`, shipped |
| cover | 288, 282 | 56 x 56 | cut or made once from the 64 px cover |
| name line | 180, 358 | max 336 | Bold 14; fades out if too long |
| handle | 160, 370 | 40 x 2, three times, pitch 5 | 0A0B0C, then 6A6E75 |

Tile off, top to bottom: 6A6E75, 3E4147 at 47 %, **hard step** 26282C, 34373C. Tile on: 7FA2EC, 3970E0, **step** 2562DD,
3F7BEA. 1 px light line inside the top, 1 px dark edge (0E1013, 10285C), shadow 2 px down. This is the nano's button glass
from `NANO7-SPEC.md` 4.3, on the material of its Stopwatch page.

Touch areas: tiles 90 x 92 without gaps; brightness 360 x 48 (y 226 to 273); lock 84 x 64, three keys 64 x 64, cover 84 x 64
(all from y 276); handle 360 x 28. None is under 44 except the handle, which also takes a drag from anywhere.

I drew this with the repo's own art tools in a scratch folder (host only, not in the repo). The mockup checks found no fault:
no name in it is wider than 86 px ("Headphones" is exactly 86), no touch areas overlap, all words reach 4.5 : 1.

### 5.3 What each thing does

| Thing | Tap | Hold 0.5 s | Name under it | Blue when |
|---|---|---|---|---|
| Bluetooth | on or off | Bluetooth page | "Bluetooth", or the connected device | on |
| Wi-Fi | on or off | Wi-Fi page | "Wi-Fi" | on |
| Output | `output_sheet` | same | Headphones, Balanced, Line Out, Bluetooth... | never |
| Gain | High to Low: at once. **Low to High: asks first**, as in Settings | Sound page | Low Gain, High Gain | High |
| Equalizer | on or off, keeps the last preset | Equalizer page | EQ Off, EQ Rock | on |
| Sleep | sheet: Off, 15, 30, 45, 60, 90 | same | Sleep Off, or minutes left | running |
| USB | sheet with Cancel and Set: Storage, USB DAC, Charge | same | the mode | never |
| Home | closes the panel, Home flies in | - | Home | never |
| Brightness | drag; takes the knob, never jumps | - | - | - |
| Lock | shows the lock page of `r-lock.md` at once, still lit | - | - | - |
| three keys | as on Now Playing | rewind, fast forward | - | - |
| Cover | Now Playing (what two presses of Home do on the nano) | - | - | - |

- **A tile turns blue only when the service says it is done.** Until then the sign is replaced by the 12 waiting
  pictures (`busy_*`, shipped). Radio start takes seconds; a tile that lies is worse than a slow one.
- **Name line as answer line**, from the iOS tray: "Bluetooth on", "High gain: 6 dB louder", "No output plugged in", for 2 s. Volume keys
  show "Volume 42" there too, in place of the big volume panel, which would cover the tiles.
- Output and gain keep the order from AGENTS.md: stop, switch, set the volume, play.
- Brightness never goes dark: lowest step still readable. Value to be found on the player. Save on lift, not while dragging.
- Nothing playing: keys grey, default record as cover, name line empty.
- Exchangeable tiles as in the stock player: later. Replay gain, shuffle and gapless are the first candidates.

### 5.4 Opening and closing

```text
finger down        first 12 px       follows 1:1        lift
in the start zone  more down than    lower edge =       past 1/3 (120 px) or
                   sideways          32 + way moved     faster than 300 px/s
     |                  |                 |                  |
 make dark copy     show dark copy    panel slides      yes: open, 200 ms max
 and panel picture  in one frame      from under bar    no:  back up, 200 ms

by key:  hold Play 0.6 s -> 16 frames, 270 ms, quad out
```

- The panel hangs on its **lower** edge: brightness and the play keys show first, the tiles last. So a short pull already shows
  what plays. It does not stop half way; one rest position is easier to learn than FiiO's two.
- Close: drag up anywhere except on the brightness line, tap the dark page below, hold Play again, hold Previous (back), or Power (dark, and
  closed on wake). 12 frames, 200 ms.
- The page below stands still while the panel is open. On close it is drawn fresh, so the time and the song are right.
- No closing by itself. The normal screen timer runs.

### 5.5 How it stays out of the way

**The start of the touch decides, once.** This rule exists already (`UI2-SPEC.md`, section 4); the panel adds one line to it.

| Page | Start zone for the pull | Who owned an up or down drag there | Result |
|---|---|---|---|
| Lists, settings | y 0 to 31 | the list, when the touch began in the bar | the bar gives it to the panel. From y 32 down everything is as today, also "pull down for the toolbar" |
| Home pages | y 0 to 75 | nobody; pages move sideways | no clash. The first 12 px decide between page and panel |
| Now Playing | y 0 to 75, bar and title | nobody | the seek line is at y 102 to 147, volume at 436: both untouched |
| Equalizer | y 0 to 31 | bands start at y 118 | no clash |
| Letter strip | y 0 to 31 | strip starts at y 32 | no clash |
| Keyboard open | y 0 to 31 | | panel first puts the keyboard away |
| Dialog, sheet, lock, USB storage, battery empty | none | | no panel; they need an answer first |

- Tap on the bar (top of the list), hold 0.5 s (Home), back sign and play sign keep working: they need a finger that **stays** within 12 px.
- A sideways drag from the bar is still "back".
- While a list still runs after a fling, a touch in the bar first stops it, as today.
- **Fast flicks.** The stock touch driver reports every 30 ms [C, k13]. A flick of 1500 px/s moves 45 px between two reports, so its
  first report may already lie in row 1 of a list. With the 30 ms wait patched out (`touchfast`) this should shrink, but nobody measured
  it with a finger. Log first reports with `touchfast log`, then decide whether lists get a zone of 44, as the bar has for taps.
- Count opened panels that were closed within 1 s without a tap. That is the number for "opened by accident" in the owner's test.

## 6. What it costs

| Step | draw | compare | send | sum |
|---|---|---|---|---|
| Panel slides, full size: 129,600 px | 1.0 | 1.4 | 6.0 | **about 8.4 ms** |
| First frame: dark copy, whole screen | 1.8 | 1.8 | 7.9 | **11.5 ms**, same as a dialog |
| A tile changes | 0.2 | 0.1 | 0.2 | 0.5 |
| Brightness line dragged | 0.2 | 0.2 | 0.1 | 0.5 |

Estimated with the numbers of `DRAW-BUDGET.md` (46 ns per pixel sent). Add 1.6 ms for 24/96 FLAC. Not timed.

- Panel and dark copy are made **when the finger touches the bar**, before it moves, in about 3.5 ms (estimated). Then the first
  moving frame only copies.
- No new page memory: the dark page uses `UI2_KEEP_DARK`, the panel `UI2_KEEP_A`, which is free when no page change runs [C]. To check: a page push
  from a tile must wait until the panel is gone.
- New art: two tile pictures, one lock tile back, nine white signs. About 50 KB (estimated), inside the 785 KB that are free in `ship/`.
- No blur, no blend over the page, no fade: same rules as the other sheets.

### What the code needs [C for "today"]

| Where | Today | Needed |
|---|---|---|
| `bar_input`, `ui2_app.cpp` | tap and hold only; a drag drops the claim | claim a drag that goes down; the page update must not see it |
| `ui2_app_key` | Play toggles on **press** | act on release, or at 0.6 s open the panel |
| `ui2_do_volume_step` | big volume panel | name line while the panel is open |
| sheets | output sheet belongs to Now Playing | must open from the panel too |
| service state | switches show the setting | "working" state for Bluetooth, Wi-Fi, output, USB |

## 7. Ideas, sorted

| Idea | From | Take it? |
|---|---|---|
| Pull-down panel with eight named tiles | stock HiBy, iOS 7 order, nano glass | yes, first |
| Tray strip with lock, keys, cover and name | iOS 4 to 6 | yes, inside the panel |
| Name line as answer line | iOS 4 to 6 | yes, cheapest good idea here |
| Hold a tile for its page | HiBy, Astell & Kern | yes |
| Blue speaker sign when Bluetooth is chosen | nano 7 | yes, in the volume line of Now Playing |
| Home tile | nobody; we lack the button | yes |
| Hold Play for the panel | our own | yes, after the owner tried it |
| Hold empty space for Home | nano 6 | no: holding a row opens the row menu |
| Swipe on the cover for a second page of controls | nano 6 | no: right is back, and one overlay is enough |
| Play keys on every page | Sony | no: costs a row of every list; we have real keys |
| Double press of Power | nano 6 | no: it delays every screen-off |
| Spoken title on holding the headset button | nano 7 | later; needs a voice |
| Two-step pull | FiiO | no |

## 8. Not found, not checked

- No video of a nano 7 output list in motion; its three speaker signs come from the guide.
- iOS 7 beta 1 on a real device: only Apple's own picture and a stage photo. Betas 3 to 6 not compared.
- Shanling's panel was read about, not seen. Fiio's first step is printed mirrored in its manual; order of signs therefore unsure.
- The tray's time comes from a 30 fps screen video, good to about 0.05 s.
- On the player nothing was tried: reach of the thumb, first touch reports at the top edge, hold time of Play, lowest brightness, waiting times of the
  radios.
- Fonts and icons may change (`r-fonts.md`, `r-icons.md`): "Headphones" has no spare pixel at Bold 14 in Inter. Helvetica-like faces are a bit
  narrower [I]; measure again.

## Sources

- M1 [iPod nano 7 guide, 2015](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf)
- M2 [iPod nano 6 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1551_ipod_nano_6thgen_user_guide.pdf)
- M3 [iPod nano 5 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1194_ipod_nano_5th_gen_userguide.pdf)
- M4 iOS 6 guides: [iPod touch](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1657_ipod_touch_ios6_user_guide.pdf),
  [iPhone](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1658_iphone_ios6_user_guide.pdf) p. 19, 60 (tray pictures),
  [iPad](https://cdsassets.apple.com/live/6GJYWVAV/user/locale/en-gb/ma1659_ipad_ios6_user_guide.pdf) p. 21 (with brightness)
- M5 [iOS 7 beta 2, what is new](https://iphoneincanada.ca/2013/06/24/briefly-whats-new-in-ios-7-beta-2-pics) (picture and text)
- M6 [OS X Daily, stop accidental Control Center](https://osxdaily.com/2013/09/27/stop-control-center-showing-games-apps-ios) (picture and text)
- M7 [CapTech, full screen apps in iOS 7](https://captechconsulting.com/blogs/ios-7-tutorial-series-gestures-and-fullscreen-layouts)
- M8 [HiBy R3 Pro manual](https://guide.hiby.com/en/docs/products/audio_player/hiby_r3pro/guide), "Quick operation"
- M9 [Headfonics, HiBy R3 Pro, page 2](https://headfonics.com/hiby-r3-pro-review/2)
- M10 [Macworld, nano 7 review](https://www.macworld.com/article/219471/review-ipod-nano-7th-generation-combines-the-best-of-its-predecessors.html)
- M11 [Astell & Kern KANN Ultra manual](https://artsexcellence.com/downloads/brochures/Astell-Kern-KANN-ULTRA-manual.pdf) p. 24 to 26
- M12 [FiiO M6 manual](http://user-guide.fiio.net/M6%20Comlete%20User%20Manual-V1.1-EN.pdf) p. 5
- M13 Sony NW-A55 [quick panel](https://helpguide.sony.net/dmp/nwa50/v1/en/contents/TP0002343060.html),
  [screens](https://helpguide.sony.net/dmp/nwa50/v1/en/contents/TP0002342840.html)
- M14 [Shanling M0 Pro manual](https://manuals.plus/asin/B0BPQVYBZG) (search summary)
- Pictures only: [iOS 4 beta 3 tray](https://macrumors.com/2010/05/04/latest-iphone-os-4-beta-gains-orientation-lock-and-ipod-controls-in-multitasking-interface),
  [iOS 5 tray and AirPlay list, video](https://www.youtube.com/watch?v=lJU_c_CcDBY) 2:19 to 2:36,
  [iOS 6 lock screen controls](http://osxdaily.com/2013/03/29/access-airplay-from-the-lock-screen-of-ios-devices-to-stream-music),
  [SBSettings on iOS 5](https://addictivetips.com/mobile/sbsettings-for-ios-5-now-available-on-cydia),
  [Control Center, Apple's picture](https://cultofmac.com/230954/ios-7-in-action-gallery),
  [stock R3 Pro pull-up panel, photo](https://moonstarreviews.net/hiby_r3pro_saber)
- Stock layout numbers: `hiby_pull_down_menu.view`, `hiby_pull_up_menu.view` in the 2.2 firmware, `layout/theme2` (not in the repo)
- k13: `docs/re/k13-touch.md`
