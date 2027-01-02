// ui2_app.h — UI2 app shell, shared state and APIs (round 8, claude #711).
//
// Owns the data snapshots (hui_*, halo_diagnostics, halo_system), event polling,
// navigation stack + transitions, bar, gestures, overlays (toast, volume panel,
// confirm/battery dialogs, keyboard), kept-page buffers and cover caches.
//
// Wiring (same shape as halo_music_ui.h; final switch replaces the calls):
//   setup():  ui2_app_init(); halo_begin(update, draw, cfg);
//   update(): keymask = halo_hiby_key_take(); if (keymask) ui2_app_key(keymask);
//             ui2_app_tick(dt);   // calls halo_finger_update() first itself
//   draw():   ui2_app_draw();
//   loop():   ui2_app_loop();
// ui2_app_setup() calls ui2_app_init() if needed, so either order works.
#pragma once

#include <Halo.h>
#include <stdint.h>
#include <stddef.h>

#include "halo_ui_data.h"
#include "halo_diagnostics.h"
#include "ui2_draw.h"
#include "ui2_screens.h"

// ---------------------------------------------------------------------------
// Limits and enums
// ---------------------------------------------------------------------------
#define UI2_MAX_DEPTH 8
#define UI2_KEEP_A 0
#define UI2_KEEP_B 1
#define UI2_KEEP_DARK 2
#define UI2_KEEP_COUNT 3

// Module-private page modes used by the app test hooks; modules may ignore.
enum { UI2_NP_MODE_NORMAL = 0, UI2_NP_MODE_CONTROLS = 1, UI2_NP_MODE_LYRICS = 2,
       UI2_NP_MODE_LYRICS_UNAVAILABLE = 3, UI2_NP_MODE_QUEUE = 4 };

enum { UI2_CONFIRM_NONE = 0, UI2_CONFIRM_POWER_OFF = 1, UI2_CONFIRM_REBOOT = 2,
       UI2_CONFIRM_RESET_SETTINGS = 3 };

enum Ui2TransitionMode { UI2_TRANS_NONE = 0, UI2_TRANS_PUSH, UI2_TRANS_POP, UI2_TRANS_DRAG_BACK };

typedef void (*Ui2KeyboardDone)(Ui2App &app, const char *text);

// ---------------------------------------------------------------------------
// App state (one global instance via ui2_app())
// ---------------------------------------------------------------------------
struct Ui2App {
  bool inited = false;
  bool setup_done = false;

  // ---- data snapshots ----
  hui_playback pb{};
  hui_live_info live{};           // external source snapshot (kind/playing/caps/meta/time)
  hui_track tr{};
  bool has_track = false;
  uint32_t track_id = 0;
  hui_caps caps{};
  hui_services services{};
  bool bt_setting_on = false;     // snapshot of HUI_SET_BT_ON, read in tick (not draw)
  HaloDiagnostics diag{};
  bool diag_primed = false;
  uint32_t diag_last_ms = 0;
  uint32_t services_last_ms = 0;
  int brightness = 70;           // percent 0..100
  float np_time = 0.0f;
  hui_scan_status scan{};
  HaloDiagKeys keys{};
  HaloDiagLedStatus led{};
  bool diag_screen_was_active = false;
  char clock_buf[16] = "9:41";

  // ---- lyrics cache (Now Playing) ----
  int lyrics_state = 0;          // 0 none, 1 loading, 2 ready, 3 no lyrics, 4 unavailable, 5 wait track
  uint32_t lyrics_track = 0;
  int lyrics_count = 0;
  int64_t lyrics_ms[128] = {};
  char lyrics_text[128][96] = {};

  // ---- toast (single visible slot, 2 s hold + 100 ms fade, FIFO max 4) ----
  bool toast_showing = false;
  char toast_active[96] = {};
  uint32_t toast_until_ms = 0;
  char toast_queue[4][96] = {};
  int toast_qn = 0;
  float toast_anim = 0.0f;       // 0 out .. 1 shown (out fade 100 ms)

  // ---- volume panel (volume keys outside Now Playing) ----
  bool volume_panel_shown = false;
  uint32_t volume_panel_until_ms = 0;
  float volume_panel_anim = 0.0f;

  // ---- confirm dialog (Switch off / Restart / Reset settings) ----
  int confirm_action = UI2_CONFIRM_NONE;
  int confirm_shown_action = UI2_CONFIRM_POWER_OFF;  // kept during close fade
  float confirm_anim = 0.0f;     // 0 closed .. 1 shown
  int arm_confirm = 0;           // 0 none, 1 confirm, 2 cancel
  int confirm_err_rc = 0;
  int power_err_rc = 0;
  int reboot_err_rc = 0;
  int reset_err_rc = 0;
  uint64_t confirm_serial = 0;

  // ---- battery low dialog (10 %) ----
  bool battery_low_open = false;
  float battery_low_anim = 0.0f;
  uint32_t battery_low_until_ms = 0;
  int battery_low_pct = 10;
  int battery_low_arm = 0;
  int battery_bucket = -1;       // hysteresis bucket 0..100 or -1 unknown
  bool battery_low_once = false; // once per discharge

  // ---- keyboard overlay (Wi-Fi password, rename, ...) ----
  bool kb_open = false;
  char kb_title[64] = {};
  char kb_text[64] = {};
  int kb_max = 32;
  char kb_initial[64] = {};
  char kb_icon[24] = {};         // field icon sprite name ("" none; Search always sign_find)
  char kb_heading[64] = {};      // non-search white-area heading ("" falls back to kb_title)
  char kb_hint[128] = {};        // non-search short hint ("" none)
  Ui2KeyboardDone kb_done = nullptr;
  int kb_arm = -1;               // pressed key index
  uint64_t kb_serial = 0;

  // ---- navigation ----
  Ui2Page pages[UI2_MAX_DEPTH];
  int depth = 0;

  // ---- transition ----
  int trans_mode = UI2_TRANS_NONE;
  float trans_t = 0.0f;          // 0..1 for push/pop; dx px for drag
  float trans_dur = 0.3f;
  bool trans_zoom = false;       // Home -> page zoom
  bool trans_parent_home = false;
  float trans_start_dx = 0.0f;
  bool trans_finish_pop = false;
  bool trans_kept_ready = false;
  bool transitions_enabled = true;

  // ---- pending push wait for first list rows (round 11) ----
  // While true, the stack top is the child (enter/update/events run) but draw
  // shows the parent full with its pressed row; the slide starts when the
  // child list answers or after kPushWaitMaxMs (80 ms) from push_wait_t0_ms.
  bool push_wait = false;
  uint32_t push_wait_t0_ms = 0;

  // ---- Home return fly-in ----
  bool home_flyin_active = false;
  float home_flyin_t = 0.0f;
  float home_flyin_dur = 0.32f;

  // ---- app-level touch / bar gesture state ----
  int bar_arm = 0;               // 0 none, 1 back, 2 title, 3 play
  uint32_t bar_press_ms = 0;
  bool bar_hold_fired = false;
  bool back_drag_active = false;
  float back_drag_x0 = 0.0f;
  float back_drag_dx = 0.0f;
  int prev_key_hold_ms = 0;
  bool prev_key_back_fired = false;

  // ---- damage / idle bookkeeping ----
  bool dirty = true;
  bool force_damage = false;
  uint32_t frame_no = 0;
  uint32_t content_no = 0;       // counts changes of what rows show (library, track, covers, services)

  // ---- motion test metrics (modules may mirror their live values here) ----
  float test_scrub_ms = 0.0f;
  int test_scrubbing = 0;
  float test_progress_x = 0.0f;
  float test_volume_frac = 0.0f;
  float test_volume_x = 0.0f;
  int test_volume_dragging = 0;
  float test_sheet_amount = 0.0f;
  float test_slider_frac = -1.0f;
  int test_slider_row = -1;
  int test_home_pressed = -1;    // forced pressed Home icon for state screenshots
};

Ui2App &ui2_app(void);

// Modules call this from update()/enter()/event() whenever something they draw
// changed (the app turns it into halo_damage_all() once at the end of the tick).
static inline void ui2_app_dirty(Ui2App &app) { app.dirty = true; }
static inline void ui2_app_damage(Ui2App &app) { app.dirty = true; }  // alias

// ---------------------------------------------------------------------------
// Lifecycle and public entry points (C linkage, same shape as old UI)
// ---------------------------------------------------------------------------
extern "C" {
void ui2_app_init(void);
void ui2_app_setup(void);
void ui2_app_tick(float dt);
void ui2_app_draw(void);
void ui2_app_loop(void);
void ui2_app_key(uint8_t mask);
}

// ---------------------------------------------------------------------------
// Navigation
// ---------------------------------------------------------------------------
int ui2_nav_push(int screen, const Ui2Launch *launch = nullptr, bool animate = true);
int ui2_nav_push_library(int screen, hui_lib_kind kind,
                         hui_lib_kind parent_kind = HUI_LIB_SONGS, uint32_t parent = 0,
                         const char *search = nullptr, const char *title = nullptr,
                         bool animate = true);
void ui2_nav_pop(bool animate = true);
void ui2_nav_home(bool animate = true);
void ui2_nav_back(bool animate = true);
int ui2_nav_depth();
Ui2Page *ui2_nav_top();
Ui2Page *ui2_nav_at(int depth);
void ui2_nav_finish_transition();
void ui2_app_set_transitions(bool on);

// Screen table helpers (catalogue + internal ids).
const char *ui2_screen_name(int id);
int ui2_screen_group(int id);
uint32_t ui2_screen_bar_flags(int id);

// ---------------------------------------------------------------------------
// Shared data snapshots and actions
// ---------------------------------------------------------------------------
void ui2_refresh_playback(Ui2App &app);
void ui2_refresh_track(Ui2App &app);
void ui2_refresh_services(Ui2App &app);
void ui2_poll_diag(Ui2App &app, bool force, uint32_t interval_ms);

bool ui2_setting_force_disabled(const Ui2App &app, uint8_t id);
const char *ui2_setting_disabled_note(const Ui2App &app, uint8_t id, const char *fallback);
void ui2_format_slider_value(const hui_setting_def *d, int v, char *out, size_t n);
void ui2_setting_value_text(const Ui2App &app, uint8_t id, char *out, size_t n);
void ui2_apply_setting(Ui2App &app, uint8_t id, int32_t value);
float ui2_max_volume_frac(const Ui2App &app);

void ui2_do_play_list(Ui2App &app, uint32_t handle, int row, int shuffle);
void ui2_do_play_item(Ui2App &app, hui_lib_kind kind, uint32_t id, int shuffle);
void ui2_do_toggle_play(Ui2App &app);
void ui2_do_next(Ui2App &app);
void ui2_do_prev(Ui2App &app);
void ui2_do_seek(Ui2App &app, int64_t ms);
void ui2_do_set_volume(Ui2App &app, int pct, bool show_panel);
void ui2_do_volume_step(Ui2App &app, int delta, bool show_panel);
void ui2_do_toggle_shuffle(Ui2App &app);
void ui2_do_cycle_repeat(Ui2App &app);
void ui2_do_toggle_favorite(Ui2App &app, uint32_t track_id);
void ui2_do_queue_jump(Ui2App &app, int index);

void ui2_toast_push(Ui2App &app, const char *text);
void ui2_toast_push_event(Ui2App &app, hui_event_type type, const char *text, int32_t value);
void ui2_toast_reset(Ui2App &app);
const char *ui2_err_label(int rc);

void ui2_confirm_open(Ui2App &app, int action);
void ui2_confirm_close(Ui2App &app);
bool ui2_confirm_is_open(const Ui2App &app);
void ui2_battery_low_show(Ui2App &app, int pct);
void ui2_battery_low_close(Ui2App &app);
bool ui2_battery_low_is_open(const Ui2App &app);
bool ui2_overlay_modal(const Ui2App &app);

void ui2_keyboard_open(Ui2App &app, const char *title, const char *initial, int max_len,
                       Ui2KeyboardDone done);
void ui2_keyboard_close(Ui2App &app);
bool ui2_keyboard_is_open(const Ui2App &app);
const char *ui2_keyboard_text(const Ui2App &app);
// Round 11: non-search keyboard field icon and white-area heading/hint. Call after
// ui2_keyboard_open (open/close reset them to empty). icon_name "" clears the icon;
// Wi-Fi password passes "sign_lock". Search keeps its magnifier and ignores these.
void ui2_keyboard_set_icon(Ui2App &app, const char *icon_name);
void ui2_keyboard_set_heading(Ui2App &app, const char *heading, const char *hint);

// Lyrics cache helpers shared with the Now Playing module.
void ui2_lyrics_start(Ui2App &app);
void ui2_lyrics_capture(Ui2App &app, int count);
int ui2_lyrics_current_line(const Ui2App &app, int64_t pos_ms);

// ---------------------------------------------------------------------------
// Drawing helpers and caches
// ---------------------------------------------------------------------------
// Runtime lookup of a packed UI2 picture by generated name ("wall_graphite",
// "icon_music", "dot_on", ...). Returns nullptr if the sprite is not shipped.
const Ui2Pic *ui2_app_pic(const char *name);
const Ui2Pic *ui2_app_pic_any(const char *const *names, int count);

// Visible-only cover cache (px 64, 120, 240, 312, 360). Returns RGB565 pixels or
// nullptr while absent/pending; requests hui_art(art, px) when asked for a
// visible cover. Do not free the returned pointer.
const uint16_t *ui2_cover_get(Ui2App &app, uint32_t art, int px);
void ui2_cover_cache_reset();

// Kept pages (RAM budget <= 2.5 MB together with cover cache and row ring).
void ui2_kept_invalidate();
int ui2_kept_memory_bytes();
const uint16_t *ui2_kept_pixels(int slot);
void ui2_kept_render(Ui2App &app, int slot, Ui2Page &page);
void ui2_kept_dim(Ui2App &app, int dst, int src, int level); // level 0..256
void ui2_kept_draw(int slot, int dx, int dy, int level = 256);
void ui2_kept_draw_scaled(int slot, int dst_x, int dst_y, int dst_w, int dst_h);

// The quick panel keeps its pictures in the same slots (ui3_panel.cpp). Gives the slot to write in; with_page: the page
// of now with its bar is already in it.
uint16_t *ui2_kept_take(Ui2App &app, int slot, bool with_page);
// A sheet, menu or question lies on the page of now: no quick panel.
bool ui2_page_covered(Ui2App &app);

// Draw the app system bar for a page (used by app draw; exposed for tests).
void ui2_bar_draw(Ui2App &app, const Ui2Page &page);

// Module shared list helpers (optional; app handles HUI_EV_LIST/LIBRARY for
// Ui2Page::list fields automatically).
void ui2_list_open(Ui2App &app, Ui2List &l, const hui_query &q);
void ui2_list_close(Ui2List &l);
void ui2_list_catch(HaloList &l);  // before halo_list_update: a touch on a gliding list stops it and is no tap
void ui2_list_set_count(Ui2List &l, int n, bool preserve_scroll);
void ui2_list_on_event(Ui2App &app, Ui2List &l, const hui_event &ev);
void ui2_list_ensure_ready(Ui2App &app, Ui2List &l);
bool ui2_list_row(Ui2List &l, int row, hui_row *out);
float ui2_rubber_inv(float r);

// Formatting helpers shared by modules.
void ui2_fmt_time(char *out, int sec, bool remaining);
void ui2_fmt_bytes(char *out, size_t n, uint64_t bytes);
void ui2_fmt_capacity(char *out, size_t n, uint64_t free_b, uint64_t size_b);
void ui2_wrap_text(const HaloFont &f, const char *txt, float maxw, char *l1, size_t n1,
                   char *l2, size_t n2);

// ---------------------------------------------------------------------------
// Host / debug test hooks (not drawn, not touch controls)
// ---------------------------------------------------------------------------
extern "C" {
int ui2_app_screen_count(void);
const char *ui2_app_screen_name(int index);
int ui2_app_screen_show(int index);
int ui2_app_screen_current(void);
int ui2_app_page_current(void);
int ui2_app_test_state(const char *name);

float ui2_app_test_pager_offset(void);
int ui2_app_test_pager_page(void);
int ui2_app_test_pager_dragging(void);
float ui2_app_test_pager_x(int page);
float ui2_app_test_list_scroll(void);
float ui2_app_test_list_fling_v(void);
int ui2_app_test_list_flinging(void);
int ui2_app_test_list_owned(void);
float ui2_app_test_scrub_ms(void);
int ui2_app_test_scrubbing(void);
float ui2_app_test_progress_x(void);
float ui2_app_test_volume_frac(void);
float ui2_app_test_volume_x(void);
int ui2_app_test_volume_dragging(void);
float ui2_app_test_sheet_amount(void);
float ui2_app_test_confirm_amount(void);
float ui2_app_test_slider_frac(void);
int ui2_app_test_slider_row(void);
int ui2_app_test_transition(void);
float ui2_app_test_transition_t(void);
int ui2_app_test_kept_bytes(void);
// Round 11 blank-first-page wait: 1 while a push is waiting for its first rows
// (the slide has not started yet), 0 otherwise. tap_ms() is halo_ms() at the
// tapping push (valid while pending); wait_ms() is elapsed ms under the 80 ms cap.
int ui2_app_test_transition_pending(void);
int ui2_app_test_push_wait(void);
uint32_t ui2_app_test_transition_tap_ms(void);
uint32_t ui2_app_test_transition_wait_ms(void);
void ui2_app_test_set_transitions(int on);

// Round 11 keyboard geometry hooks (same canonical layout draw + hit testing use).
// Pages: 0 letters, 1 digits/symbols (123), 2 symbols (#+=).
// Key codes: 0..127 ASCII key ('A'..'Z' uppercase; letters type lowercase unless
// SHIFT is latched), 200 SHIFT, 201 erase, 202 page cycle (123 -> #+= -> ABC),
// 203 space, 204 Done, 205 Cancel. Every drawn clickable key is included.
// rects(): returns total keys on page (0 on invalid page, 32/33/33 keys), writes
// up to max entries. key_at(): returns code at (x,y) on page's layout, or -1.
int ui2_app_test_keyboard_page_count(void);
int ui2_app_test_keyboard_page(void);
int ui2_app_test_keyboard_rects(int page, int *x, int *y, int *w, int *h, int *code, int max);
int ui2_app_test_keyboard_key_at(int page, float x, float y);
}
