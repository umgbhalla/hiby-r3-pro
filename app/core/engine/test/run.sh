#!/usr/bin/env bash
# Builds and tests core/engine. Touches no device. Output: $CORE_OUT or $TMPDIR/hiby-core-engine.
#   run.sh         objects for host and mips with -Werror, then test_dsp, test_engine and test_hearing under ASan + UBSan
#   run.sh tsan    test_engine and test_hearing under ThreadSanitizer
#   run.sh player  the whole player with all real parts (builds app/core, needs its test audio: ffmpeg)
#   run.sh bench   the cost of each DSP step, on this machine; also leaves bench_dsp.mips for the device
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ENG=$(dirname "$HERE"); CORE=$(dirname "$ENG")
OUT=${CORE_OUT:-${TMPDIR:-/tmp}/hiby-core-engine}
W="-Wall -Wextra -Wpedantic -Werror -std=c11 -D_GNU_SOURCE -I$CORE/include -I$ENG -I$HERE"
OT=$CORE/output/test
HEAR="$CORE/output/*.c $OT/mock_kernel.c $HERE/fake_decoder.c $HERE/fake_dsd.c $HERE/test_hearing.c -I$OT -I$CORE/output -U_GNU_SOURCE -D_GNU_SOURCE= -DURL_OPEN_MS=1500"
SAN="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all"
MIPS="-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections"
PARTS=$(ls "$ENG"/*.c | grep -v '/player')
DSP="$ENG/eng_dsp.c $ENG/eng_peq.c $ENG/eng_resample.c $ENG/eng_stretch.c $ENG/eng_pipe.c $ENG/eng_os.c $HERE/fake_dsd.c"
FAKES="$HERE/fake_output.c $HERE/fake_decoder.c $HERE/fake_dsd.c"
mkdir -p "$OUT"
case ${1:-all} in
all)
    for f in "$ENG"/*.c; do
        b=$(basename "$f" .c)
        clang $W -O2 -c "$f" -o "$OUT/$b.host.o"
        zig cc $W $MIPS -c "$f" -o "$OUT/$b.mips.o"
    done
    echo "host and mips objects: no warnings"
    clang $W $SAN $DSP "$HERE/test_dsp.c" -lm -lpthread -o "$OUT/test_dsp"
    clang $W $SAN $PARTS $HEAR -lm -lpthread -o "$OUT/test_hearing"
    clang $W $SAN -DURL_OPEN_MS=1500 $PARTS $FAKES "$HERE/test_engine.c" -lm -lpthread -o "$OUT/test_engine"
    zig cc $W $MIPS -static $PARTS $HEAR -lm -lpthread -o "$OUT/test_hearing.mips"
    zig cc $W $MIPS -static -DURL_OPEN_MS=1500 $PARTS $FAKES "$HERE/test_engine.c" -lm -lpthread -o "$OUT/test_engine.mips"
    zig cc $W $MIPS -static $DSP "$HERE/test_dsp.c" -lm -lpthread -o "$OUT/test_dsp.mips"
    "$OUT/test_dsp"
    "$OUT/test_engine"
    "$OUT/test_hearing"
    ;;
tsan)
    clang $W -g -O1 -fsanitize=thread -DURL_OPEN_MS=1500 $PARTS $FAKES "$HERE/test_engine.c" -lm -lpthread -o "$OUT/test_engine.tsan"
    clang $W -g -O1 -fsanitize=thread $PARTS $HEAR -lm -lpthread -o "$OUT/test_hearing.tsan"
    "$OUT/test_engine.tsan"
    "$OUT/test_hearing.tsan"
    ;;
player)
    export CORE_OUT=$OUT/kit
    bash "$CORE/build.sh" host
    [ -f "$CORE_OUT/audio/manifest.tsv" ] || bash "$CORE/build.sh" audio
    clang $W $SAN -c "$HERE/test_player.c" -o "$OUT/test_player.o"
    clang++ $SAN "$OUT/test_player.o" "$CORE_OUT/host/libplayercore.a" "$CORE_OUT/host/empty_tables.o" -lm -lpthread -o "$OUT/test_player"
    rm -rf "$OUT/work"; mkdir -p "$OUT/work"
    "$OUT/test_player" "$CORE_OUT/audio/lib" "$OUT/work"
    # the player with a services part played by the test
    clang $W $SAN -Dout_new=t_out_new -Dout_install_guard=t_guard -c "$ENG/player.c" -o "$OUT/player.t.o"
    clang $W $SAN -c "$HERE/test_services.c" -o "$OUT/test_services.o"
    clang++ $SAN "$OUT/test_services.o" "$OUT/player.t.o" "$CORE_OUT/host/libplayercore.a" "$CORE_OUT/host/empty_tables.o" -lm -lpthread -o "$OUT/test_services"
    rm -rf "$OUT/work"; mkdir -p "$OUT/work"
    "$OUT/test_services" "$CORE_OUT/audio/lib" "$OUT/work"
    ;;
bench)
    clang $W -O2 $DSP "$HERE/bench_dsp.c" -lm -lpthread -o "$OUT/bench_dsp"
    zig cc $W $MIPS -static $DSP "$HERE/bench_dsp.c" -lm -lpthread -o "$OUT/bench_dsp.mips"
    "$OUT/bench_dsp"
    ;;
*) sed -n 2,7p "$0"; exit 2 ;;
esac
