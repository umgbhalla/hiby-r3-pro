// ui2_soft.h — shared blurred cover field (45 x 60 RGB) for Now Playing and the
// lock page (UI3-SPEC 2.2, 9 item 13, 7.1).
//
// One field per art number. Built once per art in update/event, never in draw.
// The field is 45*60*3 = 8,100 bytes plus 8,100 bytes scratch (16,200 total).
// ui2_soft_field(art) never returns another art's field and never calls
// hui_art while a request is pending; call it from update/event paths only.
#pragma once

#include <stdint.h>

#define UI2_SOFT_W 45
#define UI2_SOFT_H 60

// Returns the 45 x 60 x 3 RGB field when the current field is for `art`.
// Otherwise requests the 240 px cover via hui_art(art, 240) once and returns
// nullptr until that art's cover is ready (on HUI_EV_ART the next call builds
// it). Never returns a field belonging to a different art. art == 0 returns
// nullptr.
const uint8_t *ui2_soft_field(uint32_t art);

// Build the field from a full square cover (240 or 312 px) the caller already
// owns. Used by Now Playing when its 312 px cover is decoded, so no extra
// hui_art call is made from draw. Returns false on bad input.
bool ui2_soft_build(uint32_t art, const uint16_t *cover, int px);

// Art number of the currently stored field (0 when none / cleared).
uint32_t ui2_soft_art(void);

// Forget the stored field and any pending/failed request.
void ui2_soft_clear(void);

// Raw stored field pointer regardless of its art (for Now Playing's default
// record, built with art 0). nullptr when no field is stored. Lock and other
// pages must use the art-checked ui2_soft_field(art).
const uint8_t *ui2_soft_current_field(void);

// Bilinear expansion of a 45 x 60 field to one 360 px screen row `screen_y`
// (cell centres 8 px apart, 360 x 480 offsets as before). r, g, b must each
// hold 360 ints. A null field writes zeros.
void ui2_soft_row(const uint8_t *field, int screen_y, int *r, int *g, int *b);
