# ui2-r9-app — round 9 app/widgets fixes (claude #783)

Owner: `ui2-r9-app` (subagent). Files changed (only these + this report):

- `app/halo/port/ui/ui2_app.cpp`
- `app/halo/port/ui/ui2_app.h`
- `app/halo/port/ui/ui2_widgets.cpp`

No edits to screen modules, `ui2_draw.*`, `ui2_art*`, fonts, hosttest, Halo/vendor,
display/system/core, `build.sh`, assets, docs, or other agents' report files. No
commit/push. No device/adb/emulator. No Apple art/fonts, no GPL/LGPL.

Labels: **measured** = ran on the host build/frame driver on this Mac;
**observed** = read in source; **not run** = not exercised on the player.

## 1. Top bar play sign while paused (#783 item 5)

Observed: `ui2_art2` ships `stat_play_light/dark` and no pause status sprite.
`UI2-SPEC.md` v2 section 6 explicitly lists pause status signs as not shipped
(`mock.py: NOT_SHIPPED stat_(wifi|pause)_`). So the requested "pause sign if an
asset exists, otherwise nothing" resolves to **nothing when paused**.

- `ui2_app.cpp:1868` `bar_shows_play(app, flags)` = has track, not
  `UI2_BARF_NO_PLAY`, and playback state `HUI_ENG_PLAYING` or
  `HUI_ENG_LOADING`. Paused/stopped hide the sign.
- `ui2_app.cpp:1873` `ui2_bar_draw` uses it for `s.show_play`; the widget sign
  layout (`ui2_widgets.cpp:689`) only reserves/decrements x when a sign is
  actually drawn, so removing play leaves bolt/bluetooth packed at 304/286/268
  with no gap.
- `ui2_app.cpp:2329` `bar_input` uses the same predicate for the play touch
  zone. With no play sign the right-hand area (x 280..359) is title zone (tap
  title action / hold 0.5 s Home), matching the bar touch rule "a missing sign
  leaves no gap"; while playing x 280..359 still pushes Now Playing. Light and
  dark bars use their `stat_play_*` sprite through the unchanged widget path.
- Measured (`r9test`, 23 custom checks, 0 fails): on screen 18 playing,
  `stat_play_light` ink present and tap(320,20) -> Now Playing (17); after
  `hui_pause()` no play-sign sprite pixels remain and tap(320,20) stays on 18;
  paused bar back (30,20) still returns Home.

## 2. Search page: live results while typing + top bar (#783 item 2)

### Keyboard is an overlay, not a page freeze

- `ui2_app.cpp:3014-3091` tick: only confirm/battery dialogs are hard modal
  (`hard_modal`). When `app.kb_open` is true the current page `ops->update` and
  all `ui2_group_*_tick` still run every frame, so the library's text-change
  poll in `ui2_screens_library.cpp` opens/reopens and answers the search list
  live. Confirm/battery still freeze page/bar input as before.
- `ui2_app.cpp:739-761` `ui2_keyboard_open/close` mark `app.dirty`; `kb_activate`
  (`:2208`) marks dirty on every key/shift/symbol/erase/space/Done/Cancel and
  writes `app.kb_text` immediately. `ui2_keyboard_text()`/`ui2_keyboard_is_open()`
  remain the API; no new callback needed. Already sent contract/API note to
  `ui2-r9-library` (trochia #790).
- Touch routing (`ui2_app.cpp:2443-2489`): keyboard claims only its own regions:
  y 44..83 header (Cancel/field), y >= 276 keyboard body, and on non-Search pages
  the blank y 84..276 area. Top bar y 0..43 stays app bar zones. On the Search
  screen result rows y 84..275 are passed to the page (`owner == nullptr`), so
  row taps work and dragging results still calls `ui2_keyboard_close` through
  library's existing drag-hide path. `kb_at_tick_start` also suppresses a back
  swipe on the frame a drag dismissed the keyboard.
- Cancel key closes the keyboard, then library's existing
  `kb_was_open && !kb_done_fired` path pops once. When the keyboard was open the
  tick runs page update before `bar_input` (`:3050-3068`) so a bar-back pop
  closes the keyboard (`ui2_nav_pop` `:1237`) and cannot cause a second pop.
  `ui2_nav_push` (`:1187`) and `ui2_nav_home` (`:1260`) also close the keyboard.
  Back swipe / Previous-hold stay suppressed while the keyboard is open.
- Drawing (`ui2_app.cpp:2255-2322` `draw_keyboard`): the overlay no longer fills
  y 0..31 or the Search results area. It fills white only for non-Search pages
  from y 32, draws header y 32..83, and the keyboard gradient/keys y 276..479;
  each region is band-gated. Search results y 84..275 remain visible under the
  keyboard.
- Top bar: Search is a light bar page (`bar_flags_impl` default 0) so
  `ui2_bar_draw` draws `bar_light` 360x32, back sign, title, battery/signs and
  `bar_shadow` at y 32..37. `ui2_app.cpp:3142-3145` draws the keyboard then
  re-draws the page bar (unless a dim dialog page is showing), so the keyboard
  header strip starting at y 32 cannot cover the bar or its 6 px shadow.
- Measured (`r9test`): Search bar pixels equal `bar_light` at (2,2) and
  (357,29), back-sign ink present, shadow pixel (0,32) equals `bar_shadow`
  composited over `strip_tool`; typing `h a r` leaves keyboard open,
  `page.list.answered && count > 0` and bright result rows in y 90..170;
  dragging results hides the keyboard and stays on Search (14); bar back and
  title hold while keyboard open return Home with keyboard closed; title tap
  stays on Search with keyboard open; Search Results bar pixels also match
  `bar_light`.

## 3. Band early-out + update-only state reads in app/widgets (#783 item 7)

### App draw paths (`ui2_app.cpp`)

- `:182-188` `band_top/band_bottom/band_hits_y` helpers.
- `fallback_draw` (`:1113`) fills black then returns before font/name/snprintf
  when y 190..265 is outside the band.
- `ui2_bar_draw` (`:1873`) early-outs outside y 0..37 before flags/state/name.
- `draw_toast_overlay` (`:1967`) returns outside y 388..467 before font lookup,
  string copy/wrap and all `ui2_text_style_width` layout loops.
- `draw_volume_overlay` (`:2052`) returns outside the 196x196 panel y 142..337.
- `draw_dialog_box` (`:2072`), `draw_confirm_dialog` (`:2115`),
  `draw_battery_low` (`:2147`) return outside their dialog box y range before
  msg formatting (confirm error `snprintf`, battery percent `snprintf`), lookups,
  9-slices or text.
- `draw_keyboard` (`:2255`) band-gates header y 32..83, key rows and bottom row;
  non-search white fill is clipped by `ui2_fill`.
- No state queries in draw: removed `hui_setting_get(HUI_SET_BT_ON)` from
  `ui2_bar_draw`. `Ui2App::bt_setting_on` (`ui2_app.h:58`) is read once in tick
  (`:2934`) and init (`:2750`); battery bucket hysteresis now updates in tick
  (`:2939`) from the diagnostic snapshot instead of mutating in draw. Grep of
  `ui2_app.cpp` draw range shows no `hui_get_storage`/`hui_setting_get`/
  `hui_get_*`/`halo_diag_*` reads (the only `hui_power_off/reboot` call is the
  input-side confirm action; `hui_init` is init).

### Widget draw paths (`ui2_widgets.cpp`)

Every composite draw helper now returns before name lookup / snprintf / text
layout when its vertical range misses `hb.y..hb.y+hb.rows-1`:

- `:138` crop (exact rect), `:154/:162` named picture (coarse geometric reject
  below/right of band and >512 px above; generic helper has no size argument),
  `:172` `ui2_icon_pressed` (140x140), `:273` `ui2_nine_pic`, `:316`
  `ui2_nine_a`, `:331` `ui2_tile_pic` (also x clip), `:672/:683` battery
  (28x16), `:689` bar (0..31), `:726` bar shadow (y..y+5).
- `:744/:754/:786/:791` row white/selected/arrow/row-draw (64 px), `:808-840`
  card rect/draw/selected/separator/card line.
- `:864/:886/:898/:909/:915` button, tool button, field, key, switch (62x36).
- `:963` slider (track + knob y span computed first), `:1029` EQ band
  (track/knob/fill span), `:1044` EQ grid (well y 116..407).
- `:1061` kept page, `:1104` dialog (dim kept page still drawn first; box
  early-outs after), `:1172` toast (y..y+79 before `toast_layout` text
  measurement), `:1193` volume panel, `:1210/:1229/:1236` index strip/tile/
  scroll thumb, `:1242/:1247` cover shadows.

Notes:
- Text leaf `draw_text_style_impl` keeps its existing behavior needed by the
  round-8 widget exact checks (it returns the drawn/ellipsis width even from a
  band call that misses the line, and only skips glyph drawing); composite
  helpers now avoid calling it outside their band.
- `ui2_pic_draw_name(_a)` cannot know a sprite's height without the name lookup;
  it still rejects calls already below/right of the band and far above, and all
  fixed-geometry callers above reject before calling it.
- Widgets include no data/query headers and make no state calls.

## 4. Verification

- **Strict host compile** (`c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic
  -DHALO_BOARD_HIBY -DHALO_R3PRO`, staged Halo headers): `ui2_app.cpp` and
  `ui2_widgets.cpp` rc=0, 0 warnings (measured).
- **Strict MIPS compile** (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static` same flags): both files rc=0, 0 warnings
  (measured).
- **Hosttest build locally** (`HIBY_HOSTTEST_WORK=$TMPDIR/ui2-r9-app/ht
  app/halo/port/hosttest/build.sh`, all 29 host sources): rc=0 (measured).
- **Hosttest full run** on the working tree at that time: 5120 checks, 15
  failures — all in concurrent `ui2_screens_settings.cpp` Sound/General checks
  (Sound rows -> cur=18, Gapless switch, Settings nav) while that module was
  being edited by `ui2-r9-settings`; no failures in app/widgets/search/bar/home
  or exact widget/damage checks. `damage: checks=1926 0/0 mismatches`,
  `idle: 169 static_states static_dirty=0`, 198 PNGs (measured; not a clean
  whole-tree pass because of the concurrent module edits).
- **Custom host harness** (`$TMPDIR/ui2-r9-app/r9test.cpp`, temporary outside
  repo, linked against the same host objects and fake provider): **23 checks,
  0 failures** covering play/pause sign and play-zone behavior, Search bar/shadow
  pixels with keyboard open, live search list/rows while typing, result drag
  hides keyboard without leaving Search, keyboard Cancel/back/title zones,
  title hold Home, and Search Results bar pixels (measured).
- **Hyperion build** via `third_party/remote/run nice -n 10` with
  `HIBY_BUILD_DIR=/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-r9-app`:
  `sh app/halo/port/build.sh all` rc=0, 29 host + 29 mips sources linked, only
  the pre-existing vendor `HALO_INLINE` macro warning (measured on Hyperion).
  `HIBY_CORE=1` was not run by this agent.

Not run: device/adb, on-device frame timing, audio, core-mode build.
