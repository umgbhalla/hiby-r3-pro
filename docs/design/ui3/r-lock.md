# Lock, wake and sleep

New facts and a design on top of NANO7-SCREENS.md section 15 and UI2-SPEC.md
`lock_screen`. Marks: **[P]** seen in a picture, **[M]** read in a manual or page,
**[S]** observed in our source, **[I]** inferred. "(proposed)" is our choice.
Nothing was run on the player.

## 1. The short answer

- The nano 7 has no lock screen and no hold switch. A dark screen is its lock:
  only Sleep/Wake turns it on again [M N7].
- What we add (a cover lock page with a slider) is iPod touch, not nano.
- Our player has play, previous, next and volume keys, so the lock page needs
  **no on-screen transport buttons**. Fewer touch targets, fewer pocket accidents.
- The biggest pocket fix is small: after an idle screen-off, a touch must not
  wake the screen (section 5, item 1).

## 2. What the real devices do

| Question | nano 6 (2010) | nano 7 (2012) | iPod touch, iOS 6 |
|---|---|---|---|
| Dim and off | dims after 20 s untouched, then off [M N6] | same [M N7] | locks after "a minute or two", settable [M T6] |
| Turn screen on | Sleep/Wake [M N6] | Sleep/Wake [M N7] | Sleep/Wake or Home, then drag the slider [M T6] |
| Touch while dim | not stated | tap lights it again [M N7] | - |
| Touch while locked and dark | - | not stated; nothing [I] | "nothing happens if you touch the screen" [M T6] |
| Screen on wake | Now Playing, or the clock with Time On Wake ("instead of Now Playing") [M N6] | last screen [I], or clock with Time On Wake [M N7] | lock screen [M T6] |
| Clock shows for | about 15 s [M R1] | not stated | - |
| Controls with dark screen | double press Sleep/Wake: next track, or play/pause (setting) [M N6] | Play/Pause once, twice next, three times previous [M N7] | volume keys work [M T6] |
| Audio controls when locked | - | - | double press Home [M T6] |
| Hold button a few seconds | off, music stops [M N6] | off, music pauses [M N7] | red "slide to power off" [M T6] |
| Idle, nothing playing | turns itself off [M N6] | same [M N7] | stays asleep |

- nano 7 owners report that pocket presses pause the music or switch it off, and
  miss the hold switch of older models [M F1, F2].
- A nano 6 reviewer disliked the half second or more between pressing Sleep/Wake
  and seeing the clock [M R2]. Wake must feel instant.
- nano 7 battery icon: less than 20 %, half and full; a bolt while charging, a plug
  when full [M N7]. It has six clock faces, changed on the clock screen by tapping
  the face, then arrows [M N7, R3].
- The nano 6 clock seen in a photo fills the whole square, with three page dots at
  the bottom over the face (clock, stopwatch, timer) [P W1].

## 3. iOS 6 lock screen, measured

From Apple's 320 x 480 screen picture in the iOS 6 guide [P T6, PDF page 54],
scaled by 1.125 to a width of 360. That makes it 540 high, so we have 60 rows less.

| Part | 320 x 480 | at width 360 |
|---|---|---|
| Status bar, small lock in the middle | y 0-20 | y 0-22 |
| Top panel, dark glass | y 20-175 | y 22-197 (175 high) |
| Time, thin white digits, centred | 150 x 45 at y 35 | 169 x 51 at y 39 |
| Previous, play, next (centres) | x 95, 160, 224; y 103 | x 107, 180, 252; y 116 |
| Volume slider (not a position bar) | x 12-308, y 130, knob 18 | x 13-347, y 146, knob 20 |
| Picture or cover | y 175-384 | y 197-432 |
| Bottom bar | 96 high | 108 high |
| Slider well "slide to unlock" | x 21-251, 49 high | 259 x 55 |
| Slider knob with arrow | 58 x 43 | 65 x 48 |
| Camera button | x 286 | not for us |

Seen in two later pictures of a music lock screen [P D1, D2] (iPhone, 6.0 and 6.1):

- Title block is three centred lines, about 16 px apart at width 360: artist grey,
  song white bold, album grey.
- 6.0 keeps a big clock and puts the title block under the controls. 6.1 moves the
  title block to the top and the clock shrinks into the status bar.
- The cover fills the screen behind the glass panel. The D2 picture is from a
  full-art add-on; stock iOS 6 shows the cover between clock and slider [M D3].

Very low battery on iOS 6 is a black page with one glass battery and a red sliver,
then a plug, arrow and bolt (or the bolt alone) under it [P T6, PDF page 34].
At width 360: battery about 227 x 110, centred, its top near 40 % of the height.

## 4. What our code does today [S]

| Fact | Where |
|---|---|
| Dim 15 s, off 45 s, standby 60 s by default | `halo_system.cpp` |
| Power click: screen off, and then only Power wakes | `g_key_off` |
| Idle screen-off: **any touch wakes it** | `halo_system_tick` |
| The waking touch is swallowed | `halo_hiby.cpp` |
| Held Power 1.5 s: switch off | `halo_input.cpp` |
| A lock page is drawn but nothing ever shows it by itself | `ui2_screens_misc.cpp` |
| On that page **any key** leaves it, volume too | `lock_key` |
| It says "Swipe to open" and has no slider of its own | `lock_draw` |
| "Keys with Screen Off" is a setting that nothing reads | only mapped in `halo_ui_data_core.cpp` |
| Power on the lock page would switch the screen off, not unlock as UI2-SPEC says | click handled in `halo_hiby.cpp` |

## 5. Proposed behaviour

```text
dark screen --Power--> wake page --slide--> last screen
     ^                     |
     +--- 10 s, or Power --+

wake page   music playing or paused       -> cover lock page
            stopped, Time On Wake on      -> clock face
            stopped, Time On Wake off     -> last screen, no lock
keys        act in the dark and on the lock page; they never unlock
```

1. **Dark means locked.** Only Power lights the screen, whatever turned it off.
   Change: set the "key off" state for idle screen-off too. (proposed)
2. Power always toggles the screen. It never unlocks. This is what iOS does [I].
3. Play, previous, next and volume keys never unlock. On the lock page a volume
   press shows the volume bar as usual.
4. Lock page and clock go dark 10 s after the last touch or key, dim at 8 s.
   The normal timers apply only to unlocked pages.
5. **Grace time:** a press within 5 s of an idle screen-off goes straight back to
   the last page, without slider. Not after a Power click. (proposed, our own)
6. Unlock by dragging the knob past 75 % of the track. Released earlier, it
   springs back in 150 ms. A tap does nothing. A swipe elsewhere does nothing.
7. Settings, under Screen: `Lock Screen` on/off (on), `Time On Wake` on/off
   (off, as on the nano), and make `Keys with Screen Off` work or remove it.
8. No multi-press on Play or Power: we have separate keys, and waiting for a
   second press would make the first one slow.

### Cover lock page, 360 x 480 (all proposed)

```text
y
  0   ..................  lock sign  ....................  bolt  battery
 36                           9:41                         digits 52 high
104                     Saturday, 2 January                14 px grey
112          +---------------------------------+
             |          cover 240 x 240        |           x 60-300
352          +---------------------------------+
376                        Amber Hour                      bold, white
398                  Copper & Pine - Dusk                  grey
402          ====------------------------------            2 px, no touch
416     ( [ -> ]          slide to unlock             )    x 24-336, 56 high
472
```

| Part | Box or baseline | Note |
|---|---|---|
| lock sign | 12 x 16 at 174, 6 | shipped `sign_lock` is 24 x 24; a small one is new |
| time | centre 180, baseline 84 | existing Regular 76 clock style |
| date | baseline 104 | new line |
| cover | 60, 112, 240 x 240 | already cached at 240 |
| title, artist | baselines 376, 398 | move up from 400, 422 |
| position line | 60, 406, 240 x 2 | optional; updates once a second |
| slider well | 24, 416, 312 x 56, radius 12 | pre-made picture |
| knob | 64 x 48, rides x 28 to 268 | finger target 80 x 64 |

- External source (AirPlay, DLNA, USB DAC): same page, source name as artist line,
  record picture if there is no cover.
- No cover: the shipped record. Nothing playing and no track: clock instead.

### Clock on wake

Use the nano face already measured in NANO7-SPEC section 7, scaled 1.5. Music never
lands here (it goes to the cover page), so no title is needed. A tap does nothing;
a swipe right leaves it for the last screen (proposed). No slider: an accidental
swipe from the clock starts nothing by itself.
If the clock has never been set, show no clock and no time on the lock page [I].

### Charging and low battery

| Event | Proposed |
|---|---|
| Cable in, screen dark | light 5 s: charging page, then dark; only if not playing |
| Cable in, screen on | only the bolt sign, as the nano [M N7] |
| Power pressed while charging and stopped | charging page, then off after 10 s |
| Full | plug sign instead of the bolt [M N7] |
| Power pressed, battery nearly empty | red-sliver battery 3 s, then dark [P T6] |

## 6. Draw cost [I]

| Case | Bands of 16 rows redrawn |
|---|---|
| First wake frame | all 30, once; backlight after it (the code already does this) |
| Standing lock page | none |
| Minute changes | about 5 |
| Position line | 1 per second |
| Dragging the knob | 4 to 5, with nothing else moving |

No blur or blend is needed per frame. The moving shine in "slide to unlock" would
keep one line dirty all the time; run it twice (about 2 s) and stop, or leave it.

## 7. Not found

- No picture of a nano 7 waking, of its charging page, or of a nano 7 clock on
  wake with music. Whether its Home button wakes it is not in the guide.
- Wikimedia and several review pages did not load.
- The iOS 5 lock screen was not seen in its own picture.
- Whether the R3 Pro's touch chip reports pocket touches through cloth: not
  measured. Whether its keys are easy to press in a pocket: not measured.

## 8. Sources

- N7 [nano 7 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf)
- N6 [nano 6 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1551_ipod_nano_6thgen_user_guide.pdf)
- T6 [iPod touch iOS 6 guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1657_ipod_touch_ios6_user_guide.pdf)
- D1 [iOS 6.0 and 6.1 lock controls](https://idownloadblog.com/2012/11/01/new-in-ios-6-1-lockscreen-music-controls)
- D2, D3 [full-art add-on article](https://idownloadblog.com/2013/05/06/fullscreen-album-art-tweak)
- R1 [Dallas News, nano 6](https://dallasnews.com/business/technology/2011/10/28/ipod-nano-is-the-same-but-way-different) (search summary only)
- R2 [Engadget, nano as a watch](https://engadget.com/2010-11-18-ipod-nano-review-as-a-watch.html)
- R3 [Macworld, nano 7](https://www.macworld.com/article/219471/review-ipod-nano-7th-generation-combines-the-best-of-its-predecessors.html)
- F1 [Ars forum, no hold button](https://arstechnica.com/civis/threads/ipod-nano-7th-gen-exposed-buttons-lack-of-lock-epic-fail.1206333)
- F2 [MacRumors, no hold button](http://forums.macrumors.com/threads/no-hold-button-on-ipod-nano-7th-gen.1539107) (search summary only)
- W1 [nano 6 review with photos](https://www.robertsetiadi.com/review-apple-ipod-nano-6th-generation/)
