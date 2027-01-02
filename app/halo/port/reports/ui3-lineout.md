# ui3-lineout — Line Out row on the 3.5 mm jack and warning dialog

Owner: `ui3-lineout-now` (main checkout, HEAD `14d0bb6` + working tree; Claude #1160).
Files changed by me:

- `app/halo/port/ui/ui2_screens_now.cpp`
- `app/halo/port/ui/halo_ui_data_fake.cpp`
- this report

No edits to `ui2_widgets.*`, `ui2_app.*`, `halo_ui_data.h/core.cpp`, `app/core`, hosttest,
art, docs, vendor, or other agents' files. No commit, push, device, adb or USB.

## 1. Contract

### Output sheet rows

`out_build_options()` (source) now adds `Line Out` when

```c
jacks & (HUI_JACK_HEADSET | HUI_JACK_LINEOUT)
```

Old dedicated `HUI_JACK_LINEOUT` bit compatibility is kept. Row order is unchanged:

```text
Headphones (always)
Balanced 2.5 mm   if HUI_JACK_BALANCED
Line Out          if HUI_JACK_HEADSET or HUI_JACK_LINEOUT (new: headset bit)
S/PDIF            if HUI_JACK_SPDIF
USB DAC           if HUI_JACK_USB_DAC
Bluetooth row     connected device name, or navigation row when BT is on/not connected
```

On this player (only 3.5 mm headset and balanced jacks), plugging the 3.5 mm jack sets
`HUI_JACK_HEADSET`, so `Line Out` now appears below `Headphones` (and below `Balanced 2.5 mm`
when the balanced jack is also in).

### Line Out row tap: warning dialog first

Tapping a **non-current** `Line Out` row while not working no longer calls `hui_output`
immediately. `NowState` gains:

- `bool out_confirm_open` — warning dialog is over the output sheet
- `int out_confirm_arm` — `0` none, `1` Cancel, `2` Use Line Out

Both are cleared in `out_reset_transient()` and explicitly in `out_sheet_open()`, so a
reopened/navigated sheet never resurrects the dialog. Current-row tap still closes the sheet
with no `hui_output` (including when the current output is Line Out). Cancel/outside output
sheet close behavior is unchanged when the dialog is not open.

- **Cancel** (tap): closes the dialog only. Output status/wanted/port/error, `app.pb.port`,
  tick and sheet stay exactly as they were; no `hui_output`, no toast, no dialog reopen.
  Sheet remains open on the old tick.
- **Use Line Out** (tap): closes the dialog (`out_confirm_open = false`) and enters the
  existing real switch flow through the new helper `out_start_switch()`:
  `hui_output(HUI_PORT_LINEOUT)`, WORKING busy spinner on the pending row, 5 s timeout,
  immediate/event failure reason/toast on the old tick, `DONE`/`PORT` close + refresh/tick
  update. The dialog never reopens after success or failure. Line Out pause / no auto-resume
  behavior is unchanged (fake/core semantics).
- **Modal touch**: while the dialog is open, every press is claimed by the page
  (`np_output_touch` early branch). Only the two dialog button touch rects arm an action;
  anywhere else — above/below/side of the dialog, dialog body, sheet Cancel/outside, app bar
  (including back/title/play) — is a no-op and cannot close the sheet or change pages.
  Release of a non-tap drag clears the arm and marks dirty; idle clean once settled.

### Dialog drawing and geometry

Matches the existing app dialog look (`dialog` 9-slice, `UI2_TS_DIALOG` / `UI2_TS_DIALOG_S`,
`ui2_button_draw` sprites with `UI2_TS_BUTTON`):

| Element | Geometry | Details |
|---|---|---|
| veil | 0,0 360x480 | `ui2_fill_alpha(0,0,359,479, 0x000000, 153)` over the output sheet; the app bar is separately dimmed by the existing output sheet bar hook |
| dialog | x22 y141 316x200 | `dialog` 9-slice (`ui2_nine`) |
| title | x180 baseline 205 | `"Line Out"`, `UI2_TS_DIALOG`, max 256 (measured width 78) |
| line 1 | x180 baseline 230 | `"Full volume, for amplifiers only."`, `UI2_TS_DIALOG_S`, max 256 (measured width 220) |
| line 2 | x180 baseline 249 | `"Take earphones off first."`, `UI2_TS_DIALOG_S`, max 256 (measured width 170) |
| Cancel button | x46 y269 130x48 | `UI2_BTN_NAVY`, label `"Cancel"` baseline 298 `UI2_TS_BUTTON` (measured 64) |
| Use Line Out button | x184 y269 130x48 | `UI2_BTN_RED`, label `"Use Line Out"` baseline 298 `UI2_TS_BUTTON` (measured 119) |

Touch rects (via existing `ui2_dialog_button_touch()`): Cancel x38..179 y263..322 (142x60);
Use Line Out x180..321 y263..322 (142x60). The two rects meet at x180 without overlap.

Pressed look: each button sprite is drawn with `ui2_button_draw(kind, x, y, 130, nullptr,
pressed, 48, -1)`, so `pressed` is passed to the widget and `ui2_button_draw` gates the `_down`
sprite through `ui2_press_shown()` (no light before 100 ms rest, none during swipe/drag).
Because `ui2_button_draw`'s default label width is `w - 12 = 118` and `"Use Line Out"` is
119 px, the labels are drawn with `ui2_text_style(UI2_TS_BUTTON, ..., max w-8 = 122)` after the
widget sprite call; `"Cancel"` is 64 px and identical either way. Widget and header unchanged.

### Test hook

Read-only hook defined in `ui2_screens_now.cpp` (C linkage, not in a header):

```c
extern "C" int ui2_now_output_confirm(void);
```

Returns `1` while the Line Out warning dialog is open on the top Now Playing output sheet
(not queue mode), else `0`. Safe to call from hosttest/scratch code.

### Fake provider

`halo_ui_data_fake.cpp`, `complete_output_request()`, `case HUI_PORT_LINEOUT`: accepts
`g_out_jacks & (HUI_JACK_HEADSET | HUI_JACK_LINEOUT)` (mirrors core
`player.c port_jacks(PORT_LINEOUT) = JACK_HEADSET | JACK_LINEOUT` and `lineout_ok()`).
Failure still returns `HUI_ERR_STATE` / `"Not connected"`; Line Out MOVING pause semantics
(`target == LINEOUT && old != LINEOUT` pauses PLAYING/LOADING, keeps STOPPED/PAUSED, clears
live playing, no auto-resume), status/events are unchanged.

Checked no other data/core change needed: core already accepts headset|lineout through
`port_jacks`/`lineout_ok`; `choose_port` already treats `JACK_HEADSET | JACK_LINEOUT` as the
3.5 mm output group. Observation: `hui_get_caps().lineout` remains keyed only to
`HUI_JACK_LINEOUT` in both fake and core adapter; the output sheet row reads
`services.jacks`, not `caps.lineout`, so this is consistent and not changed.

## 2. Hosttest notes (hosttest itself not edited)

Existing hosttest Line Out switch tests tap the Line Out row directly
(`app/halo/port/hosttest/hosttest.cpp`: around #4/#5/#6/#8 output tests). They now need a
second tap on **Use Line Out** at (249, 293) after the row tap, plus a check that the row tap
alone leaves output IDLE and opens the dialog. `check_press_look()` can add a dialog state
(e.g. Line Out row tap) for button rest/move/swipe/no-light, and row visibility with
`HUI_JACK_HEADSET` only / `HEADSET|BALANCED`.

Suggested checks with the hook:

- `HUI_JACK_HEADSET` (no LINEOUT bit): 2 rows, top 300, Headphones/Line Out; old
  `HUI_JACK_LINEOUT` still gives 2 rows; `HUI_JACK_BALANCED` alone has no Line Out;
  `HEADSET|BALANCED` gives 3 rows top 248 order Headphones/Balanced/Line Out.
- Row tap -> `ui2_now_output_confirm() == 1`, `hui_get_output()` unchanged, no toast, sheet
  open. Cancel (111,293) -> hook 0, status/port/tick unchanged, sheet still open, no toast,
  pixel-identical to sheet before dialog.
- Use Line Out (249,293) -> hook 0, WORKING wanted LINEOUT; failure stays open old tick with
  toast and hook 0; done closes and moves tick; playback PAUSED and not resumed after 60
  frames; current-row Line Out tap closes with no dialog/no `hui_output`.
- Modal no-op points: outside dialog, sheet Cancel/outside, app bar (30,16), dialog body
  (180,160), below buttons (180,330).
- Fake direct: jacks HEADSET accepts `HUI_PORT_LINEOUT` -> DONE port LINEOUT; jacks LINEOUT
  old bit still works; jacks BALANCED alone -> FAILED `HUI_ERR_STATE` port HEADPHONES.

## 3. Checks run

All host-only in scratch `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3-lineout/`;
nothing run on the player.

- Strict host compile (`c++ -std=gnu++17 -O2 -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO
  -Wall -Wextra -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas`) for
  `ui2_screens_now.cpp` and `halo_ui_data_fake.cpp`: both rc 0, **0 warnings**.
- Strict MIPS compile (`zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4
  -static ...` same warnings): both rc 0, **0 warnings**.
- `app/halo/port/build.sh host --compile-only`: 36 sources rc 0, only the pre-existing vendor
  `HALO_INLINE` pragma warning.
- `app/halo/port/build.sh mips --compile-only`: 36 sources rc 0, same vendor warning only.
- `git diff --check`: clean.
- Scratch host harness `harness.cpp` (custom main linked with real host port objects and
  `-DHALO_HIBY_NO_MAIN` halo_hiby): **272 checks, 0 fails**, 2269 frames, 9 PNGs
  (`out/dialog_lineout.png`, `sheet_headset.png`, `sheet_balanced.png`,
  `sheet_head_balanced.png`, `sheet_head_spdif_usb.png`, `lineout_working.png`,
  `lineout_failed.png`, `lineout_timeout.png`, `lineout_current.png`). PNGs viewed:
  dialog over dimmed sheet, full `"Use Line Out"` text, failure toast/sheet old tick.
  Covered:
  - text widths/fit (title 78, lines 220/170 <=256; Cancel 64, Use Line Out 119 <=122);
  - row visibility/order/exact label ink and masks for none, HEADSET, LINEOUT, BALANCED,
    HEADSET|BALANCED, HEADSET|SPDIF|USB; card top 352/300/248/196;
  - dialog open on non-current Line Out row without `hui_output`; veil; 9-slice top strip
    source match; title/lines ink; navy/red buttons and white labels; sheet open old tick;
  - modal touches outside/dialog body/sheet controls/app bar all no-op; hook stays 1; screen
    stays 17; pixel unchanged;
  - Cancel press rule: no light first 4 frames/100 ms, rest shows pressed navy delta, move
    >4 px clears to baseline, drag release non-tap leaves dialog open, arm cleared, idle clean
    (0 bands/dirty/presents over 12 frames); Use Line Out swipe never lights/acts; rest shows
    red pressed; drag release no action; quick Cancel restores `sheet_before` pixel-exact,
    status `IDLE/OFF/HEADPHONE/0`, sheet open, old tick, no toast, idle clean;
  - paused working spinner-only dirty frames (<18/25) and cancel-during-work + late completion
    does not reopen sheet/dialog;
  - Use Line Out with HEADSET-only jack while PLAYING: WORKING wanted LINEOUT, old tick row0,
    spinner row1, dialog gone, completion DONE port LINEOUT, sheet closes, playback PAUSED
    and still PAUSED 60 frames later, current tick on Line Out row, current-row tap closes
    without dialog/no `hui_output`, idle clean;
  - failure NOENT: sheet open old tick, no spinner/tick on pending row, toast `"Not connected"`,
    hook 0 before/after, no reopen later, idle clean after cancel; 5 s timeout fires ~300
    frames, sheet open old tick, toast `"Timed out"`, hook 0; reopening sheet resets hook;
  - fake direct: HEADSET accepts LINEOUT DONE; old LINEOUT bit accepts; BALANCED alone fails
    `HUI_ERR_STATE` port HEADPHONES.

Not run: full hosttest (existing Line Out tap expectations need the hosttest update in
section 2), `HIBY_CORE=1` build/hosttest, device/adb/audio/timing, real core event path.
