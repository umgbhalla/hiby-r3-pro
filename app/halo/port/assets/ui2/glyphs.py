"""Glyphs for make_art.py, drawn from scratch as SVG on a 100 x 100 field.

Every shape here is original geometry written for this project. Nothing is taken, traced or
converted from an icon set or from a device. White is ink, black in a <mask> is a cut.
"bluetooth" draws the well known rune, which is a trademark of the Bluetooth SIG: use it only to
mean Bluetooth. Plain words for the rest: no logos.
"""
import math


def cut(body, holes, ident="m"):
    """Ink 'body' with 'holes' removed."""
    return ('<mask id="%s" maskUnits="userSpaceOnUse" x="-20" y="-20" width="140" height="140">'
            '<rect x="-20" y="-20" width="140" height="140" fill="#fff"/>'
            '<g fill="#000" stroke="none">%s</g></mask><g mask="url(#%s)">%s</g>'
            % (ident, holes, ident, body))


def line(pts, w, join="round", cap="round", close=False):
    d = "M" + " L".join("%g %g" % p for p in pts) + ("Z" if close else "")
    return ('<path d="%s" fill="none" stroke="#fff" stroke-width="%g" stroke-linejoin="%s" '
            'stroke-linecap="%s"/>' % (d, w, join, cap))


def arc(cx, cy, r, a0, a1, w, cap="round"):
    """Arc from a0 to a1 degrees, clockwise on screen, 0 = right."""
    x0, y0 = cx + r * math.cos(math.radians(a0)), cy + r * math.sin(math.radians(a0))
    x1, y1 = cx + r * math.cos(math.radians(a1)), cy + r * math.sin(math.radians(a1))
    big = 1 if (a1 - a0) % 360 > 180 else 0
    return ('<path d="M%.3f %.3f A%g %g 0 %d 1 %.3f %.3f" fill="none" stroke="#fff" '
            'stroke-width="%g" stroke-linecap="%s"/>' % (x0, y0, r, r, big, x1, y1, w, cap))


def rr(x, y, w, h, r, extra=""):
    return '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" %s/>' % (x, y, w, h, r, extra)


def circ(x, y, r):
    return '<circle cx="%g" cy="%g" r="%g"/>' % (x, y, r)


def ell(x, y, rx, ry, rot):
    return '<ellipse cx="%g" cy="%g" rx="%g" ry="%g" transform="rotate(%g %g %g)"/>' % (x, y, rx, ry, rot, x, y)


def g(body, tr):
    return '<g transform="%s">%s</g>' % (tr, body)


def music():
    # two notes joined by a double beam
    return ('<path d="M33 21 L83 9 V21 L33 33Z"/><path d="M33 39 L83 27 V35 L33 47Z"/>'
            '<path d="M33 24 H39.5 V79 H33Z"/><path d="M76.5 12 H83 V68 H76.5Z"/>'
            + ell(27, 79, 13.5, 10, -20) + ell(70.5, 68, 13.5, 10, -20))


def songs():
    # one note with a curled flag
    return ('<path d="M47 8 H54 V76 H47Z"/>'
            '<path d="M53 8 C54 24 62 29 70 36 C80 45 80 57 72 68 C74 55 71 48 53 42Z"/>'
            + ell(40, 77, 15.5, 11.5, -20))


def artists():
    # stage microphone, leaning
    head = circ(50, 20, 18.5)
    grid = "".join('<path d="M%g %g L%g %g" stroke="#000" stroke-width="2.6"/>' % p for p in
                   ((33, 12, 67, 12), (30, 21, 70, 21), (41, 2, 41, 34), (50, 0, 50, 34), (59, 2, 59, 34)))
    body = (head and cut(head, grid, "mic")) + rr(34.5, 37.5, 31, 7, 2.5) + \
        '<path d="M37 48 H63 L57.5 93 Q57 99 50 99 Q43 99 42.5 93Z"/>'
    hole = rr(46.8, 56, 6.4, 13, 3)
    return g(cut(body, hole, "micb"), "rotate(42 50 50) translate(50 50) scale(.96) translate(-50 -52)")


def albums():
    # sleeve with a record sliding out
    disc = cut(circ(63, 50, 31.5),
               '<rect x="0" y="0" width="70" height="100"/>'
               '<circle cx="63" cy="50" r="22" fill="none" stroke="#000" stroke-width="3"/>', "rec")
    note = ('<path d="M31 35 L52 30.5 V39 L36 42.5 V65 H31Z"/><path d="M47 32 H52 V60 H47Z"/>'
            + ell(28, 65, 8, 6, -18) + ell(44, 60.5, 8, 6, -18))
    return disc + cut(rr(5, 18, 62, 64, 4), note, "slv")


def playlists():
    # text lines with a note in front
    return (rr(10, 18, 56, 9, 4.5) + rr(10, 38, 56, 9, 4.5) + rr(10, 58, 31, 9, 4.5)
            + '<path d="M73 34 H79.5 V78 H73Z"/>'
            '<path d="M79 34 C80 45 91 47 93 60 C88 54 84 53 79 52Z"/>' + ell(67.5, 78.5, 12.5, 9.5, -20))


def queue():
    # cards waiting behind the one that plays
    tri = '<path d="M41 51 Q41 48 43.6 49.4 L62.5 60.6 Q65 62 62.5 63.4 L43.6 74.6 Q41 76 41 73Z"/>'
    return rr(28, 10, 44, 8, 4) + rr(19, 24, 62, 9, 4.5) + cut(rr(9, 39, 82, 46, 7), tri, "q")


def albumartists():
    # two people, one behind the other
    back = circ(70, 31, 13) + '<path d="M70 48 C86 48 94 58 94 74 Q94 79 89 79 H55Z"/>'
    front_cut = ('<circle cx="39" cy="32" r="20.5"/>'
                 '<path d="M39 48 C60 48 70 60 70 77 V90 H0 V77 C0 60 18 48 39 48Z"/>')
    front = circ(39, 32, 16.5) + '<path d="M39 52.5 C57 52.5 66 63 66 79 Q66 85 60 85 H18 Q12 85 12 79 C12 63 21 52.5 39 52.5Z"/>'
    return cut(back, front_cut, "ppl") + front


def search():
    return ('<circle cx="42" cy="41" r="26.5" fill="none" stroke="#fff" stroke-width="9"/>'
            + line([(66, 65), (84, 83)], 14) + line([(60, 59), (66, 65)], 7, cap="butt")
            + arc(42, 41, 15.5, 190, 262, 4.5))


def folders():
    return ('<path d="M10 25 Q10 19 16 19 H37 Q40 19 42 21.4 L47 27 H82 Q88 27 88 33 V38 H10Z"/>'
            '<path d="M7.6 42.5 H92.4 Q95 42.5 94.6 45.5 L89.6 76 Q88.8 81 83.8 81 H16.2 Q11.2 81 10.4 76 L5.4 45.5 Q5 42.5 7.6 42.5Z"/>')


def genres():
    # acoustic guitar, leaning
    body = ('<path d="M50 41 C60 39 67 43 66.5 51 C66.2 57 65.5 58.5 69 64 C76 75 71 98 50 98 '
            'C29 98 24 75 31 64 C34.5 58.5 33.8 57 33.5 51 C33 43 40 39 50 41Z"/>')
    holes = circ(50, 62, 7.2) + rr(39, 82, 22, 4.4, 2.2)
    neck = rr(46.3, 2, 7.4, 44, 1) + '<path d="M43 -14 Q50 -18 57 -14 L55 3 H45Z"/>'
    pegs = "".join(circ(x, y, 2.3) for x in (40.6, 59.4) for y in (-10.5, -3.5))
    return g(cut(body, holes, "gtr") + neck + pegs, "translate(50 50) rotate(38) scale(.86) translate(-50 -43)")


def favourites():
    return ('<path d="M50 86 C45 80 12 58 12 35 C12 22 21.5 13 32.5 13 C40.5 13 46.8 17.4 50 24 '
            'C53.2 17.4 59.5 13 67.5 13 C78.5 13 88 22 88 35 C88 58 55 80 50 86Z"/>')


def recently():
    # clock with a hand that runs back
    return (arc(53, 51, 34, -165, 148, 8, "butt")
            + '<path d="M4.5 42 L36 42 L20.2 62Z"/>'
            + line([(53, 30), (53, 53), (68, 62)], 7.5))


def gear(n=8, ro=42, ri=32, hole=13.5, cx=50, cy=50, top=.34, bot=.60):
    p = []
    st = 2 * math.pi / n
    for i in range(n):
        a = i * st - math.pi / 2
        for r, k in ((ri, -bot / 2), (ro, -top / 2), (ro, top / 2), (ri, bot / 2)):
            p.append((cx + r * math.cos(a + k * st), cy + r * math.sin(a + k * st)))
    d = "M" + " L".join("%.3f %.3f" % q for q in p) + "Z"
    return ('<path d="%s" stroke="#fff" stroke-width="3.5" stroke-linejoin="round"/>' % d, hole)


def settings():
    b, h = gear()
    ring = '<circle cx="50" cy="50" r="24" fill="none" stroke="#000" stroke-width="3"/>'
    return cut(b + circ(50, 50, 33), circ(50, 50, h) + ring, "gr")


def equalizer():
    s = ""
    for x, y in ((15, 62), (38.3, 36), (61.7, 56), (85, 29)):
        s += cut(rr(x - 2.8, 8, 5.6, 84, 2.8), rr(x - 12, y - 12, 24, 24, 4), "e%d" % x)
        s += cut(rr(x - 9.8, y - 8.5, 19.6, 17, 3.5), rr(x - 9.8, y - 1.4, 19.6, 2.8, 0), "k%d" % x)
    return s


def diagnostics():
    return line([(6, 54), (25, 54), (33, 40), (42, 84), (55, 14), (65, 64), (71, 54), (94, 54)], 8)


def storage():
    # small memory card
    body = '<path d="M29 9 H65 Q68 9 70 11 L78 19.5 Q80 21.5 80 24.5 V38 L75 43 V52 L80 57 V85 Q80 91 74 91 H29 Q23 91 23 85 V15 Q23 9 29 9Z"/>'
    pins = "".join(rr(x, 16, 5.6, 15, 1.6) for x in (31.5, 41, 50.5, 60))
    label = rr(33, 60, 37, 21, 3)
    return cut(body, pins + label, "sd")


def sleep():
    moon = '<path d="M47 9 C22 14 8 36 14 58 C20 81 44 94 66 86 C74 83 81 78 85 71 C62 77 41 63 38.5 41 C37 28 40 17 47 9Z"/>'
    z1 = '<path d="M58 15 H84 V21.5 L69 41 H84.6 V48.5 H57 V42 L72.4 22.5 H58Z"/>'
    return moon + z1


def about():
    return circ(49, 20, 10) + '<path d="M34 39 H58.5 V79 H67 V88.5 H33 V79 H42 V48.5 H34Z"/>'


def nowplaying():
    # play sign over a progress line
    return ('<path d="M31 14 Q31 7.6 36.6 10.8 L75 32.8 Q80 36 75 39.2 L36.6 61.2 Q31 64.4 31 58Z"/>'
            + cut(rr(8, 79, 84, 7, 3.5), circ(56, 82.5, 13), "np") + circ(56, 82.5, 9.5))


def bluetooth():
    return ('<path d="M26 29 L72 69 L49 90 V10 L72 31 L26 71" fill="none" stroke="#fff" '
            'stroke-width="8.5" stroke-linejoin="miter" stroke-miterlimit="8" stroke-linecap="butt"/>')


def wifi():
    return circ(50, 80, 8.5) + "".join(arc(50, 80, r, -135, -45, 9.5, "butt") for r in (24, 42, 60))


def usb():
    # plug with its cable
    shell = cut(rr(32, 4, 36, 33, 2.5), rr(40, 13, 7.5, 10, 1) + rr(52.5, 13, 7.5, 10, 1)
                + '<rect x="28" y="33.5" width="44" height="3.5"/>', "usb")
    return (shell + '<path d="M25 41 Q25 37 29 37 H71 Q75 37 75 41 V61 Q75 72 64 74 L60 75 V80 H40 V75 L36 74 Q25 72 25 61Z"/>'
            + rr(42.5, 83, 15, 5, 1.5) + rr(45.5, 86, 9, 14, 1))


# --- controls -----------------------------------------------------------------------------------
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


ICONS = dict(music=music, artists=artists, albums=albums, songs=songs, playlists=playlists, search=search,
             folders=folders, genres=genres, album_artists=albumartists, favourites=favourites,
             recently=recently, queue=queue, settings=settings, equalizer=equalizer,
             diagnostics=diagnostics, storage=storage, sleep=sleep, about=about, now_playing=nowplaying,
             bluetooth=bluetooth, wifi=wifi, usb=usb)
CONTROLS = dict(play=play, pause=pause, next=next_, previous=previous, shuffle=shuffle, repeat=repeat,
                repeat_one=repeat_one, heart=favourites, chevron=chevron, check=check, list=list_,
                lyrics=lyrics, bolt=bolt, bluetooth=bluetooth, wifi=wifi,
                speaker_mute=lambda: speaker(0, True), speaker_0=speaker,
                speaker_1=lambda: speaker(1), speaker_2=lambda: speaker(2), speaker_3=lambda: speaker(3))


def lock():
    return (rr(20, 44, 60, 46, 7) + '<path d="M31 46 V32 Q31 12 50 12 Q69 12 69 32 V46" fill="none" stroke="#fff" stroke-width="10"/>')


def wifi_bars(n):
    """Network strength 1 to 3."""
    return lambda: circ(50, 82, 9) + "".join(arc(50, 82, r, -135, -45, 10.5, "butt") for r in (27, 48, 69)[:n])


def sun(ray):
    return lambda: circ(50, 50, 20) + "".join(
        line([(50 + (30 + ray / 3) * math.cos(a), 50 + (30 + ray / 3) * math.sin(a)), (50 + (34 + ray) * math.cos(a), 50 + (34 + ray) * math.sin(a))], 8)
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


CONTROLS.update(lock=lock, wifi_1=wifi_bars(1), wifi_2=wifi_bars(2), wifi_3=wifi_bars(3), sun_small=sun(2), sun_big=sun(12),
                back=back, grip=grip, erase=erase, shift_key=shift_key, magnifier=search)

# Signs of the title bar on a field of 16 x 16 screen pixels: every stroke is a full 2 px wide.
STATUS = dict(
    play='<path d="M3.4 2.6 Q3.4 1.4 4.5 2 L12.9 7 Q13.8 7.6 12.9 8.2 L4.5 13.2 Q3.4 13.8 3.4 12.6Z"/>',
    pause='<rect x="4" y="2" width="3" height="11" rx=".6"/><rect x="9" y="2" width="3" height="11" rx=".6"/>',
    bluetooth='<path d="M3.9 4.6 L11.5 10.6 L8 13.5 V1.9 L11.5 4.8 L3.9 10.8" fill="none" stroke="#fff" stroke-width="1.9" stroke-linejoin="miter" stroke-miterlimit="6"/>',
    wifi='<circle cx="8" cy="12.3" r="1.7"/><path d="M4.1 9.1 A5.5 5.5 0 0 1 11.9 9.1 M1.5 6.3 A9.2 9.2 0 0 1 14.5 6.3" fill="none" stroke="#fff" stroke-width="2"/>',
    bolt='<path d="M9.6 1 L3.4 8.8 H7.2 L6 14.4 L12.6 6.4 H8.6Z"/>')


def status_svg(name):
    return '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="#fff">%s</svg>' % STATUS[name]


def svg(body, pad=0):
    """pad widens the field so strokes past 0..100 are kept."""
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="%g %g %g %g" fill="#fff">%s</svg>'
            % (-pad, -pad, 100 + 2 * pad, 100 + 2 * pad, body))
