# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy==2.3.5", "pillow==12.0.0", "resvg-py==0.2.6", "fonttools==4.60.1"]
# ///
"""What each motion of the UI2 screens should cost on the player. A model: nothing here runs on it.

    uv run app/halo/port/assets/ui2/cost.py ART_DIR BOLD.ttf REGULAR.ttf

Draws the frames of each motion with the mockup code, counts solid and soft pixels, compares frames the
way hiby_display.c does (one run per row in steps of 8 px, owed to two buffers) and turns the counts into
milliseconds with the rates of docs/design/ui2/DRAW-BUDGET.md, good to about 20 %:
1.75 ns per instruction, 2.2 ns per byte of art read, 10.5 ns per pixel compared, 46 ns per pixel sent.
Prints a table for UI2-SPEC.md. Soft pixels are counted with the one-multiply blend (20 instructions).
"""
import json
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
from PIL import Image

import make_art as M
import mock_screens as G
from mock_base import F, H, STYLE, W, Screen

INS, READ, CMP, SEND = 1.75e-6, 2.2e-6, 10.5e-6, 46e-6       # ms
COPY, SOFT, FADE, ZOOM = 2.4, 20, 29, 8                       # instructions per pixel
TEXT, TEXT_SHADOW = 262., 905.                               # instructions per px of text width at 20 px
LEV = np.array([31, 63, 31], F)


class Counted(Screen):
    """Same drawing, but it keeps a count for every screen row."""

    def __init__(s, name, h=H):
        super().__init__(name)
        s.h, s.f, s.q = h, np.zeros((1, 1, 3), F), np.zeros((h, W, 3), np.int32)
        s.ins, s.read, s.mode = np.zeros(h), np.zeros(h), "art"

    def _put(s, p, x, y, mul=1.):
        M.blend565(s.q, p, x, y, mul)
        h, w = p.shape[:2]
        a0, b0, a1, b1 = max(0, -y), max(0, -x), min(h, s.h - y), min(w, W - x)
        if s.mode == "text" or a1 <= a0 or b1 <= b0:
            return
        a = np.round(p[a0:a1, b0:b1, 3] * 32)
        solid, soft = (a >= 32).sum(1), ((a > 0) & (a < 32)).sum(1)
        s.ins[y + a0:y + a1] += solid * COPY + soft * SOFT
        if s.mode == "art":
            s.read[y + a0:y + a1] += 2 * solid + 3 * soft

    def _live(s, fn, *a, **k):                               # not read from the art file
        s.mode = "live"
        fn(*a, **k)
        s.mode = "art"

    def tile(s, *a): s._live(super().tile, *a)
    def rect(s, *a): s._live(super().rect, *a)
    def grad(s, *a): s._live(super().grad, *a)

    def text(s, t, x, y, st, align="l", maxw=None, dots=False, edge=False):
        s.mode, keep = "text", s.f
        s.f = np.zeros((s.h, W, 3), F)
        r = super().text(t, x, y, st, align, maxw, dots, edge)
        s.f, s.mode = keep, "art"
        px, w = STYLE[st][1], min(s.width(t, st), maxw or 999)
        x0 = x if align == "l" else x - w if align == "r" else x - w / 2
        y0, y1 = max(0, y - px), min(s.h, y + 4)
        if y1 > y0:
            s.ins[y0:y1] += max(0, min(W, x0 + w) - max(0, x0)) * (TEXT_SHADOW if STYLE[st][3] else TEXT) * px / 20 / (y1 - y0)
        return r

    def dim(s, k):
        s.q = M.q565(s.q / LEV * k)

    def cost(s, y0=0, y1=None):
        return float(s.ins[y0:y1].sum() * INS + s.read[y0:y1].sum() * READ)


def pack(q):
    return (q[..., 0] << 11 | q[..., 1] << 5 | q[..., 2]).astype(np.uint16)


def sent(frames, warm=2):
    """Pixels sent per frame by hiby_display.c: first to last change of a row, for the buffer that is next."""
    old, out, i = frames[0].copy(), [], 0
    lo, hi = np.full((2, H), W), np.full((2, H), -1)
    for f in frames[1:]:
        d = f != old
        some = d.any(1)
        lo = np.minimum(lo, np.where(some, d.argmax(1), W))
        hi = np.maximum(hi, np.where(some, W - 1 - d[:, ::-1].argmax(1), -1))
        ok = lo[i] <= hi[i]
        out.append(int((((hi[i] | 7) - (lo[i] & ~7) + 1) * ok).sum()))
        lo[i], hi[i] = W, -1
        i ^= 1
        old = f
    return out[warm:] if len(out) > warm + 1 else out


ROWS = []


def report(name, frames, draw, area=W * H):
    draw = draw if isinstance(draw, list) else [draw]
    r = sent(frames)
    d, c, mean, worst = max(draw), area * CMP, np.mean(r) * SEND, max(r) * SEND
    ROWS.append((name, d, c, worst, np.mean(draw) + c + mean, d + c + worst))
    print("| %s | %.1f | %.1f | %.1f | %.1f | **%.1f** | %.1f |" % (name, d, c, worst, ROWS[-1][4], ROWS[-1][5], ROWS[-1][5] + 1.6), flush=True)


def ease(n, px):
    return [int(round(px * (1 - (1 - (k + 1) / n) ** 2))) for k in range(n)]


def page(name):
    s = Counted(name)
    G.SCREENS[name](s)
    return s


def blit(n):                                                 # kept page, odd shift
    return n * 3.3 * INS + n * 2 * READ


def main():
    art, Screen.bold, Screen.regular = sys.argv[1:4]
    Screen.meta = json.load(open(os.path.join(art, "manifest.json")))
    for n in Screen.meta:
        Screen.art[n] = np.asarray(Image.open(os.path.join(art, "png", n + ".png")).convert("RGBA"), F) / 255
    print("| Motion | draw | compare | send | mean frame | worst frame | with 24/96 FLAC |\n|---|---|---|---|---|---|---|")
    fs, cs = [], []
    for dx in range(0, 361, 30):
        s = Counted("home")
        G.home(s, (-dx, 360 - dx), 0)
        fs.append(pack(s.q))
        cs.append(s.cost())
    report("Home slide, 30 px per frame", fs, cs[1:])
    for kind, label in (("songs", "Songs, scrolling"), ("albums", "Albums, scrolling"), ("settings", "Settings, scrolling")):
        st = Counted(kind, 64 * 16)
        for i in range(16):
            y = i * 64
            if kind == "settings":
                st.tile("page_stripes", 0, y, W, 64)
            else:
                st.white_row(y, True)
                x = 16
                if kind == "albums":
                    st.thumb(G.ALBUMS[i % 7][0], y)
                    x = 76
                st.text(G.ALBUMS[i % 7][1], x, y + 27, "row", maxw=322 - x)
                st.text(G.ALBUMS[i % 7][2], x, y + 50, "sub", maxw=322 - x)
        if kind == "settings":
            for g in range(4):
                G.group(st, 8 + g * 203, [(t, "Value of it") for t in ("Equalizer", "Digital Filter", "Volume Limit")])
        fs, cs = [], []
        for k in range(10):
            o = k * 16
            s = Counted("list")
            s.q[32:] = st.q[o:o + 448]
            s.ins[32:] += st.ins[o:o + 448]
            s.read[32:] += st.read[o:o + 448]
            if kind != "settings":
                s.pic("index_strip", 336, 32)
            s.bar("Albums")
            s.under_bar()
            fs.append(pack(s.q))
            cs.append(s.cost())
        report(label, fs, cs)
    P = {n: page(n) for n in ("home_1", "music_menu", "albums", "album_page", "songs", "now_playing", "now_playing_controls", "queue", "settings", "dialog_switch_off", "row_menu", "lyrics", "volume", "toast")}
    X = {n: pack(s.q) for n, s in P.items()}

    def push(a, b, label, top):
        fs = [X[a]]
        for dx in ease(18, W):
            f = X[b].copy()
            f[top:, :W - dx], f[top:, W - dx:] = X[a][top:, dx:], X[b][top:, :dx]
            fs.append(f)
        report(label, fs, blit(W * (H - top)), W * (H - top))
    push("music_menu", "albums", "Push, menu to albums", 32)
    push("albums", "album_page", "Push, albums to album", 32)
    push("songs", "now_playing", "Push to Now Playing, bar too", 0)
    push("now_playing_controls", "queue", "Queue slides over Now Playing", 32)
    half = pack(M.q565(P["home_1"].q / LEV * .5))
    fs = [X["albums"]]
    for dx in range(24, 361, 24):
        f = half.copy()
        f[:, dx:] = X["albums"][:, :W - dx]
        fs.append(f)
    report("Back swipe over ready half-bright Home", fs, blit(W * H))
    im = Image.fromarray(M.e565(P["music_menu"].q))
    fs, cs = [X["home_1"]], []
    for k in range(1, 17):
        sc = 1 - (1 - k / 16) ** 2
        ww, hh = max(2, int(W * sc)), max(2, int(H * sc))
        z = np.asarray(im.resize((ww, hh), 0)).astype(int)
        f = X["home_1"].copy()
        x, y = (W - ww) // 2, (H - hh) // 2
        f[y:y + hh, x:x + ww] = (z[..., 0] >> 3) << 11 | (z[..., 1] >> 2) << 5 | z[..., 2] >> 3
        fs.append(f)
        cs.append(ww * hh * (ZOOM * INS + 2 * READ) + (W * H - ww * hh) * (1.5 * INS + 2 * READ))
    report("Open from Home: page grows, Home stays bright", fs, cs)
    dark = pack(M.q565(P["settings"].q / LEV * .395))
    report("Dialog: dark copy in one frame", [X["settings"], dark], blit(W * H))
    n = 316 * 200
    mix = lambda a, b: [pack(((P[a].q if isinstance(a, str) else a) * (8 - k) + P[b].q * k + 4) // 8) for k in range(9)]
    d = M.q565(P["settings"].q / LEV * .395)
    report("Dialog: box fades in, 8 frames", mix(d, "dialog_switch_off"), n * (FADE * INS + 4 * READ), n)
    n = W * 130
    report("Controls fade in over the cover, 8 frames", mix("now_playing", "now_playing_controls"), n * (FADE * INS + 4 * READ), n)
    n = W * 312
    report("Lyrics page swapped in, one frame", [X["now_playing"], X["lyrics"]], P["lyrics"].cost(76, 388), n)
    fs = [X["songs"]]
    top = 36
    for dy in ease(16, H - top):
        f = pack(M.q565(P["songs"].q / LEV * .395))
        f[H - dy:] = X["row_menu"][top:top + dy]
        fs.append(f)
    report("Sheet comes up, 16 frames", fs, blit(W * H))
    report("Volume panel or toast appears", [X["albums"], X["volume"]], P["volume"].cost() - P["albums"].cost(), 196 * 200)

    def bits(label, area, y0, y1, draw):
        fs, cs = [], []
        for i in range(10):
            s = Counted("np")
            draw(s, i)
            fs.append(pack(s.q))
            cs.append(s.cost(y0, y1))
        report(label, fs, cs, area)
    bits("Volume line dragged", W * 48, 440, 480, lambda s, i: G.np_base(s, vol=.3 + .05 * i))

    def scrub(s, i):
        G.np_base(s)
        s.pic("np_overlay", 0, 76)
        k = 90 + 12 * i
        s.text("1:%02d" % (10 + 3 * i), 58, 128, "np_time", "r", maxw=46)
        s.nine("track_dark", 66, 117, 228, 12)
        s.nine("track_fill", 66, 117, k - 62, 12)
        s.pic("knob_small", k - 13, 110)
    bits("Scrubber dragged", W * 32, 108, 138, scrub)
    print("\nWhole page drawn from scratch, ms: " + ", ".join("%s %.1f" % (n, s.cost()) for n, s in P.items() if n not in ("volume", "toast", "row_menu", "dialog_switch_off")))


main()
