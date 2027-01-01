// halo_diagnostics.h — live system data for the Halo Diagnostics screen.
//
// Owned by halo-diagnostics (assignment #3 round 2, item 2). UI-neutral C interface:
// the UI calls halo_diag_read() to fill one plain struct and renders it; formatting
// helpers below produce short ASCII strings and return "unavailable" for anything
// that could not be read. There is no fake data and no fallback constant.
//
// Sources (all overridable for host tests through halo_diag_set_paths()):
//   battery  /sys/class/power_supply/battery/{capacity,voltage_now,status,present}
//            /sys/class/power_supply/usb/{online,voltage_now}
//            (CW2015 "battery" supply; never axp_battery)
//   memory   /proc/meminfo (MemTotal, MemAvailable; on Linux 3.10 without
//            MemAvailable: MemFree + Buffers + Cached + SReclaimable)
//   CPU      /proc/stat deltas (cpu line, user..steal vs idle+iowait) and
//            /proc/loadavg
//   frames   halo_hiby_get_stats() + hiby_display_stats() when linked (weak
//            stubs return unavailable in a standalone build)
//   uptime   /proc/uptime; wall clock via CLOCK_REALTIME (valid after 2025-01-01)
//
// CPU % and FPS are delta measurements, so they become valid on the second
// halo_diag_read() at least HALO_DIAG_WINDOW_US later (the first call primes the
// counters and reports cpu_ok=false / fps_ok=false). Call it repeatedly (e.g.
// every 250-1000 ms while the Diagnostics screen is open). Single-threaded use
// from the UI thread only. Host-safe: missing files simply yield ok=false.
#ifndef HALO_DIAGNOSTICS_H
#define HALO_DIAGNOSTICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Minimum interval between CPU/FPS delta samples (microseconds).
#define HALO_DIAG_WINDOW_US 200000

// Clock considered valid at/after 2025-01-01 UTC (same threshold as halo_system).
#define HALO_DIAG_CLOCK_VALID_MIN 1735689600LL

// Runtime path overrides for host tests. NULL or "" keeps the default.
// Strings are copied. Calling this resets the delta/cache state.
typedef struct HaloDiagPaths {
  const char *battery_dir;   // default /sys/class/power_supply/battery
  const char *usb_dir;       // default /sys/class/power_supply/usb
  const char *meminfo_path;  // default /proc/meminfo
  const char *stat_path;     // default /proc/stat
  const char *loadavg_path;  // default /proc/loadavg
  const char *uptime_path;   // default /proc/uptime
} HaloDiagPaths;

// Optional deterministic clocks for host tests. NULL restores real clocks.
typedef struct HaloDiagClock {
  int64_t (*monotonic_us)(void);  // monotonic microseconds
  int64_t (*realtime_sec)(void);  // unix seconds
} HaloDiagClock;

// Snapshot filled by halo_diag_read(). Every group and value has its own ok flag
// (or -1 / "Unavailable" sentinel); nothing is guessed when a source is missing.
typedef struct HaloDiagnostics {
  uint64_t sample_ms;          // monotonic ms when this snapshot was taken

  // ---- battery -----------------------------------------------------------
  bool battery_ok;             // any battery field was read successfully
  bool battery_percent_ok;
  int8_t battery_percent;      // 0..100, or -1 when unavailable
  bool battery_mv_ok;
  uint16_t battery_mv;         // voltage_now / 1000 (mV), 0 when unavailable
  bool battery_status_ok;
  char battery_status[16];     // "Charging"/"Discharging"/"Full"/... or "Unavailable"
  bool battery_charging_ok;
  bool battery_charging;       // status == "Charging"
  bool battery_present_ok;
  bool battery_present;
  bool usb_online_ok;
  bool usb_online;             // usb/online == 1
  bool vbus_ok;
  uint16_t vbus_mv;            // usb voltage_now / 1000 (mV), 0 when unavailable

  // ---- memory (/proc/meminfo) -------------------------------------------
  bool mem_ok;
  uint32_t mem_total_kb;
  uint32_t mem_avail_kb;
  uint32_t mem_used_kb;        // total - avail
  uint8_t mem_used_pct;        // 0..100

  // ---- CPU (/proc/stat delta, /proc/loadavg) ----------------------------
  bool cpu_ok;                 // cpu_percent is a valid delta sample
  float cpu_percent;           // 0..100, or -1.0f when unavailable
  uint16_t cpu_cores;          // cpuN lines in /proc/stat, 0 when unavailable
  bool load_ok;
  float load1, load5, load15;

  // ---- frame / display stats (halo_hiby + hiby_display) -----------------
  bool stats_ok;               // halo_hiby_get_stats provider is linked
  uint32_t frames;
  uint32_t clean_frames;
  uint32_t dirty_frames;
  uint32_t spans;
  uint32_t drawn_pixels;
  uint32_t presents;           // halo_hiby presents
  uint32_t long_frames;
  bool display_stats_ok;       // hiby_display_stats provider is linked
  uint32_t display_presents;
  uint32_t display_pixels;
  uint32_t eof_timeouts;
  float copy_ms;               // last present copy time
  float wait_ms;               // last present wait time
  bool fps_ok;                 // fps is a valid delta over the window
  float fps;                   // presents per second, or -1.0f when unavailable
  bool loop_fps_ok;            // loop_fps is a valid delta over the window
  float loop_fps;              // halo frame-loop iterations/s, or -1.0f
  bool dirty_fps_ok;           // dirty_fps is a valid delta over the window
  float dirty_fps;             // dirty frames/s, or -1.0f

  // ---- uptime and wall clock --------------------------------------------
  bool uptime_ok;
  uint64_t uptime_s;           // whole seconds from /proc/uptime
  bool clock_ok;               // realtime >= 2025-01-01 UTC
  int64_t clock_unix;          // unix seconds (whatever the clock currently says)
} HaloDiagnostics;

// ---- configuration / state -------------------------------------------------

// Copy path overrides and reset delta/cache state. Call before first read.
void halo_diag_set_paths(const HaloDiagPaths *paths);
// Optional deterministic clocks for host tests. Call before first read.
void halo_diag_set_clock(const HaloDiagClock *clock);
// Forget deltas, caches and FPS window (e.g. when leaving and re-entering the screen).
void halo_diag_reset(void);

// Take a snapshot (never NULL-safe: pass a valid pointer; returns 0 and clears out
// if out is NULL). Returns the number of available groups among
// battery/memory/cpu/fps/uptime/clock (0..6).
int halo_diag_read(HaloDiagnostics *out);

// ---- minimal UI formatting helpers ----------------------------------------
// Each returns the number of characters written (like snprintf) and always
// NUL-terminates when buf && n > 0. Unavailable values format as "unavailable".
int halo_diag_format_percent(char *buf, size_t n, bool ok, int percent);
int halo_diag_format_voltage(char *buf, size_t n, bool ok, unsigned mv);
int halo_diag_format_status(char *buf, size_t n, const HaloDiagnostics *d);
int halo_diag_format_mem(char *buf, size_t n, const HaloDiagnostics *d);
int halo_diag_format_cpu(char *buf, size_t n, const HaloDiagnostics *d);
int halo_diag_format_fps(char *buf, size_t n, const HaloDiagnostics *d);
int halo_diag_format_uptime(char *buf, size_t n, const HaloDiagnostics *d);
int halo_diag_format_clock(char *buf, size_t n, const HaloDiagnostics *d);
int halo_diag_format_load(char *buf, size_t n, const HaloDiagnostics *d);

#ifdef __cplusplus
}
#endif
#endif
