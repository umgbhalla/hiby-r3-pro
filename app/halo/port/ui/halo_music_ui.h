// halo_music_ui.h — Halo music player UI (iPod nano 7 style) for HiBy R3 Pro, 360x480.
//
// Owned by halo-music-ui-3 (round 3: claude #508 UI items). Pure Halo core API drawing, no
// fbdev, no evdev, no libc I/O beyond string formatting. All library/playback/settings/
// services data and actions go through halo_ui_data.h (hui_*); live system diagnostics,
// buttons, LED self-test and SD card go through halo_diagnostics.h (halo_diag_*).
// Unavailable hardware features/values are shown disabled/unavailable, never invented.
//
// Wiring (matches app/halo/port/halo_hiby.cpp):
//   setup():  halo_music_ui_setup(); then halo_begin(app_update, app_draw, cfg);
//   update(): keymask = halo_hiby_key_take(); if (keymask) halo_music_ui_key(keymask);
//             halo_music_ui_tick(dt);   // tick() calls halo_finger_update() first itself
//   draw():   halo_music_ui_draw();
//   loop():   halo_music_ui_loop();
//
// tick() calls halo_finger_update(), advances hui_tick(), drains hui events (including
// HUI_EV_PLAY_ERROR/HUI_EV_NOTICE as a single 3 s bottom toast, HUI_EV_LIST for async
// list answers, HUI_EV_LYRICS, HUI_EV_TRACK/STATE playback events, HUI_EV_LIBRARY and
// HUI_EV_SCAN), polls halo_diagnostics, runs the UI state and then halo_nav_update(dt);
// draw() calls halo_nav_draw(). All damage comes from HaloItem commit, so an idle
// screen is clean. Lists show Loading... until HUI_EV_LIST arrives; an empty list with
// a scan running shows Scanning... with progress; a finished empty library shows
// Library is empty. Settings ends with Switch off / Restart rows (confirm sheet;
// hui_power_off()/hui_reboot() are called only on Confirm, errors show Unavailable).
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
//   "now_playing_strip" (alias "now_playing_sheet"/"now_playing_cover_tap"):
//       cover-tap control sheet (shuffle/repeat/heart/lyrics + volume; queue is the
//       Now Playing header button or the queue panel state below),
//   "now_playing_lyrics" (alias "lyrics"): readable lyrics panel (track with lyrics),
//   "now_playing_lyrics_unavailable" (alias "lyrics_unavailable"),
//   "now_playing_queue", "queue_panel", "queue",
//   "diagnostics", "diagnostics_lower", "diagnostics_buttons", "diagnostics_led",
//   "diagnostics_sd", "diagnostics_buttons_led_sd", "diagnostics_led_active",
//   "settings", "settings_end",
//   "settings_confirm_off" (aliases "settings_switch_off_confirm", "confirm_power_off"),
//   "settings_confirm_restart" (aliases "settings_restart_confirm", "confirm_reboot"),
//   "toast_notice", "toast_error", "toast_long" (3 s bottom toast; auto-dismisses),
//   "search", "search_keyboard", "search_results", "rescan_running",
//   "empty_library", "library_loading", "large_library" (Songs; configure the fake
//       library/delay first with hui_fake_*), "large_albums" (Albums),
//   "scanning", "scanning_library" (Songs + hui_scan(1)),
//   "eq", "eq_center", "eq_bands", "eq_curve", "album_covers",
//   "disabled_bt", "disabled_wifi", "disabled_usb", "disabled_dsd",
//   "storage", "about", "bluetooth", "wifi", "usb_mode", "dsd_mode",
//   "language", "sleep_timer", "folder", "folder_songs", "playlist_songs".
// Returns 0 on success, negative for an unknown name.
// Settings confirm sheet geometry: card x 24..336 y 136..336; Cancel x 40..172 and
// Confirm x 188..320, y 252..308. Confirm sheet states do not
// call hui_power_off()/hui_reboot(); a Confirm tap calls them and shows Unavailable on
// a negative error. Toast panel: x 16..344, y 412..472, text 18 px wrapped to 2 lines.
// Diagnostics states use the live halo_diag_* providers (no fake values): host tests set
// HaloDiagPaths fixtures before calling them; "diagnostics_led_active" starts the LED test
// which the UI restores when leaving the Diagnostics screen.
int         halo_music_ui_test_state(const char *name);

// Round 7 hidden depth demo (claude #663 item 5): test_state("ui2_demo") only. It is
// not in the screen catalogue (screen_current returns -1 while active) and is not
// reachable from Home, keys or touch. It draws 2 sliding pages of 6 generated glass
// icons over a fixed dithered gradient wallpaper; no on-screen test controls.
int   halo_music_ui_test_ui2_demo_active(void);
float halo_music_ui_test_ui2_demo_offset(void);
void  halo_music_ui_test_ui2_demo_set_offset(float off);  // 0..1 pages, whole-px layout, damages
// Last-frame helper pixel counters (reset before a frame with frame_at; stats enabled
// by reset). uint32_t* outputs may be NULL; order: written, skipped, opaque runs,
// alpha runs, helper calls.
void  halo_music_ui_test_ui2_demo_stats_reset(void);
void  halo_music_ui_test_ui2_demo_stats(uint32_t *px_written, uint32_t *px_skipped,
                                        uint32_t *runs_opaque, uint32_t *runs_alpha, uint32_t *calls);

// Live motion inspection hooks for per-frame host motion tests (not drawn; harmless in
// production). Values are read from the current UI state between ticks/frames.
//   pager_offset: home pager continuous offset in pages (0..HOME_PAGES-1, rubber beyond ends)
//   pager_page:   home pager integer target page
//   pager_dragging: 1 while the finger owns the home pager gesture
//   pager_x(page): x shift in px used by home layout for that page (whole-pixel draw value)
//   list_scroll/fling_v/flinging/owned: top page slot's continuous list scroll px, fling
//     velocity px/s, 1 while flinging or settling at an edge, 1 while the finger owns it
//   scrub_ms/scrubbing/progress_x: Now Playing scrub target ms, 1 while scrubbing, and the
//     progress fill end / knob x in screen px (scrub target while scrubbing)
//   volume_frac/volume_x/volume_dragging: Now Playing sheet volume knob fraction 0..1,
//     its x in screen px, 1 while dragging (continuous following the finger)
//   sheet_amount/confirm_amount: cover sheet / Settings confirm sheet shown amount 0..1
//   slider_frac/slider_row: active Settings/EQ slider drag finger fraction, row (-1 none)
float halo_music_ui_test_pager_offset(void);
int   halo_music_ui_test_pager_page(void);
int   halo_music_ui_test_pager_dragging(void);
float halo_music_ui_test_pager_x(int page);
float halo_music_ui_test_list_scroll(void);
float halo_music_ui_test_list_fling_v(void);
int   halo_music_ui_test_list_flinging(void);
int   halo_music_ui_test_list_owned(void);
float halo_music_ui_test_scrub_ms(void);
int   halo_music_ui_test_scrubbing(void);
float halo_music_ui_test_progress_x(void);
float halo_music_ui_test_volume_frac(void);
float halo_music_ui_test_volume_x(void);
int   halo_music_ui_test_volume_dragging(void);
float halo_music_ui_test_sheet_amount(void);
float halo_music_ui_test_confirm_amount(void);
float halo_music_ui_test_slider_frac(void);
int   halo_music_ui_test_slider_row(void);

#ifdef __cplusplus
}
#endif
