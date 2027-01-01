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
//   SD card  /proc/mounts + statvfs(/mnt/sd_0), /sys/block/mmcblk0/size
//   keys     /dev/input/eventN matched by EVIOCGNAME/EVIOCGUNIQ "gpio-keys"
//            (Power 116, Previous 165) and "adc_key" (Play 164, Next 163,
//            Vol+ 115, Vol- 114). Read-only separate client; never grabs,
//            drains or changes halo_input's state. Host fixtures/injection
//            through HaloDiagPaths.input_dir and halo_diag_key_inject().
//   LED test /sys/bus/i2c/devices/2-0030/led_pattern (LP5562, measured #501)
//            and /sys/class/leds/{R,G,B,W}/brightness. Start/step/stop API;
//            stop and halo_diag_led_restore() zero channels and write pattern 1.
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
// Strings are copied. Calling this resets the delta/cache state and closes any
// open key input fds (the key snapshot is cleared as well).
typedef struct HaloDiagPaths {
  const char *battery_dir;   // default /sys/class/power_supply/battery
  const char *usb_dir;       // default /sys/class/power_supply/usb
  const char *meminfo_path;  // default /proc/meminfo
  const char *stat_path;     // default /proc/stat
  const char *loadavg_path;  // default /proc/loadavg
  const char *uptime_path;   // default /proc/uptime

  // ---- round 3 additions (all NULL/"" keep the default) --------------------
  const char *input_dir;       // default /dev/input; fixtures: <dir>/gpio-keys,
                               // <dir>/adc_key (raw 16-byte records) or
                               // <dir>/eventN plus optional eventN.name/.uniq
  const char *led_pattern_path;  // default /sys/bus/i2c/devices/2-0030/led_pattern
  const char *leds_dir;          // default /sys/class/leds (R|G|B|W/brightness)
  const char *mounts_path;       // default /proc/mounts
  const char *sd_mount_point;    // default /mnt/sd_0 (also statvfs target)
  const char *sd_block_path;     // default /sys/block/mmcblk0/size
} HaloDiagPaths;

// Negative result codes returned by the key/LED/SD action helpers.
#define HALO_DIAG_ERR_IO    (-1)
#define HALO_DIAG_ERR_ARG   (-2)
#define HALO_DIAG_ERR_STATE (-3)

// SD status detail (HaloDiagnostics.sd_error).
#define HALO_DIAG_SD_ERR_NONE        0  // mounted and space read
#define HALO_DIAG_SD_ERR_UNAVAILABLE 1  // no readable mounts/block source
#define HALO_DIAG_SD_ERR_ABSENT      2  // no card inserted
#define HALO_DIAG_SD_ERR_UNMOUNTED   3  // card present, not mounted
#define HALO_DIAG_SD_ERR_STATVFS     4  // mounted, statvfs failed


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

  // ---- SD card (/proc/mounts + statvfs; /sys/block/mmcblk0/size) --------
  bool sd_ok;                  // present/mounted state could be determined
  bool sd_present;             // card block device or mount entry found
  bool sd_mounted;             // sd_mount_point listed in /proc/mounts
  bool sd_space_ok;            // statvfs succeeded (free/total bytes valid)
  uint64_t sd_free_bytes;      // available bytes (f_bavail * f_frsize)
  uint64_t sd_total_bytes;     // total bytes (f_blocks * f_frsize)
  int sd_error;                // HALO_DIAG_SD_ERR_*
} HaloDiagnostics;

// ---- measured physical buttons (read-only snapshot) ------------------------
// Key bit assignments match the Halo media-key extension bits (halo_input.h):
//   PLAYPAUSE 1<<0, NEXT 1<<1, PREV 1<<2, VOLUP 1<<3, VOLDOWN 1<<4, POWER 1<<5
// Button order in press_count[]/release_count[] is the HaloDiagKeyId order:
//   0 Power(116), 1 Previous(165), 2 Play(164), 3 Next(163), 4 Vol+(115), 5 Vol-(114)
#define HALO_DIAG_KEY_COUNT 6
#define HALO_DIAG_KEY_BIT_PLAYPAUSE (1u << 0)
#define HALO_DIAG_KEY_BIT_NEXT      (1u << 1)
#define HALO_DIAG_KEY_BIT_PREV      (1u << 2)
#define HALO_DIAG_KEY_BIT_VOLUP     (1u << 3)
#define HALO_DIAG_KEY_BIT_VOLDOWN   (1u << 4)
#define HALO_DIAG_KEY_BIT_POWER     (1u << 5)
#define HALO_DIAG_KEY_NAME_MAX      16

typedef struct HaloDiagKeys {
  bool available;              // gpio-keys or adc_key open, or injected data
  bool gpio_ok;                // gpio-keys stream open (Power, Previous)
  bool adc_ok;                 // adc_key stream open (Play, Next, Vol+, Vol-)
  uint8_t down_mask;           // HALO_DIAG_KEY_BIT_* currently down
  uint32_t press_count[HALO_DIAG_KEY_COUNT];
  uint32_t release_count[HALO_DIAG_KEY_COUNT];
  uint32_t repeat_count;       // value==2 events: ignored for down/wake/edges
  uint32_t wake_count;         // press edges only (value==1); releases/repeats never count
  bool last_ok;                // any known key event seen
  uint8_t last_value;          // last EV_KEY value seen: 0 release, 1 press, 2 repeat
  uint16_t last_code;
  char last_name[HALO_DIAG_KEY_NAME_MAX];
  bool last_pressed_ok;        // last value==1 edge
  uint16_t last_pressed_code;
  char last_pressed_name[HALO_DIAG_KEY_NAME_MAX];
  bool last_released_ok;       // last value==0 edge
  uint16_t last_released_code;
  char last_released_name[HALO_DIAG_KEY_NAME_MAX];
  uint32_t poll_count;         // number of halo_diag_keys_read() calls
  uint64_t last_event_ms;      // monotonic ms of last known key event
} HaloDiagKeys;

// ---- LED self-test state (LP5562 measured paths) ---------------------------
#define HALO_DIAG_LED_STEPS 4  // red, green, blue, white (each channel exercised)
#define HALO_DIAG_LED_NAME_MAX 12

typedef struct HaloDiagLedStatus {
  bool active;                 // test running: pattern 0 + color applied
  bool restored;               // last stop/restore wrote pattern 1 successfully
  bool ok;                     // last operation succeeded
  int last_result;             // 0 or negative HALO_DIAG_ERR_*
  int step;                    // current color index 0..3, -1 when idle
  uint32_t steps_taken;        // colors applied since start
  char color[HALO_DIAG_LED_NAME_MAX];  // "red"/"green"/"blue"/"white"/"off"/"error"
  uint8_t r, g, b, w;          // last brightness values written (0..255)
  bool pattern_zero_ok;        // last pattern-0 write succeeded
  bool pattern_restore_ok;     // last pattern-1 write succeeded
} HaloDiagLedStatus;

// ---- configuration / state -------------------------------------------------

// Copy path overrides and reset delta/cache state. Call before first read.
void halo_diag_set_paths(const HaloDiagPaths *paths);
// Optional deterministic clocks for host tests. Call before first read.
void halo_diag_set_clock(const HaloDiagClock *clock);
// Forget deltas, caches and FPS window (e.g. when leaving and re-entering the screen).
void halo_diag_reset(void);

// Take a snapshot (never NULL-safe: pass a valid pointer; returns 0 and clears out
// if out is NULL). Returns the number of available groups among
// battery/memory/cpu/fps/uptime/clock/sd (0..7).
int halo_diag_read(HaloDiagnostics *out);

// ---- buttons ---------------------------------------------------------------
// Drain the open key evdev/fixture streams (nonblocking), then copy the snapshot.
// Opens key devices lazily by name/uniq (never by event number), O_RDONLY |
// O_NONBLOCK | O_CLOEXEC, without EVIOCGRAB, so halo_input keeps working.
// Returns 0 on success, -1 if out is NULL. available=false means no key source.
int halo_diag_keys_read(HaloDiagKeys *out);
// Host/test injection through the same parser as evdev (code/name as above).
// value: 1 press, 0 release, 2 repeat (ignored for down/wake/press/release).
// Returns 0 on success, HALO_DIAG_ERR_ARG for an unknown code.
int halo_diag_key_inject(uint16_t code, int value);
// Close key fds and clear the key snapshot (next read reopens lazily).
void halo_diag_keys_reset(void);
// Static key name for a Linux keycode ("Power"/"Previous"/"Play"/"Next"/"Vol+"/"Vol-"),
// or "Unknown".
const char *halo_diag_key_name(uint16_t code);
// Wake rule measured in #501: only press edges (value==1) wake; release (0) and
// autorepeat (2) never do.
bool halo_diag_key_is_wake(int value);

// ---- LED test --------------------------------------------------------------
// Safe LP5562 self-test: write 0 to led_pattern (stops engines), then set
// /sys/class/leds/{R,G,B,W}/brightness 0..255. start() applies red, step()
// cycles red->green->blue->white->red, stop() zeros channels and writes pattern 1.
// All return 0 or a negative HALO_DIAG_ERR_* and update halo_diag_led_status().
int halo_diag_led_start(void);
int halo_diag_led_step(void);   // HALO_DIAG_ERR_STATE when not active
int halo_diag_led_stop(void);   // safe/idempotent; always writes pattern 1
// Caller MUST call this when leaving the Diagnostics screen / on normal exit if
// the test may still be active (best effort: zero channels, write pattern 1).
void halo_diag_led_restore(void);
int halo_diag_led_status(HaloDiagLedStatus *out);  // 0 ok, -1 NULL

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
int halo_diag_format_sd(char *buf, size_t n, const HaloDiagnostics *d);
int halo_diag_format_keys(char *buf, size_t n, const HaloDiagKeys *k);
int halo_diag_format_led(char *buf, size_t n, const HaloDiagLedStatus *s);

#ifdef __cplusplus
}
#endif
#endif
