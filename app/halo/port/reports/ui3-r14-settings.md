# Round 14 team B: Settings return-row blue fade (UI3 7.3 #1)

Role `ui3-r14-settings` (subagent). Base HEAD `60a1ebf`. Date 2027-01-02.
Owner files written:

- `app/halo/port/ui/ui2_screens_settings.cpp`
- `app/halo/port/reports/ui3-r14-settings.md` (this report)

No edits to widgets/app/art/fonts/data/hosttest/core/vendor/docs, no commit/push,
no device/adb, no Apple art/fonts/screenshots, no GPL/LGPL, no private data.
Concurrent round-14 changes by other agents in the shared tree were present
during builds/tests but not touched or claimed here.

Labels: **measured** = harness/compiler in this session; **observed** = read in
source; **not run** = not exercised.

## 1. Result

Settings pages now show the UI3 7.3 #1 / NANO7 9.4 blue return-row fade:
tapping a settings row that pushes a child page records that row on the parent;
when the parent is top again the row is full blue for the first frame, the
words are already normal black title / grey sub styles, then the blue fades
quad-out over 300 ms and stops clean. A new finger down stops the fade
immediately and clears the blue row. Toggles, switches, local dialogs, pressed
buttons and failed pushes do not record a fade. Existing settings pages and
features are preserved.

Measured: strict host + MIPS compile of `ui2_screens_settings.cpp` -> 0
warnings; local `build.sh host --compile-only` -> 30 sources rc 0 (only the
pre-existing vendor `HALO_INLINE` warning); temp host harness 554 checks 0
fails, including 62 existing settings/screens states with paused-parity and
idle checks. Visual fade PNGs at full blue and mid-fade were inspected.

## 2. Behavior and timing

```text
 row tap pushes child (rc==0 only) -> parent SState.ret_row = row
 child top / transition / pop      -> parent not updated; no fade drawn
 parent top again, first frame     -> fade_row=row, fade_t=0, fade=1.0, dirty
 next frames while top             -> fade_t += dt; blue = (1 - t/0.3)^2
 300 ms reached                    -> stop, row white, one final dirty frame
 new finger down (pressed/down)    -> stop at once, clear row, dirty
```

- **Recorded only for row taps whose `ui2_nav_push` returns 0** (helper
  `nav_row_push(page,row,screen,launch,animate)`), after the push succeeds.
  Failed pushes and non-navigation actions record nothing.
- **Retained per page slot** in `SState` (`ret_row`, `fade_row`, `fade_t`,
  `fade_active`); `state_enter` resets them. `ViewSnap`/`RowSnap` stay the
  data-only cache and are unchanged by the fade; draw reads the page state and
  band guards only, no `hui_*` calls at draw time.
- **Row drawing**: `RowSpec.sel_fade` is `-1` normally or the blue amount
  `0..1`. While fading, `draw_row_content` calls
  `ui2_row_selected(yy, fade, false)` (band-guarded) and uses `UI2_TS_ROW`
  (black) for the title and `UI2_TS_SUB_SETTINGS` (grey 666970) for the sub;
  selected/blue state text and pressed white text are bypassed for that row.
  Disabled rows never draw the fade background.
- **First frame** is full blue (`fade=1.0`); subsequent 60 Hz frames give blue
  left `1, .892, .790, .694, .605, .522, .444, .374, .309, .250, .198, .151,
  .111, .077, .049, .028, .012, .003, 0` (frames 0..18; matches quad-out over
  300 ms and the NANO7 9.4 shape with full blue at frame 0).
- **Dirty only while fading**: one dirty frame on start, one per changed fade
  frame, one final white frame; then no `ui2_app_dirty`, so idle is clean.
  `dt<=0` does not mark dirty. Paused full redraw draws the same state because
  drawing depends only on `fade_t`/state, not on frame history.
- **Finger down** (`f.pressed || f.down`) cancels the fade at once and clears
  the row; if a finger is already down on the first top frame, the fade is
  dropped rather than started.
- **No fade for non-navigation actions**: toggles/switches, `Switch Off` / Reset
  / Restart confirm dialogs, disabled rows, local choice selection, sliders,
  toggle page, Wi-Fi page actions/keyboard; buttons (EQ Presets, Scan Now,
  Time Save/Cancel) are not rows and do not record a row.

### Row ids recorded (observed in source)

- Settings top rows 0..5: Bluetooth, Wi-Fi, Sound, Screen and Sleep, Library,
  General. Row 6 (Switch Off dialog) not recorded.
- Sound rows: 0..4, 6, 7, 8, 9, 10, 11 (EQ, Digital Filter, Gain, Volume Limit,
  Balance, Replay Gain, DSD Mode, Stereo Width, Listening Sliders, Speed,
  Fade on Skip). Row 5 Gapless switch not recorded.
- Screen and Sleep rows 0..2 (Screen Off, Player Off, Sleep Timer); row 3
  Charging Light switch not recorded.
- General rows 0, 1, 6, 7, 8, 9 (USB Mode, Language, Resume, Time, About,
  Diagnostics). Rows 2..5 switches and 10/11 Reset/Restart dialogs not
  recorded.
- Listening Sliders (tone) rows 1..10 -> slider page; row 0 switch not
  recorded.
- Time page row 1 (Time Zone -> slider page); row 0 24-hour switch not
  recorded. General row 7 Time returns and fades when Time pops back
  (back, bar back, Cancel/Save).
- Bluetooth: main page Sound Quality row id 5, device list row id
  `10 + actual_index` (arrow-region detail push), detail page Sound Quality
  row id 2. Connect/disconnect/forget/scan/switch do not record.
- Wi-Fi page itself has no row-push child page; its parent Settings top row 1
  fades on return. Scanning/connect/keyboard/switch actions do not record.
- Choice / slider / confirm pages (Gain, USB Mode, local choices, etc.) are
  reached from the recorded parent rows above; their own option taps do not
  record (they do not push).

## 3. Test hook for hosttest

No test-state names were changed or added. A read-only C hook is exported from
`ui2_screens_settings.cpp` (not declared in owned headers; declare it in
hosttest):

```c
int ui2_settings_test_fade(int *row, float *fade);
```

Returns 1 while a return fade is active on the top settings-group page,
writing the row id and blue amount (0..1); returns 0 otherwise. It checks the
top page is in screens 18..37 or `UI2_SCR_TIME`. No draw/touch effect.

Suggested hosttest checks: tap a row (transitions off for isolation), pop back
with `ui2_nav_back(true)`, next frame expect active=1, row id, fade=1.0; step
frames and compare `(1 - t/0.3)^2`; after 18 frames/fade inactive and 30 idle
frames with 0 bands/0 dirty; paused `redraw` at full/mid fade equals current
frame; finger down cancels; toggles/dialogs leave hook 0. Expected visual
change is only the 300 ms return fade (existing tests that `settle()` after
taps see the white row after the fade, as before).

## 4. Tests run (host only; measured)

1. Strict host compile of the changed TU:
   `cc -std=gnu++17 -O2 -g -pthread -Wall -Wextra -Wpedantic ...` -> rc 0,
   0 warnings.
2. Strict MIPS compile of the changed TU:
   `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static
   -std=gnu++17 -O2 -g -pthread -Wall -Wextra -Wpedantic ...` -> rc 0,
   0 warnings.
3. `HIBY_BUILD_DIR=/private/tmp/ui3-r14-settings/build-host2
   app/halo/port/build.sh host --compile-only` -> rc 0, 30 sources, only
   pre-existing vendor `HALO_INLINE` warning. `git diff --check` clean.
4. Temp host harness (`/private/tmp/ui3-r14-settings/harness/harness.cpp`,
   real port + fake provider + host display, 60 Hz frame stepping): 554 checks,
   0 fails, covering:
   - fade curve and 300 ms end on Settings top row 2, Sound row 8, Screen row 0,
     General row 7, Time row 1, Tone row 1 with hook values; idle 30 frames
     clean after top row 2 and Time row 1.
   - top rows 0..5, Sound rows 0..4/6/7..11 (scrolled), Screen rows 0..2,
     General rows 1/6 and scrolled 7..9, Time row 1, Tone rows 1..5, BT main
     Sound Quality/device detail, BT detail Sound Quality: each records the
     expected row and fades full blue then ends.
   - non-navigation: Sound Gapless switch, Screen Charging Light switch,
     General Keys switch, Time 24h switch, Wi-Fi header switch, General
     disabled USB row, Settings Switch Off dialog, General Reset/Restart
     dialogs, Tone switch -> no fade, no navigation where applicable.
   - bar back from Sound to Settings top fades row 2; General -> Time -> Cancel
     fades General row 7; transitions ON: no fade during POP transition, fade
     starts only when parent becomes top.
   - fade pixels (Library row at full blue): background blue, title ink near
     black (not white), sub ink near 666970 grey; saved PNGs
     `/private/tmp/ui3-r14-settings/out/fade_top_library_full.png` and
     `fade_top_library_mid.png` inspected.
   - paused redraw parity at full blue and mid-fade (0 fb diff, fade unchanged);
     paused redraw during mid-fade; mid-fade finger down stops immediately,
     row returns white, then idle 30 frames clean.
   - 62 existing Settings/EQ/time/Bluetooth/Wi-Fi/About/Storage/Rescan states:
     paused full-redraw parity 0 diff and 20 idle frames 0 bands/0 dirty
     (diagnostics* skip idle as known live fake states; paused parity checked).
5. Visual check: full-blue and mid-fade PNGs viewed; blue row spans full width
   via `ui2_row_selected` as directed, words black and sub grey visible.

## 5. Gaps / not run

- Full repository hosttest was not run (hosttest owner updates/runs it;
  contract sent via trochia). No existing test-state names changed.
- `HIBY_CORE=1`, full MIPS link, full `build.sh all`, and device/adb were not
  run. No on-device timing/perf/colour measurement (spec cost 1.5 ms/frame
  not measured here).
- Settings cards are inset (`card_white` x4..355); calling
  `ui2_row_selected(yy, fade, false)` as directed paints the full 360 px row
  strip for the 300 ms fade (observed in saved PNG), not `card_selected_rect`.
  If the card-clipped look is preferred later, that needs a widget/card path
  decision in another owner's file.
- Push-wait cancellation is not reachable from Settings pushes today (settings
  group pages are not library pending-row pages); `nav_row_push` records only
  on `ui2_nav_push` rc 0, so the app push-wait cancel path will not create a
  fade for settings rows.
- Concurrent round-14 edits to art/widgets/now/library/data by other agents
  were present in shared build trees; this report covers only the settings
  changes and tests above.
