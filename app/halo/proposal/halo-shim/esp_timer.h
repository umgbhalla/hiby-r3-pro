// esp_timer.h — PROPOSAL (unbuilt, static analysis only: halo-shim item 6)
// Linux/musl replacement for PopkaStudio studio/engine/shim/esp_timer.h.
//
// Contract (same as the ESP32 header): int64_t esp_timer_get_time() returns microseconds since
// boot, 64-bit, never wrapping within a human lifetime. The web shim backed it with the page's
// double page_us (studio/engine/halo_web.cpp:42-44).
//
// Linux: CLOCK_MONOTONIC (proven on the HiBy by app/test/fbtest.c:33 and app/player/port/disp.c:26).
// We anchor at first use so the value starts near 0, like the board/browser. Define
// HALO_SHIM_CLOCK=CLOCK_BOOTTIME at build time if time across kernel suspend should count
// (CLOCK_BOOTTIME includes suspend; CLOCK_MONOTONIC stops during suspend).
#pragma once

#include <stdint.h>
#include <time.h>

#ifndef HALO_SHIM_CLOCK
#define HALO_SHIM_CLOCK CLOCK_MONOTONIC
#endif
#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 1
#endif

// inline (not static inline): C++17 guarantees one static-local t0 across all translation units.
inline int64_t halo_shim_raw_us() {
  struct timespec ts;
  if (clock_gettime(HALO_SHIM_CLOCK, &ts) != 0) return 0;
  return (int64_t)ts.tv_sec * 1000000ll + (int64_t)(ts.tv_nsec / 1000);
}

inline int64_t esp_timer_get_time() {
  static const int64_t t0 = halo_shim_raw_us();
  return halo_shim_raw_us() - t0;
}
