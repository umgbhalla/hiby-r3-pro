"""Drawing rules shared by the mockups: what the player's own code has to do, in numpy.

Text styles, letter placing, the title bar, rows and cards, and the pictures made once per song.
Used by mock_screens.py and mock.py. Nothing here reads a picture that make_art.py did not draw.
"""
import numpy as np
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont

import make_art as M
import mock_covers

F = M.F
W, H = 360, 480
BAR, ROW = 32, 64

# --- text styles: weight, size, colour, shadow (+1 below, -1 above, 0 none), shadow strength -------------
TABULAR = ("np_time", "dur", "dur_dark")          # digits share one cell, so a running time does not wobble
LIT = ("head", "note", "button_dark", "key")      # their shadow is a white lip, not a dark line
STYLE = {
    "bar":      ("B", 17, "000000", 0, 0),          # title on the silver bar
    "bar_dark": ("B", 17, "FFFFFF", 1, .8),
    "label":    ("B", 17, "FFFFFF", 1, 1.),         # under Home icons
    "row":      ("B", 20, "000000", 0, 0),
    "row_sel":  ("B", 20, "FFFFFF", -1, .45),
    "row_blue": ("B", 20, "2466BE", 0, 0),          # chosen or connected
    "row_dark": ("B", 20, "FFFFFF", 1, .7),         # on charcoal
    "row_off":  ("B", 20, "80858C", 0, 0),          # not available
    "sub":      ("R", 17, "62666C", 0, 0),
    "sub_sel":  ("R", 17, "FFFFFF", -1, .35),
    "sub_dark": ("R", 17, "B4B9C0", 1, .7),
    "dur":      ("R", 17, "62666C", 0, 0),
    "dur_dark": ("R", 17, "B4B9C0", 1, .7),
    "head":     ("B", 14, "3E495B", 1, .75),        # words on the striped page; white lip below
    "note":     ("R", 15, "3E495B", 1, .75),
    "button":   ("B", 17, "FFFFFF", -1, .7),
    "button_dark": ("B", 17, "23272C", 1, .7),      # on light glass
    "key":      ("B", 20, "20242A", 1, .8),
    "switch_on":  ("B", 14, "FFFFFF", -1, .45),
    "switch_off": ("B", 14, "595E65", 0, 0),
    "dialog":   ("B", 17, "FFFFFF", -1, .7),
    "dialog_s": ("R", 15, "FFFFFF", -1, .7),
    "np_title": ("B", 20, "FFFFFF", 1, .8),
    "np_sub":   ("R", 17, "E2E5EA", 1, .8),
    "np_time":  ("B", 14, "FFFFFF", 1, .8),
    "scale":    ("B", 14, "B4B9C0", 1, .8),         # equalizer
    "empty":    ("B", 20, "56647A", 0, 0),
    "empty_s":  ("R", 15, "56637A", 0, 0),
    "lyric":    ("B", 20, "9EA3AA", 1, .8),
    "lyric_on": ("B", 20, "FFFFFF", 1, .9),
    "clock":    ("R", 76, "FFFFFF", 1, .7),
    "huge":     ("B", 40, "FFFFFF", 1, .9),
    "tile":     ("B", 64, "FFFFFF", 1, .8),
}


def kern_table(path):
    """kern(left, right) in parts of the font size, read from the font's own pair table."""
    f = TTFont(path)
    if "GPOS" not in f:
        return lambda a, b: 0.
    gpos = f["GPOS"].table
    if gpos.FeatureList is None or gpos.LookupList is None:
        return lambda a, b: 0.
    use = {i for r in gpos.FeatureList.FeatureRecord if r.FeatureTag == "kern" for i in r.Feature.LookupListIndex}
    subs = [getattr(t, "ExtSubTable", t) for i in sorted(use) for t in gpos.LookupList.Lookup[i].SubTable]
    subs = [t for t in subs if t.LookupType == 2]
    name, upm, memo = f.getBestCmap(), f["head"].unitsPerEm, {}

    def find(a, b):
        for t in subs:
            if a not in t.Coverage.glyphs:
                continue
            if t.Format == 2:
                v = t.Class1Record[t.ClassDef1.classDefs.get(a, 0)].Class2Record[t.ClassDef2.classDefs.get(b, 0)].Value1
                return getattr(v, "XAdvance", 0) if v else 0
            for p in t.PairSet[t.Coverage.glyphs.index(a)].PairValueRecord:
                if p.SecondGlyph == b:
                    return getattr(p.Value1, "XAdvance", 0) if p.Value1 else 0
        return 0

    def kern(a, b):
        k = (a, b)
        if k not in memo:
            g = name.get(ord(a)), name.get(ord(b))
            memo[k] = find(*g) / upm if all(g) and " " not in k else 0.
        return memo[k]
    return kern


# --- made on the player once per song -------------------------------------------------------------------
NP_X, NP_Y, NP_N = 24, 76, 312                               # where the whole cover sits


def song_art(cov):
    """cov: the cover at 312 x 312, straight from the decoder. np_back: everything of Now Playing that stands still. np_overlay: the sheet over the cover. np_dark: lyrics."""
    pic = cov[..., :3]
    big = np.pad(pic, ((NP_Y, H - NP_Y - NP_N), (NP_X, W - NP_X - NP_N), (0, 0)), "symmetric")
    pad = 40
    soft = np.stack([M.blur(np.pad(big[..., i], pad, "symmetric"), 15)[pad:-pad, pad:-pad] for i in range(3)], -1)
    grey = soft.mean(-1, keepdims=True)
    # the curve keeps dark yellow golden; plain darkening makes it olive
    soft = np.clip(grey + (soft - grey) * 1.1, 0, 1) ** 1.45
    # bring every cover to about the same darkness so white text always reads
    soft = soft * (.26 / max(.26, float(np.percentile(soft.max(-1), 92)) * .74))
    y, x = np.mgrid[0:H, 0:W].astype(F)
    lit = lambda c, y0, n, top, line: M.lerp(M.lerp(c, (1, 1, 1), np.where((y >= y0) & (y < y0 + n), top * np.clip(1 - (y - y0) / (n * .6), 0, 1), 0)),
                                             (1, 1, 1), line * (y == y0))
    b = soft * (1 - .22 * M.smooth(388, 480, y))[..., None]
    b = lit(b, 32, 44, .16, .16)
    b = lit(b, 389, 91, .15, .20)
    b = M.lerp(b, (0, 0, 0), .55 * (y == 388))
    # soft shadow round the cover, one dark line at its edge
    d = np.maximum(np.maximum(NP_X - x, x - (NP_X + NP_N - 1)), np.maximum(NP_Y - y, y - (NP_Y + NP_N - 1)))
    b = M.lerp(b, (0, 0, 0), .62 * np.exp(-np.maximum(d, 0) / 5.5) * (d > 0) * ((y > 75) & (y < 388)))
    b[NP_Y:NP_Y + NP_N, NP_X:NP_X + NP_N] = pic
    b = M.lerp(b, (0, 0, 0), .30 * (d == 0))
    one = np.ones((H, W), F)
    o = dict(np_back=np.dstack([b, one])[32:])
    g = soft * .50
    g = lit(g, NP_Y, 124, .10, .0)
    g = M.lerp(g, (1, 1, 1), .24 * (y == NP_Y + 123))
    o["np_overlay"] = np.dstack([g, one])[NP_Y:NP_Y + 124]
    o["np_dark"] = np.dstack([soft * .62, one])[NP_Y:NP_Y + NP_N]
    return o


# --- drawing -------------------------------------------------------------------------------------------------
class Quiet:
    def __init__(s, scr):
        s.scr = scr

    def __enter__(s):
        s.was, s.scr.quiet = s.scr.quiet, True

    def __exit__(s, *a):
        s.scr.quiet = s.was


class Screen:
    art, meta, covers, fonts, glyphs, kerns = {}, {}, {}, {}, {}, {}
    bold = regular = ""

    def __init__(s, name):
        s.name, s.log, s.hits, s.note, s.quiet = name, [], [], "", False
        s.outer, s.used = False, set()
        s.f = np.zeros((H, W, 3), F)                         # 8-bit style copy: only for dimming and contrast
        s.q = M.q565(s.f, False)
        s.low = []

    # low level
    def _put(s, p, x, y, mul=1.):
        M.blend888(s.f, p, x, y, mul)
        M.blend565(s.q, p, x, y, mul)

    def sprite(s, n):
        s.used.add(n)
        return s.art[n]

    def _log(s, kind, what, x, y, w, h, info=""):
        if not s.quiet:
            s.log.append(dict(kind=kind, what=what, x=int(x), y=int(y), w=int(w), h=int(h), info=info, note=s.note))

    def pic(s, n, x, y, mul=1.):
        p = s.sprite(n)
        s._put(p, x, y, mul)
        s._log("picture", n, x, y, p.shape[1], p.shape[0], "x %.2f" % mul if mul != 1 else "")

    def cover(s, n, x, y, size):
        k = (n, size)
        if k not in s.covers:
            s.covers[k] = mock_covers.cover(n, size, s.bold, s.regular)
        s._put(s.covers[k], x, y)
        s._log("cover", "cover %d" % size, x, y, size, size)

    def tile(s, n, x, y, w, h):
        p = s.sprite(n)
        yy, xx = np.arange(h) % p.shape[0], (np.arange(w) + x) % p.shape[1]
        s._put(p[yy[:, None], xx[None]], x, y)
        s._log("repeat", n, x, y, w, h)

    def crop(s, n, x, y, sx, sy, w, h, why=""):
        """A cut-out of a picture: source corner sx, sy, size w x h."""
        s._put(s.sprite(n)[sy:sy + h, sx:sx + w], x, y)
        s._log("picture", n, x, y, w, h, "cut-out from %d, %d" % (sx, sy) + ("; " + why if why else ""))

    def grad(s, x, y, w, h, top, bot):
        """Live vertical gradient with the 4 x 4 pattern: ui2_gradient_v."""
        yy = np.arange(h, dtype=F)[:, None] * np.ones((1, w), F)
        s._put(np.dstack([M.vgrad(yy, [(0, top), (h - 1, bot)]), np.ones((h, w), F)]), x, y)
        s._log("gradient", "%s to %s" % (top, bot), x, y, w, h)

    def rect(s, x, y, w, h, rgb, a=1.):
        p = np.ones((h, w, 4), F) * a
        p[..., :3] = M.hexrgb(rgb)
        s._put(p, x, y)
        s._log("fill", rgb + ("" if a == 1 else " %d %%" % round(a * 100)), x, y, w, h)

    def nine(s, n, x, y, w, h):
        """x, y, w, h are the whole picture, its shadow margin included."""
        p, m = s.sprite(n), s.meta[n]
        l, r, t, b = (m[k] for k in ("slice_l", "slice_r", "slice_t", "slice_b"))
        ph, pw = p.shape[:2]
        xs = np.concatenate([np.arange(l), l + np.arange(w - l - r) % max(1, pw - l - r), np.arange(pw - r, pw)])
        ys = np.arange(ph) if h == ph else np.concatenate([np.arange(t), t + np.arange(h - t - b) % max(1, ph - t - b), np.arange(ph - b, ph)])
        s._put(p[ys[:, None], xs[None]], x, y)
        s._log("9-slice", n, x, y, w, h)

    def font(s, wt, px):
        k = (wt, px)
        if k not in s.fonts:
            path = s.bold if wt == "B" else s.regular
            s.fonts[k] = (ImageFont.truetype(path, px, layout_engine=ImageFont.Layout.BASIC),
                          ImageFont.truetype(path, 1000, layout_engine=ImageFont.Layout.BASIC))
        return s.fonts[k]

    def glyph(s, wt, px, c):
        """Baked letter (16 levels), its left edge, and how far its middle sits from the true place.

        The font engine moves a letter by up to half a pixel when it makes the picture. Keeping that
        number and taking it off again when the letter is placed is what makes the gaps even."""
        k = (wt, px, c)
        if k not in s.glyphs:
            small, big = s.font(wt, px)
            mid, pic = [], None
            for f, n in ((small, px), (big, 1000)):
                g = Image.new("L", (n * 2 + n // 2, n * 2))
                ImageDraw.Draw(g).text((n // 2, int(n * 1.4)), c, font=f, fill=255, anchor="ls")
                a = np.asarray(g, F)
                pic = a if pic is None else pic
                col = a.sum(0)
                mid.append(((col * (np.arange(len(col)) + .5)).sum() / col.sum() - n // 2) * px / n if col.sum() else 0.)
            s.glyphs[k] = (np.round(pic / 255 * 15) / 15, px // 2, mid[0] - mid[1])
        return s.glyphs[k]

    def place(s, t, st):
        """Left edge of every letter, and the width. Widths and pair corrections are added up in full and
        only the final place is rounded. A space is .278 of the size. In TABULAR styles digits share one cell."""
        wt, px = STYLE[st][:2]
        big, kern = s.font(wt, px)[1], s.kern(wt)
        cell = max(big.getlength(c) for c in "0123456789") * px / 1000
        pen, out = 0., []
        for i, c in enumerate(t):
            own = .278 * px if c == " " else big.getlength(c) * px / 1000
            inset = (cell - own) / 2 if c.isdigit() and st in TABULAR else 0.
            out.append(int(np.floor(pen + inset - s.glyph(wt, px, c)[2] + .5)))
            pen += own + 2 * inset
            if i + 1 < len(t) and not inset:
                pen += kern(c, t[i + 1]) * px
        return out, int(np.ceil(pen))

    def kern(s, wt):
        if wt not in s.kerns:
            s.kerns[wt] = kern_table(s.bold if wt == "B" else s.regular)
        return s.kerns[wt]

    def width(s, t, st):
        return s.place(t, st)[1]

    def text(s, t, x, y, st, align="l", maxw=None, dots=False, edge=False):
        """y is the base line. Whole-pixel letters, 16 levels of grey. Too long: the last 18 px fade out.
        edge: the row may hang over the bottom of the screen."""
        wt, px, rgb, sdir, sa = STYLE[st]
        maxw = maxw or (W - x - 8 if align == "l" else x - 8 if align == "r" else 2 * min(x, W - x) - 12)
        full, cut = t, s.width(t, st) > maxw
        if cut and dots:
            while s.width(t + "…", st) > maxw:
                t = t[:-1].rstrip()
            t += "…"
        xs, w = s.place(t, st)
        vis = min(w, maxw)
        x0 = int(round(x - vis / 2 if align == "c" else x - vis if align == "r" else x))
        m = np.zeros((px * 2, w + px * 4), F)
        for c, gx in zip(t, xs):
            g, left, _ = s.glyph(wt, px, c)
            a = px + gx - left
            m[:, a:a + g.shape[1]] = np.maximum(m[:, a:a + g.shape[1]], g)
        if cut and not dots:
            m = m * np.clip((maxw + px - np.arange(m.shape[1])) / 18, 0, 1)[None]
        top = y - int(px * 1.4)
        y_, y = y, min(y, H)
        bx0, bx1, by0, by1 = max(0, x0), min(W, x0 + vis), max(0, y - int(px * .73)), min(H, y)
        if x0 < 0 or x0 + vis > W or (y > H - 2 and not edge):
            s.low.append("TEXT OUTSIDE: %s" % full)
        under = s.f[by0:by1, bx0:bx1].reshape(-1, 3)
        if len(under):
            lum = M.to_lin(under) @ np.array([.2126, .7152, .0722], F)
            l0 = float(M.to_lin(M.hexrgb(rgb)) @ np.array([.2126, .7152, .0722], F))
            c = float(np.percentile((np.maximum(lum, l0) + .05) / (np.minimum(lum, l0) + .05), 5))
            if c < 4.5:
                s.low.append("contrast %.1f: %s (%s)" % (c, full, st))
        for dy, col, a in ((sdir, "FFFFFF" if st in LIT else "000000", sa), (0, rgb, 1.)):
            if a:
                p = np.zeros(m.shape + (4,), F)
                p[..., :3], p[..., 3] = M.hexrgb(col), m * a
                s._put(p, x0 - px, top + dy)
        info = {"l": "left", "c": "centre", "r": "right"}[align]
        s._log("text", st, x, y_, maxw, px, info + ("" if not cut else ", three dots" if dots else ", fades out"))
        if not s.quiet:
            s.log[-1]["text"] = full
        return x0 + vis

    def dim(s, k):
        s.f *= k
        s.q = M.q565(s.f)
        s._log("fill", "000000 %d %%" % round(100 - k * 100), 0, 0, W, H, "a copy of the page darkened before, not live")

    def touch(s, what, x, y, w, h, does):
        s.hits.append(dict(what=what, x=x, y=y, w=w, h=h, does=does))

    def part_of(s, what, info=""):
        """with s.part_of(...): logs one line instead of every piece inside."""
        s._log("part", what, 0, 0, W, 0, info)
        return Quiet(s)

    # parts used by many screens
    def bar(s, title=None, dark=False, back=True, play=True, bt=True, batt=80, charge=False, fill=True, home=False):
        """Title bar, drawn last. It listens for 44 rows, or down to the first thing below it that can be touched."""
        reach = min([44] + [h["y"] for h in s.hits if h["what"] != "Page"])
        sfx = "dark" if dark else "light"
        with s.part_of(("dark" if dark else "silver") + " bar, " + ('title "%s"' % title if title else "time in the middle")
                       + ("" if fill else ", without bar picture: it lies on the wallpaper") + ("" if back else ", no back sign"), "section 3"):
            if fill:
                s.tile("bar_" + sfx, 0, 0, W, BAR)
            x = 304
            for n, on in (("play", play), ("bluetooth", bt)):
                if on:
                    s.pic("stat_%s_%s" % (n, sfx), x, 8)
                    x -= 18
            if charge:
                s.pic("battery_%s_charge_%d" % (sfx, batt), 324, 8)
            else:
                s.pic("battery_%s_%d" % (sfx, batt), 324, 8)
            if back:
                s.pic("bar_back_" + sfx, 8, 8)
            if title:
                tx = 28 if back else 12
                s.text(title, tx, 22, "bar_dark" if dark else "bar", maxw=x + 10 - tx)
            else:
                s.text("9:41", 180, 22, "bar_dark", "c")
        if back:
            s.touch("Back sign", 0, 0, 80, reach, "tap: back")
        s.touch("Title bar", 80 if back else 0, 0, (280 if play else W) - (80 if back else 0), reach, "hold 0.5 s: Home" if not home else "nothing")
        if play:
            s.touch("Play sign", 280, 0, 80, reach, "tap: Now Playing")

    def under_bar(s):
        s.tile("bar_shadow", 0, BAR, W, 6)

    def rows(s, n, every=ROW):
        """for i in s.rows(n): logs only the first one. s.loud(...) logs a later one."""
        s.outer = s.quiet
        for i in range(n):
            s.quiet, s.note = s.outer or i > 0, "each row, +%d px" % every if n > 1 else ""
            yield i
        s.quiet, s.note = s.outer, ""

    def loud(s, note):
        s.quiet, s.note = s.outer, note

    def also(s, what):
        s._log("part", what, 0, 0, W, 0)

    def white_row(s, y, strip=False):
        """Plain list row. With a letter strip the grey line stops in front of it."""
        s.tile("row_white", 0, y, 332 if strip else W, ROW)
        if strip:
            s.rect(332, y, 28, ROW, "FFFFFF")

    def thumb(s, n, y):
        """64 px cover at the left edge; the thin dark line is put into the stored cover once."""
        s.cover(n, 0, y, 64)
        s.rect(63, y, 1, 64, "000000", .14)

    def button(s, n, x, y, w, t, st="button", h=48):
        s.nine(n, x, y, w, h)
        s.text(t, x + w // 2, y + (h - 2) // 2 + 6, st, "c", maxw=w - 12)

    def head(s, t, y):
        s.text(t, 16, y, "head", maxw=300)

    def card(s, y, n, h=ROW):
        """White card for n rows; visible box x 8..351."""
        s.nine("card_white", 4, y - 4, 352, n * h + 8)

    def card_line(s, y):
        s.rect(9, y + ROW - 1, 342, 1, "D6D8DB")
