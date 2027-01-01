#!/usr/bin/env bash
# Builds and tests app/core. Owner: core-testkit. Usage:
#   app/core/build.sh host     host programs, ASan + UBSan
#   app/core/build.sh plain    host programs, -O2, no sanitizers (timing, memory)
#   app/core/build.sh mips     device programs, static MIPS32r2
#   app/core/build.sh audio    generate the test audio (needs ffmpeg)
#   app/core/build.sh test     host + audio + every host test
#   app/core/build.sh fuzz [iterations] [seed] [target]
#   app/core/build.sh size     plain + mips, size and peak memory report
#   app/core/build.sh all      host, mips, audio, test, fuzz, size
# Each variant makes $CORE_OUT/VARIANT/libplayercore.a and $CORE_OUT/VARIANT/bin/corecli.
# Output goes to $CORE_OUT (default $TMPDIR/hiby-core), audio to $CORE_AUDIO.
# Nothing here touches a device.
set -u
CORE=$(cd "$(dirname "$0")" && pwd)
# A build host, when this checkout has one (third_party/remote/run, git-ignored). REMOTE_BUILD=off builds here.
REMOTE=$CORE/../../third_party/remote/run
if [ "${REMOTE_BUILD:-}" != off ] && [ -x "$REMOTE" ] && [ -n "${CORE_OUT:-}" ]; then
    "$REMOTE" bash "$CORE/build.sh" "$@"; c=$?
    [ $c -ne 97 ] && exit $c
    echo "build host not reachable: building here" >&2
fi
OUT=${CORE_OUT:-${TMPDIR:-/tmp}/hiby-core}
AUDIO=${CORE_AUDIO:-$OUT/audio}
JOBS=${JOBS:-8}
DIRS="decode_lossless decode_lossy dsd output engine library services"
PROGS="corecli test_decoders test_safety test_engine test_library test_player test_e2e fuzz"
WARN="-Wall -Wextra -Wpedantic -Werror"
MIPS="-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4"
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"

flags() { # variant
    case $1 in
    host)  CC="clang";  CXX="clang++"; CF="-g -O1 $SAN"; LF="$SAN"; AR="ar" ;;
    plain) CC="clang";  CXX="clang++"; CF="-O2"; LF=""; AR="ar" ;;
    mips)  CC="zig cc $MIPS"; CXX="zig c++ $MIPS"; AR="zig ar"
           CF="-O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections"
           LF="-static -Wl,--gc-sections -s" ;;
    esac
}

# Is the object older than its source, any header, or any third-party file?
stale() { # obj src
    [ ! -f "$1" ] && return 0
    [ "$2" -nt "$1" ] && return 0
    [ -n "$(find "$CORE" \( -name '*.h' -o -path '*/third_party/*' -o -name build.sh \) -newer "$1" -print 2>/dev/null | head -1)" ]
}

# The -I paths in a build.flags may be written from the package folder or from the
# repository root. Print the flags with absolute paths.
tpflags() { # package-dir
    local w p
    [ -f "$1/build.flags" ] || return 0
    for w in $(cat "$1/build.flags"); do
        case $w in
        -I/*) ;;
        -I*) p=${w#-I}
             if [ -d "$1/$p" ]; then w="-I$1/$p"; else w="-I$CORE/../../$p"; fi ;;
        esac
        printf '%s ' "$w"
    done
}

compile() { # obj src compiler flags...
    local obj=$1 src=$2; shift 2
    stale "$obj" "$src" || return 0
    rm -f "$obj"
    if ! $* -c "$src" -o "$obj" >"$obj.log" 2>&1; then echo "$src" >>"$FAILED"; fi
    return 0
}

renice -n 10 -p $$ >/dev/null 2>&1 || true   # other work shares this machine

throttle() { while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do sleep 0.05; done; }

has() { # symbol
    grep -qE " [TDRSBWV] _?$1\$" "$B/symbols"
}

build() { # variant
    local v=$1 d f o inc tp extra std cc
    flags "$v"
    TPSAN=""; [ "$v" = host ] && TPSAN="-fsanitize-recover=undefined"
    B=$OUT/$v; FAILED=$B/failed
    mkdir -p "$B/obj" "$B/tp" "$B/bin"
    : >"$FAILED"
    # our own files see every third-party header as a system header
    inc="-I$CORE/include"
    for tp in "$CORE"/third_party/*/; do
        [ -d "$tp" ] || continue
        inc="$inc -isystem ${tp%/}"
        for extra in $(tpflags "${tp%/}"); do
            case $extra in -I*) inc="$inc -isystem ${extra#-I}" ;; esac
        done
    done
    [ -d "$CORE/third_party" ] && inc="$inc -isystem $CORE/third_party"

    local objs=()
    for d in $DIRS; do
        for f in "$CORE/$d"/*.c "$CORE/$d"/*.cpp; do
            [ -f "$f" ] || continue
            case $(basename "$f") in test_*|*_test.c|*_test.cpp) continue ;; esac
            o=$B/obj/${d}__$(basename "$f").o
            extra=""; [ -f "$CORE/$d/build.flags" ] && extra=$(cat "$CORE/$d/build.flags")
            # a file that includes third-party code may need that package's flags
            case $f in
            *.cpp) cc="$CXX -std=c++17 -fno-exceptions -fno-rtti" ;;
            *)     cc="$CC -std=c11" ;;
            esac
            throttle
            compile "$o" "$f" $cc $WARN $CF $inc "-I$CORE/$d" $extra &
            objs+=("$o")
        done
    done
    # third-party sources, unless somebody #includes them
    if [ -d "$CORE/third_party" ]; then
        while IFS= read -r f; do
            [ -n "$f" ] || continue
            if grep -rqsE "^[[:space:]]*#[[:space:]]*include[[:space:]]+\"([^\"]*/)?$(basename "$f")\"" "$CORE" --include='*.c' --include='*.cpp' --include='*.h'; then continue; fi
            tp=${f#"$CORE/third_party/"}; d=${tp%%/*}
            extra=$(tpflags "$CORE/third_party/$d")
            o=$B/tp/$(echo "$tp" | tr / _).o
            case $f in
            *.cpp) cc="$CXX -std=c++17 -fno-exceptions -fno-rtti" ;;
            *)     cc="$CC -std=c11 -D_DEFAULT_SOURCE" ;;
            esac
            throttle
            # only its own headers: packages have files with the same names
            # undefined arithmetic inside third-party code is listed, not fatal (ours stays fatal)
            compile "$o" "$f" $cc -w $CF $TPSAN $extra "-I$CORE/third_party/$d" "-I$CORE/include" &
            objs+=("$o")
        done < <(find "$CORE/third_party" \( -name '*.c' -o -name '*.cpp' \) | sort)
    fi
    wait

    local have=()
    for o in ${objs[@]+"${objs[@]}"}; do [ -f "$o" ] && have+=("$o"); done
    # The library is libplayercore.a. libcore.a is its old name, still used by app/halo/port/build.sh.
    rm -f "$B/libplayercore.a" "$B/libcore.a"
    : >"$B/symbols"
    if [ ${#have[@]} -gt 0 ]; then
        $AR rcs "$B/libplayercore.a" "${have[@]}"
        ln -s libplayercore.a "$B/libcore.a"
        nm "${have[@]}" >"$B/symbols" 2>/dev/null
    fi

    # Which parts exist? The test programs skip (and say so) what is missing.
    local defs="" missing="" s
    for s in dec_open:DEC dec_lossless:LOSSLESS dec_lossy:LOSSY dec_dsd:DSD mp4_open:MP4 \
             dsd2pcm_new:DSDCONV dsd_iso_tracks:DSDISO out_new:OUTPUT out_sink_wav:WAVSINK \
             out_sink_null:NULLSINK out_mixer_null:NULLMIXER eng_new:ENGINE lib_open:LIBRARY \
             cfg_init:SETTINGS pl_init:PLAYER; do
        if has "${s%:*}"; then defs="$defs -DHAVE_${s#*:}=1"; else defs="$defs -DHAVE_${s#*:}=0"; missing="$missing ${s%:*}"; fi
    done
    echo "$missing" >"$B/missing"
    # empty tables for decoder directories that are not there yet, so dec_open links
    {
        echo '#include "decoder.h"'
        echo 'int tk_empty_tables;'
        for s in dec_lossless dec_lossy dec_dsd; do
            has $s || echo "const dec_ops *const $s[] = { NULL };"
        done
    } >"$B/empty_tables.c"
    $CC -std=c11 $WARN $CF -I"$CORE/include" -c "$B/empty_tables.c" -o "$B/empty_tables.o" || echo empty_tables >>"$FAILED"

    local libs=""; [ -f "$B/libplayercore.a" ] && libs="$B/libplayercore.a"
    local link="$CC"; ls "$B"/obj/*.cpp.o >/dev/null 2>&1 && link="$CXX"
    local tk="$B/tk.o"
    compile "$tk" "$CORE/test/tk.c" $CC -std=c11 $WARN $CF -I"$CORE/include" -I"$CORE/test" $defs
    rm -f "$B"/bin/*
    for s in $PROGS; do
        o=$B/$s.o; rm -f "$o"
        compile "$o" "$CORE/test/$s.c" $CC -std=c11 $WARN $CF -I"$CORE/include" -I"$CORE/test" $defs
        [ -f "$o" ] || continue
        if ! $link $LF "$o" "$tk" $libs "$B/empty_tables.o" -lm -lpthread -o "$B/bin/$s" >"$B/$s.link.log" 2>&1; then
            echo "link:$s" >>"$FAILED"
        fi
    done
    # every object must link together: catches a missing symbol that no test happens to use
    if [ $v = mips ] && [ -f "$B/libplayercore.a" ] && [ -f "$B/corecli.o" ]; then
        if ! $link $LF "$B/corecli.o" "$tk" -Wl,--whole-archive "$B/libplayercore.a" -Wl,--no-whole-archive \
             "$B/empty_tables.o" -lm -lpthread -o "$B/whole" >"$B/whole.link.log" 2>&1; then
            echo "link:whole" >>"$FAILED"
        fi
    fi

    echo "== $v: ${#have[@]} objects, $(ls "$B/bin" | wc -l | tr -d ' ') programs"
    [ -n "$missing" ] && echo "   not there yet:$missing"
    if [ -s "$FAILED" ]; then
        echo "   FAILED: $(grep -c . "$FAILED"), first ones:"
        head -8 "$FAILED" | while IFS= read -r f; do
            case $f in
            link:*) echo "   -- $f"; grep -vE '^ *$' "$B/${f#link:}.link.log" | head -15 ;;
            *) echo "   -- $f"
               o=$(find "$B" -name "*$(basename "$f").o.log" | head -1)
               [ -n "$o" ] && grep -E 'error|warning' "$o" | head -8 ;;
            esac
        done
        return 1
    fi
    return 0
}

audio() {
    build plain >/dev/null
    bash "$CORE/test/gen_audio.sh" "$AUDIO" "$OUT"
}

run_tests() {
    local rc=0 t
    build host || rc=1
    { [ -f "$AUDIO/manifest.tsv" ] && [ -d "$AUDIO/e2e" ]; } || audio || return 1
    export ASAN_OPTIONS=${ASAN_OPTIONS:-abort_on_error=0:allocator_may_return_null=1:max_allocation_size_mb=64}
    export UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1
    for t in test_decoders test_safety test_engine test_library test_player test_e2e; do
        if [ ! -x "$OUT/host/bin/$t" ]; then echo "== $t: NOT BUILT"; rc=1; continue; fi
        rm -rf "$OUT/work/$t"; mkdir -p "$OUT/work/$t"
        echo "== $t"
        "$OUT/host/bin/$t" "$AUDIO" "$OUT/work/$t" || { echo "== $t: FAILED (exit $?)"; rc=1; }
    done
    return $rc
}

fuzz() { # iterations seed [target]
    build host >/dev/null || true
    [ -f "$AUDIO/manifest.tsv" ] || audio || return 1
    export ASAN_OPTIONS=${ASAN_OPTIONS:-abort_on_error=0:allocator_may_return_null=1:max_allocation_size_mb=64}
    export UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=0
    [ -x "$OUT/host/bin/fuzz" ] || { echo "fuzz: NOT BUILT"; return 1; }
    local rc=0 t
    for t in ${3:-$("$OUT/host/bin/fuzz" --list)}; do
        mkdir -p "$OUT/work/fuzz/$t"
        "$OUT/host/bin/fuzz" "$t" "$AUDIO" "$OUT/work/fuzz/$t" "${1:-2000}" "${2:-1}" >"$OUT/work/fuzz/$t.log" 2>&1
        local r=$?
        if [ $r -eq 0 ]; then tail -1 "$OUT/work/fuzz/$t.log"
        else echo "fuzz $t: FAILED (exit $r), log $OUT/work/fuzz/$t.log"; grep -m8 -E 'ERROR|runtime error|SUMMARY|fuzz:|#[0-4] ' "$OUT/work/fuzz/$t.log"; rc=1; fi
        # third-party arithmetic that C leaves undefined: each place once
        grep -h 'runtime error:' "$OUT/work/fuzz/$t.log" | grep third_party | sed "s|.*/third_party/|   undefined in third_party/|; s|: runtime error:|:|" |
            awk -F: '!seen[$1":"$2]++' | head -12
    done
    return $rc
}

report() {
    build plain; build mips
    [ -f "$AUDIO/manifest.tsv" ] || audio
    bash "$CORE/test/report.sh" "$OUT" "$AUDIO"
}

case ${1:-all} in
host|plain|mips) build "$1" ;;
audio) audio ;;
test)  run_tests ;;
fuzz)  fuzz "${2:-}" "${3:-}" "${4:-}" ;;
size)  report ;;
all)   rc=0; build host || rc=1; build mips || rc=1; audio || rc=1; run_tests || rc=1; fuzz || rc=1; report || rc=1; exit $rc ;;
*)     sed -n 2,16p "$0"; exit 2 ;;
esac
