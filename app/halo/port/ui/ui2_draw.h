// ui2_draw.h — depth drawing helpers for the HiBy R3 Pro port (360x480 RGB565,
// Halo band drawing). Owner: halo-ui2-draw (round 7, claude #663 item 1).
//
// Every helper draws straight into Halo's current band/draw context (`hb`, valid
// inside draw() only), clipped to the band span hb.x0..hb.x1 and hb.y..hb.y+hb.rows-1
// and to the 360x480 screen. All coordinates are whole pixels. Nothing here blurs,
// resamples or scales live: pixels are premade (pictures, 9-slice corners/edges and
// shadow, glyph masks from Halo) or generated once at startup (demo glass icons).
//
// Full-redraw rule: each helper writes the same pixels for the same arguments and
// state regardless of which span/band it is called for, so redrawing any damaged
// region equals a fresh full redraw. No helper reads the framebuffer.
//
// Colour: display-order RGB565 (HALO_PX(c) == c on this board). Alpha: 0..255.
// Blend (same code-space blend as Halo's halo_blend; A = effective alpha 0..255):
//   A == 255: dst = src
//   else:     a = (A + 4) >> 3, dst_ch += ((src_ch - dst_ch) * a + th) >> 5   (per 5/6/5 channel, one multiply for all)
//             th = (15 - BAYER4[y & 3][x & 3]) * 2 + 1, screen x and y: soft shadows get no coloured rings
// With global alpha ga (0..255) and picture alpha pa: A = (pa * ga + 127) / 255.
//
// Speed rules (item 2): fully clear runs are not stored and are skipped; opaque
// runs/spans use 32-bit aligned whole-word stores (unrolled 8 words = 16 pixels);
// fully solid spans use the same word fill; wallpaper is not drawn under opaque
// picture cover. No live blur or scale.
#pragma once

#include <stdint.h>
#include <Halo.h>

// ---------------------------------------------------------------------------
// Premade picture: RGB565 colour + 8-bit alpha, RLE row spans
// ---------------------------------------------------------------------------
// A picture is w x h pixels. Row r owns runs [row_off[r], row_off[r+1]) sorted by
// x, non-overlapping, inside [0,w), len >= 1. Fully clear pixels (alpha == 0) are
// NOT stored (skipped). Each stored run is either:
//   OPAQUE (a == UI2_A_OPAQUE): alpha is 255 for every pixel -> word-copy fast path
//   ALPHA  (a != UI2_A_OPAQUE): alpha[] holds len values 1..254 -> blend per pixel
// px[] holds len RGB565 colours for every stored pixel (display order, HALO_PX).
// The asset tool (ui2_art) emits these arrays; ui2_pic_build() builds them once
// from premade 565 + A8 buffers (used by the demo's generated glass icons).
#define UI2_A_OPAQUE 0xFFFFFFFFu
struct Ui2Run {
  uint16_t x;    // first column in the picture
  uint16_t len;  // pixel count >= 1
  uint32_t px;   // index into Ui2Pic::px
  uint32_t a;    // index into Ui2Pic::alpha, or UI2_A_OPAQUE
};
struct Ui2Pic {
  int16_t w, h;
  const uint32_t *row_off;  // h + 1 run indices
  const Ui2Run *runs;
  const uint16_t *px;
  const uint8_t *alpha;     // may be nullptr when all runs are opaque
  uint8_t opaque;           // 1: picture has no ALPHA runs (only clear + opaque)
};
// Empty picture: draw helpers treat w<=0 or h<=0 as nothing.
static inline bool ui2_pic_empty(const Ui2Pic &p) { return p.w <= 0 || p.h <= 0 || !p.row_off; }

// One-time builder into caller-owned arena arrays. `arena` cursors advance; pass a
// fresh arena (zeros) per picture or slice the arrays yourself. Returns false when
// a capacity is too small (out is left empty). px565 is row-major w*h RGB565,
// alpha row-major w*h 0..255. Not for draw(); call at setup.
struct Ui2Arena {
  uint32_t *row_off; int row_cap, nrow;
  Ui2Run *runs;      int run_cap, nrun;
  uint16_t *px;      int px_cap, npx;
  uint8_t *alpha;    int a_cap, na;
};
bool ui2_pic_build(Ui2Pic &out, int w, int h, const uint16_t *px565, const uint8_t *alpha, Ui2Arena &arena);

// ---------------------------------------------------------------------------
// Colour helper
// ---------------------------------------------------------------------------
static inline uint16_t ui2_rgb565(uint32_t rgb) { return halo_565(rgb); }

// ---------------------------------------------------------------------------
// (b) Opaque fast path: rectangle fill with whole-word stores
// ---------------------------------------------------------------------------
// Inclusive rectangle, clipped to the current band and screen. Uses 32-bit stores
// for the bulk (aligned first, 8-word unrolled loop).
void ui2_fill(int x0, int y0, int x1, int y1, uint32_t rgb);
void ui2_fill_565(int x0, int y0, int x1, int y1, uint16_t c);

// ---------------------------------------------------------------------------
// (a) Picture with 8-bit alpha, whole pixels
// (g) Tint and pressed state without a second picture
// ---------------------------------------------------------------------------
// Draw premade picture at whole-pixel (x, y): top-left corner. Clips to band/screen.
// Clear pixels skipped; opaque runs word-copied; alpha runs blended. Any pixel of
// the source that falls outside the band clip is not touched (clipping at all edges
// is exact, no sampling outside the picture).
void ui2_pic_draw(const Ui2Pic &p, int x, int y);
// Global opacity ga 0..255 applied on top of each pixel's own alpha.
void ui2_pic_draw_alpha(const Ui2Pic &p, int x, int y, int ga);
// Tint without a second picture: amount 0..256 mixes every colour toward tint_rgb
// per 5/6/5 channel: out = (src*(256-amount) + tint_ch*amount + 128) >> 8.
// amount 0 leaves colours untouched; 256 replaces them with the tint. Alpha unchanged.
void ui2_pic_draw_tint(const Ui2Pic &p, int x, int y, uint32_t tint_rgb, int amount, int ga = 255);
// Pressed / normal state without a second picture. Pressed = tint black amount 51
// (20% darker: 205/256). Disabled = tint 0x808080 amount 128 and global alpha 128.
enum { UI2_STATE_NORMAL = 0, UI2_STATE_PRESSED = 1, UI2_STATE_DISABLED = 2 };
void ui2_pic_draw_state(const Ui2Pic &p, int x, int y, int state, int ga = 255);

// ---------------------------------------------------------------------------
// (d) Vertical gradient with ordered dither for RGB565
// ---------------------------------------------------------------------------
// Inclusive rectangle x0..x1, y0..y1 (whole pixels), clipped to band/screen.
// Colour at row y (fraction 0 at y0, 1 at y1, row endpoints rounded to nearest):
//   R16 = min(r*2, 496), G16 = min(g*4, 1008), B16 = min(b*2, 496)  (16ths of a level)
//   R16(y) = R16(y0) + round((R16(y1)-R16(y0)) * (y-y0) / (y1-y0))
//   level = min(max_level, (C16 + BAYER[y&3][x&3]) >> 4)
// Bayer 4x4 fixed to the screen (same table as Halo); y0..y1 outside -> endpoint.
// Fully solid rows (all four dithered colours equal) use word fill.
void ui2_gradient_v(int x0, int y0, int x1, int y1, uint32_t top_rgb, uint32_t bottom_rgb);

// Premade 9-slice draw: target rect (x,y,w,h), insets l/r/t/b in the source
// picture. Corners copied 1:1 from the picture, top/bottom edges repeated
// horizontally from source column l (or w-r-1 when no middle), left/right edges
// repeated vertically from source row t, centre from pixel (l,t). No scaling:
// repeated source pixels, opaque spans use word fill. Target w>=l+r, h>=t+b
// (smaller targets clamp l/r/t/b). Requires l+r<=pic.w, t+b<=pic.h.
void ui2_nine_draw(const Ui2Pic &pic, int x, int y, int w, int h, int l, int r, int t, int b, int ga = 255);

// ---------------------------------------------------------------------------
// (c) 9-slice panel with soft shadow (premade face + premade shadow slices)
// ---------------------------------------------------------------------------
// The face is a 9-slice picture with insets l,r,t,b. The optional shadow picture
// (shadow.w>0) is a premade soft shadow with its own insets sl,sr,st,sb that
// extends pad_l/pad_r/pad_t/pad_b pixels around the face rect; it is drawn first,
// shifted by (sh_dx, sh_dy), as a 9-slice of size (w+pad_l+pad_r, h+pad_t+pad_b).
// No live blur: the soft falloff is baked into the shadow corners/edges.
struct Ui2Panel {
  Ui2Pic face;
  int16_t l, r, t, b;
  Ui2Pic shadow;
  int16_t sl, sr, st, sb;
  int16_t pad_l, pad_r, pad_t, pad_b;
  int16_t sh_dx, sh_dy;
};
void ui2_panel_draw(const Ui2Panel &p, int x, int y, int w, int h, int ga = 255);

// ---------------------------------------------------------------------------
// (e) Text with 1 px soft shadow or light edge below
// ---------------------------------------------------------------------------
// Same font/align/fit/spacing semantics as halo_text (align 0 left, 1 centre,
// 2 right; y is the top of the font line; fit>0 adds Halo's ellipsis). The main
// text is drawn by halo_text at (x, y) with (rgb, alpha, bg, fit). `depth` adds a
// second halo_text pass:
//   UI2_TEXT_SHADOW: main glyphs shifted down 1 px in shadow_rgb (default black)
//                    at shadow_alpha (0..1, default 0.5), drawn BEFORE the main text
//   UI2_TEXT_EDGE:   main glyphs shifted down 1 px in a lighter colour: each
//                    channel mixed 50% toward white: (c + 255) / 2, same alpha
// Plain text (UI2_TEXT_PLAIN) is one pass, identical to halo_text.
enum { UI2_TEXT_PLAIN = 0, UI2_TEXT_SHADOW = 1, UI2_TEXT_EDGE = 2 };
void ui2_text(const HaloFont &f, const char *s, int x, int y, uint32_t rgb, int depth = UI2_TEXT_SHADOW,
              int align = 0, int spacing = 0, int32_t bg = -1, float fit = 0, uint32_t shadow_rgb = 0x000000,
              float shadow_alpha = 0.5f, float alpha = 1.0f);

// ---------------------------------------------------------------------------
// (f) Fixed wallpaper + opaque cover skipping
// ---------------------------------------------------------------------------
// The wallpaper is a vertical dithered gradient anchored to screen pixels
// (top_rgb at row y0, bottom_rgb at row y1, clamped outside). It never moves.
// The caller builds, for the current band only, the opaque coverage of the
// pictures that will be drawn on top: ui2_cover_add_pic() reads only the
// picture's OPAQUE runs (clear/alpha edges do not count), and ui2_cover_add_rect()
// adds an opaque rect. ui2_wall_draw() then fills the wallpaper only in the gaps
// not covered (skipped covered pixels are counted in Ui2Stats::px_skipped); the
// opaque pictures are drawn afterwards with ui2_pic_draw(). Final pixels equal
// wallpaper + pictures drawn in full.
//
// Must be used inside draw(): the cover is scoped to the current hb band (<=16
// rows). Each cover row holds up to UI2_COVER_MAX_SPANS merged intervals; if a
// row overflows, that row falls back to full wallpaper (still correct).
struct Ui2Wall {
  uint32_t top_rgb, bottom_rgb;
  int16_t y0, y1;
};
#define UI2_COVER_ROWS 16
#define UI2_COVER_MAX_SPANS 8
struct Ui2Cover {
  int16_t y0, rows;
  uint8_t overflow;
  uint8_t n[UI2_COVER_ROWS];
  int16_t x0[UI2_COVER_ROWS][UI2_COVER_MAX_SPANS];  // inclusive, screen px
  int16_t x1[UI2_COVER_ROWS][UI2_COVER_MAX_SPANS];
};
void ui2_cover_begin(Ui2Cover &c);
void ui2_cover_add_pic(Ui2Cover &c, const Ui2Pic &p, int x, int y);
void ui2_cover_add_rect(Ui2Cover &c, int x0, int y0, int x1, int y1);
void ui2_wall_draw(const Ui2Wall &w, const Ui2Cover &c);
void ui2_copy_px(uint16_t *d, const uint16_t *s, int n);  // plain fast copy, no clipping
void ui2_repeat_px(uint16_t *d, int n, int period);          // d[0..period) is drawn: repeat it up to d[n)
// A solid picture (one opaque run per row, as wide as the picture), left out where a solid run of the pictures in top will
// hide it. top is ordered from left to right and its pictures do not overlap; draw them afterwards.
struct Ui2Placed { const Ui2Pic *pic; int x, y; };
void ui2_pic_draw_under(const Ui2Pic &p, int x, int y, const Ui2Placed *top, int n);

// ---------------------------------------------------------------------------
// Pixel-touched counters (for the #663 item 2 report and host tests)
// ---------------------------------------------------------------------------
// Incremented per span/run in the helpers above; cheap. px_written counts pixels
// written by helpers (opaque stores + alpha blends). px_skipped counts clear
// picture pixels inside the picture rect and wallpaper pixels skipped under
// opaque cover. Text drawn by halo_text counts ink pixels only when stats are
// enabled (ui2_stats_enable(true)); counting is off by default so normal UI pays
// nothing.
struct Ui2Stats {
  uint32_t px_written;
  uint32_t px_skipped;
  uint32_t runs_opaque;
  uint32_t runs_alpha;
  uint32_t calls;
};
void ui2_stats_reset(void);
void ui2_stats_enable(bool on);
void ui2_stats_get(Ui2Stats *out);
