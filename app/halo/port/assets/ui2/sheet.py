"""Contact sheets for make_art.py, as 8-bit colour and as the player's RGB565."""
import os

import numpy as np
from PIL import Image, ImageFont

import make_art as M


class Canvas:
    """Two canvases at once: float 8-bit-style and 565 levels."""

    def __init__(s, w, h, rgb="3A393A"):
        s.f = np.ones((h, w, 3), M.F) * M.hexrgb(rgb)
        s.q = M.q565(s.f, False)

    def pic(s, p, x, y, mul=1.):
        M.blend888(s.f, p, x, y, mul)
        M.blend565(s.q, p, x, y, mul)

    def dim(s, x0, x1, k):
        """Darken before the pattern is applied, as a page copy made in advance would be."""
        s.f[:, x0:x1] *= k
        s.q[:, x0:x1] = M.q565(s.f[:, x0:x1])

    def tile(s, p, x0, y0, x1, y1):
        h, w = p.shape[:2]
        yy, xx = np.arange(y1 - y0) % h, np.arange(x1 - x0) % w
        s.pic(p[yy[:, None], xx[None]], x0, y0)

    def rect(s, x0, y0, x1, y1, rgb, a=1.):
        p = np.ones((y1 - y0, x1 - x0, 4), M.F) * a
        p[..., :3] = M.hexrgb(rgb)
        s.pic(p, x0, y0)

    def nine(s, p, m, x, y, w, h):
        l, r, t, b = (m[k] for k in ("slice_l", "slice_r", "slice_t", "slice_b"))
        ph, pw = p.shape[:2]
        xs = np.concatenate([np.arange(l), l + np.arange(w - l - r) % max(1, pw - l - r), np.arange(pw - r, pw)])
        ys = np.concatenate([np.arange(t), t + np.arange(h - t - b) % max(1, ph - t - b), np.arange(ph - b, ph)]) if h != ph else np.arange(ph)
        s.pic(p[ys[:, None], xs[None]], x, y)

    def text(s, t, x, y, font, rgb="FFFFFF", align="c", shadow=1, sa=1., sh="000000"):
        """y is the base line. shadow: +1 below, -1 above, 0 none."""
        w = font.getlength(t)
        x0 = x - w / 2 if align == "c" else x - w if align == "r" else x
        x0 = int(round(x0))
        im = Image.new("L", (int(w) + 8, 64))
        from PIL import ImageDraw
        ImageDraw.Draw(im).text((2, 44), t, font=font, fill=255, anchor="ls")
        m = np.asarray(im, M.F) / 255
        for dy, c, a in ((shadow, sh, sa), (0, rgb, 1)):
            if dy or c == rgb:
                p = np.zeros(m.shape + (4,), M.F)
                p[..., :3] = M.hexrgb(c)
                p[..., 3] = m * a
                s.pic(p, x0 - 2, y - 44 + dy)

    def save(s, path):
        Image.fromarray(np.round(np.clip(s.f, 0, 1) * 255).astype(np.uint8)).save(path + "_888.png")
        Image.fromarray(M.e565(s.q)).save(path + "_565.png")


def make(o, meta, out, font):
    f = lambda n: ImageFont.truetype(font, n)
    path = lambda n: os.path.join(out, "sheet_" + n)
    names = list(M.PAIRS)
    if "icon_music" in o:
        bgs = [("dark", None, "3A393A"), ("light", None, "E8EAEC")] + [(w, o[w], "000000") for w in ("wall_graphite", "wall_dusk", "wall_tide") if w in o]
        rows = (len(names) + 5) // 6
        srows = (len(names) + 7) // 8
        for bn, bp, rgb in bgs:
            cv = Canvas(6 * 132, rows * 152 + 8, rgb)
            if bp is not None:
                cv.tile(bp, 0, 0, 792, rows * 152 + 8)
            for i, n in enumerate(names):
                x, y = (i % 6) * 132, (i // 6) * 152
                cv.pic(o["icon_" + n], x + 2, y + 4)
                light = bn == "light"
                cv.text(M.TITLES[n], x + 66, y + 134, f(17), "1A1C1E" if light else "FFFFFF", shadow=0 if light else 1)
            cv.save(path("icons_" + bn))
        cv = Canvas(8 * 60, srows * 60 * 2)
        cv.rect(0, srows * 60, 480, srows * 120, "FFFFFF")
        for j in range(2):
            for i, n in enumerate(names):
                cv.pic(o["small_" + n], (i % 8) * 60 + 2, (i // 8) * 60 + 2 + j * srows * 60)
        cv.save(path("small"))
    if "wall_graphite" in o and "icon_music" in o:
        pages = (("wall_graphite", ("music", "artists", "albums", "songs", "playlists", "search")),
                 ("wall_dusk", ("folders", "genres", "album_artists", "favourites", "recently", "queue")),
                 ("wall_tide", ("now_playing", "equalizer", "bluetooth", "wifi", "settings", "sleep")),
                 ("wall_graphite", ("storage", "usb", "diagnostics", "about", "now_playing", "favourites")))
        cv = Canvas(4 * 368 - 8, 480, "FF00FF")
        for j, (w, ns) in enumerate(pages):
            X = j * 368
            cv.pic(o[w], X, 0)
            cv.text("9:41", X + 180, 21, f(17))
            if "battery_dark_80" in o:
                cv.pic(o["battery_dark_80"], X + 326, 7)
            for i, n in enumerate(ns):
                cx, cy = X + (101, 259)[i % 2], (90, 232, 374)[i // 2]
                cv.pic(o["icon_" + n], cx - 70, cy - 62)
                cv.text(M.TITLES[n], cx, cy + 74, f(17))
            if "dot_on" in o:
                for d in range(4):
                    cv.pic(o["dot_on" if d == j else "dot_off"], X + 180 - 32 + d * 16, 461)
        cv.save(path("home"))
