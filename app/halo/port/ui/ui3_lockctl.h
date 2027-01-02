// ui3_lockctl.h — music controls on the lock page (docs/design/ui3/UI3-SPEC.md sections 2.3 and 2.4).
//
// A tap on the cover shows a glass panel over its lower part: Previous, Play or Pause, Next and the volume line. It goes
// away by itself. It never unlocks, and it is part of the LOCK state: the state machine of ui3_shade.h does not know it.
// ui3_shade.cpp calls these; nothing else does.
#pragma once

#include "ui2_app.h"

bool ui3_lockctl_open(void);    // true from the tap that opens it until it begins to go away
void ui3_lockctl_close(void);   // fade out now: the unlock knob was touched
void ui3_lockctl_reset(void);   // gone at once: the lock page ends or the screen goes dark
// Every tick of the lock page, after the song and the line.
void ui3_lockctl_tick(Ui2App &app, float dt);
// Right after it, for every touch that is not the unlock knob's.
void ui3_lockctl_touch(Ui2App &app);
// A key was pressed. True: the volume is seen on the panel, the big volume sign is not needed.
bool ui3_lockctl_key(void);
// On top of the cover.
void ui3_lockctl_draw(void);
