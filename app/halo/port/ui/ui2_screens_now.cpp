// ui2_screens_now.cpp — UI2 Now Playing (17), Queue (16) and their overlays/modes.
// Owner: ui2-screens-now (round 8, claude #711). UI2-SPEC.md v2 sections 2,3,4,5,8,10,11
// (now_playing, now_playing_controls, now_playing_no_cover, lyrics, queue, output_sheet).
#include "ui2_screens.h"
#include "ui2_app.h"
#include "ui2_fonts.h"
#include "ui2_widgets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

// ---------------------------------------------------------------------------
// Layout constants (UI2-SPEC.md v2 tables)
// ---------------------------------------------------------------------------
const int kCoverX = 24, kCoverY = 76, kCoverSize = 312;
const int kTitleBase = 52, kSubBase = 70;
const int kTransportY0 = 374, kTransportY1 = 436;
const int kIconY = 385, kIconSize = 56;
const int kIconX[3] = {32, 152, 272};
const int kVolY = 436;
const int kControlsY0 = 76, kControlsY1 = 200;
const int kControlsFadeMs = 130;
const int kControlsHoldMs = 5000;
const int kOutputSlideMs = 270;
const int kLyricsTopBase = 113, kLyricsLinePitch = 42, kLyricsVisible = 7;
const int kQueueRowsY = 76, kQueueToolbarRowsY = 84, kQueueRowH = 64;

const uint32_t kDefTop = 0x2A2D33u;
const uint32_t kDefBot = 0x0B0C0Eu;
const uint32_t kQueueBg = 0x0B0C0Eu;
const uint32_t kQueueLine = 0x0B0C0Du;

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float fclampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float quad_out(float u) {
  u = fclampf(u, 0.0f, 1.0f);
  return 1.0f - (1.0f - u) * (1.0f - u);
}

uint32_t rgb_mix(uint32_t a, uint32_t b, float t) {
  t = fclampf(t, 0.0f, 1.0f);
  int ar = (int)((a >> 16) & 255u), ag = (int)((a >> 8) & 255u), ab = (int)(a & 255u);
  int br = (int)((b >> 16) & 255u), bg = (int)((b >> 8) & 255u), bb = (int)(b & 255u);
  int r = (int)lroundf((float)ar + ((float)br - (float)ar) * t);
  int g = (int)lroundf((float)ag + ((float)bg - (float)ag) * t);
  int bl = (int)lroundf((float)ab + ((float)bb - (float)ab) * t);
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}
inline uint32_t rgb_lighten(uint32_t c, float t) { return rgb_mix(c, 0xFFFFFFu, t); }
inline uint32_t rgb_darken(uint32_t c, float t) { return rgb_mix(c, 0x000000u, t); }

void unpack565(uint16_t c, int &r, int &g, int &b) {
  int r5 = (c >> 11) & 31, g6 = (c >> 5) & 63, b5 = c & 31;
  r = (r5 << 3) | (r5 >> 2);
  g = (g6 << 2) | (g6 >> 4);
  b = (b5 << 3) | (b5 >> 2);
}
inline uint16_t pack565(int r, int g, int b) {
  r = iclamp(r, 0, 255);
  g = iclamp(g, 0, 255);
  b = iclamp(b, 0, 255);
  return HALO_PX((uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)));
}

// ---------------------------------------------------------------------------
// Module state (fits Ui2Page::priv 1024 bytes)
// ---------------------------------------------------------------------------
struct NowState {
  bool controls_open = false;
  float controls_anim = 0.0f;
  uint32_t controls_until_ms = 0;
  int controls_arm = 0;        // 1..5 icons, 6 cover hide, 7 cover open

  bool lyrics_open = false;
  bool lyrics_force_loading = false;
  bool lyrics_force_unavailable = false;
  float lyrics_scroll = 0.0f;
  float lyrics_anim_px = 0.0f;
  float lyrics_scroll_base = 0.0f;
  bool lyrics_drag = false;
  bool lyrics_tap_armed = false;

  bool output_open = false;
  float output_anim = 0.0f;
  int out_arm = 0;             // 0 none, 1..5 row, 20 cancel, 21 above
  bool out_waiting = false;
  uint32_t out_wait_until_ms = 0;
  int out_row_pending = -1;
  int out_selected = 0;
  float out_spin_t = 0.0f;
  int out_spin_idx = 0;

  bool scrubbing = false;
  bool scrub_fine = false;
  bool scrub_moved = false;
  float scrub_ms = 0.0f;
  float scrub_fine_base = 0.0f;
  float scrub_fine_x0 = 0.0f;
  Ui2SliderDrag scrub_drag{};

  bool vol_drag = false;
  Ui2SliderDrag vol_slider_drag{};
  float vol_frac = 0.0f;

  int arm_transport = 0;       // 1 prev, 2 play, 3 next
  bool transport_holding = false;
  int transport_hold_dir = 0;
  int64_t transport_hold_base = 0;
  float transport_hold_acc = 0.0f;
  int64_t transport_last_seek = -1;

  int arm_speaker = 0;         // 1 left, 2 right
  int arm_cover = 0;

  bool no_cover_forced = false;
  uint32_t last_track_id = 0;
  int last_lyrics_cur = -2;
  int last_lyrics_state = -1;
  int last_lyrics_count = -1;
  uint32_t last_lyrics_track = 0;

  // Queue state
  bool toolbar_open = false;
  bool edit_mode = false;
  int q_arm_tool = 0;          // 1 Clear, 2 Edit/Done
  int pressed_row = -1;
  int menu_row = -1;
  int menu_arm = 0;            // 0 none, 1..6 row, 20 cancel, 21 outside
  char menu_title[128] = {0};
  int delete_arm_row = -1;
  bool delete_pressed = false;
  int grip_row = -1;
  float grip_y0 = 0.0f;
  int grip_to = -1;
  bool pull_ready = false;
  bool force_loading = false;
  int last_list_count = -1;
  int last_top_y = -1;
  int q_count = 0;
  int64_t q_total_ms = 0;
  bool q_summary_valid = false;
  uint32_t q_summary_pb_count = 0xFFFFFFFFu;
  float last_scroll = 0.0f;
};
static_assert(sizeof(NowState) <= 1024, "NowState exceeds Ui2Page::priv");

NowState &now_state(Ui2Page &page) {
  page.priv_used = true;
  return *reinterpret_cast<NowState *>(page.priv);
}

// ---------------------------------------------------------------------------
// 312 px exact-size Now Playing cover cache + dark lyrics copy
// ---------------------------------------------------------------------------
uint16_t g_np_px[kCoverSize * kCoverSize];
uint16_t g_np_dark_px[kCoverSize * kCoverSize];
bool g_np_valid = false;
bool g_np_show_cover = false;
bool g_np_dark_valid = false;
uint32_t g_np_art = 0;
int g_np_src_px = 0;
uint32_t g_np_bg_top = kDefTop;
uint32_t g_np_bg_bot = kDefBot;

void compute_np_bg() {
  uint64_t sr = 0, sg = 0, sb = 0;
  int n = 0;
  for (int y = 0; y < kCoverSize; y += 8) {
    for (int x = 0; x < kCoverSize; x += 8) {
      int r, g, b;
      unpack565(g_np_px[y * kCoverSize + x], r, g, b);
      sr += (uint64_t)r;
      sg += (uint64_t)g;
      sb += (uint64_t)b;
      n++;
    }
  }
  if (n <= 0) {
    g_np_bg_top = kDefTop;
    g_np_bg_bot = kDefBot;
    return;
  }
  int ar = (int)(sr / (uint64_t)n), ag = (int)(sg / (uint64_t)n), ab = (int)(sb / (uint64_t)n);
  int tr = iclamp((int)((float)ar * 0.36f) + 14, 10, 108);
  int tg = iclamp((int)((float)ag * 0.36f) + 14, 10, 108);
  int tb = iclamp((int)((float)ab * 0.36f) + 14, 10, 108);
  g_np_bg_top = ((uint32_t)tr << 16) | ((uint32_t)tg << 8) | (uint32_t)tb;
  g_np_bg_bot = rgb_darken(g_np_bg_top, 0.58f);
}

void build_np_dark() {
  for (int i = 0; i < kCoverSize * kCoverSize; i++) {
    int r, g, b;
    unpack565(g_np_px[i], r, g, b);
    g_np_dark_px[i] = pack565((r * 158) / 255, (g * 158) / 255, (b * 158) / 255);
  }
  g_np_dark_valid = true;
}

// Build the 312 x 312 cover once per song from the best available source:
// native 312 first (future core/pl_art), then 240, then 360; never live-scaled.
bool ensure_np_cover(Ui2App &app, bool no_cover_forced) {
  bool changed = false;
  if (!app.has_track) {
    // No track: drop the previous song's cover so it cannot stay on screen.
    changed = g_np_valid || g_np_show_cover || g_np_dark_valid || g_np_art != 0;
    g_np_valid = false;
    g_np_show_cover = false;
    g_np_dark_valid = false;
    g_np_art = 0;
    g_np_src_px = 0;
    return changed;
  }
  const uint32_t art = no_cover_forced ? 0 : app.tr.art;
  if (art == 0) {
    return false;
  }
  if (g_np_art != art) {
    if (g_np_valid || g_np_show_cover) changed = true;
    g_np_art = art;
    g_np_valid = false;
    g_np_show_cover = false;
    g_np_dark_valid = false;
    g_np_src_px = 0;
  }
  const uint16_t *src = ui2_cover_get(app, art, 312);
  int kind = 312;
  if (!src) {
    src = ui2_cover_get(app, art, 240);
    kind = 240;
    if (!src) {
      if (!hui_art_pending(art, 240)) {
        src = ui2_cover_get(app, art, 360);
        kind = 360;
      }
    }
  }
  if (!src) {
    const bool pending = hui_art_pending(art, 312) || hui_art_pending(art, 240) ||
                         hui_art_pending(art, 360);
    if (!pending) {
      if (g_np_show_cover) {
        g_np_show_cover = false;
        g_np_valid = false;
        g_np_dark_valid = false;
        changed = true;
      }
    } else if (g_np_valid && g_np_show_cover) {
      // Keep the old cover while the new one is still decoding.
    } else if (g_np_show_cover) {
      g_np_show_cover = false;
      changed = true;
    }
    return changed;
  }
  if (g_np_valid && g_np_show_cover && g_np_art == art) {
    if (g_np_src_px == 312 || kind != 312) return changed;
    // A native 312 source just became available: rebuild once from it.
  }
  const int n = kCoverSize;
  if (kind == 312) {
    memcpy(g_np_px, src, (size_t)n * n * sizeof(uint16_t));
  } else {
    const int sw = kind;
    for (int y = 0; y < n; y++) {
      const int sy = imin(sw - 1, (y * sw) / n);
      for (int x = 0; x < n; x++) {
        const int sx = imin(sw - 1, (x * sw) / n);
        g_np_px[y * n + x] = src[sy * sw + sx];
      }
    }
  }
  g_np_src_px = kind;
  g_np_valid = true;
  g_np_show_cover = true;
  g_np_dark_valid = false;
  compute_np_bg();
  changed = true;
  return changed;
}

// Band-clipped raw RGB565 copy (native host order; HALO_PX is identity).
void blit565_band(const uint16_t *src, int sw, int sh, int dx, int dy, int clip_y0, int clip_y1) {
  if (!src || sw <= 0 || sh <= 0) return;
  const int y0 = imax(hb.y, imax(clip_y0, dy));
  const int y1 = imin(hb.y + hb.rows - 1, imin(clip_y1, dy + sh - 1));
  const int x0 = imax(hb.x0, imax(0, dx));
  const int x1 = imin(hb.x1, imin(HALO_W - 1, dx + sw - 1));
  if (y0 > y1 || x0 > x1) return;
  for (int y = y0; y <= y1; y++) {
    const uint16_t *srow = src + (size_t)(y - dy) * sw + (x0 - dx);
    uint16_t *drow = halo_row(y);
    for (int x = x0; x <= x1; x++) drow[x] = srow[x - x0];
  }
}

void copy_str_local(char *dst, size_t n, const char *src) {
  if (!n) return;
  if (!src) src = "";
  size_t i = 0;
  for (; i + 1 < n && src[i]; i++) dst[i] = src[i];
  dst[i] = 0;
}

void np_subtitle(const Ui2App &app, char *out, size_t n) {
  if (!out || !n) return;
  out[0] = 0;
  if (!app.has_track) return;
  const char *artist = app.tr.artist;
  const char *album = app.tr.album;
  if (artist[0] && album[0]) {
    snprintf(out, n, "%s – %s", artist, album);
  } else if (artist[0]) {
    copy_str_local(out, n, artist);
  } else if (album[0]) {
    copy_str_local(out, n, album);
  } else {
    copy_str_local(out, n, "Unknown Artist");
  }
}

// ---------------------------------------------------------------------------
// Shared drawing helpers
// ---------------------------------------------------------------------------
void draw_title_panel_colors(bool with_cover) {
  const uint32_t top = with_cover ? g_np_bg_top : kDefTop;
  ui2_gradient_v(0, 32, 359, 75, rgb_lighten(top, 0.16f), top);
  ui2_fill_alpha(0, 32, 359, 32, 0xFFFFFF, 41);
}

void draw_np_background(bool with_cover) {
  const uint32_t top = with_cover ? g_np_bg_top : kDefTop;
  const uint32_t bot = with_cover ? g_np_bg_bot : kDefBot;
  draw_title_panel_colors(with_cover);
  ui2_gradient_v(0, 76, 359, 387, top, bot);
  ui2_fill(0, 388, 359, 388, rgb_darken(bot, 0.55f));
  ui2_fill_alpha(0, 389, 359, 389, 0xFFFFFF, 51);
  ui2_gradient_v(0, 390, 359, 479, rgb_lighten(bot, 0.15f), bot);
}

void draw_cover_frame(bool dark, bool with_cover) {
  // Subtle shadow around the 312 cover (outside the cover rectangle only).
  ui2_fill_alpha(19, 78, 23, 385, 0x000000, 90);
  ui2_fill_alpha(336, 78, 340, 385, 0x000000, 90);
  ui2_fill_alpha(24, 72, 335, 75, 0x000000, 66);
  if (with_cover) {
    if (dark) {
      if (!g_np_dark_valid) build_np_dark();
      blit565_band(g_np_dark_px, kCoverSize, kCoverSize, kCoverX, kCoverY, kCoverY,
                   kCoverY + kCoverSize - 1);
    } else {
      blit565_band(g_np_px, kCoverSize, kCoverSize, kCoverX, kCoverY, kCoverY,
                   kCoverY + kCoverSize - 1);
    }
    return;
  }
  if (!ui2_pic_draw_name("cover_312", kCoverX, kCoverY)) {
    ui2_gradient_v(kCoverX, kCoverY, kCoverX + kCoverSize - 1, kCoverY + kCoverSize - 1, 0x3A3E45,
                   0x111316);
  }
  if (dark) ui2_fill_alpha(kCoverX, kCoverY, kCoverX + kCoverSize - 1, kCoverY + kCoverSize - 1,
                          0x000000, 97);
}

// Raw 64 px cover for Queue rows; falls back to the shipped default record.
void draw_cover64(Ui2App &app, uint32_t art, int x, int y) {
  const uint16_t *src = art ? ui2_cover_get(app, art, 64) : nullptr;
  if (src) {
    blit565_band(src, 64, 64, x, y, y, y + 63);
  } else if (!ui2_pic_draw_name("cover_64", x, y)) {
    ui2_fill(x, y, x + 63, y + 63, 0x30343A);
  }
}

void draw_scrubber_alpha(float frac, int alpha) {
  if (alpha <= 0) return;
  Ui2Slider s = ui2_slider_scrub();
  const Ui2SliderGeom g = ui2_slider_geom(s, frac);
  if (s.track) ui2_nine_a(s.track, s.x, s.y, s.w, s.h, alpha);
  if (s.fill && g.fill_w > 0) ui2_nine_a(s.fill, s.x, s.y, g.fill_w, s.h, alpha);
  if (s.knob_w > 0) ui2_pic_draw_name_a(s.knob_w >= 38 ? "knob" : "knob_small", g.knob_x, g.knob_y, alpha);
}

bool make_time_strings(const Ui2App &app, const NowState &st, char *elapsed, size_t ne,
                       char *remaining, size_t nr, float *out_frac) {
  (void)ne;
  (void)nr;  const int64_t dur_ms = app.pb.duration_ms > 0 ? app.pb.duration_ms : (int64_t)app.tr.duration_ms;
  int64_t pos_ms = st.scrubbing ? (int64_t)lroundf(st.scrub_ms) : (int64_t)app.pb.position_ms;
  if (pos_ms < 0) pos_ms = 0;
  if (dur_ms > 0 && pos_ms > dur_ms) pos_ms = dur_ms;
  int esec = (int)(pos_ms / 1000);
  int dsec = dur_ms > 0 ? (int)(dur_ms / 1000) : 0;
  if (esec < 0) esec = 0;
  if (esec > dsec && dur_ms > 0) esec = dsec;
  ui2_fmt_time(elapsed, esec, false);
  ui2_fmt_time(remaining, dsec - esec, true);
  float frac = dur_ms > 0 ? (float)pos_ms / (float)dur_ms : 0.0f;
  if (out_frac) *out_frac = fclampf(frac, 0.0f, 1.0f);
  return dur_ms > 0;
}

// ---------------------------------------------------------------------------
// Output sheet options
// ---------------------------------------------------------------------------
struct OutOption {
  char label[40];
  bool available;
};

int output_options(const Ui2App &app, OutOption out[5]) {
  copy_str_local(out[0].label, sizeof(out[0].label), "Headphones");
  out[0].available = true;
  copy_str_local(out[1].label, sizeof(out[1].label), "Balanced 2.5 mm");
  out[1].available = app.caps.balanced || (app.services.jacks & HUI_JACK_BALANCED) != 0;
  copy_str_local(out[2].label, sizeof(out[2].label), "Line Out");
  out[2].available = app.caps.lineout || (app.services.jacks & HUI_JACK_LINEOUT) != 0;
  copy_str_local(out[3].label, sizeof(out[3].label), "USB DAC");
  out[3].available = app.caps.usb_dac || (app.services.jacks & HUI_JACK_USB_DAC) != 0;
  if (app.services.bt_name[0])
    copy_str_local(out[4].label, sizeof(out[4].label), app.services.bt_name);
  else
    copy_str_local(out[4].label, sizeof(out[4].label), "Night Drive");
  out[4].available = app.caps.bt != 0;
  return 5;
}

int port_to_option(hui_port p) {
  switch (p) {
    case HUI_PORT_BALANCED: return 1;
    case HUI_PORT_LINEOUT: return 2;
    case HUI_PORT_USB_DAC: return 3;
    case HUI_PORT_BLUETOOTH: return 4;
    case HUI_PORT_HEADPHONE:
    default: return 0;
  }
}

// ---------------------------------------------------------------------------
// Queue summary and list sync
// ---------------------------------------------------------------------------
void recompute_queue_summary(Ui2App &app, NowState &st, int count) {
  int64_t total = 0;
  hui_row buf[16];
  int i = 0;
  int guard = 0;
  while (i < count && guard < 4096) {
    int want = imin(16, count - i);
    int got = hui_queue_rows(i, want, buf);
    if (got <= 0) break;
    for (int k = 0; k < got; k++) total += (int64_t)buf[k].duration_ms;
    i += got;
    guard += got;
  }
  st.q_count = count;
  st.q_total_ms = total;
  st.q_summary_valid = true;
  st.q_summary_pb_count = (uint32_t)app.pb.count;
}

void queue_sync_list(Ui2App &app, Ui2Page &page, NowState &st, bool force) {
  const int count = app.pb.count > 0 ? app.pb.count : 0;
  if (!st.q_summary_valid || (uint32_t)count != st.q_summary_pb_count) {
    recompute_queue_summary(app, st, count);
  }
  const int want_top = st.toolbar_open ? kQueueToolbarRowsY : kQueueRowsY;
  if (force || st.last_list_count != count || st.last_top_y != want_top) {
    page.list.row_h = kQueueRowH;
    page.list.top_y = want_top;
    const bool preserve = !force && st.last_list_count == count && st.last_top_y == want_top;
    ui2_list_set_count(page.list, count, preserve);
    st.last_list_count = count;
    st.last_top_y = want_top;
    st.last_scroll = page.list.list.scroll;
  }
}

int queue_row_at(const Ui2Page &page, const NowState &st, int count, float x, float y) {
  (void)x;
  const int rows_top = st.toolbar_open ? kQueueToolbarRowsY : kQueueRowsY;
  if (y < (float)rows_top || y >= 480.0f) return -1;
  const int top = (int)lroundf(page.list.list.scroll);
  const int row = (int)floorf((y - (float)top) / (float)kQueueRowH);
  if (row < 0 || row >= count) return -1;
  return row;
}

// ---------------------------------------------------------------------------
// Drawing: Queue content (used by screen 16 and Now Playing queue mode)
// ---------------------------------------------------------------------------
void draw_queue_row(Ui2App &app, NowState &st, const hui_row &row, int idx, int y, bool edit) {
  if (edit) {
    ui2_tile_pic("row_dark", 0, y, 360, kQueueRowH);
    ui2_pic_draw_name("sign_minus", 10, y + 16);
    ui2_text_style(UI2_TS_ROW_DARK, row.title, 54, y + 27, 0, 250);
    ui2_text_style(UI2_TS_SUB_DARK, row.subtitle, 54, y + 50, 0, 250);
    ui2_pic_draw_name("sign_grip", 320, y + 16);
    if (st.delete_arm_row == idx) {
      ui2_tool_button_draw(UI2_TOOL_RED, 264, y + 76, 88, "Delete", false, 40);
    }
    return;
  }
  ui2_tile_pic("row_dark", 0, y, 360, kQueueRowH);
  draw_cover64(app, row.art, 0, y);
  ui2_fill(0, y + 63, 63, y + 63, kQueueLine);
  const bool cur = app.pb.index >= 0 && idx == app.pb.index;
  if (cur) {
    ui2_text_style(UI2_TS_ROW_DARK, row.title, 76, y + 27, 0, 192);
    ui2_text_style(UI2_TS_SUB_DARK, row.subtitle, 76, y + 50, 0, 216);
    ui2_pic_draw_name("mark_playing_dark", 272, y + 20);
  } else {
    ui2_text_style(UI2_TS_ROW_DARK, row.title, 76, y + 27, 0, 216);
    ui2_text_style(UI2_TS_SUB_DARK, row.subtitle, 76, y + 50, 0, 216);
  }
  char dur[16];
  ui2_fmt_time(dur, (int)(row.duration_ms / 1000u), false);
  ui2_text_style(UI2_TS_DUR_DARK, dur, 348, y + 39, 2, 48);
  if (st.pressed_row == idx) {
    // Light pressed wash over the charcoal row.
    ui2_fill_alpha(0, y, 359, y + 63, 0xFFFFFF, 20);
  }
}

void draw_queue_toolbar(const NowState &st) {
  ui2_tile_pic("strip_tool", 0, 32, 360, 52);
  const bool clear_p = st.q_arm_tool == 1;
  const bool edit_p = st.q_arm_tool == 2;
  ui2_tool_button_draw(UI2_TOOL_SLATE, 8, 39, 100, "Clear", clear_p, 40);
  ui2_tool_button_draw(UI2_TOOL_BLUE, 252, 39, 100, st.edit_mode ? "Done" : "Edit", edit_p, 40);
}

void draw_queue_header(const NowState &st) {
  draw_title_panel_colors(false);
  ui2_text_style(UI2_TS_NP_TITLE, "Queue", 180, kTitleBase, 1, 348);
  char sub[64];
  int mins = (int)(st.q_total_ms / 60000);
  if (mins < 0) mins = 0;
  snprintf(sub, sizeof(sub), "%d song%s, %d min", st.q_count, st.q_count == 1 ? "" : "s", mins);
  ui2_text_style(UI2_TS_NP_SUB, sub, 180, kSubBase, 1, 348);
}

void draw_queue_empty(bool loading) {
  if (loading) {
    ui2_text_style(UI2_TS_NP_TITLE, "Loading...", 180, 236, 1, 300);
    ui2_text_style(UI2_TS_NP_SUB, "Preparing queue", 180, 264, 1, 300);
  } else {
    ui2_text_style(UI2_TS_NP_TITLE, "Queue is empty", 180, 236, 1, 300);
    ui2_text_style(UI2_TS_NP_SUB, "Play a song to fill the queue", 180, 264, 1, 300);
  }
}

void queue_menu_geometry(const char *labels[6]) {
  labels[0] = "Play Next";
  labels[1] = "Add to Queue";
  labels[2] = "Add to Playlist";
  labels[3] = "Favourite";
  labels[4] = "Go to Album";
  labels[5] = "Song Info";
}

void draw_queue_menu(const Ui2App &app, const NowState &st) {
  // Darken the page once (static while the menu is open).
  ui2_fill_alpha(0, 0, 359, 479, 0x000000, 153);
  ui2_gradient_v(0, 36, 359, 79, 0x4A4D52u, 0x26282Bu);
  ui2_fill_alpha(0, 36, 359, 36, 0xFFFFFF, 77);
  ui2_text_style(UI2_TS_BUTTON, st.menu_title[0] ? st.menu_title : "Song", 180, 64, 1, 320);
  const char *labels[6];
  queue_menu_geometry(labels);
  for (int i = 0; i < 6; i++) {
    const int y = 80 + 56 * i;
    ui2_tile_pic("sheet_row", 0, y, 360, 56);
    const bool pressed = st.menu_arm == i + 1;
    ui2_text_style(pressed ? UI2_TS_ROW_BLUE : UI2_TS_ROW, labels[i], 20, y + 35, 0, 270);
  }
  ui2_gradient_v(0, 416, 359, 479, 0x2C2E31u, 0x0E0F10u);
  ui2_button_draw(UI2_BTN_BLACK, 16, 424, 328, "Cancel", st.menu_arm == 20, 48);
  (void)app;
}

void draw_queue_content(Ui2App &app, Ui2Page &page, NowState &st) {
  ui2_fill(0, 32, 359, 479, kQueueBg);
  const int count = app.pb.count > 0 ? app.pb.count : 0;
  const bool loading = st.force_loading || (count == 0 && app.pb.state == HUI_ENG_LOADING);
  const int rows_top = st.toolbar_open ? kQueueToolbarRowsY : kQueueRowsY;
  const int top = (int)lroundf(page.list.list.scroll);
  const int band_y0 = hb.y;
  const int band_y1 = hb.y + hb.rows - 1;
  // While loading, show the loading words alone instead of over stale rows.
  if (!loading) for (int i = 0; i < count; i++) {
    const int y = top + i * kQueueRowH;
    if (y + kQueueRowH - 1 < rows_top || y >= 480) continue;
    if (y + kQueueRowH - 1 < band_y0 || y > band_y1) continue;
    hui_row row;
    if (hui_queue_rows(i, 1, &row) != 1) continue;
    draw_queue_row(app, st, row, i, y, st.edit_mode);
  }
  if (st.toolbar_open && band_y1 >= 32 && band_y0 <= 83) {
    draw_queue_toolbar(st);
  } else if (!st.toolbar_open && band_y1 >= 32 && band_y0 <= 75) {
    draw_queue_header(st);
  }
  if (band_y1 >= 76 && band_y0 <= 90) {
    if (st.toolbar_open) {
      if (band_y1 >= 84 && band_y0 <= 89) ui2_tile_pic("bar_shadow", 0, 84, 360, 6);
    } else {
      ui2_tile_pic("bar_shadow", 0, 76, 360, 6);
    }
  }
  if (loading) {
    draw_queue_empty(true);
  } else if (count == 0) {
    draw_queue_empty(false);
  }
  if (st.menu_row >= 0) draw_queue_menu(app, st);
}

// ---------------------------------------------------------------------------
// Drawing: Now Playing page and its overlays
// ---------------------------------------------------------------------------
void draw_np_titles(const Ui2App &app) {
  if (app.has_track) {
    char sub[320];
    np_subtitle(app, sub, sizeof(sub));
    const char *title = app.tr.title[0] ? app.tr.title : "Unknown Title";
    ui2_text_fade(UI2_TS_NP_TITLE, title, 180, kTitleBase, 1, 328);
    ui2_text_fade(UI2_TS_NP_SUB, sub, 180, kSubBase, 1, 328);
  } else {
    const bool loading = app.pb.state == HUI_ENG_LOADING || app.track_id != 0;
    ui2_text_style(UI2_TS_NP_TITLE, loading ? "Loading..." : "Nothing playing", 180, kTitleBase, 1, 328);
    ui2_text_style(UI2_TS_NP_SUB, loading ? "Opening track" : "Tap play to start", 180, kSubBase, 1, 328);
  }
}

void draw_lyrics_text(Ui2App &app, NowState &st) {
  if (st.lyrics_force_loading) {
    ui2_text_style(UI2_TS_NP_SUB, "Loading lyrics...", 180, 240, 1, 300);
    return;
  }
  if (st.lyrics_force_unavailable) {
    ui2_text_style(UI2_TS_NP_SUB, "Lyrics unavailable", 180, 240, 1, 300);
    return;
  }
  const int lstate = app.lyrics_state;
  if (lstate == 2 && app.lyrics_count > 0) {
    const int64_t pos = (int64_t)app.pb.position_ms;
    int cur = ui2_lyrics_current_line(app, pos);
    int count = app.lyrics_count;
    int first = 0;
    if (cur >= 0) {
      first = cur - 2;
      if (first < 0) first = 0;
      if (first > count - kLyricsVisible) first = count - kLyricsVisible;
    }
    if (first < 0) first = 0;
    for (int i = 0; i < kLyricsVisible && first + i < count; i++) {
      const int idx = first + i;
      const bool is_cur = idx == cur;
      const int baseline = (int)lroundf((float)(kLyricsTopBase + i * kLyricsLinePitch) +
                                        st.lyrics_scroll + st.lyrics_anim_px);
      ui2_text_fade(is_cur ? UI2_TS_LYRIC_ON : UI2_TS_LYRIC, app.lyrics_text[idx], 180, baseline, 1, 328);
    }
  } else if (lstate == 1 || lstate == 5) {
    ui2_text_style(UI2_TS_NP_SUB, "Loading lyrics...", 180, 240, 1, 300);
  } else if (lstate == 3) {
    ui2_text_style(UI2_TS_NP_SUB, "No lyrics for this track", 180, 232, 1, 320);
    ui2_text_style(UI2_TS_LYRIC, "This track has no lyrics", 180, 264, 1, 320);
  } else {
    ui2_text_style(UI2_TS_NP_SUB, "Lyrics unavailable", 180, 240, 1, 300);
  }
}

void draw_controls_overlay(const Ui2App &app, NowState &st) {
  const float a = fclampf(st.controls_anim, 0.0f, 1.0f);
  if (a <= 0.0f) return;
  const int alpha = (int)lroundf(a * 255.0f);
  // np_overlay: dark glass over the top of the cover (76..199).
  ui2_fill_alpha(0, kControlsY0, 359, kControlsY1 - 1, 0x0A0C0E, (int)lroundf(158.0f * a));
  ui2_fill_alpha(0, kControlsY0, 359, 94, 0xFFFFFF, (int)lroundf(26.0f * a));
  ui2_fill_alpha(0, kControlsY1 - 1, 359, kControlsY1 - 1, 0xFFFFFF, (int)lroundf(61.0f * a));
  ui2_tile_pic("bar_shadow", 0, 200, 360, 6);

  char line[32];
  int idx = app.pb.index >= 0 ? app.pb.index + 1 : 0;
  int count = app.pb.count > 0 ? app.pb.count : 0;
  if (count > 0 && idx < 1) idx = 1;
  if (idx > count) idx = count;
  snprintf(line, sizeof(line), "%d of %d", idx, count);
  ui2_text_style_a(UI2_TS_NP_TIME, line, 180, 96, 1, 348, a);

  char elapsed[16], remaining[16];
  float frac = 0.0f;
  make_time_strings(app, st, elapsed, sizeof(elapsed), remaining, sizeof(remaining), &frac);
  ui2_text_style_a(UI2_TS_NP_TIME, elapsed, 58, 128, 2, 46, a);
  ui2_text_style_a(UI2_TS_NP_TIME, remaining, 302, 128, 0, 50, a);
  draw_scrubber_alpha(frac, alpha);

  const bool one_repeat = app.pb.repeat == HUI_REPEAT_ONE;
  const char *icon = "sym_repeat";
  if (one_repeat)
    icon = "sym_repeat_one_on";
  else if (app.pb.repeat == HUI_REPEAT_ALL)
    icon = "sym_repeat_on";
  const char *icons[5];
  icons[0] = icon;
  icons[1] = app.pb.shuffle ? "sym_shuffle_on" : "sym_shuffle";
  icons[2] = app.has_track && app.tr.favorite ? "sym_heart_on" : "sym_heart";
  icons[3] = st.lyrics_open ? "sym_lyrics_on" : "sym_lyrics";
  icons[4] = "sym_list";
  for (int i = 0; i < 5; i++) {
    const int x = 16 + 72 * i;
    const int cx = x + 20, cy = 152 + 20;
    if (st.controls_arm == i + 1) halo_circle((float)cx, (float)cy, 24.0f, 0xFFFFFF, 0.14f * a);
    ui2_pic_draw_name_a(icons[i], x, 152, alpha);
  }
}

void draw_transport(const Ui2App &app, const NowState &st) {
  const bool playing = app.pb.state == HUI_ENG_PLAYING;
  const char *names[3];
  names[0] = "sym_previous";
  names[1] = playing ? "sym_pause" : "sym_play";
  names[2] = "sym_next";
  for (int i = 0; i < 3; i++) {
    if (st.arm_transport == i + 1 && halo_finger.down && !halo_finger.dragging) {
      halo_circle((float)(kIconX[i] + kIconSize / 2), (float)(kIconY + kIconSize / 2), 28.0f,
                  0xFFFFFF, 0.14f);
    }
    ui2_pic_draw_name(names[i], kIconX[i], kIconY);
  }
}

void draw_volume_row(Ui2App &app, NowState &st) {
  const bool fixed = app.pb.volume_fixed != 0;
  const int spk_alpha = fixed ? 120 : 255;
  ui2_pic_draw_name_a("sym_speaker_0", 8, 442, spk_alpha);
  if (st.arm_speaker == 2 && halo_finger.down && !halo_finger.dragging)
    halo_circle(336.0f, 458.0f, 20.0f, 0xFFFFFF, 0.16f);
  ui2_pic_draw_name_a("sym_speaker_3", 320, 442, spk_alpha);
  if (fixed) {
    ui2_text_style(UI2_TS_NP_SUB, "Fixed volume", 180, 465, 1, 240);
    return;
  }
  float frac = app.pb.volume / 100.0f;
  if (st.vol_drag) frac = st.vol_frac;
  frac = fclampf(frac, 0.0f, 1.0f);
  ui2_slider_draw(ui2_slider_volume(), frac);
}

void draw_output_sheet(Ui2App &app, NowState &st) {
  const float a = fclampf(st.output_anim, 0.0f, 1.0f);
  if (a <= 0.0f) return;
  // Darkened page behind the sheet (top strip visible above y=92).
  const uint32_t base = g_np_show_cover ? g_np_bg_top : kDefTop;
  ui2_gradient_v(0, 32, 359, 479, rgb_darken(base, 0.45f), rgb_darken(base, 0.72f));
  if (app.has_track) {
    char sub[320];
    np_subtitle(app, sub, sizeof(sub));
    const char *title = app.tr.title[0] ? app.tr.title : "Unknown Title";
    ui2_text_style_a(UI2_TS_NP_TITLE, title, 180, kTitleBase, 1, 328, 0.45f);
    ui2_text_style_a(UI2_TS_NP_SUB, sub, 180, kSubBase, 1, 328, 0.45f);
  }
  const int off = (int)lroundf((1.0f - quad_out(a)) * 388.0f);
  const int y0 = 92 + off;
  if (y0 <= 479 && y0 + 43 >= hb.y) {
    ui2_gradient_v(0, y0, 359, y0 + 43, 0x4A4D52u, 0x26282Bu);
    ui2_fill_alpha(0, y0, 359, y0, 0xFFFFFF, 77);
    ui2_text_style(UI2_TS_BUTTON, "Play On", 180, y0 + 28, 1, 320);
  }
  OutOption opts[5];
  output_options(app, opts);
  if (st.out_selected < 0 || st.out_selected > 4) st.out_selected = 0;
  for (int i = 0; i < 5; i++) {
    const int y = y0 + 44 + 56 * i;
    if (y > 479 || y + 55 < hb.y) continue;
    ui2_tile_pic("sheet_row", 0, y, 360, 56);
    const bool sel = i == st.out_selected;
    Ui2TextStyle ts = !opts[i].available ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_BLUE : UI2_TS_ROW);
    ui2_text_style(ts, opts[i].label, 20, y + 35, 0, 270);
    if (sel && !st.out_waiting) {
      ui2_pic_draw_name("check_blue", 322, y + 16);
    } else if (st.out_waiting && i == st.out_row_pending) {
      char bname[24];
      snprintf(bname, sizeof(bname), "busy_%d", iclamp(st.out_spin_idx, 0, 11));
      ui2_pic_draw_name(bname, 322, y + 16);
    }
  }
  const int fy = y0 + 324;
  if (fy <= 479 && fy + 63 >= hb.y) {
    ui2_gradient_v(0, fy, 359, fy + 63, 0x2C2E31u, 0x0E0F10u);
    ui2_button_draw(UI2_BTN_BLACK, 16, fy + 8, 328, "Cancel", st.out_arm == 20, 48);
  }
}

void draw_now_playing(Ui2App &app, Ui2Page &page, NowState &st) {
  (void)page;
  if ((st.output_open || st.output_anim > 0.001f) && !st.lyrics_open) {
    draw_output_sheet(app, st);
    return;
  }
  const bool with_cover = app.has_track && !st.no_cover_forced && g_np_show_cover && g_np_valid;
  draw_np_background(with_cover);
  const bool lyrics_dark = st.lyrics_open;
  draw_cover_frame(lyrics_dark, with_cover);
  draw_np_titles(app);
  if (st.lyrics_open) draw_lyrics_text(app, st);
  if (st.controls_anim > 0.001f && !st.lyrics_open) draw_controls_overlay(app, st);
  draw_transport(app, st);
  draw_volume_row(app, st);
}

// ---------------------------------------------------------------------------
// Now Playing update / input
// ---------------------------------------------------------------------------
bool transport_hit(float x, float y, int *which) {
  if (y < (float)kTransportY0 || y >= (float)kTransportY1) return false;
  int w = x < 120.0f ? 1 : x < 240.0f ? 2 : 3;
  if (which) *which = w;
  return true;
}

void np_scrub_begin(Ui2App &app, NowState &st, const HaloFinger &f) {
  const int64_t dur_ms = app.pb.duration_ms > 0 ? app.pb.duration_ms : (int64_t)app.tr.duration_ms;
  float frac = 0.0f;
  if (dur_ms > 0) frac = fclampf((float)app.pb.position_ms / (float)dur_ms, 0.0f, 1.0f);
  Ui2Slider s = ui2_slider_scrub();
  ui2_slider_drag_begin(&st.scrub_drag, (int)lroundf(f.x0), frac);
  st.scrubbing = true;
  st.scrub_fine = false;
  st.scrub_moved = false;
  st.scrub_ms = frac * (float)dur_ms;
  st.scrub_fine_base = frac;
  st.scrub_fine_x0 = f.x0;
  app.test_scrubbing = 1;
  app.test_scrub_ms = st.scrub_ms;
  app.test_progress_x = (float)ui2_slider_geom(s, frac).center_x;
  st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
  (void)s;
}

void np_scrub_update(Ui2App &app, NowState &st, const HaloFinger &f) {
  if (!st.scrubbing) return;
  const int64_t dur_ms = app.pb.duration_ms > 0 ? app.pb.duration_ms : (int64_t)app.tr.duration_ms;
  const float dur = dur_ms > 0 ? (float)dur_ms : 0.0f;
  const Ui2Slider s = ui2_slider_scrub();
  if (f.down) {
    const float travel = 228.0f;
    const float coarse = ui2_slider_drag_move(&st.scrub_drag, s, (int)lroundf(f.x));
    if (!st.scrub_fine && f.y - f.y0 > 40.0f) {
      st.scrub_fine = true;
      st.scrub_fine_base = coarse;
      st.scrub_fine_x0 = f.x;
    }
    float frac = coarse;
    if (st.scrub_fine) {
      frac = st.scrub_fine_base + ((f.x - st.scrub_fine_x0) / travel) * 0.25f;
    }
    frac = fclampf(frac, 0.0f, 1.0f);
    if (fabsf(f.x - f.x0) > 1.0f || fabsf(f.y - f.y0) > 1.0f) st.scrub_moved = true;
    st.scrub_ms = frac * dur;
    st.scrub_ms = fclampf(st.scrub_ms, 0.0f, dur);
    app.test_scrub_ms = st.scrub_ms;
    app.test_scrubbing = 1;
    app.test_progress_x = (float)ui2_slider_geom(s, frac).center_x;
    st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
  } else {
    if (st.scrub_moved && dur_ms > 0) {
      ui2_do_seek(app, (int64_t)lroundf(st.scrub_ms));
    }
    ui2_slider_drag_end(&st.scrub_drag);
    st.scrubbing = false;
    st.scrub_fine = false;
    st.scrub_moved = false;
    app.test_scrubbing = 0;
    app.test_scrub_ms = 0.0f;
  }
}

void np_volume_begin(Ui2App &app, NowState &st, const HaloFinger &f) {
  const float maxv = ui2_max_volume_frac(app);
  float frac = fclampf(app.pb.volume / 100.0f, 0.0f, maxv <= 0.0f ? 1.0f : maxv);
  Ui2Slider s = ui2_slider_volume();
  ui2_slider_drag_begin(&st.vol_slider_drag, (int)lroundf(f.x0), frac);
  st.vol_drag = true;
  st.vol_frac = frac;
  app.test_volume_dragging = 1;
  app.test_volume_frac = frac;
  app.test_volume_x = (float)ui2_slider_geom(s, frac).center_x;
}

void np_volume_update(Ui2App &app, NowState &st, const HaloFinger &f) {
  if (!st.vol_drag) return;
  const Ui2Slider s = ui2_slider_volume();
  if (f.down) {
    float nv = ui2_slider_drag_move(&st.vol_slider_drag, s, (int)lroundf(f.x));
    const float maxv = ui2_max_volume_frac(app);
    if (nv > maxv) nv = maxv;
    nv = fclampf(nv, 0.0f, 1.0f);
    if (fabsf(nv - st.vol_frac) > 0.0005f) {
      st.vol_frac = nv;
      int pct = (int)lroundf(nv * 100.0f);
      pct = iclamp(pct, 0, 100);
      if (pct != (int)app.pb.volume) ui2_do_set_volume(app, pct, false);
      app.test_volume_frac = nv;
      app.test_volume_x = (float)ui2_slider_geom(s, nv).center_x;
    }
  } else {
    st.vol_drag = false;
    app.test_volume_dragging = 0;
    st.vol_frac = app.pb.volume / 100.0f;
    app.test_volume_frac = st.vol_frac;
    app.test_volume_x = (float)ui2_slider_geom(s, st.vol_frac).center_x;
  }
}

void np_transport_hold_update(Ui2App &app, NowState &st, const HaloFinger &f) {
  if (st.arm_transport != 1 && st.arm_transport != 3) {
    st.transport_holding = false;
    return;
  }
  if (!f.down || f.dragging || f.owner) {
    if (!f.down || f.dragging) {
      st.transport_holding = false;
    }
    return;
  }
  int zone = 0;
  if (!transport_hit(f.x, f.y, &zone) || zone != st.arm_transport) {
    return;
  }
  if ((uint32_t)(halo_ms() - f.t0) < 500u) return;
  if (!st.transport_holding) {
    st.transport_holding = true;
    st.transport_hold_dir = st.arm_transport == 3 ? 1 : -1;
    st.transport_hold_base = (int64_t)app.pb.position_ms;
    st.transport_hold_acc = 0.0f;
    st.transport_last_seek = st.transport_hold_base;
  }
  st.transport_hold_acc += 4.0f * 1000.0f * 0.016f;
  if (st.transport_hold_acc > 100000.0f) st.transport_hold_acc = 100000.0f;
  int64_t target = st.transport_hold_base +
                   (int64_t)lroundf((float)st.transport_hold_dir * st.transport_hold_acc);
  const int64_t dur = app.pb.duration_ms > 0 ? app.pb.duration_ms : (int64_t)app.tr.duration_ms;
  if (target < 0) target = 0;
  if (dur > 0 && target > dur) target = dur;
  const int64_t diff = target > st.transport_last_seek ? target - st.transport_last_seek
                                                       : st.transport_last_seek - target;
  if (diff >= 100) {
    st.transport_last_seek = target;
    ui2_do_seek(app, target);
  }
}

void np_output_touch(Ui2App &app, NowState &st, const HaloFinger &f) {
  HaloFinger &fm = halo_finger;
  if (fm.pressed && !fm.owner) {
    if (halo_finger_claim(&st)) {
      st.out_arm = 0;
      if (fm.y0 >= 416.0f) {
        st.out_arm = 20;
      } else if (fm.y0 >= 136.0f && fm.y0 < 416.0f) {
        st.out_arm = 1 + (int)((fm.y0 - 136.0f) / 56.0f);
      } else {
        st.out_arm = 21;
      }
    }
  }
  if (fm.released && fm.owner == &st) {
    if (fm.tap && st.out_arm != 0) {
      int arm = st.out_arm;
      st.out_arm = 0;
      if (arm == 20 || arm == 21) {
        st.output_open = false;
      } else if (arm >= 1 && arm <= 5 && !st.out_waiting) {
        OutOption opts[5];
        output_options(app, opts);
        int row = arm - 1;
        if (opts[row].available) {
          if (row == st.out_selected) {
            st.output_open = false;
          } else {
            st.out_waiting = true;
            st.out_row_pending = row;
            st.out_wait_until_ms = halo_ms() + 600u;
            st.out_spin_t = 0.0f;
            st.out_spin_idx = 0;
          }
        }
      }
    }
  }
  (void)f;
}

void np_touch_update(Ui2App &app, Ui2Page &page, NowState &st, float dt) {
  (void)page;
  (void)dt;
  HaloFinger &f = halo_finger;
  const bool output_blocking = st.output_open || st.output_anim > 0.05f;
  if (output_blocking) {
    np_output_touch(app, st, f);
    // Keep transport/volume from acting while the sheet is up.
    if (!f.down) st.arm_transport = 0;
    return;
  }
  if (f.pressed && !f.owner) {
    st.arm_transport = 0;
    st.arm_speaker = 0;
    st.arm_cover = 0;
    st.controls_arm = 0;
    st.lyrics_tap_armed = false;
    // The right speaker sign sits inside the volume line: a tap opens the
    // output sheet, a drag still turns the volume (never jumps).
    const bool speaker_hit = f.x0 >= 312.0f && f.x0 < 360.0f && f.y0 >= 438.0f &&
                             f.y0 < 478.0f;
    if (f.y0 >= (float)kVolY && f.y0 < 480.0f) {
      if (speaker_hit) st.arm_speaker = 2;
      if (!app.pb.volume_fixed) {
        if (halo_finger_claim(&st)) np_volume_begin(app, st, f);
      } else if (speaker_hit) {
        halo_finger_claim(&st);
      }
    } else if (transport_hit(f.x0, f.y0, &st.arm_transport)) {
      st.transport_holding = false;
    } else if (st.lyrics_open) {
      if (f.y0 >= 76.0f && f.y0 < 388.0f) st.lyrics_tap_armed = true;
    } else if (st.controls_open || st.controls_anim > 0.5f) {
      if (f.y0 >= 102.0f && f.y0 < 148.0f) {
        if (halo_finger_claim(&st)) np_scrub_begin(app, st, f);
      } else if (f.y0 >= 148.0f && f.y0 < 200.0f) {
        int idx = (int)(f.x0 / 72.0f);
        if (idx >= 0 && idx < 5) st.controls_arm = idx + 1;
        st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
      } else if (f.y0 >= 76.0f && f.y0 < 388.0f) {
        st.arm_cover = 2;  // tap cover hides controls
      }
    } else {
      if (f.y0 >= 76.0f && f.y0 < 388.0f) st.arm_cover = 1;
    }
  }

  if (st.scrubbing) np_scrub_update(app, st, f);
  if (st.vol_drag) np_volume_update(app, st, f);
  np_transport_hold_update(app, st, f);

  // Lyrics vertical scroll drag (tap returns controls).
  if (st.lyrics_open) {
    if (f.drag_start && !f.horiz && !f.owner && f.y0 >= 76.0f && f.y0 < 374.0f) {
      if (halo_finger_claim(&st)) {
        st.lyrics_drag = true;
        st.lyrics_scroll_base = st.lyrics_scroll;
        st.lyrics_tap_armed = false;
      }
    }
    if (st.lyrics_drag && f.owner == &st) {
      if (f.down) {
        float ns = st.lyrics_scroll_base + (f.y - f.y0);
        ns = fclampf(ns, -260.0f, 260.0f);
        if (fabsf(ns - st.lyrics_scroll) > 0.01f) {
          st.lyrics_scroll = ns;
          app.dirty = true;
        }
      } else {
        st.lyrics_drag = false;
      }
    }
  }

  if (f.released) {
    if (st.arm_speaker == 2 && f.tap && (!f.owner || f.owner == &st)) {
      st.output_open = true;
      st.output_anim = 0.0f;
      st.out_selected = port_to_option(app.pb.port);
      st.out_arm = 0;
      st.out_waiting = false;
      st.controls_open = false;
      st.controls_arm = 0;
      app.test_sheet_amount = 0.0f;
      app.dirty = true;
    } else if (st.arm_cover && f.tap && !f.owner) {
      if (st.lyrics_open) {
        st.lyrics_open = false;
        st.lyrics_drag = false;
        st.lyrics_scroll = 0.0f;
        st.lyrics_anim_px = 0.0f;
        st.lyrics_force_loading = false;
        st.lyrics_force_unavailable = false;
        st.controls_open = true;
        st.controls_anim = 1.0f;
        st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
        app.test_sheet_amount = 1.0f;
        app.dirty = true;
      } else if (st.arm_cover == 2) {
        if (st.controls_open) {
          st.controls_open = false;
          app.dirty = true;
        }
      } else if (st.arm_cover == 1) {
        if (!st.lyrics_open) {
          st.controls_open = true;
          st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
          app.dirty = true;
        }
      }
    } else if (st.controls_arm && f.tap && !f.owner && st.controls_open) {
      const int act = st.controls_arm;
      st.controls_arm = 0;
      if (act == 1) {
        ui2_do_cycle_repeat(app);
      } else if (act == 2) {
        ui2_do_toggle_shuffle(app);
      } else if (act == 3) {
        ui2_do_toggle_favorite(app, app.track_id);
      } else if (act == 4) {
        st.controls_open = false;
        st.controls_anim = 0.0f;
        st.lyrics_open = true;
        st.lyrics_scroll = 0.0f;
        st.lyrics_anim_px = 0.0f;
        st.lyrics_force_loading = false;
        st.lyrics_force_unavailable = false;
        ui2_lyrics_start(app);
        app.test_sheet_amount = 0.0f;
      } else if (act == 5) {
        st.controls_open = false;
        st.controls_anim = 0.0f;
        Ui2Launch l;
        l.title[0] = 0;
        ui2_nav_push(UI2_SCR_QUEUE, &l, true);
      }
      st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
      app.dirty = true;
    } else if (st.arm_transport && f.tap && !f.owner && !st.transport_holding) {
      const int act = st.arm_transport;
      st.arm_transport = 0;
      if (act == 1) {
        ui2_do_prev(app);
      } else if (act == 2) {
        if (app.has_track)
          ui2_do_toggle_play(app);
        else {
          hui_play();
          ui2_refresh_playback(app);
        }
      } else if (act == 3) {
        ui2_do_next(app);
      }
      app.dirty = true;
    } else if (st.lyrics_tap_armed && f.tap && !f.owner) {
      st.lyrics_tap_armed = false;
      st.lyrics_open = false;
      st.lyrics_drag = false;
      st.lyrics_scroll = 0.0f;
      st.lyrics_anim_px = 0.0f;
      st.lyrics_force_loading = false;
      st.lyrics_force_unavailable = false;
      st.controls_open = true;
      st.controls_anim = 1.0f;
      st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
      app.test_sheet_amount = 1.0f;
      app.dirty = true;
    }
  }
  if (!f.down) {
    st.arm_speaker = 0;
    st.arm_cover = 0;
    if (f.released || !f.down) st.arm_transport = 0;
  }
}

void np_update(Ui2App &app, Ui2Page &page, NowState &st, float dt) {
  bool dirty = false;
  if (ensure_np_cover(app, st.no_cover_forced)) dirty = true;
  if (st.lyrics_open && g_np_valid && !g_np_dark_valid) {
    build_np_dark();
    dirty = true;
  }

  // Lyrics lifecycle on track change / late track info / late load.
  if (st.lyrics_open && !st.lyrics_force_loading) {
    const bool track_changed = app.track_id != app.lyrics_track && app.track_id != 0;
    const bool wait_track_ready = app.lyrics_state == 5 && app.has_track && app.track_id != 0 &&
                                  app.lyrics_track == app.track_id;
    if (track_changed || wait_track_ready) {
      ui2_lyrics_start(app);
      st.lyrics_scroll = 0.0f;
      st.lyrics_anim_px = 0.0f;
      dirty = true;
    }
  }
  if (st.lyrics_open) {
    const int64_t pos = (int64_t)app.pb.position_ms;
    const int cur = ui2_lyrics_current_line(app, pos);
    const int stt = app.lyrics_state;
    const int cnt = app.lyrics_count;
    if (cur != st.last_lyrics_cur || stt != st.last_lyrics_state || cnt != st.last_lyrics_count ||
        app.lyrics_track != st.last_lyrics_track) {
      if (cur >= 0 && st.last_lyrics_cur >= 0 && cur == st.last_lyrics_cur + 1)
        st.lyrics_anim_px = 42.0f;
      else if (cur >= 0 && st.last_lyrics_cur >= 0 && cur == st.last_lyrics_cur - 1)
        st.lyrics_anim_px = -42.0f;
      st.last_lyrics_cur = cur;
      st.last_lyrics_state = stt;
      st.last_lyrics_count = cnt;
      st.last_lyrics_track = app.lyrics_track;
      dirty = true;
    }
    if (st.lyrics_anim_px != 0.0f) {
      const float step = dt > 0.0f ? dt * 252.0f : 42.0f;  // 42 px in 10 frames
      if (st.lyrics_anim_px > 0.0f) {
        st.lyrics_anim_px -= step;
        if (st.lyrics_anim_px < 0.0f) st.lyrics_anim_px = 0.0f;
      } else {
        st.lyrics_anim_px += step;
        if (st.lyrics_anim_px > 0.0f) st.lyrics_anim_px = 0.0f;
      }
      dirty = true;
    }
  }

  // Controls overlay fade and 5 s auto-hide.
  const float old_ca = st.controls_anim;
  const float ca_target = st.controls_open ? 1.0f : 0.0f;
  if (st.controls_anim != ca_target) {
    const float step = dt > 0.0f ? dt / ((float)kControlsFadeMs / 1000.0f) : 1.0f;
    if (st.controls_anim < ca_target) {
      st.controls_anim += step;
      if (st.controls_anim > ca_target) st.controls_anim = ca_target;
    } else {
      st.controls_anim -= step;
      if (st.controls_anim < ca_target) st.controls_anim = ca_target;
    }
  }
  if (st.controls_anim != old_ca) dirty = true;
  if (st.controls_open && !st.lyrics_open && !st.output_open && !halo_finger.down &&
      (int32_t)(halo_ms() - st.controls_until_ms) >= 0) {
    st.controls_open = false;
    st.controls_arm = 0;
    dirty = true;
  }

  // Output sheet slide + waiting spinner.
  const float old_oa = st.output_anim;
  const float oa_target = st.output_open ? 1.0f : 0.0f;
  if (st.output_anim != oa_target) {
    const float osec = oa_target > st.output_anim ? ((float)kOutputSlideMs / 1000.0f) : 0.20f;
    const float step = dt > 0.0f ? dt / osec : 1.0f;
    if (st.output_anim < oa_target) {
      st.output_anim += step;
      if (st.output_anim > oa_target) st.output_anim = oa_target;
    } else {
      st.output_anim -= step;
      if (st.output_anim < oa_target) st.output_anim = oa_target;
    }
  }
  if (st.output_anim != old_oa) dirty = true;
  if (st.out_waiting) {
    st.out_spin_t += dt;
    int idx = (int)(st.out_spin_t / 0.083f) % 12;
    if (idx != st.out_spin_idx) {
      st.out_spin_idx = idx;
      dirty = true;
    }
    if ((int32_t)(halo_ms() - st.out_wait_until_ms) >= 0) {
      st.out_waiting = false;
      if (st.out_row_pending >= 0) st.out_selected = st.out_row_pending;
      st.out_row_pending = -1;
      st.output_open = false;
      OutOption opts[5];
      output_options(app, opts);
      char msg[64];
      snprintf(msg, sizeof(msg), "Output: %s", opts[st.out_selected].label);
      ui2_toast_push(app, msg);
      dirty = true;
    }
  }

  np_touch_update(app, page, st, dt);

  // Motion / geometry hooks for host tests.
  app.test_sheet_amount = (st.output_open || st.output_anim > 0.001f) ? st.output_anim : st.controls_anim;
  app.test_scrubbing = st.scrubbing ? 1 : 0;
  if (st.scrubbing) {
    app.test_scrub_ms = st.scrub_ms;
  }
  float frac = 0.0f;
  const int64_t dur = app.pb.duration_ms > 0 ? app.pb.duration_ms : (int64_t)app.tr.duration_ms;
  int64_t pos = st.scrubbing ? (int64_t)lroundf(st.scrub_ms) : (int64_t)app.pb.position_ms;
  if (dur > 0) frac = fclampf((float)pos / (float)dur, 0.0f, 1.0f);
  app.test_progress_x = (float)ui2_slider_geom(ui2_slider_scrub(), frac).center_x;
  if (!st.vol_drag) {
    st.vol_frac = app.pb.volume / 100.0f;
    app.test_volume_dragging = 0;
    app.test_volume_frac = st.vol_frac;
    app.test_volume_x = (float)ui2_slider_geom(ui2_slider_volume(), st.vol_frac).center_x;
  }
  if (dirty) app.dirty = true;
}

// ---------------------------------------------------------------------------
// Queue update / input
// ---------------------------------------------------------------------------
void queue_activate_row(Ui2App &app, Ui2Page &page, NowState &st, int row, bool from_np_mode) {
  if (row < 0 || row >= app.pb.count) return;
  ui2_do_queue_jump(app, row);
  if (from_np_mode) {
    // Old in-page queue panel closed back to the cover after a jump.
    st.menu_row = -1;
    st.pressed_row = -1;
    st.delete_arm_row = -1;
    st.edit_mode = false;
    st.toolbar_open = false;
    if (page.screen == UI2_SCR_NOW_PLAYING) page.launch.mode = UI2_NP_MODE_NORMAL;
  }
  app.dirty = true;
}

void queue_menu_action(Ui2App &app, Ui2Page &page, NowState &st, int opt) {
  (void)page;
  const int row_idx = st.menu_row;
  st.menu_row = -1;
  st.menu_arm = 0;
  if (row_idx < 0) return;
  hui_row row;
  memset(&row, 0, sizeof(row));
  if (hui_queue_rows(row_idx, 1, &row) != 1) return;
  switch (opt) {
    case 0:  // Play Next
      if (hui_enqueue(HUI_LIB_SONGS, row.id, HUI_QUEUE_NEXT) == HUI_OK)
        ui2_toast_push(app, "Playing next");
      ui2_refresh_playback(app);
      break;
    case 1:  // Add to Queue
      if (hui_enqueue(HUI_LIB_SONGS, row.id, HUI_QUEUE_LAST) == HUI_OK)
        ui2_toast_push(app, "Added to queue");
      ui2_refresh_playback(app);
      break;
    case 2:  // Add to Playlist
      ui2_toast_push(app, "Choose a playlist");
      break;
    case 3:  // Favourite
      ui2_do_toggle_favorite(app, row.id);
      break;
    case 4: {  // Go to Album
      hui_track t;
      if (hui_get_track(row.id, &t) == HUI_OK && t.album_id != 0) {
        Ui2Launch l;
        l.id = t.album_id;
        l.art = t.art;
        l.kind = HUI_LIB_SONGS;
        l.parent_kind = HUI_LIB_ALBUMS;
        l.parent = t.album_id;
        l.query.kind = HUI_LIB_SONGS;
        l.query.parent_kind = HUI_LIB_ALBUMS;
        l.query.parent = t.album_id;
        l.query.sort = HUI_SORT_NAME;
        l.has_query = true;
        if (t.album[0]) copy_str_local(l.title, sizeof(l.title), t.album);
        ui2_nav_push(UI2_SCR_ALBUM_PAGE, &l, true);
      }
      break;
    }
    case 5:  // Song Info (facts page lives in another module); keep the sheet closed.
    default:
      break;
  }
  app.dirty = true;
}

void queue_menu_touch(Ui2App &app, Ui2Page &page, NowState &st, const HaloFinger &f) {
  HaloFinger &fm = halo_finger;
  if (fm.pressed && !fm.owner) {
    if (halo_finger_claim(&st)) {
      st.menu_arm = 0;
      if (fm.y0 >= 416.0f) {
        st.menu_arm = 20;
      } else if (fm.y0 >= 80.0f && fm.y0 < 416.0f) {
        int idx = (int)((fm.y0 - 80.0f) / 56.0f);
        st.menu_arm = (idx >= 0 && idx < 6) ? idx + 1 : 21;
      } else {
        st.menu_arm = 21;
      }
    }
  }
  if (fm.released && fm.owner == &st) {
    if (fm.tap && st.menu_arm != 0) {
      int arm = st.menu_arm;
      if (arm == 20 || arm == 21) {
        st.menu_row = -1;
        st.menu_arm = 0;
        app.dirty = true;
      } else if (arm >= 1 && arm <= 6) {
        queue_menu_action(app, page, st, arm - 1);
      } else {
        st.menu_arm = 0;
      }
    }
  }
  (void)f;
}

void queue_update(Ui2App &app, Ui2Page &page, NowState &st, bool from_np_mode, float dt) {
  HaloFinger &f = halo_finger;
  bool dirty = false;
  const int count = app.pb.count > 0 ? app.pb.count : 0;
  queue_sync_list(app, page, st, false);

  if (st.menu_row >= 0) {
    // Row menu is modal inside the queue page.
    queue_menu_touch(app, page, st, f);
    return;
  }

  const int rows_top = st.toolbar_open ? kQueueToolbarRowsY : kQueueRowsY;
  if (f.pressed && !f.owner) {
    st.pressed_row = -1;
    st.q_arm_tool = 0;
    st.pull_ready = false;
    if (st.toolbar_open && f.y0 >= 32.0f && f.y0 < 84.0f) {
      if (f.x0 < 120.0f) {
        st.q_arm_tool = 1;
        halo_finger_claim(&st);
      } else if (f.x0 >= 240.0f) {
        st.q_arm_tool = 2;
        halo_finger_claim(&st);
      } else {
        halo_finger_claim(&st);
        st.q_arm_tool = 0;
      }
    } else if (f.y0 >= (float)rows_top && f.y0 < 480.0f) {
      st.delete_pressed = false;
      bool handled_delete = false;
      if (st.edit_mode && st.delete_arm_row >= 0) {
        const int top = (int)lroundf(page.list.list.scroll);
        const int ry = top + st.delete_arm_row * kQueueRowH;
        if (f.x0 >= 256.0f && f.x0 < 360.0f && f.y0 >= (float)(ry + 64) &&
            f.y0 < (float)(ry + 128)) {
          if (halo_finger_claim(&st)) {
            st.pressed_row = st.delete_arm_row;
            st.delete_pressed = true;
            handled_delete = true;
          }
        }
      }
      const int row = queue_row_at(page, st, count, f.x0, f.y0);
      if (!handled_delete && row >= 0) {
        if (st.edit_mode) {
          if (f.x0 >= 0.0f && f.x0 < 52.0f) {
            if (halo_finger_claim(&st)) st.pressed_row = row;
          } else if (f.x0 >= 308.0f && f.x0 < 360.0f) {
            if (halo_finger_claim(&st)) {
              st.pressed_row = row;
              st.grip_row = row;
              st.grip_to = row;
              st.grip_y0 = f.y0;
            }
          }
        } else {
          st.pressed_row = row;
        }
      }
    }
  }

  // Toolbar button press visual.
  if (st.q_arm_tool && !f.down) {
    // handled on release below
  }

  // Edit mode row actions: minus / delete / grip.
  if (st.edit_mode && st.pressed_row >= 0) {
    const int row = st.pressed_row;
    if (f.released && f.tap && f.owner == &st) {
      if (st.delete_pressed) {
        st.delete_pressed = false;
        if (st.delete_arm_row >= 0) {
          if (hui_queue_remove(st.delete_arm_row) == HUI_OK) {
            ui2_refresh_playback(app);
            st.q_summary_valid = false;
            st.delete_arm_row = -1;
            st.last_list_count = -1;
            dirty = true;
          }
        }
        st.pressed_row = -1;
        if (dirty) app.dirty = true;
        return;
      } else if (st.grip_row >= 0) {
        if (st.grip_to != st.grip_row) {
          if (hui_queue_move(st.grip_row, st.grip_to) == HUI_OK) {
            ui2_refresh_playback(app);
            st.q_summary_valid = false;
            dirty = true;
          }
        }
        st.grip_row = -1;
        st.grip_to = -1;
      } else if (st.delete_arm_row == row && f.x0 >= 256.0f && f.x0 < 360.0f) {
        // Fallback when the button hit was mapped through the row grid.
        // Delete button touch region for this row: x 256..360, y + 64..+ 128.
        const int top = (int)lroundf(page.list.list.scroll);
        const int ry = top + row * kQueueRowH;
        if (f.x0 >= 256.0f && f.x0 < 360.0f && f.y0 >= (float)(ry + 64) &&
            f.y0 < (float)(ry + 128)) {
          if (hui_queue_remove(row) == HUI_OK) {
            ui2_refresh_playback(app);
            st.q_summary_valid = false;
            st.delete_arm_row = -1;
            st.last_list_count = -1;
            dirty = true;
          }
        } else {
          st.delete_arm_row = -1;
          dirty = true;
        }
      } else if (f.x0 >= 0.0f && f.x0 < 52.0f) {
        st.delete_arm_row = row;
        dirty = true;
      }
      st.pressed_row = -1;
    } else if (f.released && f.owner == &st) {
      if (st.grip_row >= 0) {
        if (st.grip_to != st.grip_row) {
          if (hui_queue_move(st.grip_row, st.grip_to) == HUI_OK) {
            ui2_refresh_playback(app);
            st.q_summary_valid = false;
            dirty = true;
          }
        }
        st.grip_row = -1;
        st.grip_to = -1;
      }
      st.pressed_row = -1;
    } else if (!f.down) {
      st.pressed_row = -1;
    }
    if (st.grip_row >= 0 && f.down && f.owner == &st) {
      int to = st.grip_row + (int)lroundf((f.y - st.grip_y0) / (float)kQueueRowH);
      to = iclamp(to, 0, count > 0 ? count - 1 : 0);
      if (to != st.grip_to) {
        st.grip_to = to;
        dirty = true;
      }
    }
  }

  // List scroll / fling.
  const bool take_touch = !st.q_arm_tool && st.grip_row < 0;
  const float prev_scroll = page.list.list.scroll;
  if (take_touch) halo_list_update(page.list.list, dt, true, false);
  if (page.list.list.scroll != prev_scroll) dirty = true;
  if (page.list.list.moving) dirty = true;

  // Pull down for the Edit/Clear toolbar.
  if (f.down && f.owner == &page.list.list &&
      page.list.list.scroll > page.list.list.top + 20.0f) {
    st.pull_ready = true;
  }
  if (st.pull_ready && f.released) {
    st.pull_ready = false;
    if (!st.toolbar_open) {
      st.toolbar_open = true;
      st.edit_mode = false;
      st.last_top_y = -1;
      st.last_list_count = -1;
      dirty = true;
    }
  }

  // Long press on a row opens the row menu.
  if (!st.edit_mode && !st.toolbar_open && st.pressed_row >= 0 && f.down && !f.dragging &&
      !f.owner && (uint32_t)(halo_ms() - f.t0) >= 500u) {
    if (halo_finger_claim(&st)) {
      const int row = st.pressed_row;
      hui_row qr;
      memset(&qr, 0, sizeof(qr));
      if (hui_queue_rows(row, 1, &qr) == 1) {
        copy_str_local(st.menu_title, sizeof(st.menu_title), qr.title);
        st.menu_row = row;
        st.menu_arm = 0;
        st.pressed_row = -1;
        dirty = true;
      }
    }
  }

  // Toolbar tap actions.
  if (st.q_arm_tool && f.released) {
    const int arm = st.q_arm_tool;
    st.q_arm_tool = 0;
    if (f.tap && f.owner == &st) {
      if (arm == 1) {
        if (hui_queue_clear() == HUI_OK) {
          ui2_refresh_playback(app);
          st.q_summary_valid = false;
          st.last_list_count = -1;
          st.delete_arm_row = -1;
          dirty = true;
        }
      } else if (arm == 2) {
        if (!st.edit_mode) {
          st.edit_mode = true;
          st.delete_arm_row = -1;
        } else {
          st.edit_mode = false;
          st.toolbar_open = false;
          st.delete_arm_row = -1;
          st.last_top_y = -1;
          st.last_list_count = -1;
        }
        dirty = true;
      }
    }
    st.pressed_row = -1;
  }

  // Row tap jump (outside edit mode / toolbar).
  if (!st.edit_mode && !st.toolbar_open && !st.q_arm_tool && f.released && f.tap && !f.owner &&
      st.pressed_row >= 0) {
    const int row = st.pressed_row;
    st.pressed_row = -1;
    queue_activate_row(app, page, st, row, from_np_mode);
  }
  if (!f.down) {
    if (!st.q_arm_tool) st.pressed_row = -1;
    if (!f.released) st.q_arm_tool = 0;
    if (!f.released) st.delete_pressed = false;
  }
  if (dirty) app.dirty = true;
}

// ---------------------------------------------------------------------------
// Ops entry points
// ---------------------------------------------------------------------------
void now_enter(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  st = NowState{};
  ui2_refresh_playback(app);
  app.test_scrubbing = 0;
  app.test_scrub_ms = 0.0f;
  app.test_volume_dragging = 0;
  if (page.screen == UI2_SCR_QUEUE) {
    st.force_loading = (page.launch.arg & 1) != 0;
    st.toolbar_open = (page.launch.mode == 1) || ((page.launch.arg & 2) != 0);
    st.edit_mode = (page.launch.mode == 1);
    queue_sync_list(app, page, st, true);
  } else {
    const int mode = page.launch.mode;
    const int arg = page.launch.arg;
    if (arg & 1) st.no_cover_forced = true;
    if (mode != UI2_NP_MODE_QUEUE && (arg & 2)) {
      st.output_open = true;
      st.output_anim = 1.0f;
      st.out_selected = port_to_option(app.pb.port);
    }
    if (mode == UI2_NP_MODE_CONTROLS) {
      st.controls_open = true;
      st.controls_anim = 1.0f;
      st.controls_until_ms = halo_ms() + 400000u;
    } else if (mode == UI2_NP_MODE_LYRICS || mode == UI2_NP_MODE_LYRICS_UNAVAILABLE) {
      st.lyrics_open = true;
      st.lyrics_force_loading = (arg & 4) != 0;
      st.lyrics_force_unavailable = mode == UI2_NP_MODE_LYRICS_UNAVAILABLE;
      if (!st.lyrics_force_loading && !st.lyrics_force_unavailable) ui2_lyrics_start(app);
    } else if (mode == UI2_NP_MODE_QUEUE) {
      // In-page queue: arg bit 2 opens the Edit/Clear toolbar (pull-down state).
      st.toolbar_open = (arg & 2) != 0;
      st.edit_mode = false;
      queue_sync_list(app, page, st, true);
    }
    st.out_selected = port_to_option(app.pb.port);
    st.vol_frac = app.pb.volume / 100.0f;
    if (ensure_np_cover(app, st.no_cover_forced)) app.dirty = true;
    if (st.lyrics_open && g_np_valid && !g_np_dark_valid) build_np_dark();
    const int64_t dur = app.pb.duration_ms > 0 ? app.pb.duration_ms : (int64_t)app.tr.duration_ms;
    const int64_t pos = app.pb.position_ms;
    const float frac = dur > 0 ? fclampf((float)pos / (float)dur, 0.0f, 1.0f) : 0.0f;
    app.test_progress_x = (float)ui2_slider_geom(ui2_slider_scrub(), frac).center_x;
    app.test_volume_frac = st.vol_frac;
    app.test_volume_x = (float)ui2_slider_geom(ui2_slider_volume(), st.vol_frac).center_x;
    app.test_sheet_amount = (st.output_open || st.output_anim > 0.001f)
                                ? st.output_anim
                                : st.controls_anim;
  }
  app.dirty = true;
}

void now_update_np(Ui2App &app, Ui2Page &page, float dt) {
  NowState &st = now_state(page);
  if (page.launch.mode == UI2_NP_MODE_QUEUE) {
    queue_update(app, page, st, true, dt);
    return;
  }
  np_update(app, page, st, dt);
}

void now_update_queue(Ui2App &app, Ui2Page &page, float dt) {
  NowState &st = now_state(page);
  queue_update(app, page, st, false, dt);
}

void now_draw_np(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  if (page.launch.mode == UI2_NP_MODE_QUEUE) {
    // In-page queue (legacy queue_panel / now_playing_queue state).
    if (st.last_list_count < 0) queue_sync_list(app, page, st, true);
    draw_queue_content(app, page, st);
    return;
  }
  draw_now_playing(app, page, st);
}

void now_draw_queue(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  if (st.last_list_count < 0) queue_sync_list(app, page, st, true);
  draw_queue_content(app, page, st);
}

void now_leave(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  if (page.screen == UI2_SCR_NOW_PLAYING || page.screen == UI2_SCR_QUEUE) {
    app.test_scrubbing = 0;
    app.test_scrub_ms = 0.0f;
    app.test_volume_dragging = 0;
    if (st.scrub_drag.active) ui2_slider_drag_end(&st.scrub_drag);
    if (st.vol_slider_drag.active) ui2_slider_drag_end(&st.vol_slider_drag);
    app.test_sheet_amount = 0.0f;
  }
}

void now_event(Ui2App &app, Ui2Page &page, const hui_event &ev) {
  NowState &st = now_state(page);
  if (ev.type == HUI_EV_ART) {
    // Re-evaluate the cover on the next update; force a dirty frame.
    if (ev.value > 0) app.dirty = true;
  } else if (ev.type == HUI_EV_QUEUE) {
    st.q_summary_valid = false;
    st.last_list_count = -1;
    app.dirty = true;
  } else if (ev.type == HUI_EV_TRACK) {
    if (st.lyrics_open && !st.lyrics_force_loading && !st.lyrics_force_unavailable) {
      if (app.track_id != app.lyrics_track) ui2_lyrics_start(app);
    }
    app.dirty = true;
  } else if (ev.type == HUI_EV_LYRICS) {
    app.dirty = true;
  } else if (ev.type == HUI_EV_SETTING || ev.type == HUI_EV_SERVICES) {
    app.dirty = true;
  }
}

bool now_back_blocked(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  if (page.screen == UI2_SCR_NOW_PLAYING) {
    return st.output_open || st.output_anim > 0.05f;
  }
  if (page.screen == UI2_SCR_QUEUE || page.launch.mode == UI2_NP_MODE_QUEUE) {
    return st.menu_row >= 0 || st.grip_row >= 0;
  }
  (void)app;
  return false;
}

void now_tick(Ui2App &app, float dt) {
  (void)app;
  (void)dt;
}

// ---------------------------------------------------------------------------
// Test states
// ---------------------------------------------------------------------------
void test_prepare_play(Ui2App &app, bool ensure_playing) {
  ui2_refresh_playback(app);
  if (app.pb.count <= 0) {
    hui_play();
    ui2_refresh_playback(app);
  }
  if (ensure_playing && app.pb.state != HUI_ENG_PLAYING) {
    hui_play();
    ui2_refresh_playback(app);
  }
}

bool test_ensure_track_with_lyrics(Ui2App &app, bool want_lyrics) {
  ui2_refresh_playback(app);
  if (app.has_track && (app.tr.has_lyrics != 0) == want_lyrics) return true;
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  uint32_t h = hui_list_open(&q);
  if (!h) return false;
  for (int i = 0; i < 25; i++) {
    if (hui_list_ready(h)) break;
    hui_row rr;
    if (hui_list_rows(h, 0, 1, &rr) == 1) break;
    hui_tick(16);
  }
  bool found = false;
  int n = hui_list_count(h);
  if (n > 128) n = 128;
  for (int i = 0; i < n && !found; i++) {
    hui_row rr;
    if (hui_list_rows(h, i, 1, &rr) != 1 || rr.missing) continue;
    hui_track tr;
    if (hui_get_track(rr.id, &tr) != HUI_OK) continue;
    if ((tr.has_lyrics != 0) != want_lyrics) continue;
    hui_play_list(h, i, 0);
    ui2_refresh_playback(app);
    found = app.has_track || app.track_id != 0;
  }
  hui_list_close(h);
  return found;
}

int test_open_np(Ui2App &app, int mode, int arg) {
  test_prepare_play(app, true);
  Ui2Launch l;
  l.mode = mode;
  l.arg = arg;
  l.title[0] = 0;
  return ui2_nav_push(UI2_SCR_NOW_PLAYING, &l, false);
}

int test_open_queue(Ui2App &app, int mode, int arg) {
  if (!(arg & 8)) test_prepare_play(app, false);
  Ui2Launch l;
  l.mode = mode;
  l.arg = arg;
  copy_str_local(l.title, sizeof(l.title), "Queue");
  return ui2_nav_push(UI2_SCR_QUEUE, &l, false);
}

bool str_has(const char *name, const char *sub) { return strstr(name, sub) != nullptr; }

int now_test_state(Ui2App &app, const char *name) {
  if (!name) return -1;
  if (strcmp(name, "now_playing") == 0 || strcmp(name, "now_playing_playing") == 0 ||
      strcmp(name, "now_playing_night") == 0 || strcmp(name, "now_playing_bright") == 0 ||
      strcmp(name, "now_playing_loading") == 0 || strcmp(name, "np_loading") == 0 ||
      strcmp(name, "now_playing_no_track") == 0) {
    int rc = test_open_np(app, UI2_NP_MODE_NORMAL, 0);
    if (strcmp(name, "now_playing_no_track") == 0) {
      // Leave the normal no-track path reachable by clearing the queue.
      hui_queue_clear();
      ui2_refresh_playback(app);
    }
    return rc;
  }
  if (strcmp(name, "now_playing_paused") == 0) {
    int rc = test_open_np(app, UI2_NP_MODE_NORMAL, 0);
    if (rc == 0) {
      hui_pause();
      ui2_refresh_playback(app);
      app.dirty = true;
    }
    return rc;
  }
  if (strcmp(name, "now_playing_no_cover") == 0 || strcmp(name, "now_playing_nocover") == 0 ||
      strcmp(name, "np_no_cover") == 0) {
    int rc = test_open_np(app, UI2_NP_MODE_NORMAL, 1);
    if (rc == 0) {
      hui_pause();
      ui2_refresh_playback(app);
      app.dirty = true;
    }
    return rc;
  }
  if (strcmp(name, "now_playing_controls") == 0 || strcmp(name, "now_playing_strip") == 0 ||
      strcmp(name, "now_playing_sheet") == 0 || strcmp(name, "sheet") == 0 ||
      strcmp(name, "now_playing_cover_tap") == 0 || strcmp(name, "cover_tap") == 0 ||
      strcmp(name, "now_playing_overlay") == 0 || strcmp(name, "now_playing_controls_open") == 0) {
    return test_open_np(app, UI2_NP_MODE_CONTROLS, 0);
  }
  if (strcmp(name, "now_playing_lyrics") == 0 || strcmp(name, "lyrics") == 0 ||
      strcmp(name, "lyrics_ready") == 0) {
    test_ensure_track_with_lyrics(app, true);
    return test_open_np(app, UI2_NP_MODE_LYRICS, 0);
  }
  if (strcmp(name, "now_playing_lyrics_unavailable") == 0 ||
      strcmp(name, "lyrics_unavailable") == 0) {
    test_ensure_track_with_lyrics(app, false);
    return test_open_np(app, UI2_NP_MODE_LYRICS_UNAVAILABLE, 0);
  }
  if (strcmp(name, "lyrics_no_lyrics") == 0 || strcmp(name, "no_lyrics") == 0) {
    // Track with no lyrics in the provider: exercises the "No lyrics" branch.
    test_ensure_track_with_lyrics(app, false);
    return test_open_np(app, UI2_NP_MODE_LYRICS, 0);
  }
  if (strcmp(name, "now_playing_lyrics_loading") == 0 || strcmp(name, "lyrics_loading") == 0) {
    test_ensure_track_with_lyrics(app, true);
    return test_open_np(app, UI2_NP_MODE_LYRICS, 4);
  }
  if (strcmp(name, "output_sheet") == 0 || strcmp(name, "now_playing_output_sheet") == 0 ||
      strcmp(name, "np_output_sheet") == 0) {
    return test_open_np(app, UI2_NP_MODE_NORMAL, 2);
  }
  if (strcmp(name, "now_playing_queue") == 0 || strcmp(name, "queue_panel") == 0) {
    return test_open_np(app, UI2_NP_MODE_QUEUE, 0);
  }
  if (strcmp(name, "now_playing_queue_toolbar") == 0) {
    return test_open_np(app, UI2_NP_MODE_QUEUE, 2);
  }
  if (strcmp(name, "queue") == 0 || strcmp(name, "queue_late_cover") == 0 ||
      strcmp(name, "queue_no_cover") == 0) return test_open_queue(app, 0, 0);
  if (strcmp(name, "queue_empty") == 0) {
    hui_queue_clear();
    ui2_refresh_playback(app);
    return test_open_queue(app, 0, 8);
  }
  if (strcmp(name, "queue_loading") == 0 || strcmp(name, "queue_loading_late") == 0) {
    return test_open_queue(app, 0, 1);
  }
  if (strcmp(name, "queue_edit") == 0 || strcmp(name, "queue_toolbar") == 0 ||
      strcmp(name, "queue_pull") == 0) {
    int mode = (strcmp(name, "queue_pull") == 0) ? 0 : 1;
    int arg = (strcmp(name, "queue_pull") == 0) ? 2 : 0;
    return test_open_queue(app, mode, arg);
  }
  if (strcmp(name, "now_playing_volume") == 0) {
    return test_open_np(app, UI2_NP_MODE_NORMAL, 0);
  }
  if (str_has(name, "volume")) {
    // The app shell owns the external volume panel state ("volume").
    return -1;
  }
  return -1;
}

const Ui2ScreenOps kNpOps = {now_enter, now_update_np, now_draw_np, now_leave, nullptr,
                             now_event, nullptr, now_back_blocked};
const Ui2ScreenOps kQueueOps = {now_enter, now_update_queue, now_draw_queue, now_leave, nullptr,
                                now_event, nullptr, now_back_blocked};

}  // namespace

// App bar dim: output sheet darkens the whole Now Playing page including the
// bar; queue row menu darkens the whole queue page including the bar.
extern "C" int ui2_group_nowplaying_bar_dimmed(const Ui2App &app, const Ui2Page &page) {
  (void)app;
  if (page.screen != UI2_SCR_NOW_PLAYING && page.screen != UI2_SCR_QUEUE) return 0;
  const NowState &st = *reinterpret_cast<const NowState *>(page.priv);
  if (page.screen == UI2_SCR_NOW_PLAYING) {
    if (page.launch.mode == UI2_NP_MODE_QUEUE) return st.menu_row >= 0 ? 1 : 0;
    return (st.output_open || st.output_anim > 0.001f) ? 1 : 0;
  }
  return st.menu_row >= 0 ? 1 : 0;
}

const Ui2ScreenOps *ui2_group_nowplaying_ops(int screen) {
  if (screen == UI2_SCR_NOW_PLAYING) return &kNpOps;
  if (screen == UI2_SCR_QUEUE) return &kQueueOps;
  return nullptr;
}

void ui2_group_nowplaying_tick(Ui2App &app, float dt) { now_tick(app, dt); }

int ui2_group_nowplaying_test_state(Ui2App &app, const char *name) {
  return now_test_state(app, name);
}
