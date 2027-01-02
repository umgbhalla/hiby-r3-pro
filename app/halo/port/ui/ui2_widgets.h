// ui2_widgets.h — UI2 theme, text styles and widget helpers for the HiBy R3 Pro
// port (360 x 480 RGB565, Halo band drawing). Round 8 step 1 (claude #711).
//
// Owner: ui2-widgets. This file only draws through ui2_draw.h / Halo and the
// packed art/font lookups from ui2_art2.h (ui2_pic) and ui2_fonts.h (ui2_font).
// Call ui2_art2_init() once at startup before drawing (owner: ui2-art-fonts).
//
// All coordinates are whole pixels; all text baselines follow UI2-SPEC.md v2
// section 1/2 (top of line = baseline - font.ascent). Draw helpers write only
// inside Halo's current band (`hb`), so they work for full redraws and for
// damaged-region redraws alike: each helper derives every pixel from its own
// arguments and the premade pictures, never from the framebuffer.
//
// Colours are 0xRRGGBB; blending done by these helpers uses the DRAW-BUDGET
// section 6.1 blend: alpha rounded to 5 bits (0..32), ONE multiply for the
// destination and premultiplied source channels. No live blur, no live scale,
// no live veil over a page: a dialog draws a caller-provided darkened kept page
// (or assumes the caller already drew it), never dims the live screen.
#pragma once

#include <stdint.h>
#include "ui2_draw.h"

// ---------------------------------------------------------------------------
// Screen grid and theme constants (UI2-SPEC.md v2 section 3)
// ---------------------------------------------------------------------------
#define UI2_W 360
#define UI2_H 480
#define UI2_BAR_H 32
#define UI2_BAR_TOUCH_H 44     // top bar draws 32 high, listens for 44
#define UI2_ROW_H 64
#define UI2_CARD_GAP 11
#define UI2_CARD_X 4
#define UI2_CARD_W 352
#define UI2_CARD_VIS_X0 8
#define UI2_CARD_VIS_X1 351
#define UI2_CONTENT_Y UI2_BAR_TOUCH_H

#define UI2_BAR_BACK_X 8
#define UI2_BAR_TITLE_X 12
#define UI2_BAR_TITLE_X_BACK 28
#define UI2_BAR_TIME_X 180
#define UI2_BAR_TEXT_BASELINE 23
#define UI2_BAR_ICON_Y 8
#define UI2_BAR_SIGN_X0 304
#define UI2_BAR_SIGN_STEP 18
#define UI2_BAR_BATTERY_X 324

#define UI2_COL_BLACK 0x000000u
#define UI2_COL_WHITE 0xFFFFFFu
#define UI2_COL_BLUE 0x236CC4u
#define UI2_COL_DIVIDER 0xD6D8DBu
#define UI2_COL_TRACK_SCROLL 0x8A9098u
#define UI2_COL_QUEUE_LINE 0x0B0C0Du
#define UI2_COL_ALBUM_LINE 0xB9BDC2u
#define UI2_COL_PAGE_STRIPES_BG 0xC4CCD5u

// Touch rectangle (inclusive-hit: x..x+w-1, y..y+h-1).
struct Ui2TouchRect {
  int x = 0, y = 0, w = 0, h = 0;
};
static inline bool ui2_touch_hit(const Ui2TouchRect &r, int x, int y) {
  return r.w > 0 && r.h > 0 && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

// ---------------------------------------------------------------------------
// Fill helpers (5-bit alpha, screen/band clipped)
// ---------------------------------------------------------------------------
// Inclusive rectangle fill with opacity alpha 0..255. alpha==255 uses ui2_fill
// (opaque word fast path); otherwise DRAW-BUDGET 6.1 blend.
void ui2_fill_alpha(int x0, int y0, int x1, int y1, uint32_t rgb, int alpha = 255);

// ---------------------------------------------------------------------------
// Picture wrappers, 9-slice (middle repeated in 4 px steps), tiles, crops
// ---------------------------------------------------------------------------
// 9-slice insets of a picture, from the UI2 art manifest. Returns false if the
// picture is unknown or not a 9-slice.
struct Ui2Insets {
  int16_t l = 0, r = 0, t = 0, b = 0;
};
bool ui2_nine_insets(const char *name, Ui2Insets *out);
// 9-slice draw: corners 1:1, middle strips repeat the source middle columns /
// rows periodically (every 4 px of the source pattern, never stretched from a
// single column). Unknown/whole pictures fall back to a plain draw at (x,y).
void ui2_nine_pic(const Ui2Pic &pic, const Ui2Insets &in, int x, int y, int w, int h, int alpha = 255);
void ui2_nine(const char *name, int x, int y, int w, int h);
void ui2_nine_a(const char *name, int x, int y, int w, int h, int alpha);

// Draw a strip picture repeated across (repeat="x" strips in the manifest:
// bar_light/bar_dark/bar_shadow/row_white/row_selected/row_dark/page_stripes/
// page_cloth/page_empty/sheet_row/strip_tool). Pattern starts at (x,y).
bool ui2_tile_pic(const char *name, int x, int y, int w, int h);
bool ui2_pic_draw_name(const char *name, int x, int y);
bool ui2_pic_draw_name_a(const char *name, int x, int y, int alpha);
// Home icon / any icon pressed state: same picture times 0.76 = tint black,
// amount 61 of 256 (UI2-SPEC.md v2 section 3). Label stays unchanged.
bool ui2_icon_pressed(const char *name, int x, int y, bool pressed);

// Crop/cut-out draw: source rectangle (sx,sy,w,h) of a picture drawn at
// (dx,dy). Used for np_back in the queue and charge_full on the charging page.
void ui2_crop_draw_pic(const Ui2Pic &pic, int sx, int sy, int w, int h, int dx, int dy, int alpha = 255);
bool ui2_crop_draw(const char *name, int sx, int sy, int w, int h, int dx, int dy, int alpha = 255);

// ---------------------------------------------------------------------------
// Text styles (UI2-SPEC.md v2 section 2)
// ---------------------------------------------------------------------------
enum Ui2TextStyle {
  UI2_TS_BAR = 0,        // Bold 19 000000, no shadow
  UI2_TS_BAR_DARK,       // Bold 19 FFFFFF, black 100% below (Home/default dark bar)
  UI2_TS_BAR_DARK_NP,    // Bold 19 FFFFFF, black 60% above (Now Playing/Queue dark bar)
  UI2_TS_LABEL,          // Bold 19 FFFFFF, black 100% below
  UI2_TS_ROW,            // Bold 22 000000
  UI2_TS_ROW_SEL,        // Bold 22 FFFFFF, black 45% above
  UI2_TS_ROW_BLUE,       // Bold 22 236CC4
  UI2_TS_ROW_DARK,       // Bold 22 FFFFFF, black 70% below
  UI2_TS_ROW_OFF,        // Bold 22 B2B4B7
  UI2_TS_SUB,            // Regular 20 777777 (music lists)
  UI2_TS_SUB_SETTINGS,   // Regular 20 666970 (Settings, Bluetooth, Wi-Fi)
  UI2_TS_DUR,            // Regular 20 777777, equal-width digits
  UI2_TS_SUB_SEL,        // Regular 20 FFFFFF, black 35% above
  UI2_TS_SUB_DARK,       // Regular 20 B4B9C0, black 70% below
  UI2_TS_DUR_DARK,       // Regular 20 B4B9C0, black 70% below, equal-width digits
  UI2_TS_HEAD,           // Bold 19 556574, no line
  UI2_TS_NOTE,           // Regular 16 5E6B7E, no line
  UI2_TS_BUTTON,         // Bold 19 FFFFFF, black 100% above
  UI2_TS_BUTTON_DARK,    // Bold 19 23272C, white 70% below
  UI2_TS_KEY,            // Bold 22 20242A, white 80% below
  UI2_TS_SWITCH_ON,      // Bold 16 FFFFFF, black 45% above
  UI2_TS_SWITCH_OFF,     // Bold 16 595E65
  UI2_TS_DIALOG,         // Bold 19 FFFFFF, black 100% above
  UI2_TS_DIALOG_S,       // Regular 16 FFFFFF, black 100% above
  UI2_TS_NP_TITLE,       // Bold 19 FFFFFF, black 100% above
  UI2_TS_NP_SUB,         // Bold 16 A9A9A9, black 100% above
  UI2_TS_NP_TIME,        // Bold 16 FFFFFF, black 60% above, equal-width digits
  UI2_TS_LYRIC,          // Bold 22 9EA3AA, black 80% below
  UI2_TS_LYRIC_ON,       // Bold 22 FFFFFF, black 90% below
  UI2_TS_EMPTY,          // Bold 19 707F91
  UI2_TS_EMPTY_S,        // Regular 16 5E6B7E
  UI2_TS_SCALE,          // Bold 16 B4B9C0, black 80% below (equalizer scale)
  UI2_TS_TILE,           // Bold 64 FFFFFF, black 80% below
  UI2_TS_HUGE,           // Bold 40 FFFFFF, black 90% below
  UI2_TS_CLOCK,          // Regular 76 FFFFFF, black 70% below
  UI2_TS_TILE_NAME,      // Bold 14 FFFFFF, black 80% below (quick panel)
  UI2_TS_COUNT
};
#define UI2_TS_TINY UI2_TS_SCALE  // old name in the step-1 brief

// Metadata of a style; never null. Strings 'font' are ui2_font() names.
struct Ui2TextSpec {
  const char *font;
  uint32_t rgb;
  int8_t shadow_dy;        // +1 below, -1 above, 0 none
  uint32_t shadow_rgb;     // black or white
  uint8_t shadow_alpha;    // 0..255
  uint8_t tabular;         // equal-width digit cells
};
const Ui2TextSpec *ui2_text_spec(Ui2TextStyle st);

// Draw styled text. (x, baseline) is the baseline reference; align 0 left,
// 1 centre, 2 right. max_w > 0 cuts with three dots (ellipsis) to max_w.
// Returns the drawn width in pixels (0 on null string/font).
int ui2_text_style(Ui2TextStyle st, const char *s, int x, int baseline, int align = 0, int max_w = 0);
// Same with global opacity 0..1 applied to text and shadow.
int ui2_text_style_a(Ui2TextStyle st, const char *s, int x, int baseline, int align = 0, int max_w = 0,
                     float alpha = 1.0f);
// Long list titles: clip to max_w and fade out over the last 18 px instead of
// cutting with dots (UI2-SPEC.md v2 sections 1/2). Returns visible width.
int ui2_text_fade(Ui2TextStyle st, const char *s, int x, int baseline, int align = 0, int max_w = 0);
int ui2_text_style_width(Ui2TextStyle st, const char *s);
int ui2_text_style_line_height(Ui2TextStyle st);

// ---------------------------------------------------------------------------
// Bars (silver/light and dark, 360 x 32, shadow)
// ---------------------------------------------------------------------------
// Battery bucket from UI2-SPEC.md v2 section 3: unknown 0, 1-14 -> 10, 15-29 ->
// 20, 30-49 -> 40, 50-69 -> 60, 70-89 -> 80, 90+ -> 100. The picture names are
// battery_light_<n> / battery_dark_<n>.
int ui2_battery_bucket(int pct);
// Hysteresis tracker: the shown bucket changes only after the level stayed 2 %
// past a border (caller keeps one Ui2BatteryTracker per bar).
struct Ui2BatteryTracker {
  int bucket = 0;
};
void ui2_battery_tracker_reset(Ui2BatteryTracker *t, int pct = 0);
int ui2_battery_tracker_update(Ui2BatteryTracker *t, int pct);
// Draws battery picture at (x,y): dark=false uses battery_light_*, dark=true
// uses battery_dark_*. pct < 0 draws nothing (0 draws bucket 0; direct callers
// keep raw percent behaviour).
void ui2_battery_draw(int x, int y, bool dark, int pct);
void ui2_battery_draw_bucket(int x, int y, bool dark, int bucket);
// Round 13 r-icons: charging draws battery_<light|dark>_charge_<bucket>
// (dark bolt inside the level) with fallback to the non-charging picture.
void ui2_battery_draw_bucket_state(int x, int y, bool dark, int bucket, bool charging);
void ui2_battery_draw_state(int x, int y, bool dark, int pct, bool charging);

enum Ui2BarMode { UI2_BAR_LIGHT = 0, UI2_BAR_DARK = 1 };

struct Ui2BarSpec {
  int mode = UI2_BAR_LIGHT;
  // Title: style bar (light) / bar_dark (dark) at x 28 with back sign, 12
  // without, baseline 23. If title is null, `time` is drawn centred at 180,23
  // style bar_dark (dark bar; Home uses draw_fill=false and no back sign).
  const char *title = nullptr;
  const char *time = nullptr;
  bool dark_above = false;   // dark bar time/title uses black 60% above (Now Playing/Queue)
  bool draw_fill = true;     // false on Home: bar lies on the wallpaper
  bool show_back = false;    // bar_back_* at 8,8
  bool show_play = false;    // stat_play_* while music plays
  bool show_pause = false;   // stat_pause_* while music is paused (no play sign)
  bool show_bt = false;      // stat_bluetooth_* while on
  bool bt_connected = false; // stat_bluetooth_connected_* when connected
  bool show_charge = false;  // charging battery (bolt inside) instead of stat_bolt_*
  bool show_battery = true;
  int battery_pct = 100;     // known bucket 10..100 drawn at 324,8; <= 0 / unknown draws nothing
};
// Signs sit at x 304, 286, 268 (y 8), order from the right: play/pause,
// bluetooth; a missing sign leaves no gap. Charging is drawn inside the
// battery at 324,8 (no separate bolt sign). Battery at 324,8.
void ui2_bar_draw(const Ui2BarSpec &s);
// bar_shadow strip (8x6 repeated across 360 px) at (0, y), default y=32.
void ui2_bar_shadow(int y = UI2_BAR_H);

// Bar touch geometry. The bar belongs to the finger's start and listens for
// 44 px (UI2-SPEC.md v2 section 4). `reach` is normally 44. Back zone is
// 0..79; play zone is 280..359; the remaining title zone is 80..279 (or
// 0..279 without back) and 0..359 without play.
struct Ui2BarRects {
  Ui2TouchRect back, title, play;
};
Ui2BarRects ui2_bar_touch_rects(bool has_back, bool has_play, int reach = UI2_BAR_TOUCH_H);

// ---------------------------------------------------------------------------
// Rows, cards, page backgrounds
// ---------------------------------------------------------------------------
// White row (360 x 64) at y. With a letter strip the grey line ends at x 331
// (row_white tiled 0..331, white 332..359).
void ui2_row_white(int y, bool strip = false);
// Pressed/selected row row_selected at y; fade 0..1 cross-fades from row_white
// to row_selected (300 ms quad out fade; caller turns the text black at once
// when fading back). fade>=1 draws row_selected only.
void ui2_row_selected(int y, float fade = 1.0f, bool strip = false);
// row_arrow / row_arrow_sel (16 x 20)
void ui2_row_arrow(int x, int y, bool selected = false);

// Generic list row: background + 1 or 2 lines + arrow + optional playing mark.
// One line baseline y+40; two lines y+27 and y+50 (r-fonts base lines).
struct Ui2RowSpec {
  int y = 0;
  const char *title = nullptr;
  const char *sub = nullptr;
  int title_x = 16;
  int max_w = 0;             // 0 -> 360 - title_x - 16
  int title_style = -1;      // -1 auto: row or row_sel when selected
  int sub_style = -1;        // -1 auto: sub or sub_sel when selected
  bool arrow = false;
  int arrow_x = 334;
  bool selected = false;
  float sel_fade = 1.0f;
  bool strip = false;
  bool bg = true;
  const char *playing = nullptr;  // e.g. "mark_playing"; drawn at (playing_x, y+20)
  int playing_x = 304;
};
void ui2_row_draw(const Ui2RowSpec &r);

// White card (card_white, 9-slice) at (4, y-4), 352 wide, rows*64+8 high.
void ui2_card_draw(int y, int rows);
void ui2_card_rect(int x, int y, int w, int h);
// Pressed/selected card (card_selected, 9-slice) covering a group of rows.
void ui2_card_selected(int y, int rows, float fade = 1.0f);
void ui2_card_selected_rect(int x, int y, int w, int h, float fade = 1.0f);
// 1 px separator D6D8DB between rows in a card: x 9..350, at row_y + 63.
void ui2_card_line(int row_y);
void ui2_separator(int x0, int x1, int y, uint32_t rgb = UI2_COL_DIVIDER);

// Page backgrounds (tiled strips) from y for h rows, default y=32 h=448.
void ui2_page_stripes(int y = UI2_BAR_H, int h = 448);
void ui2_page_cloth(int y = UI2_BAR_H, int h = 448);
void ui2_page_empty(int y = UI2_BAR_H, int h = 448);

// ---------------------------------------------------------------------------
// Buttons, field, keys, switches
// ---------------------------------------------------------------------------
enum Ui2ButtonKind {
  UI2_BTN_SLATE = 0,
  UI2_BTN_RED,
  UI2_BTN_NAVY,
  UI2_BTN_BLACK,
  UI2_BTN_SMALL,
  UI2_BTN_PLAYLIST,      // UI3 7.3 #9: 95A7CB->678CB6 step 597FAC->5681AE, border 526271
  UI2_BTN_PLAYLIST_LIT,  // Done/edit lit blue: 85ADEA->3B8FEF step 1F7BDE->0F78E1 (r-gaps)
  UI2_BTN_COUNT
};
// One rule for everything that lights up or darkens under a finger (icons, rows, covers, buttons): only after the finger has
// rested in one place for 100 ms. A swipe or a scroll that begins on a row never flashes it. A short tap acts at once, as
// before. Not for keyboard keys and dialogs: nothing moves there, so they answer at the first touch.
void ui2_press_tick(void);   // once a tick, after halo_finger_update()
bool ui2_press_shown(void);  // stays the same for all bands of a frame. No finger on the glass: true

// "btn_slate" ... ; pressed selects the _down picture. Only the five kinds
// shipped in UI2-SPEC.md v2 section 6 exist in ui2_art2 (btn_blue/green/grey/
// light were left out of the shipped set by ui2-art-fonts).
const char *ui2_button_sprite(Ui2ButtonKind kind, bool pressed = false);
// Fixed button: height 48 (btn_small 42), last 2 px light lip. Target 9-slice
// (18,18,h,0). Label style auto: button, but button_dark for SMALL;
// baseline y + (h-2)/2 + 6, centred, max width w-12.
// h <= 0 selects the kind's default height.
void ui2_button_draw(Ui2ButtonKind kind, int x, int y, int w, const char *label, bool pressed = false, int h = 0,
                     int label_style = -1);
// Tool strip buttons: tool_slate / tool_blue / tool_red, height 40.
enum Ui2ToolKind { UI2_TOOL_SLATE = 0, UI2_TOOL_BLUE, UI2_TOOL_RED };
const char *ui2_tool_sprite(Ui2ToolKind kind, bool pressed = false);
void ui2_tool_button_draw(Ui2ToolKind kind, int x, int y, int w, const char *label, bool pressed = false, int h = 40,
                          int label_style = -1);

// Search field and keyboard keys (same style; UI2-SPEC.md v2 search table).
void ui2_field_draw(int x, int y, int w, int h);
enum Ui2KeyKind { UI2_KEY_PAPER = 0, UI2_KEY_SLATE };
const char *ui2_key_sprite(Ui2KeyKind kind, bool pressed = false);
void ui2_key_draw(Ui2KeyKind kind, int x, int y, int w, int h = 46, bool pressed = false);

// Switch: 62 x 36 picture (switch_on/switch_off) at (x,y), optional ON/OFF
// label: ON centred at x+20, OFF at x+41, baseline y+22.
#define UI2_SWITCH_W 62
#define UI2_SWITCH_H 36
void ui2_switch_draw(int x, int y, bool on, bool with_label = true);
// UI3 7.3 #8: the knob slides in 8 frames. knob_t is 0 (left/off) .. 1
// (right/on) for the target state `on`; track uses switch_track_on/off and
// the knob uses switch_knob (24x36: 20x34 knob at offset 2,1). At 0/1 the
// exact switch_off/switch_on pictures are used. Callers advance knob_t over
// 8 frames in update and redraw while it is moving.
void ui2_switch_draw_anim(int x, int y, bool on, float knob_t, bool with_label = true);

// Busy sign: 12 still pictures busy_0..busy_11, one each 83 ms (UI2-SPEC v5/8).
// Shown only while a radio search runs (app.services.bt_scanning / wifi_scanning).
int ui2_busy_frame(uint32_t ms);             // (ms / 83) % 12
const char *ui2_busy_picture(int frame);     // literal "busy_0".."busy_11"
void ui2_busy_draw(int x, int y, int frame); // 24x24, band early-out

// ---------------------------------------------------------------------------
// Sliders (horizontal) and vertical EQ bands
// ---------------------------------------------------------------------------
// A horizontal slider is a track rect, optional knob (0/38/26/30 px), groove and
// fill picture names. The knob's middle is the value. A touch anywhere in the
// slider area grabs the knob and moves it by finger delta: it NEVER jumps to
// the finger (volume safety). value is clamped 0..1; the max-volume cap
// (`volume_max`) is applied by the caller before/after.
struct Ui2Slider {
  int x = 56, y = 99, w = 248, h = 12;
  int knob_w = 38;           // 0 = no knob
  int knob_dy = -12;         // knob top = y + knob_dy
  int margin = 15;           // centre travel inset from both track ends
  const char *track = "track_light";
  const char *fill = "track_fill";
  int fill_extra = 4;        // fill runs to centre + fill_extra px
  bool round_center = false; // np volume rounds centre; page/scrubber truncate (matches mock)
  const char *knob = nullptr; // picture name; nullptr = "knob" (>=38 px) / "knob_small"
  bool crop = false;          // true: scale-1 crop pictures to w (no 9-slice)
};
Ui2Slider ui2_slider_page();    // screen brightness: 56,99 248x12, knob 38
// Round 14 UI3 7.1: 15,452 276x14 silver line, knob metal_knob_big 30, margin 15
// (centre 30..276, ends at x 291), fill_extra 0, cropped.
Ui2Slider ui2_slider_volume();
// Round 14 UI3 7.1: 15,128 330x14 silver line, knob metal_knob 26, margin 0
// (centre 15..345), fill_extra 0, cropped; knob top y 122 (centre y 135).
Ui2Slider ui2_slider_scrub();
struct Ui2SliderGeom {
  int center_x = 0;  // knob middle = value position
  int knob_x = 0, knob_y = 0;
  int fill_w = 0;    // filled groove width
};
Ui2SliderGeom ui2_slider_geom(const Ui2Slider &s, float value);
void ui2_slider_draw(const Ui2Slider &s, float value);
// Same draw with a global opacity 0..255 (Now Playing fixed-volume line at 40 %
// strength and the controls-sheet fade).
void ui2_slider_draw_a(const Ui2Slider &s, float value, int alpha);
struct Ui2SliderDrag {
  int active = 0;
  int start_x = 0;
  float start_value = 0.0f;
};
void ui2_slider_drag_begin(Ui2SliderDrag *d, int finger_x, float value);
float ui2_slider_drag_move(const Ui2SliderDrag *d, const Ui2Slider &s, int finger_x);
static inline void ui2_slider_drag_end(Ui2SliderDrag *d) { d->active = 0; }

// Equalizer: 10 bands, pitch 31, first centre x=56; +12 dB at y=146, 0 dB at
// 258, -12 dB at 370 (112 px for 12 dB; 1 dB = 9.333 px). Groove vtrack_dark
// at (cx-6, 138, 12x240); fill from 0 dB to the knob when |db| > 1; knob_small
// 26x26 at (cx-13, y-12). Band indices 0..9.
#define UI2_EQ_BANDS 10
#define UI2_EQ_PITCH 31
#define UI2_EQ_X0 56
#define UI2_EQ_TOP 146
#define UI2_EQ_MID 258
#define UI2_EQ_BOTTOM 370
struct Ui2EqBandGeom {
  int cx = 0, y = 0;                 // knob centre
  int track_x = 0, track_y = 138, track_w = 12, track_h = 240;
  int knob_x = 0, knob_y = 0, knob_w = 26, knob_h = 26;
  int fill_x = 0, fill_y = 0, fill_w = 12, fill_h = 0;
  bool has_fill = false;
};
int ui2_eq_db_to_y(float db);
float ui2_eq_y_to_db(int y);
Ui2EqBandGeom ui2_eq_band_geom(int index, float db);
void ui2_eq_band_draw(int index, float db);
// Well + scale grid lines/labels (+12,+6,0,-6,-12) inside the equalizer page.
void ui2_eq_grid_draw();

// ---------------------------------------------------------------------------
// Dialog, kept page, toast, volume panel, letter strip
// ---------------------------------------------------------------------------
// Kept page (caller-owned buffer/picture). ui2_kept_page_draw draws a premade
// full-screen kept page picture at (x,y). ui2_dim_page_buf darkens an RGB565
// page buffer in place by factor 0.395 (dialog dim copy) with the 4x4 Bayer
// pattern put on after the darkening; call it ONCE when making the kept copy,
// never live over the screen.
void ui2_kept_page_draw(const Ui2Pic *page, int x = 0, int y = 0, int alpha = 255);
void ui2_dim_page_buf(uint16_t *fb, int stride_px, int x0, int y0, int w, int h, float factor = 0.395f);

enum Ui2DialogBtnKind { UI2_DIALOG_BTN_NAVY = 0, UI2_DIALOG_BTN_RED, UI2_DIALOG_BTN_BLACK, UI2_DIALOG_BTN_SLATE };
struct Ui2DialogButton {
  const char *label = nullptr;
  int kind = UI2_DIALOG_BTN_NAVY;
};
struct Ui2DialogSpec {
  int x = 22, y = 141, w = 316, h = 200;
  const char *title = nullptr;
  const char *line1 = nullptr;
  const char *line2 = nullptr;
  Ui2DialogButton buttons[2];
  int nbuttons = 0;          // 1 or 2
  int fade = 255;            // 0..255 fade for box/words/buttons (dim page at 255)
};
// Draw requested darkened kept page (if non-null) at 0,0, then the dialog 9-slice
// and its contents. Title baseline y+64 (style dialog), lines y+89/y+108 (style
// dialog_s), buttons at y+h-72 height 48, label baseline y+h-43.
void ui2_dialog_draw(const Ui2DialogSpec &d, const Ui2Pic *dim_kept_page = nullptr);
// Hit rectangle of button i (0 or 1): visual button plus 6 px vertical / edge
// margin; two buttons split 38..180 and 180..322, single button 38..322.
Ui2TouchRect ui2_dialog_button_touch(const Ui2DialogSpec &d, int i);

// Toast: solid 9-slice picture (48 px face + 16 px soft shadow margin). The
// tick and words are centred together. Default picture top y=388.
struct Ui2ToastSpec {
  const char *text = nullptr;
  int y = 388;               // top of 80 px picture box (face top = y + 16)
  bool show_check = true;
  int alpha = 255;           // fade out 0..255
  bool error = false;        // UI3 7.3 #5: white ! in a triangle (toast_error)
};
void ui2_toast_draw(const Ui2ToastSpec &t);
Ui2TouchRect ui2_toast_touch(const Ui2ToastSpec &t);

// Volume panel (shown outside Now Playing): solid 196x196 panel at 82,142,
// speaker 92x92 at 134,172, groove 107,284 146x12, fill 20..146 px wide.
void ui2_volume_draw(float volume);  // volume 0..1
Ui2TouchRect ui2_volume_touch();     // 98,158 164x164

// Letter index strip: index_strip at 336,32 (24x448); touch 328,32 32x448;
// row = floor((clamp(y,32,479)-32) * rows / 448). Letter tile (UI3 7.3 #4):
// index_tile 116x116 at 16,182, radius 19, letter style tile centred at 74,264.
// `alpha` is the tile opacity (caller passes 255 while the list moves and
// 214 = 84 % once it stands); the letter stays at the same opacity.
void ui2_index_strip_draw();
Ui2TouchRect ui2_index_touch_rect();
int ui2_index_row_from_y(int y, int rows);
int ui2_index_y_from_row(int row, int rows);
void ui2_index_tile_draw(const char *letter, bool visible = true);
void ui2_index_tile_draw_a(const char *letter, bool visible, int alpha);

// ---------------------------------------------------------------------------
// Inset card sheet (UI3 7.2): output sheet, row menu and the panel's child
// sheets/dialogs call this same card from anywhere.
// Card x 21..338 (318 wide), one gradient FAFAFA->B7B7B7 over all rows, 1 px
// edge 8C8C8C, radius 10, rows 52 high, bottom at 404; separators ACACAC +
// E2E2E2; row words centred x=180 baseline row_y+33, max 230; black tick at
// 300,row_y+12 or busy spinner. Cancel card x 21, y 416, 318x52, gradient
// 626262->2A2A2A step 000000->1A1A1A, black edge, white "Cancel" baseline 448.
// The caller draws the ready darkened background and handles the returned hit.
struct Ui2SheetRow {
  const char *label = nullptr;
  bool grey = false;       // grey head / disabled label (UI2_TS_ROW_OFF)
  bool tick = false;       // black tick at (300, row_y + 12)
  bool blue = false;       // blue label (row-menu pressed/selected)
  int busy_frame = -1;     // >=0: busy_<frame> at (300,row_y+12) instead of tick
};
struct Ui2InsetSheet {
  const Ui2SheetRow *rows = nullptr;
  int nrows = 0;           // 1..7 (head row counts as one if the caller adds it)
  int pressed_row = -1;    // optional blue label override
  bool cancel_pressed = false;
};
enum { UI2_INSET_HIT_OUTSIDE = -1, UI2_INSET_HIT_CANCEL = -2 };
#define UI2_INSET_X 21
#define UI2_INSET_W 318
#define UI2_INSET_ROW_H 52
#define UI2_INSET_BOTTOM 404
#define UI2_INSET_CANCEL_Y 416
int ui2_inset_card_y(int nrows);  // 404 - 52 * nrows
void ui2_inset_sheet_draw(const Ui2InsetSheet &s);
// Hit test: >=0 row index inside the card, UI2_INSET_HIT_CANCEL on Cancel,
// UI2_INSET_HIT_OUTSIDE anywhere else (above card, gap, outside).
int ui2_inset_hit(const Ui2InsetSheet &s, int x, int y);
// Thin scroll indicator while a list moves: 4 px wide at x=353, 60+ high,
// 8A9098 at 60 %; caller hides it after 0.6 s.
void ui2_scroll_thumb_draw(int y, int h);

// Cover loading fallback: enlarge a ready 64 x 64 RGB565 cover into a square
// size x size buffer once (bilinear, clamped edges), dithering each channel to
// RGB565 with the fixed 4x4 Bayer pattern anchored to the final screen pixel
// (origin_x + x, origin_y + y): t = (2*B+1)*255/32, level = (v*level_max+t)/255.
// Source bytes stay untouched; size must be 1..360.
void ui2_cover64_scale(const uint16_t *src64, uint16_t *dst, int size, int origin_x, int origin_y);

// Cover shadows (9-slice frames; the cover itself is drawn by the caller with
// ui2_pic_draw using its premade cover picture, stored at exact size).
void ui2_cover_shadow_light_draw(int x, int y, int size);
void ui2_cover_shadow_draw(int x, int y, int size);

// Inset sheet helper for callers that build a row list with a head (row menu
// song name): returns the card top for n action rows plus one optional head.
static inline int ui2_inset_menu_top(int action_rows, bool head) {
  return ui2_inset_card_y(action_rows + (head ? 1 : 0));
}

// ---------------------------------------------------------------------------
// Round 14 hooks (now playing output sheet)
// ---------------------------------------------------------------------------
struct Ui2App;
// Open the output sheet on Now Playing (pushes Now Playing with the sheet open
// when it is not the top page). Team A panel/settings can call this in round 2;
// round 1 has the sheet living on the Now Playing page.
void ui2_now_output_sheet_open(Ui2App &app);
