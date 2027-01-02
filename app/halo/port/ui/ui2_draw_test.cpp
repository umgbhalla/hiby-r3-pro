// ui2_draw_test.cpp — self-test for the round-7 depth drawing helpers and hidden
// ui2_demo screen (claude #663). Not part of the normal build (build.sh excludes
// *_test.cpp). Compile and link with the staged host objects (see report commands).
#include <Halo.h>
#include "hiby_display.h"
#include "halo_hiby.h"
#include "halo_input.h"
#include "halo_system.h"
#include "halo_diagnostics.h"
#include "halo_music_ui.h"
#include "ui2_fonts.h"
#include "ui2_draw.h"
#include "ui2_demo.h"
#include "ui2_art_adapt.h"
#include "../hosttest/png.h"

#include <math.h>
#include <vector>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <string>

static int g_checks, g_fails;
static void check(bool ok, const char *fmt, ...) {
  g_checks++;
  if (ok) return;
  g_fails++;
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  printf("FAIL: %s\n", buf);
}

static void mkdir_p(const char *p) {
  std::string cur;
  for (const char *s = p; *s; s++) {
    cur.push_back(*s);
    if (*s == '/') mkdir(cur.c_str(), 0777);
  }
  mkdir(cur.c_str(), 0777);
}

// ---------------------------------------------------------------------------
// Band harness + reference image
// ---------------------------------------------------------------------------
static const int W = 360, H = 480;
static uint16_t g_band[16 * W];
static uint16_t g_ref[W * H];

static inline uint16_t pat(int x, int y) { return (uint16_t)(((x * 37 + y * 101 + 0x1234) * 2654435761u) >> 16); }

static void ref_reset() {
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) g_ref[y * W + x] = pat(x, y);
}

static void band_begin(int y0, int rows, int x0, int x1) {
  for (int i = 0; i < 16 * W; i++) g_band[i] = 0xA5A5;
  for (int r = 0; r < rows; r++)
    for (int x = x0; x <= x1; x++) g_band[r * W + x] = pat(x, y0 + r);
  hb.buf = g_band;
  hb.y = y0;
  hb.rows = rows;
  hb.x0 = x0;
  hb.x1 = x1;
  hb.bx = 0;
  hb.w = W;
}

static void band_check(const char *label, int y0, int rows, int x0, int x1) {
  int bad = 0, bx = -1, by = -1;
  for (int r = 0; r < rows; r++) {
    const uint16_t *brow = g_band + r * W;
    for (int x = 0; x < W; x++) {
      const uint16_t want = (x >= x0 && x <= x1) ? g_ref[(y0 + r) * W + x] : 0xA5A5;
      if (brow[x] != want) {
        if (!bad) bx = x, by = y0 + r;
        bad++;
      }
    }
  }
  if (bad) check(false, "%s: %d band px differ, first (%d,%d) got %04x want %04x", label, bad, bx, by,
                 (unsigned)g_band[(by - y0) * W + bx], (unsigned)g_ref[by * W + bx]);
  else check(true, "%s", label);
}

static inline void ref_blend(int x, int y, uint16_t src, int A) {
  if (A <= 0) return;
  uint16_t &d = g_ref[y * W + x];
  if (A >= 255) {
    d = src;
    return;
  }
  static const int B4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  const int a = (A + 4) >> 3, th = (15 - B4[y & 3][x & 3]) * 2 + 1;
  int dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
  int sr = src >> 11, sg = (src >> 5) & 63, sb = src & 31;
  int r = dr + (((sr - dr) * a + th) >> 5);
  int g = dg + (((sg - dg) * a + th) >> 5);
  int b = db + (((sb - db) * a + th) >> 5);
  d = (uint16_t)((r << 11) | (g << 5) | b);
}
static inline int ref_eff(int pa, int ga) {
  if (pa <= 0 || ga <= 0) return 0;
  if (ga >= 255) return pa;
  return (pa * ga + 127) / 255;
}
static inline uint16_t ref_tint(uint16_t c, uint16_t tint, int amt) {
  if (amt <= 0) return c;
  if (amt >= 256) return tint;
  int inv = 256 - amt;
  int r = (((c >> 11) & 31) * inv + ((tint >> 11) & 31) * amt + 128) >> 8;
  int g = (((c >> 5) & 63) * inv + ((tint >> 5) & 63) * amt + 128) >> 8;
  int b = ((c & 31) * inv + (tint & 31) * amt + 128) >> 8;
  if (r > 31) r = 31;
  if (g > 63) g = 63;
  if (b > 31) b = 31;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

static void ref_fill(int x0, int y0, int x1, int y1, uint16_t c) {
  for (int y = (y0 < 0 ? 0 : y0); y <= y1 && y < H; y++)
    for (int x = (x0 < 0 ? 0 : x0); x <= x1 && x < W; x++) g_ref[y * W + x] = c;
}

static void ref_pic(const Ui2Pic &p, int x, int y, int ga = 255, uint32_t tint_rgb = 0, int amt = 0) {
  const uint16_t tint = halo_565(tint_rgb);
  for (int sy = 0; sy < p.h; sy++) {
    const int ri0 = p.row_off[sy], ri1 = p.row_off[sy + 1];
    for (int ri = ri0; ri < ri1; ri++) {
      const Ui2Run &ru = p.runs[ri];
      for (int k = 0; k < ru.len; k++) {
        const int dx = x + ru.x + k, dy = y + sy;
        if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
        uint16_t c = p.px[ru.px + k];
        if (amt) c = ref_tint(c, tint, amt);
        const int pa = ru.a == UI2_A_OPAQUE ? 255 : p.alpha[ru.a + k];
        const int A = ref_eff(pa, ga);
        ref_blend(dx, dy, c, A);
      }
    }
  }
}

static void ref_gradient(int x0, int y0, int x1, int y1, uint32_t top, uint32_t bot) {
  static const uint8_t B[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  auto lv5 = [](int v) { return v * 2 > 496 ? 496 : v * 2; };
  auto lv6 = [](int v) { return v * 4 > 1008 ? 1008 : v * 4; };
  auto rdiv = [](int n, int d) { return n >= 0 ? (n + d / 2) / d : -((-n + d / 2) / d); };
  const int rt = lv5((top >> 16) & 255), gt = lv6((top >> 8) & 255), bt = lv5(top & 255);
  const int rb = lv5((bot >> 16) & 255), gb = lv6((bot >> 8) & 255), bb = lv5(bot & 255);
  const int den = y1 - y0;
  for (int y = (y0 < 0 ? 0 : y0); y <= y1 && y < H; y++) {
    int rr, gg, b2;
    if (den <= 0) {
      if (y <= y0) rr = rt, gg = gt, b2 = bt;
      else rr = rb, gg = gb, b2 = bb;
    } else if (y <= y0) rr = rt, gg = gt, b2 = bt;
    else if (y >= y1) rr = rb, gg = gb, b2 = bb;
    else {
      const int dy = y - y0;
      rr = rt + rdiv((rb - rt) * dy, den);
      gg = gt + rdiv((gb - gt) * dy, den);
      b2 = bt + rdiv((bb - bt) * dy, den);
    }
    for (int x = (x0 < 0 ? 0 : x0); x <= x1 && x < W; x++) {
      const int t = B[y & 3][x & 3];
      int r = (rr + t) >> 4, g = (gg + t) >> 4, b = (b2 + t) >> 4;
      if (r > 31) r = 31;
      if (g > 63) g = 63;
      if (b > 31) b = 31;
      g_ref[y * W + x] = (uint16_t)((r << 11) | (g << 5) | b);
    }
  }
}

static bool ref_pixel(const Ui2Pic &p, int sr, int sx, uint16_t *c, int *a) {
  if (sr < 0 || sr >= p.h || sx < 0 || sx >= p.w) return false;
  const int ri0 = p.row_off[sr], ri1 = p.row_off[sr + 1];
  for (int ri = ri0; ri < ri1; ri++) {
    const Ui2Run &ru = p.runs[ri];
    if (sx >= ru.x && sx < ru.x + ru.len) {
      *c = p.px[ru.px + sx - ru.x];
      *a = ru.a == UI2_A_OPAQUE ? 255 : p.alpha[ru.a + sx - ru.x];
      return true;
    }
  }
  return false;
}

static void ref_nine(const Ui2Pic &pic, int x, int y, int w, int h, int l, int r, int t, int b, int ga = 255) {
  if (pic.w <= 0 || pic.h <= 0 || w <= 0 || h <= 0) return;
  if (l < 0) l = 0;
  if (r < 0) r = 0;
  if (t < 0) t = 0;
  if (b < 0) b = 0;
  if (l + r > pic.w) r = pic.w - l > 0 ? pic.w - l : 0;
  if (t + b > pic.h) b = pic.h - t > 0 ? pic.h - t : 0;
  int lt = l < w ? l : w, rt = r < w - lt ? r : w - lt;
  int tt = t < h ? t : h, bt = b < h - tt ? b : h - tt;
  const int mc = l < pic.w - r ? l : pic.w - 1;
  const int mr = t < pic.h - b ? t : pic.h - 1;
  for (int ty = 0; ty < h; ty++) {
    int sr;
    if (ty < tt) sr = ty;
    else if (ty >= h - bt) sr = pic.h - bt + (ty - (h - bt));
    else sr = mr;
    if (sr < 0) sr = 0;
    if (sr >= pic.h) sr = pic.h - 1;
    for (int tx = 0; tx < w; tx++) {
      int sx;
      if (tx < lt) sx = tx;
      else if (tx >= w - rt) sx = pic.w - rt + (tx - (w - rt));
      else sx = mc;
      const int dx = x + tx, dy = y + ty;
      if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
      uint16_t c;
      int a;
      if (!ref_pixel(pic, sr, sx, &c, &a)) continue;
      ref_blend(dx, dy, c, ref_eff(a, ga));
    }
  }
}

static void ref_panel(const Ui2Panel &p, int x, int y, int w, int h, int ga = 255) {
  if (!ui2_pic_empty(p.shadow)) {
    const int sx = x - p.pad_l + p.sh_dx, sy = y - p.pad_t + p.sh_dy;
    ref_nine(p.shadow, sx, sy, w + p.pad_l + p.pad_r, h + p.pad_t + p.pad_b, p.sl, p.sr, p.st, p.sb, ga);
  }
  ref_nine(p.face, x, y, w, h, p.l, p.r, p.t, p.b, ga);
}

// ---------------------------------------------------------------------------
// Test media
// ---------------------------------------------------------------------------
static uint32_t s_row[128];
static Ui2Run s_runs[512];
static uint16_t s_px[2048];
static uint8_t s_alpha[2048];
static Ui2Pic make_pic(int w, int h, uint32_t seed, bool add_shadow) {
  static uint16_t raw[64 * 64];
  static uint8_t araw[64 * 64];
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      uint32_t v = (uint32_t)(x * 131 + y * 71 + seed * 9973);
      raw[y * w + x] = (uint16_t)(v * 2654435761u >> 16);
      uint8_t a;
      if (add_shadow) {
        const int dx = x - w / 2, dy = y - h / 2, d2 = dx * dx + dy * dy, r2 = (w / 2 - 2) * (w / 2 - 2);
        if (d2 > r2 + 12) a = 0;
        else if (d2 > r2) a = (uint8_t)(20 + (r2 + 12 - d2) * 5);
        else a = 255;
      } else {
        a = (uint8_t)((x * 3 + y * 5 + seed * 17) % 7);  // 0 -> clear, 6 -> opaque, else alpha
        if (a == 6) a = 255;
        else a = (uint8_t)(a * 40 + 1);
      }
      araw[y * w + x] = a;
    }
  Ui2Arena ar{};
  ar.row_off = s_row;
  ar.row_cap = 128;
  ar.runs = s_runs;
  ar.run_cap = 512;
  ar.px = s_px;
  ar.px_cap = 2048;
  ar.alpha = s_alpha;
  ar.a_cap = 2048;
  Ui2Pic p{};
  const bool ok = ui2_pic_build(p, w, h, raw, araw, ar);
  check(ok, "ui2_pic_build(%dx%d seed %u)", w, h, seed);
  return p;
}

// ---------------------------------------------------------------------------
// Helper tests (direct band context)
// ---------------------------------------------------------------------------
static void test_fill() {
  ref_reset();
  band_begin(32, 16, 40, 120);
  ui2_fill(20, 30, 90, 60, 0x336699);
  ui2_fill_565(60, 35, 300, 44, 0xF800);
  ref_fill(20, 30, 90, 60, halo_565(0x336699));
  ref_fill(60, 35, 300, 44, 0xF800);
  band_check("fill clipped to band", 32, 16, 40, 120);

  ref_reset();
  band_begin(472, 8, 0, 359);
  ui2_fill(-50, 470, 500, 490, 0x00FF00);
  ref_fill(-50, 470, 500, 490, halo_565(0x00FF00));
  band_check("fill overflowing screen", 472, 8, 0, 359);

  // Word alignment: every x offset 0..7 single-row fills.
  for (int off = 0; off < 8; off++) {
    ref_reset();
    band_begin(0, 1, 0, 359);
    ui2_fill(3 + off, 0, 200 + off, 0, 0xABCDEF);
    ref_fill(3 + off, 0, 200 + off, 0, halo_565(0xABCDEF));
    band_check("fill alignment", 0, 1, 0, 359);
  }
}

static void test_pic(const Ui2Pic &p) {
  const struct { int x, y, y0, rows, x0, x1; const char *name; } cases[] = {
      {10, 40, 32, 16, 0, 359, "pic inside"},
      {-4, 30, 32, 16, 0, 25, "pic clip left/top in band"},
      {350, 470, 468, 12, 330, 359, "pic clip right/bottom in band"},
      {10, 40, 32, 16, 120, 359, "pic outside band span"},
      {100, 36, 32, 16, 90, 125, "pic narrow band span"},
  };
  for (auto &c : cases) {
    ref_reset();
    band_begin(c.y0, c.rows, c.x0, c.x1);
    ui2_pic_draw(p, c.x, c.y);
    ref_pic(p, c.x, c.y);
    band_check(c.name, c.y0, c.rows, c.x0, c.x1);
  }
  // global alpha / tint / states
  ref_reset();
  band_begin(64, 16, 0, 359);
  ui2_pic_draw_alpha(p, 20, 66, 128);
  ref_pic(p, 20, 66, 128);
  band_check("pic global alpha", 64, 16, 0, 359);

  ref_reset();
  band_begin(64, 16, 0, 359);
  ui2_pic_draw_tint(p, 60, 66, 0xFFFFFF, 128);
  ref_pic(p, 60, 66, 255, 0xFFFFFF, 128);
  band_check("pic tint 50% white", 64, 16, 0, 359);

  ref_reset();
  band_begin(64, 16, 0, 359);
  ui2_pic_draw_tint(p, 100, 66, 0xFF0000, 256);
  ref_pic(p, 100, 66, 255, 0xFF0000, 256);
  band_check("pic tint 100% red", 64, 16, 0, 359);

  ref_reset();
  band_begin(64, 16, 0, 359);
  ui2_pic_draw_state(p, 140, 66, UI2_STATE_PRESSED);
  ref_pic(p, 140, 66, 255, 0x000000, 51);
  band_check("pic pressed state", 64, 16, 0, 359);

  ref_reset();
  band_begin(64, 16, 0, 359);
  ui2_pic_draw_state(p, 180, 66, UI2_STATE_DISABLED);
  ref_pic(p, 180, 66, (255 * 128 + 127) / 255, 0x808080, 128);
  band_check("pic disabled state", 64, 16, 0, 359);
}

static void test_gradient() {
  // Full screen assembled from 16-row bands vs full reference.
  ref_reset();
  const uint32_t top = 0x14213D, bot = 0x16697A;
  ref_gradient(0, 0, 359, 479, top, bot);
  for (int y = 0; y < 480; y += 16) {
    const int rows = y + 16 <= 480 ? 16 : 480 - y;
    band_begin(y, rows, 0, 359);
    ui2_gradient_v(0, 0, 359, 479, top, bot);
    band_check("gradient full band", y, rows, 0, 359);
  }
  // Chromatic check: no neutral grey endpoints here; count how many adjacent row
  // averages differ by more than 1 8-bit level (should stay small).
  int max_step = 0;
  double prev = -1;
  for (int y = 0; y < 480; y++) {
    double sum = 0;
    for (int x = 0; x < 360; x++) sum += g_ref[y * W + x] >> 5 & 63;
    double avg = sum / 360.0;
    if (prev >= 0 && fabs(avg - prev) > max_step) max_step = (int)fabs(avg - prev);
    prev = avg;
  }
  check(max_step <= 2, "gradient row band step too large: %d", max_step);

  // Clipped rect crossing screen edges, band subset.
  ref_reset();
  band_begin(32, 16, 50, 180);
  ui2_gradient_v(-10, 20, 400, 520, 0xFF0000, 0x0000FF);
  ref_gradient(-10, 20, 400, 520, 0xFF0000, 0x0000FF);
  band_check("gradient clipped rect", 32, 16, 50, 180);

  // Flat gradient must be exact solid colour (no dither when levels exact).
  ref_reset();
  band_begin(0, 16, 0, 359);
  ui2_gradient_v(0, 0, 359, 15, 0x000000, 0x000000);
  ref_gradient(0, 0, 359, 15, 0x000000, 0x000000);
  band_check("gradient flat black", 0, 16, 0, 359);
}

static void test_nine_panel(const Ui2Pic &face, const Ui2Pic &shadow) {
  Ui2Panel p{};
  p.face = face;
  p.l = p.r = p.t = p.b = 6;
  p.shadow = shadow;
  p.sl = p.sr = p.st = p.sb = 8;
  p.pad_l = p.pad_r = p.pad_t = p.pad_b = 6;
  p.sh_dx = 2;
  p.sh_dy = 4;
  const struct { int x, y, w, h, y0, rows, x0, x1; const char *name; } cases[] = {
      {20, 40, 80, 50, 32, 16, 0, 359, "panel inside"},
      {-5, 30, 60, 40, 32, 16, 0, 50, "panel clip left/top"},
      {320, 450, 90, 70, 456, 24 > 16 ? 16 : 24, 250, 359, "panel clip right/bottom"},
      {100, 44, 10, 10, 32, 16, 90, 130, "panel smaller than slices"},
      {10, 10, 40, 30, 100, 16, 0, 359, "panel outside band"},
  };
  for (auto &c : cases) {
    ref_reset();
    band_begin(c.y0, c.rows, c.x0, c.x1);
    ui2_panel_draw(p, c.x, c.y, c.w, c.h);
    ref_panel(p, c.x, c.y, c.w, c.h);
    band_check(c.name, c.y0, c.rows, c.x0, c.x1);
  }
  // Global alpha on panel.
  ref_reset();
  band_begin(32, 16, 0, 359);
  ui2_panel_draw(p, 20, 30, 90, 60, 160);
  ref_panel(p, 20, 30, 90, 60, 160);
  band_check("panel global alpha", 32, 16, 0, 359);
}

static const HaloFont &dtext_font() { return *ui2_font("reg16"); }

static void render_text_full(uint16_t *img, bool helper, const char *s, int x, int y, int depth, int align,
                             int32_t bg, int band_x0, int band_x1) {
  for (int r = 0; r < H; r++)
    for (int c = 0; c < W; c++) img[r * W + c] = pat(c, r);
  for (int by = 0; by < H; by += 16) {
    const int rows = by + 16 <= H ? 16 : H - by;
    hb.buf = img + by * W;
    hb.y = by;
    hb.rows = rows;
    hb.x0 = band_x0;
    hb.x1 = band_x1;
    hb.bx = 0;
    hb.w = W;
    if (helper) {
      ui2_text(dtext_font(), s, x, y, 0xF2F6F8, depth, align, 0, bg, 0.0f, 0x000000, 0.5f, 1.0f);
    } else {
      if (depth == UI2_TEXT_SHADOW)
        halo_text(dtext_font(), s, (float)x, (float)(y + 1), 0x000000, 0.5f, align, 1.0f, 0, -1, 0);
      else if (depth == UI2_TEXT_EDGE) {
        uint32_t hi = ((0xF2 + 255) / 2 << 16) | ((0xF6 + 255) / 2 << 8) | ((0xF8 + 255) / 2);
        halo_text(dtext_font(), s, (float)x, (float)(y + 1), hi, 1.0f, align, 1.0f, 0, -1, 0);
      }
      halo_text(dtext_font(), s, (float)x, (float)y, 0xF2F6F8, 1.0f, align, 1.0f, 0, bg, 0);
    }
  }
}

static void test_text() {
  static uint16_t a[W * H], b[W * H];
  const struct { int x, y; int depth, align; int32_t bg; const char *s; } cases[] = {
      {40, 20, UI2_TEXT_SHADOW, 0, -1, "Shadow Text"},
      {180, 20, UI2_TEXT_SHADOW, 1, -1, "Centred"},
      {340, 20, UI2_TEXT_SHADOW, 2, -1, "Right"},
      {40, 60, UI2_TEXT_EDGE, 0, -1, "Light edge"},
      {40, 100, UI2_TEXT_PLAIN, 0, -1, "Plain"},
      {10, 140, UI2_TEXT_SHADOW, 0, 0x303030, "On solid bg"},
      {330, 200, UI2_TEXT_SHADOW, 0, -1, "Right edge clip"},
      {-8, 260, UI2_TEXT_EDGE, 0, -1, "Left edge clip"},
      {180, 456, UI2_TEXT_SHADOW, 1, -1, "Bottom edge clip"},
  };
  for (auto &c : cases) {
    render_text_full(a, false, c.s, c.x, c.y, c.depth, c.align, c.bg, 0, W - 1);
    render_text_full(b, true, c.s, c.x, c.y, c.depth, c.align, c.bg, 0, W - 1);
    int bad = 0, fx = -1, fy = -1;
    for (int i = 0; i < W * H; i++)
      if (a[i] != b[i]) {
        if (!bad) fx = i % W, fy = i / W;
        bad++;
      }
    check(bad == 0, "text depth=%d align=%d bg=%d: %d px differ first (%d,%d)", c.depth, c.align, (int)c.bg,
          bad, fx, fy);
  }
  // Band x-span clipping: splitting one band into two spans equals one full-span draw.
  render_text_full(a, true, "Span clip text", 100, 300, UI2_TEXT_SHADOW, 0, -1, 0, W - 1);
  render_text_full(b, true, "Span clip text", 100, 300, UI2_TEXT_SHADOW, 0, -1, 0, 160);
  for (int by = 0; by < H; by += 16) {
    const int rows = by + 16 <= H ? 16 : H - by;
    hb.buf = b + by * W;
    hb.y = by;
    hb.rows = rows;
    hb.x0 = 161;
    hb.x1 = W - 1;
    hb.bx = 0;
    hb.w = W;
    ui2_text(dtext_font(), "Span clip text", 100, 300, 0xF2F6F8, UI2_TEXT_SHADOW, 0, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f);
  }
  int bad = 0;
  for (int i = 0; i < W * H; i++)
    if (a[i] != b[i]) bad++;
  check(bad == 0, "text split band spans differ in %d px", bad);
}

static void test_wall_cover(const Ui2Pic &i0, const Ui2Pic &i1) {
  const Ui2Wall wall{0x14213D, 0x16697A, 0, H - 1};
  const struct { int x0, y0, x1, y1; } bands[] = {{0, 0, 359, 15}, {0, 64, 359, 79}, {30, 72, 120, 87}, {0, 452, 359, 467}};
  for (auto &bd : bands) {
    ref_reset();
    ref_gradient(0, 0, 359, 479, wall.top_rgb, wall.bottom_rgb);
    ref_pic(i0, 30, 70);
    ref_pic(i1, 60, 76);
    const int y0 = bd.y0, rows = bd.y1 - bd.y0 + 1;
    band_begin(y0, rows, bd.x0, bd.x1);
    Ui2Cover c;
    ui2_cover_begin(c);
    ui2_cover_add_pic(c, i0, 30, 70);
    ui2_cover_add_pic(c, i1, 60, 76);
    ui2_wall_draw(wall, c);
    ui2_pic_draw(i0, 30, 70);
    ui2_pic_draw(i1, 60, 76);
    band_check("wallpaper + cover + pics", y0, rows, bd.x0, bd.x1);
  }
  // Stats: when cover full, skipped pixels > 0 and wallpaper written less than full span.
  Ui2Stats s0, s1;
  ui2_stats_reset();
  ui2_stats_get(&s0);
  band_begin(64, 16, 0, 359);
  Ui2Cover c;
  ui2_cover_begin(c);
  ui2_cover_add_pic(c, i0, 30, 66);
  ui2_cover_add_pic(c, i1, 60, 66);
  ui2_wall_draw(wall, c);
  ui2_stats_get(&s1);
  check(s1.px_skipped > 100, "cover skip not counted: %u", s1.px_skipped);
  check(s1.px_written < 16 * 360, "wallpaper wrote full band despite cover: %u", s1.px_written);

  // Overflow: many disjoint cover rects -> fall back to full wallpaper (still exact).
  ref_reset();
  ref_gradient(0, 0, 359, 479, wall.top_rgb, wall.bottom_rgb);
  band_begin(64, 16, 0, 359);
  Ui2Cover oc;
  ui2_cover_begin(oc);
  for (int x = 0; x < 20; x++) ui2_cover_add_rect(oc, x * 17, 64, x * 17 + 3, 79);
  check(oc.overflow == 1, "cover overflow flag not set");
  ui2_wall_draw(wall, oc);
  band_check("wallpaper overflow fallback", 64, 16, 0, 359);
}

static void test_art_adapter() {
  const Ui2Sprite *sprs[] = {&ui2_glass_music, &ui2_panel_glass, &ui2_shadow_panel, &ui2_wall};
  for (const Ui2Sprite *s : sprs) {
    uint32_t nr = 0, np = 0, na = 0;
    ui2_art_pic_sizes(*s, &nr, &np, &na);
    std::vector<uint32_t> row_off(s->h + 1);
    std::vector<Ui2Run> runs(nr + 1);
    std::vector<uint16_t> px(np + 1);
    std::vector<uint8_t> al(na + 1);
    Ui2Arena ar{};
    ar.row_off = row_off.data();
    ar.row_cap = (int)row_off.size();
    ar.runs = runs.data();
    ar.run_cap = (int)runs.size();
    ar.px = px.data();
    ar.px_cap = (int)px.size();
    ar.alpha = al.data();
    ar.a_cap = (int)al.size();
    Ui2Pic pic{};
    check(ui2_pic_from_art(*s, pic, ar), "ui2_pic_from_art(%dx%d)", s->w, s->h);
    if (ui2_pic_empty(pic)) continue;
    // Decode the generated spans independently into straight 565 + A8.
    const bool mono = (s->flags & UI2_SPRITE_MONO) != 0;
    std::vector<uint16_t> raw((size_t)s->w * s->h, 0);
    std::vector<uint8_t> rawa((size_t)s->w * s->h, 0);
    for (uint32_t i = 0; i < s->span_count; i++) {
      const Ui2Span &sp = ui2_art_spans[s->span_off + i];
      const uint8_t *d = ui2_art_data;
      for (int k = 0; k < sp.len; k++) {
        const size_t o = (size_t)sp.y * s->w + sp.x + k;
        uint16_t c = 0;
        uint8_t a = 255;
        switch (sp.kind) {
          case UI2_SPAN_OPAQUE_SOLID: c = mono ? 0 : (uint16_t)(sp.data & 0xFFFF); break;
          case UI2_SPAN_OPAQUE_RAW:
          case UI2_SPAN_OPAQUE_WORD: c = mono ? 0 : (uint16_t)(d[sp.data + 2 * k] | (d[sp.data + 2 * k + 1] << 8)); break;
          case UI2_SPAN_ALPHA_RAW:
            if (mono) { c = 0; a = d[sp.data + k]; }
            else {
              c = (uint16_t)(d[sp.data + 2 * k] | (d[sp.data + 2 * k + 1] << 8));
              a = d[sp.data + (((uint32_t)sp.len * 2 + 3) & ~3u) + k];
            }
            break;
          case UI2_SPAN_ALPHA_CONST:
            c = mono ? 0 : (uint16_t)(d[sp.data + 2 * k] | (d[sp.data + 2 * k + 1] << 8));
            a = sp.aux;
            break;
        }
        raw[o] = c;
        rawa[o] = a;
      }
    }
    // Decode our converted Ui2Pic runs back to 565 + A8 and compare every pixel.
    std::vector<uint16_t> got((size_t)s->w * s->h, 0);
    std::vector<uint8_t> gota((size_t)s->w * s->h, 0);
    for (int y = 0; y < pic.h; y++) {
      for (uint32_t ri = pic.row_off[y]; ri < pic.row_off[y + 1]; ri++) {
        const Ui2Run &ru = pic.runs[ri];
        for (int k = 0; k < ru.len; k++) {
          const size_t o = (size_t)y * pic.w + ru.x + k;
          if (o >= got.size()) continue;
          got[o] = pic.px[ru.px + k];
          gota[o] = ru.a == UI2_A_OPAQUE ? 255 : pic.alpha[ru.a + k];
        }
      }
    }
    int diff = 0;
    for (size_t i = 0; i < raw.size(); i++)
      if (raw[i] != got[i] || rawa[i] != gota[i]) diff++;
    check(diff == 0, "art adapter %dx%d: %d px differ from span decode", s->w, s->h, diff);
  }
}

// ---------------------------------------------------------------------------
// Frame-driver / demo tests
// ---------------------------------------------------------------------------
static uint64_t g_now_us = 1000000ull;
static int64_t cb_mono_us(void) { return (int64_t)g_now_us; }
static int64_t cb_realtime_sec(void) { return 1798761600LL + (int64_t)(g_now_us / 1000000ull); }
static int frame_once(void) {
  halo_input_set_now_us(g_now_us);
  int b = halo_hiby_frame_at((int64_t)g_now_us);
  g_now_us += HALO_HIBY_TICK_US;
  return b;
}
static void settle(int maxf = 200) {
  int clean = 0;
  for (int i = 0; i < maxf; i++) {
    int b = frame_once();
    if (b == 0) clean++; else clean = 0;
    if (clean >= 4 && i >= 4) break;
  }
}

static void test_demo(const char *out) {
  // Fixtures
  std::string fx = std::string(out) + "/fixtures";
  mkdir_p(fx.c_str());
  std::string p;
  p = fx + "/sys"; mkdir_p(p.c_str());
  p = fx + "/prefs"; mkdir_p(p.c_str());
  std::string bat = fx + "/sys/battery", usb = fx + "/sys/usb", bl = fx + "/sys/backlight",
              prefs = fx + "/prefs/halo.prefs";
  HibySystemPaths sp;
  memset(&sp, 0, sizeof sp);
  sp.battery_dir = bat.c_str();
  sp.usb_dir = usb.c_str();
  sp.backlight_path = bl.c_str();
  sp.prefs_path = prefs.c_str();
  halo_system_set_paths(&sp);
  halo_system_set_time_source(cb_mono_us, cb_realtime_sec);
  std::string miss = fx + "/missing";
  HaloDiagPaths dp;
  memset(&dp, 0, sizeof dp);
  std::string mb = miss + "/battery", mu = miss + "/usb", mm = miss + "/meminfo",
              ms = miss + "/stat", ml = miss + "/loadavg", mup = miss + "/uptime",
              mi = miss + "/input", mlp = miss + "/led_pattern", mld = miss + "/leds",
              mmo = miss + "/mounts", msd = miss + "/sd", msdb = miss + "/mmcblk0_size";
  dp.battery_dir = mb.c_str();
  dp.usb_dir = mu.c_str();
  dp.meminfo_path = mm.c_str();
  dp.stat_path = ms.c_str();
  dp.loadavg_path = ml.c_str();
  dp.uptime_path = mup.c_str();
  dp.input_dir = mi.c_str();
  dp.led_pattern_path = mlp.c_str();
  dp.leds_dir = mld.c_str();
  dp.mounts_path = mmo.c_str();
  dp.sd_mount_point = msd.c_str();
  dp.sd_block_path = msdb.c_str();
  halo_diag_set_paths(&dp);
  HaloDiagClock dc = {cb_mono_us, cb_realtime_sec};
  halo_diag_set_clock(&dc);
  halo_input_set_now_us(g_now_us);

  int rc = halo_hiby_setup_app();
  check(rc == 0, "halo_hiby_setup_app rc=%d", rc);
  if (rc) return;
  halo_system_set_idle(0, 0, 0, 40);
  halo_hiby_command("resume");

  check(halo_music_ui_test_state("ui2_demo") == 0, "test_state(ui2_demo) failed");
  check(halo_music_ui_test_ui2_demo_active() == 1, "ui2_demo not active");
  check(halo_music_ui_screen_current() == -1, "ui2_demo should not be in screen catalogue");
  // settle (demo itself is static at rest)
  settle(60);

  // Idle clean: one frame with no damage must not draw.
  uint32_t pxw = 0, pxs = 0, ro = 0, ra = 0, calls = 0;
  halo_music_ui_test_ui2_demo_stats_reset();
  int b = frame_once();
  halo_music_ui_test_ui2_demo_stats(&pxw, &pxs, &ro, &ra, &calls);
  check(b == 0 && pxw == 0, "ui2_demo idle not clean: bands=%d pxw=%u", b, pxw);

  // Capture rest PNG.
  {
    std::vector<uint16_t> fb(hiby_display_host_fb(), hiby_display_host_fb() + W * H);
    std::string fn = std::string(out) + "/ui2_demo_off_000.png";
    check(write_png_rgb565(fn.c_str(), fb.data(), W, H), "write %s", fn.c_str());
  }

  // Damage equals full redraw at offset 0.37 (mid slide).
  auto snap_fb = [&](std::vector<uint16_t> &v) {
    v.assign(hiby_display_host_fb(), hiby_display_host_fb() + W * H);
  };
  auto full_redraw_diff = [&](const char *label) {
    std::vector<uint16_t> a, b2;
    frame_once();
    snap_fb(a);
    halo_hiby_command("redraw");
    frame_once();
    snap_fb(b2);
    int diff = 0;
    for (int i = 0; i < W * H; i++) if (a[i] != b2[i]) diff++;
    check(diff == 0, "%s: incremental vs full redraw %d px differ", label, diff);
  };
  halo_music_ui_test_ui2_demo_set_offset(0.37f);
  full_redraw_diff("demo offset 0.37");

  // Full-screen redraw cost (damage_all, 12 icons: 6 visible at rest, wallpaper everywhere).
  halo_music_ui_test_ui2_demo_set_offset(0.0f);
  frame_once();
  settle(30);
  HaloHibyStats fh0, fh1;
  halo_hiby_get_stats(&fh0);
  halo_music_ui_test_ui2_demo_stats_reset();
  halo_hiby_command("redraw");
  frame_once();
  halo_hiby_get_stats(&fh1);
  {
    uint32_t fw = 0, fs = 0, fro = 0, fra = 0, fc = 0;
    halo_music_ui_test_ui2_demo_stats(&fw, &fs, &fro, &fra, &fc);
    printf("UI2_FULLREDRAW px_written=%u px_skipped=%u opaque_runs=%u alpha_runs=%u calls=%u "
           "band_pixels=%u spans=%u full_screen_px=%d\n",
           fw, fs, fro, fra, fc, fh1.pixels - fh0.pixels, fh1.spans - fh0.spans, W * H);
  }

  // Slide sweep: 12 steps of 1/12 page (~30 px/frame), metrics per frame + PNGs at rest/mid/end.
  struct Row { float off; int shift; uint32_t pxw, pxs, ro, ra, calls, bandpx, spans; };
  std::vector<Row> rows;
  for (int i = 0; i <= 12; i++) {
    const float off = (float)i / 12.0f;
    halo_music_ui_test_ui2_demo_set_offset(off);
    HaloHibyStats h0, h1;
    halo_hiby_get_stats(&h0);
    halo_music_ui_test_ui2_demo_stats_reset();
    int bands = frame_once();
    halo_music_ui_test_ui2_demo_stats(&pxw, &pxs, &ro, &ra, &calls);
    halo_hiby_get_stats(&h1);
    Row r{off, (int)lroundf(off * 360.0f), pxw, pxs, ro, ra, calls, h1.pixels - h0.pixels, h1.spans - h0.spans};
    rows.push_back(r);
    if (off == 0.0f || off == 0.25f || off == 0.50f || off == 1.0f) {
      std::vector<uint16_t> fb(hiby_display_host_fb(), hiby_display_host_fb() + W * H);
      char fn[512];
      snprintf(fn, sizeof fn, "%s/ui2_demo_off_%03d.png", out, (int)lroundf(off * 1000.0f));
      check(write_png_rgb565(fn, fb.data(), W, H), "write %s", fn);
      (void)bands;
    }
  }
  uint32_t max_pxw = 0, max_pxs = 0, max_band = 0;
  double sum_pxw = 0, sum_band = 0;
  for (auto &r : rows) {
    printf("UI2_SLIDE off=%.2f shift=%d px_written=%u px_skipped=%u opaque_runs=%u alpha_runs=%u calls=%u "
           "band_pixels=%u spans=%u\n",
           r.off, r.shift, r.pxw, r.pxs, r.ro, r.ra, r.calls, r.bandpx, r.spans);
    if (r.pxw > max_pxw) max_pxw = r.pxw;
    if (r.pxs > max_pxs) max_pxs = r.pxs;
    if (r.bandpx > max_band) max_band = r.bandpx;
    sum_pxw += r.pxw;
    sum_band += r.bandpx;
  }
  printf("UI2_SUMMARY frames=%zu max_px_written=%u avg_px_written=%.1f max_px_skipped=%u max_band_pixels=%u "
         "avg_band_pixels=%.1f full_screen_px=%d\n",
         rows.size(), max_pxw, sum_pxw / rows.size(), max_pxs, max_band, sum_band / rows.size(), W * H);

  // Slide exact redraw check at another mid position and after moving back.
  halo_music_ui_test_ui2_demo_set_offset(0.62f);
  full_redraw_diff("demo offset 0.62");
  halo_music_ui_test_ui2_demo_set_offset(0.0f);
  full_redraw_diff("demo offset 0.0");

  // Demo touch drag still moves the pager (horizontal finger).
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(1, 300, 240, g_now_us);
  frame_once();
  for (int i = 1; i <= 6; i++) {
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(1, 300 - i * 35, 240, g_now_us);
    frame_once();
  }
  float off_drag = halo_music_ui_test_ui2_demo_offset();
  check(off_drag > 0.1f, "demo finger drag did not move pager: off=%.3f", off_drag);
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(0, 90, 240, g_now_us);
  frame_once();
  frame_once();
  settle(120);

  // Round-7 hosttest regression: re-grab mid-settle must not jump 50 px.
  // UI-owned pager (demo_pager_update) freezes on press, re-anchors at the drag
  // start, and resumes on tap release like the main home pager.
  auto inject = [&](int down, int x, int y) {
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(down, x, y, g_now_us);
  };
  auto swipe_to_settle = [&]() {
    inject(1, 300, 240);
    frame_once();
    for (int i = 1; i <= 8; i++) {
      inject(1, 300 - i * 25, 240);
      frame_once();
    }
    inject(0, 100, 240);
    frame_once();  // frozen-down sample
    frame_once();  // released: p.page=1, spring starts
  };
  check(halo_music_ui_test_state("ui2_demo") == 0, "re-enter ui2_demo (regrab)");
  settle(30);
  swipe_to_settle();
  frame_once();  // mid-settle, moving toward page 1
  const float off_mid = halo_music_ui_test_ui2_demo_offset();
  check(off_mid > 0.02f && off_mid < 0.999f, "regrab setup not mid-settle: off=%.3f", off_mid);
  inject(1, 250, 240);
  frame_once();
  const float off_frozen = halo_music_ui_test_ui2_demo_offset();
  check(fabsf(off_frozen - off_mid) < 0.002f, "touch-down mid-settle jumped: %.3f -> %.3f", off_mid,
        off_frozen);
  inject(1, 250, 240);
  frame_once();
  check(fabsf(halo_music_ui_test_ui2_demo_offset() - off_frozen) < 0.0005f,
        "frozen pager moved during touch slop");
  inject(1, 210, 240);  // drag starts (>10 px)
  frame_once();
  const float off_d0 = halo_music_ui_test_ui2_demo_offset();
  check(fabsf(off_d0 - off_frozen) * 360.0f <= 2.0f, "drag-start jumped %.1f px (off %.3f -> %.3f)",
        fabsf(off_d0 - off_frozen) * 360.0f, off_frozen, off_d0);
  inject(1, 170, 240);  // 40 px further left follows the finger 1:1
  frame_once();
  const float off_d1 = halo_music_ui_test_ui2_demo_offset();
  check(fabsf((off_d1 - off_d0) - 40.0f / 360.0f) * 360.0f <= 2.0f,
        "regrab drag follow err %.2f px", fabsf((off_d1 - off_d0) - 40.0f / 360.0f) * 360.0f);
  inject(0, 170, 240);
  frame_once();
  frame_once();
  settle(120);

  // Grab mid-settle and lift without a drag: resumes to page without a jump.
  check(halo_music_ui_test_state("ui2_demo") == 0, "re-enter ui2_demo (freeze/resume)");
  settle(30);
  swipe_to_settle();
  frame_once();
  const float off_mid2 = halo_music_ui_test_ui2_demo_offset();
  check(off_mid2 > 0.02f && off_mid2 < 0.999f, "resume setup not mid-settle: off=%.3f", off_mid2);
  inject(1, 250, 240);
  frame_once();
  const float off_f2 = halo_music_ui_test_ui2_demo_offset();
  check(fabsf(off_f2 - off_mid2) < 0.002f, "freeze tap jumped: %.3f -> %.3f", off_mid2, off_f2);
  inject(0, 250, 240);
  float prev = off_f2, max_step = 0.0f;
  for (int i = 0; i < 8; i++) {
    frame_once();
    const float cur = halo_music_ui_test_ui2_demo_offset();
    const float step = fabsf(cur - prev) * 360.0f;
    if (step > max_step) max_step = step;
    prev = cur;
  }
  check(max_step <= 40.0f, "resume after tap jumped %.1f px in one frame (off %.3f)", max_step, off_f2);
  settle(120);
  check(fabsf(halo_music_ui_test_ui2_demo_offset() - 1.0f) < 0.002f,
        "resume after tap did not reach page 1: off=%.3f", halo_music_ui_test_ui2_demo_offset());

  // Leaving demo restores normal UI (home renders, screen_current back to 0).
  check(halo_music_ui_test_state("home") == 0, "test_state(home) after demo failed");
  check(halo_music_ui_test_ui2_demo_active() == 0, "ui2_demo still active after home");
  check(halo_music_ui_screen_current() == 0, "home screen_current != 0");
  settle(30);
  {
    std::vector<uint16_t> fb(hiby_display_host_fb(), hiby_display_host_fb() + W * H);
    std::string fn = std::string(out) + "/ui2_after_home.png";
    check(write_png_rgb565(fn.c_str(), fb.data(), W, H), "write %s", fn.c_str());
  }
  // Normal UI still works after demo: navigate to Now Playing and back.
  check(halo_music_ui_test_state("now_playing_paused") == 0, "test_state(now_playing_paused) failed");
  settle(30);
  check(halo_music_ui_screen_current() == 17, "now_playing screen_current=%d", halo_music_ui_screen_current());
}

int main(int argc, char **argv) {
  const char *out = argc > 1 ? argv[1] : "ui2-draw-test-out";
  mkdir_p(out);

  // Helper tests in a direct band context.
  test_fill();
  {
    Ui2Pic p = make_pic(13, 7, 1, false);
    test_pic(p);
    test_text();
    Ui2Pic face = make_pic(24, 24, 2, false);
    Ui2Pic sh = make_pic(28, 28, 3, true);
    test_nine_panel(face, sh);
    test_gradient();
    Ui2Pic i0 = make_pic(22, 22, 4, true);
    Ui2Pic i1 = make_pic(18, 18, 5, true);
    test_wall_cover(i0, i1);
  }
  test_art_adapter();
  test_demo(out);

  printf("ui2_draw_test: checks=%d fails=%d\n", g_checks, g_fails);
  return g_fails ? 1 : 0;
}
