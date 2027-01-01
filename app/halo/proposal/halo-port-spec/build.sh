#!/bin/sh
# PROPOSAL, UNBUILT — exact zig c++ static mipsel build for the Halo HiBy R3 Pro port.
# NOT EXECUTED by the analysis swarm; claude owns the real build/test.
# See docs/halo-port/PORT-SPEC.md §4.
set -eu

ROOT="$(cd "$(dirname "$0")/../../../.." && pwd)"
HALO="$ROOT/app/halo/vendor/Halo/src"
SHIM="$ROOT/app/halo/vendor/shim"          # after copying proposal shim over it
SKETCH="$ROOT/app/halo/sketch"
PORT="$ROOT/app/halo/src"
OUT="$ROOT/app/halo/build"
TINY="$ROOT/third_party/hw/tierce-cf/third_party/tinyalsa"
mkdir -p "$OUT"

# Optional tinyalsa C objects (skip if the port uses raw ALSA ioctls instead).
TINY_OBJS=""
if [ "${USE_TINYALSA:-1}" = "1" ]; then
  for f in pcm pcm_hw pcm_plugin mixer mixer_hw mixer_plugin snd_card_plugin limits; do
    zig cc -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -O2 -static \
      -I "$TINY/include" -c "$TINY/src/$f.c" -o "$OUT/tiny_$f.o"
    TINY_OBJS="$TINY_OBJS $OUT/tiny_$f.o"
  done
fi

# Core + port + sketch. Do NOT define __EMSCRIPTEN__/HALO_ROUND/HALO_SQUARE.
# shellcheck disable=SC2086
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 \
  -std=gnu++17 -pthread \
  -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -I "$SHIM" -I "$HALO" -I "$SKETCH" -I "$PORT" -I "$TINY/include" \
  -Wno-unknown-pragmas -Wno-ignored-pragmas \
  "$HALO/halo_draw.cpp" "$HALO/halo_ui.cpp" "$HALO/halo_list.cpp" \
  "$HALO/halo_nav.cpp" "$HALO/halo_roll.cpp" \
  "$PORT/halo_hiby.cpp" \
  "$SKETCH/src/halo_assets.cpp" \
  "$PORT/hiby_sketch.cpp" \
  $TINY_OBJS \
  -lm -o "$OUT/hibyui"

echo "built: $OUT/hibyui"
