// ui3_idle.cpp - the moving wall of covers. See ui3_idle.h.
#include "ui3_idle.h"

#include <Halo.h>

#include <math.h>
#include <new>
#include <string.h>

#include "halo_ui_data.h"
#include "ui2_draw.h"

namespace {

const int kSide = 120, kCols = 3, kPlaces = 12;
const float kEveryS = 4.0f, kTurnS = 0.4f;
const int kTries = 200;  // albums looked at without finding a cover before we give up

struct Wall {
  // One more than the places: the cover that comes next is loaded before its place turns.
  uint16_t px[kPlaces + 1][kSide * kSide];
  uint32_t art[kPlaces + 1];  // 0: nothing loaded
  uint8_t at[kPlaces];        // which picture stands in a place
  uint8_t spare;              // the picture that is in no place
  int have;                   // pictures loaded so far, at most kPlaces while filling
  uint32_t list;
  int albums, next, step;     // walk through the album list
  int tries;
  uint32_t asked;             // art that is being loaded
  int asks;
  int turning, last;          // place, -1: none
  bool swapped;
  float t;                    // since the last turn began or ended
  int width;                  // of the cover that turns
  uint8_t from[kSide];        // its source column for each column
};

Wall *g_wall;

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }

int gcd(int a, int b) { return b ? gcd(b, a % b) : a; }

uint32_t dice() {  // which album, which place: nobody needs better chance than this
  static uint32_t s = 2463534242u;
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

void damage_place(int p) {
  const int x = p % kCols * kSide, y = p / kCols * kSide;
  halo_damage(x, y, x + kSide - 1, y + kSide - 1);
}

// The next album whose cover is not on the wall. Every album once before one comes again.
uint32_t pick(Wall &w) {
  for (int n = 0; n < 8 && w.tries < kTries; n++) {  // a few a tick: a list of albums without covers must not hold us up
    hui_row row;
    const int got = hui_list_rows(w.list, w.next, 1, &row);
    w.next = (w.next + w.step) % w.albums;
    w.tries++;
    if (got < 1 || !row.art) continue;
    bool shown = false;
    for (uint32_t a : w.art) shown |= a == row.art;
    if (!shown) return row.art;
  }
  return 0;
}

// One cover at a time. It is copied in the tick it arrives: the loader may reuse its picture after that.
void load(Wall &w) {
  const int into = w.have < kPlaces ? w.have : w.spare;
  if (w.art[into]) return;
  if (!w.albums) {
    if (!hui_list_ready(w.list)) return;
    w.albums = hui_list_count(w.list);
    if (w.albums < kPlaces) {
      w.albums = 0;
      w.tries = kTries;
      return;
    }
    w.next = (int)(dice() % (uint32_t)w.albums);
    // A step without a common factor visits every album.
    for (w.step = w.albums * 5 / 8; gcd(w.step, w.albums) != 1;) w.step++;
  }
  if (!w.asked) {
    w.asked = pick(w);
    w.asks = 0;
    if (!w.asked) return;
  }
  if (w.asks && hui_art_pending(w.asked, kSide)) return;
  const uint16_t *px = hui_art(w.asked, kSide);
  if (!px) {
    if (++w.asks >= 3) w.asked = 0;  // cannot be read
    return;
  }
  memcpy(w.px[into], px, sizeof w.px[into]);
  w.art[into] = w.asked;
  w.asked = 0;
  w.tries = 0;
  if (w.have < kPlaces) w.have++;
}

void set_width(Wall &w, int width) {
  w.width = width;
  for (int i = 0; i < width; i++) w.from[i] = (uint8_t)((2 * i + 1) * kSide / (2 * width));
}

void turn(Wall &w, float dt, bool move) {
  w.t += dt;
  if (w.turning < 0) {
    if (!move || w.t < kEveryS || !w.art[w.spare]) return;
    do w.turning = (int)(dice() % kPlaces);
    while (w.turning == w.last);
    w.t = 0;
    w.swapped = false;
  }
  const int p = w.turning;
  const float part = w.t / kTurnS;
  if (part >= 0.5f && !w.swapped) {  // it stands on its edge: now the other cover
    const uint8_t old = w.at[p];
    w.at[p] = w.spare;
    w.spare = old;
    w.swapped = true;
  }
  set_width(w, part >= 1.0f ? kSide : (int)lroundf(fabsf(cosf(part * 3.14159265f)) * (float)kSide));
  damage_place(p);
  if (part < 1.0f) return;
  w.art[w.spare] = 0;  // free for the next one
  w.last = p;
  w.turning = -1;
  w.t = 0;
}

}  // namespace

bool ui3_idle_wall_start(void) {
  ui3_idle_wall_stop();
  hui_query q;
  memset(&q, 0, sizeof q);
  q.kind = HUI_LIB_ALBUMS;
  const uint32_t list = hui_list_open(&q);
  if (!list) return false;
  g_wall = new (std::nothrow) Wall;
  if (!g_wall) {
    hui_list_close(list);
    return false;
  }
  Wall &w = *g_wall;
  memset(w.art, 0, sizeof w.art);
  for (int i = 0; i < kPlaces; i++) w.at[i] = (uint8_t)i;
  w.spare = kPlaces;
  w.list = list;
  w.have = w.albums = w.tries = w.asks = 0;
  w.asked = 0;
  w.turning = w.last = -1;
  w.t = 0;
  return true;
}

void ui3_idle_wall_stop(void) {
  if (!g_wall) return;
  hui_list_close(g_wall->list);
  delete g_wall;
  g_wall = nullptr;
}

bool ui3_idle_wall_ready(void) { return g_wall && g_wall->have == kPlaces; }

void ui3_idle_wall_tick(float dt, bool move) {
  if (!g_wall) return;
  Wall &w = *g_wall;
  if (w.tries < kTries && (move || w.have < kPlaces)) load(w);
  if (w.have == kPlaces) turn(w, dt, move);
}

void ui3_idle_wall_draw(void) {
  if (!g_wall) return;
  const Wall &w = *g_wall;
  const int y0 = imax(hb.y, 0), y1 = imin(hb.y + hb.rows, HALO_H) - 1;
  for (int y = y0; y <= y1; y++) {
    uint16_t *row = halo_row(y);
    for (int c = 0; c < kCols; c++) {
      const int x = c * kSide, a = imax(x, hb.x0), z = imin(x + kSide - 1, hb.x1);
      if (a > z) continue;
      const int p = y / kSide * kCols + c;
      const uint16_t *src = w.px[w.at[p]] + y % kSide * kSide;
      if (p != w.turning) {
        ui2_copy_px(row + a, src + a - x, z - a + 1);
        continue;
      }
      const int left = x + (kSide - w.width) / 2;
      for (int xx = a; xx <= z; xx++) row[xx] = xx >= left && xx < left + w.width ? src[w.from[xx - left]] : (uint16_t)0;
    }
  }
}
