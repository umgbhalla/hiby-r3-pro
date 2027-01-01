// halo_hiby_optional_stubs.cpp — PROPOSAL, UNBUILT (work item 5: halo-port-contract).
//
// Honest "no" stubs for the OPTIONAL part of the Halo port contract, for a
// rectangular (no HALO_ROUND) HiBy R3 Pro music player.  See
// docs/halo-port/port-contract.md §9 for the mandatory surface that must be
// implemented for real elsewhere (frame/damage, touch, display/backlight,
// audio, log/commands, clock, keys/power, battery if the wrapper is kept).
//
// Compile only in the HiBy port; suppress a group with the matching
// HALO_HIBY_HAVE_* macro once a real driver for that group exists.
//
// HiBy is a rectangle: Halo's round-only symbols (halo_boot_short,
// halo_boot_edges, halo_take_palm, halo_pwr_key_event, halo_boot_long(bool),
// halo_charge_limit_set, halo_power_off) are intentionally NOT defined here.
#ifdef HALO_ROUND
#error "halo_hiby_optional_stubs.cpp is for the rectangular HiBy port (HALO_ROUND must not be defined)"
#endif

#include <Halo.h>
#include "halo_hiby_port.h"

// ---------- Motion / steps / IMU: not needed for a music player ----------
#ifndef HALO_HIBY_HAVE_MOTION
bool halo_motion_begin(int) { return false; }
bool halo_steps_begin() { return false; }
uint32_t halo_steps() { return 0; }
uint32_t halo_motion_count() { return 0; }
bool halo_imu_begin() { return false; }
bool halo_imu_read(HaloImu &) { return false; }
void halo_imu_end() {}
#endif

// ---------- Microphones (recorder only): no path on the Halo contract ----------
#ifndef HALO_HIBY_HAVE_MIC
int halo_mic_begin(int) { return 0; }
int halo_mic_read(int16_t *, int) { return 0; }
float halo_mic_db() { return -90.0f; }
void halo_mic_db2(float &mic1, float &mic2) { mic1 = mic2 = -90.0f; }
void halo_mic_end() {}
#endif

// ---------- Raw I2C: no core/sketch caller; port uses sysfs/evdev/ALSA ----------
#ifndef HALO_HIBY_HAVE_I2C
HaloI2c halo_i2c(uint8_t) { return nullptr; }
bool halo_i2c_write(HaloI2c, uint8_t, uint8_t) { return false; }
bool halo_i2c_read(HaloI2c, uint8_t, uint8_t *, int) { return false; }
#endif

// ---------- Serial binary mode / quiet log marker ----------
#ifndef HALO_HIBY_HAVE_LOG
volatile bool halo_quiet = false;
#endif
#ifndef HALO_HIBY_HAVE_SERIAL_BINARY
void halo_serial_binary(bool) {}
#endif

// ---------- Trace: core references these symbols (halo_trace_name is called by hu_begin) ----------
#ifndef HALO_HIBY_HAVE_TRACE
volatile bool halo_trace_on = false;
void halo_trace_put(uint8_t, uint32_t, uint16_t, uint16_t) {}
void halo_trace_name(uint8_t, const char *, char) {}
void halo_trace_pump() {}
#endif

// ---------- Optional fast veil: needed only if board.h defines HALO_FAST_VEIL ----------
#ifdef HALO_FAST_VEIL
// Portable fallback matching PopkaStudio studio/engine/halo_web.cpp:58-67
// (each 565 channel isolated; web/board formula).
void halo_fast_veil(uint16_t *p, int n, uint16_t color, int A) {
  const uint32_t kinv = 256u - (unsigned)A;
  const uint32_t veil = (((color & 0xF800u) * (uint32_t)A >> 8) & 0xF800u) |
                        (((color & 0x07E0u) * (uint32_t)A >> 8) & 0x07E0u) |
                        ((color & 0x001Fu) * (uint32_t)A >> 8);
  for (int i = 0; i < n; i++) {
    const uint32_t c = p[i];
    const uint32_t r = ((c & 0xF800u) * kinv >> 8) & 0xF800u;
    const uint32_t g = ((c & 0x07E0u) * kinv >> 8) & 0x07E0u;
    const uint32_t b = (c & 0x001Fu) * kinv >> 8;
    p[i] = (uint16_t)(r + g + b + veil);
  }
}
#endif

// ---------- Optional HiBy media-key extension placeholder ----------
#ifndef HALO_HIBY_HAVE_KEYS
uint8_t halo_hiby_keys_down() { return 0; }
#endif
