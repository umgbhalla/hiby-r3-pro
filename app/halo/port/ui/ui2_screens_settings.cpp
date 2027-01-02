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
  SM_PLAYER_OFF = 15
};

// Row end elements.
enum { END_NONE = 0, END_ARROW, END_SWITCH, END_CHECK, END_GO, END_NET };

struct RowSpec {
  const char *title = nullptr;
  const char *sub = nullptr;
  int end = END_NONE;
  bool on = false;
  bool disabled = false;
  bool selected = false;
  bool pressed = false;
  bool blue = false;
  int title_x = 20;
  int align = 0;
  int max_w = 0;
  int title_dy = 0;
  const char *lock = nullptr;
  const char *wifi = nullptr;
  char sub_buf[192] = {0};
  void set_sub(const char *v) {
    copy_str(sub_buf, sizeof(sub_buf), v);
    sub = sub_buf;
  }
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

  // Periodic list refresh.
  uint32_t refresh_ms = 0;

  // Diagnostics drawn-state signatures (keys + LED live changes).
  uint32_t keys_sig = 0;
  uint32_t led_sig = 0;
  bool sig_init = false;
};

SState g_states[UI2_MAX_DEPTH + 2];

SState &state_of(Ui2Page &p) {
  Ui2App &a = ui2_app();
  int idx = (int)(&p - &a.pages[0]);
  if (idx < 0 || idx > UI2_MAX_DEPTH) idx = 0;
  return g_states[idx];
}

// Bluetooth / Wi-Fi list caches (single UI thread; one page uses them at a time).
hui_bt_device g_bt[8];
int g_bt_n = 0;
uint32_t g_bt_refresh_ms = 0;
hui_wifi_net g_wifi[12];
int g_wifi_n = 0;
uint32_t g_wifi_refresh_ms = 0;
char g_bt_detail_addr[18] = {0};
char g_bt_detail_name[64] = {0};
char g_wifi_ssid[33] = {0};

// Local Screen Off / Player Off choices (persisted; brightness uses halo_system).
int g_screen_off_choice = 2;
int g_player_off_choice = 2;
bool g_local_prefs_loaded = false;

const char *const kScreenOffOpts[5] = {"Off", "After 15 seconds", "After 30 seconds",
                                       "After 1 minute", "After 5 minutes"};
const int kScreenOffMs[5] = {0, 15000, 30000, 60000, 300000};
const char *const kPlayerOffOpts[5] = {"Off", "After 1 minute", "After 5 minutes",
                                       "After 15 minutes", "After 30 minutes"};

void load_local_prefs() {
  if (g_local_prefs_loaded) return;
  g_local_prefs_loaded = true;
  int32_t v = 0;
  if (halo_prefs_get_i32("display/screen_off_choice", &v)) g_screen_off_choice = iclamp((int)v, 0, 4);
  if (halo_prefs_get_i32("display/player_off_choice", &v)) g_player_off_choice = iclamp((int)v, 0, 4);
}

// ---------------------------------------------------------------------------
// Scroll / press helpers
// ---------------------------------------------------------------------------
void scroll_press(SState &st, const HaloFinger &f) {
  if (f.pressed && !f.owner) {
    st.touch_y0 = f.y0;
    st.last_y = f.y0;
    st.drag_scroll = false;
  }
}

bool scroll_move(SState &st, HaloFinger &f, float max_scroll) {
  if (!f.down) {
    st.drag_scroll = false;
    return false;
  }
  if (!st.drag_scroll && !f.dragging) st.last_y = f.y;
  if (!st.drag_scroll && f.dragging && f.drag_start && !f.owner && !f.horiz &&
      st.touch_y0 >= 44.0f) {
    if (halo_finger_claim(&st)) {
      st.drag_scroll = true;
      st.last_y = f.y;
    }
  }
  if (st.drag_scroll) {
    if (f.owner == &st) {
      const float dy = f.y - st.last_y;
      st.last_y = f.y;
      if (dy != 0.0f) {
        float ns = st.scroll - dy;
        if (ns < 0.0f) ns = 0.0f;
        if (ns > max_scroll) ns = max_scroll;
        ns = (float)lroundf(ns);
        if (ns != st.scroll) {
          st.scroll = ns;
          return true;
        }
      }
    } else {
      st.drag_scroll = false;
    }
  }
  return false;
}

int sscroll(const SState &st) { return (int)lroundf(st.scroll); }

// Row index of a card group at scrolled row y (groups use row_y - scroll + i*64).
int group_hit(int x, int y, int first_row_y, int nrows, int scroll) {
  if (x < 8 || x >= 352) return -1;
  const int top = first_row_y - scroll;
  if (y < top || y >= top + nrows * 64) return -1;
  return (y - top) / 64;
}

void draw_switch_at(int x, int y, bool on, bool disabled) {
  if (disabled) {
    ui2_pic_draw_name_a("switch_off", x, y, 128);
    ui2_text_style_a(UI2_TS_SWITCH_OFF, "OFF", x + 41, y + 22, 1, 40, 0.5f);
  } else {
    ui2_switch_draw(x, y, on, true);
  }
}

bool band_touches(int y, int h) {
  const int y0 = hb.y;
  const int y1 = hb.y + hb.rows - 1;
  return !(y + h < y0 || y > y1);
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
  if (r.title && r.title[0]) {
    Ui2TextStyle ts = UI2_TS_ROW;
    if (r.disabled) ts = UI2_TS_ROW_OFF;
    else if (pressed) ts = UI2_TS_ROW_SEL;
    else if (r.blue || r.selected) ts = UI2_TS_ROW_BLUE;
    ui2_text_style(ts, r.title, r.title_x, ty, r.align, max_w);
  }
  if (has_sub) {
    const int sx = r.align == 1 ? 180 : 20;
    const int sa = r.align;
    if (r.disabled)
      ui2_text_style_a(UI2_TS_SUB, r.sub, sx, yy + 50, sa, max_w, 0.55f);
    else if (pressed)
      ui2_text_style(UI2_TS_SUB_SEL, r.sub, sx, yy + 50, sa, max_w);
    else
      ui2_text_style(UI2_TS_SUB, r.sub, sx, yy + 50, sa, max_w);
  }
  switch (r.end) {
    case END_ARROW:
      if (!r.disabled) ui2_row_arrow(328, yy + 22, pressed);
      break;
    case END_SWITCH:
      draw_switch_at(280, yy + 14, r.on, r.disabled);
      break;
    case END_CHECK:
      if (r.selected && !r.disabled) ui2_pic_draw_name("check_blue", 318, yy + 20);
      break;
    case END_GO:
      if (!r.disabled) ui2_pic_draw_name("go_blue", 308, yy + 14);
      break;
    case END_NET:
      if (r.lock && r.lock[0]) ui2_pic_draw_name(r.lock, 282, yy + 20);
      if (r.wifi && r.wifi[0]) ui2_pic_draw_name(r.wifi, 314, yy + 20);
      break;
    default:
      break;
  }
}

template <typename F>
void card_group(int y, int n, F fill) {
  if (n <= 0) return;
  const int top = y - 4;
  const int bottom = top + n * 64 + 8;
  if (bottom <= 0 || top >= HALO_H) return;
  ui2_card_draw(y, n);
  for (int i = 0; i < n - 1; i++) {
    const int ly = y + i * 64;
    if (band_touches(ly + 63, 1)) ui2_card_line(ly);
  }
  for (int i = 0; i < n; i++) {
    const int yy = y + i * 64;
    if (!band_touches(yy, 64)) continue;
    RowSpec r;
    fill(i, r);
    if (r.pressed && !r.disabled) ui2_card_selected_rect(4, yy - 4, 352, 72);
    draw_row_content(yy, r);
  }
}

void draw_disabled_btn(Ui2ButtonKind kind, int x, int y, int w, int h, const char *label) {
  ui2_nine_a(ui2_button_sprite(kind, false), x, y, w, h, 120);
  ui2_text_style_a(UI2_TS_BUTTON, label, x + w / 2, y + (h - 2) / 2 + 6, 1, w - 12, 0.55f);
}

void draw_btn(Ui2ButtonKind kind, int x, int y, int w, int h, const char *label, bool pressed,
              bool enabled) {
  if (enabled)
    ui2_button_draw(kind, x, y, w, label, pressed, h, -1);
  else
    draw_disabled_btn(kind, x, y, w, h, label);
}

void draw_tool(Ui2ToolKind kind, int x, int y, int w, int h, const char *label, bool pressed,
               bool enabled) {
  if (enabled) {
    ui2_tool_button_draw(kind, x, y, w, label, pressed, h, -1);
  } else {
    ui2_nine_a(ui2_tool_sprite(kind, false), x, y, w, h, 120);
    ui2_text_style_a(UI2_TS_BUTTON, label, x + w / 2, y + (h - 2) / 2 + 6, 1, w - 12, 0.55f);
  }
}

void draw_foot(const char *l1, const char *l2, int base) {
  if (l1 && l1[0]) ui2_text_style(UI2_TS_NOTE, l1, 180, base, 1, 336);
  if (l2 && l2[0]) ui2_text_style(UI2_TS_NOTE, l2, 180, base + 19, 1, 336);
}

int wrap_note(const char *txt, char *l1, size_t n1, char *l2, size_t n2) {
  l1[0] = l2[0] = 0;
  if (!txt || !txt[0]) return 0;
  const HaloFont *f = ui2_font("reg15");
  if (!f) {
    copy_str(l1, n1, txt);
    return l2[0] ? 2 : 1;
  }
  ui2_wrap_text(*f, txt, 336.0f, l1, n1, l2, n2);
  return l2[0] ? 2 : 1;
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

// Bluetooth / Wi-Fi data refresh.
void refresh_bt_list(const Ui2App &app) {
  g_bt_n = 0;
  if (app.caps.bt) {
    int n = hui_bt_devices(g_bt, 8);
    g_bt_n = n > 0 ? (n > 8 ? 8 : n) : 0;
  }
  g_bt_refresh_ms = halo_ms();
}

void refresh_wifi_list(const Ui2App &app) {
  g_wifi_n = 0;
  if (app.caps.wifi) {
    int n = hui_wifi_networks(g_wifi, 12);
    g_wifi_n = n > 0 ? (n > 12 ? 12 : n) : 0;
  }
  g_wifi_refresh_ms = halo_ms();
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
    case HUI_LINK_IDLE: return "Idle";
    case HUI_LINK_CONNECTING: return "Connecting";
    case HUI_LINK_CONNECTED: return "Connected";
    case HUI_LINK_FAILED: return "Failed";
    case HUI_LINK_UNAVAILABLE: return "Unavailable";
    default: return "Off";
  }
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
int settings_top_bottom() {
  // Last card row at y=446, card bottom 514, plus bottom padding.
  return 526;
}

void draw_settings_top(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  ui2_page_stripes();
  const int s = sscroll(st);

  // Card 1: Bluetooth, Wi-Fi.
  card_group(40 - s, 2, [&](int i, RowSpec &r) {
    r.end = END_ARROW;
    r.pressed = st.pressed_row == i;
    if (i == 0) {
      r.title = "Bluetooth";
      bool dis = ui2_setting_force_disabled(app, HUI_SET_BT_ON) || !app.caps.bt;
      char sub[96];
      if (dis) {
        copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_BT_ON, "Bluetooth unavailable"));
        r.disabled = true;
      } else {
        int32_t on = hui_setting_get(HUI_SET_BT_ON);
        if (app.services.bt == HUI_LINK_CONNECTED && app.services.bt_name[0])
          copy_str(sub, sizeof(sub), app.services.bt_name);
        else if (app.services.bt == HUI_LINK_CONNECTED || app.services.bt == HUI_LINK_CONNECTING ||
                 on > 0)
          copy_str(sub, sizeof(sub), link_text(app.services.bt));
        else
          copy_str(sub, sizeof(sub), "Off");
      }
      r.set_sub(sub);
    } else {
      r.title = "Wi-Fi";
      bool dis = ui2_setting_force_disabled(app, HUI_SET_WIFI_ON) || !app.caps.wifi;
      char sub[96];
      if (dis) {
        copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_WIFI_ON, "Wi-Fi unavailable"));
        r.disabled = true;
      } else {
        int32_t on = hui_setting_get(HUI_SET_WIFI_ON);
        if (app.services.wifi == HUI_LINK_CONNECTED && app.services.wifi_ssid[0])
          copy_str(sub, sizeof(sub), app.services.wifi_ssid);
        else if (on > 0 || app.services.wifi != HUI_LINK_OFF)
          copy_str(sub, sizeof(sub), link_text(app.services.wifi));
        else
          copy_str(sub, sizeof(sub), "Off");
      }
      r.set_sub(sub);
    }
  });

  // Card 2: Sound, Screen and Sleep, Library, General.
  card_group(179 - s, 4, [&](int i, RowSpec &r) {
    r.end = END_ARROW;
    r.pressed = st.pressed_row == 2 + i;
    static const char *const titles[4] = {"Sound", "Screen and Sleep", "Library", "General"};
    r.title = titles[i];
    char sub[96];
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
      snprintf(sub, sizeof(sub), "%u songs, %s free", (unsigned)sc.tracks, freebuf);
      r.set_sub(sub);
    }
  });

  // Card 3: Switch Off (single row; baseline +27 as in v2 settings table).
  card_group(446 - s, 1, [&](int, RowSpec &r) {
    r.title = "Switch Off";
    r.title_x = 180;
    r.align = 1;
    r.title_dy = 27;
    r.max_w = 348;
    r.pressed = st.pressed_row == 6;
    if (app.power_err_rc != 0) {
      r.disabled = true;
      r.set_sub("Unavailable");
    }
  });
}

void update_settings_top(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  st.max_scroll = (float)(settings_top_bottom() - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);
  const bool moved = scroll_move(st, f, st.max_scroll);
  if (moved) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }

  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    int g = group_hit((int)f.x0, (int)f.y0, 40 - s, 2, 0);
    if (g >= 0) hit = g;
    if (hit < 0) {
      g = group_hit((int)f.x0, (int)f.y0, 179 - s, 4, 0);
      if (g >= 0) hit = 2 + g;
    }
    if (hit < 0) {
      g = group_hit((int)f.x0, (int)f.y0, 446 - s, 1, 0);
      if (g >= 0) hit = 6;
    }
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
          ui2_nav_push(UI2_SCR_BT, &l, true);
        }
      } else if (row == 1) {
        if (!ui2_setting_force_disabled(app, HUI_SET_WIFI_ON) && app.caps.wifi) {
          Ui2Launch l;
          l.title[0] = 0;
          ui2_nav_push(UI2_SCR_WIFI, &l, true);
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
        ui2_nav_push(UI2_SCR_SETTINGS, &l, true);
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
  ACT_SCREENOFF_CHOICE, ACT_PLAYEROFF_CHOICE
};

int sound_bottom() {
  // g3 at 521 with 5 rows: card top 517, height 328, bottom 845 + pad.
  return 857;
}

void sound_row_at(const Ui2App &app, int i, RowSpec &r, int &action) {
  char sub[96];
  action = ACT_NONE;
  if (i == 0) {
    r.title = "Equalizer";
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_EQ_ON);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_EQ_ON, "Unavailable"));
    } else {
      int32_t on = hui_setting_get(HUI_SET_EQ_ON);
      if (on == 0)
        copy_str(sub, sizeof(sub), "Off");
      else
        eq_subtitle_text(sub, sizeof(sub));
      action = ACT_EQ;
    }
    r.set_sub(sub);
  } else if (i == 1) {
    r.title = "Digital Filter";
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_DAC_FILTER);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_DAC_FILTER, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_DAC_FILTER, sub, sizeof(sub));
      action = ACT_FILTER;
    }
    r.set_sub(sub);
  } else if (i == 2) {
    r.title = "Gain";
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_GAIN);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_GAIN, "Unavailable"));
    } else {
      int32_t v = hui_setting_get(HUI_SET_GAIN);
      const hui_setting_def *d = hui_get_setting_def(HUI_SET_GAIN);
      if (d && d->options && v >= 0 && v < d->option_count) {
        const char *o = d->options[v];
        copy_str(sub, sizeof(sub), strncmp(o, "Low", 3) == 0 ? "Low" : o);
      } else {
        copy_str(sub, sizeof(sub), "Low");
      }
      action = ACT_GAIN;
    }
    r.set_sub(sub);
  } else if (i == 3) {
    r.title = "Volume Limit";
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_VOLUME_MAX);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_VOLUME_MAX, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_VOLUME_MAX, sub, sizeof(sub));
      action = ACT_VOLMAX;
    }
    r.set_sub(sub);
  } else if (i == 4) {
    r.title = "Balance";
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_BALANCE);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_BALANCE, "Unavailable"));
    } else {
      int32_t v = hui_setting_get(HUI_SET_BALANCE);
      if (v == HUI_VALUE_INVALID) v = 0;
      if (v == 0)
        copy_str(sub, sizeof(sub), "Middle");
      else
        snprintf(sub, sizeof(sub), "%s %d dB", v < 0 ? "Left" : "Right", (int)(v < 0 ? -v : v));
      action = ACT_BALANCE;
    }
    r.set_sub(sub);
  } else if (i == 5) {
    r.title = "Gapless";
    r.end = END_SWITCH;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_GAPLESS);
    r.disabled = dis;
    r.on = !dis && hui_setting_get(HUI_SET_GAPLESS) > 0;
    if (!dis) action = ACT_GAPLESS;
  } else if (i == 6) {
    r.title = "Replay Gain";
    r.end = END_ARROW;
    r.title_dy = 27;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_REPLAYGAIN);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_REPLAYGAIN, "Unavailable"));
      r.set_sub(sub);
    } else {
      action = ACT_REPLAYGAIN;
    }
  } else if (i == 7) {
    r.title = "DSD Mode";
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_DSD_MODE);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_DSD_MODE, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_DSD_MODE, sub, sizeof(sub));
      action = ACT_DSD;
    }
    r.set_sub(sub);
  } else if (i == 8) {
    r.title = "Stereo Width";
    r.disabled = true;
    r.set_sub("Unavailable");
    r.end = END_NONE;
  } else if (i == 9) {
    r.title = "Listening Sliders";
    r.disabled = true;
    r.set_sub("Unavailable");
    r.end = END_NONE;
  } else if (i == 10) {
    r.title = "Speed";
    r.disabled = true;
    r.set_sub("Unavailable");
    r.end = END_NONE;
  } else if (i == 11) {
    r.title = "Fade on Skip";
    r.disabled = true;
    r.set_sub("Unavailable");
    r.end = END_NONE;
  }
}

void draw_sound_page(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  ui2_page_stripes();
  const int s = sscroll(st);
  static const int gy[4] = {40, 243, 446, 521};
  static const int gn[4] = {3, 3, 1, 5};
  static const int gbase[4] = {0, 3, 6, 7};
  for (int g = 0; g < 4; g++) {
    card_group(gy[g] - s, gn[g], [&](int j, RowSpec &r) {
      int i = gbase[g] + j;
      int action = ACT_NONE;
      sound_row_at(app, i, r, action);
      r.pressed = st.pressed_row == i;
    });
  }
}

void update_sound_page(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  st.max_scroll = (float)(sound_bottom() - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  static const int gy[4] = {40, 243, 446, 521};
  static const int gn[4] = {3, 3, 1, 5};
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    int base = 0;
    for (int g = 0; g < 4; g++) {
      int h = group_hit((int)f.x0, (int)f.y0, gy[g] - s, gn[g], 0);
      if (h >= 0) {
        hit = base + h;
        break;
      }
      base += gn[g];
    }
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int i = st.pressed_row;
      st.pressed_row = -1;
      RowSpec r;
      int action = ACT_NONE;
      if (i >= 0) sound_row_at(app, i, r, action);
      if (i >= 0 && !r.disabled) {
        if (action == ACT_EQ) {
          ui2_nav_push(UI2_SCR_EQ, nullptr, true);
        } else if (action == ACT_FILTER) {
          ui2_nav_push(UI2_SCR_FILTER, nullptr, true);
        } else if (action == ACT_GAIN) {
          ui2_nav_push(UI2_SCR_GAIN, nullptr, true);
        } else if (action == ACT_VOLMAX) {
          ui2_nav_push(UI2_SCR_VOLUME_MAX, nullptr, true);
        } else if (action == ACT_BALANCE) {
          ui2_nav_push(UI2_SCR_BALANCE, nullptr, true);
        } else if (action == ACT_GAPLESS) {
          int32_t cur = hui_setting_get(HUI_SET_GAPLESS);
          ui2_apply_setting(app, HUI_SET_GAPLESS, cur ? 0 : 1);
        } else if (action == ACT_REPLAYGAIN) {
          ui2_nav_push(UI2_SCR_REPLAYGAIN, nullptr, true);
        } else if (action == ACT_DSD) {
          ui2_nav_push(UI2_SCR_DSD, nullptr, true);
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
void draw_brightness_card(const Ui2App &app) {
  ui2_nine("card_white", 4, 69, 352, 72);
  ui2_pic_draw_name("sign_sun_small", 16, 89);
  ui2_pic_draw_name("sign_sun_big", 312, 89);
  Ui2Slider sl = ui2_slider_page();
  float v = (float)iclamp(app.brightness, 0, 100) / 100.0f;
  ui2_slider_draw(sl, v);
}

int screen_sleep_bottom() {
  // Sleep Timer row at 316, card bottom 384 + padding.
  return 396;
}

void draw_screen_sleep_page(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  ui2_page_stripes();
  ui2_text_style(UI2_TS_HEAD, "Brightness", 16, 62, 0, 300);
  draw_brightness_card(app);
  ui2_text_style(UI2_TS_HEAD, "When nobody touches it", 16, 166, 0, 300);
  const int s = sscroll(st);
  card_group(177 - s, 2, [&](int i, RowSpec &r) {
    r.end = END_ARROW;
    r.pressed = st.pressed_row == i;
    if (i == 0) {
      r.title = "Screen Off";
      r.set_sub(kScreenOffOpts[iclamp(g_screen_off_choice, 0, 4)]);
    } else {
      r.title = "Player Off";
      r.set_sub(kPlayerOffOpts[iclamp(g_player_off_choice, 0, 4)]);
    }
  });
  card_group(316 - s, 1, [&](int, RowSpec &r) {
    r.end = END_ARROW;
    r.title = "Sleep Timer";
    r.pressed = st.pressed_row == 2;
    char sub[96];
    if (app.services.sleep_left_s > 0) {
      int left = app.services.sleep_left_s;
      snprintf(sub, sizeof(sub), "%d:%02d left", left / 60, left % 60);
    } else if (ui2_setting_force_disabled(app, HUI_SET_SLEEP_TIMER)) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_SLEEP_TIMER, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_SLEEP_TIMER, sub, sizeof(sub));
    }
    r.set_sub(sub);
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
      f.y0 >= 73.0f && f.y0 < 137.0f) {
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
  st.max_scroll = (float)(screen_sleep_bottom() - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);

  // Slider claims first.
  if (f.pressed && !f.owner && f.y0 >= 73.0f && f.y0 < 137.0f && f.y0 < 177.0f) {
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
    int h = group_hit((int)f.x0, (int)f.y0, 177 - s, 2, 0);
    if (h >= 0) hit = h;
    else {
      h = group_hit((int)f.x0, (int)f.y0, 316 - s, 1, 0);
      if (h >= 0) hit = 2;
    }
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int row = st.pressed_row;
      st.pressed_row = -1;
      if (row == 0) {
        Ui2Launch l;
        l.mode = SM_SCREEN_OFF;
        copy_str(l.title, sizeof(l.title), "Screen Off");
        ui2_nav_push(UI2_SCR_SETTINGS, &l, true);
      } else if (row == 1) {
        Ui2Launch l;
        l.mode = SM_PLAYER_OFF;
        copy_str(l.title, sizeof(l.title), "Player Off");
        ui2_nav_push(UI2_SCR_SETTINGS, &l, true);
      } else if (row == 2) {
        if (!ui2_setting_force_disabled(app, HUI_SET_SLEEP_TIMER))
          ui2_nav_push(UI2_SCR_SLEEP, nullptr, true);
      }
      ui2_app_dirty(app);
    }
    if (!f.tap) st.pressed_row = -1;
  }
}

// Local Screen Off / Player Off choice pages (SM_SCREEN_OFF / SM_PLAYER_OFF).
void draw_local_choice(Ui2Page &page, const char *const *opts, int n, int cur) {
  SState &st = state_of(page);
  ui2_page_stripes();
  const int s = sscroll(st);
  const int row_y = 40 - s;
  card_group(row_y, n, [&](int i, RowSpec &r) {
    r.title = opts[i];
    r.end = END_CHECK;
    r.selected = i == cur;
    r.blue = i == cur;
    r.pressed = st.pressed_row == i;
  });
}

void update_local_choice(Ui2App &app, Ui2Page &page, const char *const *opts, int n, int &choice) {
  (void)opts;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  const float content_bottom = (float)(40 + n * 64 + 4 + 12);
  st.max_scroll = content_bottom - 480.0f;
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f)
    hit = group_hit((int)f.x0, (int)f.y0, 40 - s, n, 0);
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
          halo_system_set_idle(dim, (uint32_t)(choice >= 0 && choice < 5 ? kScreenOffMs[choice] : 0),
                               stby, dl);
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
int library_info_bottom() { return 448; }

void draw_library_info(Ui2App &app, Ui2Page &page, bool storage_only) {
  SState &st = state_of(page);
  ui2_page_stripes();
  const int s = sscroll(st);
  if (storage_only && !app.caps.storage_info) {
    card_group(40 - s, 1, [&](int, RowSpec &r) {
      r.title = "Storage";
      r.set_sub("Unavailable on this hardware");
      r.disabled = true;
    });
    return;
  }
  hui_storage_info si;
  memset(&si, 0, sizeof(si));
  if (app.caps.storage_info) hui_get_storage(&si);
  const bool have_info = app.caps.storage_info != 0;
  const bool sd_ok = have_info && app.caps.card_sd && si.sd_present && si.sd_size > 0;

  // Memory card section.
  ui2_text_style(UI2_TS_HEAD, "Memory card", 16, 62 - s, 0, 300);
  const int cy = 73 - s;
  if (band_touches(cy - 4, 200)) {
    ui2_card_draw(cy, 3);
    ui2_card_line(cy);
    ui2_card_line(cy + 64);
  }
  const int meter_y = cy + 24;
  if (band_touches(meter_y, 16)) {
    ui2_nine("meter", 20, meter_y, 320, 16);
    uint64_t used = (si.sd_size > si.sd_free) ? si.sd_size - si.sd_free : 0;
    int fillw = 0;
    if (sd_ok && si.sd_size > 0)
      fillw = (int)lroundf(320.0f * (float)((double)used / (double)si.sd_size));
    fillw = iclamp(fillw, 0, 320);
    if (fillw > 0) ui2_nine("meter_fill", 20, meter_y, fillw, 16);
  }
  {
    RowSpec r1;
    r1.title = "Free";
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
    r1.set_sub(cap);
    r1.disabled = !sd_ok;
    if (band_touches(cy + 64, 64)) draw_row_content(cy + 64, r1);

    RowSpec r2;
    r2.title = "Music";
    char mus[64];
    snprintf(mus, sizeof(mus), "%u songs", (unsigned)app.scan.tracks);
    r2.set_sub(mus);
    r2.disabled = !sd_ok;
    if (band_touches(cy + 128, 64)) draw_row_content(cy + 128, r2);
  }
  const int after_card = 73 + 3 * 64 + 4;

  if (!storage_only) {
    // Automatic Scan switch row.
    const int ay = 276 - s;
    card_group(ay, 1, [&](int, RowSpec &r) {
      r.title = "Automatic Scan";
      r.end = END_SWITCH;
      bool dis = ui2_setting_force_disabled(app, HUI_SET_SCAN_AUTO);
      r.disabled = dis;
      r.on = !dis && hui_setting_get(HUI_SET_SCAN_AUTO) > 0;
      r.pressed = st.pressed_row == 0;
    });
    // Buttons Scan Now / Eject Card.
    const bool scan_pressed = st.pressed_item == 0;
    const bool eject_pressed = st.pressed_item == 1;
    const bool eject_ok = have_info && app.caps.card_sd && si.sd_present;
    ui2_button_draw(UI2_BTN_SLATE, 8, 352 - s, 168, "Scan Now", scan_pressed, 48, -1);
    if (eject_ok)
      ui2_button_draw(UI2_BTN_SLATE, 184, 352 - s, 168, "Eject Card", eject_pressed, 48, -1);
    else
      draw_disabled_btn(UI2_BTN_SLATE, 184, 352 - s, 168, 48, "Eject Card");
    char foot[96];
    if (app.scan.running)
      snprintf(foot, sizeof(foot), "Scanning: %u files, %u songs", (unsigned)app.scan.files,
               (unsigned)app.scan.tracks);
    else
      snprintf(foot, sizeof(foot), "Last scan: %u files, %u songs", (unsigned)app.scan.files,
               (unsigned)app.scan.tracks);
    ui2_text_style(UI2_TS_NOTE, foot, 180, 426 - s, 1, 336);
  } else {
    // Storage catalogue screen: below the memory card show USB disk / internal.
    int cursor = after_card;
    // USB disk section.
    ui2_text_style(UI2_TS_HEAD, "USB disk", 16, cursor + 28 - s, 0, 300);
    const int uy = cursor + 38 - s;
    card_group(uy, 1, [&](int, RowSpec &r) {
      r.title = "USB disk";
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
      r.set_sub(cap);
      r.disabled = !ok;
    });
    cursor = cursor + 38 + 64 + 4;
    // Internal storage section.
    ui2_text_style(UI2_TS_HEAD, "Internal storage", 16, cursor + 28 - s, 0, 300);
    const int iy = cursor + 38 - s;
    card_group(iy, 1, [&](int, RowSpec &r) {
      r.title = "Internal storage";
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
      r.set_sub(cap);
      r.disabled = !ok;
    });
    cursor = cursor + 38 + 64 + 4;
    if (si.synthetic || !have_info) {
      ui2_text_style(UI2_TS_NOTE,
                     !have_info ? "Storage info unavailable" : "Preview data (fake provider)", 180,
                     cursor + 24 - s, 1, 336);
    }
  }
}

void update_library_info(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  const int bottom = (page.screen == UI2_SCR_STORAGE) ? 536 : library_info_bottom();
  st.max_scroll = (float)(bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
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
  const int ax = 276 - s;
  const int by = 352 - s;
  hui_storage_info si;
  memset(&si, 0, sizeof(si));
  if (app.caps.storage_info) hui_get_storage(&si);
  const bool eject_ok = app.caps.storage_info && app.caps.card_sd && si.sd_present;
  int hit_row = -1, hit_item = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    if (group_hit((int)f.x0, (int)f.y0, ax, 1, 0) == 0) hit_row = 0;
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
int general_bottom() {
  // Second card at row_y 691 with 2 rows: card bottom 691+128+4=823 + pad.
  return 835;
}

void general_row_at(Ui2App &app, int i, RowSpec &r, int &action) {
  char sub[96];
  action = ACT_NONE;
  if (i == 0) {
    r.title = "USB Mode";
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_USB_MODE) ||
               !(app.caps.usb_storage || app.caps.usb_dac || app.caps.usb_charge);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_USB_MODE, "USB modes unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_USB_MODE, sub, sizeof(sub));
      action = ACT_USB;
    }
    r.set_sub(sub);
  } else if (i == 1) {
    r.title = "Language";
    r.end = END_ARROW;
    bool dis = ui2_setting_force_disabled(app, HUI_SET_LANGUAGE);
    if (dis) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), ui2_setting_disabled_note(app, HUI_SET_LANGUAGE, "Unavailable"));
    } else {
      ui2_setting_value_text(app, HUI_SET_LANGUAGE, sub, sizeof(sub));
      action = ACT_LANGUAGE;
    }
    r.set_sub(sub);
  } else if (i >= 2 && i <= 7) {
    static const char *const titles[6] = {"Keys with Screen Off", "Headset Keys", "Pause on Unplug",
                                          "Next Folder", "Resume", "Time"};
    r.title = titles[i - 2];
    r.disabled = true;
    copy_str(sub, sizeof(sub), "Unavailable");
    r.set_sub(sub);
  } else if (i == 8) {
    r.title = "About";
    r.end = END_ARROW;
    if (!app.caps.about) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), "Unavailable on this hardware");
    } else {
      action = ACT_ABOUT;
    }
    r.set_sub(sub);
  } else if (i == 9) {
    r.title = "Diagnostics";
    r.end = END_ARROW;
    if (!app.caps.diagnostics) {
      r.disabled = true;
      copy_str(sub, sizeof(sub), "Unavailable on this hardware");
    } else {
      action = ACT_DIAG;
    }
    r.set_sub(sub);
  } else if (i == 10) {
    r.title = "Reset Settings";
    r.end = END_NONE;
    action = ACT_RESET;
  } else if (i == 11) {
    r.title = "Restart";
    r.end = END_NONE;
    if (app.reboot_err_rc != 0) {
      r.disabled = true;
      r.set_sub("Unavailable");
    } else {
      action = ACT_RESTART;
    }
  }
}

void draw_general_page(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  ui2_page_stripes();
  const int s = sscroll(st);
  static const int gy[2] = {40, 691};
  static const int gn[2] = {10, 2};
  static const int gb[2] = {0, 10};
  for (int g = 0; g < 2; g++) {
    card_group(gy[g] - s, gn[g], [&](int j, RowSpec &r) {
      int i = gb[g] + j;
      int action = ACT_NONE;
      general_row_at(app, i, r, action);
      r.pressed = st.pressed_row == i;
    });
  }
}

void update_general_page(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  st.max_scroll = (float)(general_bottom() - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  static const int gy[2] = {40, 691};
  static const int gn[2] = {10, 2};
  static const int gb[2] = {0, 10};
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    for (int g = 0; g < 2; g++) {
      int h = group_hit((int)f.x0, (int)f.y0, gy[g] - s, gn[g], 0);
      if (h >= 0) {
        hit = gb[g] + h;
        break;
      }
    }
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int i = st.pressed_row;
      st.pressed_row = -1;
      RowSpec r;
      int action = ACT_NONE;
      if (i >= 0) general_row_at(app, i, r, action);
      if (i >= 0 && !r.disabled) {
        if (action == ACT_USB) ui2_nav_push(UI2_SCR_USB, nullptr, true);
        else if (action == ACT_LANGUAGE) ui2_nav_push(UI2_SCR_LANGUAGE, nullptr, true);
        else if (action == ACT_ABOUT) ui2_nav_push(UI2_SCR_ABOUT, nullptr, true);
        else if (action == ACT_DIAG) ui2_nav_push(UI2_SCR_DIAG, nullptr, true);
        else if (action == ACT_RESET) {
          hui_settings_reset();
          ui2_refresh_playback(app);
          ui2_refresh_services(app);
          ui2_toast_push(app, "Settings reset");
        } else if (action == ACT_RESTART) {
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

int choice_bottom(const Ui2App &app, uint8_t setting) {
  ChoiceInfo ci;
  if (!choice_info(app, setting, ci)) return 200;
  int rows = ci.disabled ? 1 : (ci.n > 0 ? ci.n : 1);
  int bottom = 40 + rows * 64 + 4;
  char l1[96], l2[96];
  int nl = choice_foot_lines(setting, app, l1, sizeof(l1), l2, sizeof(l2));
  if (nl > 0) bottom += 24 + (nl - 1) * 19 + 12;
  return bottom + 12;
}

uint8_t choice_setting_of(const Ui2Page &page) {
  if (page.screen == UI2_SCR_EQ) return HUI_SET_EQ_PRESET;
  if (page.screen == UI2_SCR_BT) return HUI_SET_BT_CODEC;
  return (uint8_t)page.launch.arg;
}

void draw_choice_page(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  const uint8_t setting = choice_setting_of(page);
  ui2_page_stripes();
  ChoiceInfo ci;
  if (!choice_info(app, setting, ci)) {
    card_group(40 - sscroll(st), 1, [&](int, RowSpec &r) {
      r.title = "Unavailable";
      r.disabled = true;
    });
    return;
  }
  const int s = sscroll(st);
  if (ci.disabled) {
    card_group(40 - s, 1, [&](int, RowSpec &r) {
      r.title = ci.def->label ? ci.def->label : "Unavailable";
      r.set_sub(ui2_setting_disabled_note(app, setting, "Unavailable"));
      r.disabled = true;
    });
    char l1[96], l2[96];
    int nl = choice_foot_lines(setting, app, l1, sizeof(l1), l2, sizeof(l2));
    if (nl > 0) draw_foot(l1, l2, (40 + 64 + 4) + 24 - s);
    return;
  }
  const int rows = ci.n > 0 ? ci.n : 1;
  int32_t cur = hui_setting_get(setting);
  if (cur == HUI_VALUE_INVALID) cur = -1;
  card_group(40 - s, rows, [&](int i, RowSpec &r) {
    if (i >= ci.n) return;
    const bool opt_dis = (ci.def->disabled_options & (1u << (unsigned)i)) != 0;
    r.title = (ci.def->options && ci.def->options[i]) ? ci.def->options[i] : "";
    r.end = END_CHECK;
    r.disabled = opt_dis;
    r.selected = !opt_dis && cur == i;
    r.blue = r.selected;
    r.pressed = st.pressed_row == i;
    if (setting == HUI_SET_SLEEP_TIMER && r.selected && app.services.sleep_left_s > 0) {
      int left = app.services.sleep_left_s;
      char lb[32];
      snprintf(lb, sizeof(lb), "%d:%02d left", left / 60, left % 60);
      r.set_sub(lb);
    }
  });
  char l1[96], l2[96];
  int nl = choice_foot_lines(setting, app, l1, sizeof(l1), l2, sizeof(l2));
  if (nl > 0) {
    const int foot_base = (40 + rows * 64 + 4) + 24 - s;
    draw_foot(l1, l2, foot_base);
  }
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
  st.max_scroll = (float)(choice_bottom(app, setting) - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f)
    hit = group_hit((int)f.x0, (int)f.y0, 40 - s, ci.n, 0);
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

void draw_toggle_page(Ui2App &app, Ui2Page &page, uint8_t setting) {
  SState &st = state_of(page);
  const hui_setting_def *d = hui_get_setting_def(setting);
  ui2_page_stripes();
  card_group(40, 1, [&](int, RowSpec &r) {
    r.title = d && d->label ? d->label : "Unavailable";
    r.end = END_SWITCH;
    bool dis = ui2_setting_force_disabled(app, setting);
    r.disabled = dis;
    r.on = !dis && hui_setting_get(setting) > 0;
    r.pressed = st.pressed_row == 0;
  });
  if (d && d->note && d->note[0]) {
    char l1[96], l2[96];
    l1[0] = l2[0] = 0;
    wrap_note(d->note, l1, sizeof(l1), l2, sizeof(l2));
    draw_foot(l1, l2, 40 + 64 + 4 + 24);
  }
}

void update_toggle_page(Ui2App &app, Ui2Page &page, uint8_t setting, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  scroll_press(st, f);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && f.y0 >= 44.0f)
    hit = group_hit((int)f.x0, (int)f.y0, 40, 1, 0);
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
        ui2_apply_setting(app, setting, cur ? 0 : 1);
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
  ui2_fill_alpha(x, y0, x, y1, 0x62666C, 150);
}

void draw_slider_page(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  const uint8_t setting = (uint8_t)page.launch.arg;
  SliderPageInfo si;
  ui2_page_stripes();
  const bool ok = slider_page_info(app, setting, si);
  const char *head = "Unavailable";
  if (ok) {
    if (setting == HUI_SET_VOLUME_MAX)
      head = "Volume Limit";
    else if (si.def->label)
      head = si.def->label;
  }
  ui2_text_style(ok && !si.disabled ? UI2_TS_HEAD : UI2_TS_ROW_OFF, head, 16, 62, 0, 260);

  int cur_val = ok ? si.val : 0;
  float frac = 0.0f;
  if (ok && si.max > si.min) frac = (float)(cur_val - si.min) / (float)(si.max - si.min);
  if (st.preview >= 0.0f) frac = st.preview;
  frac = fclampf(frac, 0.0f, 1.0f);

  char valtxt[32] = {0};
  if (ok) {
    const int show_val = (st.preview >= 0.0f && setting == HUI_SET_VOLUME_MAX) ? st.preview_val : cur_val;
    if (setting == HUI_SET_BALANCE) {
      if (show_val > 0)
        snprintf(valtxt, sizeof(valtxt), "+%d dB", show_val);
      else
        snprintf(valtxt, sizeof(valtxt), "%d dB", show_val);
    } else if (setting == HUI_SET_VOLUME_MAX) {
      snprintf(valtxt, sizeof(valtxt), "%d%%", show_val);
    }
    if (valtxt[0]) ui2_text_style(UI2_TS_HEAD, valtxt, 344, 62, 2, 80);
  }

  ui2_nine("card_white", 4, 69, 352, 72);
  if (setting == HUI_SET_BALANCE) {
    ui2_text_style(UI2_TS_ROW, "L", 16, 116, 0, 30);
    ui2_text_style(UI2_TS_ROW, "R", 344, 116, 2, 30);
    draw_slider_center_mark(180, 92, 118);
  } else if (setting == HUI_SET_VOLUME_MAX) {
    ui2_text_style(UI2_TS_SUB, "0", 16, 112, 0, 30);
    ui2_text_style(UI2_TS_SUB, "100", 344, 112, 2, 36);
  }
  Ui2Slider sl = ui2_slider_page();
  if (ok && !si.disabled)
    ui2_slider_draw(sl, frac);
  else {
    ui2_nine("track_light", sl.x, sl.y, sl.w, sl.h);
    ui2_pic_draw_name_a("knob", ui2_slider_geom(sl, frac).knob_x, ui2_slider_geom(sl, frac).knob_y, 128);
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
  } else if (si.def->note && si.def->note[0]) {
    nl = wrap_note(si.def->note, note1, sizeof(note1), note2, sizeof(note2));
  } else if (setting == HUI_SET_BALANCE) {
    copy_str(note1, sizeof(note1), "Tap twice to reset to 0.");
    nl = 1;
  }
  if (nl > 0) draw_foot(note1, nl > 1 ? note2 : nullptr, 69 + 72 + 24);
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
  ui2_fill_alpha(0, 32, 359, 479, 0x000000, 153);
  ui2_nine("dialog", 22, 141, 316, 200);
  ui2_text_style(UI2_TS_DIALOG, "Raise volume limit?", 180, 205, 1, 256);
  ui2_text_style(UI2_TS_DIALOG_S, "A limit above 70% can damage", 180, 230, 1, 256);
  ui2_text_style(UI2_TS_DIALOG_S, "your hearing.", 180, 249, 1, 256);
  ui2_button_draw(UI2_BTN_NAVY, 46, 269, 130, "Cancel", arm == 0, 48, -1);
  ui2_button_draw(UI2_BTN_RED, 184, 269, 130, "Set", arm == 1, 48, -1);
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
// Equalizer
// ---------------------------------------------------------------------------
void draw_eq_normal(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  ui2_page_cloth();
  ui2_nine("card_dark", 0, 34, 360, 80);
  ui2_text_style(UI2_TS_ROW_DARK, "Equalizer", 22, 69, 0, 240);
  const bool eq_dis = ui2_setting_force_disabled(app, HUI_SET_EQ_ON);
  int32_t onv = hui_setting_get(HUI_SET_EQ_ON);
  bool on = !eq_dis && onv > 0;

  if (st.eq_band >= 0 && st.eq_band < HUI_EQ_BANDS) {
    int32_t rv = hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + st.eq_band));
    if (rv == HUI_VALUE_INVALID) rv = 0;
    char lbl[64];
    eq_drag_label(st.eq_band, rv, lbl, sizeof(lbl));
    ui2_text_style(UI2_TS_ROW_DARK, lbl, 22, 93, 0, 240);
  } else if (eq_dis) {
    char l1[64];
    copy_str(l1, sizeof(l1), ui2_setting_disabled_note(app, HUI_SET_EQ_ON, "Unavailable"));
    ui2_text_style(UI2_TS_SUB_DARK, l1, 22, 92, 0, 240);
  } else if (!on) {
    ui2_text_style(UI2_TS_SUB_DARK, "Off", 22, 92, 0, 240);
  } else {
    char sub[64];
    eq_subtitle_text(sub, sizeof(sub));
    ui2_text_style(UI2_TS_SUB_DARK, sub, 22, 92, 0, 110);
    char pre[32];
    eq_auto_preamp_text(app, pre, sizeof(pre));
    // Fit "Pre -12.0 dB" (the old 90 px limit clipped at -10 dB and below).
    ui2_text_style(UI2_TS_SUB_DARK, pre, 264, 92, 2, 140);
  }
  draw_switch_at(278, 56, on, eq_dis);

  ui2_eq_grid_draw();
  static const char *const kBandLabels[HUI_EQ_BANDS] = {"31", "62", "125", "250", "500",
                                                        "1k", "2k", "4k",  "8k",  "16k"};
  for (int i = 0; i < HUI_EQ_BANDS; i++) {
    int32_t v = hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + i));
    if (v == HUI_VALUE_INVALID) v = 0;
    float db = (float)v / 10.0f;
    ui2_eq_band_draw(i, db);
    ui2_text_style(UI2_TS_SCALE, kBandLabels[i], 56 + 31 * i, 398, 1, 32);
  }
  ui2_button_draw(UI2_BTN_BLACK, 8, 420, 168, "Presets", st.pressed_item == 0, 48, -1);
  ui2_button_draw(UI2_BTN_BLACK, 184, 420, 168, "Flat", st.pressed_item == 1, 48, -1);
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
          ui2_apply_setting(app, HUI_SET_EQ_ON, cur ? 0 : 1);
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

void draw_confirm_choice(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  const uint8_t setting = (uint8_t)page.launch.arg;
  const hui_setting_def *d = hui_get_setting_def(setting);
  const bool is_usb = page.screen == UI2_SCR_USB;
  ui2_page_stripes(84, 396);
  ui2_tile_pic("strip_tool", 0, 32, 360, 52);
  draw_tool(UI2_TOOL_SLATE, 8, 39, 100, 40, "Cancel", st.pressed_btn == 0, true);
  const bool can_set = d && !ui2_setting_force_disabled(app, setting) &&
                       confirm_choice_available(app, setting, st.sel);
  draw_tool(UI2_TOOL_BLUE, 252, 39, 100, 40, "Set", st.pressed_btn == 1, can_set);
  ui2_text_style(UI2_TS_HEAD,
                 is_usb ? "When plugged into a computer"
                        : (d && d->label ? "Gain" : "Gain"),
                 16, 110, 0, 300);

  const int row_y = 121;
  const int n = d && d->option_count > 0 ? (int)d->option_count : 3;
  if (d && !ui2_setting_force_disabled(app, setting)) {
    card_group(row_y, n, [&](int i, RowSpec &r) {
      if (!d || i >= d->option_count) return;
      r.title = d->options && d->options[i] ? d->options[i] : "";
      bool avail = confirm_choice_available(app, setting, i);
      r.disabled = !avail;
      r.selected = st.sel == i && avail;
      r.blue = r.selected;
      r.end = END_CHECK;
      r.pressed = false;
      if (is_usb) {
        static const char *const usbsub[3] = {"Copy songs to the card",
                                              "Play the computer's sound",
                                              "Music keeps playing"};
        if (i >= 0 && i < 3) r.set_sub(usbsub[i]);
      } else {
        if (i == 0) r.set_sub("6 dB quieter");
        else if (i == 1) r.set_sub("Louder");
      }
    });
  } else {
    card_group(row_y, n, [&](int i, RowSpec &r) {
      if (!d || i >= d->option_count) return;
      r.title = d->options && d->options[i] ? d->options[i] : "";
      r.disabled = true;
      r.end = END_NONE;
      if (is_usb) {
        static const char *const usbsub[3] = {"Copy songs to the card",
                                              "Play the computer's sound",
                                              "Music keeps playing"};
        if (i >= 0 && i < 3) r.set_sub(usbsub[i]);
      }
    });
  }
  if (!d || ui2_setting_force_disabled(app, setting)) {
    char l1[96], l2[96];
    l1[0] = l2[0] = 0;
    const char *note = ui2_setting_disabled_note(app, setting, "Unavailable on this hardware");
    wrap_note(note, l1, sizeof(l1), l2, sizeof(l2));
    draw_foot(l1, l2, 340);
  } else if (is_usb) {
    draw_foot("Storage and USB DAC stop the music.", "Eject on the computer before you unplug.", 340);
  } else {
    const hui_setting_def *gd = d;
    if (gd && gd->note && gd->note[0]) {
      char l1[96], l2[96];
      l1[0] = l2[0] = 0;
      wrap_note(gd->note, l1, sizeof(l1), l2, sizeof(l2));
      draw_foot(l1, l2, 340);
    } else {
      draw_foot("High is louder and can damage your hearing.", nullptr, 340);
    }
  }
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
        int click = group_hit((int)f.x0, (int)f.y0, 121, (int)d->option_count, 0);
        if (click >= 0 && confirm_choice_available(app, setting, click)) {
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
int bt_list_bottom(int dev_n, int sq_y) {
  (void)dev_n;
  // Sound Quality card bottom + foot baseline + margin.
  return sq_y + 64 + 4 + 20 + 16;
}

void bt_refresh_services(Ui2App &app) { ui2_refresh_services(app); }

void draw_bt_screen(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  const int mode = page.launch.mode;
  if (mode == 2) {
    draw_choice_page(app, page);
    return;
  }
  ui2_page_stripes();
  const bool is_detail = mode == 1;
  const bool bt_avail = app.caps.bt && !ui2_setting_force_disabled(app, HUI_SET_BT_ON);
  if (!is_detail && !bt_avail) {
    card_group(40, 1, [&](int, RowSpec &r) {
      r.title = "Bluetooth";
      r.set_sub(app.caps.bt ? ui2_setting_disabled_note(app, HUI_SET_BT_ON, "Unavailable on this hardware")
                            : "Unavailable on this hardware");
      r.disabled = true;
    });
    return;
  }
  if (is_detail) {
    const bool connected = app.services.bt == HUI_LINK_CONNECTED;
    if (!g_bt_detail_addr[0]) {
      card_group(40, 1, [&](int, RowSpec &r) {
        r.title = "Device unavailable";
        r.disabled = true;
      });
      return;
    }
    card_group(40, 3, [&](int i, RowSpec &r) {
      r.end = END_ARROW;
      r.pressed = st.pressed_row == i;
      if (i == 0) {
        r.title = connected ? "Disconnect" : "Connect";
        r.set_sub(g_bt_detail_name[0] ? g_bt_detail_name : g_bt_detail_addr);
      } else if (i == 1) {
        r.title = "Forget Device";
        r.set_sub(g_bt_detail_addr);
      } else {
        r.title = "Sound Quality";
        char q[48];
        r.set_sub(bt_codec_quality(app, q, sizeof(q)));
        if (ui2_setting_force_disabled(app, HUI_SET_BT_CODEC)) {
          r.disabled = true;
          r.end = END_NONE;
        }
      }
    });
    return;
  }

  const int s = sscroll(st);
  int32_t onv = hui_setting_get(HUI_SET_BT_ON);
  bool on = onv > 0 || app.services.bt == HUI_LINK_CONNECTED || app.services.bt == HUI_LINK_CONNECTING ||
            app.services.bt == HUI_LINK_IDLE;
  card_group(40 - s, 1, [&](int, RowSpec &r) {
    r.title = "Bluetooth";
    r.end = END_SWITCH;
    r.on = on;
    r.pressed = st.pressed_row == 0;
  });
  ui2_text_style(UI2_TS_HEAD, "Devices", 16, 132 - s, 0, 200);
  // Waiting / busy sign (12 frames, one each 83 ms while scanning).
  {
    int frame = 0;
    if (st.scanning) frame = (int)((halo_ms() - st.scan_start_ms) / 83u) % 12;
    char name[16];
    snprintf(name, sizeof(name), "busy_%d", frame);
    ui2_pic_draw_name(name, 84, 115 - s);
  }
  const int dev_n = g_bt_n > 0 ? g_bt_n : 1;
  const int dy = 143 - s;
  card_group(dy, dev_n, [&](int i, RowSpec &r) {
    if (g_bt_n <= 0) {
      r.title = "No devices";
      r.set_sub("Tap Devices to scan");
      r.disabled = true;
      return;
    }
    const hui_bt_device &dv = g_bt[i];
    r.title = dv.name[0] ? dv.name : dv.addr;
    char sub[96];
    if (dv.connected) {
      const char *codec = app.services.bt_codec[0] ? app.services.bt_codec : "";
      const hui_setting_def *cd = hui_get_setting_def(HUI_SET_BT_CODEC);
      int32_t cv = hui_setting_get(HUI_SET_BT_CODEC);
      if (!codec[0] && cd && cd->options && cv >= 0 && cv < cd->option_count)
        codec = cd->options[cv];
      if (codec[0])
        snprintf(sub, sizeof(sub), "Connected, %s", codec);
      else
        copy_str(sub, sizeof(sub), "Connected");
      r.blue = true;
    } else if (dv.paired) {
      copy_str(sub, sizeof(sub), "Paired");
    } else {
      copy_str(sub, sizeof(sub), "Not connected");
    }
    r.set_sub(sub);
    r.end = END_GO;
    r.pressed = false;
  });
  const int sq_y = 143 - s + dev_n * 64 + 11;
  card_group(sq_y, 1, [&](int, RowSpec &r) {
    r.title = "Sound Quality";
    char q[48];
    r.set_sub(bt_codec_quality(app, q, sizeof(q)));
    r.end = END_ARROW;
    if (ui2_setting_force_disabled(app, HUI_SET_BT_CODEC)) {
      r.disabled = true;
      r.end = END_NONE;
    }
  });
  ui2_text_style(UI2_TS_NOTE, "Visible as HiBy R3 Pro", 180, sq_y + 64 + 4 + 20, 1, 336);
  (void)bt_list_bottom;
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
  if (app.caps.bt && (uint32_t)(halo_ms() - g_bt_refresh_ms) >= 500u) {
    if (refresh_bt_if_changed(app)) ui2_app_dirty(app);
    (void)st;
  }
  if (mode == 1) {
    // Device detail page.
    if (f.pressed && !f.owner && f.y0 >= 44.0f) {
      if (f.y0 >= 40 && f.y0 < 40 + 3 * 64) {
        int h = group_hit((int)f.x0, (int)f.y0, 40, 3, 0);
        if (h >= 0) st.pressed_row = h;
      }
    }
    if (f.released) {
      if (f.tap && !f.owner && st.pressed_row >= 0) {
        int h = st.pressed_row;
        st.pressed_row = -1;
        if (h == 0) {
          if (app.services.bt == HUI_LINK_CONNECTED) {
            hui_bt_disconnect(g_bt_detail_addr);
          } else {
            bool paired = false;
            for (int i = 0; i < g_bt_n; i++)
              if (strcmp(g_bt[i].addr, g_bt_detail_addr) == 0) paired = g_bt[i].paired;
            if (!paired) hui_bt_pair(g_bt_detail_addr);
            hui_bt_connect(g_bt_detail_addr);
          }
          bt_refresh_services(app);
          refresh_bt_list(app);
          ui2_app_dirty(app);
        } else if (h == 1) {
          hui_bt_forget(g_bt_detail_addr);
          bt_refresh_services(app);
          refresh_bt_list(app);
          ui2_nav_pop(true);
        } else if (h == 2) {
          if (!ui2_setting_force_disabled(app, HUI_SET_BT_CODEC)) {
            Ui2Launch l;
            l.mode = 2;
            copy_str(l.title, sizeof(l.title), "Sound Quality");
            ui2_nav_push(UI2_SCR_BT, &l, true);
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

  const int dev_n = g_bt_n > 0 ? g_bt_n : 1;
  const int sq_y = 143 + dev_n * 64 + 11;
  const int content_bottom = bt_list_bottom(g_bt_n, sq_y);
  st.max_scroll = (float)(content_bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    if (group_hit((int)f.x0, (int)f.y0, 40 - s, 1, 0) == 0) hit = 0;
    else {
      int dh = group_hit((int)f.x0, (int)f.y0, 143 - s, dev_n, 0);
      if (dh >= 0 && g_bt_n > 0) hit = 10 + dh;
      else if (group_hit((int)f.x0, (int)f.y0, sq_y - s, 1, 0) == 0) hit = 5;
    }
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int row = st.pressed_row;
      st.pressed_row = -1;
      if (row == 0) {
        bool cur_on = hui_setting_get(HUI_SET_BT_ON) > 0 || app.services.bt == HUI_LINK_CONNECTED ||
                      app.services.bt == HUI_LINK_CONNECTING || app.services.bt == HUI_LINK_IDLE;
        bool next = !cur_on;
        hui_bt_enable(next ? 1 : 0);
        if (!ui2_setting_force_disabled(app, HUI_SET_BT_ON)) hui_setting_set(HUI_SET_BT_ON, next ? 1 : 0);
        bt_refresh_services(app);
        if (next) {
          hui_bt_scan(1);
          st.scanning = true;
          st.scan_start_ms = halo_ms();
        } else {
          hui_bt_scan(0);
          st.scanning = false;
        }
        refresh_bt_list(app);
        ui2_app_dirty(app);
      } else if (row == 5) {
        if (!ui2_setting_force_disabled(app, HUI_SET_BT_CODEC)) {
          Ui2Launch l;
          l.mode = 2;
          copy_str(l.title, sizeof(l.title), "Sound Quality");
          ui2_nav_push(UI2_SCR_BT, &l, true);
        }
      } else if (row >= 10 && g_bt_n > 0) {
        int di = row - 10;
        if (di >= 0 && di < g_bt_n) {
          if (f.x0 >= 296.0f) {
            copy_str(g_bt_detail_addr, sizeof(g_bt_detail_addr), g_bt[di].addr);
            copy_str(g_bt_detail_name, sizeof(g_bt_detail_name), g_bt[di].name);
            Ui2Launch l;
            l.mode = 1;
            copy_str(l.title, sizeof(l.title), g_bt[di].name[0] ? g_bt[di].name : g_bt[di].addr);
            ui2_nav_push(UI2_SCR_BT, &l, true);
          } else {
            const hui_bt_device &dv = g_bt[di];
            if (dv.connected) {
              hui_bt_disconnect(dv.addr);
            } else {
              if (!dv.paired) hui_bt_pair(dv.addr);
              hui_bt_connect(dv.addr);
            }
            bt_refresh_services(app);
            refresh_bt_list(app);
          }
        }
      }
      ui2_app_dirty(app);
    } else if (!f.tap) {
      st.pressed_row = -1;
    }
  }
  // Tap header "Devices" to start/stop scanning.
  if (f.released && f.tap && !f.owner && f.y0 >= 108.0f && f.y0 < 139.0f && f.x0 >= 8.0f &&
      f.x0 < 352.0f) {
    st.scanning = !st.scanning;
    hui_bt_scan(st.scanning ? 1 : 0);
    if (st.scanning) st.scan_start_ms = halo_ms();
    refresh_bt_list(app);
    ui2_app_dirty(app);
  }
  // Animate busy sign while scanning.
  if (st.scanning) ui2_app_dirty(app);
}

// --- Wi-Fi -----------------------------------------------------------------
void draw_wifi_screen(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  ui2_page_stripes();
  const bool wifi_avail = app.caps.wifi && !ui2_setting_force_disabled(app, HUI_SET_WIFI_ON);
  if (!wifi_avail) {
    card_group(40, 1, [&](int, RowSpec &r) {
      r.title = "Wi-Fi";
      r.set_sub(app.caps.wifi ? ui2_setting_disabled_note(app, HUI_SET_WIFI_ON, "Unavailable on this hardware")
                              : "Unavailable on this hardware");
      r.disabled = true;
    });
    return;
  }
  const int s = sscroll(st);
  int32_t onv = hui_setting_get(HUI_SET_WIFI_ON);
  bool on = onv > 0 || app.services.wifi == HUI_LINK_CONNECTED ||
            app.services.wifi == HUI_LINK_CONNECTING || app.services.wifi == HUI_LINK_IDLE;
  card_group(40 - s, 1, [&](int, RowSpec &r) {
    r.title = "Wi-Fi";
    r.end = END_SWITCH;
    r.on = on;
    r.pressed = st.pressed_row == 0;
  });
  ui2_text_style(UI2_TS_HEAD, "Networks", 16, 132 - s, 0, 220);
  {
    int frame = 0;
    if (st.scanning) frame = (int)((halo_ms() - st.scan_start_ms) / 83u) % 12;
    char name[16];
    snprintf(name, sizeof(name), "busy_%d", frame);
    ui2_pic_draw_name(name, 92, 115 - s);
  }
  const int net_n = g_wifi_n > 0 ? g_wifi_n : 1;
  const int ny = 143 - s;
  card_group(ny, net_n, [&](int i, RowSpec &r) {
    if (g_wifi_n <= 0) {
      r.title = "No networks";
      r.set_sub("Tap Networks to scan");
      r.disabled = true;
      return;
    }
    const hui_wifi_net &wn = g_wifi[i];
    r.title = wn.ssid;
    char sub[64];
    if (wn.connected) copy_str(sub, sizeof(sub), "Connected");
    else if (app.services.wifi == HUI_LINK_CONNECTING && app.services.wifi_ssid[0] &&
             strcmp(app.services.wifi_ssid, wn.ssid) == 0)
      copy_str(sub, sizeof(sub), "Connecting");
    else if (wn.saved)
      copy_str(sub, sizeof(sub), "Saved");
    else
      sub[0] = 0;
    r.set_sub(sub);
    r.blue = wn.connected;
    r.end = END_NET;
    r.lock = wn.secured ? "sign_lock" : nullptr;
    int bars = 3;
    if (wn.rssi < -80) bars = 1;
    else if (wn.rssi < -65) bars = 2;
    if (wn.rssi == 0) bars = 3;
    static const char *const bars_names[3] = {"sign_wifi_1", "sign_wifi_2", "sign_wifi_3"};
    r.wifi = bars_names[bars - 1];
    r.pressed = false;
  });
  const int sw_y = 143 - s + net_n * 64 + 11;
  card_group(sw_y, 2, [&](int i, RowSpec &r) {
    r.end = END_SWITCH;
    r.title = i == 0 ? "AirPlay" : "DLNA";
    bool cap = i == 0 ? app.caps.airplay != 0 : app.caps.dlna != 0;
    r.on = cap && (i == 0 ? app.services.airplay != 0 : app.services.dlna != 0);
    r.disabled = !cap;
    r.pressed = false;
    if (!cap) r.set_sub("Unavailable");
  });
}

void update_wifi_screen(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  if (app.caps.wifi && (uint32_t)(halo_ms() - g_wifi_refresh_ms) >= 800u) {
    if (refresh_wifi_if_changed(app)) ui2_app_dirty(app);
  }
  const bool wifi_avail = app.caps.wifi && !ui2_setting_force_disabled(app, HUI_SET_WIFI_ON);
  if (!wifi_avail) return;

  const int net_n = g_wifi_n > 0 ? g_wifi_n : 1;
  const int sw_y = 143 + net_n * 64 + 11;
  const int content_bottom = sw_y + 2 * 64 + 4 + 12;
  st.max_scroll = (float)(content_bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    if (group_hit((int)f.x0, (int)f.y0, 40 - s, 1, 0) == 0) hit = 0;
    else {
      int nh = group_hit((int)f.x0, (int)f.y0, 143 - s, net_n, 0);
      if (nh >= 0 && g_wifi_n > 0) {
        hit = 10 + nh;
      } else if (group_hit((int)f.x0, (int)f.y0, sw_y - s, 2, 0) >= 0) {
        hit = 5 + group_hit((int)f.x0, (int)f.y0, sw_y - s, 2, 0);
      }
    }
  }
  if (f.down && hit != st.pressed_row) {
    st.pressed_row = hit;
    ui2_app_dirty(app);
  }
  if (f.released) {
    if (f.tap && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
      int row = st.pressed_row;
      st.pressed_row = -1;
      if (row == 0) {
        int32_t cur = hui_setting_get(HUI_SET_WIFI_ON);
        bool on = cur > 0 || app.services.wifi == HUI_LINK_CONNECTED ||
                  app.services.wifi == HUI_LINK_CONNECTING || app.services.wifi == HUI_LINK_IDLE;
        bool next = !on;
        hui_wifi_enable(next ? 1 : 0);
        if (!ui2_setting_force_disabled(app, HUI_SET_WIFI_ON)) hui_setting_set(HUI_SET_WIFI_ON, next ? 1 : 0);
        ui2_refresh_services(app);
        if (next) {
          hui_wifi_scan();
          st.scanning = true;
          st.scan_start_ms = halo_ms();
        } else {
          st.scanning = false;
        }
        refresh_wifi_list(app);
        ui2_app_dirty(app);
      } else if (row >= 10 && g_wifi_n > 0) {
        int ni = row - 10;
        if (ni >= 0 && ni < g_wifi_n) {
          const hui_wifi_net &wn = g_wifi[ni];
          if (!wn.connected) {
            if (wn.secured && !wn.saved) {
              copy_str(g_wifi_ssid, sizeof(g_wifi_ssid), wn.ssid);
              ui2_keyboard_open(app, "Password", "", 32, wifi_kb_done);
            } else {
              hui_wifi_connect(wn.ssid, "");
              ui2_refresh_services(app);
              refresh_wifi_list(app);
            }
          }
        }
      }
      ui2_app_dirty(app);
    } else if (!f.tap) {
      st.pressed_row = -1;
    }
  }
  // Header "Networks" tap: scan.
  if (f.released && f.tap && !f.owner && f.y0 >= 108.0f && f.y0 < 139.0f && f.x0 >= 8.0f &&
      f.x0 < 352.0f) {
    hui_wifi_scan();
    st.scanning = true;
    st.scan_start_ms = halo_ms();
    refresh_wifi_list(app);
    ui2_app_dirty(app);
  }
  // Long press a network row (600 ms): forget a saved/connected network.
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && !st.long_fired && f.y0 >= 143.0f) {
    int nh = group_hit((int)f.x0, (int)f.y0, 143 - s, net_n, 0);
    if (nh >= 0 && nh < g_wifi_n) {
      if ((int)(halo_ms() - f.t0) >= 600) {
        if (halo_finger_claim(&st)) {
          st.long_fired = true;
          const hui_wifi_net &wn = g_wifi[nh];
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
    if (st.pressed_row >= 0 && f.released) st.pressed_row = -1;
  }
  if (st.long_fired && f.down) ui2_app_dirty(app);
  if (st.scanning) ui2_app_dirty(app);
}

// ---------------------------------------------------------------------------
// Rescan screen
// ---------------------------------------------------------------------------
void draw_rescan(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  ui2_page_stripes();
  const int s = sscroll(st);
  const hui_scan_status &sc = app.scan;
  ui2_text_style(UI2_TS_HEAD, "Library", 16, 62 - s, 0, 300);
  const int g1y = 73 - s;
  card_group(g1y, 2, [&](int i, RowSpec &r) {
    r.pressed = st.pressed_row == i;
    if (i == 0) {
      r.title = "Automatic Scan";
      r.end = END_SWITCH;
      bool dis = ui2_setting_force_disabled(app, HUI_SET_SCAN_AUTO);
      r.disabled = dis;
      r.on = !dis && hui_setting_get(HUI_SET_SCAN_AUTO) > 0;
    } else {
      r.title = sc.running ? "Cancel Scan" : "Start Scan";
      r.set_sub(sc.running ? "Scan in progress" : "Scan card for music");
      r.end = END_ARROW;
    }
  });
  const int g2y = g1y + 2 * 64 + 11;
  card_group(g2y, 2, [&](int i, RowSpec &r) {
    if (i == 0) {
      r.title = "Progress";
      char sub[96];
      snprintf(sub, sizeof(sub), "%u files, %u tracks, %u failed", (unsigned)sc.files,
               (unsigned)sc.tracks, (unsigned)sc.failed);
      static char buf[96];
      copy_str(buf, sizeof(buf), sub);
      r.set_sub(buf);
    } else {
      r.title = "Folder";
      static char folder[160];
      copy_str(folder, sizeof(folder), sc.folder[0] ? sc.folder : "No scan started");
      r.set_sub(folder);
    }
  });
  const int by = g2y + 2 * 64 + 8;
  const bool eject_ok = app.caps.storage_info && app.caps.card_sd;
  draw_btn(UI2_BTN_SLATE, 8, by, 168, 48, sc.running ? "Cancel Scan" : "Scan Now",
           st.pressed_item == 0, true);
  draw_btn(UI2_BTN_SLATE, 184, by, 168, 48, "Eject Card", st.pressed_item == 1, eject_ok);
  char foot[128];
  if (sc.running)
    snprintf(foot, sizeof(foot), "Scanning %s", sc.folder[0] ? sc.folder : "card");
  else
    snprintf(foot, sizeof(foot), "Last scan: %u files, %u tracks, %u failed", (unsigned)sc.files,
             (unsigned)sc.tracks, (unsigned)sc.failed);
  ui2_text_style(UI2_TS_NOTE, foot, 180, by + 48 + 26, 1, 336);
}

void update_rescan(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  hui_get_scan_status(&app.scan);
  const int g1y = 73;
  const int g2y = 73 + 2 * 64 + 11;
  const int by = g2y + 2 * 64 + 8;
  const bool eject_ok = app.caps.storage_info && app.caps.card_sd;
  int hit_row = -1, hit_item = -1;
  if (f.pressed && !f.owner && f.y0 >= 44.0f) {
    st.touch_y0 = f.y0;
    st.last_y = f.y0;
    st.drag_scroll = false;
  }
  if (f.down && !f.dragging && !f.owner && f.y0 >= 44.0f) {
    if (group_hit((int)f.x0, (int)f.y0, g1y, 2, 0) >= 0) hit_row = group_hit((int)f.x0, (int)f.y0, g1y, 2, 0);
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
  add(labels[7], "Inter (OFL 1.1), Halo");
}

int about_bottom(const AboutData &ad) {
  if (!ad.avail) return 120;
  int bottom = 40 + ad.n * 64 + 4 + 12;
  if (ad.synthetic) bottom += 24 + 19;
  return bottom;
}

void draw_about(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  AboutData ad;
  build_about(app, ad);
  ui2_page_stripes();
  const int s = sscroll(st);
  if (!ad.avail) {
    card_group(40 - s, 1, [&](int, RowSpec &r) {
      r.title = "About";
      r.set_sub("Unavailable on this hardware");
      r.disabled = true;
    });
    return;
  }
  card_group(40 - s, ad.n, [&](int i, RowSpec &r) {
    if (i >= ad.n) return;
    r.title = ad.labels[i];
    r.set_sub(ad.vals[i]);
    r.pressed = false;
  });
  if (ad.synthetic) {
    ui2_text_style(UI2_TS_NOTE, "Preview data (fake provider)", 180,
                   40 + ad.n * 64 + 4 + 28 - s, 1, 336);
  }
}

void update_about(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  SState &st = state_of(page);
  HaloFinger &f = halo_finger;
  AboutData ad;
  build_about(app, ad);
  st.max_scroll = (float)(about_bottom(ad) - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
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

void diag_row_at(const Ui2App &app, int i, RowSpec &r, int &action) {
  (void)action;
  const HaloDiagnostics &dg = app.diag;
  r.end = END_NONE;
  r.disabled = false;
  char tmp[160], tmp2[96];
  switch (i) {
    case 0: {
      r.title = "Battery";
      halo_diag_format_percent(tmp, sizeof(tmp), dg.battery_percent_ok, dg.battery_percent);
      halo_diag_format_status(tmp2, sizeof(tmp2), &dg);
      static char sub[160];
      if (dg.battery_status_ok)
        snprintf(sub, sizeof(sub), "%s · %s", tmp, tmp2);
      else
        copy_str(sub, sizeof(sub), tmp);
      r.set_sub(sub);
      r.disabled = !dg.battery_percent_ok && !dg.battery_status_ok;
      break;
    }
    case 1: {
      r.title = "Voltage";
      halo_diag_format_voltage(tmp, sizeof(tmp), dg.battery_mv_ok, dg.battery_mv);
      char vb[32];
      halo_diag_format_voltage(vb, sizeof(vb), dg.vbus_ok, dg.vbus_mv);
      static char sub[160];
      if (dg.usb_online_ok)
        snprintf(sub, sizeof(sub), "%s · USB %s, VBUS %s", tmp,
                 dg.usb_online ? "online" : "off", vb);
      else
        snprintf(sub, sizeof(sub), "%s · USB unavailable", tmp);
      r.set_sub(sub);
      r.disabled = !dg.battery_mv_ok;
      break;
    }
    case 2: {
      r.title = "Memory";
      char mem[64];
      halo_diag_format_mem(mem, sizeof(mem), &dg);
      static char sub[160];
      if (dg.mem_ok)
        snprintf(sub, sizeof(sub), "%u%% used · %s", (unsigned)dg.mem_used_pct, mem);
      else
        copy_str(sub, sizeof(sub), "unavailable");
      r.set_sub(sub);
      r.disabled = !dg.mem_ok;
      break;
    }
    case 3: {
      r.title = "CPU";
      halo_diag_format_cpu(tmp, sizeof(tmp), &dg);
      char load[64];
      halo_diag_format_load(load, sizeof(load), &dg);
      static char sub[160];
      snprintf(sub, sizeof(sub), "%s · load %s", tmp, load);
      r.set_sub(sub);
      r.disabled = !dg.cpu_ok;
      break;
    }
    case 4: {
      r.title = "FPS";
      halo_diag_format_fps(tmp, sizeof(tmp), &dg);
      char loop[24], dirty[24];
      if (dg.loop_fps_ok)
        snprintf(loop, sizeof(loop), "%.1f/s", (double)dg.loop_fps);
      else
        copy_str(loop, sizeof(loop), "unavailable");
      if (dg.dirty_fps_ok)
        snprintf(dirty, sizeof(dirty), "%.1f/s", (double)dg.dirty_fps);
      else
        copy_str(dirty, sizeof(dirty), "unavailable");
      static char sub[160];
      snprintf(sub, sizeof(sub), "%s · loop %s, dirty %s", tmp, loop, dirty);
      r.set_sub(sub);
      r.disabled = !dg.fps_ok;
      break;
    }
    case 5: {
      r.title = "Frames";
      static char sub[160];
      if (dg.stats_ok)
        snprintf(sub, sizeof(sub), "%u frames · %u drawn, %u clean", (unsigned)dg.frames,
                 (unsigned)dg.dirty_frames, (unsigned)dg.clean_frames);
      else
        copy_str(sub, sizeof(sub), "unavailable");
      r.set_sub(sub);
      r.disabled = !dg.stats_ok;
      break;
    }
    case 6: {
      r.title = "Present";
      static char sub[160];
      if (dg.display_stats_ok)
        snprintf(sub, sizeof(sub), "copy %.2f ms, wait %.2f ms, eof %u", (double)dg.copy_ms,
                 (double)dg.wait_ms, (unsigned)dg.eof_timeouts);
      else
        copy_str(sub, sizeof(sub), "unavailable");
      r.set_sub(sub);
      r.disabled = !dg.display_stats_ok;
      break;
    }
    case 7: {
      r.title = "Uptime";
      halo_diag_format_uptime(tmp, sizeof(tmp), &dg);
      char clk[48];
      halo_diag_format_clock(clk, sizeof(clk), &dg);
      static char sub[160];
      snprintf(sub, sizeof(sub), "%s · %s", tmp, clk);
      r.set_sub(sub);
      r.disabled = !dg.uptime_ok && !dg.clock_ok;
      break;
    }
    case 8: {
      r.title = "Time";
      char clk[48];
      halo_diag_format_clock(clk, sizeof(clk), &dg);
      static char sub[96];
      copy_str(sub, sizeof(sub), clk);
      r.sub = sub;
      r.disabled = !dg.clock_ok;
      break;
    }
    case 9: {
      r.title = "Buttons";
      static char sub[192];
      if (!app.keys.available) {
        copy_str(sub, sizeof(sub), "No input device");
        r.disabled = true;
      } else {
        char val[64];
        halo_diag_format_keys(val, sizeof(val), &app.keys);
        if (app.keys.last_pressed_ok)
          snprintf(sub, sizeof(sub), "%s · Last: %s (%u), %u wakes", val,
                   app.keys.last_pressed_name, (unsigned)app.keys.last_pressed_code,
                   (unsigned)app.keys.wake_count);
        else
          snprintf(sub, sizeof(sub), "%s · No key pressed yet", val);
      }
      r.set_sub(sub);
      break;
    }
    case 10: {
      r.title = "LED Test";
      static char sub[160];
      if (app.led.active) {
        char lb[32];
        halo_diag_format_led(lb, sizeof(lb), &app.led);
        snprintf(sub, sizeof(sub), "%s · %s", lb,
                 app.led.step >= HALO_DIAG_LED_STEPS - 1 ? "Tap to stop test" : "Tap: next colour");
        r.end = END_ARROW;
      } else if (app.led.last_result < 0) {
        copy_str(sub, sizeof(sub), "LED control unavailable");
        r.disabled = true;
      } else {
        copy_str(sub, sizeof(sub), "idle · Tap to start test");
        r.end = END_ARROW;
      }
      r.set_sub(sub);
      break;
    }
    case 11: {
      r.title = "SD Card";
      halo_diag_format_sd(tmp, sizeof(tmp), &dg);
      static char sub[160];
      switch (dg.sd_error) {
        case HALO_DIAG_SD_ERR_NONE:
          snprintf(sub, sizeof(sub), "%s · Mounted, free / total", tmp);
          break;
        case HALO_DIAG_SD_ERR_ABSENT:
          snprintf(sub, sizeof(sub), "%s · No card inserted", tmp);
          r.disabled = true;
          break;
        case HALO_DIAG_SD_ERR_UNMOUNTED:
          snprintf(sub, sizeof(sub), "%s · Card present, not mounted", tmp);
          r.disabled = true;
          break;
        case HALO_DIAG_SD_ERR_STATVFS:
          snprintf(sub, sizeof(sub), "%s · Mounted, space unavailable", tmp);
          r.disabled = true;
          break;
        default:
          snprintf(sub, sizeof(sub), "%s · SD status unavailable", tmp);
          r.disabled = true;
          break;
      }
      r.set_sub(sub);
      break;
    }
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

void draw_diagnostics(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  ui2_page_stripes();
  if (!app.caps.diagnostics) {
    card_group(40, 1, [&](int, RowSpec &r) {
      r.title = "Diagnostics";
      r.set_sub("Unavailable on this hardware");
      r.disabled = true;
    });
    return;
  }
  const int s = sscroll(st);
  static const char *const heads[3] = {"Power", "System", "Screen"};
  DiagLayout dl = diag_layout();
  for (int sec = 0; sec < 3; sec++) {
    ui2_text_style(UI2_TS_HEAD, heads[sec], 16, dl.head_y[sec] - s, 0, 300);
    const int cy = dl.card_y[sec] - s;
    card_group(cy, dl.rows[sec], [&](int j, RowSpec &r) {
      int gi = dl.first[sec] + j;
      int action = 0;
      diag_row_at(app, gi, r, action);
      r.pressed = st.pressed_row == gi && !r.disabled;
      if (r.disabled) r.end = END_NONE;
    });
  }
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
  DiagLayout dl = diag_layout();
  st.max_scroll = (float)(dl.bottom - 480);
  if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
  if (st.scroll > st.max_scroll) st.scroll = st.max_scroll;
  scroll_press(st, f);
  if (scroll_move(st, f, st.max_scroll)) {
    st.pressed_row = -1;
    ui2_app_dirty(app);
  }
  const int s = sscroll(st);
  int hit = -1;
  if (f.down && !f.dragging && !f.owner && !st.drag_scroll && f.y0 >= 44.0f) {
    for (int sec = 0; sec < 3; sec++) {
      int h = group_hit((int)f.x0, (int)f.y0, dl.card_y[sec] - s, dl.rows[sec], 0);
      if (h >= 0) {
        hit = dl.first[sec] + h;
        break;
      }
    }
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
// Screen ops dispatch
// ---------------------------------------------------------------------------
void state_enter(Ui2App &app, Ui2Page &page) {
  SState &st = state_of(page);
  st = SState{};
  load_local_prefs();
  const int screen = page.screen;
  if (screen == UI2_SCR_SETTINGS) {
    const int mode = page.launch.mode;
    if (mode == SM_TOP_END) {
      st.max_scroll = (float)(settings_top_bottom() - 480);
      if (st.max_scroll < 0.0f) st.max_scroll = 0.0f;
      st.scroll = st.max_scroll;
      // Keep launch.mode as TOP for later draws after the initial scroll.
      page.launch.mode = SM_TOP;
    }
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
}

void ops_update(Ui2App &app, Ui2Page &page, float dt) {
  const int screen = page.screen;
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
    else if (mode == SM_PLAYER_OFF)
      update_local_choice(app, page, kPlayerOffOpts, 5, g_player_off_choice);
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
    default: break;
  }
}

void ops_draw(Ui2App &app, Ui2Page &page) {
  switch (page.screen) {
    case UI2_SCR_SETTINGS: {
      const int mode = page.launch.mode;
      if (mode == SM_TOP) draw_settings_top(app, page);
      else if (mode == SM_SOUND) draw_sound_page(app, page);
      else if (mode == SM_SCREEN_SLEEP) draw_screen_sleep_page(app, page);
      else if (mode == SM_LIBRARY) draw_library_info(app, page, false);
      else if (mode == SM_GENERAL) draw_general_page(app, page);
      else if (mode == SM_SCREEN_OFF) draw_local_choice(page, kScreenOffOpts, 5, g_screen_off_choice);
      else if (mode == SM_PLAYER_OFF) draw_local_choice(page, kPlayerOffOpts, 5, g_player_off_choice);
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
    default: break;
  }
}

void ops_leave(Ui2App &app, Ui2Page &page) {
  if (page.screen == UI2_SCR_DIAG) {
    HaloDiagLedStatus st;
    if (halo_diag_led_status(&st) == 0 && st.active) halo_diag_led_restore();
    halo_diag_led_status(&app.led);
  } else if (page.screen == UI2_SCR_SETTINGS && page.launch.mode == SM_TOP) {
    // Reset the per-visit power/restart error state when leaving Settings.
    app.power_err_rc = 0;
    app.reboot_err_rc = 0;
  } else if (page.screen == UI2_SCR_BT) {
    if (page.launch.mode == 0 && app.caps.bt) hui_bt_scan(0);
  } else if (page.screen == UI2_SCR_WIFI) {
    SState &st = state_of(page);
    st.scanning = false;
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
      if (page.screen >= UI2_SCR_SETTINGS && page.screen <= UI2_SCR_DIAG) ui2_app_dirty(app);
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

}  // namespace

// ---------------------------------------------------------------------------
// Group entry points
// ---------------------------------------------------------------------------
const Ui2ScreenOps *ui2_group_settings_ops(int screen) {
  if (screen >= UI2_SCR_SETTINGS && screen <= UI2_SCR_DIAG) return &kOps;
  return nullptr;
}

void ui2_group_settings_tick(Ui2App &app, float dt) {
  (void)app;
  (void)dt;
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
  if (strcmp(name, "bluetooth") == 0 || strcmp(name, "disabled_bt") == 0)
    return open_state(UI2_SCR_BT);
  if (strcmp(name, "bt_scanning") == 0 || strcmp(name, "bluetooth_scanning") == 0) {
    int rc = open_state(UI2_SCR_BT);
    hui_bt_scan(1);
    Ui2Page *top = ui2_nav_top();
    if (top) {
      SState &st = state_of(*top);
      st.scanning = true;
      st.scan_start_ms = halo_ms();
    }
    return rc;
  }
  if (strcmp(name, "bt_detail") == 0 || strcmp(name, "bluetooth_devices") == 0) {
    if (g_bt_n == 0) {
      // No real devices under the fake provider: keep the list page visible.
      return open_state(UI2_SCR_BT);
    }
    copy_str(g_bt_detail_addr, sizeof(g_bt_detail_addr), g_bt[0].addr);
    copy_str(g_bt_detail_name, sizeof(g_bt_detail_name), g_bt[0].name);
    return open_state(UI2_SCR_BT, 1, g_bt[0].name[0] ? g_bt[0].name : g_bt[0].addr);
  }
  if (strcmp(name, "bt_codec") == 0 || strcmp(name, "sound_quality") == 0)
    return open_state(UI2_SCR_BT, 2, "Sound Quality");
  if (strcmp(name, "wifi") == 0 || strcmp(name, "disabled_wifi") == 0)
    return open_state(UI2_SCR_WIFI);
  if (strcmp(name, "wifi_scan") == 0 || strcmp(name, "wifi_scanning") == 0) {
    int rc = open_state(UI2_SCR_WIFI);
    hui_wifi_scan();
    Ui2Page *top = ui2_nav_top();
    if (top) {
      SState &st = state_of(*top);
      st.scanning = true;
      st.scan_start_ms = halo_ms();
    }
    return rc;
  }
  if (strcmp(name, "wifi_keyboard") == 0 || strcmp(name, "wifi_password") == 0) {
    int rc = open_state(UI2_SCR_WIFI);
    if (g_wifi_n > 0) copy_str(g_wifi_ssid, sizeof(g_wifi_ssid), g_wifi[0].ssid);
    else copy_str(g_wifi_ssid, sizeof(g_wifi_ssid), "Attic");
    ui2_keyboard_open(app, "Password", "", 32, wifi_kb_done);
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
