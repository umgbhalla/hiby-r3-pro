// ui2_demo.cpp — hidden depth demo screen: 2 pages x 6 generated glass icons over a
// fixed dithered gradient wallpaper, sliding whole-pixel with Halo pager physics.
// Test-only (claude #663 item 5). See ui2_demo.h / ui2_draw.h.
#include "ui2_demo.h"

#include <Halo.h>
#include "ui2_fonts.h"
#include "ui2_draw.h"

#include <math.h>
#include <string.h>

namespace {

const int ICON = 96;
const int ICON_N = 12;
const int MAX_ROWS = ICON_N * (ICON + 1);
const int MAX_RUNS = ICON_N * ICON * 8;
const int MAX_PX = ICON_N * ICON * ICON;

uint32_t g_row_off[MAX_ROWS];
Ui2Run g_runs[MAX_RUNS];
uint16_t g_px[MAX_PX];
uint8_t g_alpha[MAX_PX];
uint16_t g_scratch_px[ICON * ICON];
uint8_t g_scratch_a[ICON * ICON];
uint8_t g_glyph[ICON * ICON];
Ui2Pic g_icons[ICON_N];
bool g_built = false;

// Grid (same columns as the existing home screen): 2 x 3 icons per page.
const int kColX[2] = {98, 262};
const int kRowY[3] = {120, 244, 368};
const int kLabelDY = 52;
const int kDotsY = 462;

const uint32_t kBase[ICON_N] = {
    0xE8870A, 0x2F7DF6, 0xE5484D, 0x8B5CF6, 0x2BA8D9, 0x4C6FD6,
    0x6B7280, 0x14A39A, 0xD9A514, 0x0E9AD0, 0xD93B6B, 0x6BA83A,
};
const char *const kLabels[ICON_N] = {
    "Music", "Videos", "Fitness", "Podcasts", "Photos", "Radio",
    "Settings", "Clock", "Notes", "Weather", "Favourites", "Folder",
};

// ---------------------------------------------------------------------------
// Original procedural glyphs (white shapes; no external art)
// ---------------------------------------------------------------------------
inline bool in_circle(float x, float y, float cx, float cy, float r) {
  const float dx = x - cx, dy = y - cy;
  return dx * dx + dy * dy <= r * r;
}
inline bool in_tri(float x, float y, float ax, float ay, float bx, float by, float cx, float cy) {
  const float d1 = (x - bx) * (ay - by) - (ax - bx) * (y - by);
  const float d2 = (x - cx) * (by - cy) - (bx - cx) * (y - cy);
  const float d3 = (x - ax) * (cy - ay) - (cx - ax) * (y - ay);
  const bool neg = d1 < 0 || d2 < 0 || d3 < 0;
  const bool pos = d1 > 0 || d2 > 0 || d3 > 0;
  return !(neg && pos);
}
inline bool in_rrect(float x, float y, float x0, float y0, float x1, float y1, float r) {
  if (x < x0 || x > x1 || y < y0 || y > y1) return false;
  if (x >= x0 + r && x <= x1 - r) return true;
  if (y >= y0 + r && y <= y1 - r) return true;
  const float cx = x < x0 + r ? x0 + r : (x > x1 - r ? x1 - r : x);
  const float cy = y < y0 + r ? y0 + r : (y > y1 - r ? y1 - r : y);
  const float dx = x - cx, dy = y - cy;
  return dx * dx + dy * dy <= r * r;
}
inline bool in_ring(float x, float y, float cx, float cy, float r, float hw) {
  const float dx = x - cx, dy = y - cy;
  const float d2 = dx * dx + dy * dy;
  return d2 >= (r - hw) * (r - hw) && d2 <= (r + hw) * (r + hw);
}
inline bool in_seg(float x, float y, float ax, float ay, float bx, float by, float hw) {
  const float vx = bx - ax, vy = by - ay;
  const float len2 = vx * vx + vy * vy;
  float t = len2 > 0 ? ((x - ax) * vx + (y - ay) * vy) / len2 : 0;
  if (t < 0) t = 0;
  if (t > 1) t = 1;
  const float dx = x - (ax + vx * t), dy = y - (ay + vy * t);
  return dx * dx + dy * dy <= hw * hw;
}

bool glyph_at(int id, float x, float y) {
  switch (id) {
    case 1:  // music note
      return in_circle(x, y, -6, 16, 10) || in_rrect(x, y, -1, -22, 5, 16, 1.5f) ||
             in_tri(x, y, 4, -22, 19, -14, 4, -7);
    case 2:  // play triangle
      return in_tri(x, y, -13, -20, 19, 0, -13, 20);
    case 3:  // heart
      return in_circle(x, y, -8, -5, 11) || in_circle(x, y, 8, -5, 11) ||
             in_tri(x, y, -18, 1, 18, 1, 0, 22);
    case 4: {  // podcast waves
      if (in_circle(x, y, 0, 11, 5.5f)) return true;
      const float dy = y - 11;
      if (dy > 2.5f) return false;
      float r2 = x * x + dy * dy;
      for (int k = 0; k < 3; k++) {
        const float rr = 13 + k * 8, hw = 2.5f;
        if (r2 >= (rr - hw) * (rr - hw) && r2 <= (rr + hw) * (rr + hw)) return true;
      }
      return false;
    }
    case 5:  // photo: frame + mountains + sun
      if (in_rrect(x, y, -20, -16, 20, 16, 3) && !in_rrect(x, y, -16, -12, 16, 12, 1.5f)) return true;
      return in_tri(x, y, -16, 12.5f, -3, -7, 11, 12.5f) || in_tri(x, y, 2, 12.5f, 11, 3.5f, 20, 12.5f) ||
             in_circle(x, y, -10, -7, 4);
    case 6:  // radio: rounded body outline, speaker, dial, antenna
      if (in_seg(x, y, 9, -5, 17, -20, 2.2f)) return true;
      if (in_rrect(x, y, -20, -5, 20, 17, 4) && !in_rrect(x, y, -15.5f, -0.5f, 15.5f, 12.5f, 2.5f))
        return true;
      if (in_circle(x, y, -8, 6, 5.5f)) return true;
      return in_circle(x, y, 8, 6, 3.2f);
    case 7: {  // gear
      const float r = sqrtf(x * x + y * y);
      if (r < 5.0f || r > 21.0f) return false;
      if (r <= 16.0f) return true;
      return cosf(8.0f * atan2f(y, x)) > 0.15f;
    }
    case 8:  // clock
      return in_ring(x, y, 0, 0, 16.5f, 2.0f) || (fabsf(x) <= 1.8f && y >= -12 && y <= 1.5f) ||
             (fabsf(y) <= 1.8f && x >= 0 && x <= 10) || in_circle(x, y, 0, 0, 2.8f);
    case 9:  // notes: three bars
      return in_rrect(x, y, -18, -15.5f, 18, -8.5f, 3.5f) || in_rrect(x, y, -18, -3.5f, 18, 3.5f, 3.5f) ||
             in_rrect(x, y, -18, 8.5f, 18, 15.5f, 3.5f);
    case 10: {  // sun
      if (in_circle(x, y, 0, 0, 10)) return true;
      const float r = sqrtf(x * x + y * y);
      if (r < 14.0f || r > 21.0f) return false;
      return cosf(8.0f * atan2f(y, x)) > 0.6f;
    }
    case 11: {  // star
      const float r = sqrtf(x * x + y * y);
      const float theta = atan2f(x, -y);
      float c = cosf(5.0f * theta);
      if (c < 0) c = 0;
      return r <= 9.0f + 10.0f * c;
    }
    case 12:  // folder
      return in_rrect(x, y, -20, -18, -2, -11, 2.5f) || in_rrect(x, y, -20, -13, 20, 18, 4);
    default:
      return false;
  }
}

float glyph_cov(int id, float x, float y) {
  const float s = 1.0f / 1.15f;  // shape scale
  int hit = 0;
  for (int sy = 0; sy < 3; sy++)
    for (int sx = 0; sx < 3; sx++) {
      const float ox = (sx + 0.5f) / 3.0f - 0.5f;
      const float oy = (sy + 0.5f) / 3.0f - 0.5f;
      if (glyph_at(id, (x + ox) * s, (y + oy) * s)) hit++;
    }
  return hit / 9.0f;
}

inline float clampf256(float v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
inline uint16_t to565(float r, float g, float b) {
  const int ri = (int)(clampf256(r) * 31.0f / 255.0f + 0.5f);
  const int gi = (int)(clampf256(g) * 63.0f / 255.0f + 0.5f);
  const int bi = (int)(clampf256(b) * 31.0f / 255.0f + 0.5f);
  return (uint16_t)((ri << 11) | (gi << 5) | bi);
}

// Generate one 96x96 glass icon into g_scratch_px / g_scratch_a (premade pixels).
void render_icon(int idx) {
  const uint32_t base = kBase[idx];
  const float br = (base >> 16) & 255, bg = (base >> 8) & 255, bb = base & 255;
  const float cx = 48.0f, cy = 48.0f, R = 42.0f;
  const int gid = idx + 1;
  for (int y = 0; y < ICON; y++)
    for (int x = 0; x < ICON; x++) {
      const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      g_glyph[y * ICON + x] = (uint8_t)(glyph_cov(gid, dx, dy) * 255.0f + 0.5f);
    }
  for (int y = 0; y < ICON; y++) {
    for (int x = 0; x < ICON; x++) {
      const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      const float d = sqrtf(dx * dx + dy * dy);
      const float cov = d <= R - 0.5f ? 1.0f : (d >= R + 0.5f ? 0.0f : (R - d + 0.5f));
      // Premade soft shadow: same disc shifted down 3 px, 4 px falloff, max 32% black.
      const float ds = sqrtf(dx * dx + (dy - 3.0f) * (dy - 3.0f));
      float sh = (R + 2.0f - ds) / 4.0f;
      sh = sh < 0 ? 0 : sh > 1 ? 1 : sh;
      sh *= 0.32f;
      float A = 0;
      float fr = 0, fg = 0, fb = 0;
      if (cov > 0) {
        // Vertical glass body gradient + edge rim + bottom glow + top specular highlight.
        const float t = (dy + R) / (2.0f * R);
        const float shade = 1.10f - 0.40f * t;
        float r = br * shade, g = bg * shade, b = bb * shade;
        const float rim = (d - (R - 2.0f)) / 2.0f;
        if (rim > 0) {
          const float k = 1.0f - 0.25f * (rim > 1 ? 1.0f : rim);
          r *= k, g *= k, b *= k;
        }
        const float bot = (dy > 0 ? dy / R : 0) * ((d - (R - 8.0f)) / 8.0f);
        if (bot > 0) {
          const float k = 0.10f * (bot > 1 ? 1.0f : bot);
          r += (255 - r) * k, g += (255 - g) * k, b += (255 - b) * k;
        }
        const float ex = dx / (0.60f * R), ey = (dy + 0.46f * R) / (0.25f * R);
        const float e2 = ex * ex + ey * ey;
        if (e2 < 1) {
          float hs = 1 - e2;
          hs = hs * hs * (3 - 2 * hs);
          const float k = 0.48f * hs;
          r += (255 - r) * k, g += (255 - g) * k, b += (255 - b) * k;
        }
        // Glyph drop shadow (down 1 px) then white glyph.
        float gs = 0, gc = 0;
        if (y > 0) gs = g_glyph[(y - 1) * ICON + x] / 255.0f;
        gs *= 0.18f;
        r *= 1 - gs, g *= 1 - gs, b *= 1 - gs;
        gc = g_glyph[y * ICON + x] / 255.0f;
        if (gc > 0) {
          const float k = gc * 0.96f;
          r += (255 - r) * k, g += (255 - g) * k, b += (255 - b) * k;
        }
        const float sh2 = sh * (1 - cov);
        A = cov + sh2;
        const float inv = A > 0 ? 1.0f / A : 0.0f;
        fr = r * cov * inv, fg = g * cov * inv, fb = b * cov * inv;
      } else {
        A = sh;
        fr = fg = fb = 0;
      }
      uint8_t a8 = 0;
      uint16_t c565 = 0;
      if (A > 0) {
        int ai = (int)(A * 255.0f + 0.5f);
        if (ai < 0) ai = 0;
        if (ai > 255) ai = 255;
        a8 = (uint8_t)ai;
        c565 = to565(fr, fg, fb);
      }
      g_scratch_px[y * ICON + x] = c565;
      g_scratch_a[y * ICON + x] = a8;
    }
  }
}

void build_icons() {
  if (g_built) return;
  Ui2Arena ar{};
  ar.row_off = g_row_off;
  ar.row_cap = MAX_ROWS;
  ar.runs = g_runs;
  ar.run_cap = MAX_RUNS;
  ar.px = g_px;
  ar.px_cap = MAX_PX;
  ar.alpha = g_alpha;
  ar.a_cap = MAX_PX;
  for (int i = 0; i < ICON_N; i++) {
    render_icon(i);
    ui2_pic_build(g_icons[i], ICON, ICON, g_scratch_px, g_scratch_a, ar);
  }
  g_built = true;
}

// ---------------------------------------------------------------------------
// Demo state
// ---------------------------------------------------------------------------
struct DemoState {
  bool active;
  HaloPager pager;
  int shift;        // last whole-pixel page shift: lroundf(off * 360)
  float last_off;   // last off used for dot damage
  int pressed;      // -1 or icon 0..11 under a finger
  // UI-owned pager motion (same freeze-on-press / continuous re-grab as the main
  // home pager, halo_music_ui.cpp home_pager_update): grabbing mid-settle must not
  // jump back to the integer page.
  float pager_grab_off = 0.0f;
  float pager_grab_x = 0.0f;
  bool pager_regrab = false;
  bool pager_frozen = false;
};
DemoState g;

const HaloSpringK &demo_pager_spring_k() {
  static HaloSpringK k;
  static bool ready = false;
  if (!ready) {
    k = halo_spring(0.1405f, 1.0f);  // HALO_M3_PAGER, same as home pager
    ready = true;
  }
  return k;
}

void demo_pager_update(float dt) {
  HaloPager &p = g.pager;
  HaloFinger &f = halo_finger;
  if (f.pressed && !p.drag) {
    // Touch interrupts motion at once: freeze a settling page at its current offset
    // during touch slop, and remember it was a re-grab so drag start stays continuous.
    const bool settling = fabsf(p.off.x - (float)p.page) > 0.0001f ||
                          fabsf(p.off.target - (float)p.page) > 0.0001f || fabsf(p.off.v) > 0.0001f;
    g.pager_regrab = settling;
    if (settling) {
      p.off.target = p.off.x;
      p.off.v = 0.0f;
      g.pager_frozen = true;
    }
  }
  if (f.down && f.dragging && f.horiz && f.edge != HALO_EDGE_TOP && f.edge != HALO_EDGE_BOTTOM &&
      halo_finger_claim(&p)) {
    if (!p.drag) {
      p.drag = true;
      g.pager_frozen = false;
      const bool settling = fabsf(p.off.x - (float)p.page) > 0.0001f ||
                            fabsf(p.off.target - (float)p.page) > 0.0001f || fabsf(p.off.v) > 0.0001f;
      g.pager_grab_off = p.off.x;
      g.pager_grab_x = (settling || g.pager_regrab) ? f.x : f.x0;
    }
    float o = g.pager_grab_off - (f.x - g.pager_grab_x) / (float)HALO_W;
    if (o < 0.0f) o = -0.25f * (1.0f - 1.0f / (1.0f - o * 2.0f));
    if (o > (float)(p.count - 1))
      o = (float)(p.count - 1) +
          0.25f * (1.0f - 1.0f / (1.0f + (o - (float)(p.count - 1)) * 2.0f));
    p.off.x = o;
    p.off.target = o;
    p.off.v = -f.vx / (float)HALO_W;
  } else if (p.drag) {
    p.drag = false;
    g.pager_frozen = false;
    const float moved = p.off.x - (float)p.page;
    const float v = p.off.v;
    int to = p.page;
    if (v > 0.6f || (moved > 0.33f && v > -0.6f)) to++;
    else if (v < -0.6f || (moved < -0.33f && v < 0.6f)) to--;
    halo_pager_go(p, to);
  } else if (g.pager_frozen && !f.down) {
    // Touched a settling page and lifted without a drag: resume to the page target.
    p.off.target = (float)p.page;
    p.off.v = 0.0f;
    g.pager_frozen = false;
  }
  if (!p.drag) halo_spring_run(p.off, demo_pager_spring_k(), dt);
}

void damage_icon(int idx, int shift) {
  if (idx < 0 || idx >= ICON_N) return;
  const int page = idx / 6, i = idx % 6;
  const int ix = kColX[i & 1] - ICON / 2 + page * 360 - shift;
  const int iy = kRowY[i >> 1] - ICON / 2;
  halo_damage(ix, iy, ix + ICON - 1, iy + ICON - 1);
}

void damage_items(int shift) {
  for (int page = 0; page < 2; page++) {
    for (int i = 0; i < 6; i++) {
      const int idx = page * 6 + i;
      const int ix = kColX[i & 1] - ICON / 2 + page * 360 - shift;
      const int iy = kRowY[i >> 1] - ICON / 2;
      if (ix + ICON - 1 >= 0 && ix < HALO_W) halo_damage(ix, iy, ix + ICON - 1, iy + ICON - 1);
      const int lx = kColX[i & 1] + page * 360 - shift;
      const int ly = kRowY[i >> 1] + kLabelDY;
      const HaloFont *lf = ui2_font("reg16");
      const int lw = lf ? halo_text_width(*lf, kLabels[idx], 0) : 0;
      if (lx + lw / 2 + 2 >= 0 && lx - lw / 2 - 2 < HALO_W)
        halo_damage(lx - lw / 2 - 2, ly - 1, lx + lw / 2 + 2, ly + 24);
    }
  }
}

}  // namespace

void ui2_demo_enter(void) {
  build_icons();
  memset(&g.pager, 0, sizeof g.pager);
  halo_pager_begin(g.pager, 2);
  g.pager.drag = false;
  g.pager.page = 0;
  halo_spring_set(g.pager.off, 0.0f);
  g.shift = 0;
  g.last_off = 0.0f;
  g.pressed = -1;
  g.pager_grab_off = 0.0f;
  g.pager_grab_x = 0.0f;
  g.pager_regrab = false;
  g.pager_frozen = false;
  g.active = true;
  halo_damage_all();
}

void ui2_demo_reset(void) { g.active = false; }
bool ui2_demo_active(void) { return g.active; }

void ui2_demo_tick(float dt) {
  if (!g.active) return;
  demo_pager_update(dt);
  if (g.pager.off.x != g.last_off) {
    halo_damage(164, 452, 196, 472);
    g.last_off = g.pager.off.x;
  }
  const int ns = (int)lroundf(g.pager.off.x * 360.0f);
  if (ns != g.shift) {
    damage_items(g.shift);
    g.shift = ns;
    damage_items(g.shift);
  }
  int np = -1;
  if (halo_finger.down && !halo_finger.dragging) {
    for (int page = 0; page < 2 && np < 0; page++)
      for (int i = 0; i < 6 && np < 0; i++) {
        const int ix = kColX[i & 1] - ICON / 2 + page * 360 - g.shift;
        const int iy = kRowY[i >> 1] - ICON / 2;
        if (halo_finger.x >= ix && halo_finger.x < ix + ICON && halo_finger.y >= iy &&
            halo_finger.y < iy + ICON)
          np = page * 6 + i;
      }
  }
  if (np != g.pressed) {
    if (g.pressed >= 0) damage_icon(g.pressed, g.shift);
    g.pressed = np;
    if (g.pressed >= 0) damage_icon(g.pressed, g.shift);
  }
}

void ui2_demo_draw(void) {
  if (!g.active || !g_built) return;
  const Ui2Wall wall{0x14213D, 0x16697A, 0, HALO_H - 1};
  const int shift = (int)lroundf(g.pager.off.x * 360.0f);
  Ui2Cover cover;
  ui2_cover_begin(cover);
  for (int page = 0; page < 2; page++)
    for (int i = 0; i < 6; i++) {
      const int ix = kColX[i & 1] - ICON / 2 + page * 360 - shift;
      const int iy = kRowY[i >> 1] - ICON / 2;
      if (ix + ICON - 1 < 0 || ix >= HALO_W) continue;
      ui2_cover_add_pic(cover, g_icons[page * 6 + i], ix, iy);
    }
  ui2_wall_draw(wall, cover);
  for (int page = 0; page < 2; page++)
    for (int i = 0; i < 6; i++) {
      const int idx = page * 6 + i;
      const int ix = kColX[i & 1] - ICON / 2 + page * 360 - shift;
      const int iy = kRowY[i >> 1] - ICON / 2;
      if (ix + ICON - 1 < 0 || ix >= HALO_W) continue;
      if (idx == g.pressed) ui2_pic_draw_state(g_icons[idx], ix, iy, UI2_STATE_PRESSED);
      else ui2_pic_draw(g_icons[idx], ix, iy);
    }
  for (int page = 0; page < 2; page++)
    for (int i = 0; i < 6; i++) {
      const int idx = page * 6 + i;
      const int lx = kColX[i & 1] + page * 360 - shift;
      const int ly = kRowY[i >> 1] + kLabelDY;
      if (const HaloFont *lf = ui2_font("reg16"))
        ui2_text(*lf, kLabels[idx], lx, ly, 0xF2F6F8, UI2_TEXT_SHADOW, 1, 0, -1, 0.0f, 0x000000, 0.55f, 1.0f);
    }
  // Page dots (same geometry as the Halo pager: current dot bigger/brighter).
  const float off = g.pager.off.x;
  for (int i = 0; i < 2; i++) {
    float near = 1.0f - fabsf(off - i);
    if (near < 0) near = 0;
    if (near > 1) near = 1;
    const float r = 3.5f + 1.0f * near;
    const int k = (int)(90 + 165 * near);
    halo_circle(180.0f - 7.0f + i * 14.0f, (float)kDotsY, r, ((uint32_t)k << 16) | ((uint32_t)k << 8) | (uint32_t)k, 1.0f);
  }
}

float ui2_demo_offset(void) { return g.active ? g.pager.off.x : 0.0f; }

void ui2_demo_set_offset(float off) {
  if (!g.active) return;
  if (off < 0.0f) off = 0.0f;
  if (off > 1.0f) off = 1.0f;
  const int old_shift = g.shift;
  g.pager.off.x = g.pager.off.target = off;
  g.pager.off.v = 0.0f;
  g.pager.drag = false;
  g.pager.page = off > 0.5f ? 1 : 0;
  g.pager_frozen = false;
  g.pager_regrab = false;
  const int ns = (int)lroundf(off * 360.0f);
  if (ns != old_shift) {
    damage_items(old_shift);
    g.shift = ns;
    damage_items(ns);
  } else {
    g.shift = ns;
  }
  if (g.last_off != off) {
    halo_damage(164, 452, 196, 472);
    g.last_off = off;
  }
  if (g.pressed != -1) {
    const int p = g.pressed;
    g.pressed = -1;
    damage_icon(p, g.shift);
  }
}

void ui2_demo_stats_reset(void) { ui2_stats_reset(); }

void ui2_demo_stats_get(uint32_t *px_written, uint32_t *px_skipped, uint32_t *runs_opaque,
                        uint32_t *runs_alpha, uint32_t *calls) {
  Ui2Stats s;
  ui2_stats_get(&s);
  if (px_written) *px_written = s.px_written;
  if (px_skipped) *px_skipped = s.px_skipped;
  if (runs_opaque) *runs_opaque = s.runs_opaque;
  if (runs_alpha) *runs_alpha = s.runs_alpha;
  if (calls) *calls = s.calls;
}
