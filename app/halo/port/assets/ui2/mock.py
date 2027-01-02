# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy==2.3.5", "pillow==12.0.0", "resvg-py==0.2.6", "fonttools==4.60.1"]
# ///
"""Compose full 360 x 480 screens from the UI2 art, the way the player would draw them.

    uv run app/halo/port/assets/ui2/mock.py OUT_DIR --art ART_DIR [--bold F.ttf] [--regular F.ttf] [--only a,b]

ART_DIR is what make_art.py wrote (png/, png565/ and manifest.json). Writes
  *.png            one per screen: RGB565 levels, Halo's 4x4 pattern, 5-bit alpha, whole-pixel positions
  sheet.png        all of them
  ship/, ship_big/ the pictures the player needs, ready for tools/ui2_assets.py: small ones and big ones
  ship.txt         the same as a list with sizes
  layout.json, .md every element and every touch area; --spec FILE puts the tables into the spec
The run fails if a text leaves the screen, if touch areas overlap, or if one is under 44 px.

The screens are in mock_screens.py, the drawing rules in mock_base.py. Names, songs and covers are
invented. No Apple picture, font or icon is read. Font: ui-heros (cut TeX Gyre Heros
2.004, GUST Font License / LPPL 1.3c+; see ../fonts/FONT-CHANGES.md).
"""
import argparse
import json
import os
import re
import shutil
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import make_art as M  # noqa: E402
from mock_base import F, Screen  # noqa: E402
from mock_screens import SCREENS  # noqa: E402

NARROW = ("Band", "Letter", "Key", "Shift", "Delete", "Back sign", "Title bar", "Play sign")     # may be under 44 px, see the spec
GROUPED = ("Row", "Band", "Arrow", "Key", "Minus", "Grip")
# pictures no mockup shows, but its rules ask for
STATES = (r"battery_(dark|light)_(charge_)?\d+|stat_(play|pause|bluetooth|bolt)_\w+|sym_\w+|big_speaker_\w+|switch_\w+|busy_\d+|btn_(black|navy|red|slate|small)(_down)?|"
          r"tool_\w+|key_\w+|card_selected|sign_\w+|cover_\d+|check_(sel|black)|mark_playing_sel|row_arrow_sel|bar_back_\w+|press_\w+|"
          r"lock_(well|knob|sign)|silver_(track|fill)|metal_knob(_big)?|"
          r"tile_(off|on)|qsign_[a-z]+|q_lock_0|"
          r"list_(now_playing|playlists|artists|albums|songs|genres|folders|album_artists|favourites|recently|settings)(_sel)?")
# Round 2 quick panel: tile backs tile_off/tile_on + separate qsign_* signs are shipped;
# the old precomposed 72x72 q_* pictures stay in the generator manifest only (budget).
NOT_SHIPPED = r"sym_(list_on|speaker_(mute|1|2))$|stat_wifi_|np_|cover_shadow$"
BIG = r"wall_|cover_(312|120)$|charge_"                       # stored compressed, unpacked when needed


def checks(s):
    bad = [m for m in s.low if m.startswith("TEXT")]
    for i, a in enumerate(s.hits):
        if (a["h"] < 44 or a["w"] < 44) and "below the edge" not in a["does"] and a["what"] not in ("Page", "Queue head") and not a["what"].startswith(NARROW):
            bad.append("touch under 44: " + a["what"])
        if a["what"] == "Page":
            continue
        for b in s.hits[i + 1:]:
            if b["what"] != "Page" and min(a["x"] + a["w"], b["x"] + b["w"]) > max(a["x"], b["x"]) and min(a["y"] + a["h"], b["y"] + b["h"]) > max(a["y"], b["y"]):
                bad.append("touch overlap: %s / %s" % (a["what"], b["what"]))
    return bad, [m for m in s.low if not m.startswith("TEXT")]


NOTES = dict(
    home_1="Two pages of six. Everything else lives in Music or Settings. The wallpaper does not move.",
    home_2="Same grid, second page.",
    home_swipe_half="Half way between the pages. Only icons and labels have moved, by whole pixels. The dot changes when the page rests. Here every x of page 1 is 180 less and every x of page 2 is 180 more.",
    music_menu="Plain white list. One row is shown pressed.",
    artists="Cover flush left, full row height. Album Artists and Genres look the same; genres have no cover, text at x 16.",
    albums="As artists, with All Songs first. Show cover_64 (the default record) until the real one is there.",
    album_page="The head with cover and two buttons is ours; the nano has a plain list. It scrolls away with the rows. The song number is text sub, right edge at x 34.",
    songs="No covers here, as on the nano. Dots at the right are the letter strip. Favourites, Recent, folders and playlists use the same rows without the strip.",
    songs_index="Finger on the strip. The list stands still; it jumps when the finger lifts.",
    playlist_edit="Pulling a playlist down shows the blue strip with Add and Edit; this is after a tap on Edit. The queue uses the same signs on charcoal rows, with Clear in place of Add.",
    now_playing="The whole cover, 312 x 312. np_back is one picture made once per song: blurred cover, title panel, cover with its shadow, control panel. Only words, symbols, slider and bar are drawn on it.",
    now_playing_controls="A tap on the cover fades this in over 8 frames. np_overlay is solid, so showing it is a plain copy.",
    now_playing_no_cover="Song without a picture: np_back is made from the default record.",
    lyrics="Lyrics icon on: np_dark covers the whole cover area. The line being sung is white.",
    queue="Slides in from the right; the bar stays. Charcoal rows with covers.",
    volume="Only for the volume keys outside Now Playing. The filling is 20 to 146 px wide.",
    toast="For done and failed messages that need no answer. The words and the tick are centred together.",
    row_menu="Hold a row for 0.5 s. The page behind is the ready dark copy.",
    output_sheet="Same sheet with a tick. Grey: nothing is plugged in. Opened from the speaker sign at the right of the volume line.",
    settings="Six groups instead of 24 rows, words only, as on the nano. A second line only where it tells something.",
    sound="Template 'rows'. Below: Replay Gain, DSD Mode, Stereo Width, Listening Sliders, Speed.",
    choice_page="Template 'choice'. Blue text and a tick mark the one in use.",
    slider_page="Template 'slider'.",
    info_page="Template 'facts', here with the switch and buttons of the Library page.",
    dialog_switch_off="The page behind is a dark copy made before. Two buttons, the dangerous one red.",
    battery_low="Dialog with one button, at 10 %. The box is 16 px shorter: two repeats less in the middle.",
    equalizer="Ten bands, 31 Hz to 16 kHz, +-12 dB over 224 px: 1 dB is 9.33 px. Light runs from 0 to the knob. Bands are 31 px wide, so take the nearest band at touch down and keep it.",
    equalizer_drag="While a finger holds a knob, the top card shows its value.",
    usb_mode="Template 'choice to confirm': blue strip with Cancel and Set. Gain uses it too, because High is louder.",
    bluetooth="Tap a row: connect. Tap the blue arrow: page of that device.",
    wifi="As Bluetooth, with a lock and the strength at the right. Arcs 1 to 3.",
    search="Template 'keyboard'.",
    charging="Shown when a charger is plugged in while nothing else happens. Two discs, empty and full; the full one is cut at the level.",
    battery_empty="Shown on the power-off event, about 5 s before the player goes off.",
    empty_library="The card has no songs.",
    empty_scanning="Same page while a scan runs.",
    empty_no_card="No card in the slot. Pulled out during a song: toast 'Card removed' first, then this page.",
    lock_screen="Optional, not in the first version: the nano has no such page and wakes on the last screen.",
)
SKIP = ("home_pressed", "now_playing_bright", "now_playing_night")    # shown on the sheet, nothing new to specify


def layout_md(all_):
    out = []
    for n, s in all_.items():
        if n in SKIP:
            continue
        out.append("### %s\n" % n)
        if n in NOTES:
            out.append(NOTES[n] + "\n")
        twin = any(e["kind"] == "part" and e["what"].startswith("everything from now_playing") for e in s.log)
        hits = [h for h in s.hits if h["what"] not in ("Back sign", "Title bar", "Play sign") and not (twin and h["what"] in ("Previous", "Play or pause", "Next", "Volume"))]
        out.append("| Element | x, y | w x h | Style or use |\n|---|---|---|---|")
        for e in s.log:
            if e["kind"] == "part":
                out.append("| *%s* | | | %s |" % (e["what"], e["info"] or "-"))
                continue
            if e["kind"] == "text":
                what, size = '"%s"' % e["text"], "max %d" % e["w"]
                use = "; ".join(filter(None, ["text %s, %s" % (e["what"], e["info"]), e["note"]]))
            else:
                what, size = ("colour " if e["kind"] == "fill" else "") + e["what"], "%d x %d" % (e["w"], e["h"])
                use = "; ".join(filter(None, [e["kind"], e["info"], e["note"]]))
            out.append("| %s | %d, %d | %s | %s |" % (what, e["x"], e["y"], size, use))
        groups = []                                          # equal neighbours become one line
        for t in hits:
            kind = t["what"].split(":")[0].split(" ")[0] if t["what"].startswith(GROUPED) else t["what"]
            g = groups[-1] if groups else None
            if kind in GROUPED:
                g = next((q for q in groups if q["kind"] == kind and (q["w"], q["h"], q["does"]) == (t["w"], t["h"], t["does"])), None)
                if g:
                    g["n"] += 1
                    g["last"] = (t["x"], t["y"])
                    continue
            groups.append(dict(t, kind=kind, n=1, last=(t["x"], t["y"])))
        if groups:
            out.append("\n| Touch | x, y | w x h | What it does |\n|---|---|---|---|")
        for g in groups:
            name = g["what"] if g["n"] == 1 else "%d x %s" % (g["n"], g["kind"].lower())
            at = "%d, %d" % (g["x"], g["y"]) + ("" if g["n"] == 1 else " to %d, %d" % g["last"])
            out.append("| %s | %s | %d x %d | %s |" % (name, at, g["w"], g["h"], g["does"]))
        if twin:
            out.append("| Previous, play, next, volume | | | as now_playing |")
        out.append("")
    return "\n".join(out)


def ship(out, art, used):
    """Copies what the player needs. Returns a text list."""
    names = sorted(n for n in set(used) | {n for n in Screen.meta if re.fullmatch(STATES, n)} if not re.match(NOT_SHIPPED, n) and n in Screen.meta)
    lines, tot, groups = [], {}, {}
    for d in ("ship", "ship_big"):
        shutil.rmtree(os.path.join(out, d), ignore_errors=True)
        os.makedirs(os.path.join(out, d))
    for n in names:
        p, d = Screen.art[n], "ship_big" if re.match(BIG, n) else "ship"
        shutil.copy(os.path.join(art, "png565", n + ".png"), os.path.join(out, d))
        a = p[..., 3]
        b = int((a > 0).sum()) * 2 + int(((a > 0) & (a < 1)).sum())
        tot[d] = tot.get(d, 0) + b
        m = Screen.meta[n]
        cut = " cut %d %d %d %d" % tuple(m[k] for k in ("slice_l", "slice_r", "slice_t", "slice_b")) if "slice_l" in m else " repeat across" if m.get("repeat") else ""
        g = groups.setdefault((p.shape[1], p.shape[0], cut or " whole", d, n.split("_")[0]), [0, []])
        g[0] += b
        g[1].append(n)
        lines.append("%-22s %3d x %3d %7d %-8s%s%s" % (n, p.shape[1], p.shape[0], b, d, "" if n in used else " state", cut))
    head = ["%d pictures. Bytes = 2 per visible pixel + 1 per soft pixel, run tables not counted." % len(names)] + ["%s: %d bytes" % k for k in sorted(tot.items())]
    open(os.path.join(out, "ship.txt"), "w").write("\n".join(head + [""] + lines) + "\n")
    md = ["| Pictures | w x h | Draw as | Bytes | File |", "|---|---|---|---|---|"]
    for (w, h, cut, d, _), (b, ns) in sorted(groups.items(), key=lambda g: g[1][1][0]):
        md.append("| %s | %d x %d | %s | %s | %s |" % (", ".join(ns), w, h, cut.strip().replace("cut ", "9-slice "), format(b, ","), d))
    return "; ".join(head), "\n".join(md) + "\n"


def fill(path, name, text):
    """Replace what stands between the two markers of a document."""
    t = open(path).read()
    a, b = "<!-- %s: begin -->" % name, "<!-- %s: end -->" % name
    open(path, "w").write(t.split(a)[0] + a + "\n\n" + text + "\n" + b + t.split(b)[1])


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--art", required=True)
    fonts = os.path.join(HERE, "..", "fonts")
    first = lambda *n: next(p for p in (os.path.join(fonts, k) for k in n) if os.path.exists(p))
    ap.add_argument("--bold", default=None)
    ap.add_argument("--regular", default=None)
    ap.add_argument("--only", default="")
    ap.add_argument("--spec", help="UI2-SPEC.md: put the tables between its two markers")
    a = ap.parse_args()
    Screen.bold, Screen.regular = (a.bold or first("ui-heros-Bold.otf"),
                                   a.regular or first("ui-heros-Regular.otf"))
    os.makedirs(a.out, exist_ok=True)
    Screen.meta = json.load(open(os.path.join(a.art, "manifest.json")))
    for n in Screen.meta:
        Screen.art[n] = np.asarray(Image.open(os.path.join(a.art, "png", n + ".png")).convert("RGBA"), F) / 255
    only, done, fail = set(filter(None, a.only.split(","))), {}, 0
    for n, fn in SCREENS.items():
        if only and n not in only:
            continue
        s = done[n] = Screen(n)
        fn(s)
        Image.fromarray(M.e565(s.q)).save(os.path.join(a.out, n + ".png"))
        bad, low = checks(s)
        fail += len(bad)
        for m in bad + low:
            print("%-22s %s" % (n, m))
    if not only:
        cols = 7
        rows = (len(done) + cols - 1) // cols
        sheet = Image.new("RGB", (cols * 376 - 16, rows * 512), (74, 76, 80))
        f = ImageFont.truetype(Screen.bold, 15)
        for i, (n, s) in enumerate(done.items()):
            x, y = (i % cols) * 376, (i // cols) * 512
            sheet.paste(Image.fromarray(M.e565(s.q)), (x, y + 24))
            ImageDraw.Draw(sheet).text((x + 4, y + 17), n, font=f, fill=(255, 255, 255), anchor="ls")
        sheet.save(os.path.join(a.out, "sheet.png"))
        json.dump({n: dict(elements=s.log, touch=s.hits) for n, s in done.items()}, open(os.path.join(a.out, "layout.json"), "w"), indent=1)
        tables = layout_md(done)
        open(os.path.join(a.out, "layout.md"), "w").write(tables)
        text, sprites = ship(a.out, a.art, set().union(*(s.used for s in done.values())))
        print(text)
        if a.spec:
            fill(a.spec, "tables", tables)
            fill(a.spec, "sprites", sprites)
    print("%d screens, %d problems" % (len(done), fail))
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
