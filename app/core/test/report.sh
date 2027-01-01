#!/usr/bin/env bash
# report.sh OUT AUDIO - binary size (mips) and peak memory (host, no sanitizers).
OUT=$1; AUDIO=$2
echo "== size, mips, stripped (bytes)"
for f in "$OUT/mips/bin/corecli" "$OUT/mips/whole"; do
    [ -f "$f" ] && printf '%10d  %s\n' "$(wc -c <"$f")" "$f"
done
echo "   'whole' keeps every object of the core, used or not. Root filesystem: about 9 MB free."
if command -v python3 >/dev/null; then
    echo "== code and data by part, mips objects before dead-code removal (bytes: flash, bss)"
    python3 -I - "$OUT/mips" <<'EOF'
import os, struct, sys
total = {}
for sub in ("obj", "tp"):
    d = os.path.join(sys.argv[1], sub)
    for name in os.listdir(d):
        if not name.endswith(".o"):
            continue
        b = open(os.path.join(d, name), "rb").read()
        if b[:4] != b"\x7fELF" or b[4] != 1 or b[5] != 1:
            continue
        shoff = struct.unpack_from("<I", b, 32)[0]
        entsize, num = struct.unpack_from("<HH", b, 46)
        flash = bss = 0
        for i in range(num):
            _, kind, flags, _, _, size = struct.unpack_from("<IIIIII", b, shoff + i * entsize)
            if flags & 2:                       # SHF_ALLOC
                if kind == 8:                   # SHT_NOBITS
                    bss += size
                else:
                    flash += size
        group = name.split("__")[0] if sub == "obj" else "third_party/" + name.split("_")[0]
        t = total.setdefault(group, [0, 0])
        t[0] += flash
        t[1] += bss
for g, (f, z) in sorted(total.items(), key=lambda kv: -kv[1][0]):
    print("%10d %9d  %s" % (f, z, g))
EOF
fi
C=$OUT/plain/bin/corecli
[ -x "$C" ] || { echo "no host corecli"; exit 1; }
echo "== peak resident memory and decode speed, HOST (not the device)"
for f in long.flac r384000.wav edge24.m4a edge16.wv cbr.mp3 tone.ogg tone.opus aac.m4a tone.dsf; do
    [ -f "$AUDIO/a/$f" ] || continue
    printf '%-14s ' "$f"
    "$C" decode "$AUDIO/a/$f" null 2>&1 | grep -E 'decoded|peak|corecli:' | tr '\n' ' '; echo
done
if [ -f "$AUDIO/a/long.flac" ]; then
    printf '%-14s ' "engine play"
    "$C" play null "$AUDIO/a/long.flac" 2>&1 | grep -E 'finished|stopped|peak' | tr '\n' ' '; echo
fi
