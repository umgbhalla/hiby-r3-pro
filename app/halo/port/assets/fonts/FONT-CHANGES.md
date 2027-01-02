# Font sources, changes and licences (round 13)

This folder holds the fonts for the HiBy R3 Pro Halo UI2. Nothing here is an Apple font.
The UI bakes glyph pictures from the cut fonts below; `halo_fallback_fonts.cpp` embeds the
fallback cuts.

## Sources (original, unmodified)

| Font | Version | Download | Original file / hash | Licence |
|---|---|---|---|---|
| TeX Gyre Heros | 2.004 | https://www.gust.org.pl/projects/e-foundry/tex-gyre/heros/qhv2.004otf.zip (zip sha256 `755954b7349b803fc1c3d82fe9d9c4f7cf66467af718eaaf4f78ae1a09bf265d`) | `texgyreheros-bold.otf` 135,204 B `b170162835f4efc288886dd4231406dc47e19b614cf4416836635599d44a7d60`; `texgyreheros-regular.otf` 133,600 B `6ae1a09d5a940367b7aaaa91ee8bd8a2c333bfe193e7096e23f931357d62081f` | GUST Font License 1.0 (`GUST-FONT-LICENSE.txt`), i.e. LPPL 1.3c or later (`LPPL-1.3c.txt`) |
| Arimo | 1.341 | https://github.com/google/fonts/tree/main/ofl/arimo | variable `arimo.ttf` from the Google Fonts Arimo folder (OFL 1.1) | SIL Open Font License 1.1 (`OFL-Arimo.txt`), no reserved font name |

The original TeX Gyre Heros files are not stored here; the link to the complete original zip above
satisfies LPPL clause 6d (second option). They are unmodified if downloaded again.

## Changes we made

We cut and renamed the fonts. Our changed fonts are called **`ui-heros`** (TeX Gyre Heros) and
**`ui-arimo`** (Arimo). The names were changed as requested by the GUST Font License. The original
authors do **not** support these modified versions and provide no warranty (LPPL clause 6c).

- **Cut to letters, drawn as 4-bit pictures.** The UI bakes the cut `ui-heros` faces into
  4-bit `HaloMask` glyph pictures in `app/halo/port/ui/ui2_fonts.cpp` (unhinted, no autohint,
  no kerning, whole-pixel advances, line box 1.15 x size). The fallback embeds the `ui-heros-fb`
  and `ui-arimo-fb` cuts in `app/halo/port/halo_fallback_fonts.cpp`; `ui-heros-fb` is drawn at
  1.00 and `ui-arimo-fb` at 1.04 for Greek/Cyrillic/signs. Hinting tables, OpenType layout tables
  and unused glyphs were removed. No outlines were redrawn.
- **Cut files in this folder** (rebuilt by `app/halo/port/tools/fallback_fonts.py --cuts`;
  baked by `app/halo/port/tools/ui2_fonts.py`):
  - `ui-heros-Bold.otf` / `ui-heros-Regular.otf`: 529 Latin + Vietnamese letters (the complete
    TeX Gyre Heros Latin set used by the UI).
  - `ui-arimo-Bold.ttf` / `ui-arimo-Regular.ttf`: 672 Greek and Cyrillic letters.
  - `ui-heros-fb-Bold.otf` / `ui-heros-fb-Regular.otf`: 375 letters, the Latin/Vietnamese/sign
    part Heros has in the fallback ranges.
  - `ui-arimo-fb-Bold.ttf` / `ui-arimo-fb-Regular.ttf`: 1,176 letters, the Greek/Cyrillic plus
    missing Latin/signs part Arimo supplies in the fallback ranges.
- **Change note.** This file is the change note for both fonts (LPPL 6b/7).
- **LPPL clauses 6 and 7 / distribution.** Anyone who receives a firmware or app download with
  these baked letters must also be offered these cut font files, this change note, the licence
  files and the download links. They are kept next to the font data in the repository for that
  reason.
- **Licence texts.** `GUST-FONT-LICENSE.txt` (GUST 1.0), `LPPL-1.3c.txt` (LPPL 1.3c),
  `OFL-Arimo.txt` (SIL OFL 1.1). Font Awesome icons are separate: `LICENSE-FontAwesome-Free.txt`.

Cut file sha256 (built 2027-01-02):

```text
eba77a84812a9985668e6d1eceec15565c93a4ce5c135d264aab596097bc6350  ui-heros-Bold.otf
c6cc0c182e03c911c47138f9092825e2bbefe1fda9d62412c3f6f6c758aa1629  ui-heros-Regular.otf
3cf36af82936e4adaac4b988201300f8139f4a9d0c4b9c3e77183d0c34cede79  ui-arimo-Bold.ttf
c1de1b5b6bb60d8d3abb84edde008869f23559cf79c9a8c02b822932942b7a7b  ui-arimo-Regular.ttf
c3ebf052ed2a4c2d81b3e5c230ad6eb4e951d0aca8646b12915fd1244b44e5d6  ui-heros-fb-Bold.otf
c3248b9ebed01d32289f58231bef8845e40f798e13499d475985564093b7b1e5  ui-heros-fb-Regular.otf
281368e8e048dbe45c4924f9a8ba29bbe8a80bc6447ef67cfec62c5dc0bda4d3  ui-arimo-fb-Bold.ttf
ea8c54b0c3696c5e0b3459ca9782f57dc9d79cb1589db6a98d16f9992bf9367f  ui-arimo-fb-Regular.ttf
```

No Apple font, picture or outline is used. No GPL/LGPL font or code is used.
