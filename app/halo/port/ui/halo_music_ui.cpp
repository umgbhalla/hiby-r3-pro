// halo_music_ui.cpp — thin adapter over the UI2 app (round 8, claude #711).
//
// The old flat nano-style UI has been deleted. This translation unit keeps the
// stable C entry points declared in halo_music_ui.h for halo_hiby.cpp and the
// host test harness and forwards them to the UI2 app shell (ui2_app.*) in
// ui/ui2_app.cpp, which owns state, navigation, drawing and input.
//
// The round 7 hidden depth demo (ui2_demo.cpp, test_state("ui2_demo")) is still
// compiled and routed here: while it is active it owns tick/draw/keys, and it
// is not in the screen catalogue (screen_current() returns -1).
#include "halo_music_ui.h"

#include <Halo.h>
#include <string.h>
#include "ui2_app.h"
#include "ui2_demo.h"

extern "C" {

// ---------------------------------------------------------------------------
// Hidden round 7 depth demo routing
// ---------------------------------------------------------------------------
static void leave_ui2_demo(void) {
  if (ui2_demo_active()) {
    ui2_demo_reset();
    halo_damage_all();
  }
}

// ---------------------------------------------------------------------------
// Normal UI entry points
// ---------------------------------------------------------------------------
void halo_music_ui_setup(void) {
  ui2_demo_reset();
  ui2_app_init();
  ui2_app_setup();
}

void halo_music_ui_tick(float dt) {
  if (ui2_demo_active()) {
    halo_finger_update();
    ui2_demo_tick(dt);
    return;
  }
  ui2_app_tick(dt);  // calls halo_finger_update() first itself
}

void halo_music_ui_draw(void) {
  if (ui2_demo_active()) {
    ui2_demo_draw();
    return;
  }
  ui2_app_draw();
}

void halo_music_ui_loop(void) {
  if (ui2_demo_active()) return;
  ui2_app_loop();
}

void halo_music_ui_key(uint8_t mask) {
  if (ui2_demo_active()) return;  // hidden test screen ignores media keys
  ui2_app_key(mask);              // key bits match HALO_HIBY_KEY_*
}

// ---------------------------------------------------------------------------
// Host/debug test hooks (catalogue + state setup)
// ---------------------------------------------------------------------------
int halo_music_ui_screen_count(void) { return ui2_app_screen_count(); }

const char *halo_music_ui_screen_name(int index) { return ui2_app_screen_name(index); }

int halo_music_ui_screen_current(void) {
  if (ui2_demo_active()) return -1;  // hidden test screen, not in the catalogue
  return ui2_app_screen_current();
}

int halo_music_ui_screen_show(int index) {
  if (index < 0 || index >= ui2_app_screen_count()) return -1;
  leave_ui2_demo();
  return ui2_app_screen_show(index);
}

int halo_music_ui_test_state(const char *name) {
  if (!name) return -1;
  if (strcmp(name, "ui2_demo") == 0) {
    // Hidden depth demo (round 7, #663 item 5): test-only, never in the
    // catalogue. Reset the normal UI underneath, then enter the demo.
    ui2_demo_reset();
    ui2_app_test_state("home");
    ui2_demo_enter();
    return 0;
  }
  leave_ui2_demo();
  return ui2_app_test_state(name);
}

// ---------------------------------------------------------------------------
// Live motion inspection hooks (forwarded to UI2 app mirrors)
// ---------------------------------------------------------------------------
float halo_music_ui_test_pager_offset(void) { return ui2_app_test_pager_offset(); }
int halo_music_ui_test_pager_page(void) { return ui2_app_test_pager_page(); }
int halo_music_ui_test_pager_dragging(void) { return ui2_app_test_pager_dragging(); }
float halo_music_ui_test_pager_x(int page) { return ui2_app_test_pager_x(page); }
float halo_music_ui_test_list_scroll(void) { return ui2_app_test_list_scroll(); }
float halo_music_ui_test_list_fling_v(void) { return ui2_app_test_list_fling_v(); }
int halo_music_ui_test_list_flinging(void) { return ui2_app_test_list_flinging(); }
int halo_music_ui_test_list_owned(void) { return ui2_app_test_list_owned(); }
float halo_music_ui_test_scrub_ms(void) { return ui2_app_test_scrub_ms(); }
int halo_music_ui_test_scrubbing(void) { return ui2_app_test_scrubbing(); }
float halo_music_ui_test_progress_x(void) { return ui2_app_test_progress_x(); }
float halo_music_ui_test_volume_frac(void) { return ui2_app_test_volume_frac(); }
float halo_music_ui_test_volume_x(void) { return ui2_app_test_volume_x(); }
int halo_music_ui_test_volume_dragging(void) { return ui2_app_test_volume_dragging(); }
float halo_music_ui_test_sheet_amount(void) { return ui2_app_test_sheet_amount(); }
float halo_music_ui_test_confirm_amount(void) { return ui2_app_test_confirm_amount(); }
float halo_music_ui_test_slider_frac(void) { return ui2_app_test_slider_frac(); }
int halo_music_ui_test_slider_row(void) { return ui2_app_test_slider_row(); }

// ---------------------------------------------------------------------------
// Round 7 hidden depth demo hooks (test_state("ui2_demo") only)
// ---------------------------------------------------------------------------
int halo_music_ui_test_ui2_demo_active(void) { return ui2_demo_active() ? 1 : 0; }
float halo_music_ui_test_ui2_demo_offset(void) { return ui2_demo_offset(); }
void halo_music_ui_test_ui2_demo_set_offset(float off) { ui2_demo_set_offset(off); }
void halo_music_ui_test_ui2_demo_stats_reset(void) { ui2_demo_stats_reset(); }
void halo_music_ui_test_ui2_demo_stats(uint32_t *px_written, uint32_t *px_skipped,
                                       uint32_t *runs_opaque, uint32_t *runs_alpha,
                                       uint32_t *calls) {
  ui2_demo_stats_get(px_written, px_skipped, runs_opaque, runs_alpha, calls);
}

}  // extern "C"
