// halo_hiby.h — HiBy R3 Pro board port for Halo (item 2: core main loop, bands, damage, timers).
//
// Owned by halo-core. This header exposes the clean entry points used by the host/main
// (and by the host test harness) while the Halo public ABI stays in Halo.h.
//
// The board half is split across files:
//   halo_hiby.cpp      frame loop, damage -> band -> draw -> hiby_display_band, clocks, commands, lifecycle
//   halo_input.cpp     evdev touch/keys; defines halo_touch_samples, halo_boot_click/long, halo_pwr_event,
//                      halo_hiby_key_take/keys_down
//   halo_system.cpp    battery/backlight/idle sleep/prefs/clock
//   ui/halo_music_ui.cpp  the player UI (setup/update/draw/loop/key)
//   hiby_display.c     fb present path (claude-owned; called ONLY through hiby_display.h)
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Default app name passed in HaloConfig.
#define HALO_HIBY_APP_NAME "hiby"

// Animation frame tick period (1/60 s, microseconds).
#define HALO_HIBY_TICK_US 16667

// Touch look-ahead: hf_finger_t = wall_now - this, paired with the 8 ms extrapolation cap in halo_ui.cpp.
#define HALO_HIBY_TOUCH_LOOKBACK_US 5000  // app/test/touchfast removes the driver's 30 ms wait; 15000 suits the stock 33 reports/s

// ---- Lifecycle (main entry points) ------------------------------------------------

// Setup the music UI app: initialise display/system/input, call halo_music_ui_setup(),
// then halo_begin(update, draw, cfg) (which seeds chords, hu_begin, commands, damage_all).
// Returns 0 on success, nonzero on failure. Does not run the loop.
int  halo_hiby_setup_app(void);
// Alias for host mains: halo_hiby_setup() + halo_hiby_run().
int  halo_hiby_setup(void);

// Run the frame loop until halo_hiby_quit() or process signal. Returns process exit code (0).
int  halo_hiby_run(void);

// halo_hiby_setup_app() followed by halo_hiby_run(); what main() calls.
int  halo_hiby_main(void);

// Stop the loop at the next boundary and release input/system resources (idempotent).
void halo_hiby_shutdown(void);
void halo_hiby_quit(void);
int  halo_hiby_should_quit(void);

// ---- Frame driver (host tests / integration) --------------------------------------

// Run one frame using the wall monotonic clock (esp_timer_get_time()).
// Returns the number of damaged band spans drawn (0 = clean frame: no draw, no present).
int  halo_hiby_frame(void);

// Run one frame at an explicit monotonic microsecond timestamp (same clock domain as
// esp_timer_get_time() / touch t_us). Used by host tests for deterministic stepping.
int  halo_hiby_frame_at(int64_t now_us);

// Dispatch one command line ("name args") through the port/core command registry
// (same text protocol as web_command). Returns 1 if handled, 0 if unknown.
int  halo_hiby_command(const char *line);

// ---- Clocks / diagnostics ---------------------------------------------------------

// Wall monotonic microseconds (same source as frame_at/touch timestamps).
int64_t  halo_hiby_wall_us(void);
// Virtual animation clock in microseconds (halo_us() widened); advances only by frame dt.
uint64_t halo_hiby_clock_us(void);
int64_t  halo_hiby_last_tick_us(void);

struct HaloHibyStats {
  uint32_t frames;         // total frame iterations
  uint32_t clean_frames;   // frames with zero damaged spans (no draw, no present)
  uint32_t dirty_frames;   // frames with >= 1 damaged span
  uint32_t spans;          // total damaged band spans drawn since init
  uint32_t pixels;         // total pixels drawn into band buffers since init
  uint32_t presents;       // frames sent to hiby_display_present
  uint32_t ticks_hist[5];  // [1..4]: wall-derived tick counts (1/60 s units)
  uint32_t long_frames;    // frames where wall delta was clamped (>4 ticks)
  uint32_t wake_frames;    // frames where halo_woke() was non-zero (informational)
};
void halo_hiby_get_stats(struct HaloHibyStats *out);
void halo_hiby_reset_stats(void);

// Idle pacing cap in milliseconds (0 disables sleep). Default: 16 ms while active/awake;
// when the display is off or the sketch is pretend-asleep the loop waits for a key, 500 ms at most
// (50 ms for 3 s after a key). Not an exact clock for pages: dt stays at 4/60 s or less, halo_ms() is right.
void halo_hiby_set_idle_ms(uint32_t ms);

// For tests: the run loop believes that the device has just slept this long (docs/design/SLEEP.md).
void halo_hiby_pretend_slept(uint32_t ms);

// Asked once per drawn frame: non-zero = the sketch paints every pixel, so bands are not cleared to black first.
void halo_hiby_set_cover_check(int (*fn)(void));

// Waking and going dark, for the lock page. Both are called from the frame loop, outside drawing.
// Wake: once per wake, before the first frame is drawn and before the light goes on, whatever woke it;
// halo_woke(), halo_system_dark_reason() and halo_system_dark_for_ms() answer inside. NULL = none.
void halo_hiby_set_wake_hook(void (*fn)(void));
// Dark: once when the screen goes dark; reason is HALO_DARK_POWER or HALO_DARK_IDLE.
void halo_hiby_set_dark_hook(void (*fn)(int reason));
// Power clicked with the screen lit: asked before it goes dark. True = the app did something else, it stays lit.
void halo_hiby_set_power_hook(bool (*fn)(void));

// Optional animation-clock deadline for the idle loop (absolute halo_us() domain).
// 0 cancels. The loop wakes to update at/after this deadline even with no input/damage.
void halo_hiby_wake_at_us(uint64_t anim_us);
void halo_hiby_wake_in_ms(uint32_t ms);

#ifdef __cplusplus
}
#endif
