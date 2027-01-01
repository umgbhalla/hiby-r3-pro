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

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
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

static const char *const kStateNames[49] = {
    "home", "home_page1", "home_page2", "now_playing", "now_playing_playing", "now_playing_paused",
    "now_playing_strip", "now_playing_queue", "queue_panel", "queue", "diagnostics", "settings",
    "search", "search_keyboard", "search_results", "rescan_running", "eq", "disabled_bt",
    "disabled_wifi", "disabled_usb", "disabled_dsd", "storage", "about", "bluetooth",
    "wifi", "usb_mode", "dsd_mode", "language", "sleep_timer", "folder",
    "folder_songs", "playlist_songs", "now_playing_sheet", "now_playing_cover_tap", "cover_tap", "now_playing_lyrics",
    "lyrics", "now_playing_lyrics_unavailable", "lyrics_unavailable", "diagnostics_lower", "diagnostics_buttons", "diagnostics_led",
    "diagnostics_sd", "diagnostics_buttons_led_sd", "diagnostics_led_active", "eq_center", "eq_bands", "eq_curve",
    "album_covers",
};

static const int kStateCur[49] = {
    0, 0, 0, 17, 17, 17, 17, 17,
    17, 16, 37, 18, 14, 14, 15, 35,
    19, 30, 31, 29, 20, 34, 36, 30,
    31, 29, 20, 33, 32, 8, 9, 11,
    17, 17, 17, 17, 17, 17, 17, 37,
    37, 37, 37, 37, 37, 19, 19, 19,
    3,
};

static const bool kStateLive[49] = {
    false, false, false, true, true, false, true, false,
    false, false, true, false, false, false, false, true,
    false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false,
    true, true, true, true, true, true, true, true,
    true, true, true, true, true, false, false, false,
    false,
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

  // Named test states (32 round-2 + 17 round-3 names/aliases).
  for (int i = 0; i < 49; i++) {
    int src = halo_music_ui_test_state(kStateNames[i]);
    check(src == 0, "test_state(%s) rc=%d", kStateNames[i], src);
    char label[64], base[96];
    snprintf(label, sizeof label, "state_%s", kStateNames[i]);
    snprintf(base, sizeof base, "state_%s", kStateNames[i]);
    // disabled_dsd / queue_panel etc. use their aliases; now_playing variants are live if playing.
    bool live = kStateLive[i];
    if (strcmp(kStateNames[i], "disabled_dsd") == 0) live = false;
    run_state(label, base, kStateCur[i], kStateCur[i] != 0, live);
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
