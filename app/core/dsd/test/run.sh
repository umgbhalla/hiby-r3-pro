#!/bin/sh
# Builds core/dsd for host and device and runs the host tests. Output goes to $1.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${1:-${TMPDIR:-/tmp}/core-dsd}
mkdir -p "$out"
cd "$root"
WARN="-Wall -Wextra -Wpedantic -Werror"
INC="-Iapp/core/include"
SRC="app/core/dsd/dsd_file.c app/core/dsd/dsd2pcm.c app/core/dsd/dsd_pack.c app/core/dsd/dsd_iso.c"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
MIPS="-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections -Wl,--gc-sections -s"

echo "== host, ASan and UBSan"
clang $WARN -std=c11 -g -O1 $SAN $INC $SRC app/core/dsd/test/test_dsd.c -lm -o "$out/test_dsd"
"$out/test_dsd"
echo "== host, allocation failures, ASan and UBSan"
for f in $SRC; do
    clang $WARN -std=c11 -g -O1 $SAN $INC -include app/core/dsd/test/dsd_alloc.h -c "$f" -o "$out/$(basename "$f" .c).alloc.o"
done
clang $WARN -std=c11 -g -O1 $SAN $INC "$out"/*.alloc.o app/core/dsd/test/test_alloc.c -o "$out/test_alloc"
"$out/test_alloc"
echo "== host, -O2"
clang $WARN -std=c11 -O2 -D_DEFAULT_SOURCE $INC $SRC app/core/dsd/test/dsd_tool.c -lm -o "$out/dsd_tool"
"$out/dsd_tool" bench
echo "== mips"
zig cc $WARN -std=c11 $MIPS -D_DEFAULT_SOURCE -D_FILE_OFFSET_BITS=64 $INC $SRC app/core/dsd/test/dsd_tool.c -lm -o "$out/dsd_tool.mips"
zig cc $WARN -std=c11 $MIPS $INC $SRC app/core/dsd/test/test_dsd.c -lm -o "$out/test_dsd.mips"
for f in $SRC; do
    zig cc $WARN -std=c11 -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -fno-sanitize=undefined $INC -c "$f" -o "$out/$(basename "$f" .c).mips.o"
done
ls -l "$out"/*.mips "$out"/*.mips.o
