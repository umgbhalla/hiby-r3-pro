# UI2-SPEC: every screen in pixels (version 2)

What to draw, where, and how it moves, for 360 x 480, in the spirit of the iPod nano 7 with
our own artwork. One page in plain words: `README.md`.

Everything here is **proposed**. It was checked in simulated pictures on a Mac (RGB565, the
player's 4x4 pattern, 32 steps of transparency). Nothing in this file has run on the player.
Times in ms come from the model in `DRAW-BUDGET.md`, good to about 20 %.

| Question | File |
|---|---|
| How the real one looks and moves | `NANO7-SPEC.md`, `NANO7-SCREENS.md` |
| What drawing costs, and why | `DRAW-BUDGET.md` |
| The pictures, and their tools | `app/halo/port/assets/ui2/`: make_art.py, parts.py, glyphs.py |
| The screens, and the tables in section 11 | same folder: mock_screens.py, mock_base.py, mock.py |
| The costs in section 9 | same folder: cost.py |

Where these files disagree about our own sizes, **this file wins**. To change a number, edit
mock_screens.py and run again. Never edit the tables by hand.

```sh
cd app/halo/port/assets/ui2
uv run --script cut_fonts.py InterVariable.ttf FONTS
uv run --script make_art.py ART
uv run --script mock.py OUT --art ART --bold FONTS/Inter-Bold.ttf \
    --regular FONTS/Inter-Regular.ttf --spec ../../../../../docs/design/ui2/UI2-SPEC.md
uv run --script cost.py ART FONTS/Inter-Bold.ttf FONTS/Inter-Regular.ttf
```

mock.py stops with an error when a text leaves the screen, two touch areas overlap, or a touch
area is under 44 px. Letters, keys, equalizer bands and the bar are the named exceptions.

## 1. How to read it

- x, y is the **top left** of a picture, the margin for its shadow included. A Home disc is
  108 px inside a 140 px picture: disc = picture + 16, + 8.
- For text, x is the left end, middle or right end, as written, and y is the **base line**.
  In Halo: top of line = y - font.ascent.
- "max" is the widest a text may get. A longer one **fades out over its last 18 px**.
- Whole pixels only. Draw in table order, first line at the back.
- "each row, +64 px" means: repeat for every row. *Slanted* lines stand for a group.

```text
list page                grouped page             Now Playing

y 0    silver bar        0    silver bar          0    dark bar
  32   row 1             32   stripes             32   title panel
  96   row 2             40   card, rows of 64    76   whole cover, 312 x 312
  ..                     168  gap 11              388  previous pause next
  416  row 7             179  next card           436  volume
  480  end: 32 + 7 x 64  card x 8 to 351          480  end
```

## 2. Text

Font: **Inter** (OFL 1.1), Bold 700 and Regular 400, cut from the variable font at optical
size 20. cut_fonts.py makes both files. The build team put its own cut at the same size into
`assets/fonts/Inter-Opsz20-*.ttf` on 2027-01-02; mock.py takes those when no font is named.

| Style | Font | Colour | 1 px shadow | For |
|---|---|---|---|---|
| bar, bar_dark | Bold 17 | 000000, FFFFFF | none, black 80 % below | title or time in the bar |
| label | Bold 17 | FFFFFF | black 100 % below | Home |
| row | Bold 20 | 000000 | none | row title |
| row_sel | Bold 20 | FFFFFF | black 45 % **above** | pressed row |
| row_blue | Bold 20 | 2466BE | none | chosen, connected |
| row_dark | Bold 20 | FFFFFF | black 70 % below | charcoal rows |
| row_off | Bold 20 | 80858C | none | not available |
| sub, dur | Regular 17 | 62666C | none | second line, song length |
| sub_sel | Regular 17 | FFFFFF | black 35 % above | second line, pressed |
| sub_dark, dur_dark | Regular 17 | B4B9C0 | black 70 % below | on charcoal |
| head | Bold 14 | 3E495B | white 75 % below | words on stripes |
| note | Regular 15 | 3E495B | white 75 % below | foot text on stripes |
| button | Bold 17 | FFFFFF | black 70 % **above** | dark and coloured buttons, toast |
| button_dark | Bold 17 | 23272C | white 70 % below | light buttons |
| key | Bold 20 | 20242A | white 80 % below | keyboard |
| switch_on, switch_off | Bold 14 | FFFFFF, 595E65 | black 45 % above, none | ON, OFF |
| dialog, dialog_s | Bold 17, Regular 15 | FFFFFF | black 70 % **above** | dialog |
| np_title, np_sub | Bold 20, Regular 17 | FFFFFF, E2E5EA | black 80 % below | Now Playing, queue head |
| np_time, scale | Bold 14 | FFFFFF, B4B9C0 | black 80 % below | times; equalizer scale |
| lyric, lyric_on | Bold 20 | 9EA3AA, FFFFFF | black 80, 90 % below | lyrics |
| empty, empty_s | Bold 20, Regular 15 | 56647A, 56637A | none | empty pages |
| tile | Bold 64 | FFFFFF | black 80 % below | letter tile |
| huge | Bold 40 | FFFFFF | black 90 % below | charge level |
| clock | Regular 76 | FFFFFF | black 70 % below | only with the optional lock page |

**Bake:** Bold 14, 17, 20 and Regular 15, 17 with all letters; Bold 40 with digits, % and
space; Bold 64 with A to Z and #. Regular 76 only if the lock page is built. No Bold 12 any more.

**Base lines in a row of 64:** one line + 39. Two lines **+ 27 and + 50**, in cards and lists alike.

### Placing letters

Our first mockups had holes inside words ("Sm all"), because every letter was rounded on its
own. The rule that fixes it, in this order:

1. Keep the true width of each letter in 1/64 px, not rounded.
2. Add the pair correction from the font's own kerning table (GPOS).
3. Subtract the small shift that the baked letter picture itself has (its middle of mass against
   the true one; stored per letter when baking).
4. Round **only the final x** of each letter. A space is 0.278 x size, never below 4 px.
5. Equal-width digits only where a number runs or stands in a column: np_time, dur, dur_dark.

Measured in the mockup of `songs`: the gaps in "Small" are 2, 2, 2, 3 px. Halo now stores whole
pixels, so this needs three more fields per font: width in 1/64 px, shift per letter, pair table
(a pair table of the 1,500 most used pairs is about 6 KB, inferred).

### Other scripts

Titles in Cyrillic, Greek, Chinese, Japanese and Korean must never turn into nothing.

1. Look a letter up in Inter, then in the next font, then in the next. Widths, cutting and
   drawing use the same lookup. Last stop: an empty box, 0.6 x size wide, 1 px line.
2. Add the 32 missing Cyrillic letters to the Inter fonts: about 24 KB (measured for the old
   sizes in `docs/halo-port/FONT-FALLBACK.md`).
3. Chinese, Japanese, Korean: Noto Sans CJK (OFL). Two ways:

| Way | Size | Notes |
|---|---|---|
| Baked subset at 15, 17, 20 px | 3,500 Chinese 2.08 MiB, 2,136 kanji + kana 1.36, 2,350 Korean 1.26; all 4.7 MiB raw, about 2.4 to 3.1 on flash | simple, rare letters missing |
| The same at 15 and 20 px only | 3.2 MiB raw | second lines then use 15 |
| Drawn on the player from a font file | font on card or flash, letter cache 1 MB or less | all letters; stb_truetype is MIT or public domain. FreeType's own licence is not on our list, so the owner must decide |

The sizes were counted by the build review, not by us. Recommended: start with 1 and 2, then
draw on the player with stb_truetype. Claude works on this part in the port (message #711).

### Long titles

- Lists: fade over 18 px. Row menu, "Song Info" shows everything in full, on several lines.
- Album lists: when every song title starts with the same words ("Goldberg Variations: "), drop
  the shared part, but only up to a colon or dash, and only if 3 letters or more remain.
- Now Playing: wait 2 s, slide **once** to the left at 40 px/s, wait 2 s, jump back. Strip
  336 x 32, under 2 ms per frame (model). Not while the finger is down.

## 3. Parts that repeat

**Silver bar** (browsing, settings): `bar_light` 360 x 32, then the back sign, title, status signs.
**Dark bar** (Now Playing, queue, lyrics, equalizer, and Home without the bar picture): the same
places with `_dark` pictures; the time, style bar_dark, stands centred at 180, 22.

| In the bar | x, y | When |
|---|---|---|
| bar_back_* | 8, 8 | every page but Home, charging, lock |
| title | 28, 22 (12 without back sign) | silver bar, equalizer |
| battery_* | 324, 8 | always |
| signs, 16 x 16 | 304, then 286, 268, all y 8 | from the right: bolt while charging, play while music plays, Bluetooth while on. A missing one leaves no gap |
| bar_shadow | 0, 32, 360 x 6 | light pages, drawn over the list |

Battery picture: unknown `_0`, an empty grey outline, and no number anywhere; 1 to 14 % `_10` (red); 15 to 29 `_20`; 30 to 49 `_40`; 50 to
69 `_60`; 70 to 89 `_80`; 90 and up `_100`. Change only after the level stayed 2 % past the border.
At 10 %: dialog `battery_low`, once per discharge. On `SVC_EV_POWER_OFF`: page `battery_empty`.
The number in percent stands in Settings, General, About.

**White row:** `row_white`, its grey line is the last pixel row. With a letter strip the line ends
at x 331. Arrow at 334, row y + 22. Cover 64 x 64 at x 0, with a 1 px dark line at its right edge;
put that line into the stored cover, not on top of it. The song that plays: `mark_playing` at
x 304 with strip, 328 without, or left of the length.

**Pressed row:** `row_selected`, white text, `_sel` pictures. In a card: `card_selected` where the
corners are round. **Pressed icon on Home:** same picture times 0.76: tint black, amount 61 of 256.

**Card:** `card_white` at 4, y - 4, 352 wide, rows x 64 + 8 high; the visible box is x 8 to 351.
Line between rows D6D8DB, 1 px, x 9 to 350. Gap between cards: 11 px of stripes.

**Buttons:** 48 high, of which the last 2 are the light lip (small 40 + 2, tool 40). Pressed:
the `_down` picture.

**Sliders:** groove, filling, knob. The knob's middle is the value. **A touch takes hold of the
knob from anywhere in the area and moves it; it never jumps to the finger.** On the volume a
jump could hurt ears. `volume_max` caps the value.

**9-slices:** repeat the middle in steps of **4 px**, or the colour pattern turns into stripes.

**Solid glass** (volume panel, toast, letter tile): fully solid inside, so text behind never shows
through. Only the soft shadow is see-through.

## 4. Touch and going back

```text
finger down -> first 12 px decide the direction, once, for this touch

  more up/down than sideways   -> the list scrolls
  to the right                 -> back: the page follows the finger
  to the left                  -> Home: next page.  Elsewhere: nothing
  less than 12 px, lifted      -> tap
  less than 12 px, 0.5 s       -> hold: row menu (song, album, folder rows)
```

- **Back works anywhere on the page**, as on the nano, except when the finger starts on a slider,
  the scrubber, an equalizer band, the letter strip, a grip or the keyboard.
- Lift past 1/3 of the width or faster than 300 px/s: back. Otherwise the page returns.
- **The bar belongs to the finger's start.** It listens for 44 px, over the top 12 px of row 1. A
  touch that starts there and moves up or down still scrolls the list.
- Second way, while the owner has not tried the gesture: a small back sign in every bar, x 0 to 79.
  One constant removes it, and titles move from x 28 to 12.
- Third way, by key: hold **Previous** 0.8 s on any page but Now Playing (there it rewinds).
- Hold the bar title 0.5 s: Home.
- A lit row appears after 50 ms, so that scrolling does not flash.

**Letter strip** (artists, albums, album artists, songs; only with 30 rows or more): the finger's
height is a **place in the whole list**, not one of 27 letters: row = (y - 32) / 448 x rows. The tile
shows the first letter of that row (`pl_list_letter` is not needed for this). So a list full of
"#" or of one letter still moves. The list itself jumps when the finger lifts. While a list moves,
a thin bar 4 px wide, at least 60 high, 8A9098 at 60 %, shows the place at x 353. It goes after 0.6 s.

## 5. Pictures made on the player

Once per song, from the cover decoded to **312 x 312** (`pl_art` must learn 312; today it takes
64, 120, 240, 360). The recipe is song_art() in mock_base.py.

| Picture | Size | Bytes | How |
|---|---|---|---|
| np_back | 360 x 448, at y 32 | 322,560 | blurred cover, title panel y 32 to 75, cover with shadow, control panel from y 388 |
| np_overlay | 360 x 124, at y 76 | 89,280 | the same blur x 0.50, glass 10 % at the top, light line at the foot |
| np_dark | 360 x 312, at y 76 | 224,640 | the blur x 0.62. Only when lyrics are opened |

- Blur: mirror the cover over its edge, shrink to 45 x 60, blur, enlarge (proposed; the mockup
  blurs with sigma 15). Then curve ^1.45, which keeps dark yellow golden instead of olive, then scale so that
  the brightest 8 % land at 0.26 or less. All white words then read at 4.5 : 1 or better, also on the
  black and white test cover (computed in the mockup).
- **The cover ends at hard edges.** Title and control panel start with a 1 px light line, as the bar does.
- This is about 24 ms of work, lyrics about 19 ms more (estimated by the build review). So: a
  **worker thread** at low priority, a **second set** of buffers, then swap in one frame, about 12 ms.

**When a cover arrives.** Decoding was timed by the build review: a 1000 px JPEG takes 168 ms for
64 px and 390 ms at full size, 1500 px 368 and 768 ms, 3000 px 1.4 s, a PNG of 1000 px 1.0 s.

```text
lists         default record at once -> one plain swap when the cover is ready
              (no fade: eight fades at once cost too much)
Now Playing   new title, time and keys at once; old cover stays up to 0.4 s;
              then the default record set; then one swap to the real cover
```

- **Store the finished 64 px covers**, 8,192 bytes each, on `/data`: 400 albums are 3.3 MB. Check
  the free space first, stop at 8 MB, fill it during the scan. Without the store a page of seven
  new covers takes 1.2 s or more to fill.
- Decode the next song's cover 20 s before the song ends.

**No cover:** the default record in the sizes we ship (64, 120, 312): page `now_playing_no_cover`.

**Memory for kept pages** (limit 2.5 MB, message #711):

| Kept | Bytes |
|---|---|
| Home at half brightness, for the back swipe. Made again when the minute, battery or a sign changes | 345,600 |
| Page on the screen, page coming in (also used for the dark copy) | 691,200 |
| Now Playing set, second set | 823,680 |
| Lyrics, while open | 224,640 |
| 24 covers of 64 px | 196,608 |
| **Sum** | **2,281,728** |

## 6. Shipped pictures

mock.py copies them to `ship/` and `ship_big/`. **Small ones**: run through
`tools/ui2_assets.py` and drawn **straight from the packed runs**. Today `ui2_art_adapt` makes a second
copy in RAM, which would cost about 2 MB; drop it. **Big ones** (5 files): keep compressed, unpack
when the page opens, free after it closes. `lib_art.c` already reads PNG.

Measured with the real packer: `ship/` is **1,311,860 bytes** with its tables, of 2,097,152 allowed;
345 KB when compressed. `ship_big/` is 126 KB of PNG files and up to 751 KB unpacked, though never
all at once. 8 bits of alpha in the file are rounded to 32 steps when drawn.

"state" pictures in no mockup (levels, pressed, on and off) are in the list too. Bytes: 2 per
visible and 1 per soft pixel, without run tables. 9-slice numbers: left, right, top, bottom.

<!-- sprites: begin -->

| Pictures | w x h | Draw as | Bytes | File |
|---|---|---|---|---|
| bar_back_dark, bar_back_light | 16 x 16 | whole | 418 | ship |
| bar_dark, bar_light | 8 x 32 | repeat across | 1,024 | ship |
| bar_shadow | 8 x 6 | repeat across | 144 | ship |
| battery_dark_0, battery_dark_10, battery_dark_100, battery_dark_20, battery_dark_40, battery_dark_60, battery_dark_80, battery_light_0, battery_light_10, battery_light_100, battery_light_20, battery_light_40, battery_light_60, battery_light_80 | 28 x 16 | whole | 11,021 | ship |
| big_speaker_0, big_speaker_1, big_speaker_2, big_speaker_3, big_speaker_mute | 92 x 92 | whole | 33,524 | ship |
| btn_black, btn_black_down, btn_navy, btn_navy_down, btn_red, btn_red_down, btn_slate, btn_slate_down | 40 x 48 | 9-slice 18 18 48 0 | 31,152 | ship |
| btn_small, btn_small_down | 40 x 42 | 9-slice 18 18 42 0 | 6,828 | ship |
| busy_0, busy_1, busy_10, busy_11, busy_2, busy_3, busy_4, busy_5, busy_6, busy_7, busy_8, busy_9 | 24 x 24 | whole | 11,080 | ship |
| card_dark | 56 x 80 | 9-slice 22 22 40 36 | 9,592 | ship |
| card_selected | 48 x 72 | 9-slice 18 18 34 34 | 6,724 | ship |
| card_white | 48 x 48 | 9-slice 18 18 18 18 | 4,372 | ship |
| charge_empty, charge_full | 256 x 256 | whole | 181,952 | ship_big |
| check_blue, check_sel | 24 x 24 | whole | 476 | ship |
| cover_120 | 120 x 120 | whole | 28,800 | ship_big |
| cover_312 | 312 x 312 | whole | 194,688 | ship_big |
| cover_64 | 64 x 64 | whole | 8,192 | ship |
| cover_shadow_light | 64 x 64 | 9-slice 20 20 22 22 | 3,174 | ship |
| dialog | 316 x 144 | 9-slice 158 158 80 56 | 94,242 | ship |
| dot_off, dot_on | 12 x 12 | whole | 670 | ship |
| field | 44 x 42 | 9-slice 20 20 21 21 | 2,676 | ship |
| go_blue | 36 x 36 | whole | 2,574 | ship |
| icon_bluetooth, icon_equalizer, icon_favourites, icon_folders, icon_music, icon_now_playing, icon_playlists, icon_recently, icon_search, icon_settings, icon_usb, icon_wifi | 140 x 140 | whole | 459,096 | ship |
| index_strip | 24 x 448 | whole | 2,268 | ship |
| index_tile | 148 x 148 | whole | 44,858 | ship |
| key_erase, key_shift | 28 x 28 | whole | 1,302 | ship |
| key_paper, key_paper_down, key_slate, key_slate_down | 36 x 46 | 9-slice 16 16 46 0 | 13,832 | ship |
| knob | 38 x 38 | whole | 2,922 | ship |
| knob_small | 26 x 26 | whole | 1,560 | ship |
| list_album_artists, list_album_artists_sel, list_albums, list_albums_sel, list_artists, list_artists_sel, list_favourites, list_favourites_sel, list_folders, list_folders_sel, list_genres, list_genres_sel, list_now_playing, list_now_playing_sel, list_playlists, list_playlists_sel, list_recently, list_recently_sel, list_shuffle, list_songs, list_songs_sel | 36 x 36 | whole | 18,443 | ship |
| mark_playing, mark_playing_dark, mark_playing_sel | 24 x 24 | whole | 2,172 | ship |
| meter, meter_fill | 24 x 16 | 9-slice 10 10 16 0 | 1,422 | ship |
| page_cloth, page_stripes | 8 x 8 | repeat across | 256 | ship |
| page_empty | 4 x 448 | repeat across | 3,584 | ship |
| press_card | 176 x 176 | whole | 21,474 | ship |
| press_note | 204 x 204 | whole | 19,947 | ship |
| row_arrow, row_arrow_sel | 16 x 20 | whole | 486 | ship |
| row_dark, row_selected, row_white | 8 x 64 | repeat across | 3,072 | ship |
| sheet_row | 8 x 56 | repeat across | 896 | ship |
| sign_find, sign_lock, sign_wifi_1, sign_wifi_2, sign_wifi_3 | 24 x 24 | whole | 1,898 | ship |
| sign_grip, sign_minus, sign_plus, sign_sun_big, sign_sun_small | 32 x 32 | whole | 5,611 | ship |
| stat_bluetooth_dark, stat_bluetooth_light, stat_bolt_dark, stat_bolt_light, stat_play_dark, stat_play_light | 16 x 16 | whole | 1,487 | ship |
| strip_tool | 8 x 52 | repeat across | 832 | ship |
| switch_off, switch_on | 62 x 36 | whole | 9,124 | ship |
| sym_heart, sym_heart_on, sym_list, sym_lyrics, sym_lyrics_on, sym_repeat, sym_repeat_on, sym_repeat_one, sym_repeat_one_on, sym_shuffle, sym_shuffle_on | 40 x 40 | whole | 24,508 | ship |
| sym_next, sym_pause, sym_play, sym_previous | 56 x 56 | whole | 12,605 | ship |
| sym_speaker_0, sym_speaker_3 | 32 x 32 | whole | 2,180 | ship |
| toast | 80 x 80 | 9-slice 38 38 80 0 | 12,326 | ship |
| toast_check | 32 x 32 | whole | 818 | ship |
| tool_blue, tool_blue_down, tool_red, tool_red_down, tool_slate, tool_slate_down | 40 x 40 | 9-slice 18 18 40 0 | 19,656 | ship |
| track_dark, track_fill, track_fill_white, track_light | 24 x 12 | 9-slice 10 10 12 0 | 2,080 | ship |
| volume_panel | 196 x 196 | whole | 79,082 | ship |
| vtrack_dark, vtrack_fill | 12 x 24 | 9-slice 12 0 10 10 | 918 | ship |
| wall_graphite | 360 x 480 | whole | 345,600 | ship_big |
| well | 52 x 52 | 9-slice 18 18 24 24 | 4,708 | ship |

<!-- sprites: end -->

Not shipped: wall_dusk, wall_tide, the small disc icons, cover_shadow (lock page only),
status signs for Wi-Fi and pause.

## 7. What the port needs

Files: D = `ui/ui2_draw.*`, H = Halo patch or asset tool, S = screens in `ui/ui2_*.cpp`,
C = `app/core`, P = `hiby_display.c`. "Seen" = read in the source on 2027-01-02.

| Need | Where | Now (seen) |
|---|---|---|
| Blend with one multiply and 5-bit alpha: 55 down to 20 instructions, 1.3 ms on a Home slide | D | three multiplies, 8 bits |
| `ui2_nine_draw` repeats the middle with its 4 px pattern; fill between stretches | D | repeats one pixel column |
| Pressed = black, amount **61** | D | 51 |
| Draw from packed runs, with a cut-out (np_back in the queue, charge_full) | D | via ui2_art_adapt |
| Text fading out over 18 px; text rule of section 2; 1/64 widths, shifts, pairs | D, H | whole pixels, three dots |
| Text shadow **above** as well as below, white or black | D | below only |
| Gradient with the 4x4 pattern | D | there |
| Wallpaper from a picture, not drawn where solid pictures cover it | D | gradient only |
| Kept pages: draw a page once into RAM, then shift it; a dark and a half-bright copy made from the 24-bit colours, pattern put on last | S | not there |
| Nearest-pixel zoom of a kept page, whole rows | S | not there |
| `pl_art` at 312; store of 64 px covers; default record | C | 64, 120, 240, 360 |
| While lit, refill the sound buffer in pieces of 4096 frames or less: 2.2 ms every 43 ms, not 70 ms at once | C, `d_space()` | asked for in #710. Measured on the player, same message: 8 to 11 gaps over 54 ms in 20 swipes with 24/96 |
| Send only changed pieces inside a row | P | Claude works on it (#711) |
| Worker thread for the song pictures | S | not there |
| Log of late frames, on while testing | `halo_system` | needed to prove every step |

## 8. Motion

"Quad out" is 1 - (1 - u)^2: fast start, soft end. Times follow the nano (emulator clock, not a real
one). One frame is 16.7 ms.

| Change | What moves | Time and curve |
|---|---|---|
| Home pages | icons and labels 1:1 with the finger; wallpaper, bar, dots stand still | let go: 9 px per frame, then 4 soft frames, about 185 ms. The dot changes **at the end** |
| Open from Home | icon lit 50 ms; page grows from the screen centre, solid; Home stays bright and still | 16 frames, 270 ms, quad out |
| Back to Home by swipe | page 1:1 with the finger over the **ready half-bright Home** | rest of the way in 200 ms at most, straight. Then bright Home in one frame |
| Back to Home by key or hold | Home at once, icons fly in from outside: place = centre + s x (place - centre), s from 2.70 to 1 | 19 frames, 320 ms, quad out |
| One page deeper | both pages side by side; the title changes on the first frame; the bar stands still | 18 frames, 300 ms, quad out |
| One page back | the same the other way, 1:1 with the finger | rest in 200 ms |
| To Now Playing | as one page deeper, but the bar moves too: it turns from silver to dark | 18 frames |
| Lit row after coming back | text black at once, blue fades | 300 ms, quad out |
| List | follows the finger, runs on after a fling, soft end of 64 px | as Halo does now |
| Dialog | dark copy in **one** frame, then box and words fade in, full size | 8 frames, 130 ms. Out: box fades 8 frames, page back in one |
| Sheet | dark copy in one frame, sheet slides up | 16 frames, 270 ms, quad out. Down: 12 frames |
| Controls on the cover | np_overlay, words and signs fade | 8 frames, 130 ms. They go after 5 s without a touch |
| Lyrics | swap in one frame; the line changes at its time; moving on by 42 px | 10 frames, quad out |
| Queue | slides over from the right, under the bar | 18 frames, quad out |
| Volume panel, toast, letter tile | there at once; gone 2 s after the last key (tile: on lift) | out: 6 frames |
| Switch | the other picture, in one frame | 0 |
| Waiting sign | 12 still pictures | one each 83 ms |

Nothing else moves. A new touch stops any motion where it is. Live parts (time, scrubber) do not
redraw during a page change.

**Later, only if frames are free** (not in the first version): the dialog's small bounce, 43 % to
105 % to 97 % to 100 % over 18 frames. Zooming the box costs about 0.9 ms more per frame (review).

## 9. What each motion costs

One frame has 16.7 ms. Model of cost.py, drawn with the real art and layouts, counted like
`hiby_display.c` does today (one run per row, owed to two buffers). Not timed on the player.

| Motion | draw | compare | send | mean frame | worst frame | with 24/96 FLAC |
|---|---|---|---|---|---|---|
| Home slide, 30 px per frame | 3.6 | 1.8 | 6.5 | 11.8 | **11.9** | 13.5 |
| Songs, scrolling | 1.6 | 1.8 | 2.7 | 6.1 | **6.1** | 7.7 |
| Albums, scrolling | 1.8 | 1.8 | 4.1 | 7.7 | **7.7** | 9.3 |
| Settings, scrolling | 2.9 | 1.8 | 5.8 | 10.3 | **10.5** | 12.1 |
| Push, menu to albums | 1.6 | 1.7 | 4.4 | 7.2 | **7.7** | 9.3 |
| Push, albums to album | 1.6 | 1.7 | 5.4 | 6.5 | **8.8** | 10.4 |
| Push to Now Playing, bar too | 1.8 | 1.8 | 7.9 | 10.2 | **11.5** | 13.1 |
| Queue slides over Now Playing | 1.6 | 1.7 | 7.4 | 10.4 | **10.8** | 12.4 |
| Back swipe over ready half-bright Home | 1.8 | 1.8 | 3.9 | 6.4 | **7.4** | 9.0 |
| Open from Home: page grows, Home stays bright | 3.2 | 1.8 | 7.9 | 9.3 | **12.9** | 14.5 |
| Dialog: dark copy in one frame | 1.8 | 1.8 | 7.9 | 11.5 | **11.5** | 13.1 |
| Dialog: box fades in, 8 frames | 3.8 | 0.7 | 2.7 | 7.0 | **7.1** | 8.7 |
| Controls fade in over the cover, 8 frames | 2.8 | 0.5 | 2.1 | 5.4 | **5.4** | 7.0 |
| Lyrics page swapped in, one frame | 4.3 | 1.2 | 7.4 | 12.9 | **12.9** | 14.5 |
| Sheet comes up, 16 frames | 1.8 | 1.8 | 7.4 | 9.2 | **10.9** | 12.5 |
| Volume panel or toast appears | 0.6 | 0.4 | 1.5 | 2.5 | **2.5** | 4.1 |
| Volume line dragged | 0.2 | 0.2 | 0.1 | 0.5 | **0.5** | 2.1 |
| Scrubber dragged | 0.3 | 0.1 | 0.1 | 0.5 | **0.5** | 2.1 |

- **All of them fit, also while a 24/96 FLAC plays**, if the sound buffer is refilled in small pieces
  (section 7). Opening from Home and the first lyrics frame have only 2.2 ms left. If one of them is late on the
  player, send the changed pieces only; if still late, open from Home as "one page deeper".
- Swapping in the pictures of a new song is one full frame, about 11.5 ms plus FLAC.
- The box of a dialog fades in an area of 316 x 200 = 63,200 px. Fading or darkening the whole page live
  would take 15 to 17 ms and is not done anywhere.
- Drawing a page from nothing takes 1.3 to 5.4 ms (model), so it may happen in the frame before a motion.

## 10. All screens

Every screen of `halo_music_ui.cpp` (38, seen) and its new form. Templates: **rows** = `sound`,
**choice** = `choice_page` (takes effect at once), **confirm** = `usb_mode` (Cancel, Set), **slider** =
`slider_page`, **facts** = `info_page`. Settings names in `code` are the keys of settings_keys.h.

| No. | Screen today | New form | Rows, values |
|---|---|---|---|
| 1 | Home, 3 pages | home_1, home_2 | 12 icons; the rest is in Music or Settings |
| 2 | Music Menu | music_menu | 11 rows: Now Playing (only if something plays), Playlists, Artists, Albums, Songs, Genres, Folders, then Album Artists, Favourites, Recently Played, Recently Added |
| 3 | Artists | artists | cover of the newest album; "3 albums, 31 songs" |
| 4 | Albums | albums | first row All Songs; second line: artist |
| 5 | Album Artists | artists | as 3 |
| 6 | Songs | songs | first row Shuffle; `sort_songs` on pull down: Name, Name back to front, Newest, Oldest |
| 7 | Genres | artists without covers | text at x 16; "42 songs" |
| 8 | Folders | songs, no strip | `list_folders` at 12, text at 60 |
| 9 | Folder | songs, no strip | folders first, then songs |
| 10 | Folder Songs | songs, no strip | file name when there is no title |
| 11 | Playlists | songs, no strip | pull down: New, Edit; "18 songs" |
| 12 | Playlist Songs | songs; playlist_edit | pull down: Add, Edit. Edit: delete, move, Rename (keyboard), Export |
| 13 | Favourites | songs, no strip | first row Shuffle |
| 14 | Recently Played | songs, no strip | newest first, 100 at most |
| 15 | Search | search | keyboard is ready |
| 16 | Search Results | search, keyboard hidden | the same page after a drag; kind and artist in line two |
| 17 | Queue | queue | pull down: Edit, Clear |
| 18 | Now Playing | now_playing and its states | one tap: controls |
| 19 | Settings | settings | 24 rows become 6 groups and Switch Off |
| 20 | Equalizer | equalizer | `eq_on`, 10 bands +-12 dB. Presets is a choice page: Custom, Pop, Blues, Classic, Jazz, Rock, Dance, Metal, Voice, Flat |
| 21 | DSD Mode | choice | Convert to PCM, DoP, Native. The last two grey, with the reason as foot text |
| 22 | Gain | **confirm** | Low (6 dB quieter), High. Confirmed because High is louder |
| 23 | Digital Filter | choice | Fast, low latency; Fast, phase corrected; Slow, low latency; Slow, phase corrected |
| 24 | Balance | slider | -10 to 10, letters L and R for the signs, mark at 0, tap twice: 0 |
| 25 | Max Volume | slider, "Volume Limit" | `volume_max` 0 to 100. Raising it above 70 asks first |
| 26 | Gapless | switch row in Sound | no page of its own |
| 27 | Replay Gain | choice | Off, Track, Album |
| 28 | Shuffle | sign in the controls | no page |
| 29 | Repeat | sign in the controls | off, all, one; no page |
| 30 | USB Mode | **confirm** | Storage, USB DAC, Charge Only |
| 31 | Bluetooth | bluetooth | `bt_on`, devices. Sound Quality, choice: Automatic, SBC, AAC, LDAC, UAT |
| 32 | Wi-Fi | wifi | `wifi_on`, networks, `airplay_on`, `dlna_on`. Password: keyboard |
| 33 | Sleep Timer | choice | Off, 15, 30, 45, 60, 90 minutes; time left in line two |
| 34 | Language | choice | the seven of today |
| 35 | Storage | facts, in Library | bar of used space, free, music, Eject Card |
| 36 | Library Rescan | facts, in Library | `scan_auto`, Scan Now -> empty_scanning while it runs |
| 37 | About | facts | device, firmware, versions, battery %, serial; last row **Licences** |
| 38 | Diagnostics | facts | groups Power, System, Screen; tests as rows |

Settings groups:

| Group | Holds |
|---|---|
| Bluetooth, Wi-Fi | the two pages |
| Sound | Equalizer, Digital Filter, Gain / Volume Limit, Balance, Gapless / Replay Gain, DSD Mode, Stereo Width (slider `stereo_width` 0 to 200), Listening Sliders (equalizer page with `tone_*`), Speed (slider 50 to 200), Fade on Skip |
| Screen and Sleep | brightness, Screen Off, Player Off `idle_off_min`, Sleep Timer, Light `led` |
| Library | 35 and 36 |
| General | USB Mode, Language, Keys with Screen Off, Headset Keys, Pause on Unplug, Next Folder, Resume, Time, About, Diagnostics, Reset Settings, Restart |

Things without a screen today:

| Feature | Form |
|---|---|
| Output | output_sheet, from the speaker sign right of the volume line. Order: stop, switch, set volume, play; a waiting sign until it says done |
| Row menu | row_menu |
| Song info, format | Song Info: facts page, all tags in full, "FLAC 24 bit, 96 kHz". In the controls it takes the place of "1 of 11" for 2 s after each song change |
| USB DAC, AirPlay or DLNA as source | now_playing_no_cover with the source name as title and the format below; no scrubber, no previous or next unless the source takes them |
| USB storage in use | charging page without the level: "Connected", "Eject before you unplug", no back |
| Song that cannot be played | toast "Damaged file, skipped". Three in a row: dialog, music stops |
| Card pulled out | toast "Card removed", then empty_no_card |
| Empty lists | empty pages with other words: No Favourites, No Playlists (button New), Nothing Found |
| First scan | empty_scanning |
| Sleep timer ends | dialog "Good night", 10 s, button Stay On |

The four empty pages are empty_library, empty_scanning, empty_no_card and the "other words" one.

## 11. Tables

Names, songs and covers are invented. Lists scroll; the tables show the first position.

<!-- tables: begin -->

### home_1

Two pages of six. Everything else lives in Music or Settings. The wallpaper does not move.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| wall_graphite | 0, 0 | 360 x 480 | picture |
| icon_music | 31, 28 | 140 x 140 | picture |
| "Music" | 101, 164 | max 156 | text label, centre |
| icon_now_playing | 189, 28 | 140 x 140 | picture |
| "Now Playing" | 259, 164 | max 156 | text label, centre |
| icon_playlists | 31, 170 | 140 x 140 | picture |
| "Playlists" | 101, 306 | max 156 | text label, centre |
| icon_folders | 189, 170 | 140 x 140 | picture |
| "Folders" | 259, 306 | max 156 | text label, centre |
| icon_equalizer | 31, 312 | 140 x 140 | picture |
| "Equalizer" | 101, 448 | max 156 | text label, centre |
| icon_settings | 189, 312 | 140 x 140 | picture |
| "Settings" | 259, 448 | max 156 | text label, centre |
| *dark bar, time in the middle, without bar picture: it lies on the wallpaper, no back sign* | | | section 3 |
| dot_on | 166, 461 | 12 x 12 | picture |
| dot_off | 182, 461 | 12 x 12 | picture |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Music | 20, 44 | 160 x 122 | tap: open |
| Now Playing | 180, 44 | 160 x 122 | tap: open |
| Playlists | 20, 166 | 160 x 142 | tap: open |
| Folders | 180, 166 | 160 x 142 | tap: open |
| Equalizer | 20, 308 | 160 x 142 | tap: open |
| Settings | 180, 308 | 160 x 142 | tap: open |
| Page | 0, 450 | 360 x 30 | swipe anywhere: next page |

### home_2

Same grid, second page.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| wall_graphite | 0, 0 | 360 x 480 | picture |
| icon_favourites | 31, 28 | 140 x 140 | picture |
| "Favourites" | 101, 164 | max 156 | text label, centre |
| icon_recently | 189, 28 | 140 x 140 | picture |
| "Recent" | 259, 164 | max 156 | text label, centre |
| icon_search | 31, 170 | 140 x 140 | picture |
| "Search" | 101, 306 | max 156 | text label, centre |
| icon_bluetooth | 189, 170 | 140 x 140 | picture |
| "Bluetooth" | 259, 306 | max 156 | text label, centre |
| icon_wifi | 31, 312 | 140 x 140 | picture |
| "Wi-Fi" | 101, 448 | max 156 | text label, centre |
| icon_usb | 189, 312 | 140 x 140 | picture |
| "USB" | 259, 448 | max 156 | text label, centre |
| *dark bar, time in the middle, without bar picture: it lies on the wallpaper, no back sign* | | | section 3 |
| dot_off | 166, 461 | 12 x 12 | picture |
| dot_on | 182, 461 | 12 x 12 | picture |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Favourites | 20, 44 | 160 x 122 | tap: open |
| Recent | 180, 44 | 160 x 122 | tap: open |
| Search | 20, 166 | 160 x 142 | tap: open |
| Bluetooth | 180, 166 | 160 x 142 | tap: open |
| Wi-Fi | 20, 308 | 160 x 142 | tap: open |
| USB | 180, 308 | 160 x 142 | tap: open |
| Page | 0, 450 | 360 x 30 | swipe anywhere: next page |

### home_swipe_half

Half way between the pages. Only icons and labels have moved, by whole pixels. The dot changes when the page rests. Here every x of page 1 is 180 less and every x of page 2 is 180 more.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| wall_graphite | 0, 0 | 360 x 480 | picture |
| icon_now_playing | 9, 28 | 140 x 140 | picture |
| "Now Playing" | 79, 164 | max 156 | text label, centre |
| icon_folders | 9, 170 | 140 x 140 | picture |
| "Folders" | 79, 306 | max 156 | text label, centre |
| icon_settings | 9, 312 | 140 x 140 | picture |
| "Settings" | 79, 448 | max 156 | text label, centre |
| icon_favourites | 211, 28 | 140 x 140 | picture |
| "Favourites" | 281, 164 | max 156 | text label, centre |
| icon_search | 211, 170 | 140 x 140 | picture |
| "Search" | 281, 306 | max 156 | text label, centre |
| icon_wifi | 211, 312 | 140 x 140 | picture |
| "Wi-Fi" | 281, 448 | max 156 | text label, centre |
| *dark bar, time in the middle, without bar picture: it lies on the wallpaper, no back sign* | | | section 3 |
| dot_on | 166, 461 | 12 x 12 | picture |
| dot_off | 182, 461 | 12 x 12 | picture |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Page | 0, 44 | 360 x 436 | icons and labels follow the finger; wallpaper, time, battery and dots stay |

### music_menu

Plain white list. One row is shown pressed.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| row_white | 0, 32 | 360 x 64 | repeat; each row, +64 px |
| list_now_playing | 12, 46 | 36 x 36 | picture; each row, +64 px |
| "Now Playing" | 60, 59 | max 250 | text row, left; each row, +64 px |
| "Cranes, Night Ferry" | 60, 82 | max 250 | text sub, left; each row, +64 px |
| mark_playing | 328, 52 | 24 x 24 | picture; each row, +64 px |
| row_selected | 0, 224 | 360 x 64 | repeat; pressed row |
| list_albums_sel | 12, 238 | 36 x 36 | picture; pressed row |
| "Albums" | 60, 263 | max 250 | text row_sel, left; pressed row |
| row_arrow_sel | 334, 246 | 16 x 20 | picture; pressed row |
| *pictures of rows 1 to 7: list_now_playing, list_playlists, list_artists, list_albums, list_songs, list_genres, list_folders* | | | - |
| *rows 8 to 11, below the edge: Album Artists (list_album_artists), Favourites (list_favourites), Recently Played (list_recently), Recently Added (list_recently)* | | | - |
| *silver bar, title "Music"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 7 x row | 0, 32 to 0, 416 | 360 x 64 | tap: open |

### artists

Cover flush left, full row height. Album Artists and Genres look the same; genres have no cover, text at x 16.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| row_white | 0, 32 | 332 x 64 | repeat; each row, +64 px |
| colour FFFFFF | 332, 32 | 28 x 64 | fill; each row, +64 px |
| cover 64 | 0, 32 | 64 x 64 | cover; each row, +64 px |
| colour 000000 14 % | 63, 32 | 1 x 64 | fill; each row, +64 px |
| "Copper & Pine" | 76, 59 | max 246 | text row, left; each row, +64 px |
| "3 albums, 31 songs" | 76, 82 | max 246 | text sub, left; each row, +64 px |
| mark_playing | 304, 436 | 24 x 24 | picture; the row that plays |
| index_strip | 336, 32 | 24 x 448 | picture |
| *silver bar, title "Artists"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 7 x row | 0, 32 to 0, 416 | 328 x 64 | tap: open; hold 0.5 s: row menu |
| Letter strip | 328, 32 | 32 x 448 | drag: letter tile; lift: the list jumps |

### albums

As artists, with All Songs first. Show cover_64 (the default record) until the real one is there.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| row_white | 0, 32 | 332 x 64 | repeat |
| colour FFFFFF | 332, 32 | 28 x 64 | fill |
| list_songs | 14, 46 | 36 x 36 | picture |
| "All Songs" | 76, 59 | max 240 | text row, left |
| "412 songs" | 76, 82 | max 240 | text sub, left |
| row_white | 0, 96 | 332 x 64 | repeat; each row, +64 px |
| colour FFFFFF | 332, 96 | 28 x 64 | fill; each row, +64 px |
| cover 64 | 0, 96 | 64 x 64 | cover; each row, +64 px |
| colour 000000 14 % | 63, 96 | 1 x 64 | fill; each row, +64 px |
| "Amber Hour" | 76, 123 | max 246 | text row, left; each row, +64 px |
| "Copper & Pine" | 76, 146 | max 246 | text sub, left; each row, +64 px |
| mark_playing | 304, 244 | 24 x 24 | picture; the row that plays |
| index_strip | 336, 32 | 24 x 448 | picture |
| *silver bar, title "Albums"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Row: All Songs | 0, 32 | 328 x 64 | tap: open |
| 6 x row | 0, 96 to 0, 416 | 328 x 64 | tap: open; hold 0.5 s: row menu |
| Letter strip | 328, 32 | 32 x 448 | drag: letter tile; lift: the list jumps |

### album_page

The head with cover and two buttons is ours; the nano has a plain list. It scrolls away with the rows. The song number is text sub, right edge at x 34.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_empty | 0, 32 | 360 x 448 | repeat |
| cover_shadow_light | 8, 42 | 136 x 136 | 9-slice |
| cover 120 | 16, 50 | 120 x 120 | cover |
| "Harbour Lights" | 150, 70 | max 202 | text row, left |
| "Night Ferry" | 150, 92 | max 202 | text sub, left |
| "2019, 11 songs" | 150, 112 | max 202 | text sub, left |
| btn_small | 150, 128 | 96 x 42 | 9-slice |
| "Play" | 198, 154 | max 84 | text button_dark, centre |
| btn_small | 254, 128 | 98 x 42 | 9-slice |
| "Shuffle" | 303, 154 | max 86 | text button_dark, centre |
| colour B9BDC2 | 0, 187 | 360 x 1 | fill |
| row_white | 0, 188 | 360 x 64 | repeat; each row, +64 px |
| "1" | 34, 227 | max 30 | text sub, right; each row, +64 px |
| "Cranes" | 48, 227 | max 216 | text row, left; each row, +64 px |
| "4:12" | 344, 227 | max 52 | text dur, right; each row, +64 px |
| mark_playing | 270, 208 | 24 x 24 | picture; the row that plays |
| *silver bar, title "Album"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Play | 146, 122 | 104 x 62 | tap: play from song 1 |
| Shuffle | 250, 122 | 110 x 62 | tap: play all, mixed |
| 4 x row | 0, 188 to 0, 380 | 360 x 64 | tap: play from this song; hold 0.5 s: row menu |

### songs

No covers here, as on the nano. Dots at the right are the letter strip. Favourites, Recent, folders and playlists use the same rows without the strip.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| row_white | 0, 32 | 332 x 64 | repeat |
| colour FFFFFF | 332, 32 | 28 x 64 | fill |
| "Shuffle" | 16, 71 | max 250 | text row, left |
| list_shuffle | 292, 46 | 36 x 36 | picture |
| row_white | 0, 96 | 332 x 64 | repeat; each row, +64 px |
| colour FFFFFF | 332, 96 | 28 x 64 | fill; each row, +64 px |
| "Aerial Lines" | 16, 123 | max 306 | text row, left; each row, +64 px |
| "Ivory Static" | 16, 146 | max 306 | text sub, left; each row, +64 px |
| mark_playing | 304, 372 | 24 x 24 | picture; the row that plays |
| index_strip | 336, 32 | 24 x 448 | picture |
| *silver bar, title "Songs"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Row: Shuffle | 0, 32 | 328 x 64 | tap: play all, mixed |
| 6 x row | 0, 96 to 0, 416 | 328 x 64 | tap: play; hold 0.5 s: row menu |
| Letter strip | 328, 32 | 32 x 448 | drag: letter tile; lift: the list jumps |

### songs_index

Finger on the strip. The list stands still; it jumps when the finger lifts.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *everything from songs* | | | - |
| index_tile | 106, 182 | 148 x 148 | picture |
| "H" | 180, 279 | max 348 | text tile, centre |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Row: Shuffle | 0, 32 | 328 x 64 | tap: play all, mixed |
| 6 x row | 0, 96 to 0, 416 | 328 x 64 | tap: play; hold 0.5 s: row menu |
| Letter strip | 328, 32 | 32 x 448 | drag: letter tile; lift: the list jumps |

### playlist_edit

Pulling a playlist down shows the blue strip with Add and Edit; this is after a tap on Edit. The queue uses the same signs on charcoal rows, with Clear in place of Add.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| strip_tool | 0, 32 | 360 x 52 | repeat |
| tool_slate | 8, 39 | 100 x 40 | 9-slice |
| "Add" | 58, 64 | max 88 | text button, centre |
| tool_blue | 252, 39 | 100 x 40 | 9-slice |
| "Done" | 302, 64 | max 88 | text button, centre |
| row_white | 0, 84 | 360 x 64 | repeat; each row, +64 px |
| sign_minus | 10, 100 | 32 x 32 | picture; each row, +64 px |
| "Cranes" | 54, 111 | max 250 | text row, left; each row, +64 px |
| "Night Ferry" | 54, 134 | max 250 | text sub, left; each row, +64 px |
| sign_grip | 320, 100 | 32 x 32 | picture; each row, +64 px |
| tool_red | 264, 160 | 88 x 40 | 9-slice; after a tap on its minus |
| "Delete" | 308, 185 | max 76 | text button, centre; after a tap on its minus |
| *silver bar, title "Evening Walk"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Add | 0, 32 | 120 x 52 | tap: pick songs, each with a blue plus |
| Done | 240, 32 | 120 x 52 | tap: ends the edit mode |
| 6 x minus | 0, 84 to 0, 404 | 52 x 64 | tap: the Delete button comes in |
| 5 x grip | 308, 84 to 308, 404 | 52 x 64 | drag: move the row |
| Delete | 256, 148 | 104 x 64 | tap: takes the song out of the list |

### now_playing

The whole cover, 312 x 312. np_back is one picture made once per song: blurred cover, title panel, cover with its shadow, control panel. Only words, symbols, slider and bar are drawn on it.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| np_back | 0, 32 | 360 x 448 | picture |
| "Amber Hour" | 180, 52 | max 328 | text np_title, centre |
| "Copper & Pine – Amber Hour" | 180, 70 | max 328 | text np_sub, centre |
| sym_previous | 32, 385 | 56 x 56 | picture |
| sym_pause | 152, 385 | 56 x 56 | picture |
| sym_next | 272, 385 | 56 x 56 | picture |
| sym_speaker_0 | 8, 442 | 32 x 32 | picture |
| sym_speaker_3 | 320, 442 | 32 x 32 | picture |
| track_dark | 48, 452 | 264 x 12 | 9-slice |
| track_fill_white | 48, 452 | 148 x 12 | 9-slice |
| knob | 173, 440 | 38 x 38 | picture |
| *dark bar, time in the middle* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Previous | 0, 388 | 120 x 48 | tap: start of the song, again: song before; hold: rewind |
| Play or pause | 120, 388 | 120 x 48 | tap |
| Next | 240, 388 | 120 x 48 | tap: next song; hold: fast forward |
| Volume | 0, 436 | 360 x 44 | drag: volume. A tap on the line does not jump |
| Cover | 0, 76 | 360 x 312 | tap: controls; swipe right: back |

### now_playing_controls

A tap on the cover fades this in over 8 frames. np_overlay is solid, so showing it is a plain copy.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *everything from now_playing* | | | - |
| np_overlay | 0, 76 | 360 x 124 | picture |
| bar_shadow | 0, 200 | 360 x 6 | repeat |
| "1 of 11" | 180, 96 | max 348 | text np_time, centre |
| "1:12" | 58, 128 | max 46 | text np_time, right |
| "-3:00" | 302, 128 | max 50 | text np_time, left |
| track_dark | 66, 117 | 228 x 12 | 9-slice |
| track_fill | 66, 117 | 70 x 12 | 9-slice |
| knob_small | 119, 110 | 26 x 26 | picture |
| sym_repeat | 16, 152 | 40 x 40 | picture |
| sym_shuffle_on | 88, 152 | 40 x 40 | picture |
| sym_heart_on | 160, 152 | 40 x 40 | picture |
| sym_lyrics | 232, 152 | 40 x 40 | picture |
| sym_list | 304, 152 | 40 x 40 | picture |
| *dark bar, time in the middle* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Repeat | 0, 148 | 72 x 52 | tap: off, all, one |
| Shuffle | 72, 148 | 72 x 52 | tap: on or off |
| Favourite | 144, 148 | 72 x 52 | tap: on or off |
| Lyrics | 216, 148 | 72 x 52 | tap: words over the cover |
| Queue | 288, 148 | 72 x 52 | tap: queue slides in |
| Scrubber | 0, 102 | 360 x 46 | drag the knob; finger lower: finer steps |
| Cover | 0, 200 | 360 x 188 | tap: hide the controls |
| Previous, play, next, volume | | | as now_playing |

### now_playing_no_cover

Song without a picture: np_back is made from the default record.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| np_back | 0, 32 | 360 x 448 | picture |
| "Track 07" | 180, 52 | max 328 | text np_title, centre |
| "Unknown Artist" | 180, 70 | max 328 | text np_sub, centre |
| sym_previous | 32, 385 | 56 x 56 | picture |
| sym_play | 152, 385 | 56 x 56 | picture |
| sym_next | 272, 385 | 56 x 56 | picture |
| sym_speaker_0 | 8, 442 | 32 x 32 | picture |
| sym_speaker_3 | 320, 442 | 32 x 32 | picture |
| track_dark | 48, 452 | 264 x 12 | 9-slice |
| track_fill_white | 48, 452 | 148 x 12 | 9-slice |
| knob | 173, 440 | 38 x 38 | picture |
| *dark bar, time in the middle* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Previous | 0, 388 | 120 x 48 | tap: start of the song, again: song before; hold: rewind |
| Play or pause | 120, 388 | 120 x 48 | tap |
| Next | 240, 388 | 120 x 48 | tap: next song; hold: fast forward |
| Volume | 0, 436 | 360 x 44 | drag: volume. A tap on the line does not jump |
| Cover | 0, 76 | 360 x 312 | as now_playing |

### lyrics

Lyrics icon on: np_dark covers the whole cover area. The line being sung is white.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *everything from now_playing, then np_dark over the cover* | | | - |
| np_dark | 0, 76 | 360 x 312 | picture |
| "The cranes are asleep" | 180, 113 | max 328 | text lyric, centre; each line, +42 px |
| "I counted the harbour lights" | 180, 197 | max 328 | text lyric_on, centre; the line being sung |
| *dark bar, time in the middle* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Words | 0, 76 | 360 x 312 | drag: scroll; tap: the controls come back |
| Previous, play, next, volume | | | as now_playing |

### queue

Slides in from the right; the bar stays. Charcoal rows with covers.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| row_dark | 0, 76 | 360 x 64 | repeat; each row, +64 px |
| cover 64 | 0, 76 | 64 x 64 | cover; each row, +64 px |
| colour 0B0C0D | 0, 139 | 64 x 1 | fill; each row, +64 px |
| "Cranes" | 76, 103 | max 192 | text row_dark, left; each row, +64 px |
| "Night Ferry" | 76, 126 | max 216 | text sub_dark, left; each row, +64 px |
| "4:12" | 348, 115 | max 48 | text dur_dark, right; each row, +64 px |
| mark_playing_dark | 272, 96 | 24 x 24 | picture; each row, +64 px |
| np_back | 0, 32 | 360 x 44 | picture; cut-out from 0, 0; the title panel of Now Playing |
| "Queue" | 180, 52 | max 348 | text np_title, centre |
| "7 songs, 26 min" | 180, 70 | max 348 | text np_sub, centre |
| bar_shadow | 0, 76 | 360 x 6 | repeat |
| *dark bar, time in the middle* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 6 x row | 0, 76 to 0, 396 | 360 x 64 | tap: jump to this song; hold 0.5 s: row menu |
| Queue head | 80, 44 | 200 x 32 | nothing; pull the list down: Edit and Clear |

### volume

Only for the volume keys outside Now Playing. The filling is 20 to 146 px wide.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *the page that was open (here: albums)* | | | - |
| volume_panel | 82, 142 | 196 x 196 | picture |
| big_speaker_2 | 134, 172 | 92 x 92 | picture |
| track_dark | 107, 284 | 146 x 12 | 9-slice |
| track_fill_white | 107, 284 | 88 x 12 | 9-slice |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Panel | 98, 158 | 164 x 164 | none: gone 2 s after the last press of a volume key |

### toast

For done and failed messages that need no answer. The words and the tick are centred together.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *the page that was open (here: songs)* | | | - |
| toast | 56, 388 | 248 x 80 | 9-slice |
| toast_check | 91, 412 | 32 x 32 | picture |
| "Added to queue" | 131, 434 | max 170 | text button, left |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Toast | 72, 404 | 216 x 48 | none: gone after 2 s, the list below stays usable |

### row_menu

Hold a row for 0.5 s. The page behind is the ready dark copy.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *the page that was open (here: songs)* | | | - |
| colour 000000 60 % | 0, 0 | 360 x 480 | fill; a copy of the page darkened before, not live |
| 4A4D52 to 26282B | 0, 36 | 360 x 44 | gradient |
| colour FFFFFF 30 % | 0, 36 | 360 x 1 | fill |
| "All the Small Hours" | 180, 64 | max 320 | text button, centre |
| sheet_row | 0, 80 | 360 x 56 | repeat; each row, +56 px |
| "Play Next" | 20, 115 | max 270 | text row, left; each row, +56 px |
| 2C2E31 to 0E0F10 | 0, 416 | 360 x 64 | gradient |
| btn_black | 16, 424 | 328 x 48 | 9-slice |
| "Cancel" | 180, 453 | max 316 | text button, centre |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 6 x row | 0, 80 to 0, 360 | 360 x 56 | tap |
| Cancel | 0, 416 | 360 x 64 | tap, or a tap above the sheet: closes |

### output_sheet

Same sheet with a tick. Grey: nothing is plugged in. Opened from the speaker sign at the right of the volume line.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *the page that was open (here: now_playing)* | | | - |
| colour 000000 60 % | 0, 0 | 360 x 480 | fill; a copy of the page darkened before, not live |
| 4A4D52 to 26282B | 0, 92 | 360 x 44 | gradient |
| colour FFFFFF 30 % | 0, 92 | 360 x 1 | fill |
| "Play On" | 180, 120 | max 320 | text button, centre |
| sheet_row | 0, 136 | 360 x 56 | repeat; each row, +56 px |
| "Headphones" | 20, 171 | max 270 | text row_blue, left; each row, +56 px |
| check_blue | 322, 152 | 24 x 24 | picture; each row, +56 px |
| 2C2E31 to 0E0F10 | 0, 416 | 360 x 64 | gradient |
| btn_black | 16, 424 | 328 x 48 | 9-slice |
| "Cancel" | 180, 453 | max 316 | text button, centre |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 3 x row | 0, 136 to 0, 360 | 360 x 56 | tap |
| 2 x row | 0, 192 to 0, 304 | 360 x 56 | nothing: not plugged in |
| Cancel | 0, 416 | 360 x 64 | tap, or a tap above the sheet: closes |

### settings

Six groups instead of 24 rows, words only, as on the nano. A second line only where it tells something.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_stripes | 0, 32 | 360 x 448 | repeat |
| card_white | 4, 36 | 352 x 136 | 9-slice |
| "Bluetooth" | 20, 67 | max 298 | text row, left; each row, +64 px |
| "Night Drive" | 20, 90 | max 298 | text sub, left; each row, +64 px |
| row_arrow | 328, 62 | 16 x 20 | picture; each row, +64 px |
| colour D6D8DB | 9, 103 | 342 x 1 | fill; each row, +64 px |
| card_white | 4, 175 | 352 x 264 | 9-slice |
| "Sound" | 20, 218 | max 298 | text row, left; each row, +64 px |
| row_arrow | 328, 201 | 16 x 20 | picture; each row, +64 px |
| colour D6D8DB | 9, 242 | 342 x 1 | fill; each row, +64 px |
| card_white | 4, 442 | 352 x 72 | 9-slice |
| "Switch Off" | 180, 473 | max 348 | text row, centre |
| *silver bar, title "Settings"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 6 x row | 8, 40 to 8, 371 | 344 x 64 | tap: open |
| Switch off | 8, 446 | 344 x 34 | tap: asks first; the rest of the 64 px row is below the edge |

### sound

Template 'rows'. Below: Replay Gain, DSD Mode, Stereo Width, Listening Sliders, Speed.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_stripes | 0, 32 | 360 x 448 | repeat |
| card_white | 4, 36 | 352 x 200 | 9-slice |
| "Equalizer" | 20, 67 | max 298 | text row, left; each row, +64 px |
| "Custom" | 20, 90 | max 298 | text sub, left; each row, +64 px |
| row_arrow | 328, 62 | 16 x 20 | picture; each row, +64 px |
| colour D6D8DB | 9, 103 | 342 x 1 | fill; each row, +64 px |
| card_white | 4, 239 | 352 x 200 | 9-slice |
| "Volume Limit" | 20, 270 | max 298 | text row, left; each row, +64 px |
| "70 %" | 20, 293 | max 298 | text sub, left; each row, +64 px |
| row_arrow | 328, 265 | 16 x 20 | picture; each row, +64 px |
| colour D6D8DB | 9, 306 | 342 x 1 | fill; each row, +64 px |
| card_white | 4, 442 | 352 x 72 | 9-slice |
| "Replay Gain" | 20, 473 | max 298 | text row, left |
| *silver bar, title "Sound"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 5 x row | 8, 40 to 8, 307 | 344 x 64 | tap: open |
| Row: Gapless | 8, 371 | 344 x 64 | tap: turn on or off |
| Replay gain | 8, 446 | 344 x 34 | tap: open; the rest of the row is below the edge |

### choice_page

Template 'choice'. Blue text and a tick mark the one in use.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_stripes | 0, 32 | 360 x 448 | repeat |
| card_white | 4, 36 | 352 x 264 | 9-slice |
| "Fast, low latency" | 20, 79 | max 292 | text row_blue, left; each row, +64 px |
| check_blue | 318, 60 | 24 x 24 | picture; each row, +64 px |
| colour D6D8DB | 9, 103 | 342 x 1 | fill; each row, +64 px |
| "Changes how the converter rounds off sharp" | 180, 324 | max 336 | text note, centre |
| "sounds. Most people hear no difference." | 180, 343 | max 336 | text note, centre |
| *silver bar, title "Digital Filter"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 4 x row | 8, 40 to 8, 232 | 344 x 64 | tap: takes effect at once, the page stays |

### slider_page

Template 'slider'.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_stripes | 0, 32 | 360 x 448 | repeat |
| "Brightness" | 16, 62 | max 300 | text head, left |
| card_white | 4, 69 | 352 x 72 | 9-slice |
| sign_sun_small | 16, 89 | 32 x 32 | picture |
| sign_sun_big | 312, 89 | 32 x 32 | picture |
| track_light | 56, 99 | 248 x 12 | 9-slice |
| track_fill | 56, 99 | 171 x 12 | 9-slice |
| knob | 204, 87 | 38 x 38 | picture |
| "When nobody touches it" | 16, 166 | max 300 | text head, left |
| card_white | 4, 173 | 352 x 136 | 9-slice |
| "Screen Off" | 20, 204 | max 298 | text row, left; each row, +64 px |
| "After 30 seconds" | 20, 227 | max 298 | text sub, left; each row, +64 px |
| row_arrow | 328, 199 | 16 x 20 | picture; each row, +64 px |
| colour D6D8DB | 9, 240 | 342 x 1 | fill; each row, +64 px |
| card_white | 4, 312 | 352 x 72 | 9-slice |
| "Sleep Timer" | 20, 343 | max 298 | text row, left |
| "Off" | 20, 366 | max 298 | text sub, left |
| row_arrow | 328, 338 | 16 x 20 | picture |
| *silver bar, title "Screen and Sleep"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Slider | 8, 73 | 344 x 64 | drag: moves the knob. A tap does not jump |
| 3 x row | 8, 177 to 8, 316 | 344 x 64 | tap: open |

### info_page

Template 'facts', here with the switch and buttons of the Library page.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_stripes | 0, 32 | 360 x 448 | repeat |
| "Memory card" | 16, 62 | max 300 | text head, left |
| card_white | 4, 69 | 352 x 200 | 9-slice |
| meter | 20, 97 | 320 x 16 | 9-slice |
| meter_fill | 20, 97 | 226 x 16 | 9-slice |
| colour D6D8DB | 9, 136 | 342 x 1 | fill |
| "Free" | 20, 164 | max 320 | text row, left; each row, +64 px |
| "38 GB of 128 GB" | 20, 187 | max 320 | text sub, left; each row, +64 px |
| colour D6D8DB | 9, 200 | 342 x 1 | fill; each row, +64 px |
| card_white | 4, 272 | 352 x 72 | 9-slice |
| "Automatic Scan" | 20, 315 | max 248 | text row, left |
| switch_on | 280, 290 | 62 x 36 | picture |
| "ON" | 300, 312 | max 40 | text switch_on, centre |
| btn_slate | 8, 352 | 168 x 48 | 9-slice |
| "Scan Now" | 92, 381 | max 156 | text button, centre |
| btn_slate | 184, 352 | 168 x 48 | 9-slice |
| "Eject Card" | 268, 381 | max 156 | text button, centre |
| "Last scan: today, 9:12" | 180, 426 | max 336 | text note, centre |
| *silver bar, title "Library"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 2 x row | 8, 137 to 8, 201 | 344 x 64 | nothing |
| Row: Automatic Scan | 8, 276 | 344 x 64 | tap: turn on or off |
| Scan now | 4, 346 | 176 x 60 | tap: scan |
| Eject | 180, 346 | 176 x 60 | tap: stops music from the card, then ejects it |

### dialog_switch_off

The page behind is a dark copy made before. Two buttons, the dangerous one red.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *the page that was open (here: settings)* | | | - |
| colour 000000 60 % | 0, 0 | 360 x 480 | fill; a copy of the page darkened before, not live |
| dialog | 22, 141 | 316 x 200 | 9-slice |
| "Switch off?" | 180, 205 | max 256 | text dialog, centre |
| "The music stops and the" | 180, 230 | max 256 | text dialog_s, centre |
| "player turns off." | 180, 249 | max 256 | text dialog_s, centre |
| btn_navy | 46, 269 | 130 x 48 | 9-slice |
| "Cancel" | 111, 298 | max 118 | text button, centre |
| btn_red | 184, 269 | 130 x 48 | 9-slice |
| "Switch Off" | 249, 298 | max 118 | text button, centre |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Cancel | 38, 263 | 142 x 60 | tap: closes with a fade |
| Switch off | 180, 263 | 142 x 60 | tap: off. A tap outside the box does nothing |

### battery_low

Dialog with one button, at 10 %. The box is 16 px shorter: two repeats less in the middle.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *the page that was open (here: albums)* | | | - |
| colour 000000 60 % | 0, 0 | 360 x 480 | fill; a copy of the page darkened before, not live |
| dialog | 22, 150 | 316 x 184 | 9-slice |
| "10 % battery left" | 180, 214 | max 256 | text dialog, centre |
| "Please charge the player soon." | 180, 239 | max 256 | text dialog_s, centre |
| btn_navy | 46, 262 | 268 x 48 | 9-slice |
| "OK" | 180, 291 | max 256 | text button, centre |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| OK | 38, 256 | 284 x 60 | tap, any key, or 8 s: closes |

### equalizer

Ten bands, 31 Hz to 16 kHz, +-12 dB over 224 px: 1 dB is 9.33 px. Light runs from 0 to the knob. Bands are 31 px wide, so take the nearest band at touch down and keep it.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_cloth | 0, 32 | 360 x 448 | repeat |
| card_dark | 0, 34 | 360 x 80 | 9-slice |
| "Equalizer" | 22, 69 | max 240 | text row_dark, left |
| "Custom" | 22, 92 | max 240 | text sub_dark, left |
| switch_on | 278, 56 | 62 x 36 | picture |
| "ON" | 298, 78 | max 40 | text switch_on, centre |
| well | 6, 116 | 348 x 292 | 9-slice |
| colour FFFFFF 9 % | 42, 146 | 306 x 1 | fill |
| "+12" | 38, 151 | max 30 | text scale, right |
| colour FFFFFF 9 % | 42, 202 | 306 x 1 | fill |
| colour FFFFFF 22 % | 42, 258 | 306 x 1 | fill |
| "0" | 38, 263 | max 30 | text scale, right |
| colour FFFFFF 9 % | 42, 314 | 306 x 1 | fill |
| colour FFFFFF 9 % | 42, 370 | 306 x 1 | fill |
| "-12" | 38, 375 | max 30 | text scale, right |
| vtrack_dark | 50, 138 | 12 x 240 | 9-slice; pitch 31 px to the right |
| vtrack_fill | 50, 208 | 12 x 53 | 9-slice; pitch 31 px to the right |
| knob_small | 43, 199 | 26 x 26 | picture; pitch 31 px to the right |
| "31" | 56, 398 | max 32 | text scale, centre; pitch 31 px to the right |
| btn_black | 8, 420 | 168 x 48 | 9-slice |
| "Presets" | 92, 449 | max 156 | text button, centre |
| btn_black | 184, 420 | 168 x 48 | 9-slice |
| "Flat" | 268, 449 | max 156 | text button, centre |
| *dark bar, title "Equalizer"* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Equalizer | 8, 44 | 344 x 62 | tap: on or off |
| 10 x band | 41, 118 to 320, 118 | 31 x 288 | drag up or down: 0.5 dB steps; tap twice: 0 |
| Presets | 4, 414 | 176 x 60 | tap: list of presets |
| Flat | 180, 414 | 176 x 60 | tap: all bands to 0 |

### equalizer_drag

While a finger holds a knob, the top card shows its value.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_cloth | 0, 32 | 360 x 448 | repeat |
| card_dark | 0, 34 | 360 x 80 | 9-slice |
| "Equalizer" | 22, 69 | max 240 | text row_dark, left |
| "125 Hz   +2.5 dB" | 22, 93 | max 240 | text row_dark, left |
| switch_on | 278, 56 | 62 x 36 | picture |
| "ON" | 298, 78 | max 40 | text switch_on, centre |
| well | 6, 116 | 348 x 292 | 9-slice |
| colour FFFFFF 9 % | 42, 146 | 306 x 1 | fill |
| "+12" | 38, 151 | max 30 | text scale, right |
| colour FFFFFF 9 % | 42, 202 | 306 x 1 | fill |
| colour FFFFFF 22 % | 42, 258 | 306 x 1 | fill |
| "0" | 38, 263 | max 30 | text scale, right |
| colour FFFFFF 9 % | 42, 314 | 306 x 1 | fill |
| colour FFFFFF 9 % | 42, 370 | 306 x 1 | fill |
| "-12" | 38, 375 | max 30 | text scale, right |
| vtrack_dark | 50, 138 | 12 x 240 | 9-slice; pitch 31 px to the right |
| vtrack_fill | 50, 208 | 12 x 53 | 9-slice; pitch 31 px to the right |
| knob_small | 43, 199 | 26 x 26 | picture; pitch 31 px to the right |
| "31" | 56, 398 | max 32 | text scale, centre; pitch 31 px to the right |
| btn_black | 8, 420 | 168 x 48 | 9-slice |
| "Presets" | 92, 449 | max 156 | text button, centre |
| btn_black | 184, 420 | 168 x 48 | 9-slice |
| "Flat" | 268, 449 | max 156 | text button, centre |
| *dark bar, title "Equalizer"* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Equalizer | 8, 44 | 344 x 62 | tap: on or off |
| 10 x band | 41, 118 to 320, 118 | 31 x 288 | drag up or down: 0.5 dB steps; tap twice: 0 |
| Presets | 4, 414 | 176 x 60 | tap: list of presets |
| Flat | 180, 414 | 176 x 60 | tap: all bands to 0 |

### usb_mode

Template 'choice to confirm': blue strip with Cancel and Set. Gain uses it too, because High is louder.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_stripes | 0, 84 | 360 x 396 | repeat |
| strip_tool | 0, 32 | 360 x 52 | repeat |
| tool_slate | 8, 39 | 100 x 40 | 9-slice |
| "Cancel" | 58, 64 | max 88 | text button, centre |
| tool_blue | 252, 39 | 100 x 40 | 9-slice |
| "Set" | 302, 64 | max 88 | text button, centre |
| "When plugged into a computer" | 16, 110 | max 300 | text head, left |
| card_white | 4, 117 | 352 x 200 | 9-slice |
| "Storage" | 20, 148 | max 292 | text row_blue, left; each row, +64 px |
| "Copy songs to the card" | 20, 171 | max 292 | text sub, left; each row, +64 px |
| check_blue | 318, 141 | 24 x 24 | picture; each row, +64 px |
| colour D6D8DB | 9, 184 | 342 x 1 | fill; each row, +64 px |
| "Storage and USB DAC stop the music." | 180, 340 | max 336 | text note, centre |
| "Eject on the computer before you unplug." | 180, 359 | max 336 | text note, centre |
| *silver bar, title "USB Mode"* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Cancel | 0, 44 | 120 x 48 | tap: back, nothing changed |
| Set | 240, 44 | 120 x 48 | tap: use the mode; stops the music first when it must |
| 3 x row | 8, 121 to 8, 249 | 344 x 64 | tap: choose |

### bluetooth

Tap a row: connect. Tap the blue arrow: page of that device.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_stripes | 0, 32 | 360 x 448 | repeat |
| card_white | 4, 36 | 352 x 72 | 9-slice |
| "Bluetooth" | 20, 79 | max 248 | text row, left |
| switch_on | 280, 54 | 62 x 36 | picture |
| "ON" | 300, 76 | max 40 | text switch_on, centre |
| "Devices" | 16, 132 | max 300 | text head, left |
| busy_0 | 84, 115 | 24 x 24 | picture |
| card_white | 4, 139 | 352 x 200 | 9-slice |
| "Night Drive" | 20, 170 | max 280 | text row_blue, left; each row, +64 px |
| "Connected, LDAC" | 20, 193 | max 280 | text sub, left; each row, +64 px |
| go_blue | 308, 157 | 36 x 36 | picture; each row, +64 px |
| colour D6D8DB | 9, 206 | 342 x 1 | fill; each row, +64 px |
| card_white | 4, 342 | 352 x 72 | 9-slice |
| "Sound Quality" | 20, 373 | max 298 | text row, left |
| "LDAC, best quality" | 20, 396 | max 298 | text sub, left |
| row_arrow | 328, 368 | 16 x 20 | picture |
| "Visible as HiBy R3 Pro" | 180, 434 | max 336 | text note, centre |
| *silver bar, title "Bluetooth"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Row: Bluetooth | 8, 40 | 344 x 64 | tap: turn on or off |
| 3 x row | 8, 143 to 8, 271 | 288 x 64 | tap: choose |
| 3 x arrow | 296, 143 to 296, 271 | 56 x 64 | tap: page of this device (codec, forget) |
| Row: Sound Quality | 8, 346 | 344 x 64 | tap: open |

### wifi

As Bluetooth, with a lock and the strength at the right. Arcs 1 to 3.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_stripes | 0, 32 | 360 x 448 | repeat |
| card_white | 4, 36 | 352 x 72 | 9-slice |
| "Wi-Fi" | 20, 79 | max 248 | text row, left |
| switch_on | 280, 54 | 62 x 36 | picture |
| "ON" | 300, 76 | max 40 | text switch_on, centre |
| "Networks" | 16, 132 | max 300 | text head, left |
| busy_0 | 92, 115 | 24 x 24 | picture |
| card_white | 4, 139 | 352 x 200 | 9-slice |
| "Attic" | 20, 170 | max 232 | text row_blue, left; each row, +64 px |
| "Connected" | 20, 193 | max 232 | text sub, left; each row, +64 px |
| colour D6D8DB | 9, 206 | 342 x 1 | fill; each row, +64 px |
| sign_lock | 282, 163 | 24 x 24 | picture; each row, +64 px |
| sign_wifi_3 | 314, 163 | 24 x 24 | picture; each row, +64 px |
| card_white | 4, 342 | 352 x 136 | 9-slice |
| "AirPlay" | 20, 385 | max 248 | text row, left; each row, +64 px |
| switch_off | 280, 360 | 62 x 36 | picture; each row, +64 px |
| "OFF" | 321, 382 | max 40 | text switch_off, centre; each row, +64 px |
| colour D6D8DB | 9, 409 | 342 x 1 | fill; each row, +64 px |
| *silver bar, title "Wi-Fi"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 3 x row | 8, 40 to 8, 410 | 344 x 64 | tap: turn on or off |
| 3 x row | 8, 143 to 8, 271 | 344 x 64 | tap: connect; with a password: the keyboard |

### search

Template 'keyboard'.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| row_white | 0, 84 | 360 x 64 | repeat; each row, +64 px |
| "Harbour Lights" | 16, 111 | max 300 | text row, left; each row, +64 px |
| "Song, Night Ferry" | 16, 134 | max 300 | text sub, left; each row, +64 px |
| row_arrow | 334, 106 | 16 x 20 | picture; each row, +64 px |
| strip_tool | 0, 32 | 360 x 52 | repeat |
| field | 6, 37 | 250 x 42 | 9-slice |
| sign_find | 16, 45 | 24 x 24 | picture |
| "har" | 46, 65 | max 196 | text row, left |
| colour 2466BE | 80, 48 | 2 x 20 | fill |
| tool_slate | 262, 39 | 92 x 40 | 9-slice |
| "Cancel" | 308, 64 | max 80 | text button, centre |
| B9C2CE to 8F9BAB | 0, 276 | 360 x 204 | gradient |
| colour 5E6A7A | 0, 276 | 360 x 1 | fill |
| colour FFFFFF 55 % | 0, 277 | 360 x 1 | fill |
| key_paper | 1, 280 | 34 x 46 | 9-slice; keys: 36 px apart; rows at y 280, 330, 380; first key at x 1, 19, 55 |
| "Q" | 18, 309 | max 34 | text key, centre; keys: 36 px apart; rows at y 280, 330, 380; first key at x 1, 19, 55 |
| key_slate | 1, 380 | 50 x 46 | 9-slice |
| key_shift | 12, 388 | 28 x 28 | picture |
| key_slate | 309, 380 | 50 x 46 | 9-slice |
| key_erase | 320, 388 | 28 x 28 | picture |
| key_slate | 1, 430 | 70 x 46 | 9-slice |
| "123" | 36, 458 | max 70 | text button, centre |
| key_slate | 267, 430 | 92 x 46 | 9-slice |
| "Done" | 313, 458 | max 92 | text button, centre |
| key_paper | 73, 430 | 192 x 46 | 9-slice |
| "space" | 169, 458 | max 326 | text button_dark, centre |
| *silver bar, title "Search"* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| 3 x row | 0, 84 to 0, 212 | 360 x 64 | tap: play or open; a drag hides the keyboard |
| Field | 0, 32 | 256 x 52 | nothing; the keyboard is already there |
| Cancel | 256, 32 | 104 x 52 | tap: back |
| 26 x key | 0, 278 to 270, 378 | 36 x 50 | finger down: blue key and a tile above it; lift: letter |
| Shift | 0, 378 | 52 x 50 | tap |
| Delete | 308, 378 | 52 x 50 | tap |
| 123 | 0, 428 | 72 x 52 | tap |
| Done | 266, 428 | 94 x 52 | tap |
| Space | 72, 428 | 194 x 52 | tap |

### charging

Shown when a charger is plugged in while nothing else happens. Two discs, empty and full; the full one is cut at the level.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| wall_graphite | 0, 0 | 360 x 480 | picture |
| charge_empty | 52, 84 | 256 x 256 | picture |
| charge_full | 52, 144 | 256 x 156 | picture; cut-out from 0, 60; cut at y = 300 - 200 * level |
| colour E6FFD0 55 % | 100, 144 | 160 x 2 | fill |
| "78 %" | 180, 242 | max 348 | text huge, centre |
| "Charging" | 180, 356 | max 348 | text np_title, centre |
| "Music keeps playing" | 180, 380 | max 348 | text np_sub, centre |
| *dark bar, time in the middle, without bar picture: it lies on the wallpaper, no back sign* | | | section 3 |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Page | 0, 44 | 360 x 436 | tap or any key: last screen |

### battery_empty

Shown on the power-off event, about 5 s before the player goes off.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| wall_graphite | 0, 0 | 360 x 480 | picture |
| charge_empty | 52, 84 | 256 x 256 | picture |
| "Empty" | 180, 250 | max 160 | text np_title, centre |
| "Switching off" | 180, 356 | max 348 | text np_title, centre |
| "Your place in the song is kept" | 180, 380 | max 348 | text np_sub, centre |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Page | 0, 0 | 360 x 480 | nothing |

### empty_library

The card has no songs.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_empty | 0, 32 | 360 x 448 | repeat |
| press_note | 78, 58 | 204 x 204 | picture |
| "No Music" | 180, 312 | max 348 | text empty, centre |
| "Copy songs to the memory card," | 180, 336 | max 348 | text empty_s, centre |
| "then scan it." | 180, 355 | max 348 | text empty_s, centre |
| btn_slate | 80, 392 | 200 x 48 | 9-slice |
| "Scan Now" | 180, 421 | max 188 | text button, centre |
| *silver bar, title "Music"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Scan now | 72, 386 | 216 x 60 | tap: page empty_scanning |

### empty_scanning

Same page while a scan runs.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_empty | 0, 32 | 360 x 448 | repeat |
| press_note | 78, 58 | 204 x 204 | picture |
| "Scanning" | 180, 312 | max 348 | text empty, centre |
| "1,240 songs found" | 180, 336 | max 348 | text empty_s, centre |
| meter | 60, 352 | 240 x 16 | 9-slice |
| meter_fill | 60, 352 | 150 x 16 | 9-slice |
| btn_slate | 80, 392 | 200 x 48 | 9-slice |
| "Cancel" | 180, 421 | max 188 | text button, centre |
| *silver bar, title "Music"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Cancel | 72, 386 | 216 x 60 | tap: stops; songs found so far stay |

### empty_no_card

No card in the slot. Pulled out during a song: toast 'Card removed' first, then this page.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| page_empty | 0, 32 | 360 x 448 | repeat |
| press_card | 92, 74 | 176 x 176 | picture |
| "No Memory Card" | 180, 312 | max 348 | text empty, centre |
| "Put in a card with music." | 180, 336 | max 348 | text empty_s, centre |
| "It is read by itself." | 180, 355 | max 348 | text empty_s, centre |
| *silver bar, title "Music"* | | | section 3 |
| bar_shadow | 0, 32 | 360 x 6 | repeat |

### lock_screen

Optional, not in the first version: the nano has no such page and wakes on the last screen.

| Element | x, y | w x h | Style or use |
|---|---|---|---|
| *np_dark, its first and last row repeated to fill the page* | | | - |
| "9:41" | 180, 92 | max 300 | text clock, centre |
| cover_shadow | 46, 114 | 268 x 268 | 9-slice |
| cover 240 | 60, 128 | 240 x 240 | cover |
| "Amber Hour" | 180, 400 | max 336 | text np_title, centre |
| "Copper & Pine" | 180, 422 | max 336 | text np_sub, centre |
| "Swipe to open" | 180, 462 | max 348 | text np_time, centre |
| battery_dark_80 | 324, 8 | 28 x 16 | picture |

| Touch | x, y | w x h | What it does |
|---|---|---|---|
| Page | 0, 0 | 360 x 480 | swipe right, or press the power key again: last screen |

<!-- tables: end -->

## 12. Build order

Each step ends with a player that works, pushed and seen on the device. New screens live in new files;
a screen not yet rebuilt opens in its old form.

| Step | Build | Done when |
|---|---|---|
| 1 | Fonts, letter rule, fallback chain with box. Packer on `ship/`. Blend, 9-slice, pressed, gradient, fade | test page matches the mockup pixel by pixel; old screens unchanged |
| 2 | Bars, battery, status signs, back sign, back gesture, dark and light page backs | every old page has the new bar; back works three ways |
| 3 | Home, 2 pages, still wallpaper, pressed state | slide without a late frame, music playing |
| 4 | Sound refill in small pieces (app/core); log of late frames | 20 swipes with 24/96: no gap over 20 ms |
| 5 | White lists: music menu, songs, artists, albums, album page, letter strip, kept pages and push. 64 px cover store | 400 albums fling without a late frame; covers there at the second visit |
| 6 | Settings: cards, switches, choice, confirm, slider, facts, dialog, sheet, toast, volume panel | all 24 settings of today reachable, each changes its value |
| 7 | Now Playing: 312 cover, worker, two sets, controls, scrubber, volume. Then lyrics, queue, no cover | song change without a stop in the slide or the sound |
| 8 | Equalizer, USB, Bluetooth, Wi-Fi, output sheet, search with keyboard, playlist edit | every row of section 10 works |
| 9 | Charging, low battery, empty pages, open from Home with zoom | old look deleted |
| 10 | Optional: other fonts for Chinese, Japanese and Korean; lock page; dialog bounce | |

Order of proof for each step: host test, then the picture next to the mockup, then the device.

## 13. Where we leave the nano on purpose

| Ours | Why | Undo |
|---|---|---|
| Play and Bluetooth signs also on Home | one look shows whether music plays | easy |
| Small back sign in the bar | the gesture is invisible until learned | one constant |
| Cover and two buttons on top of an album | one tap to play | rows move up by 156 |
| Controls cover the top of the cover, five signs | the nano shows them the same way; lyrics in place of Genius | |
| Cover 312 wide, not edge to edge, title panel above it | our screen is less tall for its width; at 360 the cover would leave only 88 rows for bar, title and keys | no |
| Battery full page, charging disc | ours; the nano's pages were not seen | yes |
| Keyboard, output sheet, row menu, equalizer with bands | the nano has none | |
| Status signs darker, 4A4F57 | 5.7 : 1, measured in the mockup | |

## 14. Rejected

| Idea | Why not |
|---|---|
| Cover of 360 with its top and bottom under glass | cuts the picture. 312 shows all of it |
| Cover of 280 | smaller for no gain; 312 fills the space between the panels |
| Scaling a 360 cover down to 312 | jagged, and costs a pass. Decode at 312 |
| Panels 96 % solid | a hint of text shines through and costs a blend. 100 % |
| "No gap over 2 px inside words" | true spacing gives "ll" 3 px. Even spacing is what reads well |
| Live dimming, Home getting brighter under the finger | 15 to 17 ms. Ready copies |
| Dialog bounce in version 1 | costs a zoom; the fade is enough |
| Fading covers in lists | eight blends at once |
| Coloured icons in Settings | the nano has words only, and so reads calmer |
| Fine noise in the wallpaper | fights the 4x4 pattern and triples the file |
| FreeType, TeX Gyre Heros | their licences are not on our list |
| Lock page in version 1 | the nano wakes on the last screen. Design is kept |

## 15. Open

For the owner:
- Is the back sign wanted, once the gesture was tried?
- Chinese, Japanese and Korean: draw on the player, or bake a subset? See section 2.
- Is MIT-CMU (Pillow, used only to build) fine?

To check on the player:
- All times in section 9. The panel itself: colours, pattern, 14 and 15 px text at reading distance.
- Touch: 31 px equalizer bands and 36 px keys. If typing fails, use the old pad with 54 px keys.
- Contrast below 4.5 : 1 in the worst spot, computed: ON 3.5, dialog Cancel 3.6, Done and Set 3.7,
  pressed row 3.9, Delete 4.0, Switch Off 4.2, Add, Cancel and 123 4.4; charge level 3.1 (40 px high);
  greyed rows 2.9. All but the last two are bold words with a dark line, as on the nano.

Designed only as a rule or template, without a mockup: source pages (USB DAC, AirPlay, DLNA), USB
storage in use, Song Info, device page, Wi-Fi password, About, Diagnostics, Listening Sliders, the position
bar, "other words" empty pages.
