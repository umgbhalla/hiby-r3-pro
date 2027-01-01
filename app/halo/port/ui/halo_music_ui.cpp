// halo_music_ui.cpp — iPod nano 7 style music UI for HiBy R3 Pro (360x480), round 2.
//
// Owner: halo-music-ui-2 (#454). All data, playback, settings and service actions go through
// halo_ui_data.h (hui_*); Diagnostics and status-bar battery come from halo_diagnostics.h.
// Display brightness (a board/backlight setting) uses halo_system.h. No fake library globals
// live in this file: the default fake provider is linked by build.sh and can be swapped for
// the app/core adapter later.
//
// Look: black background, flat 64 px rows, Inter 28/23/18 (equal-width digits), 16 px side
// margins, 52 px minimum touch target, transport 72/80 px. Home has three sideways pages of
// six 96 px round icons with a different colour per icon and page dots; pages follow the
// finger (HaloPager physics). Back is left-edge swipe, the 56 px header arrow and long-press
// on the header. Now Playing gives the back arrow its own header row above the cover.
// Unavailable hardware/services (hui_caps, disabled rows, disabled_options) are greyed and
// non-actionable. No on-screen test buttons, no LVGL, no Rockbox/GPL code, no pedometer/ebook.
#include "halo_music_ui.h"

#include <Halo.h>
#include "halo_assets.h"
#include "halo_diagnostics.h"
#include "halo_system.h"
#include "halo_ui_data.h"
#include "ui2_demo.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Palette and grid (docs/design/UI-DESIGN-PRINCIPLES.md)
// ---------------------------------------------------------------------------
static const uint32_t COL_BG = 0x000000;
static const uint32_t COL_SURF = 0x181818;
static const uint32_t COL_PRESS = 0x303030;
static const uint32_t COL_TEXT = 0xFFFFFF;  // pure white titles/main text (no RGB565 pink cast)
static const uint32_t COL_TEXT2 = 0xA0A0A0;
static const uint32_t COL_ACCENT = 0x48A4F8;
static const uint32_t COL_DIM = 0x787878;

static const float STATUS_H = 32.0f;
static const float CONTENT_Y = 88.0f;
static const float ROW_H = 64.0f;
static const float MARGIN = 16.0f;
static const float CONTENT_W = 328.0f;
static const float RAIL_X = 324.0f;

// Home: 2 x 3 round 96 px icons per page (3 pages), labels 18 px, page dots at the bottom.
static const int HOME_PAGES = 3;
static const int HOME_ICONS_PER_PAGE = 6;
static const int HOME_ICON_COUNT = 18;
static const float HOME_TOP = 88.0f;
static const float HOME_ROW_CY[3] = {136.0f, 256.0f, 376.0f};
static const float HOME_COL_CX[2] = {98.0f, 262.0f};
static const float HOME_ICON_R = 48.0f;
static const float HOME_LABEL_DY = 60.0f;
static const float HOME_DOTS_Y = 462.0f;

// A different saturated colour per home icon (nano 7 look); light glyphs keep contrast.
static const uint32_t kHomeColors[HOME_ICON_COUNT] = {
    0xE0455A, 0xD9733A, 0xC79A2E, 0x4E9A51, 0x2E9B8F, 0x3A7BD5,
    0x7B5CD6, 0xB84A9E, 0xA8553A, 0x3E8E7E, 0xC0562E, 0x6A7FDB,
    0x6D8F3F, 0x9A5BC2, 0x2F8FBF, 0xB5653A, 0x557A46, 0x8E5A8E,
};
static const char *const kHomePageTitles[HOME_PAGES] = {"Music", "Library", "System"};
static const char *const kHomeLabels[HOME_ICON_COUNT] = {
    "Music", "Artists", "Albums", "Songs", "Playlists", "Search",
    "Folders", "Genres", "Album Artists", "Favourites", "Recently", "Queue",
    "Settings", "Equalizer", "Diagnostics", "Storage", "Sleep", "About",
};
static const HaloMask *const kHomeIcons[HOME_ICON_COUNT] = {
    &ic_music, &ic_mic, &ic_disc, &ic_file_audio, &ic_list, &ic_search,
    &ic_folder, &ic_radio, &ic_headphones, &ic_heart, &ic_clock, &ic_more,
    &ic_gear, &ic_sliders, &ic_bolt, &ic_disc, &ic_clock, &ic_info,
};

// ---------------------------------------------------------------------------
// Global UI data snapshot (filled from hui_* and halo_diagnostics)
// ---------------------------------------------------------------------------
static hui_playback g_pb;
static hui_track g_tr;
static bool g_has_track = false;
static uint32_t g_track_id = 0;
static hui_caps g_caps;
static hui_services g_services;
static HaloDiagnostics g_diag;
static uint32_t g_diag_last_ms = 0;
static bool g_diag_primed = false;
static uint32_t g_services_last_ms = 0;
static int g_brightness = 70;  // percent 0..100, derived from halo_system_brightness_get
static float g_np_time = 0.0f;

// Event toast: HUI_EV_PLAY_ERROR / HUI_EV_NOTICE shown at the bottom for 3 s. One visible
// slot; newer events queue behind the current one so two never overlap.
enum { TOAST_SHOW_MS = 3000, TOAST_Q_MAX = 4, TOAST_LEN = 96 };
static char g_toast_active[TOAST_LEN];
static uint32_t g_toast_until_ms = 0;
static bool g_toast_showing = false;
static char g_toast_queue[TOAST_Q_MAX][TOAST_LEN];
static int g_toast_qn = 0;

// Scan status polled once per tick (also used by Scanning.../progress and Rescan screen).
static hui_scan_status g_scan;

// Diagnostics round-3 live data (buttons snapshot + LED test state), polled while the
// Diagnostics screen is on top.
static HaloDiagKeys g_keys;
static HaloDiagLedStatus g_led;
static bool g_diag_screen_was_active = false;

// Now Playing lyrics panel cache. hui_lyrics_line copies one line at a time; we keep a
// bounded copy (128 lines) so layout is a plain array walk and does not call into the
// data provider for every line on every layout. Untimed lines keep ms = -1.
enum { LYR_NONE = 0, LYR_LOADING, LYR_READY, LYR_NO_LYRICS, LYR_UNAVAILABLE, LYR_WAIT_TRACK };
enum { LYR_MAX = 128, LYR_LINE = 96 };
static int g_lyrics_state = LYR_NONE;
static uint32_t g_lyrics_track = 0;
static int g_lyrics_count = 0;
static int64_t g_lyrics_ms[LYR_MAX];
static char g_lyrics_text[LYR_MAX][LYR_LINE];

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// Effective volume ceiling fraction from the Max volume setting (0..100; default 70 in
// the fake provider). Sliders stop there so the knob never shows a volume the engine
// clamped away.
static float max_volume_frac(void) {
  int32_t mv = hui_setting_get(HUI_SET_VOLUME_MAX);
  if (mv == HUI_VALUE_INVALID || mv < 0 || mv > 100) return 1.0f;
  return (float)mv / 100.0f;
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, float t) {
  t = clampf(t, 0.0f, 1.0f);
  const int ar = (int)((a >> 16) & 255u), ag = (int)((a >> 8) & 255u), ab = (int)(a & 255u);
  const int br = (int)((b >> 16) & 255u), bg = (int)((b >> 8) & 255u), bb = (int)(b & 255u);
  const int r = (int)lroundf((float)ar + ((float)br - (float)ar) * t);
  const int g = (int)lroundf((float)ag + ((float)bg - (float)ag) * t);
  const int bl = (int)lroundf((float)ab + ((float)bb - (float)ab) * t);
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

// Time-based overlay transition (Halo animations depend on elapsed time, never frame count).
static void anim_step(float &v, bool shown, float dt, float seconds) {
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

static float anim_ease(float t) {
  t = clampf(t, 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// Pager settle spring, same numbers as vendored Halo (HALO_M3_PAGER = 0.1405 s, damping 1).
static const HaloSpringK &pager_spring_k(void) {
  static HaloSpringK k;
  static bool ready = false;
  if (!ready) {
    k = halo_spring(0.1405f, 1.0f);
    ready = true;
  }
  return k;
}

// Inverse of halo_rubber: how far the finger must travel to show r px beyond an edge.
static float rubber_inv(float r) {
  const float a = fminf(fabsf(r) / (float)HALO_W, 0.95f);
  const float d = (1.0f / (1.0f - a) - 1.0f) * (float)HALO_W / 0.55f;
  return r < 0.0f ? -d : d;
}

// Halo's item hash quantises positions/sizes to 1/16 px. Quantising the same values
// here keeps the drawn value in step with the hash, so a tiny residual never leaves
// stale edge pixels (damage stays equal to a fresh redraw).
static float q16(float v) { return lroundf(v * 16.0f) / 16.0f; }



static void copy_str(char *dst, size_t n, const char *src) {
  if (!n) return;
  snprintf(dst, n, "%s", src ? src : "");
}

static void fmt_time(char *out, int sec, bool remaining) {
  if (sec < 0) sec = 0;
  int m = sec / 60, s = sec % 60;
  if (remaining)
    snprintf(out, 16, "-%d:%02d", m, s);
  else
    snprintf(out, 16, "%d:%02d", m, s);
}

static void fmt_bytes(char *out, size_t n, uint64_t bytes) {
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

static void fmt_capacity(char *out, size_t n, uint64_t free_b, uint64_t size_b) {
  if (size_b == 0) {
    copy_str(out, n, "Unavailable");
    return;
  }
  char a[32], b[32];
  fmt_bytes(a, sizeof(a), free_b);
  fmt_bytes(b, sizeof(b), size_b);
  snprintf(out, n, "%s free of %s", a, b);
}

static int char_section(char c) {
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  if (c >= 'A' && c <= 'Z') return c - 'A';
  return 26;
}

// ---------------------------------------------------------------------------
// Event toast state (single visible slot, bounded FIFO queue, 3 s each)
// ---------------------------------------------------------------------------
static void toast_reset(void) {
  g_toast_active[0] = 0;
  g_toast_until_ms = 0;
  g_toast_showing = false;
  g_toast_qn = 0;
}

static void toast_start(const char *text) {
  copy_str(g_toast_active, sizeof(g_toast_active), text);
  g_toast_until_ms = halo_ms() + (uint32_t)TOAST_SHOW_MS;
  g_toast_showing = g_toast_active[0] != 0;
}

static void toast_tick(void);

static void toast_push(const char *text) {
  if (!text || !text[0]) return;
  toast_tick();
  uint32_t now = halo_ms();
  if (g_toast_showing && (int32_t)(now - g_toast_until_ms) < 0) {
    if (g_toast_qn >= TOAST_Q_MAX) {
      memmove(g_toast_queue[0], g_toast_queue[1],
              (size_t)(TOAST_Q_MAX - 1) * sizeof(g_toast_queue[0]));
      g_toast_qn = TOAST_Q_MAX - 1;
    }
    copy_str(g_toast_queue[g_toast_qn], TOAST_LEN, text);
    g_toast_qn++;
    return;
  }
  toast_start(text);
}

static void toast_tick(void) {
  uint32_t now = halo_ms();
  if (!g_toast_showing || (int32_t)(now - g_toast_until_ms) < 0) return;
  g_toast_showing = false;
  if (g_toast_qn > 0) {
    toast_start(g_toast_queue[0]);
    if (g_toast_qn > 1)
      memmove(g_toast_queue[0], g_toast_queue[1],
              (size_t)(g_toast_qn - 1) * sizeof(g_toast_queue[0]));
    g_toast_qn--;
  }
}

static const char *hui_err_label(int rc) {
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

static void toast_push_event(hui_event_type type, const char *text, int32_t value) {
  char buf[TOAST_LEN];
  if (text && text[0]) {
    snprintf(buf, sizeof(buf), "%s", text);
  } else if (type == HUI_EV_PLAY_ERROR) {
    snprintf(buf, sizeof(buf), "Can't play this file (%d)", (int)value);
  } else if (type == HUI_EV_NOTICE) {
    if (value != 0)
      snprintf(buf, sizeof(buf), "%s (%d)", hui_err_label((int)value), (int)value);
    else
      copy_str(buf, sizeof(buf), "Notice");
  } else {
    return;
  }
  toast_push(buf);
}

// ---------------------------------------------------------------------------
// Cover art: bounded RGB565 copies + rounded-corner alpha masks for HI_IMAGE
// ---------------------------------------------------------------------------
// hui_art(art, px) returns host-order RGB565, row-major top-left (app/core lib_art and
// the fake provider agree; board.h HALO_PX is identity), and only 64/120/240/360 are
// valid. Its pointer is good only until the next poll (core) or the next hui_art call
// for the same size (fake) - the fake provider has a single buffer per size, so two
// visible thumbnails with different art ids cannot both keep the returned pointer.
// We therefore copy into small fixed caches (no heap): ten 64 px thumbnail slots (eight
// visible rows + slack, LRU) and one 240 px Now Playing cover slot (200 px tile).
// Rounded corners are baked into HaloImage's 4-bit alpha mask once per source size; the
// mask is independent of the artwork. Alpha is the same distance coverage formula as
// Halo's rrect, 15 inside and 0 outside. Ext rows list the first/last non-empty column.
struct ArtMask64 {
  bool built = false;
  uint8_t alpha[((64 + 1) / 2) * 64];
  uint8_t ext[64 * 2];
};
struct ArtMask240 {
  bool built = false;
  uint8_t alpha[((240 + 1) / 2) * 240];
  uint8_t ext[240 * 2];
};
static ArtMask64 g_mask64;
static ArtMask240 g_mask240;

struct ArtSlot64 {
  bool valid = false;
  uint32_t art = 0;
  uint32_t stamp = 0;
  uint16_t px[64 * 64];
};
enum { ART64_SLOTS = 10 };
static ArtSlot64 g_art64[ART64_SLOTS];
static HaloImage g_im64[ART64_SLOTS];
static uint32_t g_art64_stamp = 0;

static bool g_art240_valid = false;
static uint32_t g_art240_art = 0;
static uint32_t g_art240_stamp = 0;
static uint16_t g_art240_px[240 * 240];
static HaloImage g_im240;

static void build_art_mask(int px, float radius, uint8_t *alpha, uint8_t *ext) {
  const int stride = (px + 1) / 2;
  memset(alpha, 0, (size_t)stride * (size_t)px);
  const float half = (float)px * 0.5f;
  const float rr = radius;
  const float inner = half - rr;
  for (int y = 0; y < px; y++) {
    int e0 = px, e1 = -1;
    for (int x = 0; x < px; x++) {
      const float qx = fabsf((float)x + 0.5f - half) - inner;
      const float qy = fabsf((float)y + 0.5f - half) - inner;
      const float mx = qx > 0.0f ? qx : 0.0f;
      const float my = qy > 0.0f ? qy : 0.0f;
      const float outside = sqrtf(mx * mx + my * my) + fminf(fmaxf(qx, qy), 0.0f) - rr;
      const float cov = clampf(0.5f - outside, 0.0f, 1.0f);
      int a = (int)lroundf(cov * 15.0f);
      if (a < 0) a = 0;
      if (a > 15) a = 15;
      if (!a) continue;
      if (x < e0) e0 = x;
      e1 = x;
      if (x & 1)
        alpha[y * stride + (x >> 1)] |= (uint8_t)a;
      else
        alpha[y * stride + (x >> 1)] |= (uint8_t)(a << 4);
    }
    ext[2 * y] = e1 < 0 ? (uint8_t)1 : (uint8_t)e0;
    ext[2 * y + 1] = e1 < 0 ? (uint8_t)0 : (uint8_t)e1;
  }
}

static void ensure_mask64(void) {
  if (g_mask64.built) return;
  // 48 px list tile (radius 6) sampled from the 64 px cover: radius 6 * 64 / 48 = 8.
  build_art_mask(64, 8.0f, g_mask64.alpha, g_mask64.ext);
  g_mask64.built = true;
}

static void ensure_mask240(void) {
  if (g_mask240.built) return;
  // 200 px Now Playing tile (radius 12) sampled from the 240 px cover: 12 * 240 / 200.
  build_art_mask(240, 14.4f, g_mask240.alpha, g_mask240.ext);
  g_mask240.built = true;
}

static const HaloImage *cover_image64(uint32_t art) {
  if (!art) return nullptr;
  int free_i = -1;
  int oldest_i = 0;
  uint32_t oldest = 0xFFFFFFFFu;
  for (int i = 0; i < ART64_SLOTS; i++) {
    if (g_art64[i].valid && g_art64[i].art == art) {
      g_art64[i].stamp = ++g_art64_stamp;
      return &g_im64[i];
    }
    if (!g_art64[i].valid && free_i < 0) free_i = i;
    if (g_art64[i].stamp < oldest) {
      oldest = g_art64[i].stamp;
      oldest_i = i;
    }
  }
  const uint16_t *src = hui_art(art, 64);
  if (!src) return nullptr;
  ensure_mask64();
  const int slot = free_i >= 0 ? free_i : oldest_i;
  memcpy(g_art64[slot].px, src, sizeof(g_art64[slot].px));
  g_art64[slot].art = art;
  g_art64[slot].valid = true;
  g_art64[slot].stamp = ++g_art64_stamp;
  g_im64[slot].w = 64;
  g_im64[slot].h = 64;
  g_im64[slot].px = g_art64[slot].px;
  g_im64[slot].alpha = g_mask64.alpha;
  g_im64[slot].ext = g_mask64.ext;
  return &g_im64[slot];
}

static const HaloImage *cover_image240(uint32_t art) {
  if (!art) return nullptr;
  if (g_art240_valid && g_art240_art == art) {
    g_art240_stamp = ++g_art64_stamp;
    return &g_im240;
  }
  const uint16_t *src = hui_art(art, 240);
  if (!src) return nullptr;
  ensure_mask240();
  memcpy(g_art240_px, src, sizeof(g_art240_px));
  g_art240_art = art;
  g_art240_valid = true;
  g_art240_stamp = ++g_art64_stamp;
  g_im240.w = 240;
  g_im240.h = 240;
  g_im240.px = g_art240_px;
  g_im240.alpha = g_mask240.alpha;
  g_im240.ext = g_mask240.ext;
  return &g_im240;
}

// ---------------------------------------------------------------------------
// Settings helpers (hui_setting_*)
// ---------------------------------------------------------------------------
static bool setting_force_disabled(uint8_t id) {
  const hui_setting_def *d = hui_get_setting_def(id);
  if (!d || d->disabled) return true;
  if (id == HUI_SET_USB_MODE && !(g_caps.usb_storage || g_caps.usb_dac || g_caps.usb_charge))
    return true;
  if ((id == HUI_SET_BT_ON || id == HUI_SET_BT_CODEC) && !g_caps.bt) return true;
  if (id == HUI_SET_WIFI_ON && !g_caps.wifi) return true;
  return false;
}

static const char *setting_disabled_note(uint8_t id, const char *fallback) {
  const hui_setting_def *d = hui_get_setting_def(id);
  if (d && d->note && d->note[0]) return d->note;
  return fallback;
}

static void format_slider_value(const hui_setting_def *d, int v, char *out, size_t n) {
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

static void setting_value_text(uint8_t id, char *out, size_t n) {
  const hui_setting_def *d = hui_get_setting_def(id);
  if (!d) {
    copy_str(out, n, "Unavailable");
    return;
  }
  int32_t v = hui_setting_get(id);
  if (setting_force_disabled(id) || v == HUI_VALUE_INVALID) {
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
    format_slider_value(d, (int)v, out, n);
    return;
  }
  out[0] = 0;
}

static void apply_setting_set(uint8_t id, int32_t value) {
  if (setting_force_disabled(id)) return;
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

// ---------------------------------------------------------------------------
// Item pool / Slot state
// ---------------------------------------------------------------------------
#define SLOT_MAX_ITEMS 160
#define MAX_VISIBLE 8

enum { SK_EMPTY = 0, SK_HOME = 1, SK_PAGE = 2, SK_NOW = 3 };

enum {
  SM_LIBRARY = 1,
  SM_MENU_MUSIC,
  SM_MENU_SETTINGS,
  SM_QUEUE,
  SM_CHOICE,
  SM_TOGGLE,
  SM_SLIDER,
  SM_EQ,
  SM_BT,
  SM_WIFI,
  SM_DIAG,
  SM_STORAGE,
  SM_ABOUT,
  SM_RESCAN,
  SM_SEARCH,
};

enum { CONF_NONE = 0, CONF_POWER_OFF = 1, CONF_REBOOT = 2 };

enum RowType {
  RT_LIB = 0,
  RT_LINK,
  RT_TOGGLE,
  RT_CHOICE,
  RT_SLIDER,
  RT_ACTION,
  RT_INFO,
  RT_NOTE,
};

struct RowDesc {
  RowType type = RT_LIB;
  const char *title = "";
  const char *sub = "";
  const char *value = "";
  bool disabled = false;
  bool current = false;
  bool checked = false;
  bool toggle_on = false;
  bool cover = false;
  bool folder = false;
  bool chevron = false;
  uint32_t art = 0;          // cover art id for RT_LIB cover rows (0 = none)
  int slider_val = 0;
  int slider_min = 0;
  int slider_max = 0;
  bool has_slider = false;
  bool bipolar = false;      // EQ band: fill/knob from the 0 dB centre, not the left
};

struct Slot {
  int kind = SK_EMPTY;
  // pending target set by open_* before halo_nav_open()
  int pend_kind = SK_EMPTY;
  int pend_mode = 0;
  int pend_arg = 0;
  int pend_screen_id = -1;
  char pend_title[64];
  hui_query pend_query;
  bool pend_has_query = false;
  bool pend_has_search = false;
  char pend_search[32];

  int screen_id = -1;
  int mode = 0;
  int arg = 0;
  char title[64];

  // list / page state
  hui_query query;
  uint32_t handle = 0;
  bool list_open = false;
  bool list_answered = false;  // HUI_EV_LIST arrived for the current handle
  int list_error = 0;          // negative HUI_ERR_* from HUI_EV_LIST
  int count = 0;
  HaloList list;
  bool list_ready = false;
  bool rail_active = false;
  char rail_char = 'A';
  int pressed_row = -1;
  bool arm_back = false;
  bool arm_status = false;
  bool long_back_fired = false;
  bool slider_drag = false;
  int slider_row = -1;
  float slider_frac = 0.0f;  // continuous finger fraction while a slider row is dragged
  bool brightness_dirty = false;

  // Settings power confirm sheet (also keeps per-visit action error state).
  int confirm_action = 0;  // CONF_*
  int arm_confirm = 0;     // 1 confirm, 2 cancel/back
  int confirm_err_rc = 0;
  int power_err_rc = 0;
  int reboot_err_rc = 0;
  float confirm_anim = 0.0f;  // 0 closed .. 1 shown

  // home pager
  HaloPager pager;
  float pager_grab_off = 0.0f;  // pager offset when the finger grabbed it (settle re-grab continuity)
  float pager_grab_x = 0.0f;    // finger x when the drag started
  bool pager_regrab = false;    // touch began while the pager was still settling
  bool pager_frozen = false;    // touch interrupted a settle spring (resume on release if no drag)

  // search keyboard
  char search[32];

  // BT / WiFi caches
  hui_bt_device bt_dev[8];
  int bt_n = 0;
  bool bt_scanning = false;
  uint32_t bt_refresh_ms = 0;
  hui_wifi_net wifi_net[12];
  int wifi_n = 0;
  uint32_t wifi_refresh_ms = 0;

  // Now Playing state
  bool np_scrub = false;
  float np_scrub_ms = 0.0f;
  float np_scrub_base = 0.0f;
  bool np_scrub_fine = false;
  int arm_btn = 0;
  bool arm_queue = false;    // Now Playing header queue button pressed
  bool strip_open = false;   // cover-tap control sheet/overlay (nano 7 style)
  uint32_t strip_until = 0;
  float strip_anim = 0.0f;   // 0 closed .. 1 shown (slide + settle)
  bool queue_panel = false;
  bool np_lyrics = false;    // lyrics panel open over the cover/title area
  bool np_vol_drag = false;  // dragging the sheet volume slider
  float np_vol_frac = 0.0f;  // continuous volume knob fraction while dragging
  float np_vol_show = -1.0f; // displayed volume knob fraction (follows finger, settles to volume)
  int arm_sheet = 0;         // sheet pressed control: 1..4 buttons, 6 volume, 7 outside/close

  HaloItem items[SLOT_MAX_ITEMS];
  int used = 0;

  char row_title[MAX_VISIBLE][HUI_TEXT];
  char row_sub[MAX_VISIBLE][HUI_TEXT];
  char row_val[MAX_VISIBLE][32];
  char rail_buf[2];
  char bat_buf[8];
  char time_l[16];
  char time_r[16];
  char time_target[16];
  char empty_title[HUI_TEXT];
  char empty_sub[HUI_TEXT];
  char empty_detail[HUI_TEXT];
  char toast_line1[TOAST_LEN];
  char toast_line2[TOAST_LEN];
};

static Slot g_slots[5];

static void base_item(HaloItem &it) {
  it.kind = HI_RRECT;
  it.x = it.y = 0.0f;
  it.scale = 1.0f;
  it.alpha = 1.0f;
  it.color = COL_TEXT;
  it.color2 = 0;
  it.font = nullptr;
  it.text = nullptr;
  it.align = 1;
  it.spacing = 0;
  it.fit = 0.0f;
  it.mask = nullptr;
  it.image = nullptr;
  it.pixels = nullptr;
  it.frame = 0;
  it.hide = 0;
  it.trail = 0;
  it.tile = false;
  it.w = it.h = it.r = it.v = 0.0f;
  it.a0 = it.a1 = 0.0f;
  it.on_black = true;
  it.on = nullptr;
}

static HaloItem *add_item(Slot &s) {
  if (s.used >= SLOT_MAX_ITEMS) s.used = SLOT_MAX_ITEMS - 1;
  HaloItem *it = &s.items[s.used++];
  base_item(*it);
  return it;
}

static HaloItem *add_rrect(Slot &s, float x, float y, float w, float h, float r, uint32_t color,
                           float alpha = 1.0f) {
  HaloItem *it = add_item(s);
  it->kind = HI_RRECT;
  it->x = x;
  it->y = y;
  it->w = w;
  it->h = h;
  it->r = r;
  it->color = color;
  it->alpha = alpha;
  it->on_black = true;
  return it;
}

static HaloItem *add_circle(Slot &s, float x, float y, float r, uint32_t color, float alpha = 1.0f) {
  HaloItem *it = add_item(s);
  it->kind = HI_CIRCLE;
  it->x = x;
  it->y = y;
  it->r = r;
  it->color = color;
  it->alpha = alpha;
  it->on_black = true;
  return it;
}

static HaloItem *add_text_top(Slot &s, const HaloFont &f, const char *txt, float x, float top, int align,
                              uint32_t color, float alpha, float fit, const HaloItem *bg) {
  HaloItem *it = add_item(s);
  it->kind = HI_TEXT;
  it->font = &f;
  it->text = txt;
  it->align = (int8_t)align;
  it->x = x;
  it->y = top + f.line * 0.5f;
  it->color = color;
  it->alpha = alpha;
  it->fit = fit;
  it->on_black = false;
  it->on = bg ? bg : &halo_black;
  return it;
}

static HaloItem *add_text_mid(Slot &s, const HaloFont &f, const char *txt, float x, float ymid, int align,
                              uint32_t color, float alpha, float fit, const HaloItem *bg) {
  HaloItem *it = add_item(s);
  it->kind = HI_TEXT;
  it->font = &f;
  it->text = txt;
  it->align = (int8_t)align;
  it->x = x;
  it->y = ymid;
  it->color = color;
  it->alpha = alpha;
  it->fit = fit;
  it->on_black = false;
  it->on = bg ? bg : &halo_black;
  return it;
}

// (x, y) is the centre of the mask (HaloItem HI_MASK is centred).
static HaloItem *add_mask_c(Slot &s, const HaloMask &m, float cx, float cy, float target_w, uint32_t color,
                            float alpha = 1.0f, const HaloItem *bg = nullptr) {
  HaloItem *it = add_item(s);
  it->kind = HI_MASK;
  it->mask = &m;
  it->x = cx;
  it->y = cy;
  float scale = 1.0f;
  if (target_w > 0.0f && m.w > 0) scale = target_w / (float)m.w;
  it->scale = scale;
  it->color = color;
  it->alpha = alpha;
  it->on_black = false;
  it->on = bg ? bg : &halo_black;
  return it;
}

// Centred HI_IMAGE scaled to screen_px (square source). color is not drawn for HI_IMAGE
// but Halo hashes it, so putting the art id there makes an art change at the same cache
// pointer damage the old and new tile.
static HaloItem *add_image_c(Slot &s, const HaloImage *im, float cx, float cy, float screen_px, float alpha,
                             uint32_t art_key) {
  HaloItem *it = add_item(s);
  it->kind = HI_IMAGE;
  it->image = im;
  it->x = cx;
  it->y = cy;
  it->scale = screen_px / (float)(im && im->w > 0 ? im->w : 1);
  it->alpha = alpha;
  it->color = art_key;
  it->on_black = false;
  it->on = nullptr;
  return it;
}

// ---------------------------------------------------------------------------
// Data refresh helpers
// ---------------------------------------------------------------------------
static void refresh_current_track(void) {
  if (g_track_id && hui_get_track(g_track_id, &g_tr) == HUI_OK) {
    g_has_track = true;
  } else {
    g_has_track = false;
    memset(&g_tr, 0, sizeof(g_tr));
  }
}

static void refresh_playback(void) {
  hui_get_playback(&g_pb);
  if (g_pb.track_id != g_track_id) {
    g_track_id = g_pb.track_id;
    g_np_time = 0.0f;
    refresh_current_track();
  } else if (!g_track_id) {
    g_has_track = false;
    memset(&g_tr, 0, sizeof(g_tr));
  } else if (!g_has_track) {
    // Track info can arrive later than the track id/playback event: keep retrying.
    refresh_current_track();
  }
}

static void refresh_services(void) {
  hui_get_caps(&g_caps);
  hui_get_services(&g_services);
  g_services_last_ms = halo_ms();
}

static void refresh_bt(Slot &s) {
  s.bt_n = 0;
  if (!g_caps.bt) return;
  int n = hui_bt_devices(s.bt_dev, 8);
  if (n > 0) s.bt_n = n > 8 ? 8 : n;
  s.bt_refresh_ms = halo_ms();
}

static void refresh_wifi(Slot &s) {
  s.wifi_n = 0;
  if (!g_caps.wifi) return;
  int n = hui_wifi_networks(s.wifi_net, 12);
  if (n > 0) s.wifi_n = n > 12 ? 12 : n;
  s.wifi_refresh_ms = halo_ms();
}

// ---------------------------------------------------------------------------
// Row sources
// ---------------------------------------------------------------------------
static bool get_ui_row(Slot &s, int row, hui_row *out) {
  memset(out, 0, sizeof(*out));
  if (s.mode == SM_QUEUE) {
    return hui_queue_rows(row, 1, out) == 1;
  }
  if (s.mode == SM_LIBRARY) {
    if (!s.list_open || !s.handle) return false;
    return hui_list_rows(s.handle, row, 1, out) == 1;
  }
  return false;
}

// Settings page menu (rows 2..21; rows 0/1 are brightness/volume sliders).
struct SetMenuDef {
  const char *label;
  const char *title;
  int mode;
  uint8_t setting;
};
static const SetMenuDef kSetMenu[] = {
    // index 2..
    {"Equalizer", "Equalizer", SM_EQ, 0},
    {"Shuffle", "Shuffle", SM_TOGGLE, HUI_SET_SHUFFLE},
    {"Repeat", "Repeat", SM_CHOICE, HUI_SET_REPEAT},
    {"DSD mode", "DSD Mode", SM_CHOICE, HUI_SET_DSD_MODE},
    {"Gain", "Gain", SM_CHOICE, HUI_SET_GAIN},
    {"Digital filter", "Digital Filter", SM_CHOICE, HUI_SET_DAC_FILTER},
    {"Balance", "Balance", SM_SLIDER, HUI_SET_BALANCE},
    {"Max volume", "Max Volume", SM_SLIDER, HUI_SET_VOLUME_MAX},
    {"Gapless", "Gapless", SM_TOGGLE, HUI_SET_GAPLESS},
    {"Replay gain", "Replay Gain", SM_CHOICE, HUI_SET_REPLAYGAIN},
    {"USB mode", "USB Mode", SM_CHOICE, HUI_SET_USB_MODE},
    {"Bluetooth", "Bluetooth", SM_BT, 0},
    {"Wi-Fi", "Wi-Fi", SM_WIFI, 0},
    {"Sleep timer", "Sleep Timer", SM_CHOICE, HUI_SET_SLEEP_TIMER},
    {"Language", "Language", SM_CHOICE, HUI_SET_LANGUAGE},
    {"Storage", "Storage", SM_STORAGE, 0},
    {"Rescan library", "Library Rescan", SM_RESCAN, 0},
    {"About", "About", SM_ABOUT, 0},
    {"Diagnostics", "Diagnostics", SM_DIAG, 0},
    {"Reset settings", "Reset settings", -1, 0},
    {"Switch off", "Switch off", -2, 0},
    {"Restart", "Restart", -3, 0},
};
static const int SET_MENU_COUNT = (int)(sizeof(kSetMenu) / sizeof(kSetMenu[0]));
static const int SETTINGS_ROW_COUNT = 2 + SET_MENU_COUNT;

static const char *const kMusicMenuLabels[11] = {
    "Artists",  "Albums",  "Album artists", "Songs",    "Genres",
    "Folders",  "Playlists", "Favourites",  "Recently played", "Search", "Now playing",
};
static const char *const kMusicMenuSubs[11] = {
    "By artist", "By album", "Album artist", "All tracks", "By genre",
    "Browse folders", "Saved playlists", "Starred songs", "Listening history", "Find songs",
    "Current track",
};
static const int MUSIC_MENU_COUNT = 11;

static bool slider_row_info(Slot &s, int row, int *val, int *mn, int *mx, bool *disabled, int *setting_id) {
  int id = -3;
  if (s.mode == SM_SLIDER) {
    if (row == 0) id = s.arg;
  } else if (s.mode == SM_EQ) {
    if (row >= 2 && row < 12) id = HUI_SET_EQ_B0 + (row - 2);
  } else if (s.mode == SM_MENU_SETTINGS) {
    if (row == 0) id = -1;
    else if (row == 1) id = -2;
  }
  *setting_id = id;
  if (id == -3) return false;
  if (id == -1) {
    *val = g_brightness;
    *mn = 0;
    *mx = 100;
    *disabled = false;
    return true;
  }
  if (id == -2) {
    *val = g_pb.volume;
    *mn = 0;
    *mx = 100;
    *disabled = g_pb.volume_fixed != 0;
    return true;
  }
  const hui_setting_def *d = hui_get_setting_def((uint8_t)id);
  if (!d) {
    *val = 0;
    *mn = 0;
    *mx = 0;
    *disabled = true;
    return true;
  }
  *mn = d->min;
  *mx = d->max;
  *disabled = setting_force_disabled((uint8_t)id);
  int32_t v = hui_setting_get((uint8_t)id);
  if (v == HUI_VALUE_INVALID || *disabled) {
    *disabled = true;
    *val = d->def;
  } else {
    *val = (int)v;
  }
  return true;
}

static int page_row_count(Slot &s) {
  switch (s.mode) {
    case SM_LIBRARY:
      if (!s.list_open || !s.handle || !s.list_answered || s.list_error < 0) return 0;
      return s.count > 0 ? s.count : 0;
    case SM_QUEUE:
      return g_pb.count > 0 ? g_pb.count : 0;
    case SM_MENU_MUSIC:
      return MUSIC_MENU_COUNT;
    case SM_MENU_SETTINGS:
      return SETTINGS_ROW_COUNT;
    case SM_CHOICE: {
      const hui_setting_def *d = hui_get_setting_def((uint8_t)s.arg);
      if (!d) return 1;
      if (setting_force_disabled((uint8_t)s.arg)) return 1;
      return d->option_count + (d->note && d->note[0] ? 1 : 0);
    }
    case SM_TOGGLE:
    case SM_SLIDER: {
      const hui_setting_def *d = s.arg >= 0 ? hui_get_setting_def((uint8_t)s.arg) : nullptr;
      int n = 1;
      if (d && d->note && d->note[0]) n++;
      return n;
    }
    case SM_EQ:
      return 12;
    case SM_BT:
      if (!g_caps.bt) return 1;
      return 2 + s.bt_n;
    case SM_WIFI:
      if (!g_caps.wifi) return 1;
      return 3 + s.wifi_n;
    case SM_DIAG:
      return g_caps.diagnostics ? 11 : 1;
    case SM_STORAGE: {
      if (!g_caps.storage_info) return 1;
      hui_storage_info st;
      hui_get_storage(&st);
      return 3 + (st.synthetic ? 1 : 0);
    }
    case SM_ABOUT: {
      if (!g_caps.about) return 1;
      hui_about_info ab;
      hui_get_about(&ab);
      return 5 + (ab.serial[0] ? 1 : 0) + (ab.synthetic ? 1 : 0);
    }
    case SM_RESCAN:
      return 4;
    case SM_SEARCH:
      return 0;
    default:
      return 0;
  }
}

static void page_row_desc(Slot &s, int row, int slotrow, RowDesc &d) {
  char *title = s.row_title[slotrow];
  char *sub = s.row_sub[slotrow];
  char *val = s.row_val[slotrow];
  title[0] = sub[0] = val[0] = 0;
  d = RowDesc();
  d.title = title;
  d.sub = sub;
  d.value = val;

  switch (s.mode) {
    case SM_LIBRARY:
    case SM_QUEUE: {
      hui_row hr;
      if (!get_ui_row(s, row, &hr)) {
        copy_str(title, HUI_TEXT, "Loading...");
        d.disabled = true;
        d.type = RT_INFO;
        return;
      }
      copy_str(title, HUI_TEXT, hr.title);
      if (s.mode == SM_QUEUE) {
        copy_str(sub, HUI_TEXT, hr.subtitle);
        d.current = (row == g_pb.index);
        d.type = RT_LIB;
        return;
      }
      if (hr.missing) {
        copy_str(sub, HUI_TEXT, "Missing");
        d.disabled = true;
      } else if (hr.kind == HUI_LIB_SONGS) {
        copy_str(sub, HUI_TEXT, hr.subtitle);
      } else {
        if (hr.subtitle[0] && hr.count > 0)
          snprintf(sub, HUI_TEXT, "%s - %u songs", hr.subtitle, (unsigned)hr.count);
        else if (hr.subtitle[0])
          copy_str(sub, HUI_TEXT, hr.subtitle);
        else if (hr.count > 0)
          snprintf(sub, HUI_TEXT, "%u songs", (unsigned)hr.count);
      }
      d.type = RT_LIB;
      d.cover = (hr.kind == HUI_LIB_ALBUMS || hr.kind == HUI_LIB_PLAYLISTS);
      d.folder = (hr.kind == HUI_LIB_FOLDERS);
      d.art = d.cover ? hr.art : 0;
      d.chevron = (hr.kind != HUI_LIB_SONGS);
      d.current = (hr.kind == HUI_LIB_SONGS && g_pb.track_id != 0 && hr.id == g_pb.track_id);
      return;
    }
    case SM_MENU_MUSIC: {
      if (row < 0 || row >= MUSIC_MENU_COUNT) return;
      copy_str(title, HUI_TEXT, kMusicMenuLabels[row]);
      copy_str(sub, HUI_TEXT, kMusicMenuSubs[row]);
      d.type = RT_LINK;
      d.chevron = true;
      if (row == MUSIC_MENU_COUNT - 1 && !g_has_track) {
        d.title = title;
        d.value = val;
        d.disabled = true;
        copy_str(sub, HUI_TEXT, "Nothing playing");
      }
      return;
    }
    case SM_MENU_SETTINGS: {
      if (row == 0 || row == 1) {
        int v = 0, mn = 0, mx = 100, id = 0;
        bool dis = false;
        slider_row_info(s, row, &v, &mn, &mx, &dis, &id);
        copy_str(title, HUI_TEXT, row == 0 ? "Brightness" : "Volume");
        d.type = RT_SLIDER;
        d.has_slider = true;
        d.slider_val = v;
        d.slider_min = mn;
        d.slider_max = mx;
        d.disabled = dis;
        snprintf(val, 32, "%d%%", v);
        return;
      }
      int idx = row - 2;
      if (idx < 0 || idx >= SET_MENU_COUNT) return;
      const SetMenuDef &m = kSetMenu[idx];
      copy_str(title, HUI_TEXT, m.label);
      if (m.mode < 0) {  // actions: reset, switch off, restart
        d.type = RT_ACTION;
        if (m.mode == -1) {
          copy_str(val, 32, "Reset");
        } else if (m.mode == -2) {
          if (s.power_err_rc != 0) {
            d.disabled = true;
            copy_str(val, 32, "Unavailable");
          } else {
            copy_str(val, 32, "Switch off");
          }
        } else {
          if (s.reboot_err_rc != 0) {
            d.disabled = true;
            copy_str(val, 32, "Unavailable");
          } else {
            copy_str(val, 32, "Restart");
          }
        }
        return;
      }
      if (m.mode == SM_EQ) {
        d.type = RT_LINK;
        d.chevron = true;
        bool dis = setting_force_disabled(HUI_SET_EQ_ON);
        d.disabled = dis;
        if (dis) {
          copy_str(sub, HUI_TEXT, setting_disabled_note(HUI_SET_EQ_ON, "Unavailable"));
          d.chevron = false;
        } else {
          int32_t on = hui_setting_get(HUI_SET_EQ_ON);
          if (on == 0) {
            copy_str(val, 32, "Off");
          } else {
            char tmp[32];
            setting_value_text(HUI_SET_EQ_PRESET, tmp, sizeof(tmp));
            copy_str(val, 32, tmp);
          }
        }
        return;
      }
      if (m.mode == SM_BT || m.mode == SM_WIFI || m.mode == SM_STORAGE || m.mode == SM_ABOUT ||
          m.mode == SM_DIAG || m.mode == SM_RESCAN) {
        d.type = RT_LINK;
        d.chevron = true;
        bool dis = false;
        const char *note = "Unavailable";
        if (m.mode == SM_BT) {
          dis = !g_caps.bt || setting_force_disabled(HUI_SET_BT_ON);
          note = setting_disabled_note(HUI_SET_BT_ON, "Bluetooth unavailable");
        } else if (m.mode == SM_WIFI) {
          dis = !g_caps.wifi || setting_force_disabled(HUI_SET_WIFI_ON);
          note = setting_disabled_note(HUI_SET_WIFI_ON, "Wi-Fi unavailable");
        } else if (m.mode == SM_STORAGE) {
          dis = !g_caps.storage_info;
          note = "Storage info unavailable";
        } else if (m.mode == SM_ABOUT) {
          dis = !g_caps.about;
          note = "About unavailable";
        } else if (m.mode == SM_DIAG) {
          dis = !g_caps.diagnostics;
          note = "Diagnostics unavailable";
        }
        d.disabled = dis;
        if (dis) {
          copy_str(sub, HUI_TEXT, note);
          d.chevron = false;
        } else if (m.mode == SM_BT) {
          char tmp[32];
          setting_value_text(HUI_SET_BT_ON, tmp, sizeof(tmp));
          copy_str(val, 32, tmp);
        } else if (m.mode == SM_WIFI) {
          char tmp[32];
          setting_value_text(HUI_SET_WIFI_ON, tmp, sizeof(tmp));
          copy_str(val, 32, tmp);
        } else if (m.mode == SM_RESCAN) {
          copy_str(val, 32, g_scan.running ? "Scanning" : "Idle");
        }
        return;
      }
      // Ordinary setting link (choice/toggle/slider).
      const hui_setting_def *def = hui_get_setting_def(m.setting);
      bool dis = setting_force_disabled(m.setting);
      d.type = RT_LINK;
      d.disabled = dis;
      d.chevron = !dis;
      if (dis) {
        copy_str(sub, HUI_TEXT, setting_disabled_note(m.setting, "Unavailable"));
      } else {
        char tmp[48];
        setting_value_text(m.setting, tmp, sizeof(tmp));
        copy_str(val, 32, tmp);
        if (m.setting == HUI_SET_SLEEP_TIMER && g_services.sleep_left_s > 0) {
          int left = g_services.sleep_left_s;
          snprintf(sub, HUI_TEXT, "%d:%02d left", left / 60, left % 60);
        }
        (void)def;
      }
      return;
    }
    case SM_CHOICE: {
      const hui_setting_def *def = hui_get_setting_def((uint8_t)s.arg);
      if (!def) {
        copy_str(title, HUI_TEXT, "Unavailable");
        d.type = RT_INFO;
        d.disabled = true;
        return;
      }
      if (setting_force_disabled((uint8_t)s.arg)) {
        copy_str(title, HUI_TEXT, def->label);
        copy_str(sub, HUI_TEXT, setting_disabled_note((uint8_t)s.arg, "Unavailable"));
        d.type = RT_INFO;
        d.disabled = true;
        return;
      }
      if (row >= def->option_count) {
        copy_str(title, HUI_TEXT, def->note ? def->note : "");
        d.type = RT_NOTE;
        return;
      }
      copy_str(title, HUI_TEXT, (def->options && row >= 0) ? def->options[row] : "");
      bool opt_dis = (def->disabled_options & (1u << (unsigned)row)) != 0;
      int32_t cur = hui_setting_get((uint8_t)s.arg);
      d.type = RT_CHOICE;
      d.disabled = opt_dis;
      d.checked = !opt_dis && cur == row;
      if (opt_dis) copy_str(val, 32, "Unavailable");
      return;
    }
    case SM_TOGGLE: {
      const hui_setting_def *def = hui_get_setting_def((uint8_t)s.arg);
      if (!def) {
        d.type = RT_INFO;
        d.disabled = true;
        copy_str(title, HUI_TEXT, "Unavailable");
        return;
      }
      if (row == 0) {
        copy_str(title, HUI_TEXT, def->label);
        bool dis = setting_force_disabled((uint8_t)s.arg);
        int32_t cur = hui_setting_get((uint8_t)s.arg);
        d.type = RT_TOGGLE;
        d.disabled = dis;
        if (dis) {
          copy_str(sub, HUI_TEXT, setting_disabled_note((uint8_t)s.arg, "Unavailable"));
        } else {
          d.toggle_on = cur != 0;
        }
        return;
      }
      copy_str(title, HUI_TEXT, def->note ? def->note : "");
      d.type = RT_NOTE;
      return;
    }
    case SM_SLIDER: {
      if (row == 0) {
        int v = 0, mn = 0, mx = 0, id = 0;
        bool dis = false;
        slider_row_info(s, row, &v, &mn, &mx, &dis, &id);
        const hui_setting_def *def = s.arg >= 0 ? hui_get_setting_def((uint8_t)s.arg) : nullptr;
        copy_str(title, HUI_TEXT, s.arg == -1 ? "Brightness" : (def ? def->label : "Unavailable"));
        d.type = RT_SLIDER;
        d.has_slider = true;
        d.slider_val = v;
        d.slider_min = mn;
        d.slider_max = mx;
        d.disabled = dis;
        if (dis)
          copy_str(val, 32, "Unavailable");
        else if (s.arg == -1)
          snprintf(val, 32, "%d%%", v);
        else if (s.arg == -2)
          snprintf(val, 32, "%d%%", v);
        else if (def)
          format_slider_value(def, v, val, 32);
        return;
      }
      const hui_setting_def *def = s.arg >= 0 ? hui_get_setting_def((uint8_t)s.arg) : nullptr;
      copy_str(title, HUI_TEXT, def && def->note ? def->note : "");
      d.type = RT_NOTE;
      return;
    }
    case SM_EQ: {
      if (row == 0) {
        copy_str(title, HUI_TEXT, "Equalizer");
        d.type = RT_TOGGLE;
        bool dis = setting_force_disabled(HUI_SET_EQ_ON);
        d.disabled = dis;
        if (!dis) d.toggle_on = hui_setting_get(HUI_SET_EQ_ON) != 0;
        return;
      }
      if (row == 1) {
        copy_str(title, HUI_TEXT, "Preset");
        d.type = RT_CHOICE;
        d.chevron = true;
        char tmp[32];
        setting_value_text(HUI_SET_EQ_PRESET, tmp, sizeof(tmp));
        copy_str(val, 32, tmp);
        return;
      }
      int id = HUI_SET_EQ_B0 + (row - 2);
      const hui_setting_def *def = hui_get_setting_def((uint8_t)id);
      if (!def) return;
      int v = 0, mn = 0, mx = 0, sid = 0;
      bool dis = false;
      slider_row_info(s, row, &v, &mn, &mx, &dis, &sid);
      copy_str(title, HUI_TEXT, def->label);
      d.type = RT_SLIDER;
      d.has_slider = true;
      d.bipolar = true;
      d.slider_val = v;
      d.slider_min = mn;
      d.slider_max = mx;
      d.disabled = dis;
      if (dis)
        copy_str(val, 32, "Unavailable");
      else
        format_slider_value(def, v, val, 32);
      return;
    }
    case SM_BT: {
      if (!g_caps.bt) {
        copy_str(title, HUI_TEXT, "Bluetooth");
        copy_str(sub, HUI_TEXT, "Unavailable on this hardware");
        d.type = RT_INFO;
        d.disabled = true;
        return;
      }
      if (row == 0) {
        copy_str(title, HUI_TEXT, "Bluetooth");
        d.type = RT_TOGGLE;
        bool dis = setting_force_disabled(HUI_SET_BT_ON);
        d.disabled = dis;
        int32_t on = dis ? 0 : hui_setting_get(HUI_SET_BT_ON);
        d.toggle_on = on > 0 || g_services.bt == HUI_LINK_CONNECTED;
        return;
      }
      if (row == 1) {
        copy_str(title, HUI_TEXT, s.bt_scanning ? "Stop scan" : "Scan for devices");
        d.type = RT_ACTION;
        copy_str(val, 32, s.bt_scanning ? "Stop" : "Scan");
        return;
      }
      int i = row - 2;
      if (i < 0 || i >= s.bt_n) return;
      const hui_bt_device &dv = s.bt_dev[i];
      copy_str(title, HUI_TEXT, dv.name[0] ? dv.name : dv.addr);
      snprintf(sub, HUI_TEXT, "%s%s", dv.addr, dv.connected ? " - Connected" : (dv.paired ? " - Paired" : ""));
      d.type = RT_ACTION;
      copy_str(val, 32, dv.connected ? "Disconnect" : "Connect");
      return;
    }
    case SM_WIFI: {
      if (!g_caps.wifi) {
        copy_str(title, HUI_TEXT, "Wi-Fi");
        copy_str(sub, HUI_TEXT, "Unavailable on this hardware");
        d.type = RT_INFO;
        d.disabled = true;
        return;
      }
      if (row == 0) {
        copy_str(title, HUI_TEXT, "Wi-Fi");
        d.type = RT_TOGGLE;
        bool dis = setting_force_disabled(HUI_SET_WIFI_ON);
        d.disabled = dis;
        int32_t on = dis ? 0 : hui_setting_get(HUI_SET_WIFI_ON);
        d.toggle_on = on > 0;
        return;
      }
      if (row == 1) {
        copy_str(title, HUI_TEXT, "Scan for networks");
        d.type = RT_ACTION;
        copy_str(val, 32, "Scan");
        return;
      }
      if (row == 2) {
        copy_str(title, HUI_TEXT, "Status");
        d.type = RT_INFO;
        const char *link = "Off";
        if (g_services.wifi == HUI_LINK_CONNECTED) link = "Connected";
        else if (g_services.wifi == HUI_LINK_CONNECTING) link = "Connecting";
        else if (g_services.wifi == HUI_LINK_FAILED) link = "Failed";
        else if (g_services.wifi == HUI_LINK_IDLE) link = "Idle";
        else if (g_services.wifi == HUI_LINK_UNAVAILABLE) link = "Unavailable";
        if (g_services.wifi == HUI_LINK_CONNECTED && g_services.wifi_ssid[0])
          snprintf(sub, HUI_TEXT, "%s - %s", g_services.wifi_ssid,
                   g_services.wifi_ip[0] ? g_services.wifi_ip : link);
        else
          copy_str(sub, HUI_TEXT, link);
        return;
      }
      int i = row - 3;
      if (i < 0 || i >= s.wifi_n) return;
      const hui_wifi_net &wn = s.wifi_net[i];
      copy_str(title, HUI_TEXT, wn.ssid);
      bool needs_pw = wn.secured && !wn.saved;
      snprintf(sub, HUI_TEXT, "%s%s%s", wn.connected ? "Connected" : (wn.saved ? "Saved" : (wn.secured ? "Secured" : "Open")),
               wn.rssi ? " - " : "", wn.rssi ? "" : "");
      if (wn.rssi) snprintf(sub + strlen(sub), HUI_TEXT - strlen(sub), "%d dBm", (int)wn.rssi);
      d.type = RT_ACTION;
      d.disabled = needs_pw;
      if (needs_pw) copy_str(val, 32, "Password");
      else copy_str(val, 32, wn.connected ? "Connected" : "Connect");
      return;
    }
    case SM_DIAG: {
      const HaloDiagnostics &dg = g_diag;
      if (!g_caps.diagnostics) {
        copy_str(title, HUI_TEXT, "Diagnostics");
        copy_str(sub, HUI_TEXT, "Unavailable on this hardware");
        d.type = RT_INFO;
        d.disabled = true;
        return;
      }
      d.type = RT_INFO;
      switch (row) {
        case 0: {
          copy_str(title, HUI_TEXT, "Battery");
          halo_diag_format_percent(val, 32, dg.battery_percent_ok, dg.battery_percent);
          halo_diag_format_status(sub, HUI_TEXT, &dg);
          d.disabled = !dg.battery_percent_ok && !dg.battery_status_ok;
          break;
        }
        case 1: {
          copy_str(title, HUI_TEXT, "Voltage");
          halo_diag_format_voltage(val, 32, dg.battery_mv_ok, dg.battery_mv);
          char vb[32];
          halo_diag_format_voltage(vb, sizeof(vb), dg.vbus_ok, dg.vbus_mv);
          if (dg.usb_online_ok)
            snprintf(sub, HUI_TEXT, "USB %s, VBUS %s", dg.usb_online ? "online" : "off", vb);
          else
            copy_str(sub, HUI_TEXT, "USB unavailable");
          d.disabled = !dg.battery_mv_ok;
          break;
        }
        case 2: {
          copy_str(title, HUI_TEXT, "Memory");
          if (dg.mem_ok)
            snprintf(val, 32, "%u%% used", (unsigned)dg.mem_used_pct);
          else
            copy_str(val, 32, "unavailable");
          halo_diag_format_mem(sub, HUI_TEXT, &dg);
          d.disabled = !dg.mem_ok;
          break;
        }
        case 3: {
          copy_str(title, HUI_TEXT, "CPU");
          halo_diag_format_cpu(val, 32, &dg);
          halo_diag_format_load(sub, HUI_TEXT, &dg);
          d.disabled = !dg.cpu_ok;
          break;
        }
        case 4: {
          copy_str(title, HUI_TEXT, "FPS");
          halo_diag_format_fps(val, 32, &dg);
          char a[24], b[24];
          if (dg.loop_fps_ok)
            snprintf(a, sizeof(a), "%.1f/s", (double)dg.loop_fps);
          else
            copy_str(a, sizeof(a), "unavailable");
          if (dg.dirty_fps_ok)
            snprintf(b, sizeof(b), "%.1f/s", (double)dg.dirty_fps);
          else
            copy_str(b, sizeof(b), "unavailable");
          snprintf(sub, HUI_TEXT, "loop %s, dirty %s", a, b);
          d.disabled = !dg.fps_ok;
          break;
        }
        case 5: {
          copy_str(title, HUI_TEXT, "Frames");
          if (dg.stats_ok)
            snprintf(val, 32, "%u frames", (unsigned)dg.frames);
          else
            copy_str(val, 32, "unavailable");
          if (dg.stats_ok)
            snprintf(sub, HUI_TEXT, "%u drawn, %u nothing to draw", (unsigned)dg.dirty_frames,
                     (unsigned)dg.clean_frames);
          else
            copy_str(sub, HUI_TEXT, "unavailable");
          d.disabled = !dg.stats_ok;
          break;
        }
        case 6: {
          copy_str(title, HUI_TEXT, "Present");
          if (dg.display_stats_ok) {
            snprintf(val, 32, "copy %.2f ms", (double)dg.copy_ms);
            snprintf(sub, HUI_TEXT, "wait %.2f ms, eof %u", (double)dg.wait_ms,
                     (unsigned)dg.eof_timeouts);
          } else {
            copy_str(val, 32, "unavailable");
            copy_str(sub, HUI_TEXT, "unavailable");
          }
          d.disabled = !dg.display_stats_ok;
          break;
        }
        case 7: {
          copy_str(title, HUI_TEXT, "Uptime");
          halo_diag_format_uptime(val, 32, &dg);
          halo_diag_format_clock(sub, HUI_TEXT, &dg);
          d.disabled = !dg.uptime_ok && !dg.clock_ok;
          break;
        }
        case 8: {
          // Buttons: read-only key snapshot from halo_diagnostic's separate evdev client
          // (never grabs/drains halo_input). Value is the live down mask; sub is the last
          // pressed edge and wake count.
          copy_str(title, HUI_TEXT, "Buttons");
          halo_diag_format_keys(val, 32, &g_keys);
          if (!g_keys.available) {
            copy_str(sub, HUI_TEXT, "No input device");
            d.disabled = true;
          } else if (g_keys.last_pressed_ok) {
            snprintf(sub, HUI_TEXT, "Last: %s (%u), %u wakes", g_keys.last_pressed_name,
                     (unsigned)g_keys.last_pressed_code, (unsigned)g_keys.wake_count);
            d.current = g_keys.down_mask != 0;
          } else {
            copy_str(sub, HUI_TEXT, "No key pressed yet");
          }
          break;
        }
        case 9: {
          // LED self-test row: tap starts red, then steps green/blue/white, then stops
          // (zero channels + pattern 1). Leaving Diagnostics or normal cleanup also calls
          // halo_diag_led_restore(); never leave the LP5562 on pattern 0.
          copy_str(title, HUI_TEXT, "LED test");
          char lb[32];
          halo_diag_format_led(lb, sizeof(lb), &g_led);
          if (g_led.active) {
            copy_str(val, 32, lb);
            copy_str(sub, HUI_TEXT, g_led.step >= HALO_DIAG_LED_STEPS - 1 ? "Tap to stop test" : "Tap: next colour");
            d.current = true;
          } else if (g_led.last_result < 0) {
            copy_str(val, 32, "unavailable");
            copy_str(sub, HUI_TEXT, "LED control unavailable");
            d.disabled = true;
          } else {
            copy_str(val, 32, "idle");
            copy_str(sub, HUI_TEXT, "Tap to start test");
          }
          d.type = RT_LINK;
          break;
        }
        case 10: {
          copy_str(title, HUI_TEXT, "SD card");
          halo_diag_format_sd(val, 32, &dg);
          switch (dg.sd_error) {
            case HALO_DIAG_SD_ERR_NONE:
              copy_str(sub, HUI_TEXT, "Mounted, free / total");
              break;
            case HALO_DIAG_SD_ERR_ABSENT:
              copy_str(sub, HUI_TEXT, "No card inserted");
              d.disabled = true;
              break;
            case HALO_DIAG_SD_ERR_UNMOUNTED:
              copy_str(sub, HUI_TEXT, "Card present, not mounted");
              d.disabled = true;
              break;
            case HALO_DIAG_SD_ERR_STATVFS:
              copy_str(sub, HUI_TEXT, "Mounted, space unavailable");
              d.disabled = true;
              break;
            default:
              copy_str(sub, HUI_TEXT, "SD status unavailable");
              d.disabled = true;
              break;
          }
          break;
        }
        default:
          break;
      }
      return;
    }
    case SM_STORAGE: {
      if (!g_caps.storage_info) {
        copy_str(title, HUI_TEXT, "Storage");
        copy_str(sub, HUI_TEXT, "Unavailable on this hardware");
        d.type = RT_INFO;
        d.disabled = true;
        return;
      }
      hui_storage_info st;
      hui_get_storage(&st);
      if (row == 0) {
        copy_str(title, HUI_TEXT, "SD card");
        d.type = RT_INFO;
        if (!g_caps.card_sd) {
          copy_str(sub, HUI_TEXT, "Unsupported");
          d.disabled = true;
        } else if (!st.sd_present) {
          copy_str(sub, HUI_TEXT, "Not inserted");
          d.disabled = true;
        } else {
          fmt_capacity(sub, HUI_TEXT, st.sd_free, st.sd_size);
        }
        return;
      }
      if (row == 1) {
        copy_str(title, HUI_TEXT, "USB disk");
        d.type = RT_INFO;
        if (!g_caps.card_udisk) {
          copy_str(sub, HUI_TEXT, "Unsupported");
          d.disabled = true;
        } else if (!st.udisk_present) {
          copy_str(sub, HUI_TEXT, "Not inserted");
          d.disabled = true;
        } else {
          fmt_capacity(sub, HUI_TEXT, st.udisk_free, st.udisk_size);
        }
        return;
      }
      if (row == 2) {
        copy_str(title, HUI_TEXT, "Internal storage");
        d.type = RT_INFO;
        if (!st.internal_ok) {
          copy_str(sub, HUI_TEXT, "Unavailable");
          d.disabled = true;
        } else {
          fmt_capacity(sub, HUI_TEXT, st.internal_free, st.internal_size);
        }
        return;
      }
      copy_str(title, HUI_TEXT, st.synthetic ? "Preview data (fake provider)" : "Live data");
      d.type = RT_NOTE;
      return;
    }
    case SM_ABOUT: {
      if (!g_caps.about) {
        copy_str(title, HUI_TEXT, "About");
        copy_str(sub, HUI_TEXT, "Unavailable on this hardware");
        d.type = RT_INFO;
        d.disabled = true;
        return;
      }
      hui_about_info ab;
      hui_get_about(&ab);
      int n = 5 + (ab.serial[0] ? 1 : 0) + (ab.synthetic ? 1 : 0);
      if (row >= n) return;
      if (ab.synthetic && row == n - 1) {
        copy_str(title, HUI_TEXT, "Preview data (fake provider)");
        d.type = RT_NOTE;
        return;
      }
      static const char *const labels[6] = {"Device", "Firmware", "UI", "Core", "DAC", "Serial"};
      const char *vals[6] = {ab.device, ab.firmware, ab.ui, ab.core, ab.dac, ab.serial};
      if (row >= 0 && row < 6) {
        copy_str(title, HUI_TEXT, vals[row]);
        copy_str(sub, HUI_TEXT, labels[row]);
        d.type = RT_INFO;
      }
      return;
    }
    case SM_RESCAN: {
      const hui_scan_status &sc = g_scan;
      d.type = RT_INFO;
      if (row == 0) {
        copy_str(title, HUI_TEXT, sc.running ? "Cancel scan" : "Start scan");
        copy_str(sub, HUI_TEXT, sc.running ? "Scan in progress" : "Scan card for music");
        d.type = RT_ACTION;
        copy_str(val, 32, sc.running ? "Stop" : "Start");
        return;
      }
      if (row == 1) {
        const hui_setting_def *def = hui_get_setting_def(HUI_SET_SCAN_AUTO);
        copy_str(title, HUI_TEXT, def ? def->label : "Auto rescan");
        d.type = RT_TOGGLE;
        d.toggle_on = hui_setting_get(HUI_SET_SCAN_AUTO) > 0;
        d.disabled = setting_force_disabled(HUI_SET_SCAN_AUTO);
        return;
      }
      if (row == 2) {
        copy_str(title, HUI_TEXT, "Progress");
        snprintf(sub, HUI_TEXT, "%u files, %u tracks, %u failed", (unsigned)sc.files,
                 (unsigned)sc.tracks, (unsigned)sc.failed);
        copy_str(val, 32, sc.running ? "Scanning" : "Idle");
        return;
      }
      copy_str(title, HUI_TEXT, "Folder");
      copy_str(sub, HUI_TEXT, sc.folder[0] ? sc.folder : "No scan started");
      return;
    }
    default:
      return;
  }
}

// ---------------------------------------------------------------------------
// Status bar, header, row rendering, shared layout plumbing
// ---------------------------------------------------------------------------
static const HaloMask *battery_mask(void) {
  if (!g_diag.battery_percent_ok || g_diag.battery_percent < 0) return &ic_battery_empty_24;
  int p = g_diag.battery_percent;
  if (p >= 88) return &ic_battery_24;
  if (p >= 63) return &ic_battery_75_24;
  if (p >= 38) return &ic_battery_50_24;
  if (p >= 13) return &ic_battery_25_24;
  return &ic_battery_empty_24;
}

static void add_status_bar(Slot &s, bool show_title = true) {
  if (g_has_track) {
    add_circle(s, 18.0f, 16.0f, 4.0f, COL_ACCENT, 1.0f);
    // Now Playing hides the repeated song title; the play-state dot and battery stay.
    if (show_title)
      add_text_mid(s, inter_18, g_tr.title, 28.0f, 16.0f, 0, COL_TEXT2, 1.0f, 220.0f, nullptr);
  }
  if (g_diag.battery_percent_ok && g_diag.battery_percent >= 0)
    snprintf(s.bat_buf, sizeof(s.bat_buf), "%d%%", (int)g_diag.battery_percent);
  else
    copy_str(s.bat_buf, sizeof(s.bat_buf), "--");
  add_text_mid(s, inter_18, s.bat_buf, 304.0f, 16.0f, 2, COL_TEXT2, 1.0f, 60.0f, nullptr);
  bool charging = g_diag.battery_charging_ok && g_diag.battery_charging;
  add_mask_c(s, *battery_mask(), 330.0f, 16.0f, 27.0f, charging ? COL_ACCENT : COL_TEXT2, 1.0f, nullptr);
}

static void add_header(Slot &s, const char *title, bool back) {
  if (back) add_mask_c(s, ic_back, 28.0f, 60.0f, 28.0f, COL_TEXT, 1.0f, nullptr);
  float x = back ? 64.0f : MARGIN;
  float fit = 360.0f - x - MARGIN;
  add_text_mid(s, inter_23_sb, title, x, 60.0f, 0, COL_TEXT, 1.0f, fit, nullptr);
}

static void hide_slot_items(Slot &s) {
  for (int i = 0; i < SLOT_MAX_ITEMS; i++) {
    HaloItem &it = s.items[i];
    if (it.shown) {
      it.alpha = 0.0f;
      halo_item_commit(it);
    }
  }
  s.used = 0;
}

static void layout_begin(Slot &s) { s.used = 0; }

static void layout_commit(Slot &s, int prev_used, const HaloView &v) {
  for (int i = 0; i < s.used; i++) halo_view_commit(s.items[i], v);
  for (int i = s.used; i < prev_used; i++) {
    HaloItem &it = s.items[i];
    it.alpha = 0.0f;
    halo_item_commit(it);
  }
}

static void slot_draw(Slot &s) {
  for (int i = 0; i < s.used; i++) halo_item_draw(s.items[i]);
}

static void close_slot_resources(Slot &s) {
  if (s.list_open && s.handle) {
    hui_list_close(s.handle);
  }
  s.handle = 0;
  s.list_open = false;
}

// ---------------------------------------------------------------------------
// Row builder (generic 64 px rows, or 18 px note rows)
// ---------------------------------------------------------------------------
static void build_row_items(Slot &s, const RowDesc &d, int ry, int row, bool pressed, bool rail_shown) {
  if (d.type == RT_NOTE) {
    add_text_mid(s, inter_18, d.title, MARGIN, ry + 32.0f, 0, COL_DIM, 1.0f, CONTENT_W, nullptr);
    return;
  }
  bool can_press = pressed && !d.disabled;
  HaloItem *bg = can_press ? add_rrect(s, 180.0f, ry + 32.0f, 360.0f, ROW_H, 0.0f, COL_PRESS, 1.0f)
                           : nullptr;
  uint32_t tcol = d.disabled ? COL_DIM : (d.current ? COL_ACCENT : COL_TEXT);
  uint32_t scol = d.disabled ? COL_DIM : COL_TEXT2;
  uint32_t vcol = d.disabled ? COL_DIM : COL_TEXT2;

  if (d.type == RT_SLIDER) {
    int span = d.slider_max - d.slider_min;
    float frac = span > 0 ? clampf((float)(d.slider_val - d.slider_min) / (float)span, 0.0f, 1.0f) : 0.0f;
    // While the finger drags this row, the knob follows the finger continuously; the
    // value text/action still snaps to the setting's step. On release it snaps back
    // to the stored value (at most half a step).
    const bool dragging_here = s.slider_drag && s.slider_row == row;
    if (dragging_here) frac = clampf(s.slider_frac, 0.0f, 1.0f);
    add_text_top(s, inter_23, d.title, MARGIN, ry + 5.0f, 0, d.disabled ? COL_DIM : COL_TEXT, 1.0f, 240.0f,
                 bg);
    if (d.value && d.value[0])
      add_text_top(s, inter_18, d.value, 344.0f, ry + 8.0f, 2, vcol, 1.0f, 120.0f, bg);
    float by = ry + 46.0f;
    add_rrect(s, 180.0f, by, CONTENT_W, 8.0f, 4.0f, COL_PRESS, 1.0f);
    if (d.bipolar && d.slider_min < 0 && d.slider_max > 0) {
      // EQ bands (-120..120): 0 dB sits at the track centre; fill grows left or right
      // from that centre, with a centre tick visible above/below the knob.
      float zero_frac = clampf((float)(0 - d.slider_min) / (float)span, 0.0f, 1.0f);
      float cx0 = q16(MARGIN + zero_frac * CONTENT_W);
      float xpos = q16(MARGIN + frac * CONTENT_W);
      add_rrect(s, cx0, by, 2.0f, 24.0f, 1.0f, COL_DIM, 1.0f);
      float fx0 = fminf(cx0, xpos), fx1 = fmaxf(cx0, xpos);
      float fw = fx1 - fx0;
      if (fw >= 2.0f)
        add_rrect(s, (fx0 + fx1) * 0.5f, by, fw, 8.0f, 4.0f, d.disabled ? COL_DIM : COL_ACCENT, 1.0f);
      add_circle(s, xpos, by, 9.0f, d.disabled ? COL_DIM : COL_TEXT, 1.0f);
    } else {
      float fill = dragging_here ? q16(frac * CONTENT_W) : floorf(frac * CONTENT_W + 0.5f);
      if (fill >= 8.0f)
        add_rrect(s, MARGIN + fill * 0.5f, by, fill, 8.0f, 4.0f, d.disabled ? COL_DIM : COL_ACCENT, 1.0f);
      add_circle(s, MARGIN + fill, by, 9.0f, d.disabled ? COL_DIM : COL_TEXT, 1.0f);
    }
    return;
  }

  float tx = MARGIN;
  float right = MARGIN + CONTENT_W;
  if (rail_shown) right = RAIL_X - 8.0f;
  if (d.cover || d.folder) {
    add_rrect(s, 36.0f, ry + 32.0f, 48.0f, 48.0f, 6.0f, COL_SURF, 1.0f);
    const HaloImage *cover = d.cover ? cover_image64(d.art) : nullptr;
    if (d.folder) {
      add_mask_c(s, ic_folder_24, 36.0f, ry + 32.0f, 22.0f, d.disabled ? COL_DIM : COL_ACCENT, 1.0f, nullptr);
    } else if (cover) {
      // Rounded 64 px RGB565 cover scaled to the 48 px tile; alpha mask carries the
      // 6 px corner radius (source radius 8) and the surface tile stays underneath.
      add_image_c(s, cover, 36.0f, ry + 32.0f, 48.0f, d.disabled ? 0.45f : 1.0f, d.art);
    } else {
      // Loading / no art: keep the plain surface tile with the note/disc mark.
      add_circle(s, 36.0f, ry + 32.0f, 10.0f, d.disabled ? COL_DIM : COL_ACCENT, 1.0f);
      add_circle(s, 36.0f, ry + 32.0f, 3.0f, COL_SURF, 1.0f);
    }
    tx = 72.0f;
  }

  bool two_line = false;
  if (d.type == RT_LIB || d.type == RT_INFO || (d.type == RT_LINK && d.sub && d.sub[0])) two_line = true;
  if (d.type == RT_TOGGLE) {
    add_text_mid(s, inter_23, d.title, tx, ry + 32.0f, 0, tcol, 1.0f, 240.0f, bg);
    if (d.sub && d.sub[0]) {
      add_text_top(s, inter_18, d.sub, tx, ry + 34.0f, 0, scol, 1.0f, 240.0f, bg);
    } else {
      add_rrect(s, 318.0f, ry + 32.0f, 52.0f, 30.0f, 15.0f, d.disabled ? COL_PRESS : (d.toggle_on ? COL_ACCENT : COL_PRESS),
                1.0f);
      add_circle(s, d.toggle_on ? 332.0f : 304.0f, ry + 32.0f, 11.0f, d.disabled ? COL_DIM : COL_TEXT, 1.0f);
    }
    return;
  }
  if (d.type == RT_CHOICE) {
    float value_w = (d.value && d.value[0]) ? 118.0f : 0.0f;
    float chev_w = d.chevron ? 20.0f : 0.0f;
    float check_w = d.checked ? 30.0f : 0.0f;
    float fit = right - tx - value_w - chev_w - check_w - 4.0f;
    add_text_mid(s, inter_23, d.title, tx, ry + 32.0f, 0, tcol, 1.0f, fit, bg);
    if (d.value && d.value[0])
      add_text_mid(s, inter_18, d.value, right - check_w - chev_w, ry + 32.0f, 2, vcol, 1.0f, value_w, bg);
    if (d.checked) add_mask_c(s, ic_check_24, right - 10.0f, ry + 32.0f, 18.0f, COL_ACCENT, 1.0f, bg);
    if (d.chevron) add_mask_c(s, ic_chevron_right_24, right - 8.0f, ry + 32.0f, 12.0f, COL_DIM, 1.0f, nullptr);
    return;
  }
  if (d.type == RT_ACTION) {
    float value_w = (d.value && d.value[0]) ? 120.0f : 0.0f;
    add_text_mid(s, inter_23, d.title, tx, ry + 32.0f, 0, tcol, 1.0f, right - tx - value_w - 8.0f, bg);
    if (d.value && d.value[0])
      add_text_mid(s, inter_18, d.value, right, ry + 32.0f, 2, vcol, 1.0f, value_w, bg);
    return;
  }
  if (two_line) {
    if (d.type == RT_LIB) {
      float fit = right - tx - (d.chevron ? 24.0f : 0.0f) - (d.current ? 20.0f : 0.0f);
      add_text_top(s, inter_23, d.title, tx, ry + 7.0f, 0, tcol, 1.0f, fit, bg);
      add_text_top(s, inter_18, d.sub ? d.sub : "", tx, ry + 35.0f, 0, scol, 1.0f, fit, bg);
      if (d.chevron) add_mask_c(s, ic_chevron_right_24, right - 8.0f, ry + 32.0f, 12.0f, COL_DIM, 1.0f, nullptr);
      if (d.current) add_mask_c(s, ic_play_24, right - (d.chevron ? 26.0f : 10.0f), ry + 32.0f, 14.0f, COL_ACCENT, 1.0f, bg);
      return;
    }
    // RT_INFO / RT_LINK with note: title left, value right, sub below.
    float value_w = (d.value && d.value[0]) ? 124.0f : 0.0f;
    add_text_top(s, inter_23, d.title, tx, ry + 7.0f, 0, tcol, 1.0f, right - tx - value_w - 8.0f, bg);
    if (d.value && d.value[0])
      add_text_top(s, inter_18, d.value, right, ry + 8.0f, 2, vcol, 1.0f, value_w, bg);
    add_text_top(s, inter_18, d.sub ? d.sub : "", tx, ry + 35.0f, 0, scol, 1.0f, right - tx, bg);
    if (d.type == RT_LINK && d.chevron && !d.disabled)
      add_mask_c(s, ic_chevron_right_24, right - 8.0f, ry + 32.0f, 12.0f, COL_DIM, 1.0f, nullptr);
    return;
  }
  // Single-line link/action (no sub).
  float value_w = (d.value && d.value[0]) ? 140.0f : 0.0f;
  float fit = right - tx - value_w - (d.chevron ? 24.0f : 0.0f);
  add_text_mid(s, inter_23, d.title, tx, ry + 32.0f, 0, tcol, 1.0f, fit, bg);
  if (d.value && d.value[0])
    add_text_mid(s, inter_18, d.value, right - (d.chevron ? 20.0f : 0.0f), ry + 32.0f, 2, vcol, 1.0f, value_w, bg);
  if (d.chevron) add_mask_c(s, ic_chevron_right_24, right - 8.0f, ry + 32.0f, 12.0f, COL_DIM, 1.0f, nullptr);
}

// ---------------------------------------------------------------------------
// Slot open/close plumbing
// ---------------------------------------------------------------------------
static void sc0_enter();
static void sc0_update(float dt);
static void sc0_layout(const HaloView &v);
static void sc0_draw();
static void sc1_enter();
static void sc1_update(float dt);
static void sc1_layout(const HaloView &v);
static void sc1_draw();
static void sc2_enter();
static void sc2_update(float dt);
static void sc2_layout(const HaloView &v);
static void sc2_draw();
static void sc3_enter();
static void sc3_update(float dt);
static void sc3_layout(const HaloView &v);
static void sc3_draw();
static void sc4_enter();
static void sc4_update(float dt);
static void sc4_layout(const HaloView &v);
static void sc4_draw();

static const HaloScreen g_screens[5] = {
    {sc0_enter, sc0_update, sc0_layout, sc0_draw, true, 0, nullptr},
    {sc1_enter, sc1_update, sc1_layout, sc1_draw, true, 0, nullptr},
    {sc2_enter, sc2_update, sc2_layout, sc2_draw, true, 0, nullptr},
    {sc3_enter, sc3_update, sc3_layout, sc3_draw, true, 0, nullptr},
    {sc4_enter, sc4_update, sc4_layout, sc4_draw, true, 0, nullptr},
};

static void page_list_set_count(Slot &s, int n, bool preserve_scroll);
static void add_toast(Slot &s, int idx);

static void open_child(int idx, int kind, int mode, int arg, const char *title, const hui_query *q,
                       bool has_query, const char *search, int screen_id = -1);
static void open_library_child(int idx, hui_lib_kind kind, hui_lib_kind parent_kind, uint32_t parent,
                               const char *search, const char *title);
static void page_activate_row(Slot &s, int idx, int row);
static void page_slider_from_x(Slot &s, int row, float x);
static void page_update(Slot &s, int idx, float dt);
static void page_layout(Slot &s, int idx, const HaloView &v);
static void search_update(Slot &s, int idx, float dt);
static void search_layout(Slot &s, int idx, const HaloView &v);
static void np_update(Slot &s, int idx, float dt);
static void np_layout(Slot &s, int idx, const HaloView &v);
static void home_update(Slot &s, int idx, float dt);
static void home_layout(Slot &s, int idx, const HaloView &v);

static void page_list_init_raw(Slot &s, int n) {
  if (n < 1) n = 1;
  float h = n * ROW_H;
  float bottom = (h < (HALO_H - CONTENT_Y)) ? CONTENT_Y + h : (float)HALO_H;
  halo_list_init(s.list, &h, 1, CONTENT_Y, bottom, false);
  s.list.edge = 1.0f;
  s.list.gap = 0.0f;
  s.list.width = 0.0f;
  s.list_ready = true;
}

static void page_list_set_count(Slot &s, int n, bool preserve_scroll) {
  const float old_scroll = s.list.scroll;
  const bool had = s.list_ready;
  const bool finger_owned = halo_finger.down && halo_finger.owner == &s.list;
  s.count = n;
  page_list_init_raw(s, n < 1 ? 1 : n);
  if (preserve_scroll && had) {
    int rows = n < 1 ? 1 : n;
    float min_scroll = (rows * ROW_H > (HALO_H - CONTENT_Y)) ? (float)HALO_H - rows * ROW_H : CONTENT_Y;
    float scroll = clampf(old_scroll, min_scroll, CONTENT_Y);
    s.list.scroll = scroll;
    s.list.last = scroll;
    if (finger_owned) {
      // Re-init must not jump a list the finger still holds: start the drag from the
      // kept scroll, with the inverse rubber coordinate when still beyond an edge.
      if (scroll > CONTENT_Y)
        s.list.g_start = CONTENT_Y + rubber_inv(scroll - CONTENT_Y);
      else if (scroll < min_scroll)
        s.list.g_start = min_scroll + rubber_inv(scroll - min_scroll);
      else
        s.list.g_start = scroll;
      s.list.g_ref = halo_finger.y;
      s.list.back_on = false;
      s.list.flinging = false;
      s.list.fling_v = 0.0f;
    } else {
      s.list.fling_v = 0.0f;
      s.list.flinging = false;
      s.list.back_on = false;
    }
  }
}

static void slot_enter(Slot &s, int slot_index) {
  (void)slot_index;
  hide_slot_items(s);
  close_slot_resources(s);
  s.screen_id = s.pend_screen_id;
  s.kind = s.pend_kind;
  s.mode = s.pend_mode;
  s.arg = s.pend_arg;
  copy_str(s.title, sizeof(s.title), s.pend_title);
  s.pressed_row = -1;
  s.arm_back = false;
  s.arm_status = false;
  s.long_back_fired = false;
  s.rail_active = false;
  s.rail_char = 'A';
  s.slider_drag = false;
  s.slider_row = -1;
  s.slider_frac = 0.0f;
  s.bt_n = s.wifi_n = 0;
  s.bt_scanning = false;
  s.list_answered = false;
  s.list_error = 0;
  s.confirm_action = CONF_NONE;
  s.arm_confirm = 0;
  s.confirm_err_rc = 0;
  s.power_err_rc = 0;
  s.reboot_err_rc = 0;
  s.confirm_anim = 0.0f;
  s.list_ready = false;
  if (s.kind == SK_HOME) {
    halo_pager_begin(s.pager, HOME_PAGES);
    s.pager.drag = false;
    s.pager_grab_off = 0.0f;
    s.pager_grab_x = 0.0f;
    s.pager_regrab = false;
    s.pager_frozen = false;
    for (int i = 0; i < 8; i++) s.pager.dots[i].alpha = 0.0f;
    s.pager.page = 0;
    return;
  }
  if (s.kind == SK_NOW) {
    s.np_scrub = false;
    s.np_scrub_ms = 0.0f;
    s.np_scrub_base = 0.0f;
    s.np_scrub_fine = false;
    s.arm_btn = 0;
    s.arm_queue = false;
    s.strip_open = false;
    s.strip_until = 0;
    s.strip_anim = 0.0f;
    s.queue_panel = false;
    s.np_lyrics = false;
    s.np_vol_drag = false;
    s.np_vol_frac = 0.0f;
    s.np_vol_show = -1.0f;
    s.arm_sheet = 0;
    return;
  }
  if (s.kind != SK_PAGE) return;
  if (s.mode == SM_LIBRARY) {
    s.query = s.pend_query;
    s.handle = hui_list_open(&s.query);
    s.list_open = s.handle != 0;
    // Lists are answered asynchronously (HUI_EV_LIST); show Loading... until then.
    s.list_answered = !s.list_open;
    s.list_error = s.list_open ? 0 : HUI_ERR_NOMEM;
    page_list_set_count(s, 0, false);
  } else if (s.mode == SM_SEARCH) {
    s.search[0] = 0;
    if (s.pend_has_search) copy_str(s.search, sizeof(s.search), s.pend_search);
  } else if (s.mode == SM_DIAG) {
    halo_diag_reset();
    halo_diag_read(&g_diag);
    halo_diag_keys_read(&g_keys);
    halo_diag_led_status(&g_led);
    g_diag_last_ms = halo_ms();
    g_diag_primed = true;
    page_list_set_count(s, page_row_count(s), false);
  } else if (s.mode == SM_BT) {
    if (g_caps.bt) refresh_bt(s);
    page_list_set_count(s, page_row_count(s), false);
  } else if (s.mode == SM_WIFI) {
    if (g_caps.wifi) refresh_wifi(s);
    page_list_set_count(s, page_row_count(s), false);
  } else if (s.mode == SM_MENU_SETTINGS) {
    page_list_set_count(s, SETTINGS_ROW_COUNT, false);
  } else {
    page_list_set_count(s, page_row_count(s), false);
  }
}

static void open_child(int idx, int kind, int mode, int arg, const char *title, const hui_query *q,
                       bool has_query, const char *search, int screen_id) {
  if (idx < 0 || idx >= 4) return;
  int ni = idx + 1;
  Slot &n = g_slots[ni];
  n.pend_kind = kind;
  n.pend_mode = mode;
  n.pend_arg = arg;
  n.pend_screen_id = screen_id;
  copy_str(n.pend_title, sizeof(n.pend_title), title ? title : "");
  if (has_query && q) {
    n.pend_query = *q;
    n.pend_has_query = true;
  } else {
    n.pend_has_query = false;
  }
  n.pend_has_search = (search != nullptr);
  if (search) copy_str(n.pend_search, sizeof(n.pend_search), search);
  halo_nav_open(g_screens[ni]);
}

static void open_library_child(int idx, hui_lib_kind kind, hui_lib_kind parent_kind, uint32_t parent,
                               const char *search, const char *title) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = kind;
  q.parent_kind = kind == HUI_LIB_SONGS ? parent_kind : HUI_LIB_FOLDERS;
  if (kind == HUI_LIB_FOLDERS) q.parent_kind = HUI_LIB_FOLDERS;
  q.parent = parent;
  q.sort = HUI_SORT_NAME;
  if (search) copy_str(q.search, sizeof(q.search), search);
  open_child(idx, SK_PAGE, SM_LIBRARY, 0, title, &q, true, nullptr);
}

static void open_page_child(int idx, int mode, int arg, const char *title) {
  open_child(idx, SK_PAGE, mode, arg, title, nullptr, false, nullptr);
}

static void open_now_child(int idx) {
  open_child(idx, SK_NOW, 0, 0, "", nullptr, false, nullptr);
}

// ---------------------------------------------------------------------------
// Home screen (3 sideways pages, 2 x 3 icons per page, dots)
// ---------------------------------------------------------------------------
static int home_icon_at(Slot &s, float x, float y) {
  if (y < HOME_TOP || y >= HOME_TOP + 3.0f * 120.0f) return -1;
  int row = (int)((y - HOME_TOP) / 120.0f);
  if (row < 0) row = 0;
  if (row > 2) row = 2;
  int col = x < 180.0f ? 0 : 1;
  int page = (int)lroundf(s.pager.off.x);
  if (page < 0) page = 0;
  if (page >= HOME_PAGES) page = HOME_PAGES - 1;
  return page * HOME_ICONS_PER_PAGE + row * 2 + col;
}

static void home_activate(int icon, int idx) {
  switch (icon) {
    case 0:
      open_page_child(idx, SM_MENU_MUSIC, 0, "Music");
      break;
    case 1:
      open_library_child(idx, HUI_LIB_ARTISTS, HUI_LIB_SONGS, 0, "", "Artists");
      break;
    case 2:
      open_library_child(idx, HUI_LIB_ALBUMS, HUI_LIB_SONGS, 0, "", "Albums");
      break;
    case 3:
      open_library_child(idx, HUI_LIB_SONGS, HUI_LIB_SONGS, 0, "", "Songs");
      break;
    case 4:
      open_library_child(idx, HUI_LIB_PLAYLISTS, HUI_LIB_SONGS, 0, "", "Playlists");
      break;
    case 5:
      open_page_child(idx, SM_SEARCH, 0, "Search");
      break;
    case 6:
      open_library_child(idx, HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, 0, "", "Folders");
      break;
    case 7:
      open_library_child(idx, HUI_LIB_GENRES, HUI_LIB_SONGS, 0, "", "Genres");
      break;
    case 8:
      open_library_child(idx, HUI_LIB_ALBUM_ARTISTS, HUI_LIB_SONGS, 0, "", "Album Artists");
      break;
    case 9:
      open_library_child(idx, HUI_LIB_FAVORITES, HUI_LIB_SONGS, 0, "", "Favourites");
      break;
    case 10:
      open_library_child(idx, HUI_LIB_RECENT_PLAYED, HUI_LIB_SONGS, 0, "", "Recently Played");
      break;
    case 11:
      open_page_child(idx, SM_QUEUE, 0, "Queue");
      break;
    case 12:
      open_page_child(idx, SM_MENU_SETTINGS, 0, "Settings");
      break;
    case 13:
      open_page_child(idx, SM_EQ, 0, "Equalizer");
      break;
    case 14:
      open_page_child(idx, SM_DIAG, 0, "Diagnostics");
      break;
    case 15:
      open_page_child(idx, SM_STORAGE, 0, "Storage");
      break;
    case 16:
      open_page_child(idx, SM_CHOICE, HUI_SET_SLEEP_TIMER, "Sleep Timer");
      break;
    case 17:
      open_page_child(idx, SM_ABOUT, 0, "About");
      break;
    default:
      break;
  }
}

// Home pager motion (UI-owned so re-grabbing while it settles continues from the
// current offset instead of jumping back to the integer page). Same physics as
// vendored HaloPager: 1:1 finger, rubber beyond the ends, 0.33 page / 0.6 page/s
// release thresholds, critical 0.1405 s settle spring.
static void home_pager_update(Slot &s, float dt) {
  HaloPager &p = s.pager;
  HaloFinger &f = halo_finger;
  if (f.pressed && !p.drag) {
    // A touch interrupts motion at once: freeze a settling page at its current offset
    // during touch slop, and remember it was a re-grab so drag start stays continuous.
    const bool settling = fabsf(p.off.x - (float)p.page) > 0.0001f ||
                          fabsf(p.off.target - (float)p.page) > 0.0001f || fabsf(p.off.v) > 0.0001f;
    s.pager_regrab = settling;
    if (settling) {
      p.off.target = p.off.x;
      p.off.v = 0.0f;
      s.pager_frozen = true;
    }
  }
  if (f.down && f.dragging && f.horiz && f.edge != HALO_EDGE_TOP && f.edge != HALO_EDGE_BOTTOM &&
      halo_finger_claim(&p)) {
    if (!p.drag) {
      p.drag = true;
      s.pager_frozen = false;
      const bool settling = fabsf(p.off.x - (float)p.page) > 0.0001f ||
                            fabsf(p.off.target - (float)p.page) > 0.0001f || fabsf(p.off.v) > 0.0001f;
      s.pager_grab_off = p.off.x;
      // From rest the page follows the whole touch-down travel (as HaloPager did);
      // when catching a settling page/screen, start from where it is now (no jump).
      s.pager_grab_x = (settling || s.pager_regrab) ? f.x : f.x0;
    }
    float o = s.pager_grab_off - (f.x - s.pager_grab_x) / (float)HALO_W;
    if (o < 0.0f)
      o = -0.25f * (1.0f - 1.0f / (1.0f - o * 2.0f));
    if (o > (float)(p.count - 1))
      o = (float)(p.count - 1) +
          0.25f * (1.0f - 1.0f / (1.0f + (o - (float)(p.count - 1)) * 2.0f));
    p.off.x = o;
    p.off.target = o;
    p.off.v = -f.vx / (float)HALO_W;
  } else if (p.drag) {
    p.drag = false;
    s.pager_frozen = false;
    const float moved = p.off.x - (float)p.page;
    const float v = p.off.v;
    int to = p.page;
    if (v > 0.6f || (moved > 0.33f && v > -0.6f))
      to++;
    else if (v < -0.6f || (moved < -0.33f && v < 0.6f))
      to--;
    halo_pager_go(p, to);
  } else if (s.pager_frozen && !f.down) {
    // Touched a settling page and lifted without a drag: resume to the page target.
    p.off.target = (float)p.page;
    p.off.v = 0.0f;
    s.pager_frozen = false;
  }
  if (!p.drag) halo_spring_run(p.off, pager_spring_k(), dt);
}

static void home_update(Slot &s, int idx, float dt) {
  HaloFinger &f = halo_finger;
  home_pager_update(s, dt);
  if (f.pressed && !f.owner) {
    s.arm_back = false;
    s.arm_status = false;
    s.pressed_row = -1;
    if (f.y0 < STATUS_H) {
      if (g_has_track) s.arm_status = true;
    } else {
      int hit = home_icon_at(s, f.x0, f.y0);
      if (hit >= 0) s.pressed_row = hit;
    }
  }
  if (f.released && f.tap && !f.owner) {
    if (s.arm_status) {
      open_now_child(idx);
    } else if (s.pressed_row >= 0) {
      int page = (int)lroundf(s.pager.off.x);
      if (page < 0) page = 0;
      if (page >= HOME_PAGES) page = HOME_PAGES - 1;
      if (s.pressed_row / HOME_ICONS_PER_PAGE == page) home_activate(s.pressed_row, idx);
    }
  }
  if (!f.down || f.dragging || f.owner) {
    if (f.released || f.dragging || !f.down) {
      s.pressed_row = -1;
      s.arm_back = false;
      s.arm_status = false;
    }
  }
}

static void home_layout(Slot &s, int idx, const HaloView &v) {
  (void)idx;
  int prev = s.used;
  layout_begin(s);
  add_status_bar(s);

  bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner;
  for (int p = 0; p < HOME_PAGES; p++) {
    if (!halo_pager_visible(s.pager, p)) continue;
    const float dx = floorf(halo_pager_x(s.pager, p) + 0.5f);  // whole pixels: text stays sharp while it slides
    add_text_mid(s, inter_23_sb, kHomePageTitles[p], MARGIN + dx, 60.0f, 0, COL_TEXT, 1.0f, 360.0f - 2.0f * MARGIN, nullptr);
    for (int k = 0; k < HOME_ICONS_PER_PAGE; k++) {
      int icon = p * HOME_ICONS_PER_PAGE + k;
      if (icon < 0 || icon >= HOME_ICON_COUNT) continue;
      int col = k & 1, row = k >> 1;
      float cx = HOME_COL_CX[col] + dx;
      float cy = HOME_ROW_CY[row];
      bool pressed = finger_active && s.pressed_row == icon;
      HaloItem *bg = add_circle(s, cx, cy, HOME_ICON_R, pressed ? COL_PRESS : kHomeColors[icon], 1.0f);
      add_mask_c(s, *kHomeIcons[icon], cx, cy, 44.0f, COL_TEXT, 1.0f, bg);
      add_text_mid(s, inter_18, kHomeLabels[icon], cx, cy + HOME_LABEL_DY, 1, COL_TEXT, 1.0f, 140.0f, nullptr);
    }
  }

  // Page dots (own HaloItems, follow the pager offset like HaloPager's dots).
  const float gap = 14.0f;
  const float x0 = 180.0f - (HOME_PAGES - 1) * gap * 0.5f;
  for (int i = 0; i < HOME_PAGES; i++) {
    float near = clampf(1.0f - fabsf(s.pager.off.x - (float)i), 0.0f, 1.0f);
    float r = q16(3.2f + 1.3f * near);
    add_circle(s, x0 + i * gap, HOME_DOTS_Y, r, lerp_rgb(COL_DIM, COL_TEXT, near), 1.0f);
  }
  add_toast(s, idx);
  layout_commit(s, prev, v);
}

// ---------------------------------------------------------------------------
// Generic page list update / layout
// ---------------------------------------------------------------------------
static bool want_long_back(Slot &s) {
  HaloFinger &f = halo_finger;
  if (s.long_back_fired) return false;
  if (!f.down || f.dragging || f.owner) return false;
  if (f.y0 < 32.0f || f.y0 >= 88.0f) return false;
  if ((uint32_t)(halo_ms() - f.t0) < 600u) return false;
  if (!halo_finger_claim(&s)) return false;
  s.long_back_fired = true;
  return true;
}

static void rail_jump(Slot &s, float y, int idx) {
  (void)idx;
  if (s.mode != SM_LIBRARY || !s.list_open || !s.handle || s.count < 50) return;
  float yy = clampf(y, CONTENT_Y, (float)HALO_H - 0.01f);
  int want = (int)((yy - CONTENT_Y) / (HALO_H - CONTENT_Y) * 27.0f);
  if (want < 0) want = 0;
  if (want > 26) want = 26;
  uint8_t letter = want < 26 ? (uint8_t)('A' + want) : (uint8_t)'#';
  int target = hui_list_letter(s.handle, letter);
  if (target < 0) target = s.count - 1;
  float min_scroll = (s.count * ROW_H > (HALO_H - CONTENT_Y)) ? (float)HALO_H - s.count * ROW_H : CONTENT_Y;
  float scroll = clampf(CONTENT_Y - target * ROW_H, min_scroll, CONTENT_Y);
  s.list.scroll = scroll;
  s.list.fling_v = 0.0f;
  s.list.flinging = false;
  s.list.back_on = false;
  s.rail_char = (char)letter;
}

static void page_slider_from_x(Slot &s, int row, float x) {
  int v = 0, mn = 0, mx = 0, id = 0;
  bool dis = false;
  if (!slider_row_info(s, row, &v, &mn, &mx, &dis, &id)) return;
  if (dis || id == -3) return;
  float frac = clampf((x - MARGIN) / CONTENT_W, 0.0f, 1.0f);
  if (id == -2) frac = fminf(frac, max_volume_frac());
  s.slider_frac = frac;
  float raw = (float)mn + frac * (float)(mx - mn);
  int step = 1;
  const hui_setting_def *def = id >= 0 ? hui_get_setting_def((uint8_t)id) : nullptr;
  if (def && def->step > 0) step = def->step;
  raw = (float)mn + lroundf((raw - (float)mn) / (float)step) * (float)step;
  int nv = (int)lroundf(raw);
  if (nv < mn) nv = mn;
  if (nv > mx) nv = mx;
  if (id == -1) {
    g_brightness = nv;
    halo_system_brightness_set((nv * 255 + 50) / 100);
    s.brightness_dirty = true;
  } else if (id == -2) {
    hui_set_volume(nv);
    refresh_playback();
  } else if (id >= 0) {
    apply_setting_set((uint8_t)id, nv);
  }
}

static void page_activate_row(Slot &s, int idx, int row) {
  switch (s.mode) {
    case SM_LIBRARY: {
      hui_row hr;
      if (!get_ui_row(s, row, &hr) || hr.missing) return;
      if (hr.kind == HUI_LIB_SONGS) {
        if (s.list_open && s.handle) hui_play_list(s.handle, row, g_pb.shuffle ? 1 : 0);
        refresh_playback();
        open_now_child(idx);
        return;
      }
      if (hr.kind == HUI_LIB_FOLDERS) {
        open_library_child(idx, HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, hr.id, "", hr.title);
      } else {
        open_library_child(idx, HUI_LIB_SONGS, hr.kind, hr.id, "", hr.title);
      }
      return;
    }
    case SM_MENU_MUSIC: {
      switch (row) {
        case 0:
          open_library_child(idx, HUI_LIB_ARTISTS, HUI_LIB_SONGS, 0, "", "Artists");
          break;
        case 1:
          open_library_child(idx, HUI_LIB_ALBUMS, HUI_LIB_SONGS, 0, "", "Albums");
          break;
        case 2:
          open_library_child(idx, HUI_LIB_ALBUM_ARTISTS, HUI_LIB_SONGS, 0, "", "Album Artists");
          break;
        case 3:
          open_library_child(idx, HUI_LIB_SONGS, HUI_LIB_SONGS, 0, "", "Songs");
          break;
        case 4:
          open_library_child(idx, HUI_LIB_GENRES, HUI_LIB_SONGS, 0, "", "Genres");
          break;
        case 5:
          open_library_child(idx, HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, 0, "", "Folders");
          break;
        case 6:
          open_library_child(idx, HUI_LIB_PLAYLISTS, HUI_LIB_SONGS, 0, "", "Playlists");
          break;
        case 7:
          open_library_child(idx, HUI_LIB_FAVORITES, HUI_LIB_SONGS, 0, "", "Favourites");
          break;
        case 8:
          open_library_child(idx, HUI_LIB_RECENT_PLAYED, HUI_LIB_SONGS, 0, "", "Recently Played");
          break;
        case 9:
          open_page_child(idx, SM_SEARCH, 0, "Search");
          break;
        case 10:
          if (g_has_track) open_now_child(idx);
          break;
        default:
          break;
      }
      return;
    }
    case SM_MENU_SETTINGS: {
      if (row < 2) return;  // sliders handled by drag
      int mi = row - 2;
      if (mi < 0 || mi >= SET_MENU_COUNT) return;
      const SetMenuDef &m = kSetMenu[mi];
      if (m.mode < 0) {
        if (m.mode == -1) {
          hui_settings_reset();
          refresh_playback();
          return;
        }
        if (m.mode == -2) {
          if (s.power_err_rc != 0) return;
          s.confirm_action = CONF_POWER_OFF;
        } else {
          if (s.reboot_err_rc != 0) return;
          s.confirm_action = CONF_REBOOT;
        }
        s.arm_confirm = 0;
        s.confirm_err_rc = 0;
        s.rail_active = false;
        s.slider_drag = false;
        s.list.fling_v = 0.0f;
        s.list.flinging = false;
        s.list.back_on = false;
        return;
      }
      if (m.mode == SM_EQ) {
        if (!setting_force_disabled(HUI_SET_EQ_ON)) open_page_child(idx, SM_EQ, 0, m.title);
        return;
      }
      if (m.mode == SM_BT) {
        if (!g_caps.bt) return;
        open_page_child(idx, SM_BT, 0, m.title);
        return;
      }
      if (m.mode == SM_WIFI) {
        if (!g_caps.wifi) return;
        open_page_child(idx, SM_WIFI, 0, m.title);
        return;
      }
      if (m.mode == SM_STORAGE) {
        if (!g_caps.storage_info) return;
        open_page_child(idx, SM_STORAGE, 0, m.title);
        return;
      }
      if (m.mode == SM_ABOUT) {
        if (!g_caps.about) return;
        open_page_child(idx, SM_ABOUT, 0, m.title);
        return;
      }
      if (m.mode == SM_DIAG) {
        if (!g_caps.diagnostics) return;
        open_page_child(idx, SM_DIAG, 0, m.title);
        return;
      }
      if (m.mode == SM_RESCAN) {
        open_page_child(idx, SM_RESCAN, 0, m.title);
        return;
      }
      if (setting_force_disabled(m.setting)) return;
      open_page_child(idx, m.mode, m.setting, m.title);
      return;
    }
    case SM_CHOICE: {
      const hui_setting_def *def = hui_get_setting_def((uint8_t)s.arg);
      if (!def || setting_force_disabled((uint8_t)s.arg)) return;
      if (row < 0 || row >= def->option_count) return;
      if (def->disabled_options & (1u << (unsigned)row)) return;
      apply_setting_set((uint8_t)s.arg, row);
      refresh_playback();
      return;
    }
    case SM_TOGGLE: {
      if (row != 0) return;
      if (setting_force_disabled((uint8_t)s.arg)) return;
      int32_t cur = hui_setting_get((uint8_t)s.arg);
      apply_setting_set((uint8_t)s.arg, cur ? 0 : 1);
      refresh_playback();
      return;
    }
    case SM_EQ: {
      if (row == 0) {
        if (setting_force_disabled(HUI_SET_EQ_ON)) return;
        int32_t cur = hui_setting_get(HUI_SET_EQ_ON);
        apply_setting_set(HUI_SET_EQ_ON, cur ? 0 : 1);
        return;
      }
      if (row == 1) {
        if (setting_force_disabled(HUI_SET_EQ_PRESET)) return;
        int count = hui_eq_preset_count();
        if (count <= 0) return;
        int32_t cur = hui_setting_get(HUI_SET_EQ_PRESET);
        if (cur < 0) cur = 0;
        int next = ((int)cur + 1) % count;
        apply_setting_set(HUI_SET_EQ_PRESET, next);
        return;
      }
      return;  // sliders handled by drag
    }
    case SM_QUEUE: {
      hui_queue_jump(row);
      refresh_playback();
      return;
    }
    case SM_BT: {
      if (!g_caps.bt) return;
      if (row == 0) {
        bool on = g_services.bt != HUI_LINK_OFF || (hui_setting_get(HUI_SET_BT_ON) > 0);
        hui_bt_enable(on ? 0 : 1);
        if (!setting_force_disabled(HUI_SET_BT_ON)) hui_setting_set(HUI_SET_BT_ON, on ? 0 : 1);
        refresh_services();
        refresh_bt(s);
        return;
      }
      if (row == 1) {
        s.bt_scanning = !s.bt_scanning;
        hui_bt_scan(s.bt_scanning ? 1 : 0);
        refresh_bt(s);
        return;
      }
      int i = row - 2;
      if (i < 0 || i >= s.bt_n) return;
      const hui_bt_device &dv = s.bt_dev[i];
      if (dv.connected) {
        hui_bt_disconnect(dv.addr);
      } else {
        if (!dv.paired) hui_bt_pair(dv.addr);
        hui_bt_connect(dv.addr);
      }
      refresh_services();
      refresh_bt(s);
      return;
    }
    case SM_WIFI: {
      if (!g_caps.wifi) return;
      if (row == 0) {
        int32_t cur = hui_setting_get(HUI_SET_WIFI_ON);
        bool on = cur > 0;
        hui_wifi_enable(on ? 0 : 1);
        if (!setting_force_disabled(HUI_SET_WIFI_ON)) hui_setting_set(HUI_SET_WIFI_ON, on ? 0 : 1);
        refresh_services();
        return;
      }
      if (row == 1) {
        hui_wifi_scan();
        refresh_wifi(s);
        return;
      }
      if (row >= 3) {
        int i = row - 3;
        if (i < 0 || i >= s.wifi_n) return;
        const hui_wifi_net &wn = s.wifi_net[i];
        if (wn.secured && !wn.saved) return;  // no on-screen password entry
        if (!wn.connected) hui_wifi_connect(wn.ssid, "");
        refresh_services();
        refresh_wifi(s);
      }
      return;
    }
    case SM_RESCAN: {
      if (row == 0) {
        if (g_scan.running)
          hui_scan_cancel();
        else
          hui_scan(1);
        hui_get_scan_status(&g_scan);
        return;
      }
      if (row == 1) {
        if (setting_force_disabled(HUI_SET_SCAN_AUTO)) return;
        int32_t cur = hui_setting_get(HUI_SET_SCAN_AUTO);
        apply_setting_set(HUI_SET_SCAN_AUTO, cur ? 0 : 1);
        return;
      }
      return;
    }
    case SM_DIAG: {
      // Row 9 is the LED test action: start (red) -> step green/blue/white -> stop
      // (zero channels + pattern 1). Other Diagnostics rows are read-only info.
      if (row == 9) {
        HaloDiagLedStatus st;
        if (halo_diag_led_status(&st) != 0) return;
        if (!st.active) {
          if (st.last_result < 0) return;
          halo_diag_led_start();
        } else if (st.step >= HALO_DIAG_LED_STEPS - 1) {
          halo_diag_led_stop();
        } else {
          halo_diag_led_step();
        }
        halo_diag_led_status(&g_led);
      }
      return;
    }
    default:
      return;
  }
}

// Settings power confirm sheet geometry (modal card overlays the list).
static const float CONF_X0 = 24.0f, CONF_X1 = 336.0f, CONF_Y0 = 136.0f, CONF_Y1 = 336.0f;
static const float CONF_BTN_Y0 = 252.0f, CONF_BTN_Y1 = 308.0f;
static const float CONF_CANCEL_X0 = 40.0f, CONF_CANCEL_X1 = 172.0f;
static const float CONF_CONFIRM_X0 = 188.0f, CONF_CONFIRM_X1 = 320.0f;

static bool conf_cancel_hit(float x, float y) {
  return x >= CONF_CANCEL_X0 && x < CONF_CANCEL_X1 && y >= CONF_BTN_Y0 && y < CONF_BTN_Y1;
}
static bool conf_confirm_hit(float x, float y) {
  return x >= CONF_CONFIRM_X0 && x < CONF_CONFIRM_X1 && y >= CONF_BTN_Y0 && y < CONF_BTN_Y1;
}

static void settings_confirm_update(Slot &s, int idx) {
  (void)idx;
  HaloFinger &f = halo_finger;
  if (f.pressed && !f.owner) {
    s.pressed_row = -1;
    s.arm_back = false;
    s.arm_status = false;
    s.long_back_fired = false;
    s.arm_confirm = 0;
    if (f.y0 >= 32.0f && f.y0 < 88.0f && f.x0 < 56.0f)
      s.arm_confirm = 2;  // back arrow cancels the sheet
    else if (conf_cancel_hit(f.x0, f.y0))
      s.arm_confirm = 2;
    else if (conf_confirm_hit(f.x0, f.y0) && s.confirm_err_rc == 0)
      s.arm_confirm = 1;
  }
  if (want_long_back(s)) {
    s.confirm_action = CONF_NONE;
    s.confirm_err_rc = 0;
    s.arm_confirm = 0;
    return;
  }
  if (f.released && f.tap && !f.owner) {
    int a = s.arm_confirm;
    if (a == 2) {
      s.confirm_action = CONF_NONE;
      s.confirm_err_rc = 0;
      s.arm_confirm = 0;
    } else if (a == 1) {
      int rc = s.confirm_action == CONF_POWER_OFF ? hui_power_off() : hui_reboot();
      if (rc == HUI_OK) {
        s.confirm_action = CONF_NONE;
        s.confirm_err_rc = 0;
        s.arm_confirm = 0;
      } else {
        s.confirm_err_rc = rc < 0 ? rc : -1;
        if (s.confirm_action == CONF_POWER_OFF)
          s.power_err_rc = s.confirm_err_rc;
        else
          s.reboot_err_rc = s.confirm_err_rc;
        s.arm_confirm = 0;
      }
    }
  }
  if (!f.down || f.dragging || f.owner) {
    if (f.released || f.dragging || !f.down) s.arm_confirm = 0;
  }
}

static void page_update(Slot &s, int idx, float dt) {
  HaloFinger &f = halo_finger;
  if (s.mode == SM_SEARCH) {
    search_update(s, idx, dt);
    return;
  }
  if (s.mode == SM_MENU_SETTINGS && (s.confirm_action != CONF_NONE || s.confirm_anim > 0.0f)) {
    if (s.confirm_action != CONF_NONE) settings_confirm_update(s, idx);
    anim_step(s.confirm_anim, s.confirm_action != CONF_NONE, dt, 0.18f);
    if (s.confirm_action != CONF_NONE || s.confirm_anim > 0.0f) return;
  }
  // Refresh dynamic data sources before computing counts.
  if (s.mode == SM_BT && g_caps.bt) {
    if ((uint32_t)(halo_ms() - s.bt_refresh_ms) >= 500u) refresh_bt(s);
  } else if (s.mode == SM_WIFI && g_caps.wifi) {
    if ((uint32_t)(halo_ms() - s.wifi_refresh_ms) >= 800u) refresh_wifi(s);
  }
  int n = page_row_count(s);
  if (n != s.count) page_list_set_count(s, n, true);

  bool rail_shown = (s.mode == SM_LIBRARY && s.count >= 50);
  bool scrollable = (s.count > 0 && s.count * ROW_H > (HALO_H - CONTENT_Y));

  if (f.pressed && !f.owner) {
    s.pressed_row = -1;
    s.arm_back = false;
    s.arm_status = false;
    s.long_back_fired = false;
    if (f.y0 >= 32.0f && f.y0 < 88.0f && f.x0 < 56.0f) {
      s.arm_back = true;
    } else if (f.y0 < STATUS_H) {
      if (g_has_track) s.arm_status = true;
    } else if (f.y0 >= CONTENT_Y) {
      if (rail_shown && f.x0 >= RAIL_X) {
        if (halo_finger_claim(&s.rail_active)) {
          s.rail_active = true;
          rail_jump(s, f.y0, idx);
        }
      } else if (s.count > 0) {
        int top = (int)lroundf(s.list.scroll);
        int row = (int)floorf((f.y0 - (float)top) / ROW_H);
        if (row >= 0 && row < s.count) {
          int sv = 0, smn = 0, smx = 0, sid = 0;
          bool sdis = false;
          if (slider_row_info(s, row, &sv, &smn, &smx, &sdis, &sid) && sid != -3 && !sdis) {
            if (halo_finger_claim(&s.slider_drag)) {
              s.slider_drag = true;
              s.slider_row = row;
              page_slider_from_x(s, row, f.x0);
            }
          } else {
            RowDesc d;
            page_row_desc(s, row, 0, d);
            if (!d.disabled && d.type != RT_NOTE && d.type != RT_INFO) s.pressed_row = row;
          }
        }
      }
    }
  }

  if (s.rail_active) {
    if (f.down)
      rail_jump(s, f.y, idx);
    else
      s.rail_active = false;
  }

  if (s.slider_drag) {
    if (f.down) {
      float xx = clampf(f.x, MARGIN, MARGIN + CONTENT_W);
      page_slider_from_x(s, s.slider_row, xx);
    } else {
      if (s.brightness_dirty) {
        halo_prefs_put_i32("display/brightness", (g_brightness * 255 + 50) / 100);
        s.brightness_dirty = false;
      }
      s.slider_drag = false;
      s.slider_row = -1;
      s.slider_frac = 0.0f;
    }
  }

  bool take_touch = scrollable && !s.rail_active && !s.slider_drag;
  halo_list_update(s.list, dt, take_touch, false);

  if (want_long_back(s)) {
    halo_nav_back();
    return;
  }

  if (f.released && f.tap && !f.owner) {
    if (s.arm_back) {
      halo_nav_back();
    } else if (s.arm_status) {
      if (g_has_track) open_now_child(idx);
    } else if (s.pressed_row >= 0) {
      page_activate_row(s, idx, s.pressed_row);
    }
  }

  if (!f.down || f.dragging || f.owner) {
    if (f.released || f.dragging || !f.down) {
      s.pressed_row = -1;
      s.arm_back = false;
      s.arm_status = false;
    }
  }
}

static void add_scrollbar(Slot &s) {
  if (s.count <= 0 || s.count * ROW_H <= (HALO_H - CONTENT_Y)) return;
  float progress = halo_list_progress(s.list);
  float visible = halo_list_visible(s.list);
  float track_y0 = 92.0f, track_h = 376.0f;
  float thumb_h = q16(fmaxf(24.0f, track_h * clampf(visible, 0.05f, 1.0f)));
  float thumb_y = q16(track_y0 + (track_h - thumb_h) * clampf(progress, 0.0f, 1.0f) + thumb_h * 0.5f);
  add_rrect(s, 356.0f, track_y0 + track_h * 0.5f, 3.0f, track_h, 1.5f, COL_PRESS, 1.0f);
  add_rrect(s, 356.0f, thumb_y, 3.0f, thumb_h, 1.5f, COL_DIM, 1.0f);
}

static void empty_message(int mode, const char **title, const char **sub) {
  switch (mode) {
    case SM_QUEUE:
      *title = "Queue is empty";
      *sub = "Play a song to fill the queue";
      return;
    case SM_LIBRARY:
      *title = "No songs";
      *sub = "Nothing to show here";
      return;
    default:
      *title = "Nothing here";
      *sub = "";
      return;
  }
}

static bool library_wide_query(const hui_query &q) {
  if (q.search[0] || q.parent != 0) return false;
  return q.kind == HUI_LIB_SONGS || q.kind == HUI_LIB_ALBUMS || q.kind == HUI_LIB_ARTISTS ||
         q.kind == HUI_LIB_ALBUM_ARTISTS || q.kind == HUI_LIB_GENRES || q.kind == HUI_LIB_FOLDERS;
}

static void format_scan_progress(const hui_scan_status *sc, char *out, size_t n) {
  if (sc->failed)
    snprintf(out, n, "%u files, %u tracks, %u failed", (unsigned)sc->files, (unsigned)sc->tracks,
             (unsigned)sc->failed);
  else
    snprintf(out, n, "%u files, %u tracks", (unsigned)sc->files, (unsigned)sc->tracks);
}

// Toast text wrap into at most two lines (the 64-char event text must not overflow).
static void wrap_toast_text(const char *txt, const HaloFont &f, float maxw, char *l1, size_t n1,
                            char *l2, size_t n2) {
  if (n1) l1[0] = 0;
  if (n2) l2[0] = 0;
  if (!txt || !txt[0] || n1 < 2) return;
  char tmp[TOAST_LEN];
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
    if ((float)w <= maxw)
      maxfit = i;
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

static void add_toast(Slot &s, int idx) {
  if (idx != halo_nav_depth()) return;
  if (!g_toast_showing) return;
  if ((int32_t)(halo_ms() - g_toast_until_ms) >= 0) return;
  wrap_toast_text(g_toast_active, inter_18, CONTENT_W - 36.0f, s.toast_line1,
                  sizeof(s.toast_line1), s.toast_line2, sizeof(s.toast_line2));
  if (!s.toast_line1[0]) return;
  HaloItem *bg = add_rrect(s, 180.0f, 442.0f, CONTENT_W, 60.0f, 12.0f, COL_SURF, 1.0f);
  const float fit = CONTENT_W - 32.0f;
  if (s.toast_line2[0]) {
    add_text_top(s, inter_18, s.toast_line1, 32.0f, 419.0f, 0, COL_TEXT, 1.0f, fit, bg);
    add_text_top(s, inter_18, s.toast_line2, 32.0f, 441.0f, 0, COL_TEXT, 1.0f, fit, bg);
  } else {
    add_text_mid(s, inter_18, s.toast_line1, 32.0f, 442.0f, 0, COL_TEXT, 1.0f, fit, bg);
  }
}

static void add_confirm_sheet(Slot &s) {
  const bool power = s.confirm_action == CONF_POWER_OFF;
  const bool failed = s.confirm_err_rc != 0;
  const bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner;
  const int arm = finger_active ? s.arm_confirm : 0;
  const float dy = q16((1.0f - anim_ease(s.confirm_anim)) * 24.0f);

  add_rrect(s, (CONF_X0 + CONF_X1) * 0.5f, (CONF_Y0 + CONF_Y1) * 0.5f + dy, CONF_X1 - CONF_X0,
            CONF_Y1 - CONF_Y0, 12.0f, COL_SURF, 1.0f);
  add_text_mid(s, inter_23_sb, power ? "Switch off?" : "Restart?", 180.0f, 166.0f + dy, 1, COL_TEXT, 1.0f,
               272.0f, nullptr);
  add_text_mid(s, inter_18, power ? "The player will turn off" : "The player will restart", 180.0f,
               202.0f + dy, 1, COL_TEXT2, 1.0f, 272.0f, nullptr);
  if (failed) {
    char err[64];
    snprintf(err, sizeof(err), "%s unavailable (%d)", power ? "Switch off" : "Restart",
             (int)s.confirm_err_rc);
    copy_str(s.empty_detail, sizeof(s.empty_detail), err);
    add_text_mid(s, inter_18, s.empty_detail, 180.0f, 226.0f + dy, 1, COL_TEXT2, 1.0f, 280.0f, nullptr);
  }

  const float cy = (CONF_BTN_Y0 + CONF_BTN_Y1) * 0.5f + dy;
  uint32_t cbg = arm == 2 ? 0x404040 : COL_PRESS;
  HaloItem *cb = add_rrect(s, (CONF_CANCEL_X0 + CONF_CANCEL_X1) * 0.5f, cy,
                           CONF_CANCEL_X1 - CONF_CANCEL_X0, CONF_BTN_Y1 - CONF_BTN_Y0, 12.0f, cbg, 1.0f);
  add_text_mid(s, inter_23, "Cancel", (CONF_CANCEL_X0 + CONF_CANCEL_X1) * 0.5f, cy, 1, COL_TEXT, 1.0f,
               116.0f, cb);

  uint32_t dbg = failed ? COL_PRESS : (arm == 1 ? 0x2F6FA8 : COL_ACCENT);
  HaloItem *db = add_rrect(s, (CONF_CONFIRM_X0 + CONF_CONFIRM_X1) * 0.5f, cy,
                           CONF_CONFIRM_X1 - CONF_CONFIRM_X0, CONF_BTN_Y1 - CONF_BTN_Y0, 12.0f, dbg, 1.0f);
  add_text_mid(s, inter_23, power ? "Switch off" : "Restart", (CONF_CONFIRM_X0 + CONF_CONFIRM_X1) * 0.5f,
               cy, 1, failed ? COL_DIM : COL_TEXT, 1.0f, 116.0f, db);
}

static void page_layout(Slot &s, int idx, const HaloView &v) {
  if (s.mode == SM_SEARCH) {
    search_layout(s, idx, v);
    return;
  }
  int prev = s.used;
  layout_begin(s);
  int n = page_row_count(s);
  if (n != s.count) page_list_set_count(s, n, true);
  bool rail_shown = (s.mode == SM_LIBRARY && s.count >= 50);
  bool scrollable = (s.count > 0 && s.count * ROW_H > (HALO_H - CONTENT_Y));

  if (s.count <= 0) {
    const char *t = "Nothing here", *sub = "";
    const char *detail = nullptr;
    uint32_t tcol = COL_TEXT2;
    s.empty_title[0] = s.empty_sub[0] = s.empty_detail[0] = 0;
    if (s.mode == SM_LIBRARY) {
      if (!s.list_open || !s.handle) {
        copy_str(s.empty_title, HUI_TEXT, "Library unavailable");
        copy_str(s.empty_sub, HUI_TEXT, "Could not open list");
        t = s.empty_title;
        sub = s.empty_sub;
        tcol = COL_TEXT;
      } else if (!s.list_answered) {
        t = "Loading...";
        sub = "Reading library";
        tcol = COL_TEXT;
      } else if (s.list_error < 0) {
        copy_str(s.empty_title, HUI_TEXT, "Library unavailable");
        snprintf(s.empty_sub, HUI_TEXT, "Error %d", (int)s.list_error);
        t = s.empty_title;
        sub = s.empty_sub;
        tcol = COL_TEXT;
      } else if (g_scan.running) {
        t = "Scanning...";
        format_scan_progress(&g_scan, s.empty_sub, HUI_TEXT);
        sub = s.empty_sub;
        if (g_scan.folder[0]) {
          copy_str(s.empty_detail, HUI_TEXT, g_scan.folder);
          detail = s.empty_detail;
        }
        tcol = COL_TEXT;
      } else if (library_wide_query(s.query)) {
        t = "Library is empty";
        sub = "Insert a card or start a scan";
        tcol = COL_TEXT;
      } else {
        empty_message(s.mode, &t, &sub);
      }
    } else if (s.mode == SM_QUEUE && g_pb.state == HUI_ENG_LOADING) {
      t = "Loading...";
      sub = "Preparing queue";
      tcol = COL_TEXT;
    } else {
      empty_message(s.mode, &t, &sub);
    }
    if (detail && detail[0]) {
      add_text_mid(s, inter_23, t, 180.0f, 204.0f, 1, tcol, 1.0f, CONTENT_W, nullptr);
      add_text_mid(s, inter_18, sub, 180.0f, 240.0f, 1, COL_TEXT2, 1.0f, CONTENT_W, nullptr);
      add_text_mid(s, inter_18, detail, 180.0f, 270.0f, 1, COL_DIM, 1.0f, CONTENT_W, nullptr);
    } else {
      add_text_mid(s, inter_23, t, 180.0f, 228.0f, 1, tcol, 1.0f, CONTENT_W, nullptr);
      if (sub[0]) add_text_mid(s, inter_18, sub, 180.0f, 262.0f, 1, COL_DIM, 1.0f, CONTENT_W, nullptr);
    }
  } else {
    int top = (int)lroundf(s.list.scroll);
    int first = (int)floorf((CONTENT_Y - (float)top) / ROW_H);
    if (first < 0) first = 0;
    bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner &&
                         !s.slider_drag && !s.rail_active;
    int slotrow = 0;
    for (int i = first; i < s.count && slotrow < MAX_VISIBLE; i++) {
      int ry = top + i * (int)ROW_H;
      if (ry >= HALO_H) break;
      if (ry + (int)ROW_H <= (int)CONTENT_Y) continue;
      RowDesc d;
      page_row_desc(s, i, slotrow, d);
      bool pressed = finger_active && s.pressed_row == i;
      build_row_items(s, d, ry, i, pressed, rail_shown);
      slotrow++;
    }
  }

  // Black shield over status + header so scrolled rows never draw under chrome.
  add_rrect(s, 180.0f, CONTENT_Y * 0.5f, 360.0f, CONTENT_Y, 0.0f, COL_BG, 1.0f);
  add_status_bar(s);
  add_header(s, s.title, true);

  if (scrollable && !rail_shown) add_scrollbar(s);

  if (rail_shown) {
    // Right 36 px drag strip: subtle ticks to show it is draggable.
    add_rrect(s, 354.0f, 280.0f, 2.0f, 300.0f, 1.0f, COL_PRESS, 0.6f);
  }
  if (s.rail_active) {
    add_rrect(s, 180.0f, 256.0f, 112.0f, 112.0f, 16.0f, COL_SURF, 1.0f);
    s.rail_buf[0] = s.rail_char;
    s.rail_buf[1] = 0;
    add_text_mid(s, inter_64, s.rail_buf, 180.0f, 258.0f, 1, COL_ACCENT, 1.0f, 0.0f, nullptr);
  }
  if (s.mode == SM_MENU_SETTINGS && (s.confirm_action != CONF_NONE || s.confirm_anim > 0.0f))
    add_confirm_sheet(s);
  add_toast(s, idx);

  layout_commit(s, prev, v);
}

// ---------------------------------------------------------------------------
// Search keyboard page
// ---------------------------------------------------------------------------
static const char *const kKeyLabels[30] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L",
    "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X",
    "Y", "Z", "SPC", "DEL", "CLR", "GO",
};

// Keyboard geometry: content grid x 16..344 (328 px), keys 52 x 54 px with
// 3.2 px horizontal gaps and 60 px row pitch, top y 162, bottom edge 456
// (24 px bottom margin). All hit boxes stay inside the design margins.
static const float KEY_X0 = 16.0f;
static const float KEY_W = 52.0f;
static const float KEY_PITCH_X = 55.2f;  // (328 - 6*52) / 5
static const float KEY_TOP = 162.0f;
static const float KEY_H = 54.0f;
static const float KEY_PITCH_Y = 60.0f;

static void search_key_activate(Slot &s, int idx, int key) {
  size_t len = strlen(s.search);
  if (key >= 0 && key < 26) {
    if (len < sizeof(s.search) - 1) {
      s.search[len] = (char)('a' + key);
      s.search[len + 1] = 0;
    }
  } else if (key == 26) {
    if (len < sizeof(s.search) - 1) {
      s.search[len] = ' ';
      s.search[len + 1] = 0;
    }
  } else if (key == 27) {
    if (len > 0) s.search[len - 1] = 0;
  } else if (key == 28) {
    s.search[0] = 0;
  } else if (key == 29) {
    open_library_child(idx, HUI_LIB_SONGS, HUI_LIB_SONGS, 0, s.search, "Search Results");
  }
}

static void search_update(Slot &s, int idx, float dt) {
  (void)dt;
  HaloFinger &f = halo_finger;
  if (f.pressed && !f.owner) {
    s.pressed_row = -1;
    s.arm_back = false;
    s.arm_status = false;
    s.long_back_fired = false;
    if (f.y0 >= 32.0f && f.y0 < 88.0f && f.x0 < 56.0f) {
      s.arm_back = true;
    } else if (f.y0 < STATUS_H) {
      if (g_has_track) s.arm_status = true;
    } else if (f.x0 >= KEY_X0 && f.x0 < KEY_X0 + CONTENT_W && f.y0 >= KEY_TOP &&
               f.y0 < KEY_TOP + KEY_PITCH_Y * 5.0f) {
      int col = (int)((f.x0 - KEY_X0) / KEY_PITCH_X);
      int row = (int)((f.y0 - KEY_TOP) / KEY_PITCH_Y);
      if (col >= 0 && col < 6 && row >= 0 && row < 5) s.pressed_row = row * 6 + col;
    }
  }
  if (want_long_back(s)) {
    halo_nav_back();
    return;
  }
  if (f.released && f.tap && !f.owner) {
    if (s.arm_back) {
      halo_nav_back();
    } else if (s.arm_status) {
      if (g_has_track) open_now_child(idx);
    } else if (s.pressed_row >= 0) {
      search_key_activate(s, idx, s.pressed_row);
    }
  }
  if (!f.down || f.dragging || f.owner) {
    if (f.released || f.dragging || !f.down) {
      s.pressed_row = -1;
      s.arm_back = false;
      s.arm_status = false;
    }
  }
}

static void search_layout(Slot &s, int idx, const HaloView &v) {
  (void)idx;
  int prev = s.used;
  layout_begin(s);

  HaloItem *field = add_rrect(s, 180.0f, 124.0f, CONTENT_W, 52.0f, 12.0f, COL_SURF, 1.0f);
  if (s.search[0]) {
    add_text_mid(s, inter_23, s.search, 28.0f, 124.0f, 0, COL_TEXT, 1.0f, 290.0f, field);
    int w = halo_text_width(inter_23, s.search, 0);
    float cx = 28.0f + (float)w + 2.0f;
    if (cx > 334.0f) cx = 334.0f;
    add_rrect(s, cx, 124.0f, 2.0f, 26.0f, 1.0f, COL_ACCENT, 1.0f);
  } else {
    add_text_mid(s, inter_23, "Search songs", 28.0f, 124.0f, 0, COL_DIM, 1.0f, 290.0f, field);
  }

  bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner;
  for (int row = 0; row < 5; row++) {
    for (int col = 0; col < 6; col++) {
      int key = row * 6 + col;
      float cx = KEY_X0 + KEY_W * 0.5f + col * KEY_PITCH_X;
      float cy = KEY_TOP + KEY_H * 0.5f + row * KEY_PITCH_Y;
      bool pressed = finger_active && s.pressed_row == key;
      bool go = (key == 29);
      uint32_t bgcol = go ? (pressed ? 0x2F6FA8 : COL_ACCENT) : (pressed ? COL_PRESS : COL_SURF);
      HaloItem *bg = add_rrect(s, cx, cy, KEY_W, KEY_H, 8.0f, bgcol, 1.0f);
      uint32_t tcol = go ? 0xFFFFFF : COL_TEXT;
      if (key >= 26 && key < 29) {
        add_text_mid(s, inter_18, kKeyLabels[key], cx, cy, 1, tcol, 1.0f, 48.0f, bg);
      } else {
        add_text_mid(s, inter_23, kKeyLabels[key], cx, cy, 1, tcol, 1.0f, 48.0f, bg);
      }
    }
  }

  add_status_bar(s);
  add_header(s, "Search", true);
  add_toast(s, idx);
  layout_commit(s, prev, v);
}

// ---------------------------------------------------------------------------
// Now Playing screen
// ---------------------------------------------------------------------------
static bool in_rect(float x, float y, float x0, float y0, float x1, float y1) {
  return x >= x0 && x < x1 && y >= y0 && y < y1;
}

static bool np_back_hit(float x, float y) {
  return x >= 0.0f && x < 56.0f && y >= 32.0f && y < 88.0f;
}

static int np_transport_hit(float x, float y) {
  if (in_rect(x, y, 180.0f - 40.0f, 438.0f - 40.0f, 180.0f + 40.0f, 438.0f + 40.0f)) return 2;
  if (in_rect(x, y, 84.0f - 36.0f, 438.0f - 36.0f, 84.0f + 36.0f, 438.0f + 36.0f)) return 1;
  if (in_rect(x, y, 276.0f - 36.0f, 438.0f - 36.0f, 276.0f + 36.0f, 438.0f + 36.0f)) return 3;
  return 0;
}

// Now Playing geometry: cover sheet ends at the cover bottom (y 88..290) above the
// title row (y 294..329) and artist (y 331..354), so neither is half-cut; progress
// hit band y 350..390 and transport y 396..478 stay uncovered/tappable. Lyrics panel
// is y 88..408 (leaves transport alone).
static const float SHEET_X0 = 16.0f, SHEET_X1 = 344.0f, SHEET_Y0 = 88.0f, SHEET_Y1 = 290.0f;
// Four 64 px buttons, 82 px apart (18 px gaps), 16 px sheet margins.
static const float SHEET_BTN_CX[4] = {57.0f, 139.0f, 221.0f, 303.0f};
static const float SHEET_BTN_CY = 132.0f;
static const float SHEET_LABEL_CY = 174.0f;
static const float SHEET_BTN_HALF_W = 32.0f;
static const float SHEET_BTN_HIT_Y0 = 104.0f, SHEET_BTN_HIT_Y1 = 192.0f;
static const float SHEET_DIV_Y = 200.0f;
static const float SHEET_VOL_HIT_Y0 = 200.0f;
static const float NP_VOL_LABEL_TOP = 210.0f;
static const float NP_VOL_X0 = 68.0f, NP_VOL_X1 = 328.0f, NP_VOL_CY = 258.0f;
static const float NP_QUEUE_CX = 332.0f, NP_QUEUE_CY = 60.0f;
static const float LYR_X0 = 16.0f, LYR_X1 = 344.0f, LYR_Y0 = 88.0f, LYR_Y1 = 408.0f;

static bool np_progress_hit(float x, float y) {
  return y >= 350.0f && y < 390.0f && x >= 4.0f && x < 356.0f;
}

static bool np_queue_hit(float x, float y) {
  return x >= 304.0f && x < 360.0f && y >= 32.0f && y < 88.0f;
}

static int np_sheet_btn_hit(float x, float y) {
  if (y < SHEET_BTN_HIT_Y0 || y >= SHEET_BTN_HIT_Y1) return 0;
  for (int i = 0; i < 4; i++)
    if (x >= SHEET_BTN_CX[i] - SHEET_BTN_HALF_W && x < SHEET_BTN_CX[i] + SHEET_BTN_HALF_W) return i + 1;
  return 0;
}

static bool np_vol_hit(float x, float y) {
  return x >= SHEET_X0 && x < SHEET_X1 && y >= SHEET_VOL_HIT_Y0 && y < SHEET_Y1;
}

static void np_vol_from_x(Slot &s, float x) {
  if (g_pb.volume_fixed) return;
  float frac = clampf((x - NP_VOL_X0) / (NP_VOL_X1 - NP_VOL_X0), 0.0f, 1.0f);
  frac = fminf(frac, max_volume_frac());
  s.np_vol_frac = frac;
  int pct = (int)lroundf(frac * 100.0f);
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  if (pct != (int)g_pb.volume) {
    hui_set_volume(pct);
    refresh_playback();
  }
  s.strip_until = halo_ms() + 4000;
}

static void lyrics_capture(int count) {
  if (count > LYR_MAX) count = LYR_MAX;
  int stored = 0;
  for (int i = 0; i < count; i++) {
    int64_t ms = -1;
    char text[LYR_LINE];
    text[0] = 0;
    if (hui_lyrics_line(i, &ms, text, sizeof(text)) != HUI_OK) break;
    g_lyrics_ms[i] = ms;
    copy_str(g_lyrics_text[i], sizeof(g_lyrics_text[i]), text);
    stored++;
  }
  g_lyrics_count = stored;
  g_lyrics_state = stored > 0 ? LYR_READY : LYR_UNAVAILABLE;
}

static void lyrics_start_for_track(void) {
  g_lyrics_track = g_track_id;
  g_lyrics_count = 0;
  if (!g_has_track || !g_track_id) {
    g_lyrics_state = LYR_WAIT_TRACK;
    return;
  }
  if (!g_tr.has_lyrics) {
    g_lyrics_state = LYR_NO_LYRICS;
    return;
  }
  g_lyrics_state = LYR_LOADING;
  int rc = hui_lyrics_load(g_track_id);
  if (rc < 0) g_lyrics_state = LYR_UNAVAILABLE;
}

static int lyrics_current_line(int count, int64_t pos_ms) {
  bool any_timed = false;
  int cur = -1;
  for (int i = 0; i < count; i++) {
    if (g_lyrics_ms[i] < 0) continue;
    any_timed = true;
    if (g_lyrics_ms[i] <= pos_ms) cur = i;
  }
  if (!any_timed) return -1;
  if (cur < 0) cur = 0;  // before the first timed line: highlight the first line
  return cur;
}

static void np_sheet_button(Slot &s, int b) {
  switch (b) {
    case 1: {  // shuffle
      int on = g_pb.shuffle ? 0 : 1;
      hui_set_shuffle(on);
      hui_setting_set(HUI_SET_SHUFFLE, on);
      refresh_playback();
      break;
    }
    case 2: {  // repeat off -> all -> one
      hui_repeat r = (hui_repeat)(((int)g_pb.repeat + 1) % 3);
      hui_set_repeat(r);
      hui_setting_set(HUI_SET_REPEAT, (int)r);
      refresh_playback();
      break;
    }
    case 3: {  // favourite / heart
      if (!g_has_track || !g_track_id) break;
      hui_track t;
      if (hui_get_track(g_track_id, &t) == HUI_OK) {
        hui_set_favorite(g_track_id, t.favorite ? 0 : 1);
        refresh_current_track();
      }
      break;
    }
    case 4: {  // lyrics panel
      s.strip_open = false;
      s.strip_anim = 0.0f;
      s.np_lyrics = true;
      s.np_vol_drag = false;
      s.arm_sheet = 0;
      s.arm_btn = 0;
      lyrics_start_for_track();
      break;
    }
    default:
      break;
  }
}

static void np_do_back(Slot &s) {
  if (s.np_lyrics)
    s.np_lyrics = false;
  else if (s.queue_panel)
    s.queue_panel = false;
  else
    halo_nav_back();
}

static void np_update(Slot &s, int idx, float dt) {
  (void)idx;
  (void)dt;
  HaloFinger &f = halo_finger;
  bool has = g_has_track;
  if (s.np_lyrics &&
      (g_track_id != g_lyrics_track ||
       (g_lyrics_state == LYR_WAIT_TRACK && g_has_track && g_track_id &&
        g_lyrics_track == g_track_id)))
    lyrics_start_for_track();
  if (!has) {
    s.strip_open = false;
    s.strip_anim = 0.0f;
    s.np_lyrics = false;
    s.queue_panel = false;
    s.np_vol_drag = false;
    s.np_vol_show = -1.0f;
  }
  if (s.strip_open && !s.np_vol_drag && !f.down && (int32_t)(halo_ms() - s.strip_until) >= 0)
    s.strip_open = false;

  if (f.pressed && !f.owner) {
    s.pressed_row = -1;
    s.arm_back = false;
    s.arm_status = false;
    s.arm_btn = 0;
    s.arm_queue = false;
    s.arm_sheet = 0;
    s.long_back_fired = false;
    if (np_back_hit(f.x0, f.y0)) {
      s.arm_back = true;
    } else if (f.y0 < STATUS_H) {
      if (has) s.arm_status = true;
    } else if (s.queue_panel) {
      if (g_pb.index >= 0 && f.y0 >= CONTENT_Y && f.y0 < CONTENT_Y + 6.0f * ROW_H) {
        int r = (int)((f.y0 - CONTENT_Y) / ROW_H);
        if (g_pb.index + r < g_pb.count) s.pressed_row = r;
      }
    } else if (s.np_lyrics) {
      // Back arrow / long press close the lyrics panel; taps inside the panel do nothing.
    } else if (has) {
      if (np_queue_hit(f.x0, f.y0)) {
        s.arm_queue = true;  // header "Up Next" button, works with or without the sheet
      } else if (s.strip_open) {
        if (in_rect(f.x0, f.y0, SHEET_X0, SHEET_Y0, SHEET_X1, SHEET_Y1)) {
          int b = np_sheet_btn_hit(f.x0, f.y0);
          if (b) {
            s.arm_sheet = b;
            s.strip_until = halo_ms() + 4000;
          } else if (np_vol_hit(f.x0, f.y0)) {
            if (!g_pb.volume_fixed && halo_finger_claim(&s.np_vol_drag)) {
              s.np_vol_drag = true;
              s.arm_sheet = 6;
              np_vol_from_x(s, f.x0);
            } else {
              s.arm_sheet = 6;
            }
          }
        } else if (np_progress_hit(f.x0, f.y0)) {
          // Progress bar stays directly draggable even with the sheet open; close the
          // sheet and scrub (no conflict with cover tap/transport/header hit boxes).
          if (halo_finger_claim(&s.np_scrub)) {
            s.strip_open = false;
            s.np_scrub = true;
            s.np_scrub_base = (float)g_pb.position_ms;
            s.np_scrub_fine = false;
            float dur = g_pb.duration_ms > 0 ? (float)g_pb.duration_ms : (float)g_tr.duration_ms;
            float frac = clampf((f.x0 - MARGIN) / CONTENT_W, 0.0f, 1.0f);
            s.np_scrub_ms = frac * dur;
          }
        } else {
          s.arm_sheet = 7;  // tap outside the sheet closes it, no underlying action
        }
      } else if (in_rect(f.x0, f.y0, 80.0f, 90.0f, 280.0f, 290.0f)) {
        s.arm_btn = 4;  // cover tap opens the control sheet
      } else if (np_progress_hit(f.x0, f.y0)) {
        if (halo_finger_claim(&s.np_scrub)) {
          s.np_scrub = true;
          s.np_scrub_base = (float)g_pb.position_ms;
          s.np_scrub_fine = false;
          float dur = g_pb.duration_ms > 0 ? (float)g_pb.duration_ms : (float)g_tr.duration_ms;
          float frac = clampf((f.x0 - MARGIN) / CONTENT_W, 0.0f, 1.0f);
          s.np_scrub_ms = frac * dur;
        }
      } else if (f.y0 >= 396.0f) {
        s.arm_btn = np_transport_hit(f.x0, f.y0);
      }
    } else {
      if (in_rect(f.x0, f.y0, 140.0f, 240.0f, 220.0f, 320.0f)) s.arm_btn = 2;
    }
  }

  if (s.np_scrub) {
    float dur = g_pb.duration_ms > 0 ? (float)g_pb.duration_ms : (float)g_tr.duration_ms;
    if (f.down && has) {
      const float coarse = clampf((f.x - MARGIN) / CONTENT_W, 0.0f, 1.0f);
      if (!s.np_scrub_fine && f.y - f.y0 > 40.0f) {
        s.np_scrub_fine = true;
        // Anchor fine mode at the current coarse target so entering it never jumps.
        s.np_scrub_base = (dur > 0.0f ? coarse * dur : 0.0f) -
                          ((f.x - f.x0) / CONTENT_W) * 0.25f * dur;
      }
      if (s.np_scrub_fine) {
        float base = s.np_scrub_base / (dur > 0 ? dur : 1.0f);
        float frac = clampf(base + ((f.x - f.x0) / CONTENT_W) * 0.25f, 0.0f, 1.0f);
        s.np_scrub_ms = frac * dur;
      } else {
        s.np_scrub_ms = coarse * dur;
      }
      s.np_scrub_ms = clampf(s.np_scrub_ms, 0.0f, dur);
    } else {
      if (has) {
        hui_seek((int64_t)lroundf(s.np_scrub_ms));
        g_np_time = 0.0f;
        refresh_playback();
      }
      s.np_scrub = false;
    }
  }

  if (s.np_vol_drag) {
    if (f.down && has) {
      np_vol_from_x(s, f.x);
    } else {
      s.np_vol_drag = false;
    }
  }
  if (has) {
    if (s.np_vol_drag) {
      s.np_vol_show = clampf(s.np_vol_frac, 0.0f, 1.0f);
    } else {
      const float target = clampf((float)g_pb.volume / 100.0f, 0.0f, 1.0f);
      if (s.np_vol_show < 0.0f) {
        s.np_vol_show = target;
      } else {
        const float step = dt > 0.0f ? dt / 0.08f : 1.0f;
        if (fabsf(s.np_vol_show - target) <= step)
          s.np_vol_show = target;
        else
          s.np_vol_show += target > s.np_vol_show ? step : -step;
      }
    }
  }

  if (f.released && f.tap && !f.owner) {
    if (s.arm_back) {
      np_do_back(s);
    } else if (s.arm_queue) {
      s.queue_panel = true;
      s.strip_open = false;
      s.strip_anim = 0.0f;
      s.np_lyrics = false;
      s.np_vol_drag = false;
      s.arm_sheet = 0;
      s.arm_btn = 0;
    } else if (s.queue_panel) {
      if (s.pressed_row >= 0 && g_pb.index >= 0) {
        int qi = g_pb.index + s.pressed_row;
        if (qi < g_pb.count) {
          hui_queue_jump(qi);
          refresh_playback();
          s.queue_panel = false;
        }
      }
    } else if (s.arm_sheet) {
      int a = s.arm_sheet;
      if (a == 7) {
        s.strip_open = false;
      } else if (a >= 1 && a <= 4) {
        np_sheet_button(s, a);
        if (s.strip_open) s.strip_until = halo_ms() + 4000;
      }
      // a == 6: volume handled on press/drag
    } else if (s.arm_btn == 1) {
      hui_prev();
      g_np_time = 0.0f;
      refresh_playback();
    } else if (s.arm_btn == 2) {
      if (has)
        hui_toggle();
      else
        hui_play();
      refresh_playback();
    } else if (s.arm_btn == 3) {
      hui_next();
      g_np_time = 0.0f;
      refresh_playback();
    } else if (s.arm_btn == 4) {
      s.strip_until = halo_ms() + 4000;
      if (s.strip_open) {
        s.strip_open = false;
      } else {
        s.strip_open = true;
        s.arm_sheet = 0;
        s.arm_btn = 0;
      }
    }
  }

  if (want_long_back(s)) {
    np_do_back(s);
    return;
  }

  if (!f.down || f.dragging ||
      (f.owner && f.owner != &s.np_scrub && f.owner != &s.np_vol_drag)) {
    if (f.released || f.dragging || !f.down) {
      s.arm_btn = 0;
      s.arm_back = false;
      s.arm_queue = false;
      s.pressed_row = -1;
      s.arm_status = false;
      s.arm_sheet = 0;
    }
  }
  anim_step(s.strip_anim, s.strip_open, dt, 0.18f);
}

static void np_layout_queue(Slot &s, const HaloView &v, int idx) {
  int prev = s.used;
  layout_begin(s);
  int start = g_pb.index >= 0 ? g_pb.index : 0;
  bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner;
  int shown = 0;
  for (int r = 0; r < 6; r++) {
    int qi = start + r;
    if (qi < 0 || qi >= g_pb.count) break;
    hui_row qr;
    if (hui_queue_rows(qi, 1, &qr) != 1) break;
    char *tt = s.row_title[shown];
    char *ss = s.row_sub[shown];
    copy_str(tt, HUI_TEXT, qr.title);
    copy_str(ss, HUI_TEXT, qr.subtitle);
    int ry = (int)CONTENT_Y + r * (int)ROW_H;
    bool pressed = finger_active && s.pressed_row == r;
    HaloItem *bg = pressed ? add_rrect(s, 180.0f, ry + 32.0f, 360.0f, ROW_H, 0.0f, COL_PRESS, 1.0f) : nullptr;
    bool cur = qi == g_pb.index;
    add_text_top(s, inter_23, tt, MARGIN, ry + 7.0f, 0, cur ? COL_ACCENT : COL_TEXT, 1.0f, CONTENT_W - 20.0f, bg);
    add_text_top(s, inter_18, ss, MARGIN, ry + 35.0f, 0, COL_TEXT2, 1.0f, CONTENT_W - 20.0f, bg);
    if (cur) add_mask_c(s, ic_play_24, 334.0f, ry + 32.0f, 14.0f, COL_ACCENT, 1.0f, bg);
    shown++;
  }
  if (shown == 0) {
    bool loading = g_pb.count > 0 || g_pb.state == HUI_ENG_LOADING;
    add_text_mid(s, inter_23, loading ? "Loading..." : "Queue is empty", 180.0f, 220.0f, 1,
                 loading ? COL_TEXT : COL_TEXT2, 1.0f, 300.0f, nullptr);
    if (loading)
      add_text_mid(s, inter_18, "Preparing queue", 180.0f, 252.0f, 1, COL_DIM, 1.0f, 300.0f, nullptr);
  }
  add_rrect(s, 180.0f, CONTENT_Y * 0.5f, 360.0f, CONTENT_Y, 0.0f, COL_BG, 1.0f);
  add_status_bar(s, false);
  add_header(s, "Up Next", true);
  add_toast(s, idx);
  layout_commit(s, prev, v);
}

static void np_layout_lyrics(Slot &s, const HaloView &v, int idx) {
  int prev = s.used;
  layout_begin(s);
  add_status_bar(s, false);
  add_header(s, "Lyrics", true);
  add_rrect(s, 180.0f, (LYR_Y0 + LYR_Y1) * 0.5f, LYR_X1 - LYR_X0, LYR_Y1 - LYR_Y0, 12.0f, COL_SURF, 1.0f);
  if (g_lyrics_state == LYR_READY) {
    int cur = lyrics_current_line(g_lyrics_count, g_pb.position_ms);
    const int visible = 8;
    int first = 0;
    if (cur >= 0) {
      first = cur - 2;
      if (first < 0) first = 0;
      if (first > g_lyrics_count - visible) first = g_lyrics_count - visible;
    }
    if (first < 0) first = 0;
    for (int i = 0; i < visible && first + i < g_lyrics_count; i++) {
      int idx = first + i;
      bool is_cur = idx == cur;
      float top = 142.0f + (float)i * 32.0f;
      add_text_top(s, inter_18, g_lyrics_text[idx], 32.0f, top, 0, is_cur ? COL_ACCENT : COL_TEXT, 1.0f,
                   296.0f, nullptr);
    }
  } else if (g_lyrics_state == LYR_LOADING || g_lyrics_state == LYR_WAIT_TRACK) {
    add_text_mid(s, inter_23, "Loading lyrics...", 180.0f, 240.0f, 1, COL_TEXT2, 1.0f, 300.0f, nullptr);
  } else if (g_lyrics_state == LYR_NO_LYRICS) {
    add_text_mid(s, inter_23, "No lyrics for this track", 180.0f, 232.0f, 1, COL_TEXT2, 1.0f, 300.0f, nullptr);
    add_text_mid(s, inter_18, "This track has no lyrics", 180.0f, 264.0f, 1, COL_DIM, 1.0f, 300.0f, nullptr);
  } else {
    add_text_mid(s, inter_23, "Lyrics unavailable", 180.0f, 240.0f, 1, COL_TEXT2, 1.0f, 300.0f, nullptr);
  }
  add_toast(s, idx);
  layout_commit(s, prev, v);
}

static void np_layout_sheet(Slot &s, bool finger_active) {
  int arm_sheet = finger_active ? s.arm_sheet : 0;
  const float dy = q16((1.0f - anim_ease(s.strip_anim)) * 24.0f);
  add_rrect(s, (SHEET_X0 + SHEET_X1) * 0.5f, (SHEET_Y0 + SHEET_Y1) * 0.5f + dy,
            SHEET_X1 - SHEET_X0, SHEET_Y1 - SHEET_Y0, 12.0f, COL_SURF, 1.0f);

  static const char *const labels[4] = {"Shuffle", "Repeat", "Heart", "Lyrics"};
  const HaloMask *icons[4] = {&ic_shuffle, &ic_repeat, &ic_heart, &ic_list};
  for (int i = 0; i < 4; i++) {
    float cx = SHEET_BTN_CX[i];
    if (arm_sheet == i + 1) add_circle(s, cx, SHEET_BTN_CY + dy, 26.0f, COL_PRESS, 1.0f);
    uint32_t col = COL_TEXT;
    if (i == 0) col = g_pb.shuffle ? COL_ACCENT : COL_TEXT;
    if (i == 1) col = g_pb.repeat != HUI_REPEAT_OFF ? COL_ACCENT : COL_TEXT;
    if (i == 2) col = g_tr.favorite ? COL_ACCENT : COL_TEXT;
    if (i == 3) col = g_has_track && g_tr.has_lyrics ? COL_TEXT : COL_DIM;
    add_mask_c(s, *icons[i], cx, SHEET_BTN_CY + dy, 30.0f, col, 1.0f, nullptr);
    if (i == 1 && g_pb.repeat == HUI_REPEAT_ONE)
      add_text_mid(s, inter_18, "1", cx + 19.0f, SHEET_BTN_CY + 8.0f + dy, 1, COL_ACCENT, 1.0f, 20.0f, nullptr);
    add_text_mid(s, inter_18, labels[i], cx, SHEET_LABEL_CY + dy, 1, COL_TEXT2, 1.0f, 72.0f, nullptr);
  }
  add_rrect(s, 180.0f, SHEET_DIV_Y + dy, 296.0f, 1.0f, 0.0f, COL_PRESS, 1.0f);

  bool vfixed = g_pb.volume_fixed != 0;
  add_text_top(s, inter_18, "Volume", 32.0f, NP_VOL_LABEL_TOP + dy, 0, vfixed ? COL_DIM : COL_TEXT2, 1.0f, 120.0f,
               nullptr);
  if (vfixed) {
    copy_str(s.row_val[0], 32, "Fixed");
  } else {
    snprintf(s.row_val[0], 32, "%d%%", (int)g_pb.volume);
  }
  add_text_top(s, inter_18, s.row_val[0], 328.0f, NP_VOL_LABEL_TOP + dy, 2, vfixed ? COL_DIM : COL_TEXT, 1.0f,
               100.0f, nullptr);

  uint32_t vol_col = vfixed ? COL_DIM : COL_TEXT2;
  const HaloMask *vicon = (g_pb.volume == 0 || vfixed) ? &ic_volume_off
                          : (g_pb.volume < 50)          ? &ic_volume_low
                                                        : &ic_volume;
  add_mask_c(s, *vicon, 36.0f, NP_VOL_CY + dy, 30.0f, vol_col, 1.0f, nullptr);

  float frac = s.np_vol_show >= 0.0f ? clampf(s.np_vol_show, 0.0f, 1.0f)
                                     : clampf((float)g_pb.volume / 100.0f, 0.0f, 1.0f);
  if (s.np_vol_drag && !vfixed) frac = clampf(s.np_vol_frac, 0.0f, 1.0f);
  float xpos = q16(NP_VOL_X0 + frac * (NP_VOL_X1 - NP_VOL_X0));
  add_rrect(s, (NP_VOL_X0 + NP_VOL_X1) * 0.5f, NP_VOL_CY + dy, NP_VOL_X1 - NP_VOL_X0, 8.0f, 4.0f, COL_PRESS,
            1.0f);
  float fill = xpos - NP_VOL_X0;
  if (fill >= 8.0f)
    add_rrect(s, NP_VOL_X0 + fill * 0.5f, NP_VOL_CY + dy, fill, 8.0f, 4.0f, vfixed ? COL_DIM : COL_ACCENT,
              1.0f);
  add_circle(s, xpos, NP_VOL_CY + dy, 9.0f, vfixed ? COL_DIM : COL_TEXT, 1.0f);
}

static void np_layout(Slot &s, int idx, const HaloView &v) {
  (void)idx;
  if (s.queue_panel) {
    np_layout_queue(s, v, idx);
    return;
  }
  if (s.np_lyrics) {
    np_layout_lyrics(s, v, idx);
    return;
  }
  int prev = s.used;
  layout_begin(s);
  bool has = g_has_track;
  bool playing = g_pb.state == HUI_ENG_PLAYING;
  bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner;

  // Header row: back arrow has its own 56 px space above the cover (no overlap);
  // the right 56 px holds the "Up Next" queue button when a track is loaded.
  // The status bar hides the repeated song title on Now Playing.
  add_status_bar(s, false);
  add_header(s, "Now Playing", true);
  if (has) {
    if (finger_active && s.arm_queue)
      add_circle(s, NP_QUEUE_CX, NP_QUEUE_CY, 20.0f, COL_PRESS, 1.0f);
    add_mask_c(s, ic_more_24, NP_QUEUE_CX, NP_QUEUE_CY, 24.0f, COL_TEXT, 1.0f, nullptr);
  }

  if (!has) {
    bool loading = g_pb.state == HUI_ENG_LOADING || g_track_id != 0;
    add_text_mid(s, inter_23, loading ? "Loading..." : "Nothing playing", 180.0f, 190.0f, 1,
                 loading ? COL_TEXT : COL_TEXT2, 1.0f, 300.0f, nullptr);
    add_text_mid(s, inter_18, loading ? "Opening track" : "Tap play to start", 180.0f, 222.0f, 1, COL_DIM,
                 1.0f, 300.0f, nullptr);
    int arm = finger_active ? s.arm_btn : 0;
    if (arm == 2) add_circle(s, 180.0f, 280.0f, 40.0f, COL_PRESS, 1.0f);
    add_circle(s, 180.0f, 280.0f, 36.0f, COL_SURF, 1.0f);
    add_mask_c(s, ic_play_40, 180.0f, 280.0f, 0.0f, COL_ACCENT, 1.0f, nullptr);
    add_toast(s, idx);
    layout_commit(s, prev, v);
    return;
  }

  float dur = g_pb.duration_ms > 0 ? (float)g_pb.duration_ms : (float)g_tr.duration_ms;
  float pos = s.np_scrub ? s.np_scrub_ms : (float)g_pb.position_ms;
  pos = clampf(pos, 0.0f, dur > 0 ? dur : 0.0f);

  // Art tile: 200 x 200 centred at (180, 190), y 90..290 (below the header row).
  // Real 240 px RGB565 cover scaled to 200 px with the rounded 12 px alpha mask;
  // while absent/loading keep the surface tile and note mark.
  add_rrect(s, 180.0f, 190.0f, 200.0f, 200.0f, 12.0f, COL_SURF, 1.0f);
  const HaloImage *cover = cover_image240(g_tr.art);
  if (cover) {
    add_image_c(s, cover, 180.0f, 190.0f, 200.0f, 1.0f, g_tr.art);
  } else {
    add_circle(s, 170.0f, 220.0f, 16.0f, COL_ACCENT, 1.0f);
    add_rrect(s, 187.0f, 190.0f, 7.0f, 70.0f, 3.5f, COL_ACCENT, 1.0f);
    add_rrect(s, 201.0f, 160.0f, 28.0f, 9.0f, 4.5f, COL_ACCENT, 1.0f);
    add_rrect(s, 199.0f, 176.0f, 24.0f, 7.0f, 3.5f, COL_ACCENT, 1.0f);
  }

  // Title 28 px at y 294..329.
  int tw = halo_text_width(inter_28, g_tr.title, 0);
  if (tw > (int)CONTENT_W) {
    float travel = (float)(tw - (int)CONTENT_W);
    const float speed = 30.0f, wait_s = 1.5f, pause_s = 1.0f;
    float cycle = wait_s + travel / speed + pause_s;
    float u = fmodf(g_np_time, cycle);
    float off = 0.0f;
    if (u < wait_s)
      off = 0.0f;
    else if (u < wait_s + travel / speed)
      off = floorf((u - wait_s) * speed);
    else
      off = floorf(travel);
    if (off < 0.0f) off = 0.0f;
    if (off > floorf(travel)) off = floorf(travel);
    add_text_top(s, inter_28, g_tr.title, MARGIN - off, 294.0f, 0, COL_TEXT, 1.0f, 0.0f, nullptr);
  } else {
    add_text_top(s, inter_28, g_tr.title, 180.0f, 294.0f, 1, COL_TEXT, 1.0f, CONTENT_W, nullptr);
  }

  // Artist 18 px at y 331..354, or target time at 28 px while scrubbing.
  if (s.np_scrub) {
    int sec = (int)lroundf(s.np_scrub_ms / 1000.0f);
    fmt_time(s.time_target, sec, false);
    add_text_top(s, inter_28, s.time_target, 180.0f, 330.0f, 1, COL_TEXT, 1.0f, CONTENT_W, nullptr);
  } else {
    add_text_top(s, inter_18, g_tr.artist, 180.0f, 331.0f, 1, COL_TEXT2, 1.0f, CONTENT_W, nullptr);
  }

  // Progress bar y 362..370, hit band y 350..390.
  float frac = dur > 0 ? clampf(pos / dur, 0.0f, 1.0f) : 0.0f;
  float fill = s.np_scrub ? q16(frac * CONTENT_W) : floorf(frac * CONTENT_W + 0.5f);
  add_rrect(s, 180.0f, 366.0f, CONTENT_W, 8.0f, 4.0f, COL_PRESS, 1.0f);
  if (fill >= 8.0f) add_rrect(s, MARGIN + fill * 0.5f, 366.0f, fill, 8.0f, 4.0f, COL_ACCENT, 1.0f);
  if (s.np_scrub) add_circle(s, MARGIN + fill, 366.0f, 10.0f, COL_TEXT, 1.0f);

  // Times 18 px at y 374..397.
  int esec = (int)floorf(pos / 1000.0f);
  if (esec < 0) esec = 0;
  int dsec = (int)floorf(dur / 1000.0f);
  if (esec > dsec) esec = dsec;
  fmt_time(s.time_l, esec, false);
  fmt_time(s.time_r, dsec - esec, true);
  add_text_top(s, inter_18, s.time_l, MARGIN, 374.0f, 0, COL_TEXT2, 1.0f, 140.0f, nullptr);
  add_text_top(s, inter_18, s.time_r, MARGIN + CONTENT_W, 374.0f, 2, COL_TEXT2, 1.0f, 140.0f, nullptr);

  // Transport at y 438: prev 72 px, play 80 px, next 72 px.
  bool active_press = finger_active && !s.np_scrub && !s.queue_panel;
  int arm = active_press ? s.arm_btn : 0;
  if (arm == 1) add_circle(s, 84.0f, 438.0f, 36.0f, COL_PRESS, 1.0f);
  add_mask_c(s, ic_prev_40, 84.0f, 438.0f, 0.0f, COL_TEXT, 1.0f, nullptr);
  if (arm == 2) add_circle(s, 180.0f, 438.0f, 40.0f, COL_PRESS, 1.0f);
  add_mask_c(s, playing ? ic_pause_40 : ic_play_40, 180.0f, 438.0f, 0.0f, COL_ACCENT, 1.0f, nullptr);
  if (arm == 3) add_circle(s, 276.0f, 438.0f, 36.0f, COL_PRESS, 1.0f);
  add_mask_c(s, ic_next_40, 276.0f, 438.0f, 0.0f, COL_TEXT, 1.0f, nullptr);

  // Cover-tap control sheet (nano 7 style): shuffle, repeat, heart, lyrics and
  // volume slider, over the cover only (ends above the title row), leaving the
  // title/artist, progress and transport visible and usable.
  if (s.strip_open || s.strip_anim > 0.0f) np_layout_sheet(s, finger_active);

  add_toast(s, idx);
  layout_commit(s, prev, v);
}

// ---------------------------------------------------------------------------
// Screen callbacks and slot dispatch
// ---------------------------------------------------------------------------
static void slot_update(Slot &s, int idx, float dt) {
  if (s.kind == SK_HOME) home_update(s, idx, dt);
  else if (s.kind == SK_PAGE) page_update(s, idx, dt);
  else if (s.kind == SK_NOW) np_update(s, idx, dt);
}

static void slot_layout(Slot &s, int idx, const HaloView &v) {
  if (s.kind == SK_HOME) home_layout(s, idx, v);
  else if (s.kind == SK_PAGE) page_layout(s, idx, v);
  else if (s.kind == SK_NOW) np_layout(s, idx, v);
}

#define DEF_SCREEN(N)                                                              \
  static void sc##N##_enter() { slot_enter(g_slots[N], N); }                       \
  static void sc##N##_update(float dt) { slot_update(g_slots[N], N, dt); }         \
  static void sc##N##_layout(const HaloView &v) { slot_layout(g_slots[N], N, v); } \
  static void sc##N##_draw() { slot_draw(g_slots[N]); }

DEF_SCREEN(0)
DEF_SCREEN(1)
DEF_SCREEN(2)
DEF_SCREEN(3)
DEF_SCREEN(4)

// ---------------------------------------------------------------------------
// App tick / diagnostics / events
// ---------------------------------------------------------------------------
static void poll_diag(bool force, uint32_t interval_ms) {
  uint32_t now = halo_ms();
  if (!force && g_diag_primed && (uint32_t)(now - g_diag_last_ms) < interval_ms) return;
  halo_diag_read(&g_diag);
  g_diag_last_ms = now;
  g_diag_primed = true;
}

static void handle_list_event(const hui_event &ev) {
  if (!ev.id) return;
  for (int i = 0; i < 5; i++) {
    Slot &s = g_slots[i];
    if (s.mode != SM_LIBRARY || !s.list_open || s.handle != ev.id) continue;
    s.list_answered = true;
    if (ev.value < 0) {
      s.list_error = ev.value;
      page_list_set_count(s, 0, true);
    } else {
      s.list_error = 0;
      page_list_set_count(s, ev.value, true);
    }
  }
}

static void reopen_library_lists(void) {
  int depth = halo_nav_depth();
  if (depth < 0 || depth > 4) return;
  for (int i = 0; i <= depth; i++) {
    Slot &s = g_slots[i];
    if (s.kind != SK_PAGE || s.mode != SM_LIBRARY) continue;
    if (s.list_open && s.handle) hui_list_close(s.handle);
    s.handle = hui_list_open(&s.query);
    s.list_open = s.handle != 0;
    s.list_answered = !s.list_open;
    s.list_error = s.list_open ? 0 : HUI_ERR_NOMEM;
    page_list_set_count(s, 0, true);
  }
}

static void app_tick(float dt) {
  if (dt > 0.1f) dt = 0.1f;
  if (dt < 0.0f) dt = 0.0f;

  hui_tick((uint32_t)(dt * 1000.0f + 0.5f));
  toast_tick();
  hui_get_scan_status(&g_scan);
  hui_event ev;
  while (hui_poll_event(&ev)) {
    switch (ev.type) {
      case HUI_EV_PLAY_ERROR:
      case HUI_EV_NOTICE:
        toast_push_event(ev.type, ev.text, ev.value);
        break;
      case HUI_EV_LIST:
        handle_list_event(ev);
        break;
      case HUI_EV_LIBRARY:
        refresh_current_track();
        reopen_library_lists();
        break;
      case HUI_EV_ART:
        // Covers load in the background: draw again now that one is there.
        if (ev.value > 0) halo_damage_all();
        break;
      case HUI_EV_LYRICS:
        if (ev.id == g_lyrics_track) {
          if (ev.value > 0) {
            lyrics_capture(ev.value);
          } else {
            g_lyrics_count = 0;
            g_lyrics_state = ev.value == 0 ? LYR_NO_LYRICS : LYR_UNAVAILABLE;
          }
        }
        break;
      case HUI_EV_SCAN:
        hui_get_scan_status(&g_scan);
        break;
      case HUI_EV_BT_LIST:
        for (int i = 0; i < 5; i++)
          if (g_slots[i].mode == SM_BT && g_caps.bt) refresh_bt(g_slots[i]);
        refresh_services();
        break;
      case HUI_EV_WIFI_LIST:
        for (int i = 0; i < 5; i++)
          if (g_slots[i].mode == SM_WIFI && g_caps.wifi) refresh_wifi(g_slots[i]);
        refresh_services();
        break;
      case HUI_EV_SERVICES:
      case HUI_EV_SETTING:
      case HUI_EV_SLEEP_DUE:
        refresh_services();
        break;
      case HUI_EV_TRACK:
        refresh_current_track();
        break;
      case HUI_EV_VOLUME:
      case HUI_EV_STATE:
      case HUI_EV_QUEUE:
      case HUI_EV_QUEUE_END:
        break;
      default:
        break;
    }
  }
  if ((uint32_t)(halo_ms() - g_services_last_ms) >= 250u) refresh_services();
  hui_get_scan_status(&g_scan);
  refresh_playback();
  // Safety net for a list whose answer arrived without a visible event (ready already true).
  for (int i = 0; i < 5; i++) {
    Slot &s = g_slots[i];
    if (s.kind != SK_PAGE || s.mode != SM_LIBRARY || !s.list_open || !s.handle || s.list_answered)
      continue;
    if (hui_list_ready(s.handle)) {
      s.list_answered = true;
      s.list_error = 0;
      page_list_set_count(s, hui_list_count(s.handle), true);
    }
  }

  int depth = halo_nav_depth();
  bool diag_active = depth >= 0 && depth <= 4 && g_slots[depth].kind == SK_PAGE &&
                     g_slots[depth].mode == SM_DIAG;
  if (g_diag_screen_was_active && !diag_active) {
    // Leaving Diagnostics (or cleanup): never leave the LP5562 on pattern 0.
    if (halo_diag_led_status(&g_led) == 0 && g_led.active) halo_diag_led_restore();
    halo_diag_led_status(&g_led);
  }
  if (diag_active) {
    halo_diag_keys_read(&g_keys);
    halo_diag_led_status(&g_led);
  }
  g_diag_screen_was_active = diag_active;
  poll_diag(false, diag_active ? HALO_DIAG_WINDOW_US / 1000u + 50u : 1000u);

  if (g_has_track && halo_display_is_on()) g_np_time += dt;
}

// ---------------------------------------------------------------------------
// Host/debug test hooks (catalogue + state setup)
// ---------------------------------------------------------------------------
enum {
  SCR_HOME = 0,
  SCR_MUSIC_MENU,
  SCR_ARTISTS,
  SCR_ALBUMS,
  SCR_ALBUM_ARTISTS,
  SCR_SONGS,
  SCR_GENRES,
  SCR_FOLDERS,
  SCR_FOLDER,
  SCR_FOLDER_SONGS,
  SCR_PLAYLISTS,
  SCR_PLAYLIST_SONGS,
  SCR_FAVOURITES,
  SCR_RECENT,
  SCR_SEARCH,
  SCR_SEARCH_RESULTS,
  SCR_QUEUE,
  SCR_NOW_PLAYING,
  SCR_SETTINGS,
  SCR_EQ,
  SCR_DSD,
  SCR_GAIN,
  SCR_FILTER,
  SCR_BALANCE,
  SCR_VOLUME_MAX,
  SCR_GAPLESS,
  SCR_REPLAYGAIN,
  SCR_SHUFFLE,
  SCR_REPEAT,
  SCR_USB,
  SCR_BT,
  SCR_WIFI,
  SCR_SLEEP,
  SCR_LANGUAGE,
  SCR_STORAGE,
  SCR_RESCAN,
  SCR_ABOUT,
  SCR_DIAG,
  SCR_COUNT
};

static const char *const kScreenNames[SCR_COUNT] = {
    "Home",
    "Music Menu",
    "Artists",
    "Albums",
    "Album Artists",
    "Songs",
    "Genres",
    "Folders",
    "Folder",
    "Folder Songs",
    "Playlists",
    "Playlist Songs",
    "Favourites",
    "Recently Played",
    "Search",
    "Search Results",
    "Queue",
    "Now Playing",
    "Settings",
    "Equalizer",
    "DSD Mode",
    "Gain",
    "Digital Filter",
    "Balance",
    "Max Volume",
    "Gapless",
    "Replay Gain",
    "Shuffle",
    "Repeat",
    "USB Mode",
    "Bluetooth",
    "Wi-Fi",
    "Sleep Timer",
    "Language",
    "Storage",
    "Library Rescan",
    "About",
    "Diagnostics",
};

// Test-hook helper: the fake can delay list answers 1..20 frames. Advance the data
// provider's frame counter (hui_tick only) until the temporary list is ready so test
// states open the intended child (not root) when delay is enabled.
static bool hook_wait_list_ready(uint32_t h) {
  hui_row r;
  for (int i = 0; i < 25; i++) {
    if (hui_list_ready(h)) return true;
    if (hui_list_rows(h, 0, 1, &r) == 1) return true;  // rows usable before ready (core)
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

static void reset_to_home(void) {
  if (halo_diag_led_status(&g_led) == 0 && g_led.active) halo_diag_led_restore();
  halo_diag_led_status(&g_led);
  toast_reset();
  g_diag_screen_was_active = false;
  for (int i = 0; i < 5; i++) {
    close_slot_resources(g_slots[i]);
    hide_slot_items(g_slots[i]);
    g_slots[i].kind = SK_EMPTY;
    g_slots[i].pend_kind = SK_EMPTY;
    g_slots[i].used = 0;
    g_slots[i].list_ready = false;
    g_slots[i].screen_id = -1;
  }
  Slot &h = g_slots[0];
  h.kind = SK_HOME;
  h.pend_kind = SK_HOME;
  h.mode = 0;
  h.screen_id = SCR_HOME;
  h.pressed_row = -1;
  h.arm_back = h.arm_status = h.long_back_fired = false;
  halo_pager_begin(h.pager, HOME_PAGES);
  h.pager.drag = false;
  h.pager_grab_off = 0.0f;
  h.pager_grab_x = 0.0f;
  h.pager_regrab = false;
  h.pager_frozen = false;
  for (int i = 0; i < 8; i++) h.pager.dots[i].alpha = 0.0f;
  halo_nav_begin(g_screens[0]);
  halo_nav_bottom_back(false);
}

// Round 7: the hidden "ui2_demo" test screen is not part of the normal UI.
static void leave_ui2_demo(void) {
  if (ui2_demo_active()) {
    ui2_demo_reset();
    halo_damage_all();
  }
}

static void open_catalog_screen(int screen) {
  Slot &n = g_slots[1];
  n.pend_screen_id = screen;
  n.pend_kind = SK_PAGE;
  n.pend_mode = 0;
  n.pend_arg = 0;
  n.pend_has_query = false;
  n.pend_has_search = false;
  n.pend_title[0] = 0;

  switch (screen) {
    case SCR_MUSIC_MENU:
      n.pend_mode = SM_MENU_MUSIC;
      copy_str(n.pend_title, sizeof(n.pend_title), "Music");
      break;
    case SCR_ARTISTS:
    case SCR_ALBUMS:
    case SCR_ALBUM_ARTISTS:
    case SCR_SONGS:
    case SCR_GENRES:
    case SCR_FAVOURITES:
    case SCR_RECENT:
    case SCR_PLAYLISTS: {
      hui_lib_kind kind = HUI_LIB_SONGS;
      const char *title = "Songs";
      if (screen == SCR_ARTISTS) kind = HUI_LIB_ARTISTS, title = "Artists";
      else if (screen == SCR_ALBUMS) kind = HUI_LIB_ALBUMS, title = "Albums";
      else if (screen == SCR_ALBUM_ARTISTS) kind = HUI_LIB_ALBUM_ARTISTS, title = "Album Artists";
      else if (screen == SCR_GENRES) kind = HUI_LIB_GENRES, title = "Genres";
      else if (screen == SCR_FAVOURITES) kind = HUI_LIB_FAVORITES, title = "Favourites";
      else if (screen == SCR_RECENT) kind = HUI_LIB_RECENT_PLAYED, title = "Recently Played";
      else if (screen == SCR_PLAYLISTS) kind = HUI_LIB_PLAYLISTS, title = "Playlists";
      memset(&n.pend_query, 0, sizeof(n.pend_query));
      n.pend_query.kind = kind;
      n.pend_query.sort = HUI_SORT_NAME;
      n.pend_has_query = true;
      n.pend_mode = SM_LIBRARY;
      copy_str(n.pend_title, sizeof(n.pend_title), title);
      break;
    }
    case SCR_FOLDERS:
    case SCR_FOLDER:
    case SCR_FOLDER_SONGS: {
      hui_lib_kind kind = HUI_LIB_FOLDERS;
      uint32_t parent = 0;
      uint32_t root = first_row_id(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, 0);
      if (screen == SCR_FOLDER) parent = root;
      if (screen == SCR_FOLDER_SONGS) {
        uint32_t album_folder = first_row_id(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, root);
        parent = album_folder ? album_folder : root;
      }
      memset(&n.pend_query, 0, sizeof(n.pend_query));
      n.pend_query.kind = kind;
      n.pend_query.parent_kind = HUI_LIB_FOLDERS;
      n.pend_query.parent = parent;
      n.pend_query.sort = HUI_SORT_NAME;
      n.pend_has_query = true;
      n.pend_mode = SM_LIBRARY;
      copy_str(n.pend_title, sizeof(n.pend_title),
               screen == SCR_FOLDERS ? "Folders" : (screen == SCR_FOLDER ? "Music" : "Open Skies"));
      break;
    }
    case SCR_PLAYLIST_SONGS: {
      uint32_t pid = first_row_id(HUI_LIB_PLAYLISTS, HUI_LIB_SONGS, 0);
      memset(&n.pend_query, 0, sizeof(n.pend_query));
      n.pend_query.kind = HUI_LIB_SONGS;
      n.pend_query.parent_kind = HUI_LIB_PLAYLISTS;
      n.pend_query.parent = pid;
      n.pend_query.sort = HUI_SORT_NAME;
      n.pend_has_query = true;
      n.pend_mode = SM_LIBRARY;
      copy_str(n.pend_title, sizeof(n.pend_title), "Late Night");
      break;
    }
    case SCR_SEARCH:
      n.pend_mode = SM_SEARCH;
      copy_str(n.pend_title, sizeof(n.pend_title), "Search");
      break;
    case SCR_SEARCH_RESULTS: {
      memset(&n.pend_query, 0, sizeof(n.pend_query));
      n.pend_query.kind = HUI_LIB_SONGS;
      n.pend_query.sort = HUI_SORT_NAME;
      copy_str(n.pend_query.search, sizeof(n.pend_query.search), "rain");
      n.pend_has_query = true;
      n.pend_mode = SM_LIBRARY;
      copy_str(n.pend_title, sizeof(n.pend_title), "Search Results");
      break;
    }
    case SCR_QUEUE:
      n.pend_mode = SM_QUEUE;
      copy_str(n.pend_title, sizeof(n.pend_title), "Queue");
      break;
    case SCR_NOW_PLAYING:
      n.pend_kind = SK_NOW;
      n.pend_mode = 0;
      copy_str(n.pend_title, sizeof(n.pend_title), "");
      break;
    case SCR_SETTINGS:
      n.pend_mode = SM_MENU_SETTINGS;
      copy_str(n.pend_title, sizeof(n.pend_title), "Settings");
      break;
    case SCR_EQ:
      n.pend_mode = SM_EQ;
      copy_str(n.pend_title, sizeof(n.pend_title), "Equalizer");
      break;
    case SCR_DSD:
      n.pend_mode = SM_CHOICE;
      n.pend_arg = HUI_SET_DSD_MODE;
      copy_str(n.pend_title, sizeof(n.pend_title), "DSD Mode");
      break;
    case SCR_GAIN:
      n.pend_mode = SM_CHOICE;
      n.pend_arg = HUI_SET_GAIN;
      copy_str(n.pend_title, sizeof(n.pend_title), "Gain");
      break;
    case SCR_FILTER:
      n.pend_mode = SM_CHOICE;
      n.pend_arg = HUI_SET_DAC_FILTER;
      copy_str(n.pend_title, sizeof(n.pend_title), "Digital Filter");
      break;
    case SCR_BALANCE:
      n.pend_mode = SM_SLIDER;
      n.pend_arg = HUI_SET_BALANCE;
      copy_str(n.pend_title, sizeof(n.pend_title), "Balance");
      break;
    case SCR_VOLUME_MAX:
      n.pend_mode = SM_SLIDER;
      n.pend_arg = HUI_SET_VOLUME_MAX;
      copy_str(n.pend_title, sizeof(n.pend_title), "Max Volume");
      break;
    case SCR_GAPLESS:
      n.pend_mode = SM_TOGGLE;
      n.pend_arg = HUI_SET_GAPLESS;
      copy_str(n.pend_title, sizeof(n.pend_title), "Gapless");
      break;
    case SCR_REPLAYGAIN:
      n.pend_mode = SM_CHOICE;
      n.pend_arg = HUI_SET_REPLAYGAIN;
      copy_str(n.pend_title, sizeof(n.pend_title), "Replay Gain");
      break;
    case SCR_SHUFFLE:
      n.pend_mode = SM_TOGGLE;
      n.pend_arg = HUI_SET_SHUFFLE;
      copy_str(n.pend_title, sizeof(n.pend_title), "Shuffle");
      break;
    case SCR_REPEAT:
      n.pend_mode = SM_CHOICE;
      n.pend_arg = HUI_SET_REPEAT;
      copy_str(n.pend_title, sizeof(n.pend_title), "Repeat");
      break;
    case SCR_USB:
      n.pend_mode = SM_CHOICE;
      n.pend_arg = HUI_SET_USB_MODE;
      copy_str(n.pend_title, sizeof(n.pend_title), "USB Mode");
      break;
    case SCR_BT:
      n.pend_mode = SM_BT;
      copy_str(n.pend_title, sizeof(n.pend_title), "Bluetooth");
      break;
    case SCR_WIFI:
      n.pend_mode = SM_WIFI;
      copy_str(n.pend_title, sizeof(n.pend_title), "Wi-Fi");
      break;
    case SCR_SLEEP:
      n.pend_mode = SM_CHOICE;
      n.pend_arg = HUI_SET_SLEEP_TIMER;
      copy_str(n.pend_title, sizeof(n.pend_title), "Sleep Timer");
      break;
    case SCR_LANGUAGE:
      n.pend_mode = SM_CHOICE;
      n.pend_arg = HUI_SET_LANGUAGE;
      copy_str(n.pend_title, sizeof(n.pend_title), "Language");
      break;
    case SCR_STORAGE:
      n.pend_mode = SM_STORAGE;
      copy_str(n.pend_title, sizeof(n.pend_title), "Storage");
      break;
    case SCR_RESCAN:
      n.pend_mode = SM_RESCAN;
      copy_str(n.pend_title, sizeof(n.pend_title), "Library Rescan");
      break;
    case SCR_ABOUT:
      n.pend_mode = SM_ABOUT;
      copy_str(n.pend_title, sizeof(n.pend_title), "About");
      break;
    case SCR_DIAG:
      n.pend_mode = SM_DIAG;
      copy_str(n.pend_title, sizeof(n.pend_title), "Diagnostics");
      break;
    default:
      break;
  }
  halo_nav_open(g_screens[1]);
}

extern "C" int halo_music_ui_screen_count(void) { return SCR_COUNT; }

extern "C" const char *halo_music_ui_screen_name(int index) {
  if (index < 0 || index >= SCR_COUNT) return nullptr;
  return kScreenNames[index];
}

extern "C" int halo_music_ui_screen_current(void) {
  if (ui2_demo_active()) return -1;  // hidden test screen, not in the catalogue
  int depth = halo_nav_depth();
  if (depth < 0 || depth > 4) return -1;
  return g_slots[depth].screen_id;
}

extern "C" int halo_music_ui_screen_show(int index) {
  if (index < 0 || index >= SCR_COUNT) return -1;
  leave_ui2_demo();
  reset_to_home();
  if (index == SCR_HOME) return 0;
  if (index == SCR_QUEUE || index == SCR_NOW_PLAYING) {
    refresh_playback();
    if (g_pb.count <= 0) {
      hui_play();
      refresh_playback();
    }
    if (index == SCR_NOW_PLAYING && g_pb.state != HUI_ENG_PLAYING) {
      hui_play();
      refresh_playback();
    }
  }
  open_catalog_screen(index);
  return 0;
}

static bool ensure_track_with_lyrics(bool want_lyrics) {
  refresh_playback();
  if (g_has_track && (g_tr.has_lyrics != 0) == want_lyrics) return true;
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
    refresh_playback();
    found = g_has_track || g_track_id != 0;
  }
  hui_list_close(h);
  return found;
}

static void diag_scroll_bottom(void) {
  if (halo_nav_depth() != 1) return;
  Slot &p = g_slots[1];
  int n = p.count > 0 ? p.count : page_row_count(p);
  float min_scroll = (n * ROW_H > (HALO_H - CONTENT_Y)) ? (float)HALO_H - n * ROW_H : CONTENT_Y;
  p.list.scroll = min_scroll;
  p.list.fling_v = 0.0f;
  p.list.flinging = false;
}

extern "C" int halo_music_ui_test_state(const char *name) {
  if (!name) return -1;
  if (strcmp(name, "ui2_demo") == 0) {
    // Hidden depth demo (claude #663 item 5): test-only, never in the catalogue.
    leave_ui2_demo();
    reset_to_home();
    ui2_demo_enter();
    return 0;
  }
  leave_ui2_demo();
  if (strcmp(name, "home") == 0) return halo_music_ui_screen_show(SCR_HOME);
  if (strcmp(name, "home_page1") == 0 || strcmp(name, "home_page2") == 0) {
    reset_to_home();
    int page = strcmp(name, "home_page1") == 0 ? 1 : 2;
    Slot &h = g_slots[0];
    h.pager.page = page;
    halo_spring_set(h.pager.off, (float)page);
    return 0;
  }
  if (strcmp(name, "now_playing") == 0 || strcmp(name, "now_playing_playing") == 0) {
    return halo_music_ui_screen_show(SCR_NOW_PLAYING);
  }
  if (strcmp(name, "now_playing_paused") == 0) {
    halo_music_ui_screen_show(SCR_NOW_PLAYING);
    hui_pause();
    refresh_playback();
    return 0;
  }
  if (strcmp(name, "now_playing_strip") == 0 || strcmp(name, "now_playing_sheet") == 0 ||
      strcmp(name, "now_playing_cover_tap") == 0 || strcmp(name, "cover_tap") == 0) {
    halo_music_ui_screen_show(SCR_NOW_PLAYING);
    g_slots[1].strip_open = true;
    g_slots[1].strip_anim = 1.0f;
    g_slots[1].strip_until = halo_ms() + 400000u;
    g_slots[1].np_lyrics = false;
    return 0;
  }
  if (strcmp(name, "now_playing_lyrics") == 0 || strcmp(name, "lyrics") == 0) {
    ensure_track_with_lyrics(true);
    halo_music_ui_screen_show(SCR_NOW_PLAYING);
    g_slots[1].strip_open = false;
    g_slots[1].np_lyrics = true;
    lyrics_start_for_track();
    return 0;
  }
  if (strcmp(name, "now_playing_lyrics_unavailable") == 0 || strcmp(name, "lyrics_unavailable") == 0) {
    ensure_track_with_lyrics(false);
    halo_music_ui_screen_show(SCR_NOW_PLAYING);
    g_slots[1].strip_open = false;
    g_slots[1].np_lyrics = true;
    lyrics_start_for_track();
    return 0;
  }
  if (strcmp(name, "now_playing_queue") == 0 || strcmp(name, "queue_panel") == 0) {
    halo_music_ui_screen_show(SCR_NOW_PLAYING);
    g_slots[1].queue_panel = true;
    return 0;
  }
  if (strcmp(name, "queue") == 0) return halo_music_ui_screen_show(SCR_QUEUE);
  if (strcmp(name, "diagnostics") == 0) return halo_music_ui_screen_show(SCR_DIAG);
  if (strcmp(name, "diagnostics_lower") == 0 || strcmp(name, "diagnostics_buttons") == 0 ||
      strcmp(name, "diagnostics_led") == 0 || strcmp(name, "diagnostics_sd") == 0 ||
      strcmp(name, "diagnostics_buttons_led_sd") == 0 || strcmp(name, "diagnostics_led_active") == 0) {
    halo_music_ui_screen_show(SCR_DIAG);
    if (strcmp(name, "diagnostics_led_active") == 0) {
      HaloDiagLedStatus st;
      if (halo_diag_led_status(&st) == 0 && !st.active) halo_diag_led_start();
      halo_diag_led_status(&g_led);
    }
    diag_scroll_bottom();
    return 0;
  }
  if (strcmp(name, "settings") == 0) return halo_music_ui_screen_show(SCR_SETTINGS);
  if (strcmp(name, "eq") == 0 || strcmp(name, "eq_center") == 0 || strcmp(name, "eq_bands") == 0)
    return halo_music_ui_screen_show(SCR_EQ);
  if (strcmp(name, "eq_curve") == 0) {
    static const int32_t vals[10] = {70, 45, 20, 0, -20, -45, -70, -30, 10, 50};
    for (int i = 0; i < 10; i++) hui_setting_set((uint8_t)(HUI_SET_EQ_B0 + i), vals[i]);
    return halo_music_ui_screen_show(SCR_EQ);
  }
  if (strcmp(name, "album_covers") == 0) return halo_music_ui_screen_show(SCR_ALBUMS);
  if (strcmp(name, "search") == 0 || strcmp(name, "search_keyboard") == 0)
    return halo_music_ui_screen_show(SCR_SEARCH);
  if (strcmp(name, "search_results") == 0) return halo_music_ui_screen_show(SCR_SEARCH_RESULTS);
  if (strcmp(name, "rescan_running") == 0) {
    halo_music_ui_screen_show(SCR_RESCAN);
    hui_scan(1);
    return 0;
  }
  if (strcmp(name, "disabled_bt") == 0 || strcmp(name, "bluetooth") == 0)
    return halo_music_ui_screen_show(SCR_BT);
  if (strcmp(name, "disabled_wifi") == 0 || strcmp(name, "wifi") == 0)
    return halo_music_ui_screen_show(SCR_WIFI);
  if (strcmp(name, "disabled_usb") == 0 || strcmp(name, "usb_mode") == 0)
    return halo_music_ui_screen_show(SCR_USB);
  if (strcmp(name, "disabled_dsd") == 0 || strcmp(name, "dsd_mode") == 0)
    return halo_music_ui_screen_show(SCR_DSD);
  if (strcmp(name, "storage") == 0) return halo_music_ui_screen_show(SCR_STORAGE);
  if (strcmp(name, "about") == 0) return halo_music_ui_screen_show(SCR_ABOUT);
  if (strcmp(name, "language") == 0) return halo_music_ui_screen_show(SCR_LANGUAGE);
  if (strcmp(name, "sleep_timer") == 0) return halo_music_ui_screen_show(SCR_SLEEP);
  if (strcmp(name, "folder") == 0) return halo_music_ui_screen_show(SCR_FOLDER);
  if (strcmp(name, "folder_songs") == 0) return halo_music_ui_screen_show(SCR_FOLDER_SONGS);
  if (strcmp(name, "playlist_songs") == 0) return halo_music_ui_screen_show(SCR_PLAYLIST_SONGS);
  if (strcmp(name, "settings_end") == 0) {
    int rc = halo_music_ui_screen_show(SCR_SETTINGS);
    if (rc == 0) diag_scroll_bottom();
    return rc;
  }
  if (strcmp(name, "settings_confirm_off") == 0 ||
      strcmp(name, "settings_switch_off_confirm") == 0 || strcmp(name, "confirm_power_off") == 0) {
    int rc = halo_music_ui_screen_show(SCR_SETTINGS);
    if (rc == 0) {
      diag_scroll_bottom();
      Slot &p = g_slots[1];
      p.confirm_action = CONF_POWER_OFF;
      p.confirm_anim = 1.0f;
      p.arm_confirm = 0;
      p.confirm_err_rc = 0;
    }
    return rc;
  }
  if (strcmp(name, "settings_confirm_restart") == 0 ||
      strcmp(name, "settings_restart_confirm") == 0 || strcmp(name, "confirm_reboot") == 0) {
    int rc = halo_music_ui_screen_show(SCR_SETTINGS);
    if (rc == 0) {
      diag_scroll_bottom();
      Slot &p = g_slots[1];
      p.confirm_action = CONF_REBOOT;
      p.confirm_anim = 1.0f;
      p.arm_confirm = 0;
      p.confirm_err_rc = 0;
    }
    return rc;
  }
  if (strcmp(name, "toast_notice") == 0 || strcmp(name, "toast") == 0) {
    reset_to_home();
    toast_push_event(HUI_EV_NOTICE, "Playlist exported", 0);
    return 0;
  }
  if (strcmp(name, "toast_error") == 0) {
    reset_to_home();
    toast_push_event(HUI_EV_PLAY_ERROR, "", HUI_ERR_CORRUPT);
    return 0;
  }
  if (strcmp(name, "toast_long") == 0) {
    reset_to_home();
    toast_push_event(HUI_EV_NOTICE,
                     "The library scan finished and all 120 songs are ready to play now", 0);
    return 0;
  }
  if (strcmp(name, "empty_library") == 0 || strcmp(name, "library_loading") == 0 ||
      strcmp(name, "loading_library") == 0 || strcmp(name, "large_library") == 0 ||
      strcmp(name, "large_songs") == 0)
    return halo_music_ui_screen_show(SCR_SONGS);
  if (strcmp(name, "large_albums") == 0) return halo_music_ui_screen_show(SCR_ALBUMS);
  if (strcmp(name, "scanning") == 0 || strcmp(name, "scanning_library") == 0 ||
      strcmp(name, "scanning_empty") == 0) {
    int rc = halo_music_ui_screen_show(SCR_SONGS);
    hui_scan(1);
    hui_get_scan_status(&g_scan);
    return rc;
  }
  return -1;
}

// ---------------------------------------------------------------------------
// Public entry points
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Live motion inspection hooks (host tests; no drawing, no state changes)
// ---------------------------------------------------------------------------
static Slot *test_top_slot(void) {
  int depth = halo_nav_depth();
  if (depth < 0 || depth > 4) return nullptr;
  return &g_slots[depth];
}

static float test_np_duration(void) {
  return g_pb.duration_ms > 0 ? (float)g_pb.duration_ms : (float)g_tr.duration_ms;
}

static float test_np_progress_frac(void) {
  Slot *s = test_top_slot();
  if (!s || s->kind != SK_NOW) return 0.0f;
  float dur = test_np_duration();
  if (dur <= 0.0f) return 0.0f;
  float pos = s->np_scrub ? s->np_scrub_ms : (float)g_pb.position_ms;
  return clampf(pos / dur, 0.0f, 1.0f);
}

extern "C" float halo_music_ui_test_pager_offset(void) { return g_slots[0].pager.off.x; }
extern "C" int halo_music_ui_test_pager_page(void) { return g_slots[0].pager.page; }
extern "C" int halo_music_ui_test_pager_dragging(void) { return g_slots[0].pager.drag ? 1 : 0; }

extern "C" float halo_music_ui_test_pager_x(int page) {
  if (page < 0 || page >= g_slots[0].pager.count) return 0.0f;
  return floorf(halo_pager_x(g_slots[0].pager, page) + 0.5f);
}

extern "C" float halo_music_ui_test_list_scroll(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_PAGE) ? s->list.scroll : 0.0f;
}

extern "C" float halo_music_ui_test_list_fling_v(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_PAGE) ? s->list.fling_v : 0.0f;
}

extern "C" int halo_music_ui_test_list_flinging(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_PAGE && (s->list.flinging || s->list.back_on)) ? 1 : 0;
}

extern "C" int halo_music_ui_test_list_owned(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_PAGE && halo_finger.owner == &s->list) ? 1 : 0;
}

extern "C" float halo_music_ui_test_scrub_ms(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_NOW && s->np_scrub) ? s->np_scrub_ms : 0.0f;
}

extern "C" int halo_music_ui_test_scrubbing(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_NOW && s->np_scrub) ? 1 : 0;
}

extern "C" float halo_music_ui_test_progress_x(void) {
  Slot *s = test_top_slot();
  float frac = test_np_progress_frac();
  float fill = (s && s->kind == SK_NOW && s->np_scrub) ? q16(frac * CONTENT_W)
                                                        : floorf(frac * CONTENT_W + 0.5f);
  return MARGIN + fill;
}

extern "C" float halo_music_ui_test_volume_frac(void) {
  Slot *s = test_top_slot();
  if (s && s->kind == SK_NOW && s->np_vol_drag && !g_pb.volume_fixed)
    return clampf(s->np_vol_frac, 0.0f, 1.0f);
  if (s && s->kind == SK_NOW && s->np_vol_show >= 0.0f)
    return clampf(s->np_vol_show, 0.0f, 1.0f);
  return clampf((float)g_pb.volume / 100.0f, 0.0f, 1.0f);
}

extern "C" float halo_music_ui_test_volume_x(void) {
  return q16(NP_VOL_X0 + halo_music_ui_test_volume_frac() * (NP_VOL_X1 - NP_VOL_X0));
}

extern "C" int halo_music_ui_test_volume_dragging(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_NOW && s->np_vol_drag) ? 1 : 0;
}

extern "C" float halo_music_ui_test_sheet_amount(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_NOW) ? s->strip_anim : 0.0f;
}

extern "C" float halo_music_ui_test_confirm_amount(void) {
  Slot *s = test_top_slot();
  return (s && s->kind == SK_PAGE && s->mode == SM_MENU_SETTINGS) ? s->confirm_anim : 0.0f;
}

extern "C" float halo_music_ui_test_slider_frac(void) {
  Slot *s = test_top_slot();
  return (s && s->slider_drag) ? s->slider_frac : -1.0f;
}

extern "C" int halo_music_ui_test_slider_row(void) {
  Slot *s = test_top_slot();
  return (s && s->slider_drag) ? s->slider_row : -1;
}

extern "C" void halo_music_ui_setup(void) {
  ui2_demo_reset();
  hui_init();
  memset(&g_pb, 0, sizeof(g_pb));
  memset(&g_tr, 0, sizeof(g_tr));
  memset(&g_caps, 0, sizeof(g_caps));
  memset(&g_services, 0, sizeof(g_services));
  memset(&g_diag, 0, sizeof(g_diag));
  g_track_id = 0;
  g_has_track = false;
  g_diag_primed = false;
  g_diag_last_ms = 0;
  g_services_last_ms = 0;
  g_np_time = 0.0f;
  memset(&g_keys, 0, sizeof(g_keys));
  g_diag_screen_was_active = false;
  g_lyrics_state = LYR_NONE;
  g_lyrics_track = 0;
  g_lyrics_count = 0;
  toast_reset();
  memset(&g_scan, 0, sizeof(g_scan));
  halo_diag_led_status(&g_led);

  refresh_services();
  refresh_playback();
  halo_diag_reset();
  poll_diag(true, 0);
  int bl = halo_system_brightness_get();
  g_brightness = bl <= 0 ? 0 : (bl * 100 + 127) / 255;
  if (g_brightness > 100) g_brightness = 100;

  for (int i = 0; i < 5; i++) {
    Slot &s = g_slots[i];
    s = Slot();
    for (int k = 0; k < SLOT_MAX_ITEMS; k++) s.items[k].alpha = 0.0f;
  }
  Slot &h = g_slots[0];
  h.kind = SK_HOME;
  h.pend_kind = SK_HOME;
  h.screen_id = SCR_HOME;
  halo_pager_begin(h.pager, HOME_PAGES);
  h.pager.drag = false;
  h.pager_grab_off = 0.0f;
  h.pager_grab_x = 0.0f;
  h.pager_regrab = false;
  h.pager_frozen = false;
  for (int i = 0; i < 8; i++) h.pager.dots[i].alpha = 0.0f;

  halo_nav_begin(g_screens[0]);
  halo_nav_bottom_back(false);
}

extern "C" void halo_music_ui_tick(float dt) {
  halo_finger_update();  // core calls tick() directly; finger must be first
  if (ui2_demo_active()) {
    ui2_demo_tick(dt);
    return;
  }
  app_tick(dt);
  halo_nav_update(dt);
}

extern "C" void halo_music_ui_draw(void) {
  if (ui2_demo_active()) {
    ui2_demo_draw();
    return;
  }
  halo_nav_draw();
}

extern "C" void halo_music_ui_loop(void) {
  // No per-loop work: data is polled in tick, keys arrive via halo_music_ui_key().
}

extern "C" void halo_music_ui_key(uint8_t mask) {
  if (ui2_demo_active()) return;  // hidden test screen ignores media keys
  if (mask & HALO_MUSIC_KEY_PLAYPAUSE) {
    hui_toggle();
    refresh_playback();
  }
  if (mask & HALO_MUSIC_KEY_NEXT) {
    hui_next();
    g_np_time = 0.0f;
    refresh_playback();
  }
  if (mask & HALO_MUSIC_KEY_PREV) {
    hui_prev();
    g_np_time = 0.0f;
    refresh_playback();
  }
  if (mask & HALO_MUSIC_KEY_VOLUP) {
    hui_set_volume((int)g_pb.volume + 5);
    refresh_playback();
  }
  if (mask & HALO_MUSIC_KEY_VOLDOWN) {
    hui_set_volume((int)g_pb.volume - 5);
    refresh_playback();
  }
}

// Round 7 hidden depth demo hooks (test_state("ui2_demo") only).
extern "C" int halo_music_ui_test_ui2_demo_active(void) { return ui2_demo_active() ? 1 : 0; }
extern "C" float halo_music_ui_test_ui2_demo_offset(void) { return ui2_demo_offset(); }
extern "C" void halo_music_ui_test_ui2_demo_set_offset(float off) { ui2_demo_set_offset(off); }
extern "C" void halo_music_ui_test_ui2_demo_stats_reset(void) { ui2_demo_stats_reset(); }
extern "C" void halo_music_ui_test_ui2_demo_stats(uint32_t *px_written, uint32_t *px_skipped,
                                                  uint32_t *runs_opaque, uint32_t *runs_alpha,
                                                  uint32_t *calls) {
  ui2_demo_stats_get(px_written, px_skipped, runs_opaque, runs_alpha, calls);
}
