#!/bin/sh
# Builds and runs the library tests alone. Usage: sh app/core/library/test/build.sh [outdir]
# host (ASan + UBSan) tests, fuzzer and benchmark, and a warning check for mips.
set -eu
L=$(cd "$(dirname "$0")/.." && pwd)
C=$(dirname "$L")
OUT=${1:-/tmp/hiby-libtest}
mkdir -p "$OUT/host" "$OUT/mips" "$OUT/fast"
WARN="-Wall -Wextra -Wpedantic -Werror"
INC="-I$C/include -I$L -isystem $C/third_party/tjpgd -isystem $C/third_party/stb_image"
SAN="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all"
MIPS="-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections"
SRC="$L/lib_*.c"
THIRD="$C/third_party/tjpgd/tjpgd.c $C/third_party/stb_image/stb_image_impl.c"

for f in $THIRD; do
    n=$(basename "$f" .c)
    clang -std=c11 -w -fwrapv $SAN $INC -c "$f" -o "$OUT/host/$n.o"
    clang -std=c11 -w -fwrapv -O2 $INC -c "$f" -o "$OUT/fast/$n.o"
    zig cc -std=c11 -w -fwrapv $MIPS $INC -c "$f" -o "$OUT/mips/$n.o"
done
for f in $SRC; do
    n=$(basename "$f" .c)
    clang -std=c11 $WARN $SAN $INC -Dmalloc=t_malloc -Dcalloc=t_calloc -Drealloc=t_realloc -c "$f" -o "$OUT/host/$n.o"
    clang -std=c11 $WARN -O2 $INC -c "$f" -o "$OUT/fast/$n.o"
    zig cc -std=c11 $WARN $MIPS $INC -c "$f" -o "$OUT/mips/$n.o"
done
clang -std=c11 $WARN $SAN -c "$L/test/fail_alloc.c" -o "$OUT/host/fail_alloc.o"
echo "compile host+mips: ok"

clang -std=c11 $WARN $SAN $INC "$L/test/test_library.c" "$OUT"/host/*.o -lpthread -o "$OUT/test_library"
clang -std=c11 $WARN $SAN $INC "$L/test/fuzz_library.c" "$OUT"/host/*.o -lpthread -o "$OUT/fuzz_library"
clang -std=c11 $WARN -O2 $INC "$L/test/bench_library.c" "$OUT"/fast/*.o -lpthread -o "$OUT/bench_library"
zig cc -std=c11 $WARN $MIPS $INC -Wl,--gc-sections -s "$L/test/bench_library.c" "$OUT"/mips/*.o -lpthread -o "$OUT/bench_library.mips"
echo "link host+mips: ok"
wc -c "$OUT/bench_library.mips"

python3 -I "$L/test/gen_files.py" "$OUT/data"
"$OUT/test_library" "$OUT/data"
"$OUT/fuzz_library" "$OUT/data" ${FUZZ_ITERS:-3000}
"$OUT/bench_library" "$OUT/bench" ${BENCH_TRACKS:-20000}
