# ui2-r9-settings — round 9 settings module (claude #783 items 3 and 7)

Owner: `ui2-r9-settings`. Files written (only these):

- `app/halo/port/ui/ui2_screens_settings.cpp` (+1388 / -822 lines; now 4326 lines)
- `app/halo/port/reports/ui2-r9-settings.md` (this report)

No edits to `ui2_app.*`, `ui2_widgets.*`, other screen modules, hosttest, vendor,
display/system/core, build.sh, assets/ui2 or docs/ui2. No git commit/push, no
device/adb, no Apple art, no GPL/LGPL, no private/secrets opened. The working
tree had concurrent edits by other round-9 roles; I did not touch them.

Labels: **verified** = ran on this host or via Hyperion; **measured** = pixel/ink
numbers from a host render; **observed** = read in source; **not run** = not
tested on the player or not exercised with hardware-enabled caps.

## 1. Item 3 — one-line row vertical centring

- `ui2_screens_settings.cpp:357` `draw_row_content()` uses the UI2-SPEC v2
  row baseline rule unchanged: one line `+39`, two lines `+27 / +50`.
- Removed the two forced `title_dy = 27` overrides that put single-line titles
  on the empty second-line baseline:
  - Settings final card row "Switch Off": `refresh_settings_top()` at
    `:691-697` (`row_init` defaults `title_dy = 0`, no sub -> `+39`; when
    `power_err_rc != 0` the error row gets sub "Unavailable" -> two lines
    `+27/+50`; the live app error read remains in `draw_settings_top()`
    `:717-724` so the frozen modal `settings_error_off` state matches).
  - Sound "Replay Gain": `refresh_sound()` at `:918-927` (no sub -> `+39`;
    disabled -> sub note -> two lines `+27/+50`).
- Audited all cached card/settings rows (`RowSnap`, `:84-95`, default
  `title_dy = 0` in `row_init` `:200-215`): one-line rows (Switch Off, Reset
  Settings, Restart, local choices, toggles, Gain disabled, Wi-Fi networks
  without a sub) now all use `+39`; two-line rows use `+27/+50`. Cards,
  separators and hit boxes were not moved (same `card_group`, `ui2_card_draw`,
  `ui2_card_line`, `group_hit` coordinates).

## 2. Item 7 — band early-out and update-time state snapshots

Structure (all screens in this module):

```text
update/enter/event                      draw (called 30x per frame, 16-row bands)
  hui_* / halo_diag_* / snprintf  --->  ViewSnap rows + strings (cached)
  fill g_snap_tmp -> memcmp/memcpy --->  row_to_spec() copies fields only
  mark dirty only when changed          band guard -> card/text/icon/sprites
```

- Added per-page-stack-slot view snapshots `RowSnap` / `ViewSnap` plus
  `g_snaps[UI2_MAX_DEPTH+2]` and `g_snap_tmp` (`:84-198`, keyed by the same
  `Ui2Page` slot as existing `SState`; the header `Ui2Page::priv` is only
  1024 B and was not edited). `row_init/row_sub/row_flag/row_to_spec`
  (`:200-232`) build/copy rows without formatting or name resolution.
- Added one refresh routine per screen/page kind; each runs in update/enter/
  event and fills rows, formatted subs, foot notes, EQ values/pre-amp/drag
  label, slider head/value/notes, Bluetooth/Wi-Fi device/network rows and bus
  frame, rescan progress/foot, About facts, Diagnostics rows and disabled
  flags from the already-updated app snapshots:
  `refresh_settings_top:629`, `refresh_sound:819`, `refresh_sleep:1070`,
  `refresh_local_choice:1234`, `refresh_library:1307`, `refresh_general:1590`,
  `refresh_choice:1784`, `refresh_toggle:1913`, `refresh_slider:2002`,
  `refresh_eq:2277`, `refresh_confirm:2515`, `refresh_bt:2674` (and mode 2 ->
  choice), `refresh_wifi:2990`, `refresh_rescan:3209`, `refresh_about:3380`,
  `diag_row_fill:3464`, `refresh_diag:3684`.
- `refresh_view()` (`:3793-3837`) dispatches, compares the whole zero-padded
  snapshot with `memcmp` and calls `ui2_app_dirty(app)` only when something
  changed (idle static screens stay clean). Called from `state_enter`
  (`:3839`, `refresh_view` at end of enter) and at the end of `ops_update`
  (`:3902`, after input/actions so same-frame state changes draw correctly,
  including early-return paths and sliders/EQ drags/local choice). `ops_event`
  (`:4009`) also refreshes all open settings pages on SCAN, BT/WIFI list,
  SETTING, SERVICES and LIVE events, keeping parent pages fresh during
  transitions.
- Drawing never calls `hui_*`, `ui2_setting_*`, `halo_diag_format_*`,
  `snprintf`, `copy_str`, `wrap_note`, `build_about` or `choice_info`;
  a script check over every `draw*`/`ops_draw` function found none
  (**verified** source audit). Draws use only cached snapshot fields/static
  labels and static sprite-name literals.
- Band early-out: `ops_draw` returns immediately for bands inside the top bar
  (`:3945-3947`); page backgrounds use band-guarded `page_stripes_bg()` /
  `page_cloth_bg()` (`:325-329`) / guarded confirm-choice background (`:2579-2580`);
  `card_group` returns before `ui2_card_draw`/card lines when the card does not
  touch the band (`:400-419`) and calls the row fill lambda only for rows in
  band. Every `ui2_text_style`, `ui2_nine`, `ui2_button_draw`,
  `ui2_slider_draw`, `ui2_pic_draw_name` and `ui2_row_arrow` call is preceded
  by a band check (text via conservative `band_text(baseline)`, `:318-323`) —
  including row title/sub/end sprites (`draw_row_content:354-397`), brightness
  card icons/slider (`:1051-1063`), library meter/rows/buttons, choice/toggle
  feet, slider card/slider/notes, EQ card/grid/bands/labels/buttons,
  confirm-choice strip/tools/rows, BT/Wi-Fi headers/spinners/rows, rescan
  buttons/foot, About note and Diagnostics headings. EQ band drawing replicates
  the widget's exact calls/order per part (track/fill/knob) with guards so
  off-band bands do no lookups.
- Dynamic behaviour preserved: sliders and EQ drags update snapshots in the
  same update; scan progress/foot and About battery/services refresh each
  update and mark dirty on change; Diagnostics keys/LED/SD rows refresh from
  `app.diag/keys/led` and keep the existing signature dirty logic/LED restore;
  BT/Wi-Fi list events and periodic refresh update `g_bt`/`g_wifi` before the
  snapshot; local Screen Off/Player Off choices and prefs remain; disabled/
  unavailable notes and all hidden test states remain. The existing
  `power_err_rc` / `reboot_err_rc` row greying also reads the live `Ui2App`
  field in its guarded draw fill so frozen modal/error states match.

## 3. Verification

**Strict compile (verified, on this Mac):**

```text
host c++ -std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wall -Wextra -Wpedantic -Wno-unknown-pragmas ... -c ui2_screens_settings.cpp
  -> rc=0, 0 warnings, object 461,824 B
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wall -Wextra -Wpedantic -Wno-unknown-pragmas ... -c ui2_screens_settings.cpp
  -> rc=0, 0 warnings, object 591,144 B
```

(`-Wno-unknown-pragmas` only silences the 3 pre-existing vendor `Halo.h`
`#pragma GCC` warnings; no warnings from the owned file.)

**Full build via Hyperion (`third_party/remote/run`, `nice -n 10`):**

```text
HIBY_BUILD_DIR=<scratch>/hibybuild-r9-settings app/halo/port/build.sh all
  -> compiled 29 sources host, linked halo_host; compiled 29 sources mips,
     linked hibyui; rc=0 (only pre-existing vendor HALO_INLINE warning)
```

**Full hosttest via Hyperion (`nice -n 10`):**

```text
HIBY_HOSTTEST_WORK=<scratch>/hibybuild-r9-settings-ht app/halo/port/hosttest/build.sh
  -> rc=0, linked halo-hosttest
<work>/halo-hosttest <work>/out
  -> frames=45594 checks=5564 fails=0
  -> damage: checks=2144 total_shadow_mismatch=0 total_fb_mismatch=0
  -> idle: frames=12095 static_states=189 static_dirty=0
  -> includes the new "ROUND 9 row centring / update-not-draw checks"
     (Switch Off / Replay Gain centring, paused-redraw snapshot checks for
     Sound Gapless and Settings scan/storage rows) -> all passed.
```

**Temporary host harness** (`$TMPDIR/opencode/r9-settings-harness`, linked
with the current staged objects, fake data + host display, deterministic clock):

- **292 checks, 0 fails** (verified):
  - all settings-group catalogue screens 18..37 open/draw with full-redraw
    parity and idle-clean checks on static states;
  - navigation Settings/Sound/EQ/General/Language/Sleep/Storage/About/
    Diagnostics; Switch Off confirm/Cancel/error/restart states; Sound
    Replay Gain, Filter/DSD/Repeat/Language/Sleep/Gapless/Shuffle/Gain/USB;
    Balance drag/reset, Max Volume >70 confirm Cancel/Set and modals;
    EQ drag/double-tap/Presets/Flat/toggle; brightness slider; Screen Off/
    Player Off; Library Auto Scan; rescan progress update via
    `hui_fake_set_scan_status` (frame differs >50 px, parity exact); About
    scroll; Diagnostics lower/LED active/restore; BT/Wi-Fi disabled and
    keyboard;
  - **measured title ink centring**: `settings_end` Switch Off ink
    y=424..438, center 431 vs 64 px row center 432; Sound scrolled end Replay
    Gain ink y=93..111, center 102 vs row center 101. (Full hosttest checks
    passed with its <=10 px sum tolerance and no second-line ink.)
- Not exercised here: hardware-enabled Bluetooth/Wi-Fi/USB branches (fake
  provider caps remain 0, as in round 8), on-device timing, panel/anti-glare
  checks (`not run`; no adb/device used).
