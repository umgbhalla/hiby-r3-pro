// ui2_screens_misc.cpp — UI2 internal misc screens (round 8, claude #711).
//
// Strong group module for the internal screens owned by the misc group:
//   UI2_SCR_CHARGING, UI2_SCR_BATTERY_EMPTY, UI2_SCR_EMPTY_LIBRARY,
//   UI2_SCR_EMPTY_SCANNING, UI2_SCR_EMPTY_NO_CARD, UI2_SCR_LOCK.
// Geometry follows UI2-SPEC.md v2 (charging, battery_empty, empty_library,
// empty_scanning, empty_no_card, lock_screen). Catalogue screens 29..37 and
// search / row menu / output sheet / toast belong to the settings, library
// and nowplaying modules or the app shell; this module returns nullptr for
// every screen it does not own.
#include "ui2_screens.h"
#include "ui2_app.h"
#include "ui2_fonts.h"
#include "ui2_widgets.h"
#include "halo_input.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

const int kW = 360;
const int kH = 480;

inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float fclamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// Band early-out: ui2_app_draw calls every screen draw once per 16-row band.
// Skip an element whose screen y range [y0, y1] does not touch the current band
// before any picture/font name lookup, formatting or layout work (#775/#783).
inline bool band_hits_y(int y0, int y1) {
  return !(y1 < hb.y || y0 > hb.y + hb.rows - 1);
}

// Text guard with the same margins as the widget text band test: the font
// glyphs and 1 px shadow stay inside top-4 .. top+line+8. Font metrics are the
// fixed values from ui2_fonts.h (ascent, line), so no font lookup is needed.
inline bool band_hits_text(int baseline, int ascent, int line) {
  const int top = baseline - ascent;
  return band_hits_y(top - 4, top + line + 8);
}

// ---------------------------------------------------------------------------
// Shared helpers
// ---------------------------------------------------------------------------
// Battery percent for the full-page screens. Diagnostics (CW2015) first, then
// the services snapshot; `fallback` is used only when both are unknown.
int battery_percent(const Ui2App &app, int fallback) {
  if (app.diag.battery_percent_ok && app.diag.battery_percent >= 0)
    return iclamp((int)app.diag.battery_percent, 0, 100);
  if (app.services.battery >= 0) return iclamp((int)app.services.battery, 0, 100);
  return iclamp(fallback, 0, 100);
}

// Raw RGB565 cover pixels (host/display order, HALO_PX == identity here),
// clipped to the current Halo band and the screen.
void draw_raw_cover(const uint16_t *px, int src_w, int dx, int dy, int w, int h) {
  if (!px || src_w <= 0 || w <= 0 || h <= 0) return;
  const int by0 = hb.y < 0 ? 0 : hb.y;
  const int by1 = hb.y + hb.rows - 1 > kH - 1 ? kH - 1 : hb.y + hb.rows - 1;
  const int bx0 = hb.x0 < 0 ? 0 : hb.x0;
  const int bx1 = hb.x1 > kW - 1 ? kW - 1 : hb.x1;
  const int cy0 = dy > by0 ? dy : by0;
  const int cy1 = dy + h - 1 < by1 ? dy + h - 1 : by1;
  const int cx0 = dx > bx0 ? dx : bx0;
  const int cx1 = dx + w - 1 < bx1 ? dx + w - 1 : bx1;
  if (cx0 > cx1 || cy0 > cy1) return;
  for (int y = cy0; y <= cy1; y++) {
    const uint16_t *sr = px + (size_t)(y - dy) * (size_t)src_w;
    uint16_t *dr = halo_row(y);
    for (int x = cx0; x <= cx1; x++) dr[x] = sr[x - dx];
  }
}

void full_bg() {
  if (!ui2_pic_draw_name("wall_graphite", 0, 0))
    ui2_gradient_v(0, 0, kW - 1, kH - 1, 0x40454C, 0x14171B);
}

void wake_previous(Ui2App &app) {
  if (app.depth > 0) {
    ui2_nav_pop(false);
  } else {
    app.dirty = true;
    halo_damage_all();
  }
}

// ---------------------------------------------------------------------------
// Charging (UI2-SPEC v2 charging)
// ---------------------------------------------------------------------------
void charging_enter(Ui2App &, Ui2Page &) {}

void charging_update(Ui2App &app, Ui2Page &, float dt) {
  (void)dt;
  HaloFinger &f = halo_finger;
  // Tap anywhere on the page returns to the last screen. Taps in the top
  // 44 px are consumed by bar_input -> charging_bar_tap instead.
  if (f.released && f.tap && !f.owner && f.y0 >= 44.0f) wake_previous(app);
}

void charging_draw(Ui2App &app, Ui2Page &) {
  const int pct = battery_percent(app, 78);
  const float level = fclamp((float)pct / 100.0f, 0.0f, 1.0f);

  full_bg();
  if (band_hits_y(84, 84 + 256 - 1)) ui2_pic_draw_name("charge_empty", 52, 84);
  if (pct > 0) {
    // Full disc is cut at y = 300 - 200 * level; the crop comes from the
    // full picture starting at (0, y - 84) with height 300 - y.
    int cut_y = 300 - (int)lroundf(200.0f * level);
    cut_y = iclamp(cut_y, 100, 300);
    if (cut_y < 300) {
      if (band_hits_y(cut_y, 299)) {
        const int sy = cut_y - 84;
        const int sh = 300 - cut_y;
        ui2_crop_draw("charge_full", 0, sy, 256, sh, 52, cut_y);
      }
      if (band_hits_y(cut_y, cut_y + 1)) {
        const float d = (float)(cut_y - 200);
        const float chord = 100.0f * 100.0f - d * d;
        if (chord > 0.0f) {
          const int half = (int)sqrtf(chord) - 2;
          if (half > 0) ui2_fill_alpha(180 - half, cut_y, 180 + half - 1, cut_y + 1, 0xE6FFD0, 140);
        }
      }
    }
  }

  if (band_hits_text(242, 40, 46)) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%d %%", pct);
    ui2_text_style(UI2_TS_HUGE, buf, 180, 242, 1, 348);
  }
  if (band_hits_text(356, 19, 22))
    ui2_text_style(UI2_TS_NP_TITLE, "Charging", 180, 356, 1, 348);
  if (band_hits_text(380, 16, 18))
    ui2_text_style(UI2_TS_NP_SUB, "Music keeps playing", 180, 380, 1, 348);
}

void charging_key(Ui2App &app, Ui2Page &, uint8_t mask) {
  if (mask) wake_previous(app);
}

bool charging_bar_tap(Ui2App &app, Ui2Page &) {
  wake_previous(app);
  return true;
}

// ---------------------------------------------------------------------------
// Battery empty (UI2-SPEC v2 battery_empty)
// ---------------------------------------------------------------------------
void battery_empty_enter(Ui2App &, Ui2Page &) {}

void battery_empty_draw(Ui2App &, Ui2Page &) {
  full_bg();
  if (band_hits_y(84, 84 + 256 - 1)) ui2_pic_draw_name("charge_empty", 52, 84);
  if (band_hits_text(250, 19, 22))
    ui2_text_style(UI2_TS_NP_TITLE, "Empty", 180, 250, 1, 160);
  if (band_hits_text(356, 19, 22))
    ui2_text_style(UI2_TS_NP_TITLE, "Switching off", 180, 356, 1, 348);
  if (band_hits_text(380, 16, 18))
    ui2_text_style(UI2_TS_NP_SUB, "Your place in the song is kept", 180, 380, 1, 348);
}

// ---------------------------------------------------------------------------
// Empty pages: library, scanning, no card
// ---------------------------------------------------------------------------
struct EmptyPriv {
  bool arm = false;
  bool pressed = false;
  bool saw_running = false;
};
static_assert(sizeof(EmptyPriv) <= 1024, "EmptyPriv fits Ui2Page::priv");

const Ui2TouchRect kEmptyButtonTouch = {72, 386, 216, 60};

enum EmptyAction { ACT_NONE = 0, ACT_SCAN, ACT_CANCEL };

void empty_enter(Ui2App &app, Ui2Page &page) {
  snprintf(page.title, sizeof(page.title), "%s", "Music");
  EmptyPriv *st = ui2_priv<EmptyPriv>(page);
  *st = EmptyPriv{};
  st->saw_running = app.scan.running != 0;
}

void empty_update(Ui2App &app, Ui2Page &page, float dt, EmptyAction action) {
  (void)dt;
  EmptyPriv *st = ui2_priv<EmptyPriv>(page);
  HaloFinger &f = halo_finger;
  const bool old_arm = st->arm;
  const bool old_pressed = st->pressed;
  const bool start_hit = f.y0 >= 44.0f && ui2_touch_hit(kEmptyButtonTouch, (int)f.x0, (int)f.y0);

  if (f.pressed && !f.owner && start_hit) st->arm = true;
  if (f.released) {
    const bool act = f.tap && st->arm && !f.owner && start_hit && action != ACT_NONE;
    st->arm = false;
    st->pressed = false;
    if (act) {
      if (action == ACT_SCAN) {
        const int rc = hui_scan(1);
        hui_get_scan_status(&app.scan);
        if (rc < 0) {
          char msg[64];
          snprintf(msg, sizeof(msg), "%s", ui2_err_label(rc));
          ui2_toast_push(app, msg);
          ui2_app_dirty(app);
          return;
        }
        Ui2Launch l;
        snprintf(l.title, sizeof(l.title), "%s", "Music");
        ui2_nav_push(UI2_SCR_EMPTY_SCANNING, &l, false);
      } else if (action == ACT_CANCEL) {
        hui_scan_cancel();
        hui_get_scan_status(&app.scan);
        if (app.depth > 0 && ui2_nav_top() && ui2_nav_top()->screen == UI2_SCR_EMPTY_SCANNING)
          ui2_nav_pop(false);
        else
          ui2_app_dirty(app);
      }
      return;
    }
    if (old_arm || old_pressed) ui2_app_dirty(app);
    return;
  }
  if (!f.down || f.dragging || f.owner) st->arm = false;
  st->pressed = st->arm && f.down && !f.dragging && !f.owner &&
                ui2_touch_hit(kEmptyButtonTouch, (int)f.x, (int)f.y);
  if (st->arm != old_arm || st->pressed != old_pressed) ui2_app_dirty(app);
}

void format_count(char *out, size_t n, uint32_t count) {
  char raw[24];
  snprintf(raw, sizeof(raw), "%lu", (unsigned long)count);
  const size_t len = strlen(raw);
  size_t pos = 0;
  for (size_t i = 0; i < len && pos + 1 < n; i++) {
    if (i > 0 && ((len - i) % 3u) == 0u && pos + 1 < n) out[pos++] = ',';
    out[pos++] = raw[i];
  }
  if (n) out[pos < n ? pos : n - 1] = 0;
}

void empty_library_draw(Ui2App &, Ui2Page &page) {
  if (!band_hits_y(32, kH - 1)) return;  // page content starts under the 32 px bar
  const EmptyPriv *st = ui2_priv<EmptyPriv>(page);
  ui2_page_empty(32, 448);
  if (band_hits_y(58, 58 + 204 - 1)) ui2_pic_draw_name("press_note", 78, 58);
  if (band_hits_text(312, 19, 22))
    ui2_text_style(UI2_TS_EMPTY, "No Music", 180, 312, 1, 348);
  if (band_hits_text(336, 16, 18))
    ui2_text_style(UI2_TS_EMPTY_S, "Copy songs to the memory card,", 180, 336, 1, 348);
  if (band_hits_text(355, 16, 18))
    ui2_text_style(UI2_TS_EMPTY_S, "then scan it.", 180, 355, 1, 348);
  if (band_hits_y(392, 392 + 48 - 1))
    ui2_button_draw(UI2_BTN_SLATE, 80, 392, 200, "Scan Now", st->pressed, 48);
}

void empty_library_update(Ui2App &app, Ui2Page &page, float dt) {
  EmptyPriv *st = ui2_priv<EmptyPriv>(page);
  // If a scan starts while this page is open (for example from another
  // module), follow it on the scanning page. A scan that was already running
  // before the page opened keeps the explicit Scan Now button until tapped.
  if (!st->saw_running && app.scan.running) {
    Ui2Launch l;
    snprintf(l.title, sizeof(l.title), "%s", "Music");
    ui2_nav_push(UI2_SCR_EMPTY_SCANNING, &l, false);
    return;
  }
  st->saw_running = app.scan.running != 0;
  empty_update(app, page, dt, ACT_SCAN);
}

void empty_scanning_update(Ui2App &app, Ui2Page &page, float dt) {
  // Live status: the app polls every tick too, but keep the snapshot fresh for
  // direct module tests and redraw when the count changes.
  hui_scan_status cur;
  hui_get_scan_status(&cur);
  if (memcmp(&cur, &app.scan, sizeof(cur)) != 0) {
    app.scan = cur;
    ui2_app_dirty(app);
  }
  empty_update(app, page, dt, ACT_CANCEL);
}

int scan_fill_width(const hui_scan_status &sc) {
  if (sc.running) return 150;       // UI2-SPEC v2 empty_scanning table (240 x 16 meter, 150 fill)
  if (sc.tracks > 0 || sc.files > 0) return 240;
  return 0;
}

void empty_scanning_draw(Ui2App &app, Ui2Page &page) {
  if (!band_hits_y(32, kH - 1)) return;  // page content starts under the 32 px bar
  const EmptyPriv *st = ui2_priv<EmptyPriv>(page);
  ui2_page_empty(32, 448);
  if (band_hits_y(58, 58 + 204 - 1)) ui2_pic_draw_name("press_note", 78, 58);
  if (band_hits_text(312, 19, 22))
    ui2_text_style(UI2_TS_EMPTY, "Scanning", 180, 312, 1, 348);
  if (band_hits_text(336, 16, 18)) {
    char num[24];
    char line[64];
    format_count(num, sizeof(num), app.scan.tracks);
    if (app.scan.tracks == 1u)
      snprintf(line, sizeof(line), "%s song found", num);
    else
      snprintf(line, sizeof(line), "%s songs found", num);
    ui2_text_style(UI2_TS_EMPTY_S, line, 180, 336, 1, 348);
  }
  if (band_hits_y(352, 352 + 16 - 1)) {
    ui2_nine("meter", 60, 352, 240, 16);
    const int fw = scan_fill_width(app.scan);
    if (fw > 0) ui2_nine("meter_fill", 60, 352, iclamp(fw, 20, 240), 16);
  }
  if (band_hits_y(392, 392 + 48 - 1))
    ui2_button_draw(UI2_BTN_SLATE, 80, 392, 200, "Cancel", st->pressed, 48);
}

void empty_no_card_draw(Ui2App &, Ui2Page &) {
  if (!band_hits_y(32, kH - 1)) return;  // page content starts under the 32 px bar
  ui2_page_empty(32, 448);
  if (band_hits_y(74, 74 + 176 - 1)) ui2_pic_draw_name("press_card", 92, 74);
  if (band_hits_text(312, 19, 22))
    ui2_text_style(UI2_TS_EMPTY, "No Memory Card", 180, 312, 1, 348);
  if (band_hits_text(336, 16, 18))
    ui2_text_style(UI2_TS_EMPTY_S, "Put in a card with music.", 180, 336, 1, 348);
  if (band_hits_text(355, 16, 18))
    ui2_text_style(UI2_TS_EMPTY_S, "It is read by itself.", 180, 355, 1, 348);
}

// ---------------------------------------------------------------------------
// Lock screen (optional page; UI2-SPEC v2 lock_screen)
// ---------------------------------------------------------------------------
// The 240 px cover is fetched in enter/update (may call hui_art on a cache
// miss) and cached in page priv; draw only reads the cached pixels.
// Ui2Page::priv is a byte array (alignment 1); keep the cache fields as bytes.
struct LockPriv {
  uint8_t art[4] = {};
  uint8_t px[sizeof(const uint16_t *)] = {};
  uint8_t has_px = 0;
  uint8_t primed = 0;
};
static_assert(sizeof(LockPriv) <= 1024, "LockPriv fits Ui2Page::priv");

void lock_sync_cover(Ui2App &app, Ui2Page &page, bool mark_dirty) {
  LockPriv *st = ui2_priv<LockPriv>(page);
  const uint32_t want = (app.has_track && app.tr.art) ? app.tr.art : 0;
  const uint16_t *px = want ? ui2_cover_get(app, want, 240) : nullptr;
  uint32_t old_art = 0;
  const uint16_t *old_px = nullptr;
  memcpy(&old_art, st->art, sizeof(old_art));
  if (st->has_px) memcpy(&old_px, st->px, sizeof(old_px));
  const bool changed = want != old_art || (px != nullptr) != (st->has_px != 0) || px != old_px;
  if (st->primed && changed && mark_dirty) ui2_app_dirty(app);
  memcpy(st->art, &want, sizeof(want));
  memcpy(st->px, &px, sizeof(px));
  st->has_px = px ? 1 : 0;
  st->primed = 1;
}

void lock_enter(Ui2App &app, Ui2Page &page) {
  LockPriv *st = ui2_priv<LockPriv>(page);
  *st = LockPriv{};
  lock_sync_cover(app, page, false);
}

void lock_update(Ui2App &app, Ui2Page &page, float dt) {
  (void)dt;
  lock_sync_cover(app, page, true);
}

void lock_draw(Ui2App &app, Ui2Page &page) {
  // np_dark (a blurred cover) is made per song on the player; the shipped
  // wall_graphite is the dark full-page backdrop when no blurred page exists.
  full_bg();

  if (band_hits_text(92, 76, 87)) {
    const char *clock = app.clock_buf[0] ? app.clock_buf : "9:41";
    ui2_text_style(UI2_TS_CLOCK, clock, 180, 92, 1, 300);
  }

  // cover_shadow is not shipped (widget helper is a safe no-op).
  if (band_hits_y(114, 114 + 268 - 1)) ui2_cover_shadow_draw(46, 114, 268);
  if (band_hits_y(128, 128 + 240 - 1)) {
    const LockPriv *st = ui2_priv<LockPriv>(page);
    uint32_t cached_art = 0;
    const uint16_t *cp = nullptr;
    memcpy(&cached_art, st->art, sizeof(cached_art));
    if (st->has_px) memcpy(&cp, st->px, sizeof(cp));
    bool drew_cover = false;
    if (app.has_track && app.tr.art && cp && cached_art == app.tr.art) {
      draw_raw_cover(cp, 240, 60, 128, 240, 240);
      drew_cover = true;
    }
    if (!drew_cover) {
      // Default record: cover_312 shipped whole; crop the 240 x 240 top-left.
      ui2_crop_draw("cover_312", 0, 0, 240, 240, 60, 128);
    }
  }

  if (band_hits_text(400, 19, 22)) {
    const char *title = (app.has_track && app.tr.title[0]) ? app.tr.title : "Amber Hour";
    ui2_text_style(UI2_TS_NP_TITLE, title, 180, 400, 1, 336);
  }
  if (band_hits_text(422, 16, 18)) {
    const char *artist = (app.has_track && app.tr.artist[0]) ? app.tr.artist : "Copper & Pine";
    ui2_text_style(UI2_TS_NP_SUB, artist, 180, 422, 1, 336);
  }
  if (band_hits_text(462, 16, 18))
    ui2_text_style(UI2_TS_NP_TIME, "Swipe to open", 180, 462, 1, 348);

  if (band_hits_y(8, 8 + 16 - 1)) {
    const int pct = battery_percent(app, 80);
    int bucket = ui2_battery_bucket(pct);
    if (!app.diag.battery_percent_ok && app.services.battery < 0) bucket = 80;
    const bool charging = (app.diag.battery_charging_ok && app.diag.battery_charging) ||
                          app.services.charging != 0;
    ui2_battery_draw_bucket_state(324, 8, true, bucket, charging);
  }
}

void lock_key(Ui2App &app, Ui2Page &, uint8_t mask) {
  // Press the power key again (or any key) to wake the last screen.
  if (mask) wake_previous(app);
}

// ---------------------------------------------------------------------------
// Screen ops tables
// ---------------------------------------------------------------------------
const Ui2ScreenOps kChargingOps = {charging_enter, charging_update, charging_draw, nullptr,
                                   charging_key, nullptr, charging_bar_tap, nullptr};
const Ui2ScreenOps kBatteryEmptyOps = {battery_empty_enter, nullptr, battery_empty_draw,
                                      nullptr, nullptr, nullptr, nullptr, nullptr};
const Ui2ScreenOps kEmptyLibraryOps = {empty_enter, empty_library_update, empty_library_draw,
                                      nullptr, nullptr, nullptr, nullptr, nullptr};
const Ui2ScreenOps kEmptyScanningOps = {empty_enter, empty_scanning_update, empty_scanning_draw,
                                       nullptr, nullptr, nullptr, nullptr, nullptr};
const Ui2ScreenOps kEmptyNoCardOps = {empty_enter, nullptr, empty_no_card_draw, nullptr, nullptr,
                                     nullptr, nullptr, nullptr};
const Ui2ScreenOps kLockOps = {lock_enter, lock_update, lock_draw, nullptr, lock_key, nullptr,
                              nullptr, nullptr};

int push_misc_screen(int screen) {
  Ui2App &app = ui2_app();
  Ui2Launch l;
  if (screen >= UI2_SCR_EMPTY_LIBRARY && screen <= UI2_SCR_EMPTY_NO_CARD)
    snprintf(l.title, sizeof(l.title), "%s", "Music");
  if (screen == UI2_SCR_EMPTY_SCANNING) hui_get_scan_status(&app.scan);
  return ui2_nav_push(screen, &l, false);
}

}  // namespace

// ---------------------------------------------------------------------------
// Group entry points (strong definitions)
// ---------------------------------------------------------------------------
const Ui2ScreenOps *ui2_group_misc_ops(int screen) {
  switch (screen) {
    case UI2_SCR_CHARGING: return &kChargingOps;
    case UI2_SCR_BATTERY_EMPTY: return &kBatteryEmptyOps;
    case UI2_SCR_EMPTY_LIBRARY: return &kEmptyLibraryOps;
    case UI2_SCR_EMPTY_SCANNING: return &kEmptyScanningOps;
    case UI2_SCR_EMPTY_NO_CARD: return &kEmptyNoCardOps;
    case UI2_SCR_LOCK: return &kLockOps;
    default: return nullptr;
  }
}

void ui2_group_misc_tick(Ui2App &, float) {}

int ui2_group_misc_test_state(Ui2App &, const char *name) {
  if (!name) return -1;
  if (strcmp(name, "charging") == 0 || strcmp(name, "charge") == 0 ||
      strcmp(name, "charging_page") == 0 || strcmp(name, "charge_page") == 0)
    return push_misc_screen(UI2_SCR_CHARGING);
  if (strcmp(name, "battery_empty") == 0 || strcmp(name, "battery_empty_page") == 0)
    return push_misc_screen(UI2_SCR_BATTERY_EMPTY);
  if (strcmp(name, "empty_library") == 0 || strcmp(name, "empty_library_page") == 0)
    return push_misc_screen(UI2_SCR_EMPTY_LIBRARY);
  if (strcmp(name, "empty_scanning") == 0 || strcmp(name, "empty_scan") == 0 ||
      strcmp(name, "empty_scanning_page") == 0)
    return push_misc_screen(UI2_SCR_EMPTY_SCANNING);
  if (strcmp(name, "empty_no_card") == 0 || strcmp(name, "empty_card") == 0 ||
      strcmp(name, "no_card") == 0)
    return push_misc_screen(UI2_SCR_EMPTY_NO_CARD);
  if (strcmp(name, "lock") == 0 || strcmp(name, "lock_screen") == 0 ||
      strcmp(name, "lock_page") == 0)
    return push_misc_screen(UI2_SCR_LOCK);
  return -1;
}
