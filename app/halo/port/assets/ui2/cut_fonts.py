# /// script
# requires-python = ">=3.10"
# dependencies = ["fonttools==4.60.1"]
# ///
"""Cut Inter-Bold.ttf and Inter-Regular.ttf out of the variable Inter font.

    uv run cut_fonts.py InterVariable.ttf OUT_DIR [optical size, default 20]

Source: the variable font of https://github.com/rsms/inter or of Google Fonts (links pinned in
docs/design/ui2/ASSETS.md). Inter is under the SIL Open Font License 1.1: ship its licence text.
Optical size 20 has tighter letter gaps than the static files, closer to the look we want.
"""
import os
import sys

from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

for name, weight in (("Bold", 700), ("Regular", 400)):
    f = instantiateVariableFont(TTFont(sys.argv[1], recalcTimestamp=False), {"wght": weight, "opsz": float((sys.argv[3:] or [20])[0])})
    f.save(os.path.join(sys.argv[2], "Inter-%s.ttf" % name))
