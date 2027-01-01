# halo-patchset report (assignment #3 addendum)

Role: `halo-patchset`. Date: 2027-01-01. Scope: static/host only; no adb, device,
emulator or flashing. `~/hub/PopkaStudio` was not read or modified. Only files created
by this role:

```
app/halo/port/patches/0001-thick-arc-edge.patch
app/halo/port/patches/0002-utf8-overread.patch
app/halo/port/patches/0003-light-text-gamma.patch
app/halo/port/patches/0004-damage-gaps-whole-px.patch
app/halo/port/patches/README.md
app/halo/port/reports/halo-patchset.md
```

`app/halo/vendor/Halo` was NOT modified in the repository:
`git diff --stat -- app/halo/vendor/Halo` is empty; all patch tests ran on copies under
`/private/tmp/halo-patchset/`. Other agents' files were not edited.

## Patch summary

### 0001 — thick-arc edge fix (`halo_draw.cpp:421,437`)

Replaces the centre-line radius approximation in `halo_arc` with separate outer/inner
radii, exactly as `docs/design/RENDERING-PRINCIPLES.md` §1 Fix 1 and
`docs/design/research/halo-audit.md` §1:

```cpp
const float Ro = r + hw, Ri = fmaxf(r - hw, 0.01f), ko = 0.5f / Ro, ki = 0.5f / Ri;
...
cov = fminf((Ro * Ro - d2) * ko, (d2 - Ri * Ri) * ki) + 0.5f;
```

Analytic coverage is kept; no MSAA. Round caps and the call-site clamp (`fminf(cov, 1)`)
are unchanged.

### 0002 — UTF-8 over-read fix (`halo_draw.cpp:796`)

`utf8_next` now classifies the lead byte, validates every continuation byte with
`((uint8_t)*s & 0xC0) != 0x80` (which also stops at the NUL terminator), and returns
U+FFFD for invalid/truncated sequences without reading past the string. Implementation
is the tested version from `RENDERING-PRINCIPLES.md` §3.

### 0003 — light-text gamma / coverage lift (`halo_draw.cpp`, `Halo.h`)

Adds small static tables (`g_lin5[32]`, `g_lin6[64]`, `g_enc5[4096]`, `g_enc6[4096]`,
`g_lift[16]`; ~8.4 KB total) and builds them lazily at first paint. Applies the lift to:

- `make_lut` when `bg >= 0` and the text target is lighter than the background:
  blends in linear light per channel (`lin -> enc`), with the call's alpha baked into
  the code-space target so text fades with its card. Dark-on-light keeps the old
  code-space lerp.
- `pix(Paint)` and `pix(HaloPaint)` when no `bg`/LUT was given: assumes the dark page and
  scales the mask coverage by `g_lift[v]` for non-black ink (`v == 15` keeps full alpha).
- `halo_paint` (`P.blk[]` for `halo_mask_rows`) with the same `g_lift[v]` rule.

Adds `void halo_text_gamma(float g)` (declared in `Halo.h`; clamps 0.5..4). Default is
`HALO_TEXT_GAMMA 1.8f`. **Note on the task parenthetical "1/2.2" vs the research:**
`RENDERING-PRINCIPLES.md` §2 explicitly says "Start at g = 1.8, not 2.2" and
"Where they disagree with PORT-SPEC.md, they win"; therefore the patch default is 1.8,
while 2.2 is selectable at build (`-DHALO_TEXT_GAMMA=2.2f`) or runtime
(`halo_text_gamma(2.2f)`). Measured in the host test below: 1.0/1.8/2.2 give distinct
lifted levels. `halo_blend` itself is untouched (no 5-bit blend swap), and shapes still
go through the existing `put()` path (text/masks only, per §2 "Text only, for now").

### 0004 — damage-tracking gaps + whole-pixel lists/pages (`halo_ui.cpp`, `halo_list.cpp`, `halo_nav.cpp`, `Halo.h`)

Vendor-side gaps from `RENDERING-PRINCIPLES.md` §4 and `halo-audit.md` §3,5:

- `halo_item_commit`: snaps `it.x`/`it.y` to the same 1/16 px grid used by the hash
  (`qf*16`), so drawing and hash agree for sub-1/16 moves.
- `bounds` for `HI_TEXT`: computes real glyph ink from each mask's `ext` table (union with
  the existing line/advance box + existing margin) so italic overhang is damaged. The
  cut/ellipsis tail is bounded by the box; scan stops after fit + one glyph size.
- `halo_item_commit`: mixes `halo_subpixel` into a text item's hash, so turning subpixel
  sampling off/on marks the text changed.
- `halo_list.cpp` on non-`HALO_ROUND` (rectangular) builds: `edge = 1.0`, `fx_at` returns
  `s=1, a_bg=1, a_c=1` (no round-screen edge shrink/fade), and `layout` rounds the list
  offset once to a whole pixel before placing rows.
- `halo_nav.cpp` rectangular shared-axis X transition: offsets are rounded to whole
  pixels and the unneeded `halo_subpixel = true` for a horizontal slide is removed.
- `halo_pager_x` in `Halo.h`: returns whole pixels (`floorf(x + 0.5f)`).

**Per-kernel-buffer pending + shadow diff** are port-side, not vendor-Halo-side. They
are already present in `app/halo/port/hiby_display.c` (read-only check: `lo[2][480]` /
`hi[2][480]`, cached `shadow`, `HI/LO` 565->XRGB8888 compare/write, `fb[1]` at
`smem_len / 2`, `copy8`, one-frame-in-flight `wait_eof`) and match
`RENDERING-PRINCIPLES.md` §5. That file belongs to claude/port and was not modified or
duplicated here; patch 0004 covers the remaining vendor damage gaps. Still separate
follow-ups (not in these four patches): port time-step/present path in
`hiby_display.c`/core, kerning/fractional advances and 4-phase glyphs, image prefilter +
dither, missing-glyph box drawing.

## Verification

### 1. Dry-run + apply on a private copy (`patch -p1`)

Fresh copy of the repository vendor tree at `/private/tmp/halo-patchset/dryrun`, then:

```sh
cd /private/tmp/halo-patchset/dryrun
for p in /Users/zeus/hub/hiby-r3-pro/app/halo/port/patches/000*.patch; do
  echo "== patch -p1 --dry-run $(basename "$p") =="
  patch -p1 --dry-run < "$p"
done
```

Output:

```
== patch -p1 --dry-run 0001-thick-arc-edge.patch ==
patching file 'app/halo/vendor/Halo/src/halo_draw.cpp'
== patch -p1 --dry-run 0002-utf8-overread.patch ==
patching file 'app/halo/vendor/Halo/src/halo_draw.cpp'
== patch -p1 --dry-run 0003-light-text-gamma.patch ==
patching file 'app/halo/vendor/Halo/src/Halo.h'
patching file 'app/halo/vendor/Halo/src/halo_draw.cpp'
== patch -p1 --dry-run 0004-damage-gaps-whole-px.patch ==
patching file 'app/halo/vendor/Halo/src/Halo.h'
patching file 'app/halo/vendor/Halo/src/halo_list.cpp'
patching file 'app/halo/vendor/Halo/src/halo_nav.cpp'
patching file 'app/halo/vendor/Halo/src/halo_ui.cpp'
```

Actual apply on `/private/tmp/halo-patchset/verify_patch` (same copy of original
`app/halo/vendor/Halo/src`):

```sh
cd /private/tmp/halo-patchset/verify_patch
for p in /private/tmp/halo-patchset/000*.patch; do patch -p1 < "$p"; done
```

Output:

```
patching file 'app/halo/vendor/Halo/src/halo_draw.cpp'
patching file 'app/halo/vendor/Halo/src/halo_draw.cpp'
patching file 'app/halo/vendor/Halo/src/Halo.h'
patching file 'app/halo/vendor/Halo/src/halo_draw.cpp'
patching file 'app/halo/vendor/Halo/src/Halo.h'
patching file 'app/halo/vendor/Halo/src/halo_list.cpp'
patching file 'app/halo/vendor/Halo/src/halo_nav.cpp'
patching file 'app/halo/vendor/Halo/src/halo_ui.cpp'
```

`diff -ru /private/tmp/halo-patchset/verify_patch/app/halo/vendor/Halo/src /private/tmp/halo-patchset/work/app/halo/vendor/Halo/src`
returned no differences (`IDENTICAL`).

### 2. `git apply --check` + `git apply` on a private git copy

Fresh git copy at `/private/tmp/halo-patchset/verify_git`:

```sh
cd /private/tmp/halo-patchset/verify_git
for p in /private/tmp/halo-patchset/000*.patch; do git apply --check "$p"; done   # exit 0, no output
for p in /private/tmp/halo-patchset/000*.patch; do git apply "$p"; done           # exit 0, no output
git status --short
```

Output:

```
 M app/halo/vendor/Halo/src/Halo.h
 M app/halo/vendor/Halo/src/halo_draw.cpp
 M app/halo/vendor/Halo/src/halo_list.cpp
 M app/halo/vendor/Halo/src/halo_nav.cpp
 M app/halo/vendor/Halo/src/halo_ui.cpp
```

`diff -ru --exclude=.git verify_git/.../src work/.../src` returned `IDENTICAL`.

### 3. Integration with `halo-build`'s `build.sh` (staged copy, private build dirs)

`build.sh` already copies the vendored tree to a stage and applies
`app/halo/port/patches/*.patch`; nothing under `app/halo/vendor` in the repo was edited.

```sh
HIBY_BUILD_DIR=/private/tmp/halo-patchset/build app/halo/port/build.sh host --compile-only
HIBY_BUILD_DIR=/private/tmp/halo-patchset/build-mips app/halo/port/build.sh mips --compile-only
```

Output (host; mips identical except display-source line and target):

```
  patch 0001-thick-arc-edge.patch (-p1 in /private/tmp/halo-patchset/build/stage/host)
  patch 0002-utf8-overread.patch (-p1 in /private/tmp/halo-patchset/build/stage/host)
  patch 0003-light-text-gamma.patch (-p1 in /private/tmp/halo-patchset/build/stage/host)
  patch 0004-damage-gaps-whole-px.patch (-p1 in /private/tmp/halo-patchset/build/stage/host)
build.sh: note: vendor/shim is still the browser shim; using app/halo/proposal/halo-shim
...halo_draw.cpp:612:9: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined]
build.sh: compiled 7 sources for host
build.sh: compile-only: /private/tmp/halo-patchset/build/host/obj
```

Mips output:

```
  patch 0001-thick-arc-edge.patch (-p1 in /private/tmp/halo-patchset/build-mips/stage/mips)
  patch 0002-utf8-overread.patch (-p1 in /private/tmp/halo-patchset/build-mips/stage/mips)
  patch 0003-light-text-gamma.patch (-p1 in /private/tmp/halo-patchset/build-mips/stage/mips)
  patch 0004-damage-gaps-whole-px.patch (-p1 in /private/tmp/halo-patchset/build-mips/stage/mips)
build.sh: note: vendor/shim is still the browser shim; using app/halo/proposal/halo-shim
build.sh: mips display source: app/halo/port/hiby_display.c
...halo_draw.cpp:612:9: warning: 'HALO_INLINE' macro redefined [-Wmacro-redefined]
build.sh: compiled 7 sources for mips
build.sh: compile-only: /private/tmp/halo-patchset/build-mips/mips/obj
```

The only warning is the pre-existing vendor `HALO_INLINE` macro redefinition
(`halo_draw.cpp` vs `Halo.h`), unrelated to these patches.

### 4. Host functional tests (patched staged source vs original read-only copy)

All test files live under `/private/tmp/halo-patchset/tests/`; compile flags match the
build (`-std=gnu++17 -DHALO_BOARD_HIBY -DHALO_R3PRO -I app/halo/proposal/halo-shim
-I <staged Halo src> -I app/halo/port`).

**UTF-8 ASan** (9 cases: truncated 2/3/4-byte, lone continuation, invalid byte, valid
sequences; each string in an exact-size heap allocation):

```sh
clang++ -std=gnu++17 -O1 -g -fsanitize=address ... test_utf8.cpp <staged>/halo_draw.cpp -lm -o test_utf8
./test_utf8
```

```
utf8 asan: 9 truncated/invalid/valid cases scanned, no over-read
```

Same test against the original vendored `halo_draw.cpp` (read-only scratch copy):

```
ERROR: AddressSanitizer: heap-buffer-overflow ... READ of size 1 ... in utf8_next(char const*&)
```

**Thick arc 30 px radius, 10 px width (hw 5), a0=0.5, a1=2.5** — 32x32 supersampled
ground-truth coverage over 179 partial edge pixels:

```
pixels changed old->new: 135
old rms/max/n (0.2979846997858252, 0.4933345734126984, 179)
new rms/max/n (0.02126602205485017, 0.048890128968253954, 179)
```

**Gamma tables** — 1x1 mask `v=8` (white on black with `bg=0`, and no-bg path):

```
light 1.8 bg=black: 0xB596 (r5=22 g6=44 b5=22)
light 1.8 bg=none : 0xB596 (r5=22 g6=44 b5=22)
light 1.0 bg=black: 0x8C31 (r5=17 g6=33 b5=17)
light 1.0 bg=none : 0x8C31 (r5=17 g6=33 b5=17)
light 2.2 bg=black: 0xBDF7 (r5=23 g6=47 b5=23)
light 2.2 bg=none : 0xBDF7 (r5=23 g6=47 b5=23)
light 1.8 v=15   : 0xFFDF (r5=31 g6=62 b5=31)
dark 1.8 bg=white: 0x7BCF (r5=15 g6=30 b5=15)
dark 1.0 bg=white: 0x7BCF (r5=15 g6=30 b5=15)
```

(At gamma 2.2 the same white-on-black mask pixel is brighter than at 1.8; at 1.0 it is
0x8C31; dark-on-light is unchanged between 1.8 and 1.0 as designed.)

**Damage gaps** (`halo_item_commit` / `bounds`, linked against staged host
`halo_ui.cpp.o` + `halo_draw.cpp.o`):

```
damage gaps ok: snap=1/16 ink=[44.0,66.0] subpixel_hash=redraw
```

Checks: small 0.03 px move quantized to same 10.0 -> no damage; 10.07 -> 10.0625 ->
old+new damage; a 20 px-wide glyph with `ox=-5, adv=10` extends damage bounds from the
old box [48,62] to ink-inclusive [44,66]; toggling `halo_subpixel` with same geometry
emits old+new damage.

**Rect list whole-pixel/no edge fx** (staged `halo_list.cpp.o`):

```
list rect ok: edge=1 no shrink/fade, tops whole px (fx[0].top=100)
```

### 5. Repository boundary check

```sh
git diff --stat -- app/halo/vendor/Halo    # empty
git status --short app/halo/port/patches   # ?? app/halo/port/patches/
```

## Device checks still needed (after integration)

From `RENDERING-PRINCIPLES.md` §10: UTF-8 truncated-tag title box visible/no crash
(arc/dt log), close-up photo of radius 30 width 10 arc before/after, one screen with gamma
1.0/1.4/1.8/2.2 for owner choice, slow-fling damage identity shadow vs full redraw, and
rect list scrolling without edge shrink/fade. No device work was done here.
