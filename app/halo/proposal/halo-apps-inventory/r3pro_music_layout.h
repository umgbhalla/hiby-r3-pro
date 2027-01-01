// PROPOSAL, UNBUILT — 360x480 layout constants for the Halo music player on HiBy R3 Pro.
// Not compiled; nothing in ~/hub/PopkaStudio was modified. Copy into a HiBy branch of
// player.h/player_rect.h/volume.h (or move to a dedicated board layout header) after review.
//
// Geometry source: existing rectangular defaults in PopkaStudio firmware/PopkaWatch:
//   player.h:38-57        (font/title-width macro choices)
//   player_rect.h:60-82   (1024x600 default: cover 48/s420, text x510, line w466, big x748)
//   volume.h:175-225      (rectangle volume: BTN_DX 240, BTN_W 200, BAR_W 480)
// The values below fit 360x480; they are proposed, not yet visually verified.
#pragma once

// --- player.h macros (proposed #elif defined(HALO_R3PRO) branch, before default #else) ---
#define R3P_PL_TITLE_W 180.0f
#define R3P_PL_F_TITLE gl_r_title      // compact 25px; avoids 39px gl_r_t56 overflowing 180px
#define R3P_PL_F_ARTIST gl_r_t28       // compact 20px

// --- player_rect.h constants (proposed #elif defined(HALO_R3PRO) branch) ---
#define R3P_COVER_X 16.0f
#define R3P_COVER_Y 56.0f
#define R3P_COVER_S 132.0f
#define R3P_COVER_R 18.0f
#define R3P_NOTE_D 56
#define R3P_TEXT_X 164.0f
#define R3P_TEXT_MID 0
#define R3P_TITLE_Y 82.0f
#define R3P_ARTIST_Y 110.0f
#define R3P_LINE_X 20.0f
#define R3P_LINE_W 320.0f
#define R3P_LINE_Y 214.0f
#define R3P_TIME_Y 238.0f
#define R3P_BTN_Y 322.0f
#define R3P_PREV_X 58.0f
#define R3P_BIG_X 180.0f
#define R3P_NEXT_X 302.0f
#define R3P_VOL_X 72.0f
#define R3P_LIKE_X 288.0f
#define R3P_BIG_HIT 58.0f
#define R3P_BIG_K 0.64f
#define R3P_SIDE_W 66.0f
#define R3P_SIDE_H 84.0f
#define R3P_SMALL_R 24.0f
#define R3P_ROW_HIT 54.0f
#define R3P_SMALL_Y 426.0f
#define R3P_SMALL_HIT 38.0f

// --- volume.h rectangle constants (proposed #if defined(HALO_R3PRO) inside rectangle branch) ---
#define R3P_VOL_BTN_DX 96.0f
#define R3P_VOL_BTN_W 128.0f
#define R3P_VOL_BAR_Y (CY + 120.0f)   // CY = 240 -> 360
#define R3P_VOL_BAR_W 280.0f

// Sanity (fit 360x480):
//   cover: x 16..148, y 56..188
//   text:  x 164..344, title y 82, artist y 110
//   line:  x 20..340, y 214; times y 238
//   row:   prev x 25..91, big x 127..233, next x 269..335 at y 322 (PR_BIG_K 0.64 -> ring r ~47)
//   small: vol x 48..96, like x 264..312 at y 426 (R 24); bottom 450 < 480
//   volume rect: buttons x 20..148 and 212..340 at y 240; bar x 40..320 at y 360
