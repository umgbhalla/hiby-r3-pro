// halo_music_ui.h — Halo music player UI entry points for HiBy R3 Pro, 360x480.
//
// Round 8 (claude #711): the active UI is the new UI2 look (ui/ui2_*.cpp: final
// glass/Inter art, bars, cards, sliders, dialogs, overlays and screen modules). The
// old flat nano-style UI has been deleted. halo_music_ui.cpp is now a thin adapter
// that forwards this stable C API to ui2_app_setup/tick/draw/loop/key and the
// ui2_app_* test hooks, so halo_hiby.cpp and the host harness keep their wiring.
// All library/playback/settings/services data still goes through halo_ui_data.h
// (hui_*); live diagnostics go through halo_diagnostics.h. Unavailable hardware
// features/values are shown disabled/unavailable, never invented.
//
// Wiring (unchanged, matches app/halo/port/halo_hiby.cpp):
//   setup():  halo_music_ui_setup(); then halo_begin(app_update, app_draw, cfg);
//   update(): keymask = halo_hiby_key_take(); if (keymask) halo_music_ui_key(keymask);
//             halo_music_ui_tick(dt);   // tick() calls halo_finger_update() first itself
//   draw():   halo_music_ui_draw();
//   loop():   halo_music_ui_loop();
//
// tick() forwards to ui2_app_tick(dt) (halo_finger_update first, hui_tick, event drain,
// toast/volume/dialog timers, diagnostics/services polling, page updates, transitions
// and damage). draw() forwards to ui2_app_draw() (page + system bar + overlays). All
// damage is reported through Halo damage regions, so an idle screen stays clean.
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

// Normal UI entry points (thin forwarding to ui2_app_*).
void halo_music_ui_setup(void);              // ui2_app_init + ui2_app_setup
void halo_music_ui_tick(float dt);           // ui2_app_tick (finger update first)
void halo_music_ui_draw(void);               // ui2_app_draw
void halo_music_ui_loop(void);               // sketch loop hook (no per-loop work)
void halo_music_ui_key(uint8_t mask);        // media keys (HALO_MUSIC_KEY_*) -> ui2_app_key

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
// Returns 0 on success, negative for an unknown name. Forwards to the UI2 app named
// states (ui2_app_test_state + screen-module test_state hooks); old flat-state aliases
// listed above are kept where the UI2 app maps them.
// UI2 confirm dialog geometry: dark dialog card x 22..338 y 141..341; Cancel touch
// x 38..180 and Confirm x 180..322, y 263..323. Confirm states do not call
// hui_power_off()/hui_reboot(); Confirm calls them and shows the error on failure.
// UI2 toast: panel centered near the bottom (toast art/face x 72..288, y 404..452 for
// the short face; long text wraps); 3 s each, FIFO. Diagnostics states use the live
// halo_diag_* providers (no fake values): host tests set HaloDiagPaths fixtures before
// calling them; "diagnostics_led_active" starts the LED test which the UI restores
// when leaving the Diagnostics screen.
int         halo_music_ui_test_state(const char *name);

// Round 7 hidden depth demo (claude #663 item 5): test_state("ui2_demo") only. It is
// not in the screen catalogue (screen_current returns -1 while active) and is not
// reachable from Home, keys or touch. It draws 2 sliding pages of 6 generated glass
// icons over a fixed dithered gradient wallpaper; no on-screen test controls. The
// wrapper routes tick/draw/keys to ui2_demo_* while active.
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
//   pager_offset: home pager continuous offset in pages (UI2 Home has 2 pages: 0..1,
//     rubber beyond ends)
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
