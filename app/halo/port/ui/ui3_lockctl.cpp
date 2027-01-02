// ui3_lockctl.cpp — music controls on the lock page. See ui3_lockctl.h.
#include "ui3_lockctl.h"

#include <Halo.h>
#include "ui2_art2.h"
#include "ui2_widgets.h"

#include <math.h>

namespace {

// ---------------------------------------------------------------------------
// Layout. The cover is 240 x 240 at 60,114; the panel floats over its lower part, 6 px from the edges.
// ---------------------------------------------------------------------------
const int kCoverX = 60, kCoverW = 240, kCoverBottom = 354;
const int kPX = 66, kPY = 232, kPW = 228, kPH = 116, kRadius = 11;
const int kBoxY = 221;                        // the panel and its shadow: kBoxY to the end of the cover
const int kRowH = 64, kBtnW = kPW / 3;        // three buttons of 76 x 64, below them the volume line
const int kVolY = kPY + 90;                   // middle of the volume line
const int kIcon = 56;
const Ui2TouchRect kOpenArea = {24, 106, 312, 306};  // the cover with some room, and the words below it
const Ui2TouchRect kVolArea = {kCoverX, kPY + kRowH, kCoverW, kCoverBottom - kPY - kRowH};
const float kInS = 0.150f, kOutS = 0.200f;
const uint32_t kStayMs = 5000;  // after the last touch on the panel

enum { BTN_NONE = 0, BTN_PREV, BTN_PLAY, BTN_NEXT };
enum Hand { HAND_NONE = 0, HAND_OPEN, HAND_CLOSE, HAND_BUTTON, HAND_VOLUME, HAND_PANEL };  // what the finger came for

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
inline bool band_hits_y(int y0, int y1) { return !(y1 < hb.y || y0 > hb.y + hb.rows - 1); }

// What the panel shows. A part is damaged only when its entry here changes.
struct Look {
  bool playing;
  bool usable[4];  // by button
  bool fixed;      // line out: the volume cannot be turned
  int volume;      // percent
  int pressed;     // button under the finger
};

bool g_open;
float g_from, g_fade_s;  // the fade: where it began and how long ago
int g_alpha;             // 0..255, what is on the screen now
uint32_t g_touch_ms;     // the last touch on the panel
Look g_look;
int g_hand, g_button;
float g_vol;             // 0..1, follows the finger
Ui2SliderDrag g_drag;

// ---------------------------------------------------------------------------
// Data, by the same rules as Now Playing
// ---------------------------------------------------------------------------
bool is_live(const Ui2App &app) { return app.live.kind != HUI_LIVE_NONE || app.pb.live != HUI_LIVE_NONE; }

bool usable(const Ui2App &app, int button) {
  if (!is_live(app)) return true;
  if (app.live.kind == HUI_LIVE_NONE) return false;  // the source has not told yet what it can do
  return (button == BTN_PREV ? app.live.can_prev : button == BTN_PLAY ? app.live.can_pause : app.live.can_next) != 0;
}

Look look_of(const Ui2App &app) {
  Look k;
  k.playing = app.live.kind != HUI_LIVE_NONE ? app.live.playing != 0
                                             : app.pb.state == HUI_ENG_PLAYING || app.pb.state == HUI_ENG_LOADING;
  k.usable[0] = false;
  for (int b = BTN_PREV; b <= BTN_NEXT; b++) k.usable[b] = usable(app, b);
  k.fixed = app.pb.volume_fixed != 0;
  k.volume = g_hand == HAND_VOLUME ? (int)lroundf(g_vol * 100.0f) : app.pb.volume;
  k.pressed = g_look.pressed;
  return k;
}

void act(Ui2App &app, int button) {
  if (!usable(app, button)) return;
  if (button == BTN_PREV) return ui2_do_prev(app);
  if (button == BTN_NEXT) return ui2_do_next(app);
  if (is_live(app) || app.has_track) return ui2_do_toggle_play(app);
  hui_play();
  ui2_refresh_playback(app);
}

// ---------------------------------------------------------------------------
// Parts and their boxes
// ---------------------------------------------------------------------------
Ui2TouchRect button_rect(int button) { return {kPX + (button - 1) * kBtnW, kPY, kBtnW, kRowH}; }

Ui2Slider slider() {
  Ui2Slider s = ui2_slider_volume();
  s.x = kPX + 30;
  s.y = kVolY - s.h / 2;
  s.w = 158;
  return s;
}

void damage_rect(const Ui2TouchRect &r) { halo_damage(r.x, r.y, r.x + r.w - 1, r.y + r.h - 1); }
void damage_button(int button) {
  if (button) damage_rect(button_rect(button));
}
void damage_panel() { halo_damage(kCoverX, kBoxY, kCoverX + kCoverW - 1, kCoverBottom - 1); }

void show(const Look &k) {
  const Look was = g_look;
  g_look = k;
  if (!g_alpha) return;
  for (int b = BTN_PREV; b <= BTN_NEXT; b++)
    if (was.usable[b] != k.usable[b] || (b == BTN_PLAY && was.playing != k.playing)) damage_button(b);
  if (was.pressed != k.pressed) {
    damage_button(was.pressed);
    damage_button(k.pressed);
  }
  if (was.fixed != k.fixed) return damage_rect(kVolArea);
  const Ui2Slider s = slider();
  const int a = ui2_slider_geom(s, (float)was.volume / 100.0f).knob_x, b = ui2_slider_geom(s, (float)k.volume / 100.0f).knob_x;
  if (a != b && !k.fixed) halo_damage(imin(a, b), s.y + s.knob_dy, imax(a, b) + s.knob_w - 1, s.y + s.knob_dy + s.knob_w - 1);
}

void press(int button) {
  Look k = g_look;
  k.pressed = button;
  show(k);
}

void fade_to(bool open) {
  if (g_open == open) return;
  g_open = open;
  g_from = (float)g_alpha / 255.0f;
  g_fade_s = 0.0f;
}

// ---------------------------------------------------------------------------
// Glass. Mixed with the cover in 16ths of a colour step of the panel and spread by the 4 x 4 pattern of ui2_draw.cpp,
// which is fixed to the screen: no stripes.
// ---------------------------------------------------------------------------
struct Ink {
  int r, g, b;
};

Ink ink(uint32_t rgb) {
  return {imin((int)(rgb >> 16 & 255) * 2, 496), imin((int)(rgb >> 8 & 255) * 4, 1008), imin((int)(rgb & 255) * 2, 496)};
}

const uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// a 0..256. With 0 the pixel stays what it is.
inline void mix(uint16_t *p, const Ink &c, int a, int t) {
  const int r = (*p >> 11) * 16, g = (*p >> 5 & 63) * 16, b = (*p & 31) * 16;
  *p = (uint16_t)((r + ((c.r - r) * a >> 8) + t) >> 4 << 11 | (g + ((c.g - g) * a >> 8) + t) >> 4 << 5 |
                  (b + ((c.b - b) * a >> 8) + t) >> 4);
}

struct Stop {
  int y;
  uint32_t rgb;
  int a;
};
// The light falls from above and ends with a hard step in the middle of the buttons.
const Stop kGlass[] = {{0, 0x6C6F75, 194},          {kRowH / 2, 0x34363B, 212}, {kRowH / 2, 0x141518, 218},
                       {kRowH, 0x1E2023, 218}, {kRowH, 0x111214, 222},     {kPH, 0x2A2C30, 214}};

// Colour and strength of the glass in row t of the panel.
Ink glass_at(int t, int &a) {
  const int n = (int)(sizeof kGlass / sizeof kGlass[0]);
  int i = 1;
  while (i < n - 1 && t >= kGlass[i].y) i++;
  const Stop &p = kGlass[i - 1], &q = kGlass[i];
  const int span = q.y - p.y, k = t - p.y;
  const Ink cp = ink(p.rgb), cq = ink(q.rgb);
  a = p.a + (q.a - p.a) * k / span;
  return {cp.r + (cq.r - cp.r) * k / span, cp.g + (cq.g - cp.g) * k / span, cp.b + (cq.b - cp.b) * k / span};
}

// How far a point is inside the rounded box, in px; below 0 outside.
float inside(float x, float y) {
  const float dx = fmaxf(fabsf(x - (float)kPW * 0.5f) - ((float)kPW * 0.5f - kRadius), 0.0f);
  const float dy = fmaxf(fabsf(y - (float)kPH * 0.5f) - ((float)kPH * 0.5f - kRadius), 0.0f);
  if (dx > 0.0f && dy > 0.0f) return (float)kRadius - sqrtf(dx * dx + dy * dy);
  return (float)kRadius - fmaxf(dx, dy);
}

// Everything of the glass at one place: soft shadow outside, a dark rim, a fine light line along it.
struct Layers {
  int shadow, body, rim, shine;  // 0..256
};

Layers layers(float x, float y, int glass_a, int ga) {
  const float d = inside(x, y), all = (float)ga * (256.0f / 255.0f);
  const float cover = clamp01(d + 0.5f), inner = clamp01(d - 0.5f);
  const float s = clamp01(1.0f + inside(x, y - 3.0f) / 11.0f);  // light from above: the shadow lies 3 px lower
  const float top = clamp01(1.0f - y / 14.0f);
  Layers l;
  l.shadow = (int)(0.50f * s * s * (1.0f - cover) * all);
  l.body = (int)((float)glass_a / 256.0f * cover * all);
  l.rim = (int)(0.72f * (cover - inner) * all);
  l.shine = (int)((0.10f + 0.40f * top) * (inner - clamp01(d - 1.5f)) * all);
  return l;
}

inline void lay(uint16_t *p, const Layers &l, const Ink &body, int t) {
  static const Ink kBlack = {0, 0, 0}, kWhite = {496, 1008, 496};
  if (l.shadow) mix(p, kBlack, l.shadow, t);
  if (l.body) mix(p, body, l.body, t);
  if (l.rim) mix(p, kBlack, l.rim, t);
  if (l.shine) mix(p, kWhite, l.shine, t);
}

void draw_glass(int ga) {
  const int y0 = imax(kBoxY, hb.y), y1 = imin(kCoverBottom, hb.y + hb.rows) - 1;
  const int x0 = imax(kCoverX, hb.x0), x1 = imin(kCoverX + kCoverW - 1, hb.x1);
  const int m0 = imax(x0, kPX + kRadius + 1), m1 = imin(x1, kPX + kPW - kRadius - 2);  // here only the row counts
  for (int y = y0; y <= y1; y++) {
    uint16_t *row = halo_row(y);
    const uint8_t *bayer = kBayer[y & 3];
    const float fy = (float)(y - kPY) + 0.5f;
    int a = 0;
    const Ink body = glass_at(imin(imax(y - kPY, 0), kPH - 1), a);
    const Layers mid = layers((float)kPW * 0.5f, fy, a, ga);
    for (int x = m0; x <= m1; x++) lay(row + x, mid, body, bayer[x & 3]);
    for (int x = x0; x <= x1; x++) {
      if (x == m0 && m0 <= m1) x = m1 + 1;
      if (x > x1) break;
      lay(row + x, layers((float)(x - kPX) + 0.5f, fy, a, ga), body, bayer[x & 3]);
    }
  }
}

// A cut in the glass: dark, and light on the side that the light reaches.
void draw_cuts(int ga) {
  const int dark = 150 * ga / 255, light = 30 * ga / 255;
  ui2_fill_alpha(kPX + 2, kPY + kRowH - 1, kPX + kPW - 3, kPY + kRowH - 1, 0x000000, dark);
  ui2_fill_alpha(kPX + 2, kPY + kRowH, kPX + kPW - 3, kPY + kRowH, 0xFFFFFF, light);
  for (int i = 1; i < 3; i++) {
    const int x = kPX + i * kBtnW;
    ui2_fill_alpha(x - 1, kPY + 2, x - 1, kPY + kRowH - 2, 0x000000, dark);
    ui2_fill_alpha(x, kPY + 2, x, kPY + kRowH - 2, 0xFFFFFF, light);
  }
}

// The light under the finger.
void draw_glow(int button, int ga) {
  const Ui2TouchRect r = button_rect(button);
  const int cx2 = 2 * r.x + r.w - 1, cy2 = 2 * r.y + kRowH - 1, full = 84 * 84;  // in half pixels
  const int y0 = imax(r.y + 2, hb.y), y1 = imin(r.y + kRowH - 2, hb.y + hb.rows - 1);
  const int x0 = imax(r.x + (button == BTN_PREV ? 2 : 1), hb.x0), x1 = imin(r.x + r.w - (button == BTN_NEXT ? 3 : 2), hb.x1);
  const Ink light = ink(0xE8F0FF);
  for (int y = y0; y <= y1; y++) {
    uint16_t *row = halo_row(y);
    for (int x = x0; x <= x1; x++) {
      const int dx = 2 * x - cx2, dy = 2 * y - cy2, k = full - dx * dx - dy * dy;
      if (k > 0) mix(row + x, light, (k >> 5) * (k >> 5) / 500 * ga / 255, kBayer[y & 3][x & 3]);
    }
  }
}

void draw_button(int button, const char *name, int ga) {
  const Ui2TouchRect r = button_rect(button);
  const bool triangle = button == BTN_PLAY && !g_look.playing;  // its weight lies to the left
  const int x = r.x + (r.w - kIcon) / 2 + (triangle ? 2 : 0), y = r.y + (kRowH - kIcon) / 2;
  const Ui2Pic *pic = ui2_pic(name);
  if (!pic || !band_hits_y(y - 1, y + kIcon - 1)) return;
  const int a = g_look.usable[button] ? ga : ga * 64 / 255;
  ui2_pic_draw_tint(*pic, x, y - 1, 0x000000, 256, a * 150 / 255);  // pressed into the glass
  ui2_pic_draw_tint(*pic, x, y, 0xFFFFFF, g_look.pressed == button ? 120 : 0, a);
}

void draw_volume(int ga) {
  const Ui2Slider s = slider();
  if (!band_hits_y(s.y + s.knob_dy, s.y + s.knob_dy + s.knob_w - 1)) return;
  const int sign = g_look.fixed ? ga * 120 / 255 : ga;
  ui2_pic_draw_name_a("sym_speaker_0", kPX + 7, kVolY - 16, sign);
  ui2_pic_draw_name_a("sym_speaker_3", kPX + kPW - 37, kVolY - 16, sign);
  if (g_look.fixed) {
    ui2_text_style_a(UI2_TS_NP_SUB, "Fixed volume", kPX + 30 + s.w / 2, kVolY + 6, 1, s.w, (float)ga / 255.0f);
    return;
  }
  const Ui2SliderGeom g = ui2_slider_geom(s, (float)g_look.volume / 100.0f);
  ui2_nine_a(s.track, s.x, s.y, s.w, s.h, ga);
  ui2_nine_a(s.fill, s.x, s.y, g.fill_w, s.h, ga);
  ui2_pic_draw_name_a("knob", g.knob_x, g.knob_y, ga);
}

}  // namespace

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------
bool ui3_lockctl_open(void) { return g_open; }

void ui3_lockctl_close(void) {
  press(BTN_NONE);
  g_hand = HAND_NONE;
  fade_to(false);
}

void ui3_lockctl_reset(void) {
  g_open = false;
  g_alpha = 0;
  g_hand = HAND_NONE;
  g_look = Look{};
}

bool ui3_lockctl_key(void) {
  if (g_open) g_touch_ms = halo_ms();
  return g_open;
}

void ui3_lockctl_tick(Ui2App &app, float dt) {
  if (!g_open && !g_alpha) return;
  show(look_of(app));
  if (g_open && halo_finger.down && g_hand >= HAND_BUTTON) g_touch_ms = halo_ms();
  if (g_open && halo_ms() - g_touch_ms >= kStayMs) ui3_lockctl_close();
  g_fade_s += dt;
  const float t = clamp01(g_fade_s / (g_open ? kInS : kOutS)), to = g_open ? 1.0f : 0.0f;
  const int alpha = (int)lroundf((g_from + (to - g_from) * (1.0f - (1.0f - t) * (1.0f - t))) * 255.0f);
  if (alpha != g_alpha) damage_panel();
  g_alpha = alpha;
}

void ui3_lockctl_touch(Ui2App &app) {
  const HaloFinger &f = halo_finger;
  const int x = (int)f.x, y = (int)f.y;
  if (f.pressed) {
    const int x0 = (int)f.x0, y0 = (int)f.y0;
    g_hand = ui2_touch_hit(kOpenArea, x0, y0) ? (g_open ? HAND_CLOSE : HAND_OPEN) : HAND_NONE;
    if (g_open && ui2_touch_hit({kPX, kPY, kPW, kPH}, x0, y0)) g_hand = HAND_PANEL;
    for (g_button = BTN_NEXT; g_open && g_button; g_button--)
      if (ui2_touch_hit(button_rect(g_button), x0, y0)) break;
    if (g_open && g_button) g_hand = HAND_BUTTON;
    if (g_open && ui2_touch_hit(kVolArea, x0, y0)) {
      g_hand = HAND_PANEL;
      if (!app.pb.volume_fixed) {
        g_hand = HAND_VOLUME;
        g_vol = fminf((float)app.pb.volume / 100.0f, ui2_max_volume_frac(app));
        ui2_slider_drag_begin(&g_drag, x0, g_vol);
      }
    }
    if (g_hand >= HAND_BUTTON) g_touch_ms = halo_ms();
  }
  if (g_hand == HAND_BUTTON) {
    const bool on = ui2_touch_hit(button_rect(g_button), x, y) && usable(app, g_button);
    press(f.down && on && ui2_press_shown() ? g_button : BTN_NONE);
    if (f.released && on) act(app, g_button);
  }
  if (g_hand == HAND_VOLUME && app.pb.volume_fixed) g_hand = HAND_PANEL;  // line out came meanwhile
  if (g_hand == HAND_VOLUME && f.down) {
    // From where the volume is, by as much as the finger moves: a touch alone never changes it.
    const float v = fminf(ui2_slider_drag_move(&g_drag, slider(), (int)lroundf(f.x)), ui2_max_volume_frac(app));
    const int percent = (int)lroundf(v * 100.0f), was = (int)lroundf(g_vol * 100.0f);
    g_vol = v;
    if (percent != was) ui2_do_set_volume(app, percent, false);
    show(look_of(app));
  }
  if (f.released && !f.dragging && g_hand == HAND_CLOSE) ui3_lockctl_close();
  if (f.released && !f.dragging && g_hand == HAND_OPEN && !g_open) {
    g_hand = HAND_NONE;
    g_look = Look{};
    g_look = look_of(app);
    g_touch_ms = halo_ms();
    fade_to(true);
    if (app.volume_panel_shown) {  // the big volume sign of a key lies in the same place
      app.volume_panel_shown = false;
      app.volume_panel_anim = 0.0f;
      const Ui2TouchRect sign = {82, 142, 196, 196};
      damage_rect(sign);
    }
  }
  if (!f.down) g_hand = HAND_NONE;
}

void ui3_lockctl_draw(void) {
  if (!g_alpha || !band_hits_y(kBoxY, kCoverBottom - 1)) return;
  draw_glass(g_alpha);
  if (band_hits_y(kPY, kPY + kRowH)) {
    draw_cuts(g_alpha);
    if (g_look.pressed) draw_glow(g_look.pressed, g_alpha);
    draw_button(BTN_PREV, "sym_previous", g_alpha);
    draw_button(BTN_PLAY, g_look.playing ? "sym_pause" : "sym_play", g_alpha);
    draw_button(BTN_NEXT, "sym_next", g_alpha);
  }
  draw_volume(g_alpha);
}
