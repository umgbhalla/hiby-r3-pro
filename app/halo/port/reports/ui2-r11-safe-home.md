# ui2-r11-safe-home — ROUND 11 S2: Home dots change at rest

Owner: `ui2-r11-safe-home` (subagent, opencode `ses_d2b8`). Date: 2027-01-02.
Base HEAD `aa6199e` plus concurrent r11 working-tree edits (not mine).
I edited only `app/halo/port/ui/ui2_screens_home.cpp` and wrote this report.
No commit/push, no device/adb/flashing, no vendor/hosttest/app/core/data edits,
no Apple art/fonts/screenshots. No GPL/LGPL code used.

## Change (observed in source)

Spec: UI2-SPEC section 8 Home pages ("let go: ... The dot changes **at the end**"),
NANO7-SPEC section 9.5 ("The dot changes **at the end**, when the page rests."),
UI2-SPEC `home_swipe_half` ("The dot changes when the page rests.").

Before: `home_draw` chose the active dot from `page.pager.page`. `home_pager_update`
calls `halo_pager_go(p, to)` on finger release, which sets `pager.page = to` while
`pager.off.x` is still animating. The dot therefore flipped on release, not at rest.

After (`app/halo/port/ui/ui2_screens_home.cpp`):

- Added `struct HomePriv { uint8_t settled_page; }` in `Ui2Page::priv` (1 byte,
  alignment matches the byte `priv` array; `ui2_priv` static checks pass).
- `home_enter` initialises `settled_page = 0` (fresh/reset Home).
- `home_update` tracks `settled_page` and updates it only when the pager is at
  rest: `!drag && !pager_frozen && fabsf(off.x - page) < 0.0015f && fabsf(off.v) < 0.02f`
  (same point where `halo_spring_run` snaps to target and zeroes velocity).
  Clamped to 0..1. `pager.page` is still used for release thresholds, tap/icon
  `resting_page` logic and app test hooks (unchanged).
- When `settled_page` changes, `home_update` damages only the dot rect
  x160..199, y459..475 (`kDotY - 2` .. `kDotY + 14`) instead of full-screen
  `app.dirty` on release. The slide damage band stays rows 32..457; the bar,
  wallpaper and dots still stand still during the slide.
- `home_draw` draws `dot_on` from `settled_page` (not `pager.page`).

```text
release            settle frames (off.x -> page)          snap/rest
pager.page: 0 -> 1 | 1   1   1   1   ...   1   1   1   1   | 1
pager.off.x: 0.33   | .4  .5  .6  .7  ... .9987 .9994 1.0 | 1.0
dot shown:  page 0  | 0   0   0   0   ...  0     0     1   | 1 (damaged at snap)
```

No spring/law change (audit top item 3 remains for owner decision). Existing
`home_1`, `home_2`, `home_swipe_half`, `home_pressed` cached/render paths unchanged.

## Tests run

All host-only; no device/adb.

1. **Strict compile, 0 warnings**
   - Host: `c++ -std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO
     -Wall -Wextra -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas -c ...`
     rc=0, 0 warnings (object 74,824 B).
   - MIPS: `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4
     -static ... -Wall -Wextra -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas -c ...`
     rc=0, 0 warnings (object 106,712 B).
   - Isolated `build.sh host --compile-only` and `build.sh mips --compile-only`
     rc=0; only pre-existing vendor `HALO_INLINE` macro warning (same as r10).
2. **Temp host harness** (copied hosttest helpers in a private temp dir, not in
   repo; 86 checks, 0 fails, 958 frames). Captured dot-region pixels per frame:
   - fresh Home dot page 0; idle 15 frames bands=0 dirty=0; damage clean.
   - slow swipe 0->1: old dot page 0 on every release frame while
     `pager.page == 1` and `off.x < 1.0`, including off=0.9987/0.9994 while the
     spring still moves; dot flips to page 1 exactly at the snap frame
     (`off.x == 1.0`); final page 1, damage clean, idle clean.
   - swipe 1->0: symmetric (old page 1 until snap, then page 0), idle/damage clean.
   - partial drag 0->~0.27 snap back to 0: dot page 0 on every frame, idle/damage clean.
   - partial drag page 1 toward 0 snapping back to 1: dot page 1 on every frame.
   - rubber drag at left edge from page 0: dot page 0 on every frame, idle/damage clean.
   - fling left 0->1: old dot during release slide, new dot at rest, idle/damage clean.
   - regrab mid-settle page 0->1 then drag right far enough to cancel back to page 0:
     dot stays page 0 on every frame (never flips while `pager.page == 1`),
     settles page 0, idle/damage clean.
   - leave Home from page 1 via tap (Favourites screen 12), `ui2_nav_home(false)`:
     page 1 and dot page 1 preserved; fresh `home` reset returns page 0 dot.
   - `home_1`/`home_2` snaps pixel-identical to references; `home_swipe_half`
     keeps page-0 dot and damage/idle clean.
3. **Existing full hosttest** (isolated temp work dir, `nice -n 10`, current
   shared tree with concurrent r11 edits): rc=0, states_rendered=195, pngs=210,
   damage checks=2174 mismatches 0/0, idle static 199 dirty 0, frames=51983,
   checks=6178 fails=0. Includes all existing Home `check_home_ui` dot checks
   (`home_1`/`home_2`/`home_swipe_half`), home tap navigation and
   `check_motion_home` drag/follow/partial/rubber/fling/regrab plus damage/idle.

## Gaps / not run

- No device/adb, no on-device timing or visual check; claims are host-model observed.
- Did not run `HIBY_CORE=1` linked build or core-mode hosttest (UI file shared,
  not required for this 1-byte state change).
- No full MIPS link (compile-only verified; `build.sh mips --compile-only` rc=0).
- Home settle spring timing (audit top item 3) intentionally untouched.
