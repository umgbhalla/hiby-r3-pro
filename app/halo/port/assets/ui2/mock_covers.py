"""Invented record covers for mock.py. Every picture is a formula written here; nothing is loaded."""
import numpy as np
from PIL import Image, ImageDraw, ImageFont

import make_art as M

N = 900                                                     # master size, scaled down to what is asked for
F = M.F
S = M.smooth


def _xy():
    y, x = np.mgrid[0:N, 0:N].astype(F)
    return (x + .5) / N, (y + .5) / N                       # 0..1


def _mix(c, hexc, a):
    return M.lerp(c, M.hexrgb(hexc), np.clip(a, 0, 1))


def _noise(rng, cells, w=N, h=N):
    """Smooth noise 0..1, 'cells' = (across, down)."""
    g = (rng.uniform(0, 1, (cells[1] + 1, cells[0] + 1)) * 255).astype(np.uint8)
    return np.asarray(Image.fromarray(g).resize((w, h), Image.BICUBIC), F) / 255


def _poly(pts, soft=0.):
    im = Image.new("L", (N, N))
    ImageDraw.Draw(im).polygon([(p[0] * N, p[1] * N) for p in pts], fill=255)
    m = np.asarray(im, F) / 255
    return M.blur(m, soft * N) if soft else m


def _word(t, font, size, x, y, anchor="ls", gap=0.):
    im = Image.new("L", (N, N))
    d, f, px = ImageDraw.Draw(im), ImageFont.truetype(font, int(size * N)), x * N
    for ch in t:
        d.text((px, y * N), ch, font=f, fill=255, anchor=anchor)
        px += f.getlength(ch) + gap * N
    return np.asarray(im, F) / 255


def harbour(fb, fr):
    """Harbour at night: lamps on the far shore and their long reflections."""
    x, y = _xy()
    rng = np.random.default_rng(5)
    hz = .56
    c = M.ramp([(0, "0A1030"), (.28, "1C2660"), (.44, "5A3C86"), (.53, "C8607A"), (.57, "FFB070")], np.minimum(y, .57))
    c = _mix(c, "FFD9A0", .55 * np.exp(-(((x - .66) / .22) ** 2 + ((y - hz) / .07) ** 2)))
    cl = _noise(rng, (5, 26))
    c = _mix(c, "FFB9A0", .38 * S(.52, .86, cl) * S(.12, .42, y) * S(hz, .40, y))
    st = rng.uniform(0, 1, (N, N)) > .99985
    c = _mix(c, "FFFFFF", np.clip(M.blur(st.astype(F), 1.3) * 9, 0, 1) * S(.36, .05, y))
    ridge = .50 - .045 * _noise(rng, (7, 1))[0] - .020 * _noise(rng, (19, 1))[1]
    near = np.full(N, .528, F) - .012 * _noise(rng, (9, 1))[0]
    for px in np.arange(.0, 1., .034):                      # warehouses and houses
        w_, h_ = rng.uniform(.018, .034), rng.uniform(.012, .046) * (1 if px < .55 or px > .8 else .5)
        near[int(px * N):int((px + w_) * N)] = np.minimum(near[int(px * N):int((px + w_) * N)], .548 - h_)
    c = _mix(c, "3A2A5E", S(-.002, .002, y - ridge[None]) * .85)
    c = _mix(c, "120F2A", S(-.0012, .0012, y - near[None]))
    def bar(a, b, r):
        p, q = np.array(a), np.array(b)
        t = np.clip(((x - p[0]) * (q - p)[0] + (y - p[1]) * (q - p)[1]) / ((q - p) ** 2).sum(), 0, 1)
        return S(r + .0010, r - .0006, np.hypot(x - p[0] - t * (q - p)[0], y - p[1] - t * (q - p)[1]))
    for cx, k in ((.16, 1.), (.37, .78)):                   # two container cranes: legs, boom, mast, stays
        P = lambda a, b: (cx + a * k, .55 - b * k)
        for a, b, r in ((P(-.045, 0), P(-.038, .16), .0042), (P(.035, 0), P(.028, .16), .0042), (P(-.043, .07), P(.033, .07), .0028), (P(-.075, .165), P(.155, .165), .0046),
                        (P(.0, .165), P(.0, .235), .0036), (P(.0, .235), P(.125, .168), .0014), (P(.0, .235), P(-.07, .168), .0014), (P(-.042, .09), P(.030, .15), .0016), (P(.10, .163), P(.10, .125), .0010)):
            c = _mix(c, "120F2A", bar(a, b, r * k ** .5))
    w = y > hz
    sea = M.ramp([(hz, "C87468"), (.62, "5A3A72"), (.76, "1C2250"), (1., "070B20")], np.maximum(y, hz))
    rip = np.sin(np.maximum(y - hz, 0) ** .62 * 210 + 5 * _noise(rng, (6, 30)) + 3 * np.sin(x * 9))
    sea = sea * (1 + .16 * rip * S(hz, .66, y))[..., None]
    lamps = [(rng.uniform(.02, .98), rng.uniform(.006, .013), ("FFD58A", "FFB05A", "FFF1D0", "8FD8FF", "FF7A66")[int(rng.integers(5))]) for _ in range(20)]
    for px, r, hexc in lamps:
        sway = .010 * np.sin((y - hz) * 95 + px * 40) * S(hz, .8, y)
        sea = _mix(sea, hexc, .95 * np.exp(-((x - px - sway) / (.006 + .020 * (y - hz))) ** 2) * np.exp(-(y - hz) / (.07 + r * 11)) * (.62 + .38 * rip))
    c = np.where(w[..., None], sea, c)
    for px, r, hexc in lamps:
        d = np.hypot(x - px, y - hz + .014)
        c = _mix(c, hexc, .62 * np.exp(-(d / (r * 2.2)) ** 2))
        c = _mix(c, "FFFFFF", np.exp(-(d / (r * .42)) ** 2))
    return c


def low_tide(fb, fr):
    """A beach from above: layers of thin water sliding over sand."""
    x, y = _xy()
    rng = np.random.default_rng(11)
    c = M.ramp([(0, "F0D9B0"), (1, "D9B582")], y)
    c = c * (1 + .05 * (_noise(rng, (90, 90)) - .5))[..., None]
    hexs = ("A9DCD0", "5CBFBE", "2498A8", "0E6F8C", "0A4C6E", "08355A")
    for i, h in enumerate(hexs):
        n = _noise(rng, (4, 3)) * .16 + _noise(rng, (11, 5)) * .045
        e = (y + .42 * x) - (.42 + i * .17) - n
        c = c * (1 - .22 * np.exp(-np.maximum(-e, 0) / .018) * (e < 0))[..., None]
        lay = M.hexrgb(h) * (1.10 - .35 * np.clip(e, 0, .5))[..., None]
        foam = np.exp(-np.maximum(e, 0) / .009) + .45 * np.exp(-((e - .035) / .006) ** 2) * (_noise(rng, (26, 26)) > .46)
        lay = _mix(lay, "FFFFFF", .88 * np.clip(foam, 0, 1))
        c = M.lerp(c, lay, S(-.0015, .0015, e) * (.80 if i == 0 else .97))
    return c


def paper_birds(fb, fr):
    """Folded paper birds over a warm sheet."""
    x, y = _xy()
    c = M.ramp([(0, "F7EBD8"), (1, "E7CDAE")], y)
    c = _mix(c, "FFFFFF", .5 * np.exp(-((x - .2) ** 2 + (y - .05) ** 2) / .18))
    birds = ((.30, .30, .40, ("E4573D", "B83A28", "F58A6A")), (.68, .50, .46, ("2E7C8C", "1D5866", "58AEBA")),
             (.28, .70, .30, ("F0AE3C", "C98418", "FFD27A")), (.74, .17, .20, ("3B4A78", "28345A", "6C7DB4")), (.76, .84, .22, ("E58F9A", "BE6673", "FAB9C0")))
    shapes = (((-.50, -.16), (.06, -.04), (-.02, .22)), ((-.02, .22), (.06, -.04), (.16, -.50)), ((-.02, .22), (.16, -.04), (.52, -.10)), ((.40, -.10), (.56, -.20), (.52, -.07)))
    for bx, by, k, (a, b, l) in birds:
        place = lambda s, o=0.: [(bx + p[0] * k + o * .4, by + p[1] * k + o) for p in s]
        sh = np.maximum.reduce([_poly(place(s, .035), .014) for s in shapes])
        c = c * (1 - .34 * sh)[..., None]
        for s, h in zip(shapes, (l, a, b, a)):
            m = _poly(place(s), .0008)
            xs, ys = [p[0] for p in place(s)], [p[1] for p in place(s)]
            g = np.clip((x - min(xs)) / (max(xs) - min(xs)), 0, 1) * .5 + np.clip((y - min(ys)) / (max(ys) - min(ys)), 0, 1) * .5
            c = M.lerp(c, M.hexrgb(h) * (1.10 - .22 * g)[..., None], m)
    return c


def glass_gardens(fb, fr):
    """Big see-through petals, light adding up where they cross."""
    x, y = _xy()
    lin = M.to_lin(M.ramp([(0, "08231E"), (1, "04100F")], y))
    for cx, cy, r, h in ((.36, .36, .30, "1FA071"), (.66, .42, .27, "D8C23A"), (.46, .66, .29, "1D77B8"), (.72, .74, .19, "C04A8C"), (.20, .72, .15, "E07A3A"), (.80, .17, .12, "7FD8C8")):
        d = np.hypot(x - cx, y - cy) - r
        lit = (.38 + .55 * np.exp(d / .09)) * S(.0015, -.0015, d) * (1 - .35 * (y - cy) / r)
        lin = lin + M.to_lin(M.hexrgb(h)) * np.maximum(lit, 0)[..., None]
        lin = lin + (.45 * np.exp(-((d + .006) / .0035) ** 2) * S(.1, -.9, (y - cy) / r))[..., None]
    return M.to_srgb(np.clip(lin / (1 + .28 * lin), 0, 1))


def slow_train(fb, fr):
    """Rails running into a low red sun."""
    x, y = _xy()
    hz = .46
    c = M.ramp([(0, "3B2A55"), (.25, "8C3F63"), (.40, "E8764F"), (hz, "FFC277")], np.minimum(y, hz))
    d = np.hypot(x - .5, y - .40)
    c = _mix(c, "FFE2A6", .5 * np.exp(-(d / .20) ** 2))
    c = _mix(c, "FFF4D8", S(.1012, .0995, d))
    g = np.maximum(y - hz, 1e-4)
    land = M.ramp([(hz, "9A4B45"), (.60, "4A2A38"), (1, "150E1A")], np.maximum(y, hz))
    z = .055 / g
    ties = S(.25, .32, np.abs((z * 7.) % 1 - .5) * 1.0) * S(.012, .06, g)
    px = (x - .5) / g
    land = _mix(land, "1C1118", .80 * (1 - ties) * S(.66, .64, np.abs(px)) * S(.01, .05, g))
    for s in (-.48, .48):
        land = _mix(land, "0C080C", S(.062, .050, np.abs(px - s)))
        land = _mix(land, "FFC98C", (.25 + .75 * np.exp(-g / .25)) * S(.030, .018, np.abs(px - s + .012 * np.sign(s))))
    c = np.where((y > hz)[..., None], land, c)
    rng = np.random.default_rng(3)
    tree = hz - .012 - .06 * _noise(rng, (40, 1))[0] * (np.abs(np.linspace(-1, 1, N)) ** 1.2)
    c = _mix(c, "2A1626", S(-.001, .001, y - tree[None]) * (y < hz + .004))
    for px0 in (.13, .79):                                  # poles and a wire
        c = _mix(c, "1E1220", S(.0045, .003, np.abs(x - px0)) * (y > .17) * (y < .52) + S(.004, .0028, np.abs(y - .20)) * (np.abs(x - px0) < .04))
    return c


def tin_roof(fb, fr):
    """Red corrugated metal with one diagonal shadow."""
    x, y = _xy()
    rng = np.random.default_rng(8)
    p = x * 13
    sh = .5 + .5 * np.sin(p * 6.2832)
    c = M.ramp([(0, "6E130F"), (.5, "C42E22"), (.9, "F06A4A"), (1, "FFC2A2")], sh ** 1.2)
    c = c * (1 + .18 * (_noise(rng, (26, 5)) - .5) + .07 * (_noise(rng, (120, 30)) - .5))[..., None]
    rust = S(.66, .9, _noise(rng, (26, 7))) * S(.3, 1., y)
    c = _mix(c, "5A2E1A", .62 * rust)
    c = c * (1 - .58 * S(.004, -.004, y - .30 - .55 * x - .012 * np.sin(p * 6.2832)))[..., None]
    for yy in (.12, .64):
        r = np.hypot(((p + .25) % 1 - .5) / 13, y - yy)
        c = c * (1 - .5 * np.exp(-((r - .008) / .005) ** 2))[..., None]
        c = _mix(c, "F2E4DC", S(.009, .007, r) * .8)
    return c


def undertow(fb, fr):
    """Black and white rings pulled to one side."""
    x, y = _xy()
    u, v = x - .5, y - .5
    r = np.hypot(u, v)
    r2 = np.hypot(u + .22 * np.exp(-r * r * 7) * np.cos(6 * r), v + .16 * np.sin(9 * r) * np.exp(-r * r * 9))
    k = np.sin(r2 * 118)
    w = S(-.25, .25, k)
    c = M.lerp(np.ones(x.shape + (3,), F) * M.hexrgb("111215"), M.hexrgb("F1EEE6"), w)
    c = c * (1 - .30 * S(.3, .8, r))[..., None]
    return _mix(c, "E8392E", S(.073, .071, np.hypot(x - .69, y - .36)))


def north_window(fb, fr):
    """Late light through a window on a plaster wall."""
    x, y = _xy()
    rng = np.random.default_rng(14)
    c = M.ramp([(0, "5C7480"), (1, "34444F")], .6 * y + .4 * (1 - x))
    lit = np.zeros((N, N), F)
    for i in range(2):
        for j in range(3):
            x0, y0 = .24 + i * .25, .14 + j * .235
            k = lambda px, py: (px + .10 * (py - .5), py - .22 * (px - .5))
            lit = np.maximum(lit, _poly([k(x0, y0), k(x0 + .225, y0), k(x0 + .225, y0 + .21), k(x0, y0 + .21)], .0045 + .002 * j))
    leaf = np.zeros((N, N), F)
    for a in np.linspace(-.9, 1.3, 9):
        t = np.linspace(0, 1, 30)
        cx, cy = .80 - .40 * t * np.cos(a) * .8, .86 - .52 * t * (.55 + .45 * np.sin(a + .6)) + .14 * t * t
        wd = .020 * np.sin(np.pi * np.clip(t * 1.02, 0, 1)) + .002
        leaf = np.maximum(leaf, _poly([(a_, b_ - w_) for a_, b_, w_ in zip(cx, cy, wd)] + [(a_, b_ + w_) for a_, b_, w_ in zip(cx[::-1], cy[::-1], wd[::-1])], .005))
    lit = lit * (1 - .85 * leaf)
    c = M.lerp(c, M.ramp([(0, "FFE9BE"), (1, "FFB777")], y), .92 * lit)
    return c * (1 + .06 * (_noise(rng, (140, 140)) - .5))[..., None]


def static_bloom(fb, fr):
    """A flower made of turning petals."""
    x, y = _xy()
    u, v = x - .5, y - .52
    c = M.ramp([(0, "2A0F4A"), (.75, "12071F")], np.hypot(u, v))
    for i in range(7, 0, -1):
        R = .075 + .058 * i
        a = np.arctan2(v, u) + i * .31
        r = np.hypot(u, v)
        edge = R * (.80 + .20 * np.abs(np.cos(a * 4)) ** .6)
        e = r - edge
        c = c * (1 - .42 * np.exp(-np.maximum(e, 0) / .016) * (e > 0))[..., None]
        k = np.clip(r / edge, 0, 1)
        pal = (("7A1E8C", "F0569E"), ("A8227E", "FF7A8A"), ("D23A70", "FFA070"), ("E85A58", "FFC070"), ("F08040", "FFDC8A"), ("F4A838", "FFF0B0"), ("7A3A10", "E8A030"))[7 - i]
        pet = M.lerp(np.ones(x.shape + (3,), F) * M.hexrgb(pal[0]), M.hexrgb(pal[1]), k ** 2)
        pet = pet * (.86 + .14 * np.abs(np.cos(a * 4)))[..., None]
        c = M.lerp(c, pet, S(.0015, -.0015, e))
    return c


def amber_hour(fb, fr):
    """A poster: one sun, three hills, big letters."""
    x, y = _xy()
    c = M.ramp([(0, "F9C45A"), (.7, "F08A3A")], y)
    d = np.hypot(x - .62, y - .43)
    c = _mix(c, "FFF3C8", .55 * np.exp(-(d / .34) ** 2))
    c = M.lerp(c, M.ramp([(.2, "FFF6DA"), (.66, "F7542E")], y), S(.2315, .2295, d))
    for b, k, p, h in ((.60, .060, .4, "C2482E"), (.70, .075, 2.2, "7E2A34"), (.82, .050, 4.0, "3B1830")):
        e = y - (b + k * np.sin(x * 5.2 + p) + .018 * np.sin(x * 13 + p))
        c = c * (1 - .12 * np.exp(-np.maximum(-e, 0) / .02) * (e < 0))[..., None]
        c = M.lerp(c, M.hexrgb(h) * (1.15 - .7 * np.clip(e, 0, .4))[..., None], S(-.0012, .0012, e))
    c = _mix(c, "3B1830", _word("AMBER", fb, .13, .065, .165, gap=.004))
    return _mix(c, "FFE9B8", _word("HOUR", fb, .13, .065, .945, gap=.004))


ALL = dict(harbour=harbour, low_tide=low_tide, paper_birds=paper_birds, glass_gardens=glass_gardens, slow_train=slow_train,
           tin_roof=tin_roof, undertow=undertow, north_window=north_window, static_bloom=static_bloom, amber_hour=amber_hour)
_masters = {}


def cover(name, size, bold, regular):
    """RGBA float picture of size x size."""
    if name not in _masters:
        c = np.clip(ALL[name](bold, regular), 0, 1)
        _masters[name] = Image.fromarray(np.round(c * 255).astype(np.uint8))
    im = _masters[name].resize((size, size), Image.LANCZOS)
    a = np.asarray(im, F) / 255
    return np.dstack([a, np.ones((size, size), F)])
