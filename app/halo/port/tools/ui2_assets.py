#!/usr/bin/env python3
"""ui2_assets.py - compact RLE-alpha span compiler for the UI2 (nano-7 depth) art.

Self-contained: Python 3 standard library only (zlib + struct PNG decode).  Runs
under `python3 -I` (isolated mode) and writes deterministic C files.

Input : every *.png in --src (sorted by file name), 8-bit RGBA (or RGB) PNG, no
        interlacing.  Output sprite order is the sorted file order; the C symbol
        is `ui2_<stem>` and the enum is `UI2_SPR_<STEM>`.
Output: <out>/ui2_art.h and <out>/ui2_art.cpp (plus optional binary --bin).

Format (version 1, integer values are little-endian in the binary):
  Ui2Sprite (24 bytes on a 32-bit target):
    uint16_t w, h;
    uint8_t  flags;      // UI2_SPRITE_MONO = 1: all RGB is 0, only alpha stored
    uint8_t  reserved;   // 0
    uint32_t span_off;   // first index into ui2_art_spans[]
    uint32_t span_count;
    uint32_t data_off;   // first byte into ui2_art_data[]
    uint32_t data_len;
    uint32_t hash;       // FNV-1a 32 of decoded straight RGBA8 (565 expanded)

  Ui2Span (12 bytes):
    uint16_t x, y;       // sprite pixel coordinates of first pixel
    uint16_t len;        // 1..w, x + len <= w
    uint8_t  kind;       // UI2_SPAN_*
    uint8_t  aux;        // UI2_SPAN_ALPHA_CONST: alpha 0..255; else 0
    uint32_t data;       // absolute byte offset into ui2_art_data[],
                         // or the RGB565 colour for UI2_SPAN_OPAQUE_SOLID

  Kinds:
    0 CLEAR         reserved; never emitted (gaps between spans are clear)
    1 OPAQUE_SOLID  len pixels of RGB565 colour (data & 0xFFFF), alpha 255
    2 OPAQUE_RAW    len uint16_t RGB565 values at data, alpha 255
    3 OPAQUE_WORD   as RAW, but x even, len even and data 4-byte aligned:
                    pairs may be written as 32-bit words
    4 ALPHA_RAW     non-mono: len uint16_t RGB565 at data (4-aligned), then
                    len uint8_t alpha at data + ((2*len + 3) & ~3)
                    mono: len uint8_t alpha at data (no colour)
    5 ALPHA_CONST   alpha = aux for len pixels; non-mono: len uint16_t RGB565
                    at data; mono: no payload, data = 0

  Colour is straight (unassociated) RGB565; alpha is straight A8.  RGB8 -> 565
  uses rounding ((c * max + 127) // 255); decoded preview expands 565 with
  (v << shift) | (v >> (bits - shift)).  Spans are sorted by (y, x), never
  overlap and never touch the same pixel twice.
"""
import argparse
import os
import struct
import sys
import zlib

BUDGET = 2 * 1024 * 1024
UI2_ART_VERSION = 1

SPRITE_MONO = 0x01
SPAN_CLEAR = 0
SPAN_OPAQUE_SOLID = 1
SPAN_OPAQUE_RAW = 2
SPAN_OPAQUE_WORD = 3
SPAN_ALPHA_RAW = 4
SPAN_ALPHA_CONST = 5


def die(msg):
    sys.stderr.write("ui2_assets: %s\n" % msg)
    raise SystemExit(2)


# ---------------------------------------------------------------------------
# PNG decode (8-bit RGB/RGBA, non-interlaced; standard library only)
# ---------------------------------------------------------------------------
def paeth(a, b, c):
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def read_png(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        die("%s: not a PNG" % path)
    pos = 8
    w = h = depth = ctype = interlace = None
    idat = bytearray()
    plte = None
    trns = None
    while pos + 8 <= len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        ctag = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        crc = data[pos + 8 + length:pos + 12 + length]
        if len(body) != length or len(crc) != 4:
            die("%s: truncated PNG chunk" % path)
        if (zlib.crc32(ctag + body) & 0xFFFFFFFF) != struct.unpack(">I", crc)[0]:
            die("%s: bad CRC in %s" % (path, ctag.decode("ascii", "replace")))
        pos += 12 + length
        if ctag == b"IHDR":
            w, h, depth, ctype, comp, flt, interlace = struct.unpack(">IIBBBBB", body)
        elif ctag == b"PLTE":
            plte = body
        elif ctag == b"tRNS":
            trns = body
        elif ctag == b"IDAT":
            idat.extend(body)
        elif ctag == b"IEND":
            break
    if w is None or h is None:
        die("%s: missing IHDR" % path)
    if depth != 8:
        die("%s: only 8-bit PNG supported (got %d)" % (path, depth))
    if interlace != 0:
        die("%s: interlaced PNG not supported" % path)
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if channels is None:
        die("%s: unsupported PNG colour type %d" % (path, ctype))
    if ctype in (0, 4):
        die("%s: grey PNG not supported; use 8-bit RGB/RGBA" % path)
    if ctype == 3 and plte is None:
        die("%s: indexed PNG without PLTE" % path)
    try:
        raw = zlib.decompress(bytes(idat))
    except zlib.error as e:
        die("%s: bad zlib stream: %s" % (path, e))
    stride = w * channels
    if len(raw) != (stride + 1) * h:
        die("%s: bad decompressed size %d (want %d)" % (path, len(raw), (stride + 1) * h))
    out = bytearray(w * h * 4)
    prev = bytearray(stride)
    cur = bytearray(stride)
    p = 0
    for y in range(h):
        ft = raw[p]
        p += 1
        line = raw[p:p + stride]
        p += stride
        if ft == 0:
            cur[:] = line
        elif ft == 1:
            for i in range(stride):
                a = cur[i - channels] if i >= channels else 0
                cur[i] = (line[i] + a) & 0xFF
        elif ft == 2:
            for i in range(stride):
                cur[i] = (line[i] + prev[i]) & 0xFF
        elif ft == 3:
            for i in range(stride):
                a = cur[i - channels] if i >= channels else 0
                cur[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ft == 4:
            for i in range(stride):
                a = cur[i - channels] if i >= channels else 0
                c = prev[i - channels] if i >= channels else 0
                cur[i] = (line[i] + paeth(a, prev[i], c)) & 0xFF
        else:
            die("%s: bad PNG filter %d on row %d" % (path, ft, y))
        o = y * w * 4
        if ctype == 6:
            out[o:o + w * 4] = cur
        elif ctype == 2:
            for x in range(w):
                out[o + 4 * x] = cur[3 * x]
                out[o + 4 * x + 1] = cur[3 * x + 1]
                out[o + 4 * x + 2] = cur[3 * x + 2]
                out[o + 4 * x + 3] = 255
        elif ctype == 3:
            if len(plte) % 3:
                die("%s: bad PLTE" % path)
            n = len(plte) // 3
            for x in range(w):
                idx = cur[x]
                if idx >= n:
                    die("%s: palette index out of range" % path)
                out[o + 4 * x] = plte[3 * idx]
                out[o + 4 * x + 1] = plte[3 * idx + 1]
                out[o + 4 * x + 2] = plte[3 * idx + 2]
                ta = 255
                if trns is not None and idx < len(trns):
                    ta = trns[idx]
                out[o + 4 * x + 3] = ta
        prev[:] = cur
    return w, h, out


# ---------------------------------------------------------------------------
# Colour helpers
# ---------------------------------------------------------------------------
def rgb_to_565(r, g, b):
    r5 = (r * 31 + 127) // 255
    g6 = (g * 63 + 127) // 255
    b5 = (b * 31 + 127) // 255
    return (r5 << 11) | (g6 << 5) | b5


def expand_565(c):
    r5 = (c >> 11) & 31
    g6 = (c >> 5) & 63
    b5 = c & 31
    return ((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2))


def fnv1a(data):
    h = 0x811C9DC5
    for b in data:
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def align4(n):
    return (n + 3) & ~3


def alpha_off(data_off, length):
    return data_off + align4(2 * length)


# ---------------------------------------------------------------------------
# Encoder: RGBA8 straight -> Ui2Sprite + spans + payload bytes
# ---------------------------------------------------------------------------
class Encoder:
    def __init__(self):
        self.payload = bytearray()

    def add_payload(self, raw):
        pad = (-len(self.payload)) & 3
        if pad:
            self.payload.extend(b"\0" * pad)
        off = len(self.payload)
        self.payload.extend(raw)
        return off

    def sprite(self, name, w, h, rgba):
        # Detect mono (every visible pixel is pure black).
        mono = True
        for i in range(0, len(rgba), 4):
            if rgba[i + 3] and (rgba[i] or rgba[i + 1] or rgba[i + 2]):
                mono = False
                break
        flags = SPRITE_MONO if mono else 0
        # Quantise a full row of RGB565 once.
        rgb565 = [0] * (w * h)
        if not mono:
            for y in range(h):
                base = y * w * 4
                for x in range(w):
                    i = base + 4 * x
                    if rgba[i + 3]:
                        rgb565[y * w + x] = rgb_to_565(rgba[i], rgba[i + 1], rgba[i + 2])

        data_off = align4(len(self.payload))
        if data_off != len(self.payload):
            self.payload.extend(b"\0" * (data_off - len(self.payload)))
        spans = []

        for y in range(h):
            x = 0
            while x < w:
                i = (y * w + x) * 4
                a = rgba[i + 3]
                if a == 0:
                    x += 1
                    continue
                if a == 255:
                    # Maximal opaque run.
                    x1 = x
                    while x1 < w and rgba[(y * w + x1) * 4 + 3] == 255:
                        x1 += 1
                    self._opaque_row(spans, mono, rgb565, y, w, x, x1)
                    x = x1
                else:
                    # Maximal partial-alpha run (1..254).
                    x1 = x
                    while x1 < w:
                        aa = rgba[(y * w + x1) * 4 + 3]
                        if aa == 0 or aa == 255:
                            break
                        x1 += 1
                    self._alpha_row(spans, mono, rgba, rgb565, y, w, x, x1)
                    x = x1
        data_end = align4(len(self.payload))
        if data_end != len(self.payload):
            self.payload.extend(b"\0" * (data_end - len(self.payload)))
        data_len = data_end - data_off

        decoded = decode_sprite(w, h, flags, spans, self.payload, data_off)
        # Self check: decoded quantised RGBA equals source quantised RGBA.
        for i in range(0, len(rgba), 4):
            if rgba[i + 3] == 0:
                continue
            want = expand_565(rgb565[i // 4]) if not mono else (0, 0, 0)
            got = (decoded[i], decoded[i + 1], decoded[i + 2])
            if got != want or decoded[i + 3] != rgba[i + 3]:
                die("%s: self-check failed at pixel %d,%d" % (name, (i // 4) % w, (i // 4) // w))
        hsh = fnv1a(decoded)
        return {
            "name": name,
            "w": w,
            "h": h,
            "flags": flags,
            "spans": spans,
            "data_off": data_off,
            "data_len": data_len,
            "hash": hsh,
        }

    def _opaque_row(self, spans, mono, rgb565, y, w, x0, x1):
        rowbase = y * w
        x = x0
        while x < x1:
            # Solid colour run.
            c = rgb565[rowbase + x] if not mono else 0
            e = x + 1
            while e < x1 and ((rgb565[rowbase + e] if not mono else 0) == c):
                e += 1
            if mono:
                # Black opaque: OPAQUE_SOLID colour 0, no data.
                spans.append(_span(x, y, e - x, SPAN_OPAQUE_SOLID, 0, 0))
                x = e
                continue
            run = e - x
            if run >= 16:
                spans.append(_span(x, y, run, SPAN_OPAQUE_SOLID, 0, c))
                x = e
                continue
            # Short run: gather into a varied raw/word sequence until a solid
            # run of >= 16 pixels (worth a span) or the end.
            vx = x
            vals = []
            while x < x1:
                c2 = rgb565[rowbase + x]
                r = 1
                while x + r < x1 and rgb565[rowbase + x + r] == c2:
                    r += 1
                if r >= 16:
                    break
                vals.extend([c2] * r)
                x += r
            if not vals:
                vals = [rgb565[rowbase + vx]]
                x = vx + 1
            self._emit_opaque_vals(spans, y, vx, vals)

    def _emit_opaque_vals(self, spans, y, x, vals):
        i = 0
        n = len(vals)
        if x & 1:
            spans.append(_span(x, y, 1, SPAN_OPAQUE_RAW, 0, 0))
            self._set_payload(spans[-1], struct.pack("<H", vals[0]))
            i = 1
            x += 1
        rest = n - i
        if rest >= 2:
            cnt = rest & ~1
            raw = struct.pack("<%dH" % cnt, *vals[i:i + cnt])
            spans.append(_span(x, y, cnt, SPAN_OPAQUE_WORD, 0, 0))
            self._set_payload(spans[-1], raw)
            i += cnt
            x += cnt
            rest -= cnt
        if rest:
            spans.append(_span(x, y, 1, SPAN_OPAQUE_RAW, 0, 0))
            self._set_payload(spans[-1], struct.pack("<H", vals[i]))

    def _set_payload(self, sp, raw):
        sp["data"] = self.add_payload(raw)

    def _alpha_row(self, spans, mono, rgba, rgb565, y, w, x0, x1):
        n = x1 - x0
        first_a = rgba[(y * w + x0) * 4 + 3]
        same = True
        for x in range(x0 + 1, x1):
            if rgba[(y * w + x) * 4 + 3] != first_a:
                same = False
                break
        if same:
            sp = _span(x0, y, n, SPAN_ALPHA_CONST, first_a, 0)
            if mono:
                sp["data"] = 0
            else:
                cols = [rgb565[y * w + x] for x in range(x0, x1)]
                sp["data"] = self.add_payload(struct.pack("<%dH" % n, *cols))
            spans.append(sp)
            return
        sp = _span(x0, y, n, SPAN_ALPHA_RAW, 0, 0)
        alphas = bytes(rgba[(y * w + x) * 4 + 3] for x in range(x0, x1))
        if mono:
            sp["data"] = self.add_payload(alphas)
        else:
            cols = [rgb565[y * w + x] for x in range(x0, x1)]
            raw = bytearray(struct.pack("<%dH" % n, *cols))
            raw.extend(b"\0" * (align4(2 * n) - 2 * n))
            raw.extend(alphas)
            sp["data"] = self.add_payload(bytes(raw))
        spans.append(sp)


def _span(x, y, ln, kind, aux, data):
    return {"x": x, "y": y, "len": ln, "kind": kind, "aux": aux, "data": data}


# ---------------------------------------------------------------------------
# Reference decoder (also used by the self-check and the C verifier spec)
# ---------------------------------------------------------------------------
def decode_sprite(w, h, flags, spans, payload, data_off):
    mono = bool(flags & SPRITE_MONO)
    out = bytearray(w * h * 4)
    for sp in spans:
        x, y, ln, kind = sp["x"], sp["y"], sp["len"], sp["kind"]
        if sp["kind"] == SPAN_OPAQUE_SOLID:
            c = sp["data"] & 0xFFFF
            r, g, b = (0, 0, 0) if mono else expand_565(c)
            for k in range(ln):
                o = ((y * w + x + k) * 4)
                out[o:o + 4] = bytes((r, g, b, 255))
        elif sp["kind"] in (SPAN_OPAQUE_RAW, SPAN_OPAQUE_WORD):
            off = sp["data"]
            for k in range(ln):
                c = struct.unpack_from("<H", payload, off + 2 * k)[0]
                r, g, b = (0, 0, 0) if mono else expand_565(c)
                o = ((y * w + x + k) * 4)
                out[o:o + 4] = bytes((r, g, b, 255))
        elif sp["kind"] == SPAN_ALPHA_RAW:
            off = sp["data"]
            if mono:
                for k in range(ln):
                    o = ((y * w + x + k) * 4)
                    out[o:o + 4] = bytes((0, 0, 0, payload[off + k]))
            else:
                aoff = off + align4(2 * ln)
                for k in range(ln):
                    c = struct.unpack_from("<H", payload, off + 2 * k)[0]
                    r, g, b = expand_565(c)
                    aa = payload[aoff + k]
                    o = ((y * w + x + k) * 4)
                    out[o:o + 4] = bytes((r, g, b, aa))
        elif sp["kind"] == SPAN_ALPHA_CONST:
            aa = sp["aux"]
            if mono:
                for k in range(ln):
                    o = ((y * w + x + k) * 4)
                    out[o:o + 4] = bytes((0, 0, 0, aa))
            else:
                off = sp["data"]
                for k in range(ln):
                    c = struct.unpack_from("<H", payload, off + 2 * k)[0]
                    r, g, b = expand_565(c)
                    o = ((y * w + x + k) * 4)
                    out[o:o + 4] = bytes((r, g, b, aa))
        else:
            die("decoder: unknown span kind %d" % kind)
    return out


# ---------------------------------------------------------------------------
# C / binary output
# ---------------------------------------------------------------------------
def c_array_lines(items, fmt, per_line):
    out = []
    for i in range(0, len(items), per_line):
        out.append("  " + ", ".join(fmt % v for v in items[i:i + per_line]) + ",")
    return "\n".join(out)


def write_c(out_dir, sprites, all_spans, payload, src_rel, bin_path=None):
    total_spans = len(all_spans)
    # Fixed-width C layout on both 32-bit MIPS and 64-bit host:
    # Ui2Sprite = 4 (w,h) + 2 (flags,reserved) + 2 pad + 5*u32 = 28 B;
    # Ui2Span   = 3*u16 + 2*u8 + u32 = 12 B.  ui2_art.cpp static_asserts both.
    sprite_size = 28
    span_size = 12
    data_size = len(payload)
    total_art = sprite_size * len(sprites) + span_size * total_spans + data_size
    if total_art >= BUDGET:
        die("art size %d bytes >= budget %d" % (total_art, BUDGET))

    # ui2_art.h
    h = []
    h.append("// Generated by app/halo/port/tools/ui2_assets.py from %s - do not edit by hand." % src_rel)
    h.append("#pragma once")
    h.append("#include <stdint.h>")
    h.append("#include <stddef.h>")
    h.append("")
    h.append("#ifdef __cplusplus")
    h.append('extern "C" {')
    h.append("#endif")
    h.append("")
    h.append("#define UI2_ART_FORMAT_VERSION %du" % UI2_ART_VERSION)
    h.append("#define UI2_ART_BUDGET (%du * 1024u * 1024u)" % (BUDGET // (1024 * 1024)))
    h.append("#define UI2_SPRITE_MONO 0x%02xu" % SPRITE_MONO)
    h.append("")
    h.append("enum Ui2SpanKind {")
    h.append("  UI2_SPAN_CLEAR = %d," % SPAN_CLEAR)
    h.append("  UI2_SPAN_OPAQUE_SOLID = %d," % SPAN_OPAQUE_SOLID)
    h.append("  UI2_SPAN_OPAQUE_RAW = %d," % SPAN_OPAQUE_RAW)
    h.append("  UI2_SPAN_OPAQUE_WORD = %d," % SPAN_OPAQUE_WORD)
    h.append("  UI2_SPAN_ALPHA_RAW = %d," % SPAN_ALPHA_RAW)
    h.append("  UI2_SPAN_ALPHA_CONST = %d" % SPAN_ALPHA_CONST)
    h.append("};")
    h.append("")
    h.append("typedef struct {")
    h.append("  uint16_t w, h;")
    h.append("  uint8_t flags;    // UI2_SPRITE_MONO: all RGB is 0, alpha only")
    h.append("  uint8_t reserved; // 0")
    h.append("  uint32_t span_off, span_count;")
    h.append("  uint32_t data_off, data_len;")
    h.append("  uint32_t hash;    // FNV-1a of decoded straight RGBA8 (565 expanded)")
    h.append("} Ui2Sprite;")
    h.append("")
    h.append("typedef struct {")
    h.append("  uint16_t x, y, len;")
    h.append("  uint8_t kind, aux; // aux = alpha for UI2_SPAN_ALPHA_CONST")
    h.append("  uint32_t data;     // byte offset in ui2_art_data, or RGB565 colour for OPAQUE_SOLID")
    h.append("} Ui2Span;")
    h.append("")
    h.append("enum {")
    for i, s in enumerate(sprites):
        enum = "UI2_SPR_" + s["name"].upper()
        h.append("  %s = %d," % (enum, i))
    h.append("  UI2_SPR_COUNT = %d" % len(sprites))
    h.append("};")
    h.append("")
    for i, s in enumerate(sprites):
        h.append("#define ui2_%s (ui2_art_sprites[UI2_SPR_%s])" % (s["name"], s["name"].upper()))
    h.append("")
    h.append("extern const Ui2Sprite ui2_art_sprites[UI2_SPR_COUNT];")
    h.append("extern const Ui2Span ui2_art_spans[%d];" % total_spans)
    h.append("extern const uint8_t ui2_art_data[%d];" % data_size)
    h.append("extern const uint32_t ui2_art_sprite_count;")
    h.append("extern const uint32_t ui2_art_span_count;")
    h.append("extern const uint32_t ui2_art_data_size;")
    h.append("extern const uint32_t ui2_art_total_bytes;")
    h.append("extern const uint32_t ui2_art_budget;")
    h.append("")
    h.append("#ifdef __cplusplus")
    h.append("}")
    h.append("#endif")
    h.append("")
    with open(os.path.join(out_dir, "ui2_art.h"), "w", newline="\n") as f:
        f.write("\n".join(h))

    # ui2_art.cpp
    c = []
    c.append("// Generated by app/halo/port/tools/ui2_assets.py from %s - do not edit by hand." % src_rel)
    c.append('#include "ui2_art.h"')
    c.append("")
    c.append("// Spans are sorted by (y, x); pixels not covered by a span are clear.")
    c.append("const Ui2Sprite ui2_art_sprites[UI2_SPR_COUNT] = {")
    for s in sprites:
        c.append(
            "  { %d, %d, 0x%02xu, 0u, %d, %d, %d, %d, 0x%08xu },  // %s"
            % (
                s["w"], s["h"], s["flags"], s["span_off"], s["span_count"],
                s["data_off"], s["data_len"], s["hash"], s["name"],
            )
        )
    c.append("};")
    c.append("")
    c.append("const Ui2Span ui2_art_spans[%d] = {" % total_spans)
    for sp in all_spans:
        c.append(
            "  { %d, %d, %d, %d, %d, %d },"
            % (sp["x"], sp["y"], sp["len"], sp["kind"], sp["aux"], sp["data"])
        )
    c.append("};")
    c.append("")
    c.append("const uint8_t ui2_art_data[%d] = {" % max(data_size, 1))
    if data_size:
        c.append(c_array_lines(list(payload), "0x%02x", 16))
    else:
        c.append("  0")
    c.append("};")
    c.append("")
    c.append("const uint32_t ui2_art_sprite_count = UI2_SPR_COUNT;")
    c.append("const uint32_t ui2_art_span_count = %du;" % total_spans)
    c.append("const uint32_t ui2_art_data_size = %du;" % data_size)
    c.append(
        "const uint32_t ui2_art_total_bytes = "
        "(uint32_t)(sizeof(ui2_art_sprites) + sizeof(ui2_art_spans) + sizeof(ui2_art_data));"
    )
    c.append("const uint32_t ui2_art_budget = UI2_ART_BUDGET;")
    c.append("")
    c.append("static_assert(sizeof(Ui2Sprite) == %d, \"Ui2Sprite layout\");" % sprite_size)
    c.append("static_assert(sizeof(Ui2Span) == %d, \"Ui2Span layout\");" % span_size)
    c.append(
        "static_assert(sizeof(ui2_art_sprites) + sizeof(ui2_art_spans) + sizeof(ui2_art_data) <= UI2_ART_BUDGET,"
    )
    c.append('              "UI2 art exceeds the 2 MB budget");')
    c.append("")
    with open(os.path.join(out_dir, "ui2_art.cpp"), "w", newline="\n") as f:
        f.write("\n".join(c))

    if bin_path:
        b = bytearray()
        b.extend(b"UI2A")
        b.extend(struct.pack("<HHIIII", UI2_ART_VERSION, 0, len(sprites), total_spans, data_size, BUDGET))
        for s in sprites:
            b.extend(
                struct.pack(
                    "<HHBBIIIII",
                    s["w"], s["h"], s["flags"], 0,
                    s["span_off"], s["span_count"], s["data_off"], s["data_len"], s["hash"],
                )
            )
        for sp in all_spans:
            b.extend(struct.pack("<HHHBB I", sp["x"], sp["y"], sp["len"], sp["kind"], sp["aux"], sp["data"]))
        b.extend(payload)
        with open(bin_path, "wb") as f:
            f.write(b)

    return {
        "sprites": len(sprites),
        "spans": total_spans,
        "payload": data_size,
        "sprites_bytes": sprite_size * len(sprites),
        "spans_bytes": span_size * total_spans,
        "total": total_art,
    }


def main():
    global BUDGET
    ap = argparse.ArgumentParser(description="Compile UI2 RGBA PNGs into RLE-alpha spans (C/binary).")
    ap.add_argument("--src", required=True, help="directory of source PNGs (sorted by name)")
    ap.add_argument("--out", required=True, help="output directory for ui2_art.h/.cpp")
    ap.add_argument("--bin", default=None, help="also write a binary pack to this path")
    ap.add_argument("--max-bytes", type=int, default=BUDGET, help="budget for total art bytes")
    ap.add_argument("--list", action="store_true", help="print one line per sprite")
    args = ap.parse_args()

    if args.max_bytes <= 0:
        die("--max-bytes must be positive")
    BUDGET = args.max_bytes

    if not os.path.isdir(args.src):
        die("source directory not found: %s" % args.src)
    names = sorted(f for f in os.listdir(args.src) if f.lower().endswith(".png"))
    if not names:
        die("no PNG files in %s" % args.src)
    os.makedirs(args.out, exist_ok=True)

    enc = Encoder()
    sprites = []
    all_spans = []
    for fn in names:
        path = os.path.join(args.src, fn)
        if not os.path.isfile(path):
            continue
        w, h, rgba = read_png(path)
        if w <= 0 or h <= 0 or w > 4096 or h > 4096:
            die("%s: bad dimensions %dx%d" % (path, w, h))
        if w > 0xFFFF or h > 0xFFFF:
            die("%s: image too large" % path)
        name = os.path.splitext(fn)[0]
        if not name or not all(c.isalnum() or c == "_" for c in name) or name[0].isdigit():
            die("%s: sprite file stem must be [A-Za-z_][A-Za-z0-9_]*" % fn)
        sp = enc.sprite(name, w, h, rgba)
        sp["span_off"] = len(all_spans)
        sp["span_count"] = len(sp["spans"])
        all_spans.extend(sp["spans"])
        sprites.append(sp)

    # Stable source label for the generated comment: relative to the repo root
    # (derived from this script's location) when the source lives in the repo,
    # else just the directory name.  Independent of --out, so temporary regen
    # and checked-in files are byte-identical.
    src_abs = os.path.abspath(args.src)
    repo_root = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", ".."))
    label = os.path.relpath(src_abs, repo_root)
    if label.startswith(".."):
        label = os.path.basename(os.path.normpath(src_abs))
    src_rel = label.replace(os.sep, "/")
    payload = bytes(enc.payload)
    stats = write_c(args.out, sprites, all_spans, payload, src_rel, args.bin)

    print("ui2_assets: %d sprites, %d spans, payload %d B, tables %d+%d B, total %d B (%.1f KiB) / budget %d B (%.0f KiB)"
          % (stats["sprites"], stats["spans"], stats["payload"], stats["sprites_bytes"], stats["spans_bytes"],
             stats["total"], stats["total"] / 1024.0, BUDGET, BUDGET / 1024.0))
    if args.list:
        for s in sprites:
            print("  %-18s %4dx%-4d flags=%d spans=%-5d data=%6d B hash=%08x"
                  % (s["name"], s["w"], s["h"], s["flags"], s["span_count"], s["data_len"], s["hash"]))
    print("  -> %s/ui2_art.h, %s/ui2_art.cpp" % (args.out, args.out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
