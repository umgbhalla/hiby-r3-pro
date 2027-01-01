// PROPOSAL, UNBUILT — reference helper for a HiBy R3 Pro Halo port.
// Converts a cached RGB565 band buffer (HALO_PX(c) == (uint16_t)c) into the
// HiBy /dev/fb0 XRGB8888 buffer with the 180-degree rotation baked in.
//
// Not part of attribution/build; wire into ports/hiby_r3pro only after claude
// implements and tests the port. fb is the mmap'd /dev/fb0 buffer selected by
// ioctl GET_EMPTY_BUF (0x80044660).
#pragma once
#include <stdint.h>

// Canonical 565 -> XRGB8888 (0x00RRGGBB; OR 0xFF000000 if the driver requires opaque X).
static inline uint32_t hiby_565_to_xrgb(uint16_t c, uint32_t xbits = 0) {
  const uint32_t r = (c >> 11) & 31u;
  const uint32_t g = (c >> 5) & 63u;
  const uint32_t b = c & 31u;
  const uint32_t r8 = (r << 3) | (r >> 2);
  const uint32_t g8 = (g << 2) | (g >> 4);
  const uint32_t b8 = (b << 3) | (b >> 2);
  return xbits | (r8 << 16) | (g8 << 8) | b8;
}

// Flush damaged Halo rows y..y+rows-1, columns x0..x1 from a full-width 565 band
// buffer (row stride HALO_W = 360) into fb.
//   fb           : uint32_t* over mapped /dev/fb0 buffer
//   stride_words : fb line stride in uint32_t words (1440 B / 4 = 360)
//   halo_w/halo_h: 360/480
// Screen (x,y) -> fb (halo_w-1-x, halo_h-1-y).
static inline void hiby_flush_band_xrgb(const uint16_t *band, uint32_t *fb,
                                        int stride_words, int halo_w, int halo_h,
                                        int y, int rows, int x0, int x1,
                                        uint32_t xbits = 0) {
  if (x0 > x1) return;
  for (int r = 0; r < rows; r++) {
    const int sy = y + r;
    if (sy < 0 || sy >= halo_h) continue;
    const uint16_t *src = band + r * halo_w;
    uint32_t *dst = fb + (halo_h - 1 - sy) * stride_words;
    for (int x = x0; x <= x1; x++) {
      const int dx = halo_w - 1 - x;
      dst[dx] = hiby_565_to_xrgb(src[x], xbits);
    }
  }
}

// Optional: clear a whole fb buffer before first present / after buffer switch.
static inline void hiby_clear_fb_xrgb(uint32_t *fb, int n_words, uint32_t xbits = 0) {
  for (int i = 0; i < n_words; i++) fb[i] = xbits;
}
