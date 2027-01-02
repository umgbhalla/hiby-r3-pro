// ui2_screens_home.cpp — UI2 Home screen (2 pages x 6 glass icons, still wallpaper).
// Owner: ui2-app-core (round 8, claude #711). UI2-SPEC v2: home_1 / home_2 /
// home_swipe_half / home_pressed + sections 3, 4, 8.
#include "ui2_screens.h"
#include "ui2_app.h"
#include "ui2_art2.h"
#include "ui2_fonts.h"
#include "ui2_widgets.h"
#include "ui3_wall.h"
#include "ui3_wallpage.h"

#include <math.h>
#include <string.h>

namespace {

const int kPages = 2;
const int kPerPage = 6;
const int kIconN = 12;
const int kPictureSize = 140;          // icon_x are 140 x 140; disc 108 at +16,+8
const int kPicX[2] = {31, 189};
const int kPicY[3] = {28, 170, 312};
const int kLabelX[2] = {101, 259};     // disc centres
const int kLabelBaseY[3] = {164, 306, 448};
const int kTouchX[2] = {20, 180};
const int kTouchW = 160;
const int kTouchY[3] = {44, 166, 308};
const int kDotY = 461;

struct HomeIconDef {
  const char *pic;
  const char *label;
  uint32_t fallback_rgb;
  int screen;          // catalogue or internal screen id
  int kind;            // 0 = plain screen, 1 = library push
  hui_lib_kind lib;
  const char *title;
  int col, row;
  int page;
};

// Page 1: Music, Now Playing, Playlists, Folders, Equalizer, Settings.
// Page 2: Favourites, Recent, Search, Bluetooth, Wi-Fi, USB.
// Fallback disc colours (used only if packed art is missing) follow the
// round 13 r-icons body colours.
const HomeIconDef kIcons[kIconN] = {
    {"icon_music",       "Music",       0xE27B02, UI2_SCR_MUSIC_MENU,  0, HUI_LIB_SONGS,       "Music",        0, 0, 0},
    {"icon_now_playing", "Now Playing", 0x267AF0, UI2_SCR_NOW_PLAYING, 0, HUI_LIB_SONGS,       "",             1, 0, 0},
    {"icon_playlists",   "Playlists",   0xA741DA, UI2_SCR_PLAYLISTS,   1, HUI_LIB_PLAYLISTS,   "Playlists",    0, 1, 0},
    {"icon_folders",     "Folders",     0x25B7F4, UI2_SCR_FOLDERS,     1, HUI_LIB_FOLDERS,     "Folders",      1, 1, 0},
    {"icon_equalizer",   "Equalizer",   0x4F637D, UI2_SCR_EQ,          0, HUI_LIB_SONGS,       "Equalizer",    0, 2, 0},
    {"icon_settings",    "Settings",    0x262E30, UI2_SCR_SETTINGS,    0, HUI_LIB_SONGS,       "Settings",     1, 2, 0},
    {"icon_favourites",  "Favourites",  0xCD2B20, UI2_SCR_FAVOURITES,  1, HUI_LIB_FAVORITES,   "Favourites",   0, 0, 1},
    {"icon_recently",    "Recent",      0xE4E4E4, UI2_SCR_RECENT,      1, HUI_LIB_RECENT_PLAYED, "Recently Played", 1, 0, 1},
    {"icon_search",      "Search",      0xA741DA, UI2_SCR_SEARCH,      0, HUI_LIB_SONGS,       "Search",       0, 1, 1},
    {"icon_bluetooth",   "Bluetooth",   0x267AF0, UI2_SCR_BT,          0, HUI_LIB_SONGS,       "Bluetooth",    1, 1, 1},
    {"icon_wifi",        "Wi-Fi",       0x0F95E0, UI2_SCR_WIFI,        0, HUI_LIB_SONGS,       "Wi-Fi",        0, 2, 1},
    {"icon_usb",         "USB",         0x4F637D, UI2_SCR_USB,         0, HUI_LIB_SONGS,       "USB Mode",     1, 2, 1},
};

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

const HaloSpringK &pager_spring_k() {
  static HaloSpringK k;
  static bool ready = false;
  if (!ready) {
    k = halo_spring(0.1405f, 1.0f);  // HALO_M3_PAGER, same as HaloPager
    ready = true;
  }
  return k;
}

int resting_page(const HaloPager &p) {
  int pg = (int)lroundf(p.off.x);
  if (pg < 0) pg = 0;
  if (pg >= kPages) pg = kPages - 1;
  return pg;
}

// Page shown by the dots: updated only when the pager is really at rest, so a
// release stops at halo_pager_go's page target but the dot changes at the end
// (UI2-SPEC 8, NANO7-SPEC 9.5).
struct HomePriv {
  uint8_t settled_page;
};

bool pager_at_rest(const Ui2Page &page) {
  const HaloPager &p = page.pager;
  return !p.drag && !page.pager_frozen && fabsf(p.off.x - (float)p.page) < 0.0015f &&
         fabsf(p.off.v) < 0.02f;
}

// Whole-pixel page shift. Directional at the rubber ends so a slow drag never
// stalls; exact at rest (0 or 360).
int page_shift_px(float off) {
  if (off < 0.0f) return -(int)ceilf(-off * (float)HALO_W);
  if (off > (float)(kPages - 1)) return (kPages - 1) * HALO_W + (int)ceilf((off - (float)(kPages - 1)) * (float)HALO_W);
  return (int)lroundf(off * (float)HALO_W);
}

int icon_at(float x, float y) {
  if (y < (float)kTouchY[0] || y >= 450.0f) return -1;
  int row = (y < (float)kTouchY[1]) ? 0 : (y < (float)kTouchY[2]) ? 1 : 2;
  int col = -1;
  if (x >= (float)kTouchX[0] && x < (float)(kTouchX[0] + kTouchW)) col = 0;
  else if (x >= (float)kTouchX[1] && x < (float)(kTouchX[1] + kTouchW)) col = 1;
  if (col < 0) return -1;
  return row * 2 + col;
}

// UI-owned pager motion: freeze a settling page on touch, continuous re-grab
// (no jump), 1:1 follow, rubber at the ends, HALO_M3_PAGER spring.
void home_pager_update(Ui2Page &page, float dt) {
  HaloPager &p = page.pager;
  HaloFinger &f = halo_finger;
  if (f.pressed && !p.drag) {
    const bool settling = fabsf(p.off.x - (float)p.page) > 0.0001f ||
                          fabsf(p.off.target - (float)p.page) > 0.0001f ||
                          fabsf(p.off.v) > 0.0001f;
    page.pager_regrab = settling;
    if (settling) {
      p.off.target = p.off.x;
      p.off.v = 0.0f;
      page.pager_frozen = true;
    }
  }
  if (f.down && f.dragging && f.horiz && f.y0 >= 44.0f && f.edge != HALO_EDGE_TOP &&
      f.edge != HALO_EDGE_BOTTOM && halo_finger_claim(&p)) {
    if (!p.drag) {
      p.drag = true;
      page.pager_frozen = false;
      const bool settling = fabsf(p.off.x - (float)p.page) > 0.0001f ||
                            fabsf(p.off.target - (float)p.page) > 0.0001f ||
                            fabsf(p.off.v) > 0.0001f;
      page.pager_grab_off = p.off.x;
      page.pager_grab_x = (settling || page.pager_regrab) ? f.x : f.x0;
    }
    float o = page.pager_grab_off - (f.x - page.pager_grab_x) / (float)HALO_W;
    if (o < 0.0f) o = -0.25f * (1.0f - 1.0f / (1.0f - o * 2.0f));
    if (o > (float)(p.count - 1))
      o = (float)(p.count - 1) +
          0.25f * (1.0f - 1.0f / (1.0f + (o - (float)(p.count - 1)) * 2.0f));
    p.off.x = o;
    p.off.target = o;
    p.off.v = -f.vx / (float)HALO_W;
  } else if (p.drag) {
    p.drag = false;
    page.pager_frozen = false;
    const float moved = p.off.x - (float)p.page;
    const float v = p.off.v;
    int to = p.page;
    if (v > 0.6f || (moved > 0.33f && v > -0.6f)) to++;
    else if (v < -0.6f || (moved < -0.33f && v < 0.6f)) to--;
    halo_pager_go(p, to);
  } else if (page.pager_frozen && !f.down) {
    p.off.target = (float)p.page;
    p.off.v = 0.0f;
    page.pager_frozen = false;
  }
  if (!p.drag) halo_spring_run(p.off, pager_spring_k(), dt);
}

void home_activate(int icon) {
  if (icon < 0 || icon >= kIconN) return;
  const HomeIconDef &d = kIcons[icon];
  if (d.kind == 1) {
    ui2_nav_push_library(d.screen, d.lib, d.lib == HUI_LIB_FOLDERS ? HUI_LIB_FOLDERS : HUI_LIB_SONGS,
                         0, nullptr, d.title);
  } else {
    Ui2Launch l;
    l.title[0] = 0;
    if (d.title && d.title[0] && strcmp(d.title, d.label) != 0) {
      strncpy(l.title, d.title, sizeof(l.title) - 1);
    } else if (d.title && d.title[0] && d.screen != UI2_SCR_NOW_PLAYING) {
      strncpy(l.title, d.title, sizeof(l.title) - 1);
    }
    ui2_nav_push(d.screen, &l);
  }
}

// ---- drawing helpers -------------------------------------------------------

uint32_t dim_rgb(uint32_t rgb, int k /*0..256*/) {
  const uint32_t r = ((rgb >> 16) & 255u) * (uint32_t)k >> 8;
  const uint32_t g = ((rgb >> 8) & 255u) * (uint32_t)k >> 8;
  const uint32_t b = (rgb & 255u) * (uint32_t)k >> 8;
  return (r << 16) | (g << 8) | b;
}

void draw_fallback_icon(int icon, int x, int y, bool pressed) {
  const uint32_t base = dim_rgb(kIcons[icon].fallback_rgb, pressed ? 194 : 256);
  const float cx = (float)x + 70.0f, cy = (float)y + 62.0f;  // disc centre in 140 picture
  // Shadow: 108 px disc, 8 px down, 33% black (approximate with two soft circles).
  halo_circle(cx, cy + 10.0f, 54.0f, 0x000000, 0.22f);
  halo_circle(cx, cy + 7.0f, 53.0f, 0x000000, 0.20f);
  halo_circle(cx, cy, 54.0f, 0x000000, 0.28f);
  halo_circle(cx, cy, 53.0f, base, 1.0f);
  // Simple top glass highlight (kept subtle; real art replaces this when packed).
  const uint32_t hi = dim_rgb(0xFFFFFF, pressed ? 140 : 190);
  halo_circle(cx, cy - 22.0f, 34.0f, hi, 0.22f);
  halo_circle(cx, cy - 26.0f, 22.0f, hi, 0.18f);
}

inline bool in_band(int y0, int y1) { return y1 >= hb.y && y0 < hb.y + hb.rows; }

// The twelve labels with their shadow as pictures, made once: laying the letters out in every band of every frame took
// 1.35 ms. Drawn over black and over white, the difference is the cover and what shows on black is the colour.
const int kLabelW = 160, kLabelH = 32, kLabelUp = 23;
const Ui2Pic *label_pic(int icon) {
  static Ui2Pic pics[kIconN];
  static bool made;
  if (made) return ui2_pic_empty(pics[icon]) ? nullptr : &pics[icon];
  made = true;
  static uint32_t row_off[kIconN * (kLabelH + 1)];
  static Ui2Run runs[kIconN * 400];
  static uint16_t px[kIconN * 2600];
  static uint8_t cover[kIconN * 2600];
  static uint16_t on[2][kLabelW * kLabelH], col[kLabelW * kLabelH];
  static uint8_t a[kLabelW * kLabelH];
  Ui2Arena ar = {row_off, kIconN * (kLabelH + 1), 0, runs, kIconN * 400, 0, px, kIconN * 2600, 0, cover, kIconN * 2600, 0};
  const HaloBand saved = hb;
  for (int k = 0; k < kIconN; k++) {
    for (int w = 0; w < 2; w++) {
      memset(on[w], w ? 255 : 0, sizeof on[w]);
      hb = {on[w], 0, kLabelH, 0, kLabelW - 1, 0, kLabelW};
      ui2_text_style(UI2_TS_LABEL, kIcons[k].label, kLabelW / 2, kLabelUp, 1, 156);
    }
    for (int i = 0; i < kLabelW * kLabelH; i++) {
      const int lo = on[0][i] >> 5 & 63, hi = on[1][i] >> 5 & 63, c = 63 - (hi - lo);
      a[i] = (uint8_t)(c * 255 / 63);
      const int g = c > 0 ? (lo >= c ? 63 : lo * 63 / c) : 0;
      col[i] = (uint16_t)(g >> 1 << 11 | g << 5 | g >> 1);
    }
    ui2_pic_build(pics[k], kLabelW, kLabelH, col, a, ar);
  }
  hb = saved;
  return label_pic(icon);
}

void draw_icon(int icon, int dx, bool pressed) {
  const HomeIconDef &d = kIcons[icon];
  int col = icon & 1;
  int row = (icon / 2) % 3;
  int page = icon / kPerPage;
  const int x = kPicX[col] + page * HALO_W - dx;
  const int y = kPicY[row];
  if (in_band(y, y + kPictureSize - 1) && !ui2_icon_pressed(d.pic, x, y, pressed)) {
    draw_fallback_icon(icon, x, y, pressed);
  }
  const int cx = kLabelX[col] + page * HALO_W - dx;
  const int base_y = kLabelBaseY[row];
  if (cx > -160 && cx < HALO_W + 160 && in_band(base_y - kLabelUp, base_y - kLabelUp + kLabelH - 1)) {
    const Ui2Pic *lp = label_pic(icon);
    if (lp) ui2_pic_draw(*lp, cx - kLabelW / 2, base_y - kLabelUp);
    else ui2_text_style(UI2_TS_LABEL, d.label, cx, base_y, 1, 156);
  }
}

void draw_flyin_icon(int icon, int dx, float s) {
  const HomeIconDef &d = kIcons[icon];
  const int col = icon & 1;
  const int row = (icon / 2) % 3;
  const int page = icon / kPerPage;
  const float base_x = (float)(kPicX[col] + page * HALO_W - dx);
  const float base_y = (float)kPicY[row];
  const float fx = 180.0f + s * (base_x + 70.0f - 180.0f) - 70.0f;
  const float fy = 240.0f + s * (base_y + 62.0f - 240.0f) - 62.0f;
  const int ix = (int)lroundf(fx), iy = (int)lroundf(fy);
  if (ix + kPictureSize < 0 || ix >= HALO_W || iy + kPictureSize < 0 || iy >= HALO_H) return;
  if (!ui2_pic_draw_name(d.pic, ix, iy)) draw_fallback_icon(icon, ix, iy, false);
  const float lx = 180.0f + s * ((float)kLabelX[col] + (float)(page * HALO_W - dx) - 180.0f);
  const float ly = 240.0f + s * ((float)kLabelBaseY[row] - 240.0f);
  if (lx > -160 && lx < HALO_W + 160)
    ui2_text_style(UI2_TS_LABEL, d.label, (int)lroundf(lx), (int)lroundf(ly), 1, 156);
}

// ---- ops -------------------------------------------------------------------
void home_enter(Ui2App &app, Ui2Page &page) {
  (void)app;
  page.pager = HaloPager{};
  halo_pager_begin(page.pager, kPages);
  page.pager.drag = false;
  page.pager.page = 0;
  halo_spring_set(page.pager.off, 0.0f);
  page.pager_grab_off = 0.0f;
  page.pager_grab_x = 0.0f;
  page.pager_regrab = false;
  page.pager_frozen = false;
  page.pressed_row = -1;
  HomePriv *st = ui2_priv<HomePriv>(page);
  st->settled_page = 0;
}

void home_update(Ui2App &app, Ui2Page &page, float dt) {
  HaloFinger &f = halo_finger;
  if (app.home_flyin_active) {
    // Icons fly in; touches wait until it settles.
    page.pressed_row = -1;
    return;
  }
  if (f.pressed) app.test_home_pressed = -1;
  HomePriv *st = ui2_priv<HomePriv>(page);
  const float prev_off = page.pager.off.x;
  const int prev_settled = (int)st->settled_page;
  home_pager_update(page, dt);
  // A slide moves only the icons and labels, rows 32 to 457: the bar and the dots stand still.
  if (page.pager.off.x != prev_off) halo_damage(0, UI2_BAR_H, HALO_W - 1, kLabelBaseY[2] - kLabelUp + kLabelH);
  if (pager_at_rest(page)) {
    int pg = page.pager.page;
    if (pg < 0) pg = 0;
    if (pg >= kPages) pg = kPages - 1;
    st->settled_page = (uint8_t)pg;
  }
  if (st->settled_page != prev_settled) {
    // The dot (x 166/182, y 461, 12 x 12) changes only now, when the page rests.
    halo_damage(160, kDotY - 2, 199, kDotY + 14);
  }

  // Pressed icon under a still finger (never while the pager is dragged).
  int pressed = -1;
  if (f.down && !f.dragging && !f.owner && !page.pager.drag && ui2_press_shown()) {
    int rel = icon_at(f.x, f.y);
    int pg = resting_page(page.pager);
    if (rel >= 0 && f.y >= 44.0f) pressed = pg * kPerPage + rel;
  }
  if (!f.down && app.test_home_pressed >= 0) pressed = app.test_home_pressed;
  if (pressed != page.pressed_row) app.dirty = true;
  page.pressed_row = pressed;

  if (f.released && f.tap && !f.owner && !page.pager.drag) {
    int rel = icon_at(f.x0, f.y0);
    if (rel >= 0) {
      int pg = resting_page(page.pager);
      home_activate(pg * kPerPage + rel);
    }
  }
}

void home_draw(Ui2App &app, Ui2Page &page) {
  const bool fly = app.home_flyin_active;
  // Fixed wallpaper (never moves while pages slide), left out where a solid part of an icon will cover it.
  // Graphite or one of ui3_wall.h: a finished picture either way, so all of them cost the same copy.
  static const Ui2Pic *pics[kIconN];
  if (!pics[0]) {
    for (int i = 0; i < kIconN; i++) pics[i] = ui2_pic(kIcons[i].pic);
  }
  const Ui2Pic *wall = ui3_wall_pic();
  if (!wall) {
    ui2_gradient_v(0, 0, HALO_W - 1, HALO_H - 1, 0x525252, 0x1E1E1E);
  } else {
    Ui2Placed top[kIconN];
    int n = 0;
    const int shift = page_shift_px(page.pager.off.x);
    for (int i = 0; i < kIconN && !fly; i++) {  // on any one line of the screen they come left to right
      const int x = kPicX[i & 1] + i / kPerPage * HALO_W - shift, y = kPicY[i / 2 % 3];
      if (pics[i] && x < HALO_W && x + kPictureSize > 0 && in_band(y, y + kPictureSize - 1)) top[n++] = {pics[i], x, y};
    }
    ui2_pic_draw_under(*wall, 0, 0, top, n);
  }

  float s = 1.0f;
  if (fly) {
    float u = app.home_flyin_dur > 0.0f ? clampf(app.home_flyin_t / app.home_flyin_dur, 0.0f, 1.0f) : 1.0f;
    s = 1.0f + 1.70f * (1.0f - u) * (1.0f - u);
  }
  const int dx = page_shift_px(page.pager.off.x);
  // Visible portions of both pages while sliding: page content lies in x
  // 31..329 (pictures 140 wide; labels can extend a little either side).
  for (int p = 0; p < kPages; p++) {
    const int page_x = p * HALO_W - dx;
    if (page_x + kPicX[1] + kPictureSize < 0 || page_x + kPicX[0] > HALO_W) continue;
    for (int k = 0; k < kPerPage; k++) {
      const int icon = p * kPerPage + k;
      if (fly) {
        draw_flyin_icon(icon, dx, s);
      } else {
        draw_icon(icon, dx, page.pressed_row == icon);
      }
    }
  }

  // Page dots: stand still; the active dot is the settled page, changed only
  // once the pager rests after a release (home_swipe_half keeps dot_on at 166).
  const HomePriv *st = ui2_priv<HomePriv>(page);
  const int cur_page = st->settled_page < 1 ? 0 : 1;
  for (int d = 0; d < 2; d++) {
    const int x = 180 - 14 + d * 16;
    if (!ui2_pic_draw_name(d == cur_page ? "dot_on" : "dot_off", x, kDotY)) {
      const float cx = (float)x + 6.0f, cy = (float)kDotY + 6.0f;
      halo_circle(cx, cy, 4.0f, 0xFFFFFF, d == cur_page ? 1.0f : 0.45f);
    }
  }
}

const Ui2ScreenOps kHomeOps = {home_enter, home_update, home_draw, nullptr, nullptr,
                               nullptr, nullptr, nullptr};

}  // namespace

const Ui2ScreenOps *ui2_group_home_ops(int screen) {
  return screen == UI2_SCR_HOME ? &kHomeOps : nullptr;
}

void ui2_group_home_tick(Ui2App &app, float dt) { (void)app; (void)dt; }

int ui2_group_home_test_state(Ui2App &app, const char *name) { return ui3_wallpage_test_state(app, name); }
