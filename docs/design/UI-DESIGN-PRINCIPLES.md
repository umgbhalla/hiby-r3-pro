# UI design principles: 360x480 music player

Date 2027-01-01. Companion to `RENDERING-PRINCIPLES.md`. Style reference: iPod nano 7.

**read** means seen in a source. **proposed** means a design choice that nobody has tested on the player. Unless a line says otherwise, sizes, layouts and timings here are proposed. Tags such as [MSR] are listed in section 10.

## 0. Decisions

1. Design for a thumb at 7.4 px per millimetre. Nothing tappable is smaller than 52 px.
2. Black background, flat rows, text on a solid colour. No cards in long lists.
3. One font, Inter, in three sizes: 28, 23 and 18 px.
4. Home, category, list, Now Playing. Back is always the left edge or a visible arrow.
5. Now Playing shows art, title, artist, progress and three buttons. Everything else appears on a tap.
6. Motion is short, and tied to the finger or to a real change. Nothing moves by itself except a title that is too long.
7. Moving art and full-screen transitions are **allowed but must pass a frame-rate test**. The earlier ban rested on an 86 ms redraw that is now 8.8 ms.

## 1. Physical scale

The panel is 3.2 inches [REVIEW], so 187.5 pixels per inch, 7.38 px per mm, and about 48.8 x 65.0 mm. The size comes from a review, not from HiBy: **measure the glass once**. The nano 7 screen is much narrower, so copy its order of importance, not its pixel layout.

Judge sizes on the player at arm's length. A desktop emulator shows the screen far too large.

## 2. Grid

- Base unit 4 px. Side margins 16 px, so content is 328 px wide.
- Straight edges, dividers and covers sit on whole pixels. Dividers are 1 px.
- Corner radius: 12 px for art and panels, 6 px for thumbnails, half the height for pills.

| Zone | y | Height |
|---|---|---|
| Status bar | 0-32 | 32 |
| Header | 32-88 | 56 |
| List | 88-480 | 392: six rows of 64 and an 8 px peek that shows the list continues |

## 3. Touch targets

| Target | Hit box | Basis |
|---|---|---|
| Play/pause | 80 x 80 | 10.8 mm |
| Previous, next | 72 x 72 | Thumb study: 9.2 mm for single taps is 68 px, 9.6 mm for repeated taps is 71 px [MSR] |
| List row | 360 x 64 | 8.7 mm high: slightly under the study, but full width |
| Header arrow, toggles | 56 x 56 | Above the floor |
| Floor for everything | 52 x 52 | About 7 mm. Apple's 44 pt is about 51 px here [HIG] |

- The hit box may be larger than the drawing. That costs nothing.
- **Drag starts at 10 px** and a tap ends within 400 ms, as Halo has now. Rockbox waits for 19 px, but Android's value is 9.4 px here [AOSP]. Raise it only if taps turn into drags on this panel.
- Edge zones in Halo: 46 px at top and bottom, 36 px at the sides. Taps still work there.
- Only one finger works, because the driver drops frames with two or more. No pinch and no two-finger gestures.
- Show a press in the first frame after touch. With a 33 Hz panel, the delay already comes from the hardware.

## 4. Type

**Inter**, SIL Open Font License [INTER]. It has large lower-case letters (0.546 of the size), a cut for small sizes, and equal-width digits. This choice was made by eye on a Mac.

| Role | Size | Capital height | Weight | Line |
|---|---|---|---|---|
| Now Playing title | 28 px | 20 px, 2.8 mm | 600 | 34 |
| List title, screen title | 23 px | 17 px, 2.3 mm | 500, 600 | 28 |
| Artist, second line, times, status | 18 px | 13 px, 1.8 mm | 500 | 22 |

- **Three sizes, not four.** The research proposed 14 px and 13 px capitals as separate sizes. They look the same and would need two fonts in memory.
- 18 px is the floor. Playdate's 12 px minimum for dialogue text is 13 px at our density [PLAYDATE].
- No thin weights. Light text on dark needs the gamma change in the rendering document before anyone judges greys or weights.
- Digits in times have equal width (`tnum`), so nothing shifts each second.
- **Inter is wide**: about 28 characters fit on a full-width list line, and about 20 beside a thumbnail and the letter rail (estimated from its average width at 17 px). If too many titles are cut, try 21 px first, then Roboto, which is 7% narrower and also openly licensed.
- Lists cut long text with an ellipsis. Never shrink text to fit.
- **Other scripts**: Chinese and Korean from the fonts already on the player; Hindi from Noto Sans Devanagari with a shaper. Without a shaper Hindi is wrong, not just ugly. This is second-phase work, and its priority depends on the library.

## 5. Colour

All values are exact panel levels, so they need no dither. Contrast is computed after conversion to the panel's 16-bit colour.

| Use | Colour | On `#000000` | On `#181818` |
|---|---|---|---|
| Background | `#000000` | | |
| Raised surface: sheet, mini player | `#181818` | | |
| Pressed row | `#303030` | | |
| Main text | `#F0F0F0` | 19.1 | 16.2 |
| Second text | `#A0A0A0` | 8.3 | 7.0 |
| Accent: progress, active toggle | `#48A4F8` | 8.2 | 6.9 |
| Disabled, decoration | `#787878` | 4.9 | 4.1 |

- Readable text needs at least 4.5 [WCAG]. `#787878` replaces the earlier `#6C6C74`, which reached only 4.1 on black.
- Use one accent colour, and never colour alone: an active toggle also changes shape or fill.
- No gradients or art behind moving text. It costs drawing time and text contrast.
- Shadows do nothing on black. Separate layers with surface colour.
- Dark mode does not save power on an LCD. Brightness does [LOCO].

## 6. Motion

| Event | Motion | Time |
|---|---|---|
| Press | Row turns `#303030` at once, fades on release | 0 in, 150 ms out |
| Open / back | New screen shifts 30 px and fades; Halo's shared-axis move | 300 / 260 ms |
| Home page | Pages follow the finger in whole pixels, then settle | about 250 ms |
| Play/pause | Icon changes shape in place | 150 ms |
| Track change | Art cross-fades in place | 200 ms, if it holds 30 fps |
| Long title | Marquee, below | |

- **Frame rate**: 60 fps, or a steady 30 for a motion that cannot hold it. Never let it wander.
- **Transition choice**: use shared-axis by default. Halo's grow-from-item move redraws the whole screen every frame. It is not forbidden; time it on the device first.
- All motion depends on elapsed time, never on frame count.
- A touch interrupts any motion at once.
- **Marquee**: only the Now Playing title, and only when it does not fit. Wait 1.5 s, move 30 px/s in whole pixels, pause at each loop, stop when the screen dims.

## 7. Lists

```
Row, 64 px       x = 12: cover 48 x 48, radius 6     (or no cover, text at x = 16)
                 x = 72: title 23 px, line top at y + 7
                         second line 18 px, line top at y + 35
                 right edge of text: 344, or 316 when the letter rail shows
```

- **Rows on black, not cards.** At 4 px a frame, rows write about 39,000 pixels and cards about 109,000 (host). A 1 px divider at `#303030` is optional; spacing usually does the job.
- **Any length.** `HaloList` holds 24 items and silently drops the rest. It also shrinks and fades rows near the edges for a round watch. Use only its physics, as one tall item, and draw the rows from the scroll position. Tested on the host with 5,000 rows:

```cpp
float h = n * 64;                                    // one item as tall as the whole list
halo_list_init(l, &h, 1, 88, 480);
// each update:
halo_list_update(l, dt);
const int top = (int)lroundf(l.scroll);              // one rounding for the whole row
int first = (88 - top) / 64; if (first < 0) first = 0;
for (int i = first; i < n && top + i * 64 < 480; i++)
  place_row(row[i & 7], i, top + i * 64);            // 8 reusable rows; hide the ones not placed
```

- **Fling**: keep Halo's slowdown of 3.2 per second (2,000 px/s travels about 10 rows). Make the distance independent of frame rate with the lines below. iOS-style scrolling slows at about 2.0 [FLUTTER]; tune by feel.

```cpp
const float e = expf(-3.2f * dt);
l.scroll += l.fling_v * (1 - e) / 3.2f;  l.fling_v *= e;
```

- **Repeated flicks** in the same direction should add speed. Halo replaces it today.
- **Letter rail** for 50 items or more: the right 36 px strip, which is exactly Halo's right edge zone. It is for dragging, not tapping. While dragging, show the letter at 64 px in the centre. Names that start with other characters go under `#`.
- Physical previous/next keys: hold to speed up.
- Keep the scroll position when the user comes back.
- An empty list says why, and what to do next.

## 8. Navigation and Now Playing

**Home**: 2 x 3 round icons of 96 px with 18 px labels, in cells 164 px wide, pages sideways with dots. That the nano 7 used such a grid is from memory and unverified.

**Depth**: Home, category, list, Now Playing. Back is a swipe from the left edge (Halo's 60 px zone) **and** a 56 px arrow in the header. A gesture alone is not discoverable. While music plays, every list shows a way back to Now Playing: a small bar or a status-bar symbol.

**Now Playing**

| Element | Position | Notes |
|---|---|---|
| Status bar | y 0-32 | Battery, play state |
| Art | x 60-300, y 32-272 | 240 x 240, prepared once at this size |
| Title | y 278-312 | 28 px, centred, marquee if too long |
| Artist | y 312-334 | 18 px, second-text colour |
| Progress | bar y 350-358, hit band y 338-390 | 8 px bar, 16-344 wide |
| Times | y 364-386 | 18 px, equal-width digits; elapsed left, remaining right |
| Previous | centre 84, 436 | 72 px hit box |
| Play/pause | centre 180, 436 | 80 px hit box |
| Next | centre 276, 436 | 72 px hit box |

- **Tap the art** to show shuffle, repeat and queue in a 56 px strip over its lower edge. Hide it after 4 s. Nano 7 reveals repeat, shuffle, Genius and rating this way [NANO]; the queue button is our addition.
- **Scrubbing**: drag along the bar. Moving the finger down makes it finer, as on nano 7 [NANO]. Show the target time at 28 px while dragging, and seek on release.
- Hold previous or next to seek.
- Redraw the time once a second and the bar only when it grows by a pixel. An idle Now Playing screen then presents once or twice a second.
- No cover: show a plain tile with a note symbol, not a blank space.

## 9. States that must exist

- **Dim** after 15 s, **off** after 45 s, both adjustable. The first touch or key only wakes the screen. Offer "wake by power key only" for pockets.
- **Library scan**: draw the first screen before reading the card, then fill lists as results come in.
- **Errors** say what happened and what to do: "Can't play this file. Skipped." Never fail silently.
- Battery at 20% and 10%: change the symbol. No pop-up during music.
- Volume: a small bar at the top edge, hidden after 1.5 s. It never covers the transport buttons.

### Check on the device before building every screen

1. One still Now Playing screen, held at arm's length, indoors and in daylight. Are 18 px text and `#A0A0A0` readable?
2. Twenty taps on each transport button with one thumb. Count misses.
3. A 500-row list: slow drag, fling, letter rail. Log frame rate and drawing time.
4. Home page swipe and open/back at 60 fps. If either misses, run it at 30.
5. Twenty real titles from the owner's library. How many are cut, and which characters are missing?

## 10. Sources

| Tag | Source | Licence, use |
|---|---|---|
| MSR | [Target size study for one-handed thumb use](https://microsoft.com/en-us/research/publication/target-size-study-for-one-handed-thumb-use-on-small-touchscreen-devices) | Published paper |
| HIG | [Apple, Buttons](https://developer.apple.com/design/human-interface-guidelines/buttons) (conversion to px is inferred) | Reference |
| AOSP | [aosp-mirror/platform_frameworks_base core/java/android/view/ViewConfiguration.java:191](https://github.com/aosp-mirror/platform_frameworks_base/blob/1cdfff555f4a21f71ccc978290e2e212e2f8b168/core/java/android/view/ViewConfiguration.java#L191) | Apache-2.0 |
| PLAYDATE | [Designing for Playdate](https://help.play.date/developer/designing-for-playdate/) | Reference |
| WCAG | [WCAG 2.2, contrast minimum](https://www.w3.org/TR/WCAG22/#contrast-minimum) | W3C |
| INTER | [google/fonts ofl/inter](https://github.com/google/fonts/tree/main/ofl/inter); comparison in `research/fonts-sheet.png` | OFL-1.1 |
| NANO | [iPod nano 7 user guide, page 19](https://apple.manymanuals.com/activity-trackers/ipod-nano-7th-generation/users-guide-31325/19) | Reference only |
| FLUTTER | [flutter/flutter scroll_simulation.dart:50-53](https://github.com/flutter/flutter/blob/76aae2c85f0db7946145c2f87d53d25303c6ba48/packages/flutter/lib/src/widgets/scroll_simulation.dart#L50-L53); [momentum on repeat flicks, scroll_physics.dart:921-924](https://github.com/flutter/flutter/blob/76aae2c85f0db7946145c2f87d53d25303c6ba48/packages/flutter/lib/src/widgets/scroll_physics.dart#L921-L924) | BSD-3 |
| LOCO | [SICSA LOCO 2024, paper 12](https://www.sicsa.ac.uk/wp-content/uploads/2024/11/LOCO2024_paper_12.pdf): a 10-person pilot on a laptop | Published paper |
| ROCKBOX | [Rockbox/rockbox firmware/drivers/touchscreen.c:193-214](https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/firmware/drivers/touchscreen.c#L193-L214), drag distance; [apps/settings_list.c:1575](https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/settings_list.c#L1575), 1 s marquee delay | GPL-2.0+, **ideas only** |
| REVIEW | [biareview.com, HiBy R3 Pro](https://biareview.com/hiby-r3-pro-mqa) | Screen size only |

Local: `halo_ui.cpp:241-251` (gestures), `halo_nav.cpp:73-86, 804-839` (transitions), `halo_list.cpp:57-119, 148-183` (lists), `Halo.h:499` (24-item limit), `docs/re/k13-touch.md` (touch driver).
