"""Smaller pictures for make_art.py: list signs, sliders, keys, sheet, letter strip. All original, no letters.

pictures() gives {name: (float RGBA picture, extra fields for the manifest)}.
"""
import numpy as np

import make_art as M

F = M.F


def three(l, r, h):
    """Cut numbers of a picture that is only stretched sideways."""
    return dict(slice_l=l, slice_r=r, slice_t=h, slice_b=0)


def white(x):
    return np.ones(x.shape + (3,), F)


def cover_shadow_light():
    """Shadow frame for covers on light pages: short, no far edge that 32 alpha steps would show."""
    x, y = M.grid(64, 64)
    sh = 1 - (1 - .50 * M.blur(M.cov(M.sdbox(x, y - 2.5, 8, 8, 56, 56, 2)), 2.0 * M.SS)) * \
        (1 - .35 * M.blur(M.cov(M.sdbox(x, y - .8, 8, 8, 56, 56, 1)), .8 * M.SS))
    return M.down(np.zeros(x.shape + (3,), F), (sh * (1 - M.cov(M.sdbox(x, y, 8, 8, 56, 56, .01)))).astype(F))


def row_arrow(top, bot, lip):
    """As heavy as the bold titles next to it."""
    x, y = M.grid(16, 20)
    a = M.cov(np.where(np.abs(y - 10) < 6.6, np.abs(np.abs(y - 10) + x - 11.2) / 1.414 - 1.55, 9))
    return M.down(*M.over(M.vgrad(y, [(3, top), (17, bot)]), a, np.zeros(x.shape + (3,), F), (M.shift(a, M.SS) * lip).astype(F)))


def go_blue():
    """Blue glass disc with an arrow: opens the page of one device."""
    x, y = M.grid(36, 36)
    d = np.hypot(x - 18, y - 17) - 15
    c = M.vgrad(y, [(2, "8FC0FF"), (17, "3C80EA"), (17, "1C5ED6"), (32, "4E9AF8")])
    c = M.lerp(c, (1, 1, 1), M.cov(np.abs(d + 1) - 1))
    c = M.lerp(c, M.hexrgb("8A9098"), M.cov(np.abs(d + .4) - .4) * .8)
    c = M.lerp(c, (1, 1, 1), M.cov(np.where(np.abs(y - 17) < 6.2, np.abs(np.abs(y - 17) + x - 21.6) / 1.414 - 1.5, 9)))
    sh = M.blur(M.cov(np.hypot(x - 18, y - 18.5) - 15), 1.4 * M.SS) * .45
    return M.down(*M.over(c, M.cov(d), np.zeros_like(c), sh.astype(F)))


def round_sign(kind):
    """Red minus (remove) or blue plus (add), 32 x 32."""
    x, y = M.grid(32, 32)
    d = np.hypot(x - 16, y - 15) - 12
    c = M.vgrad(y, [(3, "F4A098"), (15, "DC4238"), (15, "C02018"), (27, "E85A48")] if kind == "minus" else
                [(3, "8FC0FF"), (15, "3C80EA"), (15, "1C5ED6"), (27, "4E9AF8")])
    c = M.lerp(c, (1, 1, 1), M.cov(np.abs(d + 1) - .9))
    bar = M.cov(M.sdbox(x, y, 9.5, 13.4, 22.5, 16.6, .5))
    if kind == "plus":
        bar = np.maximum(bar, M.cov(M.sdbox(x, y, 14.4, 8.5, 17.6, 21.5, .5)))
    c = M.lerp(c, (1, 1, 1), bar)
    sh = M.blur(M.cov(np.hypot(x - 16, y - 16.5) - 12), 1.3 * M.SS) * .5
    return M.down(*M.over(c, M.cov(d), np.zeros_like(c), sh.astype(F)))


def busy(k):
    """Waiting wheel, picture k of 12. The lit bar moves on by one each time."""
    x, y = M.grid(24, 24)
    a = np.zeros(x.shape, F)
    for i in range(12):
        t = i * np.pi / 6
        u, v = (x - 12) * np.sin(t) - (y - 12) * np.cos(t), (x - 12) * np.cos(t) + (y - 12) * np.sin(t)
        q = np.hypot(np.maximum(np.abs(u - 7.5) - 2.5, 0), v) - 1.1
        a = np.maximum(a, M.cov(q) * (.25 + .75 * ((i - k - 1) % 12) / 11))
    return M.down(white(x) * M.hexrgb("4C586A"), a)


def index_strip():
    """27 soft dots, 16 px apart, so each row of 64 px holds the same four."""
    x, y = M.grid(24, 448)
    r = np.hypot(x - 12, np.mod(y, 16) - 8) - 2.3
    return M.down(white(x) * M.hexrgb("8D939B"), (M.cov(r) * (y < 27 * 16)).astype(F))


def vtrack(stops, line, lip):
    """Upright slider groove or its light."""
    x, y = M.grid(12, 24)
    c = M.vgrad(x, stops)
    c = M.lerp(c, (0, 0, 0), .5 * np.exp(-np.maximum(y - 1, 0) / 1.6) * (lip > 0))
    c = M.lerp(c, M.hexrgb(line), 1 - M.cov(M.sdbox(x, y, 2, 2, 10, 22, 4)))
    l2 = M.cov(M.sdbox(x, y - 1, 1, 1, 11, 23, 5)) * lip
    return M.down(*M.over(c, M.cov(M.sdbox(x, y, 1, 1, 11, 23, 5)), np.ones_like(c), l2.astype(F)))


def well():
    """Engraved dark panel behind the ten sliders."""
    def fill(x, y, d):
        c = M.vgrad(y, [(0, "141517"), (48, "1E2022")])
        return M.lerp(c, (0, 0, 0), .6 * np.exp(-np.maximum(-d, 0) / 3.) * (y < 30)), np.ones(x.shape, F)
    p = M.panel(48, 48, 2, 10, fill, "060708", 0, 0, 0)
    x, y = M.grid(52, 52)
    lip = M.cov(M.sdbox(x, y - 1, 2, 2, 50, 50, 10)) * (1 - M.cov(M.sdbox(x, y, 2, 2, 50, 50, 10))) * .20
    lp = M.down(white(x), lip.astype(F))
    return np.dstack(M.over(p[..., :3], p[..., 3], lp[..., :3], lp[..., 3])).astype(F)


def key(kind, pressed):
    """Keyboard key, 34 x 46 with its shadow: paper for letters, slate for the rest. One soft light, no hard step."""
    w, h, pad = 32, 42, 2
    st = dict(paper=[(0, "FFFFFF"), (h, "DDE1E6")], slate=[(0, "7D8A9C"), (h, "4A586E")])[kind]
    if pressed:
        st = [(0, "1AA0EC"), (h, "0A5CCB")]
    return M.panel(w, h, pad, 6, M.grad(st), "5E6A7A" if kind == "paper" else "3A4658", .42, 1, .8, top_light=.9 if kind == "paper" else .5)


def bar_track(stops, line, lip):
    return M.track(24, 14, 1, stops, line, lip)


def pictures():
    o = {}

    def put(k, p, **m):
        o[k] = (p, m)
    put("list_shuffle", M.r_sign("shuffle", "list", 36, 36, table=M.glyphs.SMALL, size=85.))
    put("mark_playing", M.symbol("speaker_2", 20, 24, "mark"))
    put("mark_playing_dark", M.symbol("speaker_2", 20, 24, "blue"))
    put("mark_playing_sel", M.symbol("speaker_2", 20, 24, "sel"))
    put("toast_check", M.symbol("check", 22, 32, "white"))
    put("bar_back_light", M.symbol("back", 15, 16, "stat"))
    put("bar_back_dark", M.symbol("back", 15, 16, "sel"))
    for n in ("lock", "wifi_1", "wifi_2", "wifi_3"):
        put("sign_" + n, M.symbol(n, 18, 24, "grey"))
    for n in ("sun_small", "sun_big"):
        put("sign_" + n, M.symbol(n, 24, 32, "grey"))
    put("sign_grip", M.symbol("grip", 24, 32, "grey"))
    put("sign_find", M.symbol("magnifier", 20, 24, "grey"))
    put("key_erase", M.symbol("erase", 24, 28, "sel"))
    put("key_shift", M.symbol("shift_key", 20, 28, "sel"))
    put("sign_minus", round_sign("minus"))
    put("sign_plus", round_sign("plus"))
    put("strip_tool", M.strip(52, [(0, "D2DAE6"), (1, "D2DAE6"), (1, "B0BED2"), (25, "8D9FBA"), (25, "8294B1"), (51, "6A80A2"), (51, "2C3644"), (52, "2C3644")]), repeat="x")
    put("sheet_row", M.strip(56, [(0, "FFFFFF"), (1, "FFFFFF"), (1, "F4F5F6"), (55, "D9DCE0"), (55, "9CA1A8"), (56, "9CA1A8")]), repeat="x")
    for k in ("slate", "blue", "red"):
        put("tool_" + k, M.button(k, False, 40, 38, 6), **three(18, 18, 40))
        put("tool_%s_down" % k, M.button(k, True, 40, 38, 6), **three(18, 18, 40))
    for suf, p in (("", False), ("_down", True)):
        put("btn_small" + suf, M.button("light", p, 40, 40, 7), **three(18, 18, 42))
        for k in ("paper", "slate"):
            put("key_%s%s" % (k, suf), key(k, p), **three(16, 16, 46))
    put("cover_shadow_light", cover_shadow_light(), slice_l=20, slice_r=20, slice_t=22, slice_b=22)
    put("row_arrow", row_arrow("6A6F75", "7C8187", 0.))
    put("row_arrow_sel", row_arrow("FFFFFF", "FFFFFF", .4))
    put("go_blue", go_blue())
    for k in range(12):
        put("busy_%d" % k, busy(k))
    put("index_strip", index_strip())
    put("vtrack_dark", vtrack([(1, "050607"), (5, "121416"), (11, "34373B")], "000000", .16), slice_l=12, slice_r=0, slice_t=10, slice_b=10)
    put("vtrack_fill", vtrack([(1, "2260C4"), (4, "7CC0FF"), (6, "3A8CF0"), (11, "1B4FB4")], "10316C", 0), slice_l=12, slice_r=0, slice_t=10, slice_b=10)
    put("well", well(), slice_l=18, slice_r=18, slice_t=24, slice_b=24)
    # thick bar for a scan or the space on a card
    put("meter", bar_track([(0, "8E949B"), (5, "C6CACE"), (14, "EEF0F1")], "7C828A", .9), **three(10, 10, 16))
    put("meter_fill", bar_track([(0, "9CC8FF"), (7, "3C80EA"), (7, "1C5ED6"), (14, "5AA4FA")], "17479E", 0), **three(10, 10, 16))
    return o
