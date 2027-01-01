#!/bin/sh
# Builds and tests core/decode_lossy. Nothing here touches a device.
#   run.sh [test|fuzz N|bench|mips|all]      output in $OUT (default $TMPDIR/dl-test)
set -e
T=$(cd "$(dirname "$0")" && pwd)
CORE=$(cd "$T/../.." && pwd)
TP=$CORE/third_party
OUT=${OUT:-${TMPDIR:-/tmp}/dl-test}
AUDIO=$OUT/audio
WARN="-Wall -Wextra -Wpedantic -Werror"
MIPS="-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
INC="-I$CORE/include -I$CORE/decode_lossy -I$CORE/decode_lossless"
for d in "$TP"/libogg "$TP"/libvorbis "$TP"/libopus "$TP"/libxaac "$TP"/minimp3; do INC="$INC -isystem $d"; done
SRC="$CORE/decode_lossy/*.c"
MP4=$CORE/decode_lossless/dec_mp4.c

build() { # dir, cc, cflags, ldflags
    mkdir -p "$1"
    [ -f "$1/libtp.a" ] || AR="${AR:-ar}" sh "$T/build_third_party.sh" "$1" $2 $3
    objs=""
    for c in $SRC $MP4 "$T/test_lossy.c"; do
        o="$1/$(basename "$c" .c).o"
        $2 -std=c11 $WARN $3 $INC -c "$c" -o "$o"
        objs="$objs $o"
    done
    $2 $4 $objs "$1/libtp.a" -lm -lpthread -o "$1/test_lossy"
    echo "built $1/test_lossy"
}
audio() { [ -f "$AUDIO/he.aac.s32" ] || sh "$T/gen_audio.sh" "$AUDIO"; }
host() { build "$OUT/host" clang "-g -O1 $SAN" "$SAN"; }
plain() { build "$OUT/plain" clang "-O2" ""; }
export ASAN_OPTIONS=${ASAN_OPTIONS:-max_allocation_size_mb=64:allocator_may_return_null=1}
export UBSAN_OPTIONS=${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=1}

case ${1:-all} in
test)  audio; host; "$OUT/host/test_lossy" "$AUDIO" ;;
fuzz)  audio; host; "$OUT/host/test_lossy" "$AUDIO" fuzz "${2:-300}" "${3:-1}" ;;
bench) audio; plain; cd "$AUDIO"; "$OUT/plain/test_lossy" . ; "$OUT/plain/test_lossy" bench cbr.mp3 vbr.mp3 v.ogg o.opus o_voice.opus lc.m4a he.m4a hev2.m4a ;;
mips)  AR="zig ar" build "$OUT/mips" "zig cc $MIPS" "-O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections" "-static -Wl,--gc-sections -s"; ls -l "$OUT/mips/test_lossy" ;;
all)   sh "$0" test; sh "$0" fuzz; sh "$0" bench; sh "$0" mips ;;
*)     sed -n 2,3p "$0"; exit 2 ;;
esac
