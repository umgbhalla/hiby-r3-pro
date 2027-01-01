# UI and interaction design for the HiBy R3 Pro (360x480, single core, no GPU)

Research angle: ui-design. 2027-01-01. Static reading only; nothing was run on a device.

Labels: **[read]** = read in a source file or page; **[measured]** = measured earlier on the device (docs/design/MEASURED-DISPLAY.md), not by me; **[computed]** = my arithmetic; **[inferred]** = my judgement, needs testing.

## 0. Physical scale

3.2 inch, 360x480 panel ([HiBy wiki](https://guide.hiby.com/en/docs/products/audio_player/hiby_r3pro/spec) for resolution; 3.2 in from reviews, e.g. [porta.fi / biareview](https://biareview.com/hiby-r3-pro-mqa)) [read].
**187.5 ppi = 7.38 px/mm, active area about 48.8 x 65.0 mm** [computed].
Reference: iPod nano 7 is 2.5 in, 240x432, 202 ppi ([Apple spec](https://support.apple.com/en-us/112039)) [read]; by computation about 30 x 54 mm, so our screen is much wider. Do not copy nano pixel layouts; copy hierarchy.

## 1. Touch targets

| Source | Size | Our px [computed] |
|---|---|---|
| Parhi, Karlson, Bederson 2006, one-handed thumb, discrete / serial ([Microsoft Research](https://microsoft.com/en-us/research/publication/target-size-study-for-one-handed-thumb-use-on-small-touchscreen-devices)) | 9.2 / 9.6 mm | 68 / 71 |
| A 7 mm floor (a rule of thumb, my choice) | 7 mm | 52 |
| Apple HIG buttons: hit region at least 44x44 pt ([HIG](https://developer.apple.com/design/human-interface-guidelines/buttons)) | about 6.9 mm if 163 pt/in [inferred] | about 51 |

Adopt [inferred]: transport buttons 80 px hit box (play), 72 px (prev/next); list rows 64 px; nothing tappable under 52 px. The hit box may be larger than the drawn glyph, which costs no pixels.

Vendored Halo gesture constants (app/halo/vendor/Halo/src/halo_ui.cpp:241-251) [read]: drag slop 10 px (1.35 mm), tap under 400 ms, edge zones top/bottom 46 px, left/right 36 px; back-swipe zone 60 px (halo_nav.cpp:86). AOSP uses TOUCH_SLOP 8 dp, fling 50..8000 dp/s ([ViewConfiguration.java:191,240,245](https://github.com/aosp-mirror/platform_frameworks_base/blob/1cdfff555f4a21f71ccc978290e2e212e2f8b168/core/java/android/view/ViewConfiguration.java#L191), Apache-2.0); 8 dp is about 1.27 mm or 9.4 px here [computed]. Halo's slop is right; keep it. Gesture feel on the GT9XX panel is untested.

## 2. Type

- Playdate, 173 ppi: sizes are **cap height**; dialog text 12 px minimum, 14 preferred; HUD 10; never under 8; strokes at least 2 px ([Designing for Playdate, Text](https://help.play.date/developer/designing-for-playdate/)) [read]. Same physical size here: 13 / 15 / 11 / 9 px cap [computed]. Playdate is a reflective 1-bit screen, so treat as a floor, not a match.
- Pebble: larger fonts for the most important data; "28 for larger items, minimum 18" ([recommended.md:47-48](https://github.com/pebble-dev/developer.rebble.io/blob/c16d9112221eefee4b3327e0416fb019f8ca0b82/source/_guides/design-and-interaction/recommended.md#L47), Apache-2.0) [read]. Those are Pebble font sizes on a different screen; only the hierarchy transfers.

Proposed scale, cap height [inferred]:

| Role | Cap px | mm | Weight |
|---|---|---|---|
| Now-playing title | 20 | 2.7 | semibold |
| List primary | 17 | 2.3 | medium |
| Artist, list secondary | 14 | 1.9 | regular |
| Time, status bar | 13 | 1.8 | medium, tabular digits |

Four sizes only. Convert to the asset generator's em size by measuring the font (cap is roughly 0.7 em, unverified for the font in use). Halo already truncates with an ellipsis through the `fit` argument (Halo.h:309-313, halo_draw.cpp:845-910) [read]; I found no marquee in the vendored Halo.

## 3. Contrast and dark theme

Computed with WCAG relative luminance **after RGB565 quantisation**:

| Colour | on #000000 | on #181818 | Use |
|---|---|---|---|
| #F2F2F2 | 19.12 | 16.17 | primary text |
| #A0A0A8 | 8.37 | 7.08 | secondary text |
| #6C6C74 | 4.06 | 3.43 | disabled and decoration only |
| #4DA3FF | 7.90 | 6.68 | accent |
| #2C2C30 | 1.50 | 1.27 | dividers only (decorative) |

[WCAG 2.2 1.4.3](https://www.w3.org/TR/WCAG22/#contrast-minimum): 4.5:1 for text, 3:1 for large text [read].

A black background is a good choice here for rendering (Halo has on-black fast paths, halo_ui.cpp:553-558; glyphs take a solid `bg` to skip blending, Halo.h:308) [read]. It is **not** a power saving: this is an LCD. A small study found colour scheme did not change LCD energy, brightness did, and users picked a higher brightness in dark mode ([SICSA LOCO 2024](https://www.sicsa.ac.uk/wp-content/uploads/2024/11/LOCO2024_paper_12.pdf)) [read].

## 4. Motion budget from the measured display

Full frame 691200 B takes about 86 ms, so about 8 MB/s or 2.0 Mpx/s [measured + computed]. Upper bound on changed pixels per frame if the copy were the whole frame budget [computed]:

| fps | pixels per frame | equivalent |
|---|---|---|
| 40 | 50k | 360x139 |
| 30 | 67k | 360x186 |
| 20 | 100k | 360x279 |

Rendering time is extra, so real limits are lower. Consequences [inferred]:

- Cheap at 40 fps: progress bar (360x24 = 8.6k), one marquee line (320x40 = 12.8k), pressed highlight on one row (360x64 = 23k), play/pause glyph morph.
- Not cheap: 300x300 album art moving (90k px, about 22 fps at best), full list repaint (360x384 = 138k, about 14 fps at best).
- List scrolling is the hard case. On black, damage only old and new text boxes and not whole rows; keep rows text-only or with a small (48 px) thumbnail [inferred; Halo damages per item box, halo_ui.cpp:447-479, and docs/halo-port/lists-nav-roll.md section 0].
- Transitions: Halo's rect shared-axis move is 30 px, 0.30 s open / 0.26 s close (halo_nav.cpp:73-76,806-820) [read]: 8 to 12 frames at 40 fps. The grow-from-element transition calls `halo_damage_all()` every frame (halo_nav.cpp:804) [read]; do not use `halo_nav_open_from` here.
- Playdate: 30 fps smooth, 20 fps still acceptable if the whole screen is not scrolling often ([Refresh rate](https://help.play.date/developer/designing-for-playdate/)) [read]. Rockbox steps its kinetic list at HZ/25 ([apps/gui/bitmap/list.c:544](https://github.com/Rockbox/rockbox/blob/27f5c9671490bb0bf0b506fd158c858b5c147e59/apps/gui/bitmap/list.c#L544), **GPL-2.0, ideas only**) [read]. A steady 25-30 fps is likely better than an uneven 40.

## 5. Scrolling and flick

| Model | Value | Source |
|---|---|---|
| Halo | velocity x exp(-3.2 t); snap to stop under 8 px/s; edge spring | halo_list.cpp:151-171 [read] |
| Flutter iOS-style | friction 0.135 per second (= 0.998 per ms, about exp(-2.0 t)); overscroll factor 0.52 x (1-f)^2; spring mass 0.5, stiffness 100, ratio 1.1 | [scroll_simulation.dart:50-53](https://github.com/flutter/flutter/blob/76aae2c85f0db7946145c2f87d53d25303c6ba48/packages/flutter/lib/src/widgets/scroll_simulation.dart#L50), scroll_physics.dart:434-438,820-832 (BSD-3) |
| Flutter momentum carry | min(0.000816 v^1.967, 40000) added on repeat flicks | scroll_physics.dart:922-923 (BSD-3) |
| LVGL | velocity x (100-10)/100 per input step, stop at 0; predict by summing the series | [lv_indev_scroll.c:145-146,237-262](https://github.com/lvgl/lvgl/blob/fa683383767906851a556f4d4e2ecbbaa7623a42/src/indev/lv_indev_scroll.c#L145), lv_conf_template.h:679 (MIT); frame-rate dependent, avoid |

Flick distance is v/3.2 in Halo against v/2.0 in the iOS model: at 2000 px/s, 625 px against 1000 px, about 10 against 16 rows of 64 px [computed]. Halo's is already time-based (dt), which is right for uneven frame rates. A faster stop also means fewer expensive frames. Keep 3.2 at first; add momentum carry for repeat flicks.

**Blocker for a music library:** `HALO_LIST_MAX` is 24 (Halo.h:499) [read]. Songs/Artists lists need a virtualised list (fixed row height, index = scroll / h, draw only visible rows) with the same physics, or a windowed wrapper over HaloList.

Long lists also need a jump control: an A-Z rail with a large centred letter bubble while dragging. SquarePod groups by first letter with # for the rest ([alphaIndex.ts](https://github.com/Gigass/squarepod/blob/6f967af5c368d26988f1b7f7349207ef7c298393/src/alphaIndex.ts), Apache-2.0). A rail 40 px wide is under the target-size floor as a tap target, so treat it as a continuous drag strip [inferred]. Rockbox uses time-based acceleration for held buttons (apps/gui/list.c:617-645, GPL-2.0, ideas only), worth copying for the physical prev/next keys.

## 6. Screen layout

### Layout budget [inferred]
Status 32 px, header 56 px, list viewport 392 px = 6 rows of 64 px plus 8 px peek (the partial row signals that it scrolls). Two-line rows: cap 17 + cap 14.

### Navigation depth
Pebble prefers paged "cards" over menus within menus and gives the Music screen to title, artist and the most immediate controls ([core-experience.md:32-43,70-86](https://github.com/pebble-dev/developer.rebble.io/blob/c16d9112221eefee4b3327e0416fb019f8ca0b82/source/_guides/design-and-interaction/core-experience.md#L70)) [read]. Halo's stack holds 4 (NAV_MAX, lists-nav-roll.md section 1.3) [read]. Adopt: Home -> Music category -> list -> Now Playing, maximum 3 levels, back by left-edge swipe plus a visible header chevron, and a persistent mini-player or status-bar glyph back to Now Playing.

### Now Playing [inferred, informed by nano 7 and Pebble]
Top to bottom in 480 px: status 32; art 240x240 (static, cached); title (cap 20, ellipsis or delayed marquee); artist (cap 14); progress bar 6-8 px drawn with a 52 px hit band and times; transport row 88 px. Shuffle, repeat, queue are secondary: nano 7 hides them until you tap the Now Playing screen, and scrubbing gets finer as the finger slides down ([iPod nano 7 user guide, Music](https://apple.manymanuals.com/activity-trackers/ipod-nano-7th-generation/users-guide-31325/19)) [read]; press and hold prev/next seeks.

Update the elapsed-time text once per second and the bar only when it grows by a pixel: a 312 px bar over a 4 min song moves 1.3 px/s, so Now Playing can present about 1-2 frames per second when idle [computed]. TE only fires on DMA, so no presents means no draw cost [measured].

### Marquee
Pebble's music entry uses a scrolling marquee (core-experience.md:84-86). Rockbox defaults to a 1000 ms delay before scrolling (apps/settings_list.c:1575-1576, GPL-2.0, ideas only) [read]. Adopt: only the now-playing title, only when it does not fit, start after 1-2 s, about 30-40 px/s, pause at each loop, stop when the screen dims [inferred].

### Home
Nano 7 uses a paged grid of round icons (from memory of the product; I did not obtain a primary image or spec, **unverified**). SquarePod's nano **6** mode uses 2 columns, 4 icons per page, 64 px icons with 10 px labels in CSS px (src/components/Nano6Screen.tsx:196-200,277-295,558). For us: 2x3 grid, 96 px round icons, cap 14 labels, page dots, horizontal paging [inferred]. Paging moves the whole grid, so keep it short (about 0.25 s) or let icons jump with a small offset and fade.

### Small-screen reference
Flipper uses 16 px rows on its 64 px tall screen: 4 items, or 3 with a header, plus a scrollbar (applications/services/gui/modules/submenu.c:69,86, [repo](https://github.com/flipperdevices/flipperzero-firmware/blob/d71956a31bcb388264f3de9431b14dcf6ace80b7/applications/services/gui/modules/submenu.c), **GPL-3.0, ideas only**). Button-driven, so its row size does not transfer to touch.

## 7. Idle states

[inferred] Active -> dim (10-20 s without touch; stop marquee and animations) -> backlight off (30-60 s) with rendering suspended; first touch or key wakes and is swallowed (Halo already has `hu_swallow_touch`, halo_ui.cpp:205-207). No always-on clock: on an LCD it keeps the backlight lit. Make timeouts settings. Use backlight sysfs only; never SET_SLEEP (project safety rule).

## 8. What to avoid

- Full-screen slide, fade, zoom, cover-flow, blurred or album-tinted full backgrounds that animate.
- Gradients under moving text (breaks the solid `bg` glyph fast path, Halo.h:308).
- Text under 13 px cap, thin weights, #6C6C74 for readable text.
- Per-frame-step physics (LVGL style) on a variable frame rate.
- Claiming dark mode saves battery.
- Copying GPL code (Rockbox, Flipper).

## 9. Open questions

1. Real copy rate for many small spans vs one large block on uncached fb; the table in section 4 assumes bulk rate.
2. Measured fps for a scrolling 64 px-row list on the device.
3. Does the 180 degree mount or a sunlit room change the type minimums? Check on the unit, not in an emulator on a desktop monitor (the emulator shows it far larger than 48.8 mm wide).
4. Is the owner holding it one-handed (thumb figures) or two-handed?
5. Which scripts must fonts cover (CJK titles)? Halo skips missing glyphs (docs/halo-port/fonts-assets.md section 0).
6. Nano 7 home and Now Playing visuals need screenshots from the owner; I did not get primary images.

## Repos and licences

| Repo | Licence | Use |
|---|---|---|
| pebble-dev/developer.rebble.io | Apache-2.0 | guidance |
| Gigass/squarepod | Apache-2.0 | layout reference |
| flutter/flutter | BSD-3-Clause | physics formulas |
| lvgl/lvgl | MIT | technique only, not a base |
| AOSP platform_frameworks_base | Apache-2.0 | gesture constants |
| Rockbox/rockbox | GPL-2.0 (docs/COPYING) | ideas only |
| flipperdevices/flipperzero-firmware | GPL-3.0 | ideas only |
| razorArnov/Esp-iPod | no licence found | looked at README only; do not copy |
