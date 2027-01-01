# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy==2.3.5", "pillow==12.0.0", "resvg-py==0.2.6"]
# ///
"""Draw the original UI2 artwork of the player: glass icons, wallpapers, bars, panels, controls.

    uv run app/halo/port/assets/ui2/make_art.py OUT_DIR [--only icons,walls,...] [--no-sheet]

Writes OUT_DIR/png (8 bits per colour, straight alpha), OUT_DIR/png565 (same pictures, colour
already put on RGB565 levels with Halo's 4x4 pattern, so a packer that only rounds keeps it),
OUT_DIR/manifest.json (size, anchor, slice insets) and OUT_DIR/sheet_*.png.

How it works: everything is a formula evaluated at 4 x the final size, then averaged 4 x 4 in
linear light with the colour multiplied by alpha. No random state except fixed seeds, no clock:
the same versions give the same bytes.

Rights: all shapes, colours and pictures are made here. The light model follows the measured
numbers in docs/design/ui2/NANO7-SPEC.md, but no Apple picture, font or icon is read or needed.
Tools: numpy (BSD), Pillow (MIT-CMU), resvg-py (MIT, resvg is Apache-2.0 or MIT). The labels on the
contact sheets use the Inter font of this repo (OFL 1.1); no letter is part of any picture.
"""
import argparse
import io
import json
import os
import sys

import numpy as np
import resvg_py
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import glyphs  # noqa: E402

SS = 4
F = np.float32
BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], F)  # Halo's table


# --- colour and sampling ---------------------------------------------------------------------------
def hexrgb(h):
    return np.array([int(h[i:i + 2], 16) for i in (0, 2, 4)], F) / 255


def to_lin(c):
    return np.where(c <= 0.04045, c / 12.92, ((np.maximum(c, 0) + 0.055) / 1.055) ** 2.4).astype(F)


def to_srgb(c):
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.maximum(c, 0) ** (1 / 2.4) - 0.055).astype(F)


M1 = np.array([[.4122214708, .5363325363, .0514459929], [.2119034982, .6806995451, .1073969566],
               [.0883024619, .2817188376, .6299787005]])
M2 = np.array([[.2104542553, .7936177850, -.0040720468], [1.9779984951, -2.4285922050, .4505937099],
               [.0259040371, .7827717662, -.8086757660]])


def oklab(c):
    return np.cbrt(np.maximum(to_lin(c) @ M1.T, 0)) @ M2.T


def unoklab(c):
    return to_srgb(np.clip((c @ np.linalg.inv(M2).T) ** 3 @ np.linalg.inv(M1).T, 0, 1))


def ramp(stops, t):
    """Smooth colour ramp. stops = [(t, 'RRGGBB'), ...]; mixed in OKLab so the hue moves evenly."""
    ts = np.array([s[0] for s in stops], F)
    lab = np.stack([oklab(hexrgb(s[1])) for s in stops])
    tt = np.linspace(ts[0], ts[-1], 512)
    tab = unoklab(np.stack([np.interp(tt, ts, lab[:, i]) for i in range(3)], 1))
    k = np.hanning(123)[1:-1]  # round the corners between the stops
    k /= k.sum()
    p = np.pad(tab, ((60, 60), (0, 0)), "edge")
    tab = np.stack([np.convolve(p[:, i], k, "valid") for i in range(3)], 1).astype(F)
    i = np.clip((t - ts[0]) / (ts[-1] - ts[0]), 0, 1) * 511
    return tab[np.round(i).astype(int)]


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return (t * t * (3 - 2 * t)).astype(F)


def lerp(c, to, a):
    return c + (np.asarray(to, F) - c) * np.asarray(a)[..., None]


def blur(a, s):
    """Gaussian on a 2-D array, zero outside."""
    if s <= 0:
        return a
    r = int(s * 3 + 1)
    k = np.exp(-np.arange(-r, r + 1) ** 2 / (2 * s * s))
    k = (k / k.sum()).astype(F)
    h, w = a.shape
    n = 1
    while n < max(h, w) + 2 * r:
        n *= 2
    K = np.fft.rfft(k, n)
    for _ in range(2):
        a = np.fft.irfft(np.fft.rfft(a, n, axis=1) * K, n, axis=1)[:, r:r + a.shape[1]].T
    return np.clip(a, 0, 1).astype(F)


def shift(a, dy):
    """Move down by dy samples, zero fill."""
    o = np.zeros_like(a)
    if dy > 0:
        o[dy:] = a[:-dy]
    elif dy < 0:
        o[:dy] = a[-dy:]
    else:
        o[:] = a
    return o


def over(top, ta, bot, ba):
    """Straight-alpha 'over' in the space the player blends in (coded values)."""
    oa = ta + ba * (1 - ta)
    c = (top * ta[..., None] + bot * (ba * (1 - ta))[..., None]) / np.maximum(oa, 1e-6)[..., None]
    return c, oa


def down(c, a, ss=SS):
    """ss x ss average in linear light, alpha weighted. Returns float RGBA 0..1."""
    h, w = a.shape[0] // ss, a.shape[1] // ss
    box = lambda v: v.reshape(h, ss, w, ss, -1).mean((1, 3))
    al = box(a)[..., 0]
    col = box(to_lin(np.clip(c, 0, 1)) * a[..., None]) / np.maximum(al, 1e-6)[..., None]
    return np.dstack([to_srgb(col), al]).astype(F)


def grid(w, h, ss=SS):
    """Pixel coordinates (in final pixels) of every sample."""
    y, x = np.mgrid[0:h * ss, 0:w * ss].astype(F)
    return (x + .5) / ss, (y + .5) / ss


def cov(d):
    """Coverage from a signed distance in final pixels; the 4 x 4 average does the rest."""
    return np.clip(.5 - d * SS, 0, 1)


def sdbox(x, y, x0, y0, x1, y1, r):
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    qx, qy = np.abs(x - cx) - ((x1 - x0) / 2 - r), np.abs(y - cy) - ((y1 - y0) / 2 - r)
    return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - r


def vgrad(y, stops):
    """Vertical gradient. Stops at the same y make a hard step."""
    ys = [s[0] for s in stops]
    c = np.stack([hexrgb(s[1]) for s in stops])
    return np.stack([np.interp(y, ys, c[:, i]) for i in range(3)], -1).astype(F)


_mask_cache = {}


def glyph(name, size, w, h, cx, cy, grow=0., table=None):
    """Glyph mask of 'size' final pixels centred at (cx, cy) on a w x h field, at SS."""
    key = (name, size, grow, id(table))
    if key not in _mask_cache:
        n = int(round(size * 1.3 * SS))
        s = glyphs.svg((table or glyphs.ICONS)[name](), 15)
        png = bytes(resvg_py.svg_to_bytes(svg_string=s, width=n, height=n))
        m = np.asarray(Image.open(io.BytesIO(png)).convert("RGBA"), F)[..., 3] / 255
        if grow:  # thicken thin parts for small sizes
            b = blur(np.pad(m, 8), grow * SS)
            m = np.maximum(smooth(.5 - .32, .5, b)[8:-8, 8:-8], m)
        _mask_cache[key] = m
    m = _mask_cache[key]
    n = m.shape[0]
    out = np.zeros((h * SS, w * SS), F)
    x0, y0 = int(round(cx * SS - n / 2)), int(round(cy * SS - n / 2))
    sx, sy = max(0, -x0), max(0, -y0)
    ex, ey = min(n, w * SS - x0), min(n, h * SS - y0)
    out[y0 + sy:y0 + ey, x0 + sx:x0 + ex] = m[sy:ey, sx:ex]
    return out


# --- RGB565 as the player does it -------------------------------------------------------------------
LEV = np.array([31, 63, 31], F)


def q565(rgb, dither=True):
    """0..1 colour to 5/6/5 levels with Halo's pattern (or plain rounding)."""
    h, w = rgb.shape[:2]
    t = (BAYER[np.arange(h)[:, None] % 4, np.arange(w)[None] % 4] + .5) / 16 if dither else np.full((h, w), .5, F)
    return np.clip(np.floor(np.clip(rgb, 0, 1) * LEV + t[..., None]), 0, LEV).astype(np.int32)


def e565(q):
    """Levels to 8 bits by repeating the top bits."""
    r, gg, b = q[..., 0], q[..., 1], q[..., 2]
    return np.stack([r << 3 | r >> 2, gg << 2 | gg >> 4, b << 3 | b >> 2], -1).astype(np.uint8)


def blend565(dst, pic, x, y, mul=1.):
    """Put an RGBA float picture on a 565 canvas with 5-bit alpha, as DRAW-BUDGET.md proposes."""
    h, w = pic.shape[:2]
    H, W = dst.shape[:2]
    a0, b0, a1, b1 = max(0, -y), max(0, -x), min(h, H - y), min(w, W - x)
    if a1 <= a0 or b1 <= b0:
        return
    s = q565(pic[..., :3] * mul)[a0:a1, b0:b1]
    a = np.round(pic[a0:a1, b0:b1, 3] * 32).astype(np.int32)[..., None]
    d = dst[y + a0:y + a1, x + b0:x + b1]
    d[:] = (s * a + d * (32 - a) + 16) >> 5


def blend888(dst, pic, x, y, mul=1.):
    h, w = pic.shape[:2]
    H, W = dst.shape[:2]
    a0, b0, a1, b1 = max(0, -y), max(0, -x), min(h, H - y), min(w, W - x)
    if a1 <= a0 or b1 <= b0:
        return
    p = pic[a0:a1, b0:b1]
    d = dst[y + a0:y + a1, x + b0:x + b1]
    d[:] = d + (p[..., :3] * mul - d) * p[..., 3:]


# --- glass icon -------------------------------------------------------------------------------------
# dark side, sides, middle, bottom glow. The hue moves on purpose: see NANO7-SPEC.md 3.2.
PAIRS = {
    "music":         ("C04A00", "E07000", "F49C0C", "FFCC1C"),
    "artists":       ("6420B4", "8430CC", "AA4EE8", "D884FF"),
    "albums":        ("1A48D0", "2060E4", "2C8CF8", "30BCFF"),
    "songs":         ("BC1068", "D42680", "F0569E", "FF98C8"),
    "playlists":     ("147428", "2A922C", "56B832", "A4DC42"),
    "search":        ("38506E", "4A6686", "6885A6", "90B0CC"),
    "folders":       ("0872BE", "1090D8", "2EB4F0", "70E2FF"),
    "genres":        ("6A3012", "884418", "B06C2C", "DEA65A"),
    "album_artists": ("3A2EA4", "4C42BC", "6C66DC", "A0A0FC"),
    "favourites":    ("AC0C14", "C81C1C", "E6403A", "FF8468"),
    "recently":      ("007068", "0C8C82", "22B6A2", "68E8C6"),
    "queue":         ("A87000", "C48C04", "E2B40E", "FAE44C"),
    "settings":      ("3A4048", "4A5059", "5E646C", "8E959D"),
    "equalizer":     ("16191D", "22272C", "363E45", "586670"),
    "diagnostics":   ("063A2A", "0C523A", "16785A", "3ABC86"),
    "storage":       ("766044", "8E7652", "B09A70", "DAC89C"),
    "sleep":         ("101848", "18246A", "2A3E98", "4C70CC"),
    "about":         ("A9AEB4", "C6CACE", "DFE2E4", "F6F7F8"),
    "now_playing":   ("7A0A30", "9C103C", "C6244E", "F25678"),
    "bluetooth":     ("0E2CA4", "1440C4", "2064E8", "3C96FF"),
    "wifi":          ("0A8446", "12A056", "32C86E", "88EE96"),
    "usb":           ("566606", "6E820A", "98AA1A", "CAD84A"),
}
TITLES = dict(music="Music", artists="Artists", albums="Albums", songs="Songs", playlists="Playlists",
              search="Search", folders="Folders", genres="Genres", album_artists="Album Artists",
              favourites="Favourites", recently="Recently", queue="Queue", settings="Settings",
              equalizer="Equalizer", diagnostics="Diagnostics", storage="Storage", sleep="Sleep", about="About",
              now_playing="Now Playing", bluetooth="Bluetooth", wifi="Wi-Fi", usb="USB")
PAIRS2 = {                                 # big discs of the charging page, no symbol
    "charge_empty":  ("0C0E11", "171A1E", "282D33", "4A5560"),
    "charge_full":   ("125A0C", "1F7A16", "34A022", "A0EC64"),
}
DARK_INK = {"about"}                       # pearl disc, dark symbol
GLOSS = dict(settings=.74)                 # a grey body has no colour to hold a white symbol: less white on top
GSIZE = dict(music=.66, songs=.65, artists=.66, albums=.66, playlists=.60, search=.58, folders=.60, genres=.68,
             album_artists=.62, favourites=.58, recently=.60, queue=.58, settings=.64, equalizer=.58,
             diagnostics=.66, storage=.56, sleep=.56, about=.54, now_playing=.58, bluetooth=.60, wifi=.60, usb=.60)
GSHIFT = dict(music=(-.01, .0), songs=(-.035, 0), now_playing=(-.015, .0), wifi=(0, -.005), favourites=(0, .01),
              artists=(-.0, 0), sleep=(0, 0), playlists=(0, .0), recently=(.01, 0))


def glass_icon(name, D, pic, ox, oy):
    """Disc of D final pixels at (ox, oy) inside a pic x pic picture, shadow included."""
    X, Y = grid(pic, pic)
    k = D / 88.                                    # measured numbers are for a disc of 88
    small = D < 64
    R = D / 2
    cx, cy = ox + R, oy + R
    dx, dy = X - cx, Y - cy
    r = np.hypot(dx, dy)
    dep = R - r                                    # depth inside the edge, px
    up = -dy / np.maximum(r, 1e-3)                 # 1 at the top, -1 at the bottom
    u, v = dx / k, dy / k                          # nano units from the centre

    # glow: one flattened radial gradient centred far below the disc
    t = np.hypot(u, .6 * (v - 90))
    c3, c2, c1, c0 = PAIRS.get(name) or PAIRS2[name]
    col = ramp([(32, c0), (45, c1), (56, c2), (67, c3)], t)
    # light that passes the glass and lands on the colour behind the gloss
    col = lerp(col, hexrgb(c1), .50 * np.exp(-((u / 28) ** 2 + ((v + 14) / 22) ** 2)) * smooth(16, -6, v))
    # the body turns away from us near the edge
    side = smooth(12, 46, np.abs(u)) * np.exp(-((v - 4) / 24) ** 2)
    col *= (1 - (.10 if name in DARK_INK else .17) * side)[..., None]
    # light gathered by the ball along its lower lip
    lip = np.exp(-((dep - 2.6 * k) / (2. * k)) ** 2) * smooth(-.55, -1., up)
    col = lerp(col, np.minimum(hexrgb(c0) * 1.06 + .05, 1), .32 * lip)

    # gloss: white, fading down, cut off by one hard curve
    ycut = 1.5 - 6 * (u / 42) ** 2
    gl = (np.clip(.67 - .0154 * (v + 38), .10, .72) - .03 * smooth(20, 44, np.abs(u))) * GLOSS.get(name, 1.)
    gl += .16 * np.exp(-np.maximum(dep, 0) / (2.4 * k)) * smooth(.5, 1., up)
    gcov = smooth(.35, -.35, (v - ycut) * k)
    gl = np.clip(gl, 0, 1) * gcov
    # a thin brighter line where the reflection ends
    gl += .07 * np.exp(-((v - ycut + .9) / 1.0) ** 2) * gcov

    # glyph, pressed slightly into the ball
    if name in glyphs.ICONS:
        gs = GSIZE[name] * D * (1.06 if small else 1)
        sx, sy = GSHIFT.get(name, (0, 0))
        m = glyph(name, gs, pic, pic, cx + sx * D, cy + sy * D, grow=.42 if small else 0)
    else:
        m = np.zeros_like(X)
    drop = blur(shift(m, int(round(1.1 * k * SS))), 1.0 * max(k, .7) * SS)
    halo = blur(m, 2.6 * k * SS)
    dark = name in DARK_INK
    if not dark:
        col *= (1 - np.clip(.34 * drop + .12 * halo, 0, 1) * (1 - m))[..., None]
    col = lerp(col, (1, 1, 1), gl)
    if not dark:                                   # the shadow also shows through the gloss a little
        col *= (1 - .15 * drop * (1 - m))[..., None]
        ink = vgrad(v, [(-44, "FFFFFF"), (-20, "FFFFFF"), (1.4, "F2F6FB"), (1.5, "E3E7ED"), (14, "F1F3F6"), (28, "FFFFFF")])
        under = np.clip(m - shift(m, -max(1, int(.9 * k * SS))), 0, 1)     # lower edges turn from the light
        ink = ink * (1 - .16 * blur(under, .25 * SS))[..., None]
    else:
        ink = vgrad(v, [(-44, "5B6A7C"), (1.4, "3D4A5A"), (1.5, "2C3745"), (30, "47566A")])
        top = np.clip(m - shift(m, max(1, int(1.1 * k * SS))), 0, 1)
        ink = ink * (1 - .45 * blur(top, .4 * SS))[..., None]
        lit = np.clip(shift(m, int(1.1 * k * SS)) - m, 0, 1)
        col = lerp(col, (1, 1, 1), .8 * blur(lit, .25 * SS))
    col = lerp(col, ink, m)

    # edge: a dark line outside, a light rim just inside
    rim = np.interp(up, [-1, -.35, 0, .5, .87, 1], [.10, .02, .15, .18, .60, .90]).astype(F)
    wr = smooth(.7, 1.15, dep) * smooth(2.7 * max(k, .8), 1.7, dep)
    col = lerp(col, (1, 1, 1), rim * wr)
    col *= (1 - np.interp(up, [-1, 0, 1], [.14, .30, .34]) * smooth(1.25, .55, dep))[..., None]

    # soft drop shadow plus a tighter contact shadow
    def sh(rad, off, sig, op):
        f = cov(np.hypot(dx, dy - off * k) - rad * k)
        return blur(f, sig * k * SS) * op
    if small or D > 150:                           # tighter: 32 alpha steps would show a wide one as rings
        s1, s2 = sh(42, 5, 3.4, .26), sh(43, 2.4, 1.8, .26)
    else:
        s1, s2 = sh(41, 7, 7, .33), sh(42.5, 2.2, 2.2, .30)
    s = 1 - (1 - s1) * (1 - s2)
    c, a = over(col, cov(r - R), np.zeros_like(col), s)
    return down(c, a)


# --- wallpapers ------------------------------------------------------------------------------------
W, H = 360, 480


def wall_graphite():
    """Quiet dark satin: one lamp above, two folds so wide that no edge shows. The glass has to stand out."""
    x, y = grid(W, H, 2)
    # r = g = b: the three channels then step together in RGB565 and the grey stays clean
    c = ramp([(0, "525252"), (150, "404040"), (330, "2B2B2B"), (480, "1E1E1E")], y)
    c = lerp(c, hexrgb("ACACAC"), .17 * np.exp(-(((x - 180) / 190) ** 2 + ((y + 20) / 150) ** 2)))
    for y0, sl, bow, amp in ((118, .34, .0011, .034), (322, -.30, .0009, .028)):
        e = y - (y0 + sl * (x - 180) + bow * (x - 180) ** 2)
        c = lerp(c, (1, 1, 1), amp * smooth(-34, 10, e) * np.exp(-np.maximum(e, 0) / 74))
    c = c * (1 - .20 * smooth(.62, 1.12, np.hypot((x - 180) / 250, (y - 225) / 300)))[..., None]
    return down(c, np.ones_like(x), 2)


def wall_dusk():
    """Evening sky behind out-of-focus lights."""
    x, y = grid(W, H, 2)
    c = ramp([(0, "0B1230"), (150, "1E2358"), (290, "49306E"), (400, "7A3F6C"), (480, "98534F")], y)
    rng = np.random.default_rng(7)
    for i in range(26):
        px, py = rng.uniform(-20, 380), 480 - abs(rng.normal(0, 150))
        rad = rng.uniform(14, 46)
        hue = hexrgb(("FFC58A", "FF9E8C", "C9A2FF", "8FB4FF")[int(rng.integers(4))])
        d = np.hypot(x - px, y - py) - rad
        soft = 1.6 + rad * .05
        body = smooth(soft, -soft, d)
        rimm = np.exp(-((d + 1.8) / 1.8) ** 2)
        c = lerp(c, hue, rng.uniform(.045, .10) * body + .045 * rimm)
    c = c * (1 - .18 * smooth(.55, 1.05, np.hypot((x - 180) / 300, (y - 240) / 380)))[..., None]
    return down(c, np.ones_like(x), 2)


def wall_tide():
    """Layers of deep water, each with a lit crest."""
    x, y = grid(W, H, 2)
    c = vgrad(y, [(0, "256470"), (90, "1D5564"), (200, "17495A")])
    lamp = np.exp(-(((x - 250) / 170) ** 2 + ((y - 10) / 110) ** 2))
    c = lerp(c, hexrgb("BFEDE4"), .11 * lamp)
    rng = np.random.default_rng(21)
    tone = ["23616F", "1C5363", "164556", "113847", "0D2C3A", "0A222E"]
    for i, h in enumerate(tone):
        p = rng.uniform(0, 6.28, 3)
        base = 84 + i * 76
        e = y - (base + 20 * np.sin(x / 88 + p[0]) + 9 * np.sin(x / 41 + p[1]) + 14 * np.sin(x / 190 + p[2]))
        c = lerp(c, (0, 0, 0), .24 * np.exp(-np.maximum(-e, 0) / 18) * (e < 0))
        lay = hexrgb(h) * np.interp(e, [0, 70], [1.18, .86])[..., None].astype(F)
        cr = np.exp(-np.maximum(e, 0) / 1.5) * (.20 - .02 * i) * (.35 + .65 * np.sin(x / 120 + p[0] + .6) ** 2)
        lay = lerp(lay, hexrgb("C8F4EC"), cr)
        c = lerp(c, lay, smooth(-.4, .4, e))
    return down(c, np.ones_like(x), 2)


# --- bars, rows, panels, buttons ------------------------------------------------------------------------
def strip(h, stops, w=8):
    """Full-height gradient strip. 8 px wide so the 4 x 4 pattern stays whole when it is repeated."""
    x, y = grid(w, h)
    return down(vgrad(y, stops), np.ones_like(x))


def bars():
    o = {}
    o["bar_light"] = strip(32, [(0, "FAFBFB"), (1, "FAFBFB"), (1, "F0F1F2"), (16, "D9DBDD"), (30, "B6B9BC"), (31, "B0B3B6"), (31, "515356"), (32, "515356")])
    o["bar_dark"] = strip(32, [(0, "5E6165"), (1, "5E6165"), (1, "45484C"), (15, "26282B"), (15, "111214"), (31, "08090A"), (31, "000000"), (32, "000000")])
    o["bar_shadow"] = shadow_strip(6, .38)
    o["strip_blue"] = strip(48, [(0, "D2DAE6"), (1, "D2DAE6"), (1, "B0BED2"), (23, "8D9FBA"), (23, "8294B1"), (47, "6A80A2"), (47, "2C3644"), (48, "2C3644")])
    o["section_bar"] = strip(24, [(0, "A6B1BD"), (1, "A6B1BD"), (1, "93A0AE"), (23, "B3BDC8"), (23, "8C98A5"), (24, "8C98A5")])
    # F7F7F7 is exact in RGB565, so most of the page needs no pattern at all
    o["page_empty"] = strip(448, [(0, "FFFFFF"), (18, "F7F7F7"), (292, "F7F7F7"), (448, "D4D6D9")], 4)
    o["row_white"] = strip(64, [(0, "FFFFFF"), (63, "FFFFFF"), (63, "D6D8DB"), (64, "D6D8DB")])
    o["row_selected"] = strip(64, [(0, "8CCBF2"), (1, "8CCBF2"), (1, "1AA0EC"), (63, "0A5CCB"), (63, "063C80"), (64, "063C80")])
    o["row_dark"] = strip(64, [(0, "34373B"), (1, "34373B"), (1, "25272A"), (63, "1C1E20"), (63, "0B0C0D"), (64, "0B0C0D")])
    x, y = grid(8, 8)
    base = np.ones(x.shape + (3,), F) * hexrgb("C4CCD5")
    o["page_stripes"] = down(lerp(base, (1, 1, 1), .22 * (x < 2) + .05 * ((x >= 5) & (x < 6))), np.ones_like(x))
    # charcoal page for Now Playing and the queue: fine cloth, period 4
    base = np.ones(x.shape + (3,), F) * hexrgb("26282B")
    w1 = ((np.floor(x) + np.floor(y)) % 4 < 1)
    w2 = ((np.floor(x) - np.floor(y)) % 4 == 2)
    c = lerp(lerp(base, (1, 1, 1), .035 * w1), (0, 0, 0), .16 * w2)
    o["page_cloth"] = down(c, np.ones_like(x))
    return o


def shadow_strip(h, a0):
    """Black that fades away below an edge."""
    x, y = grid(8, h)
    a = a0 * (1 - y / h) ** 2
    return down(np.zeros(x.shape + (3,), F), a.astype(F))


def panel(w, h, pad, r, fill, line, shadow, sh_dy, sh_sig, top_light=0., bottom_dark=0., inset=0.):
    """Rounded box inside a picture with room for its shadow. fill(X, Y, dist) gives colour, alpha."""
    pw, ph = w + 2 * pad, h + 2 * pad
    x, y = grid(pw, ph)
    d = sdbox(x, y, pad, pad, pad + w, pad + h, r)
    c, a = fill(x - pad, y - pad, d)
    di = sdbox(x, y, pad + 1, pad + 1, pad + w - 1, pad + h - 1, r - 1)
    if top_light:   # 1 px light line that follows the round top
        up = sdbox(x, y - 1, pad + 1, pad + 1, pad + w - 1, pad + h - 1, r - 1)
        c = lerp(c, (1, 1, 1), top_light * cov(di) * (1 - cov(up)) * (y < pad + h / 2))
    if bottom_dark:
        lo = sdbox(x, y + 1, pad + 1, pad + 1, pad + w - 1, pad + h - 1, r - 1)
        c = lerp(c, (0, 0, 0), bottom_dark * cov(di) * (1 - cov(lo)) * (y > pad + h / 2))
    if inset:
        c = lerp(c, (0, 0, 0), inset * np.exp(-np.maximum(y - pad - 1, 0) / 2.2) * cov(di))
    if line is not None:
        edge = 1 - cov(di)
        c = lerp(c, hexrgb(line), edge)
        a = np.maximum(a, edge)
    a = a * cov(d)
    sh = blur(cov(sdbox(x, y - sh_dy, pad, pad, pad + w, pad + h, r)), max(sh_sig, .01) * SS) * shadow
    return down(*over(c, a.astype(F), np.zeros_like(c), sh.astype(F)))


def flat(hexc, al=1.):
    return lambda x, y, d: (np.ones(x.shape + (3,), F) * hexrgb(hexc), np.full(x.shape, al, F))


def grad(stops, al=1.):
    return lambda x, y, d: (vgrad(y, stops), np.full(x.shape, al, F))


BTN = {  # top line, light, before the step, after the step, bottom, line, pressed factor
    "navy":  ("F0F1F4", "C4C8D1", "66758F", "424C64", "5A6682", "050D24"),
    "blue":  ("B9D2FF", "7EABF0", "3A74E2", "1F59D6", "2F74EE", "0D2A66"),
    "red":   ("FFC4BC", "F08A80", "D03A30", "B01810", "D43A2A", "4A0805"),
    "green": ("CDF8C8", "86E07E", "3C9E3A", "128014", "1E9A1C", "063A06"),
    "grey":  ("F4F5F6", "CDD0D3", "85888D", "696C71", "83868B", "2A2B2D"),
    "black": ("7C7F84", "55585D", "2C2E31", "0E0F10", "1E2022", "000000"),
    "slate": ("DCE1E8", "A4AEBB", "5A6675", "384251", "52606F", "141A22"),     # white words read better than on grey
    "light": ("FFFFFF", "F4F5F6", "E2E4E7", "D6D9DD", "C9CCD0", "7E848B"),     # dark words; quiet next to a cover
}


def button(kind, pressed=False, w=40, h=46, r=7):
    """Glass button, fixed height, drawn as left cap, 4 px middle, right cap. 2 px margin below for the lip."""
    tl, a, b, c_, e, ln = BTN[kind]
    pw, ph = w, h + 2
    x, y = grid(pw, ph)
    f = .58 if pressed else 1.
    m = h * .48
    d = sdbox(x, y, 0, 0, w, h, r)
    di = sdbox(x, y, 1, 1, w - 1, h - 1, r - 1)
    c = vgrad(y, [(1, a), (m, b), (m, c_), (h - 1, e)])
    up = sdbox(x, y - 1, 1, 1, w - 1, h - 1, r - 1)
    c = lerp(c, hexrgb(tl), cov(di) * (1 - cov(up)) * (y < h / 2) * (.25 if pressed else 1))
    side = smooth(1.6, 0, -di) * (y > r)
    c = lerp(c, (1, 1, 1), .14 * side)
    c = c * f
    if pressed:
        c = c * (1 - .35 * np.exp(-np.maximum(y - 1, 0) / 3.))[..., None]
    c = lerp(c, hexrgb(ln), 1 - cov(di))
    lip = cov(sdbox(x, y - 1.2, 0, 0, w, h, r)) * .26          # light lip under the cut
    return down(*over(c, cov(d), np.ones_like(c), lip.astype(F)))


def dialog():
    """Navy glass box, fixed width 284. Use as top 64, repeated middle 8, bottom 40; pad 16."""
    w, h, pad, r = 284, 112, 16, 11

    def fill(x, y, d):
        c = np.ones(x.shape + (3,), F) * hexrgb("1E2B4C")
        c = lerp(c, hexrgb("2C3D68"), .55 * smooth(70, 0, y))
        cut_y = 24 - 9 * ((x - w / 2) / (w / 2)) ** 2 + 4
        g = np.interp(y, [2, 7, 28], [.62, .50, .20]).astype(F) * smooth(.35, -.35, y - cut_y)
        c = lerp(c, hexrgb("F2F5FF"), g)
        c = lerp(c, hexrgb("DDE0E7"), smooth(-2.5, -1.9, d) * smooth(0, -.5, d + .2))
        inner = np.exp(-((d + 3.2) / .8) ** 2)
        c = lerp(c, (0, 0, 0), .35 * inner)
        return c, np.ones(x.shape, F)              # solid: the inside is a plain copy on the player
    return panel(w, h, pad, r, fill, None, .58, 4, 5)


def slab(w, h, r=14, pad=16):
    """Solid dark glass for things that float over a page. Nothing shows through, so words on it stay clean."""
    return panel(w, h, pad, r, grad([(0, "44454A"), (h * .42, "2B2C30"), (h, "1A1A1D")]), "060607", .50, 4, 5, top_light=.34)


def cover_shadow():
    """Shadow frame for a cover of any size; the middle is clear. The cover goes at pad, pad."""
    w = h = 48
    pad = 14
    x, y = grid(w + 2 * pad, h + 2 * pad)
    s = 1 - (1 - .62 * blur(cov(sdbox(x, y - 5, pad, pad, pad + w, pad + h, 2)), 4.6 * SS)) * \
        (1 - .40 * blur(cov(sdbox(x, y - 1, pad, pad, pad + w, pad + h, 1)), 1.1 * SS))
    inside = cov(sdbox(x, y, pad, pad, pad + w, pad + h, .01))
    return down(np.zeros(x.shape + (3,), F), (s * (1 - inside)).astype(F))


def panels():
    o = {}
    # list card: white, cool grey line, a light lip below so it sits in the striped page
    o["card_white"] = panel(40, 40, 4, 12, flat("FFFFFF"), "98A0A8", .20, 1, 1.3, inset=.05)
    sel = [(0, "1AA0EC"), (64, "0A5CCB")]
    o["card_selected"] = panel(40, 64, 4, 12, grad(sel), "1B5FA8", .20, 1, 1.3, top_light=.55)
    o["card_dark"] = panel(40, 64, 8, 12, grad([(0, "3E4146"), (20, "2E3034"), (64, "26282B")]), "08090A", .45, 3, 3, top_light=.26)
    o["field"] = panel(40, 38, 2, 19, flat("FFFFFF"), "6F7C8C", .0, 0, .1, inset=.30)
    o["dialog"] = dialog()
    o["volume_panel"] = slab(164, 164)
    o["index_tile"] = slab(116, 116)
    o["toast"] = slab(48, 48, 12)
    o["cover_shadow"] = cover_shadow()
    for k in BTN:
        o["btn_" + k] = button(k)
        o["btn_%s_down" % k] = button(k, True)
    return o


# --- sliders, switch, battery ------------------------------------------------------------------------
def knob(D, pic, oy=3):
    """Brushed steel ball knob seen from the front."""
    x, y = grid(pic, pic)
    R = D / 2
    cx, cy = pic / 2, oy + R
    dx, dy = x - cx, y - cy
    r = np.hypot(dx, dy)
    dep = R - r
    v = dy / R
    c = vgrad(v, [(-1, "FFFFFF"), (-.1, "D6D9DD"), (1, "8E949B")])
    ang = np.arctan2(dy, dx)
    sheen = .5 + .5 * np.cos(2 * ang + .0)              # two bright fans left and right, as turned metal
    c = lerp(c, (1, 1, 1), .20 * sheen ** 3 * smooth(0, R * .5, r))
    c = lerp(c, (0, 0, 0), .10 * (.5 - .5 * np.cos(2 * ang)) ** 3 * smooth(0, R * .5, r))
    dish = np.hypot(dx, dy) - R * .56                    # shallow dish in the middle
    c = lerp(c, vgrad(-v, [(-.6, "FFFFFF"), (.6, "B4B9BE")]), .55 * smooth(.6, -.6, dish))
    c = lerp(c, (1, 1, 1), .85 * smooth(2.4, 1.4, dep) * smooth(.6, 1.1, dep) * smooth(.2, -.8, v))
    c = lerp(c, hexrgb("54585E"), smooth(1.1, .5, dep))
    f = cov(np.hypot(dx, dy - 2) - R * .98)
    s = blur(f, 1.9 * SS) * .55
    return down(*over(c, cov(r - R), np.zeros_like(c), s.astype(F)))


def track(w, h, pad, stops, line, lip):
    """Groove or its filling. Horizontal 3-slice."""
    x, y = grid(w, h + 2 * pad)
    d = sdbox(x, y, 0, pad, w, pad + h, h / 2)
    di = sdbox(x, y, 1, pad + 1, w - 1, pad + h - 1, h / 2 - 1)
    c = lerp(vgrad(y - pad, stops), hexrgb(line), 1 - cov(di))
    l = cov(sdbox(x, y - 1, 0, pad, w, pad + h, h / 2)) * lip
    return down(*over(c, cov(d), np.ones_like(c), l.astype(F)))


def switch(on):
    w, h = 62, 34
    x, y = grid(w, h + 2)
    d = sdbox(x, y, 0, 0, w, h, 7)
    di = sdbox(x, y, 1, 1, w - 1, h - 1, 6)
    if on:
        c = vgrad(y, [(0, "2558BE"), (17, "3676E0"), (17, "3F80E8"), (34, "68A2F6")])
    else:
        c = vgrad(y, [(0, "CDD0D4"), (17, "E6E8EA"), (17, "EFF0F1"), (34, "FAFAFB")])
    c = lerp(c, (0, 0, 0), .42 * np.exp(-np.maximum(y - 1, 0) / 2.6) + .22 * np.exp(-np.maximum(x - 1, 0) / 2.))
    # the word ON or OFF is text, drawn by the player on top
    x0 = w - 21 if on else 1
    ks = blur(cov(sdbox(x, y, x0, 1, x0 + 20, h - 1, 6)), 1.8 * SS) * .5
    c = c * (1 - ks)[..., None]
    kd = sdbox(x, y, x0, 1, x0 + 20, h - 1, 6)
    kc = vgrad(y, [(1, "FFFFFF"), (2, "D2D4D6"), (17, "E4E6E8"), (33, "FBFBFB")])
    for gx in (7, 10, 13):                                # three grip lines
        kc = lerp(kc, (0, 0, 0), .24 * cov(np.abs(x - x0 - gx) - .5) * (y > 11) * (y < 23))
        kc = lerp(kc, (1, 1, 1), .9 * cov(np.abs(x - x0 - gx - 1) - .5) * (y > 11) * (y < 23))
    kc = lerp(kc, hexrgb("7E8388"), 1 - cov(kd + 1))
    c = lerp(c, kc, cov(kd))
    c = lerp(c, hexrgb("274B8C" if on else "8B9096"), 1 - cov(di))
    lip = cov(sdbox(x, y - 1.2, 0, 0, w, h, 7)) * .28
    return down(*over(c, cov(d), np.ones_like(c), lip.astype(F)))


def battery(level, style):
    """28 x 16 picture. style: light bar (green glass), dark (white), low (red)."""
    x, y = grid(28, 16)
    dark = style != "light"
    line = hexrgb("FFFFFF" if dark else "5C6064")
    d = sdbox(x, y, 1, 2, 24, 14, 2.5)
    frame = cov(d) * (1 - cov(d + 1))
    nub = cov(sdbox(x, y, 24, 5.5, 26, 10.5, 1))
    c = np.zeros(x.shape + (3,), F) + line
    a = np.maximum(frame, nub)
    well = cov(d + 1)
    c2 = np.ones_like(c) * hexrgb("303236" if dark else "A9ADB1")
    c, a = over(c, a, c2, well * (.55 if dark else .8))
    n = 19 * level / 100.
    if n > 0:
        red = level <= 20
        st = ([(4, "FFB4A8"), (8, "F0685A"), (8, "D02A1C"), (12, "E8503C")] if red else
              [(4, "FFFFFF"), (8, "F2F4F6"), (8, "D4D8DC"), (12, "ECEEF0")] if dark else
              [(4, "D6F7BE"), (8, "94DB6A"), (8, "4E9C2C"), (12, "62B83A")])
        f = cov(sdbox(x, y, 3, 4, 3 + n, 12, min(1, n / 2)))
        c, a = over(vgrad(y, st), f, c, a)
    if not dark:
        lip = cov(sdbox(x, y - 1, 1, 2, 24, 14, 2.5)) * .6
        c, a = over(c, a, np.ones_like(c), lip.astype(F))
    return down(c, a.astype(F))


def controls_art():
    o = {}
    o["knob"] = knob(30, 38)
    o["knob_small"] = knob(20, 26, 2)
    # dark groove and blue light for dark pages, grey groove for white cards
    o["track_dark"] = track(24, 10, 1, [(0, "050607"), (10, "3A3D42")], "000000", .16)
    o["track_light"] = track(24, 10, 1, [(0, "8E949B"), (4, "C6CACE"), (10, "EEF0F1")], "7C828A", .9)
    o["track_fill"] = track(24, 10, 1, [(0, "1B4FB4"), (3, "4C94F4"), (5, "2F78E8"), (10, "7CC0FF")], "143A80", 0)
    o["track_fill_white"] = track(24, 10, 1, [(0, "FFFFFF"), (5, "F1F3F5"), (5, "D6DADE"), (10, "EEF0F2")], "9CA2A9", 0)
    o["switch_on"], o["switch_off"] = switch(True), switch(False)
    for lv in (0, 10, 20, 40, 60, 80, 100):
        o["battery_light_%d" % lv] = battery(lv, "light")
        o["battery_dark_%d" % lv] = battery(lv, "dark")
    for nm, al in (("dot_on", 1.), ("dot_off", .45)):
        x, y = grid(12, 12)
        f = cov(np.hypot(x - 6, y - 5.5) - 4)
        s = blur(cov(np.hypot(x - 6, y - 6.5) - 4), .8 * SS) * .45
        o[nm] = down(*over(np.ones(x.shape + (3,), F), (f * al).astype(F), np.zeros(x.shape + (3,), F), (s * (1 - f)).astype(F)))
    return o


def symbol(name, size, pic, style, pich=None):
    """Loose symbol (transport, overlay, status). Styles: white, blue (lit), grey (on paper), red, press."""
    w, h = pic, pich or pic
    return inked(glyph(name, size, w, h, w / 2, h / 2, table=glyphs.CONTROLS), size, style)


def inked(m, size, style):
    """Light and shadow for a mask."""
    w, h = m.shape[1] // SS, m.shape[0] // SS
    x, y = grid(w, h)
    v = (y - h / 2) / (size / 2)
    st = dict(white=[(-1, "FFFFFF"), (0, "F7F8FA"), (0, "DDE1E6"), (1, "F4F6F8")],
              blue=[(-1, "D8F4FF"), (0, "7CCBFF"), (0, "36A4FA"), (1, "6CC6FF")],
              red=[(-1, "FFC0B4"), (0, "FF6E62"), (0, "EE3A34"), (1, "FF7464")],
              grey=[(-1, "6A7078"), (1, "868C94")], sel=[(-1, "FFFFFF"), (1, "FFFFFF")],
              check=[(-1, "2C62BC"), (1, "3C84E4")], stat=[(-1, "464B53"), (1, "4E535B")], press=[(-1, "C7D0DB"), (1, "B2BDCA")])[style]
    c = vgrad(v, st)
    z = np.zeros_like(c)
    if style in ("white", "blue", "red"):
        k = size / 40
        low = np.clip(m - shift(m, -max(1, int(.8 * SS))), 0, 1)
        c = c * (1 - .18 * low)[..., None]
        s = blur(shift(m, int(1.3 * SS)), (.9 + .5 * k) * SS) * .62
        if style != "white":
            glow = blur(m, 2.6 * SS) * .55
            c2, a2 = over(np.ones_like(c) * hexrgb("2C94FF" if style == "blue" else "FF3020"), glow.astype(F), z, s.astype(F))
            return down(*over(c, m, c2, a2))
        return down(*over(c, m, z, s.astype(F)))
    if style == "press":                                   # pressed into light paper
        top = np.clip(m - shift(m, int(1.2 * SS)), 0, 1)
        c = lerp(c, hexrgb("7C8998"), .75 * blur(top, .5 * SS))
        lip = shift(m, int(1.2 * SS))
        return down(*over(c, m, np.ones_like(c), lip * .95))
    if style == "sel":
        return down(*over(c, m, z, shift(m, -SS) * .45))
    return down(*over(c, m, np.ones_like(c), shift(m, SS) * {"grey": .9, "stat": .75}.get(style, 0)))


def symbols():
    o = {}
    for n, s, p in (("play", 44, 56), ("pause", 42, 56), ("next", 42, 56), ("previous", 42, 56)):
        o["sym_" + n] = symbol(n, s, p, "white")
    for n in ("shuffle", "repeat", "repeat_one", "list", "lyrics", "heart"):
        o["sym_" + n] = symbol(n, 28, 40, "white")
        o["sym_%s_on" % n] = symbol(n, 28, 40, "red" if n == "heart" else "blue")
    for n in ("speaker_mute", "speaker_0", "speaker_1", "speaker_2", "speaker_3"):
        o["sym_" + n] = symbol(n, 24, 32, "white")
        o["big_" + n] = symbol(n, 76, 92, "white")
        o["paper_" + n] = symbol(n, 22, 28, "grey")
    o["chevron_grey"] = symbol("chevron", 15, 16, "grey", 20)
    o["chevron_sel"] = symbol("chevron", 15, 16, "sel", 20)
    o["check_blue"] = symbol("check", 17, 24, "check")
    o["check_sel"] = symbol("check", 17, 24, "sel")
    for n in glyphs.STATUS:
        m = np.asarray(Image.open(io.BytesIO(bytes(resvg_py.svg_to_bytes(
            svg_string=glyphs.status_svg(n), width=16 * SS, height=16 * SS)))).convert("RGBA"), F)[..., 3] / 255
        o["stat_%s_dark" % n] = inked(m, 14, "sel")
        o["stat_%s_light" % n] = inked(m, 14, "stat")
    o["press_note"] = press_icon("music", 196, 204)
    o["press_card"] = press_icon("storage", 168, 176)
    return o


def press_icon(name, size, pic):
    global _mask_cache
    glyphs.CONTROLS.setdefault("_" + name, glyphs.ICONS[name])
    return symbol("_" + name, size, pic, "press")


def list_symbols():
    """Flat grey and white list symbols for every section, 30 px."""
    o = {}
    for n in glyphs.ICONS:
        glyphs.CONTROLS.setdefault("_" + n, glyphs.ICONS[n])
        o["list_" + n] = symbol("_" + n, 30, 36, "grey")
        o["list_%s_sel" % n] = symbol("_" + n, 30, 36, "sel")
    return o


# --- default cover -------------------------------------------------------------------------------------
def cover(n):
    """A record lying on a dark sleeve, lit by a window from the upper left."""
    ss = 4 if n <= 128 else 3
    x, y = grid(n, n, ss)
    x, y = x / n * 2 - 1, y / n * 2 - 1
    c = vgrad(y, [(-1, "70767E"), (1, "34383D")])
    c = lerp(c, (1, 1, 1), .16 * np.exp(-((x + .5) ** 2 + (y + .9) ** 2) / .5))
    r = np.hypot(x, y)
    R = .82
    sig = .045 * n * ss / 2
    s = blur(np.pad(smooth(.01, -.01, np.hypot(x, y - .05) - R), int(4 * sig)), sig)
    q = int(4 * sig)
    c = c * (1 - .62 * s[q:-q, q:-q])[..., None]
    # grooves: rings of slightly different depth, and two fans of light
    a = np.arctan2(y, x)
    fan = np.maximum(np.cos(a + 2.25), 0) ** 14 + .75 * np.maximum(np.cos(a - .89), 0) ** 14
    fan2 = .35 * np.maximum(np.cos(a + 1.72), 0) ** 30 + .25 * np.maximum(np.cos(a - 1.42), 0) ** 30
    rng = np.random.default_rng(3)
    rings = np.interp(r, np.linspace(0, 1, 90), rng.uniform(.72, 1., 90)).astype(F)
    gap = sum(np.exp(-((r - q0) / .006) ** 2) for q0 in (.45, .56, .69))
    v = hexrgb("101113") * np.ones(x.shape + (3,), F)
    v = lerp(v, hexrgb("C4CFDC"), np.clip(.05 + .50 * (fan + fan2) * rings, 0, 1) * (1 - .55 * gap))
    v = lerp(v, (1, 1, 1), .35 * np.exp(-((r - R + .012) / .007) ** 2) * smooth(.2, -.9, y))
    c = lerp(c, v, smooth(.004, -.004, r - R))
    # label
    lab = ramp([(-.32, "FFC24A"), (0, "F08A1C"), (.32, "C4500A")], y)
    lab = lerp(lab, (1, 1, 1), .30 * smooth(.006, -.006, y + .02 - .06 * (1 - (x / .3) ** 2)) * np.interp(y, [-.3, .05], [1, .35]))
    lab = lerp(lab, (0, 0, 0), .35 * smooth(.030, .0, .31 - r))
    lab = lerp(lab, (1, 1, 1), .5 * np.exp(-((r - .24) / .004) ** 2))
    c = lerp(c, lab, smooth(.004, -.004, r - .31))
    hole = smooth(.005, -.005, r - .035)
    c = lerp(c, vgrad(y, [(-.035, "0A0A0A"), (.035, "6A6F75")]), hole)
    # edge of the sleeve
    c = lerp(c, (1, 1, 1), .34 * (1 + y < 2. / n))
    c = lerp(c, (0, 0, 0), .35 * (1 - y < 2. / n))
    return down(c, np.ones_like(x), ss)


# --- set ------------------------------------------------------------------------------------------------
HOME = (108, 140, 16, 8)     # disc, picture, x and y of the disc in the picture
SMALL = (44, 56, 6, 4)


def build(only=None):
    o, meta = {}, {}
    want = lambda k: not only or k in only

    def add(pics, **kw):
        for k, v in pics.items():
            o[k] = v
            meta[k] = dict(w=v.shape[1], h=v.shape[0], **kw)
    if want("icons"):
        for n in PAIRS:
            for tag, (D, p, ox, oy) in (("icon_", HOME), ("small_", SMALL)):
                add({tag + n: glass_icon(n, D, p, ox, oy)}, kind="icon", disc=D, disc_x=ox, disc_y=oy)
        for n in PAIRS2:
            add({n: glass_icon(n, 200, 256, 28, 16)}, kind="icon", disc=200, disc_x=28, disc_y=16)
    if want("walls"):
        add(dict(wall_graphite=wall_graphite(), wall_dusk=wall_dusk(), wall_tide=wall_tide()), kind="wall")
    if want("bars"):
        add(bars(), kind="strip", repeat="x")
    if want("panels"):
        add(panels(), kind="panel")
        for k, s in dict(card_white=(18, 18, 18, 18, 4), card_selected=(18, 18, 34, 34, 4), card_dark=(22, 22, 40, 36, 8),
                         field=(20, 20, 21, 21, 2), dialog=(158, 158, 80, 56, 16), cover_shadow=(30, 30, 34, 34, 14),
                         toast=(38, 38, 80, 0, 16)).items():
            meta[k].update(slice_l=s[0], slice_r=s[1], slice_t=s[2], slice_b=s[3], pad=s[4])
        for k in meta:
            if k.startswith("btn_"):
                wd = meta[k]["w"]
                meta[k].update(slice_l=(wd - 4) // 2, slice_r=wd - 4 - (wd - 4) // 2, slice_t=meta[k]["h"], slice_b=0, lip=2)
    if want("controls"):
        add(controls_art(), kind="control")
        for k in meta:
            if k.startswith("track_"):
                meta[k].update(slice_l=10, slice_r=10, slice_t=12, slice_b=0)
        add(symbols(), kind="symbol")
        add(list_symbols(), kind="symbol")
    if want("cover"):
        add({"cover_%d" % n: cover(n) for n in (312, 120, 64)}, kind="cover")
    if want("parts"):
        import parts
        for k, (v, m) in parts.pictures().items():
            add({k: v}, kind="part", **m)
    return o, meta


def save(o, meta, out):
    for d in ("png", "png565"):
        os.makedirs(os.path.join(out, d), exist_ok=True)
    for k, v in o.items():
        a = np.round(np.clip(v[..., 3], 0, 1) * 255).astype(np.uint8)
        clear = (a == 0)[..., None]
        c8 = np.where(clear, 0, np.round(np.clip(v[..., :3], 0, 1) * 255)).astype(np.uint8)
        c5 = np.where(clear, 0, e565(q565(v[..., :3])))
        for d, c in (("png", c8), ("png565", c5.astype(np.uint8))):
            im = Image.fromarray(np.dstack([c, a]), "RGBA") if (a < 255).any() else Image.fromarray(c)
            im.save(os.path.join(out, d, k + ".png"))
    with open(os.path.join(out, "manifest.json"), "w") as f:
        json.dump(meta, f, indent=1, sort_keys=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("out")
    ap.add_argument("--only", default="")
    ap.add_argument("--no-sheet", action="store_true")
    ap.add_argument("--font", default=os.path.join(HERE, "..", "fonts", "Inter-SemiBold.ttf"))
    a = ap.parse_args()
    pics, meta = build(set(filter(None, a.only.split(","))))
    save(pics, meta, a.out)
    if not a.no_sheet:
        import sheet
        sheet.make(pics, meta, a.out, a.font)
    print("%d pictures, %d pixels" % (len(pics), sum(p.shape[0] * p.shape[1] for p in pics.values())))
