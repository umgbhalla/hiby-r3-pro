# Cover Flow and the album carousels of the iPod era

What they looked like in pixels, how they moved, and whether our player can do
it. New material only; lists, glass and Now Playing are in `../ui2/`.

| Mark | Meaning |
|---|---|
| **[P]** | seen or measured by me in a picture or video frame |
| **[R]** | read in a manual or article, link given |
| **[S]** | observed in source code |
| **[T]** | result of a small test program on a Mac, not on the player |
| **[I]** | inferred or calculated |
| (proposed) | our design, not built |

No Apple picture, font or artwork is in this repo.

## 1. Short answers

- **Can we do it? Yes, by calculation at 60 fps** [I]: about 8.3 ms of work per
  frame out of 16.7, plus 1.6 ms for audio. Nothing was run on the player yet.
- **The nano 7 has no Cover Flow:** the words are not in its guide [R]. It is
  real iPod, but from the classic 6G, nano 3G to 5G and iPod touch.
- **The covers at the sides are not tilted 45 or 70 degrees.** On the iPods they
  stand at right angles to the screen, like books in a corridor, and only look
  tilted because of perspective [P].
- **Open it** from a "Cover Flow" row at the top of the Music menu, which is
  where the iPods had it [P], and from a button on Albums (proposed).
- **Two looks:** upright (360 wide), and sideways (480 wide) like a nano 5G
  held on its side. We have no motion sensor, so a button must switch it
  (proposed).

## 2. Measured at rest

Native pixels. "Edge" is the outer edge of a side cover, counted from the middle
of the screen.

| | classic 6G, nano 3G | nano 5G | iPod touch, iOS 6 |
|---|---|---|---|
| Source | video, about 1.5 px off [P] | [guide p. 37][n5], 0.5 px off [P] | [guide p. 43][t6], 1 px off [P] |
| Screen | 320 x 240 | 376 x 240 | 568 x 320 |
| Ground | white | white | black |
| Top bar | 20, title at left | 20, clock in the middle | 20, status bar |
| Middle cover | 128 x 128, y 40 | 128 x 128, y 47 | 224 x 224, y 38 |
| First side cover, edge | 103 | 102 | 171 |
| Next ones, each further by | 28 | 28 | 36 |
| Covers seen per side | 3 | 4 | 4 |
| Height, outer edge | 129 (same as middle) | 128 | 195 (0.87 of middle) |
| Height, inner edge / outer | 0.57 | 0.57 | not measured |
| Angle to the screen | 88, so 90 within error | 90 | about 90 [I] |
| Text | 2 bold lines, base y 204, 222 | bold, then regular, near y 200 | 3 bold lines, y 277, 294, 309 |
| Text lies on the reflection | yes | yes | yes |
| Buttons | none | none | pause left, (i) right, 26 px |

Scaled to **360 wide**:

| | classic, nano 3G | nano 5G | iPod touch |
|---|---|---|---|
| Middle cover | 144 | 123 | 142 |
| First edge, then step | 116, 32 | 98, 27 | 108, 23 |
| Middle cover / screen width | 40 % | 34 % | 39 % |

```text
Nano 5G, native pixels: every top and bottom line points at one spot [P]

 x   30   58   87        125 ------------- 253        291  319  347
     |\   |\   |\         |                 |         /|   /|   /|
     | \  | \  | \        |                 |        / |  / |  / |
     |  \ |  \ |  \       |      eye        |       /  | /  | /  |
     |  / |  / |  /       |   189, 119      |       \  | \  | \  |
     | /  | /  | /        |                 |        \ |  \ |  \ |
     |/   |/   |/         |                 |         \|   \|   \|
      28   28             ------- 128 -------              28   28
```

**Reflection.** nano 5G [P]: 44 % strong just under the cover, falling evenly to
0 after 50 px, 40 % of the cover's height, fading into white. iPod touch [P]:
about 38 % all the way to the screen edge (58 px seen), hardly fading.

**iPhone design patent** [US D613,300][pat], figure 5 [P], 480 x 320: side cover
208 high outside, 135 inside, 76 wide, edge at 180, step 33.

## 3. How it moved

| What | Measured | Source |
|---|---|---|
| Opening, nano 5G | cross-fade from the menu, 0.2 s. Text comes last | video [V1] [P] |
| Opening, iPod touch | cross-fade, 0.3 to 0.4 s | video [V2] [P] |
| Wheel turning, nano 3G | one album every 0.17 to 0.2 s | video [V3] [P] |
| Last step to full rest | 0.57 s, soft end | V3 [P] |
| Finger swipe, iPod touch | less than one cover width = one album | V2 [P] |
| Same, after letting go | most of the way in 0.1 s, rest by 0.25 to 0.3 s | V2 [P] |
| Title | changes when the new cover is half-way; 2 or 3 frame fade | V2, V3 [P] |
| Turning to the songs | 0.3 s, soft end | V3 [P] |
| Cover Flow to Now Playing, nano 5G | cover turns and grows into place while white becomes black; 0.4 s pause; then title comes from the top and time bar from the bottom | V1 [P] |

Video is 30 pictures a second, so times are good to about 0.03 s. The exact
curve is not known; "fast start, soft end" is certain.

**The turn to the song list** (nano 3G [P], same order in the patent [P]):

```text
 0 ms          about 33 ms      about 150 ms      about 300 ms

 +----+         |\                 |               +-----------+
 |    |         | \                |               | Album     |
 |art |   ->    |art|       ->     |        ->     | 1 Song    |
 |    |         | /                |               | 2 Song    |
 +----+         |/                                 +-----------+
 text gone     48 deg, 1.14x     on edge           list, twice as wide
```

The picture turns about its upright middle line and comes nearer while turning;
the list is on its back. Side covers stand still and stay visible.

List panel, native 320 x 240 [P]: 256 wide, x 32, y 27 to the bottom edge. Head
43 high, blue-grey, album over artist. Rows 24 high, song left, time right, blue
row for the selected song. At 360 wide: 288 wide, head 48, rows 27 (too small
for a finger; see section 7).

**Fast scrolling.** nano 4G [P, video V4]: the two text lines give way to one
**letter in a small box**, and covers not loaded yet show a dark tile with a
music note. nano 5G [R, [guide p. 38][n5]]: the letter is that of the artist;
lift the thumb for a moment to go back to normal steps.

**Other rules from the guides** [R]

- Albums are sorted **by artist**, then shown with album title and artist
  ([classic guide p. 26][c160]).
- Classic: wheel **or Previous/Next keys** move; the middle button opens.
- iPod touch: tap the cover or (i) for songs; tap the title or (i) to go back.
- nano 5G: Settings > General > Rotate has "Cover Flow" or "Off". People asked
  for an off switch because it opened by accident [R, forum].
- Critics called it slow and a gimmick for big libraries [R, Macworld]. So it
  must be a second way in, never the only one.

## 4. Its neighbours

| Thing | What I saw |
|---|---|
| Front Row (Leopard) [P, video V5] | black; one cover at left, slightly turned (inner edge 75 % of outer), short reflection, list at right. In Now Playing, cover and text swap sides every 30 s [R, [review][fr]] |
| iTunes Artwork screen saver [P, videos V6, V7] | wall of 8 x 5 flat covers, no gaps. One tile at a time turns about its upright line in less than 0.4 s. About one every 2 to 3 s |
| Classic and nano 3G main menu [P] | right half of the screen: one cover, enlarged, drifting slowly |
| iOS 7 Album Wall [R, [article][wall]] | flat tiles in rows, pinch for size. Disliked: no letters, opened by accident |
| The first one, 2004-05 [P, R, [history][hist]] | larger and wider sides on black. Apple bought it; in iTunes 7 from September 2006 |
| Apple TV wall | no picture found that I could measure |

The wall tells us something new for `r-canvas.md` section 5.3, which had no
picture: flat tiles, no gap, one short turn every 2 to 3 s.

## 5. Open-source versions

"Use" means code may be adapted if the notice is kept. "Ideas" means numbers and
ideas only.

| Project | Licence | For us | Worth knowing [S] |
|---|---|---|---|
| [ariya/pictureflow][pf] | MIT in the file head, no licence file | **Use** | no GPU, no floats, covers stored on their side, near covers first so nothing is drawn twice |
| Rockbox pictureflow | GPL-2+ | Ideas | 70 degrees, reflection 1/3, 64 covers kept, sine speed; runs on iPod chips |
| BasilSkyWalk/echopod | GPL-3.0 | Ideas | small player, 320 x 170: 7 covers, 70 ms soft stop, small covers first, sharp one when it rests |
| ssarkisy/RockWheel | GPL-2.0 | Ideas | Rockbox with a touch wheel |
| nicklockwood/iCarousel | zlib text | Use | many shapes: flow, wheel, cylinder, time machine |
| thefaj/OpenFlow | MIT in the file head, no licence file | Use | 45 degrees, step 40, middle gap 70 |
| mattball/MBCoverFlowView | MIT | Use | 45 degrees |
| devinross/tapkulibrary | MIT | Use | cover 224, 0.22 s per step |
| ashishgogula/coverflow | MIT | Use | 50 degrees, spring; fling aims at a cover first |
| jgreene/Canvasflow | MIT | Use | slanted, not true perspective |
| davidschreiber/FancyCoverFlow | Apache-2.0 | Use | reflection made once per cover |
| ChenLittlePing/RecyclerCoverFlow | Apache-2.0 | Use | flat covers that overlap |

The clones use 45 to 70 degrees; that is why they do not look like an iPod [I].
The iPhone design patent was filed in 2007 and granted in 2010 for 14 years, so
it should have ended in 2024 [I, not legal advice].

## 6. Drawing it without a graphics chip

**Why columns.** A cover turned about its upright line keeps every picture
column upright on screen. So each screen column is one picture
column, stretched.

```text
 picture, stored on its side          screen
 column 0  [200 art + 72 mirror]
 column 1  [200 art + 72 mirror] ---> column x: start y, step per row
 column 2  [200 art + 72 mirror]      next pixel = next place in memory
```

For one cover between screen columns `lo` and `hi`, with heights `h_lo`, `h_hi`:

```text
 t    = (x - lo) / (hi - lo)
 h    = h_lo + (h_hi - h_lo) * t            height of this column
 u    = t * h_hi / h                        which picture column, 0 to 1
 step = 200 / h                             picture rows per screen row
```

- One division per column for `u` and one for `step`, at most 480 columns. All
  whole-number maths (places 24.8, steps 16.16).
- This is exact perspective, for any angle. The moving cover only needs its four
  corner numbers blended between "middle" and "side".
- Draw the middle cover first, then outwards, and skip columns already taken.
  No pixel is drawn twice.
- Reflection: 72 extra mirrored, darkened rows stored under each cover. It then
  costs the same as art: no blending while moving.
- Keep a second copy squeezed to **64 columns** for covers narrower than 96.
  Less memory is read and fine patterns do not shimmer.
- Mix only the top edge pixel with the ground, or the slanted tops look like
  stairs. The lower art edge runs into the reflection, so it is fine.
- Draw inside the normal 16-row strips. A strip is 11,520 bytes and fits the
  16 KB fast memory of the chip.

To find the real angle from a picture (edges `xo, xi` from the eye, heights
`Ho, Hi`): `cos(angle) = xo/Ho - xi/Hi`. Zero means a right angle.

### Test program [T]

I wrote my own small version (about 60 lines of C, own made-up covers, in a
scratch folder, not in the repo) and looked at the pictures: middle, half-way
and sideways are right. 2,404 frames over four layouts ran clean under the
address and undefined-behaviour checkers. Compiled for our chip, the inner loop
is **35 instructions for 4 pixels** in strips and **32** when drawn sideways. It
was not run on the chip.

## 7. Cost on our player

Prices per pixel are from `../ui2/DRAW-BUDGET.md`; the pixel counts are [T]; the
milliseconds are [I], trust them to about 30 %.

| Part, per frame | Upright, cover 200 | Sideways, cover 200 |
|---|---|---|
| Pixels drawn, most | 89,090 | 118,184 |
| Pixels changed, most (fast fling) | 88,442 | 119,265 |
| Pixels changed, slow drag, average | 45,226 | 68,565 |
| Column sums and strip starts | 0.7 ms | 0.1 ms |
| Clear the ground | 0.2 | 0.2 |
| Copy pixels | 1.4 | 1.7 |
| Read the art from memory | 0.9 | 0.9 |
| Compare with the last frame | 1.2 | 2.1 |
| Send to the screen | 4.1 | 5.5 |
| **Sum** | **8.3** | **10.5** |
| With 30 % error and audio (1.6) | 12.4 | 15.2 |
| Limit at 60 fps | 16.7 | 16.7 |

- **Upright: 60 fps looks real.** Sideways: 60 fps is likely but tight.
- At rest it costs nothing: 0 pixels change.
- If frames come late, in this order: stop changing text while flinging, drop
  the reflection while flinging, then run at 30 fps. Do not shrink covers.
- The turning song list is heavier (up to 127,000 px, about 13 ms with audio)
  but lasts 0.3 s (proposed size 320 x 396).

### Memory, RGB565

| Kept per album | Bytes | 7 | 11 | 15 |
|---|---|---|---|---|
| 120 x 120, no mirror | 28,800 | 202 K | 317 K | 432 K |
| 240 x 240, no mirror | 115,200 | 806 K | 1,267 K | 1,728 K |
| A: 200 wide, with mirror | 108,800 | 762 K | 1,197 K | 1,632 K |
| B: 64 wide, with mirror | 34,816 | 244 K | 383 K | 522 K |

**Proposed: B for 15 albums and A for the 5 nearest = 1,066,240 bytes.** Add
253,440 for the song panel, only while it is open. That is close to half of what
the ready-made pages already use (2,281,728), so free it on leaving.

### Loading is the real problem, not drawing

Opening one cover from a file takes 168 to 390 ms for a 1000 px JPEG, and up to
1.4 s for a big one (measured earlier, `UI2-SPEC.md`). A fling passes 5 or more
albums a second. So (proposed):

1. While moving, stretch the **64 px covers we already store** for lists. Blurry
   but at once, with the right colours. No new files.
2. When a cover rests, load 240 (a size `pl_art` has), shrink once to 200 and
   64, and swap it in. First the middle one, then its neighbours.
3. No 64 px cover either: dark tile with a music note, as on the nano 4G.

Storing a 120 px copy of every album would need 11.5 MB for 400 albums, over
the 8 MB we allow. Not proposed.

## 8. Our version (proposed)

```text
 360 x 480, upright, black ground

 y   0  bar 32: back sign, "Cover Flow", battery
 y  92  middle cover 200 x 200, x 80 to 280
        side covers: edge at 142, 161, 180 from the middle
                     176 high outside, 114 inside, 66 wide
 y 292  mirror, 72 high, from 42 % to 0
 y 410  Album title     bold 20, in the middle
 y 436  Artist          16, grey
 y 448  letter line: slide a finger along it, A to Z
```

- **200, not 144:** the true classic size scaled up is 144, which looks lost on
  a tall screen. 200 leaves 80 px each side, enough for three covers [T, looked at
  180, 200 and 224]. At a nearly right angle (82 degrees) it still reads as
  iPod.
- **Black** as on the iPod touch. White as on the nano costs the same, but the
  mirror rows must be made again for it.

| Touch or key | Does |
|---|---|
| Drag sideways | covers follow the finger, 110 px = one album |
| Flick | aims at a cover first, 1 to 10 away, then glides and stops on it |
| Tap a side cover | that one comes to the middle |
| Tap the middle cover | turns over to the songs |
| Tap a song | plays the album from there |
| Tap outside the panel, or its head | turns back |
| Slide on the letter line | jumps by artist letter; a big letter replaces the title |
| Previous / Next keys | move one cover (as on the classic); hold Previous = back |
| Play/pause, volume | as everywhere |

- Movement: each frame, go a fixed share of the remaining way, time constant
  70 ms; done after about 0.3 s, like the iPod touch.
- Song panel: 320 wide, y 84 to the bottom, head 52, rows **56** high for
  fingers (the iPod's would be 27), same rows as the album page.
- **Clash to solve:** "swipe right = back" works everywhere. Here the covers
  must own sideways drags between y 32 and y 448. Back stays on the back sign, a
  swipe in the top bar, and holding Previous.
- Previous/Next normally change the song. With the screen off they must still do
  that. The owner should decide for the lit Cover Flow page.

**Where it opens from** (proposed)

| Place | Why |
|---|---|
| First row of the Music menu | exactly as on the classic, nano 3G, 4G, 5G [P] |
| Cover button at the right of the Albums bar | list and covers are two views of the same thing; keep the same album in the middle |
| Home icon | only if the owner wants it; both Home pages are full |
| Settings switch "Cover Flow: On / Off" | the nano 5G had one [R] |

Start at the album that is playing, otherwise at the last one seen.

**Sideways page** (proposed, second step). Everything drawn on its side, 480 x
360, cover 200, edge 160, step 43: two whole neighbours and a cut one each side,
close to a nano 5G [T]. A small turn button in the bar opens it. All text must be
drawn on its side too, which the renderer may not do yet (not checked).

## 9. Order of work (proposed)

1. Time the column loop on the player with made-up covers. Go on only if a
   frame stays under 13 ms with 24/96 audio playing.
2. Upright page with drag, flick and title, 64 px covers only.
3. Sharp covers at rest, mirror, letter line.
4. Turn to the song list.
5. Cover grows into Now Playing. Sideways page.

## 10. Not known, not done

- **Nothing was run on the player.** All times in section 7 are calculated.
- The exact speed curves; only total times were measured.
- nano 4G: looked at in one video, not measured; its guide was not found.
- Apple TV wall: no usable picture. Desktop iTunes 7: not measured.
- Steps in dark mirrors may show on a 16-bit screen; the test used a 4 x 4 dot
  pattern but was only seen on a Mac.
- Free memory with 1 MB more in use was not checked.
- Repos in section 5 were read in part, not built.

## Sources

- Guides: [nano 7](https://cdsassets.apple.com/live/6GJYWVAV/user/ma1624_ipod_nano_2015_user_guide.pdf),
  [nano 5G][n5], [iPod touch iOS 6][t6], [classic 160 GB][c160],
  [nano 3G features, copy](http://lynchjim.com/Pdf/iPod_nano_3rd_gen_Features_Guide.pdf)
- V1 nano 5G [XQpoH5TiD9s](https://www.youtube.com/watch?v=XQpoH5TiD9s),
  V2 iPod touch [6vP6OgHr-54](https://www.youtube.com/watch?v=6vP6OgHr-54),
  V3 nano 3G [bk44O8kNc3w](https://www.youtube.com/watch?v=bk44O8kNc3w),
  classic [l0oBvdrbqaE](https://www.youtube.com/watch?v=l0oBvdrbqaE),
  V4 nano 4G [NrEUFbM6_8Q](https://www.youtube.com/watch?v=NrEUFbM6_8Q),
  V5 Front Row [DKKKLv8Vr20](https://www.youtube.com/watch?v=DKKKLv8Vr20),
  V6 [pu6hW0v699A](https://www.youtube.com/watch?v=pu6hW0v699A) and
  V7 [gRz6LRVeIDU](https://www.youtube.com/watch?v=gRz6LRVeIDU) screen saver
- How PictureFlow works: [its author](https://ariya.io/2007/10/pictureflow-a-clone-of-coverflow-as-a-qt-widget/)

[n5]: https://cdsassets.apple.com/live/6GJYWVAV/user/ma1194_ipod_nano_5th_gen_userguide.pdf
[t6]: https://cdsassets.apple.com/live/6GJYWVAV/user/ma1657_ipod_touch_ios6_user_guide.pdf
[c160]: https://cdsassets.apple.com/live/6GJYWVAV/user/ma1195_ipod_classic_160gb_user_guide.pdf
[pat]: https://patentimages.storage.googleapis.com/pdfs/USD613300.pdf
[fr]: https://mac.elated.com/2008/05/11/leopard-review-part-8-front-row/
[wall]: https://osxdaily.com/2013/11/20/album-cover-art-view-music-player-ios/
[hist]: https://interfacelineage.com/cover-flow
[pf]: https://github.com/ariya/pictureflow
