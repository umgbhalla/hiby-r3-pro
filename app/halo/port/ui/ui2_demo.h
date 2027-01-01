// ui2_demo.h — hidden depth demo screen (claude #663 item 5).
//
// Test-only state "ui2_demo" in halo_music_ui_test_state(): not in the screen
// catalogue, not reachable from Home, keys or touch outside the test hooks.
// Two pages of six glass icons (12 total) generated once by code (premade
// 565+A8 spans, no live blur/scale) over a fixed dithered gradient wallpaper,
// sliding whole-pixel horizontally with the Halo pager physics.
#pragma once

#include <stdint.h>

void ui2_demo_enter(void);   // build icons once, reset pager to page 0, damage all
void ui2_demo_reset(void);   // leave demo (pixels are now the caller's to redraw)
bool ui2_demo_active(void);
void ui2_demo_tick(float dt);
void ui2_demo_draw(void);    // draw current band inside draw()

// Test hooks (host tests / report metrics):
float ui2_demo_offset(void);
void ui2_demo_set_offset(float off);  // clamp 0..1, whole-pixel layout, issues damage
void ui2_demo_stats_reset(void);      // resets Ui2Stats and enables text ink counting
void ui2_demo_stats_get(uint32_t *px_written, uint32_t *px_skipped, uint32_t *runs_opaque,
                        uint32_t *runs_alpha, uint32_t *calls);
