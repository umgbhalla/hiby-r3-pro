// ui3_clock.cpp - clock faces. See ui3_clock.h and docs/design/ui3/UI3-SPEC.md 6.1.
#include "ui3_clock.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "halo_system.h"
#include "ui2_fonts.h"
#include "ui2_widgets.h"
#include "ui3_clock_digits.h"
#include "ui3_wall.h"

namespace {

// ---------------------------------------------------------------------------
// Layout and colours (spec 6.1)
// ---------------------------------------------------------------------------
const int kW = HALO_W, kH = HALO_H;
const float kCx = 180.0f, kCy = 250.0f, kRing = 171.0f;
const int kDateBase = 48, kHalfBase = 456, kFootBase = 476;
const int kLift = 24, kPickDateBase = 36;  // above the buttons (y 404): the ring ends at y 397
const int kTimeBase = 268, kDigitalDateBase = 314;
const int kFootW = 336;
const float kPi = 3.14159265f;

// Numbers on the white face: the nano colours that can be read on white (3.4 to 1 or more, calculated in the spec).
const uint32_t kNumbers[] = {0x3B3B3B, 0x008A96, 0xBF6D93, 0xC70007, 0x898C80, 0xCE216C, 0x4886D6};
const char *const kNames[UI3_FACE_COUNT] = {"Analog Black", "Analog White", "Digital"};

struct Look {
  uint32_t ground, ink, numbers, second, date, foot;
};

Look look_of(int choice) {
  const int colour = choice & 15;
  switch (choice >> 4) {
    case UI3_FACE_WHITE: return {0xFFFFFF, 0x000000, kNumbers[colour], 0xBF1900, 0x3B3B3B, 0x3B3B3B};
    case UI3_FACE_DIGITAL: {
      const uint32_t g = ui3_wall_colour_rgb(colour);  // dark enough for white digits
      return {g, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF};
    }
    default: return {0x000000, 0xFFFFFF, 0xFFFFFF, 0xE0301E, 0xD0D2D6, 0x8A8D92};
  }
}

int g_choice;
Ui3Bar g_marks[60];  // the ring, made once

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline bool band_hits_y(int y0, int y1) { return !(y1 < hb.y || y0 > hb.y + hb.rows - 1); }

int valid(int32_t choice) {
  const int face = (int)(choice >> 4), colour = (int)(choice & 15);
  if (choice < 0 || face >= UI3_FACE_COUNT) return 0;
  return colour < ui3_clock_colours(face) ? (int)choice : face << 4;  // a colour it does not have reads as its first
}

// ---------------------------------------------------------------------------
// Bars
// ---------------------------------------------------------------------------
// From `from` to `to` px away from the middle of the clock, turn 0..1 clockwise from 12. up: how much higher it stands.
Ui3Bar bar_at(float turn, float from, float to, float hw, float r, int up = 0) {
  Ui3Bar b;
  b.ux = sinf(turn * 2.0f * kPi);
  b.uy = -cosf(turn * 2.0f * kPi);
  const float mid = (from + to) * 0.5f;
  b.cx = kCx + b.ux * mid;
  b.cy = kCy - (float)up + b.uy * mid;
  b.half = (to - from) * 0.5f;
  b.hw = hw;
  b.r = r;
  return b;
}

// Rows the bar can touch, edge pixels included.
void bar_rows(const Ui3Bar &b, int *y0, int *y1) {
  const float e = fabsf(b.uy) * b.half + fabsf(b.ux) * b.hw + 1.0f;
  *y0 = imax((int)floorf(b.cy - e), 0);
  *y1 = imin((int)ceilf(b.cy + e), kH - 1);
}

// Columns of row y the bar can touch: inside both pairs of its sides, one pixel wider for the soft edge.
bool bar_span(const Ui3Bar &b, int y, int *x0, int *x1) {
  const float dy = (float)y + 0.5f - b.cy, len = b.half + 1.0f, wide = b.hw + 1.0f;
  float lo = -1000.0f, hi = 1000.0f;
  if (fabsf(b.ux) > 1e-4f) {
    const float p = (-len - dy * b.uy) / b.ux, q = (len - dy * b.uy) / b.ux;
    lo = fmaxf(lo, fminf(p, q));
    hi = fminf(hi, fmaxf(p, q));
  } else if (fabsf(dy) > len) {
    return false;
  }
  if (fabsf(b.uy) > 1e-4f) {
    const float p = (dy * b.ux - wide) / b.uy, q = (dy * b.ux + wide) / b.uy;
    lo = fmaxf(lo, fminf(p, q));
    hi = fminf(hi, fmaxf(p, q));
  } else if (fabsf(dy) > wide) {
    return false;
  }
  if (lo > hi) return false;
  *x0 = imax((int)ceilf(lo + b.cx - 0.5f), 0);
  *x1 = imin((int)floorf(hi + b.cx - 0.5f), kW - 1);
  return *x0 <= *x1;
}

// Damage follows the bar band by band: a slanted hand as one box would be most of the clock.
void damage_bar(const Ui3Bar &b) {
  int y0, y1;
  bar_rows(b, &y0, &y1);
  for (int top = y0 / HALO_ROWS * HALO_ROWS; top <= y1; top += HALO_ROWS) {
    int a = kW, z = -1;
    for (int y = imax(top, y0); y <= imin(top + HALO_ROWS - 1, y1); y++) {
      int x0, x1;
      if (!bar_span(b, y, &x0, &x1)) continue;
      a = imin(a, x0);
      z = imax(z, x1);
    }
    if (a <= z) halo_damage(a, top, z, top);
  }
}

void draw_bar(const Ui3Bar &b, uint32_t rgb) {
  int y0, y1;
  bar_rows(b, &y0, &y1);
  y0 = imax(y0, hb.y);
  y1 = imin(y1, hb.y + hb.rows - 1);
  const uint16_t solid = halo_565(rgb);
  const int r5 = (int)(rgb >> 19) & 31, g6 = (int)(rgb >> 10) & 63, b5 = (int)(rgb >> 3) & 31;
  for (int y = y0; y <= y1; y++) {
    int x0, x1;
    if (!bar_span(b, y, &x0, &x1)) continue;
    x0 = imax(x0, hb.x0);
    x1 = imin(x1, hb.x1);
    uint16_t *row = halo_row(y);
    const float dy = (float)y + 0.5f - b.cy;
    for (int x = x0; x <= x1; x++) {
      const float dx = (float)x + 0.5f - b.cx;
      // How far outside the bar the pixel lies, below 0 is inside.
      const float a = fabsf(dx * b.ux + dy * b.uy) - (b.half - b.r), c = fabsf(dy * b.ux - dx * b.uy) - (b.hw - b.r);
      const float d = (a > 0.0f && c > 0.0f ? sqrtf(a * a + c * c) : fmaxf(a, c)) - b.r;
      if (d <= -0.5f) row[x] = solid;
      else if (d < 0.5f) halo_blend(row + x, r5, g6, b5, (int)((0.5f - d) * 256.0f + 0.5f));
    }
  }
}

// ---------------------------------------------------------------------------
// Words
// ---------------------------------------------------------------------------
void words(const HaloFont *f, const char *s, int cx, int base, uint32_t rgb, int fit = 0) {
  if (!f || !s[0]) return;
  const int top = base - f->ascent;
  if (band_hits_y(top - 2, top + f->line + 2)) halo_text(*f, s, (float)cx, (float)top, rgb, 1.0f, 1, 1.0f, 0, -1, (float)fit);
}

void date_line(const Ui3Clock &c, char (&out)[48]) {  // the digital face has AM or PM behind the date
  snprintf(out, sizeof out, "%s%s%s", c.date, c.half[0] ? "  " : "", c.half);
}

// ---------------------------------------------------------------------------
// What the clock shows
// ---------------------------------------------------------------------------
bool analog(const Ui3Clock &c) { return (c.choice >> 4) != UI3_FACE_DIGITAL; }
int lift(const Ui3Clock &c) { return c.picking && analog(c) ? kLift : 0; }
int date_base(const Ui3Clock &c) { return c.picking ? kPickDateBase : kDateBase; }

void read_time(Ui3Clock &c, int64_t now) {
  c.minute = now < 0 ? -1 : now / 60;
  ui3_clock_words(c.minute, c.time, c.date, c.half);
  if (c.minute < 0) return;
  c.hour_hand = bar_at((float)(c.minute % 720) / 720.0f, -18, 94, 6, 6, lift(c));
  c.minute_hand = bar_at((float)(c.minute % 60) / 60.0f, -18, 168, 3, 3, lift(c));
}

void read_second(Ui3Clock &c, int64_t now) {
  c.sec = now >= 0 && c.seconds && analog(c) ? (int)(now % 60) : -1;
  if (c.sec >= 0) c.second_hand = bar_at((float)c.sec / 60.0f, -31, 166, 1.5f, 1.5f, lift(c));
}

void make_marks() {
  if (g_marks[0].half > 0) return;
  for (int i = 0; i < 60; i++)
    g_marks[i] = i % 5 ? bar_at((float)i / 60.0f, kRing - 3, kRing, 1.5f, 1.5f)
                       : bar_at((float)i / 60.0f, kRing - 10, kRing, 2.25f, 0.75f);
}

void draw_analog(const Ui3Clock &c, const Look &k) {
  words(ui2_font("reg20"), c.date, kW / 2, date_base(c), k.date);
  const int up = lift(c);
  if (!c.picking) words(ui2_font("reg20"), c.half, kW / 2, kHalfBase, k.date);
  for (Ui3Bar m : g_marks) {
    m.cy -= (float)up;
    if (band_hits_y((int)m.cy - 7, (int)m.cy + 7)) draw_bar(m, k.ink);
  }
  const HaloFont *big = ui2_font("bold40");
  words(big, "12", 180, 134 - up, k.numbers);
  words(big, "3", 312, 266 - up, k.numbers);
  words(big, "6", 180, 398 - up, k.numbers);
  words(big, "9", 46, 266 - up, k.numbers);
  if (c.minute < 0) return;
  draw_bar(c.hour_hand, k.ink);
  draw_bar(c.minute_hand, k.ink);
  if (c.sec < 0) return;
  draw_bar(c.second_hand, k.second);
  draw_bar({kCx, kCy - (float)up, 1, 0, 5, 5, 5}, k.second);  // the pin it turns on
}

// ---------------------------------------------------------------------------
// The page that picks a face
// ---------------------------------------------------------------------------
enum { ARM_NONE = 0, ARM_CANCEL, ARM_SET, ARM_FACE };
const int kButtonY = 404, kButtonW = 130, kCancelX = 46, kSetX = 184;
const Ui2TouchRect kCancelTouch = {36, 398, 144, 60}, kSetTouch = {180, 398, 144, 60};
const float kSwipe = 40.0f;

struct Picker {
  Ui3Clock clock;
  int arm;
  bool down;  // the armed button looks pressed
} g_pick;     // the page can be open only once

void picker_show(Ui2App &app, Picker &p, int choice) {
  ui3_clock_show(p.clock, choice, true, kNames[choice >> 4], true);
  ui2_app_dirty(app);
}

void picker_enter(Ui2App &app, Ui2Page &) {
  Picker &p = g_pick;
  p.arm = ARM_NONE;
  p.down = false;
  picker_show(app, p, g_choice);
}

void picker_touch(Ui2App &app) {
  Picker &p = g_pick;
  const HaloFinger &f = halo_finger;
  // Every touch from y 44 down is ours, so a swipe to the right changes the face and does not go back.
  if (f.pressed && f.y0 >= 44.0f && halo_finger_claim(&p)) {
    const int x = (int)f.x0, y = (int)f.y0;
    p.arm = ui2_touch_hit(kCancelTouch, x, y) ? ARM_CANCEL
            : ui2_touch_hit(kSetTouch, x, y)  ? ARM_SET
            : y < 398                         ? ARM_FACE
                                              : ARM_NONE;
  }
  if (f.owner != &p || p.arm == ARM_NONE) return;
  const Ui2TouchRect &button = p.arm == ARM_CANCEL ? kCancelTouch : kSetTouch;
  const bool over = p.arm != ARM_FACE && ui2_touch_hit(button, (int)f.x, (int)f.y);
  p.down = f.down && over && ui2_press_shown();
  if (!f.released) return;
  const int arm = p.arm, choice = p.clock.choice, face = choice >> 4;
  p.arm = ARM_NONE;
  if (arm != ARM_FACE) {
    if (!over) return;
    if (arm == ARM_SET) ui3_clock_save(choice);
    ui2_nav_pop(true);  // the page is gone after this
    return;
  }
  const float dx = f.x - f.x0;
  if (fabsf(dx) >= kSwipe && fabsf(dx) > fabsf(f.y - f.y0)) {
    const int next = (face + (dx < 0 ? 1 : UI3_FACE_COUNT - 1)) % UI3_FACE_COUNT;
    picker_show(app, p, next == g_choice >> 4 ? g_choice : next << 4);
  } else if (f.tap && ui3_clock_colours(face) > 1) {
    picker_show(app, p, face << 4 | ((choice & 15) + 1) % ui3_clock_colours(face));
  }
}

int looks_pressed(const Picker &p) { return p.down && p.arm != ARM_FACE ? p.arm : (int)ARM_NONE; }

// A finger that lies still paints nothing: only a button that changes its look does.
void picker_update(Ui2App &app, Ui2Page &, float) {
  Picker &p = g_pick;
  ui3_clock_tick(p.clock);
  const int was = looks_pressed(p);
  picker_touch(app);
  const int is = looks_pressed(p);
  if (is == was) return;
  const int x = (is ? is : was) == ARM_CANCEL ? kCancelX : kSetX;
  halo_damage(x, kButtonY, x + kButtonW - 1, kButtonY + 47);
}

void picker_draw(Ui2App &, Ui2Page &) {
  const Picker &p = g_pick;
  ui3_clock_draw(p.clock);
  // Nobody has set the clock: say so, show no invented time.
  if (p.clock.minute < 0) words(ui2_font("reg20"), "The clock is not set", kW / 2, 258 - lift(p.clock), look_of(p.clock.choice).date);
  ui2_button_draw(UI2_BTN_BLACK, kCancelX, kButtonY, kButtonW, "Cancel", looks_pressed(p) == ARM_CANCEL);
  ui2_button_draw(UI2_BTN_BLACK, kSetX, kButtonY, kButtonW, "Set", looks_pressed(p) == ARM_SET);
}

}  // namespace

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------
const char *ui3_clock_face_name(int face) { return face >= 0 && face < UI3_FACE_COUNT ? kNames[face] : ""; }

int ui3_clock_colours(int face) {
  return face == UI3_FACE_WHITE ? (int)(sizeof kNumbers / sizeof *kNumbers) : face == UI3_FACE_DIGITAL ? UI3_WALL_COLOURS : 1;
}

void ui3_clock_load(void) {
  int32_t v = 0;
  g_choice = halo_prefs_get_i32("display/clock_face", &v) ? valid(v) : 0;
}

int ui3_clock_choice(void) { return g_choice; }

void ui3_clock_save(int choice) {
  choice = valid(choice);
  if (choice == g_choice) return;
  g_choice = choice;
  halo_prefs_put_i32("display/clock_face", choice);
}

int64_t ui3_clock_now(void) {
  if (!halo_system_clock_valid()) return -1;
  const int32_t tz = hui_setting_get(HUI_SET_TZ_MINUTES);
  return halo_system_realtime_sec() + (tz == HUI_VALUE_INVALID ? 0 : (int64_t)tz * 60);
}

void ui3_clock_words(int64_t minute, char *time, char *date, char *half) {
  static const char *const kDay[7] = {"Thursday", "Friday", "Saturday", "Sunday", "Monday", "Tuesday", "Wednesday"};
  static const char *const kMonth[12] = {"January", "February", "March",     "April",   "May",      "June",
                                         "July",    "August",   "September", "October", "November", "December"};
  time[0] = date[0] = half[0] = 0;
  if (minute < 0) return;
  int hour = (int)(minute / 60 % 24);
  const int64_t days = minute / 1440;
  const bool h24 = hui_setting_get(HUI_SET_CLOCK_24H) != 0;
  if (!h24) {
    snprintf(half, 4, "%s", hour < 12 ? "AM" : "PM");
    hour = hour % 12 ? hour % 12 : 12;
  }
  snprintf(time, 8, h24 ? "%02d:%02d" : "%d:%02d", hour, (int)(minute % 60));
  // Day count to date, years counted from March so that the leap day comes last.
  const int64_t doe = (days + 719468) % 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int doy = (int)(doe - (365 * yoe + yoe / 4 - yoe / 100)), mp = (5 * doy + 2) / 153;
  snprintf(date, 40, "%s, %d %s", kDay[days % 7], doy - (153 * mp + 2) / 5 + 1, kMonth[mp < 10 ? mp + 2 : mp - 10]);
}

void ui3_clock_show(Ui3Clock &c, int choice, bool seconds, const char *foot, bool picking) {
  make_marks();
  c.choice = valid(choice);
  c.seconds = seconds;
  c.picking = picking;
  snprintf(c.foot, sizeof c.foot, "%s", foot);
  const int64_t now = ui3_clock_now();
  read_time(c, now);
  read_second(c, now);
}

void ui3_clock_foot(Ui3Clock &c, const char *foot) {
  if (!strcmp(c.foot, foot)) return;
  snprintf(c.foot, sizeof c.foot, "%s", foot);
  halo_damage((kW - kFootW) / 2, kFootBase - 18, (kW + kFootW) / 2 - 1, kH - 1);
}

void ui3_clock_tick(Ui3Clock &c) {
  const int64_t now = ui3_clock_now(), minute = now < 0 ? -1 : now / 60;
  if (minute != c.minute) {
    const Ui3Clock was = c;
    read_time(c, now);
    if (was.minute < 0 || minute < 0) {
      halo_damage_all();
    } else if (analog(c)) {
      for (const Ui3Bar &b : {was.hour_hand, c.hour_hand, was.minute_hand, c.minute_hand}) damage_bar(b);
      if (strcmp(was.date, c.date)) halo_damage(20, date_base(c) - 20, kW - 21, date_base(c) + 6);
      if (strcmp(was.half, c.half)) halo_damage(150, kHalfBase - 20, 210, kHalfBase + 6);
    } else {
      halo_damage(20, 176, kW - 21, kTimeBase + 3);
      if (strcmp(was.date, c.date) || strcmp(was.half, c.half)) halo_damage(20, kDigitalDateBase - 20, kW - 21, kDigitalDateBase + 6);
    }
  }
  const int was_sec = c.sec;
  const Ui3Bar was_hand = c.second_hand;
  read_second(c, now);
  if (c.sec == was_sec) return;
  if (was_sec >= 0) damage_bar(was_hand);
  if (c.sec >= 0) damage_bar(c.second_hand);
}

void ui3_clock_draw(const Ui3Clock &c) {
  const Look k = look_of(c.choice);
  ui2_fill(0, 0, kW - 1, kH - 1, k.ground);
  if (analog(c)) {
    draw_analog(c, k);
  } else {
    char line[48];
    date_line(c, line);
    words(&kDigits118, c.time, kW / 2, kTimeBase, k.ink);
    words(ui2_font("reg20"), line, kW / 2, kDigitalDateBase, k.date);
  }
  words(ui2_font("bold16"), c.foot, kW / 2, kFootBase, k.foot, kFootW);
}

const Ui2ScreenOps *ui3_clock_ops(int screen) {
  static const Ui2ScreenOps ops = [] {
    Ui2ScreenOps o;
    o.enter = picker_enter;
    o.update = picker_update;
    o.draw = picker_draw;
    o.back_blocked = [](Ui2App &, Ui2Page &) { return halo_finger.y0 >= 44.0f; };
    return o;
  }();
  return screen == UI2_SCR_CLOCK_FACE ? &ops : nullptr;
}
