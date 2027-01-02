# Round 14 art: UI3 lock/silver/metal art, quick-panel tile backs + signs, screen-anchored dither, ui2_art2 repack

Role `ui3-r14-art` (opencode), base HEAD `60a1ebf`, date 2027-01-02.
Host only: no adb/USB/device, no commit/push, no Apple pictures/fonts/screenshots read, copied or committed.
Measured unless marked (source)/(proposed). Scratch proof: `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r14-art/`.

## 1. Owned files changed

| File | Change |
|---|---|
| `app/halo/port/assets/ui2/glyphs.py` | added 0..100 glyphs `hp`, `home`, `gain`, `arrow`, plus legacy 0..100 `lock_tile`, `bluetooth_tile`, `wifi_tile`, `equalizer_tile`, `sleep_tile`, `usb_tile` and table `TILE_SIGNS`; existing r-icons `ICONS`/`SMALL`/`CONTROLS` untouched |
| `app/halo/port/assets/ui2/make_art.py` | `bar_dark` neutral glass `3B3B3B->2E2E2E`; `check_black` 24x24; new `ui3_art()` section: `ui3_solid`, `ui3_put_sign`, `ui3_tile_base`, `ui3_tile`, `ui3_sign_sprite`, `ui3_metal`; group `ui3` added to `build()`; `q565(..., origin=)` + `DITHER_ORIGINS` for screen-anchored new gradients; packs `tile_off`/`tile_on`, nine `qsign_*` white signs, `q_lock_0`; old precomposed 72x72 `q_*` stay in the generator manifest only |
| `app/halo/port/assets/ui2/mock.py` | `STATES` ships 8 round-1 sprites + `check_black` + `tile_off`/`tile_on` + `qsign_*` + `q_lock_0`; 16 precomposed 72x72 `q_*` not shipped |
| `app/halo/port/ui/ui2_art2.h` | GENERATED: 214 sprites, packed 2,036,314 B, module 2,051,176 B |
| `app/halo/port/ui/ui2_art2.cpp` | GENERATED: 214 zero-copy `Ui2Pic` sprites |
| `app/halo/port/reports/ui3-r14-art.md` | this report |

Not edited: UI modules, fonts, hosttest, core, vendor, docs, `tools/ui2_pack2.py`, `tools/ui2_assets.py`, `sheet.py`, `parts.py`, `mock_base.py`, `mock_screens.py`. No PNG/font added to repo. No `__pycache__` left.

## 2. Generator art (exact UI3 scratch recipes)

Recipes copied from `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/ui3-final/py/ui3.py` lines 31..59 (`solid`, `put_sign`, `tile`, `metal`) and its `T` glyph overrides. Geometry/constants match scratch: lock well `0E0E0E->1E1E1E@20->343434` r12 edge `0A0A0A`; lock knob `FFFFFF->E9E9E9@23` hard step `C9C9C9->A5A5A5`, r9 edge `6E6E6E`, arrow 30 px `5A5F66`; lock sign 16 px white lock; silver track `0A0A0A->2C2C2C@14` r7 edge `000000`; silver fill `787878@0->FFFFFF@1.5->CCCCCC@7->ADADAD@14` r7 edge `5A5A5A`; metal `0.80+0.17*cos(2*t*2-0.8)*clip(r/(D/2*0.5))` with `3A3A3A` rim at r-(D/2-1.6); tile on `7FA2EC,3970E0@.47,hard 2562DD,3F7BEA`, off `6A6E75,3E4147@.47,hard 26282C,34373C`, edge `10285C`/`0E1013`, top light `.38`, shadow blur 8 * .55, radius 12; `bar_dark` 8x32 `3B3B3B@0 -> 2E2E2E@31` opaque, no inner line; `bar_light`/`bar_shadow` unchanged. `check_black` uses existing `symbol("check",17,24,...)` mask with flat `000000` gradient, 24x24. Glyphs are original geometry: headphones `arc(50,56,34,-180,0,9,'butt')+rr(10,54,20,34,7)+rr(70,54,20,34,7)`, house path, gain dial `arc(50,54,34,-215,35,9,'round')+line((50,54),(70,32),9)`, right arrow path, legacy 0..100 lock/Bluetooth/Wi-Fi/equalizer/sleep/USB shapes for tile signs. Old local-dither outputs matched the scratch reference byte-for-byte before the screen-anchored dither change below; new anchored pixels differ from that reference only by the Bayer phase.

Quick panel split following UI3-SPEC 3.1/3.2:
- `tile_off` / `tile_on`: exact 72x72 tile backs WITHOUT sign (visible 64x64 inside 4 px pad).
- `qsign_*`: straight-alpha white signs on transparent canvases, exact glyph masks (same 4x4 down as scratch), centred in canvas: 36x36 canvas with 36 px glyph (`qsign_bluetooth`, `qsign_wifi`, `qsign_headphones`, `qsign_gain`, `qsign_equalizer`, `qsign_sleep`, `qsign_usb`, `qsign_home`), and 30x30 canvas with 30 px glyph `qsign_lock` (exact crop matching the 30 px lock sign in scratch `q_lock_0`).
- `q_lock_0`: 64x64 precomposed lock tile (56x56 visible inside 4 px pad, off style, 30 px lock sign) kept packed because it is cheap (10,706 B) and gives the 56 px lock tile directly.
- The other 16 precomposed 72x72 `q_*` pairs remain in `make_art.py` and the generator manifest (326 pictures total = 290 old + 20 packed new + 16 unshipped precomposed) only as reference/proof; they are not shipped.

### 2.1 Screen-anchored dither for new gradients

`q565(rgb, dither=True, origin=None)` keeps the old sprite-local `BAYER[h%4, w%4]` path byte-for-byte when `origin` is None (all old sprites untouched). With `origin=(ox,oy)` it uses `B = BAYER[(local_x+ox)%4, (local_y+oy)%4]` (the ui2_draw.cpp:279 table) and the fixed threshold rule per channel: `level = floor((v*31 + t)/255)` with `v = round(255*c)`, `t = (2*B+1)*255/32`, and 63 instead of 31 for green. `DITHER_ORIGINS` holds each new gradient sprite's screen top-left (UI3-SPEC placement):
- `lock_well (24,418)`, `lock_knob (28,422)`, `lock_sign (172,8, no gradient)`, `q_lock_0 (12,278)`.
- `silver_track`/`silver_fill (15,128)`: scrubber origin; volume draws the same sprite at (15,452); 452-128=324 is a multiple of 4 so the same Bayer phase matches both fixed placements.
- `metal_knob (15,122)`: seek knob picture top y=122 (centre 135), x anchored to frame/track left 15; `metal_knob_big (15,444)`: volume knob top y=444 (centre 459), x frame left 15.
- `tile_off`/`tile_on (9,38)`: tile picture top-left 9+90i,38+92j. y phase 38 is fixed for every slot because pitch 92 mod 4 = 0; x phase matches column 0 (9); columns 1/3 differ by 2 because pitch 90 mod 4 = 2, still covering all 16 Bayer thresholds across the 64 px interior. Precomposed `q_*` reference pictures use the same (9,38) phase for proof consistency.
- `qsign_*`, `lock_sign`, `check_black` are white/alpha or flat black, no gradient (anchored == old levels). `bar_dark` is old and unchanged: its 8 px strip at x=0,y=0 has local == screen phase already (8 mod 4 = 0).

Generator manifest: 326 pictures. All 290 old manifest entries are field-identical (0 mismatches); all 290 old `png565` files are byte-identical except `bar_dark` (pixels changed as approved earlier; unchanged by this follow-up).

## 3. Packed ui2_art2 (214 sprites, 2 MiB budget)

Commands (measured, rc=0; scratch dir `SCR=.../ui3/r14-art`):

```sh
uv run --script app/halo/port/assets/ui2/make_art.py $SCR/art --no-sheet
# 326 pictures, 1973556 pixels
uv run --script app/halo/port/assets/ui2/mock.py $SCR/mock --art $SCR/art
# 214 pictures; ship: 1099225 bytes; ship_big: 751040; 41 screens, 0 problems
python3 -I app/halo/port/tools/ui2_pack2.py --src $SCR/mock/ship --src $SCR/mock/ship_big \
  --manifest $SCR/art/manifest.json --out $SCR/out --list
# 214 sprites, 31846 spans, payload 1656948 B
```

| Packed part | Bytes |
|---|---:|
| row_off | 45,648 |
| Ui2Run | 294,948 |
| px | 1,576,360 |
| alpha | 119,358 |
| **arrays (`UI2_ART2_PACKED_BYTES`)** | **2,036,314** |
| Ui2Pic structs (214 x 24) | 5,136 |
| Ui2PicMeta structs (214 x 20) | 4,280 |
| entries (214 x 12) | 2,568 |
| names | 2,878 |
| **module total (`UI2_ART2_BYTES`)** | **2,051,176 (2003.1 KiB)** |
| budget | 2,097,152 |
| **headroom** | **45,976** |

Deltas: vs r13 (`1,917,623` B, 194 sprites) **+133,553 B module**, **+132,199 B arrays**, **+20 sprites**; vs round-1-only (`1,987,836` B, 202 sprites) **+63,340 B module**, **+62,527 B arrays**, **+12 sprites**. `bar_dark` size delta is 0 (same 8x32, 1,028 B arrays, new pixels). If more headroom is ever needed, dropping optional `q_lock_0` frees 10,762 module B. Dither change left all byte sizes identical (only payload/run order changed by +232 B payload, +16 spans).

New packed sprites (all lookup + manifest meta checked, `checks_bad=0`):

| Sprite | w x h | runs | px | alpha B | arrays B | Use / placement |
|---|---:|---:|---:|---:|---:|---|
| `lock_well` | 312x56 | 104 | 17,380 | 76 | 36,312 | lock page slider well at 24,418 |
| `lock_knob` | 64x48 | 84 | 3,024 | 60 | 7,312 | lock slider knob, rides x 28..268 at y 422 |
| `lock_sign` | 16x16 | 35 | 116 | 58 | 778 | lock page top sign at 172,8 |
| `silver_track` | 330x14 | 42 | 4,596 | 48 | 9,804 | seek line at 15,128; volume trough 276 wide via `ui2_nine_draw(...,276,14,7,7,14,0)` |
| `silver_fill` | 330x14 | 42 | 4,596 | 48 | 9,804 | seek fill/volume fill; crop or same 9-slice |
| `metal_knob` | 26x26 | 74 | 532 | 92 | 2,152 | seek knob (centre on y 135; top-left y 122) |
| `metal_knob_big` | 30x30 | 86 | 708 | 100 | 2,672 | volume knob (centre on y 459; top-left y 444) |
| `check_black` | 24x24 | 45 | 75 | 48 | 838 | output sheet tick at 300, y+12 |
| `tile_off` | 72x72 | 198 | 4,850 | 914 | 13,282 | tile back off; picture top-left 9+90c,38+92r (visible 64 at +4,+4) |
| `tile_on` | 72x72 | 198 | 4,850 | 914 | 13,282 | tile back on; same grid |
| `qsign_bluetooth` | 36x36 | 147 | 341 | 145 | 2,739 | white 36 px sign; draw at tile picture +18,+18 (visible tile +14,+14, centred) |
| `qsign_wifi` | 36x36 | 108 | 373 | 202 | 2,392 | same placement |
| `qsign_headphones` | 36x36 | 140 | 357 | 150 | 2,692 | same placement |
| `qsign_gain` | 36x36 | 145 | 294 | 150 | 2,626 | same placement |
| `qsign_equalizer` | 36x36 | 297 | 489 | 340 | 5,030 | same placement |
| `qsign_sleep` | 36x36 | 118 | 453 | 154 | 2,624 | same placement |
| `qsign_usb` | 36x36 | 113 | 447 | 153 | 2,551 | same placement |
| `qsign_home` | 36x36 | 114 | 556 | 129 | 2,757 | same placement |
| `qsign_lock` | 30x30 | 78 | 356 | 74 | 1,846 | white 30 px lock sign; over a 64x64 4-pad lock tile picture at +17,+17 (matches scratch q_lock_0 sign) |
| `q_lock_0` | 64x64 | 174 | 3,778 | 802 | 10,706 | lock tile off precomposed, picture at 12,278 (visible 56 at +4,+4) |

Composition contract for the quick panel: for each tile slot with 72x72 picture top-left `(px, py)`, draw `tile_off` or `tile_on` at `(px,py)`, then the matching 36x36 `qsign_*` at `(px+18, py+18)` (equivalently visible 64x64 tile top-left `(px+4,py+4)`, sign at `+14,+14`). For the lock slot use `q_lock_0` directly at 12,278; if a solid `qsign_lock` is wanted over a 64x64 lock-sized base, place the 30x30 sign at picture `+17,+17`. All signs are white straight-alpha RGB FFFFFF on transparent canvas; base tiles have no sign. The 16 precomposed 72x72 `q_*` are not in `ui2_art2`.

`bar_dark` is 8x32 repeat-x opaque; `bar_light`/`bar_shadow` byte-identical to r13. All 194 old r13 names/sizes/insets/meta remain (0 missing, 0 mismatches); 289/290 old `png565` identical, only `bar_dark` changed pixels. All previous round-1 packed sprites (8) keep names/sizes/meta; their gradients now use the screen-anchored dither above.

## 4. Verification (measured, host only)

- Determinism: second full run into `art_det`/`mock_det`/`out_det` -> ART (653 files), MOCK (259 files), PACK (2 files) all byte-identical (`ART_DET_OK` / `MOCK_DET_OK` / `PACK_DET_OK`); checked-in `ui2_art2.h` sha256 `bcb475335e5003c199ce1f00349c6a64e523ae41197baecfd0ddf07dfcfc502b`, `ui2_art2.cpp` `44019d6be8a1c673b79adb8739d7501a3e586921d5743f59e08dc4cd6b31342b` match scratch (`REPO_MATCH`).
- Screen-anchored threshold check: generated float art vs saved `png565` for all 10 anchored entries (`lock_well`, `lock_knob`, `lock_sign`, `silver_track`, `silver_fill`, `metal_knob`, `metal_knob_big`, `tile_off`, `tile_on`, `q_lock_0`) -> **0 mismatches over every alpha>0 pixel**. Samples: `lock_well` local(100,20) screen(124,438) B=3 t=55.781 v=30.31 -> 5/6-bit level (3,7,3) = RGB565 e8 (24,28,24) matches; `tile_on` local(30,40) screen(39,78) B=9 t=151.406 v=(41.92,102.73,223.46) -> (5,25,27) = (41,101,222) matches; `silver_track` local(100,7) screen(115,135) B=5 t=87.656 -> (3,7,3) matches; `metal_knob_big` local(10,10) screen(25,454) B=11 t=183.281 -> (22,44,22) matches.
- Banding check on new gradient `png565` (interior columns, opaque pixels; max vertical run of one 565 value, max consecutive fully single-colour rows, rows mixing >1 level, distinct 565 colours): `lock_well` 8 px / 2 / 48 of 56 / 19; `lock_knob` 5 / 2 / 46 of 48 / 63; `silver_track` 2 / 1 / 10 of 14 / 14; `silver_fill` 2 / 0 / 14 of 14 / 26; `metal_knob` 5 / 0 / 24 of 26 / 47; `metal_knob_big` 5 / 0 / 28 of 30 / 50; `tile_off` 9 / 2 / 56 of 72 / 65; `tile_on` 6 / 1 / 59 of 72 / 91; `q_lock_0` background sides 8 / 1 / 52 of 64 / 45-47. No 8-step dead bands: every gradient mixes 5-bit levels in 74-100% of rows (all rows for silver fill/metal knobs), at most 2 consecutive fully single-level rows, and the 4x4 Bayer phases step on every row. `qsign_*`, `lock_sign`, `check_black` are white/flat (anchored == old levels).
- Composite proof vs `q_*`: compositing `tile_off`/`tile_on` + `qsign_*` at +18,+18 with the player's RGB565/5-bit-alpha blend (`mix5`) over all 16 on/off pairs gives 0-2 level difference only at anti-aliased sign edges (66-173 of 15,552 pixels per tile differ, max level difference 2, 6 pixels across all 16 tiles differ by 2 levels, mean 0.0055-0.0154; >99.99% pixels within 1 level; interiors/base exact). Difference is quantization order (separate RGB565 sprites + 5-bit alpha mix vs one 4x4 down), not geometry/colour. Proof viewed: `r14-art/proof_composite.png` (ours left, scratch-phase q_* right, 16 pairs).
- Strict host compile `ui/ui2_art2.cpp` (`c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic ...` with staged Halo) -> **rc=0, 0 warnings**, object 2,127,520 B.
- Strict MIPS compile (`zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -std=gnu++17 -Wall -Wextra -Wpedantic ...`) -> **rc=0, 0 warnings**, object 2,303,384 B.
- `HIBY_BUILD_DIR=$SCR/build app/halo/port/build.sh host --compile-only` -> rc=0, 31 sources compiled (only pre-existing vendor `HALO_INLINE` redefinition warning; count reflects concurrent tree sources).
- Host C++ check linked with generated `ui2_art2.cpp`: `sprites=214 bytes=2051176 budget=2097152 checks_bad=0`; all 214 lookups and metas match manifest, runtime bytes/macros match, nullptr/missing lookups null, new sizes verified, `q_bt_0`/`q_wifi_1` correctly absent.
- Manifest: 290 old entries 0 mismatches; 326 total (36 added = 20 packed new + 16 reference `q_*`). Old `png565` 289/290 byte-identical, only `bar_dark` changed (unchanged from previous approved state; old path still used).
- Not run: full hosttest, HIBY_CORE=1, full MIPS link, device/adb, panel timing/brightness, UI integration wiring.

## 5. Coordination

- ui3-r14-now: round-1 names unchanged and packed: `lock_well` 312x56, `lock_knob` 64x48, `lock_sign` 16x16, `silver_track`/`silver_fill` 330x14 (for 276x14 volume line use `ui2_nine_draw(pic, x, y, 276, 14, 7, 7, 14, 0)`), `metal_knob` 26x26, `metal_knob_big` 30x30, `check_black` 24x24; `bar_dark` neutral `3B3B3B->2E2E2E` opaque; `sym_speaker_3` stays 32x32 white (tint for blue). Quick-panel art now packed: `tile_off`/`tile_on` 72x72 + `qsign_*` 36x36 (30x30 lock) + `q_lock_0` 64x64 per contract above. New gradients are screen-anchored per UI3 SPEC; sizes/bytes unchanged.
- Team A: quick-panel tile backs + signs are packed and ready for round 2 with exact placement above; precomposed 72x72 `q_*` are not packed.
- Hosttest: 214 packed names (202 previous + 12 added: `tile_off`, `tile_on`, 9 `qsign_*`, `q_lock_0`); `q_bt_0`/`q_wifi_1` etc absent by design.
