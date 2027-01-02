// ui2_soft.cpp — shared blurred cover field (UI3-SPEC 2.2, 9 item 13).
//
// Algorithm: sample the full square cover (240 or 312 px) into a 45 x 60 grid
// mapped to the 360 x 480 screen frame, separable blur (same 13-tap kernel as
// before), grey/mix with ^1.45 curve, then scale so the 92nd percentile of the
// brightest channel is at most 0.26. Nothing here is called from draw.
#include "ui2_soft.h"

#include "halo_ui_data.h"

#include <math.h>
#include <string.h>

namespace {

const int kLowW = UI2_SOFT_W;
const int kLowH = UI2_SOFT_H;

uint8_t g_field[kLowW * kLowH * 3];
uint8_t g_tmp[kLowW * kLowH * 3];
uint32_t g_art = 0;
bool g_valid = false;
uint32_t g_req_art = 0;
uint32_t g_fail_art = 0;
uint8_t g_pow_lut[256];
bool g_pow_lut_ready = false;

inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void ensure_pow_lut() {
  if (g_pow_lut_ready) return;
  for (int i = 0; i < 256; i++) {
    const float v = (float)i / 255.0f;
    g_pow_lut[i] = (uint8_t)iclamp((int)lroundf(powf(v, 1.45f) * 255.0f), 0, 255);
  }
  g_pow_lut_ready = true;
}

inline int curve_byte(float v) {
  v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
  return g_pow_lut[iclamp((int)lroundf(v * 255.0f), 0, 255)];
}

}  // namespace

bool ui2_soft_build(uint32_t art, const uint16_t *cover, int px) {
  if (!cover || px <= 0) return false;
  static const int off[4] = {1, 3, 5, 7};
  // Full square cover mapped to the 360 x 480 screen grid, 4 x 4 samples per
  // 8 px cell (no crop and no mirroring: the cover itself is the whole source).
  for (int ly = 0; ly < kLowH; ly++) {
    for (int lx = 0; lx < kLowW; lx++) {
      int sr = 0, sg = 0, sb = 0;
      for (int oy = 0; oy < 4; oy++) {
        int sy = ((ly * 8 + off[oy]) * px) / 480;
        if (sy >= px) sy = px - 1;
        for (int ox = 0; ox < 4; ox++) {
          int sx = ((lx * 8 + off[ox]) * px) / 360;
          if (sx >= px) sx = px - 1;
          const uint16_t c = cover[sy * px + sx];
          const int r5 = (c >> 11) & 31, g6 = (c >> 5) & 63, b5 = c & 31;
          sr += (r5 << 3) | (r5 >> 2);
          sg += (g6 << 2) | (g6 >> 4);
          sb += (b5 << 3) | (b5 >> 2);
        }
      }
      uint8_t *p = g_field + (ly * kLowW + lx) * 3;
      p[0] = (uint8_t)((sr + 8) / 16);
      p[1] = (uint8_t)((sg + 8) / 16);
      p[2] = (uint8_t)((sb + 8) / 16);
    }
  }
  static const int kw[13] = {5, 25, 90, 242, 494, 756, 872, 756, 494, 242, 90, 25, 5};
  for (int ly = 0; ly < kLowH; ly++) {
    for (int lx = 0; lx < kLowW; lx++) {
      int ar = 0, ag = 0, ab = 0;
      for (int k = -6; k <= 6; k++) {
        const int xx = iclamp(lx + k, 0, kLowW - 1);
        const uint8_t *s = g_field + (ly * kLowW + xx) * 3;
        const int w = kw[k + 6];
        ar += (int)s[0] * w;
        ag += (int)s[1] * w;
        ab += (int)s[2] * w;
      }
      uint8_t *d = g_tmp + (ly * kLowW + lx) * 3;
      d[0] = (uint8_t)((ar + 2048) >> 12);
      d[1] = (uint8_t)((ag + 2048) >> 12);
      d[2] = (uint8_t)((ab + 2048) >> 12);
    }
  }
  for (int ly = 0; ly < kLowH; ly++) {
    for (int lx = 0; lx < kLowW; lx++) {
      int ar = 0, ag = 0, ab = 0;
      for (int k = -6; k <= 6; k++) {
        const int yy = iclamp(ly + k, 0, kLowH - 1);
        const uint8_t *s = g_tmp + (yy * kLowW + lx) * 3;
        const int w = kw[k + 6];
        ar += (int)s[0] * w;
        ag += (int)s[1] * w;
        ab += (int)s[2] * w;
      }
      uint8_t *d = g_field + (ly * kLowW + lx) * 3;
      d[0] = (uint8_t)((ar + 2048) >> 12);
      d[1] = (uint8_t)((ag + 2048) >> 12);
      d[2] = (uint8_t)((ab + 2048) >> 12);
    }
  }
  ensure_pow_lut();
  int hist[256];
  memset(hist, 0, sizeof(hist));
  const int n = kLowW * kLowH;
  for (int i = 0; i < n; i++) {
    const float r = (float)g_field[i * 3] / 255.0f;
    const float g = (float)g_field[i * 3 + 1] / 255.0f;
    const float b = (float)g_field[i * 3 + 2] / 255.0f;
    const float grey = (r + g + b) * (1.0f / 3.0f);
    const int rb = curve_byte(grey + (r - grey) * 1.1f);
    const int gb = curve_byte(grey + (g - grey) * 1.1f);
    const int bb = curve_byte(grey + (b - grey) * 1.1f);
    g_tmp[i * 3] = (uint8_t)rb;
    g_tmp[i * 3 + 1] = (uint8_t)gb;
    g_tmp[i * 3 + 2] = (uint8_t)bb;
    int mx = rb > gb ? rb : gb;
    if (bb > mx) mx = bb;
    hist[mx]++;
  }
  const int rank = (int)(0.92f * (float)(n - 1));
  int cum = 0, pv = 0;
  for (int v = 0; v < 256; v++) {
    cum += hist[v];
    if (cum > rank) {
      pv = v;
      break;
    }
  }
  const float p92 = (float)pv / 255.0f;
  const float scale = 0.26f / fmaxf(0.26f, p92 * 0.74f);
  for (int i = 0; i < n * 3; i++) {
    int v = (int)lroundf((float)g_tmp[i] * scale);
    g_field[i] = (uint8_t)iclamp(v, 0, 255);
  }
  g_art = art;
  g_valid = true;
  g_req_art = art;
  if (g_fail_art == art) g_fail_art = 0;
  return true;
}

const uint8_t *ui2_soft_field(uint32_t art) {
  if (!art) return nullptr;
  if (g_valid && g_art == art) return g_field;
  if (g_fail_art == art) return nullptr;
  if (g_req_art != art) {
    // New art: remember it, then try once. While the provider reports a load
    // in flight, return nullptr without calling hui_art again (never per frame).
    g_req_art = art;
    if (hui_art_pending(art, 240)) return nullptr;
    const uint16_t *src = hui_art(art, 240);
    if (src) {
      ui2_soft_build(art, src, 240);
      return g_field;
    }
    if (!hui_art_pending(art, 240)) g_fail_art = art;
    return nullptr;
  }
  // Same art already requested: once the pending load clears (HUI_EV_ART),
  // fetch the ready pixels once and build.
  if (hui_art_pending(art, 240)) return nullptr;
  const uint16_t *src = hui_art(art, 240);
  if (src) {
    ui2_soft_build(art, src, 240);
    return g_field;
  }
  g_fail_art = art;
  return nullptr;
}

uint32_t ui2_soft_art(void) { return g_valid ? g_art : 0; }

void ui2_soft_clear(void) {
  g_valid = false;
  g_art = 0;
  g_req_art = 0;
  g_fail_art = 0;
}

const uint8_t *ui2_soft_current_field(void) { return g_valid ? g_field : nullptr; }

void ui2_soft_row(const uint8_t *field, int screen_y, int *r, int *g, int *b) {
  if (!r || !g || !b) return;
  if (!field) {
    for (int x = 0; x < 360; x++) r[x] = g[x] = b[x] = 0;
    return;
  }
  const int fy = 32 * screen_y - 112;
  int y0, y1, wy;
  if (fy <= 0) {
    y0 = y1 = 0;
    wy = 0;
  } else {
    y0 = fy >> 8;
    if (y0 >= kLowH - 1) {
      y0 = y1 = kLowH - 1;
      wy = 0;
    } else {
      y1 = y0 + 1;
      wy = fy & 255;
    }
  }
  int tr[kLowW], tg[kLowW], tb[kLowW];
  const uint8_t *p0 = field + y0 * kLowW * 3;
  const uint8_t *p1 = field + y1 * kLowW * 3;
  for (int lx = 0; lx < kLowW; lx++) {
    const int r0 = p0[lx * 3], g0 = p0[lx * 3 + 1], b0 = p0[lx * 3 + 2];
    const int r1 = p1[lx * 3], g1 = p1[lx * 3 + 1], b1 = p1[lx * 3 + 2];
    tr[lx] = r0 + (((r1 - r0) * wy + 128) >> 8);
    tg[lx] = g0 + (((g1 - g0) * wy + 128) >> 8);
    tb[lx] = b0 + (((b1 - b0) * wy + 128) >> 8);
  }
  for (int x = 0; x < 360; x++) {
    const int fx = 32 * x - 112;
    int x0, x1, wx;
    if (fx <= 0) {
      x0 = x1 = 0;
      wx = 0;
    } else {
      x0 = fx >> 8;
      if (x0 >= kLowW - 1) {
        x0 = x1 = kLowW - 1;
        wx = 0;
      } else {
        x1 = x0 + 1;
        wx = fx & 255;
      }
    }
    const int r0 = tr[x0], g0 = tg[x0], b0 = tb[x0];
    r[x] = r0 + (((tr[x1] - r0) * wx + 128) >> 8);
    g[x] = g0 + (((tg[x1] - g0) * wx + 128) >> 8);
    b[x] = b0 + (((tb[x1] - b0) * wx + 128) >> 8);
  }
}
