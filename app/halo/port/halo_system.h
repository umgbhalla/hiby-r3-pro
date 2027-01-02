// halo_system.h — HiBy R3 Pro board system helpers for the Halo port (item 4).
//
// Owned by halo-system. Covers:
//   - battery: CW2015 via /sys/class/power_supply/battery (NEVER axp_battery)
//   - backlight: /sys/class/backlight/pwm-backlight.0/brightness (0..255)
//     through hiby_display_backlight(); sleep through hiby_display_sleep() ONLY
//   - idle timers: dim -> screen off -> pretend standby (no kernel suspend, no SET_SLEEP)
//   - persistent prefs: /data/hibyui/halo.prefs, HPRF format, atomic temp+fsync+rename
//   - clocks: CLOCK_MONOTONIC wall time (same domain as touch/millis/micros), CLOCK_REALTIME
//
// The Halo public ABI symbols owned by this file (declared in Halo.h) are:
//   halo_battery, halo_brightness, halo_display_on, halo_display_is_on,
//   halo_sleep, halo_woke, halo_wake, halo_asleep, halo_sleep_on_usb, halo_stay_awake.
// Touch/key input ABI (halo_touch_samples, halo_boot_click/long, halo_pwr_event) is input-owned.
//
// Host tests: call halo_system_set_paths() before halo_system_init() to redirect the
// battery/usb sysfs directories, the backlight sysfs file and the prefs file; or set
// HALO_BATTERY_DIR / HALO_USB_DIR / HALO_SYSFS_ROOT / HALO_BACKLIGHT / HALO_PREFS.
// Deterministic clocks can be injected with halo_system_set_time_source().
#ifndef HALO_SYSTEM_H
#define HALO_SYSTEM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HibyBattery {
  bool ok;            /* capacity and voltage_now were read successfully */
  bool present;       /* battery present (present==1 or mv>0) */
  bool usb;           /* /sys/class/power_supply/usb/online == 1 */
  bool charging;      /* battery/status == "Charging" */
  int8_t percent;     /* 0..100, or -1 when unreadable / no battery */
  uint16_t mv;        /* voltage_now / 1000 (mV) */
  uint16_t vbus_mv;   /* usb voltage_now / 1000 if readable, else 0 */
  uint16_t vsys_mv;   /* no sysfs source on this kernel: 0 */
  int16_t temp10;     /* no sysfs source on this kernel: 0 */
  bool charge_limited;/* USB current-limit policy not applied by port v1: false */
} HibyBattery;

/* Runtime path overrides for host tests. NULL or "" fields keep their defaults.
 * sysfs_root prefixes the default battery/usb/backlight paths when those are not set
 * explicitly. All strings are copied. */
typedef struct HibySystemPaths {
  const char *battery_dir;    /* default /sys/class/power_supply/battery */
  const char *usb_dir;        /* default /sys/class/power_supply/usb */
  const char *backlight_path; /* default /sys/class/backlight/pwm-backlight.0/brightness */
  const char *prefs_path;     /* default /data/hibyui/halo.prefs */
  const char *sysfs_root;     /* optional root prefix for default absolute paths */
} HibySystemPaths;

/* Power state (idle timers). STANDBY is pretend standby while the screen is off on
 * battery: no echo mem / kernel suspend in v1 (RENDERING-PRINCIPLES section 9). */
enum {
  HALO_SYSTEM_ACTIVE = 0,
  HALO_SYSTEM_DIMMED = 1,
  HALO_SYSTEM_OFF = 2,      /* backlight 0, presents held by hiby_display_sleep(1) */
  HALO_SYSTEM_STANDBY = 3   /* screen off >= standby_ms on battery; still pretend sleep */
};

/* ---- lifecycle ------------------------------------------------------------ */
/* Resolve paths, load persisted display/idle prefs, set defaults and active state.
 * Call after hiby_display_init() (so the initial backlight level sticks). Returns 0. */
int  halo_system_init(void);
void halo_system_shutdown(void);

/* Must be called before halo_system_init() (or again; paths are re-resolved). */
void halo_system_set_paths(const HibySystemPaths *paths);
/* Initial requested brightness (0..255) used only when no saved pref exists. Default 180. */
void halo_system_set_default_brightness(uint8_t level);
/* Optional deterministic clocks for host tests; NULL restores the real clocks. */
void halo_system_set_time_source(int64_t (*monotonic_us_fn)(void),
                                 int64_t (*realtime_sec_fn)(void));

/* ---- clocks / wall clock -------------------------------------------------- */
uint64_t halo_system_monotonic_us(void);   /* same domain as esp_timer_get_time/touch t_us */
uint64_t halo_system_monotonic_ms(void);
int64_t  halo_system_realtime_sec(void);   /* CLOCK_REALTIME, unix seconds */
int      halo_system_set_realtime_sec(int64_t unix_sec); /* 0 ok, -1 error */
bool     halo_system_clock_valid(void);    /* realtime >= 2025-01-01 (HALO_CLOCK_VALID_MIN) */
int      halo_system_format_clock(char *buf, size_t n, bool h24); /* "HH:MM" / "h:MM AM" */
int      halo_system_format_date(char *buf, size_t n);            /* "YYYY-MM-DD" */

/* ---- battery (2 s cache, reads CW2015 battery only) ----------------------- */
void halo_system_battery_read(HibyBattery *out);  /* cached snapshot; out may be NULL */
void halo_system_battery_invalidate(void);
bool halo_system_usb_online(void);                /* cached usb/online flag */

/* ---- brightness / display on-off ----------------------------------------- */
/* The owner's levels never go below 13 of 255, so a lit screen is never black. Every level set here,
 * by halo_brightness() or read from the prefs goes through this. 0 is written only to go dark. */
int  halo_system_brightness_floor(int level);
void halo_system_brightness_set(int level); /* 0..255, floor applied; does not touch prefs */
int  halo_system_brightness_get(void);      /* requested level 0..255 */
void halo_system_display_on(bool on);
bool halo_system_display_is_on(void);
int  halo_system_power_state(void);         /* HALO_SYSTEM_* */
/* True once when waking from off/standby? Use halo_system_tick()'s return + halo_woke(). */

/* ---- idle / standby ------------------------------------------------------- */
/* Defaults 15000 ms dim, 30000 ms off, 60000 ms standby, dim level 40. 0 disables. Saves four prefs. */
void halo_system_set_idle(uint32_t dim_ms, uint32_t off_ms, uint32_t standby_ms,
                          uint8_t dim_brightness);
void halo_system_get_idle(uint32_t *dim_ms, uint32_t *off_ms, uint32_t *standby_ms,
                          uint8_t *dim_brightness);
/* Other dim and off times for as long as a page such as the lock page shows. Saves nothing.
 * (0, 0) = the owner's values again; off 0 with dim > 0 = never dark; dim 0 with off > 0 = no dimming.
 * halo_system_get_idle() still answers the owner's values. The time since the last touch or key runs on. */
void halo_system_idle_override(uint32_t dim_ms, uint32_t off_ms);

/* ---- dark screen ----------------------------------------------------------
 * A dark screen is a lock: only Power lights it, whatever made it dark. Touch never does. A cable plugged
 * in lights it too, unless the app said no with cable_wake(false): a page that obeys touches must not come so. */
enum { HALO_DARK_NONE = 0, HALO_DARK_POWER = 1, HALO_DARK_IDLE = 2 };
/* Why the screen is dark now, or was dark before this wake. NONE: not dark since the start. */
int      halo_system_dark_reason(void);
/* How long it is dark, or was dark at the last wake. */
uint32_t halo_system_dark_for_ms(void);
/* May a cable plugged in light a dark screen? Default yes. One that came during a no does not count later. */
void     halo_system_cable_wake(bool on);
/* The device has just slept for real: look for a cable now, and at every tick for a moment, not once a second. */
void     halo_system_after_sleep(void);
/* Was a cable plugged in since that sleep, or since the screen went dark? True also if it may not light the screen. */
bool     halo_system_cable_came(void);
/* How many times it went dark since the start. */
uint32_t halo_system_dark_count(void);
/* One more halo_woke() value, next to HALO_WAKE_* in Halo.h (1..5): the cable was plugged in. */
#define HALO_HIBY_WAKE_CABLE 6

/* Call once per frame with millis() (wrap-safe) or 0 to use halo_system_monotonic_ms().
 * Runs idle dim/off/standby timers, consumes input wake flags (halo_input_take_wake when
 * linked), restores the display on wake, and returns HALO_WAKE_* bits (also readable via
 * halo_woke() until the next tick). */
uint8_t halo_system_tick(uint32_t now_ms);
/* Touch/key/user activity: wakes dimmed/off/standby display and resets idle timers.
 * Returns the previous HALO_SYSTEM_* state. */
int  halo_system_activity(void);
/* The same for a key. While keys_keep_dim is on (idle page), a dimmed screen stays dimmed and only
 * the time until dark starts again. */
int  halo_system_key_activity(void);
void halo_system_keys_keep_dim(bool on);
/* Power key: screen off now. */
void halo_system_screen_off(void);

/* ---- persistent prefs (HPRF binary, atomic temp+fsync+rename) ------------- */
bool halo_prefs_get(const char *key, void *out, size_t maxlen, size_t *outlen);
bool halo_prefs_put(const char *key, const void *data, size_t len);
bool halo_prefs_get_i32(const char *key, int32_t *out);
bool halo_prefs_put_i32(const char *key, int32_t v);
bool halo_prefs_get_str(const char *key, char *buf, size_t n);
bool halo_prefs_put_str(const char *key, const char *s);
bool halo_prefs_remove(const char *key);
bool halo_prefs_clear_all(void);
const char *halo_prefs_path(void);

#ifdef __cplusplus
}
#endif
#endif
