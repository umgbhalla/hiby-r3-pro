// ui3_panel.h — the quick panel: pulled down from the title bar, over any page (docs/design/ui3/UI3-SPEC.md section 3).
//
// It is the page of the shade state UI3_SHADE_PANEL. ui3_shade.cpp decides when it is there and calls everything here.
// It uses the three kept pages of the app and no memory of its own: A is the panel, DARK the page below it, B the dark
// background of a sheet or question that lies on the panel.
#pragma once

#include <stdint.h>

#include "ui2_app.h"

// State NONE, every tick: does this finger pull the panel down? Makes the two pictures while the finger rests on the bar.
void ui3_panel_pull(Ui2App &app);

// State PANEL
void ui3_panel_enter(Ui2App &app);
void ui3_panel_leave(void);
void ui3_panel_tick(Ui2App &app, float dt);
void ui3_panel_touch(Ui2App &app);
void ui3_panel_key(Ui2App &app, uint8_t mask);
void ui3_panel_draw(void);

// Play and Previous on a lit screen act when they are let go, because holding them does something else: Play opens and
// closes the panel, Previous goes back. This takes them out of the mask; the tick gives them back.
uint8_t ui3_panel_hold_keys(const Ui2App &app, uint8_t mask);
void ui3_panel_keys_tick(Ui2App &app);

// For tests
int ui3_panel_edge(void);   // lower edge: 32 closed, 392 open
int ui3_panel_child(void);  // 0 nothing, else the sheet or question on the panel
