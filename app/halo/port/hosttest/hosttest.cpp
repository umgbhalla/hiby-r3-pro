// hosttest.cpp - host-side test harness for the HiBy R3 Pro Halo music UI.
// Owner: halo-hosttest (assignment 3 item 7 + round-2 UI verification).
//
// Renders all catalogue screens and named states through the real host port stack
// (staged Halo core + patches, halo_hiby frame driver, halo_music_ui, fake data,
// diagnostics, host display shadow) at 360x480 to PNG, then checks:
//   - screen coverage / hook contract, non-blank output, outer border + margins,
//     header/back arrow visibility, 64 px row rhythm, long-text ellipsis,
//     72-80 px transport hit boxes, Now Playing back-arrow/cover separation,
//     disabled/unavailable rows visibly dim and non-actionable, diagnostics
//     availability/value rendering, idle frames clean.
//   - damage correctness: shadow/framebuffer after incremental navigation vs a
//     fresh paused full redraw (halo_damage_all via "redraw" command), after
//     settle and after idle frames; no stale regions across screen switches and
//     back-to-home navigation from every non-home catalogue screen.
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
static int64_t cb_realtime_sec(void) { return 1798761600LL + (int64_t)(g_now_us / 1000000ull); }  // 2027-01-01 UTC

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
// Image analysis / edge checks
// ---------------------------------------------------------------------------
struct EdgeInfo {
  uint64_t nonblack = 0;
  uint64_t border_nonblack = 0;
  int bminx = 0, bmaxx = -1, bminy = 0, bmaxy = -1;  // bright (maxch>=150) bbox
  uint64_t bright_px = 0;
  int arrow_px = 0, arrow_minx = 0, arrow_maxx = -1, arrow_miny = 0, arrow_maxy = -1;
  int title_px = 0, title_minx = 0, title_maxx = -1, title_miny = 0, title_maxy = -1;
};

static EdgeInfo analyze_edges(const Snap &s, bool expect_back) {
  EdgeInfo e;
  for (int y = 0; y < H; y++) {
    for (int x = 0; x < W; x++) {
      uint16_t c = s.fb[y * W + x];
      if (c) {
        e.nonblack++;
        if (x < 2 || x >= W - 2 || y < 2 || y >= H - 2) e.border_nonblack++;
      }
      if (bright(c)) {
        if (!e.bright_px) {
          e.bminx = e.bmaxx = x;
          e.bminy = e.bmaxy = y;
        } else {
          if (x < e.bminx) e.bminx = x;
          if (x > e.bmaxx) e.bmaxx = x;
          if (y < e.bminy) e.bminy = y;
          if (y > e.bmaxy) e.bmaxy = y;
        }
        e.bright_px++;
      }
      // header back-arrow box (on non-home screens)
      if (expect_back && x >= 8 && x < 49 && y >= 40 && y < 81 && bright(c)) {
        if (!e.arrow_px) {
          e.arrow_minx = e.arrow_maxx = x;
          e.arrow_miny = e.arrow_maxy = y;
        } else {
          if (x < e.arrow_minx) e.arrow_minx = x;
          if (x > e.arrow_maxx) e.arrow_maxx = x;
          if (y < e.arrow_miny) e.arrow_miny = y;
          if (y > e.arrow_maxy) e.arrow_maxy = y;
        }
        e.arrow_px++;
      }
      // header title region (right of arrow for back screens; x>=56)
      if (x >= 56 && x < 352 && y >= 40 && y < 81 && bright(c)) {
        if (!e.title_px) {
          e.title_minx = e.title_maxx = x;
          e.title_miny = e.title_maxy = y;
        } else {
          if (x < e.title_minx) e.title_minx = x;
          if (x > e.title_maxx) e.title_maxx = x;
          if (y < e.title_miny) e.title_miny = y;
          if (y > e.title_maxy) e.title_maxy = y;
        }
        e.title_px++;
      }
    }
  }
  return e;
}

static void save_png(const std::string &path, const std::vector<uint16_t> &fb) {
  if (!write_png_rgb565(path.c_str(), fb.data(), W, H))
    check(false, "cannot write %s", path.c_str());
  else
    g_png_paths.push_back(path);
}

// Render one state via a show callback, run the standard checks and write a PNG.
static void run_state(const std::string &label, const std::string &png_base, int expect_cur, bool expect_back,
                      bool live_ok, bool hold_touch_noop = false) {
  (void)hold_touch_noop;
  settle();
  g_states_rendered++;
  int cur = halo_music_ui_screen_current();
  if (expect_cur >= 0)
    check(cur == expect_cur, "%s: screen_current=%d expected=%d", label.c_str(), cur, expect_cur);
  Snap s = take_snap();
  std::string path = g_out + "/" + png_base + ".png";
  save_png(path, s.fb);

  EdgeInfo e = analyze_edges(s, expect_back);
  check(e.nonblack > 500, "%s: blank/near-blank screen nonblack=%llu", label.c_str(),
        (unsigned long long)e.nonblack);
  check(e.border_nonblack == 0, "%s: %llu non-background pixels in outer 2px border", label.c_str(),
        (unsigned long long)e.border_nonblack);
  check(e.bright_px > 0, "%s: no bright content pixels", label.c_str());
  // Search keyboard intentionally/accidentally uses a nearly edge-to-edge 6-column grid;
  // record that separately as a UI finding and only require no off-screen/clipping there.
  const bool keyboard = (label == "screen_14" || label == "state_search" || label == "state_search_keyboard");
  if (e.bright_px > 0) {
    if (keyboard) {
      check(e.bminx >= 1 && e.bmaxx <= 358, "%s: keyboard content outside screen/margin x=%d..%d", label.c_str(),
            e.bminx, e.bmaxx);
      if (e.bmaxx > 350 || e.bminx < 10)
        logf("UI-FINDING: %s search keyboard spans x=%d..%d (design grid asks 16 px side margins; "
             "keys sit 2 px from edges, not clipped)\n",
             label.c_str(), e.bminx, e.bmaxx);
    } else {
      check(e.bminx >= 10 && e.bmaxx <= 350, "%s: bright content outside margins x=%d..%d", label.c_str(),
            e.bminx, e.bmaxx);
    }
  }
  check(e.title_px >= 30, "%s: header title missing/too thin (%d px)", label.c_str(), e.title_px);
  if (expect_back) {
    check(e.arrow_px >= 20, "%s: header back arrow missing/too thin (%d px)", label.c_str(), e.arrow_px);
    if (e.arrow_px > 0)
      check(e.arrow_minx >= 10 && e.arrow_maxx <= 46 && e.arrow_miny >= 40 && e.arrow_maxy <= 80,
            "%s: back arrow bbox x=%d..%d y=%d..%d", label.c_str(), e.arrow_minx, e.arrow_maxx,
            e.arrow_miny, e.arrow_maxy);
    if (e.title_px > 0)
      check(e.title_minx >= 56 && e.title_maxx <= 350 && e.title_miny >= 40 && e.title_maxy <= 80,
            "%s: header title bbox x=%d..%d y=%d..%d", label.c_str(), e.title_minx, e.title_maxx,
            e.title_miny, e.title_maxy);
  }

  DamageRes d1 = damage_check();
  check(d1.shadow_diff == 0 && d1.fb_diff == 0,
        "%s: settled damage mismatch shadow=%llu fb=%llu first=(%d,%d)", label.c_str(),
        (unsigned long long)d1.shadow_diff, (unsigned long long)d1.fb_diff, d1.fx, d1.fy);

  IdleRes idle = idle_frames(60);
  g_idle_frames += 60;
  if (!live_ok) {
    g_idle_static_states++;
    if (idle.dirty_frames) g_idle_static_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0 && idle.display_presents == 0,
          "%s: idle 60f not clean bands=%u dirty=%u presents=%u disp_presents=%u", label.c_str(), idle.bands,
          idle.dirty_frames, idle.presents, idle.display_presents);
  } else {
    g_idle_live_states++;
    if (idle.dirty_frames) g_idle_live_dirty++;
    g_idle_live_presents += (int)idle.presents;
  }

  DamageRes d2 = damage_check();
  check(d2.shadow_diff == 0 && d2.fb_diff == 0,
        "%s: post-idle damage mismatch shadow=%llu fb=%llu first=(%d,%d)", label.c_str(),
        (unsigned long long)d2.shadow_diff, (unsigned long long)d2.fb_diff, d2.fx, d2.fy);

  logf("state %-20s cur=%2d nonblack=%6llu border=%llu bright=[%d..%d,%d..%d] arrow=%d title=%d "
       "idle(d=%u p=%u) dmg=(%llu,%llu)/(%llu,%llu) png=%s\n",
       label.c_str(), cur, (unsigned long long)e.nonblack, (unsigned long long)e.border_nonblack, e.bminx,
       e.bmaxx, e.bminy, e.bmaxy, e.arrow_px, e.title_px, idle.dirty_frames, idle.presents,
       (unsigned long long)d1.shadow_diff, (unsigned long long)d1.fb_diff,
       (unsigned long long)d2.shadow_diff, (unsigned long long)d2.fb_diff, path.c_str());
}

static const char *const kScreenNamesExpected[38] = {
    "Home",         "Music Menu",  "Artists",       "Albums",       "Album Artists",  "Songs",
    "Genres",       "Folders",     "Folder",        "Folder Songs", "Playlists",      "Playlist Songs",
    "Favourites",   "Recently Played", "Search",    "Search Results", "Queue",        "Now Playing",
    "Settings",     "Equalizer",   "DSD Mode",      "Gain",         "Digital Filter", "Balance",
    "Max Volume",   "Gapless",     "Replay Gain",   "Shuffle",      "Repeat",         "USB Mode",
    "Bluetooth",    "Wi-Fi",       "Sleep Timer",   "Language",     "Storage",        "Library Rescan",
    "About",        "Diagnostics",
};

static const int kStateCount = 60;
static const char *const kStateNames[kStateCount] = {
    "home", "home_page1", "home_page2", "now_playing", "now_playing_playing", "now_playing_paused",
    "now_playing_strip", "now_playing_queue", "queue_panel", "queue", "diagnostics", "settings",
    "search", "search_keyboard", "search_results", "rescan_running", "eq", "disabled_bt",
    "disabled_wifi", "disabled_usb", "disabled_dsd", "storage", "about", "bluetooth",
    "wifi", "usb_mode", "dsd_mode", "language", "sleep_timer", "folder",
    "folder_songs", "playlist_songs", "now_playing_sheet", "now_playing_cover_tap", "cover_tap", "now_playing_lyrics",
    "lyrics", "now_playing_lyrics_unavailable", "lyrics_unavailable", "diagnostics_lower", "diagnostics_buttons", "diagnostics_led",
    "diagnostics_sd", "diagnostics_buttons_led_sd", "diagnostics_led_active", "eq_center", "eq_bands", "eq_curve",
    "album_covers",
    // Round 5 (#591): Settings end/confirm, toast, empty/loading/large/scanning.
    "settings_end", "settings_confirm_off", "settings_confirm_restart",
    "toast_notice", "toast_error", "toast_long",
    "empty_library", "library_loading", "large_library", "large_albums", "scanning",
};

static const int kStateCur[kStateCount] = {
    0, 0, 0, 17, 17, 17, 17, 17,
    17, 16, 37, 18, 14, 14, 15, 35,
    19, 30, 31, 29, 20, 34, 36, 30,
    31, 29, 20, 33, 32, 8, 9, 11,
    17, 17, 17, 17, 17, 17, 17, 37,
    37, 37, 37, 37, 37, 19, 19, 19,
    3,
    18, 18, 18,
    0, 0, 0,
    5, 5, 5, 3, 5,
};

static const bool kStateLive[kStateCount] = {
    false, false, false, true, true, false, true, false,
    false, false, true, false, false, false, false, true,
    false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false,
    true, true, true, true, true, true, true, true,
    true, true, true, true, true, false, false, false,
    false,
    false, false, false,
    true, true, true,
    false, false, false, false, false,
};

// ---------------------------------------------------------------------------
// Specific geometry / interaction checks
// ---------------------------------------------------------------------------
static int check_thumb_covers(const Snap &s, const char *label, int expect_rows) {
  // List cover tiles: 48x48 rounded tiles at x=12..59, y=96+i*64..143+i*64
  // (centered at x=36, y=120+i*64).
  int found = 0;
  int prev_center = -1;
  for (int i = 0; i < expect_rows; i++) {
    int ry = 88 + i * 64;
    int ey0 = ry + 8;
    ArtBox b = art_bbox(s, 4, ey0, 66, ey0 + 48);
    if (b.px < 1200) {
      check(false, "%s: row %d cover art missing (art px=%llu bbox=%d..%d,%d..%d)", label, i,
            (unsigned long long)b.px, b.minx, b.maxx, b.miny, b.maxy);
      continue;
    }
    found++;
    logf("// %s cover row %d bbox x=%d..%d y=%d..%d art_px=%llu center=(%d,%d)\n", label, i, b.minx,
         b.maxx, b.miny, b.maxy, (unsigned long long)b.px, b.cx(), b.cy());
    check(abs(b.minx - 12) <= 1 && abs(b.maxx - 59) <= 1, "%s: row %d cover x bbox %d..%d expected 12..59",
          label, i, b.minx, b.maxx);
    check(abs(b.miny - ey0) <= 1 && abs(b.maxy - (ey0 + 47)) <= 1,
          "%s: row %d cover y bbox %d..%d expected %d..%d", label, i, b.miny, b.maxy, ey0, ey0 + 47);
    check(abs(b.cy() - (120 + i * 64)) <= 2, "%s: row %d cover center y=%d expected %d", label, i, b.cy(),
          120 + i * 64);
    if (prev_center >= 0)
      check(abs((b.cy() - prev_center) - 64) <= 1, "%s: cover row pitch %d != 64", label, b.cy() - prev_center);
    prev_center = b.cy();
    check_rounded_box(s, b, 2, "list tile", label);
  }
  return found;
}

static void check_album_row_rhythm(void) {
  halo_music_ui_screen_show(3);  // Albums
  settle();
  Snap s = take_snap();
  int albums = check_thumb_covers(s, "albums", 6);
  logf("// albums cover tiles found=%d\n", albums);
  check(albums == 6, "albums: expected 6 real cover tiles, found %d", albums);

  // Playlists list also draws rounded 64 px covers in 48 px tiles.
  halo_music_ui_screen_show(10);  // Playlists
  settle();
  Snap pl = take_snap();
  int playlists = check_thumb_covers(pl, "playlists", 4);
  logf("// playlist cover tiles found=%d\n", playlists);
  check(playlists == 4, "playlists: expected 4 real cover tiles, found %d", playlists);

  // Hit-test row rhythm through the Music menu: row 0 center -> Artists, row 1 -> Albums.
  // Reference images from the catalogue hooks let us also confirm the right child screen opened.
  halo_music_ui_screen_show(2);  // Artists
  settle();
  Snap ref_artists = take_snap();
  halo_music_ui_screen_show(3);  // Albums
  settle();
  Snap ref_albums = take_snap();
  halo_music_ui_screen_show(1);  // Music menu
  settle();
  tap(180, 120);  // row 0 (88..152)
  int cur = halo_music_ui_screen_current();
  int depth = halo_nav_depth();
  Snap got_artists = take_snap();
  uint64_t diff_a = 0;
  for (int i = 0; i < W * H; i++) diff_a += (got_artists.fb[i] != ref_artists.fb[i]);
  check(depth == 2 && cur == -1, "music menu row0 tap y=120 depth=%d cur=%d expected depth2 normal nav", depth,
        cur);
  check(diff_a == 0, "music menu row0 tap y=120 did not render Artists (fb diff=%llu)", (unsigned long long)diff_a);
  halo_music_ui_screen_show(1);
  settle();
  tap(180, 184);  // row 1 (152..216)
  cur = halo_music_ui_screen_current();
  depth = halo_nav_depth();
  Snap got_albums = take_snap();
  uint64_t diff_b = 0;
  for (int i = 0; i < W * H; i++) diff_b += (got_albums.fb[i] != ref_albums.fb[i]);
  check(depth == 2 && cur == -1, "music menu row1 tap y=184 depth=%d cur=%d expected depth2 normal nav", depth,
        cur);
  check(diff_b == 0, "music menu row1 tap y=184 did not render Albums (fb diff=%llu)", (unsigned long long)diff_b);
}

static void check_settings_slider_rhythm(void) {
  halo_music_ui_screen_show(18);  // Settings
  settle();
  Snap s = take_snap();
  uint16_t press = col_press();
  // Row 0 slider track center y = 88+46 = 134; row 1 center y = 198.
  auto track_center = [&](int expect) -> int {
    int sum = 0, cnt = 0;
    for (int y = expect - 12; y <= expect + 12; y++) {
      for (int x = 310; x <= 330; x++) {
        if (s.fb[y * W + x] == press) {
          sum += y;
          cnt++;
        }
      }
    }
    return cnt ? (int)lroundf((float)sum / cnt) : -1;
  };
  int c0 = track_center(134), c1 = track_center(198);
  logf("// settings slider track centers: %d %d\n", c0, c1);
  check(c0 >= 0 && abs(c0 - 134) <= 2, "settings: brightness slider center y=%d expected 134", c0);
  check(c1 >= 0 && abs(c1 - 198) <= 2, "settings: volume slider center y=%d expected 198", c1);
  if (c0 >= 0 && c1 >= 0) check(abs((c1 - c0) - 64) <= 1, "settings: slider row pitch %d != 64", c1 - c0);
}

static void check_long_text_ellipsis(void) {
  halo_music_ui_screen_show(15);  // Search Results ("rain"), includes very long title
  settle();
  Snap s = take_snap();
  // 5 matching tracks, sorted: Evening Train, Juniper Rain, Rain on Glass,
  // The Longest Drive Home Through the Rain at Midnight, You and the Rain.
  // Row 3 spans y=280..344; title top y=287, 23px line => ink y ~289..312.
  int minx = W, maxx = -1, maxy = -1, px = 0;
  for (int y = 280; y < 344; y++) {
    for (int x = 0; x < W; x++) {
      uint16_t c = s.fb[y * W + x];
      if (!bright(c)) continue;
      // ignore subtitle line (starts around y=323; line 18 top 35 -> 323..346)
      if (y > 319) continue;
      if (x < minx) minx = x;
      if (x > maxx) maxx = x;
      if (y > maxy) maxy = y;
      px++;
    }
  }
  const char *long_title = "The Longest Drive Home Through the Rain at Midnight";
  int raw_w = halo_text_width(inter_23, long_title, 0);
  int fit_w = halo_text_fit_width(inter_23, long_title, 0, 328.0f);
  logf("// long title row3 title ink x=%d..%d y max=%d px=%d raw_w=%d fit_w=%d\n", minx, maxx, maxy, px,
       raw_w, fit_w);
  check(fit_w > 0 && fit_w <= 328, "ellipsis: fit width %d exceeds 328", fit_w);
  check(fit_w < raw_w, "ellipsis: long title not truncated (raw=%d fit=%d)", raw_w, fit_w);
  check(px > 100, "ellipsis: long title row has too little ink (%d px)", px);
  check(minx >= 12 && maxx <= 348, "ellipsis: long title ink x=%d..%d outside margins", minx, maxx);
  // It should use almost all the available width (ellipsis near the right edge), not clip mid-glyph
  // into the margin.
  check(maxx >= 330, "ellipsis: long title ends at x=%d, expected near fit edge 344", maxx);
}

static void cur_check_home(const char *what);

static void check_transport_and_np_back(void) {
  halo_music_ui_test_state("now_playing_paused");
  settle();
  Snap s = take_snap();
  // --- back arrow vs cover separation ---
  int arrow_miny = H, arrow_maxy = -1, arrow_minx = W, arrow_maxx = -1;
  for (int y = 32; y < 88; y++) {
    for (int x = 0; x < 56; x++) {
      if (bright(s.fb[y * W + x])) {
        if (y < arrow_miny) arrow_miny = y;
        if (y > arrow_maxy) arrow_maxy = y;
        if (x < arrow_minx) arrow_minx = x;
        if (x > arrow_maxx) arrow_maxx = x;
      }
    }
  }
  uint16_t surf = col_surf();
  int surf_in_header = 0;
  for (int y = 32; y < 88; y++) {
    for (int x = 0; x < W; x++)
      if (s.fb[y * W + x] == surf) surf_in_header++;
  }
  ArtBox cover = art_bbox(s, 60, 88, 300, 292);
  logf("// NP back arrow bbox x=%d..%d y=%d..%d; cover art bbox x=%d..%d y=%d..%d art_px=%llu; "
       "header surf px=%d\n",
       arrow_minx, arrow_maxx, arrow_miny, arrow_maxy, cover.minx, cover.maxx, cover.miny, cover.maxy,
       (unsigned long long)cover.px, surf_in_header);
  check(arrow_maxy >= 0 && cover.px > 10000, "NP: arrow or cover missing (arrow maxy=%d cover art px=%llu)",
        arrow_maxy, (unsigned long long)cover.px);
  check(arrow_maxy < cover.miny, "NP: back arrow (maxy=%d) overlaps/touches cover (miny=%d)", arrow_maxy,
        cover.miny);
  check(cover.miny >= 90 && cover.miny <= 94, "NP: cover top y=%d expected ~90 (below header y88)", cover.miny);
  check(abs(cover.minx - 80) <= 1 && abs(cover.maxx - 279) <= 1, "NP: cover x bbox %d..%d expected 80..279",
        cover.minx, cover.maxx);
  check(abs(cover.width() - 200) <= 2, "NP: cover width %d expected ~200", cover.width());
  check(abs(cover.height() - 200) <= 2, "NP: cover height %d expected ~200", cover.height());
  check(surf_in_header == 0, "NP: cover/surface pixels inside header y32..87 (%d px)", surf_in_header);
  check_rounded_box(s, cover, 4, "NP cover", "NP");

  // Cover art must change when the track changes, while keeping the rounded tile.
  hui_playback cpb0, cpb1;
  hui_get_playback(&cpb0);
  Snap before_change = take_snap();
  hui_next();
  settle();
  hui_get_playback(&cpb1);
  Snap after_change = take_snap();
  uint32_t cover_diff = 0;
  for (int y = cover.miny; y <= cover.maxy; y++)
    for (int x = cover.minx; x <= cover.maxx; x++)
      cover_diff += (before_change.fb[y * W + x] != after_change.fb[y * W + x]);
  ArtBox cover2 = art_bbox(after_change, 60, 88, 300, 292);
  logf("// NP cover track change %u -> %u cover_diff=%u new bbox x=%d..%d y=%d..%d\n",
       (unsigned)cpb0.track_id, (unsigned)cpb1.track_id, cover_diff, cover2.minx, cover2.maxx, cover2.miny,
       cover2.maxy);
  check(cpb1.track_id != cpb0.track_id, "NP cover: next did not change track (%u)", (unsigned)cpb1.track_id);
  check(cover_diff > 5000, "NP cover: art did not change on track change (%u px)", cover_diff);
  check(cover2.px > 10000 && abs(cover2.width() - 200) <= 2 && abs(cover2.height() - 200) <= 2,
        "NP cover: changed track tile bbox %dx%d art_px=%llu", cover2.width(), cover2.height(),
        (unsigned long long)cover2.px);
  check_rounded_box(after_change, cover2, 4, "NP cover after track change", "NP");

  // --- transport icon geometry ---
  uint16_t acc = col_accent();
  int acc_minx = W, acc_maxx = -1, acc_miny = H, acc_maxy = -1, acc_px = 0;
  for (int y = 395; y < 480; y++) {
    for (int x = 130; x < 230; x++) {
      if (s.fb[y * W + x] == acc) {
        if (x < acc_minx) acc_minx = x;
        if (x > acc_maxx) acc_maxx = x;
        if (y < acc_miny) acc_miny = y;
        if (y > acc_maxy) acc_maxy = y;
        acc_px++;
      }
    }
  }
  logf("// NP centre play/pause accent bbox x=%d..%d y=%d..%d px=%d\n", acc_minx, acc_maxx, acc_miny, acc_maxy,
       acc_px);
  check(acc_px > 80, "NP: centre play/pause accent icon missing (%d px)", acc_px);
  if (acc_px > 0) {
    int cx = (acc_minx + acc_maxx) / 2, cy = (acc_miny + acc_maxy) / 2;
    check(abs(cx - 180) <= 2 && abs(cy - 438) <= 2, "NP: play icon center (%d,%d) expected (180,438)", cx, cy);
    check(acc_maxx - acc_minx <= 40 && acc_maxy - acc_miny <= 40, "NP: play icon bbox too large %dx%d",
          acc_maxx - acc_minx + 1, acc_maxy - acc_miny + 1);
  }
  // Prev/next icons (COL_TEXT) in their regions around (84,438) and (276,438)
  auto icon_center = [&](int x0, int x1, uint16_t col, int &cx, int &cy, int &px) {
    int minx = W, maxx = -1, miny = H, maxy = -1;
    px = 0;
    for (int y = 395; y < 480; y++) {
      for (int x = x0; x < x1; x++) {
        if (s.fb[y * W + x] == col) {
          if (x < minx) minx = x;
          if (x > maxx) maxx = x;
          if (y < miny) miny = y;
          if (y > maxy) maxy = y;
          px++;
        }
      }
    }
    cx = px ? (minx + maxx) / 2 : -1;
    cy = px ? (miny + maxy) / 2 : -1;
  };
  int pcx, pcy, ppx, ncx, ncy, npx;
  icon_center(40, 130, col_text(), pcx, pcy, ppx);
  icon_center(230, 320, col_text(), ncx, ncy, npx);
  logf("// NP prev center=(%d,%d) px=%d next center=(%d,%d) px=%d\n", pcx, pcy, ppx, ncx, ncy, npx);
  check(ppx > 40 && abs(pcx - 84) <= 3 && abs(pcy - 438) <= 3, "NP: prev icon center (%d,%d) px=%d", pcx, pcy, ppx);
  check(npx > 40 && abs(ncx - 276) <= 3 && abs(ncy - 438) <= 3, "NP: next icon center (%d,%d) px=%d", ncx, ncy, npx);

  // --- hit box sizes / actions (72 px prev/next, 80 px play) ---
  hui_playback pb0, pb1;
  hui_get_playback(&pb0);
  // play/pause center toggles
  halo_music_ui_test_state("now_playing_playing");
  settle();
  hui_get_playback(&pb0);
  check(pb0.state == HUI_ENG_PLAYING, "NP transport: expected playing state, got %d", (int)pb0.state);
  tap(180, 438);
  hui_get_playback(&pb1);
  check(pb1.state == HUI_ENG_PAUSED, "NP transport: tap play center did not pause (state=%d)", (int)pb1.state);
  tap(180, 438);
  hui_get_playback(&pb1);
  check(pb1.state == HUI_ENG_PLAYING, "NP transport: second tap did not play (state=%d)", (int)pb1.state);
  // 80px play box: y=477 inside (438+40 exclusive -> 478), y=479 outside
  tap(180, 477);
  hui_get_playback(&pb1);
  check(pb1.state == HUI_ENG_PAUSED, "NP transport: tap (180,477) inside 80px play box did not pause");
  tap(180, 438);  // resume playing
  tap(180, 479);
  hui_get_playback(&pb1);
  check(pb1.state == HUI_ENG_PLAYING, "NP transport: tap (180,479) outside play box acted (state=%d)",
        (int)pb1.state);
  // next at center
  hui_playback before, after;
  hui_get_playback(&before);
  tap(276, 438);
  hui_get_playback(&after);
  check(after.track_id != before.track_id, "NP transport: tap next center did not change track (%u -> %u)",
        (unsigned)before.track_id, (unsigned)after.track_id);
  // prev at x=245 (inside 72px box: 276-36=240) and outside at x=239
  before = after;
  tap(245, 438);
  hui_get_playback(&after);
  check(after.track_id != before.track_id, "NP transport: tap x=245 inside 72px next box did not act");
  before = after;
  tap(239, 438);
  hui_get_playback(&after);
  check(after.track_id == before.track_id, "NP transport: tap x=239 outside 72px next box acted");
  // prev (84 +/- 36): x=49 inside, x=47 outside
  before = after;
  tap(49, 438);
  hui_get_playback(&after);
  check(after.track_id != before.track_id, "NP transport: tap x=49 inside 72px prev box did not act");
  before = after;
  tap(47, 438);
  hui_get_playback(&after);
  check(after.track_id == before.track_id, "NP transport: tap x=47 outside 72px prev box acted");

  // back arrow tap returns home
  halo_music_ui_test_state("now_playing_paused");
  settle();
  tap(28, 60);
  cur_check_home("NP back arrow");
}

static void cur_check_home(const char *what) {
  int cur = halo_music_ui_screen_current();
  check(cur == 0, "%s: expected Home(0) after back, got %d", what, cur);
}

static void check_disabled_states(void) {
  hui_caps caps;
  hui_get_caps(&caps);
  check(caps.bt == 0 && caps.wifi == 0 && caps.usb_storage == 0 && caps.usb_dac == 0 && caps.usb_charge == 0,
        "caps: expected BT/WiFi/USB unavailable");
  check(caps.dsd_dop == 0 && caps.dsd_native == 0, "caps: expected DoP/native DSD unavailable");
  check(hui_setting_get(HUI_SET_USB_MODE) == HUI_VALUE_INVALID, "setting USB mode should be invalid/disabled");
  check(hui_setting_get(HUI_SET_BT_ON) == HUI_VALUE_INVALID, "setting BT should be invalid/disabled");
  check(hui_setting_get(HUI_SET_WIFI_ON) == HUI_VALUE_INVALID, "setting WiFi should be invalid/disabled");

  auto dim_only_rows = [&](const char *label, const Snap &s, int y0, int y1) -> int {
    int over = 0;
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < W; x++) {
        uint16_t c = s.fb[y * W + x];
        if (c && maxch(c) > 135) over++;
      }
    check(over == 0, "%s: %d bright/non-dim pixels in disabled rows y=%d..%d (expected COL_DIM only)", label, over,
          y0, y1);
    return over;
  };

  // BT / WiFi / USB screens: single disabled info row y=88..152
  int bt_before = halo_music_ui_screen_show(30);
  settle();
  Snap bt = take_snap();
  dim_only_rows("Bluetooth screen", bt, 88, 152);
  int bt_dim = 0;
  for (int y = 88; y < 152; y++)
    for (int x = 0; x < W; x++)
      if (bt.fb[y * W + x] == col_dim()) bt_dim++;
  check(bt_dim > 100, "Bluetooth screen: dim pixels=%d expected visible disabled text", bt_dim);
  tap(180, 120);
  check(halo_music_ui_screen_current() == 30, "Bluetooth disabled row tap navigated away (cur=%d)",
        halo_music_ui_screen_current());

  halo_music_ui_screen_show(31);
  settle();
  Snap wifi = take_snap();
  dim_only_rows("Wi-Fi screen", wifi, 88, 152);
  tap(180, 120);
  check(halo_music_ui_screen_current() == 31, "Wi-Fi disabled row tap navigated away (cur=%d)",
        halo_music_ui_screen_current());

  halo_music_ui_screen_show(29);
  settle();
  Snap usb = take_snap();
  dim_only_rows("USB Mode screen", usb, 88, 152);
  tap(180, 120);
  check(halo_music_ui_screen_current() == 29, "USB disabled row tap navigated away (cur=%d)",
        halo_music_ui_screen_current());
  check(hui_setting_get(HUI_SET_USB_MODE) == HUI_VALUE_INVALID, "USB mode setting changed after disabled tap");

  // DSD Mode: row 0 Convert to PCM active, rows 1..2 DoP/Native disabled, row 3 note.
  halo_music_ui_screen_show(20);
  settle();
  Snap dsd = take_snap();
  dim_only_rows("DSD disabled options", dsd, 152, 280);
  // Row 0 active option should have accent/blue check icon / bright text.
  int row0_bright = 0, row0_blue = 0;
  for (int y = 88; y < 152; y++)
    for (int x = 0; x < W; x++) {
      uint16_t c = dsd.fb[y * W + x];
      if (bright(c)) row0_bright++;
      if (maxch(c) >= 150 && b8of(c) > r8of(c) + 40) row0_blue++;
    }
  check(row0_bright > 50 && row0_blue > 10, "DSD row0 active option not visible (bright=%d blue=%d)",
        row0_bright, row0_blue);
  // Tap disabled options: setting stays Convert to PCM (0), screen stays open.
  int32_t dsd_before = hui_setting_get(HUI_SET_DSD_MODE);
  tap(180, 184);
  check(halo_music_ui_screen_current() == 20, "DSD disabled option tap closed screen (cur=%d)",
        halo_music_ui_screen_current());
  check(hui_setting_get(HUI_SET_DSD_MODE) == dsd_before, "DSD disabled option tap changed setting (%d -> %d)",
        (int)dsd_before, (int)hui_setting_get(HUI_SET_DSD_MODE));
  tap(180, 248);
  check(halo_music_ui_screen_current() == 20, "DSD disabled option 2 tap closed screen");
  check(hui_setting_get(HUI_SET_DSD_MODE) == dsd_before, "DSD disabled option 2 tap changed setting");
  // Also test named disabled_* aliases map correctly.
  check(halo_music_ui_test_state("disabled_bt") == 0 && halo_music_ui_screen_current() == 30,
        "disabled_bt alias wrong screen");
  check(halo_music_ui_test_state("disabled_wifi") == 0 && halo_music_ui_screen_current() == 31,
        "disabled_wifi alias wrong screen");
  check(halo_music_ui_test_state("disabled_usb") == 0 && halo_music_ui_screen_current() == 29,
        "disabled_usb alias wrong screen");
  check(halo_music_ui_test_state("disabled_dsd") == 0 && halo_music_ui_screen_current() == 20,
        "disabled_dsd alias wrong screen");
}

static void check_settings_scrolled(void) {
  halo_music_ui_screen_show(18);
  settle();
  int first_bright = -1;
  Snap s;
  std::vector<std::pair<int, int>> clusters;
  for (int attempt = 0; attempt < 6 && first_bright < 0; attempt++) {
    s = take_snap();
    first_bright = -1;
    for (int y = 88; y < H && first_bright < 0; y++)
      for (int x = 16; x < 345; x++)
        if (bright(s.fb[y * W + x])) {
          first_bright = y;
          break;
        }
    if (first_bright >= 280) break;  // at least ~3 rows of disabled-only content at the top
    first_bright = -1;
    drag(180, 420, 180, 120, 12);
  }
  // Find non-background ink clusters in the dim band (title/sub lines of disabled rows).
  int in_cluster = 0, cs = 0;
  for (int y = 88; y < (first_bright > 0 ? first_bright : H); y++) {
    bool any = false;
    for (int x = 16; x < 345; x++)
      if (s.fb[y * W + x] != 0) {
        any = true;
        break;
      }
    if (any) {
      if (!in_cluster) cs = y, in_cluster = 1;
    } else if (in_cluster) {
      clusters.push_back({cs, y - 1});
      in_cluster = 0;
    }
  }
  if (in_cluster) clusters.push_back({cs, (first_bright > 0 ? first_bright : H) - 1});
  logf("// settings scrolled: first_bright=%d ink_clusters=%zu\n", first_bright, clusters.size());
  for (auto &c : clusters) logf("//   cluster y=%d..%d\n", c.first, c.second);
  check(first_bright >= 280, "settings: disabled-row band not found (first bright y=%d)", first_bright);
  check(clusters.size() >= 6, "settings: expected 3 disabled two-line rows (>=6 ink clusters), got %zu",
        clusters.size());
  if (first_bright < 0 || clusters.size() < 6) return;
  // No bright pixels above first_bright; exact dim present.
  int over = 0, dim_px = 0;
  for (int y = 88; y < first_bright; y++)
    for (int x = 16; x < 345; x++) {
      uint16_t c = s.fb[y * W + x];
      if (c && maxch(c) > 135) over++;
      if (c == col_dim()) dim_px++;
    }
  check(over == 0, "settings scrolled: %d bright pixels in disabled band before y=%d", over, first_bright);
  check(dim_px > 200, "settings scrolled: dim pixels in disabled band=%d", dim_px);
  // Title clusters (indices 0,2,4 for the 3 two-line rows) are 64 px apart.
  int t0 = clusters[0].first, t1 = clusters[2].first, t2 = clusters[4].first;
  check(abs((t1 - t0) - 64) <= 1 && abs((t2 - t1) - 64) <= 1,
        "settings scrolled: disabled row rhythm %d,%d expected 64", t1 - t0, t2 - t1);
  EdgeInfo e = analyze_edges(s, true);
  check(e.border_nonblack == 0, "settings scrolled: border pixels=%llu",
        (unsigned long long)e.border_nonblack);
  check(e.arrow_px >= 20 && e.title_px >= 30, "settings scrolled: header missing arrow=%d title=%d",
        e.arrow_px, e.title_px);
  save_png(g_out + "/settings_scrolled.png", s.fb);
  // Tap the middle disabled row (between its title ink start and subtitle ink end).
  int ymid = (clusters[2].first + clusters[3].second) / 2;
  tap(180, ymid);
  check(halo_music_ui_screen_current() == 18 && halo_nav_depth() == 1,
        "settings scrolled: disabled row tap navigated (cur=%d depth=%d)", halo_music_ui_screen_current(),
        halo_nav_depth());
  Snap after = take_snap();
  uint64_t diff = 0;
  for (int i = 0; i < W * H; i++) diff += (after.fb[i] != s.fb[i]);
  check(diff == 0, "settings scrolled: disabled row tap changed screen (%llu px)", (unsigned long long)diff);
}

static void check_search_interaction(void) {
  halo_music_ui_screen_show(15);  // Search Results reference ("rain")
  settle();
  Snap ref = take_snap();
  halo_music_ui_screen_show(14);  // Search keyboard
  settle();
  Snap blank = take_snap();
  // Type R, A, I, N on the 6x5 keyboard (keys 17, 0, 8, 13).
  const int keys[4][2] = {{330, 320}, {30, 192}, {150, 256}, {90, 320}};
  for (int i = 0; i < 4; i++) tap(keys[i][0], keys[i][1]);
  Snap typed = take_snap();
  save_png(g_out + "/search_typed.png", typed.fb);
  uint64_t fdiff = 0;
  for (int y = 98; y < 150; y++)
    for (int x = 16; x < 344; x++) fdiff += (blank.fb[y * W + x] != typed.fb[y * W + x]);
  check(fdiff > 50, "search: typing 'rain' did not change the search field (%llu px)",
        (unsigned long long)fdiff);
  tap(330, 448);  // GO key
  int depth = halo_nav_depth();
  int cur = halo_music_ui_screen_current();
  Snap got = take_snap();
  uint64_t rdiff = 0;
  for (int i = 0; i < W * H; i++) rdiff += (got.fb[i] != ref.fb[i]);
  check(depth == 2 && cur == -1, "search: GO opened depth=%d cur=%d expected normal-nav results depth2", depth,
        cur);
  check(rdiff == 0, "search: GO results differ from catalogue Search Results screen (%llu px)",
        (unsigned long long)rdiff);
  DamageRes d = damage_check();
  check(d.shadow_diff == 0 && d.fb_diff == 0, "search: results damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
}

static void check_all_pairs(void) {
  int pairs = 0;
  uint64_t total_shadow = 0, total_fb = 0;
  for (int i = 0; i < 38; i++) {
    halo_music_ui_screen_show(i);
    settle();
    for (int j = 0; j < 38; j++) {
      if (j == i) continue;
      halo_music_ui_screen_show(j);
      settle();
      DamageRes d = damage_check();
      if (d.shadow_diff || d.fb_diff)
        check(false, "pair %d -> %d (%s -> %s): damage mismatch shadow=%llu fb=%llu first=(%d,%d)", i, j,
              halo_music_ui_screen_name(i) ? halo_music_ui_screen_name(i) : "?",
              halo_music_ui_screen_name(j) ? halo_music_ui_screen_name(j) : "?",
              (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff, d.fx, d.fy);
      total_shadow += d.shadow_diff;
      total_fb += d.fb_diff;
      pairs++;
    }
  }
  logf("all_pairs=%d total_shadow_mismatch=%llu total_fb_mismatch=%llu\n", pairs,
       (unsigned long long)total_shadow, (unsigned long long)total_fb);
  check(pairs == 38 * 37 && total_shadow == 0 && total_fb == 0, "all-pairs damage failed (%d pairs, %llu/%llu)",
        pairs, (unsigned long long)total_shadow, (unsigned long long)total_fb);
}

static void check_diagnostics(void) {
  // ---- unavailable sysfs fixture ---------------------------------------
  set_diag_missing();
  halo_music_ui_screen_show(37);
  settle();
  // Let diagnostics poll once more after the window; still missing paths.
  advance_frames(20);
  settle();
  Snap miss = take_snap();
  save_png(g_out + "/diag_unavailable.png", miss.fb);
  // Rows 0..3 (Battery, Voltage, Memory, CPU) must be visibly dim (no bright text).
  int over = 0;
  for (int y = 88; y < 88 + 4 * 64; y++)
    for (int x = 0; x < W; x++) {
      uint16_t c = miss.fb[y * W + x];
      if (c && maxch(c) > 135) over++;
    }
  HaloDiagnostics md;
  halo_diag_read(&md);
  logf("diag unavailable: battery_ok=%d mem_ok=%d cpu_ok=%d fps_ok=%d stats_ok=%d disp_ok=%d bright_in_rows0..3=%d\n",
       (int)md.battery_ok, (int)md.mem_ok, (int)md.cpu_ok, (int)md.fps_ok, (int)md.stats_ok,
       (int)md.display_stats_ok, over);
  check(!md.battery_ok && !md.mem_ok, "diag unavailable: battery/mem should be unavailable");
  check(over == 0, "diag unavailable: rows 0..3 have %d bright pixels (expected dim/unavailable)", over);
  int dim_px = 0;
  for (int y = 88; y < 88 + 5 * 64; y++)
    for (int x = 0; x < W; x++)
      if (miss.fb[y * W + x] == col_dim()) dim_px++;
  check(dim_px > 200, "diag unavailable: dim pixels=%d expected visible 'unavailable' rows", dim_px);
  // Status bar battery area should show "--"/empty icon; record pixels for diff.
  int mr = 0, mg = 0, mb = 0;
  for (int y = 0; y < 32; y++)
    for (int x = 285; x < 350; x++) {
      uint16_t c = miss.fb[y * W + x];
      mr += r8of(c);
      mg += g8of(c);
      mb += b8of(c);
    }

  // ---- populated fixture (Linux 3.10 meminfo, advancing /proc/stat) -----
  write_stat_fixture(0);
  set_diag_full();
  HaloDiagClock dc = {cb_mono_us, cb_realtime_sec};
  halo_diag_set_clock(&dc);
  g_stat_live = true;  // /proc/stat advances every frame (28% busy) so any 200ms window sees a valid delta
  halo_music_ui_screen_show(37);  // slot_enter resets + primes diagnostics
  settle();
  advance_frames(25);
  settle();
  Snap full = take_snap();
  save_png(g_out + "/diag_fixture.png", full.fb);
  HaloDiagnostics fd;
  halo_diag_read(&fd);
  char fb_pct[32], fb_mv[32], fb_mem[64], fb_cpu[32], fb_fps[32], fb_up[32], fb_clk[32], fb_load[64];
  halo_diag_format_percent(fb_pct, sizeof fb_pct, fd.battery_percent_ok, fd.battery_percent);
  halo_diag_format_voltage(fb_mv, sizeof fb_mv, fd.battery_mv_ok, fd.battery_mv);
  halo_diag_format_mem(fb_mem, sizeof fb_mem, &fd);
  halo_diag_format_cpu(fb_cpu, sizeof fb_cpu, &fd);
  halo_diag_format_fps(fb_fps, sizeof fb_fps, &fd);
  halo_diag_format_uptime(fb_up, sizeof fb_up, &fd);
  halo_diag_format_clock(fb_clk, sizeof fb_clk, &fd);
  halo_diag_format_load(fb_load, sizeof fb_load, &fd);
  logf("diag fixture: battery=%d%%/%d mV/%s charge=%d usb=%d vbus=%d mem_ok=%d used=%d pct=%d cpu_ok=%d cpu=%s "
       "fps_ok=%d fps=%s stats_ok=%d disp_ok=%d up=%s clock=%s load=%s\n",
       fd.battery_percent, fd.battery_mv, fd.battery_status, (int)fd.battery_charging, (int)fd.usb_online,
       fd.vbus_mv, (int)fd.mem_ok, fd.mem_used_kb, fd.mem_used_pct, (int)fd.cpu_ok, fb_cpu, (int)fd.fps_ok,
       fb_fps, (int)fd.stats_ok, (int)fd.display_stats_ok, fb_up, fb_clk, fb_load);
  check(fd.battery_percent_ok && fd.battery_percent == 87, "diag fixture: battery percent %d", fd.battery_percent);
  check(fd.battery_mv_ok && fd.battery_mv == 4020, "diag fixture: battery mv %u", fd.battery_mv);
  check(strcmp(fd.battery_status, "Charging") == 0 && fd.battery_charging, "diag fixture: status '%s' charging=%d",
        fd.battery_status, (int)fd.battery_charging);
  check(fd.usb_online_ok && fd.usb_online && fd.vbus_ok && fd.vbus_mv == 5000, "diag fixture: usb/vbus wrong");
  check(fd.mem_ok && fd.mem_used_pct == 49 && fd.mem_total_kb == 57242, "diag fixture: mem total=%u pct=%u",
        fd.mem_total_kb, fd.mem_used_pct);
  check(fd.cpu_ok && fd.cpu_percent > 20.0f && fd.cpu_percent < 40.0f, "diag fixture: cpu ok=%d percent %.1f",
        (int)fd.cpu_ok, (double)fd.cpu_percent);
  check(fd.stats_ok && fd.display_stats_ok && fd.fps_ok, "diag fixture: stats/display/fps flags wrong");
  check(fd.uptime_ok && fd.clock_ok, "diag fixture: uptime/clock flags wrong");
  check(strcmp(fb_pct, "87%") == 0, "diag format percent='%s'", fb_pct);
  check(strcmp(fb_mv, "4.02 V") == 0, "diag format voltage='%s'", fb_mv);
  check(strstr(fb_mem, "27.6") != nullptr && strstr(fb_mem, "55.9") != nullptr, "diag format mem='%s'", fb_mem);
  check(strcmp(fb_cpu, "unavailable") != 0, "diag format cpu='%s'", fb_cpu);
  check(strcmp(fb_fps, "unavailable") != 0, "diag format fps='%s'", fb_fps);
  check(strstr(fb_up, "1h") != nullptr, "diag format uptime='%s'", fb_up);
  // Rendered rows 0..5 should have bright enabled text (at least titles/value).
  int bright_rows = 0;
  for (int r = 0; r < 6; r++) {
    int b = 0;
    for (int y = 88 + r * 64; y < 88 + (r + 1) * 64 && y < H; y++)
      for (int x = 0; x < W; x++)
        if (bright(full.fb[y * W + x])) b++;
    if (b > 40) bright_rows++;
  }
  check(bright_rows == 6, "diag fixture: only %d/6 visible rows have bright enabled text", bright_rows);
  // Battery status-bar region changed from unavailable to 87% + icon.
  int fr = 0, fg = 0, fbl = 0;
  for (int y = 0; y < 32; y++)
    for (int x = 285; x < 350; x++) {
      uint16_t c = full.fb[y * W + x];
      fr += r8of(c);
      fg += g8of(c);
      fbl += b8of(c);
    }
  int status_diff = abs(fr - mr) + abs(fg - mg) + abs(fbl - mb);
  check(status_diff > 1000, "diag fixture: status bar battery area did not change (diff=%d)", status_diff);
  // Scroll to the lower diagnostics rows (Present, Uptime) and capture/check.
  drag(180, 420, 180, 170, 12);
  Snap sc = take_snap();
  save_png(g_out + "/diag_fixture_scrolled.png", sc.fb);
  int lower_bright = 0;
  for (int y = 88; y < H; y++)
    for (int x = 0; x < W; x++)
      if (bright(sc.fb[y * W + x])) lower_bright++;
  check(lower_bright > 150, "diag scrolled: lower rows look empty (bright=%d)", lower_bright);
  EdgeInfo se = analyze_edges(sc, true);
  check(se.border_nonblack == 0 && se.arrow_px >= 20 && se.title_px >= 30,
        "diag scrolled: edge/header failed border=%llu arrow=%d title=%d",
        (unsigned long long)se.border_nonblack, se.arrow_px, se.title_px);
  g_stat_live = false;
  // Keep display back at sane state for later tests.
  set_diag_missing();
}

static void check_no_stale_damage_sequence(void) {
  // 1) all catalogue screens in order; show() switches directly from previous screen.
  for (int i = 0; i < 38; i++) {
    halo_music_ui_screen_show(i);
    settle();
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0,
          "sequential switch -> %d (%s): damage mismatch shadow=%llu fb=%llu first=(%d,%d)", i,
          halo_music_ui_screen_name(i) ? halo_music_ui_screen_name(i) : "?", (unsigned long long)d.shadow_diff,
          (unsigned long long)d.fb_diff, d.fx, d.fy);
  }
  // 2) every non-home screen -> tap header back arrow -> Home; check home is clean and correct.
  for (int i = 1; i < 38; i++) {
    halo_music_ui_screen_show(i);
    settle();
    int before_cur = halo_music_ui_screen_current();
    check(before_cur == i, "back/home %d: show current=%d", i, before_cur);
    tap(28, 60);
    int cur = halo_music_ui_screen_current();
    check(cur == 0, "back/home from %d (%s): tap (28,60) -> cur=%d expected Home(0)", i,
          halo_music_ui_screen_name(i) ? halo_music_ui_screen_name(i) : "?", cur);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0,
          "back/home from %d -> Home: damage mismatch shadow=%llu fb=%llu first=(%d,%d)", i,
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff, d.fx, d.fy);
    IdleRes idle = idle_frames(20);
    check(idle.bands == 0 && idle.presents == 0, "back/home from %d -> Home: idle not clean d=%u p=%u", i,
          idle.dirty_frames, idle.presents);
  }
  // 3) reverse order across screens (covers opposite direction stale regions).
  for (int i = 36; i >= 0; i--) {
    halo_music_ui_screen_show(i);
    settle();
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0,
          "reverse switch -> %d (%s): damage mismatch shadow=%llu fb=%llu", i,
          halo_music_ui_screen_name(i) ? halo_music_ui_screen_name(i) : "?",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }
}

// ---------------------------------------------------------------------------
// Round-3 rendering / geometry checks (real covers, EQ centre, sheet, lyrics,
// diagnostics Buttons/LED/SD, status bar, draggable progress)
// ---------------------------------------------------------------------------
struct SliderStats {
  int track_px = 0;
  int knob_x = -1;
  int acc_minx = W, acc_maxx = -1;
  int acc_total = 0, acc_left = 0, acc_right = 0;
  int tick_dim = 0;
};

static SliderStats eq_slider_stats(const Snap &s, int by) {
  SliderStats st;
  uint16_t accent = col_accent();
  uint16_t text = col_text();
  uint16_t dim = col_dim();
  int kmin = W, kmax = -1;
  for (int y = by - 4; y <= by + 4; y++) {
    for (int x = 16; x <= 344; x++) {
      uint16_t c = s.fb[y * W + x];
      if (y == by && (c == col_press() || c == accent)) st.track_px++;
      if (c == text) {
        if (x < kmin) kmin = x;
        if (x > kmax) kmax = x;
      }
      if (c == accent) {
        st.acc_total++;
        if (x < 178) st.acc_left++;
        if (x > 182) st.acc_right++;
        if (x < st.acc_minx) st.acc_minx = x;
        if (x > st.acc_maxx) st.acc_maxx = x;
      }
    }
  }
  if (kmax >= kmin) st.knob_x = (kmin + kmax) / 2;
  for (int y = by - 12; y <= by + 12; y++)
    for (int x = 178; x <= 182; x++)
      if (s.fb[y * W + x] == dim) st.tick_dim++;
  return st;
}

static void check_status_bar_title_hidden(void) {
  auto title_px = [&](const Snap &s) -> int {
    int n = 0;
    for (int y = 4; y < 29; y++)
      for (int x = 28; x < 250; x++)
        if (s.fb[y * W + x] != 0) n++;
    return n;
  };
  auto batt_px = [&](const Snap &s) -> int {
    int n = 0;
    for (int y = 4; y < 29; y++)
      for (int x = 280; x < 352; x++)
        if (s.fb[y * W + x] != 0) n++;
    return n;
  };

  halo_music_ui_test_state("now_playing_paused");
  settle();
  Snap np = take_snap();
  int t_np = title_px(np), b_np = batt_px(np);
  logf("// NP status bar: title_px=%d battery_px=%d\n", t_np, b_np);
  check(t_np == 0, "NP status bar: repeated song title still drawn (%d px in x28..249,y4..28)", t_np);
  check(b_np > 20, "NP status bar: battery/state area missing (%d px)", b_np);

  static const char *const panels[4] = {"now_playing_playing", "now_playing_strip",
                                        "now_playing_lyrics", "now_playing_queue"};
  for (int i = 0; i < 4; i++) {
    int rc = halo_music_ui_test_state(panels[i]);
    check(rc == 0, "status bar: test_state(%s) rc=%d", panels[i], rc);
    settle();
    Snap s = take_snap();
    int t = title_px(s);
    check(t == 0, "%s: status bar song title not hidden (%d px)", panels[i], t);
    check(batt_px(s) > 20, "%s: status bar battery area missing", panels[i]);
  }

  // Reference: a non-Now-Playing screen while the same track is active still shows
  // the playing song title in the status bar.
  halo_music_ui_screen_show(18);  // Settings
  settle();
  Snap ref = take_snap();
  int t_ref = title_px(ref);
  logf("// Settings status bar title_px=%d\n", t_ref);
  check(t_ref >= 200, "status bar reference: Settings should still show playing title (%d px)", t_ref);
}

static void check_draggable_progress(void) {
  halo_music_ui_test_state("now_playing_paused");
  settle();
  hui_pause();
  settle();
  hui_playback pb0;
  hui_get_playback(&pb0);
  int64_t expect = (int64_t)lroundf((250.0f - 16.0f) / 328.0f * (float)pb0.duration_ms);
  drag(100, 366, 250, 366, 10, true);
  settle();
  hui_playback pb1;
  hui_get_playback(&pb1);
  logf("// progress drag: seek old=%lld new=%lld expect=%lld dur=%d track=%u->%u state=%d->%d\n",
       (long long)pb0.position_ms, (long long)pb1.position_ms, (long long)expect, pb0.duration_ms,
       (unsigned)pb0.track_id, (unsigned)pb1.track_id, (int)pb0.state, (int)pb1.state);
  check(llabs((long long)pb1.position_ms - (long long)expect) <= 100,
        "progress drag: position %lld expected %lld (dur %d)", (long long)pb1.position_ms,
        (long long)expect, pb0.duration_ms);
  check(pb1.track_id == pb0.track_id, "progress drag: track changed %u -> %u", (unsigned)pb0.track_id,
        (unsigned)pb1.track_id);
  check(pb1.state == pb0.state, "progress drag: play state changed %d -> %d", (int)pb0.state,
        (int)pb1.state);
  check(halo_music_ui_screen_current() == 17, "progress drag: left Now Playing (cur=%d)",
        halo_music_ui_screen_current());

  Snap s = take_snap();
  int aminx = W, amaxx = -1;
  for (int y = 362; y <= 370; y++)
    for (int x = 16; x <= 344; x++)
      if (s.fb[y * W + x] == col_accent()) {
        if (x < aminx) aminx = x;
        if (x > amaxx) amaxx = x;
      }
  int expect_x = 16 + (int)floorf((float)pb1.position_ms / (float)pb0.duration_ms * 328.0f + 0.5f);
  logf("// progress bar accent x=%d..%d expect right=%d\n", aminx, amaxx, expect_x);
  check(amaxx >= 0 && abs(amaxx - expect_x) <= 3,
        "progress drag: bar fill end x=%d expected ~%d", amaxx, expect_x);
}

static void open_sheet_paused(void) {
  halo_music_ui_test_state("now_playing_strip");
  hui_pause();
  settle();
}

static int surface_px_region(const Snap &s, int x0, int y0, int x1, int y1) {
  int n = 0;
  uint16_t surface = col_surf();
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++)
      if (s.fb[y * W + x] == surface) n++;
  return n;
}

static void check_cover_sheet(void) {
  // Use a track that has lyrics so the Lyrics button is fully enabled.
  halo_music_ui_test_state("now_playing_lyrics");
  hui_pause();
  settle();
  open_sheet_paused();
  Snap sheet = take_snap();
  save_png(g_out + "/cover_sheet.png", sheet.fb);

  ArtBox panel = color_bbox(sheet, col_surf(), 0, 88, W, 300);
  logf("// sheet panel surface bbox x=%d..%d y=%d..%d px=%llu\n", panel.minx, panel.maxx, panel.miny,
       panel.maxy, (unsigned long long)panel.px);
  check(panel.px > 40000, "sheet: panel surface missing (%llu px)", (unsigned long long)panel.px);
  check(abs(panel.minx - 16) <= 1 && abs(panel.maxx - 343) <= 1, "sheet: panel x bbox %d..%d expected 16..343",
        panel.minx, panel.maxx);
  check(abs(panel.miny - 88) <= 1 && abs(panel.maxy - 289) <= 1, "sheet: panel y bbox %d..%d expected 88..289",
        panel.miny, panel.maxy);

  static const int cx[4] = {57, 139, 221, 303};
  static const char *const labels[4] = {"shuffle", "repeat", "heart", "lyrics"};
  uint16_t surface = col_surf();
  for (int i = 0; i < 4; i++) {
    int icon_ink = 0, label_ink = 0;
    for (int y = 114; y < 152; y++)
      for (int x = cx[i] - 24; x <= cx[i] + 24; x++) {
        uint16_t c = sheet.fb[y * W + x];
        if (c != 0 && c != surface) icon_ink++;
      }
    for (int y = 162; y < 190; y++)
      for (int x = cx[i] - 30; x <= cx[i] + 30; x++)
        if (bright(sheet.fb[y * W + x])) label_ink++;
    logf("// sheet button %s cx=%d icon_ink=%d label_ink=%d\n", labels[i], cx[i], icon_ink, label_ink);
    check(icon_ink > 20, "sheet: %s icon missing (%d px)", labels[i], icon_ink);
    check(label_ink > 10, "sheet: %s label missing (%d bright px)", labels[i], label_ink);
  }

  // Volume slider at y=258, track x=68..328.
  hui_playback pb;
  hui_get_playback(&pb);
  int vtrack = 0, vmin = W, vmax = -1, knob_min = W, knob_max = -1;
  for (int y = 254; y <= 262; y++)
    for (int x = 68; x <= 328; x++) {
      uint16_t c = sheet.fb[y * W + x];
      if (c == col_press() || c == col_accent()) {
        if (y == 258) vtrack++;
        if (c == col_accent()) {
          if (x < vmin) vmin = x;
          if (x > vmax) vmax = x;
        }
      }
    }
  for (int y = 254; y <= 262; y++)
    for (int x = 68; x <= 336; x++)
      if (sheet.fb[y * W + x] == col_text()) {
        if (x < knob_min) knob_min = x;
        if (x > knob_max) knob_max = x;
      }
  int vexpect = 68 + (int)lroundf((float)pb.volume / 100.0f * 260.0f);
  int vknob = knob_max >= knob_min ? (knob_min + knob_max) / 2 : -1;
  logf("// sheet volume=%d track_px=%d fill x=%d..%d knob=%d expect=%d\n", (int)pb.volume, vtrack, vmin,
       vmax, vknob, vexpect);
  check(vtrack >= 240, "sheet: volume track missing (%d px)", vtrack);
  // The white knob (radius 9) covers the last ~10 px of the accent fill.
  check(vknob >= 0 && abs((vknob - vmax) - 9) <= 3,
        "sheet: volume fill end %d does not meet knob %d (gap %d expected ~9)", vmax, vknob, vknob - vmax);
  check(abs(vknob - vexpect) <= 3, "sheet: volume knob center %d expected ~%d", vknob, vexpect);

  // New round-3 sheet ends at the cover bottom (y=290): title/artist, progress
  // and transport stay uncovered, and no surface is painted below the panel.
  int lower_surface = surface_px_region(sheet, 0, 291, W, H);
  int title_px_sheet = count_region(sheet, 16, 294, 344, 330, [](uint16_t c) { return bright(c); });
  int progress_px = 0, transport_accent = 0;
  for (int y = 362; y <= 370; y++)
    for (int x = 16; x <= 344; x++)
      if (sheet.fb[y * W + x] == col_press() || sheet.fb[y * W + x] == col_accent()) progress_px++;
  for (int y = 395; y < 480; y++)
    for (int x = 130; x < 230; x++)
      if (sheet.fb[y * W + x] == col_accent()) transport_accent++;
  logf("// sheet lower surface px=%d title_px=%d progress_px=%d transport_accent_px=%d\n", lower_surface,
       title_px_sheet, progress_px, transport_accent);
  check(lower_surface == 0, "sheet: %d surface pixels below panel y>=291", lower_surface);
  check(title_px_sheet > 100, "sheet: title row not visible/uncovered (%d px)", title_px_sheet);
  check(progress_px > 400, "sheet: progress bar not visible/uncovered (%d px)", progress_px);
  check(transport_accent > 80, "sheet: centre transport button not visible/uncovered (%d px)",
        transport_accent);

  // Shuffle toggles from the sheet and stays on Now Playing.
  open_sheet_paused();
  hui_playback sb0, sb1;
  hui_get_playback(&sb0);
  Snap before_shuffle = take_snap();
  tap(57, 132);
  settle();
  hui_get_playback(&sb1);
  Snap after_shuffle = take_snap();
  uint32_t shuf_diff = 0;
  for (int y = 112; y < 152; y++)
    for (int x = 32; x <= 82; x++)
      shuf_diff += (before_shuffle.fb[y * W + x] != after_shuffle.fb[y * W + x]);
  logf("// sheet shuffle %d -> %d icon_diff=%u surface=%04x\n", (int)sb0.shuffle, (int)sb1.shuffle,
       shuf_diff, after_shuffle.fb[280 * W + 180]);
  check(sb1.shuffle != sb0.shuffle, "sheet shuffle: state did not toggle (%d -> %d)", (int)sb0.shuffle,
        (int)sb1.shuffle);
  check(halo_music_ui_screen_current() == 17, "sheet shuffle: left Now Playing");
  check(shuf_diff > 20, "sheet shuffle: icon did not redraw (%u px)", shuf_diff);
  check(after_shuffle.fb[280 * W + 180] == surface, "sheet shuffle: sheet closed unexpectedly");
  hui_set_shuffle(sb0.shuffle);
  settle();

  // Repeat cycles off -> all -> one from the sheet.
  open_sheet_paused();
  hui_get_playback(&sb0);
  int rep0 = (int)sb0.repeat;
  tap(139, 132);
  settle();
  hui_get_playback(&sb1);
  int rep1 = (int)sb1.repeat;
  check(rep1 == (rep0 + 1) % 3, "sheet repeat: %d -> %d expected %d", rep0, rep1, (rep0 + 1) % 3);
  tap(139, 132);
  settle();
  hui_playback sb2;
  hui_get_playback(&sb2);
  int rep2 = (int)sb2.repeat;
  logf("// sheet repeat cycle %d -> %d -> %d\n", rep0, rep1, rep2);
  check(rep2 == (rep1 + 1) % 3, "sheet repeat: second tap %d -> %d expected %d", rep1, rep2,
        (rep1 + 1) % 3);
  check(halo_music_ui_screen_current() == 17, "sheet repeat: left Now Playing");
  check(take_snap().fb[280 * W + 180] == surface, "sheet repeat: sheet closed unexpectedly");
  hui_set_repeat((hui_repeat)rep0);
  settle();

  // Heart toggles favourite for the current track and redraws accent.
  open_sheet_paused();
  hui_get_playback(&sb0);
  hui_track tr0, tr1;
  hui_get_track(sb0.track_id, &tr0);
  Snap before_heart = take_snap();
  tap(221, 132);
  settle();
  hui_get_track(sb0.track_id, &tr1);
  Snap after_heart = take_snap();
  uint32_t heart_diff = 0;
  for (int y = 112; y < 152; y++)
    for (int x = 196; x <= 246; x++)
      heart_diff += (before_heart.fb[y * W + x] != after_heart.fb[y * W + x]);
  logf("// sheet heart track=%u fav=%d -> %d icon_diff=%u\n", (unsigned)sb0.track_id, (int)tr0.favorite,
       (int)tr1.favorite, heart_diff);
  check(tr1.favorite != tr0.favorite, "sheet heart: favourite did not toggle (%d -> %d)", (int)tr0.favorite,
        (int)tr1.favorite);
  check(heart_diff > 20, "sheet heart: icon did not redraw (%u px)", heart_diff);
  check(halo_music_ui_screen_current() == 17, "sheet heart: left Now Playing");
  hui_set_favorite(sb0.track_id, tr0.favorite);
  settle();

  // Volume drag from the sheet (x=120..198 => 50% of 0..100).
  open_sheet_paused();
  hui_get_playback(&sb0);
  int vol0 = sb0.volume;
  drag(120, 258, 198, 258, 10, true);
  settle();
  hui_get_playback(&sb1);
  logf("// sheet volume drag %d -> %d expected 50\n", vol0, (int)sb1.volume);
  check(sb1.volume == 50, "sheet volume drag: volume %d expected 50", (int)sb1.volume);
  check(halo_music_ui_screen_current() == 17, "sheet volume drag: left Now Playing");
  check(take_snap().fb[280 * W + 180] == surface, "sheet volume drag: sheet closed unexpectedly");
  hui_set_volume(vol0);
  settle();

  // Lyrics button opens the lyrics panel; back closes it and stays on NP.
  open_sheet_paused();
  tap(303, 132);
  settle();
  Snap lyr = take_snap();
  ArtBox lpanel = color_bbox(lyr, surface, 0, 88, W, 420);
  logf("// sheet lyrics tap: cur=%d surface bbox x=%d..%d y=%d..%d px=%llu\n",
       halo_music_ui_screen_current(), lpanel.minx, lpanel.maxx, lpanel.miny, lpanel.maxy,
       (unsigned long long)lpanel.px);
  check(halo_music_ui_screen_current() == 17, "sheet lyrics: left Now Playing (cur=%d)",
        halo_music_ui_screen_current());
  check(lpanel.px > 40000 && abs(lpanel.maxy - 407) <= 1,
        "sheet lyrics: lyrics panel not open (surface px=%llu maxy=%d)",
        (unsigned long long)lpanel.px, lpanel.maxy);
  tap(28, 60);
  settle();
  check(halo_music_ui_screen_current() == 17, "sheet lyrics: back left Now Playing (cur=%d)",
        halo_music_ui_screen_current());
  check(take_snap().fb[400 * W + 180] != surface, "sheet lyrics: panel still visible after back");

  // Header Up Next queue button (x=304..359, y=32..87) opens the queue panel
  // even while the sheet is open; back closes it and stays on NP.
  open_sheet_paused();
  tap(332, 60);
  settle();
  Snap got_queue = take_snap();
  check(halo_music_ui_screen_current() == 17, "queue button: left Now Playing (cur=%d)",
        halo_music_ui_screen_current());
  halo_music_ui_test_state("now_playing_queue");
  hui_pause();
  settle();
  Snap ref_queue = take_snap();
  uint64_t qdiff = 0;
  for (int i = 0; i < W * H; i++) qdiff += (got_queue.fb[i] != ref_queue.fb[i]);
  logf("// header queue button panel diff vs state_now_playing_queue=%llu\n", (unsigned long long)qdiff);
  check(qdiff == 0, "queue button: rendered panel differs from queue state (%llu px)",
        (unsigned long long)qdiff);
  tap(28, 60);
  settle();
  check(halo_music_ui_screen_current() == 17, "queue button: back left Now Playing (cur=%d)",
        halo_music_ui_screen_current());
  check(take_snap().fb[100 * W + 180] != 0, "queue button: panel content still visible after back");

  // Tap just below the sheet (but above progress hit band) closes it without action.
  open_sheet_paused();
  hui_get_playback(&sb0);
  tap(180, 345);
  settle();
  hui_get_playback(&sb1);
  Snap after_out = take_snap();
  ArtBox after_panel = color_bbox(after_out, col_surf(), 0, 88, W, 300);
  logf("// sheet tap outside: surface_px=%llu track=%u->%u state=%d->%d pos=%lld->%lld\n",
       (unsigned long long)after_panel.px, (unsigned)sb0.track_id, (unsigned)sb1.track_id, (int)sb0.state,
       (int)sb1.state, (long long)sb0.position_ms, (long long)sb1.position_ms);
  check(halo_music_ui_screen_current() == 17, "sheet outside tap: left Now Playing");
  check(after_panel.px < 1000, "sheet outside tap: sheet still open (%llu surface px)",
        (unsigned long long)after_panel.px);
  check(sb1.track_id == sb0.track_id && sb1.state == sb0.state,
        "sheet outside tap: underlying transport acted (state %d -> %d)", (int)sb0.state, (int)sb1.state);
  check(sb1.position_ms == sb0.position_ms, "sheet outside tap: position changed %lld -> %lld",
        (long long)sb0.position_ms, (long long)sb1.position_ms);

  // Progress bar stays directly draggable while the sheet is open: it closes the
  // sheet and seeks on release without hitting cover/transport.
  open_sheet_paused();
  hui_get_playback(&sb0);
  int64_t expect2 = (int64_t)lroundf((200.0f - 16.0f) / 328.0f * (float)sb0.duration_ms);
  drag(100, 366, 200, 366, 10, true);
  settle();
  hui_get_playback(&sb1);
  Snap after_prog_drag = take_snap();
  int prog_surface = surface_px_region(after_prog_drag, 0, 88, W, 300);
  logf("// sheet progress drag: pos %lld -> %lld expect=%lld surface_px=%d state=%d->%d\n",
       (long long)sb0.position_ms, (long long)sb1.position_ms, (long long)expect2, prog_surface,
       (int)sb0.state, (int)sb1.state);
  check(abs(sb1.position_ms - expect2) <= 100, "sheet progress drag: position %lld expected %lld",
        (long long)sb1.position_ms, (long long)expect2);
  check(sb1.track_id == sb0.track_id, "sheet progress drag: track changed");
  check(prog_surface < 1000, "sheet progress drag: sheet did not close (%d surface px)", prog_surface);

  // Probe first transport tap while sheet is open (documented observation).
  open_sheet_paused();
  hui_get_playback(&sb0);
  tap(180, 438);
  settle();
  hui_get_playback(&sb1);
  if (sb1.state == sb0.state) {
    logf("UI-FINDING: sheet-open first tap on transport (180,438) closes the sheet but does not "
         "toggle play/pause (state stayed %d); progress bar is directly draggable, transport needs a "
         "second tap\n", (int)sb1.state);
  }
  check(halo_music_ui_screen_current() == 17, "sheet transport probe: left Now Playing");
  hui_set_volume(60);
  settle();
}

static int count_line_clusters(const Snap &s, int x0, int x1, int y0, int y1,
                               std::vector<std::pair<int, int>> &clusters) {
  clusters.clear();
  bool in = false;
  int start = 0;
  uint16_t surface = col_surf();
  for (int y = y0; y <= y1; y++) {
    bool any = false;
    for (int x = x0; x <= x1; x++) {
      uint16_t c = s.fb[y * W + x];
      if (c != 0 && c != surface) {
        any = true;
        break;
      }
    }
    if (any && !in) {
      in = true;
      start = y;
    } else if (!any && in) {
      in = false;
      clusters.push_back({start, y - 1});
    }
  }
  if (in) clusters.push_back({start, y1});
  return (int)clusters.size();
}

static int accent_line_index(const Snap &s, const std::vector<std::pair<int, int>> &clusters) {
  uint16_t accent = col_accent();
  int found = -1, best = 0;
  for (size_t i = 0; i < clusters.size(); i++) {
    int n = 0;
    for (int y = clusters[i].first; y <= clusters[i].second; y++)
      for (int x = 32; x <= 328; x++)
        if (s.fb[y * W + x] == accent) n++;
    if (n > 10 && n > best) {
      best = n;
      found = (int)i;
    }
  }
  return found;
}

static void check_lyrics_panel(void) {
  int rc = halo_music_ui_test_state("now_playing_lyrics");
  check(rc == 0, "lyrics: state rc=%d", rc);
  hui_pause();
  settle();
  settle();
  hui_seek(25000);
  settle();
  Snap ly = take_snap();
  save_png(g_out + "/lyrics_panel.png", ly.fb);

  ArtBox panel = color_bbox(ly, col_surf(), 0, 88, W, 420);
  logf("// lyrics panel surface bbox x=%d..%d y=%d..%d px=%llu\n", panel.minx, panel.maxx, panel.miny,
       panel.maxy, (unsigned long long)panel.px);
  check(panel.px > 40000, "lyrics: panel surface missing (%llu px)", (unsigned long long)panel.px);
  check(abs(panel.minx - 16) <= 1 && abs(panel.maxx - 343) <= 1, "lyrics: panel x bbox %d..%d",
        panel.minx, panel.maxx);
  check(abs(panel.miny - 88) <= 1 && abs(panel.maxy - 407) <= 1, "lyrics: panel y bbox %d..%d",
        panel.miny, panel.maxy);
  EdgeInfo e = analyze_edges(ly, true);
  check(e.border_nonblack == 0 && e.arrow_px >= 20 && e.title_px >= 30,
        "lyrics: header/edge failed border=%llu arrow=%d title=%d", (unsigned long long)e.border_nonblack,
        e.arrow_px, e.title_px);

  std::vector<std::pair<int, int>> clusters;
  int ncl = count_line_clusters(ly, 32, 328, 130, 396, clusters);
  logf("// lyrics line clusters=%d", ncl);
  for (auto &c : clusters) logf(" %d..%d", c.first, c.second);
  logf("\n");
  check(ncl == 8, "lyrics: expected 8 rendered lines, found %d", ncl);
  for (size_t i = 1; i < clusters.size(); i++) {
    int pitch = clusters[i].first - clusters[i - 1].first;
    check(abs(pitch - 32) <= 2, "lyrics: line pitch %d != 32 (line %zu)", pitch, i);
  }
  int aline = accent_line_index(ly, clusters);
  logf("// lyrics current line at 25s = %d (expected index 2)\n", aline);
  check(aline == 2, "lyrics: highlighted line index %d expected 2 at 25 s", aline);

  // Before the first timed line, line 0 is current (seek 0.5 s).
  hui_seek(500);
  settle();
  Snap ly0 = take_snap();
  std::vector<std::pair<int, int>> clusters0;
  int ncl0 = count_line_clusters(ly0, 32, 328, 130, 396, clusters0);
  int aline0 = accent_line_index(ly0, clusters0);
  logf("// lyrics current line at 0.5s = %d (lines=%d)\n", aline0, ncl0);
  check(ncl0 == 8 && aline0 == 0, "lyrics: highlighted line at 0.5 s is %d (lines=%d), expected 0/8",
        aline0, ncl0);

  // Back closes the lyrics panel and stays on Now Playing.
  tap(28, 60);
  settle();
  check(halo_music_ui_screen_current() == 17, "lyrics: back left Now Playing (cur=%d)",
        halo_music_ui_screen_current());
  Snap closed = take_snap();
  int closed_surface = surface_px_region(closed, 0, 88, W, 420);
  check(closed_surface < 1000 && closed.fb[400 * W + 180] != col_surf(),
        "lyrics: panel still visible after back (%d surface px)", closed_surface);

  // Track with has_lyrics=0 -> readable unavailable message, no list/highlight.
  rc = halo_music_ui_test_state("now_playing_lyrics_unavailable");
  check(rc == 0, "lyrics unavailable: state rc=%d", rc);
  hui_pause();
  settle();
  Snap no = take_snap();
  save_png(g_out + "/lyrics_unavailable.png", no.fb);
  ArtBox npanel = color_bbox(no, col_surf(), 0, 88, W, 420);
  check(npanel.px > 40000, "lyrics unavailable: panel missing (%llu px)", (unsigned long long)npanel.px);
  std::vector<std::pair<int, int>> nclusters;
  int nn = count_line_clusters(no, 32, 328, 120, 396, nclusters);
  int nacc = 0;
  for (int y = 120; y <= 396; y++)
    for (int x = 32; x <= 328; x++)
      if (no.fb[y * W + x] == col_accent()) nacc++;
  logf("// lyrics unavailable clusters=%d", nn);
  for (auto &c : nclusters) logf(" %d..%d", c.first, c.second);
  logf(" accent_px=%d\n", nacc);
  check(nn == 2, "lyrics unavailable: expected 2 message lines, found %d", nn);
  check(nacc == 0, "lyrics unavailable: unexpected highlighted accent text (%d px)", nacc);
  if (nn >= 2) {
    check(nclusters[0].first > 210 && nclusters[0].second < 380, "lyrics unavailable: message y=%d..%d",
          nclusters[0].first, nclusters[0].second);
  }
  tap(28, 60);
  settle();
  check(halo_music_ui_screen_current() == 17, "lyrics unavailable: back left Now Playing (cur=%d)",
        halo_music_ui_screen_current());
}

static void check_eq_center_and_fill(void) {
  // 0 dB baseline: all 10 bands zero, visible band rows 2..5.
  for (int i = 0; i < HUI_EQ_BANDS; i++)
    hui_setting_set((uint8_t)(HUI_SET_EQ_B0 + i), 0);
  int rc = halo_music_ui_test_state("eq_center");
  check(rc == 0, "eq center: state rc=%d", rc);
  settle();
  Snap zero = take_snap();
  save_png(g_out + "/eq_center.png", zero.fb);
  const int rows[4] = {2, 3, 4, 5};
  for (int i = 0; i < 4; i++) {
    int by = 88 + rows[i] * 64 + 46;
    SliderStats st = eq_slider_stats(zero, by);
    logf("// eq center row=%d y=%d track_px=%d knob=%d accent=%d tick_dim=%d\n", rows[i], by,
         st.track_px, st.knob_x, st.acc_total, st.tick_dim);
    check(st.track_px >= 300, "eq center: row %d track missing (%d px)", rows[i], st.track_px);
    check(abs(st.knob_x - 180) <= 2, "eq center: row %d knob x=%d expected 180", rows[i], st.knob_x);
    check(st.acc_total == 0, "eq center: row %d has %d fill px at 0 dB", rows[i], st.acc_total);
    check(st.tick_dim > 0, "eq center: row %d centre 0 dB tick missing", rows[i]);
  }

  // Deterministic curve: +70, +45, +20, 0 on visible rows; fill grows right from center.
  rc = halo_music_ui_test_state("eq_curve");
  check(rc == 0, "eq curve: state rc=%d", rc);
  settle();
  Snap curve = take_snap();
  save_png(g_out + "/eq_curve_top.png", curve.fb);
  const int vals[4] = {70, 45, 20, 0};
  int pos_width[3] = {0, 0, 0};
  for (int i = 0; i < 4; i++) {
    int by = 88 + (2 + i) * 64 + 46;
    SliderStats st = eq_slider_stats(curve, by);
    int xpos = 16 + (int)lroundf((float)(vals[i] + 120) / 240.0f * 328.0f);
    int width = st.acc_maxx >= st.acc_minx ? st.acc_maxx - st.acc_minx + 1 : 0;
    logf("// eq curve row=%d v=%d y=%d track_px=%d knob=%d expect_x=%d accent=%d left=%d right=%d tick_dim=%d width=%d\n",
         i, vals[i], by, st.track_px, st.knob_x, xpos, st.acc_total, st.acc_left, st.acc_right,
         st.tick_dim, width);
    check(st.track_px >= 300, "eq curve: row %d track missing", i);
    check(abs(st.knob_x - xpos) <= 3, "eq curve: row %d value %d knob x=%d expected %d", i, vals[i],
          st.knob_x, xpos);
    check(hui_setting_get((uint8_t)(HUI_SET_EQ_B0 + i)) == vals[i], "eq curve: row %d setting not %d", i,
          vals[i]);
    if (vals[i] > 0) {
      check(st.acc_left == 0 && st.acc_right > 0,
            "eq curve: row %d positive fill not right of center (left=%d right=%d)", i, st.acc_left,
            st.acc_right);
      // The knob circle (radius 9) covers the outer ~9 px of the accent fill.
      int expect_w = xpos - 180 - 9;
      check(abs(width - expect_w) <= 4, "eq curve: row %d fill width %d expected ~%d", i, width,
            expect_w);
      if (i < 3) pos_width[i] = width;
    } else {
      check(st.acc_total == 0, "eq curve: row %d zero band has %d fill px", i, st.acc_total);
      check(st.tick_dim > 0, "eq curve: row %d zero band centre tick missing", i);
    }
  }

  // Drag band 0 from +70 to -70 (symmetric x around 180): left fill must mirror
  // the positive fill width and have no right-side bleed.
  int xplus = 16 + (int)lroundf(190.0f / 240.0f * 328.0f);
  int xminus = 360 - xplus;
  drag(xplus, 262, xminus, 262, 10, true);
  settle();
  Snap neg = take_snap();
  save_png(g_out + "/eq_curve_negative.png", neg.fb);
  SliderStats neg_st = eq_slider_stats(neg, 262);
  int neg_w = neg_st.acc_maxx >= neg_st.acc_minx ? neg_st.acc_maxx - neg_st.acc_minx + 1 : 0;
  int neg_val = (int)hui_setting_get(HUI_SET_EQ_B0);
  logf("// eq symmetry +70 -> %d: knob=%d expect=%d accent=%d left=%d right=%d width=%d (+70 width=%d)\n",
       neg_val, neg_st.knob_x, xminus, neg_st.acc_total, neg_st.acc_left, neg_st.acc_right, neg_w,
       pos_width[0]);
  check(abs(neg_val + 70) <= 1, "eq symmetry: dragged band value %d expected -70", neg_val);
  check(abs(neg_st.knob_x - xminus) <= 3, "eq symmetry: knob x=%d expected %d", neg_st.knob_x, xminus);
  check(neg_st.acc_left > 0 && neg_st.acc_right == 0,
        "eq symmetry: -70 fill not left of center (left=%d right=%d)", neg_st.acc_left, neg_st.acc_right);
  check(abs(neg_w - pos_width[0]) <= 2, "eq symmetry: -70 width %d != +70 width %d", neg_w, pos_width[0]);

  // Drag back to the exact 0 dB centre: no fill, knob centered, tick visible.
  drag(xminus, 262, 180, 262, 10, true);
  settle();
  Snap back_zero = take_snap();
  SliderStats zst = eq_slider_stats(back_zero, 262);
  int zval = (int)hui_setting_get(HUI_SET_EQ_B0);
  logf("// eq drag to center: value=%d knob=%d accent=%d tick_dim=%d\n", zval, zst.knob_x,
       zst.acc_total, zst.tick_dim);
  check(zval == 0, "eq symmetry: dropped value %d expected 0", zval);
  check(abs(zst.knob_x - 180) <= 2, "eq symmetry: 0 dB knob x=%d expected 180", zst.knob_x);
  check(zst.acc_total == 0, "eq symmetry: 0 dB has %d fill px", zst.acc_total);
  check(zst.tick_dim > 0, "eq symmetry: 0 dB centre tick missing after drag");
}

static void reset_led_fixture_files(void) { write_led_fixture("1\n", 0, 0, 0, 0); }

static bool led_files_are(const char *what, const char *pattern, int r, int g, int b, int w) {
  std::string pat = read_fixture_trimmed(s_full_led_pattern);
  std::string cr = read_fixture_trimmed(s_full_leds + "/R/brightness");
  std::string cg = read_fixture_trimmed(s_full_leds + "/G/brightness");
  std::string cb = read_fixture_trimmed(s_full_leds + "/B/brightness");
  std::string cw = read_fixture_trimmed(s_full_leds + "/W/brightness");
  char expect_r[16], expect_g[16], expect_b[16], expect_w[16];
  snprintf(expect_r, sizeof expect_r, "%d", r);
  snprintf(expect_g, sizeof expect_g, "%d", g);
  snprintf(expect_b, sizeof expect_b, "%d", b);
  snprintf(expect_w, sizeof expect_w, "%d", w);
  bool ok = pat == pattern && cr == expect_r && cg == expect_g && cb == expect_b && cw == expect_w;
  if (!ok)
    logf("// LED files %s: pattern=%s R=%s G=%s B=%s W=%s expected pattern=%s R=%d G=%d B=%d W=%d\n", what,
         pat.c_str(), cr.c_str(), cg.c_str(), cb.c_str(), cw.c_str(), pattern, r, g, b, w);
  return ok;
}

static void open_diag_bottom(void) {
  int rc = halo_music_ui_test_state("diagnostics_buttons_led_sd");
  check(rc == 0, "diag round3: state diagnostics_buttons_led_sd rc=%d", rc);
  settle();
}

static void check_diagnostics_round3(void) {
  write_stat_fixture(0);
  set_diag_full();
  reset_led_fixture_files();
  halo_diag_led_stop();  // valid fixture paths, resets last_result and writes pattern 1
  g_stat_live = true;

  open_diag_bottom();
  advance_frames(6);
  settle();
  Snap bottom = take_snap();
  save_png(g_out + "/diag_round3_bottom.png", bottom.fb);

  EdgeInfo e = analyze_edges(bottom, true);
  check(e.border_nonblack == 0 && e.arrow_px >= 20 && e.title_px >= 30,
        "diag round3: edge/header failed border=%llu arrow=%d title=%d",
        (unsigned long long)e.border_nonblack, e.arrow_px, e.title_px);

  // Scroll to bottom places rows 8 (Buttons), 9 (LED test), 10 (SD card) at
  // y=288..351, 352..415, 416..479.
  static const int row_y0[3] = {288, 352, 416};
  static const char *const row_names[3] = {"Buttons", "LED test", "SD card"};
  for (int r = 0; r < 3; r++) {
    int ink = 0, bright_px = 0;
    for (int y = row_y0[r] + 4; y < row_y0[r] + 60 && y < H; y++)
      for (int x = 16; x <= 344; x++) {
        uint16_t c = bottom.fb[y * W + x];
        if (c != 0) ink++;
        if (bright(c)) bright_px++;
      }
    logf("// diag round3 row %d %s y=%d..%d ink=%d bright=%d\n", r + 8, row_names[r], row_y0[r],
         row_y0[r] + 63, ink, bright_px);
    check(bright_px > 60, "diag round3: %s row has too little bright text (%d px)", row_names[r],
          bright_px);
  }

  HaloDiagnostics dg;
  halo_diag_read(&dg);
  char sd[64];
  halo_diag_format_sd(sd, sizeof sd, &dg);
  HaloDiagKeys k;
  halo_diag_keys_read(&k);
  char keys_txt[64];
  halo_diag_format_keys(keys_txt, sizeof keys_txt, &k);
  HaloDiagLedStatus leds;
  halo_diag_led_status(&leds);
  char led_txt[32];
  halo_diag_format_led(led_txt, sizeof led_txt, &leds);
  logf("// diag round3 fixture: sd ok=%d present=%d mounted=%d space=%d err=%d fmt='%s'; "
       "keys avail=%d gpio=%d adc=%d down=%u fmt='%s'; led '%s' active=%d\n",
       (int)dg.sd_ok, (int)dg.sd_present, (int)dg.sd_mounted, (int)dg.sd_space_ok, dg.sd_error, sd,
       (int)k.available, (int)k.gpio_ok, (int)k.adc_ok, (unsigned)k.down_mask, keys_txt, led_txt,
       (int)leds.active);
  check(dg.sd_ok && dg.sd_present && dg.sd_mounted && dg.sd_space_ok &&
            dg.sd_error == HALO_DIAG_SD_ERR_NONE,
        "diag round3: mounted SD fixture not reported (ok=%d present=%d mounted=%d space=%d err=%d)",
        (int)dg.sd_ok, (int)dg.sd_present, (int)dg.sd_mounted, (int)dg.sd_space_ok, dg.sd_error);
  check(strstr(sd, " / ") != nullptr && (strstr(sd, "GB") || strstr(sd, "MB")),
        "diag round3: SD formatted value '%s'", sd);
  check(k.available && k.gpio_ok && k.adc_ok, "diag round3: key fixtures not available");
  check(strcmp(keys_txt, "none down") == 0, "diag round3: idle keys text '%s'", keys_txt);
  check(strcmp(led_txt, "idle") == 0 && !leds.active, "diag round3: LED idle text '%s' active=%d",
        led_txt, (int)leds.active);

  // Buttons row: inject a press through the host injection API so the live down
  // mask/current row redraws. (Read-only rendering check, no input-device grab.)
  halo_diag_key_inject(116, 1);  // KEY_POWER
  advance_frames(3);
  settle();
  Snap press = take_snap();
  int row8_diff = 0, row8_accent_before = 0, row8_accent_after = 0;
  for (int y = 288; y < 352; y++)
    for (int x = 16; x < 344; x++) {
      if (bottom.fb[y * W + x] != press.fb[y * W + x]) row8_diff++;
      if (bottom.fb[y * W + x] == col_accent()) row8_accent_before++;
      if (press.fb[y * W + x] == col_accent()) row8_accent_after++;
    }
  halo_diag_keys_read(&k);
  halo_diag_format_keys(keys_txt, sizeof keys_txt, &k);
  logf("// diag round3 buttons press: fmt='%s' wake=%u down=%u row8_diff=%d accent %d->%d\n", keys_txt,
       (unsigned)k.wake_count, (unsigned)k.down_mask, row8_diff, row8_accent_before, row8_accent_after);
  check(strcmp(keys_txt, "Power") == 0, "diag round3: pressed keys text '%s' expected Power", keys_txt);
  check((k.down_mask & HALO_DIAG_KEY_BIT_POWER) != 0 && k.wake_count >= 1,
        "diag round3: Power press not in snapshot (down=%u wake=%u)", (unsigned)k.down_mask,
        (unsigned)k.wake_count);
  check(row8_diff > 40 && row8_accent_after > row8_accent_before + 15,
        "diag round3: Buttons row did not redraw active (diff=%d accent %d->%d)", row8_diff,
        row8_accent_before, row8_accent_after);
  save_png(g_out + "/diag_round3_buttons.png", press.fb);
  halo_diag_key_inject(116, 0);
  advance_frames(2);
  settle();

  // LED test row: tap starts red (pattern 0 + R=255); second tap -> green;
  // leaving Diagnostics restores pattern 1 and zero channels.
  open_diag_bottom();
  reset_led_fixture_files();
  halo_diag_led_stop();
  settle();
  Snap led_idle = take_snap();
  tap(180, 384);
  settle();
  halo_diag_led_status(&leds);
  logf("// diag round3 led tap start: active=%d color=%s step=%d files=%d\n", (int)leds.active,
       leds.color, leds.step, (int)led_files_are("after start", "0", 255, 0, 0, 0));
  check(leds.active && leds.step == 0 && strcmp(leds.color, "red") == 0,
        "diag round3 LED start: active=%d color='%s' step=%d", (int)leds.active, leds.color, leds.step);
  check(led_files_are("after start", "0", 255, 0, 0, 0), "diag round3 LED start: LED files wrong");
  Snap led_red = take_snap();
  int row9_acc = 0, row9_diff = 0;
  for (int y = 352; y < 416; y++)
    for (int x = 16; x < 344; x++) {
      if (led_red.fb[y * W + x] == col_accent()) row9_acc++;
      if (led_red.fb[y * W + x] != led_idle.fb[y * W + x]) row9_diff++;
    }
  logf("// diag round3 led active row: accent=%d diff=%d\n", row9_acc, row9_diff);
  check(row9_acc > 15 && row9_diff > 40, "diag round3: LED test active row not highlighted (accent=%d diff=%d)",
        row9_acc, row9_diff);
  save_png(g_out + "/diag_round3_led_active.png", led_red.fb);

  tap(180, 384);
  settle();
  halo_diag_led_status(&leds);
  logf("// diag round3 led tap step: active=%d color=%s step=%d files=%d\n", (int)leds.active,
       leds.color, leds.step, (int)led_files_are("after step", "0", 0, 255, 0, 0));
  check(leds.active && leds.step == 1 && strcmp(leds.color, "green") == 0,
        "diag round3 LED step: active=%d color='%s' step=%d", (int)leds.active, leds.color, leds.step);
  check(led_files_are("after step", "0", 0, 255, 0, 0), "diag round3 LED step: LED files wrong");

  tap(28, 60);  // leave Diagnostics while LED test is active
  settle();
  halo_diag_led_status(&leds);
  logf("// diag round3 led leave: cur=%d active=%d restored=%d files=%d\n",
       halo_music_ui_screen_current(), (int)leds.active, (int)leds.restored,
       (int)led_files_are("after leave", "1", 0, 0, 0, 0));
  check(halo_music_ui_screen_current() == 0, "diag round3 LED leave: expected Home, cur=%d",
        halo_music_ui_screen_current());
  check(!leds.active && leds.restored && leds.last_result == 0,
        "diag round3 LED leave: not restored (active=%d restored=%d result=%d)", (int)leds.active,
        (int)leds.restored, leds.last_result);
  check(led_files_are("after leave", "1", 0, 0, 0, 0), "diag round3 LED leave: files not restored");

  // Named state diagnostics_led_active starts the test via the hook and the UI
  // restores it when leaving via the back arrow.
  reset_led_fixture_files();
  halo_diag_led_stop();
  int src = halo_music_ui_test_state("diagnostics_led_active");
  check(src == 0, "diag round3: state diagnostics_led_active rc=%d", src);
  settle();
  halo_diag_led_status(&leds);
  Snap state_led = take_snap();
  save_png(g_out + "/diag_round3_led_state.png", state_led.fb);
  check(halo_music_ui_screen_current() == 37, "diag round3 state LED: cur=%d",
        halo_music_ui_screen_current());
  check(leds.active && leds.step == 0 && led_files_are("state active", "0", 255, 0, 0, 0),
        "diag round3 state diagnostics_led_active not active red (active=%d color=%s)",
        (int)leds.active, leds.color);
  tap(28, 60);
  settle();
  halo_diag_led_status(&leds);
  check(halo_music_ui_screen_current() == 0 && !leds.active && leds.restored &&
            led_files_are("state restore", "1", 0, 0, 0, 0),
        "diag round3 state diagnostics_led_active did not restore on back");

  // SD card row fixture variants: absent / unmounted rows are dim and disabled.
  set_diag_variant(s_full_mounts_unmounted.c_str(), s_full_sd.c_str(), s_miss_sd_block.c_str());
  int rc = halo_music_ui_test_state("diagnostics_sd");
  check(rc == 0, "diag round3 sd absent state rc=%d", rc);
  settle();
  halo_diag_read(&dg);
  halo_diag_format_sd(sd, sizeof sd, &dg);
  Snap sd_abs = take_snap();
  save_png(g_out + "/diag_sd_absent.png", sd_abs.fb);
  int abs_bright = 0, abs_dim = 0;
  for (int y = 416; y < H; y++)
    for (int x = 0; x < W; x++) {
      if (bright(sd_abs.fb[y * W + x])) abs_bright++;
      if (sd_abs.fb[y * W + x] == col_dim()) abs_dim++;
    }
  logf("// diag round3 sd absent: present=%d mounted=%d err=%d fmt='%s' row_bright=%d row_dim=%d\n",
       (int)dg.sd_present, (int)dg.sd_mounted, dg.sd_error, sd, abs_bright, abs_dim);
  check(dg.sd_ok && !dg.sd_present && dg.sd_error == HALO_DIAG_SD_ERR_ABSENT, "diag round3: absent SD flags");
  check(strcmp(sd, "No card") == 0, "diag round3: absent SD text '%s'", sd);
  check(abs_bright == 0 && abs_dim > 100, "diag round3: absent SD row not dim (bright=%d dim=%d)",
        abs_bright, abs_dim);

  set_diag_variant(s_full_mounts_unmounted.c_str(), s_full_sd.c_str(), s_full_sd_block.c_str());
  rc = halo_music_ui_test_state("diagnostics_sd");
  check(rc == 0, "diag round3 sd unmounted state rc=%d", rc);
  settle();
  halo_diag_read(&dg);
  halo_diag_format_sd(sd, sizeof sd, &dg);
  Snap sd_unm = take_snap();
  save_png(g_out + "/diag_sd_unmounted.png", sd_unm.fb);
  int unm_bright = 0, unm_dim = 0;
  for (int y = 416; y < H; y++)
    for (int x = 0; x < W; x++) {
      if (bright(sd_unm.fb[y * W + x])) unm_bright++;
      if (sd_unm.fb[y * W + x] == col_dim()) unm_dim++;
    }
  logf("// diag round3 sd unmounted: present=%d mounted=%d err=%d fmt='%s' row_bright=%d row_dim=%d\n",
       (int)dg.sd_present, (int)dg.sd_mounted, dg.sd_error, sd, unm_bright, unm_dim);
  check(dg.sd_ok && dg.sd_present && !dg.sd_mounted &&
            dg.sd_error == HALO_DIAG_SD_ERR_UNMOUNTED,
        "diag round3: unmounted SD flags");
  check(strcmp(sd, "Not mounted") == 0, "diag round3: unmounted SD text '%s'", sd);
  check(unm_bright == 0 && unm_dim > 100, "diag round3: unmounted SD row not dim (bright=%d dim=%d)",
        unm_bright, unm_dim);

  g_stat_live = false;
  set_diag_missing();
}

// ---------------------------------------------------------------------------
// Round-5 checks (#591): delayed answers, toasts, Settings power confirm,
// empty library/scanning, large library visible-only cover requests.
// ---------------------------------------------------------------------------
static uint64_t snap_diff_region(const Snap &a, const Snap &b, int x0, int y0, int x1, int y1) {
  uint64_t n = 0;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) n += (a.fb[y * W + x] != b.fb[y * W + x]);
  return n;
}

static uint64_t snap_diff(const Snap &a, const Snap &b) { return snap_diff_region(a, b, 0, 0, W, H); }

static int bright_count(const Snap &s, int x0, int y0, int x1, int y1) {
  return count_region(s, x0, y0, x1, y1, [](uint16_t c) { return bright(c); });
}

static int ink_count(const Snap &s, int x0, int y0, int x1, int y1) {
  return count_region(s, x0, y0, x1, y1, [](uint16_t c) { return c != 0; });
}

static int text_ink_bbox(const Snap &s, int y0, int y1, bool only_bright, int *minx, int *maxx) {
  int mn = W, mx = -1, n = 0;
  for (int y = y0; y < y1; y++)
    for (int x = 0; x < W; x++) {
      uint16_t c = s.fb[y * W + x];
      bool on = only_bright ? bright(c) : (c != 0);
      if (!on) continue;
      if (x < mn) mn = x;
      if (x > mx) mx = x;
      n++;
    }
  if (minx) *minx = mx >= mn ? mn : -1;
  if (maxx) *maxx = mx >= mn ? mx : -1;
  return n;
}

static void check_text_line(const Snap &s, int y0, int y1, bool only_bright, const HaloFont &font,
                            const char *expect, const char *label, int tol = 22) {
  int mn = -1, mx = -1;
  int n = text_ink_bbox(s, y0, y1, only_bright, &mn, &mx);
  int measured = mx >= mn ? mx - mn + 1 : 0;
  int expected = expect ? halo_text_width(font, expect, 0) : 0;
  int center = mx >= mn ? (mn + mx) / 2 : -1;
  bool ok = n > 25 && measured > 0 && abs(measured - expected) <= tol && abs(center - 180) <= 8;
  check(ok, "%s: text '%s' ink n=%d x=%d..%d width=%d expected~%d center=%d (expect ~180)", label,
        expect ? expect : "?", n, mn, mx, measured, expected, center);
}

static int row_band_bright(const Snap &s) { return bright_count(s, 0, 88, W, 152); }

static bool wait_scan_reopen_loading(Snap &out, int max_frames = 90) {
  for (int i = 0; i < max_frames; i++) {
    frame_once();
    Snap s = take_snap();
    if (row_band_bright(s) == 0 && bright_count(s, 64, 210, 296, 246) > 50) {
      out = s;
      return true;
    }
  }
  return false;
}

static void fake_restore_defaults(void) {
  hui_fake_set_delay_frames(0);
  hui_fake_set_large_library(0, 0);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  hui_fake_set_power_result(HUI_ERR_UNSUPP);
  hui_fake_set_art_unavailable(0);
  hui_fake_reset_stats();
}

struct ToastInfo {
  bool present = false;
  int minx = 0, maxx = -1, miny = 0, maxy = -1;
  int surf_px = 0;
  int bright_px = 0;
};

static ToastInfo toast_info(const Snap &s) {
  ToastInfo t;
  ArtBox b = color_bbox(s, col_surf(), 0, 400, W, H);
  t.minx = b.minx;
  t.maxx = b.maxx;
  t.miny = b.miny;
  t.maxy = b.maxy;
  t.surf_px = (int)b.px;
  t.present = b.px > 5000 && b.minx >= 14 && b.maxx <= 345 && b.miny >= 405 && b.maxy <= 476;
  if (t.present) t.bright_px = bright_count(s, 28, 412, 332, 472);
  return t;
}

static void check_toast_geometry(const Snap &s, const Snap &base, const char *label) {
  ToastInfo t = toast_info(s);
  logf("// %s toast: present=%d bbox x=%d..%d y=%d..%d surface_px=%d bright=%d\n", label, (int)t.present,
       t.minx, t.maxx, t.miny, t.maxy, t.surf_px, t.bright_px);
  check(t.present, "%s: toast panel missing geometry (surface=%d bbox=%d..%d,%d..%d)", label, t.surf_px,
        t.minx, t.maxx, t.miny, t.maxy);
  check(abs(t.minx - 16) <= 1 && abs(t.maxx - 343) <= 1, "%s: toast x bbox %d..%d expected 16..343", label,
        t.minx, t.maxx);
  check(abs(t.miny - 412) <= 1 && abs(t.maxy - 471) <= 1, "%s: toast y bbox %d..%d expected 412..471", label,
        t.miny, t.maxy);
  check(t.bright_px > 40, "%s: toast text ink missing (%d bright px)", label, t.bright_px);
  uint64_t outside = snap_diff_region(s, base, 0, 0, W, 412) + snap_diff_region(s, base, 0, 472, W, H);
  check(outside == 0, "%s: toast changed pixels outside bottom panel band (%llu px)", label,
        (unsigned long long)outside);
}

static void check_round5_delayed_lists(void) {
  logf("// --- round5 delayed lists ---\n");
  static const int list_screens[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15};
  hui_fake_set_delay_frames(0);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  for (int si = 0; si < (int)(sizeof(list_screens) / sizeof(list_screens[0])); si++) {
    int scr = list_screens[si];
    const char *nm = halo_music_ui_screen_name(scr);
    std::string base = sanitize(nm ? nm : "list");
    hui_fake_set_delay_frames(0);
    halo_music_ui_screen_show(scr);
    settle();
    Snap ref = take_snap();
    check(halo_music_ui_screen_current() == scr, "delayed list %s: show cur=%d", nm,
          halo_music_ui_screen_current());

    // Trigger HUI_EV_LIBRARY via scan completion so the active list reopens with a
    // delayed answer on the already-settled screen.
    hui_fake_set_delay_frames(12);
    int src = hui_scan(1);
    check(src == HUI_OK, "delayed list %s: hui_scan rc=%d", nm, src);
    Snap load;
    bool got_load = wait_scan_reopen_loading(load);
    check(got_load, "delayed list %s: never showed Loading after reopen", nm);
    if (!got_load) {
      hui_fake_set_delay_frames(0);
      continue;
    }
    check(row_band_bright(load) == 0, "delayed list %s: rows drawn on loading frame (bright=%d)", nm,
          row_band_bright(load));
    check_text_line(load, 208, 248, true, inter_23, "Loading...", (std::string("delayed list ") + nm + " loading").c_str());
    save_png(g_out + "/delay_list_" + base + "_loading.png", load.fb);

    // Still loading one frame and 11 frames later; filled exactly on frame 12.
    frame_once();
    check(row_band_bright(take_snap()) == 0, "delayed list %s: filled at frame 1 (expected loading)", nm);
    for (int k = 2; k <= 11; k++) frame_once();
    Snap still = take_snap();
    check(row_band_bright(still) == 0, "delayed list %s: filled before due frame 12", nm);
    frame_once();
    Snap filled = take_snap();
    check(row_band_bright(filled) > 40, "delayed list %s: no rows after due frame (%d bright)", nm,
          row_band_bright(filled));

    bool covers = (scr == 3 || scr == 10);
    uint64_t fd = snap_diff(filled, ref);
    if (covers && fd != 0) {
      // Covers have their own delayed answer: first placeholder, then HUI_EV_ART.
      ArtBox tile = art_bbox(filled, 4, 96, 66, 144);
      int surf_tile = surface_px_region(filled, 4, 96, 66, 144);
      logf("// delayed list %s placeholder tile art_px=%llu surface_px=%d\n", nm,
           (unsigned long long)tile.px, surf_tile);
      check(tile.px < 900 && surf_tile > 1000, "delayed list %s: expected placeholder tile (art=%llu surf=%d)",
            nm, (unsigned long long)tile.px, surf_tile);
      save_png(g_out + "/delay_list_" + base + "_placeholder.png", filled.fb);
      for (int k = 1; k < 12; k++) frame_once();
      Snap pre = take_snap();
      check(art_bbox(pre, 4, 96, 66, 144).px < 900, "delayed list %s: cover arrived before due", nm);
      frame_once();
      filled = take_snap();
      fd = snap_diff(filled, ref);
      check(art_bbox(filled, 4, 96, 66, 144).px > 1200, "delayed list %s: cover missing after HUI_EV_ART",
            nm);
    }
    check(fd == 0, "delayed list %s: filled screen differs from immediate reference (%llu px)", nm,
          (unsigned long long)fd);
    save_png(g_out + "/delay_list_" + base + "_filled.png", filled.fb);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0,
          "delayed list %s: damage mismatch after fill shadow=%llu fb=%llu", nm,
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
    hui_fake_set_delay_frames(0);
    hui_fake_set_scan_status(0, 0, 0, 0, "");
  }

  // Full deterministic delay range 1..20 on Songs: loading on frame 0, filled
  // exactly on frame N, never before.
  hui_fake_set_delay_frames(0);
  halo_music_ui_screen_show(5);
  settle();
  Snap songs_ref = take_snap();
  for (int N = 1; N <= 20; N++) {
    hui_fake_set_delay_frames(N);
    hui_scan(1);
    Snap load;
    bool ok = wait_scan_reopen_loading(load);
    check(ok, "delay range %d: Songs never showed Loading", N);
    if (!ok) continue;
    std::string lab = "delay range " + std::to_string(N) + " loading";
    check_text_line(load, 208, 248, true, inter_23, "Loading...", lab.c_str());
    bool early = false;
    for (int k = 1; k < N; k++) {
      frame_once();
      if (row_band_bright(take_snap()) != 0) early = true;
    }
    check(!early, "delay range %d: list filled before due frame", N);
    frame_once();
    Snap fill = take_snap();
    uint64_t diff = snap_diff(fill, songs_ref);
    check(row_band_bright(fill) > 40, "delay range %d: no rows at due frame", N);
    check(diff == 0, "delay range %d: filled list differs from immediate reference (%llu px)", N,
          (unsigned long long)diff);
    if (N == 1 || N == 20) {
      char nm[64];
      snprintf(nm, sizeof nm, "delay_range_songs_%02d_loading.png", N);
      save_png(g_out + "/" + nm, load.fb);
      snprintf(nm, sizeof nm, "delay_range_songs_%02d_filled.png", N);
      save_png(g_out + "/" + nm, fill.fb);
    }
  }
  hui_fake_set_delay_frames(0);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
}

static void check_round5_delayed_np_and_covers(void) {
  logf("// --- round5 delayed track info, covers, lyrics ---\n");
  hui_fake_set_delay_frames(0);
  hui_fake_set_large_library(0, 0);
  hui_fake_set_art_unavailable(0);

  // Now Playing: delayed track info (BUSY) and delayed 240 px cover (HU_EV_ART).
  halo_music_ui_screen_show(17);
  settle();
  hui_pause();
  settle();
  // Seed the single 240 px UI art cache with album 1006 so album 1001 is a miss below.
  hui_fake_set_delay_frames(0);
  hui_play_item(HUI_LIB_ALBUMS, 1006, 0);
  hui_pause();
  settle();
  static const int delays[] = {1, 2, 5, 12, 20};
  for (int di = 0; di < (int)(sizeof(delays) / sizeof(delays[0])); di++) {
    int N = delays[di];
    uint32_t album_id = (uint32_t)(1001 + di);
    hui_fake_set_delay_frames(N);
    int rc = hui_play_item(HUI_LIB_ALBUMS, album_id, 0);
    check(rc == HUI_OK, "delay np %d: play_item album %u rc=%d", N, (unsigned)album_id, rc);
    hui_pause();
    hui_playback pb;
    hui_get_playback(&pb);
    uint32_t tid = pb.track_id;
    check(tid != 0, "delay np %d: no track id after play_item", N);
    Snap loading_snap;
    bool have_loading = false;
    Snap placeholder;
    uint32_t art_id = 0;
    for (int k = 1; k <= N; k++) {
      frame_once();
      Snap s = take_snap();
      hui_track tr;
      memset(&tr, 0, sizeof tr);
      int gr = hui_get_track(tid, &tr);
      if (k < N) {
        check(gr == HUI_ERR_BUSY, "delay np %d: hui_get_track at frame %d/%d rc=%d expected BUSY", N, k, N,
              gr);
        check(tr.id == 0 && tr.title[0] == 0, "delay np %d: BUSY track info not zeroed at frame %d", N, k);
        if (k == 1) {
          loading_snap = s;
          have_loading = true;
          check_text_line(s, 174, 206, true, inter_23, "Loading...",
                          (std::string("delay np ") + std::to_string(N) + " loading").c_str());
          if (N == 12) save_png(g_out + "/delay_np_loading.png", s.fb);
        }
      } else {
        check(gr == HUI_OK && tr.id == tid && tr.title[0] != 0,
              "delay np %d: track info not ready at due frame (rc=%d id=%u title='%s')", N, gr,
              (unsigned)tr.id, tr.title);
        placeholder = s;
        art_id = tr.art;
        check(art_id != 0, "delay np %d: track art id 0", N);
        check(hui_art_pending(art_id, 240) == 1, "delay np %d: art not pending after track info", N);
        ArtBox box = art_bbox(s, 60, 88, 300, 292);
        int surf = surface_px_region(s, 80, 90, 280, 290);
        logf("// delay np %d placeholder: art_px=%llu surface_px=%d bbox=%d..%d,%d..%d\n", N,
             (unsigned long long)box.px, surf, box.minx, box.maxx, box.miny, box.maxy);
        check(surf > 25000 && box.px < 6000,
              "delay np %d: expected placeholder cover (surface=%d art=%llu)", N, surf,
              (unsigned long long)box.px);
        if (N == 12) save_png(g_out + "/delay_np_placeholder.png", s.fb);
      }
    }
    if (N > 1) check(have_loading, "delay np %d: no Loading frame captured", N);
    for (int k = 1; k < N; k++) frame_once();
    if (N > 1) {
      Snap pre = take_snap();
      check(art_bbox(pre, 60, 88, 300, 292).px < 6000, "delay np %d: cover arrived early", N);
      check(hui_art_pending(art_id, 240) == 1, "delay np %d: art pending cleared early", N);
    }
    frame_once();
    Snap full = take_snap();
    ArtBox full_box = art_bbox(full, 60, 88, 300, 292);
    check(hui_art_pending(art_id, 240) == 0, "delay np %d: art still pending after due", N);
    check(full_box.px > 10000 && abs(full_box.width() - 200) <= 2 && abs(full_box.height() - 200) <= 2,
          "delay np %d: cover missing after HUI_EV_ART (art_px=%llu %dx%d)", N,
          (unsigned long long)full_box.px, full_box.width(), full_box.height());
    if (!placeholder.fb.empty())
      check(snap_diff(full, placeholder) > 5000, "delay np %d: placeholder did not redraw to cover", N);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0,
          "delay np %d: damage mismatch after cover shadow=%llu fb=%llu", N,
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
    if (N == 12) save_png(g_out + "/delay_np_cover_ready.png", full.fb);
  }
  hui_fake_set_delay_frames(0);

  // Status bar on Home: late track info fills the title after N frames.
  halo_music_ui_screen_show(0);
  settle();
  Snap home_base = take_snap();
  int base_title = ink_count(home_base, 28, 4, 250, 29);
  hui_fake_set_delay_frames(12);
  hui_play_item(HUI_LIB_ALBUMS, 1006, 0);
  hui_pause();
  frame_once();
  Snap home_load = take_snap();
  save_png(g_out + "/delay_home_trackinfo_loading.png", home_load.fb);
  int title_load = ink_count(home_load, 28, 4, 250, 29);
  check(title_load == 0, "delay status bar: stale title shown while track info loads (%d px, old=%d)",
        title_load, base_title);
  for (int k = 2; k < 12; k++) frame_once();
  Snap home_pre = take_snap();
  check(ink_count(home_pre, 28, 4, 250, 29) == 0,
        "delay status bar: title appeared before due frame");
  frame_once();
  Snap home_ready = take_snap();
  save_png(g_out + "/delay_home_trackinfo_ready.png", home_ready.fb);
  int title_ready = ink_count(home_ready, 28, 4, 250, 29);
  logf("// delayed Home status title: load=%d ready=%d base=%d\n", title_load, title_ready, base_title);
  check(title_ready > 150, "delay status bar: track title missing after due frame (%d px)", title_ready);
  check(snap_diff_region(home_ready, home_load, 28, 4, 250, 29) > 100,
        "delay status bar: status bar did not redraw after track info");
  hui_fake_set_delay_frames(0);

  // Lyrics panel: loading then filled on exact delayed frame (1..20 samples).
  hui_fake_set_delay_frames(0);
  int lrc = halo_music_ui_test_state("now_playing_lyrics");
  check(lrc == 0, "delay lyrics: state rc=%d", lrc);
  hui_pause();
  settle();
  settle();
  hui_seek(25000);
  settle();
  Snap lyrics_ref = take_snap();
  tap(28, 60);
  settle();
  check(halo_music_ui_screen_current() == 17, "delay lyrics: back left NP cur=%d",
        halo_music_ui_screen_current());
  for (int di = 0; di < (int)(sizeof(delays) / sizeof(delays[0])); di++) {
    int N = delays[di];
    tap(180, 190);  // cover -> control sheet
    settle();
    hui_fake_set_delay_frames(N);
    tap_release_only(303, 132);  // Lyrics button
    Snap load = take_snap();
    check(halo_music_ui_screen_current() == 17, "delay lyrics %d: left NP", N);
    ArtBox panel = color_bbox(load, col_surf(), 0, 88, W, 420);
    check(panel.px > 40000 && abs(panel.miny - 88) <= 1 && abs(panel.maxy - 407) <= 1,
          "delay lyrics %d: lyrics panel missing (surface=%llu maxy=%d)", N,
          (unsigned long long)panel.px, panel.maxy);
    check_text_line(load, 226, 254, true, inter_23, "Loading lyrics...",
                    (std::string("delay lyrics ") + std::to_string(N) + " loading").c_str());
    int acc_body = count_region(load, 32, 130, 328, 396, [](uint16_t c) { return c == col_accent(); });
    check(acc_body == 0, "delay lyrics %d: accent lyric lines drawn while loading (%d px)", N, acc_body);
    if (N == 12) save_png(g_out + "/delay_lyrics_loading.png", load.fb);
    for (int k = 1; k < N; k++) frame_once();
    if (N > 1) {
      Snap pre = take_snap();
      std::vector<std::pair<int, int>> pc;
      int pn = count_line_clusters(pre, 32, 328, 130, 396, pc);
      check(pn != 8, "delay lyrics %d: lyrics lines appeared before due frame", N);
    }
    frame_once();
    Snap full = take_snap();
    std::vector<std::pair<int, int>> clusters;
    int ncl = count_line_clusters(full, 32, 328, 130, 396, clusters);
    int aline = accent_line_index(full, clusters);
    logf("// delay lyrics %d: lines=%d accent_line=%d\n", N, ncl, aline);
    check(ncl == 8 && aline == 2, "delay lyrics %d: expected 8 lines with accent 2, got %d/%d", N, ncl,
          aline);
    uint64_t ldiff = snap_diff(full, lyrics_ref);
    check(ldiff == 0, "delay lyrics %d: filled panel differs from immediate reference (%llu px)", N,
          (unsigned long long)ldiff);
    if (N == 12) save_png(g_out + "/delay_lyrics_ready.png", full.fb);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0,
          "delay lyrics %d: damage mismatch shadow=%llu fb=%llu", N,
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
    tap(28, 60);  // close lyrics panel, stay NP
    settle();
    check(halo_music_ui_screen_current() == 17, "delay lyrics %d: back left NP cur=%d", N,
          halo_music_ui_screen_current());
  }
  // Queue screen/panel rows come from the immediate queue, not the delayed list path:
  // they must render rows (no stuck Loading) even with delay 12 enabled.
  hui_fake_set_delay_frames(12);
  halo_music_ui_screen_show(16);
  settle();
  Snap qscreen = take_snap();
  int qrows = bright_count(qscreen, 16, 96, 340, 480);
  logf("// delayed queue screen: bright rows px=%d\n", qrows);
  check(qrows > 200, "delayed queue screen: rows missing/stuck loading (%d bright px)", qrows);
  save_png(g_out + "/delay_queue_ready.png", qscreen.fb);
  DamageRes dq = damage_check();
  check(dq.shadow_diff == 0 && dq.fb_diff == 0,
        "delayed queue screen: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)dq.shadow_diff, (unsigned long long)dq.fb_diff);
  hui_fake_set_delay_frames(0);

  // Art unavailable fallback on Now Playing: placeholder stays and cleans up.
  // Seed the 240 px UI cache with album 1006 first so album 1001 must ask the provider.
  hui_fake_set_delay_frames(0);
  hui_fake_set_art_unavailable(0);
  hui_play_item(HUI_LIB_ALBUMS, 1006, 0);
  hui_pause();
  halo_music_ui_test_state("now_playing_paused");
  settle();
  hui_fake_set_art_unavailable(1);
  hui_play_item(HUI_LIB_ALBUMS, 1001, 0);
  hui_pause();
  halo_music_ui_test_state("now_playing_paused");
  settle();
  Snap noart = take_snap();
  ArtBox nbox = art_bbox(noart, 60, 88, 300, 292);
  int nsurf = surface_px_region(noart, 80, 90, 280, 290);
  logf("// art unavailable NP: art_px=%llu surface_px=%d\n", (unsigned long long)nbox.px, nsurf);
  check(nsurf > 25000 && nbox.px < 6000, "art unavailable: placeholder tile missing (surf=%d art=%llu)",
        nsurf, (unsigned long long)nbox.px);
  IdleRes aidle = idle_frames(30);
  check(aidle.bands == 0 && aidle.presents == 0, "art unavailable NP: not clean idle d=%u p=%u",
        aidle.dirty_frames, aidle.presents);
  hui_fake_set_art_unavailable(0);
  settle();
  Snap withart = take_snap();
  ArtBox wbox = art_bbox(withart, 60, 88, 300, 292);
  check(wbox.px > 10000, "art unavailable restore: cover did not appear (%llu px)",
        (unsigned long long)wbox.px);
  DamageRes d = damage_check();
  check(d.shadow_diff == 0 && d.fb_diff == 0,
        "art unavailable restore: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
}

static void check_round5_toast(void) {
  logf("// --- round5 toast ---\n");
  hui_fake_set_delay_frames(0);
  hui_fake_set_large_library(0, 0);
  halo_music_ui_screen_show(0);
  settle();
  Snap home = take_snap();

  // 1) Event path HUI_EV_NOTICE (hui_playlist_export -> fake push_event).
  int rc = hui_playlist_export(5001);
  check(rc == HUI_ERR_UNSUPP, "toast notice: hui_playlist_export rc=%d", rc);
  frame_once();
  Snap first = take_snap();
  check_toast_geometry(first, home, "toast notice event");
  int vis = 1;
  bool single = true;
  for (int i = 0; i < 230; i++) {
    frame_once();
    Snap s = take_snap();
    ToastInfo ti = toast_info(s);
    if (!ti.present) break;
    vis++;
    if (ti.miny < 405 || ti.maxy > 476) single = false;
  }
  logf("// toast notice event visible frames=%d\n", vis);
  check(vis >= 176 && vis <= 188, "toast notice: visible %d frames expected ~180 (3 s)", vis);
  check(single, "toast notice: unexpected second panel geometry");
  Snap gone = take_snap();
  check(snap_diff(gone, home) == 0, "toast notice: screen did not restore to Home (%llu px)",
        (unsigned long long)snap_diff(gone, home));
  DamageRes d = damage_check();
  check(d.shadow_diff == 0 && d.fb_diff == 0,
        "toast notice: damage after dismiss shadow=%llu fb=%llu",
        (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);

  // 2) Empty-text HUI_EV_PLAY_ERROR fallback (named state uses the event helper).
  rc = halo_music_ui_test_state("toast_error");
  check(rc == 0, "toast error: state rc=%d", rc);
  frame_once();
  Snap err = take_snap();
  check_toast_geometry(err, home, "toast error fallback");
  {
    int emn = -1, emx = -1;
    int en = text_ink_bbox(err, 430, 456, true, &emn, &emx);
    int ew = halo_text_width(inter_18, "Can't play this file (-4)", 0);
    int emeas = emx >= emn ? emx - emn + 1 : 0;
    check(en > 25 && emn >= 30 && emn <= 36 && abs(emeas - ew) <= 20,
          "toast error fallback: text ink n=%d x=%d..%d width=%d expected~%d (left x~32)", en, emn, emx,
          emeas, ew);
  }
  // auto-dismiss too
  for (int i = 0; i < 200; i++) {
    frame_once();
    if (!toast_info(take_snap()).present) break;
  }
  check(!toast_info(take_snap()).present, "toast error: did not auto-dismiss");
  check(snap_diff(take_snap(), home) == 0, "toast error: screen did not restore to Home");

  // 3) Queue: one visible slot, second event waits for the 3 s expiry; never two at once.
  rc = halo_music_ui_test_state("toast_notice");
  check(rc == 0, "toast queue: toast_notice rc=%d", rc);
  frame_once();
  Snap t_first = take_snap();
  check_toast_geometry(t_first, home, "toast queue first");
  rc = hui_playlist_export(5001);
  check(rc == HUI_ERR_UNSUPP, "toast queue: second notice push rc=%d", rc);
  frame_once();
  Snap t_still = take_snap();
  check(snap_diff_region(t_first, t_still, 0, 400, W, H) == 0,
        "toast queue: second message overlaid the first immediately");
  bool overlapped = false;
  int change_at = -1;
  Snap t_second;
  for (int i = 1; i <= 260; i++) {
    frame_once();
    Snap s = take_snap();
    ToastInfo ti = toast_info(s);
    if (!ti.present) {
      check(false, "toast queue: panel vanished at frame %d before second message", i);
      break;
    }
    if (ti.miny < 405 || ti.maxy > 476) overlapped = true;
    if (snap_diff_region(s, t_first, 0, 400, W, H) != 0) {
      change_at = i;
      t_second = s;
      break;
    }
  }
  logf("// toast queue first->second change_at=%d overlapped=%d\n", change_at, (int)overlapped);
  check(change_at >= 174 && change_at <= 190, "toast queue: second started at frame %d expected ~178",
        change_at);
  check(!overlapped, "toast queue: toast geometry left bottom band (two panels?)");
  if (change_at > 0) {
    check_toast_geometry(t_second, home, "toast queue second");
    int vis2 = 1;
    bool single2 = true;
    for (int i = 0; i < 230; i++) {
      frame_once();
      Snap s = take_snap();
      ToastInfo ti = toast_info(s);
      if (!ti.present) break;
      vis2++;
      if (ti.miny < 405 || ti.maxy > 476) single2 = false;
    }
    logf("// toast queue second visible frames=%d\n", vis2);
    check(vis2 >= 172 && vis2 <= 186, "toast queue: second visible %d frames expected ~180", vis2);
    check(single2, "toast queue: two panels seen while second active");
    check(snap_diff(take_snap(), home) == 0, "toast queue: did not restore to Home after both");
  }

  // 4) Long toast wraps inside the panel without clipping at the screen edge.
  rc = halo_music_ui_test_state("toast_long");
  check(rc == 0, "toast long: state rc=%d", rc);
  frame_once();
  Snap tl = take_snap();
  check_toast_geometry(tl, home, "toast long");
  int lminx = W, lmaxx = -1;
  for (int y = 412; y < 472; y++)
    for (int x = 0; x < W; x++) {
      if (!bright(tl.fb[y * W + x])) continue;
      if (x < lminx) lminx = x;
      if (x > lmaxx) lmaxx = x;
    }
  check(lminx >= 30 && lmaxx <= 330, "toast long: text ink x=%d..%d outside panel fit", lminx, lmaxx);
  // clear it
  halo_music_ui_screen_show(0);
  settle();
}

static void check_round5_settings(void) {
  logf("// --- round5 settings end + confirm ---\n");
  hui_fake_set_delay_frames(0);
  hui_fake_set_power_result(HUI_ERR_UNSUPP);
  int rc = halo_music_ui_test_state("settings_end");
  check(rc == 0, "settings_end: state rc=%d", rc);
  settle();
  Snap base = take_snap();
  check(halo_music_ui_screen_current() == 18, "settings_end: cur=%d",
        halo_music_ui_screen_current());
  int b22 = bright_count(base, 16, 356, 344, 412);
  int b23 = bright_count(base, 16, 420, 344, 476);
  logf("// settings_end rows: switch_off bright=%d restart bright=%d\n", b22, b23);
  check(b22 > 60 && b23 > 60, "settings_end: Switch off/Restart rows missing bright text (%d/%d)", b22, b23);

  // Open Switch off sheet.
  tap(180, 384);
  Snap sheet = take_snap();
  ArtBox card = color_bbox(sheet, col_surf(), 0, 80, 350, 420);
  logf("// settings confirm off card x=%d..%d y=%d..%d px=%llu\n", card.minx, card.maxx, card.miny,
       card.maxy, (unsigned long long)card.px);
  check(card.px > 25000 && abs(card.minx - 24) <= 1 && abs(card.maxx - 335) <= 1 &&
            abs(card.miny - 136) <= 1 && abs(card.maxy - 335) <= 1,
        "settings confirm off: sheet card bbox x=%d..%d y=%d..%d px=%llu", card.minx, card.maxx,
        card.miny, card.maxy, (unsigned long long)card.px);
  int acc = count_region(sheet, 188, 252, 320, 308, [](uint16_t c) { return c == col_accent(); });
  int cancel_bg = color_bbox(sheet, col_press(), 40, 252, 172, 308).px;
  int card_text = bright_count(sheet, 40, 150, 320, 308);
  logf("// settings confirm off: accent_px=%d cancel_bg=%llu card_bright=%d\n", acc,
       (unsigned long long)cancel_bg, card_text);
  check(acc > 2000, "settings confirm off: Confirm accent button missing (%d px)", acc);
  check(cancel_bg > 2000, "settings confirm off: Cancel button missing (%llu px)",
        (unsigned long long)cancel_bg);
  check(card_text > 150, "settings confirm off: title/message/buttons text missing (%d px)", card_text);

  // Cancel with UNSUPP: closes locally, no API call (else sheet would stay with error).
  tap(106, 280);
  Snap after_cancel = take_snap();
  check(halo_music_ui_screen_current() == 18, "settings cancel: cur=%d", halo_music_ui_screen_current());
  check(snap_diff(after_cancel, base) == 0, "settings cancel: did not return to Settings base (%llu px)",
        (unsigned long long)snap_diff(after_cancel, base));

  // Outside tap: no action, sheet stays unchanged.
  tap(180, 384);
  Snap sheet_before_out = take_snap();
  tap(180, 400);
  Snap sheet_after_out = take_snap();
  check(snap_diff(sheet_after_out, sheet_before_out) == 0,
        "settings outside tap: screen changed (%llu px)",
        (unsigned long long)snap_diff(sheet_after_out, sheet_before_out));
  check(color_bbox(sheet_after_out, col_surf(), 0, 80, 350, 420).px > 25000,
        "settings outside tap: sheet closed unexpectedly");

  // Back arrow cancels the sheet, stays in Settings and returns to base.
  tap(28, 60);
  Snap after_back = take_snap();
  check(halo_music_ui_screen_current() == 18, "settings back sheet: cur=%d",
        halo_music_ui_screen_current());
  check(snap_diff(after_back, base) == 0, "settings back sheet: did not return to base (%llu px)",
        (unsigned long long)snap_diff(after_back, base));

  // Confirm with HUI_OK: calls fake hui_power_off -> closes sheet back to base.
  hui_fake_set_power_result(HUI_OK);
  tap(180, 384);
  check(color_bbox(take_snap(), col_surf(), 0, 80, 350, 420).px > 25000, "settings off: sheet not open");
  tap(254, 280);
  Snap after_ok = take_snap();
  check(halo_music_ui_screen_current() == 18, "settings off ok: cur=%d",
        halo_music_ui_screen_current());
  check(color_bbox(after_ok, col_surf(), 0, 80, 350, 420).px < 200,
        "settings off ok: sheet still open after HUI_OK");
  check(snap_diff(after_ok, base) == 0, "settings off ok: did not restore base (%llu px)",
        (unsigned long long)snap_diff(after_ok, base));

  // Restart row with HUI_OK: opens Restart sheet and confirms back to base.
  tap(180, 448);
  Snap rsheet = take_snap();
  ArtBox rcard = color_bbox(rsheet, col_surf(), 0, 80, 350, 420);
  check(rcard.px > 25000 && abs(rcard.minx - 24) <= 1 && abs(rcard.maxy - 335) <= 1,
        "settings restart sheet: card missing bbox x=%d..%d y=%d..%d", rcard.minx, rcard.maxx,
        rcard.miny, rcard.maxy);
  save_png(g_out + "/settings_confirm_restart.png", rsheet.fb);
  tap(254, 280);
  Snap after_reboot = take_snap();
  check(halo_music_ui_screen_current() == 18, "settings restart ok: cur=%d",
        halo_music_ui_screen_current());
  check(color_bbox(after_reboot, col_surf(), 0, 80, 350, 420).px < 200,
        "settings restart ok: sheet still open after HUI_OK");
  check(snap_diff(after_reboot, base) == 0, "settings restart ok: did not restore base (%llu px)",
        (unsigned long long)snap_diff(after_reboot, base));

  // Error keeps sheet open, dims Confirm, shows unavailable; cancel marks row Unavailable.
  hui_fake_set_power_result(HUI_ERR_UNSUPP);
  tap(180, 384);
  Snap before_err = take_snap();
  tap(254, 280);
  Snap err = take_snap();
  ArtBox ecard = color_bbox(err, col_surf(), 0, 80, 350, 420);
  int eacc = count_region(err, 188, 252, 320, 308, [](uint16_t c) { return c == col_accent(); });
  int errline = ink_count(err, 40, 214, 320, 238);
  logf("// settings off error: card_px=%llu accent=%d errline=%d diff=%llu\n",
       (unsigned long long)ecard.px, eacc, errline,
       (unsigned long long)snap_diff(err, before_err));
  check(halo_music_ui_screen_current() == 18, "settings off error: cur=%d",
        halo_music_ui_screen_current());
  check(ecard.px > 25000, "settings off error: sheet closed on error");
  check(eacc == 0, "settings off error: Confirm still accent (%d px)", eacc);
  check(errline > 40, "settings off error: unavailable detail text missing (%d px)", errline);
  check(snap_diff(err, before_err) > 500, "settings off error: sheet did not redraw error");
  save_png(g_out + "/settings_error_switch_off.png", err.fb);
  tap(106, 280);  // cancel
  Snap err_cancel = take_snap();
  check(halo_music_ui_screen_current() == 18, "settings off error cancel: cur=%d",
        halo_music_ui_screen_current());
  check(color_bbox(err_cancel, col_surf(), 0, 80, 350, 420).px < 200,
        "settings off error cancel: sheet still open");
  int row22_bright = bright_count(err_cancel, 16, 356, 344, 412);
  int row22_ink = ink_count(err_cancel, 16, 356, 344, 412);
  int row23_bright = bright_count(err_cancel, 16, 420, 344, 476);
  logf("// settings off error row: switch_off bright=%d ink=%d restart bright=%d\n", row22_bright,
       row22_ink, row23_bright);
  check(row22_bright == 0 && row22_ink > 100, "settings off error: Switch off row not dim/Unavailable (bright=%d ink=%d)",
        row22_bright, row22_ink);
  check(row23_bright > 60, "settings off error: Restart row wrongly dimmed");
  // Disabled row tap does nothing.
  tap(180, 384);
  check(color_bbox(take_snap(), col_surf(), 0, 80, 350, 420).px < 200,
        "settings off error: disabled Switch off row reopened sheet");
  // Leaving Settings resets the per-visit error state.
  tap(28, 60);
  check(halo_music_ui_screen_current() == 0, "settings off leave: expected Home cur=%d",
        halo_music_ui_screen_current());
  rc = halo_music_ui_test_state("settings_end");
  check(rc == 0, "settings end reenter: rc=%d", rc);
  settle();
  Snap reenter = take_snap();
  int re_bright = bright_count(reenter, 16, 356, 344, 412);
  check(re_bright > 60, "settings end reenter: Switch off row still dim (%d bright)", re_bright);
  check(snap_diff(reenter, base) == 0, "settings end reenter: differs from base (%llu px)",
        (unsigned long long)snap_diff(reenter, base));

  // Restart error path (HUI_ERR_IO).
  hui_fake_set_power_result(HUI_ERR_IO);
  tap(180, 448);
  tap(254, 280);
  Snap rerr = take_snap();
  int racc = count_region(rerr, 188, 252, 320, 308, [](uint16_t c) { return c == col_accent(); });
  int rerrline = ink_count(rerr, 40, 214, 320, 238);
  logf("// settings restart error: accent=%d errline=%d card_px=%llu\n", racc, rerrline,
       (unsigned long long)color_bbox(rerr, col_surf(), 0, 80, 350, 420).px);
  check(color_bbox(rerr, col_surf(), 0, 80, 350, 420).px > 25000,
        "settings restart error: sheet closed on error");
  check(racc == 0 && rerrline > 40, "settings restart error: not dimmed/error shown (acc=%d line=%d)",
        racc, rerrline);
  save_png(g_out + "/settings_error_restart.png", rerr.fb);
  tap(106, 280);
  Snap rerr_cancel = take_snap();
  check(bright_count(rerr_cancel, 16, 356, 344, 412) > 60,
        "settings restart error: Switch off row wrongly dimmed");
  check(bright_count(rerr_cancel, 16, 420, 344, 476) == 0 &&
            ink_count(rerr_cancel, 16, 420, 344, 476) > 100,
        "settings restart error: Restart row not dim/Unavailable");
  hui_fake_set_power_result(HUI_ERR_UNSUPP);
  tap(28, 60);
  check(halo_music_ui_screen_current() == 0, "settings restart leave: expected Home cur=%d",
        halo_music_ui_screen_current());
}

static void check_round5_empty_scan(void) {
  logf("// --- round5 empty library + scanning ---\n");
  hui_fake_set_delay_frames(0);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  hui_fake_set_empty_library(1);
  halo_music_ui_screen_show(5);
  settle();
  Snap empty = take_snap();
  check(halo_music_ui_screen_current() == 5, "empty: cur=%d", halo_music_ui_screen_current());
  check(bright_count(empty, 0, 88, W, 200) == 0, "empty: unexpected bright content above title");
  check_text_line(empty, 212, 244, true, inter_23, "Library is empty", "empty library title");
  check_text_line(empty, 248, 276, false, inter_18, "Insert a card or start a scan",
                  "empty library sub", 28);
  int empty_title_minx = -1, empty_title_maxx = -1;
  text_ink_bbox(empty, 212, 244, true, &empty_title_minx, &empty_title_maxx);
  int nosongs_w = halo_text_width(inter_23, "No songs", 0);
  check(empty_title_minx >= 0 && (empty_title_maxx - empty_title_minx + 1) > nosongs_w + 20,
        "empty: title looks like stuck 'No songs' (width=%d, No songs=%d)",
        empty_title_maxx - empty_title_minx + 1, nosongs_w);
  save_png(g_out + "/empty_library.png", empty.fb);
  DamageRes de = damage_check();
  check(de.shadow_diff == 0 && de.fb_diff == 0, "empty: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)de.shadow_diff, (unsigned long long)de.fb_diff);

  // Empty library loading frame then Library is empty (no stuck No songs).
  hui_fake_set_delay_frames(12);
  hui_fake_set_empty_library(1);
  frame_once();
  Snap eload = take_snap();
  check_text_line(eload, 208, 248, true, inter_23, "Loading...", "empty delayed loading");
  check(row_band_bright(eload) == 0, "empty delayed: rows drawn on loading frame");
  save_png(g_out + "/empty_library_loading.png", eload.fb);
  for (int k = 1; k < 12; k++) frame_once();
  Snap epre = take_snap();
  check(bright_count(epre, 64, 210, 296, 246) > 30, "empty delayed: loading vanished early");
  frame_once();
  Snap efill = take_snap();
  check(snap_diff(efill, empty) == 0, "empty delayed: filled differs from empty reference (%llu px)",
        (unsigned long long)snap_diff(efill, empty));
  DamageRes de2 = damage_check();
  check(de2.shadow_diff == 0 && de2.fb_diff == 0, "empty delayed: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)de2.shadow_diff, (unsigned long long)de2.fb_diff);
  hui_fake_set_delay_frames(0);

  // Held scan status on empty library: clear Scanning.../progress/folder text.
  hui_fake_set_scan_status(1, 12, 3, 1, "/mnt/sd_0/Music");
  advance_frames(2);
  settle();
  Snap scan1 = take_snap();
  check_text_line(scan1, 188, 220, true, inter_23, "Scanning...", "scanning title");
  check_text_line(scan1, 226, 254, true, inter_18, "12 files, 3 tracks, 1 failed",
                  "scanning progress", 26);
  check_text_line(scan1, 258, 284, false, inter_18, "/mnt/sd_0/Music", "scanning folder", 28);
  check(bright_count(scan1, 0, 88, W, 180) == 0, "scanning: unexpected rows/content above title");
  save_png(g_out + "/scanning_held_progress.png", scan1.fb);
  int scan_surface_above = surface_px_region(scan1, 0, 88, W, 184);
  check(scan_surface_above == 0, "scanning: blank/surface box above title (%d px)", scan_surface_above);

  // Live progress update changes the progress line without stale pixels.
  hui_fake_set_scan_status(1, 120, 40, 0, "/mnt/sd_0/Music");
  advance_frames(2);
  settle();
  Snap scan2 = take_snap();
  check_text_line(scan2, 226, 254, true, inter_18, "120 files, 40 tracks", "scanning progress update", 26);
  uint64_t sdiff = snap_diff_region(scan1, scan2, 16, 222, 344, 258);
  logf("// scanning progress update diff=%llu\n", (unsigned long long)sdiff);
  check(sdiff > 200, "scanning: progress update did not redraw (%llu px)", (unsigned long long)sdiff);
  save_png(g_out + "/scanning_held_progress2.png", scan2.fb);
  DamageRes ds = damage_check();
  check(ds.shadow_diff == 0 && ds.fb_diff == 0, "scanning: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)ds.shadow_diff, (unsigned long long)ds.fb_diff);

  // Completion/clear returns to Library is empty exactly.
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  advance_frames(2);
  settle();
  Snap scan_done = take_snap();
  check(snap_diff(scan_done, empty) == 0, "scanning done: did not return to empty screen (%llu px)",
        (unsigned long long)snap_diff(scan_done, empty));

  // Auto scan on empty library: Scanning... then completion + HUI_EV_LIBRARY reopen
  // (delayed) ends at Library is empty, never stuck No songs/blank.
  hui_fake_set_delay_frames(0);
  halo_music_ui_screen_show(5);
  settle();
  hui_fake_set_delay_frames(5);
  hui_scan(1);
  frame_once();
  Snap auto_scan = take_snap();
  check_text_line(auto_scan, 188, 220, true, inter_23, "Scanning...", "scanning auto start");
  save_png(g_out + "/scanning_auto_start.png", auto_scan.fb);
  for (int i = 0; i < 40; i++) frame_once();
  settle();
  Snap auto_done = take_snap();
  int adiff = snap_diff(auto_done, empty);
  logf("// scanning auto done diff vs empty=%d\n", adiff);
  check(adiff == 0, "scanning auto done: did not settle to Library is empty (%d px)", adiff);
  DamageRes da = damage_check();
  check(da.shadow_diff == 0 && da.fb_diff == 0, "scanning auto: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)da.shadow_diff, (unsigned long long)da.fb_diff);
  hui_fake_set_delay_frames(0);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  hui_fake_set_large_library(0, 0);
}

static void check_round5_large(void) {
  logf("// --- round5 large library (5000 songs / 400 albums) ---\n");
  hui_fake_set_delay_frames(0);
  hui_fake_set_large_library(400, 5000);
  // Counts/rows through the data API.
  hui_query q;
  memset(&q, 0, sizeof q);
  q.kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  uint32_t hs = hui_list_open(&q);
  check(hs != 0 && hui_list_ready(hs), "large songs: list not ready");
  check(hui_list_count(hs) == 5000, "large songs: count=%d expected 5000", hui_list_count(hs));
  hui_row r0, rl;
  memset(&r0, 0, sizeof r0);
  memset(&rl, 0, sizeof rl);
  check(hui_list_rows(hs, 0, 1, &r0) == 1 && hui_list_rows(hs, 4999, 1, &rl) == 1,
        "large songs: rows 0/4999 unavailable");
  logf("// large songs rows: first='%s' id=%u last='%s' id=%u\n", r0.title, (unsigned)r0.id, rl.title,
       (unsigned)rl.id);
  check(r0.id >= 1 && r0.id <= 5000 && rl.id >= 1 && rl.id <= 5000 && r0.id != rl.id,
        "large songs: row ids not in 1..5000 (%u/%u)", (unsigned)r0.id, (unsigned)rl.id);
  hui_list_close(hs);
  memset(&q, 0, sizeof q);
  q.kind = HUI_LIB_ALBUMS;
  q.sort = HUI_SORT_NAME;
  uint32_t ha = hui_list_open(&q);
  check(ha != 0 && hui_list_ready(ha), "large albums: list not ready");
  check(hui_list_count(ha) == 400, "large albums: count=%d expected 400", hui_list_count(ha));
  hui_row a0;
  memset(&a0, 0, sizeof a0);
  check(hui_list_rows(ha, 0, 1, &a0) == 1, "large albums: row0 unavailable");
  uint32_t top_art = a0.art;
  logf("// large albums row0 '%s' id=%u art=%u\n", a0.title, (unsigned)a0.id, (unsigned)top_art);
  hui_list_close(ha);

  // 5000-song list: 0 cover art calls, rows render, scroll/rail jump keeps 0.
  hui_fake_reset_stats();
  halo_music_ui_screen_show(5);
  settle();
  Snap songs_top = take_snap();
  check(halo_music_ui_screen_current() == 5, "large songs: cur=%d", halo_music_ui_screen_current());
  int req_songs0 = (int)hui_fake_art_requests();
  int rows_top = 0;
  for (int i = 0; i < 6; i++) {
    int bb = bright_count(songs_top, 16, 88 + i * 64 + 4, 340, 88 + (i + 1) * 64 - 4);
    if (bb > 40) rows_top++;
  }
  logf("// large songs: art_requests=%d visible_bright_rows=%d/6\n", req_songs0, rows_top);
  check(req_songs0 == 0, "large songs: %d cover art calls expected 0", req_songs0);
  check(rows_top >= 5, "large songs: only %d/6 rows rendered", rows_top);
  save_png(g_out + "/large_songs_top.png", songs_top.fb);
  drag(180, 420, 180, 320, 10);
  settle();
  Snap songs_scroll = take_snap();
  check(snap_diff(songs_scroll, songs_top) > 1000, "large songs: drag scroll did not move content");
  check(hui_fake_art_requests() == 0, "large songs: art requests after scroll=%u",
        (unsigned)hui_fake_art_requests());
  tap(340, 470);  // letter rail jump to tail
  settle();
  Snap songs_tail = take_snap();
  check(snap_diff(songs_tail, songs_top) > 1000, "large songs: rail jump did not move content");
  int songs_tail_rows = 0;
  for (int i = 0; i < 6; i++) {
    int bb = bright_count(songs_tail, 16, 88 + i * 64 + 4, 340, 88 + (i + 1) * 64 - 4);
    if (bb > 40) songs_tail_rows++;
  }
  check(songs_tail_rows >= 5, "large songs tail: only %d/6 rows rendered", songs_tail_rows);
  check(hui_fake_art_requests() == 0, "large songs: art requests after rail=%u",
        (unsigned)hui_fake_art_requests());
  DamageRes dsl = damage_check();
  check(dsl.shadow_diff == 0 && dsl.fb_diff == 0,
        "large songs: damage mismatch shadow=%llu fb=%llu", (unsigned long long)dsl.shadow_diff,
        (unsigned long long)dsl.fb_diff);

  // 400 albums: evict the 10-slot UI thumbnail cache first so the initial top view
  // really requests its visible covers (7 rows = 7 hui_art calls).
  halo_music_ui_screen_show(3);
  settle();
  tap(340, 410);
  settle();
  tap(340, 250);
  settle();
  hui_fake_reset_stats();
  halo_music_ui_screen_show(3);
  settle();
  Snap alb_top = take_snap();
  int req_initial = (int)hui_fake_art_requests();
  logf("// large albums top: art_requests=%d (expected 7 visible rows)\n", req_initial);
  check(req_initial >= 6 && req_initial <= 8, "large albums: initial art requests=%d expected ~7", req_initial);
  for (int i = 0; i < 6; i++) {
    ArtBox b = art_bbox(alb_top, 4, 96 + i * 64, 66, 144 + i * 64);
    check(b.px > 1200, "large albums: visible row %d cover missing (%llu art px)", i,
          (unsigned long long)b.px);
  }
  save_png(g_out + "/large_albums_top.png", alb_top.fb);

  // One-row slow drag: only the one new cover entering at the bottom is requested.
  drag(180, 420, 180, 320, 12, true);
  settle();
  Snap alb_scroll = take_snap();
  int req_scroll = (int)hui_fake_art_requests();
  int d1 = req_scroll - req_initial;
  logf("// large albums slow 1-row scroll: +%d requests (total %d)\n", d1, req_scroll);
  check(d1 >= 1 && d1 <= 2, "large albums scroll: +%d art requests expected 1", d1);
  check(snap_diff(alb_scroll, alb_top) > 1000, "large albums: slow scroll did not move content");
  check(bright_count(alb_scroll, 16, 88, 340, 480) > 100, "large albums: blank after scroll");
  DamageRes dal = damage_check();
  check(dal.shadow_diff == 0 && dal.fb_diff == 0,
        "large albums scroll: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)dal.shadow_diff, (unsigned long long)dal.fb_diff);
  IdleRes aidle = idle_frames(30);
  check(aidle.bands == 0 && aidle.presents == 0 && hui_fake_art_requests() == (uint32_t)req_scroll,
        "large albums scroll: idle not clean/stats changed d=%u p=%u req=%u", aidle.dirty_frames,
        aidle.presents, (unsigned)hui_fake_art_requests());

  // Rail jump to the tail: only the 7 newly visible covers are requested.
  tap(340, 470);
  settle();
  Snap alb_tail = take_snap();
  int req_tail = (int)hui_fake_art_requests();
  int d2 = req_tail - req_scroll;
  logf("// large albums rail tail: +%d requests (total %d, 400 albums)\n", d2, req_tail);
  check(d2 >= 6 && d2 <= 8, "large albums rail: +%d art requests expected 7", d2);
  check(req_tail <= 18, "large albums: total art requests %d too high (rows left on screen)", req_tail);
  check(snap_diff(alb_tail, alb_top) > 1000, "large albums: rail jump did not move content");
  int tail_art = 0;
  for (int i = 0; i < 6; i++) {
    int y0 = 88 + i * 64 + 8;
    if (y0 + 48 <= H) tail_art += ink_count(alb_tail, 8, y0, 62, y0 + 48);
  }
  check(tail_art > 5000, "large albums tail: covers missing after rail jump (%d ink px)", tail_art);
  save_png(g_out + "/large_albums_tail.png", alb_tail.fb);
  DamageRes dat = damage_check();
  check(dat.shadow_diff == 0 && dat.fb_diff == 0,
        "large albums tail: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)dat.shadow_diff, (unsigned long long)dat.fb_diff);

  // Delayed list + cover on 400 albums after evicting top ids from the UI cache:
  // Loading -> rows with placeholder -> HUI_EV_ART fills covers to the top reference.
  tap(340, 200);
  settle();
  tap(340, 280);
  settle();
  hui_fake_set_delay_frames(12);
  hui_track favtr;
  int fav0 = (hui_get_track(1, &favtr) == HUI_OK) ? favtr.favorite : 0;
  int frc = hui_set_favorite(1, fav0 ? 0 : 1);
  check(frc == HUI_OK, "large albums delayed: set_favorite rc=%d", frc);
  Snap load;
  bool got_load = wait_scan_reopen_loading(load, 20);
  check(got_load, "large albums delayed: never showed Loading after HUI_EV_LIBRARY");
  if (got_load) {
    check_text_line(load, 208, 248, true, inter_23, "Loading...", "large albums delayed loading");
    save_png(g_out + "/large_cover_loading.png", load.fb);
    for (int k = 1; k <= 12; k++) frame_once();
    Snap ph = take_snap();
    ArtBox ptile = art_bbox(ph, 4, 96, 66, 144);
    int psurf = surface_px_region(ph, 4, 96, 66, 144);
    logf("// large albums placeholder: tile art_px=%llu surface=%d pending=%d\n",
         (unsigned long long)ptile.px, psurf, hui_art_pending(top_art, 64));
    check(ptile.px < 900 && psurf > 1000, "large albums delayed: placeholder tile missing (art=%llu surf=%d)",
          (unsigned long long)ptile.px, psurf);
    check(hui_art_pending(top_art, 64) == 1, "large albums delayed: art not pending");
    save_png(g_out + "/large_cover_placeholder.png", ph.fb);
    for (int k = 1; k < 12; k++) frame_once();
    Snap pre = take_snap();
    check(art_bbox(pre, 4, 96, 66, 144).px < 900, "large albums delayed: cover arrived early");
    frame_once();
    Snap ready = take_snap();
    ArtBox rtile = art_bbox(ready, 4, 96, 66, 144);
    logf("// large albums cover ready: tile art_px=%llu pending=%d diff_vs_top=%llu\n",
         (unsigned long long)rtile.px, hui_art_pending(top_art, 64),
         (unsigned long long)snap_diff(ready, alb_top));
    check(rtile.px > 1200, "large albums delayed: cover missing after HUI_EV_ART (%llu px)",
          (unsigned long long)rtile.px);
    check(hui_art_pending(top_art, 64) == 0, "large albums delayed: art still pending after event");
    uint64_t rdiff = snap_diff(ready, alb_top);
    check(rdiff == 0, "large albums delayed: filled screen differs from top reference (%llu px)",
          (unsigned long long)rdiff);
    save_png(g_out + "/large_cover_ready.png", ready.fb);
    DamageRes dready = damage_check();
    check(dready.shadow_diff == 0 && dready.fb_diff == 0,
          "large albums delayed: damage mismatch shadow=%llu fb=%llu",
          (unsigned long long)dready.shadow_diff, (unsigned long long)dready.fb_diff);
  }
  hui_fake_set_delay_frames(0);
  hui_fake_set_large_library(0, 0);
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  hui_fake_reset_stats();
}

static void check_round5_aliases(void) {
  hui_fake_set_delay_frames(0);
  hui_fake_set_large_library(0, 0);
  static const struct {
    const char *name;
    int cur;
  } alias[] = {
      {"toast", 0},
      {"settings_switch_off_confirm", 18},
      {"confirm_power_off", 18},
      {"settings_restart_confirm", 18},
      {"confirm_reboot", 18},
      {"loading_library", 5},
      {"large_songs", 5},
      {"scanning_library", 5},
      {"scanning_empty", 5},
  };
  for (int i = 0; i < (int)(sizeof(alias) / sizeof(alias[0])); i++) {
    int rc = halo_music_ui_test_state(alias[i].name);
    int cur = halo_music_ui_screen_current();
    check(rc == 0 && cur == alias[i].cur, "round5 alias %s: rc=%d cur=%d expected %d", alias[i].name, rc,
          cur, alias[i].cur);
  }
  hui_scan_cancel();
  hui_fake_set_scan_status(0, 0, 0, 0, "");
  hui_fake_set_large_library(0, 0);
  halo_music_ui_screen_show(0);
  settle();
}

static void run_state_library_loading(void) {
  hui_fake_set_delay_frames(0);
  int src = halo_music_ui_test_state("library_loading");
  check(src == 0, "test_state(library_loading) rc=%d", src);
  settle();
  int cur = halo_music_ui_screen_current();
  check(cur == 5, "library_loading: cur=%d expected 5", cur);
  Snap ref = take_snap();
  g_states_rendered++;

  // Delayed reopen on the settled screen (max delay 20): loading frame, then filled.
  hui_fake_set_delay_frames(20);
  hui_fake_set_large_library(0, 0);
  frame_once();
  Snap loading = take_snap();
  std::string path = g_out + "/state_library_loading.png";
  save_png(path, loading.fb);
  EdgeInfo e = analyze_edges(loading, true);
  check(e.nonblack > 500, "library_loading: blank/near-blank screen nonblack=%llu",
        (unsigned long long)e.nonblack);
  check(e.border_nonblack == 0, "library_loading: %llu non-background pixels in outer 2px border",
        (unsigned long long)e.border_nonblack);
  check(e.bright_px > 0 && e.bminx >= 10 && e.bmaxx <= 350, "library_loading: margins/bright failed");
  check(e.title_px >= 30 && e.arrow_px >= 20, "library_loading: header missing title=%d arrow=%d",
        e.title_px, e.arrow_px);
  check(row_band_bright(loading) == 0, "library_loading: rows drawn while loading");
  check_text_line(loading, 208, 248, true, inter_23, "Loading...", "state library_loading");
  DamageRes d1 = damage_check();
  check(d1.shadow_diff == 0 && d1.fb_diff == 0,
        "library_loading: loading damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)d1.shadow_diff, (unsigned long long)d1.fb_diff);
  for (int k = 1; k < 20; k++) frame_once();
  Snap pre = take_snap();
  check(row_band_bright(pre) == 0, "library_loading: filled before due frame 20");
  frame_once();
  Snap filled = take_snap();
  uint64_t diff = snap_diff(filled, ref);
  check(diff == 0, "library_loading: filled screen differs from immediate reference (%llu px)",
        (unsigned long long)diff);
  save_png(g_out + "/state_library_loading_filled.png", filled.fb);
  IdleRes idle = idle_frames(60);
  g_idle_frames += 60;
  g_idle_static_states++;
  if (idle.dirty_frames) g_idle_static_dirty++;
  check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0 && idle.display_presents == 0,
        "library_loading: idle 60f not clean bands=%u dirty=%u presents=%u disp_presents=%u",
        idle.bands, idle.dirty_frames, idle.presents, idle.display_presents);
  DamageRes d2 = damage_check();
  check(d2.shadow_diff == 0 && d2.fb_diff == 0,
        "library_loading: post-idle damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)d2.shadow_diff, (unsigned long long)d2.fb_diff);
  logf("state %-20s cur=%2d nonblack=%6llu border=%llu bright=[%d..%d,%d..%d] arrow=%d title=%d "
       "idle(d=%u p=%u) dmg=(%llu,%llu)/(%llu,%llu) png=%s\n",
       "library_loading", cur, (unsigned long long)e.nonblack, (unsigned long long)e.border_nonblack,
       e.bminx, e.bmaxx, e.bminy, e.bmaxy, e.arrow_px, e.title_px, idle.dirty_frames, idle.presents,
       (unsigned long long)d1.shadow_diff, (unsigned long long)d1.fb_diff,
       (unsigned long long)d2.shadow_diff, (unsigned long long)d2.fb_diff, path.c_str());
  hui_fake_set_delay_frames(0);
}

// ===========================================================================
// ROUND 6: 100 Hz finger motion tests, every-frame analysis and draw cost
// ===========================================================================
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

// --- Home page reference trackers (black-box from rendered frames) ---------
struct HomeIconTracker {
  const char *tag = "";
  int page = 0, row = 0, col = 0;
  int cx = 0, cy = 0, y_probe = 0;
  uint16_t palette[8] = {};
  int npal = 0;
  int ref_start = 0, ref_len = 0;
  bool ready = false;
};

static uint16_t g_rest_home[3][W * H];
static std::vector<std::pair<int16_t, int16_t>> g_title_px[3];
static HomeIconTracker g_home_trk[4];

static bool tracker_color_in(const HomeIconTracker &t, uint16_t c) {
  if (!c) return false;
  for (int i = 0; i < t.npal; i++)
    if (t.palette[i] == c) return true;
  return false;
}

static bool home_tracker_measure(const HomeIconTracker &t, const uint16_t *fb, int *dx_out) {
  if (!t.ready) return false;
  const int y = t.y_probe;
  int x = 0;
  while (x < W) {
    if (!tracker_color_in(t, fb[y * W + x])) {
      x++;
      continue;
    }
    const int s = x;
    while (x < W && tracker_color_in(t, fb[y * W + x])) x++;
    const int len = x - s;
    if (len == t.ref_len) {
      *dx_out = s - t.ref_start;
      return true;
    }
  }
  return false;
}

static void home_trackers_init(void) {
  memset(g_rest_home, 0, sizeof g_rest_home);
  for (int p = 0; p < 3; p++) {
    halo_music_ui_test_state(p == 0 ? "home" : p == 1 ? "home_page1" : "home_page2");
    settle();
    Snap s = take_snap();
    memcpy(g_rest_home[p], s.fb.data(), sizeof g_rest_home[p]);
    g_title_px[p].clear();
    for (int y = 40; y <= 84; y++)
      for (int x = 0; x < W; x++)
        if (bright(g_rest_home[p][y * W + x])) g_title_px[p].push_back({(int16_t)x, (int16_t)y});
  }
  // Four full-visible trackers covering slides 0<->1 and 1<->2 plus rubber at both ends.
  // (page,row,col) = visible icon whose dither palette row is clear of glyph/label.
  const int cfg[4][3] = {{0, 1, 1}, {1, 1, 0}, {1, 2, 1}, {2, 1, 0}};
  const char *tags[4] = {"p0R", "p1L", "p1R", "p2L"};
  static const float row_cy[3] = {136.0f, 256.0f, 376.0f};
  static const float col_cx[2] = {98.0f, 262.0f};
  for (int i = 0; i < 4; i++) {
    HomeIconTracker &t = g_home_trk[i];
    t.tag = tags[i];
    t.page = cfg[i][0];
    t.row = cfg[i][1];
    t.col = cfg[i][2];
    t.cx = (int)col_cx[t.col];
    t.cy = (int)row_cy[t.row];
    t.y_probe = t.cy + 30;
    const uint16_t *ref = g_rest_home[t.page];
    // collect the 4 dither colors in the interior of the circle at the probe row
    for (int x = t.cx - 20; x <= t.cx + 20; x++) {
      uint16_t c = ref[t.y_probe * W + x];
      if (!c || c == col_text() || c == col_text2()) continue;
      bool have = false;
      for (int k = 0; k < t.npal; k++)
        if (t.palette[k] == c) have = true;
      if (!have && t.npal < 8) t.palette[t.npal++] = c;
    }
    int x = 0;
    t.ready = false;
    while (x < W) {
      if (!tracker_color_in(t, ref[t.y_probe * W + x])) {
        x++;
        continue;
      }
      const int s = x;
      while (x < W && tracker_color_in(t, ref[t.y_probe * W + x])) x++;
      if (s <= t.cx && x - 1 >= t.cx) {
        t.ref_start = s;
        t.ref_len = x - s;
        t.ready = t.ref_len >= 60;
        break;
      }
    }
    logf("// motion home tracker %s page=%d row=%d col=%d palette=%d ref_start=%d ref_len=%d ready=%d\n",
         t.tag, t.page, t.row, t.col, t.npal, t.ref_start, t.ref_len, (int)t.ready);
    check(t.ready, "motion home tracker %s failed to find reference icon (palette=%d len=%d)", t.tag,
          t.npal, t.ref_len);
  }
}

struct TitleJudge {
  int matched[3] = {0, 0, 0};
  int visible[3] = {0, 0, 0};
  int unexpected = 0;
};
static uint8_t g_title_mask[45 * W];

// dx[p] = integer horizontal offset of page p content relative to its rest position.
static TitleJudge home_title_judge(const uint16_t *fb, const int dx[3], double off) {
  TitleJudge r;
  memset(g_title_mask, 0, sizeof g_title_mask);
  for (int p = 0; p < 3; p++) {
    const bool visible = fabs((double)p - off) < 0.999;
    if (!visible) continue;
    for (auto &pt : g_title_px[p]) {
      const int nx = (int)pt.first + dx[p];
      const int y = (int)pt.second;
      if (nx < 0 || nx >= W) continue;
      g_title_mask[(y - 40) * W + nx] = 1;
      r.visible[p]++;
      if (bright(fb[y * W + nx])) r.matched[p]++;
    }
  }
  for (int y = 40; y <= 84; y++)
    for (int x = 0; x < W; x++) {
      if (!bright(fb[y * W + x])) continue;
      if (!g_title_mask[(y - 40) * W + x]) r.unexpected++;
    }
  return r;
}

static double pager_expected_off(int P, const HaloFinger &f) {
  double o = (double)P - (double)(f.x - f.x0) / (double)W;
  if (o < 0.0) o = -0.25 * (1.0 - 1.0 / (1.0 - o * 2.0));
  if (o > 2.0) o = 2.0 + 0.25 * (1.0 - 1.0 / (1.0 + (o - 2.0) * 2.0));
  return o;
}

static int count_region_diff(const uint16_t *a, const uint16_t *b, int y0, int y1) {
  int n = 0;
  for (int y = y0; y < y1; y++)
    for (int x = 0; x < W; x++)
      if (a[y * W + x] != b[y * W + x]) n++;
  return n;
}

struct HomeScenarioResult {
  double max_pos_err = 0.0;
  double max_step = 0.0;
  double max_post_step = 0.0;
  double max_err_at = 0.0;
  int frames = 0, active_frames = 0, slop_frames = 0;
  int missing_pos = 0, nonmono = 0, zero_motion = 0, step_excess = 0;
  int title_bad = 0, title_unexpected = 0;
  int hold_drift = 0;
  int title_pages_seen = 0;
  int both_title_frames = 0;
  int both_icon_frames = 0;
  double mid_off = 99.0;
  bool mid_both_icons = false;
  int target = -1;
  double final_off = 0.0;
  int final_diff = 0;
};

static void run_home_scenario(const char *name, int start_page, int x0, int y0, int x1, int y1,
                              double speed, double hold_ms, bool need_both_icons_mid,
                              bool need_both_titles) {
  halo_music_ui_test_state(start_page == 0 ? "home" : start_page == 1 ? "home_page1" : "home_page2");
  settle();
  motion_reset_baseline();
  MotionScript sc;
  sc.t0 = g_now_us;
  sc.idx = 0;
  motion_add_drag(sc, 0.0, x0, y0, x1, y1, speed, hold_ms, true);

  HomeScenarioResult R;
  motion_cost_begin(name);
  const int P = start_page;
  bool prev_drag = false, have_target = false, release_seen = false;
  int release_dir = 0;
  double prev_fx = 0, prev_pos = 0, post_prev_pos = 0;
  double last_drag_off = (double)P, last_drag_vx = 0;
  double prev_hold_fx = 0;
  int quiet = 0;
  int title_seen_mask = 0;
  double mid_diff = 99.0;

  for (int fi = 0; fi < 700; fi++) {
    MotionFrame m = motion_frame(sc);
    R.frames++;
    const uint16_t *fb = hiby_display_host_fb();

    int trk_dx[4] = {0};
    bool trk_ok[4];
    for (int i = 0; i < 4; i++) trk_ok[i] = home_tracker_measure(g_home_trk[i], fb, &trk_dx[i]);
    int anchor_page = -1, anchor_dx = 0;
    bool have_meas = false;
    for (int i = 0; i < 4; i++) {
      if (!trk_ok[i]) continue;
      // dx[q] = dx[p] + (q - p) * W. Check all valid trackers agree.
      if (!have_meas) {
        have_meas = true;
        anchor_page = g_home_trk[i].page;
        anchor_dx = trk_dx[i];
      } else {
        int pred = anchor_dx + (g_home_trk[i].page - anchor_page) * W;
        if (abs(pred - trk_dx[i]) > 2) R.nonmono++;  // trackers disagree: pages not rigidly sliding
      }
    }
    double off_meas = (double)P;
    double pos = 0.0;
    int dx_all[3] = {0, 0, 0};
    if (have_meas) {
      off_meas = (double)anchor_page - (double)anchor_dx / (double)W;
      for (int q = 0; q < 3; q++) dx_all[q] = anchor_dx + (q - anchor_page) * W;
      pos = (double)(P - off_meas) * (double)W;
    }

    // Title geometry matches the shifted page titles (or is reported as a swap/fixed title).
    if (have_meas) {
      TitleJudge tj = home_title_judge(fb, dx_all, off_meas);
      for (int p = 0; p < 3; p++) {
        if (tj.visible[p] >= 8) {
          title_seen_mask |= (1 << p);
          if (tj.matched[p] < tj.visible[p] - 2) R.title_bad++;
        }
      }
      if (tj.unexpected > 4) {
        R.title_bad++;
        R.title_unexpected += tj.unexpected;
      }
      int seen_pages = 0;
      for (int p = 0; p < 3; p++)
        if (tj.matched[p] > 4) seen_pages++;
      if (seen_pages >= 2) R.both_title_frames++;
      // both pages visible mid-slide (both icon trackers are full icons on screen)
      if (m.down && m.dragging) {
        double dmid = fabs(off_meas - 0.5);
        if (dmid < mid_diff) {
          mid_diff = dmid;
          R.mid_off = off_meas;
          bool b0 = false, b1 = false;
          for (int i = 0; i < 4; i++)
            if (trk_ok[i]) {
              if (g_home_trk[i].page == 0) b0 = true;
              if (g_home_trk[i].page == 1) b1 = true;
            }
          R.mid_both_icons = b0 && b1;
        }
        if (trk_ok[0] && trk_ok[1]) R.both_icon_frames++;
      }
    }


    const bool drag_frame = m.down && m.dragging && !m.released;
    if (drag_frame) {
      if (!prev_drag) {
        prev_drag = true;
        prev_fx = m.fx;
        prev_pos = pos;
        prev_hold_fx = m.fx;
      } else {
        // active drag continuation
      }
      R.active_frames++;
      if (!have_meas) {
        R.missing_pos++;
      } else {
        double off_exp = pager_expected_off(P, halo_finger);
        double exp_pos = (double)(P - off_exp) * (double)W;
        double err = fabs(pos - exp_pos);
        if (err > R.max_pos_err) {
          R.max_pos_err = err;
          R.max_err_at = off_exp;
        }
        // per-frame motion checks (skip the touch-slop start frame)
        if (R.active_frames > 1) {
          double fdelta = m.fx - prev_fx;
          double pdelta = pos - prev_pos;
          if (fabs(fdelta) >= 1.0) {
            if (fabs(pdelta) < 1.0) R.zero_motion++;
            if (pdelta * fdelta < -0.5) R.nonmono++;
            if (fabs(pdelta) > fabs(fdelta) + 1.5) R.step_excess++;
          } else if (fabs(fdelta) < 0.2 && fabs(pdelta) > 1.0) {
            R.hold_drift++;
          }
          if (fabs(pdelta) > R.max_step) R.max_step = fabs(pdelta);
        }
        prev_fx = m.fx;
        prev_pos = pos;
      }
      last_drag_off = pager_expected_off(P, halo_finger);
      last_drag_vx = halo_finger.vx;
    } else if (prev_drag && m.released) {
      // release frame: Pager picks the target from off.x and off.v of the last drag frame
      prev_drag = false;
      release_seen = true;
      double v = -(double)last_drag_vx / (double)W;
      double moved = last_drag_off - (double)P;
      int to = P;
      if (v > 0.6 || (moved > 0.33 && v > -0.6)) to = P + 1;
      else if (v < -0.6 || (moved < -0.33 && v < 0.6)) to = P - 1;
      if (to < 0) to = 0;
      if (to > 2) to = 2;
      R.target = to;
      have_target = true;
      double target_pos = (double)(P - to) * (double)W;
      release_dir = (target_pos >= prev_pos) ? 1 : -1;
      post_prev_pos = prev_pos;
      if (have_meas) {
        double pdelta = pos - post_prev_pos;
        if (fabs(pos - target_pos) > 2.0 && pdelta * release_dir < -0.5) R.nonmono++;
        if ((pos - target_pos) * release_dir > 1.5) R.nonmono++;  // overshoot past target
        if (fabs(pdelta) > R.max_post_step) R.max_post_step = fabs(pdelta);
        post_prev_pos = pos;
      } else {
        R.missing_pos++;
      }
    } else if (have_target && release_seen && !m.down) {
      if (!have_meas) {
        R.missing_pos++;
      } else {
        double target_pos = (double)(P - R.target) * (double)W;
        double pdelta = pos - post_prev_pos;
        if (fabs(pos - target_pos) > 2.0 && pdelta * release_dir < -0.5) R.nonmono++;
        if ((pos - target_pos) * release_dir > 1.5) R.nonmono++;  // overshoot past target
        if (fabs(pdelta) > R.max_post_step) R.max_post_step = fabs(pdelta);
        post_prev_pos = pos;
        // no jump >65 px/frame on the critical snap (max theoretical ~49 px/frame for 0.5 page)
        if (fabs(pdelta) > 65.0) R.step_excess++;
      }
    } else if (m.down && !m.dragging) {
      R.slop_frames++;
    }

    if (release_seen && sc.idx >= sc.ev.size() && m.bands == 0 && m.changed == 0)
      quiet++;
    else
      quiet = 0;
    if (release_seen && sc.idx >= sc.ev.size() && quiet >= 6 && fi > 8) break;
  }
  motion_cost_end();

  R.final_off = R.target;
  if (have_target) {
    const uint16_t *fb = hiby_display_host_fb();
    R.final_diff = count_region_diff(fb, g_rest_home[R.target], 36, H);
  }
  R.title_pages_seen = (title_seen_mask & 1 ? 1 : 0) + (title_seen_mask & 2 ? 1 : 0) +
                       (title_seen_mask & 4 ? 1 : 0);

  char lbl[64];
  snprintf(lbl, sizeof lbl, "motion %s", name);
  check(R.max_pos_err <= 1.5, "%s: content-vs-finger max err %.2f px (expected <=1.5 px)", lbl, R.max_pos_err);
  check(R.missing_pos == 0, "%s: %d frames had no measurable page content", lbl, R.missing_pos);
  check(R.nonmono == 0, "%s: %d direction reversals / tracker disagreements / overshoots", lbl, R.nonmono);
  check(R.zero_motion == 0, "%s: %d frames without content motion while finger moved", lbl, R.zero_motion);
  check(R.step_excess == 0, "%s: %d frame steps larger than finger speed allows", lbl, R.step_excess);
  check(R.hold_drift == 0, "%s: %d hold frames with content drift >1 px", lbl, R.hold_drift);
  check(R.title_bad == 0, "%s: title band mismatch frames=%d unexpected_px=%d", lbl, R.title_bad,
        R.title_unexpected);
  check(R.final_diff == 0, "%s: final rest page %d differs from reference in %d px", lbl, R.target,
        R.final_diff);
  if (need_both_icons_mid) {
    check(R.both_icon_frames > 0 && R.mid_both_icons && fabs(R.mid_off - 0.5) <= 0.05,
          "%s: both pages not visible halfway (frames=%d mid_off=%.3f icons=%d)", lbl,
          R.both_icon_frames, R.mid_off, (int)R.mid_both_icons);
  }
  if (need_both_titles) {
    check(R.both_title_frames > 0 && R.title_pages_seen >= 2,
          "%s: both page titles never visible together/at all (frames=%d pages=%d)", lbl,
          R.both_title_frames, R.title_pages_seen);
  }
  logf("// motion %s frames=%d active=%d slop=%d target=%d max_err=%.2fpx max_step=%.1f max_post=%.1f "
       "both_icon_frames=%d mid_off=%.3f mid_both=%d both_title_frames=%d title_pages=%d final_diff=%d\n",
       name, R.frames, R.active_frames, R.slop_frames, R.target, R.max_pos_err, R.max_step,
       R.max_post_step, R.both_icon_frames, R.mid_off, (int)R.mid_both_icons, R.both_title_frames,
       R.title_pages_seen, R.final_diff);

  DamageRes d = damage_check();
  check(d.shadow_diff == 0 && d.fb_diff == 0, "motion %s: settled damage mismatch shadow=%llu fb=%llu",
        name, (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
}

static void check_motion_home(void) {
  home_trackers_init();
  logf("// motion home slow/flick/release/rubber (100 Hz reports, every 60 Hz frame)\n");
  run_home_scenario("home_slow_0to1", 0, 320, 200, 120, 200, 240.0, 90.0, true, true);
  run_home_scenario("home_slow_1to0", 1, 40, 200, 240, 200, 240.0, 90.0, true, true);
  run_home_scenario("home_flick_0to1", 0, 320, 200, 140, 200, 1500.0, 0.0, false, false);
  run_home_scenario("home_flick_1to0", 1, 40, 200, 220, 200, 1500.0, 0.0, false, false);
  run_home_scenario("home_release20_0", 0, 320, 200, 248, 200, 200.0, 90.0, false, false);
  run_home_scenario("home_release20_1", 1, 40, 200, 112, 200, 200.0, 90.0, false, false);
  run_home_scenario("home_release50_0", 0, 320, 200, 140, 200, 300.0, 90.0, true, true);
  run_home_scenario("home_release50_1", 1, 40, 200, 220, 200, 300.0, 90.0, true, true);
  run_home_scenario("home_rubber_first", 0, 100, 200, 210, 200, 600.0, 90.0, false, false);
  run_home_scenario("home_rubber_last", 2, 260, 200, 150, 200, 600.0, 90.0, false, false);
  // Re-grab a page while its settle spring is still moving: position must stay continuous.
  {
    halo_music_ui_test_state("home");
    settle();
    motion_reset_baseline();
    MotionScript sc;
    sc.t0 = g_now_us;
    uint64_t up1 = motion_add_drag(sc, 0.0, 320, 200, 140, 200, 300.0, 90.0, true);  // 50% release -> settles 0->1
    double t_after = ((double)up1 - (double)sc.t0) / 1000.0;
    // New touch-down ~50 ms after the up event (about 30 ms after the release frame, mid-spring),
    // then immediate fast drag left so drag_start happens while the spring is still far from target.
    double s2 = t_after + 50.0;
    motion_add(sc, s2, 0, 200, 200);
    motion_add(sc, s2 + 10.0, 0, 185, 200);
    motion_add(sc, s2 + 20.0, 0, 170, 200);
    motion_add(sc, s2 + 30.0, 0, 155, 200);
    motion_add(sc, s2 + 40.0, 0, 140, 200);
    for (int i = 5; i <= 12; i++) motion_add(sc, s2 + i * 10.0, 0, 140, 200);
    motion_add(sc, s2 + 130.0, 1, 140, 200);
    motion_cost_begin("home_regrab");
    int frames = 0, releases = 0, release_seen = false, quiet = 0;
    bool drag_started = false, have_dragstart = false, release_seen2 = false;
    double prev_pos = 0, dragstart_pos = 0, dragstart_fx = 0;
    double max_err = 0, max_dragstart_jump = 0, max_frame_jump = 0, max_follow_err = 0;
    double prev_off = 0;
    int missing = 0;
    for (int fi = 0; fi < 240; fi++) {
      MotionFrame m = motion_frame(sc);
      frames++;
      const uint16_t *fb = hiby_display_host_fb();
      bool have_meas = false;
      double off_meas = 0.0;
      for (int i = 0; i < 4; i++) {
        int dx = 0;
        if (home_tracker_measure(g_home_trk[i], fb, &dx)) {
          have_meas = true;
          off_meas = (double)g_home_trk[i].page - (double)dx / 360.0;
          break;
        }
      }
      double pos = (0.0 - off_meas) * 360.0;  // content x of page 0
      // compare rendered page icons against the live pager offset hook
      if (have_meas) {
        double off_hook = (double)halo_music_ui_test_pager_offset();
        double err = fabs(off_meas - off_hook) * 360.0;
        if (err > max_err) max_err = err;
        if (fi > 0) {
          double dj = fabs(pos - prev_pos);
          if (dj > max_frame_jump) max_frame_jump = dj;
        }
      } else {
        missing++;
      }
      if (m.released) {
        releases++;
        if (releases == 1) release_seen = true;
        if (releases == 2) release_seen2 = true;
        drag_started = false;
      }
      if (m.drag_start) {
        if (have_meas) {
          // Continuous re-grab: on the drag-start frame position must not jump (private pager
          // starts from current off.x; old in-place/page-snap pager jumps to integer page).
          // Ignore the first drag (from rest): touch slop catch-up is allowed there.
          if (releases >= 1) {
            double dj = fabs(pos - prev_pos);
            if (dj > max_dragstart_jump) max_dragstart_jump = dj;
          }
          dragstart_pos = pos;
          dragstart_fx = m.fx;
          have_dragstart = true;
        } else {
          missing++;
        }
        drag_started = true;
      }
      if (m.down && m.dragging && have_dragstart && releases == 1) {
        if (have_meas) {
          double exp_pos = dragstart_pos + ((double)m.fx - dragstart_fx);
          double e = fabs(pos - exp_pos);
          if (e > max_follow_err) max_follow_err = e;
        } else {
          missing++;
        }
      }
      if (have_meas) prev_pos = pos;
      if (have_meas) prev_off = off_meas;
      (void)prev_off;
      if (release_seen2 && sc.idx >= sc.ev.size() && m.bands == 0 && m.changed == 0)
        quiet++;
      else
        quiet = 0;
      if (release_seen2 && sc.idx >= sc.ev.size() && quiet >= 6 && fi > 20) break;
    }
    motion_cost_end();
    char lblr[64];
    snprintf(lblr, sizeof lblr, "motion home_regrab");
    check(missing == 0, "%s: %d frames had no measurable page content", lblr, missing);
    check(release_seen && release_seen2, "%s: expected two releases (saw %d)", lblr, releases);
    check(max_dragstart_jump <= 3.0, "%s: page jumped %.1f px on drag-start while settling (expected <=3 px)",
          lblr, max_dragstart_jump);
    check(max_err <= 1.5, "%s: rendered content vs pager offset max err %.2f px", lblr, max_err);
    check(max_follow_err <= 1.5, "%s: re-grab followed new finger with err %.2f px", lblr, max_follow_err);
    logf("// motion home_regrab frames=%d releases=%d dragstart_jump=%.1fpx max_frame_jump=%.1fpx "
         "pixel_err=%.2fpx follow_err=%.2fpx\n",
         frames, releases, max_dragstart_jump, max_frame_jump, max_err, max_follow_err);
    DamageRes dr = damage_check();
    check(dr.shadow_diff == 0 && dr.fb_diff == 0, "motion home_regrab: settled damage mismatch shadow=%llu fb=%llu",
          (unsigned long long)dr.shadow_diff, (unsigned long long)dr.fb_diff);
  }
}

// --- List motion tracker ----------------------------------------------------
struct ListTracker {
  static const int Y0 = 88;
  static const int N = H - Y0;
  uint32_t prev[N] = {};
  bool have = false;
  static uint32_t hash_row(const uint16_t *fb, int y) {
    uint32_t h = 2166136261u;
    for (int x = 16; x < 316; x++) {
      h ^= fb[y * W + x];
      h *= 16777619u;
    }
    return h;
  }
  void init(const uint16_t *fb) {
    for (int i = 0; i < N; i++) prev[i] = hash_row(fb, Y0 + i);
    have = true;
  }
  // returns content shift vs previous frame (positive down), -999 if no confident match
  int step(const uint16_t *fb, int max_step, int ex_y0, int ex_y1, int *cost_out) {
    if (!have) return -999;
    uint32_t cur[N];
    for (int i = 0; i < N; i++) cur[i] = hash_row(fb, Y0 + i);
    int best = 0, bestcost = 1 << 30;
    for (int d = -max_step; d <= max_step; d++) {
      int cost = 0;
      for (int i = 0; i < N; i++) {
        int j = i - d;
        if (j < 0 || j >= N) continue;
        int cy = Y0 + i, py = Y0 + j;
        if (ex_y0 >= 0 && cy >= ex_y0 && cy <= ex_y1) continue;
        if (ex_y0 >= 0 && py >= ex_y0 && py <= ex_y1) continue;
        if (cur[i] != prev[j]) cost++;
      }
      if (cost < bestcost || (cost == bestcost && abs(d) < abs(best))) {
        bestcost = cost;
        best = d;
      }
    }
    for (int i = 0; i < N; i++) prev[i] = cur[i];
    if (cost_out) *cost_out = bestcost;
    return best;
  }
};

struct ListRes {
  int frames = 0, active = 0;
  int touch_jump = 0, dragstart_jump = 0, track_bad = 0, hook_bad = 0;
  int zero_motion = 0, nonmono = 0, step_excess = 0, hold_drift = 0;
  int post_move = 0;
  double max_err = 0.0, max_fling_err = 0.0;
  int final_scroll_ok = 1;
};

static void run_list_scenario(const char *name, MotionScript &sc, int expected_releases) {
  halo_music_ui_screen_show(5);  // Songs (56 rows)
  settle();
  // Event timestamps were generated relative to the old t0; re-anchor to the current frame clock.
  {
    uint64_t new_t0 = g_now_us;
    int64_t shift = (int64_t)new_t0 - (int64_t)sc.t0;
    for (auto &e : sc.ev) e.t_us = (uint64_t)((int64_t)e.t_us + shift);
    sc.t0 = new_t0;
    sc.idx = 0;
  }
  const float scroll0 = halo_music_ui_test_list_scroll();
  motion_reset_baseline();
  const uint16_t *fbi = hiby_display_host_fb();
  ListTracker tr;
  tr.init(fbi);
  ListRes R;
  motion_cost_begin(name);
  double total_shift = 0.0, anchor_shift = 0.0, anchor_fy = 0.0, prev_fy = 0.0;
  bool prev_drag = false, have_prev_drag = false, drag_started = false;
  int releases = 0;
  bool fling_active = false;
  double fling_base = 0.0, fling_sim = 0.0, fling_v = 0.0;
  double touch_y = 0.0;
  int quiet = 0;
  const double dt = 1.0 / 60.0;
  for (int fi = 0; fi < 800; fi++) {
    MotionFrame m = motion_frame(sc);
    R.frames++;
    const uint16_t *fb = hiby_display_host_fb();

    if (m.pressed) {
      touch_y = m.fy;
      int cost = 0;
      int dy = tr.step(fb, 4, (int)touch_y - 72, (int)touch_y + 72, &cost);
      if (dy != 0 || cost != 0) R.touch_jump++;
      fling_active = false;
      drag_started = false;
      have_prev_drag = false;
      continue;
    }
    if (!drag_started && m.down && !m.dragging) {
      // slop/hold frames before drag start: content must stay put (highlight row excluded)
      int cost = 0;
      int dy = tr.step(fb, 4, (int)touch_y - 72, (int)touch_y + 72, &cost);
      if (dy != 0 || cost != 0) R.touch_jump++;
      continue;
    }
    if (m.drag_start) {
      int cost = 0;
      int dy = tr.step(fb, 4, (int)touch_y - 72, (int)touch_y + 72, &cost);
      if (dy != 0 || cost != 0) R.dragstart_jump++;
      tr.init(fb);
      drag_started = true;
      prev_drag = true;
      have_prev_drag = false;
      anchor_shift = total_shift;
      anchor_fy = m.fy;
      prev_fy = m.fy;
      continue;
    }
    if (m.down && m.dragging && drag_started) {
      R.active++;
      int cost = 0;
      int dy = tr.step(fb, 45, -1, -1, &cost);
      if (cost != 0 || dy == -999) R.track_bad++;
      total_shift += dy;
      double exp = anchor_shift + ((double)m.fy - anchor_fy);
      double err = fabs(total_shift - exp);
      if (err > R.max_err) R.max_err = err;
      if (have_prev_drag) {
        double fdelta = (double)m.fy - prev_fy;
        if (fabs(fdelta) >= 1.0) {
          if (fabs((double)dy) < 1.0) R.zero_motion++;
          if ((double)dy * fdelta < -0.5) R.nonmono++;
          if (fabs((double)dy) > fabs(fdelta) + 1.5) R.step_excess++;
        } else if (fabs(fdelta) < 0.2 && fabs((double)dy) > 1.0) {
          R.hold_drift++;
        }
      }
      prev_fy = m.fy;
      have_prev_drag = true;
      double hook_shift = (double)lroundf(halo_music_ui_test_list_scroll()) - (double)lroundf(scroll0);
      if (fabs(total_shift - hook_shift) > 1.0) R.hook_bad++;
      prev_drag = true;
      continue;
    }
    if (prev_drag && m.released) {
      R.active++;
      int cost = 0;
      int dy = tr.step(fb, 60, -1, -1, &cost);
      if (cost != 0 || dy == -999) R.track_bad++;
      releases++;
      fling_base = total_shift;
      total_shift += dy;
      fling_sim = 0.0;
      fling_v = m.vy;
      fling_active = true;
      // release frame integrates v*dt once and decays
      double prev_sim = fling_sim;
      fling_sim += fling_v * dt;
      fling_v *= exp(-dt * 3.2);
      if (fabs(fling_v) < 8.0) fling_v = 0.0;
      double exp_step = fling_sim - prev_sim;
      double ferr = fabs((total_shift - fling_base) - fling_sim);
      if (ferr > R.max_fling_err) R.max_fling_err = ferr;
      if (fabs(exp_step) >= 1.0 && fabs((double)dy) < 1.0) R.zero_motion++;
      if (fabs(exp_step) > 0.5 && (double)dy * exp_step < -0.5) R.nonmono++;
      if (fabs((double)dy) > fabs(exp_step) + 1.5) R.step_excess++;
      double hook_shift = (double)lroundf(halo_music_ui_test_list_scroll()) - (double)lroundf(scroll0);
      if (fabs(total_shift - hook_shift) > 1.0) R.hook_bad++;
      prev_drag = false;
      drag_started = false;
      have_prev_drag = false;
      continue;
    }
    if (releases > 0 && !m.down) {
      int cost = 0;
      int dy = tr.step(fb, 60, -1, -1, &cost);
      if (cost != 0 || dy == -999) R.track_bad++;
      if (fling_active) {
        double prev_sim = fling_sim;
        fling_sim += fling_v * dt;
        fling_v *= exp(-dt * 3.2);
        if (fabs(fling_v) < 8.0) fling_v = 0.0;
        double exp_step = fling_sim - prev_sim;
        total_shift += dy;
        double ferr = fabs((total_shift - fling_base) - fling_sim);
        if (ferr > R.max_fling_err) R.max_fling_err = ferr;
        if (fabs(exp_step) >= 1.0 && fabs((double)dy) < 1.0) R.zero_motion++;
        if (fabs(exp_step) > 0.5 && (double)dy * exp_step < -0.5) R.nonmono++;
        if (fabs((double)dy) > fabs(exp_step) + 1.5) R.step_excess++;
        if (fabs(fling_v) < 0.01 && fabs(exp_step) < 0.25) fling_active = false;
        double hook_shift = (double)lroundf(halo_music_ui_test_list_scroll()) - (double)lroundf(scroll0);
        if (fabs(total_shift - hook_shift) > 1.0) R.hook_bad++;
      } else {
        total_shift += dy;
        if (dy != 0) R.post_move++;
        double hook_shift = (double)lroundf(halo_music_ui_test_list_scroll()) - (double)lroundf(scroll0);
        if (fabs(total_shift - hook_shift) > 1.0) R.hook_bad++;
      }
    }
    if (releases >= expected_releases && sc.idx >= sc.ev.size() && m.bands == 0 && m.changed == 0)
      quiet++;
    else
      quiet = 0;
    if (releases >= expected_releases && sc.idx >= sc.ev.size() && quiet >= 6 && fi > 10) break;
  }
  motion_cost_end();
  if (halo_music_ui_test_list_flinging()) R.final_scroll_ok = 0;
  char lbl[64];
  snprintf(lbl, sizeof lbl, "motion %s", name);
  check(R.touch_jump == 0, "%s: %d touch-down frames moved the list", lbl, R.touch_jump);
  check(R.dragstart_jump == 0, "%s: %d drag-start frames moved the list", lbl, R.dragstart_jump);
  check(R.track_bad == 0, "%s: %d frames with unexpected list pixel-hash cost", lbl, R.track_bad);
  check(R.hook_bad == 0, "%s: %d frames where drawn shift differs from list.scroll", lbl, R.hook_bad);
  check(R.max_err <= 1.5, "%s: content-vs-finger max err %.2f px (expected <=1.5)", lbl, R.max_err);
  check(R.max_fling_err <= 2.5, "%s: fling trajectory max err %.2f px (expected <=2.5)", lbl, R.max_fling_err);
  check(R.zero_motion == 0, "%s: %d frames without content motion while moving", lbl, R.zero_motion);
  check(R.nonmono == 0, "%s: %d direction reversals", lbl, R.nonmono);
  check(R.step_excess == 0, "%s: %d steps larger than velocity allows", lbl, R.step_excess);
  check(R.hold_drift == 0, "%s: %d hold frames with drift", lbl, R.hold_drift);
  check(R.post_move == 0, "%s: %d frames moved after settling", lbl, R.post_move);
  check(R.final_scroll_ok, "%s: list still flinging at end", lbl);
  logf("// motion %s frames=%d active=%d max_err=%.2fpx max_fling_err=%.2fpx zero=%d nonmono=%d "
       "step_excess=%d track_bad=%d hook_bad=%d touch_jump=%d dragstart_jump=%d post_move=%d\n",
       name, R.frames, R.active, R.max_err, R.max_fling_err, R.zero_motion, R.nonmono, R.step_excess,
       R.track_bad, R.hook_bad, R.touch_jump, R.dragstart_jump, R.post_move);
  DamageRes d = damage_check();
  check(d.shadow_diff == 0 && d.fb_diff == 0, "motion %s: settled damage mismatch shadow=%llu fb=%llu", name,
        (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
}

static void check_motion_list(void) {
  logf("// motion list drag/fling/regrab (100 Hz reports, every 60 Hz frame)\n");
  {
    MotionScript s;
    s.t0 = g_now_us;
    motion_add_drag(s, 0.0, 180, 420, 180, 220, 300.0, 90.0, true);
    run_list_scenario("list_drag", s, 1);
  }
  {
    MotionScript s;
    s.t0 = g_now_us;
    motion_add_drag(s, 0.0, 180, 420, 180, 240, 1500.0, 0.0, true);
    run_list_scenario("list_fling", s, 1);
  }
  {
    MotionScript s;
    s.t0 = g_now_us;
    uint64_t up1 = motion_add_drag(s, 0.0, 180, 420, 180, 240, 1500.0, 0.0, true);
    double t_after = ((double)up1 - (double)s.t0) / 1000.0;
    double start2 = t_after + 180.0;  // touch during the fling
    motion_add(s, start2, 0, 180, 300);
    for (int i = 1; i <= 6; i++) motion_add(s, start2 + i * 10.0, 0, 180, 300);
    double d2 = start2 + 70.0;
    for (int i = 1; i <= 20; i++) motion_add(s, d2 + i * 10.0, 0, 180, 300 - i * 5);
    double t2 = d2 + 200.0;
    for (int i = 1; i <= 8; i++) motion_add(s, t2 + i * 10.0, 0, 180, 200);
    motion_add(s, t2 + 90.0, 1, 180, 200);
    run_list_scenario("list_regrab", s, 2);
  }
}

// --- halo_nav push/pop / edge-back ------------------------------------------
static HaloEase g_nav_ease;
static uint16_t g_nav_child_rest[W * H];
static int g_nav_child_minx = 0;
static double g_nav_red_ref_cx = 0.0;

static bool nav_red_measure(const uint16_t *fb, double *cx, int *count) {
  double sx = 0.0;
  int n = 0;
  for (int y = 94; y <= 180; y++)
    for (int x = 0; x <= 156; x++) {
      uint16_t c = fb[y * W + x];
      int r = r8of(c), g = g8of(c), b = b8of(c);
      if (r >= 8 && r > g * 1.6 && r > b * 1.3) {
        sx += x;
        n++;
      }
    }
  if (n < 60) return false;
  *cx = sx / (double)n;
  *count = n;
  return true;
}

static bool nav_upper_measure(const uint16_t *fb, double alpha, int *minx, int *ink) {
  int th = (int)(alpha * 110.0);
  if (th < 2) th = 2;
  int mn = W, n = 0;
  for (int y = 90; y <= 470; y++)
    for (int x = 0; x < W; x++)
      if (maxch(fb[y * W + x]) >= th) {
        n++;
        if (x < mn) mn = x;
      }
  if (n < 20) return false;
  *minx = mn;
  *ink = n;
  return true;
}

struct NavCheck {
  int frames = 0, frames_with_damage = 0, missing_motion = 0;
  int missing_upper = 0, missing_lower = 0, bad_upper = 0, bad_lower = 0;
  int nonmono = 0, step_excess = 0;
  double max_upper_err = 0.0, max_lower_err = 0.0;
  int final_diff = 0;
  double unobserved_active_frames = 0;
};

static void nav_assert(const char *name, NavCheck &R, bool expect_damage_every_frame) {
  char lbl[64];
  snprintf(lbl, sizeof lbl, "motion %s", name);
  check(R.bad_upper == 0, "%s: %d frames where upper screen x mismatched expected", lbl, R.bad_upper);
  check(R.bad_lower == 0, "%s: %d frames where lower home x mismatched expected", lbl, R.bad_lower);
  check(R.nonmono == 0, "%s: %d direction reversals", lbl, R.nonmono);
  check(R.step_excess == 0, "%s: %d steps larger than motion allows", lbl, R.step_excess);
  check(R.final_diff == 0, "%s: final rest differs from reference in %d px", lbl, R.final_diff);
  if (expect_damage_every_frame)
    check(R.missing_motion == 0, "%s: %d transition frames without damage/motion", lbl, R.missing_motion);
  logf("// motion %s frames=%d damage_frames=%d missing_motion=%d max_upper_err=%.2f max_lower_err=%.2f "
       "missing_upper=%d missing_lower=%d bad_upper=%d bad_lower=%d nonmono=%d step_excess=%d final_diff=%d\n",
       name, R.frames, R.frames_with_damage, R.missing_motion, R.max_upper_err, R.max_lower_err,
       R.missing_upper, R.missing_lower, R.bad_upper, R.bad_lower, R.nonmono, R.step_excess, R.final_diff);
}

static void check_motion_nav(void) {
  logf("// motion nav push/pop/edge-back\n");
  halo_ease_make(g_nav_ease, 0.2f, 0.0f, 0.0f, 1.0f);
  // Home rest reference (page 0) already captured by home_trackers_init.
  {
    double cx;
    int cnt = 0;
    if (nav_red_measure(g_rest_home[0], &cx, &cnt)) {
      g_nav_red_ref_cx = cx;
      logf("// motion nav red icon ref cx=%.2f count=%d\n", cx, cnt);
    } else {
      check(false, "motion nav: cannot locate red home icon in rest reference");
    }
  }
  // Child rest snapshot (Music Menu, screen 1).
  halo_music_ui_screen_show(1);
  settle();
  {
    Snap s = take_snap();
    memcpy(g_nav_child_rest, s.fb.data(), sizeof g_nav_child_rest);
    int ink = 0;
    if (!nav_upper_measure(g_nav_child_rest, 1.0, &g_nav_child_minx, &ink))
      check(false, "motion nav: cannot calibrate child left ink");
    logf("// motion nav child rest minx=%d ink=%d\n", g_nav_child_minx, ink);
  }

  // --- Push (open) via screen_show(1): Material shared-axis X, 0.30 s ---------
  {
    halo_music_ui_test_state("home");
    settle();
    motion_reset_baseline();
    motion_cost_begin("nav_push");
    halo_music_ui_screen_show(1);
    NavCheck R;
    MotionScript empty;
    empty.t0 = g_now_us;
    const double dt = 1.0 / 60.0;
    double prev_up_meas = 0, prev_lo_meas = 0;
    for (int k = 1; k <= 24; k++) {
      MotionFrame m = motion_frame(empty);
      R.frames++;
      const uint16_t *fb = hiby_display_host_fb();
      double ax_t = k * dt / 0.30;
      if (ax_t >= 1.0) {
        R.final_diff = count_region_diff(fb, g_nav_child_rest, 36, H);
        break;
      }
      float e = halo_ease(g_nav_ease, (float)ax_t);
      float a = e / 0.35f;
      if (a > 1) a = 1;
      float b = (e - 0.35f) / 0.65f;
      if (b < 0) b = 0;
      if (b > 1) b = 1;
      int exp_lo = -(int)floorf(30.0f * a + 0.5f);
      int exp_up = (int)floorf(30.0f * (1.0f - b) + 0.5f);
      if (m.changed > 0 || m.bands > 0) R.frames_with_damage++;
      else R.missing_motion++;
      bool have_up = false, have_lo = false;
      int mup = 0, mlow = 0;
      if (a < 0.985f) {
        double cx;
        int cnt;
        if (nav_red_measure(fb, &cx, &cnt)) {
          have_lo = true;
          mlow = (int)lroundf(cx - g_nav_red_ref_cx);
          double err = fabs((double)mlow - (double)exp_lo);
          if (err > R.max_lower_err) R.max_lower_err = err;
          if (err > 2.5) R.bad_lower++;
          if (k > 1 && mlow > (int)lroundf(prev_lo_meas) + 1) R.nonmono++;
          if (k > 1 && abs(mlow - (int)lroundf(prev_lo_meas)) > 22) R.step_excess++;
          prev_lo_meas = mlow;
        } else {
          R.missing_lower++;
        }
      }
      if (b > 0.03f) {
        int mn, ink;
        if (nav_upper_measure(fb, b, &mn, &ink)) {
          have_up = true;
          mup = mn - g_nav_child_minx;
          double err = fabs((double)mup - (double)exp_up);
          if (err > R.max_upper_err) R.max_upper_err = err;
          if (err > 3.0) R.bad_upper++;
          if (k > 1 && have_up && prev_up_meas > 0 && mup > (int)lroundf(prev_up_meas) + 1) R.nonmono++;
          prev_up_meas = mup;
        } else {
          R.missing_upper++;
        }
      }
      (void)have_up;
      (void)have_lo;
    }
    motion_cost_end();
    nav_assert("nav_push", R, true);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "motion nav_push: damage mismatch shadow=%llu fb=%llu",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }

  // --- Pop via back command: 0.26 s Material shared-axis X --------------------
  {
    halo_music_ui_screen_show(1);
    settle();
    motion_reset_baseline();
    motion_cost_begin("nav_pop");
    halo_hiby_command("back");
    NavCheck R;
    MotionScript empty;
    empty.t0 = g_now_us;
    const double dt = 1.0 / 60.0;
    double prev_up_meas = 0, prev_lo_meas = -30;
    int prev_up = 0, prev_lo = -30, prev_au = 128, prev_al = 0;
    bool have_prev_vis = false;
    for (int k = 0; k <= 24; k++) {
      MotionFrame m = motion_frame(empty);
      R.frames++;
      const uint16_t *fb = hiby_display_host_fb();
      double ax_t = (k == 0) ? 0.0 : k * dt / 0.26;
      if (k > 0 && ax_t >= 1.0) {
        R.final_diff = count_region_diff(fb, g_rest_home[0], 36, H);
        break;
      }
      float e = (ax_t <= 0) ? 0.0f : halo_ease(g_nav_ease, (float)ax_t);
      float a = e / 0.35f;
      if (a > 1) a = 1;
      float b = (e - 0.35f) / 0.65f;
      if (b < 0) b = 0;
      if (b > 1) b = 1;
      int exp_up = (int)floorf(30.0f * a + 0.5f);
      int exp_lo = -(int)floorf(30.0f * (1.0f - b) + 0.5f);
      int au = (int)((1.0f - a) * 128.0f + 0.5f), al = (int)(b * 128.0f + 0.5f);
      bool vis_changed = exp_up != prev_up || exp_lo != prev_lo || abs(au - prev_au) >= 2 ||
                         abs(al - prev_al) >= 2;
      if (m.changed > 0 || m.bands > 0) {
        R.frames_with_damage++;
      } else if (k > 0 && have_prev_vis && vis_changed) {
        R.missing_motion++;
        logf("DBG navpop missing k=%d ax=%.3f e=%.4f up=%d a=%.3f lo=%d b=%.3f\n", k, ax_t, e, exp_up,
             a, exp_lo, b);
      }
      prev_up = exp_up;
      prev_lo = exp_lo;
      prev_au = au;
      prev_al = al;
      have_prev_vis = true;
      if (a < 0.985f) {
        int mn, ink;
        if (nav_upper_measure(fb, 1.0 - a, &mn, &ink)) {
          int mup = mn - g_nav_child_minx;
          double err = fabs((double)mup - (double)exp_up);
          if (err > R.max_upper_err) R.max_upper_err = err;
          if (err > 3.0) R.bad_upper++;
          if (k > 0 && mup < (int)lroundf(prev_up_meas) - 1) R.nonmono++;
          if (k > 1 && abs(mup - (int)lroundf(prev_up_meas)) > 22) R.step_excess++;
          prev_up_meas = mup;
        } else {
          R.missing_upper++;
        }
      }
      if (b > 0.03f) {
        double cx;
        int cnt;
        if (nav_red_measure(fb, &cx, &cnt)) {
          int mlow = (int)lroundf(cx - g_nav_red_ref_cx);
          double err = fabs((double)mlow - (double)exp_lo);
          if (err > R.max_lower_err) R.max_lower_err = err;
          if (err > 2.5) R.bad_lower++;
          if (k > 0 && mlow < (int)lroundf(prev_lo_meas) - 1) R.nonmono++;
          prev_lo_meas = mlow;
        } else {
          R.missing_lower++;
        }
      }
    }
    motion_cost_end();
    nav_assert("nav_pop", R, true);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "motion nav_pop: damage mismatch shadow=%llu fb=%llu",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }

  // --- Edge-back finger drag (100 Hz): push/pop driven by finger --------------
  {
    halo_music_ui_screen_show(1);
    settle();
    motion_reset_baseline();
    MotionScript sc;
    sc.t0 = g_now_us;
    motion_add_drag(sc, 0.0, 20, 60, 170, 60, 500.0, 90.0, true);
    motion_cost_begin("nav_back_drag");
    NavCheck R;
    const double dt = 1.0 / 60.0;
    bool drag_started = false;
    int prev_up_meas = 0, prev_lo_meas = -30;
    bool release_seen = false;
    int close_frame = 0;
    double e0 = 150.0 / 280.0;
    int quiet = 0;
    long long prev_drag_sig = -1, prev_rel_sig = -1;
    int prev_rel_lo = 0, prev_rel_al = 0;
    bool have_prev_rel = false;
    for (int fi = 0; fi < 120; fi++) {
      MotionFrame m = motion_frame(sc);
      R.frames++;
      const uint16_t *fb = hiby_display_host_fb();
      if (m.drag_start) {
        // trigger frame: nav enters V_BACK, content still at rest
        drag_started = true;
        prev_up_meas = 0;
        prev_drag_sig = -1;
        prev_rel_sig = -1;
        have_prev_rel = false;
        continue;
      }
      if (!drag_started) continue;
      if (m.down && m.dragging) {
        double p = ((double)m.fx - (double)halo_finger.x0) / 280.0;
        if (p < 0) p = 0;
        if (p > 1) p = 1;
        float a = (float)(p / 0.35);
        if (a > 1) a = 1;
        float b = (float)((p - 0.35) / 0.65);
        if (b < 0) b = 0;
        if (b > 1) b = 1;
        int exp_up = (int)floorf(30.0f * a + 0.5f);
        int exp_lo = -(int)floorf(30.0f * (1.0f - b) + 0.5f);
        long long sig = (long long)exp_up * 1000000 + (long long)(exp_lo + 100) * 1000 +
                        (long long)(a * 512.0f + 0.5f) * 10 + (long long)(b * 512.0f + 0.5f);
        if (m.changed > 0 || m.bands > 0) R.frames_with_damage++;
        else if (prev_drag_sig >= 0 && sig != prev_drag_sig) {
          R.missing_motion++;
          logf("DBG navdrag missing fi=%d p=%.3f up=%d lo=%d a=%.3f b=%.3f\n", fi, p, exp_up, exp_lo, a, b);
        }
        prev_drag_sig = sig;
        if (a < 0.985f) {
          int mn, ink;
          if (nav_upper_measure(fb, 1.0 - a, &mn, &ink)) {
            int mup = mn - g_nav_child_minx;
            double err = fabs((double)mup - (double)exp_up);
            if (err > R.max_upper_err) R.max_upper_err = err;
            if (err > 3.0) R.bad_upper++;
            if (mup < prev_up_meas) R.nonmono++;
            if (prev_up_meas > 0 && mup - prev_up_meas > 8) R.step_excess++;
            prev_up_meas = mup;
          } else {
            R.missing_upper++;
          }
        }
        if (b > 0.12f) {
          double cx;
          int cnt;
          if (nav_red_measure(fb, &cx, &cnt)) {
            int mlow = (int)lroundf(cx - g_nav_red_ref_cx);
            double err = fabs((double)mlow - (double)exp_lo);
            if (err > R.max_lower_err) R.max_lower_err = err;
            if (err > 3.0) R.bad_lower++;
            if (mlow < prev_lo_meas - 1) R.nonmono++;
            prev_lo_meas = mlow;
          } else {
            R.missing_lower++;
          }
        }
        continue;
      }
      if (m.released && !release_seen) {
        release_seen = true;
        close_frame = 0;
      }
      if (release_seen && !m.down) {
        close_frame++;
        double ax_t = close_frame * dt / (0.26 * fmax(1.0 - e0, 0.1));
        if (ax_t >= 1.0) {
          R.final_diff = count_region_diff(fb, g_rest_home[0], 36, H);
          if (m.changed > 0 || m.bands > 0) R.frames_with_damage++;
          break;
        }
        float e = (float)(e0 + (1.0 - e0) * halo_ease(g_nav_ease, (float)ax_t));
        float a = e / 0.35f;
        if (a > 1) a = 1;
        float b = (e - 0.35f) / 0.65f;
        if (b < 0) b = 0;
        if (b > 1) b = 1;
        int exp_lo = -(int)floorf(30.0f * (1.0f - b) + 0.5f);
        int al = (int)(b * 128.0f + 0.5f);
        bool vis_changed = exp_lo != prev_rel_lo || abs(al - prev_rel_al) >= 2;
        (void)prev_rel_sig;
        if (m.changed > 0 || m.bands > 0) R.frames_with_damage++;
        else if (have_prev_rel && vis_changed) {
          R.missing_motion++;
          logf("DBG navrel missing cf=%d ax=%.3f e=%.4f lo=%d b=%.3f\n", close_frame, ax_t, e, exp_lo, b);
        }
        prev_rel_lo = exp_lo;
        prev_rel_al = al;
        have_prev_rel = true;
        if (b > 0.12f) {
          double cx;
          int cnt;
          if (nav_red_measure(fb, &cx, &cnt)) {
            int mlow = (int)lroundf(cx - g_nav_red_ref_cx);
            double err = fabs((double)mlow - (double)exp_lo);
            if (err > R.max_lower_err) R.max_lower_err = err;
            if (err > 3.0) R.bad_lower++;
            if (mlow < prev_lo_meas - 1) R.nonmono++;
            prev_lo_meas = mlow;
          } else {
            R.missing_lower++;
          }
        }
      }
      if (sc.idx >= sc.ev.size() && m.bands == 0 && m.changed == 0) quiet++;
      else quiet = 0;
      (void)quiet;
    }
    motion_cost_end();
    nav_assert("nav_back_drag", R, true);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "motion nav_back_drag: damage mismatch shadow=%llu fb=%llu",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }
}

static float q16f(float v) { return lroundf(v * 16.0f) / 16.0f; }
static float ease_smooth(float t) {
  if (t <= 0.0f) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  return t * t * (3.0f - 2.0f * t);
}

static bool white_row_span(const uint16_t *fb, int y, int x0, int x1, int *cx, int *minx, int *maxx) {
  int a = -1, b = -1, n = 0;
  const uint16_t wt = col_text();
  for (int x = x0; x <= x1; x++)
    if (fb[y * W + x] == wt) {
      if (a < 0) a = x;
      b = x;
      n++;
    }
  if (n < 4) return false;
  if (cx) *cx = (a + b) / 2;
  if (minx) *minx = a;
  if (maxx) *maxx = b;
  return true;
}

static bool white_blob_center(const uint16_t *fb, int x0, int x1, int y0, int y1, int *cx, int *cy,
                              int *count) {
  const uint16_t wt = col_text();
  double sx = 0, sy = 0;
  int n = 0;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      if (fb[y * W + x] == wt) {
        sx += x;
        sy += y;
        n++;
      }
  if (n < 8) return false;
  if (cx) *cx = (int)lround(sx / n);
  if (cy) *cy = (int)lround(sy / n);
  if (count) *count = n;
  return true;
}

static int count_color_box(const uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t c) {
  int n = 0;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      if (fb[y * W + x] == c) n++;
  return n;
}

static void check_motion_sheet(void) {
  logf("// motion cover sheet open/controls/volume\n");
  hui_setting_set(HUI_SET_VOLUME_MAX, 100);  // full-range volume motion path (default cap 70 checked separately)
  halo_music_ui_test_state("now_playing_paused");
  settle();
  hui_set_volume(20);
  settle();
  motion_reset_baseline();

  // --- Sheet open animation (180 ms, 24 px slide + ease) -----------------------
  {
    MotionScript sc;
    sc.t0 = g_now_us;
    motion_add_drag(sc, 0.0, 180, 190, 180, 190, 0.0, 40.0, true);  // tap cover
    motion_cost_begin("sheet_open");
    int frames = 0, anim_frames = 0, zero_motion = 0, nonmono = 0, bad_top = 0, bad_knob = 0;
    int missing_knob = 0;
    double max_top_err = 0, max_knob_err = 0;
    double prev_top = 1e9, prev_anim = 0;
    bool active = false, release_seen = false;
    int quiet = 0;
    for (int fi = 0; fi < 120; fi++) {
      MotionFrame m = motion_frame(sc);
      frames++;
      const uint16_t *fb = hiby_display_host_fb();
      double anim = (double)halo_music_ui_test_sheet_amount();
      if (anim > 0.0) active = true;
      if (m.released) release_seen = true;
      if (active) {
        anim_frames++;
        float exp_dy = q16f((1.0f - ease_smooth((float)anim)) * 24.0f);
        double exp_top = 88.0 + exp_dy;
        int topy = -1;
        for (int y = 60; y < 340; y++) {
          if (fb[y * W + 180] == col_surf()) {
            topy = y;
            break;
          }
        }
        if (topy < 0) {
          bad_top++;
        } else {
          double err = fabs((double)topy - exp_top);
          if (err > max_top_err) max_top_err = err;
          if (err > 2.5) bad_top++;
          if ((double)topy > prev_top + 0.5) nonmono++;
          prev_top = topy;
        }
        // knob (volume 20 -> x~120) slides with the same dy
        int kcx, kcy, kc = 0;
        if (white_blob_center(fb, 100, 140, 230, 300, &kcx, &kcy, &kc)) {
          double kerr = fabs((double)kcy - (258.0 + exp_dy));
          if (kerr > max_knob_err) max_knob_err = kerr;
          if (kerr > 2.5) bad_knob++;
        } else {
          missing_knob++;
        }
        if (anim > prev_anim + 1e-6 && (m.changed == 0 && m.bands == 0)) zero_motion++;
        if (anim < prev_anim - 1e-6) nonmono++;
        prev_anim = anim;
      }
      if (release_seen && active && anim >= 0.9999 && m.bands == 0 && m.changed == 0) quiet++;
      else quiet = 0;
      if (release_seen && active && anim >= 0.9999 && quiet >= 4) break;
    }
    motion_cost_end();
    check(active && anim_frames >= 6, "motion sheet_open: sheet did not animate (frames=%d)", anim_frames);
    check(bad_top == 0, "motion sheet_open: panel top mismatched expected slide (%d frames, max_err=%.2f)",
          bad_top, max_top_err);
    check(bad_knob == 0 && missing_knob == 0,
          "motion sheet_open: knob did not move with sheet (bad=%d missing=%d max_err=%.2f)", bad_knob,
          missing_knob, max_knob_err);
    check(nonmono == 0, "motion sheet_open: %d frames reversed direction", nonmono);
    check(zero_motion == 0, "motion sheet_open: %d animating frames without motion", zero_motion);
    logf("// motion sheet_open frames=%d anim_frames=%d max_top_err=%.2f max_knob_err=%.2f bad_top=%d bad_knob=%d\n",
         frames, anim_frames, max_top_err, max_knob_err, bad_top, bad_knob);
  }
  DamageRes d0 = damage_check();
  check(d0.shadow_diff == 0 && d0.fb_diff == 0, "motion sheet_open: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)d0.shadow_diff, (unsigned long long)d0.fb_diff);

  // --- Sheet control press feedback + toggle ----------------------------------
  hui_playback pb0, pb1;
  hui_get_playback(&pb0);
  int press_before = count_color_box(hiby_display_host_fb(), 57 - 26, 132 - 26, 57 + 26, 132 + 26, col_press());
  motion_reset_baseline();
  {
    MotionScript sc;
    sc.t0 = g_now_us;
    motion_add_drag(sc, 0.0, 57, 132, 57, 132, 0.0, 60.0, true);
    motion_cost_begin("sheet_control");
    int frames = 0, press_max = 0, bad = 0;
    bool down_seen = false, release_seen = false;
    int quiet = 0;
    for (int fi = 0; fi < 80; fi++) {
      MotionFrame m = motion_frame(sc);
      frames++;
      const uint16_t *fb = hiby_display_host_fb();
      if (m.pressed) down_seen = true;
      if (m.down) {
        int p = count_color_box(fb, 57 - 26, 132 - 26, 57 + 26, 132 + 26, col_press());
        if (p > press_max) press_max = p;
        if (p < press_before + 300) bad++;
      }
      if (m.released) release_seen = true;
      if (release_seen && m.bands == 0 && m.changed == 0) quiet++;
      else quiet = 0;
      if (release_seen && quiet >= 4) break;
    }
    motion_cost_end();
    hui_get_playback(&pb1);
    if (!down_seen) bad++;
    check(pb1.shuffle != pb0.shuffle, "motion sheet_control: shuffle did not toggle (%d -> %d)",
          (int)pb0.shuffle, (int)pb1.shuffle);
    check(press_max >= press_before + 300, "motion sheet_control: press highlight missing (%d -> %d)",
          press_before, press_max);
    check(bad == 0, "motion sheet_control: %d press frames lacked feedback", bad);
    logf("// motion sheet_control frames=%d press_px=%d->%d shuffle=%d->%d\n", frames, press_before,
         press_max, (int)pb0.shuffle, (int)pb1.shuffle);
  }
  DamageRes d1 = damage_check();
  check(d1.shadow_diff == 0 && d1.fb_diff == 0, "motion sheet_control: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)d1.shadow_diff, (unsigned long long)d1.fb_diff);

  // --- Sheet volume slider drag (continuous knob; 1:1 with finger) ------------
  motion_reset_baseline();
  {
    int start_knob = 0;
    bool have_start = white_row_span(hiby_display_host_fb(), 258, 16, 344, &start_knob, nullptr, nullptr);
    check(have_start && abs(start_knob - 120) <= 2, "motion sheet_volume: start knob %d expected ~120",
          start_knob);
    MotionScript sc;
    sc.t0 = g_now_us;
    motion_add_drag(sc, 0.0, 120, 258, 300, 258, 500.0, 60.0, true);
    motion_cost_begin("sheet_volume");
    int frames = 0, active = 0, bad_err = 0, zero = 0, nonmono = 0, step_excess = 0, bad_hook = 0,
        bad_vol = 0, release_jump = 0, final_bad = 0;
    double max_err = 0, max_hook_err = 0;
    bool release_seen = false, have_prev = false;
    double prev_fx = 0, prev_knob = 0;
    int quiet = 0;
    int last_knob = start_knob;
    for (int fi = 0; fi < 140; fi++) {
      MotionFrame m = motion_frame(sc);
      frames++;
      const uint16_t *fb = hiby_display_host_fb();
      int knob = -1;
      bool have_knob = white_row_span(fb, 258, 16, 344, &knob, nullptr, nullptr);
      if (m.released) release_seen = true;
      if (m.down) {
        active++;
        if (!have_knob) {
          bad_err++;
          continue;
        }
        double exp = m.fx;
        if (exp < 68) exp = 68;
        if (exp > 328) exp = 328;
        double err = fabs((double)knob - exp);
        if (err > max_err) max_err = err;
        if (err > 1.5) bad_err++;
        double hx = (double)halo_music_ui_test_volume_x();
        double herr = fabs((double)knob - hx);
        if (herr > max_hook_err) max_hook_err = herr;
        if (herr > 1.5) bad_hook++;
        double frac = ((double)m.fx - 68.0) / 260.0;
        frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
        int exp_vol = (int)lround(frac * 100.0);
        hui_playback pb;
        hui_get_playback(&pb);
        if (abs((int)pb.volume - exp_vol) > 1) bad_vol++;
        if (have_prev) {
          double fdelta = (double)m.fx - prev_fx;
          double kdelta = (double)knob - prev_knob;
          if (fabs(fdelta) >= 1.0) {
            if (fabs(kdelta) < 1.0) zero++;
            if (kdelta * fdelta < -0.5) nonmono++;
            if (fabs(kdelta) > fabs(fdelta) + 1.5) step_excess++;
          } else if (fabs(fdelta) < 0.2 && fabs(kdelta) > 1.0) {
            nonmono++;
          }
        }
        prev_fx = m.fx;
        prev_knob = knob;
        have_prev = true;
        last_knob = knob;
      } else if (release_seen && !m.down) {
        if (have_knob) {
          if (abs(knob - last_knob) > 3) release_jump++;
          last_knob = knob;
        }
      }
      if (release_seen && m.bands == 0 && m.changed == 0) quiet++;
      else quiet = 0;
      if (release_seen && quiet >= 6 && fi > 5) break;
    }
    motion_cost_end();
    hui_playback pb;
    hui_get_playback(&pb);
    int exp_final_x = 68 + (int)lroundf((float)pb.volume / 100.0f * 260.0f);
    int final_knob = -1;
    bool hk = white_row_span(hiby_display_host_fb(), 258, 16, 344, &final_knob, nullptr, nullptr);
    if (!hk || abs(final_knob - exp_final_x) > 2) final_bad++;
    // expected final volume from end of drag x=300: (300-68)/260=89.2% -> 89
    check(abs((int)pb.volume - 89) <= 1, "motion sheet_volume: final volume %d expected ~89", (int)pb.volume);
    check(active > 10, "motion sheet_volume: too few drag frames (%d)", active);
    check(bad_err == 0, "motion sheet_volume: knob-vs-finger mismatches %d max_err=%.2f", bad_err, max_err);
    check(bad_hook == 0, "motion sheet_volume: knob-vs-hook mismatches %d max_err=%.2f", bad_hook,
          max_hook_err);
    check(bad_vol == 0, "motion sheet_volume: %d frames with wrong volume value", bad_vol);
    check(zero == 0, "motion sheet_volume: %d frames without knob motion while finger moved", zero);
    check(nonmono == 0, "motion sheet_volume: %d reversals", nonmono);
    check(step_excess == 0, "motion sheet_volume: %d steps larger than finger allows", step_excess);
    check(release_jump == 0, "motion sheet_volume: %d release jumps >3px", release_jump);
    check(final_bad == 0, "motion sheet_volume: final knob %d expected ~%d", final_knob, exp_final_x);
    logf("// motion sheet_volume frames=%d active=%d max_err=%.2f max_hook_err=%.2f vol=%d final_knob=%d\n",
         frames, active, max_err, max_hook_err, (int)pb.volume, final_knob);
  }
  DamageRes d2 = damage_check();
  check(d2.shadow_diff == 0 && d2.fb_diff == 0, "motion sheet_volume: damage mismatch shadow=%llu fb=%llu",
        (unsigned long long)d2.shadow_diff, (unsigned long long)d2.fb_diff);
}

static void check_motion_seek_volume(void) {
  logf("// motion seek bar drag + Settings volume slider\n");
  // --- Seek bar drag (continuous knob; 1:1 with finger) -----------------------
  {
    halo_music_ui_test_state("now_playing_paused");
    settle();
    hui_seek(0);
    settle();
    motion_reset_baseline();
    int start_knob = 0;
    bool hk0 = white_row_span(hiby_display_host_fb(), 366, 0, 359, &start_knob, nullptr, nullptr);
    if (!hk0) start_knob = -1;
    MotionScript sc;
    sc.t0 = g_now_us;
    motion_add_drag(sc, 0.0, 100, 366, 280, 366, 500.0, 60.0, true);
    motion_cost_begin("seek_drag");
    int frames = 0, active = 0, bad_err = 0, zero = 0, nonmono = 0, step_excess = 0, bad_hook = 0;
    double max_err = 0, max_hook_err = 0;
    bool release_seen = false, have_prev = false;
    double prev_fx = 0, prev_knob = 0;
    int quiet = 0;
    for (int fi = 0; fi < 140; fi++) {
      MotionFrame m = motion_frame(sc);
      frames++;
      const uint16_t *fb = hiby_display_host_fb();
      int knob = -1;
      bool have_knob = white_row_span(fb, 366, 0, 359, &knob, nullptr, nullptr);
      if (m.released) release_seen = true;
      if (m.down) {
        active++;
        if (!have_knob) {
          bad_err++;
          continue;
        }
        double exp = m.fx;
        if (exp < 16) exp = 16;
        if (exp > 344) exp = 344;
        double err = fabs((double)knob - exp);
        if (err > max_err) max_err = err;
        if (err > 1.5) bad_err++;
        double hx = (double)halo_music_ui_test_progress_x();
        double herr = fabs((double)knob - hx);
        if (herr > max_hook_err) max_hook_err = herr;
        if (herr > 1.5) bad_hook++;
        if (have_prev) {
          double fdelta = (double)m.fx - prev_fx;
          double kdelta = (double)knob - prev_knob;
          if (fabs(fdelta) >= 1.0) {
            if (fabs(kdelta) < 1.0) zero++;
            if (kdelta * fdelta < -0.5) nonmono++;
            if (fabs(kdelta) > fabs(fdelta) + 1.5) step_excess++;
          } else if (fabs(fdelta) < 0.2 && fabs(kdelta) > 1.0) {
            nonmono++;
          }
        }
        prev_fx = m.fx;
        prev_knob = knob;
        have_prev = true;
      }
      if (release_seen && m.bands == 0 && m.changed == 0) quiet++;
      else quiet = 0;
      if (release_seen && quiet >= 4 && fi > 5) break;
    }
    motion_cost_end();
    hui_playback pb;
    hui_get_playback(&pb);
    // last finger position 280 => frac (280-16)/328, target ms
    double dur = pb.duration_ms > 0 ? (double)pb.duration_ms : 1.0;
    double fexp = ((280.0 - 16.0) / 328.0);
    int64_t exp_ms = (int64_t)llround(fexp * dur);
    check(active > 10, "motion seek_drag: too few drag frames (%d)", active);
    check(bad_err == 0, "motion seek_drag: knob-vs-finger mismatches %d max_err=%.2f", bad_err, max_err);
    check(bad_hook == 0, "motion seek_drag: knob-vs-hook mismatches %d max_err=%.2f", bad_hook, max_hook_err);
    check(zero == 0, "motion seek_drag: %d frames without knob motion while finger moved", zero);
    check(nonmono == 0, "motion seek_drag: %d reversals", nonmono);
    check(step_excess == 0, "motion seek_drag: %d steps larger than finger allows", step_excess);
    check(llabs((long long)pb.position_ms - (long long)exp_ms) <= 100,
          "motion seek_drag: seek %lld expected ~%lld", (long long)pb.position_ms, (long long)exp_ms);
    check(halo_music_ui_test_scrubbing() == 0, "motion seek_drag: still scrubbing after release");
    logf("// motion seek_drag frames=%d active=%d max_err=%.2f max_hook_err=%.2f pos=%lld exp=%lld\n",
         frames, active, max_err, max_hook_err, (long long)pb.position_ms, (long long)exp_ms);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "motion seek_drag: damage mismatch shadow=%llu fb=%llu",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }

  // --- Settings volume slider drag (row 1, y=198) ------------------------------
  {
    hui_setting_set(HUI_SET_VOLUME_MAX, 100);
    halo_music_ui_screen_show(18);  // Settings
    settle();
    hui_set_volume(32);
    settle();
    hui_playback pb0;
    hui_get_playback(&pb0);
    check(pb0.volume_fixed == 0, "motion settings_volume: volume slider fixed/disabled");
    motion_reset_baseline();
    int start_knob = 0;
    bool hk0 = white_row_span(hiby_display_host_fb(), 198, 16, 344, &start_knob, nullptr, nullptr);
    check(hk0 && abs(start_knob - 121) <= 2, "motion settings_volume: start knob %d expected ~121", start_knob);
    MotionScript sc;
    sc.t0 = g_now_us;
    motion_add_drag(sc, 0.0, 121, 198, 281, 198, 500.0, 60.0, true);
    motion_cost_begin("settings_volume");
    int frames = 0, active = 0, bad_err = 0, zero = 0, nonmono = 0, step_excess = 0, bad_hook = 0,
        bad_vol = 0, bad_row = 0, release_jump = 0, final_bad = 0;
    double max_err = 0, max_hook_err = 0;
    bool release_seen = false, have_prev = false;
    double prev_fx = 0, prev_knob = 0;
    int quiet = 0;
    int last_knob = start_knob;
    for (int fi = 0; fi < 140; fi++) {
      MotionFrame m = motion_frame(sc);
      frames++;
      const uint16_t *fb = hiby_display_host_fb();
      int knob = -1;
      bool have_knob = white_row_span(fb, 198, 16, 344, &knob, nullptr, nullptr);
      if (m.released) release_seen = true;
      if (m.down) {
        active++;
        if (halo_music_ui_test_slider_row() != 1) bad_row++;
        if (!have_knob) {
          bad_err++;
          continue;
        }
        double exp = m.fx;
        if (exp < 16) exp = 16;
        if (exp > 344) exp = 344;
        double err = fabs((double)knob - exp);
        if (err > max_err) max_err = err;
        if (err > 1.5) bad_err++;
        double frac = ((double)m.fx - 16.0) / 328.0;
        frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
        double hfrac = (double)halo_music_ui_test_slider_frac();
        double herr = fabs(hfrac - frac) * 328.0;
        if (herr > max_hook_err) max_hook_err = herr;
        if (herr > 2.0) bad_hook++;
        int exp_vol = (int)lround(frac * 100.0);
        hui_playback pb;
        hui_get_playback(&pb);
        if (abs((int)pb.volume - exp_vol) > 1) bad_vol++;
        if (have_prev) {
          double fdelta = (double)m.fx - prev_fx;
          double kdelta = (double)knob - prev_knob;
          if (fabs(fdelta) >= 1.0) {
            if (fabs(kdelta) < 1.0) zero++;
            if (kdelta * fdelta < -0.5) nonmono++;
            if (fabs(kdelta) > fabs(fdelta) + 1.5) step_excess++;
          } else if (fabs(fdelta) < 0.2 && fabs(kdelta) > 1.0) {
            nonmono++;
          }
        }
        prev_fx = m.fx;
        prev_knob = knob;
        have_prev = true;
        last_knob = knob;
      } else if (release_seen && !m.down) {
        if (have_knob) {
          if (abs(knob - last_knob) > 3) release_jump++;
          last_knob = knob;
        }
      }
      if (release_seen && m.bands == 0 && m.changed == 0) quiet++;
      else quiet = 0;
      if (release_seen && quiet >= 4 && fi > 5) break;
    }
    motion_cost_end();
    hui_playback pb;
    hui_get_playback(&pb);
    int exp_final_x = 16 + (int)lroundf((float)pb.volume / 100.0f * 328.0f);
    int final_knob = -1;
    bool hk = white_row_span(hiby_display_host_fb(), 198, 16, 344, &final_knob, nullptr, nullptr);
    if (!hk || abs(final_knob - exp_final_x) > 2) final_bad++;
    // final finger x=281 => frac (281-16)/328=80.8% -> 81
    check(abs((int)pb.volume - 81) <= 1, "motion settings_volume: final volume %d expected ~81", (int)pb.volume);
    check(active > 10, "motion settings_volume: too few drag frames (%d)", active);
    check(bad_row == 0, "motion settings_volume: slider row ownership mismatch on %d frames", bad_row);
    check(bad_err == 0, "motion settings_volume: knob-vs-finger mismatches %d max_err=%.2f", bad_err, max_err);
    check(bad_hook == 0, "motion settings_volume: frac-vs-hook mismatches %d max_err=%.2f px", bad_hook,
          max_hook_err);
    check(bad_vol == 0, "motion settings_volume: %d frames with wrong volume value", bad_vol);
    check(zero == 0, "motion settings_volume: %d frames without knob motion while finger moved", zero);
    check(nonmono == 0, "motion settings_volume: %d reversals", nonmono);
    check(step_excess == 0, "motion settings_volume: %d steps larger than finger allows", step_excess);
    check(release_jump == 0, "motion settings_volume: %d release jumps >3px", release_jump);
    check(final_bad == 0, "motion settings_volume: final knob %d expected ~%d", final_knob, exp_final_x);
    logf("// motion settings_volume frames=%d active=%d max_err=%.2f max_hook_err=%.2f vol=%d final_knob=%d\n",
         frames, active, max_err, max_hook_err, (int)pb.volume, final_knob);
    DamageRes d = damage_check();
    check(d.shadow_diff == 0 && d.fb_diff == 0, "motion settings_volume: damage mismatch shadow=%llu fb=%llu",
          (unsigned long long)d.shadow_diff, (unsigned long long)d.fb_diff);
  }
}

static uint32_t vec_median(const std::vector<uint32_t> &v) {
  if (v.empty()) return 0;
  std::vector<uint32_t> s = v;
  std::sort(s.begin(), s.end());
  size_t n = s.size();
  if (n & 1) return s[n / 2];
  return (s[n / 2 - 1] + s[n / 2]) / 2;
}

static void motion_print_cost_summary(void) {
  for (auto &c : g_costs) {
    c.max_changed = 0;
    c.max_band = 0;
    for (uint32_t v : c.changed)
      if (v > c.max_changed) c.max_changed = v;
    for (uint32_t v : c.band)
      if (v > c.max_band) c.max_band = v;
    c.med_changed = vec_median(c.changed);
    c.med_band = vec_median(c.band);
  }
  std::sort(g_costs.begin(), g_costs.end(), [](const MotionCost &a, const MotionCost &b) {
    if (a.max_changed != b.max_changed) return a.max_changed > b.max_changed;
    if (a.max_band != b.max_band) return a.max_band > b.max_band;
    return a.name < b.name;
  });
  logf("\nmotion draw cost (sorted by max changed pixels; full screen = %d px; active frames exclude zero-damage frames):\n",
       W * H);
  logf("%-20s %6s %6s %6s %8s %8s %9s %9s\n", "motion", "frames", "active", "zero", "med_chg",
       "max_chg", "med_band", "max_band");
  int active_n = 0;
  for (auto &c : g_costs) {
    int total = c.frames;
    int active = (int)c.changed.size();
    int zero = total - active;
    if (active > 0) active_n++;
    check(active > 0, "motion draw cost %s: no active damaged frames", c.name.c_str());
    check(c.med_changed <= c.max_changed && c.med_band <= c.max_band,
          "motion draw cost %s: median > max", c.name.c_str());
    logf("%-20s %6d %6d %6d %8u %8u %9u %9u\n", c.name.c_str(), total, active, zero, c.med_changed,
         c.max_changed, c.med_band, c.max_band);
  }
  logf("motion draw cost entries=%zu active_entries=%d\n", g_costs.size(), active_n);
}

static void check_motion_round6(void) {
  g_stat_live = false;
  fake_restore_defaults();
  logf("\n// ROUND 6 motion tests: 100 Hz finger, every 60 Hz frame, image-based position tracking\n");
  check_motion_home();
  check_motion_list();
  check_motion_nav();
  check_motion_sheet();
  check_motion_seek_volume();
  motion_print_cost_summary();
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
  if (A <= 0) return;
  if (A >= 255) {
    d = src;
    return;
  }
  const int dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
  const int sr = src >> 11, sg = (src >> 5) & 63, sb = src & 31;
  const int r = dr + (((sr - dr) * A + 128) >> 8);
  const int g = dg + (((sg - dg) * A + 128) >> 8);
  const int b = db + (((sb - db) * A + 128) >> 8);
  d = (uint16_t)((r << 11) | (g << 5) | b);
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

static void check_hooks(void) {
  int n = halo_music_ui_screen_count();
  logf("screen_count=%d\n", n);
  check(n == 38, "screen_count=%d expected 38", n);
  for (int i = 0; i < n && i < 38; i++) {
    const char *nm = halo_music_ui_screen_name(i);
    check(nm != nullptr && nm[0] != 0, "screen_name(%d) null/empty", i);
    if (nm) check(strcmp(nm, kScreenNamesExpected[i]) == 0, "screen_name(%d)='%s' expected '%s'", i, nm,
                  kScreenNamesExpected[i]);
  }
  check(halo_music_ui_screen_name(-1) == nullptr, "screen_name(-1) not NULL");
  check(halo_music_ui_screen_name(38) == nullptr, "screen_name(38) not NULL");
  check(halo_music_ui_screen_show(-1) < 0, "screen_show(-1) did not fail");
  check(halo_music_ui_screen_show(38) < 0, "screen_show(38) did not fail");
  check(halo_music_ui_test_state(nullptr) < 0, "test_state(NULL) did not fail");
  check(halo_music_ui_test_state("bogus_state") < 0, "test_state(bogus) did not fail");
  check(halo_music_ui_screen_current() >= 0, "screen_current not initialized after setup");
  // Screen catalogue list
  logf("catalogue:");
  for (int i = 0; i < n; i++) logf(" %d=%s", i, halo_music_ui_screen_name(i));
  logf("\n");
}

int main(int argc, char **argv) {
  g_out = (argc > 1) ? argv[1] : "halo-hosttest-out";
  mkdir_p(g_out);
  setup_fixtures();
  g_log = fopen((g_out + "/run.log").c_str(), "wb");

  // Headless host system paths (no /data or /sys writes), deterministic clocks.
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
  // Keep the panel awake during long deterministic frame runs (system, not UI, idle policy).
  halo_system_set_idle(0, 0, 0, 40);

  // Hook contract.
  check_hooks();

  // 38 catalogue screens.
  for (int i = 0; i < 38; i++) {
    int show_rc = halo_music_ui_screen_show(i);
    check(show_rc == 0, "screen_show(%d) rc=%d", i, show_rc);
    char base[96], label[64];
    snprintf(label, sizeof label, "screen_%02d", i);
    snprintf(base, sizeof base, "screen_%02d_%s", i, sanitize(halo_music_ui_screen_name(i) ? halo_music_ui_screen_name(i) : "x").c_str());
    bool live = (i == 17 || i == 37);  // Now Playing (playing progress/time), Diagnostics (live poll)
    run_state(label, base, i, i != 0, live);
  }

  // Named test states (32 round-2 + 17 round-3 + 11 round-5 names/aliases).
  for (int i = 0; i < kStateCount; i++) {
    const char *nm = kStateNames[i];
    if (strcmp(nm, "library_loading") == 0) {
      run_state_library_loading();
      continue;
    }
    bool cfg = false;
    if (strcmp(nm, "empty_library") == 0) {
      hui_fake_set_empty_library(1);
      cfg = true;
    } else if (strcmp(nm, "large_library") == 0 || strcmp(nm, "large_albums") == 0) {
      hui_fake_set_large_library(400, 5000);
      cfg = true;
    } else if (strcmp(nm, "scanning") == 0) {
      hui_fake_set_empty_library(1);
      hui_fake_set_scan_status(1, 12, 3, 1, "/mnt/sd_0/Music");
      cfg = true;
    }
    int src = halo_music_ui_test_state(nm);
    check(src == 0, "test_state(%s) rc=%d", nm, src);
    char label[64], base[96];
    snprintf(label, sizeof label, "state_%s", nm);
    snprintf(base, sizeof base, "state_%s", nm);
    // disabled_dsd / queue_panel etc. use their aliases; now_playing variants are live if playing.
    bool live = kStateLive[i];
    if (strcmp(nm, "disabled_dsd") == 0) live = false;
    run_state(label, base, kStateCur[i], kStateCur[i] != 0, live);
    if (cfg) fake_restore_defaults();
  }

  // Specific checks.
  check_album_row_rhythm();
  check_settings_slider_rhythm();
  check_long_text_ellipsis();
  // Now Playing specific geometry + transport hit tests (uses helper declared below).
  check_transport_and_np_back();
  check_disabled_states();
  check_settings_scrolled();
  check_search_interaction();
  check_diagnostics();
  check_status_bar_title_hidden();
  check_draggable_progress();
  check_cover_sheet();
  check_lyrics_panel();
  check_eq_center_and_fill();
  check_diagnostics_round3();
  check_no_stale_damage_sequence();
  check_all_pairs();
  check_round5_delayed_lists();
  check_round5_delayed_np_and_covers();
  check_round5_toast();
  check_round5_settings();
  check_round5_empty_scan();
  check_round5_large();
  check_round5_aliases();
  check_motion_round6();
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
