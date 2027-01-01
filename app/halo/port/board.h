// HiBy R3 Pro (`hiby_r3pro`) board header for Halo.
// Selected by -DHALO_BOARD_HIBY (see the HALO_BOARD_HIBY branch added to a staged copy of
// vendor/Halo/src/halo_board.h by build.sh; the vendored copy itself is not edited by this file).
//
// Facts: 360x480 logical upright screen, native little-endian RGB565 band buffers (identity
// HALO_PX; the display backend converts to XRGB8888 and rotates 180 degrees), X1000E CCLK
// ~1008 MHz (profiler math only). Rectangle: no HALO_ROUND, no HALO_SQUARE, no HALO_FAST_VEIL
// (generic heuristic/dithered veil path), no watch/motion/round-only UI paths.
#pragma once

#include <stdint.h>

// Screen, logical upright coordinates (0,0 = top-left as the user sees it).
#define HALO_W 360
#define HALO_H 480

// Native RGB565 in band buffers: no byte swap. MUST match the asset generator's HALO_PX_LE=1.
#define HALO_PX(c) ((uint16_t)(c))

// Compact rectangular layout class (not square, not round).
#ifndef HALO_COMPACT
#define HALO_COMPACT 1
#endif

// Sketch-side 360x480 layout discriminator.
#ifndef HALO_R3PRO
#define HALO_R3PRO 1
#endif

// X1000E CCLK ~1008 MHz (only used for profiler/bench log math).
#ifndef HALO_CPU_MHZ
#define HALO_CPU_MHZ 1000
#endif

// HALO_TLS: halo_board.h's default `__thread` is kept. If static mipsel musl TLS ever fails to
// link, pass -D'HALO_TLS=__thread __attribute__((tls_model("local-exec")))' from the build.

// These must stay undefined for this board; fail loudly if a stray flag defines one.
#if defined(HALO_ROUND) || defined(HALO_SQUARE) || defined(HALO_FAST_VEIL)
#error "hiby_r3pro is a 360x480 rectangle and has no halo_fast_veil"
#endif

// Derived by halo_board.h: HALO_ROWS 16, HALO_BANDS 30.
