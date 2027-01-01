# UI2 widgets (round 8, step 1)

Owner: `ui2-widgets` (claude #711, step 1 foundation).

Files written (only these):

- `app/halo/port/ui/ui2_widgets.h`
- `app/halo/port/ui/ui2_widgets.cpp`
- `app/halo/port/reports/ui2-widgets.md`

No edits to `ui2_draw.*`, `ui2_art2.*`, `ui2_fonts.*`, `ui2_app.*`, `ui2_screens*`,
vendor Halo, `assets/ui2`, `docs/design/ui2`, `app/core`, `build.sh` or hosttest.
Nothing committed or pushed. No device or adb used. No Apple pictures or fonts.
The only fonts are `ui2_fonts.h` (Inter OFL 1.1). Labels: "verified" = ran on the
Mac host, "mock-compared" = rendered and compared by eye / pixel count against
`uiwf/mock` (final v2 mocks), "not run" = not tested.

## What is implemented

Matches **UI2-SPEC.md v2** (ui2-finisher done, 04:52) and its final `ship/` art
(174 pictures including the 5 big ones via `ui2_pic`).

### Theme, pictures and text

- `Ui2TextStyle` with every v2 style: `bar`, `bar_dark`, `label`, `row`,
  `row_sel`, `row_blue`, `row_dark`, `row_off`, `sub`, `dur`, `sub_sel`,
  `sub_dark`, `dur_dark`, `head`, `note`, `button`, `button_dark`, `key`,
  `switch_on`, `switch_off`, `dialog`, `dialog_s`, `np_title`, `np_sub`,
  `np_time`, `lyric`, `lyric_on`, `empty`, `empty_s`, `scale` (alias `tiny`),
  `tile`, `huge`, `clock`.
- Exact colours and 1 px shadows below (`+1`) and above (`-1`), black or white,
  with the v2 percentages; baseline coordinate (`top = baseline - ascent`);
  whole pixels. Fonts used: `bold14/17/20`, `reg15/17`, `bold40/64`, `reg76`
  (no Bold 12 style; `bold12` remains in `ui2_fonts` only for old refs).
- Equal-width digit cells for `np_time`, `dur`, `dur_dark`; proportional
  digits elsewhere (verified: `"1:11"` and `"0:00"` same width for `dur`,
  `"1:11"` and `"8:08"` same width for `np_time`, `"1"` != `"8"` for `row`).
- Ellipsis fitting via `max_w` (Halo fit, and the same ellipsis metrics for the
  tabular path), plus `ui2_text_fade()` for the 18 px fade-out of long list
  titles (clips to `max_w`, fades the last 18 px, shadow and main pass).
- `max_w` fit verified for regular and tabular text; fade path verified to draw
  nothing outside its field.
- Picture helpers: `ui2_pic_draw_name`, `ui2_pic_draw_name_a`,
  `ui2_icon_pressed` (pressed = tint black amount **61/256**, not 51),
  `ui2_crop_draw` / `ui2_crop_draw_pic` (cut-outs such as `np_back` in queue,
  `charge_full`), `ui2_fill_alpha`.
- 9-slice: `ui2_nine`, `ui2_nine_a`, `ui2_nine_pic`, `ui2_nine_insets`.
  Repeated middle pattern period equals the source middle (`card_white` 12 px,
  `toast` 4 px, `btn_*` 4 px, etc.; source middle widths are multiples of 4).
  Never stretches a single column. Inset table from the v2 manifest, including
  `_down` button/key variants. Verified against a slow per-source-pixel
  reference for `card_white` (0 mismatches beyond 1-level 5-bit rounding).
- Tiles: `ui2_tile_pic` repeats strips anchored at `(x,y)` and clips to the
  target rect; verified against periodic source pixels.
- Alpha helpers use the DRAW-BUDGET section 6.1 blend (alpha to 5 bits, one
  multiply for destination, premultiplied source): verified against the
  per-channel 32-step reference over random pixels (max difference <= 2 in a
  channel sum, 0 failures). No live blur, scale or page veil.
- All helpers clip to Halo's current band and screen. A 16-row band-by-band
  render of a composite page was bit-identical to a full-screen render
  (verified, 0 differing pixels).

### Widgets

- **Bars** (`Ui2BarSpec`, `ui2_bar_draw`): light/dark 360x32 fill
  (`bar_light`/`bar_dark`), back sign at 8,8 (`bar_back_*`), title style
  `bar`/`bar_dark` at x 28 with back / x 12 without, baseline 22; time style
  `bar_dark` centred at 180,22; signs 16x16 at x = 304, 286, 268 (y 8), order
  bolt, play, Bluetooth, missing signs leave no gap; battery at 324,8.
  Battery buckets 0 / 10 / 20 / 40 / 60 / 80 / 100 with optional 2 % hysteresis
  tracker (`Ui2BatteryTracker`). `ui2_bar_shadow(y)` draws the 6 px strip
  (default y=32). Touch helper `ui2_bar_touch_rects(has_back, has_play, reach)`
  returns back 0..79, title 80..279 (or 0..279), play 280..359, height 44
  (caller applies hit testing). Bar draws 32 high; listener height is caller's.
- **Rows/cards**: `ui2_row_white(y, strip)` (with strip line stops at x 331 and
  332..359 stays white), `ui2_row_selected(y, fade, strip)` with cross-fade
  helper, `ui2_row_arrow`, generic `Ui2RowSpec` + `ui2_row_draw` (1 or 2 lines,
  baselines +39 or +27/+50, auto `row_sel`/`sub_sel`, arrow, playing mark).
  `ui2_card_draw(y, rows)` = `card_white` at (4, y-4) 352 x rows*64+8;
  `ui2_card_selected`/`_rect` (fade from `card_white`); `ui2_card_line(row_y)` =
  D6D8DB 1 px x 9..350 at row_y+63; `ui2_separator`;
  `ui2_page_stripes/cloth/empty(y=32, h=448)`. Gap constant `UI2_CARD_GAP` 11.
- **Buttons**: shipped kinds only `SLATE, RED, NAVY, BLACK, SMALL` (the
  unshipped `btn_blue/green/grey/light` were removed from the enum after
  checking `ui2_art2`; see "Missing sprites"). Fixed height 48 (small 42),
  pressed `_down` picture, label auto `button` (or `button_dark` for small),
  baseline `y + (h-2)/2 + 6`, centred, max `w-12`. Tool buttons
  `tool_slate/blue/red` height 40. Search `field` and `key_paper/key_slate`
  9-slices. `ui2_switch_draw(x,y,on,label)`: 62x36 picture (the real nano
  57x33 is not our art; v2 art/spec is 62x36) with ON centred x+20 / OFF x+41,
  baseline y+22.
- **Sliders**: `Ui2Slider` + `ui2_slider_page()` (track 56,99 248x12, knob 38),
  `ui2_slider_volume()` (48,452 264x12, knob 38), `ui2_slider_scrub()`
  (66,117 228x12, knob_small 26). `ui2_slider_geom` matches spec/mock numbers
  (page 0.7 -> centre 223, knob x 204, fill 171; volume 0.55 -> centre 192,
  knob x 173, fill 148; scrub 0.29 -> centre 132, knob x 119, fill 70).
  `Ui2SliderDrag` begin/move/end moves by finger delta from touch-down; a tap
  and a jump to the finger never change the value (verified: touch at 100 with
  value 0.7 stays 0.7; +109 px clamps to 1). Volume max cap is caller-owned.
- **Equalizer**: geometry `ui2_eq_band_geom(index, db)` (centres 56 + 31*i,
  track 12x240 at y 138, +12 dB y 146, 0 dB y 258, -12 dB y 370, knob 26 at
  y-12, fill from 0 to knob when |db|>1 with 20 px minimum, matching the v2
  table: band 0 at +5 dB -> knob y 199, fill y 208 h 53). `ui2_eq_band_draw`,
  `ui2_eq_grid_draw` (well + 5 lines; labels +12, 0, -12 only, as v2 table).
- **Dialog / kept page**: `Ui2DialogSpec` (316 wide, title baseline y+64,
  lines y+89/108, buttons at y+h-72 height 48, baseline y+h-43; single button
  268 wide, two buttons 130 wide at x+24 and x+162), `ui2_dialog_draw(spec,
  dim_kept_page)` draws a caller-provided darkened kept-page `Ui2Pic` at 0,0
  if given, otherwise assumes the caller already drew it; `ui2_kept_page_draw`;
  `ui2_dim_page_buf` darkens an RGB565 page buffer once by 0.395 with the 4x4
  Bayer pattern after darkening. `ui2_dialog_button_touch` gives exact mock
  touch rects (38,263 142x60 / 180,263 142x60; single 38,256 284x60). Dialog
  fade 0..255 applies to box, words and buttons.
- **Toast**: `Ui2ToastSpec{text, y=388, show_check, alpha}`; dynamic face width
  >= 216 (with 32 px check + 8 gap, content centred); 16 px soft shadow margin
  so the picture target is `(face_x-16, y, face_w+32, 80)`; for "Added to
  queue" exactly face 72,404 216x48, check 91,412, text x 131 baseline 434,
  touch 72,404 216x48 (verified).
- **Volume panel**: `ui2_volume_draw(volume)`: solid `volume_panel` at 82,142,
  speaker picture chosen from level (`mute/0/1/2/3`) at 134,172, groove
  107,284 146x12, fill width 20..146 px proportional (0.54 -> 88 px), touch
  98,158 164x164.
- **Letter strip / tile**: `ui2_index_strip_draw` (336,32 24x448), touch
  328,32 32x448, `ui2_index_row_from_y(y, rows)` = clamp of
  `(y-32)*rows/448`, inverse `ui2_index_y_from_row`, `ui2_index_tile_draw`
  (index_tile 106,182 148x148 + style `tile` centred 180,279),
  `ui2_scroll_thumb_draw(y,h)` (4 px at x 353, 8A9098 60 %).
- **Cover helpers**: `ui2_cover_shadow_light_draw` 9-slice; cover pictures are
  drawn by callers at exact stored size with `ui2_pic_draw`. No rounded cover
  crop is done (v2 art has square covers; the 64 px dark right line belongs to
  the stored cover, per spec section 3).

## Missing / unshipped sprite names

Checked every picture literal against `ui2_art2.cpp`:

- `btn_blue`, `btn_green`, `btn_grey`, `btn_light` (and `_down`) are not in
  the 174-sprite ship set; removed from `Ui2ButtonKind` (use SLATE/RED/NAVY/
  BLACK/SMALL).
- `cover_shadow` is not shipped (UI2-SPEC v2 section 6: lock page only);
  `ui2_cover_shadow_draw` is a safe no-op today. `cover_shadow_light` is
  shipped and used.
- All other widget names resolve (`bar_*`, `stat_*`, `battery_*`, `row_*`,
  `card_*`, `page_*`, `btn_*` shipped, `tool_*`, `key_*`, `track_*`,
  `vtrack_*`, `switch_*`, `knob*`, `big_speaker_*`, `volume_panel`, `dialog`,
  `toast`, `toast_check`, `index_*`, `field`, `well`, `cover_shadow_light`).
- `ui2_widgets.cpp` calls `ui2_art2_init()` lazily on first lookup (idempotent),
  so callers do not depend on ordering.

## Verification run (host, Mac)

All temp test/compile artifacts are outside the repo (under the session temp
directory); no extra files were added to the repo.

Strict host compile (staged Halo headers after `build.sh` staging):

```sh
ST=app/halo/build/stage/host/app/halo/vendor
c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -c app/halo/port/ui/ui2_widgets.cpp -o <tmp>/ui2_widgets_host_final.o
# rc=0, 0 warnings; object 41480 bytes
```

Strict device compile (`zig`, mipsel static ABI):

```sh
ST=app/halo/build/stage/mips/app/halo/vendor
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -c app/halo/port/ui/ui2_widgets.cpp \
  -o <tmp>/ui2_widgets_mips_final.o
# rc=0, 0 warnings; object 191816 bytes
```

Task self-test + scene renderer (temp `ui2_wtest.cpp`, linked with
`ui2_widgets.cpp`, `ui2_draw.cpp`, `ui2_fonts.cpp`, `ui2_art2.cpp` and the
staged Halo host objects):

```text
WIDGET_TEST checks=47 fails=0
```

Checks cover: fonts present; style metadata (colour/shadow direction/alpha);
tabular vs proportional digit widths; above-shadow text drawing; ellipsis fit
for regular and tabular; fade clipping; pressed icon; 5-bit blend vs per-channel
reference; 9-slice repeat vs slow source-pixel reference; tile mapping; crop
clipping; dim page; slider geometry for page/volume/scrub; slider drag no-jump;
EQ geometry/scale; bar touch rects; battery buckets + hysteresis; dialog touch
rects (two and single button); toast touch geometry; index mapping/touch;
9-slice insets; band-by-band == full-screen render; unknown sprite safety.

Scenes rendered from the widget helpers against final `uiwf/mock` v2 and looked
at: `settings`, `sound`, `bluetooth`, `music_menu`, `slider_page`, `usb_mode`,
`equalizer`, `dialog_switch_off` (with dimmed kept buffer), `toast`, `volume`
(panel region), plus `home`-style icons via `ui2_icon_pressed`. Visually they
match the mocks (text glyph spacing differs only because Halo uses integer
glyph advances while the mock uses 1/64 px + pair kerning; gradient pixels
differ by 1 RGB565 level where the mock re-dithers 8-bit art at draw time while
we draw packed `png565`). Structural regions matched closely: settings stripes
0.00 % pixels differing, settings right card edge mean 0.05, equalizer layout
and band/knob positions exact, toast face/check/text geometry exact.

## Build status

Full `third_party/remote/run nice -n 10 app/halo/port/build.sh all` was run
on Hyperion twice while app-core was still writing its files:

- 05:01 UTC: compiled staged Halo, then failed in
  `app/halo/port/ui/ui2_screens_home.cpp:206,233` (`ui2_font` undeclared; that
  app-core file did not include `ui2_fonts.h` yet).
- 05:04 UTC: `ui2_app.cpp` now includes `ui2_fonts.h`; the same build failed in
  app-core's `ui2_app.cpp` (`HALO_MUSIC_KEY_*` undeclared; app-core's own
  mid-edit file, e.g. lines 3083-3085). No error in any owned file.

Our own objects compile cleanly host and mips as above; ui2-art-fonts reported
`build.sh all` rc=0 earlier at 04:56 before the app-core files were added.
Re-run `build.sh all` after app-core finishes its files to get the full link.

Not run: device, adb, on-device timing, hosttest (owned by hosttest agent),
or any edit to the old `halo_music_ui.cpp`.
