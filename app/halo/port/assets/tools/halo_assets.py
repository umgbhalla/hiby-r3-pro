"""Halo asset compiler (adapted for HiBy R3 Pro 360x480 port).

Based on PopkaStudio tools/halo_assets.py (read-only source), adapted to:
  - run hermetically from app/halo/port/assets (no writes into PopkaStudio, no downloads);
  - read halo.conf manifest and write halo_assets.h/.cpp into --out;
  - write previews to a temp/--previews directory instead of PopkaStudio/build;
  - bake equal-width digit cells with "+tnum" (Pillow/FreeType without RAQM has no
    OpenType feature access, so digit advances are normalised to the widest digit and
    each digit mask is centred in that cell);
  - emit 16-byte HaloFont aliases via `alias NAME TARGET` (no duplicate glyph data).

Formats (Halo.h):
  mask  = 4-bit alpha, row-major, stride (w+1)/2 bytes, high nibble = left pixel, plus
          per-row ext [first,last] non-zero columns (empty [1,0]).
  font  = HaloFont {size,line,ascent,count,codes,glyphs}; codes sorted ascending.
  image = premultiplied RGB565 + 4-bit alpha; HALO_PX_LE=1 writes memory-order RGB565
          matching board.h HALO_PX(c) ((uint16_t)c) (HiBy XRGB8888 port).
"""
import argparse
import os
import re
import shlex
import sys
import tempfile

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

FONTS = "fonts"
SKETCH = "."
FONT_META = {}

SETS = {
    "digits": "0123456789",
    "latin": "".join(chr(c) for c in range(0x20, 0x7F)),
    "latin1": "".join(chr(c) for c in range(0xA0, 0x100)),
    "latinext": "".join(chr(c) for c in range(0x100, 0x180)),
    "cyrillic": "".join(chr(c) for c in range(0x410, 0x450)) + "Ёё",
    "punct": " .,:;!?-–—+−%°«»…·/()",
    "symbols": "’‘“”–—…•·€£¥©®™°±×÷←→↑↓",
}


def q4(a):
    """0..255 -> 0..15 with rounding."""
    return np.clip((a.astype(np.int32) * 15 + 127) // 255, 0, 15).astype(np.uint8)


def nibbles(a4):
    """Rows 0..15 -> (w+1)/2 bytes, left pixel in the high nibble."""
    h, w = a4.shape
    pad = np.zeros((h, w + (w & 1)), np.uint8)
    pad[:, :w] = a4
    return (pad[:, 0::2] << 4) | pad[:, 1::2]


def pack4(a4):
    """nibbles() flat list + per-row ext [first,last] non-zero column."""
    bits = nibbles(a4)
    ext = []
    for row in a4:
        nz = np.nonzero(row)[0]
        ext += [min(int(nz[0]), 254), int(nz[-1]) if nz[-1] < 255 else 255] if len(nz) else [1, 0]
    return bits.flatten().tolist(), ext


def render_glyph(font, ch):
    x0, y0, x1, y1 = font.getbbox(ch, anchor="ls")
    w, h = max(1, x1 - x0), max(1, y1 - y0)
    img = Image.new("L", (w, h), 0)
    ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
    return np.array(img), x0, y0


def hinted_face(path, size):
    """Full autohinting puts vertical strokes on whole pixels too. Pillow only snaps heights, which leaves every stem
    with grey sides. None without freetype-py: glyphs then come from Pillow as before."""
    try:
        import freetype as ft
    except ImportError:
        print("halo_assets: freetype-py missing, text will be softer", file=sys.stderr)
        return None
    face = ft.Face(path)
    face.set_pixel_sizes(0, size)
    return face


def render_hinted(face, ch):
    import freetype as ft
    face.load_char(ch, ft.FT_LOAD_RENDER | ft.FT_LOAD_FORCE_AUTOHINT | ft.FT_LOAD_TARGET_NORMAL)
    g = face.glyph
    b = g.bitmap
    a = np.array(b.buffer, np.uint8).reshape(b.rows, b.pitch)[:, :b.width] if b.rows and b.width else np.zeros((1, 1), np.uint8)
    return a, g.bitmap_left, -g.bitmap_top, int(round(g.advance.x / 64))


def trim(a):
    """Trim empty mask borders: (mask, x shift, y shift)."""
    ys, xs = np.nonzero(a)
    if not len(ys):
        return np.zeros((1, 1), np.uint8), 0, 0
    return a[ys.min():ys.max() + 1, xs.min():xs.max() + 1], int(xs.min()), int(ys.min())


class Out:
    def __init__(self):
        self.h, self.c = [], []

    def arr(self, ctype, name, data, per_line=24):
        lines = []
        for i in range(0, len(data), per_line):
            lines.append("  " + ", ".join(str(v) for v in data[i:i + per_line]) + ",")
        self.c.append(f"static const {ctype} {name}[] = {{\n" + "\n".join(lines) + "\n};")


def font_path(name):
    path = os.path.join(FONTS, name)
    if not os.path.exists(path):
        sys.exit(f"missing font {name} under {FONTS} (generator is offline; copy OFL fonts there)")
    return path


def set_axes(font, size, spec):
    try:
        axes = font.get_variation_axes()
    except Exception:
        return
    want = {"opsz": size}
    for part in filter(None, spec.split(",")):
        k, v = part.split("=")
        want[k.strip()] = float(v)
    vals = []
    for a in axes:
        name = a["name"].decode() if isinstance(a["name"], bytes) else a["name"]
        tags = {"opsz": "Optical Size", "wdth": "Width", "wght": "Weight", "ROND": "Roundness", "slnt": "Slant"}
        tag = next((t for t, n in tags.items() if n == name), None)
        v = want.get(tag, a["default"])
        vals.append(min(max(v, a["minimum"]), a["maximum"]))
    font.set_variation_by_axes(vals)


def glow(a, sd1, sd2):
    pad = int(np.ceil(3 * sd2))
    im = Image.fromarray(np.pad(a, pad))
    b1 = np.asarray(im.filter(ImageFilter.GaussianBlur(sd1)), np.float32) / 255
    b2 = np.asarray(im.filter(ImageFilter.GaussianBlur(sd2)), np.float32) / 255
    g = 1 - (1 - b2) * (1 - b1) ** 2
    return np.clip(np.round(g * 255), 0, 255).astype(np.uint8), pad


def long_shadow(a, n, power):
    h, w = a.shape
    src = a.astype(np.float32) / 255
    acc = np.zeros((h + n, w + n), np.float32)
    for d in range(1, n + 1):
        sl = acc[d:d + h, d:d + w]
        np.maximum(sl, src * (1 - (d / n) ** power), out=sl)
    return np.clip(np.round(acc * 255), 0, 255).astype(np.uint8)


BAYER4 = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], np.float32) / 16 - 15 / 32


def dither(a):
    h, w = a.shape
    b = np.tile(BAYER4, ((h + 3) // 4, (w + 3) // 4))[:h, :w]
    soft = (a > 0) & (a < 255)
    out = a.astype(np.float32) + b * (255 / 15) * soft
    return np.clip(np.round(out), 0, 255).astype(np.uint8)


def font_cmap(path):
    try:
        from fontTools.ttLib import TTFont
        return set(TTFont(path).getBestCmap())
    except Exception:
        return None


def cap_height(font):
    return -font.getbbox("H", anchor="ls")[1]


def fallback_font(spec, main):
    file, _, weight = spec.partition(":")
    path = font_path(file)
    probe = ImageFont.truetype(path, 100)
    size = max(1, round(100 * cap_height(main) / max(1, cap_height(probe))))
    fb = ImageFont.truetype(path, size)
    if weight:
        try:
            fb.set_variation_by_axes([float(weight) if a.get("name") in (b"Weight", "Weight") else a["default"]
                                      for a in fb.get_variation_axes()])
            size = max(1, round(size * cap_height(main) / max(1, cap_height(fb))))
            fb = ImageFont.truetype(path, size)
            fb.set_variation_by_axes([float(weight) if a.get("name") in (b"Weight", "Weight") else a["default"]
                                      for a in fb.get_variation_axes()])
        except OSError:
            pass
    return fb


def do_font(out, name, path, size, chars, preview, axes="", fx="", alt="", tnum=False):
    font = ImageFont.truetype(path, size)
    set_axes(font, size, axes)
    face = None if axes or fx else hinted_face(path, size)
    spare = fallback_font(alt, font) if alt else None
    has = font_cmap(path) if alt else None
    spare_has = font_cmap(fallback_font.path) if alt else None
    ascent, descent = font.getmetrics()
    line = ascent + descent
    codes = sorted(set(ord(c) for c in chars))
    bits, ext, glyphs, missing = [], [], [], []
    sheet = []
    for cp in codes:
        ch = chr(cp)
        f = font
        if ch != " " and (not font.getmask(ch).getbbox() or (has is not None and cp not in has)):
            if spare is not None and spare.getmask(ch).getbbox() and (spare_has is None or cp in spare_has):
                f = spare
            else:
                missing.append(ch)
                continue
        adv = None
        if face is not None and f is font:
            a, x0, y0, adv = render_hinted(face, ch)
        else:
            a, x0, y0 = render_glyph(f, ch)
        a, tx, ty = trim(a)
        if fx.startswith("glow=") and a.any():
            sd1, sd2 = (float(v) for v in fx[5:].split(":"))
            a, pad = glow(a, sd1, sd2)
            a, tx2, ty2 = trim(dither(a))
            tx, ty = tx - pad + tx2, ty - pad + ty2
        elif fx.startswith("shadow=") and a.any():
            n, power = fx[7:].split(":")
            a, tx2, ty2 = trim(dither(long_shadow(a, int(n), float(power))))
            tx, ty = tx + tx2, ty + ty2
        a4 = q4(a)
        b, e = pack4(a4)
        if adv is None:
            adv = int(round(f.getlength(ch)))
        glyphs.append([cp, a4.shape[1], a4.shape[0], x0 + tx, ascent + y0 + ty, adv, len(bits), len(ext)])
        bits += b
        ext += e
        sheet.append(a)
    if tnum:
        didx = [i for i, g in enumerate(glyphs) if 0x30 <= g[0] <= 0x39]
        if didx:
            cell = max(glyphs[i][5] for i in didx)
            for i in didx:
                g = glyphs[i]
                g[3] += (cell - g[5]) // 2
                g[5] = cell
    out.arr("uint8_t", f"{name}_bits", bits)
    out.arr("uint8_t", f"{name}_ext", ext)
    out.c.append(f"static const uint32_t {name}_codes[] = {{{', '.join(str(g[0]) for g in glyphs)}}};")
    rows = [f"  {{{g[1]}, {g[2]}, {g[3]}, {g[4]}, {g[5]}, {name}_bits + {g[6]}, {name}_ext + {g[7]}}},"
            for g in glyphs]
    out.c.append(f"static const HaloMask {name}_glyphs[] = {{\n" + "\n".join(rows) + "\n};")
    out.c.append(f"const HaloFont {name} = {{{size}, {line}, {ascent}, {len(glyphs)}, {name}_codes, {name}_glyphs}};")
    out.h.append(f"extern const HaloFont {name};  // {os.path.basename(path)} {size} px, {len(glyphs)} glyphs, "
                 f"line {line}, ascent {ascent}")
    FONT_META[name] = (size, line, ascent, len(glyphs), f"{name}_codes", f"{name}_glyphs")
    if missing:
        print(f"  {name}: glyphs not in the font (skipped): {''.join(missing)}")
    W = sum(a.shape[1] + 4 for a in sheet) + 4
    H = max((a.shape[0] for a in sheet), default=1) + 8
    im = Image.new("L", (min(W, 4000), H), 0)
    x = 4
    for a in sheet:
        if x + a.shape[1] > im.width:
            break
        im.paste(Image.fromarray(a), (x, 4))
        x += a.shape[1] + 4
    im.save(os.path.join(preview, f"font_{name}.png"))
    return len(bits) + len(ext) + len(glyphs) * 20


def do_alias(out, name, target):
    if target not in FONT_META:
        sys.exit(f"alias {name}: unknown target font {target}")
    size, line, ascent, count, codes, glyphs = FONT_META[target]
    out.c.append(f"const HaloFont {name} = {{{size}, {line}, {ascent}, {count}, {codes}, {glyphs}}};")
    out.h.append(f"extern const HaloFont {name};  // alias of {target}")
    FONT_META[name] = FONT_META[target]
    return 16


def mask_out(out, name, a, preview, note):
    a, _, _ = trim(a)
    a4 = q4(a)
    b, e = pack4(a4)
    out.arr("uint8_t", f"{name}_bits", b)
    out.arr("uint8_t", f"{name}_ext", e)
    out.c.append(f"const HaloMask {name} = {{{a4.shape[1]}, {a4.shape[0]}, 0, 0, {a4.shape[1]}, {name}_bits, {name}_ext}};")
    out.h.append(f"extern const HaloMask {name};  // {note}, {a4.shape[1]}x{a4.shape[0]}")
    Image.fromarray(a).save(os.path.join(preview, f"mask_{name}.png"))
    return len(b) + len(e)


def do_icon(out, name, path, size, code, preview):
    font = ImageFont.truetype(path, size)
    a, _, _ = render_glyph(font, chr(code))
    if not a.any():
        sys.exit(f"{name}: no icon {hex(code)} in {os.path.basename(path)}")
    return mask_out(out, name, a, preview, f"{os.path.basename(path)} {hex(code)} {size} px")


def load_png(path, width):
    im = Image.open(path).convert("RGBA")
    if width:
        im = im.resize((width, max(1, round(im.height * width / im.width))), Image.LANCZOS)
    return np.array(im)


def pack565(r, g, b):
    return (r << 11) | (g << 5) | b


def swap565(px):
    return ((px & 0xFF) << 8) | (px >> 8)


def do_image(out, name, path, width, preview):
    rgba = load_png(path, width)
    a = rgba[:, :, 3]
    ys, xs = np.nonzero(a)
    rgba = rgba[ys.min():ys.max() + 1, xs.min():xs.max() + 1]
    a = rgba[:, :, 3].astype(np.float32) / 255
    rgb = rgba[:, :, :3].astype(np.float32) * a[:, :, None]
    r = np.clip(np.round(rgb[:, :, 0] * 31 / 255), 0, 31).astype(np.uint16)
    g = np.clip(np.round(rgb[:, :, 1] * 63 / 255), 0, 63).astype(np.uint16)
    b = np.clip(np.round(rgb[:, :, 2] * 31 / 255), 0, 31).astype(np.uint16)
    px = pack565(r, g, b)
    if not os.environ.get("HALO_PX_LE"):
        px = swap565(px)
    a4 = q4(rgba[:, :, 3])
    px[a4 == 0] = 0
    bits, ext = pack4(a4)
    h, w = a4.shape
    out.arr("uint16_t", f"{name}_px", px.flatten().tolist(), 16)
    out.arr("uint8_t", f"{name}_alpha", bits)
    out.arr("uint8_t", f"{name}_ext", ext)
    out.c.append(f"const HaloImage {name} = {{{w}, {h}, {name}_px, {name}_alpha, {name}_ext}};")
    out.h.append(f"extern const HaloImage {name};  // {os.path.basename(path)}, {w}x{h}")
    Image.fromarray(rgba).save(os.path.join(preview, f"image_{name}.png"))
    return w * h * 2 + len(bits) + len(ext)


def do_line(out, sketch, raw, preview):
    p = shlex.split(raw, comments=True)
    if not p:
        return None
    kind, name = p[0], p[1]
    if kind == "font":
        chars, axes, fx, alt, tnum = "", "", "", "", False
        for s in p[4:]:
            if s.startswith("@"):
                axes = s[1:]
            elif s == "+tnum":
                tnum = True
            elif re.fullmatch(r"\+(glow|shadow)=[\d.:]+", s):
                fx = s[1:]
            elif re.fullmatch(r"\+else=[\w.-]+\.ttf(:\d+)?", s):
                alt = s[6:]
            else:
                chars += chr(int(s, 16)) if re.fullmatch(r"0x[0-9a-fA-F]+", s) else SETS.get(s, s)
        return do_font(out, name, font_path(p[2]), int(p[3]), chars, preview, axes, fx, alt, tnum)
    if kind == "alias":
        return do_alias(out, p[1], p[2])
    if kind == "icon":
        return do_icon(out, name, font_path(p[2]), int(p[3]), int(p[4], 16), preview)
    if kind == "mask":
        a = load_png(os.path.join(sketch, p[2]), int(p[3]) if len(p) > 3 else 0)[:, :, 3]
        return mask_out(out, name, a, preview, os.path.basename(p[2]))
    if kind == "image":
        return do_image(out, name, os.path.join(sketch, p[2]), int(p[3]) if len(p) > 3 else 0, preview)
    sys.exit(f"cannot read the line: {raw}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--conf", default="halo.conf")
    ap.add_argument("--out", default=".")
    ap.add_argument("--fonts", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "fonts"))
    ap.add_argument("--previews", default=None, help="preview PNG dir (default: temp dir)")
    args = ap.parse_args()
    global FONTS, SKETCH
    FONTS = os.path.abspath(args.fonts)
    conf = os.path.abspath(args.conf)
    confdir = os.path.dirname(conf)
    SKETCH = os.path.dirname(confdir) if os.path.basename(confdir) == "assets" else confdir
    os.environ.setdefault("HALO_PX_LE", "1")  # HiBy board.h: HALO_PX(c) identity, little-endian 565
    preview = os.path.abspath(args.previews) if args.previews else tempfile.mkdtemp(prefix="halo_assets_preview_")
    os.makedirs(preview, exist_ok=True)
    outdir = os.path.abspath(args.out)
    os.makedirs(outdir, exist_ok=True)
    out = Out()
    total = 0
    for raw in open(conf, encoding="utf-8"):
        n = do_line(out, SKETCH, raw, preview)
        if n is None:
            continue
        fields = shlex.split(raw, comments=True)
        kind, name = fields[0], fields[1]
        total += n
        print(f"  {kind:5} {name:18} {n / 1024:6.1f} KB")
    head = "// Generated by app/halo/port/assets/tools/halo_assets.py from halo.conf - do not edit by hand.\n"
    with open(os.path.join(outdir, "halo_assets.h"), "w") as f:
        f.write(head + "#pragma once\n#include <Halo.h>\n\n" + "\n".join(out.h) + "\n")
    with open(os.path.join(outdir, "halo_assets.cpp"), "w") as f:
        f.write(head + '#include "halo_assets.h"\n\n' + "\n\n".join(out.c) + "\n")
    print(f"total {total} B ({total / 1024:.1f} KiB) data -> {outdir}/halo_assets.{{h,cpp}}")
    print(f"HALO_PX_LE={'1' if os.environ.get('HALO_PX_LE') else '0'} previews -> {preview}/")


if __name__ == "__main__":
    main()
