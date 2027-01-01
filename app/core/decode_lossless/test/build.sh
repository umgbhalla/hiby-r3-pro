#!/bin/sh
# Build dectest for the host (ASan, UBSan) and for the device.
# usage: build.sh OUTDIR
set -eu
here=$(cd "$(dirname "$0")" && pwd)
dir=$(dirname "$here")
core=$(dirname "$dir")
out=${1:?usage: build.sh OUTDIR}
WARN="-Wall -Wextra -Wpedantic -Werror"
SAN="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all"
MIPS="-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections"
OURS="$dir/dec_table.c $dir/dec_pcm.c $dir/dec_flac.c $dir/dec_mp4.c $dir/dec_alac.c $dir/dec_ape.c $dir/dec_wv.c $here/dectest.c"
THIRD="$core/third_party/dr_flac/dr_flac_impl.c $(ls "$core"/third_party/wavpack/*.c)"

mkdir -p "$out/host" "$out/mips"
for f in $THIRD; do
    o=$(basename "$f" .c).o
    # libwavpack lets its sample arithmetic wrap on damaged input: that is defined with
    # -fwrapv, so UBSan is told not to report signed overflow there (and only there).
    case $f in
        */wavpack/*) nosan="-fno-sanitize=signed-integer-overflow" ;;
        *) nosan="" ;;
    esac
    extra=$(cat "$(dirname "$f")/build.flags")
    clang -w -std=c11 $SAN $extra $nosan -c "$f" -o "$out/host/$o"
    zig cc -w -std=gnu11 $MIPS $extra -c "$f" -o "$out/mips/$o"
done
for f in $OURS; do
    o=$(basename "$f" .c).o
    clang $WARN -std=c11 $SAN -I"$core/include" -c "$f" -o "$out/host/$o"
    zig cc $WARN -std=c11 $MIPS -I"$core/include" -c "$f" -o "$out/mips/$o"
done
clang $SAN "$out"/host/*.o -lm -o "$out/dectest"
zig cc $MIPS -Wl,--gc-sections -s "$out"/mips/*.o -lm -o "$out/dectest.mips"
echo "built $out/dectest and $out/dectest.mips"
