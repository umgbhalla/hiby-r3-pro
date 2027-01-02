// ui2_widgets.cpp — UI2 theme, text styles and widget helpers (round 8 step 1).
// Draws through ui2_draw.h / Halo and the packed art/font lookups. See ui2_widgets.h.
#include "ui2_widgets.h"

#include "ui2_art2.h"
#include "ui2_fonts.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Small helpers: art lookup, clip, colour, DRAW-BUDGET 6.1 5-bit alpha blend
// ---------------------------------------------------------------------------
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float fclamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static const Ui2Pic *widget_pic(const char *name) {
  if (!name || !*name) return nullptr;
  static bool inited = false;
  if (!inited) {
    ui2_art2_init();
    inited = true;
  }
  const Ui2Pic *p = ui2_pic(name);
  if (!p || ui2_pic_empty(*p)) return nullptr;
  return p;
}

static inline int band_x0() { return imax(hb.x0, 0); }
static inline int band_x1() { return imin(hb.x1, HALO_W - 1); }
static inline int band_y0() { return imax(hb.y, 0); }
static inline int band_y1() { return imin(hb.y + hb.rows - 1, HALO_H - 1); }
static inline bool band_hits_y(int y0, int y1) { return !(y1 < band_y0() || y0 > band_y1()); }

// DRAW-BUDGET.md section 6.1: spread packs R/B in the low half and G in the
// high half with gaps so fields cannot carry into each other.
#define UI2_SPREAD_M 0x07E0F81Fu
static inline uint32_t spread565(uint32_t c) { return (c | (c << 16)) & UI2_SPREAD_M; }
static inline int alpha_to_5(int a255) {
  int a = (a255 * 32 + 127) / 255;
  return a < 0 ? 0 : a > 32 ? 32 : a;
}
// One multiply for each of the two, 5-bit alpha. The rounding follows the fixed 4x4 pattern of the screen (as ui2_draw.cpp):
// rounded at one half, soft edges get coloured rings and a veil over a gradient shows its steps.
static inline uint16_t blend565(uint16_t dst, uint16_t src, int a255, int x, int y) {
  static const uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  const int a = alpha_to_5(a255);
  if (a <= 0) return dst;
  if (a >= 32) return src;
  const uint32_t rnd = (uint32_t)((15 - kBayer[y & 3][x & 3]) * 2 + 1) * 0x00200801u;
  const uint32_t t = ((spread565(src) * (uint32_t)a + spread565(dst) * (uint32_t)(32 - a) + rnd) >> 5) & UI2_SPREAD_M;
  return (uint16_t)(t | (t >> 16));
}

// Cover fallback: 64 px cover enlarged with bilinear sampling and the fixed
// screen-anchored 4x4 Bayer pattern (same table/formula as ui2_draw.cpp).
void ui2_cover64_scale(const uint16_t *src64, uint16_t *dst, int size, int origin_x, int origin_y) {
  if (!src64 || !dst || size <= 0 || size > 360) return;
  static const uint8_t kBay[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  int sx0[360], sx1[360], sf[360];
  const int den = 2 * size;
  for (int x = 0; x < size; x++) {
    int num = (2 * x + 1) * 64 - size;
    int s, rem;
    if (num <= 0) {
      s = 0; rem = 0;
    } else if (num >= 63 * den) {
      s = 63; rem = 0;
    } else {
      s = num / den; rem = num % den;
    }
    sx0[x] = s;
    sx1[x] = s < 63 ? s + 1 : 63;
    sf[x] = rem;
  }
  for (int y = 0; y < size; y++) {
    int num = (2 * y + 1) * 64 - size;
    int sy, rem_y;
    if (num <= 0) {
      sy = 0; rem_y = 0;
    } else if (num >= 63 * den) {
      sy = 63; rem_y = 0;
    } else {
      sy = num / den; rem_y = num % den;
    }
    const int sy1 = sy < 63 ? sy + 1 : 63;
    const int wy0 = den - rem_y, wy1 = rem_y;
    const uint16_t *r0 = src64 + sy * 64;
    const uint16_t *r1 = src64 + sy1 * 64;
    uint16_t *drow = dst + y * size;
    const int py = (origin_y + y) & 3;
    for (int x = 0; x < size; x++) {
      const int x0 = sx0[x], x1 = sx1[x];
      const int wx0 = den - sf[x], wx1 = sf[x];
      const uint16_t a = r0[x0], b = r0[x1], c = r1[x0], d = r1[x1];
      const int w00 = wy0 * wx0, w01 = wy0 * wx1, w10 = wy1 * wx0, w11 = wy1 * wx1;
      const int tot = den * den, half = tot / 2;
      const int r = ((((a >> 11) & 31) * 255 / 31) * w00 + (((b >> 11) & 31) * 255 / 31) * w01 +
                     (((c >> 11) & 31) * 255 / 31) * w10 + (((d >> 11) & 31) * 255 / 31) * w11 +
                     half) / tot;
      const int g = ((((a >> 5) & 63) * 255 / 63) * w00 + (((b >> 5) & 63) * 255 / 63) * w01 +
                     (((c >> 5) & 63) * 255 / 63) * w10 + (((d >> 5) & 63) * 255 / 63) * w11 +
                     half) / tot;
      const int bl = (((a & 31) * 255 / 31) * w00 + ((b & 31) * 255 / 31) * w01 +
                      ((c & 31) * 255 / 31) * w10 + ((d & 31) * 255 / 31) * w11 + half) / tot;
      const int B = kBay[py][(origin_x + x) & 3];
      const int t = ((2 * B + 1) * 255) / 32;
      int r5 = (r * 31 + t) / 255;
      int g6 = (g * 63 + t) / 255;
      int b5 = (bl * 31 + t) / 255;
      if (r5 > 31) r5 = 31;
      if (g6 > 63) g6 = 63;
      if (b5 > 31) b5 = 31;
      drow[x] = HALO_PX((uint16_t)((r5 << 11) | (g6 << 5) | b5));
    }
  }
}

void ui2_fill_alpha(int x0, int y0, int x1, int y1, uint32_t rgb, int alpha) {
  if (alpha <= 0 || x1 < x0 || y1 < y0) return;
  if (alpha >= 255) {
    ui2_fill(x0, y0, x1, y1, rgb);
    return;
  }
  const int cx0 = imax(x0, band_x0()), cx1 = imin(x1, band_x1());
  const int cy0 = imax(y0, band_y0()), cy1 = imin(y1, band_y1());
  if (cx0 > cx1 || cy0 > cy1) return;
  const uint16_t c = ui2_rgb565(rgb);
  for (int y = cy0; y <= cy1; y++) {
    uint16_t *row = halo_row(y);
    for (int x = cx0; x <= cx1; x++) row[x] = blend565(row[x], c, alpha, x, y);
  }
}

// ---------------------------------------------------------------------------
// Pixel decode of a Ui2Pic row into local arrays
// ---------------------------------------------------------------------------
#define UI2_SRC_W_MAX 512
static bool decode_pic_row(const Ui2Pic &p, int sr, uint16_t *sc, uint8_t *sa) {
  if (p.w <= 0 || p.h <= 0 || p.w > UI2_SRC_W_MAX) return false;
  if (sr < 0 || sr >= p.h) return false;
  for (int x = 0; x < p.w; x++) {
    sc[x] = 0;
    sa[x] = 0;
  }
  const int ri0 = (int)p.row_off[sr], ri1 = (int)p.row_off[sr + 1];
  for (int ri = ri0; ri < ri1; ri++) {
    const Ui2Run &ru = p.runs[ri];
    const int x0 = ru.x, x1 = ru.x + ru.len;
    for (int x = x0; x < x1 && x < p.w; x++) {
      const int k = x - x0;
      sc[x] = p.px[ru.px + k];
      sa[x] = ru.a == UI2_A_OPAQUE ? 255 : (p.alpha ? p.alpha[ru.a + k] : 255);
    }
  }
  return true;
}

// Write dest pixel with alpha ga (0..255) already combined with picture alpha.
static inline void put_pixel(uint16_t *d, uint16_t c, int a, int x, int y) {
  if (a <= 0) return;
  if (a >= 255) *d = c;
  else *d = blend565(*d, c, a, x, y);
}

// Draw source region (sx0,sy0,w,h) at (dx,dy), clipped to [clip_x0..clip_x1] x
// [clip_y0..clip_y1] (already intersected with screen/band by caller).
static void draw_pic_region(const Ui2Pic &p, int sx0, int sy0, int w, int h, int dx, int dy, int clip_x0, int clip_y0,
                            int clip_x1, int clip_y1, int alpha) {
  if (w <= 0 || h <= 0 || alpha <= 0 || p.w > UI2_SRC_W_MAX) return;
  const int cx0 = imax(clip_x0, band_x0()), cx1 = imin(clip_x1, band_x1());
  const int cy0 = imax(clip_y0, band_y0()), cy1 = imin(clip_y1, band_y1());
  if (cx0 > cx1 || cy0 > cy1) return;
  uint16_t sc[UI2_SRC_W_MAX];
  uint8_t sa[UI2_SRC_W_MAX];
  for (int iy = imax(0, cy0 - dy); iy <= imin(h - 1, cy1 - dy); iy++) {
    const int sr = sy0 + iy;
    if (sr < 0 || sr >= p.h) continue;
    if (!decode_pic_row(p, sr, sc, sa)) continue;
    uint16_t *drow = halo_row(dy + iy);
    const int ix0 = imax(0, cx0 - dx), ix1 = imin(w - 1, cx1 - dx);
    for (int ix = ix0; ix <= ix1; ix++) {
      const int sx = sx0 + ix;
      if (sx < 0 || sx >= p.w) continue;
      const int pa = sa[sx];
      if (pa <= 0) continue;
      const int A = alpha >= 255 ? pa : (pa * alpha + 127) / 255;
      put_pixel(drow + dx + ix, sc[sx], A, dx + ix, dy + iy);
    }
  }
}

void ui2_crop_draw_pic(const Ui2Pic &p, int sx, int sy, int w, int h, int dx, int dy, int alpha) {
  if (w <= 0 || h <= 0) return;
  const int cx0 = imax(dx, band_x0()), cx1 = imin(dx + w - 1, band_x1());
  const int cy0 = imax(dy, band_y0()), cy1 = imin(dy + h - 1, band_y1());
  if (cx0 > cx1 || cy0 > cy1) return;
  draw_pic_region(p, sx, sy, w, h, dx, dy, cx0, cy0, cx1, cy1, iclamp(alpha, 0, 255));
}

bool ui2_crop_draw(const char *name, int sx, int sy, int w, int h, int dx, int dy, int alpha) {
  if (w <= 0 || h <= 0 || alpha <= 0) return true;
  if (!band_hits_y(dy, dy + h - 1) || dx > band_x1() || dx + w - 1 < band_x0()) return true;
  const Ui2Pic *p = widget_pic(name);
  if (!p) return false;
  ui2_crop_draw_pic(*p, sx, sy, w, h, dx, dy, alpha);
  return true;
}

// Coarse geometric rejection before a name lookup for helpers whose picture size is not passed.
static inline bool pic_call_out_of_band(int x, int y) {
  if (y > band_y1() || x > band_x1()) return true;   // top-left is right of / below the band
  if (x + 512 <= band_x0() || y + 512 <= band_y0()) return true;  // no shipped sprite reaches this band
  return false;
}

bool ui2_pic_draw_name(const char *name, int x, int y) {
  if (pic_call_out_of_band(x, y)) return true;
  const Ui2Pic *p = widget_pic(name);
  if (!p) return false;
  ui2_pic_draw(*p, x, y);
  return true;
}

bool ui2_pic_draw_name_a(const char *name, int x, int y, int alpha) {
  if (alpha <= 0) return true;
  if (pic_call_out_of_band(x, y)) return true;
  const Ui2Pic *p = widget_pic(name);
  if (!p) return false;
  if (alpha >= 255) ui2_pic_draw(*p, x, y);
  else ui2_pic_draw_alpha(*p, x, y, alpha);
  return true;
}

bool ui2_icon_pressed(const char *name, int x, int y, bool pressed) {
  if (!band_hits_y(y, y + 139) || x > band_x1() || x + 139 < band_x0()) return true;
  const Ui2Pic *p = widget_pic(name);
  if (!p) return false;
  // UI2-SPEC.md v2 section 3: pressed = same picture x 0.76 = tint black,
  // amount 61 of 256 (NOT ui2_draw's 51).
  if (pressed) ui2_pic_draw_tint(*p, x, y, 0x000000u, 61, 255);
  else ui2_pic_draw(*p, x, y);
  return true;
}

// ---------------------------------------------------------------------------
// 9-slice insets and repetition in steps of the source middle pattern (4 px)
// ---------------------------------------------------------------------------
static const struct {
  const char *name;
  int16_t l, r, t, b;
} kNine[] = {
    {"card_white", 18, 18, 18, 18},       {"card_selected", 18, 18, 34, 34},
    {"card_dark", 22, 22, 40, 36},        {"dialog", 158, 158, 80, 56},
    {"field", 20, 20, 21, 21},            {"cover_shadow", 30, 30, 34, 34},
    {"cover_shadow_light", 20, 20, 22, 22}, {"well", 18, 18, 24, 24},
    {"vtrack_dark", 12, 0, 10, 10},       {"vtrack_fill", 12, 0, 10, 10},
    {"vtrack_fill_off", 12, 0, 10, 10},
    {"track_dark", 10, 10, 12, 0},        {"track_light", 10, 10, 12, 0},
    {"track_fill", 10, 10, 12, 0},        {"track_fill_white", 10, 10, 12, 0},
    {"silver_track", 7, 7, 14, 0},        {"silver_fill", 7, 7, 14, 0},
    {"toast", 38, 38, 80, 0},             {"meter", 10, 10, 16, 0},
    {"meter_fill", 10, 10, 16, 0},        {"btn_slate", 18, 18, 48, 0},
    {"btn_blue", 18, 18, 48, 0},          {"btn_red", 18, 18, 48, 0},
    {"btn_navy", 18, 18, 48, 0},          {"btn_black", 18, 18, 48, 0},
    {"btn_green", 18, 18, 48, 0},         {"btn_grey", 18, 18, 48, 0},
    {"btn_light", 18, 18, 48, 0},         {"btn_small", 18, 18, 42, 0},
    {"tool_slate", 18, 18, 40, 0},        {"tool_blue", 18, 18, 40, 0},
    {"tool_red", 18, 18, 40, 0},          {"btn_playlist", 18, 18, 40, 0},
    {"btn_playlist_lit", 18, 18, 40, 0},  {"key_paper", 16, 16, 46, 0},
    {"key_slate", 16, 16, 46, 0},
};

static bool nine_insets_for(const char *name, Ui2Insets *out) {
  if (!name || !out) return false;
  char base[64];
  size_t n = strlen(name);
  if (n >= 5 && strcmp(name + n - 5, "_down") == 0 && n - 5 < sizeof base) {
    memcpy(base, name, n - 5);
    base[n - 5] = 0;
    name = base;
  }
  for (size_t i = 0; i < sizeof kNine / sizeof kNine[0]; i++) {
    if (strcmp(kNine[i].name, name) == 0) {
      out->l = kNine[i].l;
      out->r = kNine[i].r;
      out->t = kNine[i].t;
      out->b = kNine[i].b;
      return true;
    }
  }
  return false;
}

bool ui2_nine_insets(const char *name, Ui2Insets *out) { return nine_insets_for(name, out); }

// Emit dest columns [dx0,dx1] (inclusive) mapped to source columns starting
// at sx0, advancing by 1 and wrapping every `period` columns when period > 0.
static void nine_emit(uint16_t *drow, int y, int dx0, int dx1, int sx0, int period, int cx0, int cx1, const uint16_t *sc,
                      const uint8_t *sa, int ga) {
  const int a = imax(dx0, cx0), b = imin(dx1, cx1);
  if (a > b || b < cx0 || a > cx1) return;
  int sx;
  if (period > 0) {
    sx = sx0 + ((a - dx0) % period);
  } else {
    sx = sx0 + (a - dx0);
  }
  if (ga >= 255 && period > 0 && b - a + 1 > period) {  // the long middle of a card, bar or button: mostly solid
    bool solid = true;
    for (int i = 0; i < period; i++) solid &= sa[sx0 + i] >= 255;
    if (solid) {
      for (int dx = a; dx < a + period; dx++) {
        drow[dx] = sc[sx];
        if (++sx >= sx0 + period) sx = sx0;
      }
      ui2_repeat_px(drow + a, b - a + 1, period);
      return;
    }
  }
  if (ga >= 255) {
    for (int dx = a; dx <= b; dx++) {
      const int pa = sa[sx];
      if (pa >= 255) drow[dx] = sc[sx];
      else if (pa > 0) drow[dx] = blend565(drow[dx], sc[sx], pa, dx, y);
      sx++;
      if (period > 0 && sx >= sx0 + period) sx = sx0;
    }
  } else {
    for (int dx = a; dx <= b; dx++) {
      const int pa = sa[sx];
      if (pa > 0) put_pixel(drow + dx, sc[sx], (pa * ga + 127) / 255, dx, y);
      sx++;
      if (period > 0 && sx >= sx0 + period) sx = sx0;
    }
  }
}

void ui2_nine_pic(const Ui2Pic &p, const Ui2Insets &in, int x, int y, int w, int h, int alpha) {
  if (ui2_pic_empty(p) || w <= 0 || h <= 0 || alpha <= 0) return;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return;
  if (p.w > UI2_SRC_W_MAX) return;
  const int ga = iclamp(alpha, 0, 255);
  int l = imax(0, in.l), r = imax(0, in.r), t = imax(0, in.t), b = imax(0, in.b);
  if (l + r > p.w) r = imax(0, p.w - l);
  if (t + b > p.h) b = imax(0, p.h - t);
  const int cx0 = imax(x, band_x0()), cx1 = imin(x + w - 1, band_x1());
  const int cy0 = imax(y, band_y0()), cy1 = imin(y + h - 1, band_y1());
  if (cx0 > cx1 || cy0 > cy1) return;
  const int lt = imin(l, w), rt = imin(r, w - lt);
  const int tt = imin(t, h), bt = imin(b, h - tt);
  const int mw = p.w - l - r, mh = p.h - t - b;
  const int mw_eff = mw > 0 ? mw : 0;
  const int mid_sx = mw > 0 ? l : (l < p.w ? l : p.w - 1);
  const int left_dx1 = x + lt - 1;
  const int mid_dx0 = x + lt, mid_dx1 = x + w - rt - 1;
  const int right_dx0 = x + w - rt;
  uint16_t sc[UI2_SRC_W_MAX];
  uint8_t sa[UI2_SRC_W_MAX];
  for (int dy = cy0; dy <= cy1; dy++) {
    const int ty = dy - y;
    int sr;
    if (ty < tt) sr = ty;
    else if (ty >= h - bt) sr = p.h - bt + (ty - (h - bt));
    else if (mh > 0) sr = t + ((ty - tt) % mh);
    else sr = t < p.h ? t : p.h - 1;
    if (sr < 0) sr = 0;
    if (sr >= p.h) sr = p.h - 1;
    if (!decode_pic_row(p, sr, sc, sa)) continue;
    uint16_t *drow = halo_row(dy);
    if (lt > 0) nine_emit(drow, dy, x, left_dx1, 0, 0, cx0, cx1, sc, sa, ga);
    if (mid_dx0 <= mid_dx1 && rt >= 0) {
      if (mw_eff > 0) nine_emit(drow, dy, mid_dx0, mid_dx1, l, mw_eff, cx0, cx1, sc, sa, ga);
      else nine_emit(drow, dy, mid_dx0, mid_dx1, mid_sx, 1, cx0, cx1, sc, sa, ga);
    }
    if (rt > 0) nine_emit(drow, dy, right_dx0, x + w - 1, p.w - rt, 0, cx0, cx1, sc, sa, ga);
  }
}

void ui2_nine(const char *name, int x, int y, int w, int h) { ui2_nine_a(name, x, y, w, h, 255); }

void ui2_nine_a(const char *name, int x, int y, int w, int h, int alpha) {
  if (w <= 0 || h <= 0 || alpha <= 0) return;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return;
  const Ui2Pic *p = widget_pic(name);
  if (!p) return;
  Ui2Insets in;
  if (nine_insets_for(name, &in)) {
    ui2_nine_pic(*p, in, x, y, w, h, alpha);
  } else if (alpha >= 255) {
    ui2_pic_draw(*p, x, y);
  } else {
    ui2_pic_draw_alpha(*p, x, y, iclamp(alpha, 0, 255));
  }
}

bool ui2_tile_pic(const char *name, int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return true;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return true;
  const Ui2Pic *p = widget_pic(name);
  if (!p) return false;
  const int cx0 = imax(x, band_x0()), cx1 = imin(x + w - 1, band_x1());
  const int cy0 = imax(y, band_y0()), cy1 = imin(y + h - 1, band_y1());
  if (cx0 > cx1 || cy0 > cy1) return true;
  const int pw = p->w, ph = p->h;
  if (p->opaque && p->row_off[ph] == (uint32_t)ph) {  // solid, one run per row: a page background
    for (int yy = cy0; yy <= cy1; yy++) {
      const uint16_t *src = p->px + p->runs[(yy - y) % ph].px;
      uint16_t *d = halo_row(yy) + cx0;
      const int n = cx1 - cx0 + 1, first = imin(pw, n), at = (cx0 - x) % pw, head = imin(first, pw - at);
      ui2_copy_px(d, src + at, head);
      if (head < first) ui2_copy_px(d + head, src, first - head);
      ui2_repeat_px(d, n, first);
    }
    return true;
  }
  for (int oy = 0; oy < h; oy += ph) {
    for (int ox = 0; ox < w; ox += pw) {
      const int tx = x + ox, ty = y + oy;
      const int tw = imin(pw, w - ox), th = imin(ph, h - oy);
      const int rx0 = imax(tx, cx0), rx1 = imin(tx + tw - 1, cx1);
      const int ry0 = imax(ty, cy0), ry1 = imin(ty + th - 1, cy1);
      if (rx0 > rx1 || ry0 > ry1) continue;
      draw_pic_region(*p, 0, 0, tw, th, tx, ty, rx0, ry0, rx1, ry1, 255);
    }
  }
  return true;
}

// ---------------------------------------------------------------------------
// Text styles
// ---------------------------------------------------------------------------
static const Ui2TextSpec kStyles[UI2_TS_COUNT] = {
    /* BAR */         {"bold19", 0x000000u, 0, 0x000000u, 0, 0},
    /* BAR_DARK */    {"bold19", 0xFFFFFFu, 1, 0x000000u, 255, 0},
    /* BAR_DARK_NP */ {"bold19", 0xFFFFFFu, -1, 0x000000u, 153, 0},
    /* LABEL */       {"bold19", 0xFFFFFFu, 1, 0x000000u, 255, 0},
    /* ROW */         {"bold22", 0x000000u, 0, 0x000000u, 0, 0},
    /* ROW_SEL */     {"bold22", 0xFFFFFFu, -1, 0x000000u, 115, 0},
    /* ROW_BLUE */    {"bold22", 0x236CC4u, 0, 0x000000u, 0, 0},
    /* ROW_DARK */    {"bold22", 0xFFFFFFu, 1, 0x000000u, 179, 0},
    /* ROW_OFF */     {"bold22", 0xB2B4B7u, 0, 0x000000u, 0, 0},
    /* SUB */         {"reg20", 0x777777u, 0, 0x000000u, 0, 0},
    /* SUB_SETTINGS */{"reg20", 0x666970u, 0, 0x000000u, 0, 0},
    /* DUR */         {"reg20", 0x777777u, 0, 0x000000u, 0, 1},
    /* SUB_SEL */     {"reg20", 0xFFFFFFu, -1, 0x000000u, 89, 0},
    /* SUB_DARK */    {"reg20", 0xB4B9C0u, 1, 0x000000u, 179, 0},
    /* DUR_DARK */    {"reg20", 0xB4B9C0u, 1, 0x000000u, 179, 1},
    /* HEAD */        {"bold19", 0x556574u, 0, 0x000000u, 0, 0},
    /* NOTE */        {"reg16", 0x5E6B7Eu, 0, 0x000000u, 0, 0},
    /* BUTTON */      {"bold19", 0xFFFFFFu, -1, 0x000000u, 255, 0},
    /* BUTTON_DARK*/  {"bold19", 0x23272Cu, 1, 0xFFFFFFu, 179, 0},
    /* KEY */         {"bold22", 0x20242Au, 1, 0xFFFFFFu, 204, 0},
    /* SWITCH_ON */   {"bold16", 0xFFFFFFu, -1, 0x000000u, 115, 0},
    /* SWITCH_OFF */  {"bold16", 0x595E65u, 0, 0x000000u, 0, 0},
    /* DIALOG */      {"bold19", 0xFFFFFFu, -1, 0x000000u, 255, 0},
    /* DIALOG_S */    {"reg16", 0xFFFFFFu, -1, 0x000000u, 255, 0},
    /* NP_TITLE */    {"bold19", 0xFFFFFFu, -1, 0x000000u, 255, 0},
    /* NP_SUB */      {"bold16", 0xA9A9A9u, -1, 0x000000u, 255, 0},
    /* NP_TIME */     {"bold16", 0xFFFFFFu, -1, 0x000000u, 153, 1},
    /* LYRIC */       {"bold22", 0x9EA3AAu, 1, 0x000000u, 204, 0},
    /* LYRIC_ON */    {"bold22", 0xFFFFFFu, 1, 0x000000u, 230, 0},
    /* EMPTY */       {"bold19", 0x707F91u, 0, 0x000000u, 0, 0},
    /* EMPTY_S */     {"reg16", 0x5E6B7Eu, 0, 0x000000u, 0, 0},
    /* SCALE */       {"bold16", 0xB4B9C0u, 1, 0x000000u, 204, 0},
    /* TILE */        {"bold64", 0xFFFFFFu, 1, 0x000000u, 204, 0},
    /* HUGE */        {"bold40", 0xFFFFFFu, 1, 0x000000u, 230, 0},
    /* CLOCK */       {"reg76", 0xFFFFFFu, 1, 0x000000u, 179, 0},
    /* TILE_NAME */   {"bold14", 0xFFFFFFu, 1, 0x000000u, 204, 0},
};

const Ui2TextSpec *ui2_text_spec(Ui2TextStyle st) {
  if (st < 0 || st >= UI2_TS_COUNT) st = UI2_TS_ROW;
  return &kStyles[st];
}

static int digit_cell(const HaloFont &f) {
  int cell = 0;
  for (uint32_t d = 0; d < 10; d++) {
    const HaloMask *g = halo_glyph(f, '0' + d);
    if (g && g->adv > cell) cell = g->adv;
  }
  return cell;
}

struct TextSlot {
  const HaloMask *g;
  int cell_w;
  int inset;
};

static int layout_slots(const HaloFont &f, const char *s, bool tabular, TextSlot *slots, int maxn, int *cell_out) {
  const int cell = tabular ? digit_cell(f) : 0;
  if (cell_out) *cell_out = cell;
  int n = 0;
  const char *p = s;
  while (p && *p && n < maxn) {
    const uint32_t cp = halo_utf8_next(p);
    const HaloMask *g = halo_glyph(f, cp);
    if (!g) continue;
    slots[n].g = g;
    const bool digit = tabular && cell > 0 && cp >= '0' && cp <= '9';
    slots[n].cell_w = digit ? cell : g->adv;
    slots[n].inset = digit ? (cell - g->adv) / 2 : 0;
    n++;
  }
  return n;
}

static int style_width_raw(const HaloFont &f, const char *s, bool tabular) {
  if (!s) return 0;
  if (!tabular) return halo_text_width(f, s, 0);
  TextSlot slots[64];
  int cell;
  const int n = layout_slots(f, s, true, slots, 64, &cell);
  int w = 0;
  for (int i = 0; i < n; i++) w += slots[i].cell_w;
  return w;
}

int ui2_text_style_width(Ui2TextStyle st, const char *s) {
  if (!s) return 0;
  const Ui2TextSpec &sp = kStyles[st];
  const HaloFont *f = ui2_font(sp.font);
  if (!f) return 0;
  return style_width_raw(*f, s, sp.tabular != 0);
}

int ui2_text_style_line_height(Ui2TextStyle st) {
  const Ui2TextSpec &sp = kStyles[st];
  const HaloFont *f = ui2_font(sp.font);
  return f ? f->line : 0;
}

// Halo's ellipsis metrics (halo_draw.cpp ell_r/ell_w), for the tabular path.
static inline float ell_radius(const HaloFont &f) { return fmaxf(1.2f, f.size * 0.06f); }
static inline int ell_width(const HaloFont &f) {
  const float r = ell_radius(f);
  return (int)(r * 2 * 3 + r * 2.2f * 2 + f.size * 0.08f + 0.5f);
}

struct TextCut {
  TextSlot slots[64];
  int n = 0;
  bool cut = false;
  int width = 0;  // total including ellipsis width when cut
  int cell = 0;
};

static void layout_tabular_cut(const HaloFont &f, const char *s, int max_w, TextCut &o) {
  o.n = layout_slots(f, s, true, o.slots, 64, &o.cell);
  int w = 0;
  for (int i = 0; i < o.n; i++) w += o.slots[i].cell_w;
  o.cut = false;
  o.width = w;
  if (max_w > 0 && w > max_w) {
    o.cut = true;
    const int ew = ell_width(f);
    while (o.n > 0 && w + ew > max_w) w -= o.slots[--o.n].cell_w;
    while (o.n > 0 && o.slots[o.n - 1].g->w <= 1 && o.slots[o.n - 1].g->h <= 1) w -= o.slots[--o.n].cell_w;
    o.width = w + ew;
  }
}

// Layout of non-cut text (used by the 18 px fade path).
static void layout_fade(const HaloFont &f, const char *s, bool tabular, TextSlot *slots, int &n) {
  n = layout_slots(f, s, tabular, slots, 64, nullptr);
}

static void draw_slots_mask(const HaloFont &f, const TextSlot *slots, int n, bool cut, int X, int top, uint32_t rgb,
                            float alpha) {
  if (alpha <= 0) return;
  int pen = 0;
  for (int i = 0; i < n; i++) {
    const HaloMask &g = *slots[i].g;
    halo_mask(g, (float)(X + pen + slots[i].inset + g.ox), (float)(top + g.oy), rgb, alpha);
    pen += slots[i].cell_w;
  }
  if (cut) {
    const float r = ell_radius(f), step = r * 4.2f;
    const float bx = (float)X + (float)pen + f.size * 0.08f + r;
    const float by = (float)top + f.ascent - r;
    for (int i = 0; i < 3; i++) halo_circle(bx + i * step, by, r, rgb, alpha);
  }
}

static int aligned_start(int x, int align, int width) {
  float fx = (float)x;
  if (align == 1) fx -= width * 0.5f;
  else if (align == 2) fx -= (float)width;
  return (int)floorf(fx + 0.5f);
}

static int draw_text_style_impl(Ui2TextStyle st, const char *s, int x, int baseline, int align, int max_w,
                                float alpha, bool fade) {
  if (!s || alpha <= 0) return 0;
  const Ui2TextSpec &sp = kStyles[st];
  const HaloFont *fp = ui2_font(sp.font);
  if (!fp) return 0;
  const HaloFont &f = *fp;
  const int top = baseline - f.ascent;
  // Every draw runs once per band: skip pixels where the line does not reach, but still return its width (callers may
  // use the return value from a band draw that happens to miss the text).
  const bool in_band = !(top - 4 > band_y1() || top + f.line + 8 < band_y0());
  const bool has_shadow = sp.shadow_dy != 0 && sp.shadow_alpha > 0;
  const float sh_a = (sp.shadow_alpha / 255.0f) * alpha;

  if (fade) {
    TextSlot slots[64];
    int n = 0;
    layout_fade(f, s, sp.tabular != 0, slots, n);
    int total = 0;
    for (int i = 0; i < n; i++) total += slots[i].cell_w;
    int vis = total;
    const bool cut = max_w > 0 && total > max_w;
    if (cut) vis = max_w;
    if (vis <= 0) return 0;
    if (!in_band) return vis;
    int fx0;
    if (align == 1) fx0 = (int)floorf((float)x - vis * 0.5f + 0.5f);
    else if (align == 2) fx0 = x - vis;
    else fx0 = x;
    const int fx1 = fx0 + vis - 1;  // inclusive
    // clip to band/screen
    const int cx0 = imax(imax(fx0, band_x0()), 0);
    const int cx1 = imin(imin(fx1, band_x1()), HALO_W - 1);
    if (cx0 > cx1) return vis;
    for (int pass = 0; pass < 2; pass++) {
      const bool is_shadow = (pass == 0 && has_shadow);
      if (pass == 0 && !has_shadow) continue;
      const uint32_t col = is_shadow ? sp.shadow_rgb : sp.rgb;
      const float a_pass = is_shadow ? sh_a : alpha;
      if (a_pass <= 0) continue;
      const int dy = is_shadow ? sp.shadow_dy : 0;
      const uint16_t c565 = ui2_rgb565(col);
      int lut[16];
      for (int v = 0; v < 16; v++) lut[v] = (int)lroundf(v / 15.0f * a_pass * 255.0f);
      int pen = 0;
      for (int i = 0; i < n; i++) {
        const HaloMask &g = *slots[i].g;
        const int gx = fx0 + pen + slots[i].inset + g.ox;
        const int gy = top + dy + g.oy;
        pen += slots[i].cell_w;
        const int stride = (g.w + 1) / 2;
        const int ya = imax(gy, band_y0()), yb = imin(gy + g.h - 1, band_y1());
        if (ya > yb) continue;
        const int ga = imax(gx, cx0), gb = imin(gx + g.w - 1, cx1);
        if (ga > gb) continue;
        for (int yy = ya; yy <= yb; yy++) {
          const uint8_t *bits = g.bits + (yy - gy) * stride;
          uint16_t *drow = halo_row(yy);
          for (int xx = ga; xx <= gb; xx++) {
            const int bi = xx - gx;
            const uint8_t byte = bits[bi >> 1];
            const int v = (bi & 1) ? (byte & 15) : (byte >> 4);
            if (!v) continue;
            const int dist = fx1 - xx + 1;  // px from right edge
            const int A = cut && dist < 18 ? lut[v] * dist / 18 : lut[v];
            if (A > 0) put_pixel(drow + xx, c565, A, xx, yy);
          }
        }
      }
    }
    return vis;
  }

  if (sp.tabular) {
    TextCut tc;
    layout_tabular_cut(f, s, max_w, tc);
    if (tc.width <= 0) return 0;
    if (!in_band) return tc.width;
    const int X = aligned_start(x, align, tc.width);
    if (has_shadow) draw_slots_mask(f, tc.slots, tc.n, tc.cut, X, top + sp.shadow_dy, sp.shadow_rgb, sh_a);
    draw_slots_mask(f, tc.slots, tc.n, tc.cut, X, top, sp.rgb, alpha);
    return tc.width;
  }

  const int fw = max_w > 0 ? halo_text_fit_width(f, s, 0, (float)max_w) : halo_text_width(f, s, 0);
  if (!in_band) return fw;
  if (has_shadow)
    halo_text(f, s, (float)x, (float)(top + sp.shadow_dy), sp.shadow_rgb, sh_a, align, 1.0f, 0, -1, (float)max_w);
  halo_text(f, s, (float)x, (float)top, sp.rgb, alpha, align, 1.0f, 0, -1, (float)max_w);
  return fw;
}

int ui2_text_style(Ui2TextStyle st, const char *s, int x, int baseline, int align, int max_w) {
  return draw_text_style_impl(st, s, x, baseline, align, max_w, 1.0f, false);
}

int ui2_text_style_a(Ui2TextStyle st, const char *s, int x, int baseline, int align, int max_w, float alpha) {
  return draw_text_style_impl(st, s, x, baseline, align, max_w, fclamp(alpha, 0.0f, 1.0f), false);
}

int ui2_text_fade(Ui2TextStyle st, const char *s, int x, int baseline, int align, int max_w) {
  return draw_text_style_impl(st, s, x, baseline, align, max_w, 1.0f, true);
}

// ---------------------------------------------------------------------------
// Bars, battery
// ---------------------------------------------------------------------------
int ui2_battery_bucket(int pct) {
  if (pct <= 0) return 0;
  if (pct <= 14) return 10;
  if (pct <= 29) return 20;
  if (pct <= 49) return 40;
  if (pct <= 69) return 60;
  if (pct <= 89) return 80;
  return 100;
}

void ui2_battery_tracker_reset(Ui2BatteryTracker *t, int pct) {
  if (t) t->bucket = ui2_battery_bucket(pct);
}

// Borders between buckets, indexed by the upper bucket's entry:
// 0 | 1..14(10) | 15..29(20) | 30..49(40) | 50..69(60) | 70..89(80) | 90+(100)
static int bucket_bounds(int bucket) {
  switch (bucket) {
    case 10: return 1;
    case 20: return 15;
    case 40: return 30;
    case 60: return 50;
    case 80: return 70;
    case 100: return 90;
    default: return 0;
  }
}

int ui2_battery_tracker_update(Ui2BatteryTracker *t, int pct) {
  if (!t) return ui2_battery_bucket(pct);
  const int target = ui2_battery_bucket(pct);
  if (target == t->bucket) return t->bucket;
  if (target > t->bucket) {
    if (pct >= bucket_bounds(target) + 2) t->bucket = target;
  } else {
    if (pct <= bucket_bounds(t->bucket) - 2) t->bucket = target;
  }
  return t->bucket;
}

static int normalize_battery_bucket(int bucket) {
  switch (bucket) {
    case 10: case 20: case 40: case 60: case 80: case 100: return bucket;
    default: return 0;
  }
}

void ui2_battery_draw_bucket_state(int x, int y, bool dark, int bucket, bool charging) {
  if (!band_hits_y(y, y + 15)) return;
  char name[40], plain[32];
  bucket = normalize_battery_bucket(bucket);
  if (charging)
    snprintf(name, sizeof name, "battery_%s_charge_%d", dark ? "dark" : "light", bucket);
  else
    snprintf(name, sizeof name, "battery_%s_%d", dark ? "dark" : "light", bucket);
  if (ui2_pic_draw_name(name, x, y) || !charging) return;
  snprintf(plain, sizeof plain, "battery_%s_%d", dark ? "dark" : "light", bucket);
  ui2_pic_draw_name(plain, x, y);
}

void ui2_battery_draw_bucket(int x, int y, bool dark, int bucket) {
  ui2_battery_draw_bucket_state(x, y, dark, bucket, false);
}

void ui2_battery_draw_state(int x, int y, bool dark, int pct, bool charging) {
  if (pct < 0) return;
  ui2_battery_draw_bucket_state(x, y, dark, ui2_battery_bucket(pct), charging);
}

void ui2_battery_draw(int x, int y, bool dark, int pct) {
  if (pct < 0) return;
  ui2_battery_draw_state(x, y, dark, pct, false);
}

void ui2_bar_draw(const Ui2BarSpec &s) {
  if (!band_hits_y(0, UI2_BAR_H - 1)) return;
  const bool dark = s.mode == UI2_BAR_DARK;
  const char *sfx = dark ? "dark" : "light";
  if (s.draw_fill) ui2_tile_pic(dark ? "bar_dark" : "bar_light", 0, 0, UI2_W, UI2_BAR_H);
  int x = UI2_BAR_SIGN_X0;
  char nm[40], fallback[32];
  if (s.show_play || s.show_pause) {
    if (s.show_play) snprintf(nm, sizeof nm, "stat_play_%s", sfx);
    else snprintf(nm, sizeof nm, "stat_pause_%s", sfx);
    ui2_pic_draw_name(nm, x, UI2_BAR_ICON_Y);
    x -= UI2_BAR_SIGN_STEP;
  }
  if (s.show_bt) {
    if (s.bt_connected) snprintf(nm, sizeof nm, "stat_bluetooth_connected_%s", sfx);
    else snprintf(nm, sizeof nm, "stat_bluetooth_%s", sfx);
    if (!ui2_pic_draw_name(nm, x, UI2_BAR_ICON_Y) && s.bt_connected) {
      snprintf(fallback, sizeof fallback, "stat_bluetooth_%s", sfx);
      ui2_pic_draw_name(fallback, x, UI2_BAR_ICON_Y);
    }
    x -= UI2_BAR_SIGN_STEP;
  }
  // Round 14 UI3 7.3 item 3: an unknown bucket (-1) or empty (0) draws no battery.
  if (s.show_battery && s.battery_pct > 0)
    ui2_battery_draw_bucket_state(UI2_BAR_BATTERY_X, UI2_BAR_ICON_Y, dark, s.battery_pct, s.show_charge);
  if (s.show_back) {
    snprintf(nm, sizeof nm, "bar_back_%s", sfx);
    ui2_pic_draw_name(nm, UI2_BAR_BACK_X, UI2_BAR_ICON_Y);
  }
  const Ui2TextStyle dark_st = s.dark_above ? UI2_TS_BAR_DARK_NP : UI2_TS_BAR_DARK;
  if (s.title) {
    const int tx = s.show_back ? UI2_BAR_TITLE_X_BACK : UI2_BAR_TITLE_X;
    const int maxw = imax(0, x + 10 - tx);
    ui2_text_style(dark ? dark_st : UI2_TS_BAR, s.title, tx, UI2_BAR_TEXT_BASELINE, 0, maxw);
  } else if (s.time) {
    ui2_text_style(dark_st, s.time, UI2_BAR_TIME_X, UI2_BAR_TEXT_BASELINE, 1, 0);
  }
}

void ui2_bar_shadow(int y) {
  if (!band_hits_y(y, y + 5)) return;
  ui2_tile_pic("bar_shadow", 0, y, UI2_W, 6);
}

Ui2BarRects ui2_bar_touch_rects(bool has_back, bool has_play, int reach) {
  Ui2BarRects r;
  const int x0 = has_back ? 80 : 0;
  const int x1 = has_play ? 280 : UI2_W;
  if (has_back) r.back = {0, 0, 80, reach};
  r.title = {x0, 0, imax(0, x1 - x0), reach};
  if (has_play) r.play = {280, 0, 80, reach};
  return r;
}

// ---------------------------------------------------------------------------
// Rows, cards, backgrounds
// ---------------------------------------------------------------------------
void ui2_row_white(int y, bool strip) {
  if (!band_hits_y(y, y + UI2_ROW_H - 1)) return;
  if (strip) {
    ui2_tile_pic("row_white", 0, y, 332, UI2_ROW_H);
    ui2_fill(332, y, UI2_W - 1, y + UI2_ROW_H - 1, UI2_COL_WHITE);
  } else {
    ui2_tile_pic("row_white", 0, y, UI2_W, UI2_ROW_H);
  }
}

void ui2_row_selected(int y, float fade, bool strip) {
  if (!band_hits_y(y, y + UI2_ROW_H - 1)) return;
  const float f = fclamp(fade, 0.0f, 1.0f);
  if (f <= 0.0f) {
    ui2_row_white(y, strip);
    return;
  }
  const int w = strip ? 332 : UI2_W;
  const Ui2Pic *p = widget_pic("row_selected");
  if (!p) return;
  if (f < 1.0f) {
    ui2_row_white(y, strip);
    const int ga = (int)lroundf(f * 255.0f);
    const int cx0 = imax(0, band_x0()), cx1 = imin(w - 1, band_x1());
    const int cy0 = imax(y, band_y0()), cy1 = imin(y + UI2_ROW_H - 1, band_y1());
    if (cx0 <= cx1 && cy0 <= cy1) {
      for (int oy = 0; oy < UI2_ROW_H; oy += p->h) {
        for (int ox = 0; ox < w; ox += p->w) {
          const int tx = ox, ty = y + oy;
          const int tw = imin(p->w, w - ox), th = imin(p->h, UI2_ROW_H - oy);
          const int rx0 = imax(tx, cx0), rx1 = imin(tx + tw - 1, cx1);
          const int ry0 = imax(ty, cy0), ry1 = imin(ty + th - 1, cy1);
          if (rx0 <= rx1 && ry0 <= ry1) draw_pic_region(*p, 0, 0, tw, th, tx, ty, rx0, ry0, rx1, ry1, ga);
        }
      }
    }
  } else {
    ui2_tile_pic("row_selected", 0, y, w, UI2_ROW_H);
  }
  if (strip) ui2_fill(332, y, UI2_W - 1, y + UI2_ROW_H - 1, UI2_COL_WHITE);
}

void ui2_row_arrow(int x, int y, bool selected) {
  if (!band_hits_y(y, y + 19)) return;
  ui2_pic_draw_name(selected ? "row_arrow_sel" : "row_arrow", x, y);
}

void ui2_row_draw(const Ui2RowSpec &r) {
  if (!band_hits_y(r.y, r.y + UI2_ROW_H - 1)) return;
  if (r.bg) {
    if (r.selected) ui2_row_selected(r.y, r.sel_fade, r.strip);
    else ui2_row_white(r.y, r.strip);
  }
  const int maxw = r.max_w > 0 ? r.max_w : UI2_W - r.title_x - 16;
  const Ui2TextStyle ts = (Ui2TextStyle)(r.title_style >= 0 ? r.title_style
                                                              : (r.selected ? UI2_TS_ROW_SEL : UI2_TS_ROW));
  const Ui2TextStyle ss = (Ui2TextStyle)(r.sub_style >= 0 ? r.sub_style
                                                            : (r.selected ? UI2_TS_SUB_SEL : UI2_TS_SUB));
  if (r.title) ui2_text_style(ts, r.title, r.title_x, r.y + (r.sub ? 27 : 40), 0, maxw);
  if (r.sub) ui2_text_style(ss, r.sub, r.title_x, r.y + 50, 0, maxw);
  if (r.arrow) ui2_row_arrow(r.arrow_x, r.y + 22, r.selected);
  if (r.playing) ui2_pic_draw_name(r.playing, r.playing_x, r.y + 20);
}

void ui2_card_rect(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return;
  ui2_nine("card_white", x, y, w, h);
}

void ui2_card_draw(int y, int rows) {
  if (rows <= 0) return;
  if (!band_hits_y(y - 4, y - 4 + rows * UI2_ROW_H + 7)) return;
  ui2_card_rect(UI2_CARD_X, y - 4, UI2_CARD_W, rows * UI2_ROW_H + 8);
}

void ui2_card_selected_rect(int x, int y, int w, int h, float fade) {
  if (w <= 0 || h <= 0) return;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return;
  const float f = fclamp(fade, 0.0f, 1.0f);
  if (f <= 0.0f) return;
  if (f < 1.0f) ui2_card_rect(x, y, w, h);
  ui2_nine_a("card_selected", x, y, w, h, (int)lroundf(f * 255.0f));
}

void ui2_card_selected(int y, int rows, float fade) {
  if (rows <= 0) return;
  if (!band_hits_y(y - 4, y - 4 + rows * UI2_ROW_H + 7)) return;
  ui2_card_selected_rect(UI2_CARD_X, y - 4, UI2_CARD_W, rows * UI2_ROW_H + 8, fade);
}

void ui2_separator(int x0, int x1, int y, uint32_t rgb) {
  if (y < band_y0() || y > band_y1()) return;
  ui2_fill(x0, y, x1, y, rgb);
}

void ui2_card_line(int row_y) {
  const int y = row_y + UI2_ROW_H - 1;
  if (y < band_y0() || y > band_y1()) return;
  ui2_separator(9, 350, y, UI2_COL_DIVIDER);
}

void ui2_page_stripes(int y, int h) { ui2_tile_pic("page_stripes", 0, y, UI2_W, h); }
void ui2_page_cloth(int y, int h) { ui2_tile_pic("page_cloth", 0, y, UI2_W, h); }
void ui2_page_empty(int y, int h) { ui2_tile_pic("page_empty", 0, y, UI2_W, h); }

// ---------------------------------------------------------------------------
// Buttons, field, keys, switch
// ---------------------------------------------------------------------------
static bool g_press_shown = true;

bool ui2_press_shown(void) { return g_press_shown; }

void ui2_press_tick(void) {
  static float x, y;
  static uint32_t since;
  const HaloFinger &f = halo_finger;
  const bool was = g_press_shown;
  if (!f.down) {
    g_press_shown = true;
  } else if (f.pressed || fabsf(f.x - x) > 4.0f || fabsf(f.y - y) > 4.0f) {
    g_press_shown = false;
    x = f.x;
    y = f.y;
    since = f.pressed ? f.t0 : halo_ms();
  } else if (!was && !f.dragging && halo_ms() - since >= 100u) {
    g_press_shown = true;
  }
}

const char *ui2_button_sprite(Ui2ButtonKind kind, bool pressed) {
  switch (kind) {
    case UI2_BTN_SLATE: return pressed ? "btn_slate_down" : "btn_slate";
    case UI2_BTN_RED: return pressed ? "btn_red_down" : "btn_red";
    case UI2_BTN_NAVY: return pressed ? "btn_navy_down" : "btn_navy";
    case UI2_BTN_BLACK: return pressed ? "btn_black_down" : "btn_black";
    case UI2_BTN_SMALL: return pressed ? "btn_small_down" : "btn_small";
    case UI2_BTN_PLAYLIST: return pressed ? "btn_playlist_down" : "btn_playlist";
    case UI2_BTN_PLAYLIST_LIT: return pressed ? "btn_playlist_lit_down" : "btn_playlist_lit";
    default: return "btn_slate";
  }
}

void ui2_button_draw(Ui2ButtonKind kind, int x, int y, int w, const char *label, bool pressed, int h,
                     int label_style) {
  const bool small = (kind == UI2_BTN_SMALL);
  if (h <= 0) h = small ? 42 : 48;
  if (w <= 0 || h <= 0) return;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return;
  ui2_nine(ui2_button_sprite(kind, pressed && g_press_shown), x, y, w, h);
  if (!label) return;
  const Ui2TextStyle st =
      (Ui2TextStyle)(label_style >= 0 ? label_style : (kind == UI2_BTN_SMALL ? UI2_TS_BUTTON_DARK : UI2_TS_BUTTON));
  const int baseline = y + (h - 2) / 2 + 6;
  ui2_text_style(st, label, x + w / 2, baseline, 1, imax(0, w - 12));
}

const char *ui2_tool_sprite(Ui2ToolKind kind, bool pressed) {
  switch (kind) {
    case UI2_TOOL_BLUE: return pressed ? "tool_blue_down" : "tool_blue";
    case UI2_TOOL_RED: return pressed ? "tool_red_down" : "tool_red";
    default: return pressed ? "tool_slate_down" : "tool_slate";
  }
}

void ui2_tool_button_draw(Ui2ToolKind kind, int x, int y, int w, const char *label, bool pressed, int h,
                          int label_style) {
  if (h <= 0) h = 40;
  if (w <= 0 || h <= 0) return;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return;
  ui2_nine(ui2_tool_sprite(kind, pressed && g_press_shown), x, y, w, h);
  if (!label) return;
  const Ui2TextStyle st = (Ui2TextStyle)(label_style >= 0 ? label_style : UI2_TS_BUTTON);
  const int baseline = y + (h - 2) / 2 + 6;
  ui2_text_style(st, label, x + w / 2, baseline, 1, imax(0, w - 12));
}

void ui2_field_draw(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return;
  ui2_nine("field", x, y, w, h);
}

const char *ui2_key_sprite(Ui2KeyKind kind, bool pressed) {
  if (kind == UI2_KEY_SLATE) return pressed ? "key_slate_down" : "key_slate";
  return pressed ? "key_paper_down" : "key_paper";
}

void ui2_key_draw(Ui2KeyKind kind, int x, int y, int w, int h, bool pressed) {
  if (w <= 0 || h <= 0) return;
  if (!band_hits_y(y, y + h - 1) || x > band_x1() || x + w - 1 < band_x0()) return;
  ui2_nine(ui2_key_sprite(kind, pressed), x, y, w, h);
}

void ui2_switch_draw(int x, int y, bool on, bool with_label) {
  if (!band_hits_y(y, y + UI2_SWITCH_H - 1) || x > band_x1() || x + UI2_SWITCH_W - 1 < band_x0()) return;
  ui2_pic_draw_name(on ? "switch_on" : "switch_off", x, y);
  if (!with_label) return;
  if (on) ui2_text_style(UI2_TS_SWITCH_ON, "ON", x + 20, y + 22, 1, 40);
  else ui2_text_style(UI2_TS_SWITCH_OFF, "OFF", x + 41, y + 22, 1, 40);
}

void ui2_switch_draw_anim(int x, int y, bool on, float knob_t, bool with_label) {
  if (!band_hits_y(y, y + UI2_SWITCH_H - 1) || x > band_x1() || x + UI2_SWITCH_W - 1 < band_x0()) return;
  const float t = fclamp(knob_t, 0.0f, 1.0f);
  // Resting target states keep the shipped switch_on/off pictures.
  if ((on && t >= 0.999f) || (!on && t <= 0.001f)) {
    ui2_switch_draw(x, y, on, with_label);
    return;
  }
  if (!widget_pic("switch_track_on") || !widget_pic("switch_track_off") || !widget_pic("switch_knob")) {
    ui2_switch_draw(x, y, on, with_label);
    return;
  }
  ui2_pic_draw_name(on ? "switch_track_on" : "switch_track_off", x, y);
  // Knob visible box 20 wide: off x = x+1, on x = x+41 (travel 40 px).
  const int kx = (int)lroundf(1.0f + 40.0f * t);
  ui2_pic_draw_name("switch_knob", x + kx - 2, y);
  if (!with_label) return;
  if (on) ui2_text_style(UI2_TS_SWITCH_ON, "ON", x + 20, y + 22, 1, 40);
  else ui2_text_style(UI2_TS_SWITCH_OFF, "OFF", x + 41, y + 22, 1, 40);
}

static const char *const kBusyPictures[12] = {
    "busy_0", "busy_1", "busy_2", "busy_3", "busy_4", "busy_5",
    "busy_6", "busy_7", "busy_8", "busy_9", "busy_10", "busy_11"};

int ui2_busy_frame(uint32_t ms) { return (int)((ms / 83u) % 12u); }

const char *ui2_busy_picture(int frame) {
  frame %= 12;
  if (frame < 0) frame += 12;
  return kBusyPictures[frame];
}

void ui2_busy_draw(int x, int y, int frame) {
  if (!band_hits_y(y, y + 23) || x > band_x1() || x + 23 < band_x0()) return;
  ui2_pic_draw_name(ui2_busy_picture(frame), x, y);
}

// ---------------------------------------------------------------------------
// Sliders
// ---------------------------------------------------------------------------
Ui2Slider ui2_slider_page() {
  Ui2Slider s;
  s.x = 56; s.y = 99; s.w = 248; s.h = 12;
  s.knob_w = 38; s.knob_dy = -12; s.margin = 15;
  s.track = "track_light"; s.fill = "track_fill"; s.fill_extra = 4;
  return s;
}

Ui2Slider ui2_slider_volume() {
  Ui2Slider s;
  // UI3 7.1: line x 15 to 290 (276 x 14), knob 30 centre travel x 30..276
  // (ends at x 291), silver line, no left speaker sign.
  s.x = 15; s.y = 452; s.w = 276; s.h = 14;
  s.knob_w = 30; s.knob_dy = -8; s.margin = 15;
  s.track = "silver_track"; s.fill = "silver_fill"; s.fill_extra = 0;
  s.round_center = true;
  s.knob = "metal_knob_big";
  s.crop = true;
  return s;
}

Ui2Slider ui2_slider_scrub() {
  Ui2Slider s;
  // UI3 7.1: seek line x 15 y 128, 330 x 14, knob 26 on y 135, silver line.
  s.x = 15; s.y = 128; s.w = 330; s.h = 14;
  s.knob_w = 26; s.knob_dy = -6; s.margin = 0;
  s.track = "silver_track"; s.fill = "silver_fill"; s.fill_extra = 0;
  s.knob = "metal_knob";
  s.crop = true;
  return s;
}

Ui2SliderGeom ui2_slider_geom(const Ui2Slider &s, float value) {
  const float v = fclamp(value, 0.0f, 1.0f);
  const int travel = imax(0, s.w - 2 * s.margin);
  Ui2SliderGeom g;
  const float fd = (float)travel * v;
  g.center_x = s.x + s.margin + (s.round_center ? (int)lroundf(fd) : (int)floorf(fd));
  g.knob_x = g.center_x - s.knob_w / 2;
  g.knob_y = s.y + s.knob_dy;
  g.fill_w = iclamp(g.center_x - s.x + s.fill_extra, 0, s.w);
  return g;
}

void ui2_slider_draw(const Ui2Slider &s, float value) { ui2_slider_draw_a(s, value, 255); }

void ui2_slider_draw_a(const Ui2Slider &s, float value, int alpha) {
  if (alpha <= 0) return;
  const int ga = iclamp(alpha, 0, 255);
  const Ui2SliderGeom g = ui2_slider_geom(s, value);
  int y0 = s.y, y1 = s.y + s.h - 1;
  if (s.knob_w > 0) {
    if (g.knob_y < y0) y0 = g.knob_y;
    if (g.knob_y + s.knob_w - 1 > y1) y1 = g.knob_y + s.knob_w - 1;
  }
  if (!band_hits_y(y0, y1)) return;
  if (s.crop) {
    // Silver 330x14 pictures: 9-slice with r7 caps (UI3 7.1); a 330 line is
    // drawn 1:1, the 276 volume line and the fill keep rounded caps.
    if (s.track) ui2_nine_a(s.track, s.x, s.y, s.w, s.h, ga);
    if (s.fill && g.fill_w > 0) ui2_nine_a(s.fill, s.x, s.y, g.fill_w, s.h, ga);
  } else {
    if (s.track) ui2_nine_a(s.track, s.x, s.y, s.w, s.h, ga);
    if (s.fill && g.fill_w > 0) ui2_nine_a(s.fill, s.x, s.y, g.fill_w, s.h, ga);
  }
  if (s.knob_w > 0) {
    const char *kn = s.knob ? s.knob : (s.knob_w >= 38 ? "knob" : "knob_small");
    if (ga >= 255) ui2_pic_draw_name(kn, g.knob_x, g.knob_y);
    else ui2_pic_draw_name_a(kn, g.knob_x, g.knob_y, ga);
  }
}

void ui2_slider_drag_begin(Ui2SliderDrag *d, int finger_x, float value) {
  if (!d) return;
  d->active = 1;
  d->start_x = finger_x;
  d->start_value = fclamp(value, 0.0f, 1.0f);
}

float ui2_slider_drag_move(const Ui2SliderDrag *d, const Ui2Slider &s, int finger_x) {
  if (!d || !d->active) return 0.0f;
  const int travel = imax(1, s.w - 2 * s.margin);
  const float v = d->start_value + (float)(finger_x - d->start_x) / (float)travel;
  return fclamp(v, 0.0f, 1.0f);
}

// ---------------------------------------------------------------------------
// Equalizer
// ---------------------------------------------------------------------------
int ui2_eq_db_to_y(float db) {
  const float d = fclamp(db, -12.0f, 12.0f);
  return (int)lroundf((float)UI2_EQ_MID - d * (112.0f / 12.0f));
}

float ui2_eq_y_to_db(int y) {
  const float d = ((float)UI2_EQ_MID - (float)y) * 12.0f / 112.0f;
  return fclamp(d, -12.0f, 12.0f);
}

Ui2EqBandGeom ui2_eq_band_geom(int index, float db) {
  Ui2EqBandGeom g;
  g.cx = UI2_EQ_X0 + UI2_EQ_PITCH * iclamp(index, 0, UI2_EQ_BANDS - 1);
  g.y = ui2_eq_db_to_y(db);
  g.track_x = g.cx - 6;
  g.track_y = UI2_EQ_TOP - 8;
  g.track_w = 12;
  g.track_h = 240;
  g.knob_x = g.cx - 13;
  g.knob_y = g.y - 12;
  g.knob_w = 26;
  g.knob_h = 26;
  g.fill_x = g.cx - 6;
  g.fill_w = 12;
  g.has_fill = fabsf(db) > 1.0f;
  if (g.has_fill) {
    const int a = imin(g.y, UI2_EQ_MID), b = imax(g.y, UI2_EQ_MID);
    g.fill_y = a - 3;
    g.fill_h = imax(b - a + 6, 20);
  }
  return g;
}

void ui2_eq_band_draw(int index, float db) {
  const Ui2EqBandGeom g = ui2_eq_band_geom(index, db);
  int y0 = g.track_y, y1 = g.track_y + g.track_h - 1;
  if (g.knob_y < y0) y0 = g.knob_y;
  if (g.knob_y + g.knob_h - 1 > y1) y1 = g.knob_y + g.knob_h - 1;
  if (g.has_fill) {
    if (g.fill_y < y0) y0 = g.fill_y;
    if (g.fill_y + g.fill_h - 1 > y1) y1 = g.fill_y + g.fill_h - 1;
  }
  if (!band_hits_y(y0, y1)) return;
  ui2_nine("vtrack_dark", g.track_x, g.track_y, g.track_w, g.track_h);
  if (g.has_fill) ui2_nine("vtrack_fill", g.fill_x, g.fill_y, g.fill_w, g.fill_h);
  ui2_pic_draw_name("knob_small", g.knob_x, g.knob_y);
}

void ui2_eq_grid_draw() {
  if (!band_hits_y(116, 407)) return;
  ui2_nine("well", 6, 116, 348, 292);
  static const int dbs[5] = {12, 6, 0, -6, -12};
  for (int i = 0; i < 5; i++) {
    const int y = ui2_eq_db_to_y((float)dbs[i]);
    ui2_fill_alpha(42, y, 347, y, 0xFFFFFFu, dbs[i] == 0 ? 56 : 23);
    // UI2-SPEC.md v2 equalizer table: words only at +12, 0, -12.
    if (dbs[i] == 12) ui2_text_style(UI2_TS_SCALE, "+12", 38, y + 5, 2, 30);
    else if (dbs[i] == 0) ui2_text_style(UI2_TS_SCALE, "0", 38, y + 5, 2, 30);
    else if (dbs[i] == -12) ui2_text_style(UI2_TS_SCALE, "-12", 38, y + 5, 2, 30);
  }
}

// ---------------------------------------------------------------------------
// Dialog, kept page, toast, volume panel, letter strip
// ---------------------------------------------------------------------------
void ui2_kept_page_draw(const Ui2Pic *page, int x, int y, int alpha) {
  if (!page || ui2_pic_empty(*page) || alpha <= 0) return;
  if (!band_hits_y(y, y + page->h - 1) || x > band_x1() || x + page->w - 1 < band_x0()) return;
  if (alpha >= 255) ui2_pic_draw(*page, x, y);
  else ui2_pic_draw_alpha(*page, x, y, alpha);
}

void ui2_dim_page_buf(uint16_t *fb, int stride_px, int x0, int y0, int w, int h, float factor) {
  if (!fb || w <= 0 || h <= 0) return;
  static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  for (int j = 0; j < h; j++) {
    const int y = y0 + j;
    if (y < 0 || y >= HALO_H) continue;
    uint16_t *row = fb + (size_t)y * (size_t)stride_px;
    for (int i = 0; i < w; i++) {
      const int x = x0 + i;
      if (x < 0 || x >= HALO_W) continue;
      const uint16_t v = HALO_PX(row[x]);
      const int r5 = (v >> 11) & 31, g6 = (v >> 5) & 63, b5 = v & 31;
      const int r8 = (r5 << 3) | (r5 >> 2);
      const int g8 = (g6 << 2) | (g6 >> 4);
      const int b8 = (b5 << 3) | (b5 >> 2);
      const float t = ((float)BAYER[y & 3][x & 3] + 0.5f) / 16.0f;
      int r = (int)floorf((r8 / 255.0f) * factor * 31.0f + t);
      int g = (int)floorf((g8 / 255.0f) * factor * 63.0f + t);
      int b = (int)floorf((b8 / 255.0f) * factor * 31.0f + t);
      r = iclamp(r, 0, 31);
      g = iclamp(g, 0, 63);
      b = iclamp(b, 0, 31);
      row[x] = HALO_PX((uint16_t)((r << 11) | (g << 5) | b));
    }
  }
}

static Ui2ButtonKind dialog_btn_kind(int kind) {
  switch (kind) {
    case UI2_DIALOG_BTN_RED: return UI2_BTN_RED;
    case UI2_DIALOG_BTN_BLACK: return UI2_BTN_BLACK;
    case UI2_DIALOG_BTN_SLATE: return UI2_BTN_SLATE;
    default: return UI2_BTN_NAVY;
  }
}

void ui2_dialog_draw(const Ui2DialogSpec &d, const Ui2Pic *dim_kept_page) {
  if (dim_kept_page) ui2_pic_draw(*dim_kept_page, 0, 0);
  const int ga = iclamp(d.fade, 0, 255);
  if (ga <= 0) return;
  if (!band_hits_y(d.y, d.y + d.h - 1)) return;
  const float a = ga / 255.0f;
  ui2_nine_a("dialog", d.x, d.y, d.w, d.h, ga);
  const int cx = d.x + d.w / 2;
  if (d.title) ui2_text_style_a(UI2_TS_DIALOG, d.title, cx, d.y + 64, 1, imax(0, d.w - 60), a);
  if (d.line1) ui2_text_style_a(UI2_TS_DIALOG_S, d.line1, cx, d.y + 89, 1, imax(0, d.w - 60), a);
  if (d.line2) ui2_text_style_a(UI2_TS_DIALOG_S, d.line2, cx, d.y + 108, 1, imax(0, d.w - 60), a);
  const int n = iclamp(d.nbuttons, 0, 2);
  const int by = d.y + d.h - 72;
  const int bh = 48;
  for (int i = 0; i < n; i++) {
    int bx, bw;
    if (n == 1) {
      bx = d.x + 24;
      bw = d.w - 48;
    } else {
      bw = (d.w - 48 - 8) / 2;
      bx = d.x + 24 + i * (bw + 8);
    }
    const Ui2ButtonKind bk = dialog_btn_kind(d.buttons[i].kind);
    if (ga >= 255) {
      ui2_button_draw(bk, bx, by, bw, d.buttons[i].label, false, bh, -1);
    } else {
      ui2_nine_a(ui2_button_sprite(bk, false), bx, by, bw, bh, ga);
      if (d.buttons[i].label)
        ui2_text_style_a(UI2_TS_BUTTON, d.buttons[i].label, bx + bw / 2, by + (bh - 2) / 2 + 6, 1, imax(0, bw - 12), a);
    }
  }
}

Ui2TouchRect ui2_dialog_button_touch(const Ui2DialogSpec &d, int i) {
  Ui2TouchRect r;
  const int n = iclamp(d.nbuttons, 0, 2);
  if (i < 0 || i >= n) return r;
  const int by = d.y + d.h - 72;
  r.y = by - 6;
  r.h = 60;
  if (n == 1) {
    r.x = d.x + 16;
    r.w = d.w - 32;
  } else {
    const int half = (d.w - 32) / 2;
    r.x = d.x + 16 + i * half;
    r.w = half;
  }
  return r;
}

// Layout geometry shared by draw and touch.
static void toast_layout(const Ui2ToastSpec &t, int &face_x, int &face_y, int &face_w, int &start_x, int &text_x,
                         int &max_w) {
  const int tw = t.text ? ui2_text_style_width(UI2_TS_BUTTON, t.text) : 0;
  const int check_w = t.show_check ? 32 : 0;
  const int gap = t.show_check ? 8 : 0;
  const int content_w = check_w + gap + tw;
  face_w = iclamp(content_w + 36, 216, 344);
  face_x = (UI2_W - face_w) / 2;
  face_y = t.y + 16;
  const int inner = face_w - 36;
  start_x = (content_w <= inner) ? (face_x + (face_w - content_w) / 2) : (face_x + 18);
  text_x = start_x + check_w + gap;
  max_w = imax(0, face_x + face_w - 18 - text_x);
}

void ui2_toast_draw(const Ui2ToastSpec &t) {
  const int ga = iclamp(t.alpha, 0, 255);
  if (ga <= 0) return;
  if (!band_hits_y(t.y, t.y + 79)) return;
  int face_x, face_y, face_w, start_x, text_x, max_w;
  toast_layout(t, face_x, face_y, face_w, start_x, text_x, max_w);
  ui2_nine_a("toast", face_x - 16, t.y, face_w + 32, 80, ga);
  if (t.show_check) ui2_pic_draw_name_a(t.error ? "toast_error" : "toast_check", start_x, face_y + 8, ga);
  if (t.text && *t.text)
    ui2_text_style_a(UI2_TS_BUTTON, t.text, text_x, face_y + 30, 0, max_w, ga / 255.0f);
}

Ui2TouchRect ui2_toast_touch(const Ui2ToastSpec &t) {
  int face_x, face_y, face_w, start_x, text_x, max_w;
  toast_layout(t, face_x, face_y, face_w, start_x, text_x, max_w);
  (void)start_x;
  (void)text_x;
  (void)max_w;
  return {face_x, face_y, face_w, 48};
}

void ui2_volume_draw(float volume) {
  if (!band_hits_y(142, 337)) return;
  const float v = fclamp(volume, 0.0f, 1.0f);
  ui2_pic_draw_name("volume_panel", 82, 142);
  const char *spk = v <= 0.0f ? "big_speaker_mute"
                              : v < 0.25f ? "big_speaker_0"
                              : v < 0.50f ? "big_speaker_1"
                              : v < 0.75f ? "big_speaker_2"
                                          : "big_speaker_3";
  ui2_pic_draw_name(spk, 134, 172);
  ui2_nine("track_dark", 107, 284, 146, 12);
  const int fw = iclamp((int)lroundf(20.0f + 126.0f * v), 20, 146);
  ui2_nine("track_fill_white", 107, 284, fw, 12);
}

Ui2TouchRect ui2_volume_touch() { return {98, 158, 164, 164}; }

void ui2_index_strip_draw() {
  if (!band_hits_y(UI2_BAR_H, HALO_H - 1)) return;
  ui2_pic_draw_name("index_strip", 336, UI2_BAR_H);
}
Ui2TouchRect ui2_index_touch_rect() { return {328, UI2_BAR_H, 32, 448}; }

int ui2_index_row_from_y(int y, int rows) {
  if (rows <= 0) return 0;
  const int yy = iclamp(y, UI2_BAR_H, UI2_BAR_H + 447);
  const int row = ((yy - UI2_BAR_H) * rows) / 448;
  return iclamp(row, 0, rows - 1);
}

int ui2_index_y_from_row(int row, int rows) {
  if (rows <= 0) return UI2_BAR_H;
  const int r = iclamp(row, 0, rows - 1);
  return UI2_BAR_H + (r * 448) / rows;
}

void ui2_index_tile_draw_a(const char *letter, bool visible, int alpha) {
  if (!visible || alpha <= 0) return;
  if (!band_hits_y(182, 182 + 115) || 16 > band_x1() || 16 + 115 < band_x0()) return;
  if (alpha >= 255) ui2_pic_draw_name("index_tile", 16, 182);
  else ui2_pic_draw_name_a("index_tile", 16, 182, alpha);
  if (letter && *letter)
    ui2_text_style_a(UI2_TS_TILE, letter, 74, 263, 1, 108, (float)alpha / 255.0f);
}

void ui2_index_tile_draw(const char *letter, bool visible) {
  ui2_index_tile_draw_a(letter, visible, 255);
}

// ---------------------------------------------------------------------------
// Inset card sheet (UI3 7.2)
// ---------------------------------------------------------------------------
int ui2_inset_card_y(int nrows) {
  if (nrows < 1) nrows = 1;
  if (nrows > 7) nrows = 7;
  return UI2_INSET_BOTTOM - UI2_INSET_ROW_H * nrows;
}

static inline uint16_t inset_pack565(int r, int g, int b, int x, int y) {
  static const uint8_t kBay[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  if (r < 0) r = 0; else if (r > 255) r = 255;
  if (g < 0) g = 0; else if (g > 255) g = 255;
  if (b < 0) b = 0; else if (b > 255) b = 255;
  const int B = kBay[y & 3][x & 3];
  const int t = ((2 * B + 1) * 255) / 32;
  int r5 = (r * 31 + t) / 255;
  int g6 = (g * 63 + t) / 255;
  int b5 = (b * 31 + t) / 255;
  if (r5 > 31) r5 = 31;
  if (g6 > 63) g6 = 63;
  if (b5 > 31) b5 = 31;
  return HALO_PX((uint16_t)((r5 << 11) | (g6 << 5) | b5));
}

// One row of a card with round corners (radius 10) and a 1 px edge line, both smooth: every corner pixel mixes the page,
// the line and the fill by how much of it each one covers. v: grey of the fill in this row.
static void inset_card_row(int x, int w, int h, int ly, int sy, int v, uint32_t line) {
  const int R = 10;
  const int x0 = imax(x, band_x0()), x1 = imin(x + w - 1, band_x1());
  if (x0 > x1) return;
  uint16_t *row = halo_row(sy);
  const uint16_t ln = halo_565(line);
  uint16_t fill[4];  // the dither repeats every 4 px
  for (int i = 0; i < 4; i++) fill[i] = inset_pack565(v, v, v, i, sy);
  const int ey = imin(ly, h - 1 - ly);  // rows from the nearer end
  for (int sx = x0; sx <= x1; sx++) {
    const int ex = imin(sx - x, x + w - 1 - sx);
    if (ex >= R && ey > 0) { row[sx] = fill[sx & 3]; continue; }
    float d = (float)imin(ex, ey) + 0.5f;  // from the outer edge to the pixel centre
    if (ex < R && ey < R) {
      const float dx = (float)(R - ex) - 0.5f, dy = (float)(R - ey) - 0.5f;
      d = (float)R - sqrtf(dx * dx + dy * dy);
    }
    if (d <= -0.5f) continue;
    const int in = d >= 1.5f ? 255 : d <= 0.5f ? 0 : (int)((d - 0.5f) * 255.0f);
    const uint16_t c = in == 255 ? fill[sx & 3] : in == 0 ? ln : blend565(ln, fill[sx & 3], in, sx, sy);
    row[sx] = d >= 0.5f ? c : blend565(row[sx], c, (int)((d + 0.5f) * 255.0f), sx, sy);
  }
}

void ui2_inset_sheet_draw(const Ui2InsetSheet &s) {
  int n = s.nrows;
  if (!s.rows || n < 1) return;
  if (n > 7) n = 7;
  const int x = UI2_INSET_X, w = UI2_INSET_W, rh = UI2_INSET_ROW_H;
  const int top = ui2_inset_card_y(n);
  const int h = rh * n;
  // Card gradient FAFAFA -> B7B7B7 over all rows, radius 10, edge 8C8C8C.
  if (band_hits_y(top, top + h - 1) && x <= band_x1() && x + w - 1 >= band_x0()) {
    const int den = h > 1 ? h - 1 : 1;
    for (int ly = 0; ly < h; ly++) {
      const int sy = top + ly;
      if (sy < band_y0() || sy > band_y1()) continue;
      inset_card_row(x, w, h, ly, sy, 250 + ((183 - 250) * ly + den / 2) / den, 0x8C8C8Cu);
    }
    // Row separators ACACAC (bottom line) + E2E2E2 (next row top), x 22..337.
    for (int i = 1; i < n; i++) {
      const int y = top + i * rh;
      if (band_hits_y(y - 1, y)) {
        if (y - 1 >= band_y0() && y - 1 <= band_y1()) ui2_fill(22, y - 1, 337, y - 1, 0xACACACu);
        if (y >= band_y0() && y <= band_y1()) ui2_fill(22, y, 337, y, 0xE2E2E2u);
      }
    }
  }
  // Row labels and ticks/spinners.
  for (int i = 0; i < n; i++) {
    const int y = top + i * rh;
    if (!band_hits_y(y, y + rh - 1)) continue;
    const Ui2SheetRow &r = s.rows[i];
    if (r.label && r.label[0]) {
      Ui2TextStyle ts = UI2_TS_ROW;
      if (r.grey) ts = UI2_TS_ROW_OFF;
      else if ((r.blue || s.pressed_row == i) && ui2_press_shown()) ts = UI2_TS_ROW_BLUE;
      ui2_text_style(ts, r.label, 180, y + 33, 1, 230);
    }
    if (r.busy_frame >= 0) {
      char bn[24];
      snprintf(bn, sizeof(bn), "busy_%d", r.busy_frame % 12 < 0 ? 0 : r.busy_frame % 12);
      ui2_pic_draw_name(bn, 300, y + 12);
    } else if (r.tick) {
      ui2_pic_draw_name("check_black", 300, y + 12);
    }
  }
  // Cancel card: gradient 626262->2A2A2A (top half), step 000000->1A1A1A.
  const int cy = UI2_INSET_CANCEL_Y;
  const int lit = s.cancel_pressed && ui2_press_shown() ? 0x30 : 0;
  if (band_hits_y(cy, cy + rh - 1) && x <= band_x1() && x + w - 1 >= band_x0()) {
    for (int ly = 0; ly < rh; ly++) {
      const int sy = cy + ly;
      if (sy < band_y0() || sy > band_y1()) continue;
      const int v = ly < 26 ? 0x62 + ((0x2A - 0x62) * ly) / 26 : (0x1A * (ly - 26)) / 26;
      inset_card_row(x, w, rh, ly, sy, v + lit, 0x000000u);
    }
    ui2_text_style(UI2_TS_BUTTON, "Cancel", 180, 448, 1, 230);
  }
}

int ui2_inset_hit(const Ui2InsetSheet &s, int x, int y) {
  int n = s.nrows;
  if (n < 1) n = 1;
  if (n > 7) n = 7;
  if (x < UI2_INSET_X || x >= UI2_INSET_X + UI2_INSET_W) return UI2_INSET_HIT_OUTSIDE;
  const int top = ui2_inset_card_y(n);
  if (y >= top && y < UI2_INSET_BOTTOM) return (y - top) / UI2_INSET_ROW_H;
  if (y >= UI2_INSET_CANCEL_Y && y < UI2_INSET_CANCEL_Y + UI2_INSET_ROW_H) return UI2_INSET_HIT_CANCEL;
  return UI2_INSET_HIT_OUTSIDE;
}

void ui2_scroll_thumb_draw(int y, int h) {
  if (h <= 0) return;
  if (!band_hits_y(y, y + h - 1)) return;
  ui2_fill_alpha(353, y, 356, y + h - 1, UI2_COL_TRACK_SCROLL, 153);
}

void ui2_cover_shadow_light_draw(int x, int y, int size) {
  if (size <= 0) return;
  if (!band_hits_y(y, y + size - 1) || x > band_x1() || x + size - 1 < band_x0()) return;
  ui2_nine("cover_shadow_light", x, y, size, size);
}
void ui2_cover_shadow_draw(int x, int y, int size) {
  if (size <= 0) return;
  if (!band_hits_y(y, y + size - 1) || x > band_x1() || x + size - 1 < band_x0()) return;
  ui2_nine("cover_shadow", x, y, size, size);
}
