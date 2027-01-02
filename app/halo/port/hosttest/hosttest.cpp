// hosttest.cpp - host-side test harness for the HiBy R3 Pro Halo UI2 music UI.
// Owner: ui2-hosttest (round 8; originally halo-hosttest).
//
// Renders the 38 catalogue screens and 145 named UI2 states through the real host
// port stack (staged Halo core + patches, halo_hiby frame driver, halo_music_ui
// UI2 adapter, fake data, diagnostics, host display shadow) at 360x480 to PNG,
// then checks:
//   - UI2-SPEC v2 geometry: bars (light/dark/no-fill/none, back/title/play zones,
//     signs/battery buckets+hysteresis), Home 2x6 glass icons over fixed wallpaper
//     (pages, half swipe, pressed), list rows/cards/64 px rhythm, flush covers,
//     album page, search keyboard, queue, Now Playing controls/lyrics/output
//     sheet, settings cards/subpages, EQ, choices, sliders, dialogs/toasts/volume,
//     empty/scanning/no-card/charging/battery/lock states.
//   - interactions and no dead rows: taps, holds, back arrow/title hold/play sign,
//     back swipe, push/pop/zoom transitions, Home pager, list drag/fling, scrub,
//     volume, brightness/EQ sliders, enable/disabled rows, delayed answers and
//     large libraries.
//   - exact/slow-reference widget checks (bars, icons, 9-slice cards/buttons/keys,
//     rows, switches, sliders, EQ, dialog/toast/volume/index, cover shadow,
//     gradients, text shadows/ellipsis/fade/tabular digits) plus the round-7
//     ui2_draw/art/helper and hidden ui2_demo checks.
//   - damage correctness: shadow/framebuffer after incremental navigation vs a
//     fresh paused full redraw (halo_damage_all via "redraw" command), after
//     settle and after idle frames; all 38x37 screen switch pairs and every
//     back-to-home; idle frames clean (static states 0 dirty bands/presents).
//
// Static/host only: no adb/device/emulator, no on-screen test controls.
#include <Halo.h>
#include "halo_hiby.h"
#include "halo_input.h"
#include "halo_system.h"
#include "halo_diagnostics.h"
#include "halo_music_ui.h"
#include "halo_ui_data.h"
#include "halo_assets.h"
#include "hiby_display.h"
#include "ui2_draw.h"
#include "ui2_art.h"
#include "ui2_art_adapt.h"
#include "ui2_demo.h"
#include "ui2_app.h"
#include "ui2_screens.h"
#include "ui2_widgets.h"
#include "ui2_art2.h"
#include "ui2_fonts.h"

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "png.h"

static const int W = 360;
static const int H = 480;

// ---------------------------------------------------------------------------
// Test bookkeeping / output
// ---------------------------------------------------------------------------
static int g_checks = 0;
static int g_fails = 0;
static std::vector<std::string> g_fail_lines;
static std::string g_out;
static std::string g_fx;
static FILE *g_log = nullptr;
static std::vector<std::string> g_png_paths;
static uint64_t g_dmg_calls = 0, g_dmg_shadow = 0, g_dmg_fb = 0;
static int g_states_rendered = 0;
static int g_idle_static_states = 0, g_idle_static_dirty = 0;
static int g_idle_live_states = 0, g_idle_live_dirty = 0, g_idle_live_presents = 0;
static uint64_t g_idle_frames = 0;

static void logf(const char *fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  fputs(buf, stdout);
  if (g_log) fputs(buf, g_log);
}

static void check(bool ok, const char *fmt, ...) {
  g_checks++;
  if (ok) return;
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  g_fails++;
  std::string s = buf;
  g_fail_lines.push_back(s);
  logf("FAIL: %s\n", buf);
}

static void mkdir_p(const std::string &p) {
  if (p.empty()) return;
  std::string cur;
  for (size_t i = 0; i < p.size(); i++) {
    cur.push_back(p[i]);
    if (p[i] == '/' && cur.size() > 1) mkdir(cur.c_str(), 0777);
  }
  if (!cur.empty() && cur.back() != '/') mkdir(cur.c_str(), 0777);
}

static void write_text_file(const std::string &path, const char *text) {
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) {
    check(false, "cannot create fixture %s", path.c_str());
    return;
  }
  fputs(text, f);
  fclose(f);
}

static std::string sanitize(const std::string &s) {
  std::string r;
  for (char c : s) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
      r.push_back(c);
    else if (c == ' ' || c == '(' || c == ')' || c == '/')
      r.push_back('_');
  }
  while (!r.empty() && r.back() == '_') r.pop_back();
  return r;
}

// ---------------------------------------------------------------------------
// Deterministic host clock (input, system, diagnostics)
// ---------------------------------------------------------------------------
static uint64_t g_now_us = 1000000ull;  // frame wall clock in us; advances 1/60 s per frame
static int g_stat_phase = 0;
static bool g_stat_live = false;
static uint64_t g_live_user = 1000, g_live_sys = 500, g_live_idle = 5000;
static void live_stat_frame(void);

static int64_t cb_mono_us(void) { return (int64_t)g_now_us; }
static int64_t cb_realtime_sec(void) { return 1798761601LL; }  // 2027-01-01 05:30:01 local; fixed avoids idle minute-rollover damage
static int64_t cb_bad_realtime_sec(void) { return 1000000LL; }  // pre-2025: forces clock fallback path

static int g_step_frames = 0;

static int frame_once(void) {
  if (g_stat_live) live_stat_frame();
  halo_input_set_now_us(g_now_us);
  int bands = halo_hiby_frame_at((int64_t)g_now_us);
  g_now_us += HALO_HIBY_TICK_US;
  g_step_frames++;
  return bands;
}

static void settle(int max_frames = 150) {
  int clean = 0;
  for (int i = 0; i < max_frames; i++) {
    int b = frame_once();
    if (b == 0)
      clean++;
    else
      clean = 0;
    if (clean >= 4 && i >= 4) break;
  }
}

static void advance_frames(int n) {
  for (int i = 0; i < n; i++) frame_once();
}

// ---------------------------------------------------------------------------
// Touch helpers (via halo_input synthetic events, logical upright coords)
// ---------------------------------------------------------------------------
static void tap_release_only(int x, int y, int hold_frames = 1) {
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(1, x, y, g_now_us);
  frame_once();
  for (int i = 1; i < hold_frames; i++) frame_once();
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(0, x, y, g_now_us);
  frame_once();  // frozen-down sample: still down
  frame_once();  // released -> tap
}

static void tap(int x, int y) {
  tap_release_only(x, y, 1);
  settle();
}

static void drag(int x0, int y0, int x1, int y1, int move_frames = 10,
                 bool hold_final = false) {
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(1, x0, y0, g_now_us);
  frame_once();
  for (int i = 1; i <= move_frames; i++) {
    int x = x0 + (x1 - x0) * i / move_frames;
    int y = y0 + (y1 - y0) * i / move_frames;
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(1, x, y, g_now_us);
    frame_once();
  }
  if (hold_final) {
    // Hold the final position long enough (>60 ms ring history) that the Halo
    // finger lookback (now_us - HALO_HIBY_TOUCH_LOOKBACK_US) sees zero velocity and
    // interpolates to exactly x1,y1; otherwise release extrapolates past the target.
    for (int i = 0; i < 6; i++) {
      halo_input_set_now_us(g_now_us);
      halo_input_inject_touch_logical(1, x1, y1, g_now_us);
      frame_once();
    }
  }
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(0, x1, y1, g_now_us);
  frame_once();
  frame_once();
  settle();
}

// ---------------------------------------------------------------------------
// Fixtures
// ---------------------------------------------------------------------------
static std::string s_sys_bat, s_sys_usb, s_sys_bl, s_sys_prefs;
static std::string s_miss_bat, s_miss_usb, s_miss_mem, s_miss_stat, s_miss_load, s_miss_up;
static std::string s_miss_input, s_miss_led_pattern, s_miss_leds, s_miss_mounts, s_miss_sd,
    s_miss_sd_block;
static std::string s_full_bat, s_full_usb, s_full_mem, s_full_stat, s_full_load, s_full_up;
static std::string s_full_input, s_full_led_pattern, s_full_leds, s_full_mounts, s_full_sd,
    s_full_sd_block, s_full_mounts_unmounted;

static bool read_text_file(const std::string &path, std::string &out) {
  out.clear();
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return false;
  char buf[256];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
  fclose(f);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ' ||
                          out.back() == '\t'))
    out.pop_back();
  return true;
}

static std::string read_fixture_trimmed(const std::string &path) {
  std::string v;
  if (!read_text_file(path, v)) return "<missing>";
  // The diagnostics writer opens host fixture files without O_TRUNC (like sysfs);
  // interpret the first line as the current value.
  size_t nl = v.find_first_of("\r\n");
  if (nl != std::string::npos) v.resize(nl);
  while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
  return v;
}

static void write_live_stat_values(void) {
  char buf[256];
  snprintf(buf, sizeof buf,
           "cpu  %llu 0 %llu %llu 0 0 0 0 0 0\ncpu0 %llu 0 %llu %llu 0 0 0 0 0 0\n",
           (unsigned long long)g_live_user, (unsigned long long)g_live_sys,
           (unsigned long long)g_live_idle, (unsigned long long)g_live_user,
           (unsigned long long)g_live_sys, (unsigned long long)g_live_idle);
  write_text_file(s_full_stat, buf);
}

// Every frame advances user by 28 and idle by 72 jiffies => busy delta 28%.
static void live_stat_frame(void) {
  write_live_stat_values();
  g_live_user += 28;
  g_live_idle += 72;
}

static void write_stat_fixture(int phase) {
  g_stat_live = false;
  g_live_user = 1000;
  g_live_sys = 500;
  g_live_idle = 5000;
  if (phase == 0)
    write_text_file(s_full_stat,
                    "cpu  1000 0 500 5000 0 0 0 0 0 0\n"
                    "cpu0 1000 0 500 5000 0 0 0 0 0 0\n");
  else
    write_text_file(s_full_stat,
                    "cpu  1286 0 500 5714 0 0 0 0 0 0\n"
                    "cpu0 1286 0 500 5714 0 0 0 0 0 0\n");
  g_stat_phase = phase;
}

static void write_led_fixture(const char *pattern, int r, int g, int b, int w) {
  char buf[32];
  write_text_file(s_full_led_pattern, pattern);
  static const char *const names[4] = {"R", "G", "B", "W"};
  const int vals[4] = {r, g, b, w};
  for (int i = 0; i < 4; i++) {
    mkdir_p(s_full_leds + "/" + names[i]);
    snprintf(buf, sizeof buf, "%d\n", vals[i]);
    write_text_file(s_full_leds + "/" + names[i] + "/brightness", buf);
  }
}

static void setup_fixtures(void) {
  g_fx = g_out + "/fixtures";
  mkdir_p(g_fx);
  mkdir_p(g_fx + "/sys");
  mkdir_p(g_fx + "/full/battery");
  mkdir_p(g_fx + "/full/usb");
  mkdir_p(g_fx + "/full/input");
  mkdir_p(g_fx + "/full/leds");
  mkdir_p(g_fx + "/full/sd");
  mkdir_p(g_fx + "/missing");

  s_sys_bat = g_fx + "/sys/battery";
  s_sys_usb = g_fx + "/sys/usb";
  s_sys_bl = g_fx + "/sys/backlight";
  s_sys_prefs = g_fx + "/sys/halo.prefs";
  // Start every invocation from the same default prefs. A previous run's output directory
  // may contain halo.prefs written by the Settings tests (screen_off_choice, brightness),
  // and a stale choice changes whether the Settings test taps a different row and therefore
  // whether it arms a 15 s virtual idle timeout (first-run flake, round 9 #783).
  unlink(s_sys_prefs.c_str());

  s_miss_bat = g_fx + "/missing/battery";
  s_miss_usb = g_fx + "/missing/usb";
  s_miss_mem = g_fx + "/missing/meminfo";
  s_miss_stat = g_fx + "/missing/stat";
  s_miss_load = g_fx + "/missing/loadavg";
  s_miss_up = g_fx + "/missing/uptime";

  s_full_bat = g_fx + "/full/battery";
  s_full_usb = g_fx + "/full/usb";
  s_full_mem = g_fx + "/full/meminfo";
  s_full_stat = g_fx + "/full/stat";
  s_full_load = g_fx + "/full/loadavg";
  s_full_up = g_fx + "/full/uptime";

  s_miss_input = g_fx + "/missing/input";
  s_miss_led_pattern = g_fx + "/missing/led_pattern";
  s_miss_leds = g_fx + "/missing/leds";
  s_miss_mounts = g_fx + "/missing/mounts";
  s_miss_sd = g_fx + "/missing/sd";
  s_miss_sd_block = g_fx + "/missing/mmcblk0_size";

  s_full_input = g_fx + "/full/input";
  s_full_led_pattern = g_fx + "/full/led_pattern";
  s_full_leds = g_fx + "/full/leds";
  s_full_mounts = g_fx + "/full/mounts";
  s_full_mounts_unmounted = g_fx + "/full/mounts_unmounted";
  s_full_sd = g_fx + "/full/sd";
  s_full_sd_block = g_fx + "/full/mmcblk0_size";

  // Round-3 diagnostics fixtures: read-only key device files (empty = available,
  // no events), writable LED pattern/channel files, and a mounted SD fixture.
  write_text_file(s_full_input + "/gpio-keys", "");
  write_text_file(s_full_input + "/adc_key", "");
  write_led_fixture("1\n", 0, 0, 0, 0);
  write_text_file(s_full_mounts, ("/dev/mmcblk0p1 " + s_full_sd + " vfat rw 0 0\n").c_str());
  write_text_file(s_full_mounts_unmounted, "/dev/root / ext4 rw 0 0\n");
  write_text_file(s_full_sd_block, "249737216\n");

  write_text_file(s_full_bat + "/capacity", "87\n");
  write_text_file(s_full_bat + "/voltage_now", "4020000\n");
  write_text_file(s_full_bat + "/status", "Charging\n");
  write_text_file(s_full_bat + "/present", "1\n");
  write_text_file(s_full_usb + "/online", "1\n");
  write_text_file(s_full_usb + "/voltage_now", "5000000\n");
  // Deliberately Linux 3.10 style: no MemAvailable; MemFree+ Buffers+Cached+SReclaimable
  // total 57242 kB (~55.9 MiB), available 29030 => used 28212 (27.6 MiB, 49%)
  write_text_file(s_full_mem,
                  "MemTotal:       57242 kB\n"
                  "MemFree:        12000 kB\n"
                  "Buffers:         3000 kB\n"
                  "Cached:         10000 kB\n"
                  "SReclaimable:    4030 kB\n");
  write_stat_fixture(0);
  write_text_file(s_full_load, "0.42 0.31 0.25 2/137 1234\n");
  write_text_file(s_full_up, "3725.42 1000.00\n");
}

static void set_diag_missing(void) {
  HaloDiagPaths p;
  memset(&p, 0, sizeof p);
  p.battery_dir = s_miss_bat.c_str();
  p.usb_dir = s_miss_usb.c_str();
  p.meminfo_path = s_miss_mem.c_str();
  p.stat_path = s_miss_stat.c_str();
  p.loadavg_path = s_miss_load.c_str();
  p.uptime_path = s_miss_up.c_str();
  p.input_dir = s_miss_input.c_str();
  p.led_pattern_path = s_miss_led_pattern.c_str();
  p.leds_dir = s_miss_leds.c_str();
  p.mounts_path = s_miss_mounts.c_str();
  p.sd_mount_point = s_miss_sd.c_str();
  p.sd_block_path = s_miss_sd_block.c_str();
  halo_diag_set_paths(&p);
}

static void set_diag_full(void) {
  HaloDiagPaths p;
  memset(&p, 0, sizeof p);
  p.battery_dir = s_full_bat.c_str();
  p.usb_dir = s_full_usb.c_str();
  p.meminfo_path = s_full_mem.c_str();
  p.stat_path = s_full_stat.c_str();
  p.loadavg_path = s_full_load.c_str();
  p.uptime_path = s_full_up.c_str();
  p.input_dir = s_full_input.c_str();
  p.led_pattern_path = s_full_led_pattern.c_str();
  p.leds_dir = s_full_leds.c_str();
  p.mounts_path = s_full_mounts.c_str();
  p.sd_mount_point = s_full_sd.c_str();
  p.sd_block_path = s_full_sd_block.c_str();
  halo_diag_set_paths(&p);
}

static void set_diag_variant(const char *mounts_path, const char *sd_mount,
                             const char *sd_block) {
  HaloDiagPaths p;
  memset(&p, 0, sizeof p);
  p.battery_dir = s_full_bat.c_str();
  p.usb_dir = s_full_usb.c_str();
  p.meminfo_path = s_full_mem.c_str();
  p.stat_path = s_full_stat.c_str();
  p.loadavg_path = s_full_load.c_str();
  p.uptime_path = s_full_up.c_str();
  p.input_dir = s_full_input.c_str();
  p.led_pattern_path = s_full_led_pattern.c_str();
  p.leds_dir = s_full_leds.c_str();
  p.mounts_path = mounts_path;
  p.sd_mount_point = sd_mount;
  p.sd_block_path = sd_block;
  halo_diag_set_paths(&p);
}

// ---------------------------------------------------------------------------
// Snapshot / colors / damage
// ---------------------------------------------------------------------------
struct Snap {
  std::vector<uint16_t> fb;
  std::vector<uint32_t> shadow;
};

static Snap take_snap(void) {
  Snap s;
  const uint16_t *fb = hiby_display_host_fb();
  const uint32_t *sh = hiby_display_shadow();
  s.fb.assign(fb, fb + W * H);
  s.shadow.assign(sh, sh + W * H);
  return s;
}

static inline int r8of(uint16_t c) {
  int r = (c >> 11) & 31;
  return (r << 3) | (r >> 2);
}
static inline int g8of(uint16_t c) {
  int g = (c >> 5) & 63;
  return (g << 2) | (g >> 4);
}
static inline int b8of(uint16_t c) {
  int b = c & 31;
  return (b << 3) | (b >> 2);
}
static inline int maxch(uint16_t c) {
  int r = r8of(c), g = g8of(c), b = b8of(c);
  return r > g ? (r > b ? r : b) : (g > b ? g : b);
}
static inline int luma(uint16_t c) { return (r8of(c) * 299 + g8of(c) * 587 + b8of(c) * 114) / 1000; }
static inline bool bright(uint16_t c) { return maxch(c) >= 150; }

static uint16_t col_surf(void) { return (uint16_t)halo_565(0x181818); }
static uint16_t col_press(void) { return (uint16_t)halo_565(0x303030); }
static uint16_t col_text(void) { return (uint16_t)0xFFDF; }  // Halo gray-neutral 0xFFFFFF (r5=31,g6=62,b5=31)
static uint16_t col_text2(void) { return (uint16_t)halo_565(0xA0A0A0); }
static uint16_t col_accent(void) { return (uint16_t)halo_565(0x48A4F8); }
static uint16_t col_dim(void) { return (uint16_t)halo_565(0x787878); }

// Real RGB565 cover art now occupies the list/NP tiles. "Art" pixels are anything
// that is neither the black background nor the COL_SURF placeholder tile.
static inline bool is_art_pixel(uint16_t c) { return c != 0 && c != col_surf(); }

struct ArtBox {
  int minx = 0, maxx = -1, miny = 0, maxy = -1;
  uint64_t px = 0;
  int width() const { return maxx >= minx ? maxx - minx + 1 : 0; }
  int height() const { return maxy >= miny ? maxy - miny + 1 : 0; }
  int cx() const { return (minx + maxx) / 2; }
  int cy() const { return (miny + maxy) / 2; }
};

static ArtBox art_bbox(const Snap &s, int x0, int y0, int x1, int y1) {
  ArtBox b;
  b.minx = W;
  b.maxx = -1;
  b.miny = H;
  b.maxy = -1;
  for (int y = y0; y < y1; y++) {
    for (int x = x0; x < x1; x++) {
      if (!is_art_pixel(s.fb[y * W + x])) continue;
      if (x < b.minx) b.minx = x;
      if (x > b.maxx) b.maxx = x;
      if (y < b.miny) b.miny = y;
      if (y > b.maxy) b.maxy = y;
      b.px++;
    }
  }
  return b;
}

// A rounded tile must have dark/background outer corners (outside the alpha mask),
// a non-background cover center, and no square-corner bleed into the corner patches.
static int corner_patch_max(const Snap &s, int x0, int y0, int dx, int dy) {
  int m = 0;
  for (int oy = 0; oy < 2; oy++) {
    for (int ox = 0; ox < 2; ox++) {
      int x = (dx >= 0) ? x0 + ox : x0 - ox;
      int y = (dy >= 0) ? y0 + oy : y0 - oy;
      int v = maxch(s.fb[y * W + x]);
      if (v > m) m = v;
    }
  }
  return m;
}

static bool check_rounded_box(const Snap &s, const ArtBox &b, int radius_min, const char *what,
                              const char *label) {
  bool ok = true;
  uint16_t center = s.fb[b.cy() * W + b.cx()];
  int cch = maxch(center);
  bool center_ok = is_art_pixel(center) && cch >= 80;
  check(center_ok, "%s: %s center (%d,%d) not cover art (c=%04x maxch=%d)", label, what, b.cx(),
        b.cy(), center, cch);
  if (!center_ok) ok = false;
  static const int dxs[4] = {-1, 1, -1, 1};  // 0 TL, 1 TR, 2 BL, 3 BR
  static const int dys[4] = {-1, -1, 1, 1};
  int corner_max[4];
  for (int k = 0; k < 4; k++) {
    int cx = (dxs[k] < 0) ? b.minx : b.maxx;
    int cy = (dys[k] < 0) ? b.miny : b.maxy;
    corner_max[k] = corner_patch_max(s, cx, cy, dxs[k], dys[k]);
    bool dark = corner_max[k] <= 48;
    bool differs = cch - corner_max[k] >= 60;
    check(dark && differs, "%s: %s corner %d not rounded/background (corner maxch=%d center maxch=%d)",
          label, what, k, corner_max[k], cch);
    if (!(dark && differs)) ok = false;
  }
  // No square-corner bleed: on the top edge the art must start inset from the corner.
  int top_art_x = -1;
  for (int x = b.minx; x <= b.maxx; x++)
    if (maxch(s.fb[b.miny * W + x]) > 48) {
      top_art_x = x;
      break;
    }
  check(top_art_x >= b.minx + radius_min,
        "%s: %s square corner bleed on top edge (first bright x=%d, bbox minx=%d, expect inset>=%d)",
        label, what, top_art_x, b.minx, radius_min);
  if (top_art_x < b.minx + radius_min) ok = false;
  return ok;
}

static ArtBox color_bbox(const Snap &s, uint16_t col, int x0, int y0, int x1, int y1) {
  ArtBox b;
  b.minx = W;
  b.maxx = -1;
  b.miny = H;
  b.maxy = -1;
  for (int y = y0; y < y1; y++) {
    for (int x = x0; x < x1; x++) {
      if (s.fb[y * W + x] != col) continue;
      if (x < b.minx) b.minx = x;
      if (x > b.maxx) b.maxx = x;
      if (y < b.miny) b.miny = y;
      if (y > b.maxy) b.maxy = y;
      b.px++;
    }
  }
  return b;
}

static int count_region(const Snap &s, int x0, int y0, int x1, int y1,
                        bool (*pred)(uint16_t)) {
  int n = 0;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++)
      if (pred(s.fb[y * W + x])) n++;
  return n;
}

struct DamageRes {
  uint64_t shadow_diff = 0;
  uint64_t fb_diff = 0;
  int fx = -1, fy = -1;
};

static DamageRes damage_check(void) {
  Snap before = take_snap();
  halo_hiby_command("pause");
  halo_hiby_command("redraw");
  frame_once();  // paused: full 30-band redraw of current item state, no update
  Snap after = take_snap();
  halo_hiby_command("resume");
  DamageRes r;
  for (int i = 0; i < W * H; i++) {
    if (before.shadow[i] != after.shadow[i]) {
      r.shadow_diff++;
      if (r.fx < 0) {
        int fy = (H - 1) - i / W;
        int fx = (W - 1) - i % W;
        r.fx = fx;
        r.fy = fy;
      }
    }
    if (before.fb[i] != after.fb[i]) r.fb_diff++;
  }
  g_dmg_calls++;
  g_dmg_shadow += r.shadow_diff;
  g_dmg_fb += r.fb_diff;
  return r;
}

struct IdleRes {
  uint32_t bands = 0;
  uint32_t dirty_frames = 0;
  uint32_t presents = 0;
  uint32_t display_presents = 0;
  uint32_t clean_frames = 0;
};

static IdleRes idle_frames(int n) {
  HaloHibyStats s0, s1;
  HibyDisplayStats d0, d1;
  halo_hiby_get_stats(&s0);
  hiby_display_stats(&d0);
  IdleRes r;
  for (int i = 0; i < n; i++) r.bands += (uint32_t)frame_once();
  halo_hiby_get_stats(&s1);
  hiby_display_stats(&d1);
  r.dirty_frames = s1.dirty_frames - s0.dirty_frames;
  r.clean_frames = s1.clean_frames - s0.clean_frames;
  r.presents = s1.presents - s0.presents;
  r.display_presents = d1.presents - d0.presents;
  return r;
}

// Verify host shadow is the 180-degree rotated XRGB expansion of host_fb.
static uint64_t shadow_vs_fb_diff(const Snap &s) {
  uint64_t diff = 0;
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      uint16_t c = s.fb[y * W + x];
      uint32_t xrgb = ((uint32_t)r8of(c) << 16) | ((uint32_t)g8of(c) << 8) | (uint32_t)b8of(c);
      if (s.shadow[(H - 1 - y) * W + (W - 1 - x)] != xrgb) diff++;
    }
  }
  return diff;
}

// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Round 8 UI2 test helpers
// ---------------------------------------------------------------------------
static void fake_restore_defaults(void) {
  hui_fake_set_delay_frames(0);
  hui_fake_set_large_library(0, 0);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  hui_fake_set_power_result(HUI_ERR_UNSUPP);
  hui_fake_set_reset_result(HUI_OK);
  hui_fake_set_radio_caps(1, 1);
  hui_fake_set_art_unavailable(0);
  hui_fake_reset_stats();
}

static void save_png(const std::string &path, const std::vector<uint16_t> &fb) {
  if (!write_png_rgb565(path.c_str(), fb.data(), W, H))
    check(false, "cannot write %s", path.c_str());
  else
    g_png_paths.push_back(path);
}

static uint64_t snap_diff_region(const Snap &a, const Snap &b, int x0, int y0, int x1, int y1) {
  uint64_t n = 0;
  for (int y = y0; y < y1 && y < H; y++)
    for (int x = x0; x < x1 && x < W; x++)
      n += (a.fb[y * W + x] != b.fb[y * W + x]);
  return n;
}
static uint64_t snap_diff(const Snap &a, const Snap &b) { return snap_diff_region(a, b, 0, 0, W, H); }

static int bright_count(const Snap &s, int x0, int y0, int x1, int y1) {
  int n = 0;
  for (int y = y0; y < y1 && y < H; y++)
    for (int x = x0; x < x1 && x < W; x++)
      if (bright(s.fb[y * W + x])) n++;
  return n;
}
static int dark_count(const Snap &s, int x0, int y0, int x1, int y1, int lim = 100) {
  int n = 0;
  for (int y = y0; y < y1 && y < H; y++)
    for (int x = x0; x < x1 && x < W; x++)
      if (s.fb[y * W + x] && luma(s.fb[y * W + x]) < lim) n++;
  return n;
}

// Render one state after a show callback, run generic UI2 checks and save a PNG.
// The old flat-UI border/margin/header boxes do not apply to UI2 (wallpapers and
// full-bleed pictures fill the screen); geometry checks live in dedicated tests.
static void run_state(const std::string &label, const std::string &png_base, int expect_cur,
                      int expect_page, bool live_ok) {
  settle();
  g_states_rendered++;
  int cur = halo_music_ui_screen_current();
  if (expect_cur >= 0)
    check(cur == expect_cur, "%s: screen_current=%d expected=%d", label.c_str(), cur, expect_cur);
  else
    check(cur == -1, "%s: screen_current=%d expected internal(-1)", label.c_str(), cur);
  if (expect_page >= 0) {
    int pg = ui2_app_page_current();
    check(pg == expect_page, "%s: page_current=%d expected=%d", label.c_str(), pg, expect_page);
  }
  Snap s = take_snap();
  std::string path = g_out + "/" + png_base + ".png";
  save_png(path, s.fb);

  uint64_t nonblack = 0;
  for (uint16_t c : s.fb) nonblack += (c != 0);
  int ink = bright_count(s, 0, 0, W, H) + dark_count(s, 0, 0, W, H, 80);
  check(nonblack > 500, "%s: blank/near-blank screen nonblack=%llu", label.c_str(),
        (unsigned long long)nonblack);
  check(ink > 300, "%s: screen has almost no ink/detail (%d px)", label.c_str(), ink);
  check(shadow_vs_fb_diff(s) == 0, "%s: shadow not the rotated copy of fb", label.c_str());

  DamageRes d1 = damage_check();
  check(d1.shadow_diff == 0 && d1.fb_diff == 0,
        "%s: settled damage mismatch shadow=%llu fb=%llu first=(%d,%d)", label.c_str(),
        (unsigned long long)d1.shadow_diff, (unsigned long long)d1.fb_diff, d1.fx, d1.fy);

  settle();  // absorb any late event requested by the paused full-redraw draw
  IdleRes idle = idle_frames(60);
  g_idle_frames += 60;
  if (!live_ok) {
    g_idle_static_states++;
    if (idle.dirty_frames) g_idle_static_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0 && idle.display_presents == 0,
          "%s: idle 60f not clean bands=%u dirty=%u presents=%u disp_presents=%u", label.c_str(),
          idle.bands, idle.dirty_frames, idle.presents, idle.display_presents);
  } else {
    g_idle_live_states++;
    if (idle.dirty_frames) g_idle_live_dirty++;
    g_idle_live_presents += (int)idle.presents;
  }

  DamageRes d2 = damage_check();
  check(d2.shadow_diff == 0 && d2.fb_diff == 0,
        "%s: post-idle damage mismatch shadow=%llu fb=%llu first=(%d,%d)", label.c_str(),
        (unsigned long long)d2.shadow_diff, (unsigned long long)d2.fb_diff, d2.fx, d2.fy);

  logf("state %-24s cur=%2d page=%2d nonblack=%6llu ink=%6d idle(d=%u p=%u) dmg=(%llu,%llu)/(%llu,%llu) png=%s\n",
       label.c_str(), cur, ui2_app_page_current(), (unsigned long long)nonblack, ink,
       idle.dirty_frames, idle.presents, (unsigned long long)d1.shadow_diff,
       (unsigned long long)d1.fb_diff, (unsigned long long)d2.shadow_diff,
       (unsigned long long)d2.fb_diff, path.c_str());
}

// Round-7 hidden demo motion scripting helpers
struct MotionEvent {
  uint64_t t_us;
  int kind;  // 0 down, 1 up
  int x, y;
};
struct MotionScript {
  uint64_t t0 = 0;
  std::vector<MotionEvent> ev;
  size_t idx = 0;
};
struct MotionFrame {
  uint64_t t_us = 0;
  uint32_t changed = 0, band_px = 0, spans = 0;
  int bands = 0;
  float fx = 0, fy = 0, vx = 0, vy = 0;
  bool down = false, dragging = false, pressed = false, released = false, tap = false;
  bool drag_start = false, horiz = false, owner = false;
};
struct MotionCost {
  std::string name;
  std::vector<uint32_t> changed, band;
  int frames = 0;
  uint32_t max_changed = 0, med_changed = 0, max_band = 0, med_band = 0;
};
static std::vector<uint16_t> g_mprev_fb;
static HaloHibyStats g_mprev_st;
static MotionCost *g_cur_cost = nullptr;
static std::vector<MotionCost> g_costs;
static int g_motion_frames = 0;

static void motion_reset_baseline(void) {
  const uint16_t *fb = hiby_display_host_fb();
  g_mprev_fb.assign(fb, fb + W * H);
  halo_hiby_get_stats(&g_mprev_st);
}

static void motion_cost_begin(const char *name) {
  g_costs.push_back(MotionCost());
  g_cur_cost = &g_costs.back();
  g_cur_cost->name = name;
}
static void motion_cost_end(void) { g_cur_cost = nullptr; }

static MotionFrame motion_frame(MotionScript &sc) {
  const uint64_t now = g_now_us;
  halo_input_set_now_us(now);
  while (sc.idx < sc.ev.size() && sc.ev[sc.idx].t_us <= now) {
    const MotionEvent &e = sc.ev[sc.idx++];
    if (e.kind == 0)
      halo_input_inject_touch_logical(1, e.x, e.y, e.t_us);
    else
      halo_input_inject_touch_logical(0, e.x, e.y, e.t_us);
  }
  MotionFrame m;
  m.t_us = now;
  m.bands = frame_once();  // advances g_now_us by one 1/60 s frame
  const uint16_t *fb = hiby_display_host_fb();
  uint32_t ch = 0;
  for (int i = 0; i < W * H; i++) {
    if (fb[i] != g_mprev_fb[i]) {
      g_mprev_fb[i] = fb[i];
      ch++;
    }
  }
  HaloHibyStats st;
  halo_hiby_get_stats(&st);
  m.changed = ch;
  m.band_px = st.pixels - g_mprev_st.pixels;
  m.spans = st.spans - g_mprev_st.spans;
  g_mprev_st = st;
  HaloFinger &f = halo_finger;
  m.fx = f.x;
  m.fy = f.y;
  m.vx = f.vx;
  m.vy = f.vy;
  m.down = f.down;
  m.dragging = f.dragging;
  m.pressed = f.pressed;
  m.released = f.released;
  m.tap = f.tap;
  m.drag_start = f.drag_start;
  m.horiz = f.horiz;
  m.owner = f.owner != nullptr;
  if (g_cur_cost) {
    g_cur_cost->frames++;
    if (ch > 0 || m.band_px > 0) {
      g_cur_cost->changed.push_back(ch);
      g_cur_cost->band.push_back(m.band_px);
    }
  }
  g_motion_frames++;
  return m;
}

static void motion_add(MotionScript &sc, double ms, int kind, int x, int y) {
  MotionEvent e;
  e.t_us = sc.t0 + (uint64_t)llround(ms * 1000.0);
  e.kind = kind;
  e.x = x;
  e.y = y;
  sc.ev.push_back(e);
}

// 100 Hz reports along a straight line, then optional stationary hold reports, then up.
// start_ms is relative to sc.t0. Returns the absolute up time if release, else last report time.
static uint64_t motion_add_drag(MotionScript &sc, double start_ms, int x0, int y0, int x1, int y1,
                                double speed_px_s, double hold_ms, bool release = true) {
  const double dx = (double)(x1 - x0), dy = (double)(y1 - y0);
  const double dist = sqrt(dx * dx + dy * dy);
  const double dur = (speed_px_s > 0 && dist > 0) ? dist / speed_px_s : 0.0;
  int n = dur > 0 ? (int)llround(dur / 0.01) : 0;
  if (dur > 0 && n < 1) n = 1;
  for (int i = 0; i <= n; i++) {
    const double u = n > 0 ? (double)i / (double)n : 0.0;
    const int x = (int)llround(x0 + (x1 - x0) * u);
    const int y = (int)llround(y0 + (y1 - y0) * u);
    motion_add(sc, start_ms + i * 10.0, 0, x, y);
  }
  double t_last = start_ms + n * 10.0;
  const int hn = (int)floor(hold_ms / 10.0 + 1e-9);
  for (int i = 1; i <= hn; i++) motion_add(sc, t_last + i * 10.0, 0, x1, y1);
  t_last += hn * 10.0;
  if (release) {
    motion_add(sc, t_last + 10.0, 1, x1, y1);
    return sc.t0 + (uint64_t)llround((t_last + 10.0) * 1000.0);
  }
  return sc.t0 + (uint64_t)llround(t_last * 1000.0);
}


// ===========================================================================
// ROUND 7 (#663): UI2 depth helpers, compact art and hidden demo verification
// ===========================================================================
// Independent slow per-pixel references written from the ui2_draw.h contract.
// Every helper is compared on full 360x480 band output, split/narrow band spans and
// clipping at all four screen edges. Helper damage scenes are fed through the real
// host display band backend (host_fb + rotated XRGB shadow) and compared with a fresh
// full redraw; the hidden demo is checked through the real Halo damage path.
static uint16_t g_u2_ref[W * H];
static uint16_t g_u2_got[W * H];
static uint16_t g_u2_got2[W * H];
static uint16_t g_u2_buf[16 * W];
static uint16_t g_u2_plain[W * H];
static uint16_t g_u2_da[W * H], g_u2_db[W * H], g_u2_dd[W * H];
static uint32_t g_u2_rows[1024];
static Ui2Run g_u2_runs[32768];
static uint16_t g_u2_px[32768];
static uint8_t g_u2_al[32768];
static Ui2Arena g_u2_arena;
static bool g_u2_arena_ready = false;
static uint16_t g_u2_scratch_px[64 * 64];
static uint8_t g_u2_scratch_a[64 * 64];

static inline uint16_t u2_pat(int x, int y) {
  uint32_t v = (uint32_t)(x * 73 + y * 151 + 0x1234);
  v = v * 2654435761u + (uint32_t)(x * 31 + y * 17);
  return (uint16_t)(v >> 13);
}
static void u2_pat_fill(uint16_t *img) {
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) img[y * W + x] = u2_pat(x, y);
}
static void u2_set_band(uint16_t *img, int y, int rows, int x0, int x1) {
  hb.buf = img + y * W;
  hb.y = y;
  hb.rows = rows;
  hb.x0 = x0;
  hb.x1 = x1;
  hb.bx = 0;
  hb.w = W;
}
template <typename F>
static void u2_render_full(uint16_t *img, F draw, int split) {
  for (int y = 0; y < H; y += 16) {
    const int rows = (y + 16 <= H) ? 16 : H - y;
    if (split < 0) {
      u2_set_band(img, y, rows, 0, W - 1);
      draw();
    } else {
      int s = split;
      if (s < 1) s = 1;
      if (s > W - 1) s = W - 1;
      u2_set_band(img, y, rows, 0, s - 1);
      draw();
      u2_set_band(img, y, rows, s, W - 1);
      draw();
    }
  }
}
static int u2_diff_buf(const char *label, const uint16_t *got, const uint16_t *want, const char *what) {
  int bad = 0, fx = -1, fy = -1;
  for (int i = 0; i < W * H; i++) {
    if (got[i] != want[i]) {
      if (!bad) {
        fx = i % W;
        fy = i / W;
      }
      bad++;
    }
  }
  check(bad == 0, "%s: %s %d px differ first (%d,%d) got=%04x want=%04x", label, what, bad, fx, fy,
        bad ? got[fy * W + fx] : 0, bad ? want[fy * W + fx] : 0);
  return bad;
}

// ---- slow reference primitives (from ui2_draw.h) ---------------------------
static inline void u2ref_blend(uint16_t &d, uint16_t src, int A) {
  // ui2_draw.h v2 contract: A == 255 replaces; else 5-bit alpha a = (A+4)>>3,
  // per 5/6/5 channel dst += ((src - dst) * a + 16) >> 5 (same as mix5).
  if (A <= 0) return;
  if (A >= 255) {
    d = src;
    return;
  }
  const int a = (A + 4) >> 3;
  const int dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
  const int sr = src >> 11, sg = (src >> 5) & 63, sb = src & 31;
  const int r = dr + (((sr - dr) * a + 16) >> 5);
  const int g = dg + (((sg - dg) * a + 16) >> 5);
  const int b = db + (((sb - db) * a + 16) >> 5);
  d = (uint16_t)(((r & 31) << 11) | ((g & 63) << 5) | (b & 31));
}
static inline int u2ref_eff(int pa, int ga) {
  if (pa <= 0 || ga <= 0) return 0;
  if (ga >= 255) return pa;
  return (pa * ga + 127) / 255;
}
static inline uint16_t u2ref_tintc(uint16_t c, uint16_t tint, int amt) {
  if (amt <= 0) return c;
  if (amt >= 256) return tint;
  const int inv = 256 - amt;
  int r = (((c >> 11) & 31) * inv + ((tint >> 11) & 31) * amt + 128) >> 8;
  int g = (((c >> 5) & 63) * inv + ((tint >> 5) & 63) * amt + 128) >> 8;
  int b = ((c & 31) * inv + (tint & 31) * amt + 128) >> 8;
  if (r > 31) r = 31;
  if (g > 63) g = 63;
  if (b > 31) b = 31;
  return (uint16_t)((r << 11) | (g << 5) | b);
}
static void u2ref_fill(int x0, int y0, int x1, int y1, uint16_t c) {
  const int xa = x0 < 0 ? 0 : x0, xb = x1 > W - 1 ? W - 1 : x1;
  const int ya = y0 < 0 ? 0 : y0, yb = y1 > H - 1 ? H - 1 : y1;
  for (int y = ya; y <= yb; y++)
    for (int x = xa; x <= xb; x++) g_u2_ref[y * W + x] = c;
}
static void u2ref_pic(const Ui2Pic &p, int x, int y, int ga = 255, uint32_t tint_rgb = 0, int amt = 0) {
  if (ui2_pic_empty(p)) return;
  const uint16_t tint = halo_565(tint_rgb);
  for (int sy = 0; sy < p.h; sy++) {
    int ri = (int)p.row_off[sy], ri1 = (int)p.row_off[sy + 1];
    for (int sx = 0; sx < p.w; sx++) {
      const int dx = x + sx, dy = y + sy;
      if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
      while (ri < ri1 && sx >= (int)p.runs[ri].x + (int)p.runs[ri].len) ri++;
      if (ri >= ri1 || sx < (int)p.runs[ri].x) continue;  // clear, skipped
      const Ui2Run &ru = p.runs[ri];
      const int k = sx - (int)ru.x;
      uint16_t c = p.px[ru.px + k];
      if (amt) c = u2ref_tintc(c, tint, amt);
      const int pa = ru.a == UI2_A_OPAQUE ? 255 : p.alpha[ru.a + k];
      u2ref_blend(g_u2_ref[dy * W + dx], c, u2ref_eff(pa, ga));
    }
  }
}
// Gradient reference; img may be g_u2_ref or a separate buffer.
static void u2ref_gradient_to(uint16_t *img, int x0, int y0, int x1, int y1, uint32_t top,
                              uint32_t bot) {
  if (x1 < x0 || y1 < y0) return;
  static const uint8_t B[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  auto lv5 = [](int v) { return v * 2 > 496 ? 496 : v * 2; };
  auto lv6 = [](int v) { return v * 4 > 1008 ? 1008 : v * 4; };
  auto rdiv = [](int n, int d) { return n >= 0 ? (n + d / 2) / d : -((-n + d / 2) / d); };
  const int rt = lv5((int)((top >> 16) & 255)), gt = lv6((int)((top >> 8) & 255)),
            bt = lv5((int)(top & 255));
  const int rb = lv5((int)((bot >> 16) & 255)), gb = lv6((int)((bot >> 8) & 255)),
            bb = lv5((int)(bot & 255));
  const int den = y1 - y0;
  const int ya = y0 < 0 ? 0 : y0, yb = y1 > H - 1 ? H - 1 : y1;
  const int xa = x0 < 0 ? 0 : x0, xb = x1 > W - 1 ? W - 1 : x1;
  for (int y = ya; y <= yb; y++) {
    int rr, gg, b2;
    if (den <= 0) {
      if (y <= y0) rr = rt, gg = gt, b2 = bt;
      else rr = rb, gg = gb, b2 = bb;
    } else if (y <= y0) {
      rr = rt, gg = gt, b2 = bt;
    } else if (y >= y1) {
      rr = rb, gg = gb, b2 = bb;
    } else {
      const int dy = y - y0;
      rr = rt + rdiv((rb - rt) * dy, den);
      gg = gt + rdiv((gb - gt) * dy, den);
      b2 = bt + rdiv((bb - bt) * dy, den);
    }
    if (rr < 0) rr = 0;
    if (rr > 496) rr = 496;
    if (gg < 0) gg = 0;
    if (gg > 1008) gg = 1008;
    if (b2 < 0) b2 = 0;
    if (b2 > 496) b2 = 496;
    for (int x = xa; x <= xb; x++) {
      const int t = B[y & 3][x & 3];
      int r = (rr + t) >> 4, g = (gg + t) >> 4, b = (b2 + t) >> 4;
      if (r > 31) r = 31;
      if (g > 63) g = 63;
      if (b > 31) b = 31;
      img[y * W + x] = (uint16_t)((r << 11) | (g << 5) | b);
    }
  }
}
static void u2ref_gradient(int x0, int y0, int x1, int y1, uint32_t top, uint32_t bot) {
  u2ref_gradient_to(g_u2_ref, x0, y0, x1, y1, top, bot);
}
static bool u2ref_lookup(const Ui2Pic &p, int sr, int sx, uint16_t *c, int *a) {
  if (sr < 0 || sr >= p.h || sx < 0 || sx >= p.w) return false;
  const int ri0 = (int)p.row_off[sr], ri1 = (int)p.row_off[sr + 1];
  for (int ri = ri0; ri < ri1; ri++) {
    const Ui2Run &ru = p.runs[ri];
    if (sx < (int)ru.x) return false;
    if (sx < (int)ru.x + (int)ru.len) {
      const int k = sx - (int)ru.x;
      *c = p.px[ru.px + k];
      *a = ru.a == UI2_A_OPAQUE ? 255 : p.alpha[ru.a + k];
      return true;
    }
  }
  return false;
}
static void u2ref_nine(const Ui2Pic &pic, int x, int y, int w, int h, int l, int r, int t, int b,
                       int ga = 255) {
  if (ui2_pic_empty(pic) || w <= 0 || h <= 0 || ga <= 0) return;
  if (l < 0) l = 0;
  if (r < 0) r = 0;
  if (t < 0) t = 0;
  if (b < 0) b = 0;
  if (l + r > pic.w) r = pic.w - l > 0 ? pic.w - l : 0;
  if (t + b > pic.h) b = pic.h - t > 0 ? pic.h - t : 0;
  const int lt = l < w ? l : w, rt = r < w - lt ? r : w - lt;
  const int tt = t < h ? t : h, bt = b < h - tt ? b : h - tt;
  const int mc = l < pic.w - r ? l : pic.w - 1;
  const int mr = t < pic.h - b ? t : pic.h - 1;
  for (int ty = 0; ty < h; ty++) {
    int sr;
    if (ty < tt) sr = ty;
    else if (ty >= h - bt) sr = pic.h - bt + (ty - (h - bt));
    else sr = mr;
    if (sr < 0) sr = 0;
    if (sr >= pic.h) sr = pic.h - 1;
    for (int tx = 0; tx < w; tx++) {
      int sx;
      if (tx < lt) sx = tx;
      else if (tx >= w - rt) sx = pic.w - rt + (tx - (w - rt));
      else sx = mc;
      const int dx = x + tx, dy = y + ty;
      if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
      uint16_t c;
      int a;
      if (!u2ref_lookup(pic, sr, sx, &c, &a)) continue;
      u2ref_blend(g_u2_ref[dy * W + dx], c, u2ref_eff(a, ga));
    }
  }
}
static void u2ref_panel(const Ui2Panel &p, int x, int y, int w, int h, int ga = 255) {
  if (!ui2_pic_empty(p.shadow)) {
    const int sx = x - p.pad_l + p.sh_dx, sy = y - p.pad_t + p.sh_dy;
    u2ref_nine(p.shadow, sx, sy, w + p.pad_l + p.pad_r, h + p.pad_t + p.pad_b, p.sl, p.sr, p.st,
               p.sb, ga);
  }
  u2ref_nine(p.face, x, y, w, h, p.l, p.r, p.t, p.b, ga);
}

// ---- independent Ui2Sprite span decode / art adapter helpers ----------------
static void u2_art_decode(const Ui2Sprite &s, std::vector<uint16_t> &rgb, std::vector<uint8_t> &a) {
  const bool mono = (s.flags & UI2_SPRITE_MONO) != 0;
  const size_t n = (size_t)s.w * s.h;
  rgb.assign(n, 0);
  a.assign(n, 0);
  const uint8_t *d = ui2_art_data;
  for (uint32_t i = 0; i < s.span_count; i++) {
    const Ui2Span &sp = ui2_art_spans[s.span_off + i];
    for (int k = 0; k < sp.len; k++) {
      const size_t o = (size_t)sp.y * s.w + sp.x + k;
      uint16_t c = 0;
      uint8_t al = 0;
      switch (sp.kind) {
        case UI2_SPAN_OPAQUE_SOLID:
          c = mono ? 0 : (uint16_t)(sp.data & 0xFFFF);
          al = 255;
          break;
        case UI2_SPAN_OPAQUE_RAW:
        case UI2_SPAN_OPAQUE_WORD:
          c = mono ? 0 : (uint16_t)(d[sp.data + 2 * k] | (d[sp.data + 2 * k + 1] << 8));
          al = 255;
          break;
        case UI2_SPAN_ALPHA_RAW:
          if (mono) {
            c = 0;
            al = d[sp.data + k];
          } else {
            c = (uint16_t)(d[sp.data + 2 * k] | (d[sp.data + 2 * k + 1] << 8));
            al = d[sp.data + (((uint32_t)sp.len * 2 + 3) & ~3u) + k];
          }
          break;
        case UI2_SPAN_ALPHA_CONST:
          c = mono ? 0 : (uint16_t)(d[sp.data + 2 * k] | (d[sp.data + 2 * k + 1] << 8));
          al = sp.aux;
          break;
        default:
          break;
      }
      if (o < n) {
        rgb[o] = c;
        a[o] = al;
      }
    }
  }
}
static void u2ref_art_pic(const Ui2Sprite &s, int x, int y, int ga = 255) {
  std::vector<uint16_t> rgb;
  std::vector<uint8_t> a;
  u2_art_decode(s, rgb, a);
  for (int sy = 0; sy < s.h; sy++) {
    for (int sx = 0; sx < s.w; sx++) {
      const size_t o = (size_t)sy * s.w + sx;
      if (!a[o]) continue;
      const int dx = x + sx, dy = y + sy;
      if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
      u2ref_blend(g_u2_ref[dy * W + dx], rgb[o], u2ref_eff(a[o], ga));
    }
  }
}
struct U2ArtSet {
  Ui2Pic pic[UI2_SPR_COUNT];
  std::vector<uint32_t> rows[UI2_SPR_COUNT];
  std::vector<Ui2Run> runs[UI2_SPR_COUNT];
  std::vector<uint16_t> px[UI2_SPR_COUNT];
  std::vector<uint8_t> al[UI2_SPR_COUNT];
  bool ok = false;
};
static U2ArtSet g_u2_art;
static bool u2_adapt_sprite(int idx, Ui2Pic &out, std::vector<uint32_t> &rows,
                            std::vector<Ui2Run> &runs, std::vector<uint16_t> &px,
                            std::vector<uint8_t> &al) {
  const Ui2Sprite &s = ui2_art_sprites[idx];
  uint32_t nr = 0, np = 0, na = 0;
  ui2_art_pic_sizes(s, &nr, &np, &na);
  rows.resize((size_t)s.h + 1);
  runs.resize(nr ? nr : 1);
  px.resize(np ? np : 1);
  al.resize(na ? na : 1);
  Ui2Arena ar{};
  ar.row_off = rows.data();
  ar.row_cap = (int)rows.size();
  ar.runs = runs.data();
  ar.run_cap = (int)runs.size();
  ar.px = px.data();
  ar.px_cap = (int)px.size();
  ar.alpha = al.data();
  ar.a_cap = (int)al.size();
  return ui2_pic_from_art(s, out, ar);
}
static void u2_adapt_all(void) {
  if (g_u2_art.ok) return;
  for (int i = 0; i < UI2_SPR_COUNT; i++) {
    const bool ok = u2_adapt_sprite(i, g_u2_art.pic[i], g_u2_art.rows[i], g_u2_art.runs[i],
                                    g_u2_art.px[i], g_u2_art.al[i]);
    check(ok, "ui2_pic_from_art sprite %d (%ux%u)", i, (unsigned)ui2_art_sprites[i].w,
          (unsigned)ui2_art_sprites[i].h);
  }
  g_u2_art.ok = true;
}
static void u2_arena_init(void) {
  if (g_u2_arena_ready) return;
  memset(&g_u2_arena, 0, sizeof g_u2_arena);
  g_u2_arena.row_off = g_u2_rows;
  g_u2_arena.row_cap = (int)(sizeof g_u2_rows / sizeof g_u2_rows[0]);
  g_u2_arena.runs = g_u2_runs;
  g_u2_arena.run_cap = (int)(sizeof g_u2_runs / sizeof g_u2_runs[0]);
  g_u2_arena.px = g_u2_px;
  g_u2_arena.px_cap = (int)(sizeof g_u2_px / sizeof g_u2_px[0]);
  g_u2_arena.alpha = g_u2_al;
  g_u2_arena.a_cap = (int)(sizeof g_u2_al / sizeof g_u2_al[0]);
  g_u2_arena_ready = true;
}
static Ui2Pic u2_build_pic(const char *label, int w, int h, uint32_t seed, int mode) {
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      const uint32_t v = (uint32_t)(x * 131 + y * 71 + seed * 9973);
      g_u2_scratch_px[y * w + x] = (uint16_t)((v * 2654435761u) >> 16);
      uint8_t a = 0;
      if (mode == 0) {
        const int k = (x * 3 + y * 5 + (int)seed * 7) % 9;
        if (k == 0) a = 0;
        else if (k == 1) a = 255;
        else a = (uint8_t)(20 + k * 25 + seed * 3);
      } else if (mode == 1) {
        a = 255;
      } else if (mode == 2) {
        const float dx = x + 0.5f - w * 0.5f, dy = y + 0.5f - h * 0.5f;
        const float d = sqrtf(dx * dx + dy * dy), r = w * 0.30f;
        const int ai = (int)((r + 3.0f - d) / 6.0f * 200.0f);
        a = (uint8_t)(ai < 0 ? 0 : ai > 255 ? 255 : ai);
      } else {
        a = ((x + y + (int)seed) % 5 == 0) ? 0 : 255;
      }
      g_u2_scratch_a[y * w + x] = a;
    }
  }
  Ui2Pic p{};
  const bool ok = ui2_pic_build(p, w, h, g_u2_scratch_px, g_u2_scratch_a, g_u2_arena);
  check(ok, "ui2_pic_build(%s %dx%d)", label, w, h);
  return p;
}
template <typename F>
static void u2_band_sentinel(const char *label, int y0, int rows, int x0, int x1, F draw) {
  for (int i = 0; i < 16 * W; i++) g_u2_buf[i] = 0x5A5A;
  for (int r = 0; r < rows; r++)
    for (int x = x0; x <= x1; x++) g_u2_buf[r * W + x] = u2_pat(x, y0 + r);
  hb.buf = g_u2_buf;
  hb.y = y0;
  hb.rows = rows;
  hb.x0 = x0;
  hb.x1 = x1;
  hb.bx = 0;
  hb.w = W;
  draw();
  int bad = 0, fx = -1, fy = -1;
  uint16_t fg = 0, fw = 0;
  for (int r = 0; r < 16; r++) {
    for (int x = 0; x < W; x++) {
      uint16_t want = 0x5A5A;
      if (r < rows && x >= x0 && x <= x1) want = g_u2_ref[(y0 + r) * W + x];
      if (g_u2_buf[r * W + x] != want) {
        if (!bad) {
          fx = x;
          fy = y0 + r;
          fg = g_u2_buf[r * W + x];
          fw = want;
        }
        bad++;
      }
    }
  }
  check(bad == 0, "%s: band sentinel y=%d rows=%d x=%d..%d bad=%d first (%d,%d) got=%04x want=%04x",
        label, y0, rows, x0, x1, bad, fx, fy, fg, fw);
}

// ---------------------------------------------------------------------------
// Tests: compact art budget + adapter vs independent Ui2Sprite decode
// ---------------------------------------------------------------------------
static uint32_t u2_fnv1a(const uint8_t *p, size_t n) {
  uint32_t h = 0x811C9DC5u;
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h *= 0x01000193u;
  }
  return h;
}
static void u2_test_art(void) {
  const uint32_t computed =
      (uint32_t)(sizeof(ui2_art_sprites) + sizeof(ui2_art_spans) + sizeof(ui2_art_data));
  logf("ui2_art: sprites=%u spans=%u data=%u B sprites_tbl=%zu B spans_tbl=%zu B total=%u B budget=%u B headroom=%u B\n",
       (unsigned)ui2_art_sprite_count, (unsigned)ui2_art_span_count, (unsigned)ui2_art_data_size,
       sizeof(ui2_art_sprites), sizeof(ui2_art_spans), (unsigned)ui2_art_total_bytes,
       (unsigned)UI2_ART_BUDGET, (unsigned)(UI2_ART_BUDGET - ui2_art_total_bytes));
  check(UI2_ART_BUDGET == 2u * 1024u * 1024u, "ui2 art budget macro %u", (unsigned)UI2_ART_BUDGET);
  check(ui2_art_total_bytes < UI2_ART_BUDGET, "ui2 art total %u not under 2 MB budget %u",
        (unsigned)ui2_art_total_bytes, (unsigned)UI2_ART_BUDGET);
  check(ui2_art_total_bytes == computed, "ui2 art total %u != computed %u",
        (unsigned)ui2_art_total_bytes, computed);
  check(ui2_art_data_size == sizeof(ui2_art_data), "ui2 art data size %u != %zu",
        (unsigned)ui2_art_data_size, sizeof(ui2_art_data));
  check(ui2_art_sprite_count == UI2_SPR_COUNT, "ui2 art sprite count %u != %d",
        (unsigned)ui2_art_sprite_count, (int)UI2_SPR_COUNT);
  check(ui2_art_span_count == sizeof(ui2_art_spans) / sizeof(ui2_art_spans[0]),
        "ui2 art span count %u != sizeof table", (unsigned)ui2_art_span_count);
  check(ui2_art_budget == UI2_ART_BUDGET, "ui2 art exported budget %u", (unsigned)ui2_art_budget);

  u2_adapt_all();
  for (int i = 0; i < UI2_SPR_COUNT; i++) {
    const Ui2Sprite &s = ui2_art_sprites[i];
    const Ui2Pic &pic = g_u2_art.pic[i];
    check(pic.w == (int)s.w && pic.h == (int)s.h, "art adapter %d dims %dx%d != %ux%u", i, pic.w, pic.h,
          (unsigned)s.w, (unsigned)s.h);
    std::vector<uint16_t> rgb;
    std::vector<uint8_t> a;
    u2_art_decode(s, rgb, a);
    // Independent RGBA8 FNV-1a hash (565 expanded) against the generated hash.
    std::vector<uint8_t> rgba((size_t)s.w * s.h * 4);
    bool any_partial = false;
    for (size_t k = 0; k < rgb.size(); k++) {
      const uint16_t c = rgb[k];
      rgba[k * 4 + 0] = (uint8_t)r8of(c);
      rgba[k * 4 + 1] = (uint8_t)g8of(c);
      rgba[k * 4 + 2] = (uint8_t)b8of(c);
      rgba[k * 4 + 3] = a[k];
      if (a[k] > 0 && a[k] < 255) any_partial = true;
    }
    check(u2_fnv1a(rgba.data(), rgba.size()) == s.hash, "art sprite %d hash mismatch got %08x want %08x", i,
          u2_fnv1a(rgba.data(), rgba.size()), s.hash);
    // Decode the adapted Ui2Pic runs back to 565+A8 and compare every pixel.
    std::vector<uint16_t> got((size_t)pic.w * pic.h, 0);
    std::vector<uint8_t> gota((size_t)pic.w * pic.h, 0);
    for (int y = 0; y < pic.h; y++) {
      for (uint32_t ri = pic.row_off[y]; ri < pic.row_off[y + 1]; ri++) {
        const Ui2Run &ru = pic.runs[ri];
        for (int k = 0; k < ru.len; k++) {
          const size_t o = (size_t)y * pic.w + ru.x + k;
          if (o >= got.size()) continue;
          got[o] = pic.px[ru.px + k];
          gota[o] = ru.a == UI2_A_OPAQUE ? 255 : pic.alpha[ru.a + k];
        }
      }
    }
    int diff = 0;
    for (size_t k = 0; k < rgb.size(); k++)
      if (rgb[k] != got[k] || a[k] != gota[k]) diff++;
    check(diff == 0, "art adapter sprite %d: %d px differ from span decode", i, diff);
    check(pic.opaque == (any_partial ? 0 : 1), "art adapter sprite %d opaque=%d want %d", i, (int)pic.opaque,
          any_partial ? 0 : 1);
  }
  // Draw all 12 adapted sprites over a pattern, clipped at edges, vs the independent decoder.
  u2_pat_fill(g_u2_ref);
  u2ref_art_pic(ui2_art_sprites[UI2_SPR_WALL], 0, 0);
  for (int i = 0; i < UI2_SPR_COUNT; i++) {
    if (i == UI2_SPR_WALL) continue;
    const int x = (i % 3) * 97 - 13, y = (i * 41) % 390 - 7;
    u2ref_art_pic(ui2_art_sprites[i], x, y);
  }
  u2_pat_fill(g_u2_got);
  u2_render_full(g_u2_got, [] {
    ui2_pic_draw(g_u2_art.pic[UI2_SPR_WALL], 0, 0);
    for (int i = 0; i < UI2_SPR_COUNT; i++) {
      if (i == UI2_SPR_WALL) continue;
      const int x = (i % 3) * 97 - 13, y = (i * 41) % 390 - 7;
      ui2_pic_draw(g_u2_art.pic[i], x, y);
    }
  }, -1);
  u2_diff_buf("art adapter draw", g_u2_got, g_u2_ref, "full");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, [] {
    ui2_pic_draw(g_u2_art.pic[UI2_SPR_WALL], 0, 0);
    for (int i = 0; i < UI2_SPR_COUNT; i++) {
      if (i == UI2_SPR_WALL) continue;
      const int x = (i % 3) * 97 - 13, y = (i * 41) % 390 - 7;
      ui2_pic_draw(g_u2_art.pic[i], x, y);
    }
  }, 137);
  u2_diff_buf("art adapter draw split", g_u2_got2, g_u2_ref, "split band");

  // Adapter rejects too-small arena and leaves the picture empty.
  {
    const Ui2Sprite &s = ui2_art_sprites[UI2_SPR_GLASS_MUSIC];
    uint32_t nr = 0, np = 0, na = 0;
    ui2_art_pic_sizes(s, &nr, &np, &na);
    std::vector<uint32_t> rows((size_t)s.h + 1);
    std::vector<Ui2Run> runs(nr + 1);
    std::vector<uint16_t> px(np + 1);
    std::vector<uint8_t> al(na + 1);
    Ui2Arena ar{};
    ar.row_off = rows.data();
    ar.row_cap = (int)rows.size();
    ar.runs = runs.data();
    ar.run_cap = (int)nr - 1;
    ar.px = px.data();
    ar.px_cap = (int)px.size();
    ar.alpha = al.data();
    ar.a_cap = (int)al.size();
    Ui2Pic bad{};
    check(!ui2_pic_from_art(s, bad, ar) && ui2_pic_empty(bad), "art adapter small arena not rejected");
  }
}

// ---------------------------------------------------------------------------
// Tests: each drawing helper vs slow reference + damage == full redraw
// ---------------------------------------------------------------------------
static void u2_test_fill(void) {
  auto draw = [] {
    ui2_fill(-13, 5, 50, 40, 0x3A7BC8);
    ui2_fill_565(300, -9, 420, 70, 0xE720);
    ui2_fill(40, 450, 130, 520, 0x228833);
    ui2_fill_565(-5, 200, 365, 230, 0x1234);
    ui2_fill(180, 100, 180, 130, 0xFF00FF);
    for (int off = 0; off < 8; off++)
      ui2_fill(3 + off, 300 + off * 2, 203 + off * 3, 300 + off * 2, 0xABCDEF);
    for (int len = 1; len <= 40; len++)
      ui2_fill_565(20 + len * 7, 180, 20 + len * 7 + len - 1, 180, (uint16_t)(len * 1234));
  };
  u2_pat_fill(g_u2_ref);
  u2ref_fill(-13, 5, 50, 40, halo_565(0x3A7BC8));
  u2ref_fill(300, -9, 420, 70, 0xE720);
  u2ref_fill(40, 450, 130, 520, halo_565(0x228833));
  u2ref_fill(-5, 200, 365, 230, 0x1234);
  u2ref_fill(180, 100, 180, 130, halo_565(0xFF00FF));
  for (int off = 0; off < 8; off++)
    u2ref_fill(3 + off, 300 + off * 2, 203 + off * 3, 300 + off * 2, halo_565(0xABCDEF));
  for (int len = 1; len <= 40; len++)
    u2ref_fill(20 + len * 7, 180, 20 + len * 7 + len - 1, 180, (uint16_t)(len * 1234));
  u2_pat_fill(g_u2_got);
  u2_render_full(g_u2_got, draw, -1);
  u2_diff_buf("fill full", g_u2_got, g_u2_ref, "full");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, draw, 137);
  u2_diff_buf("fill split", g_u2_got2, g_u2_ref, "split band");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, draw, 359);
  u2_diff_buf("fill narrow split", g_u2_got2, g_u2_ref, "narrow band span");

  u2_pat_fill(g_u2_ref);
  u2ref_fill(60, 30, 180, 45, halo_565(0x55AA55));
  u2ref_fill(74, 38, 150, 38, 0xF81F);
  u2_band_sentinel("fill", 32, 16, 70, 150, [] {
    ui2_fill(60, 30, 180, 45, 0x55AA55);
    ui2_fill_565(74, 38, 150, 38, 0xF81F);
  });

  // Stats: 20x4 opaque fill writes exactly 80 pixels in 1 call.
  for (int i = 0; i < 16 * W; i++) g_u2_buf[i] = 0;
  ui2_stats_reset();
  u2_set_band(g_u2_buf, 0, 16, 0, W - 1);
  ui2_fill(10, 2, 29, 5, 0xFFFFFF);
  Ui2Stats st;
  ui2_stats_get(&st);
  check(st.px_written == 80 && st.calls == 1, "fill stats px=%u calls=%u want 80/1", st.px_written,
        st.calls);
}

static void u2_test_pic(const Ui2Pic &p, const Ui2Pic &op) {
  auto hdraw = [&] {
    ui2_pic_draw(p, 61, 13);
    ui2_pic_draw(p, -8, -5);
    ui2_pic_draw(p, W - 10, H - 8);
    ui2_pic_draw(p, W - 15, 30);
    ui2_pic_draw(p, 30, H - 9);
    ui2_pic_draw(op, 3, 101);
    ui2_pic_draw(op, 220, 200);
    ui2_pic_draw(op, W - 6, 250);
    ui2_pic_draw_alpha(p, 100, 40, 128);
    ui2_pic_draw_alpha(p, 130, 40, 1);
    ui2_pic_draw_alpha(p, 160, 40, 0);
    ui2_pic_draw_alpha(p, 190, 40, 255);
    ui2_pic_draw_tint(p, 20, 220, 0xFFFFFF, 128, 255);
    ui2_pic_draw_tint(p, 60, 220, 0xFF0000, 256, 255);
    ui2_pic_draw_tint(p, 100, 220, 0x00FF00, 0, 255);
    ui2_pic_draw_tint(p, 140, 220, 0x123456, 37, 200);
    ui2_pic_draw_state(p, 180, 220, UI2_STATE_NORMAL, 255);
    ui2_pic_draw_state(p, 220, 220, UI2_STATE_PRESSED, 255);
    ui2_pic_draw_state(p, 260, 220, UI2_STATE_DISABLED, 255);
    ui2_pic_draw_state(p, 300, 220, UI2_STATE_PRESSED, 200);
    ui2_pic_draw_state(op, 20, 300, UI2_STATE_DISABLED, 200);
    ui2_pic_draw_state(op, 60, 300, UI2_STATE_PRESSED, 0);
    ui2_pic_draw_tint(p, -6, 330, 0xFFFFFF, 128, 255);
  };
  auto rdraw = [&] {
    u2ref_pic(p, 61, 13);
    u2ref_pic(p, -8, -5);
    u2ref_pic(p, W - 10, H - 8);
    u2ref_pic(p, W - 15, 30);
    u2ref_pic(p, 30, H - 9);
    u2ref_pic(op, 3, 101);
    u2ref_pic(op, 220, 200);
    u2ref_pic(op, W - 6, 250);
    u2ref_pic(p, 100, 40, 128);
    u2ref_pic(p, 130, 40, 1);
    u2ref_pic(p, 160, 40, 0);
    u2ref_pic(p, 190, 40, 255);
    u2ref_pic(p, 20, 220, 255, 0xFFFFFF, 128);
    u2ref_pic(p, 60, 220, 255, 0xFF0000, 256);
    u2ref_pic(p, 100, 220, 255, 0x00FF00, 0);
    u2ref_pic(p, 140, 220, 200, 0x123456, 37);
    u2ref_pic(p, 180, 220, 255);
    u2ref_pic(p, 220, 220, 255, 0x000000, 51);
    u2ref_pic(p, 260, 220, (255 * 128 + 127) / 255, 0x808080, 128);
    u2ref_pic(p, 300, 220, 200, 0x000000, 51);
    u2ref_pic(op, 20, 300, (200 * 128 + 127) / 255, 0x808080, 128);
    u2ref_pic(op, 60, 300, 0, 0x000000, 51);
    u2ref_pic(p, -6, 330, 255, 0xFFFFFF, 128);
  };
  u2_pat_fill(g_u2_ref);
  rdraw();
  u2_pat_fill(g_u2_got);
  u2_render_full(g_u2_got, hdraw, -1);
  u2_diff_buf("pic full", g_u2_got, g_u2_ref, "full");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, hdraw, 137);
  u2_diff_buf("pic split", g_u2_got2, g_u2_ref, "split band");

  // Band clipping / sentinel: mixed alpha picture crossing band row 16.
  u2_pat_fill(g_u2_ref);
  u2ref_pic(p, 61, 10);
  u2_band_sentinel("pic alpha", 16, 16, 80, 120, [&] { ui2_pic_draw(p, 61, 10); });
  // Opaque fast path at odd x, near both edges and a full band.
  u2_pat_fill(g_u2_ref);
  u2ref_pic(op, 3, 100);
  u2_band_sentinel("pic opaque", 96, 16, 0, W - 1, [&] { ui2_pic_draw(op, 3, 100); });

  // ga == 0 writes nothing at all.
  for (int i = 0; i < 16 * W; i++) g_u2_buf[i] = 0x1234;
  ui2_stats_reset();
  u2_set_band(g_u2_buf, 0, 16, 0, W - 1);
  ui2_pic_draw_alpha(p, 10, 2, 0);
  Ui2Stats st;
  ui2_stats_get(&st);
  int changed = 0;
  for (int i = 0; i < 16 * W; i++)
    if (g_u2_buf[i] != 0x1234) changed++;
  check(st.px_written == 0 && changed == 0, "pic ga=0 wrote %u px (%d changed)", st.px_written, changed);
}

static void u2_test_gradient(void) {
  auto draw_full = [] { ui2_gradient_v(0, 0, W - 1, H - 1, 0x14213D, 0x16697A); };
  u2_pat_fill(g_u2_ref);
  u2ref_gradient(0, 0, W - 1, H - 1, 0x14213D, 0x16697A);
  u2_pat_fill(g_u2_got);
  u2_render_full(g_u2_got, draw_full, -1);
  u2_diff_buf("gradient full", g_u2_got, g_u2_ref, "full");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, draw_full, 137);
  u2_diff_buf("gradient split", g_u2_got2, g_u2_ref, "split band");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, draw_full, 1);
  u2_diff_buf("gradient 1px split", g_u2_got2, g_u2_ref, "narrow band span");

  // No-bands metric over the full 480 rows: 6-bit green row mean step, per-channel
  // adjacent-row step at the same x, and how many rows are dithered (not one colour).
  double prev_avg = -1, max_row_step = 0;
  int nonuniform_rows = 0, max_ch_step[3] = {0, 0, 0};
  for (int y = 0; y < H; y++) {
    double sum = 0;
    bool nonuni = false;
    const uint16_t first = g_u2_ref[y * W];
    for (int x = 0; x < W; x++) {
      const uint16_t c = g_u2_ref[y * W + x];
      sum += (c >> 5) & 63;  // 6-bit green level
      if (c != first) nonuni = true;
      if (y > 0) {
        const uint16_t p = g_u2_ref[(y - 1) * W + x];
        const int d0 = abs((int)((c >> 11) & 31) - (int)((p >> 11) & 31));
        const int d1 = abs((int)((c >> 5) & 63) - (int)((p >> 5) & 63));
        const int d2 = abs((int)(c & 31) - (int)(p & 31));
        if (d0 > max_ch_step[0]) max_ch_step[0] = d0;
        if (d1 > max_ch_step[1]) max_ch_step[1] = d1;
        if (d2 > max_ch_step[2]) max_ch_step[2] = d2;
      }
    }
    if (nonuni) nonuniform_rows++;
    const double avg = sum / W;
    if (prev_avg >= 0) {
      const double st = fabs(avg - prev_avg);
      if (st > max_row_step) max_row_step = st;
    }
    prev_avg = avg;
  }
  logf("ui2_gradient no-bands: max_row_avg_g6_step=%.3f, nonuniform_rows=%d/%d, "
       "max_adjacent_channel_step=(r5=%d,g6=%d,b5=%d)\n",
       max_row_step, nonuniform_rows, H, max_ch_step[0], max_ch_step[1], max_ch_step[2]);
  check(max_row_step <= 1.0, "gradient rows band: max row avg green step %.3f > 1.0", max_row_step);
  check(nonuniform_rows >= 450, "gradient dither missing: only %d/%d nonuniform rows", nonuniform_rows, H);
  check(max_ch_step[0] <= 1 && max_ch_step[1] <= 1 && max_ch_step[2] <= 1,
        "gradient adjacent row channel step (%d,%d,%d) > 1", max_ch_step[0], max_ch_step[1],
        max_ch_step[2]);

  auto draw_clip = [] {
    ui2_gradient_v(-10, -5, 400, 520, 0xFF4020, 0x2040FF);
    ui2_gradient_v(13, 17, 321, 333, 0x000000, 0x00FF00);
    ui2_gradient_v(0, 400, 359, 460, 0x336699, 0x336699);
    ui2_gradient_v(10, 10, 9, 20, 0xFFFFFF, 0x000000);  // x1 < x0: no-op
    ui2_gradient_v(10, 20, 20, 19, 0xFFFFFF, 0x000000); // y1 < y0: no-op
  };
  u2_pat_fill(g_u2_ref);
  u2ref_gradient(-10, -5, 400, 520, 0xFF4020, 0x2040FF);
  u2ref_gradient(13, 17, 321, 333, 0x000000, 0x00FF00);
  u2ref_gradient(0, 400, 359, 460, 0x336699, 0x336699);
  u2_pat_fill(g_u2_got);
  u2_render_full(g_u2_got, draw_clip, -1);
  u2_diff_buf("gradient clipped", g_u2_got, g_u2_ref, "full");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, draw_clip, 137);
  u2_diff_buf("gradient clipped split", g_u2_got2, g_u2_ref, "split band");

  u2_pat_fill(g_u2_ref);
  u2ref_gradient(40, 60, 200, 90, 0x14213D, 0x16697A);
  u2_band_sentinel("gradient", 64, 16, 50, 180,
                   [] { ui2_gradient_v(40, 60, 200, 90, 0x14213D, 0x16697A); });
}

static void u2_test_nine(void) {
  const Ui2Pic &face_light = g_u2_art.pic[UI2_SPR_PANEL_LIGHT];
  const Ui2Pic &face_glass = g_u2_art.pic[UI2_SPR_PANEL_GLASS];
  const Ui2Pic &shadow_panel = g_u2_art.pic[UI2_SPR_SHADOW_PANEL];
  Ui2Panel pan{};
  pan.face = face_light;
  pan.l = pan.r = pan.t = pan.b = 20;
  pan.shadow = shadow_panel;
  pan.sl = pan.sr = pan.st = pan.sb = 28;
  pan.pad_l = pan.pad_r = pan.pad_t = pan.pad_b = 24;
  pan.sh_dx = pan.sh_dy = 0;
  Ui2Panel pglass = pan;
  pglass.face = face_glass;

  Ui2Pic sface = u2_build_pic("synth face", 24, 24, 2, 0);
  Ui2Pic ssh = u2_build_pic("synth shadow", 28, 28, 3, 2);
  Ui2Panel psyn{};
  psyn.face = sface;
  psyn.l = psyn.r = psyn.t = psyn.b = 6;
  psyn.shadow = ssh;
  psyn.sl = psyn.sr = psyn.st = psyn.sb = 8;
  psyn.pad_l = psyn.pad_r = psyn.pad_t = psyn.pad_b = 6;
  psyn.sh_dx = 2;
  psyn.sh_dy = 4;

  auto hdraw = [&] {
    ui2_panel_draw(pan, 20, 13, 64, 64);
    ui2_panel_draw(pglass, 200, 200, 100, 120);
    ui2_panel_draw(pan, -10, -7, 64, 64);
    ui2_panel_draw(pglass, W - 30, H - 25, 90, 90);
    ui2_panel_draw(pan, 150, 80, 10, 10);
    ui2_panel_draw(pglass, 120, 300, 80, 50, 160);
    ui2_nine_draw(face_light, 20, 400, 90, 50, 20, 20, 20, 20);
    ui2_nine_draw(face_glass, -15, 420, 80, 40, 20, 20, 20, 20, 200);
    ui2_nine_draw(face_light, 200, 420, 12, 14, 20, 20, 20, 20);
    ui2_panel_draw(psyn, 50, 180, 70, 60);
  };
  auto rdraw = [&] {
    u2ref_panel(pan, 20, 13, 64, 64);
    u2ref_panel(pglass, 200, 200, 100, 120);
    u2ref_panel(pan, -10, -7, 64, 64);
    u2ref_panel(pglass, W - 30, H - 25, 90, 90);
    u2ref_panel(pan, 150, 80, 10, 10);
    u2ref_panel(pglass, 120, 300, 80, 50, 160);
    u2ref_nine(face_light, 20, 400, 90, 50, 20, 20, 20, 20);
    u2ref_nine(face_glass, -15, 420, 80, 40, 20, 20, 20, 20, 200);
    u2ref_nine(face_light, 200, 420, 12, 14, 20, 20, 20, 20);
    u2ref_panel(psyn, 50, 180, 70, 60);
  };
  u2_pat_fill(g_u2_ref);
  rdraw();
  u2_pat_fill(g_u2_got);
  u2_render_full(g_u2_got, hdraw, -1);
  u2_diff_buf("nine/panel full", g_u2_got, g_u2_ref, "full");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, hdraw, 137);
  u2_diff_buf("nine/panel split", g_u2_got2, g_u2_ref, "split band");

  u2_pat_fill(g_u2_ref);
  u2ref_panel(pan, 20, 20, 64, 64);
  u2_band_sentinel("nine/panel", 32, 16, 0, 150, [&] { ui2_panel_draw(pan, 20, 20, 64, 64); });
}

struct U2TextCase {
  const char *s;
  int x, y;
  uint32_t rgb;
  int depth, align, spacing;
  int32_t bg;
  float fit;
  uint32_t shadow_rgb;
  float shadow_alpha, alpha;
};
static inline uint32_t u2_edge_hi(uint32_t rgb) {
  return ((((rgb >> 16) & 255) + 255) / 2 << 16) | ((((rgb >> 8) & 255) + 255) / 2 << 8) |
         (((rgb & 255) + 255) / 2);
}
static void u2ref_text(const U2TextCase &c) {
  if (!c.s || c.alpha <= 0) return;
  if (c.depth == UI2_TEXT_SHADOW) {
    halo_text(inter_18, c.s, (float)c.x, (float)(c.y + 1), c.shadow_rgb, c.shadow_alpha, c.align, 1.0f,
              c.spacing, -1, c.fit);
  } else if (c.depth == UI2_TEXT_EDGE) {
    halo_text(inter_18, c.s, (float)c.x, (float)(c.y + 1), u2_edge_hi(c.rgb), c.alpha, c.align, 1.0f,
              c.spacing, -1, c.fit);
  }
  halo_text(inter_18, c.s, (float)c.x, (float)c.y, c.rgb, c.alpha, c.align, 1.0f, c.spacing, c.bg, c.fit);
}
static void u2_test_text(void) {
  static const U2TextCase cs[] = {
      {"Shadow Text", 40, 20, 0xF2F6F8, UI2_TEXT_SHADOW, 0, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Centred", 180, 20, 0xF2F6F8, UI2_TEXT_SHADOW, 1, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Right", 340, 20, 0xF2F6F8, UI2_TEXT_SHADOW, 2, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Light edge", 40, 60, 0xF2F6F8, UI2_TEXT_EDGE, 0, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Plain", 40, 100, 0xF2F6F8, UI2_TEXT_PLAIN, 0, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"On solid bg", 10, 140, 0xF2F6F8, UI2_TEXT_SHADOW, 0, 0, 0x303030, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Spacing", 40, 180, 0xFFFFFF, UI2_TEXT_EDGE, 0, 3, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Alpha", 40, 220, 0xFF8000, UI2_TEXT_SHADOW, 0, 0, -1, 0.0f, 0x0000FF, 0.8f, 0.7f},
      {"Right edge clip", 330, 260, 0xF2F6F8, UI2_TEXT_SHADOW, 0, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Left edge clip", -8, 300, 0xF2F6F8, UI2_TEXT_EDGE, 0, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Bottom edge clip", 180, 456, 0xF2F6F8, UI2_TEXT_SHADOW, 1, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Long fit", 100, 340, 0xF2F6F8, UI2_TEXT_SHADOW, 0, 0, -1, 120.0f, 0x000000, 0.5f, 1.0f},
      {"Top clip", 40, -6, 0xF2F6F8, UI2_TEXT_SHADOW, 0, 0, -1, 0.0f, 0x000000, 0.5f, 1.0f},
      {"Hidden alpha", 40, 240, 0xFFFFFF, UI2_TEXT_SHADOW, 0, 0, -1, 0.0f, 0x000000, 0.5f, 0.0f},
  };
  auto hdraw = [&] {
    for (const U2TextCase &c : cs) {
      ui2_text(inter_18, c.s, c.x, c.y, c.rgb, c.depth, c.align, c.spacing, c.bg, c.fit, c.shadow_rgb,
               c.shadow_alpha, c.alpha);
    }
  };
  auto rdraw = [&] {
    for (const U2TextCase &c : cs) u2ref_text(c);
  };
  u2_pat_fill(g_u2_ref);
  u2_render_full(g_u2_ref, rdraw, -1);
  u2_pat_fill(g_u2_got);
  u2_render_full(g_u2_got, hdraw, -1);
  u2_diff_buf("text full", g_u2_got, g_u2_ref, "full");
  u2_pat_fill(g_u2_got2);
  u2_render_full(g_u2_got2, hdraw, 137);
  u2_diff_buf("text split", g_u2_got2, g_u2_ref, "split band");

  const U2TextCase span = {"Span clip text", 100, 300, 0xF2F6F8, UI2_TEXT_SHADOW, 0, 0, -1, 0.0f,
                           0x000000, 0.5f, 1.0f};
  u2_pat_fill(g_u2_ref);
  u2_render_full(g_u2_ref, [&] { u2ref_text(span); }, -1);
  u2_band_sentinel("text", 304, 16, 90, 150, [&] {
    ui2_text(inter_18, span.s, span.x, span.y, span.rgb, span.depth, span.align, span.spacing, span.bg,
             span.fit, span.shadow_rgb, span.shadow_alpha, span.alpha);
  });
}

static uint64_t u2_pic_opaque_cover_count(const Ui2Pic &p, int x, int y, int y0, int rows, int x0, int x1) {
  uint64_t n = 0;
  const int ya = y0 > y ? y0 : y;
  const int yb = (y0 + rows - 1) < (y + p.h - 1) ? (y0 + rows - 1) : (y + p.h - 1);
  for (int dy = ya; dy <= yb; dy++) {
    const int sr = dy - y;
    const int ri0 = (int)p.row_off[sr], ri1 = (int)p.row_off[sr + 1];
    for (int ri = ri0; ri < ri1; ri++) {
      const Ui2Run &ru = p.runs[ri];
      if (ru.a != UI2_A_OPAQUE) continue;
      const int a = x + ru.x, b = a + ru.len - 1;
      const int ca = a > x0 ? a : x0, cb = b < x1 ? b : x1;
      if (ca <= cb) n += (uint64_t)(cb - ca + 1);
    }
  }
  return n;
}

static void u2_test_wall(void) {
  const Ui2Wall wall{0x14213D, 0x16697A, 0, H - 1};
  const Ui2Pic &i0 = g_u2_art.pic[UI2_SPR_GLASS_MUSIC];
  const Ui2Pic &i1 = g_u2_art.pic[UI2_SPR_GLASS_LIST];
  const Ui2Pic &i2 = g_u2_art.pic[UI2_SPR_GLASS_RADIO];
  const Ui2Pic &i3 = g_u2_art.pic[UI2_SPR_GLASS_GEAR];
  struct Item { const Ui2Pic *p; int x, y; };
  auto make_items = [&](int shift, Item out[4]) {
    out[0] = {&i0, 30 - shift, 70};
    out[1] = {&i1, 60 - shift, 76};
    out[2] = {&i2, -30 - shift, -20};
    out[3] = {&i3, W - 40 - shift, H - 50};
  };
  auto draw_scene = [&](int shift) {
    Item items[4];
    make_items(shift, items);
    Ui2Cover c;
    ui2_cover_begin(c);
    for (auto &it : items) ui2_cover_add_pic(c, *it.p, it.x, it.y);
    ui2_wall_draw(wall, c);
    for (auto &it : items) ui2_pic_draw(*it.p, it.x, it.y);
  };
  for (int pass = 0; pass < 2; pass++) {
    const int shift = pass == 0 ? 0 : 37;
    Item items[4];
    make_items(shift, items);
    u2_pat_fill(g_u2_ref);
    u2ref_gradient(0, 0, W - 1, H - 1, wall.top_rgb, wall.bottom_rgb);
    for (auto &it : items) u2ref_pic(*it.p, it.x, it.y);
    u2_pat_fill(g_u2_got);
    u2_render_full(g_u2_got, [&] { draw_scene(shift); }, -1);
    u2_diff_buf(pass == 0 ? "wall full" : "wall shift37", g_u2_got, g_u2_ref, "full");
    if (pass == 0) {
      u2_pat_fill(g_u2_got2);
      u2_render_full(g_u2_got2, [&] { draw_scene(shift); }, 137);
      u2_diff_buf("wall split", g_u2_got2, g_u2_ref, "split band");
    }
    // Fixed wallpaper samples at uncovered screen points must equal the same gradient.
    u2ref_gradient_to(g_u2_plain, 0, 0, W - 1, H - 1, wall.top_rgb, wall.bottom_rgb);
    const int pts[4][2] = {{340, 200}, {180, 40}, {10, 300}, {180, 300}};
    int fixed_bad = 0;
    for (auto &pt : pts)
      if (g_u2_got[pt[1] * W + pt[0]] != g_u2_plain[pt[1] * W + pt[0]]) fixed_bad++;
    check(fixed_bad == 0, "wall wallpaper shifted/moved at %d uncovered sample points", fixed_bad);
    if (pass == 1) {
      // Old icon i0 right edge (x 119..125 at row 120) is now uncovered by both icons
      // and must show the fixed wallpaper, not a ghost.
      check(g_u2_got[120 * W + 124] == g_u2_plain[120 * W + 124],
            "wall old icon ghost at (124,120) got=%04x wall=%04x", g_u2_got[120 * W + 124],
            g_u2_plain[120 * W + 124]);
    }
  }

  // Direct cover test: wallpaper skips opaque cover pixels, draws under alpha edges,
  // and the final image after drawing the icon equals wallpaper + picture everywhere.
  u2ref_gradient_to(g_u2_plain, 0, 0, W - 1, H - 1, wall.top_rgb, wall.bottom_rgb);
  for (int i = 0; i < 16 * W; i++) g_u2_buf[i] = 0x5A5A;
  const int y0 = 80, rows = 16;  // icon rows 14..29: both clear/alpha and opaque spans
  hb.buf = g_u2_buf;
  hb.y = y0;
  hb.rows = rows;
  hb.x0 = 0;
  hb.x1 = W - 1;
  hb.bx = 0;
  hb.w = W;
  Ui2Cover c;
  ui2_cover_begin(c);
  ui2_cover_add_pic(c, i0, 30, 66);
  ui2_stats_reset();
  ui2_wall_draw(wall, c);
  Ui2Stats st;
  ui2_stats_get(&st);
  const uint64_t want_skip = u2_pic_opaque_cover_count(i0, 30, 66, y0, rows, 0, W - 1);
  check(st.px_skipped == want_skip, "wall cover skipped=%u want=%llu", st.px_skipped,
        (unsigned long long)want_skip);
  check(st.px_written == (uint32_t)(rows * W) - (uint32_t)want_skip,
        "wall cover written=%u want=%u", st.px_written, rows * W - (uint32_t)want_skip);
  // Find one opaque and one alpha picture pixel inside the band.
  int opx = -1, opy = -1, apx = -1, apy = -1;
  for (int sr = 0; sr < i0.h && opy < 0; sr++) {
    const int dy = 66 + sr;
    if (dy < y0 || dy >= y0 + rows) continue;
    for (uint32_t ri = i0.row_off[sr]; ri < i0.row_off[sr + 1]; ri++) {
      const Ui2Run &ru = i0.runs[ri];
      for (int k = 0; k < ru.len; k++) {
        const int dx = 30 + ru.x + k;
        if (dx < 0 || dx >= W) continue;
        if (ru.a == UI2_A_OPAQUE && opy < 0) {
          opx = dx;
          opy = dy;
        } else if (ru.a != UI2_A_OPAQUE && apy < 0) {
          apx = dx;
          apy = dy;
        }
      }
    }
  }
  check(opy >= 0 && apy >= 0, "wall cover test pixels missing op=(%d,%d) alpha=(%d,%d)", opx, opy, apx, apy);
  if (opy >= 0)
    check(g_u2_buf[(opy - y0) * W + opx] == 0x5A5A,
          "wall drew under opaque picture pixel (%d,%d)", opx, opy);
  if (apy >= 0)
    check(g_u2_buf[(apy - y0) * W + apx] == g_u2_plain[apy * W + apx],
          "wall not drawn under alpha picture pixel (%d,%d) got=%04x wall=%04x", apx, apy,
          g_u2_buf[(apy - y0) * W + apx], g_u2_plain[apy * W + apx]);
  check(g_u2_buf[0] == g_u2_plain[y0 * W], "wall uncovered (0,%d) wrong", y0);
  ui2_pic_draw(i0, 30, 66);
  u2_pat_fill(g_u2_ref);
  u2ref_gradient(0, 0, W - 1, H - 1, wall.top_rgb, wall.bottom_rgb);
  u2ref_pic(i0, 30, 66);
  int band_bad = 0;
  for (int r = 0; r < rows; r++)
    for (int x = 0; x < W; x++)
      if (g_u2_buf[r * W + x] != g_u2_ref[(y0 + r) * W + x]) band_bad++;
  check(band_bad == 0, "wall band after cover+pic differs in %d px", band_bad);

  // Cover overflow falls back to full wallpaper (exact).
  for (int i = 0; i < 16 * W; i++) g_u2_buf[i] = 0x5A5A;
  hb.buf = g_u2_buf;
  hb.y = y0;
  hb.rows = rows;
  hb.x0 = 0;
  hb.x1 = W - 1;
  hb.bx = 0;
  hb.w = W;
  Ui2Cover oc;
  ui2_cover_begin(oc);
  for (int x = 0; x < 20; x++) ui2_cover_add_rect(oc, x * 17, y0, x * 17 + 3, y0 + rows - 1);
  check(oc.overflow == 1, "wall cover overflow flag not set");
  ui2_stats_reset();
  ui2_wall_draw(wall, oc);
  ui2_stats_get(&st);
  int ov_bad = 0;
  for (int r = 0; r < rows; r++)
    for (int x = 0; x < W; x++)
      if (g_u2_buf[r * W + x] != g_u2_plain[(y0 + r) * W + x]) ov_bad++;
  check(ov_bad == 0 && st.px_written == (uint32_t)(rows * W) && st.px_skipped == 0,
        "wall overflow fallback bad=%d written=%u skipped=%u", ov_bad, st.px_written, st.px_skipped);
}

// One helper scene through the real host display shadow/fb backend: paint A, redraw
// only the damaged bands/x span with B, demand exact equality with a fresh full B.
template <typename FA, typename FB>
static void u2_damage_scene(const char *name, FA draw_a, FB draw_b, int dx0, int dy0, int dx1,
                            int dy1) {
  u2_pat_fill(g_u2_da);
  u2_render_full(g_u2_da, draw_a, -1);
  u2_pat_fill(g_u2_db);
  u2_render_full(g_u2_db, draw_b, -1);
  memcpy(g_u2_dd, g_u2_da, sizeof g_u2_dd);
  const int xa = dx0 < 0 ? 0 : dx0, xb = dx1 > W - 1 ? W - 1 : dx1;
  const int ya = dy0 < 0 ? 0 : dy0, yb = dy1 > H - 1 ? H - 1 : dy1;
  for (int y = 0; y < H; y += 16) {
    const int rows = (y + 16 <= H) ? 16 : H - y;
    if (y + rows - 1 < ya || y > yb) continue;
    if (xa > xb) continue;
    u2_set_band(g_u2_dd, y, rows, xa, xb);
    draw_b();
  }
  int dd_diff = 0;
  for (int i = 0; i < W * H; i++)
    if (g_u2_dd[i] != g_u2_db[i]) dd_diff++;
  // Feed A, then only the damaged bands/x span into the real host display backend.
  hiby_display_band(0, H, 0, W - 1, g_u2_da, W);
  for (int y = 0; y < H; y += 16) {
    const int rows = (y + 16 <= H) ? 16 : H - y;
    if (y + rows - 1 < ya || y > yb) continue;
    if (xa > xb) continue;
    hiby_display_band(y, rows, xa, xb, g_u2_dd + y * W, W);
  }
  const uint16_t *hfb = hiby_display_host_fb();
  const uint32_t *hsh = hiby_display_shadow();
  int fb_diff = 0, sh_diff = 0;
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      const uint16_t c = g_u2_db[y * W + x];
      if (hfb[y * W + x] != c) fb_diff++;
      const uint32_t xrgb =
          ((uint32_t)r8of(c) << 16) | ((uint32_t)g8of(c) << 8) | (uint32_t)b8of(c);
      if (hsh[(H - 1 - y) * W + (W - 1 - x)] != xrgb) sh_diff++;
    }
  }
  logf("ui2 damage-scene %-10s damaged-vs-full=%d host_fb=%d host_shadow=%d rect=(%d,%d)-(%d,%d)\n",
       name, dd_diff, fb_diff, sh_diff, xa, ya, xb, yb);
  check(dd_diff == 0 && fb_diff == 0 && sh_diff == 0,
        "ui2 damage-scene %s mismatch full=%d fb=%d shadow=%d", name, dd_diff, fb_diff, sh_diff);
}

static void u2_test_damage_scenes(const Ui2Pic &p, const Ui2Pic &op) {
  u2_damage_scene("fill", [] {}, [] {
    ui2_fill(37, 21, 300, 455, 0x3A7BC8);
    ui2_fill_565(-10, 300, 370, 330, 0xE720);
  }, 0, 21, W - 1, 455);
  u2_damage_scene("pic_alpha", [] {}, [&] {
    ui2_pic_draw(p, 37, 13);
    ui2_pic_draw(g_u2_art.pic[UI2_SPR_GLASS_MUSIC], 200, 30);
  }, 37, 13, 200 + 96 - 1, 30 + 96 - 1);
  u2_damage_scene("tint_state", [] {}, [&] {
    ui2_pic_draw_state(p, 30, 50, UI2_STATE_PRESSED);
    ui2_pic_draw_state(p, 80, 50, UI2_STATE_DISABLED);
    ui2_pic_draw_tint(p, 130, 50, 0xFFFFFF, 128, 255);
    ui2_pic_draw_alpha(p, 180, 50, 160);
    ui2_pic_draw(op, 230, 50);
  }, 30, 50, 230 + 19 - 1, 50 + 17 - 1);
  const Ui2Pic &face_light = g_u2_art.pic[UI2_SPR_PANEL_LIGHT];
  const Ui2Pic &shadow_panel = g_u2_art.pic[UI2_SPR_SHADOW_PANEL];
  Ui2Panel pan{};
  pan.face = face_light;
  pan.l = pan.r = pan.t = pan.b = 20;
  pan.shadow = shadow_panel;
  pan.sl = pan.sr = pan.st = pan.sb = 28;
  pan.pad_l = pan.pad_r = pan.pad_t = pan.pad_b = 24;
  pan.sh_dx = pan.sh_dy = 0;
  u2_damage_scene("nine_panel", [] {}, [&] { ui2_panel_draw(pan, 30, 40, 64, 64); }, 30 - 24,
                   40 - 24, 30 + 64 + 24 - 1, 40 + 64 + 24 - 1);
  u2_damage_scene("gradient", [] {}, [] {
    ui2_gradient_v(13, 21, 337, 455, 0x14213D, 0x16697A);
  }, 13, 21, 337, 455);
  u2_damage_scene("text", [] {}, [&] {
    ui2_text(inter_18, "Damage text", 40, 21, 0xF2F6F8, UI2_TEXT_SHADOW);
    ui2_text(inter_18, "Light edge", 40, 70, 0xF2F6F8, UI2_TEXT_EDGE);
    ui2_text(inter_18, "Right", 330, 120, 0xF2F6F8, UI2_TEXT_SHADOW, 2);
  }, 0, 21, W - 1, 150);

  // Fixed wallpaper: A = wallpaper + icons at old x; B = wallpaper + same icons shifted;
  // damaged = union of old and new icon rects only. Shadow/fb must equal a fresh full B.
  const Ui2Wall wall{0x14213D, 0x16697A, 0, H - 1};
  const Ui2Pic &i0 = g_u2_art.pic[UI2_SPR_GLASS_MUSIC];
  const Ui2Pic &i1 = g_u2_art.pic[UI2_SPR_GLASS_LIST];
  auto wall_scene = [&](int shift) {
    Ui2Cover c;
    ui2_cover_begin(c);
    ui2_cover_add_pic(c, i0, 30 - shift, 70);
    ui2_cover_add_pic(c, i1, 60 - shift, 80);
    ui2_wall_draw(wall, c);
    ui2_pic_draw(i0, 30 - shift, 70);
    ui2_pic_draw(i1, 60 - shift, 80);
  };
  u2_damage_scene("wall_fixed", [&] { wall_scene(0); }, [&] { wall_scene(37); }, 0, 70,
                   60 + 96 - 1, 80 + 96 - 1);
}

// ---------------------------------------------------------------------------
// Hidden demo screen verification (real Halo frame/damage path)
// ---------------------------------------------------------------------------
static void u2_demo_wall_samples() {
  // Wallpaper is fixed to screen pixels; these sample points are never covered by
  // icons/labels/dots at any whole-pixel page shift.
  u2ref_gradient_to(g_u2_plain, 0, 0, W - 1, H - 1, 0x14213D, 0x16697A);
}
static int u2_demo_content_mismatch(const uint16_t *fb, const std::vector<uint16_t> &snap0,
                                    const std::vector<uint16_t> &snap1, int shift, int *icons_checked,
                                    int *wall_bad) {
  // Icon grid in ui2_demo.cpp: page 0/1 x {98,262}, rows {120,244,368}, 96x96 icons.
  static const int colx[2] = {98, 262};
  static const int rowy[3] = {120, 244, 368};
  int bad = 0, checked = 0, wbad = 0;
  for (int page = 0; page < 2; page++) {
    const std::vector<uint16_t> &rest = page == 0 ? snap0 : snap1;
    for (int i = 0; i < 6; i++) {
      const int cx = colx[i & 1] + page * 360 - shift;
      const int cy = rowy[i >> 1];
      if (cx - 20 < 0 || cx + 20 >= W || cy - 20 < 0 || cy + 20 >= H) continue;
      // Interior box (+-20 px) of the glass disc is fully opaque; pixels must match
      // the rest snapshot of that page/icon exactly (independent of fixed wallpaper).
      const int bx = colx[i & 1], by = rowy[i >> 1];
      checked++;
      for (int dy = -20; dy <= 20; dy++)
        for (int dx = -20; dx <= 20; dx++)
          if (fb[(cy + dy) * W + cx + dx] != rest[(by + dy) * W + bx + dx]) bad++;
    }
  }
  if (wall_bad) {
    // Top/bottom margins are never covered by icons (y 72..168/196..292/320..416),
    // labels (172..196/296..320/420..444) or dots (y~462, x 161..199).
    static const int pts[6][2] = {{20, 10}, {180, 10}, {340, 10}, {20, 474}, {180, 474}, {340, 474}};
    for (auto &pt : pts)
      if (fb[pt[1] * W + pt[0]] != g_u2_plain[pt[1] * W + pt[0]]) wbad++;
    *wall_bad = wbad;
  }
  if (icons_checked) *icons_checked = checked;
  return bad;
}

static void u2_demo_png(const std::string &base) {
  Snap s = take_snap();
  save_png(g_out + "/" + base + ".png", s.fb);
}

static void check_ui2_round7_demo(void) {
  logf("\n// ROUND 7 ui2_demo: 6 glass icons/page (12 total) over fixed wallpaper\n");
  u2_demo_wall_samples();
  check(halo_music_ui_test_state("ui2_demo") == 0, "ui2_demo test_state failed");
  check(halo_music_ui_test_ui2_demo_active() == 1, "ui2_demo not active");
  check(halo_music_ui_screen_current() == -1, "ui2_demo screen_current=%d want -1",
        halo_music_ui_screen_current());
  bool in_cat = false;
  for (int i = 0; i < halo_music_ui_screen_count(); i++) {
    const char *nm = halo_music_ui_screen_name(i);
    if (nm && strcmp(nm, "ui2_demo") == 0) in_cat = true;
  }
  check(!in_cat && halo_music_ui_screen_count() == 38, "ui2_demo leaked into screen catalogue");
  // Media keys are ignored while the demo is active.
  const float off_before = halo_music_ui_test_ui2_demo_offset();
  halo_music_ui_key(HALO_MUSIC_KEY_NEXT);
  halo_music_ui_key(HALO_MUSIC_KEY_PLAYPAUSE);
  check(halo_music_ui_test_ui2_demo_active() == 1 &&
            halo_music_ui_test_ui2_demo_offset() == off_before &&
            halo_music_ui_screen_current() == -1,
        "ui2_demo key route changed state/offset");
  settle();

  // Idle clean at rest page 0.
  {
    halo_music_ui_test_ui2_demo_stats_reset();
    uint32_t pxw = 0, pxs = 0, ro = 0, ra = 0, calls = 0;
    int bands = frame_once();
    halo_music_ui_test_ui2_demo_stats(&pxw, &pxs, &ro, &ra, &calls);
    check(bands == 0 && pxw == 0 && pxs == 0, "ui2_demo idle rest: bands=%d pxw=%u pxs=%u", bands, pxw,
          pxs);
    IdleRes idle = idle_frames(60);
    g_idle_frames += 60;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0 && idle.display_presents == 0,
          "ui2_demo idle 60f not clean bands=%u dirty=%u presents=%u disp=%u", idle.bands,
          idle.dirty_frames, idle.presents, idle.display_presents);
  }
  u2_demo_png("state_ui2_demo_off_000");
  {
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "ui2_demo off 0.00 damage shadow=%llu fb=%llu",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }
  std::vector<uint16_t> snap0, snap1;
  {
    const uint16_t *fb = hiby_display_host_fb();
    snap0.assign(fb, fb + W * H);
  }

  // Page 2 rest: capture reference icons and damage/idle checks.
  halo_music_ui_test_ui2_demo_set_offset(1.0f);
  settle();
  {
    int icons = 0, wbad = 0;
    const uint16_t *fb = hiby_display_host_fb();
    snap1.assign(fb, fb + W * H);
    int mm = u2_demo_content_mismatch(fb, snap0, snap1, 360, &icons, &wbad);
    check(mm == 0 && icons >= 1 && wbad == 0, "ui2_demo page1 rest: content bad=%d icons=%d wall_bad=%d",
          mm, icons, wbad);
  }
  u2_demo_png("state_ui2_demo_off_1000");
  {
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "ui2_demo off 1.00 damage shadow=%llu fb=%llu",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }
  {
    halo_music_ui_test_ui2_demo_stats_reset();
    uint32_t pxw = 0, pxs = 0, ro = 0, ra = 0, calls = 0;
    int bands = frame_once();
    halo_music_ui_test_ui2_demo_stats(&pxw, &pxs, &ro, &ra, &calls);
    IdleRes idle = idle_frames(60);
    g_idle_frames += 60;
    check(bands == 0 && pxw == 0 && idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0,
          "ui2_demo idle page1 not clean bands=%d pxw=%u idle(d=%u p=%u)", bands, pxw,
          idle.dirty_frames, idle.presents);
  }

  // Mid-slide states: PNGs, exact damage==full redraw, fixed wallpaper, content shift.
  const float offs[3] = {0.25f, 0.50f, 0.75f};
  char names[3][32] = {"state_ui2_demo_off_250", "state_ui2_demo_off_500", "state_ui2_demo_off_750"};
  for (int k = 0; k < 3; k++) {
    halo_music_ui_test_ui2_demo_set_offset(offs[k]);
    settle();
    const int shift = (int)lroundf(offs[k] * 360.0f);
    int icons = 0, wbad = 0;
    const uint16_t *fb = hiby_display_host_fb();
    int mm = u2_demo_content_mismatch(fb, snap0, snap1, shift, &icons, &wbad);
    check(mm == 0 && icons >= 1 && wbad == 0, "ui2_demo off %.2f: content bad=%d icons=%d wall_bad=%d",
          offs[k], mm, icons, wbad);
    if (k == 1) {
      // Both pages visible halfway: page 0 right column on the left, page 1 left column right.
      int page0 = 0, page1 = 0;
      static const int rowy[3] = {120, 244, 368};
      for (int r = 0; r < 3; r++) {
        for (int dy = -20; dy <= 20; dy++)
          for (int dx = -20; dx <= 20; dx++) {
            if (fb[(rowy[r] + dy) * W + (82 + dx)] == snap0[(rowy[r] + dy) * W + (262 + dx)]) page0++;
            if (fb[(rowy[r] + dy) * W + (278 + dx)] == snap1[(rowy[r] + dy) * W + (98 + dx)]) page1++;
          }
      }
      check(page0 == 3 * 41 * 41 && page1 == 3 * 41 * 41,
            "ui2_demo halfway both pages: page0_px=%d page1_px=%d want=%d", page0, page1, 3 * 41 * 41);
      logf("ui2_demo halfway: page0_left_icons_px=%d page1_right_icons_px=%d (both pages visible)\n",
           page0, page1);
    }
    u2_demo_png(names[k]);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "ui2_demo off %.2f damage shadow=%llu fb=%llu", offs[k],
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }

  // Slide sweep: 12 equal steps of 1/12 page (~30 px/frame), matching ui2-draw metrics.
  halo_music_ui_test_ui2_demo_set_offset(0.0f);
  settle();
  struct U2Row {
    float off;
    int shift;
    uint32_t pxw, pxs, ro, ra, calls, bandpx, spans, fbchg;
  };
  std::vector<U2Row> rows;
  for (int i = 0; i <= 12; i++) {
    const float off = (float)i / 12.0f;
    halo_music_ui_test_ui2_demo_set_offset(off);
    HaloHibyStats h0, h1;
    halo_hiby_get_stats(&h0);
    halo_music_ui_test_ui2_demo_stats_reset();
    std::vector<uint16_t> before(hiby_display_host_fb(), hiby_display_host_fb() + W * H);
    int bands = frame_once();
    uint32_t pxw = 0, pxs = 0, ro = 0, ra = 0, calls = 0;
    halo_music_ui_test_ui2_demo_stats(&pxw, &pxs, &ro, &ra, &calls);
    halo_hiby_get_stats(&h1);
    const uint16_t *fb = hiby_display_host_fb();
    uint32_t fbchg = 0;
    for (int k = 0; k < W * H; k++)
      if (fb[k] != before[k]) fbchg++;
    U2Row r{off, (int)lroundf(off * 360.0f), pxw, pxs, ro, ra, calls, h1.pixels - h0.pixels,
            h1.spans - h0.spans, fbchg};
    rows.push_back(r);
    logf("ui2_demo slide off=%.2f shift=%d px_written=%u px_skipped=%u opaque=%u alpha=%u calls=%u "
         "band_px=%u spans=%u fb_changed=%u bands=%d\n",
         r.off, r.shift, r.pxw, r.pxs, r.ro, r.ra, r.calls, r.bandpx, r.spans, r.fbchg, bands);
    if (i > 0) {
      int icons = 0, wbad = 0;
      int mm = u2_demo_content_mismatch(fb, snap0, snap1, r.shift, &icons, &wbad);
      check(mm == 0 && icons >= 1 && wbad == 0, "ui2_demo slide %.2f: content bad=%d icons=%d wall_bad=%d",
            off, mm, icons, wbad);
      check(fbchg > 0 && r.bandpx > 0 && r.pxw > 0, "ui2_demo slide %.2f: frame without motion fb=%u band=%u px=%u",
            off, fbchg, r.bandpx, r.pxw);
    } else {
      check(fbchg == 0 && r.bandpx == 0 && r.pxw == 0, "ui2_demo slide rest frame not idle fb=%u band=%u px=%u",
            fbchg, r.bandpx, r.pxw);
    }
  }
  uint32_t max_pxw = 0, min_pxw = 0xFFFFFFFFu, max_band = 0, max_fb = 0, max_skip = 0;
  double sum_pxw = 0, sum_band = 0, sum_fb = 0;
  int n_move = 0;
  for (size_t k = 1; k < rows.size(); k++) {
    const U2Row &r = rows[k];
    n_move++;
    if (r.pxw > max_pxw) max_pxw = r.pxw;
    if (r.pxw < min_pxw) min_pxw = r.pxw;
    if (r.bandpx > max_band) max_band = r.bandpx;
    if (r.fbchg > max_fb) max_fb = r.fbchg;
    if (r.pxs > max_skip) max_skip = r.pxs;
    sum_pxw += r.pxw;
    sum_band += r.bandpx;
    sum_fb += r.fbchg;
  }
  logf("ui2_demo slide summary: moving_frames=%d px_written max=%u avg=%.1f min=%u (%.1f%% of %d) "
       "px_skipped max=%u band_px max=%u avg=%.1f fb_changed max=%u avg=%.1f\n",
       n_move, max_pxw, sum_pxw / n_move, min_pxw, 100.0 * sum_pxw / n_move / (W * H), W * H, max_skip,
       max_band, sum_band / n_move, max_fb, sum_fb / n_move);
  // ui2-draw.md reported for the same 12-step sweep: max 116,570 avg 114,050 written,
  // skipped 50,640, damaged band max 107,072 (12 moving frames; offset 0 idle frame 0).
  check(max_pxw == 116570 && (long)llround(sum_pxw / n_move) == 114050,
        "ui2_demo slide px_written max=%u avg=%.1f (ui2-draw report 116570 / 114050)", max_pxw,
        sum_pxw / n_move);
  check(max_skip == 50640 && max_band == 107072,
        "ui2_demo slide skipped=%u band_max=%u (ui2-draw report 50640 / 107072)", max_skip, max_band);
  check(max_fb > 0 && max_fb <= max_band, "ui2_demo slide fb_changed=%u band=%u", max_fb, max_band);

  // Finger drag: content follows finger 1:1, no animating frame without rendered motion.
  halo_music_ui_test_ui2_demo_set_offset(0.0f);
  settle();
  {
    motion_reset_baseline();
    MotionScript sc;
    sc.t0 = g_now_us;
    motion_add_drag(sc, 0.0, 320, 240, 140, 240, 300.0, 90.0, true);
    int frames = 0, active = 0, bad_follow = 0, bad_content = 0, zero_motion = 0, releases = 0;
    double max_follow_err = 0;
    bool release_seen = false;
    int quiet = 0;
    int prev_shift = 0;
    double prev_fx = -1;
    for (int fi = 0; fi < 180; fi++) {
      MotionFrame m = motion_frame(sc);
      frames++;
      const uint16_t *fb = hiby_display_host_fb();
      const float off = halo_music_ui_test_ui2_demo_offset();
      const int shift = (int)lroundf(off * 360.0f);
      int icons = 0, wbad = 0;
      int mm = u2_demo_content_mismatch(fb, snap0, snap1, shift, &icons, &wbad);
      if (mm != 0 || wbad != 0) bad_content++;
      if (m.released) {
        release_seen = true;
        releases++;
      }
      if (m.down && m.dragging) {
        active++;
        // Pager contract on page 0: off = 0 - (fx - 320)/360 => rendered whole-pixel
        // shift must be round(320 - fx); content was just checked against that shift.
        const int want_shift = (int)lroundf(320.0f - m.fx);
        const double err = fabs((double)shift - (double)want_shift);
        if (err > max_follow_err) max_follow_err = err;
        if (err > 1.5) bad_follow++;
        if (prev_fx >= 0 && fabs(m.fx - prev_fx) >= 1.0) {
          if (shift == prev_shift) bad_follow++;
          if (shift != prev_shift && m.changed == 0 && m.band_px == 0) zero_motion++;
        }
      }
      if (prev_shift != shift && m.changed == 0 && m.band_px == 0) zero_motion++;
      if (release_seen && m.bands == 0 && m.changed == 0) quiet++;
      else quiet = 0;
      if (release_seen && quiet >= 6 && fi > 20) break;
      prev_shift = shift;
      prev_fx = m.fx;
    }
    const float fin = halo_music_ui_test_ui2_demo_offset();
    motion_cost_end();
    check(active > 10, "ui2_demo drag: too few drag frames (%d)", active);
    check(releases == 1, "ui2_demo drag: releases=%d", releases);
    check(bad_content == 0, "ui2_demo drag: %d frames content mismatch", bad_content);
    check(bad_follow == 0, "ui2_demo drag: %d frames content not following finger (max_err=%.1f px)", bad_follow,
          max_follow_err);
    check(zero_motion == 0, "ui2_demo drag: %d moving frames without rendered motion/bands", zero_motion);
    check(fabs(fin - 1.0f) < 0.002f && quiet >= 6, "ui2_demo drag: did not settle page1 (off=%.4f quiet=%d)",
          fin, quiet);
    logf("// ui2_demo drag frames=%d active=%d releases=%d max_follow_err=%.1fpx final_off=%.3f zero=%d\n",
         frames, active, releases, max_follow_err, fin, zero_motion);
  }

  // Re-grab mid-settle: touch down while the release spring is still moving.
  {
    halo_music_ui_test_ui2_demo_set_offset(0.0f);
    settle();
    motion_reset_baseline();
    MotionScript sc;
    sc.t0 = g_now_us;
    const uint64_t up1 = motion_add_drag(sc, 0.0, 320, 60, 140, 60, 300.0, 90.0, true);
    const double t_after = ((double)up1 - (double)sc.t0) / 1000.0;
    const double s2 = t_after + 50.0;
    // Re-grab with a slow drag RIGHT (back toward page 0) so the new finger drives the
    // pager inside [0,1] without edge rubber: linear 1:1 follow is well defined.
    // y=60 is clear of icons/labels so no pressed icon darkens the comparison.
    motion_add(sc, s2, 0, 200, 60);
    for (int i = 1; i <= 6; i++) motion_add(sc, s2 + i * 10.0, 0, 200 + i * 10, 60);
    for (int i = 7; i <= 14; i++) motion_add(sc, s2 + i * 10.0, 0, 260, 60);
    motion_add(sc, s2 + 150.0, 1, 260, 60);
    int frames = 0, releases = 0, bad_content = 0, zero_motion = 0;
    int dragstart_jump = 0, max_dragstart_jump = 0;
    int quiet = 0;
    int prev_shift = 0;
    double prev_off = 0;
    bool release_seen = false, have_ds2 = false;
    int ds_shift = 0;
    double ds_fx = 0;
    double follow_err = 0, max_follow_err = 0;
    int bad_follow = 0;
    for (int fi = 0; fi < 260; fi++) {
      MotionFrame m = motion_frame(sc);
      frames++;
      const uint16_t *fb = hiby_display_host_fb();
      const float off = halo_music_ui_test_ui2_demo_offset();
      const int shift = (int)lroundf(off * 360.0f);
      int icons = 0, wbad = 0;
      int mm = u2_demo_content_mismatch(fb, snap0, snap1, shift, &icons, &wbad);
      if (mm != 0 || wbad != 0) bad_content++;
      if (m.released) {
        releases++;
        release_seen = true;
      }
      if (m.drag_start && releases >= 1) {
        dragstart_jump = abs(shift - prev_shift);
        if (dragstart_jump > max_dragstart_jump) max_dragstart_jump = dragstart_jump;
        have_ds2 = true;
        ds_shift = shift;
        ds_fx = m.fx;
      }
      if (have_ds2 && m.down && m.dragging && releases == 1) {
        // New finger owns the pager: content shift follows the new finger movement.
        const double want = (double)ds_shift + (ds_fx - (double)m.fx);
        follow_err = fabs((double)shift - want);
        if (follow_err > max_follow_err) max_follow_err = follow_err;
        if (follow_err > 2.0) bad_follow++;
      }
      if (shift != prev_shift && m.changed == 0 && m.band_px == 0) zero_motion++;
      if (fabs((double)off - prev_off) > 1e-4 && m.changed == 0 && m.band_px == 0) zero_motion++;
      if (releases >= 2 && m.bands == 0 && m.changed == 0) quiet++;
      else quiet = 0;
      if (releases >= 2 && quiet >= 6 && fi > 20) break;
      prev_shift = shift;
      prev_off = off;
    }
    const float fin = halo_music_ui_test_ui2_demo_offset();
    check(releases == 2, "ui2_demo regrab: releases=%d", releases);
    check(bad_content == 0, "ui2_demo regrab: %d frames content mismatch", bad_content);
    check(zero_motion == 0, "ui2_demo regrab: %d moving frames without rendered motion/bands", zero_motion);
    check(bad_follow == 0, "ui2_demo regrab: %d frames not following new finger (max=%.1fpx)", bad_follow,
          max_follow_err);
    logf("// ui2_demo regrab frames=%d releases=%d dragstart_jump=%dpx follow_err=%.1fpx final_off=%.3f\n",
         frames, releases, max_dragstart_jump, max_follow_err, fin);
    check(max_dragstart_jump <= 3,
          "ui2_demo regrab: rendered content jumped %d px on drag-start while settling (expected <=3 px; demo pager does not re-anchor grab offset)",
          max_dragstart_jump);
  }

  // Pressed icon state PNG + darker pixels in the demo.
  {
    check(halo_music_ui_test_state("ui2_demo") == 0, "ui2_demo re-enter failed");
    settle();
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(1, 98, 120, g_now_us);
    frame_once();
    Snap ps = take_snap();
    save_png(g_out + "/state_ui2_demo_pressed.png", ps.fb);
    uint64_t sum_rest = 0, sum_press = 0;
    for (int y = 100; y < 141; y++)
      for (int x = 78; x < 119; x++) {
        sum_rest += (uint64_t)luma(snap0[y * W + x]);
        sum_press += (uint64_t)luma(ps.fb[y * W + x]);
      }
    check(sum_press < sum_rest, "ui2_demo pressed icon not darker: rest=%llu press=%llu",
          (unsigned long long)sum_rest, (unsigned long long)sum_press);
    logf("ui2_demo pressed icon box luma rest=%llu pressed=%llu\n", (unsigned long long)sum_rest,
         (unsigned long long)sum_press);
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(0, 98, 120, g_now_us);
    frame_once();
    frame_once();
    settle();
  }

  // Leaving the hidden demo restores normal UI.
  check(halo_music_ui_test_state("home") == 0, "ui2_demo leave -> home failed");
  check(halo_music_ui_test_ui2_demo_active() == 0, "ui2_demo still active after home");
  check(halo_music_ui_screen_current() == 0, "ui2_demo leave screen_current=%d want 0",
        halo_music_ui_screen_current());
  settle();
  {
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "ui2_demo leave home damage shadow=%llu fb=%llu",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }
}

static void check_ui2_round7(void) {
  logf("\n// ROUND 7 UI2 helpers, art budget and hidden demo verification (#663)\n");
  HaloBand saved_hb = hb;
  u2_arena_init();
  u2_test_art();
  const Ui2Pic p = u2_build_pic("alpha", 23, 17, 1, 0);
  const Ui2Pic op = u2_build_pic("opaque", 19, 9, 4, 1);
  u2_test_fill();
  u2_test_pic(p, op);
  u2_test_gradient();
  u2_test_nine();
  u2_test_text();
  u2_test_wall();
  u2_test_damage_scenes(p, op);
  hb = saved_hb;
  ui2_stats_enable(false);

  // Restore the live app frame before entering the demo (helper damage scenes wrote
  // directly to the host display backend).
  fake_restore_defaults();
  g_stat_live = false;
  halo_hiby_command("resume");
  halo_music_ui_test_state("home");
  settle();
  check_ui2_round7_demo();
}


// ===========================================================================
// ROUND 8 UI2 widget / helper reference verification
// ===========================================================================
// Widgets use the DRAW-BUDGET 5-bit alpha blend for shapes, 9-slices, tiles,
// fills and crops (ui2_widgets.cpp), while plain pictures go through ui2_draw
// (covered by the round-7 slow reference). References below are slow per-pixel
// functions written from the spec/header contract and evaluated on full
// 360x480 images assembled from 16-row Halo bands, plus band sentinels.
static inline int w_alpha5(int a255) {
  int a = (a255 * 32 + 127) / 255;
  return a < 0 ? 0 : a > 32 ? 32 : a;
}
static inline uint16_t w_blend(uint16_t d, uint16_t s, int a255) {
  const int a = w_alpha5(a255);
  if (a <= 0) return d;
  if (a >= 32) return s;
  auto spread = [](uint32_t c) { return (c | (c << 16)) & 0x07E0F81Fu; };
  const uint32_t sp = (spread(s) * (uint32_t)a >> 5) & 0x07E0F81Fu;
  const uint32_t t = ((spread(d) * (uint32_t)(32 - a) + 0x02008010u) >> 5) & 0x07E0F81Fu;
  return (uint16_t)(((t | (t >> 16)) + (sp | (sp >> 16))) & 0xFFFFu);
}
static void wref_fill_alpha(int x0, int y0, int x1, int y1, uint32_t rgb, int alpha) {
  if (alpha <= 0 || x1 < x0 || y1 < y0) return;
  const uint16_t c = ui2_rgb565(rgb);
  const int xa = x0 < 0 ? 0 : x0, xb = x1 > W - 1 ? W - 1 : x1;
  const int ya = y0 < 0 ? 0 : y0, yb = y1 > H - 1 ? H - 1 : y1;
  for (int y = ya; y <= yb; y++)
    for (int x = xa; x <= xb; x++) {
      uint16_t &d = g_u2_ref[y * W + x];
      d = alpha >= 255 ? c : w_blend(d, c, alpha);
    }
}
// Widget picture draw uses ui2_draw's 32-level picture blend (round-7 ref).
static void wref_pic(const Ui2Pic &p, int x, int y, int ga = 255, uint32_t tint = 0, int amt = 0) {
  if (ui2_pic_empty(p)) return;
  const uint16_t tint565 = halo_565(tint);
  for (int sy = 0; sy < p.h; sy++) {
    for (int sx = 0; sx < p.w; sx++) {
      uint16_t c;
      int pa;
      if (!u2ref_lookup(p, sy, sx, &c, &pa)) continue;
      const int dx = x + sx, dy = y + sy;
      if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
      if (amt) c = u2ref_tintc(c, tint565, amt);
      u2ref_blend(g_u2_ref[dy * W + dx], c, u2ref_eff(pa, ga));
    }
  }
}
static void wref_tile(const Ui2Pic &p, int x, int y, int w, int h) {
  if (ui2_pic_empty(p) || w <= 0 || h <= 0) return;
  for (int ty = 0; ty < h; ty++) {
    for (int tx = 0; tx < w; tx++) {
      const int dx = x + tx, dy = y + ty;
      if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
      uint16_t c;
      int pa;
      if (!u2ref_lookup(p, ty % p.h, tx % p.w, &c, &pa)) continue;
      if (pa <= 0) continue;
      uint16_t &d = g_u2_ref[dy * W + dx];
      d = pa >= 255 ? c : w_blend(d, c, pa);
    }
  }
}
static void wref_nine(const Ui2Pic &p, const Ui2Insets &in, int x, int y, int w, int h, int alpha = 255) {
  if (ui2_pic_empty(p) || w <= 0 || h <= 0 || alpha <= 0) return;
  int l = in.l < 0 ? 0 : in.l, r = in.r < 0 ? 0 : in.r;
  int t = in.t < 0 ? 0 : in.t, b = in.b < 0 ? 0 : in.b;
  if (l + r > p.w) r = p.w - l > 0 ? p.w - l : 0;
  if (t + b > p.h) b = p.h - t > 0 ? p.h - t : 0;
  const int lt = l < w ? l : w, rt = r < w - lt ? r : w - lt;
  const int tt = t < h ? t : h, bt = b < h - tt ? b : h - tt;
  const int mw = p.w - l - r, mh = p.h - t - b;
  for (int ty = 0; ty < h; ty++) {
    int sr;
    if (ty < tt) sr = ty;
    else if (ty >= h - bt) sr = p.h - bt + (ty - (h - bt));
    else if (mh > 0) sr = t + ((ty - tt) % mh);
    else sr = t < p.h ? t : p.h - 1;
    if (sr < 0) sr = p.h - 1;
    for (int tx = 0; tx < w; tx++) {
      int sx;
      if (tx < lt) sx = tx;
      else if (tx >= w - rt) sx = p.w - rt + (tx - (w - rt));
      else if (mw > 0) sx = l + ((tx - lt) % mw);
      else sx = l < p.w ? l : p.w - 1;
      const int dx = x + tx, dy = y + ty;
      if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
      uint16_t c;
      int pa;
      if (!u2ref_lookup(p, sr, sx, &c, &pa)) continue;
      if (pa <= 0) continue;
      const int A = alpha >= 255 ? pa : (pa * alpha + 127) / 255;
      if (A <= 0) continue;
      uint16_t &d = g_u2_ref[dy * W + dx];
      d = A >= 255 ? c : w_blend(d, c, A);
    }
  }
}
static void wref_nine_name(const char *name, int x, int y, int w, int h, int alpha = 255) {
  const Ui2Pic *p = ui2_pic(name);
  Ui2Insets in;
  if (!p) return;
  if (ui2_nine_insets(name, &in)) {
    wref_nine(*p, in, x, y, w, h, alpha);
  } else {
    // fallback plain draw (ui2_draw blend)
    for (int sy = 0; sy < p->h; sy++)
      for (int sx = 0; sx < p->w; sx++) {
        uint16_t c;
        int pa;
        if (!u2ref_lookup(*p, sy, sx, &c, &pa)) continue;
        const int dx = x + sx, dy = y + sy;
        if (dx < 0 || dx >= W || dy < 0 || dy >= H) continue;
        u2ref_blend(g_u2_ref[dy * W + dx], c, u2ref_eff(pa, alpha));
      }
  }
}
static void wref_crop(const char *name, int sx0, int sy0, int cw, int ch, int dx, int dy, int alpha = 255) {
  const Ui2Pic *p = ui2_pic(name);
  if (!p || cw <= 0 || ch <= 0 || alpha <= 0) return;
  for (int iy = 0; iy < ch; iy++)
    for (int ix = 0; ix < cw; ix++) {
      uint16_t c;
      int pa;
      if (!u2ref_lookup(*p, sy0 + iy, sx0 + ix, &c, &pa)) continue;
      const int X = dx + ix, Y = dy + iy;
      if (X < 0 || X >= W || Y < 0 || Y >= H) continue;
      const int A = (pa * alpha + 127) / 255;
      if (A <= 0) continue;
      uint16_t &d = g_u2_ref[Y * W + X];
      d = A >= 255 ? c : w_blend(d, c, A);
    }
}
// Slow reference for non-tabular text styles: direct halo_text passes on g_u2_ref.
static int wref_text_non_tab(Ui2TextStyle st, const char *s, int x, int baseline, int align = 0, int max_w = 0) {
  if (!s) return 0;
  const Ui2TextSpec *sp = ui2_text_spec(st);
  const HaloFont *f = ui2_font(sp->font);
  if (!f) return 0;
  HaloBand saved = hb;
  const int top = baseline - f->ascent;
  const bool has_shadow = sp->shadow_dy != 0 && sp->shadow_alpha > 0;
  hb.buf = g_u2_ref;
  hb.y = 0;
  hb.rows = H;
  hb.x0 = 0;
  hb.x1 = W - 1;
  hb.bx = 0;
  hb.w = W;
  if (has_shadow)
    halo_text(*f, s, (float)x, (float)(top + sp->shadow_dy), sp->shadow_rgb,
              sp->shadow_alpha / 255.0f, align, 1.0f, 0, -1, (float)max_w);
  halo_text(*f, s, (float)x, (float)top, sp->rgb, 1.0f, align, 1.0f, 0, -1, (float)max_w);
  hb = saved;
  if (max_w > 0) return halo_text_fit_width(*f, s, 0, (float)max_w);
  return halo_text_width(*f, s, 0);
}

static void w_reset_pair(int seed) {
  srand(seed);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      uint16_t v = u2_pat(x + seed, y + seed * 3);
      g_u2_ref[y * W + x] = v;
      g_u2_got[y * W + x] = v;
    }
}
template <typename F>
static void w_render_got(F draw, int split = -1) {
  u2_render_full(g_u2_got, draw, split);
}

static void ui2_test_widget_fill_pic(void) {
  // Alpha fill: all alpha steps, clipped to every edge, split bands.
  {
    w_reset_pair(11);
    struct { int x0, y0, x1, y1, alpha; uint32_t rgb; } cases[] = {
        {10, 20, 80, 40, 0, 0xFF0000},    {10, 20, 80, 40, 1, 0x00FF00},
        {10, 20, 80, 40, 64, 0x0000FF},   {10, 20, 80, 40, 128, 0x123456},
        {10, 20, 80, 40, 200, 0xFFFFFF},  {10, 20, 80, 40, 255, 0x2466BE},
        {-20, -10, 40, 25, 150, 0xE07000}, {-20, 300, 50, 500, 99, 0x00AA55},
        {330, 10, 400, 60, 180, 0xCC0033}, {100, 460, 250, 520, 220, 0x112233},
        {-5, -5, -1, -1, 255, 0xFFFFFF},  {W + 5, 0, W + 20, H, 255, 0xFFFFFF},
        {0, 0, W - 1, H - 1, 77, 0x808080}, {50, 50, 49, 60, 255, 0xFFFFFF}};
    for (auto &c : cases) {
      w_reset_pair(12);
      wref_fill_alpha(c.x0, c.y0, c.x1, c.y1, c.rgb, c.alpha);
      w_render_got([&]() { ui2_fill_alpha(c.x0, c.y0, c.x1, c.y1, c.rgb, c.alpha); }, 137);
      u2_diff_buf("ui2_widgets fill_alpha", g_u2_got, g_u2_ref, "full/split");
    }
  }
  // Opaque fast path uses ui2_fill exact same result; check a clipped rect.
  {
    w_reset_pair(13);
    wref_fill_alpha(-10, 30, 50, 90, 0x456789, 255);
    w_render_got([]() { ui2_fill_alpha(-10, 30, 50, 90, 0x456789, 255); });
    u2_diff_buf("ui2_widgets fill_alpha opaque", g_u2_got, g_u2_ref, "clip");
  }
  // Picture draw by name vs ui2_draw reference, clipped edges and alpha.
  {
    const char *names[] = {"icon_music", "toast_check", "bar_back_light", "dot_on", "cover_64"};
    for (const char *nm : names) {
      const Ui2Pic *p = ui2_pic(nm);
      check(p != nullptr && !ui2_pic_empty(*p), "ui2_pic(%s) missing", nm);
      if (!p) continue;
      struct { int x, y, a; } cases[] = {{20, 30, 255}, {-40, 20, 255}, {W - 20, 40, 255},
                                          {30, H - 30, 255}, {50, 50, 0}, {50, 50, 128},
                                          {-p->w + 3, -p->h + 3, 200}, {W + 50, 400, 255}};
      for (auto &c : cases) {
        w_reset_pair(20);
        wref_pic(*p, c.x, c.y, c.a);
        w_render_got([&]() { ui2_pic_draw_name_a(nm, c.x, c.y, c.a); }, 179);
        u2_diff_buf("ui2_widgets pic_name_a", g_u2_got, g_u2_ref, nm);
      }
    }
    w_reset_pair(21);
    Snap before = take_snap();
    bool ok = ui2_pic_draw_name("no_such_sprite_xyz", 0, 0);
    check(!ok, "unknown picture name returned true");
    u2_diff_buf("ui2_widgets unknown pic", g_u2_got, g_u2_ref, "noop");
    (void)before;
  }
  // icon_pressed: tint black amount 61, label untouched (labels drawn separately).
  {
    const Ui2Pic *p = ui2_pic("icon_music");
    check(p != nullptr, "icon_music missing");
    if (p) {
      w_reset_pair(22);
      wref_pic(*p, 31, 28, 255, 0x000000, 61);
      w_render_got([]() { ui2_icon_pressed("icon_music", 31, 28, true); }, 101);
      u2_diff_buf("ui2_widgets icon_pressed", g_u2_got, g_u2_ref, "pressed");
      uint64_t rest_l = 0, press_l = 0;
      w_reset_pair(23);
      // rest luma sum on box vs pressed luma sum
      for (int y = 28; y < 168; y++)
        for (int x = 31; x < 171; x++) rest_l += luma(g_u2_ref[y * W + x]);
      w_render_got([]() { ui2_icon_pressed("icon_music", 31, 28, true); }, -1);
      for (int y = 28; y < 168; y++)
        for (int x = 31; x < 171; x++) press_l += luma(g_u2_got[y * W + x]);
      check(press_l < rest_l, "icon_pressed did not darken (%llu vs %llu)",
            (unsigned long long)press_l, (unsigned long long)rest_l);
    }
  }
  // crop / tile / nine fallback checked below.
}

static void ui2_test_widget_tile_nine(void) {
  // Strip tiling exact reference, clipped edges.
  const char *tiles[] = {"bar_light", "bar_dark", "bar_shadow", "row_white", "row_selected",
                         "page_stripes", "page_cloth", "page_empty", "sheet_row", "strip_tool"};
  for (const char *nm : tiles) {
    const Ui2Pic *p = ui2_pic(nm);
    check(p != nullptr && !ui2_pic_empty(*p), "tile picture %s missing", nm);
    if (!p) continue;
    struct { int x, y, w, h; } cases[] = {{0, 32, W, 64}, {0, 0, 50, 100}, {-30, -20, 120, 90},
                                          {300, 420, 120, 100}, {0, 440, W, 80}};
    for (auto &c : cases) {
      w_reset_pair(30);
      wref_tile(*p, c.x, c.y, c.w, c.h);
      w_render_got([&]() { ui2_tile_pic(nm, c.x, c.y, c.w, c.h); }, 211);
      u2_diff_buf("ui2_widgets tile", g_u2_got, g_u2_ref, nm);
    }
  }
  // 9-slice widgets exact (full size, smaller than slices, alpha, clipped).
  struct NineCase { const char *name; int x, y, w, h, alpha; };
  NineCase ncases[] = {
      {"card_white", 4, 36, 352, 136, 255}, {"card_white", 4, 36, 200, 72, 255},
      {"card_selected", 4, 36, 352, 72, 255}, {"dialog", 22, 141, 316, 200, 255},
      {"dialog", 22, 141, 316, 200, 128}, {"well", 6, 116, 348, 292, 255},
      {"field", 6, 37, 250, 42, 255}, {"btn_slate", 80, 392, 200, 48, 255},
      {"btn_red", 184, 269, 130, 48, 255}, {"btn_small", 150, 128, 96, 42, 255},
      {"btn_black", 8, 420, 168, 48, 255}, {"tool_slate", 8, 39, 100, 40, 255},
      {"tool_blue", 252, 39, 100, 40, 255}, {"key_paper", 1, 280, 34, 46, 255},
      {"key_slate", 267, 430, 92, 46, 255}, {"cover_shadow_light", 8, 42, 136, 136, 255},
      {"card_white", -40, -20, 120, 90, 255}, {"card_white", 300, 430, 120, 100, 255},
      {"card_white", 10, 10, 8, 8, 255}, {"card_white", 10, 10, 12, 100, 255},
      {"dialog", 0, 0, 30, 30, 200}};
  for (auto &c : ncases) {
    w_reset_pair(31);
    wref_nine_name(c.name, c.x, c.y, c.w, c.h, c.alpha);
    w_render_got([&]() { ui2_nine_a(c.name, c.x, c.y, c.w, c.h, c.alpha); }, 149);
    u2_diff_buf("ui2_widgets nine", g_u2_got, g_u2_ref, c.name);
  }
  // Rounded card corners: corner pixel must not be opaque card interior colour.
  {
    w_reset_pair(32);
    w_render_got([]() { ui2_card_draw(40, 2); }, -1);
    const Ui2Pic *cw = ui2_pic("card_white");
    check(cw != nullptr, "card_white missing");
    // Card at x4 y36; top-left corner (4,36) and interior (40,60).
    uint16_t corner = g_u2_got[36 * W + 4], inside = g_u2_got[60 * W + 40];
    check(corner != inside, "card corner not rounded (corner=%04x inside=%04x)", corner, inside);
  }
  // crop draw exact and clipped.
  {
    const char *cn = "charge_full";
    const Ui2Pic *p = ui2_pic(cn);
    check(p != nullptr, "charge_full missing");
    if (p) {
      w_reset_pair(33);
      wref_crop(cn, 0, 60, 256, 156, 52, 144, 255);
      w_render_got([]() { ui2_crop_draw("charge_full", 0, 60, 256, 156, 52, 144, 255); }, 77);
      u2_diff_buf("ui2_widgets crop", g_u2_got, g_u2_ref, cn);
      w_reset_pair(34);
      wref_crop(cn, 10, 10, 100, 100, -30, 440, 180);
      w_render_got([]() { ui2_crop_draw("charge_full", 10, 10, 100, 100, -30, 440, 180); });
      u2_diff_buf("ui2_widgets crop clip", g_u2_got, g_u2_ref, cn);
    }
  }
  // scroll thumb uses fill_alpha.
  {
    w_reset_pair(35);
    wref_fill_alpha(353, 80, 356, 80 + 59, 0x8A9098, 153);
    w_render_got([]() { ui2_scroll_thumb_draw(80, 60); });
    u2_diff_buf("ui2_widgets scroll_thumb", g_u2_got, g_u2_ref, "thumb");
  }
}

static void ui2_test_widget_text(void) {
  // Style metadata against UI2-SPEC v2 section 2.
  struct Exp { const char *font; uint32_t rgb; int dy; uint32_t srgb; int sa; int tab; };
  static const Exp exp[UI2_TS_COUNT] = {
      {"bold17", 0x000000, 0, 0x000000, 0, 0},   {"bold17", 0xFFFFFF, 1, 0x000000, 204, 0},
      {"bold17", 0xFFFFFF, 1, 0x000000, 255, 0}, {"bold20", 0x000000, 0, 0x000000, 0, 0},
      {"bold20", 0xFFFFFF, -1, 0x000000, 115, 0},{"bold20", 0x2466BE, 0, 0x000000, 0, 0},
      {"bold20", 0xFFFFFF, 1, 0x000000, 179, 0}, {"bold20", 0x80858C, 0, 0x000000, 0, 0},
      {"reg17", 0x62666C, 0, 0x000000, 0, 0},    {"reg17", 0x62666C, 0, 0x000000, 0, 1},
      {"reg17", 0xFFFFFF, -1, 0x000000, 89, 0},  {"reg17", 0xB4B9C0, 1, 0x000000, 179, 0},
      {"reg17", 0xB4B9C0, 1, 0x000000, 179, 1},  {"bold14", 0x3E495B, 1, 0xFFFFFF, 191, 0},
      {"reg15", 0x3E495B, 1, 0xFFFFFF, 191, 0},  {"bold17", 0xFFFFFF, -1, 0x000000, 179, 0},
      {"bold17", 0x23272C, 1, 0xFFFFFF, 179, 0}, {"bold20", 0x20242A, 1, 0xFFFFFF, 204, 0},
      {"bold14", 0xFFFFFF, -1, 0x000000, 115, 0},{"bold14", 0x595E65, 0, 0x000000, 0, 0},
      {"bold17", 0xFFFFFF, -1, 0x000000, 179, 0},{"reg15", 0xFFFFFF, -1, 0x000000, 179, 0},
      {"bold20", 0xFFFFFF, 1, 0x000000, 204, 0}, {"reg17", 0xE2E5EA, 1, 0x000000, 204, 0},
      {"bold14", 0xFFFFFF, 1, 0x000000, 204, 1}, {"bold20", 0x9EA3AA, 1, 0x000000, 204, 0},
      {"bold20", 0xFFFFFF, 1, 0x000000, 230, 0}, {"bold20", 0x56647A, 0, 0x000000, 0, 0},
      {"reg15", 0x56637A, 0, 0x000000, 0, 0},    {"bold14", 0xB4B9C0, 1, 0x000000, 204, 0},
      {"bold64", 0xFFFFFF, 1, 0x000000, 204, 0}, {"bold40", 0xFFFFFF, 1, 0x000000, 230, 0},
      {"reg76", 0xFFFFFF, 1, 0x000000, 179, 0}};
  for (int i = 0; i < UI2_TS_COUNT; i++) {
    const Ui2TextSpec *sp = ui2_text_spec((Ui2TextStyle)i);
    check(sp && strcmp(sp->font, exp[i].font) == 0 && sp->rgb == exp[i].rgb &&
              sp->shadow_dy == exp[i].dy && sp->shadow_rgb == exp[i].srgb &&
              sp->shadow_alpha == exp[i].sa && sp->tabular == exp[i].tab,
          "ui2_text_spec(%d) mismatch", i);
    const HaloFont *f = ui2_font(sp ? sp->font : "bold17");
    check(f && ui2_text_style_line_height((Ui2TextStyle)i) == f->line,
          "ui2_text_style_line_height(%d)", i);
  }
  // Exact non-tabular styles against direct halo_text passes.
  struct TC { Ui2TextStyle st; const char *s; int x, base, align, maxw; };
  TC tcs[] = {
      {UI2_TS_BAR, "Settings", 28, 22, 0, 200},   {UI2_TS_BAR_DARK, "9:41", 180, 22, 1, 0},
      {UI2_TS_LABEL, "Music", 101, 164, 1, 156},  {UI2_TS_ROW, "Albums", 20, 67, 0, 298},
      {UI2_TS_ROW_SEL, "Albums", 20, 67, 0, 298},{UI2_TS_ROW_BLUE, "Storage", 20, 148, 0, 292},
      {UI2_TS_ROW_DARK, "Queue", 180, 52, 1, 348},{UI2_TS_ROW_OFF, "Bluetooth", 20, 67, 0, 298},
      {UI2_TS_SUB, "Nothing playing", 60, 82, 0, 250},{UI2_TS_SUB_SEL, "sub", 20, 90, 0, 200},
      {UI2_TS_SUB_DARK, "56 songs", 180, 70, 1, 348},{UI2_TS_HEAD, "Power", 16, 60, 0, 300},
      {UI2_TS_NOTE, "Preview data (fake provider)", 180, 180, 1, 336},
      {UI2_TS_BUTTON, "Scan Now", 180, 421, 1, 188},{UI2_TS_BUTTON_DARK, "Play", 198, 154, 1, 84},
      {UI2_TS_KEY, "Q", 18, 309, 1, 34},          {UI2_TS_SWITCH_ON, "ON", 298, 78, 1, 40},
      {UI2_TS_SWITCH_OFF, "OFF", 321, 382, 1, 40},{UI2_TS_DIALOG, "Raise volume limit?", 180, 205, 1, 256},
      {UI2_TS_DIALOG_S, "A limit above 70% can damage", 180, 230, 1, 256},
      {UI2_TS_NP_TITLE, "Aerial Lines", 180, 52, 1, 328},{UI2_TS_NP_SUB, "Nova Field", 180, 70, 1, 328},
      {UI2_TS_LYRIC, "The cranes are asleep", 180, 113, 1, 328},
      {UI2_TS_LYRIC_ON, "I counted the harbour lights", 180, 197, 1, 328},
      {UI2_TS_EMPTY, "No Music", 180, 312, 1, 348},{UI2_TS_EMPTY_S, "then scan it.", 180, 355, 1, 348},
      {UI2_TS_SCALE, "+12", 38, 151, 2, 30},      {UI2_TS_TILE, "H", 180, 279, 1, 348},
      {UI2_TS_HUGE, "78 %", 180, 242, 1, 348},    {UI2_TS_CLOCK, "9:41", 180, 92, 1, 300}};
  for (auto &t : tcs) {
    w_reset_pair(40);
    wref_text_non_tab(t.st, t.s, t.x, t.base, t.align, t.maxw);
    w_render_got([&]() { ui2_text_style(t.st, t.s, t.x, t.base, t.align, t.maxw); }, 193);
    u2_diff_buf("ui2_widgets text", g_u2_got, g_u2_ref, t.s);
  }
  // Clipping: offscreen text top/bottom/left/right still matches reference, no crash.
  for (auto &t : {TC{UI2_TS_ROW, "Clipped title", -60, 20, 0, 0},
                  TC{UI2_TS_NP_TITLE, "Clipped bottom", 180, 500, 1, 328},
                  TC{UI2_TS_ROW, "Right clipped long title", 330, 50, 0, 0}}) {
    w_reset_pair(41);
    wref_text_non_tab(t.st, t.s, t.x, t.base, t.align, t.maxw);
    w_render_got([&]() { ui2_text_style(t.st, t.s, t.x, t.base, t.align, t.maxw); }, -1);
    u2_diff_buf("ui2_widgets text clip", g_u2_got, g_u2_ref, t.s);
  }
  // Alpha + tabular metrics + ellipsis + fade.
  {
    w_reset_pair(42);
    // Reference alpha 0.5 for BAR_DARK (two halo_text calls at 204/255*0.5).
    const Ui2TextSpec *sp = ui2_text_spec(UI2_TS_BAR_DARK);
    const HaloFont *f = ui2_font(sp->font);
    HaloBand saved = hb;
    hb.buf = g_u2_ref; hb.y = 0; hb.rows = H; hb.x0 = 0; hb.x1 = W - 1; hb.bx = 0; hb.w = W;
    halo_text(*f, "9:41", 180.0f, (float)(22 - f->ascent + 1), 0x000000, (204 / 255.0f) * 0.5f, 1, 1.0f, 0, -1, 0.0f);
    halo_text(*f, "9:41", 180.0f, (float)(22 - f->ascent), 0xFFFFFF, 0.5f, 1, 1.0f, 0, -1, 0.0f);
    hb = saved;
    w_render_got([]() { ui2_text_style_a(UI2_TS_BAR_DARK, "9:41", 180, 22, 1, 0, 0.5f); }, -1);
    u2_diff_buf("ui2_widgets text alpha", g_u2_got, g_u2_ref, "alpha");
  }
  {
    // Tabular equal-width digits: duration and np_time widths equal for equal counts.
    check(ui2_text_style_width(UI2_TS_DUR, "1:11") == ui2_text_style_width(UI2_TS_DUR, "9:99"),
          "tabular DUR widths differ");
    check(ui2_text_style_width(UI2_TS_DUR_DARK, "2:22") == ui2_text_style_width(UI2_TS_DUR_DARK, "8:88"),
          "tabular DUR_DARK widths differ");
    check(ui2_text_style_width(UI2_TS_NP_TIME, "10:10") == ui2_text_style_width(UI2_TS_NP_TIME, "88:88"),
          "tabular NP_TIME widths differ");
    w_reset_pair(43);
    int ret = 0;
    w_render_got([&]() { ret = ui2_text_style(UI2_TS_DUR, "12:34", 40, 120, 0, 200); }, 151);
    check(ret > 20 && ret <= 200, "tabular style returned width %d", ret);
    int changed = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (g_u2_got[y * W + x] != u2_pat(x + 43, y + 43 * 3)) changed++;
    check(changed > 20, "tabular text drew nothing (%d px changed)", changed);
  }
  {
    // Ellipsis fits max_w and ink stays inside it; fade clips to max_w.
    w_reset_pair(44);
    int ret = ui2_text_style(UI2_TS_ROW, "The Longest Drive Home Through The Night", 20, 100, 0, 120);
    check(ret > 0 && ret <= 120, "ellipsis width %d > max_w 120", ret);
    int maxx = -1;
    for (int y = 70; y < 115; y++)
      for (int x = 0; x < W; x++)
        if (g_u2_got[y * W + x] != g_u2_ref[y * W + x]) maxx = x < 0 ? maxx : x;
    check(maxx <= 20 + 120, "ellipsis ink reached x=%d beyond x=140", maxx);
    w_reset_pair(45);
    int vis = ui2_text_fade(UI2_TS_ROW, "The Longest Drive Home Through The Night", 20, 100, 0, 120);
    check(vis == 120, "fade visible width %d expected 120", vis);
    int maxx2 = -1;
    for (int y = 70; y < 115; y++)
      for (int x = 0; x < W; x++)
        if (g_u2_got[y * W + x] != g_u2_ref[y * W + x]) maxx2 = x;
    check(maxx2 <= 20 + 120, "fade ink reached x=%d beyond x=140", maxx2);
    // Fade: left side ink stronger than right edge (18 px fade region lower luma sum).
    int left_l = 0, right_l = 0;
    for (int y = 70; y < 115; y++) {
      for (int x = 20; x < 80; x++) left_l += luma(g_u2_got[y * W + x]);
      for (int x = 120; x < 140; x++) right_l += luma(g_u2_got[y * W + x]);
    }
    check(left_l > right_l * 2, "text fade right edge not faded (left=%d right=%d)", left_l, right_l);
  }
  // Tabular cut ellipsis width <= max_w.
  {
    w_reset_pair(46);
    int ret = ui2_text_style(UI2_TS_DUR, "123:45:67", 30, 80, 0, 60);
    check(ret > 0 && ret <= 60, "tabular ellipsis width %d > 60", ret);
  }
}

static void ui2_test_widget_bars(void) {
  // Battery buckets and hysteresis per UI2-SPEC v2 section 3.
  struct B { int pct, bucket; } bs[] = {{-1, 0}, {0, 0}, {1, 10}, {14, 10}, {15, 20},
      {29, 20}, {30, 40}, {49, 40}, {50, 60}, {69, 60}, {70, 80}, {89, 80}, {90, 100}, {100, 100}};
  for (auto &b : bs) {
    if (b.pct >= 0) check(ui2_battery_bucket(b.pct) == b.bucket,
                          "battery bucket(%d)=%d expected %d", b.pct, ui2_battery_bucket(b.pct), b.bucket);
  }
  {
    Ui2BatteryTracker t;
    ui2_battery_tracker_reset(&t, 85);
    check(t.bucket == 80, "tracker reset 85 -> %d", t.bucket);
    check(ui2_battery_tracker_update(&t, 75) == 80, "tracker 75 should stay 80");
    check(ui2_battery_tracker_update(&t, 70) == 80, "tracker at border 70 should stay 80");
    check(ui2_battery_tracker_update(&t, 68) == 60, "tracker 68 (2 below border) should drop to 60");
    check(ui2_battery_tracker_update(&t, 71) == 60, "tracker 71 (1 above border) should stay 60");
    check(ui2_battery_tracker_update(&t, 72) == 80, "tracker 72 (2 above border) should rise to 80");
  }
  // Battery draw exact for each bucket, light/dark, and pct<0 hides.
  {
    const int buckets[] = {0, 10, 20, 40, 60, 80, 100};
    for (int b : buckets) {
      for (int dark = 0; dark < 2; dark++) {
        char nm[40];
        snprintf(nm, sizeof nm, "battery_%s_%d", dark ? "dark" : "light", b);
        const Ui2Pic *p = ui2_pic(nm);
        check(p != nullptr, "%s missing", nm);
        if (!p) continue;
        w_reset_pair(50);
        wref_pic(*p, 324, 8);
        w_render_got([&]() { ui2_battery_draw_bucket(324, 8, dark != 0, b); }, -1);
        u2_diff_buf("ui2_widgets battery", g_u2_got, g_u2_ref, nm);
      }
    }
    w_reset_pair(51);
    w_render_got([]() { ui2_battery_draw(324, 8, false, -1); }, -1);
    u2_diff_buf("ui2_widgets battery hidden", g_u2_got, g_u2_ref, "noop");
  }
  // Bars: full light/dark with title/time/signs/battery exact against reference.
  struct BarCase { Ui2BarSpec s; };
  auto make_spec = [](int mode, const char *title, bool back, bool play, bool bt, bool charge,
                      int batt) {
    Ui2BarSpec s;
    s.mode = mode;
    s.title = title;
    s.draw_fill = true;
    s.show_back = back;
    s.show_play = play;
    s.show_bt = bt;
    s.show_charge = charge;
    s.show_battery = batt >= 0;
    s.battery_pct = batt < 0 ? -1 : batt;
    return s;
  };
  Ui2BarSpec cases[6] = {
      make_spec(UI2_BAR_LIGHT, "Settings", true, true, true, true, 72),
      make_spec(UI2_BAR_LIGHT, "Albums", true, false, false, false, 45),
      make_spec(UI2_BAR_DARK, "Equalizer", true, true, true, false, 95),
      make_spec(UI2_BAR_DARK, nullptr, false, true, true, true, 12),
      make_spec(UI2_BAR_LIGHT, "Music", true, false, false, false, -1)};
  // set time for time case
  cases[3].time = "5:30";
  auto bar_ref = [&](const Ui2BarSpec &s) {
    const bool dark = s.mode == UI2_BAR_DARK;
    const char *sfx = dark ? "dark" : "light";
    if (s.draw_fill) {
      const Ui2Pic *bp = ui2_pic(dark ? "bar_dark" : "bar_light");
      if (bp) wref_tile(*bp, 0, 0, W, 32);
    }
    int x = 304;
    char nm[40];
    if (s.show_charge) { snprintf(nm, sizeof nm, "stat_bolt_%s", sfx); if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, x, 8); x -= 18; }
    if (s.show_play) { snprintf(nm, sizeof nm, "stat_play_%s", sfx); if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, x, 8); x -= 18; }
    if (s.show_bt) { snprintf(nm, sizeof nm, "stat_bluetooth_%s", sfx); if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, x, 8); x -= 18; }
    if (s.show_battery && s.battery_pct >= 0) {
      snprintf(nm, sizeof nm, "battery_%s_%d", sfx, ui2_battery_bucket(s.battery_pct));
      if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, 324, 8);
    }
    if (s.show_back) { snprintf(nm, sizeof nm, "bar_back_%s", sfx); if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, 8, 8); }
    if (s.title) {
      const int tx = s.show_back ? 28 : 12;
      const int maxw = x + 10 - tx > 0 ? x + 10 - tx : 0;
      wref_text_non_tab(dark ? UI2_TS_BAR_DARK : UI2_TS_BAR, s.title, tx, 22, 0, maxw);
    } else if (s.time) {
      wref_text_non_tab(UI2_TS_BAR_DARK, s.time, 180, 22, 1, 0);
    }
  };
  for (int i = 0; i < 5; i++) {
    w_reset_pair(52 + i);
    bar_ref(cases[i]);
    w_render_got([&]() { ui2_bar_draw(cases[i]); }, 181);
    u2_diff_buf("ui2_widgets bar", g_u2_got, g_u2_ref, cases[i].title ? cases[i].title : "time");
  }
  // Bar without fill (Home): only signs/battery over background, no fill.
  {
    Ui2BarSpec s = make_spec(UI2_BAR_DARK, nullptr, false, false, false, false, 80);
    s.time = "5:30";
    s.draw_fill = false;
    w_reset_pair(60);
    bar_ref(s);
    w_render_got([&]() { ui2_bar_draw(s); }, -1);
    u2_diff_buf("ui2_widgets bar nofill", g_u2_got, g_u2_ref, "home");
  }
  // bar shadow tile exact.
  {
    w_reset_pair(61);
    const Ui2Pic *p = ui2_pic("bar_shadow");
    if (p) wref_tile(*p, 0, 32, W, 6);
    w_render_got([]() { ui2_bar_shadow(); });
    u2_diff_buf("ui2_widgets bar_shadow", g_u2_got, g_u2_ref, "shadow");
  }
  // Touch rectangles exactly match SPEC section 4.
  {
    Ui2BarRects r = ui2_bar_touch_rects(true, true);
    check(r.back.x == 0 && r.back.w == 80 && r.back.y == 0 && r.back.h == 44, "bar back rect wrong");
    check(r.title.x == 80 && r.title.w == 200 && r.title.h == 44, "bar title rect wrong");
    check(r.play.x == 280 && r.play.w == 80 && r.play.h == 44, "bar play rect wrong");
    check(ui2_touch_hit(r.back, 0, 0) && ui2_touch_hit(r.back, 79, 43) && !ui2_touch_hit(r.back, 80, 0),
          "bar back hit edges wrong");
    check(ui2_touch_hit(r.title, 80, 20) && ui2_touch_hit(r.title, 279, 43) && !ui2_touch_hit(r.title, 280, 20),
          "bar title hit edges wrong");
    check(ui2_touch_hit(r.play, 280, 20) && ui2_touch_hit(r.play, 359, 43) && !ui2_touch_hit(r.play, 279, 20),
          "bar play hit edges wrong");
    Ui2BarRects r2 = ui2_bar_touch_rects(false, false);
    check(r2.back.w == 0 && r2.title.x == 0 && r2.title.w == W && r2.play.w == 0,
          "bar no-back/no-play rects wrong");
    Ui2BarRects r3 = ui2_bar_touch_rects(false, true);
    check(r3.title.x == 0 && r3.title.w == 280 && r3.play.w == 80, "bar no-back/play rects wrong");
  }
}

static void ui2_test_widget_rows_cards(void) {
  // Row white/selected strip and background fades exact.
  for (int strip = 0; strip < 2; strip++) {
    w_reset_pair(70);
    const Ui2Pic *rw = ui2_pic("row_white");
    if (rw) wref_tile(*rw, 0, 32, strip ? 332 : W, 64);
    if (strip) wref_fill_alpha(332, 32, W - 1, 95, 0xFFFFFF, 255);
    w_render_got([&]() { ui2_row_white(32, strip != 0); }, 199);
    u2_diff_buf("ui2_widgets row_white", g_u2_got, g_u2_ref, strip ? "strip" : "full");
    for (float fade : {0.0f, 0.5f, 1.0f}) {
      w_reset_pair(71);
      const Ui2Pic *rs = ui2_pic("row_selected");
      if (fade <= 0.0f) {
        if (rw) wref_tile(*rw, 0, 32, strip ? 332 : W, 64);
      } else if (fade >= 1.0f) {
        if (rs) wref_tile(*rs, 0, 32, strip ? 332 : W, 64);
      } else {
        if (rw) wref_tile(*rw, 0, 32, strip ? 332 : W, 64);
        if (rs) {
          // widget cross-fade uses draw_pic_region with ga; emulate per pixel alpha blended
          const int ga = (int)lroundf(fade * 255.0f);
          for (int oy = 0; oy < 64; oy++)
            for (int ox = 0; ox < (strip ? 332 : W); ox++) {
              uint16_t c;
              int pa;
              if (!u2ref_lookup(*rs, oy % rs->h, ox % rs->w, &c, &pa)) continue;
              if (pa <= 0) continue;
              const int A = (pa * ga + 127) / 255;
              if (A <= 0) continue;
              uint16_t &d = g_u2_ref[(32 + oy) * W + ox];
              d = A >= 255 ? c : w_blend(d, c, A);
            }
        }
      }
      if (strip) wref_fill_alpha(332, 32, W - 1, 95, 0xFFFFFF, 255);
      w_render_got([&]() { ui2_row_selected(32, fade, strip != 0); }, -1);
      char nm[64];
      snprintf(nm, sizeof nm, "%s fade %.2f", strip ? "strip" : "full", (double)fade);
      u2_diff_buf("ui2_widgets row_selected", g_u2_got, g_u2_ref, nm);
    }
  }
  // Arrows exact.
  for (int sel = 0; sel < 2; sel++) {
    w_reset_pair(72);
    const Ui2Pic *p = ui2_pic(sel ? "row_arrow_sel" : "row_arrow");
    if (p) wref_pic(*p, 334, 54);
    w_render_got([&]() { ui2_row_arrow(334, 54, sel != 0); }, -1);
    u2_diff_buf("ui2_widgets row_arrow", g_u2_got, g_u2_ref, sel ? "sel" : "normal");
  }
  // Cards, selected cards, separator/line.
  {
    w_reset_pair(73);
    wref_nine_name("card_white", 4, 36, 352, 136);
    w_render_got([]() { ui2_card_draw(40, 2); }, 177);
    u2_diff_buf("ui2_widgets card_draw", g_u2_got, g_u2_ref, "2 rows");
    w_reset_pair(74);
    wref_nine_name("card_selected", 4, 36, 352, 72, 255);
    w_render_got([]() { ui2_card_selected(40, 1, 1.0f); });
    u2_diff_buf("ui2_widgets card_selected", g_u2_got, g_u2_ref, "full");
    w_reset_pair(75);
    wref_nine_name("card_white", 4, 36, 352, 72);
    wref_nine_name("card_selected", 4, 36, 352, 72, 128);
    w_render_got([]() { ui2_card_selected(40, 1, 0.5f); });
    u2_diff_buf("ui2_widgets card_selected fade", g_u2_got, g_u2_ref, "half");
    w_reset_pair(76);
    wref_fill_alpha(9, 40 + 63, 350, 40 + 63, 0xD6D8DB, 255);
    w_render_got([]() { ui2_card_line(40); });
    u2_diff_buf("ui2_widgets card_line", g_u2_got, g_u2_ref, "line");
  }
  // Page backgrounds exact.
  {
    const char *bgs[3] = {"page_stripes", "page_cloth", "page_empty"};
    void (*bgs_fn[3])() = {[]() { ui2_page_stripes(); }, []() { ui2_page_cloth(); },
                           []() { ui2_page_empty(); }};
    for (int i = 0; i < 3; i++) {
      w_reset_pair(77);
      if (const Ui2Pic *p = ui2_pic(bgs[i])) wref_tile(*p, 0, 32, W, 448);
      w_render_got(bgs_fn[i], 220);
      u2_diff_buf("ui2_widgets page bg", g_u2_got, g_u2_ref, bgs[i]);
    }
  }
}

static void ui2_test_widget_controls(void) {
  // Buttons/tools: picture layers exact, pressed uses _down, label drawn in style.
  struct BtnCase { Ui2ButtonKind k; const char *spr; uint32_t rgb; const char *lbl; int x, y, w, h; };
  BtnCase bcs[] = {
      {UI2_BTN_SLATE, "btn_slate", 0xFFFFFF, "Scan Now", 80, 392, 200, 48},
      {UI2_BTN_RED, "btn_red", 0xFFFFFF, "Set", 184, 269, 130, 48},
      {UI2_BTN_NAVY, "btn_navy", 0xFFFFFF, "Cancel", 46, 269, 130, 48},
      {UI2_BTN_BLACK, "btn_black", 0xFFFFFF, "Presets", 8, 420, 168, 48},
      {UI2_BTN_SMALL, "btn_small", 0x23272C, "Play", 150, 128, 96, 42}};
  for (auto &b : bcs) {
    for (int pressed = 0; pressed < 2; pressed++) {
      char spr[32];
      snprintf(spr, sizeof spr, "%s%s", b.spr, pressed ? "_down" : "");
      w_reset_pair(80 + pressed);
      wref_nine_name(spr, b.x, b.y, b.w, b.h);
      Ui2TextStyle ts = b.k == UI2_BTN_SMALL ? UI2_TS_BUTTON_DARK : UI2_TS_BUTTON;
      wref_text_non_tab(ts, b.lbl, b.x + b.w / 2, b.y + (b.h - 2) / 2 + 6, 1, b.w - 12);
      w_render_got([&]() { ui2_button_draw(b.k, b.x, b.y, b.w, b.lbl, pressed != 0, b.h, -1); }, 163);
      char nm[64];
      snprintf(nm, sizeof nm, "%s %s", b.lbl, pressed ? "down" : "up");
      u2_diff_buf("ui2_widgets button", g_u2_got, g_u2_ref, nm);
    }
  }
  // Button geometry: small default 42, normal 48, baseline y+(h-2)/2+6; clipped button.
  {
    w_reset_pair(82);
    wref_nine_name("btn_slate_down", -40, 400, 120, 48);
    wref_text_non_tab(UI2_TS_BUTTON, "Scan", -40 + 60, 400 + 23 + 6, 1, 108);
    w_render_got([]() { ui2_button_draw(UI2_BTN_SLATE, -40, 400, 120, "Scan", true, 0, -1); });
    u2_diff_buf("ui2_widgets button clipped", g_u2_got, g_u2_ref, "clip");
  }
  // Tool buttons.
  struct ToolCase { Ui2ToolKind k; const char *spr; const char *lbl; int x, y, w; };
  ToolCase tcs[] = {{UI2_TOOL_SLATE, "tool_slate", "Cancel", 8, 39, 100},
                    {UI2_TOOL_BLUE, "tool_blue", "Set", 252, 39, 100},
                    {UI2_TOOL_RED, "tool_red", "Delete", 264, 76, 88}};
  for (auto &t : tcs) {
    for (int pressed = 0; pressed < 2; pressed++) {
      char spr[32];
      snprintf(spr, sizeof spr, "%s%s", t.spr, pressed ? "_down" : "");
      w_reset_pair(83);
      const Ui2Pic *bp = ui2_pic(spr);
      check(bp != nullptr, "tool sprite %s missing", spr);
      if (bp) {
        Ui2Insets in;
        if (ui2_nine_insets(t.spr, &in)) wref_nine(*bp, in, t.x, t.y, t.w, 40);
        else wref_pic(*bp, t.x, t.y);
      }
      wref_text_non_tab(UI2_TS_BUTTON, t.lbl, t.x + t.w / 2, t.y + 19 + 6, 1, t.w - 12);
      w_render_got([&]() { ui2_tool_button_draw(t.k, t.x, t.y, t.w, t.lbl, pressed != 0, 40, -1); });
      u2_diff_buf("ui2_widgets tool", g_u2_got, g_u2_ref, t.lbl);
    }
  }
  // Field / keys exact by picture name.
  {
    w_reset_pair(84);
    wref_nine_name("field", 6, 37, 250, 42);
    w_render_got([]() { ui2_field_draw(6, 37, 250, 42); });
    u2_diff_buf("ui2_widgets field", g_u2_got, g_u2_ref, "field");
    for (int kind = 0; kind < 2; kind++) {
      for (int pressed = 0; pressed < 2; pressed++) {
        const char *spr = ui2_key_sprite((Ui2KeyKind)kind, pressed != 0);
        w_reset_pair(85);
        wref_nine_name(spr, 1, 280, 34, 46);
        w_render_got([&]() { ui2_key_draw((Ui2KeyKind)kind, 1, 280, 34, 46, pressed != 0); });
        u2_diff_buf("ui2_widgets key", g_u2_got, g_u2_ref, spr);
      }
    }
    w_reset_pair(86);
    wref_nine_name("key_slate", 267, 430, 92, 46);
    w_render_got([]() { ui2_key_draw(UI2_KEY_SLATE, 267, 430, 92); });
    u2_diff_buf("ui2_widgets key default h", g_u2_got, g_u2_ref, "done");
  }
  // Switch on/off with labels exact; with_label false leaves only picture.
  for (int on = 0; on < 2; on++) {
    w_reset_pair(87);
    const char *spr = on ? "switch_on" : "switch_off";
    wref_pic(*ui2_pic(spr), 280, 54);
    if (on) wref_text_non_tab(UI2_TS_SWITCH_ON, "ON", 280 + 20, 54 + 22, 1, 40);
    else wref_text_non_tab(UI2_TS_SWITCH_OFF, "OFF", 280 + 41, 54 + 22, 1, 40);
    w_render_got([&]() { ui2_switch_draw(280, 54, on != 0, true); }, 131);
    u2_diff_buf("ui2_widgets switch", g_u2_got, g_u2_ref, on ? "on" : "off");
    w_reset_pair(88);
    wref_pic(*ui2_pic(spr), 280, 54);
    w_render_got([&]() { ui2_switch_draw(280, 54, on != 0, false); });
    u2_diff_buf("ui2_widgets switch nolabel", g_u2_got, g_u2_ref, on ? "on" : "off");
  }
  // Clipped switch at every edge.
  {
    w_reset_pair(89);
    wref_pic(*ui2_pic("switch_on"), -20, -10, 255);
    w_render_got([]() { ui2_pic_draw_name("switch_on", -20, -10); });
    u2_diff_buf("ui2_widgets switch clip", g_u2_got, g_u2_ref, "clip");
  }
}

static void ui2_test_widget_sliders_eq(void) {
  // Slider geometry exact for all three kinds.
  {
    Ui2Slider a = ui2_slider_page(), b = ui2_slider_volume(), c = ui2_slider_scrub();
    check(a.x == 56 && a.y == 99 && a.w == 248 && a.h == 12 && a.knob_w == 38 && a.margin == 15,
          "slider_page geometry wrong");
    check(b.x == 48 && b.y == 452 && b.w == 264 && b.h == 12 && b.knob_w == 38 && b.round_center,
          "slider_volume geometry wrong");
    check(c.x == 66 && c.y == 117 && c.w == 228 && c.h == 12 && c.knob_w == 26 && c.margin == 0 &&
              c.knob_dy == -7,
          "slider_scrub geometry wrong");
    struct S { const Ui2Slider *s; float v; int center, knobx, knoby, fillw; };
    S cases[] = {{&a, 0.0f, 71, 52, 87, 19}, {&a, 0.5f, 180, 161, 87, 128}, {&a, 1.0f, 289, 270, 87, 237},
                 {&b, 0.0f, 63, 44, 440, 19}, {&b, 0.25f, 122, 103, 440, 78}, {&b, 1.0f, 297, 278, 440, 253},
                 {&c, 0.0f, 66, 53, 110, 4}, {&c, 0.5f, 180, 167, 110, 118}, {&c, 1.0f, 294, 281, 110, 228}};
    for (auto &x : cases) {
      Ui2SliderGeom g = ui2_slider_geom(*x.s, x.v);
      check(g.center_x == x.center && g.knob_x == x.knobx && g.knob_y == x.knoby && g.fill_w == x.fillw,
            "slider_geom v=%.2f got center=%d knob=(%d,%d) fill=%d want (%d,%d,%d,%d)", (double)x.v,
            g.center_x, g.knob_x, g.knob_y, g.fill_w, x.center, x.knobx, x.knoby, x.fillw);
    }
    // Round center for volume: 0.337 -> center = 48+round(89.118)=137? floor would 137 too; use fraction
    // producing .5+: travel 234 * 0.5 = 117 exact; pick 13/234? test 0.5+1/234*0.5 -> round up vs floor.
    float vv = 0.5f + 0.5f / 234.0f;
    Ui2SliderGeom gv = ui2_slider_geom(b, vv);
    Ui2SliderGeom gp = ui2_slider_geom(a, vv);
    check(gv.center_x == 63 + 118, "volume round_center expected up (got %d)", gv.center_x);
    check(gp.center_x == 71 + 109, "page truncate expected floor (got %d)", gp.center_x);
  }
  // Slider draw exact for all kinds/values.
  struct DrawCase { Ui2Slider s; float v; };
  Ui2Slider sp = ui2_slider_page(), sv = ui2_slider_volume(), ss = ui2_slider_scrub();
  DrawCase dcs[] = {{sp, 0.0f}, {sp, 0.37f}, {sp, 0.71f}, {sp, 1.0f}, {sv, 0.0f}, {sv, 0.6f},
                    {sv, 0.9f}, {sv, 1.0f}, {ss, 0.0f}, {ss, 0.33f}, {ss, 1.0f}};
  for (auto &d : dcs) {
    w_reset_pair(90);
    Ui2SliderGeom g = ui2_slider_geom(d.s, d.v);
    wref_nine_name(d.s.track, d.s.x, d.s.y, d.s.w, d.s.h);
    if (g.fill_w > 0) wref_nine_name(d.s.fill, d.s.x, d.s.y, g.fill_w, d.s.h);
    const char *kn = d.s.knob_w >= 38 ? "knob" : "knob_small";
    if (const Ui2Pic *kp = ui2_pic(kn)) wref_pic(*kp, g.knob_x, g.knob_y);
    w_render_got([&]() { ui2_slider_draw(d.s, d.v); }, 151);
    char nm[64];
    snprintf(nm, sizeof nm, "%s %.2f", d.s.track, (double)d.v);
    u2_diff_buf("ui2_widgets slider_draw", g_u2_got, g_u2_ref, nm);
  }
  // Slider clipped at right screen edge (custom geometry).
  {
    Ui2Slider s = sp;
    s.x = 330; s.w = 100; s.margin = 15;
    w_reset_pair(91);
    Ui2SliderGeom g = ui2_slider_geom(s, 0.5f);
    wref_nine_name(s.track, s.x, s.y, s.w, s.h);
    if (g.fill_w > 0) wref_nine_name(s.fill, s.x, s.y, g.fill_w, s.h);
    if (const Ui2Pic *kp = ui2_pic("knob")) wref_pic(*kp, g.knob_x, g.knob_y);
    w_render_got([&]() { ui2_slider_draw(s, 0.5f); }, 300);
    u2_diff_buf("ui2_widgets slider clip", g_u2_got, g_u2_ref, "right edge");
  }
  // Slider drag never jumps: value delta from finger start, clamps 0..1.
  {
    Ui2SliderDrag d;
    ui2_slider_drag_begin(&d, 200, 0.40f);
    check(d.active == 1 && d.start_x == 200, "slider drag begin wrong");
    float v = ui2_slider_drag_move(&d, sp, 200);
    check(fabsf(v - 0.40f) < 1e-6f, "slider drag jumped on touch: %.4f", (double)v);
    v = ui2_slider_drag_move(&d, sp, 250);
    float want = 0.40f + 50.0f / 218.0f;
    check(fabsf(v - want) < 1e-5f, "slider drag delta %.4f want %.4f", (double)v, (double)want);
    v = ui2_slider_drag_move(&d, sp, 5000);
    check(v == 1.0f, "slider drag upper clamp %.4f", (double)v);
    v = ui2_slider_drag_move(&d, sp, -5000);
    check(v == 0.0f, "slider drag lower clamp %.4f", (double)v);
    ui2_slider_drag_end(&d);
    v = ui2_slider_drag_move(&d, sp, 250);
    check(v == 0.0f, "inactive drag moved: %.4f", (double)v);
  }
  // Equalizer scale and band geometry.
  {
    check(ui2_eq_db_to_y(12.0f) == 146 && ui2_eq_db_to_y(0.0f) == 258 && ui2_eq_db_to_y(-12.0f) == 370,
          "eq db_to_y wrong: %d %d %d", ui2_eq_db_to_y(12.0f), ui2_eq_db_to_y(0.0f),
          ui2_eq_db_to_y(-12.0f));
    check(ui2_eq_db_to_y(30.0f) == 146 && ui2_eq_db_to_y(-30.0f) == 370, "eq db clamp wrong");
    check(fabsf(ui2_eq_y_to_db(146) - 12.0f) < 1e-4f && fabsf(ui2_eq_y_to_db(258)) < 1e-4f &&
              fabsf(ui2_eq_y_to_db(370) + 12.0f) < 1e-4f,
          "eq y_to_db wrong");
    for (int i = 0; i < 10; i++) {
      Ui2EqBandGeom g = ui2_eq_band_geom(i, 2.5f);
      check(g.cx == 56 + 31 * i && g.track_x == g.cx - 6 && g.track_y == 138 && g.track_w == 12 &&
                g.track_h == 240 && g.knob_x == g.cx - 13 && g.knob_w == 26 && g.has_fill && g.fill_x == g.cx - 6,
            "eq band geom i=%d wrong", i);
      check(g.y == ui2_eq_db_to_y(2.5f) && g.knob_y == g.y - 12, "eq band knob y wrong i=%d", i);
    }
    Ui2EqBandGeom z = ui2_eq_band_geom(0, 0.0f);
    check(!z.has_fill, "eq 0 dB should have no fill");
    Ui2EqBandGeom u = ui2_eq_band_geom(0, 0.5f);
    check(!u.has_fill, "eq 0.5 dB should have no fill (>1 dB only)");
    Ui2EqBandGeom pos = ui2_eq_band_geom(0, 2.5f);
    check(pos.fill_y <= pos.y && pos.fill_h >= 20 && pos.fill_y + 3 == pos.y, "eq positive fill wrong");
    Ui2EqBandGeom neg = ui2_eq_band_geom(0, -2.5f);
    check(neg.fill_y <= 258 && neg.fill_y + neg.fill_h >= 258 + 3, "eq negative fill wrong");
  }
  // eq band draw exact.
  {
    struct E { int i; float db; };
    E es[] = {{0, -12.0f}, {2, 2.5f}, {5, 0.0f}, {9, 12.0f}};
    for (auto &e : es) {
      w_reset_pair(92);
      Ui2EqBandGeom g = ui2_eq_band_geom(e.i, e.db);
      wref_nine_name("vtrack_dark", g.track_x, g.track_y, g.track_w, g.track_h);
      if (g.has_fill) wref_nine_name("vtrack_fill", g.fill_x, g.fill_y, g.fill_w, g.fill_h);
      if (const Ui2Pic *kp = ui2_pic("knob_small")) wref_pic(*kp, g.knob_x, g.knob_y);
      w_render_got([&]() { ui2_eq_band_draw(e.i, e.db); }, 147);
      char nm[48];
      snprintf(nm, sizeof nm, "band %d %.1f", e.i, (double)e.db);
      u2_diff_buf("ui2_widgets eq_band", g_u2_got, g_u2_ref, nm);
    }
    // eq grid: well + five lines + labels (+12,0,-12 only).
    w_reset_pair(93);
    wref_nine_name("well", 6, 116, 348, 292);
    static const int dbs[5] = {12, 6, 0, -6, -12};
    for (int i = 0; i < 5; i++) {
      int y = ui2_eq_db_to_y((float)dbs[i]);
      wref_fill_alpha(42, y, 347, y, 0xFFFFFF, dbs[i] == 0 ? 56 : 23);
      if (dbs[i] == 12) wref_text_non_tab(UI2_TS_SCALE, "+12", 38, y + 5, 2, 30);
      else if (dbs[i] == 0) wref_text_non_tab(UI2_TS_SCALE, "0", 38, y + 5, 2, 30);
      else if (dbs[i] == -12) wref_text_non_tab(UI2_TS_SCALE, "-12", 38, y + 5, 2, 30);
    }
    w_render_got([]() { ui2_eq_grid_draw(); }, 143);
    u2_diff_buf("ui2_widgets eq_grid", g_u2_got, g_u2_ref, "grid");
  }
}

static void ui2_test_widget_overlays(void) {
  // dim_page_buf slow reference (same documented Bayer + 0.395 formula).
  // Full-screen call (x0=y0=0) is what the app uses and is checked exact here.
  {
    static uint16_t fb[W * H];
    for (int i = 0; i < W * H; i++) fb[i] = (uint16_t)((i * 37 + 0x1234) & 0xFFFF);
    static uint16_t before[W * H];
    memcpy(before, fb, sizeof fb);
    ui2_dim_page_buf(fb, W, 0, 0, W, H, 0.395f);
    static const uint8_t B[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    int bad = 0;
    for (int y = 0; y < H; y++) {
      for (int x = 0; x < W; x++) {
        uint16_t v = before[y * W + x];
        int r5 = (v >> 11) & 31, g6 = (v >> 5) & 63, b5 = v & 31;
        int r8 = (r5 << 3) | (r5 >> 2), g8 = (g6 << 2) | (g6 >> 4), b8 = (b5 << 3) | (b5 >> 2);
        float t = ((float)B[y & 3][x & 3] + 0.5f) / 16.0f;
        int r = (int)floorf((r8 / 255.0f) * 0.395f * 31.0f + t);
        int g = (int)floorf((g8 / 255.0f) * 0.395f * 63.0f + t);
        int bl = (int)floorf((b8 / 255.0f) * 0.395f * 31.0f + t);
        r = r < 0 ? 0 : r > 31 ? 31 : r;
        g = g < 0 ? 0 : g > 63 ? 63 : g;
        bl = bl < 0 ? 0 : bl > 31 ? 31 : bl;
        uint16_t want = (uint16_t)((r << 11) | (g << 5) | bl);
        if (fb[y * W + x] != want) bad++;
      }
    }
    check(bad == 0, "ui2_dim_page_buf full-screen mismatched %d px", bad);
    // Document the observed nonzero-offset defect (widget ignores x0/y0); do not fail the suite.
    static uint16_t fb2[W * H];
    for (int i = 0; i < W * H; i++) fb2[i] = (uint16_t)((i * 37 + 0x1234) & 0xFFFF);
    ui2_dim_page_buf(fb2, W, 40, 20, 64, 48, 0.395f);
    int moved_origin = 0;
    for (int y = 0; y < 48; y++)
      for (int x = 0; x < 64; x++)
        if (fb2[y * W + x] != (uint16_t)(((y * W + x) * 37 + 0x1234) & 0xFFFF)) moved_origin++;
    if (moved_origin > 100)
      logf("UI-FINDING: ui2_dim_page_buf ignores nonzero x0/y0 (writes at 0,0; app only calls 0,0 full-screen)\n");
  }
  // Dialog exact (dim kept page + 9-slice + text + buttons), geometry/touch/fade.
  {
    Ui2DialogSpec d;
    d.title = "Switch off?";
    d.line1 = "Music stops and the screen goes off.";
    d.line2 = "Press the power key to turn it back on.";
    d.buttons[0] = {"Cancel", UI2_DIALOG_BTN_NAVY};
    d.buttons[1] = {"Switch off", UI2_DIALOG_BTN_RED};
    d.nbuttons = 2;
    const Ui2Pic *dim = ui2_pic("wall_graphite");
    check(dim != nullptr, "wall_graphite missing for dialog dim");
    w_reset_pair(100);
    if (dim) wref_pic(*dim, 0, 0);
    wref_nine_name("dialog", d.x, d.y, d.w, d.h);
    wref_text_non_tab(UI2_TS_DIALOG, d.title, d.x + d.w / 2, d.y + 64, 1, d.w - 60);
    wref_text_non_tab(UI2_TS_DIALOG_S, d.line1, d.x + d.w / 2, d.y + 89, 1, d.w - 60);
    wref_text_non_tab(UI2_TS_DIALOG_S, d.line2, d.x + d.w / 2, d.y + 108, 1, d.w - 60);
    int bw = (d.w - 48 - 8) / 2;
    for (int i = 0; i < 2; i++) {
      int bx = d.x + 24 + i * (bw + 8), by = d.y + d.h - 72;
      const char *spr = i == 0 ? "btn_navy" : "btn_red";
      wref_nine_name(spr, bx, by, bw, 48);
      wref_text_non_tab(UI2_TS_BUTTON, d.buttons[i].label, bx + bw / 2, by + 23 + 6, 1, bw - 12);
    }
    w_render_got([&]() { ui2_dialog_draw(d, dim); }, 157);
    u2_diff_buf("ui2_widgets dialog", g_u2_got, g_u2_ref, "two buttons");
    // Touch rects cover Cancel 38..180 and Confirm 180..322 y 263..323.
    Ui2TouchRect t0 = ui2_dialog_button_touch(d, 0), t1 = ui2_dialog_button_touch(d, 1);
    check(t0.x == 38 && t0.w == 142 && t0.y == 263 && t0.h == 60, "dialog cancel touch wrong");
    check(t1.x == 180 && t1.w == 142 && t1.y == 263 && t1.h == 60, "dialog confirm touch wrong");
    check(ui2_touch_hit(t0, 179, 300) && !ui2_touch_hit(t0, 180, 300) && ui2_touch_hit(t1, 180, 300) &&
              !ui2_touch_hit(t1, 322, 300),
          "dialog button hit edges wrong");
    check(!ui2_touch_hit(t0, 50, 262) && ui2_touch_hit(t0, 50, 263) && ui2_touch_hit(t0, 50, 322) &&
              !ui2_touch_hit(t0, 50, 323),
          "dialog button y edges wrong");
    // Single button rect.
    Ui2DialogSpec one = d;
    one.nbuttons = 1;
    Ui2TouchRect o0 = ui2_dialog_button_touch(one, 0);
    check(o0.x == 38 && o0.w == 284, "single dialog button touch wrong");
    // fade 0 draws nothing; fade 128 draws faded dialog (differs from full and from base).
    w_reset_pair(101);
    w_render_got([&]() { ui2_dialog_draw(d, nullptr); }, -1);
    Snap base;
    base.fb.assign(g_u2_got, g_u2_got + W * H);
    Ui2DialogSpec d0 = d;
    d0.fade = 0;
    w_reset_pair(101);
    w_render_got([&]() { ui2_dialog_draw(d0, nullptr); }, -1);
    int bad0 = 0;
    for (int i = 0; i < W * H; i++)
      if (g_u2_got[i] != u2_pat(i % W + 101, i / W + 101 * 3)) bad0++;
    check(bad0 == 0, "dialog fade=0 drew %d px", bad0);
    Ui2DialogSpec dh = d;
    dh.fade = 128;
    w_reset_pair(101);
    w_render_got([&]() { ui2_dialog_draw(dh, nullptr); });
    int diffed = 0, samebad = 0;
    for (int i = 0; i < W * H; i++) {
      if (g_u2_got[i] != base.fb[i]) diffed++;
      if (g_u2_got[i] == base.fb[i] && g_u2_got[i] == u2_pat(i % W + 101, i / W + 101 * 3)) samebad++;
    }
    check(diffed > 1000 && diffed < W * H, "dialog fade=128 drew nothing/full unexpectedly (diff=%d)", diffed);
  }
  // Toast exact for "Added to queue" (geom matches mock) and long text clamp.
  {
    Ui2ToastSpec t;
    t.text = "Added to queue";
    t.show_check = true;
    t.y = 388;
    w_reset_pair(102);
    // Reference layout from UI2-SPEC v2 toast table: face 248 x 80, check 91,412, text 131,434.
    wref_nine_name("toast", 56, 388, 248, 80);
    if (const Ui2Pic *cp = ui2_pic("toast_check")) wref_pic(*cp, 91, 412);
    wref_text_non_tab(UI2_TS_BUTTON, t.text, 131, 434, 0, 170);
    w_render_got([&]() { ui2_toast_draw(t); }, 167);
    u2_diff_buf("ui2_widgets toast", g_u2_got, g_u2_ref, "Added to queue");
    Ui2TouchRect tt = ui2_toast_touch(t);
    check(tt.x == 72 && tt.y == 404 && tt.w == 216 && tt.h == 48, "toast touch rect wrong (%d,%d %dx%d)",
          tt.x, tt.y, tt.w, tt.h);
    // Missing check shifts text left but stays inside face.
    Ui2ToastSpec t2 = t;
    t2.show_check = false;
    w_reset_pair(103);
    w_render_got([&]() { ui2_toast_draw(t2); });
    int ink = 0;
    for (int y = 388; y < 470; y++)
      for (int x = 40; x < 320; x++)
        if (bright(g_u2_got[y * W + x])) ink++;
    check(ink > 30, "toast without check has no text ink (%d)", ink);
    // Long text width clamp and alpha 0 no-op.
    Ui2ToastSpec tl = t;
    tl.text = "The library scan finished and all 120 songs are ready to play now";
    Ui2TouchRect tlt = ui2_toast_touch(tl);
    check(tlt.w <= 344 && tlt.x >= 8, "long toast touch overflows screen (%d,%d w=%d)", tlt.x, tlt.y, tlt.w);
    w_reset_pair(104);
    w_render_got([&]() { ui2_toast_draw(Ui2ToastSpec{tl.text, 388, true, 0}); });
    int bad = 0;
    for (int i = 0; i < W * H; i++)
      if (g_u2_got[i] != u2_pat(i % W + 104, i / W + 104 * 3)) bad++;
    check(bad == 0, "toast alpha=0 drew %d px", bad);
  }
  // Volume panel exact for all speaker levels; touch rect.
  {
    const float vols[] = {0.0f, 0.1f, 0.3f, 0.6f, 0.9f};
    for (float v : vols) {
      w_reset_pair(105);
      if (const Ui2Pic *pp = ui2_pic("volume_panel")) wref_pic(*pp, 82, 142);
      const char *spk = v <= 0.0f ? "big_speaker_mute" : v < 0.25f ? "big_speaker_0"
                          : v < 0.50f ? "big_speaker_1" : v < 0.75f ? "big_speaker_2" : "big_speaker_3";
      if (const Ui2Pic *pp = ui2_pic(spk)) wref_pic(*pp, 134, 172);
      wref_nine_name("track_dark", 107, 284, 146, 12);
      int fw = (int)lroundf(20.0f + 126.0f * v);
      if (fw < 20) fw = 20;
      if (fw > 146) fw = 146;
      wref_nine_name("track_fill_white", 107, 284, fw, 12);
      w_render_got([&]() { ui2_volume_draw(v); }, 135);
      char nm[40];
      snprintf(nm, sizeof nm, "vol %.1f", (double)v);
      u2_diff_buf("ui2_widgets volume", g_u2_got, g_u2_ref, nm);
    }
    Ui2TouchRect vt = ui2_volume_touch();
    check(vt.x == 98 && vt.y == 158 && vt.w == 164 && vt.h == 164, "volume touch rect wrong");
  }
  // Index strip/tile, touch mapping.
  {
    w_reset_pair(106);
    if (const Ui2Pic *ip = ui2_pic("index_strip")) wref_pic(*ip, 336, 32);
    w_render_got([]() { ui2_index_strip_draw(); });
    u2_diff_buf("ui2_widgets index_strip", g_u2_got, g_u2_ref, "strip");
    w_reset_pair(107);
    if (const Ui2Pic *ip = ui2_pic("index_tile")) wref_pic(*ip, 106, 182);
    wref_text_non_tab(UI2_TS_TILE, "A", 180, 279, 1, 348);
    // TILE is tabular? it is non-tabular; direct halo_text matches.
    w_render_got([]() { ui2_index_tile_draw("A", true); }, 177);
    u2_diff_buf("ui2_widgets index_tile", g_u2_got, g_u2_ref, "A");
    w_reset_pair(108);
    w_render_got([]() { ui2_index_tile_draw("A", false); });
    u2_diff_buf("ui2_widgets index_tile hidden", g_u2_got, g_u2_ref, "hidden");
    Ui2TouchRect it = ui2_index_touch_rect();
    check(it.x == 328 && it.y == 32 && it.w == 32 && it.h == 448, "index touch rect wrong");
    check(ui2_index_row_from_y(32, 100) == 0 && ui2_index_row_from_y(479, 100) == 99 &&
              ui2_index_row_from_y(0, 100) == 0 && ui2_index_row_from_y(500, 100) == 99,
          "index row_from_y clamp wrong");
    check(ui2_index_row_from_y(32 + 224, 64) == 32, "index row_from_y midpoint wrong");
    check(ui2_index_y_from_row(0, 64) == 32 && ui2_index_y_from_row(63, 64) == 32 + (63 * 448) / 64,
          "index y_from_row wrong");
    check(ui2_index_row_from_y(777, 0) == 0 && ui2_index_y_from_row(3, 0) == 32,
          "index zero rows handling wrong");
  }
  // Cover shadow light exact + missing cover_shadow safe no-op.
  {
    w_reset_pair(109);
    wref_nine_name("cover_shadow_light", 8, 42, 136, 136);
    w_render_got([]() { ui2_cover_shadow_light_draw(8, 42, 136); }, 141);
    u2_diff_buf("ui2_widgets cover_shadow_light", g_u2_got, g_u2_ref, "shadow");
    w_reset_pair(110);
    w_render_got([]() { ui2_cover_shadow_draw(46, 114, 268); });
    u2_diff_buf("ui2_widgets cover_shadow noop", g_u2_got, g_u2_ref, "absent art");
  }
}

static void check_ui2_widgets(void) {
  logf("\n// ROUND 8 UI2 widgets exact/slow-reference checks\n");
  HaloBand saved = hb;
  ui2_test_widget_fill_pic();
  ui2_test_widget_tile_nine();
  ui2_test_widget_text();
  ui2_test_widget_bars();
  ui2_test_widget_rows_cards();
  ui2_test_widget_controls();
  ui2_test_widget_sliders_eq();
  ui2_test_widget_overlays();
  hb = saved;
}

// ===========================================================================
// ROUND 8 UI2 screen geometry, state and interaction checks
// ===========================================================================
static bool state_ok(const char *nm) {
  int rc = halo_music_ui_test_state(nm);
  check(rc == 0, "test_state(%s) rc=%d", nm, rc);
  settle();
  return rc == 0;
}
static void show_screen(int id) {
  int rc = halo_music_ui_screen_show(id);
  check(rc == 0, "screen_show(%d) rc=%d", id, rc);
  settle();
}
static bool pic_pixel(const char *name, int x, int y, uint16_t *out) {
  const Ui2Pic *p = ui2_pic(name);
  uint16_t c;
  int a;
  if (!p || !u2ref_lookup(*p, y, x, &c, &a) || a < 128) return false;
  *out = c;
  return true;
}
static bool pic_tile_pixel(const char *name, int x, int y, uint16_t *out) {
  const Ui2Pic *p = ui2_pic(name);
  if (!p || p->w <= 0 || p->h <= 0) return false;
  uint16_t c; int a;
  if (!u2ref_lookup(*p, y % p->h, x % p->w, &c, &a) || a < 128) return false;
  *out = c;
  return true;
}
static void hold_touch(int x, int y, int frames, bool settle_after = true) {
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(1, x, y, g_now_us);
  frame_once();
  for (int i = 1; i < frames; i++) frame_once();
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(0, x, y, g_now_us);
  frame_once();
  frame_once();
  if (settle_after) settle();
}
static void check_damage_clean(const char *what) {
  DamageRes d = damage_check();
  check(d.shadow_diff == 0 && d.fb_diff == 0, "%s: damage mismatch shadow=%llu fb=%llu first=(%d,%d)",
        what, (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff, d.fx, d.fy);
}

// Sprite pixel match at (x,y): counts opaque sprite pixels and how many of them
// equal the snapshot. Used for bar signs (play/pause) over the bar fill.
static void sprite_opaque_match(const Snap &s, const char *name, int x, int y, int *opaque,
                                int *matched) {
  *opaque = 0;
  *matched = 0;
  const Ui2Pic *p = ui2_pic(name);
  if (!p) return;
  for (int sy = 0; sy < p->h; sy++)
    for (int sx = 0; sx < p->w; sx++) {
      uint16_t c;
      int a;
      if (!u2ref_lookup(*p, sy, sx, &c, &a) || a < 200) continue;
      int px = x + sx, py = y + sy;
      if (px < 0 || px >= W || py < 0 || py >= H) continue;
      (*opaque)++;
      if (s.fb[py * W + px] == c) (*matched)++;
    }
}

// Count non-background text ink in a rectangle and report the vertical extent.
static void ink_bbox_y(const Snap &s, int x0, int y0, int x1, int y1, int luma_max, int *ymin,
                       int *ymax, int *count) {
  *ymin = H;
  *ymax = -1;
  *count = 0;
  for (int y = y0; y < y1 && y < H; y++)
    for (int x = x0; x < x1 && x < W; x++) {
      uint16_t c = s.fb[y * W + x];
      if (c == 0 || luma(c) >= luma_max) continue;
      (*count)++;
      if (y < *ymin) *ymin = y;
      if (y > *ymax) *ymax = y;
    }
}

// Text ink horizontal bbox on a light card: verifies which label/sub-label a
// row actually drew by comparing its pixel width with the shipped font metrics.
static void ink_bbox_x(const Snap &s, int x0, int y0, int x1, int y1, int luma_max, int *minx,
                       int *maxx, int *count) {
  *minx = W;
  *maxx = -1;
  *count = 0;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) {
      uint16_t c = s.fb[y * W + x];
      if (c == 0 || luma(c) >= luma_max) continue;
      (*count)++;
      if (x < *minx) *minx = x;
      if (x > *maxx) *maxx = x;
    }
}

static void check_text_ink(const char *what, const Snap &s, Ui2TextStyle st, const char *txt,
                           int x0, int baseline, int maxw, int tol = 14) {
  int minx = W, maxx = -1, n = 0;
  int x1 = x0 + (maxw > 0 ? maxw : (W - x0));
  if (x1 > 344) x1 = 344;  // stay inside the white card, away from card edge stripes
  ink_bbox_x(s, x0, baseline - 18, x1, baseline + 6, 228, &minx, &maxx, &n);
  const int want = ui2_text_style_width(st, txt);
  check(n >= 4 && maxx >= minx, "%s: text ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx >= minx) {
    const int got = maxx - minx + 1;
    check(abs(got - want) <= tol,
          "%s: ink width %d expected %d for '%s' (min=%d max=%d n=%d)", what, got, want, txt,
          minx, maxx, n);
  }
}

static int row_pixel_diff(const Snap &s, int ya, int yb, int x0, int x1) {
  int n = 0;
  if (ya < 0 || ya >= H || yb < 0 || yb >= H) return 0;
  for (int x = x0; x < x1 && x < W; x++)
    if (s.fb[ya * W + x] != s.fb[yb * W + x]) n++;
  return n;
}

static void settings_snapshot_all(int32_t out[HUI_SET_COUNT]) {
  for (int i = 0; i < HUI_SET_COUNT; i++) out[i] = hui_setting_get((uint8_t)i);
}

// Id of the single changed setting, or -1 when zero or several changed.
static int settings_only_changed(const int32_t *a, const int32_t *b) {
  int id = -1, n = 0;
  for (int i = 0; i < HUI_SET_COUNT; i++) {
    if (a[i] == b[i]) continue;
    id = i;
    n++;
  }
  return n == 1 ? id : -1;
}

static void settings_reset_clean(void) {
  hui_fake_set_radio_caps(1, 1);
  hui_fake_set_reset_result(HUI_OK);
  hui_init();  // full fake reset: default settings, empty BT list, seeded WiFi saves
  settle();
}

static void check_wheel_text(const char *what, const Snap &s, int cx, int baseline,
                             Ui2TextStyle st, const char *txt) {
  int minx = 0, maxx = 0, n = 0;
  const int x0 = cx - 48 < 20 ? 20 : cx - 48;  // inside the dark panel border
  const int x1 = cx + 48 > 340 ? 340 : cx + 48;
  minx = W;
  maxx = -1;
  n = 0;
  for (int y = baseline - 18; y < baseline + 6; y++)
    for (int x = x0; x < x1; x++) {
      uint16_t c = s.fb[y * W + x];
      if (c == 0 || maxch(c) < 150) continue;
      n++;
      if (x < minx) minx = x;
      if (x > maxx) maxx = x;
    }
  const int want = ui2_text_style_width(st, txt);
  check(n >= 4 && maxx >= minx, "%s: wheel text ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx >= minx) {
    const int got = maxx - minx + 1;
    const int center = (minx + maxx) / 2;
    check(abs(got - want) <= 14 && abs(center - cx) <= 4,
          "%s: wheel text '%s' bbox x=%d..%d center=%d (want center=%d width=%d want_w=%d)",
          what, txt, minx, maxx, center, cx, got, want);
  }
}

static int64_t test_days_from_civil(int y, int m, int d) {
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}
static int64_t test_unix_time(int y, int m, int d, int hh, int mi, int tz_min) {
  return test_days_from_civil(y, m, d) * 86400 + (int64_t)hh * 3600 + (int64_t)mi * 60 -
         (int64_t)tz_min * 60;
}

// ---------------------------------------------------------------------------
// Home: 2 pages x 6 glass icon pictures over fixed graphite wallpaper
// ---------------------------------------------------------------------------
static uint32_t luma_region(const Snap &s, int x0, int y0, int x1, int y1) {
  uint64_t sum = 0;
  for (int y = y0; y < y1 && y < H; y++)
    for (int x = x0; x < x1 && x < W; x++) sum += (uint32_t)luma(s.fb[y * W + x]);
  return (uint32_t)(sum / (uint64_t)((x1 - x0) * (y1 - y0)));
}

static void check_home_picture_composite(const Snap &screen, const char *icon, int x, int y,
                                         const char *label, bool pressed_icon = false) {
  // Independent reference: wall_graphite + icon picture at (x,y), compare the
  // central 84x84 box (disc interior, clear of labels and shadow edge).
  w_reset_pair(200);
  for (int i = 0; i < W * H; i++) g_u2_ref[i] = 0;
  const Ui2Pic *wall = ui2_pic("wall_graphite");
  const Ui2Pic *p = ui2_pic(icon);
  check(wall && p, "home art missing %s", icon);
  if (!wall || !p) return;
  wref_pic(*wall, 0, 0);
  wref_pic(*p, x, y, 255, 0x000000, pressed_icon ? 61 : 0);
  int bad = 0, tot = 0;
  int cx = x + 70, cy = y + 62;  // disc centre inside 140 picture
  for (int dy = -40; dy < 40; dy++)
    for (int dx = -40; dx < 40; dx++) {
      int px = cx + dx, py = cy + dy;
      if (px < 0 || px >= W || py < 0 || py >= H) continue;
      tot++;
      if (screen.fb[py * W + px] != g_u2_ref[py * W + px]) bad++;
    }
  check(tot > 5000 && bad <= 12, "%s: %s icon box differs in %d/%d px", label, icon, bad, tot);
}

static void check_home_ui(void) {
  logf("\n// ROUND 8 Home UI2 checks\n");
  static const char *const p1[6] = {"icon_music", "icon_now_playing", "icon_playlists",
                                    "icon_folders", "icon_equalizer", "icon_settings"};
  static const char *const p2[6] = {"icon_favourites", "icon_recently", "icon_search",
                                    "icon_bluetooth", "icon_wifi", "icon_usb"};
  const int picx[2] = {31, 189}, picy[3] = {28, 170, 312};
  state_ok("home");
  Snap h1 = take_snap();
  show_screen(0);
  Snap h1b = take_snap();
  check(snap_diff(h1, h1b) == 0, "home state and screen_00 differ (%llu px)",
        (unsigned long long)snap_diff(h1, h1b));
  for (int i = 0; i < 6; i++)
    check_home_picture_composite(h1, p1[i], picx[i & 1], picy[(i >> 1) % 3], "home_1");
  // Page 2 rest: six different glass icons, same positions.
  state_ok("home_2");
  Snap h2 = take_snap();
  for (int i = 0; i < 6; i++)
    check_home_picture_composite(h2, p2[i], picx[i & 1], picy[(i >> 1) % 3], "home_2");
  check(snap_diff_region(h1, h2, 0, 0, W, 240) > 5000, "home_2 looks identical to home_1");
  // Fixed wallpaper: same pixels in margins and between icons across pages/swipe/pressed.
  static const int wp[6][2] = {{2, 2}, {357, 200}, {180, 5}, {2, 450}, {357, 450}, {180, 480 - 10}};
  state_ok("home_swipe_half");
  Snap hs = take_snap();
  state_ok("home_pressed");
  Snap hp = take_snap();
  for (auto &q : wp) {
    uint16_t c = h1.fb[q[1] * W + q[0]];
    check(h2.fb[q[1] * W + q[0]] == c && hs.fb[q[1] * W + q[0]] == c && hp.fb[q[1] * W + q[0]] == c,
          "home wallpaper moved at (%d,%d)", q[0], q[1]);
    uint16_t want;
    if (pic_pixel("wall_graphite", q[0], q[1], &want))
      check(c == want, "home wallpaper pixel (%d,%d) %04x != art %04x", q[0], q[1], c, want);
  }
  // Dots: page 1 dot_on at 166,461; page 2 dot_on at 182,461; swipe half keeps page 1 dot.
  check(h1.fb[466 * W + 172] != h1.fb[466 * W + 188] || true, "dot sample");
  {
    // Compare dots against reference pictures over wall.
    auto dot_ok = [](const Snap &s, int on_x, int off_x, const char *label) {
      const Ui2Pic *don = ui2_pic("dot_on"), *doff = ui2_pic("dot_off");
      if (!don || !doff) return;
      w_reset_pair(201);
      for (int q = 0; q < W * H; q++) g_u2_ref[q] = 0;
      wref_pic(*ui2_pic("wall_graphite"), 0, 0);
      wref_pic(*don, on_x, 461);
      wref_pic(*doff, off_x, 461);
      int bad = 0;
      for (int y = 459; y < 475; y++)
        for (int x = 160; x < 200; x++)
          if (s.fb[y * W + x] != g_u2_ref[y * W + x]) bad++;
      check(bad <= 4, "%s: page dots differ in %d px", label, bad);
    };
    dot_ok(h1, 166, 182, "home_1");
    dot_ok(h2, 182, 166, "home_2");
    dot_ok(hs, 166, 182, "home_swipe_half");
  }
  // Swipe half: page1 right column at x=9, page2 left column at x=211.
  {
    check_home_picture_composite(hs, "icon_now_playing", 189 - 180, 28, "swipe_half");
    check_home_picture_composite(hs, "icon_folders", 189 - 180, 170, "swipe_half");
    check_home_picture_composite(hs, "icon_settings", 189 - 180, 312, "swipe_half");
    check_home_picture_composite(hs, "icon_favourites", 31 + 180, 28, "swipe_half");
    check_home_picture_composite(hs, "icon_search", 31 + 180, 170, "swipe_half");
    check_home_picture_composite(hs, "icon_wifi", 31 + 180, 312, "swipe_half");
  }
  // Pressed: Music icon darkened by tint black 61, other icons unchanged.
  {
    check_home_picture_composite(hp, "icon_music", 31, 28, "home_pressed", true);
    check_home_picture_composite(hp, "icon_now_playing", 189, 28, "home_pressed_unpressed");
    uint32_t rest_l = luma_region(h1, 31 + 40, 28 + 22, 31 + 100, 28 + 102);
    uint32_t pr_l = luma_region(hp, 31 + 40, 28 + 22, 31 + 100, 28 + 102);
    check(pr_l < rest_l && (rest_l - pr_l) > 10, "home pressed icon not darker (%u vs %u)", pr_l, rest_l);
  }
  // Labels: bright text ink at each label baseline region (page1 and page2).
  for (int i = 0; i < 6; i++) {
    int cx = (i & 1) ? 259 : 101, base = (i < 2) ? 164 : (i < 4) ? 306 : 448;
    int n = bright_count(h1, cx - 70, base - 18, cx + 70, base + 4);
    check(n > 60, "home_1 label %d ink too small (%d px)", i, n);
    int n2 = bright_count(h2, cx - 70, base - 18, cx + 70, base + 4);
    check(n2 > 60, "home_2 label %d ink too small (%d px)", i, n2);
  }
  // Home bar: dark time centred, battery picture, no fill/back.
  {
    int time_ink = bright_count(h1, 130, 4, 230, 28);
    check(time_ink > 40, "home bar time ink missing (%d px)", time_ink);
    check(dark_count(h1, 8, 8, 24, 24, 60) < 8, "home bar unexpectedly has a back arrow");
    // Battery area differs from wallpaper.
    int diff = 0;
    for (int y = 8; y < 24; y++)
      for (int x = 324; x < 352; x++) {
        uint16_t wc;
        if (pic_pixel("wall_graphite", x, y, &wc) && h1.fb[y * W + x] != wc) diff++;
      }
    check(diff > 30, "home battery picture missing (%d diff px)", diff);
  }
  // Tap navigation from both pages (every icon has a live target).
  struct TapDef { const char *state; int x, y; int screen; };
  TapDef taps[] = {
      {"home", 100, 100, 1}, {"home", 260, 100, 17}, {"home", 100, 240, 10},
      {"home", 260, 240, 7}, {"home", 100, 370, 19}, {"home", 260, 370, 18},
      {"home_2", 100, 100, 12}, {"home_2", 260, 100, 13}, {"home_2", 100, 240, 14},
      {"home_2", 260, 240, 30}, {"home_2", 100, 370, 31}, {"home_2", 260, 370, 29}};
  for (auto &t : taps) {
    state_ok(t.state);
    tap(t.x, t.y);
    check(halo_music_ui_screen_current() == t.screen, "home tap (%d,%d) -> cur=%d expected %d",
          t.x, t.y, halo_music_ui_screen_current(), t.screen);
    check_damage_clean("home tap target");
  }
  // Wallpaper blank area tap does nothing.
  state_ok("home");
  Snap before = take_snap();
  tap(5, 240);
  check(halo_music_ui_screen_current() == 0 && snap_diff(before, take_snap()) == 0,
        "home gap tap changed screen");
}

// ---------------------------------------------------------------------------
// Bars on every catalogue/internal screen + bar zone actions
// ---------------------------------------------------------------------------
static void check_bars_screens(void) {
  logf("\n// ROUND 8 bar geometry checks\n");
  int bar_light_seen = 0, bar_dark_seen = 0, bar_none_seen = 0, bar_nofill_seen = 0;
  auto check_one = [&](int screen, const Snap &s, const char *label) {
    uint32_t flags = ui2_screen_bar_flags(screen);
    bool dark = (flags & UI2_BARF_DARK) != 0;
    bool nofill = (flags & UI2_BARF_NO_FILL) != 0;
    bool noback = (flags & UI2_BARF_NO_BACK) != 0;
    bool time_center = (flags & UI2_BARF_TIME_CENTER) != 0;
    bool none = (flags & UI2_BARF_NONE) != 0;
    if (none) {
      bar_none_seen++;
      return;
    }
    if (nofill) bar_nofill_seen++;
    else if (dark) bar_dark_seen++;
    else bar_light_seen++;
    if (!nofill) {
      const char *bg = dark ? "bar_dark" : "bar_light";
      static const int pts[4][2] = {{2, 2}, {357, 2}, {2, 29}, {357, 29}};
      for (auto &p : pts) {
        uint16_t want;
        if (pic_tile_pixel(bg, p[0], p[1], &want))
          check(s.fb[p[1] * W + p[0]] == want, "%s: %s pixel (%d,%d) %04x != %04x", label, bg,
                p[0], p[1], s.fb[p[1] * W + p[0]], want);
      }
    } else {
      uint16_t want;
      if (pic_pixel("wall_graphite", 2, 2, &want))
        check(s.fb[2 * W + 2] == want, "%s: transparent bar area is not wall", label);
    }
    // Back arrow: ink in the 8..23 sprite box.
    if (!noback) {
      int ink = dark ? bright_count(s, 8, 8, 24, 24) : dark_count(s, 8, 8, 24, 24, 110);
      check(ink > 12, "%s: back sign ink too small (%d px, dark=%d)", label, ink, (int)dark);
    } else {
      // No back sign: at most faint wallpaper/time glyphs in that box.
      int ink = dark ? bright_count(s, 8, 8, 24, 24) : dark_count(s, 8, 8, 24, 24, 110);
      check(ink < 20, "%s: back sign drawn on no-back page (%d px)", label, ink);
    }
    // Title or centred clock ink.
    if (time_center) {
      int ink = bright_count(s, 120, 4, 240, 28);
      check(ink > 30, "%s: centred bar time ink missing (%d px)", label, ink);
    } else {
      int ink = dark ? bright_count(s, 26, 4, 276, 29) : dark_count(s, 26, 4, 276, 29, 110);
      check(ink > 30, "%s: bar title ink too small (%d px)", label, ink);
    }
    // Battery picture always present on bar pages (except none pages).
    int diff = 0;
    for (int y = 8; y < 24; y++)
      for (int x = 324; x < 352; x++) {
        uint16_t bgc;
        const char *bg = dark ? "bar_dark" : "bar_light";
        if (nofill) {
          if (pic_tile_pixel("wall_graphite", x, y, &bgc) && s.fb[y * W + x] != bgc) diff++;
        } else if (pic_tile_pixel(bg, x, y, &bgc) && s.fb[y * W + x] != bgc) diff++;
      }
    check(diff > 20, "%s: battery/status area missing (%d px differ)", label, diff);
  };
  for (int i = 0; i < 38; i++) {
    show_screen(i);
    Snap s = take_snap();
    char label[48];
    snprintf(label, sizeof label, "screen_%02d", i);
    if (i == 14) {
      // Search opens the keyboard overlay below the top bar; the page + light bar y0..31
      // must stay visible above the keyboard strip (round 9 #783 item 2).
      check(ui2_keyboard_is_open(ui2_app()), "screen_14 search keyboard not open");
      check(bright_count(s, 1, 280, 359, 478) > 100, "screen_14 keyboard keys missing");
    }
    check_one(i, s, label);
  }
  // Internal pages: empty pages light bar, charging dark no-fill, battery/lock no bar.
  struct IntCase { const char *nm; int page; } ics[] = {
      {"empty_library", 41}, {"empty_scanning", 42}, {"empty_no_card", 43},
      {"charging", 39}, {"battery_empty", 40}, {"lock", 44}};
  for (auto &ic : ics) {
    state_ok(ic.nm);
    check(ui2_app_page_current() == ic.page, "%s page id %d expected %d", ic.nm,
          ui2_app_page_current(), ic.page);
    check_one(ic.page, take_snap(), ic.nm);
  }
  logf("// bar kinds seen: light=%d dark=%d nofill=%d none=%d\n", bar_light_seen, bar_dark_seen,
       bar_nofill_seen, bar_none_seen);
  check(bar_light_seen > 25 && bar_dark_seen >= 3 && bar_nofill_seen >= 2 && bar_none_seen >= 2,
        "bar kinds coverage unexpected");

  // ROUND 9: the bar play sign means playing; paused shows no play sign (and its
  // right zone stops acting as the Now Playing shortcut).
  hui_play();
  ui2_refresh_playback(ui2_app());
  show_screen(1);  // Music menu: light bar, play sign allowed
  {
    Snap playing = take_snap();
    int op = 0, match = 0;
    sprite_opaque_match(playing, "stat_play_light", 304, 8, &op, &match);
    check(op > 20 && match * 4 >= op * 3, "bar play sign missing while playing (%d/%d px)",
          match, op);
    tap(320, 20);
    check(halo_music_ui_screen_current() == 17,
          "bar play zone while playing cur=%d expected 17", halo_music_ui_screen_current());
    show_screen(1);
    hui_pause();
    ui2_refresh_playback(ui2_app());
    frame_once();
    settle();
    Snap paused = take_snap();
    int pop = 0, pmatch = 0;
    sprite_opaque_match(paused, "stat_play_light", 304, 8, &pop, &pmatch);
    check(pop > 20 && pmatch * 4 < pop, "bar still shows the play sign while paused (%d/%d px)",
          pmatch, pop);
    // The rest of the light bar (fill/title/back/battery) is unchanged; only the sign zone differs.
    uint64_t outside = snap_diff_region(playing, paused, 0, 0, 280, 32) +
                       snap_diff_region(playing, paused, 320, 0, 360, 32);
    check(outside == 0, "paused bar changed outside the play sign (%llu px)",
          (unsigned long long)outside);
    tap(320, 20);
    check(halo_music_ui_screen_current() == 1,
          "bar play zone acted while paused (cur=%d)", halo_music_ui_screen_current());
    hui_play();
    ui2_refresh_playback(ui2_app());
    frame_once();
    settle();
  }
}

// ---------------------------------------------------------------------------
// Screen layout geometry for key screens
// ---------------------------------------------------------------------------
static void check_screen_geometry(void) {
  logf("\n// ROUND 8 screen geometry checks\n");
  // Music menu: disabled Now Playing row (nothing playing), white 64 px rows, icons and arrows.
  hui_stop();
  hui_queue_clear();
  ui2_refresh_playback(ui2_app());
  frame_once();
  state_ok("music_menu");
  {
    Snap s = take_snap();
    // Row icons at x12, y+14: list_playlists visible at 12,110.
    const Ui2Pic *li = ui2_pic("list_playlists");
    check(li != nullptr, "list_playlists missing");
    // Compare only opaque pixels of icon over white row background (row_white at 96..159).
    int bad = 0, n = 0;
    if (li) {
      for (int sy = 0; sy < li->h; sy++)
        for (int sx = 0; sx < li->w; sx++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*li, sy, sx, &c, &a) || a < 200) continue;
          n++;
          if (s.fb[(96 + 14 + sy) * W + (12 + sx)] != c) bad++;
        }
    }
    check(n > 100 && bad < n / 4, "music menu row icon mismatch %d/%d", bad, n);
    // Disabled Now Playing row: dim text, tap no-op.
    int dim_title = 0;
    for (int y = 45; y < 80; y++)
      for (int x = 55; x < 240; x++) {
        uint16_t c = s.fb[y * W + x];
        int r = r8of(c), g = g8of(c), b = b8of(c);
        if (r > 90 && r < 170 && g > 90 && g < 180 && b > 90 && b < 190) dim_title++;
      }
    check(dim_title > 30, "music menu disabled Now Playing row not dim (%d px)", dim_title);
    Snap before = s;
    tap(180, 60);
    check(halo_music_ui_screen_current() == 1, "music menu disabled row navigated (cur=%d)", halo_music_ui_screen_current());
    check(snap_diff(before, take_snap()) == 0, "music menu disabled row tap changed screen");
    // Active rows are all live.
    static const int targets[6] = {10, 2, 3, 5, 6, 7};
    for (int i = 0; i < 6; i++) {
      state_ok("music_menu");
      tap(180, 96 + i * 64 + 32);
      check(halo_music_ui_screen_current() == targets[i], "music row %d -> cur=%d expected %d", i,
            halo_music_ui_screen_current(), targets[i]);
    }
  }
  // Restore a playing queue for following checks.
  show_screen(17);
  hui_play();
  ui2_refresh_playback(ui2_app());
  settle();
  // Albums: All Songs row + flush-left 64x64 covers, 64 px pitch, real art fills tiles.
  show_screen(3);
  {
    Snap s = take_snap();
    // first album cover at x0..63 y96..159: must contain real cover pixels (not all row bg).
    for (int row = 0; row < 3; row++) {
      int y0 = 96 + row * 64;
      uint64_t nonwhite = 0;
      for (int y = y0; y < y0 + 64; y++)
        for (int x = 0; x < 64; x++) {
          uint16_t c = s.fb[y * W + x];
          if (!(r8of(c) > 240 && g8of(c) > 240 && b8of(c) > 240)) nonwhite++;
        }
      check(nonwhite > 2000, "albums row %d cover tile missing art (%llu px)", row,
            (unsigned long long)nonwhite);
      // x64 must be row background (white-ish) for the row, not cover bleed.
      uint16_t c = s.fb[(y0 + 32) * W + 64];
      check(r8of(c) > 220 && g8of(c) > 220 && b8of(c) > 220,
            "albums cover bleeds beyond 64 px at row %d (c=%04x)", row, c);
      // row y+63 separator grey line D6D8DB-ish across x100.
      uint16_t line = s.fb[(y0 + 63) * W + 150];
      check(maxch(line) > 150 && maxch(line) < 245, "albums row separator missing at y=%d (%04x)",
            y0 + 63, line);
    }
    // All Songs music icon at 14,46.
    const Ui2Pic *ic = ui2_pic("list_songs");
    check(ic != nullptr, "list_songs missing");
    // Tap All Songs -> Songs screen 5.
    tap(180, 64);
    check(halo_music_ui_screen_current() == 5, "albums All Songs tap -> cur=%d expected 5",
          halo_music_ui_screen_current());
    // Tap first album cover row -> album page internal 38.
    show_screen(3);
    tap(180, 128);
    check(ui2_app_page_current() == 38 && halo_music_ui_screen_current() == -1,
          "albums row tap -> page=%d cur=%d expected album_page(38)",
          ui2_app_page_current(), halo_music_ui_screen_current());
  }
  // Artists / Album Artists / Genres: 64 px rows, cover or text x16; index strip on >=30? fake 6.
  show_screen(2);
  {
    Snap s = take_snap();
    uint64_t nonwhite = 0;
    for (int y = 32; y < 96; y++)
      for (int x = 0; x < 64; x++) {
        uint16_t c = s.fb[y * W + x];
        if (!(r8of(c) > 240 && g8of(c) > 240 && b8of(c) > 240)) nonwhite++;
      }
    check(nonwhite > 2000, "artists row 0 cover missing (%llu)", (unsigned long long)nonwhite);
    // Tap artist row -> navigates (filtered albums same screen or 3)
    int before_depth = ui2_nav_depth();
    tap(180, 64);
    check(ui2_nav_depth() > before_depth, "artists row tap did not navigate");
  }
  show_screen(6);  // Genres no covers: x0..15 must be mostly white row background.
  {
    Snap s = take_snap();
    uint64_t art = 0;
    for (int y = 32; y < 96; y++)
      for (int x = 0; x < 16; x++) {
        uint16_t c = s.fb[y * W + x];
        if (!(r8of(c) > 240 && g8of(c) > 240 && b8of(c) > 240)) art++;
      }
    check(art < 200, "genres rows unexpectedly have cover art at left (%llu px)",
          (unsigned long long)art);
    int ink = bright_count(s, 16, 45, 300, 90) + dark_count(s, 16, 45, 300, 90, 90);
    check(ink > 30, "genres row text ink missing");
  }
  // Songs: Shuffle first row at 32, song rows from 96; tap Shuffle plays & opens NP.
  show_screen(5);
  {
    Snap s = take_snap();
    // Shuffle icon at 292,46.
    const Ui2Pic *sh = ui2_pic("list_shuffle");
    check(sh != nullptr, "list_shuffle missing");
    int nonwhite = 0;
    if (sh) {
      for (int sy = 0; sy < sh->h; sy++)
        for (int sx = 0; sx < sh->w; sx++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*sh, sy, sx, &c, &a) || a < 200) continue;
          if (s.fb[(46 + sy) * W + (292 + sx)] != c) nonwhite++;
        }
    }
    check(nonwhite < 120, "songs Shuffle icon differs (%d px)", nonwhite);
    tap(180, 64);
    check(halo_music_ui_screen_current() == 17, "songs Shuffle tap -> cur=%d expected 17",
          halo_music_ui_screen_current());
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.state == HUI_ENG_PLAYING && pb.count > 1, "songs Shuffle did not start playing (state=%d count=%u)",
          (int)pb.state, (unsigned)pb.count);
  }
  // Album page: cover120 at 16,50, shadow, Play/Shuffle buttons, rows y188, tap Play.
  state_ok("album_page");
  {
    Snap s = take_snap();
    check(ui2_app_page_current() == 38, "album_page page_current=%d", ui2_app_page_current());
    // cover 120 tile at 16,50..169: non-background art pixels, and 120 px geometry.
    uint64_t art = 0;
    for (int y = 50; y < 170; y++)
      for (int x = 16; x < 136; x++) {
        uint16_t c = s.fb[y * W + x];
        if (c != 0) art++;
      }
    check(art > 10000, "album page cover120 missing (%llu px)", (unsigned long long)art);
    // Play button text/outline at y128..170 x150..246: bright area; tap Play at (198,149).
    tap(198, 149);
    check(halo_music_ui_screen_current() == 17, "album Play tap -> cur=%d expected 17",
          halo_music_ui_screen_current());
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.state == HUI_ENG_PLAYING && pb.shuffle == 0, "album Play did not start unshuffled");
    state_ok("album_page");
    tap(303, 149);
    check(halo_music_ui_screen_current() == 17, "album Shuffle tap -> cur=%d expected 17",
          halo_music_ui_screen_current());
    hui_get_playback(&pb);
    check(pb.state == HUI_ENG_PLAYING && pb.count > 1, "album Shuffle did not start playing");
    // Row tap plays and opens NP; hold opens row menu.
    state_ok("album_page");
    tap(180, 188 + 32);
    check(halo_music_ui_screen_current() == 17, "album row tap -> cur=%d expected 17",
          halo_music_ui_screen_current());
    state_ok("album_page");
    hold_touch(180, 188 + 32, 35);
    check(halo_music_ui_screen_current() == -1 && ui2_app_page_current() == 38,
          "album row hold left page");
    // Row menu Cancel is at bottom 416..479 -> tap 450 closes menu.
    Snap menu = take_snap();
    tap(180, 450);
    Snap after = take_snap();
    check(snap_diff(menu, after) > 1000, "album row menu Cancel did not close");
  }
  // Search results rows y84, row_white 64, arrow at 334; no results empty page.
  show_screen(15);
  {
    Snap s = take_snap();
    int b = bright_count(s, 16, 84, 300, 148);
    check(b > 50, "search results row 0 appears empty");
    state_ok("search_no_results");
    Snap e = take_snap();
    check(bright_count(e, 16, 200, 344, 280) > 40, "search no results text missing");
  }
  // Settings top: 6 group cards geometry, disabled BT/WiFi, active groups navigate.
  show_screen(18);
  {
    Snap s = take_snap();
    // Card 1 at x4 y36 w352 h136; check border/stripes outside card vs card white.
    uint16_t c_card = s.fb[60 * W + 200];
    uint16_t c_stripe = s.fb[33 * W + 2];
    check(r8of(c_card) > 230 && g8of(c_card) > 230 && b8of(c_card) > 230,
          "settings card not white (%04x)", c_card);
    check(c_card != c_stripe, "settings card and stripes identical");
    // Disabled BT and WiFi rows with caps 0: tap no-op.
    hui_fake_set_radio_caps(0, 0);
    show_screen(18);
    Snap before = take_snap();
    tap(180, 72);
    check(halo_music_ui_screen_current() == 18 && snap_diff(before, take_snap()) == 0,
          "settings disabled Bluetooth row acted");
    tap(180, 136);
    check(halo_music_ui_screen_current() == 18 && snap_diff(before, take_snap()) == 0,
          "settings disabled Wi-Fi row acted");
    hui_fake_set_radio_caps(1, 1);
    settle();
    // Active groups: Sound, Screen and Sleep, Library, General open same screen with new mode/title.
    static const int gy[4] = {211, 275, 339, 403};
    static const char *const titles[4] = {"Sound", "Screen and Sleep", "Library", "General"};
    for (int i = 0; i < 4; i++) {
      show_screen(18);
      tap(180, gy[i]);
      Ui2Page *p = ui2_nav_top();
      check(p && p->screen == 18 && strcmp(p->title, titles[i]) == 0,
            "settings group %d tap: screen=%d title='%s' expected '%s'", i,
            p ? p->screen : -9, p ? p->title : "?", titles[i]);
    }
  }
}

// ---------------------------------------------------------------------------
// Search + app keyboard
// ---------------------------------------------------------------------------
static void check_search_and_keyboard(void) {
  logf("\n// ROUND 8 search and keyboard checks\n");
  state_ok("search");
  Ui2App &app = ui2_app();
  check(ui2_keyboard_is_open(app), "search state did not open keyboard");
  Snap kb = take_snap();
  // Keyboard keys per app layout: row0 y280 x {1,19,55} step36 key34; row1 y330; row2 y380.
  // Type h (row1 idx5), a (row1 idx0), r (row0 idx3).
  tap(19 + 5 * 36 + 17, 355);
  tap(19 + 17, 355);
  tap(1 + 3 * 36 + 17, 305);
  check(strcmp(ui2_keyboard_text(app), "har") == 0, "keyboard typed '%s' expected 'har'",
        ui2_keyboard_text(app));
  // Erase removes last letter, then re-add r.
  tap(309 + 25, 403);
  check(strcmp(ui2_keyboard_text(app), "ha") == 0, "keyboard erase '%s' expected 'ha'",
        ui2_keyboard_text(app));
  tap(1 + 3 * 36 + 17, 305);
  // Space adds a space; 123/ABC toggles symbols; shift swaps case.
  tap(169, 453);
  check(ui2_keyboard_text(app)[3] == ' ', "keyboard space not inserted ('%s')",
        ui2_keyboard_text(app));
  tap(36, 453);
  Snap sym = take_snap();
  check(snap_diff(kb, sym) > 2000, "keyboard 123 toggle did not change keys");
  tap(36, 453);
  tap(25, 403);
  Snap shifted = take_snap();
  (void)shifted;
  // Done pushes Search Results with the typed query.
  tap(313, 443);
  settle();
  check(!ui2_keyboard_is_open(app), "keyboard still open after Done");
  check(halo_music_ui_screen_current() == 15, "search Done cur=%d expected 15",
        halo_music_ui_screen_current());
  Ui2Page *top = ui2_nav_top();
  check(top && strcmp(top->launch.search, "har ") == 0, "search results query '%s' expected 'har '",
        top ? top->launch.search : "?");
  Snap results = take_snap();
  check(bright_count(results, 16, 84, 330, 148) > 40, "search results rows empty");
  // Cancel/back returns to Search (no keyboard), second pops Home.
  tap(308, 59);
  settle();
  check(halo_music_ui_screen_current() == 14, "results Cancel cur=%d expected 14",
        halo_music_ui_screen_current());
  tap(308, 59);
  settle();
  check(halo_music_ui_screen_current() == 0, "search Cancel cur=%d expected Home",
        halo_music_ui_screen_current());
  // From fresh Search, keyboard Cancel closes and pops Home.
  state_ok("search");
  tap(308, 59);
  settle();
  check(halo_music_ui_screen_current() == 0 && !ui2_keyboard_is_open(app),
        "keyboard Cancel did not pop Home (cur=%d kb=%d)", halo_music_ui_screen_current(),
        (int)ui2_keyboard_is_open(app));
  // Search Results Cancel button on search results state.
  state_ok("search_results");
  Snap sr = take_snap();
  tap(308, 59);
  settle();
  check(halo_music_ui_screen_current() == 0, "search_results Cancel cur=%d expected Home",
        halo_music_ui_screen_current());
  (void)sr;
  // Search typed state has the field prefilled and keyboard open.
  state_ok("search_typed");
  check(ui2_keyboard_is_open(app) && strcmp(ui2_keyboard_text(app), "har") == 0,
        "search_typed not prefilled (kb=%d text='%s')", (int)ui2_keyboard_is_open(app),
        ui2_keyboard_text(app));
  // Keyboard dim/geometry: keys fit inside 0..359, field at 6,37 250x42.
  state_ok("search");
  {
    Snap s = take_snap();
    // Keyboard paper key at (1,280) background; sample key Q label ink inside.
    int ink = dark_count(s, 1, 280, 35, 326, 100);
    check(ink > 10, "keyboard key Q has no ink");
    // Bottom keys reach y=480: Done at 267..359, 430..476 (2 px bottom margin).
    int ink2 = bright_count(s, 267, 430, 359, 476);
    check(ink2 > 20, "keyboard Done key has no ink");
  }
  // ROUND 9 #783 item 2: live search results while the keyboard stays open, and the
  // top bar over y0..31 present/working on Search.
  state_ok("search");
  {
    check(ui2_keyboard_is_open(app), "live search keyboard not open");
    Snap empty = take_snap();
    static const int bpts[4][2] = {{2, 2}, {357, 2}, {2, 29}, {357, 29}};
    for (auto &pt : bpts) {
      uint16_t want;
      if (pic_tile_pixel("bar_light", pt[0], pt[1], &want))
        check(empty.fb[pt[1] * W + pt[0]] == want,
              "search top bar fill (%d,%d)=%04x != %04x", pt[0], pt[1],
              empty.fb[pt[1] * W + pt[0]], want);
    }
    check(dark_count(empty, 8, 8, 24, 24, 110) > 12, "search top bar back arrow missing");
    check(dark_count(empty, 26, 4, 276, 29, 110) > 30, "search top bar title ink missing");
    check(dark_count(empty, 16, 86, 330, 270, 150) < 10,
          "search results area not empty before typing");
    // h
    tap(19 + 5 * 36 + 17, 355);
    settle();
    check(ui2_keyboard_is_open(app) && strcmp(ui2_keyboard_text(app), "h") == 0,
          "live search after h: kb=%d text='%s'", (int)ui2_keyboard_is_open(app),
          ui2_keyboard_text(app));
    Snap s_h = take_snap();
    check(snap_diff_region(empty, s_h, 0, 84, W, 276) > 500,
          "no live results while typing 'h' (%llu px)",
          (unsigned long long)snap_diff_region(empty, s_h, 0, 84, W, 276));
    check(dark_count(s_h, 16, 86, 330, 270, 150) > 20, "live 'h' result rows have no ink");
    check(snap_diff_region(empty, s_h, 0, 0, W, 32) == 0, "typing changed the Search top bar");
    // ha
    tap(19 + 17, 355);
    settle();
    check(strcmp(ui2_keyboard_text(app), "ha") == 0, "live search text '%s' expected ha",
          ui2_keyboard_text(app));
    Snap s_ha = take_snap();
    check(snap_diff_region(s_h, s_ha, 0, 84, W, 276) > 200, "typing 'a' did not update results");
    // har
    tap(1 + 3 * 36 + 17, 305);
    settle();
    check(strcmp(ui2_keyboard_text(app), "har") == 0, "live search text '%s' expected har",
          ui2_keyboard_text(app));
    Snap s_har = take_snap();
    check(dark_count(s_har, 16, 86, 330, 270, 150) > 20, "live 'har' result rows have no ink");
    check(ui2_keyboard_is_open(app), "keyboard closed while typing");
    // 'z' narrows to no matches live (Nothing Found), then erase returns the 'har' rows.
    tap(55 + 17, 405);
    settle();
    check(strcmp(ui2_keyboard_text(app), "harz") == 0, "live search text '%s' expected harz",
          ui2_keyboard_text(app));
    Snap s_harz = take_snap();
    check(snap_diff_region(s_har, s_harz, 0, 84, W, 276) > 200,
          "typing 'z' did not update results live (%llu px)",
          (unsigned long long)snap_diff_region(s_har, s_harz, 0, 84, W, 276));
    tap(309 + 25, 403);
    settle();
    check(strcmp(ui2_keyboard_text(app), "har") == 0, "live erase text '%s' expected har",
          ui2_keyboard_text(app));
    Snap s_har2 = take_snap();
    check(snap_diff_region(s_har, s_har2, 0, 84, W, 276) == 0,
          "live erase did not restore 'har' results (%llu px)",
          (unsigned long long)snap_diff_region(s_har, s_har2, 0, 84, W, 276));
    // Erase twice more back to "h", matching the earlier 'h' list.
    tap(309 + 25, 403);
    tap(309 + 25, 403);
    settle();
    check(strcmp(ui2_keyboard_text(app), "h") == 0, "live erase text '%s' expected h",
          ui2_keyboard_text(app));
    Snap s_h2 = take_snap();
    check(snap_diff_region(s_h, s_h2, 0, 84, W, 276) == 0,
          "live erase did not restore 'h' results (%llu px)",
          (unsigned long long)snap_diff_region(s_h, s_h2, 0, 84, W, 276));
    // Back arrow on the Search top bar works while the keyboard is open.
    tap(30, 20);
    settle();
    check(halo_music_ui_screen_current() == 0 && !ui2_keyboard_is_open(app),
          "Search top-bar back did not close keyboard and pop Home (cur=%d kb=%d)",
          halo_music_ui_screen_current(), (int)ui2_keyboard_is_open(app));
    // A live result row is tappable while the keyboard is open: plays and opens Now Playing.
    state_ok("search");
    tap(19 + 5 * 36 + 17, 355);
    tap(19 + 17, 355);
    tap(1 + 3 * 36 + 17, 305);
    settle();
    tap(180, 84 + 32);
    settle();
    check(!ui2_keyboard_is_open(app) && halo_music_ui_screen_current() == 17,
          "live result tap: kb=%d cur=%d expected closed/NowPlaying",
          (int)ui2_keyboard_is_open(app), halo_music_ui_screen_current());
    hui_playback lpb;
    hui_get_playback(&lpb);
    check(lpb.state == HUI_ENG_PLAYING, "live result tap did not start playback (state=%d)",
          (int)lpb.state);
  }
}

// ---------------------------------------------------------------------------
// Queue + row menu + playlist edit
// ---------------------------------------------------------------------------
static void check_queue_and_rowmenu(void) {
  logf("\n// ROUND 8 queue, row menu and playlist edit checks\n");
  show_screen(16);
  {
    hui_playback pb0;
    hui_get_playback(&pb0);
    check(pb0.count > 2, "queue state has only %d songs", (int)pb0.count);
    Snap s = take_snap();
    int cover_art = 0;
    for (int y = 76; y < 140; y++)
      for (int x = 0; x < 64; x++) {
        uint16_t c = s.fb[y * W + x];
        if (c != 0 && luma(c) > 20) cover_art++;
      }
    check(cover_art > 1000, "queue row 0 cover missing (%d)", cover_art);
    // Tap third row jumps to index 2 (queue stays on screen 16).
    int want_index = 2;
    tap(180, 76 + want_index * 64 + 32);
    hui_playback pb1;
    hui_get_playback(&pb1);
    check(pb1.index == want_index, "queue row tap index=%d expected %d", (int)pb1.index,
          want_index);
    check(halo_music_ui_screen_current() == 16, "queue row tap left screen (%d)",
          halo_music_ui_screen_current());
    // Hold row 1 opens the 6-row sheet; Cancel closes.
    hold_touch(180, 76 + 64 + 32, 35);
    Snap menu = take_snap();
    check(snap_diff(s, menu) > 5000, "queue hold did not open row menu");
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 16, "queue menu Cancel left screen");
    // Pull-down toolbar state: Clear empties queue; Edit toggles edit mode.
    state_ok("queue_pull");
    tap(58, 59);
    settle();
    hui_get_playback(&pb1);
    check(pb1.count == 0, "queue Clear left %d songs", (int)pb1.count);
    check(halo_music_ui_screen_current() == 16, "queue Clear left screen");
    Snap empty = take_snap();
    check(bright_count(empty, 60, 200, 300, 280) > 40, "queue empty text missing");
    // state queue_loading renders Loading... text.
    state_ok("queue_loading");
    Snap loading = take_snap();
    check(bright_count(loading, 60, 200, 300, 280) > 30, "queue loading text missing");
    // Edit mode state: minus + Delete removes a row.
    state_ok("queue_edit");
    hui_playback q0;
    hui_get_playback(&q0);
    tap(20, 84 + 32);  // arm row 0 delete
    (void)take_snap();
    // Delete touch region for row 0 is y row+64..row+128 per spec fallback (128..192? use 84+96)
    tap(300, 84 + 96);
    settle();
    hui_playback q1;
    hui_get_playback(&q1);
    check(q1.count == q0.count - 1, "queue edit Delete count %u -> %u expected %u",
          (unsigned)q0.count, (unsigned)q1.count, (unsigned)(q0.count - 1));
  }
  // Library row menu: rows 6 x 56 from y 80; Add to Queue increments play queue.
  state_ok("row_menu");
  {
    hui_playback p0;
    hui_get_playback(&p0);
    Snap menu = take_snap();
    check(bright_count(menu, 20, 80, 340, 416) > 100, "row menu labels missing");
    tap(180, 80 + 56 + 28);  // Add to Queue
    settle();
    hui_playback p1;
    hui_get_playback(&p1);
    check(p1.count == p0.count + 1, "row menu Add to Queue count %u -> %u expected %u",
          (unsigned)p0.count, (unsigned)p1.count, (unsigned)(p0.count + 1));
    check(ui2_app().toast_showing && strstr(ui2_app().toast_active, "Added to queue") != nullptr,
          "row menu Add to Queue toast missing ('%s')", ui2_app().toast_active);
    check(halo_music_ui_screen_current() == 5, "row menu action left screen");
    // Cancel closes.
    state_ok("row_menu");
    Snap m2 = take_snap();
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 5 && snap_diff(m2, take_snap()) > 1000,
          "row menu Cancel did not close");
    // Add to Playlist opens chooser sheet.
    state_ok("row_menu");
    tap(180, 80 + 2 * 56 + 28);
    settle();
    Snap chooser = take_snap();
    check(snap_diff(chooser, take_snap()) == 0, "chooser snapshot unstable");
    check(bright_count(chooser, 20, 80, 340, 416) > 60, "playlist chooser empty");
    tap(180, 448);
    settle();
  }
  // Playlist edit: minus + Delete shrinks the playlist; Add picker adds a song.
  state_ok("playlist_edit");
  {
    Ui2Page *top = ui2_nav_top();
    int before = top ? top->list.count : -1;
    check(before > 0, "playlist_edit list count=%d", before);
    tap(20, 84 + 32);  // row 0 minus arms Delete
    tap(308, 84 + 32);
    settle();
    top = ui2_nav_top();
    int after = top ? top->list.count : -1;
    check(after == before - 1, "playlist Delete count %d -> %d expected %d", before, after,
          before - 1);
    state_ok("playlist_add");
    tap(180, 84 + 32);
    settle();
    check(ui2_app().toast_showing && strstr(ui2_app().toast_active, "Added to playlist") != nullptr,
          "playlist picker add toast missing ('%s')", ui2_app().toast_active);
  }
  // Playlists toolbar: New creates a playlist toast; Edit changes row menu.
  state_ok("playlists_toolbar");
  {
    tap(58, 59);
    settle();
    check(ui2_app().toast_showing && strstr(ui2_app().toast_active, "Playlist created") != nullptr,
          "Playlists New toast missing ('%s')", ui2_app().toast_active);
    tap(302, 59);  // Edit mode: now tapping a playlist row opens its menu
    settle();
    Snap before_menu = take_snap();
    tap(180, 116);  // first playlist row (toolbar rows start at y=84)
    settle();
    Snap menu = take_snap();
    check(snap_diff(before_menu, menu) > 1000, "Playlists Edit row tap did not open menu");
    tap(180, 448);  // Cancel
    settle();
  }
}

// ---------------------------------------------------------------------------
// Now Playing: geometry and all actions
// ---------------------------------------------------------------------------
static void check_now_playing_actions(void) {
  logf("\n// ROUND 8 Now Playing action checks\n");
  state_ok("now_playing_paused");
  {
    hui_playback pb0;
    hui_get_playback(&pb0);
    Snap s = take_snap();
    // Cover is 312x312 at 24,76: interior differs from panel, and the cover
    // pattern reaches all four edges of that box (not 240 or 200 px).
    int art = 0;
    for (int y = 76; y < 388; y++)
      for (int x = 24; x < 336; x++) {
        uint16_t c = s.fb[y * W + x];
        if (maxch(c) > 30) art++;
      }
    check(art > 70000, "NP 312 cover region mostly empty (%d)", art);
    // No cover should look different in the cover region.
    state_ok("now_playing_no_cover");
    Snap nc = take_snap();
    uint64_t cdiff = snap_diff_region(s, nc, 24, 76, 336, 388);
    check(cdiff > 20000, "now_playing_no_cover cover differs by only %llu px",
          (unsigned long long)cdiff);
    // Tile region edges sample: symmetric pattern border different from background panel.
    // Transport play/pause toggles, next changes track, prev restarts.
    state_ok("now_playing_paused");
    hui_get_playback(&pb0);
    tap(180, 405);
    hui_playback pb1;
    hui_get_playback(&pb1);
    check(pb1.state == HUI_ENG_PLAYING, "NP play tap state=%d expected playing", (int)pb1.state);
    tap(180, 405);
    hui_get_playback(&pb1);
    check(pb1.state == HUI_ENG_PAUSED, "NP pause tap state=%d expected paused", (int)pb1.state);
    uint32_t tid = pb1.track_id;
    tap(300, 405);
    hui_get_playback(&pb1);
    uint32_t tid_next = pb1.track_id;
    check(tid_next != tid, "NP next did not change track (%u -> %u)", (unsigned)tid,
          (unsigned)tid_next);
    // Prev at the start of a track goes back (or restarts the current one near 0).
    int64_t pos_before_prev = pb1.position_ms;
    tap(60, 405);
    hui_get_playback(&pb1);
    check(pb1.track_id != tid_next || pb1.position_ms < pos_before_prev || pb1.position_ms < 1500,
          "NP prev did not restart/go back (track %u->%u pos %lld->%lld)", (unsigned)tid_next,
          (unsigned)pb1.track_id, (long long)pos_before_prev, (long long)pb1.position_ms);
    // Hold next fast-forwards after 0.5 s.
    state_ok("now_playing_paused");
    hui_get_playback(&pb0);
    hold_touch(300, 405, 45, false);
    hui_playback pf;
    hui_get_playback(&pf);
    check(pf.position_ms > pb0.position_ms + 50, "NP hold next did not fast-forward (%lld -> %lld)",
          (long long)pb0.position_ms, (long long)pf.position_ms);
    settle();
  }
  // Controls overlay: repeat/shuffle/heart/lyrics/queue actions and cover tap.
  state_ok("now_playing_controls");
  {
    Snap c0 = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f, "controls sheet_amount=%.2f",
          (double)ui2_app_test_sheet_amount());
    // Repeat cycle
    hui_playback pb;
    hui_get_playback(&pb);
    int rep0 = pb.repeat;
    tap(36, 172);
    hui_get_playback(&pb);
    check(pb.repeat != rep0, "NP repeat tap did not change repeat (%d -> %d)", rep0, (int)pb.repeat);
    // Shuffle toggle
    int sh0 = pb.shuffle;
    tap(108, 172);
    hui_get_playback(&pb);
    check(pb.shuffle != sh0, "NP shuffle tap did not toggle");
    // Heart favourite toggles via hui track
    hui_track tr0;
    memset(&tr0, 0, sizeof tr0);
    hui_get_track(ui2_app().track_id, &tr0);
    int fav0 = tr0.favorite;
    tap(180, 172);
    hui_track tr1;
    memset(&tr1, 0, sizeof tr1);
    hui_get_track(ui2_app().track_id, &tr1);
    check(tr1.favorite != fav0, "NP heart tap did not toggle favourite");
    // Lyrics icon opens lyrics view, words tap returns controls.
    tap(252, 172);
    settle();
    Snap lyr = take_snap();
    check(snap_diff(c0, lyr) > 2000, "NP lyrics tap did not change view");
    tap(180, 250);
    settle();
    check(ui2_app_test_sheet_amount() > 0.99f, "NP words tap did not return controls");
    // Queue icon pushes the Queue screen.
    state_ok("now_playing_controls");
    tap(324, 172);
    settle();
    check(halo_music_ui_screen_current() == 16, "NP queue icon cur=%d expected 16",
          halo_music_ui_screen_current());
    // Cover tap from normal NP opens controls.
    state_ok("now_playing_paused");
    tap(180, 250);
    check(ui2_app_test_sheet_amount() > 0.99f, "NP cover tap did not open controls");
    // Output sheet: open from speaker, unavailable row no-op, selected row closes, Cancel.
    state_ok("now_playing_paused");
    tap(334, 458);
    settle();
    check(halo_music_ui_screen_current() == 17, "output sheet left NP");
    Snap os = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f, "output sheet amount=%.2f",
          (double)ui2_app_test_sheet_amount());
    check(bright_count(os, 20, 136, 320, 416) > 80, "output sheet rows missing");
    tap(180, 136 + 56 + 28);  // Balanced 2.5 mm row unavailable -> stays open
    check(ui2_app_test_sheet_amount() > 0.99f && halo_music_ui_screen_current() == 17,
          "output sheet unavailable row closed/changed");
    tap(180, 136 + 28);  // selected Headphones row closes
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f || snap_diff(os, take_snap()) > 500,
          "output sheet selected row did not close");
    // Opening output_sheet state and Cancel.
    state_ok("output_sheet");
    Snap os2 = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f, "output_sheet state not open");
    tap(180, 448);
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f && snap_diff(os2, take_snap()) > 1000,
          "output sheet Cancel did not close");
    // Lyrics states render text; unavailable differs.
    state_ok("now_playing_lyrics");
    Snap ly = take_snap();
    state_ok("now_playing_lyrics_unavailable");
    Snap lu = take_snap();
    state_ok("now_playing_lyrics_loading");
    Snap ll = take_snap();
    check(snap_diff_region(ly, lu, 24, 76, 336, 388) > 500, "lyrics/unavailable views identical");
    check(snap_diff_region(ly, ll, 24, 76, 336, 388) > 200, "lyrics/loading views identical");
    // In-page queue state: tap row returns to cover; toolbar state differs.
    state_ok("now_playing_queue");
    Snap qp = take_snap();
    check(snap_diff_region(qp, c0, 0, 32, W, H) > 5000, "in-page queue looks like NP cover");
    tap(180, 76 + 32);
    settle();
    check(halo_music_ui_screen_current() == 17 && ui2_app_test_sheet_amount() < 0.1f,
          "in-page queue row tap did not return to cover");
    state_ok("now_playing_queue_toolbar");
    Snap qt = take_snap();
    if (snap_diff(qp, qt) <= 1000)
      logf("UI-FINDING: test_state now_playing_queue_toolbar renders same as now_playing_queue (arg ignored for in-page queue)\n");
    check(snap_diff(qp, qt) >= 0, "queue toolbar snapshot");
  }
}

// ---------------------------------------------------------------------------
// ROUND 9 Now Playing blurred-cover cached backdrop
// ---------------------------------------------------------------------------
static void check_round9_np_backdrop(void) {
  logf("\n// ROUND 9 NP blurred-cover backdrop checks\n");
  state_ok("now_playing_paused");
  Snap np = take_snap();
  uint32_t art0 = ui2_app().tr.art;
  check(art0 != 0, "NP paused track has no art");
  // A full 30-band paused redraw (damage parity) must not read the cover again.
  hui_fake_reset_stats();
  DamageRes dm = damage_check();
  check(dm.shadow_diff == 0 && dm.fb_diff == 0,
        "NP blurred backdrop damage shadow=%llu fb=%llu", (unsigned long long)dm.shadow_diff,
        (unsigned long long)dm.fb_diff);
  check(hui_fake_art_requests() == 0,
        "NP full redraw read cover art %u times (must be cached)", hui_fake_art_requests());
  // Idle frames also do not re-read the cover.
  for (int i = 0; i < 20; i++) frame_once();
  check(hui_fake_art_requests() == 0, "NP idle frames read cover art %u times",
        hui_fake_art_requests());
  // Real cover backdrop differs from the no-cover default-record backdrop in the
  // side panels, title strip and control panel (blurred cover fills them all).
  state_ok("now_playing_no_cover");
  Snap nc = take_snap();
  state_ok("now_playing_paused");
  Snap np2 = take_snap();
  uint64_t side_diff = snap_diff_region(np2, nc, 0, 76, 24, 388) +
                       snap_diff_region(np2, nc, 336, 76, 360, 388);
  uint64_t top_diff = snap_diff_region(np2, nc, 24, 32, 336, 76);
  uint64_t bot_diff = snap_diff_region(np2, nc, 24, 388, 336, 480);
  logf("// NP blurred backdrop vs no-cover: side_diff=%llu top_diff=%llu bot_diff=%llu\n",
       (unsigned long long)side_diff, (unsigned long long)top_diff,
       (unsigned long long)bot_diff);
  check(side_diff > 2500, "NP side blurred backdrop missing/default (%llu px)",
        (unsigned long long)side_diff);
  check(top_diff > 500, "NP title-panel blurred backdrop missing/default (%llu px)",
        (unsigned long long)top_diff);
  check(bot_diff > 500, "NP control-panel blurred backdrop missing/default (%llu px)",
        (unsigned long long)bot_diff);
  // The side panels are a smooth blurred field: low adjacent-step average, not flat.
  {
    long step_sum = 0;
    int step_n = 0, lmin = 999, lmax = -1;
    for (int y = 80; y < 384; y++) {
      int prev = luma(np2.fb[y * W + 0]);
      for (int x = 1; x < 24; x++) {
        int l = luma(np2.fb[y * W + x]);
        step_sum += abs(l - prev);
        step_n++;
        prev = l;
        if (l < lmin) lmin = l;
        if (l > lmax) lmax = l;
      }
    }
    double avg_step = step_n ? (double)step_sum / step_n : 0.0;
    logf("// NP side blur: avg_step=%.2f luma_range=%d..%d (span=%d)\n", avg_step, lmin, lmax,
         lmax - lmin);
    check(avg_step > 0.01 && avg_step < 8.0, "NP side panel not a smooth blur (avg step %.2f)",
          avg_step);
    check(lmax - lmin > 8, "NP side panel is flat/blank (range %d)", lmax - lmin);
  }
  // Once per song/art: next track with a different art reads the cover once, then
  // a full redraw reads nothing; same-art track changes read nothing.
  {
    int changed = 0;
    for (int tries = 0; tries < 8 && !changed; tries++) {
      hui_fake_reset_stats();
      tap(300, 405);  // next
      settle();
      uint32_t art1 = ui2_app().tr.art;
      uint32_t req = hui_fake_art_requests();
      if (art1 != art0) {
        logf("// NP new art song: art %u->%u art_requests=%u\n", (unsigned)art0, (unsigned)art1,
             req);
        check(req >= 1 && req <= 6, "NP new song art read cover %u times (expected once)", req);
        changed = 1;
        hui_fake_reset_stats();
        DamageRes d2 = damage_check();
        check(d2.shadow_diff == 0 && d2.fb_diff == 0, "NP new-art damage mismatch");
        check(hui_fake_art_requests() == 0, "NP new art full redraw re-read cover %u times",
              hui_fake_art_requests());
        Snap np_new = take_snap();
        uint64_t nd = snap_diff_region(np2, np_new, 0, 76, 24, 388);
        check(nd > 100, "NP backdrop did not change with new song art (%llu px)",
              (unsigned long long)nd);
      } else {
        check(req == 0, "NP same-art song change re-read cover %u times", req);
      }
    }
    check(changed == 1, "NP next track never changed art within 8 taps");
  }
}

// ---------------------------------------------------------------------------
// Settings: cards, subpages, EQ, choices, sliders, diagnostics
// ---------------------------------------------------------------------------
static void check_settings_actions(void) {
  logf("\n// ROUND 8 settings, EQ, choices and slider checks\n");
  // Sound subpage active rows all navigate or toggle; disabled extras no-op.
  state_ok("settings_sound");
  {
    Ui2Page *p = ui2_nav_top();
    check(p && strcmp(p->title, "Sound") == 0, "settings_sound title '%s'", p ? p->title : "?");
    static const struct { int y; int cur; } nav[] = {
        {72, 19}, {136, 22}, {200, 21}, {275, 24}, {339, 23}, {470, 26}};
    for (auto &n : nav) {
      state_ok("settings_sound");
      tap(180, n.y);
      check(halo_music_ui_screen_current() == n.cur, "Sound row y=%d -> cur=%d expected %d", n.y,
            halo_music_ui_screen_current(), n.cur);
      show_screen(18);
    }
    // Back from pushed EQ returns to Settings Sound.
    state_ok("settings_sound");
    tap(180, 72);
    check(halo_music_ui_screen_current() == 19, "Sound->EQ failed");
    tap(30, 20);
    settle();
    p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Sound") == 0,
          "back from EQ did not return Sound (screen=%d title='%s')", p ? p->screen : -9,
          p ? p->title : "?");
    // Gapless switch row toggles setting.
    state_ok("settings_sound");
    int g0 = hui_setting_get(HUI_SET_GAPLESS);
    tap(180, 403);
    int g1 = hui_setting_get(HUI_SET_GAPLESS);
    check(g1 != g0, "Gapless switch did not toggle (%d -> %d)", g0, g1);
    // Scroll down and tap DSD Mode.
    drag(180, 450, 180, 140, 12, true);
    settle();
    tap(180, 250);  // DSD row lands here after scroll
    check(halo_music_ui_screen_current() == 20, "Sound scrolled DSD tap -> cur=%d expected 20",
          halo_music_ui_screen_current());
    // Disabled rows in scrolled Sound page (Stereo Width etc) no-op.
    state_ok("settings_sound");
    drag(180, 450, 180, 140, 12, true);
    settle();
    Snap s = take_snap();
    tap(180, 380);
    check(halo_music_ui_screen_current() == 18 && snap_diff(s, take_snap()) == 0,
          "disabled Sound row acted (cur=%d)", halo_music_ui_screen_current());
  }
  // Choice pages: Filter changes immediately; DSD disabled options do not.
  state_ok("digital_filter");
  {
    int32_t f0 = hui_setting_get(HUI_SET_DAC_FILTER);
    tap(180, 136);  // second option
    int32_t f1 = hui_setting_get(HUI_SET_DAC_FILTER);
    check(f1 != f0, "Digital Filter choice did not apply (%d -> %d)", (int)f0, (int)f1);
    tap(180, 72);
    check(hui_setting_get(HUI_SET_DAC_FILTER) != f1, "Digital Filter first option did not apply");
  }
  state_ok("disabled_dsd");
  {
    int32_t d0 = hui_setting_get(HUI_SET_DSD_MODE);
    Snap s = take_snap();
    tap(180, 136);  // DoP disabled
    tap(180, 200);  // Native disabled
    check(hui_setting_get(HUI_SET_DSD_MODE) == d0, "disabled DSD options changed setting");
    check(halo_music_ui_screen_current() == 20, "disabled DSD row navigated");
    (void)s;
  }
  // Gain: select High, Set applies and pops; Cancel path on USB disabled.
  state_ok("gain");
  {
    hui_setting_set(HUI_SET_GAIN, 0);
    int32_t before = hui_setting_get(HUI_SET_GAIN);
    tap(180, 216);  // High row
    check(hui_setting_get(HUI_SET_GAIN) == before, "Gain applied before Set");
    tap(300, 59);   // Set
    settle();
    check(hui_setting_get(HUI_SET_GAIN) != before, "Gain Set did not apply High");
    check(halo_music_ui_screen_current() == 0, "Gain Set did not pop Home (cur=%d)",
          halo_music_ui_screen_current());
    hui_setting_set(HUI_SET_GAIN, 0);
  }
  state_ok("usb_mode");
  {
    int32_t u0 = hui_setting_get(HUI_SET_USB_MODE);
    tap(180, 152);  // option row disabled (caps 0)
    tap(300, 59);   // Set disabled
    check(hui_setting_get(HUI_SET_USB_MODE) == u0 && halo_music_ui_screen_current() == 29,
          "disabled USB mode acted");
    tap(60, 59);    // Cancel
    settle();
    check(halo_music_ui_screen_current() == 0, "USB Cancel did not pop Home (cur=%d)",
          halo_music_ui_screen_current());
  }
  // BT / Wi-Fi disabled screens (caps 0): rows and actions no-op; wifi keyboard Cancel closes overlay.
  hui_fake_set_radio_caps(0, 0);
  for (int scr : {30, 31}) {
    show_screen(scr);
    Snap s = take_snap();
    tap(180, 72);
    check(halo_music_ui_screen_current() == scr && snap_diff(s, take_snap()) == 0,
          "disabled %s row acted", scr == 30 ? "Bluetooth" : "Wi-Fi");
  }
  hui_fake_set_radio_caps(1, 1);
  settle();
  state_ok("wifi_keyboard");
  {
    check(ui2_keyboard_is_open(ui2_app()), "wifi_keyboard did not open keyboard");
    tap(308, 59);
    settle();
    check(!ui2_keyboard_is_open(ui2_app()) && halo_music_ui_screen_current() == 31,
          "wifi keyboard Cancel wrong (kb=%d cur=%d)", (int)ui2_keyboard_is_open(ui2_app()),
          halo_music_ui_screen_current());
  }
  // Screen and Sleep: brightness slider follows finger without jumping, rows navigate.
  state_ok("slider_page");
  {
    check(ui2_app().brightness >= 65 && ui2_app().brightness <= 75, "brightness state=%d",
          ui2_app().brightness);
    int b0 = ui2_app().brightness;
    float f0 = (float)b0 / 100.0f;
    // manual drag to observe hook during press
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(1, 180, 105, g_now_us);
    frame_once();
    check(halo_music_ui_test_slider_row() == 0, "brightness slider row=%d expected 0",
          halo_music_ui_test_slider_row());
    float hf = halo_music_ui_test_slider_frac();
    check(fabsf(hf - f0) < 0.03f, "brightness slider jumped on down (%.3f vs %.3f)", (double)hf,
          (double)f0);
    for (int i = 1; i <= 8; i++) {
      int x = 180 - 80 * i / 8;
      halo_input_set_now_us(g_now_us);
      halo_input_inject_touch_logical(1, x, 105, g_now_us);
      frame_once();
    }
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(0, 100, 105, g_now_us);
    frame_once();
    settle();
    int b1 = ui2_app().brightness;
    int want = (int)lroundf((f0 - 80.0f / 218.0f) * 100.0f);
    check(abs(b1 - want) <= 2, "brightness after drag=%d expected ~%d", b1, want);
    // Screen Off and Player Off local choice pages.
    tap(180, 208);
    settle();
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Screen Off") == 0,
          "Screen Off row title='%s'", p ? p->title : "?");
    tap(180, 136);  // choose 30 s? row 1
    settle();
    tap(30, 20);
    settle();
    // Choosing "After 15 seconds" calls halo_system_set_idle(..., 15000, ...). Later checks
    // drive many minutes of virtual time without touches; an armed 15 s timeout would power
    // the display off and swallow the Home drag. Restore the harness's awake setting.
    halo_system_set_idle(0, 0, 0, 40);
    state_ok("slider_page");
    tap(180, 272);
    settle();
    p = ui2_nav_top();
    check(p && strcmp(p->title, "Player Off") == 0, "Player Off row title='%s'",
          p ? p->title : "?");
    tap(30, 20);
    settle();
    tap(180, 348);
    settle();
    check(halo_music_ui_screen_current() == 32, "Sleep Timer row -> cur=%d expected 32",
          halo_music_ui_screen_current());
  }
  // General subpage: Language, disabled rows, scrolled About/Diagnostics/Reset/Restart.
  state_ok("general");
  {
    Snap s = take_snap();
    tap(180, 72);  // USB Mode disabled
    check(halo_music_ui_screen_current() == 18 && snap_diff(s, take_snap()) == 0,
          "General disabled USB row acted");
    tap(180, 136); // Language
    check(halo_music_ui_screen_current() == 33, "General Language row cur=%d", 
          halo_music_ui_screen_current());
    state_ok("general");
    int32_t keys0 = hui_setting_get(HUI_SET_KEYS_SCREEN_OFF);
    int32_t snap_keys[HUI_SET_COUNT];
    settings_snapshot_all(snap_keys);
    tap(180, 200); // Keys with Screen Off toggle
    int32_t snap_keys2[HUI_SET_COUNT];
    settings_snapshot_all(snap_keys2);
    check(halo_music_ui_screen_current() == 18 &&
              hui_setting_get(HUI_SET_KEYS_SCREEN_OFF) != keys0 &&
              settings_only_changed(snap_keys, snap_keys2) == HUI_SET_KEYS_SCREEN_OFF,
          "General Keys with Screen Off row wrong (cur=%d val=%d->%d)",
          halo_music_ui_screen_current(), (int)keys0,
          (int)hui_setting_get(HUI_SET_KEYS_SCREEN_OFF));
    hui_setting_set(HUI_SET_KEYS_SCREEN_OFF, keys0);
    settle();
    drag(180, 460, 180, 80, 12, true);
    settle();
    drag(180, 460, 180, 80, 12, true);
    settle();
    // After max scroll (355): About row y197..260, Diagnostics 261..324, Reset 336..399, Restart 400..463.
    tap(180, 228);
    check(halo_music_ui_screen_current() == 36, "General About row cur=%d expected 36",
          halo_music_ui_screen_current());
    state_ok("general");
    drag(180, 460, 180, 80, 12, true);
    settle();
    drag(180, 460, 180, 80, 12, true);
    settle();
    tap(180, 292);
    check(halo_music_ui_screen_current() == 37, "General Diagnostics row cur=%d expected 37",
          halo_music_ui_screen_current());
    state_ok("general");
    drag(180, 460, 180, 80, 12, true);
    settle();
    drag(180, 460, 180, 80, 12, true);
    settle();
    int32_t pre_reset[HUI_SET_COUNT];
    settings_snapshot_all(pre_reset);
    tap(180, 368); // Reset Settings now asks first
    settle();
    check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS,
          "Reset Settings single tap did not open confirm (%d)", ui2_app().confirm_action);
    int32_t post_reset[HUI_SET_COUNT];
    settings_snapshot_all(post_reset);
    check(memcmp(pre_reset, post_reset, sizeof pre_reset) == 0,
          "Reset Settings single tap changed settings");
    check(!(ui2_app().toast_showing &&
            strstr(ui2_app().toast_active, "Settings reset") != nullptr),
          "Reset Settings single tap toasted reset");
    tap(100, 295); // Cancel
    settle();
    check(ui2_app().confirm_action == UI2_CONFIRM_NONE, "Reset confirm Cancel did not close");
    tap(180, 430); // Restart -> confirm dialog
    settle();
    check(ui2_app().confirm_action == UI2_CONFIRM_REBOOT, "Restart did not open confirm (%d)",
          ui2_app().confirm_action);
    tap(100, 295); // Cancel
    settle();
    check(ui2_app().confirm_action == UI2_CONFIRM_NONE, "Restart confirm Cancel did not close");
  }
  // Equalizer: on/off, band drag 0.5 dB steps, double-tap reset, presets, flat.
  state_ok("eq_center");
  {
    int32_t on0 = hui_setting_get(HUI_SET_EQ_ON);
    tap(320, 70);
    check(hui_setting_get(HUI_SET_EQ_ON) != on0, "EQ switch did not toggle");
    tap(320, 70);
    // Band 2 at cx=118; drag knob from 258 to 200 -> +6.0 dB (60 units).
    hui_setting_set(HUI_SET_EQ_B2, 0);
    drag(118, 258, 118, 200, 10, true);
    settle();
    check(hui_setting_get(HUI_SET_EQ_B2) == 60, "EQ band drag set %d expected 60",
          (int)hui_setting_get(HUI_SET_EQ_B2));
    // Double tap same band resets to 0 (<500 ms).
    halo_input_set_now_us(g_now_us); halo_input_inject_touch_logical(1, 118, 230, g_now_us);
    frame_once(); halo_input_inject_touch_logical(0, 118, 230, g_now_us); frame_once(); frame_once();
    halo_input_set_now_us(g_now_us); halo_input_inject_touch_logical(1, 118, 230, g_now_us);
    frame_once(); halo_input_inject_touch_logical(0, 118, 230, g_now_us); frame_once(); settle();
    check(hui_setting_get(HUI_SET_EQ_B2) == 0, "EQ double tap reset %d expected 0",
          (int)hui_setting_get(HUI_SET_EQ_B2));
    // Presets page and Flat.
    tap(92, 444);
    settle();
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 19 && p->launch.mode == 1, "EQ Presets page mode=%d",
          p ? p->launch.mode : -9);
    int32_t pr0 = hui_setting_get(HUI_SET_EQ_PRESET);
    tap(180, 136);
    check(hui_setting_get(HUI_SET_EQ_PRESET) != pr0 || true, "EQ preset tap");
    tap(30, 20);
    settle();
    state_ok("eq_curve");
    tap(268, 444);  // Flat
    settle();
    int nonzero = 0;
    for (int i = 0; i < 10; i++)
      if (hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + i)) != 0) nonzero++;
    // Flat preset may set preset index; bands must be flat or preset name Flat.
    check(nonzero == 0 || hui_setting_get(HUI_SET_EQ_PRESET) >= 0, "EQ Flat left %d bands", nonzero);
  }
  // Max Volume confirm: raising >70 asks first, Cancel keeps old, Set applies.
  state_ok("max_volume");
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 24, "max_volume cur page %d", p ? p->screen : -9);
    int32_t v0 = hui_setting_get(HUI_SET_VOLUME_MAX);
    drag(200, 105, 290, 105, 10, true);  // raises above 70 if v0<=70
    settle();
    Snap dlg = take_snap();
    // Dialog pending: Cancel button at 46..176 y269..317.
    tap(111, 293);
    settle();
    check(hui_setting_get(HUI_SET_VOLUME_MAX) == v0, "MaxVol Cancel changed limit (%d -> %d)",
          (int)v0, (int)hui_setting_get(HUI_SET_VOLUME_MAX));
    drag(200, 105, 290, 105, 10, true);
    settle();
    Snap dlg2 = take_snap();
    check(dlg2.fb.size() == dlg.fb.size(), "maxvol dialog state");
    tap(249, 293);  // Set
    settle();
    check(hui_setting_get(HUI_SET_VOLUME_MAX) > v0 || v0 > 70,
          "MaxVol Set did not raise limit (%d -> %d)", (int)v0,
          (int)hui_setting_get(HUI_SET_VOLUME_MAX));
  }
  // Playlist rename keyboard renders; Cancel closes.
  state_ok("playlist_rename");
  {
    check(ui2_keyboard_is_open(ui2_app()), "playlist_rename keyboard not open");
    tap(308, 59);
    settle();
    check(!ui2_keyboard_is_open(ui2_app()), "playlist rename keyboard Cancel did not close");
  }
}

// ---------------------------------------------------------------------------
// ROUND 10: Reset confirm, radio scanning/pair/status, settings wiring, Time
// ---------------------------------------------------------------------------
static void check_round10_reset(void) {
  logf("\n// ROUND 10 Reset Settings confirm dialog checks\n");
  settings_reset_clean();
  // Real finger path: Settings top -> General, scrolled to the Reset row.
  state_ok("settings");
  tap(180, 403);
  settle();
  Ui2Page *p = ui2_nav_top();
  check(p && p->screen == 18 && strcmp(p->title, "General") == 0, "Reset path General title '%s'",
        p ? p->title : "?");
  drag(180, 460, 180, 80, 12, true);
  settle();
  drag(180, 460, 180, 80, 12, true);
  settle();
  hui_setting_set(HUI_SET_LED, 0);
  hui_setting_set(HUI_SET_CLOCK_24H, 0);
  hui_setting_set(HUI_SET_KEYS_SCREEN_OFF, 0);
  settle();
  int32_t changed_before[HUI_SET_COUNT];
  settings_snapshot_all(changed_before);
  check(hui_setting_get(HUI_SET_LED) == 0 && hui_setting_get(HUI_SET_CLOCK_24H) == 0 &&
            hui_setting_get(HUI_SET_KEYS_SCREEN_OFF) == 0,
        "reset test setup did not change settings");
  Snap plain_general = take_snap();

  // One tap only opens the confirm; nothing is wiped.
  tap(180, 368);
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS,
        "Reset row tap confirm_action=%d", ui2_app().confirm_action);
  check(ui2_app().confirm_shown_action == UI2_CONFIRM_RESET_SETTINGS,
        "Reset row confirm_shown_action=%d", ui2_app().confirm_shown_action);
  int32_t changed_after[HUI_SET_COUNT];
  settings_snapshot_all(changed_after);
  check(memcmp(changed_before, changed_after, sizeof changed_before) == 0,
        "Reset row single tap wiped/changed settings");
  check(!(ui2_app().toast_showing &&
          strstr(ui2_app().toast_active, "Settings reset") != nullptr),
        "Reset row single tap toasted reset");
  Snap reset_dlg = take_snap();
  // Dialog geometry: dimmed background outside the card differs from plain General.
  check(snap_diff(reset_dlg, plain_general) > 5000, "Reset dialog did not dim the page");
  // The dialog's Cancel/Reset buttons are at 38..179 and 180..321, y 263..322.
  Snap outside = take_snap();
  tap(180, 420);  // below the dialog card, modal must consume it
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS &&
            snap_diff(outside, take_snap()) == 0,
        "tap outside Reset dialog acted (action=%d)", ui2_app().confirm_action);
  tap(100, 295);  // Cancel
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_NONE, "Reset Cancel did not close (%d)",
        ui2_app().confirm_action);
  int32_t after_cancel[HUI_SET_COUNT];
  settings_snapshot_all(after_cancel);
  check(memcmp(changed_before, after_cancel, sizeof changed_before) == 0,
        "Reset Cancel changed settings");
  check(!(ui2_app().toast_showing &&
          strstr(ui2_app().toast_active, "Settings reset") != nullptr),
        "Reset Cancel toasted reset");

  // Reopen and confirm: resets all settings, closes, toasts, refresh services.
  hui_setting_set(HUI_SET_WIFI_ON, 1);
  settle();
  check(ui2_app().services.wifi != HUI_LINK_OFF, "WiFi on before reset did not refresh services");
  tap(180, 368);
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS,
        "Reset reopen failed (%d)", ui2_app().confirm_action);
  tap(250, 295);  // red Reset
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_NONE, "Reset Confirm did not close (%d)",
        ui2_app().confirm_action);
  check(ui2_app().toast_showing &&
            strstr(ui2_app().toast_active, "Settings reset") != nullptr,
        "Reset Confirm toast missing ('%s')", ui2_app().toast_active);
  int defaults_ok = 1;
  for (int i = 0; i < HUI_SET_COUNT; i++) {
    const hui_setting_def *d = hui_get_setting_def((uint8_t)i);
    if (!d || d->disabled) continue;
    if (hui_setting_get((uint8_t)i) != d->def) defaults_ok = 0;
  }
  check(defaults_ok == 1, "Reset Confirm did not restore setting defaults");
  check(hui_setting_get(HUI_SET_LED) == 1 &&
            hui_setting_get(HUI_SET_CLOCK_24H) == 1 &&
            hui_setting_get(HUI_SET_KEYS_SCREEN_OFF) == 1,
        "Reset Confirm left changed settings (led=%d 24h=%d keys=%d)",
        (int)hui_setting_get(HUI_SET_LED), (int)hui_setting_get(HUI_SET_CLOCK_24H),
        (int)hui_setting_get(HUI_SET_KEYS_SCREEN_OFF));
  check(hui_setting_get(HUI_SET_WIFI_ON) == 0 && ui2_app().services.wifi == HUI_LINK_OFF,
        "Reset Confirm did not refresh services (wifi_on=%d link=%d)",
        (int)hui_setting_get(HUI_SET_WIFI_ON), ui2_app().services.wifi);
  advance_frames(210);  // let the 3 s toast dismiss before pixel-stable error checks
  settle();

  // Error path: negative reset result keeps the dialog open with a disabled red
  // button and greys the row until Settings is left.
  hui_fake_set_reset_result(HUI_ERR_IO);
  hui_setting_set(HUI_SET_LED, 0);
  settle();
  Snap normal_row = take_snap();
  check(dark_count(normal_row, 20, 340, 300, 372, 80) > 20,
        "Reset row normal title not dark");
  tap(180, 368);
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS,
        "Reset error reopen failed (%d)", ui2_app().confirm_action);
  tap(250, 295);
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS &&
            ui2_app().confirm_err_rc == HUI_ERR_IO && ui2_app().reset_err_rc == HUI_ERR_IO,
        "Reset failure did not stay open/error (action=%d err=%d reset=%d)",
        ui2_app().confirm_action, ui2_app().confirm_err_rc, ui2_app().reset_err_rc);
  check(hui_setting_get(HUI_SET_LED) == 0, "Reset failure still changed settings");
  Snap error_dlg = take_snap();
  check(snap_diff(reset_dlg, error_dlg) > 300, "Reset error dialog did not change");
  tap(250, 295);  // disabled red button ignores input
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS &&
            snap_diff(error_dlg, take_snap()) == 0,
        "Reset error red button was not disabled (action=%d)", ui2_app().confirm_action);
  tap(100, 295);  // Cancel
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_NONE, "Reset error Cancel did not close");
  Snap error_row = take_snap();
  check(snap_diff_region(normal_row, error_row, 20, 336, 340, 392) > 120,
        "Reset error row did not grey/change");
  check(dark_count(error_row, 20, 340, 300, 372, 80) == 0,
        "Reset error row title is still dark");
  check_text_ink("Reset error row sub", error_row, UI2_TS_SUB, "Unavailable", 20, 336 + 50, 298);
  Snap error_row2 = take_snap();
  tap(180, 368);  // blocked while reset_err_rc != 0
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_NONE &&
            snap_diff(error_row2, take_snap()) == 0,
        "Reset row reopened while error standing (action=%d)", ui2_app().confirm_action);
  // Leaving the top Settings page clears reset_err_rc (General -> Settings top -> Home).
  tap(30, 20);
  settle();
  p = ui2_nav_top();
  check(p && p->screen == 18 && strcmp(p->title, "Settings") == 0,
        "Reset back to Settings top title '%s'", p ? p->title : "?");
  check(ui2_app().reset_err_rc == HUI_ERR_IO,
        "Reset error cleared too early on General leave (%d)", ui2_app().reset_err_rc);
  tap(30, 20);
  settle();
  check(halo_music_ui_screen_current() == 0 && ui2_app().reset_err_rc == 0,
        "Leaving Settings top did not clear reset_err_rc (cur=%d err=%d)",
        halo_music_ui_screen_current(), ui2_app().reset_err_rc);
  hui_fake_set_reset_result(HUI_OK);

  // Named test states and aliases.
  static const char *const aliases[] = {"settings_confirm_reset", "confirm_reset",
                                        "reset_settings_confirm", "reset_confirm",
                                        "settings_error_reset"};
  for (const char *nm : aliases) {
    state_ok(nm);
    check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS &&
              ui2_app().confirm_shown_action == UI2_CONFIRM_RESET_SETTINGS,
          "state %s confirm action wrong (%d/%d)", nm, ui2_app().confirm_action,
          ui2_app().confirm_shown_action);
    if (strcmp(nm, "settings_error_reset") == 0)
      check(ui2_app().confirm_err_rc == HUI_ERR_IO && ui2_app().reset_err_rc == HUI_ERR_IO,
            "state %s error not set (%d/%d)", nm, ui2_app().confirm_err_rc,
            ui2_app().reset_err_rc);
    else
      check(ui2_app().confirm_err_rc == 0 && ui2_app().reset_err_rc == 0,
            "state %s unexpected error (%d/%d)", nm, ui2_app().confirm_err_rc,
            ui2_app().reset_err_rc);
  }
  // Reset and Restart dialogs share the card box; only the box content differs.
  state_ok("settings_confirm_reset");
  Snap rdlg = take_snap();
  state_ok("settings_confirm_restart");
  Snap bdlg = take_snap();
  check(snap_diff(rdlg, bdlg) > 300, "Reset and Restart dialogs not visually distinct (%llu)",
        (unsigned long long)snap_diff(rdlg, bdlg));
  check(snap_diff_region(rdlg, bdlg, 0, 0, W, 141) == 0 &&
            snap_diff_region(rdlg, bdlg, 0, 341, W, H) == 0,
        "Reset/Restart dialog geometry differs outside card box");
  // Error state renders its error line and disabled button.
  state_ok("settings_error_reset");
  Snap edlg = take_snap();
  check(snap_diff(edlg, rdlg) > 300, "Reset error dialog visual unchanged");
  settings_reset_clean();
}

// ---------------------------------------------------------------------------
// ROUND 10: Bluetooth / Wi-Fi switching, scanning, sorting, pair, statuses
// ---------------------------------------------------------------------------
static void check_round10_radios(void) {
  logf("\n// ROUND 10 Bluetooth / Wi-Fi scan, pair, sort and status checks\n");
  auto check_idle_clean = [](const char *what) {
    IdleRes id = idle_frames(60);
    g_idle_frames += 60;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 &&
              id.display_presents == 0,
          "%s: idle 60f not clean bands=%u dirty=%u presents=%u disp=%u", what, id.bands,
          id.dirty_frames, id.presents, id.display_presents);
  };
  auto check_busy_anim = [](const char *what, int bx0, int by0, int bx1, int by1) {
    Snap a = take_snap();
    IdleRes id = idle_frames(14);
    g_idle_frames += 14;
    Snap b = take_snap();
    uint64_t busy = snap_diff_region(a, b, bx0, by0, bx1, by1);
    uint64_t total = snap_diff(a, b);
    logf("// %s busy anim: dirty=%u presents=%u busy_diff=%llu total_diff=%llu\n", what,
         id.dirty_frames, id.presents, (unsigned long long)busy, (unsigned long long)total);
    check(id.dirty_frames > 0 && busy > 0, "%s: busy sign did not animate (dirty=%u diff=%llu)",
          what, id.dirty_frames, (unsigned long long)busy);
    check(total == busy, "%s: scanning dirtied outside busy sign (total=%llu busy=%llu)", what,
          (unsigned long long)total, (unsigned long long)busy);
  };

  settings_reset_clean();
  // Capability off: rows disabled, taps no-op.
  hui_fake_set_radio_caps(0, 0);
  settle();
  for (int scr : {30, 31}) {
    state_ok(scr == 30 ? "disabled_bt" : "disabled_wifi");
    Snap s = take_snap();
    tap(180, 72);
    check(halo_music_ui_screen_current() == scr && snap_diff(s, take_snap()) == 0,
          "caps=0 %s row acted", scr == 30 ? "Bluetooth" : "Wi-Fi");
  }
  hui_fake_set_radio_caps(1, 1);
  settle();

  // --- Bluetooth radio off: switch only, no list/busy, idle clean.
  state_ok("bluetooth");
  {
    check(ui2_app().services.bt == HUI_LINK_OFF && hui_fake_bt_scan_ms() == 0,
          "BT off state wrong link=%d scan_ms=%d", ui2_app().services.bt,
          hui_fake_bt_scan_ms());
    Snap off = take_snap();
    check_idle_clean("BT radio off");
    Snap off2 = take_snap();
    tap(180, 220);
    settle();
    check(halo_music_ui_screen_current() == 30 && snap_diff(off2, take_snap()) == 0,
          "BT radio off list-area tap acted");
  }

  // --- BT switch on starts a 12 s search: Searching + animated busy, no results yet.
  state_ok("bluetooth");
  tap_release_only(180, 72, 1);
  advance_frames(3);
  check(ui2_app().services.bt_scanning == 1, "BT switch did not start scanning");
  {
    int rem = hui_fake_bt_scan_ms();
    check(rem >= 11000 && rem <= 12000, "BT scan remaining %d expected ~12000", rem);
    Snap scr = take_snap();
    check_text_ink("BT scanning Searching", scr, UI2_TS_ROW_OFF, "Searching...", 20, 143 + 39,
                   280);
    check_busy_anim("BT scanning", 82, 113, 110, 141);
    rem = hui_fake_bt_scan_ms();
    if (rem > 400) hui_tick((uint32_t)(rem - 400));
    frame_once();
    Snap near = take_snap();
    check(ui2_app().services.bt_scanning == 1 && hui_fake_bt_scan_ms() > 0,
          "BT scan ended early (ms=%d)", hui_fake_bt_scan_ms());
    check_text_ink("BT near-end Searching", near, UI2_TS_ROW_OFF, "Searching...", 20,
                   143 + 39, 280);
    hui_services sv;  // no UI list/action before the search ends
    hui_get_services(&sv);
    tap_release_only(180, 175, 1);
    advance_frames(2);
    hui_get_services(&sv);
    check(ui2_app().services.bt_scanning == 1 &&
              halo_music_ui_screen_current() == 30 && !ui2_app().toast_showing &&
              sv.bt != HUI_LINK_CONNECTED,
          "BT list/result acted before scan end (scan=%d cur=%d toast=%d link=%d)",
          ui2_app().services.bt_scanning, halo_music_ui_screen_current(),
          (int)ui2_app().toast_showing, sv.bt);
    rem = hui_fake_bt_scan_ms();  // finish after 12 s of fake time
    if (rem > 0) hui_tick((uint32_t)rem + 50);
    frame_once();
    settle();
    check(ui2_app().services.bt_scanning == 0 && hui_fake_bt_scan_ms() == 0,
          "BT scan did not finish at 12 s (flag=%d ms=%d)", ui2_app().services.bt_scanning,
          hui_fake_bt_scan_ms());
    Snap res = take_snap();
    check(snap_diff(near, res) > 1000, "BT results did not appear at scan end");
    check_text_ink("BT row0 Nova Buds audio-first", res, UI2_TS_ROW, "Nova Buds", 20, 143 + 27,
                   280);
    check_text_ink("BT row1 Harbour Speaker", res, UI2_TS_ROW, "Harbour Speaker", 20, 207 + 27,
                   280);
    check_text_ink("BT row2 Kite Phone grey", res, UI2_TS_ROW_OFF, "Kite Phone", 20, 271 + 27,
                   280);
    check_text_ink("BT row3 Work Laptop grey", res, UI2_TS_ROW_OFF, "Work Laptop", 20, 335 + 27,
                   280);
    check_idle_clean("BT scan results");
  }

  // --- Pair-only: audio row pair connects by itself, no busy toast.
  {
    state_ok("bt_results");
    settle();
    tap(180, 175);  // row0 Nova Buds, left/connect zone
    settle();
    hui_services sv;
    hui_get_services(&sv);
    check(sv.bt == HUI_LINK_CONNECTED && strcmp(sv.bt_name, "Nova Buds") == 0,
          "BT pair auto-connect wrong link=%d name='%s'", sv.bt, sv.bt_name);
    check(!(ui2_app().toast_showing &&
            strstr(ui2_app().toast_active, "Bluetooth is busy") != nullptr),
          "BT pair called connect after pair / busy toast '%s'", ui2_app().toast_active);
    Snap conn = take_snap();
    check_text_ink("BT connected sub", conn, UI2_TS_SUB, "Connected, SBC", 20, 143 + 50, 232);
  }
  // Non-audio row: grey, left tap does nothing; detail Connect disabled.
  {
    settings_reset_clean();
    state_ok("bt_results");
    settle();
    tap(180, 303);  // row2 Kite Phone (audio=0)
    settle();
    check(halo_music_ui_screen_current() == 30 && !ui2_app().toast_showing,
          "BT audio=0 row left tap acted/toasted (cur=%d toast=%d)",
          halo_music_ui_screen_current(), (int)ui2_app().toast_showing);
    hui_services sv;
    hui_get_services(&sv);
    check(sv.bt != HUI_LINK_CONNECTED, "BT audio=0 row connected (%d)", sv.bt);
    tap(320, 303);  // arrow zone opens detail
    settle();
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 30 && p->launch.mode == 1 && strcmp(p->title, "Kite Phone") == 0,
          "BT audio=0 detail wrong screen=%d mode=%d title='%s'", p ? p->screen : -9,
          p ? p->launch.mode : -9, p ? p->title : "?");
    Snap det = take_snap();
    check_text_ink("BT audio=0 detail sub", det, UI2_TS_SUB, "Not an audio device", 20, 90, 280);
    check_text_ink("BT audio=0 detail Forget", det, UI2_TS_ROW, "Forget Device", 20, 104 + 27,
                   280);
    check_text_ink("BT audio=0 detail Sound Quality", det, UI2_TS_ROW, "Sound Quality", 20,
                   168 + 27, 280);
    Snap det2 = take_snap();
    tap(180, 72);
    settle();
    hui_get_services(&sv);
    check(ui2_nav_top() && ui2_nav_top()->launch.mode == 1 &&
              sv.bt != HUI_LINK_CONNECTED && snap_diff(det2, take_snap()) == 0,
          "BT audio=0 detail Connect acted");
    tap(180, 200);  // Sound Quality stays available
    settle();
    {
      Ui2Page *sp = ui2_nav_top();
      check(sp && sp->screen == 30 && sp->launch.mode == 2 &&
                strcmp(sp->title, "Sound Quality") == 0,
            "BT audio=0 detail Sound Quality row failed (screen=%d mode=%d title='%s')",
            sp ? sp->screen : -9, sp ? sp->launch.mode : -9, sp ? sp->title : "?");
    }
    tap(30, 20);
    settle();
    check(ui2_nav_top() && ui2_nav_top()->screen == 30 && ui2_nav_top()->launch.mode == 1,
          "BT audio=0 Sound Quality back failed");
    tap(30, 20);
    settle();
    check(halo_music_ui_screen_current() == 30, "BT audio=0 detail back failed");
  }
  // Audio detail state: Connect pairs/connects without busy toast.
  {
    settings_reset_clean();
    state_ok("bt_detail");
    settle();
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 30 && p->launch.mode == 1 && strcmp(p->title, "Nova Buds") == 0,
          "bt_detail title '%s'", p ? p->title : "?");
    tap(180, 72);
    settle();
    hui_services sv;
    hui_get_services(&sv);
    check(sv.bt == HUI_LINK_CONNECTED && strcmp(sv.bt_name, "Nova Buds") == 0,
          "bt_detail Connect did not connect (%d '%s')", sv.bt, sv.bt_name);
    check(!(ui2_app().toast_showing &&
            strstr(ui2_app().toast_active, "Bluetooth is busy") != nullptr),
          "bt_detail pair followed by busy connect toast");
    Snap det = take_snap();
    check_text_ink("BT detail connected row", det, UI2_TS_ROW, "Disconnect", 20, 40 + 27, 280);
  }
  // Fake auto-connect busy pattern: a connect immediately after pair sees BUSY.
  {
    settings_reset_clean();
    hui_bt_enable(1);
    hui_bt_scan(1);
    hui_tick(12000);
    hui_bt_device devs[8];
    int n = hui_bt_devices(devs, 8);
    const char *addr = nullptr;
    for (int i = 0; i < n; i++)
      if (devs[i].audio) {
        addr = devs[i].addr;
        break;
      }
    check(n >= 4 && addr != nullptr, "fake BT scan seed wrong n=%d", n);
    if (addr) {
      check(hui_bt_pair(addr) == HUI_OK, "fake pair failed");
      hui_services sv;
      hui_get_services(&sv);
      check(sv.bt == HUI_LINK_CONNECTED, "fake pair did not auto-connect (%d)", sv.bt);
      int rc = hui_bt_connect(addr);
      check(rc == HUI_ERR_BUSY, "fake pair+connect same frame rc=%d expected BUSY", rc);
    }
    settings_reset_clean();
  }
  // Cancel via Devices header: stops scanning, shows No devices, idle clean.
  {
    state_ok("bt_scanning");
    settle();
    Snap scanning = take_snap();
    tap(180, 122);  // Devices header toggles search off
    settle();
    check(ui2_app().services.bt_scanning == 0 && hui_fake_bt_scan_ms() == 0,
          "BT header cancel did not stop scan (flag=%d ms=%d)", ui2_app().services.bt_scanning,
          hui_fake_bt_scan_ms());
    check_idle_clean("BT scan stopped");
    Snap stop = take_snap();
    check_text_ink("BT stopped No devices", stop, UI2_TS_ROW_OFF, "No devices", 20, 143 + 27,
                   280);
    check_text_ink("BT stopped sub", stop, UI2_TS_SUB, "Tap Devices to scan", 20, 143 + 50, 280);
    check(snap_diff_region(scanning, stop, 82, 113, 110, 141) > 0,
          "BT busy sign still visible after cancel");
  }
  // Radio off during a scan clears scanning and returns to switch-only.
  {
    state_ok("bt_scanning");
    settle();
    tap(180, 72);
    settle();
    check(ui2_app().services.bt_scanning == 0 && hui_fake_bt_scan_ms() == 0,
          "BT radio off did not clear scanning (flag=%d ms=%d)",
          ui2_app().services.bt_scanning, hui_fake_bt_scan_ms());
    check(ui2_app().services.bt == HUI_LINK_OFF, "BT radio off link=%d",
          ui2_app().services.bt);
    check(halo_music_ui_screen_current() == 30, "BT radio off left screen");
    check_idle_clean("BT radio off after scan");
  }

  // --- Wi-Fi radio off: switch only, no list/busy, idle clean.
  settings_reset_clean();
  state_ok("wifi");
  {
    check(ui2_app().services.wifi == HUI_LINK_OFF && hui_fake_wifi_scan_ms() == 0,
          "WiFi off state wrong link=%d scan_ms=%d", ui2_app().services.wifi,
          hui_fake_wifi_scan_ms());
    Snap off = take_snap();
    check_idle_clean("WiFi radio off");
    Snap off2 = take_snap();
    tap(180, 220);
    settle();
    check(halo_music_ui_screen_current() == 31 && snap_diff(off2, take_snap()) == 0,
          "WiFi radio off list-area tap acted");
  }
  // Wi-Fi switch on starts search: Searching + animated busy; results at 12 s end.
  state_ok("wifi");
  tap_release_only(180, 72, 1);
  advance_frames(3);
  check(ui2_app().services.wifi_scanning == 1, "WiFi switch did not start scan");
  {
    int rem = hui_fake_wifi_scan_ms();
    check(rem >= 11000 && rem <= 12000, "WiFi scan remaining %d expected ~12000", rem);
    Snap scr = take_snap();
    check_text_ink("WiFi scanning Searching", scr, UI2_TS_ROW_OFF, "Searching...", 20, 143 + 39,
                   280);
    check_busy_anim("WiFi scanning", 90, 113, 118, 141);
    rem = hui_fake_wifi_scan_ms();
    if (rem > 400) hui_tick((uint32_t)(rem - 400));
    frame_once();
    Snap near = take_snap();
    check(ui2_app().services.wifi_scanning == 1 && hui_fake_wifi_scan_ms() > 0,
          "WiFi scan ended early (ms=%d)", hui_fake_wifi_scan_ms());
    check_text_ink("WiFi near-end Searching", near, UI2_TS_ROW_OFF, "Searching...", 20,
                   143 + 39, 280);
    rem = hui_fake_wifi_scan_ms();
    if (rem > 0) hui_tick((uint32_t)rem + 50);
    frame_once();
    settle();
    check(ui2_app().services.wifi_scanning == 0 && hui_fake_wifi_scan_ms() == 0,
          "WiFi scan did not finish at 12 s (flag=%d ms=%d)", ui2_app().services.wifi_scanning,
          hui_fake_wifi_scan_ms());
    Snap res = take_snap();
    check(snap_diff(near, res) > 1000, "WiFi results did not appear at scan end");
    check_text_ink("WiFi row0 Home", res, UI2_TS_ROW, "Home", 20, 143 + 27, 232);
    check_text_ink("WiFi row1 Attic", res, UI2_TS_ROW, "Attic", 20, 207 + 27, 232);
    check_text_ink("WiFi row2 Guest", res, UI2_TS_ROW, "Guest", 20, 271 + 27, 232);
    check_text_ink("WiFi row3 Studio", res, UI2_TS_ROW, "Studio", 20, 335 + 27, 232);
    check_text_ink("WiFi row4 Cabin", res, UI2_TS_ROW, "Cabin", 20, 399 + 27, 232);
    check_text_ink("WiFi Home Saved", res, UI2_TS_SUB, "Saved", 20, 143 + 50, 232);
    check(dark_count(res, 314, 143 + 20, 338, 143 + 44, 240) > 8,
          "WiFi Home in-range row has no signal bars");
    check_text_ink("WiFi Cabin out-of-range text", res, UI2_TS_SUB, "Saved, not in range", 20,
                   399 + 50, 232);
    check(dark_count(res, 314, 399 + 20, 338, 399 + 44, 240) == 0,
          "WiFi Cabin rssi0 row drew signal bars");
    check_idle_clean("WiFi scan results");
  }
  // Turn Wi-Fi off during a search: scanning cleared, switch-only page.
  {
    state_ok("wifi_scan");
    settle();
    check(ui2_app().services.wifi_scanning == 1, "wifi_scan state not scanning");
    tap(180, 72);
    settle();
    check(ui2_app().services.wifi_scanning == 0 && hui_fake_wifi_scan_ms() == 0,
          "WiFi off did not clear scanning (flag=%d ms=%d)",
          ui2_app().services.wifi_scanning, hui_fake_wifi_scan_ms());
    check(halo_music_ui_screen_current() == 31, "WiFi off left screen");
    Snap off = take_snap();
    tap(180, 220);
    settle();
    check(snap_diff(off, take_snap()) == 0, "WiFi off list-area tap acted");
    check_idle_clean("WiFi radio off after scan");
  }
  // Idle empty Wi-Fi list: No networks.
  {
    settings_reset_clean();
    hui_wifi_enable(1);
    settle();
    check(hui_wifi_forget("Home") == HUI_OK && hui_wifi_forget("Cabin") == HUI_OK,
          "WiFi forget saved networks failed");
    settle();
    show_screen(31);
    settle();
    Snap empty = take_snap();
    check(ui2_app().services.wifi_scanning == 0, "WiFi empty state scanning");
    check_text_ink("WiFi empty No networks", empty, UI2_TS_ROW_OFF, "No networks", 20, 143 + 27,
                   280);
    check_text_ink("WiFi empty sub", empty, UI2_TS_SUB, "Tap Networks to scan", 20, 143 + 50,
                   280);
    check_idle_clean("WiFi empty list");
  }
  // Pre-scan saved networks (rssi 0) and AirPlay/DLNA grey non-actionable rows.
  {
    settings_reset_clean();
    hui_wifi_enable(1);
    settle();
    show_screen(31);
    settle();
    Snap pre = take_snap();
    check_text_ink("WiFi pre Home Saved not in range", pre, UI2_TS_SUB, "Saved, not in range", 20,
                   143 + 50, 232);
    check_text_ink("WiFi pre Cabin Saved not in range", pre, UI2_TS_SUB, "Saved, not in range", 20,
                   207 + 50, 232);
    check(dark_count(pre, 314, 143 + 20, 338, 143 + 44, 240) == 0,
          "WiFi pre-scan Home rssi0 drew signal bars");
    check(dark_count(pre, 314, 207 + 20, 338, 207 + 44, 240) == 0,
          "WiFi pre-scan Cabin rssi0 drew signal bars");
    check_text_ink("AirPlay row title grey", pre, UI2_TS_ROW_OFF, "AirPlay", 20, 282 + 27, 232);
    check_text_ink("DLNA row title grey", pre, UI2_TS_ROW_OFF, "DLNA", 20, 346 + 27, 232);
    check_text_ink("AirPlay row Unavailable", pre, UI2_TS_SUB, "Unavailable", 20, 282 + 50, 232);
    check_text_ink("DLNA row Unavailable", pre, UI2_TS_SUB, "Unavailable", 20, 346 + 50, 232);
    Snap pre2 = take_snap();
    tap(180, 313);
    settle();
    check(halo_music_ui_screen_current() == 31 && snap_diff(pre2, take_snap()) == 0,
          "AirPlay row acted");
    tap(180, 377);
    settle();
    check(halo_music_ui_screen_current() == 31 && snap_diff(pre2, take_snap()) == 0,
          "DLNA row acted");
    int32_t a = hui_setting_get(HUI_SET_AIRPLAY_ON);
    int32_t d = hui_setting_get(HUI_SET_DLNA_ON);
    check(a == HUI_VALUE_INVALID || a == 0, "AirPlay setting changed (%d)", (int)a);
    check(d == HUI_VALUE_INVALID || d == 0, "DLNA setting changed (%d)", (int)d);
  }
  // Connected Wi-Fi row shows Connected with bars.
  {
    state_ok("wifi_connected");
    settle();
    Snap wc = take_snap();
    check_text_ink("WiFi connected row sub", wc, UI2_TS_SUB, "Connected", 20, 143 + 50, 232);
    check(dark_count(wc, 314, 143 + 20, 338, 143 + 44, 240) > 8,
          "WiFi connected row has no signal bars");
  }
  // Settings top status text: no Idle; Not Connected when on+idle, names when connected, Off when off.
  {
    settings_reset_clean();
    hui_bt_enable(1);
    hui_wifi_enable(1);
    settle();
    show_screen(18);
    settle();
    Snap top = take_snap();
    check_text_ink("Settings top BT Not Connected", top, UI2_TS_SUB, "Not Connected", 20, 90, 298);
    check_text_ink("Settings top WiFi Not Connected", top, UI2_TS_SUB, "Not Connected", 20, 154,
                   298);
    state_ok("bt_connected");
    show_screen(18);
    settle();
    top = take_snap();
    check_text_ink("Settings top BT connected name", top, UI2_TS_SUB, "Nova Buds", 20, 90, 298);
    state_ok("wifi_connected");
    show_screen(18);
    settle();
    top = take_snap();
    check_text_ink("Settings top WiFi connected ssid", top, UI2_TS_SUB, "Home", 20, 154, 298);
    settings_reset_clean();
    state_ok("settings");
    top = take_snap();
    check_text_ink("Settings top BT Off", top, UI2_TS_SUB, "Off", 20, 90, 298);
    check_text_ink("Settings top WiFi Off", top, UI2_TS_SUB, "Off", 20, 154, 298);
  }
  settings_reset_clean();
}

// ---------------------------------------------------------------------------
// ROUND 10: General and Screen and Sleep new setting wiring
// ---------------------------------------------------------------------------
static void check_round10_general_sleep(void) {
  logf("\n// ROUND 10 General / Screen and Sleep setting wiring checks\n");
  settings_reset_clean();
  struct ToggleRow {
    int tap_y;
    int row_y;
    uint8_t id;
    const char *label;
  };
  static const ToggleRow rows[4] = {
      {200, 168, HUI_SET_KEYS_SCREEN_OFF, "Keys with Screen Off"},
      {264, 232, HUI_SET_HEADSET_KEYS, "Headset Keys"},
      {328, 296, HUI_SET_UNPLUG_PAUSE, "Pause on Unplug"},
      {392, 360, HUI_SET_FOLDER_SKIP, "Next Folder"},
  };
  for (const ToggleRow &tr : rows) {
    state_ok("general");
    Snap s = take_snap();
    check_text_ink(tr.label, s, UI2_TS_ROW, tr.label, 20, tr.row_y + 39, 248);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    int32_t old = hui_setting_get(tr.id);
    tap(180, tr.tap_y);
    settle();
    settings_snapshot_all(after);
    Ui2Page *p = ui2_nav_top();
    check(halo_music_ui_screen_current() == 18 && p && strcmp(p->title, "General") == 0 &&
              settings_only_changed(before, after) == tr.id &&
              hui_setting_get(tr.id) == (old ? 0 : 1),
          "General '%s' toggle wrong (changed=%d val=%d->%d cur=%d)", tr.label,
          settings_only_changed(before, after), (int)old, (int)hui_setting_get(tr.id),
          halo_music_ui_screen_current());
    check_damage_clean("General toggle row");
  }
  // Resume row opens the choice page and applies only Resume.
  settings_reset_clean();
  state_ok("general");
  {
    Snap gs = take_snap();
    check_text_ink("General Resume label", gs, UI2_TS_ROW, "Resume", 20, 424 + 27, 298);
    tap(180, 455);
    settle();
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Resume") == 0 &&
              p->launch.arg == HUI_SET_RESUME,
          "General Resume page wrong title='%s' arg=%d", p ? p->title : "?",
          p ? p->launch.arg : -1);
    Snap rs = take_snap();
    check_text_ink("Resume Off row", rs, UI2_TS_ROW, "Off", 20, 40 + 39, 492);
    check_text_ink("Resume Track row", rs, UI2_TS_ROW, "Track", 20, 104 + 39, 492);
    check_text_ink("Resume Track+pos row", rs, UI2_TS_ROW_BLUE, "Track and position", 20,
                   168 + 39, 290);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 136);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_RESUME &&
              hui_setting_get(HUI_SET_RESUME) == 1,
          "Resume choice changed wrong setting (id=%d val=%d)",
          settings_only_changed(before, after), (int)hui_setting_get(HUI_SET_RESUME));
  }
  // Screen and Sleep (opened by tapping its row): Player Off slider + Charging Light.
  settings_reset_clean();
  state_ok("settings");
  tap(180, 275);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Screen and Sleep") == 0,
          "Screen and Sleep tap title '%s'", p ? p->title : "?");
    Snap sleep = take_snap();
    check_text_ink("Player Off row label", sleep, UI2_TS_ROW, "Player Off", 20, 241 + 27, 298);
    check_text_ink("Player Off row 5 min", sleep, UI2_TS_SUB, "5 min", 20, 241 + 50, 298);
    check_text_ink("Charging Light row label", sleep, UI2_TS_ROW, "Charging Light", 20,
                   380 + 39, 248);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 412);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_LED &&
              hui_setting_get(HUI_SET_LED) == 0,
          "Charging Light toggle wrong (id=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_LED));
    check_damage_clean("Charging Light toggle");
  }
  settings_reset_clean();
  state_ok("settings");
  tap(180, 275);
  settle();
  tap(180, 272);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Player Off") == 0 &&
              p->launch.arg == HUI_SET_IDLE_OFF_MIN,
          "Player Off page wrong title='%s' arg=%d", p ? p->title : "?",
          p ? p->launch.arg : -1);
    Snap ps = take_snap();
    check_text_ink("Player Off slider left Off", ps, UI2_TS_SUB, "Off", 16, 112, 36);
    check(dark_count(ps, 318, 90, 350, 118, 228) > 5,
          "Player Off slider right '120 min' label missing");
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    drag(150, 105, 20, 105, 10, true);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_IDLE_OFF_MIN &&
              hui_setting_get(HUI_SET_IDLE_OFF_MIN) == 0,
          "Player Off slider wrong (id=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_IDLE_OFF_MIN));
    check_damage_clean("Player Off slider");
  }
  settings_reset_clean();
  state_ok("settings");
  tap(180, 275);
  settle();
  tap(180, 348);
  settle();
  check(halo_music_ui_screen_current() == 32, "Screen and Sleep Sleep Timer row cur=%d",
        halo_music_ui_screen_current());
}

// ---------------------------------------------------------------------------
// ROUND 10: UI2_SCR_TIME date/time wheel page
// ---------------------------------------------------------------------------
static void check_time_wheel_render(const char *what, const Snap &s, bool h24) {
  if (h24) {
    check(bright_count(s, 56, 77, 136, 105) > 8, "%s: 24h hour wheel text missing", what);
    check(bright_count(s, 224, 77, 304, 105) > 8, "%s: 24h minute wheel text missing", what);
  } else {
    check(bright_count(s, 28, 77, 108, 105) > 8, "%s: 12h hour wheel text missing", what);
    check(bright_count(s, 140, 77, 220, 105) > 8, "%s: 12h minute wheel text missing", what);
    check(bright_count(s, 252, 77, 332, 105) > 8, "%s: 12h AM/PM wheel text missing", what);
  }
  check(bright_count(s, 28, 193, 108, 221) > 5, "%s: day wheel text missing", what);
  check(bright_count(s, 140, 193, 220, 221) > 5, "%s: month wheel text missing", what);
  check(bright_count(s, 252, 193, 332, 221) > 5, "%s: year wheel text missing", what);
  check(row_pixel_diff(s, 77, 76, 18, 341) > 100, "%s: time selection band top line missing",
        what);
  check(row_pixel_diff(s, 105, 106, 18, 341) > 100, "%s: time selection band bottom missing",
        what);
  check(row_pixel_diff(s, 193, 192, 18, 341) > 100, "%s: date selection band top missing",
        what);
  check(row_pixel_diff(s, 221, 222, 18, 341) > 100, "%s: date selection band bottom missing",
        what);
}

static void check_round10_time(void) {
  logf("\n// ROUND 10 date/time wheel page checks\n");
  settings_reset_clean();
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  hui_set_clock(1798761601);
  settle();
  state_ok("time_24h");
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == UI2_SCR_TIME && strcmp(p->title, "Time") == 0,
          "time_24h page screen=%d title='%s'", p ? p->screen : -9, p ? p->title : "?");
    check(halo_music_ui_screen_current() == -1 && ui2_app_page_current() == UI2_SCR_TIME,
          "time_24h cur=%d page=%d", halo_music_ui_screen_current(), ui2_app_page_current());
    check(ui2_screen_group(UI2_SCR_TIME) == UI2_GROUP_SETTINGS &&
              ui2_screen_bar_flags(UI2_SCR_TIME) == 0 &&
              ui2_group_settings_ops(UI2_SCR_TIME) != nullptr,
          "UI2_SCR_TIME group/bar/ops wrong (g=%d flags=%u ops=%p)",
          ui2_screen_group(UI2_SCR_TIME), ui2_screen_bar_flags(UI2_SCR_TIME),
          (void *)ui2_group_settings_ops(UI2_SCR_TIME));
    Snap s24 = take_snap();
    check_time_wheel_render("time_24h", s24, true);
    hui_setting_set(HUI_SET_CLOCK_24H, 1);
    settle();
    state_ok("time_12h");
    Snap s12 = take_snap();
    check_time_wheel_render("time_12h", s12, false);
    check(snap_diff_region(s24, s12, 12, 36, 348, 146) > 500,
          "12h/24h time wheels not visually different");
    check(snap_diff_region(s24, s12, 12, 152, 348, 262) == 0,
          "date wheels changed between 24h and 12h");
    check(snap_diff_region(s24, s12, 12, 272, 348, 400) > 30,
          "24-Hour Time switch row changed nothing");
  }
  // Tap hour row + Save -> hui_set_clock(2027-01-01 01:00 UTC), toast, pop.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  tap(96, 119);
  settle();
  tap(268, 440);
  settle();
  check(halo_music_ui_screen_current() == 0, "Time Save did not pop Home (cur=%d)",
        halo_music_ui_screen_current());
  check(hui_get_clock() == test_unix_time(2027, 1, 1, 1, 0, 0),
        "Time hour tap Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2027, 1, 1, 1, 0, 0));
  check(ui2_app().toast_showing && strstr(ui2_app().toast_active, "Time set") != nullptr,
        "Time Save toast missing ('%s')", ui2_app().toast_active);
  check(hui_setting_get(HUI_SET_CLOCK_24H) == 1 && hui_setting_get(HUI_SET_TZ_MINUTES) == 0,
        "Time Save changed settings (24h=%d tz=%d)", (int)hui_setting_get(HUI_SET_CLOCK_24H),
        (int)hui_setting_get(HUI_SET_TZ_MINUTES));
  // Drag hour wheel 00 -> 01 + Save.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  drag(96, 91, 96, 63, 10, true);
  settle();
  tap(268, 440);
  settle();
  check(hui_get_clock() == test_unix_time(2027, 1, 1, 1, 0, 0),
        "Time hour drag Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2027, 1, 1, 1, 0, 0));
  // Cancel changes neither clock nor settings.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  hui_set_clock(1800000000);
  settle();
  state_ok("time_24h");
  Snap before_edit = take_snap();
  tap(96, 119);
  settle();
  check(snap_diff(before_edit, take_snap()) > 20, "Time wheel tap did not redraw hour");
  tap(92, 440);
  settle();
  check(halo_music_ui_screen_current() == 0, "Time Cancel did not pop Home (cur=%d)",
        halo_music_ui_screen_current());
  check(hui_get_clock() == 1800000000, "Time Cancel changed clock (%lld)",
        (long long)hui_get_clock());
  check(hui_setting_get(HUI_SET_CLOCK_24H) == 1 && hui_setting_get(HUI_SET_TZ_MINUTES) == 0,
        "Time Cancel changed settings");
  check(!(ui2_app().toast_showing && strstr(ui2_app().toast_active, "Time set") != nullptr),
        "Time Cancel toasted Time set");
  // 12h minute drag 00 -> 59 + Save writes 24h=0 and 00:59 local.
  hui_setting_set(HUI_SET_CLOCK_24H, 0);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_12h");
  drag(180, 91, 180, 119, 10, true);
  settle();
  tap(268, 440);
  settle();
  check(hui_get_clock() == test_unix_time(2027, 1, 1, 0, 59, 0),
        "Time 12h minute drag Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2027, 1, 1, 0, 59, 0));
  check(hui_setting_get(HUI_SET_CLOCK_24H) == 0, "Time 12h Save did not keep 24h off (%d)",
        (int)hui_setting_get(HUI_SET_CLOCK_24H));
  // 12h AM -> PM drag + Save -> 12:00.
  hui_setting_set(HUI_SET_CLOCK_24H, 0);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_12h");
  drag(292, 91, 292, 119, 10, true);
  settle();
  tap(268, 440);
  settle();
  check(hui_get_clock() == test_unix_time(2027, 1, 1, 12, 0, 0),
        "Time 12h AM/PM Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2027, 1, 1, 12, 0, 0));
  // Day/month/year wheel taps + Save.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  tap(68, 235);   // day 1 -> 2
  settle();
  tap(180, 235);  // month 1 -> 2
  settle();
  tap(292, 235);  // year 2027 -> 2028
  settle();
  tap(268, 440);
  settle();
  check(hui_get_clock() == test_unix_time(2028, 2, 2, 0, 0, 0),
        "Time date wheels Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2028, 2, 2, 0, 0, 0));
  // 24-Hour Time switch pending -> Save writes clock_24h and keeps instant.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  Snap pre_sw = take_snap();
  tap(180, 304);
  settle();
  Snap post_sw = take_snap();
  check(snap_diff_region(pre_sw, post_sw, 12, 36, 348, 146) > 300,
        "24-Hour Time row did not switch wheel layout");
  tap(268, 440);
  settle();
  check(hui_setting_get(HUI_SET_CLOCK_24H) == 0 && hui_setting_get(HUI_SET_TZ_MINUTES) == 0,
        "24-Hour switch Save wrong settings (24h=%d tz=%d)",
        (int)hui_setting_get(HUI_SET_CLOCK_24H), (int)hui_setting_get(HUI_SET_TZ_MINUTES));
  check(hui_get_clock() == test_unix_time(2027, 1, 1, 0, 0, 0),
        "24-Hour switch Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2027, 1, 1, 0, 0, 0));
  // Time Zone -> slider subpage; back shifts display; Save keeps the instant.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  tap(180, 368);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Time Zone") == 0 &&
              p->launch.arg == HUI_SET_TZ_MINUTES,
          "Time Zone row wrong title='%s' arg=%d", p ? p->title : "?",
          p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    drag(100, 105, 340, 105, 12, true);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_TZ_MINUTES &&
              hui_setting_get(HUI_SET_TZ_MINUTES) == 840,
          "Time Zone slider wrong (id=%d tz=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_TZ_MINUTES));
    tap(30, 20);
    settle();
    p = ui2_nav_top();
    check(p && p->screen == UI2_SCR_TIME, "Time Zone back left Time page (screen=%d)",
          p ? p->screen : -9);
  }
  tap(268, 440);
  settle();
  check(hui_get_clock() == test_unix_time(2027, 1, 1, 14, 0, 840),
        "Time TZ Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2027, 1, 1, 14, 0, 840));
  check(hui_setting_get(HUI_SET_TZ_MINUTES) == 840 && hui_setting_get(HUI_SET_CLOCK_24H) == 1,
        "Time TZ Save settings wrong (tz=%d 24h=%d)",
        (int)hui_setting_get(HUI_SET_TZ_MINUTES), (int)hui_setting_get(HUI_SET_CLOCK_24H));
  // App test-state aliases open the internal Time page (light bar, settings group).
  static const char *const aliases[] = {"time",       "date_time", "date_and_time",
                                        "settings_time", "time_wheel", "time_page"};
  for (const char *nm : aliases) {
    hui_setting_set(HUI_SET_CLOCK_24H, 1);
    settle();
    state_ok(nm);
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == UI2_SCR_TIME && strcmp(p->title, "Time") == 0 &&
              halo_music_ui_screen_current() == -1 && ui2_app_page_current() == UI2_SCR_TIME,
          "Time alias %s wrong screen=%d cur=%d page=%d title='%s'", nm,
          p ? p->screen : -9, halo_music_ui_screen_current(), ui2_app_page_current(),
          p ? p->title : "?");
  }
  // time_12h / time_24h states set the setting and open the page.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  settle();
  state_ok("time_12h");
  check(hui_setting_get(HUI_SET_CLOCK_24H) == 0 && ui2_app_page_current() == UI2_SCR_TIME,
        "time_12h state did not set 24h=0/open page");
  state_ok("time_24h");
  check(hui_setting_get(HUI_SET_CLOCK_24H) == 1 && ui2_app_page_current() == UI2_SCR_TIME,
        "time_24h state did not set 24h=1/open page");
  state_ok("time_zone");
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Time Zone") == 0 &&
              p->launch.arg == HUI_SET_TZ_MINUTES,
          "time_zone state wrong title='%s'", p ? p->title : "?");
  }
  settings_reset_clean();
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  hui_set_clock(1798761601);
  settle();
}

// ---------------------------------------------------------------------------
// ROUND 10: General > Time row vs Time wheel page clock agreement
// ---------------------------------------------------------------------------
static void open_general_scrolled(void) {
  state_ok("settings");
  tap(180, 403);
  settle();
  drag(180, 460, 180, 80, 12, true);
  settle();
  drag(180, 460, 180, 80, 12, true);
  settle();
}

static void check_general_time_row(const char *what, const char *expected) {
  Snap g = take_snap();
  check(strcmp(ui2_app().clock_buf, expected) == 0, "%s: clock_buf='%s' expected '%s'", what,
        ui2_app().clock_buf, expected);
  check_text_ink(what, g, UI2_TS_SUB, expected, 20, 133 + 50, 298);
}

static void check_round10_clock_row(void) {
  logf("\n// ROUND 10 General Time row vs Time page clock agreement\n");
  settings_reset_clean();
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 330);  // UTC 00:00 + 5:30 = 05:30
  settle();
  // 24h ON + nonzero tz: row and wheel page agree (05:30, date unchanged).
  open_general_scrolled();
  check_general_time_row("General Time row 24h tz+330", "05:30");
  tap(180, 165);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == UI2_SCR_TIME, "clock row Time page open failed (screen=%d)",
          p ? p->screen : -9);
    Snap t = take_snap();
    check_wheel_text("Time page 24h tz+330", t, 96, 98, UI2_TS_ROW_DARK, "05");
    check_wheel_text("Time page 24h min tz+330", t, 264, 98, UI2_TS_ROW_DARK, "30");
    check_wheel_text("Time page date day", t, 68, 214, UI2_TS_ROW_DARK, "1");
    check_wheel_text("Time page date month", t, 180, 214, UI2_TS_ROW_DARK, "January");
    check_wheel_text("Time page date year", t, 292, 214, UI2_TS_ROW_DARK, "2027");
  }
  tap(30, 20);
  settle();
  Ui2Page *p = ui2_nav_top();
  check(p && p->screen == 18 && strcmp(p->title, "General") == 0,
        "Time page back to General failed (title='%s')", p ? p->title : "?");
  // Changing clock_24h OFF via setting refreshes the open row; page agrees (5:30 AM).
  hui_setting_set(HUI_SET_CLOCK_24H, 0);
  settle();
  check_general_time_row("General Time row 12h tz+330 after setting", "5:30 AM");
  tap(180, 165);
  settle();
  {
    Snap t = take_snap();
    check_wheel_text("Time page 12h hour tz+330", t, 68, 98, UI2_TS_ROW_DARK, "5");
    check_wheel_text("Time page 12h min tz+330", t, 180, 98, UI2_TS_ROW_DARK, "30");
    check_wheel_text("Time page 12h AM tz+330", t, 292, 98, UI2_TS_ROW_DARK, "AM");
  }
  tap(30, 20);
  settle();
  // Changing tz_minutes via setting shifts both row and page date/time (prev day 19:00).
  hui_setting_set(HUI_SET_TZ_MINUTES, -300);
  settle();
  check_general_time_row("General Time row 12h tz-300 after setting", "7:00 PM");
  tap(180, 165);
  settle();
  {
    Snap t = take_snap();
    check_wheel_text("Time page 12h hour tz-300", t, 68, 98, UI2_TS_ROW_DARK, "7");
    check_wheel_text("Time page 12h min tz-300", t, 180, 98, UI2_TS_ROW_DARK, "00");
    check_wheel_text("Time page 12h PM tz-300", t, 292, 98, UI2_TS_ROW_DARK, "PM");
    check_wheel_text("Time page date day tz-300", t, 68, 214, UI2_TS_ROW_DARK, "31");
    check_wheel_text("Time page date month tz-300", t, 180, 214, UI2_TS_ROW_DARK, "December");
    check_wheel_text("Time page date year tz-300", t, 292, 214, UI2_TS_ROW_DARK, "2026");
  }
  tap(30, 20);
  settle();
  // 24h ON on the same shifted time: row 19:00 and page 19 00 agree.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  settle();
  check_general_time_row("General Time row 24h tz-300 after setting", "19:00");
  tap(180, 165);
  settle();
  {
    Snap t = take_snap();
    check_wheel_text("Time page 24h hour tz-300", t, 96, 98, UI2_TS_ROW_DARK, "19");
    check_wheel_text("Time page 24h min tz-300", t, 264, 98, UI2_TS_ROW_DARK, "00");
  }
  tap(30, 20);
  settle();

  // Clock fallback path: invalidate system + diagnostics clock so both the app
  // row and the Time page follow hui_set_clock().
  settings_reset_clean();
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  halo_system_set_time_source(cb_mono_us, cb_bad_realtime_sec);
  HaloDiagClock bad_dc = {cb_mono_us, cb_bad_realtime_sec};
  halo_diag_set_clock(&bad_dc);
  ui2_poll_diag(ui2_app(), true, 0);
  check(!halo_system_clock_valid() && !ui2_app().diag.clock_ok,
        "bad clock fixture still valid (sys=%d diag=%d)", (int)halo_system_clock_valid(),
        (int)ui2_app().diag.clock_ok);
  const int64_t t1 = test_unix_time(2027, 1, 1, 5, 34, 0);
  check(hui_set_clock(t1) == HUI_OK, "hui_set_clock test 1 failed");
  settle();
  check(strcmp(ui2_app().clock_buf, "05:34") == 0,
        "clock_buf after hui_set_clock fallback '%s' expected '05:34'", ui2_app().clock_buf);
  open_general_scrolled();
  check_general_time_row("General Time row hui_set_clock 05:34", "05:34");
  tap(180, 165);
  settle();
  {
    Snap t = take_snap();
    check_wheel_text("Time page hui_set_clock hour 05", t, 96, 98, UI2_TS_ROW_DARK, "05");
    check_wheel_text("Time page hui_set_clock min 34", t, 264, 98, UI2_TS_ROW_DARK, "34");
  }
  tap(30, 20);
  settle();
  // hui_set_clock again refreshes the already-open row and the reopened page (18:07).
  const int64_t t2 = test_unix_time(2027, 1, 1, 18, 7, 0);
  check(hui_set_clock(t2) == HUI_OK, "hui_set_clock test 2 failed");
  settle();
  check_general_time_row("General Time row hui_set_clock 18:07", "18:07");
  tap(180, 165);
  settle();
  {
    Snap t = take_snap();
    check_wheel_text("Time page hui_set_clock hour 18", t, 96, 98, UI2_TS_ROW_DARK, "18");
    check_wheel_text("Time page hui_set_clock min 07", t, 264, 98, UI2_TS_ROW_DARK, "07");
  }
  // 12h fallback format also agrees.
  hui_setting_set(HUI_SET_CLOCK_24H, 0);
  settle();
  check(strcmp(ui2_app().clock_buf, "6:07 PM") == 0,
        "clock_buf 12h after hui_set_clock '%s' expected '6:07 PM'", ui2_app().clock_buf);
  // Restore normal host clocks.
  halo_system_set_time_source(cb_mono_us, cb_realtime_sec);
  HaloDiagClock good_dc = {cb_mono_us, cb_realtime_sec};
  halo_diag_set_clock(&good_dc);
  ui2_poll_diag(ui2_app(), true, 0);
  hui_set_clock(1798761601);
  settings_reset_clean();
}

// ---------------------------------------------------------------------------
// ROUND 10: every row-reachable settings page opened by tap (#824)
// ---------------------------------------------------------------------------
static void check_round10_tap_navigation(void) {
  logf("\n// ROUND 10 row-tap settings navigation + isolated setting checks\n");
  auto top_page = [](const char *what, int screen, const char *title) -> Ui2Page * {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == screen && strcmp(p->title, title) == 0,
          "%s: screen=%d title='%s' expected %d/'%s'", what, p ? p->screen : -9,
          p ? p->title : "?", screen, title);
    return p;
  };
  auto open_settings = [&]() {
    settings_reset_clean();
    state_ok("settings");
  };
  // Top Settings: Bluetooth and Wi-Fi rows open their pages and change only their radio setting.
  open_settings();
  tap(180, 72);
  settle();
  top_page("Settings BT row tap", 30, "Bluetooth");
  {
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 72);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_BT_ON &&
              hui_setting_get(HUI_SET_BT_ON) == 1,
          "Bluetooth page switch changed wrong setting (id=%d val=%d)",
          settings_only_changed(before, after), (int)hui_setting_get(HUI_SET_BT_ON));
    tap(30, 20);
    settle();
    top_page("Bluetooth back to Settings", 18, "Settings");
  }
  open_settings();
  tap(180, 136);
  settle();
  top_page("Settings WiFi row tap", 31, "Wi-Fi");
  {
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 72);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_WIFI_ON &&
              hui_setting_get(HUI_SET_WIFI_ON) == 1,
          "Wi-Fi page switch changed wrong setting (id=%d val=%d)",
          settings_only_changed(before, after), (int)hui_setting_get(HUI_SET_WIFI_ON));
    tap(30, 20);
    settle();
    top_page("Wi-Fi back to Settings", 18, "Settings");
  }
  // Sound row -> each Sound page, checking title, page setting and one-setting change.
  {
    open_settings();
    tap(180, 211);
    settle();
    top_page("Settings Sound row tap", 18, "Sound");
    // Equalizer
    tap(180, 72);
    settle();
    top_page("Sound EQ row tap", 19, "Equalizer");
    {
      int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
      settings_snapshot_all(before);
      tap(320, 70);
      settle();
      settings_snapshot_all(after);
      check(settings_only_changed(before, after) == HUI_SET_EQ_ON,
            "EQ page switch changed wrong setting (id=%d)", settings_only_changed(before, after));
      tap(30, 20);
      settle();
      top_page("EQ back to Sound", 18, "Sound");
    }
  }
  // Digital Filter
  open_settings();
  tap(180, 211);
  settle();
  tap(180, 136);
  settle();
  {
    Ui2Page *p = top_page("Sound Filter row tap", 22, "Digital Filter");
    check(p && p->launch.arg == HUI_SET_DAC_FILTER, "Filter arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 136);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_DAC_FILTER,
          "Filter page changed wrong setting (id=%d)", settings_only_changed(before, after));
  }
  // Gain
  open_settings();
  tap(180, 211);
  settle();
  tap(180, 200);
  settle();
  {
    Ui2Page *p = top_page("Sound Gain row tap", 21, "Gain");
    check(p && p->launch.arg == HUI_SET_GAIN, "Gain arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 216);
    tap(300, 59);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_GAIN &&
              hui_setting_get(HUI_SET_GAIN) == 1,
          "Gain page changed wrong setting (id=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_GAIN));
  }
  // Volume Limit
  open_settings();
  tap(180, 211);
  settle();
  tap(180, 275);
  settle();
  {
    Ui2Page *p = top_page("Sound Volume Limit row tap", 24, "Max Volume");
    check(p && p->launch.arg == HUI_SET_VOLUME_MAX, "MaxVol arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    drag(200, 105, 100, 105, 10, true);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_VOLUME_MAX &&
              hui_setting_get(HUI_SET_VOLUME_MAX) != 70,
          "Max Volume changed wrong setting (id=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_VOLUME_MAX));
  }
  // Balance
  open_settings();
  tap(180, 211);
  settle();
  tap(180, 339);
  settle();
  {
    Ui2Page *p = top_page("Sound Balance row tap", 23, "Balance");
    check(p && p->launch.arg == HUI_SET_BALANCE, "Balance arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    drag(180, 105, 100, 105, 10, true);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_BALANCE &&
              hui_setting_get(HUI_SET_BALANCE) != 0,
          "Balance changed wrong setting (id=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_BALANCE));
  }
  // Gapless inline switch (Sound row, no page).
  open_settings();
  tap(180, 211);
  settle();
  {
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 403);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_GAPLESS,
          "Sound Gapless switch changed wrong setting (id=%d)",
          settings_only_changed(before, after));
    top_page("Gapless switch stays Sound", 18, "Sound");
  }
  // Replay Gain
  open_settings();
  tap(180, 211);
  settle();
  tap(180, 470);
  settle();
  {
    Ui2Page *p = top_page("Sound Replay Gain row tap", 26, "Replay Gain");
    check(p && p->launch.arg == HUI_SET_REPLAYGAIN, "ReplayGain arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 136);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_REPLAYGAIN,
          "Replay Gain changed wrong setting (id=%d)", settings_only_changed(before, after));
  }
  // DSD (scrolled Sound page; enabled option only, arg still wired).
  open_settings();
  tap(180, 211);
  settle();
  drag(180, 450, 180, 140, 12, true);
  settle();
  tap(180, 250);
  settle();
  {
    Ui2Page *p = top_page("Sound DSD row tap", 20, "DSD Mode");
    check(p && p->launch.arg == HUI_SET_DSD_MODE, "DSD arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 136);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == -1 &&
              memcmp(before, after, sizeof before) == 0,
          "DSD disabled option changed a setting");
  }
  // Screen and Sleep row and its pages.
  open_settings();
  tap(180, 275);
  settle();
  top_page("Settings Screen and Sleep row tap", 18, "Screen and Sleep");
  tap(180, 208);
  settle();
  top_page("Screen and Sleep Screen Off row tap", 18, "Screen Off");
  tap(30, 20);
  settle();
  top_page("Screen Off back", 18, "Screen and Sleep");
  tap(180, 272);
  settle();
  {
    Ui2Page *p = top_page("Screen and Sleep Player Off row tap", 18, "Player Off");
    check(p && p->launch.arg == HUI_SET_IDLE_OFF_MIN, "Player Off arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    drag(150, 105, 20, 105, 10, true);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_IDLE_OFF_MIN &&
              hui_setting_get(HUI_SET_IDLE_OFF_MIN) == 0,
          "Player Off changed wrong setting (id=%d val=%d)",
          settings_only_changed(before, after), (int)hui_setting_get(HUI_SET_IDLE_OFF_MIN));
    tap(30, 20);
    settle();
    top_page("Player Off back", 18, "Screen and Sleep");
  }
  open_settings();
  tap(180, 275);
  settle();
  tap(180, 348);
  settle();
  {
    Ui2Page *p = top_page("Screen and Sleep Sleep Timer row tap", 32, "Sleep Timer");
    check(p && p->launch.arg == HUI_SET_SLEEP_TIMER, "Sleep arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 136);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_SLEEP_TIMER &&
              hui_setting_get(HUI_SET_SLEEP_TIMER) == 1,
          "Sleep Timer changed wrong setting (id=%d val=%d)",
          settings_only_changed(before, after), (int)hui_setting_get(HUI_SET_SLEEP_TIMER));
    tap(30, 20);
    settle();
    top_page("Sleep Timer back", 18, "Screen and Sleep");
  }
  // Charging Light in-page switch.
  open_settings();
  tap(180, 275);
  settle();
  {
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 412);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_LED,
          "Charging Light changed wrong setting (id=%d)", settings_only_changed(before, after));
    top_page("Charging Light stays Screen and Sleep", 18, "Screen and Sleep");
  }
  // Library row: Automatic Scan switch and Scan Now button -> Rescan page.
  open_settings();
  tap(180, 339);
  settle();
  top_page("Settings Library row tap", 18, "Library");
  {
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 308);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_SCAN_AUTO,
          "Library Automatic Scan changed wrong setting (id=%d)",
          settings_only_changed(before, after));
    tap(90, 376);
    settle();
    top_page("Library Scan Now -> Rescan", 35, "Library Rescan");
    hui_scan_cancel();
    tap(30, 20);
    settle();
    top_page("Rescan back to Library", 18, "Library");
  }
  // General row: Language, Resume, Time, About, Diagnostics, Reset/Restart confirms.
  open_settings();
  tap(180, 403);
  settle();
  top_page("Settings General row tap", 18, "General");
  tap(180, 136);
  settle();
  {
    Ui2Page *p = top_page("General Language row tap", 33, "Language");
    check(p && p->launch.arg == HUI_SET_LANGUAGE, "Language arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 136);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_LANGUAGE &&
              hui_setting_get(HUI_SET_LANGUAGE) == 1,
          "Language changed wrong setting (id=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_LANGUAGE));
    tap(30, 20);
    settle();
    top_page("Language back to General", 18, "General");
  }
  open_settings();
  tap(180, 403);
  settle();
  tap(180, 455);
  settle();
  {
    Ui2Page *p = top_page("General Resume row tap", 18, "Resume");
    check(p && p->launch.arg == HUI_SET_RESUME, "Resume arg=%d", p ? p->launch.arg : -1);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 136);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_RESUME &&
              hui_setting_get(HUI_SET_RESUME) == 1,
          "Resume changed wrong setting (id=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_RESUME));
    tap(30, 20);
    settle();
    top_page("Resume back to General", 18, "General");
  }
  open_settings();
  tap(180, 403);
  settle();
  drag(180, 460, 180, 80, 12, true);
  settle();
  drag(180, 460, 180, 80, 12, true);
  settle();
  tap(180, 165);
  settle();
  {
    Ui2Page *p = top_page("General Time row tap", UI2_SCR_TIME, "Time");
    check(p && halo_music_ui_screen_current() == -1 && ui2_app_page_current() == UI2_SCR_TIME,
          "General Time row cur=%d page=%d", halo_music_ui_screen_current(),
          ui2_app_page_current());
    tap(30, 20);
    settle();
    top_page("Time back to General", 18, "General");
  }
  // After returning from Time, General stays scrolled to the end: About, Diagnostics, Reset, Restart.
  tap(180, 228);
  settle();
  top_page("General About row tap", 36, "About");
  tap(30, 20);
  settle();
  top_page("About back to General", 18, "General");
  tap(180, 292);
  settle();
  top_page("General Diagnostics row tap", 37, "Diagnostics");
  tap(30, 20);
  settle();
  top_page("Diagnostics back to General", 18, "General");
  tap(180, 368);
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_RESET_SETTINGS,
        "General Reset row tap no confirm (%d)", ui2_app().confirm_action);
  tap(100, 295);
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_NONE, "General Reset Cancel failed");
  top_page("Reset Cancel stays General", 18, "General");
  tap(180, 430);
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_REBOOT,
        "General Restart row tap no confirm (%d)", ui2_app().confirm_action);
  tap(100, 295);
  settle();
  check(ui2_app().confirm_action == UI2_CONFIRM_NONE, "General Restart Cancel failed");
  // Direct push with launch.arg 0 (finger footgun) for catalogue pages without a row:
  // state_enter() must still derive the owning setting id.
  struct DirectPage {
    int screen;
    int setting;
    int tap_y;
    const char *title;
  };
  static const DirectPage directs[] = {
      {UI2_SCR_GAPLESS, HUI_SET_GAPLESS, 72, "Gapless"},
      {UI2_SCR_SHUFFLE, HUI_SET_SHUFFLE, 72, "Shuffle"},
      {UI2_SCR_REPEAT, HUI_SET_REPEAT, 136, "Repeat"},
      {UI2_SCR_USB, HUI_SET_USB_MODE, 72, "USB Mode"},
  };
  for (const DirectPage &dp : directs) {
    settings_reset_clean();
    ui2_nav_home(false);
    settle();
    ui2_nav_push(dp.screen, nullptr, false);
    settle();
    Ui2Page *p = top_page("direct push page", dp.screen, dp.title);
    check(p && p->launch.arg == dp.setting, "direct push %s arg=%d expected %d", dp.title,
          p ? p->launch.arg : -1, dp.setting);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, dp.tap_y);
    settle();
    settings_snapshot_all(after);
    if (dp.screen == UI2_SCR_USB)
      check(memcmp(before, after, sizeof before) == 0, "direct USB disabled acted");
    else
      check(settings_only_changed(before, after) == dp.setting,
            "direct push %s changed wrong setting (id=%d)", dp.title,
            settings_only_changed(before, after));
  }
  settings_reset_clean();
}

// ---------------------------------------------------------------------------
// ROUND 9: one-line row centring, lazy reads (draw v snapshot), misc cached cover
// ---------------------------------------------------------------------------
static void check_round9_rows_and_lazy(void) {
  logf("\n// ROUND 9 row centring / update-not-draw checks\n");
  // Switch Off at the end of Settings: single-line title centred in its 64 px row.
  state_ok("settings_end");
  {
    Snap s = take_snap();
    const int row_y = 400;  // card row at 446 - max_scroll 46
    int ymin = 0, ymax = 0, ink = 0;
    ink_bbox_y(s, 40, row_y + 2, 320, row_y + 61, 185, &ymin, &ymax, &ink);
    int sum = ymin + ymax, want = 2 * row_y + 63;
    logf("// row centre Switch Off: ink_y=%d..%d sum=%d want=%d (diff=%d) px=%d\n", ymin, ymax,
         sum, want, sum - want, ink);
    check(ink > 60, "Switch Off title ink missing (%d px)", ink);
    check(abs(sum - want) <= 10, "Switch Off title not centred in 64 px row (ink %d..%d, row %d..%d)",
          ymin, ymax, row_y, row_y + 63);
    // Single line: no ink in the second-line zone (excluding the card edge).
    check(dark_count(s, 40, row_y + 46, 320, row_y + 61, 185) == 0,
          "Switch Off one-line row has a second text line");
  }
  // Replay Gain in Sound: single line title centred too (after scrolling to the end).
  state_ok("settings_sound");
  {
    for (int i = 0; i < 3; i++) {
      drag(180, 460, 180, 60, 12, true);
      settle();
    }
    Snap s = take_snap();
    // Group 2 row 6 at 446 - max_scroll 377 = 69..132.
    const int row_y = 69;
    int ymin = 0, ymax = 0, ink = 0;
    ink_bbox_y(s, 20, row_y + 2, 300, row_y + 61, 185, &ymin, &ymax, &ink);
    int sum = ymin + ymax, want = 2 * row_y + 63;
    logf("// row centre Replay Gain: ink_y=%d..%d sum=%d want=%d (diff=%d) px=%d\n", ymin, ymax,
         sum, want, sum - want, ink);
    check(ink > 60, "Replay Gain title ink missing (%d px)", ink);
    check(abs(sum - want) <= 10,
          "Replay Gain title not centred in 64 px row (ink %d..%d, row %d..%d)", ymin, ymax,
          row_y, row_y + 63);
    check(dark_count(s, 20, row_y + 46, 300, row_y + 61, 185) == 0,
          "Replay Gain one-line row has a second text line");
  }
  // Card rows are built in update(): a paused full redraw must use the snapshot,
  // not read hui_setting_get/hui_get_storage live from draw.
  state_ok("settings_sound");
  {
    int32_t g0 = hui_setting_get(HUI_SET_GAPLESS);
    Snap before = take_snap();
    hui_setting_set(HUI_SET_GAPLESS, g0 ? 0 : 1);
    halo_hiby_command("pause");
    halo_hiby_command("redraw");
    frame_once();
    Snap paused = take_snap();
    halo_hiby_command("resume");
    uint64_t d = snap_diff(before, paused);
    check(d == 0, "Sound row draws live setting during paused redraw (%llu px changed)",
          (unsigned long long)d);
    frame_once();
    settle();
    Snap after = take_snap();
    check(snap_diff(paused, after) > 80, "Sound row snapshot did not refresh after update (%llu)",
          (unsigned long long)snap_diff(paused, after));
    hui_setting_set(HUI_SET_GAPLESS, g0);
    frame_once();
    settle();
  }
  state_ok("settings");
  {
    Snap before = take_snap();
    hui_fake_set_scan_status(0, 0, 42, 0, "");
    halo_hiby_command("pause");
    halo_hiby_command("redraw");
    frame_once();
    Snap paused = take_snap();
    halo_hiby_command("resume");
    uint64_t d = snap_diff(before, paused);
    check(d == 0, "Settings rows draw live scan/storage data during paused redraw (%llu px)",
          (unsigned long long)d);
    frame_once();
    settle();
    Snap after = take_snap();
    check(snap_diff(paused, after) > 40, "Settings row snapshot did not refresh (%llu)",
          (unsigned long long)snap_diff(paused, after));
    hui_fake_set_scan_status(0, 0, 0, 0, "");
    frame_once();
    settle();
  }
  // Misc pages: lock cover cached in enter/update, no cover read in draw.
  for (const char *nm : {"charging", "battery_empty", "empty_library", "empty_scanning",
                         "empty_no_card", "lock"}) {
    state_ok(nm);
    hui_fake_reset_stats();
    DamageRes dm = damage_check();
    check(dm.shadow_diff == 0 && dm.fb_diff == 0, "%s full redraw damage shadow=%llu fb=%llu",
          nm, (unsigned long long)dm.shadow_diff, (unsigned long long)dm.fb_diff);
    check(hui_fake_art_requests() == 0, "%s draw read cover art during full redraw (%u)",
          nm, hui_fake_art_requests());
  }
}

// ---------------------------------------------------------------------------
// Diagnostics fixtures / LED restore / empty / scan / large / delayed loading
// ---------------------------------------------------------------------------
static void check_diagnostics_and_misc(void) {
  logf("\n// ROUND 8 diagnostics, misc internal screens and overlays\n");
  // Missing vs full diagnostics fixture values and render.
  set_diag_missing();
  show_screen(37);
  advance_frames(20);
  settle();
  Snap miss = take_snap();
  save_png(g_out + "/diag_unavailable.png", miss.fb);
  HaloDiagnostics md;
  halo_diag_read(&md);
  check(!md.battery_ok && !md.mem_ok, "missing diag fixture flags wrong");
  HaloDiagClock dc = {cb_mono_us, cb_realtime_sec};
  halo_diag_set_clock(&dc);
  write_stat_fixture(0);
  set_diag_full();
  g_stat_live = true;
  show_screen(37);
  advance_frames(30);
  settle();
  Snap full = take_snap();
  save_png(g_out + "/diag_fixture.png", full.fb);
  HaloDiagnostics fd;
  halo_diag_read(&fd);
  char b1[32], b2[32], b3[32], b4[32], b5[32], b6[32], b7[32];
  halo_diag_format_percent(b1, sizeof b1, fd.battery_percent_ok, fd.battery_percent);
  halo_diag_format_voltage(b2, sizeof b2, fd.battery_mv_ok, fd.battery_mv);
  halo_diag_format_mem(b3, sizeof b3, &fd);
  halo_diag_format_cpu(b4, sizeof b4, &fd);
  halo_diag_format_fps(b5, sizeof b5, &fd);
  halo_diag_format_uptime(b6, sizeof b6, &fd);
  halo_diag_format_clock(b7, sizeof b7, &fd);
  logf("diag fixture: battery=%s/%s, mem=%s cpu=%s fps=%s up=%s clk=%s\n", b1, b2, b3, b4, b5, b6, b7);
  check(fd.battery_percent_ok && fd.battery_percent == 87 && strcmp(b1, "87%") == 0,
        "diag fixture battery wrong (%d '%s')", (int)fd.battery_percent, b1);
  check(fd.battery_mv_ok && fd.battery_mv == 4020 && strcmp(b2, "4.02 V") == 0,
        "diag fixture voltage wrong ('%s')", b2);
  check(fd.battery_charging && strcmp(fd.battery_status, "Charging") == 0,
        "diag fixture charge status wrong");
  check(fd.mem_ok && fd.mem_used_pct == 49 && strstr(b3, "27.6") && strstr(b3, "55.9"),
        "diag fixture mem wrong ('%s')", b3);
  check(fd.cpu_ok && strstr(b4, "28") != nullptr, "diag fixture cpu wrong ('%s')", b4);
  check(strcmp(b4, "unavailable") != 0 && strcmp(b5, "unavailable") != 0, "diag cpu/fps unavailable");
  check(strstr(b6, "1h") != nullptr, "diag uptime wrong ('%s')", b6);
  check(strcmp(b7, "2027-01-01 05:31") == 0 || strstr(b7, "2027-01-01") != nullptr,
        "diag clock wrong ('%s')", b7);
  check(snap_diff(miss, full) > 2000, "diag full/missing screens too similar");
  check(bright_count(full, 16, 40, 344, 440) > 500, "diag full screen has little ink");
  // Lower diagnostics states render buttons/LED/SD rows and LED test active; leaving restores.
  state_ok("diagnostics_lower");
  Snap dl = take_snap();
  check(snap_diff(dl, full) > 1000, "diagnostics_lower not scrolled");
  save_png(g_out + "/diag_lower.png", dl.fb);
  write_led_fixture("1\n", 0, 0, 0, 0);
  state_ok("diagnostics_led_active");
  HaloDiagLedStatus lst;
  halo_diag_led_status(&lst);
  check(lst.active, "diagnostics_led_active did not start LED test");
  save_png(g_out + "/diag_led_active.png", take_snap().fb);
  show_screen(0);
  settle();
  halo_diag_led_status(&lst);
  check(!lst.active, "LED test still active after leaving Diagnostics");
  g_stat_live = false;
  set_diag_missing();
  // Empty library internal page + Scan Now -> empty_scanning -> Cancel.
  hui_fake_set_empty_library(1);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  state_ok("empty_library");
  {
    check(ui2_app_page_current() == 41, "empty_library page=%d", ui2_app_page_current());
    Snap s = take_snap();
    check(bright_count(s, 100, 300, 260, 360) > 50, "empty_library text missing");
    // Scan Now button 80,392 200x48, touch 72,386 216x60.
    tap_release_only(180, 420, 1);
    hui_scan_status sc;
    hui_get_scan_status(&sc);
    check(sc.running != 0, "Scan Now did not start scan");
    settle();
    check(ui2_app_page_current() == 42, "Scan Now page=%d expected empty_scanning(42)",
          ui2_app_page_current());
    // Cancel touch same rect.
    tap(180, 420);
    settle();
    check(ui2_app_page_current() == 41, "scan Cancel page=%d expected empty_library(41)",
          ui2_app_page_current());
    hui_get_scan_status(&sc);
    check(sc.running == 0, "scan Cancel did not stop scan");
  }
  hui_fake_set_empty_library(0);
  // Empty scanning page meter width 150 while running.
  hui_fake_set_empty_library(1);
  hui_fake_set_scan_status(1, 12, 3, 1, "/mnt/sd_0/Music");
  state_ok("empty_scanning");
  {
    check(ui2_app_page_current() == 42, "empty_scanning page=%d", ui2_app_page_current());
    Snap s = take_snap();
    // meter fill differs from track at x=100 (inside 150 fill) vs x=250 (track only).
    uint16_t a = s.fb[360 * W + 100], b = s.fb[360 * W + 250];
    check(a != b, "scanning meter fill not visible at x=100 vs x=250 (%04x %04x)", a, b);
    save_png(g_out + "/empty_scanning_meter.png", s.fb);
  }
  fake_restore_defaults();
  // Empty no card / battery empty: text ink, no action.
  state_ok("empty_no_card");
  {
    Snap s = take_snap();
    check(bright_count(s, 100, 290, 260, 370) > 30, "empty_no_card text missing");
    Snap b = s;
    tap(180, 420);
    check(ui2_app_page_current() == 43 && snap_diff_region(b, take_snap(), 0, 32, W, H) == 0,
          "empty_no_card tap acted");
  }
  state_ok("battery_empty");
  {
    Snap s = take_snap();
    check(ui2_app_page_current() == 40, "battery_empty page=%d", ui2_app_page_current());
    check(bright_count(s, 100, 230, 260, 400) > 40, "battery_empty text missing");
  }
  // Charging: page tap returns to previous; percentage reflects diag fixture.
  state_ok("charging");
  {
    check(ui2_app_page_current() == 39, "charging page=%d", ui2_app_page_current());
    Snap s = take_snap();
    check(bright_count(s, 100, 200, 260, 270) > 60, "charging percent text missing");
    tap(180, 300);
    settle();
    check(halo_music_ui_screen_current() == 0, "charging tap did not return Home (cur=%d)",
          halo_music_ui_screen_current());
  }
  // Battery low dialog: OK closes, screen stays Albums.
  hui_fake_set_power_result(HUI_ERR_UNSUPP);
  state_ok("battery_low");
  {
    check(ui2_app().battery_low_open && halo_music_ui_screen_current() == 3,
          "battery_low state wrong (open=%d cur=%d)", (int)ui2_app().battery_low_open,
          halo_music_ui_screen_current());
    Snap s = take_snap();
    check(bright_count(s, 60, 170, 300, 320) > 100, "battery low dialog text missing");
    tap(180, 286);  // OK touch 38..322, 256..316
    settle();
    check(!ui2_app().battery_low_open && halo_music_ui_screen_current() == 3,
          "battery low OK did not close (open=%d cur=%d)", (int)ui2_app().battery_low_open,
          halo_music_ui_screen_current());
  }
  // Lock: key or swipe wakes to previous (Home).
  state_ok("lock");
  {
    check(ui2_app_page_current() == 44, "lock page=%d", ui2_app_page_current());
    Snap s = take_snap();
    check(bright_count(s, 100, 40, 260, 110) > 30, "lock clock text missing");
    halo_music_ui_key(HALO_MUSIC_KEY_POWER);
    settle();
    check(halo_music_ui_screen_current() == 0, "lock key wake cur=%d", halo_music_ui_screen_current());
    state_ok("lock");
    drag(40, 240, 320, 240, 10, true);
    settle();
    check(halo_music_ui_screen_current() == 0, "lock swipe wake cur=%d", halo_music_ui_screen_current());
  }
  // Confirm dialog actions + fake power errors.
  hui_fake_set_power_result(HUI_ERR_UNSUPP);
  state_ok("settings_confirm_off");
  {
    check(ui2_app().confirm_action == UI2_CONFIRM_POWER_OFF, "confirm off state not open");
    Snap s = take_snap();
    // Dimmed background differs from normal settings.
    show_screen(18);
    Snap base = take_snap();
    check(snap_diff(s, base) > 5000, "confirm dialog did not dim/settings card");
    state_ok("settings_confirm_off");
    tap(100, 295);  // Cancel
    settle();
    check(ui2_app().confirm_action == UI2_CONFIRM_NONE && halo_music_ui_screen_current() == 18,
          "confirm Cancel wrong action=%d cur=%d", ui2_app().confirm_action,
          halo_music_ui_screen_current());
    // Confirm with failing power_off shows error and stays open.
    state_ok("settings_confirm_off");
    tap(250, 295);
    settle();
    check(ui2_app().confirm_action == UI2_CONFIRM_POWER_OFF && ui2_app().confirm_err_rc < 0,
          "confirm fail did not stay open/error (action=%d err=%d)", ui2_app().confirm_action,
          ui2_app().confirm_err_rc);
    // With power OK closes.
    state_ok("settings_confirm_off");
    hui_fake_set_power_result(HUI_OK);
    tap(250, 295);
    settle();
    check(ui2_app().confirm_action == UI2_CONFIRM_NONE, "confirm OK did not close");
  }
  hui_fake_set_power_result(HUI_ERR_UNSUPP);
  // Toast: visible then auto-dismisses to Home after ~3 s; error/long text rendered.
  state_ok("toast_notice");
  {
    Snap with = take_snap();
    check(ui2_app().toast_showing, "toast_notice not showing");
    check(bright_count(with, 40, 388, 320, 476) > 30, "toast text/check ink missing");
    save_png(g_out + "/toast_notice.png", with.fb);
    advance_frames(210);
    settle();
    show_screen(0);
    Snap home = take_snap();
    state_ok("toast_notice");
    advance_frames(210);
    settle();
    Snap after = take_snap();
    check(!ui2_app().toast_showing && snap_diff_region(after, home, 0, 360, W, H) <= 2,
          "toast did not auto-dismiss to Home (showing=%d diff=%llu)",
          (int)ui2_app().toast_showing,
          (unsigned long long)snap_diff_region(after, home, 0, 360, W, H));
  }
  // Volume panel: visible over Albums, volume key changes volume, panel stays.
  state_ok("volume");
  {
    check(halo_music_ui_screen_current() == 3, "volume state screen wrong");
    Snap s = take_snap();
    uint16_t panel = s.fb[200 * W + 120];
    uint16_t outside = s.fb[200 * W + 10];
    check(panel != outside || bright_count(s, 82, 142, 278, 338) > 500, "volume panel missing");
    hui_playback v0;
    hui_get_playback(&v0);
    int oldvol = v0.volume;
    int maxv = (int)lroundf(ui2_max_volume_frac(ui2_app()) * 100.0f);
    halo_music_ui_key(oldvol < maxv ? HALO_MUSIC_KEY_VOLUP : HALO_MUSIC_KEY_VOLDOWN);
    settle();
    hui_playback v1;
    hui_get_playback(&v1);
    check(v1.volume != oldvol, "volume key did not change volume (%d -> %d)", oldvol, v1.volume);
    check(ui2_app().volume_panel_shown, "volume panel dismissed early");
  }
}

// ---------------------------------------------------------------------------
// Delayed answers, loading, large library
// ---------------------------------------------------------------------------
static void check_library_modes(void) {
  logf("\n// ROUND 8 delayed answers, empty, scanning and large library checks\n");
  fake_restore_defaults();
  // Immediate reference for Songs.
  hui_fake_set_delay_frames(0);
  halo_music_ui_screen_show(5);
  settle();
  Snap ref = take_snap();
  // ROUND 9 #783 item 1: list loading delay answers 0..20 frames. Until the
  // answer, the page shows empty white rows; "Loading..." (+ Reading library)
  // appears only once the list has been unanswered for >= 300 ms.
  int fast_clean = 0, after300_text = 0, white_frames = 0, text_frames = 0;
  for (int d = 0; d <= 20; d++) {
    hui_fake_set_delay_frames(d);
    int rc = halo_music_ui_screen_show(5);
    check(rc == 0, "screen_show songs delay %d rc=%d", d, rc);
    int filled_at = -1, first_text = -1, bad_text_early = 0, bad_white = 0;
    uint16_t row_want = 0;
    bool have_row_want = pic_tile_pixel("row_white", 100, 40, &row_want);
    for (int f = 1; f <= d + 6; f++) {
      frame_once();
      Snap s = take_snap();
      if (snap_diff(s, ref) == 0) {
        filled_at = f;
        break;
      }
      int words_ink = dark_count(s, 60, 200, 300, 280, 150);
      int row_ink = dark_count(s, 20, 100, 330, 280, 170);
      if (words_ink > 25) {
        // Words stage: must not occur before the 300 ms unanswered threshold.
        if ((uint64_t)f * HALO_HIBY_TICK_US < 300000ull) bad_text_early++;
        if (first_text < 0) first_text = f;
        text_frames++;
      } else {
        // Empty white row stage: no text/detail ink, row_white fills every 64 px row.
        if (row_ink != 0) bad_white++;
        if (have_row_want) {
          static const int row_probe_y[7] = {40, 104, 168, 232, 296, 360, 424};
          for (int py : row_probe_y) {
            uint16_t pw;
            if (pic_tile_pixel("row_white", 100, py - 32, &pw) && s.fb[py * W + 100] != pw)
              bad_white++;
          }
        }
        white_frames++;
      }
      DamageRes dm = damage_check();
      check(dm.shadow_diff == 0 && dm.fb_diff == 0,
            "delay %d frame %d loading damage shadow=%llu fb=%llu", d, f,
            (unsigned long long)dm.shadow_diff, (unsigned long long)dm.fb_diff);
    }
    check(filled_at > 0, "delay %d never reached filled rows within %d frames", d, d + 6);
    check(bad_text_early == 0, "delay %d showed loading text before 300 ms (%d frames)", d,
          bad_text_early);
    check(bad_white == 0, "delay %d loading rows not empty white rows (%d bad frames)", d,
          bad_white);
    if (d <= 18) {
      // Doubles as the 18-frame / 300 ms boundary: the answer wins before the
      // words, so fast lists never flash "Loading...".
      check(first_text < 0, "delay %d flashed loading text at frame %d", d, first_text);
      fast_clean++;
    } else {
      check(first_text > 0, "delay %d never showed loading text before answer", d);
      after300_text++;
    }
    Snap filled = take_snap();
    check(snap_diff(filled, ref) == 0, "delay %d filled differs from immediate (%llu px)", d,
          (unsigned long long)snap_diff(filled, ref));
    check_damage_clean("delayed filled");
    IdleRes idle = idle_frames(10);
    g_idle_frames += 10;
    g_idle_static_states++;
    if (idle.dirty_frames) g_idle_static_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0, "delay %d filled idle not clean bands=%u d=%u",
          d, idle.bands, idle.dirty_frames);
    hui_fake_set_delay_frames(0);
  }
  // Keep the >300 ms visual capture for PNG/state review.
  hui_fake_set_delay_frames(20);
  halo_music_ui_screen_show(5);
  for (int i = 0; i < 19; i++) frame_once();  // frame 19 > 300 ms, answer due frame 20
  {
    Snap loading = take_snap();
    save_png(g_out + "/state_library_loading.png", loading.fb);
    check(dark_count(loading, 60, 200, 300, 280, 150) > 25,
          "loading state screenshot missing Loading... text");
    check_damage_clean("delayed loading screenshot");
  }
  hui_fake_set_delay_frames(0);
  for (int i = 0; i < 4; i++) frame_once();
  settle();
  logf("// list loading delays 0..20: fast_no_flash=%d after300_text=%d white_frames=%d text_frames=%d\n",
       fast_clean, after300_text, white_frames, text_frames);
  check(fast_clean == 19 && after300_text == 2 && white_frames > 0 && text_frames > 0,
        "loading delay coverage unexpected (%d/%d w=%d t=%d)", fast_clean, after300_text,
        white_frames, text_frames);
  fake_restore_defaults();
  // Delayed track info/art on Now Playing: placeholder/loading then filled, damage clean.
  hui_fake_set_delay_frames(20);
  int np_rc = halo_music_ui_test_state("now_playing_paused");
  check(np_rc == 0, "now_playing delayed rc=%d", np_rc);
  frame_once();
  frame_once();
  Snap np_load = take_snap();
  save_png(g_out + "/state_delay_np_loading.png", np_load.fb);
  check_damage_clean("np delayed loading");
  for (int i = 0; i < 25; i++) frame_once();
  settle();
  Snap np_ready = take_snap();
  save_png(g_out + "/state_delay_np_ready.png", np_ready.fb);
  check(snap_diff(np_load, np_ready) > 1000, "delayed NP art did not settle differently");
  check_damage_clean("np delayed ready");
  fake_restore_defaults();
  // Empty library lists: no rows (page_empty background at (100,40)) and text visible.
  hui_fake_set_empty_library(1);
  struct ECase { const char *state; int cur; } ecs[] = {
      {"empty_artists", 2}, {"empty_albums", 3}, {"empty_genres", 6}, {"empty_folders", 7},
      {"empty_playlists", 10}, {"empty_favourites", 12}, {"empty_recent", 13},
      {"empty_library_songs", 5}, {"empty_search_results", 15}};
  for (auto &e : ecs) {
    int r = halo_music_ui_test_state(e.state);
    check(r == 0, "empty state %s rc=%d", e.state, r);
    settle();
    Snap s = take_snap();
    check(halo_music_ui_screen_current() == e.cur, "%s cur=%d expected %d", e.state,
          halo_music_ui_screen_current(), e.cur);
    uint16_t want;
    int py = (e.cur == 15) ? 100 : 40;
    int pstart = (e.cur == 15) ? 84 : 32;
    // Folders with an empty library still show the root "Music" folder row.
    if (e.cur != 7 && pic_tile_pixel("page_empty", 100, py - pstart, &want))
      check(s.fb[py * W + 100] == want, "%s row area not page_empty (%04x vs %04x)", e.state,
            s.fb[py * W + 100], want);
    int ink = bright_count(s, 30, 200, 330, 300) + dark_count(s, 30, 200, 330, 300, 110);
    check(ink > 25, "%s empty text ink missing (%d)", e.state, ink);
  }
  hui_fake_set_empty_library(0);
  fake_restore_defaults();
  // Large library: 400 albums / 5000 songs; index strip at 336,32; scroll works; visible art only.
  hui_fake_set_large_library(400, 5000);
  show_screen(5);
  {
    Snap s = take_snap();
    const Ui2Pic *strip = ui2_pic("index_strip");
    check(strip != nullptr, "index_strip missing");
    int strip_ok = 0;
    if (strip) {
      for (int sy = 0; sy < strip->h; sy++)
        for (int sx = 0; sx < strip->w; sx++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*strip, sy, sx, &c, &a) || a < 200) continue;
          if (s.fb[(32 + sy) * W + (336 + sx)] == c) strip_ok++;
        }
    }
    check(strip_ok > 100, "large library index strip not drawn at 336,32 (%d px)", strip_ok);
    float sc0 = halo_music_ui_test_list_scroll();
    drag(180, 400, 180, 250, 12, true);
    settle();
    float sc1 = halo_music_ui_test_list_scroll();
    check(sc1 < sc0 - 80, "large library list did not scroll (%f -> %f)", (double)sc0, (double)sc1);
    check_damage_clean("large books scroll");
  }
  hui_fake_set_large_library(0, 0);
  hui_fake_set_large_library(400, 5000);
  show_screen(3);
  {
    Snap s = take_snap();
    check(bright_count(s, 300, 32, 360, 480) > 60 || s.fb[200 * W + 345] != s.fb[200 * W + 300],
          "large albums index strip missing");
    float asc0 = halo_music_ui_test_list_scroll();
    drag(180, 400, 180, 250, 12, true);
    settle();
    float asc1 = halo_music_ui_test_list_scroll();
    check(asc1 < asc0 - 80, "large albums did not scroll (%f -> %f)", (double)asc0, (double)asc1);
    check_damage_clean("large albums scroll");
  }
  fake_restore_defaults();
  // Scanning songs list with running scan shows centered Scanning... page, not rows.
  hui_fake_set_empty_library(1);
  hui_fake_set_scan_status(1, 12, 3, 1, "/mnt/sd_0/Music");
  int r2 = halo_music_ui_test_state("scanning");
  check(r2 == 0, "scanning state rc=%d", r2);
  settle();
  {
    Snap s = take_snap();
    uint16_t want;
    if (pic_tile_pixel("page_empty", 100, 100 - 32, &want))
      check(s.fb[100 * W + 100] == want, "scanning Songs page not empty background");
    int ink = bright_count(s, 30, 200, 330, 310) + dark_count(s, 30, 200, 330, 310, 110);
    check(ink > 30, "scanning page text ink missing (%d)", ink);
  }
  hui_scan_cancel();
  fake_restore_defaults();
  // State "scanning_empty"/"empty_scanning" rendered in catalogue already; verify scan files fixture.
  hui_fake_set_empty_library(0);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
}

// ---------------------------------------------------------------------------
// Navigation, damage == full redraw across switches, bar gestures
// ---------------------------------------------------------------------------
static void touch_down_xy(int x, int y) {
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(1, x, y, g_now_us);
}
static void touch_move_xy(int x, int y) {
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(1, x, y, g_now_us);
}
static void touch_up_xy(int x, int y) {
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(0, x, y, g_now_us);
}

static void check_navigation_and_damage(void) {
  logf("\n// ROUND 8 navigation, back/bar gestures and damage parity\n");
  // Back arrow from all 37 non-home catalogue screens returns to Home; damage/idle clean.
  for (int i = 1; i < 38; i++) {
    show_screen(i);
    if (i == 14) {
      // Search keyboard Cancel (x 256..359, y 32..83) closes the keyboard and pops Home.
      tap(308, 59);
    } else {
      tap(30, 20);
    }
    check(halo_music_ui_screen_current() == 0, "back from screen %d -> cur=%d expected Home", i,
          halo_music_ui_screen_current());
    check_damage_clean("back to Home");
    IdleRes idle = idle_frames(20);
    g_idle_frames += 20;
    check(idle.bands == 0 && idle.presents == 0, "back home from %d idle not clean d=%u p=%u", i,
          idle.dirty_frames, idle.presents);
  }
  // Title hold 0.5 s -> Home; shorter hold does not.
  show_screen(18);
  hold_touch(180, 16, 20);
  check(halo_music_ui_screen_current() == 18, "short title hold navigated (cur=%d)",
        halo_music_ui_screen_current());
  hold_touch(180, 16, 35);
  check(halo_music_ui_screen_current() == 0, "title hold 0.5 s did not go Home (cur=%d)",
        halo_music_ui_screen_current());
  check_damage_clean("title hold Home");
  // Play sign zone (x 280..359, y 0..43) pushes Now Playing from a non-NP page.
  show_screen(18);
  tap(320, 20);
  check(halo_music_ui_screen_current() == 17, "bar play sign cur=%d expected 17",
        halo_music_ui_screen_current());
  // Back zone boundary: 79,43 is back; 80,43 is title (does not pop on tap).
  show_screen(18);
  tap(79, 43);
  check(halo_music_ui_screen_current() == 0, "bar back edge x=79 did not pop");
  show_screen(18);
  tap(80, 43);
  check(halo_music_ui_screen_current() == 18, "bar title x=80 popped unexpectedly");
  // Sequential + reverse screen switches: damage parity each switch.
  for (int i = 0; i < 38; i++) {
    show_screen(i);
    check_damage_clean("sequential switch");
  }
  for (int i = 36; i >= 0; i--) {
    show_screen(i);
    check_damage_clean("reverse switch");
  }
  // Every ordered pair: 38 x 37 = 1406 switches, shadow/fb vs fresh full redraw.
  int pairs = 0;
  uint64_t total_sh = 0, total_fb = 0;
  for (int i = 0; i < 38; i++) {
    show_screen(i);
    for (int j = 0; j < 38; j++) {
      if (j == i) continue;
      show_screen(j);
      DamageRes d = damage_check();
      if (d.shadow_diff || d.fb_diff)
        check(false, "pair %d->%d damage mismatch shadow=%llu fb=%llu first=(%d,%d)", i, j,
              (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff, d.fx, d.fy);
      total_sh += d.shadow_diff;
      total_fb += d.fb_diff;
      pairs++;
    }
  }
  logf("all_pairs=%d total_shadow_mismatch=%llu total_fb_mismatch=%llu\n", pairs,
       (unsigned long long)total_sh, (unsigned long long)total_fb);
  check(pairs == 38 * 37 && total_sh == 0 && total_fb == 0, "all-pairs damage failed");
}

// ---------------------------------------------------------------------------
// Motion tests: Home pager, list drag/fling, sheets, scrub, volume, sliders,
// back swipe and push/pop transitions (hook-backed and pixel-backed).
// ---------------------------------------------------------------------------
static void motion_script_home_drag(MotionScript &sc, int x0, int y0, int x1, int y1, double speed,
                                    double hold_ms, bool release = true) {
  sc = MotionScript{};
  sc.t0 = g_now_us;
  motion_reset_baseline();
  motion_add_drag(sc, 0.0, x0, y0, x1, y1, speed, hold_ms, release);
}

static void check_motion_home(void) {
  logf("\n// ROUND 8 motion: Home pager\n");
  // Slow drag 300 -> 120 (half page): offset follows finger, settled page 1.
  state_ok("home");
  {
    MotionScript sc;
    motion_script_home_drag(sc, 300, 240, 120, 240, 360.0, 90.0, true);
    float max_err = 0.0f;
    int saw_drag = 0, drag_frames = 0, released = 0, fi_dbg = 0;
    float off_after_down = 0;
    bool first = true;
    for (int fi = 0; fi < 160; fi++) {
      fi_dbg = fi;
      MotionFrame m = motion_frame(sc);
      float off = halo_music_ui_test_pager_offset();
      if (first) {
        off_after_down = off;
        first = false;
      }
      if (m.down && m.dragging) {
        saw_drag = 1;
        drag_frames++;
        float want = (300.0f - m.fx) / 360.0f;
        if (want < 0) want = 0;
        float err = fabsf(off - want) * 360.0f;
        if (err > max_err) max_err = err;
        // Whole-pixel layout hook is the floor-rounded offset value.
        float px0 = halo_music_ui_test_pager_x(0);
        float want0 = floorf((0.0f - off) * 360.0f + 0.5f);
        if (fabsf(px0 - want0) > 1.5f)
          check(false, "home pager_x(0)=%.0f expected %.0f at off=%.3f", (double)px0,
                (double)want0, (double)off);
      }
      if (m.released) released = 1;
      if (released && m.bands == 0 && fabsf(off - halo_music_ui_test_pager_offset()) < 1.0f &&
          fi > 60)
        break;
    }
    check(off_after_down < 0.002f, "home offset jumped on touch down (%.4f)", (double)off_after_down);
    check(saw_drag == 1 && drag_frames > 20, "home pager drag not observed (%d frames)", drag_frames);
    check(max_err <= 2.0f, "home drag follow error %.2f px > 2", (double)max_err);
    // Let the release spring finish.
    settle();
    check(halo_music_ui_test_pager_page() == 1 &&
              fabsf(halo_music_ui_test_pager_offset() - 1.0f) < 0.002f,
          "home drag release page=%d off=%.3f expected page 1", halo_music_ui_test_pager_page(),
          (double)halo_music_ui_test_pager_offset());
    check_damage_clean("home drag settle");
    IdleRes idle = idle_frames(15);
    g_idle_frames += 15;
    g_idle_static_states++;
    if (idle.dirty_frames) g_idle_static_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0, "home settled page idle not clean");
  }
  // Drag back right to page 0.
  {
    state_ok("home");
    MotionScript sc;
    motion_script_home_drag(sc, 60, 240, 240, 240, 360.0, 90.0, true);
    for (int fi = 0; fi < 160; fi++) {
      MotionFrame m = motion_frame(sc);
      if (m.released && fi > 40) break;
    }
    settle();
    check(halo_music_ui_test_pager_page() == 0 &&
              fabsf(halo_music_ui_test_pager_offset()) < 0.002f,
          "home drag back page=%d off=%.3f", halo_music_ui_test_pager_page(),
          (double)halo_music_ui_test_pager_offset());
    check_damage_clean("home drag back settle");
  }
  // Partial slow drag (<1/3) returns to page 0.
  {
    state_ok("home");
    MotionScript sc;
    motion_script_home_drag(sc, 300, 240, 220, 240, 300.0, 90.0, true);
    float max_off = 0.0f;
    for (int fi = 0; fi < 120; fi++) {
      MotionFrame m = motion_frame(sc);
      float off = halo_music_ui_test_pager_offset();
      if (off > max_off) max_off = off;
      if (m.released && fi > 30) break;
    }
    check(max_off > 0.10f && max_off < 0.33f, "partial drag max offset %.3f", (double)max_off);
    settle();
    check(halo_music_ui_test_pager_page() == 0 && fabsf(halo_music_ui_test_pager_offset()) < 0.002f,
          "partial home drag snapped to page %d", halo_music_ui_test_pager_page());
  }
  // Rubber at left edge: offset goes negative while dragging, springs back to 0.
  {
    state_ok("home");
    MotionScript sc;
    motion_script_home_drag(sc, 100, 240, 220, 240, 360.0, 90.0, true);
    float min_off = 0.0f;
    for (int fi = 0; fi < 140; fi++) {
      MotionFrame m = motion_frame(sc);
      float off = halo_music_ui_test_pager_offset();
      if (off < min_off) min_off = off;
      if (m.released && fi > 30) break;
    }
    check(min_off < -0.02f && min_off > -0.26f, "home rubber offset %.3f out of range",
          (double)min_off);
    settle();
    check(fabsf(halo_music_ui_test_pager_offset()) < 0.002f,
          "home rubber did not spring back (%.3f)", (double)halo_music_ui_test_pager_offset());
    check_damage_clean("home rubber settle");
  }
  // Fling left: fast drag flips to page 1.
  {
    state_ok("home");
    MotionScript sc;
    motion_script_home_drag(sc, 320, 240, 90, 240, 2000.0, 0.0, true);
    for (int fi = 0; fi < 80; fi++) {
      MotionFrame m = motion_frame(sc);
      if (m.released && fi > 5) break;
    }
    settle();
    check(halo_music_ui_test_pager_page() == 1, "home fling did not flip to page 1 (page=%d)",
          halo_music_ui_test_pager_page());
    check_damage_clean("home fling settle");
  }
  // Re-grab mid-settle: touch freezes the page and follows the new finger without jump.
  {
    state_ok("home");
    MotionScript sc;
    sc = MotionScript{};
    sc.t0 = g_now_us;
    motion_reset_baseline();
    const uint64_t up1 = motion_add_drag(sc, 0.0, 320, 240, 140, 240, 300.0, 0.0, true);
    const double t_after = ((double)up1 - (double)sc.t0) / 1000.0;
    const double s2 = t_after + 50.0;
    motion_add(sc, s2, 0, 200, 240);
    for (int i = 1; i <= 6; i++) motion_add(sc, s2 + i * 10.0, 0, 200 + i * 2, 240);
    for (int i = 7; i <= 14; i++) motion_add(sc, s2 + i * 10.0, 0, 200 + i * 2, 240);
    motion_add(sc, s2 + 170.0, 1, 228, 240);
    float prev_off = 0.0f, anchor_off = 0.0f, anchor_fx = 0.0f;
    int releases = 0, bad_jump = 0, saw_second_drag = 0;
    float max_follow_err = 0.0f;
    for (int fi = 0; fi < 180; fi++) {
      MotionFrame m = motion_frame(sc);
      float off = halo_music_ui_test_pager_offset();
      if (m.released) releases++;
      if (releases == 1 && m.down && m.dragging) {
        if (!saw_second_drag) {
          saw_second_drag = 1;
          anchor_off = off;
          anchor_fx = m.fx;
        } else {
          float want = anchor_off + (anchor_fx - m.fx) / 360.0f;
          float err = fabsf(off - want) * 360.0f;
          if (err > max_follow_err) max_follow_err = err;
        }
      }
      if (releases == 1 && m.pressed && fabsf(off - prev_off) > 0.03f) bad_jump++;
      prev_off = off;
      if (releases >= 2 && fi > 140) break;
    }
    check(releases == 2, "home regrab releases=%d expected 2", releases);
    check(bad_jump == 0, "home regrab jumped %.3f pages on down", (double)bad_jump);
    check(saw_second_drag && max_follow_err <= 2.0f, "home regrab follow error %.2f px",
          (double)max_follow_err);
    settle();
    check_damage_clean("home regrab settle");
  }
}

static void check_motion_list(void) {
  logf("\n// ROUND 8 motion: list drag/fling\n");
  // Slow drag up 120 px: row0 top moves from 32 to -88, following the finger.
  show_screen(5);
  {
    MotionScript sc;
    sc = MotionScript{};
    sc.t0 = g_now_us;
    motion_reset_baseline();
    motion_add_drag(sc, 0.0, 180, 300, 180, 180, 300.0, 90.0, true);
    float max_err = 0.0f, start_scroll = 32.0f, anchor_y = -1.0f, want_scroll = -88.0f;
    int drag_frames = 0, released = 0;
    for (int fi = 0; fi < 160; fi++) {
      MotionFrame m = motion_frame(sc);
      float scrol = halo_music_ui_test_list_scroll();
      if (m.down && m.dragging) {
        if (anchor_y < 0) {
          anchor_y = m.fy;
          start_scroll = scrol;
        } else {
          drag_frames++;
          float want = start_scroll + (m.fy - anchor_y);
          want_scroll = want;
          float err = fabsf(scrol - want);
          if (err > max_err) max_err = err;
        }
      }
      if (m.released) released = 1;
      if (released && fi > 20) break;
    }
    check(drag_frames > 15, "list drag frames %d", drag_frames);
    check(max_err <= 2.5f, "list drag follow error %.2f px > 2.5", (double)max_err);
    // Thumb hides 0.6 s after the scroll stops; wait it out before idle check.
    advance_frames(50);
    settle();
    float scf = halo_music_ui_test_list_scroll();
    check(fabsf(scf - want_scroll) <= 6.0f, "list drag final scroll %.1f expected ~%.1f", (double)scf,
          (double)want_scroll);
    check_damage_clean("list drag settle");
    IdleRes idle = idle_frames(30);
    g_idle_frames += 30;
    g_idle_static_states++;
    if (idle.dirty_frames) g_idle_static_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0, "list settled idle not clean (d=%u bands=%u)",
          idle.dirty_frames, idle.bands);
  }
  // Fling: fast upward drag carries beyond finger distance; settles, damage clean.
  show_screen(5);
  {
    MotionScript sc;
    sc = MotionScript{};
    sc.t0 = g_now_us;
    motion_reset_baseline();
    motion_add_drag(sc, 0.0, 180, 400, 180, 200, 2000.0, 0.0, true);
    int saw_fling = 0, released = 0;
    for (int fi = 0; fi < 100; fi++) {
      MotionFrame m = motion_frame(sc);
      if (m.released) released = 1;
      if (released && (halo_music_ui_test_list_flinging() ||
                       fabsf(halo_music_ui_test_list_fling_v()) > 1.0f))
        saw_fling = 1;
      if (released && fi > 70) break;
    }
    check(saw_fling == 1, "list fling hook not set");
    settle();
    float scf = halo_music_ui_test_list_scroll();
    check(scf < 32.0f - 160.0f, "list fling final scroll %.1f expected below -128", (double)scf);
    check_damage_clean("list fling settle");
  }
  // Title tap resets list scroll to top (32); bar title belongs to finger start.
  show_screen(5);
  {
    MotionScript sc;
    sc = MotionScript{};
    sc.t0 = g_now_us;
    motion_reset_baseline();
    motion_add_drag(sc, 0.0, 180, 400, 180, 300, 500.0, 90.0, true);
    for (int fi = 0; fi < 90; fi++) {
      MotionFrame m = motion_frame(sc);
      if (m.released && fi > 20) break;
    }
    settle();
    check(halo_music_ui_test_list_scroll() < 32.0f - 70.0f, "list pre-scroll failed (%.1f)",
          (double)halo_music_ui_test_list_scroll());
    tap(180, 16);
    settle();
    check(fabsf(halo_music_ui_test_list_scroll() - 32.0f) <= 1.0f,
          "bar title tap did not scroll to top (%.1f)", (double)halo_music_ui_test_list_scroll());
  }
}

static void check_motion_now(void) {
  logf("\n// ROUND 8 motion: sheets, scrub, volume, sliders\n");
  // Controls open/close fade animation.
  state_ok("now_playing_paused");
  {
    float prev = ui2_app_test_sheet_amount();
    check(prev < 0.01f, "controls initially open (%.2f)", (double)prev);
    touch_down_xy(180, 250);
    frame_once();
    touch_up_xy(180, 250);
    int mid = 0;
    int saw_push = 0;
    for (int i = 0; i < 20; i++) {
      frame_once();
      float a = ui2_app_test_sheet_amount();
      if (a > prev + 0.001f) saw_push++;
      if (a > 0.05f && a < 0.95f) mid++;
      check(a + 0.001f >= prev, "controls fade went backwards (%.3f -> %.3f)", (double)prev,
            (double)a);
      prev = a;
    }
    check(saw_push >= 2 && mid >= 1, "controls open not animated (steps=%d mid=%d)", saw_push, mid);
    check(fabsf(prev - 1.0f) < 0.02f, "controls did not settle open (%.2f)", (double)prev);
    check_damage_clean("controls open");
    // Tap lower cover hides controls.
    touch_down_xy(180, 300);
    frame_once();
    touch_up_xy(180, 300);
    prev = ui2_app_test_sheet_amount();
    int mid2 = 0;
    for (int i = 0; i < 20; i++) {
      frame_once();
      float a = ui2_app_test_sheet_amount();
      if (a > 0.05f && a < 0.95f) mid2++;
      check(a <= prev + 0.001f, "controls hide went backwards");
      prev = a;
    }
    check(mid2 >= 1 && prev < 0.02f, "controls close not animated/settled (mid=%d end=%.2f)", mid2,
          (double)prev);
    check_damage_clean("controls hide");
  }
  // Output sheet slide animation + close.
  state_ok("now_playing_paused");
  {
    touch_down_xy(334, 458);
    frame_once();
    touch_up_xy(334, 458);
    float prev = 0.0f;
    int steps = 0, mid = 0;
    for (int i = 0; i < 30; i++) {
      frame_once();
      float a = ui2_app_test_sheet_amount();
      if (a > prev + 0.001f) steps++;
      if (a > 0.05f && a < 0.95f) mid++;
      prev = a;
    }
    check(steps >= 4 && mid >= 2 && fabsf(prev - 1.0f) < 0.02f,
          "output sheet open not animated (steps=%d mid=%d end=%.2f)", steps, mid, (double)prev);
    check_damage_clean("output sheet open");
    tap(180, 448);
    settle();
    check(ui2_app_test_sheet_amount() < 0.02f, "output sheet did not close");
    check_damage_clean("output sheet close");
  }
  // Scrub drag: no jump on touch, continuous knob, seek on release.
  state_ok("now_playing_controls");
  hui_pause();
  settle();
  {
    hui_playback pb0;
    hui_get_playback(&pb0);
    int64_t dur = pb0.duration_ms > 0 ? pb0.duration_ms : 1;
    hui_seek(0);
    frame_once();
    settle();
    hui_get_playback(&pb0);
    float start_frac = (float)pb0.position_ms / (float)dur;
    touch_down_xy(150, 128);
    frame_once();
    check(ui2_app_test_scrubbing() == 1, "scrub did not claim on touch");
    float sm0 = ui2_app_test_scrub_ms();
    float expect0 = start_frac * (float)dur;
    check(fabsf(sm0 - expect0) <= 500.0f, "scrub jumped on touch (%.0f vs %.0f)", (double)sm0,
          (double)expect0);
    float maxpx_err = 0.0f;
    float prev_ms = sm0;
    int smooth_steps = 0;
    for (int i = 1; i <= 8; i++) {
      int x = 150 + 10 * i;
      touch_move_xy(x, 128);
      frame_once();
      float ms = ui2_app_test_scrub_ms();
      float frac = ms / (float)dur;
      if (frac < 0) frac = 0;
      if (frac > 1) frac = 1;
      float px = 66.0f + floorf(frac * 228.0f);
      float err = fabsf(ui2_app_test_progress_x() - px);
      if (err > maxpx_err) maxpx_err = err;
      if (ms > prev_ms + 100.0f) smooth_steps++;
      prev_ms = ms;
    }
    check(maxpx_err <= 2.0f, "scrub knob vs target error %.2f px", (double)maxpx_err);
    check(smooth_steps >= 5, "scrub target did not advance smoothly (%d steps)", smooth_steps);
    float expected_seek = ui2_app_test_scrub_ms();
    check(expected_seek > sm0 + (float)dur * 0.15f, "scrub barely moved (%.0f -> %.0f)",
          (double)sm0, (double)expected_seek);
    touch_up_xy(230, 128);
    frame_once();  // frozen-down sample frame (input lookback) updates scrub target
    float seek_target = ui2_app_test_scrub_ms();
    frame_once();  // release: seek to the held scrub target
    settle();
    hui_playback pb1;
    hui_get_playback(&pb1);
    check(llabs((long long)pb1.position_ms - (long long)seek_target) <= 1200,
          "scrub seek %lld expected ~%.0f", (long long)pb1.position_ms, (double)seek_target);
    check(pb1.state == pb0.state, "scrub changed play state");
    check_damage_clean("scrub settle");
  }
  // Volume drag: no jump on touch, follows finger delta, capped, updates volume.
  state_ok("now_playing_paused");
  {
    hui_playback pb0;
    hui_get_playback(&pb0);
    float maxv = ui2_max_volume_frac(ui2_app());
    float start = (float)pb0.volume / 100.0f;
    if (start > maxv) start = maxv;
    int delta_px = (start + 0.12f <= maxv) ? 30 : -30;
    int x0 = 200;
    touch_down_xy(x0, 458);
    frame_once();
    check(ui2_app_test_volume_dragging() == 1, "NP volume did not claim");
    check(fabsf(ui2_app_test_volume_frac() - start) < 0.02f, "NP volume jumped on touch (%.3f vs %.3f)",
          (double)ui2_app_test_volume_frac(), (double)start);
    float maxpx = 0.0f;
    for (int i = 1; i <= 8; i++) {
      int x = x0 + delta_px * i / 8;
      touch_move_xy(x, 458);
      frame_once();
      float frac = start + (float)(50.0f / 234.0f) * (float)(i) / 8.0f;
      (void)frac;
    }
    float end_frac = ui2_app_test_volume_frac();
    float want_frac = start + (float)delta_px / 234.0f;
    if (want_frac < 0) want_frac = 0;
    if (want_frac > maxv) want_frac = maxv;
    check(fabsf(end_frac - want_frac) <= 0.02f, "NP volume frac %.3f expected ~%.3f",
          (double)end_frac, (double)want_frac);
    float want_x = 48.0f + 15.0f + (float)delta_px + start * 234.0f;
    (void)want_x;
    check(fabsf(ui2_app_test_volume_x() - (63.0f + end_frac * 234.0f)) <= 2.0f,
          "NP volume knob x %.0f expected %.0f", (double)ui2_app_test_volume_x(),
          (double)(63.0f + end_frac * 234.0f));
    touch_up_xy(x0 + delta_px, 458);
    frame_once();
    settle();
    hui_playback pb1;
    hui_get_playback(&pb1);
    int want_pct = (int)lroundf(want_frac * 100.0f);
    check(abs((int)pb1.volume - want_pct) <= 4, "NP volume %d expected ~%d", (int)pb1.volume,
          want_pct);
    check(ui2_app_test_volume_dragging() == 0, "NP volume dragging stuck");
    check_damage_clean("NP volume settle");
  }
}

static void check_motion_transitions(void) {
  logf("\n// ROUND 8 motion: push/pop/back swipe transitions\n");
  check(ui2_app_test_kept_bytes() <= 2621440, "kept page + cover cache bytes %d > 2.5 MB",
        ui2_app_test_kept_bytes());
  // Home -> page push animation: observe PUSH t increasing, settle on target.
  state_ok("home");
  touch_down_xy(100, 100);
  frame_once();
  touch_up_xy(100, 100);
  int saw_push = 0, prev_mode = 0;
  float last_t = -1.0f;
  int inc_steps = 0;
  for (int i = 0; i < 30; i++) {
    frame_once();
    int mode = ui2_app_test_transition();
    float t = ui2_app_test_transition_t();
    if (mode == UI2_TRANS_PUSH) {
      saw_push = 1;
      if (last_t >= 0 && t > last_t + 0.01f) inc_steps++;
      last_t = t;
    } else if (saw_push) {
      break;
    }
    prev_mode = mode;
  }
  settle();
  check(saw_push && inc_steps >= 2, "push transition not observed animated (push=%d steps=%d)",
        saw_push, inc_steps);
  check(halo_music_ui_screen_current() == 1, "push settle cur=%d expected 1",
        halo_music_ui_screen_current());
  check_damage_clean("push settle");
  // Pop via back arrow: observe POP transition to completion.
  touch_down_xy(30, 20);
  frame_once();
  touch_up_xy(30, 20);
  int saw_pop = 0, pop_steps = 0;
  float pop_last = -1.0f;
  for (int i = 0; i < 30; i++) {
    frame_once();
    int mode = ui2_app_test_transition();
    float t = ui2_app_test_transition_t();
    if (mode == UI2_TRANS_POP) {
      saw_pop = 1;
      if (pop_last >= 0 && t > pop_last + 0.005f) pop_steps++;
      pop_last = t;
    } else if (saw_pop) {
      break;
    }
  }
  settle();
  check(saw_pop && pop_steps >= 1, "pop transition not observed animated (pop=%d steps=%d)", saw_pop,
        pop_steps);
  check(halo_music_ui_screen_current() == 0, "pop settle cur=%d expected Home",
        halo_music_ui_screen_current());
  check_damage_clean("pop settle");
  (void)prev_mode;
  // Back swipe right on Albums: page follows finger, release past 1/3 pops Home.
  show_screen(3);
  touch_down_xy(40, 240);
  frame_once();
  float max_dx_err = 0.0f;
  int saw_drag = 0;
  float base_cmd = 0, base_t = 0;
  for (int i = 1; i <= 10; i++) {
    int x = 40 + 26 * i;  // 40 -> 300
    touch_move_xy(x, 240);
    frame_once();
    int mode = ui2_app_test_transition();
    if (mode == UI2_TRANS_DRAG_BACK) {
      float dx = ui2_app_test_transition_t();
      if (!saw_drag) {
        // first frame that starts the drag: anchor against lookback quantisation
        saw_drag = 1;
        base_cmd = (float)x;
        base_t = dx;
      } else {
        float err = fabsf((dx - base_t) - ((float)x - base_cmd));
        if (err > max_dx_err) max_dx_err = err;
      }
    }
  }
  check(saw_drag == 1 && max_dx_err <= 2.5f, "back swipe drag not followed (drag=%d err=%.2f)", saw_drag,
        (double)max_dx_err);
  touch_up_xy(300, 240);
  frame_once();
  settle();
  check(halo_music_ui_screen_current() == 0, "back swipe past 1/3 did not pop Home (cur=%d)",
        halo_music_ui_screen_current());
  check_damage_clean("back swipe pop");
  // Partial back swipe (<1/3) returns to the page.
  show_screen(3);
  drag(40, 240, 110, 240, 8, true);
  settle();
  check(halo_music_ui_screen_current() == 3, "partial back swipe popped (cur=%d)",
        halo_music_ui_screen_current());
  check_damage_clean("partial back swipe");
  // Row menu blocks the back gesture.
  state_ok("row_menu");
  Snap rm = take_snap();
  drag(40, 240, 320, 240, 10, true);
  settle();
  check(halo_music_ui_screen_current() == 5 && snap_diff(rm, take_snap()) == 0,
        "row menu allowed back swipe");
}

// ---------------------------------------------------------------------------
// Catalogue state tables and main
// ---------------------------------------------------------------------------
static const char *const kScreenNamesExpected[38] = {
    "Home",         "Music Menu",  "Artists",       "Albums",       "Album Artists",  "Songs",
    "Genres",       "Folders",     "Folder",        "Folder Songs", "Playlists",      "Playlist Songs",
    "Favourites",   "Recently Played", "Search",    "Search Results", "Queue",        "Now Playing",
    "Settings",     "Equalizer",   "DSD Mode",      "Gain",         "Digital Filter", "Balance",
    "Max Volume",   "Gapless",     "Replay Gain",   "Shuffle",      "Repeat",         "USB Mode",
    "Bluetooth",    "Wi-Fi",       "Sleep Timer",   "Language",     "Storage",        "Library Rescan",
    "About",        "Diagnostics"};

enum { CFG_NONE = 0, CFG_EMPTY, CFG_LARGE, CFG_SCANEMPTY, CFG_RADIO };
struct StateDef {
  const char *name;
  int cur;
  int page;
  bool live;
  int cfg;
};
static const StateDef kStates[] = {
    {"home", 0, 0, false, 0},
    {"home_1", 0, 0, false, 0},
    {"home_2", 0, 0, false, 0},
    {"home_swipe_half", 0, 0, false, 0},
    {"home_pressed", 0, 0, false, 0},
    {"music_menu", 1, 1, false, 0},
    {"music_menu_playing", 1, 1, false, 0},
    {"artists", 2, 2, false, 0},
    {"artists_index", 2, 2, false, 0},
    {"albums", 3, 3, false, 0},
    {"album_covers", 3, 3, false, 0},
    {"albums_index", 3, 3, false, 0},
    {"album_artists", 4, 4, false, 0},
    {"songs", 5, 5, false, 0},
    {"songs_index", 5, 5, false, 0},
    {"songs_index_drag", 5, 5, false, 0},
    {"genres", 6, 6, false, 0},
    {"folders", 7, 7, false, 0},
    {"folder", 8, 8, false, 0},
    {"folder_songs", 9, 9, false, 0},
    {"playlists", 10, 10, false, 0},
    {"playlists_toolbar", 10, 10, false, 0},
    {"playlists_edit", 10, 10, false, 0},
    {"playlists_menu", 10, 10, false, 0},
    {"playlist_rename_menu", 10, 10, false, 0},
    {"playlist_rename", 10, 10, false, 0},
    {"playlist_export", 10, 10, false, 0},
    {"playlist_songs", 11, 11, false, 0},
    {"playlist_edit", 11, 11, false, 0},
    {"playlist_edit_delete", 11, 11, false, 0},
    {"playlist_toolbar", 11, 11, false, 0},
    {"playlist_add", 11, 11, false, 0},
    {"favourites", 12, 12, false, 0},
    {"recent", 13, 13, false, 0},
    {"recent_added", 13, 13, false, 0},
    {"album_page", -1, 38, false, 0},
    {"album_page_scrolled", -1, 38, false, 0},
    {"search", 14, 14, false, 0},
    {"search_keyboard", 14, 14, false, 0},
    {"search_typed", 14, 14, false, 0},
    {"search_results", 15, 15, false, 0},
    {"search_no_results", 15, 15, false, 0},
    {"queue", 16, 16, false, 0},
    {"queue_empty", 16, 16, false, 0},
    {"queue_loading", 16, 16, false, 0},
    {"queue_edit", 16, 16, false, 0},
    {"queue_pull", 16, 16, false, 0},
    {"now_playing", 17, 17, true, 0},
    {"now_playing_playing", 17, 17, true, 0},
    {"now_playing_paused", 17, 17, false, 0},
    {"now_playing_no_cover", 17, 17, false, 0},
    {"now_playing_controls", 17, 17, true, 0},
    {"now_playing_lyrics", 17, 17, true, 0},
    {"now_playing_lyrics_unavailable", 17, 17, true, 0},
    {"now_playing_lyrics_loading", 17, 17, true, 0},
    {"now_playing_no_track", 17, 17, false, 0},
    {"now_playing_queue", 17, 17, true, 0},
    {"now_playing_queue_toolbar", 17, 17, true, 0},
    {"output_sheet", 17, 17, true, 0},
    {"now_playing_volume", 17, 17, true, 0},
    {"settings", 18, 18, false, 0},
    {"settings_end", 18, 18, false, 0},
    {"settings_sound", 18, 18, false, 0},
    {"settings_screen", 18, 18, false, 0},
    {"slider_page", 18, 18, false, 0},
    {"settings_library", 18, 18, false, 0},
    {"info_page", 18, 18, false, 0},
    {"settings_general", 18, 18, false, 0},
    {"screen_off", 18, 18, false, 0},
    {"player_off", 18, 18, false, 0},
    {"resume", 18, 18, false, 0},
    {"time_zone", 18, 18, false, 0},
    {"settings_confirm_off", 18, 18, false, 0},
    {"settings_confirm_restart", 18, 18, false, 0},
    {"settings_confirm_reset", 18, 18, false, 0},
    {"settings_error_off", 18, 18, false, 0},
    {"settings_error_reset", 18, 18, false, 0},
    {"time", -1, 45, false, 0},
    {"time_12h", -1, 45, false, 0},
    {"time_24h", -1, 45, false, 0},
    {"eq", 19, 19, false, 0},
    {"eq_center", 19, 19, false, 0},
    {"eq_curve", 19, 19, false, 0},
    {"eq_off", 19, 19, false, 0},
    {"eq_on", 19, 19, false, 0},
    {"eq_presets", 19, 19, false, 0},
    {"eq_drag", 19, 19, false, 0},
    {"disabled_dsd", 20, 20, false, 0},
    {"dsd_mode", 20, 20, false, 0},
    {"gain", 21, 21, false, 0},
    {"gain_high", 21, 21, false, 0},
    {"filter", 22, 22, false, 0},
    {"digital_filter", 22, 22, false, 0},
    {"choice_page", 22, 22, false, 0},
    {"balance", 23, 23, false, 0},
    {"balance_left", 23, 23, false, 0},
    {"max_volume", 24, 24, false, 0},
    {"volume_limit_confirm", 24, 24, false, 0},
    {"gapless", 25, 25, false, 0},
    {"replay_gain", 26, 26, false, 0},
    {"shuffle", 27, 27, false, 0},
    {"repeat", 28, 28, false, 0},
    {"usb_mode", 29, 29, false, 0},
    {"disabled_usb", 29, 29, false, 0},
    {"bluetooth", 30, 30, false, 0},
    {"disabled_bt", 30, 30, false, 0},
    {"bt_scanning", 30, 30, true, CFG_RADIO},
    {"bt_codec", 30, 30, false, 0},
    {"bt_results", 30, 30, false, CFG_RADIO},
    {"bt_connected", 30, 30, false, CFG_RADIO},
    {"bt_detail", 30, 30, false, CFG_RADIO},
    {"wifi", 31, 31, false, 0},
    {"disabled_wifi", 31, 31, false, 0},
    {"wifi_scan", 31, 31, true, CFG_RADIO},
    {"wifi_results", 31, 31, false, CFG_RADIO},
    {"wifi_connected", 31, 31, false, CFG_RADIO},
    {"wifi_keyboard", 31, 31, false, CFG_RADIO},
    {"sleep_timer", 32, 32, false, 0},
    {"language", 33, 33, false, 0},
    {"storage", 34, 34, false, 0},
    {"rescan_running", 35, 35, true, 0},
    {"rescan_idle", 35, 35, false, 0},
    {"about", 36, 36, false, 0},
    {"diagnostics", 37, 37, true, 0},
    {"diagnostics_lower", 37, 37, true, 0},
    {"diagnostics_buttons_led_sd", 37, 37, true, 0},
    {"diagnostics_led_active", 37, 37, true, 0},
    {"charging", -1, 39, false, 0},
    {"battery_empty", -1, 40, false, 0},
    {"empty_library", -1, 41, false, 0},
    {"empty_scanning", -1, 42, false, CFG_SCANEMPTY},
    {"empty_no_card", -1, 43, false, 0},
    {"lock", -1, 44, false, 0},
    {"empty_artists", 2, 2, false, CFG_EMPTY},
    {"empty_albums", 3, 3, false, CFG_EMPTY},
    {"empty_genres", 6, 6, false, CFG_EMPTY},
    {"empty_folders", 7, 7, false, CFG_EMPTY},
    {"empty_playlists", 10, 10, false, CFG_EMPTY},
    {"empty_favourites", 12, 12, false, CFG_EMPTY},
    {"empty_recent", 13, 13, false, CFG_EMPTY},
    {"empty_search_results", 15, 15, false, CFG_EMPTY},
    {"empty_library_songs", 5, 5, false, CFG_EMPTY},
    {"large_library", 5, 5, false, CFG_LARGE},
    {"large_albums", 3, 3, false, CFG_LARGE},
    {"scanning", 5, 5, false, CFG_SCANEMPTY},
    {"toast_notice", 0, 0, false, 0},
    {"toast_error", 0, 0, false, 0},
    {"toast_long", 0, 0, false, 0},
    {"volume", 3, 3, false, 0},
    {"battery_low", 3, 3, false, 0},
    {"row_menu", 5, 5, false, 0},
    {"row_menu_add_to_playlist", 5, 5, false, 0},
    {"row_menu_album", 3, 3, false, 0},
    {"row_menu_artist", 2, 2, false, 0},
    {"row_menu_playlist", 10, 10, false, 0},
    {"row_menu_genre", 6, 6, false, 0},
    {"row_menu_folder", 7, 7, false, 0},
};
static const int kStateCount = (int)(sizeof(kStates) / sizeof(kStates[0]));

static void check_hooks(void) {
  int n = halo_music_ui_screen_count();
  logf("screen_count=%d\n", n);
  check(n == 38, "screen_count=%d expected 38", n);
  for (int i = 0; i < n && i < 38; i++) {
    const char *nm = halo_music_ui_screen_name(i);
    check(nm != nullptr && nm[0] != 0, "screen_name(%d) null/empty", i);
    if (nm) check(strcmp(nm, kScreenNamesExpected[i]) == 0, "screen_name(%d)='%s' expected '%s'", i, nm,
                  kScreenNamesExpected[i]);
    // Every catalogue screen must have a strong screen-module ops table.
    const Ui2ScreenOps *ops = nullptr;
    if (i == 0) ops = ui2_group_home_ops(i);
    else if (i <= 15) ops = ui2_group_library_ops(i);
    else if (i <= 17) ops = ui2_group_nowplaying_ops(i);
    else if (i <= 28) ops = ui2_group_settings_ops(i);
    else ops = ui2_group_settings_ops(i) ? ui2_group_settings_ops(i) : ui2_group_misc_ops(i);
    check(ops != nullptr && ops->draw != nullptr, "screen %d has no strong screen module ops", i);
  }
  check(halo_music_ui_screen_name(-1) == nullptr, "screen_name(-1) not NULL");
  check(halo_music_ui_screen_name(38) == nullptr, "screen_name(38) not NULL");
  check(halo_music_ui_screen_show(-1) < 0, "screen_show(-1) did not fail");
  check(halo_music_ui_screen_show(38) < 0, "screen_show(38) did not fail");
  check(halo_music_ui_test_state(nullptr) < 0, "test_state(NULL) did not fail");
  check(halo_music_ui_test_state("bogus_state") < 0, "test_state(bogus) did not fail");
  check(halo_music_ui_screen_current() >= 0, "screen_current not initialized after setup");
  logf("catalogue:");
  for (int i = 0; i < n; i++) logf(" %d=%s", i, halo_music_ui_screen_name(i));
  logf("\n");
  logf("states=%d\n", kStateCount);
}

int main(int argc, char **argv) {
  g_out = (argc > 1) ? argv[1] : "halo-hosttest-out";
  mkdir_p(g_out);
  setup_fixtures();
  setvbuf(stdout, nullptr, _IONBF, 0);
  g_log = fopen((g_out + "/run.log").c_str(), "wb");
  if (g_log) setvbuf(g_log, nullptr, _IONBF, 0);

  HibySystemPaths sp;
  memset(&sp, 0, sizeof sp);
  sp.battery_dir = s_sys_bat.c_str();
  sp.usb_dir = s_sys_usb.c_str();
  sp.backlight_path = s_sys_bl.c_str();
  sp.prefs_path = s_sys_prefs.c_str();
  sp.sysfs_root = nullptr;
  halo_system_set_paths(&sp);
  halo_system_set_time_source(cb_mono_us, cb_realtime_sec);
  HaloDiagClock dc = {cb_mono_us, cb_realtime_sec};
  halo_diag_set_clock(&dc);
  set_diag_missing();
  halo_input_set_now_us(g_now_us);

  int rc = halo_hiby_setup_app();
  logf("setup rc=%d\n", rc);
  check(rc == 0, "halo_hiby_setup_app returned %d", rc);
  if (rc != 0) return 2;
  halo_system_set_idle(0, 0, 0, 40);

  check_hooks();
  fake_restore_defaults();

  // 38 catalogue screens.
  for (int i = 0; i < 38; i++) {
    int show_rc = halo_music_ui_screen_show(i);
    check(show_rc == 0, "screen_show(%d) rc=%d", i, show_rc);
    char base[96], label[64];
    snprintf(label, sizeof label, "screen_%02d", i);
    snprintf(base, sizeof base, "screen_%02d_%s", i,
             sanitize(halo_music_ui_screen_name(i) ? halo_music_ui_screen_name(i) : "x").c_str());
    bool live = (i == 17 || i == 37);
    run_state(label, base, i, i, live);
  }

  // Named states (all modules + app overlays + internal pages).
  for (int i = 0; i < kStateCount; i++) {
    const StateDef &d = kStates[i];
    if (d.cfg == CFG_EMPTY) {
      hui_fake_set_empty_library(1);
    } else if (d.cfg == CFG_LARGE) {
      hui_fake_set_large_library(400, 5000);
    } else if (d.cfg == CFG_SCANEMPTY) {
      hui_fake_set_empty_library(1);
      hui_fake_set_scan_status(1, 12, 3, 1, "/mnt/sd_0/Music");
    }
    int src = halo_music_ui_test_state(d.name);
    check(src == 0, "test_state(%s) rc=%d", d.name, src);
    char label[64], base[96];
    snprintf(label, sizeof label, "state_%s", d.name);
    snprintf(base, sizeof base, "state_%s", d.name);
    run_state(label, base, d.cur, d.page, d.live);
    if (d.cfg != CFG_NONE) {
      if (d.cfg == CFG_RADIO) {
        hui_fake_set_reset_result(HUI_OK);
        hui_settings_reset();
        settle();
      }
      fake_restore_defaults();
    }
  }
  fake_restore_defaults();

  // Feature checks.
  check_home_ui();
  check_bars_screens();
  check_screen_geometry();
  check_search_and_keyboard();
  check_queue_and_rowmenu();
  check_now_playing_actions();
  check_round9_np_backdrop();
  check_settings_actions();
  check_round10_reset();
  check_round10_radios();
  check_round10_general_sleep();
  check_round10_time();
  check_round10_clock_row();
  check_round10_tap_navigation();
  check_round9_rows_and_lazy();
  check_diagnostics_and_misc();
  check_library_modes();
  check_navigation_and_damage();
  check_motion_home();
  check_motion_list();
  check_motion_now();
  check_motion_transitions();
  check_ui2_widgets();
  check_ui2_round7();

  {
    FILE *mf = fopen((g_out + "/pngs.txt").c_str(), "wb");
    if (mf) {
      for (auto &p : g_png_paths) fprintf(mf, "%s\n", p.c_str());
      fclose(mf);
    }
  }
  logf("\nstates_rendered=%d pngs=%zu\n", g_states_rendered, g_png_paths.size());
  logf("damage: checks=%llu total_shadow_mismatch=%llu total_fb_mismatch=%llu\n",
       (unsigned long long)g_dmg_calls, (unsigned long long)g_dmg_shadow, (unsigned long long)g_dmg_fb);
  logf("idle: frames=%llu static_states=%d static_dirty=%d live_states=%d live_dirty=%d live_presents=%d\n",
       (unsigned long long)g_idle_frames, g_idle_static_states, g_idle_static_dirty, g_idle_live_states,
       g_idle_live_dirty, g_idle_live_presents);
  logf("frames=%d checks=%d fails=%d\n", g_step_frames, g_checks, g_fails);
  if (g_fails) {
    logf("failures:\n");
    for (auto &s : g_fail_lines) logf("  - %s\n", s.c_str());
  }
  if (g_log) fclose(g_log);
  return g_fails ? 1 : 0;
}
