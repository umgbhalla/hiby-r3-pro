// halo_diagnostics.cpp — live system data for the Halo Diagnostics screen.
// Owned by halo-diagnostics. See halo_diagnostics.h for the contract and sources.
//
// Static/host only; no LVGL, no direct framebuffer/ioctl access, no device-only
// syscalls. Everything goes through plain files with overridable paths and weak
// hooks to halo_hiby/hiby_display so this TU links on its own for host tests.
//
// On missing files nothing is fabricated: ok flags stay false, percent is -1,
// fps/cpu are -1.0f and formatting yields "unavailable".

#include "halo_diagnostics.h"

#include "halo_hiby.h"
#include "hiby_display.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// ===========================================================================
// Weak defaults for optional providers
// ===========================================================================
// The full port links strong definitions in halo_hiby.cpp and hiby_display
// (real or host stub). Standalone host tests can link just this file; then the
// flags below tell halo_diag_read() that frame stats are genuinely unavailable.
static bool g_stats_provider_missing;
static bool g_display_provider_missing;

extern "C" __attribute__((weak)) void halo_hiby_get_stats(struct HaloHibyStats *out) {
  g_stats_provider_missing = true;
  if (out) memset(out, 0, sizeof *out);
}

extern "C" __attribute__((weak)) void hiby_display_stats(HibyDisplayStats *out) {
  g_display_provider_missing = true;
  if (out) memset(out, 0, sizeof *out);
}

// ===========================================================================
// Resolved paths
// ===========================================================================
static char g_in_bat[256], g_in_usb[256], g_in_mem[256], g_in_stat[256], g_in_load[256],
    g_in_uptime[256];
static char g_bat_dir[256] = "/sys/class/power_supply/battery";
static char g_usb_dir[256] = "/sys/class/power_supply/usb";
static char g_mem_path[256] = "/proc/meminfo";
static char g_stat_path[256] = "/proc/stat";
static char g_load_path[256] = "/proc/loadavg";
static char g_uptime_path[256] = "/proc/uptime";

static void copy_str(char *dst, size_t n, const char *src) {
  if (!dst || n == 0) return;
  snprintf(dst, n, "%s", src ? src : "");
}

static void resolve_paths(void) {
  copy_str(g_bat_dir, sizeof g_bat_dir,
           g_in_bat[0] ? g_in_bat : "/sys/class/power_supply/battery");
  copy_str(g_usb_dir, sizeof g_usb_dir, g_in_usb[0] ? g_in_usb : "/sys/class/power_supply/usb");
  copy_str(g_mem_path, sizeof g_mem_path, g_in_mem[0] ? g_in_mem : "/proc/meminfo");
  copy_str(g_stat_path, sizeof g_stat_path, g_in_stat[0] ? g_in_stat : "/proc/stat");
  copy_str(g_load_path, sizeof g_load_path, g_in_load[0] ? g_in_load : "/proc/loadavg");
  copy_str(g_uptime_path, sizeof g_uptime_path, g_in_uptime[0] ? g_in_uptime : "/proc/uptime");
}

// ===========================================================================
// Clocks
// ===========================================================================
static int64_t (*g_mono_fn)(void);
static int64_t (*g_real_fn)(void);

static uint64_t mono_us(void) {
  if (g_mono_fn) {
    int64_t v = g_mono_fn();
    return v > 0 ? (uint64_t)v : 0;
  }
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000);
  }
  return 0;
}

static int64_t realtime_sec(void) {
  if (g_real_fn) return g_real_fn();
  struct timespec ts;
  if (clock_gettime(CLOCK_REALTIME, &ts) == 0) return (int64_t)ts.tv_sec;
  return (int64_t)time(nullptr);
}

// ===========================================================================
// Small file helpers
// ===========================================================================
static bool read_text(const char *path, char *buf, size_t n) {
  if (!path || !*path || !buf || n < 2) return false;
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  ssize_t got = read(fd, buf, n - 1);
  close(fd);
  if (got <= 0) {
    buf[0] = 0;
    return false;
  }
  buf[got] = 0;
  while (got > 0 && (buf[got - 1] == '\n' || buf[got - 1] == '\r' || buf[got - 1] == ' ' ||
                     buf[got - 1] == '\t')) {
    buf[--got] = 0;
  }
  return true;
}

static bool parse_u64(const char *s, unsigned long long *out) {
  if (!s || !out) return false;
  while (*s == ' ' || *s == '\t') s++;
  if (!*s || *s == '-') return false;
  errno = 0;
  char *end = nullptr;
  unsigned long long v = strtoull(s, &end, 10);
  if (end == s || errno != 0) return false;
  while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') end++;
  if (*end != 0) return false;
  *out = v;
  return true;
}

static bool read_u64_file(const char *path, unsigned long long *out) {
  char b[64];
  if (!read_text(path, b, sizeof b)) return false;
  return parse_u64(b, out);
}

// /proc/meminfo style: "MemTotal:       57212 kB" (number, optional kB, newline).
static bool parse_kb(const char *s, unsigned long long *out) {
  if (!s || !out) return false;
  while (*s == ' ' || *s == '\t') s++;
  if (!*s || *s == '-') return false;
  errno = 0;
  char *end = nullptr;
  unsigned long long v = strtoull(s, &end, 10);
  if (end == s || errno != 0) return false;
  while (*end == ' ' || *end == '\t') end++;
  if (strncmp(end, "kB", 2) == 0) end += 2;
  while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') end++;
  if (*end != 0) return false;
  *out = v;
  return true;
}

static void join_path(char *out, size_t n, const char *dir, const char *leaf) {
  if (!out || n == 0) return;
  if (!dir) dir = "";
  size_t len = strlen(dir);
  const char *sep = (len > 0 && dir[len - 1] == '/') ? "" : "/";
  snprintf(out, n, "%s%s%s", dir, sep, leaf);
}

// ===========================================================================
// Delta / cache state
// ===========================================================================
static bool g_have_window;
static uint64_t g_window_start_us;

static bool g_have_prev_cpu;
static uint64_t g_prev_cpu_total, g_prev_cpu_idle;
static bool g_cpu_ok;
static float g_cpu_pct;
static uint16_t g_cpu_cores;

static bool g_have_prev_stats;
static uint32_t g_prev_frames, g_prev_dirty;
static uint32_t g_prev_dpresents;
static bool g_fps_ok, g_loop_fps_ok, g_dirty_fps_ok;
static float g_fps, g_loop_fps, g_dirty_fps;

// ===========================================================================
// Battery (direct CW2015 sysfs, configurable dirs; never axp_battery)
// ===========================================================================
static void read_battery(HaloDiagnostics *d) {
  d->battery_percent = -1;
  snprintf(d->battery_status, sizeof d->battery_status, "Unavailable");

  char path[384], buf[64];

  // capacity (%)
  join_path(path, sizeof path, g_bat_dir, "capacity");
  unsigned long long v = 0;
  if (read_u64_file(path, &v)) {
    d->battery_percent_ok = true;
    d->battery_percent = (int8_t)(v > 100 ? 100 : v);
  }

  // voltage_now (uV -> mV)
  join_path(path, sizeof path, g_bat_dir, "voltage_now");
  if (read_u64_file(path, &v)) {
    if (v > 0) {
      unsigned long long mv = v / 1000ULL;
      if (mv > 65535ULL) mv = 65535ULL;
      d->battery_mv_ok = true;
      d->battery_mv = (uint16_t)mv;
    }
  }

  // status ("Charging", "Discharging", "Full", "Not charging", ...)
  join_path(path, sizeof path, g_bat_dir, "status");
  if (read_text(path, buf, sizeof buf) && buf[0]) {
    d->battery_status_ok = true;
    copy_str(d->battery_status, sizeof d->battery_status, buf);
    d->battery_charging_ok = true;
    d->battery_charging = strcmp(buf, "Charging") == 0;
  }

  // present
  join_path(path, sizeof path, g_bat_dir, "present");
  if (read_u64_file(path, &v)) {
    d->battery_present_ok = true;
    d->battery_present = (v == 1) || d->battery_mv_ok;
  } else if (d->battery_mv_ok) {
    d->battery_present_ok = true;
    d->battery_present = d->battery_mv > 0;
  }

  // usb online + vbus voltage
  join_path(path, sizeof path, g_usb_dir, "online");
  if (read_u64_file(path, &v)) {
    d->usb_online_ok = true;
    d->usb_online = v == 1;
  }
  join_path(path, sizeof path, g_usb_dir, "voltage_now");
  if (read_u64_file(path, &v) && v > 0) {
    unsigned long long mv = v / 1000ULL;
    if (mv > 65535ULL) mv = 65535ULL;
    d->vbus_ok = true;
    d->vbus_mv = (uint16_t)mv;
  }

  d->battery_ok = d->battery_percent_ok || d->battery_mv_ok || d->battery_status_ok;
}

// ===========================================================================
// Memory (/proc/meminfo)
// ===========================================================================
static void read_memory(HaloDiagnostics *d) {
  char buf[4096];
  if (!read_text(g_mem_path, buf, sizeof buf)) return;

  unsigned long long total = 0, avail = 0, avail_explicit = 0;
  unsigned long long free_kb = 0, buffers = 0, cached = 0, sreclaim = 0;
  bool have_total = false, have_avail = false, have_free = false;

  char *p = buf;
  while (p && *p) {
    char *e = strchr(p, '\n');
    if (e) *e = 0;
    unsigned long long v = 0;
    if (strncmp(p, "MemTotal:", 9) == 0) {
      if (parse_kb(p + 9, &v)) {
        total = v;
        have_total = true;
      }
    } else if (strncmp(p, "MemAvailable:", 13) == 0) {
      if (parse_kb(p + 13, &v)) {
        avail_explicit = v;
        have_avail = true;
      }
    } else if (strncmp(p, "MemFree:", 8) == 0) {
      if (parse_kb(p + 8, &v)) {
        free_kb = v;
        have_free = true;
      }
    } else if (strncmp(p, "Buffers:", 8) == 0) {
      if (parse_kb(p + 8, &v)) buffers = v;
    } else if (strncmp(p, "Cached:", 7) == 0) {
      if (parse_kb(p + 7, &v)) cached = v;
    } else if (strncmp(p, "SReclaimable:", 13) == 0) {
      if (parse_kb(p + 13, &v)) sreclaim = v;
    }
    if (!e) break;
    p = e + 1;
  }

  if (!have_total || total == 0) return;
  if (have_avail) {
    avail = avail_explicit;
  } else if (have_free) {
    // Linux 3.10 has no MemAvailable.
    avail = free_kb + buffers + cached + sreclaim;
  } else {
    return;
  }
  if (avail > total) avail = total;

  unsigned long long used = total - avail;
  d->mem_ok = true;
  d->mem_total_kb = total > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)total;
  d->mem_avail_kb = avail > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)avail;
  d->mem_used_kb = used > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)used;
  d->mem_used_pct =
      (uint8_t)(used * 100ULL / total > 100ULL ? 100 : used * 100ULL / total);
}

// ===========================================================================
// CPU (/proc/stat) and loadavg
// ===========================================================================
static bool parse_cpu_line(char *buf, uint64_t *total_out, uint64_t *idle_out,
                           uint16_t *cores_out) {
  char *p = buf;
  bool got_cpu = false;
  uint16_t cores = 0;
  *total_out = 0;
  *idle_out = 0;

  while (p && *p) {
    char *e = strchr(p, '\n');
    if (e) *e = 0;
    if (!got_cpu && strncmp(p, "cpu ", 4) == 0) {
      unsigned long long vals[8] = {0};
      int nf = 0;
      const char *q = p + 4;
      while (nf < 8) {
        while (*q == ' ' || *q == '\t') q++;
        if (!*q) break;
        char *end = nullptr;
        unsigned long long v = strtoull(q, &end, 10);
        if (end == q) break;
        vals[nf++] = v;
        q = end;
      }
      if (nf >= 4) {
        unsigned long long total = 0;
        for (int i = 0; i < nf; i++) total += vals[i];
        *total_out = (uint64_t)total;
        *idle_out = (uint64_t)(vals[3] + (nf > 4 ? vals[4] : 0));
        got_cpu = true;
      }
    } else if (strncmp(p, "cpu", 3) == 0 && p[3] >= '0' && p[3] <= '9') {
      cores++;
    }
    if (!e) break;
    p = e + 1;
  }
  if (!got_cpu) return false;
  if (cores_out) *cores_out = cores;
  return true;
}

static bool cpu_sample(uint64_t *total, uint64_t *idle, uint16_t *cores) {
  char buf[4096];
  if (!read_text(g_stat_path, buf, sizeof buf)) return false;
  return parse_cpu_line(buf, total, idle, cores);
}

static void update_cpu_delta(void) {
  uint64_t total = 0, idle = 0;
  uint16_t cores = 0;
  if (!cpu_sample(&total, &idle, &cores)) {
    g_cpu_ok = false;
    g_cpu_pct = -1.0f;
    g_have_prev_cpu = false;
    g_cpu_cores = 0;
    return;
  }
  g_cpu_cores = cores;
  if (g_have_prev_cpu && total > g_prev_cpu_total && idle >= g_prev_cpu_idle) {
    uint64_t dt = total - g_prev_cpu_total;
    uint64_t di = idle - g_prev_cpu_idle;
    if (dt > 0 && di <= dt) {
      float pct = (float)(dt - di) * 100.0f / (float)dt;
      if (pct < 0.0f) pct = 0.0f;
      if (pct > 100.0f) pct = 100.0f;
      g_cpu_ok = true;
      g_cpu_pct = pct;
    } else {
      // Idle counter jumped unexpectedly: treat as invalid rather than fake.
      g_cpu_ok = false;
      g_cpu_pct = -1.0f;
    }
  } else {
    // First sample or no elapsed jiffies: wait for a delta.
    g_cpu_ok = false;
    g_cpu_pct = -1.0f;
  }
  g_prev_cpu_total = total;
  g_prev_cpu_idle = idle;
  g_have_prev_cpu = true;
}

static void read_loadavg(HaloDiagnostics *d) {
  char buf[128];
  if (!read_text(g_load_path, buf, sizeof buf)) return;
  float a = 0, b = 0, c = 0;
  if (sscanf(buf, "%f %f %f", &a, &b, &c) == 3) {
    d->load_ok = true;
    d->load1 = a;
    d->load5 = b;
    d->load15 = c;
  }
}

// ===========================================================================
// Uptime / wall clock
// ===========================================================================
static void read_uptime(HaloDiagnostics *d) {
  char buf[128];
  if (!read_text(g_uptime_path, buf, sizeof buf)) return;
  char *end = nullptr;
  errno = 0;
  double up = strtod(buf, &end);
  if (end == buf || errno != 0 || up < 0.0) return;
  if (up > 1.0e15) up = 1.0e15;
  d->uptime_ok = true;
  d->uptime_s = (uint64_t)up;
}

static void read_clock(HaloDiagnostics *d) {
  int64_t t = realtime_sec();
  d->clock_unix = t;
  d->clock_ok = t > (int64_t)HALO_DIAG_CLOCK_VALID_MIN;
}

// ===========================================================================
// Frame / display stats and FPS deltas
// ===========================================================================
struct FrameNow {
  bool stats_present, display_present;
  struct HaloHibyStats hs;
  HibyDisplayStats ds;
};

static void fetch_frame_stats(FrameNow *f) {
  memset(f, 0, sizeof *f);
  g_stats_provider_missing = false;
  halo_hiby_get_stats(&f->hs);
  f->stats_present = !g_stats_provider_missing;
  g_display_provider_missing = false;
  hiby_display_stats(&f->ds);
  f->display_present = !g_display_provider_missing;
}

static void update_fps_delta(const FrameNow *f, uint64_t now_us) {
  uint32_t presents = f->display_present ? f->ds.presents : f->hs.presents;
  bool can_fps = f->display_present || f->stats_present;
  bool active = can_fps && (f->hs.frames > 0 || f->ds.presents > 0);

  if (g_have_prev_stats && active && g_window_start_us > 0) {
    uint64_t elapsed = now_us >= g_window_start_us ? now_us - g_window_start_us : 0;
    if (elapsed >= HALO_DIAG_WINDOW_US) {
      float dt = (float)elapsed / 1000000.0f;
      if (dt > 0.0f) {
        uint32_t dp = presents - g_prev_dpresents;
        uint32_t df = f->hs.frames - g_prev_frames;
        uint32_t dd = f->hs.dirty_frames - g_prev_dirty;
        // Wrap-safe deltas: a smaller counter means the stats were reset.
        if (presents < g_prev_dpresents) dp = 0;
        if (f->hs.frames < g_prev_frames) df = 0;
        if (f->hs.dirty_frames < g_prev_dirty) dd = 0;
        g_fps_ok = can_fps;
        g_fps = (float)dp / dt;
        g_loop_fps_ok = f->stats_present;
        g_loop_fps = (float)df / dt;
        g_dirty_fps_ok = f->stats_present;
        g_dirty_fps = (float)dd / dt;
      }
    }
  } else if (!active) {
    g_fps_ok = g_loop_fps_ok = g_dirty_fps_ok = false;
    g_fps = g_loop_fps = g_dirty_fps = -1.0f;
  }

  g_prev_frames = f->hs.frames;
  g_prev_dirty = f->hs.dirty_frames;
  g_prev_dpresents = presents;
  g_have_prev_stats = true;
}

// ===========================================================================
// Public API
// ===========================================================================
void halo_diag_reset(void) {
  g_have_window = false;
  g_window_start_us = 0;
  g_have_prev_cpu = false;
  g_prev_cpu_total = g_prev_cpu_idle = 0;
  g_cpu_ok = false;
  g_cpu_pct = -1.0f;
  g_cpu_cores = 0;
  g_have_prev_stats = false;
  g_prev_frames = g_prev_dirty = g_prev_dpresents = 0;
  g_fps_ok = g_loop_fps_ok = g_dirty_fps_ok = false;
  g_fps = g_loop_fps = g_dirty_fps = -1.0f;
}

void halo_diag_set_paths(const HaloDiagPaths *p) {
  copy_str(g_in_bat, sizeof g_in_bat, p ? p->battery_dir : nullptr);
  copy_str(g_in_usb, sizeof g_in_usb, p ? p->usb_dir : nullptr);
  copy_str(g_in_mem, sizeof g_in_mem, p ? p->meminfo_path : nullptr);
  copy_str(g_in_stat, sizeof g_in_stat, p ? p->stat_path : nullptr);
  copy_str(g_in_load, sizeof g_in_load, p ? p->loadavg_path : nullptr);
  copy_str(g_in_uptime, sizeof g_in_uptime, p ? p->uptime_path : nullptr);
  resolve_paths();
  halo_diag_reset();
}

void halo_diag_set_clock(const HaloDiagClock *c) {
  g_mono_fn = c ? c->monotonic_us : nullptr;
  g_real_fn = c ? c->realtime_sec : nullptr;
  halo_diag_reset();
}

int halo_diag_read(HaloDiagnostics *out) {
  if (!out) return 0;
  memset(out, 0, sizeof *out);
  out->battery_percent = -1;
  snprintf(out->battery_status, sizeof out->battery_status, "Unavailable");
  out->cpu_percent = -1.0f;
  out->fps = out->loop_fps = out->dirty_fps = -1.0f;

  const uint64_t now_us = mono_us();
  const bool window_due =
      !g_have_window || now_us >= g_window_start_us + HALO_DIAG_WINDOW_US;

  out->sample_ms = now_us / 1000ULL;

  read_battery(out);
  read_memory(out);
  read_uptime(out);
  read_clock(out);
  read_loadavg(out);

  FrameNow f;
  fetch_frame_stats(&f);

  if (window_due) {
    update_cpu_delta();
    update_fps_delta(&f, now_us);
    g_window_start_us = now_us;
    g_have_window = true;
  }

  // CPU values (cached between window samples)
  out->cpu_ok = g_cpu_ok;
  out->cpu_percent = g_cpu_ok ? g_cpu_pct : -1.0f;
  out->cpu_cores = g_cpu_cores;

  // Frame counters are snapshot totals, fresh on every call.
  out->stats_ok = f.stats_present;
  if (f.stats_present) {
    out->frames = f.hs.frames;
    out->clean_frames = f.hs.clean_frames;
    out->dirty_frames = f.hs.dirty_frames;
    out->spans = f.hs.spans;
    out->drawn_pixels = f.hs.pixels;
    out->presents = f.hs.presents;
    out->long_frames = f.hs.long_frames;
  }
  out->display_stats_ok = f.display_present;
  if (f.display_present) {
    out->display_presents = f.ds.presents;
    out->display_pixels = f.ds.pixels;
    out->eof_timeouts = f.ds.eof_timeouts;
    out->copy_ms = f.ds.copy_ms;
    out->wait_ms = f.ds.wait_ms;
  }
  out->fps_ok = g_fps_ok;
  out->fps = g_fps_ok ? g_fps : -1.0f;
  out->loop_fps_ok = g_loop_fps_ok;
  out->loop_fps = g_loop_fps_ok ? g_loop_fps : -1.0f;
  out->dirty_fps_ok = g_dirty_fps_ok;
  out->dirty_fps = g_dirty_fps_ok ? g_dirty_fps : -1.0f;

  int groups = 0;
  if (out->battery_ok) groups++;
  if (out->mem_ok) groups++;
  if (out->cpu_ok) groups++;
  if (out->fps_ok) groups++;
  if (out->uptime_ok) groups++;
  if (out->clock_ok) groups++;
  return groups;
}

// ===========================================================================
// Formatting helpers
// ===========================================================================
static const char *kUnavailable = "unavailable";

static int fmt_unavailable(char *buf, size_t n) {
  if (!buf || n == 0) return 0;
  int r = snprintf(buf, n, "%s", kUnavailable);
  return r > 0 ? r : 0;
}

int halo_diag_format_percent(char *buf, size_t n, bool ok, int percent) {
  if (!buf || n == 0) return 0;
  if (!ok || percent < 0 || percent > 100) return fmt_unavailable(buf, n);
  int r = snprintf(buf, n, "%d%%", percent);
  return r > 0 ? r : 0;
}

int halo_diag_format_voltage(char *buf, size_t n, bool ok, unsigned mv) {
  if (!buf || n == 0) return 0;
  if (!ok || mv == 0) return fmt_unavailable(buf, n);
  unsigned cv = (mv + 5u) / 10u;  // centivolts, rounded
  int r = snprintf(buf, n, "%u.%02u V", cv / 100u, cv % 100u);
  return r > 0 ? r : 0;
}

int halo_diag_format_status(char *buf, size_t n, const HaloDiagnostics *d) {
  if (!buf || n == 0) return 0;
  if (!d || !d->battery_status_ok || !d->battery_status[0]) return fmt_unavailable(buf, n);
  int r = snprintf(buf, n, "%s", d->battery_status);
  return r > 0 ? r : 0;
}

int halo_diag_format_mem(char *buf, size_t n, const HaloDiagnostics *d) {
  if (!buf || n == 0) return 0;
  if (!d || !d->mem_ok) return fmt_unavailable(buf, n);
  double used_mb = (double)d->mem_used_kb / 1024.0;
  double total_mb = (double)d->mem_total_kb / 1024.0;
  int r = snprintf(buf, n, "%.1f / %.1f MB", used_mb, total_mb);
  return r > 0 ? r : 0;
}

int halo_diag_format_cpu(char *buf, size_t n, const HaloDiagnostics *d) {
  if (!buf || n == 0) return 0;
  if (!d || !d->cpu_ok || d->cpu_percent < 0.0f) return fmt_unavailable(buf, n);
  float pct = d->cpu_percent;
  if (pct > 100.0f) pct = 100.0f;
  int r = snprintf(buf, n, "%.0f%%", (double)pct);
  return r > 0 ? r : 0;
}

int halo_diag_format_fps(char *buf, size_t n, const HaloDiagnostics *d) {
  if (!buf || n == 0) return 0;
  if (!d || !d->fps_ok || d->fps < 0.0f) return fmt_unavailable(buf, n);
  int r = snprintf(buf, n, "%.1f fps", (double)d->fps);
  return r > 0 ? r : 0;
}

int halo_diag_format_uptime(char *buf, size_t n, const HaloDiagnostics *d) {
  if (!buf || n == 0) return 0;
  if (!d || !d->uptime_ok) return fmt_unavailable(buf, n);
  unsigned long long s = (unsigned long long)d->uptime_s;
  int r;
  if (s >= 86400ULL) {
    r = snprintf(buf, n, "%llud %lluh", s / 86400ULL, (s % 86400ULL) / 3600ULL);
  } else if (s >= 3600ULL) {
    r = snprintf(buf, n, "%lluh %02llum", s / 3600ULL, (s % 3600ULL) / 60ULL);
  } else if (s >= 60ULL) {
    r = snprintf(buf, n, "%llum %02llus", s / 60ULL, s % 60ULL);
  } else {
    r = snprintf(buf, n, "%llus", s);
  }
  return r > 0 ? r : 0;
}

int halo_diag_format_clock(char *buf, size_t n, const HaloDiagnostics *d) {
  if (!buf || n == 0) return 0;
  if (!d || !d->clock_ok) return fmt_unavailable(buf, n);
  time_t t = (time_t)d->clock_unix;
  struct tm tmv;
  if (!localtime_r(&t, &tmv)) return fmt_unavailable(buf, n);
  int r = snprintf(buf, n, "%04d-%02d-%02d %02d:%02d", tmv.tm_year + 1900, tmv.tm_mon + 1,
                   tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
  return r > 0 ? r : 0;
}

int halo_diag_format_load(char *buf, size_t n, const HaloDiagnostics *d) {
  if (!buf || n == 0) return 0;
  if (!d || !d->load_ok) return fmt_unavailable(buf, n);
  int r = snprintf(buf, n, "%.2f %.2f %.2f", (double)d->load1, (double)d->load5,
                   (double)d->load15);
  return r > 0 ? r : 0;
}
