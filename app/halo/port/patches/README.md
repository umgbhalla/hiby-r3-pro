# Vendored Halo patches (HiBy R3 Pro port)

Owner: `halo-patchset` (assignment #3 addendum). These are unified diffs against
`app/halo/vendor/Halo/src/` as vendored in this repo. They are **never applied to the
vendored tree in place** by this role; `app/halo/port/build.sh` copies the vendor tree
to `$HIBY_BUILD_DIR/stage/...` and applies every `patches/*.patch` there in lexical
order. Nothing under `~/hub/PopkaStudio` is touched.

## Files and apply order

| Order | File | Targets | What it changes |
|---|---|---|---|
| 1 | `0001-thick-arc-edge.patch` | `halo_draw.cpp` | Thick `halo_arc` coverage uses separate outer/inner radii (`Ro = r + hw`, `Ri = max(r - hw, 0.01)`) instead of one centre-line radius. Fixes jagged thick arcs; analytic coverage kept, no MSAA. (`RENDERING-PRINCIPLES.md` §1 Fix 1; `halo-audit.md` §1.) |
| 2 | `0002-utf8-overread.patch` | `halo_draw.cpp` | Validates UTF-8 continuation bytes and stops at the NUL in `utf8_next`; invalid/truncated sequences return U+FFFD without reading past the string. (`RENDERING-PRINCIPLES.md` §3; `fonts-text.md` §3.8.) |
| 3 | `0003-light-text-gamma.patch` | `halo_draw.cpp`, `Halo.h` | Light-on-dark mask/text coverage lift in linear light through small LUTs (`g_lin5/6`, `g_enc5/6`, `g_lift`): `pix` (both Paint and HaloPaint), `halo_paint`, and `make_lut`. Dark-on-light keeps the old code-space blend. Adds `halo_text_gamma(float g)`; default `HALO_TEXT_GAMMA` is **1.8** per `RENDERING-PRINCIPLES.md` §2 (the document explicitly starts at 1.8, not 2.2). Override at build with `-DHALO_TEXT_GAMMA=2.2f` or at runtime with `halo_text_gamma(2.2f)`. `halo_blend` itself is not replaced. |
| 4 | `0004-damage-gaps-whole-px.patch` | `halo_ui.cpp`, `halo_list.cpp`, `halo_nav.cpp`, `Halo.h` | Halo item damage gaps from `RENDERING-PRINCIPLES.md` §4 / `halo-audit.md` §3,5: snap `it.x`/`it.y` to 1/16 px in `halo_item_commit` (same grid as the hash; drawing and hash agree); union text bounds with real glyph ink so italic overhang is damaged; include `halo_subpixel` in a text item's hash; rectangular `HaloList` has no edge shrink/fade (`edge=1`, `s=1`, `a_bg=a_c=1`) and snaps the list offset to one whole pixel; `halo_nav` shared-axis X slide uses whole-pixel offsets and drops the unneeded vertical subpixel flag; `halo_pager_x` returns whole pixels while dragging. |
| 5 | `0005-glyph-fallback.patch` | `halo_draw.cpp`, `Halo.h` | `halo_glyph_fallback`: a function asked for letters a baked font lacks. `halo_fallback.cpp` sets it. |

Per-kernel-buffer pending/shadow diff are **port-side**, not vendor-side: they live in
`app/halo/port/hiby_display.c` (`lo[2][480]`/`hi[2][480]` per buffer + one cached
`shadow`, `HI/LO` 565->XRGB8888 convert/compare, `smem_len/2` buffer 1, `copy8`, one
frame in flight, `dirty`). That file is owned by claude/port and is not modified or
duplicated here; patch 0004 covers the remaining vendor-Halo damage gaps.

Also out of scope for these four patches (separate work, listed in the report):
port time-step/index presentation in `hiby_display.c`, kerning/fractional advances and
the font baker, image prefilter/dither, and the missing-glyph box drawing.

## Manual apply to a private copy

Run from the repository root (or any root containing `app/halo/vendor/Halo/src`):

```sh
# dry run first, in order
for p in app/halo/port/patches/000*.patch; do patch -p1 --dry-run < "$p" || exit 1; done
# apply
for p in app/halo/port/patches/000*.patch; do patch -p1 < "$p" || exit 1; done
```

With `git apply` (from a git checkout / copy rooted at the repo root):

```sh
for p in app/halo/port/patches/000*.patch; do git apply --check "$p" || exit 1; done
for p in app/halo/port/patches/000*.patch; do git apply "$p" || exit 1; done
```

`build.sh` does the equivalent automatically on its staged copy (it tries `patch -p1`
from the stage root; this is the matching prefix). Do **not** commit or apply these to
`app/halo/vendor/Halo` in the working tree unless the build integration changes to
apply in place; the staged copy is the intended target.

## Verification done on private copies

See `../reports/halo-patchset.md` for exact commands and output:
- `patch -p1 --dry-run` and apply for all four patches, then diff against reference copy = identical.
- `git apply --check` and `git apply` for all four patches, then diff = identical.
- `app/halo/port/build.sh host --compile-only` and `... mips --compile-only` with
  `HIBY_BUILD_DIR` under `/private/tmp` (both applied the four patches and compiled 7
  sources; the only warning is the pre-existing `HALO_INLINE` macro redefinition in vendor Halo).
- Host functional checks: UTF-8 ASan (old crashes, new clean), thick-arc RMS error
  0.298 -> 0.021, gamma pixel levels at 1.0/1.8/2.2, damage snap/ink/subpixel, rect list
  whole-pixel/no edge fx.

## Integration notes for `halo-build`

- `build.sh` already stages the vendor tree and applies `patches/*.patch`; no edit to the
  vendored tree in the repo is needed.
- The `HALO_BOARD_HIBY` branch in `halo_board.h` is not part of these patches. `build.sh`
  inserts `#elif defined(HALO_BOARD_HIBY)` + `#include "board.h"` into the staged copy;
  `-I app/halo/port` resolves it to `app/halo/port/board.h`. If a future patch adds the
  branch, build.sh skips its insertion.
- The build's default gamma is 1.8. To evaluate the panel with 2.2 (or 1.0/1.4), call
  `halo_text_gamma(g)` once at startup (or add `-DHALO_TEXT_GAMMA=2.2f` to the compile
  flags). No other API change is required.
