// Proposal (unbuilt) — HiBy R3 Pro Halo port board.h
// Intended path: lib/Halo/src/ports/hiby_r3pro/board.h (selected by -DHALO_BOARD_HIBY in halo_board.h).
// Final values belong to PORT-SPEC (item 11). Contract: lib/Halo/src/ports/README.md.
//
// Measured facts (docs/design/RE-FINDINGS.md, MEASURED-DISPLAY.md): fb 360x480, 32bpp XRGB8888 (two buffers),
// 180-degree rotation baked in, panel link RGB565; app-side panel backend converts.
#pragma once

// Logical 360 x 480 portrait; no HALO_ROUND (rectangular), no HALO_SQUARE (360 != 480).
#define HALO_W 360
#define HALO_H 480

// Logical RGB565 word in memory order. The port converts 565 -> XRGB8888 in software before writing the fb,
// so the band buffer holds native 16-bit 565 values (identity). MUST match the passport "px": "le" so
// tools/halo_assets.py does not byte-swap HaloImage.px arrays (Halo.h:276-282, halo_assets.py:342-343).
#define HALO_PX(c) ((uint16_t)(c))

// Small rectangle: selects the PopkaWatch *_rect.h compact layout branches (RK(v)=0.7) and must match the
// passport "compact": true so studio.py generates the 0.7-scaled compact font set (studio.py:541-548, 1784-1793).
#define HALO_COMPACT 1

// Only used in cycle/bench log lines (ports/p4_lcd7/halo_p4_frame.cpp:490, ports/esp32_common/halo_core.cpp:432).
// X1000 CCLK is ~1008 MHz (docs/re/k20-clocks.md: APLL 1008 MHz, CCLK 1008).
#define HALO_CPU_MHZ 1000

// HALO_TLS: halo_board.h defaults to `__thread`. For mipsel-linux-musleabihf zig c++ static builds this may
// need an explicit model; confirm in PORT-SPEC (item 11):
// #define HALO_TLS __thread __attribute__((tls_model("local-exec")))

// Optional, not needed for the music UI:
// #define HALO_NO_SPEAKER 1   // R3 Pro has no speaker; affects PopkaWatch alerts only (HALO_NO_SPEAKER in wt32 board.h)
// #define HALO_SD_MOSI/SCK/MISO/CS ...  // only if reusing PopkaWatch music_sd.h card playback
// #define HALO_FAST_VEIL      // only if the port supplies halo_fast_veil (Halo.h:219-221, halo_draw.cpp:101)
