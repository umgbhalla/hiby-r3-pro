// ui3_shade.h — the one layer above the pages: lock page, clock, charging, quick panel, idle page, empty battery
// (docs/design/ui3/UI3-SPEC.md sections 1.3 and 2).
//
// While the state is not NONE the app draws ui3_shade_draw() and not the page, touches and keys come here first, and
// the page below does not repaint. LOCK, CLOCK, IDLE and PANEL have their real pages; CHARGING and EMPTY still show a
// plain one that can be left. The clock faces themselves are in ui3_clock, the quick panel in ui3_panel.
#pragma once

#include <stdint.h>

#include "ui2_app.h"

// ---------------------------------------------------------------------------
// The state machine: a pure function of events, nothing else in here
// ---------------------------------------------------------------------------
// From weakest to strongest. A page that comes by itself never replaces a stronger one. When a state ends the
// next one is NONE, never the weaker one from before.
enum Ui3ShadeState {
  UI3_SHADE_NONE = 0,
  UI3_SHADE_IDLE,
  UI3_SHADE_PANEL,
  UI3_SHADE_CHARGING,
  UI3_SHADE_CLOCK,  // as strong as LOCK: a wake shows one or the other
  UI3_SHADE_LOCK,
  UI3_SHADE_EMPTY
};

enum Ui3ShadeEvent {
  UI3_SHADE_EV_DARK = 0,  // the screen went dark, whatever the reason
  UI3_SHADE_EV_WAKE,      // the screen is lit again (facts.cable: the cable did it, else Power)
  UI3_SHADE_EV_POWER,     // Power with a lit screen. Only CHARGING answers; for the rest the screen goes dark
  UI3_SHADE_EV_UNLOCK,    // the knob ran to its end
  UI3_SHADE_EV_DRAG,      // sideways drag over the clock
  UI3_SHADE_EV_CLOSE,     // panel closed, idle page touched
  UI3_SHADE_EV_PULL,      // the quick panel is asked for
  UI3_SHADE_EV_REST,      // nobody touched the player for a while
  UI3_SHADE_EV_EMPTY,     // the battery is empty
  UI3_SHADE_EV_LOCK,      // the lock tile of the panel. Without music or Lock Screen nothing: the caller darkens
  UI3_SHADE_EV_STAY,      // the 5 s of the charging page are over: may the clock follow? If not, the caller darkens
  UI3_SHADE_EV_COUNT
};

struct Ui3ShadeFacts {
  bool music;         // playing or paused
  bool lock_on;       // setting Lock Screen
  bool time_on_wake;  // setting Time On Wake
  bool clock_ok;      // somebody set the clock since the battery was empty
  bool modal;         // dialog or keyboard open on the page
  bool grace;         // the idle timer made it dark less than 5 s ago
  bool cable;         // plugging in the cable lit the screen, not Power: only CHARGING may follow
  bool flat;          // battery at 0 % and no cable
  bool charge = false;  // Clock While Charging may come: its switch is on, clock set, cable in, no music playing
};

struct Ui3ShadeSm {
  uint8_t state;     // Ui3ShadeState
  bool dark;
  bool was_locked;   // CHARGING, CLOCK, LOCK or EMPTY went dark last: then the 5 s grace must not open the player
  bool locked = false;  // dark since, and nobody pressed Power: a touch on the charging clock must not open the player
  bool charge = false;  // IDLE only: it is Clock While Charging, not the idle page of Now Playing
};

Ui3ShadeSm ui3_shade_step(Ui3ShadeSm s, int event, const Ui3ShadeFacts &f);

// ---------------------------------------------------------------------------
// For the app
// ---------------------------------------------------------------------------
void ui3_shade_init(Ui2App &app);  // once, also sets the wake and dark hooks of halo_hiby.h
int  ui3_shade_state(void);
bool ui3_shade_active(void);       // state is not NONE
// Every tick, after the data snapshots and before the page update.
void ui3_shade_tick(Ui2App &app, float dt);
// Right after it; reads halo_finger. True: the page gets nothing in this tick.
bool ui3_shade_touch(Ui2App &app);
// HALO_HIBY_KEY_* mask. True: the shade did what the key says, the page gets nothing.
bool ui3_shade_key(Ui2App &app, uint8_t mask);
void ui3_shade_draw(Ui2App &app);
// The lock tile of the quick panel: the lock page, still lit, or the dark screen.
void ui3_shade_lock(Ui2App &app);
// PULL, REST and EMPTY come from outside in later rounds; tests use it too.
void ui3_shade_event(int event);
