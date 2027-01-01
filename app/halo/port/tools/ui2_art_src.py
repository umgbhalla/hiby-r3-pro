#!/usr/bin/env python3
"""ui2_art_src.py - generate the ORIGINAL UI2 sample art (pure stdlib PNG writer).

All art here is original, procedural work for this repository (no Apple pixels,
no captures, no third-party images, no GPL code).  Output: 8-bit RGBA PNGs in
app/halo/port/ui/ui2_art_src/ which tools/ui2_assets.py compiles to spans.

Run:
  python3 -I app/halo/port/tools/ui2_art_src.py --out app/halo/port/ui/ui2_art_src
"""
import argparse
import math
import os
import struct
import zlib
import sys


# ---------------------------------------------------------------------------
# Minimal deterministic PNG writer (RGBA8, filter 0, zlib level 9)
# ---------------------------------------------------------------------------
def write_png(path, w, h, rgba):
    raw = bytearray()
    stride = w * 4
    for y in range(h):
        raw.append(0)
        raw.extend(rgba[y * stride:(y + 1) * stride])

    def chunk(tag, body):
        return (
            struct.pack(">I", len(body))
            + tag
            + body
            + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)
        )

    out = bytearray(b"\x89PNG\r\n\x1a\n")
    out.extend(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)))
    out.extend(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
    out.extend(chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(out)


# ---------------------------------------------------------------------------
# SDF helpers (pixel space, y down)
# ---------------------------------------------------------------------------
def clamp(v, lo=0.0, hi=1.0):
    return lo if v < lo else hi if v > hi else v


def cov(sd):
    return clamp(0.5 - sd)


def mix(a, b, t):
    return a + (b - a) * t


def sd_roundrect(px, py, cx, cy, hx, hy, r):
    qx = abs(px - cx) - hx + r
    qy = abs(py - cy) - hy + r
    return min(max(qx, qy), 0.0) + math.hypot(max(qx, 0.0), max(qy, 0.0)) - r


def sd_circle(px, py, cx, cy, r):
    return math.hypot(px - cx, py - cy) - r


def sd_ring(px, py, cx, cy, r, half_w):
    return abs(math.hypot(px - cx, py - cy) - r) - half_w


def sd_capsule(px, py, ax, ay, bx, by, r):
    dx, dy = bx - ax, by - ay
    l2 = dx * dx + dy * dy
    if l2 <= 1e-12:
        return math.hypot(px - ax, py - ay) - r
    t = clamp(((px - ax) * dx + (py - ay) * dy) / l2)
    return math.hypot(px - (ax + t * dx), py - (ay + t * dy)) - r


def sd_ellipse(px, py, cx, cy, rx, ry):
    dx = (px - cx) / rx
    dy = (py - cy) / ry
    return (math.hypot(dx, dy) - 1.0) * min(rx, ry)


def sd_triangle(px, py, ax, ay, bx, by, cx, cy):
    # Signed distance to triangle (standard edge method).
    def edge(x0, y0, x1, y1, qx, qy):
        ex, ey = x1 - x0, y1 - y0
        wx, wy = qx - x0, qy - y0
        t = clamp((wx * ex + wy * ey) / (ex * ex + ey * ey))
        dx, dy = wx - ex * t, wy - ey * t
        return dx * dx + dy * dy, ex * wy - ey * wx

    d1, s1 = edge(ax, ay, bx, by, px, py)
    d2, s2 = edge(bx, by, cx, cy, px, py)
    d3, s3 = edge(cx, cy, ax, ay, px, py)
    inside = (s1 >= 0) and (s2 >= 0) and (s3 >= 0)
    d = math.sqrt(min(d1, d2, d3))
    return -d if inside else d


def sd_arc_ring(px, py, cx, cy, r, half_w, max_y):
    # Top half-ring above max_y (broadcast arcs).
    return max(sd_ring(px, py, cx, cy, r, half_w), py - max_y)


# ---------------------------------------------------------------------------
# Straight-alpha compositing in float RGBA
# ---------------------------------------------------------------------------
class Layer:
    def __init__(self, w, h):
        self.w = w
        self.h = h
        self.buf = [0.0] * (w * h * 4)

    def over(self, x, y, r, g, b, a):
        if a <= 0.0:
            return
        if a > 1.0:
            a = 1.0
        i = (y * self.w + x) * 4
        buf = self.buf
        da = buf[i + 3]
        oa = a + da * (1.0 - a)
        if oa <= 1e-9:
            return
        inv = (1.0 - a) * da / oa
        k = a / oa
        buf[i] = r * k + buf[i] * inv
        buf[i + 1] = g * k + buf[i + 1] * inv
        buf[i + 2] = b * k + buf[i + 2] * inv
        buf[i + 3] = oa

    def scale_alpha(self, x, y, k):
        i = (y * self.w + x) * 4
        self.buf[i + 3] *= k

    def to_bytes(self):
        out = bytearray(self.w * self.h * 4)
        for i, v in enumerate(self.buf):
            if i % 4 == 3:
                out[i] = int(round(clamp(v) * 255.0))
            else:
                out[i] = int(round(clamp(v) * 255.0))
        return bytes(out)


# ---------------------------------------------------------------------------
# Glass icons (96x96): original rounded glass tile + original glyph
# ---------------------------------------------------------------------------
def glyph_music(px, py):
    head = sd_ellipse(px, py, 38.0, 67.0, 12.0, 8.5)
    stem = sd_capsule(px, py, 48.5, 63.0, 48.5, 27.0, 2.9)
    flag = sd_capsule(px, py, 49.5, 28.5, 66.0, 38.0, 3.1)
    return min(head, stem, flag)


def glyph_list(px, py):
    d = 1e9
    for yy, x0, x1 in ((35.0, 36.0, 68.0), (49.0, 36.0, 62.0), (63.0, 36.0, 68.0)):
        d = min(d, sd_capsule(px, py, x0, yy, x1, yy, 3.0))
        d = min(d, sd_circle(px, py, 27.0, yy, 3.6))
    return d


def glyph_radio(px, py):
    dot = sd_circle(px, py, 48.0, 66.0, 5.2)
    a1 = sd_arc_ring(px, py, 48.0, 66.0, 16.0, 2.8, 64.0)
    a2 = sd_arc_ring(px, py, 48.0, 66.0, 29.0, 2.8, 62.0)
    return min(dot, a1, a2)


def glyph_gear(px, py):
    d = sd_ring(px, py, 48.0, 48.0, 16.0, 3.4)
    for k in range(8):
        ang = k * math.pi / 4.0
        ax = 48.0 + math.cos(ang) * 14.0
        ay = 48.0 + math.sin(ang) * 14.0
        bx = 48.0 + math.cos(ang) * 23.5
        by = 48.0 + math.sin(ang) * 23.5
        d = min(d, sd_capsule(px, py, ax, ay, bx, by, 3.1))
    hole = sd_circle(px, py, 48.0, 48.0, 6.2)
    return max(d, -hole)


def glyph_disc(px, py):
    d = sd_ring(px, py, 48.0, 48.0, 23.0, 2.3)
    d = min(d, sd_ring(px, py, 48.0, 48.0, 10.5, 1.7))
    d = min(d, sd_circle(px, py, 48.0, 48.0, 2.8))
    # a little highlight notch on the upper-left of the outer ring
    d = min(d, sd_capsule(px, py, 31.0, 31.0, 39.0, 25.5, 1.5))
    return d


def glyph_heart(px, py):
    left = sd_circle(px, py, 37.0, 40.0, 13.0)
    right = sd_circle(px, py, 59.0, 40.0, 13.0)
    tri = sd_triangle(px, py, 24.5, 43.0, 71.5, 43.0, 48.0, 72.0)
    return min(left, right, tri)


ICONS = [
    ("glass_music", glyph_music, (0.36, 0.80, 1.00), (0.04, 0.40, 0.78)),
    ("glass_list", glyph_list, (1.00, 0.68, 0.32), (0.84, 0.36, 0.10)),
    ("glass_radio", glyph_radio, (0.72, 0.56, 1.00), (0.34, 0.19, 0.76)),
    ("glass_gear", glyph_gear, (0.38, 0.90, 0.78), (0.06, 0.51, 0.47)),
    ("glass_disc", glyph_disc, (1.00, 0.55, 0.72), (0.74, 0.16, 0.42)),
    ("glass_heart", glyph_heart, (1.00, 0.50, 0.48), (0.76, 0.17, 0.22)),
]


def render_icon(glyph, top, bot):
    w = h = 96
    lay = Layer(w, h)
    for y in range(h):
        py = y + 0.5
        for x in range(w):
            px = x + 0.5
            sd = sd_roundrect(px, py, 48.0, 48.0, 40.0, 40.0, 21.0)
            c = cov(sd)
            if c <= 0.0:
                continue
            t = clamp((py - 8.0) / 80.0)
            r = mix(top[0], bot[0], t)
            g = mix(top[1], bot[1], t)
            b = mix(top[2], bot[2], t)
            # local layers inside the tile (straight alpha over)
            rr, gg, bb, aa = r, g, b, 0.94

            def over_l(r2, g2, b2, a2):
                nonlocal rr, gg, bb, aa
                if a2 <= 0.0:
                    return
                oa = a2 + aa * (1.0 - a2)
                if oa <= 1e-9:
                    return
                inv = (1.0 - a2) * aa / oa
                k = a2 / oa
                rr = r2 * k + rr * inv
                gg = g2 * k + gg * inv
                bb = b2 * k + bb * inv
                aa = oa

            # glossy ellipse on the top half
            ex = (px - 38.0) / 36.0
            ey = (py - 22.0) / 24.0
            e = ex * ex + ey * ey
            if e < 1.0:
                over_l(1.0, 1.0, 1.0, 0.30 * (1.0 - e) ** 1.4)
            # top rim light
            band = abs(sd + 2.0) - 0.9
            cb = cov(band)
            if cb > 0.0:
                over_l(1.0, 1.0, 1.0, 0.34 * cb * (1.0 - 0.7 * t))
            # bottom edge shade
            band2 = abs(sd + 0.8) - 0.7
            cb2 = cov(band2)
            if cb2 > 0.0:
                over_l(0.02, 0.03, 0.08, 0.24 * cb2 * t)
            # glyph shadow (offset down 1.8 px), clipped inside the tile
            sh = cov(glyph(px, py - 1.8))
            if sh > 0.0:
                over_l(0.0, 0.0, 0.0, 0.28 * sh)
            # glyph
            gc = cov(glyph(px, py))
            if gc > 0.0:
                over_l(0.985, 0.992, 1.0, gc)
            i = (y * w + x) * 4
            buf = lay.buf
            buf[i] = rr
            buf[i + 1] = gg
            buf[i + 2] = bb
            buf[i + 3] = aa * c
    return lay.to_bytes()


# ---------------------------------------------------------------------------
# 9-slice panels and soft shadows
# ---------------------------------------------------------------------------
def render_panel_light():
    w = h = 64
    lay = Layer(w, h)
    for y in range(h):
        py = y + 0.5
        for x in range(w):
            px = x + 0.5
            sd = sd_roundrect(px, py, 32.0, 32.0, 30.0, 30.0, 11.0)
            c = cov(sd)
            if c <= 0.0:
                continue
            t = clamp((py - 2.0) / 60.0)
            r = mix(0.985, 0.905, t)
            g = mix(0.990, 0.920, t)
            b = mix(1.000, 0.945, t)
            rr, gg, bb, aa = r, g, b, 1.0

            def over_l(r2, g2, b2, a2):
                nonlocal rr, gg, bb, aa
                oa = a2 + aa * (1.0 - a2)
                inv = (1.0 - a2) * aa / oa
                k = a2 / oa
                rr = r2 * k + rr * inv
                gg = g2 * k + gg * inv
                bb = b2 * k + bb * inv
                aa = oa

            # top glint
            if py < 21.0:
                a = 0.55 * (1.0 - (py - 2.0) / 19.0) * cov(1.0 - abs(px - 32.0) / 30.0)
                over_l(1.0, 1.0, 1.0, a)
            # border stroke
            cb = cov(abs(sd + 0.9) - 0.8)
            over_l(0.74, 0.77, 0.83, 0.85 * cb)
            i = (y * w + x) * 4
            buf = lay.buf
            buf[i], buf[i + 1], buf[i + 2], buf[i + 3] = rr, gg, bb, aa * c
    return lay.to_bytes()


def render_panel_glass():
    w = h = 64
    lay = Layer(w, h)
    for y in range(h):
        py = y + 0.5
        for x in range(w):
            px = x + 0.5
            sd = sd_roundrect(px, py, 32.0, 32.0, 30.0, 30.0, 12.0)
            c = cov(sd)
            if c <= 0.0:
                continue
            t = clamp((py - 2.0) / 60.0)
            rr = mix(0.11, 0.045, t)
            gg = mix(0.14, 0.060, t)
            bb = mix(0.23, 0.110, t)
            aa = mix(0.78, 0.88, t)

            def over_l(r2, g2, b2, a2):
                nonlocal rr, gg, bb, aa
                oa = a2 + aa * (1.0 - a2)
                if oa <= 1e-9:
                    return
                inv = (1.0 - a2) * aa / oa
                k = a2 / oa
                rr = r2 * k + rr * inv
                gg = g2 * k + gg * inv
                bb = b2 * k + bb * inv
                aa = oa

            # top sheen
            ex = (px - 32.0) / 30.0
            ey = (py - 12.0) / 18.0
            e = ex * ex + ey * ey
            if e < 1.0:
                over_l(1.0, 1.0, 1.0, 0.16 * (1.0 - e))
            # rim
            cb = cov(abs(sd + 1.1) - 0.85)
            if cb > 0.0:
                over_l(0.85, 0.90, 1.0, 0.30 * cb * (1.0 - 0.55 * t))
            i = (y * w + x) * 4
            buf = lay.buf
            buf[i], buf[i + 1], buf[i + 2], buf[i + 3] = rr, gg, bb, aa * c
    return lay.to_bytes()


def render_shadow(w, h, shape_sdf, blur, max_a):
    lay = Layer(w, h)
    for y in range(h):
        py = y + 0.5
        for x in range(w):
            px = x + 0.5
            sd = shape_sdf(px, py)
            t = clamp(1.0 - sd / blur)
            a = max_a * (t * t * (3.0 - 2.0 * t))
            if a > 0.0:
                i = (y * w + x) * 4
                buf = lay.buf
                buf[i] = 0.0
                buf[i + 1] = 0.0
                buf[i + 2] = 0.0
                buf[i + 3] = a
    return lay.to_bytes()


# ---------------------------------------------------------------------------
# Wallpaper (360x480, ordered-dithered RGB565 baked into exact expandable RGB8)
# ---------------------------------------------------------------------------
def bayer4():
    m = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]
    return [[(m[y][x] + 0.5) / 16.0 for x in range(4)] for y in range(4)]


def expand5(v):
    return (v << 3) | (v >> 2)


def expand6(v):
    return (v << 2) | (v >> 4)


def render_wallpaper(w=360, h=480):
    bayer = bayer4()
    out = bytearray(w * h * 4)
    stops = [
        (0.00, (0.035, 0.055, 0.150)),
        (0.28, (0.105, 0.085, 0.300)),
        (0.55, (0.300, 0.140, 0.420)),
        (0.76, (0.700, 0.300, 0.380)),
        (0.90, (0.930, 0.520, 0.300)),
        (1.00, (0.220, 0.120, 0.250)),
    ]

    def grad(v):
        for k in range(len(stops) - 1):
            v0, c0 = stops[k]
            v1, c1 = stops[k + 1]
            if v <= v1:
                t = (v - v0) / (v1 - v0)
                t = t * t * (3.0 - 2.0 * t)
                return mix(c0[0], c1[0], t), mix(c0[1], c1[1], t), mix(c0[2], c1[2], t)
        return stops[-1][1]

    for y in range(h):
        v = y / float(h - 1)
        base_r, base_g, base_b = grad(v)
        by = bayer[y & 3]
        for x in range(w):
            u = x / float(w - 1)
            r, g, b = base_r, base_g, base_b
            # three soft original colour glows (tileable in x)
            dx = min(abs(u - 0.18), 1.0 - abs(u - 0.18))
            e = math.exp(-((dx / 0.26) ** 2 + ((v - 0.20) / 0.22) ** 2) * 2.2)
            r += 0.02 * e
            g += 0.26 * e
            b += 0.34 * e
            dx = min(abs(u - 0.84), 1.0 - abs(u - 0.84))
            e = math.exp(-((dx / 0.24) ** 2 + ((v - 0.56) / 0.26) ** 2) * 2.2)
            r += 0.32 * e
            g += 0.04 * e
            b += 0.24 * e
            e = math.exp(-(((u - 0.50) / 0.46) ** 2 + ((v - 0.88) / 0.20) ** 2) * 2.2)
            r += 0.30 * e
            g += 0.16 * e
            b += 0.02 * e
            # fine silk bands: gentle diagonal luminance ripple
            wave = math.sin((u * 1.15 + v * 2.6) * 2.0 * math.pi * 1.6)
            wave2 = math.sin((u * 0.7 - v * 1.9) * 2.0 * math.pi * 2.3 + 0.7)
            r += 0.022 * wave + 0.010 * wave2
            g += 0.020 * wave + 0.010 * wave2
            b += 0.030 * wave + 0.012 * wave2
            # subtle darkening toward the bottom corners
            corner = clamp((abs(u - 0.5) - 0.30) / 0.25) * clamp((v - 0.55) / 0.45)
            r *= 1.0 - 0.28 * corner
            g *= 1.0 - 0.28 * corner
            b *= 1.0 - 0.24 * corner
            r = clamp(r)
            g = clamp(g)
            b = clamp(b)
            # ordered dither -> RGB565 -> exact expandable RGB8
            d = by[x & 3]
            r5 = int(math.floor(r * 31.0 + d))
            g6 = int(math.floor(g * 63.0 + d))
            b5 = int(math.floor(b * 31.0 + d))
            r5 = 0 if r5 < 0 else 31 if r5 > 31 else r5
            g6 = 0 if g6 < 0 else 63 if g6 > 63 else g6
            b5 = 0 if b5 < 0 else 31 if b5 > 31 else b5
            i = (y * w + x) * 4
            out[i] = expand5(r5)
            out[i + 1] = expand6(g6)
            out[i + 2] = expand5(b5)
            out[i + 3] = 255
    return bytes(out)


# ---------------------------------------------------------------------------
# Tileable sparkle texture (64x64, mostly transparent, original)
# ---------------------------------------------------------------------------
def render_sparkle(w=64, h=64):
    out = bytearray(w * h * 4)
    state = 0x13579BDF
    stars = []
    for k in range(34):
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        sx = ((state >> 8) & 0xFFFF) / 65536.0 * w
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        sy = ((state >> 8) & 0xFFFF) / 65536.0 * h
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        rad = 0.55 + ((state >> 16) & 0xFF) / 255.0 * 1.7
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        strength = 34.0 + ((state >> 16) & 0xFF) / 255.0 * 92.0
        tint = (state >> 24) & 1
        stars.append((sx, sy, rad, strength, tint))
    for y in range(h):
        for x in range(w):
            acc = 0.0
            rsum = gsum = bsum = 0.0
            for sx, sy, rad, strength, tint in stars:
                dx = abs(x + 0.5 - sx)
                dx = min(dx, w - dx)
                dy = abs(y + 0.5 - sy)
                dy = min(dy, h - dy)
                d2 = dx * dx + dy * dy
                if d2 > 18.0:
                    continue
                a = strength * math.exp(-d2 / (rad * rad * 1.9))
                if a > 0.3:
                    acc += a
                    if tint:
                        rsum += a * 0.78
                        gsum += a * 0.88
                        bsum += a * 1.0
                    else:
                        rsum += a * 1.0
                        gsum += a * 0.97
                        bsum += a * 0.90
            if acc > 0.3:
                a = min(acc, 150.0)
                i = (y * w + x) * 4
                out[i] = int(round(clamp(rsum / acc) * 255.0))
                out[i + 1] = int(round(clamp(gsum / acc) * 255.0))
                out[i + 2] = int(round(clamp(bsum / acc) * 255.0))
                out[i + 3] = int(round(a))
    return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)

    def save(name, w, h, rgba):
        path = os.path.join(args.out, name + ".png")
        write_png(path, w, h, rgba)
        print("wrote %-28s %3dx%-3d %d bytes" % (os.path.basename(path), w, h, os.path.getsize(path)))

    for name, glyph, top, bot in ICONS:
        save(name, 96, 96, render_icon(glyph, top, bot))
    save("panel_light", 64, 64, render_panel_light())
    save("panel_glass", 64, 64, render_panel_glass())
    save(
        "shadow_panel",
        96,
        96,
        render_shadow(96, 96, lambda x, y: sd_roundrect(x, y, 48.0, 48.0, 22.0, 22.0, 12.0), 26.0, 0.55),
    )
    save(
        "shadow_icon",
        112,
        112,
        render_shadow(112, 112, lambda x, y: sd_roundrect(x, y, 56.0, 56.0, 40.0, 40.0, 21.0), 14.0, 0.42),
    )
    save("wall", 360, 480, render_wallpaper())
    save("sparkle", 64, 64, render_sparkle())
    return 0


if __name__ == "__main__":
    sys.exit(main())
