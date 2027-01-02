// ui3_wall.h - wallpapers drawn by our own code (UI3-SPEC 4.4, 6.3).
//
// Six patterns in twelve colours. One finished picture of 360 x 480 is kept and then only copied, so a wallpaper costs the
// same to draw as the packed Graphite picture. Graphite itself is that packed picture and needs no memory.
//
//   at start            ui3_wall_load();                     reads halo.prefs, starts making the picture
//   every tick          if (ui3_wall_busy() && ui3_wall_step(UI3_WALL_SLICE)) halo_damage_all();
//   in draw()           ui2_pic_draw_under(*ui3_wall_pic(), 0, 0, top, n);
//   preview, swipe      ui3_wall_show(kind, colour);          then the tick above; the old page stays on the glass meanwhile
//   preview, Set        ui3_wall_save(kind, colour);          only this writes to flash
//   preview, Cancel     ui3_wall_get_saved(&kind, &colour); ui3_wall_show(kind, colour);
//   album changed       ui3_wall_cover(art, pixels, size);    before show() or any time later
//   grid of thumbnails  ui3_wall_thumb_rows(...) into the caller's own 144 x 192 pictures
//
// Everything here is for update and event code, on the UI thread. Only ui3_wall_pic() may be called from draw().
// Pixels: RGB565 in display order, row after row, the same as Ui2Pic::px.
// White text on any pixel of any picture, Graphite aside, has a contrast of 4.5 to 1 or more.
#pragma once

#include <stdint.h>

#include "ui2_draw.h"

enum {  // stored in halo.prefs: never renumber
  UI3_WALL_GRAPHITE = 0,  // the packed picture wall_graphite; has no colours
  UI3_WALL_PLAIN = 1,
  UI3_WALL_RAYS = 2,
  UI3_WALL_DOTS = 3,
  UI3_WALL_RINGS = 4,
  UI3_WALL_COVER = 5,     // the song's cover, blurred and darkened; has no colours
  UI3_WALL_KINDS = 6
};

#define UI3_WALL_COLOURS 12
#define UI3_WALL_W 360
#define UI3_WALL_H 480
#define UI3_WALL_TW 144
#define UI3_WALL_TH 192
#define UI3_WALL_SLICE 96  // rows a tick; a proposal, not timed on the player. 480 makes the whole picture at once

const char *ui3_wall_kind_name(int kind);      // "Graphite", "Plain", "Rays", "Dots", "Rings", "From Cover"
const char *ui3_wall_colour_name(int colour);  // "Charcoal", "Stone", ...
uint32_t ui3_wall_colour_rgb(int colour);      // 0xRRGGBB, the darkened value that is used behind white words
uint32_t ui3_wall_colour_nano(int colour);     // 0xRRGGBB, the lighter nano value, for a white ground only
bool ui3_wall_has_colours(int kind);           // false for Graphite and From Cover: no dots, no colour swipe

// ---- makers without a memory: same arguments, same pixels, in slices of any size ----
// Rows y0 .. y0 + rows - 1 of the 360 x 480 picture into dst, which points at the pixel of row y0.
void ui3_wall_rows(int kind, int colour, int y0, int rows, uint16_t *dst);
// The same for the 144 x 192 thumbnail. screen_x, screen_y: where its top left corner will stand on the screen, so that the
// pattern that hides the colour steps fits the screen.
void ui3_wall_thumb_rows(int kind, int colour, int y0, int rows, uint16_t *dst, int screen_x, int screen_y);

// ---- the one picture in use (345,600 bytes and 7,684 bytes of row tables from the heap, none for Graphite) ----
void ui3_wall_show(int kind, int colour);  // start making it; nothing happens if it is already the one in use
bool ui3_wall_step(int rows);              // make up to so many rows; true once, in the call that finishes it
bool ui3_wall_busy(void);                  // rows are still missing
void ui3_wall_get(int *kind, int *colour);  // what is in use or being made
// Opaque, one run a row, never null unless the packed art is missing. While rows are still missing, or without memory, this is
// Graphite: so finish the picture before asking for a redraw.
const Ui2Pic *ui3_wall_pic(void);
void ui3_wall_free(void);  // back to Graphite, memory given back

// ---- From Cover ----
// Square cover of size x size pixels, 64 or larger. Keeps only a small blurred copy (4,608 bytes). art 0 or px null: no
// cover, a dark grey is used. True when the colours changed; if From Cover is in use its picture is then made anew, step by step.
bool ui3_wall_cover(uint32_t art, const uint16_t *px, int size);
uint32_t ui3_wall_cover_art(void);

// ---- the choice: halo.prefs, display/wallpaper = kind * 16 + colour ----
void ui3_wall_load(void);                          // read the choice and show() it; an unknown value reads as Graphite
bool ui3_wall_save(int kind, int colour);          // writes flash, so only when the owner presses Set
void ui3_wall_get_saved(int *kind, int *colour);   // from memory, no file access
