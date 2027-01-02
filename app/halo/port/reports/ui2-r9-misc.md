# UI2 round 9 misc: band early-out and cached cover (claude #783 item 7)

Owner: `ui2-r9-misc`. Files touched (only these):

- `app/halo/port/ui/ui2_screens_misc.cpp`
- `app/halo/port/reports/ui2-r9-misc.md`

No edits to `ui2_app.*`, `ui2_screens.h`, `ui2_widgets.*`, `ui2_draw.*`,
other screen modules, hosttest, vendor Halo, display/system/core/build.sh/assets/docs,
or data files. No git commit/push, no device/adb. No Apple art/fonts, no GPL/LGPL.

Labels: **measured** = ran on the Mac/host; **observed** = read in source/spec;
**not run** = not tested on the player.

## What changed in `ui2_screens_misc.cpp`

### Band helpers (observed in source, measured by harness)

- `band_hits_y(y0, y1)` (`ui2_screens_misc.cpp:32`) checks the inclusive screen
  y range against the current Halo band `[hb.y, hb.y + hb.rows - 1]`.
- `band_hits_text(baseline, ascent, line)` (`:39`) uses the fixed font metrics
  from `ui2_fonts.h` (no font lookup) with the same margins as the widget text
  band test (`top - 4 .. top + line + 8`). Every text call, and the percent /
  scan-count formatting that feeds it, is now guarded before `snprintf`,
  `format_count`, `ui2_font`/glyph lookup or layout.

### Per-screen draw guards

- `charging_draw` (`:103`): `charge_empty` y 84..339 (`:108`); `charge_full`
  cut-out dest y `cut_y..299` (`:115`); liquid surface line y
  `cut_y..cut_y+1` (`:120`, chord math only when that band hits); percent
  string formatting and `%d %%` text at baseline 242 only in its text band
  (`:131`); "Charging" (`:136`) and "Music keeps playing" (`:138`). Full-screen
  `full_bg()` wallpaper still draws in every band (`:107`), as it must.
- `battery_empty_draw` (`:156`): `charge_empty` (`:158`), "Empty" (`:159`),
  "Switching off" (`:161`), "Your place in the song is kept" (`:163`).
- `empty_library_draw` (`:246`): early-returns for bands above y 32 (bar
  content; the app draws the bar separately) at `:247`, then guards
  `page_empty` (whole remaining band), `press_note` y 58..261 (`:250`), the
  three text lines (`:251`/`:253`/`:255`), and the `Scan Now` button rect
  y 392..439 before `ui2_button_draw` (`:257`).
- `empty_scanning_draw` (`:294`): same top early-out (`:295`); `press_note`
  (`:298`); "Scanning" (`:299`); `format_count` + singular/plural `snprintf` +
  count line only in its text band (`:301`); meter and `meter_fill` 9-slices
  y 352..367 plus `scan_fill_width` only in the meter band (`:311`); `Cancel`
  button rect y 392..439 (`:316`).
- `empty_no_card_draw` (`:320`): top early-out (`:321`); `press_card`
  y 74..249 (`:323`); the three text lines (`:324`/`:326`/`:328`).
- `lock_draw` (`:373`): clock text band (`:378`); `cover_shadow` rect
  y 114..381 (`:384`); cover rect y 128..367 (`:385`); title/artist/swipe text
  bands (`:400`/`:406`/`:410`); battery picture y 8..23 (`:413`).
  `full_bg()` still draws in every band (`:376`).

No `hui_get_*`, `hui_scan_status`, `hui_art` or other data call remains in any
misc draw path. Charging/battery draws read the app-cached `diag`/`services`
snapshots; scanning draw reads the cached `app.scan`; lock draw reads cached
page priv and `app.clock_buf`/`app.tr`.

### Lock cover cached in enter/update (observed in source, measured by harness)

- `LockPriv` (`:338`) stores art id, 240 px pixel pointer bytes, `has_px`,
  `primed`; byte arrays keep it alignment-1 for `Ui2Page::priv`'s static_assert.
- `lock_sync_cover` (`:346`) asks `ui2_cover_get(app, art, 240)` from enter/update
  (allowed: may call `hui_art` on cache miss), records the result, and calls
  `ui2_app_dirty()` only when the art or availability changes while primed.
- `lock_enter` (`:362`) resets priv and primes the cache without dirtying;
  `lock_update` (`:368`) refreshes it each tick; `kLockOps` now wires the update
  hook (`:439`). `lock_draw` only uses the cached pixels when their art matches
  `app.tr.art`, else the shipped `cover_312` default crop, exactly as before.

### Preserved behavior

- Scan progress: `empty_scanning_update` still polls `hui_get_scan_status` into
  `app.scan` and dirties on change; Scan Now/Cancel touch handlers, scan-start
  follow from `empty_library`, and test states/aliases are unchanged.
- Battery/charging values: `battery_percent` precedence (diag, services,
  fallback 78/80) and the `charge_full` cut formula
  `y = 300 - 200 * level`, crop `(0, y - 84, 256, 300 - y)` at `(52, y)`,
  chord `sqrt(100^2 - (y - 200)^2) - 2`, colour `E6FFD0` alpha 140 and the
  default lock battery bucket 80 are unchanged.
- Lock clock uses `app.clock_buf` with `"9:41"` fallback; power/any key wake and
  swipe-back remain unchanged.
- Full redraw path executes the same draw calls as before (every guard is true
  for a full-screen band), so pixel output is preserved; band draws match full
  draws exactly (measured below).

## Verification

### Strict case compiled (measured)

- Host: `c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Wno-unknown-pragmas
  -Wno-ignored-pragmas -DHALO_BOARD_HIBY -DHALO_R3PRO ... -c
  app/halo/port/ui/ui2_screens_misc.cpp`: rc=0, 0 warnings, object 16,208 B.
- MIPS: `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4
  -static -std=gnu++17 -O2 -pthread -Wall -Wextra -Wpedantic ...`: rc=0,
  0 warnings, object 108,524 B.

### Full-tree compile-only on Hyperion (`third_party/remote/run nice -n10`, measured)

- `HIBY_BUILD_DIR=/tmp/r9misc-build app/halo/port/build.sh host --compile-only`:
  rc=0, compiled 29 sources; only the pre-existing vendor `HALO_INLINE`
  redefinition warning.
- `HIBY_BUILD_DIR=/tmp/r9misc-mips app/halo/port/build.sh mips --compile-only`:
  rc=0, compiled 29 sources; same pre-existing vendor warning.
- Note: these compiled the shared working tree as it stood during round 9
  (other agents' concurrent edits present); `ui2_screens_misc.cpp` itself is
  clean under strict flags.

### Host render / behavior harness (measured)

Temporary harness `$TMPDIR/opencode/ui2-r9-misc/misc_test.cpp` (not in repo),
linked against the freshly compiled current tree host objects (with
`halo_hiby.cpp`'s `main` renamed). Result:

```text
MISC_TEST checks=69 fails=0
```

Checks covered:

- All six states (`empty_library`, `empty_scanning`, `empty_no_card`,
  `charging`, `battery_empty`, `lock`) open on the expected page, render
  >20,000 non-black pixels, and full-screen draw equals 16-row band draw with
  0 differing pixels (the full path is unchanged from round 8, so this proves
  exact output at every band).
- Band parity also for scanning running/progress states, lock with real track
  cover art (`art=1` and after switching to `art=2`) and default record cover,
  and charging at 0 %, 50 %, 100 % (plus initial 78 %).
- No `hui_art` request happens during any draw (including lock with track art);
  lock cover requests occur in enter/update. Changing `app.tr.art` while lock is
  open requests new art in update and dirties; idle update after cache settled
  leaves `app.dirty` false.
- Scan status progress (`hui_fake_set_scan_status` 1290 -> 1291) is picked up by
  `empty_scanning_update`, dirties the page, and updates `app.scan`.
- Charging page tap and any key return to the previous screen; Scan Now starts
  a scan and moves to `empty_scanning`; Cancel stops it and pops back; lock
  power key wakes; group test_state aliases work and 29..37 stay unclaimed.

Not run: device/adb, on-player timing, full hosttest suite (owned by
`ui2-r9-hosttest`, and other modules were mid-edit during this round).
