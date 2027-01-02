# ui2-r11-app — round 11 item 1: no blank first library page

Owner: `ui2-r11-app` (subagent). Files written (only these + this report):

- `app/halo/port/ui/ui2_app.cpp`
- `app/halo/port/ui/ui2_app.h`
- `app/halo/port/reports/ui2-r11-app.md` (this report)

`ui2_screens.h` needed no change (no new page field; the wait state lives in
`Ui2App`). No edits to `ui2_screens_library.cpp`, other screen modules,
`halo_ui_data*`, hosttest, `ui2_widgets*`, `ui2_draw*`, `ui2_art*`, fonts,
Halo/vendor, display/system/core, `build.sh`, assets/ui2 or docs/ui2. No
commit/push. No device/adb. No Apple art/fonts/screenshots, no GPL/LGPL, no
private/secrets opened.

Labels: **measured** = ran on the host build / custom harness or Hyperion;
**observed** = read in source; **not run** = not exercised here.

## 1. Behaviour implemented

Opening Songs/Artists/Albums/Album page/Folders/Playlists/etc. from a tap used
to push a child whose query list was unanswered; the first slide frame(s)
therefore showed the blank/loading child. Now an animated push into a library
query list whose rows are not ready waits for the first answer, at most 80 ms
from the tapping push, before starting the existing slide.

| Piece | Location (`ui2_app.cpp` unless noted) |
|---|---|
| Wait cap constant `kPushWaitMaxMs = 80u` | `:71` |
| Pending predicate: `group == LIBRARY && list.open && list.handle && !list.answered` | `:1136-1140` |
| Clear/normalise parent pressed row, wait cancel | `:1142-1151` |
| `ui2_nav_finish_transition` clears pending wait / parent pressed | `:1153-1177` |
| `ui2_nav_push`: defer animated pending library push, keep `trans_mode NONE`, record `push_wait_t0_ms = halo_ms()`; clear pressed row when no slide can happen | `:1220-1267` |
| `ui2_nav_pop` while waiting: drop child cleanly back to parent, no delayed slide | `:1284-1302` |
| `ui2_nav_home`, `ui2_app_set_transitions(false)`, `reset_home_state` clear wait/parent row | `:1319-1355`, `:1403-1407` |
| `push_wait` / `push_wait_t0_ms` fields | `ui2_app.h:137-142` |
| Tick pending branch: child update + group ticks run with an inert finger; new touches ignored; parent drawn | `:3183-3201` |
| Resolve wait after child update/events: rows ready or elapsed >= 80 ms -> `start_push_transition` | `:3254-3271` |
| Clear stale pressed rows on hidden pages (keeps parent only during wait/push) | `:3273-3284` |
| Draws parent full (content + bar) while waiting; `ui2_app_covers` uses shown parent | `:3308-3357` |
| Push finish clears parent pressed row (also pop finish / finish-interrupt) | `:2652-2674`, `:1153-1177` |
| Test hooks | `ui2_app.cpp:3452-3457`, `ui2_app.h:347-353` |

Contract with the library module (`ui2-r11-library`, agreed on trochia #845 /
#847 / #852): on a row/button tap that navigates, library leaves
`page.pressed_row = tapped row` on the parent (`pv.press_nav`); the app does not
clear it while the parent is the pending/kept page, draws it blue on the
pending parent and in the kept parent slice of the slide, and the app clears
`page.pressed_row` on push finish, push interrupt/new touch, pop while waiting,
home, new push, and transitions-off. The tick also clears `pressed_row` on
hidden pages after a no-slide push if a module wrote it after `ui2_nav_push`
returned. Library read the final app contract and its current
`ui2_screens_library.cpp` changes (`press_nav` flag, `pressed_row = v` on nav)
were present in the final harness and Hyperion runs.

### Timing (measured at 60 Hz host ticks, 16.667 ms/frame)

```text
tap release=0   17ms     33ms     50ms     67ms     83ms
|---------------|--------|--------|--------|--------|
delay 1         SLIDE (real rows in every slide frame)
delay 2         |--wait--| SLIDE (real rows)
delay 3         |---wait--| SLIDE (real rows)
delay 4         |----wait----| SLIDE (real rows, max wait seen 50ms)
delay 5/20      |----------wait----------| SLIDE (>=80ms deadline, loading rows allowed)
```

While `push_wait` is true, `ui2_nav_top()` is already the child, child
`enter/update/events` run (query open, `ui2_list_ensure_ready`, `sync_layout`,
cover prefetch), and `ui2_app_test_transition()` is `UI2_TRANS_NONE`; the
pending flag is separate. Touch input during the wait is fed to the child's
update with a zeroed `HaloFinger` (saved/restored) so it cannot press/scroll
the invisible child; bar and gesture input are skipped during the wait.

When the child list answers (`list.answered` set by the app event/safety-net
path and library `lib_event -> sync_layout`), the slide starts before that
frame's kept pages are rendered, so the very first `UI2_TRANS_PUSH` frame has
real rows. Duration/easing remain `0.270 s` for Home zoom and `0.300 s`
otherwise, `s = 1-(1-u)^2` for push (unchanged). At the 80 ms deadline the
unchanged slide starts even if rows are still pending (loading rows allowed).
With delay 0/ready rows `page_rows_pending()` is false after `enter()`, so the
push starts on the tap tick exactly as before (timing preserved).

No-slide and cancellation paths:

- `transitions_enabled=false`: no wait and no slide; top is the child
  immediately, parent pressed row cleared.
- `ui2_app_set_transitions(false)` while pending: wait cleared, child immediately
  top, no slide, parent pressed row cleared.
- `ui2_nav_pop` / `ui2_nav_back` while pending: child closed immediately, parent
  shown, wait and parent pressed row cleared; no timer later starts the slide.
- `ui2_nav_home` while pending: wait cleared, Home shown/cleared.
- `ui2_nav_push` while pending: old wait cancelled (old parent pressed cleared),
  new push proceeds.
- New touch during wait: ignored for the hidden child (wait continues to ready /
  deadline); hidden child `pressed_row` stays `-1` (measured).

Draw/damage/kept/idle:

- While waiting no transition is active, so the live draw path renders the
  **parent** full page + bar (`draw_page_full`) with its blue pressed row; the
  child is not drawn. `ui2_app_covers()` uses the same shown parent.
- At slide start `ensure_kept_for_transition` renders A=parent (with pressed
  row) and B=child (real rows) exactly once, then the existing push blit/bar
  path runs. After finish `trans_kept_ready=false`, parent pressed row is
  cleared, and held pages are normal. No idle dirty after settle (harness
  `idle_clean(20)` and damage parity checked after every scenario).

Covers/312 placeholder check: app cover cache is unchanged, still
`g_c312`/`g_px312` (`ui2_app.cpp:47`, `:975`); harness confirms
`ui2_cover_get(app, 1001, 312/240/360/64)` all return pixels and
`ui2_app_test_kept_bytes()==1819392` before/after. The now-playing module and
app cover cache were not altered. Library owns the row cover placeholder
(`cover_64`/`cover_120` record picture) for late art.

Test hooks added (declared in `ui2_app.h:347-353`, implemented
`ui2_app.cpp:3452-3457`, no existing hook changed):

- `int ui2_app_test_transition_pending(void)` and alias
  `int ui2_app_test_push_wait(void)` — 1 while the push is waiting for rows.
- `uint32_t ui2_app_test_transition_tap_ms(void)` — `halo_ms()` at the tapping
  push (valid while pending).
- `uint32_t ui2_app_test_transition_wait_ms(void)` — elapsed ms under the 80 ms
  cap (0 when not pending).

Hosttest contract/coordinates were sent on trochia (#851, corrected #858):
Music Menu rows (tap x=180) Now Playing y64, Playlists y128, Artists y192,
Albums y256, Songs y320, Genres y384, Folders y448; recipe for fresh tap with
delay 1..4 and deadline, inspecting pending/mode/row pixels. Final hosttest
update is owned by the hosttest role.

## 2. Verification

- **Strict host compile (measured)**: `c++ -std=gnu++17 -O2 -g -pthread
  -DHALO_BOARD_HIBY -DHALO_R3PRO -Wall -Wextra -Wpedantic -Wno-unknown-pragmas
  -Wno-ignored-pragmas` against the staged Halo tree: `ui2_app.cpp` rc=0, 0
  warnings (object 367,600 B).
- **Strict MIPS compile (measured)**: `zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static` with the same strict flags: rc=0, 0 warnings
  (object 460,212 B).
- **Compile-only all sources (measured)**: local `build.sh host --compile-only`
  and `mips --compile-only` 29+29 sources rc=0 (only the pre-existing vendor
  `HALO_INLINE` macro warning).
- **Custom host harness (measured, temporary outside repo)**: 126 checks, 0
  fails, on the current tree with library's `press_nav`/pressed-row change:
  - delay 0: push mode on tap frame, never pending, 17 slide frames, child text
    matches immediate reference, parent pressed cleared, parity/idle clean.
  - delay 1..4: pending frames 1/2/3/4, max observed `wait_ms` 0/16/33/50,
    slide starts on the next frame; all 17 slide frames child text region
    (x>=64, excluding late cover column) equals delay-0 Songs reference; parent
    kept slice equals pending parent frame; pending blue row diff 23,040 px
    (whole row); parent pressed cleared; parity/idle clean.
  - delay 20 deadline: 5 pending frames, max observed wait 66 ms, slide starts
    at 83 ms (first frame >=80 ms), loading rows allowed, settles parity/idle
    clean, parent pressed cleared.
  - new touch during wait: wait preserved, depth unchanged, hidden child
    `pressed_row==-1`, settles to Songs parity clean.
  - back/pop while waiting: pending 0, mode NONE, page Music Menu, parent
    pressed cleared, no later slide, parity/idle clean.
  - home while waiting: pending 0, page Home depth 0, no later navigation,
    parity/idle clean.
  - new push while waiting: pending 0, mode NONE, old parent pressed cleared.
  - transitions off: no wait/no slide top Songs immediately, parent pressed
    cleared, settled rows, parity clean; turning off while pending jumps to
    Songs immediately, pending 0, mode NONE, parent pressed cleared, parity/idle
    clean after 20-frame answer.
  - Home -> Playlists (library icon, delay 2): pending parent Home image exact,
    Home zoom push, settles page 10 Playlists, parity/idle clean.
  - app cover cache: `ui2_cover_get` 312/240/360/64 nonnull, kept bytes
    1,819,392 unchanged.
- **Hyperion build (measured, `nice -n 10`)**: `third_party/remote/run nice -n
  10 sh app/halo/port/build.sh all` with
  `HIBY_BUILD_DIR=/private/tmp/claude-501/s/856056528683/scratchpad/claude/hibybuild-r11-app/build`
  rc=0: 29 host sources linked `build/host/halo_host`, 29 mips sources linked
  `build/mips/hibyui`, only the vendor `HALO_INLINE` warning.
- **Hyperion custom harness (measured, `nice -n 10`)**: same harness copied to
  the mirrored scratch dir `hibybuild-r11-app/harness.cpp` and run through
  `third_party/remote/run nice -n 10 sh -c ...` against a fresh
  `build-harness` host compile: **126 checks, 0 fails**.
- **Not run by this agent**: full hosttest suite (hosttest module was being
  updated for round 11 concurrently; existing transition timing/delay-0 path
  verified in the harness and implementation keeps the original `nav_push`
  path for ready rows), `HIBY_CORE=1` build/link, `build.sh smoke`, device/adb,
  on-device frame timing, library/now cover-placeholder screenshots.

## 3. Gaps / notes

- Deadline precision is one frame: at 60 Hz the first tick with
  `(halo_ms() - push_wait_t0_ms) >= 80` is 83 ms measured; a tick with dt > 80 ms
  would start on the next frame.
- The harness compares slide child text pixels (x>=64) against the immediate
  reference and checks parent kept pixels; row cover placeholders are owned by
  the library module and were not pixel-audited here (app cache 312 slot was
  checked unchanged).
- `ui2_nav_push` for non-animated/test-state/library-only pushes does not wait;
  only animated pushes into a pending library query list do. This intentionally
  keeps existing `screen_show`/delay tests and screen-state screenshots
  unchanged.

## 4. Round 11 audit safe fixes S1 and S3 (same role, addendum)

Files changed for these two fixes: `app/halo/port/ui/ui2_app.cpp` only; no
other source files (no hosttest, other modules, header changes), no
commit/push/device. `ui2_app.h` and `ui2_screens.h` were not changed in this
addendum.

### S1 — toast hold 2 s (`ui2_app.cpp:372-376`)

`toast_start()` now sets `toast_until_ms = halo_ms() + 2000u` (was `3000u`);
comment records UI2-SPEC 8/11 (2 s hold, 6-frame / ~100 ms out fade). The
100 ms fade (`toast_anim -= dt / 0.1f`), FIFO queue (4 slots, next toast starts
when the previous fades out), immediate visibility, and `ui2_toast_reset` are
unchanged. No other code used the old 3 s constant.

Measured (custom harness, 60 Hz host frames): immediately after
`ui2_toast_push`, `toast_until_ms - halo_ms() == 2000`; overlay pixels visible
in the bottom toast region; fade begins at elapsed 2000 ms
(`toast_anim` 1 -> 0.833 -> ... -> 0); first toast replaced by queued second
toast at elapsed ~2083 ms (boundary fade tick at 2000 ms plus 5 frames of
fade), second toast runs the same 2 s hold + fade (~125 frames / 2083 ms);
after both finish, full-redraw parity diff 0 and 20 idle frames dirty 0.
Existing hosttest waits `advance_frames(210)` (3.5 s) and checks immediately
after `state_ok("toast_notice")`; both remain valid (only its comment says
"3 s toast" and can be updated; no timing change required).

### S3 — back-swipe release completion duration (`ui2_app.cpp:2624-2629`)

In `back_gesture_update` release path, replaced the 0.20 * max(...) formula with:

```cpp
const float rem = fabsf((go_back ? (float)HALO_W : 0.0f) - dx);
app.trans_dur = fminf(0.20f, fmaxf(0.05f, rem / 450.0f));
```

Release rule (`dx > HALO_W/3 || f.vx > 300 px/s`) unchanged; `draw_transition`
POP progress stays linear. 60 px remainder -> 60/450 = 0.1333 s (measured
nano release 132-137 ms); long remainders cap at 0.200 s; tiny remainders floor
at 0.05 s.

Measured (custom harness, 60 Hz host frames, Slides/Albums back swipe):
- dx=300, rem=60: `trans_start_dx == 300.0`, `trans_dur == 0.1333` (formula
  0.1333), POP advances linearly, completes in 8 transition frames
  (0.133 s), settles to Home, full-redraw parity diff 0, 20 idle frames dirty
  0.
- dx=260, rem=100: `trans_dur == 0.2000` (cap), POP completes in 13 frames
  including the release tick (12 x 16.67 ms = 0.200 s; float accumulation keeps
  the 12th tick just below 1.0), settles to Home, parity diff 0, idle dirty 0.
- Existing hosttest motion check (state screen 3, swipe 40 -> 300, release,
  settle 150 frames) remains covered: the longer 0.200 s POP finishes well
  inside its loop; partial back swipe (<1/3) and row-menu block unchanged.
  Hosttest only needs no assertion change; if it wants S3 coverage, assert
  `app.trans_dur` at release for a 60 px remainder (~0.133) and a capped case
  (~0.200) as above.

### Verification for addendum

- **Strict host compile (measured)**: same flags as section 2, `ui2_app.cpp`
  rc=0, 0 warnings (object 367,664 B).
- **Strict MIPS compile (measured)**: `zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static` same strict flags, rc=0, 0 warnings (object
  460,364 B).
- **Compile-only all sources (measured)**: local `build.sh host --compile-only`
  and `mips --compile-only` 29+29 rc=0 after the fixes (only pre-existing
  vendor `HALO_INLINE` warning).
- **Custom host harness (measured, temporary outside repo)**: extended to
  **155 checks, 0 fails**: all 126 earlier pending-push/pressed-row/cover-312
  checks still pass (delay 0 immediate push, delays 1..4 real-row slide frames,
  delay-20 80 ms deadline, touch ignored, pop/home/new-push/transitions-off
  cancel, Home->Playlists zoom, cover cache), plus the new S1 toast checks and
  S3 back-swipe 60 px/cap checks above.
- **Not run for addendum**: full hosttest suite (hosttest owner updating
  concurrently), `HIBY_CORE=1`, Hyperion re-run for this tiny addendum, device/
  adb, on-device timing.

### Hosttest notes (sent on trochia)

- S1: existing `advance_frames(210)` still passes; comment "3 s toast" can
  become "2 s toast"; `state_ok("toast_notice")` still shows immediately; the
  auto-dismiss check still sees Home after 210 frames. If adding checks, wait
  ~120 frames for first fade start (2000 ms), expect gone/second toast ~126
  frames, and queue FIFO holds.
- S3: existing back-swipe check only observes DRAG_BACK progress then
  `settle()` (150 frames) and passes; release 40->300 (dx 260) now takes
  0.200 s POP instead of ~0.056 s (12 frames vs ~4), still settles early.
  Optional exact check: after release read `ui2_app().trans_dur`:
  dx=300 (rem 60) -> ~0.1333; dx=260 (rem 100) -> 0.200; partial swipe
  (<1/3) unchanged; tally linear POP frames to completion and parity/idle.
- Pending-push contract/hooks from sections 1 unchanged.
