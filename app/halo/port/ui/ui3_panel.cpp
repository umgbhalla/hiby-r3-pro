// ui3_panel.cpp — the quick panel. See ui3_panel.h and docs/design/ui3/UI3-SPEC.md section 3.
#include "ui3_panel.h"

#include <Halo.h>
#include "halo_hiby.h"
#include "halo_input.h"
#include "halo_system.h"
#include "ui2_art2.h"
#include "ui2_widgets.h"
#include "ui3_shade.h"
#include "ui3_wallpage.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace {

// ---------------------------------------------------------------------------
// Layout (spec 3.1 and 3.3)
// ---------------------------------------------------------------------------
const int kW = HALO_W, kH = HALO_H;
const int kTop = UI2_BAR_H, kBottom = 392, kShadow = 6;  // the lower edge moves from kTop to kBottom
const int kSliderTop = 231, kSliderH = 38;
const int kKeysY = 282, kIcon = 56, kCoverX = 288, kLockX = 12, kLockY = 278;
const int kLineBase = 358;
const int kCardX = 21, kCardW = 318, kRowH = 52, kCardEnd = 404, kCancelY = 416, kHalfW = 155;
const int kDimLevel = 101;       // of 256: the page below an open panel, and the panel below a sheet

const int kOpenPx = 120;         // pulled this far, or this fast, it goes all the way
const float kOpenSpeed = 300.0f;
const float kSelfS = 0.200f, kKeyOpenS = 0.270f, kShortestS = 0.060f;
const uint32_t kHoldMs = 500, kPlayHoldMs = 600, kPrevHoldMs = 800;
const uint32_t kSayMs = 2000, kRadioMs = 15000, kOutputMs = 5000, kFreshMs = 1000;
const int kSoundPage = 10;       // launch mode SM_SOUND of ui2_screens_settings.cpp

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
inline bool band_hits_y(int y0, int y1) { return !(y1 < hb.y || y0 > hb.y + hb.rows - 1); }

// ---------------------------------------------------------------------------
// What the panel shows. A part is damaged only when its entry here changes.
// ---------------------------------------------------------------------------
enum TileId { TILE_BT = 0, TILE_WIFI, TILE_OUTPUT, TILE_GAIN, TILE_EQ, TILE_SLEEP, TILE_USB, TILE_HOME, TILE_COUNT };

// The parts a finger can take. 0 to 7 are the places of the tiles.
enum Part { PART_NONE = -1, PART_BRIGHT = TILE_COUNT, PART_LOCK, PART_PREV, PART_PLAY, PART_NEXT, PART_COVER, PART_HANDLE, PART_PAGE };

struct Tile {
  uint8_t id;
  bool on, busy;
  char name[64];
};

struct Look {
  Tile tile[TILE_COUNT];
  int tiles;
  int busy;  // which of the 12 busy pictures
  // bar
  char time[16];
  int bucket, sign;  // sign: 0 nothing, 1 plays, 2 paused
  bool bolt, bt, bt_connected;
  // below the tiles
  int brightness;  // percent
  bool usable[3], playing;
  const uint16_t *cover;  // 64 x 64 from the shared cache, nullptr = record
  char line[2 * HUI_TEXT + 8];
  int pressed;  // Part
};

Look g_look;

// The blind
enum Motion { REST = 0, FINGER, OPENING, CLOSING };
int g_motion;
int g_edge = kTop;
int g_from;          // OPENING, CLOSING: where it began, how long ago, how long it takes
float g_t, g_dur;
int g_grab_edge;     // FINGER: the edge when the finger took it, and where the finger was
float g_grab_y;
bool g_up;           // FINGER: it came from the open panel
bool g_pulled;       // the panel comes because of a finger

// The two pictures
bool g_zone;         // the finger came down on the bar, where a pull may begin
int g_ready;         // 1 panel, 2 page
uint32_t g_ready_ms;

int g_hand = PART_NONE;  // what the finger came for
bool g_seeking;
float g_seek_ms;
int64_t g_seek_last;
Ui2SliderDrag g_drag;

// What happens when the panel is closed
struct Want {
  int screen;  // -1 nothing
  int mode;
  const char *title;
} g_want = {-1, 0, nullptr};

// Answer in the name line
char g_say[96];
uint32_t g_say_ms;

// Bluetooth and Wi-Fi on their way
struct Radio {
  bool asked, want, moved;  // moved: an old FAILED is over, a new one counts
  uint32_t ask_ms, start_ms;
} g_radio[2];

int g_port = -1;  // the output that was asked for
uint32_t g_port_ms;

uint32_t g_art;  // cover
int g_asks;

uint8_t g_keys;  // Play and Previous, down and not done yet
bool g_keys_done;
uint32_t g_keys_ms;

// Sheet or question on the panel
enum Child { CHILD_NONE = 0, CHILD_OUTPUT, CHILD_SLEEP, CHILD_USB, CHILD_GAIN, CHILD_LINEOUT, CHILD_BATTERY };
enum { ARM_NONE = -1, ARM_CANCEL = 20, ARM_SET, ARM_OUTSIDE };
struct Row {
  char label[64];
  int value;
  bool page;  // opens the Bluetooth page
};
int g_child;
Row g_rows[6];
int g_row_n, g_tick, g_wait;  // g_wait: the row with the busy sign
int g_arm = ARM_NONE;
bool g_arm_shown;
int g_child_busy;

// ---------------------------------------------------------------------------
// Timing, only when /tmp/panelbench is there: one line for each way, from the first to the last frame of it
// ---------------------------------------------------------------------------
struct Bench {
  bool on;
  const char *what;
  int64_t last, sum, worst;
  int n;
} g_bench;

void bench_begin(const char *what) {
  g_bench = Bench{};
  g_bench.on = access("/tmp/panelbench", F_OK) == 0;
  g_bench.what = what;
  g_bench.last = halo_hiby_wall_us();
}

void bench_frame() {
  if (!g_bench.on) return;
  const int64_t now = halo_hiby_wall_us(), us = now - g_bench.last;
  g_bench.last = now;
  g_bench.sum += us;
  if (us > g_bench.worst) g_bench.worst = us;
  g_bench.n++;
}

void bench_end() {
  if (g_bench.on && g_bench.n)
    fprintf(stderr, "panel %s: %d frames, mean %.1f ms, worst %.1f ms\n", g_bench.what, g_bench.n,
            (double)g_bench.sum / g_bench.n / 1000.0, (double)g_bench.worst / 1000.0);
  g_bench.on = false;
}

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------
bool is_live(const Ui2App &app) { return app.live.kind != HUI_LIVE_NONE || app.pb.live != HUI_LIVE_NONE; }
bool has_music(const Ui2App &app) { return is_live(app) || app.pb.state != HUI_ENG_STOPPED; }

bool usable(const Ui2App &app, int part) {
  if (!is_live(app)) return app.has_track;
  if (app.live.kind == HUI_LIVE_NONE) return false;  // the source has not told yet what it can do
  return (part == PART_PREV ? app.live.can_prev : part == PART_PLAY ? app.live.can_pause : app.live.can_next) != 0;
}

int radio_link(const Ui2App &app, int w) { return w == TILE_BT ? app.services.bt : app.services.wifi; }
bool radio_ready(int link) { return link == HUI_LINK_IDLE || link == HUI_LINK_CONNECTING || link == HUI_LINK_CONNECTED; }
const char *radio_name(int w) { return w == TILE_BT ? "Bluetooth" : "Wi-Fi"; }

bool radio_busy(const Ui2App &app, int w) {
  const Radio &r = g_radio[w];
  return r.asked || (radio_link(app, w) == HUI_LINK_STARTING && halo_ms() - r.start_ms < kRadioMs);
}

const char *port_name(int port) {
  switch (port) {
    case HUI_PORT_BALANCED: return "Balanced";
    case HUI_PORT_LINEOUT: return "Line Out";
    case HUI_PORT_USB_DAC: return "USB DAC";
    case HUI_PORT_SPDIF: return "S/PDIF";
    case HUI_PORT_BLUETOOTH: return "Bluetooth";
    default: return "Headphone";  // "Headphones" is a pixel too wide for the tile
  }
}

const char *usb_name(int mode) { return mode == HUI_USB_DAC ? "USB DAC" : mode == HUI_USB_CHARGE ? "Charge" : "Storage"; }

bool tile_there(const Ui2App &app, int id) {
  static const int kSetting[] = {HUI_SET_BT_ON, HUI_SET_WIFI_ON, -1, HUI_SET_GAIN, HUI_SET_EQ_ON, HUI_SET_SLEEP_TIMER, HUI_SET_USB_MODE, -1};
  return kSetting[id] < 0 || !ui2_setting_force_disabled(app, (uint8_t)kSetting[id]);
}

void tile_look(const Ui2App &app, int id, Tile &t) {
  t.id = (uint8_t)id;
  const char *name = "Home";
  switch (id) {
    case TILE_BT:
    case TILE_WIFI:
      name = radio_name(id);
      if (id == TILE_BT && app.services.bt == HUI_LINK_CONNECTED && app.services.bt_name[0]) name = app.services.bt_name;
      t.busy = radio_busy(app, id);
      t.on = !t.busy && radio_ready(radio_link(app, id));
      break;
    case TILE_OUTPUT:
      name = port_name(app.pb.port);
      t.busy = g_port >= 0;
      break;
    case TILE_GAIN:
      t.on = hui_setting_get(HUI_SET_GAIN) == 1;
      name = t.on ? "High Gain" : "Low Gain";
      break;
    case TILE_EQ: {
      t.on = hui_setting_get(HUI_SET_EQ_ON) == 1;
      const char *preset = t.on ? hui_eq_preset_name((int)hui_setting_get(HUI_SET_EQ_PRESET)) : "Off";
      snprintf(t.name, sizeof t.name, "EQ %s", preset ? preset : "On");
      return;
    }
    case TILE_SLEEP: {
      const int left = app.services.sleep_left_s;
      t.on = left > 0;
      if (!t.on) name = "Sleep Off";
      else {
        snprintf(t.name, sizeof t.name, "%d min", (left + 59) / 60);
        return;
      }
      break;
    }
    case TILE_USB: name = usb_name(app.services.usb_mode); break;
    default: break;
  }
  snprintf(t.name, sizeof t.name, "%s", name);
}

// The small cover. While the next one is on its way the old one stays: no flash of the record.
const uint16_t *cover_now(Ui2App &app) {
  const uint32_t art = !is_live(app) && app.has_track ? app.tr.art : 0;
  if (art != g_art) {
    g_art = art;
    g_asks = 0;
  }
  if (!art || (g_asks >= 3 && !hui_art_pending(art, 64))) return nullptr;
  if (g_asks && hui_art_pending(art, 64)) return g_look.cover;
  const uint16_t *px = ui2_cover_get(app, art, 64);
  g_asks = px ? 1 : g_asks + 1;
  return px ? px : hui_art_pending(art, 64) ? g_look.cover : nullptr;
}

Look look_of(Ui2App &app) {
  Look k;
  memset((void *)&k, 0, sizeof k);
  bool busy = false;
  for (int id = 0; id < TILE_COUNT; id++) {
    if (!tile_there(app, id)) continue;  // the next one moves up
    tile_look(app, id, k.tile[k.tiles]);
    busy |= k.tile[k.tiles++].busy;
  }
  k.busy = busy ? ui2_busy_frame(halo_ms()) : 0;
  snprintf(k.time, sizeof k.time, "%s", app.clock_buf);
  k.bucket = app.battery_bucket;
  k.bolt = (app.diag.battery_charging_ok && app.diag.battery_charging) || app.services.charging != 0;
  k.playing = app.live.kind != HUI_LIVE_NONE ? app.live.playing != 0
                                             : app.pb.state == HUI_ENG_PLAYING || app.pb.state == HUI_ENG_LOADING;
  k.sign = !has_music(app) ? 0 : k.playing ? 1 : 2;
  k.bt = app.bt_setting_on || (app.services.bt != HUI_LINK_OFF && app.services.bt != HUI_LINK_UNAVAILABLE);
  k.bt_connected = app.services.bt == HUI_LINK_CONNECTED;
  k.brightness = app.brightness;
  for (int i = 0; i < 3; i++) k.usable[i] = usable(app, PART_PREV + i);
  k.cover = cover_now(app);
  if (g_say[0]) {
    snprintf(k.line, sizeof k.line, "%s", g_say);
  } else if (is_live(app) || app.has_track) {
    const char *title = is_live(app) ? app.live.title : app.tr.title;
    const char *artist = is_live(app) ? app.live.artist : app.tr.artist;
    snprintf(k.line, sizeof k.line, "%s%s%s", title, title[0] && artist[0] ? " \xE2\x80\x93 " : "", artist);
    if (!k.line[0] && is_live(app))
      snprintf(k.line, sizeof k.line, "%s", app.pb.live == HUI_LIVE_AIRPLAY ? "AirPlay" : app.pb.live == HUI_LIVE_DLNA ? "DLNA" : "USB DAC");
  }
  k.pressed = g_look.pressed;
  return k;
}

// ---------------------------------------------------------------------------
// Parts and their boxes
// ---------------------------------------------------------------------------
Ui2TouchRect part_rect(int part) {
  if (part >= 0 && part < TILE_COUNT) return {90 * (part & 3), 34 + 92 * (part >> 2), 90, 92};
  switch (part) {
    case PART_BRIGHT: return {0, 226, kW, 48};
    case PART_LOCK: return {0, 276, 84, 64};
    case PART_PREV: return {84, 276, 64, 64};
    case PART_PLAY: return {148, 276, 64, 64};
    case PART_NEXT: return {212, 276, 64, 64};
    case PART_COVER: return {276, 276, 84, 64};
    case PART_PAGE: return {0, kBottom, kW, kH - kBottom};
    default: return {0, 340, kW, 52};
  }
}

int part_at(int x, int y) {
  for (int p = 0; p <= PART_PAGE; p++)
    if ((p >= TILE_COUNT || p < g_look.tiles) && ui2_touch_hit(part_rect(p), x, y)) return p;
  return PART_HANDLE;  // the bar and an empty place: only to push the panel up
}

void damage(const Ui2TouchRect &r) { halo_damage(r.x, r.y, r.x + r.w - 1, r.y + r.h - 1); }
void damage_part(int part) {
  if (part != PART_NONE) damage(part_rect(part));
}

Ui2Slider slider() {
  Ui2Slider s;
  s.x = 48;
  s.y = 244;
  s.w = 264;
  s.knob_dy = kSliderTop - s.y;
  s.track = "track_dark";
  s.fill = "track_fill_white";
  return s;
}

// Put a new look on the screen. Only while the panel stands open.
void show(const Look &k) {
  const Look was = g_look;
  g_look = k;
  if (strcmp(was.time, k.time) || was.bucket != k.bucket || was.sign != k.sign || was.bolt != k.bolt || was.bt != k.bt ||
      was.bt_connected != k.bt_connected)
    halo_damage(0, 0, kW - 1, kTop - 1);
  for (int i = 0; i < TILE_COUNT; i++) {
    const Tile &a = was.tile[i], &b = k.tile[i];
    if (a.id != b.id || a.on != b.on || a.busy != b.busy || strcmp(a.name, b.name) || (i < was.tiles) != (i < k.tiles)) damage_part(i);
    else if (b.busy && was.busy != k.busy) damage({part_rect(i).x + 33, part_rect(i).y + 28, 24, 24});
  }
  const int x0 = ui2_slider_geom(slider(), (float)was.brightness / 100.0f).knob_x;
  const int x1 = ui2_slider_geom(slider(), (float)k.brightness / 100.0f).knob_x;
  if (x0 != x1) halo_damage(imin(x0, x1), kSliderTop, imax(x0, x1) + kSliderH - 1, kSliderTop + kSliderH - 1);
  for (int i = 0; i < 3; i++)
    if (was.usable[i] != k.usable[i] || (i == 1 && was.playing != k.playing)) damage_part(PART_PREV + i);
  if (was.cover != k.cover) damage_part(PART_COVER);
  if (strcmp(was.line, k.line)) halo_damage(0, kLineBase - 16, kW - 1, kLineBase + 7);
  if (was.pressed != k.pressed) {
    damage_part(was.pressed);
    damage_part(k.pressed);
  }
}

void press(int part) {
  if (part == g_look.pressed) return;
  Look k = g_look;
  k.pressed = part;
  show(k);
}

void say(const char *fmt, const char *what = "") {
  snprintf(g_say, sizeof g_say, fmt, what);
  g_say_ms = halo_ms();
}

// ---------------------------------------------------------------------------
// Drawing the panel: bar and rows 32 to 391, from g_look alone
// ---------------------------------------------------------------------------
void draw_bar(const Look &k) {
  Ui2BarSpec s;
  s.mode = UI2_BAR_DARK;
  s.time = k.time;
  s.show_play = k.sign == 1;
  s.show_pause = k.sign == 2;
  s.show_bt = k.bt;
  s.bt_connected = k.bt_connected;
  s.show_charge = k.bolt;
  s.battery_pct = k.bucket < 0 ? 0 : k.bucket;
  ui2_bar_draw(s);
}

void draw_tile(const Look &k, int i) {
  static const char *const kSign[] = {"qsign_bluetooth", "qsign_wifi", "qsign_headphones", "qsign_gain",
                                      "qsign_equalizer", "qsign_sleep", "qsign_usb", "qsign_home"};
  const Tile &t = k.tile[i];
  const int cx = 45 + 90 * (i & 3), y = 38 + 92 * (i >> 2);
  const bool down = k.pressed == i;
  if (!band_hits_y(y, y + 91)) return;
  ui2_icon_pressed(t.on ? "tile_on" : "tile_off", cx - 36, y, down);
  if (t.busy) {
    const Ui2Pic *pic = ui2_pic(ui2_busy_picture(k.busy));
    if (pic) ui2_pic_draw_tint(*pic, cx - 12, y + 24, 0xFFFFFF, 256);
  } else {
    ui2_icon_pressed(kSign[t.id], cx - 18, y + 18, down);
  }
  ui2_text_fade(UI2_TS_TILE_NAME, t.name, cx, y + 84, 1, 86);
}

void draw_key(const Look &k, int part, const char *name) {
  const Ui2Pic *pic = ui2_pic(name);
  const int x = 88 + 64 * (part - PART_PREV);
  if (pic) ui2_pic_draw_tint(*pic, x, kKeysY, 0x000000, k.pressed == part ? 110 : 0, k.usable[part - PART_PREV] ? 255 : 72);
}

void draw_cover(const Look &k) {
  if (!band_hits_y(kKeysY, kKeysY + kIcon - 1)) return;
  const int x1 = kCoverX + kIcon - 1, y1 = kKeysY + kIcon - 1;
  if (k.cover) {  // the middle of the 64 px cover
    const int a = imax(kCoverX, hb.x0), b = imin(x1, hb.x1);
    for (int y = imax(kKeysY, hb.y); y <= imin(y1, hb.y + hb.rows - 1) && a <= b; y++)
      ui2_copy_px(halo_row(y) + a, k.cover + (y - kKeysY + 4) * 64 + a - kCoverX + 4, b - a + 1);
  } else {
    ui2_crop_draw("cover_64", 4, 4, kIcon, kIcon, kCoverX, kKeysY);
  }
  ui2_fill_alpha(kCoverX, kKeysY, x1, kKeysY, 0xFFFFFF, 40);
  ui2_fill_alpha(kCoverX, y1, x1, y1, 0x000000, 90);
  if (k.pressed == PART_COVER) ui2_fill_alpha(kCoverX, kKeysY, x1, y1, 0x000000, 90);
}

void draw_panel(const Look &k) {
  if (band_hits_y(0, kTop - 1)) draw_bar(k);
  if (!band_hits_y(kTop, kBottom - 1)) return;
  ui2_gradient_v(0, kTop, kW - 1, kBottom - 1, 0x3C3F45, 0x1B1C1F);
  ui2_fill_alpha(0, kTop, kW - 1, kTop, 0xFFFFFF, 41);
  ui2_fill_alpha(0, kBottom - 1, kW - 1, kBottom - 1, 0x000000, 204);
  for (int i = 0; i < k.tiles; i++) draw_tile(k, i);
  for (const int y : {224, 274}) {
    ui2_fill(0, y, kW - 1, y, 0x0F1012);
    ui2_fill(0, y + 1, kW - 1, y + 1, 0x4A4D53);
  }
  if (band_hits_y(kSliderTop, kSliderTop + kSliderH - 1)) {
    ui2_pic_draw_name("sign_sun_small", 8, 234);
    ui2_pic_draw_name("sign_sun_big", 320, 234);
    ui2_slider_draw(slider(), (float)k.brightness / 100.0f);
  }
  if (band_hits_y(kLockY, kKeysY + kIcon - 1)) {
    ui2_icon_pressed("q_lock_0", kLockX, kLockY, k.pressed == PART_LOCK);
    draw_key(k, PART_PREV, "sym_previous");
    draw_key(k, PART_PLAY, k.playing ? "sym_pause" : "sym_play");
    draw_key(k, PART_NEXT, "sym_next");
    draw_cover(k);
  }
  if (band_hits_y(kLineBase - 16, kLineBase + 7)) ui2_text_fade(UI2_TS_TILE_NAME, k.line, kW / 2, kLineBase, 1, 336);
  for (int i = 0; i < 3; i++) {
    ui2_fill(160, 370 + 5 * i, 199, 370 + 5 * i, 0x0A0B0C);
    ui2_fill(160, 371 + 5 * i, 199, 371 + 5 * i, 0x6A6E75);
  }
}

// The open panel with the dark page below it.
void draw_open() {
  if (band_hits_y(kBottom, kH - 1)) {
    ui2_kept_draw(UI2_KEEP_DARK, 0, 0, kDimLevel);
    ui2_bar_shadow(kBottom);
  }
  draw_panel(g_look);
}

// On its way, like a blind: both pictures stand still, only the edge between them moves.
void draw_moving() {
  if (hb.y + hb.rows > g_edge) ui2_kept_draw(UI2_KEEP_DARK, 0, 0);
  const uint16_t *px = ui2_kept_pixels(UI2_KEEP_A);
  for (int y = hb.y; y < imin(g_edge, hb.y + hb.rows); y++) ui2_copy_px(halo_row(y) + hb.x0, px + y * kW + hb.x0, hb.x1 - hb.x0 + 1);
  ui2_bar_shadow(g_edge);
}

// Draws the screen into a kept page.
template <typename Draw>
void draw_into(uint16_t *px, Draw draw, int from = 0, int to = kH) {  // both on a band
  const HaloBand saved = hb;
  for (int y = from; y < to; y += 16) {
    hb.buf = px + y * kW;
    hb.y = y;
    hb.rows = 16;
    hb.x0 = hb.bx = 0;
    hb.x1 = kW - 1;
    hb.w = kW;
    draw();
  }
  hb = saved;
}

// ---------------------------------------------------------------------------
// Sheets and questions
// ---------------------------------------------------------------------------
struct Stop {
  int y;
  uint32_t rgb;
};

// Box with round corners, colour by row, a fine dark edge. Outside the corners the background is put back. lit: the row
// under the finger, blue, or -1.
void draw_card(int x, int y, int w, int h, uint32_t edge, const Stop *st, int n, int lit = -1) {
  if (!band_hits_y(y, y + h - 1)) return;
  for (int i = 1; i < n; i++)
    if (st[i].y > st[i - 1].y) ui2_gradient_v(x, y + st[i - 1].y, x + w - 1, y + st[i].y - 1, st[i - 1].rgb, st[i].rgb);
  if (lit >= 0) ui2_gradient_v(x, y + kRowH * lit, x + w - 1, y + kRowH * (lit + 1) - 1, 0x5C9DF0, 0x2560CC);
  ui2_fill(x, y, x + w - 1, y, edge);
  ui2_fill(x, y + h - 1, x + w - 1, y + h - 1, edge);
  ui2_fill(x, y, x, y + h - 1, edge);
  ui2_fill(x + w - 1, y, x + w - 1, y + h - 1, edge);
  const int r = 10;
  const uint16_t *below = ui2_kept_pixels(UI2_KEEP_B), line = halo_565(edge);
  for (int cy = 0; cy < r; cy++)
    for (const int yy : {y + cy, y + h - 1 - cy}) {
      if (!band_hits_y(yy, yy)) continue;
      for (int cx = 0; cx < r; cx++) {
        const float dx = (float)(r - cx) - 0.5f, dy = (float)(r - cy) - 0.5f, d = sqrtf(dx * dx + dy * dy) - (float)r;
        for (const int xx : {x + cx, x + w - 1 - cx}) {
          if (xx < hb.x0 || xx > hb.x1) continue;
          uint16_t *p = halo_row(yy) + xx;
          const uint16_t bg = below[yy * kW + xx];
          halo_blend(p, line >> 11, line >> 5 & 63, line & 31, (int)(clamp01(d + 1.5f) * 256.0f));
          halo_blend(p, bg >> 11, bg >> 5 & 63, bg & 31, (int)(clamp01(d + 0.5f) * 256.0f));
        }
      }
    }
}

bool is_question(int child) { return child >= CHILD_GAIN; }

Ui2DialogSpec question() {
  Ui2DialogSpec d;
  if (g_child == CHILD_BATTERY) {  // the same as over a page
    static char title[32];
    snprintf(title, sizeof title, "%d %% battery left", ui2_app().battery_low_pct);
    d.y = 150;
    d.h = 184;
    d.title = title;
    d.line1 = "Please charge the player soon.";
    d.buttons[0] = {"OK", UI2_DIALOG_BTN_NAVY};
    d.nbuttons = 1;
    return d;
  }
  const bool gain = g_child == CHILD_GAIN;
  d.title = gain ? "Turn on High Gain?" : "Line Out";
  d.line1 = gain ? "High is louder and can damage" : "Full volume, for amplifiers only.";
  d.line2 = gain ? "your hearing." : "Take earphones off first.";
  d.buttons[0] = {"Cancel", UI2_DIALOG_BTN_NAVY};
  d.buttons[1] = {gain ? "High Gain" : "Use Line Out", UI2_DIALOG_BTN_RED};
  d.nbuttons = 2;
  return d;
}

int card_top() { return kCardEnd - kRowH * g_row_n; }

Ui2TouchRect arm_rect(int arm) {
  if (is_question(g_child)) return arm == ARM_CANCEL || arm == ARM_SET ? ui2_dialog_button_touch(question(), arm - ARM_CANCEL) : Ui2TouchRect{};
  const bool two = g_child == CHILD_USB;
  if (arm == ARM_CANCEL) return {kCardX, kCancelY, two ? kHalfW : kCardW, kRowH};
  if (arm == ARM_SET && two) return {kCardX + kCardW - kHalfW, kCancelY, kHalfW, kRowH};
  if (arm >= 0 && arm < g_row_n) return {kCardX, card_top() + kRowH * arm, kCardW, kRowH};
  return {};
}

int arm_at(int x, int y) {
  for (int a = 0; a <= ARM_SET; a++)
    if (ui2_touch_hit(arm_rect(a), x, y)) return a;
  return ARM_OUTSIDE;
}

void draw_question() {
  Ui2DialogSpec d = question();
  const int n = d.nbuttons;
  d.nbuttons = 0;
  ui2_dialog_draw(d);
  const int w = n == 1 ? d.w - 48 : (d.w - 56) / 2, y = d.y + d.h - 72;
  if (!band_hits_y(y, y + 47)) return;
  for (int i = 0; i < n; i++) {
    const int x = d.x + 24 + i * (w + 8);
    ui2_button_draw(i ? UI2_BTN_RED : UI2_BTN_NAVY, x, y, w, nullptr, g_arm == ARM_CANCEL + i && g_arm_shown, 48);
    ui2_text_style(UI2_TS_BUTTON, d.buttons[i].label, x + w / 2, y + 29, 1, w - 8);  // "Use Line Out" needs the room
  }
}

void draw_sheet_button(int arm, const char *label) {
  static const Stop kBlack[] = {{0, 0x626262}, {26, 0x2A2A2A}, {26, 0x000000}, {52, 0x1A1A1A}};
  static const Stop kBlue[] = {{0, 0x7FA2EC}, {26, 0x3970E0}, {26, 0x2562DD}, {52, 0x3F7BEA}};
  static const Stop kDown[] = {{0, 0x3A3A3A}, {26, 0x161616}, {26, 0x000000}, {52, 0x0C0C0C}};
  static const Stop kBlueDown[] = {{0, 0x5470A8}, {26, 0x264D9C}, {26, 0x17439A}, {52, 0x2A54A4}};
  const Ui2TouchRect r = arm_rect(arm);
  const bool down = g_arm == arm && g_arm_shown;
  if (!band_hits_y(r.y, r.y + r.h - 1)) return;
  draw_card(r.x, r.y, r.w, r.h, arm == ARM_SET ? 0x10285C : 0x000000, arm == ARM_SET ? (down ? kBlueDown : kBlue) : down ? kDown : kBlack, 4);
  ui2_text_style(UI2_TS_BUTTON, label, r.x + r.w / 2, r.y + 32, 1, r.w - 20);
}

void draw_sheet() {
  const int top = card_top(), h = kRowH * g_row_n;
  const int lit = g_arm_shown && g_arm >= 0 && g_arm < g_row_n ? g_arm : -1;
  if (band_hits_y(top, top + h - 1)) {
    const Stop st[2] = {{0, 0xFAFAFA}, {h, 0xB7B7B7}};
    draw_card(kCardX, top, kCardW, h, 0x8C8C8C, st, 2, lit);
    for (int i = 0; i < g_row_n; i++) {
      const int y = top + kRowH * i;
      if (!band_hits_y(y - 1, y + kRowH - 1)) continue;
      if (i && lit != i && lit != i - 1) {
        ui2_fill(kCardX + 1, y - 1, kCardX + kCardW - 2, y - 1, 0xACACAC);
        ui2_fill(kCardX + 1, y, kCardX + kCardW - 2, y, 0xE2E2E2);
      }
      ui2_text_fade(lit == i ? UI2_TS_ROW_SEL : UI2_TS_ROW, g_rows[i].label, kW / 2, y + 33, 1, 230);
      if (g_wait == i) ui2_busy_draw(300, y + 14, g_child_busy);
      else if (g_wait < 0 && g_tick == i)
        if (const Ui2Pic *pic = ui2_pic("check_black")) ui2_pic_draw_tint(*pic, 300, y + 12, 0xFFFFFF, lit == i ? 256 : 0);
    }
  }
  draw_sheet_button(ARM_CANCEL, "Cancel");
  if (g_child == CHILD_USB) draw_sheet_button(ARM_SET, "Set");
}

void child_arm(int arm, bool shown) {
  if (arm == g_arm && shown == g_arm_shown) return;
  for (const int a : {g_arm, arm})
    if (const Ui2TouchRect r = arm_rect(a); r.w) halo_damage(r.x, r.y - 1, r.x + r.w - 1, r.y + r.h);
  g_arm = arm;
  g_arm_shown = shown;
}

void child_open(int child) {
  press(PART_NONE);
  g_hand = PART_NONE;
  if (!g_child) {  // a question that follows a sheet keeps its background. A is free while the panel stands
    draw_into(ui2_kept_take(ui2_app(), UI2_KEEP_A, false), draw_open);
    draw_into(ui2_kept_take(ui2_app(), UI2_KEEP_B, false), [] { ui2_kept_draw(UI2_KEEP_A, 0, 0, kDimLevel); });
  }
  g_child = child;
  g_arm = ARM_NONE;
  g_arm_shown = false;
  g_wait = -1;
  halo_damage_all();
}

void child_close() {
  if (g_child == CHILD_BATTERY) ui2_battery_low_close(ui2_app());
  g_child = CHILD_NONE;
  g_arm = ARM_NONE;
  halo_damage_all();
}

void add_row(const char *label, int value, bool tick, bool page = false) {
  Row &r = g_rows[g_row_n];
  snprintf(r.label, sizeof r.label, "%s", label);
  r.value = value;
  r.page = page;
  if (tick) g_tick = g_row_n;
  g_row_n++;
}

void begin_rows() {
  g_row_n = 0;
  g_tick = -1;
}

// Same choices as the output sheet of Now Playing. Line Out comes out of the headphone jack, so a plug in it is enough.
void output_rows(const Ui2App &app) {
  const int cur = app.pb.port, jacks = app.services.jacks;
  begin_rows();
  add_row("Headphones", HUI_PORT_HEADPHONE, cur == HUI_PORT_HEADPHONE || cur == HUI_PORT_OFF);
  if (jacks & HUI_JACK_BALANCED) add_row("Balanced 2.5 mm", HUI_PORT_BALANCED, cur == HUI_PORT_BALANCED);
  if (jacks & (HUI_JACK_LINEOUT | HUI_JACK_HEADSET)) add_row("Line Out", HUI_PORT_LINEOUT, cur == HUI_PORT_LINEOUT);
  if (jacks & HUI_JACK_SPDIF) add_row("S/PDIF", HUI_PORT_SPDIF, cur == HUI_PORT_SPDIF);
  if (jacks & HUI_JACK_USB_DAC) add_row("USB DAC", HUI_PORT_USB_DAC, cur == HUI_PORT_USB_DAC);
  const bool connected = app.services.bt == HUI_LINK_CONNECTED;
  if (connected) add_row(app.services.bt_name[0] ? app.services.bt_name : "Bluetooth", HUI_PORT_BLUETOOTH, cur == HUI_PORT_BLUETOOTH);
  else if (app.bt_setting_on) add_row("Bluetooth", HUI_PORT_BLUETOOTH, false, true);
}

void sleep_rows() {
  static const char *const kLabel[] = {"Off", "15 minutes", "30 minutes", "45 minutes", "60 minutes", "90 minutes"};
  const int cur = (int)hui_setting_get(HUI_SET_SLEEP_TIMER);
  begin_rows();
  for (int i = 0; i < 6; i++) add_row(kLabel[i], i, i == cur);
}

void usb_rows(const Ui2App &app) {
  const int cur = app.services.usb_mode;
  begin_rows();
  if (app.caps.usb_storage) add_row("Storage", HUI_USB_STORAGE, cur == HUI_USB_STORAGE);
  if (app.caps.usb_dac) add_row("USB DAC", HUI_USB_DAC, cur == HUI_USB_DAC);
  if (app.caps.usb_charge) add_row("Charge", HUI_USB_CHARGE, cur == HUI_USB_CHARGE);
}

// ---------------------------------------------------------------------------
// The blind moves
// ---------------------------------------------------------------------------
void set_edge(int edge) {
  if (edge == g_edge) return;
  const int a = imin(edge, g_edge), b = imax(edge, g_edge) + kShadow - 1;
  g_edge = edge;
  halo_damage(0, a, kW - 1, imin(b, kH - 1));
}

// On from here by itself. The speed of the finger goes on: quad out begins with 2 x way / time.
void run_to(bool open, float speed, float longest) {
  g_from = g_edge;
  const float way = (float)(open ? kBottom - g_edge : g_edge - kTop);
  g_dur = way > 0.0f ? longest : 0.001f;  // there already: taps count at once
  if (speed > 0.0f && way > 0.0f) g_dur = fmaxf(kShortestS, fminf(longest, 2.0f * way / speed));
  g_t = 0.0f;
  g_motion = open ? OPENING : CLOSING;
  if (open) g_want.screen = -1;
}

// The open panel begins to move: its picture as it is now, and the page below bright again.
void lift_off() {
  press(PART_NONE);
  g_hand = PART_NONE;
  draw_into(ui2_kept_take(ui2_app(), UI2_KEEP_A, false), [] { draw_panel(g_look); });
  halo_damage(0, kBottom, kW - 1, kH - 1);
  bench_begin("close");
}

void grab(int edge, float y, bool up) {
  g_motion = FINGER;
  g_grab_edge = edge;
  g_grab_y = y;
  g_up = up;
}

void close_panel() {
  if (g_motion != REST) return;
  lift_off();
  run_to(false, 0.0f, kSelfS);
}

void close_to(int screen, int mode = 0, const char *title = nullptr) {
  close_panel();
  g_want = {screen, mode, title};
}

// The panel is gone: open what was asked for. A page that is open already is gone back to.
void follow(Ui2App &app, const Want &w) {
  if (w.screen < 0) return;
  if (w.screen == UI2_SCR_HOME) return ui2_nav_home(true);
  for (int i = app.depth; i > 0; i--) {
    if (app.pages[i].screen != w.screen || (w.mode && app.pages[i].launch.mode != w.mode)) continue;
    while (app.depth > i + 1) ui2_nav_pop(false);
    if (app.depth > i) ui2_nav_pop(true);  // slides back, the depth changes at its end
    return;
  }
  if (app.depth + 1 >= UI2_MAX_DEPTH) ui2_nav_home(false);
  Ui2Launch l;
  l.mode = w.mode;
  if (w.title) snprintf(l.title, sizeof l.title, "%s", w.title);
  ui2_nav_push(w.screen, &l, true);
}

// The cover was not loaded when the picture of the panel was made, and comes while the panel does.
void late_cover(Ui2App &app) {
  if (g_motion == CLOSING || g_up || g_look.cover) return;
  g_look.cover = cover_now(app);
  if (!g_look.cover) return;
  draw_into(ui2_kept_take(app, UI2_KEEP_A, false), [] { draw_panel(g_look); }, 272, 352);
  if (g_edge > kKeysY) halo_damage(kCoverX, kKeysY, kCoverX + kIcon - 1, imin(kKeysY + kIcon, g_edge) - 1);
}

void move_tick(Ui2App &app, float dt) {
  bench_frame();
  late_cover(app);
  if (g_motion == FINGER) return;
  g_t += dt;
  const float u = clamp01(g_t / g_dur), e = 1.0f - (1.0f - u) * (1.0f - u);
  const bool open = g_motion == OPENING;
  set_edge(g_from + (int)lroundf((float)((open ? kBottom : kTop) - g_from) * e));
  if (u < 1.0f) return;
  bench_end();
  if (open) {
    g_motion = REST;
    return halo_damage(0, kBottom, kW - 1, kH - 1);
  }
  const Want w = g_want;
  ui3_shade_event(UI3_SHADE_EV_CLOSE);
  follow(app, w);
}

void finger_moves() {
  const HaloFinger &f = halo_finger;
  if (f.down) return set_edge(iclamp(g_grab_edge + (int)lroundf(f.y - g_grab_y), kTop, kBottom));
  const float v = g_up ? -f.vy : f.vy;
  const int way = g_up ? kBottom - g_edge : g_edge - kTop;
  const bool through = v > kOpenSpeed || (way >= kOpenPx && v > -kOpenSpeed);
  run_to(through != g_up, through ? v : -v, kSelfS);
}

// ---------------------------------------------------------------------------
// What the tiles do
// ---------------------------------------------------------------------------
void ask_radio(Ui2App &app, int w) {
  const int link = radio_link(app, w);
  Radio &r = g_radio[w];
  const bool on = !(r.asked ? r.want : radio_ready(link) || link == HUI_LINK_STARTING);
  const int rc = w == TILE_BT ? hui_bt_enable(on) : hui_wifi_enable(on);
  if (rc < 0) return say(on ? "%s did not start" : "%s did not stop", radio_name(w));
  hui_setting_set(w == TILE_BT ? HUI_SET_BT_ON : HUI_SET_WIFI_ON, on);
  r.asked = true;
  r.want = on;
  r.moved = link != HUI_LINK_FAILED;
  r.ask_ms = halo_ms();
  ui2_refresh_services(app);
}

void radio_tick(const Ui2App &app, int w) {
  Radio &r = g_radio[w];
  const int link = radio_link(app, w);
  if (link != HUI_LINK_STARTING) r.start_ms = halo_ms();
  if (link != HUI_LINK_FAILED) r.moved = true;
  if (!r.asked) return;
  const uint32_t ms = halo_ms() - r.ask_ms;
  if (r.want ? radio_ready(link) : link == HUI_LINK_OFF || link == HUI_LINK_UNAVAILABLE) {
    say(r.want ? "%s on" : "%s off", radio_name(w));
  } else if ((link == HUI_LINK_FAILED && (r.moved || ms > 3000)) || ms >= kRadioMs) {
    say(r.want ? "%s did not start" : "%s did not stop", radio_name(w));
  } else {
    return;
  }
  r.asked = false;
}

void output_failed() {
  say("%s did not start", port_name(g_port));
  g_port = -1;
  if (g_child == CHILD_OUTPUT && g_wait >= 0) child_close();
}

void ask_output(int port) {
  g_port = port;
  g_port_ms = halo_ms();
  if (hui_output((hui_port)port) < 0) output_failed();
}

void output_tick(Ui2App &app) {
  if (g_port < 0) return;
  hui_output_status st;
  hui_get_output(&st);
  if (st.state == HUI_OUT_DONE && st.wanted == g_port) {
    g_port = -1;
    ui2_refresh_playback(app);
    if (g_child == CHILD_OUTPUT && g_wait >= 0) child_close();
  } else if (st.state == HUI_OUT_FAILED || halo_ms() - g_port_ms >= kOutputMs) {
    output_failed();
  }
}

void set_gain(Ui2App &app, int high) {
  ui2_apply_setting(app, HUI_SET_GAIN, high);
  ui2_refresh_playback(app);
  if (hui_setting_get(HUI_SET_GAIN) != high) say("Gain did not change");
  else say(high ? "High Gain is on" : "Low Gain is on");
}

void tile_tap(Ui2App &app, int id) {
  switch (id) {
    case TILE_BT:
    case TILE_WIFI: return ask_radio(app, id);
    case TILE_OUTPUT:
      output_rows(app);
      if (g_row_n < 2) return say("Nothing plugged in");
      return child_open(CHILD_OUTPUT);
    case TILE_GAIN:
      if (hui_setting_get(HUI_SET_GAIN) == 1) return set_gain(app, 0);
      return child_open(CHILD_GAIN);
    case TILE_EQ: return ui2_apply_setting(app, HUI_SET_EQ_ON, hui_setting_get(HUI_SET_EQ_ON) != 1);
    case TILE_SLEEP:
      sleep_rows();
      return child_open(CHILD_SLEEP);
    case TILE_USB:
      usb_rows(app);
      return child_open(CHILD_USB);
    default: return close_to(UI2_SCR_HOME);
  }
}

void tile_hold(Ui2App &app, int id) {
  switch (id) {
    case TILE_BT: return close_to(UI2_SCR_BT);
    case TILE_WIFI: return close_to(UI2_SCR_WIFI);
    case TILE_GAIN: return close_to(UI2_SCR_SETTINGS, kSoundPage, "Sound");
    case TILE_EQ: return close_to(UI2_SCR_EQ);
    case TILE_USB: return close_to(UI2_SCR_USB);
    default: return tile_tap(app, id);
  }
}

void part_tap(Ui2App &app, int part) {
  if (part < TILE_COUNT) return tile_tap(app, g_look.tile[part].id);
  switch (part) {
    case PART_LOCK: return ui3_shade_lock(app);
    case PART_COVER: return close_to(UI2_SCR_NOW_PLAYING);
    case PART_PAGE: return close_panel();
    case PART_PREV:
      if (usable(app, part)) ui2_do_prev(app);
      return;
    case PART_NEXT:
      if (usable(app, part)) ui2_do_next(app);
      return;
    case PART_PLAY:
      if (!usable(app, part)) return;
      if (has_music(app)) return ui2_do_toggle_play(app);
      hui_play();
      return ui2_refresh_playback(app);
    default: return;
  }
}

// Previous or Next held: wind as on Now Playing, 4 s of music a second.
void seek_tick(Ui2App &app, float dt) {
  const bool live = is_live(app);
  const int64_t pos = live ? app.live.position_ms : app.pb.position_ms, len = live ? app.live.duration_ms : app.pb.duration_ms;
  if (!usable(app, g_hand) || len <= 0 || (live && !app.live.can_seek)) return;
  if (!g_seeking) {
    g_seeking = true;
    g_seek_ms = (float)(pos < 0 ? 0 : pos);
    g_seek_last = (int64_t)g_seek_ms;
  }
  g_seek_ms = fminf(fmaxf(g_seek_ms + (g_hand == PART_NEXT ? 4000.0f : -4000.0f) * dt, 0.0f), (float)len);
  const int64_t to = (int64_t)g_seek_ms;
  if (to - g_seek_last > -100 && to - g_seek_last < 100) return;
  g_seek_last = to;
  ui2_do_seek(app, to);
}

int brightness_raw(int percent) { return halo_system_brightness_floor((percent * 255 + 50) / 100); }

void set_brightness(Ui2App &app, int percent) {
  app.brightness = percent;
  halo_system_brightness_set((uint8_t)brightness_raw(percent));
}

void save_brightness() {
  if (g_hand == PART_BRIGHT && g_drag.active == 2) halo_prefs_put_i32("display/brightness", brightness_raw(ui2_app().brightness));
  g_drag.active = 0;
}

// The knob moves by as much as the finger, it never jumps to it. Never darker than the floor: the knob stops there too.
void brightness_touch(Ui2App &app) {
  const HaloFinger &f = halo_finger;
  if (f.pressed) ui2_slider_drag_begin(&g_drag, (int)f.x0, (float)app.brightness / 100.0f);
  if (!f.down) {
    save_brightness();
    g_hand = PART_NONE;
    return;
  }
  const float v = ui2_slider_drag_move(&g_drag, slider(), (int)lroundf(f.x));
  const int lowest = (halo_system_brightness_floor(1) * 100 + 127) / 255;
  const int percent = iclamp((int)lroundf(v * 100.0f), lowest, 100);
  if (percent == app.brightness) return;
  set_brightness(app, percent);
  g_drag.active = 2;  // to be saved
}

// ---------------------------------------------------------------------------
// Touch on a sheet or question
// ---------------------------------------------------------------------------
void arm_tap(Ui2App &app, int arm) {
  if (arm == ARM_CANCEL || arm == ARM_OUTSIDE) return child_close();
  if (arm == ARM_SET) {
    const int child = g_child, value = child == CHILD_USB && g_tick >= 0 ? g_rows[g_tick].value : -1;
    child_close();
    if (child == CHILD_GAIN) return set_gain(app, 1);
    if (child == CHILD_LINEOUT) return ask_output(HUI_PORT_LINEOUT);
    if (value < 0 || value == app.services.usb_mode) return;
    if (value != HUI_USB_CHARGE) {
      hui_stop();
      ui2_refresh_playback(app);
    }
    const int rc = hui_set_usb_mode((hui_usb_mode)value);
    if (rc < 0) say("USB: %s", ui2_err_label(rc));
    return ui2_refresh_services(app);
  }
  const Row &row = g_rows[arm];
  if (g_child == CHILD_USB) {  // only moves the tick, Set does it
    for (const int i : {g_tick, arm})
      if (i >= 0) damage(arm_rect(i));
    g_tick = arm;
  } else if (g_child == CHILD_SLEEP) {
    ui2_apply_setting(app, HUI_SET_SLEEP_TIMER, row.value);
    ui2_refresh_services(app);
    child_close();
  } else if (g_wait < 0) {
    if (row.page) {
      child_close();
      return close_to(UI2_SCR_BT);
    }
    if (arm == g_tick) return child_close();
    if (row.value == HUI_PORT_LINEOUT && (app.services.jacks & HUI_JACK_HEADSET)) return child_open(CHILD_LINEOUT);
    g_wait = arm;
    damage(arm_rect(arm));
    if (g_tick >= 0) damage(arm_rect(g_tick));
    ask_output(row.value);
  }
}

void child_touch(Ui2App &app) {
  const HaloFinger &f = halo_finger;
  if (f.pressed) child_arm(arm_at((int)f.x0, (int)f.y0), false);
  if (g_arm == ARM_NONE) return;
  if (f.dragging) return child_arm(ARM_NONE, false);
  const int arm = g_arm;
  const bool on = arm_at((int)f.x, (int)f.y) == arm;
  child_arm(arm, f.down && on && ui2_press_shown());
  if (f.down) return;
  child_arm(ARM_NONE, false);
  if (f.released && on) arm_tap(app, arm);
}

void child_tick() {
  const int busy = ui2_busy_frame(halo_ms());
  if (g_wait < 0 || busy == g_child_busy) return;
  g_child_busy = busy;
  damage({300, card_top() + kRowH * g_wait + 14, 24, 24});
}

// ---------------------------------------------------------------------------
// May it come, and its two pictures
// ---------------------------------------------------------------------------
bool allowed(Ui2App &app) {
  const Ui2Page *top = ui2_nav_top();
  if (!top || ui3_shade_active() || !halo_display_is_on()) return false;
  if (app.trans_mode != UI2_TRANS_NONE || app.push_wait || app.home_flyin_active) return false;
  if (ui2_confirm_is_open(app) || ui2_battery_low_is_open(app) || ui2_page_covered(app)) return false;
  return !(ui2_screen_bar_flags(top->screen) & UI2_BARF_NONE);
}

int pull_zone() {
  const Ui2Page *top = ui2_nav_top();
  if (top->screen == UI2_SCR_HOME) return 76;
  return top->screen == UI2_SCR_NOW_PLAYING && top->launch.mode != UI2_NP_MODE_QUEUE ? 98 : UI2_BAR_TOUCH_H;
}

// One picture at a time, so that no frame has to make two.
void prepare(Ui2App &app) {
  if (g_ready == 3) return;
  const int64_t t0 = halo_hiby_wall_us();
  const bool panel = !(g_ready & 1);
  if (panel) {
    g_look.pressed = PART_NONE;
    g_look.cover = nullptr;  // while the panel was away another cover may have taken its place in the cache
    g_asks = 0;
    g_look = look_of(app);
    draw_into(ui2_kept_take(app, UI2_KEEP_A, false), [] { draw_panel(g_look); });
  } else {
    ui3_wallpage_finish();
    ui2_nav_top()->pressed_row = -1;  // the icon under the resting finger
    ui2_kept_take(app, UI2_KEEP_DARK, true);
  }
  g_ready |= panel ? 1 : 2;
  g_ready_ms = halo_ms();
  if (access("/tmp/panelbench", F_OK) == 0)
    fprintf(stderr, "panel picture of the %s: %.1f ms\n", panel ? "panel" : "page", (double)(halo_hiby_wall_us() - t0) / 1000.0);
}

void pull() {
  if (ui2_app().kb_open) {
    ui2_keyboard_close(ui2_app());
    g_ready = 0;
  }
  ui3_shade_event(UI3_SHADE_EV_PULL);
}

}  // namespace

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------
int ui3_panel_edge(void) { return g_edge; }
int ui3_panel_child(void) { return g_child; }

void ui3_panel_pull(Ui2App &app) {
  const HaloFinger &f = halo_finger;
  if (app.trans_mode != UI2_TRANS_NONE) g_ready = 0;  // a page change draws in the same kept pages
  if (f.pressed) {
    g_ready = 0;
    int32_t on = 1;
    g_zone = allowed(app) && !f.owner && f.y0 < (float)pull_zone() && !(halo_prefs_get_i32("display/quick_panel", &on) && !on);
  }
  if (!g_zone) return;
  if (!f.down || !allowed(app)) {
    g_zone = false;
    return;
  }
  if (!f.dragging) return prepare(app);
  g_zone = false;  // the first 10 px decide: it is a pull or it never becomes one
  if (f.horiz || f.y <= f.y0 || f.owner) return;
  g_pulled = true;
  pull();
  g_pulled = false;
}

void ui3_panel_enter(Ui2App &app) {
  if (halo_ms() - g_ready_ms > kFreshMs) g_ready = 0;
  if (const HaloList &l = ui2_nav_top()->list.list; l.flinging || l.back_on) g_ready &= 1;  // the page has moved on since
  prepare(app);
  prepare(app);
  g_ready = 0;
  g_child = CHILD_NONE;
  g_hand = PART_NONE;
  g_want.screen = -1;
  g_say[0] = 0;
  g_radio[0] = g_radio[1] = Radio{};
  g_radio[0].start_ms = g_radio[1].start_ms = halo_ms();
  g_port = -1;
  app.volume_panel_shown = false;
  app.volume_panel_anim = 0.0f;
  g_edge = kTop;
  g_up = false;
  bench_begin("open");
  if (g_pulled) {
    grab(kTop, halo_finger.y0, false);
    finger_moves();
  } else {
    run_to(true, 0.0f, kKeyOpenS);
  }
}

void ui3_panel_leave(void) {
  save_brightness();
  g_motion = REST;
  g_edge = kTop;
  g_child = CHILD_NONE;
  g_hand = PART_NONE;
  g_want.screen = -1;
  g_look.pressed = PART_NONE;
}

void ui3_panel_tick(Ui2App &app, float dt) {
  radio_tick(app, TILE_BT);
  radio_tick(app, TILE_WIFI);
  output_tick(app);
  if (app.toast_showing) {  // the name line says it, now
    say("%s", app.toast_active);
    app.toast_anim = 0.0f;
    app.toast_until_ms = halo_ms();
  }
  if (g_say[0] && halo_ms() - g_say_ms >= kSayMs) g_say[0] = 0;
  if (g_child) return child_tick();
  if (g_motion != REST) return move_tick(app, dt);
  if (ui2_battery_low_is_open(app) && g_hand == PART_NONE) return child_open(CHILD_BATTERY);
  const HaloFinger &f = halo_finger;
  if ((g_hand == PART_PREV || g_hand == PART_NEXT) && f.down && !f.dragging && halo_ms() - f.t0 >= kHoldMs) seek_tick(app, dt);
  show(look_of(app));
}

void ui3_panel_touch(Ui2App &app) {
  const HaloFinger &f = halo_finger;
  if (g_child) return child_touch(app);
  if (g_motion == FINGER) return finger_moves();
  if (g_motion != REST) {  // a finger catches it on its way
    if (f.pressed) grab(g_edge, f.y, g_motion == CLOSING);
    return;
  }
  if (f.pressed) {
    g_hand = part_at((int)f.x0, (int)f.y0);
    g_seeking = false;
  }
  if (g_hand == PART_NONE) return;
  if (g_hand == PART_BRIGHT && f.dragging && !f.horiz) {  // a push up, not the knob
    if (g_drag.active == 2) set_brightness(app, (int)lroundf(g_drag.start_value * 100.0f));
    g_drag.active = 0;
  } else if (g_hand == PART_BRIGHT) {
    brightness_touch(app);
    if (f.down) show(look_of(app));
    return;
  }
  if (f.dragging) {  // a drag is never a tap; up, it takes the panel along
    if (f.down && !f.horiz && f.y < f.y0) {
      lift_off();
      grab(kBottom, f.y0, true);
      return finger_moves();
    }
    g_hand = PART_NONE;
    return press(PART_NONE);
  }
  const int part = g_hand;
  const bool on = ui2_touch_hit(part_rect(part), (int)f.x, (int)f.y);
  if (f.down) {
    const bool key = part >= PART_PREV && part <= PART_NEXT;
    const bool shows = on && part < PART_HANDLE && (!key || usable(app, part)) && ui2_press_shown();
    press(shows ? part : PART_NONE);
    if (on && part < TILE_COUNT && g_look.tile[part].id != TILE_HOME && halo_ms() - f.t0 >= kHoldMs) {
      press(PART_NONE);
      g_hand = PART_NONE;
      tile_hold(app, g_look.tile[part].id);
    }
    return;
  }
  press(PART_NONE);
  g_hand = PART_NONE;
  if (f.released && on && !g_seeking) part_tap(app, part);
}

void ui3_panel_key(Ui2App &app, uint8_t mask) {
  if (mask & HALO_HIBY_KEY_PLAYPAUSE) ui2_do_toggle_play(app);
  if (mask & HALO_HIBY_KEY_NEXT) ui2_do_next(app);
  if (mask & HALO_HIBY_KEY_PREV) ui2_do_prev(app);
  const int step = ((mask & HALO_HIBY_KEY_VOLUP) ? 5 : 0) - ((mask & HALO_HIBY_KEY_VOLDOWN) ? 5 : 0);
  if (!step) return;
  ui2_do_volume_step(app, step, false);
  char number[8];
  snprintf(number, sizeof number, "%d", app.pb.volume);
  if (app.pb.volume_fixed) say("Fixed volume");
  else say("Volume %s", number);
}

void ui3_panel_draw(void) {
  if (g_child) {
    ui2_kept_draw(UI2_KEEP_B, 0, 0);
    return is_question(g_child) ? draw_question() : draw_sheet();
  }
  return g_motion == REST ? draw_open() : draw_moving();
}

uint8_t ui3_panel_hold_keys(const Ui2App &app, uint8_t mask) {
  const int state = ui3_shade_state();
  if (!halo_display_is_on() || (state == UI3_SHADE_NONE ? ui2_battery_low_is_open(app) : state != UI3_SHADE_PANEL)) return mask;
  const uint8_t held = (uint8_t)(mask & halo_hiby_keys_down() & (HALO_HIBY_KEY_PLAYPAUSE | HALO_HIBY_KEY_PREV));
  if (held) {
    g_keys = (uint8_t)((g_keys_done ? 0 : g_keys) | held);  // a key that did its long thing already does not act again
    g_keys_done = false;
    g_keys_ms = halo_ms();
    g_ready = 0;
  }
  return (uint8_t)(mask & ~held);
}

void ui3_panel_keys_tick(Ui2App &app) {
  if (!g_keys) return;
  const uint8_t keys = g_keys, down = (uint8_t)(halo_hiby_keys_down() & keys);
  const uint32_t ms = halo_ms() - g_keys_ms;
  if (app.prev_key_back_fired) g_keys_done = true;  // ui2_app.cpp went a page back
  if (!down) {
    g_keys = 0;
    if (!g_keys_done) ui2_app_key(keys);
    return;
  }
  if (g_keys_done) return;
  const bool play = down & HALO_HIBY_KEY_PLAYPAUSE;
  if (ui3_shade_state() == UI3_SHADE_PANEL) {
    if (ms < (play ? kPlayHoldMs : kPrevHoldMs)) return;
    if (g_child) child_close();
    else close_panel();
    g_keys_done = true;
  } else if (play && ms >= kHoldMs && !(halo_finger.down && halo_finger.owner) && allowed(app)) {
    if (ms < kPlayHoldMs) return prepare(app);  // the pictures, before they are needed
    pull();
    g_keys_done = true;
  }
}
