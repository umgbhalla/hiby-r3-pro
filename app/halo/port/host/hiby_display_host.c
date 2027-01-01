/* Host memory framebuffer stub for the HiBy R3 Pro display interface.
 * Writes RGB565 bands into an upright in-memory framebuffer (for host tests / PNG dumps) and
 * keeps the same 565 -> XRGB8888, 180-degree-rotated shadow the real backend exposes.
 * No device I/O. Matches app/halo/port/hiby_display.{h,c}. */
#include "hiby_display.h"
#include <string.h>

static uint16_t host_fb[HIBY_W * HIBY_H];                 /* upright logical RGB565 */
static uint32_t host_shadow[HIBY_W * HIBY_H] __attribute__((aligned(32))); /* fb orientation XRGB8888 */
static uint32_t HI[256], LO[256];                         /* 565 -> XRGB8888 = HI[c >> 8] + LO[c & 255] */
static HibyDisplayStats st;
static int inited, dirty, asleep, backlight_level = 120;
static unsigned invalidates;

static void host_reset(void) {
  memset(host_fb, 0, sizeof host_fb);
  memset(host_shadow, 0, sizeof host_shadow);
  memset(&st, 0, sizeof st);
  for (int k = 0; k < 256; k++) {
    HI[k] = (uint32_t)((k >> 3 << 3) | (k >> 5)) << 16 | ((k & 7) << 5 | (k & 7) >> 1) << 8;
    LO[k] = (k >> 5) << 10 | (k & 31) << 3 | (k & 31) >> 2;
  }
  inited = 1;
  dirty = 1;                  /* as the real backend after init: contents unknown, send everything */
  asleep = 0;
  backlight_level = 120;
  invalidates = 0;
}

int hiby_display_init(void) {
  host_reset();
  return 0;
}

void hiby_display_band(int y, int rows, int x0, int x1, const uint16_t *rgb565, int stride) {
  if (!inited) host_reset();
  if (!rgb565 || rows <= 0 || x0 > x1) return;
  if (x0 < 0) x0 = 0;
  if (x1 >= HIBY_W) x1 = HIBY_W - 1;
  if (x0 > x1) return;
  for (int r = 0; r < rows; r++) {
    const int fy = y + r;
    if (fy < 0 || fy >= HIBY_H) continue;
    const uint16_t *src = rgb565 + (long)r * stride;
    uint16_t *dst = host_fb + fy * HIBY_W;
    for (int x = x0; x <= x1; x++) {
      const uint16_t c = src[x];
      if (dst[x] == c) continue;
      dst[x] = c;
      host_shadow[(HIBY_H - 1 - fy) * HIBY_W + (HIBY_W - 1 - x)] = HI[c >> 8] + LO[c & 255];
      st.pixels++;
      dirty = 1;
    }
  }
}

void hiby_display_present(void) {
  if (!inited) host_reset();
  if (asleep || !dirty) return;
  dirty = 0;
  st.presents++;
  st.index[(st.presents - 1) & 1]++;
  st.copy_ms = 0.0f;
  st.wait_ms = 0.0f;
}

void hiby_display_invalidate(void) {
  if (!inited) host_reset();
  dirty = 1;
  invalidates++;
}

void hiby_display_backlight(int level) {
  if (level < 0) level = 0;
  if (level > 255) level = 255;
  backlight_level = level;
}

int hiby_display_sleep(int on) {
  if (!inited) host_reset();
  const int was = asleep;
  asleep = on ? 1 : 0;
  return was;
}

void hiby_display_stats(HibyDisplayStats *out) {
  if (!inited) host_reset();
  if (out) *out = st;
}

const uint32_t *hiby_display_shadow(void) {
  if (!inited) host_reset();
  return host_shadow;
}

const uint16_t *hiby_display_host_fb(void) {
  if (!inited) host_reset();
  return host_fb;
}

int hiby_display_host_sleeping(void) { return asleep; }
int hiby_display_host_backlight_level(void) { return backlight_level; }
unsigned hiby_display_host_invalidates(void) { return invalidates; }
