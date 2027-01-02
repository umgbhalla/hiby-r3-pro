# Round 13 fonts: TeX Gyre Heros + Arimo fallback, styles and licences

Role `ui3-r13-fonts` (opencode), base HEAD `7d94c86`, date 2027-01-02.
No commit/push, no device/adb/USB, no Apple font/picture/screenshot, no GPL/LGPL.
`measured` = host command/harness below; `observed` = read in source/docs;
`proposed`/`not run` marked.

## 1. Result

- Baked 8 faces from cut `ui-heros` (TeX Gyre Heros 2.004) unhinted:
  Bold 22/19/16, Regular 20/16, Bold 40/64, Regular 76. No autohint, no kerning,
  no gamma/thickening, whole-pixel advances, line = round(1.15*size), ascent =
  1.00*size (r-fonts + look-check rows 3/4/7). The baked mark glyphs and the
  Vietnamese/Greek/Cyrillic/sign fallback marks render fully in banded and
  unbanded draws for every baseline modulo 16 (harness below).
- Fallback: missing Latin/Vietnamese from cut `ui-heros` (1.00); Greek/Cyrillic/
  signs from cut `ui-arimo` (1.04); CJK/Korean/Thai stay on `/usr/resource/fonts`
  as before. `halo_fallback_inter.cpp`/`fallback_inter.py` replaced by
  `halo_fallback_fonts.cpp`/`fallback_fonts.py`. Inter font source, licence,
  baked data and legacy `halo_assets` font data are gone; legacy `halo_assets`
  now holds Font Awesome icon masks only.
- Styles: new faces/colours/shadows/greys (`UI2_TS_SUB_SETTINGS`,
  `UI2_TS_BAR_DARK_NP`), base lines bar 23 / one-line row 40 / two-line 27,50 /
  44px panel 53,71 (NP 3-line 51/70/88 owned by `ui3-r13-now`).
- Licences: GUST Font License 1.0, LPPL 1.3c, Arimo OFL 1.1, change note/links/
  hashes and both canonical + fallback cut font files are next to the font data
  in `app/halo/port/assets/fonts/`.

## 2. Files changed / added / removed

Owned font work:

| File | Change |
|---|---|
| `app/halo/port/tools/ui2_fonts.py` | now bakes `ui-heros` unhinted faces; new names; line 1.15*size; deterministic; no Inter/Pillow dependency |
| `app/halo/port/tools/fallback_fonts.py` | new: packs Heros+Arimo fallback cuts into `halo_fallback_fonts.cpp`; `--cuts` rebuilds cuts from official originals |
| `app/halo/port/tools/fallback_inter.py` | deleted (Inter) |
| `app/halo/port/ui/ui2_fonts.h/.cpp` | regenerated: 8 faces, 200 text glyphs/face, line/ascent table |
| `app/halo/port/ui/ui2_widgets.h/.cpp` | style table, new enum styles, bar baseline 23, row one-line 40, dark bar variant |
| `app/halo/port/halo_fallback.cpp/h` | Heros/Arimo faces, Arimo scale 1.04, stem threshold 0.11*size; comments updated |
| `app/halo/port/halo_fallback_inter.cpp` | deleted |
| `app/halo/port/halo_fallback_fonts.cpp` | new generated data: 4 arrays (Heros reg/bold, Arimo reg/bold) |
| `app/halo/port/assets/fonts/ui-heros-{Bold,Regular}.otf` | new cut files, 529 letters each |
| `app/halo/port/assets/fonts/ui-arimo-{Bold,Regular}.ttf` | new cut files, 672 letters each |
| `app/halo/port/assets/fonts/ui-heros-fb-{Bold,Regular}.otf` | new fallback cuts, 375 letters each |
| `app/halo/port/assets/fonts/ui-arimo-fb-{Bold,Regular}.ttf` | new fallback cuts, 1176 letters each |
| `app/halo/port/assets/fonts/GUST-FONT-LICENSE.txt` | GUST 1.0 text |
| `app/halo/port/assets/fonts/LPPL-1.3c.txt` | LPPL 1.3c text |
| `app/halo/port/assets/fonts/OFL-Arimo.txt` | Arimo OFL 1.1 text (official Google Fonts file) |
| `app/halo/port/assets/fonts/FONT-CHANGES.md` | new change note: sources, URLs, hashes, cut counts, LPPL 6/7, "drawn as 4-bit pictures", not supported |
| `app/halo/port/assets/fonts/Inter-*.ttf`, `LICENSE-Inter.txt` | deleted (all 5 TTFs + licence) |
| `app/halo/port/assets/ui2/NOTICE` | rewritten for ui-heros/ui-arimo; no Inter shipped |
| `app/halo/port/assets/README.md` | font/licence section rewritten; UI2 fonts vs legacy icon masks |

Needed for complete Inter removal / callsites (outside the narrow owned list,
reported here explicitly):

| File | Change |
|---|---|
| `app/halo/port/ui/ui2_app.cpp` | direct lookups `bold17`->`bold19`, `reg15`->`reg16`; `s.dark_above=true` for NOW_PLAYING/QUEUE |
| `app/halo/port/ui/ui2_screens_settings.cpp` | all settings/BT/Wi-Fi second lines use `UI2_TS_SUB_SETTINGS`; one-line row 39->40; direct `reg15`->`reg16`; timezone max width 90->110; About label "Heros (GUST), Arimo (OFL)" |
| `app/halo/port/assets/halo.conf`, `halo_assets.h/.cpp`, `tools/halo_assets.py` output | legacy manifest/regenerated assets now Font Awesome masks only (Inter fonts/gl_r aliases removed); source shrank 1,368,138->167,674 B, generated data 351,016->36,244 B |
| `app/halo/port/assets/verify_assets.cpp.in` | checks legacy icon masks only |
| `app/halo/port/ui/ui2_demo.cpp`, `ui2_draw_test.cpp` | hidden demo/old test use `ui2_font("reg16")` instead of deleted `inter_18` |
| `app/halo/port/ui/halo_music_ui.h` | comment "Inter art" -> "glass art" |
| `app/halo/port/assets/ui2/mock.py`, `cut_fonts.py` | mock defaults/doc point at `ui-heros`; old Inter cutter is a pointer to `fallback_fonts.py --cuts` |

`assets/ui2/make_art.py` is owned by `ui3-r13-icons` and still has two Inter
mentions in comments/default `--font`; notified on trochia (#1011, and the
round-13 notification), not edited here. `hosttest/hosttest.cpp` is owned by
the hosttest agent and still uses `inter_18`/old style indices; notified, not
edited here. `docs/design/ui2` and old `reports/` are historical and unchanged.

## 3. Font byte sizes (before -> after)

Baked UI2 data (32-bit target layout: bits+ext+codes+masks+header) — measured:

| Face | Old Inter face | Old B | New Heros face | New B |
|---|---|---:|---|---:|
| Bold 22 | — | — | `bold22` | 30,524 |
| Bold 19 | — | — | `bold19` | 24,904 |
| Bold 16 | — | — | `bold16` | 20,348 |
| Regular 20 | — | — | `reg20` | 25,908 |
| Regular 16 | — | — | `reg16` | 19,606 |
| old Bold 12/14/17/20, Reg 15/17 | 6 faces | 118,240 | removed | — |
| Bold 40 | `bold40` | 5,110 | `bold40` | 5,006 |
| Bold 64 | `bold64` | 40,619 | `bold64` | 39,824 |
| Regular 76 | `reg76` | 12,410 | `reg76` | 11,715 |
| **All baked** | 9 faces / 177,379 | | 8 faces / **177,835** | (+456 B) |

(Old numbers from `reports/ui2-art-fonts.md`; new from `ui2_fonts.py` output.
r-fonts estimated 180,734 B for 206 glyphs/face; actual Heros cut has 200 of
the requested codepoints because NBSP, `−`, `←↑→↓` are not in the Heros cut and
come from Arimo fallback.)

Fallback / source files — measured:

| Item | Before (Inter) | After (Heros+Arimo) | Delta |
|---|---:|---:|---:|
| fallback embedded data | 190,884 B (95,128+95,756) | 271,728 B (Heros 39,356+39,668; Arimo 96,008+96,696) | +80,844 B |
| fallback generated `.cpp` | 569,122 B | 854,564 B | +285,442 B |
| baked `ui2_fonts.cpp` | 667,874 B | 673,723 B | +5,849 B |
| **shipped UI2 font data** | **368,263 B** | **449,563 B** | **+81,300 B (+22.1%)** |
| legacy `halo_assets` baked data | 351,016 B (Inter legacy fonts + icons) | 36,244 B (icons only) | -314,772 B |
| cut font files in repo | 5 Inter TTFs ~1,736 KB | 8 ui-heros/ui-arimo cuts 472,876 B | |

Cut fonts (sha256 in `FONT-CHANGES.md`): ui-heros 50,168/49,716 B (529
letters), ui-arimo 50,852/50,412 B (672), ui-heros-fb 39,668/39,356 B (375),
ui-arimo-fb 96,696/96,008 B (1,176). Files are deterministic to rebuild
(`fallback_fonts.py --cuts` byte-identical on rerun).

## 4. Metrics (measured)

Baked face metrics (new; `ui2_fonts.py` + harness):

| Face | size | line | ascent | glyphs |
|---|---:|---:|---:|---:|
| bold22 | 22 | 25 | 22 | 200 |
| bold19 | 19 | 22 | 19 | 200 |
| bold16 | 16 | 18 | 16 | 200 |
| reg20 | 20 | 23 | 20 | 200 |
| reg16 | 16 | 18 | 16 | 200 |
| bold40 | 40 | 46 | 40 | 16 |
| bold64 | 64 | 74 | 64 | 42 |
| reg76 | 76 | 87 | 76 | 14 |

Widths before (old face) -> after (new face), `halo_text_width` measured on old
and new baked arrays:

| Text | Old | New | Change |
|---|---:|---:|---:|
| "Now Playing" bar | 105 (B17) | 115 (B19) | +9.5% |
| "Recently Played" bar | 138 (B17) | 149 (B19) | +8.0% |
| "All of the People" row | 161 (B20) | 169 (B22) | +5.0% |
| "Composers" row | 113 (B20) | 120 (B22) | +6.2% |
| "Paradise - Coldplay" sub | 153 (R17) | 173 (R20) | +13.1% |
| "Connected, LDAC" sub settings | 143 (R17) | 160 (R20) | +11.9% |
| "Unavailable on this hardware" | 229 (R17) | 256 (R20) | +11.8% |
| "When nobody touches it" head | 172 (B14) | 225 (B19) | +30.8% |
| "Copy songs to the memory card," note | 226 (R15) | 228 (R16) | +0.9% |
| "Scan Now" button | 84 (B17) | 93 (B19) | +10.7% |
| "Raise volume limit?" dialog | 165 (B17) | 180 (B19) | +9.1% |
| "Charlie Brown" NP title | 137 (B20) | 130 (B19) | -5.1% |
| "Angus & Julia Stone" NP sub | 158 (R17) | 156 (B16) | -1.3% |
| "-3:11" NP time | 32 (B14) | 37 (B16) | +15.6% |
| "No Memory Card" empty | 166 (B20) | 154 (B19) | -7.2% |
| "Put in a card with music." empty_s | 162 (R15) | 172 (R16) | +6.2% |
| "UTC-12:00" | 83 (R17) | 97 (R20) | +16.9% |
| "OFF" switch | 29 (B14) | 32 (B16) | +10.3% |
| "12:59" clock | 187 (R76) | 189 (R76) | +1.1% |
| "78 %" huge | 96 (B40) | 91 (B40) | -5.2% |
| "W" tile | 66 (B64) | 60 (B64) | -9.1% |

Width checks: no overflow for 31 representative labels vs their app max widths
(harness list); row literals in settings checked; long titles still fade/ellipsis
inside max_w (ellipsis ret <=120 and ink max x=... harness pass); timezone max
width raised 90->110 because `UTC-12:00` measured 97 (only fixed-label overflow
found in owned files). Home label "Recently Played" 149 <=156. Bar "Now Playing"
115 <=250, "Recently Played" 149 <=250. About licence string 251 <=298.

Fallback/script coverage measured in harness:
- `stem('l')` measured: bold22 3.07 (13.9%), bold19 2.67 (14.0%), bold16 2.27
  (14.2%); reg20 1.67 (8.3%), reg16 1.33 (8.3%). Threshold in
  `halo_fallback.cpp` is 0.11*size (changed from initial 0.15 after this
  measurement; bold now selected for bold faces, regular for regular).
- Greek `Μάνος Χατζιδάκις, Live`, Cyrillic `Кино & Tide 1988`, Vietnamese marks
  `AẠ Ế Ộ Ỵ Ẩ Ậ Ẫ Ấ Ề Ể Ễ Ệ Ố Ồ Ổ Ỗ Ợ Ớ Ờ Ở Ỡ Ụ Ủ Ứ Ừ Ử Ữ Ự Ỳ Ỷ Ỹ Ỵ`, signs
  `←→↑↓−` rendered in ROW/BAR/NP_TITLE/NP_SUB/SUB/NOTE at baselines 96..111:
  banded (16-row Halo bands) == unbanded 1-band draw in every case (0 px diff)
  and all have ink. Greek/Cyrillic cap height within 3 px of Latin in the same
  style; Arimo drawn at 1.04.
- Shadow direction verified with pixel bounds: NP_TITLE/NP_SUB/BUTTON/DIALOG/
  BAR_DARK_NP/ROW_SEL shadow above ink; LABEL/BAR_DARK/KEY/BUTTON_DARK shadow
  below ink. Head/note have no shadow (metadata 0).
- Row helper equals direct text at y+40 (one line) and y+27/50 (two lines);
  bar title/time equals direct text at baseline 23; `dark_above` selects
  BAR_DARK_NP, default selects BAR_DARK.
- Tabular DUR/NP_TIME equal widths; all 35 styles match exact font/colour/
  shadow/alpha/tabular table.

## 5. Licences / compliance

- `assets/fonts/GUST-FONT-LICENSE.txt` (GUST 1.0 = LPPL 1.3c+),
  `LPPL-1.3c.txt`, `OFL-Arimo.txt`, `FONT-CHANGES.md`.
- Change note names our modified font `ui-heros` (and `ui-arimo`), states the
  fonts/letters were cut/drawn as 4-bit pictures, not supported by authors
  (LPPL 6c/7), gives download links for TeX Gyre Heros 2.004 zip and Google
  Fonts Arimo 1.341 (LPPL 6d complete-copy link), source hashes, cut file
  hashes, and says every firmware/app download must also offer cut files,
  notes and links.
- Original Heros files not kept; official zip link + sha256 provided (clause
  6d option). Cut `ui-heros` OTF name tables renamed (family `ui-heros`, full
  names `ui-heros Bold/Regular`, license/copyright name records retained).
- `assets/ui2/NOTICE` and `assets/README.md` updated; no Inter entries remain
  in shipped fonts/README/NOTICE/bake comments. Remaining Inter references:
  historical docs/reports, `hosttest.cpp` (hosttest owner updating), and
  `assets/ui2/make_art.py` (icons owner notified).

## 6. Commands and tests (measured; host only unless noted)

1. Bake + determinism:
   `python app/halo/port/tools/ui2_fonts.py` -> 8 fonts, total 177,835 B;
   re-run to temp dir `cmp ui2_fonts.h/.cpp` -> `FONT_BAKE_IDENTICAL`.
2. Fallback pack + determinism:
   `python app/halo/port/tools/fallback_fonts.py` -> 271,728 B;
   re-run `cmp halo_fallback_fonts.cpp` -> `FALLBACK_IDENTICAL`.
   `fallback_fonts.py --cuts ...` twice -> `CUTS_IDENTICAL` (8 cut files sha256).
3. Temp host harness `/private/tmp/hiby-fonts-build/check_r13.cpp` linked with
   stage host objects (`halo_draw`, `ui2_fonts`, `ui2_widgets`, `ui2_draw`,
   `ui2_art2`, `halo_fallback`, `halo_fallback_fonts`):
   `check_r13: checks=790 fails=0 fallback_drawn=134`. Covers marks/banded
   clipping, Greek/Cyrillic/signs, cap heights, shadow direction, style table,
   widths, ellipsis, row/bar baselines, ARGB bar variant, digit tabular widths,
   bold/regular fallback split. Log: `/private/tmp/hiby-fonts-build/check_r13.log`.
4. Full local build (host and mips) from repo:
   `app/halo/port/build.sh host` rc=0; `app/halo/port/build.sh mips` rc=0;
   both compiled 29 sources and linked `halo_host`/`hibyui`; only pre-existing
   vendor `HALO_INLINE` warning from `halo_draw.cpp`.
   Compile-only host (`HIBY_BUILD_DIR=/private/tmp/hiby-fonts-build`) rc=0;
   mips compile-only rc=0.
5. Strict compile of changed sources (`-Wall -Wextra -Wpedantic`, host clang++,
   mips zig c++ `-mcpu=mips32r2+nomadd4 -static`): 8 changed TUs compiled
   rc=0 with zero warnings (own files). (`halo_fallback_fonts.cpp` has no
   warnings; vendor not counted.)
6. Width sweep script (FreeType advances from checked-in cut fonts against C++
   literal `max_w` calls): 65 literal calls, 0 overflow; row literals scan
   longest 256 <= available widths. One 90 px timezone max raised to 110.

Not run: full `hosttest` (hosttest.cpp still uses removed `inter_18` and old
style indices/geometry; hosttest agent notified with full style/base contract,
expected to update); `HIBY_CORE=1` builds; device/adb; on-device timing/panel
colour; `ui2_draw_test`; `check_ui2_art.sh`; `assets/ui2/make_art.py` re-run
(icons owner).

## 7. Notifications / handoff

- `ui3-r13-now`: answered #1008; now confirmed #1009/#1012/#1014 and updated
  Queue/Song Info 53/71, queue duration y+40, NP 3-line 51/70/88. No edits to
  now.cpp by this role.
- `ui3-r13-icons`: notified #1011 (Inter removed from fonts; mock.py/cut_fonts.py
  updated to ui-heros; make_art.py still has two Inter mentions they own).
- `ui3-r13-hosttest`, `integration`, `hosttest`, `all`: sent full contract
  (#after 1016): new font names, style enum/values, base lines, library +39
  lines still to update (lines 1255,1332,1546-1548), removed `inter_18`/
  `halo_assets` fonts, `ui2_demo` uses `ui2_font("reg16")`, timezone width,
  licences/cut files.
