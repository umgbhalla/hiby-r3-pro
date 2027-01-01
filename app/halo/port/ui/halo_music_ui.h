// halo_music_ui.h — Halo music player UI (iPod nano 7 style) for HiBy R3 Pro, 360x480.
//
// Owned by halo-music-ui (assignment #3 item 6). Pure Halo core API: no fbdev, no evdev,
// no libc I/O beyond snprintf/string formatting. Fake static library and fake playback
// state (no audio backend); halo-core owns the frame loop and calls these entry points.
//
// Wiring (matches app/halo/port/halo_hiby.cpp):
//   setup():  halo_music_ui_setup(); then halo_begin(app_update, app_draw, cfg);
//   update(): keymask = halo_hiby_key_take(); if (keymask) halo_music_ui_key(keymask);
//             halo_music_ui_tick(dt);   // tick() calls halo_finger_update() first itself
//   draw():   halo_music_ui_draw();
//   loop():   halo_music_ui_loop();
//
// tick() runs halo_finger_update(), app state (fake playback clock, marquee/strip timers)
// and then halo_nav_update(dt); draw() calls halo_nav_draw(). All damage comes from
// HaloItem commit, so an idle screen produces zero damage.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Media key bitmask passed to halo_music_ui_key() (pressed edges; same bits as
// halo_hiby_key_take() / app/halo/port/halo_hiby_keys.h).
#define HALO_MUSIC_KEY_PLAYPAUSE (1u << 0)
#define HALO_MUSIC_KEY_NEXT      (1u << 1)
#define HALO_MUSIC_KEY_PREV      (1u << 2)
#define HALO_MUSIC_KEY_VOLUP     (1u << 3)
#define HALO_MUSIC_KEY_VOLDOWN   (1u << 4)
#define HALO_MUSIC_KEY_POWER     (1u << 5)

// One-time UI init: builds fake library tables, initialises item pools and registers the
// Halo nav home screen. Call before halo_begin(). Does not call halo_begin().
void halo_music_ui_setup(void);

// Halo update callback (after halo_finger_update and key dispatch in core).
void halo_music_ui_tick(float dt);

// Halo draw callback (per damaged band; calls halo_nav_draw()).
void halo_music_ui_draw(void);

// Sketch loop housekeeping (optional, cheap; safe to call every loop / frame).
void halo_music_ui_loop(void);

// Hardware/media key pressed-edge bitmask (HALO_MUSIC_KEY_*). Idempotent per call.
void halo_music_ui_key(uint8_t mask);

#ifdef __cplusplus
}
#endif
