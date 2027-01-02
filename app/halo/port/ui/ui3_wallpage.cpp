// ui3_wallpage.cpp - the grid of wallpapers and the preview (UI3-SPEC 4.4).
//
//   grid   tap      ->  preview   the picture is made in slices while the grid still shows, then it slides in
//   preview swipe   ->  the next colour is made in slices while the old one stays on the glass, then one frame changes
//   preview Set     ->  written to flash, small picture of the grid made anew, back to the grid
//   preview Cancel  ->  back to the grid; neither flash nor the picture behind Home was touched
//
// Memory, all from the heap and only while the page is open: grid 331,776 bytes, preview 345,600 bytes.
#include "ui3_wallpage.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "halo_hiby.h"
#include "halo_system.h"
#include "ui2_widgets.h"
#include "ui3_shade.h"
#include "ui3_wall.h"

namespace {

const int W = HALO_W, H = HALO_H;
const int TW = UI3_WALL_TW, TH = UI3_WALL_TH;
const int kCells = UI3_WALL_KINDS;  // cell number = kind: Graphite, Plain, Rays, Dots, Rings, From Cover
const int kCellX[2] = {24, 192};
const int kTouchX[2] = {12, 180}, kTouchW = 168;
const int kCellH = 216, kListTop = 40, kInCell = 10;  // the picture starts 10 px below the top of its touch area
const int kFrame = 3;
const int kPressedDark = 61;  // of 255, as for a pressed icon
// Work of one tick: stops after so many rows or so many microseconds, whichever comes first. One row of a small picture is
// about as much work as three of the large one. The times are a proposal, the makers were not timed on the player.
const int kSlice = UI3_WALL_SLICE, kChunk = 16;
const int kThumbSlice = 240, kThumbChunk = 6;
const uint32_t kSliceUs = 8000;

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline bool in_band(int y0, int y1) { return y1 >= hb.y && y0 < hb.y + hb.rows; }

struct Budget {
  uint64_t t0 = halo_system_monotonic_us();
  bool left() const { return halo_system_monotonic_us() - t0 < kSliceUs; }
};

// w x h pixels without gaps at x, y. Only the part in the band is copied.
void draw_pixels(const uint16_t *px, int w, int h, int x, int y) {
  const int x0 = imax(x, imax(hb.x0, 0)), x1 = imin(x + w - 1, imin(hb.x1, W - 1));
  const int y0 = imax(y, imax(hb.y, 0)), y1 = imin(y + h - 1, imin(hb.y + hb.rows - 1, H - 1));
  if (x0 > x1) return;
  for (int yy = y0; yy <= y1; yy++) ui2_copy_px(halo_row(yy) + x0, px + (yy - y) * w + (x0 - x), x1 - x0 + 1);
}

// ---------------------------------------------------------------------------
// The grid
// ---------------------------------------------------------------------------
struct Grid {
  bool open;
  uint16_t *px;  // six small pictures one after the other; null: no memory, then plain colours show
  int colour[kCells];
  int rows[kCells];  // finished rows
  HaloList list;
} g_grid;

inline uint16_t *thumb(int cell) { return g_grid.px + cell * TW * TH; }
inline int cell_y(int cell, int scroll) { return scroll + kInCell + cell / 2 * kCellH; }
inline int grid_scroll() { return (int)lroundf(g_grid.list.scroll); }

int colour_of(uint32_t nano) {
  for (int i = 0; i < UI3_WALL_COLOURS; i++)
    if (ui3_wall_colour_nano(i) == nano) return i;
  return 0;
}

// Is one of the first so many pictures missing?
bool grid_busy(int cells) {
  if (!g_grid.open || !g_grid.px) return false;
  for (int i = 0; i < cells; i++)
    if (g_grid.rows[i] < TH) return true;
  return false;
}

// One slice of the small pictures. Returns a bit for every picture that is now complete.
int grid_make() {
  int done = 0, rows = kThumbSlice;
  if (!g_grid.open || !g_grid.px) return 0;
  const Budget time;
  for (int i = 0; i < kCells; i++) {
    int &at = g_grid.rows[i];
    while (at < TH && rows > 0 && (rows == kThumbSlice || time.left())) {
      const int n = imin(imin(kThumbChunk, rows), TH - at);
      ui3_wall_thumb_rows(i, g_grid.colour[i], at, n, thumb(i) + at * TW, kCellX[i & 1], cell_y(i, kListTop));
      at += n;
      rows -= n;
      if (at >= TH) done |= 1 << i;
    }
    if (at < TH) break;
  }
  return done;
}

int grid_hit(float x, float y) {
  const int col = x >= (float)kTouchX[0] && x < (float)(kTouchX[0] + kTouchW) ? 0
                  : x >= (float)kTouchX[1] && x < (float)(kTouchX[1] + kTouchW) ? 1 : -1;
  const int in = (int)y - grid_scroll();
  if (col < 0 || y < 44.0f || in < 0 || in >= kCells / 2 * kCellH) return -1;
  return in / kCellH * 2 + col;
}

void grid_enter(Ui2App &app, Ui2Page &page) {
  (void)app;
  Grid &g = g_grid;
  free(g.px);
  g = Grid{};
  g.open = true;
  g.px = (uint16_t *)malloc((size_t)kCells * TW * TH * 2);
  g.colour[UI3_WALL_PLAIN] = colour_of(0x5BAD53);  // green
  g.colour[UI3_WALL_RAYS] = colour_of(0x008A96);   // teal
  g.colour[UI3_WALL_DOTS] = colour_of(0x4886D6);   // blue
  g.colour[UI3_WALL_RINGS] = colour_of(0xCE216C);  // pink
  int kind, colour;
  ui3_wall_get_saved(&kind, &colour);
  g.colour[kind] = colour;  // the one in use shows as it is
  const float all = (float)(kCells / 2 * kCellH);
  halo_list_init(g.list, &all, 1, (float)kListTop, (float)H);
  g.list.edge = 1.0f;
  page.pressed_row = -1;
}

void grid_leave(Ui2App &, Ui2Page &) {
  free(g_grid.px);
  g_grid = Grid{};
}

void grid_update(Ui2App &app, Ui2Page &page, float dt) {
  Grid &g = g_grid;
  const HaloFinger &f = halo_finger;
  const int done = grid_make();
  const int s = grid_scroll();
  for (int i = 0; i < kCells; i++)
    if (done >> i & 1) halo_damage(kCellX[i & 1], cell_y(i, s), kCellX[i & 1] + TW - 1, cell_y(i, s) + TH - 1);

  if (f.y0 >= 44.0f) ui2_list_catch(g.list);
  halo_list_update(g.list, dt, f.y0 >= 44.0f);
  if (grid_scroll() != s) ui2_app_dirty(app);

  const int was = page.pressed_row;
  page.pressed_row = f.down && !f.dragging && !f.owner && f.y0 >= 44.0f && ui2_press_shown() ? grid_hit(f.x0, f.y0) : -1;
  if (f.released && f.tap && !f.owner && f.y0 >= 44.0f) {
    const int cell = grid_hit(f.x0, f.y0);
    if (cell >= 0) {
      Ui2Launch l;
      l.mode = cell;
      l.arg = g.colour[cell];
      page.pressed_row = cell;  // stays dark until the preview covers it
      if (ui2_nav_push(UI2_SCR_WALL_PREVIEW, &l) != 0) page.pressed_row = -1;
    }
  }
  if (page.pressed_row != was) ui2_app_dirty(app);
}

void grid_draw(Ui2App &app, Ui2Page &page) {
  const Grid &g = g_grid;
  const int s = grid_scroll();
  int used, used_colour;
  ui3_wall_get_saved(&used, &used_colour);
  // The ground is left out where a picture will cover it, so every pixel is written once.
  static const Ui2Wall ground = {0x3C3F45, 0x1B1C1F, UI2_BAR_H, HALO_H - 1};
  Ui2Cover cover;
  ui2_cover_begin(cover);
  ui2_cover_add_rect(cover, 0, 0, W - 1, UI2_BAR_H - 1);  // the bar
  for (int i = 0; i < kCells; i++) {
    const int x = kCellX[i & 1], y = cell_y(i, s);
    if (in_band(y - kFrame, y + TH + kFrame - 1))
      ui2_cover_add_rect(cover, x - kFrame, y - kFrame, x + TW + kFrame - 1, y + TH + kFrame - 1);
  }
  ui2_wall_draw(ground, cover);
  for (int i = 0; i < kCells; i++) {
    const int x = kCellX[i & 1], y = cell_y(i, s);
    if (!in_band(y - kFrame, y + TH + kFrame - 1)) continue;
    const uint32_t frame = i == used ? 0xFFFFFF : 0x0E0F11;
    ui2_fill(x - kFrame, y - kFrame, x + TW + kFrame - 1, y - 1, frame);
    ui2_fill(x - kFrame, y + TH, x + TW + kFrame - 1, y + TH + kFrame - 1, frame);
    ui2_fill(x - kFrame, y, x - 1, y + TH - 1, frame);
    ui2_fill(x + TW, y, x + TW + kFrame - 1, y + TH - 1, frame);
    if (g.px && g.rows[i] >= TH) draw_pixels(g.px + i * TW * TH, TW, TH, x, y);
    else ui2_fill(x, y, x + TW - 1, y + TH - 1, ui3_wall_has_colours(i) ? ui3_wall_colour_rgb(g.colour[i]) : 0x26282C);
    // The only one whose picture does not say what it is.
    if (i == UI3_WALL_COVER) ui2_text_style(UI2_TS_LABEL, ui3_wall_kind_name(i), x + TW / 2, y + TH - 14, 1, TW - 8);
    if (page.pressed_row == i) ui2_fill_alpha(x, y, x + TW - 1, y + TH - 1, 0x000000, kPressedDark);
  }
  // Two rows fill the screen exactly, so a mark at the side says that there is a third one. It always shows.
  const float view = (float)(H - kListTop), all = (float)(kCells / 2 * kCellH);
  const int len = (int)(view * view / all);
  ui2_scroll_thumb_draw(kListTop + (int)lroundf((view - 6.0f - (float)len) * halo_list_progress(g.list)), len);
  (void)app;
}

bool grid_bar_tap(Ui2App &app, Ui2Page &) {
  halo_list_reset(g_grid.list);
  ui2_app_dirty(app);
  return true;
}

// ---------------------------------------------------------------------------
// The preview
// ---------------------------------------------------------------------------
enum { BTN_NONE = -1, BTN_CANCEL = 0, BTN_SET = 1 };
const int kBtnX[2] = {46, 184}, kBtnY = 404, kBtnW = 130, kBtnH = 48;
const int kBtnTouchX[2] = {36, 180}, kBtnTouchY = 398, kBtnTouchW = 144, kBtnTouchH = 60;
const int kDotY = 461, kDotStep = 16, kDotX = W / 2 - kDotStep * UI3_WALL_COLOURS / 2;
const float kSwipe = 40.0f;  // px sideways until the colour changes

struct Preview {
  bool open;
  uint16_t *px;   // the whole screen; null: no memory, then a plain colour shows
  int kind;
  int colour;     // the one being made or shown
  int rows;       // finished rows
  int pressed;    // button under the finger
  bool shown;     // and it looks pressed
  bool swiped;    // this finger has changed the colour already
  bool leaving;   // a button was pressed: back as soon as both pages are whole
} g_prev;

inline bool prev_busy() { return g_prev.open && g_prev.px && g_prev.rows < H; }

void prev_colour(Ui2App &app, int colour) {
  Preview &p = g_prev;
  if (!ui3_wall_has_colours(p.kind) || colour < 0 || colour >= UI3_WALL_COLOURS || colour == p.colour) return;
  p.colour = colour;
  p.rows = 0;
  if (!p.px) ui2_app_dirty(app);
}

void prev_enter(Ui2App &, Ui2Page &page) {
  Preview &p = g_prev;
  free(p.px);
  p = Preview{};
  p.open = true;
  p.kind = page.launch.mode >= 0 && page.launch.mode < kCells ? page.launch.mode : UI3_WALL_GRAPHITE;
  p.colour = ui3_wall_has_colours(p.kind) && page.launch.arg >= 0 && page.launch.arg < UI3_WALL_COLOURS ? page.launch.arg : 0;
  p.pressed = BTN_NONE;
  p.px = (uint16_t *)malloc((size_t)W * H * 2);
}

void prev_leave(Ui2App &, Ui2Page &) {
  free(g_prev.px);
  g_prev = Preview{};
}

int prev_button_at(float x, float y) {
  if (y < (float)kBtnTouchY || y >= (float)(kBtnTouchY + kBtnTouchH)) return BTN_NONE;
  for (int i = 0; i < 2; i++)
    if (x >= (float)kBtnTouchX[i] && x < (float)(kBtnTouchX[i] + kBtnTouchW)) return i;
  return BTN_NONE;
}

void prev_press(Ui2App &app, int button) {
  Preview &p = g_prev;
  if (button == p.pressed) return;
  if (prev_busy()) ui2_app_dirty(app);  // the ground of the button is half new, half old: it shows with the new colour
  else for (int i = 0; i < 2; i++)
    if (i == button || i == p.pressed) halo_damage(kBtnX[i], kBtnY, kBtnX[i] + kBtnW - 1, kBtnY + kBtnH - 1);
  p.pressed = button;
}

void prev_set(Ui2App &app) {
  Preview &p = g_prev;
  if (!ui3_wall_save(p.kind, p.colour)) ui2_toast_push(app, "Wallpaper could not be saved");
  ui3_wall_show(p.kind, p.colour);  // made in slices by ui3_wallpage_tick
  if (g_grid.open && g_grid.colour[p.kind] != p.colour) {
    g_grid.colour[p.kind] = p.colour;
    g_grid.rows[p.kind] = 0;
  }
}

void prev_update(Ui2App &app, Ui2Page &, float) {
  Preview &p = g_prev;
  const HaloFinger &f = halo_finger;
  if (prev_busy()) {
    const Budget time;
    for (int did = 0; did < kSlice && p.rows < H && (!did || time.left()); did += kChunk, p.rows += kChunk)
      ui3_wall_rows(p.kind, p.colour, p.rows, kChunk, p.px + p.rows * W);
    if (p.rows >= H) ui2_app_dirty(app);  // the whole picture and its dot, in one frame
  }
  if (p.shown != ui2_press_shown()) {
    p.shown = !p.shown;
    if (p.pressed != BTN_NONE) halo_damage(kBtnX[p.pressed], kBtnY, kBtnX[p.pressed] + kBtnW - 1, kBtnY + kBtnH - 1);
  }
  if (p.leaving) {
    grid_make();
    if (!prev_busy() && !grid_busy(p.kind + 1)) ui2_nav_pop();
    return;
  }

  if (f.pressed) {
    p.swiped = false;
    prev_press(app, f.owner || f.y0 < 44.0f ? BTN_NONE : prev_button_at(f.x0, f.y0));
  }
  if (p.pressed != BTN_NONE) {
    if (f.released) {
      const int b = f.owner || prev_button_at(f.x, f.y) != p.pressed ? (int)BTN_NONE : p.pressed;
      if (b == BTN_NONE) prev_press(app, BTN_NONE);  // the other two stay down until the page leaves
      if (b == BTN_SET) prev_set(app);
      p.leaving = b != BTN_NONE;
    } else if (!f.down || f.dragging) {
      prev_press(app, BTN_NONE);
    }
    return;
  }
  // Every sideways drag below the bar belongs to this page; one drag is one colour.
  if (f.down && f.dragging && f.horiz && f.y0 >= 44.0f && halo_finger_claim(&p) && !p.swiped) {
    const float dx = f.x - f.x0;
    if (fabsf(dx) >= kSwipe) {
      p.swiped = true;
      if (prev_button_at(f.x0, f.y0) == BTN_NONE) prev_colour(app, p.colour + (dx < 0 ? 1 : -1));
    }
  }
}

void prev_draw(Ui2App &, Ui2Page &) {
  const Preview &p = g_prev;
  if (p.px) draw_pixels(p.px, W, H, 0, 0);
  else ui2_fill(0, 0, W - 1, H - 1, ui3_wall_has_colours(p.kind) ? ui3_wall_colour_rgb(p.colour) : 0x26282C);
  for (int i = 0; i < 2; i++)
    ui2_button_draw(UI2_BTN_BLACK, kBtnX[i], kBtnY, kBtnW, i == BTN_CANCEL ? "Cancel" : "Set", p.pressed == i);
  if (ui3_wall_has_colours(p.kind) && in_band(kDotY, kDotY + 11))
    for (int i = 0; i < UI3_WALL_COLOURS; i++)
      ui2_pic_draw_name(i == p.colour ? "dot_on" : "dot_off", kDotX + i * kDotStep, kDotY);
}

// A sideways swipe goes back only from the bar.
bool prev_back_blocked(Ui2App &, Ui2Page &) { return halo_finger.y0 >= 44.0f; }

const Ui2ScreenOps kGridOps = {grid_enter, grid_update, grid_draw, grid_leave, nullptr, nullptr, grid_bar_tap, nullptr};
const Ui2ScreenOps kPreviewOps = {prev_enter, prev_update, prev_draw, prev_leave, nullptr, nullptr, nullptr, prev_back_blocked};

// ---------------------------------------------------------------------------
// From Cover
// ---------------------------------------------------------------------------
// Gives the song's cover to ui3_wall when somebody will look at it. Not while Home shows, its ground would change under the
// eyes; only the very first song after the start may bring its cover then. "No cover" is an answer too.
void feed_cover(const Ui2App &app) {
  static uint32_t want, want_ms;
  static bool given;
  int kind, colour;
  ui3_wall_get(&kind, &colour);
  if (kind != UI3_WALL_COVER && !g_grid.open && !(g_prev.open && g_prev.kind == UI3_WALL_COVER)) return;
  if (!app.has_track) return;  // the last one stays
  const uint32_t art = app.tr.art;
  if (art == ui3_wall_cover_art()) {
    given = true;
    return;
  }
  if (art != want) {  // skipping through songs asks for nothing
    want = art;
    want_ms = halo_ms();
    return;
  }
  const uint32_t rest = halo_finger.down ? 600u : 300u;
  if ((uint32_t)(halo_ms() - want_ms) < rest) return;
  if (app.trans_mode != UI2_TRANS_NONE || app.push_wait) return;
  if (app.depth == 0 && halo_display_is_on() && !ui3_shade_active() && given) return;
  const uint16_t *px = art ? hui_art(art, 64) : nullptr;
  if (art && !px) {  // on its way, or there is none: look again in a moment
    want_ms = halo_ms();
    return;
  }
  const bool other = ui3_wall_cover(art, px, 64);
  given = true;
  if (!other) return;
  if (g_grid.open) g_grid.rows[UI3_WALL_COVER] = 0;
  if (g_prev.open && g_prev.kind == UI3_WALL_COVER) g_prev.rows = 0;
}

}  // namespace

const Ui2ScreenOps *ui3_wallpage_ops(int screen) {
  return screen == UI2_SCR_WALLPAPER ? &kGridOps : screen == UI2_SCR_WALL_PREVIEW ? &kPreviewOps : nullptr;
}

void ui3_wallpage_tick(Ui2App &app) {
  feed_cover(app);
  if (!ui3_wall_busy()) return;
  if (!halo_display_is_on()) {  // nobody sees a long frame, and the next light must find it ready
    ui3_wall_step(H);
    return;
  }
  // A page that slides in needs all the time there is.
  if (app.trans_mode != UI2_TRANS_NONE || app.push_wait) return;
  const int rows = halo_finger.down ? kSlice / 4 : kSlice;  // something may be following the finger
  const Budget time;
  for (int did = 0; did < rows && (!did || time.left()); did += kChunk)
    if (ui3_wall_step(kChunk)) {
      if (app.depth == 0) app.dirty = true;
      return;
    }
}

bool ui3_wallpage_pending(const Ui2Page &page) {  // the last two small pictures are below the edge of the screen
  return (page.screen == UI2_SCR_WALLPAPER && grid_busy(4)) || (page.screen == UI2_SCR_WALL_PREVIEW && prev_busy());
}

void ui3_wallpage_finish(void) {
  Preview &p = g_prev;
  if (!prev_busy()) return;
  ui3_wall_rows(p.kind, p.colour, p.rows, H - p.rows, p.px + p.rows * W);
  p.rows = H;
}

bool ui3_wallpage_hold(const Ui2App &app) {
  return prev_busy() && app.trans_mode == UI2_TRANS_NONE && !app.push_wait && !ui2_overlay_modal(app) &&
         app.pages[app.depth].screen == UI2_SCR_WALL_PREVIEW;
}

void ui3_wallpage_value(char *out, size_t n) {
  int kind, colour;
  ui3_wall_get_saved(&kind, &colour);
  if (ui3_wall_has_colours(kind)) snprintf(out, n, "%s, %s", ui3_wall_kind_name(kind), ui3_wall_colour_name(colour));
  else snprintf(out, n, "%s", ui3_wall_kind_name(kind));
}

int ui3_wallpage_test_state(Ui2App &app, const char *name) {
  (void)app;
  if (strcmp(name, "wallpaper") == 0 || strcmp(name, "wallpaper_end") == 0) {
    if (ui2_nav_push(UI2_SCR_WALLPAPER, nullptr, false) != 0) return -1;
    while (grid_busy(kCells)) grid_make();
    if (name[9]) g_grid.list.scroll = g_grid.list.last = halo_list_min(g_grid.list);
    return 0;
  }
  // wall_preview_<kind 0..5>_<colour 0..11>
  int kind, colour;
  if (sscanf(name, "wall_preview_%d_%d", &kind, &colour) != 2) return -1;
  Ui2Launch l;
  l.mode = kind;
  l.arg = colour;
  if (ui2_nav_push(UI2_SCR_WALLPAPER, nullptr, false) != 0) return -1;
  return ui2_nav_push(UI2_SCR_WALL_PREVIEW, &l, false);
}
