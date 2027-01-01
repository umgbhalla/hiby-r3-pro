#!/bin/sh
# Builds core/output for the host and the device and runs its tests.
#   sh app/core/output/test/run.sh [WORKDIR]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(dirname "$here")
out=${1:-$(mktemp -d)}
mkdir -p "$out"
W="-Wall -Wextra -Wpedantic -Werror -std=c11 -I$src/../include"

echo "== host, ASan and UBSan"
clang $W -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
      "$src"/*.c "$here"/mock_kernel.c "$here"/test_output.c -o "$out/test_output" -lpthread
"$out/test_output" "$out"

echo "== host, ThreadSanitizer, the thread test"
clang $W -g -O1 -fsanitize=thread \
      "$src"/*.c "$here"/mock_kernel.c "$here"/test_output.c -o "$out/test_tsan" -lpthread
"$out/test_tsan" "$out" threads

echo "== mips"
M="-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -fno-sanitize=undefined -ffunction-sections -fdata-sections"
mkdir -p "$out/mips"
for f in "$src"/*.c; do
    zig cc $W $M -c "$f" -o "$out/mips/$(basename "$f" .c).o"
done
zig cc $W $M -static -Wl,--gc-sections -s "$src"/*.c "$here"/mock_kernel.c "$here"/test_output.c \
    -o "$out/mips/test_output" -lpthread
ls -l "$out/mips/test_output"
echo "OK"
