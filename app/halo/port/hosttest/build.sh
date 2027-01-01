#!/bin/sh
# Build the host-side UI test harness (halo-hosttest, assignment 3 item 7).
#
#   app/halo/port/hosttest/build.sh
#
# Uses the repo's own build.sh host --compile-only to stage the vendored Halo tree,
# apply app/halo/port/patches/*.patch and compile every normal port source for host
# in an isolated build directory. Then recompiles halo_hiby.cpp with
# -DHALO_HIBY_NO_MAIN (so the harness supplies main) and links hosttest/*.cpp plus
# all other port objects and the host display stub into <work>/halo-hosttest.
#
# Env:
#   HIBY_HOSTTEST_WORK  work/build/output directory (default ${TMPDIR:-/tmp}/halo-hosttest)
#   HIBY_BUILD_DIR      forwarded to build.sh (default $HIBY_HOSTTEST_WORK/build)
#   CC, CXX             host C/C++ compilers (default cc, c++)
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../../../.." && pwd)
PORT="$ROOT/app/halo/port"

WORK="${HIBY_HOSTTEST_WORK:-${TMPDIR:-/tmp}/halo-hosttest}"
HIBY_BUILD_DIR="${HIBY_BUILD_DIR:-$WORK/build}"
export HIBY_BUILD_DIR

mkdir -p "$WORK" "$WORK/obj"
"$PORT/build.sh" host --compile-only

STAGE="$HIBY_BUILD_DIR/stage/host"
HALO="$STAGE/app/halo/vendor/Halo/src"
SHIM="$STAGE/app/halo/vendor/shim"
HOST_DIR="$PORT/host"

CC="${CC:-cc}"
CXX="${CXX:-c++}"
CFLAGS="-O2 -g -pthread -std=gnu11"
CXXFLAGS="-std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO -Wno-unknown-pragmas -Wno-ignored-pragmas"
INCS="-I $SHIM -I $HALO -I $HOST_DIR -I $PORT -I $PORT/ui -I $PORT/assets"

# Recompile halo_hiby.cpp without main so the harness can provide main().
"$CXX" $CXXFLAGS $INCS -DHALO_HIBY_NO_MAIN -c "$PORT/halo_hiby.cpp" -o "$WORK/obj/halo_hiby_nomain.o"

OBJS=""
for f in "$HERE"/*.cpp; do
  [ -f "$f" ] || continue
  base=$(basename "$f" .cpp)
  obj="$WORK/obj/hosttest_$base.o"
  "$CXX" $CXXFLAGS $INCS -c "$f" -o "$obj"
  OBJS="$OBJS $obj"
done

# Every object built by build.sh host --compile-only except halo_hiby.cpp (replaced above).
LINKOBJS=""
for f in "$HIBY_BUILD_DIR/host/obj"/*.o; do
  case "$(basename "$f")" in
    obj_app_halo_port_halo_hiby.cpp.o) continue ;;
  esac
  LINKOBJS="$LINKOBJS $f"
done

"$CXX" $CXXFLAGS $OBJS $LINKOBJS "$WORK/obj/halo_hiby_nomain.o" -lm -lpthread -o "$WORK/halo-hosttest"
echo "build.sh: linked $WORK/halo-hosttest"
