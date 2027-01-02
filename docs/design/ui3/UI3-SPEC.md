# UI3: lock screen, quick panel, settings, Cover Flow, clock and idle pages

Build plan on top of project rounds 12 and 13. Date 2027-01-02. All of it is for 360 x 480.
Second version: the points of `review.md` are worked in. Section 13 lists where, and the few places that differ from its advice.

## 0. Read this first

**What changes for the person holding the player**

1. A dark screen is a lock. Only Power lights it, so a pocket cannot press anything on the glass.
2. While music plays, waking shows the cover with "slide to unlock".
3. Pulling the title bar down opens a panel: Bluetooth, Wi-Fi, output, gain, equalizer, sleep, USB, Home,
   brightness and the play keys.
4. Settings are sorted by subject, and choosing an output really changes the output.
5. Cover Flow, wallpapers in nano colours, clock faces, and a large cover when you leave the player alone.

**What is real nano 7 and what is ours.** Shown again per screen.

| Part | From | Marked |
|---|---|---|
| Dark screen needs Power to wake | nano 7 guide, chapter 3. **What** shows then is not in the guide; "the last page" is (inferred) | nano 7 |
| Cover lock page with slider | iPod touch, iOS 4 to 6. The nano 7 has **no** lock page | iOS era |
| Quick panel | nothing like it on any iPod. Glass from the nano, tray from iOS 4 to 6 | our own |
| Settings cards, value under the name | nano 7 video | nano 7 |
| Footnotes, state on the first page | iOS 6 | iOS era |
| Cover Flow | classic, nano 3G to 5G, iPod touch. **Not** nano 7 | other iPod |
| Round clock faces, Time On Wake | nano 7 art; guide p. 43 | nano 7 |
| White face with coloured numbers | the nano art has 10 colour sets, we keep the 7 colours that can be read on white | nano 7, fewer |
| 12 wallpaper colours, 4 patterns; grid, then Cancel or Set | nano 7 art; guide p. 12 | nano 7 |
| Swiping through colours, the 12 dots, choosing a face by swipe and tap | - | our own |
| Clock while charging, idle cover page, wall of covers | the classic had a plain clock saver; the wall is a Mac screen saver | our own |
| Neutral glass, silver sliders, inset sheet | nano 7 guide pictures | nano 7 |

Guide = [iPod nano 7 user guide](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf).

**How sure is a number**

| Mark | Meaning |
|---|---|
| (drawn) | I drew it with the repo's own mockup tools and looked at it. Host only |
| (calculated) | from pixel counts and the prices in `../ui2/DRAW-BUDGET.md`, good to about 20 % |
| (device) | measured on the player earlier, with the source named |
| (source) | read in our code |
| (proposed) | a choice, not tested |

**Nothing in this document has run on the player.** All layouts are (proposed) and (drawn) unless a line says otherwise.
Sources of the look: `r-lock`, `r-settings`, `r-controls`, `r-coverflow`, `r-canvas`, `r-gaps`, `r-fonts`, `r-icons`,
`look-check` (all in this folder).

## 1. Rules for every screen

### 1.1 Must not break

| Rule | How this plan keeps it |
|---|---|
| Scrolling | No list page gets a new layer, blend or extra text while it moves. Two small extras, both only while the list **stands**: the row that fades after "back" (stops when a finger comes down) and the see-through letter tile (7.3) |
| Sleep | New pages use the same idle timer. Lock and clock go dark **earlier** than today. The only page that keeps the light on longer than the owner chose is Clock While Charging, with the cable in. Nothing calls `halo_system_activity()` from a timer |
| Smooth motion | Design aim: 8 ms or less (calculated) for anything that follows a finger. What counts in the end is the one pass mark in section 10 |
| Idle means no redraw | Every page lists its "at rest" cost. It is 0 unless the table names the one thing that moves. **True only after team A's first job in 1.3** |

### 1.2 The 8 ms line

The price model is right about cost but a frame can still miss the 16.7 ms screen beat. Earlier device runs, written in our
commit messages, show where that starts:

| Motion | Model | On time (device) |
|---|---|---|
| Songs scrolling | 6.1 ms | 97 of 100 |
| Sound settings scrolling | 10.5 ms | 86 of 100 |
| Music to Now Playing | 11.5 ms | 93 to 100 of 100 |
| Home slide | 11.8 ms | 418 of 477 |
| Zoom from Home | 12.9 ms | 71 to 89 of 100 |

So: **8 ms or less is the design aim for anything that follows a finger.** It is not the pass mark; that is counted on the player
(section 10). One single heavy frame (a page swap) may cost up to 12 ms if nothing moves in that frame. Decoding 24/96 FLAC adds 1.6 ms.

### 1.3 One top layer

Lock, clock, charging, idle page and quick panel are **not** pages in the navigation stack (it holds 8). They are one state
above it, so the page below stays exactly as it was. New file `ui/ui3_shade.cpp`.

```text
 strongest                                                     weakest
 EMPTY  >  LOCK or CLOCK  >  CHARGING  >  PANEL  >  IDLE  >  NONE
 battery   after Power       cable, stopped  pull    alone    normal app
```

| Rule | Detail |
|---|---|
| One state at a time | A stronger one replaces a weaker one. When it ends, the state is NONE, never the weaker one again. One exception: CHARGING may go on to the clock of 6.2, which is a kind of IDLE |
| Draw | While the state is not NONE, the app calls `ui3_shade_draw()` and not the page |
| Touch and keys | go to the shade first. The page gets nothing |
| Page work | the page still gets data events, not touches. It is redrawn once when the shade leaves |
| Dialog, sheet, keyboard open **before** | LOCK may cover them; they are still open after unlocking. PANEL and IDLE cannot start over them (the keyboard is closed first) |
| Dialog or sheet **on the panel** | one child of PANEL: NONE, SHEET or DIALOG. Output, sleep and USB sheet, High Gain question, and dialogs that come by themselves |
| Toasts and "10 % battery left" | wait until LOCK, CLOCK, CHARGING or IDLE is gone. On PANEL they wait until the panel rests, then open as its child |

**The child of the panel**

| Topic | Rule |
|---|---|
| background | a dark copy of panel plus page, made once in `UI2_KEEP_B` (free while no page moves) |
| Cancel, tap outside, hold Previous | back to the panel, which is still open |
| Power | closes child and panel and makes the screen dark |
| code | `ensure_kept_dark()` must draw into the slot it is given. Today it always fills `UI2_KEEP_DARK` (source), and the panel needs that one |

**Team A's first job: the shade must stop the page from repainting.** Today `ui2_app_tick` calls `halo_damage_all()` for every frame
with a finger down, for every event, and, with Now Playing on top, for every change of `position_ms`: nearly every frame of music (source).
Every "at rest" number below would be wrong.

```text
 today    song position moves -> page dirty -> halo_damage_all -> 30 bands
 new      song position moves -> shade: line one pixel longer? -> 1 band
                                                            no -> 0 bands
```

| While the state is not NONE | |
|---|---|
| `ui2_app_tick` skips | the page update, the page dirty flags and its last `halo_damage_all()` |
| the shade keeps what it shows | minute, whole pixel of the position line, battery step, song, knob x. It damages only the box that changed |
| `HUI_EV_ART` | damages only the cover box, and only if the art number is the song's. On LOCK the colours behind change with it: y 0 to 411, once |
| entering, leaving | one full repaint each |
| test | 300 frames with music playing and Now Playing below: at most 1 band per second, plus the new minute |

### 1.4 Names used below

Coordinates are x, y of the top left corner. For text, y is the base line. Text styles are the names in `mock_base.py`, so they
survive a font change. Sizes "Inter / Heros" are today's font and the one
round 13 brings in.

| Style | Inter / Heros | Colour | Used for |
|---|---|---|---|
| bar_dark, label | Bold 17 / 19 | FFFFFF, shadow | time, icon names |
| row | Bold 20 / 22 | 000000 | row title |
| sub | Regular 17 / 20 | 62666C / 666970 in settings, 777777 in music lists | row second line |
| note | Regular 15 / 16 | 3E495B | footnote |
| np_title | Bold 20 / 19 | FFFFFF | song |
| np_sub | Regular 17 / Bold 16 | E2E5EA / A9A9A9; **on the lock page E2E5EA in both** | artist, album |
| np_time | Bold 14 / 16 | FFFFFF | song times, "swipe to open" |
| tile_name | **Bold 14 in both** | FFFFFF | quick panel, letter line. One more face for round 13 to bake: at 16 the names do not fit, see 3.2 |
| clock | Regular 76 | FFFFFF | lock time |
| date (new) | Regular 17 / 20 | D0D2D6 | lock date, clock date |
| slide (new) | Regular 17 / 20 | E6E6E6 | "slide to unlock" |

I checked every label in this document in **both** fonts: none is cut, none leaves the screen (drawn).

### 1.5 Files and owners

| Team | May edit |
|---|---|
| **A, shell** | `ui2_app.*`, `ui2_screens_misc.cpp`, `halo_input.*`, `halo_system.*`, `halo_hiby.*`, new `ui3_shade.*`, `ui3_clock.*`, `ui3_idle.*`, `ui3_flow.*` |
| **B, pages** | `ui2_screens_now/library/settings/home.cpp`, `ui2_widgets.*`, `ui2_draw.*`, `halo_ui_data*`, fonts, `assets/ui2/`, new `ui2_soft.*` (blurred field), `ui3_wall.*` (wallpapers), and the small core items of section 9 |

`build.sh` finds new `.cpp` files by itself (source). Art needed by A is made by B in the round before; the tables name it.
Only one person uses adb at a time.

## 2. Lock screen and waking

Kind: page and slider **iOS era**; "only Power wakes" **nano 7**; music controls that come with a tap on the cover, **our own** place for them.

### 2.1 When which page comes

```text
 dark --Power--> LOCK ----- knob past 75 % ------------------> last page
 dark --Power--> CLOCK ---- sideways drag, 120 px or more ---> last page
 dark --Power---------------- neither applies ---------------> last page

 dark --cable in, stopped--> CHARGING --Power--> LOCK, CLOCK or last page
                                |
                                +-- 5 s --> dark (or the clock of 6.2)

 LOCK, CLOCK --Power, or 10 s without touch or key (dim after 8 s)--> dark
```

| Power opens | When |
|---|---|
| LOCK | music playing or paused, Lock Screen on |
| CLOCK (section 6) | stopped, Time On Wake on, clock set |
| last page at once | everything else |

| Event | Today (source) | New |
|---|---|---|
| Idle timer makes it dark | any touch wakes it | only Power wakes it |
| Power with lit screen | dark | same, also on LOCK and CLOCK: Power never unlocks. **One exception:** on the charging page Power runs the wake rule above |
| Hold Power 1.5 s | switches off | same |
| Play, Previous, Next, Volume | on the drawn lock page any key leaves it | they act and **never** unlock. Holding one does nothing more here |
| Touch while dimmed | lights up, touch is eaten | same |
| Key while dimmed | lights up, **key is thrown away** | lights up **and acts**. On the idle page it acts and the light stays low |
| Power within 5 s after the idle timer made it dark | - | straight to the last page, no slider, no clock (our own) |
| Setting Lock Screen off | - | music playing: Power goes to the last page. A touch still does not wake |
| No clock set since battery was empty | an invented time | no time, no date, and no CLOCK |

### 2.2 Layout

```text
 y                                                                  x 360
   8                          lock sign                        battery
  84                          12:59
 105                    Saturday, 2 January
 114        cover 240 x 240, x 60 to 299
 354
 377                        Amber Hour
 397                   Copper & Pine - Dusk
 405        =======---------------------------   240 x 2, song position
 411   ---------------- dark line -----------------------------------
 418     [ -> ]        slide to unlock                 x 24 to 335
 474
```

| Element | x, y | w x h | How |
|---|---|---|---|
| ground | 0, 0 | 360 x 411 | blurred cover at 62 %, **each colour cut off at 90 of 255**, stretched from the 45 x 60 field of `ui2_soft_field(art)`. No cover, or not this song's: gradient 26282B to 0A0A0B |
| lock sign | 172, 8 | 16 x 16 | new art, white |
| battery | 324, 8 | as the dark bar | not drawn before the first reading |
| time | 180, 84 centre | max 300 | clock. **Digits only**, also in 12-hour mode: "12:59" is 190 px, "12:59 PM" would be 325 and get cut (drawn) |
| date | 180, 105 centre | max 300 | date |
| cover | 60, 114 | 240 x 240 | `ui2_cover_get(art, 240)`, only if it is this song's. Else the shipped record |
| song | 180, 377 centre | max 336 | np_title, fades out if too long. No moving title here |
| artist, album | 180, 397 centre | max 336 | np_sub in E2E5EA. One line, not two: there is no room for three above the position line |
| position | 60, 405 | 240 x 2 | white 22 %, filled white 90 % |
| dark line | 0, 411 | 360 x 1 | 0C0C0C |
| foot glass | 0, 412 | 360 x 68 | 777777 to 4B4B4B |
| slider well | 24, 418 | 312 x 56 | new art, radius 12: 0E0E0E, 1E1E1E at 20, 343434; edge 0A0A0A |
| words | 206, 452 centre | max 226 | slide. Hidden while the knob is away from home |
| knob | 28, 422 | 64 x 48 | new art, radius 9: FFFFFF to E9E9E9, hard step, C9C9C9 to A5A5A5; arrow 30 px 5A5F66. Rides x 28 to 268 |

- The cut at 90 is for dark covers with one bright corner. Worst case after it: white 6.9 to 1, E2E5EA 5.5, the date 4.6. Without it a
  white patch gives white words only 2.7 (calculated). Cut while drawing the lock page; Now Playing keeps the field as it is.
- **The field must move.** Today it is private to Now Playing and is made only while Now Playing or the Queue is on top (source). Start an
  album from a list, or let the next song come in the dark, and the lock page would show an older album. So: a small shared file
  `ui2_soft` with its own art number. On `HUI_EV_TRACK`, **also while dark**, the shell asks for the 240 cover and makes the field from it.
  The 240 cache has one place, so it asks again when the screen goes dark and another cover sits there. Price: one decode of 168 to
  390 ms per album (device).

### 2.3 States

| State | What is different |
|---|---|
| playing | as drawn |
| paused | position line at 45 % strength; nothing moves |
| AirPlay, DLNA, USB DAC | artist line says the source; no position line unless the source reports a length |
| no cover | record picture, plain gradient |
| cover not ready on waking | gradient and record, then **one** swap. Never the colours of another album |
| song changes while lit | same album: only the words. Other album: words, cover and colours change together when the new cover is there, after 0.5 s at the latest (then gradient and record) |
| volume key | the usual volume panel, 196 x 200 |
| finger on knob | words off; the music controls go away |
| music controls open | dark glass over the lower part of the cover, see below. Cover, words and the play sign keep following the song |
| charging | bolt in the battery |
| stopped while shown | page stays; dark after 10 s |

Invented words on the present page ("Amber Hour", "Copper & Pine", "9:41") must go: they show when no song is loaded (source,
`ui2_screens_misc.cpp`).

### 2.4 Touch, keys, motion

| Touch | x, y | w x h | Does |
|---|---|---|---|
| knob | 20, 414 (follows the knob) | 80 x 66 | drag to the right. Only this starts anything |
| cover and the words below it | 24, 106 | 312 x 306 | a tap shows the music controls, or puts them away. It never unlocks and presses nothing |
| rest of the page | | | nothing |

**Music controls** (`ui3_lockctl.cpp`). Part of LOCK, not a state of its own. Seen on the host only, not yet on the player.

```text
 y                                                    x 66 to 293
 232   |   |<<     |    ||     |    >>|   |     three buttons, 76 x 64
 296   |------------------------------------|
 322   |  sign  =======(O)----------  sign  |     volume, knob 38
 347
```

| Part | Rule |
|---|---|
| Previous, Play or Pause, Next | act when the finger **lifts inside** the button, by the same calls as Now Playing. Slid off: nothing |
| volume | follows the finger from where it is, a touch alone changes nothing. Same call and same owner's limit as Now Playing. Line out: "Fixed volume" |
| AirPlay, DLNA, USB DAC | a button that the source does not offer is dim and dead |
| goes away | 5 s after the last touch on it, a tap on the cover beside it, a touch on the knob, the screen going dark |
| keys | act as always. The volume then shows on the line and not as the big sign, and the 5 s start again |
| light | every touch starts the page's 10 s again, as anywhere on this page |

| Motion | Time | Curve |
|---|---|---|
| knob follows the finger | 1 : 1 | - |
| let go before 75 % (knob x below 208) | 150 ms back | quad out |
| let go past 75 % | knob runs to the end in 80 ms, then the last page appears in **one** frame | quad out |
| music controls come, go | 150 ms, 200 ms, in place | quad out |
| light running through the words | twice in 2 s after waking, then it stands still. Second step, leave it out first | linear |

### 2.5 Redraw and cost

| When | Redrawn | ms (calculated) |
|---|---|---|
| waking | whole page once, **before** the light goes on (the code already waits for the first frame) | about 20 to 25, one frame |
| at rest, playing | position line: 1 band, at most once a second. Needs the first job of 1.3 | 0.2 |
| at rest, paused | nothing | 0 |
| new minute | 5 bands | 2 |
| dragging the knob | 4 bands; 4,380 px sent per frame (drawn) | under 1 |
| music controls coming or going | 10 bands, 38,400 px at most, for 9 to 12 frames (drawn) | not measured |
| turning the volume on them | 2,208 px at most for 5 px of finger (drawn) | under 1 |
| music controls open, nobody touches | nothing | 0 |
| unlocking | the page below, whole screen, once | 12 to 16, one frame, nothing moves in it |

Memory: no new kept page. New art about 20 KB in flash.

### 2.6 Needs

| From | What | State |
|---|---|---|
| `halo_system.cpp` | "only Power wakes" also after the idle timer (flag `g_key_off` is set only by a Power click today) | change |
| `halo_system.cpp` | `halo_system_idle_override(dim_ms, off_ms)`: changes the timers and **saves nothing**. (0, 0) = back to the owner's values; an off time of 0 alone = never dark. `halo_system_get_idle()` keeps answering with the owner's values | new |
| `halo_hiby.cpp` | split touch activity from key activity in `halo_hiby_frame_at`. On a dimmed screen only a **touch** is eaten, a **key** is delivered. On IDLE a key does not change the light; it only starts the Screen Off time again | change |
| `halo_hiby.cpp` | tell the shell why the screen went dark (Power or idle), when, and "waking now" before the first frame | new |
| `halo_system_clock_valid()` | ask it before drawing any time or date. The clock text of today invents a time when none was set (source). The title bars should ask it too | use it |
| core | `keys_screen_off` is stored but nothing reads it (source) | the input code must obey it |
| settings | `display/lock_screen` 1, `display/time_on_wake` 0 | new, in `halo.prefs` |

Why a new timer call: `halo_system_set_idle()` writes four settings to flash, each with its own sync (source). Used here it would write on
every wake, and a crash while locked would leave the owner's Screen Off at 10 s for good.

| Override | On entering | On leaving |
|---|---|---|
| LOCK, CLOCK | (8000, 10000) | (0, 0) |
| Clock While Charging (6.2) | (15000, 0) | (0, 0) |
| Idle page with Screen Off on Never, no cable (6.2) | (15000, 300000) | (0, 0) |

### 2.7 Battery and charging pages

```text
 y 170   battery, glass, 228 x 109 at x 66
 y 281   its mirror, 28 % to 0, baked in the picture
 y 392   78 %               np_title
 y 416   Charging           np_sub
```

| Page | Comes | Goes |
|---|---|---|
| Charging, green level 5BB82A | **only** when the cable is plugged in while dark and stopped | dark after 5 s, or the clock if Clock While Charging is on (6.2). Any touch does nothing. Power: the wake rule of 2.1, so lock, clock or last page |
| Battery empty, red level C1161C, 5 % wide | `HUI_EV_POWER_OFF` with value 1, or Power at 0 % | 3 to 5 s, then the player is off |

Cable in while the screen is lit: only the bolt appears, as on the nano. Power later, with the cable still in, is a normal wake. Ground black, words "Battery Empty", "Connect the charger".
iOS era. The level is one picture cut at 9 + 198 x percent. One full draw, then 0.

## 3. Quick panel

Kind: **our own**. The lower strip copies the iOS 4 to 6 tray, the glass is the nano's.

### 3.1 Layout

```text
x     0         90        180       270      360
y   0  ................ 9:41 .............. battery   dark bar, stays still
   42  [ Bluetooth ] [ Wi-Fi ] [ Output ] [ Gain ]
  122    Bluetooth     Wi-Fi   Headphone  Low Gain
  134  [ EQ ] [ Sleep ] [ USB ] [ Home ]
  214    EQ Rock      24 min    Storage     Home
  224  ------------------------------------------
  250  sun  ================O-----------   SUN
  274  ------------------------------------------
  282  [lock]    |<<      ||      >>|     [cover]
  358          Amber Hour - Copper & Pine
  370                    =====
  392  ---- edge, shadow; below: the page, dark ---
  480
```

| Element | x, y | w x h | How |
|---|---|---|---|
| dark bar with time | 0, 0 | 360 x 32 | `bar_dark` |
| panel | 0, 32 | 360 x 360 | 3C3F45 to 1B1C1F; top row white 16 %; last row black 80 % |
| shadow | 0, 392 | 360 x 6 | `bar_shadow` |
| 8 tiles | 9, 38; pitch 90 and 92 | picture 72 x 72, seen 64 x 64, radius 12 | new art `tile_off`, `tile_on` |
| tile signs | middle of the tile | 36 x 36 | white; new: headphones, gain dial, house |
| names | centres 45, 135, 225, 315; base lines 122, 214 | max 86 | tile_name |
| two grooves | y 224 and 274 | 360 x 2 | 0F1012, 4A4D53 |
| suns | 8, 234 and 320, 234 | 32 x 32 | `sign_sun_small`, `sign_sun_big` |
| brightness line | 48, 244 | 264 x 12 | `track_dark`, `track_fill_white` |
| knob | centre on y 250 | 38 x 38 | `knob` |
| lock tile | 12, 278 | seen 56 x 56 | new art |
| three keys | 88, 152, 216; y 282 | 56 x 56 | `sym_previous`, `sym_pause`, `sym_next` |
| cover | 288, 282 | 56 x 56 | cut from the 64 px cover |
| name line | 180, 358 centre | max 336 | tile_name |
| handle | 160, 370 | 40 x 2, three times, 5 apart | 0A0B0C, 6A6E75 |

Tile off: 6A6E75, 3E4147 at 47 %, hard step, 26282C, 34373C, edge 0E1013. Tile on: 7FA2EC, 3970E0, step, 2562DD, 3F7BEA, edge 10285C.

### 3.2 Tiles

| Tile | Tap | Hold 0.5 s | Name under it | Blue when |
|---|---|---|---|---|
| Bluetooth | on or off | its settings page | Bluetooth, or the connected device | on and ready |
| Wi-Fi | on or off | its settings page | Wi-Fi | on and ready |
| Output | output sheet | same | Headphone, Balanced, Line Out, USB DAC, S/PDIF, Bluetooth | never |
| Gain | High to Low at once. Low to High **asks first** | Sound page | Low Gain, High Gain | High |
| Equalizer | on or off, keeps the preset | Equalizer | EQ Off, EQ Rock | on |
| Sleep | sheet: Off, 15, 30, 45, 60, 90 min | same | Sleep Off, 24 min | running |
| USB | sheet with Cancel and Set | USB page | Storage, USB DAC, Charge | never |
| Home | closes, then Home opens | - | Home | never |

- "Headphones" is 86 px wide in Inter and 87 in Heros, so the tile says **Headphone** (79). Long device names fade out.
- A tile is blue only when the service says so. Until then the 12 `busy_*` pictures turn in place of the sign. After 15 s: stop,
  name line "Bluetooth did not start".
- The name line is also the answer line for 2 s: "Bluetooth on", "Nothing plugged in", and "Volume 42" for the volume keys. The big
  volume panel does not show here.
- There is **no volume slider**: a slip could hurt ears, and we have keys.
- A tile the hardware cannot do is not shown grey; the next tile moves up.

| Rest of the panel | Tap | Hold |
|---|---|---|
| Lock | closes the panel and shows LOCK, still lit, 10 s. With Lock Screen off, or music stopped: dark at once, as Power | nothing |
| Cover | Now Playing | nothing |
| Brightness | the knob goes down to raw 13 of 255 (5 %, proposed), **never to 0**: today's slider can switch the light off on a lit screen (source). One shared function for panel, settings and loading. Saved when the finger lifts. Look at the lowest step in the dark and adjust | - |

**Opening a page from the panel** (tiles held, cover, Home): the panel closes first. Then: page already in the stack, go back to it;
stack full (8 pages), go Home first and then open it; else open it. Today a full stack answers -1 and nothing happens (source).

### 3.3 Opening and closing

| Way | How |
|---|---|
| Pull down | touch starts at y 0 to 43 on lists, settings and Cover Flow, y 0 to 75 on Home, y 0 to 97 on Now Playing. First 12 px decide: more down than sideways |
| what moves | **like a blind:** the panel stands still, only its lower edge comes down. The tiles are seen first, the handle last |
| follows the finger | lower edge = 32 + way pulled, at most 392 |
| the page | stays bright while the edge moves. At rest the 88 rows below go dark; closing makes them bright again first |
| let go | open if past 120 px or faster than 300 px/s, else back. 200 ms at most, quad out |
| Hold Play 0.6 s | opens in 16 frames, 270 ms, quad out. Play therefore acts on **release** when the screen is lit. Dark screen: on press, as today |
| Close | push up, tap the dark page below (y 392 to 479), hold Play or Previous, or Power (then dark too). 12 frames, 200 ms |
| Not available | over a dialog, sheet, lock, clock, charging page, USB storage page, and while Cover Flow turns a cover |

Why 0 to 43: it is as high as the bar already is for taps, and touch reports come 30 ms apart, so a fast pull is often first seen
below y 31. Lists keep every drag from y 44 down. On Now Playing the lyrics scroll starts at y 76 today (source): move it to y 98; lyrics never
claim a drag that starts above that.

Tap on the bar, hold the bar for Home, back sign, play sign and sideways "back" stay as they are: a pull needs 12 px downwards first.

| Touch | x, y | w x h |
|---|---|---|
| tile | 0, 34; pitch 90, 92 | 90 x 92 |
| brightness | 0, 226 | 360 x 48. The knob never jumps to the finger |
| lock | 0, 276 | 84 x 64 |
| previous, play, next | 84, 148, 212; y 276 | 64 x 64. Hold previous or next: seek, as on Now Playing |
| cover | 276, 276 | 84 x 64, opens Now Playing |
| name line, handle | 0, 340 | 360 x 52, push up |
| dark page | 0, 392 | 360 x 88, closes |

### 3.4 Redraw and cost

| When | ms (calculated) | Note |
|---|---|---|
| finger touches the bar | 0 on screen | makes two pictures, one per frame: panel into KEEP_A, the **bright** page into KEEP_DARK |
| first frame | under 3 | the bar turns dark, first rows of the panel |
| edge follows the finger, 30 px per frame | under 3 | 23,400 px sent, 1.1 ms of it (drawn) |
| opens by itself, 16 frames | under 3 | 19,105 px on average, 33,840 at most = 1.6 ms to send (drawn) |
| closes by itself, 12 frames | under 4 | 23,369 px on average, 37,800 at most = 1.7 ms to send (drawn); the 88 bright rows are in the worst one |
| tile changes, brightness | 0.5 | 6 bands, 3 bands |
| at rest | 0 | a running busy sign: 1 tile, 12 times a second. Needs the first job of 1.3 |
| closing, last frame | up to 12 | page redrawn from live data, nothing moves |

30 px of edge is 10,800 px. About twice that is sent, because the screen has two buffers and each one also owes the change of the
frame before (`../MEASURED-DISPLAY.md`). The first version slid the whole picture: 131,344 px per frame, 8.4 ms.

**Memory: no new kept page**, but every slot has one owner at a time:

| Slot | While the panel is there | Else |
|---|---|---|
| KEEP_A | panel | page change |
| KEEP_B | background of a sheet or dialog on the panel | page change |
| KEEP_DARK | page, bright. Taking it clears `g_dark_valid` | dark page under a dialog; Cover Flow while it turns |

No page change can run together with the panel. New art about 50 KB. Settings: `display/quick_panel` 1 (pull), for owners who open it by accident.

### 3.5 Needs

| Where | What |
|---|---|
| `bar_input`, `ui2_app.cpp` | claim a downward drag; today a drag drops the claim (source) |
| `ui2_app_key`, `halo_input.cpp` | release and hold for **Play and Previous**. Only Power has that today. Previous sends its key when **pressed** and the hold is seen later (source), so "hold Previous = back" first jumps to the song before. New, screen lit: held under 0.8 s, act on release; 0.8 s or more, only the hold action. Dark screen: on press, as today |
| `hui_output()` | see 7.2 |
| sheets | output sheet must open without Now Playing below it, and as child of the panel (1.3) |
| core events | "working" and "failed" for output and USB mode; Bluetooth and Wi-Fi have STARTING and FAILED already |

## 4. Settings

Kind: cards, value under the name, small unnamed groups, wallpaper grid with Cancel and Set: **nano 7**. State on the first page and footnotes: **iOS era**.
Colour swipe with dots: **our own**.
Play From, Gain, Filter, Buttons: **our own**, because no iPod had them. No search: neither had one.

### 4.1 How a page is built

Today every settings page has its own fixed y numbers (source). Replace them by **one list of groups** that a single function places,
draws and hit-tests. Then moving a row is one line of text.

```text
 y  40  first card            card: x 8 to 351, 64 px per row
        next card             11 px lower if there is no footnote
        footnote line 1       28 px under the card, line 2 is 19 px lower
        next card             16 px under the last footnote line
        last card             12 px of stripes below it
```

| Part | Numbers |
|---|---|
| name | x 20, base line +39 alone, +27 with a value |
| value | x 20, base line +50, sub |
| arrow | 328, +22. Room for text 298 |
| switch | 280, +14, 64 x 36. Room for text 248 |
| footnote | centre 180, note, max 328, at most two lines, **one per card** |
| touch | the whole row, 344 x 64. The bar owns y 0 to 43, so the first 4 px of row 1 belong to it, as today |

### 4.2 The tree

Key is the name in `HUI_SET_*` without the front part, or a new `halo.prefs` key. "Was" tells where the row is today.

**Settings** (cards at y 40, 243, 446; end 586)

| Card | Row | Value line | Was |
|---|---|---|---|
| 1 | Wi-Fi | network, Off, Not Connected | same |
| 1 | Bluetooth | device, Off, Not Connected | same |
| 1 | Play From | AirPlay, DLNA, AirPlay and DLNA, Off | inside Wi-Fi |
| 2 | Sound | "Headphones, Low Gain" | same |
| 2 | Playback | - | new page |
| 2 | Display | - | Screen and Sleep |
| 3 | Library | "1,204 songs", or "No Card" | same |
| 3 | General | - | same |

**Sound** (cards at y 40, 295, 626; end 734)

| Card | Row | Kind | Key | Was |
|---|---|---|---|---|
| 1 | Output | list | `hui_output` | Now Playing only |
| 1 | Gain | Low, High | GAIN | same |
| 1 | Volume Limit | slider, code | VOLUME_MAX | same |
| 1, foot | "Output and gain change with the sound / stopped and the volume turned down." | | | |
| 2 | Equalizer | page | EQ_ON, EQ_PRESET | same |
| 2 | Tone | ten sliders | TONE_ON, TONE_0 to 9 | Listening Sliders |
| 2 | Balance | slider | BALANCE | same |
| 2 | Stereo Width | slider | WIDTH | same |
| 2 | Mono Audio | switch = WIDTH 0; off gives back the old width | WIDTH | new |
| 3 | Digital Filter | list of 4 | DAC_FILTER | same |
| 3, foot | "Most people hear no difference." | | | |

The DSD row is left out while only one of its choices works. About says "DSD plays as PCM".

**Playback** (cards at y 40, 307; end 543)

| Card | Row | Kind | Key | Was |
|---|---|---|---|---|
| 1 | Gapless | switch | GAPLESS | Sound |
| 1 | Fade on Skip | slider 0 to 3 s | FADE_MS | Sound |
| 1 | Replay Gain | Off, Track, Album | REPLAYGAIN | Sound |
| 1 | Playback Speed | slider 50 to 200 % | SPEED | Sound, "Speed" |
| 2 | At Start Up | Do Nothing, Last Song, Where I Stopped | RESUME | General, "Resume" |
| 2 | Pause on Unplug | switch | UNPLUG_PAUSE | General |
| 2 | Play Next Folder | switch | FOLDER_SKIP | General, "Next Folder" |
| 2, foot | "When an album or folder ends." | | | |

**Display** (cards at y 40, 115, 382; end 650)

| Card | Row | Kind | Key | Was |
|---|---|---|---|---|
| 1 | brightness line, no words | slider on the page | `display/brightness` | same |
| 2 | Wallpaper | grid, 4.4 | `display/wallpaper` | new |
| 2 | Lock Screen | switch | `display/lock_screen` | new |
| 2 | Clock Face | pages, 6.1 | `display/clock_face` | new |
| 2 | Time On Wake | switch | `display/time_on_wake` | new |
| 3 | Idle Screen | Off, Cover, Clock, Wall | `display/idle_screen` | new |
| 3 | Clock While Charging | switch | `display/charge_clock` | new |
| 3 | Screen Off | Never, 15 s, 30 s, 1 min, 5 min | `display/screen_off_choice` | same; "Off" is now called Never |
| 3 | Cover Flow | switch | `library/cover_flow` | new |

The Screen Off row shows the value of `halo_system_get_idle()`. Today a new player says "After 30 seconds" and waits 45 (source). **30 s is the one
default** in both places, because 45 is not in the list. The dim time is the smaller of 15 s and half of Screen Off.

**Library**: as today (meter, Free, Songs, Automatic Scan, Scan Now, Eject Card), plus Internal Storage and USB Disk when present.

**General** (cards at y 40, 179; buttons at y 574; end 634)

| Card | Row | Kind | Key | Was |
|---|---|---|---|---|
| 1 | About | page; holds Legal and Diagnostics | ABOUT, DIAGNOSTICS | two rows |
| 1 | Date & Time | wheels, zone, 24-Hour Time | CLOCK_24H, TZ_MINUTES | "Time" |
| 2 | Buttons | Buttons When Dark, Headset Buttons | KEYS_SCREEN_OFF, HEADSET_KEYS | two rows |
| 2 | USB | Storage, USB DAC, Charge | USB_MODE | first row |
| 2 | Sleep Timer | Off, 15 to 90 min | SLEEP_TIMER | Screen and Sleep |
| 2 | Switch Off When Idle | Never to 120 min | IDLE_OFF_MIN | "Player Off" |
| 2 | Charging Light | switch | LED | Screen and Sleep |
| 2 | Reset | settings (asks for the code first if one is set, 4.5), networks, library | - | one row |
| - | buttons Restart and Switch Off | 168 x 48 at x 8 and 184; touch 176 x 60 | - | two places |

Language stays hidden until a second language exists.

### 4.3 Words to use

| Instead of | Write |
|---|---|
| Unavailable on this hardware, Unsupported | leave the row out |
| 0 B free (no card) | No Card |
| Applied to the clock and the Time page. | nothing |
| Off keeps the player on until its battery ends. | Off: stays on until the battery is empty. |
| Tap twice to reset to 0. | Double-tap to centre. |
| R3PRO in one place, HiBy R3 Pro in another | HiBy R3 Pro everywhere |

### 4.4 Wallpaper page (grid, Cancel, Set: nano 7, guide p. 12)

| Element | x, y | w x h | How |
|---|---|---|---|
| ground | 0, 32 | 360 x 448 | 3C3F45 to 1B1C1F |
| thumbnails | x 24 and 192, y 50 + 216 per row | 144 x 192, frame 3 px: white = in use, else 0E0F11 | six: Graphite (today's), Plain, Rays, Dots, Rings, From Cover |
| touch | 12 and 180, y 40 + 216 per row | 168 x 216 | opens the preview |

Preview: the wallpaper on the full screen. Swipe left or right changes the colour; 12 dots at y 461 under it show which (both our own). The
colour changes in one frame, it does not slide. Recipes are in 6.3.

| Preview | x, y | w x h |
|---|---|---|
| Cancel, `btn_black` | 46, 404 | 130 x 48; touch 36, 398, 144 x 60 |
| Set, `btn_black` | 184, 404 | 130 x 48; touch 180, 398, 144 x 60 |
| colour swipe | 0, 44 | 360 x 354: **every** sideways drag that starts here belongs to the preview, so "swipe right = back" does not fire |
| back without change | | Cancel, hold Previous, or a sideways swipe that starts at y 0 to 43 |

### 4.5 Volume limit code

"Lock Volume Limit" below the slider asks for four digits twice; a locked slider needs them first. nano 7 had this.

| Element | x, y | w x h |
|---|---|---|
| "Set a Code", "Again", "Wrong Code" | 180, 72 centre | row |
| four fields | 48 + 68 i, 90 | 60 x 52 |
| 12 keys, 3 across: 1 to 9, then Erase, 0, Cancel | 4 + 120 i, 180 + 76 j | 112 x 48, touch 120 i, 166 + 76 j, 120 x 76 |

| Case | What happens |
|---|---|
| all digits erased | goes back without a code, as in the nano guide p. 25 |
| Cancel | back, nothing changed |
| 5 wrong tries | keys rest for 30 s, the title says "Wait 30 s" |
| Reset Settings with a code set | asks for the code first. Otherwise a child resets and the limit is gone |
| code forgotten | only over adb, by removing the one key `sound/limit_code` from `halo.prefs`. Say so in the help file, not on the page |

It stops a child, not a thief.

### 4.6 States, redraw, cost

| Topic | Answer |
|---|---|
| states of a row | normal, pressed (blue), blue row fading after back (300 ms), greyed only while something else must happen first ("Turn on Wi-Fi first") |
| scrolling | same drawing as now, so the same cost: 10.5 ms (calculated), 86 of 100 on time (device). It is **above** the 8 ms line today, so it counts as old motion in section 10. Do not add to it. Try: store **one period** of the stripes, 360 x 16 px = 11,520 bytes, and copy it. Not a kept page: the panel can be pulled over a settings page and would overwrite it |
| at rest | 0. Values come from events, not from reading every frame |
| memory | the group list is a few hundred bytes per page; thumbnails 331,776 bytes, only while the grid is open |
| core | output, reset of networks and library (section 9) |

Tests: the host tests tap fixed y places. They must ask the page for the place of a row by key, otherwise each move breaks them.

## 5. Cover Flow

Kind: **other iPod** (classic, nano 3G to 5G, iPod touch). The nano 7 did not have it.

### 5.1 Layout

```text
 y   0   <  Cover Flow                         play, battery
  92          |\ |\ |\  +---------------+  /| /| /|
              | \| \| \ |               | / |/ |/ |
              | /| /| / |    200 x 200  | \ |\ |\ |
 292          |/ |/ |/  +---------------+  \| \| \|
              mirror, 72 high, 42 % falling to 0
 396                     Amber Hour
 418                   Copper & Pine
 464     # A B C D E F G H I J K L M N O P Q R S T U V W X Y Z
```

| Element | x, y | Size | How |
|---|---|---|---|
| ground | 0, 32 | 360 x 448 | 000000, as the iPod touch |
| bar | 0, 0 | 360 x 32 | dark, back sign, "Cover Flow" |
| middle cover | 80, 92 | 200 x 200 | |
| side covers | outer edge 142, 161, 180 px from the middle | 66 wide; 176 high outside, 114 inside | three each side, seen as if at a right angle |
| mirror | y 292 | 72 high at the middle | stored with the cover, not blended while moving |
| album | 180, 396 centre | max 336 | np_title |
| artist | 180, 418 centre | max 336 | Regular 16, A9A9A9 |
| letter line | base line 464 | 27 letters, 12.6 apart from x 16 | Bold 14, A9A9A9; the letter in use white |
| big letter | 180, 404 centre | bold40 | replaces both text lines while the finger is on the letter line or flies over 5 albums a second |

### 5.2 Song panel

| Element | x, y | w x h |
|---|---|---|
| panel | 20, 84 | 320 x 396 |
| head | 20, 84 | 320 x 52, 6E83A3, 53698B, step, 465C7F, 3A4F70; album (button, 32, 106), artist (sub_sel, 32, 126) |
| rows | 20, 136 + 56 i | 320 x 56; song x 32 max 230, time right edge 328, base line +35 |

Six rows fit, 8 px of the next one show. The list scrolls inside y 136 to 479. Title, letter line and mirror of the middle are not drawn while it is open.

### 5.3 Touch and keys

| Touch | x, y, w x h | Does |
|---|---|---|
| covers, drag | 0, 44, 360 x 392 | 110 px = one album |
| covers, flick | same | flies to an album 1 to 10 away and stops **on** it |
| side cover, tap | its visible part, at least 80 px each side | comes to the middle |
| middle cover, tap | 80, 92, 200 x 200 | turns over |
| letter line | 0, 436, 360 x 44 | jumps to the letter; drawn 14 px high but listens over 44 |
| song, tap | 20, 136 + 56 i, 320 x 56 | plays the album from there, page stays |
| panel head, or beside the panel | 320 x 52 | turns back |

| Clash | Answer |
|---|---|
| swipe right is "back" everywhere | here covers own sideways drags from y 44 down. Back: back sign, a sideways swipe that starts in the bar, hold Previous (which no longer changes the song first, 3.5) |
| Previous and Next | change the **song**, as on every page. Turning them into "move the covers" is an owner question |
| pull-down panel | starts in the bar, y 0 to 43, no clash |
| Play, volume | as everywhere |

### 5.4 Motion

| Motion | Time | Curve |
|---|---|---|
| opening and leaving | the normal page push. A cross-fade (real one: 0.2 to 0.4 s) would blend the whole screen | as UI2 |
| after letting go | time constant 70 ms, at rest after about 0.3 s | exponential |
| album name | changes when the new cover is half way | no fade |
| turn to songs | 300 ms: cover to its edge in 150, panel opens in 150 | quad in, quad out |

### 5.5 Drawing it

A cover turned about its upright middle line keeps every picture column upright. So one screen column is one picture column, stretched.
For a cover between columns lo and hi with heights h_lo and h_hi:

```text
 t = (x - lo) / (hi - lo)       h = h_lo + (h_hi - h_lo) * t
 u = t * h_hi / h               which picture column
 step = 200 / h                 picture rows per screen row
```

- Covers are stored on their side, so walking down the screen walks forward in memory.
- One table of 360 columns is made per frame in update; each 16-row band only copies. Whole numbers only.
- Middle cover first, then outwards; a column that is taken is skipped. Nothing is drawn twice.
- Two copies: 200 columns (A) for the 5 nearest, 64 columns (B) for 15. Covers narrower than 96 px use B.

### 5.6 Loading

One cover takes 168 to 390 ms to decode, a big one 1.4 s (device, `UI2-SPEC.md`). So:

1. While moving: only the 64 px covers we already store for lists, stretched. No decoding is **started** while covers move.
2. At rest for 150 ms: ask for 240 px, **copy it once into the 240 place of our cache** (115,200 bytes, under 1 ms), then shrink from that copy to
   A and B in slices under 3 ms, swap. Middle first, then neighbours.
3. Nothing stored: dark tile 2A2C30 with a note.

| Trap | Rule |
|---|---|
| the picture the core hands out is good only until the next `pl_poll` (`player_api.h`), and we poll every frame | never slice from it. Slice from our copy |
| the 240 place is shared with the lock page | each slice checks the art number first. Changed: start that cover again |
| `ui2_cover_get()` has 12 places for 64 px covers, Cover Flow wants 15: they would push each other out every frame | Cover Flow never calls `ui2_cover_get(64)` while drawing. Each 64 px cover goes, stretched, straight into its B place in the tick it arrives |
| the finger moved on | drop a slice job when its album leaves the window of 15 |

Order: by artist, then album, as the iPods did. Our core can only sort by name or date (source), so until section 9 is done the order and the letters
are those of the album name. A library with no albums shows the normal empty page; the Cover Flow row is hidden under 3 albums.

### 5.7 Cost and memory

| When | ms (calculated) |
|---|---|
| fast fling, worst | 8.3; 12.4 with 30 % error and 24/96 |
| slow drag, mean | about 6.3 |
| turning to the songs | about 11, for 0.3 s |
| scrolling songs | under 6 |
| at rest | 0 |

With 24/96 the fling is about 9.9 ms, close to the 10.5 ms that misses 14 in 100. So expect to need the list below. If late frames show up, in this order: stop changing text while flinging, leave out the mirror while flinging, then 30 pictures a second.
Do not shrink the covers.

| Memory | Bytes |
|---|---|
| B for 15 albums | 522,240 |
| A for 5 albums | 544,000 |
| together, taken when the page opens, given back when it closes | 1,066,240 |
| song panel while it turns | 253,440, in KEEP_DARK, no new memory |

If the memory cannot be had: B only, middle cover from the 240 cache drawn flat. Never fail to open.

**First step is not the page.** It is a loop with made-up covers on the player, with 24/96 music running. Go on only if it meets the pass mark
of section 10: at most 3 late frames in 300.
Inner loop so far: 35 instructions for 4 pixels (compiled for our chip, not run).

### 5.8 Ways in

First row of the Music menu "Cover Flow", as on the iPods, and a cover sign at the right of the Albums bar (touch 236 to 279, 44 wide; the play sign
keeps 280 to 359). Opens at the album that plays, otherwise where it was left. Both vanish with the setting off.
Later: a sideways page of 480 x 360 (10.5 ms calculated, text must be drawn on its side).

## 6. Clock faces, wallpapers, idle page

### 6.1 Clock faces (look: nano 7; choosing them: our own)

Shown in three places: waking with Time On Wake, the idle page "Clock", and Clock While Charging.

```text
      Analog                          Digital
 y  48  Saturday, 2 January
 y  79  top of the ring d 342
           12
       9   +   3      centre 180, 250      y 268  12:59     118 px
           6                               y 314  Saturday, 2 January  PM
 y 421  foot of the ring
 y 456  PM
 y 476  swipe to open                      y 476  swipe to open
```

**Leaving the clock after waking** (state CLOCK):

| Input | Does |
|---|---|
| sideways drag of 120 px or more, left or right, started anywhere | last page, in one frame. The rest of that touch is eaten |
| tap, short drag | nothing |
| Power, or 10 s without touch or key | dark |
| Play, Previous, Next, Volume | act, the clock stays |

Without that drag nobody could get past the clock. "swipe to open" stands only here, not on the idle or charging clock: np_time, 8A8D92 on black,
3B3B3B on white, FFFFFF on a colour.

| Part, analog | Size |
|---|---|
| ring | 60 marks inside d 342. Minutes: dots of 3 px. Every fifth: dash 4.5 x 10 |
| numbers 12, 3, 6, 9 | bold40, centres x 180, 312, 180, 46, base lines 134, 266, 398, 266 |
| hour hand | 12 wide, 94 out, 18 behind, round ends |
| minute hand | 6 wide, 168 out, 18 behind |
| second hand | 3 wide, 166 out, 31 behind, E0301E on black, BF1900 on white |
| date, AM or PM | date style, centre 180, base lines 48, 456. Digital: AM or PM after the date on its line; longest "Wednesday, 30 September  PM" 281 px (drawn). None in 24-hour time. On white 3B3B3B, on a colour FFFFFF |

| Face | Ground and ink | Round |
|---|---|---|
| Analog Black | 000000, white | 3 |
| Analog White | FFFFFF, black hands. Numbers in one of seven colours: 3B3B3B, 008A96, BF6D93, C70007, 898C80, CE216C, 4886D6. They have 3.4 to 1 or more; the other five only 1.7 to 2.9 (calculated) | 3 |
| Digital | one of the 12 colours in the **"Drawn"** version of 6.3, because the digits are white | 3 |
| Dot Matrix | black, dots 4 px apart, 11 colours | later |
| Tall Digits, 10 over 09 | digits 172 high need a font of about 110 KB | later |

Choosing is our own way; on the nano you tap the face and then arrows, or use Settings and Set (guide p. 43). Clock Face opens the face on the
full screen. Swipe changes the face, tap changes its colour. Cancel, Set, their touch areas and "back" are those of the wallpaper preview in 4.4; swipe
and tap count from y 44 to 397.

| Movement | Redraw | Cost (calculated) |
|---|---|---|
| second hand glides, 20 steps a second, 0.3 degrees each | 2,138 px sent per step (drawn) | about 1.5 ms per step, 3 % of the chip |
| new minute | digital: 7 bands | 3 ms once |

The second hand moves only on the page after waking, which is dark after 10 s. While charging and on the idle page it is **not drawn**: then the
page rests for a whole minute.

Draw the hands as short rows, not as one box. At rest otherwise 0. Hands are drawn by code; only the 118 px digits are new art, about 30 KB.

### 6.2 Idle page

Kind: **our own**. The classic had a clock saver that hid the song, and people disliked it. Ours keeps the song.

```text
 Now Playing, music on --- would dim ---> idle page ---> dark as set
      ^                                      |
      +------- any touch, eaten -------------+
 play, previous, next, volume act and do not leave it
```

It starts when the screen dims, at the same low light, and only when Now Playing is the top page and music plays. It does not keep the
screen on longer than the owner chose.

| Screen Off | Dims and idle page starts | Dark | Idle page is seen for |
|---|---|---|---|
| 15 s | 7.5 s | 15 s | 7.5 s |
| 30 s (default) | 15 s | 30 s | 15 s |
| 1 min | 15 s | 1 min | 45 s |
| 5 min | 15 s | 5 min | 4 min 45 s |
| Never, on battery | 15 s | **5 min, only from the idle page** | 4 min 45 s |
| Never, cable in | 15 s | never | until touched |

Rule: start = the smaller of 15 s and half of Screen Off. Times count from the last touch or key. A key on this page acts, leaves the light low, and
starts only the "Dark" time again. Holding a key does nothing more.

| Element, "Cover" | x, y | w x h |
|---|---|---|
| ground | 0, 0 | black |
| time | 180, 26 centre | bar_dark |
| battery | 324, 10 | |
| cover | 0, 40 | 360 x 360. Until that size is loaded: the 312 one at 24, 64 |
| song, artist | 180, 428 and 452 centre | np_title, np_sub, max 336 |
| position | 0, 476 | 360 x 2, 2A2A2A, filled BEBEBE |

"Clock" is the chosen face without second hand, song name at base line 476 (np_time, max 336). Clock never set: Cover is shown instead.

**"Wall"**, the moving one. 3 x 4 covers of 120 x 120 fill the screen. No words: who wants the song picks Cover.

| Topic | Value |
|---|---|
| motion | every 4 s one cover turns over in 0.4 s (24 frames): narrower to nothing, other cover, wider again. Never the same place twice in a row |
| sent | 10,647 px per moving frame on average, 14,400 at most = 0.7 ms (drawn). Between turns 0 |
| memory | 12 covers, 345,600 bytes, from the heap when the page starts, given back when it ends. The cache has only 4 places of 120 px |
| loading | one cover at a time, each copied in the tick it arrives. A place turns only when its next cover is there |
| stops turning, picture stays | under 20 % battery, or 5 minutes after the last touch or key |
| shows Cover instead | fewer than 12 albums with a cover, no memory, or Cover Flow or the wallpaper grid is open below |

| When | Cost (calculated) |
|---|---|
| coming in | one frame, about 12 ms, nothing moves |
| song changes | one swap, no fade |
| at rest | position at most 1 band per second, 0.2 ms; paused: 0. Needs the first job of 1.3 |

Later, only after battery drain with the lit screen is measured, and with the same stops as Wall:

| Style | What moves | Cost (calculated) |
|---|---|---|
| Drift | one large cover slides slowly | whole screen at 15 a second, about 22 % of the chip |
| Sparks, needles | follow the music | the core gives no loudness value today (source) |

**Clock While Charging** (our own), with its own switch in Display, off at first because the light stays on all night:

| Topic | Rule |
|---|---|
| starts | cable in, no music playing, clock set, screen lit and 15 s without touch or key, on any page without dialog, sheet or keyboard; or after the 5 s of the charging page. With the switch on this comes before Screen Off, also at 15 s |
| shows | the chosen face without second hand, low light, "78 %" at base line 476 |
| stays | lit as long as the cable is in |
| ends | touch (eaten): last page. Power or cable out: dark. Keys act and the clock stays, as on every idle page |

### 6.3 Wallpapers (nano 7 patterns, drawn by our code)

| Pattern | Recipe for 360 x 480 |
|---|---|
| Plain | one colour |
| Rays | meet at 180, 556; one light and one dark ray every 2.9 degrees; dark = 85 % |
| Dots | ground first times 0.84; 8 px dots, 16 apart, every second row moved by 8; dot = 14 % lighter than that ground |
| Rings | rings 16 apart round two corners; dark = 88 % |
| From Cover | Rays in the strongest colour of the song's cover, made new when the album changes and the page below is not Home |

White words need enough contrast (4.5 to 1), so the lighter nano colours are darkened. "Drawn" is what we use on Home.

- In Rays and Rings the **lighter** part is the "Drawn" colour itself, so they pass as they are.
- Dots were too light: white on a dot had only 3.6 for nine colours and 4.1 for CE216C (calculated). With 0.84 the icon names keep 4.5 after
  rounding to the screen's 65,536 colours (drawn with two colours). The review's 0.87 fell to 4.4 there.
- Test for every pattern, From Cover most of all: after making the picture, the brightest pixel in the rows with icon names must have a luminance
  below 0.183. If not, darken the whole picture and test again.

| nano | Drawn | nano | Drawn | nano | Drawn |
|---|---|---|---|---|---|
| 3B3B3B | 3B3B3B | BFBF00 | 7A7A00 | 898C80 | 74776D |
| ABABA1 | 76766F | F76A52 | C35441 | DAC5A6 | 817462 |
| 008A96 | 00838E | BF6D93 | A86081 | CE216C | CE216C |
| 5BAD53 | 45833F | C70007 | C70007 | 4886D6 | 4077BE |

Of the clock faces, Digital uses "Drawn"; only the numbers on the white face use the nano values (6.1).

Made once into 345,600 bytes, then copied. That is the same work as today's still wallpaper: Home slides at 11.8 ms, **above the 8 ms line already**,
so the picture must not cost more than now. Measure Home before and after; if it is slower, keep Graphite as default. At rest 0.

## 7. Fixes for screens we already have

Kind: **nano 7** unless the row says otherwise. Strongest first. Full list: `r-gaps.md`.

### 7.1 Now Playing

Round 13 brings three centred lines (artist, song, album) and a title panel of about 66 px. The numbers here are made for that.

```text
 y   0   <            9:41            >  battery    3B3B3B to 2E2E2E
  51              Night Ferry                       3F3F3F line, then
  70                Cranes                          343434 to 2A2A2A
  88            Harbour Lights
  98   -----------------------------------------
 118   0:42           1 of 11           -3:10       only after a tap
 128   ======O------------------------------        x 15 to 344
 158   repeat  shuffle  heart  words  list          2A2A2A to 1C1C1C
 206        cover stays clear
 388   |<<        |       ||       |       >>|      4B4B4B line, 3F3F3F
 452   =================O-------------  <)))        line x 15 to 290
```

| Element | x, y | w x h | New value |
|---|---|---|---|
| title glass | 0, 0 | 360 x 98 | 3B3B3B to 2E2E2E at 31; line 3F3F3F at 32; 343434 to 2A2A2A at 97. **No cover colour in any panel** |
| artist, song, album | 180 centre, base lines 51, 70, 88 | max 328 | np_sub, np_title, np_sub |
| cover | 24, 98 | 312 x 290 | the 312 cover without its first 11 and last 11 rows. Not scaled |
| sheet over the cover | 0, 98 | 360 x 108 | 2A2A2A, 232323 at 60, 1C1C1C; shadow below |
| times | 15 left and 345 right, base line 118 | max 60 | np_time; "1 of 11" centre, 6 px round "of" |
| seek line | 15, 128 | 330 x 14 | new art `silver_track`, `silver_fill`: 787878 line, FFFFFF, CCCCCC, ADADAD |
| its knob | centre on y 135 | 26 | new art: turned metal FFFFFF to 9A9A9A, dark rim |
| five signs | centres 36 + 72 i, 178 | 40 x 40 | as today |
| key panel | 0, 388 | 360 x 92 | 4B4B4B line, 3F3F3F, 333333, 2C2C2C to y 439, then flat 272727 |
| grooves | 119 and 240, y 392 | 2 x 45 | 171717 and 3A3A3A |
| key signs | as today | 56 x 56 | steel, from round 13 |
| volume line | 15, 452 | 276 x 14 (to x 290) | silver, knob 30 on y 459, its centre goes from x 30 to 276, so it ends at x 291 and never lies on the Output touch. No sign at the left end. Fixed volume (Line Out): line at 40 % strength, does not react |
| Output sign | 320, 442 | 32 x 32 | speaker with waves, blue when Bluetooth is the output |

| Touch | x, y | w x h |
|---|---|---|
| cover | 0, 98 (with the sheet: 0, 206) | 360 x 290 (360 x 182) |
| seek | 0, 108 | 360 x 46 |
| five signs | 72 i, 154 | 72 x 52 |
| previous, play, next | 120 i, 388 | 120 x 48 |
| volume | 0, 436 | 300 x 44 |
| Output | 300, 436 | 60 x 44. A tap opens the sheet; a drag that starts here still turns the volume, as today |

Cost: **less** than today. The panels no longer depend on the song, so they are drawn as gradients. Today's stored panels take 97,920 bytes
(`g_np_title_px`, `g_np_ctrl_px`) and can go. The blurred field stays; the sides and the lock page use it.
The quick panel starts its pull at y 0 to 97 here, so the lyrics scroll starts at y 98 (3.3).

### 7.2 Output sheet and row menu

**Choosing an output does nothing today** (source, `ui2_screens_now.cpp`: the row waits 600 ms, shows a toast and never calls the core).
This is the first thing to repair, because it tells the person something untrue.

| Element | x, y | w x h | How |
|---|---|---|---|
| page behind | 0, 0 | 360 x 480 | ready dark copy, bar too |
| card | 21, bottom at 404 | 318 x 52 per row | radius 10, **one** gradient FAFAFA to B7B7B7 over all rows, lines ACACAC and E2E2E2 |
| row words | 180 centre, +33 | max 230 | row, black |
| tick | 300, +12 | | black, on the output in use |
| Cancel | 21, 416 | 318 x 52 | 626262, 2A2A2A, step, 000000; white |
| touch | 21 | 318 x 52 each | tap above the card closes |

With four outputs the card starts at y 196, with six at y 92. Row menu: same card, the song name as a grey head row, at most six rows.

| Output row | Shown when |
|---|---|
| Headphones | always |
| Balanced 2.5 mm, Line Out, S/PDIF, USB DAC | the jack reports it |
| device name | connected; "Bluetooth" if on but not connected: opens the Bluetooth page. The invented name "Night Drive" goes |

```text
 tap a row -> busy sign -> core: stop, switch, set volume, play
                                |                |
                        HUI_EV_PORT: tick   HUI_EV_NOTICE or 5 s:
                        moves, sheet shut   old tick, its words
```

Volume 0 is the **loudest** in this chip and a switch can reset it. The order above belongs to the core; check it on the player with
headphones **out** before anyone listens, and ask the owner before the first sound.

### 7.3 Small ones, all cheap

| # | What | New value | Cost |
|---|---|---|---|
| 1 | Blue row after coming back | words black at once, blue fades over 300 ms. `ui2_row_selected` takes the amount already (source). Stop it when a finger comes down | 1 row per frame, 1.5 ms |
| 2 | Play sign in the silver bar | 7699DB, 447FE7, 315EB1 with 1 px white below; **two bars when paused** | 0 |
| 3 | Battery before the first reading | draw nothing | 0 |
| 4 | Letter tile | 16, 182, 116 x 116, radius 19, 6B6B6B, gloss 868686 above a slanted line, inner line CACACA. **Solid while the list moves, as today; 84 % see-through once it stands** | moving: as today. Standing: 1.2 ms, once |
| 5 | Error toast | white ! in a triangle, "This file can't be played." No numbers | 0 |
| 6 | Toast on Home | y 372 to 420, above the dots | 0 |
| 7 | Volume limit dialog | bar dark too | 0 |
| 8 | Switch | knob slides in 8 frames | 0.4 ms |
| 9 | Playlist buttons | two equal ones, x 8 to 172 and 188 to 352; 95A7CB, 678CB6, step, 597FAC, 5681AE | 0 |
| 10 | Date wheels | one box 320 x 190, 5 rows of 38, ends fade to 0E0E0E, dark page | 2 ms while turning |
| 11 | Key balloon on the keyboard | 61 x 118 over the key, letter at double size | 1 ms |
| 12 | Long lyric lines | wrap to two lines, 24 px apart | same |
| 13 | Equalizer off | fill A8ACB2, knobs at 60 % | 0 |

### 7.4 Letters and icons: round 13, not this plan

Round 13 puts in TeX Gyre Heros and the sharper icons from `r-fonts.md`, `r-icons.md` and the corrections of `look-check.md`.
This plan only adds:

| Topic | Ask |
|---|---|
| Bold 14 | needed for tile names and the letter line. `look-check.md` wants it for artist and album too, so it is not extra |
| Date, "slide to unlock" | Regular 20, no new face |
| Digital clock | Regular 118, digits and colon only, about 30 KB |
| Second line in music lists | 777777 on white is 4.48 to 1, a hair under 4.5. 747474 would pass and looks the same |
| Old pages | names get 5 to 13 % wider: run `mock.py` with the new fonts and look for cut words |

## 8. Settings, memory

### 8.1 New keys (`halo.prefs`, owned by the UI)

| Key | Values | Default |
|---|---|---|
| display/lock_screen | 0, 1 | 1 |
| display/time_on_wake | 0, 1 | 0, as on the nano |
| display/clock_face | face x 16 + colour. A colour the face does not have reads as its first | 0, Analog Black |
| display/idle_screen | 0 off, 1 cover, 2 clock, 3 wall | 1 |
| display/charge_clock | 0, 1 | 0 |
| display/wallpaper | pattern x 16 + colour | 0, Graphite |
| display/quick_panel | 0 hold Play only, 1 also pull down | 1 |
| library/cover_flow | 0, 1 | 1 |
| sound/limit_code | 4 digits or empty | empty |

`display/screen_off_choice` keeps its numbers (0 Never, 1 to 4 = 15 s, 30 s, 1 min, 5 min); the default time in `halo_system.cpp` goes from 45 to 30 s. Brightness below 13
reads as 13. An unknown value reads as the default. Each page works with its default before its settings row exists, so the teams do not wait for each other.

### 8.2 Memory

| Item | Bytes | When |
|---|---|---|
| UI2 today: kept pages, covers, Now Playing | 2,382,792 | always (source) |
| limit checked while compiling | 2,621,440 | (source) |
| Now Playing panels no longer stored (sizes from before round 13) | -97,920 | always |
| wallpaper | +345,600 | always, if not Graphite |
| one period of the settings stripes | +11,520 | always |
| **always, new** | **2,641,992** | 20,552 over the limit |
| Cover Flow | +1,066,240 | page open |
| wallpaper grid | +331,776 | page open, never together with Cover Flow |
| idle Wall | +345,600 | while it shows, never together with the two above |
| **most at one time** | **3,708,232** | with Cover Flow |

The blurred field (16,200 bytes with its scratch) only moves to another file; it is in the first row already. Sheets on the panel and the lock
cover use places that exist.

So the limit has to go up to 2,752,512 (2.625 MB) for the fixed part. Before that, read free memory on the player with a large library and 24/96
playing. `DEVICE-CHECKS.md` **expects** about 35 MB free; that number has not been measured here. Flash: new art about 150 KB (estimated).

## 9. What the core and the data layer must provide

| # | Needed | Today | For | Round |
|---|---|---|---|---|
| 1 | `hui_output(hui_port)`, calls `pl_output`; 0 = by plug. Fake version too | core has it, UI never calls it (source) | sheet, panel, Sound | 1 |
| 2 | port change keeps the order stop, switch, volume, play, and reports done or failed | not checked | same | 1 |
| 3 | obey `keys_screen_off` | stored, unread (source) | lock | 1 |
| 4 | reason and time of the last dark screen | not kept | lock | 1 |
| 5 | release and hold for Play and Previous | both act on press (source) | panel, back | 2 |
| 6 | failed state for USB mode | none seen | panel | 2 |
| 7 | reset networks; reset library | only all settings (source) | settings | 3 |
| 8 | sort albums by artist, and letters by artist | name or date only (source) | Cover Flow | 4 |
| 9 | strongest colour of a cover | none | wallpaper From Cover | 3 |
| 10 | loudness value, 20 times a second | none (source) | sparks, needles | later |
| 11 | `halo_system_idle_override(dim_ms, off_ms)`, saves nothing | the only call saves four settings (source) | lock, clock, idle | 1 |
| 12 | touch and key activity apart; a key on a dimmed screen is delivered | one flag, key is dropped (source) | lock, idle | 1 |
| 13 | `ui2_soft_field(art)` in its own file | private to Now Playing (source) | lock | 1 |
| 14 | lowest brightness 13, one function | slider writes 0 (source) | panel, settings | 1 |
| 15 | `ui2_app_tick` leaves the page alone while a shade state is on | repaints everything (source) | all of the shade | 1 |

Not needed: new art sizes. 64, 120, 240, 312 and 360 are all there (source).

## 10. Order of work

Each round ends with a build the owner can use. A and B share no file inside a round.

```text
         team A, shell                  team B, pages
 round 1  dark = locked, lock page       real output, neutral Now Playing
 round 2  quick panel                    inset sheets, small fixes, groups
 round 3  clocks, idle, Wall, charging   settings tree, wallpapers
 round 4  Cover Flow: covers             sort by artist, song list, rest
```

**Before round 1:** project rounds 12 and 13 (letters, icons, three title lines) must land. They change the same files. Round 1 here is then
project round 14.

### Round 1: what you notice the same day

| Order | A | B |
|---|---|---|
| 1 | `ui3_shade` with its states, still empty: the page stops repainting (1.3), with the 300-frame test | `ui2_soft_field`, its own file |
| 2 | idle screen-off is locked too; `halo_system_idle_override`; touch and key activity apart; lowest brightness; 30 s default | `hui_output` and the sheet that really switches |
| 3 | lock page, slider with plain boxes; 240 cover and field asked for on every new song, also in the dark (plain gradient until B's file is there) | blue row fades, pause sign, no fake battery |
| 4 | real words, no invented song or time, grace time, `keys_screen_off` | neutral glass, grooves, silver lines, shorter volume line, Output sign |
| 5 | final knob and well | art: knob, well, lock sign, silver lines, metal knobs, and **for round 2** tiles and their signs |

### Round 2

| Order | A | B |
|---|---|---|
| 1 | Play and Previous act on release; hold Play opens the panel, hold Previous no longer changes the song | sheet and row menu as inset card, callable from anywhere; panel uses them |
| 2 | panel picture, edge like a blind, close | 7.3: letter tile, error toast, toast on Home, dialogs, switch, playlist buttons |
| 3 | tiles with real states, brightness, lock tile, name line | settings pages as lists of groups, **same rows as before**; tests find rows by key |
| 4 | sheets and dialogs as child of the panel; page already open or stack full | Screen Off shows the real time; lyrics scroll from y 98 |
| 5 | pull from the bar | 118 px digits and battery art for round 3 |
| 6 | **Cover Flow timing loop on the player** | |

### Round 3

| Order | A | B |
|---|---|---|
| 1 | charging and empty page | new tree and words |
| 2 | Analog and Digital face, Time On Wake **with the sideways drag out of it** | wallpaper maker with the contrast test, Home uses it |
| 3 | idle page Cover and Clock, Clock While Charging | grid and preview |
| 4 | face chooser, opened from Display | volume limit code, resets (code first) |
| 5 | Wall, default off | strongest colour of a cover, From Cover |

### Round 4, only if the timing loop passed

| Order | A | B |
|---|---|---|
| 1 | covers, drag, flick, title with 64 px art | sort by artist in the core |
| 2 | sharp covers at rest, sliced from our own copy, mirror | Music row, Albums sign |
| 3 | letter line, turn over | rest of 7.3 |
| 4 | song panel | sort order choice in the lists |

**Later, if wanted:** Mixes of four covers, Drift, sparks, Dot Matrix, Tall Digits, cover growing into Now Playing, sideways Cover Flow,
stopwatch, light running through "slide to unlock".

### Checks for every round

**One pass mark for motion, all measured on the player with 24/96 FLAC playing:**

| Motion | Passes when |
|---|---|
| new: lock knob, panel, Wall, Cover Flow and its timing loop | at most **3 late frames in 300** |
| old: Songs, Albums, Home slide, page changes, **all settings pages** | not more late frames than the build before |

If a new motion fails, run Songs in the same build too. Songs itself was late 3 in 100 in an earlier run, so a miss may belong to the music or the screen
and not to the new page. Then use the fallback written in its section.

| Check | Passes when |
|---|---|
| Host pictures of every state in this file, at least: lock playing, paused, no cover, cover not ready, no clock, 12-hour time; panel open, half, working, failed, with a sheet; each settings page; each clock face with its way out; Cover Flow at rest, half way, no art | looked at by a person, not only compared |
| Layout | no word cut by accident, touch areas 44 px or more, none overlap |
| Rest | 300 frames without touch: 0 bands drawn, except the one moving thing named here. Lock, panel, clock and idle page are tested **with music playing and Now Playing below** |
| Flash | 20 wakes and unlocks write no setting |
| Sleep | goes dark in time: lock and clock 10 s, charging 5 s, all other new pages as in the table of 6.2, Clock While Charging not at all; 20 wakes show no old picture before the new one, also after a song change in the dark |
| Keys | dimmed lock page and idle page: the **first** Next changes the song. Hold Previous 1 s: the song does not change |
| Pocket | screen dark, wipe and press the glass for a minute: nothing happens, music goes on |
| States | model-check the shade (section 1.3) with TLC: every state has a way to the last page, **CLOCK by the drag**, CHARGING by Power; Power always works; a child of the panel ends in the panel or in the dark; no touch reaches the page below |

## 11. Questions for the owner, with what we do if nobody answers

| # | Question | Default |
|---|---|---|
| 1 | Cover lock page on, although the nano 7 has none? | on, switch in Display |
| 2 | Volume and play keys work with a dark screen? | yes, as today |
| 3 | In Cover Flow, do Previous and Next move the covers? | no, they change the song |
| 4 | Hold Play for the panel and hold Previous for back make a short press answer on release, about 0.1 s later. Fine? | yes |
| 5 | Idle page on Now Playing when the screen dims: Cover, or the moving Wall? | on, Cover |
| 6 | Brightness, output and gain in the panel, no volume slider? | yes |
| 7 | Mono Audio, Play From, and the other new words in 4.2 | as written |
| 8 | Did you mean wallpapers, or a settings page like WhatsApp with coloured signs in front of the rows? | wallpapers, and nano style rows without signs |
| 9 | Clock While Charging on from the start? The screen then stays lit, low, as long as the cable is in | off |

## 12. Not done, not known

- Nothing ran on the player, no build was made, no source was changed. Times are calculated, or device numbers from earlier work.
- First version: I drew lock (two states), panel (open, half, working sign), five settings pages, wallpaper grid and preview, a teal Home, Cover Flow with and
  without songs, two clock faces, idle page, Now Playing (two states), output sheet, charging, empty battery and the code page, each with both fonts.
- This version: drawn again in both fonts and looked at: lock with "12:59", both analog faces, digital with the longest date, panel open, half way
  as a blind and with a sheet on it, Now Playing at full volume, Wall with one cover turning, lower half of Display, wallpaper preview, Home with Dots. No
  cut word, no overlap and no touch area under 44 px was found. "swipe to open" stands close under AM or PM.
- White words on the blue switch, the blue row and the navy button reach only 3.4 to 3.8 to 1, as they do today. The lightest numbers on the white
  clock face have 3.4, enough for letters that big.
- Not drawn: face chooser, charging clock, the code page with the new last row, lock page before its cover is ready, Mixes. The drawings use the icons
  from before round 13.
- Unknown until tried: pocket touches through cloth, how far a fast pull jumps before the first touch report (30 ms apart), lowest readable
  brightness, free memory with a large library, battery drain with the lit screen, dark greys on the real panel.
- The price of waking and unlocking (one full frame) is a guess from the full page prices; a slow frame there is not seen as a jump because nothing moves.
- Who loads covers while flinging shares the one core with the music. 5.6 avoids it, but only the timing loop will show it.

## 13. What the review changed

Numbers are those in `review.md`. **All ten musts, all seventeen shoulds and the three nice ones are worked in.**

| Review | Now in |
|---|---|
| 1 no way out of the clock | 2.1, 6.1, TLC line in 10 |
| 2 charging page against Power | 2.1, 2.7 |
| 3 page repaints under the shade | 1.3, first job of round 1 |
| 4 keys on a dimmed screen | 2.1, 2.6, 6.2, 9 |
| 5 timers written to flash | 2.6, 9 |
| 6 lock page with an old cover | 2.2, 2.3, 9 |
| 7 dialog or sheet on the panel | 1.3, 3.4 |
| 8 Cover Flow loading | 5.6 |
| 9 one pass mark | 1.1, 1.2, 5.7, 10 |
| 10 preview touch areas and swipes | 4.4, 6.1 |
| 11 panel as a blind, now the normal way | 3.3, 3.4 |
| 12 hold Previous | 3.5, 5.3, 9 |
| 13 limit code | 4.2, 4.5 |
| 14 volume line | 7.1 |
| 15 idle page and Screen Off | 4.2, 6.2, 8.1 |
| 16, 17 12-hour time, pull zone | 2.2, 2.6, 6.1; 3.3, 5.3, 7.1 |
| 18, 19 contrast | 6.3; 2.2 |
| 20 letter tile | 1.1, 7.3 |
| 21, 22, 23 lowest light, lock tile, opening pages | 3.2, 8.1 |
| 24 marks | 0, 4.4, 6.1 |
| 25 owners of the kept pages | 3.4, 4.6, 8.2 |
| 26 Wall in round 3 | 6.2, 8, 10 |
| 27 Screen Off choices | 4.2, 8.1 |
| 28, 29, 30 | 3.4; 2.2, 6.1; 11 |

**Where I did something a little different, and why**

| Review said | Here | Reason |
|---|---|---|
| 30 px of panel edge = 10,800 px, 0.5 ms | 23,400 px, 1.1 ms | two screen buffers, each owes two frames (drawn). Still far below the old way |
| Dots: ground times 0.87 | 0.84 | after rounding to the screen's colours 0.87 gave 4.4 to 1 on Home's icon names |
| drag leaves the clock | the same, plus the words "swipe to open" | a way out that nobody can see is still a trap |
| new song: gradient unless the art number fits | while the lock page is lit, the old song stays whole for up to 0.5 s, then everything changes at once | no flash of the record between two songs; words and cover always belong together |
| stripes: `keep_take()`, or one stored period | one stored period | 11,520 bytes end the quarrel without a rule to remember |
| Screen Off 30 s or 45 s | 30 s | 45 is not among the choices. Dark 15 s earlier than today |
| Clock While Charging, no default given | off | a light all night should be asked for; question 9 |
| Wall | also steps back to Cover with few albums or while Cover Flow is open below | keeps the memory peak at 3,708,232 bytes |
