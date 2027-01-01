#!/bin/sh
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
LVGL="$ROOT/third_party/lvgl"
SRCS=$(find "$LVGL/src" -name '*.c')
zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 \
  -I "$ROOT/app/player" -I "$LVGL" -DLV_CONF_INCLUDE_SIMPLE \
  $SRCS "$ROOT/app/player/port/disp.c" "$ROOT/app/player/port/indev.c" "$ROOT/app/player/main.c" \
  -lm -o "$ROOT/app/player/player"
echo "built: $ROOT/app/player/player"
