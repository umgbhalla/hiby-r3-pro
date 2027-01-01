// PROPOSAL, UNBUILT — HiBy R3 Pro (`hiby_r3pro`) Halo board.h (item 11 synthesis).
// Intended install path in OUR vendored Halo copy:
//   app/halo/vendor/Halo/src/ports/hiby_r3pro/board.h
// Selected by -DHALO_BOARD_HIBY once app/halo/vendor/Halo/src/halo_board.h has the branch
// shown in vendor-patch.md.  ~/hub/PopkaStudio is read-only and must not be modified.
//
// Measured facts: fb 360x480 XRGB8888, stride 1440, two buffers (buf1 at +692224 = 0xA9000),
// 180-degree rotation baked in on copy, panel link RGB565; port converts 565 -> XRGB8888.
#pragma once

// Logical upright screen (no HALO_ROUND, no HALO_SQUARE: 360 != 480).
#define HALO_W 360
#define HALO_H 480

// Native little-endian RGB565 in band buffers; the port converts to 0x00RRGGBB in software.
// MUST match HALO_PX_LE=1 when running tools/halo_assets.py, and studio passport "px":"le".
#define HALO_PX(c) ((uint16_t)(c))

// Compact rectangle layout class (PopkaWatch compact 0.7 fonts/layouts). Not square, not round.
#define HALO_COMPACT 1

// Sketch-side 360x480 layout discriminator (player.h / player_rect.h / volume.h branch).
#define HALO_R3PRO 1

// X1000 CCLK ~1008 MHz (docs/re/k20-clocks.md); profiler/bench log math only.
#define HALO_CPU_MHZ 1000

// HALO_TLS is left to halo_board.h's default `__thread`. If static mipsel musl TLS fails to link,
// override here:
//   #define HALO_TLS __thread __attribute__((tls_model("local-exec")))
// Only if hb/damage are strictly single-threaded may HALO_TLS be empty (not the default).

// Deliberately NOT defined:
//   HALO_FAST_VEIL  (port would have to provide halo_fast_veil; generic dithered path is used)
//   HALO_ROUND, HALO_SQUARE, HALO_P4_TALL, HALO_SD_*, HALO_WIFI_KEEP, HALO_NO_SPEAKER
// Derived by halo_board.h: HALO_ROWS 16, HALO_BANDS 30, HALO_HOT.
