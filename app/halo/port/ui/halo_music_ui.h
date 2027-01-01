// halo_music_ui.h — Halo music player UI (iPod nano 7 style) for HiBy R3 Pro, 360x480.
//
// Owned by halo-music-ui-2 (assignment #454 round 2). Pure Halo core API drawing, no fbdev,
// no evdev, no libc I/O beyond string formatting. All library/playback/settings/services
// data and actions go through halo_ui_data.h (hui_*); live system diagnostics go through
// halo_diagnostics.h (halo_diag_*). Unavailable hardware features are shown disabled.
//
// Wiring (matches app/halo/port/halo_hiby.cpp):
//   setup():  halo_music_ui_setup(); then halo_begin(app_update, app_draw, cfg);
//   update(): keymask = halo_hiby_key_take(); if (keymask) halo_music_ui_key(keymask);
//             halo_music_ui_tick(dt);   // tick() calls halo_finger_update() first itself
//   draw():   halo_music_ui_draw();
//   loop():   halo_music_ui_loop();
//
// tick() calls halo_finger_update(), advances hui_tick(), drains hui events, polls
// halo_diagnostics, runs the UI state and then halo_nav_update(dt); draw() calls
// halo_nav_draw(). All damage comes from HaloItem commit, so an idle screen is clean.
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

// Normal UI entry points.
void halo_music_ui_setup(void);              // hui_init(), slots, home pager, nav root
void halo_music_ui_tick(float dt);           // halo_finger_update(), hui tick/events, state
void halo_music_ui_draw(void);               // halo_nav_draw()
void halo_music_ui_loop(void);               // sketch loop hook (no per-loop work)
void halo_music_ui_key(uint8_t mask);        // media keys (HALO_MUSIC_KEY_*)

// ---- Host/debug test hooks (never drawn on screen, not touch controls) -------------
//
// These let halo-hosttest / a temporary harness show every screen or UI state and read
// the screen catalogue. They are plain C functions, safe to call at any time between
// ticks; screen_show* resets navigation to Home and opens the target as one level above
// Home (Back returns to Home). No fake data is changed except starting playback where a
// screen needs a current track (Now Playing, Queue).
//
// Screen catalogue:
int         halo_music_ui_screen_count(void);
const char *halo_music_ui_screen_name(int index); // NULL for bad index
int         halo_music_ui_screen_show(int index); // 0 ok, negative bad index
int         halo_music_ui_screen_current(void);   // catalogue index of top screen, -1 unknown

// Named states for screens that have sub-states or need playback:
//   "home", "home_page1", "home_page2",
//   "now_playing", "now_playing_playing", "now_playing_paused",
//   "now_playing_strip", "now_playing_queue", "queue_panel",
//   "queue", "diagnostics", "settings", "search", "search_keyboard",
//   "search_results", "rescan_running", "eq",
//   "disabled_bt", "disabled_wifi", "disabled_usb", "disabled_dsd",
//   "storage", "about", "bluetooth", "wifi", "usb_mode", "dsd_mode",
//   "language", "sleep_timer", "folder", "folder_songs", "playlist_songs".
// Returns 0 on success, negative for an unknown name.
int         halo_music_ui_test_state(const char *name);

#ifdef __cplusplus
}
#endif
