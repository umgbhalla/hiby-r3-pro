#!/usr/bin/env bash
# Builds and tests core/services. Touches no device. Output: $CORE_OUT or $TMPDIR/hiby-core-services.
#   run.sh            host build (ASan, UBSan), every test, MIPS build, sizes
#   run.sh tsan       the thread tests again under ThreadSanitizer
# UPT_FILES="a.upt b.upt" adds real stock packages to test_update (they are not in the repo).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
SVC=$(dirname "$HERE"); CORE=$(dirname "$SVC")
OUT=${CORE_OUT:-${TMPDIR:-/tmp}/hiby-core-services}
WARN="-Wall -Wextra -Wpedantic -Werror -std=c11 -I$CORE/include -I$SVC"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
MIPS="-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections -Wl,--gc-sections -s"
TESTS="test_settings test_text test_logic test_update test_net"
mkdir -p "$OUT"
if [ "${1:-}" = tsan ]; then
    clang $WARN -g -O1 -fsanitize=thread "$SVC"/*.c "$HERE"/fake.c "$HERE"/test_net.c -lpthread -o "$OUT/test_net.tsan"
    TSAN_OPTIONS=halt_on_error=1 "$OUT/test_net.tsan"
    exit
fi
for t in $TESTS; do
    for rel in "" -DSVC_RELEASE; do
        [ -n "$rel" ] && [ $t != test_logic ] && continue
        clang $WARN -g -O1 $SAN $rel "$SVC"/*.c "$HERE"/fake.c "$HERE"/$t.c -lpthread -o "$OUT/$t$rel"
        echo "== $t $rel"
        "$OUT/$t$rel"
    done
done
echo "== mips"
for t in $TESTS; do
    zig cc $WARN $MIPS "$SVC"/*.c "$HERE"/fake.c "$HERE"/$t.c -lpthread -o "$OUT/$t.mips"
done
mkdir -p "$OUT/mips"
for f in "$SVC"/*.c; do zig cc $WARN -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections -c "$f" -o "$OUT/mips/$(basename "$f").o"; done
echo "MIPS objects: code and constants, data, zeroed memory"
python3 -I "$HERE/elf_size.py" "$OUT"/mips/*.o
echo "all good"
