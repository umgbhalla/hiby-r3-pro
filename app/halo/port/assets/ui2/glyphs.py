"""Glyphs for make_art.py, drawn from scratch as SVG.

Two coordinate systems:
  * ICONS and SMALL are in the r-icons frame: the disc (or small sign) is 100 units wide,
    (0, 0) is its centre.  ICONS is used for the glass discs and the flat list signs;
    SMALL uses final pixels (100 units = 100 px) for transport, repeat, shuffle, list and heart.
    Shapes follow docs/design/ui3/r-icons.md section 5 with the size fixes of look-check.md
    section 3 rows 1..13.
  * CONTROLS plus the other functions below stay on the original 0..100 field used by the
    small parts (speakers, keys, Wi-Fi strength, suns, arrows).  White is ink, black in a
    <mask> is a cut.
Every shape here is original geometry written for this project. Nothing is taken, traced or
converted from an icon set from a device. "bluetooth" draws the well known rune, which is a
trademark of the Bluetooth SIG: use it only to mean Bluetooth. Plain words for the rest: no logos.
"""
import math

_n = [0]


def _id(ident):
    if ident is None:
        _n[0] += 1
        return "c%d" % _n[0]
    return ident


def cut(body, holes, ident=None):
    """Ink 'body' with 'holes' removed.  Bounds cover both -50..50 and 0..100 frames."""
    ident = _id(ident)
    return ('<mask id="%s" maskUnits="userSpaceOnUse" x="-70" y="-70" width="210" height="210">'
            '<rect x="-70" y="-70" width="210" height="210" fill="#fff"/>'
            '<g fill="#000" stroke="none">%s</g></mask><g mask="url(#%s)">%s</g>'
            % (ident, holes.replace('"#fff"', '"#000"'), ident, body))


def line(pts, w, join="miter", cap="butt", close=False, extra=""):
    d = "M" + " L".join("%g %g" % p for p in pts) + ("Z" if close else "")
    return ('<path d="%s" fill="none" stroke="#fff" stroke-width="%g" stroke-linejoin="%s" '
            'stroke-linecap="%s" stroke-miterlimit="8" %s/>' % (d, w, join, cap, extra))


def arc(cx, cy, r, a0, a1, w, cap="butt"):
    """Arc from a0 to a1 degrees, clockwise on screen, 0 = right."""
    x0, y0 = cx + r * math.cos(math.radians(a0)), cy + r * math.sin(math.radians(a0))
    x1, y1 = cx + r * math.cos(math.radians(a1)), cy + r * math.sin(math.radians(a1))
    big = 1 if (a1 - a0) % 360 > 180 else 0
    return ('<path d="M%.3f %.3f A%g %g 0 %d 1 %.3f %.3f" fill="none" stroke="#fff" '
            'stroke-width="%g" stroke-linecap="%s" stroke-miterlimit="8"/>'
            % (x0, y0, r, r, big, x1, y1, w, cap))


def rr(x, y, w, h, r, extra=""):
    return '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" %s/>' % (x, y, w, h, r, extra)


def poly(p, x=""):
    return '<path d="M' + " L".join("%g %g" % q for q in p) + 'Z" %s/>' % x


def rect(x, y, w, h, r=0, e=""):
    if r:
        return rr(x, y, w, h, r, e)
    return '<rect x="%g" y="%g" width="%g" height="%g" %s/>' % (x, y, w, h, e)


def circ(x, y, r):
    return '<circle cx="%g" cy="%g" r="%g"/>' % (x, y, r)


def ring(x, y, r, w):
    return '<circle cx="%g" cy="%g" r="%g" fill="none" stroke="#fff" stroke-width="%g"/>' % (x, y, r, w)


def ell(x, y, a, b, t=-20):
    return '<ellipse cx="%g" cy="%g" rx="%g" ry="%g" transform="rotate(%g %g %g)"/>' % (x, y, a, b, t, x, y)


def g(s, t):
    return '<g transform="%s">%s</g>' % (t, s)


def note(x, top, bot, w=3.7, s=1.):
    """One note with a pointed flag; stem right edge at x."""
    q = [c * s for c in (1, 8.5, 5.5, 11.5, 9, 15.5, 5.2, 6, 5.6, 12, 1.8, 20, .8, -8.5, -4, -13.5, -12.6, -16)]
    f = '<path d="M%g %g c%g %g %g %g %g %g c%g %g %g %g %g %g c%g %g %g %g %g %gZ"/>' % (x - .3, top, *q)
    return rect(x - w, top, w, bot - top) + f + ell(x - 8.4 * s, bot + .4 * s, 8.9 * s, 6.5 * s)


# --- ICONS: glass disc signs, 100 units = disc width, centre (0, 0) --------------------------------
def music():
    # solid beam, slim stems, tilted heads; look-check rows 2..4: 64 px high x 46 px wide,
    # beam 16 px, stems 4 px, heads 18 x 13 px (at disc 108)
    return (poly([(-10, -20.0), (19.5, -29.5), (19.5, -14.7), (-10, -5.2)])
            + rect(-10, -20.0, 3.7, 43.6) + rect(15.8, -29.5, 3.7, 45.3)
            + ell(-14.9, 23.4, 8.6, 5.6) + ell(10.8, 15.9, 8.6, 5.6))


def nowplaying():
    return ring(0, 0, 25.5, 3.8) + poly([(-8.2, -14), (16, 0), (-8.2, 14)])


def playlists():
    return ("".join(rect(-27, y, w, 3.7) for y, w in ((-17, 26), (-8, 26), (1, 24), (10, 15)))
            + note(14, -26, 17))


def folders():
    # back sheet as a 3.7 line (4 px), front sheet 20% smaller than the first proof
    return (line([(-25.2, 18.5), (-25.2, -18.6), (-9.5, -18.6), (-4.5, -13.2), (20.2, -13.2), (20.2, -9)], 3.7)
            + poly([(-11.0, -1.5), (26.2, -1.5), (20.8, 18.5), (-17.2, 18.5)]))


def equalizer():
    s = ""
    for x, y in ((-22.5, 9), (-7.5, -9), (7.5, 4), (22.5, -14)):
        s += cut(rect(x - 1.5, -26, 3, 52), rect(x - 7, y - 6.3, 14, 12.6))
        s += cut(rect(x - 5.9, y - 4.1, 11.8, 8.2, .8), rect(x - 4, y - .5, 8, 1))
    return s


def settings():
    # thin ring gear, 12 teeth; look-check row 13: teeth 0.6 px shorter (tip radius 28.6 -> 28.0)
    teeth = "".join(g(rect(-2.8, -28.0, 5.6, 7.4, 1.9), "rotate(%g)" % (i * 30)) for i in range(12))
    return ring(0, 0, 20.6, 5.8) + teeth


def settings_small():
    # Solid gear with 8 fat teeth for lists (look-check row 9), same frame as the ring gear
    pts = []
    ro, ri, n = 28.0, 20.5, 8
    for i in range(n):
        a = math.radians(i * 360.0 / n - 90.0)
        for dr, da in ((ri, -20.0), (ro, -13.5), (ro, 13.5), (ri, 20.0)):
            t = math.radians(i * 360.0 / n - 90.0 + da)
            pts.append((round(dr * math.cos(t), 3), round(dr * math.sin(t), 3)))
        del a
    body = poly(pts)
    return cut(body, circ(0, 0, 8.8))


def _heart_body():
    p = ('<path d="M0 22.5 C-4 18 -24.5 4.5 -24.5 -8.5 C-24.5 -16.5 -19 -21 -12.8 -21 '
         'C-7 -21 -2 -17.4 0 -12 C2 -17.4 7 -21 12.8 -21 C19 -21 24.5 -16.5 24.5 -8.5 '
         'C24.5 4.5 4 18 0 22.5Z"/>')
    # look-check row 6: 48 x 41 px at disc 108 -> 44.44 x 37.96 units, centred
    return g(p, "translate(0 -.668) scale(.907 .89)")


def favourites():
    return _heart_body()


def recent():
    return (arc(2, 0, 23.5, -168, 145, 4) + poly([(-31.5, -6), (-11.5, -6), (-21.5, 8)])
            + poly([(.2, -15.5), (3.8, -15.5), (4.4, 2), (-.4, 2)])
            + g(poly([(-1.8, -12.5), (1.8, -12.5), (2.4, 1.5), (-2.4, 1.5)]), "translate(2 0) rotate(118)")
            + circ(2, 0, 3))


def search():
    return (ring(-5.5, -6, 16.8, 4.8)
            + g(rect(-2.2, 18.5, 4.4, 5.5) + poly([(-3.4, 23), (3.4, 23), (4.5, 40), (-4.5, 40)]),
                "translate(-5.5 -6) rotate(-45)")
            + arc(-5.5, -6, 10.6, 185, 262, 2.6))


def bluetooth():
    return line([(-13.5, -12.4), (12.6, 11.4), (0, 24), (0, -24), (12.6, -11.4), (-13.5, 12.4)], 4.7)


def wifi():
    return circ(0, 16.5, 4.9) + "".join(arc(0, 16.5, r, -137, -43, 4.9) for r in (14.3, 24.6, 34.9))


def usb():
    shell = cut(rect(-10.5, -28, 21, 19), rect(-7, -24.6, 14, 19)) + rect(-4.6, -21, 3.3, 5.4) + rect(1.3, -21, 3.3, 5.4)
    body = '<path d="M-14 -7.2 H14 V8 C14 14 9 16 5 17.4 V21.5 H-5 V17.4 C-9 16 -14 14 -14 8Z"/>'
    return shell + cut(body, rect(-8.5, -2.6, 17, 1.7) + rect(-8.5, 1.2, 17, 1.7)) + rect(-1.9, 21, 3.8, 9)


def lock():
    return (cut(rect(-17, -3, 34, 27, 1.6), circ(0, 7.4, 3.6) + poly([(-1.5, 8), (1.5, 8), (2.4, 17), (-2.4, 17)]))
            + '<path d="M-10.6 -2 V-12.6 A10.6 10.6 0 0 1 10.6 -12.6 V-2" fill="none" stroke="#fff" stroke-width="4.8"/>')


def coverflow():
    side = [(-30, -17.5), (-17.5, -12.5), (-17.5, 12.5), (-30, 17.5)]
    s = line(side + side[:2], 3)
    return s + g(s, "scale(-1 1)") + cut(rect(-14, -16, 28, 32), g(note(6.3, -11.5, 8, 2.6, .58), "translate(-1 0)"))


def songs():
    return note(4, -28, 20.5)


def albums():
    return line([(-25, 17), (-25, -24), (15, -24)], 3.7) + cut(rect(-18.5, -17.5, 43, 43), g(note(7.5, -12.5, 12.4, 3, .82), "translate(0 1)"))


def artists():
    # side view singer facing the microphone on a 2 px stand (look-check row 8)
    mic = (line([(-25.5, 24), (-25.5, -3.5)], 1.85)
           + g(rect(-9, -1.7, 13, 3.4) + ell(7, 0, 5, 3.6, 0), "translate(-19 -3.4) rotate(-18)"))
    head = ('<path d="M7 -24 C1 -24 -2 -20 -2 -15 L-6.3 -10.2 L-2.8 -8.4 L-4.4 -6.2 '
            'L-2.9 -4.1 L-3.9 -1.2 C-2.9 1.2 0 2 3.2 1.6 L3.2 7 H12 V-2 '
            'C14 -5 14.5 -9 13.5 -13 C13 -19 11 -24 7 -24Z"/>')
    body = '<path d="M-3 24 C-3 15 1 8 7 5 H14 C24 8 29 16 29 24Z"/>'
    return head + body + mic


def genres():
    # electric guitar, leaning
    b = ('<path d="M-5 -6 C-7 -1 -11 -9 -15 -13 C-17.5 -8.5 -14 -3 -13.6 1.6 '
         'C-13.2 7 -18 9 -17 17.5 C-16 25.5 -8 28 0 28 C8 28 16 25.5 17 17.5 '
         'C18 9 12.4 7 12 1.6 C11.7 -2.4 15 -6 13.5 -10.5 C9.5 -7.5 6.5 -2 5 -6Z"/>')
    return g(cut(b, rect(-6, 3.4, 12, 2.6) + rect(-6, 13.4, 12, 2.6))
             + rect(-2.1, -34, 4.2, 30) + poly([(-3.4, -45), (4.6, -42.6), (3, -33), (-2.6, -33)]),
             "translate(-2.4 3.8) rotate(42) scale(.86)")


def _digit(ch, x, y, h=11.1, sw=1.55):
    """Own simple sans digits for the Clock icon: 1, 2, 3, 6, 9. Unit box is 10 high."""
    paths = {
        "1": "M-1.2 -2.8 L1.0 -4.3 V4.8",
        "2": "M-2.3 -2.4 C-2.3 -4.8 2.3 -4.8 2.3 -2.4 C2.3 -0.6 0.8 0.2 -2.4 4.2 H2.5",
        "3": "M-2.2 -3.3 C-1.4 -4.9 2.2 -4.9 2.2 -2.5 C2.2 -0.9 0.6 -0.4 -0.8 -0.4 "
             "C0.7 -0.4 2.4 0.2 2.4 2.3 C2.4 4.9 -1.5 5.0 -2.3 3.2",
        "6": "M1.8 -4.2 C0.5 -5.3 -2.4 -4.4 -2.4 0.2 C-2.4 4.7 2.4 4.7 2.4 1.4 "
             "C2.4 -1.5 -2.4 -1.7 -2.4 0.2",
    }
    body = paths["6" if ch == "9" else ch]
    sc = h / 10.0
    inner = ('<path d="%s" fill="none" stroke="#fff" stroke-width="%g" stroke-linecap="butt" '
             'stroke-linejoin="miter" stroke-miterlimit="8"/>' % (body, sw / sc))
    if ch == "9":
        inner = g(inner, "rotate(180)")
    return g(inner, "translate(%g %g) scale(%g)" % (x, y, sc))


def clock():
    # look-check row 10: numerals 12 3 6 9 about 12 px high, 8 dots, tapered hands
    s = ""
    for i in range(12):
        if i % 3 != 0:
            s += g(rect(-1.3, -38.3, 2.6, 2.6), "rotate(%g)" % (30 * i))
    s += _digit("1", -2.9, -35.2) + _digit("2", 2.9, -35.2)
    s += _digit("3", 35.6, 0.0) + _digit("6", 0.0, 35.2) + _digit("9", -35.9, 0.0)
    s += g(poly([(-2.9, 0), (2.9, 0), (1.5, -20), (-1.5, -20)]), "rotate(-58)")
    s += g(poly([(-2.9, 0), (2.9, 0), (1.1, -31), (-1.1, -31)]), "rotate(62)")
    return cut(s + circ(0, 0, 4.9), circ(0, 0, 2.4))


def albumartists():
    back = circ(11, -14, 8.0) + '<path d="M-1 24 C-1 12 3 5 11 3 C20 5 24 12 24 24Z"/>'
    front = circ(-8, -4, 8.8) + '<path d="M-23 24 C-23 11 -18 4 -8 2 C2 4 8 11 8 24Z"/>'
    return cut(back, g(front, "translate(0 -1.2) scale(1.06)")) + front


def queue():
    tri = poly([(-9, -8), (11, 0), (-9, 8)])
    return rect(-27, -27, 54, 8) + rect(-21, -13, 42, 8) + cut(rect(-15, 1, 30, 26), tri)


def diagnostics():
    return line([(-27, 0), (-13, 0), (-8, -12), (-2, 14), (5, -22), (12, 10), (16, 0), (28, 0)], 4.5)


def storage():
    body = '<path d="M-15 -25 H8 L16 -17 V25 H-15Z"/>'
    return cut(body, rect(-9, 8, 18, 2.4) + rect(-9, 15, 18, 2.4))


def sleep():
    moon = '<path d="M-2 -24 C-15 -20 -23 -7 -20 7 C-17 20 -3 26 9 21 C14 19 18 15 20 11 C7 15 -4 8 -6 -3 C-7 -11 -6 -18 -2 -24Z"/>'
    z = poly([(11, -22), (26, -22), (26, -17), (17, -6), (26, -6), (26, -1), (10, -1), (10, -6), (19, -17), (11, -17)])
    return moon + z


def about():
    return circ(0, -24, 5.6) + rect(-3.2, -16, 6.4, 39) + rect(-9, -16, 18, 5.2)


def spare():
    # brown spare: sharp lyrics bubble with two lines
    b = '<path d="M-25 -23 H25 V9 H3 L-10 22 V9 H-25Z"/>'
    return cut(b, rect(-17, -14, 34, 4.2) + rect(-17, -4, 22, 4.2))


ICONS = dict(music=music, artists=artists, albums=albums, songs=songs, playlists=playlists, search=search,
             folders=folders, genres=genres, album_artists=albumartists, favourites=favourites,
             recently=recent, queue=queue, settings=settings, equalizer=equalizer,
             diagnostics=diagnostics, storage=storage, sleep=sleep, about=about, now_playing=nowplaying,
             bluetooth=bluetooth, wifi=wifi, usb=usb, lock=lock, cover_flow=coverflow, clock=clock, spare=spare)


# --- SMALL: pixel-frame signs (100 units = 100 final px) ------------------------------------------
def _scaled(body, sx, sy):
    return '<g transform="scale(%g %g)">%s</g>' % (sx, sy, body)


def s_play():
    # look-check row 1: transport play 44 x 45, sharp, aligned to whole pixels
    return poly([(-22, -22), (22, 0.5), (-22, 23)])


def s_pause():
    # 32 x 45, two bars, sharp, aligned to whole pixels
    return rect(-16, -22, 12, 45) + rect(4, -22, 12, 45)


def s_prev():
    # 40 x 34, sharp triangles and bar, aligned to whole pixels
    return (rect(-20, -17, 5, 34)
            + poly([(3, -17), (3, 17), (-14, 0)])
            + poly([(20, -17), (20, 17), (4, 0)]))


def s_next():
    return g(s_prev(), "scale(-1 1)")


def _s_repeat_raw():
    h = ('<path d="M-29 10 C-37 -4 -30 -17.5 -17 -17.5 H16" fill="none" stroke="#fff" stroke-width="11"/>'
         + poly([(13, -32.5), (38, -16.5), (13, -.5)]))
    one = cut(h, line([(-41, 24), (-16, 5)], 5))
    return one + g(one, "rotate(180)")


def s_repeat():
    # 30 x 24, thick bands, big arrow heads, slit before each head
    return _scaled(_s_repeat_raw(), 30.0 / 76.0, 24.0 / 65.0)


def s_repeat_one():
    one = rect(-1.2, -5.0, 2.4, 10.0) + poly([(-1.2, -5.0), (1.2, -6.2), (1.2, 5.0), (-1.2, 5.0)])
    body = cut(s_repeat(), rect(-3.0, -4.6, 6.0, 9.2))
    return body + one


def _s_shuffle_raw():
    up = ('<path d="M-41 18 H-30 C-10 18 -7 -18 13 -18 H22" fill="none" stroke="#fff" stroke-width="11.5"/>'
          + poly([(20, -33), (43, -18), (20, -3)]))
    dn = ('<path d="M-41 -18 H-30 C-10 -18 -7 18 13 18 H22" fill="none" stroke="#fff" stroke-width="11.5"/>'
          + poly([(20, 3), (43, 18), (20, 33)]))
    return cut(dn, '<path d="M-41 18 H-30 C-10 18 -7 -18 13 -18 H22" fill="none" stroke="#fff" stroke-width="20"/>') + up


def s_shuffle():
    # 33 x 23, thick crossing bands, one passes under (raw bbox is 82.4 x 63.3 units)
    return _scaled(_s_shuffle_raw(), 33.0 / 82.4, 23.0 / 63.3)


def s_list():
    # 28 x 19, square dots and flat lines
    x0, x1, x2 = -38.0, -22.0, 38.0
    sx, sy = 28.0 / 76.0, 19.0 / 51.0
    body = "".join(rect(x0, y - 3.5, 7, 7) + rect(x1, y - 3.5, 60, 7) for y in (-22, 0, 22))
    return _scaled(body, sx, sy)


def s_heart():
    # same heart as the icon, 28 x 24 px in the small sign frame
    return g(_heart_body(), "scale(.631)")


SMALL = dict(play=s_play, pause=s_pause, next=s_next, previous=s_prev, repeat=s_repeat,
             repeat_one=s_repeat_one, shuffle=s_shuffle, list=s_list, heart=s_heart)


# --- controls and small parts: original 0..100 field -----------------------------------------------
def play():
    return '<path d="M22 13 Q22 5 29 9 L88 45 Q95 50 88 55 L29 91 Q22 95 22 87Z"/>'


def pause():
    return rr(20, 10, 21, 80, 3.5) + rr(59, 10, 21, 80, 3.5)


def _tri(x0, x1, y0=22, y1=78):
    m = (y0 + y1) / 2
    return '<path d="M%g %g Q%g %g %g %g L%g %g Q%g %g %g %g L%g %g Q%g %g %g %gZ"/>' % (
        x0, y0 + 3, x0, y0 - 3, x0 + 5, y0, x1 - 3, m - 2.2, x1, m, x1 - 3, m + 2.2,
        x0 + 5, y1, x0, y1 + 3, x0, y1 - 3)


def next_():
    return _tri(4, 46) + _tri(44, 86) + rr(86, 21, 9, 58, 2.5)


def previous():
    return g(next_(), "translate(100 0) scale(-1 1)")


def shuffle():
    a = '<path d="M76 %g L97 %g L76 %gZ"/>'
    return ('<path d="M5 29 H22 C43 29 45 71 66 71 H78" fill="none" stroke="#fff" stroke-width="9.5"/>'
            + cut('<path d="M5 71 H22 C43 71 45 29 66 29 H78" fill="none" stroke="#fff" stroke-width="9.5"/>',
                  '<path d="M22 29 C43 29 45 71 66 71" fill="none" stroke="#000" stroke-width="18"/>', "sh")
            + a % (15, 29, 43) + a % (57, 71, 85))


def repeat():
    return ('<path d="M9 55 V46 Q9 29 26 29 H68" fill="none" stroke="#fff" stroke-width="9.5"/>'
            '<path d="M66 14 L88 29 L66 44Z"/>'
            '<path d="M91 45 V54 Q91 71 74 71 H32" fill="none" stroke="#fff" stroke-width="9.5"/>'
            '<path d="M34 56 L12 71 L34 86Z"/>')


def repeat_one():
    one = '<path d="M84 51 H93 V93 H82.5 V63 H75 V57 Q82 57 84 51Z"/>'
    return cut(repeat(), '<path d="M70 46 H99 V99 H70Z"/>', "r1") + one


def chevron():
    return line([(36, 14), (68, 50), (36, 86)], 15, "miter", "butt")


def check():
    return line([(12, 54), (38, 80), (88, 18)], 15, "miter", "butt")


def speaker(waves=0, mute=False):
    s = '<path d="M4 36 H20 L41 17 Q45 14 45 19 V81 Q45 86 41 83 L20 64 H4 Q1 64 1 61 V39 Q1 36 4 36Z"/>'
    for i in range(waves):
        s += arc(41, 50, 18 + 15 * i, -44, 44, 7)
    if mute:
        s += line([(60, 38), (84, 62)], 7.5) + line([(84, 38), (60, 62)], 7.5)
    return s


def list_():
    return "".join(circ(13, y, 6.5) + rr(28, y - 5, 64, 10, 5) for y in (22, 50, 78))


def bolt():
    return '<path d="M60 2 L22 56 H46 L38 98 L80 40 H54Z"/>'


def lyrics():
    return cut('<path d="M14 14 H86 Q94 14 94 22 V64 Q94 72 86 72 H46 L28 90 V72 H14 Q6 72 6 64 V22 Q6 14 14 14Z"/>',
               rr(20, 28, 60, 7, 3.5) + rr(20, 46, 40, 7, 3.5), "ly")


def lock_legacy():
    # small 0..100 lock used by parts symbol(): sharp corners, 2 px style shackle
    return (rr(20, 44, 60, 46, 1.5) + '<path d="M31 46 V32 Q31 12 50 12 Q69 12 69 32 V46" '
            'fill="none" stroke="#fff" stroke-width="9"/>')


def wifi_bars(n):
    """Network strength 1 to 3."""
    return lambda: circ(50, 82, 9) + "".join(arc(50, 82, r, -135, -45, 10.5, "butt") for r in (27, 48, 69)[:n])


def sun(ray):
    return lambda: circ(50, 50, 20) + "".join(
        line([(50 + (30 + ray / 3) * math.cos(a), 50 + (30 + ray / 3) * math.sin(a)),
              (50 + (34 + ray) * math.cos(a), 50 + (34 + ray) * math.sin(a))], 8)
        for a in (i * math.pi / 4 for i in range(8)))


def back():
    return line([(66, 12), (32, 50), (66, 88)], 15, "miter", "butt")


def grip():
    return "".join(rr(8, y, 84, 8, 4) for y in (26, 46, 66))


def erase():
    """Rounded arrow with a cross, for the delete key."""
    return cut('<path d="M32 20 H90 Q98 20 98 28 V72 Q98 80 90 80 H32 L4 52 Q2 50 4 48Z"/>',
               '<path d="M47 37 L73 63 M73 37 L47 63" stroke="#000" stroke-width="8" stroke-linecap="round"/>', "er")


def shift_key():
    return '<path d="M50 10 L90 52 H68 V84 H32 V52 H10Z" fill="none" stroke="#fff" stroke-width="8" stroke-linejoin="round"/>'


def warning():
    """Warning triangle with the exclamation mark cut out (UI3 7.3 #5)."""
    body = ('<path d="M46.5 10 Q50 4 53.5 10 L93 79 Q97.5 87 88 87 H12 Q2.5 87 7 79Z"/>')
    holes = rr(46.2, 31, 7.6, 27, 3.8) + circ(50, 73.2, 4.5)
    return cut(body, holes, "warn")


def magnifier():
    return ('<circle cx="42" cy="41" r="26.5" fill="none" stroke="#fff" stroke-width="9"/>'
            + line([(66, 65), (84, 83)], 14) + line([(60, 59), (66, 65)], 7, cap="butt")
            + arc(42, 41, 15.5, 190, 262, 4.5))


# --- UI3 round 1/2 signs on the 0..100 field (same shapes as the UI3 scratch recipe) ----------------
def hp():
    """Headphones: head band and two ear cups."""
    return arc(50, 56, 34, -180, 0, 9, "butt") + rr(10, 54, 20, 34, 7) + rr(70, 54, 20, 34, 7)


def home():
    """House: roof, walls with a door cut, chimney-less."""
    return '<path d="M50 10 L94 50 H82 V88 Q82 91 79 91 H60 V62 H40 V91 H21 Q18 91 18 88 V50 H6Z"/>'


def gain():
    """Gain dial: arc and pointer."""
    return arc(50, 54, 34, -215, 35, 9, "round") + line([(50, 54), (70, 32)], 9, "round", "round")


def arrow():
    """Slider knob arrow pointing right."""
    return '<path d="M8 38 H54 V16 L94 50 L54 84 V62 H8Z"/>'


def lock_tile():
    """Old 0..100 lock used by the lock tile and the 16 px lock sign."""
    return (rr(20, 44, 60, 46, 7)
            + '<path d="M31 46 V32 Q31 12 50 12 Q69 12 69 32 V46" fill="none" stroke="#fff" stroke-width="10"/>')


def bluetooth_tile():
    return ('<path d="M26 29 L72 69 L49 90 V10 L72 31 L26 71" fill="none" stroke="#fff" '
            'stroke-width="8.5" stroke-linejoin="miter" stroke-miterlimit="8" stroke-linecap="butt"/>')


def wifi_tile():
    return circ(50, 80, 8.5) + "".join(arc(50, 80, r, -135, -45, 9.5, "butt") for r in (24, 42, 60))


def equalizer_tile():
    s = ""
    for x, y in ((15, 62), (38.3, 36), (61.7, 56), (85, 29)):
        s += cut(rr(x - 2.8, 8, 5.6, 84, 2.8), rr(x - 12, y - 12, 24, 24, 4), "e%d" % x)
        s += cut(rr(x - 9.8, y - 8.5, 19.6, 17, 3.5), rr(x - 9.8, y - 1.4, 19.6, 2.8, 0), "k%d" % x)
    return s


def sleep_tile():
    moon = '<path d="M47 9 C22 14 8 36 14 58 C20 81 44 94 66 86 C74 83 81 78 85 71 C62 77 41 63 38.5 41 C37 28 40 17 47 9Z"/>'
    z1 = '<path d="M58 15 H84 V21.5 L69 41 H84.6 V48.5 H57 V42 L72.4 22.5 H58Z"/>'
    return moon + z1


def usb_tile():
    shell = cut(rr(32, 4, 36, 33, 2.5), rr(40, 13, 7.5, 10, 1) + rr(52.5, 13, 7.5, 10, 1)
                + '<rect x="28" y="33.5" width="44" height="3.5"/>', "usb")
    return (shell + '<path d="M25 41 Q25 37 29 37 H71 Q75 37 75 41 V61 Q75 72 64 74 L60 75 V80 H40 V75 L36 74 Q25 72 25 61Z"/>'
            + rr(42.5, 83, 15, 5, 1.5) + rr(45.5, 86, 9, 14, 1))


TILE_SIGNS = dict(hp=hp, home=home, gain=gain, arrow=arrow, lock=lock_tile,
                  bluetooth=bluetooth_tile, wifi=wifi_tile, equalizer=equalizer_tile,
                  sleep=sleep_tile, usb=usb_tile)


CONTROLS = dict(play=play, pause=pause, next=next_, previous=previous, shuffle=shuffle, repeat=repeat,
                repeat_one=repeat_one, heart=favourites, chevron=chevron, check=check, list=list_,
                lyrics=lyrics, bolt=bolt, bluetooth=bluetooth, wifi=wifi,
                speaker_mute=lambda: speaker(0, True), speaker_0=speaker,
                speaker_1=lambda: speaker(1), speaker_2=lambda: speaker(2), speaker_3=lambda: speaker(3),
                lock=lock_legacy, wifi_1=wifi_bars(1), wifi_2=wifi_bars(2), wifi_3=wifi_bars(3),
                sun_small=sun(2), sun_big=sun(12), back=back, grip=grip, erase=erase, shift_key=shift_key,
                magnifier=magnifier, warning=warning)


# Signs of the title bar on a field of 16 x 16 screen pixels: sharp, full pixel sizes.
STATUS = dict(
    play='<path d="M1.5 1.5 L14.5 8 L1.5 14.5Z"/>',
    pause='<rect x="2" y="1.5" width="4.5" height="13"/><rect x="9.5" y="1.5" width="4.5" height="13"/>',
    bluetooth='<path d="M4.5 4.8 L11.5 11.2 L8 13.65 V2.35 L11.5 4.8 L4.5 11.2" fill="none" stroke="#fff" '
              'stroke-width="1.8" stroke-linejoin="miter" stroke-linecap="butt" stroke-miterlimit="8"/>',
    wifi='<circle cx="8" cy="12.3" r="1.7"/><path d="M4.1 9.1 A5.5 5.5 0 0 1 11.9 9.1 M1.5 6.3 A9.2 9.2 0 0 1 14.5 6.3" '
         'fill="none" stroke="#fff" stroke-width="2" stroke-linecap="butt"/>',
    bolt='<path d="M9.5 1 L3.4 8.3 H7.2 L6.1 15 L12.6 7.2 H8.6Z"/>')


def status_svg(name):
    return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="#fff">%s</svg>' % STATUS[name]


def svg(body, pad=0):
    """pad widens the field so strokes past 0..100 are kept."""
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="%g %g %g %g" fill="#fff">%s</svg>'
            % (-pad, -pad, 100 + 2 * pad, 100 + 2 * pad, body))


def svg_centered(body, pad=15):
    """Centered viewBox for the r-icons frame (-50..50 plus stroke room)."""
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="%g %g %g %g" fill="#fff">%s</svg>'
            % (-50 - pad, -50 - pad, 100 + 2 * pad, 100 + 2 * pad, body))
