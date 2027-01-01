# halo-font-fallback — round 3 report

Role: `halo-font-fallback` (session `ses_d2d6e9139ffe7CVIbGHJhUxnAL`). Date 2027-01-02.
File written: `docs/halo-port/FONT-FALLBACK.md` and this report. **Plan only** — no font
assets, generator, Halo patch or UI code modified; no commit/push.

Static/host only: no adb, device, emulator or flashing. `~/hub/PopkaStudio` was read-only; its
`.env`/`studio`/secrets were not touched. No writes to assets, `dumps/`, `emu/`,
`re/ghidra-proj/`, `.bus/` or other agents' files.

## Inputs read

`AGENTS.md`; `app/halo/port/assets/{halo.conf,gen_assets.sh,halo_assets.h,.cpp,tools/halo_assets.py}`;
`app/halo/port/reports/halo-assets.md`; `docs/halo-port/{fonts-assets.md,PORT-SPEC.md}`;
`docs/design/{UI-DESIGN-PRINCIPLES.md,ARCHITECTURE.md,MEASURED-DISPLAY.md}`;
`docs/design/research/fonts-text.md`; `docs/re/p44-i18n.md`; Halo `Halo.h` /
`halo_draw.cpp`; existing patch `0002-utf8-overread.patch`.

## Measurements performed (host only)

Using `app/halo/port/assets/tools/halo_assets.py` functions (`render_glyph`, `trim`, `q4`,
`pack4`) with the PopkaStudio venv Python (read-only interpreter, no repo writes) and
`NotoSansCJKsc-Regular.otf` v2.004 (OFL 1.1, local copy), cross-checked against a real
generator run:

- Exact current assets parsed from `halo_assets.cpp`: **359,556 B = 351.1 KiB** (fonts 313.8
  KiB incl. 4-byte codes/16 B headers, icons 37.3 KiB, aliases 96 B). Generator's summary
  undercounts by 8,540 B.
- Inter cmap: 2,852 codepoints; 249 in U+0400–052F; 66 baked (basic Russian + Ёё); 32 modern
  Slavic extras missing. Incremental cost: **24,144 B (23.6 KiB)** for 4 faces; full Cyrillic
  **147,913 B (144.4 KiB)**; 33 Cyrillic caps in `inter_64` **39,184 B (38.3 KiB)**.
- CJK per-glyph mean at 18/23/28 px (incl. 24 B fixed): Han 219.2/327.1/444.9 B; Hangul
  197.5/281.5/381.1 B; kana 176.6/253.2/347.5 B; CJK punct 136.1/191.0/254.0 B.
- 3-size subset totals (raw `.rodata`): SC 3,500+punct **3.35 MiB**; SC GB2312 6,763+punct
  **6.44 MiB**; JP 2,136+kana+punct **2.19 MiB**; JP JIS L1 2,965+kana+punct **2.98 MiB**;
  KR KS X 1001 2,350+punct **1.96 MiB**; all three common **7.50 MiB** (23/28 only 5.83 MiB;
  + separate `23_sb` copies 9.97 MiB); full union Han 20,976 + Hangul 11,172 + kana + punct
  **29.48 MiB** (estimated from 1,049 Han / 1,118 Hangul samples).
- Compression proxy `zlib -9`: current Inter bits+ext 26.0%; dense SC L1 23 px bits+ext 48.2%.
  Estimate ~50–65% on LZO UBIFS -> ~3.8–4.9 MiB for the all-three common plan; full CJK
  ~15–19 MiB exceeds ~12.8 MiB stock UBIFS headroom.

## Recommendation in one paragraph

Add the 32 Slavic Cyrillic codepoints to all four Inter text faces (+23.6 KiB) and a small
fallback patch (`0005`, proposed) with a resolver covering all Halo text paths plus a visible
tofu replacement box (advance 11/14/17 px). For CJK: if self-contained SD-free titles are
required, bake **one** language's common subset at 18/23/28 (SC 3.35 / JP 2.19 / KR 1.96 MiB
raw); all three (7.50 MiB raw, ~30–38% of stock headroom) only if the owner accepts it; skip
23_sb duplicates and consider 23/28 only (5.83 MiB). For full coverage prefer runtime
FreeType + ≤1 MiB LRU cache over stock Apache/OFL rootfs fonts (or SD-loaded precompiled Halo
masks), not full CJK embedding (29.48 MiB) and not compressed `.rodata`. Licences: Inter and
Noto are OFL 1.1; never copy stock `msyh.ttf` or other rootfs fonts into the repo.

## Checks run / not run

- Ran: host Python measurements (generator functions + cmap parser), generator cross-check on
  a 9-glyph temp manifest in a temp dir, `zlib` compression ratio, exact `halo_assets.cpp`
  array parse. Temp work stayed under `/private/var/folders/.../opencode/fontplan`.
- Not run: any on-device rendering/RSS/CPU measurement, any asset regeneration in the repo,
  any code changes. `#509` no-new-state-tests rule respected (no tests added).
