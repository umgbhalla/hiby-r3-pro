#!/bin/sh
# Compiles the third-party sources of decode_lossy into $OUT/libtp.a, the same way
# app/core/build.sh does (build.flags are relative to the package directory).
# usage: build_third_party.sh OUT CC... (the compiler and its flags)
set -e
OUT=$1; shift
TP=$(cd "$(dirname "$0")/../../third_party" && pwd)
mkdir -p "$OUT"
inc=""
for d in "$TP"/*/; do inc="$inc -isystem ${d%/}"; done
objs=""
for lib in libogg libvorbis libopus libxaac; do
  f=$(cd "$TP/$lib" && sed "s|-I\([^/]\)|-I$TP/$lib/\1|g" build.flags)
  for c in $(cd "$TP/$lib" && find . -name '*.c' | sort); do
    o="$OUT/$lib-$(basename "$c" .c).o"
    "$@" -std=c11 -D_DEFAULT_SOURCE -w $inc "-I$TP/$lib" $f -c "$TP/$lib/$c" -o "$o"
    objs="$objs $o"
  done
done
rm -f "$OUT/libtp.a"
${AR:-ar} rcs "$OUT/libtp.a" $objs
