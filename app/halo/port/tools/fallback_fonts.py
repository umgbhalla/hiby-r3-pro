#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["fonttools==4.60.1"]
# ///
"""fallback_fonts.py - cut and pack the non-baked fallback fonts.

Default mode reads the checked-in cut fonts in app/halo/port/assets/fonts and
writes app/halo/port/halo_fallback_fonts.cpp (embedded TTF/OTF bytes for
halo_fallback.cpp):

    ui-heros-fb-{Bold,Regular}.otf   TeX Gyre Heros 2.004, Latin/Vietnamese part
    ui-arimo-fb-{Bold,Regular}.ttf   Arimo 1.341, Greek/Cyrillic/signs part

Cut mode rebuilds every cut font from official originals (for licence/provenance):

    uv run --script app/halo/port/tools/fallback_fonts.py --cuts \
        DIR_WITH_texgyreheros-bold.otf_AND_texgyreheros-regular.otf \
        ARIMO_VARIABLE_arimo.ttf

Source: TeX Gyre Heros 2.004, GUST Font License (LPPL 1.3c or later),
https://www.gust.org.pl/projects/e-foundry/tex-gyre/heros/qhv2.004otf.zip
Arimo 1.341, SIL Open Font License 1.1, https://github.com/google/fonts/tree/main/ofl/arimo
Both are modified/cut here: see assets/fonts/FONT-CHANGES.md. This script and
its output are deterministic for fixed input fonts.
"""
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.abspath(os.path.join(HERE, ".."))
FONTS = os.path.join(PORT, "assets", "fonts")
OUT_CPP = os.path.join(PORT, "halo_fallback_fonts.cpp")

# Same ranges as the old fallback (Latin extended, Greek/Cyrillic, Vietnamese,
# punctuation, signs), minus the baked ASCII/Latin-1 set already in Heros faces.
RANGES = [
    (0x100, 0x24F), (0x370, 0x52F), (0x1E00, 0x1FFF), (0x2010, 0x2027),
    (0x2030, 0x205E), (0x2070, 0x209F), (0x20A0, 0x20BF), (0x2100, 0x214F),
    (0x2150, 0x218F), (0x2190, 0x21FF), (0x2200, 0x22FF), (0x25A0, 0x25FF),
    (0x2600, 0x266F),
]
ALLU = [c for a, b in RANGES for c in range(a, b + 1)]
LATIN = list(range(0x20, 0x7F)) + list(range(0xA0, 0x250)) + list(range(0x1E00, 0x1F00)) + \
    list(range(0x2010, 0x2060)) + [0x20AC, 0x2122]
GREEK_CYR = list(range(0x370, 0x530)) + list(range(0x1F00, 0x2000))

HEROS_URL = "https://www.gust.org.pl/projects/e-foundry/tex-gyre/heros/qhv2.004otf.zip"
ARIMO_URL = "https://github.com/google/fonts/tree/main/ofl/arimo"


def _set_name(font, family, style, psname, version, license_text, url, radius):
    name = font["name"]
    keep_ids = {0, 13, 14}
    old0 = name.getDebugName(0) or ""
    old13 = name.getDebugName(13) or ""
    old14 = name.getDebugName(14) or ""
    name.names = []
    def put(s, nid):
        name.setName(s, nid, 3, 1, 0x409)
    put(old0, 0)
    put(family, 1)
    put(style, 2)
    put("%s;%s" % (family, style), 3)
    put("%s %s" % (family, style), 4)
    put(version, 5)
    put(psname, 6)
    put(license_text or old13, 13)
    put(url, 14)
    put(family, 16)
    put(style, 17)
    if "CFF " in font:
        cff = font["CFF "].cff
        if cff.fontNames:
            cff.fontNames[0] = psname
    _ = radius


def _write_font(font, path):
    buf = io.BytesIO()
    font.save(buf)
    data = buf.getvalue()
    with open(path, "wb") as f:
        f.write(data)
    print("  %-30s %6d B  %4d letters" % (os.path.basename(path), len(data), len(font.getBestCmap())))


def make_cuts(heros_dir, arimo_path):
    from fontTools import subset
    from fontTools.ttLib import TTFont
    from fontTools.varLib.instancer import instantiateVariableFont

    def sub(src, unicodes, axes=None, want_names=True):
        f = TTFont(src, recalcTimestamp=False)
        if axes:
            f = instantiateVariableFont(f, axes)
        o = subset.Options()
        o.hinting = False
        o.layout_features = []
        o.name_IDs = [0, 13, 14] if want_names else []
        o.notdef_outline = False
        o.glyph_names = False
        o.desubroutinize = True
        o.drop_tables += ["GSUB", "GPOS", "GDEF", "STAT", "DSIG", "gasp", "MVAR"]
        s = subset.Subsetter(o)
        s.populate(unicodes=unicodes)
        s.subset(f)
        return f

    hb = os.path.join(heros_dir, "texgyreheros-bold.otf")
    hr = os.path.join(heros_dir, "texgyreheros-regular.otf")
    for weight, src, wght in (("Bold", hb, 700), ("Regular", hr, 400)):
        h_full = TTFont(src, recalcTimestamp=False)
        hc = set(h_full.getBestCmap())
        hbase = os.path.join(FONTS, "ui-heros-%s.otf" % weight)
        hf = sub(src, LATIN)
        _set_name(hf, "ui-heros", weight, "ui-heros-%s" % weight,
                  "Version 2.004; cut and subset for HiBy R3 Pro Halo UI; see assets/fonts/FONT-CHANGES.md",
                  "Derived from TeX Gyre Heros 2.004 under the GUST Font License / LPPL 1.3c or later. "
                  "See GUST-FONT-LICENSE.txt, LPPL-1.3c.txt and FONT-CHANGES.md. Not supported by the original authors.",
                  HEROS_URL, None)
        _write_font(hf, hbase)
        hfb = sub(src, [c for c in ALLU if c in hc and not (0x370 <= c < 0x530)])
        _set_name(hfb, "ui-heros-fb", weight, "ui-heros-fb-%s" % weight,
                  "Version 2.004; fallback cut for HiBy R3 Pro Halo UI; see assets/fonts/FONT-CHANGES.md",
                  "Derived from TeX Gyre Heros 2.004 under the GUST Font License / LPPL 1.3c or later. "
                  "See GUST-FONT-LICENSE.txt, LPPL-1.3c.txt and FONT-CHANGES.md. Not supported by the original authors.",
                  HEROS_URL, None)
        _write_font(hfb, os.path.join(FONTS, "ui-heros-fb-%s.otf" % weight))

        af = TTFont(arimo_path, recalcTimestamp=False)
        af = instantiateVariableFont(af, {"wght": wght})
        asrc = io.BytesIO()
        af.save(asrc)
        # Subset from the instantiated static font.
        af_full = TTFont(io.BytesIO(asrc.getvalue()), recalcTimestamp=False)
        # --- canonical: Greek and Cyrillic only (672 letters) ---
        abase = os.path.join(FONTS, "ui-arimo-%s.ttf" % weight)
        af_cut = _subset_font(af_full, GREEK_CYR)
        _set_name(af_cut, "ui-arimo", weight, "ui-arimo-%s" % weight,
                  "Version 1.341; cut and subset for HiBy R3 Pro Halo UI; see assets/fonts/FONT-CHANGES.md",
                  "This Font Software is licensed under the SIL Open Font License, Version 1.1. "
                  "See OFL-Arimo.txt and FONT-CHANGES.md.",
                  ARIMO_URL, None)
        _write_font(af_cut, abase)
        # --- fallback cut: Greek/Cyrillic plus signs/Latin that Heros lacks ---
        af_fb = _subset_font(af_full, [c for c in ALLU if c not in hc or (0x370 <= c < 0x530)])
        _set_name(af_fb, "ui-arimo-fb", weight, "ui-arimo-fb-%s" % weight,
                  "Version 1.341; fallback cut for HiBy R3 Pro Halo UI; see assets/fonts/FONT-CHANGES.md",
                  "This Font Software is licensed under the SIL Open Font License, Version 1.1. "
                  "See OFL-Arimo.txt and FONT-CHANGES.md.",
                  ARIMO_URL, None)
        _write_font(af_fb, os.path.join(FONTS, "ui-arimo-fb-%s.ttf" % weight))


def _subset_font(src_font, unicodes):
    from fontTools import subset
    from fontTools.ttLib import TTFont
    data = io.BytesIO()
    src_font.save(data)
    f = TTFont(io.BytesIO(data.getvalue()), recalcTimestamp=False)
    o = subset.Options()
    o.hinting = False
    o.layout_features = []
    o.name_IDs = [0, 13, 14]
    o.notdef_outline = False
    o.glyph_names = False
    o.desubroutinize = True
    o.drop_tables += ["GSUB", "GPOS", "GDEF", "STAT", "DSIG", "gasp", "MVAR"]
    s = subset.Subsetter(o)
    s.populate(unicodes=unicodes)
    s.subset(f)
    return f


def pack():
    out = [
        "// Generated by tools/fallback_fonts.py - do not edit by hand.",
        "// Cuts: ui-heros-fb-*.otf (TeX Gyre Heros 2.004, GUST Font License / LPPL 1.3c+,",
        "// assets/fonts/GUST-FONT-LICENSE.txt, assets/fonts/LPPL-1.3c.txt);",
        "// ui-arimo-fb-*.ttf (Arimo 1.341, OFL 1.1, assets/fonts/OFL-Arimo.txt).",
        "// Changes, source links and hashes: assets/fonts/FONT-CHANGES.md.",
        "#include <stddef.h>",
        "",
    ]
    specs = [
        ("halo_fallback_heros_regular", "ui-heros-fb-Regular.otf"),
        ("halo_fallback_heros_bold", "ui-heros-fb-Bold.otf"),
        ("halo_fallback_arimo_regular", "ui-arimo-fb-Regular.ttf"),
        ("halo_fallback_arimo_bold", "ui-arimo-fb-Bold.ttf"),
    ]
    total = 0
    for sym, fn in specs:
        path = os.path.join(FONTS, fn)
        with open(path, "rb") as f:
            data = f.read()
        total += len(data)
        out.append("extern const unsigned char %s[];" % sym)
        out.append("extern const size_t %s_size = %d;" % (sym, len(data)))
        out.append("alignas(4) const unsigned char %s[] = {" % sym)
        out += [",".join(str(b) for b in data[i:i + 48]) + "," for i in range(0, len(data), 48)]
        out.append("};")
        print("  %-28s %6d B  from %s" % (sym, len(data), fn))
    out.append("")
    with open(OUT_CPP, "w", newline="\n") as f:
        f.write("\n".join(out))
    print("fallback_fonts: %d B -> %s" % (total, OUT_CPP))


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--cuts":
        if len(sys.argv) != 4:
            sys.exit("usage: fallback_fonts.py --cuts HEROS_OTF_DIR ARIMO_VARIABLE.ttf")
        make_cuts(sys.argv[2], sys.argv[3])
    else:
        pack()
    return 0


if __name__ == "__main__":
    sys.exit(main())
