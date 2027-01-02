// ui3_clock.h - clock faces, drawn by our own code (docs/design/ui3/UI3-SPEC.md 6.1).
//
// Three places show one: waking with Time On Wake (with second hand), the idle page "Clock" and Clock While Charging.
// A fourth is the page where the owner picks a face. The page at rest draws nothing; with a second hand it draws once a
// second, only the bands the hand touches; without one, once a minute.
#pragma once

#include <stdint.h>

#include "ui2_app.h"

// Stored in halo.prefs as display/clock_face = face * 16 + colour: never renumber.
enum Ui3ClockFace { UI3_FACE_BLACK = 0, UI3_FACE_WHITE = 1, UI3_FACE_DIGITAL = 2, UI3_FACE_COUNT };

const char *ui3_clock_face_name(int face);  // "Analog Black", "Analog White", "Digital"
int ui3_clock_colours(int face);            // how many colours it has: 1, 7, 12

void ui3_clock_load(void);      // reads the choice from flash: at start, not while drawing
int ui3_clock_choice(void);     // from memory; always a face and colour that exist
void ui3_clock_save(int choice);  // writes flash, so only when the owner presses Set

// Seconds since 1970 in the owner's time zone, -1 while nobody has set the clock.
int64_t ui3_clock_now(void);
// Time without AM or PM ("12:59"), date ("Saturday, 2 January"), and "AM", "PM" or "" in 24-hour time.
// All three are empty for a minute below 0. time 8 bytes, date 40, half 4.
void ui3_clock_words(int64_t minute, char *time, char *date, char *half);

// A straight bar with round corners: a hand or a mark.
struct Ui3Bar {
  float cx, cy;    // its middle
  float ux, uy;    // direction along it
  float half, hw;  // half its length and half its width
  float r;         // corner; r == hw gives round ends
};

// What one clock page shows now.
struct Ui3Clock {
  int choice;
  bool seconds;    // has a second hand (analog faces only)
  bool picking;    // above Cancel and Set: the analog face stands higher and has no AM or PM under the ring
  int64_t minute;  // local, -1: no time known, then there are no hands and no digits
  int sec;         // -1: no second hand
  char time[8], date[40], half[4], foot[HUI_TEXT];
  Ui3Bar hour_hand, minute_hand, second_hand;
};

// All anew; the caller repaints the page. picking: on the page with Cancel and Set.
void ui3_clock_show(Ui3Clock &c, int choice, bool seconds, const char *foot, bool picking = false);
void ui3_clock_foot(Ui3Clock &c, const char *foot);  // the line at the bottom; damages it if it changed
void ui3_clock_tick(Ui3Clock &c);                    // once per tick; damages what moved
void ui3_clock_draw(const Ui3Clock &c);              // paints every pixel of the screen, inside draw() only

// The page "Clock Face": swipe changes the face, tap its colour, Cancel, Set. For the table of screens in ui2_app.cpp.
const Ui2ScreenOps *ui3_clock_ops(int screen);
