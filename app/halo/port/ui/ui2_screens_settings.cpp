// ui2_screens_settings.cpp — UI2 settings group (screens 18..37) + settings
// subpages and shared choice / slider / info pages. Round 8 (claude #711),
// UI2-SPEC.md v2. Owner: ui2-screens-settings.
//
// Screens owned: 18 Settings (+ Sound / Screen and Sleep / Library / General
// subpages), 19 Equalizer (+ Presets choice), 20 DSD Mode, 21 Gain, 22 Digital
// Filter, 23 Balance, 24 Max Volume, 25 Gapless, 26 Replay Gain, 27 Shuffle,
// 28 Repeat, 29 USB Mode, 30 Bluetooth (+ device page and Sound Quality), 31
// Wi-Fi, 32 Sleep Timer, 33 Language, 34 Storage, 35 Library Rescan, 36 About,
// 37 Diagnostics.
//
// All data and actions go through halo_ui_data.h (hui_*) and
// halo_diagnostics.h (halo_diag_*). Drawing goes through ui2_widgets.h /
// ui2_draw.h; the app shell owns the bar, overlays, navigation and kept pages.
#include "ui2_screens.h"
#include "ui2_app.h"
#include "ui2_fonts.h"
#include "ui2_widgets.h"
#include "ui3_clock.h"
#include "ui3_wallpage.h"
#include "halo_diagnostics.h"
#include "halo_system.h"
#include "halo_ui_data.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float fclampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void copy_str(char *dst, size_t n, const char *src) {
  if (!n) return;
  snprintf(dst, n, "%s", src ? src : "");
}

// Settings subpage modes (Ui2Launch::mode for screen 18).
enum {
  SM_TOP = 0,
  SM_TOP_END = 1,       // app test states pass mode 1 for "scrolled to the end"
  SM_SOUND = 10,
  SM_SCREEN_SLEEP = 11,
  SM_LIBRARY = 12,
  SM_GENERAL = 13,
  SM_SCREEN_OFF = 14,
  SM_PLAYER_OFF = 15,
  SM_RESUME = 16,
  SM_TIMEZONE = 17,
  SM_SLIDER = 18,       // generic slider page over launch.arg hui_setting_id
  SM_TONE = 19,         // Listening Sliders (tone_on + 10 tone sliders)
  SM_IDLE_SCREEN = 20,
  SM_CHOICE = 21        // generic choice page over launch.arg hui_setting_id
};

// Row end elements.
enum { END_NONE = 0, END_ARROW, END_SWITCH, END_CHECK, END_GO, END_NET };

static const char *const kBarNames[3] = {"sign_wifi_1", "sign_wifi_2", "sign_wifi_3"};

struct RowSpec {
  const char *title = nullptr;
  const char *sub = nullptr;
  int end = END_NONE;
  bool on = false;
  bool disabled = false;
  bool selected = false;
  bool pressed = false;
  bool blue = false;
  // Return-row fade (UI3 7.3 #1): >=0 is the blue amount left (1 -> 0); -1 none.
  float sel_fade = -1.0f;
  int title_x = 20;
  int align = 0;
  int max_w = 0;
  int title_dy = 0;
  const char *lock = nullptr;
  const char *wifi = nullptr;
  // UI3 7.3 #8: inline switch knob slide (0..1 knob position, target state).
  bool sw_anim = false;
  bool sw_on = false;
  float sw_t = 0.0f;
  char sub_buf[192] = {0};
  void set_sub(const char *v) {
    copy_str(sub_buf, sizeof(sub_buf), v);
    sub = sub_buf;
  }
};

// Cached row snapshot. Built in update()/enter() from hui_*/app snapshots;
// draw() only copies these fields and draws the rows that touch the band.
enum { RF_ON = 1u << 0, RF_DIS = 1u << 1, RF_SEL = 1u << 2, RF_BLUE = 1u << 3,
       RF_LOCK = 1u << 4 };

struct RowSnap {
  char title[128];
  char sub[192];
  int16_t title_x;
  int16_t max_w;
  int16_t title_dy;
  int8_t align;
  uint8_t end;
  uint8_t flags;
  uint8_t bars;          // 0 none, 1..3 Wi-Fi signal bars
};

// Per-page view snapshot (single UI thread; one entry per stack slot).
struct ViewSnap {
  RowSnap rows[15];
  uint8_t rows_n;
  int list_n;              // device / network count for Bluetooth / Wi-Fi
  int meter_fillw;         // Library / Storage meter width
  uint32_t flags;
  int8_t foot_lines;
  int8_t eq_drag_band;
  int32_t sl_min, sl_max, sl_step, sl_val;
  uint16_t avail_mask;
  int16_t eq_vals[10];
  char l1[160];
  char l2[96];
  char head[64];
  char valtxt[24];
  char pre[32];
  char busy[16];
  // Time wheel snapshot (built in refresh_time; draw formats nothing).
  int8_t tw_24h;
  int8_t tw_active;
  int16_t tw_base[6];
  float tw_p[6];
  char tw_labels[6][5][16];
};

enum {
  VF_UNAVAIL = 1u << 0,
  VF_DIS = 1u << 1,
  VF_STORAGE_ONLY = 1u << 2,
  VF_SYNTHETIC = 1u << 3,
  VF_EJECT_OK = 1u << 4,
  VF_SCAN_RUNNING = 1u << 5,
  VF_EQ_DIS = 1u << 6,
  VF_EQ_ON = 1u << 7,
  VF_EQ_DRAG = 1u << 8,
  VF_EQ_SHOW_PRE = 1u << 9,
  VF_SL_OK = 1u << 10,
  VF_SL_DIS = 1u << 11,
  VF_CF_USB = 1u << 12,
  VF_CF_WHOLE_DIS = 1u << 13,
  VF_BT_DETAIL = 1u << 14,
  VF_BT_AVAIL = 1u << 15,
  VF_ABOUT_AVAIL = 1u << 16,
  VF_ABOUT_SYN = 1u << 17,
  VF_WIFI_AVAIL = 1u << 18,
  VF_DIAG_AVAIL = 1u << 19,
  VF_BT_ON = 1u << 20,
  VF_BT_SCAN = 1u << 21,
  VF_WIFI_ON = 1u << 22,
  VF_WIFI_SCAN = 1u << 23
};

// Per-page private state (fits UI2Page::priv = 1024 bytes).
struct SState {
  float scroll = 0.0f;
  float max_scroll = 0.0f;
  float touch_y0 = 0.0f;
  float last_y = 0.0f;
  bool drag_scroll = false;
  int pressed_row = -1;
  int pressed_item = -1;
  uint32_t press_ms = 0;
  bool long_fired = false;

  // Return-row blue fade (UI3 7.3 #1). ret_row is recorded only when a row tap
  // pushes a child page; when this page is top again the blue fades out over
  // 300 ms (quad-out) and then stops dirtying.
  int ret_row = -1;
  int fade_row = -1;
  float fade_t = 0.0f;
  bool fade_active = false;

  // Inline switch knob slide (UI3 7.3 #8): 8 frames (~130 ms) after a toggle.
  // sw_frame is -1 at rest, 0..8 while sliding toward sw_on.
  char sw_key[32] = {0};
  bool sw_on = false;
  int8_t sw_frame = -1;

  // Horizontal slider / brightness slider.
  Ui2SliderDrag sdrag{};
  bool slider_held = false;
  float preview = -1.0f;      // preview fraction while dragging / pending
  int preview_val = 0;
  uint32_t last_slider_tap_ms = 0;

  // Equalizer band drag.
  int eq_band = -1;
  bool eq_finger = false;
  uint32_t eq_tap_ms = 0;
  int eq_tap_band = -1;
  int pressed_extra = -1;

  // Choice-confirm templates (USB Mode, Gain).
  int sel = 0;
  int pressed_btn = -1;

  // Local volume-limit confirmation dialog.
  int pending_val = -1;
  int modal_arm = -1;

  // Bluetooth scan / Wi-Fi scan.
  bool scanning = false;
  uint32_t scan_start_ms = 0;

  // Wi-Fi password keyboard (round 11): network SSID is the page title while
  // open; the previous title is restored when the keyboard closes/leaves.
  bool wifi_kb_active = false;
  char wifi_kb_prev_title[64] = {0};

  // Fixed 3-row Bluetooth / Wi-Fi list viewport (round 12): first visible row
  // and inner drag state.
  int list_top = 0;
  bool list_drag_candidate = false;
  bool list_drag_active = false;
  bool list_moved = false;
  float list_y0 = 0.0f;
  int list_top0 = 0;

  // Periodic list refresh.
  uint32_t refresh_ms = 0;

  // Diagnostics drawn-state signatures (keys + LED live changes).
  uint32_t keys_sig = 0;
  uint32_t led_sig = 0;
  bool sig_init = false;

  // Date & time wheel page (UI2_SCR_TIME).
  bool time_init = false;
  int time_hour = 12;      // 0..23
  int time_min = 0;        // 0..59
  int time_day = 1;        // 1..31
  int time_month = 1;      // 1..12
  int time_year = 2027;    // 2000..2099
  int time_24h = 1;        // pending 24-hour mode
  int time_tz = 0;         // pending time zone (minutes from UTC)
  int time_col = -1;       // logical wheel column being dragged (0..5)
  float time_p0 = 0.0f;    // column index at finger down
  float time_p = 0.0f;     // continuous column position while dragging
};

SState g_states[UI2_MAX_DEPTH + 2];
ViewSnap g_snaps[UI2_MAX_DEPTH + 2];
ViewSnap g_snap_tmp;

int page_slot(Ui2Page &p) {
  Ui2App &a = ui2_app();
  int idx = (int)(&p - &a.pages[0]);
  if (idx < 0 || idx > UI2_MAX_DEPTH) idx = 0;
  return idx;
}

SState &state_of(Ui2Page &p) { return g_states[page_slot(p)]; }
ViewSnap &snap_of(Ui2Page &p) { return g_snaps[page_slot(p)]; }
const SState &cstate_of(const Ui2Page &p) {
  Ui2App &a = ui2_app();
  int idx = (int)(&p - &a.pages[0]);
  if (idx < 0 || idx > UI2_MAX_DEPTH) idx = 0;
  return g_states[idx];
}

const float kReturnFadeSec = 0.300f;

// UI3 7.3 #1 / NANO7 9.4: blue amount left, quad-out over 300 ms (1 -> 0).
float return_fade_amount(const SState &st) {
  float u = st.fade_t / kReturnFadeSec;
  if (u < 0.0f) u = 0.0f;
  if (u > 1.0f) u = 1.0f;
  const float inv = 1.0f - u;
  return inv * inv;
}

void row_init(RowSnap &r, const char *title) {
  r.title[0] = 0;
  if (title) copy_str(r.title, sizeof(r.title), title);
  r.sub[0] = 0;
  r.title_x = 20;
  r.max_w = 0;
  r.title_dy = 0;
  r.align = 0;
  r.end = END_NONE;
  r.flags = 0;
  r.bars = 0;
}
void row_sub(RowSnap &r, const char *sub) { copy_str(r.sub, sizeof(r.sub), sub ? sub : ""); }
void row_flag(RowSnap &r, uint8_t f, bool on) {
  if (on) r.flags |= f;
  else r.flags &= (uint8_t)~f;
}

void row_to_spec(const RowSnap &c, RowSpec &r, bool pressed, const SState *st = nullptr,
                 int row = -1) {
  r.title = c.title[0] ? c.title : nullptr;
  r.sub = c.sub[0] ? c.sub : nullptr;
  r.end = c.end;
  r.on = (c.flags & RF_ON) != 0;
  r.disabled = (c.flags & RF_DIS) != 0;
  r.selected = (c.flags & RF_SEL) != 0;
  r.pressed = pressed && ui2_press_shown();
  r.blue = (c.flags & RF_BLUE) != 0;
  r.sel_fade = (st && row >= 0 && st->fade_active && st->fade_row == row)
                   ? return_fade_amount(*st)
                   : -1.0f;
  r.title_x = c.title_x;
  r.align = c.align;
  r.max_w = c.max_w;
  r.title_dy = c.title_dy;
  r.lock = (c.flags & RF_LOCK) ? "sign_lock" : nullptr;
  r.wifi = c.bars ? kBarNames[c.bars - 1] : nullptr;
}

// Advance the return-row fade for a page that is top. The first top frame holds
// full blue (the row's words are already normal styles); the next frames fade
// quad-out over 300 ms. A new finger down stops the fade at once. Only frames
// whose blue changed mark the app dirty, so idle is clean after 300 ms.
void return_fade_update(Ui2App &app, SState &st, const HaloFinger &f, float dt) {
  if (st.ret_row >= 0) {
    const int row = st.ret_row;
    st.ret_row = -1;
    st.fade_active = false;
    st.fade_row = -1;
    st.fade_t = 0.0f;
    if (!f.down && !f.pressed) {
      st.fade_row = row;
      st.fade_active = true;
      ui2_app_dirty(app);
      return;  // hold full blue for this first top frame
    }
  }
  if (!st.fade_active) return;
  if (f.pressed || f.down) {
    st.fade_active = false;
    st.fade_row = -1;
    st.fade_t = 0.0f;
    ui2_app_dirty(app);
    return;
  }
  if (dt > 0.0f) {
    st.fade_t += dt;
    if (st.fade_t >= kReturnFadeSec) {
      st.fade_t = kReturnFadeSec;
      st.fade_active = false;
      st.fade_row = -1;
    }
    ui2_app_dirty(app);
  }
}

// A row tap that pushes a child page records its row for the return fade.
// Failed pushes and non-navigation actions (toggles/switches/dialogs) record
// nothing. The record is consumed only when this page is top again.
bool nav_row_push(Ui2Page &page, int row, int screen, const Ui2Launch *launch = nullptr,
                  bool animate = true) {
  const int rc = ui2_nav_push(screen, launch, animate);
  if (rc != 0) return false;
  SState &st = state_of(page);
  st.ret_row = row;
  st.fade_active = false;
  st.fade_row = -1;
  st.fade_t = 0.0f;
  return true;
}

// Bluetooth / Wi-Fi list caches (single UI thread; one page uses them at a time).
hui_bt_device g_bt[8];
int g_bt_n = 0;
uint32_t g_bt_refresh_ms = 0;
hui_wifi_net g_wifi[12];
int g_wifi_n = 0;
uint32_t g_wifi_refresh_ms = 0;
bool g_bt_was_scanning = false;
bool g_wifi_was_scanning = false;
char g_bt_detail_addr[18] = {0};
char g_bt_detail_name[64] = {0};
bool g_bt_detail_audio = true;
char g_wifi_ssid[33] = {0};

// Fixed list viewport (UI2-SPEC bluetooth / wifi): card_white 4,139 352x200,
// rows y=143/207/271 (3 visible); bottom cards stay fixed at y=342.
const int kListCardH = 200;
const int kListRowY = 143;
const int kListRowH = 64;
const int kListRows = 3;
const int kBottomCardRowY = 346;  // card top 342: BT Sound Quality / Wi-Fi AirPlay+DLNA

int list_top_for(const SState &st, int n) {
  if (n <= kListRows) return 0;
  const int max_top = n - kListRows;
  int t = st.list_top;
  if (t < 0) return 0;
  if (t > max_top) return max_top;
  return t;
}

void list_drag_update(Ui2App &app, SState &st, const HaloFinger &f, bool press_in_list, int n) {
  const int max_top = n > kListRows ? n - kListRows : 0;
  if (f.pressed && !f.owner) {
    st.list_drag_candidate = press_in_list && n > kListRows;
    st.list_y0 = f.y0;
    st.list_top0 = list_top_for(st, n);
    st.list_moved = false;
  }
  if (st.list_drag_candidate && !st.list_drag_active && f.down && f.dragging && !f.horiz &&
      !f.owner && n > kListRows) {
    if (halo_finger_claim(&st)) {
      st.list_drag_active = true;
      st.list_moved = true;
      st.pressed_row = -1;
      ui2_app_dirty(app);
    }
  }
  if (st.list_drag_active && f.down && f.owner == &st) {
    const float dy = st.list_y0 - f.y;
    const int delta = (int)lroundf(dy / (float)kListRowH);
    int nt = st.list_top0 + delta;
    if (nt < 0) nt = 0;
    if (nt > max_top) nt = max_top;
    if (nt != st.list_top) {
      st.list_top = nt;
      ui2_app_dirty(app);
    }
  }
  if (st.list_drag_active && (f.released || !f.down)) {
    st.list_drag_active = false;
    st.list_drag_candidate = false;
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  if (!f.down) st.list_drag_candidate = false;
  if (st.list_top > max_top) st.list_top = max_top;
  if (st.list_top < 0) st.list_top = 0;
}

// Local Screen Off choice (display setting, persisted; brightness uses halo_system).
int g_screen_off_choice = 2;
bool g_local_prefs_loaded = false;

const char *const kScreenOffOpts[5] = {"Never", "15 s", "30 s", "1 min", "5 min"};
const int kScreenOffMs[5] = {0, 15000, 30000, 60000, 300000};

// Read by ui3_shade.cpp, which has the same numbers and defaults.
const char *const kIdleScreenOpts[4] = {"Off", "Cover", "Clock", "Wall"};
int g_idle_screen_choice = 1;
int g_time_on_wake = 0, g_charge_clock = 0;

// UI3 4.2: the Screen Off row shows halo_system_get_idle()'s off_ms in the
// list words (known values exact; anything else readable in s / min).
void screen_off_text(uint32_t off_ms, char *out, size_t n) {
  switch (off_ms) {
    case 0: copy_str(out, n, "Never"); return;
    case 15000: copy_str(out, n, "15 s"); return;
    case 30000: copy_str(out, n, "30 s"); return;
    case 60000: copy_str(out, n, "1 min"); return;
    case 300000: copy_str(out, n, "5 min"); return;
    default: break;
  }
  if (off_ms < 60000)
    snprintf(out, n, "%u s", (unsigned)((off_ms + 500u) / 1000u));
  else if (off_ms % 60000u == 0)
    snprintf(out, n, "%u min", (unsigned)(off_ms / 60000u));
  else
    snprintf(out, n, "%u min %u s", (unsigned)(off_ms / 60000u),
             (unsigned)((off_ms % 60000u) / 1000u));
}

void load_local_prefs() {
  if (g_local_prefs_loaded) return;
  g_local_prefs_loaded = true;
  int32_t v = 0;
  if (halo_prefs_get_i32("display/screen_off_choice", &v)) g_screen_off_choice = iclamp((int)v, 0, 4);
  if (halo_prefs_get_i32("display/idle_screen", &v) && v >= 0 && v < 4) g_idle_screen_choice = (int)v;
  if (halo_prefs_get_i32("display/time_on_wake", &v)) g_time_on_wake = v == 1;
  if (halo_prefs_get_i32("display/charge_clock", &v)) g_charge_clock = v == 1;
}

// ---------------------------------------------------------------------------
// Scroll / press helpers
// ---------------------------------------------------------------------------
int sscroll_of(float v) { return (int)lroundf(v); }

void scroll_press(SState &st, const HaloFinger &f) {
  if (f.pressed && !f.owner) {
    st.touch_y0 = f.y0;
    st.last_y = f.y0;
    st.drag_scroll = false;
  }
}

// The same physics as the lists: follows the finger, glides on, gives way and springs back at the ends. One page is in
// front at a time, so one set of it serves all; it starts afresh when the page or its place was changed by something else.
HaloList g_glide;
const SState *g_glide_of;
float g_dt = 1.0f / 60.0f;

bool scroll_move(SState &st, HaloFinger &f, float max_scroll) {
  const float total = 480.0f + max_scroll;
  if (g_glide_of != &st || g_glide.total != total || g_glide.scroll != -st.scroll) {
    if (st.scroll > max_scroll) st.scroll = max_scroll;
    halo_list_init(g_glide, &total, 1, 0.0f, 480.0f);
    g_glide.scroll = g_glide.last = -st.scroll;
    g_glide_of = &st;
  }
  if (st.touch_y0 >= 44.0f) ui2_list_catch(g_glide);
  halo_list_update(g_glide, g_dt, max_scroll > 0.0f && st.touch_y0 >= 44.0f);
  st.drag_scroll = f.down && f.owner == &g_glide;
  const bool moved = sscroll_of(-g_glide.scroll) != sscroll_of(st.scroll);
  st.scroll = -g_glide.scroll;
  return moved;
}

int sscroll(const SState &st) { return sscroll_of(st.scroll); }

// Row index of a card group at scrolled row y (groups use row_y - scroll + i*64).

inline int band_y0() { return hb.y < 0 ? 0 : hb.y; }
inline int band_y1() {
  const int b = hb.y + hb.rows - 1;
  return b > HALO_H - 1 ? HALO_H - 1 : b;
}
bool band_touches(int y, int h) {
  if (h <= 0) return false;
  const int y0 = band_y0();
  const int y1 = band_y1();
  return !(y + h - 1 < y0 || y > y1);
}
// Conservative vertical box for a text baseline (rows are clipped by Halo anyway).
bool band_text(int baseline, int up = 28, int down = 10) {
  return band_touches(baseline - up, up + down);
}
void page_stripes_bg() {
  if (band_touches(UI2_BAR_H, HALO_H - UI2_BAR_H)) ui2_page_stripes();
}
void page_cloth_bg() {
  if (band_touches(UI2_BAR_H, HALO_H - UI2_BAR_H)) ui2_page_cloth();
}

void draw_switch_at(int x, int y, bool on, bool disabled) {
  if (!band_touches(y, UI2_SWITCH_H)) return;
  if (disabled) {
    ui2_pic_draw_name_a("switch_off", x, y, 128);
    ui2_text_style_a(UI2_TS_SWITCH_OFF, "OFF", x + 41, y + 22, 1, 40, 0.5f);
  } else {
    ui2_switch_draw(x, y, on, true);
  }
}

int end_max_w(int end, int override_w) {
  if (override_w > 0) return override_w;
  switch (end) {
    case END_ARROW: return 298;
    case END_SWITCH: return 248;
    case END_CHECK: return 292;
    case END_GO: return 280;
    case END_NET: return 232;
    default: return 320;
  }
}

void draw_row_content(int yy, const RowSpec &r) {
  const bool has_sub = r.sub && r.sub[0];
  const int max_w = end_max_w(r.end, r.max_w);
  const int ty = yy + (r.title_dy ? r.title_dy : (has_sub ? 27 : 39));
  const bool pressed = r.pressed && !r.disabled;
  const bool ret_fade = r.sel_fade >= 0.0f && !r.disabled;
  // the same shape as the pressed row: it stays inside the card
  if (ret_fade && band_touches(yy - 4, 72)) ui2_nine_a("card_selected", 4, yy - 4, 352, 72, (int)lroundf(r.sel_fade * 255.0f));
  if (r.title && r.title[0] && band_text(ty)) {
    Ui2TextStyle ts = UI2_TS_ROW;
    if (r.disabled) ts = UI2_TS_ROW_OFF;
    else if (pressed) ts = UI2_TS_ROW_SEL;
    else if (ret_fade) ts = UI2_TS_ROW;      // words black at once
    else if (r.blue || r.selected) ts = UI2_TS_ROW_BLUE;
    ui2_text_style(ts, r.title, r.title_x, ty, r.align, max_w);
  }
  if (has_sub && band_text(yy + 50)) {
    const int sx = r.align == 1 ? 180 : 20;
    const int sa = r.align;
    if (r.disabled)
      ui2_text_style_a(UI2_TS_SUB_SETTINGS, r.sub, sx, yy + 50, sa, max_w, 0.55f);
    else if (pressed)
      ui2_text_style(UI2_TS_SUB_SEL, r.sub, sx, yy + 50, sa, max_w);
    else
      ui2_text_style(UI2_TS_SUB_SETTINGS, r.sub, sx, yy + 50, sa, max_w);
  }
  switch (r.end) {
    case END_ARROW:
      if (!r.disabled && band_touches(yy + 22, 20)) ui2_row_arrow(328, yy + 22, pressed);
      break;
    case END_SWITCH:
      if (r.disabled)
        draw_switch_at(280, yy + 14, r.on, true);
      else if (r.sw_anim)
        ui2_switch_draw_anim(280, yy + 14, r.sw_on, r.sw_t, true);
      else
        draw_switch_at(280, yy + 14, r.on, false);
      break;
    case END_CHECK:
      if (r.selected && !r.disabled && band_touches(yy + 20, 24))
        ui2_pic_draw_name("check_blue", 318, yy + 20);
      break;
    case END_GO:
      if (!r.disabled && band_touches(yy + 14, 32)) ui2_pic_draw_name("go_blue", 308, yy + 14);
      break;
    case END_NET:
      if (r.lock && r.lock[0] && band_touches(yy + 20, 32)) ui2_pic_draw_name(r.lock, 282, yy + 20);
      if (r.wifi && r.wifi[0] && band_touches(yy + 20, 32)) ui2_pic_draw_name(r.wifi, 314, yy + 20);
      break;
    default:
      break;
  }
}

void draw_disabled_btn(Ui2ButtonKind kind, int x, int y, int w, int h, const char *label) {
  if (!band_touches(y, h)) return;
  ui2_nine_a(ui2_button_sprite(kind, false), x, y, w, h, 120);
  ui2_text_style_a(UI2_TS_BUTTON, label, x + w / 2, y + (h - 2) / 2 + 6, 1, w - 12, 0.55f);
}

void draw_btn(Ui2ButtonKind kind, int x, int y, int w, int h, const char *label, bool pressed,
              bool enabled) {
  if (!band_touches(y, h)) return;
  if (enabled)
    ui2_button_draw(kind, x, y, w, label, pressed, h, -1);
  else
    draw_disabled_btn(kind, x, y, w, h, label);
}

void draw_tool(Ui2ToolKind kind, int x, int y, int w, int h, const char *label, bool pressed,
               bool enabled) {
  if (!band_touches(y, h)) return;
  if (enabled) {
    ui2_tool_button_draw(kind, x, y, w, label, pressed, h, -1);
  } else {
    ui2_nine_a(ui2_tool_sprite(kind, false), x, y, w, h, 120);
    ui2_text_style_a(UI2_TS_BUTTON, label, x + w / 2, y + (h - 2) / 2 + 6, 1, w - 12, 0.55f);
  }
}

void draw_foot(const char *l1, const char *l2, int base) {
  if (l1 && l1[0] && band_text(base)) ui2_text_style(UI2_TS_NOTE, l1, 180, base, 1, 328);
  if (l2 && l2[0] && band_text(base + 19)) ui2_text_style(UI2_TS_NOTE, l2, 180, base + 19, 1, 328);
}

int wrap_note(const char *txt, char *l1, size_t n1, char *l2, size_t n2) {
  l1[0] = l2[0] = 0;
  if (!txt || !txt[0]) return 0;
  const HaloFont *f = ui2_font("reg16");
  if (!f) {
    copy_str(l1, n1, txt);
    return l2[0] ? 2 : 1;
  }
  ui2_wrap_text(*f, txt, 328.0f, l1, n1, l2, n2);
  return l2[0] ? 2 : 1;
}

// ---------------------------------------------------------------------------
// UI3 4.1: one group-list model and engine for settings pages.
// A page declares its cards and row keys once in build_page_model(); drawing
// (group_list_draw) and hit-testing (group_list_hit) both run from that same
// model, so moving a row is one line of layout text.
// ---------------------------------------------------------------------------
enum { SET_MODEL_MAX_ROWS = 16, SET_MODEL_MAX_CARDS = 6, SET_KEY_MAX = 32 };

struct ModelRow {
  char key[SET_KEY_MAX];
  int16_t snap;  // ViewSnap.rows index (-1 none)
  int16_t id;    // page action id (-1 none)
  int16_t y;     // unscrolled row top
  int16_t card;
  int16_t idx;
};

struct ModelCard {
  const char *head = nullptr;
  const char *foot1 = nullptr;
  const char *foot2 = nullptr;
  int16_t y = 0;
  int16_t n = 0;
  int16_t row0 = 0;
  int16_t head_y = -1;
  int16_t foot_y = -1;
  int16_t foot_lines = 0;
  int16_t fixed_h = 0;
};

struct PageModel {
  ModelRow rows[SET_MODEL_MAX_ROWS];
  ModelCard cards[SET_MODEL_MAX_CARDS];
  int nrows = 0;
  int ncards = 0;
  int bottom = 0;
  int trailing_y = 0;
};

void build_page_model(const Ui2Page &page, const ViewSnap &v, const SState &st, PageModel &m);

int model_card(PageModel &m, int y, const char *head = nullptr, int head_y = -1, int fixed_h = 0) {
  if (m.ncards >= SET_MODEL_MAX_CARDS) return SET_MODEL_MAX_CARDS - 1;
  ModelCard &c = m.cards[m.ncards];
  c = ModelCard{};
  c.y = (int16_t)y;
  c.head = head;
  c.head_y = (int16_t)head_y;
  c.fixed_h = (int16_t)fixed_h;
  c.row0 = (int16_t)m.nrows;
  return m.ncards++;
}

ModelRow *model_row(PageModel &m, int ci, const char *key, int snap, int id) {
  if (ci < 0 || ci >= m.ncards || m.nrows >= SET_MODEL_MAX_ROWS) return nullptr;
  ModelCard &c = m.cards[ci];
  ModelRow &r = m.rows[m.nrows];
  r = ModelRow{};
  copy_str(r.key, sizeof(r.key), key ? key : "");
  r.snap = (int16_t)snap;
  r.id = (int16_t)id;
  r.y = (int16_t)(c.y + c.n * 64);
  r.card = (int16_t)ci;
  r.idx = c.n;
  c.n++;
  return &m.rows[m.nrows++];
}

void model_card_foot(ModelCard &c, int lines, const char *f1, const char *f2) {
  if (lines < 0) lines = 0;
  if (lines > 2) lines = 2;
  c.foot_lines = (int16_t)lines;
  if (lines > 0) {
    c.foot_y = (int16_t)(c.y + c.n * 64 + 4 + 28);
    c.foot1 = f1;
    c.foot2 = lines > 1 ? f2 : nullptr;
  }
}

void setting_row_key(char *out, size_t n, const char *base, int idx) {
  snprintf(out, n, "%s/%d", base, idx);
}
void setting_row_key_suffix(char *out, size_t n, const char *base, const char *suffix) {
  snprintf(out, n, "%s/%s", base, suffix);
}

const char *setting_key_name(uint8_t id) {
  switch (id) {
    case HUI_SET_EQ_ON: return "eq_on";
    case HUI_SET_EQ_PRESET: return "eq_preset";
    case HUI_SET_DSD_MODE: return "dsd_mode";
    case HUI_SET_GAIN: return "gain";
    case HUI_SET_DAC_FILTER: return "dac_filter";
    case HUI_SET_BALANCE: return "balance";
    case HUI_SET_VOLUME_MAX: return "volume_max";
    case HUI_SET_GAPLESS: return "gapless";
    case HUI_SET_REPLAYGAIN: return "replaygain";
    case HUI_SET_SHUFFLE: return "shuffle";
    case HUI_SET_REPEAT: return "repeat";
    case HUI_SET_USB_MODE: return "usb_mode";
    case HUI_SET_BT_ON: return "bt_on";
    case HUI_SET_BT_CODEC: return "bt_codec";
    case HUI_SET_WIFI_ON: return "wifi_on";
    case HUI_SET_SLEEP_TIMER: return "sleep_timer";
    case HUI_SET_LANGUAGE: return "language";
    case HUI_SET_SCAN_AUTO: return "scan_auto";
    case HUI_SET_RESUME: return "resume";
    case HUI_SET_UNPLUG_PAUSE: return "unplug_pause";
    case HUI_SET_FOLDER_SKIP: return "folder_skip";
    case HUI_SET_KEYS_SCREEN_OFF: return "keys_screen_off";
    case HUI_SET_HEADSET_KEYS: return "headset_keys";
    case HUI_SET_IDLE_OFF_MIN: return "idle_off_min";
    case HUI_SET_LED: return "led";
    case HUI_SET_CLOCK_24H: return "clock_24h";
    case HUI_SET_TZ_MINUTES: return "tz_minutes";
    case HUI_SET_AIRPLAY_ON: return "airplay_on";
    case HUI_SET_DLNA_ON: return "dlna_on";
    case HUI_SET_WIDTH: return "width";
    case HUI_SET_SPEED: return "speed";
    case HUI_SET_FADE_MS: return "fade_ms";
    case HUI_SET_HEADPHONE_EQ: return "headphone_eq";
    case HUI_SET_CROSSFEED: return "crossfeed";
    case HUI_SET_DSD_GAIN: return "dsd_gain";
    case HUI_SET_TONE_ON: return "tone_on";
    case HUI_SET_TONE_0: return "tone_temperature";
    case HUI_SET_TONE_1: return "tone_deep_bass";
    case HUI_SET_TONE_2: return "tone_bass";
    case HUI_SET_TONE_3: return "tone_thickness";
    case HUI_SET_TONE_4: return "tone_vocal";
    case HUI_SET_TONE_5: return "tone_female";
    case HUI_SET_TONE_6: return "tone_sibilance_low";
    case HUI_SET_TONE_7: return "tone_sibilance_high";
    case HUI_SET_TONE_8: return "tone_impulse";
    case HUI_SET_TONE_9: return "tone_air";
    default: return "setting";
  }
}

void slug_key(char *out, size_t n, const char *prefix, const char *label) {
  if (!n) return;
  size_t p = 0;
  for (const char *q = prefix; q && *q && p + 1 < n; q++) out[p++] = *q;
  if (p + 1 < n) out[p++] = '/';
  for (const char *q = label; q && *q && p + 1 < n; q++) {
    unsigned char c = (unsigned char)*q;
    if (c >= 'A' && c <= 'Z') out[p++] = (char)(c - 'A' + 'a');
    else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[p++] = (char)c;
    else if (p > 0 && out[p - 1] != '_' && out[p - 1] != '/') out[p++] = '_';
  }
  while (p > 0 && (out[p - 1] == '_' || out[p - 1] == '/')) p--;
  out[p] = 0;
}

// ---- switch 8-frame slide (UI3 7.3 #8) ------------------------------------
void switch_anim_start(SState &st, const char *key, bool target_on) {
  copy_str(st.sw_key, sizeof(st.sw_key), key ? key : "");
  st.sw_on = target_on;
  st.sw_frame = 0;
}
void switch_anim_update(Ui2App &app, SState &st, float dt) {
  if (st.sw_frame < 0) return;
  if (dt <= 0.0f) return;
  if (st.sw_frame >= 8) {
    st.sw_frame = -1;  // frame 8 already drew the exact rest picture; no dirty
    return;
  }
  st.sw_frame++;
  ui2_app_dirty(app);
}
bool switch_anim_t(const SState &st, const char *key, bool *on, float *t) {
  if (st.sw_frame < 0 || strcmp(st.sw_key, key) != 0) return false;
  if (on) *on = st.sw_on;
  if (t) *t = st.sw_on ? (float)st.sw_frame / 8.0f : 1.0f - (float)st.sw_frame / 8.0f;
  return true;
}
void switch_anim_row(Ui2Page &page, int id, bool target_on) {
  SState &st = state_of(page);
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  for (int i = 0; i < m.nrows; i++) {
    if (m.rows[i].id == id) {
      switch_anim_start(st, m.rows[i].key, target_on);
      return;
    }
  }
}

// Footnote shown per card (centre 180, note style, max 328, one per card).
template <typename F>
void group_list_draw(const PageModel &m, int scroll, const SState &st, const F &fill) {
  for (int ci = 0; ci < m.ncards; ci++) {
    const ModelCard &mc = m.cards[ci];
    const int y = (int)mc.y - scroll;
    const int h = mc.fixed_h > 0 ? mc.fixed_h : mc.n * 64 + 8;
    const int top = y - 4;
    if (band_touches(top, h)) {
      if (mc.fixed_h > 0)
        ui2_nine("card_white", 4, y - 4, 352, mc.fixed_h);
      else
        ui2_card_draw(y, mc.n);
      for (int i = 0; i + 1 < mc.n; i++) {
        const int ly = y + i * 64;
        if (band_touches(ly + 63, 1)) ui2_card_line(ly);
      }
    }
    if (mc.head && mc.head[0] && band_text(mc.head_y - scroll))
      ui2_text_style(UI2_TS_HEAD, mc.head, 16, mc.head_y - scroll, 0, 300);
    for (int i = 0; i < mc.n; i++) {
      const int ri = mc.row0 + i;
      if (ri >= m.nrows) break;
      const ModelRow &mr = m.rows[ri];
      const int yy = (int)mr.y - scroll;
      if (!band_touches(yy, UI2_ROW_H)) continue;
      RowSpec r;
      fill(mr, r);
      if (r.end == END_SWITCH && !r.disabled && st.sw_frame >= 0 &&
          strcmp(st.sw_key, mr.key) == 0) {
        r.sw_anim = true;
        r.sw_on = st.sw_on;
        r.sw_t = st.sw_on ? (float)st.sw_frame / 8.0f : 1.0f - (float)st.sw_frame / 8.0f;
      }
      if (r.pressed && !r.disabled) ui2_card_selected_rect(4, yy - 4, 352, 72);
      draw_row_content(yy, r);
    }
    if (mc.foot_lines > 0 && mc.foot_y >= 0)
      draw_foot(mc.foot1, mc.foot2, (int)mc.foot_y - scroll);
  }
}

const ModelRow *group_list_hit(const PageModel &m, int x, int y, int scroll) {
  if (x < 8 || x >= 352) return nullptr;
  for (int i = 0; i < m.nrows; i++) {
    const int yy = (int)m.rows[i].y - scroll;
    if (y >= yy && y < yy + 64) return &m.rows[i];
  }
  return nullptr;
}

// Choice-page foot lines description.
int choice_foot_lines(uint8_t setting, const Ui2App &app, char *l1, size_t n1, char *l2, size_t n2) {
  (void)app;
  l1[0] = l2[0] = 0;
  const hui_setting_def *d = hui_get_setting_def(setting);
  if (setting == HUI_SET_DAC_FILTER) {
    copy_str(l1, n1, "Changes how the converter rounds off sharp");
    copy_str(l2, n2, "sounds. Most people hear no difference.");
    return 2;
  }
  int lines = 0;
  if (setting == HUI_SET_SLEEP_TIMER) return 0;
  if (d && d->note && d->note[0]) lines = wrap_note(d->note, l1, n1, l2, n2);
  return lines;
}

// ---------------------------------------------------------------------------
// Settings helpers
// ---------------------------------------------------------------------------
const char *eq_subtitle_text(char *out, size_t n) {
  const hui_setting_def *pd = hui_get_setting_def(HUI_SET_EQ_PRESET);
  int32_t pv = hui_setting_get(HUI_SET_EQ_PRESET);
  int16_t pb[HUI_EQ_BANDS] = {0};
  bool diff = false;
  if (pd && pv >= 0 && pv < pd->option_count && hui_eq_preset_bands((int)pv, pb) == HUI_OK) {
    for (int i = 0; i < HUI_EQ_BANDS; i++) {
      int32_t bv = hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + i));
      if (bv != HUI_VALUE_INVALID && bv != pb[i]) {
        diff = true;
        break;
      }
    }
  }
  if (diff) {
    copy_str(out, n, "Custom");
  } else if (pd && pd->options && pv >= 0 && pv < pd->option_count) {
    copy_str(out, n, pd->options[pv]);
  } else {
    copy_str(out, n, "Custom");
  }
  return out;
}

void eq_auto_preamp_text(const Ui2App &, char *out, size_t n) {
  float maxpos = 0.0f;
  for (int i = 0; i < HUI_EQ_BANDS; i++) {
    int32_t v = hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + i));
    if (v == HUI_VALUE_INVALID) v = 0;
    float db = (float)v / 10.0f;
    if (db > maxpos) maxpos = db;
  }
  float pre = -maxpos - 3.0f;
  snprintf(out, n, "Pre %.1f dB", (double)pre);
}

// Tone / EQ setting label for the EQ drag card ("125 Hz   +2.5 dB").
void eq_drag_label(int band, int32_t raw, char *out, size_t n) {
  const hui_setting_def *d = hui_get_setting_def((uint8_t)(HUI_SET_EQ_B0 + band));
  const char *label = (d && d->label) ? d->label : "";
  float db = (float)raw / 10.0f;
  if (db >= 0.0f)
    snprintf(out, n, "%s   +%.1f dB", label, (double)db);
  else
    snprintf(out, n, "%s   %.1f dB", label, (double)db);
}

bool bt_radio_on(const Ui2App &app) {
  int32_t onv = hui_setting_get(HUI_SET_BT_ON);
  if (onv != HUI_VALUE_INVALID) return onv > 0;
  return app.services.bt != HUI_LINK_OFF && app.services.bt != HUI_LINK_FAILED &&
         app.services.bt != HUI_LINK_UNAVAILABLE;
}

bool wifi_radio_on(const Ui2App &app) {
  int32_t onv = hui_setting_get(HUI_SET_WIFI_ON);
  if (onv != HUI_VALUE_INVALID) return onv > 0;
  return app.services.wifi != HUI_LINK_OFF && app.services.wifi != HUI_LINK_FAILED &&
         app.services.wifi != HUI_LINK_UNAVAILABLE;
}

int wifi_bars_for(int rssi) {
  if (rssi == 0 || rssi <= -128) return 0;  // saved, not seen in the last search
  if (rssi < -80) return 1;
  if (rssi < -65) return 2;
  return 3;
}

// Bluetooth / Wi-Fi data refresh. The radios write their list only when a search
// ends, so never read a partial list while app.services.*_scanning is set.
// Sorting (round 12, stable/deterministic, done here not in draw):
//   Bluetooth: connected, paired, others; audio before non-audio within a tier.
//   Wi-Fi: connected, saved, others; strongest RSSI first, out-of-range last.
int bt_sort_tier(const hui_bt_device &d) {
  return d.connected ? 0 : (d.paired ? 1 : 2);
}
bool bt_sorts_before(const hui_bt_device &a, const hui_bt_device &b) {
  const int ta = bt_sort_tier(a), tb = bt_sort_tier(b);
  if (ta != tb) return ta < tb;
  if (a.audio != b.audio) return a.audio != 0;
  return false;  // equal tier: keep the provider order
}
void sort_bt_list(hui_bt_device *arr, int n) {
  for (int i = 1; i < n; i++) {
    hui_bt_device cur = arr[i];
    int j = i;
    while (j > 0 && bt_sorts_before(cur, arr[j - 1])) {
      arr[j] = arr[j - 1];
      j--;
    }
    arr[j] = cur;
  }
}
int wifi_sort_tier(const hui_wifi_net &n) {
  return n.connected ? 0 : (n.saved ? 1 : 2);
}
bool wifi_rssi_valid(int rssi) { return rssi != 0 && rssi > -128; }
bool wifi_sorts_before(const hui_wifi_net &a, const hui_wifi_net &b) {
  const int ta = wifi_sort_tier(a), tb = wifi_sort_tier(b);
  if (ta != tb) return ta < tb;
  const bool va = wifi_rssi_valid(a.rssi), vb = wifi_rssi_valid(b.rssi);
  if (va != vb) return va;  // out-of-range (0 / <= -128) last within the tier
  if (va && a.rssi != b.rssi) return a.rssi > b.rssi;  // stronger first
  return false;  // equal signal: keep the provider order
}
void sort_wifi_list(hui_wifi_net *arr, int n) {
  for (int i = 1; i < n; i++) {
    hui_wifi_net cur = arr[i];
    int j = i;
    while (j > 0 && wifi_sorts_before(cur, arr[j - 1])) {
      arr[j] = arr[j - 1];
      j--;
    }
    arr[j] = cur;
  }
}

void refresh_bt_list(const Ui2App &app) {
  g_bt_refresh_ms = halo_ms();
  if (!bt_radio_on(app)) {
    g_bt_n = 0;
    return;
  }
  if (app.services.bt_scanning) return;
  g_bt_n = 0;
  if (app.caps.bt) {
    hui_bt_device tmp[8];
    int n = hui_bt_devices(tmp, 8);
    if (n > 8) n = 8;
    if (n < 0) n = 0;
    sort_bt_list(tmp, n);
    for (int i = 0; i < n; i++) g_bt[g_bt_n++] = tmp[i];
  }
}

void refresh_wifi_list(const Ui2App &app) {
  g_wifi_refresh_ms = halo_ms();
  if (!wifi_radio_on(app)) {
    g_wifi_n = 0;
    return;
  }
  if (app.services.wifi_scanning) return;
  g_wifi_n = 0;
  if (app.caps.wifi) {
    int n = hui_wifi_networks(g_wifi, 12);
    g_wifi_n = n > 0 ? (n > 12 ? 12 : n) : 0;
    sort_wifi_list(g_wifi, g_wifi_n);
  }
}

bool refresh_bt_if_changed(Ui2App &app) {
  hui_bt_device old[8];
  const int oldn = g_bt_n;
  if (oldn > 0) memcpy(old, g_bt, (size_t)oldn * sizeof(old[0]));
  refresh_bt_list(app);
  if (oldn != g_bt_n) return true;
  return g_bt_n > 0 && memcmp(old, g_bt, (size_t)g_bt_n * sizeof(old[0])) != 0;
}

bool refresh_wifi_if_changed(Ui2App &app) {
  hui_wifi_net old[12];
  const int oldn = g_wifi_n;
  if (oldn > 0) memcpy(old, g_wifi, (size_t)oldn * sizeof(old[0]));
  refresh_wifi_list(app);
  if (oldn != g_wifi_n) return true;
  return g_wifi_n > 0 && memcmp(old, g_wifi, (size_t)g_wifi_n * sizeof(old[0])) != 0;
}

const char *link_text(hui_link l) {
  switch (l) {
    case HUI_LINK_OFF: return "Off";
    case HUI_LINK_STARTING: return "Starting";
    case HUI_LINK_IDLE: return "On";
    case HUI_LINK_CONNECTING: return "Connecting";
    case HUI_LINK_CONNECTED: return "Connected";
    case HUI_LINK_FAILED: return "Failed";
    case HUI_LINK_UNAVAILABLE: return "Unavailable";
    default: return "Off";
  }
}

void bt_result_toast(Ui2App &app, int rc) {
  if (rc >= 0) return;
  if (rc == HUI_ERR_BUSY)
    ui2_toast_push(app, "Bluetooth is busy");
  else
    ui2_toast_push(app, ui2_err_label(rc));
}

const char *bt_codec_quality(const Ui2App &app, char *out, size_t n) {
  const hui_setting_def *d = hui_get_setting_def(HUI_SET_BT_CODEC);
  int32_t v = hui_setting_get(HUI_SET_BT_CODEC);
  if (app.services.bt_codec[0]) {
    snprintf(out, n, "%s", app.services.bt_codec);
    return out;
  }
  if (d && d->options && v >= 0 && v < d->option_count) {
    const char *o = d->options[v];
    if (strcmp(o, "Auto") == 0) copy_str(out, n, "Automatic");
    else if (strcmp(o, "LDAC") == 0) copy_str(out, n, "LDAC, best quality");
    else copy_str(out, n, o);
    return out;
  }
  copy_str(out, n, "Automatic");
  return out;
}

void wifi_kb_done(Ui2App &app, const char *text) {
  const int rc = hui_wifi_connect(g_wifi_ssid, text ? text : "");
  ui2_refresh_services(app);
  if (rc < 0)
    ui2_toast_push(app, ui2_err_label(rc));
  else
    ui2_toast_push(app, "Connecting");
  refresh_wifi_list(app);
  ui2_app_dirty(app);
}

// Wi-Fi password keyboard (round 11). The top bar shows the network name while
// the keyboard is open; the field uses a lock instead of the search magnifier,
// and the white area above the keys shows the exact SSID plus a short hint.
void wifi_kb_open_password(Ui2App &app, Ui2Page &page, const char *ssid) {
  SState &st = state_of(page);
  char name[33];
  copy_str(name, sizeof(name), (ssid && ssid[0]) ? ssid : "Wi-Fi");
  copy_str(g_wifi_ssid, sizeof(g_wifi_ssid), name);
  copy_str(st.wifi_kb_prev_title, sizeof(st.wifi_kb_prev_title), page.title);
  copy_str(page.title, sizeof(page.title), name);
  ui2_keyboard_open(app, "Password", "", 32, wifi_kb_done);
  st.wifi_kb_active = true;
  ui2_keyboard_set_icon(app, "sign_lock");
  ui2_keyboard_set_heading(app, name, "Enter the Wi-Fi password");
  ui2_app_dirty(app);
}

void wifi_kb_restore(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  if (!st.wifi_kb_active) return;
  st.wifi_kb_active = false;
  st.list_top = 0;
  if (st.wifi_kb_prev_title[0])
    copy_str(page.title, sizeof(page.title), st.wifi_kb_prev_title);
  else
    copy_str(page.title, sizeof(page.title), "Wi-Fi");
  st.wifi_kb_prev_title[0] = 0;
  ui2_keyboard_set_icon(app, "");
  ui2_keyboard_set_heading(app, "", "");
  ui2_app_dirty(app);
}

void start_scan_state(Ui2App &app) {
  hui_scan(1);
  hui_get_scan_status(&app.scan);
  ui2_app_dirty(app);
}

void cancel_scan_state(Ui2App &app) {
  hui_scan_cancel();
  hui_get_scan_status(&app.scan);
  ui2_app_dirty(app);
}

// ---------------------------------------------------------------------------
// Settings top grouped page
// ---------------------------------------------------------------------------
void refresh_settings_top(Ui2App &app) {
  ViewSnap &v = g_snap_tmp;
  v.rows_n = 7;
  // Card 1: Bluetooth, Wi-Fi.
  {
    RowSnap &r = v.rows[0];
    row_init(r, "Bluetooth");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_BT_ON) || !app.caps.bt;
    if (dis) {
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_BT_ON, "Bluetooth unavailable"));
      r.flags |= RF_DIS;
    } else {
      int32_t on = hui_setting_get(HUI_SET_BT_ON);
      if (app.services.bt == HUI_LINK_CONNECTED && app.services.bt_name[0])
        row_sub(r, app.services.bt_name);
      else if (app.services.bt == HUI_LINK_IDLE)
        row_sub(r, "Not Connected");
      else if (app.services.bt == HUI_LINK_CONNECTED ||
               app.services.bt == HUI_LINK_CONNECTING || app.services.bt == HUI_LINK_STARTING ||
               app.services.bt == HUI_LINK_FAILED)
        row_sub(r, link_text(app.services.bt));
      else if (on > 0)
        row_sub(r, "On");
      else
        row_sub(r, "Off");
    }
  }
  {
    RowSnap &r = v.rows[1];
    row_init(r, "Wi-Fi");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_WIFI_ON) || !app.caps.wifi;
    if (dis) {
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_WIFI_ON, "Wi-Fi unavailable"));
      r.flags |= RF_DIS;
    } else {
      int32_t on = hui_setting_get(HUI_SET_WIFI_ON);
      if (app.services.wifi == HUI_LINK_CONNECTED && app.services.wifi_ssid[0])
        row_sub(r, app.services.wifi_ssid);
      else if (app.services.wifi == HUI_LINK_IDLE)
        row_sub(r, "Not Connected");
      else if (app.services.wifi == HUI_LINK_CONNECTED ||
               app.services.wifi == HUI_LINK_CONNECTING || app.services.wifi == HUI_LINK_STARTING ||
               app.services.wifi == HUI_LINK_FAILED)
        row_sub(r, link_text(app.services.wifi));
      else if (on > 0)
        row_sub(r, "On");
      else
        row_sub(r, "Off");
    }
  }
  // Card 2: Sound, Screen and Sleep, Library, General.
  static const char *const titles[4] = {"Sound", "Screen and Sleep", "Library", "General"};
  for (int i = 0; i < 4; i++) {
    RowSnap &r = v.rows[2 + i];
    row_init(r, titles[i]);
    r.end = END_ARROW;
    if (i == 2) {
      hui_scan_status sc = app.scan;
      hui_storage_info si;
      memset(&si, 0, sizeof(si));
      if (app.caps.storage_info) hui_get_storage(&si);
      char freebuf[32];
      if (si.sd_present && si.sd_size > 0)
        ui2_fmt_bytes(freebuf, sizeof(freebuf), si.sd_free);
      else
        copy_str(freebuf, sizeof(freebuf), "0 B");
      char sub[96];
      snprintf(sub, sizeof(sub), "%u songs, %s free", (unsigned)sc.tracks, freebuf);
      row_sub(r, sub);
    }
  }
  // Card 3: Switch Off (single row; one-line baseline +40, two lines +27/+50).
  {
    RowSnap &r = v.rows[6];
    row_init(r, "Switch Off");
    r.title_x = 180;
    r.align = 1;
    r.max_w = 348;
  }
}

void draw_settings_top(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
    if (mr.snap == 6 && app.power_err_rc != 0) {
      r.disabled = true;
      r.sub = "Unavailable";
    }
  });
}

void update_settings_top(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  const bool moved = scroll_move(st, f, st.max_scroll);
  if (moved) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }

  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      const int row = st.pressed_row;
      st.pressed_row = -1;
      if (row == 0) {
        if (!ui2_setting_force_disabled(app, HUI_SET_BT_ON) && app.caps.bt) {
          Ui2Launch l;
          l.title[0] = 0;
          nav_row_push(page, row, UI2_SCR_BT, &l, true);
        }
      } else if (row == 1) {
        if (!ui2_setting_force_disabled(app, HUI_SET_WIFI_ON) && app.caps.wifi) {
          Ui2Launch l;
          l.title[0] = 0;
          nav_row_push(page, row, UI2_SCR_WIFI, &l, true);
        }
      } else if (row >= 2 && row <= 5) {
        Ui2Launch l;
        if (row == 2) {
          l.mode = SM_SOUND;
          copy_str(l.title, sizeof(l.title), "Sound");
        } else if (row == 3) {
          l.mode = SM_SCREEN_SLEEP;
          copy_str(l.title, sizeof(l.title), "Screen and Sleep");
        } else if (row == 4) {
          l.mode = SM_LIBRARY;
          copy_str(l.title, sizeof(l.title), "Library");
        } else {
          l.mode = SM_GENERAL;
          copy_str(l.title, sizeof(l.title), "General");
        }
        nav_row_push(page, row, UI2_SCR_SETTINGS, &l, true);
      } else if (row == 6) {
        if (app.power_err_rc == 0) ui2_confirm_open(app, UI2_CONFIRM_POWER_OFF);
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) {
      st.pressed_row = -1;
    }
  }
}

// ---------------------------------------------------------------------------
// Sound subpage
// ---------------------------------------------------------------------------
enum {
  ACT_NONE = 0,
  ACT_EQ, ACT_FILTER, ACT_GAIN, ACT_VOLMAX, ACT_BALANCE, ACT_GAPLESS,
  ACT_REPLAYGAIN, ACT_DSD, ACT_SCAN, ACT_EJECT, ACT_SCREENOFF, ACT_PLAYEROFF,
  ACT_SLEEP, ACT_USB, ACT_LANGUAGE, ACT_ABOUT, ACT_DIAG, ACT_RESET, ACT_RESTART,
  ACT_BT_SCAN, ACT_BT_CONNECT, ACT_BT_DETAIL, ACT_BT_FORGET, ACT_BT_CODEC,
  ACT_WIFI_TOGGLE, ACT_WIFI_SCAN, ACT_WIFI_NET, ACT_WIFI_FORGET,
  ACT_SCREENOFF_CHOICE, ACT_PLAYEROFF_CHOICE,
  ACT_WIDTH, ACT_TONE, ACT_SPEED, ACT_FADE, ACT_CHOICE
};

void fade_value_text(int v, char *out, size_t n) {
  if (v <= 0)
    copy_str(out, n, "Off");
  else
    snprintf(out, n, "%d ms", v);
}

// The last card of the Sound page: three choices.
const uint8_t kSoundChoice[3] = {HUI_SET_HEADPHONE_EQ, HUI_SET_CROSSFEED, HUI_SET_DSD_GAIN};

void refresh_sound(Ui2App &app) {
  ViewSnap &v = g_snap_tmp;
  v.rows_n = 15;
  char sub[96];
  // 0 Equalizer
  {
    RowSnap &r = v.rows[0];
    row_init(r, "Equalizer");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_EQ_ON);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_EQ_ON, "Unavailable"));
    } else {
      int32_t on = hui_setting_get(HUI_SET_EQ_ON);
      if (on == 0) row_sub(r, "Off");
      else {
        eq_subtitle_text(sub, sizeof(sub));
        row_sub(r, sub);
      }
    }
  }
  // 1 Digital Filter
  {
    RowSnap &r = v.rows[1];
    row_init(r, "Digital Filter");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_DAC_FILTER);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_DAC_FILTER, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_DAC_FILTER, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  // 2 Gain
  {
    RowSnap &r = v.rows[2];
    row_init(r, "Gain");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_GAIN);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_GAIN, "Unavailable"));
    } else {
      int32_t gv = hui_setting_get(HUI_SET_GAIN);
      const hui_setting_def *d = hui_get_setting_def(HUI_SET_GAIN);
      if (d && d->options && gv >= 0 && gv < d->option_count) {
        const char *o = d->options[gv];
        copy_str(sub, sizeof(sub), strncmp(o, "Low", 3) == 0 ? "Low" : o);
      } else {
        copy_str(sub, sizeof(sub), "Low");
      }
      row_sub(r, sub);
    }
  }
  // 3 Volume Limit
  {
    RowSnap &r = v.rows[3];
    row_init(r, "Volume Limit");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_VOLUME_MAX);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_VOLUME_MAX, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_VOLUME_MAX, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  // 4 Balance
  {
    RowSnap &r = v.rows[4];
    row_init(r, "Balance");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_BALANCE);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_BALANCE, "Unavailable"));
    } else {
      int32_t bv = hui_setting_get(HUI_SET_BALANCE);
      if (bv == HUI_VALUE_INVALID) bv = 0;
      if (bv == 0)
        copy_str(sub, sizeof(sub), "Middle");
      else
        snprintf(sub, sizeof(sub), "%s %d dB", bv < 0 ? "Left" : "Right", (int)(bv < 0 ? -bv : bv));
      row_sub(r, sub);
    }
  }
  // 5 Gapless
  {
    RowSnap &r = v.rows[5];
    row_init(r, "Gapless");
    r.end = END_SWITCH;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_GAPLESS);
    row_flag(r, RF_DIS, dis);
    row_flag(r, RF_ON, !dis && hui_setting_get(HUI_SET_GAPLESS) > 0);
  }
  // 6 Replay Gain: one line with no second line (+40), two lines when unavailable (+27/+50).
  {
    RowSnap &r = v.rows[6];
    row_init(r, "Replay Gain");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_REPLAYGAIN);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_REPLAYGAIN, "Unavailable"));
    }
  }
  // 7 DSD Mode
  {
    RowSnap &r = v.rows[7];
    row_init(r, "DSD Mode");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_DSD_MODE);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_DSD_MODE, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_DSD_MODE, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  // 8 Stereo Width (slider 0..200 %)
  {
    RowSnap &r = v.rows[8];
    row_init(r, "Stereo Width");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_WIDTH);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_WIDTH, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_WIDTH, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  // 9 Listening Sliders (tone_on switch + 10 tone sliders page)
  {
    RowSnap &r = v.rows[9];
    row_init(r, "Listening Sliders");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_TONE_ON);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_TONE_ON, "Unavailable"));
    } else {
      int32_t tv = hui_setting_get(HUI_SET_TONE_ON);
      row_sub(r, tv > 0 ? "On" : "Off");
    }
  }
  // 10 Speed (slider 50..200 %)
  {
    RowSnap &r = v.rows[10];
    row_init(r, "Speed");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_SPEED);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_SPEED, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_SPEED, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  // 11 Fade on Skip (slider 0..3000 ms; 0 shown as Off)
  {
    RowSnap &r = v.rows[11];
    row_init(r, "Fade on Skip");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_FADE_MS);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_FADE_MS, "Unavailable"));
    } else {
      int32_t fv = hui_setting_get(HUI_SET_FADE_MS);
      if (fv == HUI_VALUE_INVALID) fv = 0;
      fade_value_text((int)fv, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  // 12 Headphone EQ, 13 Crossfeed, 14 DSD Gain
  for (int i = 0; i < 3; i++) {
    RowSnap &r = v.rows[12 + i];
    row_init(r, hui_get_setting_def(kSoundChoice[i])->label);
    r.end = END_ARROW;
    if (ui2_setting_force_disabled(app, kSoundChoice[i])) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, kSoundChoice[i], "Unavailable"));
    } else {
      ui2_setting_value_text(app, kSoundChoice[i], sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
}

void draw_sound_page(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
}

void update_sound_page(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int i = st.pressed_row;
      st.pressed_row = -1;
      const ViewSnap &v = snap_of(page);
      bool disabled = i < 0 || i >= v.rows_n || (v.rows[i].flags & RF_DIS) != 0;
      int action = ACT_NONE;
      switch (i) {
        case 0: action = ACT_EQ; break;
        case 1: action = ACT_FILTER; break;
        case 2: action = ACT_GAIN; break;
        case 3: action = ACT_VOLMAX; break;
        case 4: action = ACT_BALANCE; break;
        case 5: action = ACT_GAPLESS; break;
        case 6: action = ACT_REPLAYGAIN; break;
        case 7: action = ACT_DSD; break;
        case 8: action = ACT_WIDTH; break;
        case 9: action = ACT_TONE; break;
        case 10: action = ACT_SPEED; break;
        case 11: action = ACT_FADE; break;
        case 12: case 13: case 14: action = ACT_CHOICE; break;
        default: break;
      }
      if (!disabled) {
        if (action == ACT_EQ) {
          nav_row_push(page, i, UI2_SCR_EQ, nullptr, true);
        } else if (action == ACT_FILTER) {
          nav_row_push(page, i, UI2_SCR_FILTER, nullptr, true);
        } else if (action == ACT_GAIN) {
          nav_row_push(page, i, UI2_SCR_GAIN, nullptr, true);
        } else if (action == ACT_VOLMAX) {
          nav_row_push(page, i, UI2_SCR_VOLUME_MAX, nullptr, true);
        } else if (action == ACT_BALANCE) {
          nav_row_push(page, i, UI2_SCR_BALANCE, nullptr, true);
        } else if (action == ACT_GAPLESS) {
          int32_t cur = hui_setting_get(HUI_SET_GAPLESS);
          if (cur == HUI_VALUE_INVALID) cur = 0;
          const int32_t nv = cur ? 0 : 1;
          ui2_apply_setting(app, HUI_SET_GAPLESS, nv);
          switch_anim_row(page, i, nv != 0);
        } else if (action == ACT_REPLAYGAIN) {
          nav_row_push(page, i, UI2_SCR_REPLAYGAIN, nullptr, true);
        } else if (action == ACT_DSD) {
          nav_row_push(page, i, UI2_SCR_DSD, nullptr, true);
        } else if (action == ACT_WIDTH) {
          Ui2Launch l;
          l.mode = SM_SLIDER;
          l.arg = HUI_SET_WIDTH;
          copy_str(l.title, sizeof(l.title), "Stereo Width");
          nav_row_push(page, i, UI2_SCR_SETTINGS, &l, true);
        } else if (action == ACT_TONE) {
          Ui2Launch l;
          l.mode = SM_TONE;
          copy_str(l.title, sizeof(l.title), "Listening Sliders");
          nav_row_push(page, i, UI2_SCR_SETTINGS, &l, true);
        } else if (action == ACT_SPEED) {
          Ui2Launch l;
          l.mode = SM_SLIDER;
          l.arg = HUI_SET_SPEED;
          copy_str(l.title, sizeof(l.title), "Speed");
          nav_row_push(page, i, UI2_SCR_SETTINGS, &l, true);
        } else if (action == ACT_FADE) {
          Ui2Launch l;
          l.mode = SM_SLIDER;
          l.arg = HUI_SET_FADE_MS;
          copy_str(l.title, sizeof(l.title), "Fade on Skip");
          nav_row_push(page, i, UI2_SCR_SETTINGS, &l, true);
        } else if (action == ACT_CHOICE) {
          Ui2Launch l;
          l.mode = SM_CHOICE;
          l.arg = kSoundChoice[i - 12];
          copy_str(l.title, sizeof(l.title), hui_get_setting_def(kSoundChoice[i - 12])->label);
          nav_row_push(page, i, UI2_SCR_SETTINGS, &l, true);
        }
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_row = -1;
  }
}

// ---------------------------------------------------------------------------
// Screen and Sleep subpage
// ---------------------------------------------------------------------------
void draw_brightness_card(const Ui2App &app, int s) {
  if (!band_touches(69 - s, 72)) return;
  ui2_nine("card_white", 4, 69 - s, 352, 72);
  if (band_touches(89 - s, 32)) {
    ui2_pic_draw_name("sign_sun_small", 16, 89 - s);
    ui2_pic_draw_name("sign_sun_big", 312, 89 - s);
  }
  if (band_touches(87 - s, 38)) {
    Ui2Slider sl = ui2_slider_page();
    sl.y -= s;
    float v = (float)iclamp(app.brightness, 0, 100) / 100.0f;
    ui2_slider_draw(sl, v);
  }
}


void player_off_value_text(const Ui2App &app, char *out, size_t n) {
  if (!hui_get_setting_def(HUI_SET_IDLE_OFF_MIN) ||
      ui2_setting_force_disabled(app, HUI_SET_IDLE_OFF_MIN)) {
    copy_str(out, n, ui2_setting_disabled_note(app, HUI_SET_IDLE_OFF_MIN, "Unavailable"));
    return;
  }
  int32_t v = hui_setting_get(HUI_SET_IDLE_OFF_MIN);
  if (v == HUI_VALUE_INVALID) {
    copy_str(out, n, "Unavailable");
  } else if (v <= 0) {
    copy_str(out, n, "Off");
  } else {
    snprintf(out, n, "%d min", (int)v);
  }
}

void tz_value_text(int mins, char *out, size_t n) {
  const char sign = mins < 0 ? '-' : '+';
  const int a = mins < 0 ? -mins : mins;
  snprintf(out, n, "UTC%c%02d:%02d", sign, a / 60, a % 60);
}

void refresh_sleep(Ui2App &app) {
  ViewSnap &v = g_snap_tmp;
  v.rows_n = 9;
  {
    RowSnap &r = v.rows[8];
    row_init(r, "Wallpaper");
    r.end = END_ARROW;
    char sub[40];
    ui3_wallpage_value(sub, sizeof(sub));
    row_sub(r, sub);
  }
  {
    RowSnap &r = v.rows[0];
    row_init(r, "Screen Off");
    r.end = END_ARROW;
    uint32_t dim_ms = 0, off_ms = 0, stby_ms = 0;
    uint8_t dim_level = 0;
    halo_system_get_idle(&dim_ms, &off_ms, &stby_ms, &dim_level);
    char soff[24];
    screen_off_text(off_ms, soff, sizeof(soff));
    row_sub(r, soff);
  }
  {
    RowSnap &r = v.rows[1];
    row_init(r, "Player Off");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_IDLE_OFF_MIN);
    row_flag(r, RF_DIS, dis);
    if (dis) {
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_IDLE_OFF_MIN, "Unavailable"));
    } else {
      char sub[32];
      player_off_value_text(app, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  {
    RowSnap &r = v.rows[2];
    row_init(r, "Sleep Timer");
    r.end = END_ARROW;
    if (app.services.sleep_left_s > 0) {
      int left = app.services.sleep_left_s;
      char sub[96];
      snprintf(sub, sizeof(sub), "%d:%02d left", left / 60, left % 60);
      row_sub(r, sub);
    } else if (ui2_setting_force_disabled(app, HUI_SET_SLEEP_TIMER)) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_SLEEP_TIMER, "Unavailable"));
    } else {
      char sub[96];
      ui2_setting_value_text(app, HUI_SET_SLEEP_TIMER, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  {
    RowSnap &r = v.rows[3];
    row_init(r, "Charging Light");
    r.end = END_SWITCH;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_LED);
    row_flag(r, RF_DIS, dis);
    row_flag(r, RF_ON, !dis && hui_setting_get(HUI_SET_LED) > 0);
  }
  row_init(v.rows[4], "Clock Face");
  v.rows[4].end = END_ARROW;
  row_sub(v.rows[4], ui3_clock_face_name(ui3_clock_choice() / 16));
  row_init(v.rows[5], "Time On Wake");
  v.rows[5].end = END_SWITCH;
  row_flag(v.rows[5], RF_ON, g_time_on_wake != 0);
  row_init(v.rows[6], "Idle Screen");
  v.rows[6].end = END_ARROW;
  row_sub(v.rows[6], kIdleScreenOpts[iclamp(g_idle_screen_choice, 0, 3)]);
  row_init(v.rows[7], "Clock While Charging");
  v.rows[7].end = END_SWITCH;
  row_flag(v.rows[7], RF_ON, g_charge_clock != 0);
}

void draw_screen_sleep_page(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  const int s = sscroll(st);
  if (band_text(62 - s)) ui2_text_style(UI2_TS_HEAD, "Brightness", 16, 62 - s, 0, 300);
  draw_brightness_card(app, s);
  if (band_text(166 - s)) ui2_text_style(UI2_TS_HEAD, "When nobody touches it", 16, 166 - s, 0, 300);
  PageModel m;
  build_page_model(page, v, st, m);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
}

void slider_touch_state_clear(Ui2Page &page, SState &st) {
  st.slider_held = false;
  st.preview = -1.0f;
  st.sdrag.active = 0;
  page.slider_drag = false;
  page.slider_row = -1;
}

void brightness_drag_update(Ui2App &app, Ui2Page &page, SState &st, HaloFinger &f) {
  Ui2Slider sl = ui2_slider_page();
  const float cur_frac = (float)iclamp(app.brightness, 0, 100) / 100.0f;
  if (f.pressed && !f.owner && f.y0 >= 44.0f && f.x0 >= 8.0f && f.x0 < 352.0f &&
      f.y0 + (float)sscroll(st) >= 73.0f && f.y0 + (float)sscroll(st) < 137.0f) {
    if (halo_finger_claim(&st)) {
      st.slider_held = true;
      ui2_slider_drag_begin(&st.sdrag, (int)f.x0, cur_frac);
      st.preview = cur_frac;
      page.slider_drag = true;
      page.slider_row = 0;
      page.slider_frac = cur_frac;
      ui2_app_dirty(app);
    }
  }
  if (st.slider_held && f.down && f.owner == &st) {
    float frac = ui2_slider_drag_move(&st.sdrag, sl, (int)f.x);
    int val = (int)lroundf(frac * 100.0f);
    if (val < 0) val = 0;
    if (val > 100) val = 100;
    frac = (float)val / 100.0f;
    if (st.preview != frac) {
      st.preview = frac;
      app.brightness = val;
      halo_system_brightness_set((val * 255 + 50) / 100);
      page.slider_frac = frac;
      ui2_app_dirty(app);
    }
  }
  if (st.slider_held && f.released && f.owner == &st) {
    if (st.preview >= 0.0f) {
      int val = iclamp(app.brightness, 0, 100);
      halo_prefs_put_i32("display/brightness", (val * 255 + 50) / 100);
    }
    slider_touch_state_clear(page, st);
    ui2_app_dirty(app);
  }
  if (st.slider_held && !f.down) {
    slider_touch_state_clear(page, st);
    ui2_app_dirty(app);
  }
}

void update_screen_sleep_page(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  load_local_prefs();
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);

  // Slider claims first.
  const float card_y = f.y0 + (float)sscroll(st);
  if (f.pressed && !f.owner && f.y0 >= 44.0f && card_y >= 73.0f && card_y < 137.0f) {
    brightness_drag_update(app, page, st, f);
    st.pressed_row = -1;
    return;
  }
  if (st.slider_held || (f.owner == &st && st.preview >= 0.0f)) {
    brightness_drag_update(app, page, st, f);
    return;
  }
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int row = st.pressed_row;
      st.pressed_row = -1;
      if (row == 8) {
        nav_row_push(page, row, UI2_SCR_WALLPAPER, nullptr, true);
      } else if (row == 4) {
        nav_row_push(page, row, UI2_SCR_CLOCK_FACE, nullptr, true);
      } else if (row == 5) {
        g_time_on_wake = !g_time_on_wake;
        halo_prefs_put_i32("display/time_on_wake", g_time_on_wake);
        switch_anim_row(page, row, g_time_on_wake != 0);
      } else if (row == 6) {
        Ui2Launch l;
        l.mode = SM_IDLE_SCREEN;
        copy_str(l.title, sizeof(l.title), "Idle Screen");
        nav_row_push(page, row, UI2_SCR_SETTINGS, &l, true);
      } else if (row == 7) {
        g_charge_clock = !g_charge_clock;
        halo_prefs_put_i32("display/charge_clock", g_charge_clock);
        switch_anim_row(page, row, g_charge_clock != 0);
      } else if (row == 0) {
        Ui2Launch l;
        l.mode = SM_SCREEN_OFF;
        copy_str(l.title, sizeof(l.title), "Screen Off");
        nav_row_push(page, row, UI2_SCR_SETTINGS, &l, true);
      } else if (row == 1) {
        if (!ui2_setting_force_disabled(app, HUI_SET_IDLE_OFF_MIN)) {
          Ui2Launch l;
          l.mode = SM_PLAYER_OFF;
          copy_str(l.title, sizeof(l.title), "Player Off");
          nav_row_push(page, row, UI2_SCR_SETTINGS, &l, true);
        }
      } else if (row == 2) {
        if (!ui2_setting_force_disabled(app, HUI_SET_SLEEP_TIMER))
          nav_row_push(page, row, UI2_SCR_SLEEP, nullptr, true);
      } else if (row == 3) {
        if (!ui2_setting_force_disabled(app, HUI_SET_LED)) {
          int32_t cur = hui_setting_get(HUI_SET_LED);
          if (cur == HUI_VALUE_INVALID) cur = 0;
          const int32_t nv = cur ? 0 : 1;
          ui2_apply_setting(app, HUI_SET_LED, nv);
          switch_anim_row(page, row, nv != 0);
        }
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_row = -1;
  }
}

// Local Screen Off / Player Off choice pages (SM_SCREEN_OFF / SM_PLAYER_OFF).
void refresh_local_choice(const char *const *opts, int n, int cur) {
  ViewSnap &v = g_snap_tmp;
  v.rows_n = (uint8_t)iclamp(n, 0, 15);
  for (int i = 0; i < v.rows_n; i++) {
    RowSnap &r = v.rows[i];
    row_init(r, opts[i]);
    r.end = END_CHECK;
    if (i == cur) {
      r.flags |= RF_SEL | RF_BLUE;
    }
  }
}

void draw_local_choice(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
}

void update_local_choice(Ui2App &app, Ui2Page &page, const char *const *opts, int n, int &choice) {
  (void)opts;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int i = st.pressed_row;
      st.pressed_row = -1;
      if (i >= 0 && i < n && i != choice) {
        choice = i;
        if (&choice == &g_screen_off_choice) {
          halo_prefs_put_i32("display/screen_off_choice", choice);
          uint32_t dim = 0, off = 0, stby = 0;
          uint8_t dl = 0;
          halo_system_get_idle(&dim, &off, &stby, &dl);
          off = (uint32_t)(choice >= 0 && choice < 5 ? kScreenOffMs[choice] : 0);
          dim = off && off / 2 < 15000 ? off / 2 : 15000;  // it must dim before it is dark: UI3-SPEC.md 6.2
          halo_system_set_idle(dim, off, stby, dl);
        } else if (&choice == &g_idle_screen_choice) {
          halo_prefs_put_i32("display/idle_screen", choice);
        } else {
          halo_prefs_put_i32("display/player_off_choice", choice);
        }
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_row = -1;
  }
}

// ---------------------------------------------------------------------------
// Library (Settings subpage info_page)
// ---------------------------------------------------------------------------
void refresh_library(Ui2App &app, bool storage_only) {
  ViewSnap &v = g_snap_tmp;
  if (storage_only) v.flags |= VF_STORAGE_ONLY;
  if (storage_only && !app.caps.storage_info) {
    v.flags |= VF_UNAVAIL;
    v.rows_n = 1;
    RowSnap &r = v.rows[0];
    row_init(r, "Storage");
    row_sub(r, "Unavailable on this hardware");
    r.flags |= RF_DIS;
    return;
  }
  hui_storage_info si;
  memset(&si, 0, sizeof(si));
  if (app.caps.storage_info) hui_get_storage(&si);
  const bool have_info = app.caps.storage_info != 0;
  const bool sd_ok = have_info && app.caps.card_sd && si.sd_present && si.sd_size > 0;

  // Meter width.
  if (sd_ok && si.sd_size > 0) {
    uint64_t used = (si.sd_size > si.sd_free) ? si.sd_size - si.sd_free : 0;
    int fillw = (int)lroundf(320.0f * (float)((double)used / (double)si.sd_size));
    v.meter_fillw = iclamp(fillw, 0, 320);
  }

  // rows[0] Free
  {
    RowSnap &r = v.rows[0];
    row_init(r, "Free");
    char cap[64];
    if (!have_info)
      copy_str(cap, sizeof(cap), "Unavailable");
    else if (!app.caps.card_sd)
      copy_str(cap, sizeof(cap), "Unsupported");
    else if (!si.sd_present)
      copy_str(cap, sizeof(cap), "Not inserted");
    else if (si.sd_size == 0)
      copy_str(cap, sizeof(cap), "Unavailable");
    else {
      char fa[32], fb[32];
      ui2_fmt_bytes(fa, sizeof(fa), si.sd_free);
      ui2_fmt_bytes(fb, sizeof(fb), si.sd_size);
      snprintf(cap, sizeof(cap), "%s of %s", fa, fb);
    }
    row_sub(r, cap);
    row_flag(r, RF_DIS, !sd_ok);
  }
  // rows[1] Music
  {
    RowSnap &r = v.rows[1];
    row_init(r, "Music");
    char mus[64];
    snprintf(mus, sizeof(mus), "%u songs", (unsigned)app.scan.tracks);
    row_sub(r, mus);
    row_flag(r, RF_DIS, !sd_ok);
  }
  // rows[2] Automatic Scan
  {
    RowSnap &r = v.rows[2];
    row_init(r, "Automatic Scan");
    r.end = END_SWITCH;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_SCAN_AUTO);
    row_flag(r, RF_DIS, dis);
    row_flag(r, RF_ON, !dis && hui_setting_get(HUI_SET_SCAN_AUTO) > 0);
  }
  if (!storage_only) {
    const bool eject_ok = have_info && app.caps.card_sd && si.sd_present;
    if (eject_ok) v.flags |= VF_EJECT_OK;
    char foot[160];
    if (app.scan.running) {
      v.flags |= VF_SCAN_RUNNING;
      snprintf(foot, sizeof(foot), "Scanning: %u files, %u songs", (unsigned)app.scan.files,
               (unsigned)app.scan.tracks);
    } else {
      snprintf(foot, sizeof(foot), "Last scan: %u files, %u songs", (unsigned)app.scan.files,
               (unsigned)app.scan.tracks);
    }
    copy_str(v.l1, sizeof(v.l1), foot);
    return;
  }
  // rows[3] USB disk
  {
    RowSnap &r = v.rows[3];
    row_init(r, "USB disk");
    char cap[64];
    bool ok = have_info && app.caps.card_udisk && si.udisk_present && si.udisk_size > 0;
    if (!have_info)
      copy_str(cap, sizeof(cap), "Unavailable");
    else if (!app.caps.card_udisk)
      copy_str(cap, sizeof(cap), "Unsupported");
    else if (!si.udisk_present)
      copy_str(cap, sizeof(cap), "Not inserted");
    else if (si.udisk_size == 0)
      copy_str(cap, sizeof(cap), "Unavailable");
    else {
      char a[32], b[32];
      ui2_fmt_bytes(a, sizeof(a), si.udisk_free);
      ui2_fmt_bytes(b, sizeof(b), si.udisk_size);
      snprintf(cap, sizeof(cap), "%s of %s", a, b);
    }
    row_sub(r, cap);
    row_flag(r, RF_DIS, !ok);
  }
  // rows[4] Internal storage
  {
    RowSnap &r = v.rows[4];
    row_init(r, "Internal storage");
    char cap[64];
    bool ok = have_info && si.internal_ok && si.internal_size > 0;
    if (!have_info)
      copy_str(cap, sizeof(cap), "Unavailable");
    else if (!si.internal_ok)
      copy_str(cap, sizeof(cap), "Unavailable");
    else if (si.internal_size == 0)
      copy_str(cap, sizeof(cap), "Unavailable");
    else {
      char a[32], b[32];
      ui2_fmt_bytes(a, sizeof(a), si.internal_free);
      ui2_fmt_bytes(b, sizeof(b), si.internal_size);
      snprintf(cap, sizeof(cap), "%s of %s", a, b);
    }
    row_sub(r, cap);
    row_flag(r, RF_DIS, !ok);
  }
  if (si.synthetic || !have_info) {
    if (si.synthetic) v.flags |= VF_SYNTHETIC;
    copy_str(v.l2, sizeof(v.l2), !have_info ? "Storage info unavailable" : "Preview data (fake provider)");
  }
}

void draw_library_info(Ui2App &app, Ui2Page &page, bool storage_only) {
  (void)app;
  (void)storage_only;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  const bool storage_page = (v.flags & VF_STORAGE_ONLY) != 0;
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) {
      // Memory-card meter row (first 64 px of the card): draw the bar only.
      const int yy = (int)mr.y - s;
      if (band_touches(yy + 24, 16)) {
        ui2_nine("meter", 20, yy + 24, 320, 16);
        if (v.meter_fillw > 0) ui2_nine("meter_fill", 20, yy + 24, v.meter_fillw, 16);
      }
      r.title = nullptr;
      r.sub = nullptr;
      return;
    }
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
  if (storage_page && (v.flags & VF_UNAVAIL)) return;
  if (!storage_page) {
    // Buttons Scan Now / Eject Card below the cards model.
    const int by = m.trailing_y - s;
    if (band_touches(by, 48)) {
      const bool scan_pressed = st.pressed_item == 0;
      const bool eject_pressed = st.pressed_item == 1;
      const bool eject_ok = (v.flags & VF_EJECT_OK) != 0;
      ui2_button_draw(UI2_BTN_SLATE, 8, by, 168, "Scan Now", scan_pressed, 48, -1);
      if (eject_ok)
        ui2_button_draw(UI2_BTN_SLATE, 184, by, 168, "Eject Card", eject_pressed, 48, -1);
      else
        draw_disabled_btn(UI2_BTN_SLATE, 184, by, 168, 48, "Eject Card");
    }
    if (v.l1[0] && band_text(m.trailing_y + 48 + 26 - s))
      ui2_text_style(UI2_TS_NOTE, v.l1, 180, m.trailing_y + 48 + 26 - s, 1, 328);
  }
}

void update_library_info(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  const int bottom = m.bottom;
  st.max_scroll = (float)(bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    st.pressed_item = -1;
    ui2_app_dirty(app);
  }
  if (page.screen == UI2_SCR_STORAGE) {
    if (f.released) {
      st.pressed_row = -1;
      st.pressed_item = -1;
    }
    return;
  }
  const int s = sscroll(st);
  const int by = m.trailing_y - s;
  hui_storage_info si;
  memset(&si, 0, sizeof(si));
  if (app.caps.storage_info) hui_get_storage(&si);
  const bool eject_ok = app.caps.storage_info && app.caps.card_sd && si.sd_present;
  int hit_row = -1, hit_item = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit_row = mr->id;
    if (f.y0 >= by && f.y0 < by + 60) {
      if (f.x0 >= 4 && f.x0 < 180) hit_item = 0;
      else if (f.x0 >= 180 && f.x0 < 356 && eject_ok) hit_item = 1;
    }
  }
  if (f.down && (hit_row != st.pressed_row || hit_item != st.pressed_item)) {
    st.pressed_row = hit_row;
    st.pressed_item = hit_item;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      if (st.pressed_row == 0) {
        if (!ui2_setting_force_disabled(app, HUI_SET_SCAN_AUTO)) {
          int32_t cur = hui_setting_get(HUI_SET_SCAN_AUTO);
          ui2_apply_setting(app, HUI_SET_SCAN_AUTO, cur ? 0 : 1);
        }
      } else if (st.pressed_item == 0) {
        start_scan_state(app);
        ui2_nav_push(UI2_SCR_RESCAN, nullptr, true);
      } else if (st.pressed_item == 1 && eject_ok) {
        hui_card_eject(0);
        ui2_toast_push(app, "Card ejected");
        ui2_app_dirty(app);
      }
      ui2_app_dirty(app);
    }
    st.pressed_row = -1;
    st.pressed_item = -1;
  }
}

// ---------------------------------------------------------------------------
// General subpage
// ---------------------------------------------------------------------------

void refresh_general(Ui2App &app) {
  ViewSnap &v = g_snap_tmp;
  v.rows_n = 12;
  char sub[96];
  {
    RowSnap &r = v.rows[0];
    row_init(r, "USB Mode");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_USB_MODE) ||
               !(app.caps.usb_storage || app.caps.usb_dac || app.caps.usb_charge);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_USB_MODE, "USB modes unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_USB_MODE, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  {
    RowSnap &r = v.rows[1];
    row_init(r, "Language");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_LANGUAGE);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_LANGUAGE, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_LANGUAGE, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  static const char *const titles[4] = {"Keys with Screen Off", "Headset Keys", "Pause on Unplug",
                                        "Next Folder"};
  static const uint8_t toggle_ids[4] = {HUI_SET_KEYS_SCREEN_OFF, HUI_SET_HEADSET_KEYS,
                                        HUI_SET_UNPLUG_PAUSE, HUI_SET_FOLDER_SKIP};
  for (int i = 0; i < 4; i++) {
    RowSnap &r = v.rows[2 + i];
    row_init(r, titles[i]);
    r.end = END_SWITCH;
    bool dis = ui2_setting_force_disabled(app, toggle_ids[i]);
    row_flag(r, RF_DIS, dis);
    row_flag(r, RF_ON, !dis && hui_setting_get(toggle_ids[i]) > 0);
  }
  {
    RowSnap &r = v.rows[6];
    row_init(r, "Resume");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_RESUME);
    if (dis) {
      r.flags |= RF_DIS;
      row_sub(r, ui2_setting_disabled_note(app, HUI_SET_RESUME, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_RESUME, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
  {
    RowSnap &r = v.rows[7];
    row_init(r, "Time");
    r.end = END_ARROW;
    row_sub(r, app.clock_buf[0] ? app.clock_buf : "");
  }
  {
    RowSnap &r = v.rows[8];
    row_init(r, "About");
    r.end = END_ARROW;
    if (!app.caps.about) {
      r.flags |= RF_DIS;
      row_sub(r, "Unavailable on this hardware");
    }
  }
  {
    RowSnap &r = v.rows[9];
    row_init(r, "Diagnostics");
    r.end = END_ARROW;
    if (!app.caps.diagnostics) {
      r.flags |= RF_DIS;
      row_sub(r, "Unavailable on this hardware");
    }
  }
  {
    RowSnap &r = v.rows[10];
    row_init(r, "Reset Settings");
    r.end = END_NONE;
    if (app.reset_err_rc != 0) {
      r.flags |= RF_DIS;
      row_sub(r, "Unavailable");
    }
  }
  {
    RowSnap &r = v.rows[11];
    row_init(r, "Restart");
    r.end = END_NONE;
    if (app.reboot_err_rc != 0) {
      r.flags |= RF_DIS;
      row_sub(r, "Unavailable");
    }
  }
}

void draw_general_page(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    const int i = mr.snap;
    row_to_spec(v.rows[i], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
    if (i == 10) {
      if (app.reset_err_rc != 0) {
        r.disabled = true;
        r.sub = "Unavailable";
      } else {
        r.disabled = false;
        r.sub = nullptr;
      }
    } else if (i == 11) {
      if (app.reboot_err_rc != 0) {
        r.disabled = true;
        r.sub = "Unavailable";
      } else {
        r.disabled = false;
        r.sub = nullptr;
      }
    }
  });
}

void update_general_page(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int i = st.pressed_row;
      st.pressed_row = -1;
      const ViewSnap &v = snap_of(page);
      bool disabled = i < 0 || i >= v.rows_n || (v.rows[i].flags & RF_DIS) != 0;
      if (!disabled) {
        if (i == 0) {
          nav_row_push(page, i, UI2_SCR_USB, nullptr, true);
        } else if (i == 1) {
          nav_row_push(page, i, UI2_SCR_LANGUAGE, nullptr, true);
        } else if (i >= 2 && i <= 5) {
          static const uint8_t toggle_ids[4] = {HUI_SET_KEYS_SCREEN_OFF, HUI_SET_HEADSET_KEYS,
                                                HUI_SET_UNPLUG_PAUSE, HUI_SET_FOLDER_SKIP};
          uint8_t id = toggle_ids[i - 2];
          int32_t cur = hui_setting_get(id);
          if (cur == HUI_VALUE_INVALID) cur = 0;
          const int32_t nv = cur ? 0 : 1;
          ui2_apply_setting(app, id, nv);
          switch_anim_row(page, i, nv != 0);
        } else if (i == 6) {
          if (!ui2_setting_force_disabled(app, HUI_SET_RESUME)) {
            Ui2Launch l;
            l.mode = SM_RESUME;
            copy_str(l.title, sizeof(l.title), "Resume");
            nav_row_push(page, i, UI2_SCR_SETTINGS, &l, true);
          }
        } else if (i == 7) {
          Ui2Launch l;
          copy_str(l.title, sizeof(l.title), "Time");
          nav_row_push(page, i, UI2_SCR_TIME, &l, true);
        } else if (i == 8) {
          nav_row_push(page, i, UI2_SCR_ABOUT, nullptr, true);
        } else if (i == 9) {
          nav_row_push(page, i, UI2_SCR_DIAG, nullptr, true);
        } else if (i == 10) {
          ui2_confirm_open(app, UI2_CONFIRM_RESET_SETTINGS);
        } else if (i == 11) {
          ui2_confirm_open(app, UI2_CONFIRM_REBOOT);
        }
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_row = -1;
  }
}

// ---------------------------------------------------------------------------
// Generic choice / toggle pages
// ---------------------------------------------------------------------------
struct ChoiceInfo {
  uint8_t setting = 0;
  const hui_setting_def *def = nullptr;
  int n = 0;
  bool disabled = false;
};

bool choice_info(const Ui2App &app, uint8_t setting, ChoiceInfo &ci) {
  ci.setting = setting;
  ci.def = hui_get_setting_def(setting);
  ci.disabled = !ci.def || ui2_setting_force_disabled(app, setting);
  ci.n = (ci.def && ci.def->option_count > 0) ? (int)ci.def->option_count : 0;
  return ci.def != nullptr;
}


void refresh_choice(Ui2App &app, uint8_t setting) {
  ViewSnap &v = g_snap_tmp;
  ChoiceInfo ci;
  if (!choice_info(app, setting, ci)) {
    v.flags |= VF_UNAVAIL;
    v.rows_n = 1;
    RowSnap &r = v.rows[0];
    row_init(r, "Unavailable");
    r.flags |= RF_DIS;
    return;
  }
  char l1[96], l2[96];
  l1[0] = l2[0] = 0;
  const int nl = choice_foot_lines(setting, app, l1, sizeof(l1), l2, sizeof(l2));
  v.foot_lines = (int8_t)nl;
  copy_str(v.l1, sizeof(v.l1), l1);
  copy_str(v.l2, sizeof(v.l2), l2);
  if (ci.disabled) {
    v.flags |= VF_DIS;
    v.rows_n = 1;
    RowSnap &r = v.rows[0];
    row_init(r, ci.def->label ? ci.def->label : "Unavailable");
    row_sub(r, ui2_setting_disabled_note(app, setting, "Unavailable"));
    r.flags |= RF_DIS;
    return;
  }
  const int rows = ci.n > 0 ? ci.n : 1;
  v.rows_n = (uint8_t)iclamp(rows, 1, 15);
  int32_t cur = hui_setting_get(setting);
  if (cur == HUI_VALUE_INVALID) cur = -1;
  for (int i = 0; i < v.rows_n; i++) {
    RowSnap &r = v.rows[i];
    if (i >= ci.n) {
      row_init(r, "");
      continue;
    }
    const bool opt_dis = (ci.def->disabled_options & (1u << (unsigned)i)) != 0;
    row_init(r, (ci.def->options && ci.def->options[i]) ? ci.def->options[i] : "");
    r.end = END_CHECK;
    row_flag(r, RF_DIS, opt_dis);
    const bool sel = !opt_dis && cur == i;
    row_flag(r, RF_SEL, sel);
    row_flag(r, RF_BLUE, sel);
    if (setting == HUI_SET_SLEEP_TIMER && sel && app.services.sleep_left_s > 0) {
      int left = app.services.sleep_left_s;
      char lb[32];
      snprintf(lb, sizeof(lb), "%d:%02d left", left / 60, left % 60);
      row_sub(r, lb);
    }
  }
}

void draw_choice_page(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, !(v.flags & (VF_UNAVAIL | VF_DIS)) && mr.id >= 0 &&
                                      st.pressed_row == mr.id,
                &st, mr.id);
  });
}

void update_choice_page(Ui2App &app, Ui2Page &page, uint8_t setting, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  ChoiceInfo ci;
  if (!choice_info(app, setting, ci) || ci.disabled || ci.n <= 0) {
    if (f.released) {
      st.pressed_row = -1;
      st.pressed_item = -1;
    }
    return;
  }
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int i = st.pressed_row;
      st.pressed_row = -1;
      if (i >= 0 && i < ci.n) {
        bool opt_dis = (ci.def->disabled_options & (1u << (unsigned)i)) != 0;
        if (!opt_dis) {
          ui2_apply_setting(app, setting, i);
          ui2_refresh_playback(app);
          if (setting == HUI_SET_SLEEP_TIMER || setting == HUI_SET_LANGUAGE ||
              setting == HUI_SET_BT_CODEC)
            ui2_refresh_services(app);
        }
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_row = -1;
  }
}

void refresh_toggle(Ui2App &app, uint8_t setting) {
  ViewSnap &v = g_snap_tmp;
  v.rows_n = 1;
  const hui_setting_def *d = hui_get_setting_def(setting);
  RowSnap &r = v.rows[0];
  row_init(r, d && d->label ? d->label : "Unavailable");
  r.end = END_SWITCH;
  bool dis = ui2_setting_force_disabled(app, setting);
  row_flag(r, RF_DIS, dis);
  row_flag(r, RF_ON, !dis && hui_setting_get(setting) > 0);
  if (d && d->note && d->note[0]) {
    char l1[96], l2[96];
    l1[0] = l2[0] = 0;
    int nl = wrap_note(d->note, l1, sizeof(l1), l2, sizeof(l2));
    copy_str(v.l1, sizeof(v.l1), l1);
    copy_str(v.l2, sizeof(v.l2), l2);
    v.foot_lines = (int8_t)nl;
  }
}

void draw_toggle_page(Ui2App &app, Ui2Page &page, uint8_t setting) {
  (void)app;
  (void)setting;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  group_list_draw(m, 0, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
}

void update_toggle_page(Ui2App &app, Ui2Page &page, uint8_t setting, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  scroll_press(st, f);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, 0);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && f.y0 >= 44.0f) {
      bool was = st.pressed_row == 0;
      st.pressed_row = -1;
      if (was && !ui2_setting_force_disabled(app, setting)) {
        int32_t cur = hui_setting_get(setting);
        if (cur == HUI_VALUE_INVALID) cur = 0;
        const int32_t nv = cur ? 0 : 1;
        ui2_apply_setting(app, setting, nv);
        switch_anim_start(st, setting_key_name(setting), nv != 0);
        ui2_refresh_playback(app);
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_row = -1;
  }
}

// ---------------------------------------------------------------------------
// Slider pages (Balance, Max Volume) and brightness helper
// ---------------------------------------------------------------------------
struct SliderPageInfo {
  uint8_t setting = 0;
  const hui_setting_def *def = nullptr;
  bool disabled = false;
  int min = 0, max = 100, step = 1, val = 0;
};

bool slider_page_info(const Ui2App &app, uint8_t setting, SliderPageInfo &si) {
  si.setting = setting;
  si.def = hui_get_setting_def(setting);
  si.disabled = !si.def || ui2_setting_force_disabled(app, setting);
  if (!si.def) return false;
  si.min = si.def->min;
  si.max = si.def->max;
  si.step = si.def->step > 0 ? si.def->step : 1;
  int32_t v = hui_setting_get(setting);
  if (v == HUI_VALUE_INVALID || si.disabled) v = si.def->def;
  si.val = (int)v;
  return true;
}

void draw_slider_center_mark(int x, int y0, int y1) {
  if (!band_touches(y0, y1 - y0 + 1)) return;
  ui2_fill_alpha(x, y0, x, y1, 0x62666C, 150);
}

void refresh_slider(Ui2App &app, Ui2Page &page) {
  ViewSnap &v = g_snap_tmp;
  const SState &st = state_of(page);
  const uint8_t setting = (uint8_t)page.launch.arg;
  SliderPageInfo si;
  const bool ok = slider_page_info(app, setting, si);
  if (ok) {
    v.flags |= VF_SL_OK;
    if (si.disabled) v.flags |= VF_SL_DIS;
  }
  v.sl_min = ok ? si.min : 0;
  v.sl_max = ok ? si.max : 0;
  v.sl_step = ok ? si.step : 1;
  v.sl_val = ok ? si.val : 0;
  const char *head = "Unavailable";
  if (ok) {
    if (setting == HUI_SET_VOLUME_MAX)
      head = "Volume Limit";
    else if (setting == HUI_SET_WIDTH)
      head = "Stereo Width";
    else if (setting == HUI_SET_SPEED)
      head = "Speed";
    else if (setting == HUI_SET_FADE_MS)
      head = "Fade on Skip";
    else if (si.def->label)
      head = si.def->label;
  }
  copy_str(v.head, sizeof(v.head), head);

  if (ok) {
    const int cur_val = si.val;
    const int show_val = (st.preview >= 0.0f) ? st.preview_val : cur_val;
    char valtxt[24] = {0};
    if (setting == HUI_SET_BALANCE) {
      if (show_val > 0)
        snprintf(valtxt, sizeof(valtxt), "+%d dB", show_val);
      else
        snprintf(valtxt, sizeof(valtxt), "%d dB", show_val);
    } else if (setting == HUI_SET_VOLUME_MAX) {
      snprintf(valtxt, sizeof(valtxt), "%d%%", show_val);
    } else if (setting == HUI_SET_IDLE_OFF_MIN) {
      if (show_val <= 0)
        copy_str(valtxt, sizeof(valtxt), "Off");
      else
        snprintf(valtxt, sizeof(valtxt), "%d min", show_val);
    } else if (setting == HUI_SET_TZ_MINUTES) {
      tz_value_text(show_val, valtxt, sizeof(valtxt));
    } else if (setting == HUI_SET_FADE_MS) {
      fade_value_text(show_val, valtxt, sizeof(valtxt));
    } else if (si.def->kind == HUI_SET_SLIDER) {
      ui2_format_slider_value(si.def, show_val, valtxt, sizeof(valtxt));
    }
    copy_str(v.valtxt, sizeof(v.valtxt), valtxt);
  }

  char note1[96], note2[96];
  note1[0] = note2[0] = 0;
  int nl = 0;
  if (!ok || si.disabled) {
    nl = wrap_note(ui2_setting_disabled_note(app, setting, "Unavailable"), note1, sizeof(note1),
                   note2, sizeof(note2));
  } else if (setting == HUI_SET_VOLUME_MAX) {
    copy_str(note1, sizeof(note1), "Above 70% asks first.");
    nl = 1;
  } else if (setting == HUI_SET_IDLE_OFF_MIN) {
    copy_str(note1, sizeof(note1), "Off keeps the player on until its battery ends.");
    nl = 1;
  } else if (setting == HUI_SET_TZ_MINUTES) {
    copy_str(note1, sizeof(note1), "Applied to the clock and the Time page.");
    nl = 1;
  } else if (si.def->note && si.def->note[0]) {
    nl = wrap_note(si.def->note, note1, sizeof(note1), note2, sizeof(note2));
  } else if (setting == HUI_SET_BALANCE) {
    copy_str(note1, sizeof(note1), "Tap twice to reset to 0.");
    nl = 1;
  }
  copy_str(v.l1, sizeof(v.l1), note1);
  copy_str(v.l2, sizeof(v.l2), nl > 1 ? note2 : "");
  v.foot_lines = (int8_t)nl;
}

void draw_slider_page(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  const uint8_t setting = (uint8_t)page.launch.arg;
  page_stripes_bg();
  const bool ok = (v.flags & VF_SL_OK) != 0;
  const bool disabled = !ok || (v.flags & VF_SL_DIS) != 0;
  if (band_text(62)) {
    ui2_text_style(disabled ? UI2_TS_ROW_OFF : UI2_TS_HEAD, v.head, 16, 62, 0, 260);
    if (v.valtxt[0]) ui2_text_style(UI2_TS_HEAD, v.valtxt, 344, 62, 2, 140);
  }

  if (band_touches(69, 72)) {
    ui2_nine("card_white", 4, 69, 352, 72);
    if (setting == HUI_SET_BALANCE) {
      if (band_text(116)) {
        ui2_text_style(UI2_TS_ROW, "L", 16, 116, 0, 30);
        ui2_text_style(UI2_TS_ROW, "R", 344, 116, 2, 30);
      }
      draw_slider_center_mark(180, 92, 118);
    } else if (setting == HUI_SET_VOLUME_MAX) {
      if (band_text(112)) {
        ui2_text_style(UI2_TS_SUB_SETTINGS, "0", 16, 112, 0, 30);
        ui2_text_style(UI2_TS_SUB_SETTINGS, "100", 344, 112, 2, 36);
      }
    }
  }
  if (band_touches(87, 38)) {
    int cur_val = ok ? (int)v.sl_val : 0;
    float frac = 0.0f;
    if (ok && v.sl_max > v.sl_min)
      frac = (float)(cur_val - (int)v.sl_min) / (float)(v.sl_max - v.sl_min);
    if (st.preview >= 0.0f) frac = st.preview;
    frac = fclampf(frac, 0.0f, 1.0f);
    Ui2Slider sl = ui2_slider_page();
    if (!disabled)
      ui2_slider_draw(sl, frac);
    else {
      ui2_nine("track_light", sl.x, sl.y, sl.w, sl.h);
      ui2_pic_draw_name_a("knob", ui2_slider_geom(sl, frac).knob_x, ui2_slider_geom(sl, frac).knob_y, 128);
    }
  }
  // Player Off / Time Zone range labels sit on the clear line above the knob
  // (card white interior y74..135, knob y87..124), drawn after the slider.
  // Baseline 86 gives ink y74..85: inside the card, 1 px clear of the knob,
  // and clear of the track/knob at every knob position.
  if (band_touches(69, 72)) {
    if (setting == HUI_SET_IDLE_OFF_MIN) {
      if (band_text(86)) {
        ui2_text_style(UI2_TS_SUB_SETTINGS, "Off", 16, 86, 0, 60);
        ui2_text_style(UI2_TS_SUB_SETTINGS, "120 min", 344, 86, 2, 80);
      }
    } else if (setting == HUI_SET_TZ_MINUTES) {
      if (band_text(86)) {
        ui2_text_style(UI2_TS_SUB_SETTINGS, "UTC-12:00", 16, 86, 0, 110);
        ui2_text_style(UI2_TS_SUB_SETTINGS, "UTC+14:00", 344, 86, 2, 110);
      }
    }
  }
  if (v.foot_lines > 0) draw_foot(v.l1, v.l2[0] ? v.l2 : nullptr, 69 + 72 + 24);
}

void apply_slider_setting(Ui2App &app, Ui2Page &page, SState &st, uint8_t setting, int val,
                          SliderPageInfo &si) {
  if (page.screen == UI2_SCR_VOLUME_MAX) {
    // Raising above 70 asks first: value applied after confirmation.
    st.preview_val = val;
    st.preview = (float)(val - si.min) / (float)(si.max - si.min);
    page.slider_frac = st.preview;
    ui2_app_dirty(app);
    return;
  }
  ui2_apply_setting(app, setting, val);
  if (setting == HUI_SET_BALANCE) ui2_refresh_playback(app);
  st.preview = (float)(val - si.min) / (float)(si.max - si.min);
  st.preview_val = val;
  page.slider_frac = st.preview;
  ui2_app_dirty(app);
}

void slider_drag_apply(Ui2App &app, Ui2Page &page, SState &st, HaloFinger &f,
                       const SliderPageInfo &si) {
  Ui2Slider sl = ui2_slider_page();
  if (f.pressed && !f.owner && f.y0 >= 44.0f && f.x0 >= 8.0f && f.x0 < 352.0f &&
      f.y0 >= 73.0f && f.y0 < 137.0f && !si.disabled) {
    if (halo_finger_claim(&st)) {
      st.slider_held = true;
      const float cur = (float)(si.val - si.min) / (float)(si.max - si.min);
      ui2_slider_drag_begin(&st.sdrag, (int)f.x0, cur);
      st.preview = cur;
      st.preview_val = si.val;
      st.pressed_item = -1;
      page.slider_drag = true;
      page.slider_row = 0;
      page.slider_frac = cur;
      ui2_app_dirty(app);
    }
  }
  if (st.slider_held && f.down && f.owner == &st) {
    float frac = ui2_slider_drag_move(&st.sdrag, sl, (int)f.x);
    float raw = (float)si.min + frac * (float)(si.max - si.min);
    int step = si.step > 0 ? si.step : 1;
    int nv = si.min + (int)lroundf((raw - (float)si.min) / (float)step) * step;
    if (nv < si.min) nv = si.min;
    if (nv > si.max) nv = si.max;
    if (nv != st.preview_val || st.preview < 0.0f) {
      st.preview_val = nv;
      st.preview = (float)(nv - si.min) / (float)(si.max - si.min);
      page.slider_frac = st.preview;
      if (page.screen != UI2_SCR_VOLUME_MAX) {
        SliderPageInfo cp = si;
        apply_slider_setting(app, page, st, si.setting, nv, cp);
      } else {
        ui2_app_dirty(app);
      }
    }
  }
  if (st.slider_held && f.released && f.owner == &st) {
    if (f.tap) {
      // Tap does not move the knob. Double tap in Balance resets to 0.
      if (si.setting == HUI_SET_BALANCE) {
        uint32_t now = halo_ms();
        if (st.last_slider_tap_ms && (uint32_t)(now - st.last_slider_tap_ms) < 500u) {
          ui2_apply_setting(app, HUI_SET_BALANCE, 0);
          ui2_refresh_playback(app);
          st.last_slider_tap_ms = 0;
        } else {
          st.last_slider_tap_ms = now;
        }
      }
      slider_touch_state_clear(page, st);
      ui2_app_dirty(app);
    } else if (st.preview_val != si.val || page.screen == UI2_SCR_VOLUME_MAX) {
      int nv = st.preview_val;
      if (page.screen == UI2_SCR_VOLUME_MAX && nv > 70 && nv > si.val) {
        st.pending_val = nv;
        st.modal_arm = -1;
        st.slider_held = false;
        st.sdrag.active = 0;
        page.slider_drag = false;
        page.slider_row = -1;
        ui2_app_dirty(app);
      } else {
        SliderPageInfo cp = si;
        if (page.screen == UI2_SCR_VOLUME_MAX)
          ui2_apply_setting(app, HUI_SET_VOLUME_MAX, nv);
        else if (si.setting == HUI_SET_VOLUME_MAX)
          (void)cp;
        slider_touch_state_clear(page, st);
        ui2_app_dirty(app);
      }
    } else {
      slider_touch_state_clear(page, st);
    }
  }
  if (st.slider_held && !f.down) slider_touch_state_clear(page, st);
}

void draw_volume_limit_dialog(Ui2App &app, Ui2Page &page, SState &st) {
  (void)app;
  (void)page;
  const int arm = st.modal_arm;
  if (band_touches(32, HALO_H - 32)) ui2_fill_alpha(0, 32, 359, 479, 0x000000, 153);
  if (band_touches(141, 200)) {
    ui2_nine("dialog", 22, 141, 316, 200);
    if (band_text(205)) ui2_text_style(UI2_TS_DIALOG, "Raise volume limit?", 180, 205, 1, 256);
    if (band_text(230))
      ui2_text_style(UI2_TS_DIALOG_S, "A limit above 70% can damage", 180, 230, 1, 256);
    if (band_text(249)) ui2_text_style(UI2_TS_DIALOG_S, "your hearing.", 180, 249, 1, 256);
  }
  if (band_touches(269, 48)) {
    ui2_button_draw(UI2_BTN_NAVY, 46, 269, 130, "Cancel", arm == 0, 48, -1);
    ui2_button_draw(UI2_BTN_RED, 184, 269, 130, "Set", arm == 1, 48, -1);
  }
}

void update_volume_limit_dialog(Ui2App &app, Ui2Page &page, SState &st) {
  HaloFinger &f = halo_finger;
  if (f.pressed && !f.owner) {
    halo_finger_claim(&st);
    st.modal_arm = -1;
    if (f.y0 >= 263.0f && f.y0 < 323.0f) {
      if (f.x0 >= 38.0f && f.x0 < 180.0f) st.modal_arm = 0;
      else if (f.x0 >= 180.0f && f.x0 < 322.0f) st.modal_arm = 1;
    }
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && st.modal_arm >= 0) {
      if (st.modal_arm == 0) {
        st.pending_val = -1;
        st.preview = -1.0f;
        slider_touch_state_clear(page, st);
      } else if (st.modal_arm == 1) {
        const int nv = st.pending_val;
        if (nv >= 0) ui2_apply_setting(app, HUI_SET_VOLUME_MAX, nv);
        st.pending_val = -1;
        st.preview = -1.0f;
        slider_touch_state_clear(page, st);
      }
      st.modal_arm = -1;
      ui2_app_dirty(app);
    } else {
      st.modal_arm = -1;
    }
  }
  if (!f.down) st.modal_arm = -1;
}

void update_slider_page(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  if (st.pending_val >= 0) {
    update_volume_limit_dialog(app, page, st);
    return;
  }
  SliderPageInfo si;
  slider_page_info(app, (uint8_t)page.launch.arg, si);
  scroll_press(st, f);
  slider_drag_apply(app, page, st, f, si);
  if (f.released && !st.slider_held) st.pressed_item = -1;
}

void draw_slider_screen(Ui2App &app, Ui2Page &page) {
  draw_slider_page(app, page);
  SState &st = state_of(page);
  if (st.pending_val >= 0) draw_volume_limit_dialog(app, page, st);
}

// ---------------------------------------------------------------------------
// Listening Sliders (tone_on + 10 tone sliders; round 12 SM_TONE page)
// ---------------------------------------------------------------------------

void refresh_tone(Ui2App &app) {
  ViewSnap &v = g_snap_tmp;
  v.rows_n = 11;
  {
    RowSnap &r = v.rows[0];
    row_init(r, "Listening Sliders");
    r.end = END_SWITCH;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_TONE_ON);
    row_flag(r, RF_DIS, dis);
    int32_t on = hui_setting_get(HUI_SET_TONE_ON);
    row_flag(r, RF_ON, !dis && on > 0);
  }
  for (int i = 0; i < 10; i++) {
    const uint8_t id = (uint8_t)(HUI_SET_TONE_0 + i);
    RowSnap &r = v.rows[1 + i];
    const hui_setting_def *d = hui_get_setting_def(id);
    row_init(r, d && d->label ? d->label : "");
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, id);
    if (dis) {
      r.flags |= RF_DIS;
      r.end = END_NONE;
      row_sub(r, ui2_setting_disabled_note(app, id, "Unavailable"));
    } else {
      char sub[48];
      ui2_setting_value_text(app, id, sub, sizeof(sub));
      row_sub(r, sub);
    }
  }
}

void draw_tone_page(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
}

void update_tone_page(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  const ViewSnap &v = snap_of(page);
  const int n = v.rows_n > 0 ? v.rows_n : 1;
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      const int i = st.pressed_row;
      st.pressed_row = -1;
      if (i >= 0 && i < n && (v.rows[i].flags & RF_DIS) == 0) {
        if (i == 0) {
          int32_t cur = hui_setting_get(HUI_SET_TONE_ON);
          if (cur == HUI_VALUE_INVALID) cur = 0;
          const int32_t nv = cur ? 0 : 1;
          ui2_apply_setting(app, HUI_SET_TONE_ON, nv);
          switch_anim_start(st, "tone_on", nv != 0);
        } else if (i >= 1 && i <= 10) {
          const uint8_t id = (uint8_t)(HUI_SET_TONE_0 + (i - 1));
          if (!ui2_setting_force_disabled(app, id)) {
            Ui2Launch l;
            l.mode = SM_SLIDER;
            l.arg = id;
            const hui_setting_def *d = hui_get_setting_def(id);
            copy_str(l.title, sizeof(l.title), d && d->label ? d->label : "Listening Sliders");
            nav_row_push(page, i, UI2_SCR_SETTINGS, &l, true);
          }
        }
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_row = -1;
  }
}

// ---------------------------------------------------------------------------
// Equalizer
// ---------------------------------------------------------------------------
void refresh_eq(Ui2App &app, Ui2Page &page) {
  ViewSnap &v = g_snap_tmp;
  const SState &st = state_of(page);
  const bool eq_dis = ui2_setting_force_disabled(app, HUI_SET_EQ_ON);
  int32_t onv = hui_setting_get(HUI_SET_EQ_ON);
  const bool on = !eq_dis && onv > 0;
  if (eq_dis) v.flags |= VF_EQ_DIS;
  if (on) v.flags |= VF_EQ_ON;
  for (int i = 0; i < HUI_EQ_BANDS; i++) {
    int32_t bv = hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + i));
    if (bv == HUI_VALUE_INVALID) bv = 0;
    if (bv < -32768) bv = -32768;
    if (bv > 32767) bv = 32767;
    v.eq_vals[i] = (int16_t)bv;
  }
  v.eq_drag_band = -1;
  if (st.eq_band >= 0 && st.eq_band < HUI_EQ_BANDS) {
    v.flags |= VF_EQ_DRAG;
    v.eq_drag_band = (int8_t)st.eq_band;
    int32_t rv = hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + st.eq_band));
    if (rv == HUI_VALUE_INVALID) rv = 0;
    char lbl[64];
    eq_drag_label(st.eq_band, rv, lbl, sizeof(lbl));
    copy_str(v.l1, sizeof(v.l1), lbl);
  } else if (eq_dis) {
    copy_str(v.l1, sizeof(v.l1), ui2_setting_disabled_note(app, HUI_SET_EQ_ON, "Unavailable"));
  } else if (!on) {
    copy_str(v.l1, sizeof(v.l1), "Off");
  } else {
    char sub[64];
    eq_subtitle_text(sub, sizeof(sub));
    copy_str(v.l1, sizeof(v.l1), sub);
    char pre[32];
    eq_auto_preamp_text(app, pre, sizeof(pre));
    copy_str(v.pre, sizeof(v.pre), pre);
    v.flags |= VF_EQ_SHOW_PRE;
  }
}

void draw_eq_normal(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_cloth_bg();
  if (band_touches(34, 80)) {
    ui2_nine("card_dark", 0, 34, 360, 80);
    if (band_text(69)) ui2_text_style(UI2_TS_ROW_DARK, "Equalizer", 22, 69, 0, 240);
    if (v.flags & VF_EQ_DRAG) {
      if (band_text(93)) ui2_text_style(UI2_TS_ROW_DARK, v.l1, 22, 93, 0, 240);
    } else if (band_text(92)) {
      const bool show_pre = (v.flags & VF_EQ_SHOW_PRE) != 0;
      ui2_text_style(UI2_TS_SUB_DARK, v.l1, 22, 92, 0, show_pre ? 110 : 240);
      // Fit "Pre -12.0 dB" (the old 90 px limit clipped at -10 dB and below).
      if (show_pre) ui2_text_style(UI2_TS_SUB_DARK, v.pre, 264, 92, 2, 140);
    }
    const bool sw_dis = (v.flags & VF_EQ_DIS) != 0;
    bool anim_on = false;
    float anim_t = 0.0f;
    if (!sw_dis && switch_anim_t(st, "eq_on", &anim_on, &anim_t))
      ui2_switch_draw_anim(278, 56, anim_on, anim_t, true);
    else
      draw_switch_at(278, 56, (v.flags & VF_EQ_ON) != 0, sw_dis);
  }

  // Grid (same calls/order as ui2_eq_grid_draw(), band-guarded).
  if (band_touches(116, 292)) {
    ui2_nine("well", 6, 116, 348, 292);
    static const int dbs[5] = {12, 6, 0, -6, -12};
    for (int i = 0; i < 5; i++) {
      const int y = ui2_eq_db_to_y((float)dbs[i]);
      if (band_touches(y, 1)) ui2_fill_alpha(42, y, 347, y, 0xFFFFFFu, dbs[i] == 0 ? 56 : 23);
      if (band_text(y + 5)) {
        if (dbs[i] == 12) ui2_text_style(UI2_TS_SCALE, "+12", 38, y + 5, 2, 30);
        else if (dbs[i] == 0) ui2_text_style(UI2_TS_SCALE, "0", 38, y + 5, 2, 30);
        else if (dbs[i] == -12) ui2_text_style(UI2_TS_SCALE, "-12", 38, y + 5, 2, 30);
      }
    }
  }
  static const char *const kBandLabels[HUI_EQ_BANDS] = {"31", "62", "125", "250", "500",
                                                        "1k", "2k", "4k",  "8k",  "16k"};
  if (band_touches(134, 274)) {
    const bool eq_on = (v.flags & VF_EQ_ON) != 0;
    for (int i = 0; i < HUI_EQ_BANDS; i++) {
      float db = (float)v.eq_vals[i] / 10.0f;
      Ui2EqBandGeom g = ui2_eq_band_geom(i, db);
      if (band_touches(g.track_y, g.track_h))
        ui2_nine("vtrack_dark", g.track_x, g.track_y, g.track_w, g.track_h);
      if (g.has_fill && band_touches(g.fill_y, g.fill_h))
        ui2_nine(eq_on ? "vtrack_fill" : "vtrack_fill_off", g.fill_x, g.fill_y, g.fill_w, g.fill_h);
      if (band_touches(g.knob_y, g.knob_h)) {
        if (eq_on)
          ui2_pic_draw_name("knob_small", g.knob_x, g.knob_y);
        else
          ui2_pic_draw_name_a("knob_small", g.knob_x, g.knob_y, 153);
      }
      if (band_text(398)) ui2_text_style(UI2_TS_SCALE, kBandLabels[i], 56 + 31 * i, 398, 1, 32);
    }
  }
  if (band_touches(420, 48)) {
    ui2_button_draw(UI2_BTN_BLACK, 8, 420, 168, "Presets", st.pressed_item == 0, 48, -1);
    ui2_button_draw(UI2_BTN_BLACK, 184, 420, 168, "Flat", st.pressed_item == 1, 48, -1);
  }
}

int eq_band_at(float x) {
  int idx = (int)lroundf((x - 56.0f) / 31.0f);
  return iclamp(idx, 0, HUI_EQ_BANDS - 1);
}

void update_eq_normal(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;

  // Header on/off tap.
  const bool eq_dis = ui2_setting_force_disabled(app, HUI_SET_EQ_ON);

  // Band drag claims the finger first (bands y 118..406, x 41..351).
  if (f.pressed && !f.owner && f.y0 >= 44.0f) {
    if (f.y0 >= 118.0f && f.y0 < 407.0f && f.x0 >= 41.0f && f.x0 <= 351.0f) {
      if (halo_finger_claim(&st)) {
        st.eq_band = eq_band_at(f.x0);
        st.eq_finger = true;
        st.pressed_item = -1;
        ui2_app_dirty(app);
      }
      return;
    }
  }
  if (st.eq_finger) {
    if (f.down && f.owner == &st) {
      if (f.dragging) {
        float db = ui2_eq_y_to_db((int)f.y);
        int units = (int)lroundf(db * 10.0f / 5.0f) * 5;
        units = iclamp(units, -120, 120);
        int b = iclamp(st.eq_band, 0, HUI_EQ_BANDS - 1);
        if (hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + b)) != units) {
          ui2_apply_setting(app, (uint8_t)(HUI_SET_EQ_B0 + b), units);
          ui2_app_dirty(app);
        }
      }
    }
    if (f.released) {
      if (f.tap && !f.dragging) {
        uint32_t now = halo_ms();
        int b = iclamp(st.eq_band, 0, HUI_EQ_BANDS - 1);
        if (st.eq_tap_band == b && st.eq_tap_ms && (uint32_t)(now - st.eq_tap_ms) < 500u) {
          ui2_apply_setting(app, (uint8_t)(HUI_SET_EQ_B0 + b), 0);
          st.eq_tap_ms = 0;
          st.eq_tap_band = -1;
        } else {
          st.eq_tap_ms = now;
          st.eq_tap_band = b;
        }
      }
      st.eq_band = -1;
      st.eq_finger = false;
      ui2_app_dirty(app);
    }
    return;
  }

  int hit_item = -1;
  int hit_extra = -1;
  if (f.down && !f.owner && f.y0 >= 44.0f) {
    if (f.y0 >= 44.0f && f.y0 < 106.0f && f.x0 >= 8.0f && f.x0 < 352.0f) hit_extra = 1;
    else if (f.y0 >= 414.0f && f.y0 < 474.0f) {
      if (f.x0 >= 4.0f && f.x0 < 180.0f) hit_item = 0;
      else if (f.x0 >= 180.0f && f.x0 < 356.0f) hit_item = 1;
    }
  }
  if (f.down && (hit_item != st.pressed_item || hit_extra != st.pressed_extra)) {
    st.pressed_item = hit_item;
    st.pressed_extra = hit_extra;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && f.y0 >= 44.0f) {
      if (st.pressed_extra == 1) {
        if (!eq_dis) {
          int32_t cur = hui_setting_get(HUI_SET_EQ_ON);
          if (cur == HUI_VALUE_INVALID) cur = 0;
          const int32_t nv = cur ? 0 : 1;
          ui2_apply_setting(app, HUI_SET_EQ_ON, nv);
          switch_anim_start(st, "eq_on", nv != 0);
          ui2_app_dirty(app);
        }
      } else if (st.pressed_item == 0) {
        Ui2Launch l;
        l.mode = 1;
        copy_str(l.title, sizeof(l.title), "Presets");
        ui2_nav_push(UI2_SCR_EQ, &l, true);
      } else if (st.pressed_item == 1) {
        // Flat: choose the Flat preset if present, else zero each band.
        int count = hui_eq_preset_count();
        int flat_idx = -1;
        for (int i = 0; i < count; i++) {
          const char *nm = hui_eq_preset_name(i);
          if (nm && strcmp(nm, "Flat") == 0) {
            flat_idx = i;
            break;
          }
        }
        if (flat_idx >= 0) {
          ui2_apply_setting(app, HUI_SET_EQ_PRESET, flat_idx);
        } else {
          for (int i = 0; i < HUI_EQ_BANDS; i++)
            ui2_apply_setting(app, (uint8_t)(HUI_SET_EQ_B0 + i), 0);
        }
        ui2_app_dirty(app);
      }
      st.pressed_item = -1;
      st.pressed_extra = -1;
    }
    if (!f.tap) {
      st.pressed_item = -1;
      st.pressed_extra = -1;
    }
  }
}

void draw_eq(Ui2App &app, Ui2Page &page) {
  if (page.launch.mode == 1) {
    draw_choice_page(app, page);
    return;
  }
  draw_eq_normal(app, page);
}

void update_eq(Ui2App &app, Ui2Page &page, float dt) {
  if (page.launch.mode == 1) {
    update_choice_page(app, page, HUI_SET_EQ_PRESET, dt);
    return;
  }
  update_eq_normal(app, page, dt);
}

// ---------------------------------------------------------------------------
// USB Mode / Gain confirm-choose template
// ---------------------------------------------------------------------------
bool confirm_choice_available(const Ui2App &app, uint8_t setting, int opt) {
  const hui_setting_def *d = hui_get_setting_def(setting);
  if (!d || ui2_setting_force_disabled(app, setting)) return false;
  if (opt < 0 || opt >= d->option_count) return false;
  if (d->disabled_options & (1u << (unsigned)opt)) return false;
  if (setting == HUI_SET_USB_MODE) {
    if (opt == HUI_USB_STORAGE && !app.caps.usb_storage) return false;
    if (opt == HUI_USB_DAC && !app.caps.usb_dac) return false;
    if (opt == HUI_USB_CHARGE && !app.caps.usb_charge) return false;
  }
  return true;
}

void refresh_confirm(Ui2App &app, Ui2Page &page) {
  ViewSnap &v = g_snap_tmp;
  const uint8_t setting = (uint8_t)page.launch.arg;
  const bool is_usb = page.screen == UI2_SCR_USB;
  if (is_usb) v.flags |= VF_CF_USB;
  const hui_setting_def *d = hui_get_setting_def(setting);
  const bool whole_dis = !d || ui2_setting_force_disabled(app, setting);
  if (whole_dis) v.flags |= VF_CF_WHOLE_DIS;
  const int n = d && d->option_count > 0 ? (int)d->option_count : 3;
  v.rows_n = (uint8_t)iclamp(n, 0, 15);
  static const char *const usbsub[3] = {"Copy songs to the card",
                                        "Play the computer's sound",
                                        "Music keeps playing"};
  for (int i = 0; i < v.rows_n; i++) {
    RowSnap &r = v.rows[i];
    row_init(r, "");
    if (!d || i >= (int)d->option_count) continue;
    row_init(r, d->options && d->options[i] ? d->options[i] : "");
    if (whole_dis) {
      r.flags |= RF_DIS;
      r.end = END_NONE;
      if (is_usb && i >= 0 && i < 3) row_sub(r, usbsub[i]);
    } else {
      bool avail = confirm_choice_available(app, setting, i);
      row_flag(r, RF_DIS, !avail);
      if (avail && i < 16) v.avail_mask |= (uint16_t)(1u << (unsigned)i);
      r.end = END_CHECK;
      if (is_usb) {
        if (i >= 0 && i < 3) row_sub(r, usbsub[i]);
      } else {
        if (i == 0) row_sub(r, "6 dB quieter");
        else if (i == 1) row_sub(r, "Louder");
      }
    }
  }
  char l1[96], l2[96];
  l1[0] = l2[0] = 0;
  int nl = 0;
  if (whole_dis) {
    const char *note = ui2_setting_disabled_note(app, setting, "Unavailable on this hardware");
    nl = wrap_note(note, l1, sizeof(l1), l2, sizeof(l2));
  } else if (is_usb) {
    copy_str(l1, sizeof(l1), "Storage and USB DAC stop the music.");
    copy_str(l2, sizeof(l2), "Eject on the computer before you unplug.");
    nl = 2;
  } else {
    if (d && d->note && d->note[0]) {
      nl = wrap_note(d->note, l1, sizeof(l1), l2, sizeof(l2));
    } else {
      copy_str(l1, sizeof(l1), "High is louder and can damage your hearing.");
      nl = 1;
    }
  }
  copy_str(v.l1, sizeof(v.l1), l1);
  copy_str(v.l2, sizeof(v.l2), l2);
  v.foot_lines = (int8_t)nl;
}

void draw_confirm_choice(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  const bool is_usb = (v.flags & VF_CF_USB) != 0;
  if (band_touches(84, 396)) ui2_page_stripes(84, 396);
  if (band_touches(32, 52)) ui2_tile_pic("strip_tool", 0, 32, 360, 52);
  draw_tool(UI2_TOOL_SLATE, 8, 39, 100, 40, "Cancel", st.pressed_btn == 0, true);
  const bool can_set = st.sel >= 0 && st.sel < 16 &&
                       (v.avail_mask & (uint16_t)(1u << (unsigned)st.sel)) != 0;
  draw_tool(UI2_TOOL_BLUE, 252, 39, 100, 40, "Set", st.pressed_btn == 1, can_set);
  if (band_text(110))
    ui2_text_style(UI2_TS_HEAD, is_usb ? "When plugged into a computer" : "Gain", 16, 110, 0, 300);

  PageModel m;
  build_page_model(page, v, st, m);
  group_list_draw(m, 0, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, false, &st, mr.id);
    if (!(v.flags & VF_CF_WHOLE_DIS)) {
      r.selected = st.sel == mr.id && !r.disabled;
      r.blue = r.selected;
    }
  });
}

void update_confirm_choice(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  const uint8_t setting = (uint8_t)page.launch.arg;
  const hui_setting_def *d = hui_get_setting_def(setting);
  const bool whole_dis = !d || ui2_setting_force_disabled(app, setting);
  int pressed_btn = -1;
  if (f.down && !f.owner && f.y0 >= 44.0f) {
    if (f.y0 >= 44.0f && f.y0 < 92.0f) {
      if (f.x0 >= 0.0f && f.x0 < 120.0f) pressed_btn = 0;
      else if (f.x0 >= 240.0f && f.x0 <= 360.0f) pressed_btn = 1;
    }
  }
  if (f.down && pressed_btn != st.pressed_btn) {
    st.pressed_btn = pressed_btn;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && f.y0 >= 44.0f) {
      const int btn = st.pressed_btn;
      st.pressed_btn = -1;
      if (f.y0 >= 44.0f && f.y0 < 92.0f && f.x0 >= 0.0f && f.x0 < 120.0f) {
        ui2_nav_back(true);
        return;
      }
      if (btn == 1 && f.x0 >= 240.0f && f.y0 >= 44.0f && f.y0 < 92.0f) {
        if (!whole_dis && confirm_choice_available(app, setting, st.sel)) {
          if (setting == HUI_SET_USB_MODE) {
            hui_usb_mode mode = (hui_usb_mode)st.sel;
            if (mode != HUI_USB_CHARGE) {
              hui_stop();
              ui2_refresh_playback(app);
            }
            int rc = hui_set_usb_mode(mode);
            if (rc == HUI_OK) {
              ui2_refresh_services(app);
              ui2_nav_back(true);
            } else {
              ui2_toast_push(app, ui2_err_label(rc));
            }
          } else {
            ui2_apply_setting(app, setting, st.sel);
            ui2_refresh_playback(app);
            ui2_refresh_services(app);
            ui2_nav_back(true);
          }
          ui2_app_dirty(app);
          return;
        }
      }
      // Option row tap (y >= 117).
      if (!whole_dis && d && st.sel >= 0) {
        PageModel m;
        build_page_model(page, snap_of(page), st, m);
        const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, 0);
        int click = mr ? (int)mr->id : -1;
        if (click >= 0 && click < (int)d->option_count &&
            confirm_choice_available(app, setting, click)) {
          st.sel = click;
        }
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_btn = -1;
  }
}

// ---------------------------------------------------------------------------
// Bluetooth / Wi-Fi
// ---------------------------------------------------------------------------
void bt_refresh_services(Ui2App &app) { ui2_refresh_services(app); }

void refresh_bt(Ui2App &app, Ui2Page &page) {
  ViewSnap &v = g_snap_tmp;
  const int mode = page.launch.mode;
  if (mode == 2) {
    refresh_choice(app, HUI_SET_BT_CODEC);
    return;
  }
  const bool is_detail = mode == 1;
  if (is_detail) v.flags |= VF_BT_DETAIL;
  const bool bt_avail = app.caps.bt && !ui2_setting_force_disabled(app, HUI_SET_BT_ON);
  if (bt_avail) v.flags |= VF_BT_AVAIL;
  if (!is_detail && !bt_avail) {
    v.rows_n = 1;
    RowSnap &r = v.rows[0];
    row_init(r, "Bluetooth");
    row_sub(r, app.caps.bt ? ui2_setting_disabled_note(app, HUI_SET_BT_ON, "Unavailable on this hardware")
                           : "Unavailable on this hardware");
    r.flags |= RF_DIS;
    return;
  }
  if (is_detail) {
    if (!g_bt_detail_addr[0]) {
      v.rows_n = 1;
      RowSnap &r = v.rows[0];
      row_init(r, "Device unavailable");
      r.flags |= RF_DIS;
      return;
    }
    const bool connected = app.services.bt == HUI_LINK_CONNECTED &&
                           strcmp(app.services.bt_addr, g_bt_detail_addr) == 0;
    v.rows_n = 3;
    {
      RowSnap &r = v.rows[0];
      const bool can_connect = connected || g_bt_detail_audio;
      row_init(r, connected ? "Disconnect" : "Connect");
      r.end = can_connect ? END_ARROW : END_NONE;
      row_sub(r, g_bt_detail_name[0] ? g_bt_detail_name : g_bt_detail_addr);
      row_flag(r, RF_DIS, !can_connect);
      if (!can_connect) row_sub(r, "Not an audio device");
    }
    {
      RowSnap &r = v.rows[1];
      row_init(r, "Forget Device");
      r.end = END_ARROW;
      row_sub(r, g_bt_detail_addr);
    }
    {
      RowSnap &r = v.rows[2];
      row_init(r, "Sound Quality");
      char q[48];
      row_sub(r, bt_codec_quality(app, q, sizeof(q)));
      r.end = END_ARROW;
      if (ui2_setting_force_disabled(app, HUI_SET_BT_CODEC)) {
        r.flags |= RF_DIS;
        r.end = END_NONE;
      }
    }
    return;
  }

  const bool on = bt_radio_on(app);
  const bool scanning = on && app.services.bt_scanning != 0;
  if (on) v.flags |= VF_BT_ON;
  if (scanning) v.flags |= VF_BT_SCAN;
  v.rows_n = 1;
  {
    RowSnap &r = v.rows[0];
    row_init(r, "Bluetooth");
    r.end = END_SWITCH;
    row_flag(r, RF_ON, on);
  }
  if (!on) return;  // switch off: header/switch only, no list and no busy sign
  const int dev_n = g_bt_n > 0 ? g_bt_n : 1;
  v.list_n = dev_n;
  v.rows_n = (uint8_t)(1 + dev_n + 1);
  for (int i = 0; i < dev_n; i++) {
    RowSnap &r = v.rows[1 + i];
    if (g_bt_n <= 0) {
      if (scanning) {
        row_init(r, "Searching...");
      } else {
        row_init(r, "No devices");
        row_sub(r, "Tap Devices to scan");
      }
      r.flags |= RF_DIS;
      continue;
    }
    const hui_bt_device &dv = g_bt[i];
    row_init(r, dv.name[0] ? dv.name : dv.addr);
    char sub[96];
    if (dv.connected && dv.audio) {
      const char *codec = app.services.bt_codec[0] ? app.services.bt_codec : "";
      const hui_setting_def *cd = hui_get_setting_def(HUI_SET_BT_CODEC);
      int32_t cv = hui_setting_get(HUI_SET_BT_CODEC);
      if (!codec[0] && cd && cd->options && cv >= 0 && cv < cd->option_count)
        codec = cd->options[cv];
      if (codec[0])
        snprintf(sub, sizeof(sub), "Connected, %s", codec);
      else
        copy_str(sub, sizeof(sub), "Connected");
      r.flags |= RF_BLUE;
    } else if (dv.paired) {
      copy_str(sub, sizeof(sub), "Paired");
    } else {
      copy_str(sub, sizeof(sub), "Not connected");
    }
    row_sub(r, sub);
    r.end = dv.audio ? END_GO : END_NONE;
    row_flag(r, RF_DIS, !dv.audio);
  }
  {
    RowSnap &r = v.rows[1 + dev_n];
    row_init(r, "Sound Quality");
    char q[48];
    row_sub(r, bt_codec_quality(app, q, sizeof(q)));
    r.end = END_ARROW;
    if (ui2_setting_force_disabled(app, HUI_SET_BT_CODEC)) {
      r.flags |= RF_DIS;
      r.end = END_NONE;
    }
  }
  if (scanning) {
    const int frame = ui2_busy_frame(halo_ms());
    copy_str(v.busy, sizeof(v.busy), ui2_busy_picture(frame));
  }
}

void draw_bt_screen(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  const int mode = page.launch.mode;
  if (mode == 2) {
    draw_choice_page(app, page);
    return;
  }
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const bool is_detail = (v.flags & VF_BT_DETAIL) != 0;
  const bool avail = (v.flags & VF_BT_AVAIL) != 0;
  group_list_draw(m, 0, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
  if (!is_detail && avail && (v.flags & VF_BT_ON)) {
    if (v.busy[0] && band_touches(115, 24)) ui2_pic_draw_name(v.busy, 84, 115);
    const int dev_n = v.list_n > 0 ? v.list_n : 1;
    if (dev_n > kListRows) {
      const int top = list_top_for(st, dev_n);
      const int track_y = kListRowY;
      const int track_h = kListRows * kListRowH;
      int thumb_h = track_h * kListRows / dev_n;
      if (thumb_h < 24) thumb_h = 24;
      const int max_top = dev_n - kListRows;
      int thumb_y = track_y;
      if (max_top > 0) thumb_y += (track_h - thumb_h) * top / max_top;
      if (band_touches(thumb_y, thumb_h))
        ui2_fill_alpha(349, thumb_y, 351, thumb_y + thumb_h - 1, UI2_COL_TRACK_SCROLL, 153);
    }
  }
}

void update_bt_screen(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  const int mode = page.launch.mode;
  if (mode == 2) {
    update_choice_page(app, page, HUI_SET_BT_CODEC, dt);
    return;
  }
  HaloFinger &f = halo_finger;
  const bool bt_avail = app.caps.bt && !ui2_setting_force_disabled(app, HUI_SET_BT_ON);
  if (app.caps.bt) {
    const bool scanning_now = app.services.bt_scanning != 0;
    const bool was = g_bt_was_scanning;
    g_bt_was_scanning = scanning_now;
    if ((was && !scanning_now) || (uint32_t)(halo_ms() - g_bt_refresh_ms) >= 500u) {
      if (refresh_bt_if_changed(app)) ui2_app_dirty(app);
    }
  }
  if (mode == 1) {
    // Device detail page.
    if (f.pressed && !f.owner && f.y0 >= 44.0f) {
      PageModel m;
      build_page_model(page, snap_of(page), st, m);
      const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, 0);
      if (mr && mr->id >= 0) st.pressed_row = mr->id;
    }
    if (f.released) {
      if (f.tap && !f.owner && st.pressed_row >= 0) {
        int h = st.pressed_row;
        st.pressed_row = -1;
        if (h == 0) {
          int rc = HUI_OK;
          const bool is_connected = app.services.bt == HUI_LINK_CONNECTED &&
                                    strcmp(app.services.bt_addr, g_bt_detail_addr) == 0;
          if (is_connected) {
            rc = hui_bt_disconnect(g_bt_detail_addr);
          } else if (g_bt_detail_audio) {
            bool paired = false;
            for (int i = 0; i < g_bt_n; i++)
              if (strcmp(g_bt[i].addr, g_bt_detail_addr) == 0) paired = g_bt[i].paired;
            rc = paired ? hui_bt_connect(g_bt_detail_addr) : hui_bt_pair(g_bt_detail_addr);
          }
          bt_result_toast(app, rc);
          bt_refresh_services(app);
          refresh_bt_list(app);
          ui2_app_dirty(app);
        } else if (h == 1) {
          int rc = hui_bt_forget(g_bt_detail_addr);
          if (rc < 0) {
            bt_result_toast(app, rc);
            ui2_app_dirty(app);
          } else {
            bt_refresh_services(app);
            refresh_bt_list(app);
            ui2_nav_pop(true);
          }
        } else if (h == 2) {
          if (!ui2_setting_force_disabled(app, HUI_SET_BT_CODEC)) {
            Ui2Launch l;
            l.mode = 2;
            copy_str(l.title, sizeof(l.title), "Sound Quality");
            nav_row_push(page, h, UI2_SCR_BT, &l, true);
          }
        }
      } else {
        st.pressed_row = -1;
      }
      ui2_app_dirty(app);
    }
    if (!f.down) st.pressed_row = -1;
    return;
  }
  if (!bt_avail) return;

  const bool bt_on = bt_radio_on(app);
  const int dev_n = (bt_on && g_bt_n > 0) ? g_bt_n : (bt_on ? 1 : 0);
  st.max_scroll = 0.0f;
  if (!bt_on) {
    st.list_top = 0;
    st.list_drag_active = false;
    st.list_drag_candidate = false;
    st.list_moved = false;
  } else {
    const bool press_in_list =
        f.pressed && f.x0 >= 8.0f && f.x0 < 352.0f && f.y0 >= 143.0f && f.y0 < 335.0f;
    list_drag_update(app, st, f, press_in_list, dev_n);
  }
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && !st.list_drag_active &&
      f.y0 >= 44.0f) {
    PageModel m;
    build_page_model(page, snap_of(page), st, m);
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, 0);
    if (mr && mr->id >= 0) hit = mr->id;
    if (hit >= 10 && !(bt_on && g_bt_n > 0)) hit = -1;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && !st.list_moved && f.y0 >= 44.0f) {
      const int row = st.pressed_row;
      if (row == 0) {
        bool cur_on = bt_radio_on(app);
        bool next = !cur_on;
        hui_bt_enable(next ? 1 : 0);
        if (!ui2_setting_force_disabled(app, HUI_SET_BT_ON)) hui_setting_set(HUI_SET_BT_ON, next ? 1 : 0);
        switch_anim_start(st, "bt/header", next);
        if (next) {
          int rc = hui_bt_scan(1);
          bt_result_toast(app, rc);
        } else {
          hui_bt_scan(0);
          g_bt_n = 0;
          st.list_top = 0;
        }
        bt_refresh_services(app);
        refresh_bt_list(app);
        ui2_app_dirty(app);
      } else if (row == 5 && bt_on) {
        if (!ui2_setting_force_disabled(app, HUI_SET_BT_CODEC)) {
          Ui2Launch l;
          l.mode = 2;
          copy_str(l.title, sizeof(l.title), "Sound Quality");
          nav_row_push(page, row, UI2_SCR_BT, &l, true);
        }
      } else if (row >= 10 && bt_on && g_bt_n > 0) {
        int di = row - 10;
        if (di >= 0 && di < g_bt_n) {
          if (f.x0 >= 296.0f) {
            copy_str(g_bt_detail_addr, sizeof(g_bt_detail_addr), g_bt[di].addr);
            copy_str(g_bt_detail_name, sizeof(g_bt_detail_name), g_bt[di].name);
            g_bt_detail_audio = g_bt[di].audio != 0;
            Ui2Launch l;
            l.mode = 1;
            copy_str(l.title, sizeof(l.title), g_bt[di].name[0] ? g_bt[di].name : g_bt[di].addr);
            nav_row_push(page, row, UI2_SCR_BT, &l, true);
          } else if (g_bt[di].audio) {
            const hui_bt_device &dv = g_bt[di];
            int rc = HUI_OK;
            if (dv.connected)
              rc = hui_bt_disconnect(dv.addr);
            else if (dv.paired)
              rc = hui_bt_connect(dv.addr);
            else
              rc = hui_bt_pair(dv.addr);  // pair() connects itself; never call connect() after it
            bt_result_toast(app, rc);
            if (rc >= 0) st.list_top = 0;
            bt_refresh_services(app);
            refresh_bt_list(app);
          }
        }
      }
      ui2_app_dirty(app);
    }
    st.pressed_row = -1;
  }
  // Tap header "Devices" to start/stop scanning.
  if (bt_on && f.released && f.tap && !f.owner && f.y0 >= 108.0f && f.y0 < 139.0f &&
      f.x0 >= 8.0f && f.x0 < 352.0f) {
    const bool scanning = app.services.bt_scanning != 0;
    int rc = hui_bt_scan(scanning ? 0 : 1);
    bt_result_toast(app, rc);
    bt_refresh_services(app);
    refresh_bt_list(app);
    ui2_app_dirty(app);
  }
  // Busy sign animation comes from the cached busy picture in the snapshot
  // (changes once per 83 ms only while scanning), so no unconditional dirty.
}

// --- Wi-Fi -----------------------------------------------------------------
void refresh_wifi(Ui2App &app, Ui2Page &page) {
  (void)page;
  ViewSnap &v = g_snap_tmp;
  const bool wifi_avail = app.caps.wifi && !ui2_setting_force_disabled(app, HUI_SET_WIFI_ON);
  if (!wifi_avail) {
    v.rows_n = 1;
    RowSnap &r = v.rows[0];
    row_init(r, "Wi-Fi");
    row_sub(r, app.caps.wifi ? ui2_setting_disabled_note(app, HUI_SET_WIFI_ON, "Unavailable on this hardware")
                             : "Unavailable on this hardware");
    r.flags |= RF_DIS;
    return;
  }
  v.flags |= VF_WIFI_AVAIL;
  const bool on = wifi_radio_on(app);
  const bool scanning = on && app.services.wifi_scanning != 0;
  if (on) v.flags |= VF_WIFI_ON;
  if (scanning) v.flags |= VF_WIFI_SCAN;
  v.rows_n = 1;
  {
    RowSnap &r = v.rows[0];
    row_init(r, "Wi-Fi");
    r.end = END_SWITCH;
    row_flag(r, RF_ON, on);
  }
  if (!on) return;  // radio off: header/switch only, no list and no busy sign
  const int net_n = g_wifi_n > 0 ? g_wifi_n : 1;
  v.list_n = net_n;
  v.rows_n = (uint8_t)(1 + net_n + 2);
  for (int i = 0; i < net_n; i++) {
    RowSnap &r = v.rows[1 + i];
    if (g_wifi_n <= 0) {
      if (scanning) {
        row_init(r, "Searching...");
      } else {
        row_init(r, "No networks");
        row_sub(r, "Tap Networks to scan");
      }
      r.flags |= RF_DIS;
      continue;
    }
    const hui_wifi_net &wn = g_wifi[i];
    row_init(r, wn.ssid);
    char sub[64];
    const bool seen = wn.rssi != 0;
    if (wn.connected)
      copy_str(sub, sizeof(sub), "Connected");
    else if (app.services.wifi == HUI_LINK_CONNECTING && app.services.wifi_ssid[0] &&
             strcmp(app.services.wifi_ssid, wn.ssid) == 0)
      copy_str(sub, sizeof(sub), "Connecting");
    else if (!seen)
      copy_str(sub, sizeof(sub), wn.saved ? "Saved, not in range" : "Not in range");
    else if (wn.saved)
      copy_str(sub, sizeof(sub), "Saved");
    else
      sub[0] = 0;
    row_sub(r, sub);
    row_flag(r, RF_BLUE, wn.connected);
    r.end = END_NET;
    row_flag(r, RF_LOCK, wn.secured);
    r.bars = (uint8_t)wifi_bars_for(wn.rssi);
  }
  for (int i = 0; i < 2; i++) {
    RowSnap &r = v.rows[1 + net_n + i];
    row_init(r, i == 0 ? "AirPlay" : "DLNA");
    r.end = END_SWITCH;
    const uint8_t id = i == 0 ? HUI_SET_AIRPLAY_ON : HUI_SET_DLNA_ON;
    const bool dis = !app.caps.wifi || ui2_setting_force_disabled(app, id);
    if (dis) {
      row_flag(r, RF_DIS, true);
      row_sub(r, ui2_setting_disabled_note(app, id, "Unavailable"));
      continue;
    }
    const int32_t onv = hui_setting_get(id);
    const bool on = onv != HUI_VALUE_INVALID && onv > 0;
    row_flag(r, RF_ON, on);
    const char *status = "Off";
    if (on) {
      const uint8_t kind = (uint8_t)(i == 0 ? HUI_LIVE_AIRPLAY : HUI_LIVE_DLNA);
      const uint8_t svc = i == 0 ? app.services.airplay : app.services.dlna;
      const uint8_t cap = i == 0 ? app.caps.airplay : app.caps.dlna;
      const bool playing = (app.live.kind == kind && app.live.playing) ||
                           (app.pb.live == kind && app.pb.state == HUI_ENG_PLAYING);
      const bool connected = app.services.wifi == HUI_LINK_CONNECTED;
      if (playing)
        status = "Playing";
      else if (svc)
        status = "Ready as R3PRO";
      else if (!connected)
        status = "Needs Wi-Fi";
      else if (!cap)
        status = "Unavailable";
      else
        status = "Starting...";
    }
    row_sub(r, status);
  }
  if (scanning) {
    const int frame = ui2_busy_frame(halo_ms());
    copy_str(v.busy, sizeof(v.busy), ui2_busy_picture(frame));
  }
}

void draw_wifi_screen(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  group_list_draw(m, 0, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r,
                !(v.flags & VF_WIFI_AVAIL) ? false : (mr.id >= 0 && st.pressed_row == mr.id),
                &st, mr.id);
  });
  if ((v.flags & VF_WIFI_AVAIL) && (v.flags & VF_WIFI_ON)) {
    if (v.busy[0] && band_touches(115, 24)) ui2_pic_draw_name(v.busy, 92, 115);
    const int net_n = v.list_n > 0 ? v.list_n : 1;
    if (net_n > kListRows) {
      const int top = list_top_for(st, net_n);
      const int track_y = kListRowY;
      const int track_h = kListRows * kListRowH;
      int thumb_h = track_h * kListRows / net_n;
      if (thumb_h < 24) thumb_h = 24;
      const int max_top = net_n - kListRows;
      int thumb_y = track_y;
      if (max_top > 0) thumb_y += (track_h - thumb_h) * top / max_top;
      if (band_touches(thumb_y, thumb_h))
        ui2_fill_alpha(349, thumb_y, 351, thumb_y + thumb_h - 1, UI2_COL_TRACK_SCROLL, 153);
    }
  }
}

void update_wifi_screen(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  // Password keyboard closed (Done, Cancel, back, reset): restore the Wi-Fi
  // page title and clear the password icon/heading/hint.
  if (st.wifi_kb_active && !ui2_keyboard_is_open(app)) wifi_kb_restore(app, page);
  if (app.caps.wifi) {
    const bool scanning_now = app.services.wifi_scanning != 0;
    const bool was = g_wifi_was_scanning;
    g_wifi_was_scanning = scanning_now;
    if ((was && !scanning_now) || (uint32_t)(halo_ms() - g_wifi_refresh_ms) >= 800u) {
      if (refresh_wifi_if_changed(app)) ui2_app_dirty(app);
    }
  }
  const bool wifi_avail = app.caps.wifi && !ui2_setting_force_disabled(app, HUI_SET_WIFI_ON);
  if (!wifi_avail) return;

  const bool wifi_on = wifi_radio_on(app);
  const int net_n = (wifi_on && g_wifi_n > 0) ? g_wifi_n : (wifi_on ? 1 : 0);
  st.max_scroll = 0.0f;
  if (!wifi_on) {
    st.list_top = 0;
    st.list_drag_active = false;
    st.list_drag_candidate = false;
    st.list_moved = false;
  } else {
    const bool press_in_list =
        f.pressed && f.x0 >= 8.0f && f.x0 < 352.0f && f.y0 >= 143.0f && f.y0 < 335.0f;
    list_drag_update(app, st, f, press_in_list, net_n);
  }
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && !st.list_drag_active &&
      f.y0 >= 44.0f) {
    PageModel m;
    build_page_model(page, snap_of(page), st, m);
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, 0);
    if (mr && mr->id >= 0) hit = mr->id;
    if (hit >= 10 && !(wifi_on && g_wifi_n > 0)) hit = -1;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && !st.list_moved && f.y0 >= 44.0f) {
      const int row = st.pressed_row;
      if (row == 0) {
        bool on = wifi_radio_on(app);
        bool next = !on;
        hui_wifi_enable(next ? 1 : 0);
        if (!ui2_setting_force_disabled(app, HUI_SET_WIFI_ON)) hui_setting_set(HUI_SET_WIFI_ON, next ? 1 : 0);
        switch_anim_start(st, "wifi/header", next);
        if (next) {
          int rc = hui_wifi_scan();
          if (rc < 0) ui2_toast_push(app, ui2_err_label(rc));
        } else {
          g_wifi_n = 0;
          st.list_top = 0;
        }
        ui2_refresh_services(app);
        refresh_wifi_list(app);
        ui2_app_dirty(app);
      } else if ((row == 5 || row == 6) && wifi_on) {
        const uint8_t id = row == 5 ? HUI_SET_AIRPLAY_ON : HUI_SET_DLNA_ON;
        if (app.caps.wifi && !ui2_setting_force_disabled(app, id)) {
          int32_t cur = hui_setting_get(id);
          if (cur == HUI_VALUE_INVALID) cur = 0;
          const int32_t nv = cur ? 0 : 1;
          ui2_apply_setting(app, id, nv);
          switch_anim_row(page, row, nv != 0);
          ui2_refresh_services(app);
        }
      } else if (row >= 10 && wifi_on && g_wifi_n > 0) {
        int ni = row - 10;
        if (ni >= 0 && ni < g_wifi_n) {
          const hui_wifi_net &wn = g_wifi[ni];
          if (!wn.connected) {
            if (wn.secured && !wn.saved) {
              wifi_kb_open_password(app, page, wn.ssid);
            } else {
              int rc = hui_wifi_connect(wn.ssid, "");
              if (rc < 0)
                ui2_toast_push(app, ui2_err_label(rc));
              else
                st.list_top = 0;
              ui2_refresh_services(app);
              refresh_wifi_list(app);
            }
          }
        }
      }
      ui2_app_dirty(app);
    }
    st.pressed_row = -1;
  }
  // Header "Networks" tap: scan.
  if (wifi_on && f.released && f.tap && !f.owner && f.y0 >= 108.0f && f.y0 < 139.0f &&
      f.x0 >= 8.0f && f.x0 < 352.0f) {
    int rc = hui_wifi_scan();
    if (rc < 0) ui2_toast_push(app, ui2_err_label(rc));
    ui2_refresh_services(app);
    refresh_wifi_list(app);
    ui2_app_dirty(app);
  }
  // Long press a network row (600 ms): forget a saved/connected network.
  if (wifi_on && f.down && !f.dragging && !f.owner && !st.drag_scroll && !st.long_fired &&
      f.y0 >= 143.0f) {
    PageModel m;
    build_page_model(page, snap_of(page), st, m);
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, 0);
    const int actual = (mr && mr->id >= 10) ? mr->id - 10 : -1;
    if (actual >= 0 && g_wifi_n > 0) {
      if (actual < g_wifi_n && (int)(halo_ms() - f.t0) >= 600) {
        if (halo_finger_claim(&st)) {
          st.long_fired = true;
          const hui_wifi_net &wn = g_wifi[actual];
          if (wn.saved || wn.connected) {
            int rc = hui_wifi_forget(wn.ssid);
            if (rc < 0)
              ui2_toast_push(app, ui2_err_label(rc));
            else
              ui2_toast_push(app, "Network forgotten");
            ui2_refresh_services(app);
            refresh_wifi_list(app);
          }
        }
      }
    }
  }
  if (!f.down) {
    st.long_fired = false;
  }
  if (st.long_fired && f.down) ui2_app_dirty(app);
}

// ---------------------------------------------------------------------------
// Rescan screen
// ---------------------------------------------------------------------------
void refresh_rescan(Ui2App &app) {
  ViewSnap &v = g_snap_tmp;
  const hui_scan_status &sc = app.scan;
  v.rows_n = 4;
  if (sc.running) v.flags |= VF_SCAN_RUNNING;
  if (app.caps.storage_info && app.caps.card_sd) v.flags |= VF_EJECT_OK;
  {
    RowSnap &r = v.rows[0];
    row_init(r, "Automatic Scan");
    r.end = END_SWITCH;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_SCAN_AUTO);
    row_flag(r, RF_DIS, dis);
    row_flag(r, RF_ON, !dis && hui_setting_get(HUI_SET_SCAN_AUTO) > 0);
  }
  {
    RowSnap &r = v.rows[1];
    row_init(r, sc.running ? "Cancel Scan" : "Start Scan");
    row_sub(r, sc.running ? "Scan in progress" : "Scan card for music");
    r.end = END_ARROW;
  }
  {
    RowSnap &r = v.rows[2];
    row_init(r, "Progress");
    char sub[96];
    snprintf(sub, sizeof(sub), "%u files, %u tracks, %u failed", (unsigned)sc.files,
             (unsigned)sc.tracks, (unsigned)sc.failed);
    row_sub(r, sub);
  }
  {
    RowSnap &r = v.rows[3];
    row_init(r, "Folder");
    row_sub(r, sc.folder[0] ? sc.folder : "No scan started");
  }
  char foot[128];
  if (sc.running)
    snprintf(foot, sizeof(foot), "Scanning %s", sc.folder[0] ? sc.folder : "card");
  else
    snprintf(foot, sizeof(foot), "Last scan: %u files, %u tracks, %u failed", (unsigned)sc.files,
             (unsigned)sc.tracks, (unsigned)sc.failed);
  copy_str(v.l1, sizeof(v.l1), foot);
  v.foot_lines = 1;
}

void draw_rescan(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
  const int by = m.trailing_y - s;
  const bool eject_ok = (v.flags & VF_EJECT_OK) != 0;
  const bool running = (v.flags & VF_SCAN_RUNNING) != 0;
  draw_btn(UI2_BTN_SLATE, 8, by, 168, 48, running ? "Cancel Scan" : "Scan Now",
           st.pressed_item == 0, true);
  draw_btn(UI2_BTN_SLATE, 184, by, 168, 48, "Eject Card", st.pressed_item == 1, eject_ok);
  if (v.l1[0] && band_text(by + 48 + 26))
    ui2_text_style(UI2_TS_NOTE, v.l1, 180, by + 48 + 26, 1, 328);
}

void update_rescan(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  hui_get_scan_status(&app.scan);
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  const int by = m.trailing_y;
  const bool eject_ok = app.caps.storage_info && app.caps.card_sd;
  int hit_row = -1, hit_item = -1;
  if (f.pressed && !f.owner && f.y0 >= 44.0f) {
    st.touch_y0 = f.y0;
    st.last_y = f.y0;
    st.drag_scroll = false;
  }
  if (f.down && !f.dragging && !f.owner && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, 0);
    if (mr && mr->id >= 0) hit_row = mr->id;
    if (f.y0 >= by && f.y0 < by + 60) {
      if (f.x0 >= 4 && f.x0 < 180) hit_item = 0;
      else if (f.x0 >= 180 && f.x0 < 356 && eject_ok) hit_item = 1;
    }
  }
  if (f.down && (hit_row != st.pressed_row || hit_item != st.pressed_item)) {
    st.pressed_row = hit_row;
    st.pressed_item = hit_item;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && f.y0 >= 44.0f) {
      if (st.pressed_row == 0) {
        if (!ui2_setting_force_disabled(app, HUI_SET_SCAN_AUTO)) {
          int32_t cur = hui_setting_get(HUI_SET_SCAN_AUTO);
          ui2_apply_setting(app, HUI_SET_SCAN_AUTO, cur ? 0 : 1);
        }
      } else if (st.pressed_row == 1 || st.pressed_item == 0) {
        if (app.scan.running)
          cancel_scan_state(app);
        else
          start_scan_state(app);
      } else if (st.pressed_item == 1 && eject_ok) {
        hui_card_eject(0);
        ui2_toast_push(app, "Card ejected");
        ui2_app_dirty(app);
      }
      ui2_app_dirty(app);
    }
    st.pressed_row = -1;
    st.pressed_item = -1;
  }
}

// ---------------------------------------------------------------------------
// About screen
// ---------------------------------------------------------------------------
struct AboutData {
  bool avail = false;
  char vals[8][64];
  const char *labels[8];
  int n = 0;
  bool synthetic = false;
};

void build_about(Ui2App &app, AboutData &ad) {
  ad.avail = app.caps.about != 0;
  ad.n = 0;
  ad.synthetic = false;
  if (!ad.avail) return;
  hui_about_info ab;
  memset(&ab, 0, sizeof(ab));
  hui_get_about(&ab);
  ad.synthetic = ab.synthetic != 0;
  static const char *const labels[8] = {"Device", "Firmware", "UI", "Core",
                                        "DAC", "Battery", "Serial", "Licences"};
  auto add = [&](const char *label, const char *val) {
    if (ad.n >= 8) return;
    ad.labels[ad.n] = label;
    copy_str(ad.vals[ad.n], sizeof(ad.vals[0]), val);
    ad.n++;
  };
  add(labels[0], ab.device);
  add(labels[1], ab.firmware);
  add(labels[2], ab.ui);
  add(labels[3], ab.core);
  add(labels[4], ab.dac);
  char batt[32];
  if (app.diag.battery_percent_ok && app.diag.battery_percent >= 0)
    snprintf(batt, sizeof(batt), "%d%%", (int)app.diag.battery_percent);
  else if (app.services.battery >= 0)
    snprintf(batt, sizeof(batt), "%d%%", (int)app.services.battery);
  else
    copy_str(batt, sizeof(batt), "unavailable");
  add(labels[5], batt);
  if (ab.serial[0]) add(labels[6], ab.serial);
  add(labels[7], "Heros (GUST), Arimo (OFL)");
}


void refresh_about(Ui2App &app) {
  ViewSnap &v = g_snap_tmp;
  AboutData ad;
  build_about(app, ad);
  if (ad.avail) v.flags |= VF_ABOUT_AVAIL;
  if (ad.synthetic) v.flags |= VF_ABOUT_SYN;
  if (!ad.avail) {
    v.rows_n = 1;
    RowSnap &r = v.rows[0];
    row_init(r, "About");
    row_sub(r, "Unavailable on this hardware");
    r.flags |= RF_DIS;
    return;
  }
  v.rows_n = (uint8_t)iclamp(ad.n, 0, 8);
  for (int i = 0; i < v.rows_n; i++) {
    RowSnap &r = v.rows[i];
    row_init(r, ad.labels[i] ? ad.labels[i] : "");
    row_sub(r, ad.vals[i]);
  }
}

void draw_about(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, false, &st, mr.id);
  });
}

void update_about(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) ui2_app_dirty(app);
  if (f.released) {
    st.pressed_row = -1;
    st.pressed_item = -1;
  }
}

// ---------------------------------------------------------------------------
// Diagnostics screen
// ---------------------------------------------------------------------------
struct DiagLayout {
  int cursor = 32;
  int head_y[3] = {0, 0, 0};
  int card_y[3] = {0, 0, 0};
  int rows[3] = {2, 7, 3};
  int first[3] = {0, 2, 9};
  int bottom = 0;
};

DiagLayout diag_layout() {
  DiagLayout dl;
  static const char *const heads[3] = {"Power", "System", "Screen"};
  (void)heads;
  for (int s = 0; s < 3; s++) {
    dl.head_y[s] = dl.cursor + 28;
    dl.card_y[s] = dl.cursor + 38;
    dl.cursor = dl.cursor + 34 + dl.rows[s] * 64 + 8 + 4;
  }
  dl.bottom = dl.cursor + 12;
  return dl;
}

void diag_row_fill(const Ui2App &app, int i, RowSnap &r) {
  const HaloDiagnostics &dg = app.diag;
  row_init(r, "");
  char tmp[160], tmp2[96];
  char sub[192];
  switch (i) {
    case 0:
      row_init(r, "Battery");
      halo_diag_format_percent(tmp, sizeof(tmp), dg.battery_percent_ok, dg.battery_percent);
      halo_diag_format_status(tmp2, sizeof(tmp2), &dg);
      if (dg.battery_status_ok)
        snprintf(sub, sizeof(sub), "%s · %s", tmp, tmp2);
      else
        copy_str(sub, sizeof(sub), tmp);
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.battery_percent_ok && !dg.battery_status_ok);
      break;
    case 1:
      row_init(r, "Voltage");
      halo_diag_format_voltage(tmp, sizeof(tmp), dg.battery_mv_ok, dg.battery_mv);
      {
        char vb[32];
        halo_diag_format_voltage(vb, sizeof(vb), dg.vbus_ok, dg.vbus_mv);
        if (dg.usb_online_ok)
          snprintf(sub, sizeof(sub), "%s · USB %s, VBUS %s", tmp,
                   dg.usb_online ? "online" : "off", vb);
        else
          snprintf(sub, sizeof(sub), "%s · USB unavailable", tmp);
      }
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.battery_mv_ok);
      break;
    case 2:
      row_init(r, "Memory");
      {
        char mem[64];
        halo_diag_format_mem(mem, sizeof(mem), &dg);
        if (dg.mem_ok)
          snprintf(sub, sizeof(sub), "%u%% used · %s", (unsigned)dg.mem_used_pct, mem);
        else
          copy_str(sub, sizeof(sub), "unavailable");
      }
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.mem_ok);
      break;
    case 3:
      row_init(r, "CPU");
      halo_diag_format_cpu(tmp, sizeof(tmp), &dg);
      {
        char load[64];
        halo_diag_format_load(load, sizeof(load), &dg);
        snprintf(sub, sizeof(sub), "%s · load %s", tmp, load);
      }
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.cpu_ok);
      break;
    case 4:
      row_init(r, "FPS");
      halo_diag_format_fps(tmp, sizeof(tmp), &dg);
      {
        char loop[24], dirty[24];
        if (dg.loop_fps_ok)
          snprintf(loop, sizeof(loop), "%.1f/s", (double)dg.loop_fps);
        else
          copy_str(loop, sizeof(loop), "n/a");
        if (dg.dirty_fps_ok)
          snprintf(dirty, sizeof(dirty), "%.1f/s", (double)dg.dirty_fps);
        else
          copy_str(dirty, sizeof(dirty), "n/a");
        if (!dg.loop_fps_ok && !dg.dirty_fps_ok)
          copy_str(sub, sizeof(sub), tmp);
        else
          snprintf(sub, sizeof(sub), "%s · loop %s, dirty %s", tmp, loop, dirty);
      }
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.fps_ok);
      break;
    case 5:
      row_init(r, "Frames");
      if (dg.stats_ok)
        snprintf(sub, sizeof(sub), "%u frames · %u drawn, %u clean", (unsigned)dg.frames,
                 (unsigned)dg.dirty_frames, (unsigned)dg.clean_frames);
      else
        copy_str(sub, sizeof(sub), "unavailable");
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.stats_ok);
      break;
    case 6:
      row_init(r, "Present");
      if (dg.display_stats_ok)
        snprintf(sub, sizeof(sub), "copy %.2f ms, wait %.2f ms, eof %u", (double)dg.copy_ms,
                 (double)dg.wait_ms, (unsigned)dg.eof_timeouts);
      else
        copy_str(sub, sizeof(sub), "unavailable");
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.display_stats_ok);
      break;
    case 7:
      row_init(r, "Uptime");
      halo_diag_format_uptime(tmp, sizeof(tmp), &dg);
      {
        char clk[48];
        halo_diag_format_clock(clk, sizeof(clk), &dg);
        snprintf(sub, sizeof(sub), "%s · %s", tmp, clk);
      }
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.uptime_ok && !dg.clock_ok);
      break;
    case 8:
      row_init(r, "Time");
      {
        char clk[48];
        halo_diag_format_clock(clk, sizeof(clk), &dg);
        copy_str(sub, sizeof(sub), clk);
      }
      row_sub(r, sub);
      row_flag(r, RF_DIS, !dg.clock_ok);
      break;
    case 9:
      row_init(r, "Buttons");
      if (!app.keys.available) {
        copy_str(sub, sizeof(sub), "No input device");
        r.flags |= RF_DIS;
      } else {
        char val[64];
        halo_diag_format_keys(val, sizeof(val), &app.keys);
        if (app.keys.last_pressed_ok)
          snprintf(sub, sizeof(sub), "%s · last: %s (%u), %u wakes", val,
                   app.keys.last_pressed_name, (unsigned)app.keys.last_pressed_code,
                   (unsigned)app.keys.wake_count);
        else
          snprintf(sub, sizeof(sub), "%s · No key pressed yet", val);
      }
      row_sub(r, sub);
      break;
    case 10:
      row_init(r, "LED Test");
      if (app.led.active) {
        char lb[32];
        halo_diag_format_led(lb, sizeof(lb), &app.led);
        snprintf(sub, sizeof(sub), "%s · %s", lb,
                 app.led.step >= HALO_DIAG_LED_STEPS - 1 ? "Tap to stop test" : "Tap: next colour");
        r.end = END_ARROW;
      } else if (app.led.last_result < 0) {
        copy_str(sub, sizeof(sub), "LED control unavailable");
        r.flags |= RF_DIS;
      } else {
        copy_str(sub, sizeof(sub), "idle · Tap to start test");
        r.end = END_ARROW;
      }
      row_sub(r, sub);
      break;
    case 11:
      row_init(r, "SD Card");
      halo_diag_format_sd(tmp, sizeof(tmp), &dg);
      switch (dg.sd_error) {
        case HALO_DIAG_SD_ERR_NONE:
          snprintf(sub, sizeof(sub), "%s · Mounted", tmp);
          break;
        case HALO_DIAG_SD_ERR_ABSENT:
          copy_str(sub, sizeof(sub), tmp);
          r.flags |= RF_DIS;
          break;
        case HALO_DIAG_SD_ERR_UNMOUNTED:
          copy_str(sub, sizeof(sub), tmp);
          r.flags |= RF_DIS;
          break;
        case HALO_DIAG_SD_ERR_STATVFS:
          copy_str(sub, sizeof(sub), tmp);
          r.flags |= RF_DIS;
          break;
        default:
          copy_str(sub, sizeof(sub), tmp);
          r.flags |= RF_DIS;
          break;
      }
      row_sub(r, sub);
      break;
    default:
      break;
  }
}

uint32_t fnv1(uint32_t h, uint32_t v) {
  h ^= v;
  return h * 16777619u;
}

uint32_t diag_keys_sig(const HaloDiagKeys &k) {
  uint32_t h = 2166136261u;
  h = fnv1(h, k.available ? 1u : 0u);
  h = fnv1(h, k.gpio_ok ? 1u : 0u);
  h = fnv1(h, k.adc_ok ? 1u : 0u);
  h = fnv1(h, k.down_mask);
  h = fnv1(h, k.wake_count);
  h = fnv1(h, k.repeat_count);
  h = fnv1(h, k.last_ok ? 1u : 0u);
  h = fnv1(h, (uint32_t)k.last_value * 65537u + k.last_code);
  h = fnv1(h, k.last_pressed_ok ? 1u : 0u);
  h = fnv1(h, (uint32_t)k.last_pressed_code);
  h = fnv1(h, k.last_released_ok ? 1u : 0u);
  for (int i = 0; i < HALO_DIAG_KEY_COUNT; i++) h = fnv1(h, k.press_count[i] * 31u + k.release_count[i]);
  for (size_t i = 0; k.last_pressed_name[i] && i < sizeof(k.last_pressed_name); i++)
    h = fnv1(h, (uint8_t)k.last_pressed_name[i]);
  return h;
}

uint32_t diag_led_sig(const HaloDiagLedStatus &s) {
  uint32_t h = 2166136261u;
  h = fnv1(h, s.active ? 1u : 0u);
  h = fnv1(h, s.restored ? 1u : 0u);
  h = fnv1(h, s.ok ? 1u : 0u);
  h = fnv1(h, (uint32_t)(s.last_result + 16));
  h = fnv1(h, (uint32_t)(s.step + 2));
  h = fnv1(h, s.steps_taken);
  h = fnv1(h, (uint32_t)s.r * 257u + s.g);
  h = fnv1(h, (uint32_t)s.b * 257u + s.w);
  h = fnv1(h, (s.pattern_zero_ok ? 1u : 0u) * 3u + (s.pattern_restore_ok ? 1u : 0u));
  for (size_t i = 0; s.color[i] && i < HALO_DIAG_LED_NAME_MAX; i++)
    h = fnv1(h, (uint8_t)s.color[i]);
  return h;
}

void refresh_diag(const Ui2App &app) {
  ViewSnap &v = g_snap_tmp;
  if (!app.caps.diagnostics) {
    v.rows_n = 1;
    RowSnap &r = v.rows[0];
    row_init(r, "Diagnostics");
    row_sub(r, "Unavailable on this hardware");
    r.flags |= RF_DIS;
    return;
  }
  v.flags |= VF_DIAG_AVAIL;
  v.rows_n = 12;
  for (int i = 0; i < 12; i++) {
    diag_row_fill(app, i, v.rows[i]);
    // Diagnostics rows use the full card width (x16..347) for their long
    // regular-20 values ("1394 frames · 1079 drawn, 315 clean" = 332 px).
    v.rows[i].title_x = 16;
    v.rows[i].max_w = 332;
  }
}

void draw_diagnostics(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  page_stripes_bg();
  PageModel m;
  build_page_model(page, v, st, m);
  const int s = sscroll(st);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
    r.pressed = r.pressed && !r.disabled;
    if (r.disabled) r.end = END_NONE;
  });
}

void update_diagnostics(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  if (!app.caps.diagnostics) return;
  halo_diag_keys_read(&app.keys);
  halo_diag_led_status(&app.led);
  {
    const uint32_t ks = diag_keys_sig(app.keys);
    const uint32_t ls = diag_led_sig(app.led);
    if (!st.sig_init || ks != st.keys_sig || ls != st.led_sig) {
      st.keys_sig = ks;
      st.led_sig = ls;
      st.sig_init = true;
      ui2_app_dirty(app);
    }
  }
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) hit = mr->id;
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int row = st.pressed_row;
      st.pressed_row = -1;
      if (row == 10) {
        HaloDiagLedStatus stt;
        if (halo_diag_led_status(&stt) == 0) {
          if (!stt.active) {
            if (stt.last_result >= 0) halo_diag_led_start();
          } else if (stt.step >= HALO_DIAG_LED_STEPS - 1) {
            halo_diag_led_stop();
          } else {
            halo_diag_led_step();
          }
          halo_diag_led_status(&app.led);
        }
      }
      ui2_app_dirty(app);
    } else if (!f.tap) {
      st.pressed_row = -1;
    }
  }
}

// ---------------------------------------------------------------------------
// Date & Time wheel page (UI2_SCR_TIME)
// ---------------------------------------------------------------------------
// nano 7 style picker wheels: hour/min/(AM/PM or 24h), day/month/year, plus a
// 24-Hour Time switch and a Time Zone row, Cancel and Save. All external data
// reads and formatting happen in init/refresh; draw only reads the snapshot.
// UI3 7.3 #10 / r-gaps 7: one tall wheel box 320 x 190, 5 rows of 38 px.
const int kTimeRowH = 38;
const int kTimeBoxW = 320;
const int kTimeBoxH = 190;
const int kTimeBoxX = 20;
const int kTimePanelY = 40;   // time wheel box top (unscrolled)
const int kTimeDateY = 239;   // date wheel box top (unscrolled)
const int kTimeCardY = 438;   // 24-Hour Time / Time Zone card row (unscrolled)
const int kTimeBtnY = 416;    // fixed Cancel / Save buttons
const int kTimeBtnH = 48;
const int kTimeViewportBottom = 408;  // fixed bottom strip / buttons top
const int kTimeContentBottom = 582;   // card bottom 570 + 12
const int kTimeYearMin = 2000;
const int kTimeYearMax = 2099;

bool time_is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }

int time_days_in_month(int y, int m) {
  static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m < 1) m = 1;
  if (m > 12) m = 12;
  if (m == 2 && time_is_leap(y)) return 29;
  return days[m - 1];
}

int time_wrap(int v, int lo, int hi) {
  const int span = hi - lo + 1;
  if (span <= 0) return lo;
  int r = (v - lo) % span;
  if (r < 0) r += span;
  return lo + r;
}

int64_t time_floor_div(int64_t a, int64_t b) {
  int64_t q = a / b;
  if ((a % b) != 0 && ((a < 0) != (b < 0))) q--;
  return q;
}

// Howard Hinnant's civil calendar conversions (days since 1970-01-01, UTC).
int64_t time_days_from_civil(int y, int m, int d) {
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

void time_civil_from_days(int64_t z, int &y, int &m, int &d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = (int)((int64_t)yoe + era * 400);
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = (int)(doy - (153 * mp + 2) / 5 + 1);
  m = (int)(mp + (mp < 10 ? 3 : -9));
  y += m <= 2 ? 1 : 0;
}

void time_unix_to_fields(int64_t unix_sec, int tz_min, int &y, int &mo, int &d, int &h, int &mi) {
  const int64_t local = unix_sec + (int64_t)tz_min * 60;
  const int64_t days = time_floor_div(local, 86400);
  int64_t sod = local - days * 86400;
  if (sod < 0) sod += 86400;
  time_civil_from_days(days, y, mo, d);
  h = (int)(sod / 3600);
  mi = (int)((sod % 3600) / 60);
}

int64_t time_fields_to_unix(int y, int mo, int d, int h, int mi, int tz_min) {
  const int64_t days = time_days_from_civil(y, mo, d);
  return days * 86400 + (int64_t)h * 3600 + (int64_t)mi * 60 - (int64_t)tz_min * 60;
}

int time_col_value(const SState &st, int col) {
  switch (col) {
    case 0:  // hour
      if (st.time_24h) return st.time_hour;
      return st.time_hour % 12 == 0 ? 12 : st.time_hour % 12;
    case 1: return st.time_min;
    case 2: return st.time_hour >= 12 ? 1 : 0;
    case 3: return st.time_day;
    case 4: return st.time_month;
    case 5: return st.time_year;
    default: return 0;
  }
}

void time_set_col(SState &st, int col, int v) {
  switch (col) {
    case 0:
      if (st.time_24h) {
        st.time_hour = time_wrap(v, 0, 23);
      } else {
        const int disp = time_wrap(v, 1, 12);
        const bool pm = st.time_hour >= 12;
        st.time_hour = (disp % 12) + (pm ? 12 : 0);
      }
      break;
    case 1:
      st.time_min = time_wrap(v, 0, 59);
      break;
    case 2: {
      const bool pm = time_wrap(v, 0, 1) != 0;
      st.time_hour = (st.time_hour % 12) + (pm ? 12 : 0);
      break;
    }
    case 3: {
      const int dim = time_days_in_month(st.time_year, st.time_month);
      st.time_day = time_wrap(v, 1, dim);
      break;
    }
    case 4: {
      st.time_month = time_wrap(v, 1, 12);
      const int dim = time_days_in_month(st.time_year, st.time_month);
      if (st.time_day > dim) st.time_day = dim;
      break;
    }
    case 5: {
      st.time_year = time_wrap(v, kTimeYearMin, kTimeYearMax);
      const int dim = time_days_in_month(st.time_year, st.time_month);
      if (st.time_day > dim) st.time_day = dim;
      break;
    }
    default:
      break;
  }
}

void time_col_range(const SState &st, int col, int &lo, int &hi) {
  switch (col) {
    case 0: lo = st.time_24h ? 0 : 1; hi = st.time_24h ? 23 : 12; break;
    case 1: lo = 0; hi = 59; break;
    case 2: lo = 0; hi = 1; break;
    case 3: lo = 1; hi = time_days_in_month(st.time_year, st.time_month); break;
    case 4: lo = 1; hi = 12; break;
    case 5: lo = kTimeYearMin; hi = kTimeYearMax; break;
    default: lo = 0; hi = 0; break;
  }
}

void time_label_for(int col, int val, const SState &st, bool h24, char *out, size_t n) {
  (void)st;
  static const char *const months[12] = {"January", "February", "March",     "April",
                                         "May",     "June",     "July",      "August",
                                         "September", "October", "November", "December"};
  switch (col) {
    case 0:
      if (h24)
        snprintf(out, n, "%02d", val);
      else
        snprintf(out, n, "%d", val);
      break;
    case 1: snprintf(out, n, "%02d", val); break;
    case 2: copy_str(out, n, val ? "PM" : "AM"); break;
    case 3: snprintf(out, n, "%d", val); break;
    case 4: copy_str(out, n, months[iclamp(val, 1, 12) - 1]); break;
    case 5: snprintf(out, n, "%d", val); break;
    default: out[0] = 0; break;
  }
}

void init_time_state(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  int32_t v24 = hui_setting_get(HUI_SET_CLOCK_24H);
  st.time_24h = (v24 == HUI_VALUE_INVALID) ? 1 : (v24 > 0 ? 1 : 0);
  int32_t tz = hui_setting_get(HUI_SET_TZ_MINUTES);
  st.time_tz = (tz == HUI_VALUE_INVALID) ? 0 : iclamp((int)tz, -720, 840);
  int64_t now = halo_system_realtime_sec();
  if (!halo_system_clock_valid()) {
    if (app.diag.clock_ok && app.diag.clock_unix > 0)
      now = app.diag.clock_unix;
    else {
      const int64_t hc = hui_get_clock();
      now = hc > 0 ? hc : 1798761601LL;
    }
  }
  int y = 2027, mo = 1, d = 1, h = 0, mi = 0;
  time_unix_to_fields(now, st.time_tz, y, mo, d, h, mi);
  st.time_year = iclamp(y, kTimeYearMin, kTimeYearMax);
  st.time_month = iclamp(mo, 1, 12);
  st.time_day = iclamp(d, 1, time_days_in_month(st.time_year, st.time_month));
  st.time_hour = iclamp(h, 0, 23);
  st.time_min = iclamp(mi, 0, 59);
  st.time_col = -1;
  st.time_p0 = st.time_p = 0.0f;
  st.time_init = true;
}

void refresh_time(Ui2App &app, Ui2Page &page) {
  (void)app;
  ViewSnap &v = g_snap_tmp;
  SState &st = state_of(page);
  if (!st.time_init) init_time_state(app, page);
  const bool h24 = st.time_24h != 0;
  v.tw_24h = h24 ? 1 : 0;
  v.tw_active = (int8_t)st.time_col;
  for (int c = 0; c < 6; c++) {
    int lo = 0, hi = 0;
    time_col_range(st, c, lo, hi);
    int idx = 0;
    float p = 0.0f;
    if (st.time_col == c) {
      p = st.time_p;
      idx = (int)lroundf(st.time_p);
    } else {
      idx = time_col_value(st, c);
      p = (float)idx;
    }
    v.tw_p[c] = p;
    v.tw_base[c] = (int16_t)idx;
    for (int off = -2; off <= 2; off++) {
      const int wrapped = time_wrap(idx + off, lo, hi);
      time_label_for(c, wrapped, st, h24, v.tw_labels[c][off + 2],
                     sizeof(v.tw_labels[c][off + 2]));
    }
  }
  v.rows_n = 2;
  {
    RowSnap &r = v.rows[0];
    row_init(r, "24-Hour Time");
    r.end = END_SWITCH;
    row_flag(r, RF_ON, h24);
  }
  {
    RowSnap &r = v.rows[1];
    row_init(r, "Time Zone");
    r.end = END_ARROW;
    char tzb[32];
    tz_value_text(st.time_tz, tzb, sizeof(tzb));
    row_sub(r, tzb);
  }
}

int time_wheel_center_x(int ncols, int ci) {
  return kTimeBoxX +
         (int)lroundf((float)(2 * ci + 1) * (float)kTimeBoxW / (float)(2 * ncols));
}

void time_wheel_geom(bool h24, int &ncols, int cols[3], int centers[3]) {
  ncols = h24 ? 2 : 3;
  for (int i = 0; i < 3; i++) {
    cols[i] = i < ncols ? i : 0;
    centers[i] = i < ncols ? time_wheel_center_x(ncols, i) : 0;
  }
}

// Dark page: 6B6B6B falling to 282828 over the wheel area (dithered by
// ui2_gradient_v), fixed bottom strip / below 141414.
void draw_time_background() {
  ui2_gradient_v(0, UI2_BAR_H, 359, kTimeViewportBottom - 1, 0x6B6B6B, 0x282828);
  if (band_touches(kTimeViewportBottom, HALO_H - kTimeViewportBottom))
    ui2_fill_alpha(0, kTimeViewportBottom, 359, HALO_H - 1, 0x141414, 255);
}

// One 320 x 190 wheel box: 5 rows of 38 px, dark 0E0E0E ends (text fades to
// 0E0E0E at the edges), 4 px 101010 column grooves, 38 px selection band
// 8B8B8B -> 6A696E hard step to 504F54 -> 4A494E.
void draw_time_wheel_box(const ViewSnap &v, int box_y, const int cols[3], const int centers[3],
                         int ncols, bool time_box) {
  if (!band_touches(box_y, kTimeBoxH)) return;
  const int x0 = kTimeBoxX, x1 = kTimeBoxX + kTimeBoxW - 1;
  ui2_fill_alpha(x0, box_y, x1, box_y + kTimeBoxH - 1, 0x0E0E0E, 255);
  const int band_top = box_y + 2 * kTimeRowH;
  if (band_touches(band_top, 38)) {
    ui2_gradient_v(x0, band_top, x1, band_top + 18, 0x8B8B8B, 0x6A696E);
    ui2_gradient_v(x0, band_top + 19, x1, band_top + 37, 0x504F54, 0x4A494E);
  }
  if (band_touches(box_y, kTimeBoxH)) {
    for (int ci = 1; ci < ncols; ci++) {
      const int xb = kTimeBoxX + (kTimeBoxW * ci) / ncols;
      const int gx0 = iclamp(xb - 2, x0, x1 - 3);
      ui2_fill_alpha(gx0, box_y, gx0 + 3, box_y + kTimeBoxH - 1, 0x101010, 255);
    }
  }
  const int center = box_y + kTimeBoxH / 2;
  if (time_box) {
    const int base = center + 5;
    if (ncols >= 2) {
      if (band_text(base)) {
        ui2_text_style(UI2_TS_DIALOG_S, "hr", centers[0] + 16, base, 0, 40);
        ui2_text_style(UI2_TS_DIALOG_S, "min", centers[1] + 16, base, 0, 48);
      }
    }
  }
  for (int ci = 0; ci < ncols; ci++) {
    const int c = cols[ci];
    const float p = v.tw_p[c];
    const int base = v.tw_base[c];
    for (int j = -2; j <= 2; j++) {
      const char *txt = v.tw_labels[c][j + 2];
      if (!txt[0]) continue;
      const float yc = (float)center + ((float)(base + j) - p) * (float)kTimeRowH;
      if (yc < (float)box_y || yc > (float)(box_y + kTimeBoxH)) continue;
      const float dist = fabsf((float)(base + j) - p);
      const float alpha = 1.0f - dist / 2.5f;
      if (alpha <= 0.0f) continue;
      const int base_y = (int)lroundf(yc) + 6;
      if (!band_text(base_y, 22, 12)) continue;
      const int max_w = kTimeBoxW / ncols - 8;
      ui2_text_style_a(UI2_TS_SUB_DARK, txt, centers[ci], base_y, 1, max_w,
                       alpha > 1.0f ? 1.0f : alpha);
    }
  }
}

void draw_time_page(Ui2App &app, Ui2Page &page) {
  (void)app;
  SState &st = state_of(page);
  const ViewSnap &v = snap_of(page);
  draw_time_background();
  const int s = sscroll(st);
  const bool h24 = v.tw_24h != 0;
  int ncols = 2, cols[3] = {0, 1, 0}, centers[3] = {0, 0, 0};
  time_wheel_geom(h24, ncols, cols, centers);
  draw_time_wheel_box(v, kTimePanelY - s, cols, centers, ncols, true);
  int dcols[3] = {3, 4, 5};
  int dcenters[3] = {0, 0, 0};
  for (int i = 0; i < 3; i++) dcenters[i] = time_wheel_center_x(3, i);
  draw_time_wheel_box(v, kTimeDateY - s, dcols, dcenters, 3, false);
  PageModel m;
  build_page_model(page, v, st, m);
  group_list_draw(m, s, st, [&](const ModelRow &mr, RowSpec &r) {
    if (mr.snap < 0) return;
    row_to_spec(v.rows[mr.snap], r, mr.id >= 0 && st.pressed_row == mr.id, &st, mr.id);
  });
  // Fixed bottom strip masks scrolled content and holds Cancel / Save.
  if (band_touches(kTimeViewportBottom, HALO_H - kTimeViewportBottom))
    ui2_fill_alpha(0, kTimeViewportBottom, 359, HALO_H - 1, 0x141414, 255);
  draw_btn(UI2_BTN_SLATE, 8, kTimeBtnY, 168, kTimeBtnH, "Cancel", st.pressed_btn == 0, true);
  draw_btn(UI2_BTN_NAVY, 184, kTimeBtnY, 168, kTimeBtnH, "Save", st.pressed_btn == 1, true);
}

void save_time_page(Ui2App &app, Ui2Page &page, SState &st) {
  const int64_t unix_sec = time_fields_to_unix(st.time_year, st.time_month, st.time_day, st.time_hour,
                                               st.time_min, st.time_tz);
  const int rc = hui_set_clock(unix_sec);
  if (rc < 0) {
    ui2_toast_push(app, ui2_err_label(rc));
    ui2_app_dirty(app);
    return;
  }
  hui_setting_set(HUI_SET_CLOCK_24H, st.time_24h ? 1 : 0);
  hui_setting_set(HUI_SET_TZ_MINUTES, st.time_tz);
  ui2_refresh_services(app);
  ui2_toast_push(app, "Time set");
  (void)page;
  ui2_nav_pop(true);
}

int time_col_hit(bool h24, int x, int y, int scroll) {
  if (x < kTimeBoxX || x >= kTimeBoxX + kTimeBoxW) return -1;
  const int ty0 = kTimePanelY - scroll;
  if (y >= ty0 && y < ty0 + kTimeBoxH) {
    const int n = h24 ? 2 : 3;
    int cell = (int)(((int64_t)(x - kTimeBoxX) * n) / kTimeBoxW);
    if (cell < 0) cell = 0;
    if (cell >= n) cell = n - 1;
    return cell;
  }
  const int dy0 = kTimeDateY - scroll;
  if (y >= dy0 && y < dy0 + kTimeBoxH) {
    int cell = (int)(((int64_t)(x - kTimeBoxX) * 3) / kTimeBoxW);
    if (cell < 0) cell = 0;
    if (cell >= 3) cell = 2;
    return 3 + cell;
  }
  return -1;
}

int time_col_center_y(int col, int scroll) {
  return col <= 2 ? (kTimePanelY - scroll + kTimeBoxH / 2)
                  : (kTimeDateY - scroll + kTimeBoxH / 2);
}

void update_time_page(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  if (!st.time_init) init_time_state(app, page);
  HaloFinger &f = halo_finger;
  const int sc = sscroll(st);

  // A changed Time Zone setting (from its subpage) keeps the shown instant.
  {
    int32_t tz_now = hui_setting_get(HUI_SET_TZ_MINUTES);
    if (tz_now == HUI_VALUE_INVALID) tz_now = st.time_tz;
    const int new_tz = iclamp((int)tz_now, -720, 840);
    if (new_tz != st.time_tz) {
      const int64_t u = time_fields_to_unix(st.time_year, st.time_month, st.time_day, st.time_hour,
                                            st.time_min, st.time_tz);
      int y = st.time_year, mo = st.time_month, d = st.time_day, h = st.time_hour, mi = st.time_min;
      time_unix_to_fields(u, new_tz, y, mo, d, h, mi);
      st.time_year = iclamp(y, kTimeYearMin, kTimeYearMax);
      st.time_month = iclamp(mo, 1, 12);
      st.time_day = iclamp(d, 1, time_days_in_month(st.time_year, st.time_month));
      st.time_hour = iclamp(h, 0, 23);
      st.time_min = iclamp(mi, 0, 59);
      st.time_tz = new_tz;
      ui2_app_dirty(app);
    }
  }

  // Active wheel drag finishes first.
  if (st.time_col >= 0) {
    if (f.down && f.owner == &st) {
      const float p = st.time_p0 - ((f.y - f.y0) / (float)kTimeRowH);
      if (fabsf(p - st.time_p) > 0.001f) {
        st.time_p = p;
        ui2_app_dirty(app);
      }
    }
    if (f.released) {
      const int col = st.time_col;
      if (f.owner == &st) {
        if (f.tap) {
          const int center = time_col_center_y(col, sc);
          const int steps = (int)lroundf((f.y0 - (float)center) / (float)kTimeRowH);
          if (steps != 0) time_set_col(st, col, time_col_value(st, col) + steps);
        } else {
          time_set_col(st, col, (int)lroundf(st.time_p));
        }
      }
      st.time_col = -1;
      ui2_app_dirty(app);
    }
    return;
  }

  // Fixed Cancel / Save buttons (y 408..472; visuals y 416..464).
  const bool in_btn = f.y0 >= (float)(kTimeBtnY - 8) &&
                      f.y0 < (float)(kTimeBtnY + kTimeBtnH + 8);
  int btn = -1;
  if (f.down && !f.owner && in_btn) {
    if (f.x0 >= 0.0f && f.x0 < 180.0f) btn = 0;
    else if (f.x0 >= 180.0f && f.x0 <= 360.0f) btn = 1;
  }
  if (f.down && btn != st.pressed_btn) {
    st.pressed_btn = btn;
    if (btn >= 0) st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && st.pressed_btn >= 0) {
      const int b = st.pressed_btn;
      st.pressed_btn = -1;
      if (b == 0) {
        ui2_nav_pop(true);
        return;
      }
      if (b == 1) {
        save_time_page(app, page, st);
        return;
      }
    }
    st.pressed_btn = -1;
  }
  if (f.down && !f.released && in_btn && !f.owner) return;

  // Wheel press claims the finger before page scrolling.
  if (f.pressed && !f.owner && f.y0 >= 44.0f) {
    const int col = time_col_hit(st.time_24h != 0, (int)f.x0, (int)f.y0, sc);
    if (col >= 0 && halo_finger_claim(&st)) {
      st.time_col = col;
      st.time_p0 = (float)time_col_value(st, col);
      st.time_p = st.time_p0;
      st.pressed_row = -1;
      st.pressed_btn = -1;
      ui2_app_dirty(app);
      return;
    }
  }

  // Page scroll (wheels claim touches inside their boxes; side margins, gap
  // and card area scroll between the time box, date box and card).
  PageModel m;
  build_page_model(page, snap_of(page), st, m);
  st.max_scroll = (float)(m.bottom - kTimeViewportBottom);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);

  // Card rows (24-Hour Time switch, Time Zone).
  int row_hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    const ModelRow *mr = group_list_hit(m, (int)f.x0, (int)f.y0, s);
    if (mr && mr->id >= 0) row_hit = mr->id;
  }
  if (f.down && row_hit != st.pressed_row && st.pressed_btn < 0) {
    st.pressed_row = row_hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && st.pressed_row >= 0) {
      const int r = st.pressed_row;
      st.pressed_row = -1;
      if (r == 0) {
        st.time_24h = st.time_24h ? 0 : 1;
        switch_anim_start(st, "clock_24h", st.time_24h != 0);
        ui2_app_dirty(app);
      } else if (r == 1) {
        Ui2Launch l;
        l.mode = SM_TIMEZONE;
        copy_str(l.title, sizeof(l.title), "Time Zone");
        nav_row_push(page, r, UI2_SCR_SETTINGS, &l, true);
      }
    }
    st.pressed_row = -1;
  }
}

// ---------------------------------------------------------------------------
// Settings page models: each page's cards, row keys and geometry declared once.
// ---------------------------------------------------------------------------
int choice_setting_of_page(const Ui2Page &page) {
  if (page.screen == UI2_SCR_SETTINGS) {
    if (page.launch.mode == SM_RESUME) return HUI_SET_RESUME;
    if (page.launch.mode == SM_CHOICE) return page.launch.arg;
    return -1;
  }
  switch (page.screen) {
    case UI2_SCR_EQ: return page.launch.mode == 1 ? HUI_SET_EQ_PRESET : -1;
    case UI2_SCR_DSD: return HUI_SET_DSD_MODE;
    case UI2_SCR_FILTER: return HUI_SET_DAC_FILTER;
    case UI2_SCR_REPLAYGAIN: return HUI_SET_REPLAYGAIN;
    case UI2_SCR_REPEAT: return HUI_SET_REPEAT;
    case UI2_SCR_SLEEP: return HUI_SET_SLEEP_TIMER;
    case UI2_SCR_LANGUAGE: return HUI_SET_LANGUAGE;
    case UI2_SCR_BT: return page.launch.mode == 2 ? HUI_SET_BT_CODEC : -1;
    default: return -1;
  }
}

void build_choice_model(PageModel &m, const ViewSnap &v, uint8_t setting) {
  const char *sk = setting_key_name(setting);
  int ci = model_card(m, 40);
  if (v.flags & (VF_UNAVAIL | VF_DIS)) {
    char kb[SET_KEY_MAX];
    setting_row_key_suffix(kb, sizeof(kb), sk, (v.flags & VF_UNAVAIL) ? "unavailable" : "disabled");
    model_row(m, ci, kb, 0, 0);
  } else {
    int n = v.rows_n > 0 ? v.rows_n : 1;
    if (n > SET_MODEL_MAX_ROWS) n = SET_MODEL_MAX_ROWS;
    for (int i = 0; i < n; i++) {
      char kb[SET_KEY_MAX];
      if (setting == HUI_SET_SLEEP_TIMER && i < 6) {
        static const char *const sn[6] = {"off", "15min", "30min", "45min", "60min", "90min"};
        setting_row_key_suffix(kb, sizeof(kb), sk, i < 6 ? sn[i] : "opt");
      } else {
        setting_row_key(kb, sizeof(kb), sk, i);
      }
      model_row(m, ci, kb, i, i);
    }
  }
  ModelCard &mc = m.cards[ci];
  int nl = iclamp((int)v.foot_lines, 0, 2);
  if (nl > 0) model_card_foot(mc, nl, v.l1, v.l2);
  const int cb = mc.y + mc.n * 64 + 4;
  m.bottom = cb + (nl > 0 ? 48 + (nl - 1) * 19 : 12);
  m.trailing_y = cb;
}

void build_toggle_model(PageModel &m, const ViewSnap &v, uint8_t setting) {
  int ci = model_card(m, 40);
  model_row(m, ci, setting_key_name(setting), 0, 0);
  ModelCard &mc = m.cards[ci];
  int nl = iclamp((int)v.foot_lines, 0, 2);
  if (nl > 0) model_card_foot(mc, nl, v.l1, v.l2);
  const int cb = mc.y + mc.n * 64 + 4;
  m.bottom = cb + (nl > 0 ? 28 + (nl - 1) * 19 : 0) + 12;
  m.trailing_y = cb;
}

void build_confirm_model(PageModel &m, const ViewSnap &v, uint8_t setting) {
  const char *sk = setting_key_name(setting);
  int n = v.rows_n > 0 ? v.rows_n : 1;
  if (n > SET_MODEL_MAX_ROWS) n = SET_MODEL_MAX_ROWS;
  int ci = model_card(m, 121);
  for (int i = 0; i < n; i++) {
    char kb[SET_KEY_MAX];
    setting_row_key(kb, sizeof(kb), sk, i);
    model_row(m, ci, kb, i, i);
  }
  ModelCard &mc = m.cards[ci];
  int nl = iclamp((int)v.foot_lines, 0, 2);
  if (nl > 0) model_card_foot(mc, nl, v.l1, v.l2);
  m.bottom = mc.y + mc.n * 64 + 4;
  m.trailing_y = m.bottom;
}

void build_page_model(const Ui2Page &page, const ViewSnap &v, const SState &st, PageModel &m) {
  m = PageModel{};
  if (page.screen == UI2_SCR_SETTINGS) {
    const int mode = page.launch.mode;
    if (mode == SM_TOP || mode == SM_TOP_END) {
      static const char *const keys[7] = {"bluetooth", "wifi", "sound", "display", "library",
                                          "general", "switch_off"};
      static const int16_t snaps[7] = {0, 1, 2, 3, 4, 5, 6};
      static const int first[3] = {0, 2, 6};
      static const int count[3] = {2, 4, 1};
      int y = 40;
      for (int g = 0; g < 3; g++) {
        int ci = model_card(m, y);
        for (int i = 0; i < count[g]; i++) {
          int ri = first[g] + i;
          model_row(m, ci, keys[ri], snaps[ri], snaps[ri]);
        }
        y += count[g] * 64 + 11;
      }
      m.bottom = m.cards[m.ncards - 1].y + m.cards[m.ncards - 1].n * 64 + 4 + 12;
      m.trailing_y = m.cards[m.ncards - 1].y + m.cards[m.ncards - 1].n * 64 + 4;
      return;
    }
    if (mode == SM_SOUND) {
      static const char *const keys[15] = {
          "sound/equalizer", "sound/digital_filter", "sound/gain", "sound/volume_limit",
          "sound/balance", "sound/gapless", "sound/replay_gain", "sound/dsd_mode",
          "sound/stereo_width", "sound/listening_sliders", "sound/speed", "sound/fade_on_skip",
          "sound/headphone_eq", "sound/crossfeed", "sound/dsd_gain"};
      static const int first[5] = {0, 3, 6, 7, 12};
      static const int count[5] = {3, 3, 1, 5, 3};
      int y = 40;
      for (int g = 0; g < 5; g++) {
        int ci = model_card(m, y);
        for (int i = 0; i < count[g]; i++) {
          int ri = first[g] + i;
          model_row(m, ci, keys[ri], ri, ri);
        }
        y += count[g] * 64 + 11;
      }
      m.bottom = m.cards[m.ncards - 1].y + m.cards[m.ncards - 1].n * 64 + 4 + 12;
      m.trailing_y = m.cards[m.ncards - 1].y + m.cards[m.ncards - 1].n * 64 + 4;
      return;
    }
    if (mode == SM_SCREEN_SLEEP) {
      int ci = model_card(m, 177);
      model_row(m, ci, "screen_off", 0, 0);
      model_row(m, ci, "player_off", 1, 1);
      int ci2 = model_card(m, 316);
      model_row(m, ci2, "sleep_timer", 2, 2);
      model_row(m, ci2, "charging_light", 3, 3);
      int ci3 = model_card(m, 495, "Clock and idle page", 484);
      model_row(m, ci3, "wallpaper", 8, 8);
      model_row(m, ci3, "clock_face", 4, 4);
      model_row(m, ci3, "time_on_wake", 5, 5);
      model_row(m, ci3, "idle_screen", 6, 6);
      model_row(m, ci3, "clock_while_charging", 7, 7);
      m.bottom = 831;
      m.trailing_y = 819;
      return;
    }
    if (mode == SM_LIBRARY) {
      if (v.flags & VF_UNAVAIL) {
        int ci = model_card(m, 40);
        model_row(m, ci, "library/unavailable", 0, -1);
        m.bottom = 448;
        m.trailing_y = 108;
        return;
      }
      int ci = model_card(m, 73, "Memory card", 62);
      model_row(m, ci, "library/meter", -1, -2);
      model_row(m, ci, "library/free", 0, -1);
      model_row(m, ci, "library/music", 1, -1);
      int ci2 = model_card(m, 276);
      model_row(m, ci2, "library/auto_scan", 2, 0);
      m.bottom = 448;
      m.trailing_y = 352;
      return;
    }
    if (mode == SM_GENERAL) {
      static const char *const keys[12] = {
          "general/usb_mode", "general/language", "general/keys_screen_off",
          "general/headset_keys", "general/pause_on_unplug", "general/next_folder",
          "general/resume", "general/time", "general/about", "general/diagnostics",
          "general/reset_settings", "general/restart"};
      int ci = model_card(m, 40);
      for (int i = 0; i < 10; i++) model_row(m, ci, keys[i], i, i);
      int ci2 = model_card(m, 691);
      model_row(m, ci2, keys[10], 10, 10);
      model_row(m, ci2, keys[11], 11, 11);
      m.bottom = 835;
      m.trailing_y = 823;
      return;
    }
    if (mode == SM_SCREEN_OFF) {
      static const char *const keys[5] = {"screen_off/never", "screen_off/15s",
                                          "screen_off/30s", "screen_off/1min", "screen_off/5min"};
      int ci = model_card(m, 40);
      for (int i = 0; i < 5; i++) model_row(m, ci, keys[i], i, i);
      m.bottom = 40 + 5 * 64 + 4 + 12;
      m.trailing_y = 40 + 5 * 64 + 4;
      return;
    }
    if (mode == SM_IDLE_SCREEN) {
      static const char *const keys[4] = {"idle_screen/off", "idle_screen/cover",
                                          "idle_screen/clock", "idle_screen/wall"};
      int ci = model_card(m, 40);
      for (int i = 0; i < 4; i++) model_row(m, ci, keys[i], i, i);
      m.bottom = 40 + 4 * 64 + 4 + 12;
      m.trailing_y = 40 + 4 * 64 + 4;
      return;
    }
    if (mode == SM_TONE) {
      static const char *const keys[11] = {
          "tone_on", "tone_temperature", "tone_deep_bass", "tone_bass", "tone_thickness",
          "tone_vocal", "tone_female", "tone_sibilance_low", "tone_sibilance_high",
          "tone_impulse", "tone_air"};
      int n = v.rows_n > 0 ? v.rows_n : 11;
      if (n > SET_MODEL_MAX_ROWS) n = SET_MODEL_MAX_ROWS;
      int ci = model_card(m, 40);
      for (int i = 0; i < n; i++) model_row(m, ci, keys[i], i, i);
      m.bottom = 40 + 11 * 64 + 4 + 12;
      m.trailing_y = 40 + 11 * 64 + 4;
      return;
    }
    if (mode == SM_RESUME || mode == SM_CHOICE) {
      build_choice_model(m, v, (uint8_t)choice_setting_of_page(page));
      return;
    }
    return;  // sliders are not card-group pages
  }
  if (page.screen == UI2_SCR_STORAGE) {
    if (v.flags & VF_UNAVAIL) {
      int ci = model_card(m, 40);
      model_row(m, ci, "storage/unavailable", 0, -1);
      m.bottom = 536;
      m.trailing_y = 108;
      return;
    }
    int ci = model_card(m, 73, "Memory card", 62);
    model_row(m, ci, "library/meter", -1, -2);
    model_row(m, ci, "library/free", 0, -1);
    model_row(m, ci, "library/music", 1, -1);
    int ci2 = model_card(m, 307, "USB disk", 297);
    model_row(m, ci2, "storage/usb_disk", 3, -1);
    int ci3 = model_card(m, 413, "Internal storage", 403);
    model_row(m, ci3, "storage/internal", 4, -1);
    if (v.l2[0]) {
      ModelCard &mc = m.cards[ci3];
      mc.foot_lines = 1;
      mc.foot_y = 505;
      mc.foot1 = v.l2;
    }
    m.bottom = 536;
    m.trailing_y = 481;
    return;
  }
  if (page.screen == UI2_SCR_RESCAN) {
    int ci = model_card(m, 73, "Library", 62);
    model_row(m, ci, "rescan/auto_scan", 0, 0);
    model_row(m, ci, "rescan/start_stop", 1, 1);
    int ci2 = model_card(m, 212);
    model_row(m, ci2, "rescan/progress", 2, -1);
    model_row(m, ci2, "rescan/folder", 3, -1);
    m.trailing_y = 348;
    m.bottom = 448;
    return;
  }
  if (page.screen == UI2_SCR_ABOUT) {
    if (!(v.flags & VF_ABOUT_AVAIL)) {
      int ci = model_card(m, 40);
      model_row(m, ci, "about/unavailable", 0, -1);
      m.bottom = 120;
      m.trailing_y = 108;
      return;
    }
    int n = v.rows_n > 0 ? v.rows_n : 1;
    if (n > SET_MODEL_MAX_ROWS) n = SET_MODEL_MAX_ROWS;
    int ci = model_card(m, 40);
    for (int i = 0; i < n; i++) {
      char kb[SET_KEY_MAX];
      slug_key(kb, sizeof(kb), "about", v.rows[i].title);
      model_row(m, ci, kb, i, i);
    }
    ModelCard &mc = m.cards[ci];
    const int cb = mc.y + mc.n * 64 + 4;
    if (v.flags & VF_ABOUT_SYN) {
      mc.foot_lines = 1;
      mc.foot_y = (int16_t)(cb + 28);
      mc.foot1 = "Preview data (fake provider)";
    }
    m.bottom = cb + 12 + ((v.flags & VF_ABOUT_SYN) ? 24 + 19 : 0);
    m.trailing_y = cb;
    return;
  }
  if (page.screen == UI2_SCR_DIAG) {
    if (!(v.flags & VF_DIAG_AVAIL)) {
      int ci = model_card(m, 40);
      model_row(m, ci, "diag/unavailable", 0, -1);
      m.bottom = 120;
      m.trailing_y = 108;
      return;
    }
    static const char *const keys[12] = {
        "diag/battery", "diag/voltage", "diag/memory", "diag/cpu", "diag/fps", "diag/frames",
        "diag/present", "diag/uptime", "diag/time", "diag/buttons", "diag/led_test",
        "diag/sd_card"};
    static const char *const heads[3] = {"Power", "System", "Screen"};
    DiagLayout dl = diag_layout();
    for (int sec = 0; sec < 3; sec++) {
      int ci = model_card(m, dl.card_y[sec], heads[sec], dl.head_y[sec]);
      for (int j = 0; j < dl.rows[sec]; j++) {
        int gi = dl.first[sec] + j;
        model_row(m, ci, keys[gi], gi, gi);
      }
    }
    m.bottom = dl.bottom;
    m.trailing_y = dl.card_y[2] + dl.rows[2] * 64 + 4;
    return;
  }
  if (page.screen == UI2_SCR_TIME) {
    int ci = model_card(m, kTimeCardY);
    model_row(m, ci, "clock_24h", 0, 0);
    model_row(m, ci, "tz_minutes", 1, 1);
    m.bottom = kTimeContentBottom;
    m.trailing_y = kTimeCardY + 128 + 4;
    return;
  }
  if (page.screen == UI2_SCR_BT) {
    const int mode = page.launch.mode;
    if (mode == 2) {
      build_choice_model(m, v, HUI_SET_BT_CODEC);
      return;
    }
    if (mode == 1) {
      static const char *const keys[3] = {"bt/detail/connect", "bt/detail/forget",
                                          "bt/detail/sound_quality"};
      int n = v.rows_n > 0 ? v.rows_n : 1;
      if (n > 3) n = 3;
      int ci = model_card(m, 40);
      for (int i = 0; i < n; i++) {
        if (n == 1)
          model_row(m, ci, "bt/detail/unavailable", 0, 0);
        else
          model_row(m, ci, keys[i], i, i);
      }
      m.bottom = 40 + n * 64 + 4 + 12;
      m.trailing_y = 40 + n * 64 + 4;
      return;
    }
    if (!(v.flags & VF_BT_AVAIL)) {
      int ci = model_card(m, 40);
      model_row(m, ci, "bt/header", 0, 0);
      m.bottom = 120;
      m.trailing_y = 108;
      return;
    }
    int ci = model_card(m, 40);
    model_row(m, ci, "bt/header", 0, 0);
    if (!(v.flags & VF_BT_ON)) {
      m.bottom = 120;
      m.trailing_y = 108;
      return;
    }
    const int dev_n = v.list_n > 0 ? v.list_n : 1;
    const int top = list_top_for(st, dev_n);
    int visible = dev_n < kListRows ? dev_n : kListRows;
    if (visible < 1) visible = 1;
    int cl = model_card(m, kListRowY, "Devices", 132, kListCardH);
    for (int i = 0; i < visible; i++) {
      const int actual = top + i;
      char kb[SET_KEY_MAX];
      setting_row_key(kb, sizeof(kb), "bt/device", actual);
      if (actual < dev_n) model_row(m, cl, kb, 1 + actual, 10 + actual);
    }
    int cb = model_card(m, kBottomCardRowY);
    model_row(m, cb, "bt/sound_quality", 1 + dev_n, 5);
    ModelCard &mc = m.cards[cb];
    mc.foot_lines = 1;
    mc.foot_y = 434;
    mc.foot1 = "Visible as HiBy R3 Pro";
    m.bottom = 346 + 64 + 4 + 12;
    m.trailing_y = 414;
    return;
  }
  if (page.screen == UI2_SCR_WIFI) {
    if (!(v.flags & VF_WIFI_AVAIL)) {
      int ci = model_card(m, 40);
      model_row(m, ci, "wifi/header", 0, 0);
      m.bottom = 120;
      m.trailing_y = 108;
      return;
    }
    int ci = model_card(m, 40);
    model_row(m, ci, "wifi/header", 0, 0);
    if (!(v.flags & VF_WIFI_ON)) {
      m.bottom = 120;
      m.trailing_y = 108;
      return;
    }
    const int net_n = v.list_n > 0 ? v.list_n : 1;
    const int top = list_top_for(st, net_n);
    int visible = net_n < kListRows ? net_n : kListRows;
    if (visible < 1) visible = 1;
    int cl = model_card(m, kListRowY, "Networks", 132, kListCardH);
    for (int i = 0; i < visible; i++) {
      const int actual = top + i;
      char kb[SET_KEY_MAX];
      setting_row_key(kb, sizeof(kb), "wifi/net", actual);
      if (actual < net_n) model_row(m, cl, kb, 1 + actual, 10 + actual);
    }
    int cb = model_card(m, kBottomCardRowY);
    const int sw_base = 1 + net_n;
    model_row(m, cb, "wifi/airplay", sw_base, 5);
    model_row(m, cb, "wifi/dlna", sw_base + 1, 6);
    m.bottom = 346 + 128 + 4 + 12;
    m.trailing_y = 478;
    return;
  }
  if (page.screen == UI2_SCR_GAIN) {
    build_confirm_model(m, v, HUI_SET_GAIN);
    return;
  }
  if (page.screen == UI2_SCR_USB) {
    build_confirm_model(m, v, HUI_SET_USB_MODE);
    return;
  }
  if (page.screen == UI2_SCR_GAPLESS) {
    build_toggle_model(m, v, HUI_SET_GAPLESS);
    return;
  }
  if (page.screen == UI2_SCR_SHUFFLE) {
    build_toggle_model(m, v, HUI_SET_SHUFFLE);
    return;
  }
  const int cs = choice_setting_of_page(page);
  if (cs >= 0) build_choice_model(m, v, (uint8_t)cs);
}

// ---------------------------------------------------------------------------
// Screen ops dispatch
// ---------------------------------------------------------------------------
void refresh_view(Ui2App &app, Ui2Page &page) {
  memset(&g_snap_tmp, 0, sizeof(g_snap_tmp));
  const int screen = page.screen;
  if (screen == UI2_SCR_SETTINGS) {
    const int mode = page.launch.mode;
    if (mode == SM_TOP) refresh_settings_top(app);
    else if (mode == SM_SOUND) refresh_sound(app);
    else if (mode == SM_SCREEN_SLEEP) refresh_sleep(app);
    else if (mode == SM_LIBRARY) refresh_library(app, false);
    else if (mode == SM_GENERAL) refresh_general(app);
    else if (mode == SM_SCREEN_OFF) refresh_local_choice(kScreenOffOpts, 5, g_screen_off_choice);
    else if (mode == SM_IDLE_SCREEN) refresh_local_choice(kIdleScreenOpts, 4, g_idle_screen_choice);
    else if (mode == SM_PLAYER_OFF || mode == SM_TIMEZONE || mode == SM_SLIDER)
      refresh_slider(app, page);
    else if (mode == SM_RESUME) refresh_choice(app, HUI_SET_RESUME);
    else if (mode == SM_CHOICE) refresh_choice(app, (uint8_t)page.launch.arg);
    else if (mode == SM_TONE) refresh_tone(app);
  } else {
    switch (screen) {
      case UI2_SCR_EQ:
        if (page.launch.mode == 1) refresh_choice(app, HUI_SET_EQ_PRESET);
        else refresh_eq(app, page);
        break;
      case UI2_SCR_DSD: refresh_choice(app, HUI_SET_DSD_MODE); break;
      case UI2_SCR_GAIN: refresh_confirm(app, page); break;
      case UI2_SCR_FILTER: refresh_choice(app, HUI_SET_DAC_FILTER); break;
      case UI2_SCR_BALANCE:
      case UI2_SCR_VOLUME_MAX: refresh_slider(app, page); break;
      case UI2_SCR_GAPLESS: refresh_toggle(app, HUI_SET_GAPLESS); break;
      case UI2_SCR_REPLAYGAIN: refresh_choice(app, HUI_SET_REPLAYGAIN); break;
      case UI2_SCR_SHUFFLE: refresh_toggle(app, HUI_SET_SHUFFLE); break;
      case UI2_SCR_REPEAT: refresh_choice(app, HUI_SET_REPEAT); break;
      case UI2_SCR_USB: refresh_confirm(app, page); break;
      case UI2_SCR_BT: refresh_bt(app, page); break;
      case UI2_SCR_WIFI: refresh_wifi(app, page); break;
      case UI2_SCR_SLEEP: refresh_choice(app, HUI_SET_SLEEP_TIMER); break;
      case UI2_SCR_LANGUAGE: refresh_choice(app, HUI_SET_LANGUAGE); break;
      case UI2_SCR_STORAGE: refresh_library(app, true); break;
      case UI2_SCR_RESCAN: refresh_rescan(app); break;
      case UI2_SCR_ABOUT: refresh_about(app); break;
      case UI2_SCR_DIAG: refresh_diag(app); break;
      case UI2_SCR_TIME: refresh_time(app, page); break;
      default: break;
    }
  }
  ViewSnap &dst = snap_of(page);
  if (memcmp(&dst, &g_snap_tmp, sizeof(ViewSnap)) != 0) {
    memcpy(&dst, &g_snap_tmp, sizeof(ViewSnap));
    ui2_app_dirty(app);
  }
}

// The setting a page is for. It follows from the page alone, so nobody who opens one can forget it.
int setting_of_screen(int screen) {
  switch (screen) {
    case UI2_SCR_DSD:        return HUI_SET_DSD_MODE;
    case UI2_SCR_GAIN:       return HUI_SET_GAIN;
    case UI2_SCR_FILTER:     return HUI_SET_DAC_FILTER;
    case UI2_SCR_BALANCE:    return HUI_SET_BALANCE;
    case UI2_SCR_VOLUME_MAX: return HUI_SET_VOLUME_MAX;
    case UI2_SCR_REPLAYGAIN: return HUI_SET_REPLAYGAIN;
    case UI2_SCR_REPEAT:     return HUI_SET_REPEAT;
    case UI2_SCR_SHUFFLE:    return HUI_SET_SHUFFLE;
    case UI2_SCR_GAPLESS:    return HUI_SET_GAPLESS;
    case UI2_SCR_USB:        return HUI_SET_USB_MODE;
    case UI2_SCR_SLEEP:      return HUI_SET_SLEEP_TIMER;
    case UI2_SCR_LANGUAGE:   return HUI_SET_LANGUAGE;
    default:                 return -1;
  }
}

void state_enter(Ui2App &app, Ui2Page &page) {
  const int own = setting_of_screen(page.screen);
  if (own >= 0) page.launch.arg = own;
  SState &st = state_of(page);
  st = SState{};
  memset(&snap_of(page), 0, sizeof(ViewSnap));
  load_local_prefs();
  const int screen = page.screen;
  if (screen == UI2_SCR_SETTINGS) {
    const int mode = page.launch.mode;
    if (mode == SM_TOP_END) {
      page.launch.mode = SM_TOP;
      PageModel tm;
      build_page_model(page, snap_of(page), st, tm);
      st.max_scroll = (float)(tm.bottom - 480);
      if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
      st.scroll = st.max_scroll;
    } else if (mode == SM_PLAYER_OFF) {
      page.launch.arg = HUI_SET_IDLE_OFF_MIN;
    } else if (mode == SM_TIMEZONE) {
      page.launch.arg = HUI_SET_TZ_MINUTES;
    } else if (mode == SM_RESUME) {
      page.launch.arg = HUI_SET_RESUME;
    }
  } else if (screen == UI2_SCR_TIME) {
    init_time_state(app, page);
  } else if (screen == UI2_SCR_EQ) {
    st.eq_band = -1;
    st.eq_finger = false;
  } else if (screen == UI2_SCR_DSD || screen == UI2_SCR_FILTER || screen == UI2_SCR_REPLAYGAIN ||
             screen == UI2_SCR_REPEAT || screen == UI2_SCR_SLEEP || screen == UI2_SCR_LANGUAGE) {
    st.scroll = 0.0f;
  } else if (screen == UI2_SCR_USB || screen == UI2_SCR_GAIN) {
    const uint8_t id = (uint8_t)page.launch.arg;
    int32_t v = hui_setting_get(id);
    if (screen == UI2_SCR_USB && (v == HUI_VALUE_INVALID || v < 0 || v > 2)) {
      v = (int32_t)app.services.usb_mode;
      if (v < 0 || v > 2) v = 0;
    }
    if (v == HUI_VALUE_INVALID) v = 0;
    st.sel = iclamp((int)v, 0, 2);
    st.pressed_btn = -1;
  } else if (screen == UI2_SCR_BT) {
    refresh_bt_list(app);
    st.scanning = false;
  } else if (screen == UI2_SCR_WIFI) {
    refresh_wifi_list(app);
    st.scanning = false;
  } else if (screen == UI2_SCR_RESCAN) {
    hui_get_scan_status(&app.scan);
  } else if (screen == UI2_SCR_DIAG) {
    halo_diag_reset();
    halo_diag_read(&app.diag);
    app.diag_last_ms = halo_ms();
    app.diag_primed = true;
    halo_diag_keys_read(&app.keys);
    halo_diag_led_status(&app.led);
    st.keys_sig = diag_keys_sig(app.keys);
    st.led_sig = diag_led_sig(app.led);
    st.sig_init = true;
    DiagLayout dl = diag_layout();
    if (page.launch.mode == 1) {
      st.max_scroll = (float)(dl.bottom - 480);
      if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
      st.scroll = st.max_scroll;
      page.launch.mode = 0;
    }
  } else if (screen == UI2_SCR_STORAGE || screen == UI2_SCR_ABOUT ||
             screen == UI2_SCR_SLEEP || screen == UI2_SCR_LANGUAGE) {
    st.scroll = 0.0f;
  }
  refresh_view(app, page);
}

void ops_update(Ui2App &app, Ui2Page &page, float dt) {
  const int screen = page.screen;
  g_dt = dt;
  return_fade_update(app, state_of(page), halo_finger, dt);
  switch_anim_update(app, state_of(page), dt);
  if (screen == UI2_SCR_SETTINGS) {
    load_local_prefs();
    const int mode = page.launch.mode;
    if (mode == SM_TOP) update_settings_top(app, page, dt);
    else if (mode == SM_SOUND) update_sound_page(app, page, dt);
    else if (mode == SM_SCREEN_SLEEP) update_screen_sleep_page(app, page, dt);
    else if (mode == SM_LIBRARY) update_library_info(app, page, dt);
    else if (mode == SM_GENERAL) update_general_page(app, page, dt);
    else if (mode == SM_SCREEN_OFF)
      update_local_choice(app, page, kScreenOffOpts, 5, g_screen_off_choice);
    else if (mode == SM_IDLE_SCREEN)
      update_local_choice(app, page, kIdleScreenOpts, 4, g_idle_screen_choice);
    else if (mode == SM_PLAYER_OFF || mode == SM_TIMEZONE || mode == SM_SLIDER)
      update_slider_page(app, page, dt);
    else if (mode == SM_RESUME)
      update_choice_page(app, page, HUI_SET_RESUME, dt);
    else if (mode == SM_CHOICE)
      update_choice_page(app, page, (uint8_t)page.launch.arg, dt);
    else if (mode == SM_TONE)
      update_tone_page(app, page, dt);
    refresh_view(app, page);
    return;
  }
  switch (screen) {
    case UI2_SCR_EQ: update_eq(app, page, dt); break;
    case UI2_SCR_DSD: update_choice_page(app, page, HUI_SET_DSD_MODE, dt); break;
    case UI2_SCR_GAIN: update_confirm_choice(app, page, dt); break;
    case UI2_SCR_FILTER: update_choice_page(app, page, HUI_SET_DAC_FILTER, dt); break;
    case UI2_SCR_BALANCE: update_slider_page(app, page, dt); break;
    case UI2_SCR_VOLUME_MAX: update_slider_page(app, page, dt); break;
    case UI2_SCR_GAPLESS: update_toggle_page(app, page, HUI_SET_GAPLESS, dt); break;
    case UI2_SCR_REPLAYGAIN: update_choice_page(app, page, HUI_SET_REPLAYGAIN, dt); break;
    case UI2_SCR_SHUFFLE: update_toggle_page(app, page, HUI_SET_SHUFFLE, dt); break;
    case UI2_SCR_REPEAT: update_choice_page(app, page, HUI_SET_REPEAT, dt); break;
    case UI2_SCR_USB: update_confirm_choice(app, page, dt); break;
    case UI2_SCR_BT: update_bt_screen(app, page, dt); break;
    case UI2_SCR_WIFI: update_wifi_screen(app, page, dt); break;
    case UI2_SCR_SLEEP: update_choice_page(app, page, HUI_SET_SLEEP_TIMER, dt); break;
    case UI2_SCR_LANGUAGE: update_choice_page(app, page, HUI_SET_LANGUAGE, dt); break;
    case UI2_SCR_STORAGE: update_library_info(app, page, dt); break;
    case UI2_SCR_RESCAN: update_rescan(app, page, dt); break;
    case UI2_SCR_ABOUT: update_about(app, page, dt); break;
    case UI2_SCR_DIAG: update_diagnostics(app, page, dt); break;
    case UI2_SCR_TIME: update_time_page(app, page, dt); break;
    default: break;
  }
  refresh_view(app, page);
}

void ops_draw(Ui2App &app, Ui2Page &page) {
  // The top bar is drawn by the app; page content starts at y=32.
  if (hb.rows <= 0 || hb.y + hb.rows <= UI2_BAR_H) return;
  switch (page.screen) {
    case UI2_SCR_SETTINGS: {
      const int mode = page.launch.mode;
      if (mode == SM_TOP) draw_settings_top(app, page);
      else if (mode == SM_SOUND) draw_sound_page(app, page);
      else if (mode == SM_SCREEN_SLEEP) draw_screen_sleep_page(app, page);
      else if (mode == SM_LIBRARY) draw_library_info(app, page, false);
      else if (mode == SM_GENERAL) draw_general_page(app, page);
      else if (mode == SM_SCREEN_OFF || mode == SM_IDLE_SCREEN) draw_local_choice(app, page);
      else if (mode == SM_PLAYER_OFF || mode == SM_TIMEZONE || mode == SM_SLIDER)
        draw_slider_screen(app, page);
      else if (mode == SM_RESUME || mode == SM_CHOICE) draw_choice_page(app, page);
      else if (mode == SM_TONE) draw_tone_page(app, page);
      break;
    }
    case UI2_SCR_EQ: draw_eq(app, page); break;
    case UI2_SCR_DSD: draw_choice_page(app, page); break;
    case UI2_SCR_GAIN: draw_confirm_choice(app, page); break;
    case UI2_SCR_FILTER: draw_choice_page(app, page); break;
    case UI2_SCR_BALANCE: draw_slider_screen(app, page); break;
    case UI2_SCR_VOLUME_MAX: draw_slider_screen(app, page); break;
    case UI2_SCR_GAPLESS: draw_toggle_page(app, page, HUI_SET_GAPLESS); break;
    case UI2_SCR_REPLAYGAIN: draw_choice_page(app, page); break;
    case UI2_SCR_SHUFFLE: draw_toggle_page(app, page, HUI_SET_SHUFFLE); break;
    case UI2_SCR_REPEAT: draw_choice_page(app, page); break;
    case UI2_SCR_USB: draw_confirm_choice(app, page); break;
    case UI2_SCR_BT: draw_bt_screen(app, page); break;
    case UI2_SCR_WIFI: draw_wifi_screen(app, page); break;
    case UI2_SCR_SLEEP: draw_choice_page(app, page); break;
    case UI2_SCR_LANGUAGE: draw_choice_page(app, page); break;
    case UI2_SCR_STORAGE: draw_library_info(app, page, true); break;
    case UI2_SCR_RESCAN: draw_rescan(app, page); break;
    case UI2_SCR_ABOUT: draw_about(app, page); break;
    case UI2_SCR_DIAG: draw_diagnostics(app, page); break;
    case UI2_SCR_TIME: draw_time_page(app, page); break;
    default: break;
  }
}

void ops_leave(Ui2App &app, Ui2Page &page) {
  if (page.screen == UI2_SCR_DIAG) {
    HaloDiagLedStatus st;
    if (halo_diag_led_status(&st) == 0 && st.active) halo_diag_led_restore();
    halo_diag_led_status(&app.led);
  } else if (page.screen == UI2_SCR_SETTINGS && page.launch.mode == SM_TOP) {
    // Reset the per-visit power/restart/reset error state when leaving Settings.
    app.power_err_rc = 0;
    app.reboot_err_rc = 0;
    app.reset_err_rc = 0;
  } else if (page.screen == UI2_SCR_BT) {
    if (page.launch.mode == 0 && app.caps.bt) {
      hui_bt_scan(0);
      g_bt_was_scanning = false;
    }
  } else if (page.screen == UI2_SCR_WIFI) {
    SState &st = state_of(page);
    st.scanning = false;
    if (st.wifi_kb_active) {
      if (ui2_keyboard_is_open(app)) ui2_keyboard_close(app);
      wifi_kb_restore(app, page);
    }
  }
}

bool ops_back_blocked(Ui2App &app, Ui2Page &page) {
  (void)app;
  if (page.screen == UI2_SCR_VOLUME_MAX) {
    SState &st = state_of(page);
    return st.pending_val >= 0;
  }
  return false;
}

void ops_event(Ui2App &app, Ui2Page &page, const hui_event &ev) {
  const bool in_group = (page.screen >= UI2_SCR_SETTINGS && page.screen <= UI2_SCR_DIAG) ||
                        page.screen == UI2_SCR_TIME;
  switch (ev.type) {
    case HUI_EV_SCAN:
      if (page.screen == UI2_SCR_RESCAN || page.screen == UI2_SCR_SETTINGS ||
          page.screen == UI2_SCR_STORAGE)
        ui2_app_dirty(app);
      break;
    case HUI_EV_BT_LIST:
      if (page.screen == UI2_SCR_BT) {
        SState &bst = state_of(page);
        bst.scanning = false;
        refresh_bt_list(app);
        ui2_app_dirty(app);
      }
      break;
    case HUI_EV_WIFI_LIST:
      if (page.screen == UI2_SCR_WIFI) {
        SState &wst = state_of(page);
        wst.scanning = false;
        refresh_wifi_list(app);
        ui2_app_dirty(app);
      }
      break;
    case HUI_EV_SETTING:
    case HUI_EV_SERVICES:
    case HUI_EV_LIVE:
      if (in_group) ui2_app_dirty(app);
      break;
    default:
      break;
  }
  switch (ev.type) {
    case HUI_EV_SCAN:
    case HUI_EV_BT_LIST:
    case HUI_EV_WIFI_LIST:
    case HUI_EV_SETTING:
    case HUI_EV_SERVICES:
    case HUI_EV_LIVE:
      if (in_group) refresh_view(app, page);
      break;
    default:
      break;
  }
}

const Ui2ScreenOps kOps = {state_enter, ops_update, ops_draw, ops_leave, nullptr, ops_event,
                           nullptr, ops_back_blocked};

// ---------------------------------------------------------------------------
// Test-state helpers
// ---------------------------------------------------------------------------
int open_state(int screen, int mode = 0, const char *title = nullptr, int arg = 0) {
  Ui2Launch l;
  l.mode = mode;
  l.arg = arg;
  if (title) copy_str(l.title, sizeof(l.title), title);
  return ui2_nav_push(screen, &l, false);
}

void set_eq_bands(const int32_t *vals) {
  for (int i = 0; i < HUI_EQ_BANDS; i++)
    hui_setting_set((uint8_t)(HUI_SET_EQ_B0 + i), vals[i]);
}

// Test-state helpers for the simulated radios (state setup only, no UI logic
// tests here). A finish scan advances the fake provider by its 12 s search.
void test_radio_bt(Ui2App &app, bool on, bool scanning, bool finish) {
  if (!on) {
    if (hui_setting_get(HUI_SET_BT_ON) > 0 || app.services.bt != HUI_LINK_OFF)
      hui_bt_enable(0);
    g_bt_n = 0;
    ui2_refresh_services(app);
    return;
  }
  if (hui_setting_get(HUI_SET_BT_ON) <= 0) hui_bt_enable(1);
  ui2_refresh_services(app);
  if (scanning) {
    g_bt_n = 0;
    hui_bt_scan(1);
    if (finish) {
      hui_tick(12000);
      ui2_refresh_services(app);
      g_bt_n = 0;
      refresh_bt_list(app);
    }
  } else {
    g_bt_n = 0;
    refresh_bt_list(app);
  }
  ui2_refresh_services(app);
}

void test_radio_wifi(Ui2App &app, bool on, bool scanning, bool finish) {
  if (!on) {
    if (hui_setting_get(HUI_SET_WIFI_ON) > 0 || app.services.wifi != HUI_LINK_OFF)
      hui_wifi_enable(0);
    g_wifi_n = 0;
    ui2_refresh_services(app);
    return;
  }
  if (hui_setting_get(HUI_SET_WIFI_ON) <= 0) hui_wifi_enable(1);
  ui2_refresh_services(app);
  if (scanning) {
    g_wifi_n = 0;
    hui_wifi_scan();
    if (finish) {
      hui_tick(12000);
      ui2_refresh_services(app);
      g_wifi_n = 0;
      refresh_wifi_list(app);
    }
  } else {
    g_wifi_n = 0;
    refresh_wifi_list(app);
  }
  ui2_refresh_services(app);
}

}  // namespace

// ---------------------------------------------------------------------------
// Group entry points
// ---------------------------------------------------------------------------
const Ui2ScreenOps *ui2_group_settings_ops(int screen) {
  if ((screen >= UI2_SCR_SETTINGS && screen <= UI2_SCR_DIAG) || screen == UI2_SCR_TIME)
    return &kOps;
  return nullptr;
}

void ui2_group_settings_tick(Ui2App &app, float dt) {
  (void)dt;
  if (ui2_keyboard_is_open(app)) return;
  // Restore any open Wi-Fi password page (title/icon/heading/hint) as soon as
  // the keyboard closes, including during pop/push transitions when the page's
  // own update is skipped.
  const int depth = ui2_nav_depth();
  for (int i = 1; i <= depth; i++) {
    Ui2Page *p = ui2_nav_at(i);
    if (!p || p->screen != UI2_SCR_WIFI) continue;
    SState &st = state_of(*p);
    if (st.wifi_kb_active) wifi_kb_restore(app, *p);
  }
}

// Host test hook for the return-row blue fade. Returns 1 while a fade is active
// on the top settings-group page and writes the row id and blue amount (0..1);
// 0 otherwise. Not drawn and not a touch control.
extern "C" int ui2_settings_test_fade(int *row, float *fade) {
  Ui2Page *top = ui2_nav_top();
  if (!top) return 0;
  const int screen = top->screen;
  if (!((screen >= UI2_SCR_SETTINGS && screen <= UI2_SCR_DIAG) || screen == UI2_SCR_TIME))
    return 0;
  SState &st = state_of(*top);
  if (!st.fade_active) return 0;
  if (row) *row = st.fade_row;
  if (fade) *fade = return_fade_amount(st);
  return 1;
}

// UI3 7.3 #7: the app asks whether the top page's bar must be dimmed with a
// dialog (the volume-limit confirmation dims y32..479 only today). Weak call
// to add in ui2_app.cpp page_bar_dimmed():
//   if (ui2_group_settings_bar_dimmed) dim |= ui2_group_settings_bar_dimmed(app, page);
extern "C" int ui2_group_settings_bar_dimmed(const Ui2App &app, const Ui2Page &page) {
  (void)app;
  const bool slider = page.screen == UI2_SCR_VOLUME_MAX ||
                      (page.screen == UI2_SCR_SETTINGS && page.launch.mode == SM_SLIDER &&
                       (uint8_t)page.launch.arg == HUI_SET_VOLUME_MAX);
  if (!slider) return 0;
  const Ui2Page *top = ui2_nav_top();
  if (top && top != &page) return 0;
  return cstate_of(page).pending_val >= 0 ? 1 : 0;
}

// Read-only row lookup for host tests: finds a row by stable key on the
// current top settings page and writes its screen rectangle (scroll applied;
// x 8..351, 64 high; y can be offscreen when scrolled away). Returns 1 when
// the key exists on this page, 0 otherwise.
extern "C" int ui2_settings_test_row_rect(const char *key, int *x, int *y, int *w, int *h) {
  if (!key) return 0;
  Ui2Page *top = ui2_nav_top();
  if (!top) return 0;
  const int screen = top->screen;
  if (!((screen >= UI2_SCR_SETTINGS && screen <= UI2_SCR_DIAG) || screen == UI2_SCR_TIME))
    return 0;
  SState &st = state_of(*top);
  PageModel m;
  build_page_model(*top, snap_of(*top), st, m);
  for (int i = 0; i < m.nrows; i++) {
    if (strcmp(m.rows[i].key, key) == 0) {
      if (x) *x = 8;
      if (y) *y = (int)m.rows[i].y - sscroll(st);
      if (w) *w = 344;
      if (h) *h = 64;
      return 1;
    }
  }
  return 0;
}

int ui2_group_settings_test_state(Ui2App &app, const char *name) {
  if (!name) return -1;

  // --- Settings and subpages ------------------------------------------------
  if (strcmp(name, "settings") == 0 || strcmp(name, "settings_cards") == 0)
    return open_state(UI2_SCR_SETTINGS);
  if (strcmp(name, "settings_end") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_TOP_END, "Settings");
  if (strcmp(name, "settings_sound") == 0 || strcmp(name, "sound") == 0 ||
      strcmp(name, "sound_page") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_SOUND, "Sound");
  // sound_middle: the last rows of the card with DSD Mode to Fade on Skip at the lower edge
  const bool sound_mid = strcmp(name, "sound_middle") == 0;
  if (sound_mid || strcmp(name, "sound_bottom") == 0 || strcmp(name, "sound_end") == 0 ||
      strcmp(name, "settings_sound_bottom") == 0) {
    int rc = open_state(UI2_SCR_SETTINGS, SM_SOUND, "Sound");
    if (rc == 0) {
      Ui2Page *top = ui2_nav_top();
      if (top && top->screen == UI2_SCR_SETTINGS && top->launch.mode == SM_SOUND) {
        SState &st = state_of(*top);
        PageModel sm;
        build_page_model(*top, snap_of(*top), st, sm);
        float ms = (float)(sm.bottom - 480);
        if (ms < 0.0f) ms = 0.0f;
        st.max_scroll = ms;
        st.scroll = sound_mid ? 377.0f : ms;
        ui2_app_dirty(app);
        halo_damage_all();
      }
    }
    return rc;
  }
  if (strcmp(name, "settings_screen") == 0 || strcmp(name, "screen_sleep") == 0 ||
      strcmp(name, "screen_and_sleep") == 0 || strcmp(name, "slider_page") == 0) {
    if (strcmp(name, "slider_page") == 0) {
      app.brightness = 70;
      halo_system_brightness_set((70 * 255 + 50) / 100);
    }
    return open_state(UI2_SCR_SETTINGS, SM_SCREEN_SLEEP, "Screen and Sleep");
  }
  if (strcmp(name, "settings_library") == 0 || strcmp(name, "library_info") == 0 ||
      strcmp(name, "info_page") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_LIBRARY, "Library");
  if (strcmp(name, "settings_general") == 0 || strcmp(name, "general") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_GENERAL, "General");
  if (strcmp(name, "screen_off") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_SCREEN_OFF, "Screen Off");
  if (strcmp(name, "player_off") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_PLAYER_OFF, "Player Off");
  if (strcmp(name, "resume") == 0 || strcmp(name, "general_resume") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_RESUME, "Resume");
  if (strcmp(name, "stereo_width") == 0 || strcmp(name, "sound_width") == 0 ||
      strcmp(name, "width") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_SLIDER, "Stereo Width", HUI_SET_WIDTH);
  if (strcmp(name, "speed") == 0 || strcmp(name, "sound_speed") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_SLIDER, "Speed", HUI_SET_SPEED);
  if (strcmp(name, "fade_on_skip") == 0 || strcmp(name, "fade_ms") == 0 ||
      strcmp(name, "sound_fade") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_SLIDER, "Fade on Skip", HUI_SET_FADE_MS);
  if (strcmp(name, "listening_sliders") == 0 || strcmp(name, "tone") == 0 ||
      strcmp(name, "tone_page") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_TONE, "Listening Sliders");
  if (strcmp(name, "headphone_eq") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_CHOICE, "Headphone EQ", HUI_SET_HEADPHONE_EQ);
  if (strcmp(name, "crossfeed") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_CHOICE, "Crossfeed", HUI_SET_CROSSFEED);
  if (strcmp(name, "dsd_gain") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_CHOICE, "DSD Gain", HUI_SET_DSD_GAIN);
  if (strcmp(name, "tone_slider") == 0 || strcmp(name, "tone_temperature") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_SLIDER, "Temperature", HUI_SET_TONE_0);
  if (strcmp(name, "time_zone") == 0 || strcmp(name, "timezone") == 0)
    return open_state(UI2_SCR_SETTINGS, SM_TIMEZONE, "Time Zone");
  if (strcmp(name, "time") == 0 || strcmp(name, "date_time") == 0 ||
      strcmp(name, "date_and_time") == 0 || strcmp(name, "settings_time") == 0 ||
      strcmp(name, "time_wheel") == 0 || strcmp(name, "time_page") == 0)
    return open_state(UI2_SCR_TIME, 0, "Time");
  if (strcmp(name, "time_12h") == 0) {
    hui_setting_set(HUI_SET_CLOCK_24H, 0);
    return open_state(UI2_SCR_TIME, 0, "Time");
  }
  if (strcmp(name, "time_24h") == 0) {
    hui_setting_set(HUI_SET_CLOCK_24H, 1);
    return open_state(UI2_SCR_TIME, 0, "Time");
  }

  if (strcmp(name, "settings_confirm_off") == 0 ||
      strcmp(name, "settings_switch_off_confirm") == 0 || strcmp(name, "confirm_power_off") == 0 ||
      strcmp(name, "dialog_switch_off") == 0 || strcmp(name, "settings_error_off") == 0) {
    int rc = open_state(UI2_SCR_SETTINGS, SM_TOP_END, "Settings");
    app.confirm_action = UI2_CONFIRM_POWER_OFF;
    app.confirm_shown_action = UI2_CONFIRM_POWER_OFF;
    app.confirm_anim = 1.0f;
    app.arm_confirm = 0;
    app.confirm_err_rc = strcmp(name, "settings_error_off") == 0 ? HUI_ERR_UNSUPP : 0;
    if (app.confirm_err_rc) app.power_err_rc = app.confirm_err_rc;
    ui2_app_dirty(app);
    return rc;
  }
  if (strcmp(name, "settings_confirm_restart") == 0 ||
      strcmp(name, "settings_restart_confirm") == 0 || strcmp(name, "confirm_reboot") == 0 ||
      strcmp(name, "settings_error_restart") == 0) {
    int rc = open_state(UI2_SCR_SETTINGS, SM_TOP_END, "Settings");
    app.confirm_action = UI2_CONFIRM_REBOOT;
    app.confirm_shown_action = UI2_CONFIRM_REBOOT;
    app.confirm_anim = 1.0f;
    app.arm_confirm = 0;
    app.confirm_err_rc = strcmp(name, "settings_error_restart") == 0 ? HUI_ERR_IO : 0;
    if (app.confirm_err_rc) app.reboot_err_rc = app.confirm_err_rc;
    ui2_app_dirty(app);
    return rc;
  }
  if (strcmp(name, "settings_confirm_reset") == 0 || strcmp(name, "confirm_reset") == 0 ||
      strcmp(name, "reset_settings_confirm") == 0 || strcmp(name, "settings_error_reset") == 0) {
    int rc = open_state(UI2_SCR_SETTINGS, SM_TOP_END, "Settings");
    app.confirm_action = UI2_CONFIRM_RESET_SETTINGS;
    app.confirm_shown_action = UI2_CONFIRM_RESET_SETTINGS;
    app.confirm_anim = 1.0f;
    app.arm_confirm = 0;
    app.confirm_err_rc = strcmp(name, "settings_error_reset") == 0 ? HUI_ERR_IO : 0;
    if (app.confirm_err_rc) app.reset_err_rc = app.confirm_err_rc;
    ui2_app_dirty(app);
    return rc;
  }

  // --- Equalizer ------------------------------------------------------------
  if (strcmp(name, "eq") == 0 || strcmp(name, "eq_bands") == 0 || strcmp(name, "equalizer") == 0) {
    static const int32_t mock_vals[10] = {50, 40, 20, 0, -20, -10, 10, 30, 40, 30};
    hui_setting_set(HUI_SET_EQ_ON, 1);
    set_eq_bands(mock_vals);
    return open_state(UI2_SCR_EQ);
  }
  if (strcmp(name, "eq_center") == 0) {
    const int32_t z[HUI_EQ_BANDS] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    hui_setting_set(HUI_SET_EQ_ON, 1);
    set_eq_bands(z);
    return open_state(UI2_SCR_EQ);
  }
  if (strcmp(name, "eq_curve") == 0) {
    static const int32_t vals[10] = {70, 45, 20, 0, -20, -45, -70, -30, 10, 50};
    hui_setting_set(HUI_SET_EQ_ON, 1);
    set_eq_bands(vals);
    return open_state(UI2_SCR_EQ);
  }
  if (strcmp(name, "eq_off") == 0) {
    hui_setting_set(HUI_SET_EQ_ON, 0);
    return open_state(UI2_SCR_EQ);
  }
  if (strcmp(name, "eq_on") == 0) {
    hui_setting_set(HUI_SET_EQ_ON, 1);
    return open_state(UI2_SCR_EQ);
  }
  if (strcmp(name, "eq_presets") == 0 || strcmp(name, "eq_preset") == 0)
    return open_state(UI2_SCR_EQ, 1, "Presets");
  if (strcmp(name, "eq_drag") == 0 || strcmp(name, "equalizer_drag") == 0) {
    static const int32_t mock_vals[10] = {50, 40, 20, 0, -20, -10, 10, 30, 40, 30};
    hui_setting_set(HUI_SET_EQ_ON, 1);
    set_eq_bands(mock_vals);
    hui_setting_set(HUI_SET_EQ_B2, 25);
    int rc = open_state(UI2_SCR_EQ);
    Ui2Page *top = ui2_nav_top();
    if (top && top->screen == UI2_SCR_EQ) {
      SState &st = state_of(*top);
      st.eq_band = 2;
      st.eq_finger = false;
      ui2_app_dirty(app);
      halo_damage_all();
    }
    return rc;
  }

  // --- Simple sound / system screens ---------------------------------------
  if (strcmp(name, "disabled_dsd") == 0 || strcmp(name, "dsd_mode") == 0 || strcmp(name, "dsd") == 0)
    return open_state(UI2_SCR_DSD, 0, "DSD Mode", HUI_SET_DSD_MODE);
  if (strcmp(name, "gain") == 0 || strcmp(name, "gain_confirm") == 0)
    return open_state(UI2_SCR_GAIN, 0, "Gain", HUI_SET_GAIN);
  if (strcmp(name, "gain_high") == 0) {
    hui_setting_set(HUI_SET_GAIN, 1);
    return open_state(UI2_SCR_GAIN, 0, "Gain", HUI_SET_GAIN);
  }
  if (strcmp(name, "filter") == 0 || strcmp(name, "digital_filter") == 0 ||
      strcmp(name, "choice_page") == 0)
    return open_state(UI2_SCR_FILTER, 0, "Digital Filter", HUI_SET_DAC_FILTER);
  if (strcmp(name, "balance") == 0)
    return open_state(UI2_SCR_BALANCE, 0, "Balance", HUI_SET_BALANCE);
  if (strcmp(name, "balance_left") == 0) {
    hui_setting_set(HUI_SET_BALANCE, -5);
    return open_state(UI2_SCR_BALANCE, 0, "Balance", HUI_SET_BALANCE);
  }
  if (strcmp(name, "max_volume") == 0 || strcmp(name, "volume_max") == 0 ||
      strcmp(name, "volume_limit") == 0 || strcmp(name, "max_volume_confirm") == 0)
    return open_state(UI2_SCR_VOLUME_MAX, 0, "Max Volume", HUI_SET_VOLUME_MAX);
  if (strcmp(name, "volume_limit_confirm") == 0) {
    int rc = open_state(UI2_SCR_VOLUME_MAX, 0, "Max Volume", HUI_SET_VOLUME_MAX);
    Ui2Page *top = ui2_nav_top();
    if (top && top->screen == UI2_SCR_VOLUME_MAX) {
      SState &st = state_of(*top);
      st.pending_val = 85;
      st.preview = 0.85f;
      st.preview_val = 85;
      st.modal_arm = -1;
      halo_damage_all();
    }
    return rc;
  }
  if (strcmp(name, "gapless") == 0)
    return open_state(UI2_SCR_GAPLESS, 0, "Gapless", HUI_SET_GAPLESS);
  if (strcmp(name, "replaygain") == 0 || strcmp(name, "replay_gain") == 0)
    return open_state(UI2_SCR_REPLAYGAIN, 0, "Replay Gain", HUI_SET_REPLAYGAIN);
  if (strcmp(name, "shuffle") == 0)
    return open_state(UI2_SCR_SHUFFLE, 0, "Shuffle", HUI_SET_SHUFFLE);
  if (strcmp(name, "repeat") == 0)
    return open_state(UI2_SCR_REPEAT, 0, "Repeat", HUI_SET_REPEAT);

  // --- Connections ----------------------------------------------------------
  if (strcmp(name, "usb_mode") == 0 || strcmp(name, "disabled_usb") == 0 ||
      strcmp(name, "usb_confirm") == 0)
    return open_state(UI2_SCR_USB, 0, "USB Mode", HUI_SET_USB_MODE);
  if (strcmp(name, "bluetooth") == 0 || strcmp(name, "disabled_bt") == 0 ||
      strcmp(name, "bluetooth_off") == 0 || strcmp(name, "bt_off") == 0) {
    test_radio_bt(app, false, false, false);
    return open_state(UI2_SCR_BT);
  }
  if (strcmp(name, "bt_scanning") == 0 || strcmp(name, "bluetooth_scanning") == 0) {
    test_radio_bt(app, true, true, false);
    return open_state(UI2_SCR_BT);
  }
  if (strcmp(name, "bt_results") == 0 || strcmp(name, "bt_list") == 0 ||
      strcmp(name, "bt_on") == 0 || strcmp(name, "bluetooth_on") == 0) {
    test_radio_bt(app, true, true, true);
    return open_state(UI2_SCR_BT);
  }
  if (strcmp(name, "bt_connected") == 0) {
    test_radio_bt(app, true, true, true);
    if (g_bt_n > 0) {
      for (int i = 0; i < g_bt_n; i++) {
        if (!g_bt[i].audio) continue;
        hui_tick(2);
        hui_bt_pair(g_bt[i].addr);  // pair connects by itself
        break;
      }
      ui2_refresh_services(app);
      g_bt_n = 0;
      refresh_bt_list(app);
    }
    return open_state(UI2_SCR_BT);
  }
  if (strcmp(name, "bt_detail") == 0 || strcmp(name, "bluetooth_devices") == 0) {
    test_radio_bt(app, true, true, true);
    if (g_bt_n == 0) return open_state(UI2_SCR_BT);
    copy_str(g_bt_detail_addr, sizeof(g_bt_detail_addr), g_bt[0].addr);
    copy_str(g_bt_detail_name, sizeof(g_bt_detail_name), g_bt[0].name);
    g_bt_detail_audio = g_bt[0].audio != 0;
    return open_state(UI2_SCR_BT, 1, g_bt[0].name[0] ? g_bt[0].name : g_bt[0].addr);
  }
  if (strcmp(name, "bt_codec") == 0 || strcmp(name, "sound_quality") == 0)
    return open_state(UI2_SCR_BT, 2, "Sound Quality");
  if (strcmp(name, "wifi") == 0 || strcmp(name, "disabled_wifi") == 0 ||
      strcmp(name, "wifi_off") == 0) {
    test_radio_wifi(app, false, false, false);
    return open_state(UI2_SCR_WIFI);
  }
  if (strcmp(name, "wifi_scan") == 0 || strcmp(name, "wifi_scanning") == 0) {
    test_radio_wifi(app, true, true, false);
    return open_state(UI2_SCR_WIFI);
  }
  if (strcmp(name, "wifi_results") == 0 || strcmp(name, "wifi_list") == 0 ||
      strcmp(name, "wifi_on") == 0) {
    test_radio_wifi(app, true, true, true);
    return open_state(UI2_SCR_WIFI);
  }
  if (strcmp(name, "wifi_connected") == 0) {
    test_radio_wifi(app, true, true, true);
    hui_wifi_connect("Home", "");
    ui2_refresh_services(app);
    g_wifi_n = 0;
    refresh_wifi_list(app);
    return open_state(UI2_SCR_WIFI);
  }
  if (strcmp(name, "wifi_keyboard") == 0 || strcmp(name, "wifi_password") == 0) {
    test_radio_wifi(app, true, true, true);
    int rc = open_state(UI2_SCR_WIFI);
    if (rc != 0) return rc;
    char ssid[33];
    copy_str(ssid, sizeof(ssid), "Attic");
    for (int i = 0; i < g_wifi_n; i++) {
      if (g_wifi[i].secured && !g_wifi[i].saved) {
        copy_str(ssid, sizeof(ssid), g_wifi[i].ssid);
        break;
      }
    }
    Ui2Page *page = ui2_nav_top();
    if (page && page->screen == UI2_SCR_WIFI)
      wifi_kb_open_password(app, *page, ssid);
    else {
      copy_str(g_wifi_ssid, sizeof(g_wifi_ssid), ssid);
      ui2_keyboard_open(app, "Password", "", 32, wifi_kb_done);
    }
    return rc;
  }

  // --- Time / language / storage / rescan -----------------------------------
  if (strcmp(name, "sleep_timer") == 0)
    return open_state(UI2_SCR_SLEEP, 0, "Sleep Timer", HUI_SET_SLEEP_TIMER);
  if (strcmp(name, "language") == 0)
    return open_state(UI2_SCR_LANGUAGE, 0, "Language", HUI_SET_LANGUAGE);
  if (strcmp(name, "storage") == 0 || strcmp(name, "disabled_storage") == 0 ||
      strcmp(name, "storage_info") == 0)
    return open_state(UI2_SCR_STORAGE);
  if (strcmp(name, "rescan") == 0 || strcmp(name, "scan_auto") == 0)
    return open_state(UI2_SCR_RESCAN);
  if (strcmp(name, "rescan_running") == 0 || strcmp(name, "scan_running") == 0 ||
      strcmp(name, "scanning_rescan") == 0) {
    int rc = open_state(UI2_SCR_RESCAN);
    hui_scan(1);
    hui_get_scan_status(&app.scan);
    ui2_app_dirty(app);
    return rc;
  }
  if (strcmp(name, "rescan_idle") == 0) {
    hui_scan_cancel();
    return open_state(UI2_SCR_RESCAN);
  }
  if (strcmp(name, "about") == 0 || strcmp(name, "disabled_about") == 0 ||
      strcmp(name, "about_page") == 0)
    return open_state(UI2_SCR_ABOUT);

  // --- Diagnostics ----------------------------------------------------------
  if (strcmp(name, "diagnostics") == 0 || strcmp(name, "disabled_diagnostics") == 0)
    return open_state(UI2_SCR_DIAG);
  if (strcmp(name, "diagnostics_lower") == 0 || strcmp(name, "diagnostics_buttons") == 0 ||
      strcmp(name, "diagnostics_led") == 0 || strcmp(name, "diagnostics_sd") == 0 ||
      strcmp(name, "diagnostics_buttons_led_sd") == 0 || strcmp(name, "diagnostics_rows") == 0) {
    return open_state(UI2_SCR_DIAG, 1, "Diagnostics");
  }
  if (strcmp(name, "diagnostics_led_active") == 0) {
    int rc = open_state(UI2_SCR_DIAG, 1, "Diagnostics");
    HaloDiagLedStatus st;
    if (halo_diag_led_status(&st) == 0 && !st.active) halo_diag_led_start();
    halo_diag_led_status(&app.led);
    ui2_app_dirty(app);
    return rc;
  }
  return -1;
}
