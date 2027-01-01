// HaloClock.h — PROPOSAL (unbuilt, static analysis only: halo-shim item 6)
// Linux/musl replacement for PopkaStudio studio/engine/shim/HaloClock.h.
// It is found before lib/Halo/src/HaloClock.h because the shim include dir comes first
// (-I shim -I Halo). Do NOT compile the real HaloClock.h on the HiBy: it needs WiFi.h,
// esp_sntp.h and a FreeRTOS NTP task.
//
// Time on the HiBy: the kernel rtc_hctosys sets system time from jz-rtc at boot (k23-rtc.md).
// The clock is "valid" only after 2025-01-01, matching real HaloClock.h:49 and the sketch's
// own non-Wi-Fi fallback (PopkaWatch.ino:29-30). Override HALO_CLOCK_VALID_MIN (e.g. 0) to
// treat any system time as valid like the browser shim.
//
// Compat: on a non-__EMSCRIPTEN__ build some sketch files compile their SS_WIFI / power paths
// and reference hclk_handle, hclk_state, hclk_ssid, hclk_nets (sysset.h:106-115, power.h:695-696,
// wxapp.h:18, shade_rect.h:293, radio_net.h:112-125). Those are provided here as inert statics
// so the sketch compiles without WiFi.h; the settings row is cosmetic.
#pragma once

#include <Halo.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#ifndef HALO_CLOCK_VALID_MIN
#define HALO_CLOCK_VALID_MIN 1735689600  // 2025-01-01 UTC (real HaloClock.h:49)
#endif

// Inert board-clock state expected by the sketch's WiFi UI/commands.
[[maybe_unused]] static volatile bool hclk_synced = false;
[[maybe_unused]] static volatile bool hclk_scan_req = false;
[[maybe_unused]] static volatile uint8_t hclk_state = 0;  // 0 wait, 1 synced, 2 nonet, 3 noinet
[[maybe_unused]] static char hclk_tz[48] = "UTC0";
[[maybe_unused]] static const char *hclk_ssid = "";
[[maybe_unused]] static const char *hclk_pass = "";
[[maybe_unused]] static int hclk_nets = 0;
[[maybe_unused]] static int hclk_good = 0;
[[maybe_unused]] static TaskHandle_t hclk_handle = nullptr;
[[maybe_unused]] static uint32_t hclk_every = 6 * 3600;
[[maybe_unused]] static volatile bool hclk_hold = false;
[[maybe_unused]] static volatile bool hclk_busy = false;

static inline bool halo_clock_valid() {
  return time(nullptr) > (time_t)HALO_CLOCK_VALID_MIN;
}

// No network in this shim: keep the API, do nothing.
[[maybe_unused]] static inline void halo_clock_online(void (*)(), uint32_t) {}
[[maybe_unused]] static inline void halo_clock_network(const char *, const char *) {}

static inline void halo_clock_begin(const char *tz, const char * = nullptr, const char * = nullptr) {
  snprintf(hclk_tz, sizeof(hclk_tz), "%s", tz ? tz : "UTC0");
  setenv("TZ", hclk_tz, 1);
  tzset();
  hclk_state = halo_clock_valid() ? 1 : 0;
  LOG("clock: system time\n");
}

// Stubs for code paths that only exist with the real WiFi clock.
[[maybe_unused]] static inline bool hclk_scan_asked() { return false; }
[[maybe_unused]] static inline bool hclk_wait_joined(uint32_t, bool (*)()) { return false; }
[[maybe_unused]] static inline void hclk_status() {
  static const char *const name[4] = {"wait", "synced", "nonet", "noinet"};
  LOG("wifi: status %s %s\n", name[hclk_state & 3], hclk_ssid);
}
