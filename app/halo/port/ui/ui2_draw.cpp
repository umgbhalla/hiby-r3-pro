// ui2_draw.cpp — depth drawing helpers for the HiBy R3 Pro port (claude #663 item 1).
// Everything draws into the current Halo band (hb) inside draw(). See ui2_draw.h for
// the contract, colour math and pixel format. No vendor edits, no live blur/scale.
#include "ui2_draw.h"

#include <string.h>

// ---------------------------------------------------------------------------
// Stats
// ---------------------------------------------------------------------------
static Ui2Stats g_st;
static bool g_stat_on;

void ui2_stats_reset(void) {
  g_st = Ui2Stats{};
  g_stat_on = true;  // measuring; text ink is counted only while measuring
}
void ui2_stats_enable(bool on) { g_stat_on = on; }
void ui2_stats_get(Ui2Stats *out) {
  if (out) *out = g_st;
}

// ---------------------------------------------------------------------------
// Small helpers: clip, colour, word stores
// ---------------------------------------------------------------------------
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static inline int band_x0() { return imax(hb.x0, 0); }
static inline int band_x1() { return imin(hb.x1, HALO_W - 1); }
static inline int band_y0() { return imax(hb.y, 0); }
static inline int band_y1() { return imin(hb.y + hb.rows - 1, HALO_H - 1); }

// Effective alpha from picture alpha pa and global alpha ga (both 0..255).
static inline int eff_a(int pa, int ga) {
  if (pa <= 0 || ga <= 0) return 0;
  if (ga >= 255) return pa;
  return (pa * ga + 127) / 255;
}

// Fixed 4x4 pattern, tied to screen x and y: it hides the steps of a 5/6/5 colour.
static const uint8_t BAYER4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// Blend one colour over a destination pixel, A = 0..255. One multiply for all three channels: green sits in the upper half,
// red and blue in the lower one, with gaps wide enough for 32 steps of alpha (DRAW-BUDGET.md 6.1).
// The rounding follows the pattern. With a fixed one half the three channels step at different places of a soft shadow,
// and the shadow shows coloured rings. The pattern is turned over, so it does not add up with that of the ground below.
#define MIX_M 0x07E0F81Fu
static inline uint32_t spread(uint32_t c) { return (c | c << 16) & MIX_M; }
static inline uint32_t mix_round(int x, int y) {  // 1..31, in each of the three channels
  return (uint32_t)((15 - BAYER4[y & 3][x & 3]) * 2 + 1) * 0x00200801u;
}
static inline uint16_t mix5(uint32_t d, uint32_t s, uint32_t a, uint32_t rnd) {  // a 0..32; 0 gives d, 32 gives s, exactly
  d = spread(d);
  const uint32_t t = (((d << 5) + (spread(s) - d) * a + rnd) >> 5) & MIX_M;
  return (uint16_t)(t | t >> 16);
}
static inline void blend_pixel(uint16_t *p, uint16_t src, int A, uint32_t rnd) {
  *p = mix5(*p, src, (uint32_t)(A + 4) >> 3, rnd);
}

// Tint per 5/6/5 channel: amount 0..256.
static inline uint16_t tint565(uint16_t c, uint16_t tint, int amt) {
  if (amt <= 0) return c;
  if (amt >= 256) return tint;
  const int inv = 256 - amt;
  int r = (((c >> 11) & 31) * inv + ((tint >> 11) & 31) * amt + 128) >> 8;
  int g = (((c >> 5) & 63) * inv + ((tint >> 5) & 63) * amt + 128) >> 8;
  int b = ((c & 31) * inv + (tint & 31) * amt + 128) >> 8;
  if (r > 31) r = 31;
  if (g > 63) g = 63;
  if (b > 31) b = 31;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

// Solid fill: 32-bit aligned whole-word stores, 8 words (16 pixels) per loop step.
static void fill_words(uint16_t *d, int n, uint16_t c) {
  if (n <= 0) return;
  if ((uintptr_t)d & 2) {
    *d++ = c;
    n--;
  }
  const uint32_t cc = (uint32_t)c | ((uint32_t)c << 16);
  uint32_t *w = (uint32_t *)d;
  int pairs = n >> 1;
  while (pairs >= 8) {
    w[0] = cc; w[1] = cc; w[2] = cc; w[3] = cc;
    w[4] = cc; w[5] = cc; w[6] = cc; w[7] = cc;
    w += 8;
    pairs -= 8;
  }
  while (pairs > 0) {
    *w++ = cc;
    pairs--;
  }
  if (n & 1) *(uint16_t *)w = c;
}

// Opaque colour copy: 32-bit aligned whole-word stores (little-endian packs pixel 0 low).
static void copy_words(uint16_t *d, const uint16_t *s, int n) {
  if (n <= 0) return;
  if ((uintptr_t)d & 2) {
    *d++ = *s++;
    n--;
  }
  uint32_t *w = (uint32_t *)d;
  int pairs = n >> 1;
  if (!((uintptr_t)s & 2)) {  // both on word boundaries: the still wallpaper always, a moving icon every other step
    const uint32_t *v = (const uint32_t *)s;
    for (; pairs >= 8; pairs -= 8, w += 8, v += 8) {
      const uint32_t a = v[0], b = v[1], c = v[2], e = v[3], f = v[4], g = v[5], h = v[6], i = v[7];
      w[0] = a; w[1] = b; w[2] = c; w[3] = e; w[4] = f; w[5] = g; w[6] = h; w[7] = i;
    }
    for (; pairs > 0; pairs--) *w++ = *v++;
    if (n & 1) *(uint16_t *)w = *(const uint16_t *)v;
    return;
  }
  struct __attribute__((packed, may_alias)) Loose { uint32_t v; };  // the chip reads a word off its boundary in two steps
  const Loose *v = (const Loose *)s;
  for (; pairs >= 8; pairs -= 8, w += 8, v += 8) {
    const uint32_t a = v[0].v, b = v[1].v, c = v[2].v, e = v[3].v, f = v[4].v, g = v[5].v, h = v[6].v, i = v[7].v;
    w[0] = a; w[1] = b; w[2] = c; w[3] = e; w[4] = f; w[5] = g; w[6] = h; w[7] = i;
  }
  for (; pairs > 0; pairs--) *w++ = (v++)->v;
  s = (const uint16_t *)v;
  if (n & 1) *(uint16_t *)w = *s;
}

void ui2_copy_px(uint16_t *d, const uint16_t *s, int n) { copy_words(d, s, n); }
void ui2_repeat_px(uint16_t *d, int n, int period) {
  for (int have = period; have > 0 && have < n; have *= 2) copy_words(d + have, d, imin(have, n - have));
}

// Opaque run with tint: 32-bit stores of tinted pairs still.
static void copy_tinted(uint16_t *d, const uint16_t *s, int n, uint16_t tint, int amt) {
  if (n <= 0) return;
  if ((uintptr_t)d & 2) {
    *d++ = tint565(*s++, tint, amt);
    n--;
  }
  uint32_t *w = (uint32_t *)d;
  while (n >= 2) {
    const uint16_t a = tint565(s[0], tint, amt), b = tint565(s[1], tint, amt);
    *w++ = (uint32_t)a | ((uint32_t)b << 16);
    s += 2;
    n -= 2;
  }
  if (n & 1) *(uint16_t *)w = tint565(*s, tint, amt);
}

// ---------------------------------------------------------------------------
// (b) Opaque rectangle fill
// ---------------------------------------------------------------------------
void ui2_fill_565(int x0, int y0, int x1, int y1, uint16_t c) {
  if (x1 < x0 || y1 < y0) return;
  const int cx0 = imax(x0, band_x0()), cx1 = imin(x1, band_x1());
  const int cy0 = imax(y0, band_y0()), cy1 = imin(y1, band_y1());
  if (cx0 > cx1 || cy0 > cy1) return;
  g_st.calls++;
  const int n = cx1 - cx0 + 1;
  for (int y = cy0; y <= cy1; y++) {
    fill_words(halo_row(y) + cx0, n, c);
    g_st.px_written += (uint32_t)n;
  }
}

void ui2_fill(int x0, int y0, int x1, int y1, uint32_t rgb) { ui2_fill_565(x0, y0, x1, y1, halo_565(rgb)); }

// ---------------------------------------------------------------------------
// Picture: premade 565 + A8 runs
// ---------------------------------------------------------------------------
// Blit one clipped piece of a run (run_off..run_off+len-1 inside the run) to screen x, y; drow is that band row.
static void blit_run_pixels(const Ui2Pic &p, const Ui2Run &ru, int run_off, int len, uint16_t *drow, int x, int y,
                            int ga, uint16_t tint, int amt) {
  if (len <= 0) return;
  uint16_t *dst = drow + x;
  const uint16_t *sp = p.px + ru.px + run_off;
  if (ru.a == UI2_A_OPAQUE && ga >= 255 && amt == 0) {
    g_st.runs_opaque++;
    copy_words(dst, sp, len);
    g_st.px_written += (uint32_t)len;
    return;
  }
  if (ru.a == UI2_A_OPAQUE && ga >= 255) {
    g_st.runs_opaque++;
    copy_tinted(dst, sp, len, tint, amt);
    g_st.px_written += (uint32_t)len;
    return;
  }
  const uint32_t rnd[4] = {mix_round(x, y), mix_round(x + 1, y), mix_round(x + 2, y), mix_round(x + 3, y)};
  if (ru.a == UI2_A_OPAQUE) {
    // Global alpha or tint on an opaque run: still one span, blend per pixel.
    g_st.runs_opaque++;
    const int A = eff_a(255, ga);
    int written = 0;
    for (int i = 0; i < len; i++) {
      if (A <= 0) continue;
      const uint16_t c = amt ? tint565(sp[i], tint, amt) : sp[i];
      if (A >= 255) dst[i] = c;
      else blend_pixel(dst + i, c, A, rnd[i & 3]);
      written++;
    }
    g_st.px_written += (uint32_t)written;
    return;
  }
  g_st.runs_alpha++;
  const uint8_t *ap = p.alpha + ru.a + run_off;
  if (ga >= 255 && amt == 0) {
    int i = 0;
    for (const uint32_t r0 = rnd[0], r1 = rnd[1], r2 = rnd[2], r3 = rnd[3]; i + 4 <= len; i += 4) {
      dst[i] = mix5(dst[i], sp[i], (uint32_t)(ap[i] + 4) >> 3, r0);
      dst[i + 1] = mix5(dst[i + 1], sp[i + 1], (uint32_t)(ap[i + 1] + 4) >> 3, r1);
      dst[i + 2] = mix5(dst[i + 2], sp[i + 2], (uint32_t)(ap[i + 2] + 4) >> 3, r2);
      dst[i + 3] = mix5(dst[i + 3], sp[i + 3], (uint32_t)(ap[i + 3] + 4) >> 3, r3);
    }
    for (; i < len; i++) dst[i] = mix5(dst[i], sp[i], (uint32_t)(ap[i] + 4) >> 3, rnd[i & 3]);
    g_st.px_written += (uint32_t)len;
    return;
  }
  int written = 0;
  for (int i = 0; i < len; i++) {
    const int A = eff_a(ap[i], ga);
    if (A <= 0) continue;
    const uint16_t c = amt ? tint565(sp[i], tint, amt) : sp[i];
    if (A >= 255) dst[i] = c;
    else blend_pixel(dst + i, c, A, rnd[i & 3]);
    written++;
  }
  g_st.px_written += (uint32_t)written;
}

static void pic_draw_opt(const Ui2Pic &p, int x, int y, int ga, uint16_t tint, int amt) {
  g_st.calls++;
  if (ui2_pic_empty(p) || ga <= 0) return;
  const int cx0 = imax(imax(x, band_x0()), 0);
  const int cx1 = imin(imin(x + p.w - 1, band_x1()), HALO_W - 1);
  const int cy0 = imax(imax(y, band_y0()), 0);
  const int cy1 = imin(imin(y + p.h - 1, band_y1()), HALO_H - 1);
  if (cx0 > cx1 || cy0 > cy1) return;
  for (int dy = cy0; dy <= cy1; dy++) {
    const int sr = dy - y;
    uint16_t *drow = halo_row(dy);
    const int ri0 = (int)p.row_off[sr], ri1 = (int)p.row_off[sr + 1];
    int prev = cx0;
    for (int ri = ri0; ri <= ri1; ri++) {
      if (ri == ri1) {
        if (prev <= cx1) g_st.px_skipped += (uint32_t)(cx1 - prev + 1);
        break;
      }
      const Ui2Run &ru = p.runs[ri];
      const int rx0 = x + ru.x, rx1 = rx0 + (int)ru.len - 1;
      if (rx1 < cx0) continue;
      if (rx0 > cx1) {
        if (prev <= cx1) g_st.px_skipped += (uint32_t)(cx1 - prev + 1);
        break;
      }
      if (rx0 > prev) {
        const int gap_end = imin(rx0 - 1, cx1);
        if (gap_end >= prev) g_st.px_skipped += (uint32_t)(gap_end - prev + 1);
      }
      const int dx0 = imax(rx0, cx0), dx1 = imin(rx1, cx1);
      if (dx0 <= dx1)
        blit_run_pixels(p, ru, dx0 - rx0, dx1 - dx0 + 1, drow, dx0, dy, ga, tint, amt);
      if (dx1 + 1 > prev) prev = dx1 + 1;
    }
  }
}

void ui2_pic_draw(const Ui2Pic &p, int x, int y) { pic_draw_opt(p, x, y, 255, 0, 0); }

void ui2_pic_draw_alpha(const Ui2Pic &p, int x, int y, int ga) {
  pic_draw_opt(p, x, y, iclamp(ga, 0, 255), 0, 0);
}

void ui2_pic_draw_tint(const Ui2Pic &p, int x, int y, uint32_t tint_rgb, int amount, int ga) {
  pic_draw_opt(p, x, y, iclamp(ga, 0, 255), halo_565(tint_rgb), iclamp(amount, 0, 256));
}

void ui2_pic_draw_state(const Ui2Pic &p, int x, int y, int state, int ga) {
  const int g = iclamp(ga, 0, 255);
  switch (state) {
    case UI2_STATE_PRESSED:
      pic_draw_opt(p, x, y, g, 0 /*black*/, 51);
      break;
    case UI2_STATE_DISABLED:
      pic_draw_opt(p, x, y, (g * 128 + 127) / 255, halo_565(0x808080), 128);
      break;
    default:
      pic_draw_opt(p, x, y, g, 0, 0);
      break;
  }
}

// ---------------------------------------------------------------------------
// (d) Vertical gradient with fixed 4x4 Bayer dither (screen-anchored)
// ---------------------------------------------------------------------------
static inline int lv5(int v) { return v * 2 > 496 ? 496 : v * 2; }
static inline int lv6(int v) { return v * 4 > 1008 ? 1008 : v * 4; }

// round(num / den), den > 0, halves away from zero (matches header formula).
static inline int round_div(int num, int den) {
  return num >= 0 ? (num + den / 2) / den : -((-num + den / 2) / den);
}

struct GradEnds {
  int rt, gt, bt, rb, gb, bb;
  int y0, y1;
};

static void grad_ends(GradEnds &e, int y0, int y1, uint32_t top_rgb, uint32_t bottom_rgb) {
  e.y0 = y0;
  e.y1 = y1;
  e.rt = lv5((int)((top_rgb >> 16) & 255));
  e.gt = lv6((int)((top_rgb >> 8) & 255));
  e.bt = lv5((int)(top_rgb & 255));
  e.rb = lv5((int)((bottom_rgb >> 16) & 255));
  e.gb = lv6((int)((bottom_rgb >> 8) & 255));
  e.bb = lv5((int)(bottom_rgb & 255));
}

struct GradRow {
  uint16_t col[4];
  uint16_t solid_c;
  bool solid;
};

static void grad_row(const GradEnds &e, int y, GradRow &o) {
  int rr, gg, bb;
  const int den = e.y1 - e.y0;
  if (den <= 0) {
    if (y <= e.y0) rr = e.rt, gg = e.gt, bb = e.bt;
    else rr = e.rb, gg = e.gb, bb = e.bb;
  } else if (y <= e.y0) {
    rr = e.rt, gg = e.gt, bb = e.bt;
  } else if (y >= e.y1) {
    rr = e.rb, gg = e.gb, bb = e.bb;
  } else {
    const int dy = y - e.y0;
    rr = e.rt + round_div((e.rb - e.rt) * dy, den);
    gg = e.gt + round_div((e.gb - e.gt) * dy, den);
    bb = e.bt + round_div((e.bb - e.bt) * dy, den);
  }
  if (rr < 0) rr = 0; else if (rr > 496) rr = 496;
  if (gg < 0) gg = 0; else if (gg > 1008) gg = 1008;
  if (bb < 0) bb = 0; else if (bb > 496) bb = 496;
  const uint8_t *t = BAYER4[y & 3];
  for (int i = 0; i < 4; i++) {
    int r = (rr + t[i]) >> 4, g = (gg + t[i]) >> 4, b = (bb + t[i]) >> 4;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    o.col[i] = (uint16_t)((r << 11) | (g << 5) | b);
  }
  o.solid = o.col[0] == o.col[1] && o.col[0] == o.col[2] && o.col[0] == o.col[3];
  o.solid_c = o.col[0];
}

// Write one clipped row span [xa, xb] of a gradient row into a band row pointer.
static void grad_span(uint16_t *row, int xa, int xb, const GradRow &gr) {
  if (xa > xb) return;
  const int n = xb - xa + 1;
  g_st.px_written += (uint32_t)n;
  if (gr.solid) {
    fill_words(row + xa, n, gr.solid_c);
    return;
  }
  const uint16_t *col = gr.col;
  int x = xa;
  if ((uintptr_t)(row + x) & 2) {
    row[x] = col[x & 3];
    x++;
  }
  if (x > xb) return;
  const uint32_t w0 = (uint32_t)col[x & 3] | ((uint32_t)col[(x + 1) & 3] << 16);
  const uint32_t w1 = (uint32_t)col[(x + 2) & 3] | ((uint32_t)col[(x + 3) & 3] << 16);
  uint32_t *q = (uint32_t *)(row + x);
  int pairs = (xb + 1 - x) >> 1;
  while (pairs >= 8) {
    q[0] = w0; q[1] = w1; q[2] = w0; q[3] = w1;
    q[4] = w0; q[5] = w1; q[6] = w0; q[7] = w1;
    q += 8;
    pairs -= 8;
  }
  while (pairs >= 2) {
    q[0] = w0;
    q[1] = w1;
    q += 2;
    pairs -= 2;
  }
  if (pairs == 1) *q++ = w0;
  if ((xb + 1 - x) & 1) row[xb] = col[xb & 3];
}

void ui2_gradient_v(int x0, int y0, int x1, int y1, uint32_t top_rgb, uint32_t bottom_rgb) {
  if (x1 < x0 || y1 < y0) return;
  const int cx0 = imax(x0, band_x0()), cx1 = imin(x1, band_x1());
  const int cy0 = imax(y0, band_y0()), cy1 = imin(y1, band_y1());
  if (cx0 > cx1 || cy0 > cy1) return;
  g_st.calls++;
  GradEnds e;
  grad_ends(e, y0, y1, top_rgb, bottom_rgb);
  for (int y = cy0; y <= cy1; y++) {
    GradRow gr;
    grad_row(e, y, gr);
    grad_span(halo_row(y), cx0, cx1, gr);
  }
}

// ---------------------------------------------------------------------------
// 9-slice and panel with premade shadow
// ---------------------------------------------------------------------------
static bool pic_pixel(const Ui2Pic &p, int sr, int sx, uint16_t *c, uint8_t *a) {
  if (sr < 0 || sr >= p.h || sx < 0 || sx >= p.w) return false;
  const int ri0 = (int)p.row_off[sr], ri1 = (int)p.row_off[sr + 1];
  for (int ri = ri0; ri < ri1; ri++) {
    const Ui2Run &ru = p.runs[ri];
    if (sx < (int)ru.x) return false;
    if (sx < (int)ru.x + (int)ru.len) {
      const int off = sx - (int)ru.x;
      *c = p.px[ru.px + off];
      *a = ru.a == UI2_A_OPAQUE ? 255 : p.alpha[ru.a + off];
      return true;
    }
  }
  return false;
}

// Blit source row sr, source columns [sx0, sx1] (inclusive) to dst_x0 + (sx-sx0),
// clipped to destination columns [clip0, clip1]. dy is the screen row of drow.
static void blit_row_segment(const Ui2Pic &p, int sr, int sx0, int sx1, uint16_t *drow, int dst_x0, int dy, int clip0,
                             int clip1, int ga, uint16_t tint, int amt) {
  if (sx1 < sx0) return;
  const int dspan0 = dst_x0, dspan1 = dst_x0 + (sx1 - sx0);
  const int dx0 = imax(dspan0, clip0), dx1 = imin(dspan1, clip1);
  if (dx0 > dx1) return;
  const int ssx0 = sx0 + (dx0 - dspan0), ssx1 = sx0 + (dx1 - dspan0);
  const int ri0 = (int)p.row_off[sr], ri1 = (int)p.row_off[sr + 1];
  for (int ri = ri0; ri < ri1; ri++) {
    const Ui2Run &ru = p.runs[ri];
    const int rx0 = (int)ru.x, rx1 = rx0 + (int)ru.len - 1;
    if (rx1 < ssx0) continue;
    if (rx0 > ssx1) break;
    const int a = imax(rx0, ssx0), b = imin(rx1, ssx1);
    if (a > b) continue;
    blit_run_pixels(p, ru, a - rx0, b - a + 1, drow, dst_x0 + (a - sx0), dy, ga, tint, amt);
  }
}

static void nine_draw_opt(const Ui2Pic &pic, int x, int y, int w, int h, int l, int r, int t, int b, int ga,
                          uint16_t tint, int amt) {
  g_st.calls++;
  if (ui2_pic_empty(pic) || w <= 0 || h <= 0 || ga <= 0) return;
  if (l < 0) l = 0;
  if (r < 0) r = 0;
  if (t < 0) t = 0;
  if (b < 0) b = 0;
  if (l + r > pic.w) r = imax(0, pic.w - l);
  if (t + b > pic.h) b = imax(0, pic.h - t);
  // Destination insets (clamped to the target rect).
  int lt = imin(l, w), rt = imin(r, w - lt);
  int tt = imin(t, h), bt = imin(b, h - tt);
  const int cx0 = imax(x, band_x0()), cx1 = imin(x + w - 1, band_x1());
  const int cy0 = imax(y, band_y0()), cy1 = imin(y + h - 1, band_y1());
  if (cx0 > cx1 || cy0 > cy1) return;
  const int mc = (l < pic.w - r) ? l : pic.w - 1;
  const int mr = (t < pic.h - b) ? t : pic.h - 1;
  for (int dy = cy0; dy <= cy1; dy++) {
    const int ty = dy - y;
    int sr;
    if (ty < tt) sr = ty;
    else if (ty >= h - bt) sr = pic.h - bt + (ty - (h - bt));
    else sr = mr;
    if (sr < 0) sr = 0;
    if (sr >= pic.h) sr = pic.h - 1;
    uint16_t *drow = halo_row(dy);
    if (lt > 0) blit_row_segment(pic, sr, 0, lt - 1, drow, x, dy, cx0, cx1, ga, tint, amt);
    const int mid_x0 = x + lt, mid_x1 = x + w - rt - 1;
    if (mid_x0 <= mid_x1) {
      const int a = imax(mid_x0, cx0), b2 = imin(mid_x1, cx1);
      if (a <= b2) {
        uint16_t c;
        uint8_t pa;
        if (pic_pixel(pic, sr, mc, &c, &pa)) {
          const int A = eff_a(pa, ga);
          if (A > 0) {
            const uint16_t cc = amt ? tint565(c, tint, amt) : c;
            const int n = b2 - a + 1;
            if (A >= 255) {
              fill_words(drow + a, n, cc);
              g_st.runs_opaque++;
            } else {
              for (int xx = a; xx <= b2; xx++) blend_pixel(drow + xx, cc, A, mix_round(xx, dy));
              g_st.runs_alpha++;
            }
            g_st.px_written += (uint32_t)n;
          }
        }
      }
    }
    if (rt > 0) blit_row_segment(pic, sr, pic.w - rt, pic.w - 1, drow, x + w - rt, dy, cx0, cx1, ga, tint, amt);
  }
}

void ui2_nine_draw(const Ui2Pic &pic, int x, int y, int w, int h, int l, int r, int t, int b, int ga) {
  nine_draw_opt(pic, x, y, w, h, l, r, t, b, iclamp(ga, 0, 255), 0, 0);
}

void ui2_panel_draw(const Ui2Panel &p, int x, int y, int w, int h, int ga) {
  const int g = iclamp(ga, 0, 255);
  if (!ui2_pic_empty(p.shadow)) {
    const int sx = x - p.pad_l + p.sh_dx;
    const int sy = y - p.pad_t + p.sh_dy;
    const int sw = w + p.pad_l + p.pad_r;
    const int sh = h + p.pad_t + p.pad_b;
    ui2_nine_draw(p.shadow, sx, sy, sw, sh, p.sl, p.sr, p.st, p.sb, g);
  }
  ui2_nine_draw(p.face, x, y, w, h, p.l, p.r, p.t, p.b, g);
}

// ---------------------------------------------------------------------------
// (e) Text with 1 px soft shadow or light edge below
// ---------------------------------------------------------------------------
static void stat_text_ink(const HaloFont &f, const char *s, int x, int y, int align, int spacing) {
  if (!g_stat_on || !s) return;
  const int tw = halo_text_width(f, s, spacing);
  int X = x;
  if (align == 1) X -= tw / 2;
  else if (align == 2) X -= tw;
  const int bx0 = band_x0(), bx1 = band_x1(), by0 = band_y0(), by1 = band_y1();
  int pen = 0;
  const char *p = s;
  while (*p) {
    const uint32_t cp = halo_utf8_next(p);
    const HaloMask *g = halo_glyph(f, cp);
    if (!g) continue;
    const int gx = X + pen + g->ox, gy = y + g->oy;
    const int gstride = (g->w + 1) / 2;
    const int ya = imax(gy, by0), yb = imin(gy + g->h - 1, by1);
    if (ya <= yb && gx <= bx1 && gx + g->w - 1 >= bx0) {
      const int xa = imax(gx, bx0), xb = imin(gx + g->w - 1, bx1);
      for (int yy = ya; yy <= yb; yy++) {
        const uint8_t *bits = g->bits + (yy - gy) * gstride;
        for (int xx = xa; xx <= xb; xx++) {
          const int i = xx - gx;
          const uint8_t byte = bits[i >> 1];
          const int v = (i & 1) ? (byte & 15) : (byte >> 4);
          if (v) g_st.px_written++;
        }
      }
    }
    pen += g->adv + spacing;
  }
}

void ui2_text(const HaloFont &f, const char *s, int x, int y, uint32_t rgb, int depth, int align, int spacing,
              int32_t bg, float fit, uint32_t shadow_rgb, float shadow_alpha, float alpha) {
  g_st.calls++;
  if (!s || alpha <= 0) return;
  if (depth == UI2_TEXT_SHADOW) {
    halo_text(f, s, (float)x, (float)(y + 1), shadow_rgb, shadow_alpha, align, 1.0f, spacing, -1, fit);
    if (fit <= 0) stat_text_ink(f, s, x, y + 1, align, spacing);
  } else if (depth == UI2_TEXT_EDGE) {
    const uint32_t hi = ((((rgb >> 16) & 255) + 255) / 2 << 16) | ((((rgb >> 8) & 255) + 255) / 2 << 8) |
                        (((rgb & 255) + 255) / 2);
    halo_text(f, s, (float)x, (float)(y + 1), hi, alpha, align, 1.0f, spacing, -1, fit);
    if (fit <= 0) stat_text_ink(f, s, x, y + 1, align, spacing);
  }
  halo_text(f, s, (float)x, (float)y, rgb, alpha, align, 1.0f, spacing, bg, fit);
  if (fit <= 0) stat_text_ink(f, s, x, y, align, spacing);
}

// ---------------------------------------------------------------------------
// (f) Fixed wallpaper + opaque cover skipping
// ---------------------------------------------------------------------------
void ui2_cover_begin(Ui2Cover &c) {
  c.y0 = (int16_t)hb.y;
  c.rows = (int16_t)hb.rows;
  c.overflow = 0;
  for (int i = 0; i < UI2_COVER_ROWS; i++) c.n[i] = 0;
}

static void cover_add_interval(Ui2Cover &c, int row, int a, int b) {
  if (row < 0 || row >= c.rows || row >= UI2_COVER_ROWS) return;
  a = imax(a, imax(hb.x0, 0));
  b = imin(b, imin(hb.x1, HALO_W - 1));
  if (a > b) return;
  uint8_t &n = c.n[row];
  int i = 0;
  while (i < n && (int)c.x1[row][i] + 1 < a) i++;
  int start = a, end = b;
  int j = i;
  while (j < n && (int)c.x0[row][j] <= end + 1) {
    start = imin(start, c.x0[row][j]);
    end = imax(end, c.x1[row][j]);
    j++;
  }
  if (i == j) {
    if (n >= UI2_COVER_MAX_SPANS) {
      c.overflow = 1;
      return;
    }
    for (int k = n; k > i; k--) {
      c.x0[row][k] = c.x0[row][k - 1];
      c.x1[row][k] = c.x1[row][k - 1];
    }
    c.x0[row][i] = (int16_t)start;
    c.x1[row][i] = (int16_t)end;
    n++;
  } else {
    c.x0[row][i] = (int16_t)start;
    c.x1[row][i] = (int16_t)end;
    const int remove = j - i - 1;
    for (int k = j; k < n; k++) {
      c.x0[row][k - remove] = c.x0[row][k];
      c.x1[row][k - remove] = c.x1[row][k];
    }
    n = (uint8_t)(n - remove);
  }
}

void ui2_cover_add_rect(Ui2Cover &c, int x0, int y0, int x1, int y1) {
  if (x1 < x0 || y1 < y0) return;
  for (int y = y0; y <= y1; y++) {
    const int row = y - c.y0;
    cover_add_interval(c, row, x0, x1);
  }
}

void ui2_cover_add_pic(Ui2Cover &c, const Ui2Pic &p, int x, int y) {
  if (ui2_pic_empty(p)) return;
  g_st.calls++;
  const int ry1 = y + p.h - 1;
  const int ya = imax(imax(y, hb.y), 0), yb = imin(imin(ry1, hb.y + hb.rows - 1), HALO_H - 1);
  if (ya > yb) return;
  for (int dy = ya; dy <= yb; dy++) {
    const int sr = dy - y;
    const int ri0 = (int)p.row_off[sr], ri1 = (int)p.row_off[sr + 1];
    for (int ri = ri0; ri < ri1; ri++) {
      const Ui2Run &ru = p.runs[ri];
      if (ru.a != UI2_A_OPAQUE) continue;
      const int a = x + ru.x, b = a + ru.len - 1;
      if (b < hb.x0 || a > hb.x1) continue;
      cover_add_interval(c, dy - c.y0, a, b);
    }
  }
}

void ui2_pic_draw_under(const Ui2Pic &p, int x, int y, const Ui2Placed *top, int n) {
  const int ya = imax(y, band_y0()), yb = imin(y + p.h - 1, band_y1());
  const int xa = imax(x, band_x0()), xb = imin(x + p.w - 1, band_x1());
  if (ui2_pic_empty(p) || xa > xb || ya > yb) return;
  if (p.row_off[p.h] != (uint32_t)p.h) {  // not one run per row: the plain way
    ui2_pic_draw(p, x, y);
    return;
  }
  g_st.calls++;
  for (int yy = ya; yy <= yb; yy++) {
    const Ui2Run &ru = p.runs[yy - y];
    const uint16_t *s = p.px + ru.px - x - ru.x;  // s[screen x]
    uint16_t *row = halo_row(yy);
    int at = xa;
    for (int i = 0; i < n && at <= xb; i++) {
      const int r = yy - top[i].y;
      if (r < 0 || r >= top[i].pic->h) continue;
      const Ui2Run *q = top[i].pic->runs + top[i].pic->row_off[r], *end = top[i].pic->runs + top[i].pic->row_off[r + 1];
      for (; q < end && at <= xb; q++) {
        const int a = top[i].x + q->x, b = a + q->len - 1;
        if (q->a != UI2_A_OPAQUE || q->len < 8 || b < at) continue;  // short solid bits are not worth a cut
        const int e = imin(a - 1, xb);
        if (e >= at) { copy_words(row + at, s + at, e - at + 1); g_st.px_written += (uint32_t)(e - at + 1); }
        at = b + 1;
      }
    }
    if (at <= xb) { copy_words(row + at, s + at, xb - at + 1); g_st.px_written += (uint32_t)(xb - at + 1); }
  }
}

void ui2_wall_draw(const Ui2Wall &w, const Ui2Cover &c) {
  const int cx0 = band_x0(), cx1 = band_x1();
  const int cy0 = band_y0(), cy1 = band_y1();
  if (cx0 > cx1 || cy0 > cy1) return;
  g_st.calls++;
  GradEnds e;
  grad_ends(e, w.y0, w.y1, w.top_rgb, w.bottom_rgb);
  const bool cover_ok = c.y0 == hb.y && c.rows == hb.rows && !c.overflow;
  for (int y = cy0; y <= cy1; y++) {
    uint16_t *row = halo_row(y);
    GradRow gr;
    grad_row(e, y, gr);
    const int row_idx = y - c.y0;
    if (!cover_ok || row_idx < 0 || row_idx >= c.rows || row_idx >= UI2_COVER_ROWS) {
      grad_span(row, cx0, cx1, gr);
      continue;
    }
    const int n = c.n[row_idx];
    int x = cx0;
    for (int i = 0; i < n; i++) {
      const int a = c.x0[row_idx][i], b = c.x1[row_idx][i];
      if (b < x) continue;
      if (a > cx1) break;
      if (a > x) grad_span(row, x, imin(a - 1, cx1), gr);
      const int skip_a = imax(a, x), skip_b = imin(b, cx1);
      if (skip_b >= skip_a) g_st.px_skipped += (uint32_t)(skip_b - skip_a + 1);
      if (b + 1 > x) x = b + 1;
      if (x > cx1) break;
    }
    if (x <= cx1) grad_span(row, x, cx1, gr);
  }
}

// ---------------------------------------------------------------------------
// Premade picture builder (setup only)
// ---------------------------------------------------------------------------
bool ui2_pic_build(Ui2Pic &out, int w, int h, const uint16_t *px565, const uint8_t *alpha, Ui2Arena &ar) {
  out = Ui2Pic{};
  if (w <= 0 || h <= 0 || !px565 || !alpha) return false;
  if (ar.nrow + h + 1 > ar.row_cap) return false;
  if (!ar.runs && h * w > 0) return false;
  if (ar.npx + w * h > ar.px_cap) return false;
  if (ar.na + w * h > ar.a_cap) return false;
  // Pass 1: count.
  int nruns = 0, npx = 0, na = 0;
  int any_alpha = 0;
  for (int y = 0; y < h; y++) {
    int x = 0;
    const uint16_t *prow = px565 + y * w;
    const uint8_t *arow = alpha + y * w;
    while (x < w) {
      const uint8_t a = arow[x];
      if (a == 0) {
        x++;
        continue;
      }
      const bool op = a == 255;
      int e = x + 1;
      while (e < w) {
        const uint8_t ae = arow[e];
        if (ae == 0) break;
        if ((ae == 255) != op) break;
        e++;
      }
      nruns++;
      npx += e - x;
      if (op) {
      } else {
        na += e - x;
        any_alpha = 1;
      }
      x = e;
    }
    (void)prow;
  }
  if (ar.nrun + nruns > ar.run_cap) return false;
  if (ar.npx + npx > ar.px_cap || ar.na + na > ar.a_cap) return false;
  // Pass 2: write.
  uint32_t *row_off = ar.row_off + ar.nrow;
  Ui2Run *runs = ar.runs + ar.nrun;
  uint16_t *px = ar.px + ar.npx;
  uint8_t *al = ar.alpha + ar.na;
  int ri = 0, pi = 0, ai = 0;
  for (int y = 0; y < h; y++) {
    row_off[y] = (uint32_t)ri;
    int x = 0;
    const uint16_t *prow = px565 + y * w;
    const uint8_t *arow = alpha + y * w;
    while (x < w) {
      const uint8_t a = arow[x];
      if (a == 0) {
        x++;
        continue;
      }
      const bool op = a == 255;
      int e = x + 1;
      while (e < w) {
        const uint8_t ae = arow[e];
        if (ae == 0) break;
        if ((ae == 255) != op) break;
        e++;
      }
      Ui2Run &ru = runs[ri];
      ru.x = (uint16_t)x;
      ru.len = (uint16_t)(e - x);
      ru.px = (uint32_t)pi;
      if (op) {
        ru.a = UI2_A_OPAQUE;
        for (int k = x; k < e; k++) px[pi++] = prow[k];
      } else {
        ru.a = (uint32_t)ai;
        for (int k = x; k < e; k++) {
          px[pi++] = prow[k];
          al[ai++] = arow[k];
        }
      }
      ri++;
      x = e;
    }
  }
  row_off[h] = (uint32_t)ri;
  out.w = (int16_t)w;
  out.h = (int16_t)h;
  out.row_off = row_off;
  out.runs = runs;
  out.px = px;
  out.alpha = al;
  out.opaque = any_alpha ? 0 : 1;
  ar.nrow += h + 1;
  ar.nrun += nruns;
  ar.npx += npx;
  ar.na += na;
  return true;
}
