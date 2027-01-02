# Round 13 icons: r-icons recipe + look-check rows 1..13 into make_art, re-bake ui2_art2

Role `ui3-r13-icons` (opencode), base HEAD `7d94c86`, date 2027-01-02.
Host only: no adb/USB/device, no commit/push, no Apple pictures/fonts/screenshots read, copied or committed.
Art proof pictures are in scratch only (paths below). Measured unless marked (source)/(proposed).

## 1. Owned files changed

| File | Bytes | Change |
|---|---:|---|
| `app/halo/port/assets/ui2/make_art.py` | 50,573 | r-icons BODY + UP glass model, coded 4x4 down for signs, new small signs/status/battery/knob, switch grip removed, sheet font fallback |
| `app/halo/port/assets/ui2/glyphs.py` | 20,999 | own sharp sign geometry for all ICONS + SMALL signs + new sharp 16x16 STATUS shapes; look-check rows 1..13 |
| `app/halo/port/assets/ui2/parts.py` | 7,742 | `list_shuffle` flat list style; `mark_playing` near-black 222222 |
| `app/halo/port/assets/ui2/sheet.py` | 4,799 | contact sheet rows follow PAIRS count (26 icons) |
| `app/halo/port/assets/ui2/mock.py` | 14,277 | ship STATES includes charge batteries, pause, connected Bluetooth, list_settings; Heros fallback font |
| `app/halo/port/assets/ui2/mock_base.py` | 17,510 | bar draws charging battery (bolt inside), no bolt beside; kern guard for Heros OTF without GPOS |
| `app/halo/port/assets/ui2/mock_screens.py` | 32,604 | Music menu Now Playing row has no left sign and text at x 16 |
| `app/halo/port/ui/ui2_art2.h` | 1,052 | GENERATED: 194 sprites, packed 1,904,115 B, module 1,917,623 B |
| `app/halo/port/ui/ui2_art2.cpp` | 7,184,868 | GENERATED: 194 zero-copy `Ui2Pic` sprites (75,526 lines) |
| `app/halo/port/reports/ui3-r13-icons.md` | - | this report |

Not edited: fonts/assets fonts, `ui2_widgets.*`, `ui2_screens_*`, hosttest, app/core, docs/design/ui3, vendor, build.sh, `tools/ui2_pack2.py` (unchanged; it already handled all new names and manifest fields).
Concurrent font-role edits to `assets/ui2/NOTICE`, `cut_fonts.py`, fonts etc. were left alone. Not committed. `__pycache__` removed.

## 2. Icon model (r-icons.md section 5, look-check wins)

- Replaced old PAIRS/gloss/side-dark/lip/contact-shadow icon body with the measured `BODY` (t stops 31,41,51,56,61,66) and `UP` glass table (6 heights x 3 side distances, mixed by `u^2`), exactly as the r-icons script.
- Layers per disc: shadow disc r41 +7 px sigma7 at 33% black; BODY glow; UP glass above the hard gloss line `v = 1.5 - 6 (u/42)^2` (1.5 px edge); sign shadow (0.9 down sigma0.9 30% + sign sigma1.6 14%); sign gradient; rim light by angle; 1.05 px pure-body outline (0.88 for white disc); white disc dark ink + 90% white lip under it.
- Coded-value 4x4 averaging (`down_premul`) for icons/signs/knob/status/list signs instead of linear-light averaging (white-on-black now ~128, not ~188).
- Disc stays D=108 at +16,+8 inside the 140 picture; RGB565 dither/quantisation unchanged.
- Colour families only the ten allowed; Home mapping: Music orange, Now Playing blue, Playlists violet, Folders light, Equalizer slate, Settings black, Favourites red, Recent white, Search violet, Bluetooth blue, Wi-Fi sky, USB slate. Extras generated: lock black, cover_flow light, clock white, songs/albums/artists/genres orange (library), album_artists orange, queue blue, diagnostics slate, storage brown, sleep black, about white, spare brown. No green/pink/teal/olive families.
- The two big charging discs (`charge_empty`/`charge_full` 256x256, green battery level) are not app icons and are kept on their previous look (`charge_disc`) so wallpapers/panels/charging page stay stable.
- Measured against the r-icons proof discs (12 Home icons, sign pixels and 5px dilation excluded): mean/pixel diff **0.06 of 255** (max 0.43), i.e. same glass/body/shadow. Whole-disc diffs on music 6.88, folders 4.18, favourites 5.68, settings 1.14 are the intended sign/size changes.

## 3. Look-check section 3 rows 1..13 (measured on generated PNGs)

| Row | Change implemented | Measured result |
|---:|---|---|
| 1 | Transport play 44x45, pause 32x45, prev/next 40x34, sharp steel | alpha/ink boxes exactly **44x45**, **32x45**, **40x34**, **40x34**; pictures stay 56x56 |
| 2 | Music sign | **46 x 64 px** ink box (was ~48x58) |
| 3 | Music note heads | ellipse rx8.6 ry5.6 units tilted -20 -> rotated bbox 16.67x12.04 units = **18.0 x 13.0 px** |
| 4 | Music beam/stems | beam vertical 14.8 units = **16.0 px**, stems 3.7 units = **4.0 px** |
| 5 | Folder less area; back sheet 4 px line | back line 3.7 units = **4.0 px**; front sheet height reduced 24.3->20 units: white area **13.8%** of disc vs proof 16.8% (~18% less) |
| 6 | Favourites heart 48x41 px | ink box **48 x 41 px** (was ~53x46; about 21% less area) |
| 7 | List signs lighter top | flat blue-grey gradient **9399A2 top -> 747A82 bottom**, no shadow, sharp shapes |
| 8 | Artists side view + stand 2 px | side profile with nose/chin facing mic; stand 1.85 units = **2.0 px**; bbox 61x52 px (57x48 units) |
| 9 | List gear solid 8 fat teeth below 36 px | `list_settings`/`_sel` solid 8-tooth gear with hole, **28x28 px** in 36x36 box; Home Settings stays thin ring gear |
| 10 | Clock numerals | own-digit paths **12 / 3 / 6 / 9**, height 11.1 units = **12.0 px**, ink **2A2C2F**; 8 dots, hands and centre ring |
| 11 | Labels/time proof | art only; mock proof rendered with current ui-heros fonts, 41 screens 0 problems; font choice owned by ui3-r13-fonts |
| 12 | Steel top | row 6 **FFFFFF (255)**; row 7 **E5/230 (E6)** -> row 27 B9/185 (B8); hard pixel step at half -> row 28 **8F/144**, then A9/A9 (145..168) bottom; no blended step row |
| 13 | Settings gear | 12 teeth kept; tip radius 28.6 -> **28.0 units** (shortened 0.6 px = 0.56 units); ring r20.6 w5.8 |

Other sign sizes measured: Now Playing ring 60x60 px (55 units), Playlists 58x54, Equalizer 62x56, Settings 60x60, Recent 63x56, Search 55x54, Bluetooth 33x62, Wi-Fi 58x46, USB 30x62, Lock 36x54, Cover Flow 68x42, Clock 84x87, Songs 32x60, Albums 55x56, Artists 61x52, Genres 54x57 px (all at D=108; 1 unit = 1.08 px).

## 4. Small signs, status, battery, knob, switch, lists

- Transport symbols use steel gradient and exact sizes above; white/blue control signs use r-icons pixel-frame shapes: repeat **30x24**, shuffle **33x23** (solid core 23 px + antialias edge), list **28x19**, heart 28x24 (`sym_heart_on` now blue, not red), repeat_one derived from new repeat + own "1".
- Knob and knob_small use the r-icons turned-metal wedge formula; pictures stay 38x38 and 26x26 with instruction center preserved.
- Switch knob grip lines deleted; pictures stay 62x36.
- Batteries: square corners; existing `battery_{light,dark}_{0,10,20,40,60,80,100}` kept as non-charging. Added 14 charging sprites `battery_{light,dark}_charge_{0,10,20,40,60,80,100}` (same 28x16 with dark bolt polygon inside the level). `stat_bolt_{light,dark}` kept for compatibility.
- Status 16x16: `stat_play_light`/`stat_pause_light` blue glass gradient 7699DB -> 447FE7 -> 315EB1 with 1 px white below; `stat_play_dark`/`stat_pause_dark` white; `stat_bluetooth_light` grey on, `stat_bluetooth_connected_light` light blue (8FD8FF->3A9BF2), `stat_bluetooth_dark` and `stat_bluetooth_connected_dark` white; sharp play 13x13, pause bars 12x13, Bluetooth mitered, bolt. Added `stat_pause_light/dark` and `stat_bluetooth_connected_light/dark` (previously unshipped).
- `list_now_playing` and `list_now_playing_sel` are valid fully transparent 36x36 pictures (0 runs, 0 px, 0 alpha) so current UI draws nothing until integration removes the draw and moves text to x16. Other list signs use the icon shapes flat blue-grey; `list_shuffle` flat list style 29x20 px; `mark_playing` near-black 222222.
- `list_settings`/`list_settings_sel` (solid 8-tooth gear) are now packed too (cheap, 2,972/3,102 B arrays) though current UI has no Settings list row.
- Extra art icons `icon_lock`, `icon_cover_flow`, `icon_clock`, `icon_spare` plus `small_*` and `list_*` for the four new names are emitted by `make_art.py` (manifest 290 pictures vs 258 before) but not packed. Existing unshipped `icon_artists/albums/songs/genres/...` remain emitted too.

## 5. Packer, budget and manifest

Generation (measured, rc=0):

```sh
uv run --script app/halo/port/assets/ui2/make_art.py $SCRATCH/ui3/r13-art/art --no-sheet
# 290 pictures, 1832688 pixels
uv run --script app/halo/port/assets/ui2/mock.py $SCRATCH/ui3/r13-art/mock --art $SCRATCH/ui3/r13-art/art
# 41 screens, 0 problems; 194 pictures; ship: 996716 bytes (estimated pixels), ship_big: 751040
python3 -I app/halo/port/tools/ui2_pack2.py --src $SCRATCH/ui3/r13-art/mock/ship \
  --src $SCRATCH/ui3/r13-art/mock/ship_big --manifest $SCRATCH/ui3/r13-art/art/manifest.json \
  --out $SCRATCH/ui3/r13-art/out --list
```

| Packed part | Bytes |
|---|---:|
| row_off | 42,552 |
| Ui2Run | 266,844 |
| px | 1,480,018 |
| alpha | 114,701 |
| **arrays (`UI2_ART2_PACKED_BYTES`)** | **1,904,115** |
| Ui2Pic structs (194 x 24) | 4,656 |
| Ui2PicMeta structs (194 x 20) | 3,880 |
| entries (194 x 12) | 2,328 |
| names | 2,644 |
| **module total (`UI2_ART2_BYTES`)** | **1,917,623 (1872.7 KiB)** |
| budget | 2,097,152 |
| headroom | **179,529** |

Before this change the checked-in header had 174 sprites, packed 1,896,263 B, module 1,908,196 B; new module is **+9,427 B** (194 sprites, 28,896 spans, payload 1,566,092 B). All 174 old names are present (0 missing); manifest fields (`w,h,slice_l/r/t/b,pad,repeat,disc,disc_x,disc_y`) are identical for all 258 old entries (0 mismatches); all 194 packed metas match manifest (0 mismatches).

Unchanged sprites (measured pixel-identical to baseline ship, 75): wallpapers (incl. wall_graphite), panels (`card_*`, `dialog`, `field`, `toast`, `volume_panel`, `index_tile`, `cover_shadow_light`), bars, buttons, covers, row strips, tracks/vtrack, `sheet_row`, `strip_tool`, `index_strip`, `busy_*`, `go_blue`, `row_arrow*`, `well`, etc. Changed groups (99) are only icon/sign/small-sign/switch/knob/battery/status/press symbols and list symbols: icon 12, list 21, sym 17, stat 6, battery 14, bar_back 2, big_speaker 5, check 2, key 2, knob 2, mark 3, press 2, sign 8, switch 2, toast_check 1.

## 6. Verification (measured, host only)

- Determinism: two full `make_art.py --no-sheet` runs into `art` and `art_det` produced byte-identical png/png565/manifest (`ART_DET_OK`); two `ui2_pack2.py` runs produced byte-identical `ui2_art2.h/.cpp` (`PACK_DET_OK`); repo files match scratch (`REPO_MATCH`).
- Strict host compile of `ui/ui2_art2.cpp`: `c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas ... -c` -> **rc=0, 0 warnings**, object 1,987,096 B.
- Strict MIPS compile of `ui/ui2_art2.cpp`: `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -std=gnu++17 -Wall -Wextra -Wpedantic ... -c` -> **rc=0, 0 warnings**, object 2,149,476 B.
- `app/halo/port/build.sh host --compile-only` (HIBY_BUILD_DIR scratch) -> **rc=0**, 29 sources compiled (only pre-existing vendor `HALO_INLINE` redefinition warning).
- Tiny host check linked with generated `ui2_art2.cpp`: 194 lookups and metas valid, runtime bytes/macros equal (1,917,623 <= 2,097,152), nullptr/missing lookups null, 9-slice checks (`card_white` 18/18/18/18, `card_dark` 22/22/40/36), icon meta (disc 108 at 16,8, 140x140), `checks_bad=0`. `list_now_playing`/`_sel` parsed runs=0 px=0 alpha=0.
- Generated `ui2_art2.cpp` static_asserts: `sizeof(Ui2Run)==12`, `UI2_ART2_BYTES <= UI2_ART2_BUDGET`; packer rejects non-RGB565 pixels and exited 0.
- Proof images in scratch (never committed): `/private/tmp/claude-501/s/856056528683/scratchpad/claude/ui3/r13-art/proof/{home_1_vs_ref.png,home_2_vs_ref.png,extra_vs_ref.png,small_vs_ref.png}` (left ours, right r-icons proof home/extra/small; all own-generated, no Apple pixels; `before_after_real.png` not copied). Viewed all four: colours/glass match, signs show the look-check corrections (larger 44x45 play, taller Music, smaller Folder/Heart, numerals, side-view singer, solid list gear, flat list signs, steel transport). Also mock screens home_1/home_2/music_menu/now_playing/charging inspected (scratch `r13-art/mock/`).
- Not run: full hosttest, `HIBY_CORE=1`, full MIPS link, device/adb, panel timing/brightness, UI integration changes.

## 7. Coordination and gaps for integration

Posted on trochia #1010 (all), #1031 (hosttest), #1032 (fonts) and answered ui3-r13-integration #1029 with final sha256, exact names/sizes/placement (no renames; 20 added shipped sprites).

Integration still to do (outside this role):
1. `ui2_screens_home.cpp`: update `fallback_rgb` to the new body colours (used only if packed `icon_*` lookup fails): Music E27B02, Now Playing 267AF0, Playlists A741DA, Folders 25B7F4, Equalizer 4F637D, Settings 262E30, Favourites CD2B20, Recent E4E4E4, Search A741DA, Bluetooth 267AF0, Wi-Fi 0F95E0, USB 4F637D.
2. `ui2_widgets.*`/`ui2_app.cpp` bar: use `stat_pause_{light,dark}` when paused; use `stat_bluetooth_connected_{light,dark}` when connected; use `battery_{light,dark}_charge_{bucket}` when charging instead of drawing `stat_bolt_*` beside the battery (old `stat_bolt_*` and `battery_*` remain valid for compatibility). Cable-in-lit "only the bolt" can use the charge battery or old bolt sprite.
3. `ui2_screens_library.cpp` Music menu: drop the left `list_now_playing` draw (sprite is transparent now) and put Now Playing title/sub at x16 like other sign-less rows; other rows stay at x60. Mock `music_menu` already does this.
4. Optional: `list_settings`/`list_settings_sel` are now available via `ui2_pic` (solid 8-tooth gear); extra `icon_lock/cover_flow/clock/spare` are generated by `make_art.py` but not packed (budget headroom 179 KB; packing all 8 extra 140x140 discs would not fit safely, and UI3-SPEC defers their pages).
5. `mock.py`/`make_art.py` font fallbacks now pick current `ui-heros-*` fonts because Inter was removed by ui3-r13-fonts; mock style table sizes/colours remain for the font/integration round to update.
