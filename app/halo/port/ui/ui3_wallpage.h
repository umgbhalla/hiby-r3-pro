// ui3_wallpage.h - choosing a wallpaper: the grid of six and the preview with Cancel and Set (UI3-SPEC 4.4).
// The pictures themselves come from ui3_wall.h. Here: the two pages, and when the picture behind Home is made.
#pragma once

#include "ui2_app.h"

// The draw and touch functions of UI2_SCR_WALLPAPER and UI2_SCR_WALL_PREVIEW; null for any other page.
const Ui2ScreenOps *ui3_wallpage_ops(int screen);

// Every tick, whatever page shows: makes a slice of the picture behind Home and keeps From Cover up to date.
void ui3_wallpage_tick(Ui2App &app);

// The page is pushed but its pictures are not ready: the old page may stay a moment longer.
bool ui3_wallpage_pending(const Ui2Page &page);
// The preview shows and makes a new colour: nothing may be repainted until it is ready.
bool ui3_wallpage_hold(const Ui2App &app);
// Makes the rest of the preview at once. Before it is copied under a dialog or a slide, and when a covered page comes back.
void ui3_wallpage_finish(void);

// "Rays, Teal" or "Graphite": the value line of the Settings row.
void ui3_wallpage_value(char *out, size_t n);

// 0: known name and shown.
int ui3_wallpage_test_state(Ui2App &app, const char *name);
