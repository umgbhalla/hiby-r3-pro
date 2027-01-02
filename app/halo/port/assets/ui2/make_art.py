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

Rights: all shapes, colours and pictures are made here. The icon light model follows the measured
recipes in docs/design/ui3/r-icons.md (body/glass tables, layer order) with the size fixes of
docs/design/ui3/look-check.md section 3 rows 1..13; no Apple picture, font or icon is read or needed.
Tools: numpy (BSD), Pillow (MIT-CMU), resvg-py (MIT, resvg is Apache-2.0 or MIT). The labels on the
contact sheets use ui-heros (TeX Gyre Heros, GUST Font License 1.0); no letter is part of any picture.
"""
import argparse
import io
import json
import math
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

# Screen-anchored dither origins for UI3 round 1/2 gradient sprites: (screen_x, screen_y) of the
# sprite's top-left pixel, so local pixel (x, y) uses BAYER[(x+ox)%4, (y+oy)%4]. Old sprites have no
# entry and keep the old sprite-local pattern byte-for-byte. UI3-SPEC placement:
#   lock_well 24,418; lock_knob 28,422 (rest x=28); lock_sign 172,8 (no gradient);
#   silver_track/fill 15,128 scrubber; volume draws the same sprite at 15,452, and 452-128=324 is a
#     multiple of 4, so the same origin matches both fixed placements;
#   metal_knob seek knob top-left y=122 (centre 135; x frame 15); metal_knob_big volume top-left
#     y=444 (centre 459; x frame 15);
#   tile_off/tile_on picture at 9+90i,38+92j: y=38 is fixed for every slot (pitch 92 mod 4 = 0),
#     x=9 matches column 0; columns 1/3 differ by 2 (pitch 90 mod 4 = 2) and still cover all 16
#     Bayer thresholds across the 64 px interior. Precomposed q_* reference pictures use the same
#     (9,38) tile phase; q_lock_0 / q_lock use lock slot 12,278. Sign sprites are white/alpha only.
#   bar_dark is old and unchanged (8 px strip at x=0,y=0: local index == screen index).
DITHER_ORIGINS = {
    "lock_well": (24, 418), "lock_knob": (28, 422), "lock_sign": (172, 8),
    "silver_track": (15, 128), "silver_fill": (15, 128),
    "metal_knob": (15, 122), "metal_knob_big": (15, 444),
    "tile_off": (9, 38), "tile_on": (9, 38),
    "q_lock_0": (12, 278),
    # UI3 round 2: letter tile at 16,182; playlist buttons at 8,39 and 188,39 (188-8=180 is a
    # multiple of 4, so both slots share the same Bayer phase (8 mod 4, 39 mod 4) = (0,3)).
    "index_tile": (16, 182),
    "btn_playlist": (8, 39), "btn_playlist_down": (8, 39),
    "btn_playlist_lit": (8, 39), "btn_playlist_lit_down": (8, 39),
    # UI3 round 2 battery pages (15.1): glass battery at 66,170 and its mirror at 66,281.
    "batt_glass": (66, 170), "batt_charge": (66, 170), "batt_empty": (66, 170),
    "batt_mirror_charge": (66, 281), "batt_mirror_empty": (66, 281),
}
for _n in ("bt", "wifi", "out", "gain", "eq", "sleep", "usb", "home"):
    for _k in (0, 1):
        DITHER_ORIGINS["q_%s_%d" % (_n, _k)] = (9, 38)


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


def down_premul(c, a, ss=SS):
    """ss x ss average of already premultiplied coded colour and alpha, as the r-icons script.

    Plain average of coded values (not linear light): white on black averages to 128, not 188.
    Returns float RGBA 0..1 (straight colour, alpha).
    """
    h, w = a.shape[0] // ss, a.shape[1] // ss
    box = lambda v: v.reshape(h, ss, w, ss, -1).mean((1, 3))
    al = box(a)[..., 0]
    col = box(c * a[..., None]) / np.maximum(al, 1e-6)[..., None]
    return np.dstack([np.where(al[..., None] > 0, col, 0), al]).astype(F)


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
_mask_tables = {}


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


def r_mask(name, size, w, h, cx, cy, table=None, grow=0.):
    """Mask for the r-icons centered frame (100 units = disc or sign width, (0,0) centre).

    'size' is pixels per 100 units.  Returns a float mask on a w x h field at SS.
    """
    tab = table or glyphs.ICONS
    _mask_tables[id(tab)] = tab
    key = (name, round(float(size), 4), round(float(grow), 4), id(tab))
    if key not in _mask_cache:
        n = int(round(size * 1.3 * SS))
        s = glyphs.svg_centered(tab[name](), 15)
        png = bytes(resvg_py.svg_to_bytes(svg_string=s, width=n, height=n))
        m = np.asarray(Image.open(io.BytesIO(png)).convert("RGBA"), F)[..., 3] / 255
        if grow:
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


def q565(rgb, dither=True, origin=None):
    """0..1 colour to 5/6/5 levels with Halo's pattern (or plain rounding).

    origin=None keeps the old sprite-local pattern (old sprites byte-identical). With an
    (ox, oy) origin the dither is screen-anchored: B is BAYER[screen_x%4, screen_y%4], and
    level = floor((v*31 + t)/255) with v=round(255*c), t=(2*B+1)*255/32 (and 63 for green),
    the rule of ui2_draw.cpp:279.
    """
    h, w = rgb.shape[:2]
    if not dither:
        t = np.full((h, w), .5, F)
        return np.clip(np.floor(np.clip(rgb, 0, 1) * LEV + t[..., None]), 0, LEV).astype(np.int32)
    if origin is None:
        t = (BAYER[np.arange(h)[:, None] % 4, np.arange(w)[None] % 4] + .5) / 16
        return np.clip(np.floor(np.clip(rgb, 0, 1) * LEV + t[..., None]), 0, LEV).astype(np.int32)
    ox, oy = int(origin[0]), int(origin[1])
    B = BAYER[(np.arange(h)[:, None] + oy) % 4, (np.arange(w)[None] + ox) % 4]
    t = (2 * B + 1) * (255.0 / 32.0)
    v = np.clip(rgb, 0, 1) * 255.0
    r = np.floor((v[..., 0] * 31 + t) / 255.0)
    g = np.floor((v[..., 1] * 63 + t) / 255.0)
    b = np.floor((v[..., 2] * 31 + t) / 255.0)
    return np.clip(np.stack([r, g, b], -1), 0, LEV).astype(np.int32)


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


# --- glass icon: r-icons.md section 10 recipe (look-check.md section 3 corrections) ---------------
# BODY: colour at glow distance t for a disc 88 units wide (interpolated straight in coded values).
T = (31, 41, 51, 56, 61, 66)
_BODY_HEX = dict(
    orange="F7C400 F5B306 EB9006 E27B02 D36400 C55000",
    blue="0AACF8 1B9DF7 267AF0 2666E8 2251DD 1B3CD0",
    violet="C970F2 BC5CEA A741DA 9332CC 8026BE 6D1BAE",
    light="3CE1FA 35D4FB 25B7F4 1EA3F0 188EE9 1179DF",
    red="EA655B E2483C CD2B20 BC2116 A9130A 980B04",
    sky="3EC0F3 2CB2EC 0F95E0 0585D6 0170C8 005FBA",
    slate="6D84A1 637996 4F637D 455970 3C4D63 334357",
    black="334249 2F3B3F 262E30 20272A 1C2325 181F22",
    brown="A65A38 A05837 8C4B31 7F442D 6F3925 602C1C",
    white="F1F1F1 EEEEEE E4E4E4 DADADA CFCFCF C4C4C4",
)
BODY = {k: np.stack([hexrgb(c) for c in v.split()]) for k, v in _BODY_HEX.items()}

# UP: glass colour above the gloss line, 6 heights v (rows) x 3 side distances u = 0, 20, 38.
UV = (-42, -38, -32, -22, -12, -2)
_UP_HEX = dict(
    orange="EFE1CE E0CAC2 D1B3B7 ECD4BD E0C2B2 D1ABA7 E9C3A6 E0B69B D09E90 EBB482 DFA175 CF886A F0AC59 E1924C CF7541 F5A52D E58621 D26916",
    blue="95C6DE 7FADD0 6B94C1 8CBBDF 78A6D2 638DC3 7DACE1 6D9CD6 5981C7 6F9EE9 5F89DC 4A6ECC 6797F3 547AE3 3E5DD2 5B90FC 486EEB 324FD9",
    red="EFC4C4 DEB7BA CCACB1 E9B3B3 DBA7A9 C89CA0 E19A99 D6908F C38587 DA756F CD6C68 B96261 D85045 C84A42 B1403C D83121 C32A1E AD2118",
    violet="DBACE7 C695D7 B17EC6 D4A1E4 C28CD6 AC75C5 CA91E0 BC7FD5 A568C3 C37FE0 B06CD2 9854BF BF70E2 A75AD0 8C42BC BD5FE4 A048CF 842FBB",
    light="A4CFE6 8DB9DA 78A1CD 98CAE7 83B7DC 6E9FD0 86C4E9 75B4E0 609CD3 73C1F1 60AEE7 4B95D9 62C4FA 4EABEE 3990DF 4EC7FF 3BAAF4 268EE6",
    slate="A0B0C9 8D9AB5 7B85A1 96A5BF 8492AF 727D9B 8596B1 7887A4 667290 7386A2 667794 55627E 697E99 5B6D87 485770 627A93 51667D 3E5066",
    white="F9F9F9 EEEEEE E4E4E4 F3F3F3 EAEAEA E0E0E0 ECECEC E5E5E5 DBDBDB E5E5E5 DFDFDF D4D4D4 E6E6E6 DDDDDD D2D2D2 EBEBEB E1E1E1 D5D5D5",
    brown="DEB1A5 CC9A92 BA8481 D6A79B C6918A B47C78 CC988C BE867D AB716C BE887B AE776C 9C625B B07E6D 9E6B5C 8B554A A3755E 8E5F4B 7B4939",
    sky="86B7DF 799CCD 6E81BC 7AB2E0 6C98CF 627EBE 67AAE1 5994D1 5079C0 48A4E4 408ED5 3873C4 2DA6EA 298EDB 2272C9 16ABEF 1191E0 0B75CE",
    black="95A5BF 8898B2 7C8CA5 8999B1 7C8EA5 718299 77889C 6C7E92 617286 607080 576676 4C5B6A 4C5963 44505B 3A454F 373F44 323B3F 282F33",
)
UP = {k: np.stack([hexrgb(c) for c in v.split()]).reshape(6, 3, 3) for k, v in _UP_HEX.items()}


def upper(fam, u, v):
    i = np.clip(np.interp(v, UV, range(6)), 0, 4.999)
    j = np.clip(np.interp(u * u, (0, 400, 1444), range(3)), 0, 1.999)   # by u squared: no crease in the middle
    a, b = i.astype(int), j.astype(int)
    p, q = (i - a)[..., None], (j - b)[..., None]
    t = UP[fam]
    return (t[a, b] * (1 - q) + t[a, b + 1] * q) * (1 - p) + (t[a + 1, b] * (1 - q) + t[a + 1, b + 1] * q) * p


RIMA, RIMW = (0, 15, 30, 45, 60, 75, 90), (.05, .07, .14, .18, .30, .45, .62)

# Home colour families: only orange, blue, violet, light, red, sky, slate, black, brown, white.
PAIRS = {
    "music": "orange", "now_playing": "blue", "playlists": "violet", "folders": "light",
    "equalizer": "slate", "settings": "black", "favourites": "red", "recently": "white",
    "search": "violet", "bluetooth": "blue", "wifi": "sky", "usb": "slate",
    "lock": "black", "cover_flow": "light", "clock": "white", "songs": "orange",
    "albums": "orange", "artists": "orange", "genres": "orange", "album_artists": "orange",
    "queue": "blue", "diagnostics": "slate", "storage": "brown", "sleep": "black",
    "about": "white", "spare": "brown",
}
TITLES = dict(music="Music", artists="Artists", albums="Albums", songs="Songs", playlists="Playlists",
              search="Search", folders="Folders", genres="Genres", album_artists="Album Artists",
              favourites="Favourites", recently="Recently", queue="Queue", settings="Settings",
              equalizer="Equalizer", diagnostics="Diagnostics", storage="Storage", sleep="Sleep", about="About",
              now_playing="Now Playing", bluetooth="Bluetooth", wifi="Wi-Fi", usb="USB",
              lock="Lock", cover_flow="Cover Flow", clock="Clock", spare="Spare")
PAIRS2 = {                                 # big discs of the charging page, no symbol (unchanged legacy look)
    "charge_empty":  ("0C0E11", "171A1E", "282D33", "4A5560"),
    "charge_full":   ("125A0C", "1F7A16", "34A022", "A0EC64"),
}


def glass_icon(name, D, pic, ox, oy):
    """Disc of D final pixels at (ox, oy) inside a pic x pic picture, shadow included.

    Layers in order (r-icons.md section 5): shadow r41 +7 sigma7 33% black; body BODY glow;
    UP glass above the hard gloss line (u^2 mixing); sign shadow; sign; rim light; 1.05 px
    pure body outline.  Averaged 4 x 4 in coded values.
    """
    if name in PAIRS2:
        return charge_disc(name, D, pic, ox, oy)
    fam = PAIRS[name]
    k = D / 88.
    R = D / 2
    cx, cy = ox + R, oy + R
    X, Y = grid(pic, pic)
    dx, dy = X - cx, Y - cy
    u, v = dx / k, dy / k
    r = np.hypot(u, v)
    dep = (44 - r) * k                         # real pixels inside the edge
    t = np.hypot(u, .6 * (v - 90))
    col = np.stack([np.interp(t, T, BODY[fam][:, i]) for i in range(3)], -1).astype(F)
    pearl = fam == "white"
    pure = col.copy()
    m = r_mask(name, D, pic, pic, cx, cy)

    sh = (blur(shift(m, int(round(.9 * k * SS))), .9 * k * SS) * .30
          + blur(m, 1.6 * k * SS) * .14)       # short soft sign shadow
    top = np.clip((1.5 - 6 * (u / 42) ** 2 - v) * k * SS / 1.5 + .5, 0, 1)[..., None]
    col = col * (1 - top) + upper(fam, u, v) * top
    if not pearl:
        col *= (1 - sh * (1 - m))[..., None]
    if pearl:
        if name == "clock":                    # look-check row 10: numerals 2A2C2F
            ink = np.ones(col.shape, F) * hexrgb("2A2C2F")
        else:
            ink = np.stack([np.interp(v, (-44, 1.4, 1.5, 40), q)
                            for q in zip(hexrgb("3C3F43"), hexrgb("2A2C2F"), hexrgb("17181A"), hexrgb("303337"))], -1)
        col += (1 - col) * (blur(shift(m, max(1, int(k * SS))), .4 * SS) * (1 - m) * .9)[..., None]
    else:
        ink = np.stack([np.interp(v, (-30, -4, 1.4, 1.5, 12, 26), q)
                        for q in zip(*map(hexrgb, ("FFFFFF", "F7FAFE", "F2F7FD", "E4E8EE", "F2F4F7", "FFFFFF")))], -1)
    col += (ink - col) * m[..., None]

    ang = np.degrees(np.arcsin(np.clip(-v / np.maximum(r, 1e-6), -1, 1)))
    wid = (np.clip((dep - 1.0) / .3, 0, 1)
           * np.clip((np.interp(ang, (0, 55, 90), (2.2, 2.3, 3.4)) - dep)
                     / np.interp(ang, (50, 90), (.5, 1.4)), 0, 1))
    col += (1 - col) * (np.interp(ang, RIMA, RIMW) * (ang > -4) * wid * 1.5)[..., None]
    edge = np.clip((1.05 - dep) / .3, 0, 1)[..., None]                      # 1.05 px outline: body without gloss
    col = col * (1 - edge) + pure * np.interp(ang, (-90, -20, 90), (.76, .90, .90))[..., None] * (.88 if pearl else 1) * edge

    disc = np.clip(.5 + dep * SS, 0, 1)
    s = blur(np.clip(.5 + (41 - np.hypot(u, v - 7)) * k * SS, 0, 1), 7 * k * SS) * .33   # the only drop shadow
    al = disc + s * (1 - disc)
    c = col * disc[..., None]                  # shadow is black: premultiplied
    return down_premul(c, al)


def charge_disc(name, D, pic, ox, oy):
    """The two big discs of the charging page (battery, not an app icon): kept as before."""
    X, Y = grid(pic, pic)
    k = D / 88.
    R = D / 2
    cx, cy = ox + R, oy + R
    dx, dy = X - cx, Y - cy
    r = np.hypot(dx, dy)
    dep = R - r
    up = -dy / np.maximum(r, 1e-3)
    u, v = dx / k, dy / k
    t = np.hypot(u, .6 * (v - 90))
    c3, c2, c1, c0 = PAIRS2[name]
    col = ramp([(32, c0), (45, c1), (56, c2), (67, c3)], t)
    col = lerp(col, hexrgb(c1), .50 * np.exp(-((u / 28) ** 2 + ((v + 14) / 22) ** 2)) * smooth(16, -6, v))
    side = smooth(12, 46, np.abs(u)) * np.exp(-((v - 4) / 24) ** 2)
    col *= (1 - .17 * side)[..., None]
    lip = np.exp(-((dep - 2.6 * k) / (2. * k)) ** 2) * smooth(-.55, -1., up)
    col = lerp(col, np.minimum(hexrgb(c0) * 1.06 + .05, 1), .32 * lip)

    ycut = 1.5 - 6 * (u / 42) ** 2
    gl = np.clip(.67 - .0154 * (v + 38), .10, .72) - .03 * smooth(20, 44, np.abs(u))
    gl += .16 * np.exp(-np.maximum(dep, 0) / (2.4 * k)) * smooth(.5, 1., up)
    gcov = smooth(.35, -.35, (v - ycut) * k)
    gl = np.clip(gl, 0, 1) * gcov
    gl += .07 * np.exp(-((v - ycut + .9) / 1.0) ** 2) * gcov
    col = lerp(col, (1, 1, 1), gl)

    rim = np.interp(up, [-1, -.35, 0, .5, .87, 1], [.10, .02, .15, .18, .60, .90]).astype(F)
    wr = smooth(.7, 1.15, dep) * smooth(2.7 * max(k, .8), 1.7, dep)
    col = lerp(col, (1, 1, 1), rim * wr)
    col *= (1 - np.interp(up, [-1, 0, 1], [.14, .30, .34]) * smooth(1.25, .55, dep))[..., None]

    def sh(rad, off, sig, op):
        f = cov(np.hypot(dx, dy - off * k) - rad * k)
        return blur(f, sig * k * SS) * op
    s1, s2 = sh(42, 5, 3.4, .26), sh(43, 2.4, 1.8, .26)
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
    o["bar_dark"] = strip(32, [(0, "3B3B3B"), (31, "2E2E2E")])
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
    # UI3 7.3 #9 playlist toolbar: 40 x 40 picture (38 body + 2 lip). Normal and lit (Done/edit).
    "playlist": ("C9D4E6", "95A7CB", "678CB6", "597FAC", "5681AE", "526271"),
    "playlist_lit": ("BBD4FF", "85ADEA", "3B8FEF", "1F7BDE", "0F78E1", "1B5FBF"),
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


def index_tile():
    """UI3 7.3 #4 letter tile 116 x 116: radius 19, base 6B6B6B, gloss 868686 above a slanted
    gloss line, 1 px inner line CACACA. Opaque inside, transparent outside; no letter, no shadow."""
    w = h = 116
    x, y = grid(w, h)
    d = sdbox(x, y, 0, 0, w, h, 19)
    c = np.ones(x.shape + (3,), F) * hexrgb("6B6B6B")
    # slanted gloss line: left y=48, right y=32, gloss (868686) above it
    yl = 48.0 - 16.0 * x / w
    c = lerp(c, hexrgb("868686"), cov(y - yl))
    c = lerp(c, hexrgb("CACACA"), 1 - cov(sdbox(x, y, 1, 1, w - 1, h - 1, 18)))
    return down(c, cov(d))


def slab(w, h, r=14, pad=16):
    """Solid dark glass for things that float over a page. Nothing shows through, so words on it stay clean."""
    return panel(w, h, pad, r, grad([(0, "44454A"), (h * .42, "2B2C30"), (h, "1A1A1D")]), "060607", .50, 4, 5, top_light=.34)


def ui3_warning():
    """White warning triangle with the exclamation mark cut out (transparent), 32 x 32."""
    m = glyph("warning", 24, 32, 32, 16, 16, table=glyphs.CONTROLS)
    return down(np.ones((32 * SS, 32 * SS, 3), F), m.astype(F))


def ui3_vtrack_fill_off():
    """Equalizer-off vertical slider fill, 12 x 24: same shape as vtrack_fill, grey A8ACB2, grey edge."""
    x, y = grid(12, 24)
    c = vgrad(x, [(1, "A8ACB2"), (4, "B6BABF"), (6, "A8ACB2"), (11, "9B9FA5")])
    c = lerp(c, hexrgb("74787E"), 1 - cov(sdbox(x, y, 2, 2, 10, 22, 4)))
    return down(c, cov(sdbox(x, y, 1, 1, 11, 23, 5)))


def ui3_battery(level):
    """Glass battery 228 x 109 (UI3 2.7, reference glassbat): level None = empty dark glass,
    False = full green level, True = full red level (x 9..207 for cropping)."""
    w, h = 228, 109
    x, y = grid(w, h)
    d = sdbox(x, y, 2, 6, 214, 103, 14)
    c = vgrad(y, [(6, "4A4C50"), (30, "1A1B1D"), (54, "0C0C0D"), (103, "2A2B2E")])
    if level is not None:
        q = sdbox(x, y, 9, 13, 207, 96, 7)
        st = [(13, "FF8A80"), (50, "C1161C"), (51, "8E0A10"), (96, "E0453A")] if level else \
             [(13, "B9F08A"), (50, "5BB82A"), (51, "3E9A12"), (96, "8ADB4E")]
        c = np.where(cov(q)[..., None] > 0, vgrad(y, st), c)
    c = lerp(c, (1, 1, 1), .28 * cov(sdbox(x, y, 9, 10, 207, 46, 9)))
    e = sdbox(x, y, 214, 36, 226, 73, 4)
    a = np.maximum(cov(d), cov(e))
    c = np.where(cov(d)[..., None] > 0, c, hexrgb("6A6C70"))
    c = lerp(c, hexrgb("9A9CA0"), (1 - cov(d + 1.6)) * cov(d))
    return down(c, a)


def ui3_battery_mirror(p):
    """Vertical flip of a battery picture with alpha 0.28 at the top fading to 0 at the bottom."""
    m = p[::-1].copy()
    m[..., 3] *= np.linspace(.28, 0, p.shape[0]).astype(F)[:, None]
    return m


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
    o["index_tile"] = index_tile()
    o["toast"] = slab(48, 48, 12)
    o["cover_shadow"] = cover_shadow()
    for k in BTN:
        if k in ("playlist", "playlist_lit"):
            o["btn_" + k] = button(k, False, 40, 38, 7)
            o["btn_%s_down" % k] = button(k, True, 40, 38, 7)
        else:
            o["btn_" + k] = button(k)
            o["btn_%s_down" % k] = button(k, True)
    return o


# --- sliders, switch, battery ------------------------------------------------------------------------
def knob(D, pic, oy=None):
    """Turned metal knob: light wedges around the centre, dark rim, short shadow (r-icons knob())."""
    x, y = grid(pic, pic)
    cx, cy = pic / 2, (pic / 2 - 1) if oy is None else oy + D / 2
    dx, dy = x - cx, y - cy
    r = np.hypot(dx, dy)
    a = np.arctan2(dy, dx)
    l = 205 + 34 * np.cos(2 * (a - math.pi / 2)) ** 3 + 10 * np.cos(6 * a + .6) - 14 * (dy / (D / 2))
    l = l * (1 - .35 * np.clip((r - D / 2 + 1.3) / .6, 0, 1)) + 30 * np.exp(-((r - D / 2 + 2.3) / .6) ** 2) * (dy < 0)
    d = np.clip((D / 2 - r) * SS + .5, 0, 1)
    s = blur(np.clip((D / 2 - np.hypot(dx, dy - 2)) * SS + .5, 0, 1), 1.6 * SS) * .55
    al = d + s * (1 - d)
    col = np.repeat((np.clip(l, 0, 255) / 255.)[..., None], 3, 2).astype(F)
    return down_premul(col * d[..., None], al)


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
    kc = lerp(kc, hexrgb("7E8388"), 1 - cov(kd + 1))
    c = lerp(c, kc, cov(kd))
    c = lerp(c, hexrgb("274B8C" if on else "8B9096"), 1 - cov(di))
    lip = cov(sdbox(x, y - 1.2, 0, 0, w, h, 7)) * .28
    return down(*over(c, cov(d), np.ones_like(c), lip.astype(F)))


def switch_track(on):
    """UI3 7.3 #8 switch track without the knob, 62 x 36 (the same track, border and lip as switch())."""
    w, h = 62, 34
    x, y = grid(w, h + 2)
    d = sdbox(x, y, 0, 0, w, h, 7)
    di = sdbox(x, y, 1, 1, w - 1, h - 1, 6)
    if on:
        c = vgrad(y, [(0, "2558BE"), (17, "3676E0"), (17, "3F80E8"), (34, "68A2F6")])
    else:
        c = vgrad(y, [(0, "CDD0D4"), (17, "E6E8EA"), (17, "EFF0F1"), (34, "FAFAFB")])
    c = lerp(c, (0, 0, 0), .42 * np.exp(-np.maximum(y - 1, 0) / 2.6) + .22 * np.exp(-np.maximum(x - 1, 0) / 2.))
    c = lerp(c, hexrgb("274B8C" if on else "8B9096"), 1 - cov(di))
    lip = cov(sdbox(x, y - 1.2, 0, 0, w, h, 7)) * .28
    return down(*over(c, cov(d), np.ones_like(c), lip.astype(F)))


def switch_knob():
    """Switch knob 24 x 36: 20 x 32 white knob at offset (2, 1) (the switch() knob box y 1..33),
    1 px rim 7E8388, same gradient, with a soft shadow clipped to 2 px side margins."""
    x, y = grid(24, 36)
    kd = sdbox(x, y, 2, 1, 22, 33, 6)
    kc = vgrad(y, [(1, "FFFFFF"), (2, "D2D4D6"), (17, "E4E6E8"), (33, "FBFBFB")])
    kc = lerp(kc, hexrgb("7E8388"), 1 - cov(kd + 1))
    a = cov(kd)
    ks = blur(cov(sdbox(x, y, 2, 1, 22, 33, 6)), 1.8 * SS) * .5
    # keep x0/x23 clear: sprite edges map outside track in one state; rows 0/33+ are track border/lip
    ks = ks * ((x > 0.5) & (x < 23.5) & (y > 0.5) & (y < 33.5))
    return down(*over(kc, a, np.zeros_like(kc), ks.astype(F)))


def svg_alpha(svg, w, h):
    """Render an SVG at SS resolution into its coverage mask (w x h final pixels at SS)."""
    png = bytes(resvg_py.svg_to_bytes(svg_string=svg, width=w * SS, height=h * SS))
    m = np.asarray(Image.open(io.BytesIO(png)).convert("RGBA"), F)[..., 3] / 255
    return m.reshape(h * SS, w * SS)


def battery(level, style, charge=False):
    """28 x 16 picture. style: light bar (green glass), dark (white), low (red). Square corners."""
    x, y = grid(28, 16)
    dark = style != "light"
    line = hexrgb("FFFFFF" if dark else "5C6064")
    d = sdbox(x, y, 1, 2, 24, 14, 0)
    frame = cov(d) * (1 - cov(d + 1))
    nub = cov(sdbox(x, y, 24, 5.5, 26, 10.5, 0))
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
        f = cov(sdbox(x, y, 3, 4, 3 + n, 12, 0))
        c, a = over(vgrad(y, st), f, c, a)
    if not dark:
        lip = cov(sdbox(x, y - 1, 1, 2, 24, 14, 0)) * .6
        c, a = over(c, a, np.ones_like(c), lip.astype(F))
    if charge:
        # dark bolt INSIDE the level (r-icons section 6), own polygon
        bolt = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 28 16" fill="#fff">'
                '<path d="M14.2 3.6 L10.2 8.2 H12.7 L11.8 12.4 L16.0 7.6 H13.4Z"/></svg>')
        bm = svg_alpha(bolt, 28, 16)
        c, a = over(np.ones_like(c) * hexrgb("2A2C2F"), bm.astype(F), c, a)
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
    o["switch_track_on"], o["switch_track_off"] = switch_track(True), switch_track(False)
    o["switch_knob"] = switch_knob()
    for lv in (0, 10, 20, 40, 60, 80, 100):
        o["battery_light_%d" % lv] = battery(lv, "light")
        o["battery_dark_%d" % lv] = battery(lv, "dark")
        o["battery_light_charge_%d" % lv] = battery(lv, "light", True)
        o["battery_dark_charge_%d" % lv] = battery(lv, "dark", True)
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
              blue=[(-1, "8FB6F6"), (0, "7FAAF2"), (0, "4B7AE8"), (1, "2A62D8")],
              red=[(-1, "FFC0B4"), (0, "FF6E62"), (0, "EE3A34"), (1, "FF7464")],
              grey=[(-1, "6A7078"), (1, "868C94")], sel=[(-1, "FFFFFF"), (1, "FFFFFF")],
              check=[(-1, "2C62BC"), (1, "3C84E4")], stat=[(-1, "464B53"), (1, "4E535B")],
              press=[(-1, "C7D0DB"), (1, "B2BDCA")], mark=[(-1, "1E1E1E"), (1, "262626")],
              black=[(-1, "000000"), (1, "000000")])[style]
    c = vgrad(v, st)
    z = np.zeros_like(c)

    def fin(top, ta, bot, ba):
        tc, ac = over(top, ta, bot, ba)
        return down_premul(tc * ac[..., None], ac.astype(F))

    if style in ("white", "blue", "red"):
        k = size / 40
        low = np.clip(m - shift(m, -max(1, int(.8 * SS))), 0, 1)
        c = c * (1 - .18 * low)[..., None]
        s = blur(shift(m, int(1.3 * SS)), (.9 + .5 * k) * SS) * .62
        if style != "white":
            glow = blur(m, 2.6 * SS) * .55
            c2, a2 = over(np.ones_like(c) * hexrgb("2C94FF" if style == "blue" else "FF3020"), glow.astype(F), z, s.astype(F))
            return fin(c, m.astype(F), c2, a2)
        return fin(c, m.astype(F), z, s.astype(F))
    if style == "press":                                   # pressed into light paper
        top = np.clip(m - shift(m, int(1.2 * SS)), 0, 1)
        c = lerp(c, hexrgb("7C8998"), .75 * blur(top, .5 * SS))
        lip = shift(m, int(1.2 * SS))
        return fin(c, m.astype(F), np.ones_like(c), lip * .95)
    if style == "sel":
        return fin(c, m.astype(F), z, shift(m, -SS) * .45)
    if style == "mark":
        return fin(c, m.astype(F), z, shift(m, SS) * .40)
    if style == "grey":
        return fin(c, m.astype(F), np.ones_like(c), shift(m, SS) * .9)
    return fin(c, m.astype(F), np.ones_like(c), shift(m, SS) * (.75 if style == "stat" else 0))


def small_mask(m, style):
    """Render an r-icons small pixel-frame mask in white, blue (on), steel or flat list style.

    Coded 4x4 average.  Gradient follows the sign's own ink box (not the picture box).
    """
    h, w = m.shape[0] // SS, m.shape[1] // SS
    x, y = grid(w, h)
    rows = np.nonzero(m.max(1) > .5)[0]
    lo, hi = (rows[0] / SS, (rows[-1] + 1) / SS) if len(rows) else (0., h * 1.)
    span = max(hi - lo, 1e-6)
    q = np.clip((y - lo) / span, 0, 1)
    z = np.zeros_like(m)
    px = (y - lo) * span
    if style == "steel":
        # look-check row 12: 1 px FFFFFF on top, E6E6E6 -> B8B8B8, hard step at half to
        # 8F8F8F, then A9A9A9; hard step at 0.495/0.505
        t1 = min(1.0, 1.0 / span)
        mid = (int(round(span)) // 2) / span          # hard step on a whole pixel row at half height
        stops = [(0.0, "FFFFFF"), (t1, "FFFFFF"), (t1, "E6E6E6"), (mid, "B8B8B8"),
                 (mid, "8F8F8F"), (1.0, "A9A9A9")]
        c = vgrad(q, stops)
        return down_premul(c * m[..., None], m.astype(F))
    if style in ("white", "sel"):
        c = vgrad(q, [(0, "FFFFFF"), (1, "F4F6F8")])
        shadow = shift(m, SS) * .45
        a = m + shadow * (1 - m)
        return down_premul(c * m[..., None], a.astype(F))
    if style == "blue":
        c = vgrad(q, [(0, "7FAAF2"), (1, "2A62D8")])
        shadow = shift(m, SS) * .45
        a = m + shadow * (1 - m)
        return down_premul(c * m[..., None], a.astype(F))
    if style == "list":
        c = vgrad(q, [(0, "9399A2"), (1, "747A82")])
        return down_premul(c * m[..., None], m.astype(F))
    raise ValueError(style)


def r_sign(name, style, w, h, table=None, size=100.):
    """Sign in the r-icons pixel frame, centered in a w x h picture."""
    m = r_mask(name, size, w, h, w / 2, h / 2, table=table)
    return small_mask(m, style)


def sign_style(c, m, style):
    """Status / mark styles from a 16 x 16 or free mask in coded values."""
    rows = np.nonzero(m.max(1) > .5)[0]
    lo, hi = (rows[0] / SS, (rows[-1] + 1) / SS) if len(rows) else (0., m.shape[0] / SS)
    span = max(hi - lo, 1e-6)
    hh, ww = m.shape[0] // SS, m.shape[1] // SS
    x, y = grid(ww, hh)
    q = np.clip((y - lo) / span, 0, 1)
    z = np.zeros_like(m)
    if style == "stat_blue":                     # blue glass play/pause on the silver bar
        c = vgrad(q, [(0, "7699DB"), (.5, "447FE7"), (1, "315EB1")])
        lip = shift(m, SS) * .85                  # 1 px white below
        return down_premul(c * m[..., None], (m + lip * (1 - m)).astype(F))
    if style == "stat_white":
        c = vgrad(q, [(0, "FFFFFF"), (1, "F2F5F8")])
        return down_premul(c * m[..., None], m.astype(F))
    if style == "stat_grey":
        c = vgrad(q, [(0, "9AA0A8"), (1, "7E858E")])
        return down_premul(c * m[..., None], m.astype(F))
    if style == "stat_connected":
        c = vgrad(q, [(0, "8FD8FF"), (1, "3A9BF2")])
        return down_premul(c * m[..., None], m.astype(F))
    if style == "stat_darkbolt":
        c = np.ones_like(m)[..., None] * hexrgb("464B53")
        return down_premul(c * m[..., None], m.astype(F))
    return c


def status_sign(name, style):
    m = svg_alpha(glyphs.status_svg(name), 16, 16)
    return sign_style(None, m, style)


def symbols():
    o = {}
    # transport: steel, exact look-check row 1 sizes, pictures stay 56 x 56
    for n in ("play", "pause", "next", "previous"):
        o["sym_" + n] = r_sign(n, "steel", 56, 56, table=glyphs.SMALL)
    # controls on Now Playing: white / cyan blue on state; heart_on is blue (not red)
    for n in ("shuffle", "repeat", "repeat_one", "list", "heart"):
        o["sym_" + n] = r_sign(n, "white", 40, 40, table=glyphs.SMALL)
        o["sym_%s_on" % n] = r_sign(n, "blue", 40, 40, table=glyphs.SMALL)
    o["sym_lyrics"] = symbol("lyrics", 28, 40, "white")
    o["sym_lyrics_on"] = symbol("lyrics", 28, 40, "blue")
    for n in ("speaker_mute", "speaker_0", "speaker_1", "speaker_2", "speaker_3"):
        o["sym_" + n] = symbol(n, 24, 32, "white")
        o["big_" + n] = symbol(n, 76, 92, "white")
        o["paper_" + n] = symbol(n, 22, 28, "grey")
    o["chevron_grey"] = symbol("chevron", 15, 16, "grey", 20)
    o["chevron_sel"] = symbol("chevron", 15, 16, "sel", 20)
    o["check_blue"] = symbol("check", 17, 24, "check")
    o["check_sel"] = symbol("check", 17, 24, "sel")
    o["check_black"] = symbol("check", 17, 24, "black")
    # title-bar status: blue glass play/pause on silver, white on dark, two Bluetooth states
    for n in ("play", "pause"):
        o["stat_%s_light" % n] = status_sign(n, "stat_blue")
        o["stat_%s_dark" % n] = status_sign(n, "stat_white")
    o["stat_bluetooth_light"] = status_sign("bluetooth", "stat_grey")
    o["stat_bluetooth_connected_light"] = status_sign("bluetooth", "stat_connected")
    o["stat_bluetooth_dark"] = status_sign("bluetooth", "stat_white")
    o["stat_bluetooth_connected_dark"] = status_sign("bluetooth", "stat_white")
    o["stat_bolt_light"] = status_sign("bolt", "stat_darkbolt")
    o["stat_bolt_dark"] = status_sign("bolt", "stat_white")
    o["stat_wifi_light"] = status_sign("wifi", "stat_grey")
    o["stat_wifi_dark"] = status_sign("wifi", "stat_white")
    o["press_note"] = press_icon("music", 300, 204)
    o["press_card"] = press_icon("storage", 250, 176)
    return o


def press_icon(name, size, pic):
    """Embossed big sign for the empty pages (new sharp icon geometry at a similar size)."""
    m = r_mask(name, size, pic, pic, pic / 2, pic / 2)
    return inked_bbox(m, "press")


def inked_bbox(m, style):
    """Style a mask using its own ink box (white/blue/steel/list and press)."""
    if style in ("white", "blue", "sel", "list", "steel"):
        return small_mask(m, style)
    h, w = m.shape[0] // SS, m.shape[1] // SS
    x, y = grid(w, h)
    rows = np.nonzero(m.max(1) > .5)[0]
    lo, hi = (rows[0] / SS, (rows[-1] + 1) / SS) if len(rows) else (0., h * 1.)
    span = max(hi - lo, 1e-6)
    q = np.clip((y - lo) / span, 0, 1)
    if style == "press":
        c = vgrad(q, [(-0.1, "C7D0DB"), (1, "B2BDCA")])
        top = np.clip(m - shift(m, int(1.2 * SS)), 0, 1)
        c = lerp(c, hexrgb("7C8998"), .75 * blur(top, .5 * SS))
        lip = shift(m, int(1.2 * SS))
        c, a = over(c, m.astype(F), np.ones_like(c), lip * .95)
        return down_coded_premul(c, a)
    raise ValueError(style)


def down_coded_premul(c, a):
    return down_premul(c * a[..., None], a.astype(F))


def list_symbols():
    """Flat blue-grey list signs (top 9399A2 -> bottom 747A82) with the r-icons shapes."""
    o = {}
    for n in glyphs.ICONS:
        if n == "now_playing":
            # look-check/r-icons section 6: Now Playing row has no sign at the left.
            # Keep the old names as transparent 36 x 36 pictures until the UI removes the draw.
            o["list_" + n] = np.zeros((36, 36, 4), F)
            o["list_%s_sel" % n] = np.zeros((36, 36, 4), F)
            continue
        fn = glyphs.settings_small if n == "settings" else glyphs.ICONS[n]
        tbl = {n: fn}
        m = r_mask(n, 50., 36, 36, 18, 18, table=tbl)
        o["list_" + n] = small_mask(m, "list")
        o["list_%s_sel" % n] = small_mask(m, "sel")
    return o


# --- UI3 round 1 and round 2 art: lock page, silver lines, metal knobs, quick panel tiles ----------------
UI3_SIGNS = glyphs.TILE_SIGNS


def ui3_solid(w, h, fill, r, line=None):
    """Solid rounded box with vertical gradient and optional 1 px edge (UI3 scratch solid())."""
    x, y = grid(w, h)
    d = sdbox(x, y, 0, 0, w, h, r)
    c = vgrad(y, fill)
    if line:
        c = lerp(c, hexrgb(line), 1 - cov(sdbox(x, y, 1, 1, w - 1, h - 1, max(0, r - 1))))
    return down(c, cov(d))


def ui3_put_sign(p, name, size, rgb, cx=None, cy=None):
    """Compose a 0..100 glyph sign in colour onto picture p (UI3 scratch put_sign())."""
    h, w = p.shape[:2]
    cx = w / 2 if cx is None else cx
    cy = h / 2 if cy is None else cy
    a = down(np.ones((h * 4, w * 4, 3), F) * hexrgb(rgb), glyph(name, size, w, h, cx, cy, table=UI3_SIGNS))
    k = a[..., 3:]
    o = p.copy()
    al = p[..., 3:]
    o[..., :3] = p[..., :3] * (1 - k) + a[..., :3] * k
    o[..., 3:] = al * (1 - k) + k
    return o


def ui3_tile_base(on, size=64, pad=4):
    """Quick panel tile picture without its sign: glass gradient, hard step, top light, shadow."""
    w = size + 2 * pad
    x, y = grid(w, w)
    if on:
        st = [(0, "7FA2EC"), (size * .47, "3970E0"), (size * .47, "2562DD"), (size, "3F7BEA")]
    else:
        st = [(0, "6A6E75"), (size * .47, "3E4147"), (size * .47, "26282C"), (size, "34373C")]
    c = vgrad(y - pad, st)
    d = sdbox(x, y, pad, pad, pad + size, pad + size, 12)
    di = sdbox(x, y, pad + 1, pad + 1, pad + size - 1, pad + size - 1, 11)
    up = sdbox(x, y - 1, pad + 1, pad + 1, pad + size - 1, pad + size - 1, 11)
    c = lerp(c, (1, 1, 1), .38 * cov(di) * (1 - cov(up)) * (y < pad + size / 2))
    c = lerp(c, hexrgb("0E1013" if not on else "10285C"), 1 - cov(di))
    sh = blur(cov(sdbox(x, y - 2, pad, pad, pad + size, pad + size, 12)), 8) * .55
    return down(*over(c, cov(d), np.zeros_like(c), sh.astype(F)))


def ui3_tile(name, on, size=64, pad=4, gl=36):
    """Precomposed quick panel tile (generator manifest only; 72 x 72, or 64 x 64 lock)."""
    return ui3_put_sign(ui3_tile_base(on, size, pad), name, gl, "FFFFFF")


def ui3_sign_sprite(name, size, canvas=None, rgb="FFFFFF"):
    """Straight-alpha white sign on a transparent square canvas, centred (glyph size in px)."""
    canvas = size if canvas is None else canvas
    m = glyph(name, size, canvas, canvas, canvas / 2, canvas / 2, table=UI3_SIGNS)
    a = down(np.ones((canvas * SS, canvas * SS, 3), F) * hexrgb(rgb), m)
    o = np.zeros((canvas, canvas, 4), F)
    o[..., :3] = hexrgb(rgb)
    o[..., 3] = a[..., 3]
    return o


def ui3_metal(D):
    """Turned metal knob (UI3 scratch metal()): radial wedges and a dark rim 3A3A3A."""
    x, y = grid(D, D)
    c = D / 2
    r = np.hypot(x - c, y - c)
    t = np.arctan2(y - c, x - c)
    v = .80 + .17 * np.cos(2 * t * 2 - .8) * np.clip(r / (c * .5), 0, 1)
    q = np.stack([v] * 3, -1).astype(F)
    q = lerp(q, hexrgb("3A3A3A"), 1 - cov(r - (c - 1.6)))
    return down(q, cov(r - (c - .6)))


def ui3_art():
    o = {}
    o["lock_well"] = ui3_solid(312, 56, [(0, "0E0E0E"), (20, "1E1E1E"), (56, "343434")], 12, "0A0A0A")
    o["lock_knob"] = ui3_put_sign(
        ui3_solid(64, 48, [(0, "FFFFFF"), (23, "E9E9E9"), (23, "C9C9C9"), (48, "A5A5A5")], 9, "6E6E6E"),
        "arrow", 30, "5A5F66")
    o["lock_sign"] = ui3_put_sign(np.zeros((16, 16, 4), F), "lock", 16, "FFFFFF")
    o["silver_track"] = ui3_solid(330, 14, [(0, "0A0A0A"), (14, "2C2C2C")], 7, "000000")
    o["silver_fill"] = ui3_solid(330, 14, [(0, "787878"), (1.5, "FFFFFF"), (7, "CCCCCC"), (14, "ADADAD")], 7, "5A5A5A")
    o["metal_knob"] = ui3_metal(26)
    o["metal_knob_big"] = ui3_metal(30)
    # UI3 quick panel: rounded tile backs and separate signs (packed), plus the older
    # precomposed q_* pictures kept in the manifest for proofs/reference.
    o["tile_off"] = ui3_tile_base(0)
    o["tile_on"] = ui3_tile_base(1)
    for nm, g in dict(bluetooth="bluetooth", wifi="wifi", headphones="hp", gain="gain",
                      equalizer="equalizer", sleep="sleep", usb="usb", home="home").items():
        o["qsign_" + nm] = ui3_sign_sprite(g, 36)
    o["qsign_lock"] = ui3_sign_sprite("lock", 30)
    for n, g in dict(bt="bluetooth", wifi="wifi", out="hp", gain="gain",
                     eq="equalizer", sleep="sleep", usb="usb", home="home").items():
        for k in (0, 1):
            o["q_%s_%d" % (n, k)] = ui3_tile(g, k)
    o["q_lock_0"] = ui3_tile("lock", 0, 56, 4, 30)
    o["toast_error"] = ui3_warning()
    o["vtrack_fill_off"] = ui3_vtrack_fill_off()
    o["batt_glass"] = ui3_battery(None)
    bg, br = ui3_battery(False), ui3_battery(True)
    o["batt_charge"], o["batt_empty"] = bg, br
    o["batt_mirror_charge"], o["batt_mirror_empty"] = ui3_battery_mirror(bg), ui3_battery_mirror(br)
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
    if want("ui3"):
        add(ui3_art(), kind="part")
        meta["vtrack_fill_off"].update(slice_l=12, slice_r=0, slice_t=10, slice_b=10)
    return o, meta


def save(o, meta, out):
    for d in ("png", "png565"):
        os.makedirs(os.path.join(out, d), exist_ok=True)
    for k, v in o.items():
        a = np.round(np.clip(v[..., 3], 0, 1) * 255).astype(np.uint8)
        # Soft shadows: the player keeps only 32 alpha steps, which shows as rings on a flat page.
        # Dither the step here, so drawing costs nothing extra. Alpha below 8 (the sub-step tails,
        # which the 8-bit display already rounds to level 0/1) stays unchanged: dithering it to 0
        # would punch clear holes in every shadow row and push the packed module over the 2 MiB budget.
        h, w = a.shape
        t = (BAYER[np.arange(h)[:, None] % 4, np.arange(w)[None] % 4] + .5) / 16
        soft = (a >= 8) & (a < 255) & (v[..., :3].max(-1) < .1)
        step = np.floor(np.clip(v[..., 3], 0, 1) * 32 + t)
        a = np.where(soft, np.minimum(step * 8, 255), a).astype(np.uint8)
        clear = (a == 0)[..., None]
        c8 = np.where(clear, 0, np.round(np.clip(v[..., :3], 0, 1) * 255)).astype(np.uint8)
        c5 = np.where(clear, 0, e565(q565(v[..., :3], origin=DITHER_ORIGINS.get(k))))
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
    ap.add_argument("--font", default=None)
    a = ap.parse_args()
    if not a.font:
        for fn in ("ui-heros-Bold.otf",):
            p = os.path.join(HERE, "..", "fonts", fn)
            if os.path.exists(p):
                a.font = p
                break
    pics, meta = build(set(filter(None, a.only.split(","))))
    save(pics, meta, a.out)
    if not a.no_sheet:
        import sheet
        sheet.make(pics, meta, a.out, a.font)
    print("%d pictures, %d pixels" % (len(pics), sum(p.shape[0] * p.shape[1] for p in pics.values())))
