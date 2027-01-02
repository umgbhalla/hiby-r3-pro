# ui2-r11-now — ROUND 11: Now Playing 312-first art flow with old cover held

Owner: `ui2-r11-now` (subagent, claude #840). Base `aa6199e` + working tree.
Files written (only these):

- `app/halo/port/ui/ui2_screens_now.cpp`
- `app/halo/port/reports/ui2-r11-now.md` — this report.

No edits to `halo_ui_data*.{h,cpp}`, `ui2_app.*`, widgets, other screen
modules, hosttest, core, vendor, display/system, `build.sh`, assets/docs, or
third_party. No commit/push, no device/adb, no Apple art/fonts/screenshots, no
GPL/LGPL, no private/secrets. Labels: **measured** = ran on this host/Hyperion;
**observed** = read in source; **not run** = not tested on the player.

## Round 11 item 3 — 312 first, cover decoded once

Changed only the Now Playing cover request flow in `ui2_screens_now.cpp`
(`ensure_np_cover` + `now_event`/`now_enter`).

### State (observed in source)

- `g_np_art`: desired art id for the current track; `g_np_disp_art`: art whose
  real RGB565 pixels/panels are actually displayed. They differ while a new
  song's cover is pending and the previous cover stays up.
- `g_np_wait_mask`/`g_np_wait_art`: px levels (1=312, 2=240, 4=360) requested
  for this art and still pending (checked with `hui_art_pending`, no `hui_art`
  call while waiting).
- Per-art 4-slot ready table populated from positive `HUI_EV_ART` values and a
  fail table populated from negative `HUI_EV_ART` values (engine art error).
- `g_np_px` + r9 backdrop panels (`g_np_title_px`, `g_np_ctrl_px`,
  `g_np_side_px`, `g_np_big_px`, soft field/tmp) are still built once and never
  read/blurred in draw; added state is a few dozen bytes (arrays unchanged).

### Exact behavior

1. **Always request 312 first.** On first need for an art, one
   `ui2_cover_get(app, art, 312)` call is made. No per-frame probe.

2. **Song/art change with old cover valid + showing.**
   - Old `g_np_px` pixels and old backdrop panels stay in place
     (`g_np_valid`/`g_np_show_cover`/`g_np_disp_art` unchanged). The title text
     refreshes with the new track; the blurred background/cover remain the old
     art.
   - If 312 returns NULL and `hui_art_pending(art, 312)` is true, record wait
     bit 312 and return immediately. **No 240 or 360 request is made** while
     the old cover can stay up; no `hui_art` call is made on later frames while
     312 is pending (each update only checks `hui_art_pending`).
   - On `HUI_EV_ART` (or pending clearing without an event) the next update
     calls `ui2_cover_get(art, 312)` once; on success it copies 312 1:1,
     computes the bg colors, rebuilds all r9 panels once, updates
     `g_np_disp_art`, and marks dirty once. Later redraws/idle frames read no
     cover art.
   - If 312 is not pending when it returns NULL (unavailable/failed), or a
     negative `HUI_EV_ART` fail arrives for the art, the 240 then 360 fallback
     runs as before (240 first; 360 only when 240 is not pending). The old cover
     stays while a fallback size is pending and is replaced when it decodes; if
     all sizes fail the old cover is dropped and the default record is shown.
     A negative fail event stops waiting on that size and lets fallback run
     instead of sticking on an art that will never arrive.

3. **Startup / first song (no old cover can stay up).** Preserved acceptable
   fallback behavior: request 312 first; if 312 is pending, request 240 as a
   placeholder so a cover can appear if 312 is slow/unavailable; never request
   360 while 240 is pending. If 240 becomes ready first it is shown (stretched
   once) and 312 stays awaited; when 312 arrives it upgrades/rebuilds once. If
   312 and 240 are due together, the 312 event is handled first and 240 is never
   fetched; the later 240 event causes no art call.

4. **No track / no art / `no_cover_forced`.** Clears real cover pixels, panels,
   displayed art, wait/ready/fail state (no stale cover); default-record panels
   are built from `cover_312`. Re-entering with the same art uses the app cover
   cache without new `hui_art` calls.

5. **Late/stale ART events.** Positive `HUI_EV_ART` records `(id, px)` in the
   ready table and sets `g_np_probe`; only the ready size (312 first) is
   fetched, once. Stale/other-art events while a level is pending make no
   `hui_art` call. Same-art track change and full redraw/idle do not re-read
   art.

6. **Queue rows / default record fallback.** Queue code was not redesigned.
   `draw_cover64` still uses `ui2_cover_get(app, art, 64)` and falls back to the
   shipped `cover_64` default-record picture when art is absent/pending; with
   delayed or unavailable art row 0 renders a full picture (4,032 non-bg px of
   the 64×64 tile), never an empty square. As before, missing 64 px queue covers
   are requested from draw per missing row/frame.

r1–10 features, test-state hooks, band early-outs, idle-clean behavior and
damage parity are unchanged.

## Verification (host; heavy hosttest on Hyperion `nice -n 10`)

- **Strict host compile** (`c++ -std=gnu++17 -O2 -g -pthread
  -DHALO_BOARD_HIBY -DHALO_R3PRO -Wall -Wextra -Wpedantic
  -Wno-unknown-pragmas -Wno-ignored-pragmas`, staged Halo/shim): **rc=0, 0
  warnings**, object 216,880 B.
- **Strict MIPS compile** (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static`, same flags): **rc=0, 0 warnings**, object
  278,156 B.
- `app/halo/port/build.sh host --compile-only`: **29 sources rc=0** (only the
  pre-existing vendor `HALO_INLINE` macro warning in build.sh's non-strict
  flags).
- **Temp host harness** (not committed) linked against the real port/layout/
  fake provider with the stock fake 312 behavior from `ui2-r11-fake` (#853):
  **150 checks, 0 fails**:
  - `delay_new_art` (54): real `hui_next()` with track info immediate then
    `hui_fake_set_delay_frames(20)`: first new-art frame did 1 art call (312),
    `pending(312)=1`, `pending(240)=0`, `pending(360)=0`; 8 waiting frames made
    0 additional calls; old cover region and side panels stayed identical; 312
    ready upgraded once (total 2 calls, cover/backdrop/top/bottom changed); a
    further full redraw/idle and page re-enter made 0 art reads; unavailable
    new art made 3 calls (312,240,360) and dropped to the default record
    (cover region equals `now_playing_no_cover`); restoring availability fetched
    312 with 1 call and showed the cover; `now_playing_no_track` cleared to the
    default record; re-enter after no track used the app cache (0 calls) and
    restored the cover.
  - `startup_delay` (51): fresh startup with delayed 312+240 did 2 calls
    (312 then 240) on the first update, both pending, no 360; waiting frames
    made 0 calls; 312 event fetched 312 once (total 3); cover/backdrop updated
    once; late 240 event and 30 frames made 0 reads.
  - `staged_upgrade` (24, temp fake copy with 312 due later than 240): 240
    ready first fetched 240 (3 calls, 312 still pending, cover changed), 240
    stayed through 8 waiting frames with 0 calls, 312 event upgraded to 312
    (4 calls, cover/backdrop changed), idle 0 reads.
  - `fallback_px` (7 + 7, temp fake copy failing only selected sizes): 312
    failing -> 2 calls (312 + 240), 240 cover shown, no pending 312; 312+240
    failing -> 3 calls (312 + 240 + 360), 360 cover shown, no pending 312.
  - `queue_fallback` (7): unavailable and delayed queue row 0 both show a
    non-empty 64×64 picture.
- **Existing full hosttest on Hyperion** (`third_party/remote/run nice -n 10`,
  current shared working tree): host build rc=0 (29 sources; only pre-existing
  vendor `HALO_INLINE` warning); `frames=51959 checks=6178 fails=0`;
  `damage checks=2174 mismatch 0/0`; idle `frames=13323 static_states=199
  static_dirty=0`; `states_rendered=195 pngs=210`. This exercises all round
  1–10 checks including r9 NP full-redraw/idle 0 art reads and new-art counts.

## Not run / gaps

- No device/adb; not measured on the player; no visual compare against the
  nano 7 photos.
- No full MIPS static link (strict MIPS object compile only); no HIBY_CORE=1
  link/run. Core-mode error path (negative `HUI_EV_ART`) is implemented and
  reasoned from `halo_ui_data_core.cpp` / `player_work.c`, not exercised by the
  temp harness (stock fake emits no negative art event).
- Temp harness per-size failure and staggered-312-due checks used temporary
  copies of the fake source outside the repo; repo fake only offers
  all-art-unavailable and one shared delay.
- Old-cover-wait harness note: stock `hui_fake_set_delay_frames()` also delays
  track info, and `ui2_app` reports `has_track=false` until track info arrives;
  the no-track clearing path then clears the old cover before art is known.
  The harness exercised the old-cover wait path with a real `hui_next()` where
  track info is immediate (delay 0 at `hui_next`) and art delay is set before
  the next tick, which matches the intended case (app known track/new art,
  pixels decoding).
- Queue row covers still request 64 px art from draw when missing (unchanged,
  not redesigned); only the default-record fallback was verified non-empty.
- Hosttest exact round-11 expected counts were sent to `ui2-r11-hosttest` via
  trochia; new hosttest assertions are owned by that agent.

## Round 11 audit S5 — lyrics line-change quad-out (appended)

Owner: `ui2-r11-now` (same role, claude #840 audit S5). Files written still
only `app/halo/port/ui/ui2_screens_now.cpp` + this report. No commit/push, no
device/adb; r11-312 cover flow untouched.

### Change (observed in source)

- `NowState` adds `lyrics_anim_dir` (+1 next line, -1 previous, 0 settled) and
  `lyrics_anim_u` (0..1 progress, `kLyricsAnimFrames = 10`, duration
  `kLyricsAnimSec = 10/60 = 166.7 ms`).
- Line change still starts the existing offset at `±42 px` (same signs and
  draw path as before), then `u += dt / kLyricsAnimSec` (dt<=0 completes
  immediately as before, `u` clamped to 1). Remaining offset added to the
  settled baselines is `sign * 42 * (1 - u)^2`, i.e. displacement from the old
  line is `42 * (1 - (1-u)^2)` — quad-out over the same 10 frames.
- At `u >= 1` the direction resets to 0 and `lyrics_anim_px` is set exactly
  0.0f, so the settled frame is the exact static layout; the completion frame
  is dirty once and every following frame is idle-free (no endless dirty).
- All lyric animation resets (leaving lyrics/controls tap, track change,
  opening lyrics) clear direction/progress as well. Draw/band early-outs and
  r11-312 cover state/flow are unchanged.

### Verification

- Strict host compile (same flags as above): **rc=0, 0 warnings**, object
  217,272 B.
- Strict MIPS compile (`zig c++ -target mipsel-linux-musleabihf
  -mcpu=mips32r2+nomadd4 -static`, same flags): **rc=0, 0 warnings**, object
  278,676 B. (These final object sizes supersede the earlier ones after S5.)
- `app/halo/port/build.sh host --compile-only`: 29 sources rc=0.
- Temp host harness re-run: **198 checks, 0 fails**. New `lyrics_slide`
  scenario (48 checks) on paused `now_playing_lyrics`, `hui_seek(12500)` from
  line 0 to line 1, measured lyric-region vertical shifts vs settled frame:
  - forward frames 1..10: `34 27 21 15 11 7 4 2 0 0` px (matches quad-out
    `round(42*(1-u)^2)`; linear old code would be ~`38 34 29 25 21 17 13 8 4 0`);
  - forward completion: frame 10 equals settled rest exactly; lyric-page dirty
    bands `30` for frames 1..10, then `0 0 0 0` for frames 11..14; prelude idle
    5/5 clean;
  - backward line change (line 1 -> 0): `-34 -27 -21 -15 -10 -7 -4 -2 0 0`
    px, frame 10 exact rest, postlude idle 5/5 clean.
  Cover-flow regression in the same harness all green: `delay_new_art` 54,
  `startup_delay` 51, `fallback_px` 7+7, `staged_upgrade` 24,
  `queue_fallback` 7 (all 0 fails; r11-312 counts/pixels unchanged).
- Existing full hosttest on Hyperion `nice -n 10` current shared tree:
  build rc=0 (only pre-existing vendor `HALO_INLINE` warning);
  `frames=51983 checks=6178 fails=0`; damage `2174 0/0`; idle
  `frames=13323 static_states=199 static_dirty=0`; `states_rendered=195
  pngs=210`.
- Not run: device/adb; no new hosttest assertions for the lyrics curve yet
  (hosttest role notified with measured sequence/timing).
