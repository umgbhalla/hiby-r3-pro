#!/bin/sh
# HiBy R3 Pro Halo port build script.
#
#   ./build.sh host [--display=auto|host] [--core] [--compile-only]
#   ./build.sh mips [--display=auto|real|host] [--core] [--compile-only]
#   ./build.sh all  [--display=auto|real|host] [--core] [--compile-only]
#   ./build.sh smoke                 # host smoke run + mips static smoke link
#
# Host target: native clang/gcc, always links the in-memory host display stub.
# Mips target: zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static,
#   using app/halo/port/hiby_display.c when present (auto), else the host display stub.
#
# Env:
#   HIBY_DISPLAY_SRC=auto|real|host   (same as --display; default auto)
#   HIBY_CORE=0|1                     1: core adapter + app/core (default 0: fake data)
#   CORE_OUT=<dir>                    app/core build output (default $TMPDIR/hiby-core)
#   HIBY_CORE_LIB=<path>              libcore.a path override for HIBY_CORE=1
#   HIBY_CORE_BUILD=1                 build app/core automatically when libcore.a is missing
#   HIBY_CORE_VARIANT=plain|host|mips host default plain (falls back to host);
#                                     mips default mips
#   HIBY_BUILD_DIR=<dir>              (default app/halo/build)
#   HIBY_SHIM_DIR=<dir>               override the Linux shim directory
#   HIBY_EXTRA_SOURCES="a.cpp b.c"    extra source files appended to the link
#   HIBY_VERBOSE=1                    echo every compiler/linker command
#   CC, CXX, ZIG                      host C/C++ compilers and zig (default cc, c++, zig)
#
# The vendored Halo tree (app/halo/vendor) is NEVER edited. Each build copies it to
# $HIBY_BUILD_DIR/stage/app/halo/vendor, applies app/halo/port/patches/*.patch (if any)
# to that copy, and adds the HALO_BOARD_HIBY branch to the staged halo_board.h (unless a
# patch already added it). Sources are compiled from the staged Halo core + all existing
# sources under app/halo/port (ui/, assets/, root; tests/host/patches/reports excluded).
set -eu

usage() {
  sed -n '2,/^set -eu$/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'
}

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
PORT="$ROOT/app/halo/port"
VENDOR="$ROOT/app/halo/vendor"
PATCH_DIR="$PORT/patches"
HOST_DIR="$PORT/host"
BUILD="${HIBY_BUILD_DIR:-$ROOT/app/halo/build}"
STAGE=""

TARGET=all
DISPLAY_SRC="${HIBY_DISPLAY_SRC:-auto}"
COMPILE_ONLY=0
CORE_MODE=0
case "${HIBY_CORE:-0}" in
  0|''|false|no|off) CORE_MODE=0 ;;
  1|true|yes|on) CORE_MODE=1 ;;
  *) echo "build.sh: bad HIBY_CORE='$HIBY_CORE' (0|1)" >&2; exit 2 ;;
esac

while [ $# -gt 0 ]; do
  case "$1" in
    host|mips|all|smoke) TARGET="$1" ;;
    --display=*) DISPLAY_SRC="${1#*=}" ;;
    --display)
      shift
      [ $# -gt 0 ] || { echo "build.sh: --display needs a value" >&2; exit 2; }
      DISPLAY_SRC="$1"
      ;;
    --core) CORE_MODE=1 ;;
    --compile-only|-c) COMPILE_ONLY=1 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "build.sh: unknown argument: $1" >&2; usage >&2; exit 2 ;;
  esac
  shift
done
case "$DISPLAY_SRC" in
  auto|real|host) ;;
  *) echo "build.sh: bad display source '$DISPLAY_SRC' (auto|real|host)" >&2; exit 2 ;;
esac

ZIG="${ZIG:-zig}"
HOST_CC="${CC:-cc}"
HOST_CXX="${CXX:-c++}"
ZIG_TARGET="mipsel-linux-musleabihf"
ZIG_CPU="-mcpu=mips32r2+nomadd4"

VERBOSE="${HIBY_VERBOSE:-0}"
run() {
  if [ "$VERBOSE" = 1 ]; then
    printf '+'
    for a in "$@"; do printf ' %s' "$a"; done
    printf '\n'
  fi
  "$@" || { rc=$?; echo "build.sh: command failed ($rc): $*" >&2; exit $rc; }
}

die() { echo "build.sh: $*" >&2; exit 1; }

# Apply one unified diff to whichever staged root/prefix matches (patches are rooted at
# vendor/Halo, vendor, or the repo root). The vendor tree is never modified in place.
apply_patch_file() {
  p="$1"
  for d in "$STAGE" "$STAGE/app/halo" "$STAGE/app/halo/vendor" \
           "$STAGE/app/halo/vendor/Halo" "$STAGE/app/halo/vendor/Halo/src" \
           "$STAGE/app/halo/vendor/shim"; do
    [ -d "$d" ] || continue
    s=0
    while [ $s -le 7 ]; do
      if patch -C -f -s -N -p$s -d "$d" -i "$p" >/dev/null 2>&1; then
        echo "  patch $(basename "$p") (-p$s in ${d#$STAGE/})"
        patch -f -s -N -p$s -d "$d" -i "$p" >/dev/null || die "patch failed: $p"
        return 0
      fi
      s=$((s + 1))
    done
  done
  echo "build.sh: could not apply patch $p" >&2
  patch -C -f -p1 -d "$STAGE/app/halo/vendor/Halo" -i "$p" || true
  die "patch failed: $p"
}

is_linux_shim() {
  [ -f "$1/Arduino.h" ] && grep -q "CLOCK_MONOTONIC\|inline uint32_t millis" "$1/Arduino.h"
}

# Stage vendor (never edit the originals), apply port/patches/*.patch, ensure the board
# branch, and pick the Linux shim. One stage per target keeps concurrent host/mips runs apart.
prepare_tree() {
  STAGE="$BUILD/stage/$1"
  rm -rf "$STAGE"
  mkdir -p "$STAGE/app/halo"
  cp -RL "$VENDOR" "$STAGE/app/halo/vendor"   # -L: VENDOR may be a link, and the original must not be patched through it
  STAGED_VENDOR="$STAGE/app/halo/vendor"
  HALO="$STAGED_VENDOR/Halo/src"

  if [ -d "$PATCH_DIR" ]; then
    for p in "$PATCH_DIR"/*.patch "$PATCH_DIR"/*.diff; do
      [ -f "$p" ] || continue
      apply_patch_file "$p"
    done
  fi

  if ! grep -q 'HALO_BOARD_HIBY' "$HALO/halo_board.h"; then
    awk '
      { if (!done && $0 ~ /^#elif defined\(HALO_WEB_BOARD_P4\)/) {
          print "#elif defined(HALO_BOARD_HIBY)  // added by app/halo/port/build.sh (staged copy only)";
          print "#include \"board.h\"";
          done = 1;
        }
        print
      }
      END { if (!done) exit 1 }
    ' "$HALO/halo_board.h" > "$HALO/halo_board.h.tmp" || die "cannot insert HALO_BOARD_HIBY branch in staged halo_board.h"
    mv "$HALO/halo_board.h.tmp" "$HALO/halo_board.h"
  fi
  # If the branch points at ports/hiby_r3pro/board.h, put our board.h there in the staged copy.
  if grep -q 'ports/hiby_r3pro/board.h' "$HALO/halo_board.h"; then
    mkdir -p "$HALO/ports/hiby_r3pro"
    cp "$PORT/board.h" "$HALO/ports/hiby_r3pro/board.h"
  fi

  SHIM="$STAGED_VENDOR/shim"
  if [ -n "${HIBY_SHIM_DIR:-}" ]; then
    SHIM="$HIBY_SHIM_DIR"
    is_linux_shim "$SHIM" || die "HIBY_SHIM_DIR=$SHIM is not the Linux shim (Arduino.h missing millis/CLOCK_MONOTONIC)"
  elif is_linux_shim "$SHIM"; then
    : # vendor/shim already holds the Linux shim (or a patch updated it)
  elif is_linux_shim "$PORT/shim"; then
    cp "$PORT"/shim/* "$SHIM"/
  elif is_linux_shim "$ROOT/app/halo/proposal/halo-shim"; then
    cp "$ROOT/app/halo/proposal/halo-shim"/*.h "$SHIM"/
    echo "build.sh: note: vendored vendor/shim is still the browser shim; staged app/halo/proposal/halo-shim into build stage" >&2
  else
    die "no Linux shim found (vendor/shim is browser-only, port/shim and proposal/halo-shim are missing)"
  fi
}

# Sources for a normal build: staged Halo core + all existing port sources (excluding the
# display backend selection, host/, patches/, reports/, hosttest/test dirs).
collect_sources() {
  mode="$1"
  SOURCES=""
  add() { SOURCES="${SOURCES}${SOURCES:+
}$1"; }

  for f in halo_draw.cpp halo_ui.cpp halo_list.cpp halo_nav.cpp halo_roll.cpp; do
    [ -f "$HALO/$f" ] || die "missing vendor Halo source: $HALO/$f"
    add "$HALO/$f"
  done

  port_list=$(find "$PORT" -type f \( -name '*.cpp' -o -name '*.cc' -o -name '*.c' \) \
    ! -path "$PORT/host/*" ! -path "$PORT/patches/*" ! -path "$PORT/reports/*" \
    ! -path "$PORT/hosttest/*" ! -path "$PORT/hosttest*/*" \
    ! -path "$PORT/tests/*" ! -path "$PORT/test/*" ! -path "$PORT/tools/*" \
    ! -path "$PORT/docs/*" ! -path "$PORT/smoke/*" ! -path "$PORT/build/*" \
    ! -name 'hiby_display.c' ! -name 'verify_*' ! -name '*_test.c' ! -name '*_test.cpp' \
    ! -name 'test_*.c' ! -name 'test_*.cpp' | sort)
  for f in $port_list; do
    if [ "$CORE_MODE" = 1 ]; then
      case "${f##*/}" in
        halo_ui_data_fake.cpp) continue ;;
      esac
    fi
    add "$f"
  done

  if [ -n "${HIBY_EXTRA_SOURCES:-}" ]; then
    for f in $HIBY_EXTRA_SOURCES; do add "$f"; done
  fi

  USE_HOST_STUB=1
  if [ "$mode" = mips ]; then
    case "$DISPLAY_SRC" in
      host) USE_HOST_STUB=1 ;;
      real)
        [ -f "$PORT/hiby_display.c" ] || die "HIBY_DISPLAY_SRC=real but app/halo/port/hiby_display.c is missing"
        USE_HOST_STUB=0 ;;
      auto)
        if [ -f "$PORT/hiby_display.c" ] && [ -f "$PORT/hiby_display.h" ]; then USE_HOST_STUB=0; else USE_HOST_STUB=1; fi ;;
    esac
  else
    if [ "$DISPLAY_SRC" = real ]; then
      die "host target always uses the host display stub (real hiby_display.c is Linux/fbdev only)"
    fi
    USE_HOST_STUB=1
  fi
  if [ "$USE_HOST_STUB" = 1 ]; then
    add "$HOST_DIR/hiby_display_host.c"
    if [ "$mode" = mips ]; then
      echo "build.sh: mips display source: app/halo/port/host/hiby_display_host.c (stub; HIBY_DISPLAY_SRC=$DISPLAY_SRC)" >&2
    fi
  else
    add "$PORT/hiby_display.c"
    echo "build.sh: mips display source: app/halo/port/hiby_display.c" >&2
  fi
}

# Include directories: shim before Halo (HaloClock.h/Arduino.h shadowing); host stub before
# port only when the stub is selected so it supplies hiby_display.h.
make_includes() {
  mode="$1"
  INCS="-I $SHIM -I $HALO"
  if [ "$USE_HOST_STUB" = 1 ]; then INCS="$INCS -I $HOST_DIR"; fi
  INCS="$INCS -I $PORT"
  for d in "$PORT/ui" "$PORT/assets" "$STAGE/app/halo/sketch" "$STAGE/app/halo/sketch/src" \
           "$ROOT/app/halo/sketch" "$ROOT/app/halo/sketch/src"; do
    if [ -d "$d" ]; then INCS="$INCS -I $d"; fi
  done
  if [ "$CORE_MODE" = 1 ]; then INCS="$INCS -I $ROOT/app/core/include"; fi
  HOST_CXXFLAGS="-std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO -Wno-unknown-pragmas -Wno-ignored-pragmas"
  HOST_CFLAGS="-std=gnu11 -O2 -g -pthread"
  MIPS_CXXFLAGS="-std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO -Wno-unknown-pragmas -Wno-ignored-pragmas"
  MIPS_CFLAGS="-std=gnu11 -O2 -g -pthread"
  if [ "$CORE_MODE" = 1 ]; then
    HOST_CXXFLAGS="$HOST_CXXFLAGS -DHALO_UI_DATA_CORE_ADAPTER"
    MIPS_CXXFLAGS="$MIPS_CXXFLAGS -DHALO_UI_DATA_CORE_ADAPTER"
  fi
}

core_out_dir() {
  printf '%s\n' "${CORE_OUT:-${TMPDIR:-/tmp}/hiby-core}"
}

core_lib_path() {
  mode="$1"
  if [ -n "${HIBY_CORE_LIB:-}" ]; then
    printf '%s\n' "$HIBY_CORE_LIB"
    return 0
  fi
  co=$(core_out_dir)
  variant="${HIBY_CORE_VARIANT:-}"
  if [ -z "$variant" ]; then
    if [ "$mode" = host ]; then
      if [ -f "$co/plain/libcore.a" ] || [ ! -f "$co/host/libcore.a" ]; then
        variant=plain
      else
        variant=host
      fi
    else
      variant=mips
    fi
  fi
  printf '%s\n' "$co/$variant/libcore.a"
}

ensure_core_lib() {
  mode="$1"
  co=$(core_out_dir)
  path=$(core_lib_path "$mode")
  if [ ! -f "$path" ] && [ -z "${HIBY_CORE_LIB:-}" ]; then
    case "${HIBY_CORE_BUILD:-0}" in
      1|true|yes|on)
        variant="${HIBY_CORE_VARIANT:-}"
        if [ -z "$variant" ]; then
          if [ "$mode" = host ]; then variant=plain; else variant=mips; fi
        fi
        echo "build.sh: building app/core $variant -> $co/$variant/libcore.a" >&2
        CORE_OUT="$co" bash "$ROOT/app/core/build.sh" "$variant" >&2 || die "app/core build failed ($variant)"
        path="$co/$variant/libcore.a"
        ;;
    esac
  fi
  if [ ! -f "$path" ]; then
    if [ "$mode" = host ]; then hint=plain; else hint=mips; fi
    die "HIBY_CORE=1: missing $path (build it: CORE_OUT=$co app/core/build.sh $hint; or set HIBY_CORE_LIB=<libcore.a> or HIBY_CORE_BUILD=1)"
  fi
  printf '%s\n' "$path"
}

core_link_flags() {
  path="$1"
  flags=""
  case "$path" in
    */host/libcore.a) flags="-fsanitize=address,undefined -fno-sanitize-recover=all" ;;
  esac
  if [ "${HIBY_CORE_SAN:-0}" = 1 ] && [ -z "$flags" ]; then
    flags="-fsanitize=address,undefined -fno-sanitize-recover=all"
  fi
  if [ -n "$flags" ]; then printf '%s\n' "$flags"; fi
}

obj_name() {
  rel="${1#$ROOT/}"
  rel="${rel#$BUILD/}"
  printf 'obj_%s.o' "$(printf '%s' "$rel" | sed 's|[^A-Za-z0-9._-]|_|g')"
}

build_sources() {
  mode="$1"
  collect_sources "$mode"
  make_includes "$mode"
  OBJDIR="$BUILD/$mode/obj"
  OUTDIR="$BUILD/$mode"
  rm -rf "$OBJDIR"
  mkdir -p "$OBJDIR" "$OUTDIR"
  OBJS=""
  count=0
  for src in $SOURCES; do
    [ -f "$src" ] || die "source not found: $src"
    obj="$OBJDIR/$(obj_name "$src")"
    case "$src" in
      *.c)
        if [ "$mode" = host ]; then
          run "$HOST_CC" $HOST_CFLAGS $INCS -c "$src" -o "$obj"
        else
          run "$ZIG" cc -target "$ZIG_TARGET" $ZIG_CPU -static $MIPS_CFLAGS $INCS -c "$src" -o "$obj"
        fi
        ;;
      *)
        if [ "$mode" = host ]; then
          run "$HOST_CXX" $HOST_CXXFLAGS $INCS -c "$src" -o "$obj"
        else
          run "$ZIG" c++ -target "$ZIG_TARGET" $ZIG_CPU -static $MIPS_CXXFLAGS $INCS -c "$src" -o "$obj"
        fi
        ;;
    esac
    OBJS="$OBJS $obj"
    count=$((count + 1))
  done
  echo "build.sh: compiled $count sources for $mode"

  if [ "$COMPILE_ONLY" = 1 ]; then
    echo "build.sh: compile-only: $OBJDIR"
    return 0
  fi

  if [ "$mode" = host ]; then
    if [ "$CORE_MODE" = 1 ]; then
      CORE_LIB=$(ensure_core_lib host)
      CORE_LDFLAGS=$(core_link_flags "$CORE_LIB")
      run "$HOST_CXX" $HOST_CXXFLAGS $CORE_LDFLAGS $OBJS "$CORE_LIB" -lm -o "$OUTDIR/halo_host"
    else
      run "$HOST_CXX" $HOST_CXXFLAGS $OBJS -lm -o "$OUTDIR/halo_host"
    fi
    echo "build.sh: linked $OUTDIR/halo_host"
  else
    if [ "$CORE_MODE" = 1 ]; then
      CORE_LIB=$(ensure_core_lib mips)
      CORE_LDFLAGS=$(core_link_flags "$CORE_LIB")
      run "$ZIG" c++ -target "$ZIG_TARGET" $ZIG_CPU -static -pthread $CORE_LDFLAGS $OBJS "$CORE_LIB" -lm -o "$OUTDIR/hibyui"
    else
      run "$ZIG" c++ -target "$ZIG_TARGET" $ZIG_CPU -static -pthread $OBJS -lm -o "$OUTDIR/hibyui"
    fi
    echo "build.sh: linked $OUTDIR/hibyui"
  fi
}

# Smoke target: generated TU checks board macros, shim and the host display stub; runs on
# host and static-links for mips (not run). Also checks that vendor cores compile in the
# normal target builds separately (run ./build.sh host --compile-only).
run_smoke() {
  prepare_tree smoke
  # smoke uses the host stub unconditionally.
  USE_HOST_STUB=1
  make_includes host
  S="$BUILD/smoke"
  mkdir -p "$S"
  cat > "$S/smoke.cpp" <<'EOF'
#include <Halo.h>
#include <hiby_display.h>
#include <stdio.h>

#ifndef HALO_BOARD_HIBY
#error "HALO_BOARD_HIBY must be defined by the build"
#endif
static_assert(HALO_W == 360, "HALO_W");
static_assert(HALO_H == 480, "HALO_H");
static_assert(HALO_COMPACT == 1, "HALO_COMPACT");
static_assert(HALO_R3PRO == 1, "HALO_R3PRO");
static_assert(HALO_CPU_MHZ == 1000, "HALO_CPU_MHZ");
static_assert(HALO_ROWS == 16, "HALO_ROWS");
static_assert(HALO_BANDS == 30, "HALO_BANDS");
#if defined(HALO_ROUND) || defined(HALO_SQUARE) || defined(HALO_FAST_VEIL)
#error "HALO_ROUND/SQUARE/FAST_VEIL must not be defined for hiby_r3pro"
#endif
static_assert(HALO_PX(0x1234) == 0x1234, "HALO_PX identity");

int main() {
  if (halo_565(0xFF0000) != 0xF800 || halo_565(0xFFFFFF) != 0xFFFF) return 10;
  if (hiby_display_init() != 0) return 11;
  static uint16_t band[4 * 360];
  for (int i = 0; i < 4 * 360; i++) band[i] = 0xF800;
  hiby_display_band(5, 4, 10, 20, band, 360);
  const uint16_t *fb = hiby_display_host_fb();
  if (fb[5 * HIBY_W + 10] != 0xF800 || fb[8 * HIBY_W + 20] != 0xF800) return 12;
  if (fb[5 * HIBY_W + 9] != 0 || fb[9 * HIBY_W + 10] != 0) return 13;
  /* white pixel -> XRGB white in the 180-degree rotated shadow */
  static uint16_t w[16 * 360];
  for (int i = 0; i < 16 * 360; i++) w[i] = 0xFFFF;
  hiby_display_band(0, 16, 0, 0, w, 360);
  const uint32_t *sh = hiby_display_shadow();
  if (sh[(HIBY_H - 1) * HIBY_W + (HIBY_W - 1)] != 0xFFFFFFu) return 14;

  HibyDisplayStats st;
  hiby_display_stats(&st);
  if (st.presents != 0) return 15;
  hiby_display_present();
  hiby_display_stats(&st);
  if (st.presents != 1 || st.index[0] != 1) return 16;
  hiby_display_present();
  hiby_display_stats(&st);
  if (st.presents != 1) return 17; /* clean frame: no present */

  if (hiby_display_sleep(1) != 0 || hiby_display_host_sleeping() != 1) return 18;
  hiby_display_present();
  hiby_display_stats(&st);
  if (st.presents != 1) return 19; /* asleep: presents held back */
  if (hiby_display_sleep(0) != 1 || hiby_display_host_sleeping() != 0) return 20;
  hiby_display_backlight(200);
  if (hiby_display_host_backlight_level() != 200) return 21;
  hiby_display_invalidate();
  if (hiby_display_host_invalidates() != 1) return 22;
  hiby_display_present();
  hiby_display_stats(&st);
  if (st.presents != 2) return 23;

  printf("smoke: ok HALO_W=%d HALO_H=%d HALO_BANDS=%d HALO_PX=identity host-stub=ok\n",
         HALO_W, HALO_H, HALO_BANDS);
  return 0;
}
EOF
  SMOKE_INCS="-I $SHIM -I $HALO -I $HOST_DIR -I $PORT -I $PORT/ui -I $PORT/assets"
  # host smoke
  run "$HOST_CXX" $HOST_CXXFLAGS $SMOKE_INCS -c "$S/smoke.cpp" -o "$S/smoke_host.o"
  run "$HOST_CC" $HOST_CFLAGS -I "$HOST_DIR" -c "$HOST_DIR/hiby_display_host.c" -o "$S/stub_host.o"
  run "$HOST_CXX" -pthread "$S/smoke_host.o" "$S/stub_host.o" -lm -o "$S/smoke_host"
  echo "build.sh: running $S/smoke_host"
  "$S/smoke_host"
  # mips smoke (compile + static link, not run)
  run "$ZIG" c++ -target "$ZIG_TARGET" $ZIG_CPU -static $MIPS_CXXFLAGS $SMOKE_INCS -c "$S/smoke.cpp" -o "$S/smoke_mips.o"
  run "$ZIG" cc -target "$ZIG_TARGET" $ZIG_CPU -static $MIPS_CFLAGS -I "$HOST_DIR" -c "$HOST_DIR/hiby_display_host.c" -o "$S/stub_mips.o"
  run "$ZIG" c++ -target "$ZIG_TARGET" $ZIG_CPU -static -pthread "$S/smoke_mips.o" "$S/stub_mips.o" -lm -o "$S/smoke_mips"
  echo "build.sh: linked $S/smoke_mips (static mips)"
}

case "$TARGET" in
  smoke) run_smoke ;;
  host) prepare_tree host; build_sources host ;;
  mips) prepare_tree mips; build_sources mips ;;
  all) prepare_tree all; build_sources host; build_sources mips ;;
esac
