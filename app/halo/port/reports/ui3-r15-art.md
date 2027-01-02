# Round 15 art: UI3 round 2 Team B (letter tile, switch pieces, playlist buttons, toast error, equalizer off, battery art for round 3)

Role `ui3-r15-art` (opencode), worktree `r15-round2-wt` (base `bc08bba` + round-15 cover fix), date 2027-01-02.
Host only: no adb/USB/device, no commit/push, no Apple pictures/fonts/screenshots read, copied or committed.
Measured unless marked (source)/(proposed). Scratch proof: `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-art/`.

## 1. Owned files changed

| File | Change |
|---|---|
| `app/halo/port/assets/ui2/make_art.py` | `index_tile()` replaces the old padded 148 x 148 slab; `BTN` gains `playlist` and `playlist_lit`, panels generates the four 40 x 40 buttons; `switch_track()` / `switch_knob()` new pieces (old `switch()` untouched); `ui3_warning()` + `ui3_vtrack_fill_off()`; `ui3_battery()` / `ui3_battery_mirror()` for the five round-3 battery pictures (manifest/art only, see section 4); new `DITHER_ORIGINS` entries; `ui3_art()` adds the new pictures; `vtrack_fill_off` metadata insets |
| `app/halo/port/assets/ui2/glyphs.py` | new original `warning()` triangle with exclamation cut-out, registered in `CONTROLS`; existing glyphs untouched |
| `app/halo/port/ui/ui2_art2.h` | GENERATED: 223 packed sprites, packed 2,054,087 B, module 2,069,596 B |
| `app/halo/port/ui/ui2_art2.cpp` | GENERATED: 223 zero-copy `Ui2Pic` sprites |
| `app/halo/port/reports/ui3-r15-art.md` | this report |

Not edited: UI/widgets/screens/data/hosttest/build.sh/docs/`mock.py`/`tools/ui2_pack2.py`. No `__pycache__` left. No PNG/font added to repo.

## 2. Shipped new/changed sprites (223 packed = 214 old names + 9 new)

All 214 old packed names are present; their packed sprite blocks and manifest entries are byte-identical to HEAD except `index_tile` (intentionally replaced). Old 326 manifest pictures: 0 metadata differences except `index_tile`; 325/326 old `png565` files byte-identical (only `index_tile` changes). New packed sprites (packer log, measured):

| Sprite | w x h | slice l,r,t,b | lip | flags | runs | px | alpha B | arrays B |
|---|---:|---|---:|---:|---:|---:|---:|---:|
| `index_tile` | 116 x 116 | 0,0,0,0 | 0 | 0 | 188 | 13,204 | 124 | 29,256 |
| `switch_track_on` | 62 x 36 | 0,0,0,0 | 0 | 0 | 64 | 2,196 | 160 | 5,468 |
| `switch_track_off` | 62 x 36 | 0,0,0,0 | 0 | 0 | 64 | 2,196 | 160 | 5,468 |
| `switch_knob` | 24 x 36 | 0,0,0,0 | 0 | 0 | 98 | 804 | 220 | 3,152 |
| `btn_playlist` | 40 x 40 | 18,18,40,0 | 2 | 2 (9-slice) | 68 | 1,564 | 116 | 4,224 |
| `btn_playlist_down` | 40 x 40 | 18,18,40,0 | 2 | 2 (9-slice) | 68 | 1,564 | 116 | 4,224 |
| `btn_playlist_lit` | 40 x 40 | 18,18,40,0 | 2 | 2 (9-slice) | 68 | 1,564 | 116 | 4,224 |
| `btn_playlist_lit_down` | 40 x 40 | 18,18,40,0 | 2 | 2 (9-slice) | 68 | 1,564 | 116 | 4,224 |
| `toast_error` | 32 x 32 | 0,0,0,0 | 0 | 0 | 82 | 247 | 75 | 1,685 |
| `vtrack_fill_off` | 12 x 24 | 12,0,10,10 | 0 | 2 (9-slice) | 38 | 208 | 28 | 1,000 |

`index_tile`: 116 x 116, transparent outside radius 19 rounded rect, opaque inside; base `6B6B6B`, gloss `868686` above a slanted line (left y 48 to right y 32), 1 px inner line `CACACA`, no letter, no shadow, no padding. The widget draws it whole at 16,182 and blends the picture at 214/255 standing / 255 moving.
Playlist buttons: 40 x 40 picture = 38 px body + 2 px lip, radius 7, same `button()` generator as `btn_*`, down factor 0.58. Normal upper `95A7CB -> 678CB6`, hard step, lower `597FAC -> 5681AE`, border `526271`, top light `C9D4E6`. Lit upper `85ADEA -> 3B8FEF`, hard step, lower `1F7BDE -> 0F78E1`, border `1B5FBF` (the spec allowed 1B5FBF/0D2A66; chose 1B5FBF), top light subtler `BBD4FF`. Words are drawn white by the widget.
Switch: old `switch_on`/`switch_off` untouched and byte-identical. New track uses the exact old track gradient/inner shade/border/lip, without knob; new knob uses the old knob gradient, 1 px `7E8388` rim and soft shadow. Knob sprite is 24 x 36 with 2 px shadow margin left/right; the visible white knob is **20 x 32 at offset (2,1)** (rows 1..32), not 20 x 34: the existing `switch()` knob box is `sdbox(x0,1..x0+20,33,r6)` in the 62 x 36 picture, which occupies 20 x 32 pixels, so matching the old composite requires that box. Shadow is clipped to rows 1..32 and x 1..22 so sprite edges do not leave the 62 x 36 switch bounds in either state.
`toast_error`: 32 x 32 flat white straight-alpha triangle with fully transparent exclamation cut-out (no shadow/gradient, so the cut-out shows the dark toast slab); glyph `warning()` at size 24, centred at 16,16; alpha>32 bbox x 5..26, y 6..24 (old `toast_check` bbox x 6..25, y 8..25, so the same placement works).
`vtrack_fill_off`: 12 x 24 same shape as `vtrack_fill`, grey `A8ACB2` with subtle horizontal-cylinder shade matching the `vtrack` generator (`A8ACB2 -> B6BABF -> A8ACB2 -> 9B9FA5`), grey edge `74787E` (not blue); same metadata insets `12,0,10,10`.

### 2.1 Screen-anchored dither for new gradients

New `DITHER_ORIGINS` entries (screen top-left of the sprite):
- `index_tile (16,182)`.
- `btn_playlist`, `btn_playlist_down`, `btn_playlist_lit`, `btn_playlist_lit_down (8,39)`: slots at x 8 and 188 share the same phase (188-8=180 is a multiple of 4), same for normal/lit/down.
- `batt_glass`, `batt_charge`, `batt_empty (66,170)`; `batt_mirror_charge`, `batt_mirror_empty (66,281)`.
- Old r14 origins unchanged; `switch_*`, `toast_error`, `vtrack_fill_off` keep the old local path (`origin=None`): they move (switch), are flat white/alpha (toast), or have only a subtle grey shade (vtrack off).

Exact rule check: generated float art vs saved `png565` for every one of the 36 `DITHER_ORIGINS` sprites (all alpha>0 pixels) -> **0 mismatches**. New anchored sprites: `index_tile` 13,204 px, each playlist button 1,566 px, each battery picture 20,876-20,884 px, all 0 mismatches.
Banding check on new anchored `png565` (565 values, interior, alpha>0): rows mixing >1 level / max consecutive fully single-level rows: `index_tile` 110/116 / 1; `btn_playlist` 38/40 / 0; `btn_playlist_down` 33/40 / 1; `btn_playlist_lit` 36/40 / 1; `btn_playlist_lit_down` 36/40 / 1; `batt_glass`/`batt_charge`/`batt_empty`/`batt_mirror_charge`/`batt_mirror_empty` 97/109 / 0. No 8-step dead band; every gradient mixes 5-bit levels on nearly every row.

### 2.2 Switch composite check (measured)

Compositing `switch_track_on/off` + `switch_knob` at the widget offsets (knob sprite at x+39,y for ON, visible x 41..60; x-1,y for OFF, visible x 1..20) and comparing with existing `switch_on`/`switch_off` over white (8-bit straight-alpha over):
- `switch_on`: RGB max **27.45**, mean **0.677**; alpha max 21.55, mean 0.137; 152/2232 pixels differ >4.
- `switch_off`: RGB max **29.41**, mean **1.009**; alpha max 21.55, mean 0.137; 150/2232 pixels differ >4.
- Difference is confined to the 1 px outer border/corner columns (ON right / OFF left) where the old sprite drew border and rounded corner over the knob/shadow while the new widget draws the moving knob over the track; the track and knob interiors match. An exact match is not possible with one shared moving knob sprite while keeping a clean track without a baked shadow; a baked-shadow track gave mean 0.24 but leaves a shadow ghost during the 8-frame slide, so the moving-shadow version was kept.

## 3. Battery art for round 3 (5 pictures in art/manifest, NOT packed)

`batt_glass`, `batt_charge`, `batt_empty`, `batt_mirror_charge`, `batt_mirror_empty`: 228 x 109 RGBA, exact reference `glassbat` geometry/formula: body `sdbox(2,6..214,103,r14)` + nub `sdbox(214,36..226,73,r4)`, interior `4A4C50@6 -> 1A1B1D@30 -> 0C0C0D@54 -> 2A2B2E@103`, rim `6A6C70`/`9A9CA0`, highlight white .28 on `sdbox(9,10..207,46,r9)`. `batt_charge` full green level `sdbox(9,13..207,96,r7)` stops `B9F08A@13, 5BB82A@50, 3E9A12@51, 8ADB4E@96`; `batt_empty` full red `FF8A80@13, C1161C@50, 8E0A10@51, E0453A@96`. Caller draws `batt_glass` then crops `batt_charge`/`batt_empty` to width `9 + 198*pct`. Mirrors are the vertical flip of the full charge/empty picture with alpha multiplied linearly `0.28 -> 0` over rows 0..108, same x mapping. `batt_charge`/`batt_empty` exactly equal the reference `glassbat(1.0, red)` float result (max diff 0). Manifest metadata: 228 x 109, no insets.

**Budget:** these five pictures are generated, dithered, in `art/png`, `art/png565` and `manifest.json`, and on the proof sheet, but they are **not packed into `ui2_art2`**: their packed arrays cost 44,388 B each for the three full pictures and 64,172 B each for the two full-alpha mirrors = **261,508 B** arrays (packed module with them = 2,331,455 B, 234,303 B over the 2,097,152 B budget). The old `charge_full`/`charge_empty` (177,640 B arrays) are still used by the current Round-2 charging/battery-empty pages, so nothing was dropped; round 3 can retire that old art when it switches to `batt_*` and pack these then. Proof of the glass/green/red/crops/mirrors is in the scratch PNG.

## 4. Packed budget and commands (measured, rc=0)

Scratch dir `SCR=/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-art`:

```sh
uv run --script app/halo/port/assets/ui2/make_art.py $SCR/art --no-sheet
# 340 pictures, 2102408 pixels
uv run --script app/halo/port/assets/ui2/mock.py $SCR/mock --art $SCR/art
# 217 pictures shipped (old 214 + switch_track_on/off + switch_knob)
# mock.py is not owned here; copied from art/png565 into $SCR/mock/ship:
#   btn_playlist{, _down}, btn_playlist_lit{, _down}, toast_error, vtrack_fill_off
python3 -I app/halo/port/tools/ui2_pack2.py --src $SCR/mock/ship --src $SCR/mock/ship_big \
  --manifest $SCR/art/manifest.json --out $SCR/out --list
# 223 sprites, payload 2,054,087 B
```

If the full pipeline is rerun later, `mock.py` `STATES` needs `btn_playlist(_lit)?(_down)?|toast_error|vtrack_fill_off` added by its owner (`switch_\w+` and `index_tile` already ship). Battery names stay manifest-only until round 3.

| Packed part | Bytes |
|---|---:|
| `UI2_ART2_PACKED_BYTES` (arrays) | 2,054,087 |
| structs/entries/names | 15,509 |
| **module `UI2_ART2_BYTES`** | **2,069,596 (2021.1 KiB)** |
| budget | 2,097,152 |
| **headroom** | **27,556** |

vs r14 (`2,051,176` B, 214 sprites): **+18,420 B module**, **+17,773 B arrays**, **+9 sprites**. `index_tile` shrank from 45,152 to 29,256 arrays (-15,896); the nine new packed sprites add 33,669 arrays B.

## 5. Verification (measured, host only)

- Determinism: second full run into `art_det`/`mock_det`/`out_det` -> ART 681 files, MOCK 268 files, PACK 2 files byte-identical (`diff -qr`, `cmp`). Checked-in sha256: `ui2_art2.h` `f637652f54d5932ffee7d4914352bac71a7cf3b65b8d06f13d10e3f7bb76698f`, `ui2_art2.cpp` `e1d9daccb4910795dc89146367010e98bf5cb873d18854ea09535e869479ecca`.
- Old preservation: 214 old packed names present; old packed sprite blocks identical to HEAD except `index_tile` (`well` checked separately; the earlier block splitter only included the lookup tail in `well`); old 326 manifest entries 0 metadata diffs except `index_tile`; 325/326 old `png565` byte-identical.
- Host lookup harness (strict, linked with generated `ui2_art2.cpp`): `sprites=223 bytes=2069596 budget=2097152 headroom=27556 checks_bad=0`; all 223 names/meta match manifest; new sizes/insets verified; `batt_*` correctly absent from packed module; null/missing lookups null.
- Strict host compile `ui/ui2_art2.cpp` (`c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_BOARD_HIBY -DHALO_R3PRO ...`) -> **rc=0, 0 warnings**, object 2,149,256 B.
- Strict MIPS compile (`zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -std=gnu++17 -Wall -Wextra -Wpedantic ...`) -> **rc=0, 0 warnings**, object 2,331,292 B.
- `HIBY_BUILD_DIR=$SCR/build app/halo/port/build.sh host --compile-only` -> rc=0, 32 sources (only the pre-existing vendor `HALO_INLINE` warning).
- Exact dither 0 mismatches (36 anchored sprites); banding metrics above; battery float equality 0; switch composite stats above.
- Visual proof viewed: `$SCR/proof.png` (index_tile 1:1 on list page solid and 214/255 + 2x new vs old r14; switch existing vs composite + 8-frame on/off slides; playlist normal/lit/down at 3x and 164 x 40 9-slice with words; toast_error vs toast_check on dark toast slab; vtrack dark/blue/grey) and `$SCR/proof_battery.png` (glass only, 78% green charging with mirror, 5% red empty with mirror, full five pictures on black).
- Not run: full hosttest, HIBY_CORE=1, full MIPS link, device/adb, on-device timing; no UI wiring edits (Team B UI owner).

## 6. Follow-up: soft shadow alpha dither (make_art.py save())

Applied the `make_art_shadow.diff` rule in `save()`: for soft dark-shadow pixels (`a > 0`, `a < 255`, `max(rgb) < 0.1`) quantize alpha to 32 steps with the screen 4x4 pattern: `t=(BAYER[y%4,x%4]+0.5)/16`, `step=floor(alpha*32+t)`, `a=min(step*8,255)`. `clear`/`c8`/`c5` use the dithered alpha, so `png`, `png565` and the packed alpha all agree.
Scratch: `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r15-shadow/`. Pre-fix baseline for comparison: `.../ui3/r15-art/art/` (same 340 pictures).

**Budget guard (measured, important):** the literal condition `a > 0` on every soft pixel changed 204 sprites / 250,986 pixels and packed to 2,232,921 arrays / **2,248,430 B module**, 151,278 B over the 2,097,152 B budget: dithering the sub-step tails to alpha 0 creates clear holes that split packed runs (14,903 extra runs = +178,834 B arrays; 16,641 old `a>=4` pixels become clear and 21,568 old `a=1..3` pixels become non-clear). To keep the packed module under 2 MiB, the dither is applied to soft shadow pixels with original 8-bit alpha **`>= 8`** (where `floor(alpha*32)` is already >=1, so the dither can never output 0 and the packed clear mask is unchanged). The 148,584 sub-8 tail pixels (alpha 1..7; packed alpha 1..3 was already clamped clear, alpha 4..7 already displays at player level 1) stay unchanged. This is the only departure from the literal diff; formula mismatches are 0 on every applied pixel.

Measured result vs the pre-fix r15-art art (all 340 pictures, 0 formula mismatches over applied pixels):
- Old sprites changed: **164 sprites / 102,402 pixels**, alpha only; all changed pixels satisfy old `a>=8 & a<255 & max(rgb)<0.1`. `png565` RGB changed in **0 sprites** (growth only in alpha); RGB8 diff pixels **0**; non-shadow pixels altered **0**.
- New round-2 sprites (9 packed + 5 battery manifest-only): **0 changed** (none has a dark soft shadow in this range).
- Pack: **223 sprites**, packed arrays **2,054,130 B**, module `UI2_ART2_BYTES` **2,069,639 B** <= 2,097,152 B, **headroom 27,513 B** (vs pre-fix module 2,069,596 B: +43 B).
- Determinism: second run ART 681 files / MOCK 268 files / PACK 2 files byte-identical; sha256 `ui2_art2.h` `79b8f1abe3888d8a851677e14944be1d51d4a1a6346501861e29c4e58cd8c0db`, `ui2_art2.cpp` `d61a37e5905672fb78530391aae5375d16c7715442157d7dd1b467e9f5059c30`.
- Strict host compile `ui2_art2.cpp` 0 warnings (object 2,149,312 B); strict MIPS compile 0 warnings (object 2,331,420 B); host lookup harness `sprites=223 bytes=2069639 budget=2097152 headroom=27513 checks_bad=0` (all 223 names/meta, `batt_*` still manifest-only).
- Proof viewed: `$SCR/proof_shadow.png` — `icon_music`, `icon_settings`, `toast`, `small_music`, 6x icon shadow detail and 4x dialog corner on flat RGB(232,234,238), before vs after (old 32-step bands vs 4x4 stippled alpha).
- Not run: full hosttest, HIBY_CORE, device/adb.
