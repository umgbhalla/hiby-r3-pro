# /// script
# requires-python = ">=3.10"
# dependencies = ["fonttools==4.60.1"]
# ///
"""Cut the UI2 fallback/display fonts from the official originals.

Round 13 moved the UI fonts from Inter to `ui-heros` (cut TeX Gyre Heros 2.004,
GUST Font License / LPPL 1.3c or later) and `ui-arimo` (Arimo 1.341, OFL 1.1).
The real cutting tool is now:

    uv run --script app/halo/port/tools/fallback_fonts.py --cuts \\
        DIR_WITH_texgyreheros-bold.otf_AND_texgyreheros-regular.otf ARIMO_VARIABLE.ttf

It writes the cut fonts in app/halo/port/assets/fonts/, documented with source
links, hashes and the change note in assets/fonts/FONT-CHANGES.md. There is no
Inter font in this repo any more.
"""
import sys

sys.exit("cut_fonts.py was replaced by app/halo/port/tools/fallback_fonts.py --cuts")
