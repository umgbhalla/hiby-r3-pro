// PROPOSAL, UNBUILT — HiBy R3 Pro media-key extension for the Halo port.
// Halo's rectangular public API only models BOOT and PWR; the R3 Pro has six keys on two
// evdev devices (docs/re/k14-keys.md):
//   adc_key  : PlayPause 164, Next 163, VolUp 115, VolDown 114
//   gpio-keys: Previous 165 (also BOOT), Power 116 (wakeup)
// The port queues pressed edges; the sketch consumes them in update() and decides intents
// (port never writes the mixer from input — architecture invariant S13).
#pragma once
#include <stdint.h>

enum : uint8_t {
  HALO_HIBY_KEY_PLAYPAUSE = 1u << 0,  // 164
  HALO_HIBY_KEY_NEXT      = 1u << 1,  // 163
  HALO_HIBY_KEY_PREV      = 1u << 2,  // 165 (same physical key as Halo BOOT)
  HALO_HIBY_KEY_VOLUP     = 1u << 3,  // 115
  HALO_HIBY_KEY_VOLDOWN   = 1u << 4,  // 114
  HALO_HIBY_KEY_POWER     = 1u << 5,  // 116 (0x20)
};

#ifdef __cplusplus
extern "C" {
#endif
// One-shot pressed edges since the last call (returned bits are cleared).
uint8_t halo_hiby_key_take(void);
// Currently held keys bitmask (level; does not clear).
uint8_t halo_hiby_keys_down(void);
#ifdef __cplusplus
}
#endif
