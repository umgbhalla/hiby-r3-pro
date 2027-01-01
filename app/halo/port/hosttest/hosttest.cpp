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

static void drag(int x0, int y0, int x1, int y1, int move_frames = 10) {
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
static std::string s_full_bat, s_full_usb, s_full_mem, s_full_stat, s_full_load, s_full_up;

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

static void setup_fixtures(void) {
  g_fx = g_out + "/fixtures";
  mkdir_p(g_fx);
  mkdir_p(g_fx + "/sys");
  mkdir_p(g_fx + "/full/battery");
  mkdir_p(g_fx + "/full/usb");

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
static uint16_t col_text(void) { return (uint16_t)halo_565(0xF0F0F0); }
static uint16_t col_text2(void) { return (uint16_t)halo_565(0xA0A0A0); }
static uint16_t col_accent(void) { return (uint16_t)halo_565(0x48A4F8); }
static uint16_t col_dim(void) { return (uint16_t)halo_565(0x787878); }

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

static const char *const kStateNames[32] = {
    "home",           "home_page1",   "home_page2",     "now_playing",  "now_playing_playing",
    "now_playing_paused", "now_playing_strip", "now_playing_queue", "queue_panel", "queue",
    "diagnostics",    "settings",     "search",         "search_keyboard", "search_results",
    "rescan_running", "eq",           "disabled_bt",    "disabled_wifi", "disabled_usb",
    "disabled_dsd",   "storage",      "about",          "bluetooth",    "wifi",
    "usb_mode",       "dsd_mode",     "language",       "sleep_timer",  "folder",
    "folder_songs",   "playlist_songs",
};

static const int kStateCur[32] = {
    0, 0, 0, 17, 17, 17, 17, 17, 17, 16,
    37, 18, 14, 14, 15,
    35, 19, 30, 31, 29,
    20, 34, 36, 30, 31,
    29, 20, 33, 32, 8,
    9, 11,
};

static const bool kStateLive[32] = {
    false, false, false, true, true, false, true, false, false, false,
    true, false, false, false, false,
    true, false, false, false, false,
    false, false, false, false, false,
    false, false, false, false, false,
    false, false,
};

// ---------------------------------------------------------------------------
// Specific geometry / interaction checks
// ---------------------------------------------------------------------------
static void check_album_row_rhythm(void) {
  halo_music_ui_screen_show(3);  // Albums
  settle();
  Snap s = take_snap();
  uint16_t surf = col_surf();
  // Cover tiles: 48x48 surface rounded rect at x=36, y=ry+32 (ry=88+i*64).
  // Scan column x=18 (inside tile, outside central icon) for exact surface runs.
  std::vector<int> centers;
  bool in = false;
  int start = 0;
  for (int y = 80; y < H; y++) {
    bool is = s.fb[y * W + 18] == surf;
    if (is && !in) {
      in = true;
      start = y;
    } else if (!is && in) {
      in = false;
      int end = y - 1;
      if (end - start + 1 >= 30) centers.push_back((start + end) / 2);
    }
  }
  if (in) {
    int end = H - 1;
    if (end - start + 1 >= 30) centers.push_back((start + end) / 2);
  }
  logf("// albums cover tile centers:");
  for (int c : centers) logf(" %d", c);
  logf("\n");
  check(centers.size() >= 5, "albums: expected >=5 cover tiles, found %zu", centers.size());
  if (centers.size() >= 2) {
    for (size_t i = 0; i < centers.size(); i++) {
      int expect = 120 + (int)i * 64;
      check(abs(centers[i] - expect) <= 2, "albums: cover tile %zu center y=%d expected %d", i, centers[i], expect);
      if (i > 0) check(abs((centers[i] - centers[i - 1]) - 64) <= 1, "albums: row pitch %d != 64",
                       centers[i] - centers[i - 1]);
    }
  }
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
  int cover_miny = H, cover_maxy = -1, cover_minx = W, cover_maxx = -1;
  int surf_in_header = 0;
  for (int y = 32; y < 88; y++) {
    for (int x = 0; x < W; x++)
      if (s.fb[y * W + x] == surf) surf_in_header++;
  }
  for (int y = 88; y < 320; y++) {
    for (int x = 60; x < 300; x++) {
      if (s.fb[y * W + x] == surf) {
        if (y < cover_miny) cover_miny = y;
        if (y > cover_maxy) cover_maxy = y;
        if (x < cover_minx) cover_minx = x;
        if (x > cover_maxx) cover_maxx = x;
      }
    }
  }
  logf("// NP back arrow bbox x=%d..%d y=%d..%d; cover surface bbox x=%d..%d y=%d..%d; header surf px=%d\n",
       arrow_minx, arrow_maxx, arrow_miny, arrow_maxy, cover_minx, cover_maxx, cover_miny, cover_maxy,
       surf_in_header);
  check(arrow_maxy >= 0 && cover_miny < H, "NP: arrow or cover missing (arrow maxy=%d cover miny=%d)", arrow_maxy,
        cover_miny);
  check(arrow_maxy < cover_miny, "NP: back arrow (maxy=%d) overlaps/touches cover (miny=%d)", arrow_maxy,
        cover_miny);
  check(cover_miny >= 90 && cover_miny <= 94, "NP: cover top y=%d expected ~90 (below header y88)", cover_miny);
  check(cover_maxx - cover_minx >= 190 && cover_maxx - cover_minx <= 206, "NP: cover width %d expected ~200",
        cover_maxx - cover_minx + 1);
  check(cover_maxy - cover_miny >= 190 && cover_maxy - cover_miny <= 206, "NP: cover height %d expected ~200",
        cover_maxy - cover_miny + 1);
  check(surf_in_header == 0, "NP: cover/surface pixels inside header y32..87 (%d px)", surf_in_header);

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

  // Named test states (32).
  for (int i = 0; i < 32; i++) {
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
