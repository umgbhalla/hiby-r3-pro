// ui3_idle.h - idle page "Wall": twelve covers, now and then one turns over (docs/design/ui3/UI3-SPEC.md 6.2).
//
// Needs 12 albums with a cover. They load one at a time, so the idle page shows its other picture until ready() says true.
#pragma once

#include <stdint.h>

bool ui3_idle_wall_start(void);          // takes its memory; false: none left, or no list
void ui3_idle_wall_stop(void);           // gives it back; may be called at any time
bool ui3_idle_wall_ready(void);          // all twelve are there
// Once per tick: loads the next cover and, if it may move, turns one every 4 s. Damages only the cover that turns.
void ui3_idle_wall_tick(float dt, bool move);
void ui3_idle_wall_draw(void);           // paints every pixel, inside draw() only
