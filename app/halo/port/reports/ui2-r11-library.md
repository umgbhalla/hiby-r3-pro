# ui2-r11-library — round 11 library (claude #840 items 1–3)

Owner: `ui2-r11-library`. Files written (only these):

- `app/halo/port/ui/ui2_screens_library.cpp` (changes)
- `app/halo/port/reports/ui2-r11-library.md` (this report)

No edits to `ui2_app.*`, `ui2_screens.h`, `ui2_widgets.*`, other screen modules,
`halo_ui_data*`, hosttest, core/vendor/build.sh/assets-ui2/docs-ui2. No commit/push,
no device/adb. Labels: **measured** = ran in the temporary host harness on this Mac;
**observed** = read/checked in source; **not run** = not exercised on the player or in
the full hosttest.

## 1. Covers in rows always show the record picture until real art arrives

Audited every library cover path: `draw_thumb64` (Artists, Album Artists, Albums
rows), `draw_cover120` (Album page header), `prefetch_visible_covers`/`CoverRef`
null stashing, `RowPic` cache invalidation (`app.content_no` in the cache key),
`row_cached` temporary bands/coordinates, and search/playlist/genre/folder/song
rows (they draw no covers by UI2-SPEC). The shipped `cover_64`/`cover_120`
pictures are the default record fallback in `draw_thumb64`/`draw_cover120`, both
when `art == 0` and when `ui2_cover_get`/the prefetched `CoverRef` is null.

Library-side fixes/hardening in `ui2_screens_library.cpp`:

- `LibPriv::prefetch_art` is part of the prefetch key for the Album page header:
  if `album_art` becomes known after metadata resolves (e.g. Album page opened
  with `art = 0`), prefetch reruns and warms `cover_120` instead of leaving the
  old marker/entry in place.
- `library_update_impl` now runs `prefetch_visible_covers` before `menu_update`
  while a row menu is open. A late `HUI_EV_ART` can then refresh `CoverRef` for
  the list dimmed behind the sheet, so the underlying rows do not keep a stale
  default-record placeholder until the menu closes.
- Existing R9 behaviour is preserved: update-time prefetch requests covers (draw
  only falls back for unprefetched kept-page edges), null results are stashed in
  `CoverRef`, rows are rebuilt when `app.content_no` changes on `HUI_EV_ART`
  (the app increments it for every polled event), and drawing never asks the
  data layer when a prefetched entry exists.

**Measured** in the temp host harness (`hui_fake_set_delay_frames(8)` after
clearing the fake art cache and `ui2_cover_cache_reset()`):

| Screen | Before art (frames) | After art | Pixel check |
|---|---|---|---|
| Albums row 0/1 | 8 frames default `cover_64` | 24 frames real, stable | default cols 0..62 match `cover_64` exact; col 63 is the 14 % black edge |
| Artists row 0 | 8 frames default `cover_64` | 24 frames real | same (bar shadow y32..37 excluded) |
| Album Artists row 0 | 8 frames default `cover_64` | 24 frames real | same |
| Album page header 16,50 | 8 frames default `cover_120` | 34 frames real | full 120×120 exact |
| Album page opened `art=0` | 8 frames default `cover_120` | 44 frames real | metadata art resolved, then upgraded |
| Albums scroll, 12 albums/200 songs, delay 8 | 10 drag frames | — | every visible cover cell filled (no white/blank square) |

With `hui_fake_set_art_unavailable(1)`, all surfaces stayed on the shipped default
record for every checked frame (no real art, no blank/other pixels). No frame in
the delayed runs classified as white/blank or mismatched the expected picture.

## 2. Pressed row kept during app push wait/slide

Contract with `ui2-r11-app` (trochia #845/#852): the app keeps the child on top
and draws the parent full for up to 80 ms until the child's first rows answer,
then slides; the library must leave the parent's `page.pressed_row` at the tapped
virtual row and let the app clear it when the push finishes/cancels.

Changes in the release tap branch (`library_update_impl`):

- `LibPriv::press_nav` records a navigation tap.
- On a row tap (`activate_virtual_row`) or button tap (`activate_button`) where
  `nav` is true and `ui2_nav_top() != &page`, the library sets
  `page.pressed_row = v` (for row taps; button taps with `v >= 0` too), sets
  `press_nav = 1`, marks dirty and returns before the trailing `!f.down` clear.
- Non-navigation taps still clear `pressed_row` immediately as before.
- On later parent updates, while `press_nav` is set the library does not clear a
  raised `pressed_row`; it only clears the flag once it observes that the app has
  set `pressed_row = -1`. A new press resets the flag. If navigation did not
  actually happen (e.g. stack full), the row is cleared normally.

**Measured** with the current `ui2_app.cpp` working tree (`ui2_app_test_*` hooks):
Music Menu tap Albums row (y 256) with delay 1..4: wait 1..4 pending frames
(mode NONE, parent drawn, `parent.pressed_row == 3`), blue row pixels differ by
11,520 px from the pre-tap parent frame, PUSH runs 17 frames with child
`list.answered` true on every frame, parent `pressed_row == 3` through the slide,
cleared to -1 after finish, final screen matches the delay-0 reference (0 diff).
Delay 5: wait 5 frames (83 ms deadline) then push with loading rows allowed.
Quick tap on Songs Shuffle row (v=0) keeps `pressed_row == 0` during the immediate
PUSH then clears; Album page Play button navigation leaves parent row -1.

## 3. Letter pop-up at both ends with the new sort

Audited `row_letter_char`, `virtual_row_letter`, `rail_update`,
`rail_apply_jump`, `page.rail_char`, `ui2_index_tile_draw` and the strip/tile
draw guards. New-sort fake data (`hui_fake_set_sort_test_tracks(1)`, 18 fixed
rows, A-Z then `#`) gives sorted Songs/Artists/Albums row 0 Aerial (`A`, Songs
virtual row 0 is Shuffle -> `S`) and last row 月光 (`#`). `bold64` contains code
35 `#` (glyph 41×47) so the tile renders it visibly.

Library-side fixes:

- `strip_shown(screen, total, pv, rail_active)` also shows the strip while a
  rail drag is active, and a new touch no longer clears `pv.force_strip`. For
  test states that force the strip on a short (<30-row) sort-test list, the
  index strip/tile now stays usable across repeated drag/tap gestures instead of
  disappearing on the first press.
- `rail_update` treats the bottom strip edge (`y >= 479`) as the last virtual
  row, so lists taller than the 448 px range (more than 448 rows) reach the real
  last row instead of `floor(447*rows/448)` falling short.

**Measured** in the temp harness with the sort-test library and states
`artists_index`, `albums_index`, `songs_index`:

- Drag strip (x 344) to top (y <= 32): `rail_char` `A` (Artists/Albums) / `S`
  (Songs Shuffle), tile drawn at 106,182 with white `A` glyph ink ~963 px.
- Drag or tap bottom (y 479): `rail_char` `#` for all three (last row 月光),
  tile drawn with `#` glyph ink ~919 px (visible white pixels inside the dark
  tile; proves the `#` glyph renders).
- Tap top (y 45): `A` (Artists/Albums) / `S` (Songs). Tap bottom: `#`.
- Existing strip rule is unchanged for normal pages: hidden unless the list has
  >= 30 rows or a test state forces it.

Sent exact test steps to `ui2-r11-hosttest` (trochia #865) and the pressed-row
contract/result to `ui2-r11-app` (#864).

## Verification

**Measured** — strict host compile (`-Wall -Wextra -Wpedantic`):

```sh
ST=app/halo/build/stage/host/app/halo/vendor
c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -fsyntax-only app/halo/port/ui/ui2_screens_library.cpp
# rc=0, 0 warnings (HOST_STRICT_OK)
```

**Measured** — strict mips compile (`zig c++`, `mips32r2+nomadd4`, static):

```sh
ST=app/halo/build/stage/mips/app/halo/vendor
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wno-unknown-pragmas -I "$ST/shim" -I "$ST/Halo/src" -I app/halo/port \
  -I app/halo/port/ui -c app/halo/port/ui/ui2_screens_library.cpp -o <tmp>/lib.o
# rc=0, 0 warnings, 312,552 B object (MIPS_STRICT_OK)
```

**Measured** — Hyperion via `third_party/remote/run nice -n10` (current tree):
`app/halo/port/build.sh all --compile-only` rc=0, 29 host + 29 mips sources;
`HIBY_CORE=1 ... build.sh all --compile-only` rc=0, 28 host + 28 mips sources
(only the pre-existing vendor `HALO_INLINE` note).

**Measured** — temporary host harness outside the repo (current app/widgets/fake/
library/draw/fonts/art2 + staged Halo + host display): **checks=117 fails=0**.
Covers: delayed/default/real/unavailable `cover_64` and `cover_120` on Albums,
Artists, Album Artists, Album page header, Album page `art=0`, scroll; sort-test
index drag/tap top and bottom with tile/glyph pixels; pressed-row retention and
push-wait/slide for delays 1..5, quick tap and button navigation; existing
library/state behavior compared where relevant. `git diff --check` clean; only
the two owned files changed by me.

**Not run by me**: full `hosttest` suite (hosttest owner updating round-11 checks;
app/library working tree was tested in the temp harness), full mips link on the
device, `HIBY_CORE=1` linked build/run, real core provider on hardware, device/
adb, on-player timing/visual. The fake provider's 18-row sort-test library is
smaller than the 30-row strip threshold, so index pop-up tests must use the
forced strip test states (`artists_index`/`albums_index`/`songs_index`) or a
>=30-row library; exact steps were sent to hosttest.
