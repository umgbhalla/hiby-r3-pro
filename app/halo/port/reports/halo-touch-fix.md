# halo-touch-fix — raw-upright touch (HIBY_TOUCH_FLIP=0)

Role: `halo-touch-fix` (round 2, claude message #453). Static/host only: no device,
adb, emulator, flashing, or on-device run.

## Measured truth

- Raw GT9XX coordinates are upright (0..359 left-to-right, 0..479 top-to-bottom).
- `HIBY_TOUCH_FLIP` defaults to **0** and raw→logical passes through with clamping
  only; no `359-x` / `479-y` transform in the default path.
- Only the pixels are rotated 180° on the way to the framebuffer.
- The optional `359-x` / `479-y` flip is opt-in legacy/debug only
  (`-DHIBY_TOUCH_FLIP=1` or `halo_input_set_touch_flip(1)`).

Evidence: owner confirmation on device via claude (#453),
`docs/design/MEASURED-DISPLAY.md` "Touch direction", `docs/re/k13-touch.md` §1.6/§7.

## Edits

- `app/halo/port/halo_input.h`: fixed the `halo_input_set_touch_flip` comment to
  describe default 0 = raw upright pass-through and flip 1 = opt-in legacy/debug.
- `app/halo/port/halo_input.cpp`: fixed the header comment to remove the stale
  "flip matches the rotated framebuffer" claim; code already had
  `HIBY_TOUCH_FLIP 0` and raw pass-through. No behavior change.
- `docs/halo-port/PORT-SPEC.md`: updated the TL;DR touch row, §3.4 pseudo-code
  and transform derivation, Phase 2 checklist, and §6 open questions (removed the
  resolved touch-orientation item, renumbered the rest, fixed §8→§6 refs).
- `app/halo/port/reports/halo-input.md`: updated §1, §2 diagram/note, §5.3 host
  test expectations, and §6 device checklist to raw-upright truth; removed the
  resolved open-question reference; updated host test count to 204.
- Temporary host harness (`.../T/opencode/halo-input-test/halo_input_test.cpp`,
  not committed): changed reset default to flip 0, all raw touch expectations to
  upright coordinates, corners `0,0→0,0` / `359,479→359,479`, out-of-range clamp
  to `359,479`, and added an explicit opt-in flip-on/off check.

## Verification

- Host test recompiled against updated `halo_input.cpp`:
  `halo_input host tests: 204 checks, 0 failures`.
- No committed host/input tests existed in the repo; no other repo files touched.
- Compile-only / docs checks; not run on device (per hard constraints).
