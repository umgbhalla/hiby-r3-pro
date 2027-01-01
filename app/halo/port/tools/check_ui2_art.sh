#!/bin/sh
# Reproducible check for the UI2 compact art:
#   1. regenerate ui2_art.{h,cpp} with python3 -I (stdlib only) into a temp dir
#   2. compare byte-for-byte with the checked-in app/halo/port/ui/ui2_art.*
#   3. compile + run verify_ui2_art.cpp against the generated files: layout,
#      span bounds, decode, hashes, total art < 2 MB (static_assert + runtime)
#   4. also build a -fsanitize=address,undefined copy and a mipsel compile-only
#      object via zig if available (device ABI, static link check)
#
# Usage: app/halo/port/tools/check_ui2_art.sh [--no-mips]
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../../../.." && pwd)
PORT="$ROOT/app/halo/port"
SRC="$PORT/ui/ui2_art_src"
OUT="$PORT/ui"
TMP="${TMPDIR:-/tmp}/ui2-art-check.$$"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT

echo "== generate (python3 -I, deterministic) =="
python3 -I "$HERE/ui2_assets.py" --src "$SRC" --out "$TMP" --list --bin "$TMP/ui2_art.bin"

echo "== compare with checked-in files =="
cmp "$TMP/ui2_art.h" "$OUT/ui2_art.h"
cmp "$TMP/ui2_art.cpp" "$OUT/ui2_art.cpp"
echo "ui2_art.h and ui2_art.cpp match the generator output (sha256):"
sha256sum "$OUT/ui2_art.h" "$OUT/ui2_art.cpp" 2>/dev/null || shasum -a 256 "$OUT/ui2_art.h" "$OUT/ui2_art.cpp"

echo "== host verify (strict C++17) =="
CXX="${CXX:-c++}"
"$CXX" -std=gnu++17 -O2 -Wall -Wextra -Werror -I "$OUT" \
  "$HERE/verify_ui2_art.cpp" "$OUT/ui2_art.cpp" -o "$TMP/verify_ui2_art"
"$TMP/verify_ui2_art"

echo "== host verify (ASan + UBSan) =="
"$CXX" -std=gnu++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
  -Wall -Wextra -Werror -I "$OUT" \
  "$HERE/verify_ui2_art.cpp" "$OUT/ui2_art.cpp" -o "$TMP/verify_ui2_art_san"
"$TMP/verify_ui2_art_san"

if [ "${1:-}" != "--no-mips" ] && command -v zig >/dev/null 2>&1; then
  echo "== mipsel compile-only (device ABI) =="
  zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -std=gnu++17 \
    -Wall -Wextra -Werror -I "$OUT" -c "$OUT/ui2_art.cpp" -o "$TMP/ui2_art_mipsel.o"
  ls -l "$TMP/ui2_art_mipsel.o" | awk '{print "ui2_art_mipsel.o size=" $5 " bytes"}'
  echo "RESULT: PASS (host + sanitizers + mips compile)"
else
  echo "RESULT: PASS (host + sanitizers)"
fi
