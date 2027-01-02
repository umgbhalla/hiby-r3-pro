// ui2_app.cpp — UI2 app shell, shared state, events, navigation, bar, gestures,
// overlays, kept pages, cover cache and hidden test hooks (round 8, claude #711).
#include "ui2_app.h"

#include <Halo.h>
#include "halo_diagnostics.h"
#include "halo_hiby.h"
#include "halo_input.h"
#include "halo_system.h"
#include "halo_ui_data.h"
#include "ui2_art2.h"
#include "ui2_fonts.h"
#include "ui2_screens.h"
#include "ui2_draw.h"
#include "ui2_widgets.h"
#include "ui3_clock.h"
#include "ui3_panel.h"
#include "ui3_shade.h"
#include "ui3_wall.h"
#include "ui3_wallpage.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// Module overlays (row menu, queue menu, output sheet) darken the whole page
// including the bar. The bar stays on top of the module draw, so ask the module
// whether the current bar should be dimmed after it is drawn.
extern "C" int ui2_group_library_bar_dimmed(const Ui2App &app, const Ui2Page &page) __attribute__((weak));
extern "C" int ui2_group_nowplaying_bar_dimmed(const Ui2App &app, const Ui2Page &page) __attribute__((weak));
const Ui2ScreenOps *ui3_clock_ops(int screen);  // ui3_clock.cpp; a weak one below until it is there

namespace {

// ---------------------------------------------------------------------------
// Global app + static buffers
// ---------------------------------------------------------------------------
Ui2App g_app;

// Kept pages: 3 x 360 x 480 RGB565 = 1,036,800 B.
uint16_t g_keep[UI2_KEEP_COUNT][HALO_W * HALO_H];

// Cover cache (visible-only): 12 x 64, 4 x 120, 1 x 240, 1 x 312, 1 x 360.
struct CoverSlot {
  bool valid = false;
  uint32_t art = 0;
  uint32_t stamp = 0;
};
CoverSlot g_c64[12], g_c120[4], g_c240[1], g_c312[1], g_c360[1];
uint16_t g_px64[12][64 * 64];
uint16_t g_px120[4][120 * 120];
uint16_t g_px240[1][240 * 240];
uint16_t g_px312[1][312 * 312];
uint16_t g_px360[1][360 * 360];
uint32_t g_cover_stamp = 0;

const int kAppRamBytes =
    (int)(sizeof(g_keep) + sizeof(g_px64) + sizeof(g_px120) + sizeof(g_px240) + sizeof(g_px312) +
          sizeof(g_px360));
static_assert(sizeof(g_keep) + sizeof(g_px64) + sizeof(g_px120) + sizeof(g_px240) +
                      sizeof(g_px312) + sizeof(g_px360) <= 2621440,
              "UI2 app kept pages + cover cache exceed the 2.5 MB RAM budget");

// UI2-SPEC v2 section 3 bar sign/battery layout.

// Dialogs (UI2-SPEC v2).
const int kDlgX = 22, kDlgY = 141, kDlgW = 316, kDlgH = 200;
const int kDlgTouchY = 263, kDlgTouchH = 60;
const int kDlgCancelTouchX = 38, kDlgTouchW = 142;
const int kDlgConfirmTouchX = 180;
// Battery low dialog.
const int kLowX = 22, kLowY = 150, kLowW = 316, kLowH = 184;
const int kLowOkTouchX = 38, kLowOkTouchY = 256, kLowOkTouchW = 284, kLowOkTouchH = 60;

// Round 11 blank first page: a push toward a library list waits at most this
// long (from the tapping push) for its first rows before sliding with loading rows.
const uint32_t kPushWaitMaxMs = 80u;
// A wallpaper page comes with its pictures made: five slices, and some room if the player is busy.
const uint32_t kWallWaitMaxMs = 200u;

// 4x4 Bayer pattern (same as Halo / ui2_draw.cpp).
const uint8_t kBayer4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// Keyboard overlay page/shift state (UI2-owned overlay keyboard).
// page: 0 letters, 1 digits/symbols (123), 2 symbols (#+=); shift is one-shot
// and only exists on the letters page.
struct KbViewState {
  int page = 0;
  bool shift = false;
};
KbViewState g_kb;

// Dark kept page for dialogs (rebuilt whenever the page or dialog changes).
bool g_dark_valid = false;
uint64_t g_dark_serial = 0;
int g_dark_depth = -1;
uint64_t g_dark_marker = 0;

// ---------------------------------------------------------------------------
// Screen table
// ---------------------------------------------------------------------------
const char *const kCatNames[UI2_SCR_COUNT] = {
    "Home",           "Music Menu",     "Artists",       "Albums",
    "Album Artists",  "Songs",          "Genres",        "Folders",
    "Folder",         "Folder Songs",   "Playlists",     "Playlist Songs",
    "Favourites",     "Recently Played","Search",        "Search Results",
    "Queue",          "Now Playing",    "Settings",      "Equalizer",
    "DSD Mode",       "Gain",           "Digital Filter","Balance",
    "Max Volume",     "Gapless",        "Replay Gain",   "Shuffle",
    "Repeat",         "USB Mode",       "Bluetooth",     "Wi-Fi",
    "Sleep Timer",    "Language",       "Storage",       "Library Rescan",
    "About",          "Diagnostics"};

const char *const kCatTitles[UI2_SCR_COUNT] = {
    "",              "Music",          "Artists",       "Albums",
    "Album Artists", "Songs",          "Genres",        "Folders",
    "Folder",        "Folder Songs",   "Playlists",     "Playlist Songs",
    "Favourites",    "Recently Played","Search",        "Search Results",
    "Queue",         "",               "Settings",      "Equalizer",
    "DSD Mode",      "Gain",           "Digital Filter","Balance",
    "Max Volume",    "Gapless",        "Replay Gain",   "Shuffle",
    "Repeat",        "USB Mode",       "Bluetooth",     "Wi-Fi",
    "Sleep Timer",   "Language",       "Storage",       "Library Rescan",
    "About",         "Diagnostics"};

const char *const kInternalNames[UI2_SCR_MAX - UI2_SCR_COUNT] = {
    "Album", "Charging", "Battery Empty", "Empty Library", "Empty Scanning",
    "Empty No Card", "Lock", "Time", "Wallpaper", "Wallpaper Preview", "Clock Face"};

int screen_group_impl(int id) {
  if (id == UI2_SCR_HOME) return UI2_GROUP_HOME;
  if (id >= UI2_SCR_MUSIC_MENU && id <= UI2_SCR_SEARCH_RESULTS) return UI2_GROUP_LIBRARY;
  if (id == UI2_SCR_ALBUM_PAGE) return UI2_GROUP_LIBRARY;
  if (id == UI2_SCR_QUEUE || id == UI2_SCR_NOW_PLAYING) return UI2_GROUP_NOWPLAYING;
  if (id >= UI2_SCR_SETTINGS && id <= UI2_SCR_REPEAT) return UI2_GROUP_SETTINGS;
  if (id >= UI2_SCR_TIME && id <= UI2_SCR_CLOCK_FACE) return UI2_GROUP_SETTINGS;
  if (id >= UI2_SCR_USB && id <= UI2_SCR_DIAG) return UI2_GROUP_MISC;
  if (id >= UI2_SCR_CHARGING && id <= UI2_SCR_LOCK) return UI2_GROUP_MISC;
  return UI2_GROUP_NONE;
}

const Ui2ScreenOps kFallbackOps;

const Ui2ScreenOps *ops_for_screen(int id) {
  if (id == UI2_SCR_WALLPAPER || id == UI2_SCR_WALL_PREVIEW) return ui3_wallpage_ops(id);
  if (id == UI2_SCR_CLOCK_FACE) {
    const Ui2ScreenOps *c = ui3_clock_ops(id);
    return c ? c : &kFallbackOps;
  }
  int g = screen_group_impl(id);
  const Ui2ScreenOps *o = nullptr;
  if (g == UI2_GROUP_HOME) {
    o = ui2_group_home_ops(id);
  } else if (g == UI2_GROUP_LIBRARY) {
    o = ui2_group_library_ops(id);
  } else if (g == UI2_GROUP_NOWPLAYING) {
    o = ui2_group_nowplaying_ops(id);
    if (!o) o = ui2_group_library_ops(id);
  } else if (g == UI2_GROUP_SETTINGS) {
    o = ui2_group_settings_ops(id);
    if (!o) o = ui2_group_misc_ops(id);
  } else if (g == UI2_GROUP_MISC) {
    // 29..37 (USB, BT, Wi-Fi, Sleep, Language, Storage, Rescan, About, Diag)
    // may be owned by either the settings or the misc module.
    o = ui2_group_misc_ops(id);
    if (!o) o = ui2_group_settings_ops(id);
  }
  if (!o) {
    // Last chance: any module may claim an internal or special screen.
    o = ui2_group_home_ops(id);
    if (!o) o = ui2_group_library_ops(id);
    if (!o) o = ui2_group_nowplaying_ops(id);
    if (!o) o = ui2_group_settings_ops(id);
    if (!o) o = ui2_group_misc_ops(id);
  }
  return o ? o : &kFallbackOps;
}

uint32_t bar_flags_impl(int id) {
  switch (id) {
    case UI2_SCR_HOME:
      return UI2_BARF_DARK | UI2_BARF_NO_FILL | UI2_BARF_NO_BACK | UI2_BARF_TIME_CENTER;
    case UI2_SCR_NOW_PLAYING:
    case UI2_SCR_QUEUE:
      return UI2_BARF_DARK | UI2_BARF_TIME_CENTER;
    case UI2_SCR_EQ:
      return UI2_BARF_DARK;
    case UI2_SCR_CHARGING:
    case UI2_SCR_WALL_PREVIEW:
      return UI2_BARF_DARK | UI2_BARF_NO_FILL | UI2_BARF_NO_BACK | UI2_BARF_TIME_CENTER;
    case UI2_SCR_EMPTY_LIBRARY:
    case UI2_SCR_EMPTY_SCANNING:
    case UI2_SCR_EMPTY_NO_CARD:
      return UI2_BARF_NO_PLAY | UI2_BARF_NO_BT;
    case UI2_SCR_BATTERY_EMPTY:
    case UI2_SCR_LOCK:
    case UI2_SCR_CLOCK_FACE:
      return UI2_BARF_DARK | UI2_BARF_NO_FILL | UI2_BARF_NO_BACK | UI2_BARF_NONE;
    default:
      return 0;
  }
}

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// Current Halo draw band (16 rows); every draw helper checks its y range first.
static inline int band_top() { return hb.y < 0 ? 0 : hb.y; }
static inline int band_bottom() {
  const int b = hb.y + hb.rows - 1;
  return b > HALO_H - 1 ? HALO_H - 1 : b;
}
static inline bool band_hits_y(int y0, int y1) { return !(y1 < band_top() || y0 > band_bottom()); }

void copy_str(char *dst, size_t n, const char *src) {
  if (!n) return;
  snprintf(dst, n, "%s", src ? src : "");
}

void anim_step(float &v, bool shown, float dt, float seconds) {
  const float target = shown ? 1.0f : 0.0f;
  if (v == target) return;
  const float step = seconds > 0.0f ? (dt > 0.0f ? dt : 0.0f) / seconds : 1.0f;
  if (v < target) {
    v += step;
    if (v > target) v = target;
  } else {
    v -= step;
    if (v < target) v = target;
  }
}

}  // namespace

const Ui2ScreenOps *ui2_fallback_ops(int) { return &kFallbackOps; }

Ui2App &ui2_app(void) { return g_app; }

const char *ui2_screen_name(int id) {
  if (id < 0) return nullptr;
  if (id < UI2_SCR_COUNT) return kCatNames[id];
  if (id < UI2_SCR_MAX) return kInternalNames[id - UI2_SCR_COUNT];
  return nullptr;
}
int ui2_screen_group(int id) { return screen_group_impl(id); }
uint32_t ui2_screen_bar_flags(int id) { return bar_flags_impl(id); }

// ---------------------------------------------------------------------------
// Weak module entry points (real modules override; build links meanwhile)
// ---------------------------------------------------------------------------
#define UI2_WEAK __attribute__((weak))
UI2_WEAK const Ui2ScreenOps *ui2_group_home_ops(int) { return nullptr; }
UI2_WEAK const Ui2ScreenOps *ui2_group_library_ops(int) { return nullptr; }
UI2_WEAK const Ui2ScreenOps *ui2_group_settings_ops(int) { return nullptr; }
UI2_WEAK const Ui2ScreenOps *ui2_group_nowplaying_ops(int) { return nullptr; }
UI2_WEAK const Ui2ScreenOps *ui2_group_misc_ops(int) { return nullptr; }
UI2_WEAK const Ui2ScreenOps *ui3_clock_ops(int) { return nullptr; }
UI2_WEAK void ui2_group_home_tick(Ui2App &, float) {}
UI2_WEAK void ui2_group_library_tick(Ui2App &, float) {}
UI2_WEAK void ui2_group_settings_tick(Ui2App &, float) {}
UI2_WEAK void ui2_group_nowplaying_tick(Ui2App &, float) {}
UI2_WEAK void ui2_group_misc_tick(Ui2App &, float) {}
UI2_WEAK int ui2_group_home_test_state(Ui2App &, const char *) { return -1; }
UI2_WEAK int ui2_group_library_test_state(Ui2App &, const char *) { return -1; }
UI2_WEAK int ui2_group_settings_test_state(Ui2App &, const char *) { return -1; }
UI2_WEAK int ui2_group_nowplaying_test_state(Ui2App &, const char *) { return -1; }
UI2_WEAK int ui2_group_misc_test_state(Ui2App &, const char *) { return -1; }

// ---------------------------------------------------------------------------
// Small formatting helpers (shared with modules)
// ---------------------------------------------------------------------------
void ui2_fmt_time(char *out, int sec, bool remaining) {
  if (sec < 0) sec = 0;
  int m = sec / 60, s = sec % 60;
  if (remaining)
    snprintf(out, 16, "-%d:%02d", m, s);
  else
    snprintf(out, 16, "%d:%02d", m, s);
}

void ui2_fmt_bytes(char *out, size_t n, uint64_t bytes) {
  const double gib = 1024.0 * 1024.0 * 1024.0;
  const double mib = 1024.0 * 1024.0;
  if (bytes >= (uint64_t)(1024ull * 1024ull * 1024ull))
    snprintf(out, n, "%.1f GB", (double)bytes / gib);
  else if (bytes >= 1024ull * 1024ull)
    snprintf(out, n, "%.1f MB", (double)bytes / mib);
  else if (bytes >= 1024ull)
    snprintf(out, n, "%.1f KB", (double)bytes / 1024.0);
  else
    snprintf(out, n, "%llu B", (unsigned long long)bytes);
}

void ui2_fmt_capacity(char *out, size_t n, uint64_t free_b, uint64_t size_b) {
  if (size_b == 0) {
    copy_str(out, n, "Unavailable");
    return;
  }
  char a[32], b[32];
  ui2_fmt_bytes(a, sizeof(a), free_b);
  ui2_fmt_bytes(b, sizeof(b), size_b);
  snprintf(out, n, "%s free of %s", a, b);
}

void ui2_wrap_text(const HaloFont &f, const char *txt, float maxw, char *l1, size_t n1, char *l2,
                   size_t n2) {
  if (n1) l1[0] = 0;
  if (n2) l2[0] = 0;
  if (!txt || !txt[0] || n1 < 2) return;
  char tmp[128];
  size_t len = strlen(txt);
  if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
  memcpy(tmp, txt, len);
  tmp[len] = 0;
  for (size_t i = 0; i < len; i++)
    if ((unsigned char)tmp[i] < 0x20) tmp[i] = ' ';
  if (len == 0) return;
  if ((float)halo_text_width(f, tmp, 0) <= maxw) {
    size_t c = len < n1 - 1 ? len : n1 - 1;
    memcpy(l1, tmp, c);
    l1[c] = 0;
    return;
  }
  size_t maxfit = 0;
  for (size_t i = 1; i <= len; i++) {
    char save = tmp[i];
    tmp[i] = 0;
    int w = halo_text_width(f, tmp, 0);
    tmp[i] = save;
    if ((float)w <= maxw) maxfit = i;
  }
  if (maxfit < 1) maxfit = 1;
  size_t cut = maxfit;
  for (size_t i = maxfit; i > 0; i--) {
    if (tmp[i - 1] == ' ') {
      cut = i - 1;
      break;
    }
  }
  if (cut < 1) cut = maxfit;
  size_t c1 = cut;
  while (c1 > 0 && tmp[c1 - 1] == ' ') c1--;
  if (c1 > n1 - 1) c1 = n1 - 1;
  memcpy(l1, tmp, c1);
  l1[c1] = 0;
  size_t p = cut;
  while (p < len && tmp[p] == ' ') p++;
  size_t rem = len - p;
  if (n2 > 1) {
    if (rem > n2 - 1) rem = n2 - 1;
    memcpy(l2, tmp + p, rem);
    l2[rem] = 0;
  }
}

const char *ui2_err_label(int rc) {
  switch (rc) {
    case HUI_ERR_ARG: return "Invalid request";
    case HUI_ERR_NOMEM: return "Out of memory";
    case HUI_ERR_IO: return "I/O error";
    case HUI_ERR_CORRUPT: return "Damaged file";
    case HUI_ERR_UNSUPP: return "Not supported";
    case HUI_ERR_NOENT: return "Not found";
    case HUI_ERR_BUSY: return "Busy";
    case HUI_ERR_TIMEOUT: return "Timed out";
    case HUI_ERR_CANCEL: return "Cancelled";
    case HUI_ERR_NOSPC: return "Storage full";
    case HUI_ERR_UNSAFE: return "Unsafe";
    case HUI_ERR_STATE: return "Not ready";
    default: return "Error";
  }
}

float ui2_rubber_inv(float r) {
  const float a = fminf(fabsf(r) / (float)HALO_W, 0.95f);
  const float d = (1.0f / (1.0f - a) - 1.0f) * (float)HALO_W / 0.55f;
  return r < 0.0f ? -d : d;
}

// ---------------------------------------------------------------------------
// Toast state
// ---------------------------------------------------------------------------
void ui2_toast_reset(Ui2App &app) {
  app.toast_active[0] = 0;
  app.toast_until_ms = 0;
  app.toast_showing = false;
  app.toast_qn = 0;
  app.toast_anim = 0.0f;
}

static void toast_start(Ui2App &app, const char *text) {
  copy_str(app.toast_active, sizeof(app.toast_active), text);
  // UI2-SPEC 8/11: toast stays 2 s, then fades out over 6 frames (~100 ms).
  app.toast_until_ms = halo_ms() + 2000u;
  app.toast_showing = app.toast_active[0] != 0;
  app.toast_anim = 1.0f;
}

static void toast_tick(Ui2App &app, float dt) {
  uint32_t now = halo_ms();
  if (!app.toast_showing) {
    app.toast_anim = 0.0f;
    return;
  }
  if ((int32_t)(now - app.toast_until_ms) >= 0) {
    // Fade out over 6 frames (~100 ms); the next queued toast follows.
    app.toast_anim -= dt > 0 ? dt / 0.1f : 1.0f;
    if (app.toast_anim <= 0.0f) {
      app.toast_anim = 0.0f;
      app.toast_showing = false;
      if (app.toast_qn > 0) {
        char next[96];
        copy_str(next, sizeof(next), app.toast_queue[0]);
        if (app.toast_qn > 1)
          memmove(app.toast_queue[0], app.toast_queue[1],
                  (size_t)(app.toast_qn - 1) * sizeof(app.toast_queue[0]));
        app.toast_qn--;
        toast_start(app, next);
      }
    }
  }
}

void ui2_toast_push(Ui2App &app, const char *text) {
  if (!text || !text[0]) return;
  uint32_t now = halo_ms();
  if (app.toast_showing && (int32_t)(now - app.toast_until_ms) < 0) {
    if (app.toast_qn >= 4) {
      memmove(app.toast_queue[0], app.toast_queue[1], 3 * sizeof(app.toast_queue[0]));
      app.toast_qn = 3;
    }
    copy_str(app.toast_queue[app.toast_qn], sizeof(app.toast_queue[0]), text);
    app.toast_qn++;
    return;
  }
  toast_start(app, text);
}

void ui2_toast_push_event(Ui2App &app, hui_event_type type, const char *text, int32_t value) {
  char buf[96];
  if (text && text[0]) {
    snprintf(buf, sizeof(buf), "%s", text);
  } else if (type == HUI_EV_PLAY_ERROR) {
    snprintf(buf, sizeof(buf), "Can't play this file (%d)", (int)value);
  } else if (type == HUI_EV_NOTICE) {
    if (value != 0)
      snprintf(buf, sizeof(buf), "%s (%d)", ui2_err_label((int)value), (int)value);
    else
      copy_str(buf, sizeof(buf), "Notice");
  } else {
    return;
  }
  ui2_toast_push(app, buf);
}

// ---------------------------------------------------------------------------
// Snapshots / settings / actions
// ---------------------------------------------------------------------------
static void refresh_current_track(Ui2App &app) {
  if (app.track_id && hui_get_track(app.track_id, &app.tr) == HUI_OK) {
    app.has_track = true;
  } else {
    app.has_track = false;
    memset(&app.tr, 0, sizeof(app.tr));
  }
}

void ui2_refresh_track(Ui2App &app) { refresh_current_track(app); }

void ui2_refresh_playback(Ui2App &app) {
  hui_get_playback(&app.pb);
  hui_get_live_info(&app.live);
  if (app.pb.track_id != app.track_id) {
    app.track_id = app.pb.track_id;
    app.np_time = 0.0f;
    refresh_current_track(app);
  } else if (!app.track_id) {
    app.has_track = false;
    memset(&app.tr, 0, sizeof(app.tr));
  } else if (!app.has_track) {
    refresh_current_track(app);
  }
}

void ui2_refresh_services(Ui2App &app) {
  hui_get_caps(&app.caps);
  hui_get_services(&app.services);
  app.services_last_ms = halo_ms();
}

void ui2_poll_diag(Ui2App &app, bool force, uint32_t interval_ms) {
  uint32_t now = halo_ms();
  if (!force && app.diag_primed && (uint32_t)(now - app.diag_last_ms) < interval_ms) return;
  halo_diag_read(&app.diag);
  app.diag_last_ms = now;
  app.diag_primed = true;
}

bool ui2_setting_force_disabled(const Ui2App &app, uint8_t id) {
  const hui_setting_def *d = hui_get_setting_def(id);
  if (!d || d->disabled) return true;
  if (id == HUI_SET_USB_MODE &&
      !(app.caps.usb_storage || app.caps.usb_dac || app.caps.usb_charge))
    return true;
  if ((id == HUI_SET_BT_ON || id == HUI_SET_BT_CODEC) && !app.caps.bt) return true;
  if (id == HUI_SET_WIFI_ON && !app.caps.wifi) return true;
  return false;
}

const char *ui2_setting_disabled_note(const Ui2App &app, uint8_t id, const char *fallback) {
  (void)app;
  const hui_setting_def *d = hui_get_setting_def(id);
  if (d && d->note && d->note[0]) return d->note;
  return fallback;
}

void ui2_format_slider_value(const hui_setting_def *d, int v, char *out, size_t n) {
  const char *unit = (d && d->unit) ? d->unit : "";
  if (strcmp(unit, "0.1 dB") == 0) {
    if (v > 0)
      snprintf(out, n, "+%.1f dB", v / 10.0f);
    else
      snprintf(out, n, "%.1f dB", v / 10.0f);
  } else if (strcmp(unit, "dB") == 0) {
    if (v > 0)
      snprintf(out, n, "+%d dB", v);
    else
      snprintf(out, n, "%d dB", v);
  } else if (strcmp(unit, "%") == 0) {
    snprintf(out, n, "%d%%", v);
  } else if (unit[0]) {
    snprintf(out, n, "%d %s", v, unit);
  } else {
    snprintf(out, n, "%d", v);
  }
}

void ui2_setting_value_text(const Ui2App &app, uint8_t id, char *out, size_t n) {
  const hui_setting_def *d = hui_get_setting_def(id);
  if (!d) {
    copy_str(out, n, "Unavailable");
    return;
  }
  int32_t v = hui_setting_get(id);
  if (ui2_setting_force_disabled(app, id) || v == HUI_VALUE_INVALID) {
    copy_str(out, n, "Unavailable");
    return;
  }
  if (id == HUI_SET_RESCAN) {
    copy_str(out, n, v ? "Running" : "Idle");
    return;
  }
  if (d->kind == HUI_SET_TOGGLE) {
    copy_str(out, n, v ? "On" : "Off");
    return;
  }
  if (d->kind == HUI_SET_CHOICE) {
    if (d->options && v >= 0 && v < (int)d->option_count)
      copy_str(out, n, d->options[v]);
    else
      copy_str(out, n, "Unavailable");
    return;
  }
  if (d->kind == HUI_SET_SLIDER) {
    ui2_format_slider_value(d, (int)v, out, n);
    return;
  }
  out[0] = 0;
}

void ui2_apply_setting(Ui2App &app, uint8_t id, int32_t value) {
  if (ui2_setting_force_disabled(app, id)) return;
  if (id == HUI_SET_SHUFFLE) {
    hui_set_shuffle(value ? 1 : 0);
    hui_setting_set(id, value ? 1 : 0);
  } else if (id == HUI_SET_REPEAT) {
    hui_set_repeat((hui_repeat)value);
    hui_setting_set(id, value);
  } else {
    hui_setting_set(id, value);
  }
}

float ui2_max_volume_frac(const Ui2App &app) {
  (void)app;
  int32_t mv = hui_setting_get(HUI_SET_VOLUME_MAX);
  if (mv == HUI_VALUE_INVALID || mv < 0 || mv > 100) return 1.0f;
  return (float)mv / 100.0f;
}

void ui2_do_play_list(Ui2App &app, uint32_t handle, int row, int shuffle) {
  if (handle) hui_play_list(handle, row, shuffle);
  ui2_refresh_playback(app);
}

void ui2_do_play_item(Ui2App &app, hui_lib_kind kind, uint32_t id, int shuffle) {
  hui_play_item(kind, id, shuffle);
  ui2_refresh_playback(app);
}

void ui2_do_toggle_play(Ui2App &app) {
  hui_toggle();
  ui2_refresh_playback(app);
}

void ui2_do_next(Ui2App &app) {
  hui_next();
  app.np_time = 0.0f;
  ui2_refresh_playback(app);
}

void ui2_do_prev(Ui2App &app) {
  hui_prev();
  app.np_time = 0.0f;
  ui2_refresh_playback(app);
}

void ui2_do_seek(Ui2App &app, int64_t ms) {
  hui_seek(ms);
  app.np_time = 0.0f;
  ui2_refresh_playback(app);
}

void ui2_do_set_volume(Ui2App &app, int pct, bool show_panel) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  hui_set_volume(pct);
  ui2_refresh_playback(app);
  Ui2Page *top = ui2_nav_top();
  bool on_np = top && top->screen == UI2_SCR_NOW_PLAYING;
  if (show_panel && !on_np) {
    app.volume_panel_shown = true;
    app.volume_panel_until_ms = halo_ms() + 2000u;
    app.volume_panel_anim = 1.0f;
  }
  app.test_volume_frac = (float)app.pb.volume / 100.0f;
}

void ui2_do_volume_step(Ui2App &app, int delta, bool show_panel) {
  ui2_do_set_volume(app, (int)app.pb.volume + delta, show_panel);
}

void ui2_do_toggle_shuffle(Ui2App &app) {
  int on = app.pb.shuffle ? 0 : 1;
  hui_set_shuffle(on);
  hui_setting_set(HUI_SET_SHUFFLE, on);
  ui2_refresh_playback(app);
}

void ui2_do_cycle_repeat(Ui2App &app) {
  hui_repeat r = (hui_repeat)(((int)app.pb.repeat + 1) % 3);
  hui_set_repeat(r);
  hui_setting_set(HUI_SET_REPEAT, (int)r);
  ui2_refresh_playback(app);
}

void ui2_do_toggle_favorite(Ui2App &app, uint32_t track_id) {
  uint32_t id = track_id ? track_id : app.track_id;
  if (!id) return;
  hui_track t;
  if (hui_get_track(id, &t) == HUI_OK) {
    hui_set_favorite(id, t.favorite ? 0 : 1);
    if (id == app.track_id) refresh_current_track(app);
  }
}

void ui2_do_queue_jump(Ui2App &app, int index) {
  hui_queue_jump(index);
  ui2_refresh_playback(app);
}

// ---------------------------------------------------------------------------
// Lyrics cache
// ---------------------------------------------------------------------------
void ui2_lyrics_capture(Ui2App &app, int count) {
  if (count > 128) count = 128;
  int stored = 0;
  for (int i = 0; i < count; i++) {
    int64_t ms = -1;
    char text[96];
    text[0] = 0;
    if (hui_lyrics_line(i, &ms, text, sizeof(text)) != HUI_OK) break;
    app.lyrics_ms[i] = ms;
    copy_str(app.lyrics_text[i], sizeof(app.lyrics_text[i]), text);
    stored++;
  }
  app.lyrics_count = stored;
  app.lyrics_state = stored > 0 ? 2 : 4;
}

void ui2_lyrics_start(Ui2App &app) {
  app.lyrics_track = app.track_id;
  app.lyrics_count = 0;
  if (!app.has_track || !app.track_id) {
    app.lyrics_state = 5;
    return;
  }
  if (!app.tr.has_lyrics) {
    app.lyrics_state = 3;
    return;
  }
  app.lyrics_state = 1;
  int rc = hui_lyrics_load(app.track_id);
  if (rc < 0) app.lyrics_state = 4;
}

int ui2_lyrics_current_line(const Ui2App &app, int64_t pos_ms) {
  bool any_timed = false;
  int cur = -1;
  for (int i = 0; i < app.lyrics_count; i++) {
    if (app.lyrics_ms[i] < 0) continue;
    any_timed = true;
    if (app.lyrics_ms[i] <= pos_ms) cur = i;
  }
  if (!any_timed) return -1;
  if (cur < 0) cur = 0;
  return cur;
}

// ---------------------------------------------------------------------------
// Overlays: confirm, battery low, keyboard
// ---------------------------------------------------------------------------
bool ui2_confirm_is_open(const Ui2App &app) {
  return app.confirm_action != UI2_CONFIRM_NONE || app.confirm_anim > 0.0f;
}

void ui2_confirm_open(Ui2App &app, int action) {
  if (action == UI2_CONFIRM_POWER_OFF && app.power_err_rc != 0) return;
  if (action == UI2_CONFIRM_REBOOT && app.reboot_err_rc != 0) return;
  if (action == UI2_CONFIRM_RESET_SETTINGS && app.reset_err_rc != 0) return;
  app.confirm_action = action;
  app.confirm_shown_action = action;
  app.confirm_err_rc = 0;
  app.arm_confirm = 0;
  app.confirm_serial++;
  app.confirm_anim = 0.0f;
}

void ui2_confirm_close(Ui2App &app) {
  app.confirm_action = UI2_CONFIRM_NONE;
  app.arm_confirm = 0;
}

bool ui2_battery_low_is_open(const Ui2App &app) {
  return app.battery_low_open || app.battery_low_anim > 0.0f;
}

void ui2_battery_low_show(Ui2App &app, int pct) {
  if (pct < 0) pct = 0;
  app.battery_low_pct = pct;
  app.battery_low_open = true;
  app.battery_low_anim = 0.0f;
  app.battery_low_until_ms = halo_ms() + 8000u;
  app.battery_low_arm = 0;
}

void ui2_battery_low_close(Ui2App &app) {
  app.battery_low_open = false;
  app.battery_low_arm = 0;
}

bool ui2_overlay_modal(const Ui2App &app) {
  return ui2_confirm_is_open(app) || ui2_battery_low_is_open(app) || app.kb_open;
}

void ui2_keyboard_open(Ui2App &app, const char *title, const char *initial, int max_len,
                       Ui2KeyboardDone done) {
  copy_str(app.kb_title, sizeof(app.kb_title), title ? title : "");
  copy_str(app.kb_text, sizeof(app.kb_text), initial ? initial : "");
  copy_str(app.kb_initial, sizeof(app.kb_initial), initial ? initial : "");
  app.kb_max = max_len < 1 ? 1 : (max_len > (int)sizeof(app.kb_text) - 1 ? (int)sizeof(app.kb_text) - 1 : max_len);
  if ((int)strlen(app.kb_text) > app.kb_max) app.kb_text[app.kb_max] = 0;
  app.kb_done = done;
  app.kb_arm = -1;
  app.kb_icon[0] = 0;
  app.kb_heading[0] = 0;
  app.kb_hint[0] = 0;
  app.kb_open = true;
  app.kb_serial++;
  app.dirty = true;
  g_kb = KbViewState{};
}

void ui2_keyboard_close(Ui2App &app) {
  if (!app.kb_open) return;
  app.kb_open = false;
  app.kb_arm = -1;
  app.kb_done = nullptr;
  app.kb_icon[0] = 0;
  app.kb_heading[0] = 0;
  app.kb_hint[0] = 0;
  app.dirty = true;
  g_kb = KbViewState{};
}

bool ui2_keyboard_is_open(const Ui2App &app) { return app.kb_open; }
const char *ui2_keyboard_text(const Ui2App &app) { return app.kb_text; }

void ui2_keyboard_set_icon(Ui2App &app, const char *icon_name) {
  char tmp[sizeof(app.kb_icon)];
  copy_str(tmp, sizeof(tmp), icon_name ? icon_name : "");
  if (strcmp(tmp, app.kb_icon) == 0) return;
  copy_str(app.kb_icon, sizeof(app.kb_icon), tmp);
  app.dirty = true;
}

void ui2_keyboard_set_heading(Ui2App &app, const char *heading, const char *hint) {
  char h1[sizeof(app.kb_heading)];
  char h2[sizeof(app.kb_hint)];
  copy_str(h1, sizeof(h1), heading ? heading : "");
  copy_str(h2, sizeof(h2), hint ? hint : "");
  if (strcmp(h1, app.kb_heading) == 0 && strcmp(h2, app.kb_hint) == 0) return;
  copy_str(app.kb_heading, sizeof(app.kb_heading), h1);
  copy_str(app.kb_hint, sizeof(app.kb_hint), h2);
  app.dirty = true;
}

// ---------------------------------------------------------------------------
// Kept pages / cover cache
// ---------------------------------------------------------------------------
void ui2_kept_invalidate() {
  // Nothing cached flag-wise yet; the app sets trans_kept_ready=false.
}

int ui2_kept_memory_bytes() { return kAppRamBytes; }
const uint16_t *ui2_kept_pixels(int slot) {
  if (slot < 0 || slot >= UI2_KEEP_COUNT) return nullptr;
  return g_keep[slot];
}

void ui2_kept_render(Ui2App &app, int slot, Ui2Page &page) {
  if (slot < 0 || slot >= UI2_KEEP_COUNT) return;
  uint16_t *dst = g_keep[slot];
  memset(dst, 0, (size_t)HALO_W * HALO_H * sizeof(uint16_t));
  HaloBand saved = hb;
  const Ui2ScreenOps *ops = ops_for_screen(page.screen);
  for (int y = 0; y < HALO_H; y += 16) {
    int rows = HALO_H - y;
    if (rows > 16) rows = 16;
    hb.buf = dst + (size_t)y * HALO_W;
    hb.y = y;
    hb.rows = rows;
    hb.x0 = 0;
    hb.x1 = HALO_W - 1;
    hb.bx = 0;
    hb.w = HALO_W;
    if (ops && ops->draw) ops->draw(app, page);
  }
  hb = saved;
}

// Multiply one RGB565 pixel by level/256 and quantise to 5/6/5 with the fixed
// 4x4 pattern applied last (UI2-SPEC section 7 / DRAW-BUDGET section 5).
static inline uint16_t dim_pixel565(uint16_t c, int x, int y, int level) {
  if (level >= 256) return (uint16_t)HALO_PX(c);
  if (level <= 0) return 0;
  const int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
  const int r8 = (r << 3) | (r >> 2);
  const int g8 = (g << 2) | (g >> 4);
  const int b8 = (b << 3) | (b >> 2);
  // floor(c * LEV + (B + 0.5) / 16), scaled by 32 * 255 * 256.
  const int d = (2 * (int)kBayer4[y & 3][x & 3] + 1) * 2040;  // (2B+1)/32 * 65280
  int rr = (r8 * level * 31 + d) / 65280;
  int gg = (g8 * level * 63 + d) / 65280;
  int bb = (b8 * level * 31 + d) / 65280;
  if (rr > 31) rr = 31;
  if (gg > 63) gg = 63;
  if (bb > 31) bb = 31;
  if (rr < 0) rr = 0;
  if (gg < 0) gg = 0;
  if (bb < 0) bb = 0;
  return HALO_PX((uint16_t)((rr << 11) | (gg << 5) | bb));
}

void ui2_kept_dim(Ui2App &app, int dst, int src, int level) {
  (void)app;
  if (dst < 0 || dst >= UI2_KEEP_COUNT || src < 0 || src >= UI2_KEEP_COUNT) return;
  const uint16_t *s = g_keep[src];
  uint16_t *d = g_keep[dst];
  for (int y = 0; y < HALO_H; y++) {
    const uint16_t *sr = s + y * HALO_W;
    uint16_t *dr = d + y * HALO_W;
    for (int x = 0; x < HALO_W; x++) dr[x] = level >= 256 ? sr[x] : dim_pixel565(sr[x], x, y, level);
  }
}

// dim_pixel565 for one level, all 16 places of the pattern and all channel values: three divisions per pixel were 10 ms a page.
struct DimTable {
  int level;
  uint8_t five[16][32], six[16][64];
};
static const DimTable &dim_table(int level) {
  static DimTable t = {-1, {}, {}};
  if (t.level == level) return t;
  t.level = level;
  for (int p = 0; p < 16; p++) {
    for (int v = 0; v < 32; v++) t.five[p][v] = (uint8_t)(dim_pixel565((uint16_t)v, p & 3, p >> 2, level) & 31);
    for (int v = 0; v < 64; v++) t.six[p][v] = (uint8_t)(dim_pixel565((uint16_t)(v << 5), p & 3, p >> 2, level) >> 5 & 63);
  }
  return t;
}

// Blit kept page at (dx,dy) with optional brightness level (0..256).
static void kept_blit(int slot, int dx, int dy, int level) {
  if (slot < 0 || slot >= UI2_KEEP_COUNT) return;
  const uint16_t *src = g_keep[slot];
  const int y0 = hb.y < 0 ? 0 : hb.y;
  const int y1 = hb.y + hb.rows - 1 > HALO_H - 1 ? HALO_H - 1 : hb.y + hb.rows - 1;
  const int bx0 = hb.x0 < 0 ? 0 : hb.x0;
  const int bx1 = hb.x1 > HALO_W - 1 ? HALO_W - 1 : hb.x1;
  for (int y = y0; y <= y1; y++) {
    int sy = y - dy;
    if (sy < 0 || sy >= HALO_H) continue;
    const uint16_t *sr = src + sy * HALO_W;
    uint16_t *dr = hb.buf + (y - hb.y) * hb.w - hb.bx;
    int x0 = bx0, x1 = bx1;
    if (dx > 0 && x0 < dx) x0 = dx;
    if (dx < 0 && x1 >= HALO_W + dx) x1 = HALO_W + dx - 1;
    if (x0 > x1) continue;
    if (level >= 256) {
      ui2_copy_px(dr + x0, sr + (x0 - dx), x1 - x0 + 1);
    } else {
      const DimTable &t = dim_table(level);
      for (int x = x0; x <= x1; x++) {
        const uint32_t c = sr[x - dx];
        const int p = (y & 3) << 2 | (x & 3);
        dr[x] = (uint16_t)(t.five[p][c >> 11] << 11 | t.six[p][c >> 5 & 63] << 5 | t.five[p][c & 31]);
      }
    }
  }
}

void ui2_kept_draw(int slot, int dx, int dy, int level) { kept_blit(slot, dx, dy, level); }

// The same, only for columns x0..x1 of the screen: the rest will be covered.
static void kept_blit_part(int slot, int dx, int level, int x0, int x1) {
  const HaloBand saved = hb;
  if (hb.x0 < x0) hb.x0 = x0;
  if (hb.x1 > x1) hb.x1 = x1;
  if (hb.x0 <= hb.x1) kept_blit(slot, dx, 0, level);
  hb = saved;
}

void ui2_kept_draw_scaled(int slot, int dst_x, int dst_y, int dst_w, int dst_h) {
  if (slot < 0 || slot >= UI2_KEEP_COUNT || dst_w <= 0 || dst_h <= 0) return;
  const uint16_t *src = g_keep[slot];
  const int y0 = hb.y < 0 ? 0 : hb.y;
  const int y1 = hb.y + hb.rows - 1 > HALO_H - 1 ? HALO_H - 1 : hb.y + hb.rows - 1;
  const int bx0 = hb.x0 < 0 ? 0 : hb.x0;
  const int bx1 = hb.x1 > HALO_W - 1 ? HALO_W - 1 : hb.x1;
  int y0c = y0 < dst_y ? dst_y : y0;
  int y1c = y1 > dst_y + dst_h - 1 ? dst_y + dst_h - 1 : y1;
  int x0c = bx0 < dst_x ? dst_x : bx0;
  int x1c = bx1 > dst_x + dst_w - 1 ? dst_x + dst_w - 1 : bx1;
  if (x0c > x1c || y0c > y1c) return;
  static uint16_t from[HALO_W];  // source column of each target column: a division per pixel is far too slow
  static int from_w;
  if (from_w != dst_w && dst_w <= HALO_W) {
    from_w = dst_w;
    for (int i = 0; i < dst_w; i++) from[i] = (uint16_t)(i * HALO_W / dst_w);
  }
  for (int y = y0c; y <= y1c; y++) {
    int sy = ((y - dst_y) * HALO_H) / dst_h;
    if (sy >= HALO_H) sy = HALO_H - 1;
    const uint16_t *sr = src + sy * HALO_W;
    uint16_t *dr = hb.buf + (y - hb.y) * hb.w - hb.bx;
    if (dst_w <= HALO_W) {
      const uint16_t *f = from + (x0c - dst_x);
      for (int x = x0c; x <= x1c; x++) dr[x] = sr[*f++];
      continue;
    }
    for (int x = x0c; x <= x1c; x++) {
      int sx = ((x - dst_x) * HALO_W) / dst_w;
      if (sx >= HALO_W) sx = HALO_W - 1;
      dr[x] = sr[sx];
    }
  }
}

void ui2_cover_cache_reset() {
  memset(g_c64, 0, sizeof(g_c64));
  memset(g_c120, 0, sizeof(g_c120));
  memset(g_c240, 0, sizeof(g_c240));
  memset(g_c312, 0, sizeof(g_c312));
  memset(g_c360, 0, sizeof(g_c360));
  g_cover_stamp = 0;
}

static const uint16_t *cover_cache_impl(CoverSlot *slots, uint16_t *px, int count, int sz,
                                        uint32_t art) {
  int free_i = -1, oldest_i = 0;
  uint32_t oldest = 0xFFFFFFFFu;
  for (int i = 0; i < count; i++) {
    if (slots[i].valid && slots[i].art == art) {
      slots[i].stamp = ++g_cover_stamp;
      return px + (size_t)i * sz * sz;
    }
    if (!slots[i].valid && free_i < 0) free_i = i;
    if (slots[i].stamp < oldest) {
      oldest = slots[i].stamp;
      oldest_i = i;
    }
  }
  const uint16_t *src = hui_art(art, sz);
  if (!src) return nullptr;
  const int slot = free_i >= 0 ? free_i : oldest_i;
  memcpy(px + (size_t)slot * sz * sz, src, (size_t)sz * sz * sizeof(uint16_t));
  slots[slot].valid = true;
  slots[slot].art = art;
  slots[slot].stamp = ++g_cover_stamp;
  return px + (size_t)slot * sz * sz;
}

const uint16_t *ui2_cover_get(Ui2App &app, uint32_t art, int px) {
  (void)app;
  if (!art) return nullptr;
  switch (px) {
    case 64: return cover_cache_impl(g_c64, &g_px64[0][0], 12, 64, art);
    case 120: return cover_cache_impl(g_c120, &g_px120[0][0], 4, 120, art);
    case 240: return cover_cache_impl(g_c240, &g_px240[0][0], 1, 240, art);
    case 312: return cover_cache_impl(g_c312, &g_px312[0][0], 1, 312, art);
    case 360: return cover_cache_impl(g_c360, &g_px360[0][0], 1, 360, art);
    default: return nullptr;
  }
}

// ---------------------------------------------------------------------------
// Packed UI2 art lookup (ui2_art2 zero-copy views)
// ---------------------------------------------------------------------------
const Ui2Pic *ui2_app_pic(const char *name) {
  if (!name || !name[0]) return nullptr;
  // ui2_art2_init is idempotent (direct views are ready statically).
  static bool art_ready = false;
  if (!art_ready) {
    ui2_art2_init();
    art_ready = true;
  }
  return ui2_pic(name);
}

const Ui2Pic *ui2_app_pic_any(const char *const *names, int count) {
  if (!names) return nullptr;
  for (int i = 0; i < count; i++) {
    const Ui2Pic *p = ui2_app_pic(names[i]);
    if (p && !ui2_pic_empty(*p)) return p;
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// Generic list helpers
// ---------------------------------------------------------------------------
void ui2_list_set_count(Ui2List &l, int n, bool preserve_scroll) {
  if (l.row_h < 1) l.row_h = 64;
  if (l.top_y < 0) l.top_y = 32;
  const float row_h = (float)l.row_h;
  const float content_y = (float)l.top_y;
  const float old_scroll = l.list.scroll;
  const bool had = l.list_ready;
  const bool finger_owned = halo_finger.down && halo_finger.owner == &l.list;
  int rows = n < 1 ? 1 : n;
  l.count = n < 0 ? 0 : n;
  float h = (float)rows * row_h;
  float bottom = (h < (float)HALO_H - content_y) ? content_y + h : (float)HALO_H;
  halo_list_init(l.list, &h, 1, content_y, bottom, false);
  l.list.edge = 1.0f;
  l.list.gap = 0.0f;
  l.list.width = 0.0f;
  l.list_ready = true;
  if (preserve_scroll && had) {
    float min_scroll = (h > (float)HALO_H - content_y) ? (float)HALO_H - h : content_y;
    float scroll = clampf(old_scroll, min_scroll, content_y);
    l.list.scroll = scroll;
    l.list.last = scroll;
    if (finger_owned) {
      if (scroll > content_y)
        l.list.g_start = content_y + ui2_rubber_inv(scroll - content_y);
      else if (scroll < min_scroll)
        l.list.g_start = min_scroll + ui2_rubber_inv(scroll - min_scroll);
      else
        l.list.g_start = scroll;
      l.list.g_ref = halo_finger.y;
      l.list.back_on = false;
      l.list.flinging = false;
      l.list.fling_v = 0.0f;
    } else {
      l.list.fling_v = 0.0f;
      l.list.flinging = false;
      l.list.back_on = false;
    }
  }
}

void ui2_list_close(Ui2List &l) {
  if (l.open && l.handle) hui_list_close(l.handle);
  l.handle = 0;
  l.open = false;
  l.answered = false;
  l.error = 0;
  l.count = 0;
}

void ui2_list_open(Ui2App &app, Ui2List &l, const hui_query &q) {
  (void)app;
  ui2_list_close(l);
  l.query = q;
  l.handle = hui_list_open(&q);
  l.open = l.handle != 0;
  l.answered = !l.open;
  l.error = l.open ? 0 : HUI_ERR_NOMEM;
  ui2_list_set_count(l, 0, false);
}

void ui2_list_on_event(Ui2App &app, Ui2List &l, const hui_event &ev) {
  (void)app;
  if (ev.type != HUI_EV_LIST || !l.open || !l.handle || l.handle != ev.id) return;
  l.answered = true;
  if (ev.value < 0) {
    l.error = ev.value;
    ui2_list_set_count(l, 0, true);
  } else {
    l.error = 0;
    ui2_list_set_count(l, ev.value, true);
  }
}

void ui2_list_ensure_ready(Ui2App &app, Ui2List &l) {
  (void)app;
  if (!l.open || !l.handle || l.answered) return;
  if (hui_list_ready(l.handle)) {
    l.answered = true;
    l.error = 0;
    ui2_list_set_count(l, hui_list_count(l.handle), true);
  }
}

bool ui2_list_row(Ui2List &l, int row, hui_row *out) {
  memset(out, 0, sizeof(*out));
  if (!l.open || !l.handle) return false;
  return hui_list_rows(l.handle, row, 1, out) == 1;
}

// Forward decls for nav/overlays used below.
Ui2Page *ui2_nav_top() {
  if (g_app.depth < 0) return nullptr;
  return &g_app.pages[g_app.depth];
}

Ui2Page *ui2_nav_at(int depth) {
  if (depth < 0 || depth > g_app.depth) return nullptr;
  return &g_app.pages[depth];
}

int ui2_nav_depth() { return g_app.depth; }

static void page_close_ui(Ui2Page &page) {
  const Ui2ScreenOps *ops = ops_for_screen(page.screen);
  if (ops && ops->leave) ops->leave(g_app, page);
  ui2_list_close(page.list);
}

// ---------------------------------------------------------------------------
// Fallback screen ops (draw a readable placeholder for modules not yet linked)
// ---------------------------------------------------------------------------
static void fallback_draw(Ui2App &app, Ui2Page &page) {
  (void)app;
  // Black page with the screen name centered (module pending).
  ui2_fill(0, 0, HALO_W - 1, HALO_H - 1, 0x101418);
  if (!band_hits_y(190, 265)) return;
  const HaloFont *f17 = ui2_font("bold19");
  const HaloFont *f15 = ui2_font("reg16");
  char msg[96];
  const char *nm = ui2_screen_name(page.screen);
  snprintf(msg, sizeof(msg), "%s", nm ? nm : "Screen");
  if (f17) ui2_text(*f17, msg, 180, 220, 0xFFFFFF, UI2_TEXT_SHADOW, 1, 0, -1, 0.0f, 0, 0.35f);
  if (f15) ui2_text(*f15, "screen module not linked", 180, 248, 0xB4B9C0, UI2_TEXT_PLAIN, 1);
}

// ---------------------------------------------------------------------------
// Navigation transitions
// ---------------------------------------------------------------------------
// A library page whose query list is still unanswered must not be slid in blank.
static bool page_rows_pending(const Ui2Page &page) {
  if (ui3_wallpage_pending(page)) return true;  // the same for a page whose wallpapers are still being made
  return page.group == UI2_GROUP_LIBRARY && page.list.open && page.list.handle != 0 &&
         !page.list.answered;
}

static void clear_parent_pressed_row(Ui2App &app) {
  if (app.depth > 0) app.pages[app.depth - 1].pressed_row = -1;
}

static void cancel_push_wait(Ui2App &app, bool clear_pressed) {
  if (!app.push_wait) return;
  app.push_wait = false;
  app.push_wait_t0_ms = 0;
  if (clear_pressed) clear_parent_pressed_row(app);
}

void ui2_nav_finish_transition() {
  Ui2App &app = g_app;
  if (app.push_wait) {
    cancel_push_wait(app, true);
    if (app.trans_mode == UI2_TRANS_NONE) {
      app.dirty = true;
      halo_damage_all();
      return;
    }
  }
  if (app.trans_mode == UI2_TRANS_NONE) return;
  const int mode = app.trans_mode;
  app.trans_mode = UI2_TRANS_NONE;
  app.trans_t = 0.0f;
  app.trans_kept_ready = false;
  app.back_drag_active = false;
  clear_parent_pressed_row(app);
  if (mode == UI2_TRANS_POP && app.trans_finish_pop && app.depth > 0) {
    page_close_ui(app.pages[app.depth]);
    app.pages[app.depth] = Ui2Page{};
    app.depth--;
  }
  halo_damage_all();
  app.dirty = true;
}

static void start_push_transition(Ui2App &app, int parent_screen, int child_screen) {
  if (!app.transitions_enabled) return;
  app.trans_mode = UI2_TRANS_PUSH;
  app.trans_t = 0.0f;
  app.trans_dur = parent_screen == UI2_SCR_HOME ? 0.270f : 0.300f;
  app.trans_zoom = parent_screen == UI2_SCR_HOME;
  app.trans_parent_home = parent_screen == UI2_SCR_HOME;
  app.trans_start_dx = 0.0f;
  app.trans_finish_pop = false;
  app.trans_kept_ready = false;
  app.home_flyin_active = false;
  (void)child_screen;
}

static void start_pop_transition(Ui2App &app, float start_dx, float dur, bool finish_pop,
                                 bool kept_ready) {
  (void)start_dx;
  if (!app.transitions_enabled) {
    if (finish_pop && app.depth > 0) {
      page_close_ui(app.pages[app.depth]);
      app.pages[app.depth] = Ui2Page{};
      app.depth--;
      halo_damage_all();
    }
    app.trans_mode = UI2_TRANS_NONE;
    return;
  }
  app.trans_mode = UI2_TRANS_POP;
  app.trans_t = 0.0f;
  app.trans_start_dx = start_dx;
  app.trans_dur = dur;
  app.trans_finish_pop = finish_pop;
  app.trans_zoom = false;
  app.trans_parent_home = app.depth > 0 && app.pages[app.depth - 1].screen == UI2_SCR_HOME;
  app.trans_kept_ready = kept_ready;
  // trans_t used as progress 0..1; target stored in trans_zoom? use trans_parent_home only.
  // Target dx is recovered from trans_finish_pop: finish -> W, cancel -> 0.
  app.dirty = true;
}

int ui2_nav_push(int screen, const Ui2Launch *launch, bool animate) {
  Ui2App &app = g_app;
  if (screen < 0 || screen >= UI2_SCR_MAX) return -1;
  if (app.depth + 1 >= UI2_MAX_DEPTH) return -1;
  if (app.trans_mode != UI2_TRANS_NONE) ui2_nav_finish_transition();
  if (app.push_wait) cancel_push_wait(app, true);
  if (app.kb_open) ui2_keyboard_close(app);
  const int parent_screen = app.depth >= 0 ? app.pages[app.depth].screen : -1;
  const int idx = ++app.depth;
  Ui2Page &p = app.pages[idx];
  p = Ui2Page{};
  p.screen = screen;
  p.group = screen_group_impl(screen);
  if (launch) p.launch = *launch;
  if (p.launch.title[0]) {
    copy_str(p.title, sizeof(p.title), p.launch.title);
  } else if (screen < UI2_SCR_COUNT) {
    copy_str(p.title, sizeof(p.title), kCatTitles[screen]);
  } else {
    copy_str(p.title, sizeof(p.title), kInternalNames[screen - UI2_SCR_COUNT]);
  }
  const Ui2ScreenOps *ops = ops_for_screen(screen);
  if (ops && ops->enter) ops->enter(app, p);
  app.test_home_pressed = -1;
  if (animate && app.transitions_enabled && page_rows_pending(p)) {
    // Wait for the first rows (max 80 ms) before sliding; draw stays on the parent.
    app.push_wait = true;
    app.push_wait_t0_ms = halo_ms();
    app.trans_mode = UI2_TRANS_NONE;
    app.trans_t = 0.0f;
    app.trans_kept_ready = false;
  } else if (animate) {
    app.push_wait = false;
    app.push_wait_t0_ms = 0;
    start_push_transition(app, parent_screen, screen);
    if (app.trans_mode == UI2_TRANS_NONE) clear_parent_pressed_row(app);
  } else {
    app.push_wait = false;
    app.push_wait_t0_ms = 0;
    app.trans_mode = UI2_TRANS_NONE;
    clear_parent_pressed_row(app);
  }
  app.dirty = true;
  halo_damage_all();
  return 0;
}

int ui2_nav_push_library(int screen, hui_lib_kind kind, hui_lib_kind parent_kind, uint32_t parent,
                         const char *search, const char *title, bool animate) {
  Ui2Launch l;
  l.kind = kind;
  l.parent_kind = parent_kind;
  l.parent = parent;
  if (title) copy_str(l.title, sizeof(l.title), title);
  if (search) copy_str(l.search, sizeof(l.search), search);
  l.query.kind = kind;
  l.query.parent_kind = parent_kind;
  l.query.parent = parent;
  l.query.sort = HUI_SORT_NAME;
  if (search) copy_str(l.query.search, sizeof(l.query.search), search);
  l.has_query = true;
  return ui2_nav_push(screen, &l, animate);
}

void ui2_nav_pop(bool animate) {
  Ui2App &app = g_app;
  if (app.depth <= 0) return;
  if (app.kb_open) ui2_keyboard_close(app);
  if (app.push_wait) {
    // Pop while the child is still waiting: drop it cleanly, parent stays shown.
    cancel_push_wait(app, true);
    page_close_ui(app.pages[app.depth]);
    app.pages[app.depth] = Ui2Page{};
    app.depth--;
    app.trans_mode = UI2_TRANS_NONE;
    app.trans_t = 0.0f;
    app.trans_kept_ready = false;
    app.dirty = true;
    halo_damage_all();
    return;
  }
  if (app.trans_mode != UI2_TRANS_NONE) ui2_nav_finish_transition();
  if (app.depth <= 0) return;  // the slide that just ended had closed the last page
  const bool parent_home = app.depth >= 1 && app.pages[app.depth - 1].screen == UI2_SCR_HOME;
  if (animate && app.transitions_enabled) {
    start_pop_transition(app, 0.0f, parent_home ? 0.20f : 0.30f, true, false);
    halo_damage_all();
  } else {
    page_close_ui(app.pages[app.depth]);
    app.pages[app.depth] = Ui2Page{};
    app.depth--;
    app.trans_mode = UI2_TRANS_NONE;
    app.dirty = true;
    halo_damage_all();
  }
}

void ui2_nav_back(bool animate) {
  if (g_app.depth > 0) ui2_nav_pop(animate);
}

void ui2_nav_home(bool animate) {
  Ui2App &app = g_app;
  if (app.push_wait) cancel_push_wait(app, true);
  if (app.trans_mode != UI2_TRANS_NONE) {
    app.trans_mode = UI2_TRANS_NONE;
    app.trans_kept_ready = false;
  }
  app.confirm_action = UI2_CONFIRM_NONE;
  app.arm_confirm = 0;
  app.battery_low_open = false;
  ui2_keyboard_close(app);
  app.volume_panel_shown = false;
  for (int i = app.depth; i >= 1; i--) page_close_ui(app.pages[i]);
  for (int i = 1; i < UI2_MAX_DEPTH; i++) app.pages[i] = Ui2Page{};
  app.depth = 0;
  app.test_home_pressed = -1;
  if (animate) {
    app.home_flyin_active = true;
    app.home_flyin_t = 0.0f;
  } else {
    app.home_flyin_active = false;
  }
  app.dirty = true;
  halo_damage_all();
}

void ui2_app_set_transitions(bool on) {
  g_app.transitions_enabled = on;
  if (!on && (g_app.push_wait || g_app.trans_mode != UI2_TRANS_NONE))
    ui2_nav_finish_transition();
}

// ---------------------------------------------------------------------------
// Screen show / first_row helper / test_state
// ---------------------------------------------------------------------------
static bool hook_wait_list_ready(uint32_t h) {
  hui_row r;
  for (int i = 0; i < 25; i++) {
    if (hui_list_ready(h)) return true;
    if (hui_list_rows(h, 0, 1, &r) == 1) return true;
    hui_tick(16);
  }
  return hui_list_ready(h) != 0;
}

static uint32_t first_row_id(hui_lib_kind kind, hui_lib_kind parent_kind, uint32_t parent) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = kind;
  q.parent_kind = parent_kind;
  q.parent = parent;
  q.sort = HUI_SORT_NAME;
  uint32_t h = hui_list_open(&q);
  uint32_t id = 0;
  if (h) {
    hui_row r;
    if (hook_wait_list_ready(h) && hui_list_rows(h, 0, 1, &r) == 1) id = r.id;
    hui_list_close(h);
  }
  return id;
}

static void reset_home_state(Ui2App &app) {
  if (halo_diag_led_status(&app.led) == 0 && app.led.active) halo_diag_led_restore();
  halo_diag_led_status(&app.led);
  app.diag_screen_was_active = false;
  ui2_toast_reset(app);
  app.volume_panel_shown = false;
  app.volume_panel_anim = 0.0f;
  app.confirm_action = UI2_CONFIRM_NONE;
  app.confirm_anim = 0.0f;
  app.arm_confirm = 0;
  app.confirm_err_rc = 0;
  app.power_err_rc = 0;
  app.reboot_err_rc = 0;
  app.reset_err_rc = 0;
  app.battery_low_open = false;
  app.battery_low_anim = 0.0f;
  app.battery_low_arm = 0;
  app.kb_open = false;
  app.kb_arm = -1;
  app.kb_done = nullptr;
  app.kb_icon[0] = 0;
  app.kb_heading[0] = 0;
  app.kb_hint[0] = 0;
  g_kb = KbViewState{};
  app.trans_mode = UI2_TRANS_NONE;
  app.trans_t = 0.0f;
  app.trans_kept_ready = false;
  app.trans_finish_pop = false;
  app.push_wait = false;
  app.push_wait_t0_ms = 0;
  app.back_drag_active = false;
  app.home_flyin_active = false;
  app.bar_arm = 0;
  app.test_home_pressed = -1;
  app.test_scrubbing = 0;
  app.test_volume_dragging = 0;
  g_dark_valid = false;
  g_dark_serial = 0;
  g_dark_depth = -1;
  g_dark_marker = 0;
  for (int i = app.depth; i >= 1; i--) page_close_ui(app.pages[i]);
  for (int i = 0; i < UI2_MAX_DEPTH; i++) app.pages[i] = Ui2Page{};
  app.depth = 0;
  Ui2Page &h = app.pages[0];
  h = Ui2Page{};
  h.screen = UI2_SCR_HOME;
  h.group = UI2_GROUP_HOME;
  const Ui2ScreenOps *ops = ops_for_screen(UI2_SCR_HOME);
  if (ops && ops->enter) ops->enter(app, h);
  app.dirty = true;
  halo_damage_all();
}

static int open_catalog(int screen, int mode = 0, int arg = 0, const char *title = nullptr,
                        bool animate = false) {
  (void)animate;
  Ui2App &app = g_app;
  if (screen < 0 || screen >= UI2_SCR_MAX) return -1;
  reset_home_state(app);
  if (screen == UI2_SCR_HOME) return 0;
  if (screen == UI2_SCR_QUEUE || screen == UI2_SCR_NOW_PLAYING) {
    ui2_refresh_playback(app);
    if (app.pb.count <= 0) {
      hui_play();
      ui2_refresh_playback(app);
    }
    if (screen == UI2_SCR_NOW_PLAYING && app.pb.state != HUI_ENG_PLAYING) {
      hui_play();
      ui2_refresh_playback(app);
    }
  }
  Ui2Launch l;
  l.mode = mode;
  l.arg = arg;
  if (title) copy_str(l.title, sizeof(l.title), title);
  switch (screen) {
    case UI2_SCR_MUSIC_MENU:
      copy_str(l.title, sizeof(l.title), "Music");
      break;
    case UI2_SCR_ALBUM_ARTISTS:
    case UI2_SCR_ARTISTS:
    case UI2_SCR_ALBUMS:
    case UI2_SCR_SONGS:
    case UI2_SCR_GENRES:
    case UI2_SCR_FAVOURITES:
    case UI2_SCR_RECENT:
    case UI2_SCR_PLAYLISTS: {
      hui_lib_kind kind = HUI_LIB_SONGS;
      const char *t = "Songs";
      if (screen == UI2_SCR_ARTISTS) kind = HUI_LIB_ARTISTS, t = "Artists";
      else if (screen == UI2_SCR_ALBUMS) kind = HUI_LIB_ALBUMS, t = "Albums";
      else if (screen == UI2_SCR_ALBUM_ARTISTS) kind = HUI_LIB_ALBUM_ARTISTS, t = "Album Artists";
      else if (screen == UI2_SCR_GENRES) kind = HUI_LIB_GENRES, t = "Genres";
      else if (screen == UI2_SCR_FAVOURITES) kind = HUI_LIB_FAVORITES, t = "Favourites";
      else if (screen == UI2_SCR_RECENT) kind = HUI_LIB_RECENT_PLAYED, t = "Recently Played";
      else if (screen == UI2_SCR_PLAYLISTS) kind = HUI_LIB_PLAYLISTS, t = "Playlists";
      memset(&l.query, 0, sizeof(l.query));
      l.query.kind = kind;
      l.query.sort = HUI_SORT_NAME;
      l.kind = kind;
      l.parent_kind = HUI_LIB_SONGS;
      l.has_query = true;
      copy_str(l.title, sizeof(l.title), t);
      break;
    }
    case UI2_SCR_FOLDERS:
    case UI2_SCR_FOLDER:
    case UI2_SCR_FOLDER_SONGS: {
      hui_lib_kind kind = HUI_LIB_FOLDERS;
      uint32_t parent = 0;
      uint32_t root = first_row_id(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, 0);
      if (screen == UI2_SCR_FOLDER) parent = root;
      if (screen == UI2_SCR_FOLDER_SONGS) {
        uint32_t album_folder = first_row_id(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, root);
        parent = album_folder ? album_folder : root;
      }
      memset(&l.query, 0, sizeof(l.query));
      l.query.kind = kind;
      l.query.parent_kind = HUI_LIB_FOLDERS;
      l.query.parent = parent;
      l.query.sort = HUI_SORT_NAME;
      l.kind = kind;
      l.parent_kind = HUI_LIB_FOLDERS;
      l.parent = parent;
      l.has_query = true;
      copy_str(l.title, sizeof(l.title),
               screen == UI2_SCR_FOLDERS ? "Folders" : (screen == UI2_SCR_FOLDER ? "Music" : "Open Skies"));
      break;
    }
    case UI2_SCR_PLAYLIST_SONGS: {
      uint32_t pid = first_row_id(HUI_LIB_PLAYLISTS, HUI_LIB_SONGS, 0);
      memset(&l.query, 0, sizeof(l.query));
      l.query.kind = HUI_LIB_SONGS;
      l.query.parent_kind = HUI_LIB_PLAYLISTS;
      l.query.parent = pid;
      l.query.sort = HUI_SORT_NAME;
      l.kind = HUI_LIB_SONGS;
      l.parent_kind = HUI_LIB_PLAYLISTS;
      l.parent = pid;
      l.has_query = true;
      copy_str(l.title, sizeof(l.title), "Late Night");
      break;
    }
    case UI2_SCR_SEARCH:
      copy_str(l.title, sizeof(l.title), "Search");
      break;
    case UI2_SCR_SEARCH_RESULTS:
      memset(&l.query, 0, sizeof(l.query));
      l.query.kind = HUI_LIB_SONGS;
      l.query.sort = HUI_SORT_NAME;
      copy_str(l.query.search, sizeof(l.query.search), "rain");
      l.kind = HUI_LIB_SONGS;
      l.has_query = true;
      copy_str(l.search, sizeof(l.search), "rain");
      copy_str(l.title, sizeof(l.title), "Search Results");
      break;
    case UI2_SCR_QUEUE:
      copy_str(l.title, sizeof(l.title), "Queue");
      break;
    case UI2_SCR_NOW_PLAYING:
      l.title[0] = 0;
      break;
    case UI2_SCR_SETTINGS:
      copy_str(l.title, sizeof(l.title), "Settings");
      break;
    case UI2_SCR_EQ:
      copy_str(l.title, sizeof(l.title), "Equalizer");
      break;
    case UI2_SCR_DSD:
      l.arg = HUI_SET_DSD_MODE;
      copy_str(l.title, sizeof(l.title), "DSD Mode");
      break;
    case UI2_SCR_GAIN:
      l.arg = HUI_SET_GAIN;
      copy_str(l.title, sizeof(l.title), "Gain");
      break;
    case UI2_SCR_FILTER:
      l.arg = HUI_SET_DAC_FILTER;
      copy_str(l.title, sizeof(l.title), "Digital Filter");
      break;
    case UI2_SCR_BALANCE:
      l.arg = HUI_SET_BALANCE;
      copy_str(l.title, sizeof(l.title), "Balance");
      break;
    case UI2_SCR_VOLUME_MAX:
      l.arg = HUI_SET_VOLUME_MAX;
      copy_str(l.title, sizeof(l.title), "Max Volume");
      break;
    case UI2_SCR_GAPLESS:
      l.arg = HUI_SET_GAPLESS;
      copy_str(l.title, sizeof(l.title), "Gapless");
      break;
    case UI2_SCR_REPLAYGAIN:
      l.arg = HUI_SET_REPLAYGAIN;
      copy_str(l.title, sizeof(l.title), "Replay Gain");
      break;
    case UI2_SCR_SHUFFLE:
      l.arg = HUI_SET_SHUFFLE;
      copy_str(l.title, sizeof(l.title), "Shuffle");
      break;
    case UI2_SCR_REPEAT:
      l.arg = HUI_SET_REPEAT;
      copy_str(l.title, sizeof(l.title), "Repeat");
      break;
    case UI2_SCR_USB:
      l.arg = HUI_SET_USB_MODE;
      copy_str(l.title, sizeof(l.title), "USB Mode");
      break;
    case UI2_SCR_BT:
      copy_str(l.title, sizeof(l.title), "Bluetooth");
      break;
    case UI2_SCR_WIFI:
      copy_str(l.title, sizeof(l.title), "Wi-Fi");
      break;
    case UI2_SCR_SLEEP:
      l.arg = HUI_SET_SLEEP_TIMER;
      copy_str(l.title, sizeof(l.title), "Sleep Timer");
      break;
    case UI2_SCR_LANGUAGE:
      l.arg = HUI_SET_LANGUAGE;
      copy_str(l.title, sizeof(l.title), "Language");
      break;
    case UI2_SCR_STORAGE:
      copy_str(l.title, sizeof(l.title), "Storage");
      break;
    case UI2_SCR_RESCAN:
      copy_str(l.title, sizeof(l.title), "Library Rescan");
      break;
    case UI2_SCR_ABOUT:
      copy_str(l.title, sizeof(l.title), "About");
      break;
    case UI2_SCR_DIAG:
      copy_str(l.title, sizeof(l.title), "Diagnostics");
      break;
    case UI2_SCR_ALBUM_PAGE: {
      uint32_t album_id = l.id ? l.id : first_row_id(HUI_LIB_ALBUMS, HUI_LIB_SONGS, 0);
      l.id = album_id;
      memset(&l.query, 0, sizeof(l.query));
      l.query.kind = HUI_LIB_SONGS;
      l.query.parent_kind = HUI_LIB_ALBUMS;
      l.query.parent = album_id;
      l.query.sort = HUI_SORT_NAME;
      l.has_query = true;
      l.kind = HUI_LIB_SONGS;
      l.parent_kind = HUI_LIB_ALBUMS;
      l.parent = album_id;
      if (!title) copy_str(l.title, sizeof(l.title), "Album");
      break;
    }
    case UI2_SCR_CHARGING:
      l.title[0] = 0;
      break;
    case UI2_SCR_BATTERY_EMPTY:
      l.title[0] = 0;
      break;
    case UI2_SCR_EMPTY_LIBRARY:
    case UI2_SCR_EMPTY_SCANNING:
    case UI2_SCR_EMPTY_NO_CARD:
      copy_str(l.title, sizeof(l.title), "Music");
      break;
    case UI2_SCR_LOCK:
      l.title[0] = 0;
      break;
    case UI2_SCR_TIME:
      copy_str(l.title, sizeof(l.title), "Time");
      break;
    default:
      break;
  }
  return ui2_nav_push(screen, &l, false);
}

extern "C" int ui2_app_screen_count(void) { return UI2_SCR_COUNT; }

extern "C" const char *ui2_app_screen_name(int index) {
  if (index < 0 || index >= UI2_SCR_COUNT) return nullptr;
  return kCatNames[index];
}

extern "C" int ui2_app_screen_current(void) {
  Ui2Page *top = ui2_nav_top();
  if (!top || top->screen < 0 || top->screen >= UI2_SCR_COUNT) return -1;
  return top->screen;
}

extern "C" int ui2_app_page_current(void) {
  Ui2Page *top = ui2_nav_top();
  return top ? top->screen : -1;
}

extern "C" int ui2_app_screen_show(int index) {
  if (index < 0 || index >= UI2_SCR_COUNT) return -1;
  return open_catalog(index);
}

static bool ensure_track_with_lyrics(Ui2App &app, bool want_lyrics) {
  ui2_refresh_playback(app);
  if (app.has_track && (app.tr.has_lyrics != 0) == want_lyrics) return true;
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  uint32_t h = hui_list_open(&q);
  if (!h) return false;
  hook_wait_list_ready(h);
  bool found = false;
  int n = hui_list_count(h);
  if (n > 128) n = 128;
  for (int i = 0; i < n && !found; i++) {
    hui_row r;
    if (hui_list_rows(h, i, 1, &r) != 1 || r.missing) continue;
    hui_track t;
    if (hui_get_track(r.id, &t) != HUI_OK) continue;
    if ((t.has_lyrics != 0) != want_lyrics) continue;
    hui_play_list(h, i, 0);
    ui2_refresh_playback(app);
    found = app.has_track || app.track_id != 0;
  }
  hui_list_close(h);
  return found;
}

extern "C" int ui2_app_test_state(const char *name) {
  if (!name) return -1;
  Ui2App &app = g_app;
  reset_home_state(app);
  if (strcmp(name, "home") == 0) return 0;
  if (strcmp(name, "home_1") == 0 || strcmp(name, "home_page1") == 0 ||
      strcmp(name, "home_2") == 0 || strcmp(name, "home_page2") == 0) {
    // "home_1" is the first page; "home_page1" keeps the legacy meaning
    // (page offset 1 = second page of the old 3-page Home).
    const int page = strcmp(name, "home_1") == 0 ? 0 : 1;
    Ui2Page &h = app.pages[0];
    h.pager.page = page;
    halo_spring_set(h.pager.off, (float)page);
    app.dirty = true;
    halo_damage_all();
    return 0;
  }
  if (strcmp(name, "home_pressed") == 0) {
    app.test_home_pressed = 0;
    app.dirty = true;
    halo_damage_all();
    return 0;
  }
  if (strcmp(name, "home_swipe_half") == 0 || strcmp(name, "home_swipe") == 0) {
    Ui2Page &h = app.pages[0];
    h.pager.page = 0;
    h.pager.off.x = h.pager.off.target = 0.5f;
    h.pager.off.v = 0.0f;
    h.pager.drag = false;
    h.pager_frozen = false;
    app.dirty = true;
    halo_damage_all();
    return 0;
  }
  // App-level toast states.
  if (strcmp(name, "toast_notice") == 0 || strcmp(name, "toast") == 0) {
    ui2_toast_push_event(app, HUI_EV_NOTICE, "Playlist exported", 0);
    halo_damage_all();
    return 0;
  }
  if (strcmp(name, "toast_error") == 0) {
    ui2_toast_push_event(app, HUI_EV_PLAY_ERROR, "", HUI_ERR_CORRUPT);
    halo_damage_all();
    return 0;
  }
  if (strcmp(name, "toast_long") == 0) {
    ui2_toast_push_event(app, HUI_EV_NOTICE,
                         "The library scan finished and all 120 songs are ready to play now", 0);
    halo_damage_all();
    return 0;
  }
  // App-level confirm dialog states.
  if (strcmp(name, "settings_confirm_off") == 0 ||
      strcmp(name, "settings_switch_off_confirm") == 0 || strcmp(name, "confirm_power_off") == 0 ||
      strcmp(name, "settings_confirm_restart") == 0 || strcmp(name, "settings_restart_confirm") == 0 ||
      strcmp(name, "confirm_reboot") == 0) {
    const bool off = strstr(name, "off") != nullptr || strstr(name, "power") != nullptr;
    open_catalog(UI2_SCR_SETTINGS, 1, 0, "Settings");
    app.confirm_action = off ? UI2_CONFIRM_POWER_OFF : UI2_CONFIRM_REBOOT;
    app.confirm_shown_action = app.confirm_action;
    app.confirm_anim = 1.0f;
    app.arm_confirm = 0;
    app.confirm_err_rc = 0;
    app.dirty = true;
    halo_damage_all();
    return 0;
  }
  if (strcmp(name, "settings_confirm_reset") == 0 || strcmp(name, "confirm_reset") == 0 ||
      strcmp(name, "reset_settings_confirm") == 0 || strcmp(name, "reset_confirm") == 0 ||
      strcmp(name, "settings_error_reset") == 0) {
    open_catalog(UI2_SCR_SETTINGS, 1, 0, "Settings");
    app.confirm_action = UI2_CONFIRM_RESET_SETTINGS;
    app.confirm_shown_action = UI2_CONFIRM_RESET_SETTINGS;
    app.confirm_anim = 1.0f;
    app.arm_confirm = 0;
    app.confirm_err_rc = strcmp(name, "settings_error_reset") == 0 ? HUI_ERR_IO : 0;
    if (app.confirm_err_rc) app.reset_err_rc = app.confirm_err_rc;
    app.dirty = true;
    halo_damage_all();
    return 0;
  }
  if (strcmp(name, "battery_low") == 0) {
    open_catalog(UI2_SCR_ALBUMS);
    app.battery_low_open = true;
    app.battery_low_anim = 1.0f;
    app.battery_low_pct = 10;
    app.battery_low_until_ms = halo_ms() + 800000u;
    halo_damage_all();
    return 0;
  }
  if (strcmp(name, "battery_empty") == 0) return open_catalog(UI2_SCR_BATTERY_EMPTY);
  if (strcmp(name, "charging") == 0) return open_catalog(UI2_SCR_CHARGING);
  if (strcmp(name, "lock") == 0 || strcmp(name, "lock_screen") == 0)
    return open_catalog(UI2_SCR_LOCK);
  if (strcmp(name, "empty_library") == 0) return open_catalog(UI2_SCR_EMPTY_LIBRARY);
  if (strcmp(name, "empty_no_card") == 0) return open_catalog(UI2_SCR_EMPTY_NO_CARD);
  if (strcmp(name, "empty_scanning") == 0) {
    hui_get_scan_status(&app.scan);
    return open_catalog(UI2_SCR_EMPTY_SCANNING);
  }
  if (strcmp(name, "time") == 0 || strcmp(name, "date_time") == 0 ||
      strcmp(name, "date_and_time") == 0 || strcmp(name, "settings_time") == 0 ||
      strcmp(name, "time_wheel") == 0 || strcmp(name, "time_page") == 0)
    return open_catalog(UI2_SCR_TIME);
  if (strcmp(name, "volume") == 0) {
    open_catalog(UI2_SCR_ALBUMS);
    app.volume_panel_shown = true;
    app.volume_panel_until_ms = halo_ms() + 400000u;
    app.volume_panel_anim = 1.0f;
    halo_damage_all();
    return 0;
  }

  // Module-owned named states: let the group modules answer first.
  if (ui2_group_home_test_state(app, name) == 0) return 0;
  reset_home_state(app);
  if (ui2_group_library_test_state(app, name) == 0) return 0;
  reset_home_state(app);
  if (ui2_group_nowplaying_test_state(app, name) == 0) return 0;
  reset_home_state(app);
  if (ui2_group_settings_test_state(app, name) == 0) return 0;
  reset_home_state(app);
  if (ui2_group_misc_test_state(app, name) == 0) return 0;
  reset_home_state(app);

  // Fallback mapping for the legacy named states.
  if (strcmp(name, "now_playing") == 0 || strcmp(name, "now_playing_playing") == 0)
    return open_catalog(UI2_SCR_NOW_PLAYING);
  if (strcmp(name, "now_playing_paused") == 0) {
    int rc = open_catalog(UI2_SCR_NOW_PLAYING);
    hui_pause();
    ui2_refresh_playback(app);
    return rc;
  }
  if (strcmp(name, "now_playing_strip") == 0 || strcmp(name, "now_playing_sheet") == 0 ||
      strcmp(name, "now_playing_cover_tap") == 0 || strcmp(name, "cover_tap") == 0) {
    return open_catalog(UI2_SCR_NOW_PLAYING, UI2_NP_MODE_CONTROLS);
  }
  if (strcmp(name, "now_playing_lyrics") == 0 || strcmp(name, "lyrics") == 0) {
    ensure_track_with_lyrics(app, true);
    int rc = open_catalog(UI2_SCR_NOW_PLAYING, UI2_NP_MODE_LYRICS);
    ui2_lyrics_start(app);
    return rc;
  }
  if (strcmp(name, "now_playing_lyrics_unavailable") == 0 || strcmp(name, "lyrics_unavailable") == 0) {
    ensure_track_with_lyrics(app, false);
    int rc = open_catalog(UI2_SCR_NOW_PLAYING, UI2_NP_MODE_LYRICS_UNAVAILABLE);
    ui2_lyrics_start(app);
    return rc;
  }
  if (strcmp(name, "now_playing_queue") == 0 || strcmp(name, "queue_panel") == 0) {
    return open_catalog(UI2_SCR_NOW_PLAYING, UI2_NP_MODE_QUEUE);
  }
  if (strcmp(name, "queue") == 0) return open_catalog(UI2_SCR_QUEUE);
  if (strcmp(name, "album_page") == 0) return open_catalog(UI2_SCR_ALBUM_PAGE);
  if (strcmp(name, "diagnostics") == 0) return open_catalog(UI2_SCR_DIAG);
  if (strcmp(name, "diagnostics_lower") == 0 || strcmp(name, "diagnostics_buttons") == 0 ||
      strcmp(name, "diagnostics_led") == 0 || strcmp(name, "diagnostics_sd") == 0 ||
      strcmp(name, "diagnostics_buttons_led_sd") == 0 || strcmp(name, "diagnostics_led_active") == 0) {
    int rc = open_catalog(UI2_SCR_DIAG, 1, 0, "Diagnostics");
    if (strcmp(name, "diagnostics_led_active") == 0) {
      HaloDiagLedStatus st;
      if (halo_diag_led_status(&st) == 0 && !st.active) halo_diag_led_start();
      halo_diag_led_status(&app.led);
    }
    return rc;
  }
  if (strcmp(name, "settings") == 0) return open_catalog(UI2_SCR_SETTINGS);
  if (strcmp(name, "settings_end") == 0) return open_catalog(UI2_SCR_SETTINGS, 1, 0, "Settings");
  if (strcmp(name, "eq") == 0 || strcmp(name, "eq_center") == 0 || strcmp(name, "eq_bands") == 0) {
    if (strcmp(name, "eq_center") == 0) {
      for (int i = 0; i < 10; i++) hui_setting_set((uint8_t)(HUI_SET_EQ_B0 + i), 0);
    }
    return open_catalog(UI2_SCR_EQ);
  }
  if (strcmp(name, "eq_curve") == 0) {
    static const int32_t vals[10] = {70, 45, 20, 0, -20, -45, -70, -30, 10, 50};
    for (int i = 0; i < 10; i++) hui_setting_set((uint8_t)(HUI_SET_EQ_B0 + i), vals[i]);
    return open_catalog(UI2_SCR_EQ);
  }
  if (strcmp(name, "album_covers") == 0) return open_catalog(UI2_SCR_ALBUMS);
  if (strcmp(name, "search") == 0 || strcmp(name, "search_keyboard") == 0 ||
      strcmp(name, "keyboard") == 0)
    return open_catalog(UI2_SCR_SEARCH);
  if (strcmp(name, "search_results") == 0) return open_catalog(UI2_SCR_SEARCH_RESULTS);
  if (strcmp(name, "rescan_running") == 0) {
    int rc = open_catalog(UI2_SCR_RESCAN);
    hui_scan(1);
    return rc;
  }
  if (strcmp(name, "disabled_bt") == 0 || strcmp(name, "bluetooth") == 0)
    return open_catalog(UI2_SCR_BT);
  if (strcmp(name, "disabled_wifi") == 0 || strcmp(name, "wifi") == 0)
    return open_catalog(UI2_SCR_WIFI);
  if (strcmp(name, "disabled_usb") == 0 || strcmp(name, "usb_mode") == 0)
    return open_catalog(UI2_SCR_USB);
  if (strcmp(name, "disabled_dsd") == 0 || strcmp(name, "dsd_mode") == 0)
    return open_catalog(UI2_SCR_DSD);
  if (strcmp(name, "storage") == 0) return open_catalog(UI2_SCR_STORAGE);
  if (strcmp(name, "about") == 0) return open_catalog(UI2_SCR_ABOUT);
  if (strcmp(name, "language") == 0) return open_catalog(UI2_SCR_LANGUAGE);
  if (strcmp(name, "sleep_timer") == 0) return open_catalog(UI2_SCR_SLEEP);
  if (strcmp(name, "folder") == 0) return open_catalog(UI2_SCR_FOLDER);
  if (strcmp(name, "folder_songs") == 0) return open_catalog(UI2_SCR_FOLDER_SONGS);
  if (strcmp(name, "playlist_songs") == 0) return open_catalog(UI2_SCR_PLAYLIST_SONGS);
  if (strcmp(name, "playlist_edit") == 0) return open_catalog(UI2_SCR_PLAYLIST_SONGS, 1, 0, "Late Night");
  if (strcmp(name, "empty_library") == 0 || strcmp(name, "library_loading") == 0 ||
      strcmp(name, "loading_library") == 0 || strcmp(name, "large_library") == 0 ||
      strcmp(name, "large_songs") == 0)
    return open_catalog(UI2_SCR_SONGS);
  if (strcmp(name, "large_albums") == 0) return open_catalog(UI2_SCR_ALBUMS);
  if (strcmp(name, "scanning") == 0 || strcmp(name, "scanning_library") == 0 ||
      strcmp(name, "scanning_empty") == 0) {
    int rc = open_catalog(UI2_SCR_SONGS);
    hui_scan(1);
    hui_get_scan_status(&app.scan);
    return rc;
  }
  if (strcmp(name, "row_menu") == 0) return open_catalog(UI2_SCR_SONGS);
  if (strcmp(name, "output_sheet") == 0) return open_catalog(UI2_SCR_NOW_PLAYING);
  if (strcmp(name, "songs_index") == 0) return open_catalog(UI2_SCR_SONGS);
  return -1;
}

// ---------------------------------------------------------------------------
// System bar drawing
// ---------------------------------------------------------------------------
static int battery_bucket_impl(int pct, int cur) {
  if (pct < 0) return -1;
  auto nominal = [](int p) {
    if (p <= 0) return 0;
    if (p <= 14) return 10;
    if (p <= 29) return 20;
    if (p <= 49) return 40;
    if (p <= 69) return 60;
    if (p <= 89) return 80;
    return 100;
  };
  if (cur < 0) return nominal(pct);
  int n = nominal(pct);
  if (n == cur) return cur;
  // Hysteresis: change only after the level stayed 2 % past the border.
  auto lo = [](int b) { return b == 0 ? 0 : b == 10 ? 1 : b == 20 ? 15 : b == 40 ? 30 : b == 60 ? 50 : b == 80 ? 70 : 90; };
  auto hi = [](int b) { return b == 0 ? 14 : b == 10 ? 29 : b == 20 ? 49 : b == 40 ? 69 : b == 60 ? 89 : 100; };
  if (pct > hi(cur) + 2 || pct < lo(cur) - 2) return n;
  return cur;
}




// Round 9: the bar play sign means playing (or loading); round 13 r-icons adds
// pause bars: paused (local or external live) shows stat_pause_* in the same
// slot, stopped shows nothing and a missing sign leaves no gap. Pausing still
// does not turn the right-hand bar zone into the Now Playing shortcut.
static bool live_playing(const Ui2App &app) {
  return app.live.kind != HUI_LIVE_NONE && app.live.playing != 0;
}

static bool bar_shows_play(const Ui2App &app, uint32_t flags) {
  if (flags & UI2_BARF_NO_PLAY) return false;
  if (app.has_track && (app.pb.state == HUI_ENG_PLAYING || app.pb.state == HUI_ENG_LOADING))
    return true;
  // External live source (AirPlay/DLNA/USB DAC) plays without a track id.
  return live_playing(app);
}

static bool bar_shows_pause(const Ui2App &app, uint32_t flags) {
  if (flags & UI2_BARF_NO_PLAY) return false;
  if (bar_shows_play(app, flags)) return false;
  if (app.has_track && app.pb.state == HUI_ENG_PAUSED) return true;
  return app.live.kind != HUI_LIVE_NONE && !live_playing(app);
}

void ui2_bar_draw(Ui2App &app, const Ui2Page &page) {
  if (!band_hits_y(0, UI2_BAR_H + 5)) return;  // called for each of the 30 bands; the bar and its shadow end here
  uint32_t flags = bar_flags_impl(page.screen);
  if (flags & UI2_BARF_NONE) return;
  const bool dark = (flags & UI2_BARF_DARK) != 0;
  const bool no_fill = (flags & UI2_BARF_NO_FILL) != 0;
  const bool has_back = (flags & UI2_BARF_NO_BACK) == 0;
  const bool time_center = (flags & UI2_BARF_TIME_CENTER) != 0;
  const bool charging = (app.diag.battery_charging_ok && app.diag.battery_charging) ||
                        app.services.charging != 0 || page.screen == UI2_SCR_CHARGING;
  const bool play = bar_shows_play(app, flags);
  const bool pause = bar_shows_pause(app, flags);
  const bool bt = !(flags & UI2_BARF_NO_BT) &&
                  ((app.services.bt != HUI_LINK_OFF && app.services.bt != HUI_LINK_UNAVAILABLE) ||
                   app.bt_setting_on);
  const int bucket = app.battery_bucket;
  Ui2BarSpec s;
  s.mode = dark ? UI2_BAR_DARK : UI2_BAR_LIGHT;
  // Round 13 r-fonts: dark bar black line above on Now Playing/Queue (60%),
  // below on Home/others (100%).
  s.dark_above = page.screen == UI2_SCR_NOW_PLAYING || page.screen == UI2_SCR_QUEUE;
  s.draw_fill = !no_fill;
  s.show_back = has_back;
  s.show_play = play;
  s.show_pause = pause;
  s.show_bt = bt;
  s.bt_connected = app.services.bt == HUI_LINK_CONNECTED;
  s.show_charge = charging;
  s.show_battery = true;
  s.battery_pct = bucket < 0 ? 0 : bucket;
  if (time_center) {
    s.title = nullptr;
    s.time = app.clock_buf;  // empty: nobody set the clock
  } else {
    s.title = page.title[0] ? page.title : nullptr;
    s.time = nullptr;
  }
  ui2_bar_draw(s);
  if (!dark) ui2_bar_shadow(32);
}

static bool page_bar_dimmed(Ui2App &app, Ui2Page &page) {
  int dim = 0;
  if (ui2_group_library_bar_dimmed) dim |= ui2_group_library_bar_dimmed(app, page);
  if (ui2_group_nowplaying_bar_dimmed) dim |= ui2_group_nowplaying_bar_dimmed(app, page);
  return dim != 0;
}

// Draw the system bar for a page. When a module overlay (row menu, output
// sheet) darkens the page behind its sheet, dim the bar with the same 60 %
// black fill so the whole page reads as one dark copy, not a bright bar over a
// dark sheet. Touch handling is unchanged (a tap above the sheet closes it).
static void draw_page_bar(Ui2App &app, Ui2Page &page) {
  ui2_bar_draw(app, page);
  if (hb.y >= UI2_BAR_H) return;
  if (page_bar_dimmed(app, page)) ui2_fill_alpha(0, 0, HALO_W - 1, UI2_BAR_H - 1, 0x000000, 153);
}

// Draw a page content + bar into current hb (used for live draw and kept render).
static void draw_page_full(Ui2App &app, Ui2Page &page) {
  const Ui2ScreenOps *ops = ops_for_screen(page.screen);
  if (ops && ops->draw)
    ops->draw(app, page);
  else
    fallback_draw(app, page);
  draw_page_bar(app, page);
}

// Kept render. with_bar=false for sliding page content (bar stays live on top),
// true for a darkened dialog copy (the whole page incl. bar).
static void render_kept_chrome(Ui2App &app, int slot, Ui2Page &page, bool with_bar = false) {
  if (slot < 0 || slot >= UI2_KEEP_COUNT) return;
  uint16_t *dst = g_keep[slot];
  memset(dst, 0, (size_t)HALO_W * HALO_H * sizeof(uint16_t));
  HaloBand saved = hb;
  const Ui2ScreenOps *ops = ops_for_screen(page.screen);
  for (int y = 0; y < HALO_H; y += 16) {
    int rows = HALO_H - y;
    if (rows > 16) rows = 16;
    hb.buf = dst + (size_t)y * HALO_W;
    hb.y = y;
    hb.rows = rows;
    hb.x0 = 0;
    hb.x1 = HALO_W - 1;
    hb.bx = 0;
    hb.w = HALO_W;
    if (ops && ops->draw)
      ops->draw(app, page);
    else
      fallback_draw(app, page);
    if (with_bar) draw_page_bar(app, page);
  }
  hb = saved;
}

uint16_t *ui2_kept_take(Ui2App &app, int slot, bool with_page) {
  if (slot == UI2_KEEP_DARK) g_dark_valid = false;
  if (Ui2Page *top = ui2_nav_top(); with_page && top) render_kept_chrome(app, slot, *top, true);
  return g_keep[slot];
}

bool ui2_page_covered(Ui2App &app) {
  Ui2Page *top = ui2_nav_top();
  if (!top) return false;
  const Ui2ScreenOps *ops = ops_for_screen(top->screen);
  return page_bar_dimmed(app, *top) || (ops && ops->back_blocked && ops->back_blocked(app, *top));
}

// ---------------------------------------------------------------------------
// Overlay drawing (toast, volume, dialog, keyboard)
// ---------------------------------------------------------------------------


static void draw_toast_overlay(Ui2App &app) {
  if (!app.toast_showing || app.toast_anim <= 0.0f) return;
  if (!band_hits_y(388, 467)) return;  // toast picture box 388..467 (shadow margin included)
  const HaloFont *f17 = ui2_font("bold19");
  if (!f17) return;
  const int ga = (int)(clampf(app.toast_anim, 0.0f, 1.0f) * 255.0f);
  // One line fits the standard toast; a long event text wraps to two lines
  // measured with the widget text rule.
  const int max_tw = 276;
  char l1[96], l2[96];
  l1[0] = l2[0] = 0;
  {
    const char *txt = app.toast_active;
    char tmp[96];
    size_t len = strlen(txt);
    if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
    memcpy(tmp, txt, len);
    tmp[len] = 0;
    for (size_t i = 0; i < len; i++)
      if ((unsigned char)tmp[i] < 0x20) tmp[i] = ' ';
    if (ui2_text_style_width(UI2_TS_BUTTON, tmp) <= max_tw) {
      copy_str(l1, sizeof(l1), tmp);
    } else {
      // Prefer a word break where both lines fit the two-line toast (new
      // wider Heros letters can make the greedy first line leave an
      // overflowing remainder); fall back to the greedy break for text that
      // truly cannot fit in two lines (the second line is then ellipsized).
      size_t best = 0;
      size_t rem_fit = 0;
      for (size_t i = 1; i < len; i++) {
        if (tmp[i] != ' ') continue;
        char save = tmp[i];
        tmp[i] = 0;
        int w1 = ui2_text_style_width(UI2_TS_BUTTON, tmp);
        tmp[i] = save;
        if (w1 > max_tw) continue;
        int w2 = ui2_text_style_width(UI2_TS_BUTTON, tmp + i + 1);
        if (w2 <= max_tw) {
          best = i;
          rem_fit = i + 1;
        }
      }
      size_t cut = 0;
      if (best > 0) {
        cut = best;
        while (rem_fit < len && tmp[rem_fit] == ' ') rem_fit++;
      } else {
        size_t maxfit = 0;
        for (size_t i = 1; i <= len; i++) {
          char save = tmp[i];
          tmp[i] = 0;
          int w = ui2_text_style_width(UI2_TS_BUTTON, tmp);
          tmp[i] = save;
          if (w <= max_tw) maxfit = i;
        }
        if (maxfit < 1) maxfit = 1;
        cut = maxfit;
        for (size_t i = maxfit; i > 0; i--) {
          if (tmp[i - 1] == ' ') {
            cut = i - 1;
            break;
          }
        }
        if (cut < 1) cut = maxfit;
        rem_fit = cut;
      }
      size_t c1 = cut;
      while (c1 > 0 && tmp[c1 - 1] == ' ') c1--;
      if (c1 > sizeof(l1) - 1) c1 = sizeof(l1) - 1;
      memcpy(l1, tmp, c1);
      l1[c1] = 0;
      size_t p = rem_fit;
      while (p < len && tmp[p] == ' ') p++;
      size_t rem = len - p;
      if (rem > sizeof(l2) - 1) rem = sizeof(l2) - 1;
      memcpy(l2, tmp + p, rem);
      l2[rem] = 0;
    }
  }
  if (!l1[0]) return;
  int tw = ui2_text_style_width(UI2_TS_BUTTON, l1);
  if (l2[0]) {
    int w2 = ui2_text_style_width(UI2_TS_BUTTON, l2);
    if (w2 > tw) tw = w2;
  }
  const int content_w = 40 + tw;
  int face_w = content_w + 36;
  if (face_w < 216) face_w = 216;
  if (face_w > 344) face_w = 344;
  const int face_x = (UI2_W - face_w) / 2;
  const int face_y = 404;
  ui2_nine_a("toast", face_x - 16, 388, face_w + 32, 80, ga);
  ui2_pic_draw_name_a("toast_check", face_x + 18, face_y + 8, ga);
  const int tx = face_x + 18 + 32 + 8;
  const int maxw = UI2_W - 18 - tx;
  if (l2[0]) {
    ui2_text_style_a(UI2_TS_BUTTON, l1, tx, face_y + 20, 0, maxw, (float)ga / 255.0f);
    ui2_text_style_a(UI2_TS_BUTTON, l2, tx, face_y + 42, 0, maxw, (float)ga / 255.0f);
  } else {
    ui2_text_style_a(UI2_TS_BUTTON, l1, tx, face_y + 30, 0, maxw, (float)ga / 255.0f);
  }
}

static const char *volume_speaker_name(float v) {
  if (v <= 0.0f) return "big_speaker_mute";
  if (v < 0.25f) return "big_speaker_0";
  if (v < 0.50f) return "big_speaker_1";
  if (v < 0.75f) return "big_speaker_2";
  return "big_speaker_3";
}

static void draw_volume_overlay(Ui2App &app) {
  if (!app.volume_panel_shown || app.volume_panel_anim <= 0.0f) return;
  if (!band_hits_y(142, 337)) return;  // 196x196 panel at 82,142
  float v = (float)app.pb.volume / 100.0f;
  v = clampf(v, 0.0f, 1.0f);
  if (app.volume_panel_anim >= 0.999f) {
    ui2_volume_draw(v);
    return;
  }
  const int ga = (int)(clampf(app.volume_panel_anim, 0.0f, 1.0f) * 255.0f);
  ui2_pic_draw_name_a("volume_panel", 82, 142, ga);
  ui2_pic_draw_name_a(volume_speaker_name(v), 134, 172, ga);
  ui2_nine_a("track_dark", 107, 284, 146, 12, ga);
  const int fw = 20 + (int)lroundf(126.0f * v);
  ui2_nine_a("track_fill_white", 107, 284, fw > 146 ? 146 : fw, 12, ga);
}

// Dialog drawn from the widget primitives so a pressed button shows its
// _down picture and a failed action dims the dangerous one (ui2_dialog_draw has
// no pressed/disabled argument yet).
static void draw_dialog_box(const Ui2DialogSpec &d, int pressed_idx, bool disable_idx1, int ga) {
  if (ga <= 0) return;
  if (!band_hits_y(d.y, d.y + d.h - 1)) return;
  const float a = (float)ga / 255.0f;
  ui2_nine_a("dialog", d.x, d.y, d.w, d.h, ga);
  const int cx = d.x + d.w / 2;
  if (d.title) ui2_text_style_a(UI2_TS_DIALOG, d.title, cx, d.y + 64, 1, d.w - 60, a);
  if (d.line1) ui2_text_style_a(UI2_TS_DIALOG_S, d.line1, cx, d.y + 89, 1, d.w - 60, a);
  if (d.line2) ui2_text_style_a(UI2_TS_DIALOG_S, d.line2, cx, d.y + 108, 1, d.w - 60, a);
  const int n = d.nbuttons < 0 ? 0 : (d.nbuttons > 2 ? 2 : d.nbuttons);
  const int by = d.y + d.h - 72;
  const int bh = 48;
  for (int i = 0; i < n; i++) {
    int bx, bw;
    if (n == 1) {
      bx = d.x + 24;
      bw = d.w - 48;
    } else {
      bw = (d.w - 48 - 8) / 2;
      bx = d.x + 24 + i * (bw + 8);
    }
    Ui2ButtonKind bk = UI2_BTN_NAVY;
    switch (d.buttons[i].kind) {
      case UI2_DIALOG_BTN_NAVY: bk = UI2_BTN_NAVY; break;
      case UI2_DIALOG_BTN_RED: bk = UI2_BTN_RED; break;
      case UI2_DIALOG_BTN_BLACK: bk = UI2_BTN_BLACK; break;
      case UI2_DIALOG_BTN_SLATE: bk = UI2_BTN_SLATE; break;
      default: bk = UI2_BTN_NAVY; break;
    }
    const bool pressed = i == pressed_idx;
    const bool disabled = disable_idx1 && i == 1;
    const int bga = disabled ? ga / 2 : ga;
    if (bga >= 255 && !pressed) {
      ui2_button_draw(bk, bx, by, bw, d.buttons[i].label, false, bh, -1);
    } else {
      ui2_nine_a(ui2_button_sprite(bk, pressed), bx, by, bw, bh, bga);
      if (d.buttons[i].label)
        ui2_text_style_a(UI2_TS_BUTTON, d.buttons[i].label, bx + bw / 2, by + (bh - 2) / 2 + 6, 1,
                         bw - 12, (float)bga / 255.0f);
    }
  }
}

static void draw_confirm_dialog(Ui2App &app) {
  if (!ui2_confirm_is_open(app)) return;
  if (!band_hits_y(kDlgY, kDlgY + kDlgH - 1)) return;
  const int ga = (int)(clampf(app.confirm_anim, 0.0f, 1.0f) * 255.0f);
  const int act = app.confirm_shown_action;
  const bool power = act == UI2_CONFIRM_POWER_OFF;
  const bool reboot = act == UI2_CONFIRM_REBOOT;
  const char *verb = power ? "Switch off" : reboot ? "Restart" : "Reset";
  Ui2DialogSpec d;
  d.x = kDlgX; d.y = kDlgY; d.w = kDlgW; d.h = kDlgH;
  d.fade = ga;
  d.title = power ? "Switch off?" : reboot ? "Restart?" : "Reset settings?";
  char err[64];
  const bool failed = app.confirm_err_rc != 0;
  if (failed) {
    snprintf(err, sizeof(err), "%s unavailable (%d)", verb, (int)app.confirm_err_rc);
    d.line1 = err;
    d.line2 = nullptr;
  } else if (power) {
    d.line1 = "The music stops and the";
    d.line2 = "player turns off.";
  } else if (reboot) {
    d.line1 = "The music stops and the";
    d.line2 = "player starts again.";
  } else {
    d.line1 = "All settings return to";
    d.line2 = "their defaults.";
  }
  d.nbuttons = 2;
  d.buttons[0].label = "Cancel";
  d.buttons[0].kind = UI2_DIALOG_BTN_NAVY;
  d.buttons[1].label = power ? "Switch Off" : reboot ? "Restart" : "Reset";
  d.buttons[1].kind = UI2_DIALOG_BTN_RED;
  const int pressed = failed ? -1 : (app.arm_confirm == 2 ? 0 : (app.arm_confirm == 1 ? 1 : -1));
  draw_dialog_box(d, pressed, failed, ga);
}

static void draw_battery_low(Ui2App &app) {
  if (!ui2_battery_low_is_open(app)) return;
  if (!band_hits_y(kLowY, kLowY + kLowH - 1)) return;
  const int ga = (int)(clampf(app.battery_low_anim, 0.0f, 1.0f) * 255.0f);
  char title[48];
  snprintf(title, sizeof(title), "%d %% battery left", app.battery_low_pct);
  Ui2DialogSpec d;
  d.x = kLowX; d.y = kLowY; d.w = kLowW; d.h = kLowH;
  d.fade = ga;
  d.title = title;
  d.line1 = "Please charge the player soon.";
  d.line2 = nullptr;
  d.nbuttons = 1;
  d.buttons[0].label = "OK";
  d.buttons[0].kind = UI2_DIALOG_BTN_NAVY;
  draw_dialog_box(d, app.battery_low_arm == 1 ? 0 : -1, false, ga);
}

// Keyboard overlay geometry (UI2-SPEC v2 search template, 3-page round 11).
// ONE canonical layout table/function drives drawing, hit testing and test hooks,
// so geometry can never drift between them. No key rectangles overlap on any page.
enum {
  KB_PAGE_LETTERS = 0,
  KB_PAGE_123 = 1,
  KB_PAGE_SYMBOLS = 2,
  KB_PAGE_COUNT = 3
};
enum {
  KB_CODE_SHIFT = 200,
  KB_CODE_ERASE = 201,
  KB_CODE_PAGE = 202,
  KB_CODE_SPACE = 203,
  KB_CODE_DONE = 204,
  KB_CODE_CANCEL = 205
};
enum KbKeyKind {
  KB_KIND_KEY = 0,   // paper key, single character label from code
  KB_KIND_SPACE,     // paper space key
  KB_KIND_PAGE,      // slate page cycle key (123 / #+= / ABC)
  KB_KIND_DONE,      // slate Done key
  KB_KIND_SHIFT,     // slate shift key (letters page only)
  KB_KIND_ERASE,     // slate erase key
  KB_KIND_CANCEL     // header tool Cancel key
};
struct KbKey {
  short x, y, w, h;
  short code;
  const char *label;
  uint8_t kind;
};
#define KB_MAX_KEYS 40
static const int kKbRowY[4] = {280, 330, 380, 430};
static const int kKbPitch = 36;
static const int kKbKeyW = 34;
static const int kKbKeyH = 46;

// Fill out (up to max) with every drawn clickable key on page 0..2, including
// Cancel, Shift, Erase, page key, space and Done. Returns total count (0 invalid).
static int kb_layout_page(int page, KbKey *out, int max) {
  if (page < 0 || page >= KB_PAGE_COUNT) return 0;
  KbKey tmp[KB_MAX_KEYS];
  int n = 0;
  auto add = [&](int x, int y, int w, int h, int code, const char *label, KbKeyKind kind) {
    if (n < KB_MAX_KEYS) {
      KbKey &k = tmp[n++];
      k.x = (short)x; k.y = (short)y; k.w = (short)w; k.h = (short)h;
      k.code = (short)code; k.label = label; k.kind = (uint8_t)kind;
    }
  };
  const char *rows[3];
  int x0[3];
  if (page == KB_PAGE_LETTERS) {
    rows[0] = "QWERTYUIOP"; rows[1] = "ASDFGHJKL"; rows[2] = "ZXCVBNM";
    x0[0] = 1; x0[1] = 19; x0[2] = 55;
  } else if (page == KB_PAGE_123) {
    rows[0] = "1234567890";
    rows[1] = "!@#$%^&*()";
    rows[2] = "-_+=.,:;";
    x0[0] = x0[1] = x0[2] = 1;
  } else {
    rows[0] = "?/\\'\"<>[]{";
    rows[1] = "}|~`-_+=.,";
    rows[2] = ":;@#!$%&";
    x0[0] = x0[1] = x0[2] = 1;
  }
  for (int r = 0; r < 3; r++) {
    const char *row = rows[r];
    const int len = (int)strlen(row);
    for (int i = 0; i < len; i++) {
      const int x = x0[r] + i * kKbPitch;
      // Symbol pages keep row 2 at 8 keys max (ends x 287) so erase (309..358) is clear.
      add(x, kKbRowY[r], kKbKeyW, kKbKeyH, (unsigned char)row[i], nullptr, KB_KIND_KEY);
    }
  }
  if (page == KB_PAGE_LETTERS)
    add(1, 380, 50, kKbKeyH, KB_CODE_SHIFT, nullptr, KB_KIND_SHIFT);
  add(309, 380, 50, kKbKeyH, KB_CODE_ERASE, nullptr, KB_KIND_ERASE);
  add(1, 430, 70, kKbKeyH, KB_CODE_PAGE,
      page == KB_PAGE_LETTERS ? "123" : (page == KB_PAGE_123 ? "#+=" : "ABC"), KB_KIND_PAGE);
  add(73, 430, 192, kKbKeyH, KB_CODE_SPACE, "space", KB_KIND_SPACE);
  add(267, 430, 92, kKbKeyH, KB_CODE_DONE, "Done", KB_KIND_DONE);
  add(262, 39, 92, 40, KB_CODE_CANCEL, "Cancel", KB_KIND_CANCEL);
  const int copy_n = out ? (max < n ? (max < 0 ? 0 : max) : n) : 0;
  for (int i = 0; i < copy_n; i++) out[i] = tmp[i];
  return n;
}

// Key code: 0..127 raw key char, 200 shift, 201 erase, 202 page cycle, 203 space,
// 204 done, 205 cancel, -1 none. Shared by hit testing and the test hook.
static int kb_hit_page(int page, float x, float y) {
  KbKey keys[KB_MAX_KEYS];
  const int n = kb_layout_page(page, keys, KB_MAX_KEYS);
  for (int i = 0; i < n; i++) {
    const KbKey &k = keys[i];
    if (x >= (float)k.x && x < (float)(k.x + k.w) && y >= (float)k.y && y < (float)(k.y + k.h))
      return k.code;
  }
  return -1;
}

static int kb_key_at_impl(const Ui2App &, float x, float y) { return kb_hit_page(g_kb.page, x, y); }

static void kb_activate(Ui2App &app, int key) {
  if (key < 0) return;
  if (key == KB_CODE_CANCEL) {
    ui2_keyboard_close(app);
    app.dirty = true;
    return;
  }
  if (key == KB_CODE_DONE) {
    Ui2KeyboardDone done = app.kb_done;
    char txt[sizeof(app.kb_text)];
    copy_str(txt, sizeof(txt), app.kb_text);
    ui2_keyboard_close(app);
    app.dirty = true;
    if (done) done(app, txt);
    return;
  }
  if (key == KB_CODE_SHIFT) {
    if (g_kb.page == KB_PAGE_LETTERS) g_kb.shift = !g_kb.shift;
    app.dirty = true;
    return;
  }
  if (key == KB_CODE_PAGE) {
    g_kb.page = (g_kb.page + 1) % KB_PAGE_COUNT;
    g_kb.shift = false;
    app.dirty = true;
    return;
  }
  if (key == KB_CODE_ERASE) {
    size_t len = strlen(app.kb_text);
    if (len > 0) {
      app.kb_text[len - 1] = 0;
      app.dirty = true;
    }
    return;
  }
  if (key == KB_CODE_SPACE) key = ' ';
  if (g_kb.page == KB_PAGE_LETTERS && key >= 'A' && key <= 'Z') {
    key = g_kb.shift ? key : (key - 'A' + 'a');
    g_kb.shift = false;
  }
  size_t len = strlen(app.kb_text);
  if (len < (size_t)app.kb_max) {
    app.kb_text[len] = (char)key;
    app.kb_text[len + 1] = 0;
    app.dirty = true;
  }
}

static void draw_keyboard(Ui2App &app) {
  if (!app.kb_open) return;
  const int by0 = band_top(), by1 = band_bottom();
  if (by0 > HALO_H - 1 || by1 < 0) return;
  // Full-page keyboard (search/login layout): white page above, keyboard below.
  // On Search the page itself draws the white results area and rows; leave them visible while typing.
  const Ui2Page *top = ui2_nav_top();
  const bool search_page = top && top->screen == UI2_SCR_SEARCH;
  if (!search_page) ui2_fill(0, 32, HALO_W - 1, HALO_H - 1, 0xFFFFFF);
  // Header strip + field + Cancel: y 32..83 (the bar above y 32 stays visible).
  if (by1 >= 32 && by0 <= 83) {
    ui2_tile_pic("strip_tool", 0, 32, 360, 52);
    // Text field (UI2-SPEC v2 search template: field 6,37 250x42; text baseline 65).
    ui2_field_draw(6, 37, 250, 42);
    // Search keeps the magnifier; other pages use the icon set by the caller
    // (e.g. sign_lock for Wi-Fi) or no icon at all, shifting the text left.
    const char *icon = nullptr;
    if (search_page)
      icon = "sign_find";
    else if (app.kb_icon[0])
      icon = app.kb_icon;
    const int text_x = icon ? 46 : 18;
    const int text_max = icon ? 196 : 224;
    const HaloFont *f17 = ui2_font("bold19");
    if (app.kb_text[0]) {
      int w = ui2_text_style(UI2_TS_ROW, app.kb_text, text_x, 65, 0, text_max);
      int cx = text_x + w + 2;
      if (cx > 250) cx = 250;
      ui2_fill(cx, 48, cx + 1, 68, UI2_COL_BLUE);
    } else if (f17) {
      ui2_text(*f17, app.kb_title[0] ? app.kb_title : "Search", text_x, 65 - f17->ascent, 0x8A8F96,
               UI2_TEXT_PLAIN, 0, 0, -1, (float)text_max);
    }
    ui2_tool_button_draw(UI2_TOOL_SLATE, 262, 39, 92, "Cancel", false, 40);
    if (icon) ui2_pic_draw_name(icon, 16, 45);
  }
  // Non-search white area y84..275: heading (network name) + short hint.
  if (!search_page && by1 >= 84 && by0 <= 275) {
    const char *head = app.kb_heading[0] ? app.kb_heading : app.kb_title;
    const char *hint = app.kb_hint;
    const bool has_head = head && head[0];
    const bool has_hint = hint && hint[0];
    if (has_head && has_hint) {
      ui2_text_style(UI2_TS_ROW, head, 180, 172, 1, 320);
      ui2_text_style(UI2_TS_SUB_SETTINGS, hint, 180, 204, 1, 320);
    } else if (has_head) {
      ui2_text_style(UI2_TS_ROW, head, 180, 190, 1, 320);
    } else if (has_hint) {
      ui2_text_style(UI2_TS_SUB_SETTINGS, hint, 180, 190, 1, 320);
    }
  }
  // Keyboard background gradient 276..480 and keys.
  if (by1 < 276) return;
  ui2_gradient_v(0, 276, HALO_W - 1, HALO_H - 1, 0xB9C2CE, 0x8F9BAB);
  ui2_fill(0, 276, HALO_W - 1, 276, 0x5E6A7A);
  ui2_fill(0, 277, HALO_W - 1, 277, 0xFFFFFF);

  KbKey keys[KB_MAX_KEYS];
  const int n = kb_layout_page(g_kb.page, keys, KB_MAX_KEYS);
  for (int idx = 0; idx < n; idx++) {
    const KbKey &k = keys[idx];
    const bool pressed = app.kb_arm == k.code;
    switch (k.kind) {
      case KB_KIND_CANCEL:
        ui2_tool_button_draw(UI2_TOOL_SLATE, k.x, k.y, k.w, "Cancel", false, k.h);
        break;
      case KB_KIND_SHIFT: {
        // Lit (blue key_slate_down) while SHIFT is latched, not only under a finger.
        const bool lit = pressed || g_kb.shift;
        ui2_key_draw(UI2_KEY_SLATE, k.x, k.y, k.w, k.h, lit);
        ui2_pic_draw_name("key_shift", k.x + (k.w - 28) / 2, k.y + 8);
        break;
      }
      case KB_KIND_ERASE:
        ui2_key_draw(UI2_KEY_SLATE, k.x, k.y, k.w, k.h, pressed);
        ui2_pic_draw_name("key_erase", k.x + (k.w - 28) / 2, k.y + 8);
        break;
      case KB_KIND_PAGE:
        ui2_key_draw(UI2_KEY_SLATE, k.x, k.y, k.w, k.h, pressed);
        ui2_text_style(UI2_TS_BUTTON, k.label, k.x + k.w / 2, k.y + 28, 1, k.w - 8);
        break;
      case KB_KIND_SPACE:
        ui2_key_draw(UI2_KEY_PAPER, k.x, k.y, k.w, k.h, pressed);
        ui2_text_style(UI2_TS_BUTTON_DARK, "space", k.x + k.w / 2, k.y + 28, 1, k.w - 12);
        break;
      case KB_KIND_DONE:
        ui2_key_draw(UI2_KEY_SLATE, k.x, k.y, k.w, k.h, pressed);
        ui2_text_style(UI2_TS_BUTTON, "Done", k.x + k.w / 2, k.y + 28, 1, k.w - 8);
        break;
      default: {  // KB_KIND_KEY: paper key with one-character label
        ui2_key_draw(UI2_KEY_PAPER, k.x, k.y, k.w, k.h, pressed);
        char label[2];
        char ch = (char)k.code;
        // Letters show lowercase normally and capitals only while SHIFT is on.
        if (g_kb.page == KB_PAGE_LETTERS && ch >= 'A' && ch <= 'Z')
          ch = g_kb.shift ? ch : (char)(ch - 'A' + 'a');
        label[0] = ch;
        label[1] = 0;
        ui2_text_style(UI2_TS_KEY, label, k.x + k.w / 2, k.y + 29, 1, k.w);
        break;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Input: bar, back drag, overlays
// ---------------------------------------------------------------------------
static void bar_input(Ui2App &app) {
  HaloFinger &f = halo_finger;
  Ui2Page *top = ui2_nav_top();
  if (!top) return;
  uint32_t flags = bar_flags_impl(top->screen);
  if (flags & UI2_BARF_NONE) return;
  const bool has_back = (flags & UI2_BARF_NO_BACK) == 0;
  const bool has_play = bar_shows_play(app, flags);
  if (f.pressed && !f.owner) {
    app.bar_arm = 0;
    app.bar_hold_fired = false;
    if (f.y0 < 44.0f) {
      if (f.x0 < 80.0f && has_back) app.bar_arm = 1;
      else if (f.x0 >= 280.0f && has_play) app.bar_arm = 3;
      else if (top->screen != UI2_SCR_HOME) app.bar_arm = 2;
      app.bar_press_ms = (uint32_t)(halo_ms() - (f.t0 ? (halo_ms() - f.t0) : 0));
    }
  }
  if (app.bar_arm && (!f.down || f.dragging || f.owner)) {
    if (f.dragging || f.owner) app.bar_arm = 0;
  }
  // Hold title bar 0.5 s -> Home (not on Home).
  if (app.bar_arm == 2 && f.down && !f.dragging && !f.owner && top->screen != UI2_SCR_HOME &&
      !app.bar_hold_fired) {
    if ((uint32_t)(halo_ms() - f.t0) >= 500u) {
      if (halo_finger_claim(&app)) {
        app.bar_hold_fired = true;
        app.bar_arm = 0;
        ui2_nav_home(true);
        return;
      }
    }
  }
  if (f.released && f.tap && !f.owner && app.bar_arm) {
    int a = app.bar_arm;
    app.bar_arm = 0;
    if (a == 1) {
      ui2_nav_pop(true);
    } else if (a == 3) {
      if ((app.has_track || live_playing(app)) && top->screen != UI2_SCR_NOW_PLAYING)
        ui2_nav_push(UI2_SCR_NOW_PLAYING, nullptr, true);
    } else if (a == 2) {
      const Ui2ScreenOps *ops = ops_for_screen(top->screen);
      if (ops && ops->bar_tap) ops->bar_tap(app, *top);
    }
  }
  if (!f.down) app.bar_arm = 0;
}

// Reset Settings: wallpaper, clock face, lock and idle page live in halo.prefs, which the player's own reset does not touch.
static void forget_looks() {
  for (const char *key : {"display/wallpaper", "display/clock_face", "display/lock_screen", "display/time_on_wake",
                          "display/idle_screen", "display/charge_clock", "display/quick_panel"})
    if (int32_t v; halo_prefs_get_i32(key, &v)) halo_prefs_remove(key);  // every remove writes the file
  ui3_wall_load();
  ui3_clock_load();
}

static void update_confirm_dialog(Ui2App &app, float dt) {
  HaloFinger &f = halo_finger;
  if (app.confirm_action != UI2_CONFIRM_NONE) {
    anim_step(app.confirm_anim, true, dt, 0.13f);
    if (f.pressed && !f.owner) {
      app.arm_confirm = 0;
      if (f.y0 >= (float)kDlgTouchY && f.y0 < (float)(kDlgTouchY + kDlgTouchH)) {
        if (f.x0 >= (float)kDlgCancelTouchX && f.x0 < (float)(kDlgCancelTouchX + kDlgTouchW))
          app.arm_confirm = 2;
        else if (f.x0 >= (float)kDlgConfirmTouchX &&
                 f.x0 < (float)(kDlgConfirmTouchX + kDlgTouchW) && app.confirm_err_rc == 0)
          app.arm_confirm = 1;
      }
    }
    if (f.released && f.tap && !f.owner && app.arm_confirm) {
      int a = app.arm_confirm;
      app.arm_confirm = 0;
      if (a == 2) {
        ui2_confirm_close(app);
      } else if (a == 1) {
        int rc = HUI_ERR_ARG;
        if (app.confirm_action == UI2_CONFIRM_POWER_OFF)
          rc = hui_power_off();
        else if (app.confirm_action == UI2_CONFIRM_REBOOT)
          rc = hui_reboot();
        else if (app.confirm_action == UI2_CONFIRM_RESET_SETTINGS)
          rc = hui_settings_reset();
        if (rc == HUI_OK) {
          if (app.confirm_action == UI2_CONFIRM_RESET_SETTINGS) {
            forget_looks();
            ui2_toast_push(app, "Settings reset");
            ui2_refresh_playback(app);
            ui2_refresh_services(app);
          }
          ui2_confirm_close(app);
          app.dirty = true;
        } else {
          app.confirm_err_rc = rc < 0 ? rc : -1;
          if (app.confirm_action == UI2_CONFIRM_POWER_OFF)
            app.power_err_rc = app.confirm_err_rc;
          else if (app.confirm_action == UI2_CONFIRM_REBOOT)
            app.reboot_err_rc = app.confirm_err_rc;
          else
            app.reset_err_rc = app.confirm_err_rc;
          app.dirty = true;
        }
      }
    }
    if (!f.down && app.arm_confirm) app.arm_confirm = 0;
  } else if (app.confirm_anim > 0.0f) {
    anim_step(app.confirm_anim, false, dt, 0.13f);
  }
  if (app.confirm_action == UI2_CONFIRM_NONE && app.confirm_anim <= 0.0f)
    app.confirm_shown_action = UI2_CONFIRM_POWER_OFF;
}

static void update_battery_low(Ui2App &app, float dt) {
  HaloFinger &f = halo_finger;
  if (app.battery_low_open) {
    anim_step(app.battery_low_anim, true, dt, 0.13f);
    if ((int32_t)(halo_ms() - app.battery_low_until_ms) >= 0) {
      ui2_battery_low_close(app);
    } else if (f.pressed && !f.owner) {
      app.battery_low_arm = 0;
      if (f.x0 >= (float)kLowOkTouchX && f.x0 < (float)(kLowOkTouchX + kLowOkTouchW) &&
          f.y0 >= (float)kLowOkTouchY && f.y0 < (float)(kLowOkTouchY + kLowOkTouchH))
        app.battery_low_arm = 1;
    }
    if (f.released && f.tap && !f.owner) {
      if (app.battery_low_arm == 1) ui2_battery_low_close(app);
      app.battery_low_arm = 0;
    }
    if (!f.down) app.battery_low_arm = 0;
  } else if (app.battery_low_anim > 0.0f) {
    anim_step(app.battery_low_anim, false, dt, 0.13f);
  }
}

// The keyboard overlay consumes touches only where it is drawn: its header strip
// (Cancel/field, y 44..83; the top bar owns y 0..43) and its body y >= 276.
// On Search the live result rows y 84..275 belong to the page; other pages have
// a blank white keyboard page there, so that area stays consumed.
static bool kb_consumes_point(const Ui2App &, float x, float y) {
  (void)x;
  if (y < 44.0f) return false;
  if (y < 84.0f) return true;
  if (y < 276.0f) {
    const Ui2Page *top = ui2_nav_top();
    return !(top && top->screen == UI2_SCR_SEARCH);
  }
  return true;
}

static void update_keyboard(Ui2App &app) {
  HaloFinger &f = halo_finger;
  if (!app.kb_open) return;
  if (f.pressed && !f.owner) {
    if (kb_consumes_point(app, f.x0, f.y0)) {
      const int k = kb_key_at_impl(app, f.x0, f.y0);
      if (k != app.kb_arm) app.dirty = true;
      app.kb_arm = k;
      halo_finger_claim(&app);
    } else if (app.kb_arm != -1) {
      app.kb_arm = -1;
      app.dirty = true;
    }
  } else if (f.down && f.owner == &app) {
    // Keep the pressed key while the finger stays inside it.
    const int k = kb_key_at_impl(app, f.x, f.y);
    if (k != app.kb_arm) {
      app.kb_arm = k;
      app.dirty = true;
    }
  }
  if (f.released && f.owner == &app) {
    if (f.tap && app.kb_arm >= 0) {
      const int k = kb_key_at_impl(app, f.x, f.y);
      if (k == app.kb_arm) kb_activate(app, k);
    }
    if (app.kb_arm != -1) app.dirty = true;
    app.kb_arm = -1;
  }
  if (!f.down && app.kb_arm != -1) {
    app.kb_arm = -1;
    app.dirty = true;
  }
}

// Back swipe: rightward horizontal drag on a non-home page, started anywhere
// except controls that already claimed the finger (sliders, scrubber, strip).
static void back_gesture_update(Ui2App &app) {
  HaloFinger &f = halo_finger;
  if (app.depth <= 0) {
    app.back_drag_active = false;
    return;
  }
  Ui2Page *top = ui2_nav_top();
  if (!top) return;
  const Ui2ScreenOps *ops = ops_for_screen(top->screen);
  if (app.back_drag_active) {
    if (f.down) {
      float dx = f.x - app.back_drag_x0;
      if (dx < 0) dx = 0;
      if (dx > (float)HALO_W) dx = (float)HALO_W;
      if (dx != app.trans_t) {
        app.trans_t = dx;
        app.dirty = true;
      }
      halo_finger_claim(&app);
    } else {
      const float dx = app.trans_t;
      const bool go_back = dx > (float)HALO_W / 3.0f || f.vx > 300.0f;
      app.back_drag_active = false;
      app.trans_mode = UI2_TRANS_POP;
      app.trans_start_dx = dx;
      app.trans_t = 0.0f;
      app.trans_finish_pop = go_back;
      // Speed-based release completion capped at 200 ms (UI2-SPEC 8); 60 px
      // remainder -> 133 ms, matching the measured nano 132-137 ms. Linear POP
      // progress is already used in draw_transition.
      const float rem = fabsf((go_back ? (float)HALO_W : 0.0f) - dx);
      app.trans_dur = fminf(0.20f, fmaxf(0.05f, rem / 450.0f));
      app.trans_parent_home = app.depth > 0 && app.pages[app.depth - 1].screen == UI2_SCR_HOME;
      app.dirty = true;
      if (go_back && dx >= (float)HALO_W) {
        app.trans_mode = UI2_TRANS_POP;
        app.trans_t = 1.0f;
      }
    }
    return;
  }
  if (!f.down || !f.dragging || !f.horiz || f.owner) return;
  if (f.x <= f.x0) return;  // back is rightward only
  if (app.trans_mode != UI2_TRANS_NONE) return;
  if (ops && ops->back_blocked && ops->back_blocked(app, *top)) return;
  if (!halo_finger_claim(&app)) return;
  app.back_drag_active = true;
  app.back_drag_x0 = f.x0;
  app.trans_mode = UI2_TRANS_DRAG_BACK;
  app.trans_t = clampf(f.x - f.x0, 0.0f, (float)HALO_W);
  app.trans_kept_ready = false;
  app.trans_finish_pop = false;
  app.trans_zoom = false;
  app.trans_parent_home = app.depth > 0 && app.pages[app.depth - 1].screen == UI2_SCR_HOME;
  app.dirty = true;
  halo_damage_all();
}

static void transitions_tick(Ui2App &app, float dt) {
  if (app.trans_mode == UI2_TRANS_DRAG_BACK) return;
  if (app.trans_mode == UI2_TRANS_NONE) return;
  if (app.trans_mode == UI2_TRANS_PUSH) {
    app.trans_t += dt / app.trans_dur;
    if (app.trans_t >= 1.0f) {
      app.trans_t = 1.0f;
      app.trans_mode = UI2_TRANS_NONE;
      app.trans_kept_ready = false;
      clear_parent_pressed_row(app);
    }
    app.dirty = true;
  } else if (app.trans_mode == UI2_TRANS_POP) {
    app.trans_t += dt / app.trans_dur;
    if (app.trans_t >= 1.0f) {
      app.trans_t = 1.0f;
      const bool finish = app.trans_finish_pop;
      app.trans_mode = UI2_TRANS_NONE;
      app.trans_kept_ready = false;
      clear_parent_pressed_row(app);
      if (finish && app.depth > 0) {
        page_close_ui(app.pages[app.depth]);
        app.pages[app.depth] = Ui2Page{};
        app.depth--;
      }
      app.dirty = true;
    } else {
      app.dirty = true;
    }
  }
  if (app.home_flyin_active) {
    app.home_flyin_t += dt;
    if (app.home_flyin_t >= app.home_flyin_dur) {
      app.home_flyin_t = app.home_flyin_dur;
      app.home_flyin_active = false;
    }
    app.dirty = true;
  }
}

// The wallpaper is made in slices while Home is out of sight. If Home comes before the last slice, the rest is made now:
// Home never shows a half-made picture or the wrong one.
static void wall_finish(void) {
  if (ui3_wall_busy()) ui3_wall_step(HALO_H);
}

// Render kept pages needed by current transition / modal dialog (called in tick,
// single-threaded, before draw so draw only shifts pixels).
static void ensure_kept_for_transition(Ui2App &app) {
  if (app.trans_mode == UI2_TRANS_NONE) return;
  if (app.trans_kept_ready) return;
  if (app.depth <= 1) wall_finish();
  ui3_wallpage_finish();
  if (app.depth <= 0) {
    app.trans_kept_ready = true;
    return;
  }
  // For both push/pop/drag: A = parent (depth-1), B = child (depth).
  if (app.trans_mode == UI2_TRANS_PUSH) {
    // Home zoom: the growing page carries its own bar; Home keeps its bar too.
    const bool with_bar = app.trans_zoom;
    render_kept_chrome(app, UI2_KEEP_A, app.pages[app.depth - 1], with_bar);
    render_kept_chrome(app, UI2_KEEP_B, app.pages[app.depth], with_bar);
  } else {
    // pop / drag: parent is depth-1, child is depth (still on stack).
    render_kept_chrome(app, UI2_KEEP_A, app.pages[app.depth - 1]);
    render_kept_chrome(app, UI2_KEEP_B, app.pages[app.depth]);
  }
  app.trans_kept_ready = true;
}

static void ensure_kept_dark(Ui2App &app) {
  const bool need = ui2_confirm_is_open(app) || ui2_battery_low_is_open(app);
  if (!need) {
    g_dark_valid = false;
    return;
  }
  uint64_t marker = 0;
  if (app.confirm_action != UI2_CONFIRM_NONE) marker = app.confirm_serial;
  else if (app.battery_low_open) marker = 0xB7710000ull + (uint64_t)app.battery_low_pct;
  else marker = 0;
  Ui2Page *top = ui2_nav_top();
  if (!g_dark_valid || g_dark_serial != marker || g_dark_depth != app.depth) {
    if (top) {
      ui3_wallpage_finish();
      // Render the whole page (content + bar) straight into the dark slot, then
      // darken that filled buffer. Dimming an untouched slot would show black.
      render_kept_chrome(app, UI2_KEEP_DARK, *top, true);
      ui2_dim_page_buf(g_keep[UI2_KEEP_DARK], HALO_W, 0, 0, HALO_W, HALO_H, 0.395f);
      g_dark_valid = true;
      g_dark_serial = marker;
      g_dark_depth = app.depth;
    }
  }
  g_dark_marker = marker;
}

// ---------------------------------------------------------------------------
// Drawing transition
// ---------------------------------------------------------------------------
static void draw_transition(Ui2App &app) {
  if (app.depth <= 0) return;
  const int mode = app.trans_mode;
  float u = 0.0f;
  if (mode == UI2_TRANS_DRAG_BACK) {
    u = clampf(app.trans_t / (float)HALO_W, 0.0f, 1.0f);
  } else if (mode == UI2_TRANS_POP) {
    const float dx = clampf(app.trans_start_dx + (((app.trans_finish_pop ? (float)HALO_W : 0.0f) -
                                                    app.trans_start_dx) *
                                                   clampf(app.trans_t, 0.0f, 1.0f)),
                            0.0f, (float)HALO_W);
    u = dx / (float)HALO_W;
  } else if (mode == UI2_TRANS_PUSH) {
    const float t = clampf(app.trans_t, 0.0f, 1.0f);
    const float e = 1.0f - (1.0f - t) * (1.0f - t);
    u = e;
  }

  if (mode == UI2_TRANS_PUSH) {
    if (app.trans_zoom) {
      // Home stays bright and still; the new page grows from the screen centre.
      int w = (int)lroundf((float)HALO_W * u);
      int h = (int)lroundf((float)HALO_H * u);
      if (w < 1) w = 1;
      if (h < 1) h = 1;
      int x = (HALO_W - w) / 2;
      int y = (HALO_H - h) / 2;
      if (y <= hb.y && hb.y + hb.rows <= y + h) {
        kept_blit_part(UI2_KEEP_A, 0, 256, 0, x - 1);
        kept_blit_part(UI2_KEEP_A, 0, 256, x + w, HALO_W - 1);
      } else {
        kept_blit(UI2_KEEP_A, 0, 0, 256);
      }
      ui2_kept_draw_scaled(UI2_KEEP_B, x, y, w, h);
    } else {
      const int dx = (int)lroundf(u * (float)HALO_W);
      kept_blit(UI2_KEEP_A, -dx, 0, 256);
      kept_blit(UI2_KEEP_B, HALO_W - dx, 0, 256);
    }
  } else {
    // pop / drag: child B slides right by dx, parent A comes in from the left.
    if (app.trans_parent_home) {
      // Home lies still under the child, brightness 0.5 + 0.5 * (dx / W).
      int level = 128 + (int)lroundf(127.0f * u);
      if (level > 255) level = 255;
      const int dx = (int)lroundf(u * (float)HALO_W);
      kept_blit_part(UI2_KEEP_A, 0, level, 0, dx - 1);
      kept_blit(UI2_KEEP_B, dx, 0, 256);
    } else {
      const int dx = (int)lroundf(u * (float)HALO_W);
      kept_blit(UI2_KEEP_A, dx - HALO_W, 0, 256);
      kept_blit(UI2_KEEP_B, dx, 0, 256);
    }
  }
}

// ---------------------------------------------------------------------------
// Draw overlays (called after page/bar)
// ---------------------------------------------------------------------------
static void draw_overlays(Ui2App &app) {
  draw_volume_overlay(app);
  draw_toast_overlay(app);
  if (ui2_confirm_is_open(app)) draw_confirm_dialog(app);
  if (ui2_battery_low_is_open(app)) draw_battery_low(app);
  if (app.kb_open) draw_keyboard(app);
}

// ---------------------------------------------------------------------------
// Lifecycle setup
// ---------------------------------------------------------------------------
static void setup_home_page(Ui2App &app) {
  app.depth = 0;
  for (int i = 0; i < UI2_MAX_DEPTH; i++) app.pages[i] = Ui2Page{};
  Ui2Page &h = app.pages[0];
  h.screen = UI2_SCR_HOME;
  h.group = UI2_GROUP_HOME;
  const Ui2ScreenOps *ops = ops_for_screen(UI2_SCR_HOME);
  if (ops && ops->enter) ops->enter(app, h);
}

// Clock text for the bar/Home/General Time row: UTC + CFG_TZ_MINUTES, 24h or 12h from
// CFG_CLOCK_24H, using the same precedence as the Time wheel page (system realtime, then
// diagnostics/fake clock). Never relies on the process's local timezone. Empty when nobody set the clock.
static void ui2_app_format_clock_utc(const Ui2App &app, char *buf, size_t n) {
  if (!buf || n == 0) return;
  buf[0] = 0;
  int32_t v24 = hui_setting_get(HUI_SET_CLOCK_24H);
  const bool h24 = (v24 == HUI_VALUE_INVALID) ? true : (v24 > 0);
  int32_t vtz = hui_setting_get(HUI_SET_TZ_MINUTES);
  int tz = (vtz == HUI_VALUE_INVALID) ? 0 : (int)vtz;
  if (tz < -720) tz = -720;
  if (tz > 840) tz = 840;
  int64_t now = halo_system_realtime_sec();
  if (!halo_system_clock_valid()) {
    if (app.diag.clock_ok && app.diag.clock_unix > 0) now = app.diag.clock_unix;
    else {
      now = hui_get_clock();
      if (now <= 1735689600LL) return;  // before 2025, as halo_system_clock_valid()
    }
  }
  int64_t local = now + (int64_t)tz * 60;
  int64_t days = local / 86400;
  int64_t rem = local % 86400;
  if (rem < 0) { rem += 86400; days--; }
  (void)days;
  const int hour = (int)(rem / 3600);
  const int minute = (int)((rem % 3600) / 60);
  if (h24) {
    snprintf(buf, n, "%02d:%02d", hour, minute);
  } else {
    int hr = hour % 12;
    if (hr == 0) hr = 12;
    snprintf(buf, n, "%d:%02d %s", hr, minute, hour >= 12 ? "PM" : "AM");
  }
}

extern "C" int ui2_app_covers(void);
extern "C" void ui2_app_init(void) {
  halo_hiby_set_cover_check(ui2_app_covers);
  Ui2App &app = g_app;
  app = Ui2App{};
  ui2_cover_cache_reset();
  hui_init();
  memset(&app.pb, 0, sizeof(app.pb));
  memset(&app.live, 0, sizeof(app.live));
  memset(&app.tr, 0, sizeof(app.tr));
  memset(&app.caps, 0, sizeof(app.caps));
  memset(&app.services, 0, sizeof(app.services));
  memset(&app.diag, 0, sizeof(app.diag));
  memset(&app.keys, 0, sizeof(app.keys));
  memset(&app.scan, 0, sizeof(app.scan));
  app.track_id = 0;
  app.has_track = false;
  app.diag_primed = false;
  app.services_last_ms = 0;
  app.np_time = 0.0f;
  app.lyrics_state = 0;
  app.lyrics_track = 0;
  app.lyrics_count = 0;
  app.toast_showing = false;
  app.toast_qn = 0;
  app.toast_anim = 0.0f;
  app.battery_bucket = -1;
  app.battery_low_once = false;
  app.confirm_serial = 0;
  app.kb_serial = 0;
  g_kb = KbViewState{};
  g_dark_valid = false;
  g_dark_serial = 0;
  g_dark_depth = -1;
  g_dark_marker = 0;
  ui2_refresh_services(app);
  ui2_refresh_playback(app);
  app.bt_setting_on = hui_setting_get(HUI_SET_BT_ON) > 0;
  halo_input_set_keys_screen_off(hui_setting_get(HUI_SET_KEYS_SCREEN_OFF) != 0);
  halo_diag_reset();
  ui2_poll_diag(app, true, 0);
  int bl = halo_system_brightness_get();
  app.brightness = bl <= 0 ? 0 : (bl * 100 + 127) / 255;
  if (app.brightness > 100) app.brightness = 100;
  halo_diag_led_status(&app.led);
  ui2_app_format_clock_utc(app, app.clock_buf, sizeof(app.clock_buf));
  setup_home_page(app);
  app.inited = true;
  app.setup_done = false;
  ui3_shade_init(app);
  ui3_wall_load();
  wall_finish();  // nothing is on the glass yet
  app.dirty = true;
  halo_damage_all();
}

extern "C" void ui2_app_setup(void) {
  Ui2App &app = g_app;
  if (!app.inited) {
    ui2_app_init();
    app = g_app;
  }
  if (!app.setup_done) {
    halo_diag_reset();
    ui2_poll_diag(app, true, 0);
    halo_diag_led_status(&app.led);
    hui_get_live_info(&app.live);
    ui2_app_format_clock_utc(app, app.clock_buf, sizeof(app.clock_buf));
    app.setup_done = true;
    app.dirty = true;
    halo_damage_all();
  }
}

// ---------------------------------------------------------------------------
// Tick
// ---------------------------------------------------------------------------
static bool playback_other_changed(const hui_playback &a, const hui_playback &b) {
  return a.state != b.state || a.track_id != b.track_id || a.index != b.index ||
         a.count != b.count || a.volume != b.volume || a.volume_fixed != b.volume_fixed ||
         a.shuffle != b.shuffle || a.repeat != b.repeat || a.port != b.port || a.codec != b.codec ||
         a.out != b.out || a.file_rate != b.file_rate || a.out_rate != b.out_rate ||
         a.file_bits != b.file_bits || a.file_channels != b.file_channels ||
         a.bit_perfect != b.bit_perfect || a.dsp_bypassed != b.dsp_bypassed ||
         a.live != b.live || a.underruns != b.underruns || a.duration_ms != b.duration_ms;
}

// External live source metadata/caps/duration change (position is handled
// per-page below so a live clock only dirties the Now Playing time display).
static bool live_info_changed(const hui_live_info &a, const hui_live_info &b) {
  return a.kind != b.kind || a.playing != b.playing || a.can_pause != b.can_pause ||
         a.can_prev != b.can_prev || a.can_next != b.can_next || a.can_seek != b.can_seek ||
         a.duration_ms != b.duration_ms || strcmp(a.title, b.title) != 0 ||
         strcmp(a.artist, b.artist) != 0 || strcmp(a.format, b.format) != 0;
}

static void handle_event(Ui2App &app, const hui_event &ev) {
  Ui2Page *top = ui2_nav_top();
  switch (ev.type) {
    case HUI_EV_PLAY_ERROR:
    case HUI_EV_NOTICE:
      ui2_toast_push_event(app, ev.type, ev.text, ev.value);
      break;
    case HUI_EV_LIST:
      for (int i = 0; i <= app.depth; i++) ui2_list_on_event(app, app.pages[i].list, ev);
      break;
    case HUI_EV_LIBRARY:
      ui2_refresh_playback(app);
      for (int i = 0; i <= app.depth; i++) {
        Ui2Page &p = app.pages[i];
        if (p.list.open || p.launch.has_query) {
          if (p.list.open) ui2_list_close(p.list);
          ui2_list_open(app, p.list, p.list.query);
        }
      }
      break;
    case HUI_EV_ART:
      if (ev.value > 0 && !ui3_shade_active()) app.dirty = true;  // not damage at once: the preview may be half made
      break;
    case HUI_EV_LYRICS:
      if (ev.id == app.lyrics_track) {
        if (ev.value > 0) {
          ui2_lyrics_capture(app, ev.value);
        } else {
          app.lyrics_count = 0;
          app.lyrics_state = ev.value == 0 ? 3 : 4;
        }
      }
      break;
    case HUI_EV_SCAN:
      hui_get_scan_status(&app.scan);
      break;
    case HUI_EV_TRACK:
      refresh_current_track(app);
      break;
    case HUI_EV_LIVE:
      // External source started/changed/ended: refresh the live snapshot and
      // service flags before module event callbacks see the event.
      ui2_refresh_playback(app);
      ui2_refresh_services(app);
      break;
    case HUI_EV_SERVICES:
    case HUI_EV_SETTING:
    case HUI_EV_SLEEP_DUE:
    case HUI_EV_BT_LIST:
    case HUI_EV_WIFI_LIST:
      ui2_refresh_services(app);
      break;
    case HUI_EV_POWER_OFF:
      if (ev.value == 1) {
        ui2_battery_low_show(app, app.diag.battery_percent_ok ? app.diag.battery_percent : 10);
      }
      break;
    default:
      break;
  }
  // Module callbacks for every open page (bottom to top).
  for (int i = 0; i <= app.depth; i++) {
    Ui2Page &p = app.pages[i];
    const Ui2ScreenOps *ops = ops_for_screen(p.screen);
    if (ops && ops->event) ops->event(app, p, ev);
  }
  (void)top;
}

extern "C" void ui2_app_tick(float dt) {
  Ui2App &app = g_app;
  if (!app.inited) ui2_app_setup();
  if (dt > 0.1f) dt = 0.1f;
  if (dt < 0.0f) dt = 0.0f;
  halo_finger_update();
  HaloFinger &f = halo_finger;
  ui2_press_tick();
  app.frame_no++;
  bool changed = false;
  bool anim_changed = false;

  hui_tick((uint32_t)(dt * 1000.0f + 0.5f));

  // Toast/overlay timers.
  float old_toast_anim = app.toast_anim;
  toast_tick(app, dt);
  if (app.toast_anim != old_toast_anim) changed = true;
  float old_vol_anim = app.volume_panel_anim;
  if (app.volume_panel_shown) {
    if ((int32_t)(halo_ms() - app.volume_panel_until_ms) >= 0 && !f.down) {
      app.volume_panel_anim -= dt > 0 ? dt / 0.1f : 1.0f;
      if (app.volume_panel_anim <= 0.0f) {
        app.volume_panel_anim = 0.0f;
        app.volume_panel_shown = false;
      }
    } else {
      app.volume_panel_anim = 1.0f;
    }
  }
  if (app.volume_panel_anim != old_vol_anim) changed = true;
  anim_changed = changed;
  changed = false;

  // Scan status.
  hui_scan_status old_scan = app.scan;
  hui_get_scan_status(&app.scan);
  if (memcmp(&old_scan, &app.scan, sizeof(app.scan)) != 0) changed = true;

  // Events.
  hui_event ev;
  while (hui_poll_event(&ev)) {
    changed = true;
    handle_event(app, ev);
  }

  // Services every 250 ms.
  if ((uint32_t)(halo_ms() - app.services_last_ms) >= 250u) {
    hui_caps old_caps = app.caps;
    hui_services old_services = app.services;
    ui2_refresh_services(app);
    if (memcmp(&old_caps, &app.caps, sizeof(app.caps)) != 0 ||
        memcmp(&old_services, &app.services, sizeof(app.services)) != 0)
      changed = true;
  }

  // Playback / live source / track snapshots.
  {
    hui_playback old_pb = app.pb;
    hui_live_info old_live = app.live;
    bool old_has = app.has_track;
    uint32_t old_tid = app.track_id;
    hui_track old_tr = app.tr;
    ui2_refresh_playback(app);
    Ui2Page *top = ui2_nav_top();
    const bool on_np = top && top->screen == UI2_SCR_NOW_PLAYING;
    if (playback_other_changed(old_pb, app.pb)) changed = true;
    else if (old_pb.position_ms != app.pb.position_ms && on_np) changed = true;
    if (live_info_changed(old_live, app.live)) changed = true;
    // Live position ticks the Now Playing time display only while playing on NP.
    if (on_np && app.live.kind != HUI_LIVE_NONE && app.live.playing &&
        old_live.position_ms != app.live.position_ms)
      changed = true;
    if (old_live.kind != app.live.kind || old_pb.live != app.pb.live)
      ui2_refresh_services(app);
    if (old_has != app.has_track || old_tid != app.track_id ||
        memcmp(&old_tr, &app.tr, sizeof(app.tr)) != 0)
      changed = true;
  }

  // Setting snapshot for the bar, and battery bucket hysteresis (never read in draw).
  {
    const bool bt_on = hui_setting_get(HUI_SET_BT_ON) > 0;
    halo_input_set_keys_screen_off(hui_setting_get(HUI_SET_KEYS_SCREEN_OFF) != 0);
    if (bt_on != app.bt_setting_on) {
      app.bt_setting_on = bt_on;
      changed = true;
    }
    const int pct = app.diag.battery_percent_ok ? app.diag.battery_percent : -1;
    const int bucket = battery_bucket_impl(pct, app.battery_bucket);
    if (bucket != app.battery_bucket) {
      app.battery_bucket = bucket;
      changed = true;
    }
  }

  // Safety net for delayed list answers.
  for (int i = 0; i <= app.depth; i++) {
    Ui2Page &p = app.pages[i];
    if (p.list.open && p.list.handle && !p.list.answered && hui_list_ready(p.list.handle)) {
      p.list.answered = true;
      p.list.error = 0;
      ui2_list_set_count(p.list, hui_list_count(p.list.handle), true);
      changed = true;
    }
  }

  // Diagnostics polling + LED restore bookkeeping.
  Ui2Page *top = ui2_nav_top();
  const bool diag_active = top && top->screen == UI2_SCR_DIAG;
  if (app.diag_screen_was_active && !diag_active) {
    if (halo_diag_led_status(&app.led) == 0 && app.led.active) halo_diag_led_restore();
    halo_diag_led_status(&app.led);
    changed = true;
  }
  if (diag_active) {
    halo_diag_keys_read(&app.keys);
    halo_diag_led_status(&app.led);
  }
  app.diag_screen_was_active = diag_active;
  {
    HaloDiagnostics old_diag = app.diag;
    ui2_poll_diag(app, false, diag_active ? HALO_DIAG_WINDOW_US / 1000u + 50u : 1000u);
    if (diag_active) {
      // Diagnostics screen shows every field; sample_ms alone must not dirty.
      HaloDiagnostics a = old_diag, b = app.diag;
      a.sample_ms = b.sample_ms = 0;
      if (memcmp(&a, &b, sizeof(a)) != 0) changed = true;
    } else if (old_diag.battery_percent_ok != app.diag.battery_percent_ok ||
               old_diag.battery_percent != app.diag.battery_percent ||
               old_diag.battery_charging_ok != app.diag.battery_charging_ok ||
               old_diag.battery_charging != app.diag.battery_charging) {
      changed = true;  // bar battery/sign
    }
  }

  // Anything above may show in a row (title, cover, playing mark): pictures of rows made before are out of date.
  if (changed) app.content_no++;
  changed |= anim_changed;

  // Clock (bar/Home time).
  {
    char tmp[16];
    ui2_app_format_clock_utc(app, tmp, sizeof(tmp));
    if (strcmp(tmp, app.clock_buf) != 0) {
      copy_str(app.clock_buf, sizeof(app.clock_buf), tmp);
      changed = true;
    }
  }

  // Battery low once per discharge (only when a real percentage is known).
  if (app.diag.battery_percent_ok && app.diag.battery_percent >= 0) {
    const bool charging = app.diag.battery_charging_ok && app.diag.battery_charging;
    if (charging || app.diag.battery_percent > 20) app.battery_low_once = false;
    if (!charging && app.diag.battery_percent <= 10 && !app.battery_low_once && !app.battery_low_open) {
      ui2_battery_low_show(app, app.diag.battery_percent);
      app.battery_low_once = true;
      changed = true;
    }
  }

  if (app.has_track && halo_display_is_on()) app.np_time += dt;

  ui3_wallpage_tick(app);

  // Lock page and the like: they keep their own picture, the page below gets no touch and does not repaint.
  ui3_shade_tick(app, dt);
  if (ui3_shade_touch(app)) return;

  // ---- updates: dialogs are modal; the keyboard is an overlay while pages keep ticking ----
  const bool kb_at_tick_start = app.kb_open;
  const bool was_modal = ui2_overlay_modal(app);
  float old_confirm_anim = app.confirm_anim;
  float old_low_anim = app.battery_low_anim;
  update_confirm_dialog(app, dt);
  update_battery_low(app, dt);
  update_keyboard(app);
  const bool modal = ui2_overlay_modal(app);
  const bool hard_modal = ui2_confirm_is_open(app) || ui2_battery_low_is_open(app);
  if (app.confirm_anim != old_confirm_anim || app.battery_low_anim != old_low_anim) changed = true;
  if (modal != was_modal) changed = true;

  // New touch stops a page transition where it is.
  if (app.trans_mode == UI2_TRANS_PUSH || app.trans_mode == UI2_TRANS_POP) {
    if (f.pressed) ui2_nav_finish_transition();
  }

  // Volume panel tap interception (panel itself does nothing).
  if (app.volume_panel_shown && f.pressed && !f.owner && !modal) {
    if (f.x0 >= 82 && f.x0 < 278 && f.y0 >= 142 && f.y0 < 338) halo_finger_claim(&app);
  }

  if (hard_modal) {
    // Confirm/battery dialog owns input; page update frozen (except animations decay cleanly).
    app.bar_arm = 0;
    if (f.down || f.pressed || f.released) changed = true;
  } else if (app.push_wait) {
    // Round 11: push is waiting for its first rows (max 80 ms). The child is
    // already top so its query/events/prefetch run, but it is not visible yet:
    // feed its update an inert finger so no touch reaches the hidden child and
    // ignore new touches until the wait resolves (draw shows the parent).
    HaloFinger saved_finger = halo_finger;
    halo_finger = HaloFinger{};
    Ui2Page *cur = ui2_nav_top();
    if (cur && cur->screen != -1) {
      const Ui2ScreenOps *ops = ops_for_screen(cur->screen);
      if (ops && ops->update) ops->update(app, *cur, dt);
    }
    ui2_group_home_tick(app, dt);
    ui2_group_library_tick(app, dt);
    ui2_group_settings_tick(app, dt);
    ui2_group_nowplaying_tick(app, dt);
    ui2_group_misc_tick(app, dt);
    halo_finger = saved_finger;
    app.bar_arm = 0;
    if (f.down || f.pressed || f.released) changed = true;
  } else if (app.trans_mode != UI2_TRANS_NONE) {
    // During push/pop/drag, keep module ticks running but no screen touch.
    if (app.trans_mode == UI2_TRANS_DRAG_BACK) back_gesture_update(app);
    app.dirty = true;
    changed = true;
  } else if (app.home_flyin_active) {
    // Fly-in animation; input waits.
    if (f.down || f.pressed || f.released) changed = true;
  } else {
    const bool kb = app.kb_open;
    Ui2Page *cur = ui2_nav_top();
    if (!kb) bar_input(app);

    // With the keyboard open the page still updates (live search results as keys arrive) and group ticks run; the
    // keyboard overlay only consumes touches in its own regions.
    if (cur && (cur->screen != -1)) {
      const Ui2ScreenOps *ops = ops_for_screen(cur->screen);
      if (ops && ops->update) ops->update(app, *cur, dt);
    }
    ui2_group_home_tick(app, dt);
    ui2_group_library_tick(app, dt);
    ui2_group_settings_tick(app, dt);
    ui2_group_nowplaying_tick(app, dt);
    ui2_group_misc_tick(app, dt);

    // Bar taps (back/title/play) work above the keyboard too. Run after the page update so a bar back pop closes the
    // keyboard and leaves the page without a second pop from the page's Cancel path.
    if (kb) bar_input(app);

    // Back swipe after the page had a chance to claim controls; not from the keyboard
    // or on a frame where a drag just dismissed it.
    if (!app.kb_open && !kb_at_tick_start) back_gesture_update(app);

    // Previous key hold 0.8 s = back on every page but Now Playing. Not in the dark: the page stays as it was.
    if (halo_display_is_on() && !app.kb_open && !kb_at_tick_start && app.depth > 0 && cur && cur->screen != UI2_SCR_NOW_PLAYING) {
      uint8_t down = halo_hiby_keys_down();
      if (down & HALO_HIBY_KEY_PREV) {
        app.prev_key_hold_ms += (int)(dt * 1000.0f + 0.5f);
        if (app.prev_key_hold_ms >= 800 && !app.prev_key_back_fired && !f.owner) {
          app.prev_key_back_fired = true;
          ui2_nav_pop(true);
        }
      } else {
        app.prev_key_hold_ms = 0;
        app.prev_key_back_fired = false;
      }
    } else {
      app.prev_key_hold_ms = 0;
      app.prev_key_back_fired = false;
    }
  }

  // Resolve a pending push wait after the child's update/events have run: start
  // the slide as soon as the first rows are ready (every slide frame then has
  // real rows), or at the 80 ms deadline with loading rows allowed.
  if (app.push_wait) {
    const Ui2Page *child = ui2_nav_top();
    const bool rows_pending = child && page_rows_pending(*child);
    const uint32_t elapsed = (uint32_t)(halo_ms() - app.push_wait_t0_ms);
    const uint32_t longest = child && ui3_wallpage_pending(*child) ? kWallWaitMaxMs : kPushWaitMaxMs;
    if (!rows_pending || elapsed >= longest) {
      app.push_wait = false;
      app.push_wait_t0_ms = 0;
      if (app.depth > 0) {
        start_push_transition(app, app.pages[app.depth - 1].screen, app.pages[app.depth].screen);
        if (app.trans_mode == UI2_TRANS_NONE) clear_parent_pressed_row(app);
      }
      app.dirty = true;
      changed = true;
    }
  }

  // Advance transitions / fly-in.
  if (app.trans_mode != UI2_TRANS_NONE || app.home_flyin_active) {
    transitions_tick(app, dt);
  }

  // Only the visible top (and, while waiting/sliding a push, its parent kept
  // page) may keep a pressed row; clear stale highlights on hidden pages even
  // if a module set it after the navigation call returned.
  {
    const int keep = (app.push_wait || app.trans_mode == UI2_TRANS_PUSH) ? app.depth - 1 : -1;
    for (int i = 0; i < app.depth; i++)
      if (i != keep && app.pages[i].pressed_row != -1) app.pages[i].pressed_row = -1;
  }

  // Prepare kept pages before draw().
  ensure_kept_for_transition(app);
  ensure_kept_dark(app);

  // Finger activity changes pressed visuals; damage each active touch frame.
  // (f.dragging stays set after release until the next press in Halo.) Home, the wallpaper pages and the clock faces say
  // themselves what a finger changed.
  const int on_top = ui2_nav_top()->screen;
  const bool own_damage = ui2_app_covers() && (on_top == UI2_SCR_HOME || on_top == UI2_SCR_WALLPAPER || on_top == UI2_SCR_WALL_PREVIEW ||
                                                  on_top == UI2_SCR_CLOCK_FACE) &&
                          !app.kb_open && !ui2_confirm_is_open(app) && !ui2_battery_low_is_open(app);
  if ((f.down || f.pressed || f.released) && !own_damage) changed = true;
  if (app.dirty) changed = true;
  if (changed && ui3_wallpage_hold(app)) {
    app.dirty = true;  // a new colour is being made: the old one stays on the glass for these few frames
  } else if (changed) {
    if (app.depth == 0 || (app.push_wait && app.depth == 1)) wall_finish();
    halo_damage_all();
    app.dirty = false;
  }
}

// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------
extern "C" void ui2_app_draw(void) {
  Ui2App &app = g_app;
  if (!app.inited) return;
  if (ui3_shade_active()) {
    ui3_shade_draw(app);
    draw_volume_overlay(app);
    return;
  }
  Ui2Page *top = ui2_nav_top();
  // While a push waits for its first rows the stack top is the child, but the
  // screen still shows the parent full (content + bar) with its pressed row.
  Ui2Page *shown = top;
  if (app.push_wait && app.trans_mode == UI2_TRANS_NONE && app.depth > 0)
    shown = &app.pages[app.depth - 1];
  const bool dialog_shadow = ui2_confirm_is_open(app) || ui2_battery_low_is_open(app);
  if (dialog_shadow) {
    // Darkened kept page instead of a live veil.
    kept_blit(UI2_KEEP_DARK, 0, 0, 256);
  } else if (app.trans_mode != UI2_TRANS_NONE && top) {
    if (app.trans_kept_ready) {
      draw_transition(app);
      // Destination bar stays fixed over the sliding pages (not on the Home zoom,
      // where both kept pages already include their bars).
      if (!(app.trans_mode == UI2_TRANS_PUSH && app.trans_zoom)) {
        if (app.trans_mode == UI2_TRANS_PUSH) {
          ui2_bar_draw(app, app.pages[app.depth]);
        } else if (app.depth > 0) {
          ui2_bar_draw(app, app.pages[app.depth - 1]);
        }
      }
    } else if (top) {
      draw_page_full(app, *top);
    }
  } else if (shown) {
    draw_page_full(app, *shown);
  }
  if (app.kb_open) draw_keyboard(app);
  // Keyboard header strip starts at y 32 and would cover the light bar shadow; keep the
  // bar + its 6 px shadow on top while the keyboard is open (never over a dim dialog page).
  if (app.kb_open && !dialog_shadow && shown) draw_page_bar(app, *shown);
  draw_volume_overlay(app);
  draw_toast_overlay(app);
  if (ui2_confirm_is_open(app)) draw_confirm_dialog(app);
  if (ui2_battery_low_is_open(app)) draw_battery_low(app);
  (void)draw_overlays;
}

void ui2_list_catch(HaloList &l) {
  const HaloFinger &f = halo_finger;
  if (!f.pressed || !l.flinging || fabsf(l.fling_v) < 60.0f || !halo_finger_claim(&l)) return;
  l.g_start = l.scroll;
  l.g_ref = f.y;
}

// Home (at rest or while swiped), the wallpaper pages, the clock faces and the library pages paint every pixel themselves: the
// black clear before it would be wasted.
extern "C" int ui2_app_covers(void) {
  if (ui3_shade_active()) return 1;
  const Ui2Page *top = ui2_nav_top();
  if (g_app.push_wait && g_app.trans_mode == UI2_TRANS_NONE && g_app.depth > 0)
    top = &g_app.pages[g_app.depth - 1];
  return g_app.inited && top && g_app.trans_mode == UI2_TRANS_NONE &&
         (top->screen == UI2_SCR_HOME || top->screen == UI2_SCR_WALLPAPER || top->screen == UI2_SCR_WALL_PREVIEW ||
          top->screen == UI2_SCR_CLOCK_FACE || ui2_group_library_ops(top->screen));
}

extern "C" void ui2_app_loop(void) {}

extern "C" void ui2_app_key(uint8_t mask) {
  Ui2App &app = g_app;
  if (!app.inited) return;
  mask = ui3_panel_hold_keys(app, mask);
  if (!mask) return;
  if (ui3_shade_key(app, mask)) return;
  if (app.battery_low_open && halo_display_is_on()) {  // in the dark the key acts and the dialog waits
    ui2_battery_low_close(app);
    halo_damage_all();
    return;
  }
  if (app.kb_open) {
    // Keep media keys alive; any key also closes? For simplicity leave keyboard.
  }
  if (mask & HALO_HIBY_KEY_PLAYPAUSE) ui2_do_toggle_play(app);
  if (mask & HALO_HIBY_KEY_NEXT) ui2_do_next(app);
  if (mask & HALO_HIBY_KEY_PREV) ui2_do_prev(app);
  if (mask & HALO_HIBY_KEY_VOLUP) ui2_do_volume_step(app, 5, true);
  if (mask & HALO_HIBY_KEY_VOLDOWN) ui2_do_volume_step(app, -5, true);
  Ui2Page *top = ui2_nav_top();
  if (top) {
    const Ui2ScreenOps *ops = ops_for_screen(top->screen);
    if (ops && ops->key) ops->key(app, *top, mask);
  }
  app.dirty = true;
}

// ---------------------------------------------------------------------------
// Test hooks
// ---------------------------------------------------------------------------
extern "C" float ui2_app_test_pager_offset(void) {
  Ui2Page *h = ui2_nav_at(0);
  return (h && h->screen == UI2_SCR_HOME) ? h->pager.off.x : 0.0f;
}
extern "C" int ui2_app_test_pager_page(void) {
  Ui2Page *h = ui2_nav_at(0);
  return (h && h->screen == UI2_SCR_HOME) ? h->pager.page : 0;
}
extern "C" int ui2_app_test_pager_dragging(void) {
  Ui2Page *h = ui2_nav_at(0);
  return (h && h->screen == UI2_SCR_HOME && h->pager.drag) ? 1 : 0;
}
extern "C" float ui2_app_test_pager_x(int page) {
  Ui2Page *h = ui2_nav_at(0);
  if (!h || h->screen != UI2_SCR_HOME || page < 0 || page >= 2) return 0.0f;
  return floorf(((float)page - h->pager.off.x) * (float)HALO_W + 0.5f);
}
extern "C" float ui2_app_test_list_scroll(void) {
  Ui2Page *t = ui2_nav_top();
  return t ? t->list.list.scroll : 0.0f;
}
extern "C" float ui2_app_test_list_fling_v(void) {
  Ui2Page *t = ui2_nav_top();
  return t ? t->list.list.fling_v : 0.0f;
}
extern "C" int ui2_app_test_list_flinging(void) {
  Ui2Page *t = ui2_nav_top();
  return (t && (t->list.list.flinging || t->list.list.back_on)) ? 1 : 0;
}
extern "C" int ui2_app_test_list_owned(void) {
  Ui2Page *t = ui2_nav_top();
  return (t && halo_finger.owner == &t->list.list) ? 1 : 0;
}
extern "C" float ui2_app_test_scrub_ms(void) { return g_app.test_scrubbing ? g_app.test_scrub_ms : 0.0f; }
extern "C" int ui2_app_test_scrubbing(void) { return g_app.test_scrubbing ? 1 : 0; }
extern "C" float ui2_app_test_progress_x(void) { return g_app.test_progress_x; }
extern "C" float ui2_app_test_volume_frac(void) {
  if (g_app.test_volume_dragging) return clampf(g_app.test_volume_frac, 0.0f, 1.0f);
  return clampf((float)g_app.pb.volume / 100.0f, 0.0f, 1.0f);
}
extern "C" float ui2_app_test_volume_x(void) {
  if (g_app.test_volume_dragging) return g_app.test_volume_x;
  return 48.0f + ui2_app_test_volume_frac() * 264.0f;
}
extern "C" int ui2_app_test_volume_dragging(void) { return g_app.test_volume_dragging ? 1 : 0; }
extern "C" float ui2_app_test_sheet_amount(void) { return g_app.test_sheet_amount; }
extern "C" float ui2_app_test_confirm_amount(void) { return g_app.confirm_anim; }
extern "C" float ui2_app_test_slider_frac(void) {
  Ui2Page *t = ui2_nav_top();
  if (t && t->slider_drag) return t->slider_frac;
  return g_app.test_slider_frac;
}
extern "C" int ui2_app_test_slider_row(void) {
  Ui2Page *t = ui2_nav_top();
  if (t && t->slider_drag) return t->slider_row;
  return g_app.test_slider_row;
}
extern "C" int ui2_app_test_transition(void) { return g_app.trans_mode; }
extern "C" float ui2_app_test_transition_t(void) { return g_app.trans_t; }
extern "C" int ui2_app_test_transition_pending(void) { return g_app.push_wait ? 1 : 0; }
extern "C" int ui2_app_test_push_wait(void) { return g_app.push_wait ? 1 : 0; }
extern "C" uint32_t ui2_app_test_transition_tap_ms(void) { return g_app.push_wait_t0_ms; }
extern "C" uint32_t ui2_app_test_transition_wait_ms(void) {
  return g_app.push_wait ? (uint32_t)(halo_ms() - g_app.push_wait_t0_ms) : 0u;
}
extern "C" int ui2_app_test_kept_bytes(void) { return kAppRamBytes; }
extern "C" void ui2_app_test_set_transitions(int on) { ui2_app_set_transitions(on != 0); }

extern "C" int ui2_app_test_keyboard_page_count(void) { return KB_PAGE_COUNT; }
extern "C" int ui2_app_test_keyboard_page(void) { return g_kb.page; }
extern "C" int ui2_app_test_keyboard_rects(int page, int *x, int *y, int *w, int *h, int *code,
                                           int max) {
  KbKey keys[KB_MAX_KEYS];
  const int n = kb_layout_page(page, keys, KB_MAX_KEYS);
  if (n <= 0) return 0;
  int m = max < 0 ? 0 : (max < n ? max : n);
  for (int i = 0; i < m; i++) {
    if (x) x[i] = keys[i].x;
    if (y) y[i] = keys[i].y;
    if (w) w[i] = keys[i].w;
    if (h) h[i] = keys[i].h;
    if (code) code[i] = keys[i].code;
  }
  return n;
}
extern "C" int ui2_app_test_keyboard_key_at(int page, float x, float y) {
  return kb_hit_page(page, x, y);
}
