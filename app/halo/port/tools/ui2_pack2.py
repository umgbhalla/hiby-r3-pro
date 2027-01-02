#!/usr/bin/env python3
"""ui2_pack2.py - pack UI2 PNG565 sprites (mock.py ship/) into zero-copy Ui2Pic arrays.

Runs our span packer (tools/ui2_assets.py, read-only import) on every PNG565 file
in --src, then converts the emitted Ui2Sprite/Ui2Span runs into the exact Ui2Pic
row/run/px/alpha arrays that ui2_draw.h uses (same layout as ui2_pic_from_art,
computed at build time so there is no second copy in RAM).  Writes NEW module
files ui2_art2.h / ui2_art2.cpp, plus a name -> Ui2Pic/Ui2PicMeta lookup.

Budget: total generated const bytes (arrays + Ui2Pic/Ui2PicMeta structs + entry
table + names, 32-bit target sizes) must be <= 2 MiB (2,097,152 B); exits 2 if
over.  Reads 4x4-dithered png565 inputs; rejects pixels not on RGB565 levels.
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True
import ui2_assets as A  # noqa: E402

BUDGET = 2 * 1024 * 1024
DEFAULT_OUT = os.path.abspath(os.path.join(HERE, "..", "ui"))
UI2_PIC_SIZE = 24      # 32-bit target: int16 w,h + 4 pointers + uint8 opaque + pad
UI2_META_SIZE = 20     # 6*u16 w/h/slices + 3*u16 disc/disc_x/disc_y + 2*u8
ENTRY_SIZE = 12        # 32-bit target: 3 pointers


def die(msg):
    sys.stderr.write("ui2_pack2: %s\n" % msg)
    raise SystemExit(2)


def r16(payload, off):
    return payload[off] | (payload[off + 1] << 8)


def pic_from_spans(sp, payload):
    """Replicate ui2_art_adapt.cpp ui2_pic_from_art() without runtime storage."""
    w, h = sp["w"], sp["h"]
    mono = bool(sp["flags"] & A.SPRITE_MONO)
    spans = sp["spans"]
    valid = []
    for s in spans:
        if s["y"] < h and s["len"] > 0 and s["x"] + s["len"] <= w:
            valid.append(s)
    runs, run_y, px, alpha = [], [], [], bytearray()
    any_alpha = False
    prev_y, prev_opaque = -1, False

    def add_run(y, x, ln, px0, a, opaque):
        """Merge adjacent same-type spans in a row (fewer runs, same pixels)."""
        nonlocal prev_y, prev_opaque
        if (runs and y == prev_y and opaque == prev_opaque and
                runs[-1][0] + runs[-1][1] == x and
                (opaque or runs[-1][3] + runs[-1][1] == a) and
                runs[-1][2] + runs[-1][1] == px0):
            runs[-1][1] += ln
        else:
            runs.append([x, ln, px0, a])
            run_y.append(y)
        prev_y, prev_opaque = y, opaque

    for s in valid:
        y, x, ln, kind, aux, data = s["y"], s["x"], s["len"], s["kind"], s["aux"], s["data"]
        px0 = len(px)
        if kind == A.SPAN_OPAQUE_SOLID:
            c = 0 if mono else (data & 0xFFFF)
            add_run(y, x, ln, px0, 0xFFFFFFFF, True)
            px.extend([c] * ln)
        elif kind in (A.SPAN_OPAQUE_RAW, A.SPAN_OPAQUE_WORD):
            add_run(y, x, ln, px0, 0xFFFFFFFF, True)
            if mono:
                px.extend([0] * ln)
            else:
                for k in range(ln):
                    px.append(r16(payload, data + 2 * k))
        elif kind == A.SPAN_ALPHA_RAW:
            any_alpha = True
            a0 = len(alpha)
            add_run(y, x, ln, px0, a0, False)
            if mono:
                px.extend([0] * ln)
                alpha.extend(payload[data:data + ln])
            else:
                aoff = data + ((2 * ln + 3) & ~3)
                for k in range(ln):
                    px.append(r16(payload, data + 2 * k))
                alpha.extend(payload[aoff:aoff + ln])
        elif kind == A.SPAN_ALPHA_CONST:
            a = aux
            if a == 255:
                add_run(y, x, ln, px0, 0xFFFFFFFF, True)
                if mono:
                    px.extend([0] * ln)
                else:
                    for k in range(ln):
                        px.append(r16(payload, data + 2 * k))
            else:
                any_alpha = True
                a0 = len(alpha)
                add_run(y, x, ln, px0, a0, False)
                if mono:
                    px.extend([0] * ln)
                else:
                    for k in range(ln):
                        px.append(r16(payload, data + 2 * k))
                alpha.extend(bytes([a]) * ln)
        else:
            die("%s: unknown span kind %d" % (sp["name"], kind))
    # Row offsets: one entry per emitted (possibly merged) run, sorted by y.
    row_off = [0] * (h + 1)
    ri = 0
    for y in range(h):
        while ri < len(run_y) and run_y[ri] < y:
            die("%s: run rows not ordered" % sp["name"])
        n = 0
        while ri + n < len(run_y) and run_y[ri + n] == y:
            n += 1
        row_off[y + 1] = row_off[y] + n
        ri += n
    if ri != len(run_y):
        die("%s: run rows outside sprite" % sp["name"])
    return dict(name=sp["name"], w=w, h=h, row_off=row_off, runs=runs,
                px=px, alpha=bytes(alpha) if any_alpha else None,
                opaque=0 if any_alpha else 1)


def meta_for(name, w, h, manifest):
    m = manifest.get(name, {})
    l = int(m.get("slice_l", 0))
    r = int(m.get("slice_r", 0))
    t = int(m.get("slice_t", 0))
    b = int(m.get("slice_b", 0))
    pad = int(m.get("pad", 0))
    flags = 0
    if m.get("repeat") == "x":
        flags |= 1
    if "slice_l" in m or "slice_t" in m:
        flags |= 2
    disc = int(m.get("disc", 0))
    dx = int(m.get("disc_x", 0))
    dy = int(m.get("disc_y", 0))
    return dict(w=w, h=h, l=l, r=r, t=t, b=b, pad=pad, flags=flags,
                disc=disc, dx=dx, dy=dy)


def u16_list(vals, per_line=16):
    return "\n".join("  " + ", ".join("0x%04x" % v for v in vals[i:i + per_line]) + ","
                     for i in range(0, len(vals), per_line))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--src", required=True, action="append",
                    help="directory of PNG565 PNGs (mock.py ship/); repeat for ship_big/")
    ap.add_argument("--manifest", required=True, help="make_art.py manifest.json")
    ap.add_argument("--out", default=DEFAULT_OUT, help="output dir for ui2_art2.h/.cpp")
    ap.add_argument("--max-bytes", type=int, default=BUDGET)
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    if a.max_bytes <= 0:
        die("--max-bytes must be positive")
    budget = a.max_bytes
    paths = {}
    for src in a.src:
        if not os.path.isdir(src):
            die("source directory not found: %s" % src)
        for fn in os.listdir(src):
            if fn.lower().endswith(".png"):
                name = os.path.splitext(fn)[0]
                if name in paths:
                    die("duplicate sprite %s in %s" % (name, src))
                paths[name] = os.path.join(src, fn)
    if not paths:
        die("no PNG files in %s" % ", ".join(a.src))
    names = sorted(paths)
    src_label = "+".join(os.path.basename(os.path.normpath(s)) for s in a.src)
    manifest = json.load(open(a.manifest, encoding="utf-8"))
    enc = A.Encoder()
    sprites = []
    for name in names:
        if not name or not all(c.isalnum() or c == "_" for c in name) or name[0].isdigit():
            die("bad sprite name %r" % name)
        path = paths[name]
        w, h, rgba = A.read_png(path)
        # ui2_draw.cpp blends in 32 steps: alpha below 4 changes nothing and from 252 on hides what is below.
        rgba = bytearray(rgba)
        for i in range(3, len(rgba), 4):
            rgba[i] = 0 if rgba[i] < 4 else 255 if rgba[i] >= 252 else rgba[i]
        rgba = bytes(rgba)
        # Verify PNG565 input: every visible RGB triple is exactly an expanded 565 level.
        for i in range(0, len(rgba), 4):
            if rgba[i + 3] == 0:
                continue
            c = A.rgb_to_565(rgba[i], rgba[i + 1], rgba[i + 2])
            if (rgba[i], rgba[i + 1], rgba[i + 2]) != A.expand_565(c):
                die("%s: pixel %d is not an RGB565 level (%d,%d,%d)" %
                    (name, i // 4, rgba[i], rgba[i + 1], rgba[i + 2]))
        sp = enc.sprite(name, w, h, rgba)
        sp["span_off"] = sum(len(s["spans"]) for s in sprites)
        sp["span_count"] = len(sp["spans"])
        sprites.append(sp)
    payload = bytes(enc.payload)
    pics = [pic_from_spans(sp, payload) for sp in sprites]
    metas = [meta_for(p["name"], p["w"], p["h"], manifest) for p in pics]

    arr_bytes = 0
    for p in pics:
        p["sizes"] = dict(
            row=(p["h"] + 1) * 4,
            runs=max(1, len(p["runs"])) * 12,
            px=max(1, len(p["px"])) * 2,
            alpha=len(p["alpha"]) if p["alpha"] is not None else 0,
        )
        p["bytes"] = sum(p["sizes"].values())
        arr_bytes += p["bytes"]
    name_bytes = sum(len(n) + 1 for n in names)
    struct_bytes = len(pics) * UI2_PIC_SIZE
    meta_bytes = len(pics) * UI2_META_SIZE
    entry_bytes = len(pics) * ENTRY_SIZE
    total_bytes = arr_bytes + struct_bytes + meta_bytes + entry_bytes + name_bytes
    if total_bytes > budget:
        die("packed art %d B > budget %d B (arrays %d, structs %d, meta %d, entries %d, names %d)" %
            (total_bytes, budget, arr_bytes, struct_bytes, meta_bytes, entry_bytes, name_bytes))

    os.makedirs(a.out, exist_ok=True)
    # Header
    hd = []
    hd.append("// Generated by app/halo/port/tools/ui2_pack2.py from %s - do not edit by hand." %
              src_label)
    hd.append("// Zero-copy Ui2Pic views built from ui2_assets spans at pack time; no RAM copy.")
    hd.append("#pragma once")
    hd.append("#include <stdint.h>")
    hd.append('#include "ui2_draw.h"')
    hd.append("")
    hd.append("#define UI2_ART2_BUDGET (%du * 1024u * 1024u)" % (budget // (1024 * 1024)))
    hd.append("#define UI2_ART2_SPRITE_COUNT %du" % len(pics))
    hd.append("#define UI2_ART2_PACKED_BYTES %du" % arr_bytes)
    hd.append("#define UI2_ART2_BYTES %du" % total_bytes)
    hd.append("#define UI2_PIC_META_REPEAT_X 0x01u")
    hd.append("#define UI2_PIC_META_9SLICE 0x02u")
    hd.append("")
    hd.append("typedef struct {")
    hd.append("  uint16_t w, h;")
    hd.append("  uint16_t slice_l, slice_r, slice_t, slice_b;")
    hd.append("  uint16_t disc, disc_x, disc_y;  // 0 unless an icon picture")
    hd.append("  uint8_t pad, flags;             // flags: UI2_PIC_META_*")
    hd.append("} Ui2PicMeta;")
    hd.append("")
    hd.append("// Call once before drawing (idempotent; direct views need no setup).")
    hd.append("void ui2_art2_init(void);")
    hd.append("// Lookup by manifest name; nullptr when absent.")
    hd.append("const Ui2Pic *ui2_pic(const char *name);")
    hd.append("const Ui2PicMeta *ui2_pic_meta(const char *name);")
    hd.append("// Total packed bytes in this module (arrays + Ui2Pic/Ui2PicMeta + entries + names).")
    hd.append("uint32_t ui2_art2_bytes(void);")
    hd.append("uint32_t ui2_art2_sprites(void);")
    hd.append("")
    open(os.path.join(a.out, "ui2_art2.h"), "w", newline="\n").write("\n".join(hd))

    with open(os.path.join(a.out, "ui2_art2.cpp"), "w", newline="\n") as f:
        f.write("// Generated by app/halo/port/tools/ui2_pack2.py from %s - do not edit by hand.\n" %
                src_label)
        f.write("// Packed spans: ui2_assets.py. Zero-copy Ui2Pic arrays; layouts checked at build.\n")
        f.write('#include "ui2_art2.h"\n')
        f.write("#include <string.h>\n\n")
        f.write("static_assert(sizeof(Ui2Run) == 12, \"Ui2Run layout\");\n")
        f.write("static_assert(UI2_ART2_BYTES <= UI2_ART2_BUDGET, \"UI2 art2 exceeds the 2 MB budget\");\n\n")
        for p, m in zip(pics, metas):
            nm = p["name"]
            f.write("// %s: %dx%d, %d runs, %d px, %d alpha bytes, %d B arrays\n" %
                    (nm, p["w"], p["h"], len(p["runs"]), len(p["px"]),
                     len(p["alpha"]) if p["alpha"] is not None else 0, p["bytes"]))
            # row_off
            f.write("static const uint32_t ro_%s[%d] = {\n" % (nm, len(p["row_off"])))
            f.write("\n".join("  " + ", ".join(str(v) for v in p["row_off"][i:i + 16]) + ","
                              for i in range(0, len(p["row_off"]), 16)))
            f.write("\n};\n")
            # runs
            runs = p["runs"] or [(0, 0, 0, 0xFFFFFFFF)]
            f.write("static const Ui2Run rn_%s[%d] = {\n" % (nm, len(runs)))
            for r in runs:
                f.write("  {%d, %d, %d, %du},\n" % (r[0], r[1], r[2], r[3]))
            f.write("};\n")
            # px
            px = p["px"] or [0]
            f.write("static const uint16_t px_%s[%d] = {\n%s\n};\n" %
                    (nm, len(px), u16_list(px)))
            # alpha
            if p["alpha"] is not None:
                al = p["alpha"] or b"\0"
                lines = []
                for i in range(0, len(al), 32):
                    lines.append("  " + ", ".join(str(v) for v in al[i:i + 32]) + ",")
                f.write("static const uint8_t al_%s[%d] = {\n%s\n};\n" %
                        (nm, len(al), "\n".join(lines)))
            f.write("static const Ui2Pic pic_%s = {%d, %d, ro_%s, rn_%s, px_%s, %s, %d};\n" %
                    (nm, p["w"], p["h"], nm, nm, nm,
                     ("al_" + nm) if p["alpha"] is not None else "nullptr", p["opaque"]))
            f.write("static const Ui2PicMeta meta_%s = {%d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %du};\n\n" %
                    (nm, m["w"], m["h"], m["l"], m["r"], m["t"], m["b"],
                     m["disc"], m["dx"], m["dy"], m["pad"], m["flags"]))
        f.write("struct Ui2Entry { const char *name; const Ui2Pic *pic; const Ui2PicMeta *meta; };\n")
        f.write("static const Ui2Entry g_entries[%d] = {\n" % len(pics))
        for p in pics:
            f.write('  {"%s", &pic_%s, &meta_%s},\n' % (p["name"], p["name"], p["name"]))
        f.write("};\n\n")
        f.write("static int find_entry(const char *name) {\n")
        f.write("  int lo = 0, hi = (int)(sizeof(g_entries) / sizeof(g_entries[0])) - 1;\n")
        f.write("  while (lo <= hi) {\n")
        f.write("    const int mid = (lo + hi) >> 1;\n")
        f.write("    const int c = strcmp(name, g_entries[mid].name);\n")
        f.write("    if (c == 0) return mid;\n")
        f.write("    if (c < 0) hi = mid - 1; else lo = mid + 1;\n")
        f.write("  }\n  return -1;\n}\n\n")
        f.write("void ui2_art2_init(void) {}\n\n")
        f.write("const Ui2Pic *ui2_pic(const char *name) {\n")
        f.write("  if (!name) return nullptr;\n")
        f.write("  const int i = find_entry(name);\n")
        f.write("  return i < 0 ? nullptr : g_entries[i].pic;\n}\n\n")
        f.write("const Ui2PicMeta *ui2_pic_meta(const char *name) {\n")
        f.write("  if (!name) return nullptr;\n")
        f.write("  const int i = find_entry(name);\n")
        f.write("  return i < 0 ? nullptr : g_entries[i].meta;\n}\n\n")
        f.write("uint32_t ui2_art2_bytes(void) { return UI2_ART2_BYTES; }\n")
        f.write("uint32_t ui2_art2_sprites(void) { return UI2_ART2_SPRITE_COUNT; }\n")

    print("ui2_pack2: %d sprites, %d spans, payload %d B -> %s/ui2_art2.h, ui2_art2.cpp" %
          (len(pics), sum(len(sp["spans"]) for sp in sprites), len(payload), a.out))
    print("  arrays: row %d + runs %d + px %d + alpha %d = %d B" % (
        sum(p["sizes"]["row"] for p in pics), sum(p["sizes"]["runs"] for p in pics),
        sum(p["sizes"]["px"] for p in pics), sum(p["sizes"]["alpha"] for p in pics), arr_bytes))
    print("  module: arrays %d + Ui2Pic %d + Ui2PicMeta %d + entries %d + names %d = %d B (%.1f KiB) / budget %d B" % (
        arr_bytes, struct_bytes, meta_bytes, entry_bytes, name_bytes, total_bytes,
        total_bytes / 1024.0, budget))
    if a.list:
        for p in pics:
            print("  %-22s %3dx%-3d runs=%-4d px=%-5d alpha=%-4d %6d B" %
                  (p["name"], p["w"], p["h"], len(p["runs"]), len(p["px"]),
                   len(p["alpha"]) if p["alpha"] is not None else 0, p["bytes"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
