# halo-motion-ui-audit — ROUND 6 motion audit and UI fixes (claude #620)

Owner: `halo-motion-ui-audit` (round-6 motion audit). Date: 2027-01-02.

Owned and written files (only these):

- `app/halo/port/ui/halo_music_ui.cpp`
- `app/halo/port/ui/halo_music_ui.h`
- `app/halo/port/reports/halo-motion-ui-audit.md`

No vendor, patch, hosttest, data, core, build.sh, assets or other agent files were
edited. No device/adb/emulator/flashing, no git commit/push. All claims below are
observed in source/host unless marked inferred or not measured.

## 1. Audit result (the #620 bug class)

Checked every rounded/int-cast motion value in `halo_music_ui.cpp`:
`floorf`/`lroundf`/`(int)` of page, pager, scroll, drag, slider, seek/volume and
overlay positions, plus title/cover/dot/row/sheet swaps.

- **Home pages**: kept the #620 fix (`halo_pager_x` in `home_layout`, line 2313;
  patch 0004 already makes `halo_pager_x` whole pixels after scaling). Page state
  stays float; only the final draw x is whole px. Per-page titles already moved
  with `dx`; icons moved with `dx`.
- **Real UI defects fixed** (sections 2):
  1. Home pager re-grab while settling jumped because vendored `halo_pager_update`
     restarts drag from integer `p.page`; touch did not interrupt the settle spring.
  2. Home rubber band at the last page was wrong in my first pass (extra `+1` in
     the denominator term); corrected to match vendored HaloPager.
  3. Home page dots switched colour abruptly at `near > 0.5`, and continuous dot
     radius/sheet/knob/scrollbar floats were quantized by Halo's item hash
     (`qf(v,16)`, `qf(alpha,512)`) but drawn at full float, leaving stale
     anti-alias edge pixels and damage mismatches after settle.
  4. List count change (library event / answer) while the finger still owned the
     list re-initialised `HaloList` with `g_start=g_ref=0`, jumping scroll to
     `finger.y` on the next update.
  5. Now Playing volume knob was quantized to integer percent (3.28 px steps);
     Settings/EQ slider knobs were quantized to step; scrub fill/knob was rounded
     before draw; entering fine scrub jumped from the coarse finger target back to
     the original playback position.
  6. Cover-tap sheet and Settings confirm sheet swapped in place with no motion.
- **Design-confirmed whole-pixel snapping kept**: list rows use one
  `lroundf(s.list.scroll)` at final draw (`page_layout`), scroll/state stays
  float; home page x uses whole px after scaling; marquee moves 30 px/s in whole
  pixels; time and percent text stay integer (UI-DESIGN-PRINCIPLES §6/§7).
- **Not changed**: list row press highlight still appears/disappears at once
  (no 150 ms fade), and track-change art/title still replaces in place (not part
  of #620 finger motions; art cache is a single 240 px slot).
- **Vendor nav observation**: push/pop/edge-back layouts are driven by vendored
  Halo nav; UI only supplies items through `halo_view_commit`. Two hosttest
  no-damage frames remain in vendor shared-axis transitions (section 5).

## 2. Fixes with locations

### Home pager motion (`halo_music_ui.cpp:2215`)

- UI-owned `home_pager_update()` replaces the vendored finger call while keeping
  the same physics: 1:1 finger, rubber beyond both ends, critical 0.1405 s spring
  (`pager_spring_k`, line ~160), 0.33 page / 0.6 page/s release thresholds.
- Touch-down during a settle freezes the page at its current offset
  (`target=off.x`, `v=0`) and marks a re-grab; drag start anchors at the current
  offset and current finger x, so there is no jump to the integer page. A
  touch-down/up without a drag resumes toward `pager.page`.
- From rest a drag follows the whole touch-down travel (`f.x0`) as before, exact
  to 0.5 px; `pager_regrab` keeps re-grabs anchored at drag start even if the
  spring finishes during the 10 px touch slop.
- Rubber bands match vendored expressions:
  `o < 0: -0.25*(1 - 1/(1 - 2o))`;
  `o > count-1: (count-1) + 0.25*(1 - 1/(1 + 2*(o-(count-1))))`.
- `home_layout` line 2313 keeps `halo_pager_x`; page dots line 2333-2334 use
  smoothed `lerp_rgb(COL_DIM, COL_TEXT, near)` (line 131) and `q16(radius)`
  (line 181) so hash and draw agree; rest values remain exactly `COL_DIM`/white.

### Moving geometry on Halo's 1/16 px hash grid (`q16`, line 181)

Patch 0004 snaps only item `x/y` in `halo_item_commit`; `r`, `w/h`, `alpha` are
hashed at 1/16 px (1/512 alpha) but drawn from full floats. Quantized in UI so
the last sub-hash step cannot leave stale pixels:

- home dot radius (`2333`), scrollbar thumb y/h (`2830`), confirm sheet slide dy
  (`2947`), cover sheet slide dy (`3664`), volume knob x/fill (`3705`), slider
  knob/fill and bipolar x (`1811-1820`), scrub fill/knob (`3807`), and the motion
  hooks for progress_x/volume_x (`4645`, `4660`).

### List continuity on count change (`page_list_set_count`, line 1969)

If `halo_finger.down && halo_finger.owner == &s.list`, re-init preserves scroll
and restores drag/rubber coordinates (`g_start` using `rubber_inv`, line 172,
`g_ref = finger.y`, clears fling/back). Otherwise old behaviour (preserve
clamped scroll, stop fling). No jump on library/queue count updates while held.

### Continuous volume / slider / seek (`halo_music_ui.cpp`)

- Now Playing sheet volume: `np_vol_from_x` (3262) stores continuous
  `np_vol_frac` clamped to `max_volume_frac()` (line 125, from
  `HUI_SET_VOLUME_MAX`); `np_vol_show` (3500-3510) follows the finger and settles
  in 80 ms to the integer engine volume, so release never snaps >1.3 px. Knob/fill
  draw at line 3705 uses the continuous fraction. Default Max volume 70% stops
  the knob at 70% instead of showing a clamped-away value.
- Settings/EQ slider rows: `build_row_items` (1799-1800) uses `s.slider_frac`
  while dragging; `page_slider_from_x` (2380) stores the continuous finger
  fraction, with the volume row (-2) clamped to `max_volume_frac()`. Value text
  and actions still snap to the setting step.
- Seek bar: while scrubbing `np_layout` (3807) draws continuous quantized fill and
  knob; fine-scrub activation (3468) anchors `np_scrub_base` at the current coarse
  target minus the existing quarter-scale x delta, so crossing 40 px downward
  never jumps; release seeks as before.

### Sheet motion (`anim_step` line 142, `anim_ease` line 155)

- Cover-tap sheet: `strip_anim` 0..1, 180 ms time-based ease, 24 px vertical slide
  (dy quantized), starts on the tap release frame, closes on outside tap / auto
  hide / progress press; input still uses `strip_open`. Layout line 3662, draw
  condition line 3835. Named state `now_playing_strip` sets `strip_anim=1` so
  settled geometry/reference pixels are unchanged.
- Settings Switch off / Restart confirm: `confirm_anim` 0..1, 180 ms, 24 px slide
  (`add_confirm_sheet` 2942, update 2727, layout 3078); Cancel/back/outside/confirm
  close reasons unchanged. Named confirm states set `confirm_anim=1`.
- Both settle to exact final positions and produce zero damage mismatch vs fresh
  redraw in host checks.

### Motion test hooks (`halo_music_ui.h:96-127`, `halo_music_ui.cpp:4582+`)

Added plain-C inspection hooks (not drawn, no state changes, safe in production):
`halo_music_ui_test_pager_offset/page/dragging/pager_x`,
`list_scroll/list_fling_v/list_flinging/list_owned`,
`scrub_ms/scrubbing/progress_x`, `volume_frac/volume_x/volume_dragging`,
`sheet_amount/confirm_amount`, `slider_frac/slider_row`.
`halo_motion_hosttest` was sent the exact names/semantics and uses them as
cross-checks; all round-5 states/features/hooks remain intact.

## 3. Verification

### Strict syntax (local, nice -n 10)

```text
$ c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Wno-unknown-pragmas \
    -DHALO_BOARD_HIBY -DHALO_R3PRO -I staged/shim -I staged/Halo/src \
    -I app/halo/port/host -I app/halo/port -I app/halo/port/ui \
    -I app/halo/port/assets -fsyntax-only app/halo/port/ui/halo_music_ui.cpp
halo_music_ui.cpp:223: warning: unused function 'char_section' [-Wunused-function]
SYNTAX_RC=0
```

Only the pre-existing `char_section` warning.

### Required builds (Hyperion `third_party/remote/run`, nice -n 10)

```text
$ third_party/remote/run sh app/halo/port/build.sh all
  patch 0001..0004 applied
  only pre-existing HALO_INLINE macro warning from vendor halo_draw.cpp
build.sh: compiled 14 sources for host
build.sh: linked .../app/halo/build/host/halo_host
build.sh: compiled 14 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
DEFAULT_RC=0
```

```text
$ nice -n 10 env HIBY_CORE=1 CORE_OUT=.../corewf/claude-hyp third_party/remote/run sh app/halo/port/build.sh all
  patch 0001..0004 applied
  only pre-existing HALO_INLINE macro warning
build.sh: compiled 13 sources for host
build.sh: linked .../app/halo/build/host/halo_host
build.sh: compiled 13 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
CORE_RC=0
```

No warnings/errors from `ui/halo_music_ui.cpp` on host or mips in either build.
`HIBY_CORE=1` used the existing core library in `$S/corewf/claude-hyp`; `app/core`
was not modified.

### Host motion tests (halo-motion-hosttest, current tree)

Built/run on Hyperion with work dir
`$S/hibybuild-motion-ui-audit` and current hosttest (03:12 local):
`states_rendered=98`, `damage: checks=1771 total_shadow_mismatch=0
total_fb_mismatch=0`, `frames=51574 checks=2755 fails=0` (all 22 motion
scenarios pass, including nav push/pop/edge-back). All motion scenarios:

```text
motion home_slow_0to1    max_err=0.50px max_step=5.0  both_icon_frames=23 mid_off=0.500 final_diff=0
motion home_slow_1to0    max_err=0.50px max_step=5.0  both_icon_frames=23 mid_off=0.500 final_diff=0
motion home_flick_*      max_err=0.50px max_step=25.0 final_diff=0
motion home_release20_*  max_err=0.33px max_step=4.0  final_diff=0
motion home_release50_*  max_err=0.50px max_step=5.0  both_icon_frames=16 mid_off=0.500 final_diff=0
motion home_rubber_first max_err=0.32px max_step=4.0  final_diff=0
motion home_rubber_last  max_err=0.32px max_step=4.0  final_diff=0
motion home_regrab      dragstart_jump=0.0px max_frame_jump=48.0px pixel_err=0.50px follow_err=0.52px
motion list_drag         max_err=0.50px zero=0 nonmono=0 hook_bad=0 touch_jump=0 dragstart_jump=0 post_move=0
motion list_fling        max_err=0.50px max_fling_err=1.00px zero=0 track_bad=0
motion list_regrab       max_err=0.91px max_fling_err=0.83px zero=0 track_bad=0
motion sheet_open        anim_frames=15 max_top_err=0.69 max_knob_err=0.81 bad_top=0
motion sheet_control     press_px=0->1637 shuffle=0->1
motion sheet_volume      max_err=1.00px max_hook_err=1.00px vol=89 final_knob=299 release_jump=0
motion seek_drag         max_err=1.00px max_hook_err=1.00px pos=172244 exp=172244
motion settings_volume   max_err=1.00px max_hook_err=0.00px vol=81 final_knob=281 release_jump=0
```

The existing 2498-check suite and all round-5 checks still pass (2755 total
checks include the new motion checks).

Temporary local harness (outside repo, linked against staged host objects) also
checked hooks/pixel behavior: home drag/regrab monotonic, list drag/fling/regrab
`maxjump=0`, sheet open/close amount monotonic, confirm sheet amount monotonic,
continuous volume/slider/scrub geometry matches finger within the 5 ms finger
lookback (`~1.2-1.5 px` at 240-300 px/s), fine-scrub transition no jump
(`150.00 -> 150.00`), and `damage_check` shadow/fb 0/0 after each settle.

## 4. Vendor/nav notes (not edited)

During the run, hosttest motion-nav initially flagged `nav_pop` (one frame with
zero damage near the transition tail) and `nav_back_drag` (one low-fade frame +
one red-tracker miss at very low alpha). Analysis: these are vendored
`halo_nav.cpp` shared-axis whole-pixel/alpha hash quantization effects, not UI
layouts (UI only supplies items through `halo_view_commit`). `halo-motion-hosttest`
confirmed and adjusted the test false positives (ease max step, tail alpha
sub-quantisation, low-alpha red tracker threshold); all nav motion checks now
pass with max error <=1 px and final_diff=0. No vendor or patch file was
modified by this role.

## 5. Not done / handoff

- Not run on the device, adb, emulator or flashing; host/static evidence only.
- `hosttest/` and `reports/halo-hosttest.md` belong to `halo-motion-hosttest` and
  were not edited; they were sent the hook list and these vendor findings.
- No git commit/push; only the three owned files above were changed.
