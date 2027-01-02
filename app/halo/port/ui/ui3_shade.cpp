// ui3_shade.cpp — the layer above the pages. See ui3_shade.h and docs/design/ui3/UI3-SPEC.md sections 1.3 and 2.
#include "ui3_shade.h"

#include <Halo.h>
#include "halo_hiby.h"
#include "halo_input.h"
#include "halo_internal.h"
#include "halo_system.h"
#include "ui2_fonts.h"
#include "ui2_widgets.h"
#include "ui3_clock.h"
#include "ui3_idle.h"
#include "ui3_wallpage.h"
#include "ui3_lockctl.h"
#include "ui3_panel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------
// The state machine (pure; the TLA+ model of the shade describes this function)
// ---------------------------------------------------------------------------
static int wake_state(const Ui3ShadeSm &s, const Ui3ShadeFacts &f) {
  if (f.flat) return UI3_SHADE_EMPTY;
  if (f.cable) return UI3_SHADE_CHARGING;  // also when music began in that very moment: nobody pressed Power
  if (f.grace && !s.was_locked) return UI3_SHADE_NONE;
  if (f.music) return f.lock_on ? UI3_SHADE_LOCK : UI3_SHADE_NONE;
  return f.time_on_wake && f.clock_ok ? UI3_SHADE_CLOCK : UI3_SHADE_NONE;
}

Ui3ShadeSm ui3_shade_step(Ui3ShadeSm s, int event, const Ui3ShadeFacts &f) {
  switch (event) {
    case UI3_SHADE_EV_DARK:
      if (s.dark) break;
      s.was_locked = s.state >= UI3_SHADE_CHARGING || (s.state == UI3_SHADE_IDLE && s.locked);
      s.dark = s.locked = true;
      s.state = UI3_SHADE_NONE;  // the wake decides anew
      break;
    case UI3_SHADE_EV_WAKE:
      s.dark = false;
      s.locked = f.cable;  // the cable lights the screen, but opens nothing
      if (s.state != UI3_SHADE_EMPTY) s.state = (uint8_t)wake_state(s, f);
      break;
    case UI3_SHADE_EV_POWER:
      if (!s.dark && s.state == UI3_SHADE_CHARGING) {
        Ui3ShadeFacts power = f;
        power.cable = power.grace = false;
        s.state = (uint8_t)wake_state(s, power);
        s.locked = false;
      }
      break;
    case UI3_SHADE_EV_UNLOCK:
      if (s.state == UI3_SHADE_LOCK) s.state = UI3_SHADE_NONE;
      break;
    case UI3_SHADE_EV_DRAG:
      if (s.state == UI3_SHADE_CLOCK) s.state = UI3_SHADE_NONE;
      break;
    case UI3_SHADE_EV_CLOSE:
      if (s.state == UI3_SHADE_PANEL || (s.state == UI3_SHADE_IDLE && !s.locked)) s.state = UI3_SHADE_NONE;
      break;
    case UI3_SHADE_EV_PULL:
      if (!s.dark && !f.modal && s.state == UI3_SHADE_NONE) s.state = UI3_SHADE_PANEL;
      break;
    case UI3_SHADE_EV_LOCK:
      if (s.state == UI3_SHADE_PANEL && f.music && f.lock_on) s.state = UI3_SHADE_LOCK;
      break;
    case UI3_SHADE_EV_REST:
      if (s.dark || f.modal || s.state != UI3_SHADE_NONE) break;
      s.state = UI3_SHADE_IDLE;
      s.charge = f.charge;
      break;
    case UI3_SHADE_EV_STAY:
      if (s.dark || f.modal || !f.charge || s.state != UI3_SHADE_CHARGING) break;
      s.state = UI3_SHADE_IDLE;
      s.charge = true;
      break;
    case UI3_SHADE_EV_EMPTY:
      s.state = UI3_SHADE_EMPTY;
      break;
    default:
      break;
  }
  if (s.state != UI3_SHADE_IDLE) s.charge = false;
  return s;
}

namespace {

// ---------------------------------------------------------------------------
// Layout (spec 2.2 and 2.4)
// ---------------------------------------------------------------------------
const int kW = HALO_W, kH = HALO_H;
const int kGroundH = 411;  // rows 0..410
const int kTimeBase = 84, kDateBase = 105;
const int kCoverX = 60, kCoverY = 114, kCoverSize = 240;
const int kTitleBase = 377, kSubBase = 397, kWordsW = 336;
const int kLineX = 60, kLineY = 405, kLineW = 240, kLineH = 2;
// Idle page "Cover" (spec 6.2)
const int kIdleTimeBase = 26, kIdleSignY = 10, kIdleCoverY = 40, kIdleSmall = 312;
const int kIdleTitleBase = 428, kIdleSubBase = 452, kIdleLineY = 476;
const int kWellX = 24, kWellY = 418, kWellW = 312, kWellH = 56;
const int kSlideX = 206, kSlideBase = 452;
const int kKnobY = 422, kKnobW = 64, kKnobH = 48;
const int kKnobHome = 28, kKnobEnd = 268, kKnobPass = 208;  // passed at 75 % of the way
const int kArrow = 30, kSign = 16;
const float kBackS = 0.150f, kRunS = 0.080f;
const uint32_t kSwapWaitMs = 500;   // another album: wait this long for its cover
const uint32_t kLineEveryMs = 1000; // the position line moves at most this often
const uint32_t kGraceMs = 5000;
const int kClockDrag = 120;
const uint32_t kIdleNeverOffMs = 300000;  // idle page with Screen Off on Never, on battery
const uint32_t kWallStopsMs = 300000;     // the wall of covers stands still when nobody is there

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

inline bool band_hits_y(int y0, int y1) { return !(y1 < hb.y || y0 > hb.y + hb.rows - 1); }

// ---------------------------------------------------------------------------
// What is shown now. A box is damaged only when its own entry here changes.
// ---------------------------------------------------------------------------
enum KnobMotion { KNOB_REST = 0, KNOB_HELD, KNOB_BACK, KNOB_RUN };

// Which picture the state has. Chosen once, when the state comes.
enum Picture { PIC_PLAIN = 0, PIC_LOCK, PIC_COVER, PIC_FACE, PIC_WALL, PIC_PANEL };  // WALL follows COVER when it is loaded

struct Shown {
  int picture;
  Ui3Clock clock;  // PIC_FACE
  // song
  char title[HUI_TEXT];
  char sub[2 * HUI_TEXT + 8];
  uint32_t art;
  const uint16_t *cover;  // from the shared cache, nullptr = record
  int cover_size;         // 240 on the lock page; 360 on the idle page, 312 until that one is there
  bool waiting;           // the next song is known, its cover is not there yet
  uint32_t wait_ms;
  // position line, whole pixels; -1 = no line
  int line;
  bool line_dim;
  uint32_t line_ms;
  // clock; minute -1 = not set, nothing is drawn
  int64_t minute;
  char time[8], date[40], half[4];
  // battery
  int bucket, percent;
  bool bolt;
  // volume panel, drawn by the app on top of us
  float vol_anim;
  int volume;
  // knob
  int knob;
  int motion;
  int from;      // knob x where the finger took it or where it was let go
  float motion_s;
};

Ui3ShadeSm g_sm;
Shown g_shown;
bool g_lock_on = true, g_time_on_wake = false;  // read from flash when it goes dark, not on waking
enum { IDLE_OFF = 0, IDLE_COVER, IDLE_CLOCK, IDLE_WALL };  // stored: never renumber
int g_idle_screen = IDLE_COVER;  // these two are read when the screen dims, the moment before they are needed
bool g_charge_clock = false;
bool g_dimmed;                   // the light was low at the last tick
uint32_t g_idle_off_ms;          // the Screen Off time the idle page asked for
uint32_t g_hand_ms;              // idle page: when it came or the last key was pressed
uint32_t g_since_ms;                            // when the state of now began, or the screen was lit with it

// The cover of the song that plays. 240 is asked for ahead so that waking finds it.
struct CoverAsk {
  uint32_t art;
  int px;
  int asks;
  bool done;
} g_ask, g_ask_small;

uint8_t g_arrow[kArrow * kArrow], g_sign[kSign * kSign];  // coverage 0..255, made once

// ---------------------------------------------------------------------------
// Plain boxes and signs. Stand in for the final pictures of knob, well and lock sign.
// ---------------------------------------------------------------------------
struct Stop {
  float y;
  uint32_t rgb;
};

uint32_t mix_rgb(uint32_t a, uint32_t b, float k) {
  uint32_t out = 0;
  for (int sh = 0; sh <= 16; sh += 8) {
    const float ca = (float)((a >> sh) & 255), cb = (float)((b >> sh) & 255);
    out |= (uint32_t)(ca + (cb - ca) * k + 0.5f) << sh;
  }
  return out;
}

uint32_t stops_at(const Stop *st, int n, float y) {
  for (int i = 1; i < n; i++)
    if (y < st[i].y) return mix_rgb(st[i - 1].rgb, st[i].rgb, clamp01((y - st[i - 1].y) / (st[i].y - st[i - 1].y)));
  return st[n - 1].rgb;
}

// The panel has 32 or 64 steps a colour. The 4 x 4 pattern of ui2_draw.cpp, fixed to the screen, hides them.
uint16_t dithered(uint32_t rgb, int x, int y) {
  static const uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  const int t = kBayer[y & 3][x & 3];
  const int r = (int)(rgb >> 16) & 255, g = (int)(rgb >> 8) & 255, b = (int)rgb & 255;
  return (uint16_t)(imin((r * 2 + t) >> 4, 31) << 11 | imin((g * 4 + t) >> 4, 63) << 5 | imin((b * 2 + t) >> 4, 31));
}

void put565(uint16_t *p, uint16_t c, float a) {
  halo_blend(p, c >> 11, (c >> 5) & 63, c & 31, (int)(clamp01(a) * 256.0f + 0.5f));
}

void put(uint16_t *p, uint32_t rgb, float a) {
  halo_blend(p, (int)(rgb >> 19) & 31, (int)(rgb >> 10) & 63, (int)(rgb >> 3) & 31, (int)(clamp01(a) * 256.0f + 0.5f));
}

// Rounded box: 1 px edge, colour by row inside. Corners are smooth.
void box(int x, int y, int w, int h, float r, uint32_t edge, const Stop *st, int n) {
  const int y0 = imax(y, hb.y), y1 = imin(y + h, hb.y + hb.rows) - 1;
  const int x0 = imax(x, hb.x0), x1 = imin(x + w - 1, hb.x1);
  if (x0 > x1) return;
  const int corner = (int)ceilf(r);
  for (int yy = y0; yy <= y1; yy++) {
    const float t = (float)(yy - y) + 0.5f;
    const float dy = t < r ? r - t : t > (float)h - r ? t - ((float)h - r) : 0.0f;
    const uint32_t fill = stops_at(st, n, t);
    uint16_t *row = halo_row(yy);
    const int m0 = imax(x0, x + corner), m1 = imin(x1, x + w - 1 - corner);
    const uint32_t middle = mix_rgb(edge, fill, clamp01(r - 0.5f - dy));
    uint16_t four[4];
    for (int k = 0; k < 4; k++) four[k] = dithered(middle, k, yy);
    for (int xx = m0; xx <= m1; xx++) row[xx] = four[xx & 3];
    for (int xx = x0; xx <= x1; xx++) {
      if (xx == m0 && m0 <= m1) xx = m1 + 1;
      if (xx > x1) break;
      const float s = (float)(xx - x) + 0.5f;
      const float dx = s < r ? r - s : s > (float)w - r ? s - ((float)w - r) : 0.0f;
      const float d = sqrtf(dx * dx + dy * dy);
      put(row + xx, edge, r + 0.5f - d);
      put565(row + xx, dithered(fill, xx, yy), r - 0.5f - d);
    }
  }
}

// Coverage of a shape from 4 x 4 points per pixel.
template <typename Inside>
void stamp(uint8_t *out, int size, Inside inside) {
  for (int y = 0; y < size; y++)
    for (int x = 0; x < size; x++) {
      int hits = 0;
      for (int k = 0; k < 16; k++)
        hits += inside((float)x + (float)(k & 3) * 0.25f + 0.125f, (float)y + (float)(k >> 2) * 0.25f + 0.125f);
      out[y * size + x] = (uint8_t)(hits * 255 / 16);
    }
}

void make_signs() {
  stamp(g_arrow, kArrow, [](float x, float y) {
    const float dy = fabsf(y - 15.0f);
    if (x < 16.2f) return x >= 2.4f && dy < 3.6f;
    return x - 16.2f < 12.0f * (1.0f - dy / 10.2f);
  });
  stamp(g_sign, kSign, [](float x, float y) {
    if (y >= 7.0f) return x >= 3.0f && x < 13.0f && y < 14.5f;
    const float d = y < 5.0f ? hypotf(x - 8.0f, y - 5.0f) : fabsf(x - 8.0f);
    return d >= 2.2f && d < 3.9f;
  });
}

void draw_stamp(const uint8_t *s, int size, int x, int y, uint32_t rgb) {
  const int y0 = imax(y, hb.y), y1 = imin(y + size, hb.y + hb.rows) - 1;
  const int x0 = imax(x, hb.x0), x1 = imin(x + size - 1, hb.x1);
  for (int yy = y0; yy <= y1; yy++)
    for (int xx = x0; xx <= x1; xx++) {
      const int a = s[(yy - y) * size + xx - x];
      if (a) put(halo_row(yy) + xx, rgb, (float)a / 255.0f);
    }
}

// Words in a colour that has no style yet (date, slide).
void plain_words(const char *s, int cx, int base, uint32_t rgb, int shadow_dy, float shadow) {
  const HaloFont *f = ui2_font(ui2_text_spec(UI2_TS_SUB)->font);
  if (!f || !s[0]) return;
  const int top = base - f->ascent;
  if (!band_hits_y(top - 2, top + f->line + 2)) return;
  halo_text(*f, s, (float)cx, (float)(top + shadow_dy), 0x000000, shadow, 1);
  halo_text(*f, s, (float)cx, (float)top, rgb, 1.0f, 1);
}

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------
bool is_live(const Ui2App &app) { return app.pb.live != HUI_LIVE_NONE; }

bool has_music(const Ui2App &app) { return is_live(app) || app.pb.state != HUI_ENG_STOPPED; }

bool is_playing(const Ui2App &app) {
  return is_live(app) ? app.live.playing != 0 : app.pb.state == HUI_ENG_PLAYING || app.pb.state == HUI_ENG_LOADING;
}

const char *live_name(const Ui2App &app) {
  switch (app.pb.live) {
    case HUI_LIVE_AIRPLAY: return "AirPlay";
    case HUI_LIVE_DLNA: return "DLNA";
    default: return "USB DAC";
  }
}

int32_t pref(const char *key, int32_t def, int32_t most = 1) {
  int32_t v = def;
  return halo_prefs_get_i32(key, &v) && v >= 0 && v <= most ? v : def;
}

void read_prefs() {
  g_lock_on = pref("display/lock_screen", 1) != 0;
  g_time_on_wake = pref("display/time_on_wake", 0) != 0;
}

void read_idle_prefs() {
  g_idle_screen = pref("display/idle_screen", IDLE_COVER, IDLE_WALL);
  g_charge_clock = pref("display/charge_clock", 0) != 0;
}

Ui3ShadeFacts facts() {
  const Ui2App &app = ui2_app();
  Ui3ShadeFacts f;
  f.music = has_music(app);
  f.lock_on = g_lock_on;
  f.time_on_wake = g_time_on_wake;
  f.clock_ok = halo_system_clock_valid();
  f.modal = ui2_overlay_modal(app);
  f.grace = halo_system_dark_reason() == HALO_DARK_IDLE && halo_system_dark_for_ms() < kGraceMs;
  f.cable = halo_woke() == HALO_HIBY_WAKE_CABLE;
  f.charge = g_charge_clock && f.clock_ok && halo_system_usb_online() && !is_playing(app);
  f.flat = false;  // round 3, with the real page: a gauge that reads 0 by mistake must not shut the owner out
  return f;
}

// The picture of this art, size x size, or nullptr. A cover that cannot be read is asked for three times, not every tick.
const uint16_t *cover_of(Ui2App &app, CoverAsk &ask, uint32_t art, int size) {
  if (!art) return nullptr;
  if (art != ask.art || size != ask.px) ask = {art, size, 0, false};
  if (!ask.done && (ask.asks >= 3 || (ask.asks && hui_art_pending(art, size)))) return nullptr;
  const uint16_t *px = ui2_cover_get(app, art, size);
  if (px) ask.done = true;
  else ask.asks++;
  return px;
}

bool idle_cover() { return g_shown.picture == PIC_COVER; }
int cover_want() { return idle_cover() ? kW : kCoverSize; }

// The idle page shows the 312 cover that Now Playing has, until the large one is there.
void set_cover(Ui2App &app, uint32_t art, const uint16_t *px) {
  Shown &s = g_shown;
  int size = cover_want();
  if (!px && idle_cover()) px = cover_of(app, g_ask_small, art, size = kIdleSmall);
  if (art == s.art && px == s.cover && size == s.cover_size) return;
  s.art = art;
  s.cover = px;
  s.cover_size = size;
  if (idle_cover()) halo_damage(0, kIdleCoverY, kW - 1, kIdleCoverY + kW - 1);
  else halo_damage(0, 0, kW - 1, kGroundH - 1);  // the colours behind come from the cover
}

uint32_t song_art(const Ui2App &app) { return !is_live(app) && app.has_track ? app.tr.art : 0; }

// What the song lines say. Only real words: an unknown one stays empty.
void song_words(const Ui2App &app, char (&title)[HUI_TEXT], char (&sub)[2 * HUI_TEXT + 8]) {
  title[0] = sub[0] = 0;
  if (is_live(app)) {
    snprintf(sub, sizeof sub, "%s", live_name(app));
  } else if (app.has_track) {
    snprintf(title, sizeof title, "%s", app.tr.title);
    const bool both = app.tr.artist[0] && app.tr.album[0];
    snprintf(sub, sizeof sub, "%s%s%s", app.tr.artist, both ? " \xE2\x80\x93 " : "", app.tr.album);
  }
}

int line_px(const Ui2App &app) {
  if (app.pb.duration_ms <= 0) return -1;
  const int w = idle_cover() ? kW : kLineW;
  const int64_t px = app.pb.position_ms * w / app.pb.duration_ms;
  return px < 0 ? 0 : px > w ? w : (int)px;
}

// ---------------------------------------------------------------------------
// Keep what is shown up to date, damage what changed
// ---------------------------------------------------------------------------
void damage_box(int x, int y, int w, int h) { halo_damage(x, y, x + w - 1, y + h - 1); }

void sync_song(Ui2App &app) {
  Shown &s = g_shown;
  char title[sizeof s.title], sub[sizeof s.sub];
  song_words(app, title, sub);
  const uint32_t art = song_art(app);
  const uint16_t *cover = cover_of(app, g_ask, art, cover_want());
  const bool unknown = !is_live(app) && !app.has_track && app.pb.track_id;  // the player has not told its words yet
  const bool words_same = !strcmp(title, s.title) && !strcmp(sub, s.sub);
  const bool art_same = art == s.art && !unknown;

  if (art_same && words_same) {
    s.waiting = false;
  } else if (!art_same && !cover && (art || unknown)) {
    // Another album: words, cover and colours change together, when the cover is there or the wait is over.
    if (!s.waiting) {
      s.waiting = true;
      s.wait_ms = halo_ms();
    }
    if (halo_ms() - s.wait_ms < kSwapWaitMs) return;
  }
  if (!words_same) {
    memcpy(s.title, title, sizeof title);
    memcpy(s.sub, sub, sizeof sub);
    if (idle_cover()) damage_box(12, 406, kWordsW, 54);
    else damage_box(12, 354, kWordsW, 50);
  }
  set_cover(app, art, cover);
  if (!unknown) s.waiting = false;
}

void sync_line(Ui2App &app) {
  Shown &s = g_shown;
  if (s.waiting) return;  // the line belongs to the words
  const int px = line_px(app);
  const bool dim = !is_live(app) && !is_playing(app);
  const int x = idle_cover() ? 0 : kLineX, y = idle_cover() ? kIdleLineY : kLineY;
  if (dim != s.line_dim || (px < 0) != (s.line < 0)) {
    damage_box(x, y, idle_cover() ? kW : kLineW, kLineH);
  } else {
    // A new song or a jump back shows at once, all else at most once a second.
    if (px == s.line || (px >= s.line - 1 && halo_ms() - s.line_ms < kLineEveryMs)) return;
    halo_damage(x + imin(px, s.line), y, x + imax(px, s.line) - 1, y + kLineH - 1);
  }
  s.line = px;
  s.line_dim = dim;
  s.line_ms = halo_ms();
}

void sync_clock() {
  Shown &s = g_shown;
  const int64_t now = ui3_clock_now(), minute = now < 0 ? -1 : now / 60;
  if (minute == s.minute) return;
  char date[sizeof s.date];
  memcpy(date, s.date, sizeof date);
  s.minute = minute;
  ui3_clock_words(minute, s.time, s.date, s.half);
  if (idle_cover()) return damage_box(60, 6, 240, 28);
  if (s.picture != PIC_LOCK) return halo_damage_all();
  damage_box(30, 24, 300, 64);
  if (strcmp(date, s.date)) damage_box(30, 88, 300, 24);
}

void sync_battery(const Ui2App &app) {
  Shown &s = g_shown;
  const bool bolt = (app.diag.battery_charging_ok && app.diag.battery_charging) || app.services.charging != 0;
  const int percent = app.diag.battery_percent_ok ? app.diag.battery_percent : app.services.battery;
  const bool sign = app.battery_bucket != s.bucket || bolt != s.bolt;
  const bool number = percent != s.percent;
  s.bucket = app.battery_bucket;
  s.bolt = bolt;
  s.percent = percent;
  if (s.picture == PIC_LOCK || s.picture == PIC_COVER) {
    if (sign) damage_box(UI2_BAR_SIGN_X0, idle_cover() ? kIdleSignY : UI2_BAR_ICON_Y, kW - UI2_BAR_SIGN_X0, 16);
  } else if (s.picture == PIC_PLAIN && number) {
    halo_damage_all();
  }
}

// The line under a clock face. Only real words: an unknown level or song leaves it empty.
void face_foot(const Ui2App &app, char (&out)[HUI_TEXT]) {
  out[0] = 0;
  if (g_sm.state == UI3_SHADE_CLOCK) {
    snprintf(out, sizeof out, "swipe to open");
  } else if (g_sm.charge) {
    const int percent = app.diag.battery_percent_ok ? app.diag.battery_percent : app.services.battery;
    if (percent >= 0) snprintf(out, sizeof out, "%d %%", percent);
  } else {
    char title[HUI_TEXT], sub[sizeof g_shown.sub];
    song_words(app, title, sub);
    snprintf(out, sizeof out, "%.*s", (int)sizeof out - 1, title[0] ? title : sub);
  }
}

// The volume panel is the app's; here it only needs its box drawn again.
void sync_volume(const Ui2App &app) {
  Shown &s = g_shown;
  const float anim = app.volume_panel_shown ? app.volume_panel_anim : 0.0f;
  if (anim != s.vol_anim || (anim > 0.0f && app.pb.volume != s.volume)) damage_box(82, 142, 196, 196);
  s.vol_anim = anim;
  s.volume = app.pb.volume;
}

// ---------------------------------------------------------------------------
// Entering and leaving
// ---------------------------------------------------------------------------
void knob_home() {
  g_shown.knob = kKnobHome;
  g_shown.motion = KNOB_REST;
}

// Lock page and idle cover.
void song_enter(Ui2App &app) {
  Shown &s = g_shown;
  knob_home();
  // The words of now at once, with the record if the cover is late.
  song_words(app, s.title, s.sub);
  g_ask.art = g_ask_small.art = 0;  // look again, also after a cover that failed
  const uint32_t art = song_art(app);
  set_cover(app, art, cover_of(app, g_ask, art, cover_want()));
  s.waiting = false;
  s.line = line_px(app);
  s.line_ms = halo_ms();
}

// The finger stays ours until it lifts: nothing of it reaches the page.
void eat_finger() {
  if (halo_finger.down) hu_swallow_touch();
  halo_finger = HaloFinger{};
}

// These two end by the clock. The idle timer alone would start again with every touch, and cloth in a bag touches.
uint32_t lit_for_ms(int state) { return state == UI3_SHADE_CHARGING ? 5000 : state == UI3_SHADE_EMPTY ? 4000 : 0; }

// The idle page is as dark as a dimmed screen from its first moment, and keeps to the owner's Screen Off. Never means: as
// long as the cable is in, on battery five minutes. The clock on the cable stays.
void idle_timers(bool anew) {
  uint32_t off = 0;
  if (!g_sm.charge) {
    halo_system_get_idle(nullptr, &off, nullptr, nullptr);
    if (!off && !halo_system_usb_online()) off = kIdleNeverOffMs;
  }
  if (!anew && off == g_idle_off_ms) return;
  g_idle_off_ms = off;
  halo_system_idle_override(1, off);
}

void timers_for(int state) {
  switch (state) {
    case UI3_SHADE_IDLE: return idle_timers(true);
    case UI3_SHADE_LOCK:
    case UI3_SHADE_CLOCK: return halo_system_idle_override(8000, 10000);
    case UI3_SHADE_NONE:
    case UI3_SHADE_PANEL: return halo_system_idle_override(0, 0);
    // No dimming on those two. ui3_shade_tick ends them on time; this is only for the case that it does not.
    default: return halo_system_idle_override(0, lit_for_ms(state) + 1000);
  }
}

void leave(Ui2App &app) {
  eat_finger();
  ui3_idle_wall_stop();
  ui3_lockctl_reset();
  ui3_panel_leave();
  app.volume_panel_shown = false;
  app.volume_panel_anim = 0.0f;
  app.dirty = true;
}

// The wallpaper pages hold pictures of their own. Together with the wall of covers that is too much memory.
bool wall_grid_open(const Ui2App &app) {
  for (int i = 0; i <= app.depth; i++)
    if (app.pages[i].screen == UI2_SCR_WALLPAPER || app.pages[i].screen == UI2_SCR_WALL_PREVIEW) return true;
  return false;
}

int picture_of(int state) {
  switch (state) {
    case UI3_SHADE_LOCK: return PIC_LOCK;
    case UI3_SHADE_CLOCK: return PIC_FACE;
    case UI3_SHADE_PANEL: return PIC_PANEL;
    case UI3_SHADE_IDLE:  // a clock that was never set: the cover instead
      return g_sm.charge || (g_idle_screen == IDLE_CLOCK && halo_system_clock_valid()) ? PIC_FACE : PIC_COVER;
    default: return PIC_PLAIN;
  }
}

void enter(Ui2App &app, int state) {
  Shown &s = g_shown;
  s.picture = picture_of(state);
  s.minute = -2;  // write time and date anew, the 12 or 24 hour choice may have changed
  g_hand_ms = (uint32_t)halo_system_monotonic_ms();
  if (s.picture == PIC_PANEL) return ui3_panel_enter(app);
  if (s.picture == PIC_COVER && g_idle_screen == IDLE_WALL && !wall_grid_open(app)) ui3_idle_wall_start();
  if (s.picture == PIC_LOCK || s.picture == PIC_COVER) song_enter(app);
  if (s.picture != PIC_FACE) return;
  char foot[HUI_TEXT];
  face_foot(app, foot);
  ui3_clock_show(s.clock, ui3_clock_choice(), state == UI3_SHADE_CLOCK, foot);  // the second hand only after waking
}

void feed(int event) {
  Ui2App &app = ui2_app();
  const int was = g_sm.state;
  g_sm = ui3_shade_step(g_sm, event, facts());
  const int now = g_sm.state;
  if (now != was || event == UI3_SHADE_EV_WAKE) g_since_ms = (uint32_t)halo_system_monotonic_ms();
  if (now != was) {
    if (was != UI3_SHADE_NONE) leave(app);
    else ui2_nav_finish_transition();  // a page on its way would stop under us and go on afterwards
    timers_for(now);
    halo_system_keys_keep_dim(now == UI3_SHADE_IDLE);
    enter(app, now);
  }
  if (now == UI3_SHADE_NONE) ui3_wallpage_finish();  // the page below shows again
  if (now != was || event == UI3_SHADE_EV_WAKE) halo_damage_all();
}

// May the idle page or the charging clock come over this page now, with the light already low?
bool may_rest(const Ui2App &app) {
  if (app.trans_mode != UI2_TRANS_NONE || app.push_wait || app.test_sheet_amount > 0.0f) return false;
  if (facts().charge) return true;
  const Ui2Page *top = ui2_nav_top();
  return g_idle_screen != IDLE_OFF && top && top->screen == UI2_SCR_NOW_PLAYING && is_playing(app);
}

void on_dark(int) {
  read_prefs();
  g_ask.art = 0;  // another cover may sit in the one 240 place by now
  feed(UI3_SHADE_EV_DARK);
}

void on_wake() { feed(UI3_SHADE_EV_WAKE); }

// The charging page is the one where Power opens the lock page, the clock or the last page.
bool on_power() {
  if (g_sm.state != UI3_SHADE_CHARGING) return false;
  feed(UI3_SHADE_EV_POWER);
  return true;
}

// ---------------------------------------------------------------------------
// Knob
// ---------------------------------------------------------------------------
void knob_to(int x) {
  Shown &s = g_shown;
  if (x == s.knob) return;
  const int a = imin(x, s.knob), b = imax(x, s.knob);
  s.knob = x;
  halo_damage(a, kKnobY, b + kKnobW - 1, kKnobY + kKnobH - 1);
}

// Words only while nothing touches the knob and it is at home.
bool slide_words() { return g_shown.motion == KNOB_REST; }

void knob_motion(int motion) {
  const bool words = slide_words();
  g_shown.motion = motion;
  g_shown.from = g_shown.knob;
  g_shown.motion_s = 0.0f;
  if (words != slide_words()) halo_damage(kKnobHome + kKnobW, 430, kWellX + kWellW - 12, 462);
}

void knob_tick(float dt) {
  Shown &s = g_shown;
  if (s.motion != KNOB_BACK && s.motion != KNOB_RUN) return;
  s.motion_s += dt;
  const bool run = s.motion == KNOB_RUN;
  const float t = clamp01(s.motion_s / (run ? kRunS : kBackS));
  const int to = run ? kKnobEnd : kKnobHome;
  knob_to(s.from + (int)lroundf((float)(to - s.from) * (1.0f - (1.0f - t) * (1.0f - t))));
  if (t < 1.0f) return;
  if (run) feed(UI3_SHADE_EV_UNLOCK);
  else knob_motion(KNOB_REST);
}

void lock_touch() {
  const HaloFinger &f = halo_finger;
  Shown &s = g_shown;
  if (f.pressed && s.motion != KNOB_RUN) {
    const Ui2TouchRect r = {s.knob - 8, 414, 80, 66};
    if (ui2_touch_hit(r, (int)f.x0, (int)f.y0)) {
      knob_motion(KNOB_HELD);
      ui3_lockctl_close();
    }
  }
  if (s.motion == KNOB_REST || s.motion == KNOB_BACK) return ui3_lockctl_touch(ui2_app());
  if (s.motion != KNOB_HELD) return;
  if (f.down) knob_to(imin(imax(s.from + (int)lroundf(f.x - f.x0), kKnobHome), kKnobEnd));
  else knob_motion(s.knob >= kKnobPass ? KNOB_RUN : KNOB_BACK);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------
// Behind the lock page, rows 0 to 410. The blurred cover (ui2_soft_field) goes in here; until then the colours of a
// song without cover.
void lock_ground() {
  if (band_hits_y(0, kGroundH - 1)) ui2_gradient_v(0, 0, kW - 1, kGroundH - 1, 0x26282B, 0x0A0A0B);
}

void draw_cover(const uint16_t *px, int size, int x, int y) {
  const int y0 = imax(y, hb.y), y1 = imin(y + size, hb.y + hb.rows) - 1;
  const int x0 = imax(x, hb.x0), x1 = imin(x + size - 1, hb.x1);
  if (x0 > x1) return;
  for (int yy = y0; yy <= y1; yy++) ui2_copy_px(halo_row(yy) + x0, px + (yy - y) * size + x0 - x, x1 - x0 + 1);
}

void draw_foot() {
  if (!band_hits_y(kGroundH, kH - 1)) return;
  static const Stop kWell[] = {{0, 0x0E0E0E}, {20, 0x1E1E1E}, {56, 0x343434}};
  static const Stop kKnob[] = {{0, 0xFFFFFF}, {23, 0xE9E9E9}, {23, 0xC9C9C9}, {48, 0xA5A5A5}};
  const Shown &s = g_shown;
  ui2_fill(0, kGroundH, kW - 1, kGroundH, 0x0C0C0C);
  ui2_gradient_v(0, kGroundH + 1, kW - 1, kH - 1, 0x777777, 0x4B4B4B);
  box(kWellX, kWellY, kWellW, kWellH, 12, 0x0A0A0A, kWell, 3);
  if (slide_words()) plain_words("slide to unlock", kSlideX, kSlideBase, 0xE6E6E6, -1, 0.5f);
  box(s.knob, kKnobY, kKnobW, kKnobH, 9, 0x6E6E6E, kKnob, 4);
  draw_stamp(g_arrow, kArrow, s.knob + (kKnobW - kArrow) / 2, kKnobY + (kKnobH - kArrow) / 2, 0x5A5F66);
}

void draw_lock() {
  const Shown &s = g_shown;
  lock_ground();
  if (band_hits_y(8, 23)) {
    draw_stamp(g_sign, kSign, 172, 8, 0xFFFFFF);
    if (s.bucket >= 0) ui2_battery_draw_bucket(UI2_BAR_BATTERY_X, UI2_BAR_ICON_Y, true, s.bucket);
    if (s.bolt) ui2_pic_draw_name("stat_bolt_dark", UI2_BAR_SIGN_X0, UI2_BAR_ICON_Y);
  }
  if (s.time[0] && band_hits_y(kTimeBase - 76, kTimeBase + 20))
    ui2_text_style(UI2_TS_CLOCK, s.time, kW / 2, kTimeBase, 1, 300);
  plain_words(s.date, kW / 2, kDateBase, 0xD0D2D6, 1, 0.7f);
  if (s.cover) draw_cover(s.cover, kCoverSize, kCoverX, kCoverY);
  else ui2_crop_draw("cover_312", 36, 36, kCoverSize, kCoverSize, kCoverX, kCoverY);  // the record, its middle
  ui3_lockctl_draw();
  if (band_hits_y(kTitleBase - 24, kSubBase + 10)) {
    ui2_text_fade(UI2_TS_NP_TITLE, s.title, kW / 2, kTitleBase, 1, kWordsW);
    ui2_text_fade(UI2_TS_NP_SUB, s.sub, kW / 2, kSubBase, 1, kWordsW);
  }
  if (s.line >= 0 && band_hits_y(kLineY, kLineY + kLineH - 1)) {
    ui2_fill_alpha(kLineX, kLineY, kLineX + kLineW - 1, kLineY + kLineH - 1, 0xFFFFFF, s.line_dim ? 25 : 56);
    ui2_fill_alpha(kLineX, kLineY, kLineX + s.line - 1, kLineY + kLineH - 1, 0xFFFFFF, s.line_dim ? 103 : 230);
  }
  draw_foot();
}

// Idle page "Cover" (spec 6.2): the song, large, on black.
void draw_idle_cover() {
  const Shown &s = g_shown;
  const bool large = s.cover && s.cover_size == kW;
  ui2_fill(0, 0, kW - 1, (large ? kIdleCoverY : kH) - 1, 0x000000);
  if (large) ui2_fill(0, kIdleCoverY + kW, kW - 1, kH - 1, 0x000000);
  if (band_hits_y(0, kIdleCoverY - 1)) {
    char time[sizeof s.time + sizeof s.half];
    snprintf(time, sizeof time, "%s%s%s", s.time, s.half[0] ? " " : "", s.half);
    ui2_text_style(UI2_TS_BAR_DARK, time, kW / 2, kIdleTimeBase, 1, 200);
    if (s.bucket >= 0) ui2_battery_draw_bucket(UI2_BAR_BATTERY_X, kIdleSignY, true, s.bucket);
    if (s.bolt) ui2_pic_draw_name("stat_bolt_dark", UI2_BAR_SIGN_X0, kIdleSignY);
  }
  const int small = (kW - kIdleSmall) / 2;
  if (large) draw_cover(s.cover, kW, 0, kIdleCoverY);
  else if (s.cover) draw_cover(s.cover, kIdleSmall, small, kIdleCoverY + small);
  else if (band_hits_y(kIdleCoverY, kIdleCoverY + kW - 1)) ui2_pic_draw_name("cover_312", small, kIdleCoverY + small);
  if (band_hits_y(kIdleTitleBase - 24, kIdleSubBase + 10)) {
    ui2_text_fade(UI2_TS_NP_TITLE, s.title, kW / 2, kIdleTitleBase, 1, kWordsW);
    ui2_text_fade(UI2_TS_NP_SUB, s.sub, kW / 2, kIdleSubBase, 1, kWordsW);
  }
  if (s.line >= 0) {
    ui2_fill(0, kIdleLineY, kW - 1, kIdleLineY + kLineH - 1, 0x2A2A2A);
    if (s.line > 0) ui2_fill(0, kIdleLineY, s.line - 1, kIdleLineY + kLineH - 1, 0xBEBEBE);
  }
}

// Every state whose own page comes in a later round: black, real facts only, always a way out.
void draw_plain(int state) {
  const Shown &s = g_shown;
  ui2_fill(0, 0, kW - 1, kH - 1, 0x000000);
  const char *title = "", *sub = "";
  char percent[16] = "";
  if (state == UI3_SHADE_EMPTY) {
    title = "Battery Empty";
    sub = "Connect the charger";
  } else if (state == UI3_SHADE_CHARGING) {
    if (s.percent >= 0) snprintf(percent, sizeof percent, "%d %%", s.percent);
    title = percent;
    sub = "Charging";
  } else {
    if (band_hits_y(160, 270)) ui2_text_style(UI2_TS_CLOCK, s.time, kW / 2, 240, 1, 300);
    plain_words(s.date, kW / 2, 270, 0xD0D2D6, 1, 0.7f);
  }
  if (band_hits_y(360, 430)) {
    ui2_text_style(UI2_TS_NP_TITLE, title, kW / 2, 392, 1, 348);
    ui2_text_style(UI2_TS_NP_SUB, sub, kW / 2, 416, 1, 348);
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------
int ui3_shade_state(void) { return g_sm.state; }
bool ui3_shade_active(void) { return g_sm.state != UI3_SHADE_NONE; }
void ui3_shade_event(int event) { feed(event); }

void ui3_shade_lock(Ui2App &) {
  read_prefs();
  feed(UI3_SHADE_EV_LOCK);
  if (g_sm.state != UI3_SHADE_LOCK) halo_display_on(false);
}

void ui3_shade_init(Ui2App &) {
  g_sm = Ui3ShadeSm{};
  g_sm.dark = !halo_display_is_on();
  g_shown = Shown{};
  g_shown.minute = -2;  // neither a minute nor "not set"
  g_ask = CoverAsk{};
  knob_home();
  make_signs();
  read_prefs();
  read_idle_prefs();
  ui3_clock_load();
  g_dimmed = false;
  halo_hiby_set_dark_hook(on_dark);
  halo_hiby_set_wake_hook(on_wake);
  halo_hiby_set_power_hook(on_power);
}

void ui3_shade_tick(Ui2App &app, float dt) {
  ui3_panel_keys_tick(app);
  const int state = g_sm.state;
  halo_system_cable_wake(!has_music(app));  // the charging page is for a player that plays nothing
  // The cover for the next wake. Only in the dark: with light it would make Now Playing wait for its own.
  if (g_lock_on && !halo_display_is_on() && !(g_ask.done && g_ask.art == song_art(app)) && has_music(app))
    cover_of(app, g_ask, song_art(app), kCoverSize);
  // A toast or "10 % battery left" that comes now waits: its time starts when somebody can see it.
  if (state != UI3_SHADE_NONE || !halo_display_is_on()) {
    if (app.toast_showing) app.toast_until_ms = halo_ms() + 2000u;
    if (app.battery_low_open) app.battery_low_until_ms = halo_ms() + 8000u;
  }
  const int light = halo_system_power_state();
  const bool was_dimmed = g_dimmed;
  g_dimmed = light == HALO_SYSTEM_DIMMED;
  if (state == UI3_SHADE_NONE) {
    if (!g_dimmed) return;
    if (!was_dimmed) read_idle_prefs();
    if (may_rest(app)) feed(UI3_SHADE_EV_REST);
    return;
  }
  if (state == UI3_SHADE_IDLE) {
    // A touch on a low screen brings the light back and is eaten before we see it (halo_hiby.cpp). A key leaves it low.
    if (was_dimmed && light == HALO_SYSTEM_ACTIVE) {
      feed(UI3_SHADE_EV_CLOSE);
      if (g_sm.state == UI3_SHADE_NONE) return;
    }
    if (g_sm.charge && !halo_system_usb_online()) return halo_display_on(false);
    idle_timers(false);
  }
  const uint32_t lit = lit_for_ms(state);
  const bool over = lit && (uint32_t)halo_system_monotonic_ms() - g_since_ms >= lit;
  if (halo_display_is_on()) {
    if (state == UI3_SHADE_CHARGING && !halo_system_usb_online()) return halo_display_on(false);
    if (over) {
      if (state == UI3_SHADE_CHARGING) {
        read_idle_prefs();
        feed(UI3_SHADE_EV_STAY);
      }
      if (g_sm.state != UI3_SHADE_IDLE) return halo_display_on(false);
    }
  }

  Shown &s = g_shown;
  if (s.picture == PIC_PANEL) return ui3_panel_tick(app, dt);
  sync_volume(app);
  if (s.picture == PIC_COVER || s.picture == PIC_WALL) {
    const int percent = app.diag.battery_percent_ok ? app.diag.battery_percent : app.services.battery;
    const bool quiet = (uint32_t)halo_system_monotonic_ms() - g_hand_ms >= kWallStopsMs;
    ui3_idle_wall_tick(dt, !quiet && (percent < 0 || percent >= 20));
    if (s.picture == PIC_COVER && ui3_idle_wall_ready()) {
      s.picture = PIC_WALL;
      halo_damage_all();
    }
    if (s.picture == PIC_WALL) return;
  }
  if (s.picture == PIC_FACE) {
    char foot[HUI_TEXT];
    face_foot(app, foot);
    ui3_clock_foot(s.clock, foot);
    return ui3_clock_tick(s.clock);
  }
  sync_clock();
  sync_battery(app);
  if (s.picture == PIC_PLAIN) return;
  sync_song(app);
  sync_line(app);
  ui3_lockctl_tick(app, dt);
  knob_tick(dt);
}

bool ui3_shade_touch(Ui2App &app) {
  const HaloFinger &f = halo_finger;
  switch (g_sm.state) {
    case UI3_SHADE_LOCK: lock_touch(); break;
    case UI3_SHADE_CLOCK:
      if (f.down && fabsf(f.x - f.x0) >= (float)kClockDrag) feed(UI3_SHADE_EV_DRAG);
      break;
    case UI3_SHADE_NONE: ui3_panel_pull(app); break;
    case UI3_SHADE_PANEL: ui3_panel_touch(app); break;
    case UI3_SHADE_IDLE:
      if (f.pressed) feed(UI3_SHADE_EV_CLOSE);
      break;
    default: break;
  }
  return ui3_shade_active();
}

bool ui3_shade_key(Ui2App &app, uint8_t mask) {
  if (!ui3_shade_active()) return false;
  if (g_sm.state == UI3_SHADE_EMPTY) return true;
  g_hand_ms = (uint32_t)halo_system_monotonic_ms();
  if (g_sm.state == UI3_SHADE_PANEL) return ui3_panel_key(app, mask), true;
  if (mask & HALO_HIBY_KEY_PLAYPAUSE) ui2_do_toggle_play(app);
  if (mask & HALO_HIBY_KEY_NEXT) ui2_do_next(app);
  if (mask & HALO_HIBY_KEY_PREV) ui2_do_prev(app);
  const int step = ((mask & HALO_HIBY_KEY_VOLUP) ? 5 : 0) - ((mask & HALO_HIBY_KEY_VOLDOWN) ? 5 : 0);
  if (step) {
    const bool seen = ui3_lockctl_key();
    ui2_do_volume_step(app, step, !seen);
    if (seen) return true;  // the panel over the cover shows the volume
    // The app leaves its volume panel out over Now Playing, which shows the volume itself. We do not.
    app.volume_panel_shown = true;
    app.volume_panel_until_ms = halo_ms() + 2000u;
    app.volume_panel_anim = 1.0f;
  }
  return true;
}

void ui3_shade_draw(Ui2App &) {
  if (g_sm.state == UI3_SHADE_NONE) return;
  switch (g_shown.picture) {
    case PIC_LOCK: return draw_lock();
    case PIC_COVER: return draw_idle_cover();
    case PIC_FACE: return ui3_clock_draw(g_shown.clock);
    case PIC_WALL: return ui3_idle_wall_draw();
    case PIC_PANEL: return ui3_panel_draw();
    default: return draw_plain(g_sm.state);
  }
}
