// ui3_wall.cpp - wallpapers drawn by our own code (UI3-SPEC 6.3). See ui3_wall.h for the calls.
//
// How the colour steps are kept out of sight: the panel has 32, 64 and 32 steps of red, green and blue.
//   - Flat parts use a colour the panel can show exactly, so they are one solid colour without any grain.
//   - Everything between two colours (soft edges, the blurred cover) is kept in 1/256 of a panel step and rounded with the
//     fixed 4 x 4 pattern of ui2_draw.cpp, which belongs to the screen position.
// A row depends only on its own number, so slices of any size give the same picture.
#include "ui3_wall.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "halo_system.h"
#include "ui2_art2.h"

namespace {

const int W = UI3_WALL_W, H = UI3_WALL_H;
const char *const kPref = "display/wallpaper";

// Same table as ui2_draw.cpp.
const uint8_t BAYER4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

struct Colour { const char *name; uint32_t nano, drawn; };
// Sage differs from the table in the document (74776D): on this panel that is the same colour as Stone. It is the nano value
// times 0.70, which keeps the two apart as they are on the nano.
const Colour kColours[UI3_WALL_COLOURS] = {
    {"Charcoal", 0x3B3B3B, 0x3B3B3B}, {"Stone", 0xABABA1, 0x76766F}, {"Teal", 0x008A96, 0x00838E},
    {"Green", 0x5BAD53, 0x45833F},    {"Olive", 0xBFBF00, 0x7A7A00}, {"Coral", 0xF76A52, 0xC35441},
    {"Mauve", 0xBF6D93, 0xA86081},    {"Red", 0xC70007, 0xC70007},   {"Sage", 0x898C80, 0x60625A},
    {"Sand", 0xDAC5A6, 0x817462},     {"Pink", 0xCE216C, 0xCE216C},  {"Blue", 0x4886D6, 0x4077BE},
};
const char *const kKinds[UI3_WALL_KINDS] = {"Graphite", "Plain", "Rays", "Dots", "Rings", "From Cover"};

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline int colour_ok(int c) { return c >= 0 && c < UI3_WALL_COLOURS ? c : 0; }

// A colour in 1/256 of a panel step: red and blue 0..31 * 256, green 0..63 * 256.
struct Tone { int v[3]; };
const int kTop[3] = {31, 63, 31};

inline uint16_t pack(int r, int g, int b) { return (uint16_t)(r << 11 | g << 5 | b); }
// Rounds with the screen pattern; a whole step stays exactly that step.
inline uint16_t put(int r, int g, int b, int bayer) {
  const int t = bayer * 16 + 8;
  return pack((r + t) >> 8, (g + t) >> 8, (b + t) >> 8);
}

// ---- contrast ----
const float kMaxLum = 0.183f;  // white on it is 4.5 to 1: 1.05 / 4.5 - 0.05
float lin_level(float level, int top) {
  const float v = level / (float)top;
  return v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
}
float lum(float r, float g, float b) {
  return 0.2126f * lin_level(r, 31) + 0.7152f * lin_level(g, 63) + 0.0722f * lin_level(b, 31);
}

// The panel colour nearest to rgb * part that is still dark enough for white words.
Tone panel_colour(uint32_t rgb, float part) {
  float want[3];
  for (int i = 0; i < 3; i++) want[i] = (float)(rgb >> (16 - 8 * i) & 255) * part;
  Tone best = {{0, 0, 0}};
  float best_d = 1e9f;
  int lo[3];
  for (int i = 0; i < 3; i++) lo[i] = iclamp((int)(want[i] * (float)kTop[i] / 255.0f) - 1, 0, kTop[i]);
  for (int n = 0; n < 48; n++) {  // red 3 steps, green 4, blue 4
    const int s[3] = {lo[0] + n % 3, lo[1] + n / 3 % 4, lo[2] + n / 12};
    if (s[0] > 31 || s[1] > 63 || s[2] > 31 || lum((float)s[0], (float)s[1], (float)s[2]) >= kMaxLum) continue;
    float e[3];
    for (int i = 0; i < 3; i++) e[i] = (float)s[i] * 255.0f / (float)kTop[i] - want[i];
    // a wrong tint is seen sooner than a wrong brightness
    const float rg = e[0] - e[1], gb = e[1] - e[2];
    const float d = 2 * e[0] * e[0] + 4 * e[1] * e[1] + e[2] * e[2] + 2 * rg * rg + 2 * gb * gb;
    if (d < best_d) {
      best_d = d;
      for (int i = 0; i < 3; i++) best.v[i] = s[i] << 8;
    }
  }
  return best;
}

// The true colour between panel steps, for small parts where grain is not seen: made darker until its highest step is fine.
Tone true_colour(uint32_t rgb) {
  Tone t;
  for (int part = 256;; part--) {
    float up[3];
    for (int i = 0; i < 3; i++) {
      t.v[i] = (int)(rgb >> (16 - 8 * i) & 255) * kTop[i] * part / 255;
      up[i] = (float)((t.v[i] + 255) >> 8);
    }
    if (part == 1 || lum(up[0], up[1], up[2]) < kMaxLum) return t;
  }
}

// ---- patterns of two tones: one row of "how light", 0 = dark tone, 32 = light tone ----
const int kFull = 32;
const float kRayHalf = 1.45f * 3.14159265f / 180.0f;  // one ray; light and dark together are 2.9 degrees
const int kEdges = 50;
float g_tan[kEdges], g_cos[kEdges];  // the edges between rays, counted from the middle one outwards
uint8_t g_dot[8][8];                 // a quarter of a dot
bool g_tables;

inline int cover32(float d) {  // d: distance inside an edge in pixels
  return d <= -0.5f ? 0 : d >= 0.5f ? kFull : (int)((d + 0.5f) * (float)kFull + 0.5f);
}

void tables() {
  if (g_tables) return;
  for (int k = 0; k < kEdges; k++) {
    const float a = ((float)k + 0.5f) * kRayHalf;
    g_tan[k] = tanf(a);
    g_cos[k] = cosf(a);
  }
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) g_dot[y][x] = (uint8_t)cover32(4.0f - hypotf((float)x + 0.5f, (float)y + 0.5f));
  g_tables = true;
}

void mirror(uint8_t *m) {
  for (int x = 0; x < W / 2; x++) m[x] = m[W - 1 - x];
}

void rays_row(int y, uint8_t *m) {  // all rays meet at 180, 556
  const float h = 556.0f - ((float)y + 0.5f);
  int k = 0;
  for (int i = 0; i < W / 2; i++) {
    const float at = (float)i + 0.5f;
    while (k + 1 < kEdges && at > 0.5f * h * (g_tan[k] + g_tan[k + 1])) k++;
    const int out = cover32((at - h * g_tan[k]) * g_cos[k]);
    m[W / 2 + i] = (uint8_t)(k & 1 ? out : kFull - out);  // the ray in the middle is light
  }
  mirror(m);
}

void dots_row(int y, uint8_t *m) {  // 8 px dots, 16 apart, every second row moved by 8
  const int line = y >> 4, dy = (y & 15) < 8 ? 7 - (y & 15) : (y & 15) - 8;
  const int first = line & 1 ? 12 : 4;  // both kinds of row are the same from the left and from the right
  memset(m, 0, (size_t)W);
  for (int cx = first; cx < W; cx += 16) {
    // a soft patch of brighter dots near the upper left, as on the nano
    const float ax = (float)(cx - 118) / 150.0f, ay = (float)(line * 16 + 8 - 112) / 150.0f;
    const float q = 1.0f - ax * ax - ay * ay;
    const int peak = 23 + (q > 0 ? (int)(9.0f * q * q * (3.0f - 2.0f * q) + 0.5f) : 0);
    for (int i = 0; i < 8; i++) {
      const int v = g_dot[dy][i] * peak / kFull;
      if (cx + i < W) m[cx + i] = (uint8_t)v;
      if (cx - 1 - i >= 0) m[cx - 1 - i] = (uint8_t)v;
    }
  }
}

inline int ring(float r) {  // 8 px light, 8 px dark
  const float p = r - 16.0f * floorf(r / 16.0f);
  return cover32(4.0f - fabsf(p - 8.0f));
}
void rings_row(int y, uint8_t *m) {
  const float yy = (float)y + 0.5f;
  const float below = ((float)H - yy) * ((float)H - yy);
  for (int x = 0; x < W; x++) {  // round the lower left corner in front, round the upper right corner behind it
    const float xx = (float)x + 0.5f, far = (float)W - xx;
    const float front = sqrtf(xx * xx + below);
    const int in = cover32(324.0f - front);
    int v = in ? ring(front) * in : 0;
    if (in < kFull) v += ring(sqrtf(far * far + yy * yy)) * (kFull - in);
    m[x] = (uint8_t)(v / kFull);
  }
}

void pattern_row(int kind, int y, uint8_t *m) {
  switch (kind) {
    case UI3_WALL_RAYS: rays_row(y, m); break;
    case UI3_WALL_DOTS: dots_row(y, m); break;
    case UI3_WALL_RINGS: rings_row(y, m); break;
    default: memset(m, kFull, (size_t)W); break;  // Plain
  }
}

void pattern_tones(int kind, int colour, Tone *dark, Tone *light) {
  const uint32_t c = kColours[colour].drawn;
  *light = kind == UI3_WALL_DOTS ? true_colour(c) : panel_colour(c, 1.0f);
  *dark = panel_colour(c, kind == UI3_WALL_DOTS ? 0.84f : kind == UI3_WALL_RINGS ? 0.88f : 0.85f);
}

// ---- From Cover: a small blurred copy, drawn large with soft curves (quadratic B-spline), so no cell shows ----
const int FW = 24, FH = 32;  // one cell is 15 px of the screen, 6 px of a thumbnail
uint16_t g_field[FH][FW][3];  // 1/256 of a panel step
bool g_field_ok;
uint32_t g_field_art;

void field_finish() {  // darker towards the bottom, then as dark as white words need
  for (int y = 0; y < FH; y++) {
    const int part = 256 - 72 * y / (FH - 1);
    for (int x = 0; x < FW; x++)
      for (int i = 0; i < 3; i++) g_field[y][x][i] = (uint16_t)(g_field[y][x][i] * part >> 8);
  }
  // Between cells the curve never leaves the range of the cells and rounding adds less than one step. So it is enough to test
  // every cell with one step added.
  float lo = 0, hi = 1;
  for (int n = 0; n < 12; n++) {
    const float s = n ? 0.5f * (lo + hi) : 1.0f;
    float top = 0;
    for (int y = 0; y < FH; y++)
      for (int x = 0; x < FW; x++) {
        const uint16_t *p = g_field[y][x];
        const float l = lum((float)p[0] * s / 256 + 1, (float)p[1] * s / 256 + 1, (float)p[2] * s / 256 + 1);
        if (l > top) top = l;
      }
    if (top < kMaxLum) lo = s; else hi = s;
    if (lo >= 1) break;
  }
  const int s = (int)(lo * 4096.0f);
  for (int y = 0; y < FH; y++)
    for (int x = 0; x < FW; x++)
      for (int i = 0; i < 3; i++) g_field[y][x][i] = (uint16_t)((uint32_t)g_field[y][x][i] * (uint32_t)s >> 12);
}

void field_none() {  // no cover: dark grey
  for (int y = 0; y < FH; y++)
    for (int x = 0; x < FW; x++) {
      g_field[y][x][0] = (uint16_t)(0x4A * 31 * 256 / 255);
      g_field[y][x][1] = (uint16_t)(0x4D * 63 * 256 / 255);
      g_field[y][x][2] = (uint16_t)(0x54 * 31 * 256 / 255);
    }
  field_finish();
  g_field_art = 0;
  g_field_ok = true;
}

inline int blur5(int a, int b, int c, int d, int e) { return (a + e + 4 * (b + d) + 6 * c + 8) >> 4; }

void field_from(const uint16_t *px, int size) {
  for (int y = 0; y < FH; y++) {
    const int y0 = y * size / FH, y1 = (y + 1) * size / FH;
    for (int x = 0; x < FW; x++) {
      const int x0 = x * size / FW, x1 = (x + 1) * size / FW;
      uint32_t s[3] = {0, 0, 0}, n = 0;
      for (int yy = y0; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++) {  // strong colours count up to nine times: a plain mean of a cover is mud
          const uint16_t c = px[yy * size + xx];
          const int r = c >> 11, g = c >> 5 & 63, b = c & 31, hi = imax(2 * r, imax(g, 2 * b)), lo = imin(2 * r, imin(g, 2 * b));
          const uint32_t w = (uint32_t)(1 + 8 * (hi - lo) / 63);
          s[0] += w * (uint32_t)r;
          s[1] += w * (uint32_t)g;
          s[2] += w * (uint32_t)b;
          n += w;
        }
      for (int i = 0; i < 3; i++) g_field[y][x][i] = (uint16_t)((s[i] * 256 + n / 2) / n);
    }
  }
  // six times one cell: a blur of about 37 px to either side on the screen
  for (int pass = 0; pass < 6; pass++) {
    int line[FH];
    for (int i = 0; i < 3; i++) {
      for (int y = 0; y < FH; y++) {
        for (int x = 0; x < FW; x++) line[x] = g_field[y][x][i];
        for (int x = 0; x < FW; x++)
          g_field[y][x][i] = (uint16_t)blur5(line[iclamp(x - 2, 0, FW - 1)], line[iclamp(x - 1, 0, FW - 1)], line[x],
                                             line[iclamp(x + 1, 0, FW - 1)], line[iclamp(x + 2, 0, FW - 1)]);
      }
      for (int x = 0; x < FW; x++) {
        for (int y = 0; y < FH; y++) line[y] = g_field[y][x][i];
        for (int y = 0; y < FH; y++)
          g_field[y][x][i] = (uint16_t)blur5(line[iclamp(y - 2, 0, FH - 1)], line[iclamp(y - 1, 0, FH - 1)], line[y],
                                             line[iclamp(y + 1, 0, FH - 1)], line[iclamp(y + 2, 0, FH - 1)]);
      }
    }
  }
  for (int y = 0; y < FH; y++)
    for (int x = 0; x < FW; x++) {  // blurring greys the colours: a little stronger again, and never quite black
      uint16_t *p = g_field[y][x];
      const int r = p[0] * 2, g = p[1], b = p[2] * 2, grey = (r + 2 * g + b) / 4;
      const int lift = (63 * 256 - grey) / 14;
      // pale colours up to twice as strong; those that are strong already only a little, or their hue would tip over
      const int far = imax(imax(r, imax(g, b)) - grey, grey - imin(r, imin(g, b)));
      const int k = far > 0 ? iclamp((grey + lift) * 256 / far, 320, 512) : 256;
      p[0] = (uint16_t)iclamp((grey + (r - grey) * k / 256 + lift) / 2, 0, 31 * 256);
      p[1] = (uint16_t)iclamp(grey + (g - grey) * k / 256 + lift, 0, 63 * 256);
      p[2] = (uint16_t)iclamp((grey + (b - grey) * k / 256 + lift) / 2, 0, 31 * 256);
    }
}

// cell: pixels a cell, 15 or 6. w pixels starting at column 0; bx: screen column of pixel 0.
void cover_row(int y, int cell, int w, uint16_t *dst, int bx, int by) {
  if (!g_field_ok) field_none();
  int part[15][3];  // how much of the cell before, this cell and the next one; together 4096
  const int d = 2 * cell, full = 2 * d * d;
  for (int j = 0; j < cell; j++) {
    const int k = 2 * j + 1;
    part[j][0] = (d - k) * (d - k) * 4096 / full;
    part[j][2] = k * k * 4096 / full;
    part[j][1] = 4096 - part[j][0] - part[j][2];
  }
  int line[FW][3];  // 8 times as fine as the field
  {
    const int c = y / cell, a = part[y % cell][0], m = part[y % cell][1], e = part[y % cell][2];
    const uint16_t(*p)[3] = g_field[iclamp(c - 1, 0, FH - 1)], (*q)[3] = g_field[c], (*r)[3] = g_field[iclamp(c + 1, 0, FH - 1)];
    for (int x = 0; x < FW; x++)
      for (int i = 0; i < 3; i++) line[x][i] = (p[x][i] * a + q[x][i] * m + r[x][i] * e) >> 9;
  }
  const uint8_t *t = BAYER4[(by + y) & 3];
  int x = 0;
  for (int c = 0; c < FW && x < w; c++) {
    const int *p = line[c ? c - 1 : 0], *q = line[c], *r = line[c + 1 < FW ? c + 1 : c];
    for (int j = 0; j < cell; j++, x++) {
      const int a = part[j][0], m = part[j][1], e = part[j][2];
      dst[x] = put((p[0] * a + q[0] * m + r[0] * e) >> 15, (p[1] * a + q[1] * m + r[1] * e) >> 15,
                   (p[2] * a + q[2] * m + r[2] * e) >> 15, t[(bx + x) & 3]);
    }
  }
}

// ---- Graphite ----
const Ui2Pic *graphite() {
  static const Ui2Pic *pic;
  if (!pic) pic = ui2_pic("wall_graphite");
  return pic;
}
const uint16_t *graphite_row(int y) {  // null: not there, or not one solid run a row
  const Ui2Pic *p = graphite();
  if (!p || p->w != W || p->h != H || p->row_off[H] != (uint32_t)H || p->runs[y].len != W) return nullptr;
  return p->px + p->runs[y].px;
}

// ---- the picture in use ----
uint16_t *g_px;  // 360 x 480 pixels, then the tables of g_pic, in one piece
Ui2Pic g_pic;
int g_kind, g_colour, g_row = H;
bool g_busy;  // step() has not said true yet
int g_saved_kind, g_saved_colour;

bool take_memory() {
  if (g_px) return true;
  const size_t px = (size_t)W * H * 2, off = (H + 1) * sizeof(uint32_t);
  g_px = (uint16_t *)malloc(px + off + H * sizeof(Ui2Run));
  if (!g_px) return false;
  uint32_t *ro = (uint32_t *)(void *)((char *)g_px + px);
  Ui2Run *runs = (Ui2Run *)(void *)((char *)ro + off);
  for (int y = 0; y <= H; y++) ro[y] = (uint32_t)y;
  for (int y = 0; y < H; y++) runs[y] = Ui2Run{0, (uint16_t)W, (uint32_t)(y * W), UI2_A_OPAQUE};
  g_pic = Ui2Pic{(int16_t)W, (int16_t)H, ro, runs, g_px, nullptr, 1};
  return true;
}

void start(int kind, int colour) {
  g_kind = kind;
  g_colour = colour;
  g_busy = true;
  g_row = H;
  if (kind == UI3_WALL_GRAPHITE) {
    free(g_px);
    g_px = nullptr;
  } else if (take_memory()) {
    g_row = 0;
  }
}

void clean(int *kind, int *colour) {
  if (*kind < 0 || *kind >= UI3_WALL_KINDS || *colour < 0 || *colour >= UI3_WALL_COLOURS) *kind = *colour = 0;
  if (!ui3_wall_has_colours(*kind)) *colour = 0;
}

}  // namespace

const char *ui3_wall_kind_name(int kind) { return kind >= 0 && kind < UI3_WALL_KINDS ? kKinds[kind] : ""; }
const char *ui3_wall_colour_name(int colour) { return kColours[colour_ok(colour)].name; }
uint32_t ui3_wall_colour_rgb(int colour) { return kColours[colour_ok(colour)].drawn; }
uint32_t ui3_wall_colour_nano(int colour) { return kColours[colour_ok(colour)].nano; }
bool ui3_wall_has_colours(int kind) { return kind >= UI3_WALL_PLAIN && kind <= UI3_WALL_RINGS; }

void ui3_wall_rows(int kind, int colour, int y0, int rows, uint16_t *dst) {
  clean(&kind, &colour);
  if (!dst || y0 < 0 || y0 >= H) return;
  if (rows > H - y0) rows = H - y0;
  if (kind == UI3_WALL_COVER) {
    for (int y = y0; y < y0 + rows; y++, dst += W) cover_row(y, 15, W, dst, 0, 0);
    return;
  }
  if (kind == UI3_WALL_GRAPHITE) {
    for (int y = y0; y < y0 + rows; y++, dst += W) {
      const uint16_t *s = graphite_row(y);
      if (s) memcpy(dst, s, (size_t)W * 2);
      else memset(dst, 0, (size_t)W * 2);
    }
    return;
  }
  tables();
  Tone dark, light;
  pattern_tones(kind, colour, &dark, &light);
  uint16_t mix[4][4][kFull + 1];  // [row & 3][column & 3][how light]
  for (int n = 0; n <= kFull; n++) {
    int c[3];
    for (int i = 0; i < 3; i++) c[i] = dark.v[i] + (light.v[i] - dark.v[i]) * n / kFull;
    for (int b = 0; b < 16; b++) mix[b >> 2][b & 3][n] = put(c[0], c[1], c[2], BAYER4[b >> 2][b & 3]);
  }
  for (int y = y0; y < y0 + rows; y++) {
    uint8_t m[W];
    pattern_row(kind, y, m);
    const uint16_t(*t)[kFull + 1] = mix[y & 3];
    for (int x = 0; x < W; x += 4, dst += 4) {
      dst[0] = t[0][m[x]];
      dst[1] = t[1][m[x + 1]];
      dst[2] = t[2][m[x + 2]];
      dst[3] = t[3][m[x + 3]];
    }
  }
}

void ui3_wall_thumb_rows(int kind, int colour, int y0, int rows, uint16_t *dst, int screen_x, int screen_y) {
  clean(&kind, &colour);
  const int TW = UI3_WALL_TW, TH = UI3_WALL_TH;
  if (!dst || y0 < 0 || y0 >= TH) return;
  if (rows > TH - y0) rows = TH - y0;
  if (kind == UI3_WALL_COVER) {
    for (int y = y0; y < y0 + rows; y++, dst += TW) cover_row(y, 6, TW, dst, screen_x, screen_y);
    return;
  }
  tables();
  Tone dark = {{0, 0, 0}}, light = dark;
  if (kind != UI3_WALL_GRAPHITE) pattern_tones(kind, colour, &dark, &light);
  // One small pixel is 2.5 x 2.5 large ones: three of them count 2, 2, 1 or 1, 2, 2; together 25.
  static const int part[2][3] = {{2, 2, 1}, {1, 2, 2}};
  for (int y = y0; y < y0 + rows; y++, dst += TW) {
    int sum[UI3_WALL_TW][3];
    memset(sum, 0, sizeof sum);
    for (int j = 0; j < 3; j++) {
      const int yy = y * 5 / 2 + j, wy = part[y & 1][j];
      uint8_t m[W];
      const uint16_t *g = nullptr;
      if (kind == UI3_WALL_GRAPHITE) {
        g = graphite_row(yy);
        if (!g) continue;
      } else {
        pattern_row(kind, yy, m);
      }
      for (int x = 0; x < TW; x++)
        for (int i = 0; i < 3; i++) {
          const int xx = x * 5 / 2 + i, w = wy * part[x & 1][i];
          if (g) {
            sum[x][0] += (g[xx] >> 11) * w;
            sum[x][1] += (g[xx] >> 5 & 63) * w;
            sum[x][2] += (g[xx] & 31) * w;
          } else {
            sum[x][0] += m[xx] * w;
          }
        }
    }
    const uint8_t *t = BAYER4[(screen_y + y) & 3];
    for (int x = 0; x < TW; x++) {
      int c[3];
      for (int i = 0; i < 3; i++)
        c[i] = kind == UI3_WALL_GRAPHITE ? sum[x][i] * 256 / 25
                                         : dark.v[i] + (light.v[i] - dark.v[i]) * sum[x][0] / (25 * kFull);
      dst[x] = put(c[0], c[1], c[2], t[(screen_x + x) & 3]);
    }
  }
}

void ui3_wall_show(int kind, int colour) {
  clean(&kind, &colour);
  if (kind != g_kind || colour != g_colour) start(kind, colour);
}

bool ui3_wall_step(int rows) {
  if (!g_busy) return false;
  if (g_row < H && g_px) {
    if (rows < 1) rows = 1;
    if (rows > H - g_row) rows = H - g_row;
    ui3_wall_rows(g_kind, g_colour, g_row, rows, g_px + g_row * W);
    g_row += rows;
    if (g_row < H) return false;
  }
  g_busy = false;
  return true;
}

bool ui3_wall_busy(void) { return g_busy; }

void ui3_wall_get(int *kind, int *colour) {
  if (kind) *kind = g_kind;
  if (colour) *colour = g_colour;
}

const Ui2Pic *ui3_wall_pic(void) { return g_px && g_row >= H ? &g_pic : graphite(); }

void ui3_wall_free(void) { ui3_wall_show(UI3_WALL_GRAPHITE, 0); }

bool ui3_wall_cover(uint32_t art, const uint16_t *px, int size) {
  if (!art || !px || size < 64) art = 0;
  if (g_field_ok && art == g_field_art) return false;
  if (art) {
    field_from(px, size);
    field_finish();
    g_field_art = art;
    g_field_ok = true;
  } else {
    field_none();
  }
  if (g_kind == UI3_WALL_COVER) start(g_kind, g_colour);
  return true;
}

uint32_t ui3_wall_cover_art(void) { return g_field_art; }

void ui3_wall_load(void) {
  int32_t v = 0;
  if (!halo_prefs_get_i32(kPref, &v) || v < 0) v = 0;
  g_saved_kind = (int)(v >> 4);
  g_saved_colour = (int)(v & 15);
  clean(&g_saved_kind, &g_saved_colour);
  ui3_wall_show(g_saved_kind, g_saved_colour);
}

bool ui3_wall_save(int kind, int colour) {
  clean(&kind, &colour);
  g_saved_kind = kind;
  g_saved_colour = colour;
  return halo_prefs_put_i32(kPref, (int32_t)(kind * 16 + colour));
}

void ui3_wall_get_saved(int *kind, int *colour) {
  if (kind) *kind = g_saved_kind;
  if (colour) *colour = g_saved_colour;
}
