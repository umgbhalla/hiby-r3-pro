// halo_system.cpp — HiBy R3 Pro system glue for the Halo port (item 4).
// See halo_system.h for the interface and ownership notes. No LVGL / Rockbox code.
//
// Hardware facts used (docs/re/k12-cw2015.md, k14-keys.md, docs/re/p43-power.md,
// docs/design/RENDERING-PRINCIPLES.md section 9, docs/design/UI-DESIGN-PRINCIPLES.md):
//  - Battery is the CW2015 power_supply named literally "battery":
//      /sys/class/power_supply/battery/{capacity,voltage_now,status,present}
//    PLUS /sys/class/power_supply/usb/{online,voltage_now}. NEVER use axp_battery.
//  - Backlight sysfs is /sys/class/backlight/pwm-backlight.0/brightness, raw 0..255.
//  - Display sleep is hiby_display_sleep(int on) ONLY; never ioctl SET_SLEEP (0x80044620).
//    Wake owes every pixel: hiby_display_invalidate(); backlight returns after the first
//    present (hiby_display handles the light_due ordering).
//  - Idle: dim 15 s, screen off 30 s (adjustable), then pretend standby 60 s on battery.
//    No echo mem / kernel suspend in v1, no CPU frequency control.
//  - Prefs: /data/hibyui/halo.prefs, HPRF binary (same format as proposal shim
//    Preferences.h), atomic temp + fsync + rename.
//  - Clocks: CLOCK_MONOTONIC via the shim's esp_timer_get_time() (same domain as touch
//    timestamps and millis/micros); CLOCK_REALTIME for the wall clock.

#include "halo_system.h"
#include "hiby_display.h"

#include <Halo.h>
#include <halo_internal.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <map>
#include <string>
#include <vector>

// Optional hooks to other port files. Weak default definitions so halo_system.cpp links
// on its own (host tests) and the strong definitions in halo_input.cpp / halo_hiby.cpp /
// halo_ui.cpp override them in the full port. C ABI matches halo_input.h.
extern "C" {
__attribute__((weak)) uint8_t halo_input_take_wake(void) { return 0; }
__attribute__((weak)) void halo_input_set_asleep(int asleep) { (void)asleep; }
}
__attribute__((weak)) uint32_t halo_us(void) { return (uint32_t)halo_system_monotonic_us(); }
__attribute__((weak)) void hu_swallow_touch(void) {}

#ifndef HALO_PREFS_PATH
#define HALO_PREFS_PATH "/data/hibyui/halo.prefs"
#endif
#ifndef HALO_CLOCK_VALID_MIN
#define HALO_CLOCK_VALID_MIN 1735689600LL  // 2025-01-01 UTC (HaloClock.h)
#endif
#ifndef HALO_BATTERY_DIR
#define HALO_BATTERY_DIR "/sys/class/power_supply/battery"
#endif
#ifndef HALO_USB_DIR
#define HALO_USB_DIR "/sys/class/power_supply/usb"
#endif
#ifndef HALO_BACKLIGHT_PATH
#define HALO_BACKLIGHT_PATH "/sys/class/backlight/pwm-backlight.0/brightness"
#endif

// ---------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------
static char g_in_bat[256] = "", g_in_usb[256] = "", g_in_bl[256] = "", g_in_prefs[256] = "",
            g_in_root[256] = "";
static char g_path_bat[256] = HALO_BATTERY_DIR, g_path_usb[256] = HALO_USB_DIR,
            g_path_bl[256] = HALO_BACKLIGHT_PATH, g_path_prefs[256] = HALO_PREFS_PATH;

static void copy_str(char *dst, size_t n, const char *src) {
  if (!dst || n == 0) return;
  if (!src) src = "";
  snprintf(dst, n, "%s", src);
}

static void resolve_one(char *out, size_t n, const char *explicit_path, const char *env_name,
                        const char *root, const char *rel_default, const char *abs_default) {
  if (explicit_path && *explicit_path) {
    copy_str(out, n, explicit_path);
    return;
  }
  if (env_name) {
    const char *e = getenv(env_name);
    if (e && *e) {
      copy_str(out, n, e);
      return;
    }
  }
  if (root && *root) {
    snprintf(out, n, "%s%s", root, rel_default);
    return;
  }
  copy_str(out, n, abs_default);
}

static void resolve_paths(void) {
  resolve_one(g_path_bat, sizeof g_path_bat, g_in_bat, "HALO_BATTERY_DIR", g_in_root,
              "/class/power_supply/battery", HALO_BATTERY_DIR);
  resolve_one(g_path_usb, sizeof g_path_usb, g_in_usb, "HALO_USB_DIR", g_in_root,
              "/class/power_supply/usb", HALO_USB_DIR);
  resolve_one(g_path_bl, sizeof g_path_bl, g_in_bl, "HALO_BACKLIGHT", g_in_root,
              "/class/backlight/pwm-backlight.0/brightness", HALO_BACKLIGHT_PATH);
  resolve_one(g_path_prefs, sizeof g_path_prefs, g_in_prefs, "HALO_PREFS", nullptr,
              nullptr, HALO_PREFS_PATH);
}

void halo_system_set_paths(const HibySystemPaths *paths) {
  copy_str(g_in_bat, sizeof g_in_bat, paths ? paths->battery_dir : nullptr);
  copy_str(g_in_usb, sizeof g_in_usb, paths ? paths->usb_dir : nullptr);
  copy_str(g_in_bl, sizeof g_in_bl, paths ? paths->backlight_path : nullptr);
  copy_str(g_in_prefs, sizeof g_in_prefs, paths ? paths->prefs_path : nullptr);
  copy_str(g_in_root, sizeof g_in_root, paths ? paths->sysfs_root : nullptr);
  resolve_paths();
}

// ---------------------------------------------------------------------------
// Clocks
// ---------------------------------------------------------------------------
static int64_t (*g_mono_fn)(void) = nullptr;
static int64_t (*g_real_fn)(void) = nullptr;

void halo_system_set_time_source(int64_t (*monotonic_us_fn)(void),
                                 int64_t (*realtime_sec_fn)(void)) {
  g_mono_fn = monotonic_us_fn;
  g_real_fn = realtime_sec_fn;
}

#ifndef HALO_SHIM_CPU_MHZ
// The browser shim only declares these and the old web port defined them. The Linux
// proposal shim defines them inline in Arduino.h/esp_timer.h; only provide them when the
// browser shim is in use (build.sh uses the Linux shim, so this branch is normally off).
static int64_t legacy_raw_us(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
  return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000);
}
int64_t esp_timer_get_time(void) {
  static const int64_t t0 = legacy_raw_us();
  return legacy_raw_us() - t0;
}
uint32_t millis(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
uint32_t micros(void) { return (uint32_t)esp_timer_get_time(); }
#endif

uint64_t halo_system_monotonic_us(void) {
  if (g_mono_fn) {
    int64_t v = g_mono_fn();
    return v > 0 ? (uint64_t)v : 0;
  }
  int64_t v = esp_timer_get_time();
  return v > 0 ? (uint64_t)v : 0;
}

uint64_t halo_system_monotonic_ms(void) { return halo_system_monotonic_us() / 1000ULL; }

int64_t halo_system_realtime_sec(void) {
  if (g_real_fn) return g_real_fn();
  struct timespec ts;
  if (clock_gettime(CLOCK_REALTIME, &ts) == 0) return (int64_t)ts.tv_sec;
  return (int64_t)time(nullptr);
}

int halo_system_set_realtime_sec(int64_t unix_sec) {
  if (g_real_fn) return -1;
  struct timespec ts;
  ts.tv_sec = (time_t)unix_sec;
  ts.tv_nsec = 0;
  if (clock_settime(CLOCK_REALTIME, &ts) == 0) return 0;
  struct timeval tv;
  tv.tv_sec = (time_t)unix_sec;
  tv.tv_usec = 0;
  return settimeofday(&tv, nullptr) == 0 ? 0 : -1;
}

bool halo_system_clock_valid(void) {
  return halo_system_realtime_sec() > (int64_t)HALO_CLOCK_VALID_MIN;
}

int halo_system_format_clock(char *buf, size_t n, bool h24) {
  if (!buf || n == 0) return 0;
  buf[0] = 0;
  time_t t = (time_t)halo_system_realtime_sec();
  struct tm tmv;
  if (!localtime_r(&t, &tmv)) return 0;
  int len;
  if (h24) {
    len = snprintf(buf, n, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
  } else {
    int hr = tmv.tm_hour % 12;
    if (hr == 0) hr = 12;
    len = snprintf(buf, n, "%d:%02d %s", hr, tmv.tm_min, tmv.tm_hour >= 12 ? "PM" : "AM");
  }
  return len > 0 ? len : 0;
}

int halo_system_format_date(char *buf, size_t n) {
  if (!buf || n == 0) return 0;
  buf[0] = 0;
  time_t t = (time_t)halo_system_realtime_sec();
  struct tm tmv;
  if (!localtime_r(&t, &tmv)) return 0;
  int len = snprintf(buf, n, "%04d-%02d-%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
  return len > 0 ? len : 0;
}

// ---------------------------------------------------------------------------
// Small file helpers
// ---------------------------------------------------------------------------
static bool read_text_file(const char *path, char *buf, size_t n) {
  if (!path || !*path || !buf || n == 0) return false;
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

static bool parse_i64(const char *s, long long *out) {
  if (!s || !out) return false;
  while (*s == ' ' || *s == '\t') s++;
  if (!*s) return false;
  errno = 0;
  char *end = nullptr;
  long long v = strtoll(s, &end, 10);
  if (end == s || errno != 0) return false;
  while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r') end++;
  if (*end != 0) return false;
  *out = v;
  return true;
}

static bool read_int_file(const char *path, long long *out) {
  char b[64];
  if (!read_text_file(path, b, sizeof b)) return false;
  return parse_i64(b, out);
}

static void write_int_file(const char *path, int v) {
  if (!path || !*path) return;
  char b[24];
  int n = snprintf(b, sizeof b, "%d\n", v);
  if (n <= 0) return;
  int fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0 && strncmp(path, "/sys/", 5) != 0) {
    // Host-test override path may not exist yet; never create anything under /sys.
    fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
  }
  if (fd < 0) return;
  ssize_t w = write(fd, b, (size_t)n);
  (void)w;
  close(fd);
}

static void warn_once(const char *what, const char *path) {
  static bool warned = false;
  if (warned) return;
  warned = true;
  if (path) fprintf(stderr, "halo_system: %s (%s)\n", what, path);
  else fprintf(stderr, "halo_system: %s\n", what);
}

// ---------------------------------------------------------------------------
// Battery (CW2015 "battery" supply only; 2 s cache)
// ---------------------------------------------------------------------------
static pthread_mutex_t g_bat_mu = PTHREAD_MUTEX_INITIALIZER;
static HibyBattery g_bat_cache;
static uint64_t g_bat_cache_ms;
static bool g_bat_cache_valid;

static void battery_refresh_locked(void) {
  HibyBattery b;
  memset(&b, 0, sizeof b);
  b.percent = -1;

  char p[384], buf[128];
  long long cap = -1, uv = 0;
  snprintf(p, sizeof p, "%s/capacity", g_path_bat);
  bool cap_ok = read_int_file(p, &cap);
  snprintf(p, sizeof p, "%s/voltage_now", g_path_bat);
  bool volt_ok = read_int_file(p, &uv);

  b.ok = cap_ok && volt_ok;
  if (cap_ok && cap >= 0) b.percent = (int8_t)(cap > 100 ? 100 : cap);
  else b.percent = -1;
  if (volt_ok && uv > 0) {
    long long mv = uv / 1000;
    if (mv < 0) mv = 0;
    if (mv > 65535) mv = 65535;
    b.mv = (uint16_t)mv;
  }

  snprintf(p, sizeof p, "%s/status", g_path_bat);
  if (read_text_file(p, buf, sizeof buf)) {
    b.charging = strcmp(buf, "Charging") == 0;
  }

  long long present = 0;
  snprintf(p, sizeof p, "%s/present", g_path_bat);
  bool present_ok = read_int_file(p, &present);
  b.present = (present_ok && present == 1) || b.mv > 0;

  long long online = 0;
  snprintf(p, sizeof p, "%s/online", g_path_usb);
  bool usb_ok = read_int_file(p, &online);
  b.usb = usb_ok && online == 1;

  long long uvb = 0;
  snprintf(p, sizeof p, "%s/voltage_now", g_path_usb);
  if (read_int_file(p, &uvb) && uvb > 0) {
    long long mv = uvb / 1000;
    if (mv > 65535) mv = 65535;
    b.vbus_mv = (uint16_t)mv;
  }

  b.vsys_mv = 0;          // no sysfs source on this kernel; keep honest zero
  b.temp10 = 0;           // no temp on CW2015 supply
  b.charge_limited = false;

  g_bat_cache = b;
  g_bat_cache_ms = halo_system_monotonic_ms();
  g_bat_cache_valid = true;
}

void halo_system_battery_read(HibyBattery *out) {
  pthread_mutex_lock(&g_bat_mu);
  uint64_t now = halo_system_monotonic_ms();
  if (!g_bat_cache_valid || now - g_bat_cache_ms >= 2000ULL) battery_refresh_locked();
  HibyBattery copy = g_bat_cache;
  pthread_mutex_unlock(&g_bat_mu);
  if (out) *out = copy;
}

void halo_system_battery_invalidate(void) {
  pthread_mutex_lock(&g_bat_mu);
  g_bat_cache_valid = false;
  pthread_mutex_unlock(&g_bat_mu);
}

bool halo_system_usb_online(void) {
  HibyBattery b;
  memset(&b, 0, sizeof b);
  halo_system_battery_read(&b);
  return b.usb;
}

// Halo.h ABI: convert honestly; unknown fields stay 0, percent -1 when unreadable.
HaloBattery halo_battery() {
  HibyBattery b;
  memset(&b, 0, sizeof b);
  halo_system_battery_read(&b);
  HaloBattery h;
  memset(&h, 0, sizeof h);
  h.ok = b.ok;
  h.present = b.present;
  h.usb = b.usb;
  h.charging = b.charging;
  h.percent = b.percent;
  h.mv = b.mv;
  h.vbus_mv = b.vbus_mv;
  h.vsys_mv = b.vsys_mv;
  h.temp10 = b.temp10;
  h.charge_limited = b.charge_limited;
  return h;
}

// ---------------------------------------------------------------------------
// Persistent prefs: HPRF format with atomic temp+fsync+rename
// ---------------------------------------------------------------------------
using PrefMap = std::map<std::string, std::vector<uint8_t> >;
static pthread_mutex_t g_pref_mu = PTHREAD_MUTEX_INITIALIZER;

static const size_t kPrefsMaxFile = 512 * 1024;
static const size_t kPrefsMaxValue = 256 * 1024;
static const uint32_t kPrefsMaxEntries = 4096;
static const size_t kPrefsMaxKey = 512;

static uint32_t pref_crc32(const uint8_t *p, size_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1)));
  }
  return ~c;
}

static void put16(std::vector<uint8_t> &o, uint16_t v) {
  o.push_back((uint8_t)(v & 0xFF));
  o.push_back((uint8_t)(v >> 8));
}
static void put32(std::vector<uint8_t> &o, uint32_t v) {
  for (int i = 0; i < 4; i++) o.push_back((uint8_t)((v >> (8 * i)) & 0xFF));
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool prefs_load(const char *path, PrefMap &m) {
  m.clear();
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return true;  // absent: empty store
  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_size < 14 || (size_t)st.st_size > kPrefsMaxFile) {
    close(fd);
    warn_once("ignoring bad prefs file size", path);
    return true;
  }
  size_t sz = (size_t)st.st_size;
  std::vector<uint8_t> buf(sz);
  size_t got = 0;
  while (got < sz) {
    ssize_t r = read(fd, buf.data() + got, sz - got);
    if (r <= 0) break;
    got += (size_t)r;
  }
  close(fd);
  if (got != sz) {
    warn_once("short read of prefs file", path);
    return true;
  }
  if (memcmp(buf.data(), "HPRF", 4) != 0 || rd16(buf.data() + 4) != 1) {
    warn_once("ignoring unknown prefs file", path);
    return true;
  }
  uint32_t count = rd32(buf.data() + 8);
  if (count > kPrefsMaxEntries) {
    warn_once("ignoring prefs with too many entries", path);
    return true;
  }
  uint32_t want_crc = rd32(buf.data() + sz - 4);
  if (pref_crc32(buf.data(), sz - 4) != want_crc) {
    warn_once("prefs CRC mismatch; starting empty", path);
    return true;
  }
  size_t pos = 12;
  const size_t end = sz - 4;
  for (uint32_t i = 0; i < count; i++) {
    if (pos + 6 > end) return true;
    size_t klen = rd16(buf.data() + pos);
    size_t vlen = rd32(buf.data() + pos + 2);
    pos += 6;
    if (klen > kPrefsMaxKey || vlen > kPrefsMaxValue || pos + klen + vlen > end) return true;
    std::string key((const char *)buf.data() + pos, klen);
    pos += klen;
    m[key] = std::vector<uint8_t>(buf.data() + pos, buf.data() + pos + vlen);
    pos += vlen;
  }
  return true;
}

static void ensure_parent_dirs(const char *path) {
  char tmp[320];
  snprintf(tmp, sizeof tmp, "%s", path);
  for (char *s = tmp + 1; *s; s++) {
    if (*s == '/') {
      *s = 0;
      if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
        // best effort; let the open below report the real failure
      }
      *s = '/';
    }
  }
}

static bool prefs_save(const char *path, const PrefMap &m) {
  std::vector<uint8_t> out;
  out.reserve(64 + m.size() * 32);
  out.push_back('H');
  out.push_back('P');
  out.push_back('R');
  out.push_back('F');
  put16(out, 1);
  put16(out, 0);
  put32(out, (uint32_t)m.size());
  for (PrefMap::const_iterator it = m.begin(); it != m.end(); ++it) {
    if (it->first.size() > kPrefsMaxKey || it->second.size() > kPrefsMaxValue) continue;
    put16(out, (uint16_t)it->first.size());
    put32(out, (uint32_t)it->second.size());
    out.insert(out.end(), it->first.begin(), it->first.end());
    out.insert(out.end(), it->second.begin(), it->second.end());
  }
  put32(out, pref_crc32(out.data(), out.size()));
  if (out.size() > kPrefsMaxFile) {
    warn_once("prefs file would exceed limit", path);
    return false;
  }

  ensure_parent_dirs(path);
  char tmp[384];
  if (snprintf(tmp, sizeof tmp, "%s.tmp.%ld", path, (long)getpid()) >= (int)sizeof tmp) return false;
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) {
    warn_once("cannot write prefs file", path);
    return false;
  }
  bool ok = true;
  size_t off = 0;
  while (off < out.size()) {
    ssize_t w = write(fd, out.data() + off, out.size() - off);
    if (w <= 0) {
      ok = false;
      break;
    }
    off += (size_t)w;
  }
  if (ok && fsync(fd) != 0) ok = false;
  if (close(fd) != 0) ok = false;
  if (ok && rename(tmp, path) != 0) ok = false;
  if (!ok) {
    unlink(tmp);
    warn_once("failed to save prefs file", path);
    return false;
  }
  return true;
}

const char *halo_prefs_path(void) { return g_path_prefs; }

bool halo_prefs_get(const char *key, void *out, size_t maxlen, size_t *outlen) {
  if (!key || !*key) return false;
  if (outlen) *outlen = 0;
  pthread_mutex_lock(&g_pref_mu);
  PrefMap m;
  prefs_load(g_path_prefs, m);
  PrefMap::const_iterator it = m.find(std::string(key));
  bool found = it != m.end();
  if (found) {
    size_t sz = it->second.size();
    if (outlen) *outlen = sz;
    if (out && maxlen > 0) {
      size_t n = sz < maxlen ? sz : maxlen;
      if (n) memcpy(out, it->second.data(), n);
    }
  }
  pthread_mutex_unlock(&g_pref_mu);
  return found;
}

bool halo_prefs_put(const char *key, const void *data, size_t len) {
  if (!key || !*key || strlen(key) > kPrefsMaxKey || len > kPrefsMaxValue) return false;
  if (len && !data) return false;
  pthread_mutex_lock(&g_pref_mu);
  PrefMap m;
  prefs_load(g_path_prefs, m);
  std::vector<uint8_t> v;
  if (len) v.assign((const uint8_t *)data, (const uint8_t *)data + len);
  m[std::string(key)] = v;
  bool ok = prefs_save(g_path_prefs, m);
  pthread_mutex_unlock(&g_pref_mu);
  return ok;
}

bool halo_prefs_get_i32(const char *key, int32_t *out) {
  int32_t v = 0;
  size_t n = 0;
  if (!halo_prefs_get(key, &v, sizeof v, &n)) return false;
  if (n != sizeof v) return false;
  if (out) *out = v;
  return true;
}

bool halo_prefs_put_i32(const char *key, int32_t v) { return halo_prefs_put(key, &v, sizeof v); }

bool halo_prefs_get_str(const char *key, char *buf, size_t n) {
  if (!buf || n == 0) return false;
  buf[0] = 0;
  size_t len = 0;
  if (!halo_prefs_get(key, nullptr, 0, &len)) return false;
  std::vector<uint8_t> v(len);
  if (len && !halo_prefs_get(key, v.data(), len, &len)) return false;
  size_t copy = len < n - 1 ? len : n - 1;
  if (copy) memcpy(buf, v.data(), copy);
  buf[copy] = 0;
  return true;
}

bool halo_prefs_put_str(const char *key, const char *s) {
  if (!s) s = "";
  return halo_prefs_put(key, s, strlen(s));
}

bool halo_prefs_remove(const char *key) {
  if (!key || !*key) return false;
  pthread_mutex_lock(&g_pref_mu);
  PrefMap m;
  prefs_load(g_path_prefs, m);
  m.erase(std::string(key));
  bool ok = prefs_save(g_path_prefs, m);
  pthread_mutex_unlock(&g_pref_mu);
  return ok;
}

bool halo_prefs_clear_all(void) {
  pthread_mutex_lock(&g_pref_mu);
  PrefMap m;
  bool ok = prefs_save(g_path_prefs, m);
  pthread_mutex_unlock(&g_pref_mu);
  return ok;
}

// ---------------------------------------------------------------------------
// Display / backlight / idle sleep state
// ---------------------------------------------------------------------------
static int clamp_level(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
static int min_int(int a, int b) { return a < b ? a : b; }

static bool g_inited = false;
static uint8_t g_default_bright = 180;
static int g_bright = 180;
static uint32_t g_dim_ms = 15000;
static uint32_t g_off_ms = 30000;
static uint32_t g_standby_ms = 60000;
static uint8_t g_dim_bright = 40;
static int g_state = HALO_SYSTEM_ACTIVE;
static bool g_disp_on = true;
static uint32_t g_last_activity_ms = 0;
static uint32_t g_off_since_ms = 0;
static bool g_slept = false;
static uint32_t g_wake_at_us = 0;
static uint8_t g_woke = 0;
static bool g_sleep_on_usb = false;
static int g_stay_awake = 0;
static bool g_input_asleep = false;
static bool g_override = false;  // halo_system_idle_override is on
static uint32_t g_over_dim_ms = 0, g_over_off_ms = 0;
static bool g_keys_keep_dim = false;
static int g_dark_reason = HALO_DARK_NONE;
static uint32_t g_dark_since_ms = 0;  // start of the present dark time
static uint32_t g_dark_len_ms = 0;    // length of the last one, set on waking
static uint32_t g_dark_count = 0;
static bool g_cable_in = false;       // cable state while dark, for "plugged in now"
static uint32_t g_cable_ms = 0;       // when it was last read
static bool g_cable_wakes = true;     // halo_system_cable_wake
static bool g_cable_came = false;     // plugged in since it went dark, or since the last real sleep
static uint32_t g_cable_soon = 0;     // just slept: until then look at every tick; 0 = no

static uint32_t anim_us_now(void) { return (uint32_t)halo_us(); }

// hiby_display.c alone writes the real backlight: after a wake it holds the light back until the
// new picture is on the panel. Only a test's stand-in file is written here.
static void bl_fixture(int level) {
  if (strcmp(g_path_bl, HALO_BACKLIGHT_PATH) != 0) write_int_file(g_path_bl, level);
}

// Writes the level immediately to the backlight (active/dimmed screen). Also keeps the
// claude-owned display backend's remembered level in sync so sleep/wake restores it.
static void hw_backlight_now(int level) {
  level = clamp_level(level);
  hiby_display_backlight(level);
  bl_fixture(level);
}

int halo_system_brightness_floor(int level) {
  const int kLowest = 13;  // 5 %: dim, but still readable
  level = clamp_level(level);
  return level < kLowest ? kLowest : level;
}

static int dimmed_level(void) {
  return min_int(g_bright, halo_system_brightness_floor((int)g_dim_bright));
}

// Turn the display off: hiby_display_sleep(1) writes 0 to sysfs and holds presents;
// never ioctl SET_SLEEP. Remember 0 in the backend while asleep.
static void hw_display_off(void) {
  hiby_display_sleep(1);
  hiby_display_backlight(0);
  bl_fixture(0);
  g_disp_on = false;
}

// Wake the display: arm the remembered brightness while still asleep (no sysfs write),
// release sleep(0) so the backend lights the backlight only after the next present,
// and invalidate so the first wake frame sends every pixel (RENDERING-PRINCIPLES 9).
static void hw_display_on(void) {
  hiby_display_backlight(g_bright);
  hiby_display_sleep(0);
  hiby_display_invalidate();
  g_disp_on = true;
}

static void enter_dim(void) {
  if (g_state >= HALO_SYSTEM_OFF) return;
  g_state = HALO_SYSTEM_DIMMED;
  if (g_disp_on) hw_backlight_now(dimmed_level());
}

// usb/online alone: cheaper than the battery snapshot. An unreadable file changes nothing.
static bool cable_read(bool before) {
  char p[384];
  long long v = 0;
  snprintf(p, sizeof p, "%s/online", g_path_usb);
  return read_int_file(p, &v) ? v == 1 : before;
}

// True once when a cable was plugged in while the screen is dark. Looks once a second, more often just after a sleep.
static bool cable_plugged(uint32_t now) {
  if (g_cable_soon && (int32_t)(now - g_cable_soon) >= 0) g_cable_soon = 0;
  if (g_state < HALO_SYSTEM_OFF || (!g_cable_soon && (uint32_t)(now - g_cable_ms) < 1000)) return false;
  g_cable_ms = now;
  const bool was = g_cable_in;
  g_cable_in = cable_read(was);
  if (!g_cable_in || was) return false;
  g_cable_came = true;
  return g_cable_wakes;
}

void halo_system_after_sleep(void) {
  g_cable_came = false;
  g_cable_soon = ((uint32_t)halo_system_monotonic_ms() + 400) | 1;
}

bool halo_system_cable_came(void) { return g_cable_came; }

void halo_system_cable_wake(bool on) { g_cable_wakes = on; }

static void set_input_asleep(bool asleep);
static void enter_off(uint32_t now, int reason) {
  if (g_state >= HALO_SYSTEM_OFF) {
    g_off_since_ms = now;
    if (reason == HALO_DARK_POWER) g_dark_reason = reason;
    return;
  }
  g_dark_reason = reason;
  g_dark_since_ms = now;
  g_dark_count++;
  g_cable_in = cable_read(true);  // unreadable: wait for a clear "not plugged in" first
  g_cable_ms = now;
  g_cable_came = false;
  set_input_asleep(true);  // before the light goes off: a press from here on counts as a wake and is not lost
  g_state = HALO_SYSTEM_OFF;
  g_off_since_ms = now;
  if (g_disp_on) hw_display_off();
  else bl_fixture(0);
}

static void wake_from_idle(uint32_t now) {
  int prev = g_state;
  g_last_activity_ms = now;
  g_off_since_ms = 0;
  if (prev >= HALO_SYSTEM_OFF) g_dark_len_ms = now - g_dark_since_ms;
  if (prev >= HALO_SYSTEM_OFF || !g_disp_on) {
    g_state = HALO_SYSTEM_ACTIVE;
    hw_display_on();
  } else if (prev == HALO_SYSTEM_DIMMED) {
    g_state = HALO_SYSTEM_ACTIVE;
    hw_backlight_now(g_bright);
  } else {
    g_state = HALO_SYSTEM_ACTIVE;
  }
}

void halo_brightness(uint8_t level) {
  g_bright = halo_system_brightness_floor((int)level);
  if (!g_disp_on || g_state >= HALO_SYSTEM_OFF) return;  // applied on wake
  if (g_state == HALO_SYSTEM_DIMMED) hw_backlight_now(dimmed_level());
  else hw_backlight_now(g_bright);
}

void halo_system_brightness_set(int level) { halo_brightness((uint8_t)clamp_level(level)); }
int halo_system_brightness_get(void) { return g_bright; }

void halo_display_on(bool on) {
  uint32_t now = (uint32_t)halo_system_monotonic_ms();
  if (on) {
    if (!g_disp_on || g_state != HALO_SYSTEM_ACTIVE) wake_from_idle(now);
    else g_last_activity_ms = now;
    g_disp_on = true;
  } else {
    enter_off(now, HALO_DARK_POWER);  // somebody asked for it, as with the power key
  }
}

bool halo_display_is_on(void) { return g_disp_on && g_state < HALO_SYSTEM_OFF; }
bool halo_system_display_is_on(void) { return halo_display_is_on(); }
int halo_system_power_state(void) { return g_state; }

void halo_system_set_idle(uint32_t dim_ms, uint32_t off_ms, uint32_t standby_ms,
                          uint8_t dim_brightness) {
  g_dim_ms = dim_ms;
  g_off_ms = off_ms;
  g_standby_ms = standby_ms;
  g_dim_bright = (uint8_t)clamp_level((int)dim_brightness);
  halo_prefs_put_i32("display/dim_ms", (int32_t)g_dim_ms);
  halo_prefs_put_i32("display/off_ms", (int32_t)g_off_ms);
  halo_prefs_put_i32("display/standby_ms", (int32_t)g_standby_ms);
  halo_prefs_put_i32("display/dim_bright", (int32_t)g_dim_bright);
  if (g_state == HALO_SYSTEM_DIMMED && g_disp_on) hw_backlight_now(dimmed_level());
}

void halo_system_idle_override(uint32_t dim_ms, uint32_t off_ms) {
  g_override = dim_ms || off_ms;
  g_over_dim_ms = dim_ms;
  g_over_off_ms = off_ms;
}

int halo_system_dark_reason(void) { return g_dark_reason; }
uint32_t halo_system_dark_count(void) { return g_dark_count; }
uint32_t halo_system_dark_for_ms(void) {
  if (g_state < HALO_SYSTEM_OFF) return g_dark_len_ms;
  return (uint32_t)halo_system_monotonic_ms() - g_dark_since_ms;
}

void halo_system_get_idle(uint32_t *dim_ms, uint32_t *off_ms, uint32_t *standby_ms,
                          uint8_t *dim_brightness) {
  if (dim_ms) *dim_ms = g_dim_ms;
  if (off_ms) *off_ms = g_off_ms;
  if (standby_ms) *standby_ms = g_standby_ms;
  if (dim_brightness) *dim_brightness = g_dim_bright;
}

static void set_input_asleep(bool asleep) {
  if (g_input_asleep == asleep) return;
  g_input_asleep = asleep;
  halo_input_set_asleep(asleep ? 1 : 0);
}

int halo_system_activity(void) {
  uint32_t now = (uint32_t)halo_system_monotonic_ms();
  int prev = g_state;
  if (prev != HALO_SYSTEM_ACTIVE) wake_from_idle(now);
  else g_last_activity_ms = now;
  if (g_state < HALO_SYSTEM_OFF) set_input_asleep(g_slept);
  return prev;
}

void halo_system_keys_keep_dim(bool on) { g_keys_keep_dim = on; }

int halo_system_key_activity(void) {
  if (g_state != HALO_SYSTEM_DIMMED || !g_keys_keep_dim) return halo_system_activity();
  g_last_activity_ms = (uint32_t)halo_system_monotonic_ms();
  return g_state;
}

void halo_system_screen_off(void) {
  enter_off((uint32_t)halo_system_monotonic_ms(), HALO_DARK_POWER);
}

uint8_t halo_system_tick(uint32_t now_ms) {
  uint32_t now = now_ms ? now_ms : (uint32_t)halo_system_monotonic_ms();
  g_woke = 0;

  // Idle timers (wrap-safe uint32 differences).
  const uint32_t elapsed = now - g_last_activity_ms;
  const uint32_t dim_ms = g_override ? g_over_dim_ms : g_dim_ms;
  const uint32_t off_ms = g_override ? g_over_off_ms : g_off_ms;
  if (g_state == HALO_SYSTEM_ACTIVE) {
    if (off_ms && elapsed >= off_ms) enter_off(now, HALO_DARK_IDLE);
    else if (dim_ms && elapsed >= dim_ms) enter_dim();
  } else if (g_state == HALO_SYSTEM_DIMMED) {
    if (off_ms && elapsed >= off_ms) enter_off(now, HALO_DARK_IDLE);
  } else if (g_state == HALO_SYSTEM_OFF) {
    if (g_standby_ms && (uint32_t)(now - g_off_since_ms) >= g_standby_ms) {
      // Standby is only on battery (USB/AC online cancels it), per p43-power.
      if (!halo_system_usb_online()) g_state = HALO_SYSTEM_STANDBY;
    }
  } else if (g_state == HALO_SYSTEM_STANDBY) {
    if (halo_system_usb_online()) g_state = HALO_SYSTEM_OFF;
  }

  // Input wakes and Halo pretend-sleep timer. Only Power or the cable lights a dark screen; a touch
  // can still end a halo_sleep() with the light on.
  uint8_t inw = halo_input_take_wake();
  if (g_state >= HALO_SYSTEM_OFF && inw != HALO_WAKE_PWR) {  // HALO_WAKE_* are values, not bits
    inw = cable_plugged(now) ? (uint8_t)HALO_HIBY_WAKE_CABLE : (uint8_t)0;
    if (inw) halo_system_battery_invalidate();  // the bolt shows at once
  }
  bool was_asleep = g_slept || g_state >= HALO_SYSTEM_OFF || !g_disp_on;
  if (was_asleep) {
    if (inw) {
      g_woke = inw;
      g_slept = false;
      g_wake_at_us = 0;
      if (!g_disp_on || g_state >= HALO_SYSTEM_OFF) wake_from_idle(now);
      if (inw == HALO_WAKE_TOUCH) hu_swallow_touch();
    } else if (g_slept && g_wake_at_us &&
               (int32_t)(anim_us_now() - g_wake_at_us) >= 0) {
      g_woke = HALO_WAKE_TIMER;
      g_slept = false;
      g_wake_at_us = 0;
      if (!g_disp_on || g_state >= HALO_SYSTEM_OFF) wake_from_idle(now);
    }
  } else if (inw) {
    // A wake flag arrived after the display was already restored; treat it as activity.
    halo_system_activity();
  }

  bool asleep_now = g_slept || g_state >= HALO_SYSTEM_OFF || !g_disp_on;
  set_input_asleep(asleep_now);
  return g_woke;
}

// Display off/on is exposed through the Halo brightness/display functions above; no raw
// fb ioctl is ever issued here (SET_SLEEP 0x80044620 is forbidden).

// ---------------------------------------------------------------------------
// Halo sleep/wake API (pretend sleep; audio and frames keep running)
// ---------------------------------------------------------------------------
void halo_sleep(uint32_t ms) {
  g_slept = true;
  uint32_t now_anim = anim_us_now();
  if (ms) {
    uint64_t delta = (uint64_t)ms * 1000ULL;
    g_wake_at_us = (uint32_t)(now_anim + (uint32_t)delta);
  } else {
    g_wake_at_us = 0;
  }
  set_input_asleep(true);
}

uint8_t halo_woke(void) { return g_woke; }

void halo_wake(void) {
  g_slept = false;
  g_wake_at_us = 0;
}

bool halo_asleep(void) { return g_slept; }

void halo_sleep_on_usb(bool on) { g_sleep_on_usb = on; }

void halo_stay_awake(bool hold) {
  if (hold) g_stay_awake++;
  else if (g_stay_awake > 0) g_stay_awake--;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
void halo_system_set_default_brightness(uint8_t level) { g_default_bright = (uint8_t)clamp_level((int)level); }

int halo_system_init(void) {
  resolve_paths();

  g_bright = g_default_bright;
  g_dim_ms = 15000;
  g_off_ms = 30000;
  g_standby_ms = 60000;
  g_dim_bright = 40;

  int32_t v;
  if (halo_prefs_get_i32("display/brightness", &v) && v >= 0 && v <= 255) g_bright = v;
  if (halo_prefs_get_i32("display/dim_ms", &v) && v >= 0) g_dim_ms = (uint32_t)v;
  if (halo_prefs_get_i32("display/off_ms", &v) && v >= 0) g_off_ms = (uint32_t)v;
  if (halo_prefs_get_i32("display/standby_ms", &v) && v >= 0) g_standby_ms = (uint32_t)v;
  if (halo_prefs_get_i32("display/dim_bright", &v) && v >= 0 && v <= 255)
    g_dim_bright = (uint8_t)v;
  g_bright = halo_system_brightness_floor(g_bright);

  g_override = false;
  g_keys_keep_dim = false;
  g_cable_wakes = true;
  g_cable_came = false;
  g_cable_soon = 0;
  g_dark_reason = HALO_DARK_NONE;
  g_dark_since_ms = 0;
  g_dark_len_ms = 0;
  g_dark_count = 0;
  g_state = HALO_SYSTEM_ACTIVE;
  g_disp_on = true;
  g_off_since_ms = 0;
  g_slept = false;
  g_wake_at_us = 0;
  g_woke = 0;
  g_sleep_on_usb = false;
  g_stay_awake = 0;
  g_input_asleep = false;
  g_last_activity_ms = (uint32_t)halo_system_monotonic_ms();
  halo_system_battery_invalidate();

  // Apply the initial brightness now (display_init must have run first).
  hw_backlight_now(g_bright);
  g_inited = true;
  return 0;
}

void halo_system_shutdown(void) {
  g_inited = false;
  g_slept = false;
  g_wake_at_us = 0;
  g_woke = 0;
}
