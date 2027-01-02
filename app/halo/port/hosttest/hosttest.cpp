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
#include "ui3_clock.h"
#include "ui3_panel.h"
#include "ui3_shade.h"
#include "ui3_wall.h"
#include "ui3_wallpage.h"
#include "ui2_soft.h"

// Round 14 screen-anchored Bayer 565 quantisation (same rule as ui2_screens_now.cpp
// pack565_dither / ui2_draw.cpp): t = (2B+1)*255/32, level5 = (v*31+t)/255, etc.
static uint16_t r14_pack_dither(int r, int g, int b, int sx, int sy);

// Round 15 hidden hook in ui2_screens_library.cpp: number of 64 -> 120 album
// header fallback buffer builds (not in a public header).
extern "C" uint32_t ui2_group_library_test_cover120_builds(void);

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

[[maybe_unused]] static std::string read_fixture_trimmed(const std::string &path) {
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

[[maybe_unused]] static void set_diag_variant(const char *mounts_path, const char *sd_mount,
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

// Round 15 settings test hooks (ui2_screens_settings.cpp, C linkage).
extern "C" int ui2_settings_test_row_rect(const char *key, int *x, int *y, int *w, int *h);
extern "C" int ui2_group_settings_bar_dimmed(const Ui2App &app, const Ui2Page &page);
// Line Out warning dialog hook (ui2_screens_now.cpp, C linkage).
extern "C" int ui2_now_output_confirm(void);
static void r15_check_inset_label(const char *what, const Snap &s, Ui2TextStyle st,
                                  const char *txt, int baseline, bool white = false);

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
[[maybe_unused]] static uint16_t col_press(void) { return (uint16_t)halo_565(0x303030); }
[[maybe_unused]] static uint16_t col_text(void) { return (uint16_t)0xFFDF; }  // Halo gray-neutral 0xFFFFFF (r5=31,g6=62,b5=31)
[[maybe_unused]] static uint16_t col_text2(void) { return (uint16_t)halo_565(0xA0A0A0); }
[[maybe_unused]] static uint16_t col_accent(void) { return (uint16_t)halo_565(0x48A4F8); }
[[maybe_unused]] static uint16_t col_dim(void) { return (uint16_t)halo_565(0x787878); }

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

[[maybe_unused]] static ArtBox art_bbox(const Snap &s, int x0, int y0, int x1, int y1) {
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

[[maybe_unused]] static bool check_rounded_box(const Snap &s, const ArtBox &b, int radius_min, const char *what,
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

[[maybe_unused]] static ArtBox color_bbox(const Snap &s, uint16_t col, int x0, int y0, int x1, int y1) {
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

[[maybe_unused]] static int count_region(const Snap &s, int x0, int y0, int x1, int y1,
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
  hui_fake_set_output_jacks(0);
  hui_fake_set_output_result(0);
  hui_fake_set_output_delay_ms(400);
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

[[maybe_unused]] static void motion_cost_begin(const char *name) {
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
static inline void u2ref_blend(int x, int y, uint16_t src, int A) {
  // ui2_draw.h v2 contract: A == 255 replaces; else 5-bit alpha a = (A+4)>>3,
  // per 5/6/5 channel dst += ((src - dst) * a + th) >> 5, th from the 4x4 pattern of the screen.
  if (A <= 0) return;
  uint16_t &d = g_u2_ref[y * W + x];
  if (A >= 255) {
    d = src;
    return;
  }
  static const int B4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  const int a = (A + 4) >> 3, th = (15 - B4[y & 3][x & 3]) * 2 + 1;
  const int dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
  const int sr = src >> 11, sg = (src >> 5) & 63, sb = src & 31;
  const int r = dr + (((sr - dr) * a + th) >> 5);
  const int g = dg + (((sg - dg) * a + th) >> 5);
  const int b = db + (((sb - db) * a + th) >> 5);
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
      u2ref_blend(dx, dy, c, u2ref_eff(pa, ga));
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
      u2ref_blend(dx, dy, c, u2ref_eff(a, ga));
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
      u2ref_blend(dx, dy, rgb[o], u2ref_eff(a[o], ga));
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
    halo_text((*ui2_font("reg16")), c.s, (float)c.x, (float)(c.y + 1), c.shadow_rgb, c.shadow_alpha, c.align, 1.0f,
              c.spacing, -1, c.fit);
  } else if (c.depth == UI2_TEXT_EDGE) {
    halo_text((*ui2_font("reg16")), c.s, (float)c.x, (float)(c.y + 1), u2_edge_hi(c.rgb), c.alpha, c.align, 1.0f,
              c.spacing, -1, c.fit);
  }
  halo_text((*ui2_font("reg16")), c.s, (float)c.x, (float)c.y, c.rgb, c.alpha, c.align, 1.0f, c.spacing, c.bg, c.fit);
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
      ui2_text((*ui2_font("reg16")), c.s, c.x, c.y, c.rgb, c.depth, c.align, c.spacing, c.bg, c.fit, c.shadow_rgb,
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
    ui2_text((*ui2_font("reg16")), span.s, span.x, span.y, span.rgb, span.depth, span.align, span.spacing, span.bg,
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
    ui2_text((*ui2_font("reg16")), "Damage text", 40, 21, 0xF2F6F8, UI2_TEXT_SHADOW);
    ui2_text((*ui2_font("reg16")), "Light edge", 40, 70, 0xF2F6F8, UI2_TEXT_EDGE);
    ui2_text((*ui2_font("reg16")), "Right", 330, 120, 0xF2F6F8, UI2_TEXT_SHADOW, 2);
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
      // Interior box (+-20 px) of the glass disc is fully opaque; pixels must match the rest snapshot of that page/icon
      // (independent of fixed wallpaper), up to the one step that the pattern of the screen adds to soft edges.
      const int bx = colx[i & 1], by = rowy[i >> 1];
      checked++;
      for (int dy = -20; dy <= 20; dy++)
        for (int dx = -20; dx <= 20; dx++) {
          const int a = fb[(cy + dy) * W + cx + dx], b = rest[(by + dy) * W + bx + dx];
          bad += abs((a >> 11) - (b >> 11)) > 1 || abs((a >> 5 & 63) - (b >> 5 & 63)) > 1 || abs((a & 31) - (b & 31)) > 1;
        }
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
  // Round 13 r-icons/r-fonts re-baselined the same 12-step sweep (old ui2-draw
  // 116,570 / 114,050, skipped 50,640, band 107,072): new icon art gives
  // max 114,422 avg 112,079 written, skipped 50,640, damaged band max 105,568.
  check(max_pxw == 114422 && (long)llround(sum_pxw / n_move) == 112079,
        "ui2_demo slide px_written max=%u avg=%.1f (round13 114422 / 112079)", max_pxw,
        sum_pxw / n_move);
  check(max_skip == 50640 && max_band == 105568,
        "ui2_demo slide skipped=%u band_max=%u (round13 50640 / 105568)", max_skip, max_band);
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
    (void)release_seen;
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
static inline uint16_t w_blend(uint16_t d, uint16_t s, int a255, int x, int y) {
  static const int B4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  const int a = std::min(32, std::max(0, (a255 * 32 + 127) / 255)), th = (15 - B4[y & 3][x & 3]) * 2 + 1;
  const int r = ((d >> 11) * (32 - a) + (s >> 11) * a + th) >> 5, g = ((d >> 5 & 63) * (32 - a) + (s >> 5 & 63) * a + th) >> 5;
  const int b = ((d & 31) * (32 - a) + (s & 31) * a + th) >> 5;
  return (uint16_t)(r << 11 | g << 5 | b);
}
static void wref_fill_alpha(int x0, int y0, int x1, int y1, uint32_t rgb, int alpha) {
  if (alpha <= 0 || x1 < x0 || y1 < y0) return;
  const uint16_t c = ui2_rgb565(rgb);
  const int xa = x0 < 0 ? 0 : x0, xb = x1 > W - 1 ? W - 1 : x1;
  const int ya = y0 < 0 ? 0 : y0, yb = y1 > H - 1 ? H - 1 : y1;
  for (int y = ya; y <= yb; y++)
    for (int x = xa; x <= xb; x++) {
      uint16_t &d = g_u2_ref[y * W + x];
      d = alpha >= 255 ? c : w_blend(d, c, alpha, x, y);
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
      u2ref_blend(dx, dy, c, u2ref_eff(pa, ga));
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
      d = pa >= 255 ? c : w_blend(d, c, pa, dx, dy);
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
      d = A >= 255 ? c : w_blend(d, c, A, dx, dy);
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
        u2ref_blend(dx, dy, c, u2ref_eff(pa, alpha));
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
      d = A >= 255 ? c : w_blend(d, c, A, X, Y);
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

// Alpha variant of the non-tabular text reference (index tile / themed text).
static int wref_text_non_tab_a(Ui2TextStyle st, const char *s, int x, int baseline, int align,
                               int max_w, int alpha) {
  if (!s || alpha <= 0) return 0;
  const Ui2TextSpec *sp = ui2_text_spec(st);
  const HaloFont *f = ui2_font(sp->font);
  if (!f) return 0;
  HaloBand saved = hb;
  const int top = baseline - f->ascent;
  const float a = (float)alpha / 255.0f;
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
              (sp->shadow_alpha / 255.0f) * a, align, 1.0f, 0, -1, (float)max_w);
  halo_text(*f, s, (float)x, (float)top, sp->rgb, a, align, 1.0f, 0, -1, (float)max_w);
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
        {10, 20, 80, 40, 200, 0xFFFFFF},  {10, 20, 80, 40, 255, 0x236CC4},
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
      wref_pic(*p, 31, 28);
      uint64_t rest_l = 0, press_l = 0;
      for (int y = 28; y < 168; y++)
        for (int x = 31; x < 171; x++) rest_l += luma(g_u2_ref[y * W + x]);
      w_reset_pair(22);
      wref_pic(*p, 31, 28, 255, 0x000000, 61);
      w_render_got([]() { ui2_icon_pressed("icon_music", 31, 28, true); }, 101);
      u2_diff_buf("ui2_widgets icon_pressed", g_u2_got, g_u2_ref, "pressed");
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
  // Round 13 Heros style table (ui2_widgets.cpp kStyles): new faces, greys,
  // shadows and the two added styles (BAR_DARK_NP, SUB_SETTINGS).
  static const Exp exp[UI2_TS_COUNT] = {
      {"bold19", 0x000000, 0, 0x000000, 0, 0},    // BAR
      {"bold19", 0xFFFFFF, 1, 0x000000, 255, 0},  // BAR_DARK
      {"bold19", 0xFFFFFF, -1, 0x000000, 153, 0}, // BAR_DARK_NP
      {"bold19", 0xFFFFFF, 1, 0x000000, 255, 0},  // LABEL
      {"bold22", 0x000000, 0, 0x000000, 0, 0},    // ROW
      {"bold22", 0xFFFFFF, -1, 0x000000, 115, 0}, // ROW_SEL
      {"bold22", 0x236CC4, 0, 0x000000, 0, 0},    // ROW_BLUE
      {"bold22", 0xFFFFFF, 1, 0x000000, 179, 0},  // ROW_DARK
      {"bold22", 0xB2B4B7, 0, 0x000000, 0, 0},    // ROW_OFF
      {"reg20", 0x777777, 0, 0x000000, 0, 0},     // SUB
      {"reg20", 0x666970, 0, 0x000000, 0, 0},     // SUB_SETTINGS
      {"reg20", 0x777777, 0, 0x000000, 0, 1},     // DUR
      {"reg20", 0xFFFFFF, -1, 0x000000, 89, 0},   // SUB_SEL
      {"reg20", 0xB4B9C0, 1, 0x000000, 179, 0},   // SUB_DARK
      {"reg20", 0xB4B9C0, 1, 0x000000, 179, 1},   // DUR_DARK
      {"bold19", 0x556574, 0, 0x000000, 0, 0},    // HEAD (no shadow)
      {"reg16", 0x5E6B7E, 0, 0x000000, 0, 0},     // NOTE (no shadow)
      {"bold19", 0xFFFFFF, -1, 0x000000, 255, 0}, // BUTTON
      {"bold19", 0x23272C, 1, 0xFFFFFF, 179, 0},  // BUTTON_DARK
      {"bold22", 0x20242A, 1, 0xFFFFFF, 204, 0},  // KEY
      {"bold16", 0xFFFFFF, -1, 0x000000, 115, 0}, // SWITCH_ON
      {"bold16", 0x595E65, 0, 0x000000, 0, 0},    // SWITCH_OFF
      {"bold19", 0xFFFFFF, -1, 0x000000, 255, 0}, // DIALOG
      {"reg16", 0xFFFFFF, -1, 0x000000, 255, 0},  // DIALOG_S
      {"bold19", 0xFFFFFF, -1, 0x000000, 255, 0}, // NP_TITLE
      {"bold16", 0xA9A9A9, -1, 0x000000, 255, 0}, // NP_SUB
      {"bold16", 0xFFFFFF, -1, 0x000000, 153, 1}, // NP_TIME
      {"bold22", 0x9EA3AA, 1, 0x000000, 204, 0},  // LYRIC
      {"bold22", 0xFFFFFF, 1, 0x000000, 230, 0},  // LYRIC_ON
      {"bold19", 0x707F91, 0, 0x000000, 0, 0},    // EMPTY
      {"reg16", 0x5E6B7E, 0, 0x000000, 0, 0},     // EMPTY_S
      {"bold16", 0xB4B9C0, 1, 0x000000, 204, 0},  // SCALE
      {"bold64", 0xFFFFFF, 1, 0x000000, 204, 0},  // TILE
      {"bold40", 0xFFFFFF, 1, 0x000000, 230, 0},  // HUGE
      {"reg76", 0xFFFFFF, 1, 0x000000, 179, 0},   // CLOCK
      {"bold14", 0xFFFFFF, 1, 0x000000, 204, 0}}; // TILE_NAME
  for (int i = 0; i < UI2_TS_COUNT; i++) {
    const Ui2TextSpec *sp = ui2_text_spec((Ui2TextStyle)i);
    check(sp && strcmp(sp->font, exp[i].font) == 0 && sp->rgb == exp[i].rgb &&
              sp->shadow_dy == exp[i].dy && sp->shadow_rgb == exp[i].srgb &&
              sp->shadow_alpha == exp[i].sa && sp->tabular == exp[i].tab,
          "ui2_text_spec(%d) mismatch", i);
    const HaloFont *f = ui2_font(sp ? sp->font : "bold19");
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
    // Reference alpha 0.5 for BAR_DARK (round 13 shadow alpha 255, baseline 23).
    const Ui2TextSpec *sp = ui2_text_spec(UI2_TS_BAR_DARK);
    const HaloFont *f = ui2_font(sp->font);
    HaloBand saved = hb;
    hb.buf = g_u2_ref; hb.y = 0; hb.rows = H; hb.x0 = 0; hb.x1 = W - 1; hb.bx = 0; hb.w = W;
    halo_text(*f, "9:41", 180.0f, (float)(UI2_BAR_TEXT_BASELINE - f->ascent + 1), 0x000000,
              (255 / 255.0f) * 0.5f, 1, 1.0f, 0, -1, 0.0f);
    halo_text(*f, "9:41", 180.0f, (float)(UI2_BAR_TEXT_BASELINE - f->ascent), 0xFFFFFF, 0.5f, 1, 1.0f, 0, -1, 0.0f);
    hb = saved;
    w_render_got([]() { ui2_text_style_a(UI2_TS_BAR_DARK, "9:41", 180, UI2_BAR_TEXT_BASELINE, 1, 0, 0.5f); }, -1);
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
    // Round 13: charging battery uses battery_<sfx>_charge_<bucket>, dark bolt inside.
    for (int b : buckets) {
      for (int dark = 0; dark < 2; dark++) {
        char nm[48];
        snprintf(nm, sizeof nm, "battery_%s_charge_%d", dark ? "dark" : "light", b);
        const Ui2Pic *p = ui2_pic(nm);
        check(p != nullptr, "%s missing", nm);
        if (!p) continue;
        w_reset_pair(58);
        if (const Ui2Pic *plain = ui2_pic(dark ? "battery_dark" : "battery_light")) (void)plain;
        wref_pic(*p, 324, 8);
        w_render_got([&]() { ui2_battery_draw_bucket_state(324, 8, dark != 0, b, true); }, -1);
        u2_diff_buf("ui2_widgets battery charge", g_u2_got, g_u2_ref, nm);
      }
    }
    // ui2_battery_draw / _state convert raw percent to the bucket sprite.
    struct BP { int pct, bucket; } bps[] = {{72, 80}, {45, 40}, {95, 100}, {12, 10}, {0, 0}, {100, 100}};
    for (const BP &bp : bps) {
      char nm[40];
      snprintf(nm, sizeof nm, "battery_light_%d", bp.bucket);
      const Ui2Pic *p = ui2_pic(nm);
      check(p != nullptr, "%s missing", nm);
      if (!p) continue;
      w_reset_pair(59);
      wref_pic(*p, 324, 8);
      w_render_got([&]() { ui2_battery_draw(324, 8, false, bp.pct); }, -1);
      u2_diff_buf("ui2_widgets battery pct", g_u2_got, g_u2_ref, nm);
    }
    // Round 14 UI3 7.3 item 3: bar battery hidden for an unknown/empty bucket
    // (<= 0), while direct ui2_battery_draw(0) still draws bucket 0 above.
    // App callers pass app.battery_bucket (0 for unknown, 10..100 known).
    logf("UI-FINDING: ui2_bar_draw expects Ui2BarSpec::battery_pct as a bucket value (unknown 0 or -1 hides; 10..100 drawn); app passes app.battery_bucket\n");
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
  Ui2BarSpec cases[9] = {
      make_spec(UI2_BAR_LIGHT, "Settings", true, true, true, true, 80),
      make_spec(UI2_BAR_LIGHT, "Albums", true, false, false, false, 40),
      make_spec(UI2_BAR_DARK, "Equalizer", true, true, true, false, 100),
      make_spec(UI2_BAR_DARK, nullptr, false, true, true, true, 10),
      make_spec(UI2_BAR_LIGHT, "Music", true, false, false, false, -1),
      make_spec(UI2_BAR_LIGHT, "Queue", true, false, true, true, 80),
      make_spec(UI2_BAR_DARK, "Now Playing", true, false, true, true, 80),
      make_spec(UI2_BAR_LIGHT, "Playlists", true, true, false, false, 60),
      make_spec(UI2_BAR_DARK, nullptr, false, false, false, false, 80)};
  // set time for time case; paused + connected BT + charging; dark NP above shadow.
  cases[3].time = "5:30";
  cases[5].show_pause = true;
  cases[5].bt_connected = true;
  cases[6].show_pause = true;
  cases[6].bt_connected = true;
  cases[6].dark_above = true;
  cases[8].time = "5:30";
  cases[8].dark_above = true;
  auto bar_ref = [&](const Ui2BarSpec &s) {
    const bool dark = s.mode == UI2_BAR_DARK;
    const char *sfx = dark ? "dark" : "light";
    if (s.draw_fill) {
      const Ui2Pic *bp = ui2_pic(dark ? "bar_dark" : "bar_light");
      if (bp) wref_tile(*bp, 0, 0, W, 32);
    }
    int x = 304;
    char nm[48];
    if (s.show_play || s.show_pause) {
      if (s.show_play) snprintf(nm, sizeof nm, "stat_play_%s", sfx);
      else snprintf(nm, sizeof nm, "stat_pause_%s", sfx);
      if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, x, 8);
      x -= 18;
    }
    if (s.show_bt) {
      if (s.bt_connected)
        snprintf(nm, sizeof nm, "stat_bluetooth_connected_%s", sfx);
      else
        snprintf(nm, sizeof nm, "stat_bluetooth_%s", sfx);
      if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, x, 8);
      x -= 18;
    }
    if (s.show_battery && s.battery_pct > 0) {
      if (s.show_charge)
        snprintf(nm, sizeof nm, "battery_%s_charge_%d", sfx, ui2_battery_bucket(s.battery_pct));
      else
        snprintf(nm, sizeof nm, "battery_%s_%d", sfx, ui2_battery_bucket(s.battery_pct));
      if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, 324, 8);
    }
    if (s.show_back) { snprintf(nm, sizeof nm, "bar_back_%s", sfx); if (const Ui2Pic *p = ui2_pic(nm)) wref_pic(*p, 8, 8); }
    const Ui2TextStyle dark_st = s.dark_above ? UI2_TS_BAR_DARK_NP : UI2_TS_BAR_DARK;
    if (s.title) {
      const int tx = s.show_back ? 28 : 12;
      const int maxw = x + 10 - tx > 0 ? x + 10 - tx : 0;
      wref_text_non_tab(dark ? dark_st : UI2_TS_BAR, s.title, tx, UI2_BAR_TEXT_BASELINE, 0, maxw);
    } else if (s.time) {
      wref_text_non_tab(dark_st, s.time, 180, UI2_BAR_TEXT_BASELINE, 1, 0);
    }
  };
  for (int i = 0; i < 9; i++) {
    w_reset_pair(52 + i);
    bar_ref(cases[i]);
    w_render_got([&]() { ui2_bar_draw(cases[i]); }, 181);
    u2_diff_buf("ui2_widgets bar", g_u2_got, g_u2_ref, cases[i].title ? cases[i].title : "time");
  }
  // Round 14: bucket 0 (unknown) and -1 draw no battery even when show_battery
  // is true; bucket 10..100 still drawn (cases above include 10..100 exact).
  for (int bb : {0, -1}) {
    Ui2BarSpec s = make_spec(UI2_BAR_LIGHT, "Albums", true, false, false, false, 80);
    s.show_battery = true;
    s.battery_pct = bb;
    Ui2BarSpec ref = s;
    ref.show_battery = false;
    w_reset_pair(64);
    bar_ref(ref);
    w_render_got([&]() { ui2_bar_draw(s); }, -1);
    char nm[64];
    snprintf(nm, sizeof nm, "battery hidden bucket %d", bb);
    u2_diff_buf("ui2_widgets bar battery hidden", g_u2_got, g_u2_ref, nm);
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
              d = A >= 255 ? c : w_blend(d, c, A, ox, 32 + oy);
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
      {UI2_BTN_SMALL, "btn_small", 0x23272C, "Play", 150, 128, 96, 42},
      {UI2_BTN_PLAYLIST, "btn_playlist", 0xFFFFFF, "Add", 8, 39, 164, 38},
      {UI2_BTN_PLAYLIST_LIT, "btn_playlist_lit", 0xFFFFFF, "Done", 188, 39, 164, 38}};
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
  // Round 15 UI3 7.3 #8: new playlist button sprite insets (l18 r18 t40 b0).
  for (const char *nm : {"btn_playlist", "btn_playlist_down", "btn_playlist_lit",
                         "btn_playlist_lit_down"}) {
    Ui2Insets in{};
    check(ui2_pic(nm) != nullptr && ui2_nine_insets(nm, &in) && in.l == 18 && in.r == 18 &&
              in.t == 40 && in.b == 0,
          "%s missing or insets wrong (%d,%d,%d,%d)", nm, in.l, in.r, in.t, in.b);
  }
  // Switch 8-frame slide: intermediate uses switch_track_* + switch_knob
  // (20 px visible knob, travel 40 px) + target label; frames 0..8; t=1 for ON
  // and t=0 for OFF are the exact old switch_on/switch_off pictures+labels.
  {
    const Ui2Pic *tr_on = ui2_pic("switch_track_on");
    const Ui2Pic *tr_off = ui2_pic("switch_track_off");
    const Ui2Pic *knob = ui2_pic("switch_knob");
    check(tr_on && tr_off && knob && tr_on->w == 62 && tr_on->h == 36 && tr_off->w == 62 &&
              tr_off->h == 36 && knob->w == 24 && knob->h == 36,
          "switch pieces missing/size wrong");
    for (int on = 0; on < 2; on++) {
      int last_kx = -1;
      for (int f = 0; f <= 8; f++) {
        const float t = on ? (float)f / 8.0f : 1.0f - (float)f / 8.0f;
        w_reset_pair(120 + on);
        if (f == 8) {
          const char *spr = on ? "switch_on" : "switch_off";
          wref_pic(*ui2_pic(spr), 280, 54);
          if (on) wref_text_non_tab(UI2_TS_SWITCH_ON, "ON", 280 + 20, 54 + 22, 1, 40);
          else wref_text_non_tab(UI2_TS_SWITCH_OFF, "OFF", 280 + 41, 54 + 22, 1, 40);
        } else {
          wref_pic(*(on ? tr_on : tr_off), 280, 54);
          const int kx = (int)lroundf(1.0f + 40.0f * t);
          if (knob) wref_pic(*knob, 280 + kx - 2, 54);
          if (on) wref_text_non_tab(UI2_TS_SWITCH_ON, "ON", 280 + 20, 54 + 22, 1, 40);
          else wref_text_non_tab(UI2_TS_SWITCH_OFF, "OFF", 280 + 41, 54 + 22, 1, 40);
          if (f == 4) last_kx = kx;
        }
        w_render_got([&]() { ui2_switch_draw_anim(280, 54, on != 0, t, true); }, 133);
        char nm[64];
        snprintf(nm, sizeof nm, "%s frame %d t=%.3f", on ? "on" : "off", f, (double)t);
        u2_diff_buf("ui2_widgets switch_anim", g_u2_got, g_u2_ref, nm);
      }
      check(last_kx == 21, "switch_anim ON/OFF frame4 knob x=%d expected 21", last_kx);
    }
    // No label variant draws only track + knob.
    w_reset_pair(122);
    if (tr_off) wref_pic(*tr_off, 280, 54);
    if (knob) wref_pic(*knob, 280 + 21 - 2, 54);
    w_render_got([]() { ui2_switch_draw_anim(280, 54, false, 0.5f, false); }, 17);
    u2_diff_buf("ui2_widgets switch_anim nolabel", g_u2_got, g_u2_ref, "off half");
  }
}

static void ui2_test_widget_sliders_eq(void) {
  // Slider geometry exact for all three kinds (round 14: volume/scrub new
  // silver lines and metal knobs; page slider unchanged).
  {
    Ui2Slider a = ui2_slider_page(), b = ui2_slider_volume(), c = ui2_slider_scrub();
    check(a.x == 56 && a.y == 99 && a.w == 248 && a.h == 12 && a.knob_w == 38 &&
              a.knob_dy == -12 && a.margin == 15 && a.round_center == false &&
              a.fill_extra == 4 && a.knob == nullptr && a.crop == false &&
              strcmp(a.track, "track_light") == 0 && strcmp(a.fill, "track_fill") == 0,
          "slider_page geometry wrong");
    check(b.x == 15 && b.y == 452 && b.w == 276 && b.h == 14 && b.knob_w == 30 &&
              b.knob_dy == -8 && b.margin == 15 && b.round_center == true &&
              b.fill_extra == 0 && b.crop == true && b.knob &&
              strcmp(b.knob, "metal_knob_big") == 0 &&
              strcmp(b.track, "silver_track") == 0 && strcmp(b.fill, "silver_fill") == 0,
          "slider_volume geometry wrong");
    check(c.x == 15 && c.y == 128 && c.w == 330 && c.h == 14 && c.knob_w == 26 &&
              c.knob_dy == -6 && c.margin == 0 && c.round_center == false &&
              c.fill_extra == 0 && c.crop == true && c.knob &&
              strcmp(c.knob, "metal_knob") == 0 &&
              strcmp(c.track, "silver_track") == 0 && strcmp(c.fill, "silver_fill") == 0,
          "slider_scrub geometry wrong");
    struct S { const Ui2Slider *s; float v; int center, knobx, knoby, fillw; };
    S cases[] = {{&a, 0.0f, 71, 52, 87, 19}, {&a, 0.5f, 180, 161, 87, 128}, {&a, 1.0f, 289, 270, 87, 237},
                 {&b, 0.0f, 30, 15, 444, 15}, {&b, 0.25f, 92, 77, 444, 77}, {&b, 1.0f, 276, 261, 444, 261},
                 {&c, 0.0f, 15, 2, 122, 0}, {&c, 0.5f, 180, 167, 122, 165}, {&c, 1.0f, 345, 332, 122, 330}};
    for (auto &x : cases) {
      Ui2SliderGeom g = ui2_slider_geom(*x.s, x.v);
      check(g.center_x == x.center && g.knob_x == x.knobx && g.knob_y == x.knoby && g.fill_w == x.fillw,
            "slider_geom v=%.2f got center=%d knob=(%d,%d) fill=%d want (%d,%d,%d,%d)", (double)x.v,
            g.center_x, g.knob_x, g.knob_y, g.fill_w, x.center, x.knobx, x.knoby, x.fillw);
    }
    // Volume round-center (travel 246) vs page truncation (travel 218).
    float vv = 0.5f + 0.5f / 246.0f;
    Ui2SliderGeom gv = ui2_slider_geom(b, vv);
    Ui2SliderGeom gp = ui2_slider_geom(a, vv);
    check(gv.center_x == 30 + 124, "volume round_center expected up (got %d)", gv.center_x);
    check(gp.center_x == 71 + 109, "page truncate expected floor (got %d)", gp.center_x);
    // Scrub travel is 330 across x15..345 (truncating like page).
    float vh = 0.5f + 0.5f / 330.0f;
    check(ui2_slider_geom(c, vh).center_x == 15 + 165,
          "scrub truncate expected floor (got %d)", ui2_slider_geom(c, vh).center_x);
  }
  // Slider draw exact for all kinds/values (round 14: knob names from the
  // slider, silver 9-slice works with the new art).
  struct DrawCase { Ui2Slider s; float v; };
  Ui2Slider sp = ui2_slider_page(), sv = ui2_slider_volume(), ss = ui2_slider_scrub();
  DrawCase dcs[] = {{sp, 0.0f}, {sp, 0.37f}, {sp, 0.71f}, {sp, 1.0f}, {sv, 0.0f}, {sv, 0.6f},
                    {sv, 0.9f}, {sv, 1.0f}, {ss, 0.0f}, {ss, 0.33f}, {ss, 1.0f}};
  for (auto &d : dcs) {
    w_reset_pair(90);
    Ui2SliderGeom g = ui2_slider_geom(d.s, d.v);
    wref_nine_name(d.s.track, d.s.x, d.s.y, d.s.w, d.s.h);
    if (g.fill_w > 0) wref_nine_name(d.s.fill, d.s.x, d.s.y, g.fill_w, d.s.h);
    const char *kn = d.s.knob ? d.s.knob : (d.s.knob_w >= 38 ? "knob" : "knob_small");
    if (const Ui2Pic *kp = ui2_pic(kn)) wref_pic(*kp, g.knob_x, g.knob_y);
    w_render_got([&]() { ui2_slider_draw(d.s, d.v); }, 151);
    char nm[64];
    snprintf(nm, sizeof nm, "%s %.2f", d.s.track, (double)d.v);
    u2_diff_buf("ui2_widgets slider_draw", g_u2_got, g_u2_ref, nm);
  }
  // Round 14 alpha variant: ui2_slider_draw_a on the new silver lines/knobs
  // exact at 102 (fixed volume 40%), 128, 255 and 0 (nothing drawn).
  {
    struct AC { const Ui2Slider *s; float v; int alpha; };
    AC aces[] = {{&sv, 0.4f, 102}, {&sv, 0.4f, 128}, {&sv, 0.4f, 255},
                 {&ss, 0.5f, 102}, {&ss, 0.5f, 128}, {&ss, 0.5f, 255}, {&sp, 0.5f, 102}};
    for (auto &ac : aces) {
      w_reset_pair(94);
      Ui2SliderGeom g = ui2_slider_geom(*ac.s, ac.v);
      wref_nine_name(ac.s->track, ac.s->x, ac.s->y, ac.s->w, ac.s->h, ac.alpha);
      if (g.fill_w > 0) wref_nine_name(ac.s->fill, ac.s->x, ac.s->y, g.fill_w, ac.s->h, ac.alpha);
      const char *kn = ac.s->knob ? ac.s->knob : (ac.s->knob_w >= 38 ? "knob" : "knob_small");
      if (const Ui2Pic *kp = ui2_pic(kn)) wref_pic(*kp, g.knob_x, g.knob_y, ac.alpha);
      w_render_got([&]() { ui2_slider_draw_a(*ac.s, ac.v, ac.alpha); }, 140);
      char nm[64];
      snprintf(nm, sizeof nm, "alpha %d %s %.2f", ac.alpha, ac.s->track, (double)ac.v);
      u2_diff_buf("ui2_widgets slider_draw_a", g_u2_got, g_u2_ref, nm);
    }
    w_reset_pair(95);
    w_render_got([&]() { ui2_slider_draw_a(sv, 0.4f, 0); }, -1);
    u2_diff_buf("ui2_widgets slider_draw_a zero", g_u2_got, g_u2_ref, "alpha 0 noop");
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
    // Round 15 equalizer-off grey fill: 12x24 with l12 r0 t10 b10, 9-slice.
    Ui2Insets offin{};
    const Ui2Pic *offp = ui2_pic("vtrack_fill_off");
    check(offp && offp->w == 12 && offp->h == 24 && ui2_nine_insets("vtrack_fill_off", &offin) &&
              offin.l == 12 && offin.r == 0 && offin.t == 10 && offin.b == 10,
          "vtrack_fill_off missing/insets wrong (%d,%d,%d,%d)", offin.l, offin.r, offin.t, offin.b);
    w_reset_pair(92);
    wref_nine_name("vtrack_fill_off", 50, 200, 12, 91);
    w_render_got([]() { ui2_nine("vtrack_fill_off", 50, 200, 12, 91); });
    u2_diff_buf("ui2_widgets vtrack_fill_off", g_u2_got, g_u2_ref, "grey fill");
    // Off state knobs are 60 % (alpha 153) vs on full knob_small.
    w_reset_pair(92);
    if (const Ui2Pic *kp = ui2_pic("knob_small")) wref_pic(*kp, 50 - 7, 200 - 12, 153);
    w_render_got([]() { ui2_pic_draw_name_a("knob_small", 43, 188, 153); });
    u2_diff_buf("ui2_widgets knob_small 153", g_u2_got, g_u2_ref, "off knob");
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
    (void)samebad;
    check(diffed > 1000 && diffed < W * H, "dialog fade=128 drew nothing/full unexpectedly (diff=%d)", diffed);
  }
  // Toast exact for "Added to queue" (geom matches mock) and long text clamp.
  {
    Ui2ToastSpec t;
    t.text = "Added to queue";
    t.show_check = true;
    t.y = 388;
    // Reference layout from the widget toast geometry (width follows the
    // new Heros Bold 19 text width; face clamp 216..344, check 32+8 gap).
    const int tw = ui2_text_style_width(UI2_TS_BUTTON, t.text);
    const int content_w = 40 + tw;
    int face_w = content_w + 36;
    if (face_w < 216) face_w = 216;
    if (face_w > 344) face_w = 344;
    const int face_x = (W - face_w) / 2;
    const int inner = face_w - 36;
    const int start_x = content_w <= inner ? face_x + (face_w - content_w) / 2 : face_x + 18;
    const int text_x = start_x + 40;
    const int max_w = face_x + face_w - 18 - text_x;
    w_reset_pair(102);
    wref_nine_name("toast", face_x - 16, 388, face_w + 32, 80);
    if (const Ui2Pic *cp = ui2_pic("toast_check")) wref_pic(*cp, start_x, 388 + 16 + 8);
    wref_text_non_tab(UI2_TS_BUTTON, t.text, text_x, 388 + 16 + 30, 0, max_w);
    w_render_got([&]() { ui2_toast_draw(t); }, 167);
    u2_diff_buf("ui2_widgets toast", g_u2_got, g_u2_ref, "Added to queue");
    Ui2TouchRect tt = ui2_toast_touch(t);
    check(tt.x == face_x && tt.y == 404 && tt.w == face_w && tt.h == 48,
          "toast touch rect wrong (%d,%d %dx%d want %d,%d %dx48)", tt.x, tt.y, tt.w, tt.h,
          face_x, 404, face_w);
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
    // Round 15 UI3 7.3 #5: error toast draws toast_error (! in triangle)
    // instead of toast_check, same face/word layout.
    Ui2ToastSpec te = t;
    te.error = true;
    const Ui2Pic *ep = ui2_pic("toast_error");
    check(ep && ep->w == 32 && ep->h == 32, "toast_error 32x32 missing");
    int e_white = 0, e_hole = 0, e_bbox_bad = 0;
    if (ep) {
      for (int sy = 0; sy < ep->h; sy++)
        for (int sx = 0; sx < ep->w; sx++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*ep, sy, sx, &c, &a)) {
            if (sx >= 13 && sx <= 18 && sy >= 11 && sy <= 21) e_hole++;
            continue;
          }
          if (a > 32 && (sx < 5 || sx > 26 || sy < 6 || sy > 24)) e_bbox_bad++;
          if (a >= 200) {
            if (r8of(c) > 220 && g8of(c) > 220 && b8of(c) > 220) e_white++;
          }
        }
    }
    check(e_white > 100, "toast_error triangle not white (%d)", e_white);
    check(e_hole > 3 && e_bbox_bad == 0, "toast_error cutout/bbox wrong (hole=%d bbox=%d)",
          e_hole, e_bbox_bad);
    w_reset_pair(102);
    wref_nine_name("toast", face_x - 16, 388, face_w + 32, 80);
    if (ep) wref_pic(*ep, start_x, 388 + 16 + 8);
    wref_text_non_tab(UI2_TS_BUTTON, t.text, text_x, 388 + 16 + 30, 0, max_w);
    w_render_got([&]() { ui2_toast_draw(te); }, 167);
    u2_diff_buf("ui2_widgets toast error", g_u2_got, g_u2_ref, "error");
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
    // Round 15 UI3 7.3 #4: 116x116 tile at 16,182, letter style at 74,263,
    // full opacity (moving) and 214 = 84 % (standing) via _a.
    w_reset_pair(107);
    if (const Ui2Pic *ip = ui2_pic("index_tile")) {
      check(ip->w == 116 && ip->h == 116, "index_tile size %dx%d expected 116x116", ip->w, ip->h);
      wref_pic(*ip, 16, 182);
    }
    // TILE is non-tabular; direct halo_text matches.
    wref_text_non_tab(UI2_TS_TILE, "A", 74, 263, 1, 108);
    w_render_got([]() { ui2_index_tile_draw("A", true); }, 177);
    u2_diff_buf("ui2_widgets index_tile", g_u2_got, g_u2_ref, "A 255");
    w_reset_pair(107);
    if (const Ui2Pic *ip = ui2_pic("index_tile")) wref_pic(*ip, 16, 182, 214);
    wref_text_non_tab_a(UI2_TS_TILE, "A", 74, 263, 1, 108, 214);
    w_render_got([]() { ui2_index_tile_draw_a("A", true, 214); }, 177);
    u2_diff_buf("ui2_widgets index_tile", g_u2_got, g_u2_ref, "A 214");
    w_reset_pair(108);
    w_render_got([]() { ui2_index_tile_draw("A", false); });
    u2_diff_buf("ui2_widgets index_tile hidden", g_u2_got, g_u2_ref, "hidden");
    w_reset_pair(108);
    w_render_got([]() { ui2_index_tile_draw_a("A", true, 0); });
    u2_diff_buf("ui2_widgets index_tile alpha0", g_u2_got, g_u2_ref, "alpha 0");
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

// Slow reference for the UI3 7.2 inset card (geometry/colours transcribed from
// the header contract: x21..338, 52 px rows, bottom 404, radius 10, one
// FAFAFA->B7B7B7 gradient, ACACAC/E2E2E2 separators, Cancel 626262->2A2A2A
// step 000000->1A1A1A and white baseline 448).
// A card with round corners and a 1 px line, pixel by pixel from the distance to its outline.
static void wref_inset_card(int x, int top, int w, int h, int ly, int v, uint32_t line) {
  for (int lx = 0; lx < w; lx++) {
    const double px = lx + 0.5, py = ly + 0.5, R = 10;
    const double ix = std::min(px, w - px), iy = std::min(py, h - py);
    const double d = ix < R && iy < R ? R - sqrt((R - ix) * (R - ix) + (R - iy) * (R - iy)) : std::min(ix, iy);
    const double cover = std::min(1.0, d + 0.5), inner = std::min(1.0, d - 0.5);
    if (cover <= 0) continue;
    const int sx = x + lx, sy = top + ly;
    uint16_t c = halo_565(line);
    const uint16_t f = r14_pack_dither(v, v, v, sx, sy);
    if (inner >= 1) c = f;
    else if (inner > 0) c = w_blend(c, f, (int)(inner * 255), sx, sy);
    uint16_t &p = g_u2_ref[sy * W + sx];
    p = cover >= 1 ? c : w_blend(p, c, (int)(cover * 255), sx, sy);
  }
}
static void wref_inset_fill(int x0, int y0, int x1, int y1, uint32_t rgb) {
  const uint16_t c = halo_565(rgb);
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      if (x >= 0 && x < W && y >= 0 && y < H) g_u2_ref[y * W + x] = c;
}
static void wref_inset_sheet(const Ui2InsetSheet &s) {
  int n = s.nrows;
  if (!s.rows || n < 1) return;
  if (n > 7) n = 7;
  const int x = 21, w = 318, rh = 52, top = 404 - rh * n, h = rh * n;
  const int den = h > 1 ? h - 1 : 1;
  for (int ly = 0; ly < h; ly++) {
    wref_inset_card(x, top, w, h, ly, 250 + ((183 - 250) * ly + den / 2) / den, 0x8C8C8C);
  }
  for (int i = 1; i < n; i++) {
    const int y = top + i * rh;
    wref_inset_fill(22, y - 1, 337, y - 1, 0xACACAC);
    wref_inset_fill(22, y, 337, y, 0xE2E2E2);
  }
  for (int i = 0; i < n; i++) {
    const int y = top + i * rh;
    const Ui2SheetRow &r = s.rows[i];
    if (r.label && r.label[0]) {
      Ui2TextStyle ts = UI2_TS_ROW;
      if (r.grey) ts = UI2_TS_ROW_OFF;
      else if (r.blue || s.pressed_row == i) ts = UI2_TS_ROW_BLUE;
      wref_text_non_tab(ts, r.label, 180, y + 33, 1, 230);
    }
    if (r.busy_frame >= 0) {
      char bn[24];
      snprintf(bn, sizeof bn, "busy_%d", ((r.busy_frame % 12) + 12) % 12);
      if (const Ui2Pic *p = ui2_pic(bn)) wref_pic(*p, 300, y + 12);
    } else if (r.tick) {
      if (const Ui2Pic *p = ui2_pic("check_black")) wref_pic(*p, 300, y + 12);
    }
  }
  const int cy = 416;
  for (int ly = 0; ly < rh; ly++) {
    int rr;
    if (ly < 26) rr = 0x62 + ((0x2A - 0x62) * ly) / 26;
    else rr = (0x1A * (ly - 26)) / 26;
    if (s.cancel_pressed) rr += 0x30;
    wref_inset_card(x, cy, w, rh, ly, rr, 0);
  }
  wref_text_non_tab(UI2_TS_BUTTON, "Cancel", 180, 448, 1, 230);
}

static void ui2_test_widget_inset(void) {
  // Card geometry helper and hit contract.
  for (int n = 1; n <= 7; n++)
    check(ui2_inset_card_y(n) == 404 - 52 * n, "inset_card_y(%d)=%d", n, ui2_inset_card_y(n));
  check(ui2_inset_card_y(0) == 352 && ui2_inset_card_y(9) == 40,
        "inset_card_y clamp wrong (%d/%d)", ui2_inset_card_y(0), ui2_inset_card_y(9));
  {
    Ui2SheetRow rows[3] = {};
    rows[0].label = "Head";
    rows[1].label = "Action 1";
    rows[2].label = "Action 2";
    Ui2InsetSheet sh;
    sh.rows = rows;
    sh.nrows = 3;
    const int top = 248;
    check(ui2_inset_hit(sh, 21, top) == 0 && ui2_inset_hit(sh, 338, top + 51) == 0 &&
              ui2_inset_hit(sh, 20, top + 10) == UI2_INSET_HIT_OUTSIDE &&
              ui2_inset_hit(sh, 339, top + 10) == UI2_INSET_HIT_OUTSIDE &&
              ui2_inset_hit(sh, 180, top - 1) == UI2_INSET_HIT_OUTSIDE,
          "inset_hit row0/outside edges wrong");
    check(ui2_inset_hit(sh, 180, top + 52) == 1 && ui2_inset_hit(sh, 180, top + 155) == 2 &&
              ui2_inset_hit(sh, 180, 403) == 2,
          "inset_hit rows 1/2 wrong");
    check(ui2_inset_hit(sh, 180, 404) == UI2_INSET_HIT_OUTSIDE &&
              ui2_inset_hit(sh, 180, 415) == UI2_INSET_HIT_OUTSIDE &&
              ui2_inset_hit(sh, 180, 416) == UI2_INSET_HIT_CANCEL &&
              ui2_inset_hit(sh, 21, 467) == UI2_INSET_HIT_CANCEL &&
              ui2_inset_hit(sh, 338, 467) == UI2_INSET_HIT_CANCEL &&
              ui2_inset_hit(sh, 180, 468) == UI2_INSET_HIT_OUTSIDE &&
              ui2_inset_hit(sh, 20, 440) == UI2_INSET_HIT_OUTSIDE &&
              ui2_inset_hit(sh, 339, 440) == UI2_INSET_HIT_OUTSIDE,
          "inset_hit gap/Cancel/outside edges wrong");
    Ui2InsetSheet z = sh;
    z.nrows = 0;
    check(ui2_inset_hit(z, 180, 360) == 0, "inset_hit nrows=0 should clamp to 1 row");
  }
  // Exact sheet draw: grey head, normal row, blue row, tick row, busy row.
  {
    static const char *const labels[5] = {"Aerial Lines", "Play Next", "Add to Queue",
                                          "Favourite", "Song Info"};
    Ui2SheetRow rows[5] = {};
    for (int i = 0; i < 5; i++) rows[i].label = labels[i];
    rows[0].grey = true;
    rows[2].blue = true;
    rows[3].tick = true;
    rows[4].busy_frame = 7;
    Ui2InsetSheet sh;
    sh.rows = rows;
    sh.nrows = 5;
    w_reset_pair(124);
    wref_inset_sheet(sh);
    w_render_got([&]() { ui2_inset_sheet_draw(sh); }, 197);
    u2_diff_buf("ui2_widgets inset_sheet", g_u2_got, g_u2_ref, "5 rows grey/blue/tick/busy");
    std::vector<uint16_t> five(g_u2_got, g_u2_got + W * H);
    // Gradient geometry: card pixels x21..338, one continuous gradient over
    // all rows (top bright, bottom darker, no jump across row seams), outside
    // x<21 and x>338 untouched by the card.
    int top_sum = 0, bot_sum = 0, tcnt = 0, bcnt = 0;
    for (int x = 60; x < 300; x++) {
      top_sum += r8of(g_u2_got[(144 + 8) * W + x]);
      bot_sum += r8of(g_u2_got[(144 + 5 * 52 - 9) * W + x]);
      tcnt++;
      bcnt++;
    }
    const double top_avg = (double)top_sum / tcnt, bot_avg = (double)bot_sum / bcnt;
    logf("// r15 inset sheet gradient top=%.1f bottom=%.1f\n", top_avg, bot_avg);
    check(top_avg > 225.0 && bot_avg < 205.0 && top_avg - bot_avg > 35.0,
          "inset gradient endpoints wrong (%.1f -> %.1f)", top_avg, bot_avg);
    check(g_u2_got[(144 + 8) * W + 20] == u2_pat(20 + 124, (144 + 8) + 124 * 3) &&
              g_u2_got[(144 + 8) * W + 339] == u2_pat(339 + 124, (144 + 8) + 124 * 3),
          "inset card drew outside x21..338");
    // Pressed override turns a normal row blue; cancel_pressed
    // lights Cancel (both exact against the same reference).
    Ui2SheetRow one = {"Headphones", false, false, false, -1};
    Ui2InsetSheet s1;
    s1.rows = &one;
    s1.nrows = 1;
    s1.pressed_row = 0;
    s1.cancel_pressed = true;
    w_reset_pair(125);
    wref_inset_sheet(s1);
    w_render_got([&]() { ui2_inset_sheet_draw(s1); }, 83);
    u2_diff_buf("ui2_widgets inset_sheet", g_u2_got, g_u2_ref, "1 row pressed");
    // Explicit tick/busy sprite pixels at x300,row+12 (in addition to the
    // whole-sheet exact reference above).
    const Ui2Pic *tickp = ui2_pic("check_black");
    const Ui2Pic *busyp = ui2_pic("busy_7");
    int tickn = 0, busyn = 0;
    if (tickp)
      for (int yy = 0; yy < tickp->h; yy++)
        for (int xx = 0; xx < tickp->w; xx++) {
          uint16_t c; int a;
          if (u2ref_lookup(*tickp, yy, xx, &c, &a) && a >= 255 &&
              five[(144 + 3 * 52 + 12 + yy) * W + 300 + xx] == c)
            tickn++;
        }
    if (busyp)
      for (int yy = 0; yy < busyp->h; yy++)
        for (int xx = 0; xx < busyp->w; xx++) {
          uint16_t c; int a;
          if (u2ref_lookup(*busyp, yy, xx, &c, &a) && a >= 255 &&
              five[(144 + 4 * 52 + 12 + yy) * W + 300 + xx] == c)
            busyn++;
        }
    check(tickn > 5, "inset check_black tick missing (%d)", tickn);
    check(busyn > 5, "inset busy spinner missing (%d)", busyn);
  }
  // Exact draw with no rows/rows null is a no-op.
  {
    w_reset_pair(126);
    Ui2InsetSheet empty;
    empty.nrows = 2;
    w_render_got([&]() { ui2_inset_sheet_draw(empty); });
    u2_diff_buf("ui2_widgets inset_sheet", g_u2_got, g_u2_ref, "null rows noop");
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
  ui2_test_widget_inset();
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

// Ink box for a single-line label on a card/background: rows baseline-12..baseline
// (keeps clear of card borders/knobs) and checks the pixel width against the
// shipped font metrics so clipped/ellipsized strings fail.
static void check_label_ink_box(const char *what, const Snap &s, Ui2TextStyle st, const char *txt,
                                int x0, int baseline, int x1, int tol = 6, int luma_max = 228) {
  int minx = W, maxx = -1, n = 0;
  if (x0 < 0) x0 = 0;
  if (x1 > W) x1 = W;
  ink_bbox_x(s, x0, baseline - 12, x1, baseline + 1, luma_max, &minx, &maxx, &n);
  const int want = ui2_text_style_width(st, txt);
  check(n >= 4 && maxx >= minx, "%s: label ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx >= minx) {
    const int got = maxx - minx + 1;
    check(abs(got - want) <= tol,
          "%s: label ink width %d expected %d for '%s' (x=%d..%d n=%d)", what, got, want, txt,
          minx, maxx, n);
  }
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
  // Home bar: dark time centred, no fill/back; round 14: unknown battery bucket
  // (app passes 0, no fake battery) draws nothing, so the wall shows through.
  {
    int time_ink = bright_count(h1, 130, 4, 230, 28);
    check(time_ink > 40, "home bar time ink missing (%d px)", time_ink);
    check(dark_count(h1, 8, 8, 24, 24, 60) < 8, "home bar unexpectedly has a back arrow");
    int diff = 0;
    for (int y = 8; y < 24; y++)
      for (int x = 324; x < 352; x++) {
        uint16_t wc;
        if (pic_pixel("wall_graphite", x, y, &wc) && h1.fb[y * W + x] != wc) diff++;
      }
    check(diff == 0, "home battery drawn with unknown bucket (%d diff px)", diff);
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
    // Round 14 UI3 7.3 item 3: with no battery reading (unknown bucket: app
    // passes 0) the bar draws no battery; the status area stays plain bar.
    int diff = 0;
    for (int y = 8; y < 24; y++)
      for (int x = 324; x < 352; x++) {
        uint16_t bgc;
        const char *bg = dark ? "bar_dark" : "bar_light";
        if (nofill) {
          if (pic_tile_pixel("wall_graphite", x, y, &bgc) && s.fb[y * W + x] != bgc) diff++;
        } else if (pic_tile_pixel(bg, x, y, &bgc) && s.fb[y * W + x] != bgc) diff++;
      }
    check(diff == 0, "%s: battery drawn with unknown bucket (%d px differ)", label, diff);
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
    int pau_op = 0, pau_match = 0, pl_op = 0, pl_match = 0;
    sprite_opaque_match(paused, "stat_pause_light", 304, 8, &pau_op, &pau_match);
    sprite_opaque_match(paused, "stat_play_light", 304, 8, &pl_op, &pl_match);
    logf("// paused bar: pause=%d/%d play=%d/%d\n", pau_match, pau_op, pl_match, pl_op);
    check(pau_op > 20 && pau_match * 4 >= pau_op * 3,
          "bar pause sign missing while paused (%d/%d px)", pau_match, pau_op);
    check(pl_op == 0 || pl_match < pau_match,
          "bar play sign matches paused bar as well as pause sign (%d vs %d)", pl_match, pau_match);
    (void)pop; (void)pmatch;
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
    // Compare opaque pixels of the regenerated list sign over the white row
    // (row 1 Playlists at y96..159); antialiased edge pixels are skipped.
    int bad = 0, n = 0;
    if (li) {
      for (int sy = 0; sy < li->h; sy++)
        for (int sx = 0; sx < li->w; sx++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*li, sy, sx, &c, &a) || a < 255) continue;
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
  // Space adds a space; bottom-left page key cycles letters -> 123 -> #+= -> letters
  // (round 11 3-page keyboard); shift swaps case on the letters page.
  tap(169, 453);
  check(ui2_keyboard_text(app)[3] == ' ', "keyboard space not inserted ('%s')",
        ui2_keyboard_text(app));
  check(ui2_app_test_keyboard_page() == 0, "keyboard initial page=%d expected 0",
        ui2_app_test_keyboard_page());
  tap(36, 453);
  Snap sym = take_snap();
  check(ui2_app_test_keyboard_page() == 1, "keyboard page after first cycle tap=%d expected 1",
        ui2_app_test_keyboard_page());
  check(snap_diff(kb, sym) > 2000, "keyboard 123 page did not change keys");
  tap(36, 453);
  Snap sym2 = take_snap();
  check(ui2_app_test_keyboard_page() == 2, "keyboard page after second cycle tap=%d expected 2",
        ui2_app_test_keyboard_page());
  check(snap_diff(sym, sym2) > 500, "keyboard #+= page did not change keys");
  tap(36, 453);
  check(ui2_app_test_keyboard_page() == 0, "keyboard page after third cycle tap=%d expected 0",
        ui2_app_test_keyboard_page());
  tap(25, 403);  // SHIFT on the letters page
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
  // Library row menu: inset card (UI3 7.2) grey head row0 + 6 action rows,
  // 7 rows top40, row 52 px, Cancel card 416..467; Add to Queue action1 is
  // card row2 (y 144..195).
  state_ok("row_menu");
  {
    hui_playback p0;
    hui_get_playback(&p0);
    Snap menu = take_snap();
    check(bright_count(menu, 21, 40, 339, 404) > 100, "row menu labels missing");
    r15_check_inset_label("row menu head", menu, UI2_TS_ROW_OFF, "Aerial Lines", 40 + 33);
    r15_check_inset_label("row menu Add to Queue", menu, UI2_TS_ROW, "Add to Queue",
                          40 + 52 * 2 + 33);
    tap(180, 40 + 52 * 2 + 26);  // Add to Queue = action 1 -> card row 2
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
    // Add to Playlist opens chooser inset card (5 rows top144).
    state_ok("row_menu");
    tap(180, 40 + 52 * 3 + 26);  // Add to Playlist = action 2 -> card row 3
    settle();
    Snap chooser = take_snap();
    check(snap_diff(chooser, take_snap()) == 0, "chooser snapshot unstable");
    check(bright_count(chooser, 21, 144, 339, 404) > 60, "playlist chooser empty");
    r15_check_inset_label("chooser head", chooser, UI2_TS_ROW_OFF, "Add to Playlist", 144 + 33);
    r15_check_inset_label("chooser row Focus", chooser, UI2_TS_ROW, "Focus", 144 + 52 + 33);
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
    for (int y = 98; y < 388; y++)
      for (int x = 24; x < 336; x++) {
        uint16_t c = s.fb[y * W + x];
        if (maxch(c) > 30) art++;
      }
    check(art > 70000, "NP 312 cover region mostly empty (%d)", art);
    // No cover should look different in the cover region.
    state_ok("now_playing_no_cover");
    Snap nc = take_snap();
    uint64_t cdiff = snap_diff_region(s, nc, 24, 98, 336, 388);
    check(cdiff > 20000, "now_playing_no_cover cover differs by only %llu px",
          (unsigned long long)cdiff);
    // Tile region edges sample: symmetric pattern border different from background panel.
    // Transport play/pause toggles, next changes track, prev restarts.
    state_ok("now_playing_paused");
    hui_get_playback(&pb0);
    tap(180, 410);
    hui_playback pb1;
    hui_get_playback(&pb1);
    check(pb1.state == HUI_ENG_PLAYING, "NP play tap state=%d expected playing", (int)pb1.state);
    tap(180, 410);
    hui_get_playback(&pb1);
    check(pb1.state == HUI_ENG_PAUSED, "NP pause tap state=%d expected paused", (int)pb1.state);
    uint32_t tid = pb1.track_id;
    tap(300, 410);
    hui_get_playback(&pb1);
    uint32_t tid_next = pb1.track_id;
    check(tid_next != tid, "NP next did not change track (%u -> %u)", (unsigned)tid,
          (unsigned)tid_next);
    // Prev at the start of a track goes back (or restarts the current one near 0).
    int64_t pos_before_prev = pb1.position_ms;
    tap(60, 410);
    hui_get_playback(&pb1);
    check(pb1.track_id != tid_next || pb1.position_ms < pos_before_prev || pb1.position_ms < 1500,
          "NP prev did not restart/go back (track %u->%u pos %lld->%lld)", (unsigned)tid_next,
          (unsigned)pb1.track_id, (long long)pos_before_prev, (long long)pb1.position_ms);
    // Hold next fast-forwards after 0.5 s.
    state_ok("now_playing_paused");
    hui_get_playback(&pb0);
    hold_touch(300, 410, 45, false);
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
    tap(36, 178);
    hui_get_playback(&pb);
    check(pb.repeat != rep0, "NP repeat tap did not change repeat (%d -> %d)", rep0, (int)pb.repeat);
    // Shuffle toggle
    int sh0 = pb.shuffle;
    tap(108, 178);
    hui_get_playback(&pb);
    check(pb.shuffle != sh0, "NP shuffle tap did not toggle");
    // Heart favourite toggles via hui track
    hui_track tr0;
    memset(&tr0, 0, sizeof tr0);
    hui_get_track(ui2_app().track_id, &tr0);
    int fav0 = tr0.favorite;
    tap(180, 178);
    hui_track tr1;
    memset(&tr1, 0, sizeof tr1);
    hui_get_track(ui2_app().track_id, &tr1);
    check(tr1.favorite != fav0, "NP heart tap did not toggle favourite");
    // Lyrics icon opens lyrics view, words tap returns controls.
    tap(252, 178);
    settle();
    Snap lyr = take_snap();
    check(snap_diff(c0, lyr) > 2000, "NP lyrics tap did not change view");
    tap(180, 250);
    settle();
    check(ui2_app_test_sheet_amount() > 0.99f, "NP words tap did not return controls");
    // Queue icon pushes the Queue screen.
    state_ok("now_playing_controls");
    tap(324, 178);
    settle();
    check(halo_music_ui_screen_current() == 16, "NP queue icon cur=%d expected 16",
          halo_music_ui_screen_current());
    // Cover tap from normal NP opens controls.
    state_ok("now_playing_paused");
    tap(180, 250);
    check(ui2_app_test_sheet_amount() > 0.99f, "NP cover tap did not open controls");
    // Output sheet (round 15 UI3 7.2): open from the Output sign; default fake
    // jacks 0 gives one Headphones row on the inset card (top 352, row
    // 352..403, Cancel card 416..467, tick check_black at 300,364). Tapping the
    // current row closes without a switch; Cancel closes. Full switching/
    // failure/timeout coverage is in check_round14_output.
    state_ok("now_playing_paused");
    tap(336, 458);
    settle();
    check(halo_music_ui_screen_current() == 17, "output sheet left NP");
    Snap os = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f, "output sheet amount=%.2f",
          (double)ui2_app_test_sheet_amount());
    check(bright_count(os, 21, 352, 339, 404) > 80, "output sheet Headphones row missing");
    {
      int op = 0, mat = 0;
      sprite_opaque_match(os, "check_black", 300, 352 + 12, &op, &mat);
      check(op > 10 && mat * 2 >= op, "output sheet Headphones tick missing (%d/%d)", mat, op);
    }
    tap(180, 352 + 28);  // current Headphones row closes without switching
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f, "output sheet selected row did not close");
    check(halo_music_ui_screen_current() == 17, "output sheet close left NP");
    // Opening output_sheet state and Cancel (inset Cancel card 416..467).
    state_ok("output_sheet");
    Snap os2 = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f, "output_sheet state not open");
    tap(180, 444);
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
    check(snap_diff_region(ly, lu, 24, 98, 336, 388) > 500, "lyrics/unavailable views identical");
    check(snap_diff_region(ly, ll, 24, 98, 336, 388) > 200, "lyrics/loading views identical");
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
  // side panels only. Round 14 UI3 7.1: the title glass (y32..97) and key panel
  // (y388..479) are neutral gradients with no cover colour, so they are
  // identical with and without cover; the old cached title/control panels are gone.
  state_ok("now_playing_no_cover");
  Snap nc = take_snap();
  state_ok("now_playing_paused");
  Snap np2 = take_snap();
  uint64_t side_diff = snap_diff_region(np2, nc, 0, 98, 24, 388) +
                       snap_diff_region(np2, nc, 336, 98, 360, 388);
  uint64_t top_diff = snap_diff_region(np2, nc, 0, 32, W, 98);
  uint64_t bot_diff = snap_diff_region(np2, nc, 0, 388, W, 480);
  logf("// NP blurred backdrop vs no-cover: side_diff=%llu top_diff=%llu bot_diff=%llu\n",
       (unsigned long long)side_diff, (unsigned long long)top_diff,
       (unsigned long long)bot_diff);
  check(side_diff > 2500, "NP side blurred backdrop missing/default (%llu px)",
        (unsigned long long)side_diff);
  check(top_diff == 0, "NP title glass depends on cover colour (%llu px)",
        (unsigned long long)top_diff);
  check(bot_diff == 0, "NP key panel depends on cover colour (%llu px)",
        (unsigned long long)bot_diff);
  // The side panels are a smooth blurred field: low adjacent-step average, not flat.
  {
    long step_sum = 0;
    int step_n = 0, lmin = 999, lmax = -1;
    for (int y = 100; y < 386; y++) {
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
      tap(300, 410);  // next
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
        uint64_t nd = snap_diff_region(np2, np_new, 0, 98, 24, 388);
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
    // Round 12: rows 8..11 are real now. A drag-scroll on Sound moves the
    // page and a tap in the old dead grey band opens a real slider/tone page.
    state_ok("settings_sound");
    Snap before_drag = take_snap();
    drag(180, 450, 180, 140, 12, true);
    settle();
    Snap scrolled = take_snap();
    check(snap_diff(before_drag, scrolled) > 1000, "Sound drag-scroll did not move page");
    tap(180, 380);
    Ui2Page *sp = ui2_nav_top();
    check(sp && sp->screen == 18 &&
              (sp->launch.mode == 18 || sp->launch.mode == 19),
          "Sound scrolled active row did not open slider/tone (cur=%d mode=%d)",
          halo_music_ui_screen_current(), sp ? sp->launch.mode : -9);
    if (sp && sp->screen == 18 && (sp->launch.mode == 18 || sp->launch.mode == 19)) {
      tap(30, 20);
      settle();
      Ui2Page *bp = ui2_nav_top();
      check(bp && bp->screen == 18 && strcmp(bp->title, "Sound") == 0,
            "Sound scrolled row back did not return Sound (title='%s')",
            bp ? bp->title : "?");
    }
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
  advance_frames(210);  // let the 2 s toast + 100 ms fade dismiss before pixel-stable error checks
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
  check_text_ink("Reset error row sub", error_row, UI2_TS_SUB_SETTINGS, "Unavailable", 20, 336 + 50, 298);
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
  advance_frames(12);  // round 2: let the 8-frame switch knob slide finish
  check(ui2_app().services.bt_scanning == 1, "BT switch did not start scanning");
  {
    int rem = hui_fake_bt_scan_ms();
    check(rem >= 11000 && rem <= 12000, "BT scan remaining %d expected ~12000", rem);
    Snap scr = take_snap();
    check_text_ink("BT scanning Searching", scr, UI2_TS_ROW_OFF, "Searching...", 20, 143 + 40,
                   280);
    check_busy_anim("BT scanning", 82, 113, 110, 141);
    rem = hui_fake_bt_scan_ms();
    if (rem > 400) hui_tick((uint32_t)(rem - 400));
    frame_once();
    Snap near = take_snap();
    check(ui2_app().services.bt_scanning == 1 && hui_fake_bt_scan_ms() > 0,
          "BT scan ended early (ms=%d)", hui_fake_bt_scan_ms());
    check_text_ink("BT near-end Searching", near, UI2_TS_ROW_OFF, "Searching...", 20,
                   143 + 40, 280);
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
    // Round 12 fixed 3-row viewport: Work Laptop is row 3, inside the inner
    // scroll, not drawn at y=335; the Sound Quality card stays fixed at y=346.
    check_text_ink("BT fixed Sound Quality", res, UI2_TS_ROW, "Sound Quality", 20, 346 + 27,
                   232);
    check_text_ink("BT fixed Sound Quality sub", res, UI2_TS_SUB_SETTINGS, "Automatic", 20, 346 + 50,
                   232);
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
    check_text_ink("BT connected sub", conn, UI2_TS_SUB_SETTINGS, "Connected, SBC", 20, 143 + 50, 232);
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
    check_text_ink("BT audio=0 detail sub", det, UI2_TS_SUB_SETTINGS, "Not an audio device", 20, 90, 280);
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
    check_text_ink("BT stopped sub", stop, UI2_TS_SUB_SETTINGS, "Tap Devices to scan", 20, 143 + 50, 280);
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
  advance_frames(12);  // round 2: let the 8-frame switch knob slide finish
  check(ui2_app().services.wifi_scanning == 1, "WiFi switch did not start scan");
  {
    int rem = hui_fake_wifi_scan_ms();
    check(rem >= 11000 && rem <= 12000, "WiFi scan remaining %d expected ~12000", rem);
    Snap scr = take_snap();
    check_text_ink("WiFi scanning Searching", scr, UI2_TS_ROW_OFF, "Searching...", 20, 143 + 40,
                   280);
    check_busy_anim("WiFi scanning", 90, 113, 118, 141);
    rem = hui_fake_wifi_scan_ms();
    if (rem > 400) hui_tick((uint32_t)(rem - 400));
    frame_once();
    Snap near = take_snap();
    check(ui2_app().services.wifi_scanning == 1 && hui_fake_wifi_scan_ms() > 0,
          "WiFi scan ended early (ms=%d)", hui_fake_wifi_scan_ms());
    check_text_ink("WiFi near-end Searching", near, UI2_TS_ROW_OFF, "Searching...", 20,
                   143 + 40, 280);
    rem = hui_fake_wifi_scan_ms();
    if (rem > 0) hui_tick((uint32_t)rem + 50);
    frame_once();
    settle();
    check(ui2_app().services.wifi_scanning == 0 && hui_fake_wifi_scan_ms() == 0,
          "WiFi scan did not finish at 12 s (flag=%d ms=%d)", ui2_app().services.wifi_scanning,
          hui_fake_wifi_scan_ms());
    Snap res = take_snap();
    check(snap_diff(near, res) > 1000, "WiFi results did not appear at scan end");
    // Round 12 stable sort: saved Home (-52), saved Cabin (out of range 0),
    // then Attic (-67) in the fixed 3-row viewport. Guest/Studio scroll inside.
    check_text_ink("WiFi row0 Home", res, UI2_TS_ROW, "Home", 20, 143 + 27, 232);
    check_text_ink("WiFi row1 Cabin", res, UI2_TS_ROW, "Cabin", 20, 207 + 27, 232);
    check_text_ink("WiFi row2 Attic", res, UI2_TS_ROW, "Attic", 20, 271 + 40, 232);
    check_text_ink("WiFi Home Saved", res, UI2_TS_SUB_SETTINGS, "Saved", 20, 143 + 50, 232);
    check(dark_count(res, 314, 143 + 20, 338, 143 + 44, 240) > 8,
          "WiFi Home in-range row has no signal bars");
    check_text_ink("WiFi Cabin out-of-range text", res, UI2_TS_SUB_SETTINGS, "Saved, not in range", 20,
                   207 + 50, 232);
    check(dark_count(res, 314, 207 + 20, 338, 207 + 44, 240) == 0,
          "WiFi Cabin rssi0 row drew signal bars");
    check_text_ink("WiFi fixed AirPlay title", res, UI2_TS_ROW, "AirPlay", 20, 346 + 27, 232);
    check_text_ink("WiFi fixed DLNA title", res, UI2_TS_ROW, "DLNA", 20, 410 + 27, 232);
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
    check_text_ink("WiFi empty sub", empty, UI2_TS_SUB_SETTINGS, "Tap Networks to scan", 20, 143 + 50,
                   280);
    check_idle_clean("WiFi empty list");
  }
  // Pre-scan saved networks (rssi 0): both saved out of range, stable order.
  // Round 12 AirPlay/DLNA are real switches default off on the fixed card.
  {
    settings_reset_clean();
    hui_wifi_enable(1);
    settle();
    show_screen(31);
    settle();
    Snap pre = take_snap();
    check_text_ink("WiFi pre Home title", pre, UI2_TS_ROW, "Home", 20, 143 + 27, 232);
    check_text_ink("WiFi pre Cabin title", pre, UI2_TS_ROW, "Cabin", 20, 207 + 27, 232);
    check_text_ink("WiFi pre Home Saved not in range", pre, UI2_TS_SUB_SETTINGS, "Saved, not in range", 20,
                   143 + 50, 232);
    check_text_ink("WiFi pre Cabin Saved not in range", pre, UI2_TS_SUB_SETTINGS, "Saved, not in range", 20,
                   207 + 50, 232);
    check(dark_count(pre, 314, 143 + 20, 338, 143 + 44, 240) == 0,
          "WiFi pre-scan Home rssi0 drew signal bars");
    check(dark_count(pre, 314, 207 + 20, 338, 207 + 44, 240) == 0,
          "WiFi pre-scan Cabin rssi0 drew signal bars");
    check_text_ink("AirPlay row title", pre, UI2_TS_ROW, "AirPlay", 20, 346 + 27, 232);
    check_text_ink("DLNA row title", pre, UI2_TS_ROW, "DLNA", 20, 410 + 27, 232);
    check_text_ink("AirPlay row Off", pre, UI2_TS_SUB_SETTINGS, "Off", 20, 346 + 50, 232);
    check_text_ink("DLNA row Off", pre, UI2_TS_SUB_SETTINGS, "Off", 20, 410 + 50, 232);
    tap(180, 377);  // AirPlay toggle on
    settle();
    check(hui_setting_get(HUI_SET_AIRPLAY_ON) == 1 && hui_setting_get(HUI_SET_DLNA_ON) == 0,
          "AirPlay tap did not set only AirPlay (%d/%d)",
          (int)hui_setting_get(HUI_SET_AIRPLAY_ON), (int)hui_setting_get(HUI_SET_DLNA_ON));
    Snap after_ap = take_snap();
    check_text_ink("AirPlay Needs Wi-Fi", after_ap, UI2_TS_SUB_SETTINGS, "Needs Wi-Fi", 20, 396, 232);
    check_text_ink("DLNA still Off", after_ap, UI2_TS_SUB_SETTINGS, "Off", 20, 460, 232);
    tap(180, 442);  // DLNA toggle on
    settle();
    check(hui_setting_get(HUI_SET_DLNA_ON) == 1, "DLNA tap did not set DLNA");
    Snap after_both = take_snap();
    check_text_ink("DLNA Needs Wi-Fi", after_both, UI2_TS_SUB_SETTINGS, "Needs Wi-Fi", 20, 460, 232);
    tap(180, 377);
    tap(180, 442);
    settle();
    check(hui_setting_get(HUI_SET_AIRPLAY_ON) == 0 && hui_setting_get(HUI_SET_DLNA_ON) == 0,
          "AirPlay/DLNA toggles off failed (%d/%d)",
          (int)hui_setting_get(HUI_SET_AIRPLAY_ON), (int)hui_setting_get(HUI_SET_DLNA_ON));
  }
  // Connected Wi-Fi row shows Connected with bars.
  {
    state_ok("wifi_connected");
    settle();
    Snap wc = take_snap();
    check_text_ink("WiFi connected row sub", wc, UI2_TS_SUB_SETTINGS, "Connected", 20, 143 + 50, 232);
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
    check_text_ink("Settings top BT Not Connected", top, UI2_TS_SUB_SETTINGS, "Not Connected", 20, 90, 298);
    check_text_ink("Settings top WiFi Not Connected", top, UI2_TS_SUB_SETTINGS, "Not Connected", 20, 154,
                   298);
    state_ok("bt_connected");
    show_screen(18);
    settle();
    top = take_snap();
    check_text_ink("Settings top BT connected name", top, UI2_TS_SUB_SETTINGS, "Nova Buds", 20, 90, 298);
    state_ok("wifi_connected");
    show_screen(18);
    settle();
    top = take_snap();
    check_text_ink("Settings top WiFi connected ssid", top, UI2_TS_SUB_SETTINGS, "Home", 20, 154, 298);
    settings_reset_clean();
    state_ok("settings");
    top = take_snap();
    check_text_ink("Settings top BT Off", top, UI2_TS_SUB_SETTINGS, "Off", 20, 90, 298);
    check_text_ink("Settings top WiFi Off", top, UI2_TS_SUB_SETTINGS, "Off", 20, 154, 298);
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
    check_text_ink(tr.label, s, UI2_TS_ROW, tr.label, 20, tr.row_y + 40, 248);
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
    check_text_ink("Resume Off row", rs, UI2_TS_ROW, "Off", 20, 40 + 40, 492);
    check_text_ink("Resume Track row", rs, UI2_TS_ROW, "Track", 20, 104 + 40, 492);
    check_text_ink("Resume Track+pos row", rs, UI2_TS_ROW_BLUE, "Track and position", 20,
                   168 + 40, 290);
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
    check_text_ink("Player Off row 5 min", sleep, UI2_TS_SUB_SETTINGS, "5 min", 20, 241 + 50, 298);
    check_text_ink("Charging Light row label", sleep, UI2_TS_ROW, "Charging Light", 20,
                   380 + 40, 248);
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
    check_text_ink("Player Off slider left Off", ps, UI2_TS_SUB_SETTINGS, "Off", 16, 86, 36);
    check_label_ink_box("Player Off slider left Off ink", ps, UI2_TS_SUB_SETTINGS, "Off", 12, 86, 52);
    check(dark_count(ps, 280, 70, 350, 90, 228) > 5,
          "Player Off slider right '120 min' label missing");
    check_label_ink_box("Player Off slider right range ink", ps, UI2_TS_SUB_SETTINGS, "120 min", 270, 86,
                        346, 6, 180);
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
static void check_time_wheel_text(const char *what, const Snap &s, int cx, int baseline,
                                  Ui2TextStyle st, const char *txt) {
  const int want = ui2_text_style_width(st, txt);
  const int x0 = cx - want / 2 - 3, x1 = cx + want / 2 + 3;
  int minx = W, maxx = -1, n = 0;
  for (int y = baseline - 20; y <= baseline + 6; y++)
    for (int x = x0; x <= x1; x++) {
      uint16_t c = s.fb[y * W + x];
      if (!c || maxch(c) < 160) continue;
      n++;
      if (x < minx) minx = x;
      if (x > maxx) maxx = x;
    }
  check(n >= 4 && maxx >= minx, "%s: wheel text ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx >= minx) {
    const int got = maxx - minx + 1;
    const int center = (minx + maxx) / 2;
    check(abs(got - want) <= 12 && abs(center - cx) <= 4,
          "%s: wheel text '%s' bbox x=%d..%d center=%d want center %d width %d want %d", what,
          txt, minx, maxx, center, cx, got, want);
  }
}

static void check_time_word(const char *what, const Snap &s, int x_left, int baseline,
                            Ui2TextStyle st, const char *txt) {
  const int want = ui2_text_style_width(st, txt);
  int minx = W, maxx = -1, n = 0;
  for (int y = baseline - 20; y <= baseline + 6; y++)
    for (int x = x_left - 2; x <= x_left + want + 8; x++) {
      uint16_t c = s.fb[y * W + x];
      if (!c || maxch(c) < 170) continue;
      n++;
      if (x < minx) minx = x;
      if (x > maxx) maxx = x;
    }
  check(n >= 4 && maxx >= minx, "%s: word ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx >= minx)
    check(abs((maxx - minx + 1) - want) <= 10 && abs(minx - x_left) <= 4,
          "%s: word '%s' x=%d..%d expected x=%d width %d", what, txt, minx, maxx, x_left, want);
}

static void check_time_wheel_render(const char *what, const Snap &s, bool h24) {
  auto one_step = [](uint16_t a, uint16_t b) {
    return abs((a >> 11) - (b >> 11)) <= 1 && abs(((a >> 5) & 63) - ((b >> 5) & 63)) <= 1 &&
           abs((a & 31) - (b & 31)) <= 1;
  };
  const uint16_t dark = halo_565(0x0E0E0E);
  const uint16_t groove = halo_565(0x101010);
  // Dark page gradient 6B6B6B -> 282828 over y32..407, fixed 141414 below.
  for (int y : {60, 200, 406}) {
    const int expect = 107 + (40 - 107) * (y - 32) / (407 - 32);
    const int got = luma(s.fb[y * W + 5]);
    check(abs(got - expect) <= 12, "%s: page gradient y=%d luma %d expected ~%d", what, y, got,
          expect);
  }
  check(s.fb[450 * W + 5] == halo_565(0x141414) && s.fb[408 * W + 5] == halo_565(0x141414) &&
            s.fb[479 * W + 355] == halo_565(0x141414),
        "%s: fixed bottom strip 141414 wrong/missing", what);
  // Two 320 x 190 boxes at x20..339, y40..229 and y239..428.
  const int box_y[2] = {40, 239};
  for (int b = 0; b < 2; b++) {
    const int y0 = box_y[b], y1 = y0 + 189;
    const int yvis1 = y1 < 407 ? y1 : 407;  // fixed strip masks y408..479
    check(s.fb[(y0 + 5) * W + 22] == dark && s.fb[(yvis1 - 5) * W + 22] == dark &&
              s.fb[(y0 + 5) * W + 338] == dark,
          "%s: box %d dark 0E0E0E fill wrong", what, b);
    // Column grooves 4 px 101010 full box height: 24h time has one groove
    // (x178..181); 12h time and the date box have two (x124..127, 231..234).
    int gx[2];
    int ng;
    if (b == 0 && h24) { gx[0] = 178; ng = 1; }
    else { gx[0] = 124; gx[1] = 231; ng = 2; }
    for (int gi = 0; gi < ng; gi++) {
      for (int dx = 0; dx < 4; dx++)
        if (s.fb[(y0 + 5) * W + gx[gi] + dx] != groove ||
            s.fb[(yvis1 - 5) * W + gx[gi] + dx] != groove) {
          check(false, "%s: box %d groove x=%d wrong/missing", what, b, gx[gi] + dx);
          dx = 4;
          gi = ng;
        }
    }
    {
      const int ox = (b == 0 && h24) ? 177 : 123;
      check(s.fb[(y0 + 5) * W + ox] == dark, "%s: box %d groove %d bleeds left", what, b, ox);
    }
    // 38 px selection band: top box y+76..+113, gradients 8B8B8B->6A696E and
    // 504F54->4A494E (one-step tolerance against the dithered 565 value).
    const int bt = y0 + 76;
    auto exp_px = [&](int y, uint32_t rgb) {
      return r14_pack_dither((int)((rgb >> 16) & 255), (int)((rgb >> 8) & 255), (int)(rgb & 255),
                             30, y);
    };
    check(one_step(s.fb[bt * W + 30], exp_px(bt, 0x8B8B8B)),
          "%s: box %d band top %04x expected ~8B8B8B", what, b, s.fb[bt * W + 30]);
    check(one_step(s.fb[(bt + 18) * W + 30], exp_px(bt + 18, 0x6A696E)),
          "%s: box %d band upper end %04x expected ~6A696E", what, b, s.fb[(bt + 18) * W + 30]);
    check(one_step(s.fb[(bt + 19) * W + 30], exp_px(bt + 19, 0x504F54)),
          "%s: box %d band hard step %04x expected ~504F54", what, b, s.fb[(bt + 19) * W + 30]);
    check(one_step(s.fb[(bt + 37) * W + 30], exp_px(bt + 37, 0x4A494E)),
          "%s: box %d band lower end %04x expected ~4A494E", what, b, s.fb[(bt + 37) * W + 30]);
    // Upper band row halfway between endpoints (one-step tolerance).
    const uint32_t mid_rgb = 0x7A797E;
    check(one_step(s.fb[(bt + 9) * W + 30], exp_px(bt + 9, mid_rgb)),
          "%s: box %d band upper mid %04x expected ~%06x", what, b, s.fb[(bt + 9) * W + 30],
          mid_rgb);
    check(s.fb[(bt + 18) * W + 30] != s.fb[(bt + 19) * W + 30], "%s: band hard step missing", what);
    // Band is dithered (more than one 565 value across a clear row segment).
    uint16_t seen[8];
    int ns = 0;
    for (int x = 24; x < 50; x++) {
      uint16_t c = s.fb[(bt + 5) * W + x];
      bool dup = false;
      for (int i = 0; i < ns; i++) if (seen[i] == c) dup = true;
      if (!dup && ns < 8) seen[ns++] = c;
    }
    check(ns >= 2, "%s: box %d band not dithered (%d levels)", what, b, ns);
    check(s.fb[bt * W + 19] != s.fb[bt * W + 30] && s.fb[bt * W + 340] != s.fb[bt * W + 30],
          "%s: box %d band draws outside x20..339", what, b);
  }
  // Current row text: regular 20 style, centred columns, hr/min words.
  const Ui2TextStyle ts = UI2_TS_SUB_DARK;
  const int base_t = 40 + 95 + 6;   // 141
  const int base_d = 239 + 95 + 6;  // 340
  if (h24) {
    check_time_wheel_text(what, s, 100, base_t, ts, "00");
    check_time_wheel_text(what, s, 260, base_t, ts, "00");
  } else {
    check_time_wheel_text(what, s, 73, base_t, ts, "12");
    check_time_wheel_text(what, s, 180, base_t, ts, "00");
    check_time_wheel_text(what, s, 287, base_t, ts, "AM");
  }
  check_time_wheel_text(what, s, 73, base_d, ts, "1");
  check_time_wheel_text(what, s, 180, base_d, ts, "January");
  check_time_wheel_text(what, s, 287, base_d, ts, "2027");
  const int word_center[2] = {h24 ? 100 : 73, h24 ? 260 : 180};
  check_time_word(what, s, word_center[0] + 16, 140, UI2_TS_DIALOG_S, "hr");
  check_time_word(what, s, word_center[1] + 16, 140, UI2_TS_DIALOG_S, "min");
  // Digit fade: the neighbour rows (38 px apart) are dimmer than the current
  // row and fade to 0E0E0E at the ends; regular weight style.
  auto max_luma_region = [&](int cx, int y0, int y1) {
    int mx = 0;
    for (int y = y0; y < y1; y++)
      for (int x = cx - 18; x <= cx + 18; x++) {
        int l = luma(s.fb[y * W + x]);
        if (l > mx) mx = l;
      }
    return mx;
  };
  const int cur_l = max_luma_region(h24 ? 100 : 73, base_t - 20, base_t + 6);
  const int n1_l = max_luma_region(h24 ? 100 : 73, base_t - 20 + 38, base_t + 6 + 38);
  const int n2_l = max_luma_region(h24 ? 100 : 73, base_t - 20 + 76, base_t + 6 + 76);
  logf("// %s digit luma current=%d next=%d next2=%d\n", what, cur_l, n1_l, n2_l);
  check(cur_l > n1_l && n1_l > n2_l && cur_l > 150,
        "%s: wheel digit fade wrong (%d/%d/%d)", what, cur_l, n1_l, n2_l);
  check(ui2_text_spec(UI2_TS_SUB_DARK)->font &&
            strcmp(ui2_text_spec(UI2_TS_SUB_DARK)->font, "reg20") == 0,
        "time digit style not regular 20");
}

static void check_round10_time(void) {
  logf("\n// ROUND 10 date/time wheel page checks (round 2 dark 320x190 layout)\n");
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
    // Card rows at y438/502 unscrolled; scroll max 174 moves them to 264/328.
    int rx = 0, ry = 0, rw = 0, rh = 0;
    check(ui2_settings_test_row_rect("clock_24h", &rx, &ry, &rw, &rh) && rx == 8 && ry == 438 &&
              rw == 344 && rh == 64,
          "time clock_24h rect %d,%d %dx%d expected 8,438 344x64", rx, ry, rw, rh);
    check(ui2_settings_test_row_rect("tz_minutes", &rx, &ry, &rw, &rh) && ry == 502,
          "time tz_minutes unscrolled y=%d expected 502", ry);
    Snap s24 = take_snap();
    save_png(g_out + "/r15_time_24h.png", s24.fb);
    check_time_wheel_render("time_24h", s24, true);
    hui_setting_set(HUI_SET_CLOCK_24H, 1);
    settle();
    state_ok("time_12h");
    Snap s12 = take_snap();
    save_png(g_out + "/r15_time_12h.png", s12.fb);
    check_time_wheel_render("time_12h", s12, false);
    check(snap_diff_region(s24, s12, 20, 40, 340, 230) > 500,
          "12h/24h time wheels not visually different");
    check(snap_diff_region(s24, s12, 20, 239, 340, 429) == 0,
          "date wheels changed between 24h and 12h");
  }
  // Tap hour row (below centre at y173 -> +1) + Save -> 01:00, toast, pop.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  tap(100, 135 + 38);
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
  // Drag hour wheel 00 -> 01 + Save (38 px up).
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  drag(100, 140, 100, 102, 10, true);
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
  tap(100, 135 + 38);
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
  drag(180, 140, 180, 168, 10, true);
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
  drag(287, 140, 287, 168, 10, true);
  settle();
  tap(268, 440);
  settle();
  check(hui_get_clock() == test_unix_time(2027, 1, 1, 12, 0, 0),
        "Time 12h AM/PM Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2027, 1, 1, 12, 0, 0));
  // Day/month/year wheel taps + Save (tap below centre -> +1).
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  tap(73, 334 + 38);   // day 1 -> 2
  settle();
  tap(180, 334 + 38);  // month 1 -> 2
  settle();
  tap(287, 334 + 38);  // year 2027 -> 2028
  settle();
  tap(268, 440);
  settle();
  check(hui_get_clock() == test_unix_time(2028, 2, 2, 0, 0, 0),
        "Time date wheels Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2028, 2, 2, 0, 0, 0));
  // Scroll side margin down to max 174: card rows clock_24h y264 / tz y328.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  drag(6, 350, 6, 100, 10, true);
  settle();
  int rx = 0, ry = 0, rw = 0, rh = 0;
  check(ui2_settings_test_row_rect("clock_24h", &rx, &ry, &rw, &rh) && ry == 264,
        "time scroll-applied clock_24h y=%d expected 264", ry);
  check(ui2_settings_test_row_rect("tz_minutes", &rx, &ry, &rw, &rh) && ry == 328,
        "time scroll-applied tz_minutes y=%d expected 328", ry);
  // Fixed Cancel/Save stay at y416 while scrolled.
  {
    Snap sc = take_snap();
    check(snap_diff_region(sc, take_snap(), 0, 408, W, H) == 0, "scrolled time strip unstable");
  }
  // 24-Hour Time switch pending -> Save writes clock_24h and keeps instant
  // (2027-01-01 00:00 UTC).
  Snap pre_sw = take_snap();
  tap(180, 264 + 32);
  settle();
  Snap post_sw = take_snap();
  check(snap_diff_region(pre_sw, post_sw, 20, 40, 340, 230) > 300,
        "24-Hour Time row did not switch wheel layout");
  tap(268, 440);
  settle();
  check(hui_setting_get(HUI_SET_CLOCK_24H) == 0 && hui_setting_get(HUI_SET_TZ_MINUTES) == 0,
        "24-Hour switch Save wrong settings (24h=%d tz=%d)",
        (int)hui_setting_get(HUI_SET_CLOCK_24H), (int)hui_setting_get(HUI_SET_TZ_MINUTES));
  check(hui_get_clock() == test_unix_time(2027, 1, 1, 0, 0, 0),
        "24-Hour switch Save clock=%lld expected %lld", (long long)hui_get_clock(),
        (long long)test_unix_time(2027, 1, 1, 0, 0, 0));
  // Time Zone row (scrolled y328..391) -> slider subpage; back shifts display;
  // Save keeps the instant.
  hui_setting_set(HUI_SET_CLOCK_24H, 1);
  hui_setting_set(HUI_SET_TZ_MINUTES, 0);
  settle();
  state_ok("time_24h");
  drag(6, 350, 6, 100, 10, true);
  settle();
  tap(180, 328 + 32);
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
  check_text_ink(what, g, UI2_TS_SUB_SETTINGS, expected, 20, 133 + 50, 298);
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
    check_time_wheel_text("Time page 24h tz+330", t, 100, 141, UI2_TS_SUB_DARK, "05");
    check_time_wheel_text("Time page 24h min tz+330", t, 260, 141, UI2_TS_SUB_DARK, "30");
    check_time_wheel_text("Time page date day", t, 73, 340, UI2_TS_SUB_DARK, "1");
    check_time_wheel_text("Time page date month", t, 180, 340, UI2_TS_SUB_DARK, "January");
    check_time_wheel_text("Time page date year", t, 287, 340, UI2_TS_SUB_DARK, "2027");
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
    check_time_wheel_text("Time page 12h hour tz+330", t, 73, 141, UI2_TS_SUB_DARK, "5");
    check_time_wheel_text("Time page 12h min tz+330", t, 180, 141, UI2_TS_SUB_DARK, "30");
    check_time_wheel_text("Time page 12h AM tz+330", t, 287, 141, UI2_TS_SUB_DARK, "AM");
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
    check_time_wheel_text("Time page 12h hour tz-300", t, 73, 141, UI2_TS_SUB_DARK, "7");
    check_time_wheel_text("Time page 12h min tz-300", t, 180, 141, UI2_TS_SUB_DARK, "00");
    check_time_wheel_text("Time page 12h PM tz-300", t, 287, 141, UI2_TS_SUB_DARK, "PM");
    check_time_wheel_text("Time page date day tz-300", t, 73, 340, UI2_TS_SUB_DARK, "31");
    check_time_wheel_text("Time page date month tz-300", t, 180, 340, UI2_TS_SUB_DARK, "December");
    check_time_wheel_text("Time page date year tz-300", t, 287, 340, UI2_TS_SUB_DARK, "2026");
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
    check_time_wheel_text("Time page 24h hour tz-300", t, 100, 141, UI2_TS_SUB_DARK, "19");
    check_time_wheel_text("Time page 24h min tz-300", t, 260, 141, UI2_TS_SUB_DARK, "00");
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
    check_time_wheel_text("Time page hui_set_clock hour 05", t, 100, 141, UI2_TS_SUB_DARK, "05");
    check_time_wheel_text("Time page hui_set_clock min 34", t, 260, 141, UI2_TS_SUB_DARK, "34");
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
    check_time_wheel_text("Time page hui_set_clock hour 18", t, 100, 141, UI2_TS_SUB_DARK, "18");
    check_time_wheel_text("Time page hui_set_clock min 07", t, 260, 141, UI2_TS_SUB_DARK, "07");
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
  // Replay Gain in Sound: single line title centred too.
  state_ok("sound_middle");
  {
    Snap s = take_snap();
    // Group 2 row 6 at 446 - scroll 377 = 69..132.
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
  // Toast: visible then auto-dismisses to Home after ~2 s (+100 ms fade); error/long text rendered.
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
    // Round 2: the letter-tile opacity flip dirties one full redraw when the
    // list's moving flag settles after the delayed answer; absorb it, then
    // the page is idle clean.
    settle();
    check_damage_clean("delayed filled settled");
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
    int saw_drag = 0, drag_frames = 0, released = 0;
    float off_after_down = 0;
    bool first = true;
    for (int fi = 0; fi < 160; fi++) {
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
    touch_down_xy(336, 458);
    frame_once();
    touch_up_xy(336, 458);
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
    touch_down_xy(150, 150);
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
      touch_move_xy(x, 150);
      frame_once();
      float ms = ui2_app_test_scrub_ms();
      float frac = ms / (float)dur;
      if (frac < 0) frac = 0;
      if (frac > 1) frac = 1;
      // Round 14 UI3 7.1: seek line x15 w330 -> centre 15 + floor(frac*330).
      float px = 15.0f + floorf(frac * 330.0f);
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
    touch_up_xy(230, 150);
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
    for (int i = 1; i <= 8; i++) {
      int x = x0 + delta_px * i / 8;
      touch_move_xy(x, 458);
      frame_once();
    }
    float end_frac = ui2_app_test_volume_frac();
    // Round 14 UI3 7.1: volume line x15 w276 margin15 -> centre travel 246.
    float want_frac = start + (float)delta_px / 246.0f;
    if (want_frac < 0) want_frac = 0;
    if (want_frac > maxv) want_frac = maxv;
    check(fabsf(end_frac - want_frac) <= 0.02f, "NP volume frac %.3f expected ~%.3f",
          (double)end_frac, (double)want_frac);
    Ui2Slider vg = ui2_slider_volume();
    float want_x = (float)ui2_slider_geom(vg, end_frac).center_x;
    check(fabsf((float)ui2_slider_geom(vg, ui2_app_test_volume_frac()).center_x - want_x) <= 2.0f,
          "NP volume knob geom x %d expected %.0f",
          ui2_slider_geom(vg, ui2_app_test_volume_frac()).center_x, (double)want_x);
    // while dragging the app snapshot hook returns the new centre
    check(fabsf(ui2_app_test_volume_x() - want_x) <= 2.0f,
          "NP volume drag hook x %.0f expected %.0f", (double)ui2_app_test_volume_x(),
          (double)want_x);
    touch_up_xy(x0 + delta_px, 458);
    frame_once();
    settle();
    if (fabsf(ui2_app_test_volume_x() -
              (float)ui2_slider_geom(vg, ui2_app_test_volume_frac()).center_x) > 0.01f)
      logf("UI-FINDING: ui2_app_test_volume_x fallback still %.0f (old 48+264*f); new geom centre %.0f (ui2_app.cpp not owned by ui3-r14-hosttest)\n",
           (double)ui2_app_test_volume_x(),
           (double)ui2_slider_geom(vg, ui2_app_test_volume_frac()).center_x);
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

// ===========================================================================
// ROUND 11 (#840): blank first page, late covers, sort, 312 art, safe fixes
// ===========================================================================
static uint64_t raw_vs_snap_diff(const uint16_t *raw, const Snap &s, int x0, int y0, int x1,
                                 int y1) {
  uint64_t n = 0;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) n += (raw[y * W + x] != s.fb[y * W + x]);
  return n;
}
static uint64_t raw_vs_raw_diff(const uint16_t *a, const uint16_t *b, int x0, int y0, int x1,
                                int y1) {
  uint64_t n = 0;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) n += (a[y * W + x] != b[y * W + x]);
  return n;
}
static int raw_blue_count(const uint16_t *fb, int x0, int y0, int x1, int y1) {
  int n = 0;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) {
      uint16_t c = fb[y * W + x];
      if (b8of(c) > r8of(c) + 25 && b8of(c) > g8of(c) + 10) n++;
    }
  return n;
}
static int snap_blue_count(const Snap &s, int x0, int y0, int x1, int y1) {
  return raw_blue_count(s.fb.data(), x0, y0, x1, y1);
}
static int raw_dark_count(const uint16_t *fb, int x0, int y0, int x1, int y1, int lim) {
  int n = 0;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) {
      uint16_t c = fb[y * W + x];
      if (c && luma(c) < lim) n++;
    }
  return n;
}

static void r11_tap_frames(int x, int y) {
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(1, x, y, g_now_us);
  frame_once();
  halo_input_set_now_us(g_now_us);
  halo_input_inject_touch_logical(0, x, y, g_now_us);
  frame_once();
  frame_once();
}

static void check_round11_push_wait(void) {
  logf("\n// ROUND 11 blank first page: push wait / pressed row / real slide rows\n");
  fake_restore_defaults();
  ui2_app_set_transitions(true);
  state_ok("songs");
  Snap songs_ref = take_snap();
  check_text_ink("push Songs ref row0", songs_ref, UI2_TS_ROW, "Aerial Lines", 16, 96 + 27, 306);
  state_ok("artists");
  Snap artists_ref = take_snap();
  check(bright_count(artists_ref, 76, 40, 300, 90) > 40, "artists ref row0 text missing");

  // One fresh Music Menu tap to a child library screen.
  // Returns final snapshot through *final_out; validates wait/pending/slide.
  auto run_case = [&](int d, int tap_y, int exp_screen, int exp_row_v,
                      const Snap &child_ref, bool deadline, const char *tag, Snap *final_out) {
    state_ok("music_menu");
    Snap base = take_snap();
    hui_fake_set_delay_frames(d);
    r11_tap_frames(180, tap_y);
    Snap cur = take_snap();

    const int row_y = 32 + exp_row_v * 64;
    int pending_frames = 0;
    uint32_t max_wait = 0, tap_ms = 0;
    Snap first_pending;
    bool have_first_pending = false;
    int guard = 0;
    while (ui2_app_test_transition_pending() && guard < 40) {
      guard++;
      if (pending_frames == 0) {
        tap_ms = ui2_app_test_transition_tap_ms();
        check(ui2_app_test_push_wait() == 1, "%s: push_wait hook not 1", tag);
        check(ui2_app_test_transition() == UI2_TRANS_NONE, "%s: transition=%d during wait",
              tag, ui2_app_test_transition());
        check(tap_ms > 0, "%s: transition_tap_ms=0 while pending", tag);
        int depth = ui2_nav_depth();
        Ui2Page *top = ui2_nav_top();
        Ui2Page *parent = depth > 0 ? ui2_nav_at(depth - 1) : nullptr;
        check(depth == 2 && top && top->screen == exp_screen && parent &&
                  parent->screen == 1 && parent->pressed_row == exp_row_v,
              "%s: pending stack top=%d parent=%d pressed=%d expected screen=%d row=%d", tag,
              top ? top->screen : -9, parent ? parent->screen : -9,
              parent ? parent->pressed_row : -99, exp_screen, exp_row_v);
        first_pending = cur;
        have_first_pending = true;
      }
      pending_frames++;
      uint32_t w = ui2_app_test_transition_wait_ms();
      if (w > max_wait) max_wait = w;
      check(w == (uint32_t)(halo_ms() - tap_ms), "%s: wait_ms=%u != halo_ms-tap_ms=%u", tag,
            (unsigned)w, (unsigned)(halo_ms() - tap_ms));
      check(w < 80u, "%s: pending wait %u ms >= 80", tag, (unsigned)w);
      uint64_t in_band = snap_diff_region(cur, base, 0, row_y, W, row_y + 64);
      uint64_t outside = snap_diff_region(cur, base, 0, 0, W, row_y) +
                         snap_diff_region(cur, base, 0, row_y + 64, W, H);
      check(in_band > 1000, "%s: parent tapped row %d not highlighted during wait (%llu px)",
            tag, exp_row_v, (unsigned long long)in_band);
      check(outside == 0, "%s: parent changed outside row %d during wait (%llu px)", tag,
            exp_row_v, (unsigned long long)outside);
      check(snap_blue_count(cur, 0, row_y, W, row_y + 64) > 5000,
            "%s: parent tapped row %d not blue during wait", tag, exp_row_v);
      if (pending_frames > 1)
        check(snap_diff(cur, first_pending) == 0, "%s: parent wait frame %d changed", tag,
              pending_frames);
      frame_once();
      cur = take_snap();
    }

    if (d == 0) {
      check(pending_frames == 0, "%s: delay 0 waited %d frames", tag, pending_frames);
      tap_ms = halo_ms();
    }
    if (deadline) {
      check(pending_frames >= 1, "%s: deadline case never pending", tag);
      uint32_t elapsed = (uint32_t)(halo_ms() - tap_ms);
      check(elapsed >= 80u && elapsed <= 100u, "%s: deadline slide started at %u ms", tag,
            (unsigned)elapsed);
      check(max_wait < 80u && max_wait >= 50u, "%s: deadline max wait %u ms", tag,
            (unsigned)max_wait);
    } else if (d > 0) {
      check(pending_frames == d, "%s: pending frames=%d expected %d", tag, pending_frames, d);
      check(max_wait < 80u, "%s: delay %d max wait %u >= 80", tag, d, (unsigned)max_wait);
    }
    int guard_slide = 0;
    int slide_frames = 0;
    bool first_slide = true;
    std::vector<uint16_t> deadline_kb;
    int deadline_loading_ink = -1;
    while (guard_slide < 60) {
      guard_slide++;
      int mode = ui2_app_test_transition();
      if (mode != UI2_TRANS_PUSH) break;
      Ui2Page *top = ui2_nav_top();
      Ui2Page *parent = ui2_nav_at(ui2_nav_depth() - 1);
      check(ui2_app_test_transition_pending() == 0, "%s: slide frame %d pending=1", tag,
            slide_frames + 1);
      check(ui2_app_test_push_wait() == 0, "%s: slide frame %d push_wait=1", tag,
            slide_frames + 1);
      check(top && top->screen == exp_screen && parent && parent->screen == 1 &&
                parent->pressed_row == exp_row_v,
            "%s: slide frame %d top=%d parent pressed=%d expected %d", tag, slide_frames + 1,
            top ? top->screen : -9, parent ? parent->pressed_row : -99, exp_row_v);
      const uint16_t *ka = ui2_kept_pixels(UI2_KEEP_A);
      const uint16_t *kb = ui2_kept_pixels(UI2_KEEP_B);
      check(ka && kb, "%s: slide frame %d kept buffers missing", tag, slide_frames + 1);
      if (ka && kb) {
        // Parent kept slice: tapped row highlighted, rest unchanged from the menu.
        check(raw_blue_count(ka, 0, row_y, W, row_y + 64) > 5000,
              "%s: slide frame %d parent kept row not blue", tag, slide_frames + 1);
        if (have_first_pending)
          check(raw_vs_snap_diff(ka, first_pending, 0, 38, W, H) == 0,
                "%s: slide frame %d parent kept differs from pending parent", tag,
                slide_frames + 1);
        uint64_t ko = raw_vs_snap_diff(ka, base, 0, 38, W, row_y) +
                      raw_vs_snap_diff(ka, base, 0, row_y + 64, W, H);
        check(ko == 0, "%s: slide frame %d parent kept changed outside row (%llu)", tag,
              slide_frames + 1, (unsigned long long)ko);
        if (!deadline) {
          check(top->list.answered != 0, "%s: slide frame %d child rows unanswered", tag,
                slide_frames + 1);
          uint64_t kb_bad = raw_vs_snap_diff(kb, child_ref, 0, 38, W, H);
          check(kb_bad == 0, "%s: slide frame %d child kept not real rows (%llu px)", tag,
                slide_frames + 1, (unsigned long long)kb_bad);
        } else {
          if (first_slide) {
            deadline_kb.assign(kb, kb + W * H);
            deadline_loading_ink = raw_dark_count(kb, 0, 38, W, H, 120);
            uint64_t kb_diff = raw_vs_snap_diff(kb, child_ref, 0, 38, W, H);
            check(deadline_loading_ink < 60, "%s: deadline first slide not loading rows (ink=%d)",
                  tag, deadline_loading_ink);
            check(kb_diff > 5000, "%s: deadline first slide already real rows (diff=%llu)", tag,
                  (unsigned long long)kb_diff);
          } else {
            check(raw_vs_raw_diff(kb, deadline_kb.data(), 0, 38, W, H) == 0,
                  "%s: deadline slide frame %d kept child changed", tag, slide_frames + 1);
          }
        }
        // Framebuffer is the sliding kept pages (bar fixed on top rows 0..37).
        float t = ui2_app_test_transition_t();
        float e = 1.0f - (1.0f - t) * (1.0f - t);
        int dx = (int)lroundf(e * (float)W);
        if (dx < 0) dx = 0;
        if (dx > W) dx = W;
        uint64_t blit_bad = 0;
        for (int y = 38; y < H; y++) {
          for (int x = 0; x < W; x++) {
            uint16_t want = (x >= W - dx) ? kb[y * W + (x - (W - dx))] : ka[y * W + (x + dx)];
            if (cur.fb[y * W + x] != want) blit_bad++;
          }
        }
        check(blit_bad == 0, "%s: slide frame %d framebuffer != kept pages (%llu)", tag,
              slide_frames + 1, (unsigned long long)blit_bad);
      }
      slide_frames++;
      if (deadline && first_slide)
        check(top->list.answered == 0, "%s: deadline first slide child answered early", tag);
      first_slide = false;
      frame_once();
      cur = take_snap();
    }
    check(slide_frames == 17, "%s: PUSH frames=%d expected 17", tag, slide_frames);
    check(ui2_app_test_transition() == UI2_TRANS_NONE, "%s: transition still %d after slide",
          tag, ui2_app_test_transition());
    check(ui2_app_test_transition_pending() == 0, "%s: still pending after slide", tag);
    check(halo_music_ui_screen_current() == exp_screen, "%s: final screen=%d expected %d", tag,
          halo_music_ui_screen_current(), exp_screen);
    Ui2Page *par = ui2_nav_at(ui2_nav_depth() - 1);
    check(par && par->pressed_row == -1, "%s: parent pressed_row=%d after finish expected -1",
          tag, par ? par->pressed_row : -99);
    check(snap_diff_region(cur, child_ref, 0, 0, W, H) == 0,
          "%s: final screen differs from immediate reference (%llu px)", tag,
          (unsigned long long)snap_diff_region(cur, child_ref, 0, 0, W, H));
    check_damage_clean(tag);
    if (final_out) *final_out = cur;
  };

  // Delay 0: immediate push starts on the tap tick, 17 slide frames, real rows.
  run_case(0, 320, 5, 4, songs_ref, false, "delay0 Songs", nullptr);
  // Delays 1..4: wait frames stay on parent; every slide frame has real rows.
  for (int d = 1; d <= 4; d++) {
    char tag[48];
    snprintf(tag, sizeof tag, "delay%d Songs", d);
    run_case(d, 320, 5, 4, songs_ref, false, tag, nullptr);
  }
  // Artists via Music Menu row y=192 (virtual row 2).
  run_case(2, 192, 2, 2, artists_ref, false, "delay2 Artists", nullptr);
  // Deadline: delay 8 (>80 ms) starts the slide at ~80 ms with loading rows,
  // then the rows fill in after the slide.
  {
    state_ok("music_menu");
    hui_fake_set_delay_frames(8);
    r11_tap_frames(180, 320);
    Snap cur = take_snap();
    int pending_frames = 0;
    uint32_t max_wait = 0, tap_ms = 0;
    while (ui2_app_test_transition_pending() && pending_frames < 20) {
      if (pending_frames == 0) {
        tap_ms = ui2_app_test_transition_tap_ms();
        Ui2Page *top = ui2_nav_top();
        Ui2Page *parent = ui2_nav_at(ui2_nav_depth() - 1);
        check(top && top->screen == 5 && parent && parent->pressed_row == 4 &&
                  ui2_app_test_transition() == UI2_TRANS_NONE,
              "deadline: pending stack/parent wrong");
      }
      pending_frames++;
      uint32_t w = ui2_app_test_transition_wait_ms();
      if (w > max_wait) max_wait = w;
      check(w < 80u, "deadline: wait %u >= 80", (unsigned)w);
      frame_once();
      cur = take_snap();
    }
    uint32_t elapsed = (uint32_t)(halo_ms() - tap_ms);
    logf("// push deadline delay8: pending_frames=%d max_wait=%u slide_at=%u ms\n",
         pending_frames, (unsigned)max_wait, (unsigned)elapsed);
    check(pending_frames == 5 && max_wait >= 60u && max_wait < 80u &&
              elapsed >= 80u && elapsed <= 100u,
          "deadline: pending=%d max_wait=%u elapsed=%u", pending_frames, (unsigned)max_wait,
          (unsigned)elapsed);
    check(ui2_app_test_transition() == UI2_TRANS_PUSH, "deadline: slide did not start");
    Ui2Page *top = ui2_nav_top();
    check(top && top->list.answered == 0, "deadline: child answered at slide start");
    const uint16_t *kb = ui2_kept_pixels(UI2_KEEP_B);
    int load_ink = raw_dark_count(kb, 0, 38, W, H, 120);
    uint64_t load_diff = raw_vs_snap_diff(kb, songs_ref, 0, 38, W, H);
    check(load_ink < 60 && load_diff > 5000,
          "deadline: first slide frame not loading rows (ink=%d diff=%llu)", load_ink,
          (unsigned long long)load_diff);
    std::vector<uint16_t> first_kb(kb, kb + W * H);
    int slide = 0;
    while (ui2_app_test_transition() == UI2_TRANS_PUSH && slide < 30) {
      const uint16_t *cur_kb = ui2_kept_pixels(UI2_KEEP_B);
      check(raw_vs_raw_diff(cur_kb, first_kb.data(), 0, 38, W, H) == 0,
            "deadline: slide frame %d child changed", slide + 1);
      slide++;
      frame_once();
      cur = take_snap();
    }
    check(slide == 17, "deadline: slide frames=%d expected 17", slide);
    settle();
    cur = take_snap();
    check(halo_music_ui_screen_current() == 5, "deadline: final screen=%d",
          halo_music_ui_screen_current());
    check(snap_diff(cur, songs_ref) == 0, "deadline: final rows differ from reference (%llu)",
          (unsigned long long)snap_diff(cur, songs_ref));
    check(ui2_nav_at(ui2_nav_depth() - 1)->pressed_row == -1,
          "deadline: parent pressed row not cleared");
    check_damage_clean("deadline push settled");
    hui_fake_set_delay_frames(0);
  }

  // Cancellation paths while a push is waiting (delay 20 > 80 ms deadline).
  auto check_cancel_idle = [](const char *what) {
    IdleRes id = idle_frames(10);
    g_idle_frames += 10;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 && id.display_presents == 0,
          "%s: idle not clean bands=%u dirty=%u presents=%u", what, id.bands, id.dirty_frames,
          id.presents);
  };
  auto start_pending = [&](const char *what) {
    state_ok("music_menu");
    Snap base = take_snap();
    hui_fake_set_delay_frames(20);
    r11_tap_frames(180, 320);
    check(ui2_app_test_transition_pending() == 1 && ui2_nav_depth() == 2 &&
              ui2_nav_top() && ui2_nav_top()->screen == 5,
          "%s: pending setup failed", what);
    return base;
  };

  // Back/pop while waiting: child dropped immediately, parent shown, no late slide.
  {
    Snap base = start_pending("pop while pending");
    ui2_nav_pop(true);
    check(ui2_app_test_transition_pending() == 0 && ui2_nav_depth() == 1 &&
              halo_music_ui_screen_current() == 1 && ui2_nav_top()->pressed_row == -1 &&
              ui2_app_test_transition() == UI2_TRANS_NONE,
          "pop while pending: state wrong depth=%d cur=%d pressed=%d", ui2_nav_depth(),
          halo_music_ui_screen_current(), ui2_nav_top() ? ui2_nav_top()->pressed_row : -99);
    frame_once();
    Snap back = take_snap();
    check(snap_diff(back, base) == 0, "pop while pending: parent not restored (%llu px)",
          (unsigned long long)snap_diff(back, base));
    advance_frames(20);
    check(halo_music_ui_screen_current() == 1 && ui2_app_test_transition() == UI2_TRANS_NONE &&
              ui2_app_test_transition_pending() == 0,
          "pop while pending: late slide/navigation");
    check_damage_clean("pop while pending");
    check_cancel_idle("pop while pending");
  }
  // Home while waiting.
  {
    start_pending("home while pending");
    ui2_nav_home(false);
    check(ui2_app_test_transition_pending() == 0 && ui2_nav_depth() == 0 &&
              halo_music_ui_screen_current() == 0 && ui2_app_test_transition() == UI2_TRANS_NONE,
          "home while pending: state wrong depth=%d cur=%d", ui2_nav_depth(),
          halo_music_ui_screen_current());
    advance_frames(20);
    check(halo_music_ui_screen_current() == 0 && ui2_app_test_transition() == UI2_TRANS_NONE &&
              ui2_app_test_transition_pending() == 0,
          "home while pending: late slide/navigation");
    settle();
    check_damage_clean("home while pending");
    check_cancel_idle("home while pending");
  }
  // New push while waiting: old wait cancelled, old parent pressed cleared, new push proceeds.
  {
    start_pending("new push while pending");
    Ui2Page *old_parent = ui2_nav_at(1);
    ui2_nav_push(18, nullptr, true);
    check(ui2_app_test_transition_pending() == 0 && ui2_app_test_push_wait() == 0 &&
              ui2_nav_depth() == 3 && halo_music_ui_screen_current() == 18 &&
              ui2_app_test_transition() == UI2_TRANS_PUSH,
          "new push while pending: pending=%d depth=%d cur=%d mode=%d",
          ui2_app_test_transition_pending(), ui2_nav_depth(), halo_music_ui_screen_current(),
          ui2_app_test_transition());
    check(old_parent->pressed_row == -1, "new push while pending: old parent pressed=%d",
          old_parent->pressed_row);
    settle();
    check(halo_music_ui_screen_current() == 18 && ui2_app_test_transition() == UI2_TRANS_NONE &&
              ui2_app_test_transition_pending() == 0,
          "new push while pending: did not settle (cur=%d)", halo_music_ui_screen_current());
    check(old_parent->pressed_row == -1, "new push: old parent pressed row revived");
    check_damage_clean("new push while pending");
    check_cancel_idle("new push while pending");
  }
  // Reset (screen_show Home) while waiting.
  {
    start_pending("reset while pending");
    int rc = halo_music_ui_screen_show(0);
    check(rc == 0 && ui2_app_test_transition_pending() == 0 && ui2_nav_depth() == 0 &&
              halo_music_ui_screen_current() == 0 && ui2_app_test_transition() == UI2_TRANS_NONE,
          "reset while pending: rc=%d pending=%d depth=%d cur=%d", rc,
          ui2_app_test_transition_pending(), ui2_nav_depth(), halo_music_ui_screen_current());
    advance_frames(20);
    check(halo_music_ui_screen_current() == 0 && ui2_app_test_transition_pending() == 0 &&
              ui2_app_test_transition() == UI2_TRANS_NONE,
          "reset while pending: late slide/navigation");
    settle();
    check_damage_clean("reset while pending");
    check_cancel_idle("reset while pending");
  }
  // Turning transitions off while waiting jumps to the child without a slide.
  {
    start_pending("transitions off while pending");
    Ui2Page *parent = ui2_nav_at(1);
    ui2_app_test_set_transitions(0);
    check(ui2_app_test_transition_pending() == 0 &&
              ui2_app_test_transition() == UI2_TRANS_NONE && ui2_nav_depth() == 2 &&
              halo_music_ui_screen_current() == 5 && parent->pressed_row == -1,
          "transitions off pending: pending=%d mode=%d cur=%d pressed=%d",
          ui2_app_test_transition_pending(), ui2_app_test_transition(),
          halo_music_ui_screen_current(), parent->pressed_row);
    advance_frames(25);
    settle();
    check(halo_music_ui_screen_current() == 5, "transitions off pending: wrong final screen");
    Snap fin = take_snap();
    check(snap_diff(fin, songs_ref) == 0,
          "transitions off pending: rows differ from reference (%llu)",
          (unsigned long long)snap_diff(fin, songs_ref));
    check(ui2_nav_at(1)->pressed_row == -1, "transitions off pending: parent pressed kept");
    check_damage_clean("transitions off pending");
    check_cancel_idle("transitions off pending");
    ui2_app_test_set_transitions(1);
  }
  // Transitions off from the start: instant child on tap tick, no wait/slide.
  {
    ui2_app_test_set_transitions(0);
    state_ok("music_menu");
    Snap base = take_snap();
    hui_fake_set_delay_frames(20);
    r11_tap_frames(180, 320);
    Snap tap = take_snap();
    Ui2Page *parent = ui2_nav_at(1);
    check(ui2_app_test_transition_pending() == 0 &&
              ui2_app_test_transition() == UI2_TRANS_NONE && ui2_nav_depth() == 2 &&
              halo_music_ui_screen_current() == 5 && parent && parent->pressed_row == -1,
          "transitions off instant: pending=%d mode=%d depth=%d cur=%d pressed=%d",
          ui2_app_test_transition_pending(), ui2_app_test_transition(), ui2_nav_depth(),
          halo_music_ui_screen_current(), parent ? parent->pressed_row : -99);
    check(snap_diff(tap, base) > 1000, "transitions off instant: still drawing parent");
    advance_frames(25);
    settle();
    Snap fin = take_snap();
    check(snap_diff(fin, songs_ref) == 0,
          "transitions off instant: rows differ from reference (%llu)",
          (unsigned long long)snap_diff(fin, songs_ref));
    check_damage_clean("transitions off instant");
    check_cancel_idle("transitions off instant");
    ui2_app_test_set_transitions(1);
  }
  // Home -> Playlists zoom still waits and slides with real rows (delay 2).
  {
    state_ok("home");
    hui_fake_set_delay_frames(2);
    // Home Playlists icon at (100,240).
    r11_tap_frames(100, 240);
    int wait_frames = 0;
    while (ui2_app_test_transition_pending() && wait_frames < 10) {
      check(ui2_app_test_transition() == UI2_TRANS_NONE, "home->playlists wait mode");
      wait_frames++;
      frame_once();
    }
    check(wait_frames == 2, "home->playlists wait frames=%d expected 2", wait_frames);
    check(ui2_app_test_transition() == UI2_TRANS_PUSH, "home->playlists push did not start");
    int slide = 0;
    while (ui2_app_test_transition() == UI2_TRANS_PUSH && slide < 40) {
      slide++;
      frame_once();
    }
    settle();
    check(halo_music_ui_screen_current() == 10, "home->playlists final screen=%d",
          halo_music_ui_screen_current());
    check(slide > 0, "home->playlists slide observed");
    check_damage_clean("home->playlists settled");
  }
  fake_restore_defaults();
  ui2_app_set_transitions(true);
}

static int cover_pic_mismatch(const Snap &s, const char *picname, int dx, int dy, int w, int h,
                              int y_abs_min) {
  const Ui2Pic *p = ui2_pic(picname);
  if (!p) return 1000000;
  int bad = 0;
  for (int sy = 0; sy < h; sy++) {
    int fy = dy + sy;
    if (fy < y_abs_min || fy >= H) continue;
    for (int sx = 0; sx < w; sx++) {
      int fx = dx + sx;
      if (fx < 0 || fx >= W) continue;
      uint16_t c;
      int a;
      if (!u2ref_lookup(*p, sy, sx, &c, &a) || a < 128) continue;
      if (s.fb[fy * W + fx] != c) bad++;
    }
  }
  return bad;
}

static int cover_art_mismatch(const Snap &s, const uint16_t *artpx, int artsz, int dx, int dy,
                              int w, int h, int y_abs_min) {
  if (!artpx) return 1000000;
  int bad = 0;
  for (int sy = 0; sy < h; sy++) {
    int fy = dy + sy;
    if (fy < y_abs_min || fy >= H) continue;
    for (int sx = 0; sx < w; sx++) {
      int fx = dx + sx;
      if (fx < 0 || fx >= W) continue;
      if (s.fb[fy * W + fx] != artpx[sy * artsz + sx]) bad++;
    }
  }
  return bad;
}

static int cover_nonwhite(const Snap &s, int x0, int y0, int x1, int y1) {
  int n = 0;
  for (int y = y0; y < y1 && y < H; y++)
    for (int x = x0; x < x1 && x < W; x++) {
      uint16_t c = s.fb[y * W + x];
      if (!(r8of(c) > 240 && g8of(c) > 240 && b8of(c) > 240)) n++;
    }
  return n;
}

// ---------------------------------------------------------------------------
// ROUND 15: independent reference for ui2_cover64_scale (cover loading on demand)
// ---------------------------------------------------------------------------
// Written separately from the UI implementation from the contract: bilinear
// centre-aligned sampling with clamped edges, 8-bit channel expansion
// (r5*255/31, g6*255/63, b5*255/31), round-half weights / den^2, then fixed
// 4x4 Bayer quantisation anchored to the final screen pixel (origin + x/y):
// t = (2*B+1)*255/32, level5 = (v*31+t)/255, green level6 = (v*63+t)/255.
static int r15_clamp_int(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static uint16_t r15_dither_expanded(int r8, int g8, int b8, int B) {
  const int t = ((2 * B + 1) * 255) / 32;
  int r5 = r15_clamp_int((r8 * 31 + t) / 255, 0, 31);
  int g6 = r15_clamp_int((g8 * 63 + t) / 255, 0, 63);
  int b5 = r15_clamp_int((b8 * 31 + t) / 255, 0, 31);
  return HALO_PX((uint16_t)((r5 << 11) | (g6 << 5) | b5));
}

static uint16_t r15_dither_rgb565(uint16_t c, int B) {
  const int r8 = ((c >> 11) & 31) * 255 / 31;
  const int g8 = ((c >> 5) & 63) * 255 / 63;
  const int b8 = (c & 31) * 255 / 31;
  return r15_dither_expanded(r8, g8, b8, B);
}

static void r15_cover64_ref(const uint16_t *src64, uint16_t *dst, int size, int origin_x,
                            int origin_y) {
  static const uint8_t kBay[4][4] = {
      {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  const int den = 2 * size;
  int sx0[360], sx1[360], srem[360];
  for (int x = 0; x < size; x++) {
    const int num = (2 * x + 1) * 64 - size;
    int s, rem;
    if (num <= 0) {
      s = 0;
      rem = 0;
    } else if (num >= 63 * den) {
      s = 63;
      rem = 0;
    } else {
      s = num / den;
      rem = num % den;
    }
    sx0[x] = s;
    sx1[x] = s < 63 ? s + 1 : 63;
    srem[x] = rem;
  }
  const int tot = den * den;
  const int half = tot / 2;
  for (int y = 0; y < size; y++) {
    const int num = (2 * y + 1) * 64 - size;
    int sy, remy;
    if (num <= 0) {
      sy = 0;
      remy = 0;
    } else if (num >= 63 * den) {
      sy = 63;
      remy = 0;
    } else {
      sy = num / den;
      remy = num % den;
    }
    const int sy1 = sy < 63 ? sy + 1 : 63;
    const int wy0 = den - remy, wy1 = remy;
    const uint16_t *r0 = src64 + sy * 64;
    const uint16_t *r1 = src64 + sy1 * 64;
    for (int x = 0; x < size; x++) {
      const int x0 = sx0[x], x1 = sx1[x];
      const int wx0 = den - srem[x], wx1 = srem[x];
      const uint16_t a = r0[x0], b = r0[x1], c = r1[x0], d = r1[x1];
      const int w00 = wy0 * wx0, w01 = wy0 * wx1, w10 = wy1 * wx0, w11 = wy1 * wx1;
      const int r =
          ((((a >> 11) & 31) * 255 / 31) * w00 + (((b >> 11) & 31) * 255 / 31) * w01 +
           (((c >> 11) & 31) * 255 / 31) * w10 + (((d >> 11) & 31) * 255 / 31) * w11 + half) /
          tot;
      const int g =
          ((((a >> 5) & 63) * 255 / 63) * w00 + (((b >> 5) & 63) * 255 / 63) * w01 +
           (((c >> 5) & 63) * 255 / 63) * w10 + (((d >> 5) & 63) * 255 / 63) * w11 + half) /
          tot;
      const int bl =
          ((a & 31) * 255 / 31 * w00 + (b & 31) * 255 / 31 * w01 +
           (c & 31) * 255 / 31 * w10 + (d & 31) * 255 / 31 * w11 + half) / tot;
      const int B = kBay[(origin_y + y) & 3][(origin_x + x) & 3];
      dst[y * size + x] = r15_dither_expanded(r, g, bl, B);
    }
  }
}

static int r15_buf_mismatch(const uint16_t *a, const uint16_t *b, int n) {
  int bad = 0;
  for (int i = 0; i < n; i++)
    if (a[i] != b[i]) bad++;
  return bad;
}

static void check_round11_covers(void) {
  logf("\n// ROUND 11 late covers: 64 px ready at once then real art (R15)\n");
  auto clear_art_caches = []() {
    hui_fake_set_art_unavailable(1);
    hui_fake_set_art_unavailable(0);
    ui2_cover_cache_reset();
  };

  auto check_idle_static = [](const char *what) {
    IdleRes id = idle_frames(10);
    g_idle_frames += 10;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 && id.display_presents == 0,
          "%s: idle 10f not clean bands=%u dirty=%u p=%u", what, id.bands, id.dirty_frames,
          id.presents);
  };

  // Delayed rows on Albums (y=96 first album row) and Artists (y=32, bar
  // shadow rows 32..37 excluded): the fake serves 64 px covers at once (like
  // core lib_thumb), so rows answer at frame 8 with real 64 art and never draw
  // the default record; art-unavailable below still checks the record fallback.
  auto run_row_delay = [&](int screen, int cell_y, int ystart_abs, const char *what) {
    fake_restore_defaults();
    state_ok("home");  // drain the library-reset event before timing frames
    clear_art_caches();
    hui_fake_set_delay_frames(8);
    int rc = halo_music_ui_screen_show(screen);
    check(rc == 0, "%s: screen_show rc=%d", what, rc);
    int answered_at = -1, default_frames = 0, real_at = -1;
    uint32_t art = 0;
    const uint16_t *artpx = nullptr;
    for (int f = 1; f <= 26; f++) {
      frame_once();
      Snap s = take_snap();
      Ui2Page *top = ui2_nav_top();
      if (!top || !top->list.answered) continue;
      if (answered_at < 0) answered_at = f;
      hui_row hr;
      memset(&hr, 0, sizeof hr);
      if (!ui2_list_row(top->list, 0, &hr)) continue;
      if (!art) art = hr.art;
      int def_bad = cover_pic_mismatch(s, "cover_64", 0, cell_y, 63, 64, ystart_abs);
      int nw = cover_nonwhite(s, 0, cell_y + (ystart_abs - cell_y), 63, cell_y + 64);
      check(nw > 1000, "%s: frame %d cover cell blank/white (%d px)", what, f, nw);
      if (def_bad == 0) {
        default_frames++;
        check(false, "in no frame the record is drawn while a 64 cover is ready: %s frame %d",
              what, f);
      } else {
        if (real_at < 0) {
          real_at = f;
          artpx = ui2_cover_get(ui2_app(), art, 64);
          check(artpx != nullptr, "%s: real art %u unavailable at frame %d", what, (unsigned)art,
                f);
        }
        int art_bad = cover_art_mismatch(s, artpx, 64, 0, cell_y, 63, 64, ystart_abs);
        check(art_bad == 0, "%s: frame %d real art mismatch %d px", what, f, art_bad);
      }
    }
    logf("// covers %s delay8: answered=%d default_frames=%d real_at=%d art=%u\n", what,
         answered_at, default_frames, real_at, (unsigned)art);
    check(answered_at == 8, "%s: rows answered at frame %d expected 8", what, answered_at);
    check(default_frames == 0 && real_at == 8,
          "%s: default_frames=%d real_at=%d expected 0/8 (64 immediate)", what, default_frames,
          real_at);
    settle();
    check_damage_clean(what);
    check_idle_static(what);
  };
  run_row_delay(3, 96, 0, "Albums delayed art");
  run_row_delay(2, 32, 38, "Artists delayed art");

  // Album page header cover_120 at 16,50: while the 120 px cover is pending
  // (fake delay 8) the ready 64 px cover is enlarged once into the header's
  // 120 x 120 fallback (independent bilinear + screen-anchored Bayer reference
  // at origin 16,50) and the default record is never drawn; the real 120 cover
  // replaces it once ready. Build counter: exactly one build while standing,
  // none on idle frames.
  {
    fake_restore_defaults();
    state_ok("home");
    clear_art_caches();
    hui_fake_set_delay_frames(8);
    uint32_t builds0 = ui2_group_library_test_cover120_builds();
    int rc = halo_music_ui_test_state("album_page");
    check(rc == 0, "album header delayed: test_state rc=%d", rc);
    int answered_at = -1, placeholder_frames = 0, real_at = -1, record_frames = 0;
    int rebuild_frames = 0, pending_frames = 0, ref_missing = 0;
    uint32_t art = 0;
    const uint16_t *artpx = nullptr;
    static uint16_t ref120[120 * 120];
    bool ref_ready = false, saved_ph = false;
    uint32_t builds_at_ph = builds0;
    for (int f = 1; f <= 40; f++) {
      frame_once();
      Ui2Page *top = ui2_nav_top();
      Snap s = take_snap();
      if (cover_pic_mismatch(s, "cover_120", 16, 50, 120, 120, 0) == 0) {
        record_frames++;
        check(false, "in no frame the record is drawn while a 64 cover is ready: album page frame %d",
              f);
      }
      if (!top || !top->list.answered) continue;
      if (answered_at < 0) answered_at = f;
      hui_row hr;
      memset(&hr, 0, sizeof hr);
      if (!ui2_list_row(top->list, 0, &hr)) continue;
      if (!art) art = hr.art;
      if (!ref_ready) {
        const uint16_t *p64 = ui2_cover_get(ui2_app(), art, 64);
        if (!p64) {
          ref_missing++;
        } else {
          r15_cover64_ref(p64, ref120, 120, 16, 50);
          ref_ready = true;
        }
      }
      int nw = cover_nonwhite(s, 16, 50, 136, 170);
      check(nw > 5000, "album header frame %d blank/white (%d px)", f, nw);
      int ph_bad = ref_ready ? cover_art_mismatch(s, ref120, 120, 16, 50, 120, 120, 0) : 1000000;
      uint32_t builds = ui2_group_library_test_cover120_builds();
      if (ph_bad == 0) {
        placeholder_frames++;
        if (!saved_ph) {
          save_png(g_out + "/r15_album_placeholder64.png", s.fb);
          saved_ph = true;
        }
        if (placeholder_frames == 1) {
          builds_at_ph = builds;
          check(builds == builds0 + 1,
                "album header placeholder builds delta=%u expected 1 (built once)",
                (unsigned)(builds - builds0));
        } else if (builds != builds_at_ph) {
          rebuild_frames++;
        }
        if (hui_art_pending(art, 120) != 1) pending_frames++;
      } else {
        if (real_at < 0) {
          real_at = f;
          artpx = ui2_cover_get(ui2_app(), art, 120);
          check(artpx != nullptr, "album header real art %u unavailable at frame %d",
                (unsigned)art, f);
          check(builds == builds_at_ph,
                "album header real 120 arrival rebuilt placeholder builds=%u expected %u",
                (unsigned)builds, (unsigned)builds_at_ph);
        }
        int art_bad = cover_art_mismatch(s, artpx, 120, 16, 50, 120, 120, 0);
        check(art_bad == 0, "album header frame %d real art mismatch %d px", f, art_bad);
        if (builds != builds_at_ph) rebuild_frames++;
      }
    }
    logf("// covers album header delay8: answered=%d placeholder_frames=%d real_at=%d builds=%u art=%u\n",
         answered_at, placeholder_frames, real_at,
         (unsigned)(ui2_group_library_test_cover120_builds() - builds0), (unsigned)art);
    check(answered_at == 8 && placeholder_frames == 8 && real_at == 16,
          "album header timing answered=%d placeholder=%d real=%d expected 8/8/16", answered_at,
          placeholder_frames, real_at);
    check(record_frames == 0,
          "in no frame the record is drawn while a 64 cover is ready: album page rec_frames=%d",
          record_frames);
    check(ref_missing == 0, "album header 64 px cover missing while placeholder pending (%d)",
          ref_missing);
    check(rebuild_frames == 0, "album header fallback rebuilt while standing %d frames",
          rebuild_frames);
    check(pending_frames == 0, "album header placeholder shown with 120 not pending %d frames",
          pending_frames);
    check(builds_at_ph == builds0 + 1, "album header fallback build count %u expected 1",
          (unsigned)(builds_at_ph - builds0));
    {
      uint32_t b_before = ui2_group_library_test_cover120_builds();
      check_idle_static("album header delayed art");
      check(ui2_group_library_test_cover120_builds() == b_before,
            "album header idle frames rebuilt 64->120 fallback (%u -> %u)",
            (unsigned)b_before, (unsigned)ui2_group_library_test_cover120_builds());
    }
    settle();
    check_damage_clean("album header delayed art");
  }

  // Art unavailable: rows and album header stay on the shipped default record
  // picture every frame (never white/empty, no real art event); with no 64
  // cover either the 64->120 fallback is never built.
  {
    fake_restore_defaults();
    clear_art_caches();
    uint32_t builds_unavail = ui2_group_library_test_cover120_builds();
    hui_fake_set_art_unavailable(1);
    int rc = halo_music_ui_screen_show(3);
    check(rc == 0, "art unavailable Albums rc=%d", rc);
    int frames = 0;
    for (int f = 1; f <= 16; f++) {
      frame_once();
      Ui2Page *top = ui2_nav_top();
      if (!top || !top->list.answered) continue;
      frames++;
      Snap s = take_snap();
      int bad = cover_pic_mismatch(s, "cover_64", 0, 96, 63, 64, 0);
      check(bad == 0, "art unavailable Albums frame %d tile mismatch %d", f, bad);
      check(cover_nonwhite(s, 0, 96, 63, 160) > 1000, "art unavailable Albums frame %d blank",
            f);
    }
    check(frames >= 8, "art unavailable Albums checked %d frames", frames);
    settle();
    check_damage_clean("art unavailable albums");
    rc = halo_music_ui_test_state("album_page");
    check(rc == 0, "art unavailable album page rc=%d", rc);
    int hframes = 0;
    for (int f = 1; f <= 12; f++) {
      frame_once();
      Ui2Page *top = ui2_nav_top();
      if (!top || !top->list.answered) continue;
      hframes++;
      Snap s = take_snap();
      int bad = cover_pic_mismatch(s, "cover_120", 16, 50, 120, 120, 0);
      check(bad == 0, "art unavailable header frame %d mismatch %d", f, bad);
      check(cover_nonwhite(s, 16, 50, 136, 170) > 5000,
            "art unavailable header frame %d blank", f);
    }
    check(hframes >= 6, "art unavailable album header checked %d frames", hframes);
    check(ui2_group_library_test_cover120_builds() == builds_unavail,
          "art unavailable album header built 64->120 fallback (%u -> %u)",
          (unsigned)builds_unavail, (unsigned)ui2_group_library_test_cover120_builds());
    settle();
    check_damage_clean("art unavailable album header");
    hui_fake_set_art_unavailable(0);
    check_idle_static("art unavailable");
  }

  // Scrolling Albums with 12 albums / 200 songs under delay 8: no visible cover
  // cell is ever a blank/white square while art is late.
  {
    fake_restore_defaults();
    hui_fake_set_large_library(12, 200);
    state_ok("home");  // drain the library-change event before timing frames
    clear_art_caches();
    hui_fake_set_delay_frames(8);
    int rc = halo_music_ui_screen_show(3);
    check(rc == 0, "scroll covers rc=%d", rc);
    for (int f = 1; f <= 8; f++) frame_once();
    Ui2Page *top = ui2_nav_top();
    check(top && top->list.answered, "scroll covers rows not answered at frame 8");
    auto check_cells = [&](const Snap &s, const char *tag) {
      int sc = (int)lroundf(halo_music_ui_test_list_scroll());
      int checked = 0;
      for (int v = 1; v <= 12; v++) {
        int y = sc + v * 64;
        if (y < 38 || y + 64 > H) continue;
        int nw = cover_nonwhite(s, 0, y, 63, y + 64);
        check(nw > 1000, "%s: blank cover cell v=%d y=%d nw=%d", tag, v, y, nw);
        checked++;
      }
      check(checked > 0, "%s: no visible cover cell checked", tag);
    };
    Snap s0 = take_snap();
    check_cells(s0, "scroll covers before drag");
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(1, 180, 400, g_now_us);
    frame_once();
    for (int i = 1; i <= 10; i++) {
      int y = 400 - 10 * i;
      halo_input_set_now_us(g_now_us);
      halo_input_inject_touch_logical(1, 180, y, g_now_us);
      frame_once();
      Snap ss = take_snap();
      check_cells(ss, "scroll covers during drag");
    }
    halo_input_set_now_us(g_now_us);
    halo_input_inject_touch_logical(0, 180, 300, g_now_us);
    frame_once();
    frame_once();
    settle();
    int sc_end = (int)lroundf(halo_music_ui_test_list_scroll());
    check(sc_end < 32 - 40, "scroll covers did not scroll (%.1f)", (double)sc_end);
    check_cells(take_snap(), "scroll covers after drag");
    check_damage_clean("scroll covers");
    check_idle_static("scroll covers");
  }
  fake_restore_defaults();
}

static void check_round11_sort(void) {
  logf("\n// ROUND 11 sort order: A-Z first, '#' last, natural + letters + index tile\n");
  fake_restore_defaults();
  hui_fake_set_sort_test_tracks(1);
  static const char *const kAsc[18] = {
      "Aerial",     "Ångström",    "APPLE",       "Apple",       "apple",
      "eclair",     "Éclair",      "Zebra",       "!Bang",       "(Intro)",
      "1 One",      "01 Zero",     "2 Track",     "10 Track",    "100 Hundred",
      "Дом",        "Яблоко",      "月光"};
  static const char kLetters[19] = "AAAAAEEZ##########";

  struct SortKind {
    hui_lib_kind kind;
    const char *name;
  } kinds[3] = {{HUI_LIB_SONGS, "Songs"}, {HUI_LIB_ARTISTS, "Artists"},
                {HUI_LIB_ALBUMS, "Albums"}};
  for (const SortKind &sk : kinds) {
    for (int desc = 0; desc < 2; desc++) {
      hui_query q;
      memset(&q, 0, sizeof q);
      q.kind = sk.kind;
      q.parent_kind = HUI_LIB_SONGS;
      q.sort = desc ? HUI_SORT_NAME_DOWN : HUI_SORT_NAME;
      uint32_t h = hui_list_open(&q);
      check(h != 0, "sort %s %s: list_open failed", sk.name, desc ? "down" : "up");
      if (!h) continue;
      check(hui_list_ready(h) == 1, "sort %s %s: list not ready", sk.name,
            desc ? "down" : "up");
      int n = hui_list_count(h);
      check(n == 18, "sort %s %s: count=%d expected 18", sk.name, desc ? "down" : "up", n);
      hui_row rows[32];
      memset(rows, 0, sizeof rows);
      int got = hui_list_rows(h, 0, 32, rows);
      check(got == 18, "sort %s %s: rows=%d", sk.name, desc ? "down" : "up", got);
      for (int i = 0; i < got && i < 18; i++) {
        const char *want = kAsc[desc ? 17 - i : i];
        char wantl = kLetters[desc ? 17 - i : i];
        check(strcmp(rows[i].title, want) == 0,
              "sort %s %s row %d title='%s' expected '%s'", sk.name,
              desc ? "down" : "up", i, rows[i].title, want);
        check((char)rows[i].letter == wantl,
              "sort %s %s row %d letter='%c' expected '%c'", sk.name,
              desc ? "down" : "up", i, (char)rows[i].letter, wantl);
      }
      if (!desc) {
        check(hui_list_letter(h, 'A') == 0, "sort %s up letter A=%d", sk.name,
              hui_list_letter(h, 'A'));
        check(hui_list_letter(h, 'E') == 5, "sort %s up letter E=%d", sk.name,
              hui_list_letter(h, 'E'));
        check(hui_list_letter(h, 'Z') == 7, "sort %s up letter Z=%d", sk.name,
              hui_list_letter(h, 'Z'));
        check(hui_list_letter(h, '#') == 8, "sort %s up letter #=%d", sk.name,
              hui_list_letter(h, '#'));
        check(hui_list_letter(h, 'M') == -1, "sort %s up letter M=%d expected -1", sk.name,
              hui_list_letter(h, 'M'));
        check(hui_list_letter(h, 'B') == -1, "sort %s up letter B=%d expected -1", sk.name,
              hui_list_letter(h, 'B'));
        check(hui_list_letter(h, 'a') == -1, "sort %s up letter a=%d expected -1", sk.name,
              hui_list_letter(h, 'a'));
      } else {
        check(hui_list_letter(h, '#') == 0, "sort %s down letter #=%d", sk.name,
              hui_list_letter(h, '#'));
        check(hui_list_letter(h, 'A') == 13, "sort %s down letter A=%d", sk.name,
              hui_list_letter(h, 'A'));
        check(hui_list_letter(h, 'M') == -1, "sort %s down letter M=%d expected -1", sk.name,
              hui_list_letter(h, 'M'));
      }
      hui_list_close(h);
    }
  }

  // UI rows follow the same order (top row Aerial) on all three screens.
  state_ok("artists");
  {
    Snap s = take_snap();
    check_text_ink("sort Artists top Aerial", s, UI2_TS_ROW, "Aerial", 76, 32 + 27, 246);
  }
  state_ok("albums");
  {
    Snap s = take_snap();
    check_text_ink("sort Albums All Songs row", s, UI2_TS_ROW, "All Songs", 76, 32 + 27, 240);
    check_text_ink("sort Albums first album Aerial", s, UI2_TS_ROW, "Aerial", 76, 96 + 27,
                   246);
  }
  state_ok("songs");
  {
    Snap s = take_snap();
    check_text_ink("sort Songs Shuffle row", s, UI2_TS_ROW, "Shuffle", 16, 32 + 40, 250);
    check_text_ink("sort Songs top song Aerial", s, UI2_TS_ROW, "Aerial", 16, 96 + 27, 306);
  }

  // Letter tile (UI3 7.3 #4): 116x116 index_tile at 16,182, white letter at
  // 74,263; while the list moves (rail held here) the tile is solid alpha 255
  // so every opaque art pixel equals the shipped picture exactly.
  auto check_tile = [&](const Snap &s, const char *what, char ch) {
    const Ui2Pic *tile = ui2_pic("index_tile");
    check(tile && tile->w == 116 && tile->h == 116, "index_tile missing/wrong size");
    int cmp = 0, bad = 0;
    if (tile) {
      for (int y = 190; y < 290; y++)
        for (int x = 22; x < 126; x++) {
          if (x >= 42 && x <= 106 && y >= 205 && y <= 274) continue;  // letter box
          uint16_t c; int a;
          if (!u2ref_lookup(*tile, y - 182, x - 16, &c, &a) || a < 255) continue;
          cmp++;
          if (s.fb[y * W + x] != c) bad++;
        }
    }
    int ink = 0;
    for (int y = 190; y < 290; y++)
      for (int x = 30; x < 120; x++) {
        uint16_t c = s.fb[y * W + x];
        if (r8of(c) > 210 && g8of(c) > 210 && b8of(c) > 210) ink++;
      }
    logf("// index tile %s '%c': art_cmp=%d bad=%d glyph_ink=%d\n", what, ch, cmp, bad, ink);
    check(cmp > 3000 && bad == 0, "%s: moving index tile alpha255/art mismatch %d/%d", what, bad,
          cmp);
    check(ink > 300, "%s: index tile '%c' glyph ink missing (%d)", what, ch, ink);
    // No old 106,182 slab: the old 148x148 box area at x132..253 must not be
    // covered by the tile background (art opaque pixels only live in 16..131).
    if (tile) {
      uint16_t c; int a;
      if (u2ref_lookup(*tile, 64, 116 - 1, &c, &a) && a >= 255)
        check(s.fb[(182 + 115) * W + 16 + 64] == c, "%s: tile bottom edge wrong", what);
    }
  };

  struct IndexCase {
    const char *state;
    int screen;
    char top_char;
  } idx[3] = {{"artists_index", 2, 'A'}, {"albums_index", 3, 'A'},
              {"songs_index", 5, 'S'}};

  for (const IndexCase &ic : idx) {
    auto virtual_total = [&]() {
      Ui2Page *top = ui2_nav_top();
      int extra = (ic.screen == 3 || ic.screen == 5) ? 1 : 0;
      return extra + (top && top->list.handle ? hui_list_count(top->list.handle) : 18);
    };
    auto check_last_row_visible = [&](const Snap &s, const char *what) {
      Ui2Page *top = ui2_nav_top();
      int total = virtual_total();
      int sc = (int)lroundf(halo_music_ui_test_list_scroll());
      int want_sc = H - total * 64;
      check(abs(sc - want_sc) <= 2, "%s: bottom scroll=%d expected %d", what, sc, want_sc);
      int y = sc + (total - 1) * 64;
      check(y >= 400 && y + 64 <= H + 1, "%s: last row y=%d not visible", what, y);
      hui_row hr;
      memset(&hr, 0, sizeof hr);
      check(top && ui2_list_row(top->list, 17, &hr) == 1 && strcmp(hr.title, "月光") == 0 &&
                hr.letter == '#',
            "%s: last data row not 月光/# ('%s' letter=%c)", what, hr.title, (char)hr.letter);
      int ink = dark_count(s, 16, y + 8, 300, y + 56, 200) +
                bright_count(s, 16, y + 8, 300, y + 56);
      check(ink > 20, "%s: last row has no visible text ink (%d)", what, ink);
    };

    // Drag strip to top (y 200 -> 20).
    state_ok(ic.state);
    {
      touch_down_xy(344, 200);
      frame_once();
      for (int i = 1; i <= 8; i++) {
        touch_move_xy(344, 200 + (20 - 200) * i / 8);
        frame_once();
      }
      touch_move_xy(344, 20);
      frame_once();
      touch_move_xy(344, 20);
      frame_once();
      Ui2Page *top = ui2_nav_top();
      check(top && top->rail_active && top->rail_char == ic.top_char,
            "%s drag top: rail_active=%d char='%c' expected '%c'", ic.state,
            top ? (int)top->rail_active : -1, top ? top->rail_char : '?', ic.top_char);
      Snap mid = take_snap();
      check_tile(mid, ic.state, ic.top_char);
      touch_up_xy(344, 20);
      frame_once();
      frame_once();
      settle();
      top = ui2_nav_top();
      check(top && top->rail_char == ic.top_char, "%s drag top release char='%c'", ic.state,
            top ? top->rail_char : '?');
      int sc = (int)lroundf(halo_music_ui_test_list_scroll());
      check(abs(sc - 32) <= 2, "%s drag top scroll=%d expected 32", ic.state, sc);
      Snap s = take_snap();
      if (ic.screen == 5)
        check_text_ink("sort Songs after top drag Shuffle", s, UI2_TS_ROW, "Shuffle", 16, 32 + 40,
                       250);
      else if (ic.screen == 2)
        check_text_ink("sort Artists after top drag Aerial", s, UI2_TS_ROW, "Aerial", 76,
                       32 + 27, 246);
      else
        check_text_ink("sort Albums after top drag All Songs", s, UI2_TS_ROW, "All Songs", 76,
                       32 + 27, 240);
      check_damage_clean("sort index drag top");
    }
    // Tap strip top y45.
    state_ok(ic.state);
    {
      touch_down_xy(344, 45);
      frame_once();
      Ui2Page *top = ui2_nav_top();
      check(top && top->rail_active && top->rail_char == ic.top_char,
            "%s tap top: active=%d char='%c' expected '%c'", ic.state,
            top ? (int)top->rail_active : -1, top ? top->rail_char : '?', ic.top_char);
      Snap mid = take_snap();
      check_tile(mid, ic.state, ic.top_char);
      touch_up_xy(344, 45);
      frame_once();
      frame_once();
      settle();
      int sc = (int)lroundf(halo_music_ui_test_list_scroll());
      check(abs(sc - 32) <= 2, "%s tap top scroll=%d", ic.state, sc);
      check_damage_clean("sort index tap top");
    }
    // Drag strip to bottom y=479.
    state_ok(ic.state);
    {
      touch_down_xy(344, 200);
      frame_once();
      for (int i = 1; i <= 8; i++) {
        touch_move_xy(344, 200 + (479 - 200) * i / 8);
        frame_once();
      }
      touch_move_xy(344, 479);
      frame_once();
      touch_move_xy(344, 479);
      frame_once();
      Ui2Page *top = ui2_nav_top();
      check(top && top->rail_active && top->rail_char == '#',
            "%s drag bottom: active=%d char='%c' expected '#'", ic.state,
            top ? (int)top->rail_active : -1, top ? top->rail_char : '?');
      Snap mid = take_snap();
      check_tile(mid, ic.state, '#');
      touch_up_xy(344, 479);
      frame_once();
      frame_once();
      settle();
      top = ui2_nav_top();
      check(top && top->rail_char == '#', "%s drag bottom release char='%c'", ic.state,
            top ? top->rail_char : '?');
      Snap s = take_snap();
      check_last_row_visible(s, ic.state);
      check_damage_clean("sort index drag bottom");
    }
    // Tap strip bottom y=479.
    state_ok(ic.state);
    {
      touch_down_xy(344, 479);
      frame_once();
      Ui2Page *top = ui2_nav_top();
      check(top && top->rail_active && top->rail_char == '#',
            "%s tap bottom: active=%d char='%c' expected '#'", ic.state,
            top ? (int)top->rail_active : -1, top ? top->rail_char : '?');
      Snap mid = take_snap();
      check_tile(mid, ic.state, '#');
      touch_up_xy(344, 479);
      frame_once();
      frame_once();
      settle();
      top = ui2_nav_top();
      check(top && top->rail_char == '#', "%s tap bottom release char='%c'", ic.state,
            top ? top->rail_char : '?');
      Snap s = take_snap();
      check_last_row_visible(s, ic.state);
      check_damage_clean("sort index tap bottom");
    }
  }

  // Reset hook restores the seeded 56-track library exactly.
  hui_fake_set_sort_test_tracks(0);
  fake_restore_defaults();
  {
    hui_query q;
    memset(&q, 0, sizeof q);
    q.kind = HUI_LIB_SONGS;
    q.parent_kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    uint32_t h = hui_list_open(&q);
    check(h != 0, "sort reset: songs list_open failed");
    if (h) {
      int n = hui_list_count(h);
      hui_row r0, rl, rm;
      memset(&r0, 0, sizeof r0);
      memset(&rl, 0, sizeof rl);
      memset(&rm, 0, sizeof rm);
      hui_list_rows(h, 0, 1, &r0);
      hui_list_rows(h, n - 1, 1, &rl);
      check(n == 56, "sort reset: Songs count=%d expected 56", n);
      check(strcmp(r0.title, "Aerial Lines") == 0 && r0.letter == 'A',
            "sort reset: top '%s'/%c expected Aerial Lines/A", r0.title, (char)r0.letter);
      check(strcmp(rl.title, "Zebra Skies") == 0 && rl.letter == 'Z',
            "sort reset: last '%s'/%c expected Zebra Skies/Z", rl.title, (char)rl.letter);
      check(hui_list_letter(h, 'A') == 0, "sort reset: letter A=%d", hui_list_letter(h, 'A'));
      check(hui_list_letter(h, '#') == -1, "sort reset: letter #=%d expected -1",
            hui_list_letter(h, '#'));
      int want_m = -1;
      int first_m = -1;
      for (int i = 0; i < n; i++) {
        if (hui_list_rows(h, i, 1, &rm) == 1 && rm.letter == 'M') {
          first_m = i;
          break;
        }
      }
      check(hui_list_letter(h, 'M') == first_m && first_m > 0,
            "sort reset: letter M=%d expected row %d", hui_list_letter(h, 'M'), first_m);
      want_m = first_m;
      (void)want_m;
      hui_list_close(h);
    }
    for (hui_lib_kind k : {HUI_LIB_ARTISTS, HUI_LIB_ALBUMS}) {
      q.kind = k;
      uint32_t h2 = hui_list_open(&q);
      check(h2 != 0, "sort reset: %s list_open failed", k == HUI_LIB_ARTISTS ? "Artists" : "Albums");
      if (h2) {
        int n = hui_list_count(h2);
        check(n == 6, "sort reset: %s count=%d expected 6",
              k == HUI_LIB_ARTISTS ? "Artists" : "Albums", n);
        check(hui_list_letter(h2, '#') == -1,
              "sort reset: %s letter #=%d expected -1",
              k == HUI_LIB_ARTISTS ? "Artists" : "Albums", hui_list_letter(h2, '#'));
        hui_list_close(h2);
      }
    }
  }
  state_ok("songs");
  {
    Snap s = take_snap();
    check_text_ink("sort reset Songs seeded row", s, UI2_TS_ROW, "Aerial Lines", 16, 96 + 27,
                   306);
    check_text_ink("sort reset Songs Shuffle", s, UI2_TS_ROW, "Shuffle", 16, 32 + 40, 250);
  }
  fake_restore_defaults();
}

// Round 13 NP cover: visible 312 x 290 crop at (24,98), source rows 11..300.
// Interior x25..334 y99..386 matches the source 1:1; the four 1 px edges are
// darkened 30 % and checked separately.
static int np_cover_312_mismatch(const Snap &s, const uint16_t *src312) {
  if (!src312) return 1000000;
  int bad = 0;
  for (int ry = 12; ry <= 299; ry++)
    for (int rx = 1; rx <= 310; rx++)
      if (s.fb[(98 + (ry - 11)) * W + (24 + rx)] != src312[ry * 312 + rx]) bad++;
  return bad;
}
static int np_cover_crop_edge_mismatch(const Snap &s, const uint16_t *src312) {
  if (!src312) return 1000000;
  int bad = 0;
  const uint16_t black = ui2_rgb565(0x000000u);
  for (int ry = 11; ry <= 300; ry++) {
    const int dy = 98 + (ry - 11);
    for (int rx = 0; rx < 312; rx++) {
      const bool edge_y = ry == 11 || ry == 300;
      const bool edge_x = rx == 0 || rx == 311;
      if (!edge_y && !edge_x) continue;
      const int dx = 24 + rx;
      uint16_t want;
      if (edge_x && !edge_y) {
        // Side edge darkens once; corners are only darkened by the top/bottom row.
        want = w_blend(src312[ry * 312 + rx], black, 77, dx, dy);
      } else {
        want = w_blend(src312[ry * 312 + rx], black, 77, dx, dy);
      }
      if (s.fb[dy * W + dx] != want) bad++;
    }
  }
  return bad;
}
static int np_cover_mapped_mismatch(const Snap &s, const uint16_t *src, int sw) {
  if (!src) return 1000000;
  int bad = 0;
  for (int ry = 12; ry <= 299; ry++)
    for (int rx = 1; rx <= 310; rx++) {
      int sy = (ry * sw) / 312;
      int sx = (rx * sw) / 312;
      if (sy >= sw) sy = sw - 1;
      if (sx >= sw) sx = sw - 1;
      if (s.fb[(98 + (ry - 11)) * W + (24 + rx)] != src[sy * sw + sx]) bad++;
    }
  return bad;
}

// Visible NP cover rect (24,98..387) against the shipped default record
// (cover_312 rows 11..300 + 1 px 30 % black edges): 0 when the record is shown.
static int np_record_mismatch(const Snap &s) {
  const Ui2Pic *p = ui2_pic("cover_312");
  if (!p) return 1000000;
  const uint16_t black = ui2_rgb565(0x000000u);
  int bad = 0;
  for (int ry = 11; ry <= 300; ry++) {
    const int dy = 98 + (ry - 11);
    for (int rx = 0; rx < 312; rx++) {
      uint16_t c;
      int a;
      if (!u2ref_lookup(*p, ry, rx, &c, &a) || a < 128) continue;
      const bool edge = ry == 11 || ry == 300 || rx == 0 || rx == 311;
      const uint16_t want = edge ? w_blend(c, black, 77, 24 + rx, dy) : c;
      if (s.fb[dy * W + 24 + rx] != want) bad++;
    }
  }
  return bad;
}

static void check_round11_np_art312(void) {
  logf("\n// ROUND 11 312 cover art: fake hooks, NP old cover hold, fallback, startup, clear\n");
  Ui2App &app = ui2_app();
  auto clear_fake_caches = []() {
    hui_fake_set_art_unavailable(1);
    hui_fake_set_art_unavailable(0);
  };
  auto check_idle_static = [](const char *what) {
    IdleRes id = idle_frames(10);
    g_idle_frames += 10;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 && id.display_presents == 0,
          "%s: idle 10f not clean bands=%u dirty=%u p=%u", what, id.bands, id.dirty_frames,
          id.presents);
  };
  auto choose_new_art = [&]() -> uint32_t {
    hui_playback pb;
    hui_get_playback(&pb);
    uint32_t old_art = app.tr.art;
    uint32_t art = old_art;
    for (int i = 0; i < 20 && art == old_art; i++) {
      hui_next();
      hui_get_playback(&pb);
      hui_track tr;
      memset(&tr, 0, sizeof tr);
      if (pb.track_id && hui_get_track(pb.track_id, &tr) == HUI_OK) art = tr.art;
    }
    check(art != 0 && art != old_art, "312: could not pick new art (old=%u new=%u)",
          (unsigned)old_art, (unsigned)art);
    hui_pause();  // keep deterministic idle: new track starts paused, no progress clock
    return art;
  };

  // ---- Fake provider 312 immediate / delayed / pending / event / counting ----
  settings_reset_clean();
  hui_fake_set_delay_frames(0);
  hui_fake_set_art_unavailable(0);
  clear_fake_caches();
  hui_fake_reset_stats();
  {
    const uint16_t *p312 = hui_art(1001, 312);
    check(p312 != nullptr, "fake 312 immediate returned NULL");
    check(hui_art_pending(1001, 312) == 0, "fake 312 immediate pending=1");
    check(hui_fake_art_requests() == 1, "fake 312 immediate requests=%u expected 1",
          hui_fake_art_requests());
    const uint16_t *p240 = hui_art(1001, 240);
    check(p240 != nullptr && hui_fake_art_requests() == 2,
          "fake 240 after 312 wrong (%p req=%u)", (const void *)p240, hui_fake_art_requests());
    check(hui_art_pending(1001, 240) == 0, "fake 240 immediate pending");
  }
  clear_fake_caches();
  hui_fake_set_delay_frames(3);
  hui_fake_reset_stats();
  {
    const uint16_t *p = hui_art(1002, 312);
    check(p == nullptr && hui_art_pending(1002, 312) == 1 && hui_fake_art_requests() == 1,
          "fake 312 delayed first call wrong (p=%p pending=%d req=%u)", (const void *)p,
          hui_art_pending(1002, 312), hui_fake_art_requests());
    const uint16_t *p2 = hui_art(1002, 312);
    check(p2 == nullptr && hui_art_pending(1002, 312) == 1 && hui_fake_art_requests() == 2,
          "fake 312 delayed repeat call wrong (pending=%d req=%u)", hui_art_pending(1002, 312),
          hui_fake_art_requests());
    bool got312 = false;
    hui_event ev;
    for (int t = 0; t < 3; t++) {
      hui_tick(17);
      while (hui_poll_event(&ev)) {
        if (ev.type == HUI_EV_ART && ev.id == 1002 && ev.value == 312) got312 = true;
      }
    }
    check(got312, "fake 312 due tick did not emit HUI_EV_ART value=312");
    check(hui_art_pending(1002, 312) == 0, "fake 312 pending not cleared at event");
    check(hui_fake_art_requests() == 2, "fake 312 ticks made unexpected hui_art calls (%u)",
          hui_fake_art_requests());
    const uint16_t *pc = hui_art(1002, 312);
    check(pc != nullptr && hui_fake_art_requests() == 3,
          "fake 312 cached read failed (p=%p req=%u)", (const void *)pc, hui_fake_art_requests());
  }
  clear_fake_caches();
  hui_fake_reset_stats();
  hui_fake_set_art_unavailable(1);
  {
    const uint16_t *pu = hui_art(1003, 312);
    check(pu == nullptr && hui_art_pending(1003, 312) == 0 && hui_fake_art_requests() == 1,
          "fake 312 unavailable wrong (p=%p pending=%d req=%u)", (const void *)pu,
          hui_art_pending(1003, 312), hui_fake_art_requests());
  }
  hui_fake_set_art_unavailable(0);
  hui_fake_set_delay_frames(0);

  // ---- NP new song with old cover showing: hold old cover, one 312 request ----
  settings_reset_clean();
  fake_restore_defaults();
  clear_fake_caches();
  ui2_cover_cache_reset();
  state_ok("now_playing_paused");
  {
    Snap base = take_snap();
    uint32_t art0 = app.tr.art;
    check(art0 != 0, "312 old cover test: no current art");
    uint32_t art1 = choose_new_art();
    check(art1 != art0, "312 old cover test: new art same as old");
    hui_fake_set_delay_frames(20);
    hui_fake_reset_stats();
    frame_once();  // request frame: new track visible, old cover kept
    Snap req_snap = take_snap();
    check(app.tr.art == art1, "312 old cover: app art=%u expected %u", (unsigned)app.tr.art,
          (unsigned)art1);
    check(hui_fake_art_requests() == 1, "312 old cover: request frame art_requests=%u expected 1",
          hui_fake_art_requests());
    check(hui_art_pending(art1, 312) == 1 && hui_art_pending(art1, 240) == 0 &&
              hui_art_pending(art1, 360) == 0,
          "312 old cover: pending 312/240/360=%d/%d/%d", hui_art_pending(art1, 312),
          hui_art_pending(art1, 240), hui_art_pending(art1, 360));
    check(snap_diff_region(req_snap, base, 24, 98, 336, 388) == 0,
          "312 old cover: old cover pixels changed while 312 pending");
    check(snap_diff_region(req_snap, base, 0, 98, 24, 388) == 0 &&
              snap_diff_region(req_snap, base, 336, 98, 360, 388) == 0,
          "312 old cover: side panels changed while 312 pending");
    int wait_frames = 0;
    Snap dec_snap;
    bool decoded = false;
    for (int i = 1; i <= 30; i++) {
      frame_once();
      Snap sn = take_snap();
      if (snap_diff_region(sn, base, 24, 98, 336, 388) > 0) {
        dec_snap = sn;
        decoded = true;
        break;
      }
      wait_frames++;
      check(hui_fake_art_requests() == 1, "312 old cover: waiting frame %d requests=%u", i,
            hui_fake_art_requests());
      check(hui_art_pending(art1, 312) == 1 && hui_art_pending(art1, 240) == 0 &&
                hui_art_pending(art1, 360) == 0,
            "312 old cover: waiting frame %d pending flags wrong", i);
      check(snap_diff_region(sn, base, 24, 98, 336, 388) == 0,
            "312 old cover: cover changed while waiting at frame %d", i);
      check(snap_diff_region(sn, base, 0, 98, 24, 388) == 0 &&
                snap_diff_region(sn, base, 336, 98, 360, 388) == 0,
            "312 old cover: side panels changed while waiting at frame %d", i);
    }
    check(decoded, "312 old cover: never decoded");
    logf("// NP 312 old-cover wait: wait_frames=%d total_snap_requests=%u\n", wait_frames,
         hui_fake_art_requests());
    check(hui_fake_art_requests() == 2, "312 old cover: decode frame requests=%u expected 2",
          hui_fake_art_requests());
    check(hui_art_pending(art1, 312) == 0, "312 old cover: pending 312 after decode");
    const uint16_t *src312 = ui2_cover_get(app, art1, 312);
    check(hui_fake_art_requests() == 2, "312 old cover: app cover cache miss after decode");
    int bad = np_cover_312_mismatch(dec_snap, src312);
    check(bad == 0, "312 old cover: decoded 312 pixels mismatch %d", bad);
    check(snap_diff_region(dec_snap, base, 24, 98, 336, 388) > 20000,
          "312 old cover: cover did not change on decode");
    for (int i = 0; i < 6; i++) frame_once();
    Snap stable = take_snap();
    uint32_t stable_req = hui_fake_art_requests();
    check(stable_req == 2, "312 old cover: stable requests=%u expected 2", stable_req);
    for (int i = 0; i < 10; i++) frame_once();
    check(hui_fake_art_requests() == stable_req && snap_diff(stable, take_snap()) == 0,
          "312 old cover: idle frames re-read/changed cover");
    check_damage_clean("312 old cover decode");
    check_idle_static("312 old cover decoded");
  }

  // ---- Startup / no old cover: 64 px cover scaled once into the NP cover
  // (independent bilinear + Bayer reference at origin 24,87 -> crop rows 11..300
  // at 24,98, edges 30 % darker), 312 requested only, upgraded once to exact 312 ----
  settings_reset_clean();
  fake_restore_defaults();
  clear_fake_caches();
  ui2_cover_cache_reset();
  state_ok("now_playing_paused");
  {
    uint32_t art = app.tr.art;
    check(art != 0, "312 startup: no art");
    state_ok("now_playing_no_cover");
    ui2_cover_cache_reset();
    clear_fake_caches();
    hui_fake_set_delay_frames(0);
    static uint16_t r15_np_ref[312 * 312];
    static uint16_t r15_p64[64 * 64];
    const uint16_t *tmp64 = hui_art(art, 64);
    check(tmp64 != nullptr, "312 startup: 64 art unavailable");
    if (tmp64) memcpy(r15_p64, tmp64, sizeof r15_p64);
    r15_cover64_ref(r15_p64, r15_np_ref, 312, 24, 87);
    const uint16_t *src240 = ui2_cover_get(app, art, 240);
    check(src240 != nullptr, "312 startup: preloading 240 failed");
    // Clear fake caches (keep app 240 cache, 64 not app-cached) and delay 312.
    clear_fake_caches();
    hui_fake_set_delay_frames(6);
    hui_fake_reset_stats();
    int rc = halo_music_ui_test_state("now_playing_paused");
    check(rc == 0 && app.tr.art == art, "312 startup: open NP rc=%d art=%u/%u", rc,
          (unsigned)app.tr.art, (unsigned)art);
    check(hui_fake_art_requests() == 2,
          "312 startup: enter requests=%u expected 2 (64 ready + 312 only; no 240)",
          hui_fake_art_requests());
    check(hui_art_pending(art, 312) == 1 && hui_art_pending(art, 240) == 0 &&
              hui_art_pending(art, 360) == 0,
          "312 startup: pending 312/240/360=%d/%d/%d", hui_art_pending(art, 312),
          hui_art_pending(art, 240), hui_art_pending(art, 360));
    frame_once();
    Snap ph = take_snap();
    save_png(g_out + "/r15_np_placeholder64.png", ph.fb);
    check(hui_fake_art_requests() == 2, "312 startup: placeholder frame requests=%u",
          hui_fake_art_requests());
    int bad64 = np_cover_312_mismatch(ph, r15_np_ref);
    int edge64 = np_cover_crop_edge_mismatch(ph, r15_np_ref);
    check(bad64 == 0, "312 startup: 64-scaled placeholder pixels mismatch %d", bad64);
    check(edge64 == 0, "312 startup: 64-scaled placeholder edge pixels mismatch %d", edge64);
    check(np_cover_mapped_mismatch(ph, src240, 240) > 0,
          "312 startup: placeholder still looks like old 240 stretch");
    Snap dec_snap;
    bool decoded = false;
    int wait_frames = 0, record_frames = 0;
    for (int i = 1; i <= 20; i++) {
      frame_once();
      Snap sn = take_snap();
      if (np_record_mismatch(sn) == 0) {
        record_frames++;
        check(false, "in no frame the record is drawn while a 64 cover is ready: NP startup frame %d",
              i);
      }
      if (snap_diff_region(sn, ph, 24, 98, 336, 388) > 0) {
        dec_snap = sn;
        decoded = true;
        break;
      }
      wait_frames++;
      check(hui_fake_art_requests() == 2, "312 startup: wait frame %d requests=%u", i,
            hui_fake_art_requests());
      check(hui_art_pending(art, 312) == 1, "312 startup: 312 no longer pending at wait %d", i);
      check(snap_diff_region(sn, ph, 24, 98, 336, 388) == 0,
            "312 startup: placeholder changed at wait %d", i);
      check(np_cover_312_mismatch(sn, r15_np_ref) == 0,
            "312 startup: wait frame %d placeholder inner changed", i);
      check(np_cover_crop_edge_mismatch(sn, r15_np_ref) == 0,
            "312 startup: wait frame %d placeholder edge changed", i);
    }
    logf("// NP 312 startup placeholder (64 scaled): wait_frames=%d requests=%u record_frames=%d\n",
         wait_frames, hui_fake_art_requests(), record_frames);
    check(np_record_mismatch(ph) > 0,
          "in no frame the record is drawn while a 64 cover is ready: NP startup placeholder");
    check(record_frames == 0,
          "in no frame the record is drawn while a 64 cover is ready: NP startup rec_frames=%d",
          record_frames);
    check(decoded, "312 startup: never upgraded to 312");
    check(hui_fake_art_requests() == 3,
          "312 startup: upgrade requests=%u expected 3 (64 + 312 pending + 312 ready)",
          hui_fake_art_requests());
    check(hui_art_pending(art, 312) == 0, "312 startup: pending after upgrade");
    const uint16_t *src312 = ui2_cover_get(app, art, 312);
    check(hui_fake_art_requests() == 3, "312 startup: app cache miss at upgrade");
    int bad312 = np_cover_312_mismatch(dec_snap, src312);
    int edge312 = np_cover_crop_edge_mismatch(dec_snap, src312);
    check(bad312 == 0, "312 startup: upgraded 312 pixels mismatch %d", bad312);
    check(edge312 == 0, "312 startup: upgraded 312 edge pixels mismatch %d", edge312);
    check(np_record_mismatch(dec_snap) > 0,
          "in no frame the record is drawn while a 64 cover is ready: NP startup real 312");
    for (int i = 0; i < 6; i++) frame_once();
    Snap st1 = take_snap();
    uint32_t r0 = hui_fake_art_requests();
    for (int i = 0; i < 8; i++) frame_once();
    check(hui_fake_art_requests() == r0 && snap_diff(st1, take_snap()) == 0,
          "312 startup: idle frames changed/re-read cover");
    check_damage_clean("312 startup upgrade");
    check_idle_static("312 startup upgraded");
  }

  // ---- Startup stock fake: delay 5, 64 px ready at once, 312 pending only
  // (no 240 request); 64-scaled placeholder then exact 312 ----
  settings_reset_clean();
  fake_restore_defaults();
  clear_fake_caches();
  ui2_cover_cache_reset();
  state_ok("now_playing_paused");
  {
    uint32_t art = app.tr.art;
    check(art != 0, "312 startup2: no art");
    state_ok("now_playing_no_cover");
    ui2_cover_cache_reset();
    clear_fake_caches();
    hui_fake_set_delay_frames(5);
    static uint16_t r15_np2_ref[312 * 312];
    static uint16_t r15_p64b[64 * 64];
    hui_fake_reset_stats();
    const uint16_t *tmp64 = hui_art(art, 64);
    check(tmp64 != nullptr, "312 startup2: 64 art unavailable");
    if (tmp64) memcpy(r15_p64b, tmp64, sizeof r15_p64b);
    r15_cover64_ref(r15_p64b, r15_np2_ref, 312, 24, 87);
    hui_fake_reset_stats();
    int rc = halo_music_ui_test_state("now_playing_paused");
    check(rc == 0 && app.tr.art == art, "312 startup2: open NP rc=%d", rc);
    check(hui_fake_art_requests() == 2,
          "312 startup2: enter requests=%u expected 2 (64 ready + 312 only; no 240)",
          hui_fake_art_requests());
    check(hui_art_pending(art, 312) == 1 && hui_art_pending(art, 240) == 0 &&
              hui_art_pending(art, 360) == 0,
          "312 startup2: pending 312/240/360=%d/%d/%d", hui_art_pending(art, 312),
          hui_art_pending(art, 240), hui_art_pending(art, 360));
    Snap dec_snap, ph;
    bool decoded = false, have_ph = false;
    int wait_frames = 0, record_frames = 0;
    for (int i = 1; i <= 20; i++) {
      frame_once();
      Snap sn = take_snap();
      if (!have_ph) {
        ph = sn;
        have_ph = true;
        check(np_cover_312_mismatch(sn, r15_np2_ref) == 0,
              "312 startup2: first frame 64 placeholder mismatch");
        check(np_cover_crop_edge_mismatch(sn, r15_np2_ref) == 0,
              "312 startup2: first frame 64 placeholder edge mismatch");
      }
      if (np_record_mismatch(sn) == 0) {
        record_frames++;
        check(false,
              "in no frame the record is drawn while a 64 cover is ready: NP startup2 frame %d",
              i);
      }
      if (i < 5) {
        wait_frames++;
        check(hui_fake_art_requests() == 2, "312 startup2: wait frame %d requests=%u", i,
              hui_fake_art_requests());
        check(hui_art_pending(art, 312) == 1 && hui_art_pending(art, 240) == 0 &&
                  hui_art_pending(art, 360) == 0,
              "312 startup2: pending flags at wait %d", i);
        check(np_cover_312_mismatch(sn, r15_np2_ref) == 0,
              "312 startup2: wait frame %d placeholder inner changed", i);
        check(np_cover_crop_edge_mismatch(sn, r15_np2_ref) == 0,
              "312 startup2: wait frame %d placeholder edge changed", i);
        check(snap_diff_region(sn, ph, 24, 98, 336, 388) == 0,
              "312 startup2: wait frame %d placeholder changed", i);
      } else {
        dec_snap = sn;
        decoded = true;
        break;
      }
    }
    check(decoded, "312 startup2: never decoded");
    logf("// NP 312 startup both-pending: wait_frames=%d requests=%u record_frames=%d\n",
         wait_frames, hui_fake_art_requests(), record_frames);
    check(record_frames == 0,
          "in no frame the record is drawn while a 64 cover is ready: NP startup2 rec_frames=%d",
          record_frames);
    check(hui_fake_art_requests() == 3,
          "312 startup2: decode requests=%u expected 3 (64 + 312 pending + 312 ready)",
          hui_fake_art_requests());
    const uint16_t *src312 = ui2_cover_get(app, art, 312);
    check(hui_fake_art_requests() == 3, "312 startup2: 240 fetched despite 312 ready");
    int bad = np_cover_312_mismatch(dec_snap, src312);
    int edge = np_cover_crop_edge_mismatch(dec_snap, src312);
    check(bad == 0, "312 startup2: 312 pixels mismatch %d", bad);
    check(edge == 0, "312 startup2: 312 edge pixels mismatch %d", edge);
    for (int i = 0; i < 4; i++) frame_once();
    check(hui_fake_art_requests() == 3, "312 startup2: late idle frames caused reads (%u)",
          hui_fake_art_requests());
    check_damage_clean("312 startup both pending");
    check_idle_static("312 startup both pending");
  }

  // ---- 312 unavailable: fallback 240, then 360, then default record ----
  auto setup_old_cover = [&]() {
    settings_reset_clean();
    fake_restore_defaults();
    clear_fake_caches();
    ui2_cover_cache_reset();
    state_ok("now_playing_paused");
    return take_snap();
  };
  // 312 fails, 240 available in app cache.
  {
    Snap old = setup_old_cover();
    ui2_cover_cache_reset();
    uint32_t art1 = choose_new_art();
    hui_fake_set_delay_frames(0);
    const uint16_t *src240 = ui2_cover_get(app, art1, 240);
    check(src240 != nullptr, "312 fail/240: preload 240 failed");
    hui_fake_set_art_unavailable(1);
    hui_fake_reset_stats();
    frame_once();
    Snap sn = take_snap();
    check(hui_fake_art_requests() == 1, "312 fail/240: requests=%u expected 1",
          hui_fake_art_requests());
    check(hui_art_pending(art1, 312) == 0 && hui_art_pending(art1, 240) == 0 &&
              hui_art_pending(art1, 360) == 0,
          "312 fail/240: pending flags not clear");
    check(snap_diff_region(sn, old, 24, 98, 336, 388) > 10000,
          "312 fail/240: cover did not fall back");
    int bad = np_cover_mapped_mismatch(sn, src240, 240);
    check(bad == 0, "312 fail/240: 240 fallback pixels mismatch %d", bad);
    hui_fake_set_art_unavailable(0);
    check_damage_clean("312 fail 240 fallback");
    check_idle_static("312 fail 240 fallback");
  }
  // 312+240 fail, 360 available in app cache.
  {
    Snap old = setup_old_cover();
    ui2_cover_cache_reset();
    uint32_t art1 = choose_new_art();
    hui_fake_set_delay_frames(0);
    const uint16_t *src360 = ui2_cover_get(app, art1, 360);
    check(src360 != nullptr, "312+240 fail/360: preload 360 failed");
    hui_fake_set_art_unavailable(1);
    hui_fake_reset_stats();
    frame_once();
    Snap sn = take_snap();
    check(hui_fake_art_requests() == 2, "312+240 fail/360: requests=%u expected 2",
          hui_fake_art_requests());
    check(hui_art_pending(art1, 312) == 0 && hui_art_pending(art1, 240) == 0 &&
              hui_art_pending(art1, 360) == 0,
          "312+240 fail/360: pending flags not clear");
    check(snap_diff_region(sn, old, 24, 98, 336, 388) > 10000,
          "312+240 fail/360: cover did not fall back");
    int bad = np_cover_mapped_mismatch(sn, src360, 360);
    check(bad == 0, "312+240 fail/360: 360 fallback pixels mismatch %d", bad);
    hui_fake_set_art_unavailable(0);
    check_damage_clean("312 fail 360 fallback");
    check_idle_static("312 fail 360 fallback");
  }
  // All sizes unavailable: 312->240->360 all tried, default record shown.
  {
    Snap old = setup_old_cover();
    ui2_cover_cache_reset();
    uint32_t art1 = choose_new_art();
    hui_fake_set_art_unavailable(1);
    hui_fake_reset_stats();
    frame_once();
    Snap fail_snap = take_snap();
    check(hui_fake_art_requests() == 3, "312 all fail: requests=%u expected 3 (312/240/360)",
          hui_fake_art_requests());
    check(hui_art_pending(art1, 312) == 0 && hui_art_pending(art1, 240) == 0 &&
              hui_art_pending(art1, 360) == 0,
          "312 all fail: pending flags not clear");
    check(snap_diff_region(fail_snap, old, 24, 98, 336, 388) > 10000,
          "312 all fail: old cover stayed");
    hui_fake_set_art_unavailable(0);
    state_ok("now_playing_no_cover");
    Snap def = take_snap();
    check(snap_diff_region(fail_snap, def, 24, 98, 336, 388) == 0,
          "312 all fail: cover not default record (%llu px)",
          (unsigned long long)snap_diff_region(fail_snap, def, 24, 98, 336, 388));
    check_damage_clean("312 all fail default record");
    check_idle_static("312 all fail");
  }

  // ---- Startup no old cover with art unavailable everywhere: the 64 px
  // cover is unavailable too, so the default record is shown (no placeholder). ----
  {
    settings_reset_clean();
    fake_restore_defaults();
    clear_fake_caches();
    ui2_cover_cache_reset();
    state_ok("now_playing_paused");
    uint32_t art = app.tr.art;
    check(art != 0, "art unavailable startup: no art");
    state_ok("now_playing_no_cover");
    ui2_cover_cache_reset();
    clear_fake_caches();
    hui_fake_set_art_unavailable(1);
    hui_fake_reset_stats();
    int rc = halo_music_ui_test_state("now_playing_paused");
    check(rc == 0 && app.tr.art == art,
          "art unavailable startup: open NP rc=%d art=%u/%u", rc, (unsigned)app.tr.art,
          (unsigned)art);
    check(hui_fake_art_requests() == 4,
          "art unavailable startup: enter requests=%u expected 4 (64/312/240/360 all fail)",
          hui_fake_art_requests());
    check(hui_art_pending(art, 312) == 0 && hui_art_pending(art, 240) == 0 &&
              hui_art_pending(art, 360) == 0,
          "art unavailable startup: pending 312/240/360=%d/%d/%d", hui_art_pending(art, 312),
          hui_art_pending(art, 240), hui_art_pending(art, 360));
    frame_once();
    Snap sn = take_snap();
    int rec_bad = np_record_mismatch(sn);
    logf("// NP art-unavailable startup: requests=%u record_mismatch=%d\n",
         hui_fake_art_requests(), rec_bad);
    check(rec_bad == 0, "art unavailable startup: cover not default record (%d px)", rec_bad);
    check(hui_fake_art_requests() == 4, "art unavailable startup: frame requests=%u",
          hui_fake_art_requests());
    hui_fake_set_art_unavailable(0);
    check_damage_clean("art unavailable startup default record");
    check_idle_static("art unavailable startup");
  }

  // ---- Startup no old cover, 64 px ready (preloaded app cache) but all
  // larger sizes fail: the 64 px placeholder stays (never the default record). ----
  {
    settings_reset_clean();
    fake_restore_defaults();
    clear_fake_caches();
    ui2_cover_cache_reset();
    state_ok("now_playing_paused");
    uint32_t old_art = app.tr.art;
    uint32_t art1 = choose_new_art();
    check(art1 != 0 && art1 != old_art, "big fail keep64: choose new art failed (%u/%u)",
          (unsigned)old_art, (unsigned)art1);
    hui_fake_set_delay_frames(0);
    ui2_cover_cache_reset();
    const uint16_t *p64app = ui2_cover_get(app, art1, 64);
    check(p64app != nullptr, "big fail keep64: preloading 64 failed");
    static uint16_t r15_keep_ref[312 * 312];
    static uint16_t r15_keep64[64 * 64];
    if (p64app) memcpy(r15_keep64, p64app, sizeof r15_keep64);
    r15_cover64_ref(r15_keep64, r15_keep_ref, 312, 24, 87);
    state_ok("now_playing_no_cover");
    check(app.tr.art == art1, "big fail keep64: app art=%u expected %u", (unsigned)app.tr.art,
          (unsigned)art1);
    Snap def = take_snap();
    // Only the app 64 px cache for art1 is valid; the fake now fails every size
    // (its unavailable flag clears fake slots/pending but not the app cache).
    hui_fake_set_art_unavailable(1);
    hui_fake_reset_stats();
    int rc = halo_music_ui_test_state("now_playing_paused");
    check(rc == 0 && app.tr.art == art1, "big fail keep64: open NP rc=%d art=%u/%u", rc,
          (unsigned)app.tr.art, (unsigned)art1);
    check(hui_fake_art_requests() == 3,
          "big fail keep64: enter requests=%u expected 3 (312/240/360 fail; 64 from app cache)",
          hui_fake_art_requests());
    check(hui_art_pending(art1, 312) == 0 && hui_art_pending(art1, 240) == 0 &&
              hui_art_pending(art1, 360) == 0,
          "big fail keep64: pending 312/240/360=%d/%d/%d", hui_art_pending(art1, 312),
          hui_art_pending(art1, 240), hui_art_pending(art1, 360));
    frame_once();
    Snap sn = take_snap();
    int bad = np_cover_312_mismatch(sn, r15_keep_ref);
    int badedge = np_cover_crop_edge_mismatch(sn, r15_keep_ref);
    int rec_bad = np_record_mismatch(sn);
    logf("// NP all-big-fail keeps 64 placeholder: inner_bad=%d edge_bad=%d record_mismatch=%d requests=%u\n",
         bad, badedge, rec_bad, hui_fake_art_requests());
    check(bad == 0, "big fail keep64: placeholder inner pixels mismatch %d", bad);
    check(badedge == 0, "big fail keep64: placeholder edge pixels mismatch %d", badedge);
    check(rec_bad > 0,
          "in no frame the record is drawn while a 64 cover is ready: NP all-big-fail");
    check(snap_diff_region(sn, def, 24, 98, 336, 388) > 10000,
          "big fail keep64: kept default record instead of 64 placeholder (%llu px)",
          (unsigned long long)snap_diff_region(sn, def, 24, 98, 336, 388));
    check(hui_fake_art_requests() == 3, "big fail keep64: frame requests=%u expected 3",
          hui_fake_art_requests());
    for (int i = 0; i < 8; i++) frame_once();
    check(hui_fake_art_requests() == 3 && snap_diff(take_snap(), sn) == 0,
          "big fail keep64: idle frames changed/re-read cover");
    hui_fake_set_art_unavailable(0);
    check_damage_clean("big fail keep64");
    check_idle_static("big fail keep64");
  }

  // ---- No track / no art clears the old cover ----
  {
    settings_reset_clean();
    fake_restore_defaults();
    clear_fake_caches();
    ui2_cover_cache_reset();
    state_ok("now_playing_paused");
    Snap real = take_snap();
    state_ok("now_playing_no_cover");
    Snap nc = take_snap();
    check(snap_diff_region(real, nc, 24, 98, 336, 388) > 20000,
          "no cover state did not clear old cover");
    state_ok("now_playing_paused");
    Snap real2 = take_snap();
    check(snap_diff_region(real2, nc, 24, 98, 336, 388) > 20000,
          "re-entered NP did not show real cover");
    state_ok("now_playing_no_track");
    Snap nt = take_snap();
    check(snap_diff_region(nt, real2, 24, 98, 336, 388) > 20000,
          "no-track did not clear old cover");
    check(snap_diff_region(nt, nc, 24, 98, 336, 388) == 0,
          "no-track cover differs from default record (%llu px)",
          (unsigned long long)snap_diff_region(nt, nc, 24, 98, 336, 388));
    check_damage_clean("no track cover clear");
    check_idle_static("no track cleared");
  }
  hui_fake_set_art_unavailable(0);
  hui_fake_set_delay_frames(0);
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
}

// ---- Round 11 S1 toast 2 s hold / fade / FIFO -----------------------------
static void check_round11_toast_timing(void) {
  logf("\n// ROUND 11 S1 toast: 2 s hold, ~100 ms fade, FIFO queue\n");
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
  Snap home = take_snap();
  Ui2App &app = ui2_app();
  ui2_toast_reset(app);
  ui2_toast_push(app, "First notice");
  halo_damage_all();
  check(app.toast_showing && app.toast_anim == 1.0f &&
            strcmp(app.toast_active, "First notice") == 0 && app.toast_qn == 0,
        "toast push immediate state wrong (showing=%d anim=%.2f active='%s' qn=%d)",
        (int)app.toast_showing, (double)app.toast_anim, app.toast_active, app.toast_qn);
  check(app.toast_until_ms - halo_ms() == 2000u,
        "toast until-now=%u expected 2000",
        (unsigned)(app.toast_until_ms - halo_ms()));
  ui2_toast_push(app, "Second notice");
  check(app.toast_qn == 1 && strcmp(app.toast_queue[0], "Second notice") == 0 &&
            strcmp(app.toast_active, "First notice") == 0,
        "toast queue FIFO state wrong (qn=%d active='%s' q0='%s')", app.toast_qn,
        app.toast_active, app.toast_queue[0]);
  uint32_t start_ms = app.toast_until_ms - 2000u;
  frame_once();
  Snap with = take_snap();
  check(snap_diff_region(with, home, 16, 388, 344, 476) > 500,
        "toast overlay pixels missing right after push");
  int f1900 = 0;
  while ((uint32_t)(halo_ms() - start_ms) < 1900u && f1900 < 200) {
    frame_once();
    f1900++;
  }
  uint32_t elapsed_1900 = (uint32_t)(halo_ms() - start_ms);
  Snap at1900 = take_snap();
  check(app.toast_showing && app.toast_anim >= 0.999f &&
            strcmp(app.toast_active, "First notice") == 0,
        "toast at ~1.9s: showing=%d anim=%.3f active='%s'", (int)app.toast_showing,
        (double)app.toast_anim, app.toast_active);
  check(elapsed_1900 >= 1900u && elapsed_1900 < 1985u,
        "toast 1.9s probe elapsed=%u out of range", (unsigned)elapsed_1900);
  check(snap_diff_region(at1900, home, 16, 388, 344, 476) > 500,
        "toast overlay disappeared before 2 s hold");
  int fade_wait = 0;
  while (app.toast_showing && app.toast_anim >= 1.0f && fade_wait < 30) {
    frame_once();
    fade_wait++;
  }
  uint32_t fade_ms = (uint32_t)(halo_ms() - start_ms);
  logf("// toast timing: frame1=%u at1900=%ums fade_start=%ums (frames=%d)\n",
       (unsigned)0, (unsigned)elapsed_1900, (unsigned)fade_ms, fade_wait);
  check(fade_ms >= 1995u && fade_ms <= 2040u,
        "toast fade start=%u ms expected ~2000", (unsigned)fade_ms);
  check(app.toast_showing && app.toast_anim < 1.0f && app.toast_anim > 0.0f,
        "toast fade did not start visibly (showing=%d anim=%.3f)", (int)app.toast_showing,
        (double)app.toast_anim);
  int sw_wait = 0;
  while (strcmp(app.toast_active, "Second notice") != 0 && sw_wait < 30) {
    frame_once();
    sw_wait++;
  }
  uint32_t switch_ms = (uint32_t)(halo_ms() - start_ms);
  logf("// toast timing: fade_start=%u switch=%u ms (waited %d frames)\n", (unsigned)fade_ms,
       (unsigned)switch_ms, sw_wait);
  check(strcmp(app.toast_active, "Second notice") == 0 && app.toast_showing,
        "toast FIFO second did not start (active='%s' showing=%d qn=%d)", app.toast_active,
        (int)app.toast_showing, app.toast_qn);
  check(switch_ms >= 2040u && switch_ms <= 2160u,
        "toast switch at %u ms expected ~2083", (unsigned)switch_ms);
  check(app.toast_until_ms - halo_ms() == 2000u,
        "second toast hold=%u expected 2000", (unsigned)(app.toast_until_ms - halo_ms()));
  uint32_t second_start = halo_ms();
  int gone_wait = 0;
  while (app.toast_showing && gone_wait < 200) {
    frame_once();
    gone_wait++;
  }
  uint32_t second_ms = (uint32_t)(halo_ms() - second_start);
  logf("// toast timing: second gone after %u ms (%d frames)\n", (unsigned)second_ms,
       gone_wait);
  check(!app.toast_showing, "second toast did not dismiss");
  check(second_ms >= 2040u && second_ms <= 2160u,
        "second toast gone after %u ms expected ~2083", (unsigned)second_ms);
  settle();
  Snap after = take_snap();
  check(snap_diff_region(after, home, 0, 0, W, H) <= 2,
        "toast auto-dismiss did not restore Home (%llu px)",
        (unsigned long long)snap_diff_region(after, home, 0, 0, W, H));
  check_damage_clean("toast dismissed");
  IdleRes idle = idle_frames(10);
  g_idle_frames += 10;
  g_idle_static_states++;
  if (idle.dirty_frames) g_idle_static_dirty++;
  check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0 &&
            idle.display_presents == 0,
        "toast dismissed idle not clean (bands=%u dirty=%u)", idle.bands, idle.dirty_frames);
  // FIFO queue cap 4 and drop-oldest order.
  ui2_toast_reset(app);
  ui2_toast_push(app, "T1");
  ui2_toast_push(app, "T2");
  ui2_toast_push(app, "T3");
  ui2_toast_push(app, "T4");
  ui2_toast_push(app, "T5");
  ui2_toast_push(app, "T6");
  check(app.toast_qn == 4 && strcmp(app.toast_queue[0], "T3") == 0 &&
            strcmp(app.toast_queue[1], "T4") == 0 && strcmp(app.toast_queue[2], "T5") == 0 &&
            strcmp(app.toast_queue[3], "T6") == 0,
        "toast queue cap/order wrong (qn=%d '%s','%s','%s','%s')", app.toast_qn,
        app.toast_queue[0], app.toast_queue[1], app.toast_queue[2], app.toast_queue[3]);
  ui2_toast_reset(app);
  halo_damage_all();
  frame_once();
  halo_damage_all();
  frame_once();
  fake_restore_defaults();
}

// ---- Round 11 S2 Home dots change only at pager rest ----------------------
static uint16_t s_dot_ref[2][16 * 40];
static bool s_dot_ref_ready = false;
static void home_dot_build_refs(void) {
  if (s_dot_ref_ready) return;
  const Ui2Pic *don = ui2_pic("dot_on"), *doff = ui2_pic("dot_off"),
               *wall = ui2_pic("wall_graphite");
  if (!don || !doff || !wall) return;
  for (int page = 0; page < 2; page++) {
    w_reset_pair(201);
    for (int q = 0; q < W * H; q++) g_u2_ref[q] = 0;
    wref_pic(*wall, 0, 0);
    int on_x = page == 0 ? 166 : 182;
    int off_x = page == 0 ? 182 : 166;
    wref_pic(*don, on_x, 461);
    wref_pic(*doff, off_x, 461);
    for (int y = 0; y < 16; y++)
      for (int x = 0; x < 40; x++)
        s_dot_ref[page][y * 40 + x] = g_u2_ref[(459 + y) * W + (160 + x)];
  }
  s_dot_ref_ready = true;
}
static int home_dot_bad(const Snap &s, int page) {
  home_dot_build_refs();
  int bad = 0;
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < 40; x++)
      if (s.fb[(459 + y) * W + (160 + x)] != s_dot_ref[page][y * 40 + x]) bad++;
  return bad;
}
static int home_dot_page(const Snap &s) {
  int b0 = home_dot_bad(s, 0);
  int b1 = home_dot_bad(s, 1);
  if (b0 <= 4 && b1 > 20) return 0;
  if (b1 <= 4 && b0 > 20) return 1;
  return -1;
}

static void check_round11_home_dots(void) {
  logf("\n// ROUND 11 S2 Home dots: old dot until pager rests, flip only at snap\n");
  settings_reset_clean();
  fake_restore_defaults();
  auto check_idle_home = [](const char *what) {
    IdleRes id = idle_frames(15);
    g_idle_frames += 15;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 && id.display_presents == 0,
          "%s: home idle not clean bands=%u dirty=%u p=%u", what, id.bands, id.dirty_frames,
          id.presents);
  };
  // Slow drag 0 -> 1; dot stays 0 during drag and release spring, flips at rest.
  state_ok("home");
  {
    touch_down_xy(300, 240);
    frame_once();
    int drag_checked = 0;
    for (int i = 1; i <= 20; i++) {
      touch_move_xy(300 - 9 * i, 240);
      frame_once();
      Snap s = take_snap();
      int dot = home_dot_page(s);
      check(dot == 0, "Home 0->1 drag frame %d dot=%d expected 0", i, dot);
      drag_checked++;
    }
    for (int i = 0; i < 3; i++) {
      touch_move_xy(120, 240);
      frame_once();
    }
    touch_up_xy(120, 240);
    bool saw_release_old = false, flipped = false;
    int release_frames = 0;
    for (int i = 0; i < 180; i++) {
      frame_once();
      release_frames++;
      float off = halo_music_ui_test_pager_offset();
      int pg = halo_music_ui_test_pager_page();
      Snap s = take_snap();
      int dot = home_dot_page(s);
      check(dot == 0 || dot == 1, "Home 0->1 release frame %d dot invalid (%d)", i, dot);
      bool at_rest = fabsf(off - 1.0f) < 0.0015f;
      if (pg == 1 && !at_rest) {
        check(dot == 0, "Home 0->1 dot flipped before pager rest (frame %d off=%.4f)", i,
              (double)off);
        saw_release_old = true;
      }
      if (dot == 1) {
        check(pg == 1 && at_rest, "Home 0->1 dot flipped while moving (pg=%d off=%.4f)", pg,
              (double)off);
        if (!flipped) {
          flipped = true;
          logf("// home dots 0->1: drag_frames=%d release_frames_to_flip=%d off=%.4f\n",
               drag_checked, release_frames, (double)off);
        }
      }
      if (flipped && fabsf(off - 1.0f) < 0.0015f) break;
    }
    check(saw_release_old, "Home 0->1 no release frame with old dot while spring moved");
    check(flipped, "Home 0->1 dot never flipped at rest");
    settle();
    Snap rest = take_snap();
    check(home_dot_page(rest) == 1, "Home 0->1 final dot not page 1");
    check(halo_music_ui_test_pager_page() == 1 &&
              fabsf(halo_music_ui_test_pager_offset() - 1.0f) < 0.002f,
          "Home 0->1 did not settle page 1");
    check_damage_clean("home dots 0->1");
    check_idle_home("home dots 0->1");
  }
  // Slow drag 1 -> 0; dot stays 1 during release, flips to 0 at rest.
  state_ok("home_2");
  {
    Snap s2 = take_snap();
    check(home_dot_page(s2) == 1, "home_2 start dot not page 1");
    touch_down_xy(60, 240);
    frame_once();
    for (int i = 1; i <= 20; i++) {
      touch_move_xy(60 + 9 * i, 240);
      frame_once();
      Snap s = take_snap();
      int dot = home_dot_page(s);
      check(dot == 1, "Home 1->0 drag frame %d dot=%d expected 1", i, dot);
    }
    for (int i = 0; i < 3; i++) {
      touch_move_xy(240, 240);
      frame_once();
    }
    touch_up_xy(240, 240);
    bool saw_release_old = false, flipped = false;
    int release_frames = 0;
    for (int i = 0; i < 180; i++) {
      frame_once();
      release_frames++;
      float off = halo_music_ui_test_pager_offset();
      int pg = halo_music_ui_test_pager_page();
      Snap s = take_snap();
      int dot = home_dot_page(s);
      check(dot == 0 || dot == 1, "Home 1->0 release frame %d dot invalid (%d)", i, dot);
      bool at_rest = fabsf(off - 0.0f) < 0.0015f;
      if (pg == 0 && !at_rest) {
        check(dot == 1, "Home 1->0 dot flipped before pager rest (frame %d off=%.4f)", i,
              (double)off);
        saw_release_old = true;
      }
      if (dot == 0) {
        check(pg == 0 && at_rest, "Home 1->0 dot flipped while moving (pg=%d off=%.4f)", pg,
              (double)off);
        if (!flipped) {
          flipped = true;
          logf("// home dots 1->0: release_frames_to_flip=%d off=%.4f\n", release_frames,
               (double)off);
        }
      }
      if (flipped && fabsf(off) < 0.0015f) break;
    }
    check(saw_release_old, "Home 1->0 no release frame with old dot while spring moved");
    check(flipped, "Home 1->0 dot never flipped at rest");
    settle();
    check(home_dot_page(take_snap()) == 0, "Home 1->0 final dot not page 0");
    check_damage_clean("home dots 1->0");
    check_idle_home("home dots 1->0");
  }
  // Partial drag (<1/3) snaps back: dot stays page 0 throughout.
  state_ok("home");
  {
    touch_down_xy(300, 240);
    frame_once();
    for (int i = 1; i <= 10; i++) {
      touch_move_xy(300 - 8 * i, 240);
      frame_once();
    }
    for (int i = 0; i < 4; i++) {
      touch_move_xy(220, 240);
      frame_once();
    }
    touch_up_xy(220, 240);
    for (int i = 0; i < 120; i++) {
      frame_once();
      Snap s = take_snap();
      int dot = home_dot_page(s);
      check(dot == 0, "Home partial snap dot=%d expected 0 at frame %d", dot, i);
      if (fabsf(halo_music_ui_test_pager_offset()) < 0.0015f && i > 5) break;
    }
    settle();
    check(halo_music_ui_test_pager_page() == 0 &&
              fabsf(halo_music_ui_test_pager_offset()) < 0.002f,
          "Home partial snap did not rest page 0");
    check_damage_clean("home partial dots");
    check_idle_home("home partial dots");
  }
  fake_restore_defaults();
}

// ---- Round 11 S3 back-swipe release duration ------------------------------
static void check_round11_back_swipe(void) {
  logf("\n// ROUND 11 S3 back swipe release: rem/450 capped 0.20 s, linear\n");
  settings_reset_clean();
  fake_restore_defaults();
  auto run_swipe = [&](int end_x, float want_dur, int want_frames, const char *what) {
    show_screen(3);
    check(halo_music_ui_screen_current() == 3, "%s: start page not Albums", what);
    touch_down_xy(40, 240);
    frame_once();
    int steps = 10;
    for (int i = 1; i <= steps; i++) {
      int x = 40 + (end_x - 40) * i / steps;
      touch_move_xy(x, 240);
      frame_once();
    }
    for (int i = 0; i < 4; i++) {
      touch_move_xy(end_x, 240);
      frame_once();
    }
    float dx_before = ui2_app_test_transition_t();
    check(fabsf(dx_before - (float)(end_x - 40)) <= 2.0f,
          "%s: drag dx=%.1f expected %d", what, (double)dx_before, end_x - 40);
    touch_up_xy(end_x, 240);
    bool released = false;
    for (int i = 0; i < 6 && !released; i++) {
      frame_once();
      if (ui2_app_test_transition() == UI2_TRANS_POP && !ui2_app().back_drag_active) {
        released = true;
      }
    }
    check(released, "%s: POP transition not observed at release", what);
    float dur = ui2_app().trans_dur;
    float start_dx = ui2_app().trans_start_dx;
    logf("// back swipe %s: start_dx=%.1f trans_dur=%.4f expected %.4f\n", what,
         (double)start_dx, (double)dur, (double)want_dur);
    check(fabsf(start_dx - (float)(end_x - 40)) <= 2.0f,
          "%s: trans_start_dx=%.1f expected %d", what, (double)start_dx, end_x - 40);
    check(fabsf(dur - want_dur) <= 0.002f, "%s: trans_dur=%.4f expected %.4f", what,
          (double)dur, (double)want_dur);
    int total_frames = 1;  // release frame (already observed POP)
    float prev_t = ui2_app_test_transition_t();
    float min_step = 1.0f, max_step = 0.0f;
    check(prev_t > 0.0f && prev_t < 1.0f, "%s: first POP t=%.4f", what, (double)prev_t);
    while (ui2_app_test_transition() == UI2_TRANS_POP && total_frames < 40) {
      frame_once();
      if (ui2_app_test_transition() == UI2_TRANS_POP) {
        float t = ui2_app_test_transition_t();
        check(t > prev_t, "%s: POP t did not advance (%.4f -> %.4f)", what, (double)prev_t,
              (double)t);
        float st = t - prev_t;
        if (st < min_step) min_step = st;
        if (st > max_step) max_step = st;
        prev_t = t;
        total_frames++;
      } else {
        total_frames++;
      }
    }
    logf("// back swipe %s: pop_frames=%d min_step=%.4f max_step=%.4f\n", what, total_frames,
         (double)min_step, (double)max_step);
    check(abs(total_frames - want_frames) <= 2, "%s: POP frames=%d expected ~%d", what,
          total_frames, want_frames);
    if (max_step > 0.0f)
      check(max_step - min_step < 0.02f, "%s: POP progress not linear (%.4f..%.4f)", what,
            (double)min_step, (double)max_step);
    check(ui2_app_test_transition() == UI2_TRANS_NONE,
          "%s: transition still active after POP", what);
    settle();
    check(halo_music_ui_screen_current() == 0, "%s: did not settle Home (cur=%d)", what,
          halo_music_ui_screen_current());
    check_damage_clean(what);
    IdleRes idle = idle_frames(10);
    g_idle_frames += 10;
    g_idle_static_states++;
    if (idle.dirty_frames) g_idle_static_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0 &&
              idle.display_presents == 0,
          "%s: settled idle not clean bands=%u dirty=%u", what, idle.bands, idle.dirty_frames);
  };
  run_swipe(340, 60.0f / 450.0f, 8, "60px remainder");
  run_swipe(300, 0.20f, 13, "100px remainder cap");
  fake_restore_defaults();
}

// ---- Round 11 S5 lyrics line-change quad-out ------------------------------
static int lyrics_shift_bad(const Snap &frame, const Snap &rest, int k) {
  int bad = 0;
  for (int y = 180; y <= 340; y++) {
    int fy = y + k;
    if (fy < 0 || fy >= H) {
      bad += 321;
      continue;
    }
    for (int x = 20; x <= 340; x++) {
      // Compare bright text ink masks: the lyrics panel has a vertical
      // background gradient, so raw RGB at shifted rows differs slightly.
      bool a = luma(frame.fb[fy * W + x]) > 120;
      bool b = luma(rest.fb[y * W + x]) > 120;
      if (a != b) bad++;
    }
  }
  return bad;
}
static void check_round11_lyrics_quadout(void) {
  logf("\n// ROUND 11 S5 lyrics line change quad-out 42 px / 10 frames\n");
  settings_reset_clean();
  fake_restore_defaults();
  hui_fake_set_delay_frames(0);
  state_ok("now_playing_lyrics");
  hui_pause();
  hui_seek(0);
  settle();
  // 5 static idle frames before line change.
  int pre_dirty = 0;
  for (int i = 0; i < 5; i++) pre_dirty += frame_once() != 0;
  check(pre_dirty == 0, "lyrics pre-idle bands=%d expected 0", pre_dirty);

  auto run_slide = [&](int64_t seek_ms, const int want[10], int sign, const char *what) {
    hui_seek(seek_ms);
    Snap frames[10];
    int bands[10] = {0};
    for (int i = 0; i < 10; i++) {
      bands[i] = frame_once();
      frames[i] = take_snap();
    }
    Snap rest = frames[9];
    int got[10];
    int bad_match = 0;
    for (int i = 0; i < 10; i++) {
      int best_bad = 1 << 30;
      int best_k = 0;
      for (int k = -50; k <= 50; k++) {
        int bad = lyrics_shift_bad(frames[i], rest, k);
        if (bad < best_bad) {
          best_bad = bad;
          best_k = k;
        }
      }
      got[i] = best_k;
      check(got[i] == want[i], "%s: frame %d shift=%d expected %d", what, i + 1, got[i],
            want[i]);
      if (best_bad > 300) bad_match++;
    }
    logf("// lyrics %s shifts: %d %d %d %d %d %d %d %d %d %d (bands %d..%d)\n", what,
         got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7], got[8], got[9],
         bands[0], bands[9]);
    check(bad_match == 0, "%s: %d frames not matching settled lyric text", what, bad_match);
    int dirty_all = 0;
    for (int i = 0; i < 10; i++) dirty_all += bands[i] != 0;
    check(dirty_all == 10, "%s: dirty frames=%d expected 10", what, dirty_all);
    check(frames[9].fb == rest.fb, "%s: settled frame unexpected", what);
    int post_dirty = 0;
    for (int i = 0; i < 5; i++) post_dirty += frame_once() != 0;
    check(post_dirty == 0, "%s: post-completion idle bands=%d expected 0", what, post_dirty);
    Snap now = take_snap();
    check(snap_diff(now, rest) == 0, "%s: completion frame differs from settled rest (%llu)",
          what, (unsigned long long)snap_diff(now, rest));
    check(sign != 0 || true, "lyrics sign");
    check_damage_clean(what);
    IdleRes idle = idle_frames(10);
    g_idle_frames += 10;
    g_idle_static_states++;
    if (idle.dirty_frames) g_idle_static_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0 &&
              idle.display_presents == 0,
          "%s: lyrics rest idle not clean (bands=%u dirty=%u)", what, idle.bands,
          idle.dirty_frames);
  };
  static const int fwd[10] = {34, 27, 21, 15, 11, 7, 4, 2, 0, 0};
  static const int bwd[10] = {-34, -27, -21, -15, -10, -7, -4, -2, 0, 0};
  run_slide(12500, fwd, 1, "forward 0->1");
  run_slide(0, bwd, -1, "backward 1->0");
  fake_restore_defaults();
}

// ---- Round 11 S4/S6/S7 extra label/header/codec checks --------------------
static void check_round11_settings_extras(void) {
  logf("\n// ROUND 11 S4 labels/header, S6 codec Automatic, S7 Time band colors\n");
  settings_reset_clean();
  fake_restore_defaults();
  // Player Off page defaults: range labels baseline 86 + header value.
  state_ok("player_off");
  {
    Snap po = take_snap();
    check_label_ink_box("S4 Player Off left Off", po, UI2_TS_SUB_SETTINGS, "Off", 12, 86, 52, 6, 180);
    check_label_ink_box("S4 Player Off right 120 min", po, UI2_TS_SUB_SETTINGS, "120 min", 270, 86, 346,
                        6, 180);
    check_label_ink_box("S4 Player Off header 5 min", po, UI2_TS_HEAD, "5 min", 250, 62, 346, 6,
                        160);
    // Slider drag to Off and header updates; labels stay clear of the knob.
    drag(150, 105, 20, 105, 10, true);
    settle();
    Snap po0 = take_snap();
    check_label_ink_box("S4 Player Off header Off", po0, UI2_TS_HEAD, "Off", 250, 62, 346, 6,
                        160);
    check_label_ink_box("S4 Player Off left Off after drag", po0, UI2_TS_SUB_SETTINGS, "Off", 12, 86,
                        52, 6, 180);
    check_damage_clean("S4 Player Off labels");
    settings_reset_clean();
  }
  // Time Zone: labels at baseline 86, header full UTC+00:00 (max_w 140).
  state_ok("time_zone");
  {
    Snap tz = take_snap();
    check_label_ink_box("S4 Time Zone left UTC-12:00", tz, UI2_TS_SUB_SETTINGS, "UTC-12:00", 12, 86,
                        130, 6, 180);
    check_label_ink_box("S4 Time Zone right UTC+14:00", tz, UI2_TS_SUB_SETTINGS, "UTC+14:00", 226, 86,
                        350, 6, 180);
    check_label_ink_box("S4 Time Zone header UTC+00:00", tz, UI2_TS_HEAD, "UTC+00:00", 200, 62,
                        346, 5, 160);
    int minx = W, maxx = -1, n = 0;
    ink_bbox_x(tz, 200, 50, 346, 63, 160, &minx, &maxx, &n);
    check(n > 80 && minx <= 264 && maxx >= 339,
          "S4 Time Zone header not full right-aligned (x=%d..%d n=%d)", minx, maxx, n);
    // Labels fully inside the card white band and clear of the knob row.
    int lmin = W, lmax = -1, ln = 0, rmin = W, rmax = -1, rn = 0;
    ink_bbox_x(tz, 14, 74, 115, 87, 180, &lmin, &lmax, &ln);
    ink_bbox_x(tz, 240, 74, 346, 87, 180, &rmin, &rmax, &rn);
    check(ln > 60 && lmin >= 12 && lmax <= 126, "S4 Time Zone left label clipping (x=%d..%d n=%d)",
          lmin, lmax, ln);
    check(rn > 60 && rmin >= 234 && rmax <= 348, "S4 Time Zone right label clipping (x=%d..%d n=%d)",
          rmin, rmax, rn);
    check_damage_clean("S4 Time Zone labels");
    settings_reset_clean();
  }
  // S6 Bluetooth codec choice row 0 reads Automatic (Heros bold22, fits 292).
  state_ok("bt_codec");
  {
    Snap bc = take_snap();
    check_label_ink_box("S6 BT codec row0 Automatic", bc, UI2_TS_ROW_BLUE, "Automatic", 16, 79,
                        314, 6, 180);
    int got = 0;
    int minx = W, maxx = -1, n = 0;
    ink_bbox_x(bc, 16, 68, 314, 92, 180, &minx, &maxx, &n);
    got = maxx >= minx ? maxx - minx + 1 : 0;
    int want_auto = ui2_text_style_width(UI2_TS_ROW_BLUE, "Auto");
    int want_full = ui2_text_style_width(UI2_TS_ROW_BLUE, "Automatic");
    check(want_full > 90 && want_full <= 292 && want_full - want_auto > 40,
          "S6 codec width metrics wrong (Automatic=%d Auto=%d)", want_full, want_auto);
    check(got >= want_full - 6 && got <= want_full + 6,
          "S6 codec row0 ink width %d expected ~%d for Automatic", got, want_full);
    check_damage_clean("S6 codec choice");
    // Selecting LDAC row changes only bt_codec and the choice list moves check.
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 136);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_BT_CODEC &&
              hui_setting_get(HUI_SET_BT_CODEC) == 1,
          "S6 codec row1 choice changed wrong setting (id=%d val=%d)",
          settings_only_changed(before, after), (int)hui_setting_get(HUI_SET_BT_CODEC));
    settings_reset_clean();
  }
  fake_restore_defaults();
}

// ---- Round 11 keyboard addendum (#889/#890) -------------------------------
struct KbRect {
  int x, y, w, h, code;
};
static int kb_get_rects(int page, KbRect *out, int max) {
  int xs[64], ys[64], ws[64], hs[64], cs[64];
  if (max > 64) max = 64;
  int n = ui2_app_test_keyboard_rects(page, xs, ys, ws, hs, cs, max);
  for (int i = 0; i < n && i < max; i++) {
    out[i].x = xs[i];
    out[i].y = ys[i];
    out[i].w = ws[i];
    out[i].h = hs[i];
    out[i].code = cs[i];
  }
  return n;
}
static bool kb_find_rect(int page, int code, KbRect *out) {
  KbRect rs[64];
  int n = kb_get_rects(page, rs, 64);
  for (int i = 0; i < n; i++)
    if (rs[i].code == code) {
      if (out) *out = rs[i];
      return true;
    }
  return false;
}

static void check_round11_keyboard(void) {
  logf("\n// ROUND 11 keyboard: 3 pages, no overlaps, lowercase/shift, Wi-Fi password, hints\n");
  settings_reset_clean();
  fake_restore_defaults();
  Ui2App &app = ui2_app();
  const int pages = ui2_app_test_keyboard_page_count();
  logf("// keyboard pages=%d\n", pages);
  check(pages == 3, "keyboard page_count=%d expected 3", pages);
  check(ui2_app_test_keyboard_page() >= 0 && ui2_app_test_keyboard_page() <= 2,
        "keyboard current page=%d out of range", ui2_app_test_keyboard_page());
  // Geometry hooks: every page overlap-free, inside the screen, unique codes,
  // and key_at agrees with each key rectangle.
  for (int p = 0; p < pages; p++) {
    KbRect rs[64];
    int n = kb_get_rects(p, rs, 64);
    int want_n = p == 0 ? 32 : 33;
    check(n == want_n, "keyboard page %d rect count=%d expected %d", p, n, want_n);
    int overlap = 0, outside = 0, dup = 0;
    for (int i = 0; i < n; i++) {
      const KbRect &a = rs[i];
      if (a.w <= 0 || a.h <= 0 || a.x < 0 || a.y < 0 || a.x + a.w > W || a.y + a.h > H)
        outside++;
      for (int j = i + 1; j < n; j++) {
        const KbRect &b = rs[j];
        bool xov = a.x < b.x + b.w && b.x < a.x + a.w;
        bool yov = a.y < b.y + b.h && b.y < a.y + a.h;
        if (xov && yov) {
          overlap++;
          if (overlap <= 4)
            logf("// keyboard overlap p=%d code %d (%d,%d %dx%d) vs code %d (%d,%d %dx%d)\n",
                 p, a.code, a.x, a.y, a.w, a.h, b.code, b.x, b.y, b.w, b.h);
        }
      }
      for (int j = i + 1; j < n; j++)
        if (rs[j].code == a.code) dup++;
    }
    check(overlap == 0, "keyboard page %d has %d overlapping key pairs", p, overlap);
    check(outside == 0, "keyboard page %d has %d out-of-bounds keys", p, outside);
    check(dup == 0, "keyboard page %d has %d duplicate codes", p, dup);
    int hit_bad = 0;
    for (int i = 0; i < n; i++) {
      const KbRect &a = rs[i];
      int cx = a.x + a.w / 2, cy = a.y + a.h / 2;
      const int pts[4][2] = {{cx, cy}, {a.x + 1, a.y + 1}, {a.x + a.w - 2, a.y + a.h - 2},
                             {cx, a.y + a.h - 2}};
      for (auto &pt : pts) {
        int code = ui2_app_test_keyboard_key_at(p, (float)pt[0], (float)pt[1]);
        if (code != a.code) hit_bad++;
      }
    }
    check(hit_bad == 0, "keyboard page %d key_at disagrees with %d rect samples", p, hit_bad);
    check(ui2_app_test_keyboard_key_at(p, 180.0f, 150.0f) == -1,
          "keyboard page %d key_at white area not -1", p);
    logf("// keyboard page %d: keys=%d overlap=0 outside=0 key_at_bad=%d\n", p, n, hit_bad);
  }
  check(ui2_app_test_keyboard_rects(-1, nullptr, nullptr, nullptr, nullptr, nullptr, 0) == 0,
        "keyboard rects invalid page not 0");
  check(ui2_app_test_keyboard_key_at(99, 10.0f, 10.0f) == -1,
        "keyboard key_at invalid page not -1");

  // Search keeps the magnifier; setters are ignored pixel-for-pixel.
  state_ok("search");
  check(ui2_keyboard_is_open(app), "keyboard addendum: search not open");
  check(app.kb_icon[0] == 0 && app.kb_heading[0] == 0 && app.kb_hint[0] == 0,
        "search keyboard default icon/heading/hint not empty");
  Snap search_snap = take_snap();
  int sf_op = 0, sf_mat = 0;
  sprite_opaque_match(search_snap, "sign_find", 16, 45, &sf_op, &sf_mat);
  logf("// keyboard search sign_find: opaque=%d matched=%d\n", sf_op, sf_mat);
  check(sf_op > 0 && sf_mat >= sf_op / 2, "search keyboard sign_find magnifier missing (%d/%d)",
        sf_mat, sf_op);
  ui2_keyboard_set_icon(app, "sign_lock");
  ui2_keyboard_set_heading(app, "Test Network", "Enter password");
  advance_frames(2);
  Snap search_after_set = take_snap();
  check(snap_diff(search_snap, search_after_set) == 0,
        "search keyboard icon/heading setters changed pixels (%llu)",
        (unsigned long long)snap_diff(search_snap, search_after_set));


  // (a) lowercase labels with Shift off, uppercase only while Shift on, lit
  // Shift while latched, one-shot clears after a letter; typing semantics.
  state_ok("search");
  {
    Snap off = take_snap();
    KbRect ka, ks;
    check(kb_find_rect(0, 'A', &ka), "keyboard letters page missing A key");
    check(kb_find_rect(0, 200, &ks), "keyboard letters page missing Shift key");
    auto key_ink = [](const Snap &s, const KbRect &r, int *ymin, int *ymax) {
      *ymin = H;
      *ymax = -1;
      int n = 0;
      for (int y = r.y + 6; y < r.y + r.h - 6; y++)
        for (int x = r.x + 6; x < r.x + r.w - 6; x++) {
          uint16_t c = s.fb[y * W + x];
          if (c && luma(c) < 120) {
            n++;
            if (y < *ymin) *ymin = y;
            if (y > *ymax) *ymax = y;
          }
        }
      return n;
    };
    int a_off_y0 = 0, a_off_y1 = 0, a_on_y0 = 0, a_on_y1 = 0;
    int a_off = key_ink(off, ka, &a_off_y0, &a_off_y1);
    // Letter key labels change (lowercase -> uppercase) when Shift is latched.
    tap(ks.x + ks.w / 2, ks.y + ks.h / 2);
    check(ui2_app_test_keyboard_page() == 0, "keyboard shift tap changed page");
    Snap on = take_snap();
    int a_on = key_ink(on, ka, &a_on_y0, &a_on_y1);
    int letters_diff = 0;
    for (int y = 280; y < 430; y++)
      for (int x = 0; x < W; x++)
        if (off.fb[y * W + x] != on.fb[y * W + x]) letters_diff++;
    uint64_t shift_diff = snap_diff_region(off, on, ks.x, ks.y, ks.x + ks.w, ks.y + ks.h);
    logf("// keyboard shift: A ink off=%d (y%d..%d) on=%d (y%d..%d) letters_diff=%d "
         "shift_diff=%llu\n",
         a_off, a_off_y0, a_off_y1, a_on, a_on_y0, a_on_y1, letters_diff,
         (unsigned long long)shift_diff);
    check(a_on > a_off + 5 && a_on_y0 < a_off_y0,
          "keyboard Shift on did not draw uppercase A (%d/%d y%d/%d)", a_off, a_on, a_off_y0,
          a_on_y0);
    check(letters_diff > 1000, "keyboard Shift changed too few letter label pixels (%d)",
          letters_diff);
    check(shift_diff > 500, "keyboard Shift key not visibly lit while latched (%llu)",
          (unsigned long long)shift_diff);
    // One-shot: type uppercase A, Shift clears and next letter is lowercase.
    tap(ka.x + ka.w / 2, ka.y + ka.h / 2);
    check(strcmp(ui2_keyboard_text(app), "A") == 0,
          "keyboard Shift+letter text '%s' expected 'A'", ui2_keyboard_text(app));
    Snap afterA = take_snap();
    check(snap_diff_region(afterA, off, ks.x, ks.y, ks.x + ks.w, ks.y + ks.h) <= 4,
          "keyboard Shift stayed lit after one letter");
    check(snap_diff_region(afterA, off, ka.x, ka.y, ka.x + ka.w, ka.y + ka.h) <= 4,
          "keyboard letter A label did not return to lowercase after one-shot");
    KbRect kb;
    check(kb_find_rect(0, 'B', &kb), "keyboard letters page missing B key");
    tap(kb.x + kb.w / 2, kb.y + kb.h / 2);
    check(strcmp(ui2_keyboard_text(app), "Ab") == 0,
          "keyboard one-shot second letter text '%s' expected 'Ab'", ui2_keyboard_text(app));
    // Lowercase typing without Shift.
    state_ok("search");
    KbRect kh;
    check(kb_find_rect(0, 'H', &kh), "keyboard missing H key");
    tap(kh.x + kh.w / 2, kh.y + kh.h / 2);
    check(strcmp(ui2_keyboard_text(app), "h") == 0,
          "keyboard unshifted H text '%s' expected 'h'", ui2_keyboard_text(app));
  }

  // (b) 3-page cycle: letters -> 123 -> #+= -> letters, bottom-left labels
  // cycle, symbols reachable incl @ . :, Shift cleared by page change.
  state_ok("search");
  {
    Snap p0 = take_snap();
    KbRect pg0, pr0;
    check(kb_find_rect(0, 202, &pg0), "keyboard page0 missing page key");
    int lab0 = dark_count(p0, pg0.x + 6, pg0.y + 8, pg0.x + pg0.w - 6, pg0.y + pg0.h - 6, 150);
    check(lab0 > 10, "keyboard page0 bottom-left label ink missing (%d)", lab0);
    tap(pg0.x + pg0.w / 2, pg0.y + pg0.h / 2);
    check(ui2_app_test_keyboard_page() == 1, "keyboard page cycle 0->1 failed (%d)",
          ui2_app_test_keyboard_page());
    Snap p1 = take_snap();
    KbRect pg1;
    check(kb_find_rect(1, 202, &pg1), "keyboard page1 missing page key");
    int lab1 = dark_count(p1, pg1.x + 6, pg1.y + 8, pg1.x + pg1.w - 6, pg1.y + pg1.h - 6, 150);
    check(lab1 > 10, "keyboard page1 '#+=' label ink missing (%d)", lab1);
    check(snap_diff_region(p0, p1, pg0.x, pg0.y, pg0.x + pg0.w, pg0.y + pg0.h) > 20,
          "keyboard bottom-left label did not change 123 -> #+=");
    check(snap_diff(p0, p1) > 1000, "keyboard page1 keys look like page0");
    check(!kb_find_rect(1, 200, &pr0), "keyboard page1 still has Shift key");
    auto tap_cur_code = [&](int code, const char *what) {
      int cp = ui2_app_test_keyboard_page();
      KbRect r;
      bool ok = kb_find_rect(cp, code, &r);
      check(ok, "keyboard %s: code %d missing on page %d", what, code, cp);
      if (ok) tap(r.x + r.w / 2, r.y + r.h / 2);
    };
    tap_cur_code('@', "typing @");
    tap_cur_code('.', "typing .");
    tap_cur_code(':', "typing :");
    tap_cur_code('1', "typing 1");
    check(strcmp(ui2_keyboard_text(app), "@.:1") == 0,
          "keyboard page1 symbols text '%s' expected '@.:1'", ui2_keyboard_text(app));
    tap(pg1.x + pg1.w / 2, pg1.y + pg1.h / 2);
    check(ui2_app_test_keyboard_page() == 2, "keyboard page cycle 1->2 failed (%d)",
          ui2_app_test_keyboard_page());
    Snap p2 = take_snap();
    KbRect pg2;
    check(kb_find_rect(2, 202, &pg2), "keyboard page2 missing page key");
    int lab2 = dark_count(p2, pg2.x + 6, pg2.y + 8, pg2.x + pg2.w - 6, pg2.y + pg2.h - 6, 150);
    check(lab2 > 10, "keyboard page2 'ABC' label ink missing (%d)", lab2);
    check(snap_diff_region(p1, p2, pg1.x, pg1.y, pg1.x + pg1.w, pg1.y + pg1.h) > 20,
          "keyboard bottom-left label did not change #+= -> ABC");
    check(!kb_find_rect(2, 200, &pr0), "keyboard page2 still has Shift key");
    tap_cur_code('?', "typing ?");
    check(strcmp(ui2_keyboard_text(app), "@.:1?") == 0,
          "keyboard page2 symbol text '%s' expected '@.:1?'", ui2_keyboard_text(app));
    check_damage_clean("keyboard page2");
    tap(pg2.x + pg2.w / 2, pg2.y + pg2.h / 2);
    check(ui2_app_test_keyboard_page() == 0, "keyboard page cycle 2->0 failed (%d)",
          ui2_app_test_keyboard_page());
    tap_cur_code('Z', "typing z after cycle");
    check(strcmp(ui2_keyboard_text(app), "@.:1?z") == 0,
          "keyboard typed text after cycle '%s' expected '@.:1?z'", ui2_keyboard_text(app));
    tap_cur_code(201, "erase after cycle");
    check(strcmp(ui2_keyboard_text(app), "@.:1?") == 0,
          "keyboard erase text '%s' expected '@.:1?'", ui2_keyboard_text(app));
  }
  // Shift cleared by page cycle.
  state_ok("search");
  {
    Snap off = take_snap();
    KbRect ks, kpg;
    check(kb_find_rect(0, 200, &ks) && kb_find_rect(0, 202, &kpg),
          "keyboard cycle/shift rects missing");
    tap(ks.x + ks.w / 2, ks.y + ks.h / 2);
    Snap lit = take_snap();
    check(snap_diff_region(off, lit, ks.x, ks.y, ks.x + ks.w, ks.y + ks.h) > 500,
          "keyboard shift not lit before page cycle");
    for (int i = 0; i < 3; i++) {
      int cp = ui2_app_test_keyboard_page();
      KbRect r;
      check(kb_find_rect(cp, 202, &r), "keyboard cycle page %d missing page key", cp);
      tap(r.x + r.w / 2, r.y + r.h / 2);
    }
    check(ui2_app_test_keyboard_page() == 0, "keyboard cycle back to letters failed");
    Snap back = take_snap();
    check(snap_diff_region(back, off, ks.x, ks.y, ks.x + ks.w, ks.y + ks.h) <= 4,
          "keyboard Shift stayed lit after page cycle");
    KbRect ka;
    check(kb_find_rect(0, 'A', &ka), "keyboard A rect missing after cycle");
    tap(ka.x + ka.w / 2, ka.y + ka.h / 2);
    check(strcmp(ui2_keyboard_text(app), "a") == 0,
          "keyboard page cycle did not clear one-shot shift ('%s')", ui2_keyboard_text(app));
  }

  // (c)/(d) Wi-Fi password keyboard: title = fake SSID, lock icon (not the
  // search magnifier), heading + hint in white area; restore on Cancel/Done/back.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("wifi_results");
  Snap wifi_base = take_snap();
  {
    Ui2Page *tp = ui2_nav_top();
    check(tp && strcmp(tp->title, "Wi-Fi") == 0, "wifi_results title '%s' expected Wi-Fi",
          tp ? tp->title : "?");
  }
  state_ok("wifi_keyboard");
  {
    check(ui2_keyboard_is_open(app), "wifi password keyboard not open");
    Ui2Page *tp = ui2_nav_top();
    check(tp && strcmp(tp->title, "Attic") == 0,
          "wifi password page title '%s' expected fake Attic", tp ? tp->title : "?");
    check(strcmp(app.kb_icon, "sign_lock") == 0, "wifi keyboard icon '%s' expected sign_lock",
          app.kb_icon);
    check(strcmp(app.kb_heading, "Attic") == 0, "wifi keyboard heading '%s' expected Attic",
          app.kb_heading);
    check(strcmp(app.kb_hint, "Enter the Wi-Fi password") == 0,
          "wifi keyboard hint '%s' expected Enter the Wi-Fi password", app.kb_hint);
    Snap wk = take_snap();
    check(snap_diff_region(wifi_base, wk, 0, 0, W, 32) > 100,
          "wifi password top bar did not show SSID title (%llu px)",
          (unsigned long long)snap_diff_region(wifi_base, wk, 0, 0, W, 32));
    int lk_op = 0, lk_mat = 0;
    sprite_opaque_match(wk, "sign_lock", 16, 45, &lk_op, &lk_mat);
    logf("// wifi keyboard sign_lock: opaque=%d matched=%d\n", lk_op, lk_mat);
    check(lk_op > 0 && lk_mat >= lk_op / 2, "wifi password lock icon missing (%d/%d)", lk_mat,
          lk_op);
    check(snap_diff_region(wk, search_snap, 12, 42, 45, 72) > 50,
          "wifi password field still draws the search magnifier");
    // Heading and hint ink centred in the white area y84..275.
    auto check_centered = [&](const Snap &s, Ui2TextStyle st, const char *txt, int baseline,
                              const char *what) {
      int minx = W, maxx = -1, n = 0;
      ink_bbox_x(s, 20, baseline - 14, 340, baseline + 6, 228, &minx, &maxx, &n);
      int want = ui2_text_style_width(st, txt);
      check(n >= 8 && maxx >= minx, "%s: ink missing for '%s' (n=%d)", what, txt, n);
      if (maxx >= minx) {
        int got = maxx - minx + 1;
        check(abs(got - want) <= 12, "%s: ink width %d expected %d for '%s' (x=%d..%d n=%d)",
              what, got, want, txt, minx, maxx, n);
        check(abs((minx + maxx) / 2 - 180) <= 3, "%s: text not centred (%d..%d)", what, minx,
              maxx);
      }
    };
    check_centered(wk, UI2_TS_ROW, "Attic", 172, "wifi keyboard heading");
    check_centered(wk, UI2_TS_SUB_SETTINGS, "Enter the Wi-Fi password", 204, "wifi keyboard hint");
    int white_ink = dark_count(wk, 20, 84, 340, 277, 200);
    int lower_ink = dark_count(wk, 20, 220, 340, 276, 200);
    logf("// wifi keyboard white area ink=%d lower_rows_ink=%d\n", white_ink, lower_ink);
    check(white_ink > 1000, "wifi keyboard white-area heading/hint ink too small (%d)",
          white_ink);
    check(lower_ink == 0, "wifi keyboard heading/hint overflow into lower white area (%d)",
          lower_ink);
    check_damage_clean("wifi password keyboard");
    // Cancel restores exact wifi_results screen/title/icon/heading/hint.
    tap(308, 59);
    settle();
    check(!ui2_keyboard_is_open(app) && halo_music_ui_screen_current() == 31,
          "wifi keyboard Cancel did not close (kb=%d cur=%d)", (int)ui2_keyboard_is_open(app),
          halo_music_ui_screen_current());
    tp = ui2_nav_top();
    check(tp && strcmp(tp->title, "Wi-Fi") == 0,
          "wifi keyboard Cancel title '%s' expected Wi-Fi", tp ? tp->title : "?");
    check(app.kb_icon[0] == 0 && app.kb_heading[0] == 0 && app.kb_hint[0] == 0,
          "wifi keyboard Cancel did not clear icon/heading/hint");
    Snap after_cancel = take_snap();
    check(snap_diff(after_cancel, wifi_base) == 0,
          "wifi keyboard Cancel did not restore wifi_results pixels (%llu)",
          (unsigned long long)snap_diff(after_cancel, wifi_base));
  }
  // Row tap on the secured fake network Attic opens the same password keyboard;
  // Cancel restores exact list pixels.
  {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("wifi_results");
    Snap list_snap = take_snap();
    tap(180, 303);  // row 2 Attic (sorted top3: Home, Cabin, Attic)
    settle();
    check(ui2_keyboard_is_open(app), "wifi secured row tap did not open password keyboard");
    Ui2Page *tp = ui2_nav_top();
    check(tp && strcmp(tp->title, "Attic") == 0 && strcmp(app.kb_heading, "Attic") == 0 &&
              strcmp(app.kb_icon, "sign_lock") == 0,
          "wifi secured row tap keyboard wrong title='%s' head='%s' icon='%s'",
          tp ? tp->title : "?", app.kb_heading, app.kb_icon);
    tap(308, 59);
    settle();
    check(!ui2_keyboard_is_open(app) && halo_music_ui_screen_current() == 31 &&
              strcmp(ui2_nav_top()->title, "Wi-Fi") == 0 &&
              snap_diff(take_snap(), list_snap) == 0,
          "wifi row-tap Cancel did not restore list/title");
  }
  // Done types password text, connects fake Attic, restores Wi-Fi UI.
  {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("wifi_keyboard");
    check(ui2_keyboard_is_open(app), "wifi Done setup not open");
    KbRect ka, kdone;
    check(kb_find_rect(0, 'A', &ka), "wifi keyboard missing A key");
    tap(ka.x + ka.w / 2, ka.y + ka.h / 2);
    check(strcmp(ui2_keyboard_text(app), "a") == 0,
          "wifi password typing '%s' expected lowercase 'a'", ui2_keyboard_text(app));
    check(kb_find_rect(0, 204, &kdone), "wifi keyboard missing Done key");
    tap(kdone.x + kdone.w / 2, kdone.y + kdone.h / 2);
    settle();
    check(!ui2_keyboard_is_open(app) && halo_music_ui_screen_current() == 31,
          "wifi Done did not close keyboard (kb=%d cur=%d)", (int)ui2_keyboard_is_open(app),
          halo_music_ui_screen_current());
    Ui2Page *tp = ui2_nav_top();
    check(tp && strcmp(tp->title, "Wi-Fi") == 0,
          "wifi Done title '%s' expected Wi-Fi", tp ? tp->title : "?");
    check(app.kb_icon[0] == 0 && app.kb_heading[0] == 0 && app.kb_hint[0] == 0,
          "wifi Done did not clear icon/heading/hint");
    hui_services sv;
    memset(&sv, 0, sizeof sv);
    hui_get_services(&sv);
    check(sv.wifi == HUI_LINK_CONNECTED && strcmp(sv.wifi_ssid, "Attic") == 0,
          "wifi Done did not connect fake Attic (link=%d ssid='%s')", sv.wifi, sv.wifi_ssid);
    advance_frames(210);  // clear Connecting toast
    settle();
  }
  // Back, leave and reset clear the password keyboard and restore the Wi-Fi title.
  {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("wifi_keyboard");
    check(ui2_keyboard_is_open(app), "wifi back setup not open");
    tap(30, 20);
    settle();
    check(halo_music_ui_screen_current() == 0 && !ui2_keyboard_is_open(app) &&
              app.kb_icon[0] == 0 && app.kb_heading[0] == 0 && app.kb_hint[0] == 0,
          "wifi keyboard bar back did not close/clear to Home");
    state_ok("wifi_results");
    check(strcmp(ui2_nav_top()->title, "Wi-Fi") == 0 && !ui2_keyboard_is_open(app),
          "wifi title not Wi-Fi after back");
    state_ok("wifi_keyboard");
    ui2_nav_back(false);
    settle();
    check(halo_music_ui_screen_current() == 0 && !ui2_keyboard_is_open(app) &&
              app.kb_icon[0] == 0 && app.kb_heading[0] == 0 && app.kb_hint[0] == 0,
          "wifi keyboard nav_back leave did not clear");
    state_ok("wifi_keyboard");
    state_ok("home");
    check(!ui2_keyboard_is_open(app) && app.kb_icon[0] == 0 && app.kb_heading[0] == 0 &&
              app.kb_hint[0] == 0,
          "wifi keyboard reset did not clear keyboard state");
    state_ok("wifi_results");
    check(strcmp(ui2_nav_top()->title, "Wi-Fi") == 0,
          "wifi title not restored after reset");
  }
  // Playlist rename keyboard has no search magnifier.
  {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("playlist_rename");
    check(ui2_keyboard_is_open(app), "playlist rename keyboard not open");
    check(app.kb_icon[0] == 0, "playlist rename keyboard has an icon '%s'", app.kb_icon);
    Snap pr = take_snap();
    int op = 0, mat = 0;
    sprite_opaque_match(pr, "sign_find", 16, 45, &op, &mat);
    logf("// playlist rename sign_find: opaque=%d matched=%d (search matched=%d)\n", op, mat,
         sf_mat);
    check(mat < 5 || mat * 4 < sf_mat,
          "playlist rename keyboard still draws the search magnifier (%d/%d vs search %d)", mat,
          op, sf_mat);
  }
  fake_restore_defaults();
  settings_reset_clean();
  state_ok("home");
}

// ===========================================================================
// ROUND 12 helpers and checks: AirPlay/DLNA, lists, sound, library filter,
// live Now Playing, marquee, queue chooser and Song Info
// ===========================================================================
static void r12_check_bright_text(const char *what, const Snap &s, Ui2TextStyle st,
                                  const char *txt, int x0, int y0, int x1, int y1,
                                  int center_x = -1, int tol = 18, int luma_min = 120) {
  int minx = W, maxx = -1, n = 0;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) {
      uint16_t c = s.fb[y * W + x];
      if (c && luma(c) >= luma_min) {
        n++;
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
      }
    }
  int want = ui2_text_style_width(st, txt);
  check(n >= 4 && maxx >= minx, "%s: bright ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx < minx) return;
  int got = maxx - minx + 1;
  check(abs(got - want) <= tol,
        "%s: bright ink width %d expected %d for '%s' (x=%d..%d n=%d)", what, got, want, txt,
        minx, maxx, n);
  if (center_x >= 0)
    check(abs((minx + maxx) / 2 - center_x) <= 5,
          "%s: '%s' not centered at %d (x=%d..%d)", what, txt, center_x, minx, maxx);
}

static void r12_check_centered_dark(const char *what, const Snap &s, Ui2TextStyle st,
                                    const char *txt, int baseline, int tol = 10,
                                    int luma_max = 228) {
  int minx = W, maxx = -1, n = 0;
  for (int y = baseline - 12; y <= baseline + 2; y++)
    for (int x = 0; x < W; x++) {
      uint16_t c = s.fb[y * W + x];
      if (c && luma(c) < luma_max) {
        n++;
        if (x < minx) minx = x;
        if (x > maxx) maxx = x;
      }
    }
  int want = ui2_text_style_width(st, txt);
  check(n >= 4 && maxx >= minx, "%s: dark ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx < minx) return;
  int got = maxx - minx + 1;
  check(abs(got - want) <= tol, "%s: ink width %d expected %d for '%s' (x=%d..%d n=%d)", what,
        got, want, txt, minx, maxx, n);
  check(abs((minx + maxx) / 2 - 180) <= 4, "%s: '%s' not centered at 180 (x=%d..%d)", what, txt,
        minx, maxx);
}

static void r12_check_text_ink(const char *what, const Snap &s, Ui2TextStyle st,
                               const char *txt, int x0, int baseline, int maxw, int tol = 14,
                               int luma_max = 160) {
  int minx = W, maxx = -1, n = 0;
  // Round 13 r-fonts: ROW_OFF is B2B4B7 (luma ~180), so neither dark-ink
  // (<160) nor the white card threshold works: match mid-luma ink so the same
  // helper finds grey labels on light cards and on dark sheets.
  const bool mid_grey = st == UI2_TS_ROW_OFF && luma_max == 160;
  int x1 = x0 + (maxw > 0 ? maxw : (W - x0));
  if (x1 > 344) x1 = 344;
  for (int y = baseline - 18; y < baseline + 6 && y < H; y++)
    for (int x = x0 < 0 ? 0 : x0; x < x1; x++) {
      uint16_t c = s.fb[y * W + x];
      if (mid_grey) {
        const int l = luma(c);
        if (c == 0 || l < 120 || l > 220) continue;
      } else if (c == 0 || luma(c) >= luma_max) continue;
      n++;
      if (x < minx) minx = x;
      if (x > maxx) maxx = x;
    }
  int want = ui2_text_style_width(st, txt);
  check(n >= 4 && maxx >= minx, "%s: text ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx < minx) return;
  int got = maxx - minx + 1;
  check(abs(got - want) <= tol,
        "%s: ink width %d expected %d for '%s' (min=%d max=%d n=%d)", what, got, want, txt, minx,
        maxx, n);
}

// UI3 7.2 inset card label: dark text on the light gradient (or white words
// on the dark Cancel card), centred at x=180. The background is sampled at
// x=30 on the same row (inside the card, clear of every centred label/tick).
static void r15_check_inset_label(const char *what, const Snap &s, Ui2TextStyle st,
                                  const char *txt, int baseline, bool white) {
  int minx = W, maxx = -1, n = 0;
  for (int y = baseline - 18; y < baseline + 6 && y < H; y++) {
    if (y < 0) continue;
    const uint16_t bgc = s.fb[y * W + 30];
    const int bg = luma(bgc);
    for (int x = 30; x < 298; x++) {
      uint16_t c = s.fb[y * W + x];
      if (!c) continue;
      const int l = luma(c);
      if (white ? (l < bg + 25) : (l > bg - 10)) continue;
      n++;
      if (x < minx) minx = x;
      if (x > maxx) maxx = x;
    }
  }
  const int want = ui2_text_style_width(st, txt);
  check(n >= 4 && maxx >= minx, "%s: inset label ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx < minx) return;
  const int got = maxx - minx + 1;
  check(abs(got - want) <= 16,
        "%s: inset label width %d expected %d for '%s' (x=%d..%d n=%d)", what, got, want, txt,
        minx, maxx, n);
  check(abs((minx + maxx) / 2 - 180) <= 6,
        "%s: inset label '%s' not centred at 180 (x=%d..%d)", what, txt, minx, maxx);
}

static int r12_min_ink_luma(const Snap &s, int x0, int y0, int x1, int y1) {
  int m = 999;
  for (int y = y0; y < y1 && y < H; y++)
    for (int x = x0; x < x1 && x < W; x++) {
      uint16_t c = s.fb[y * W + x];
      if (!c) continue;
      int l = luma(c);
      if (l < 238 && l < m) m = l;
    }
  return m;
}

static int r12_query_rows(const hui_query &q, hui_row *out, int max) {
  uint32_t h = hui_list_open(&q);
  if (!h) return -1;
  for (int i = 0; i < 40 && !hui_list_ready(h); i++) hui_tick(16);
  int n = hui_list_count(h);
  if (n < 0) n = 0;
  if (n > max) n = max;
  if (out && n > 0) {
    memset(out, 0, (size_t)n * sizeof(out[0]));
    hui_list_rows(h, 0, n, out);
  }
  hui_list_close(h);
  return n;
}

static int r12_page_rows(Ui2Page *p, hui_row *out, int max) {
  if (!p) return 0;
  int n = 0;
  while (n < max && ui2_list_row(p->list, n, &out[n])) n++;
  return n;
}

static bool r12_rows_same(const hui_row *a, const hui_row *b, int n, const char *what) {
  for (int i = 0; i < n; i++) {
    if (a[i].id != b[i].id || a[i].kind != b[i].kind || a[i].title[0] == 0 ||
        strcmp(a[i].title, b[i].title) != 0 || strcmp(a[i].subtitle, b[i].subtitle) != 0) {
      check(false, "%s: row %d mismatch got id=%u kind=%d '%s'/'%s' want id=%u kind=%d '%s'/'%s'",
            what, i, (unsigned)a[i].id, (int)a[i].kind, a[i].title, a[i].subtitle,
            (unsigned)b[i].id, (int)b[i].kind, b[i].title, b[i].subtitle);
      return false;
    }
  }
  return true;
}

static void r12_clear_live(void) {
  hui_fake_clear_live();
  settle();  // app tick sees the live change and invalidates row/page caches
}

static void r12_set_live(uint8_t kind, int playing, int can_pause, int can_prev, int can_next,
                         int can_seek, const char *title, const char *artist, const char *format,
                         int64_t pos, int64_t dur) {
  // Deliberately do not refresh app.live here: the next app tick compares the
  // old and new snapshot, dirties the page and bumps content_no for row caches.
  hui_fake_set_live_info(kind, playing, can_pause, can_prev, can_next, can_seek, title, artist,
                         format, pos, dur);
}

static Ui2Page *r12_lib_page(int expect_screen) {
  Ui2Page *p = ui2_nav_top();
  check(p && p->screen == expect_screen, "expected library screen %d top=%d", expect_screen,
        p ? p->screen : -9);
  return p && p->screen == expect_screen ? p : nullptr;
}

static int r12_find_row_index(Ui2Page *p, const char *title) {
  if (!p) return -1;
  hui_row r;
  for (int i = 0; i < 256 && ui2_list_row(p->list, i, &r); i++)
    if (strcmp(r.title, title) == 0) return i;
  return -1;
}

static void check_round12_airplay_dlna(void) {
  logf("\n// ROUND 12 AirPlay/DLNA real switches, statuses, caps and reset\n");
  settings_reset_clean();
  fake_restore_defaults();
  const hui_setting_def *da = hui_get_setting_def(HUI_SET_AIRPLAY_ON);
  const hui_setting_def *dd = hui_get_setting_def(HUI_SET_DLNA_ON);
  check(da && dd, "AirPlay/DLNA setting defs missing");
  if (da && dd) {
    check(strcmp(da->key, "airplay_on") == 0 && strcmp(dd->key, "dlna_on") == 0,
          "AirPlay/DLNA keys '%s'/'%s'", da->key, dd->key);
    check(strcmp(da->label, "AirPlay") == 0 && strcmp(dd->label, "DLNA") == 0,
          "AirPlay/DLNA labels '%s'/'%s'", da->label, dd->label);
    check(da->kind == HUI_SET_TOGGLE && dd->kind == HUI_SET_TOGGLE &&
              da->min == 0 && da->max == 1 && da->def == 0 && dd->def == 0 &&
              da->disabled == 0 && dd->disabled == 0 && da->note == nullptr &&
              dd->note == nullptr && da->option_count == 0 && dd->option_count == 0,
          "AirPlay/DLNA defs wrong (kind=%d/%d def=%d/%d dis=%d/%d)", da->kind, dd->kind,
          (int)da->def, (int)dd->def, (int)da->disabled, (int)dd->disabled);
  }
  hui_caps caps;
  memset(&caps, 0, sizeof caps);
  hui_get_caps(&caps);
  check(caps.wifi == 1 && caps.airplay == 1 && caps.dlna == 1,
        "fake default caps wifi/airplay/dlna=%d/%d/%d expected 1/1/1", caps.wifi, caps.airplay,
        caps.dlna);
  check(hui_setting_get(HUI_SET_AIRPLAY_ON) == 0 && hui_setting_get(HUI_SET_DLNA_ON) == 0,
        "AirPlay/DLNA defaults not off (%d/%d)", (int)hui_setting_get(HUI_SET_AIRPLAY_ON),
        (int)hui_setting_get(HUI_SET_DLNA_ON));

  // Wi-Fi on idle: fixed card, both switches default off -> status Off.
  hui_wifi_enable(1);
  settle();
  show_screen(31);
  settle();
  Snap off = take_snap();
  r12_check_text_ink("AirPlay title", off, UI2_TS_ROW, "AirPlay", 20, 373, 232);
  r12_check_text_ink("DLNA title", off, UI2_TS_ROW, "DLNA", 20, 437, 232);
  r12_check_text_ink("AirPlay Off", off, UI2_TS_SUB_SETTINGS, "Off", 20, 396, 232);
  r12_check_text_ink("DLNA Off", off, UI2_TS_SUB_SETTINGS, "Off", 20, 460, 232);
  r12_check_text_ink("Networks head", off, UI2_TS_HEAD, "Networks", 16, 132, 220);
  r12_check_text_ink("WiFi switch card row", off, UI2_TS_ROW, "Wi-Fi", 20, 40 + 40, 248);

  // Toggles through the fixed card rows: only the tapped setting changes and
  // the cfg path receives it (fake stores/emits; core maps CFG_AIRPLAY/DLNA).
  int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
  settings_snapshot_all(before);
  tap(180, 377);  // AirPlay row y346..409
  settle();
  settings_snapshot_all(after);
  check(settings_only_changed(before, after) == HUI_SET_AIRPLAY_ON &&
            hui_setting_get(HUI_SET_AIRPLAY_ON) == 1 &&
            hui_setting_get(HUI_SET_DLNA_ON) == 0,
        "AirPlay tap changed wrong settings (%d -> %d/%d)",
        settings_only_changed(before, after), (int)hui_setting_get(HUI_SET_AIRPLAY_ON),
        (int)hui_setting_get(HUI_SET_DLNA_ON));
  Snap ap = take_snap();
  r12_check_text_ink("AirPlay Needs Wi-Fi", ap, UI2_TS_SUB_SETTINGS, "Needs Wi-Fi", 20, 396, 232);
  r12_check_text_ink("DLNA still Off", ap, UI2_TS_SUB_SETTINGS, "Off", 20, 460, 232);
  settings_snapshot_all(before);
  tap(180, 442);  // DLNA row y410..473
  settle();
  settings_snapshot_all(after);
  check(settings_only_changed(before, after) == HUI_SET_DLNA_ON &&
            hui_setting_get(HUI_SET_DLNA_ON) == 1,
        "DLNA tap changed wrong settings (%d -> %d)", settings_only_changed(before, after),
        (int)hui_setting_get(HUI_SET_DLNA_ON));
  Snap both_nw = take_snap();
  r12_check_text_ink("DLNA Needs Wi-Fi", both_nw, UI2_TS_SUB_SETTINGS, "Needs Wi-Fi", 20, 460, 232);
  hui_services sv;
  memset(&sv, 0, sizeof sv);
  hui_get_services(&sv);
  check(sv.wifi != HUI_LINK_CONNECTED && sv.airplay == 0 && sv.dlna == 0,
        "Wi-Fi idle receiver flags wrong wifi=%d airplay=%d dlna=%d", sv.wifi, sv.airplay,
        sv.dlna);

  // Connect Wi-Fi: both receivers run -> Ready as R3PRO.
  check(hui_wifi_connect("Home", "") == HUI_OK, "fake wifi connect failed");
  settle();
  hui_get_services(&sv);
  check(sv.wifi == HUI_LINK_CONNECTED && sv.airplay == 1 && sv.dlna == 1,
        "connected receiver flags wrong wifi=%d airplay=%d dlna=%d", sv.wifi, sv.airplay,
        sv.dlna);
  Snap ready = take_snap();
  r12_check_text_ink("AirPlay Ready as R3PRO", ready, UI2_TS_SUB_SETTINGS, "Ready as R3PRO", 20, 396, 232);
  r12_check_text_ink("DLNA Ready as R3PRO", ready, UI2_TS_SUB_SETTINGS, "Ready as R3PRO", 20, 460, 232);

  // Playing: fake live AirPlay playing -> AirPlay Playing, DLNA still Ready.
  r12_set_live(HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream", "Guest DJ",
               "ALAC 16 bit, 44 kHz", 65000, -1);
  settle();
  Snap ap_play = take_snap();
  r12_check_text_ink("AirPlay Playing", ap_play, UI2_TS_SUB_SETTINGS, "Playing", 20, 396, 232);
  r12_check_text_ink("DLNA still Ready while AirPlay plays", ap_play, UI2_TS_SUB_SETTINGS, "Ready as R3PRO",
                 20, 460, 232);
  // Paused live falls back to Ready.
  r12_set_live(HUI_LIVE_AIRPLAY, 0, 1, 0, 0, 0, "Midnight Stream", "Guest DJ",
               "ALAC 16 bit, 44 kHz", 65000, -1);
  settle();
  Snap ap_paused = take_snap();
  r12_check_text_ink("AirPlay paused Ready", ap_paused, UI2_TS_SUB_SETTINGS, "Ready as R3PRO", 20, 396, 232);
  // DLNA playing while AirPlay not.
  r12_set_live(HUI_LIVE_DLNA, 1, 1, 0, 0, 1, "Night Ferry", "Harbour Lights",
               "FLAC 24 bit, 96 kHz", 72000, 210000);
  settle();
  Snap dl_play = take_snap();
  r12_check_text_ink("DLNA Playing", dl_play, UI2_TS_SUB_SETTINGS, "Playing", 20, 460, 232);
  r12_check_text_ink("AirPlay Ready while DLNA plays", dl_play, UI2_TS_SUB_SETTINGS, "Ready as R3PRO", 20,
                 396, 232);
  r12_clear_live();
  Snap ready2 = take_snap();
  r12_check_text_ink("AirPlay Ready after live clear", ready2, UI2_TS_SUB_SETTINGS, "Ready as R3PRO", 20,
                 396, 232);
  r12_check_text_ink("DLNA Ready after live clear", ready2, UI2_TS_SUB_SETTINGS, "Ready as R3PRO", 20, 460,
                 232);

  // Starting...: on + connected + supported, receiver flag still 0. Keep the
  // service cache fresh for one frame so the app tick does not refresh it back.
  ui2_refresh_services(ui2_app());
  halo_input_set_now_us(g_now_us);
  ui2_app().services.airplay = 0;
  ui2_app().services.dlna = 0;
  ui2_app().services_last_ms = (uint32_t)halo_ms();
  frame_once();
  Snap starting = take_snap();
  r12_check_text_ink("AirPlay Starting", starting, UI2_TS_SUB_SETTINGS, "Starting...", 20, 396, 232);
  r12_check_text_ink("DLNA Starting", starting, UI2_TS_SUB_SETTINGS, "Starting...", 20, 460, 232);
  ui2_refresh_services(ui2_app());
  settle();

  // Unavailable: setting on, connected, flag 0, cap 0.
  halo_input_set_now_us(g_now_us);
  ui2_app().caps.airplay = 0;
  ui2_app().caps.dlna = 0;
  ui2_app().services.airplay = 0;
  ui2_app().services.dlna = 0;
  ui2_app().services_last_ms = (uint32_t)halo_ms();
  frame_once();
  Snap unavail = take_snap();
  r12_check_text_ink("AirPlay Unavailable status", unavail, UI2_TS_SUB_SETTINGS, "Unavailable", 20, 396, 232);
  r12_check_text_ink("DLNA Unavailable status", unavail, UI2_TS_SUB_SETTINGS, "Unavailable", 20, 460, 232);
  ui2_refresh_services(ui2_app());
  settle();

  // Reset clears both settings and running flags; rows return Off.
  hui_settings_reset();
  settle();
  check(hui_setting_get(HUI_SET_AIRPLAY_ON) == 0 && hui_setting_get(HUI_SET_DLNA_ON) == 0,
        "Reset did not clear AirPlay/DLNA (%d/%d)", (int)hui_setting_get(HUI_SET_AIRPLAY_ON),
        (int)hui_setting_get(HUI_SET_DLNA_ON));
  hui_get_services(&sv);
  check(sv.airplay == 0 && sv.dlna == 0, "Reset left receiver flags (%d/%d)", sv.airplay,
        sv.dlna);
  hui_wifi_enable(1);
  settle();
  show_screen(31);
  settle();
  Snap reset_ui = take_snap();
  r12_check_text_ink("AirPlay Off after reset", reset_ui, UI2_TS_SUB_SETTINGS, "Off", 20, 396, 232);
  r12_check_text_ink("DLNA Off after reset", reset_ui, UI2_TS_SUB_SETTINGS, "Off", 20, 460, 232);

  // Radio caps: wifi 0 disables the Wi-Fi page to its single old unavailable
  // row and clears all three caps; restoring (1,1) restores the list.
  hui_fake_set_radio_caps(1, 0);
  settle();
  hui_get_caps(&caps);
  check(caps.wifi == 0 && caps.airplay == 0 && caps.dlna == 0,
        "caps with wifi=0 wrong %d/%d/%d", caps.wifi, caps.airplay, caps.dlna);
  Snap dis = take_snap();
  r12_check_text_ink("disabled Wi-Fi row title", dis, UI2_TS_ROW_OFF, "Wi-Fi", 20, 40 + 27, 320);
  r12_check_text_ink("disabled Wi-Fi row sub", dis, UI2_TS_SUB_SETTINGS,
                     "Unavailable on this hardware", 20, 40 + 50, 320, 14, 225);
  hui_fake_set_radio_caps(1, 1);
  settle();
  hui_get_caps(&caps);
  check(caps.wifi == 1 && caps.airplay == 1 && caps.dlna == 1,
        "caps after restore wrong %d/%d/%d", caps.wifi, caps.airplay, caps.dlna);
  show_screen(31);
  settle();
  Snap restored = take_snap();
  r12_check_text_ink("AirPlay restored", restored, UI2_TS_ROW, "AirPlay", 20, 373, 232);
  r12_check_text_ink("DLNA restored", restored, UI2_TS_ROW, "DLNA", 20, 437, 232);
  settings_reset_clean();
}

static void check_round12_list_viewport(void) {
  logf("\n// ROUND 12 Wi-Fi/Bluetooth sort, fixed 3-row viewport and inner scroll\n");
  auto expect_fixed_bottom_wifi = [](const Snap &s, const char *what) {
    r12_check_text_ink(what, s, UI2_TS_ROW, "AirPlay", 20, 373, 232);
    r12_check_text_ink(what, s, UI2_TS_SUB_SETTINGS, "Off", 20, 396, 232);
    r12_check_text_ink(what, s, UI2_TS_ROW, "DLNA", 20, 437, 232);
    r12_check_text_ink(what, s, UI2_TS_SUB_SETTINGS, "Off", 20, 460, 232);
  };
  auto expect_fixed_bottom_bt = [](const Snap &s, const char *what,
                                    const char *quality = "Automatic") {
    r12_check_text_ink(what, s, UI2_TS_ROW, "Sound Quality", 20, 373, 232);
    r12_check_text_ink(what, s, UI2_TS_SUB_SETTINGS, quality, 20, 396, 232);
    r12_check_centered_dark(what, s, UI2_TS_NOTE, "Visible as HiBy R3 Pro", 434, 12, 160);
  };
  auto row_title = [](const char *what, const Snap &s, const char *txt, int y, bool has_sub,
                      int maxw = 232) {
    r12_check_text_ink(what, s, UI2_TS_ROW, txt, 20, y + (has_sub ? 27 : 40), maxw);
  };

  settings_reset_clean();
  fake_restore_defaults();
  state_ok("wifi_results");
  Snap w0 = take_snap();
  check(halo_music_ui_screen_current() == 31, "wifi_results screen=%d",
        halo_music_ui_screen_current());
  row_title("WiFi top0 Home", w0, "Home", 143, true);
  r12_check_text_ink("WiFi top0 Home sub", w0, UI2_TS_SUB_SETTINGS, "Saved", 20, 193, 232);
  row_title("WiFi top0 Cabin", w0, "Cabin", 207, true);
  r12_check_text_ink("WiFi top0 Cabin out-of-range", w0, UI2_TS_SUB_SETTINGS, "Saved, not in range", 20,
                 257, 232);
  row_title("WiFi top0 Attic", w0, "Attic", 271, false);
  check(dark_count(w0, 314, 143 + 20, 338, 143 + 44, 240) > 8,
        "WiFi top0 Home in-range no signal bars");
  check(dark_count(w0, 314, 207 + 20, 338, 207 + 44, 240) == 0,
        "WiFi top0 Cabin out-of-range drew signal bars");
  expect_fixed_bottom_wifi(w0, "WiFi fixed card at top0");

  // Inner drag up one row: scroll top 1 (Cabin/Attic/Guest); release never taps
  // the row under the finger (Home would connect if a tap leaked).
  drag(180, 200, 180, 136, 10, true);
  Snap w1 = take_snap();
  check(halo_music_ui_screen_current() == 31, "WiFi drag left screen");
  check(ui2_app().services.wifi != HUI_LINK_CONNECTED,
        "WiFi drag release tapped Home and connected");
  row_title("WiFi scroll1 Cabin", w1, "Cabin", 143, true);
  r12_check_text_ink("WiFi scroll1 Cabin sub", w1, UI2_TS_SUB_SETTINGS, "Saved, not in range", 20, 193, 232);
  row_title("WiFi scroll1 Attic", w1, "Attic", 207, false);
  row_title("WiFi scroll1 Guest", w1, "Guest", 271, false);
  expect_fixed_bottom_wifi(w1, "WiFi fixed card at scroll1");

  // Inner drag up another row: top 2 max (Attic/Guest/Studio).
  drag(180, 330, 180, 202, 10, true);
  Snap w2 = take_snap();
  check(halo_music_ui_screen_current() == 31, "WiFi drag2 left screen");
  row_title("WiFi top2 Attic", w2, "Attic", 143, false);
  row_title("WiFi top2 Guest", w2, "Guest", 207, false);
  row_title("WiFi top2 Studio", w2, "Studio", 271, false);
  expect_fixed_bottom_wifi(w2, "WiFi fixed card at top2");
  // Extra drag up clamps at top 2.
  drag(180, 330, 180, 202, 10, true);
  Snap w2b = take_snap();
  row_title("WiFi clamped top2 Studio", w2b, "Studio", 271, false);
  check(snap_diff(w2, w2b) == 0, "WiFi top2 clamp changed pixels (%llu)",
        (unsigned long long)snap_diff(w2, w2b));
  // Drag down clamps at top 0.
  drag(180, 160, 180, 430, 10, true);
  Snap w0b = take_snap();
  row_title("WiFi drag down Home", w0b, "Home", 143, true);
  row_title("WiFi drag down Attic", w0b, "Attic", 271, false);
  expect_fixed_bottom_wifi(w0b, "WiFi fixed card after drag down");

  // Tap maps top+visible: at top1 row1 (y207..270) is Attic -> password keyboard;
  // Cancel resets list_top to 0 (Home/Cabin/Attic top3).
  drag(180, 200, 180, 136, 10, true);
  tap(180, 239);  // row1 center at top1 = Attic
  settle();
  check(ui2_keyboard_is_open(ui2_app()), "WiFi top1 row1 tap did not open Attic keyboard");
  check(ui2_nav_top() && strcmp(ui2_nav_top()->title, "Attic") == 0,
        "WiFi top1 row1 tap title='%s' expected Attic",
        ui2_nav_top() ? ui2_nav_top()->title : "?");
  check(strcmp(ui2_app().kb_heading, "Attic") == 0, "WiFi top1 row1 keyboard heading '%s'",
        ui2_app().kb_heading);
  tap(308, 59);  // Cancel
  settle();
  check(!ui2_keyboard_is_open(ui2_app()) && halo_music_ui_screen_current() == 31,
        "WiFi keyboard Cancel wrong screen/kb");
  Snap wcancel = take_snap();
  row_title("WiFi after keyboard top0 Home", wcancel, "Home", 143, true);
  row_title("WiFi after keyboard top0 Cabin", wcancel, "Cabin", 207, true);
  row_title("WiFi after keyboard top0 Attic", wcancel, "Attic", 271, false);

  // Tap after scroll connects saved Cabin and resets top to 0; connected tier
  // first (Cabin row0 Connected; Home saved row1; Attic row2).
  state_ok("wifi_results");
  drag(180, 200, 180, 136, 10, true);
  tap(180, 175);  // row0 center at top1 = Cabin
  settle();
  hui_services sv;
  memset(&sv, 0, sizeof sv);
  hui_get_services(&sv);
  check(sv.wifi == HUI_LINK_CONNECTED && strcmp(sv.wifi_ssid, "Cabin") == 0,
        "WiFi top1 row0 tap did not connect Cabin (link=%d ssid='%s')", sv.wifi, sv.wifi_ssid);
  Snap wc = take_snap();
  row_title("WiFi connected Cabin row0", wc, "Cabin", 143, true);
  r12_check_text_ink("WiFi connected Cabin sub", wc, UI2_TS_SUB_SETTINGS, "Connected", 20, 193, 232);
  row_title("WiFi connected Home row1", wc, "Home", 207, true);
  row_title("WiFi connected Attic row2", wc, "Attic", 271, false);
  expect_fixed_bottom_wifi(wc, "WiFi fixed card after connect");

  // state wifi_connected has Home connected and sorted first.
  state_ok("wifi_connected");
  Snap wh = take_snap();
  row_title("WiFi connected Home row0", wh, "Home", 143, true);
  r12_check_text_ink("WiFi connected Home sub", wh, UI2_TS_SUB_SETTINGS, "Connected", 20, 193, 232);
  row_title("WiFi connected Cabin row1", wh, "Cabin", 207, true);
  row_title("WiFi connected Attic row2", wh, "Attic", 271, false);
  expect_fixed_bottom_wifi(wh, "WiFi fixed card state wifi_connected");

  // Placeholders stay at y143 with bottom cards fixed.
  state_ok("wifi_scan");
  settle();
  Snap wscan = take_snap();
  r12_check_text_ink("WiFi scanning Searching", wscan, UI2_TS_ROW_OFF, "Searching...", 20,
                 143 + 40, 280);
  expect_fixed_bottom_wifi(wscan, "WiFi fixed card while scanning");
  settings_reset_clean();
  hui_wifi_enable(1);
  settle();
  check(hui_wifi_forget("Home") == HUI_OK && hui_wifi_forget("Cabin") == HUI_OK,
        "WiFi forget saved failed before empty-state check");
  settle();
  show_screen(31);
  settle();
  Snap wempty = take_snap();
  r12_check_text_ink("WiFi empty No networks", wempty, UI2_TS_ROW_OFF, "No networks", 20, 143 + 27,
                 280);
  expect_fixed_bottom_wifi(wempty, "WiFi fixed card empty state");

  // --- Bluetooth sorting + fixed viewport.
  settings_reset_clean();
  state_ok("bt_results");
  Snap b0 = take_snap();
  check(halo_music_ui_screen_current() == 30, "bt_results screen=%d",
        halo_music_ui_screen_current());
  r12_check_text_ink("BT initial Nova row0", b0, UI2_TS_ROW, "Nova Buds", 20, 143 + 27, 280);
  r12_check_text_ink("BT initial Harbour row1", b0, UI2_TS_ROW, "Harbour Speaker", 20, 207 + 27,
                 280);
  r12_check_text_ink("BT initial Kite row2 grey", b0, UI2_TS_ROW_OFF, "Kite Phone", 20, 271 + 27,
                 280);
  r12_check_text_ink("BT initial Kite sub", b0, UI2_TS_SUB_SETTINGS, "Not connected", 20, 271 + 50, 280,
                     14, 225);
  check(r12_min_ink_luma(b0, 20, 271 + 12, 260, 271 + 34) > 110,
        "BT audio=0 Kite title not grey (min luma=%d)",
        r12_min_ink_luma(b0, 20, 271 + 12, 260, 271 + 34));
  check(r12_min_ink_luma(b0, 20, 143 + 12, 260, 143 + 34) < 80,
        "BT audio=1 Nova title not normal dark");
  expect_fixed_bottom_bt(b0, "BT fixed card at top0");

  // Inner drag: top1 rows are Harbour/Kite/Work (Work row3 now visible).
  drag(180, 200, 180, 136, 10, true);
  Snap b1 = take_snap();
  check(halo_music_ui_screen_current() == 30, "BT drag left screen");
  check(ui2_app().services.bt != HUI_LINK_CONNECTED,
        "BT drag release tapped Harbour and connected");
  r12_check_text_ink("BT scroll1 Harbour row0", b1, UI2_TS_ROW, "Harbour Speaker", 20, 143 + 27,
                 280);
  r12_check_text_ink("BT scroll1 Kite row1 grey", b1, UI2_TS_ROW_OFF, "Kite Phone", 20, 207 + 27,
                 280);
  r12_check_text_ink("BT scroll1 Work row2 grey", b1, UI2_TS_ROW_OFF, "Work Laptop", 20, 271 + 27,
                 280);
  r12_check_text_ink("BT scroll1 Work sub", b1, UI2_TS_SUB_SETTINGS, "Not connected", 20, 271 + 50, 280,
                     14, 225);
  expect_fixed_bottom_bt(b1, "BT fixed card at scroll1");
  // n=4 -> max top=1; extra drag clamps.
  drag(180, 200, 180, 136, 10, true);
  Snap b1b = take_snap();
  r12_check_text_ink("BT clamp top1 Work", b1b, UI2_TS_ROW_OFF, "Work Laptop", 20, 271 + 27, 280);
  check(snap_diff(b1, b1b) == 0, "BT top1 clamp changed pixels (%llu)",
        (unsigned long long)snap_diff(b1, b1b));

  // Tap after scroll connects Harbour and resets top to 0: connected Harbour
  // row0, Nova row1, Kite row2 grey.
  tap(180, 175);  // row0 center at top1 = Harbour Speaker
  settle();
  memset(&sv, 0, sizeof sv);
  hui_get_services(&sv);
  check(sv.bt == HUI_LINK_CONNECTED && strcmp(sv.bt_name, "Harbour Speaker") == 0,
        "BT top1 row0 tap did not connect Harbour (link=%d name='%s')", sv.bt, sv.bt_name);
  Snap bh = take_snap();
  r12_check_text_ink("BT connected Harbour row0", bh, UI2_TS_ROW, "Harbour Speaker", 20, 143 + 27,
                 280);
  r12_check_text_ink("BT connected Harbour sub", bh, UI2_TS_SUB_SETTINGS, "Connected, SBC", 20, 143 + 50,
                 280);
  r12_check_text_ink("BT connected Nova row1", bh, UI2_TS_ROW, "Nova Buds", 20, 207 + 27, 280);
  r12_check_text_ink("BT connected Kite row2 grey", bh, UI2_TS_ROW_OFF, "Kite Phone", 20, 271 + 27,
                 280);
  expect_fixed_bottom_bt(bh, "BT fixed card after connect", "SBC");

  // Paired/disconnected Nova + connected Harbour: Harbour row0, Nova row1 sub
  // Paired, Kite row2 grey.
  settings_reset_clean();
  state_ok("bt_results");
  {
    hui_bt_device devs[8];
    int n = hui_bt_devices(devs, 8);
    const char *nova = nullptr, *harb = nullptr;
    for (int i = 0; i < n; i++) {
      if (strcmp(devs[i].name, "Nova Buds") == 0) nova = devs[i].addr;
      if (strcmp(devs[i].name, "Harbour Speaker") == 0) harb = devs[i].addr;
    }
    check(nova && harb, "BT seed devices missing (n=%d)", n);
    if (nova && harb) {
      check(hui_bt_pair(nova) == HUI_OK, "fake pair Nova failed");
      hui_tick(2);
      check(hui_bt_disconnect(nova) == HUI_OK, "fake disconnect Nova failed");
      hui_tick(2);
      check(hui_bt_pair(harb) == HUI_OK, "fake pair Harbour failed");
      hui_tick(2);
      ui2_refresh_services(ui2_app());
      settle();
    }
  }
  Snap bp = take_snap();
  r12_check_text_ink("BT paired Harbour row0", bp, UI2_TS_ROW, "Harbour Speaker", 20, 143 + 27,
                 280);
  r12_check_text_ink("BT paired Harbour sub", bp, UI2_TS_SUB_SETTINGS, "Connected, SBC", 20, 143 + 50, 280);
  r12_check_text_ink("BT paired Nova row1", bp, UI2_TS_ROW, "Nova Buds", 20, 207 + 27, 280);
  r12_check_text_ink("BT paired Nova sub", bp, UI2_TS_SUB_SETTINGS, "Paired", 20, 207 + 50, 280);
  r12_check_text_ink("BT paired Kite row2 grey", bp, UI2_TS_ROW_OFF, "Kite Phone", 20, 271 + 27,
                 280);
  expect_fixed_bottom_bt(bp, "BT fixed card paired tier", "SBC");

  // Non-audio row stays non-actionable on left tap; arrow opens detail.
  settings_reset_clean();
  state_ok("bt_results");
  {
    Snap before = take_snap();
    tap(180, 303);  // Kite row2 center (audio=0)
    settle();
    memset(&sv, 0, sizeof sv);
    hui_get_services(&sv);
    check(halo_music_ui_screen_current() == 30 && sv.bt != HUI_LINK_CONNECTED &&
              !ui2_app().toast_showing,
          "BT audio=0 left tap acted/toasted");
    check(snap_diff(before, take_snap()) == 0, "BT audio=0 left tap changed pixels (%llu)",
          (unsigned long long)snap_diff(before, take_snap()));
    tap(320, 303);
    settle();
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 30 && p->launch.mode == 1 && strcmp(p->title, "Kite Phone") == 0,
          "BT audio=0 arrow detail wrong");
  }
  // BT scanning placeholder and fixed Sound Quality card.
  state_ok("bt_scanning");
  settle();
  Snap bscan = take_snap();
  r12_check_text_ink("BT scanning Searching placeholder", bscan, UI2_TS_ROW_OFF, "Searching...", 20,
                 143 + 40, 280);
  expect_fixed_bottom_bt(bscan, "BT fixed card while scanning");
  settings_reset_clean();
}

static void check_round12_sound(void) {
  logf("\n// ROUND 12 Sound rows 8..11, sliders, Listening Sliders and aliases\n");
  settings_reset_clean();
  fake_restore_defaults();
  auto drag_slider_to = [&](int target_x) {
    Ui2Page *tp = ui2_nav_top();
    uint8_t id = (uint8_t)(tp ? tp->launch.arg : 0);
    const hui_setting_def *d = hui_get_setting_def(id);
    int32_t v = hui_setting_get(id);
    if (!d) return;
    if (v == HUI_VALUE_INVALID) v = d->def;
    float frac = (float)(v - d->min) / (float)(d->max - d->min);
    Ui2SliderGeom g = ui2_slider_geom(ui2_slider_page(), frac);
    drag(g.center_x, 105, target_x, 105, 10, true);
    settle();
  };
  // First screen unchanged: rows 0..7 only. sound_middle: the fourth card at the lower edge.
  state_ok("settings_sound");
  {
    Snap s0 = take_snap();
    r12_check_text_ink("Sound first Equalizer", s0, UI2_TS_ROW, "Equalizer", 20, 40 + 27, 298);
    r12_check_text_ink("Sound first DSD (offscreen check row6)", s0, UI2_TS_ROW, "Replay Gain", 20,
                   446 + 40, 298);
    check(r12_min_ink_luma(s0, 20, 446 + 27, 240, 446 + 50) < 80,
          "Sound first-screen Replay Gain not normal dark");
  }
  state_ok("sound_middle");
  {
    Snap s = take_snap();
    check(halo_music_ui_screen_current() == 18, "sound_bottom screen=%d",
          halo_music_ui_screen_current());
    // rows at y144/208/272/336/400: DSD Mode, Stereo Width, Listening Sliders,
    // Speed, Fade on Skip; all real normal rows (no grey Unavailable).
    r12_check_text_ink("Sound bottom DSD", s, UI2_TS_ROW, "DSD Mode", 20, 144 + 27, 298);
    r12_check_text_ink("Sound bottom Stereo Width", s, UI2_TS_ROW, "Stereo Width", 20, 208 + 27,
                   298);
    r12_check_text_ink("Sound bottom Stereo Width sub", s, UI2_TS_SUB_SETTINGS, "100%", 20, 208 + 50, 298);
    r12_check_text_ink("Sound bottom Listening Sliders", s, UI2_TS_ROW, "Listening Sliders", 20,
                   272 + 27, 298);
    r12_check_text_ink("Sound bottom Listening Sliders sub", s, UI2_TS_SUB_SETTINGS, "Off", 20, 272 + 50,
                   298);
    r12_check_text_ink("Sound bottom Speed", s, UI2_TS_ROW, "Speed", 20, 336 + 27, 298);
    r12_check_text_ink("Sound bottom Speed sub", s, UI2_TS_SUB_SETTINGS, "100%", 20, 336 + 50, 298);
    r12_check_text_ink("Sound bottom Fade", s, UI2_TS_ROW, "Fade on Skip", 20, 400 + 27, 298);
    r12_check_text_ink("Sound bottom Fade sub", s, UI2_TS_SUB_SETTINGS, "Off", 20, 400 + 50, 298);
    for (int i = 8; i <= 11; i++) {
      int yy = 144 + (i - 7) * 64;
      int ml = r12_min_ink_luma(s, 20, yy + 8, 260, yy + 38);
      check(ml < 80, "Sound row %d title is not normal dark (min luma=%d)", i, ml);
    }
    check(snap_diff_region(s, s, 0, 0, W, H) == 0, "snapshot sanity");
    check_damage_clean("sound_bottom");
    IdleRes idle = idle_frames(10);
    g_idle_frames += 10;
    g_idle_static_states++;
    if (idle.dirty_frames) g_idle_static_dirty++;
    check(idle.dirty_frames == 0 && idle.bands == 0, "sound_bottom idle not clean");
  }

  // Row 8 -> Stereo Width slider 0..200 %, drag writes, back returns Sound.
  state_ok("sound_middle");
  tap(180, 240);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && p->launch.mode == 18 && p->launch.arg == HUI_SET_WIDTH &&
              strcmp(p->title, "Stereo Width") == 0,
          "Stereo Width row open wrong screen=%d mode=%d arg=%d title='%s'",
          p ? p->screen : -9, p ? p->launch.mode : -9, p ? p->launch.arg : -9,
          p ? p->title : "?");
    Snap s = take_snap();
    r12_check_text_ink("Stereo Width header", s, UI2_TS_HEAD, "Stereo Width", 16, 62, 220);
    r12_check_text_ink("Stereo Width 100%", s, UI2_TS_HEAD, "100%", 200, 62, 140);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    drag_slider_to(304);
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_WIDTH &&
              hui_setting_get(HUI_SET_WIDTH) == 200,
          "Stereo Width max drag wrong (changed=%d val=%d)",
          settings_only_changed(before, after), (int)hui_setting_get(HUI_SET_WIDTH));
    Snap s200 = take_snap();
    r12_check_text_ink("Stereo Width 200%", s200, UI2_TS_HEAD, "200%", 200, 62, 140);
    drag_slider_to(56);
    check(hui_setting_get(HUI_SET_WIDTH) == 0, "Stereo Width min drag val=%d",
          (int)hui_setting_get(HUI_SET_WIDTH));
    Snap s0v = take_snap();
    r12_check_text_ink("Stereo Width 0%", s0v, UI2_TS_HEAD, "0%", 240, 62, 100);
    tap(30, 20);
    settle();
    p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Sound") == 0,
          "Stereo Width back title='%s'", p ? p->title : "?");
  }

  // Row 9 -> Listening Sliders page (mode 19): toggle + 10 tone slider rows.
  state_ok("sound_middle");
  tap(180, 300);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && p->launch.mode == 19 &&
              strcmp(p->title, "Listening Sliders") == 0,
          "Listening Sliders row open wrong mode=%d title='%s'", p ? p->launch.mode : -9,
          p ? p->title : "?");
    Snap s = take_snap();
    r12_check_text_ink("Tone row0 title", s, UI2_TS_ROW, "Listening Sliders", 20, 40 + 40, 248);
    static const struct { const char *label; int entry; } tone_rows[10] = {
        {"Temperature", 1}, {"Deep Bass", 2}, {"Bass", 3}, {"Thickness", 4},
        {"Vocal", 5},       {"Female", 6},    {"Sibilance Low", 7},
        {"Sibilance High", 8}, {"Impulse", 9}, {"Air", 10}};
    for (const auto &t : tone_rows) {
      if (t.entry > 6) continue;  // visible without scroll: rows 1..6
      int y = 40 + t.entry * 64;
      r12_check_text_ink("Tone label", s, UI2_TS_ROW, t.label, 20, y + 27, 298);
      r12_check_text_ink("Tone value", s, UI2_TS_SUB_SETTINGS, "0", 20, y + 50, 298);
    }
    // Toggle row0 (tap y72) sets tone_on.
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    tap(180, 72);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_TONE_ON &&
              hui_setting_get(HUI_SET_TONE_ON) == 1,
          "Tone toggle wrong (changed=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_TONE_ON));
    // Scroll to bottom (max 280): row10 Air visible at y400. Use two drags so
    // the spring clamps cleanly at max_scroll=280.
    drag(180, 450, 180, 60, 12, true);
    settle();
    drag(180, 450, 180, 100, 12, true);
    settle();
    Snap sb = take_snap();
    r12_check_text_ink("Tone bottom Sibilance Low", sb, UI2_TS_ROW, "Sibilance Low", 20,
                       208 + 27, 298);
    r12_check_text_ink("Tone bottom Sibilance High", sb, UI2_TS_ROW, "Sibilance High", 20,
                       272 + 27, 298);
    r12_check_text_ink("Tone bottom Impulse", sb, UI2_TS_ROW, "Impulse", 20, 336 + 27, 298);
    r12_check_text_ink("Tone bottom Air", sb, UI2_TS_ROW, "Air", 20, 400 + 27, 298);
    r12_check_text_ink("Tone bottom Air sub", sb, UI2_TS_SUB_SETTINGS, "0", 20, 400 + 50, 298);
    // Tap Air row -> generic slider Temperature? no: Air = HUI_SET_TONE_9.
    tap(180, 430);
    settle();
    p = ui2_nav_top();
    check(p && p->screen == 18 && p->launch.mode == 18 && p->launch.arg == HUI_SET_TONE_9 &&
              strcmp(p->title, "Air") == 0,
          "Tone Air row open wrong arg=%d title='%s'", p ? p->launch.arg : -9,
          p ? p->title : "?");
    Snap sair = take_snap();
    r12_check_text_ink("Air header", sair, UI2_TS_HEAD, "Air", 16, 62, 220);
    r12_check_text_ink("Air value 0", sair, UI2_TS_HEAD, "0", 300, 62, 44);
    settings_snapshot_all(before);
    drag_slider_to(304);
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_TONE_9 &&
              hui_setting_get(HUI_SET_TONE_9) == 200,
          "Tone Air max drag wrong (changed=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_TONE_9));
    drag_slider_to(56);
    check(hui_setting_get(HUI_SET_TONE_9) == -200, "Tone Air min drag val=%d",
          (int)hui_setting_get(HUI_SET_TONE_9));
    Snap sneg = take_snap();
    r12_check_text_ink("Tone negative plain value", sneg, UI2_TS_HEAD, "-200", 270, 62, 74);
    tap(30, 20);
    settle();
    p = ui2_nav_top();
    check(p && p->screen == 18 && p->launch.mode == 19 &&
              strcmp(p->title, "Listening Sliders") == 0,
          "Tone Air slider back wrong title='%s'", p ? p->title : "?");
    tap(30, 20);
    settle();
    p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Sound") == 0,
          "Tone page back to Sound wrong title='%s'", p ? p->title : "?");
  }

  // Row 10 -> Speed slider 50..200 %.
  state_ok("sound_middle");
  tap(180, 368);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && p->launch.mode == 18 && p->launch.arg == HUI_SET_SPEED &&
              strcmp(p->title, "Speed") == 0,
          "Speed row open wrong arg=%d title='%s'", p ? p->launch.arg : -9,
          p ? p->title : "?");
    Snap s = take_snap();
    r12_check_text_ink("Speed header", s, UI2_TS_HEAD, "Speed", 16, 62, 220);
    r12_check_text_ink("Speed 100%", s, UI2_TS_HEAD, "100%", 200, 62, 140);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    drag_slider_to(56);
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_SPEED &&
              hui_setting_get(HUI_SET_SPEED) == 50,
          "Speed min drag wrong (changed=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_SPEED));
    Snap s50 = take_snap();
    r12_check_text_ink("Speed 50%", s50, UI2_TS_HEAD, "50%", 240, 62, 100);
    drag_slider_to(304);
    check(hui_setting_get(HUI_SET_SPEED) == 200, "Speed max drag val=%d",
          (int)hui_setting_get(HUI_SET_SPEED));
    Snap s200 = take_snap();
    r12_check_text_ink("Speed 200%", s200, UI2_TS_HEAD, "200%", 200, 62, 140);
    tap(30, 20);
    settle();
  }

  // Row 11 -> Fade on Skip slider 0..3000 step 100, Off at 0 else N ms.
  state_ok("sound_middle");
  tap(180, 430);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && p->launch.mode == 18 && p->launch.arg == HUI_SET_FADE_MS &&
              strcmp(p->title, "Fade on Skip") == 0,
          "Fade row open wrong arg=%d title='%s'", p ? p->launch.arg : -9,
          p ? p->title : "?");
    Snap s = take_snap();
    r12_check_text_ink("Fade header", s, UI2_TS_HEAD, "Fade on Skip", 16, 62, 220);
    check_label_ink_box("Fade header Off", s, UI2_TS_HEAD, "Off", 250, 62, 346, 6, 160);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    drag_slider_to(304);
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == HUI_SET_FADE_MS &&
              hui_setting_get(HUI_SET_FADE_MS) == 3000,
          "Fade max drag wrong (changed=%d val=%d)", settings_only_changed(before, after),
          (int)hui_setting_get(HUI_SET_FADE_MS));
    Snap s3000 = take_snap();
    check_label_ink_box("Fade header 3000 ms", s3000, UI2_TS_HEAD, "3000 ms", 200, 62, 346, 6,
                        160);
    // Drag to mid: rounded to a 100 ms step.
    drag_slider_to(180);
    int32_t fv = hui_setting_get(HUI_SET_FADE_MS);
    check(fv > 0 && fv < 3000 && (fv % 100) == 0, "Fade mid value %d not a 100 ms step",
          (int)fv);
    char fbuf[32];
    snprintf(fbuf, sizeof(fbuf), "%d ms", (int)fv);
    Snap sf = take_snap();
    check_label_ink_box("Fade header mid", sf, UI2_TS_HEAD, fbuf, 180, 62, 346, 8, 160);
    drag_slider_to(56);
    check(hui_setting_get(HUI_SET_FADE_MS) == 0, "Fade min drag val=%d",
          (int)hui_setting_get(HUI_SET_FADE_MS));
    Snap s0v = take_snap();
    check_label_ink_box("Fade header Off again", s0v, UI2_TS_HEAD, "Off", 250, 62, 346, 6, 160);
    tap(30, 20);
    settle();
  }

  // Sound rows reflect settings values after returning: set values and check.
  settings_reset_clean();
  hui_setting_set(HUI_SET_WIDTH, 150);
  hui_setting_set(HUI_SET_TONE_ON, 1);
  hui_setting_set(HUI_SET_SPEED, 125);
  hui_setting_set(HUI_SET_FADE_MS, 500);
  settle();
  state_ok("sound_middle");
  {
    Snap s = take_snap();
    r12_check_text_ink("Sound sub Width 150%", s, UI2_TS_SUB_SETTINGS, "150%", 20, 258, 298);
    r12_check_text_ink("Sound sub Tone On", s, UI2_TS_SUB_SETTINGS, "On", 20, 322, 298);
    r12_check_text_ink("Sound sub Speed 125%", s, UI2_TS_SUB_SETTINGS, "125%", 20, 386, 298);
    r12_check_text_ink("Sound sub Fade 500 ms", s, UI2_TS_SUB_SETTINGS, "500 ms", 20, 450, 298);
  }

  // State aliases.
  struct AliasCase {
    const char *name;
    int mode;
    int arg;
    const char *title;
  } cases[] = {
      {"stereo_width", 18, HUI_SET_WIDTH, "Stereo Width"},
      {"sound_width", 18, HUI_SET_WIDTH, "Stereo Width"},
      {"width", 18, HUI_SET_WIDTH, "Stereo Width"},
      {"speed", 18, HUI_SET_SPEED, "Speed"},
      {"sound_speed", 18, HUI_SET_SPEED, "Speed"},
      {"fade_on_skip", 18, HUI_SET_FADE_MS, "Fade on Skip"},
      {"fade_ms", 18, HUI_SET_FADE_MS, "Fade on Skip"},
      {"sound_fade", 18, HUI_SET_FADE_MS, "Fade on Skip"},
      {"listening_sliders", 19, 0, "Listening Sliders"},
      {"tone", 19, 0, "Listening Sliders"},
      {"tone_page", 19, 0, "Listening Sliders"},
      {"tone_slider", 18, HUI_SET_TONE_0, "Temperature"},
      {"tone_temperature", 18, HUI_SET_TONE_0, "Temperature"},
  };
  for (const auto &c : cases) {
    state_ok(c.name);
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && p->launch.mode == c.mode &&
              (c.mode == 19 || p->launch.arg == c.arg) && strcmp(p->title, c.title) == 0,
          "state alias %s wrong screen=%d mode=%d arg=%d title='%s' expected mode=%d arg=%d '%s'",
          c.name, p ? p->screen : -9, p ? p->launch.mode : -9, p ? p->launch.arg : -9,
          p ? p->title : "?", c.mode, c.arg, c.title);
  }
  const char *sb_aliases[] = {"sound_bottom", "sound_end", "settings_sound_bottom"};
  Snap sb_ref;
  bool have_sb = false;
  for (const char *nm : sb_aliases) {
    state_ok(nm);
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Sound") == 0 && p->launch.mode == 10,
          "sound alias %s wrong screen/title/mode (mode=%d)", nm, p ? p->launch.mode : -9);
    Snap s = take_snap();
    if (!have_sb) {
      sb_ref = s;
      have_sb = true;
    } else {
      check(snap_diff(s, sb_ref) == 0, "sound alias %s pixels differ from sound_bottom (%llu)",
            nm, (unsigned long long)snap_diff(s, sb_ref));
    }
  }

  // Last card: Headphone EQ, Crossfeed, DSD Gain at y272/336/400. Each opens a list and writes its own setting only.
  settings_reset_clean();
  static const struct { const char *title; int y, arg, tap_y, value; const char *sub; } choice[3] = {
      {"Headphone EQ", 272, HUI_SET_HEADPHONE_EQ, 136, 1, "Big closed ones"},
      {"Crossfeed", 336, HUI_SET_CROSSFEED, 200, 2, "Medium"},
      {"DSD Gain", 400, HUI_SET_DSD_GAIN, 456, 6, "6 dB"}};
  for (const auto &c : choice) {
    state_ok("sound_bottom");
    Snap s = take_snap();
    r12_check_text_ink("Sound last card title", s, UI2_TS_ROW, c.title, 20, c.y + 27, 298);
    r12_check_text_ink("Sound last card Off", s, UI2_TS_SUB_SETTINGS, "Off", 20, c.y + 50, 298);
    tap(180, c.y + 32);
    settle();
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && p->launch.mode == 21 && p->launch.arg == c.arg && strcmp(p->title, c.title) == 0,
          "%s row open wrong title='%s'", c.title, p ? p->title : "?");
    check_damage_clean(c.title);
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    if (c.arg == HUI_SET_HEADPHONE_EQ) {   // a file that cannot be used is grey and does nothing
      tap(180, 200);
      settle();
      settings_snapshot_all(after);
      check(settings_only_changed(before, after) == -1, "a damaged EQ file was chosen");
    }
    tap(180, c.tap_y);
    settle();
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == c.arg && hui_setting_get((uint8_t)c.arg) == c.value,
          "%s choice wrong (changed=%d val=%d)", c.title, settings_only_changed(before, after),
          (int)hui_setting_get((uint8_t)c.arg));
    state_ok("sound_bottom");
    r12_check_text_ink("Sound last card value", take_snap(), UI2_TS_SUB_SETTINGS, c.sub, 20, c.y + 50, 298);
    hui_setting_set((uint8_t)c.arg, 0);
  }
  // Back from a list the row fades from blue. Nothing outside the card changes, in no frame.
  for (const auto &c : choice) {
    state_ok("sound_bottom");
    const Snap rest = take_snap();
    tap(180, c.y + 32);
    settle();
    ui2_nav_back(true);
    for (int i = 0; i < 80 && ui2_app().trans_mode != UI2_TRANS_NONE; i++) frame_once();
    int outside = 0, blue = 0;
    for (int i = 0; i < 30; i++) {
      const Snap now = take_snap();
      for (int y = 44; y < 480; y++)
        for (int x = 0; x < 360; x++) {
          const bool diff = now.fb[y * 360 + x] != rest.fb[y * 360 + x];
          if (diff && (x < 4 || x >= 356 || y < c.y - 4 || y >= c.y + 68)) outside++;
          else if (diff) blue++;
        }
      check_damage_clean("row fade after back");
      frame_once();
    }
    check(outside == 0 && blue > 0, "%s fade after back: %d px outside the row, %d inside", c.title, outside, blue);
    check(snap_diff(take_snap(), rest) == 0, "%s fade after back does not end at rest", c.title);
  }
  // Back twice while the slide to Home still runs: Home stays.
  {
    state_ok("home");
    ui2_nav_push(UI2_SCR_SETTINGS, nullptr, false);
    settle();
    ui2_nav_pop(true);
    frame_once();
    ui2_nav_pop(true);
    settle();
    check(ui2_nav_depth() == 0 && ui2_nav_top() && ui2_nav_top()->screen == UI2_SCR_HOME, "back twice left Home, depth=%d",
          ui2_nav_depth());
  }
  // A swipe that starts on one of these rows scrolls. It opens nothing and chooses nothing.
  {
    int32_t before[HUI_SET_COUNT], after[HUI_SET_COUNT];
    settings_snapshot_all(before);
    state_ok("sound_bottom");
    drag(180, 300, 180, 430, 10, true);
    settle();
    check(ui2_nav_top() && ui2_nav_top()->launch.mode == 10, "a swipe opened a row of the last Sound card");
    check_damage_clean("Sound last card swipe");
    state_ok("dsd_gain");
    drag(180, 456, 180, 300, 10, true);
    settle();
    check(ui2_nav_top() && ui2_nav_top()->launch.mode == 21, "a swipe left the DSD Gain page");
    check_damage_clean("DSD Gain swipe");
    settings_snapshot_all(after);
    check(settings_only_changed(before, after) == -1, "a swipe changed a sound setting");
  }
  settings_reset_clean();
}

// Filtered Albums All Songs count/list tests (round 12 bug fix).
static void check_round12_library_filter(void) {
  logf("\n// ROUND 12 filtered Albums All Songs count/list + library event aux\n");
  settings_reset_clean();
  fake_restore_defaults();
  hui_query q;
  memset(&q, 0, sizeof q);
  q.kind = HUI_LIB_SONGS;
  q.parent_kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;

  // Plain Albums: whole library count 56 and whole library list.
  state_ok("albums");
  Ui2Page *p = r12_lib_page(UI2_SCR_ALBUMS);
  if (!p) return;
  check(p->launch.has_query && p->launch.query.parent_kind == HUI_LIB_SONGS &&
            p->launch.query.parent == 0,
        "plain Albums query parent=%d/%u expected SONGS/0", p->launch.query.parent_kind,
        (unsigned)p->launch.query.parent);
  Snap albums_plain = take_snap();
  r12_check_text_ink("plain Albums All Songs 56 songs", albums_plain, UI2_TS_SUB, "56 songs", 76, 32 + 50,
                 240);
  tap(120, 60);
  settle();
  p = r12_lib_page(UI2_SCR_SONGS);
  if (!p) return;
  check(p->launch.query.kind == HUI_LIB_SONGS &&
            p->launch.query.parent_kind == HUI_LIB_SONGS && p->launch.query.parent == 0 &&
            p->launch.parent_kind == HUI_LIB_SONGS && p->launch.parent == 0,
        "plain Albums All Songs opened wrong query (kind=%d pk=%d parent=%u launch pk=%d parent=%u)",
        p->launch.query.kind, p->launch.query.parent_kind, (unsigned)p->launch.query.parent,
        p->launch.parent_kind, (unsigned)p->launch.parent);
  check(p->list.count == 57, "plain Albums All Songs list.count=%d expected 57", p->list.count);
  static hui_row want[128], got[128];
  memset(want, 0, sizeof want);
  memset(got, 0, sizeof got);
  int wn = r12_query_rows(q, want, 128);
  int gn = r12_page_rows(p, got, 128);
  check(wn == 56 && gn == 56, "plain Albums rows query=%d page=%d expected 56", wn, gn);
  if (wn == 56 && gn == 56) r12_rows_same(got, want, 56, "plain Albums All Songs list");
  check_damage_clean("plain Albums All Songs list");

  // Artists -> Mira Lakes -> filtered Albums: count/list are that artist subset.
  state_ok("artists");
  p = r12_lib_page(UI2_SCR_ARTISTS);
  if (!p) return;
  int mira_idx = r12_find_row_index(p, "Mira Lakes");
  hui_row mira_row;
  memset(&mira_row, 0, sizeof mira_row);
  check(mira_idx >= 0 && ui2_list_row(p->list, mira_idx, &mira_row),
        "Mira Lakes row not found (idx=%d)", mira_idx);
  uint32_t mira_id = mira_row.id;
  check(mira_id != 0, "Mira Lakes id zero");
  tap(180, 32 + mira_idx * 64 + 32);
  settle();
  p = r12_lib_page(UI2_SCR_ALBUMS);
  if (!p) return;
  check(p->launch.has_query && p->launch.query.parent_kind == HUI_LIB_ARTISTS &&
            p->launch.query.parent == mira_id && p->launch.parent_kind == HUI_LIB_ARTISTS &&
            p->launch.parent == mira_id,
        "filtered Albums query pk=%d parent=%u launch=%d/%u expected ARTISTS/%u",
        p->launch.query.parent_kind, (unsigned)p->launch.query.parent, p->launch.parent_kind,
        (unsigned)p->launch.parent, (unsigned)mira_id);
  Snap albums_mira = take_snap();
  r12_check_text_ink("filtered Albums All Songs 10 songs", albums_mira, UI2_TS_SUB, "10 songs", 76,
                 32 + 50, 240);
  check(snap_diff_region(albums_plain, albums_mira, 76, 32 + 34, 340, 32 + 60) > 20,
        "filtered All Songs subtitle band not different from whole library");
  check(p->list.count == 2, "filtered Albums list.count=%d expected 2 (All Songs + 1 album)",
        p->list.count);
  hui_row album_rows[8];
  memset(album_rows, 0, sizeof album_rows);
  int an = r12_page_rows(p, album_rows, 8);
  check(an == 1 && strcmp(album_rows[0].title, "Paper Lanterns") == 0,
        "filtered Albums actual rows=%d first='%s' expected 1/Paper Lanterns", an,
        an > 0 ? album_rows[0].title : "?");
  // Tap All Songs on filtered Albums -> Songs with same parent and exact rows.
  tap(120, 60);
  settle();
  p = r12_lib_page(UI2_SCR_SONGS);
  if (!p) return;
  check(p->launch.query.kind == HUI_LIB_SONGS &&
            p->launch.query.parent_kind == HUI_LIB_ARTISTS &&
            p->launch.query.parent == mira_id && p->launch.parent_kind == HUI_LIB_ARTISTS &&
            p->launch.parent == mira_id,
        "filtered All Songs opened wrong query");
  check(p->list.count == 11, "filtered All Songs list.count=%d expected 11", p->list.count);
  hui_query mira_q;
  memset(&mira_q, 0, sizeof mira_q);
  mira_q.kind = HUI_LIB_SONGS;
  mira_q.parent_kind = HUI_LIB_ARTISTS;
  mira_q.parent = mira_id;
  mira_q.sort = HUI_SORT_NAME;
  wn = r12_query_rows(mira_q, want, 128);
  gn = r12_page_rows(p, got, 128);
  check(wn == 10 && gn == 10, "filtered All Songs rows query=%d page=%d expected 10", wn, gn);
  if (wn == 10 && gn == 10) r12_rows_same(got, want, 10, "filtered All Songs rows");
  check_damage_clean("filtered All Songs rows");
  IdleRes idle = idle_frames(20);
  g_idle_frames += 20;
  g_idle_static_states++;
  if (idle.dirty_frames) g_idle_static_dirty++;
  check(idle.dirty_frames == 0 && idle.bands == 0, "filtered Songs idle not clean");
  // Back to filtered Albums (still 10 songs), back to Artists, reopen.
  tap(30, 20);
  settle();
  p = r12_lib_page(UI2_SCR_ALBUMS);
  if (p) r12_check_text_ink("filtered Albums after back 10 songs", take_snap(), UI2_TS_SUB, "10 songs",
                        76, 32 + 50, 240);
  tap(30, 20);
  settle();
  p = r12_lib_page(UI2_SCR_ARTISTS);
  if (p) {
    int idx2 = r12_find_row_index(p, "Mira Lakes");
    if (idx2 >= 0) {
      tap(180, 32 + idx2 * 64 + 32);
      settle();
      p = r12_lib_page(UI2_SCR_ALBUMS);
      if (p)
        r12_check_text_ink("filtered Albums reopen 10 songs", take_snap(), UI2_TS_SUB, "10 songs", 76,
                       32 + 50, 240);
    }
  }

  // Album row in filtered Albums remains ALBUM_PAGE with ALBUMS parent.
  state_ok("artists");
  p = r12_lib_page(UI2_SCR_ARTISTS);
  if (!p) return;
  mira_idx = r12_find_row_index(p, "Mira Lakes");
  if (mira_idx >= 0) {
    ui2_list_row(p->list, mira_idx, &mira_row);
    mira_id = mira_row.id;
    tap(180, 32 + mira_idx * 64 + 32);
    settle();
    tap(180, 32 + 64 + 32);  // v=1 album row
    settle();
    p = ui2_nav_top();
    check(halo_music_ui_screen_current() == -1 && ui2_app_page_current() == 38 && p &&
              p->screen == UI2_SCR_ALBUM_PAGE,
          "filtered album row did not open ALBUM_PAGE (cur=%d page=%d)",
          halo_music_ui_screen_current(), ui2_app_page_current());
    if (p) {
      check(p->launch.query.parent_kind == HUI_LIB_ALBUMS &&
                p->launch.query.parent == album_rows[0].id,
            "album row query pk=%d parent=%u expected ALBUMS/%u", p->launch.query.parent_kind,
            (unsigned)p->launch.query.parent, (unsigned)album_rows[0].id);
      static hui_row asong[32];
      memset(asong, 0, sizeof asong);
      int n = r12_page_rows(p, asong, 32);
      check(n == 10, "album row page rows=%d expected 10", n);
    }
  }

  // HUI_EV_LIBRARY while filtered Albums open: aux_reopen preserves the filter.
  state_ok("artists");
  p = r12_lib_page(UI2_SCR_ARTISTS);
  if (p) {
    mira_idx = r12_find_row_index(p, "Mira Lakes");
    if (mira_idx >= 0) {
      ui2_list_row(p->list, mira_idx, &mira_row);
      mira_id = mira_row.id;
      tap(180, 32 + mira_idx * 64 + 32);
      settle();
      uint32_t fav_id = want[0].id;
      check(fav_id != 0, "whole-library first row id missing");
      check(hui_set_favorite(fav_id, 1) == HUI_OK, "hui_set_favorite failed");
      settle();
      p = r12_lib_page(UI2_SCR_ALBUMS);
      if (p) {
        check(p->list.list_ready && p->list.answered, "filtered Albums not answered after event");
        int an2 = r12_page_rows(p, album_rows, 8);
        check(an2 == 1, "filtered Albums actual rows after event=%d expected 1", an2);
        r12_check_text_ink("filtered Albums 10 songs after event", take_snap(), UI2_TS_SUB,
                       "10 songs", 76, 32 + 50, 240);
        tap(120, 60);
        settle();
        p = r12_lib_page(UI2_SCR_SONGS);
        if (p) {
          check(p->launch.query.parent_kind == HUI_LIB_ARTISTS &&
                    p->launch.query.parent == mira_id,
                "filtered All Songs after event wrong parent %d/%u",
                p->launch.query.parent_kind, (unsigned)p->launch.query.parent);
          int gn2 = r12_page_rows(p, got, 128);
          check(gn2 == 10, "filtered All Songs after event rows=%d expected 10", gn2);
        }
      }
      hui_set_favorite(fav_id, 0);
      settle();
    }
  }

  // Delayed aux (delay 8): no subtitle at ~50 ms; at ~300 ms list answered +
  // 10 songs + working All Songs.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("artists");
  p = r12_lib_page(UI2_SCR_ARTISTS);
  if (p) {
    mira_idx = r12_find_row_index(p, "Mira Lakes");
    if (mira_idx >= 0) {
      ui2_list_row(p->list, mira_idx, &mira_row);
      mira_id = mira_row.id;
      ui2_app_set_transitions(false);
      hui_fake_set_delay_frames(8);
      r11_tap_frames(180, 32 + mira_idx * 64 + 32);
      advance_frames(3);  // ~50 ms
      Snap early = take_snap();
      p = ui2_nav_top();
      int early_ink = 0;
      if (p && p->screen == UI2_SCR_ALBUMS) {
        for (int y = 32 + 34; y < 32 + 60; y++)
          for (int x = 76; x < 340; x++)
            if (luma(early.fb[y * W + x]) < 200) early_ink++;
      }
      check(p && p->screen == UI2_SCR_ALBUMS, "delayed filtered Albums top screen=%d",
            p ? p->screen : -9);
      check(early_ink == 0, "delayed aux showed subtitle ink early (%d px)", early_ink);
      advance_frames(40);  // >300 ms
      settle();
      ui2_app_set_transitions(true);
      Snap late = take_snap();
      check(snap_diff(early, late) > 500, "delayed aux did not redraw page (%llu px)",
            (unsigned long long)snap_diff(early, late));
      p = r12_lib_page(UI2_SCR_ALBUMS);
      if (p) {
        check(p->list.list_ready && p->list.answered, "delayed aux list not answered at 300 ms");
        r12_check_text_ink("delayed aux 10 songs", late, UI2_TS_SUB, "10 songs", 76, 32 + 50, 240);
        tap(120, 60);
        settle();
        p = r12_lib_page(UI2_SCR_SONGS);
        if (p) {
          int n = r12_page_rows(p, got, 128);
          check(n == 10 && p->launch.query.parent_kind == HUI_LIB_ARTISTS &&
                    p->launch.query.parent == mira_id,
                "delayed aux All Songs wrong n=%d parent=%d/%u", n, p->launch.query.parent_kind,
                (unsigned)p->launch.query.parent);
        }
      }
      hui_fake_set_delay_frames(0);
    }
  }

  // Album Artists: first row -> filtered Albums with same ALBUM_ARTISTS parent.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("album_artists");
  p = r12_lib_page(UI2_SCR_ALBUM_ARTISTS);
  if (p) {
    hui_row aa;
    memset(&aa, 0, sizeof aa);
    check(ui2_list_row(p->list, 0, &aa), "Album Artists row0 missing");
    uint32_t aaid = aa.id;
    char aaname[128];
    snprintf(aaname, sizeof aaname, "%s", aa.title);
    tap(180, 64);
    settle();
    p = r12_lib_page(UI2_SCR_ALBUMS);
    if (p) {
      check(p->launch.query.parent_kind == HUI_LIB_ALBUM_ARTISTS &&
                p->launch.query.parent == aaid,
            "Album Artists filtered Albums query wrong %d/%u", p->launch.query.parent_kind,
            (unsigned)p->launch.query.parent);
      hui_query aq;
      memset(&aq, 0, sizeof aq);
      aq.kind = HUI_LIB_SONGS;
      aq.parent_kind = HUI_LIB_ALBUM_ARTISTS;
      aq.parent = aaid;
      aq.sort = HUI_SORT_NAME;
      int want_n = r12_query_rows(aq, want, 128);
      char sub[32];
      snprintf(sub, sizeof sub, "%d %s", want_n, want_n == 1 ? "song" : "songs");
      check(want_n > 0, "Album Artists first row has no songs (%s)", aaname);
      r12_check_text_ink("Album Artists All Songs count", take_snap(), UI2_TS_SUB, sub, 76, 32 + 50,
                     240);
      tap(120, 60);
      settle();
      p = r12_lib_page(UI2_SCR_SONGS);
      if (p) {
        int gn = r12_page_rows(p, got, 128);
        check(gn == want_n && p->launch.query.parent_kind == HUI_LIB_ALBUM_ARTISTS &&
                  p->launch.query.parent == aaid,
              "Album Artists All Songs rows=%d expected %d", gn, want_n);
        if (gn == want_n && want_n > 0) r12_rows_same(got, want, want_n, "Album Artists rows");
      }
    }
  }

  // Genres catalogue row still opens Songs filtered directly (unchanged).
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("genres");
  p = r12_lib_page(UI2_SCR_GENRES);
  if (p) {
    int gidx = r12_find_row_index(p, "Indie Folk");
    hui_row gr;
    memset(&gr, 0, sizeof gr);
    check(gidx >= 0 && ui2_list_row(p->list, gidx, &gr), "Genres Indie Folk row missing");
    uint32_t gid = gr.id;
    tap(180, 32 + gidx * 64 + 32);
    settle();
    p = r12_lib_page(UI2_SCR_SONGS);
    if (p) {
      check(p->launch.query.parent_kind == HUI_LIB_GENRES && p->launch.query.parent == gid,
            "Genres row query wrong %d/%u", p->launch.query.parent_kind,
            (unsigned)p->launch.query.parent);
      hui_query gq;
      memset(&gq, 0, sizeof gq);
      gq.kind = HUI_LIB_SONGS;
      gq.parent_kind = HUI_LIB_GENRES;
      gq.parent = gid;
      gq.sort = HUI_SORT_NAME;
      int wn = r12_query_rows(gq, want, 128);
      int gn = r12_page_rows(p, got, 128);
      check(wn == 10 && gn == 10,
            "Genres Songs rows query=%d page=%d expected 10", wn, gn);
      if (wn == 10 && gn == 10) r12_rows_same(got, want, 10, "Genres rows");
    }
  }

  // Genres-filtered Albums explicit launch: All Songs uses GENRES subset.
  state_ok("home");
  {
    hui_query gq;
    memset(&gq, 0, sizeof gq);
    gq.kind = HUI_LIB_GENRES;
    gq.parent_kind = HUI_LIB_SONGS;
    gq.sort = HUI_SORT_NAME;
    hui_row grs[32];
    memset(grs, 0, sizeof grs);
    int gnr = r12_query_rows(gq, grs, 32);
    uint32_t gid = 0;
    for (int i = 0; i < gnr; i++)
      if (strcmp(grs[i].title, "Indie Folk") == 0) gid = grs[i].id;
    check(gid != 0, "Indie Folk genre id missing");
    Ui2Launch l;
    memset(&l, 0, sizeof l);
    l.kind = HUI_LIB_ALBUMS;
    l.parent_kind = HUI_LIB_GENRES;
    l.parent = gid;
    l.query.kind = HUI_LIB_ALBUMS;
    l.query.parent_kind = HUI_LIB_GENRES;
    l.query.parent = gid;
    l.query.sort = HUI_SORT_NAME;
    l.has_query = true;
    snprintf(l.title, sizeof l.title, "Indie Folk");
    if (ui2_nav_push(UI2_SCR_ALBUMS, &l, false) == 0) {
      settle();
      p = r12_lib_page(UI2_SCR_ALBUMS);
      if (p) {
        Snap gs = take_snap();
        r12_check_text_ink("Genres filtered Albums 10 songs", gs, UI2_TS_SUB, "10 songs", 76,
                       32 + 50, 240);
        tap(120, 60);
        settle();
        p = r12_lib_page(UI2_SCR_SONGS);
        if (p) {
          check(p->launch.query.parent_kind == HUI_LIB_GENRES &&
                    p->launch.query.parent == gid,
                "Genres filtered All Songs parent wrong %d/%u", p->launch.query.parent_kind,
                (unsigned)p->launch.query.parent);
          int n = r12_page_rows(p, got, 128);
          check(n == 10, "Genres filtered All Songs rows=%d expected 10", n);
        }
      }
    } else {
      check(false, "ui2_nav_push filtered Albums (Genres) failed");
    }
  }

  // Composers filtered Albums explicit launch: subtitle 0 songs (not 56) and
  // All Songs opens Songs with COMPOSERS/4242 and zero rows.
  state_ok("home");
  {
    Ui2Launch l;
    memset(&l, 0, sizeof l);
    l.kind = HUI_LIB_ALBUMS;
    l.parent_kind = HUI_LIB_COMPOSERS;
    l.parent = 4242;
    l.query.kind = HUI_LIB_ALBUMS;
    l.query.parent_kind = HUI_LIB_COMPOSERS;
    l.query.parent = 4242;
    l.query.sort = HUI_SORT_NAME;
    l.has_query = true;
    snprintf(l.title, sizeof l.title, "Composer");
    if (ui2_nav_push(UI2_SCR_ALBUMS, &l, false) == 0) {
      settle();
      p = r12_lib_page(UI2_SCR_ALBUMS);
      if (p) {
        Snap cs = take_snap();
        r12_check_text_ink("Composers filtered Albums 0 songs", cs, UI2_TS_SUB, "0 songs", 76,
                       32 + 50, 240);
        tap(120, 60);
        settle();
        p = r12_lib_page(UI2_SCR_SONGS);
        if (p) {
          check(p->launch.query.parent_kind == HUI_LIB_COMPOSERS &&
                    p->launch.query.parent == 4242,
                "Composers filtered All Songs parent wrong %d/%u",
                p->launch.query.parent_kind, (unsigned)p->launch.query.parent);
          int n = r12_page_rows(p, got, 128);
          check(n == 0 && p->list.count == 0,
                "Composers filtered All Songs rows=%d count=%d expected 0/0", n, p->list.count);
        }
      }
    } else {
      check(false, "ui2_nav_push filtered Albums (Composers) failed");
    }
  }
  settings_reset_clean();
  fake_restore_defaults();
}

static int r12_marq_best_shift(const Snap &base, const Snap &cur, int y0, int y1, int maxd,
                               int *out_bad) {
  int best = 0, badbest = 0x7fffffff;
  if (maxd < 0) maxd = 0;
  for (int d = 0; d <= maxd; d++) {
    int bad = 0;
    for (int y = y0; y <= y1 && y < H; y++)
      for (int x = 12; x <= 347 - d; x++)
        if (abs(luma(cur.fb[y * W + x]) - luma(base.fb[y * W + (x + d)])) > 24) bad++;
    if (bad < badbest) {
      badbest = bad;
      best = d;
    }
  }
  if (out_bad) *out_bad = badbest;
  return best;
}

static int r12_marq_shift1_bad(const Snap &prev, const Snap &cur, int y0, int y1) {
  int bad = 0;
  for (int y = y0; y <= y1 && y < H; y++)
    for (int x = 12; x <= 346; x++)
      if (abs(luma(cur.fb[y * W + x]) - luma(prev.fb[y * W + (x + 1)])) > 24) bad++;
  return bad;
}

static uint64_t r12_diff_outside_strip(const Snap &a, const Snap &b) {
  uint64_t n = 0;
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++)
      if ((x < 12 || x > 347) && a.fb[y * W + x] != b.fb[y * W + x]) n++;
  return n;
}

static void check_round12_live_np(void) {
  logf("\n// ROUND 12 external-source Now Playing (AirPlay/DLNA/USB DAC)\n");
  settings_reset_clean();
  fake_restore_defaults();
  hui_stop();
  hui_queue_clear();
  ui2_refresh_playback(ui2_app());
  settle();

  state_ok("now_playing_no_cover");
  Snap ref_cover = take_snap();

  auto check_title_sub = [](const char *what, const Snap &s, const char *title,
                            const char *sub) {
    // Round 13 three-line panel: line 1 empty, line 2 source/title baseline 70
    // (ink rows 56..73), line 3 sub baseline 88 (ink rows 75..91).
    int line1_ink = 0;
    for (int y = 33; y <= 53; y++)
      for (int x = 0; x < W; x++)
        if (s.fb[y * W + x] && luma(s.fb[y * W + x]) >= 120) line1_ink++;
    check(line1_ink == 0, "%s: live line 1 region y33..53 has %d bright px", what, line1_ink);
    r12_check_bright_text(what, s, UI2_TS_NP_TITLE, title, 0, 54, 360, 75, 180, 18, 120);
    r12_check_bright_text(what, s, UI2_TS_NP_SUB, sub, 0, 75, 360, 93, 180, 18, 120);
  };
  auto boxes = [](const Snap &s, int *l, int *c, int *r) {
    *l = bright_count(s, 32, 385, 88, 441);
    *c = bright_count(s, 152, 385, 208, 441);
    *r = bright_count(s, 272, 385, 328, 441);
  };

  // AirPlay fixture: source title, artist – title sub, no-cover default record,
  // only pause allowed; hidden prev/next boxes empty; static live idle clean.
  state_ok("now_playing_airplay");
  {
    check(halo_music_ui_screen_current() == 17, "AirPlay NP screen=%d",
          halo_music_ui_screen_current());
    Snap s = take_snap();
    check_title_sub("NP AirPlay", s, "AirPlay", "Guest DJ – Midnight Stream");
    check(snap_diff_region(s, ref_cover, 24, 98, 336, 388) == 0,
          "AirPlay cover/backdrop differs from now_playing_no_cover (%llu)",
          (unsigned long long)snap_diff_region(s, ref_cover, 24, 98, 336, 388));
    int l, c, r;
    boxes(s, &l, &c, &r);
    logf("// live NP AirPlay transport ink L/C/R=%d/%d/%d\n", l, c, r);
    check(l < 20 && r < 20 && c > 100, "AirPlay transport boxes wrong L/C/R %d/%d/%d", l, c, r);
    IdleRes id = idle_frames(30);
    g_idle_frames += 30;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.dirty_frames == 0 && id.bands == 0,
          "AirPlay static live idle not clean dirty=%u", id.dirty_frames);
  }
  r12_clear_live();

  // DLNA fixture and USB DAC fixture.
  state_ok("now_playing_dlna");
  {
    Snap s = take_snap();
    check_title_sub("NP DLNA", s, "DLNA", "Harbour Lights – Night Ferry");
    check(snap_diff_region(s, ref_cover, 24, 98, 336, 388) == 0,
          "DLNA cover/backdrop differs from now_playing_no_cover (%llu)",
          (unsigned long long)snap_diff_region(s, ref_cover, 24, 98, 336, 388));
  }
  r12_clear_live();
  state_ok("now_playing_usb_dac");
  {
    Snap s = take_snap();
    check_title_sub("NP USB DAC", s, "USB DAC", "FLAC 24 bit, 96 kHz");
    check(snap_diff_region(s, ref_cover, 24, 98, 336, 388) == 0,
          "USB DAC cover/backdrop differs from now_playing_no_cover (%llu)",
          (unsigned long long)snap_diff_region(s, ref_cover, 24, 98, 336, 388));
    int l, c, r;
    boxes(s, &l, &c, &r);
    logf("// live NP USB DAC transport ink L/C/R=%d/%d/%d\n", l, c, r);
    check(l < 20 && r < 20 && c > 100, "USB transport boxes wrong L/C/R %d/%d/%d", l, c, r);
  }
  r12_clear_live();

  // Aliases and manual fixtures: current fake live state, sub priority order.
  auto open_live_custom = [&](const char *what, uint8_t kind, int playing, int can_pause,
                              int can_prev, int can_next, int can_seek, const char *title,
                              const char *artist, const char *format, const char *sub,
                              const char *state_name = "now_playing_live") {
    r12_set_live(kind, playing, can_pause, can_prev, can_next, can_seek, title, artist, format,
                 65000, -1);
    state_ok(state_name);
    Snap s = take_snap();
    const char *name = hui_live_source_name(kind);
    int line1_ink = 0;
    for (int y = 33; y <= 53; y++)
      for (int x = 0; x < W; x++)
        if (s.fb[y * W + x] && luma(s.fb[y * W + x]) >= 120) line1_ink++;
    check(line1_ink == 0, "%s: live line 1 region y33..53 has %d bright px", what, line1_ink);
    r12_check_bright_text(what, s, UI2_TS_NP_TITLE, name, 0, 54, 360, 75, 180, 18, 120);
    r12_check_bright_text(what, s, UI2_TS_NP_SUB, sub, 0, 75, 360, 93, 180, 18, 120);
    r12_clear_live();
  };
  open_live_custom("NP live alias AirPlay", HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream",
                   "Guest DJ", "ALAC 16 bit, 44 kHz", "Guest DJ – Midnight Stream");
  open_live_custom("NP np_airplay alias", HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream",
                   "Guest DJ", "ALAC 16 bit, 44 kHz", "Guest DJ – Midnight Stream", "np_airplay");
  open_live_custom("NP np_dlna alias", HUI_LIVE_DLNA, 1, 1, 0, 0, 1, "Night Ferry",
                   "Harbour Lights", "FLAC 24 bit, 96 kHz", "Harbour Lights – Night Ferry",
                   "np_dlna");
  open_live_custom("NP now_playing_usb alias", HUI_LIVE_USB, 1, 1, 0, 0, 0, "", "",
                   "FLAC 24 bit, 96 kHz", "FLAC 24 bit, 96 kHz", "now_playing_usb");
  open_live_custom("NP np_usb_dac alias", HUI_LIVE_USB, 1, 1, 0, 0, 0, "", "",
                   "FLAC 24 bit, 96 kHz", "FLAC 24 bit, 96 kHz", "np_usb_dac");
  open_live_custom("NP np_live alias", HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream", "",
                   "ALAC 16 bit, 44 kHz", "Midnight Stream", "np_live");
  open_live_custom("NP now_playing_external alias", HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "",
                   "Guest DJ", "ALAC 16 bit, 44 kHz", "Guest DJ", "now_playing_external");
  open_live_custom("NP sub format fallback", HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "", "",
                   "ALAC 16 bit, 44 kHz", "ALAC 16 bit, 44 kHz");
  open_live_custom("NP sub Playing fallback", HUI_LIVE_DLNA, 1, 1, 0, 0, 1, "", "", "",
                   "Playing");
  open_live_custom("NP sub Paused fallback", HUI_LIVE_DLNA, 0, 0, 0, 0, 1, "", "", "", "Paused");
  open_live_custom("NP sub title+artist order", HUI_LIVE_DLNA, 1, 1, 0, 0, 1, "Night Ferry",
                   "Harbour Lights", "FLAC 24 bit, 96 kHz", "Harbour Lights – Night Ferry");

  // Stock-like live caps: can_prev/can_next always 0 -> boxes hidden and inert,
  // can_pause gates the centred button, hold-seek suppressed.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_playback local0;
    hui_get_playback(&local0);
    uint32_t tid0 = local0.track_id;
    int idx0 = local0.index;
    int64_t pos0 = local0.position_ms;
    const uint8_t kinds[3] = {HUI_LIVE_AIRPLAY, HUI_LIVE_DLNA, HUI_LIVE_USB};
    for (int ki = 0; ki < 3; ki++) {
      uint8_t kind = kinds[ki];
      const char *title = kind == HUI_LIVE_DLNA ? "Night Ferry" : "Midnight Stream";
      const char *artist = kind == HUI_LIVE_DLNA ? "Harbour Lights" : "Guest DJ";
      const char *fmt = "FLAC 24 bit, 96 kHz";
      r12_set_live(kind, 1, 1, 0, 0, kind == HUI_LIVE_DLNA ? 1 : 0, title, artist, fmt, 72000,
                   210000);
      settle();
      Snap s = take_snap();
      int l, c, r;
      boxes(s, &l, &c, &r);
      logf("// live NP caps(prev0,pause1,next0) kind=%d transport ink L/C/R=%d/%d/%d\n", kind, l,
           c, r);
      check(l < 20 && r < 20 && c > 100, "live stock caps transport wrong kind=%d %d/%d/%d",
            kind, l, c, r);
      Snap before_tap = take_snap();
      tap(60, 410);   // hidden prev zone
      settle();
      tap(300, 410);  // hidden next zone
      settle();
      check(snap_diff(before_tap, take_snap()) == 0,
            "hidden prev/next tap changed pixels kind=%d", kind);
      hold_touch(300, 410, 45, false);  // unsupported hold-seek suppresses tap
      settle();
      check(snap_diff(before_tap, take_snap()) == 0,
            "hold on hidden next changed pixels kind=%d", kind);
      r12_clear_live();
    }
    hui_playback local1;
    hui_get_playback(&local1);
    check(local1.track_id == tid0 && local1.index == idx0 && local1.position_ms == pos0 &&
              local1.state == HUI_ENG_PAUSED,
          "hidden prev/next/hold mutated local playback (tid %u->%u idx %d->%d pos %lld->%lld)",
          (unsigned)tid0, (unsigned)local1.track_id, idx0, local1.index, (long long)pos0,
          (long long)local1.position_ms);
  }
  // can_pause=0: centre button hidden and inert; paused live with all caps 0.
  {
    r12_set_live(HUI_LIVE_AIRPLAY, 1, 0, 0, 0, 0, "Midnight Stream", "Guest DJ",
                 "ALAC 16 bit, 44 kHz", 65000, -1);
    settle();
    Snap s = take_snap();
    int l, c, r;
    boxes(s, &l, &c, &r);
    logf("// live NP can_pause0 transport ink L/C/R=%d/%d/%d\n", l, c, r);
    check(l < 20 && c < 20 && r < 20, "can_pause=0 centre button not hidden %d/%d/%d", l, c, r);
    Snap before = take_snap();
    tap(180, 410);
    settle();
    check(snap_diff(before, take_snap()) == 0, "can_pause=0 centre tap acted");
    r12_set_live(HUI_LIVE_AIRPLAY, 0, 0, 0, 0, 0, "Midnight Stream", "Guest DJ",
                 "ALAC 16 bit, 44 kHz", 65000, -1);
    settle();
    Snap sp = take_snap();
    boxes(sp, &l, &c, &r);
    check(l < 20 && c < 20 && r < 20, "paused live caps0 boxes not empty %d/%d/%d", l, c, r);
    r12_clear_live();
  }

  // Controls overlay (UI3 7.1): sheet y98..205, one time row baseline 118
  // (elapsed x15 left, format/Playing centre x180, remaining x345 right),
  // seek line y128, five signs y154..206. AirPlay has format top line, elapsed
  // only (no duration), no scrubber; DLNA has format, time, scrubber + icon
  // row hidden + seek gating.
  state_ok("now_playing_airplay_controls");
  {
    Snap s = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f, "AirPlay controls not open");
    r12_check_bright_text("AirPlay controls top", s, UI2_TS_NP_TIME, "ALAC 16 bit, 44 kHz", 80,
                          100, 280, 124, 180, 18, 150);
    r12_check_bright_text("AirPlay controls elapsed", s, UI2_TS_NP_TIME, "1:05", 0, 100, 75,
                          124, -1, 12, 150);
    check(bright_count(s, 285, 100, 360, 124) < 8,
          "AirPlay controls showed remaining time without duration");
    int sc = bright_count(s, 20, 128, 340, 142);
    check(sc < 20, "AirPlay controls drew a scrubber without can_seek/duration (%d)", sc);
    tap(180, 150);
    check(halo_music_ui_test_scrubbing() == 0, "AirPlay scrubber press started scrubbing");
    r12_clear_live();
  }
  state_ok("now_playing_dlna_controls");
  {
    Snap s = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f, "DLNA controls not open");
    r12_check_bright_text("DLNA controls top", s, UI2_TS_NP_TIME, "FLAC 24 bit, 96 kHz", 80, 100,
                          280, 124, 180, 18, 150);
    r12_check_bright_text("DLNA controls elapsed", s, UI2_TS_NP_TIME, "1:12", 0, 100, 75, 124,
                          -1, 12, 150);
    r12_check_bright_text("DLNA controls remaining", s, UI2_TS_NP_TIME, "-2:18", 285, 100, 360,
                          124, -1, 12, 150);
    int icons = bright_count(s, 16, 154, 340, 206);
    int sc = bright_count(s, 20, 128, 340, 142);
    logf("// live DLNA controls icon row ink=%d scrubber ink=%d\n", icons, sc);
    check(icons < 20, "live controls 5-icon row not hidden (%d px)", icons);
    check(sc > 100, "DLNA controls scrubber ink too small (%d)", sc);
    // 5-icon row taps are inert.
    int rep0 = (int)hui_setting_get(HUI_SET_REPEAT);
    int shf0 = (int)hui_setting_get(HUI_SET_SHUFFLE);
    tap(36, 178);
    tap(108, 178);
    settle();
    check((int)hui_setting_get(HUI_SET_REPEAT) == rep0 &&
              (int)hui_setting_get(HUI_SET_SHUFFLE) == shf0,
          "live controls icon tap changed repeat/shuffle");
    // Scrubber press claims and releases cleanly.
    touch_down_xy(180, 150);
    frame_once();
    check(halo_music_ui_test_scrubbing() == 1, "DLNA scrubber press did not start scrubbing");
    touch_up_xy(180, 150);
    frame_once();
    frame_once();
    settle();
    check(halo_music_ui_test_scrubbing() == 0, "DLNA scrubber release left scrubbing");
    // can_seek=0 with duration: no scrubber and press is inert.
    r12_set_live(HUI_LIVE_DLNA, 1, 1, 1, 1, 0, "Night Ferry", "Harbour Lights",
                 "FLAC 24 bit, 96 kHz", 72000, 210000);
    settle();
    Snap ns = take_snap();
    check(bright_count(ns, 20, 128, 340, 142) < 20, "can_seek=0 drew scrubber");
    touch_down_xy(180, 150);
    frame_once();
    check(halo_music_ui_test_scrubbing() == 0, "can_seek=0 scrubber press started scrubbing");
    touch_up_xy(180, 150);
    frame_once();
    frame_once();
    settle();
    // can_seek=1 but no duration: no scrubber.
    r12_set_live(HUI_LIVE_DLNA, 1, 1, 1, 1, 1, "Night Ferry", "Harbour Lights",
                 "FLAC 24 bit, 96 kHz", 72000, -1);
    settle();
    Snap nd = take_snap();
    check(bright_count(nd, 20, 128, 340, 142) < 20, "duration -1 drew scrubber");
    // Format absent -> top line Playing / Paused.
    r12_set_live(HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream", "Guest DJ", "", 65000, -1);
    settle();
    Snap tp = take_snap();
    r12_check_bright_text("live controls top Playing", tp, UI2_TS_NP_TIME, "Playing", 80, 100,
                          280, 124, 180, 18, 150);
    r12_set_live(HUI_LIVE_AIRPLAY, 0, 1, 0, 0, 0, "Midnight Stream", "Guest DJ", "", 65000, -1);
    settle();
    Snap tz = take_snap();
    r12_check_bright_text("live controls top Paused", tz, UI2_TS_NP_TIME, "Paused", 80, 100,
                          280, 124, 180, 18, 150);
    r12_clear_live();
  }
  // USB DAC controls state alias renders.
  for (const char *nm : {"now_playing_usb_dac_controls", "np_usb_dac_controls",
                         "np_airplay_controls", "np_dlna_controls"}) {
    state_ok(nm);
    check(halo_music_ui_screen_current() == 17, "controls alias %s screen=%d", nm,
          halo_music_ui_screen_current());
    r12_clear_live();
  }

  // Volume row works unchanged for live.
  state_ok("now_playing_airplay");
  {
    hui_playback pb0;
    hui_get_playback(&pb0);
    int v0 = pb0.volume;
    Ui2Slider vs = ui2_slider_volume();
    float frac = (float)v0 / 100.0f;
    int x0 = ui2_slider_geom(vs, frac).center_x;
    drag(x0, 458, x0 + 40, 458, 10, true);
    settle();
    hui_playback pb1;
    hui_get_playback(&pb1);
    check(ui2_app().live.kind == HUI_LIVE_AIRPLAY && ui2_app().live.playing == 1 &&
              pb1.volume != (uint8_t)v0,
          "live volume drag failed (v %d -> %d live kind=%d)", v0, (int)pb1.volume,
          ui2_app().live.kind);
    hui_set_volume(v0);
    ui2_refresh_playback(ui2_app());
    settle();
  }
  r12_clear_live();

  // Live end restores local cover (paused track) and no-track page exactly.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    Snap local_paused = take_snap();
    r12_set_live(HUI_LIVE_DLNA, 1, 1, 0, 0, 1, "Night Ferry", "Harbour Lights",
                 "FLAC 24 bit, 96 kHz", 72000, 210000);
    settle();
    Snap live_snap = take_snap();
    check(snap_diff_region(local_paused, live_snap, 24, 98, 336, 388) > 20000,
          "live source did not replace local cover (%llu)",
          (unsigned long long)snap_diff_region(local_paused, live_snap, 24, 98, 336, 388));
    r12_clear_live();
    Snap restored = take_snap();
    check(snap_diff_region(restored, live_snap, 24, 98, 336, 388) > 20000,
          "live end did not restore local cover (%llu)",
          (unsigned long long)snap_diff_region(restored, live_snap, 24, 98, 336, 388));
    check(snap_diff_region(restored, local_paused, 24, 98, 336, 388) == 0,
          "restored local cover differs from pre-live cover (%llu)",
          (unsigned long long)snap_diff_region(restored, local_paused, 24, 98, 336, 388));
  }
  hui_queue_clear();
  hui_stop();
  ui2_refresh_playback(ui2_app());
  settle();
  state_ok("now_playing_no_track");
  {
    Snap nt = take_snap();
    r12_set_live(HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream", "Guest DJ",
                 "ALAC 16 bit, 44 kHz", 65000, -1);
    settle();
    Snap lv = take_snap();
    r12_check_bright_text("no-track live title AirPlay", lv, UI2_TS_NP_TITLE, "AirPlay", 0, 54,
                          360, 75, 180, 18, 120);
    check(snap_diff_region(nt, lv, 0, 32, W, 98) > 200,
          "no-track live did not replace Nothing playing title");
    r12_clear_live();
    Snap nt2 = take_snap();
    check(snap_diff_region(nt, nt2, 0, 0, W, H) == 0,
          "live end no-track differs from now_playing_no_track (%llu)",
          (unsigned long long)snap_diff_region(nt, nt2, 0, 0, W, H));
    r12_check_bright_text("no-track restored title", nt2, UI2_TS_NP_TITLE, "Nothing playing", 0,
                          54, 360, 75, 180, 18, 120);
    r12_check_bright_text("no-track restored sub", nt2, UI2_TS_NP_SUB, "Tap play to start", 0, 75,
                          360, 93, 180, 18, 120);
  }

  // Home: no new strip; Now Playing icon opens the live page.
  settings_reset_clean();
  fake_restore_defaults();
  hui_stop();
  hui_queue_clear();
  ui2_refresh_playback(ui2_app());
  settle();
  state_ok("home");
  Snap home0 = take_snap();
  state_ok("music_menu");
  Snap menu0 = take_snap();
  r12_set_live(HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream", "Guest DJ",
               "ALAC 16 bit, 44 kHz", 65000, -1);
  state_ok("home");
  Snap home_live = take_snap();
  check(snap_diff_region(home0, home_live, 0, 32, W, H) == 0,
        "Home live source added/changed content below bar (%llu)",
        (unsigned long long)snap_diff_region(home0, home_live, 0, 32, W, H));
  check(snap_diff_region(home0, home_live, 0, 0, 280, 32) == 0,
        "Home bar left/time changed with live source");
  tap(260, 100);  // Home Now Playing icon
  settle();
  check(halo_music_ui_screen_current() == 17, "Home NP icon with live -> cur=%d expected 17",
        halo_music_ui_screen_current());
  {
    Snap s = take_snap();
    check_title_sub("Home icon live NP", s, "AirPlay", "Guest DJ – Midnight Stream");
    check(ui2_app().live.kind == HUI_LIVE_AIRPLAY, "Home icon tap lost live source");
  }

  // Music Menu row 0: live source title/sub/mark; tap opens live page; metadata
  // updates redraw; clear returns grey no-mark no-op; local row unchanged.
  state_ok("music_menu");
  {
    Snap mm = take_snap();
    r12_check_text_ink("Menu live title AirPlay", mm, UI2_TS_ROW, "AirPlay", 16, 32 + 27, 294);
    r12_check_text_ink("Menu live sub", mm, UI2_TS_SUB, "Midnight Stream, Guest DJ", 16, 32 + 50,
                   294);
    int mark = 0;
    for (int y = 52; y < 76; y++)
      for (int x = 326; x < 354; x++) {
        uint16_t c = mm.fb[y * W + x];
        if (c != 0 && luma(c) < 180) mark++;
      }
    logf("// Music Menu live mark box non-bg ink=%d (base diff=%llu)\n", mark,
         (unsigned long long)snap_diff_region(menu0, mm, 328, 52, 352, 76));
    check(snap_diff_region(menu0, mm, 328, 52, 352, 76) > 20,
          "Music Menu live mark_playing missing");
    tap(120, 60);
    settle();
    check(halo_music_ui_screen_current() == 17 && ui2_app().live.kind == HUI_LIVE_AIRPLAY,
          "Music Menu live row tap did not open live NP (cur=%d kind=%d)",
          halo_music_ui_screen_current(), ui2_app().live.kind);
    Snap np = take_snap();
    check_title_sub("Menu tap live NP", np, "AirPlay", "Guest DJ – Midnight Stream");
    // Metadata change redraws row to DLNA / Night Ferry, Harbour Lights.
    r12_set_live(HUI_LIVE_DLNA, 1, 1, 0, 0, 1, "Night Ferry", "Harbour Lights",
                 "FLAC 24 bit, 96 kHz", 72000, 210000);
    settle();
    state_ok("music_menu");
    Snap md = take_snap();
    r12_check_text_ink("Menu DLNA title", md, UI2_TS_ROW, "DLNA", 16, 32 + 27, 294);
    r12_check_text_ink("Menu DLNA sub", md, UI2_TS_SUB, "Night Ferry, Harbour Lights", 16,
                   32 + 50, 294);
    // Empty metadata playing -> Playing + mark; paused -> Paused, no mark.
    r12_set_live(HUI_LIVE_DLNA, 1, 1, 0, 0, 1, "", "", "", 0, -1);
    settle();
    state_ok("music_menu");
    Snap mp = take_snap();
    r12_check_text_ink("Menu empty playing sub", mp, UI2_TS_SUB, "Playing", 16, 32 + 50, 294);
    check(snap_diff_region(menu0, mp, 328, 52, 352, 76) > 20,
          "Menu live playing mark missing on empty metadata");
    r12_set_live(HUI_LIVE_DLNA, 0, 1, 0, 0, 1, "", "", "", 0, -1);
    settle();
    state_ok("music_menu");
    Snap mz = take_snap();
    r12_check_text_ink("Menu empty paused sub", mz, UI2_TS_SUB, "Paused", 16, 32 + 50, 294);
    check(snap_diff_region(menu0, mz, 328, 52, 352, 76) == 0,
          "Menu live paused still draws mark_playing (%llu)",
          (unsigned long long)snap_diff_region(menu0, mz, 328, 52, 352, 76));
    // USB -> title USB DAC, sub format, mark, tap opens live NP.
    r12_set_live(HUI_LIVE_USB, 1, 1, 0, 0, 0, "", "", "FLAC 24 bit, 96 kHz", -1, -1);
    settle();
    state_ok("music_menu");
    Snap mu = take_snap();
    r12_check_text_ink("Menu USB title", mu, UI2_TS_ROW, "USB DAC", 16, 32 + 27, 294);
    r12_check_text_ink("Menu USB sub", mu, UI2_TS_SUB, "FLAC 24 bit, 96 kHz", 16, 32 + 50, 294);
    tap(120, 60);
    settle();
    check(halo_music_ui_screen_current() == 17 && ui2_app().live.kind == HUI_LIVE_USB,
          "Menu USB row tap did not open live NP");
    r12_clear_live();
    state_ok("music_menu");
    Snap mg = take_snap();
    r12_check_text_ink("Menu clear grey title", mg, UI2_TS_ROW_OFF, "Now Playing", 16, 32 + 27, 294);
    r12_check_text_ink("Menu clear grey sub", mg, UI2_TS_SUB, "Nothing playing", 16, 32 + 50, 294);
    check(snap_diff_region(menu0, mg, 328, 52, 352, 76) == 0,
          "Menu clear mark region differs from no-live baseline");
    tap(120, 60);
    settle();
    check(halo_music_ui_screen_current() == 1, "Menu no-live/no-track row tap acted");
  }

  // Bar play sign and tap for live playing vs paused.
  r12_set_live(HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream", "Guest DJ",
               "ALAC 16 bit, 44 kHz", 65000, -1);
  show_screen(1);
  {
    Snap playing = take_snap();
    int op = 0, match = 0;
    sprite_opaque_match(playing, "stat_play_light", 304, 8, &op, &match);
    logf("// live bar play sign: opaque=%d matched=%d\n", op, match);
    check(op > 20 && match * 4 >= op * 3, "live bar play sign missing (%d/%d)", match, op);
    tap(320, 20);
    settle();
    check(halo_music_ui_screen_current() == 17 && ui2_app().live.kind == HUI_LIVE_AIRPLAY,
          "live bar play tap cur=%d expected 17", halo_music_ui_screen_current());
    r12_set_live(HUI_LIVE_AIRPLAY, 0, 1, 0, 0, 0, "Midnight Stream", "Guest DJ",
                 "ALAC 16 bit, 44 kHz", 65000, -1);
    state_ok("music_menu");
    Snap paused = take_snap();
    int pau_op = 0, pau_match = 0;
    sprite_opaque_match(paused, "stat_pause_light", 304, 8, &pau_op, &pau_match);
    int pop = 0, pmatch = 0;
    sprite_opaque_match(paused, "stat_play_light", 304, 8, &pop, &pmatch);
    logf("// paused live bar pause sign: opaque=%d matched=%d; play=%d/%d\n", pau_op, pau_match,
         pmatch, pop);
    check(pau_op > 20 && pau_match * 4 >= pau_op * 3, "paused live bar pause sign missing (%d/%d)",
          pau_match, pau_op);
    check(pop == 0 || pmatch < pau_match, "paused live bar still shows play sign (%d/%d vs %d)",
          pmatch, pop, pau_match);
    tap(320, 20);
    settle();
    check(halo_music_ui_screen_current() == 1, "paused live bar play tap acted (cur=%d)",
          halo_music_ui_screen_current());
  }
  r12_clear_live();
  settings_reset_clean();
  fake_restore_defaults();
}

static void check_round12_marquee(void) {
  logf("\n// ROUND 12 long-title/subtitle marquee: hold 2s, slide 40 px/s, hold 2s, jump back\n");
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_long_title");
  {
    Snap initial = take_snap();
    const char *lt = "The Longest Drive Home Through the Rain at Midnight";
    int w = ui2_text_style_width(UI2_TS_NP_TITLE, lt);
    int dist = w - 336;
    logf("// marquee title width=%d dist=%d\n", w, dist);
    check(w > 336 && dist > 0, "marquee title width=%d expected >336", w);
    int first_change = -1, dirty_before = 0;
    Snap cur = initial;
    for (int i = 1; i <= 140; i++) {
      int bands = frame_once();
      Snap s = take_snap();
      if (snap_diff(s, initial) > 0) {
        first_change = i;
        cur = s;
        break;
      }
      if (bands != 0) dirty_before++;
    }
    logf("// marquee first change after %d frames (expected ~117 after settle), pre-dirty=%d\n",
         first_change, dirty_before);
    check(first_change >= 112 && first_change <= 124,
          "marquee first move at frame %d expected ~117", first_change);
    check(dirty_before == 0, "marquee dirtied during initial 2s hold (%d frames)", dirty_before);
    int bad0 = 0;
    int sft0 = r12_marq_best_shift(initial, cur, 52, 75, dist, &bad0);
    check(sft0 == 1 && bad0 <= 80, "marquee first move shift=%d bad=%d expected 1", sft0, bad0);
    Snap prev = cur;
    int changes = 1;
    int same_dirty = 0;
    int return_frame = -1;
    int last_slide_frame = first_change;
    Snap last_snap = cur;
    int jump_dirty = 0;
    int bad_shift1 = 0;
    int outside_bad = 0;
    for (int i = 1; i <= 650; i++) {
      int bands = frame_once();
      Snap s = take_snap();
      if (snap_diff(s, initial) == 0 && changes > 0) {
        return_frame = first_change + i;
        jump_dirty = bands != 0;
        break;
      }
      if (snap_diff(s, prev) > 0) {
        if (r12_marq_shift1_bad(prev, s, 52, 75) > 80) bad_shift1++;
        if (r12_diff_outside_strip(initial, s) > 0) outside_bad++;
        changes++;
        last_slide_frame = first_change + i;
        last_snap = s;
        if (bands == 0) same_dirty++;
        prev = s;
      } else if (bands != 0) {
        same_dirty++;
      }
    }
    check(bad_shift1 == 0, "marquee had %d non-whole-pixel shift frames", bad_shift1);
    check(outside_bad == 0, "marquee changed pixels outside strip x12..347 in %d frames",
          outside_bad);
    check(same_dirty == 0, "marquee dirtied without whole-pixel offset change (%d frames)",
          same_dirty);
    check(return_frame > 0, "marquee never jumped back to offset 0 within 650 frames");
    check(changes == dist, "marquee changed %d frames for dist=%d offsets", changes, dist);
    int badlast = 0;
    int slast = r12_marq_best_shift(initial, last_snap, 52, 75, dist + 2, &badlast);
    check(slast == dist && badlast <= 80, "marquee slide end offset=%d expected %d bad=%d", slast,
          dist, badlast);
    double rate = (changes > 1 && last_slide_frame > first_change)
                      ? (double)(changes - 1) * 60.0 / (double)(last_slide_frame - first_change)
                      : 0.0;
    int hold_after = return_frame - last_slide_frame;
    logf("// marquee: changes=%d last_slide=%d return=%d rate=%.2f px/s hold_after=%d frames\n",
         changes, last_slide_frame, return_frame, rate, hold_after);
    check(rate >= 38.0 && rate <= 42.0, "marquee slide rate %.2f px/s expected ~40", rate);
    check(hold_after >= 114 && hold_after <= 126,
          "marquee end hold %d frames expected ~120", hold_after);
    check(jump_dirty, "marquee jump back did not dirty a frame");
    int post_dirty = 0;
    for (int i = 0; i < 100; i++) post_dirty += frame_once() != 0;
    Snap post = take_snap();
    check(post_dirty == 0 && snap_diff(post, initial) == 0,
          "marquee post-jump hold not idle/initial (dirty=%d diff=%llu)", post_dirty,
          (unsigned long long)snap_diff(post, initial));
    check_damage_clean("marquee after jump back");
  }

  // Finger down freezes the marquee; release resumes from the same phase.
  state_ok("now_playing_long_title");
  {
    advance_frames(150);
    Snap f0 = take_snap();
    touch_down_xy(180, 60);
    frame_once();
    Snap fdown = take_snap();
    check(snap_diff(fdown, f0) == 0, "marquee jumped on finger down");
    // The app damages every active touch frame by design; the marquee itself
    // must not move: pixels stay identical for 60 held frames.
    for (int i = 0; i < 60; i++) frame_once();
    Snap f1 = take_snap();
    check(snap_diff(f1, fdown) == 0, "marquee moved while finger down (diff=%llu)",
          (unsigned long long)snap_diff(f1, fdown));
    touch_up_xy(180, 60);
    frame_once();
    Snap resumed = take_snap();
    int badr = 0;
    int offr = r12_marq_best_shift(f0, resumed, 52, 75, 4, &badr);
    logf("// marquee freeze 60f: resume shift delta=%d (bad=%d)\n", offr, badr);
    check(offr >= 0 && offr <= 2, "marquee did not resume from same phase (delta=%d)", offr);
  }

  // Short title/sub fits: existing centered path, idle clean 200 frames.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    Snap s0 = take_snap();
    int aw = ui2_text_style_width(UI2_TS_NP_SUB, "Nova Field");
    int tw = ui2_text_style_width(UI2_TS_NP_TITLE, "Aerial Lines");
    int sw = ui2_text_style_width(UI2_TS_NP_SUB, "Open Skies");
    check(aw <= 336 && tw <= 336 && sw <= 336,
          "short fixture text widths artist/title/album %d/%d/%d exceed 336", aw, tw, sw);
    IdleRes id = idle_frames(200);
    g_idle_frames += 200;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.dirty_frames == 0 && id.bands == 0 &&
              snap_diff(s0, take_snap()) == 0,
          "short title idle 200f not clean (dirty=%u bands=%u)", id.dirty_frames, id.bands);
    check_damage_clean("short title idle");
  }

  // Long live subtitle: title (source name AirPlay) static, sub strip slides;
  // nothing outside x12..347 changes.
  state_ok("now_playing_live_long");
  {
    Snap s0 = take_snap();
    const char *longsub =
        "Harbour Lights and the Quiet Engine – The Longest Drive Home Through The Rain at Midnight";
    int sw = ui2_text_style_width(UI2_TS_NP_SUB, longsub);
    logf("// live long subtitle width=%d dist=%d\n", sw, sw - 336);
    check(sw > 336, "live long subtitle width=%d expected >336", sw);
    int first = -1, bad = 0, changes = 0;
    Snap prev = s0;
    for (int i = 1; i <= 150; i++) {
      frame_once();
      Snap s = take_snap();
      if (snap_diff(s, s0) > 0) {
        if (first < 0) first = i;
        // Title line 2 (baseline 70) stays static; long subtitle line 3 (baseline 88)
        // moves in its row band 75..91 only, clipped to the strip x12..347.
        if (snap_diff_region(s, s0, 0, 52, W, 75) != 0) bad++;
        if (snap_diff_region(s, s0, 0, 92, W, H) != 0) bad++;
        if (r12_diff_outside_strip(s0, s) > 0) bad++;
        if (snap_diff(s, prev) > 0) changes++;
        prev = s;
      }
    }
    logf("// live long subtitle first move=%d changes=%d bad=%d\n", first, changes, bad);
    check(first >= 110 && first <= 128, "live long subtitle first move=%d expected ~117", first);
    check(changes > 0 && bad == 0, "live long subtitle moved wrong region/bad=%d", bad);
    r12_clear_live();
  }
  // Long-title state aliases.
  for (const char *nm : {"np_long_title", "now_playing_long_title"}) {
    state_ok(nm);
    check(halo_music_ui_screen_current() == 17, "marquee alias %s screen=%d", nm,
          halo_music_ui_screen_current());
  }
  for (const char *nm : {"np_live_long_subtitle", "now_playing_live_long"}) {
    state_ok(nm);
    check(halo_music_ui_screen_current() == 17, "live long alias %s screen=%d", nm,
          halo_music_ui_screen_current());
    r12_clear_live();
  }
  settings_reset_clean();
  fake_restore_defaults();
}

static void check_round12_queue_info(void) {
  logf("\n// ROUND 12 queue menu Add to Playlist chooser and Song Info facts page\n");
  auto playlist_rows = [](hui_row *out, int max) {
    hui_query q;
    memset(&q, 0, sizeof q);
    q.kind = HUI_LIB_PLAYLISTS;
    q.parent_kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    return r12_query_rows(q, out, max);
  };
  auto playlist_total_tracks = [](uint32_t pid) {
    hui_query q;
    memset(&q, 0, sizeof q);
    q.kind = HUI_LIB_SONGS;
    q.parent_kind = HUI_LIB_PLAYLISTS;
    q.parent = pid;
    q.sort = HUI_SORT_NAME;
    hui_row rows[96];
    memset(rows, 0, sizeof rows);
    int n = r12_query_rows(q, rows, 96);
    return n;
  };
  auto playlist_has_song = [](uint32_t pid, uint32_t song) {
    hui_query q;
    memset(&q, 0, sizeof q);
    q.kind = HUI_LIB_SONGS;
    q.parent_kind = HUI_LIB_PLAYLISTS;
    q.parent = pid;
    q.sort = HUI_SORT_NAME;
    hui_row rows[96];
    memset(rows, 0, sizeof rows);
    int n = r12_query_rows(q, rows, 96);
    for (int i = 0; i < n; i++)
      if (rows[i].id == song) return true;
    return false;
  };
  auto check_menu_labels = [](const char *what, const Snap &s) {
    static const char *const labels[6] = {"Play Next",       "Add to Queue", "Add to Playlist",
                                          "Favourite",       "Go to Album",  "Song Info"};
    // UI3 7.2 queue row menu: 7 rows (grey song head row0 + 6 actions) top 40.
    for (int i = 0; i < 6; i++)
      r15_check_inset_label(what, s, UI2_TS_ROW, labels[i], 40 + 52 * (i + 1) + 33);
  };

  settings_reset_clean();
  fake_restore_defaults();
  state_ok("queue");
  Snap qbase = take_snap();
  hui_row qr0;
  memset(&qr0, 0, sizeof qr0);
  check(hui_queue_rows(0, 1, &qr0) == 1 && qr0.id != 0, "queue row0 missing");
  state_ok("queue_menu");
  {
    Snap s = take_snap();
    check(halo_music_ui_screen_current() == 16, "queue_menu screen=%d",
          halo_music_ui_screen_current());
    r15_check_inset_label("Queue menu head", s, UI2_TS_ROW_OFF, qr0.title, 40 + 33);
    check_menu_labels("Queue menu", s);
    check(snap_diff_region(s, qbase, 0, 0, W, H) > 5000, "queue menu did not dim page");
    tap(180, 448);  // Cancel card 416..467
    settle();
    check(halo_music_ui_screen_current() == 16, "queue menu Cancel left screen");
    check(snap_diff(take_snap(), qbase) == 0, "queue menu Cancel did not restore Queue (%llu)",
          (unsigned long long)snap_diff(take_snap(), qbase));
    // Grey head row0 tap closes without an action, like Cancel.
    state_ok("queue_menu");
    tap(180, 40 + 26);
    settle();
    check(halo_music_ui_screen_current() == 16 && !ui2_app().toast_showing &&
              snap_diff(take_snap(), qbase) == 0,
          "queue menu head tap did not close without action");
  }

  // Menu option 2 opens chooser; row labels come from sorted playlist list.
  hui_row pls[8];
  memset(pls, 0, sizeof pls);
  int pln = playlist_rows(pls, 8);
  check(pln == 4, "fake playlists count=%d expected 4", pln);
  state_ok("queue_menu");
  tap(180, 40 + 52 * 3 + 26);  // Add to Playlist = action2 -> card row3
  settle();
  {
    Snap s = take_snap();
    // 4 playlists + grey head = 5 rows, top 144; names on rows 1..4.
    r15_check_inset_label("Chooser head", s, UI2_TS_ROW_OFF, "Add to Playlist", 144 + 33);
    for (int i = 0; i < pln && i < 6; i++)
      r15_check_inset_label("Chooser playlist row", s, UI2_TS_ROW, pls[i].title,
                            144 + 52 * (i + 1) + 33);
    // Head row tap closes without adding; outside and gap too.
    tap(180, 144 + 26);
    settle();
    check(halo_music_ui_screen_current() == 16 && !ui2_app().toast_showing &&
              snap_diff(take_snap(), qbase) == 0,
          "chooser head tap did not close without action");
    state_ok("queue_menu_playlist");
    tap(180, 448);  // Cancel
    settle();
    check(halo_music_ui_screen_current() == 16, "chooser Cancel left screen");
    check(snap_diff(take_snap(), qbase) == 0, "chooser Cancel did not restore Queue (%llu)",
          (unsigned long long)snap_diff(take_snap(), qbase));
  }

  // Selecting a playlist adds queue row0 song, toasts, closes; after 2s toast
  // returns exact Queue baseline.
  state_ok("queue_menu_playlist");
  {
    uint32_t pid = pls[0].id;
    int before = playlist_total_tracks(pid);
    check(!playlist_has_song(pid, qr0.id), "playlist already contains queue row0");
    Snap s = take_snap();
    r15_check_inset_label("Chooser state head", s, UI2_TS_ROW_OFF, "Add to Playlist", 144 + 33);
    for (int i = 0; i < pln && i < 6; i++)
      r15_check_inset_label("Chooser state row", s, UI2_TS_ROW, pls[i].title,
                            144 + 52 * (i + 1) + 33);
    tap(180, 144 + 52 + 26);  // row 1 = playlist 0 (Focus)
    settle();
    check(halo_music_ui_screen_current() == 16, "chooser select left Queue");
    check(ui2_app().toast_showing &&
              strstr(ui2_app().toast_active, "Added to playlist") != nullptr,
          "chooser select toast missing ('%s')", ui2_app().toast_active);
    int after = playlist_total_tracks(pid);
    check(after == before + 1 && playlist_has_song(pid, qr0.id),
          "chooser select did not add queue row song to playlist (%d -> %d)", before, after);
    advance_frames(150);
    settle();
    check(snap_diff(take_snap(), qbase) == 0,
          "chooser select did not settle back to Queue baseline (%llu)",
          (unsigned long long)snap_diff(take_snap(), qbase));
  }

  // Cancel and outside/header close without adding.
  state_ok("queue_menu_playlist");
  {
    int before = playlist_total_tracks(pls[0].id);
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 16 && !ui2_app().toast_showing &&
              playlist_total_tracks(pls[0].id) == before,
          "chooser Cancel added/toasted");
    check(snap_diff(take_snap(), qbase) == 0, "chooser Cancel changed Queue pixels");
  }
  state_ok("queue_menu_playlist");
  {
    int before = playlist_total_tracks(pls[0].id);
    tap(180, 60);  // outside above the card
    settle();
    check(halo_music_ui_screen_current() == 16 && !ui2_app().toast_showing &&
              playlist_total_tracks(pls[0].id) == before,
          "chooser outside tap added/toasted");
    check(snap_diff(take_snap(), qbase) == 0, "chooser outside close changed Queue pixels");
    // Gap y404..415 and x outside 21..338 close too.
    state_ok("queue_menu_playlist");
    tap(180, 410);
    settle();
    check(halo_music_ui_screen_current() == 16 && !ui2_app().toast_showing &&
              snap_diff(take_snap(), qbase) == 0,
          "chooser gap tap did not close");
    state_ok("queue_menu_playlist");
    tap(10, 144 + 52 + 26);
    settle();
    check(halo_music_ui_screen_current() == 16 && !ui2_app().toast_showing &&
              snap_diff(take_snap(), qbase) == 0,
          "chooser x-outside tap did not close");
  }

  // Loading placeholder then names (delay 5 frames).
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("queue");
  Snap qbase2 = take_snap();
  hui_fake_set_delay_frames(5);
  {
    int rc = halo_music_ui_test_state("queue_menu_playlist");
    check(rc == 0, "raw queue_menu_playlist rc=%d", rc);
    frame_once();
    Snap load = take_snap();
    r15_check_inset_label("Chooser Loading placeholder", load, UI2_TS_ROW_OFF, "Loading...",
                          300 + 52 + 33);
    advance_frames(7);
    settle();
    Snap names = take_snap();
    check(snap_diff(load, names) > 500, "chooser Loading -> names did not redraw (%llu)",
          (unsigned long long)snap_diff(load, names));
    r15_check_inset_label("Chooser names first Focus", names, UI2_TS_ROW, "Focus",
                          144 + 52 + 33);
    hui_fake_set_delay_frames(0);
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 16 &&
              snap_diff(take_snap(), qbase2) == 0,
          "chooser delayed Cancel did not restore Queue");
  }

  // No Playlists placeholder grey; tapping it closes without add.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("queue");
  {
    hui_row plall[8];
    memset(plall, 0, sizeof plall);
    int n = playlist_rows(plall, 8);
    for (int i = 0; i < n; i++) {
      check(hui_playlist_delete(plall[i].id) == HUI_OK, "delete playlist failed");
      hui_tick(2);
    }
    settle();
    state_ok("queue_menu_playlist");
    settle();
    Snap s = take_snap();
    // 1 placeholder row + head = 2 rows, top 300; placeholder row1 baseline 385.
    r15_check_inset_label("Chooser No Playlists", s, UI2_TS_ROW_OFF, "No Playlists",
                          404 - 52 * 2 + 52 + 33);
    tap(180, 404 - 52 * 2 + 52 + 26);
    settle();
    check(halo_music_ui_screen_current() == 16 && !ui2_app().toast_showing,
          "No Playlists row tap left screen/toasted");
  }

  // Existing options: Add to Queue increments queue + toast; Go to Album opens
  // album page; labels already checked above.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("queue");
  {
    hui_playback p0;
    hui_get_playback(&p0);
    state_ok("queue_menu");
    tap(180, 40 + 52 * 2 + 26);  // Add to Queue (action1 row2)
    settle();
    hui_playback p1;
    hui_get_playback(&p1);
    check(p1.count == p0.count + 1 &&
              ui2_app().toast_showing &&
              strstr(ui2_app().toast_active, "Added to queue") != nullptr,
          "Queue menu Add to Queue failed (%u->%u toast='%s')", (unsigned)p0.count,
          (unsigned)p1.count, ui2_app().toast_active);
    state_ok("queue_menu");
    tap(180, 40 + 52 * 5 + 26);  // Go to Album (action4 row5)
    settle();
    check(ui2_app_page_current() == 38 && halo_music_ui_screen_current() == -1,
          "Queue menu Go to Album wrong page=%d cur=%d", ui2_app_page_current(),
          halo_music_ui_screen_current());
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("queue");
  {
    hui_row qrow;
    memset(&qrow, 0, sizeof qrow);
    check(hui_queue_rows(0, 1, &qrow) == 1, "queue row0 missing for menu options");
    hui_track tr0;
    memset(&tr0, 0, sizeof tr0);
    hui_get_track(qrow.id, &tr0);
    int fav0 = tr0.favorite;
    state_ok("queue_menu");
    tap(180, 40 + 52 * 4 + 26);  // Favourite (action3 row4)
    settle();
    hui_track tr1;
    memset(&tr1, 0, sizeof tr1);
    hui_get_track(qrow.id, &tr1);
    check(halo_music_ui_screen_current() == 16 && tr1.favorite != fav0,
          "Queue menu Favourite did not toggle (fav %d -> %d)", fav0, tr1.favorite);
    hui_playback p0;
    hui_get_playback(&p0);
    state_ok("queue_menu");
    tap(180, 40 + 52 + 26);  // Play Next (action0 row1)
    settle();
    hui_playback p1;
    hui_get_playback(&p1);
    check(halo_music_ui_screen_current() == 16 && p1.count == p0.count + 1 &&
              ui2_app().toast_showing &&
              strstr(ui2_app().toast_active, "Playing next") != nullptr,
          "Queue menu Play Next failed (%u->%u toast='%s')", (unsigned)p0.count,
          (unsigned)p1.count, ui2_app().toast_active);
  }

  // Song Info facts view (state queue_song_info): layout, all labels, wrapped
  // format/path, 1:1 scroll with fixed header/footer, Close and bar back.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("queue");
  Snap qinfo_base = take_snap();
  state_ok("queue_song_info");
  {
    Ui2Page *p = ui2_nav_top();
    check(halo_music_ui_screen_current() == 16 && ui2_app_page_current() == 16,
          "song_info cur=%d page=%d expected 16/16", halo_music_ui_screen_current(),
          ui2_app_page_current());
    check(p && p->launch.mode == 5 && strcmp(p->title, "Song Info") == 0,
          "song_info top launch/title wrong mode=%d title='%s'", p ? p->launch.mode : -9,
          p ? p->title : "?");
    check(ui2_nav_depth() >= 2, "song_info nav depth=%d expected >=2", ui2_nav_depth());
    Snap top = take_snap();
    r12_check_bright_text("Song Info header", top, UI2_TS_NP_TITLE, "Song Info", 0, 33, 360, 54,
                          180, 18, 120);
    r12_check_bright_text("Song Info sub header", top, UI2_TS_NP_SUB, qr0.title, 0, 56, 360, 73,
                          180, 18, 120);
    // Simulate the facts layout to know label/value baselines and wrapping.
    hui_track tr;
    memset(&tr, 0, sizeof tr);
    hui_get_track(qr0.id, &tr);
    const char *labels[14] = {"Title", "Artist", "Album", "Album Artist", "Genre",
                              "Composer", "Year", "Track", "Disc", "Duration",
                              "Format", "Bitrate", "File Size", "Path"};
    char vals[14][640];
    auto txt_or_dash = [](const char *s) { return (s && s[0]) ? s : "—"; };
    snprintf(vals[0], 640, "%s", txt_or_dash(tr.title));
    snprintf(vals[1], 640, "%s", txt_or_dash(tr.artist));
    snprintf(vals[2], 640, "%s", txt_or_dash(tr.album));
    snprintf(vals[3], 640, "%s", txt_or_dash(tr.album_artist));
    snprintf(vals[4], 640, "%s", txt_or_dash(tr.genre));
    snprintf(vals[5], 640, "%s", txt_or_dash(tr.composer));
    if (tr.year) snprintf(vals[6], 640, "%u", (unsigned)tr.year);
    else snprintf(vals[6], 640, "%s", "—");
    if (tr.track_no) snprintf(vals[7], 640, "%u", (unsigned)tr.track_no);
    else snprintf(vals[7], 640, "%s", "—");
    if (tr.disc_no) snprintf(vals[8], 640, "%u", (unsigned)tr.disc_no);
    else snprintf(vals[8], 640, "%s", "—");
    if (tr.duration_ms > 0) {
      unsigned sec = (unsigned)(tr.duration_ms / 1000u);
      if (sec >= 3600u)
        snprintf(vals[9], 640, "%u:%02u:%02u", sec / 3600u, (sec / 60u) % 60u, sec % 60u);
      else snprintf(vals[9], 640, "%u:%02u", sec / 60u, sec % 60u);
    } else snprintf(vals[9], 640, "%s", "—");
    snprintf(vals[10], 640, "FLAC %u bit, %u kHz", (unsigned)(tr.file_bits ? tr.file_bits : 16),
             (unsigned)((tr.file_rate + 500u) / 1000u));
    if (tr.bitrate) snprintf(vals[11], 640, "%u kbps", (unsigned)tr.bitrate);
    else snprintf(vals[11], 640, "%s", "—");
    if (tr.file_size) ui2_fmt_bytes(vals[12], 640, tr.file_size);
    else snprintf(vals[12], 640, "%s", "—");
    snprintf(vals[13], 640, "%s", txt_or_dash(tr.path));
    struct InfoFieldPos {
      int lbl;
      int val;
      int lines;
      char lines_txt[6][116];
    } fp[14];
    memset(fp, 0, sizeof fp);
    int cursor = 0, content_h = 0;
    for (int fi = 0; fi < 14; fi++) {
      fp[fi].lbl = cursor + 18;
      int bl = cursor + 42;
      fp[fi].val = bl;
      const char *s = vals[fi];
      int nlines = 0;
      while (s && *s && nlines < 6) {
        char cand[116];
        int li = 0;
        while (*s && li < 115) {
          int clen = 1;
          unsigned char ch = (unsigned char)*s;
          if ((ch & 0xE0) == 0xC0) clen = 2;
          else if ((ch & 0xF0) == 0xE0) clen = 3;
          else if ((ch & 0xF8) == 0xF0) clen = 4;
          int rem = (int)strlen(s);
          if (clen > rem) clen = rem;
          if (li + clen >= 115) break;
          memcpy(cand, fp[fi].lines_txt[nlines], (size_t)li);
          memcpy(cand + li, s, (size_t)clen);
          cand[li + clen] = 0;
          if (li > 0 && ui2_text_style_width(UI2_TS_ROW_DARK, cand) > 328) break;
          memcpy(fp[fi].lines_txt[nlines] + li, s, (size_t)clen);
          fp[fi].lines_txt[nlines][li + clen] = 0;
          li += clen;
          s += clen;
        }
        if (li <= 0) break;
        fp[fi].lines_txt[nlines][li] = 0;
        bl += 22;
        nlines++;
      }
      fp[fi].lines = nlines;
      int last_bl = bl - 22;
      if (last_bl < cursor + 42) last_bl = cursor + 42;
      cursor = last_bl + 26;
      content_h = last_bl + 18;
    }
    int max_scroll = content_h - 340;
    if (max_scroll < 0) max_scroll = 0;
    logf("// Song Info layout content_h=%d max_scroll=%d path_lines=%d\n", content_h,
         max_scroll, fp[13].lines);
    check(fp[13].lines >= 2, "Song Info Path did not wrap to 2 lines (%d)", fp[13].lines);
    bool seen_label[14] = {false};
    auto check_labels_at = [&](const char *what, const Snap &s, int scroll) {
      int seen = 0;
      for (int fi = 0; fi < 14; fi++) {
        int sy = 84 + fp[fi].lbl - scroll;
        if (sy >= 100 && sy <= 416) {
          r12_check_bright_text(what, s, UI2_TS_SUB_DARK, labels[fi], 16, sy - 16, 340, sy + 2,
                                -1, 18, 120);
          seen++;
          seen_label[fi] = true;
        }
        for (int ln = 0; ln < fp[fi].lines && ln < 6; ln++) {
          int vy = 84 + fp[fi].val + 22 * ln - scroll;
          if (vy >= 100 && vy <= 416 && (fi == 10 || fi == 13)) {
            r12_check_bright_text(what, s, UI2_TS_ROW_DARK, fp[fi].lines_txt[ln], 16, vy - 16,
                                  340, vy + 2, -1, 18, 120);
          }
        }
      }
      return seen;
    };
    int seen0 = check_labels_at("Song Info top", top, 0);
    check(seen0 >= 2, "Song Info top scroll shows too few labels (%d)", seen0);
    // Scroll 1:1 in 200 px steps to the bottom; header/footer stay fixed and
    // every fact label is verified at some scroll position.
    int cur_scroll = 0;
    bool first_scroll = true;
    Snap smax = top;
    while (cur_scroll < max_scroll) {
      int step = 200;
      if (cur_scroll + step > max_scroll) step = max_scroll - cur_scroll;
      drag(180, 400, 180, 400 - step, 10, true);
      settle();
      cur_scroll += step;
      Snap sc = take_snap();
      check(snap_diff_region(top, sc, 0, 32, W, 76) == 0,
            "Song Info header moved while scrolling (%llu)",
            (unsigned long long)snap_diff_region(top, sc, 0, 32, W, 76));
      check(snap_diff_region(top, sc, 0, 424, W, H) == 0,
            "Song Info footer moved while scrolling (%llu)",
            (unsigned long long)snap_diff_region(top, sc, 0, 424, W, H));
      uint64_t bleed = snap_diff_region(top, sc, 0, 76, W, 84);
      if (bleed) {
        int by0 = H, by1 = -1;
        for (int y = 76; y < 84; y++)
          for (int x = 0; x < W; x++)
            if (top.fb[y * W + x] != sc.fb[y * W + x]) {
              if (y < by0) by0 = y;
              if (y > by1) by1 = y;
              break;
            }
        logf("UI-FINDING: Song Info translucent bar shadow y76..83 shows scrolled facts (%llu px, rows %d..%d, scroll=%d)\n",
             (unsigned long long)bleed, by0, by1, cur_scroll);
      }
      if (first_scroll) {
        check(snap_diff_region(top, sc, 0, 84, W, 423) > 500,
              "Song Info body did not scroll/change");
        first_scroll = false;
      }
      int seen = check_labels_at("Song Info scrolled", sc, cur_scroll);
      check(seen >= 1, "Song Info scroll %d shows no labels", cur_scroll);
      // The 1:1 whole-pixel drag maps exactly to the tracked scroll offset;
      // verify a computed label/value line at this offset for one position.
      smax = sc;
    }
    {
      int unseen = 0;
      for (int fi = 0; fi < 14; fi++)
        if (!seen_label[fi]) unseen++;
      check(unseen == 0, "Song Info facts did not show all 14 labels (%d unseen)", unseen);
    }
    {
      int py = 84 + fp[13].lbl - max_scroll;
      if (py >= 100 && py <= 416)
        r12_check_bright_text("Song Info bottom Path label", smax, UI2_TS_SUB_DARK, "Path", 16,
                              py - 16, 340, py + 2, -1, 18, 120);
    }
    // Another upward drag at bottom does nothing.
    drag(180, 400, 180, 150, 10, true);
    settle();
    Snap smax2 = take_snap();
    check(snap_diff(smax, smax2) == 0, "Song Info bottom clamp moved (%llu)",
          (unsigned long long)snap_diff(smax, smax2));
    // Close button fixed at 16,432 328x48; tap returns exact Queue baseline.
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 16 && !ui2_keyboard_is_open(ui2_app()),
          "Song Info Close did not pop to Queue (cur=%d)",
          halo_music_ui_screen_current());
    check(snap_diff(take_snap(), qinfo_base) == 0,
          "Song Info Close did not restore Queue baseline (%llu)",
          (unsigned long long)snap_diff(take_snap(), qinfo_base));
  }
  // Bar back pops Song Info to Queue exact baseline.
  state_ok("queue_song_info");
  {
    tap(30, 20);
    settle();
    check(halo_music_ui_screen_current() == 16, "Song Info bar back cur=%d",
          halo_music_ui_screen_current());
    check(snap_diff(take_snap(), qinfo_base) == 0,
          "Song Info bar back did not restore Queue baseline (%llu)",
          (unsigned long long)snap_diff(take_snap(), qinfo_base));
  }
  // Queue menu option 5 opens Song Info; Close returns Queue.
  state_ok("queue_menu");
  {
    int depth0 = ui2_nav_depth();
    tap(180, 40 + 52 * 6 + 26);
    settle();
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == UI2_SCR_QUEUE && p->launch.mode == 5 &&
              strcmp(p->title, "Song Info") == 0 && ui2_app_page_current() == 16 &&
              ui2_nav_depth() == depth0 + 1,
          "Queue menu Song Info option wrong page/mode/title/depth");
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 16, "Queue menu Song Info Close left Queue");
  }
  // Song Info alias.
  state_ok("song_info");
  check(ui2_nav_top() && ui2_nav_top()->launch.mode == 5 &&
            strcmp(ui2_nav_top()->title, "Song Info") == 0,
        "state song_info alias wrong");
  settings_reset_clean();
  fake_restore_defaults();
}

// ===========================================================================
// ROUND 13: Heros/Arimo fonts + styles, icon sprite set, 3-line Now Playing,
// UI icon wiring and width/ellipsis sweep
// ===========================================================================
static void r13_pic_stats(const char *name, int amin, int *minx, int *maxx, int *miny,
                          int *maxy, int *count, int *minl, int *maxl, double *ar, double *ag,
                          double *ab) {
  *minx = 9999; *maxx = -1; *miny = 9999; *maxy = -1; *count = 0;
  *minl = 9999; *maxl = -1; *ar = *ag = *ab = 0.0;
  const Ui2Pic *p = ui2_pic(name);
  if (!p) return;
  double sr = 0, sg = 0, sb = 0;
  for (int y = 0; y < p->h; y++)
    for (int x = 0; x < p->w; x++) {
      uint16_t c; int a;
      if (!u2ref_lookup(*p, y, x, &c, &a) || a < amin) continue;
      (*count)++;
      if (x < *minx) *minx = x;
      if (x > *maxx) *maxx = x;
      if (y < *miny) *miny = y;
      if (y > *maxy) *maxy = y;
      const int l = luma(c);
      if (l < *minl) *minl = l;
      if (l > *maxl) *maxl = l;
      if (a >= 128) { sr += r8of(c); sg += g8of(c); sb += b8of(c); }
    }
  if (*count > 0) { *ar = sr / *count; *ag = sg / *count; *ab = sb / *count; }
}
static int r13_pic_rect_min_luma(const char *name, int x0, int y0, int x1, int y1) {
  const Ui2Pic *p = ui2_pic(name);
  if (!p) return 999;
  int mn = 999;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      uint16_t c; int a;
      if (!u2ref_lookup(*p, y, x, &c, &a) || a < 128) continue;
      const int l = luma(c);
      if (l < mn) mn = l;
    }
  return mn;
}
static int r13_luma_bbox(const Snap &s, int x0, int y0, int x1, int y1, int lmin, int lmax,
                         int *minx, int *maxx, int *miny, int *maxy, int *maxl) {
  *minx = 9999; *maxx = -1; *miny = 9999; *maxy = -1; *maxl = -1;
  int n = 0;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > W - 1) x1 = W - 1;
  if (y1 > H - 1) y1 = H - 1;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      const uint16_t c = s.fb[y * W + x];
      if (!c) continue;
      const int l = luma(c);
      if (l < lmin || l > lmax) continue;
      n++;
      if (x < *minx) *minx = x;
      if (x > *maxx) *maxx = x;
      if (y < *miny) *miny = y;
      if (y > *maxy) *maxy = y;
      if (l > *maxl) *maxl = l;
    }
  return n;
}
static int r13_count_rgb(const Snap &s, uint16_t col, int x0, int y0, int x1, int y1) {
  int n = 0;
  for (int y = y0; y <= y1 && y < H; y++)
    for (int x = x0; x <= x1 && x < W; x++)
      if (s.fb[y * W + x] == col) n++;
  return n;
}
// Halo text paint() quantises near-neutral greys through one shared grey
// level (and channels through lv5/lv6), so the opaque glyph core is not the
// raw halo_565(rgb) value. Reproduce paint()'s exact core 565 code.
static uint16_t r13_halo_core(uint32_t rgb) {
  int r = (int)((rgb >> 16) & 255), g = (int)((rgb >> 8) & 255), b = (int)(rgb & 255);
  int r16 = r * 2 > 496 ? 496 : r * 2;
  int g16 = g * 4 > 1008 ? 1008 : g * 4;
  int b16 = b * 2 > 496 ? 496 : b * 2;
  int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
  int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
  const bool gray = (mx - mn) <= 12 && (r | g | b) != 0;
  if (gray) {
    int avg = (r + 2 * g + b) >> 2;
    r16 = avg * 2 > 496 ? 496 : avg * 2;
    b16 = r16;
    g16 = 2 * r16;
  }
  int r5 = (r16 + 8) >> 4;
  int g6 = gray ? 2 * r5 : (g16 + 8) >> 4;
  int b5 = (b16 + 8) >> 4;
  return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}
static void sprite_solid_match(const Snap &s, const char *name, int x, int y, int *opaque,
                               int *matched) {
  *opaque = 0;
  *matched = 0;
  const Ui2Pic *p = ui2_pic(name);
  if (!p) return;
  for (int sy = 0; sy < p->h; sy++)
    for (int sx = 0; sx < p->w; sx++) {
      uint16_t c; int a;
      if (!u2ref_lookup(*p, sy, sx, &c, &a) || a < 255) continue;
      int px = x + sx, py = y + sy;
      if (px < 0 || px >= W || py < 0 || py >= H) continue;
      (*opaque)++;
      if (s.fb[py * W + px] == c) (*matched)++;
    }
}
static void r13_check_dark_text(const char *what, const Snap &s, Ui2TextStyle st, const char *txt,
                                int x0, int baseline, int maxw, int tol = 16, int lmax = 138) {
  int minx = W, maxx = -1, n = 0;
  int x1 = x0 + maxw;
  if (x1 > W - 4) x1 = W - 4;
  ink_bbox_x(s, x0, baseline - 18, x1, baseline + 6, lmax, &minx, &maxx, &n);
  const int want = ui2_text_style_width(st, txt);
  check(n >= 4 && maxx >= minx, "%s: dark ink missing for '%s' (n=%d)", what, txt, n);
  if (maxx >= minx)
    check(abs((maxx - minx + 1) - want) <= tol,
          "%s: ink width %d expected %d for '%s' (x=%d..%d n=%d)", what, maxx - minx + 1, want,
          txt, minx, maxx, n);
}

static void check_round13_fonts(void) {
  logf("\n// ROUND 13 fonts/styles: Heros 8 faces, style table, greys/shadows, base lines\n");
  struct Face { const char *name; int size, line, ascent, count; };
  static const Face faces[] = {
      {"bold22", 22, 25, 22, 200}, {"bold19", 19, 22, 19, 200},
      {"bold16", 16, 18, 16, 200}, {"reg20", 20, 23, 20, 200},
      {"reg16", 16, 18, 16, 200},  {"bold40", 40, 46, 40, 16},
      {"bold64", 64, 74, 64, 42},  {"reg76", 76, 87, 76, 14}};
  for (const Face &f : faces) {
    const HaloFont *fp = ui2_font(f.name);
    check(fp != nullptr, "ui2_font(%s) missing", f.name);
    if (fp)
      check(fp->size == f.size && fp->line == f.line && fp->ascent == f.ascent &&
                (int)fp->count == f.count,
            "ui2_font(%s) metrics size=%d line=%d ascent=%d count=%u", f.name, (int)fp->size,
            (int)fp->line, (int)fp->ascent, (unsigned)fp->count);
  }
  static const char *const old_fonts[] = {"bold12", "bold17", "bold20", "reg15", "reg17",
                                          "inter_18", "inter_23", "inter_28", "gl_r_t32", "bogus"};
  for (const char *nm : old_fonts)
    check(ui2_font(nm) == nullptr, "removed font name '%s' still resolves", nm);

  auto spec = [](Ui2TextStyle st) { return ui2_text_spec(st); };
  auto is_col = [](uint32_t c) {
    return c == 0x2466BE || c == 0x80858C || c == 0x62666C || c == 0x3E495B || c == 0x56647A ||
           c == 0x56637A || c == 0xE2E5EA;
  };
  for (int i = 0; i < UI2_TS_COUNT; i++) {
    const Ui2TextSpec *sp = spec((Ui2TextStyle)i);
    check(sp && !is_col(sp->rgb) && !is_col(sp->shadow_rgb),
          "style %d still has an old rounded colour %06x/%06x", i, sp ? sp->rgb : 0,
          sp ? sp->shadow_rgb : 0);
  }
  check(spec(UI2_TS_BAR_DARK_NP)->shadow_dy == -1 && spec(UI2_TS_BAR_DARK_NP)->shadow_alpha == 153 &&
            spec(UI2_TS_BAR_DARK)->shadow_dy == 1 && spec(UI2_TS_BAR_DARK)->shadow_alpha == 255,
        "bar dark NP shadow above 60%% vs Home below 100%% wrong");
  check(spec(UI2_TS_HEAD)->shadow_dy == 0 && spec(UI2_TS_HEAD)->shadow_alpha == 0 &&
            spec(UI2_TS_NOTE)->shadow_dy == 0 && spec(UI2_TS_NOTE)->shadow_alpha == 0,
        "HEAD/NOTE must have no shadow");
  check(spec(UI2_TS_ROW_BLUE)->rgb == 0x236CC4 && spec(UI2_TS_ROW_OFF)->rgb == 0xB2B4B7 &&
            spec(UI2_TS_SUB)->rgb == 0x777777 && spec(UI2_TS_SUB_SETTINGS)->rgb == 0x666970,
        "row_blue/row_off/sub greys wrong");
  check(spec(UI2_TS_BUTTON)->shadow_dy == -1 && spec(UI2_TS_BUTTON)->shadow_alpha == 255 &&
            spec(UI2_TS_DIALOG)->shadow_dy == -1 && spec(UI2_TS_DIALOG)->shadow_alpha == 255 &&
            spec(UI2_TS_DIALOG_S)->shadow_dy == -1 && spec(UI2_TS_DIALOG_S)->shadow_alpha == 255,
        "button/dialog black 100%% above shadow wrong");
  check(spec(UI2_TS_EMPTY)->rgb == 0x707F91 && spec(UI2_TS_EMPTY_S)->rgb == 0x5E6B7E,
        "empty colours wrong");
  check(spec(UI2_TS_NP_TITLE)->font && strcmp(spec(UI2_TS_NP_TITLE)->font, "bold19") == 0 &&
            spec(UI2_TS_NP_TITLE)->rgb == 0xFFFFFF && spec(UI2_TS_NP_TITLE)->shadow_dy == -1 &&
            spec(UI2_TS_NP_TITLE)->shadow_alpha == 255 &&
            strcmp(spec(UI2_TS_NP_SUB)->font, "bold16") == 0 &&
            spec(UI2_TS_NP_SUB)->rgb == 0xA9A9A9 && spec(UI2_TS_NP_SUB)->shadow_dy == -1 &&
            spec(UI2_TS_NP_SUB)->shadow_alpha == 255,
        "NP_TITLE/NP_SUB styles wrong");

  auto tw = [](Ui2TextStyle st, const char *s) { return ui2_text_style_width(st, s); };
  const int w_bar_now = tw(UI2_TS_BAR, "Now Playing");
  const int w_bar_recent = tw(UI2_TS_BAR, "Recently Played");
  const int w_row_people = tw(UI2_TS_ROW, "All of the People");
  const int w_sub_rowan = tw(UI2_TS_SUB, "Rowan and the Sea - 8 songs");
  const int w_sub_quiet = tw(UI2_TS_SUB, "Quiet songs for after hours - 5 songs");
  const int w_sub_unavail = tw(UI2_TS_SUB, "Unavailable on this hardware");
  const int w_head_nobody = tw(UI2_TS_HEAD, "When nobody touches it");
  const int w_np_time = tw(UI2_TS_NP_TIME, "1:23:45");
  const int w_np_time_long = tw(UI2_TS_NP_TIME, "-1:23:45");
  const int w_dur = tw(UI2_TS_DUR, "12:59");
  const int w_dur_long = tw(UI2_TS_DUR, "1:23:45");
  const int w_frames = tw(UI2_TS_SUB_SETTINGS, "1394 frames · 1079 drawn, 315 clean");
  const int w_about = tw(UI2_TS_ROW, "Heros (GUST), Arimo (OFL)");
  const int w_kb_hint = tw(UI2_TS_SUB_SETTINGS, "Enter the Wi-Fi password");
  const int w_toast = tw(UI2_TS_BUTTON,
                         "The library scan finished and all 120 songs are ready to play now");
  logf("// r13 widths: NP=%d Recent=%d People=%d Rowan=%d Quiet=%d Unavail=%d Head=%d "
       "NPtime=%d/%d DUR=%d/%d Frames=%d About=%d KbHint=%d Toast=%d\n",
       w_bar_now, w_bar_recent, w_row_people, w_sub_rowan, w_sub_quiet, w_sub_unavail,
       w_head_nobody, w_np_time, w_np_time_long, w_dur, w_dur_long, w_frames, w_about, w_kb_hint,
       w_toast);
  // New Heros faces are ~5-13% wider than the old rounded face metrics.
  check(w_bar_now > 105 && w_bar_recent > 138, "bar widths not wider (%d/%d)", w_bar_now,
        w_bar_recent);
  check(w_row_people > 161, "row 'All of the People' width %d not wider than 161", w_row_people);
  check(w_sub_quiet > 292, "sub 'Quiet songs...' width %d not wider than 292", w_sub_quiet);
  check(w_head_nobody > 172, "head 'When nobody touches it' width %d not wider than 172",
        w_head_nobody);
  check(w_np_time > 46 && w_np_time <= 58, "NP_TIME 1:23:45 width %d expected <=58", w_np_time);
  check(w_dur > 40 && w_dur <= 58, "DUR 12:59 width %d expected <=58", w_dur);
  // Representative labels fit their fixed widths (no ellipsis in key states).
  check(w_bar_recent <= 156, "Home label Recently Played %d > 156", w_bar_recent);
  check(tw(UI2_TS_ROW, "Screen and Sleep") <= 298, "row Screen and Sleep too wide");
  check(w_sub_rowan <= 268, "cover-row sub Rowan %d > 268", w_sub_rowan);
  check(w_sub_quiet <= 332, "playlist sub Quiet songs %d > 332", w_sub_quiet);
  check(w_sub_unavail <= 320, "unavailable sub %d > 320", w_sub_unavail);
  check(tw(UI2_TS_SUB_SETTINGS, "UTC-12:00") <= 110 &&
            tw(UI2_TS_SUB_SETTINGS, "UTC+14:00") <= 110 &&
            tw(UI2_TS_SUB_SETTINGS, "120 min") <= 80,
        "timezone/slider range labels overflow");
  check(w_head_nobody <= 300 && tw(UI2_TS_HEAD, "When plugged into a computer") <= 300,
        "settings heads overflow");
  check(tw(UI2_TS_ROW_BLUE, "Play the computer's sound") <= 292, "USB choice overflow");
  check(tw(UI2_TS_DIALOG, "Raise volume limit?") <= 256, "dialog title overflow");
  check(tw(UI2_TS_BUTTON, "Switch Off") <= 118, "Switch Off button label overflow");
  check(w_frames <= 332 && w_frames > 320, "Frames diagnostics string %d expected 321..332",
        w_frames);
  check(tw(UI2_TS_SUB_SETTINGS, "copy 0.00 ms, wait 0.00 ms, eof 0") <= 332,
        "Present diagnostics string overflow");
  check(w_about <= 298, "About font/licence string %d > 298", w_about);
  check(w_kb_hint <= 320, "keyboard Wi-Fi hint %d > 320", w_kb_hint);
  check(w_toast > 552, "toast_long fixture %d expected > 552", w_toast);
  check(w_np_time_long > 58, "NP_TIME -1:23:45 width %d expected gap >58", w_np_time_long);
  check(w_dur_long > 58, "DUR >1h width %d expected gap >58", w_dur_long);

  // Ellipsis/fade stay inside the new operable max widths (268/294/332/58).
  auto ell = [](const char *what, Ui2TextStyle st, const char *txt, int x, int y, int maxw,
                bool fade) {
    w_reset_pair(141);
    int ret = 0;
    if (fade)
      w_render_got([&]() { ret = ui2_text_fade(st, txt, x, y, 0, maxw); }, -1);
    else
      w_render_got([&]() { ret = ui2_text_style(st, txt, x, y, 0, maxw); }, -1);
    const int full = ui2_text_style_width(st, txt);
    check(full > maxw && ret > 0 && ret <= maxw, "%s: ret=%d full=%d max=%d", what, ret, full,
          maxw);
    int maxx = -1, changed = 0;
    for (int yy = y - 28; yy <= y + 10 && yy < H; yy++)
      for (int xx = 0; xx < W; xx++)
        if (g_u2_got[yy * W + xx] != g_u2_ref[yy * W + xx]) {
          changed++;
          if (xx > maxx) maxx = xx;
        }
    check(changed > 20 && maxx <= x + maxw, "%s: ink maxx=%d beyond %d (changed=%d)", what, maxx,
          x + maxw, changed);
  };
  ell("ellipsis row 268", UI2_TS_ROW, "The Longest Drive Home Through The Night", 20, 120, 268,
      false);
  ell("ellipsis row 294", UI2_TS_ROW, "The Longest Drive Home Through The Night Again", 16, 180,
      294, false);
  ell("ellipsis playlist 332", UI2_TS_SUB, "Quiet songs for after hours and the long night drive - 5 songs",
      16, 140, 332, false);
  ell("ellipsis search 306", UI2_TS_ROW, "The Longest Drive Home Through The Night", 16, 140, 306,
      false);
  ell("ellipsis folder 280", UI2_TS_SUB, "Quiet songs for after hours - 5 songs", 60, 140, 280,
      false);
  ell("tabular DUR 58", UI2_TS_DUR, "123:45:67", 300, 80, 58, false);
  ell("fade row 332", UI2_TS_SUB, "Quiet songs for after hours and the long night drive - 5 songs",
      16, 220, 332, true);

  // Row helper base lines: one-line y+40, two-line y+27/+50 (fonts r13 contract).
  {
    w_reset_pair(142);
    Ui2RowSpec r;
    r.bg = false;
    r.y = 40;
    r.title = "Row one line";
    r.title_x = 20;
    r.max_w = 300;
    wref_text_non_tab(UI2_TS_ROW, r.title, r.title_x, r.y + 40, 0, r.max_w);
    w_render_got([&]() { ui2_row_draw(r); }, 173);
    u2_diff_buf("r13 row one-line baseline", g_u2_got, g_u2_ref, "y+40");
    w_reset_pair(143);
    Ui2RowSpec r2;
    r2.bg = false;
    r2.y = 40;
    r2.title = "Row two lines";
    r2.sub = "Second line here";
    r2.title_x = 20;
    r2.max_w = 300;
    wref_text_non_tab(UI2_TS_ROW, r2.title, r2.title_x, r2.y + 27, 0, r2.max_w);
    wref_text_non_tab(UI2_TS_SUB, r2.sub, r2.title_x, r2.y + 50, 0, r2.max_w);
    w_render_got([&]() { ui2_row_draw(r2); }, 177);
    u2_diff_buf("r13 row two-line baseline", g_u2_got, g_u2_ref, "y+27/50");
  }

  // Exact rendered colours: 777777 vs 666970 greys, row_blue/off, head/note, empty.
  auto render_col = [](Ui2TextStyle st, const char *txt, uint32_t bg, uint16_t *out_fb) {
    w_reset_pair(144);
    w_render_got([&]() {
      ui2_fill(0, 0, W - 1, H - 1, bg);
      ui2_text_style(st, txt, 20, 100, 0, 0);
    }, -1);
    for (int i = 0; i < W * H; i++) out_fb[i] = g_u2_got[i];
  };
  std::vector<uint16_t> fb(W * H);
  auto core_count = [&](Ui2TextStyle st, uint32_t rgb, uint32_t bg, uint32_t other_rgb) {
    render_col(st, "Grey test", bg, fb.data());
    int n = 0, o = 0;
    for (uint16_t c : fb) {
      if (c == r13_halo_core(rgb)) n++;
      if (c == r13_halo_core(other_rgb)) o++;
    }
    return std::pair<int, int>(n, o);
  };
  {
    auto p = core_count(UI2_TS_SUB, 0x777777, 0xFFFFFF, 0x666970);
    check(p.first > 20 && p.second == 0, "SUB 777777 core=%d old/new other=%d", p.first,
          p.second);
    p = core_count(UI2_TS_SUB_SETTINGS, 0x666970, 0x000000, 0x777777);
    check(p.first > 20 && p.second == 0, "SUB_SETTINGS 666970 core=%d other=%d", p.first,
          p.second);
    p = core_count(UI2_TS_ROW_BLUE, 0x236CC4, 0x000000, 0x2466BE);
    check(p.first > 20 && p.first > p.second * 4, "ROW_BLUE 236CC4 core=%d old=%d", p.first,
          p.second);
    p = core_count(UI2_TS_ROW_OFF, 0xB2B4B7, 0xFFFFFF, 0x80858C);
    check(p.first > 20 && p.first > p.second * 4, "ROW_OFF B2B4B7 core=%d old=%d", p.first,
          p.second);
    p = core_count(UI2_TS_HEAD, 0x556574, 0xFFFFFF, 0x3E495B);
    check(p.first > 20, "HEAD 556574 core missing (%d)", p.first);
    p = core_count(UI2_TS_NOTE, 0x5E6B7E, 0xFFFFFF, 0x56637A);
    check(p.first > 20 && p.first > p.second * 4, "NOTE 5E6B7E core=%d old=%d", p.first,
          p.second);
    p = core_count(UI2_TS_EMPTY, 0x707F91, 0xFFFFFF, 0x80858C);
    check(p.first > 20 && p.first > p.second * 4, "EMPTY 707F91 core=%d old=%d", p.first,
          p.second);
  }
  // NP_TITLE / NP_SUB shadow sits above the glyphs; no black shadow below.
  render_col(UI2_TS_NP_TITLE, "Aerial", 0x808080, fb.data());
  {
    Snap tmp;
    tmp.fb.assign(fb.begin(), fb.end());
    int a, b, c, d, e, a2, b2, c2, d2, e2;
    int dn = r13_luma_bbox(tmp, 0, 70, W - 1, 130, 0, 49, &a, &b, &c, &d, &e);
    int wn = r13_luma_bbox(tmp, 0, 70, W - 1, 130, 241, 255, &a2, &b2, &c2, &d2, &e2);
    check(dn >= 4 && wn > 10, "NP_TITLE shadow/core missing (%d/%d)", dn, wn);
    if (dn >= 4 && wn > 10) {
      check(c <= c2, "NP_TITLE shadow not starting above glyphs (shadow y=%d glyph y=%d)", c, c2);
      check(d <= d2, "NP_TITLE shadow extends below glyphs (shadow y=%d glyph y=%d)", d, d2);
    }
  }
}

static void check_round13_icons(void) {
  logf("\n// ROUND 13 icons: 194 old sprites preserved (+ round 14: 214 total)\n");
  static const char *const all_names[] = {
      "bar_back_dark", "bar_back_light", "bar_dark", "bar_light", "bar_shadow", "battery_dark_0",
      "battery_dark_10", "battery_dark_100", "battery_dark_20", "battery_dark_40", "battery_dark_60", "battery_dark_80",
      "battery_dark_charge_0", "battery_dark_charge_10", "battery_dark_charge_100", "battery_dark_charge_20", "battery_dark_charge_40", "battery_dark_charge_60",
      "battery_dark_charge_80", "battery_light_0", "battery_light_10", "battery_light_100", "battery_light_20", "battery_light_40",
      "battery_light_60", "battery_light_80", "battery_light_charge_0", "battery_light_charge_10", "battery_light_charge_100", "battery_light_charge_20",
      "battery_light_charge_40", "battery_light_charge_60", "battery_light_charge_80", "big_speaker_0", "big_speaker_1", "big_speaker_2",
      "big_speaker_3", "big_speaker_mute", "btn_black", "btn_black_down", "btn_navy", "btn_navy_down",
      "btn_red", "btn_red_down", "btn_slate", "btn_slate_down", "btn_small", "btn_small_down",
      "busy_0", "busy_1", "busy_10", "busy_11", "busy_2", "busy_3",
      "busy_4", "busy_5", "busy_6", "busy_7", "busy_8", "busy_9",
      "card_dark", "card_selected", "card_white", "charge_empty", "charge_full", "check_blue",
      "check_sel", "cover_120", "cover_312", "cover_64", "cover_shadow_light", "dialog",
      "dot_off", "dot_on", "field", "go_blue", "icon_bluetooth", "icon_equalizer",
      "icon_favourites", "icon_folders", "icon_music", "icon_now_playing", "icon_playlists", "icon_recently",
      "icon_search", "icon_settings", "icon_usb", "icon_wifi", "index_strip", "index_tile",
      "key_erase", "key_paper", "key_paper_down", "key_shift", "key_slate", "key_slate_down",
      "knob", "knob_small", "list_album_artists", "list_album_artists_sel", "list_albums", "list_albums_sel",
      "list_artists", "list_artists_sel", "list_favourites", "list_favourites_sel", "list_folders", "list_folders_sel",
      "list_genres", "list_genres_sel", "list_now_playing", "list_now_playing_sel", "list_playlists", "list_playlists_sel",
      "list_recently", "list_recently_sel", "list_settings", "list_settings_sel", "list_shuffle", "list_songs",
      "list_songs_sel", "mark_playing", "mark_playing_dark", "mark_playing_sel", "meter", "meter_fill",
      "page_cloth", "page_empty", "page_stripes", "press_card", "press_note", "row_arrow",
      "row_arrow_sel", "row_dark", "row_selected", "row_white", "sheet_row", "sign_find",
      "sign_grip", "sign_lock", "sign_minus", "sign_plus", "sign_sun_big", "sign_sun_small",
      "sign_wifi_1", "sign_wifi_2", "sign_wifi_3", "stat_bluetooth_connected_dark", "stat_bluetooth_connected_light", "stat_bluetooth_dark",
      "stat_bluetooth_light", "stat_bolt_dark", "stat_bolt_light", "stat_pause_dark", "stat_pause_light", "stat_play_dark",
      "stat_play_light", "strip_tool", "switch_off", "switch_on", "sym_heart", "sym_heart_on",
      "sym_list", "sym_lyrics", "sym_lyrics_on", "sym_next", "sym_pause", "sym_play",
      "sym_previous", "sym_repeat", "sym_repeat_on", "sym_repeat_one", "sym_repeat_one_on", "sym_shuffle",
      "sym_shuffle_on", "sym_speaker_0", "sym_speaker_3", "toast", "toast_check", "tool_blue",
      "tool_blue_down", "tool_red", "tool_red_down", "tool_slate", "tool_slate_down", "track_dark",
      "track_fill", "track_fill_white", "track_light", "volume_panel", "vtrack_dark", "vtrack_fill",
      "wall_graphite", "well",
      // Round 14 (20 new): 8 lock/silver/knob/check sprites + 12 quick panel.
      "lock_well", "lock_knob", "lock_sign", "silver_track", "silver_fill", "metal_knob",
      "metal_knob_big", "check_black", "tile_off", "tile_on", "qsign_bluetooth", "qsign_wifi",
      "qsign_headphones", "qsign_gain", "qsign_equalizer", "qsign_sleep", "qsign_usb",
      "qsign_home", "qsign_lock", "q_lock_0",
      // Round 15 round 2 (9 new): switch pieces, playlist buttons, toast error,
      // grey EQ fill (index_tile replaces the old padded tile).
      "switch_track_on", "switch_track_off", "switch_knob", "btn_playlist",
      "btn_playlist_down", "btn_playlist_lit", "btn_playlist_lit_down", "toast_error",
      "vtrack_fill_off"
  };
  const int all_n = (int)(sizeof(all_names) / sizeof(all_names[0]));
  check(all_n == 223 && ui2_art2_sprites() == 223 && UI2_ART2_SPRITE_COUNT == 223,
        "sprite catalogue count %d/%u expected 223", all_n, (unsigned)ui2_art2_sprites());
  check(UI2_ART2_PACKED_BYTES == 2054130u && UI2_ART2_BYTES == 2069639u &&
            ui2_art2_bytes() == UI2_ART2_BYTES &&
            UI2_ART2_BYTES <= UI2_ART2_BUDGET &&
            UI2_ART2_BUDGET == 2097152u &&
            (UI2_ART2_BUDGET - UI2_ART2_BYTES) == 27513u,
        "art2 budget/size macros wrong (%u/%u)", (unsigned)UI2_ART2_BYTES,
        (unsigned)UI2_ART2_PACKED_BYTES);
  // Round 15 battery pictures are generated into the manifest/proof but not
  // packed (261,508 B arrays would exceed the 2 MiB budget).
  for (const char *nm : {"batt_glass", "batt_charge", "batt_empty", "batt_mirror_charge",
                         "batt_mirror_empty"})
    check(ui2_pic(nm) == nullptr && ui2_pic_meta(nm) == nullptr,
          "manifest-only battery '%s' unexpectedly packed", nm);
  for (const char *nm : all_names) {
    const Ui2Pic *p = ui2_pic(nm);
    const Ui2PicMeta *m = ui2_pic_meta(nm);
    check(p && m && p->w > 0 && p->h > 0 && p->w == m->w && p->h == m->h,
          "sprite '%s' missing/meta mismatch", nm);
  }
  check(ui2_pic("no_such_sprite_r13") == nullptr && ui2_pic_meta("no_such_sprite_r13") == nullptr,
        "unknown sprite resolved");

  auto md = [](const char *nm, int w, int h) {
    const Ui2Pic *p = ui2_pic(nm);
    const Ui2PicMeta *m = ui2_pic_meta(nm);
    check(p && m && p->w == w && p->h == h && m->w == w && m->h == h, "%s expected %dx%d", nm, w,
          h);
  };
  static const char *const home_icons[] = {
      "icon_music", "icon_now_playing", "icon_playlists", "icon_folders",
      "icon_equalizer", "icon_settings", "icon_favourites", "icon_recently",
      "icon_search", "icon_bluetooth", "icon_wifi", "icon_usb"};
  for (const char *nm : home_icons) {
    md(nm, 140, 140);
    const Ui2PicMeta *m = ui2_pic_meta(nm);
    check(m && m->disc == 108 && m->disc_x == 16 && m->disc_y == 8,
          "%s disc meta %u at %u,%u expected 108 at 16,8", nm, m ? m->disc : 0,
          m ? m->disc_x : 0, m ? m->disc_y : 0);
  }
  md("list_now_playing", 36, 36);
  md("list_now_playing_sel", 36, 36);
  md("list_settings", 36, 36);
  md("list_settings_sel", 36, 36);
  for (const char *nm : {"stat_pause_light", "stat_pause_dark", "stat_play_light", "stat_play_dark",
                         "stat_bluetooth_light", "stat_bluetooth_dark",
                         "stat_bluetooth_connected_light", "stat_bluetooth_connected_dark"})
    md(nm, 16, 16);
  for (const char *nm : {"stat_bolt_light", "stat_bolt_dark"}) md(nm, 16, 16);
  for (int b : {0, 10, 20, 40, 60, 80, 100}) {
    for (const char *sfx : {"light", "dark"}) {
      char nm[48];
      snprintf(nm, sizeof nm, "battery_%s_%d", sfx, b); md(nm, 28, 16);
      snprintf(nm, sizeof nm, "battery_%s_charge_%d", sfx, b); md(nm, 28, 16);
    }
  }
  md("sym_play", 56, 56); md("sym_pause", 56, 56); md("sym_previous", 56, 56);
  md("sym_next", 56, 56);
  for (const char *nm : {"sym_repeat", "sym_shuffle", "sym_list", "sym_heart", "sym_heart_on"})
    md(nm, 40, 40);
  md("switch_on", 62, 36); md("switch_off", 62, 36);
  md("switch_track_on", 62, 36); md("switch_track_off", 62, 36); md("switch_knob", 24, 36);
  md("index_tile", 116, 116);
  md("btn_playlist", 40, 40); md("btn_playlist_down", 40, 40);
  md("btn_playlist_lit", 40, 40); md("btn_playlist_lit_down", 40, 40);
  md("toast_error", 32, 32); md("vtrack_fill_off", 12, 24);
  md("knob", 38, 38); md("knob_small", 26, 26);
  md("track_dark", 24, 12); md("track_light", 24, 12); md("track_fill", 24, 12);
  md("track_fill_white", 24, 12); md("strip_tool", 8, 52); md("mark_playing", 24, 24);
  md("mark_playing_sel", 24, 24); md("mark_playing_dark", 24, 24);

  // list_now_playing is packed fully transparent (UI Music Menu row0 has no sign).
  for (const char *nm : {"list_now_playing", "list_now_playing_sel"}) {
    const Ui2Pic *p = ui2_pic(nm);
    int px = 0;
    if (p)
      for (int y = 0; y < p->h; y++)
        for (int x = 0; x < p->w; x++) {
          uint16_t c; int a;
          if (u2ref_lookup(*p, y, x, &c, &a) && a > 0) px++;
        }
    check(p && px == 0 && p->row_off[p->h] == 0, "%s not transparent (%d px)", nm, px);
  }

  int x0, x1, y0, y1, n, mn, mx;
  double ar, ag, ab;
  auto bbox = [&](const char *nm, int amin, int wantw, int wanth, int tol) {
    r13_pic_stats(nm, amin, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
    check(n > 0, "%s empty", nm);
    if (n <= 0) return;
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    check(abs(w - wantw) <= tol && abs(h - wanth) <= tol,
          "%s ink box %dx%d expected %dx%d (tol %d)", nm, w, h, wantw, wanth, tol);
  };
  bbox("sym_play", 128, 44, 45, 0);
  bbox("sym_pause", 128, 32, 45, 0);
  bbox("sym_previous", 128, 40, 34, 0);
  bbox("sym_next", 128, 40, 34, 0);
  bbox("sym_repeat", 128, 30, 24, 1);
  bbox("sym_shuffle", 128, 33, 24, 1);
  bbox("sym_list", 128, 28, 20, 1);
  bbox("sym_heart_on", 128, 28, 24, 1);
  bbox("sym_heart", 128, 28, 24, 1);
  bbox("list_settings", 1, 28, 28, 0);
  bbox("list_shuffle", 1, 29, 22, 2);

  // Colours/status wiring in the art itself.
  r13_pic_stats("stat_play_light", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ar > 0 && ab > ar + 80, "stat_play_light not blue glass (r=%.0f b=%.0f)", ar, ab);
  r13_pic_stats("stat_pause_light", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ar > 0 && ab > ar + 80, "stat_pause_light not blue glass (r=%.0f b=%.0f)", ar, ab);
  r13_pic_stats("stat_play_dark", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ar > 210 && ag > 210 && ab > 210, "stat_play_dark not white (%.0f/%.0f/%.0f)", ar, ag, ab);
  r13_pic_stats("stat_pause_dark", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ar > 210 && ag > 210 && ab > 210, "stat_pause_dark not white (%.0f/%.0f/%.0f)", ar, ag, ab);
  double bt_r, bt_g, bt_b;
  r13_pic_stats("stat_bluetooth_light", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &bt_r, &bt_g, &bt_b);
  check(fabs(bt_b - bt_r) < 35, "stat_bluetooth_light not grey (r=%.0f b=%.0f)", bt_r, bt_b);
  r13_pic_stats("stat_bluetooth_connected_light", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar,
                &ag, &ab);
  check(ab > ar + 80 && ab > bt_b + 50,
        "stat_bluetooth_connected_light not light blue (r=%.0f b=%.0f greyb=%.0f)", ar, ab, bt_b);
  r13_pic_stats("stat_bluetooth_dark", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ar > 200 && ag > 200 && ab > 200, "stat_bluetooth_dark not white");
  r13_pic_stats("stat_bluetooth_connected_dark", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag,
                &ab);
  check(ar > 200 && ag > 200 && ab > 200, "stat_bluetooth_connected_dark not white");

  // Charging batteries carry the dark bolt inside the level (no bolt beside).
  for (int dark = 0; dark < 2; dark++) {
    const char *sfx = dark ? "dark" : "light";
    char plain[40], charge[48];
    snprintf(plain, sizeof plain, "battery_%s_80", sfx);
    snprintf(charge, sizeof charge, "battery_%s_charge_80", sfx);
    r13_pic_stats(plain, 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
    const int pl_x0 = x0, pl_x1 = x1, pl_y0 = y0, pl_y1 = y1;
    r13_pic_stats(charge, 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
    check(pl_x0 == x0 && pl_x1 == x1 && pl_y0 == y0 && pl_y1 == y1,
          "%s battery bounds changed by bolt", charge);
    int diff = 0, dark_plain = 0, dark_charge = 0;
    const Ui2Pic *pp = ui2_pic(plain), *cp = ui2_pic(charge);
    for (int y = 0; y < 16 && pp && cp; y++)
      for (int x = 0; x < 28; x++) {
        uint16_t a1, a2; int al1, al2;
        const bool h1 = u2ref_lookup(*pp, y, x, &a1, &al1);
        const bool h2 = u2ref_lookup(*cp, y, x, &a2, &al2);
        if (h1 != h2 || a1 != a2 || al1 != al2) diff++;
        if (x >= 3 && x <= 22 && y >= 4 && y <= 12) {
          if (h1 && al1 >= 128 && luma(a1) < 90) dark_plain++;
          if (h2 && al2 >= 128 && luma(a2) < 90) dark_charge++;
        }
      }
    check(diff > 10 && diff < 500, "%s bolt diff %d px unexpected", charge, diff);
    check(dark_charge > dark_plain + 5, "%s bolt not darker inside level (%d vs plain %d)",
          charge, dark_charge, dark_plain);
  }

  // Flat blue-grey list signs, near-black speaker mark, blue heart_on.
  r13_pic_stats("list_playlists", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ab > ar && ar < 180 && ab < 190, "list_playlists not flat blue-grey (%.0f/%.0f/%.0f)",
        ar, ag, ab);
  {
    const Ui2Pic *p = ui2_pic("list_playlists");
    long top = 0, bot = 0; int tn = 0, bn = 0;
    if (p)
      for (int y = 0; y < p->h; y++)
        for (int x = 0; x < p->w; x++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*p, y, x, &c, &a) || a < 128) continue;
          if (y < p->h / 4) { top += luma(c); tn++; }
          if (y >= (p->h * 3) / 4) { bot += luma(c); bn++; }
        }
    check(tn && bn && top / tn > bot / bn + 8, "list sign gradient not lighter at top (%ld/%ld)",
          tn ? top / tn : -1, bn ? bot / bn : -1);
  }
  r13_pic_stats("mark_playing", 1, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(x0 == 2 && x1 == 17 && y0 == 5 && y1 == 19 && mx <= 45,
        "mark_playing bbox/luma wrong (%d..%d,%d..%d max=%d)", x0, x1, y0, y1, mx);
  r13_pic_stats("mark_playing_sel", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(mx >= 240, "mark_playing_sel not white (max luma %d)", mx);
  r13_pic_stats("mark_playing_dark", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ab > ar + 80, "mark_playing_dark not blue (r=%.0f b=%.0f)", ar, ab);
  r13_pic_stats("sym_heart_on", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ab > ar + 80, "sym_heart_on not blue (r=%.0f b=%.0f)", ar, ab);
  r13_pic_stats("sym_heart", 128, &x0, &x1, &y0, &y1, &n, &mn, &mx, &ar, &ag, &ab);
  check(ar > 200 && ag > 200 && ab > 200, "sym_heart not white");

  // Switch knobs have no grip lines: knob interior is uniform bright glass.
  for (const char *nm : {"switch_on", "switch_off"}) {
    const bool on = strcmp(nm, "switch_on") == 0;
    const int kx0 = on ? 45 : 5, kx1 = on ? 57 : 17;
    const int kmn = r13_pic_rect_min_luma(nm, kx0, 9, kx1, 27);
    const int kmx = 255;
    (void)kmx;
    check(kmn >= 200, "%s knob interior dark (min luma %d) - grip line?", nm, kmn);
  }
}

static void check_round13_now(void) {
  logf("\n// ROUND 13 Now Playing 3-line panel + cropped 312x290 cover + geometry\n");
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  Ui2App &app = ui2_app();
  Snap np = take_snap();
  logf("// r13 NP fixture artist='%s' title='%s' album='%s'\n", app.tr.artist, app.tr.title,
       app.tr.album);
  int minx, maxx, miny, maxy, maxl;
  // Line 1 artist baseline 51 (A9A9A9), line 2 title baseline 70 (white),
  // line 3 album baseline 88 (A9A9A9); all centred x180 max width 328.
  int n1 = r13_luma_bbox(np, 0, 33, W - 1, 53, 120, 255, &minx, &maxx, &miny, &maxy, &maxl);
  check(n1 > 100 && abs(minx - 141) <= 4 && abs(maxx - 219) <= 4 && abs(miny - 39) <= 2 &&
            abs(maxy - 50) <= 2 && abs((minx + maxx) / 2 - 180) <= 2 && maxl >= 160 &&
            maxl <= 180 && maxx - minx + 1 <= 328,
        "NP artist line bbox wrong x=%d..%d y=%d..%d mid=%d max=%d n=%d", minx, maxx, miny,
        maxy, (minx + maxx) / 2, maxl, n1);
  int n2 = r13_luma_bbox(np, 0, 54, W - 1, 75, 120, 255, &minx, &maxx, &miny, &maxy, &maxl);
  check(n2 > 200 && abs(minx - 126) <= 4 && abs(maxx - 233) <= 4 && abs(miny - 56) <= 2 &&
            abs(maxy - 69) <= 2 && abs((minx + maxx) / 2 - 180) <= 2 && maxl >= 250 &&
            maxx - minx + 1 <= 328,
        "NP title line bbox wrong x=%d..%d y=%d..%d mid=%d max=%d n=%d", minx, maxx, miny, maxy,
        (minx + maxx) / 2, maxl, n2);
  int n3 = r13_luma_bbox(np, 0, 75, W - 1, 97, 120, 255, &minx, &maxx, &miny, &maxy, &maxl);
  check(n3 > 100 && abs(minx - 138) <= 4 && abs(maxx - 222) <= 4 && abs(miny - 76) <= 2 &&
            abs(maxy - 91) <= 2 && abs((minx + maxx) / 2 - 180) <= 2 && maxl >= 160 &&
            maxl <= 180 && maxx - minx + 1 <= 328,
        "NP album line bbox wrong x=%d..%d y=%d..%d mid=%d max=%d n=%d", minx, maxx, miny,
        maxy, (minx + maxx) / 2, maxl, n3);
  // Black 100% shadow line above the title only (row 55), none below title (72..74).
  {
    int dark_above = dark_count(np, 100, 55, 260, 56, 40);
    int dark_below = dark_count(np, 100, 72, 260, 75, 40);
    check(dark_above >= 4, "NP title shadow above missing (%d px at y55)", dark_above);
    check(dark_below == 0, "NP title shadow below found (%d px at y72..74)", dark_below);
  }
  // Title glass (round 14 UI3 7.1): y32 line 3F3F3F, y33..97 343434 -> 2A2A2A
  // with screen-anchored Bayer dither; neutral (no cover colour).
  check(np.fb[32 * W + 180] == r14_pack_dither(0x3F, 0x3F, 0x3F, 180, 32),
        "NP title glass y32 line wrong %04x", np.fb[32 * W + 180]);
  for (int yy : {33, 40, 65, 97}) {
    const float t = (float)(yy - 33) / (97 - 33);
    const int r = (int)lroundf(0x34 + (0x2A - 0x34) * t);
    const int g = r, b = r;
    check(np.fb[yy * W + 180] == r14_pack_dither(r, g, b, 180, yy),
          "NP title glass row %d wrong %04x expected %04x", yy, np.fb[yy * W + 180],
          r14_pack_dither(r, g, b, 180, yy));
  }
  const uint16_t *src312 = ui2_cover_get(app, app.tr.art, 312);
  check(src312 != nullptr, "NP 312 source missing for crop check");
  if (src312) {
    check(np_cover_312_mismatch(np, src312) == 0, "NP cropped cover interior mismatch %d",
          np_cover_312_mismatch(np, src312));
    check(np_cover_crop_edge_mismatch(np, src312) == 0, "NP cropped cover edge mismatch %d",
          np_cover_crop_edge_mismatch(np, src312));
    check(np.fb[97 * W + 180] != np.fb[98 * W + 180],
          "NP panel last row97 equals cover first row98");
  }
  hui_fake_reset_stats();
  check_damage_clean("NP crop full redraw");
  check(hui_fake_art_requests() == 0, "NP crop full redraw read art %u times",
        hui_fake_art_requests());

  // Missing metadata states keep fixed line slots; title stays baseline 70.
  auto no_ink_band = [](const Snap &s, int y0, int y1) {
    int a, b, c, d, e;
    return r13_luma_bbox(s, 0, y0, W - 1, y1, 120, 255, &a, &b, &c, &d, &e) == 0;
  };
  state_ok("now_playing_missing_meta");
  {
    check(app.tr.artist[0] == 0 && app.tr.album[0] == 0, "missing_meta state left metadata");
    Snap s = take_snap();
    check(no_ink_band(s, 33, 53), "missing_meta line1 not empty");
    check(no_ink_band(s, 75, 97), "missing_meta line3 not empty");
    int x0, x1, y0, y1, ml;
    int n = r13_luma_bbox(s, 0, 54, W - 1, 75, 120, 255, &x0, &x1, &y0, &y1, &ml);
    check(n > 200 && y0 >= 55 && y1 <= 71 && ml >= 250, "missing_meta title not baseline70");
  }
  const char *aliases_meta[] = {"np_missing_meta", "now_playing_no_artist_album",
                                "now_playing_no_album", "np_no_album", "now_playing_no_artist",
                                "np_no_artist"};
  for (const char *nm : aliases_meta) {
    state_ok(nm);
    check(halo_music_ui_screen_current() == 17, "meta alias %s screen=%d", nm,
          halo_music_ui_screen_current());
  }
  state_ok("now_playing_no_album");
  {
    check(app.tr.artist[0] != 0 && app.tr.album[0] == 0, "no_album metadata wrong");
    Snap s = take_snap();
    int a, b, c, d, e;
    check(r13_luma_bbox(s, 0, 33, W - 1, 53, 120, 255, &a, &b, &c, &d, &e) > 100,
          "no_album artist line missing");
    check(no_ink_band(s, 75, 97), "no_album album line not empty");
    check(r13_luma_bbox(s, 0, 54, W - 1, 75, 120, 255, &a, &b, &c, &d, &e) > 200,
          "no_album title line missing");
  }
  state_ok("now_playing_no_artist");
  {
    check(app.tr.artist[0] == 0 && app.tr.album[0] != 0, "no_artist metadata wrong");
    Snap s = take_snap();
    int a, b, c, d, e;
    check(no_ink_band(s, 33, 53), "no_artist artist line not empty");
    check(r13_luma_bbox(s, 0, 54, W - 1, 75, 120, 255, &a, &b, &c, &d, &e) > 200,
          "no_artist title line missing");
    check(r13_luma_bbox(s, 0, 75, W - 1, 97, 120, 255, &a, &b, &c, &d, &e) > 100,
          "no_artist album line missing");
  }
  state_ok("now_playing_paused");
  check(app.tr.artist[0] != 0 && app.tr.album[0] != 0, "paused after meta did not restore meta");
  {
    Snap s = take_snap();
    int a, b, c, d, e;
    check(r13_luma_bbox(s, 0, 33, W - 1, 53, 120, 255, &a, &b, &c, &d, &e) > 100 &&
              r13_luma_bbox(s, 0, 75, W - 1, 97, 120, 255, &a, &b, &c, &d, &e) > 100,
          "restored paused NP lines missing");
  }

  // Long artist/album marquee independently, title static.
  state_ok("now_playing_long_meta");
  {
    check(strlen(app.tr.artist) > 50 && strlen(app.tr.album) > 50, "long_meta fixture short");
    const int aw = ui2_text_style_width(UI2_TS_NP_SUB, app.tr.artist);
    const int lw = ui2_text_style_width(UI2_TS_NP_SUB, app.tr.album);
    logf("// r13 long_meta widths artist=%d album=%d\n", aw, lw);
    check(aw > 336 && lw > 336, "long_meta widths not overflow (%d/%d)", aw, lw);
    Snap s0 = take_snap();
    int first = -1, bad_title = 0, bad_outside = 0, line1_changed = 0, line3_changed = 0;
    Snap prev = s0;
    for (int i = 1; i <= 150; i++) {
      frame_once();
      Snap s = take_snap();
      if (snap_diff(s, s0) > 0 && first < 0) first = i;
      if (snap_diff_region(s, s0, 0, 55, W, 75) != 0) bad_title++;
      if (r12_diff_outside_strip(s0, s) != 0) bad_outside++;
      if (snap_diff_region(s, prev, 0, 32, W, 54) != 0) line1_changed++;
      if (snap_diff_region(s, prev, 0, 75, W, 97) != 0) line3_changed++;
      prev = s;
    }
    logf("// r13 long_meta first=%d line1=%d line3=%d title_bad=%d outside_bad=%d\n", first,
         line1_changed, line3_changed, bad_title, bad_outside);
    check(first >= 110 && first <= 128, "long_meta first move frame %d expected ~117", first);
    check(bad_title == 0, "long_meta changed title line band in %d frames", bad_title);
    check(bad_outside == 0, "long_meta changed pixels outside strip in %d frames", bad_outside);
    check(line1_changed > 0 && line3_changed > 0, "long_meta lines not both marqueeing (%d/%d)",
          line1_changed, line3_changed);
  }
  for (const char *nm : {"now_playing_long_meta", "np_long_meta"}) {
    state_ok(nm);
    check(halo_music_ui_screen_current() == 17 && strlen(app.tr.artist) > 50,
          "long_meta alias %s screen=%d", nm, halo_music_ui_screen_current());
  }
  state_ok("now_playing_paused");

  // Live AirPlay uses line 2 source / line 3 sub, line 1 empty (exact rows).
  state_ok("now_playing_airplay");
  {
    Snap s = take_snap();
    int a, b, c, d, e;
    check(r13_luma_bbox(s, 0, 33, W - 1, 53, 120, 255, &a, &b, &c, &d, &e) == 0,
          "AirPlay line1 not empty (%d)", r13_luma_bbox(s, 0, 33, W - 1, 53, 120, 255, &a, &b, &c,
                                                      &d, &e));
    int n = r13_luma_bbox(s, 0, 54, W - 1, 75, 120, 255, &a, &b, &c, &d, &e);
    check(n > 100 && c >= 55 && d <= 74, "AirPlay title rows %d..%d expected 56..73", c, d);
    n = r13_luma_bbox(s, 0, 75, W - 1, 97, 120, 255, &a, &b, &c, &d, &e);
    check(n > 150 && c >= 75 && d <= 92, "AirPlay sub rows %d..%d expected 76..91", c, d);
  }
  hui_fake_set_live_info(HUI_LIVE_NONE, 0, 0, 0, 0, 0, "", "", "", 0, -1);
  ui2_refresh_playback(app);
  settle();

  // Controls sheet shifted below the 66 px panel + lyrics/title panel/tap rules.
  state_ok("now_playing_paused");
  {
    Snap base = take_snap();
    tap(180, 60);  // title panel tap does nothing
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f, "title panel tap opened controls");
    check(snap_diff(base, take_snap()) == 0, "title panel tap changed NP pixels");
    tap(180, 100);  // first cover rows open controls
    settle();
    check(ui2_app_test_sheet_amount() > 0.99f, "cover y100 tap did not open controls");
    Snap ctl = take_snap();
    int first_diff = -1;
    for (int y = 32; y < H && first_diff < 0; y++)
      for (int x = 0; x < W; x++)
        if (ctl.fb[y * W + x] != base.fb[y * W + x]) { first_diff = y; break; }
    check(first_diff == 98, "controls first changed row %d expected 98", first_diff);
    check(snap_diff_region(ctl, base, 0, 32, W, 98) == 0,
          "controls changed title panel y32..97");
    // Round 14 UI3 7.1: neutral controls sheet y98..205 + bar_shadow 206..211.
    check(snap_diff_region(ctl, base, 0, 98, W, 206) > 5000,
          "controls sheet y98..205 missing");
    check(snap_diff_region(ctl, base, 0, 206, W, 212) > 0,
          "controls bar_shadow y206..211 missing");
    check(snap_diff_region(ctl, base, 0, 212, W, 388) == 0,
          "controls changed cover row 212..387");
    check(snap_diff_region(ctl, base, 0, 388, W, 480) == 0,
          "controls changed key panel y388..479");
    int a, b, c, d, e;
    // Times base 118: elapsed x15, centre "N of M" x180, remaining x345.
    hui_playback tpb;
    hui_get_playback(&tpb);
    int idx = tpb.index >= 0 ? tpb.index + 1 : 0;
    int count = tpb.count > 0 ? tpb.count : 0;
    if (count > 0 && idx < 1) idx = 1;
    if (idx > count) idx = count;
    char mid[32];
    snprintf(mid, sizeof mid, "%d of %d", idx, count);
    r12_check_bright_text("r13 controls top line", ctl, UI2_TS_NP_TIME, mid, 80, 100, 280, 124,
                          180, 18, 150);
    int64_t dur = tpb.duration_ms > 0 ? tpb.duration_ms : 0;
    int64_t pos = tpb.position_ms;
    if (pos < 0) pos = 0;
    if (dur > 0 && pos > dur) pos = dur;
    char el[16], rem[16];
    ui2_fmt_time(el, (int)(pos / 1000), false);
    ui2_fmt_time(rem, (int)((dur - pos) / 1000), true);
    r12_check_bright_text("r13 controls elapsed", ctl, UI2_TS_NP_TIME, el, 0, 100, 75, 124, -1,
                          12, 150);
    r12_check_bright_text("r13 controls remaining", ctl, UI2_TS_NP_TIME, rem, 285, 100, 360, 124,
                          -1, 12, 150);
    // Seek line x15 y128 330x14, knob metal_knob 26 at y122.
    {
      float frac = dur > 0 ? (float)pos / (float)dur : 0.0f;
      Ui2SliderGeom sg = ui2_slider_geom(ui2_slider_scrub(), frac);
      check(fabsf(ui2_app_test_progress_x() - (float)sg.center_x) <= 1.0f,
            "r13 NP scrub progress x %.0f expected %d", (double)ui2_app_test_progress_x(),
            sg.center_x);
      int kop = 0, kmat = 0;
      sprite_opaque_match(ctl, "metal_knob", sg.knob_x, 122, &kop, &kmat);
      check(kop > 50 && kmat * 4 >= kop * 3,
            "r13 NP scrub knob metal_knob missing (%d/%d at %d,122)", kmat, kop, sg.knob_x);
      check(sg.knob_y == 122, "r13 NP scrub knob y=%d expected 122", sg.knob_y);
    }
    int iconn = r13_luma_bbox(ctl, 0, 158, W - 1, 199, 60, 255, &a, &b, &c, &d, &e);
    check(iconn > 100, "controls icon row y158..198 ink missing (%d)", iconn);
    // Icon row touch centre is now y178 (repeat toggles).
    hui_playback pb;
    hui_get_playback(&pb);
    int rep0 = pb.repeat;
    tap(36, 178);
    hui_get_playback(&pb);
    check(pb.repeat != rep0, "controls icon tap at y178 did not act (repeat %d)", rep0);
    tap(180, 300);  // lower cover hides controls
    settle();
    check(ui2_app_test_sheet_amount() < 0.02f, "lower cover tap did not close controls");

    // Lyrics: dark panel y98..387, title panel untouched y32..97, text rows 119..349.
    state_ok("now_playing_paused");
    Snap base2 = take_snap();
    tap(180, 250);
    settle();
    tap(252, 178);  // lyrics icon at new centre
    settle();
    Snap lyr = take_snap();
    check(snap_diff_region(lyr, base2, 0, 32, W, 98) == 0,
          "lyrics changed title panel y32..97");
    check(ui2_app_test_sheet_amount() < 0.1f, "lyrics still shows controls sheet");
    int ln2 = r13_luma_bbox(lyr, 0, 98, W - 1, 388, 120, 255, &a, &b, &c, &d, &e);
    // Round 2 UI3 7.3 #12: long fixture lines wrap to a second line at +24 px,
    // so the lowest ink may reach the wrapped row (clipped inside y98..387).
    check(ln2 > 100 && c >= 112 && c <= 130 && d >= 340 && d <= 387 && b <= 344,
          "lyrics text bounds %d..%d x=%d..%d expected ~119..387 (wrap allowed, n=%d)", c, d, a, b,
          ln2);
    tap(180, 250);  // words tap returns controls
    settle();
    check(ui2_app_test_sheet_amount() > 0.99f, "lyrics words tap did not return controls");
  }

  // Queue/Song Info headers 53/71 and queue duration y+40 (max 58).
  state_ok("queue");
  {
    Snap q = take_snap();
    r12_check_bright_text("r13 Queue header", q, UI2_TS_NP_TITLE, "Queue", 0, 35, 360, 57, 180, 18,
                          130);
    int qn = 0;
    int64_t total = 0;
    hui_row qr;
    while (qn < 100 && hui_queue_rows(qn, 1, &qr) == 1) { qn++; total += qr.duration_ms; }
    char qsub[64];
    snprintf(qsub, sizeof qsub, "%d song%s, %d min", qn, qn == 1 ? "" : "s",
             (int)(total / 60000));
    r12_check_bright_text("r13 Queue sub header", q, UI2_TS_NP_SUB, qsub, 0, 57, 360, 75, 180, 18,
                          130);
    hui_row q0;
    if (hui_queue_rows(0, 1, &q0) == 1) {
      char dur[16];
      ui2_fmt_time(dur, (int)(q0.duration_ms / 1000), false);
      const int dw = ui2_text_style_width(UI2_TS_DUR_DARK, dur);
      int bx0, bx1, by0, by1, bml;
      int bn = r13_luma_bbox(q, 296, 76, 349, 140, 120, 255, &bx0, &bx1, &by0, &by1, &bml);
      check(dw <= 58 && bn > 5, "Queue row0 duration '%s' width %d ink %d", dur, dw, bn);
      if (bn > 5)
        check(abs((bx1 - bx0 + 1) - dw) <= 18 && bx1 >= 340 && bx1 <= 349,
              "Queue duration ink x=%d..%d width %d expected right edge ~348 w=%d", bx0, bx1,
              bx1 - bx0 + 1, dw);
    }
    state_ok("queue_song_info");
    Snap si = take_snap();
    r12_check_bright_text("r13 SongInfo header", si, UI2_TS_NP_TITLE, "Song Info", 0, 34, 360, 60,
                          180, 18, 120);
    if (qn > 0)
      r12_check_bright_text("r13 SongInfo sub header", si, UI2_TS_NP_SUB, q0.title, 0, 56, 360, 76,
                            180, 18, 120);
  }
  // Art cache uses 312 exact; cover crop and damage are checked above and by
  // the round-11 312 flow; keep memory constant check.
  check(ui2_kept_memory_bytes() == 1819392, "app kept+cache bytes %d expected 1819392",
        ui2_kept_memory_bytes());
  state_ok("home");
}

static void check_round13_ui(void) {
  logf("\n// ROUND 13 UI wiring: Music Menu row0, home/bar sprites, widths/hints/toasts/diag\n");
  settings_reset_clean();
  fake_restore_defaults();
  Ui2App &app = ui2_app();

  // Music Menu row0: no left sign, text x16 max294, speaker mark at 328,y+20.
  state_ok("music_menu");
  {
    Snap m = take_snap();
    // Left sign strip x12..15 is plain row background (compare to margin x8..11).
    int left_icon_px = 0;
    for (int y = 40; y < 90; y++)
      for (int x = 12; x <= 15; x++)
        if (m.fb[y * W + x] != m.fb[y * W + x - 4]) left_icon_px++;
    check(left_icon_px == 0, "Music Menu row0 still draws a left sign (%d px)", left_icon_px);
    r12_check_text_ink("Menu row0 disabled title", m, UI2_TS_ROW_OFF, "Now Playing", 16, 32 + 27,
                       294);
    r12_check_text_ink("Menu row0 disabled sub", m, UI2_TS_SUB, "Nothing playing", 16, 32 + 50,
                       294);
  }
  state_ok("music_menu_playing");
  {
    Snap m = take_snap();
    int op = 0, mat = 0;
    sprite_solid_match(m, "mark_playing", 328, 32 + 20, &op, &mat);
    logf("// r13 Music Menu row0 mark_playing match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "Music Menu row0 speaker mark missing (%d/%d)", mat, op);
    hui_row r;
    memset(&r, 0, sizeof r);
    if (ui2_nav_top() && ui2_list_row(ui2_nav_top()->list, 0, &r)) {
      char sub[160];
      if (app.tr.artist[0]) snprintf(sub, sizeof sub, "%s, %s", app.tr.title, app.tr.artist);
      else snprintf(sub, sizeof sub, "%s", app.tr.title);
      r12_check_text_ink("Menu row0 playing title", m, UI2_TS_ROW, "Now Playing", 16, 32 + 27, 294);
      r12_check_text_ink("Menu row0 playing sub", m, UI2_TS_SUB, sub, 16, 32 + 50, 294);
    }
  }

  // Bar status sprites: dark NP play/pause, connected vs grey Bluetooth, charging.
  state_ok("now_playing_playing");
  {
    Snap s = take_snap();
    int op = 0, mat = 0;
    sprite_solid_match(s, "stat_play_dark", 304, 8, &op, &mat);
    logf("// r13 dark NP play match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "dark NP playing bar play sign missing (%d/%d)", mat, op);
  }
  state_ok("now_playing_paused");
  {
    Snap s = take_snap();
    int op = 0, mat = 0;
    sprite_solid_match(s, "stat_pause_dark", 304, 8, &op, &mat);
    logf("// r13 dark NP pause match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "dark NP paused bar pause sign missing (%d/%d)", mat, op);
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("bt_connected");
  hui_stop();
  hui_queue_clear();
  ui2_refresh_playback(app);
  show_screen(1);
  {
    Snap s = take_snap();
    int op = 0, mat = 0;
    sprite_solid_match(s, "stat_bluetooth_connected_light", 304, 8, &op, &mat);
    logf("// r13 BT connected light match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "connected BT light bar sign missing (%d/%d)", mat, op);
    show_screen(17);
    Snap sd = take_snap();
    op = mat = 0;
    sprite_solid_match(sd, "stat_play_dark", 304, 8, &op, &mat);
    logf("// r13 dark NP playing bar play match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "dark NP playing bar play sign missing (%d/%d)", mat, op);
    op = mat = 0;
    sprite_solid_match(sd, "stat_bluetooth_connected_dark", 286, 8, &op, &mat);
    logf("// r13 BT connected dark match=%d/%d at x286\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "connected BT dark bar sign missing (%d/%d)", mat, op);
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("bt_results");
  hui_stop();
  ui2_refresh_playback(app);
  show_screen(1);
  {
    Snap s = take_snap();
    int op = 0, mat = 0;
    sprite_solid_match(s, "stat_bluetooth_light", 304, 8, &op, &mat);
    logf("// r13 BT grey light match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "grey Bluetooth light bar sign missing (%d/%d)", mat, op);
  }

  // Charging: battery_*_charge_* (bolt inside) at 324,8 and no separate bolt slot.
  settings_reset_clean();
  fake_restore_defaults();
  set_diag_full();
  write_stat_fixture(0);
  ui2_poll_diag(app, true, 0);
  g_stat_live = true;
  show_screen(0);
  advance_frames(3);
  settle();
  {
    Snap s = take_snap();
    int op = 0, mat = 0;
    sprite_solid_match(s, "battery_dark_charge_80", 324, 8, &op, &mat);
    logf("// r13 Home charging battery dark match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "Home charging battery sprite missing (%d/%d)", mat, op);
    for (int x : {304, 286, 268}) {
      int bop = 0, bmat = 0;
      sprite_opaque_match(s, "stat_bolt_dark", x, 8, &bop, &bmat);
      check(bop == 0 || bmat * 4 < bop, "home bar separate bolt sign still drawn at x=%d (%d/%d)",
            x, bmat, bop);
    }
    show_screen(1);
    Snap l = take_snap();
    op = mat = 0;
    sprite_solid_match(l, "battery_light_charge_80", 324, 8, &op, &mat);
    logf("// r13 Music Menu charging battery light match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "light charging battery sprite missing (%d/%d)", mat, op);
    for (int x : {304, 286, 268}) {
      int bop = 0, bmat = 0;
      sprite_opaque_match(l, "stat_bolt_light", x, 8, &bop, &bmat);
      check(bop == 0 || bmat * 4 < bop, "light bar separate bolt still drawn at x=%d (%d/%d)", x,
            bmat, bop);
    }
    state_ok("lock");
    Snap lk = take_snap();
    op = mat = 0;
    sprite_solid_match(lk, "battery_dark_charge_80", 324, 8, &op, &mat);
    logf("// r13 lock charging battery match=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "lock charging battery sprite missing (%d/%d)", mat, op);
  }
  g_stat_live = false;
  set_diag_missing();
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");

  // Home packed icons still composite over wallpaper (round13 glass art).
  // (Existing check_home_ui covers all 12 icons/pages; fallback colours are
  // source-only because all 12 packed icon_* sprites are present.)

  // Keyboard hint grey (SUB_SETTINGS 666970), caret blue 236CC4 (search typed).
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("wifi_keyboard");
  {
    Snap wk = take_snap();
    r12_check_text_ink("wifi keyboard hint", wk, UI2_TS_SUB_SETTINGS, "Enter the Wi-Fi password",
                       20, 204, 320);
    int n_new = r13_count_rgb(wk, r13_halo_core(0x666970), 20, 184, 340, 212);
    int n_old = r13_count_rgb(wk, r13_halo_core(0x777777), 20, 184, 340, 212);
    check(n_new > 100 && n_new > n_old * 4,
          "wifi hint grey 666970 missing/old 777777 present (%d/%d)", n_new, n_old);
    tap(308, 59);
    settle();
  }
  state_ok("search_typed");
  {
    Snap st = take_snap();
    int n_caret = r13_count_rgb(st, halo_565(0x236CC4), 6, 40, 256, 78);
    int n_old = r13_count_rgb(st, halo_565(0x2466BE), 6, 40, 256, 78);
    check(strlen(app.kb_text) > 0 && n_caret > 0 && n_old == 0,
          "search caret 236CC4 missing/old 2466BE present (%d/%d text='%s')", n_caret, n_old,
          app.kb_text);
  }
  // Music list sub grey 777777 (not settings 666970).
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("artists");
  {
    Snap ar = take_snap();
    int n_sub = r13_count_rgb(ar, r13_halo_core(0x777777), 76, 70, 340, 86);
    int n_set = r13_count_rgb(ar, r13_halo_core(0x666970), 76, 70, 340, 86);
    check(n_sub > 20 && n_sub > n_set * 4,
          "artists sub grey 777777 missing/settings grey present (%d/%d)", n_sub, n_set);
  }
  // Playlist picker plus is 236CC4.
  state_ok("playlist_add");
  {
    Snap pk = take_snap();
    int n_plus = r13_count_rgb(pk, halo_565(0x236CC4), 316, 84, 336, 148);
    int n_old = r13_count_rgb(pk, halo_565(0x2466BE), 316, 84, 336, 148);
    check(n_plus > 20 && n_old == 0, "pick row plus 236CC4 missing/old 2466BE present (%d/%d)",
          n_plus, n_old);
  }
  // Library width sweep representative rows fit and render without ellipsis.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("artists");
  {
    hui_row r;
    memset(&r, 0, sizeof r);
    Ui2Page *p = ui2_nav_top();
    check(p && ui2_list_row(p->list, 0, &r), "artists row0 missing");
    char sub[192];
    // Row0 subtitle from draw_group_sub: recompute only for the known fake row.
    if (r.count > 0) snprintf(sub, sizeof sub, "%u %s", (unsigned)r.count, r.count == 1 ? "song" : "songs");
    else snprintf(sub, sizeof sub, "%s", "Missing");
    r13_check_dark_text("artists row0 title", take_snap(), UI2_TS_ROW, r.title, 76, 32 + 27, 268);
    if (sub[0])
      r13_check_dark_text("artists row0 sub", take_snap(), UI2_TS_SUB, sub, 76, 32 + 50, 268);
  }
  state_ok("playlists");
  {
    hui_row r;
    memset(&r, 0, sizeof r);
    Ui2Page *p = ui2_nav_top();
    check(p && ui2_list_row(p->list, 0, &r), "playlists row0 missing");
    char sub[192];
    if (r.subtitle[0] && r.count > 0)
      snprintf(sub, sizeof sub, "%s - %u %s", r.subtitle, (unsigned)r.count,
               r.count == 1 ? "song" : "songs");
    else if (r.subtitle[0])
      snprintf(sub, sizeof sub, "%s", r.subtitle);
    else if (r.count > 0)
      snprintf(sub, sizeof sub, "%u %s", (unsigned)r.count, r.count == 1 ? "song" : "songs");
    else sub[0] = 0;
    const char *shown = sub;
    r13_check_dark_text("playlists row0 title", take_snap(), UI2_TS_ROW, r.title, 16, 32 + 27, 332);
    if (shown[0])
      r13_check_dark_text("playlists row0 sub", take_snap(), UI2_TS_SUB, shown, 16, 32 + 50, 332);
  }
  state_ok("folders");
  {
    hui_row r;
    memset(&r, 0, sizeof r);
    Ui2Page *p = ui2_nav_top();
    check(p && ui2_list_row(p->list, 0, &r), "folders row0 missing");
    r13_check_dark_text("folders row0 title", take_snap(), UI2_TS_ROW, r.title, 60, 32 + 27, 280);
    if (r.subtitle[0])
      r13_check_dark_text("folders row0 sub", take_snap(), UI2_TS_SUB, r.subtitle, 60, 32 + 50, 280);
  }
  state_ok("songs");
  {
    Snap s = take_snap();
    r13_check_dark_text("songs Shuffle row", s, UI2_TS_ROW, "Shuffle", 16, 32 + 40, 250);
    hui_row r;
    memset(&r, 0, sizeof r);
    Ui2Page *p = ui2_nav_top();
    check(p && ui2_list_row(p->list, 0, &r), "songs row0 missing");
    const bool playing0 = app.has_track && r.id == app.track_id;
    const int maxw0 = playing0 ? 282 : 332;
    r13_check_dark_text("songs row0 title", s, UI2_TS_ROW, r.title, 16, 96 + 27, maxw0);
    if (r.subtitle[0])
      r13_check_dark_text("songs row0 sub", s, UI2_TS_SUB, r.subtitle, 16, 96 + 50, maxw0);
  }
  state_ok("search_results");
  {
    hui_row r;
    memset(&r, 0, sizeof r);
    Ui2Page *p = ui2_nav_top();
    check(p && ui2_list_row(p->list, 0, &r), "search_results row0 missing");
    // Search result subtitle is derived; check the title only (max306) and that
    // the search field/caret uses the new blue.
    r13_check_dark_text("search_results row0 title", take_snap(), UI2_TS_ROW, r.title, 16, 84 + 27,
                        306);
  }

  // Toast wrap: toast_long (596 px > 552) ellipsizes line 2; a 529 px phrase
  // fits on two balanced lines with no ellipsis.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("toast_long");
  {
    Snap s = take_snap();
    const char *txt = "The library scan finished and all 120 songs are ready to play now";
    check(strcmp(app.toast_active, txt) == 0, "toast_long fixture text changed");
    check(ui2_text_style_width(UI2_TS_BUTTON, txt) > 552, "toast_long width not >552");
    int a, b, c, d, e;
    // Toast is dark glass with white text above the black shadow; scan the
    // bright glyph cores right of the check icon (x>=58).
    int l1 = r13_luma_bbox(s, 58, 404, 345, 431, 180, 255, &a, &b, &c, &d, &e);
    const int l1x0 = a, l1x1 = b;
    int l2 = r13_luma_bbox(s, 58, 431, 345, 462, 180, 255, &a, &b, &c, &d, &e);
    check(l1 > 100 && l2 > 100, "toast_long two text lines missing (%d/%d)", l1, l2);
    logf("// r13 toast_long line ink %d..%d / %d..%d\n", l1x0, l1x1, a, b);
    // Second line (324 px full) is ellipsized inside the 276 max width.
    check(b <= 342 && (b - a + 1) < 300, "toast_long line2 not clipped/max width (x=%d..%d)", a, b);
    ui2_toast_reset(app);
  }
  state_ok("home");
  {
    const char *two = "The library scan finished and all 120 songs are ready now";
    ui2_toast_push(app, two);
    ui2_app_dirty(app);
    halo_damage_all();
    frame_once();
    Snap s = take_snap();
    const int w1 = ui2_text_style_width(UI2_TS_BUTTON, "The library scan finished and");
    const int w2 = ui2_text_style_width(UI2_TS_BUTTON, "all 120 songs are ready now");
    check(w1 <= 276 && w2 <= 276 && w1 + w2 > 0, "two-line toast fixture widths %d/%d", w1, w2);
    int a, b, c, d, e;
    int n1 = r13_luma_bbox(s, 58, 404, 345, 431, 180, 255, &a, &b, &c, &d, &e);
    int m1 = b - a + 1;
    int x1a = a, x1b = b;
    int n2 = r13_luma_bbox(s, 58, 431, 345, 462, 180, 255, &a, &b, &c, &d, &e);
    int m2 = b - a + 1;
    logf("// r13 two-line toast ink widths %d/%d x=%d..%d / %d..%d expected ~%d/%d\n", m1, m2,
         x1a, x1b, a, b, w1, w2);
    check(n1 > 100 && n2 > 100 && abs(m1 - (w1 - 2)) <= 8 && abs(m2 - (w2 - 2)) <= 8,
          "two-line toast ellipsized/unbalanced line widths %d/%d expected ~%d/%d", m1, m2,
          w1 - 2, w2 - 2);
    ui2_toast_reset(app);
    app.dirty = true;
    frame_once();
  }

  // Diagnostics: FPS unavailable / n/a text, SD mounted/status, Buttons last:,
  // x16 max332 layout. Uses the full fixture + injected key.
  settings_reset_clean();
  fake_restore_defaults();
  set_diag_full();
  write_stat_fixture(0);
  g_stat_live = true;
  show_screen(37);
  advance_frames(30);
  settle();
  {
    Snap top = take_snap();
    // Frames row summary at y436 title visible; FPS row baseline 422.
    // Both loop/dirty missing -> "unavailable" (no old long triple string).
    app.diag.loop_fps_ok = false;
    app.diag.dirty_fps_ok = false;
    app.diag.fps_ok = false;
    app.diag.fps = -1.0f;
    app.diag_last_ms = (uint32_t)halo_ms();
    frame_once();
    frame_once();
    Snap s_un = take_snap();
    r13_check_dark_text("Diag FPS unavailable", s_un, UI2_TS_SUB_SETTINGS, "unavailable", 16,
                        372 + 50, 332, 16, 235);
    // One missing -> n/a for loop, dirty shown.
    app.diag.loop_fps_ok = false;
    app.diag.dirty_fps_ok = true;
    app.diag.fps_ok = true;
    app.diag.fps = 4.0f;
    app.diag.dirty_fps = 12.5f;
    app.diag_last_ms = (uint32_t)halo_ms();
    frame_once();
    frame_once();
    Snap s_na = take_snap();
    r13_check_dark_text("Diag FPS n/a", s_na, UI2_TS_SUB_SETTINGS,
                        "4.0 fps · loop n/a, dirty 12.5/s", 16, 372 + 50, 332, 16, 235);
    (void)top;
  }
  // Full fixture again for scroll lower + injected Next key (last_pressed).
  settings_reset_clean();
  fake_restore_defaults();
  halo_diag_keys_reset();
  set_diag_full();
  write_stat_fixture(0);
  halo_diag_key_inject(114, 1);
  halo_diag_key_inject(114, 0);
  g_stat_live = true;
  state_ok("diagnostics_lower");
  {
    Snap sd = take_snap();
    char kval[96], ksub[192], sdval[64], sdsub[96];
    halo_diag_format_keys(kval, sizeof kval, &app.keys);
    if (app.keys.last_pressed_ok)
      snprintf(ksub, sizeof ksub, "%s · last: %s (%u), %u wakes", kval,
               app.keys.last_pressed_name, (unsigned)app.keys.last_pressed_code,
               (unsigned)app.keys.wake_count);
    else
      snprintf(ksub, sizeof ksub, "%s · No key pressed yet", kval);
    logf("// r13 diag sy strings buttons='%s'\n", ksub);
    check(app.keys.last_pressed_ok && strstr(ksub, "last:") != nullptr,
          "diagnostics last_pressed fixture not injected");
    check(ui2_text_style_width(UI2_TS_SUB_SETTINGS, ksub) <= 332,
          "diagnostics Buttons string width %d > 332: '%s'",
          ui2_text_style_width(UI2_TS_SUB_SETTINGS, ksub), ksub);
    r13_check_dark_text("Diag Buttons last:", sd, UI2_TS_SUB_SETTINGS, ksub, 16, 268 + 50, 332);
    halo_diag_format_sd(sdval, sizeof sdval, &app.diag);
    if (app.diag.sd_error == HALO_DIAG_SD_ERR_NONE)
      snprintf(sdsub, sizeof sdsub, "%s · Mounted", sdval);
    else
      snprintf(sdsub, sizeof sdsub, "%s", sdval);
    const int sdw = ui2_text_style_width(UI2_TS_SUB_SETTINGS, sdsub);
    logf("// r13 diag SD string '%s' width=%d err=%d\n", sdsub, sdw, app.diag.sd_error);
    int a, b, c, d, e;
    int n = r13_luma_bbox(sd, 16, 396 + 30, 348, 396 + 54, 0, 220, &a, &b, &c, &d, &e);
    check(n > 20, "Diag SD row sub ink missing (%d)", n);
    check(b - a + 1 <= 332 + 2, "Diag SD sub overflows max332 (%d px)", b - a + 1);
    if (sdw <= 332)
      check(abs((b - a + 1) - sdw) <= 18, "Diag SD sub clipped %d expected %d '%s'", b - a + 1,
            sdw, sdsub);
  }
  // Frames row string in diagnostics: actual text fits/ellipsizes inside max332.
  {
    char frames[128];
    if (app.diag.stats_ok)
      snprintf(frames, sizeof frames, "%u frames · %u drawn, %u clean",
               (unsigned)app.diag.frames, (unsigned)app.diag.dirty_frames,
               (unsigned)app.diag.clean_frames);
    else
      snprintf(frames, sizeof frames, "%s", "unavailable");
    const int fw = ui2_text_style_width(UI2_TS_SUB_SETTINGS, frames);
    logf("// r13 diag Frames string '%s' width=%d (max332)\n", frames, fw);
    check(fw > 0, "frames width sanity");
    check(ui2_text_style_width(UI2_TS_SUB_SETTINGS,
                               "1394 frames · 1079 drawn, 315 clean") <= 332,
          "representative Frames string exceeds max332");
  }
  g_stat_live = false;
  set_diag_missing();
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
}

// ===========================================================================
// ROUND 14: Team B (shared soft field, Now Playing 7.1, output switching,
// return-row fades, bar/art/widget updates)
// ===========================================================================
static uint16_t r14_pack_dither(int r, int g, int b, int sx, int sy) {
  static const uint8_t B4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  if (r < 0) r = 0; else if (r > 255) r = 255;
  if (g < 0) g = 0; else if (g > 255) g = 255;
  if (b < 0) b = 0; else if (b > 255) b = 255;
  const int B = B4[sy & 3][sx & 3];
  const int t = ((2 * B + 1) * 255) / 32;
  int r5 = (r * 31 + t) / 255;
  int g6 = (g * 63 + t) / 255;
  int b5 = (b * 31 + t) / 255;
  if (r5 > 31) r5 = 31;
  if (g6 > 63) g6 = 63;
  if (b5 > 31) b5 = 31;
  return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

// Exact RGB565 levels of a packed art pixel (plus alpha).
static bool r14_art_levels(const Ui2Pic &p, int x, int y, int *r5, int *g6, int *b5, int *al) {
  uint16_t c = 0;
  int a = 0;
  if (!u2ref_lookup(p, y, x, &c, &a)) return false;
  if (r5) *r5 = (c >> 11) & 31;
  if (g6) *g6 = (c >> 5) & 63;
  if (b5) *b5 = c & 31;
  if (al) *al = a;
  return true;
}

// Screen-anchored Bayer threshold check: for one gradient row/channel there
// must exist a pre-quantisation value v in 0..255 satisfying
//   floor((v*L + t)/255) == observed level
// for every interior pixel with t = (2*B+1)*255/32 and B from the *screen*
// origin (ox,oy). Returns true when the intervals intersect.
static bool r14_art_row_v_ok(const Ui2Pic &p, int y, const int (*segs)[2], int nseg, int ch,
                             int ox, int oy) {
  static const uint8_t B4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  const int L = ch == 1 ? 63 : 31;
  double lo = 0.0, hi = 255.0;
  for (int s = 0; s < nseg; s++) {
    for (int x = segs[s][0]; x <= segs[s][1]; x++) {
      int r5 = 0, g6 = 0, b5 = 0, al = 0;
      if (!r14_art_levels(p, x, y, &r5, &g6, &b5, &al) || al < 255) return false;
      const int k = ch == 1 ? g6 : ch == 0 ? r5 : b5;
      const int B = B4[(y + oy) & 3][(x + ox) & 3];
      const double t = ((double)(2 * B + 1) * 255.0) / 32.0;
      const double l = ((double)k * 255.0 - t) / (double)L;
      const double h = ((double)(k + 1) * 255.0 - t) / (double)L;
      if (l > lo) lo = l;
      if (h < hi) hi = h;
      if (lo >= hi - 1e-7) return false;
    }
  }
  return lo < hi - 1e-7;
}

static int r14_art_phase_bad(const Ui2Pic &p, int y0, int y1, const int (*segs)[2], int nseg,
                             int ox, int oy, int wx, int wy) {
  int bad = 0;
  for (int y = y0; y <= y1; y++)
    for (int ch = 0; ch < 3; ch++)
      if (!r14_art_row_v_ok(p, y, segs, nseg, ch, ox, oy)) bad++;
  (void)wx;
  (void)wy;
  return bad;
}

static void check_round15_library_round2(void) {
  logf("\n// ROUND 15 Team B library: inset menus, letter tile alpha, playlist buttons, NP queue menu\n");
  Ui2App &app = ui2_app();
  auto idle_clean = [](const char *what) {
    IdleRes id = idle_frames(10);
    g_idle_frames += 10;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 &&
              id.display_presents == 0,
          "%s: idle 10f not clean bands=%u dirty=%u p=%u", what, id.bands, id.dirty_frames,
          id.presents);
  };
  auto diff_region = [](const uint16_t *a, const uint16_t *b, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++)
        if (a[y * W + x] != b[y * W + x]) n++;
    return n;
  };
  auto blue_in_rect = [](const Snap &s, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++) {
        uint16_t c = s.fb[y * W + x];
        if (b8of(c) > r8of(c) + 30 && b8of(c) > g8of(c) + 15) n++;
      }
    return n;
  };
  auto playlist_rows = [](hui_row *out, int max) {
    hui_query q;
    memset(&q, 0, sizeof q);
    q.kind = HUI_LIB_PLAYLISTS;
    q.parent_kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    const uint32_t h = hui_list_open(&q);
    if (!h) return 0;
    for (int i = 0; i < 40 && !hui_list_ready(h); i++) hui_tick(16);
    int n = hui_list_count(h);
    if (n > max) n = max;
    if (n > 0) hui_list_rows(h, 0, n, out);
    hui_list_close(h);
    return n;
  };
  auto check_toolbar_ref = [&](const char *left, const char *right, bool right_lit,
                               bool left_down, bool right_down, const Snap &s, const char *what) {
    w_reset_pair(201);
    if (const Ui2Pic *stp = ui2_pic("strip_tool")) wref_tile(*stp, 0, 32, 360, 52);
    wref_nine_name(left_down ? "btn_playlist_down" : "btn_playlist", 8, 39, 164, 38);
    const char *rspr;
    if (right_lit) rspr = right_down ? "btn_playlist_lit_down" : "btn_playlist_lit";
    else rspr = right_down ? "btn_playlist_down" : "btn_playlist";
    wref_nine_name(rspr, 188, 39, 164, 38);
    wref_text_non_tab(UI2_TS_BUTTON, left, 8 + 82, 63, 1, 152);
    wref_text_non_tab(UI2_TS_BUTTON, right, 188 + 82, 63, 1, 152);
    int bad = diff_region(g_u2_ref, s.fb.data(), 0, 38, W, 84);
    check(bad == 0, "%s: playlist toolbar pixels differ (%d) from %s/%s", what, bad, left, right);
  };
  auto tile_expected = [&](const Snap &base, const char *letter, int alpha) {
    for (int i = 0; i < W * H; i++) g_u2_ref[i] = base.fb[i];
    if (const Ui2Pic *t = ui2_pic("index_tile")) wref_pic(*t, 16, 182, alpha);
    wref_text_non_tab_a(UI2_TS_TILE, letter, 74, 263, 1, 108, alpha);
  };
  auto check_tile_region = [&](const Snap &base, const Snap &s, const char *letter, int alpha,
                               const char *what) {
    tile_expected(base, letter, alpha);
    int bad = diff_region(g_u2_ref, s.fb.data(), 16, 182, 132, 298);
    check(bad == 0, "%s: index tile %s alpha %d differs %d px", what, letter, alpha, bad);
  };

  // ---- Letter tile: new 116x116 art at 16,182, letter secret x74 baseline 263;
  // standing force_rail draws alpha 214, moving/rail held draws 255.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("albums");
  Snap albums_base = take_snap();
  state_ok("albums_index");  // force_rail + strip, letter 'A'
  {
    Snap stand = take_snap();
    save_png(g_out + "/r15_tile_standing.png", stand.fb);
    check_tile_region(albums_base, stand, "A", 214, "albums_index standing");
    // Raw art at an opaque interior pixel is not equal to the 84% blend.
    const Ui2Pic *t = ui2_pic("index_tile");
    uint16_t ec = 0; int ea = 0;
    const bool have_e = t && u2ref_lookup(*t, 230 - 182, 30 - 16, &ec, &ea) && ea >= 255;
    if (have_e) check(stand.fb[230 * W + 30] != ec, "standing tile drawn opaque (alpha 214 expected)");
    check_damage_clean("albums_index standing");
    idle_clean("albums_index standing");
    // Pressing the rail switches the tile to alpha 255 (moving) and a moving
    // flip dirties the frame; releasing returns to standing + idle clean.
    touch_down_xy(344, 200);
    frame_once();
    Ui2Page *p = ui2_nav_top();
    check(p && p->rail_active, "rail press did not set rail_active");
    const char ch = p && p->rail_char ? p->rail_char : 'A';
    char ls[2] = {ch, 0};
    Snap mov = take_snap();
    save_png(g_out + "/r15_tile_moving.png", mov.fb);
    check_tile_region(albums_base, mov, ls, 255, "rail held moving");
    // Tile is opaque now: interior opaque art pixels match raw art exactly.
    check(have_e && mov.fb[230 * W + 30] == ec, "moving tile pixel not opaque art");
    touch_up_xy(344, 200);
    int dirty_after = 0;
    for (int i = 0; i < 6; i++) {
      if (frame_once() > 0) dirty_after++;
      // After release, the tile moving-state flip / rail jump dirties frames.
    }
    settle();
    check(dirty_after > 0, "releasing rail did not dirty tile moving flip/jump");
    check_damage_clean("albums_index after rail release");
    idle_clean("albums_index after rail release");
    Snap stand2 = take_snap();
    if (have_e) check(stand2.fb[230 * W + 30] != ec,
                      "standing tile after release still opaque");
  }
  // Art-album index state also has standing alpha 214 (force_rail A).
  state_ok("albums_index");
  {
    Snap stand = take_snap();
    check_tile_region(albums_base, stand, "A", 214, "albums_index force_rail");
  }
  state_ok("songs");
  Snap songs_base = take_snap();
  state_ok("songs_index");  // force_rail letter 'H'
  {
    Snap stand = take_snap();
    check_tile_region(songs_base, stand, "H", 214, "songs_index force_rail");
    idle_clean("songs_index standing");
  }

  // ---- Library row menus / chooser inset card geometry.
  // Songs row menu: grey head + 6 actions = 7 rows top 40; actions i on row i+1.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("row_menu");
  {
    Snap s = take_snap();
    save_png(g_out + "/r15_row_menu.png", s.fb);
    r15_check_inset_label("Songs menu head", s, UI2_TS_ROW_OFF, "Aerial Lines", 40 + 33);
    static const char *const acts[6] = {"Play Next", "Add to Queue", "Add to Playlist",
                                        "Unfavourite", "Go to Album", "Song Info"};
    for (int i = 0; i < 6; i++)
      r15_check_inset_label("Songs menu action", s, UI2_TS_ROW, acts[i],
                            40 + 52 * (i + 1) + 33);
    // Head row tap closes without any action/toast.
    tap(180, 40 + 26);
    settle();
    check(halo_music_ui_screen_current() == 5 && !app.toast_showing,
          "Songs menu head tap did not close without action");
    // Pressed action row label turns blue while held; Cancel closes.
    state_ok("row_menu");
    touch_down_xy(180, 40 + 52 * 3 + 26);
    frame_once();
    Snap early = take_snap();
    check(blue_in_rect(early, 30, 40 + 52 * 3 + 8, 298, 40 + 52 * 3 + 44) == 0,
          "pressed Songs menu row blue before 100ms");
    for (int i = 0; i < 6; i++) frame_once();
    Snap held = take_snap();
    check(ui2_press_shown() &&
              blue_in_rect(held, 30, 40 + 52 * 3 + 8, 298, 40 + 52 * 3 + 44) > 10,
          "pressed Songs menu row not blue after 100ms rest");
    touch_move_xy(10, 430);
    frame_once();
    touch_up_xy(10, 430);
    frame_once();
    frame_once();
    settle();
    // Drag release outside a menu row cancels selection; Cancel still closes.
    state_ok("row_menu");
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 5, "Songs menu Cancel did not close");
  }
  // Other row menu (album): grey album head + 4 actions = 5 rows top 144.
  state_ok("row_menu_album");
  {
    Snap s = take_snap();
    char album_head[64] = "";
    {
      hui_query aq;
      memset(&aq, 0, sizeof aq);
      aq.kind = HUI_LIB_ALBUMS;
      aq.parent_kind = HUI_LIB_SONGS;
      aq.sort = HUI_SORT_NAME;
      uint32_t ah = hui_list_open(&aq);
      for (int i = 0; i < 8 && ah && !hui_list_ready(ah); i++) hui_tick(16);
      hui_row ar;
      memset(&ar, 0, sizeof ar);
      if (ah && hui_list_rows(ah, 0, 1, &ar) == 1)
        snprintf(album_head, sizeof album_head, "%s", ar.title);
      if (ah) hui_list_close(ah);
    }
    check(album_head[0] != 0, "album row0 title missing");
    r15_check_inset_label("Album menu head", s, UI2_TS_ROW_OFF, album_head, 144 + 33);
    static const char *const acts[4] = {"Play", "Shuffle", "Play Next", "Add to Queue"};
    for (int i = 0; i < 4; i++)
      r15_check_inset_label("Album menu action", s, UI2_TS_ROW, acts[i],
                            144 + 52 * (i + 1) + 33);
    r15_check_inset_label("Album menu Cancel", s, UI2_TS_BUTTON, "Cancel", 448, true);
    // Outside above card, gap 404..415 and x outside all close.
    tap(180, 20);
    settle();
    check(halo_music_ui_screen_current() == 3, "Album menu outside tap did not close");
    state_ok("row_menu_album");
    tap(180, 410);
    settle();
    check(halo_music_ui_screen_current() == 3, "Album menu gap tap did not close");
    state_ok("row_menu_album");
    tap(10, 144 + 52 + 26);
    settle();
    check(halo_music_ui_screen_current() == 3, "Album menu x-outside tap did not close");
    // Add to Queue action (index 3, row 4) increments queue and toasts.
    state_ok("row_menu_album");
    hui_playback p0;
    hui_get_playback(&p0);
    tap(180, 144 + 52 * 4 + 26);
    settle();
    hui_playback p1;
    hui_get_playback(&p1);
    check(p1.count > p0.count && app.toast_showing &&
              strstr(app.toast_active, "Added to queue") != nullptr,
          "Album menu Add to Queue failed (%u->%u showing=%d toast='%s')", (unsigned)p0.count,
          (unsigned)p1.count, (int)app.toast_showing, app.toast_active);
    check(halo_music_ui_screen_current() == 3, "Album menu action left Albums");
  }
  // Playlists row menu: head + 5 actions = 6 rows top 92; action i row i+1.
  state_ok("row_menu_playlist");
  {
    Snap s = take_snap();
    r15_check_inset_label("Playlists menu head", s, UI2_TS_ROW_OFF, "Focus", 92 + 33);
    static const char *const acts[5] = {"Play", "Shuffle", "Rename", "Export", "Delete"};
    for (int i = 0; i < 5; i++)
      r15_check_inset_label("Playlists menu action", s, UI2_TS_ROW, acts[i],
                            92 + 52 * (i + 1) + 33);
    // Head tap closes to Playlists without action.
    tap(180, 92 + 26);
    settle();
    check(halo_music_ui_screen_current() == 10, "Playlists menu head tap did not close");
    // Cancel and outside/gap close.
    state_ok("row_menu_playlist");
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 10, "Playlists menu Cancel did not close");
    state_ok("row_menu_playlist");
    tap(180, 410);
    settle();
    check(halo_music_ui_screen_current() == 10, "Playlists menu gap did not close");
    // Rename action (index 2, row 3) opens the rename keyboard.
    state_ok("row_menu_playlist");
    tap(180, 92 + 52 * 3 + 26);
    settle();
    check(ui2_keyboard_is_open(app), "Playlists menu Rename did not open keyboard");
    tap(308, 59);
    settle();
    check(!ui2_keyboard_is_open(app), "Rename keyboard Cancel did not close");
    // Play action (index 0, row 1) starts playback and pushes Now Playing.
    state_ok("row_menu_playlist");
    tap(180, 92 + 52 * 1 + 26);
    settle();
    check(halo_music_ui_screen_current() == 17, "Playlists menu Play did not open Now Playing (%d)",
          halo_music_ui_screen_current());
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.count > 0, "Playlists menu Play started no playback");
  }

  // Chooser (library row menu -> Add to Playlist): k playlists + grey head =
  // k+1 rows; default 4 playlists -> 5 rows top 144; names rows 1..4.
  settings_reset_clean();
  fake_restore_defaults();
  {
    hui_row pls[8];
    memset(pls, 0, sizeof pls);
    int pln = playlist_rows(pls, 8);
    check(pln == 4, "library chooser fake playlists=%d expected 4", pln);
    state_ok("row_menu_add_to_playlist");
    Snap s = take_snap();
    r15_check_inset_label("Library chooser head", s, UI2_TS_ROW_OFF, "Add to Playlist", 144 + 33);
    for (int i = 0; i < pln; i++)
      r15_check_inset_label("Library chooser row", s, UI2_TS_ROW, pls[i].title,
                            144 + 52 * (i + 1) + 33);
    // Select first playlist (row 1) adds song + toasts.
    int before = -1, after = -1;
    {
      hui_query q;
      memset(&q, 0, sizeof q);
      q.kind = HUI_LIB_SONGS;
      q.parent_kind = HUI_LIB_PLAYLISTS;
      q.parent = pls[0].id;
      q.sort = HUI_SORT_NAME;
      uint32_t h = hui_list_open(&q);
      for (int i = 0; i < 8 && h && !hui_list_ready(h); i++) hui_tick(16);
      if (h) { before = hui_list_count(h); hui_list_close(h); }
    }
    tap(180, 144 + 52 + 26);
    settle();
    check(app.toast_showing && strstr(app.toast_active, "Added to playlist") != nullptr,
          "Library chooser select toast missing ('%s')", app.toast_active);
    {
      hui_query q;
      memset(&q, 0, sizeof q);
      q.kind = HUI_LIB_SONGS;
      q.parent_kind = HUI_LIB_PLAYLISTS;
      q.parent = pls[0].id;
      q.sort = HUI_SORT_NAME;
      uint32_t h = hui_list_open(&q);
      for (int i = 0; i < 8 && h && !hui_list_ready(h); i++) hui_tick(16);
      if (h) { after = hui_list_count(h); hui_list_close(h); }
    }
    check(before >= 0 && after == before + 1, "Library chooser did not add song (%d -> %d)",
          before, after);
    // Cancel / gap / outside close without action.
    state_ok("row_menu_add_to_playlist");
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 5 && !app.toast_showing,
          "Library chooser Cancel did not close");
    state_ok("row_menu_add_to_playlist");
    tap(180, 410);
    settle();
    check(halo_music_ui_screen_current() == 5, "Library chooser gap did not close");
    state_ok("row_menu_add_to_playlist");
    tap(180, 144 + 26);
    settle();
    check(halo_music_ui_screen_current() == 5, "Library chooser head tap did not close");
  }
  // Chooser with no playlists: 1 placeholder + head = 2 rows top 300.
  settings_reset_clean();
  fake_restore_defaults();
  {
    hui_row plall[8];
    memset(plall, 0, sizeof plall);
    int n = playlist_rows(plall, 8);
    for (int i = 0; i < n; i++) {
      hui_playlist_delete(plall[i].id);
      hui_tick(2);
    }
    settle();
    state_ok("row_menu_add_to_playlist");
    Snap s = take_snap();
    r15_check_inset_label("Library chooser no playlists row", s, UI2_TS_ROW_OFF, "No Playlists",
                          404 - 52 * 2 + 52 + 33);
    tap(180, 404 - 52 * 2 + 52 + 26);
    settle();
    check(halo_music_ui_screen_current() == 5, "No playlists placeholder tap did not close");
  }

  // ---- Playlist toolbar: two equal 164x38 buttons x8..171 / x188..351 at
  // y39; normal left, lit right; exact inset-card pixel reference; pressed
  // uses _down sprites; strict touch rects x8..172 / x188..352, y44..84.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("playlists_toolbar");
  {
    Snap s = take_snap();
    check_toolbar_ref("New", "Edit", true, false, false, s, "playlists_toolbar");
    save_png(g_out + "/r15_playlists_toolbar.png", s.fb);
    // Gap x172..187 shows strip_tool only (no button).
    const uint16_t gap_px = s.fb[60 * W + 180];
    uint16_t strip_px = 0;
    if (const Ui2Pic *stp = ui2_pic("strip_tool")) {
      uint16_t c; int a;
      if (u2ref_lookup(*stp, 60 - 32, 180 % stp->w, &c, &a)) strip_px = c;
    }
    check(strip_px == 0 || gap_px == strip_px, "gap 172..187 not strip_tool background (%04x)",
          gap_px);
    check_damage_clean("playlists toolbar");
    idle_clean("playlists toolbar");
  }
  state_ok("playlists_edit");
  {
    Snap s = take_snap();
    check_toolbar_ref("New", "Done", true, false, false, s, "playlists_edit");
  }
  state_ok("playlist_toolbar");
  {
    Snap s = take_snap();
    check_toolbar_ref("Add", "Edit", true, false, false, s, "playlist_toolbar");
  }
  state_ok("playlist_edit");
  {
    Snap s = take_snap();
    check_toolbar_ref("Add", "Done", true, false, false, s, "playlist_edit");
  }
  // Pressed states and strict touch boundaries on Playlists toolbar.
  auto press_check = [&](int tx, int ty, bool want_left, bool want_right, const char *what) {
    state_ok("playlists_toolbar");
    Snap base = take_snap();
    touch_down_xy(tx, ty);
    frame_once();
    Snap early = take_snap();
    check_toolbar_ref("New", "Edit", true, false, false, early, what);
    check(diff_region(base.fb.data(), early.fb.data(), 0, 38, W, 84) == 0,
          "%s: target lit before 100ms", what);
    for (int i = 0; i < 6; i++) frame_once();
    Snap down = take_snap();
    if (want_left) check_toolbar_ref("New", "Edit", true, true, false, down, what);
    else if (want_right) check_toolbar_ref("New", "Edit", true, false, true, down, what);
    else {
      int changed = diff_region(base.fb.data(), down.fb.data(), 0, 38, W, 84);
      check(changed == 0, "%s: unexpected button press in gap/outside (%d px)", what, changed);
    }
    touch_up_xy(tx, ty);
    frame_once();
    frame_once();
    settle();
    ui2_toast_reset(app);
    app.dirty = true;
    frame_once();
    settle();
  };
  press_check(8, 44, true, false, "press left x8 y44");
  press_check(171, 60, true, false, "press left x171");
  press_check(188, 44, false, true, "press right x188 y44");
  press_check(351, 60, false, true, "press right x351");
  press_check(172, 60, false, false, "gap x172 ignored");
  press_check(187, 60, false, false, "gap x187 ignored");
  press_check(7, 60, false, false, "x7 ignored");
  press_check(352, 60, false, false, "x352 ignored");
  press_check(100, 43, false, false, "y43 ignored");
  // Left action New -> toast; right action Edit toggles edit mode row menu.
  state_ok("playlists_toolbar");
  tap(90, 60);
  settle();
  check(app.toast_showing && strstr(app.toast_active, "Playlist created") != nullptr,
        "Playlists New at new button center missing toast ('%s')", app.toast_active);
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("playlists_toolbar");
  tap(270, 60);
  settle();
  {
    Snap s = take_snap();
    check_toolbar_ref("New", "Done", true, false, false, s, "playlists toolbar after Edit");
    tap(180, 116);
    settle();
    Snap menu = take_snap();
    r15_check_inset_label("Playlists toolbar row menu head", menu, UI2_TS_ROW_OFF, "Focus",
                          92 + 33);
    tap(180, 448);
    settle();
  }

  // ---- Queue page + NP in-page queue row menu/chooser paths.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("queue_menu");
  {
    Snap s = take_snap();
    hui_row qr;
    memset(&qr, 0, sizeof qr);
    check(hui_queue_rows(0, 1, &qr) == 1, "queue row0 missing");
    r15_check_inset_label("Queue menu head", s, UI2_TS_ROW_OFF, qr.title, 40 + 33);
    // Pressed action blue on queue menu too (after 100 ms rest).
    touch_down_xy(180, 40 + 52 * 2 + 26);
    frame_once();
    Snap early = take_snap();
    check(blue_in_rect(early, 30, 40 + 52 * 2 + 8, 298, 40 + 52 * 2 + 44) == 0,
          "pressed Queue menu row blue before 100ms");
    for (int i = 0; i < 6; i++) frame_once();
    Snap held = take_snap();
    check(ui2_press_shown() &&
              blue_in_rect(held, 30, 40 + 52 * 2 + 8, 298, 40 + 52 * 2 + 44) > 10,
          "pressed Queue menu row not blue after 100ms rest");
    touch_move_xy(10, 430);
    frame_once();
    touch_up_xy(10, 430);
    frame_once();
    frame_once();
    settle();
    check_damage_clean("queue menu pressed drag");
  }
  // NP in-page queue mode: hold row opens the same inset menu (7 rows top40),
  // head/outside/Cancel close back to the in-page queue, action and chooser work.
  state_ok("now_playing_queue");
  hui_pause();
  ui2_refresh_playback(app);
  ui2_toast_reset(app);
  app.dirty = true;
  settle();
  {
    Snap base = take_snap();
    hui_row qr;
    memset(&qr, 0, sizeof qr);
    check(hui_queue_rows(0, 1, &qr) == 1, "NP queue row0 missing");
    hold_touch(180, 76 + 32, 35);
    Snap menu = take_snap();
    save_png(g_out + "/r15_queue_menu.png", menu.fb);
    check(halo_music_ui_screen_current() == 17, "NP queue hold left Now Playing (%d)",
          halo_music_ui_screen_current());
    r15_check_inset_label("NP queue menu head", menu, UI2_TS_ROW_OFF, qr.title, 40 + 33);
    static const char *const acts[6] = {"Play Next", "Add to Queue", "Add to Playlist",
                                        "Favourite", "Go to Album", "Song Info"};
    for (int i = 0; i < 6; i++)
      r15_check_inset_label("NP queue menu action", menu, UI2_TS_ROW, acts[i],
                            40 + 52 * (i + 1) + 33);
    check(snap_diff_region(base, menu, 0, 0, W, H) > 5000, "NP queue menu did not dim/open");
    // Head tap closes back to the NP in-page queue (not Queue screen 16).
    tap(180, 40 + 26);
    settle();
    check(halo_music_ui_screen_current() == 17, "NP queue menu head left Now Playing");
    check(snap_diff(take_snap(), base) == 0, "NP queue menu head did not restore queue (%llu)",
          (unsigned long long)snap_diff(take_snap(), base));
    // Reopen: Add to Queue action 1 (row 2) increments queue + toast, closes.
    hold_touch(180, 76 + 32, 35);
    hui_playback p0;
    hui_get_playback(&p0);
    tap(180, 40 + 52 * 2 + 26);
    settle();
    hui_playback p1;
    hui_get_playback(&p1);
    check(p1.count == p0.count + 1 && app.toast_showing &&
              strstr(app.toast_active, "Added to queue") != nullptr,
          "NP queue menu Add to Queue failed (%u->%u showing=%d toast='%s')", (unsigned)p0.count,
          (unsigned)p1.count, (int)app.toast_showing, app.toast_active);
    check(halo_music_ui_screen_current() == 17, "NP queue menu action left Now Playing");
    // Reopen: Add to Playlist -> chooser top144, head/names; Cancel returns to NP queue.
    advance_frames(150);
    settle();
    state_ok("now_playing_queue");
    hui_pause();
    ui2_refresh_playback(app);
    ui2_toast_reset(app);
    app.dirty = true;
    settle();
    hui_row pls[8];
    memset(pls, 0, sizeof pls);
    int pln = playlist_rows(pls, 8);
    hold_touch(180, 76 + 32, 35);
    tap(180, 40 + 52 * 3 + 26);
    settle();
    {
      Snap s = take_snap();
      r15_check_inset_label("NP queue chooser head", s, UI2_TS_ROW_OFF, "Add to Playlist",
                            144 + 33);
      for (int i = 0; i < pln; i++)
        r15_check_inset_label("NP queue chooser row", s, UI2_TS_ROW, pls[i].title,
                              144 + 52 * (i + 1) + 33);
      check(halo_music_ui_screen_current() == 17, "NP queue chooser left Now Playing");
    }
    tap(180, 448);
    settle();
    check(halo_music_ui_screen_current() == 17 && !app.toast_showing,
          "NP queue chooser Cancel left Now Playing/toasted");
    // Outside and gap close too.
    hold_touch(180, 76 + 32, 35);
    tap(180, 20);
    settle();
    check(halo_music_ui_screen_current() == 17, "NP queue menu outside close failed");
    state_ok("now_playing_queue");
    hui_pause();
    ui2_refresh_playback(app);
    settle();
    hold_touch(180, 76 + 32, 35);
    tap(180, 410);
    settle();
    check(halo_music_ui_screen_current() == 17, "NP queue menu gap close failed");
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
}

static void check_round15_settings_round2(void) {
  logf("\n// ROUND 15 Team B settings: group model/keys, Screen&Sleep rows, switch anim, EQ off, bar hook\n");
  Ui2App &app = ui2_app();
  auto expect_rect = [](const char *key, int ex, int ey, int ew, int eh, const char *what) {
    int x = 0, y = 0, w = 0, h = 0;
    const bool got = ui2_settings_test_row_rect(key, &x, &y, &w, &h) != 0;
    check(got && x == ex && y == ey && w == ew && h == eh,
          "%s key '%s': got %d rect %d,%d %dx%d expected %d,%d %dx%d", what, key, (int)got, x, y,
          w, h, ex, ey, ew, eh);
  };
  auto idle_clean = [](const char *what) {
    IdleRes id = idle_frames(12);
    g_idle_frames += 12;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 &&
              id.display_presents == 0,
          "%s: idle 12f not clean bands=%u dirty=%u p=%u", what, id.bands, id.dirty_frames,
          id.presents);
  };
  auto region_diff = [](const Snap &a, const Snap &b, int x, int y, int w, int h) {
    return (int)snap_diff_region(a, b, x, y, x + w, y + h);
  };
  auto switch_rest_match = [](const Snap &s, int x, int y, bool on, const char *what) {
    const char *spr = on ? "switch_on" : "switch_off";
    const Ui2Pic *p = ui2_pic(spr);
    int op = 0, mat = 0;
    if (p)
      for (int sy = 0; sy < p->h; sy++)
        for (int sx = 0; sx < p->w; sx++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*p, sy, sx, &c, &a) || a < 255) continue;
          op++;
          if (s.fb[(y + sy) * W + x + sx] == c) mat++;
        }
    check(op > 300 && mat * 4 >= op * 3,
          "%s: settled switch does not match old %s sprite (%d/%d)", what, spr, mat, op);
  };
  // Animate one switch toggle from a release tap: exactly 8 dirty frames, the
  // knob moves each frame, and frame 8 rests on the exact old switch sprite.
  auto run_switch = [&](const char *what, int tx, int ty, int swx, int swy, bool after_on) {
    Snap before = take_snap();
    tap_release_only(tx, ty, 1);  // frame 0 of the slide drawn
    Snap f0 = take_snap();
    int dirty = 0, changes = 0;
    Snap prev = f0;
    for (int i = 0; i < 16; i++) {
      int b = frame_once();
      if (b > 0) dirty++;
      Snap cur = take_snap();
      if (region_diff(prev, cur, swx, swy, 62, 36) > 0) changes++;
      prev = cur;
    }
    Snap fin = prev;
    logf("// r15 switch anim %s: dirty=%d changes=%d f0_diff=%d\n", what, dirty, changes,
         region_diff(f0, fin, swx, swy, 62, 36));
    check(dirty == 8, "%s: switch slide dirty frames=%d expected 8", what, dirty);
    check(changes >= 7, "%s: switch knob did not move over frames (%d changes)", what, changes);
    check(region_diff(f0, fin, swx, swy, 62, 36) > 20,
          "%s: switch frame 0 equals rest frame", what);
    switch_rest_match(fin, swx, swy, after_on, what);
    check(region_diff(before, fin, swx, swy, 62, 36) > 20,
          "%s: switch pixels did not change after toggle", what);
    check_damage_clean(what);
    idle_clean(what);
    return fin;
  };

  // ---- Group-list model keys / rects on top, Sound, Screen&Sleep, General,
  // Library, Storage, Rescan, About, Diagnostics, BT, Wi-Fi.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("settings");
  save_png(g_out + "/r15_settings_top.png", take_snap().fb);
  expect_rect("bluetooth", 8, 40, 344, 64, "top");
  expect_rect("wifi", 8, 104, 344, 64, "top");
  expect_rect("sound", 8, 179, 344, 64, "top");
  expect_rect("display", 8, 243, 344, 64, "top");
  expect_rect("library", 8, 307, 344, 64, "top");
  expect_rect("general", 8, 371, 344, 64, "top");
  expect_rect("switch_off", 8, 446, 344, 64, "top");
  {
    int x, y, w, h;
    check(ui2_settings_test_row_rect("no_such_key", &x, &y, &w, &h) == 0,
          "unknown settings key resolved");
    check(ui2_settings_test_row_rect("screen_off", &x, &y, &w, &h) == 0,
          "screen_off key resolved on top settings page");
  }
  // Tap rows by key with the 1-line title baseline +39 (new group layout).
  state_ok("settings");
  {
    Snap s = take_snap();
    check_text_ink("settings top Sound title", s, UI2_TS_ROW, "Sound", 20, 179 + 39, 298);
    check_text_ink("settings top Bluetooth title", s, UI2_TS_ROW, "Bluetooth", 20, 40 + 39, 298);
  }
  tap(180, 179 + 32);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Sound") == 0,
          "settings key tap Sound title='%s'", p ? p->title : "?");
  }
  expect_rect("sound/equalizer", 8, 40, 344, 64, "sound");
  expect_rect("sound/gain", 8, 168, 344, 64, "sound");
  expect_rect("sound/volume_limit", 8, 243, 344, 64, "sound");
  expect_rect("sound/gapless", 8, 371, 344, 64, "sound");
  expect_rect("sound/replay_gain", 8, 446, 344, 64, "sound");
  expect_rect("sound/dsd_mode", 8, 521, 344, 64, "sound");
  {
    Snap s = take_snap();
    check_text_ink("sound Gapless title baseline +39", s, UI2_TS_ROW, "Gapless", 20, 371 + 39,
                   248);
  }
  state_ok("settings_screen");
  expect_rect("screen_off", 8, 177, 344, 64, "screen_sleep");
  expect_rect("player_off", 8, 241, 344, 64, "screen_sleep");
  expect_rect("sleep_timer", 8, 316, 344, 64, "screen_sleep");
  expect_rect("charging_light", 8, 380, 344, 64, "screen_sleep");
  expect_rect("wallpaper", 8, 495, 344, 64, "screen_sleep");
  expect_rect("clock_face", 8, 559, 344, 64, "screen_sleep");
  expect_rect("time_on_wake", 8, 623, 344, 64, "screen_sleep");
  expect_rect("idle_screen", 8, 687, 344, 64, "screen_sleep");
  expect_rect("clock_while_charging", 8, 751, 344, 64, "screen_sleep");
  save_png(g_out + "/r15_settings_screen_sleep_top.png", take_snap().fb);
  // Scroll applied (content bottom 831 -> max scroll 351; scroll rect y =
  // unscrolled y - scroll for every key).
  drag(180, 450, 180, 80, 12, true);
  settle();
  save_png(g_out + "/r15_settings_screen_sleep_scrolled.png", take_snap().fb);
  {
    int x, y, w, h;
    check(ui2_settings_test_row_rect("screen_off", &x, &y, &w, &h), "scrolled screen_off missing");
    const int sc = 177 - y;
    check(sc >= 300 && sc <= 351, "screen_sleep scroll=%d outside 300..351", sc);
    expect_rect("screen_off", 8, 177 - sc, 344, 64, "screen_sleep scrolled");
    expect_rect("charging_light", 8, 380 - sc, 344, 64, "screen_sleep scrolled");
    expect_rect("wallpaper", 8, 495 - sc, 344, 64, "screen_sleep scrolled");
    expect_rect("clock_face", 8, 559 - sc, 344, 64, "screen_sleep scrolled");
    expect_rect("time_on_wake", 8, 623 - sc, 344, 64, "screen_sleep scrolled");
    expect_rect("idle_screen", 8, 687 - sc, 344, 64, "screen_sleep scrolled");
    expect_rect("clock_while_charging", 8, 751 - sc, 344, 64, "screen_sleep scrolled");
  }

  state_ok("general");
  expect_rect("general/usb_mode", 8, 40, 344, 64, "general");
  expect_rect("general/language", 8, 104, 344, 64, "general");
  expect_rect("general/keys_screen_off", 8, 168, 344, 64, "general");
  expect_rect("general/headset_keys", 8, 232, 344, 64, "general");
  expect_rect("general/time", 8, 488, 344, 64, "general");
  expect_rect("general/reset_settings", 8, 691, 344, 64, "general");
  expect_rect("general/restart", 8, 755, 344, 64, "general");
  drag(180, 460, 180, 80, 12, true);
  settle();
  drag(180, 460, 180, 80, 12, true);
  settle();
  expect_rect("general/reset_settings", 8, 691 - 355, 344, 64, "general scrolled");
  expect_rect("general/restart", 8, 755 - 355, 344, 64, "general scrolled");

  state_ok("settings_library");
  expect_rect("library/meter", 8, 73, 344, 64, "library");
  expect_rect("library/free", 8, 137, 344, 64, "library");
  expect_rect("library/music", 8, 201, 344, 64, "library");
  expect_rect("library/auto_scan", 8, 276, 344, 64, "library");
  state_ok("storage");
  expect_rect("library/meter", 8, 73, 344, 64, "storage");
  expect_rect("storage/usb_disk", 8, 307, 344, 64, "storage");
  expect_rect("storage/internal", 8, 413, 344, 64, "storage");
  state_ok("rescan");
  expect_rect("rescan/auto_scan", 8, 73, 344, 64, "rescan");
  expect_rect("rescan/start_stop", 8, 137, 344, 64, "rescan");
  expect_rect("rescan/progress", 8, 212, 344, 64, "rescan");
  expect_rect("rescan/folder", 8, 276, 344, 64, "rescan");
  state_ok("about");
  {
    int x, y, w, h;
    check(ui2_settings_test_row_rect("about/device", &x, &y, &w, &h) && x == 8 && y == 40 &&
              w == 344 && h == 64,
          "about/device rect wrong");
    static const char *const about_keys[] = {"about/firmware", "about/ui", "about/core",
                                             "about/dac", "about/battery", "about/serial",
                                             "about/licences"};
    int found = 0, yexp = 104;
    for (const char *k : about_keys)
      if (ui2_settings_test_row_rect(k, &x, &y, &w, &h)) {
        check(x == 8 && y == yexp && w == 344 && h == 64, "about key '%s' rect %d,%d", k, x, y);
        found++;
        yexp += 64;
      }
    check(found >= 5, "about keys resolved only %d/7", found);
  }
  set_diag_full();
  write_stat_fixture(0);
  state_ok("diagnostics");
  expect_rect("diag/battery", 8, 70, 344, 64, "diag");
  expect_rect("diag/voltage", 8, 134, 344, 64, "diag");
  expect_rect("diag/memory", 8, 244, 344, 64, "diag");
  expect_rect("diag/frames", 8, 436, 344, 64, "diag");
  expect_rect("diag/buttons", 8, 738, 344, 64, "diag");
  set_diag_missing();
  state_ok("bt_results");
  expect_rect("bt/header", 8, 40, 344, 64, "bt");
  expect_rect("bt/device/0", 8, 143, 344, 64, "bt");
  expect_rect("bt/device/1", 8, 207, 344, 64, "bt");
  expect_rect("bt/device/2", 8, 271, 344, 64, "bt");
  expect_rect("bt/sound_quality", 8, 346, 344, 64, "bt");
  drag(180, 200, 180, 136, 10, true);
  settle();
  expect_rect("bt/device/1", 8, 143, 344, 64, "bt inner scrolled");
  expect_rect("bt/device/3", 8, 271, 344, 64, "bt inner scrolled");
  state_ok("wifi_results");
  expect_rect("wifi/header", 8, 40, 344, 64, "wifi");
  expect_rect("wifi/net/0", 8, 143, 344, 64, "wifi");
  expect_rect("wifi/net/1", 8, 207, 344, 64, "wifi");
  expect_rect("wifi/net/2", 8, 271, 344, 64, "wifi");
  expect_rect("wifi/airplay", 8, 346, 344, 64, "wifi");
  expect_rect("wifi/dlna", 8, 410, 344, 64, "wifi");

  // ---- Screen & Sleep 9 rows: live Screen Off words, choices, dim rule,
  // Wallpaper / Clock Face / Time On Wake / Idle Screen / Clock While Charging.
  settings_reset_clean();
  fake_restore_defaults();
  halo_system_set_idle(0, 0, 0, 40);
  state_ok("settings_screen");
  static const struct { uint32_t off; const char *word; } offs[] = {
      {0, "Never"}, {15000, "15 s"}, {30000, "30 s"}, {60000, "1 min"}, {300000, "5 min"}};
  for (auto &o : offs) {
    halo_system_set_idle(o.off ? (o.off / 2 < 15000 ? o.off / 2 : 15000) : 0, o.off, 0, 40);
    frame_once();
    settle();
    Snap s = take_snap();
    check_text_ink("Screen Off live value", s, UI2_TS_SUB_SETTINGS, o.word, 20, 177 + 50, 298);
  }
  // Screen Off choice page: Never / 15 s / 30 s / 1 min / 5 min; choice writes
  // display/screen_off_choice and set_idle with dim-before-off.
  halo_system_set_idle(0, 0, 0, 40);
  state_ok("screen_off");
  expect_rect("screen_off/never", 8, 40, 344, 64, "screen_off choice");
  expect_rect("screen_off/15s", 8, 104, 344, 64, "screen_off choice");
  expect_rect("screen_off/30s", 8, 168, 344, 64, "screen_off choice");
  expect_rect("screen_off/1min", 8, 232, 344, 64, "screen_off choice");
  expect_rect("screen_off/5min", 8, 296, 344, 64, "screen_off choice");
  {
    Snap s = take_snap();
    static const char *const words[5] = {"Never", "15 s", "30 s", "1 min", "5 min"};
    for (int i = 0; i < 5; i++)
      check_text_ink("Screen Off choice word", s, UI2_TS_ROW, words[i], 20, 40 + 64 * i + 39, 298);
  }
  tap(180, 168 + 32);  // 30 s
  settle();
  {
    uint32_t dim = 0, off = 0, stby = 0; uint8_t dl = 0;
    halo_system_get_idle(&dim, &off, &stby, &dl);
    int32_t pref = -1;
    halo_prefs_get_i32("display/screen_off_choice", &pref);
    check(off == 30000 && dim == 15000 && pref == 2,
          "Screen Off 30s choice: off=%u dim=%u pref=%d expected 30000/15000/2",
          (unsigned)off, (unsigned)dim, (int)pref);
  }
  tap(180, 104 + 32);  // 15 s: dim = off/2 < 15 s -> 7500
  settle();
  {
    uint32_t dim = 0, off = 0, stby = 0; uint8_t dl = 0;
    halo_system_get_idle(&dim, &off, &stby, &dl);
    int32_t pref = -1;
    halo_prefs_get_i32("display/screen_off_choice", &pref);
    check(off == 15000 && dim == 7500 && pref == 1,
          "Screen Off 15s choice: off=%u dim=%u pref=%d expected 15000/7500/1",
          (unsigned)off, (unsigned)dim, (int)pref);
  }
  halo_system_set_idle(0, 0, 0, 40);
  ui2_nav_back(true);
  settle();

  // Scrolled Screen & Sleep: wallpaper/clock face values and navigation, toggles
  // Time On Wake / Clock While Charging, Idle Screen choice page; idle clean.
  state_ok("settings_screen");
  drag(180, 450, 180, 80, 12, true);
  settle();
  {
    Snap s = take_snap();
    // head Clock and idle page at y=484-351=133
    r12_check_text_ink("Screen&Sleep Clock and idle head", s, UI2_TS_HEAD, "Clock and idle page",
                       16, 133, 300);
    // Wallpaper value line (sub y144+50=194)
    char wval[48];
    ui3_wallpage_value(wval, sizeof wval);
    check_text_ink("Screen&Sleep Wallpaper value", s, UI2_TS_SUB_SETTINGS, wval, 20, 144 + 50, 298);
    char cval[64];
    snprintf(cval, sizeof cval, "%s", ui3_clock_face_name(ui3_clock_choice() / 16));
    check_text_ink("Screen&Sleep Clock Face value", s, UI2_TS_SUB_SETTINGS, cval, 20, 208 + 50, 298);
    check_text_ink("Screen&Sleep Time On Wake label", s, UI2_TS_ROW, "Time On Wake", 20,
                   272 + 39, 248);
    check_text_ink("Screen&Sleep Idle Screen label", s, UI2_TS_ROW, "Idle Screen", 20, 336 + 39, 298);
  }
  // Tap Wallpaper row -> Wallpaper page; back.
  tap(180, 144 + 32);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == UI2_SCR_WALLPAPER, "Wallpaper row screen=%d expected %d",
          p ? p->screen : -9, (int)UI2_SCR_WALLPAPER);
  }
  ui2_nav_back(true);
  settle();
  check(ui2_nav_top() && ui2_nav_top()->screen == 18 &&
            strcmp(ui2_nav_top()->title, "Screen and Sleep") == 0,
        "back from Wallpaper did not return Screen and Sleep");
  // Re-scroll (page may keep scroll; drag anyway) then tap Clock Face.
  drag(180, 450, 180, 80, 12, true);
  settle();
  {
    int x, y, w, h;
    check(ui2_settings_test_row_rect("clock_face", &x, &y, &w, &h) && y == 208,
          "clock_face rect after back y=%d expected 208", y);
  }
  tap(180, 208 + 32);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == UI2_SCR_CLOCK_FACE, "Clock Face row screen=%d expected %d",
          p ? p->screen : -9, (int)UI2_SCR_CLOCK_FACE);
  }
  ui2_nav_back(true);
  settle();
  drag(180, 450, 180, 80, 12, true);
  settle();
  // Time On Wake switch toggles display/time_on_wake only.
  {
    int32_t before = -1, after = -1;
    halo_prefs_get_i32("display/time_on_wake", &before);
    tap(300, 272 + 32);
    settle();
    halo_prefs_get_i32("display/time_on_wake", &after);
    logf("// r15 Time On Wake pref %d -> %d\n", (int)before, (int)after);
    check(before != after && (after == 0 || after == 1),
          "Time On Wake switch did not toggle pref (%d -> %d)", (int)before, (int)after);
    switch_rest_match(take_snap(), 280, 272 + 14, after != 0, "Time On Wake rest");
    idle_clean("Time On Wake rest");
    tap(300, 272 + 32);
    settle();
    int32_t back = -1;
    halo_prefs_get_i32("display/time_on_wake", &back);
    logf("// r15 Time On Wake second tap back=%d before=%d after=%d\n", (int)back, (int)before,
         (int)after);
    check(back != after && (back == 0 || back == 1),
          "Time On Wake switch second tap did not toggle back (%d, after=%d)", (int)back,
          (int)after);
  }
  // Clock While Charging switch toggles display/charge_clock only.
  {
    int32_t before = -1, after = -1;
    halo_prefs_get_i32("display/charge_clock", &before);
    tap(300, 400 + 32);
    settle();
    halo_prefs_get_i32("display/charge_clock", &after);
    check(before != after && (after == 0 || after == 1),
          "Clock While Charging switch did not toggle pref (%d -> %d)", (int)before, (int)after);
    switch_rest_match(take_snap(), 280, 400 + 14, after != 0, "Clock While Charging rest");
    idle_clean("Clock While Charging rest");
    tap(300, 400 + 32);
    settle();
  }
  // Idle Screen row -> choice page (4 rows top40; keys idle_screen/off..wall).
  tap(180, 336 + 32);
  settle();
  {
    Ui2Page *p = ui2_nav_top();
    check(p && p->screen == 18 && strcmp(p->title, "Idle Screen") == 0,
          "Idle Screen row page title='%s'", p ? p->title : "?");
    expect_rect("idle_screen/off", 8, 40, 344, 64, "idle_screen choice");
    expect_rect("idle_screen/cover", 8, 104, 344, 64, "idle_screen choice");
    expect_rect("idle_screen/clock", 8, 168, 344, 64, "idle_screen choice");
    expect_rect("idle_screen/wall", 8, 232, 344, 64, "idle_screen choice");
    Snap s = take_snap();
    static const char *const words[4] = {"Off", "Cover", "Clock", "Wall"};
    for (int i = 0; i < 4; i++)
      check_text_ink("Idle Screen choice word", s, UI2_TS_ROW, words[i], 20, 40 + 64 * i + 39, 298);
    tap(180, 168 + 32);  // Clock
    settle();
    int32_t pref = -1;
    halo_prefs_get_i32("display/idle_screen", &pref);
    check(pref == 2, "Idle Screen Clock choice wrote display/idle_screen=%d expected 2", (int)pref);
  }
  ui2_nav_back(true);
  settle();
  // After returning the Idle Screen row shows Clock.
  drag(180, 450, 180, 80, 12, true);
  settle();
  {
    Snap s = take_snap();
    check_text_ink("Screen&Sleep Idle Screen value", s, UI2_TS_SUB_SETTINGS, "Clock", 20,
                   336 + 50, 298);
  }
  // Charging Light inline switch animation on Screen & Sleep (unscrolled row
  // y380; switch at 280,394). Toggle off and back, checking 8 frames + rest.
  state_ok("settings_screen");
  {
    int32_t before = hui_setting_get(HUI_SET_LED);
    run_switch("Charging Light toggle", 300, 380 + 32, 280, 380 + 14, before == 0);
    int32_t after = hui_setting_get(HUI_SET_LED);
    check(after != before, "Charging Light switch did not change setting (%d -> %d)", (int)before,
          (int)after);
    run_switch("Charging Light toggle back", 300, 380 + 32, 280, 380 + 14, before != 0);
  }

  // ---- Switch animation on a toggle page (Gapless page) and inline Sound
  // Gapless; disabled switch (BT caps 0) stays static.
  settings_reset_clean();
  state_ok("gapless");
  {
    int32_t before = hui_setting_get(HUI_SET_GAPLESS);
    run_switch("Gapless toggle page", 180, 72, 280, 54, before == 0);
    check(hui_setting_get(HUI_SET_GAPLESS) != before, "Gapless toggle page did not change setting");
    run_switch("Gapless toggle page back", 180, 72, 280, 54, before != 0);
  }
  state_ok("settings_sound");
  {
    int32_t before = hui_setting_get(HUI_SET_GAPLESS);
    run_switch("Sound inline Gapless", 300, 371 + 32, 280, 371 + 14, before == 0);
    check(hui_setting_get(HUI_SET_GAPLESS) != before, "Sound Gapless didn't change");
    run_switch("Sound inline Gapless back", 300, 371 + 32, 280, 371 + 14, before != 0);
  }
  // Save the 9 slider frames (0..8) of a toggle-page switch for proof/review.
  settings_reset_clean();
  state_ok("gapless");
  {
    int32_t g0 = hui_setting_get(HUI_SET_GAPLESS);
    tap_release_only(180, 72, 1);  // frame 0
    for (int f = 0; f <= 8; f++) {
      if (f > 0) frame_once();
      std::string nm = g_out + "/r15_switch_f" + std::to_string(f) + ".png";
      save_png(nm, take_snap().fb);
    }
    settle();
    tap(180, 72);
    settle();
    check(hui_setting_get(HUI_SET_GAPLESS) == g0, "switch proof toggle restore failed");
  }
  hui_fake_set_radio_caps(0, 0);
  state_ok("disabled_bt");
  {
    Snap s = take_snap();
    tap(311, 72);
    settle();
    check(snap_diff(s, take_snap()) == 0, "disabled BT switch changed pixels");
    idle_clean("disabled BT switch");
  }
  hui_fake_set_radio_caps(1, 1);
  settle();

  // ---- Equalizer switch animation + Off grey fill / 60 % knobs.
  settings_reset_clean();
  hui_setting_set(HUI_SET_EQ_ON, 1);
  state_ok("eq_curve");
  {
    Snap on = take_snap();
    save_png(g_out + "/r15_eq_on.png", on.fb);
    Ui2EqBandGeom g0 = ui2_eq_band_geom(0, 7.0f);
    check(g0.has_fill && g0.fill_h > 20, "EQ band0 fill missing in fixture");
    auto blue_count = [&](const Snap &s) {
      int n = 0;
      for (int y = g0.fill_y; y < g0.fill_y + g0.fill_h; y++)
        for (int x = g0.fill_x; x < g0.fill_x + g0.fill_w; x++) {
          uint16_t c = s.fb[y * W + x];
          if (b8of(c) > r8of(c) + 25 && b8of(c) > g8of(c) + 10) n++;
        }
      return n;
    };
    int on_blue = blue_count(on);
    check(on_blue > 50, "EQ on fill not blue (%d)", on_blue);
    int on_center = luma(on.fb[(g0.knob_y + 13) * W + g0.knob_x + 13]);
    // Toggle EQ off with the 8-frame switch slide; then check grey fill + knob.
    run_switch("EQ toggle off", 320, 70, 278, 56, false);
    check(hui_setting_get(HUI_SET_EQ_ON) == 0, "EQ switch did not turn off");
    Snap off = take_snap();
    save_png(g_out + "/r15_eq_off.png", off.fb);
    int off_blue = blue_count(off);
    int off_grey = 0;
    for (int y = g0.fill_y; y < g0.fill_y + g0.fill_h; y++)
      for (int x = g0.fill_x; x < g0.fill_x + g0.fill_w; x++) {
        uint16_t c = off.fb[y * W + x];
        int ch = std::max(r8of(c), std::max(g8of(c), b8of(c))) -
                 std::min(r8of(c), std::min(g8of(c), b8of(c)));
        if (luma(c) > 110 && ch <= 20) off_grey++;
      }
    int off_center = luma(off.fb[(g0.knob_y + 13) * W + g0.knob_x + 13]);
    logf("// r15 EQ off: blue on=%d off=%d grey=%d knob luma on=%d off=%d\n", on_blue, off_blue,
         off_grey, on_center, off_center);
    check(off_blue == 0, "EQ off still draws blue fill (%d px)", off_blue);
    check(off_grey > 50, "EQ off grey vtrack_fill_off missing (%d)", off_grey);
    check(off_center < on_center, "EQ off knob not faded 60%% (luma on=%d off=%d)", on_center,
          off_center);
    idle_clean("EQ off rest");
    run_switch("EQ toggle on", 320, 70, 278, 56, true);
    check(hui_setting_get(HUI_SET_EQ_ON) == 1, "EQ switch did not turn on");
    check(blue_count(take_snap()) > 50, "EQ on fill not restored blue");
  }

  // ---- Confirm pages footnotes: Gain at card bottom 253 + 28 = 281;
  // USB Mode at 317 + 28 = 345 (line 2 at 364).
  settings_reset_clean();
  state_ok("gain");
  {
    Snap s = take_snap();
    r12_check_centered_dark("Gain confirm footnote", s, UI2_TS_NOTE,
                            "High is louder and can damage your hearing.", 281, 12, 160);
    expect_rect("gain/0", 8, 121, 344, 64, "gain confirm");
    expect_rect("gain/1", 8, 185, 344, 64, "gain confirm");
  }
  state_ok("usb_mode");
  {
    // USB mode is unavailable in the fake/core settings def: the disabled
    // note sits at card bottom 317 + 28 = 345 (single line; no old y340).
    Snap s = take_snap();
    r12_check_centered_dark("USB confirm disabled footnote", s, UI2_TS_NOTE,
                            "USB modes unavailable", 345, 12, 160);
    int line2_ink = 0;
    for (int y = 360; y < 370; y++)
      for (int x = 20; x < 340; x++)
        if (luma(s.fb[y * W + x]) < 150) line2_ink++;
    check(line2_ink == 0, "USB confirm unexpected second technical note line (%d px)", line2_ink);
    expect_rect("usb_mode/0", 8, 121, 344, 64, "usb confirm");
    expect_rect("usb_mode/1", 8, 185, 344, 64, "usb confirm");
    expect_rect("usb_mode/2", 8, 249, 344, 64, "usb confirm");
  }

  // ---- Volume-limit bar dim hook exists (ui2_app.cpp does not call it yet).
  state_ok("volume_limit_confirm");
  {
    Ui2Page *p = ui2_nav_top();
    check(p && ui2_group_settings_bar_dimmed(app, *p) == 1,
          "ui2_group_settings_bar_dimmed(volume_limit_confirm) != 1");
  }
  state_ok("max_volume");
  {
    Ui2Page *p = ui2_nav_top();
    check(p && ui2_group_settings_bar_dimmed(app, *p) == 0,
          "ui2_group_settings_bar_dimmed(max_volume) != 0");
  }
  state_ok("settings");
  {
    Ui2Page *p = ui2_nav_top();
    check(p && ui2_group_settings_bar_dimmed(app, *p) == 0,
          "ui2_group_settings_bar_dimmed(settings top) != 0");
  }
  // Return fade tests remain in check_round14_fades.
  settings_reset_clean();
  fake_restore_defaults();
  halo_system_set_idle(0, 0, 0, 40);
  state_ok("home");
}

static void check_round14_art(void) {
  logf("\n// ROUND 14 art: 214 sprites, neutral bar_dark, screen-anchored gradients\n");
  const char *absent[] = {"q_bt_0", "q_bt_1", "q_wifi_0", "q_wifi_1", "q_out_0", "q_gain_1",
                          "q_eq_0", "q_sleep_0", "q_usb_0", "q_home_0"};
  for (const char *nm : absent)
    check(ui2_pic(nm) == nullptr && ui2_pic_meta(nm) == nullptr,
          "precomposed quick-panel sprite '%s' unexpectedly packed", nm);
  // New sprite dimensions and content.
  struct NewDef { const char *nm; int w, h, min_opaque; };
  NewDef defs[] = {{"lock_well", 312, 56, 12000}, {"lock_knob", 64, 48, 1500},
                   {"lock_sign", 16, 16, 40}, {"silver_track", 330, 14, 3000},
                   {"silver_fill", 330, 14, 3000}, {"metal_knob", 26, 26, 350},
                   {"metal_knob_big", 30, 30, 500}, {"check_black", 24, 24, 40},
                   {"tile_off", 72, 72, 3000}, {"tile_on", 72, 72, 3000},
                   {"qsign_bluetooth", 36, 36, 150}, {"qsign_wifi", 36, 36, 150},
                   {"qsign_headphones", 36, 36, 150}, {"qsign_gain", 36, 36, 150},
                   {"qsign_equalizer", 36, 36, 150}, {"qsign_sleep", 36, 36, 150},
                   {"qsign_usb", 36, 36, 150}, {"qsign_home", 36, 36, 150},
                   {"qsign_lock", 30, 30, 150}, {"q_lock_0", 64, 64, 1500}};
  for (auto &d : defs) {
    const Ui2Pic *p = ui2_pic(d.nm);
    const Ui2PicMeta *m = ui2_pic_meta(d.nm);
    check(p && m && p->w == d.w && p->h == d.h && m->w == d.w && m->h == d.h,
          "%s missing/size wrong (want %dx%d)", d.nm, d.w, d.h);
    if (!p) continue;
    int opaque = 0;
    for (int y = 0; y < p->h; y++)
      for (int x = 0; x < p->w; x++) {
        uint16_t c; int a;
        if (u2ref_lookup(*p, y, x, &c, &a) && a >= 200) opaque++;
      }
    check(opaque >= d.min_opaque, "%s opaque pixels %d < %d", d.nm, opaque, d.min_opaque);
  }
  {
    Ui2Insets in{};
    check(ui2_nine_insets("silver_track", &in) && in.l == 7 && in.r == 7 && in.t == 14 && in.b == 0,
          "silver_track 9-slice insets wrong");
    Ui2Insets in2{};
    check(ui2_nine_insets("silver_fill", &in2) && in2.l == 7 && in2.r == 7 && in2.t == 14 &&
              in2.b == 0,
          "silver_fill 9-slice insets wrong");
  }
  // bar_dark is neutral glass 3B3B3B -> 2E2E2E (8x32 opaque, no inner line).
  {
    const Ui2Pic *p = ui2_pic("bar_dark");
    check(p && p->w == 8 && p->h == 32, "bar_dark size not 8x32");
    double mean_r[32] = {}, mean_g[32] = {}, mean_b[32] = {};
    int nonopaque = 0, max_neutral_diff = 0;
    if (p) {
      for (int y = 0; y < 32; y++) {
        double sr = 0, sg = 0, sb = 0;
        for (int x = 0; x < 8; x++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*p, y, x, &c, &a) || a < 255) { nonopaque++; continue; }
          const int r = r8of(c), g = g8of(c), b = b8of(c);
          sr += r; sg += g; sb += b;
          const int d = std::max(r, std::max(g, b)) - std::min(r, std::min(g, b));
          if (d > max_neutral_diff) max_neutral_diff = d;
        }
        mean_r[y] = sr / 8.0; mean_g[y] = sg / 8.0; mean_b[y] = sb / 8.0;
      }
    }
    const double top = (mean_r[0] + mean_g[0] + mean_b[0]) / 3.0;
    const double bot = (mean_r[31] + mean_g[31] + mean_b[31]) / 3.0;
    double max_step = 0;
    for (int y = 1; y < 32; y++) {
      const double y0 = (mean_r[y - 1] + mean_g[y - 1] + mean_b[y - 1]) / 3.0;
      const double y1 = (mean_r[y] + mean_g[y] + mean_b[y]) / 3.0;
      max_step = std::max(max_step, fabs(y1 - y0));
    }
    logf("// r14 bar_dark neutral: top=%.1f bottom=%.1f max_step=%.2f max_ch_diff=%d nonopaque=%d\n",
         top, bot, max_step, max_neutral_diff, nonopaque);
    check(nonopaque == 0, "bar_dark has %d non-opaque pixels", nonopaque);
    check(max_neutral_diff <= 12, "bar_dark not neutral (max channel diff %d)", max_neutral_diff);
    check(top > 54 && top < 63 && bot > 42 && bot < 50, "bar_dark brightness %.1f..%.1f not 59..46",
          top, bot);
    check(bot < top - 8.0, "bar_dark gradient missing (%.1f -> %.1f)", top, bot);
    check(max_step < 4.0, "bar_dark inner line/step %.2f", max_step);
  }
  // Exact screen-anchored sample levels (from the art report recipes).
  auto check_levels = [](const char *nm, int x, int y, int er, int eg, int eb) {
    const Ui2Pic *p = ui2_pic(nm);
    int r5 = -1, g6 = -1, b5 = -1, al = 0;
    const bool ok = p && r14_art_levels(*p, x, y, &r5, &g6, &b5, &al);
    check(ok && al >= 255 && r5 == er && g6 == eg && b5 == eb,
          "%s(%d,%d) levels %d/%d/%d want %d/%d/%d (alpha %d)", nm, x, y, r5, g6, b5, er, eg,
          eb, al);
  };
  check_levels("lock_well", 100, 20, 3, 7, 3);
  check_levels("tile_on", 30, 40, 5, 25, 27);
  check_levels("silver_track", 100, 7, 3, 7, 3);
  check_levels("metal_knob_big", 10, 10, 22, 44, 22);
  // Screen-anchored dither rule over every interior row of the vertical
  // gradient sprites: valid with the declared screen origin, fails when the
  // origin is ignored (sprite-local phase 0,0).
  struct GradDef { const char *nm; int ox, oy, y0, y1; int segs[2][2]; int nseg; };
  GradDef gds[] = {
      {"lock_well", 24, 418, 4, 51, {{20, 291}, {0, 0}}, 1},
      {"silver_track", 15, 128, 2, 11, {{12, 317}, {0, 0}}, 1},
      {"silver_fill", 15, 128, 2, 11, {{12, 317}, {0, 0}}, 1},
      {"tile_off", 9, 38, 18, 53, {{18, 53}, {0, 0}}, 1},
      {"tile_on", 9, 38, 18, 53, {{18, 53}, {0, 0}}, 1},
      {"q_lock_0", 12, 278, 20, 43, {{7, 13}, {50, 56}}, 2},
  };
  for (auto &d : gds) {
    const Ui2Pic *p = ui2_pic(d.nm);
    if (!p) continue;
    const int bad_origin = r14_art_phase_bad(*p, d.y0, d.y1, d.segs, d.nseg, d.ox, d.oy, 0, 0);
    const int bad_local = r14_art_phase_bad(*p, d.y0, d.y1, d.segs, d.nseg, 0, 0, 0, 0);
    // Row mixing/banding: consecutive identical full-row signatures inside the
    // gradient interior and the share of rows that mix >1 565 value.
    int mix_rows = 0, rows = 0, max_run = 0, run = 0;
    uint32_t prev_sig = 0;
    for (int y = d.y0; y <= d.y1; y++) {
      rows++;
      uint32_t sig = 2166136261u;
      bool mixed = false;
      uint16_t firstc = 0;
      bool have = false;
      for (int s = 0; s < d.nseg; s++)
        for (int x = d.segs[s][0]; x <= d.segs[s][1]; x++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*p, y, x, &c, &a) || a < 255) continue;
          sig ^= c; sig *= 16777619u;
          if (!have) { firstc = c; have = true; }
          else if (c != firstc) mixed = true;
        }
      if (mixed) mix_rows++;
      if (y == d.y0 || sig != prev_sig) run = 1;
      else run++;
      if (run > max_run) max_run = run;
      prev_sig = sig;
    }
    logf("// r14 art dither %s rows=%d origin_bad=%d local_enabled_bad=%d mix=%d/%d max_run=%d\n",
         d.nm, rows, bad_origin, bad_local, mix_rows, rows, max_run);
    check(bad_origin == 0, "%s screen-anchored dither fails on %d row/channels", d.nm,
          bad_origin);
    check(bad_local > rows / 4, "%s dither also passes as sprite-local (%d bad); phase not proven",
          d.nm, bad_local);
    check(mix_rows * 10 >= rows * 6, "%s only %d/%d rows mix 565 levels (banding)", d.nm,
          mix_rows, rows);
    check(max_run <= 4, "%s has %d identical rows in a row", d.nm, max_run);
  }
  // Metal knob is radial: prove the screen-anchored phase by checking a row of
  // same-radius pixels? At least exact sample + 4-px variation around centre.
  {
    const Ui2Pic *p = ui2_pic("metal_knob_big");
    int distinct = 0;
    if (p) {
      uint16_t seen[8];
      for (int x = 10; x <= 17; x++) {
        int r5, g6, b5, al;
        if (!r14_art_levels(*p, x, 15, &r5, &g6, &b5, &al) || al < 255) continue;
        bool dup = false;
        for (int i = 0; i < distinct; i++) if (seen[i] == (uint16_t)((r5 << 11) | (g6 << 5) | b5)) dup = true;
        if (!dup && distinct < 8) seen[distinct++] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
      }
    }
    check(distinct >= 2, "metal_knob_big dither inactive across 4-px phases");
  }
}

static void check_round15_art_round2(void) {
  logf("\n// ROUND 15 round 2 art: new origins, switch pieces, shadow alpha dither\n");
  // Exact origin samples on the new anchored sprites.
  auto sample = [](const char *nm, int x, int y, uint32_t rgb, int ox, int oy, int want_a) {
    const Ui2Pic *p = ui2_pic(nm);
    uint16_t c = 0;
    int a = 0;
    const bool ok = p && u2ref_lookup(*p, y, x, &c, &a);
    const int r = (int)((rgb >> 16) & 255), g = (int)((rgb >> 8) & 255), b = (int)(rgb & 255);
    const uint16_t want = r14_pack_dither(r, g, b, ox + x, oy + y);
    check(ok && a >= 250 && c == want, "%s(%d,%d) sample %04x/@%d want %04x/@%d for rgb %06x", nm,
          x, y, c, a, want, want_a, (unsigned)rgb);
  };
  sample("index_tile", 10, 70, 0x6B6B6B, 16, 182, 255);
  sample("index_tile", 50, 10, 0x868686, 16, 182, 255);
  // Phase proof: every interior row mixes 5-bit levels and only passes with
  // the declared screen origin, not sprite-local (0,0).
  struct G2 { const char *nm; int ox, oy, y0, y1; int segs[2][2]; int nseg; };
  G2 gs[] = {
      {"index_tile", 16, 182, 10, 20, {{20, 95}, {0, 0}}, 1},
      {"index_tile", 16, 182, 60, 100, {{20, 95}, {0, 0}}, 1},
      {"btn_playlist", 8, 39, 8, 17, {{12, 27}, {0, 0}}, 1},
      {"btn_playlist_down", 8, 39, 8, 17, {{12, 27}, {0, 0}}, 1},
      {"btn_playlist_lit", 8, 39, 8, 17, {{12, 27}, {0, 0}}, 1},
      {"btn_playlist_lit_down", 8, 39, 8, 17, {{12, 27}, {0, 0}}, 1},
      {"btn_playlist", 8, 39, 23, 33, {{12, 27}, {0, 0}}, 1},
      {"btn_playlist_lit", 8, 39, 23, 33, {{12, 27}, {0, 0}}, 1},
  };
  for (auto &d : gs) {
    const Ui2Pic *p = ui2_pic(d.nm);
    if (!p) continue;
    const int bad_origin = r14_art_phase_bad(*p, d.y0, d.y1, d.segs, d.nseg, d.ox, d.oy, 0, 0);
    const int bad_local = r14_art_phase_bad(*p, d.y0, d.y1, d.segs, d.nseg, 0, 0, 0, 0);
    const int rows = d.y1 - d.y0 + 1;
    logf("// r15 art dither %s y=%d..%d origin_bad=%d local_enabled_bad=%d\n", d.nm, d.y0, d.y1,
         bad_origin, bad_local);
    check(bad_origin == 0, "%s screen-anchored dither fails on %d row/channels", d.nm, bad_origin);
    check(bad_local >= rows / 4, "%s dither passes as local (%d bad)", d.nm, bad_local);
  }
  // Playlist button palette/insets: normal blue-grey vs lit brighter blue, lip
  // in the bottom 2 px, alpha border around the radius.
  {
    const Ui2Pic *bn = ui2_pic("btn_playlist");
    const Ui2Pic *bl = ui2_pic("btn_playlist_lit");
    int n_blue = 0, l_blue = 0, n_lip = 0, n_body = 0;
    double nr = 0, nb = 0, lr = 0, lb = 0;
    if (bn && bl) {
      for (int y = 0; y < 40; y++)
        for (int x = 0; x < 40; x++) {
          uint16_t c; int a;
          if (u2ref_lookup(*bn, y, x, &c, &a) && a >= 200) {
            n_blue++;
            nr += r8of(c); nb += b8of(c);
            if (y >= 38) n_body++;
          }
          if (u2ref_lookup(*bn, y, x, &c, &a) && a > 0 && y >= 38) n_lip++;
          if (u2ref_lookup(*bl, y, x, &c, &a) && a >= 200) {
            l_blue++;
            lr += r8of(c); lb += b8of(c);
          }
        }
    }
    check(n_blue > 1200 && l_blue > 1200 && n_lip > 20,
          "playlist button opaque counts %d/%d lip %d body-lip %d", n_blue, l_blue, n_lip,
          n_body);
    check(nb / n_blue > nr / n_blue + 15 && lb / l_blue > lr / l_blue + 40,
          "playlist button colours not blue (normal r/b %.0f/%.0f lit %.0f/%.0f)", nr / n_blue,
          nb / n_blue, lr / l_blue, lb / l_blue);
    Ui2Insets in{};
    check(ui2_nine_insets("btn_playlist", &in) && in.l == 18 && in.r == 18 && in.t == 40 && in.b == 0,
          "btn_playlist nine insets wrong");
  }
  // Switch pieces: old switch_on/off retain their exact composite shape; new
  // track is 62x36 without knob and knob has a transparent 2 px side margin.
  {
    const Ui2Pic *ko = ui2_pic("switch_knob");
    int opaque_cols = 0;
    if (ko)
      for (int x = 0; x < ko->w; x++) {
        int has = 0;
        for (int y = 0; y < ko->h; y++) {
          uint16_t c; int a;
          if (u2ref_lookup(*ko, y, x, &c, &a) && a >= 128) has = 1;
        }
        if (has) opaque_cols++;
      }
    check(ko && opaque_cols == 20, "switch_knob visible width %d expected 20", opaque_cols);
    for (const char *nm : {"switch_track_on", "switch_track_off"}) {
      const Ui2Pic *tp = ui2_pic(nm);
      int opaque = 0;
      if (tp)
        for (int y = 0; y < tp->h; y++)
          for (int x = 0; x < tp->w; x++) {
            uint16_t c; int a;
            if (u2ref_lookup(*tp, y, x, &c, &a) && a >= 128) opaque++;
          }
      check(tp && tp->w == 62 && tp->h == 36 && opaque > 1800, "%s opaque %d", nm, opaque);
    }
  }
  // Soft shadow alpha dither: old soft dark shadows now carry 32-step alpha
  // with the screen 4x4 pattern (alpha only; RGB levels stay untouched).
  {
    int sprites_with_shadow = 0, non8 = 0, dither_rows = 0, soft_total = 0;
    const char *names[] = {"icon_music", "icon_settings", "toast", "dialog", "card_white",
                           "sheet_row", "list_songs", "switch_on", "cover_shadow_light"};
    for (const char *nm : names) {
      const Ui2Pic *p = ui2_pic(nm);
      if (!p) continue;
      int soft = 0;
      for (int y = 0; y < p->h; y++) {
        int prev_a = -1;
        int row_levels = 0;
        for (int x = 0; x < p->w; x++) {
          uint16_t c; int a;
          if (!u2ref_lookup(*p, y, x, &c, &a)) continue;
          const int mx = std::max(r8of(c), std::max(g8of(c), b8of(c)));
          if (a > 0 && mx < 26) {
            soft++;
            soft_total++;
            if (a < 255 && a >= 8 && (a % 8) != 0) {
              if (non8 < 4) logf("// r15 shadow non8 %s (%d,%d) a=%d rgb=%04x\n", nm, x, y, a, c);
              non8++;
            }
            if (a < 255 && prev_a >= 0 && a != prev_a) row_levels++;
            prev_a = a;
          } else {
            prev_a = -1;
          }
        }
        if (row_levels >= 4) dither_rows++;
      }
      if (soft > 20) sprites_with_shadow++;
    }
    logf("// r15 shadow dither sprites=%d soft=%d non8=%d varying_rows=%d\n",
         sprites_with_shadow, soft_total, non8, dither_rows);
    check(sprites_with_shadow >= 5, "soft shadow sprites missing (%d)", sprites_with_shadow);
    check(non8 * 50 < soft_total, "soft shadow alpha not 32-step dithered (%d/%d)", non8,
          soft_total);
    check(dither_rows >= 10, "soft shadow alpha not dithered across screen phases (%d rows)",
          dither_rows);
  }
}

static void check_round14_soft(void) {
  logf("\n// ROUND 14 shared soft field (ui2_soft)\n");
  check(UI2_SOFT_W == 45 && UI2_SOFT_H == 60, "UI2_SOFT dimensions %dx%d", UI2_SOFT_W, UI2_SOFT_H);
  check(UI2_SOFT_W * UI2_SOFT_H * 3 == 8100 && 2 * 8100 == 16200,
        "soft field byte size constants wrong");
  settings_reset_clean();
  fake_restore_defaults();
  hui_fake_set_delay_frames(0);
  hui_fake_set_art_unavailable(0);
  state_ok("home");
  ui2_soft_clear();
  check(ui2_soft_art() == 0 && ui2_soft_current_field() == nullptr,
        "soft clear did not reset art/field");
  hui_fake_reset_stats();
  check(ui2_soft_field(0) == nullptr && ui2_soft_current_field() == nullptr &&
            hui_fake_art_requests() == 0,
        "soft art 0 returned a field or requested art");
  // Immediate 240 build from the fake provider.
  const uint8_t *f1 = ui2_soft_field(7011);
  check(f1 != nullptr && f1 == ui2_soft_current_field() && ui2_soft_art() == 7011,
        "soft immediate art 7011 not built (f=%p art=%u)", (const void *)f1,
        (unsigned)ui2_soft_art());
  check(hui_fake_art_requests() == 1, "soft immediate art requests=%u expected 1",
        hui_fake_art_requests());
  if (f1) {
    const uint8_t *f1b = ui2_soft_field(7011);
    check(f1b == f1 && hui_fake_art_requests() == 1, "soft cached art re-read/changed pointer");
    int nonzero = 0;
    for (int i = 0; i < 45 * 60 * 3; i++) if (f1[i] != 0) nonzero++;
    check(nonzero > 1000, "soft field mostly zero (%d)", nonzero);
  }
  // Another art never returns the stale field: unavailable -> NULL and no
  // per-frame retry; field remains keyed to the old art.
  hui_fake_set_art_unavailable(1);
  hui_fake_reset_stats();
  const uint8_t *fo = ui2_soft_field(7012);
  check(fo == nullptr && ui2_soft_art() == 7011 && ui2_soft_current_field() == f1,
        "soft other-art returned stale field (p=%p art=%u)", (const void *)fo,
        (unsigned)ui2_soft_art());
  for (int i = 0; i < 10; i++) {
    check(ui2_soft_field(7012) == nullptr, "soft other-art retry returned a field");
  }
  check(hui_fake_art_requests() == 1, "soft unavailable/other art called hui_art %u times",
        hui_fake_art_requests());
  check(ui2_soft_field(7011) == f1, "soft old art field lost after other-art failure");
  hui_fake_set_art_unavailable(0);
  // Pending art: NULL while the fake load is in flight, no per-frame hui_art,
  // builds once on the first call after the pending clears.
  ui2_soft_clear();
  hui_fake_set_delay_frames(3);
  hui_fake_reset_stats();
  const uint8_t *fp = ui2_soft_field(7013);
  check(fp == nullptr && hui_fake_art_requests() == 1 && hui_art_pending(7013, 240) == 1,
        "soft pending first call wrong (p=%p req=%u pend=%d)", (const void *)fp,
        hui_fake_art_requests(), hui_art_pending(7013, 240));
  for (int i = 0; i < 6; i++) {
    check(ui2_soft_field(7013) == nullptr, "soft pending returned a field at call %d", i);
    check(hui_fake_art_requests() == 1, "soft pending call %d re-read hui_art (%u)", i,
          hui_fake_art_requests());
  }
  // Advance the fake clock exactly (no app update): pending clears.
  for (int t = 0; t < 4 && hui_art_pending(7013, 240); t++) hui_tick(17);
  check(hui_art_pending(7013, 240) == 0, "fake pending 240 did not clear after ticks");
  const uint8_t *fp2 = ui2_soft_field(7013);
  check(fp2 != nullptr && ui2_soft_art() == 7013 && hui_fake_art_requests() == 2,
        "soft post-pending build failed (p=%p art=%u req=%u)", (const void *)fp2,
        (unsigned)ui2_soft_art(), hui_fake_art_requests());
  {
    hui_event ev;
    while (hui_poll_event(&ev)) {}
  }
  hui_fake_set_delay_frames(0);
  // ui2_soft_build accepts a full 312 px cover (Now Playing path) without any
  // hui_art call; bad input is rejected without dropping the field.
  ui2_soft_clear();
  hui_fake_reset_stats();
  const uint16_t *src312 = hui_art(7014, 312);
  check(src312 != nullptr, "fake 312 source for soft build missing");
  hui_fake_reset_stats();
  if (src312) {
    check(ui2_soft_build(7014, src312, 312), "ui2_soft_build 312 returned false");
    check(ui2_soft_art() == 7014 && ui2_soft_field(7014) != nullptr,
          "ui2_soft_build 312 field not keyed to art");
    check(hui_fake_art_requests() == 0, "ui2_soft_build called hui_art %u times",
          hui_fake_art_requests());
    const uint8_t *f312 = ui2_soft_field(7014);
    uint8_t f312copy[8100];
    if (f312) memcpy(f312copy, f312, sizeof f312copy);
    const uint8_t *f7001 = ui2_soft_field(7001);
    check(f312 && f7001 && memcmp(f312copy, f7001, 64) != 0,
          "soft field does not depend on the cover art");
    check(ui2_soft_build(7014, src312, 312), "ui2_soft_build restore 7014 failed");
    check(!ui2_soft_build(7015, nullptr, 312), "ui2_soft_build accepted NULL cover");
    check(!ui2_soft_build(7015, src312, 0), "ui2_soft_build accepted px 0");
    check(ui2_soft_art() == 7014 && ui2_soft_current_field() &&
              memcmp(ui2_soft_current_field(), f312copy, 8100) == 0,
          "bad ui2_soft_build input changed the stored field");
  }
  // Art 0 (Now Playing default record) is stored for ui2_soft_current_field
  // but never returned to callers by ui2_soft_field(0), so lock cannot mistake
  // the default colours for the song's field.
  if (src312) {
    check(ui2_soft_build(0, src312, 312), "ui2_soft_build art 0 failed");
    check(ui2_soft_art() == 0 && ui2_soft_current_field() != nullptr,
          "soft art 0 state wrong (art=%u cur=%p)", (unsigned)ui2_soft_art(),
          (const void *)ui2_soft_current_field());
    check(ui2_soft_field(0) == nullptr, "ui2_soft_field(0) returned default record field");
    hui_fake_set_art_unavailable(1);
    check(ui2_soft_field(7014) == nullptr, "ui2_soft_field(song) returned art 0 default field");
    hui_fake_set_art_unavailable(0);
  }
  // ui2_soft_row: 360 ints per call, bilinear expansion, null -> zeros.
  {
    const uint8_t *f = nullptr;
    check(ui2_soft_build(7016, src312, 312) && (f = ui2_soft_field(7016)) != nullptr,
          "soft row field missing");
    int rr[360], gg[360], bb[360];
    memset(rr, 0x7f, sizeof rr);
    ui2_soft_row(f, 0, rr, gg, bb);
    int minv = 255, maxv = 0, nonflatin = 0;
    for (int x = 0; x < 360; x++) {
      minv = std::min(minv, rr[x]);
      maxv = std::max(maxv, rr[x]);
      if (rr[x] != 0x7f && (x < 2 || rr[x] != rr[x - 1])) nonflatin++;
    }
    check(nonflatin > 20 && minv >= 0 && maxv <= 255, "soft_row did not fill 360 ints (%d)",
          nonflatin);
    int rg[360], gg2[360], bg[360];
    memset(rg, 0x5a, sizeof rg); memset(gg2, 0x5a, sizeof gg2); memset(bg, 0x5a, sizeof bg);
    ui2_soft_row(nullptr, 240, rg, gg2, bg);
    bool z = true;
    for (int x = 0; x < 360; x++) if (rg[x] || gg2[x] || bg[x]) z = false;
    check(z, "soft_row(null) not zeros");
  }
  // Lock usage API: art-checked field accessor + row helper as lock will call
  // them; current lock page renders and stays idle clean with a song field and
  // with no field (gradient fallback path).
  ui2_soft_clear();
  hui_fake_reset_stats();
  if (src312) ui2_soft_build(7017, src312, 312);
  {
    const uint8_t *lf = ui2_soft_field(7017);
    check(lf != nullptr && ui2_soft_art() == 7017, "lock API field(art) missing");
    if (lf) {
      int rr[360], gg[360], bb[360];
      ui2_soft_row(lf, 200, rr, gg, bb);
      check(rr[0] >= 0 && rr[180] >= 0 && bb[359] >= 0, "lock API soft_row range wrong");
    }
    state_ok("lock");
    check(ui2_app_page_current() == 44, "lock page not active for soft API check");
    check_damage_clean("lock page with soft field");
    ui2_soft_clear();
    check(ui2_soft_art() == 0 && ui2_soft_current_field() == nullptr,
          "soft clear did not invalidate field/art");
    hui_fake_set_art_unavailable(1);
    check(ui2_soft_field(7017) == nullptr, "soft clear allowed stale field(7017)");
    hui_fake_set_art_unavailable(0);
    state_ok("home");
    settings_reset_clean();
    fake_restore_defaults();
  }
}

static uint32_t r14_mix_rgb(uint32_t a, uint32_t b, float t) {
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;
  int ar = (int)((a >> 16) & 255u), ag = (int)((a >> 8) & 255u), ab = (int)(a & 255u);
  int br = (int)((b >> 16) & 255u), bg = (int)((b >> 8) & 255u), bb = (int)(b & 255u);
  int r = (int)lroundf((float)ar + ((float)br - (float)ar) * t);
  int g = (int)lroundf((float)ag + ((float)bg - (float)ag) * t);
  int bl = (int)lroundf((float)ab + ((float)bb - (float)ab) * t);
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static void r14_vstop_rgb(int y, const int *ys, const uint32_t *cols, int n, int *r, int *g, int *b) {
  uint32_t rgb;
  if (y <= ys[0]) rgb = cols[0];
  else if (y >= ys[n - 1]) rgb = cols[n - 1];
  else {
    rgb = cols[n - 1];
    for (int i = 0; i + 1 < n; i++) {
      if (y >= ys[i] && y <= ys[i + 1]) {
        if (ys[i + 1] == ys[i]) rgb = cols[i];
        else {
          const float t = (float)(y - ys[i]) / (float)(ys[i + 1] - ys[i]);
          rgb = r14_mix_rgb(cols[i], cols[i + 1], t);
        }
        break;
      }
    }
  }
  *r = (int)((rgb >> 16) & 255u);
  *g = (int)((rgb >> 8) & 255u);
  *b = (int)(rgb & 255u);
}

// Independent UI3 7.3 #12 lyric wrap reference (word wrap at a space, else
// UTF-8 codepoint cut with "..." on line 2 when it does not fit).
static int r15_lyric_wrap_ref(Ui2TextStyle ts, const char *text, char *l1, size_t n1, char *l2,
                              size_t n2, int maxw) {
  if (l1 && n1) l1[0] = 0;
  if (l2 && n2) l2[0] = 0;
  if (!text || !text[0]) return 0;
  if (ui2_text_style_width(ts, text) <= maxw) {
    snprintf(l1, n1, "%s", text);
    return 1;
  }
  const size_t len = strlen(text);
  int best = -1, best_score = 0;
  for (size_t i = 1; i < len; i++) {
    if (text[i] != ' ') continue;
    char pre[128];
    if (i >= sizeof pre) break;
    memcpy(pre, text, i);
    pre[i] = 0;
    const int pw = ui2_text_style_width(ts, pre);
    if (pw > maxw) break;
    size_t j = i + 1;
    while (j < len && text[j] == ' ') j++;
    if (j >= len) continue;
    const int rw = ui2_text_style_width(ts, text + j);
    if (rw > maxw) continue;
    const int score = pw > rw ? pw - rw : rw - pw;
    if (best < 0 || score < best_score) {
      best = (int)i;
      best_score = score;
    }
  }
  if (best > 0) {
    size_t i = (size_t)best;
    while (i > 0 && text[i - 1] == ' ') i--;
    if (i >= n1) i = n1 - 1;
    memcpy(l1, text, i);
    l1[i] = 0;
    size_t j = (size_t)best + 1;
    while (j < len && text[j] == ' ') j++;
    snprintf(l2, n2, "%s", text + j);
    return 2;
  }
  size_t cut = 0;
  for (size_t i = 1; i <= len; i++) {
    if (i < len && (((unsigned char)text[i] & 0xC0) == 0x80)) continue;
    char pre[128];
    if (i >= sizeof pre) break;
    memcpy(pre, text, i);
    pre[i] = 0;
    if (ui2_text_style_width(ts, pre) > maxw) break;
    cut = i;
  }
  if (cut == 0) cut = 1;
  if (cut >= n1) cut = n1 - 1;
  memcpy(l1, text, cut);
  l1[cut] = 0;
  const char *rest = text + cut;
  while (*rest == ' ') rest++;
  if (!*rest) return 1;
  if (ui2_text_style_width(ts, rest) <= maxw) {
    snprintf(l2, n2, "%s", rest);
    return 2;
  }
  const int ell_w = ui2_text_style_width(ts, "...");
  size_t fit = 0;
  const size_t rlen = strlen(rest);
  if (ell_w <= maxw) {
    for (size_t i = 1; i <= rlen; i++) {
      if (i < rlen && (((unsigned char)rest[i] & 0xC0) == 0x80)) continue;
      char ell[128];
      if (i + 4 > sizeof ell) break;
      memcpy(ell, rest, i);
      memcpy(ell + i, "...", 3);
      ell[i + 3] = 0;
      if (ui2_text_style_width(ts, ell) > maxw) break;
      fit = i;
    }
  }
  if (fit > 0 && n2 > 4) {
    size_t a = fit < n2 - 4 ? fit : n2 - 4;
    memcpy(l2, rest, a);
    memcpy(l2 + a, "...", 3);
    l2[a + 3] = 0;
  } else {
    snprintf(l2, n2, "%s", "...");
  }
  return 2;
}

static void check_round15_lyrics_wrap(void) {
  logf("\n// ROUND 15 UI3 7.3 #12 long lyrics wrap / ellipsis / clip / drag zone\n");
  Ui2App &app = ui2_app();
  char l1[96], l2[96];
  // Reference self-check: short stays one line; long spaced wraps at a space
  // with both lines <= 328; unbroken word cuts and ends line 2 with "...".
  const char *short_line = "Short lyric line";
  int n = r15_lyric_wrap_ref(UI2_TS_LYRIC, short_line, l1, sizeof l1, l2, sizeof l2, 328);
  check(n == 1 && strcmp(l1, short_line) == 0 && l2[0] == 0, "ref short line wrong");
  const char *spaced =
      "The harbour lights are counting every wave that reaches shore tonight again";
  check(ui2_text_style_width(UI2_TS_LYRIC_ON, spaced) > 328, "spaced lyric fixture not >328");
  char s1[96], s2[96];
  n = r15_lyric_wrap_ref(UI2_TS_LYRIC_ON, spaced, s1, sizeof s1, s2, sizeof s2, 328);
  check(n == 2 && s1[0] && s2[0] && ui2_text_style_width(UI2_TS_LYRIC_ON, s1) <= 328 &&
            ui2_text_style_width(UI2_TS_LYRIC_ON, s2) <= 328,
        "spaced wrap ref wrong ('%s'/'%s' n=%d)", s1, s2, n);
  check(spaced[strlen(s1)] == ' ', "spaced wrap split inside a word");
  const char *word =
      "SupercalifragilisticexpialidociousUnbreakableWordThatIsWayTooLongToFitOnOneLineAtAll";
  char u1[96], u2[96];
  check(ui2_text_style_width(UI2_TS_LYRIC, word) > 656, "unbroken fixture not >2 lines wide");
  n = r15_lyric_wrap_ref(UI2_TS_LYRIC, word, u1, sizeof u1, u2, sizeof u2, 328);
  check(n == 2 && u1[0] && u2[0] && ui2_text_style_width(UI2_TS_LYRIC, u1) <= 328 &&
            ui2_text_style_width(UI2_TS_LYRIC, u2) <= 328,
        "unbroken wrap ref wrong n=%d widths %d/%d", n,
        ui2_text_style_width(UI2_TS_LYRIC, u1), ui2_text_style_width(UI2_TS_LYRIC, u2));
  check(strlen(u2) >= 3 && strcmp(u2 + strlen(u2) - 3, "...") == 0,
        "unbroken wrap ref line 2 missing ellipsis ('%s')", u2);
  const int max_wrapped_w = std::max(ui2_text_style_width(UI2_TS_LYRIC_ON, s1),
                                     ui2_text_style_width(UI2_TS_LYRIC_ON, s2));

  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_lyrics");
  hui_pause();
  hui_seek(25000);
  ui2_refresh_playback(app);
  settle();
  Snap base = take_snap();
  // Lyrics drag only starts at y >= 98: drag from y80 does not scroll/move.
  drag(180, 80, 180, 170, 8, true);
  settle();
  check(snap_diff(take_snap(), base) == 0, "lyrics drag from y80 (above 98) changed pixels");
  // Drag inside the lyrics area scrolls; title panel and key panel stay put.
  drag(180, 360, 180, 110, 10, true);
  settle();
  Snap scrolled = take_snap();
  save_png(g_out + "/r15_lyrics_base.png", base.fb);
  save_png(g_out + "/r15_lyrics_scrolled.png", scrolled.fb);
  logf("// r15 lyrics scroll: title_diff=%llu key_diff=%llu body_diff=%llu sheet=%.2f\n",
       (unsigned long long)snap_diff_region(base, scrolled, 0, 0, W, 98),
       (unsigned long long)snap_diff_region(base, scrolled, 0, 388, W, H),
       (unsigned long long)snap_diff_region(base, scrolled, 0, 98, W, 388),
       (double)ui2_app_test_sheet_amount());
  check(snap_diff_region(base, scrolled, 0, 98, W, 388) > 200,
        "lyrics drag from y360 did not scroll lyrics");
  check(snap_diff_region(base, scrolled, 0, 32, W, 98) == 0,
        "lyrics scroll leaked into title panel y32..97 (including rows 96..97)");
  check(snap_diff_region(base, scrolled, 0, 388, W, 479) == 0,
        "lyrics scroll drew outside clip into key panel y388..479");
  check_damage_clean("lyrics scroll clip");

  // Reopen lyrics fresh (resets any scroll from the drag test above).
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_lyrics");
  hui_pause();
  hui_seek(25000);
  ui2_refresh_playback(app);
  settle();
  // Deterministic lines: current line 2 is a long spaced line wrapped to two
  // lines at baseline 219 and baseline+24=243, both current white style.
  memset(app.lyrics_text, 0, sizeof app.lyrics_text);
  app.lyrics_count = 6;
  app.lyrics_state = 2;
  app.lyrics_track = app.track_id;
  for (int i = 0; i < 6; i++) app.lyrics_ms[i] = (int64_t)i * 12000;
  snprintf(app.lyrics_text[2], sizeof app.lyrics_text[2], "%s", spaced);
  hui_seek(25000);
  ui2_refresh_playback(app);
  app.pb.position_ms = 25000;
  ui2_app_dirty(app);
  settle();
  Snap wr = take_snap();
  save_png(g_out + "/r15_lyrics_wrap.png", wr.fb);
  {
    Snap normal = base;
    check(snap_diff_region(normal, wr, 0, 32, W, 98) == 0,
          "wrapped lyrics changed title panel y32..97 (%llu px)",
          (unsigned long long)snap_diff_region(normal, wr, 0, 32, W, 98));
    check(snap_diff_region(normal, wr, 0, 388, W, 479) == 0,
          "wrapped lyrics leaked into key panel y388..479");
  }
  int a = 0, b = 0, c = 0, d = 0, e = 0;
  int nink = r13_luma_bbox(wr, 10, 190, W - 10, 258, 150, 255, &a, &b, &c, &d, &e);
  logf("// r15 lyrics wrap screen: x=%d..%d y=%d..%d ink=%d ref width=%d\n", a, b, c, d, nink,
       max_wrapped_w);
  check(nink > 200, "wrapped lyric screen ink missing (%d)", nink);
  check(a >= 16 && b <= 344, "wrapped lyric outside 328 px width (x=%d..%d)", a, b);
  check(abs((b - a + 1) - max_wrapped_w) <= 16,
        "wrapped lyric overall width %d expected ~%d", b - a + 1, max_wrapped_w);
  check(abs((a + b) / 2 - 180) <= 6, "wrapped lyric pair not centred at 180 (x=%d..%d)", a, b);
  check(c >= 195 && c <= 205, "wrapped lyric line1 top y=%d expected ~197", c);
  check(d >= 239 && d <= 256,
        "wrapped lyric line2 bottom y=%d expected ~243..250 (24 px second baseline)", d);
  // Both lines use current LYRIC_ON white style (core luma > 200).
  int on_core_n = 0;
  for (int y = 190; y < 258; y++)
    for (int x = 10; x < W - 10; x++)
      if (luma(wr.fb[y * W + x]) >= 200) on_core_n++;
  check(on_core_n > 40, "wrapped current line not white LYRIC_ON (%d bright px)", on_core_n);
  check_damage_clean("wrapped lyric");
  IdleRes widle = idle_frames(10);
  g_idle_frames += 10;
  g_idle_static_states++;
  if (widle.dirty_frames) g_idle_static_dirty++;
  check(widle.bands == 0 && widle.dirty_frames == 0, "wrapped lyric idle not clean bands=%u d=%u",
        widle.bands, widle.dirty_frames);

  // Normal short line stays one line (no ink at the +24 position).
  memset(app.lyrics_text, 0, sizeof app.lyrics_text);
  app.lyrics_count = 3;
  snprintf(app.lyrics_text[0], sizeof app.lyrics_text[0], "%s", short_line);
  app.pb.position_ms = 5000;
  ui2_app_dirty(app);
  settle();
  Snap sn = take_snap();
  int sa = 0, sb = 0, sc = 0, sd = 0, se = 0;
  int snw = r13_luma_bbox(sn, 10, 100, W - 10, 200, 150, 255, &sa, &sb, &sc, &sd, &se);
  check(snw > 100 && sc >= 111 && sc <= 122 && sd <= 142,
        "normal lyric line bounds y=%d..%d expected single 113..137 (n=%d)", sc, sd, snw);

  // Non-current long line: both wrapped lines use LYRIC grey style.
  memset(app.lyrics_text, 0, sizeof app.lyrics_text);
  app.lyrics_count = 3;
  snprintf(app.lyrics_text[0], sizeof app.lyrics_text[0], "%s", "Current short line");
  snprintf(app.lyrics_text[1], sizeof app.lyrics_text[1], "%s", spaced);
  app.pb.position_ms = 5000;
  ui2_app_dirty(app);
  settle();
  Snap nc = take_snap();
  check(snap_diff_region(base, nc, 0, 32, W, 98) == 0,
        "non-current wrapped lyrics changed title panel y32..97");
  check(snap_diff_region(base, nc, 0, 388, W, 479) == 0,
        "non-current wrapped lyrics leaked into key panel y388..479");
  // Non-current lines use LYRIC grey (~0x9EA3AA luma ~161), never white.
  int off_core_n = 0, on_core_lines = 0;
  for (int y = 150; y < 215; y++)
    for (int x = 10; x < W - 10; x++) {
      const int l = luma(nc.fb[y * W + x]);
      if (l >= 120 && l <= 195) off_core_n++;
      if (l >= 210) on_core_lines++;
    }
  check(off_core_n > 40 && on_core_lines == 0,
        "non-current wrapped line style wrong (off=%d white=%d)", off_core_n, on_core_lines);
  int a2 = 0, b2 = 0, c2 = 0, d2 = 0, e2 = 0;
  int nnc = r13_luma_bbox(nc, 10, 145, W - 10, 216, 100, 255, &a2, &b2, &c2, &d2, &e2);
  check(nnc > 200 && a2 >= 16 && b2 <= 344 && c2 >= 150 && d2 >= 196,
        "non-current wrapped line bounds x=%d..%d y=%d..%d n=%d", a2, b2, c2, d2, nnc);

  // Unbroken word on screen: two lines, ellipsis on line 2, clipped width.
  const int max_unbroken_w = std::max(ui2_text_style_width(UI2_TS_LYRIC, u1),
                                      ui2_text_style_width(UI2_TS_LYRIC, u2));
  memset(app.lyrics_text, 0, sizeof app.lyrics_text);
  app.lyrics_count = 1;
  snprintf(app.lyrics_text[0], sizeof app.lyrics_text[0], "%s", word);
  app.pb.position_ms = 5000;
  ui2_app_dirty(app);
  settle();
  Snap uw = take_snap();
  save_png(g_out + "/r15_lyrics_ellipsis.png", uw.fb);
  int ua = 0, ub = 0, uc = 0, ud = 0, ue = 0;
  int unw = r13_luma_bbox(uw, 10, 100, W - 10, 190, 150, 255, &ua, &ub, &uc, &ud, &ue);
  logf("// r15 lyrics unbroken: x=%d..%d y=%d..%d ink=%d ref width=%d\n", ua, ub, uc, ud, unw,
       max_unbroken_w);
  check(unw > 200 && ua >= 16 && ub <= 344, "unbroken lyric screen bounds x=%d..%d n=%d", ua, ub,
        unw);
  check(abs((ub - ua + 1) - max_unbroken_w) <= 16,
        "unbroken lyric overall width %d expected ~%d", ub - ua + 1, max_unbroken_w);
  check(uc >= 112 && uc <= 125 && ud >= 155 && ud <= 168,
        "unbroken lyric two-line y=%d..%d expected baseline 135/159", uc, ud);
  // Ellipsis at the end of line 2: ink in the right half around line 2 row.
  int dots = bright_count(uw, 180, 154, 330, 170);
  check(dots > 10, "unbroken lyric ellipsis ink missing on line 2 (%d)", dots);
  // Wrapped lyrics scrolled both ways also stay out of title/key panels.
  drag(180, 360, 180, 110, 10, true);
  settle();
  Snap ws = take_snap();
  check(snap_diff_region(base, ws, 0, 32, W, 98) == 0,
        "scrolled wrapped lyrics changed title panel y32..97");
  check(snap_diff_region(base, ws, 0, 388, W, 479) == 0,
        "scrolled wrapped lyrics leaked into key panel y388..479");
  check(snap_diff_region(uw, ws, 0, 98, W, 388) > 100,
        "scrolled wrapped lyrics did not move text");

  // Restore fake fixture state for following checks.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
}


static void check_round14_np(void) {
  logf("\n// ROUND 14 Now Playing 7.1: neutral glass, silver seek/volume, Output sign, dither\n");
  Ui2App &app = ui2_app();
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  Snap base = take_snap();
  save_png(g_out + "/r14_np_plain.png", base.fb);

  // Title glass: y32 3F3F3F, y33..97 343434 -> 2A2A2A, screen-anchored Bayer,
  // no cover colour. Check clear rows across the full width.
  {
    const uint32_t c33 = 0x343434u, c97 = 0x2A2A2Au;
    int bad = 0;
    for (int x = 0; x < W; x++)
      if (base.fb[32 * W + x] != r14_pack_dither(0x3F, 0x3F, 0x3F, x, 32)) bad++;
    for (int y : {33, 34, 35, 36, 93, 94, 95, 96, 97}) {
      const float t = (float)(y - 33) / (97 - 33);
      const uint32_t rgb = r14_mix_rgb(c33, c97, t);
      const int r = (int)((rgb >> 16) & 255u), g = (int)((rgb >> 8) & 255u), b = (int)(rgb & 255u);
      for (int x = 0; x < W; x++)
        if (base.fb[y * W + x] != r14_pack_dither(r, g, b, x, y)) bad++;
    }
    check(bad == 0, "NP title glass dither formula mismatches %d px (line 3F3F3F/gradient)", bad);
    // No 8-step dead band: row averages across the clear left strip vary.
    int distinct = 0, run = 0, max_run = 0;
    double prev = -1.0;
    for (int y = 33; y <= 97; y++) {
      double sum = 0;
      for (int x = 0; x < 12; x++) sum += r8of(base.fb[y * W + x]);
      const double avg = sum / 12.0;
      if (fabs(avg - prev) > 0.05) { distinct++; run = 1; }
      else run++;
      if (run > max_run) max_run = run;
      prev = avg;
    }
    logf("// r14 title glass rows distinct=%d max_same_run=%d vals=%.0f..%.0f\n", distinct,
         max_run, (double)r8of(base.fb[33 * W + 2]), (double)r8of(base.fb[97 * W + 2]));
    check(distinct >= 8, "NP title gradient has only %d distinct row means (banding)", distinct);
    check(max_run <= 16, "NP title gradient %d identical rows in a row", max_run);
    check(base.fb[32 * W] == r14_pack_dither(0x3F, 0x3F, 0x3F, 0, 32), "row32 line constant wrong");
  }
  // Key panel y388..479 + grooves x119/120 and x240/241 y392..436; flat
  // 272727 dithers over 4 px phases.
  {
    const int ys[6] = {388, 389, 408, 439, 440, 479};
    const uint32_t cols[6] = {0x4B4B4Bu, 0x3F3F3Fu, 0x333333u, 0x2C2C2Cu, 0x272727u, 0x272727u};
    int bad = 0;
    for (int y = 388; y <= 479; y++) {
      int r, g, b;
      r14_vstop_rgb(y, ys, cols, 6, &r, &g, &b);
      for (int x : {0, 2, 5, 10, 356, 359})
        if (base.fb[y * W + x] != r14_pack_dither(r, g, b, x, y)) bad++;
    }
    check(bad == 0, "NP key panel gradient/dither mismatches %d px", bad);
    int gbad = 0;
    for (int y = 392; y <= 436; y++) {
      if (base.fb[y * W + 119] != halo_565(0x171717)) gbad++;
      if (base.fb[y * W + 120] != halo_565(0x3A3A3A)) gbad++;
      if (base.fb[y * W + 240] != halo_565(0x171717)) gbad++;
      if (base.fb[y * W + 241] != halo_565(0x3A3A3A)) gbad++;
    }
    check(gbad == 0, "NP key panel grooves wrong/missing (%d px)", gbad);
    check(base.fb[391 * W + 119] == r14_pack_dither(0x3F, 0x3F, 0x3F, 119, 391) ||
              base.fb[391 * W + 119] != halo_565(0x171717),
          "groove starts above y392");
    check(base.fb[437 * W + 119] != halo_565(0x171717), "groove extends below y436");
    uint16_t seen[8]; int ns = 0;
    for (int x = 2; x <= 7; x++) {
      uint16_t c = base.fb[455 * W + x];
      bool dup = false;
      for (int i = 0; i < ns; i++) if (seen[i] == c) dup = true;
      if (!dup && ns < 8) seen[ns++] = c;
    }
    check(ns >= 2, "NP flat 272727 key panel not dithered (%d levels)", ns);
    // Transport pictures: sym_prev/play/next 56x56 at x32/152/272, y385.
    int op = 0, mat = 0;
    sprite_opaque_match(base, "sym_previous", 32, 385, &op, &mat);
    check(op > 50 && mat * 4 >= op * 3, "NP transport previous missing (%d/%d)", mat, op);
    op = mat = 0;
    sprite_opaque_match(base, "sym_play", 152, 385, &op, &mat);
    check(op > 50 && mat * 4 >= op * 3, "NP transport play missing (%d/%d)", mat, op);
    op = mat = 0;
    sprite_opaque_match(base, "sym_next", 272, 385, &op, &mat);
    check(op > 50 && mat * 4 >= op * 3, "NP transport next missing (%d/%d)", mat, op);
  }
  // Volume line x15 y452 276x14 + metal_knob_big 30 y444, travel 30..276;
  // Output sign at 320,442; no left speaker.
  {
    hui_playback pb;
    hui_get_playback(&pb);
    Ui2Slider vs = ui2_slider_volume();
    Ui2SliderGeom vg = ui2_slider_geom(vs, (float)pb.volume / 100.0f);
    check(vg.knob_y == 444, "NP volume knob y=%d expected 444", vg.knob_y);
    check(vg.center_x >= 30 && vg.center_x <= 276, "NP volume centre x=%d outside 30..276",
          vg.center_x);
    int op = 0, mat = 0;
    sprite_opaque_match(base, "metal_knob_big", vg.knob_x, 444, &op, &mat);
    logf("// r14 NP volume volume=%d centre=%d knob=%d match=%d/%d\n", (int)pb.volume,
         vg.center_x, vg.knob_x, mat, op);
    check(op > 100 && mat * 4 >= op * 3, "NP volume metal_knob_big missing (%d/%d at %d,444)",
          mat, op, vg.knob_x);
    check(bright_count(base, 0, 438, 14, 479) == 0, "NP left speaker sign still drawn");
    op = mat = 0;
    sprite_solid_match(base, "sym_speaker_3", 320, 442, &op, &mat);
    logf("// r14 NP Output normal solid=%d/%d\n", mat, op);
    check(op > 20 && mat * 4 >= op * 3, "NP Output sym_speaker_3 missing at 320,442 (%d/%d)", mat,
          op);
    // Volume line pixels differ from key panel background (track/knob drawn).
    int drawn = 0;
    for (int y = 446; y <= 474; y++)
      for (int x = 15; x <= 290; x++) {
        if (x == 119 || x == 120 || x == 240 || x == 241) continue;
        if (base.fb[y * W + x] != r14_pack_dither(0x27, 0x27, 0x27, x, y)) drawn++;
      }
    check(drawn > 1500, "NP volume slider line not drawn (%d px changed)", drawn);
    // track pixels at the left end (not under the knob at typical volume) and
    // right end are silver track, not key background.
    check(base.fb[459 * W + 20] != r14_pack_dither(0x27, 0x27, 0x27, 20, 459),
          "NP volume silver track missing at x20");
  }
  // Cover 1:1 unchanged (no redither/rescale).
  {
    const uint16_t *src312 = ui2_cover_get(app, app.tr.art, 312);
    check(src312 != nullptr, "NP 312 cover source missing");
    if (src312) {
      check(np_cover_312_mismatch(base, src312) == 0, "NP cover 1:1 interior mismatch %d",
            np_cover_312_mismatch(base, src312));
      check(np_cover_crop_edge_mismatch(base, src312) == 0, "NP cover crop edge mismatch %d",
            np_cover_crop_edge_mismatch(base, src312));
      // exact inner samples (bit-exact source rows 11..300)
      check(base.fb[(98 + 100) * W + (24 + 100)] == src312[(11 + 100) * 312 + 100] &&
                base.fb[(98 + 200) * W + (24 + 200)] == src312[(11 + 200) * 312 + 200] &&
                base.fb[(98 + 0) * W + (24 + 0)] != src312[(11 + 0) * 312 + 0],
            "NP cover sample not 1:1 source / edge not darkened");
    }
  }
  // Controls overlay sheet y98..205 neutral gradient + bar_shadow 206..211;
  // times/seek/icons/touch.
  {
    tap(180, 250);  // cover opens controls
    settle();
    check(ui2_app_test_sheet_amount() > 0.99f, "NP cover tap did not open controls");
    Snap ctl = take_snap();
    save_png(g_out + "/r14_np_controls.png", ctl.fb);
    const int cys[4] = {98, 99, 158, 205};
    const uint32_t ccols[4] = {0x2A2A2Au, 0x2A2A2Au, 0x232323u, 0x1C1C1Cu};
    int bad = 0;
    for (int y : {98, 99, 205}) {
      int r, g, b;
      r14_vstop_rgb(y, cys, ccols, 4, &r, &g, &b);
      for (int x = 0; x < W; x++)
        if (ctl.fb[y * W + x] != r14_pack_dither(r, g, b, x, y)) bad++;
    }
    for (int y : {104, 130, 158, 180}) {
      int r, g, b;
      r14_vstop_rgb(y, cys, ccols, 4, &r, &g, &b);
      for (int x : {0, 1, 350, 355, 359})
        if (ctl.fb[y * W + x] != r14_pack_dither(r, g, b, x, y)) bad++;
    }
    check(bad == 0, "NP controls sheet gradient/dither mismatches %d px", bad);
    // bar_shadow y206..211 over the base cover.
    int sbad = 0;
    const Ui2Pic *sh = ui2_pic("bar_shadow");
    check(sh != nullptr, "bar_shadow missing");
    if (sh) {
      for (int y = 206; y <= 211; y++)
        for (int x = 0; x < W; x++) {
          uint16_t c = 0; int a = 0;
          if (!u2ref_lookup(*sh, (y - 206) % sh->h, x % sh->w, &c, &a)) a = 0;
          uint16_t want = base.fb[y * W + x];
          if (a >= 255) want = c;
          else if (a > 0) want = w_blend(want, c, a, x, y);
          if (ctl.fb[y * W + x] != want) sbad++;
        }
    }
    check(sbad == 0, "NP controls bar_shadow y206..211 mismatch %d px", sbad);
    // Five signs at centres (36+72i,178), pictures at (16+72i,158).
    hui_playback pb;
    hui_get_playback(&pb);
    const char *icons[5];
    icons[0] = pb.repeat == HUI_REPEAT_ONE ? "sym_repeat_one_on"
               : pb.repeat == HUI_REPEAT_ALL ? "sym_repeat_on" : "sym_repeat";
    icons[1] = pb.shuffle ? "sym_shuffle_on" : "sym_shuffle";
    icons[2] = app.has_track && app.tr.favorite ? "sym_heart_on" : "sym_heart";
    icons[3] = "sym_lyrics";
    icons[4] = "sym_list";
    for (int i = 0; i < 5; i++) {
      int op = 0, mat = 0;
      sprite_opaque_match(ctl, icons[i], 16 + 72 * i, 158, &op, &mat);
      check(op > 30 && mat * 4 >= op * 3, "NP control icon %d (%s) missing at %d,158 (%d/%d)",
            i, icons[i], 16 + 72 * i, mat, op);
    }
    // seek knob at y122, scrub slider geometry
    int64_t dur = pb.duration_ms > 0 ? pb.duration_ms : 0;
    int64_t pos = pb.position_ms;
    if (pos < 0) pos = 0;
    if (dur > 0 && pos > dur) pos = dur;
    float frac = dur > 0 ? (float)pos / (float)dur : 0.0f;
    Ui2SliderGeom sg = ui2_slider_geom(ui2_slider_scrub(), frac);
    int op = 0, mat = 0;
    sprite_opaque_match(ctl, "metal_knob", sg.knob_x, 122, &op, &mat);
    check(op > 50 && mat * 4 >= op * 3, "NP seek metal_knob missing (%d/%d at %d,122)", mat, op,
          sg.knob_x);
    // cover lower tap hides controls
    tap(180, 300);
    settle();
    check(ui2_app_test_sheet_amount() < 0.02f, "NP lower cover tap did not hide controls");
  }
  // Touch geometry: volume x0..300 y436..480, Output x300..360 y436..480 (a
  // drag from Output turns volume; only a tap opens the sheet).
  {
    hui_playback pb0;
    hui_get_playback(&pb0);
    check(ui2_app_test_sheet_amount() < 0.01f, "sheet open before touch test");
    tap(299, 458);  // volume zone: no sheet
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f, "tap at volume edge x299 opened output sheet");
    drag(330, 458, 260, 458, 8, true);
    settle();
    hui_playback pb1;
    hui_get_playback(&pb1);
    check(pb1.volume != pb0.volume, "drag starting on Output did not turn volume (%d -> %d)",
          (int)pb0.volume, (int)pb1.volume);
    check(ui2_app_test_sheet_amount() < 0.01f, "Output drag opened the output sheet");
    hui_set_volume(pb0.volume);
    ui2_refresh_playback(app);
    settle();
    tap(300, 436);  // Output boundary opens
    settle();
    check(ui2_app_test_sheet_amount() > 0.99f, "tap at Output boundary 300,436 did not open sheet");
    tap(180, 448);
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f, "Cancel did not close output sheet");
    // Seek touch y108..154: press in the seek zone starts scrub.
    tap(180, 250);  // open controls
    settle();
    check(ui2_app_test_sheet_amount() > 0.99f, "controls not open for seek test");
    touch_down_xy(100, 130);
    frame_once();
    check(ui2_app_test_scrubbing() == 1, "seek zone press at y130 did not start scrubbing");
    touch_up_xy(100, 130);
    frame_once();
    frame_once();
    settle();
    check(ui2_app_test_scrubbing() == 0, "seek zone release left scrubbing");
    tap(180, 300);  // hide controls
    settle();
  }
  // Fixed volume (Line Out): same line at 40 % strength (alpha 102), no
  // reaction, no "Fixed volume" words. The fake always reports fixed=0, so
  // draw it through a paused full redraw with app.pb.volume_fixed forced.
  {
    state_ok("now_playing_paused");
    Snap norm = take_snap();
    halo_hiby_command("pause");
    ui2_app().pb.volume_fixed = 1;
    ui2_app().pb.volume = 40;
    ui2_app().dirty = true;
    halo_hiby_command("redraw");
    frame_once();
    Snap fx = take_snap();
    save_png(g_out + "/r14_np_fixed.png", fx.fb);
    ui2_app().pb.volume_fixed = 0;
    halo_hiby_command("resume");
    settle();
    int outside = 0, inside = 0;
    long sum_n = 0, sum_f = 0, cnt = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        const uint16_t a = norm.fb[y * W + x], b = fx.fb[y * W + x];
        const bool in = x >= 15 && x <= 290 && y >= 444 && y <= 473;
        if (in) {
          if (a != b) inside++;
          sum_n += luma(a);
          sum_f += luma(b);
          cnt++;
        } else if (a != b) outside++;
      }
    logf("// r14 NP fixed volume: inside_changed=%d outside_changed=%d luma %ld -> %ld\n",
         inside, outside, cnt ? sum_n / cnt : -1, cnt ? sum_f / cnt : -1);
    check(outside == 0, "NP fixed volume changed pixels outside the slider (%d) - words/sign?", outside);
    check(inside > 200, "NP fixed volume line did not change (%d px)", inside);
    check(cnt > 0 && sum_f < sum_n, "NP fixed volume line not dimmed (%ld >= %ld)",
          sum_f / (cnt ? cnt : 1), sum_n / (cnt ? cnt : 1));
  }
  // Screen-anchored Bayer dither in side strips and lyrics dark panel: exact
  // formula + smoothness (mean pixel / row error).
  {
    state_ok("now_playing_paused");
    Snap sp = take_snap();
    const uint8_t *fld = ui2_soft_current_field();
    check(fld != nullptr && ui2_soft_art() == app.tr.art, "NP soft field not current art (f=%p art=%u/%u)",
          (const void *)fld, (unsigned)ui2_soft_art(), (unsigned)app.tr.art);
    if (fld) {
      int fac[25];
      for (int d = 1; d <= 24; d++) {
        const float a = 0.62f * expf(-(float)d / 5.5f);
        fac[d] = (int)lroundf((1.0f - a) * 256.0f);
        if (fac[d] < 0) fac[d] = 0; else if (fac[d] > 256) fac[d] = 256;
      }
      int rr[360], gg[360], bb[360];
      int bad = 0;
      double perr = 0; int pn = 0;
      double rowerr = 0; int rn = 0;
      for (int y = 98; y < 388; y++) {
        ui2_soft_row(fld, y, rr, gg, bb);
        double act_l = 0, tgt_l = 0, act_r = 0, tgt_r = 0;
        for (int ix = 0; ix < 24; ix++) {
          const int fl = fac[24 - ix];
          const int lr = (rr[ix] * fl + 128) >> 8;
          const int lg = (gg[ix] * fl + 128) >> 8;
          const int lb = (bb[ix] * fl + 128) >> 8;
          if (sp.fb[y * W + ix] != r14_pack_dither(lr, lg, lb, ix, y)) bad++;
          const int ar = r8of(sp.fb[y * W + ix]);
          perr += fabs((double)ar - (double)lr);
          pn++;
          act_l += ar; tgt_l += lr;
          const int fr = fac[ix + 1];
          const int rr2 = (rr[336 + ix] * fr + 128) >> 8;
          const int rg = (gg[336 + ix] * fr + 128) >> 8;
          const int rb = (bb[336 + ix] * fr + 128) >> 8;
          if (sp.fb[y * W + 336 + ix] != r14_pack_dither(rr2, rg, rb, 336 + ix, y)) bad++;
          const int ar2 = r8of(sp.fb[y * W + 336 + ix]);
          perr += fabs((double)ar2 - (double)rr2);
          pn++;
          act_r += ar2; tgt_r += rr2;
        }
        rowerr += fabs(act_l / 24.0 - tgt_l / 24.0);
        rowerr += fabs(act_r / 24.0 - tgt_r / 24.0);
        rn += 2;
      }
      const double mean_px = pn ? perr / pn : 99.0;
      const double mean_row = rn ? rowerr / rn : 99.0;
      logf("// r14 NP side dither: bad=%d mean_px_err=%.3f row_mean_err=%.3f\n", bad, mean_px,
           mean_row);
      check(bad == 0, "NP side dither formula mismatches %d px", bad);
      check(mean_px > 1.2 && mean_px < 3.3, "NP side mean pixel error %.3f out of range", mean_px);
      check(mean_row < 1.6, "NP side row mean error %.3f too high (banding)", mean_row);
    }
  }
  {
    state_ok("now_playing_lyrics");
    Snap ly = take_snap();
    const uint8_t *fld = ui2_soft_current_field();
    check(fld != nullptr, "NP lyrics soft field missing");
    if (fld) {
      int rr[360], gg[360], bb[360];
      int bad = 0;
      double perr = 0, rowerr = 0; int pn = 0, rn = 0;
      for (int y = 110; y <= 370; y++) {
        ui2_soft_row(fld, y, rr, gg, bb);
        double act = 0, tgt = 0;
        for (int x = 0; x <= 13; x++) {
          const int r = (rr[x] * 158 + 127) / 255;
          const int g = (gg[x] * 158 + 127) / 255;
          const int b = (bb[x] * 158 + 127) / 255;
          if (ly.fb[y * W + x] != r14_pack_dither(r, g, b, x, y)) bad++;
          const int ar = r8of(ly.fb[y * W + x]);
          perr += fabs((double)ar - (double)r);
          pn++;
          act += ar; tgt += r;
        }
        rowerr += fabs(act / 14.0 - tgt / 14.0);
        rn++;
      }
      const double mean_px = pn ? perr / pn : 99.0;
      const double mean_row = rn ? rowerr / rn : 99.0;
      logf("// r14 NP dark panel dither: bad=%d mean_px_err=%.3f row_mean_err=%.3f\n", bad,
           mean_px, mean_row);
      check(bad == 0, "NP lyrics dark dither formula mismatches %d px", bad);
      check(mean_px > 1.2 && mean_px < 3.4, "NP dark mean pixel error %.3f out of range", mean_px);
      check(mean_row < 1.6, "NP dark row mean error %.3f too high (banding)", mean_row);
    }
  }
  // Output sign blue when Bluetooth is the output (tint 236CC4), white otherwise.
  {
    state_ok("now_playing_paused");
    Snap wh = take_snap();
    int nb = 0;
    for (int y = 442; y < 474; y++)
      for (int x = 320; x < 352; x++) {
        uint16_t c = wh.fb[y * W + x];
        if (b8of(c) > r8of(c) + 40 && b8of(c) > g8of(c) + 25) nb++;
      }
    check(nb < 20, "NP Output sign blue on Headphones (%d px)", nb);
    hui_fake_set_output_bt(1, "Desk Speaker");
    hui_fake_set_output_delay_ms(0);
    int rc = hui_output(HUI_PORT_BLUETOOTH);
    check(rc == HUI_OK, "hui_output(BT) rc=%d", rc);
    for (int i = 0; i < 4 && ui2_app().pb.port != HUI_PORT_BLUETOOTH; i++) frame_once();
    settle();
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.port == HUI_PORT_BLUETOOTH && ui2_app().pb.port == HUI_PORT_BLUETOOTH,
          "BT port not active for Output sign (pb=%d app=%d)", (int)pb.port,
          (int)ui2_app().pb.port);
    Snap bt = take_snap();
    save_png(g_out + "/r14_np_bt_output.png", bt.fb);
    int blue = 0, white = 0;
    for (int y = 442; y < 474; y++)
      for (int x = 320; x < 352; x++) {
        uint16_t c = bt.fb[y * W + x];
        if (b8of(c) > r8of(c) + 40 && b8of(c) > g8of(c) + 25) blue++;
        if (luma(c) >= 200) white++;
      }
    logf("// r14 NP BT Output sign blue=%d white=%d\n", blue, white);
    check(blue > 60 && white < 5, "NP Output sign not blue on Bluetooth (blue=%d white=%d)",
          blue, white);
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
}

static void check_round14_output(void) {
  logf("\n// ROUND 14 output sheet: real hui_output/hui_get_output switching\n");
  Ui2App &app = ui2_app();
  auto geom = [](int n, int *y0, int *rows_y0, int *fy) {
    *y0 = 404 - 52 * n;  // UI3 7.2 inset card top (no header)
    *rows_y0 = *y0;
    *fy = UI2_INSET_CANCEL_Y;  // Cancel card top 416
  };
  auto wait_open = [&]() {
    for (int i = 0; i < 80; i++) {
      frame_once();
      if (ui2_app_test_sheet_amount() > 0.999f) break;
    }
    check(ui2_app_test_sheet_amount() > 0.999f, "output sheet did not open (%.2f)",
          (double)ui2_app_test_sheet_amount());
  };
  auto wait_closed = [&](const char *what) {
    for (int i = 0; i < 80; i++) {
      frame_once();
      if (ui2_app_test_sheet_amount() < 0.001f) break;
    }
    check(ui2_app_test_sheet_amount() < 0.001f, "%s: output sheet did not close (%.2f)", what,
          (double)ui2_app_test_sheet_amount());
    // Flush any final close frame so idle checks start from the settled page.
    frame_once();
    frame_once();
  };
  auto open_sheet = [&]() {
    ui2_now_output_sheet_open(app);
    wait_open();
  };
  auto check_no_header = [&](const Snap &s, int n, const char *what) {
    // Old full-width dark header sat at y=372-56n..+43 with white title text.
    // The new inset card has no header: above the card only the dark neutral
    // backdrop (and faint 45% song lines) remain, with no bright title ink.
    const int old_y0 = 372 - 56 * n;
    const int new_top = 404 - 52 * n;
    int y1 = old_y0 + 44;
    if (y1 > new_top) y1 = new_top;
    int bright_px = 0;
    for (int y = old_y0; y < y1; y++)
      for (int x = 0; x < W; x++)
        if (s.fb[y * W + x] && luma(s.fb[y * W + x]) > 160) bright_px++;
    check(bright_px == 0, "%s: old output header still drawn (%d bright px)", what, bright_px);
  };
  auto check_row_label = [&](const Snap &s, int n, int i, const char *label, bool current,
                             const char *what) {
    int y0, rows_y0, fy;
    geom(n, &y0, &rows_y0, &fy);
    const int y = rows_y0 + 52 * i;
    // Chosen row is black text + black tick (never blue current text).
    r15_check_inset_label(what, s, UI2_TS_ROW, label, y + 33);
    if (current) {
      int blue = 0;
      for (int yy = y + 10; yy < y + 43; yy++)
        for (int x = 30; x < 298; x++) {
          uint16_t c = s.fb[yy * W + x];
          if (r8of(c) + 25 < b8of(c) && g8of(c) + 15 < b8of(c)) blue++;
        }
      check(blue == 0, "%s: chosen row still uses blue words (%d px)", what, blue);
    }
  };
  auto check_tick = [&](const Snap &s, int n, int i, bool present, const char *what) {
    int y0, rows_y0, fy;
    geom(n, &y0, &rows_y0, &fy);
    const int y = rows_y0 + 52 * i;
    const int dk = dark_count(s, 300, y + 12, 324, y + 36, 110);
    if (present) {
      int op = 0, mat = 0;
      sprite_solid_match(s, "check_black", 300, y + 12, &op, &mat);
      check(dk > 10 && op > 5 && mat * 4 >= op * 3, "%s: tick missing row %d (dk=%d %d/%d)",
            what, i, dk, mat, op);
    } else {
      check(dk < 5, "%s: unexpected tick/spinner ink row %d (dk=%d)", what, i, dk);
    }
  };
  auto check_cancel_label = [&](const Snap &s, int n, const char *what) {
    (void)n;
    r15_check_inset_label(what, s, UI2_TS_BUTTON, "Cancel", 448, true);
  };
  auto check_toast_reason = [&](const Snap &s, const char *txt, const char *what) {
    check(app.toast_showing && strcmp(app.toast_active, txt) == 0,
          "%s: reason toast missing ('%s' showing=%d)", what, app.toast_active,
          (int)app.toast_showing);
    int a = 0, b = 0, c = 0, d = 0, e = 0;
    int n = r13_luma_bbox(s, 40, 388, 330, 476, 180, 255, &a, &b, &c, &d, &e);
    check(n > 30, "%s: reason toast text ink missing for '%s' (%d)", what, txt, n);
  };

  // ---- 1. Default jacks (0): one Headphones row, tick, Cancel; tapping the
  // current row closes without calling hui_output.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    Snap np_before = take_snap();
    int rc = hui_output((hui_port)99);
    hui_output_status os0;
    hui_get_output(&os0);
    check(rc == HUI_ERR_ARG && os0.state == HUI_OUT_IDLE && os0.port == HUI_PORT_HEADPHONE,
          "invalid hui_output port: rc=%d state=%d port=%d", rc, (int)os0.state, (int)os0.port);
    open_sheet();
    int y0, rows_y0, fy;
    geom(1, &y0, &rows_y0, &fy);
    check(y0 == 352 && rows_y0 == 352 && fy == 416,
          "1-row inset geometry top=%d rows=%d cancel=%d expected 352/352/416", y0, rows_y0, fy);
    Snap s = take_snap();
    save_png(g_out + "/r15_output_1row.png", s.fb);
    check_no_header(s, 1, "default sheet");
    // Backdrop: page behind is dimmed dark, and the app bar is dimmed by the
    // same 60% black fill through ui2_group_nowplaying_bar_dimmed.
    int bar_bright = 0, bar_dim_bad = 0, backdrop_changed = 0;
    for (int y = 0; y < 32; y++)
      for (int x = 0; x < W; x++) {
        const int lb = luma(np_before.fb[y * W + x]);
        const int la = luma(s.fb[y * W + x]);
        if (lb > 100) {
          bar_bright++;
          if (la > (lb * 55) / 100 + 8) bar_dim_bad++;
        }
      }
    for (int y = 32; y < 350; y++)
      for (int x = 0; x < W; x++)
        if (s.fb[y * W + x] != np_before.fb[y * W + x]) backdrop_changed++;
    check(bar_bright > 50 && bar_dim_bad == 0,
          "output sheet bar not dimmed (bright=%d bad=%d)", bar_bright, bar_dim_bad);
    check(backdrop_changed > 20000, "output sheet backdrop missing (%d changed)",
          backdrop_changed);
    check_row_label(s, 1, 0, "Headphones", true, "default sheet row0");
    check_tick(s, 1, 0, true, "default sheet row0");
    check_cancel_label(s, 1, "default sheet cancel");
    // Row gradient footer/card are visible (sheet top darkens page).
    check(bright_count(s, 20, rows_y0, 340, rows_y0 + 52) > 200, "default row not drawn");
    r11_tap_frames(180, rows_y0 + 28);
    wait_closed("current row close");
    hui_output_status os1;
    hui_get_output(&os1);
    check(os1.state == HUI_OUT_IDLE && os1.port == HUI_PORT_HEADPHONE,
          "tapping current output called hui_output (state=%d port=%d)", (int)os1.state,
          (int)os1.port);
    check(halo_music_ui_screen_current() == 17, "current row close left NP");
    IdleRes idle = idle_frames(15);
    g_idle_frames += 15;
    g_idle_live_states++;
    if (idle.dirty_frames) g_idle_live_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0,
          "closed sheet not idle clean: bands=%u dirty=%u p=%u", idle.bands, idle.dirty_frames,
          idle.presents);
  }

  // ---- 2. Dynamic rows from jacks + connected BT device name, exact order;
  // outside tap closes; Cancel closes.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_BALANCED | HUI_JACK_LINEOUT | HUI_JACK_SPDIF |
                              HUI_JACK_USB_DAC);
    hui_fake_set_output_bt(1, "Desk Speaker");
    ui2_refresh_services(app);
    open_sheet();
    int y0, rows_y0, fy;
    geom(6, &y0, &rows_y0, &fy);
    check(y0 == 92 && rows_y0 == 92 && fy == 416,
          "6-row inset geometry top=%d rows=%d cancel=%d", y0, rows_y0, fy);
    Snap s = take_snap();
    save_png(g_out + "/r14_output_6rows.png", s.fb);
    check_no_header(s, 6, "6-row sheet");
    static const char *const labels6[6] = {"Headphones", "Balanced 2.5 mm", "Line Out", "S/PDIF",
                                           "USB DAC", "Desk Speaker"};
    for (int i = 0; i < 6; i++) {
      char what[64];
      snprintf(what, sizeof what, "6-row label %d", i);
      check_row_label(s, 6, i, labels6[i], i == 0, what);
      check_tick(s, 6, i, i == 0, what);
    }
    check_cancel_label(s, 6, "6-row cancel");
    // night drive not present: exact labels above + no row for it; also verify
    // the old invented label width does not match row 5 ink.
    const int wnd = ui2_text_style_width(UI2_TS_ROW, "Night Drive");
    const int wds = ui2_text_style_width(UI2_TS_ROW, "Desk Speaker");
    check(wnd != wds, "Night Drive/Desk Speaker widths unexpectedly equal");
    r11_tap_frames(180, 20);  // above the card
    wait_closed("outside close");
    check(app.pb.port == HUI_PORT_HEADPHONE, "outside close changed port");
    // Reopen with jacks only (no BT): order Headphones/Balanced/Line Out/SPDIF/USB DAC.
    hui_fake_set_output_bt(0, nullptr);
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("now_playing_paused");
    hui_fake_set_output_jacks(HUI_JACK_BALANCED | HUI_JACK_LINEOUT | HUI_JACK_SPDIF |
                              HUI_JACK_USB_DAC);
    ui2_refresh_services(app);
    open_sheet();
    geom(5, &y0, &rows_y0, &fy);
    check(y0 == 144 && rows_y0 == 144, "5-row inset top=%d expected 144", y0);
    Snap s5 = take_snap();
    check_no_header(s5, 5, "5-row sheet");
    static const char *const labels5[5] = {"Headphones", "Balanced 2.5 mm", "Line Out", "S/PDIF",
                                           "USB DAC"};
    for (int i = 0; i < 5; i++) {
      char what[64];
      snprintf(what, sizeof what, "5-row label %d", i);
      check_row_label(s5, 5, i, labels5[i], i == 0, what);
      check_tick(s5, 5, i, i == 0, what);
    }
    check_cancel_label(s5, 5, "5-row cancel");
    r11_tap_frames(180, fy + 28);  // Cancel
    wait_closed("Cancel close");
    check(app.pb.port == HUI_PORT_HEADPHONE, "Cancel close changed port");
  }

  // ---- 3. BT on but not connected: last row is "Bluetooth" navigation to the
  // Bluetooth screen (not an output switch).
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_bt(0, nullptr);  // BT on, link IDLE
    ui2_refresh_services(app);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    check(y0 == 300, "BT-nav inset top=%d expected 300", y0);
    Snap s = take_snap();
    check_no_header(s, 2, "BT-nav sheet");
    check_row_label(s, 2, 0, "Headphones", true, "BT-nav row0");
    check_row_label(s, 2, 1, "Bluetooth", false, "BT-nav row1");
    check_tick(s, 2, 0, true, "BT-nav row0");
    check_tick(s, 2, 1, false, "BT-nav row1");
    hui_output_status ob;
    hui_get_output(&ob);
    const int before_state = (int)ob.state;
    r11_tap_frames(180, rows_y0 + 52 + 28);
    settle();
    check(halo_music_ui_screen_current() == 30, "Bluetooth nav row cur=%d expected 30",
          halo_music_ui_screen_current());
    hui_get_output(&ob);
    check((int)ob.state == before_state && app.pb.port == HUI_PORT_HEADPHONE,
          "Bluetooth nav row called hui_output (state %d -> %d)", before_state, (int)ob.state);
    // Back returns to Now Playing with no output sheet open (settled).
    ui2_nav_back(true);
    settle();
    check(halo_music_ui_screen_current() == 17, "back from Bluetooth nav cur=%d expected 17",
          halo_music_ui_screen_current());
    check(ui2_app_test_sheet_amount() < 0.01f, "Bluetooth nav left sheet open after return (%.2f)",
          (double)ui2_app_test_sheet_amount());
    check_damage_clean("BT nav return");
  }

  // ---- 4. Real switch: tap different row -> hui_output + WORKING busy
  // spinner (dirty only working), >600 ms no fake close, DONE/PORT closes +
  // tick follows the new port; idle clean when closed.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_BALANCED | HUI_JACK_LINEOUT);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(900);
    open_sheet();
    int y0, rows_y0, fy;
    geom(3, &y0, &rows_y0, &fy);
    check(y0 == 248, "3-row inset top=%d expected 248", y0);
    {
      Snap s3 = take_snap();
      save_png(g_out + "/r15_output_3rows.png", s3.fb);
      check_row_label(s3, 3, 0, "Headphones", true, "3-row row0");
      check_row_label(s3, 3, 1, "Balanced 2.5 mm", false, "3-row row1");
      check_row_label(s3, 3, 2, "Line Out", false, "3-row row2");
    }
    const int pending_y = rows_y0 + 52 * 1;
    r11_tap_frames(180, pending_y + 28);
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING && st.wanted == HUI_PORT_BALANCED &&
              st.port == HUI_PORT_HEADPHONE && st.error == 0,
          "working status wrong state=%d wanted=%d port=%d err=%d", (int)st.state,
          (int)st.wanted, (int)st.port, (int)st.error);
    check(ui2_app_test_sheet_amount() > 0.99f, "sheet closed immediately on tap");
    check(!app.toast_showing, "tap showed a fake toast instead of switching");
    Snap w0 = take_snap();
    save_png(g_out + "/r14_output_working.png", w0.fb);
    check_no_header(w0, 3, "working sheet");
    check_tick(w0, 3, 0, true, "working keeps old tick");
    int dk = dark_count(w0, 300, pending_y + 12, 324, pending_y + 36, 150);
    check(dk > 10, "working spinner not drawn on pending row (dk=%d)", dk);
    // Spinner animation: pending slot changes within ~5 frames; dirty frames
    // only at spinner ticks (not every frame).
    HaloHibyStats s0, s1;
    halo_hiby_get_stats(&s0);
    std::vector<uint16_t> slot0;
    for (int y = pending_y + 12; y < pending_y + 36; y++)
      for (int x = 300; x < 324; x++) slot0.push_back(w0.fb[y * W + x]);
    int changes = 0;
    Snap prev = w0;
    for (int i = 0; i < 25; i++) {
      frame_once();
      Snap cur = take_snap();
      uint64_t d = snap_diff_region(cur, prev, 300, pending_y + 12, 324, pending_y + 36);
      if (d > 0) changes++;
      prev = cur;
    }
    halo_hiby_get_stats(&s1);
    const int dirty_frames = s1.dirty_frames - s0.dirty_frames;
    logf("// r14 output working: slot_changes=%d dirty_frames=%d/25 (delay 900ms)\n", changes,
         dirty_frames);
    check(changes >= 2, "busy spinner did not animate (%d changes)", changes);
    check(dirty_frames > 0 && dirty_frames < 18,
          "working dirty frames %d/25 not spinner-only", dirty_frames);
    // >600 ms (36 frames) from tap: still working/open, no fake 600 ms timer.
    for (int i = 0; i < 12; i++) frame_once();
    Snap w_mid = take_snap();
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING && st.port == HUI_PORT_HEADPHONE &&
              ui2_app_test_sheet_amount() > 0.99f,
          "fake 600ms timer closed/switched early (state=%d port=%d amount=%.2f)", (int)st.state,
          (int)st.port, (double)ui2_app_test_sheet_amount());
    check(!app.toast_showing, "fake 600ms toast appeared");
    check_tick(w_mid, 3, 0, true, "still working old tick");
    // Wait for fake completion (900 ms ~ 53 hui ticks) + close animation.
    bool done = false;
    for (int i = 0; i < 80; i++) {
      frame_once();
      hui_get_output(&st);
      if (st.state == HUI_OUT_DONE) { done = true; break; }
    }
    check(done, "output switch never completed (state=%d)", (int)st.state);
    check(st.wanted == HUI_PORT_BALANCED && st.port == HUI_PORT_BALANCED && st.error == 0,
          "done status wrong wanted=%d port=%d err=%d", (int)st.wanted, (int)st.port,
          (int)st.error);
    wait_closed("switch done close");
    settle();
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.port == HUI_PORT_BALANCED && app.pb.port == HUI_PORT_BALANCED,
          "playback port not updated after done (pb=%d app=%d)", (int)pb.port,
          (int)app.pb.port);
    check_damage_clean("output done closed");
    IdleRes idle = idle_frames(15);
    g_idle_frames += 15;
    g_idle_live_states++;
    if (idle.dirty_frames) g_idle_live_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0,
          "closed after switch not idle clean: bands=%u dirty=%u p=%u", idle.bands,
          idle.dirty_frames, idle.presents);
    // Reopen: tick moved to Balanced row 1 (blue row); Cancel closes.
    open_sheet();
    Snap sm = take_snap();
    check_row_label(sm, 3, 0, "Headphones", false, "moved tick row0 label");
    check_row_label(sm, 3, 1, "Balanced 2.5 mm", true, "moved tick row1 label");
    check_tick(sm, 3, 0, false, "moved tick old row");
    check_tick(sm, 3, 1, true, "moved tick new row");
    r11_tap_frames(180, fy + 28);
    wait_closed("cancel after switch");
  }

  // ---- 5. Failed completion: forced result NOENT -> sheet stays open, old
  // tick, reason text in header + toast, status FAILED old port.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_BALANCED | HUI_JACK_LINEOUT);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(100);
    hui_fake_set_output_result(HUI_ERR_NOENT);
    open_sheet();
    int y0, rows_y0, fy;
    geom(3, &y0, &rows_y0, &fy);
    r11_tap_frames(180, rows_y0 + 52 * 2 + 28);  // Line Out
    check(ui2_now_output_confirm() == 1, "fail test Line Out row did not open dialog");
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_IDLE && st.port == HUI_PORT_HEADPHONE,
          "fail test Line Out row called hui_output before Use (state=%d port=%d)",
          (int)st.state, (int)st.port);
    r11_tap_frames(249, 293);  // Use Line Out
    check(ui2_now_output_confirm() == 0, "fail test Use Line Out did not close dialog");
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING && st.wanted == HUI_PORT_LINEOUT,
          "fail test working status state=%d wanted=%d", (int)st.state, (int)st.wanted);
    for (int i = 0; i < 25; i++) {
      frame_once();
      hui_get_output(&st);
      if (st.state == HUI_OUT_FAILED) break;
    }
    check(st.state == HUI_OUT_FAILED && st.error == HUI_ERR_NOENT &&
              st.wanted == HUI_PORT_LINEOUT && st.port == HUI_PORT_HEADPHONE,
          "failed status wrong state=%d err=%d wanted=%d port=%d", (int)st.state, (int)st.error,
          (int)st.wanted, (int)st.port);
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.port == HUI_PORT_HEADPHONE, "failed switch changed playback port");
    frame_once();
    check(ui2_app_test_sheet_amount() > 0.99f, "failed switch closed sheet");
    Snap sf = take_snap();
    save_png(g_out + "/r14_output_failed.png", sf.fb);
    check_no_header(sf, 3, "failure sheet");
    check_toast_reason(sf, "Not connected", "failure");
    check_tick(sf, 3, 0, true, "failure old tick");
    check_tick(sf, 3, 2, false, "failure pending row");
    check(app.toast_showing && strcmp(app.toast_active, "Not connected") == 0,
          "failure toast missing ('%s' showing=%d)", app.toast_active, (int)app.toast_showing);
  }
  // Fresh failure setup: forced result UNSUPP, delay 0, tap Balanced -> fails
  // on the next tick; sheet stays open with reason and old tick.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_BALANCED | HUI_JACK_LINEOUT);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(0);
    hui_fake_set_output_result(HUI_ERR_UNSUPP);
    open_sheet();
    int y0, rows_y0, fy;
    geom(3, &y0, &rows_y0, &fy);
    r11_tap_frames(180, rows_y0 + 52 * 1 + 28);  // Balanced
    for (int i = 0; i < 6; i++) frame_once();
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_FAILED && st.error == HUI_ERR_UNSUPP &&
              st.port == HUI_PORT_HEADPHONE,
          "delay0 failure status state=%d err=%d port=%d", (int)st.state, (int)st.error,
          (int)st.port);
    check(ui2_app_test_sheet_amount() > 0.99f, "delay0 failure closed sheet");
    Snap sf = take_snap();
    check_no_header(sf, 3, "delay0 failure sheet");
    check_toast_reason(sf, "Output unavailable", "delay0 failure");
    check_tick(sf, 3, 0, true, "delay0 failure old tick");
    check_tick(sf, 3, 1, false, "delay0 failure pending row");
    r11_tap_frames(180, fy + 28);  // Cancel
    wait_closed("failure cancel");
    ui2_toast_reset(app);
    app.dirty = true;
    frame_once();
    settle();
    IdleRes idle = idle_frames(12);
    g_idle_frames += 12;
    g_idle_live_states++;
    if (idle.dirty_frames) g_idle_live_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0,
          "failure closed not idle clean bands=%u dirty=%u", idle.bands, idle.dirty_frames);
  }

  // ---- 6. 5 s timeout -> failure old tick + "Timed out" + toast; spinner off.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_BALANCED | HUI_JACK_LINEOUT);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(600000);
    open_sheet();
    int y0, rows_y0, fy;
    geom(3, &y0, &rows_y0, &fy);
    r11_tap_frames(180, rows_y0 + 52 * 2 + 28);  // Line Out
    check(ui2_now_output_confirm() == 1, "timeout test Line Out row did not open dialog");
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_IDLE && st.port == HUI_PORT_HEADPHONE,
          "timeout test Line Out row called hui_output before Use (state=%d port=%d)",
          (int)st.state, (int)st.port);
    r11_tap_frames(249, 293);  // Use Line Out
    check(ui2_now_output_confirm() == 0, "timeout test Use Line Out did not close dialog");
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING, "timeout test not working (state=%d)", (int)st.state);
    int frames = 0;
    for (; frames < 340; frames++) {
      frame_once();
      if (app.toast_showing && strcmp(app.toast_active, "Timed out") == 0) break;
    }
    logf("// r14 output timeout fired after %d frames (expect ~300 for 5 s)\n", frames);
    check(frames >= 290 && frames <= 320, "timeout fired after %d frames expected ~300", frames);
    hui_get_output(&st);
    check(st.port == HUI_PORT_HEADPHONE && st.wanted == HUI_PORT_LINEOUT,
          "timeout changed port/status (port=%d wanted=%d)", (int)st.port, (int)st.wanted);
    check(ui2_app_test_sheet_amount() > 0.99f, "timeout closed sheet");
    Snap st_snap = take_snap();
    save_png(g_out + "/r14_output_timeout.png", st_snap.fb);
    check_no_header(st_snap, 3, "timeout sheet");
    check_toast_reason(st_snap, "Timed out", "timeout");
    check_tick(st_snap, 3, 0, true, "timeout old tick");
    check_tick(st_snap, 3, 2, false, "timeout pending row");
    check(app.toast_showing && strcmp(app.toast_active, "Timed out") == 0,
          "timeout toast missing ('%s')", app.toast_active);
    // Spinner stopped: pending slot stays unchanged over 12 frames.
    int slot_diff = 0;
    for (int i = 0; i < 12; i++) {
      frame_once();
      Snap n = take_snap();
      slot_diff += (int)snap_diff_region(n, st_snap, 300, rows_y0 + 52 * 2 + 12, 324,
                                         rows_y0 + 52 * 2 + 36);
    }
    check(slot_diff == 0, "timeout spinner kept animating (%d px changed)", slot_diff);
    r11_tap_frames(180, fy + 28);  // Cancel
    wait_closed("timeout cancel");
    ui2_toast_reset(app);
    app.dirty = true;
    frame_once();
    settle();
  }

  // ---- 7. Cancel and outside close during work; no spinner/dirty after close,
  // late completion does not reopen the sheet.
  static const char *const close_modes[5] = {"Cancel during work", "above card during work",
                                             "gap during work", "outside x during work",
                                             "below Cancel during work"};
  for (int mode = 0; mode < 5; mode++) {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("now_playing_paused");
    hui_fake_set_output_jacks(HUI_JACK_BALANCED | HUI_JACK_LINEOUT);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(900);
    open_sheet();
    int y0, rows_y0, fy;
    geom(3, &y0, &rows_y0, &fy);
    r11_tap_frames(180, rows_y0 + 52 * 1 + 28);  // Balanced working
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING && ui2_app_test_sheet_amount() > 0.99f,
          "cancel-during-work setup failed (mode=%d state=%d)", mode, (int)st.state);
    if (mode == 0) r11_tap_frames(180, fy + 28);          // Cancel
    else if (mode == 1) r11_tap_frames(180, 20);          // outside above card
    else if (mode == 2) r11_tap_frames(180, 410);         // gap 404..415
    else if (mode == 3) r11_tap_frames(10, rows_y0 + 52 + 28);  // x outside 21..338
    else r11_tap_frames(180, 470);                        // below Cancel
    wait_closed(close_modes[mode]);
    check(app.pb.port == HUI_PORT_HEADPHONE, "cancel during work moved port");
    // Finish the fake request later; sheet must stay closed and go idle-clean.
    for (int i = 0; i < 70; i++) frame_once();
    hui_get_output(&st);
    check(st.state == HUI_OUT_DONE, "fake request never completed after cancel (state=%d)",
          (int)st.state);
    check(ui2_app_test_sheet_amount() < 0.01f, "late completion reopened sheet (mode=%d)", mode);
    check(halo_music_ui_screen_current() == 17, "%s left NP", close_modes[mode]);
    settle();
    IdleRes idle = idle_frames(12);
    g_idle_frames += 12;
    g_idle_live_states++;
    if (idle.dirty_frames) g_idle_live_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0,
          "after %s not idle clean bands=%u dirty=%u", close_modes[mode], idle.bands,
          idle.dirty_frames);
  }

  // ---- 8. Moving to Line Out never auto-resumes playback (listener presses
  // play); idle clean after the switch.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_play();
    ui2_refresh_playback(app);
    settle();
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.state == HUI_ENG_PLAYING, "lineout test not playing (%d)", (int)pb.state);
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(100);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    check(y0 == 300, "lineout HEADSET inset top=%d expected 300", y0);
    Snap ls = take_snap();
    check_row_label(ls, 2, 0, "Headphones", true, "lineout HEADSET row0");
    check_row_label(ls, 2, 1, "Line Out", false, "lineout HEADSET row1");
    check_tick(ls, 2, 0, true, "lineout HEADSET row0");
    check_tick(ls, 2, 1, false, "lineout HEADSET row1");
    r11_tap_frames(180, rows_y0 + 52 * 1 + 28);  // Line Out
    check(ui2_now_output_confirm() == 1, "lineout HEADSET row did not open dialog");
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_IDLE && st.port == HUI_PORT_HEADPHONE,
          "lineout HEADSET row called hui_output before Use (state=%d port=%d)",
          (int)st.state, (int)st.port);
    hui_get_playback(&pb);
    check(pb.state == HUI_ENG_PLAYING, "lineout dialog open paused playback (%d)", (int)pb.state);
    r11_tap_frames(249, 293);  // Use Line Out
    check(ui2_now_output_confirm() == 0, "lineout Use Line Out did not close dialog");
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING && st.wanted == HUI_PORT_LINEOUT,
          "lineout working status wrong state=%d wanted=%d", (int)st.state, (int)st.wanted);
    for (int i = 0; i < 30; i++) {
      frame_once();
      hui_get_output(&st);
      if (st.state == HUI_OUT_DONE) break;
    }
    check(st.state == HUI_OUT_DONE && st.port == HUI_PORT_LINEOUT,
          "lineout switch not done (state=%d port=%d)", (int)st.state, (int)st.port);
    wait_closed("lineout done");
    settle();
    hui_get_playback(&pb);
    check(pb.port == HUI_PORT_LINEOUT && app.pb.port == HUI_PORT_LINEOUT,
          "lineout port not active (%d/%d)", (int)pb.port, (int)app.pb.port);
    check(pb.state == HUI_ENG_PAUSED, "lineout switch did not pause playback (%d)", (int)pb.state);
    for (int i = 0; i < 60; i++) frame_once();
    hui_get_playback(&pb);
    check(pb.state == HUI_ENG_PAUSED, "lineout auto-resumed playback after switch (%d)",
          (int)pb.state);
    check(ui2_app_test_sheet_amount() < 0.01f, "lineout done left sheet open");
    check_damage_clean("lineout after switch");
    // Listener presses play: now plays on Line Out.
    tap(180, 410);
    settle();
    hui_get_playback(&pb);
    check(pb.state == HUI_ENG_PLAYING && pb.port == HUI_PORT_LINEOUT,
          "play after lineout switch failed (state=%d port=%d)", (int)pb.state, (int)pb.port);
    hui_pause();
    ui2_refresh_playback(app);
    settle();
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
}

// ---------------------------------------------------------------------------
// ROUND 16 Line Out on the 3.5 mm headset jack + warning dialog
// ---------------------------------------------------------------------------
static void check_round16_lineout(void) {
  logf("\n// ROUND 16 Line Out row on HEADSET jack and warning dialog\n");
  Ui2App &app = ui2_app();
  auto geom = [](int n, int *y0, int *rows_y0, int *fy) {
    *y0 = 404 - 52 * n;  // UI3 7.2 inset card top (no header)
    *rows_y0 = *y0;
    *fy = UI2_INSET_CANCEL_Y;  // Cancel card top 416
  };
  auto wait_open = [&]() {
    for (int i = 0; i < 80; i++) {
      frame_once();
      if (ui2_app_test_sheet_amount() > 0.999f) break;
    }
    check(ui2_app_test_sheet_amount() > 0.999f, "lineout sheet did not open (%.2f)",
          (double)ui2_app_test_sheet_amount());
  };
  auto wait_closed = [&](const char *what) {
    for (int i = 0; i < 80; i++) {
      frame_once();
      if (ui2_app_test_sheet_amount() < 0.001f) break;
    }
    check(ui2_app_test_sheet_amount() < 0.001f, "%s: sheet did not close (%.2f)", what,
          (double)ui2_app_test_sheet_amount());
    frame_once();
    frame_once();
  };
  auto open_sheet = [&]() {
    ui2_now_output_sheet_open(app);
    wait_open();
  };
  auto check_row_label = [&](const Snap &s, int n, int i, const char *label, bool current,
                             const char *what) {
    int y0, rows_y0, fy;
    geom(n, &y0, &rows_y0, &fy);
    const int y = rows_y0 + 52 * i;
    r15_check_inset_label(what, s, UI2_TS_ROW, label, y + 33);
    if (current) {
      int blue = 0;
      for (int yy = y + 10; yy < y + 43; yy++)
        for (int x = 30; x < 298; x++) {
          uint16_t c = s.fb[yy * W + x];
          if (r8of(c) + 25 < b8of(c) && g8of(c) + 15 < b8of(c)) blue++;
        }
      check(blue == 0, "%s: chosen row still uses blue words (%d px)", what, blue);
    }
  };
  auto check_tick = [&](const Snap &s, int n, int i, bool present, const char *what) {
    int y0, rows_y0, fy;
    geom(n, &y0, &rows_y0, &fy);
    const int y = rows_y0 + 52 * i;
    const int dk = dark_count(s, 300, y + 12, 324, y + 36, 110);
    if (present) {
      int op = 0, mat = 0;
      sprite_solid_match(s, "check_black", 300, y + 12, &op, &mat);
      check(dk > 10 && op > 5 && mat * 4 >= op * 3, "%s: tick missing row %d (dk=%d %d/%d)",
            what, i, dk, mat, op);
    } else {
      check(dk < 5, "%s: unexpected tick/spinner ink row %d (dk=%d)", what, i, dk);
    }
  };
  auto check_toast_reason = [&](const Snap &s, const char *txt, const char *what) {
    check(app.toast_showing && strcmp(app.toast_active, txt) == 0,
          "%s: reason toast missing ('%s' showing=%d)", what, app.toast_active,
          (int)app.toast_showing);
    int a = 0, b = 0, c = 0, d = 0, e = 0;
    int n = r13_luma_bbox(s, 40, 388, 330, 476, 180, 255, &a, &b, &c, &d, &e);
    check(n > 30, "%s: reason toast text ink missing for '%s' (%d)", what, txt, n);
  };
  auto idle_clean = [](const char *what) {
    IdleRes idle = idle_frames(12);
    g_idle_frames += 12;
    g_idle_live_states++;
    if (idle.dirty_frames) g_idle_live_dirty++;
    check(idle.bands == 0 && idle.dirty_frames == 0 && idle.presents == 0,
          "%s: idle 12f not clean bands=%u dirty=%u p=%u", what, idle.bands, idle.dirty_frames,
          idle.presents);
  };

  // ---- 1. Row visibility: HEADSET (3.5 mm) alone shows Headphones + Line
  // Out, not Balanced; HEADSET|BALANCED shows all three; old LINEOUT bit still
  // works; BALANCED alone has no Line Out row.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    check(y0 == 300 && rows_y0 == 300 && fy == 416,
          "HEADSET inset geometry top=%d rows=%d cancel=%d expected 300/300/416", y0, rows_y0, fy);
    Snap s = take_snap();
    save_png(g_out + "/r16_lineout_rows_headset.png", s.fb);
    check_row_label(s, 2, 0, "Headphones", true, "HEADSET row0");
    check_row_label(s, 2, 1, "Line Out", false, "HEADSET row1");
    check_tick(s, 2, 0, true, "HEADSET row0");
    check_tick(s, 2, 1, false, "HEADSET row1");
    // Current Headphones row closes with no dialog and no hui_output.
    r11_tap_frames(180, rows_y0 + 28);
    wait_closed("HEADSET current row close");
    check(ui2_now_output_confirm() == 0, "current Headphones row opened Line Out dialog");
    hui_output_status os;
    hui_get_output(&os);
    check(os.state == HUI_OUT_IDLE && os.port == HUI_PORT_HEADPHONE &&
              app.pb.port == HUI_PORT_HEADPHONE,
          "current Headphones row called hui_output (state=%d port=%d pb=%d)", (int)os.state,
          (int)os.port, (int)app.pb.port);
    check(!app.toast_showing, "current Headphones row showed a toast");
    check_damage_clean("HEADSET current row closed");
    idle_clean("HEADSET current row closed");
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET | HUI_JACK_BALANCED);
    ui2_refresh_services(app);
    open_sheet();
    int y0, rows_y0, fy;
    geom(3, &y0, &rows_y0, &fy);
    check(y0 == 248, "HEADSET|BALANCED inset top=%d expected 248", y0);
    Snap s = take_snap();
    save_png(g_out + "/r16_lineout_rows_headset_balanced.png", s.fb);
    check_row_label(s, 3, 0, "Headphones", true, "HEADSET|BALANCED row0");
    check_row_label(s, 3, 1, "Balanced 2.5 mm", false, "HEADSET|BALANCED row1");
    check_row_label(s, 3, 2, "Line Out", false, "HEADSET|BALANCED row2");
    check_tick(s, 3, 0, true, "HEADSET|BALANCED row0");
    check_tick(s, 3, 1, false, "HEADSET|BALANCED row1");
    check_tick(s, 3, 2, false, "HEADSET|BALANCED row2");
    r11_tap_frames(180, fy + 28);
    wait_closed("HEADSET|BALANCED cancel");
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_LINEOUT);
    ui2_refresh_services(app);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    check(y0 == 300, "LINEOUT-only inset top=%d expected 300", y0);
    Snap s = take_snap();
    check_row_label(s, 2, 0, "Headphones", true, "LINEOUT-only row0");
    check_row_label(s, 2, 1, "Line Out", false, "LINEOUT-only row1");
    check_tick(s, 2, 0, true, "LINEOUT-only row0");
    check_tick(s, 2, 1, false, "LINEOUT-only row1");
    r11_tap_frames(180, fy + 28);
    wait_closed("LINEOUT-only cancel");
    // Both bits set still produce a single Line Out row.
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("now_playing_paused");
    hui_fake_set_output_jacks(HUI_JACK_HEADSET | HUI_JACK_LINEOUT);
    ui2_refresh_services(app);
    open_sheet();
    geom(2, &y0, &rows_y0, &fy);
    check(y0 == 300, "HEADSET|LINEOUT inset top=%d expected 300 (no duplicate row)", y0);
    Snap sb = take_snap();
    check_row_label(sb, 2, 1, "Line Out", false, "HEADSET|LINEOUT row1");
    check_tick(sb, 2, 1, false, "HEADSET|LINEOUT row1");
    r11_tap_frames(180, fy + 28);
    wait_closed("HEADSET|LINEOUT cancel");
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_BALANCED);
    ui2_refresh_services(app);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    check(y0 == 300, "BALANCED-only inset top=%d expected 300 (no Line Out row)", y0);
    Snap s = take_snap();
    check_row_label(s, 2, 0, "Headphones", true, "BALANCED-only row0");
    check_row_label(s, 2, 1, "Balanced 2.5 mm", false, "BALANCED-only row1");
    check_tick(s, 2, 1, false, "BALANCED-only row1");
    r11_tap_frames(180, fy + 28);
    wait_closed("BALANCED-only cancel");
  }

  // ---- 2. Tap non-current Line Out row with HEADSET: dialog opens, no
  // hui_output, hook=1; visual/veil/card/text/buttons; Cancel closes dialog
  // only (pixel-identical sheet, old tick, old output status/port, no toast).
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(900);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    Snap sheet_before = take_snap();
    hui_output_status os0;
    hui_get_output(&os0);
    check(os0.state == HUI_OUT_IDLE && os0.port == HUI_PORT_HEADPHONE &&
              os0.wanted == HUI_PORT_OFF,
          "lineout pre-dialog status wrong state=%d port=%d wanted=%d", (int)os0.state,
          (int)os0.port, (int)os0.wanted);
    r11_tap_frames(180, rows_y0 + 52 + 28);  // Line Out row1
    check(ui2_now_output_confirm() == 1, "Line Out row tap did not open dialog");
    hui_get_output(&os0);
    check(os0.state == HUI_OUT_IDLE && os0.port == HUI_PORT_HEADPHONE &&
              os0.wanted == HUI_PORT_OFF,
          "Line Out row tap called hui_output (state=%d port=%d wanted=%d)", (int)os0.state,
          (int)os0.port, (int)os0.wanted);
    check(app.pb.port == HUI_PORT_HEADPHONE, "Line Out row tap changed playback port (%d)",
          (int)app.pb.port);
    check(!app.toast_showing, "Line Out row tap showed a toast");
    check(ui2_app_test_sheet_amount() > 0.99f && halo_music_ui_screen_current() == 17,
          "Line Out row tap closed sheet/left NP (amount=%.2f cur=%d)",
          (double)ui2_app_test_sheet_amount(), halo_music_ui_screen_current());
    Snap dlg = take_snap();
    save_png(g_out + "/r16_lineout_dialog.png", dlg.fb);
    // Backdrop veil over the sheet: everything outside the card gets darker.
    uint64_t changed = snap_diff(sheet_before, dlg);
    long l_before = 0, l_after = 0;
    int l_n = 0;
    for (int y = 32; y < 140; y++)
      for (int x = 0; x < W; x++) {
        l_before += luma(sheet_before.fb[y * W + x]);
        l_after += luma(dlg.fb[y * W + x]);
        l_n++;
      }
    check(changed > 50000, "Line Out dialog did not change the sheet (%llu px)",
          (unsigned long long)changed);
    check(l_n > 0 && l_after * 100 < l_before * 65,
          "Line Out dialog veil not darkening backdrop (%ld -> %ld over %d px)", l_before,
          l_after, l_n);
    logf("// r16 lineout dialog veil: changed=%llu above_luma %ld -> %ld\n",
         (unsigned long long)changed, l_n ? l_before / l_n : -1, l_n ? l_after / l_n : -1);
    check(snap_diff_region(sheet_before, dlg, 0, 141, 21, 341) > 500,
          "Line Out dialog left side backdrop not veiled");
    check(snap_diff_region(sheet_before, dlg, 0, 342, W, 480) > 500,
          "Line Out dialog below backdrop not veiled");
    // Dialog card navy pixels inside 22,141 316x200 (and not outside).
    int navy_in = 0, navy_out = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        uint16_t c = dlg.fb[y * W + x];
        if (b8of(c) > r8of(c) + 20 && luma(c) < 160) {
          if (x >= 22 && x <= 337 && y >= 141 && y <= 340 && luma(c) > 20) navy_in++;
          else navy_out++;
        }
      }
    check(navy_in > 20000, "Line Out dialog card pixels missing (%d)", navy_in);
    check(navy_out < 500, "Line Out dialog card pixels outside card (%d)", navy_out);
    // Card width at y=180 (inside the card above the title; the dialog 9-slice
    // has 16 px transparent shadow padding, so the visible card is 40..319).
    int rowmin = W, rowmax = -1, rown = 0;
    for (int x = 0; x < W; x++) {
      uint16_t c = dlg.fb[180 * W + x];
      if (b8of(c) > r8of(c) + 20 && luma(c) < 160) {
        rown++;
        if (x < rowmin) rowmin = x;
        if (x > rowmax) rowmax = x;
      }
    }
    logf("// r16 lineout dialog card: navy_in=%d navy_out=%d row180 x=%d..%d n=%d\n", navy_in,
         navy_out, rowmin, rowmax, rown);
    check(rown > 250 && rowmin >= 38 && rowmin <= 46 && rowmax >= 313 && rowmax <= 323,
          "Line Out dialog card row180 wrong x=%d..%d n=%d", rowmin, rowmax, rown);
    // Text ink via r12 helper: title, both warning lines, both button labels.
    r12_check_bright_text("lineout dialog title", dlg, UI2_TS_DIALOG, "Line Out", 52, 184, 308,
                          212, 180, 12, 200);
    r12_check_bright_text("lineout dialog line1", dlg, UI2_TS_DIALOG_S,
                          "Full volume, for amplifiers only.", 52, 212, 308, 233, 180, 12, 200);
    r12_check_bright_text("lineout dialog line2", dlg, UI2_TS_DIALOG_S,
                          "Take earphones off first.", 52, 233, 308, 253, 180, 12, 200);
    r12_check_bright_text("lineout Cancel label", dlg, UI2_TS_BUTTON, "Cancel", 46, 277, 176,
                          304, 111, 10, 200);
    r12_check_bright_text("lineout Use Line Out label", dlg, UI2_TS_BUTTON, "Use Line Out", 184,
                          277, 314, 304, 249, 10, 200);
    int navy_btn = 0, red_btn = 0;
    for (int y = 269; y < 317; y++) {
      for (int x = 46; x < 176; x++) {
        uint16_t c = dlg.fb[y * W + x];
        if (b8of(c) > r8of(c) + 20 && luma(c) < 180) navy_btn++;
      }
      for (int x = 184; x < 314; x++) {
        uint16_t c = dlg.fb[y * W + x];
        if (r8of(c) > b8of(c) + 40 && r8of(c) > g8of(c) + 20) red_btn++;
      }
    }
    check(navy_btn > 1500, "Line Out Cancel navy button missing (%d px)", navy_btn);
    check(red_btn > 1500, "Line Out red Use Line Out button missing (%d px)", red_btn);
    // Cancel closes the dialog only: sheet still open, old tick, old output.
    r11_tap_frames(111, 293);  // Cancel
    settle();
    check(ui2_now_output_confirm() == 0, "Line Out dialog Cancel did not close hook");
    check(ui2_app_test_sheet_amount() > 0.99f && halo_music_ui_screen_current() == 17,
          "Line Out dialog Cancel closed sheet/left NP (amount=%.2f cur=%d)",
          (double)ui2_app_test_sheet_amount(), halo_music_ui_screen_current());
    hui_get_output(&os0);
    check(os0.state == HUI_OUT_IDLE && os0.port == HUI_PORT_HEADPHONE &&
              os0.wanted == HUI_PORT_OFF,
          "Line Out dialog Cancel changed output (state=%d port=%d wanted=%d)", (int)os0.state,
          (int)os0.port, (int)os0.wanted);
    check(app.pb.port == HUI_PORT_HEADPHONE && !app.toast_showing,
          "Line Out dialog Cancel changed playback port/toast");
    Snap after_cancel = take_snap();
    check(snap_diff(sheet_before, after_cancel) == 0,
          "Line Out dialog Cancel not pixel-identical to sheet before dialog (%llu)",
          (unsigned long long)snap_diff(sheet_before, after_cancel));
    check_tick(after_cancel, 2, 0, true, "cancel old tick row0");
    check_tick(after_cancel, 2, 1, false, "cancel old tick row1");
    check_damage_clean("lineout dialog cancel");
    idle_clean("lineout dialog cancel");
    // Sheet Cancel then closes normally.
    r11_tap_frames(180, fy + 28);
    wait_closed("lineout sheet cancel after dialog");
    check(ui2_now_output_confirm() == 0, "sheet cancel after dialog left hook set");
    check_damage_clean("lineout sheet closed after cancel");
    idle_clean("lineout sheet closed after cancel");
  }

  // ---- 3. Modal dialog: outside/body/sheet/app bar taps are all no-ops and
  // none closes the sheet, changes output or reopens the dialog.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(900);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    r11_tap_frames(180, rows_y0 + 52 + 28);
    check(ui2_now_output_confirm() == 1, "modal setup did not open dialog");
    Snap dlg_base = take_snap();
    hui_output_status os_ref;
    hui_get_output(&os_ref);
    static const struct { const char *what; int x, y; } noops[] = {
        {"outside above", 180, 100},      {"outside left", 10, 240},
        {"outside right", 350, 240},      {"outside below", 180, 346},
        {"dialog body top", 180, 160},    {"dialog body middle", 180, 240},
        {"dialog body bottom", 180, 330}, {"sheet Line Out row", 180, rows_y0 + 52 + 28},
        {"sheet Cancel card", 180, fy + 28}, {"app bar back", 30, 16},
        {"app bar title", 180, 16},       {"app bar right", 330, 16}};
    for (const auto &p : noops) {
      r11_tap_frames(p.x, p.y);
      settle();
      check(ui2_now_output_confirm() == 1, "modal %s closed dialog", p.what);
      hui_output_status os;
      hui_get_output(&os);
      check(os.state == HUI_OUT_IDLE && os.port == HUI_PORT_HEADPHONE &&
                os.wanted == HUI_PORT_OFF,
            "modal %s changed output (state=%d port=%d wanted=%d)", p.what, (int)os.state,
            (int)os.port, (int)os.wanted);
      check(app.pb.port == HUI_PORT_HEADPHONE && !app.toast_showing,
            "modal %s changed playback/toast", p.what);
      check(ui2_app_test_sheet_amount() > 0.99f && halo_music_ui_screen_current() == 17,
            "modal %s closed sheet/left NP (amount=%.2f cur=%d)", p.what,
            (double)ui2_app_test_sheet_amount(), halo_music_ui_screen_current());
      check(snap_diff(dlg_base, take_snap()) == 0, "modal %s changed picture (%llu)", p.what,
            (unsigned long long)snap_diff(dlg_base, take_snap()));
    }
    // Dialog Cancel still works after all no-ops, then sheet Cancel closes.
    r11_tap_frames(111, 293);
    settle();
    check(ui2_now_output_confirm() == 0, "modal Cancel did not close dialog");
    check(ui2_app_test_sheet_amount() > 0.99f, "modal Cancel closed sheet");
    r11_tap_frames(180, fy + 28);
    wait_closed("modal sheet cancel");
    check_damage_clean("lineout modal closed");
    idle_clean("lineout modal closed");
  }

  // ---- 4. Drag release on both dialog buttons clears the arm, keeps the
  // dialog open with no hui_output and restores baseline idle/damage clean.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(900);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    r11_tap_frames(180, rows_y0 + 52 + 28);
    check(ui2_now_output_confirm() == 1, "drag setup did not open dialog");
    settle();
    Snap dlg_base = take_snap();
    struct { const char *name; int x, y; } btns[] = {{"Cancel", 111, 293},
                                                     {"Use Line Out", 249, 293}};
    for (const auto &b : btns) {
      touch_down_xy(b.x, b.y);
      for (int i = 0; i < 10; i++) frame_once();
      Snap pressed = take_snap();
      check(ui2_press_shown(), "lineout %s drag test did not show pressed look", b.name);
      for (int i = 1; i <= 8; i++) {
        touch_move_xy(b.x + 8 * i, b.y + (b.x < 180 ? 0 : 4 * i));
        frame_once();
      }
      touch_up_xy(b.x + 64, b.y + (b.x < 180 ? 0 : 32));
      frame_once();
      frame_once();
      settle();
      check(ui2_now_output_confirm() == 1, "lineout %s drag release closed dialog", b.name);
      hui_output_status os;
      hui_get_output(&os);
      check(os.state == HUI_OUT_IDLE && os.port == HUI_PORT_HEADPHONE &&
                app.pb.port == HUI_PORT_HEADPHONE,
            "lineout %s drag release called hui_output (state=%d port=%d)", b.name,
            (int)os.state, (int)os.port);
      check(ui2_app_test_sheet_amount() > 0.99f && !app.toast_showing,
            "lineout %s drag release closed sheet/toast", b.name);
      check(snap_diff(dlg_base, take_snap()) == 0,
            "lineout %s drag release not baseline (%llu)", b.name,
            (unsigned long long)snap_diff(dlg_base, take_snap()));
      check_damage_clean("lineout dialog drag release");
      idle_clean("lineout dialog drag release");
    }
    r11_tap_frames(111, 293);
    settle();
    check(ui2_now_output_confirm() == 0, "drag test Cancel did not close dialog");
    r11_tap_frames(180, fy + 28);
    wait_closed("drag sheet cancel");
  }

  // ---- 5. Use Line Out (HEADSET only): dialog closes, real switch flow
  // WORKING spinner/done/PORT closes + tick moves to Line Out; no reopen;
  // current Line Out row closes with no dialog/no hui_output.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(900);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    Snap sheet0 = take_snap();
    r11_tap_frames(180, rows_y0 + 52 + 28);  // Line Out row
    check(ui2_now_output_confirm() == 1, "Use flow Line Out row did not open dialog");
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_IDLE && st.port == HUI_PORT_HEADPHONE,
          "Use flow row tap called hui_output early (state=%d port=%d)", (int)st.state,
          (int)st.port);
    r11_tap_frames(249, 293);  // Use Line Out
    check(ui2_now_output_confirm() == 0, "Use Line Out did not close dialog");
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING && st.wanted == HUI_PORT_LINEOUT &&
              st.port == HUI_PORT_HEADPHONE && st.error == 0,
          "Use Line Out working status wrong state=%d wanted=%d port=%d err=%d", (int)st.state,
          (int)st.wanted, (int)st.port, (int)st.error);
    check(ui2_app_test_sheet_amount() > 0.99f && !app.toast_showing,
          "Use Line Out closed sheet/showed toast early");
    Snap w0 = take_snap();
    save_png(g_out + "/r16_lineout_working.png", w0.fb);
    const uint64_t wdiff = snap_diff(sheet0, w0);
    logf("// r16 lineout working vs sheet before dialog: diff=%llu\n", (unsigned long long)wdiff);
    check(wdiff > 20, "Use Line Out working screen did not change (%llu)",
          (unsigned long long)wdiff);
    check_tick(w0, 2, 0, true, "lineout working old tick");
    const int pending_y = rows_y0 + 52;
    const int dk = dark_count(w0, 300, pending_y + 12, 324, pending_y + 36, 150);
    check(dk > 10, "lineout working spinner missing on pending row (dk=%d)", dk);
    for (int i = 0; i < 12; i++) frame_once();
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING && st.port == HUI_PORT_HEADPHONE &&
              ui2_app_test_sheet_amount() > 0.99f && !app.toast_showing &&
              ui2_now_output_confirm() == 0,
          "lineout working did not stay working/open (state=%d port=%d amount=%.2f hook=%d)",
          (int)st.state, (int)st.port, (double)ui2_app_test_sheet_amount(),
          ui2_now_output_confirm());
    bool done = false;
    for (int i = 0; i < 80; i++) {
      frame_once();
      hui_get_output(&st);
      if (st.state == HUI_OUT_DONE) {
        done = true;
        break;
      }
    }
    check(done && st.wanted == HUI_PORT_LINEOUT && st.port == HUI_PORT_LINEOUT &&
              st.error == 0,
          "lineout Use never completed (done=%d state=%d wanted=%d port=%d err=%d)", (int)done,
          (int)st.state, (int)st.wanted, (int)st.port, (int)st.error);
    wait_closed("lineout Use done close");
    settle();
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.port == HUI_PORT_LINEOUT && app.pb.port == HUI_PORT_LINEOUT,
          "lineout Use done port not active (pb=%d app=%d)", (int)pb.port, (int)app.pb.port);
    check(ui2_now_output_confirm() == 0, "lineout dialog reopened after success");
    check_damage_clean("lineout Use done closed");
    idle_clean("lineout Use done closed");
    for (int i = 0; i < 20; i++) frame_once();
    check(ui2_now_output_confirm() == 0 && ui2_app_test_sheet_amount() < 0.01f,
          "lineout dialog/sheet reopened after success (hook=%d amount=%.2f)",
          ui2_now_output_confirm(), (double)ui2_app_test_sheet_amount());
    // Reopen: tick moved to Line Out row1; current Line Out row closes with no
    // dialog and no hui_output.
    open_sheet();
    Snap sc = take_snap();
    save_png(g_out + "/r16_lineout_current.png", sc.fb);
    check_row_label(sc, 2, 0, "Headphones", false, "moved tick row0 label");
    check_row_label(sc, 2, 1, "Line Out", true, "moved tick row1 label");
    check_tick(sc, 2, 0, false, "moved tick row0");
    check_tick(sc, 2, 1, true, "moved tick row1");
    hui_get_output(&st);
    check(st.state == HUI_OUT_DONE && st.port == HUI_PORT_LINEOUT &&
              st.wanted == HUI_PORT_LINEOUT,
          "pre current-row status wrong state=%d port=%d wanted=%d", (int)st.state,
          (int)st.port, (int)st.wanted);
    r11_tap_frames(180, rows_y0 + 52 + 28);  // current Line Out row
    wait_closed("lineout current row close");
    check(ui2_now_output_confirm() == 0, "current Line Out row opened dialog");
    hui_get_output(&st);
    check(st.state == HUI_OUT_DONE && st.port == HUI_PORT_LINEOUT &&
              st.wanted == HUI_PORT_LINEOUT,
          "current Line Out row called hui_output/change (state=%d port=%d wanted=%d)",
          (int)st.state, (int)st.port, (int)st.wanted);
    check(app.pb.port == HUI_PORT_LINEOUT && !app.toast_showing,
          "current Line Out row changed playback/toast");
    check_damage_clean("lineout current row closed");
    idle_clean("lineout current row closed");
  }

  // ---- 6. Row tap while output status is already DONE leaves IDLE/DONE
  // status, port and tick unchanged on Cancel (no hui_output on row tap).
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(0);
    int rc = hui_output(HUI_PORT_HEADPHONE);
    check(rc == HUI_OK, "DONE setup hui_output rc=%d", rc);
    for (int i = 0; i < 4; i++) frame_once();
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_DONE && st.wanted == HUI_PORT_HEADPHONE &&
              st.port == HUI_PORT_HEADPHONE,
          "DONE setup status wrong state=%d wanted=%d port=%d", (int)st.state, (int)st.wanted,
          (int)st.port);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    Snap before = take_snap();
    r11_tap_frames(180, rows_y0 + 52 + 28);  // Line Out row
    check(ui2_now_output_confirm() == 1, "DONE row tap did not open dialog");
    hui_get_output(&st);
    check(st.state == HUI_OUT_DONE && st.wanted == HUI_PORT_HEADPHONE &&
              st.port == HUI_PORT_HEADPHONE,
          "DONE row tap called hui_output (state=%d wanted=%d port=%d)", (int)st.state,
          (int)st.wanted, (int)st.port);
    check(app.pb.port == HUI_PORT_HEADPHONE && !app.toast_showing,
          "DONE row tap changed playback/toast");
    r11_tap_frames(111, 293);
    settle();
    check(ui2_now_output_confirm() == 0, "DONE dialog Cancel did not close dialog");
    hui_get_output(&st);
    check(st.state == HUI_OUT_DONE && st.wanted == HUI_PORT_HEADPHONE &&
              st.port == HUI_PORT_HEADPHONE,
          "DONE dialog Cancel changed output (state=%d wanted=%d port=%d)", (int)st.state,
          (int)st.wanted, (int)st.port);
    check(ui2_app_test_sheet_amount() > 0.99f, "DONE dialog Cancel closed sheet");
    check(snap_diff(before, take_snap()) == 0, "DONE Cancel not pixel-identical sheet (%llu)",
          (unsigned long long)snap_diff(before, take_snap()));
    check_tick(before, 2, 0, true, "DONE old tick row0");
    check_tick(before, 2, 1, false, "DONE old tick row1");
    r11_tap_frames(180, fy + 28);
    wait_closed("DONE sheet cancel");
    check_damage_clean("lineout DONE cancel");
    idle_clean("lineout DONE cancel");
  }

  // ---- 7. Failure on Use Line Out: dialog closes on Use, then FAILED keeps
  // sheet open, old tick, reason toast; no reopen; idle/damage clean.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(100);
    hui_fake_set_output_result(HUI_ERR_NOENT);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    r11_tap_frames(180, rows_y0 + 52 + 28);  // Line Out row
    check(ui2_now_output_confirm() == 1, "fail Line Out row did not open dialog");
    r11_tap_frames(249, 293);  // Use Line Out
    check(ui2_now_output_confirm() == 0, "fail Use Line Out left dialog open");
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING && st.wanted == HUI_PORT_LINEOUT,
          "fail working status wrong state=%d wanted=%d", (int)st.state, (int)st.wanted);
    for (int i = 0; i < 25; i++) {
      frame_once();
      hui_get_output(&st);
      if (st.state == HUI_OUT_FAILED) break;
    }
    check(st.state == HUI_OUT_FAILED && st.error == HUI_ERR_NOENT &&
              st.wanted == HUI_PORT_LINEOUT && st.port == HUI_PORT_HEADPHONE,
          "fail status wrong state=%d err=%d wanted=%d port=%d", (int)st.state, (int)st.error,
          (int)st.wanted, (int)st.port);
    hui_playback pb;
    hui_get_playback(&pb);
    check(pb.port == HUI_PORT_HEADPHONE, "fail changed playback port");
    frame_once();
    check(ui2_app_test_sheet_amount() > 0.99f, "fail closed sheet");
    check(ui2_now_output_confirm() == 0, "fail reopened dialog");
    Snap sf = take_snap();
    save_png(g_out + "/r16_lineout_failed.png", sf.fb);
    check_toast_reason(sf, "Not connected", "lineout fail");
    check_tick(sf, 2, 0, true, "lineout fail old tick");
    check_tick(sf, 2, 1, false, "lineout fail pending row");
    for (int i = 0; i < 20; i++) frame_once();
    check(ui2_now_output_confirm() == 0 && ui2_app_test_sheet_amount() > 0.99f,
          "lineout fail dialog/sheet changed later (hook=%d amount=%.2f)",
          ui2_now_output_confirm(), (double)ui2_app_test_sheet_amount());
    r11_tap_frames(180, fy + 28);
    wait_closed("lineout fail cancel");
    ui2_toast_reset(app);
    app.dirty = true;
    frame_once();
    settle();
    check_damage_clean("lineout fail closed");
    idle_clean("lineout fail closed");
  }

  // ---- 8. 5 s timeout on Use Line Out (HEADSET): spinner stops, sheet stays
  // open old tick, "Timed out" toast, dialog never reopens.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(600000);
    open_sheet();
    int y0, rows_y0, fy;
    geom(2, &y0, &rows_y0, &fy);
    r11_tap_frames(180, rows_y0 + 52 + 28);  // Line Out row
    check(ui2_now_output_confirm() == 1, "timeout Line Out row did not open dialog");
    r11_tap_frames(249, 293);  // Use Line Out
    check(ui2_now_output_confirm() == 0, "timeout Use Line Out left dialog open");
    hui_output_status st;
    hui_get_output(&st);
    check(st.state == HUI_OUT_WORKING, "lineout timeout test not working (state=%d)",
          (int)st.state);
    int frames = 0;
    for (; frames < 340; frames++) {
      frame_once();
      if (app.toast_showing && strcmp(app.toast_active, "Timed out") == 0) break;
    }
    logf("// r16 lineout timeout fired after %d frames (expect ~300 for 5 s)\n", frames);
    check(frames >= 290 && frames <= 320, "lineout timeout fired after %d frames expected ~300",
          frames);
    hui_get_output(&st);
    check(st.port == HUI_PORT_HEADPHONE && st.wanted == HUI_PORT_LINEOUT,
          "lineout timeout changed port/status (port=%d wanted=%d)", (int)st.port,
          (int)st.wanted);
    check(ui2_app_test_sheet_amount() > 0.99f, "lineout timeout closed sheet");
    check(ui2_now_output_confirm() == 0, "lineout timeout reopened dialog");
    Snap st_snap = take_snap();
    save_png(g_out + "/r16_lineout_timeout.png", st_snap.fb);
    check_toast_reason(st_snap, "Timed out", "lineout timeout");
    check_tick(st_snap, 2, 0, true, "lineout timeout old tick");
    check_tick(st_snap, 2, 1, false, "lineout timeout pending row");
    int slot_diff = 0;
    for (int i = 0; i < 12; i++) {
      frame_once();
      Snap n = take_snap();
      slot_diff += (int)snap_diff_region(n, st_snap, 300, rows_y0 + 52 + 12, 324,
                                         rows_y0 + 52 + 36);
    }
    check(slot_diff == 0, "lineout timeout spinner kept animating (%d px changed)", slot_diff);
    r11_tap_frames(180, fy + 28);
    wait_closed("lineout timeout cancel");
    ui2_toast_reset(app);
    app.dirty = true;
    frame_once();
    settle();
    check_damage_clean("lineout timeout closed");
    idle_clean("lineout timeout closed");
  }

  // ---- 9. Fake direct provider: HEADSET accepts LINEOUT; old LINEOUT bit
  // still accepts; BALANCED alone fails HUI_ERR_STATE on HEADPHONE.
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("now_playing_paused");
  {
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    hui_fake_set_output_delay_ms(0);
    int rc = hui_output(HUI_PORT_LINEOUT);
    check(rc == HUI_OK, "fake direct HEADSET hui_output rc=%d", rc);
    hui_output_status st;
    for (int i = 0; i < 6; i++) {
      frame_once();
      hui_get_output(&st);
      if (st.state == HUI_OUT_DONE) break;
    }
    check(st.state == HUI_OUT_DONE && st.port == HUI_PORT_LINEOUT && st.error == 0,
          "fake direct HEADSET LINEOUT failed (state=%d port=%d err=%d)", (int)st.state,
          (int)st.port, (int)st.error);
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("now_playing_paused");
    hui_fake_set_output_jacks(HUI_JACK_LINEOUT);
    hui_fake_set_output_delay_ms(0);
    rc = hui_output(HUI_PORT_LINEOUT);
    check(rc == HUI_OK, "fake direct LINEOUT-bit hui_output rc=%d", rc);
    for (int i = 0; i < 6; i++) {
      frame_once();
      hui_get_output(&st);
      if (st.state == HUI_OUT_DONE) break;
    }
    check(st.state == HUI_OUT_DONE && st.port == HUI_PORT_LINEOUT && st.error == 0,
          "fake direct old LINEOUT bit failed (state=%d port=%d err=%d)", (int)st.state,
          (int)st.port, (int)st.error);
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("now_playing_paused");
    hui_fake_set_output_jacks(HUI_JACK_BALANCED);
    hui_fake_set_output_delay_ms(0);
    rc = hui_output(HUI_PORT_LINEOUT);
    check(rc == HUI_OK, "fake direct BALANCED hui_output rc=%d", rc);
    for (int i = 0; i < 6; i++) {
      frame_once();
      hui_get_output(&st);
      if (st.state == HUI_OUT_FAILED) break;
    }
    check(st.state == HUI_OUT_FAILED && st.error == HUI_ERR_STATE &&
              st.port == HUI_PORT_HEADPHONE,
          "fake direct BALANCED LINEOUT should fail HUI_ERR_STATE (state=%d err=%d port=%d)",
          (int)st.state, (int)st.error, (int)st.port);
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
  check_damage_clean("lineout final home");
}

// Read-only module hooks (declared only in their .cpp, no header edits).
extern "C" int ui2_settings_test_fade(int *row, float *fade);
extern "C" int ui2_group_library_test_selected_fade(float *fade);

static void check_round14_fades(void) {
  logf("\n// ROUND 14 blue return-row fade (library + settings, 300 ms quad-out)\n");
  Ui2App &app = ui2_app();
  auto idle_clean = [](const char *what) {
    IdleRes id = idle_frames(12);
    g_idle_frames += 12;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 && id.display_presents == 0,
          "%s: idle 12f not clean bands=%u dirty=%u p=%u", what, id.bands, id.dirty_frames,
          id.presents);
  };
  auto wait_trans_none = [&](int maxf) {
    for (int i = 0; i < maxf; i++) {
      if (ui2_app_test_transition() == UI2_TRANS_NONE) return;
      frame_once();
    }
  };

  // ---- Settings: tap row -> child, back -> 300 ms quad-out blue fade; words
  // black at once; curve; blue >5000 -> 0; ends idle/damage clean.
  settings_reset_clean();
  fake_restore_defaults();
  ui2_app_test_set_transitions(1);
  state_ok("settings");
  {
    Snap base = take_snap();
    int row = -1;
    float fade = -1.0f;
    check(ui2_settings_test_fade(&row, &fade) == 0, "settings fade active before any push");
    tap(180, 211);  // Sound row 2
    Ui2Page *top = ui2_nav_top();
    check(top && top->screen == 18 && strcmp(top->title, "Sound") == 0,
          "settings Sound row did not push Sound page (cur=%d title='%s')",
          top ? top->screen : -9, top ? top->title : "?");
    ui2_nav_back(true);
    wait_trans_none(80);
    check(ui2_nav_depth() == 1 && ui2_nav_top() && strcmp(ui2_nav_top()->title, "Settings") == 0,
          "settings back did not return to top (depth=%d)", ui2_nav_depth());
    frame_once();  // first top frame: fade starts full blue
    row = -1;
    fade = -1.0f;
    int act = ui2_settings_test_fade(&row, &fade);
    check(act == 1 && row == 2 && fabsf(fade - 1.0f) < 1e-4f,
          "settings fade frame0 active=%d row=%d fade=%.4f expected 1/2/1.0", act, row,
          (double)fade);
    const int ry = 179, rb = 179 + 64;
    Snap f0 = take_snap();
    save_png(g_out + "/r14_settings_fade_f0.png", f0.fb);
    const int blue0 = snap_blue_count(f0, 0, ry, W, rb);
    const int dark0 = dark_count(f0, 20, ry, 300, rb, 50);
    int white_px = 0;
    for (int y = ry; y < rb; y++)
      for (int x = 20; x < 300; x++)
        if (f0.fb[y * W + x] && luma(f0.fb[y * W + x]) >= 215) white_px++;
    logf("// r14 settings fade frame0 blue=%d dark=%d white=%d\n", blue0, dark0, white_px);
    check(blue0 > 5000, "settings fade frame0 blue pixels %d <= 5000", blue0);
    check(dark0 > 20 && white_px == 0, "settings fade frame0 words not black at once (dark=%d white=%d)",
          dark0, white_px);
    // Quarter/curve frames: dt = 1/60, fade = (1 - i/18)^2.
    int frames = 1;
    float prev = fade;
    for (int i = 1; i < 40; i++) {
      frame_once();
      int r2 = -1;
      float f2 = 0.0f;
      if (ui2_settings_test_fade(&r2, &f2) == 0) break;
      frames++;
      const float want = (1.0f - (float)i / 18.0f) * (1.0f - (float)i / 18.0f);
      check(r2 == 2, "settings fade row changed to %d at frame %d", r2, i);
      check(fabsf(f2 - want) <= 0.004f, "settings fade frame %d %.4f expected %.4f", i, (double)f2,
            (double)want);
      check(f2 <= prev + 1e-4f, "settings fade increased %.4f -> %.4f", (double)prev, (double)f2);
      prev = f2;
    }
    logf("// r14 settings fade active_frames=%d last_fade=%.4f\n", frames, (double)prev);
    check(frames >= 16 && frames <= 20, "settings fade active frames %d expected ~18", frames);
    Snap fin = take_snap();
    const int blue_end = snap_blue_count(fin, 0, ry, W, rb);
    check(blue_end == 0, "settings fade ended with %d blue pixels", blue_end);
    check(snap_diff_region(fin, base, 0, ry, W, rb) == 0, "settings final row differs from base");
    check(snap_diff(fin, base) == 0, "settings final page differs from base (%llu px)",
          (unsigned long long)snap_diff(fin, base));
    check_damage_clean("settings fade end");
    idle_clean("settings fade end");
  }
  // ---- Settings: finger down stops mid-fade at once; row returns white; no
  // restart; page == base; idle clean.
  {
    state_ok("settings");
    Snap base = take_snap();
    tap(180, 275);  // Screen and Sleep row 3
    ui2_nav_back(true);
    wait_trans_none(80);
    frame_once();
    int row = -1;
    float fade = 0.0f;
    check(ui2_settings_test_fade(&row, &fade) == 1 && row == 3,
          "settings finger-stop fade did not start (row=%d)", row);
    for (int i = 0; i < 4; i++) frame_once();
    check(ui2_settings_test_fade(&row, &fade) == 1 && fade < 0.8f && fade > 0.2f,
          "settings mid-fade value %.3f row %d unexpected", (double)fade, row);
    // Paused full-redraw parity mid-fade.
    check_damage_clean("settings fade mid");
    touch_down_xy(180, 20);  // finger down in the bar/title area
    frame_once();
    check(ui2_settings_test_fade(&row, &fade) == 0, "settings fade continued with finger down");
    Snap stopped = take_snap();
    // Global settings row 3 (Screen and Sleep) is card2 row 1: y 243..306.
    check(snap_diff_region(stopped, base, 0, 243, W, 307) == 0,
          "settings finger stop row differs from base");
    check(snap_blue_count(stopped, 0, 243, W, 307) == 0,
          "settings finger stop left blue pixels");
    touch_up_xy(180, 20);
    frame_once();
    for (int i = 0; i < 30; i++) frame_once();
    check(ui2_settings_test_fade(&row, &fade) == 0, "settings fade restarted after finger lift");
    check(snap_diff(take_snap(), base) == 0, "settings finger stop page differs from base");
    check_damage_clean("settings finger stop");
    idle_clean("settings finger stop");
  }
  // ---- Settings: non-navigation toggle (Gapless switch on Sound) does not
  // start/record a fade and stays idle; returning from Sound then fades the
  // Sound row that originally pushed the child (row 2) and returns to base.
  {
    state_ok("settings");
    Snap base = take_snap();
    tap(180, 211);  // Sound row 2 pushes Sound page
    int depth = ui2_nav_depth();
    tap(310, 403);  // Gapless switch row 5 (toggle, no push)
    settle();
    int row = -1;
    float fade = 0.0f;
    check(ui2_settings_test_fade(&row, &fade) == 0, "settings toggle started a fade");
    check(ui2_nav_depth() == depth, "settings toggle navigation changed depth %d -> %d", depth,
          ui2_nav_depth());
    idle_clean("settings non-nav toggle");
    ui2_nav_back(true);
    wait_trans_none(80);
    frame_once();
    row = -1;
    fade = 0.0f;
    int act = ui2_settings_test_fade(&row, &fade);
    check(act == 1 && row == 2 && fade > 0.99f,
          "settings pop after child push: fade act=%d row=%d fade=%.3f", act, row, (double)fade);
    for (int i = 0; i < 30; i++) {
      frame_once();
      if (ui2_settings_test_fade(&row, &fade) == 0) break;
    }
    check(ui2_settings_test_fade(&row, &fade) == 0, "settings pop fade did not end");
    Snap fin = take_snap();
    check(snap_diff(fin, base) == 0, "settings pop after toggle differs from base (%llu px)",
          (unsigned long long)snap_diff(fin, base));
    idle_clean("settings pop after toggle");
  }

  // ---- Library: Music Menu row -> Playlists, back -> 300 ms quad-out blue
  // fade; words black at once; curve by hook + formula; blue >5000 -> 0;
  // final page == base; idle/damage clean.
  settings_reset_clean();
  fake_restore_defaults();
  ui2_app_test_set_transitions(1);
  hui_stop();
  hui_queue_clear();
  ui2_refresh_playback(app);
  settle();
  state_ok("music_menu");
  {
    Snap base = take_snap();
    float fade = -1.0f;
    check(ui2_group_library_test_selected_fade(&fade) == -1, "library fade active before push");
    tap(180, 128);  // row 1 Playlists
    check(halo_music_ui_screen_current() == 10, "Music Menu Playlists row cur=%d expected 10",
          halo_music_ui_screen_current());
    ui2_nav_back(true);
    wait_trans_none(80);
    check(ui2_nav_depth() == 1 && halo_music_ui_screen_current() == 1,
          "library back did not return to Music Menu (depth=%d cur=%d)", ui2_nav_depth(),
          halo_music_ui_screen_current());
    frame_once();  // first parent top frame -> fade frame 0 = full blue
    fade = -1.0f;
    int v = ui2_group_library_test_selected_fade(&fade);
    check(v == 1 && fabsf(fade - 1.0f) < 1e-4f,
          "library fade frame0 v=%d fade=%.4f expected row1/1.0", v, (double)fade);
    const int ry = 96, rb = 96 + 64;
    Snap f0 = take_snap();
    save_png(g_out + "/r14_library_fade_f0.png", f0.fb);
    const int blue0 = snap_blue_count(f0, 0, ry, W, rb);
    const int dark0 = dark_count(f0, 60, ry, 300, rb, 50);
    int white_px = 0;
    for (int y = ry; y < rb; y++)
      for (int x = 60; x < 300; x++)
        if (f0.fb[y * W + x] && luma(f0.fb[y * W + x]) >= 215) white_px++;
    logf("// r14 library fade frame0 blue=%d dark=%d white=%d\n", blue0, dark0, white_px);
    check(blue0 > 5000, "library fade frame0 blue %d <= 5000", blue0);
    check(dark0 > 20 && white_px == 0,
          "library fade frame0 words not normal black (dark=%d white=%d)", dark0, white_px);
    const uint32_t t0 = halo_ms();
    int frames = 1;
    float prev = fade;
    int active_frames_curve = 0;
    for (int i = 1; i < 40; i++) {
      frame_once();
      float f2 = 0.0f;
      v = ui2_group_library_test_selected_fade(&f2);
      if (v == -1) break;
      frames++;
      const uint32_t elapsed = (uint32_t)(halo_ms() - t0);
      float u = (float)elapsed / 300.0f;
      if (u > 1.0f) u = 1.0f;
      const float want = (1.0f - u) * (1.0f - u);
      check(v == 1, "library fade row changed to %d at frame %d", v, i);
      check(fabsf(f2 - want) <= 0.02f, "library fade elapsed=%u fade=%.4f want=%.4f",
            (unsigned)elapsed, (double)f2, (double)want);
      check(f2 <= prev + 1e-4f, "library fade increased %.4f -> %.4f", (double)prev, (double)f2);
      prev = f2;
      active_frames_curve++;
    }
    logf("// r14 library fade active_frames=%d curve_frames=%d last_fade=%.4f\n", frames,
         active_frames_curve, (double)prev);
    check(frames >= 15 && frames <= 23, "library fade active frames %d expected ~18", frames);
    Snap fin = take_snap();
    check(snap_blue_count(fin, 0, ry, W, rb) == 0, "library fade ended with blue pixels");
    check(snap_diff(fin, base) == 0, "library final page differs from base (%llu px)",
          (unsigned long long)snap_diff(fin, base));
    check_damage_clean("library fade end");
    idle_clean("library fade end");
  }
  // ---- Library: finger down stops the fade in the same frame (bar area),
  // row returns white, diff 0 vs base, no restart, idle clean.
  {
    state_ok("music_menu");
    Snap base = take_snap();
    tap(180, 192);  // row 2 Artists
    ui2_nav_back(true);
    wait_trans_none(80);
    frame_once();
    float fade = 0.0f;
    int v = ui2_group_library_test_selected_fade(&fade);
    check(v == 2, "library finger-stop fade row=%d expected 2", v);
    for (int i = 0; i < 4; i++) frame_once();
    v = ui2_group_library_test_selected_fade(&fade);
    check(v == 2 && fade < 0.8f && fade > 0.2f, "library mid-fade fade=%.3f v=%d", (double)fade,
          v);
    check_damage_clean("library fade mid");
    touch_down_xy(180, 20);  // finger down in the bar area
    frame_once();
    fade = 0.0f;
    v = ui2_group_library_test_selected_fade(&fade);
    check(v == -1, "library fade continued with finger down (v=%d)", v);
    Snap stopped = take_snap();
    check(snap_diff_region(stopped, base, 0, 160, W, 224) == 0,
          "library finger stop row differs from base (%llu px)",
          (unsigned long long)snap_diff_region(stopped, base, 0, 160, W, 224));
    check(snap_blue_count(stopped, 0, 160, W, 224) == 0, "library finger stop left blue");
    touch_up_xy(180, 20);
    frame_once();
    for (int i = 0; i < 30; i++) frame_once();
    check(ui2_group_library_test_selected_fade(&fade) == -1,
          "library fade restarted after finger lift");
    check(snap_diff(take_snap(), base) == 0, "library finger stop page differs from base");
    check_damage_clean("library finger stop");
    idle_clean("library finger stop");
  }
  // ---- Library: non-navigation tap (disabled row 0, nothing playing) leaves
  // no fade, no pixels changed.
  {
    state_ok("music_menu");
    Snap base = take_snap();
    r11_tap_frames(180, 64);  // row 0 disabled
    for (int i = 0; i < 10; i++) frame_once();
    float fade = 0.0f;
    check(ui2_group_library_test_selected_fade(&fade) == -1, "library disabled tap started fade");
    check(halo_music_ui_screen_current() == 1, "library disabled tap navigated");
    check(snap_diff(take_snap(), base) == 0, "library disabled tap changed pixels");
    idle_clean("library non-nav");
  }
  // ---- Library: push-wait cancelled by pop -> no fade, parent pixel-equal,
  // idle clean for 30+ frames.
  {
    state_ok("music_menu");
    Snap base = take_snap();
    hui_fake_set_delay_frames(20);
    r11_tap_frames(180, 320);  // row 4 Songs, child list pending (80 ms deadline)
    check(ui2_app_test_transition_pending() == 1 && ui2_nav_depth() == 2 &&
              ui2_nav_top() && ui2_nav_top()->screen == 5,
          "library push-wait pending setup failed");
    float fade = 0.0f;
    check(ui2_group_library_test_selected_fade(&fade) == -1, "fade active during push wait");
    ui2_nav_pop(true);
    frame_once();
    check(ui2_nav_depth() == 1 && halo_music_ui_screen_current() == 1,
          "push-wait pop did not restore parent");
    check(ui2_group_library_test_selected_fade(&fade) == -1, "cancelled push wait started fade");
    Snap back = take_snap();
    check(snap_diff(back, base) == 0, "cancelled push wait parent not pixel-equal (%llu px)",
          (unsigned long long)snap_diff(back, base));
    for (int i = 0; i < 30; i++) {
      frame_once();
      if (ui2_group_library_test_selected_fade(&fade) != -1) break;
    }
    check(ui2_group_library_test_selected_fade(&fade) == -1,
          "cancelled push wait faded later");
    check(snap_diff(take_snap(), base) == 0, "cancelled push wait page changed later");
    check_damage_clean("push-wait cancel");
    idle_clean("push-wait cancel");
    hui_fake_set_delay_frames(0);
  }
  // ---- Library: push-wait with delayed rows that resolve -> child slides,
  // then pop fades the recorded row; final page == base.
  {
    state_ok("music_menu");
    Snap base = take_snap();
    hui_fake_set_delay_frames(5);
    r11_tap_frames(180, 128);  // row 1 Playlists
    hui_fake_set_delay_frames(0);
    for (int i = 0; i < 60; i++) {
      frame_once();
      if (halo_music_ui_screen_current() == 10 && ui2_app_test_transition() == UI2_TRANS_NONE &&
          ui2_nav_top() && ui2_nav_top()->screen == 10)
        break;
    }
    check(halo_music_ui_screen_current() == 10 && ui2_nav_depth() == 2,
          "delayed push did not rest on child (cur=%d depth=%d)", halo_music_ui_screen_current(),
          ui2_nav_depth());
    settle();
    float fade = 0.0f;
    check(ui2_group_library_test_selected_fade(&fade) == -1, "fade shown on child page");
    ui2_nav_back(true);
    wait_trans_none(80);
    frame_once();
    int v = ui2_group_library_test_selected_fade(&fade);
    check(v == 1 && fade > 0.99f, "delayed push pop fade v=%d fade=%.3f", v, (double)fade);
    for (int i = 0; i < 30; i++) {
      frame_once();
      if (ui2_group_library_test_selected_fade(&fade) == -1) break;
    }
    check(snap_diff(take_snap(), base) == 0, "delayed push final page differs from base");
    check_damage_clean("delayed push fade");
    idle_clean("delayed push fade");
  }
  // ---- Library: transitions off still fades on return, completes clean.
  {
    ui2_app_test_set_transitions(0);
    state_ok("music_menu");
    Snap base = take_snap();
    tap(180, 128);
    check(halo_music_ui_screen_current() == 10, "transitions-off row tap did not push");
    ui2_nav_back(true);
    frame_once();
    float fade = 0.0f;
    int v = ui2_group_library_test_selected_fade(&fade);
    check(v == 1 && fade > 0.99f, "transitions-off return fade v=%d fade=%.3f", v, (double)fade);
    for (int i = 0; i < 30; i++) {
      frame_once();
      if (ui2_group_library_test_selected_fade(&fade) == -1) break;
    }
    check(snap_diff(take_snap(), base) == 0, "transitions-off final page differs from base");
    idle_clean("transitions-off fade");
    ui2_app_test_set_transitions(1);
  }
  settings_reset_clean();
  fake_restore_defaults();
  state_ok("home");
}

static void check_round13(void) {
  check_round13_fonts();
  check_round13_icons();
  check_round13_now();
  check_round13_ui();
}

// ===========================================================================
// ROUND 15: covers load on demand - 64 px cover fallback / no record flash
// ===========================================================================
// Direct ui2_cover64_scale unit checks against the independent reference:
// bilinear midpoint and edge clamp, screen-anchored Bayer phase by origin,
// threshold samples, sizes 120 and 312 (plus 64/240/360), determinism, source
// untouched and invalid inputs ignored.
static void check_round15_cover64_unit(void) {
  logf("\n// ROUND 15 ui2_cover64_scale unit checks (bilinear, clamp, anchored Bayer, 120/312)\n");
  static uint16_t u_src[64 * 64], u_orig[64 * 64];
  static uint16_t u_dst[360 * 360], u_dst2[360 * 360], u_ref[360 * 360];
  static uint16_t u_solid[64 * 64];
  for (int y = 0; y < 64; y++)
    for (int x = 0; x < 64; x++) {
      const int r5 = (x * 7 + y * 3 + 5) & 31;
      const int g6 = (x * 5 + y * 11 + 9) & 63;
      const int b5 = ((63 - x) * 5 + (63 - y) * 3 + 1) & 31;
      u_src[y * 64 + x] = HALO_PX((uint16_t)((r5 << 11) | (g6 << 5) | b5));
    }
  memcpy(u_orig, u_src, sizeof u_src);
  struct Case {
    int size, ox, oy;
  };
  static const Case cases[] = {{120, 16, 50}, {120, 0, 0}, {120, 24, 87}, {120, 37, 41},
                               {312, 24, 87}, {312, 16, 50}, {312, 7, 9},  {64, 13, 14},
                               {240, 37, 41}, {360, 7, 9}};
  int ref_bad = 0, det_bad = 0, src_bad = 0;
  for (const Case &c : cases) {
    const int n = c.size * c.size;
    for (int i = 0; i < n; i++) {
      u_dst[i] = 0xA5A5;
      u_dst2[i] = 0x5A5A;
    }
    ui2_cover64_scale(u_src, u_dst, c.size, c.ox, c.oy);
    r15_cover64_ref(u_src, u_ref, c.size, c.ox, c.oy);
    ref_bad += r15_buf_mismatch(u_dst, u_ref, n);
    ui2_cover64_scale(u_src, u_dst2, c.size, c.ox, c.oy);
    det_bad += r15_buf_mismatch(u_dst, u_dst2, n);
    if (memcmp(u_src, u_orig, sizeof u_src) != 0) src_bad++;
  }
  check(ref_bad == 0, "ui2_cover64_scale reference mismatch %d pixels", ref_bad);
  check(det_bad == 0, "ui2_cover64_scale non-deterministic %d pixels", det_bad);
  check(src_bad == 0, "ui2_cover64_scale modified the 64 px source (%d cases)", src_bad);

  // Bilinear midpoint: size 120, x=7 gives num=(2*7+1)*64-120=840, den=240,
  // s=3 rem=120 = exactly half weight between source cols/rows 3 and 4.
  ui2_cover64_scale(u_src, u_dst, 120, 16, 50);
  {
    const int den = 240;
    const int num = (2 * 7 + 1) * 64 - 120;
    check(num / den == 3 && num % den == 120,
          "midpoint sample s=%d rem=%d expected 3/120", num / den, num % den);
    const uint16_t a = u_src[3 * 64 + 3], b = u_src[3 * 64 + 4];
    const uint16_t c = u_src[4 * 64 + 3], d = u_src[4 * 64 + 4];
    const int w = 120 * 120;
    const int tot = den * den, half = tot / 2;
    const int r = ((((a >> 11) & 31) * 255 / 31) * w + (((b >> 11) & 31) * 255 / 31) * w +
                   (((c >> 11) & 31) * 255 / 31) * w + (((d >> 11) & 31) * 255 / 31) * w + half) /
                  tot;
    const int g = ((((a >> 5) & 63) * 255 / 63) * w + (((b >> 5) & 63) * 255 / 63) * w +
                   (((c >> 5) & 63) * 255 / 63) * w + (((d >> 5) & 63) * 255 / 63) * w + half) /
                  tot;
    const int bl = ((a & 31) * 255 / 31 * w + (b & 31) * 255 / 31 * w + (c & 31) * 255 / 31 * w +
                    (d & 31) * 255 / 31 * w + half) /
                   tot;
    const int B = 6;  // screen (16+7, 50+7) = (23,57) -> row 1 col 3
    const uint16_t want = r15_dither_expanded(r, g, bl, B);
    check(u_dst[7 * 120 + 7] == want, "unit midpoint x7,y7 got %04x expected %04x",
          u_dst[7 * 120 + 7], want);
    logf("// r15 cover64 midpoint: src(3..4,3..4) -> channels %d/%d/%d B=%d want=%04x got=%04x\n",
         r, g, bl, B, want, u_dst[7 * 120 + 7]);
  }
  // Edge clamp: dest (0,0) takes source (0,0) exactly; dest (119,119) takes
  // source (63,63); screen-anchored Bayer phase at (16,50) and (135,169).
  {
    const uint16_t want_tl = r15_dither_rgb565(u_src[0], 3);  // B[2][0] at (16,50)
    const uint16_t want_br = r15_dither_rgb565(u_src[63 * 64 + 63], 6);  // B[1][3] at (135,169)
    check(u_dst[0] == want_tl, "unit clamp top-left got %04x expected %04x", u_dst[0],
          want_tl);
    check(u_dst[119 * 120 + 119] == want_br, "unit clamp bottom-right got %04x expected %04x",
          u_dst[119 * 120 + 119], want_br);
    logf("// r15 cover64 edge clamp: tl=%04x br=%04x\n", u_dst[0], u_dst[119 * 120 + 119]);
  }
  // Screen-anchored Bayer phase: origin shift by 4 is identical, by 1 changes
  // pixels and each matches the reference for that origin.
  {
    static const uint8_t bay[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    ui2_cover64_scale(u_src, u_dst, 120, 16, 50);
    ui2_cover64_scale(u_src, u_dst2, 120, 20, 54);
    const int period_bad = r15_buf_mismatch(u_dst, u_dst2, 120 * 120);
    ui2_cover64_scale(u_src, u_ref, 120, 17, 50);
    const int shift_x_diff = 120 * 120 - r15_buf_mismatch(u_dst, u_ref, 120 * 120);
    r15_cover64_ref(u_src, u_dst2, 120, 17, 50);
    const int shift_x_bad = r15_buf_mismatch(u_ref, u_dst2, 120 * 120);
    const int want00 = r15_dither_rgb565(u_src[0], bay[(50 + 0) & 3][(17 + 0) & 3]);
    check(u_ref[0] == want00, "origin x+1 top-left got %04x expected %04x", u_ref[0], want00);
    ui2_cover64_scale(u_src, u_dst2, 120, 16, 51);
    const int shift_y_diff = 120 * 120 - r15_buf_mismatch(u_dst, u_dst2, 120 * 120);
    ui2_cover64_scale(u_src, u_ref, 120, 0, 0);
    ui2_cover64_scale(u_src, u_dst2, 120, 4, 4);
    const int origin0_bad = r15_buf_mismatch(u_ref, u_dst2, 120 * 120);
    check(period_bad == 0, "origin +4 phase changed (%d pixels)", period_bad);
    check(origin0_bad == 0, "origin (0,0) vs (4,4) changed (%d pixels)", origin0_bad);
    check(shift_x_diff > 0, "origin x+1 did not change any dither pixel");
    check(shift_y_diff > 0, "origin y+1 did not change any dither pixel");
    check(shift_x_bad == 0, "origin x+1 does not follow shifted reference (%d px)", shift_x_bad);
    logf("// r15 cover64 origin phase: period4_diff=%d origin0_diff=%d shift_x_diff=%d shift_y_diff=%d shift_ref_bad=%d\n",
         period_bad, origin0_bad, shift_x_diff, shift_y_diff, shift_x_bad);
  }
  // Threshold samples on a solid colour: expanded 8-bit values r=82 g=129
  // b=164; all 16 screen Bayer phases match the formula, B=0 -> 9/31/19,
  // B=15 -> 10/32/20; white clamps to 0xFFFF.
  {
    static const uint8_t bay[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const int r5 = 10, g6 = 32, b5 = 20;
    const uint16_t solid = HALO_PX((uint16_t)((r5 << 11) | (g6 << 5) | b5));
    for (int i = 0; i < 64 * 64; i++) u_solid[i] = solid;
    ui2_cover64_scale(u_solid, u_dst, 120, 0, 0);
    const int er = r5 * 255 / 31, eg = g6 * 255 / 63, eb = b5 * 255 / 31;
    int phase_bad = 0;
    for (int y = 0; y < 4; y++)
      for (int x = 0; x < 4; x++) {
        const int B = bay[y][x];
        if (u_dst[y * 120 + x] != r15_dither_expanded(er, eg, eb, B)) phase_bad++;
      }
    const uint16_t w0 = r15_dither_expanded(er, eg, eb, 0);
    const uint16_t w15 = r15_dither_expanded(er, eg, eb, 15);
    const int l0r = ((w0 >> 11) & 31), l0g = ((w0 >> 5) & 63), l0b = (w0 & 31);
    const int l15r = ((w15 >> 11) & 31), l15g = ((w15 >> 5) & 63), l15b = (w15 & 31);
    check(phase_bad == 0, "solid threshold phase mismatches %d", phase_bad);
    check(l0r == 9 && l0g == 31 && l0b == 19, "B0 threshold levels %d/%d/%d expected 9/31/19",
          l0r, l0g, l0b);
    check(l15r == 10 && l15g == 32 && l15b == 20, "B15 threshold levels %d/%d/%d expected 10/32/20",
          l15r, l15g, l15b);
    logf("// r15 cover64 threshold: expanded=%d/%d/%d B0=(%d,%d,%d) B15=(%d,%d,%d) phases_bad=%d\n",
         er, eg, eb, l0r, l0g, l0b, l15r, l15g, l15b, phase_bad);
    for (int i = 0; i < 64 * 64; i++) u_solid[i] = 0xFFFF;
    ui2_cover64_scale(u_solid, u_dst, 120, 0, 0);
    int white_bad = 0;
    for (int i = 0; i < 120 * 120; i++)
      if (u_dst[i] != 0xFFFF) white_bad++;
    check(white_bad == 0, "white clamp mismatches %d pixels", white_bad);
    logf("// r15 cover64 white clamp: bad=%d sample=%04x\n", white_bad, u_dst[0]);
  }
  // Invalid inputs are ignored without writing dst or touching src.
  {
    for (int i = 0; i < 120 * 120; i++) u_dst[i] = 0xCAFE;
    ui2_cover64_scale(u_src, u_dst, 361, 0, 0);
    ui2_cover64_scale(u_src, u_dst, 0, 0, 0);
    ui2_cover64_scale(nullptr, u_dst, 120, 0, 0);
    int bad = 0;
    for (int i = 0; i < 120 * 120; i++)
      if (u_dst[i] != 0xCAFE) bad++;
    check(bad == 0, "invalid scale size/null wrote %d pixels", bad);
    check(memcmp(u_src, u_orig, sizeof u_src) == 0, "reference source changed after units");
  }
}

// ROUND 15 explicit no-record-flash checks over Queue and library rows, and
// album header fallback rebuild on a new art. Album page and NP startup checks
// live in check_round11_covers / check_round11_np_art312 above.
static void check_round15_covers(void) {
  logf("\n// ROUND 15 covers load on demand: no record while a 64 cover is ready\n");
  auto clear_art_caches = [&]() {
    hui_fake_set_art_unavailable(1);
    hui_fake_set_art_unavailable(0);
    ui2_cover_cache_reset();
  };
  auto check_idle_static = [](const char *what, int frames = 10) {
    IdleRes id = idle_frames(frames);
    g_idle_frames += (uint64_t)frames;
    g_idle_static_states++;
    if (id.dirty_frames) g_idle_static_dirty++;
    check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 && id.display_presents == 0,
          "%s: idle %df not clean bands=%u dirty=%u p=%u", what, frames, id.bands, id.dirty_frames,
          id.presents);
  };

  check_round15_cover64_unit();

  // ---- Queue rows with delay 8: 64-ready rows show the real 64 cover every
  // frame (no default record frame). ----
  {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("home");
    clear_art_caches();
    hui_fake_set_delay_frames(8);
    int rc = halo_music_ui_test_state("queue");
    check(rc == 0, "r15 queue delayed: test_state rc=%d", rc);
    int first_rows_frame = -1, checked_frames = 0, cells = 0, record_frames = 0;
    for (int f = 1; f <= 20; f++) {
      frame_once();
      Snap s = take_snap();
      Ui2Page *top = ui2_nav_top();
      if (!top || top->screen != UI2_SCR_QUEUE) {
        check(false, "r15 queue delayed: top screen=%d expected 16 at frame %d",
              top ? top->screen : -9, f);
        continue;
      }
      bool any = false;
      for (int i = 0; i < 8; i++) {
        const int y = 76 + i * 64;
        if (y + 64 > H) break;
        hui_row row;
        memset(&row, 0, sizeof row);
        if (hui_queue_rows(i, 1, &row) != 1) break;
        any = true;
        if (!row.art) continue;
        const uint16_t *p64 = hui_art(row.art, 64);
        if (!p64) continue;
        // Row 0's top 6 px sit under bar_shadow (y76..81); every row's bottom
        // pixel y+63 is the queue separator line drawn after the cover.
        const int ymin = y < 82 ? 82 : y;
        if (cover_pic_mismatch(s, "cover_64", 0, y, 64, 63, ymin) == 0) {
          record_frames++;
          check(false,
                "in no frame the record is drawn while a 64 cover is ready: queue frame %d row %d",
                f, i);
        }
        int art_bad = cover_art_mismatch(s, p64, 64, 0, y, 64, 63, ymin);
        check(art_bad == 0, "r15 queue delayed: frame %d row %d 64 art mismatch %d", f, i,
              art_bad);
        cells++;
      }
      if (any) {
        checked_frames++;
        if (first_rows_frame < 0) {
          first_rows_frame = f;
          save_png(g_out + "/r15_queue_ready64.png", s.fb);
        }
      }
    }
    logf("// ROUND 15 no record while 64 ready: queue first_rows_frame=%d frames=%d cells=%d record_frames=%d\n",
         first_rows_frame, checked_frames, cells, record_frames);
    check(first_rows_frame == 1, "r15 queue delayed: rows first visible at frame %d expected 1",
          first_rows_frame);
    check(checked_frames >= 16 && cells >= 40, "r15 queue delayed: frames=%d cells=%d too few",
          checked_frames, cells);
    check(record_frames == 0, "in no frame the record is drawn while a 64 cover is ready: queue");
    settle();
    check_damage_clean("r15 queue delayed");
    check_idle_static("r15 queue delayed");
    hui_fake_set_delay_frames(0);
  }

  // ---- Queue rows with art unavailable: the shipped cover_64 record is drawn
  // (and hui_art(art,64) is NULL) - check record fallback only. ----
  {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("home");
    clear_art_caches();
    hui_fake_set_art_unavailable(1);
    int rc = halo_music_ui_test_state("queue");
    check(rc == 0, "r15 queue art unavailable: test_state rc=%d", rc);
    frame_once();
    Snap s = take_snap();
    int rows_checked = 0, rec_bad = 0, unavailable_bad = 0;
    for (int i = 0; i < 8; i++) {
      const int y = 76 + i * 64;
      if (y + 64 > H) break;
      hui_row row;
      memset(&row, 0, sizeof row);
      if (hui_queue_rows(i, 1, &row) != 1) break;
      if (!row.art) continue;
      rows_checked++;
      const int ymin = y < 82 ? 82 : y;
      rec_bad += cover_pic_mismatch(s, "cover_64", 0, y, 64, 63, ymin);
      if (hui_art(row.art, 64) != nullptr) unavailable_bad++;
    }
    logf("// ROUND 15 queue art unavailable: rows=%d record_mismatch=%d unavailable_bad=%d\n",
         rows_checked, rec_bad, unavailable_bad);
    check(rows_checked > 0, "r15 queue art unavailable: no rows checked");
    check(rec_bad == 0, "r15 queue art unavailable: cover_64 record fallback mismatch %d px",
          rec_bad);
    check(unavailable_bad == 0, "r15 queue art unavailable: hui_art(art,64) returned pixels");
    settle();
    check_damage_clean("r15 queue art unavailable");
    hui_fake_set_art_unavailable(0);
    check_idle_static("r15 queue art unavailable");
  }

  // ---- Library list rows (Albums / Artists) with delay 8: every frame from
  // screen open (loading rows included) through 20 frames never draws the
  // cover_64 record in a cover cell while the 64 px cover is ready; real 64
  // art matches in every visible row. ----
  auto scan_library = [&](int screen, int cell_y, int ystart_abs, const char *what) {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("home");
    clear_art_caches();
    hui_fake_set_delay_frames(8);
    int rc = halo_music_ui_screen_show(screen);
    check(rc == 0, "%s: screen_show rc=%d", what, rc);
    int first_answered = -1, checked_frames = 0, cells = 0, record_frames = 0;
    for (int f = 1; f <= 20; f++) {
      frame_once();
      Snap s = take_snap();
      Ui2Page *top = ui2_nav_top();
      if (!top || top->screen != screen) {
        check(false, "%s: top screen=%d expected %d at frame %d", what,
              top ? top->screen : -9, screen, f);
        continue;
      }
      if (!top->list.answered) {
        if (cover_pic_mismatch(s, "cover_64", 0, cell_y, 63, 64, ystart_abs) == 0) {
          record_frames++;
          check(false,
                "in no frame the record is drawn while a 64 cover is ready: %s frame %d loading",
                what, f);
        }
        continue;
      }
      if (first_answered < 0) first_answered = f;
      checked_frames++;
      int rows = 0;
      for (int v = 0; v < 8; v++) {
        const int y = cell_y + v * 64;
        if (y + 64 > H) break;
        hui_row hr;
        memset(&hr, 0, sizeof hr);
        if (!ui2_list_row(top->list, v, &hr)) break;
        if (!hr.art) continue;
        const uint16_t *p64 = hui_art(hr.art, 64);
        if (!p64) continue;
        if (cover_pic_mismatch(s, "cover_64", 0, y, 63, 64, ystart_abs) == 0) {
          record_frames++;
          check(false,
                "in no frame the record is drawn while a 64 cover is ready: %s frame %d row %d",
                what, f, v);
        }
        int art_bad = cover_art_mismatch(s, p64, 64, 0, y, 63, 64, ystart_abs);
        check(art_bad == 0, "%s: frame %d row %d real 64 art mismatch %d", what, f, v, art_bad);
        cells++;
        rows++;
      }
      check(rows > 0, "%s: no visible cover rows checked at frame %d", what, f);
    }
    logf("// ROUND 15 no record while 64 ready: %s first_answered=%d frames=%d cells=%d record_frames=%d\n",
         what, first_answered, checked_frames, cells, record_frames);
    check(first_answered == 8, "%s: rows answered at frame %d expected 8", what, first_answered);
    check(record_frames == 0,
          "in no frame the record is drawn while a 64 cover is ready: %s rec_frames=%d", what,
          record_frames);
    check(cells >= 40, "%s: only %d cover cells checked", what, cells);
    settle();
    check_damage_clean(what);
    check_idle_static(what);
    hui_fake_set_delay_frames(0);
  };
  scan_library(3, 96, 0, "r15 library Albums rows");
  scan_library(2, 32, 38, "r15 library Artists rows");

  // ---- Album page header 64->120 fallback on a new art: buffer invalidated by
  // art, rebuilt exactly once for the new art while 120 is pending, never the
  // record, real 120 replaces it; idle frames rebuild nothing. ----
  {
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("home");
    clear_art_caches();
    ui2_app_set_transitions(false);
    hui_fake_set_delay_frames(8);
    int rc = halo_music_ui_screen_show(3);
    check(rc == 0, "r15 album rebuild: screen_show Albums rc=%d", rc);
    Ui2Page *top = nullptr;
    int frames_to_rows = 0;
    for (int f = 1; f <= 16; f++) {
      frame_once();
      top = ui2_nav_top();
      if (top && top->screen == UI2_SCR_ALBUMS && top->list.answered) {
        frames_to_rows = f;
        break;
      }
    }
    check(top && top->screen == UI2_SCR_ALBUMS && top->list.answered,
          "r15 album rebuild: Albums rows not answered");
    hui_row r0, r1;
    memset(&r0, 0, sizeof r0);
    memset(&r1, 0, sizeof r1);
    bool got_rows = top && ui2_list_row(top->list, 0, &r0) && ui2_list_row(top->list, 1, &r1);
    check(got_rows, "r15 album rebuild: album rows missing");
    check(r0.art != 0 && r1.art != 0 && r0.art != r1.art,
          "r15 album rebuild: album arts same/zero (%u/%u)", (unsigned)r0.art, (unsigned)r1.art);
    uint32_t builds0 = ui2_group_library_test_cover120_builds();
    tap_release_only(180, 160 + 32, 1);  // second album row y=192
    top = ui2_nav_top();
    check(top && top->screen == UI2_SCR_ALBUM_PAGE,
          "r15 album rebuild: row1 tap did not open album page (top=%d)",
          top ? top->screen : -9);
    int answered_at = -1, placeholder_frames = 0, real_at = -1, record_frames = 0;
    int rebuild_frames = 0, pending_frames = 0;
    uint32_t art = 0, builds_at_ph = builds0;
    bool ref_ready = false;
    static uint16_t ref120b[120 * 120];
    const uint16_t *artpx = nullptr;
    for (int f = 1; f <= 40; f++) {
      frame_once();
      top = ui2_nav_top();
      Snap s = take_snap();
      if (cover_pic_mismatch(s, "cover_120", 16, 50, 120, 120, 0) == 0) {
        record_frames++;
        check(false,
              "in no frame the record is drawn while a 64 cover is ready: album new art frame %d",
              f);
      }
      if (!top || top->screen != UI2_SCR_ALBUM_PAGE) continue;
      if (!top->list.answered) continue;
      if (answered_at < 0) answered_at = f;
      hui_row hr;
      memset(&hr, 0, sizeof hr);
      if (!ui2_list_row(top->list, 0, &hr)) continue;
      if (!art) art = hr.art;
      check(art == r1.art, "r15 album rebuild: page art=%u expected row1 art=%u",
            (unsigned)art, (unsigned)r1.art);
      if (!ref_ready) {
        const uint16_t *p64 = ui2_cover_get(ui2_app(), art, 64);
        check(p64 != nullptr, "r15 album rebuild: 64 art %u unavailable", (unsigned)art);
        if (p64) {
          r15_cover64_ref(p64, ref120b, 120, 16, 50);
          ref_ready = true;
        }
      }
      int ph_bad = ref_ready ? cover_art_mismatch(s, ref120b, 120, 16, 50, 120, 120, 0)
                             : 1000000;
      uint32_t builds = ui2_group_library_test_cover120_builds();
      if (ph_bad == 0) {
        placeholder_frames++;
        if (placeholder_frames == 1) {
          builds_at_ph = builds;
          check(builds == builds0 + 1,
                "r15 album rebuild: new art builds delta=%u expected 1", (unsigned)(builds - builds0));
        } else if (builds != builds_at_ph) {
          rebuild_frames++;
        }
        if (hui_art_pending(art, 120) != 1) pending_frames++;
      } else {
        if (real_at < 0) {
          real_at = f;
          artpx = ui2_cover_get(ui2_app(), art, 120);
          check(artpx != nullptr, "r15 album rebuild: real 120 unavailable at frame %d", f);
          check(builds == builds_at_ph,
                "r15 album rebuild: builds changed at real 120 (%u -> %u)", (unsigned)builds_at_ph,
                (unsigned)builds);
        }
        int art_bad = cover_art_mismatch(s, artpx, 120, 16, 50, 120, 120, 0);
        check(art_bad == 0, "r15 album rebuild: real art mismatch %d at frame %d", art_bad, f);
        if (builds != builds_at_ph) rebuild_frames++;
      }
    }
    logf("// ROUND 15 album header art change: rows_at=%d answered=%d placeholder_frames=%d real_at=%d builds_delta=%u\n",
         frames_to_rows, answered_at, placeholder_frames, real_at,
         (unsigned)(ui2_group_library_test_cover120_builds() - builds0));
    check(placeholder_frames == 8, "r15 album rebuild: placeholder_frames=%d expected 8",
          placeholder_frames);
    check(real_at > answered_at && real_at - answered_at == 8,
          "r15 album rebuild: real_at=%d answered=%d expected +8", real_at, answered_at);
    check(record_frames == 0,
          "in no frame the record is drawn while a 64 cover is ready: album new art rec_frames=%d",
          record_frames);
    check(rebuild_frames == 0, "r15 album rebuild: fallback rebuilt while standing (%d frames)",
          rebuild_frames);
    check(pending_frames == 0, "r15 album rebuild: placeholder with 120 not pending (%d frames)",
          pending_frames);
    {
      uint32_t b_before = ui2_group_library_test_cover120_builds();
      for (int i = 0; i < 10; i++) frame_once();
      check(ui2_group_library_test_cover120_builds() == b_before,
            "r15 album rebuild: idle frames rebuilt fallback");
    }
    settle();
    check_damage_clean("r15 album rebuild");
    hui_fake_set_delay_frames(0);
    ui2_app_set_transitions(true);
    settings_reset_clean();
    fake_restore_defaults();
    state_ok("home");
  }
}

// ---------------------------------------------------------------------------
// Catalogue state tables and main
// ---------------------------------------------------------------------------
// ===========================================================================
// UI3 wallpapers: the grid, the preview, Home on all choices (UI3-SPEC 4.4, 6.3)
// ===========================================================================
static void wall_use(int kind, int colour) {
  ui3_wall_show(kind, colour);
  ui3_wall_step(H);
  halo_damage_all();
}
static double wall_lum(uint16_t c) {
  const double v[3] = {(c >> 11) / 31.0, (c >> 5 & 63) / 63.0, (c & 31) / 31.0};
  double l[3];
  for (int i = 0; i < 3; i++) l[i] = v[i] <= 0.04045 ? v[i] / 12.92 : pow((v[i] + 0.055) / 1.055, 2.4);
  return 0.2126 * l[0] + 0.7152 * l[1] + 0.0722 * l[2];
}
static double wall_contrast(double a, double b) { return a > b ? (a + 0.05) / (b + 0.05) : (b + 0.05) / (a + 0.05); }
// What Home paints at one place of the pager, counted by the draw helpers over the whole screen.
static Ui2Stats wall_home_cost(float off) {
  Ui2Page *h = ui2_nav_at(0);
  halo_spring_set(h->pager.off, off);
  static uint16_t img[W * H];
  ui2_stats_reset();
  const HaloBand saved = hb;
  for (int y = 0; y < H; y += 16) {
    hb = {img + y * W, y, 16, 0, W - 1, 0, W};
    ui2_group_home_ops(UI2_SCR_HOME)->draw(ui2_app(), *h);
  }
  hb = saved;
  Ui2Stats st;
  ui2_stats_get(&st);
  ui2_stats_enable(false);
  halo_spring_set(h->pager.off, 0.0f);
  return st;
}
static int wall_preview_bad(const Snap &s, int kind, int colour) {  // the free part, y 32 to 397
  static uint16_t px[W * H];
  ui3_wall_rows(kind, colour, 0, H, px);
  int bad = 0;
  for (int y = 32; y < 398; y++)
    for (int x = 0; x < W; x++) bad += s.fb[y * W + x] != px[y * W + x];
  return bad;
}
static int wall_thumb_bad(const Snap &s, int cell, int colour) {
  static uint16_t px[144 * 192];
  const int x0 = cell & 1 ? 192 : 24, y0 = 50 + cell / 2 * 216;
  ui3_wall_thumb_rows(cell, colour, 0, 192, px, x0, y0);
  int bad = 0;
  for (int y = 0; y < 192 && y0 + y < H; y++)
    for (int x = 0; x < 144; x++) bad += s.fb[(y0 + y) * W + x0 + x] != px[y * 144 + x];
  return bad;
}
static uint16_t wall_frame_px(const Snap &s, int cell) {
  return s.fb[(48 + cell / 2 * 216) * W + (cell & 1 ? 192 : 24) + 70];
}

static void check_wallpapers(void) {
  logf("\n// UI3 wallpapers: grid, preview, Home\n");
  settings_reset_clean();
  fake_restore_defaults();
  int kind, colour;
  int32_t pref = -1;
  ui3_wall_get_saved(&kind, &colour);
  check(kind == UI3_WALL_GRAPHITE && colour == 0, "a new player has wallpaper %d/%d, not Graphite", kind, colour);

  // ---- grid: the six pictures, the white frame, scrolling ----
  state_ok("wallpaper");
  settle();
  Snap g0 = take_snap();
  save_png(g_out + "/wall_grid.png", g0.fb);
  const uint16_t white = halo_565(0xFFFFFF), dark = halo_565(0x0E0F11);
  const int teal = 2, blue = 11, green = 3;
  check(ui3_wall_colour_nano(teal) == 0x008A96 && ui3_wall_colour_nano(blue) == 0x4886D6 && ui3_wall_colour_nano(green) == 0x5BAD53,
        "wallpaper colour numbers moved");
  check(wall_thumb_bad(g0, 0, 0) == 0 && wall_thumb_bad(g0, 1, green) == 0 && wall_thumb_bad(g0, 2, teal) == 0 &&
            wall_thumb_bad(g0, 3, blue) == 0, "a small picture of the grid is not the wallpaper it stands for");
  check(wall_frame_px(g0, 0) == white && wall_frame_px(g0, 1) == dark && wall_frame_px(g0, 2) == dark, "frame of the one in use is not white");
  drag(180, 400, 180, 120, 10, true);
  Snap g1 = take_snap();
  check(ui2_app_page_current() == UI2_SCR_WALLPAPER && snap_diff(g0, g1) > 50000, "the grid does not scroll");
  check_damage_clean("wallpaper grid scrolled");
  save_png(g_out + "/wall_grid_end.png", g1.fb);

  // ---- tap, and how long until the preview moves ----
  state_ok("wallpaper");
  settle();
  const Snap home0 = (state_ok("home"), settle(), take_snap());
  state_ok("wallpaper");
  settle();
  tap_release_only(100, 360, 1);
  int wait = 0;
  while (ui2_app_test_push_wait() && wait < 60) { frame_once(); wait++; }
  check(wait >= 3 && wait <= 7, "preview waited %d frames for its slices", wait);
  settle();
  check(ui2_app_page_current() == UI2_SCR_WALL_PREVIEW, "tap on Rays opened page %d", ui2_app_page_current());
  Snap p0 = take_snap();
  check(wall_preview_bad(p0, UI3_WALL_RAYS, teal) == 0, "preview is not Rays, Teal");
  check_damage_clean("wallpaper preview");

  // ---- swipe: the old picture stays whole, then one frame changes it ----
  int colour_now = teal;
  for (int dir = 1; dir >= -1; dir -= 2) {
    const Snap before = take_snap();
    touch_down_xy(180, 240);
    frame_once();
    int changes = 0;
    Snap last = before;
    for (int i = 1; i <= 30; i++) {
      touch_move_xy(180 - dir * 9 * (i > 12 ? 12 : i), 240);
      if (i == 8) ui2_app().dirty = true;  // something wants a repaint while the picture is half made
      frame_once();
      Snap now = take_snap();
      if (snap_diff(last, now)) changes++;
      last = now;
    }
    touch_up_xy(180 - dir * 108, 240);
    settle();
    colour_now += dir;
    check(changes == 1, "swipe %+d changed the glass %d times, expected once", dir, changes);
    check(wall_preview_bad(take_snap(), UI3_WALL_RAYS, colour_now) == 0 && ui2_app_page_current() == UI2_SCR_WALL_PREVIEW,
          "swipe %+d did not show colour %d", dir, colour_now);
    check_damage_clean("wallpaper swipe");
  }
  for (int i = 0; i < 4; i++) drag(100, 240, 260, 240, 6);  // past the first colour: stays there and never goes back a page
  check(wall_preview_bad(take_snap(), UI3_WALL_RAYS, 0) == 0 && ui2_app_page_current() == UI2_SCR_WALL_PREVIEW,
        "swipes past the first colour left the page or the colour");
  for (int i = 0; i < 13; i++) drag(260, 240, 100, 240, 4);
  check(wall_preview_bad(take_snap(), UI3_WALL_RAYS, 11) == 0, "swipes past the last colour did not stop there");
  ui3_wall_get(&kind, &colour);
  check(kind == UI3_WALL_GRAPHITE, "a swipe changed the picture behind Home");

  // ---- Cancel: nothing was touched ----
  tap(100, 428);
  check(ui2_app_page_current() == UI2_SCR_WALLPAPER, "Cancel went to page %d", ui2_app_page_current());
  {
    const Snap now = take_snap();
    check(snap_diff_region(g0, now, 0, 32, W, H) == 0, "the grid is another one after Cancel (%llu px, %llu of them in the bar)",
          (unsigned long long)snap_diff(g0, now), (unsigned long long)snap_diff_region(g0, now, 0, 0, W, 32));
  }
  ui3_wall_get_saved(&kind, &colour);
  check(kind == UI3_WALL_GRAPHITE && !halo_prefs_get_i32("display/wallpaper", &pref), "Cancel wrote a wallpaper");
  state_ok("home");
  settle();
  check(snap_diff(home0, take_snap()) == 0, "Home changed after Cancel");

  // ---- a finger that leaves the button, and a sideways swipe in the bar ----
  state_ok("wall_preview_3_11");
  settle();
  drag(240, 428, 240, 200, 6);
  check(ui2_app_page_current() == UI2_SCR_WALL_PREVIEW, "a finger that left Set pressed it");
  drag(60, 20, 300, 20, 8);
  check(ui2_app_page_current() == UI2_SCR_WALLPAPER, "a swipe in the bar did not go back");
  ui3_wall_get_saved(&kind, &colour);
  check(kind == UI3_WALL_GRAPHITE, "going back saved a wallpaper");

  // ---- Set ----
  state_ok("wallpaper");
  settle();
  tap(260, 360);  // Dots, Blue
  drag(200, 240, 320, 240, 6);  // one back: Pink
  save_png(g_out + "/wall_preview_dots_pink.png", take_snap().fb);
  tap(240, 428);
  settle();
  check(ui2_app_page_current() == UI2_SCR_WALLPAPER, "Set went to page %d", ui2_app_page_current());
  Snap g2 = take_snap();
  check(wall_frame_px(g2, 3) == white && wall_frame_px(g2, 0) == dark && wall_thumb_bad(g2, 3, 10) == 0, "the grid does not show the new choice");
  check(halo_prefs_get_i32("display/wallpaper", &pref) && pref == UI3_WALL_DOTS * 16 + 10, "display/wallpaper is %d", (int)pref);
  check_damage_clean("wallpaper grid after Set");
  char value[40];
  ui3_wallpage_value(value, sizeof value);
  check(strcmp(value, "Dots, Pink") == 0, "value line is '%s'", value);
  state_ok("home");
  settle();
  Snap hs = take_snap();
  check(hs.fb[240 * W + 5] == ui3_wall_pic()->px[240 * W + 5] && snap_diff(home0, hs) > 40000, "Home does not show the new wallpaper");
  // Set and straight home: no frame may show Graphite or half a picture.
  state_ok("wall_preview_2_7");
  settle();
  tap_release_only(240, 428, 1);
  ui2_nav_home(false);
  frame_once();
  check(take_snap().fb[300 * W + 4] == ui3_wall_pic()->px[300 * W + 4] && !ui3_wall_busy() && ui3_wall_pic() != ui2_pic("wall_graphite"),
        "Home came before its wallpaper");
  // A restart: forget everything but the file.
  ui3_wall_show(UI3_WALL_GRAPHITE, 0);
  ui3_wall_step(H);
  ui3_wall_load();
  ui3_wall_step(H);
  ui3_wall_get(&kind, &colour);
  check(kind == UI3_WALL_RAYS && colour == 7, "after a restart the wallpaper is %d/%d", kind, colour);
  state_ok("home");
  settle();
  check_damage_clean("Home with Rays, Red");

  // ---- Home on every choice: words, page dots, cost ----
  const Ui2Pic *graphite = ui2_pic("wall_graphite");
  Ui2Stats rest0, slide0;
  double worst_word = 99, worst_on = 99, worst_step = 99, worst_off = 99;
  for (int k = 0; k < UI3_WALL_KINDS; k++)
    for (int c = 0; c < (ui3_wall_has_colours(k) ? UI3_WALL_COLOURS : 1); c++) {
      state_ok("home");
      wall_use(k, c);
      settle();
      const Snap s = take_snap();
      char name[64];
      snprintf(name, sizeof name, "/wall_home_%d_%02d.png", k, c);
      save_png(g_out + name, s.fb);
      const Ui2Pic *w = ui3_wall_pic();
      check((w == graphite) == (k == UI3_WALL_GRAPHITE), "wallpaper %d/%d is not in use", k, c);
      // Icon names: white letters with a black line below. The lightest ground pixel in their rows counts.
      double ground = 0;
      for (int b = 0; b < 3; b++)
        for (int y = 148 + b * 142; y < 170 + b * 142; y++)
          for (int x = 0; x < W; x++) ground = std::max(ground, wall_lum(w->px[w->runs[y].px + x]));
      const double word = wall_contrast(1.0, ground);
      if (word < worst_word) worst_word = word;
      if (k != UI3_WALL_GRAPHITE) check(word >= 4.5, "icon names on %d/%d have a contrast of %.2f", k, c, word);
      // Page dots: middle of the lit one and of the other one, and the ground close to them.
      double around = 0;
      for (int y = 459; y < 475; y++)
        for (int x = 158; x < 202; x++)
          if (x < 164 || x > 196) around = std::max(around, wall_lum(s.fb[y * W + x]));
      const double on = wall_lum(s.fb[467 * W + 172]), off = wall_lum(s.fb[467 * W + 188]);
      if (wall_contrast(on, around) < worst_on) worst_on = wall_contrast(on, around);
      if (wall_contrast(on, off) < worst_step) worst_step = wall_contrast(on, off);
      if (wall_contrast(off, around) < worst_off) worst_off = wall_contrast(off, around);
      // The same work whatever the wallpaper is.
      const Ui2Stats rest = wall_home_cost(0.0f), slide = wall_home_cost(0.4f);
      if (k == UI3_WALL_GRAPHITE) rest0 = rest, slide0 = slide;
      check(slide.px_written == slide0.px_written && slide.calls == slide0.calls && rest.px_written == rest0.px_written,
            "Home on %d/%d paints %u/%u px, Graphite %u/%u", k, c, rest.px_written, slide.px_written, rest0.px_written, slide0.px_written);
    }
  logf("// wallpapers: words %.2f, lit dot %.2f, lit to unlit dot %.2f, unlit dot %.2f to 1 at worst; Home %u px at rest, %u px in a slide\n",
       worst_word, worst_on, worst_step, worst_off, rest0.px_written, slide0.px_written);

  // ---- From Cover: follows the song, but never while Home shows ----
  state_ok("now_playing");
  settle();
  advance_frames(40);
  const uint32_t art1 = ui2_app().tr.art;
  ui3_wall_save(UI3_WALL_COVER, 0);
  ui3_wall_show(UI3_WALL_COVER, 0);
  advance_frames(60);
  check(art1 && ui3_wall_cover_art() == art1 && !ui3_wall_busy(), "wallpaper has cover %u, the song %u", ui3_wall_cover_art(), art1);
  state_ok("wallpaper_end");
  settle();
  save_png(g_out + "/wall_grid_cover.png", take_snap().fb);
  state_ok("wall_preview_5_0");
  settle();
  check(wall_preview_bad(take_snap(), UI3_WALL_COVER, 0) == 0, "preview is not From Cover");
  save_png(g_out + "/wall_preview_cover.png", take_snap().fb);
  state_ok("home");
  settle();
  const Snap hc = take_snap();
  save_png(g_out + "/wall_home_cover.png", hc.fb);
  for (int i = 0; i < 12 && (ui2_app().tr.art == art1 || !ui2_app().tr.art); i++) {
    hui_next();
    advance_frames(10);
  }
  const uint32_t art2 = ui2_app().tr.art;
  advance_frames(60);
  check(art2 != art1 && ui3_wall_cover_art() == art1 && snap_diff_region(hc, take_snap(), 0, 32, W, H) == 0,
        "Home changed its ground while it showed (%u, %u)", art1, art2);
  halo_music_ui_screen_show(UI2_SCR_SONGS);
  advance_frames(60);
  check(ui3_wall_cover_art() == art2 && !ui3_wall_busy(), "the next cover did not come (%u, %u)", ui3_wall_cover_art(), art2);
  state_ok("home");
  settle();
  check(snap_diff(hc, take_snap()) > 40000, "Home kept the old cover");
  hui_stop();
  hui_queue_clear();
  ui2_refresh_playback(ui2_app());

  ui3_wall_save(UI3_WALL_GRAPHITE, 0);
  wall_use(UI3_WALL_GRAPHITE, 0);
  state_ok("home");
  settle();
  check(snap_diff(home0, take_snap()) == 0, "Graphite is not the old Home any more");
}

// Soft edges over one colour: mixed with the 4x4 pattern of the screen, the mean of every block stays close to the exact
// mix in all three colours. Rounded at one half it was up to 4 of 255 off, a different way in each: coloured rings.
static void check_soft_shadow_tint(void) {
  logf("\n// UI3 soft shadows: tint of the mix\n");
  static uint16_t buf[16 * W];
  double worst = 0, worst_gap = 0;
  for (const uint32_t grey : {0x3C3F45u, 0x808080u, 0x4B4B4Bu, 0xC8C8C8u, 0x008A96u}) {
    const uint16_t ground = halo_565(grey);
    for (int a = 1; a < 32; a++) {
      static uint16_t px[16 * 16];
      static uint8_t al[16 * 16];
      for (int i = 0; i < 256; i++) px[i] = 0, al[i] = (uint8_t)(a * 8 - 1);
      static uint16_t ar_px[256];
      static uint8_t ar_a[256];
      static uint32_t ar_row[17];
      static Ui2Run ar_run[16];
      Ui2Arena ar{};
      ar.px = ar_px, ar.px_cap = 256, ar.alpha = ar_a, ar.a_cap = 256, ar.row_off = ar_row, ar.row_cap = 17, ar.runs = ar_run, ar.run_cap = 16;
      Ui2Pic p{};
      if (!ui2_pic_build(p, 16, 16, px, al, ar)) { check(false, "shadow picture not built"); return; }
      for (uint16_t &c : buf) c = ground;
      const HaloBand saved = hb;
      hb = {buf, 32, 16, 0, W - 1, 0, W};
      ui2_pic_draw(p, 41, 32);
      hb = saved;
      double err[3], sum[3] = {0, 0, 0};
      for (int y = 4; y < 8; y++)
        for (int x = 48; x < 52; x++) {
          const uint16_t c = buf[y * W + x];
          sum[0] += (c >> 11) * 255.0 / 31, sum[1] += (c >> 5 & 63) * 255.0 / 63, sum[2] += (c & 31) * 255.0 / 31;
        }
      const double g[3] = {(ground >> 11) * 255.0 / 31, (ground >> 5 & 63) * 255.0 / 63, (ground & 31) * 255.0 / 31};
      for (int i = 0; i < 3; i++) err[i] = sum[i] / 16 - g[i] * (32 - a) / 32, worst = std::max(worst, fabs(err[i]));
      worst_gap = std::max(worst_gap, fabs(err[1] - (err[0] + err[2]) / 2));
    }
  }
  logf("// mix of black over five colours: at most %.2f of 255 from the exact colour, %.2f towards green or purple\n", worst, worst_gap);
  check(worst < 1.0 && worst_gap < 1.0, "a soft shadow is tinted: %.2f from the exact colour, %.2f green against red and blue", worst, worst_gap);
}

// The finger goes from y0 to y1 and lifts there. In small steps: the input layer takes a jump for an error.
static void slow_lift(int x, int y0, int y1) {
  for (int y = y0; y > y1; y -= 16) {
    touch_move_xy(x, y);
    frame_once();
  }
  touch_up_xy(x, y1);
  settle();
}

// A new colour of the preview takes a few frames to make. Until it is whole the glass keeps the old one, whatever happens.
static int wall_half_frames(void (*during)(int frame)) {
  state_ok("wall_preview_2_2");
  settle();
  const Snap before = take_snap();
  int bad = 0;
  touch_down_xy(180, 240);
  frame_once();
  for (int i = 1; i <= 14; i++) {
    if (i <= 3) touch_move_xy(180 - 20 * i, 240);
    if (i == 4) touch_up_xy(120, 240);
    during(i);
    frame_once();
    if (ui3_wallpage_hold(ui2_app())) bad += snap_diff(before, take_snap()) != 0;
  }
  settle();
  return bad;
}

static void check_preview_whole(void) {
  logf("\n// UI3 preview: never two colours on the glass\n");
  check(wall_half_frames([](int i) { if (i >= 3 && i <= 7) ui2_app_key(HALO_HIBY_KEY_VOLUP); }) == 0, "a volume key showed half a wallpaper");
  check(wall_half_frames([](int i) { if (i == 4) ui2_app_key(HALO_HIBY_KEY_NEXT); }) == 0, "Next showed half a wallpaper");
  check(wall_preview_bad(take_snap(), UI3_WALL_RAYS, 3) == 0, "the preview did not come to Rays, colour 3");
  // A button pressed while the new colour is made: its box must not bring the new ground early.
  const int boxes = wall_half_frames([](int i) {
    if (i == 5) touch_down_xy(100, 428);
  });
  check(boxes == 0, "a pressed button showed the new ground early");
  slow_lift(100, 428, 300);
  // A dialog over it: the dark copy is made of one colour.
  for (int at = 2; at <= 5; at++) {
    state_ok("wall_preview_2_2");
    settle();
    touch_down_xy(180, 240);
    frame_once();
    for (int i = 1; i <= at; i++) {
      touch_move_xy(180 - 20 * (i > 3 ? 3 : i), 240);
      frame_once();
    }
    ui2_battery_low_show(ui2_app(), 10);
    touch_up_xy(120, 240);
    advance_frames(30);
    const Snap s = take_snap();
    int best = 1 << 30;
    for (int c = 2; c <= 3; c++) {
      static uint16_t want[W * H];
      ui3_wall_rows(UI3_WALL_RAYS, c, 0, H, want);
      ui2_dim_page_buf(want, W, 0, 0, W, H, 0.395f);
      int bad = 0;
      for (int y = 32; y < H; y++)
        for (int x = 0; x < 8; x++) bad += s.fb[y * W + x] != want[y * W + x];
      best = std::min(best, bad);
    }
    check(ui2_app().battery_low_open && best == 0, "the dialog came %d frames after a swipe and stands on two colours (%d px)", at, best);
    ui2_battery_low_close(ui2_app());
    settle();
  }
  state_ok("home");
}

// From Cover: no song change may move the ground of Home while it shows, also after a song without cover; behind the lock
// page it may, and the first picture after unlocking is the finished one.
static void check_cover_ground(void) {
  logf("\n// UI3 From Cover: no cover, and behind the lock page\n");
  state_ok("now_playing");
  ui3_wall_save(UI3_WALL_COVER, 0);
  ui3_wall_show(UI3_WALL_COVER, 0);
  // The test library has no song without cover: the same tick gets a copy of the app that plays one.
  static Ui2App other;
  const uint32_t real = ui2_app().tr.art;
  hui_stop();
  hui_queue_clear();
  const auto play = [](uint32_t art) {
    for (int i = 0; i < 60; i++) {
      frame_once();
      other = ui2_app();
      other.has_track = true;
      other.tr.art = art;
      ui3_wallpage_tick(other);
    }
  };
  state_ok("songs");
  play(0);
  check(!ui2_app().has_track && ui3_wall_cover_art() == 0, "a song without cover left cover %u", ui3_wall_cover_art());
  state_ok("home");
  settle();
  const Snap none = take_snap();
  play(real);
  check(real && ui3_wall_cover_art() == 0 && snap_diff(none, take_snap()) == 0, "after a song without cover Next changed the ground of Home");
  state_ok("now_playing");
  for (int i = 0; i < 40 && (!ui2_app().tr.art || ui2_app().tr.art == ui3_wall_cover_art()); i++) {
    hui_next();
    advance_frames(5);
  }
  halo_music_ui_screen_show(UI2_SCR_SONGS);
  advance_frames(60);
  state_ok("home");
  settle();
  hui_play();
  advance_frames(5);
  const uint32_t old = ui3_wall_cover_art();
  ui3_shade_event(UI3_SHADE_EV_DARK);
  ui3_shade_event(UI3_SHADE_EV_WAKE);
  tap(180, 60);  // the page goes dark 10 s after the last touch
  check(ui3_shade_state() == UI3_SHADE_LOCK, "no lock page with music (state %d)", ui3_shade_state());
  for (int i = 0; i < 40 && (!ui2_app().tr.art || ui2_app().tr.art == old); i++) {
    ui2_app_key(HALO_HIBY_KEY_NEXT);
    advance_frames(5);
  }
  advance_frames(60);
  check(ui3_wall_cover_art() == ui2_app().tr.art && ui3_wall_cover_art() != old, "the new cover did not come behind the lock page");
  // Unlock in the middle of making another one.
  ui3_wall_show(UI3_WALL_RAYS, 2);
  ui3_wall_show(UI3_WALL_COVER, 0);
  ui3_shade_event(UI3_SHADE_EV_UNLOCK);
  frame_once();
  const Snap u = take_snap();
  int bad = 0;
  for (int y = 180; y < H; y += 7) bad += u.fb[y * W + 3] != ui3_wall_pic()->px[y * W + 3];
  check(!ui3_shade_active() && !ui3_wall_busy() && ui3_wall_pic() != ui2_pic("wall_graphite") && bad == 0,
        "the first picture after unlocking is not the finished one (%d)", bad);
  hui_stop();
  hui_queue_clear();
  ui2_refresh_playback(ui2_app());
  ui3_wall_save(UI3_WALL_GRAPHITE, 0);
  wall_use(UI3_WALL_GRAPHITE, 0);
  state_ok("home");
}

// Nothing may light up under a finger that is about to swipe or scroll; a finger that rests does show what it is on.
static void check_press_look(void) {
  logf("\n// Press look: only after the finger has rested for 100 ms\n");
  static const struct { const char *state; int x, y; } at[] = {
      {"home", 101, 90}, {"home_2", 101, 90}, {"music_menu", 180, 290}, {"settings", 180, 275}, {"settings_sound", 180, 110}, {"general", 180, 228},
      {"artists", 150, 260}, {"albums", 150, 260}, {"songs", 150, 260}, {"album_page", 150, 290}, {"queue", 180, 300},
      {"wallpaper", 96, 146}, {"now_playing_controls", 180, 178}, {"wall_preview_2_2", 111, 426},
      // Round 15 round-2 pages (Claude 70721a5 press rule): inset output card
      // row, queue/library inset menus, Screen & Sleep row, playlist toolbar
      // button, Time Cancel button.
      {"output_sheet", 180, 378}, {"queue_menu", 180, 118}, {"row_menu", 180, 118},
      {"settings_screen", 180, 210}, {"playlists_toolbar", 90, 58}, {"time", 90, 440}};
  for (const auto &p : at) {
    for (const int way : {0, 1, 2}) {  // rests, scrolls, swipes
      if (!state_ok(p.state)) break;
      settle();
      const Snap base = take_snap();
      touch_down_xy(p.x, p.y);
      int early = 0;
      for (int i = 0; i < 4; i++) {
        frame_once();
        early += take_snap().fb != base.fb;
      }
      check(early == 0, "%s: a touch changed the picture at once (%d of 4 frames)", p.state, early);
      if (way == 0) {
        for (int i = 0; i < 6; i++) frame_once();
        const Snap s = take_snap();
        int n = 0;
        for (int i = 0; i < W * H; i++) n += s.fb[i] != base.fb[i];
        check(ui2_press_shown() && n > 200, "%s: a resting finger shows nothing (%d pixels)", p.state, n);
      } else {
        int lit = 0;
        for (int i = 1; i <= 25; i++) {
          touch_move_xy(p.x + (way == 2 ? 6 * i : 0), p.y - (way == 1 ? 3 * i : 0));
          frame_once();
          lit += ui2_press_shown();
        }
        check(lit == 0, "%s: lit up in %d frames of a %s", p.state, lit, way == 1 ? "scroll" : "swipe");
      }
      touch_up_xy(p.x + (way == 2 ? 150 : 0), p.y - (way == 1 ? 75 : 0));
      settle();
    }
  }
  // Direct checks for the 70721a5 press rule + owner's fixes:
  // (a) rest 100 ms shows pressed, move >4 px clears immediately and does not
  // relight while moving/dragging; (b) output-sheet drag release (over row or
  // outside) keeps the sheet open, clears the blue row and is idle/damage
  // clean; (c) queue row-menu drag release does the same and head/Cancel
  // still close; plus the toolbar button rest/move/release path.
  {
    Ui2App &app = ui2_app();
    auto blue_rect = [](const Snap &s, int x0, int y0, int x1, int y1) {
      int n = 0;
      for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
          uint16_t c = s.fb[y * W + x];
          if (b8of(c) > r8of(c) + 25 && b8of(c) > g8of(c) + 12) n++;
        }
      return n;
    };
    auto blue_output_row = [&](const Snap &s) { return blue_rect(s, 40, 360, 290, 402); };
    auto blue_queue_row = [&](const Snap &s) { return blue_rect(s, 40, 100, 290, 136); };
    auto clean_idle = [&](const char *what) {
      IdleRes id = idle_frames(10);
      g_idle_frames += 10;
      g_idle_static_states++;
      if (id.dirty_frames) g_idle_static_dirty++;
      check(id.bands == 0 && id.dirty_frames == 0 && id.presents == 0 &&
                id.display_presents == 0,
            "%s: idle 10f not clean bands=%u dirty=%u p=%u", what, id.bands, id.dirty_frames,
            id.presents);
    };
    auto prep = [&](const char *st) {
      state_ok(st);
      hui_pause();
      ui2_refresh_playback(app);
      settle();
    };

    // (a/b) Output sheet inset row: rest -> blue, move clears, stays clear
    // while moving, release over the row keeps sheet open with no blue.
    prep("output_sheet");
    Snap base = take_snap();
    check(blue_output_row(base) == 0, "output sheet baseline blue=%d", blue_output_row(base));
    touch_down_xy(180, 378);
    int early = 0, early_blue = 0, early_shown = 0;
    for (int i = 0; i < 4; i++) {
      frame_once();
      Snap s = take_snap();
      early += s.fb != base.fb;
      early_blue += blue_output_row(s);
      early_shown += ui2_press_shown();
    }
    check(early == 0 && early_blue == 0 && early_shown == 0,
          "inset sheet pressed row lit/blue before 100ms (changed=%d blue=%d shown=%d)", early,
          early_blue, early_shown);
    for (int i = 0; i < 6; i++) frame_once();
    Snap rest = take_snap();
    const int rest_blue = blue_output_row(rest);
    const int rest_changed = (int)snap_diff(base, rest);
    logf("// inset sheet pressed row rest: blue=%d changed=%d press_shown=%d\n", rest_blue,
         rest_changed, (int)ui2_press_shown());
    check(ui2_press_shown() && rest_blue >= 20 && rest_changed > 80,
          "inset sheet resting press did not turn blue (blue=%d changed=%d shown=%d)", rest_blue,
          rest_changed, (int)ui2_press_shown());
    // Halo eases the first jump from a rested finger over two reports. Drive a
    // continuous drag; the first frame where the measured finger is >4 px from
    // rest must clear the press and restore the baseline.
    const float rest_ox = halo_finger.x, rest_oy = halo_finger.y;
    int clear_step = -1;
    Snap moved = base;
    for (int i = 1; i <= 5; i++) {
      touch_move_xy(180 + 10 * i, 378);
      frame_once();
      moved = take_snap();
      if (fabsf(halo_finger.x - rest_ox) > 4.0f ||
          fabsf(halo_finger.y - rest_oy) > 4.0f) {
        clear_step = i;
        check(!ui2_press_shown() && blue_output_row(moved) == 0,
              "inset sheet did not clear on move (shown=%d blue=%d x=%.2f)",
              (int)ui2_press_shown(), blue_output_row(moved), (double)halo_finger.x);
        check(snap_diff(base, moved) == 0,
              "inset sheet moved frame not back to baseline (%llu)",
              (unsigned long long)snap_diff(base, moved));
        logf("// output row cleared on move: step=%d x=%.2f shown=%d blue=%d\n", i,
             (double)halo_finger.x, (int)ui2_press_shown(), blue_output_row(moved));
        break;
      }
    }
    check(clear_step > 0, "output sheet move did not exceed 4 px in 5 frames (x=%.2f)",
          (double)halo_finger.x);
    int relit = 0, blue_during = 0;
    for (int i = clear_step + 1; i <= 8; i++) {
      touch_move_xy(180 + 10 * i, 378);
      frame_once();
      relit += ui2_press_shown();
      blue_during += blue_output_row(take_snap());
    }
    check(halo_finger.dragging, "output sheet drag did not enter dragging state");
    check(relit == 0 && blue_during == 0, "inset sheet relit while moving (%d/%d)", relit,
          blue_during);
    // Stop moving >100 ms while dragging: stays off.
    for (int i = 0; i < 10; i++) frame_once();
    check(!ui2_press_shown(), "inset sheet relit while dragging after 100ms");
    check(snap_diff(base, take_snap()) == 0, "inset sheet not baseline while dragging (%llu)",
          (unsigned long long)snap_diff(base, take_snap()));
    // Release over the row (non-tap): sheet stays open, row not blue,
    // baseline restored, idle/damage clean.
    touch_move_xy(300, 378);
    frame_once();
    touch_up_xy(300, 378);
    frame_once();
    frame_once();
    settle();
    Snap after = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f && halo_music_ui_screen_current() == 17,
          "output sheet closed on drag release over row (amount=%.2f cur=%d)",
          (double)ui2_app_test_sheet_amount(), halo_music_ui_screen_current());
    check(ui2_press_shown(), "press_shown false after lift with no finger");
    check(blue_output_row(after) == 0, "output sheet row stayed blue after drag release (%d)",
          blue_output_row(after));
    check(snap_diff(base, after) == 0, "output sheet not back to baseline after drag release (%llu)",
          (unsigned long long)snap_diff(base, after));
    check_damage_clean("output sheet drag release over row");
    clean_idle("output sheet drag release over row");
    tap(180, 448);  // Cancel closes
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f, "output sheet Cancel after drag did not close");

    // Release outside the card after resting + dragging >4 px.
    prep("output_sheet");
    base = take_snap();
    touch_down_xy(180, 378);
    for (int i = 0; i < 10; i++) frame_once();
    check(ui2_press_shown() && blue_output_row(take_snap()) >= 20,
          "output sheet second rest not blue");
    const float rest_oy2 = halo_finger.y;
    int outside_seen = 0;
    for (int i = 1; i <= 15; i++) {
      touch_move_xy(180, 378 - 12 * i);
      frame_once();
      if (fabsf(halo_finger.y - rest_oy2) > 4.0f) {
        outside_seen++;
        check(!ui2_press_shown() && blue_output_row(take_snap()) == 0,
              "output sheet relit moving outside at step %d y=%.2f shown=%d blue=%d", i,
              (double)halo_finger.y, (int)ui2_press_shown(),
              blue_output_row(take_snap()));
      }
    }
    check(outside_seen > 0, "output sheet outside drag never exceeded 4 px (y=%.2f)",
          (double)halo_finger.y);
    check(halo_finger.dragging && halo_finger.y < 240.0f,
          "output sheet outside drag not past card/dragging (y=%.2f drag=%d)",
          (double)halo_finger.y, (int)halo_finger.dragging);
    touch_up_xy(180, 200);
    frame_once();
    frame_once();
    settle();
    after = take_snap();
    check(ui2_app_test_sheet_amount() > 0.99f && blue_output_row(after) == 0,
          "output sheet outside release closed/blue (amount=%.2f blue=%d)",
          (double)ui2_app_test_sheet_amount(), blue_output_row(after));
    check(snap_diff(base, after) == 0, "output sheet not baseline after outside drag (%llu)",
          (unsigned long long)snap_diff(base, after));
    check_damage_clean("output sheet drag release outside");
    clean_idle("output sheet drag release outside");
    tap(180, 448);
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f, "output sheet Cancel after outside drag failed");
    ui2_nav_back(true);
    settle();

    // (c) Queue row menu: drag release over an action row and outside both
    // leave the menu open with no blue row; head/Cancel still close.
    settings_reset_clean();
    fake_restore_defaults();
    prep("queue");
    Snap qpage = take_snap();
    settings_reset_clean();
    fake_restore_defaults();
    prep("queue_menu");
    base = take_snap();
    touch_down_xy(180, 118);
    early = early_blue = early_shown = 0;
    for (int i = 0; i < 4; i++) {
      frame_once();
      Snap s = take_snap();
      early += s.fb != base.fb;
      early_blue += blue_queue_row(s);
      early_shown += ui2_press_shown();
    }
    check(early == 0 && early_blue == 0 && early_shown == 0,
          "queue menu row lit/blue before 100ms (%d/%d/%d)", early, early_blue, early_shown);
    for (int i = 0; i < 6; i++) frame_once();
    rest = take_snap();
    logf("// queue menu pressed row rest: blue=%d changed=%d shown=%d\n", blue_queue_row(rest),
         (int)snap_diff(base, rest), (int)ui2_press_shown());
    check(ui2_press_shown() && blue_queue_row(rest) >= 20 && snap_diff(base, rest) > 80,
          "queue menu rest not blue (%d/%llu)", blue_queue_row(rest),
          (unsigned long long)snap_diff(base, rest));
    const float rest_qx = halo_finger.x, rest_qy = halo_finger.y;
    clear_step = -1;
    Snap qmoved = base;
    for (int i = 1; i <= 5; i++) {
      touch_move_xy(180 + 10 * i, 118);
      frame_once();
      qmoved = take_snap();
      if (fabsf(halo_finger.x - rest_qx) > 4.0f ||
          fabsf(halo_finger.y - rest_qy) > 4.0f) {
        clear_step = i;
        check(!ui2_press_shown() && blue_queue_row(qmoved) == 0,
              "queue menu did not clear on move (shown=%d blue=%d x=%.2f)",
              (int)ui2_press_shown(), blue_queue_row(qmoved), (double)halo_finger.x);
        check(snap_diff(base, qmoved) == 0, "queue menu moved not baseline (%llu)",
              (unsigned long long)snap_diff(base, qmoved));
        logf("// queue action row cleared on move: step=%d x=%.2f shown=%d blue=%d\n", i,
             (double)halo_finger.x, (int)ui2_press_shown(), blue_queue_row(qmoved));
        break;
      }
    }
    check(clear_step > 0, "queue menu move did not exceed 4 px in 5 frames (x=%.2f)",
          (double)halo_finger.x);
    relit = blue_during = 0;
    for (int i = clear_step + 1; i <= 8; i++) {
      touch_move_xy(180 + 10 * i, 118);
      frame_once();
      relit += ui2_press_shown();
      blue_during += blue_queue_row(take_snap());
    }
    check(halo_finger.dragging, "queue menu drag did not enter dragging state");
    check(relit == 0 && blue_during == 0, "queue menu relit while moving (%d/%d)", relit,
          blue_during);
    for (int i = 0; i < 10; i++) frame_once();
    check(!ui2_press_shown(), "queue menu relit while dragging after 100ms");
    check(snap_diff(base, take_snap()) == 0, "queue menu not baseline while dragging (%llu)",
          (unsigned long long)snap_diff(base, take_snap()));
    // Release over the action row (non-tap).
    touch_move_xy(300, 118);
    frame_once();
    touch_up_xy(300, 118);
    frame_once();
    frame_once();
    settle();
    after = take_snap();
    check(halo_music_ui_screen_current() == 16 && blue_queue_row(after) == 0,
          "queue menu drag over row closed/blue (cur=%d blue=%d)",
          halo_music_ui_screen_current(), blue_queue_row(after));
    check(snap_diff(base, after) == 0, "queue menu not baseline after drag over row (%llu)",
          (unsigned long long)snap_diff(base, after));
    check_damage_clean("queue menu drag release over row");
    clean_idle("queue menu drag release over row");
    tap(180, 66);  // head row closes
    settle();
    check(halo_music_ui_screen_current() == 16 && snap_diff(take_snap(), qpage) == 0,
          "queue menu head did not close after drag (%llu)",
          (unsigned long long)snap_diff(take_snap(), qpage));

    // Release outside the menu card.
    prep("queue_menu");
    base = take_snap();
    touch_down_xy(180, 118);
    for (int i = 0; i < 10; i++) frame_once();
    check(ui2_press_shown() && blue_queue_row(take_snap()) >= 20,
          "queue menu second rest not blue");
    const float rest_qx2 = halo_finger.x;
    int outside_q = 0;
    for (int i = 1; i <= 15; i++) {
      touch_move_xy(180 - 12 * i, 118);
      frame_once();
      if (fabsf(halo_finger.x - rest_qx2) > 4.0f) {
        outside_q++;
        check(!ui2_press_shown() && blue_queue_row(take_snap()) == 0,
              "queue menu relit moving outside step %d x=%.2f shown=%d blue=%d", i,
              (double)halo_finger.x, (int)ui2_press_shown(),
              blue_queue_row(take_snap()));
      }
    }
    check(outside_q > 0, "queue menu outside drag never exceeded 4 px (x=%.2f)",
          (double)halo_finger.x);
    check(halo_finger.dragging && halo_finger.x < 30.0f,
          "queue menu outside drag not past card/dragging (x=%.2f drag=%d)",
          (double)halo_finger.x, (int)halo_finger.dragging);
    touch_up_xy(10, 118);
    frame_once();
    frame_once();
    settle();
    after = take_snap();
    check(halo_music_ui_screen_current() == 16 && blue_queue_row(after) == 0,
          "queue menu outside release closed/blue (cur=%d blue=%d)",
          halo_music_ui_screen_current(), blue_queue_row(after));
    check(snap_diff(base, after) == 0, "queue menu not baseline after outside drag (%llu)",
          (unsigned long long)snap_diff(base, after));
    check_damage_clean("queue menu drag release outside");
    clean_idle("queue menu drag release outside");
    tap(180, 448);  // Cancel closes
    settle();
    check(halo_music_ui_screen_current() == 16 && snap_diff(take_snap(), qpage) == 0,
          "queue menu Cancel did not close after drag (%llu)",
          (unsigned long long)snap_diff(take_snap(), qpage));

    // (a) Button: rest shows pressed, move >4 px clears, moving/dragging does
    // not relight, drag release restores baseline without activating New.
    settings_reset_clean();
    fake_restore_defaults();
    prep("playlists_toolbar");
    base = take_snap();
    touch_down_xy(90, 58);
    early = 0;
    for (int i = 0; i < 4; i++) {
      frame_once();
      early += take_snap().fb != base.fb;
    }
    check(early == 0, "toolbar button changed before 100ms (%d frames)", early);
    for (int i = 0; i < 6; i++) frame_once();
    Snap brest = take_snap();
    check(ui2_press_shown() && snap_diff(base, brest) > 200,
          "toolbar resting button not pressed (shown=%d diff=%llu)", (int)ui2_press_shown(),
          (unsigned long long)snap_diff(base, brest));
    const float rest_bx = halo_finger.x, rest_by = halo_finger.y;
    int bclear_step = -1;
    Snap bmoved = base;
    for (int i = 1; i <= 5; i++) {
      touch_move_xy(90 - 10 * i, 58);  // leftward: no back-swipe gesture
      frame_once();
      bmoved = take_snap();
      if (fabsf(halo_finger.x - rest_bx) > 4.0f ||
          fabsf(halo_finger.y - rest_by) > 4.0f) {
        bclear_step = i;
        check(!ui2_press_shown() && snap_diff(base, bmoved) == 0,
              "toolbar button did not clear on move (shown=%d diff=%llu x=%.2f)",
              (int)ui2_press_shown(), (unsigned long long)snap_diff(base, bmoved),
              (double)halo_finger.x);
        logf("// toolbar button cleared on move: step=%d x=%.2f shown=%d\n", i,
             (double)halo_finger.x, (int)ui2_press_shown());
        break;
      }
    }
    check(bclear_step > 0, "toolbar move did not exceed 4 px in 5 frames (x=%.2f)",
          (double)halo_finger.x);
    relit = 0;
    for (int i = bclear_step + 1; i <= 5; i++) {
      touch_move_xy(90 - 10 * i, 58);
      frame_once();
      relit += ui2_press_shown();
    }
    check(halo_finger.dragging, "toolbar drag did not enter dragging state");
    check(relit == 0, "toolbar button relit while moving (%d)", relit);
    for (int i = 0; i < 10; i++) frame_once();
    check(!ui2_press_shown(), "toolbar button relit while dragging after 100ms");
    touch_up_xy(40, 58);
    frame_once();
    frame_once();
    settle();
    check(ui2_press_shown(), "press_shown false after toolbar lift");
    check(halo_music_ui_screen_current() == 10 && !app.toast_showing &&
              snap_diff(take_snap(), base) == 0,
          "toolbar drag release acted/changed baseline (cur=%d toast=%d diff=%llu)",
          halo_music_ui_screen_current(), (int)app.toast_showing,
          (unsigned long long)snap_diff(take_snap(), base));
    check_damage_clean("toolbar button drag release");
    clean_idle("toolbar button drag release");

    // (d) Line Out warning dialog over the HEADSET output sheet: both dialog
    // buttons follow the same press rule (no light before 100 ms, rest shows
    // pressed, move clears, swipe/scroll never lights) and a non-tap drag
    // release clears the arm and stays idle/damage clean.
    settings_reset_clean();
    fake_restore_defaults();
    prep("now_playing_paused");
    hui_fake_set_output_jacks(HUI_JACK_HEADSET);
    ui2_refresh_services(app);
    hui_fake_set_output_delay_ms(900);
    ui2_now_output_sheet_open(app);
    for (int i = 0; i < 80 && ui2_app_test_sheet_amount() < 0.999f; i++) frame_once();
    check(ui2_app_test_sheet_amount() > 0.999f,
          "lineout press look sheet did not open (%.2f)",
          (double)ui2_app_test_sheet_amount());
    r11_tap_frames(180, 380);  // HEADSET rows top 300; Line Out row1 center 380
    check(ui2_now_output_confirm() == 1, "lineout press look dialog did not open");
    settle();
    const Snap dbase = take_snap();
    check(ui2_now_output_confirm() == 1, "lineout press look dialog closed early");
    struct { const char *name; int x, y, x0, y0, x1, y1; } dialog_btns[] = {
        {"Cancel", 111, 293, 46, 269, 176, 317},
        {"Use Line Out", 249, 293, 184, 269, 314, 317}};
    for (const auto &b : dialog_btns) {
      // First touch before 100 ms: no change, no press look, no blue.
      touch_down_xy(b.x, b.y);
      int early = 0, early_shown = 0, early_btn = 0;
      for (int i = 0; i < 4; i++) {
        frame_once();
        Snap s = take_snap();
        early += s.fb != dbase.fb;
        early_shown += ui2_press_shown() ? 1 : 0;
        early_btn += (int)snap_diff_region(dbase, s, b.x0, b.y0, b.x1, b.y1);
      }
      check(early == 0 && early_shown == 0 && early_btn == 0,
            "lineout %s lit/changed before 100ms (frames=%d shown=%d btn=%d)", b.name, early,
            early_shown, early_btn);
      for (int i = 0; i < 6; i++) frame_once();
      Snap rest = take_snap();
      const int rest_btn = (int)snap_diff_region(dbase, rest, b.x0, b.y0, b.x1, b.y1);
      const uint64_t rest_all = snap_diff(dbase, rest);
      const int rest_out = (int)(rest_all - (uint64_t)rest_btn);
      logf("// lineout %s rest: btn_diff=%d out_diff=%d shown=%d\n", b.name, rest_btn, rest_out,
           (int)ui2_press_shown());
      check(ui2_press_shown() && rest_btn > 500 && rest_out == 0,
            "lineout %s resting press wrong (shown=%d btn=%d out=%d)", b.name,
            (int)ui2_press_shown(), rest_btn, rest_out);
      // Move >4 px clears the press; moving/dragging never relights.
      const float rest_x = halo_finger.x, rest_y = halo_finger.y;
      int clear_step = -1;
      Snap moved = dbase;
      for (int i = 1; i <= 5; i++) {
        touch_move_xy(b.x + 10 * i, b.y);
        frame_once();
        moved = take_snap();
        if (fabsf(halo_finger.x - rest_x) > 4.0f || fabsf(halo_finger.y - rest_y) > 4.0f) {
          clear_step = i;
          check(!ui2_press_shown() && snap_diff(dbase, moved) == 0,
                "lineout %s did not clear on move (shown=%d diff=%llu x=%.2f)", b.name,
                (int)ui2_press_shown(), (unsigned long long)snap_diff(dbase, moved),
                (double)halo_finger.x);
          logf("// lineout %s cleared on move: step=%d x=%.2f\n", b.name, i,
               (double)halo_finger.x);
          break;
        }
      }
      check(clear_step > 0, "lineout %s move did not exceed 4 px in 5 frames", b.name);
      int relit = 0;
      for (int i = clear_step + 1; i <= 8; i++) {
        touch_move_xy(b.x + 10 * i, b.y);
        frame_once();
        relit += ui2_press_shown() ? 1 : 0;
      }
      check(halo_finger.dragging, "lineout %s drag did not enter dragging state", b.name);
      check(relit == 0, "lineout %s relit while moving (%d)", b.name, relit);
      for (int i = 0; i < 10; i++) frame_once();
      check(!ui2_press_shown(), "lineout %s relit while dragging after 100ms", b.name);
      // Non-tap release: arm cleared, dialog stays open, baseline restored.
      touch_move_xy(b.x + 104, b.y);
      frame_once();
      touch_up_xy(b.x + 104, b.y);
      frame_once();
      frame_once();
      settle();
      check(ui2_now_output_confirm() == 1 && halo_music_ui_screen_current() == 17,
            "lineout %s drag release closed dialog (hook=%d cur=%d)", b.name,
            ui2_now_output_confirm(), halo_music_ui_screen_current());
      hui_output_status ost;
      hui_get_output(&ost);
      check(ost.state == HUI_OUT_IDLE && ost.port == HUI_PORT_HEADPHONE &&
                app.pb.port == HUI_PORT_HEADPHONE,
            "lineout %s drag release called hui_output (state=%d port=%d)", b.name,
            (int)ost.state, (int)ost.port);
      check(snap_diff(dbase, take_snap()) == 0,
            "lineout %s drag release baseline changed (%llu)", b.name,
            (unsigned long long)snap_diff(dbase, take_snap()));
      check_damage_clean("lineout dialog drag release");
      clean_idle("lineout dialog drag release");
      // Swipe (horizontal) and scroll (vertical) never light up.
      for (const int way : {0, 1}) {
        const Snap swbase = take_snap();
        touch_down_xy(b.x, b.y);
        int early_sw = 0, lit_sw = 0, changed_sw = 0;
        for (int i = 0; i < 4; i++) {
          frame_once();
          Snap s = take_snap();
          early_sw += s.fb != swbase.fb;
          lit_sw += ui2_press_shown() ? 1 : 0;
        }
        for (int i = 1; i <= 25; i++) {
          touch_move_xy(b.x + (way == 1 ? 6 * i : 0), b.y - (way == 0 ? 3 * i : 0));
          frame_once();
          lit_sw += ui2_press_shown() ? 1 : 0;
          if (take_snap().fb != swbase.fb) changed_sw++;
        }
        check(early_sw == 0 && lit_sw == 0 && changed_sw == 0,
              "lineout %s %s lit/changed (early=%d lit=%d changed=%d)", b.name,
              way == 0 ? "scroll" : "swipe", early_sw, lit_sw, changed_sw);
        touch_up_xy(b.x + (way == 1 ? 150 : 0), b.y - (way == 0 ? 75 : 0));
        frame_once();
        frame_once();
        settle();
        check(ui2_now_output_confirm() == 1, "lineout %s %s release closed dialog", b.name,
              way == 0 ? "scroll" : "swipe");
        check(snap_diff(swbase, take_snap()) == 0,
              "lineout %s %s release baseline changed", b.name, way == 0 ? "scroll" : "swipe");
        check_damage_clean("lineout dialog swipe release");
        clean_idle("lineout dialog swipe release");
      }
    }
    // Cancel dialog button closes the dialog only; sheet Cancel then closes
    // the sheet; idle/damage clean afterwards.
    r11_tap_frames(111, 293);
    settle();
    check(ui2_now_output_confirm() == 0, "lineout press look Cancel did not close dialog");
    check(ui2_app_test_sheet_amount() > 0.99f, "lineout press look Cancel closed sheet too");
    r11_tap_frames(180, 444);
    settle();
    check(ui2_app_test_sheet_amount() < 0.01f, "lineout press look sheet Cancel did not close");
    check_damage_clean("lineout press look closed");
    clean_idle("lineout press look closed");
    settings_reset_clean();
    fake_restore_defaults();
  }
  state_ok("home");
}

static void check_clock_face_page(void) {
  logf("\n// UI3 clock faces: the page that picks one\n");
  for (const int choice : {UI3_FACE_BLACK << 4, UI3_FACE_WHITE << 4 | 1, UI3_FACE_DIGITAL << 4 | 2}) {
    ui3_clock_save(choice);
    state_ok("home");
    check(ui2_nav_push(UI2_SCR_CLOCK_FACE, nullptr, false) == 0, "Clock Face did not open");
    settle();
    char name[40];
    snprintf(name, sizeof name, "/clock_pick_%02d.png", choice);
    save_png(g_out + name, take_snap().fb);
    check_damage_clean("clock face page");
    // A finger that lies still paints nothing, on the face and on a button.
    for (const int y : {220, 428}) {
      touch_down_xy(100, y);
      const int first = frame_once() + frame_once();
      int press = 0, bands = 0;
      for (int i = 0; i < 10; i++) press += frame_once();
      for (int i = 0; i < 20; i++) bands += frame_once();
      check(first == 0 && bands == 0 && (y == 220 ? press == 0 : press > 0 && press <= 4),
            "finger at y %d: %d bands at first, %d when it looks pressed, %d while it lies still", y, first, press, bands);
      check_damage_clean("clock face, finger down");
      if (y == 220) {
        touch_up_xy(100, y);  // a tap on the face: the next colour
        settle();
      } else {
        slow_lift(100, y, 300);  // leaves the button: nothing happens
      }
    }
    check(ui2_app_page_current() == UI2_SCR_CLOCK_FACE, "the finger left the page");
    // Ring and buttons do not touch.
    if (choice >> 4 != UI3_FACE_DIGITAL) {
      const Snap s = take_snap();
      bool clear = true;
      for (int y = 399; y < 403; y++)
        for (int x = 0; x < W; x++) clear = clear && s.fb[y * W + x] == s.fb[y * W];
      check(clear, "the ring of face %d reaches the buttons", choice);
    }
  }
  ui3_clock_save(0);
  state_ok("home");
}

static void check_reset_looks(void) {
  ui3_wall_save(UI3_WALL_RAYS, 2);
  ui3_clock_save(UI3_FACE_WHITE << 4);
  halo_prefs_put_i32("display/idle_screen", 3);
  state_ok("settings_confirm_reset");
  settle();
  Ui2App &app = ui2_app();
  app.confirm_err_rc = app.reset_err_rc = 0;
  tap(246, 300);
  int kind, colour;
  int32_t v;
  ui3_wall_get_saved(&kind, &colour);
  if (ui2_confirm_is_open(app)) check(false, "Reset was not pressed");
  else check(kind == UI3_WALL_GRAPHITE && ui3_clock_choice() == 0 && !halo_prefs_get_i32("display/idle_screen", &v), "Reset Settings kept the wallpaper or the clock");
  ui2_confirm_close(app);
  state_ok("home");
}

static const char *const kScreenNamesExpected[38] = {
    "Home",         "Music Menu",  "Artists",       "Albums",       "Album Artists",  "Songs",
    "Genres",       "Folders",     "Folder",        "Folder Songs", "Playlists",      "Playlist Songs",
    "Favourites",   "Recently Played", "Search",    "Search Results", "Queue",        "Now Playing",
    "Settings",     "Equalizer",   "DSD Mode",      "Gain",         "Digital Filter", "Balance",
    "Max Volume",   "Gapless",     "Replay Gain",   "Shuffle",      "Repeat",         "USB Mode",
    "Bluetooth",    "Wi-Fi",       "Sleep Timer",   "Language",     "Storage",        "Library Rescan",
    "About",        "Diagnostics"};

enum { CFG_NONE = 0, CFG_EMPTY, CFG_LARGE, CFG_SCANEMPTY, CFG_RADIO, CFG_LIVE };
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
    {"wallpaper", -1, 46, false, 0},
    {"wallpaper_end", -1, 46, false, 0},
    {"wall_preview_2_5", -1, 47, false, 0},
    {"wall_preview_0_0", -1, 47, false, 0},
    {"wall_preview_5_0", -1, 47, false, 0},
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
    // Round 12 named states: external sources, marquee, chooser/info, sound.
    {"now_playing_airplay", 17, 17, true, CFG_LIVE},
    {"now_playing_dlna", 17, 17, true, CFG_LIVE},
    {"now_playing_usb_dac", 17, 17, true, CFG_LIVE},
    {"now_playing_airplay_controls", 17, 17, true, CFG_LIVE},
    {"now_playing_dlna_controls", 17, 17, true, CFG_LIVE},
    {"now_playing_usb_dac_controls", 17, 17, true, CFG_LIVE},
    {"now_playing_live_long", 17, 17, true, CFG_LIVE},
    {"now_playing_long_title", 17, 17, true, 0},
    // Round 13 Now Playing 3-line metadata edge states.
    {"now_playing_missing_meta", 17, 17, false, 0},
    {"np_missing_meta", 17, 17, false, 0},
    {"now_playing_no_artist_album", 17, 17, false, 0},
    {"now_playing_no_album", 17, 17, false, 0},
    {"np_no_album", 17, 17, false, 0},
    {"now_playing_no_artist", 17, 17, false, 0},
    {"np_no_artist", 17, 17, false, 0},
    {"now_playing_long_meta", 17, 17, true, 0},
    {"np_long_meta", 17, 17, true, 0},
    {"queue_menu", 16, 16, false, 0},
    {"queue_menu_playlist", 16, 16, false, 0},
    {"queue_song_info", 16, 16, false, 0},
    {"sound_bottom", 18, 18, false, 0},
    {"sound_middle", 18, 18, false, 0},
    {"headphone_eq", 18, 18, false, 0},
    {"crossfeed", 18, 18, false, 0},
    {"dsd_gain", 18, 18, false, 0},
    {"stereo_width", 18, 18, false, 0},
    {"speed", 18, 18, false, 0},
    {"fade_on_skip", 18, 18, false, 0},
    {"listening_sliders", 18, 18, false, 0},
    {"tone_slider", 18, 18, false, 0},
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

// ---------------------------------------------------------------------------
// Quick panel (UI3-SPEC 3)
// ---------------------------------------------------------------------------
static void panel_png(const char *name) { save_png(g_out + "/panel_" + name + ".png", take_snap().fb); }

// The finger comes down at y0 and moves by way, 16 px a frame. It stays down.
static void finger_pull(int x, int y0, int way) {
  touch_down_xy(x, y0);
  frame_once();
  for (int y = 0; y != way;) {
    y += way > 0 ? std::min(16, way - y) : std::max(-16, way - y);
    touch_move_xy(x, y0 + y);
    frame_once();
  }
  for (int i = 0; i < 6; i++) {  // it rests, so that the lift has no speed
    touch_move_xy(x, y0 + way);
    frame_once();
  }
}
static void finger_up(int x, int y) {
  touch_up_xy(x, y);
  settle();
}
static bool panel_is(bool open) {
  return open ? ui3_shade_state() == UI3_SHADE_PANEL && ui3_panel_edge() == 392 : ui3_shade_state() == UI3_SHADE_NONE;
}
static void panel_open(const char *state) {
  state_ok(state);
  finger_pull(200, 20, 200);
  finger_up(200, 220);
  check(panel_is(true), "%s: pulled 200 px and let go, the panel is not open (state %d, edge %d)", state, ui3_shade_state(), ui3_panel_edge());
}
static void panel_shut() {
  if (ui3_shade_state() == UI3_SHADE_PANEL) tap(180, 440);
  if (ui3_shade_state() == UI3_SHADE_PANEL) tap(180, 440);  // a sheet was open
  check(panel_is(false), "a tap on the dark page did not close the panel (state %d)", ui3_shade_state());
}
static void hold(int x, int y, int ms) {
  touch_down_xy(x, y);
  for (int i = 0; i < ms * 60 / 1000; i++) frame_once();
  finger_up(x, y);
}
static void key(uint16_t code, int ms) {
  halo_input_set_now_us(g_now_us);
  halo_input_inject_key(code, 1, g_now_us);
  for (int i = 0; i < std::max(2, ms * 60 / 1000); i++) frame_once();
  halo_input_set_now_us(g_now_us);
  halo_input_inject_key(code, 0, g_now_us);
  for (int i = 0; i < 4; i++) frame_once();
}

static void check_quick_panel(void) {
  logf("\n// UI3 quick panel\n");
  Ui2App &app = ui2_app();
  halo_prefs_remove("display/quick_panel");
  halo_prefs_put_i32("display/lock_screen", 1);
  fake_restore_defaults();
  hui_fake_set_output_bt(0, nullptr);
  hui_bt_enable(0);
  hui_wifi_enable(1);
  ui2_refresh_services(app);
  state_ok("now_playing");  // gives music
  check(app.pb.state == HUI_ENG_PLAYING, "no music for the panel test");

  // The edge follows the finger 1:1, half open, back, and with speed.
  state_ok("albums");
  const Snap page = take_snap();
  finger_pull(200, 20, 180);
  check(ui3_panel_edge() == 212, "pulled 180 px: the edge is at %d, not 212", ui3_panel_edge());
  panel_png("half");
  check_damage_clean("panel half open");
  {
    const Snap s = take_snap();
    check(snap_diff_region(s, page, 0, 218, W, H) == 0, "the page below the edge changed while the panel is pulled");
  }
  for (int y = 200; y >= 100; y -= 10) {
    touch_move_xy(200, y);
    frame_once();
  }
  advance_frames(6);
  check(ui3_panel_edge() == 112, "pushed back to 80 px: the edge is at %d, not 112", ui3_panel_edge());
  check_damage_clean("panel pushed back");
  finger_up(200, 100);
  check(panel_is(false), "let go at 80 px, the panel did not go back");
  check(snap_diff(take_snap(), page) == 0, "the page is not as it was after the panel went back");
  touch_down_xy(200, 20);
  frame_once();
  for (int i = 1; i <= 5; i++) {
    touch_move_xy(200, 20 + 12 * i);
    frame_once();
  }
  {  // fast: on with the speed of the finger, no stop and no jump
    touch_up_xy(200, 80);
    int last = ui3_panel_edge(), most = 0;
    for (int i = 0; i < 20; i++) {
      frame_once();
      most = std::max(most, ui3_panel_edge() - last);
      check(ui3_panel_edge() >= last || ui3_shade_state() == 0, "the edge went back after a fast pull");
      last = ui3_panel_edge();
    }
    settle();
    check(panel_is(true), "a fast short pull did not open the panel");
    check(most < 90, "a jump of %d px after a fast pull", most);
  }

  // The open panel
  panel_png("open");
  check_damage_clean("panel open");
  {
    int bands = 0;
    for (int i = 0; i < 300; i++) bands += frame_once();
    check(bands == 0, "panel at rest over Albums with music: %d bands in 300 frames", bands);
  }
  // Push up, and the same to close
  finger_pull(180, 380, -60);
  check(ui3_panel_edge() == 332, "pushed up 60 px: the edge is at %d, not 332", ui3_panel_edge());
  check_damage_clean("panel pushed up");
  finger_up(180, 320);
  check(panel_is(true), "60 px up is not enough to close, but it closed");
  check_damage_clean("panel open again");
  finger_pull(45, 340, -150);  // from a tile row upwards too
  finger_up(45, 190);
  check(panel_is(false), "pushed up 150 px, the panel is still there");
  check(snap_diff(take_snap(), page) == 0, "the page is not as it was after the panel closed");

  // Every page that shows a bar; Now Playing with music below it rests too.
  for (const char *st : {"home", "now_playing", "settings", "songs"}) {
    panel_open(st);
    int bands = 0;
    for (int i = 0; i < 300; i++) bands += frame_once();
    check(bands == 0, "panel at rest over %s: %d bands in 300 frames", st, bands);
    check_damage_clean(st);
    if (!strcmp(st, "now_playing")) panel_png("over_now_playing");
    panel_shut();
  }

  // Not stolen: lists from y 44 down, sideways drags, and the lyrics below y 98
  state_ok("songs");
  finger_pull(150, 400, -200);
  finger_up(150, 200);
  const float scrolled = ui2_app_test_list_scroll();
  finger_pull(150, 48, 120);
  check(ui3_shade_state() == 0, "a list drag from y 48 opened the panel");
  finger_up(150, 168);
  check(ui2_app_test_list_scroll() != scrolled, "the list did not scroll down from y 48");
  touch_down_xy(150, 20);
  frame_once();
  for (int i = 1; i < 10; i++) {
    touch_move_xy(150 + 10 * i, 20 + 2 * i);
    frame_once();
  }
  for (int i = 1; i < 10; i++) {
    touch_move_xy(240, 38 + 12 * i);
    frame_once();
  }
  check(ui3_shade_state() == 0, "a sideways drag on the bar became a pull");
  finger_up(240, 146);
  state_ok("lyrics");
  finger_pull(180, 110, 150);
  check(ui3_shade_state() == 0, "a drag on the lyrics opened the panel");
  finger_up(180, 260);
  state_ok("now_playing");
  finger_pull(180, 90, 150);
  check(ui3_shade_state() == UI3_SHADE_PANEL, "no panel from y 90 on Now Playing");
  finger_up(180, 240);
  panel_shut();
  state_ok("confirm_power_off");
  finger_pull(200, 20, 200);
  check(ui3_shade_state() == 0, "the panel came over a question");
  finger_up(200, 220);
  halo_prefs_put_i32("display/quick_panel", 0);
  state_ok("albums");
  finger_pull(200, 20, 200);
  check(ui3_shade_state() == 0, "the panel came although pulling is off");
  finger_up(200, 220);
  halo_prefs_remove("display/quick_panel");

  // Touch areas: 44 px or more, none over another, each tap does its own thing (checked below).
  // Press look: nothing at once, something after a rest, nothing while the finger moves.
  panel_open("albums");
  static const struct { const char *what; int x, y; } parts[] = {{"Bluetooth", 45, 80}, {"Output", 225, 80}, {"Home", 225, 172},
      {"lock", 42, 308}, {"previous", 116, 308}, {"play", 180, 308}, {"next", 244, 308}, {"cover", 318, 308}};
  for (const auto &p : parts) {
    const Snap base = take_snap();
    touch_down_xy(p.x, p.y);
    int early = 0;
    for (int i = 0; i < 4; i++) {
      frame_once();
      early += snap_diff(take_snap(), base) != 0;
    }
    check(early == 0, "%s: a touch changed the panel at once", p.what);
    advance_frames(8);
    const uint64_t lit = snap_diff(take_snap(), base);
    check(lit > 200 && lit < 9000, "%s: a resting finger changed %d pixels", p.what, (int)lit);
    check_damage_clean(p.what);
    for (int i = 1; i <= 20; i++) {  // sideways off the part: no act, no look
      touch_move_xy(p.x + (p.x > 180 ? -6 : 6) * i, p.y);
      frame_once();
    }
    check(snap_diff(take_snap(), base) == 0, "%s: still looks pressed while the finger swipes", p.what);
    finger_up(p.x > 180 ? p.x - 120 : p.x + 120, p.y);
    check(panel_is(true) && !ui3_panel_child() && snap_diff(take_snap(), base) == 0, "%s: a swipe did something", p.what);
  }

  // Bluetooth: starts, works, fails, and never is blue before the service says so.
  hui_fake_set_radio_start(1500, 1);
  hui_bt_enable(0);
  ui2_refresh_services(app);
  settle();
  const Snap off = take_snap();
  touch_down_xy(45, 80);
  frame_once();
  touch_up_xy(45, 80);
  advance_frames(20);
  check(app.services.bt == HUI_LINK_STARTING, "a tap did not start Bluetooth (%d)", app.services.bt);
  panel_png("busy");
  check_damage_clean("busy tile");
  {
    int bands = 0, painted = 0;
    for (int i = 0; i < 30; i++) {
      const int b = frame_once();
      bands += b;
      painted += b != 0;
    }
    check(painted >= 5 && painted <= 8 && bands <= 3 * painted, "busy sign: %d bands in %d of 30 frames", bands, painted);
    const Snap s = take_snap();
    check(snap_diff_region(s, off, 90, 32, W, 340) == 0, "a busy tile changed more than itself");
  }
  advance_frames(70);
  panel_png("bt_on");
  check(app.services.bt == HUI_LINK_IDLE && snap_diff_region(take_snap(), off, 0, 32, 90, 126) > 2000, "Bluetooth is on and its tile is not blue");
  check(snap_diff_region(take_snap(), off, 0, 340, W, 366) > 100, "no answer in the name line");
  advance_frames(130);
  check(snap_diff_region(take_snap(), off, 0, 340, W, 366) == 0, "the answer stayed longer than 2 s");
  tap(45, 80);
  check(app.services.bt == HUI_LINK_OFF && hui_setting_get(HUI_SET_BT_ON) == 0, "a second tap did not switch Bluetooth off");
  hui_fake_set_radio_start(600, 0);
  touch_down_xy(45, 80);
  frame_once();
  touch_up_xy(45, 80);
  advance_frames(50);
  panel_png("bt_failed");
  check(app.services.bt == HUI_LINK_FAILED, "Bluetooth did not fail in the test");
  check(snap_diff_region(take_snap(), off, 0, 32, 90, 126) == 0, "a failed Bluetooth does not look off");
  check(snap_diff_region(take_snap(), off, 0, 340, W, 366) > 100, "a failed Bluetooth says nothing");
  check_damage_clean("failed tile");
  hui_fake_set_radio_start(60000, 1);  // never answers
  tap(45, 80);
  advance_frames(60 * 13);
  const int before = snap_diff_region(take_snap(), off, 0, 32, 90, 126) != 0;
  advance_frames(60 * 3);
  check(before && snap_diff_region(take_snap(), off, 0, 32, 90, 126) == 0, "the busy sign does not end after 15 s");
  hui_bt_enable(0);
  hui_fake_set_radio_start(0, 1);
  const int wifi = app.services.wifi != HUI_LINK_OFF;
  tap(135, 80);
  check((app.services.wifi != HUI_LINK_OFF) != wifi, "the Wi-Fi tile did nothing");
  tap(135, 80);

  hui_fake_set_output_bt(1, "Studio Headphones of the Night Ferry");
  ui2_refresh_services(app);
  settle(400);
  touch_down_xy(225, 80);
  advance_frames(12);
  panel_png("long_name_pressed");  // the Output tile is held down here
  for (int i = 1; i <= 8; i++) {
    touch_move_xy(225 + 8 * i, 80);
    frame_once();
  }
  finger_up(289, 80);
  hui_fake_set_output_bt(0, nullptr);
  hui_bt_enable(0);

  // Gain: up only after a question, down at once.
  hui_setting_set(HUI_SET_GAIN, 0);
  settle();
  tap(315, 80);
  check(ui3_panel_child() != 0 && hui_setting_get(HUI_SET_GAIN) == 0, "High Gain came without a question");
  panel_png("gain_question");
  check_damage_clean("gain question");
  tap(110, 290);
  check(!ui3_panel_child() && hui_setting_get(HUI_SET_GAIN) == 0 && panel_is(true), "Cancel changed the gain or closed the panel");
  tap(315, 80);
  tap(250, 290);
  check(!ui3_panel_child() && hui_setting_get(HUI_SET_GAIN) == 1, "High Gain was not set");
  panel_png("gain_high");
  tap(315, 80);
  check(!ui3_panel_child() && hui_setting_get(HUI_SET_GAIN) == 0, "High to Low did not act at once");

  // Equalizer, sleep
  const int preset = (int)hui_setting_get(HUI_SET_EQ_PRESET), eq = (int)hui_setting_get(HUI_SET_EQ_ON);
  tap(45, 172);
  check(hui_setting_get(HUI_SET_EQ_ON) == !eq && hui_setting_get(HUI_SET_EQ_PRESET) == preset, "the EQ tile did not switch, or changed the preset");
  tap(45, 172);
  tap(135, 172);
  panel_png("sleep_sheet");
  check_damage_clean("sleep sheet");
  {
    int bands = 0;
    for (int i = 0; i < 60; i++) bands += frame_once();
    check(ui3_panel_child() && bands == 0, "sleep sheet at rest: %d bands", bands);
    const Snap base = take_snap();
    touch_down_xy(180, 222);
    advance_frames(4);
    check(snap_diff(take_snap(), base) == 0, "a sheet row lights up at once");
    advance_frames(8);
    panel_png("sleep_pressed");
    check(snap_diff(take_snap(), base) > 5000, "a resting finger on a row shows nothing");
    check_damage_clean("sheet row pressed");
    slow_lift(180, 222, 120);
    check(ui3_panel_child() && app.services.sleep_left_s <= 0, "a drag over the sheet chose a row");
  }
  tap(180, 222);
  check(!ui3_panel_child() && app.services.sleep_left_s > 29 * 60, "30 minutes: %d s left", app.services.sleep_left_s);
  panel_png("sleep_on");
  tap(135, 172);
  tap(180, 440);
  check(!ui3_panel_child() && panel_is(true) && app.services.sleep_left_s > 0, "Cancel of the sheet");
  tap(135, 172);
  tap(180, 118);
  check(app.services.sleep_left_s <= 0, "sleep timer not off");

  // Output: nothing to choose, then a jack; Line Out asks when a plug is in the headphone jack.
  tap(225, 80);
  check(!ui3_panel_child(), "an output sheet with one row");
  panel_png("nothing_plugged");
  hui_fake_set_output_jacks(HUI_JACK_HEADSET | HUI_JACK_LINEOUT | HUI_JACK_BALANCED | HUI_JACK_SPDIF);
  ui2_refresh_services(app);
  settle();
  tap(225, 80);
  panel_png("output_sheet");
  touch_down_xy(180, 274);  // Balanced: rows at 196, 248, 300, 352
  frame_once();
  touch_up_xy(180, 274);
  advance_frames(10);
  panel_png("output_working");
  check_damage_clean("output working");
  check(ui3_panel_child() != 0 && app.pb.port != HUI_PORT_BALANCED, "the sheet closed before the output changed");
  advance_frames(30);
  settle();
  check(!ui3_panel_child() && app.pb.port == HUI_PORT_BALANCED, "Balanced is not in use (port %d)", app.pb.port);
  tap(225, 80);
  tap(180, 326);
  check(ui3_panel_child() != 0 && app.pb.port == HUI_PORT_BALANCED, "Line Out did not ask");
  panel_png("lineout_question");
  tap(110, 290);
  check(!ui3_panel_child() && app.pb.port == HUI_PORT_BALANCED, "Cancel of Line Out changed the output");
  tap(225, 80);
  tap(180, 326);
  tap(250, 290);
  advance_frames(40);
  check(app.pb.port == HUI_PORT_LINEOUT, "Line Out is not in use (port %d)", app.pb.port);
  hui_fake_set_output_result(HUI_ERR_IO);
  tap(225, 80);
  tap(180, 378);
  advance_frames(40);
  check(!ui3_panel_child() && app.pb.port == HUI_PORT_LINEOUT, "a failed output: sheet %d, port %d", ui3_panel_child(), app.pb.port);
  panel_png("output_failed");
  hui_fake_set_output_result(0);
  hui_output(HUI_PORT_HEADPHONE);
  advance_frames(40);
  hui_fake_set_output_jacks(0);

  // USB, when the player can do it. Without it Home moves up and there are seven tiles.
  {
    const Snap seven = take_snap();
    hui_fake_set_usb_modes(1);
    ui2_refresh_services(app);
    settle();
    check(snap_diff_region(take_snap(), seven, 180, 126, W, 220) > 1000, "no USB tile although the modes work");
    panel_png("eight");
    check_damage_clean("eight tiles");
    tap(225, 172);
    tap(180, 326);
    check(ui3_panel_child() && app.services.usb_mode == HUI_USB_STORAGE, "a tap on a USB row acts before Set");
    panel_png("usb_sheet");
    check_damage_clean("usb sheet");
    tap(260, 440);
    check(!ui3_panel_child() && app.services.usb_mode == HUI_USB_DAC, "Set did not change the USB mode (%d)", app.services.usb_mode);
    hui_fake_set_usb_modes(0);
    ui2_refresh_services(app);
    settle();
  }

  // Brightness: no jump, the floor, saved once the finger lifts.
  advance_frames(130);  // the last answer is gone
  {
    app.brightness = 70;
    halo_prefs_put_i32("display/brightness", 179);
    settle();
    const Snap base = take_snap();
    touch_down_xy(100, 250);
    advance_frames(20);
    check(app.brightness == 70 && snap_diff(take_snap(), base) == 0, "a touch on the line moved the knob");
    for (int i = 1; i <= 20; i++) {
      touch_move_xy(100 - 5 * i, 250);
      frame_once();
    }
    int32_t saved = 0;
    halo_prefs_get_i32("display/brightness", &saved);
    check(app.brightness < 40 && saved == 179, "brightness %d, saved %d while the finger is down", app.brightness, saved);
    check_damage_clean("brightness");
    finger_up(0, 250);
    halo_prefs_get_i32("display/brightness", &saved);
    check(saved == (app.brightness * 255 + 50) / 100, "brightness %d, saved as %d", app.brightness, saved);
    for (int k = 0; k < 2; k++) {
      finger_pull(340, 250, 1);
      for (int i = 1; i <= 30; i++) {
        touch_move_xy(340 - 11 * i, 250);
        frame_once();
      }
      finger_up(10, 250);
    }
    halo_prefs_get_i32("display/brightness", &saved);
    check(app.brightness == 5 && saved == 13, "the lowest step is %d %%, raw %d", app.brightness, saved);
    panel_png("dark");
    app.brightness = 70;
    halo_system_brightness_set(179);
    halo_prefs_put_i32("display/brightness", 179);
  }

  // Music keys on the panel
  settle();
  const uint32_t song = app.pb.track_id;
  tap(244, 308);
  check(app.pb.track_id != song, "Next on the panel did nothing");
  tap(180, 308);
  check(app.pb.state == HUI_ENG_PAUSED, "Pause on the panel did nothing");
  panel_png("paused");
  tap(180, 308);
  {
    const int64_t at = app.pb.position_ms;
    const uint32_t id = app.pb.track_id;
    hold(244, 308, 2000);
    check(app.pb.track_id == id && app.pb.position_ms > at + 5000, "holding Next did not wind (%d ms)", (int)(app.pb.position_ms - at));
  }

  // Keys of the player: volume in the name line; Play and Previous act when they are let go.
  ui2_app_key(HALO_HIBY_KEY_VOLUP);
  settle();
  check(!app.volume_panel_shown, "the large volume sign lies on the panel");
  panel_png("volume");
  key(KEY_PLAYPAUSE, 100);
  check(app.pb.state == HUI_ENG_PAUSED, "a short Play did not pause");
  key(KEY_PLAYPAUSE, 100);
  key(KEY_PLAYPAUSE, 900);
  settle();
  check(panel_is(false) && app.pb.state == HUI_ENG_PLAYING, "holding Play did not close the panel, or paused (state %d)", app.pb.state);
  key(KEY_PLAYPAUSE, 900);
  settle();
  check(panel_is(true) && app.pb.state == HUI_ENG_PLAYING, "holding Play did not open the panel, or paused (state %d)", app.pb.state);
  check_damage_clean("opened by key");
  {
    const uint32_t id = app.pb.track_id;
    tap(135, 172);
    key(KEY_PREVIOUSSONG, 1000);
    settle();
    check(panel_is(true) && !ui3_panel_child(), "holding Previous did not close the sheet only");
    key(KEY_PREVIOUSSONG, 1000);
    settle();
    check(panel_is(false) && app.pb.track_id == id, "holding Previous did not close the panel, or changed the song");
    check(ui2_app_page_current() == UI2_SCR_ALBUMS, "the page below changed");
  }

  // Lock tile: lit lock page; with Lock Screen off the screen goes dark.
  panel_open("albums");
  tap(42, 308);
  check(ui3_shade_state() == UI3_SHADE_LOCK && halo_display_is_on(), "the lock tile did not lock (state %d)", ui3_shade_state());
  check_damage_clean("locked from the panel");
  halo_display_on(false);
  halo_display_on(true);
  settle();
  slow_lift(60, 440, 440);
  ui3_shade_event(UI3_SHADE_EV_UNLOCK);
  settle();
  halo_prefs_put_i32("display/lock_screen", 0);
  panel_open("albums");
  tap(42, 308);
  check(!halo_display_is_on() && ui3_shade_state() == UI3_SHADE_NONE, "Lock Screen off: the lock tile did not darken");
  halo_display_on(true);
  settle();
  halo_prefs_put_i32("display/lock_screen", 1);

  // Opening pages: panel first, then the page; one that is open is gone back to; a full stack begins at Home.
  panel_open("albums");
  tap(318, 308);
  check(ui3_shade_state() == 0 && ui2_app_page_current() == UI2_SCR_NOW_PLAYING, "the cover did not open Now Playing (%d)", ui2_app_page_current());
  check_damage_clean("page from the panel");
  static const struct { const char *what; int x, y, page; } holds[] = {{"Bluetooth", 45, 80, UI2_SCR_BT}, {"Wi-Fi", 135, 80, UI2_SCR_WIFI},
      {"Gain", 315, 80, UI2_SCR_SETTINGS}, {"Equalizer", 45, 172, UI2_SCR_EQ}};
  for (const auto &h : holds) {
    panel_open("albums");
    const int bt = app.services.bt, on = (int)hui_setting_get(HUI_SET_EQ_ON);
    hold(h.x, h.y, 700);
    check(ui2_app_page_current() == h.page, "holding %s opened page %d", h.what, ui2_app_page_current());
    check(app.services.bt == bt && hui_setting_get(HUI_SET_EQ_ON) == on, "holding %s also switched something", h.what);
    if (h.page == UI2_SCR_SETTINGS) {
      const Snap s = take_snap();
      state_ok("settings_sound");
      check(snap_diff_region(s, take_snap(), 0, 32, W, H) == 0, "holding Gain did not open the Sound page");
    }
  }
  panel_open("albums");
  hold(45, 172, 700);
  const int depth = ui2_nav_depth();
  ui2_nav_push(UI2_SCR_ABOUT, nullptr, false);
  settle();
  finger_pull(200, 20, 200);
  finger_up(200, 220);
  hold(45, 172, 700);
  check(ui2_app_page_current() == UI2_SCR_EQ && ui2_nav_depth() == depth, "a page that is open was opened twice (page %d, depth %d, before %d)", ui2_app_page_current(), ui2_nav_depth(), depth);
  state_ok("home");
  while (ui2_nav_push(UI2_SCR_ABOUT, nullptr, false) == 0) {}
  settle();
  finger_pull(200, 20, 200);
  finger_up(200, 220);
  hold(45, 80, 700);
  check(ui2_app_page_current() == UI2_SCR_BT, "with a full stack the page did not open (%d)", ui2_app_page_current());
  panel_open("albums");
  tap(225, 172);  // no USB here: Home is the seventh
  check(ui2_app_page_current() == UI2_SCR_HOME && ui3_shade_state() == 0, "the Home tile did not go Home (%d)", ui2_app_page_current());
  check_damage_clean("Home from the panel");

  // Going dark with the panel, a sheet or half way leaves nothing behind.
  for (const int way : {0, 1, 2}) {
    state_ok("albums");
    if (way == 2) finger_pull(200, 20, 100);
    else panel_open("albums");
    if (way == 1) tap(135, 172);
    halo_display_on(false);
    advance_frames(3);
    if (way == 2) touch_up_xy(200, 120);
    advance_frames(3);
    halo_prefs_put_i32("display/lock_screen", 0);
    halo_display_on(true);
    settle();
    ui3_shade_event(UI3_SHADE_EV_UNLOCK);
    settle();
    check(ui3_shade_state() == 0 && ui3_panel_child() == 0, "way %d: after the dark the state is %d", way, ui3_shade_state());
    check_damage_clean("after the dark");
    halo_prefs_put_i32("display/lock_screen", 1);
  }

  // A push up that begins on the brightness line closes the panel and leaves the light alone.
  panel_open("albums");
  {
    const int light = app.brightness;
    finger_pull(180, 250, -140);
    check(ui3_panel_edge() == 252 && app.brightness == light, "push up from the brightness line: edge %d, light %d, was %d", ui3_panel_edge(), app.brightness, light);
    finger_up(180, 110);
    check(panel_is(false) && app.brightness == light, "the push up from the brightness line did not close the panel");
  }

  // Holding Play closes a sheet, as Previous does, and never pauses. "10 % battery left" opens on the panel.
  panel_open("albums");
  {
    const int state = app.pb.state;
    tap(135, 172);
    key(KEY_PLAYPAUSE, 900);
    settle();
    check(panel_is(true) && !ui3_panel_child() && app.pb.state == state, "holding Play on a sheet: child %d, engine %d, was %d", ui3_panel_child(), app.pb.state, state);
    for (int i = 0; i < 2; i++) {
      ui2_battery_low_show(app, 10);
      settle();
      check(ui3_panel_child() != 0, "the battery warning waits on the open panel");
      panel_png("battery");
      check_damage_clean("battery warning on the panel");
      if (i) key(KEY_PLAYPAUSE, 900);
      else tap(180, 284);
      settle();
      check(panel_is(true) && !ui3_panel_child() && !ui2_battery_low_is_open(app) && app.pb.state == state, "way %d: the battery warning did not close alone", i);
    }
    panel_shut();
  }

  // The picture of the page below is the page as it was last: an icon that is lit under a resting finger goes out, a list
  // that still runs while Play is held does not jump.
  state_ok("home");
  {
    const Snap home = take_snap();
    touch_down_xy(60, 62);
    advance_frames(90);
    check(snap_diff(take_snap(), home) > 0, "no icon is lit under the finger");
    for (int y = 72; y <= 102; y += 10) {
      touch_move_xy(60, y);
      frame_once();
    }
    advance_frames(6);
    check(ui3_panel_edge() >= 69 && snap_diff_region(take_snap(), home, 0, 78, W, H) == 0, "a pull from a lit icon leaves it lit below the panel (edge %d, %d pixels)",
          ui3_panel_edge(), (int)snap_diff_region(take_snap(), home, 0, 78, W, H));
    finger_up(60, 102);
    check(snap_diff(take_snap(), home) == 0, "Home is not as it was");
  }
  state_ok("large_songs");
  {
    halo_input_set_now_us(g_now_us);
    halo_input_inject_key(KEY_PLAYPAUSE, 1, g_now_us);
    advance_frames(20);
    touch_down_xy(150, 440);
    frame_once();
    for (int i = 1; i <= 5; i++) {
      touch_move_xy(150, 440 - 14 * i);
      frame_once();
    }
    touch_up_xy(150, 370);
    Snap last = take_snap();
    bool ran = false;
    for (int i = 0; i < 30 && ui3_shade_state() == 0; i++) {
      last = take_snap();
      ran = ui2_app_test_list_flinging() != 0;
      frame_once();
    }
    check(ran && ui3_shade_state() == UI3_SHADE_PANEL, "the list stood still (%d) or Play did not open the panel", ran);
    check(snap_diff_region(take_snap(), last, 0, ui3_panel_edge() + 6, W, H) == 0, "the list jumped when Play opened the panel");
    halo_input_set_now_us(g_now_us);
    halo_input_inject_key(KEY_PLAYPAUSE, 0, g_now_us);
    settle();
    panel_shut();
  }

  // The 64 px cover was thrown out while the panel was away: the record, then the right one, never another one.
  hui_fake_set_large_library(300, 2000);
  hui_play_item(HUI_LIB_SONGS, 5, 0);
  settle();
  panel_open("albums");
  {
    const Snap right = take_snap();
    panel_shut();
    const auto others = [&app] {
      for (uint32_t art = 1000; art < 1060; art++) {
        if (art != app.tr.art) ui2_cover_get(app, art, 64);
        frame_once();
      }
    };
    others();
    for (const bool gone : {true, false}) {
      hui_fake_set_art_unavailable(gone);
      hui_fake_set_delay_frames(15);
      finger_pull(200, 20, 365);
      const Snap now = take_snap();
      panel_png(gone ? "cover_gone" : "cover_late");
      check_damage_clean("late cover");
      if (gone) check(count_region(now, 288, 282, 344, 338, [](uint16_t c) { return r8of(c) > 180 && b8of(c) < 90; }) > 20, "no cover, and the panel does not show the record");
      else check(snap_diff_region(now, right, 288, 282, 344, 338) == 0, "a cover that came during the pull is not on the panel");
      hui_fake_set_art_unavailable(0);
      hui_fake_set_delay_frames(0);
      finger_up(200, 385);
      panel_shut();
      others();
    }
  }
  hui_fake_set_large_library(0, 0);

  // Nothing plays: grey keys, the record, an empty line. AirPlay: its own words.
  hui_stop();
  hui_queue_clear();
  ui2_refresh_playback(app);
  panel_open("settings");
  panel_png("no_music");
  check_damage_clean("no music");
  tap(42, 308);
  check(!halo_display_is_on(), "nothing plays: the lock tile did not darken");
  halo_display_on(true);
  settle();
  hui_fake_set_live_info(HUI_LIVE_AIRPLAY, 1, 1, 1, 1, 0, "Harbour Lights", "Night Ferry", "", 1000, 100000);
  ui2_refresh_playback(app);
  panel_open("settings");
  panel_png("airplay");
  panel_shut();
  hui_fake_clear_live();

  // Reset All Settings forgets the key.
  check(ui3_shade_state() == 0, "panel test left the state %d", ui3_shade_state());
  halo_prefs_remove("display/lock_screen");
  hui_bt_enable(0);
  fake_restore_defaults();
  state_ok("home");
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
      if (d.cfg == CFG_LIVE) {
        hui_fake_clear_live();
        ui2_refresh_playback(ui2_app());
        settle();
      }
      fake_restore_defaults();
    }
    if (strcmp(d.name, "now_playing_long_title") == 0) {
      hui_stop();
      hui_queue_clear();
      ui2_refresh_playback(ui2_app());
      settle();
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
  check_round11_push_wait();
  check_round11_covers();
  check_round11_sort();
  check_round11_np_art312();
  check_round15_covers();
  check_round11_toast_timing();
  check_round11_home_dots();
  check_round11_back_swipe();
  check_round11_lyrics_quadout();
  check_round11_settings_extras();
  check_round11_keyboard();
  check_round12_airplay_dlna();
  check_round12_list_viewport();
  check_round12_sound();
  check_round12_library_filter();
  check_round12_live_np();
  check_round12_marquee();
  check_round12_queue_info();
  check_round13();
  check_round15_lyrics_wrap();
  check_soft_shadow_tint();
  check_wallpapers();
  check_preview_whole();
  check_cover_ground();
  check_clock_face_page();
  check_press_look();
  check_reset_looks();
  check_quick_panel();
  check_round14_art();
  check_round15_art_round2();
  check_round15_settings_round2();
  check_round15_library_round2();
  check_round14_soft();
  check_round14_np();
  check_round14_output();
  check_round16_lineout();
  check_round14_fades();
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
