// halo_hiby_port.h — PROPOSAL, UNBUILT (work item 5: halo-port-contract).
//
// Halo's rectangular public API (Halo.h) exposes only two logical buttons: BOOT
// (halo_boot_click / halo_boot_long) and PWR (halo_pwr_event).  The HiBy R3 Pro
// kernel has different physical keys on two evdev devices (docs/re/k14-keys.md):
//   adc_key  (AXP202 ADC): PlayPause=164, Next=163, Vol+=115, Vol-=114
//   gpio-keys (GPIO60/63): Prev=165, Power=116
//
// The music player needs all of them.  This is an optional out-of-contract
// extension idea for the sketch/port boundary; item 8/11 may instead map a
// subset onto Halo's BOOT/PWR API.  It is deliberately separate from Halo.h.
#pragma once

#include <stdint.h>

// Bitmask, one bit per HiBy key (evdev keycodes are in comments).
enum : uint8_t {
  HALO_HIBY_KEY_PLAYPAUSE = 1u << 0,  // 164
  HALO_HIBY_KEY_NEXT      = 1u << 1,  // 163
  HALO_HIBY_KEY_PREV      = 1u << 2,  // 165
  HALO_HIBY_KEY_VOLUP     = 1u << 3,  // 115
  HALO_HIBY_KEY_VOLDOWN   = 1u << 4,  // 114
  HALO_HIBY_KEY_POWER     = 1u << 5,  // 116
};

// Proposed: bitmask of keys currently held, polled from evdev (adc_key + gpio-keys).
// Long-press detection for Power (and optional click/long split) belongs in the
// port; a full event API (down/up/long) can replace this if needed.
uint8_t halo_hiby_keys_down();
