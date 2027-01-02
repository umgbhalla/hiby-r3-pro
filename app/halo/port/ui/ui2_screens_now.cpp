// ui2_screens_now.cpp — UI2 Now Playing (17), Queue (16) and their overlays/modes.
// Owner: ui2-screens-now (round 8, claude #711). UI2-SPEC.md v2 sections 2,3,4,5,8,10,11
// (now_playing, now_playing_controls, now_playing_no_cover, lyrics, queue, output_sheet).
#include "ui2_screens.h"
#include "ui2_app.h"
#include "ui2_fonts.h"
#include "ui2_widgets.h"
#include "ui2_soft.h"
#include "ui2_art2.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

// ---------------------------------------------------------------------------
// Layout constants (UI2-SPEC.md v2 tables)
// ---------------------------------------------------------------------------
// Round 13 (UI3-SPEC 7.1): three centred title lines in neutral glass y32..97
// (artist/title/album baselines 51, 70, 88), and the 312 x 290 visible cover
// crop at 24,98 (the 312 cover without its first and last 11 rows).
const int kCoverX = 24, kCoverY = 98, kCoverSize = 312;
const int kCoverCrop = 11, kCoverH = 290;  // visible crop rows 11..300 at y98..387
const int kCoverSrcY0 = kCoverCrop;
const int kPanelY0 = 32, kPanelY1 = 97;
const int kArtistBase = 51, kNpTitleBase = 70, kNpAlbumBase = 88;
// Queue / Song Info headers keep their 44 px panel (y32..75) two-line bases.
const int kTitleBase = 53, kSubBase = 71;
// UI3 7.1: transport touch y 388..436 (120 x 48 each); key signs at y 385.
const int kTransportY0 = 388, kTransportY1 = 436;
const int kIconY = 385, kIconSize = 56;
const int kIconX[3] = {32, 152, 272};
const int kVolY = 436;
// UI3 7.1: controls sheet y98..205 (108 px) + 6 px shadow at 206; lyrics start
// at y98. Seek touch y108..154, five signs touch y154..206.
const int kControlsY0 = 98, kControlsY1 = 206;
const int kControlsFadeMs = 130;
const int kControlsHoldMs = 5000;
const int kOutputSlideMs = 270;
const int kOutputTimeoutMs = 5000;
// Line Out warning dialog over the output sheet (same geometry as app dialogs).
const int kOutConfirmX = 22, kOutConfirmY = 141, kOutConfirmW = 316, kOutConfirmH = 200;
const int kOutConfirmBtnY = 269, kOutConfirmBtnW = 130, kOutConfirmBtnH = 48;
const int kLyricsTopBase = 135, kLyricsLinePitch = 42, kLyricsVisible = 6;
const int kLyricsAnimFrames = 10;
const float kLyricsAnimSec = (float)kLyricsAnimFrames / 60.0f;  // 166.7 ms, quad out
const int kQueueRowsY = 76, kQueueToolbarRowsY = 84, kQueueRowH = 64;
// Long-title marquee (UI2-SPEC section 2): 336 px strip x12..347, hold 2 s,
// slide left at 40 px/s, hold 2 s, jump back. Only text wider than the strip.
const int kMarqX0 = 12, kMarqX1 = 347, kMarqW = 336;
const float kMarqHoldSec = 2.0f;
const float kMarqRate = 40.0f;
// Queue page launch.mode for the in-page Song Info facts view.
const int kQueueModeSongInfo = 5;
const int kInfoY0 = 84, kInfoY1 = 423;
const int kInfoCloseY = 432, kInfoCloseH = 48;

const uint32_t kQueueBg = 0x0B0C0Eu;
const uint32_t kQueueLine = 0x0B0C0Du;

inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float fclampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float quad_out(float u) {
  u = fclampf(u, 0.0f, 1.0f);
  return 1.0f - (1.0f - u) * (1.0f - u);
}
// True when the current Halo band overlaps inclusive rows [y0, y1].
inline bool band_hits(int y0, int y1) {
  const int by0 = hb.y;
  const int by1 = hb.y + hb.rows - 1;
  return !(y1 < by0 || y0 > by1);
}

uint32_t rgb_mix(uint32_t a, uint32_t b, float t) {
  t = fclampf(t, 0.0f, 1.0f);
  int ar = (int)((a >> 16) & 255u), ag = (int)((a >> 8) & 255u), ab = (int)(a & 255u);
  int br = (int)((b >> 16) & 255u), bg = (int)((b >> 8) & 255u), bb = (int)(b & 255u);
  int r = (int)lroundf((float)ar + ((float)br - (float)ar) * t);
  int g = (int)lroundf((float)ag + ((float)bg - (float)ag) * t);
  int bl = (int)lroundf((float)ab + ((float)bb - (float)ab) * t);
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}
// Fixed 4x4 Bayer table (same as ui2_draw.cpp), screen-anchored: the phase
// always comes from the screen x/y of the pixel, never from panel-local rows.
const uint8_t kBayer4[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// 8-bit colour -> RGB565 with screen-anchored ordered dither (round 14 fix):
// t = (2*B+1)*255/32; level5 = (v*31+t)/255, level6 = (v*63+t)/255; clamp.
inline uint16_t pack565_dither(int r, int g, int b, int sx, int sy) {
  r = iclamp(r, 0, 255);
  g = iclamp(g, 0, 255);
  b = iclamp(b, 0, 255);
  const int B = kBayer4[sy & 3][sx & 3];
  const int t = ((2 * B + 1) * 255) / 32;
  int r5 = (r * 31 + t) / 255;
  int g6 = (g * 63 + t) / 255;
  int b5 = (b * 31 + t) / 255;
  if (r5 > 31) r5 = 31;
  if (g6 > 63) g6 = 63;
  if (b5 > 31) b5 = 31;
  return HALO_PX((uint16_t)((r5 << 11) | (g6 << 5) | b5));
}

// Same 5-bit alpha blend as ui2_draw.h (for the controls-sheet fade rows).
inline uint16_t blend565_a(uint16_t d, uint16_t s, int A) {
  if (A <= 0) return d;
  if (A >= 255) return s;
  const int a = (A + 4) >> 3;
  const int dr = (d >> 11) & 31, dg = (d >> 5) & 63, db = d & 31;
  const int sr = (s >> 11) & 31, sg = (s >> 5) & 63, sb = s & 31;
  int r = dr + (((sr - dr) * a + 16) >> 5);
  int g = dg + (((sg - dg) * a + 16) >> 5);
  int b = db + (((sb - db) * a + 16) >> 5);
  if (r < 0) r = 0; else if (r > 31) r = 31;
  if (g < 0) g = 0; else if (g > 63) g = 63;
  if (b < 0) b = 0; else if (b > 31) b = 31;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

// ---------------------------------------------------------------------------
// Module state (fits Ui2Page::priv 1024 bytes)
// ---------------------------------------------------------------------------
struct Marquee {
  bool active = false;   // long text animating (marquee draw path)
  float t = 0.0f;        // seconds into hold/slide/hold cycle
  int offset = 0;        // whole-pixel left shift 0..dist
  int dist = 0;          // width - strip width
  int width = 0;         // measured text width
  uint32_t hash = 0;     // text identity
};

struct NowState {
  bool controls_open = false;
  float controls_anim = 0.0f;
  uint32_t controls_until_ms = 0;
  int controls_arm = 0;        // 1..5 icons, 6 cover hide, 7 cover open

  bool lyrics_open = false;
  bool lyrics_force_loading = false;
  bool lyrics_force_unavailable = false;
  float lyrics_scroll = 0.0f;
  float lyrics_anim_px = 0.0f;
  int lyrics_anim_dir = 0;     // +1 next line, -1 previous line, 0 settled
  float lyrics_anim_u = 0.0f;  // 0..1 progress over kLyricsAnimFrames (quad out)
  float lyrics_scroll_base = 0.0f;
  bool lyrics_drag = false;
  bool lyrics_tap_armed = false;

  bool output_open = false;
  float output_anim = 0.0f;
  int out_arm = 0;             // 0 none, 1..6 row, 20 cancel/footer, 21 above
  bool out_working = false;    // a hui_output switch is in flight
  uint32_t out_wait_until_ms = 0;
  int out_port_pending = 0;    // hui_port being switched to
  int out_selected = 0;        // current option index when opened
  float out_spin_t = 0.0f;
  int out_spin_idx = 0;
  char out_msg[64] = {0};      // failure reason words shown in the sheet header
  bool out_confirm_open = false;  // Line Out warning dialog over the sheet
  int out_confirm_arm = 0;        // 0 none, 1 Cancel, 2 Use Line Out

  bool scrubbing = false;
  bool scrub_fine = false;
  bool scrub_moved = false;
  float scrub_ms = 0.0f;
  float scrub_fine_base = 0.0f;
  float scrub_fine_x0 = 0.0f;
  Ui2SliderDrag scrub_drag{};

  bool vol_drag = false;
  Ui2SliderDrag vol_slider_drag{};
  float vol_frac = 0.0f;

  int arm_transport = 0;       // 1 prev, 2 play, 3 next
  bool transport_holding = false;
  int transport_hold_dir = 0;
  int64_t transport_hold_base = 0;
  float transport_hold_acc = 0.0f;
  int64_t transport_last_seek = -1;

  int arm_speaker = 0;         // 1 left, 2 right
  int arm_cover = 0;

  bool no_cover_forced = false;
  uint32_t last_track_id = 0;
  int last_lyrics_cur = -2;
  int last_lyrics_state = -1;
  int last_lyrics_count = -1;
  uint32_t last_lyrics_track = 0;

  // Queue state
  bool toolbar_open = false;
  bool edit_mode = false;
  int q_arm_tool = 0;          // 1 Clear, 2 Edit/Done
  int pressed_row = -1;
  int menu_row = -1;
  int menu_arm = 0;            // 0 none, 1..6 row, 20 cancel, 21 outside, 22 song head
  char menu_title[128] = {0};
  bool menu_pl_open = false;   // playlist chooser inside the queue menu
  uint32_t menu_pl_handle = 0;
  int menu_pl_count = 0;
  bool menu_pl_ready = false;
  uint32_t menu_song_id = 0;   // queue row song being added to a playlist
  char menu_pl_names[6][40] = {};
  int menu_pl_names_n = 0;
  int delete_arm_row = -1;
  bool delete_pressed = false;
  int grip_row = -1;
  float grip_y0 = 0.0f;
  int grip_to = -1;
  bool pull_ready = false;
  bool force_loading = false;
  int last_list_count = -1;
  int last_top_y = -1;
  int q_count = 0;
  int64_t q_total_ms = 0;
  bool q_summary_valid = false;
  uint32_t q_summary_pb_count = 0xFFFFFFFFu;
  float last_scroll = 0.0f;

  // Long-title marquee state (artist, title and album/subtitle measured
  // separately; fits text stays on the idle-clean centred fade path).
  Marquee artist_m{};
  Marquee title_m{};
  Marquee sub_m{};

  // Song Info facts view scroll/close state (page launch.mode kQueueModeSongInfo).
  int info_scroll = 0;
  int info_max_scroll = 0;
  int info_drag_y0 = 0;
  int info_drag_base = 0;
  bool info_drag = false;
  bool info_close_arm = false;
};
static_assert(sizeof(NowState) <= 1024, "NowState exceeds Ui2Page::priv");

NowState &now_state(Ui2Page &page) {
  page.priv_used = true;
  return *reinterpret_cast<NowState *>(page.priv);
}

// ---------------------------------------------------------------------------
// 312 px exact-size Now Playing cover cache + per-song backdrop (UI3 7.1)
// ---------------------------------------------------------------------------
// Built once per song/art in update/enter/event, never in draw. Draw only blits
// these cached RGB565 arrays band-clipped. The title glass, controls sheet and
// key panel are neutral gradients drawn directly (no cover colour, no per-song
// arrays). The shared 45 x 60 blur field lives in ui2_soft.* (16,200 B there).
//
// Static memory (bytes), round 14 layout:
//   g_np_px        312*312*2  = 194,688  sharp cover, exact size, 1:1 (drawn cropped)
//   g_np_side_px   2*24*290*2 =  27,840  sides + cover shadow (y 98..387)
//   g_np_big_px    360*290*2  = 208,800  lyrics dark (y 98..387) only
// Total module arrays 431,328 B (was 561,288 B; title/ctrl 113,760 B gone).
uint16_t g_np_px[kCoverSize * kCoverSize];
uint16_t g_np_side_px[2][24 * kCoverH];
uint16_t g_np_big_px[360 * kCoverH];

bool g_np_valid = false;
bool g_np_show_cover = false;
uint32_t g_np_art = 0;
int g_np_src_px = 0;

// Media (sides + lyrics dark) state built together with the shared soft field.
bool g_np_media_valid = false;
bool g_np_media_default = false;
uint32_t g_np_media_art = 0;
int g_np_big_kind = 0;  // 0 none, 2 lyrics dark (y 98..387)
bool g_np_probe = true;

// Round 11 cover request state. g_np_art is the desired art for the current
// track; g_np_disp_art is the art whose pixels/panels are actually displayed
// (they differ while a new song's 312 cover is pending and the old cover stays
// up). g_np_wait_mask holds px levels requested and still pending for g_np_art
// (1 = 312, 2 = 240, 4 = 360). Ready events are remembered per art so a probe
// only calls hui_art for a level the provider says is ready (or cleared).
uint32_t g_np_disp_art = 0;
uint32_t g_np_wait_art = 0;
uint8_t g_np_wait_mask = 0;
const uint8_t kPxBit312 = 1u, kPxBit240 = 2u, kPxBit360 = 4u;
const int kReadySlots = 4;
uint32_t g_np_ready_art[kReadySlots] = {};
uint8_t g_np_ready_mask[kReadySlots] = {};
uint32_t g_np_fail_art[kReadySlots] = {};
uint8_t g_np_fail_mask[kReadySlots] = {};
int g_np_ready_next = 0;

inline uint8_t np_px_bit(int px) {
  return px == 312 ? kPxBit312 : px == 240 ? kPxBit240 : px == 360 ? kPxBit360 : 0u;
}
void np_note_art_ready(uint32_t art, int px) {
  const uint8_t bit = np_px_bit(px);
  if (!art || !bit) return;
  for (int i = 0; i < kReadySlots; i++) {
    if (g_np_ready_art[i] == art) {
      g_np_ready_mask[i] |= bit;
      return;
    }
  }
  for (int i = 0; i < kReadySlots; i++) {
    if (g_np_ready_art[i] == 0) {
      g_np_ready_art[i] = art;
      g_np_ready_mask[i] = bit;
      return;
    }
  }
  g_np_ready_art[g_np_ready_next] = art;
  g_np_ready_mask[g_np_ready_next] = bit;
  g_np_ready_next = (g_np_ready_next + 1) % kReadySlots;
}
uint8_t np_ready_bits(uint32_t art) {
  if (!art) return 0;
  for (int i = 0; i < kReadySlots; i++)
    if (g_np_ready_art[i] == art) return g_np_ready_mask[i];
  return 0;
}
void np_clear_ready(uint32_t art, uint8_t bits) {
  if (!art) return;
  for (int i = 0; i < kReadySlots; i++) {
    if (g_np_ready_art[i] != art) continue;
    if (bits == 0) {
      g_np_ready_art[i] = 0;
      g_np_ready_mask[i] = 0;
    } else {
      g_np_ready_mask[i] &= (uint8_t)~bits;
      if (g_np_ready_mask[i] == 0) g_np_ready_art[i] = 0;
    }
    return;
  }
}
void np_clear_all_ready() {
  for (int i = 0; i < kReadySlots; i++) {
    g_np_ready_art[i] = 0;
    g_np_ready_mask[i] = 0;
    g_np_fail_art[i] = 0;
    g_np_fail_mask[i] = 0;
  }
  g_np_ready_next = 0;
}
void np_note_art_fail(uint32_t art, uint8_t bits) {
  if (!art || !bits) return;
  for (int i = 0; i < kReadySlots; i++) {
    if (g_np_fail_art[i] == art) {
      g_np_fail_mask[i] |= bits;
      return;
    }
  }
  for (int i = 0; i < kReadySlots; i++) {
    if (g_np_fail_art[i] == 0) {
      g_np_fail_art[i] = art;
      g_np_fail_mask[i] = bits;
      return;
    }
  }
  g_np_fail_art[g_np_ready_next] = art;
  g_np_fail_mask[g_np_ready_next] = bits;
  g_np_ready_next = (g_np_ready_next + 1) % kReadySlots;
}
uint8_t np_fail_bits(uint32_t art) {
  if (!art) return 0;
  for (int i = 0; i < kReadySlots; i++)
    if (g_np_fail_art[i] == art) return g_np_fail_mask[i];
  return 0;
}
void np_clear_fail(uint32_t art, uint8_t bits) {
  if (!art) return;
  for (int i = 0; i < kReadySlots; i++) {
    if (g_np_fail_art[i] != art) continue;
    if (bits == 0) {
      g_np_fail_art[i] = 0;
      g_np_fail_mask[i] = 0;
    } else {
      g_np_fail_mask[i] &= (uint8_t)~bits;
      if (g_np_fail_mask[i] == 0) g_np_fail_art[i] = 0;
    }
    return;
  }
}
void np_wait_set(uint8_t bit) {
  g_np_wait_art = g_np_art;
  g_np_wait_mask |= bit;
}
void np_wait_clear(uint8_t bits) {
  g_np_wait_mask &= (uint8_t)~bits;
  if (g_np_wait_mask == 0) g_np_wait_art = 0;
}

// Side strips (x0..23 and x336..359, y98..387) from the shared soft field with
// the soft cover shadow (same falloff as before). Built once per song/art.
void build_side_panels() {
  const uint8_t *fld = ui2_soft_current_field();
  int fac[25];
  for (int d = 1; d <= 24; d++) {
    const float a = 0.62f * expf(-(float)d / 5.5f);
    int f = (int)lroundf((1.0f - a) * 256.0f);
    fac[d] = iclamp(f, 0, 256);
  }
  int rr[360], gg[360], bb[360];
  for (int y = kCoverY; y < kCoverY + kCoverH; y++) {
    ui2_soft_row(fld, y, rr, gg, bb);
    const int dy = (y - kCoverY) * 24;
    for (int ix = 0; ix < 24; ix++) {
      const int fl = fac[24 - ix];
      int r = (rr[ix] * fl + 128) >> 8;
      int g = (gg[ix] * fl + 128) >> 8;
      int b = (bb[ix] * fl + 128) >> 8;
      g_np_side_px[0][dy + ix] = pack565_dither(r, g, b, ix, y);
      const int fr = fac[ix + 1];
      r = (rr[336 + ix] * fr + 128) >> 8;
      g = (gg[336 + ix] * fr + 128) >> 8;
      b = (bb[336 + ix] * fr + 128) >> 8;
      g_np_side_px[1][dy + ix] = pack565_dither(r, g, b, 336 + ix, y);
    }
  }
}

// Lyrics dark: shared soft field * 0.62 over the whole cover region.
void build_dark_panel() {
  const uint8_t *fld = ui2_soft_current_field();
  int rr[360], gg[360], bb[360];
  for (int y = kCoverY; y < kCoverY + kCoverH; y++) {
    ui2_soft_row(fld, y, rr, gg, bb);
    uint16_t *d = g_np_big_px + (y - kCoverY) * 360;
    for (int x = 0; x < 360; x++) {
      d[x] = pack565_dither((rr[x] * 158 + 127) / 255, (gg[x] * 158 + 127) / 255,
                            (bb[x] * 158 + 127) / 255, x, y);
    }
  }
}

// Build the shared soft field from a full square cover (312 here) and the side
// strips that depend on it. Default record media is stored under art 0 so the
// lock page never sees the default colours as the song's own field.
bool build_np_media(uint32_t art, bool is_default, const uint16_t *cover, int px) {
  if (!ui2_soft_build(is_default ? 0u : art, cover, px)) return false;
  build_side_panels();
  g_np_big_kind = 0;
  g_np_media_valid = true;
  g_np_media_default = is_default;
  g_np_media_art = art;
  return true;
}

bool decode_default_cover() {
  const Ui2Pic *p = ui2_app_pic("cover_312");
  if (!p || p->w != kCoverSize || p->h != kCoverSize || !p->row_off || !p->runs || !p->px)
    return false;
  memset(g_np_px, 0, sizeof(g_np_px));
  for (int y = 0; y < kCoverSize; y++) {
    uint16_t *drow = g_np_px + y * kCoverSize;
    const uint32_t a = p->row_off[y], b = p->row_off[y + 1];
    for (uint32_t ri = a; ri < b; ri++) {
      const Ui2Run &r = p->runs[ri];
      int x0 = r.x;
      int len = r.len;
      if (x0 < 0) { len += x0; x0 = 0; }
      if (len <= 0 || x0 >= kCoverSize) continue;
      if (x0 + len > kCoverSize) len = kCoverSize - x0;
      for (int j = 0; j < len; j++) drow[x0 + j] = p->px[r.px + j];
    }
  }
  return true;
}

// Default record placeholder media (art key tracks which song waits on it).
// The shared soft field is built under art 0 so the lock page never mistakes
// the default record for the song's own cover.
bool ensure_default_media(uint32_t art_key) {
  if (g_np_media_valid && g_np_media_default && g_np_media_art == art_key) return false;
  if (!decode_default_cover()) {
    g_np_media_valid = false;
    g_np_media_default = false;
    g_np_big_kind = 0;
    return false;
  }
  build_np_media(art_key, true, g_np_px, kCoverSize);
  return true;
}

// Lyrics dark panel built once per media/art from the shared soft field.
bool ensure_np_dark() {
  if (!g_np_media_valid) return false;
  if (g_np_big_kind == 2) return false;
  if (!ui2_soft_current_field()) return false;
  build_dark_panel();
  g_np_big_kind = 2;
  return true;
}

// Startup / first song placeholder while 312 is arriving: enlarge the ready
// 64 px cover into g_np_px once (bilinear, screen-anchored Bayer at the crop's
// screen origin 24, 87). A real 240/312/360 cover replaces it later.
bool np_show_cover64(Ui2App &app, uint32_t art, bool &changed) {
  if (!art) return false;
  if (g_np_valid && g_np_show_cover && g_np_disp_art == art && g_np_src_px == 64 &&
      g_np_media_valid && !g_np_media_default && g_np_media_art == art)
    return true;
  const uint16_t *src = ui2_cover_get(app, art, 64);
  if (!src) return false;
  ui2_cover64_scale(src, g_np_px, kCoverSize, kCoverX, kCoverY - kCoverCrop);
  g_np_src_px = 64;
  g_np_valid = true;
  g_np_show_cover = true;
  g_np_disp_art = art;
  build_np_media(art, false, g_np_px, kCoverSize);
  changed = true;
  return true;
}

// Store a fetched cover (312 exact, or 240/360 stretched once) and rebuild the
// shared field and side strips. 312 always replaces 240/360; lower sizes never
// downgrade an already displayed cover for the same art, except the 64 px
// startup placeholder which any real cover replaces.
void np_store_cover(uint32_t art, int kind, const uint16_t *src, bool &changed) {
  np_clear_fail(art, 0);
  if (g_np_valid && g_np_show_cover && g_np_disp_art == art) {
    if (g_np_src_px != 64 && (g_np_src_px == 312 || kind != 312)) {
      if (!(g_np_media_valid && !g_np_media_default && g_np_media_art == art)) {
        if (build_np_media(art, false, g_np_px, kCoverSize)) changed = true;
      }
      return;
    }
  }
  const int n = kCoverSize;
  if (kind == 312) {
    memcpy(g_np_px, src, (size_t)n * n * sizeof(uint16_t));
  } else {
    const int sw = kind;
    for (int y = 0; y < n; y++) {
      const int sy = imin(sw - 1, (y * sw) / n);
      for (int x = 0; x < n; x++) {
        const int sx = imin(sw - 1, (x * sw) / n);
        g_np_px[y * n + x] = src[sy * sw + sx];
      }
    }
  }
  g_np_src_px = kind;
  g_np_valid = true;
  g_np_show_cover = true;
  g_np_disp_art = art;
  build_np_media(art, false, g_np_px, kCoverSize);
  changed = true;
}

// Still waiting for art: keep a displayed old cover up if there is one,
// otherwise show the default-record placeholder media.
void np_wait_placeholder(uint32_t art, bool old_cover_up, bool &changed) {
  if (old_cover_up) return;
  const bool had = g_np_valid || g_np_show_cover || g_np_disp_art != 0;
  g_np_valid = false;
  g_np_show_cover = false;
  g_np_disp_art = 0;
  if (had) changed = true;
  if (ensure_default_media(art)) changed = true;
}

// No size available any more: drop a stale cover and use the default record.
// A 64 px placeholder for this art is a real cover: keep it.
void np_fail_to_default(uint32_t art, bool &changed) {
  if (g_np_valid && g_np_show_cover && g_np_src_px == 64 && g_np_disp_art == art) return;
  const bool had = g_np_valid || g_np_show_cover || g_np_disp_art != 0;
  g_np_valid = false;
  g_np_show_cover = false;
  g_np_disp_art = 0;
  if (had) changed = true;
  if (ensure_default_media(art)) changed = true;
}

// Build the 312 x 312 cover and its backdrop panels once per song/art from the
// best available source: native 312 first, then 240, then 360; never
// live-scaled. No-track clears them; no-cover uses the default record blur.
// Round 11: always ask 312 first. On a song/art change with an old cover still
// displayed, keep its pixels/panels up while 312 is pending (no 240/360
// request, no per-frame hui_art) and rebuild once when 312 arrives. Only when
// 312 is not pending (failed/unavailable) fall back 240 then 360; on startup
// with no old cover, request 240 as a placeholder fallback while 312 decodes,
// then upgrade to 312 once. Late HUI_EV_ART sets g_np_probe/ready bits.
bool ensure_np_cover(Ui2App &app, bool no_cover_forced) {
  bool changed = false;
  // no_cover_forced also covers an external live source with no local track:
  // build the default-record panels (now_playing_no_cover) instead of clearing.
  if (!app.has_track && !no_cover_forced) {
    const bool had = g_np_valid || g_np_show_cover || g_np_art != 0 || g_np_disp_art != 0 ||
                     g_np_media_valid || g_np_big_kind != 0 || g_np_wait_mask != 0 ||
                     ui2_soft_art() != 0;
    g_np_valid = false;
    g_np_show_cover = false;
    g_np_art = 0;
    g_np_disp_art = 0;
    g_np_src_px = 0;
    g_np_media_valid = false;
    g_np_media_default = false;
    g_np_media_art = 0;
    g_np_big_kind = 0;
    g_np_wait_art = 0;
    g_np_wait_mask = 0;
    ui2_soft_clear();
    np_clear_all_ready();
    g_np_probe = true;
    return had;
  }
  const uint32_t art = (no_cover_forced || !app.has_track) ? 0 : app.tr.art;
  if (art == 0) {
    bool had = g_np_valid || g_np_show_cover || g_np_art != 0 || g_np_disp_art != 0 ||
               (g_np_media_valid && !g_np_media_default) || g_np_wait_mask != 0;
    g_np_valid = false;
    g_np_show_cover = false;
    g_np_art = 0;
    g_np_disp_art = 0;
    g_np_src_px = 0;
    g_np_wait_art = 0;
    g_np_wait_mask = 0;
    np_clear_all_ready();
    if (ensure_default_media(0)) had = true;
    g_np_probe = false;
    return had;
  }
  if (g_np_art != art) {
    if (g_np_valid || g_np_show_cover) changed = true;
    if (g_np_art) {
      np_clear_ready(g_np_art, 0);
      np_clear_fail(g_np_art, 0);
    }
    g_np_art = art;
    g_np_wait_art = 0;
    g_np_wait_mask = 0;
    g_np_probe = true;
  }
  bool old_cover_up = g_np_valid && g_np_show_cover && g_np_disp_art != 0;

  if (g_np_wait_mask && g_np_wait_art != art) {
    g_np_wait_mask = 0;
    g_np_wait_art = 0;
  }
  uint8_t fail = np_fail_bits(art);
  if (g_np_wait_mask && (g_np_wait_mask & fail)) {
    // A failed art event for the current art: stop waiting on that size even
    // if the wrapper still reports it pending, and fall back instead.
    np_wait_clear(g_np_wait_mask & fail);
    g_np_probe = true;
  }
  if (g_np_wait_mask) {
    uint8_t cleared = 0;
    if ((g_np_wait_mask & kPxBit312) && !hui_art_pending(art, 312)) cleared |= kPxBit312;
    if ((g_np_wait_mask & kPxBit240) && !hui_art_pending(art, 240)) cleared |= kPxBit240;
    if ((g_np_wait_mask & kPxBit360) && !hui_art_pending(art, 360)) cleared |= kPxBit360;
    if (cleared) {
      g_np_probe = true;
    } else if (!g_np_probe) {
      // Everything requested is still decoding and no event arrived: keep the
      // current cover up without calling hui_art again.
      return changed;
    }
  }
  if (!g_np_probe) {
    if (g_np_valid && g_np_show_cover && g_np_disp_art == art && g_np_media_valid &&
        !g_np_media_default && g_np_media_art == art)
      return changed;
    if (!g_np_valid && !g_np_show_cover && g_np_media_valid && g_np_media_default &&
        g_np_media_art == art)
      return changed;
    g_np_probe = true;
  }
  g_np_probe = false;
  const uint8_t ready = np_ready_bits(art);

  // No old cover up: while 312 (or the fallbacks) is still arriving show the
  // ready 64 px cover enlarged once instead of flashing the default record.
  if (!old_cover_up && np_show_cover64(app, art, changed)) old_cover_up = true;

  // 312 first, always. Skip the call while already waiting on 312 unless the
  // provider cleared it or an event says 312 arrived; a failed event lets the
  // 240/360 fallback run instead of asking 312 again.
  bool try312 = false;
  if (ready & kPxBit312) {
    try312 = true;
    np_clear_fail(art, kPxBit312);
  } else if (fail & kPxBit312) {
    try312 = false;
  } else if (!(g_np_wait_mask & kPxBit312)) {
    try312 = g_np_wait_mask == 0;
  } else if (!hui_art_pending(art, 312)) {
    try312 = true;
  }
  const bool tried312 = try312;
  if (try312) {
    const uint16_t *src = ui2_cover_get(app, art, 312);
    np_clear_ready(art, kPxBit312);
    if (src) {
      np_store_cover(art, 312, src, changed);
      g_np_wait_mask = 0;
      g_np_wait_art = 0;
      np_clear_ready(art, 0);
      return changed;
    }
    if (hui_art_pending(art, 312)) {
      np_wait_set(kPxBit312);
      if (old_cover_up) return changed;
      // No old cover (startup/first song): fall through to the 240 fallback.
    } else {
      np_wait_clear(kPxBit312);
    }
  }
  const bool pending312 = (g_np_wait_mask & kPxBit312) != 0;
  if (pending312 && old_cover_up) return changed;
  if (pending312 && !tried312) {
    // No old cover and 312 still pending: only touch a fallback size that was
    // already requested (ready event or pending cleared); do not re-request.
    const bool fb_wait = (g_np_wait_mask & (kPxBit240 | kPxBit360)) != 0;
    const bool fb_ready = (ready & (kPxBit240 | kPxBit360)) != 0;
    if (!fb_wait && !fb_ready) {
      np_wait_placeholder(art, old_cover_up, changed);
      return changed;
    }
  }

  // 240 fallback: only used when 312 is not pending, or on startup while 312
  // decodes so a cover can appear early; 312 still upgrades it once later.
  const bool skip240 = (fail & kPxBit240) && !(ready & kPxBit240);
  if (!skip240) {
    if (ready & kPxBit240) np_clear_fail(art, kPxBit240);
    if (g_np_wait_mask & kPxBit240) {
      if ((ready & kPxBit240) || !hui_art_pending(art, 240)) {
        const uint16_t *src = ui2_cover_get(app, art, 240);
        np_clear_ready(art, kPxBit240);
        if (src) {
          np_store_cover(art, 240, src, changed);
          np_wait_clear(kPxBit240 | kPxBit360);
          np_clear_ready(art, kPxBit360);
          return changed;
        }
        if (hui_art_pending(art, 240)) {
          np_wait_set(kPxBit240);
          np_wait_placeholder(art, old_cover_up, changed);
          return changed;
        }
        np_wait_clear(kPxBit240);
      } else {
        np_wait_placeholder(art, old_cover_up, changed);
        return changed;
      }
    } else if (!(g_np_wait_mask & kPxBit360)) {
      const uint16_t *src = ui2_cover_get(app, art, 240);
      if (src) {
        np_store_cover(art, 240, src, changed);
        np_wait_clear(kPxBit240 | kPxBit360);
        np_clear_ready(art, kPxBit240 | kPxBit360);
        return changed;
      }
      np_clear_ready(art, kPxBit240);
      if (hui_art_pending(art, 240)) {
        np_wait_set(kPxBit240);
        np_wait_placeholder(art, old_cover_up, changed);
        return changed;
      }
      np_wait_clear(kPxBit240);
    }
  }

  // 360 fallback (only when 240 is not pending, as before).
  const bool skip360 = (fail & kPxBit360) && !(ready & kPxBit360);
  if (!skip360) {
    if (ready & kPxBit360) np_clear_fail(art, kPxBit360);
    if (g_np_wait_mask & kPxBit360) {
      if ((ready & kPxBit360) || !hui_art_pending(art, 360)) {
        const uint16_t *src = ui2_cover_get(app, art, 360);
        np_clear_ready(art, kPxBit360);
        if (src) {
          np_store_cover(art, 360, src, changed);
          np_wait_clear(kPxBit360);
          return changed;
        }
        if (hui_art_pending(art, 360)) {
          np_wait_set(kPxBit360);
          np_wait_placeholder(art, old_cover_up, changed);
          return changed;
        }
        np_wait_clear(kPxBit360);
      } else {
        np_wait_placeholder(art, old_cover_up, changed);
        return changed;
      }
    } else {
      const uint16_t *src = ui2_cover_get(app, art, 360);
      if (src) {
        np_store_cover(art, 360, src, changed);
        np_wait_clear(kPxBit360);
        np_clear_ready(art, kPxBit360);
        return changed;
      }
      np_clear_ready(art, kPxBit360);
      if (hui_art_pending(art, 360)) {
        np_wait_set(kPxBit360);
        np_wait_placeholder(art, old_cover_up, changed);
        return changed;
      }
      np_wait_clear(kPxBit360);
    }
  }

  np_fail_to_default(art, changed);
  return changed;
}

// Band-clipped raw RGB565 copy (native host order; HALO_PX is identity).
void blit565_band(const uint16_t *src, int sw, int sh, int dx, int dy, int clip_y0, int clip_y1) {
  if (!src || sw <= 0 || sh <= 0) return;
  const int y0 = imax(hb.y, imax(clip_y0, dy));
  const int y1 = imin(hb.y + hb.rows - 1, imin(clip_y1, dy + sh - 1));
  const int x0 = imax(hb.x0, imax(0, dx));
  const int x1 = imin(hb.x1, imin(HALO_W - 1, dx + sw - 1));
  if (y0 > y1 || x0 > x1) return;
  for (int y = y0; y <= y1; y++) {
    const uint16_t *srow = src + (size_t)(y - dy) * sw + (x0 - dx);
    uint16_t *drow = halo_row(y);
    for (int x = x0; x <= x1; x++) drow[x] = srow[x - x0];
  }
}

void copy_str_local(char *dst, size_t n, const char *src) {
  if (!n) return;
  if (!src) src = "";
  size_t i = 0;
  for (; i + 1 < n && src[i]; i++) dst[i] = src[i];
  dst[i] = 0;
}

// ---------------------------------------------------------------------------
// External source (AirPlay / DLNA / USB DAC) helpers.  Reads only the app
// snapshot (app.live / app.pb); no data-layer calls in draw or update.
// ---------------------------------------------------------------------------
bool np_live_on(const Ui2App &app) {
  return app.live.kind != HUI_LIVE_NONE || app.pb.live != HUI_LIVE_NONE;
}

uint8_t np_live_kind(const Ui2App &app) {
  return app.live.kind != HUI_LIVE_NONE ? app.live.kind : (uint8_t)app.pb.live;
}

const char *np_live_name(const Ui2App &app) {
  const char *name = hui_live_source_name(np_live_kind(app));
  return (name && name[0]) ? name : "Source";
}

bool np_live_playing(const Ui2App &app) {
  if (app.live.kind != HUI_LIVE_NONE) return app.live.playing != 0;
  return app.pb.state == HUI_ENG_PLAYING;
}

bool np_transport_active(const Ui2App &app, int act) {
  if (!np_live_on(app)) return true;
  if (app.live.kind == HUI_LIVE_NONE) return false;
  if (act == 1) return app.live.can_prev != 0;
  if (act == 2) return app.live.can_pause != 0;
  if (act == 3) return app.live.can_next != 0;
  return false;
}

int64_t np_duration_ms(const Ui2App &app) {
  if (np_live_on(app)) return app.live.duration_ms;
  return app.pb.duration_ms > 0 ? app.pb.duration_ms : (int64_t)app.tr.duration_ms;
}

int64_t np_position_ms(const Ui2App &app) {
  if (np_live_on(app)) return app.live.position_ms;
  return app.pb.position_ms;
}

void np_title_text(const Ui2App &app, char *out, size_t n) {
  if (!out || !n) return;
  if (np_live_on(app)) {
    copy_str_local(out, n, np_live_name(app));
    return;
  }
  copy_str_local(out, n, app.tr.title[0] ? app.tr.title : "Unknown Title");
}

void np_subtitle(const Ui2App &app, char *out, size_t n) {
  if (!out || !n) return;
  out[0] = 0;
  if (np_live_on(app)) {
    const hui_live_info &L = app.live;
    if (L.kind == HUI_LIVE_NONE) {
      copy_str_local(out, n, np_live_playing(app) ? "Playing" : "Paused");
    } else if (L.artist[0] && L.title[0]) {
      snprintf(out, n, "%s – %s", L.artist, L.title);
    } else if (L.title[0]) {
      copy_str_local(out, n, L.title);
    } else if (L.artist[0]) {
      copy_str_local(out, n, L.artist);
    } else if (L.format[0]) {
      copy_str_local(out, n, L.format);
    } else {
      copy_str_local(out, n, L.playing ? "Playing" : "Paused");
    }
    return;
  }
  if (!app.has_track) return;
  const char *artist = app.tr.artist;
  const char *album = app.tr.album;
  if (artist[0] && album[0]) {
    snprintf(out, n, "%s – %s", artist, album);
  } else if (artist[0]) {
    copy_str_local(out, n, artist);
  } else if (album[0]) {
    copy_str_local(out, n, album);
  } else {
    copy_str_local(out, n, "Unknown Artist");
  }
}

// Round 13 three-line Now Playing text: artist (line 1, np_sub), title (line 2,
// np_title), album (line 3, np_sub).  Missing artist/album leave their line
// empty but keep the title on line 2 so the panel does not jump.  External
// sources keep the round 12 mapping: line 2 is the source name (hui_live_source_name)
// and line 3 is the combined metadata/format/playing-paused subtitle; line 1 is
// empty.  No data-layer calls: reads only app.tr / app.pb / app.live snapshots.
void np_build_lines(const Ui2App &app, char *l1, size_t n1, char *l2, size_t n2, char *l3,
                    size_t n3) {
  if (l1 && n1) l1[0] = 0;
  if (l2 && n2) l2[0] = 0;
  if (l3 && n3) l3[0] = 0;
  if (np_live_on(app)) {
    np_title_text(app, l2, n2);
    np_subtitle(app, l3, n3);
    return;
  }
  if (!app.has_track) {
    const bool loading = app.pb.state == HUI_ENG_LOADING || app.track_id != 0;
    copy_str_local(l2, n2, loading ? "Loading..." : "Nothing playing");
    copy_str_local(l3, n3, loading ? "Opening track" : "Tap play to start");
    return;
  }
  copy_str_local(l1, n1, app.tr.artist);
  copy_str_local(l2, n2, app.tr.title[0] ? app.tr.title : "Unknown Title");
  copy_str_local(l3, n3, app.tr.album);
}

// ---------------------------------------------------------------------------
// Long-title marquee (UI2-SPEC section 2).  Text that fits stays the existing
// centered fade path with no timer/dirty state; only overflowing title/sub use
// the strip.  Offsets are whole pixels and freeze while a finger is down.
// ---------------------------------------------------------------------------
uint32_t np_str_hash(const char *s) {
  uint32_t h = 2166136261u;
  if (!s) return h;
  while (*s) {
    h ^= (uint8_t)*s++;
    h *= 16777619u;
  }
  return h;
}

void np_marquee_line(Marquee &m, const char *text, Ui2TextStyle st, bool titles_real,
                     bool finger_down, float dt, bool &dirty) {
  if (!titles_real || !text || !text[0]) {
    if (m.active || m.offset != 0) {
      m = Marquee{};
      dirty = true;
    }
    return;
  }
  const int w = ui2_text_style_width(st, text);
  const uint32_t h = np_str_hash(text);
  const bool over = w > kMarqW;
  if (!over) {
    // Text fits: drop any marquee state; one dirty frame only when it was
    // animating/drawn as a marquee before, otherwise this is a no-op.
    if (m.active || m.offset != 0) {
      m = Marquee{};
      dirty = true;
    }
    return;
  }
  const int dist = w - kMarqW;
  if (!m.active || m.hash != h || m.width != w || m.dist != dist) {
    const bool changed = !m.active || m.hash != h || m.width != w || m.dist != dist ||
                         m.offset != 0;
    m.active = true;
    m.t = 0.0f;
    m.offset = 0;
    m.width = w;
    m.hash = h;
    m.dist = dist;
    if (changed) dirty = true;
    return;
  }
  if (finger_down || dt <= 0.0f) return;
  const float slide_sec = (float)m.dist / kMarqRate;
  const float cycle = kMarqHoldSec + slide_sec + kMarqHoldSec;
  float t = m.t + dt;
  if (t >= cycle) t -= cycle;
  if (t < 0.0f) t = 0.0f;
  m.t = t;
  int off;
  if (t < kMarqHoldSec - 1e-4f) {
    off = 0;
  } else if (t < kMarqHoldSec + slide_sec - 1e-4f) {
    off = (int)floorf((t - kMarqHoldSec) * kMarqRate + 1e-3f);
  } else {
    off = m.dist;
  }
  if (off < 0) off = 0;
  if (off > m.dist) off = m.dist;
  if (off != m.offset) {
    m.offset = off;
    dirty = true;
  }
}

void np_sync_marquee(const Ui2App &app, NowState &st, bool finger_down, float dt, bool &dirty) {
  const bool titles = np_live_on(app) || app.has_track;
  char l1[128], l2[128], l3[320];
  l1[0] = l2[0] = l3[0] = 0;
  if (titles) np_build_lines(app, l1, sizeof(l1), l2, sizeof(l2), l3, sizeof(l3));
  np_marquee_line(st.artist_m, l1, UI2_TS_NP_SUB, titles, finger_down, dt, dirty);
  np_marquee_line(st.title_m, l2, UI2_TS_NP_TITLE, titles, finger_down, dt, dirty);
  np_marquee_line(st.sub_m, l3, UI2_TS_NP_SUB, titles, finger_down, dt, dirty);
}

// ---------------------------------------------------------------------------
// Shared drawing helpers
// ---------------------------------------------------------------------------
struct VStop {
  int y;
  uint32_t rgb;
};

// Piecewise-linear vertical colour stops (UI3 7.1 exact scratch numbers), one
// whole screen row at a time, clipped to the current Halo band. alpha < 255
// blends the row over what is already there (controls sheet fade).
void draw_vstops_a(int x0, int x1, int y0, int y1, const VStop *stops, int n, int alpha) {
  if (!stops || n <= 0 || alpha <= 0) return;
  const int by0 = imax(hb.y, imax(y0, 0));
  const int by1 = imin(hb.y + hb.rows - 1, imin(y1, HALO_H - 1));
  const int bx0 = imax(hb.x0, imax(x0, 0));
  const int bx1 = imin(hb.x1, imin(x1, HALO_W - 1));
  if (by0 > by1 || bx0 > bx1) return;
  for (int y = by0; y <= by1; y++) {
    uint32_t rgb;
    if (y <= stops[0].y) {
      rgb = stops[0].rgb;
    } else if (y >= stops[n - 1].y) {
      rgb = stops[n - 1].rgb;
    } else {
      rgb = stops[n - 1].rgb;
      for (int i = 0; i + 1 < n; i++) {
        if (y >= stops[i].y && y <= stops[i + 1].y) {
          if (stops[i + 1].y == stops[i].y) {
            rgb = stops[i].rgb;
          } else {
            const float t = (float)(y - stops[i].y) / (float)(stops[i + 1].y - stops[i].y);
            rgb = rgb_mix(stops[i].rgb, stops[i + 1].rgb, t);
          }
          break;
        }
      }
    }
    const int r = (int)((rgb >> 16) & 255u);
    const int g = (int)((rgb >> 8) & 255u);
    const int b = (int)(rgb & 255u);
    // Ordered dither repeats every 4 screen columns; phase comes from screen x.
    uint16_t col[4];
    for (int i = 0; i < 4; i++) col[i] = pack565_dither(r, g, b, i, y);
    uint16_t *row = halo_row(y);
    if (alpha >= 255) {
      for (int x = bx0; x <= bx1; x++) row[x] = col[x & 3];
    } else {
      for (int x = bx0; x <= bx1; x++) row[x] = blend565_a(row[x], col[x & 3], alpha);
    }
  }
}

// Neutral glass title panel (UI3 7.1): y32 line 3F3F3F, y33..97 343434 -> 2A2A2A.
// Queue / Song Info headers use the same stops clipped to y32..75.
const VStop kTitleStops[3] = {{32, 0x3F3F3Fu}, {33, 0x343434u}, {97, 0x2A2A2Au}};
void draw_np_title_glass(int y0 = 32, int y1 = 97) {
  draw_vstops_a(0, 359, y0, y1, kTitleStops, 3, 255);
}

// Neutral key panel (UI3 7.1): 388 4B4B4B, 389 3F3F3F -> 408 333333 ->
// 439 2C2C2C, 440..479 flat 272727, plus grooves at x119 and x240 y392..436.
const VStop kKeyStops[6] = {{388, 0x4B4B4Bu}, {389, 0x3F3F3Fu}, {408, 0x333333u},
                            {439, 0x2C2C2Cu}, {440, 0x272727u}, {479, 0x272727u}};
void draw_np_key_panel() {
  draw_vstops_a(0, 359, 388, 479, kKeyStops, 6, 255);
  if (!band_hits(392, 436)) return;
  static const int kGrooves[2] = {119, 240};
  for (int i = 0; i < 2; i++) {
    const int gx = kGrooves[i];
    ui2_fill(gx, 392, gx, 436, 0x171717u);
    ui2_fill(gx + 1, 392, gx + 1, 436, 0x3A3A3Au);
  }
}

// Draw the 312 cover cropped to its visible 312 x 290 rows (11..300) at 24,98.
void draw_np_cover(Ui2App &app, bool with_cover) {
  (void)app;
  if (with_cover) {
    blit565_band(g_np_px + kCoverSrcY0 * kCoverSize, kCoverSize, kCoverH, kCoverX, kCoverY,
                 kCoverY, kCoverY + kCoverH - 1);
  } else if (!ui2_crop_draw("cover_312", 0, kCoverSrcY0, kCoverSize, kCoverH, kCoverX, kCoverY)) {
    ui2_gradient_v(kCoverX, kCoverY, kCoverX + kCoverSize - 1, kCoverY + kCoverH - 1, 0x3A3E45,
                   0x111316);
  }
  // 1 px dark edge round the sharp cover (song_art() d == 0, 30% black).
  ui2_fill_alpha(kCoverX, kCoverY, kCoverX + kCoverSize - 1, kCoverY, 0x000000, 77);
  ui2_fill_alpha(kCoverX, kCoverY + kCoverH - 1, kCoverX + kCoverSize - 1,
                 kCoverY + kCoverH - 1, 0x000000, 77);
  ui2_fill_alpha(kCoverX, kCoverY + 1, kCoverX, kCoverY + kCoverH - 2, 0x000000, 77);
  ui2_fill_alpha(kCoverX + kCoverSize - 1, kCoverY + 1, kCoverX + kCoverSize - 1,
                 kCoverY + kCoverH - 2, 0x000000, 77);
}

// Raw 64 px cover for Queue rows; falls back to the shipped default record.
void draw_cover64(Ui2App &app, uint32_t art, int x, int y) {
  const uint16_t *src = art ? ui2_cover_get(app, art, 64) : nullptr;
  if (src) {
    blit565_band(src, 64, 64, x, y, y, y + 63);
  } else if (!ui2_pic_draw_name("cover_64", x, y)) {
    ui2_fill(x, y, x + 63, y + 63, 0x30343A);
  }
}

void draw_scrubber_alpha(float frac, int alpha) {
  if (alpha <= 0) return;
  ui2_slider_draw_a(ui2_slider_scrub(), frac, alpha);
}

bool make_time_strings(const Ui2App &app, const NowState &st, char *elapsed, size_t ne,
                       char *remaining, size_t nr, float *out_frac) {
  (void)ne;
  (void)nr;
  const int64_t dur_ms = np_duration_ms(app);
  int64_t pos_ms = st.scrubbing ? (int64_t)lroundf(st.scrub_ms) : np_position_ms(app);
  if (pos_ms < 0) pos_ms = 0;
  if (dur_ms > 0 && pos_ms > dur_ms) pos_ms = dur_ms;
  int esec = (int)(pos_ms / 1000);
  int dsec = dur_ms > 0 ? (int)(dur_ms / 1000) : 0;
  if (esec < 0) esec = 0;
  if (esec > dsec && dur_ms > 0) esec = dsec;
  ui2_fmt_time(elapsed, esec, false);
  ui2_fmt_time(remaining, dsec - esec, true);
  float frac = dur_ms > 0 ? (float)pos_ms / (float)dur_ms : 0.0f;
  if (out_frac) *out_frac = fclampf(frac, 0.0f, 1.0f);
  return dur_ms > 0;
}

// ---------------------------------------------------------------------------
// Output sheet options (UI3 7.2): built from the app snapshot only
// ---------------------------------------------------------------------------
struct OutOption {
  char label[40];
  hui_port port;      // port switched to (unless nav_bt)
  bool nav_bt;        // Bluetooth on/not connected: opens the Bluetooth page
  bool current;       // tick: the output in use (app.pb.port)
};

bool out_bt_on(const Ui2App &app) {
  return app.bt_setting_on ||
         (app.services.bt != HUI_LINK_OFF && app.services.bt != HUI_LINK_UNAVAILABLE);
}

int out_build_options(const Ui2App &app, OutOption out[6]) {
  int n = 0;
  auto add = [&](const char *label, hui_port port, bool nav, bool cur) {
    if (n >= 6) return;
    copy_str_local(out[n].label, sizeof(out[n].label), label);
    out[n].port = port;
    out[n].nav_bt = nav;
    out[n].current = cur;
    n++;
  };
  const hui_port cur = app.pb.port;
  add("Headphones", HUI_PORT_HEADPHONE, false,
      cur == HUI_PORT_HEADPHONE || cur == HUI_PORT_OFF);
  const uint8_t jacks = app.services.jacks;
  if (jacks & HUI_JACK_BALANCED) add("Balanced 2.5 mm", HUI_PORT_BALANCED, false, cur == HUI_PORT_BALANCED);
  // The R3 Pro has only the 3.5 mm (headset) and balanced jacks; the 3.5 mm
  // jack can be used as Line Out. Keep the old dedicated LINEOUT bit working.
  if (jacks & (HUI_JACK_HEADSET | HUI_JACK_LINEOUT))
    add("Line Out", HUI_PORT_LINEOUT, false, cur == HUI_PORT_LINEOUT);
  if (jacks & HUI_JACK_SPDIF) add("S/PDIF", HUI_PORT_SPDIF, false, cur == HUI_PORT_SPDIF);
  if (jacks & HUI_JACK_USB_DAC) add("USB DAC", HUI_PORT_USB_DAC, false, cur == HUI_PORT_USB_DAC);
  const bool bt_connected = app.services.bt == HUI_LINK_CONNECTED;
  if (bt_connected) {
    const char *nm = app.services.bt_name[0] ? app.services.bt_name : "Bluetooth";
    add(nm, HUI_PORT_BLUETOOTH, false, cur == HUI_PORT_BLUETOOTH);
  } else if (out_bt_on(app)) {
    add("Bluetooth", HUI_PORT_BLUETOOTH, true, false);
  }
  return n;
}

int out_current_index(const Ui2App &app, const OutOption *opts, int n) {
  for (int i = 0; i < n; i++)
    if (opts[i].current) return i;
  (void)app;
  return 0;
}

// ---------------------------------------------------------------------------
// Queue summary and list sync
// ---------------------------------------------------------------------------
void recompute_queue_summary(Ui2App &app, NowState &st, int count) {
  int64_t total = 0;
  hui_row buf[16];
  int i = 0;
  int guard = 0;
  while (i < count && guard < 4096) {
    int want = imin(16, count - i);
    int got = hui_queue_rows(i, want, buf);
    if (got <= 0) break;
    for (int k = 0; k < got; k++) total += (int64_t)buf[k].duration_ms;
    i += got;
    guard += got;
  }
  st.q_count = count;
  st.q_total_ms = total;
  st.q_summary_valid = true;
  st.q_summary_pb_count = (uint32_t)app.pb.count;
}

void queue_sync_list(Ui2App &app, Ui2Page &page, NowState &st, bool force) {
  const int count = app.pb.count > 0 ? app.pb.count : 0;
  if (!st.q_summary_valid || (uint32_t)count != st.q_summary_pb_count) {
    recompute_queue_summary(app, st, count);
  }
  const int want_top = st.toolbar_open ? kQueueToolbarRowsY : kQueueRowsY;
  if (force || st.last_list_count != count || st.last_top_y != want_top) {
    page.list.row_h = kQueueRowH;
    page.list.top_y = want_top;
    const bool preserve = !force && st.last_list_count == count && st.last_top_y == want_top;
    ui2_list_set_count(page.list, count, preserve);
    st.last_list_count = count;
    st.last_top_y = want_top;
    st.last_scroll = page.list.list.scroll;
  }
}

int queue_row_at(const Ui2Page &page, const NowState &st, int count, float x, float y) {
  (void)x;
  const int rows_top = st.toolbar_open ? kQueueToolbarRowsY : kQueueRowsY;
  if (y < (float)rows_top || y >= 480.0f) return -1;
  const int top = (int)lroundf(page.list.list.scroll);
  const int row = (int)floorf((y - (float)top) / (float)kQueueRowH);
  if (row < 0 || row >= count) return -1;
  return row;
}

// ---------------------------------------------------------------------------
// Drawing: Queue content (used by screen 16 and Now Playing queue mode)
// ---------------------------------------------------------------------------
void draw_queue_row(Ui2App &app, NowState &st, const hui_row &row, int idx, int y, bool edit) {
  if (edit) {
    if (band_hits(y, y + kQueueRowH - 1)) ui2_tile_pic("row_dark", 0, y, 360, kQueueRowH);
    if (band_hits(y + 16, y + 47)) ui2_pic_draw_name("sign_minus", 10, y + 16);
    if (band_hits(y + 3, y + 40))
      ui2_text_style(UI2_TS_ROW_DARK, row.title, 54, y + 27, 0, 250);
    if (band_hits(y + 29, y + 63))
      ui2_text_style(UI2_TS_SUB_DARK, row.subtitle, 54, y + 50, 0, 250);
    if (band_hits(y + 16, y + 47)) ui2_pic_draw_name("sign_grip", 320, y + 16);
    if (st.delete_arm_row == idx && band_hits(y + 76, y + 115)) {
      ui2_tool_button_draw(UI2_TOOL_RED, 264, y + 76, 88, "Delete", false, 40);
    }
    return;
  }
  if (band_hits(y, y + kQueueRowH - 1)) ui2_tile_pic("row_dark", 0, y, 360, kQueueRowH);
  if (band_hits(y, y + 63)) draw_cover64(app, row.art, 0, y);
  if (band_hits(y + 63, y + 63)) ui2_fill(0, y + 63, 63, y + 63, kQueueLine);
  const bool cur = app.pb.index >= 0 && idx == app.pb.index;
  if (band_hits(y + 3, y + 40)) {
    if (cur) ui2_text_style(UI2_TS_ROW_DARK, row.title, 76, y + 27, 0, 192);
    else ui2_text_style(UI2_TS_ROW_DARK, row.title, 76, y + 27, 0, 216);
  }
  if (band_hits(y + 29, y + 63))
    ui2_text_style(UI2_TS_SUB_DARK, row.subtitle, 76, y + 50, 0, 216);
  if (cur && band_hits(y + 20, y + 43)) ui2_pic_draw_name("mark_playing_dark", 272, y + 20);
  if (band_hits(y + 19, y + 53)) {
    char dur[16];
    ui2_fmt_time(dur, (int)(row.duration_ms / 1000u), false);
    ui2_text_style(UI2_TS_DUR_DARK, dur, 348, y + 40, 2, 58);
  }
  if (st.pressed_row == idx && ui2_press_shown() && band_hits(y, y + 63)) {
    // Light pressed wash over the charcoal row.
    ui2_fill_alpha(0, y, 359, y + 63, 0xFFFFFF, 20);
  }
}

void draw_queue_toolbar(const NowState &st) {
  if (band_hits(32, 83)) ui2_tile_pic("strip_tool", 0, 32, 360, 52);
  if (!band_hits(39, 78)) return;
  const bool clear_p = st.q_arm_tool == 1;
  const bool edit_p = st.q_arm_tool == 2;
  ui2_tool_button_draw(UI2_TOOL_SLATE, 8, 39, 100, "Clear", clear_p, 40);
  ui2_tool_button_draw(UI2_TOOL_BLUE, 252, 39, 100, st.edit_mode ? "Done" : "Edit", edit_p, 40);
}

void draw_queue_header(const NowState &st) {
  draw_np_title_glass(32, 75);
  if (band_hits(28, 65))
    ui2_text_style(UI2_TS_NP_TITLE, "Queue", 180, kTitleBase, 1, 348);
  if (band_hits(49, 83)) {
    char sub[64];
    int mins = (int)(st.q_total_ms / 60000);
    if (mins < 0) mins = 0;
    snprintf(sub, sizeof(sub), "%d song%s, %d min", st.q_count, st.q_count == 1 ? "" : "s", mins);
    ui2_text_style(UI2_TS_NP_SUB, sub, 180, kSubBase, 1, 348);
  }
}

void draw_queue_empty(bool loading) {
  if (loading) {
    if (band_hits(212, 249))
      ui2_text_style(UI2_TS_NP_TITLE, "Loading...", 180, 236, 1, 300);
    if (band_hits(243, 277))
      ui2_text_style(UI2_TS_NP_SUB, "Preparing queue", 180, 264, 1, 300);
  } else {
    if (band_hits(212, 249))
      ui2_text_style(UI2_TS_NP_TITLE, "Queue is empty", 180, 236, 1, 300);
    if (band_hits(243, 277))
      ui2_text_style(UI2_TS_NP_SUB, "Play a song to fill the queue", 180, 264, 1, 300);
  }
}

void queue_menu_geometry(const char *labels[6]) {
  labels[0] = "Play Next";
  labels[1] = "Add to Queue";
  labels[2] = "Add to Playlist";
  labels[3] = "Favourite";
  labels[4] = "Go to Album";
  labels[5] = "Song Info";
}

void queue_pl_close(NowState &st) {
  if (st.menu_pl_handle) hui_list_close(st.menu_pl_handle);
  st.menu_pl_handle = 0;
  st.menu_pl_count = 0;
  st.menu_pl_ready = false;
  st.menu_pl_names_n = 0;
  st.menu_pl_open = false;
}

void queue_pl_cache(NowState &st) {
  st.menu_pl_names_n = 0;
  if (!st.menu_pl_ready || !st.menu_pl_handle || st.menu_pl_count <= 0) return;
  const int n = imin(6, st.menu_pl_count);
  for (int i = 0; i < n; i++) {
    hui_row r;
    memset(&r, 0, sizeof(r));
    if (hui_list_rows(st.menu_pl_handle, i, 1, &r) == 1)
      copy_str_local(st.menu_pl_names[i], sizeof(st.menu_pl_names[i]),
                     r.title[0] ? r.title : "Playlist");
    else
      copy_str_local(st.menu_pl_names[i], sizeof(st.menu_pl_names[i]), "Playlist");
    st.menu_pl_names_n = i + 1;
  }
}

void queue_pl_open(NowState &st) {
  queue_pl_close(st);
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_PLAYLISTS;
  q.parent_kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  st.menu_pl_handle = hui_list_open(&q);
  st.menu_pl_open = true;
  if (!st.menu_pl_handle) {
    st.menu_pl_count = 0;
    st.menu_pl_ready = true;
    return;
  }
  if (hui_list_ready(st.menu_pl_handle)) {
    st.menu_pl_count = hui_list_count(st.menu_pl_handle);
    st.menu_pl_ready = true;
  } else {
    st.menu_pl_count = 0;
    st.menu_pl_ready = false;
  }
  queue_pl_cache(st);
}

void queue_pl_poll(NowState &st, bool &dirty) {
  if (!st.menu_pl_open || st.menu_pl_ready || !st.menu_pl_handle) return;
  if (hui_list_ready(st.menu_pl_handle)) {
    st.menu_pl_count = hui_list_count(st.menu_pl_handle);
    st.menu_pl_ready = true;
    queue_pl_cache(st);
    dirty = true;
  }
}

int queue_menu_rows(const NowState &st) {
  if (!st.menu_pl_open) return 6;
  if (!st.menu_pl_ready || st.menu_pl_count <= 0) return 1;
  return imin(6, st.menu_pl_count);
}

void draw_queue_menu(const Ui2App &app, const NowState &st) {
  // Darken the page once (static while the menu is open); the app bar is
  // dimmed by ui2_group_nowplaying_bar_dimmed.
  ui2_fill_alpha(0, 0, 359, 479, 0x000000, 153);
  (void)app;
  const char *labels[6];
  queue_menu_geometry(labels);
  const int actions = queue_menu_rows(st);
  const bool placeholder = st.menu_pl_open && (!st.menu_pl_ready || st.menu_pl_count <= 0);
  // UI3 7.2 row menu: one inset card, grey song-name head row first, then up
  // to six action rows (playlist chooser uses its rows/placeholder there).
  Ui2SheetRow rows[7];
  int nr = 0;
  rows[nr].label = st.menu_title[0] ? st.menu_title : "Song";
  rows[nr].grey = true;
  rows[nr].tick = false;
  rows[nr].blue = false;
  rows[nr].busy_frame = -1;
  nr++;
  for (int i = 0; i < actions && nr < 7; i++) {
    const char *label = labels[i];
    if (st.menu_pl_open) {
      if (!st.menu_pl_ready) label = "Loading...";
      else if (st.menu_pl_count <= 0) label = "No Playlists";
      else if (i < st.menu_pl_names_n) label = st.menu_pl_names[i];
      else label = "Playlist";
    }
    Ui2SheetRow &r = rows[nr];
    r.label = label;
    r.grey = placeholder;
    r.tick = false;
    r.blue = false;
    r.busy_frame = -1;
    nr++;
  }
  Ui2InsetSheet sheet;
  sheet.rows = rows;
  sheet.nrows = nr;
  // Action i lives at sheet row i+1; menu_arm is i+1 too.
  sheet.pressed_row = (st.menu_arm >= 1 && st.menu_arm <= actions) ? st.menu_arm : -1;
  sheet.cancel_pressed = st.menu_arm == 20;
  ui2_inset_sheet_draw(sheet);
}

void draw_queue_content(Ui2App &app, Ui2Page &page, NowState &st) {
  if (band_hits(32, 479)) ui2_fill(0, 32, 359, 479, kQueueBg);
  const int count = app.pb.count > 0 ? app.pb.count : 0;
  const bool loading = st.force_loading || (count == 0 && app.pb.state == HUI_ENG_LOADING);
  const int rows_top = st.toolbar_open ? kQueueToolbarRowsY : kQueueRowsY;
  const int top = (int)lroundf(page.list.list.scroll);
  const int band_y0 = hb.y;
  const int band_y1 = hb.y + hb.rows - 1;
  // While loading, show the loading words alone instead of over stale rows.
  if (!loading) for (int i = 0; i < count; i++) {
    const int y = top + i * kQueueRowH;
    if (y + kQueueRowH - 1 < rows_top || y >= 480) continue;
    if (y + kQueueRowH - 1 < band_y0 || y > band_y1) continue;
    hui_row row;
    if (hui_queue_rows(i, 1, &row) != 1) continue;
    draw_queue_row(app, st, row, i, y, st.edit_mode);
  }
  if (st.toolbar_open && band_y1 >= 32 && band_y0 <= 83) {
    draw_queue_toolbar(st);
  } else if (!st.toolbar_open && band_y1 >= 32 && band_y0 <= 75) {
    draw_queue_header(st);
  }
  if (band_y1 >= 76 && band_y0 <= 90) {
    if (st.toolbar_open) {
      if (band_y1 >= 84 && band_y0 <= 89) ui2_tile_pic("bar_shadow", 0, 84, 360, 6);
    } else {
      ui2_tile_pic("bar_shadow", 0, 76, 360, 6);
    }
  }
  if ((loading || count == 0) && band_hits(212, 277)) {
    draw_queue_empty(loading);
  }
  if (st.menu_row >= 0) draw_queue_menu(app, st);
}

// ---------------------------------------------------------------------------
// Queue Song Info facts page (pushed as UI2_SCR_QUEUE launch.mode == 5).
// Facts are laid out once in enter/update and drawn band-clipped; no data
// calls or formatting in draw.
// ---------------------------------------------------------------------------
const int kInfoMaxLines = 96;
struct InfoLine {
  int16_t baseline;
  uint8_t kind;  // 0 label, 1 value
  char text[116];
};
InfoLine g_info_lines[kInfoMaxLines];
int g_info_lines_n = 0;
int g_info_content_h = 0;
hui_track g_info_tr;
uint32_t g_info_id = 0;
bool g_info_valid = false;

const char *info_codec_name(hui_codec c) {
  switch (c) {
    case HUI_CODEC_PCM: return "PCM";
    case HUI_CODEC_FLAC: return "FLAC";
    case HUI_CODEC_ALAC: return "ALAC";
    case HUI_CODEC_APE: return "APE";
    case HUI_CODEC_WAVPACK: return "WavPack";
    case HUI_CODEC_MP1: return "MP1";
    case HUI_CODEC_MP2: return "MP2";
    case HUI_CODEC_MP3: return "MP3";
    case HUI_CODEC_AAC: return "AAC";
    case HUI_CODEC_VORBIS: return "Vorbis";
    case HUI_CODEC_OPUS: return "Opus";
    case HUI_CODEC_WMA: return "WMA";
    case HUI_CODEC_DSD: return "DSD";
    case HUI_CODEC_DST: return "DST";
    default: return "Audio";
  }
}

int info_utf8_len(unsigned char c) {
  if (c < 0x80) return 1;
  if ((c & 0xE0) == 0xC0) return 2;
  if ((c & 0xF0) == 0xE0) return 3;
  if ((c & 0xF8) == 0xF0) return 4;
  return 1;
}

void info_add_line(int baseline, int kind, const char *text) {
  if (g_info_lines_n >= kInfoMaxLines) return;
  InfoLine &l = g_info_lines[g_info_lines_n++];
  l.baseline = (int16_t)baseline;
  l.kind = (uint8_t)kind;
  copy_str_local(l.text, sizeof(l.text), text ? text : "");
}

void info_wrap_value(int &bl, const char *value) {
  if (!value || !value[0]) value = "—";
  const char *s = value;
  while (s && *s) {
    char line[116];
    int li = 0;
    while (*s) {
      const size_t rem = strlen(s);
      int clen = info_utf8_len((unsigned char)*s);
      if ((size_t)clen > rem) clen = (int)rem;
      if (clen < 1) break;
      if (li + clen >= (int)sizeof(line)) break;
      char cand[116];
      memcpy(cand, line, (size_t)li);
      memcpy(cand + li, s, (size_t)clen);
      cand[li + clen] = 0;
      if (li > 0 && ui2_text_style_width(UI2_TS_ROW_DARK, cand) > 328) break;
      memcpy(line + li, s, (size_t)clen);
      li += clen;
      s += clen;
    }
    if (li <= 0) break;
    line[li] = 0;
    info_add_line(bl, 1, line);
    bl += 22;
  }
}

void info_add_field(int &cursor, const char *label, const char *value) {
  info_add_line(cursor + 18, 0, label);
  int bl = cursor + 42;
  const int start_bl = bl;
  info_wrap_value(bl, value);
  int last_bl = bl - 22;
  if (last_bl < start_bl) last_bl = start_bl;
  cursor = last_bl + 26;
  g_info_content_h = last_bl + 18;
}

void info_build(uint32_t id) {
  memset(&g_info_tr, 0, sizeof(g_info_tr));
  g_info_id = id;
  g_info_valid = (id != 0 && hui_get_track(id, &g_info_tr) == HUI_OK);
  g_info_lines_n = 0;
  g_info_content_h = 0;
  int cursor = 0;
  char buf[640];
  const hui_track &t = g_info_tr;
  auto text_or_dash = [](const char *s) { return (s && s[0]) ? s : "—"; };
  info_add_field(cursor, "Title", text_or_dash(t.title));
  info_add_field(cursor, "Artist", text_or_dash(t.artist));
  info_add_field(cursor, "Album", text_or_dash(t.album));
  info_add_field(cursor, "Album Artist", text_or_dash(t.album_artist));
  info_add_field(cursor, "Genre", text_or_dash(t.genre));
  info_add_field(cursor, "Composer", text_or_dash(t.composer));
  if (t.year) snprintf(buf, sizeof(buf), "%u", (unsigned)t.year);
  else copy_str_local(buf, sizeof(buf), "—");
  info_add_field(cursor, "Year", buf);
  if (t.track_no) snprintf(buf, sizeof(buf), "%u", (unsigned)t.track_no);
  else copy_str_local(buf, sizeof(buf), "—");
  info_add_field(cursor, "Track", buf);
  if (t.disc_no) snprintf(buf, sizeof(buf), "%u", (unsigned)t.disc_no);
  else copy_str_local(buf, sizeof(buf), "—");
  info_add_field(cursor, "Disc", buf);
  if (t.duration_ms > 0) {
    const unsigned sec = (unsigned)(t.duration_ms / 1000u);
    if (sec >= 3600u)
      snprintf(buf, sizeof(buf), "%u:%02u:%02u", sec / 3600u, (sec / 60u) % 60u, sec % 60u);
    else
      snprintf(buf, sizeof(buf), "%u:%02u", sec / 60u, sec % 60u);
  } else {
    copy_str_local(buf, sizeof(buf), "—");
  }
  info_add_field(cursor, "Duration", buf);
  {
    char fmt[96];
    const char *cn = info_codec_name(t.codec);
    if (t.file_rate > 0 && t.file_bits > 0)
      snprintf(fmt, sizeof(fmt), "%s %u bit, %u kHz", cn, (unsigned)t.file_bits,
               (unsigned)((t.file_rate + 500u) / 1000u));
    else
      copy_str_local(fmt, sizeof(fmt), cn);
    info_add_field(cursor, "Format", fmt);
  }
  if (t.bitrate) snprintf(buf, sizeof(buf), "%u kbps", (unsigned)t.bitrate);
  else copy_str_local(buf, sizeof(buf), "—");
  info_add_field(cursor, "Bitrate", buf);
  if (t.file_size) ui2_fmt_bytes(buf, sizeof(buf), t.file_size);
  else copy_str_local(buf, sizeof(buf), "—");
  info_add_field(cursor, "File Size", buf);
  info_add_field(cursor, "Path", text_or_dash(t.path));
}

void draw_info_page(const Ui2App &app, Ui2Page &page, NowState &st) {
  (void)app;
  (void)page;
  if (band_hits(32, 479)) ui2_fill(0, 32, 359, 479, kQueueBg);
  // Facts (scrolled) drawn before header/footer; those opaque covers clip the
  // viewport edges so drag/scroll never bleeds into the header or Close bar.
  for (int i = 0; i < g_info_lines_n; i++) {
    const InfoLine &l = g_info_lines[i];
    const int by = kInfoY0 + l.baseline - st.info_scroll;
    if (by + 10 < 82 || by - 26 > kInfoY1) continue;
    if (!band_hits(by - 24, by + 8)) continue;
    if (l.kind == 0)
      ui2_text_style(UI2_TS_SUB_DARK, l.text, 16, by, 0, 328);
    else
      ui2_text_style(UI2_TS_ROW_DARK, l.text, 16, by, 0, 328);
  }
  if (band_hits(32, 75)) draw_np_title_glass(32, 75);
  if (band_hits(28, 65))
    ui2_text_style(UI2_TS_NP_TITLE, "Song Info", 180, kTitleBase, 1, 348);
  if (band_hits(49, 83)) {
    const char *sub = g_info_valid && g_info_tr.title[0] ? g_info_tr.title : "Song";
    ui2_text_style(UI2_TS_NP_SUB, sub, 180, kSubBase, 1, 348);
  }
  if (band_hits(76, 81)) ui2_tile_pic("bar_shadow", 0, 76, 360, 6);
  if (band_hits(424, 479)) {
    ui2_gradient_v(0, 424, 359, 479, 0x2C2E31u, 0x0E0F10u);
    if (band_hits(432, 479))
      ui2_button_draw(UI2_BTN_BLACK, 16, kInfoCloseY, 328, "Close", st.info_close_arm, kInfoCloseH);
  }
}

void info_update(Ui2App &app, Ui2Page &page, NowState &st) {
  if (g_info_id != page.launch.id) {
    info_build(page.launch.id);
    st.info_max_scroll = imax(0, g_info_content_h - 340);
    st.info_scroll = 0;
    app.dirty = true;
  }
  HaloFinger &f = halo_finger;
  bool dirty = false;
  if (f.pressed && !f.owner) {
    if (f.y0 >= 424.0f) {
      if (halo_finger_claim(&st)) {
        st.info_close_arm = true;
        dirty = true;
      }
    } else if (f.y0 >= 76.0f) {
      if (halo_finger_claim(&st)) {
        st.info_drag = true;
        st.info_drag_y0 = (int)lroundf(f.y0);
        st.info_drag_base = st.info_scroll;
      }
    }
  }
  if (st.info_drag && f.owner == &st && f.down) {
    int target = st.info_drag_base + (st.info_drag_y0 - (int)lroundf(f.y));
    if (target < 0) target = 0;
    if (target > st.info_max_scroll) target = st.info_max_scroll;
    if (target != st.info_scroll) {
      st.info_scroll = target;
      dirty = true;
    }
  }
  if (f.released && f.owner == &st) {
    const bool close = st.info_close_arm && f.tap;
    st.info_drag = false;
    if (st.info_close_arm) {
      st.info_close_arm = false;
      dirty = true;
    }
    if (close) {
      ui2_nav_pop(true);
      return;
    }
  }
  if (!f.down) {
    if (st.info_drag) {
      st.info_drag = false;
      dirty = true;
    }
    if (st.info_close_arm) {
      st.info_close_arm = false;
      dirty = true;
    }
  }
  if (dirty) app.dirty = true;
}

// ---------------------------------------------------------------------------
// Drawing: Now Playing page and its overlays
// ---------------------------------------------------------------------------
// Long text: draw inside the 336 px strip x12..347 (band-clipped) from left x12
// shifted left by whole-pixel offset. The surrounding title/text drawing is
// unchanged through ui2_text_style + clipped hb.x0/x1.
void draw_np_marquee_line(const Marquee &m, const char *text, Ui2TextStyle st, int baseline,
                          int band_y0, int band_y1) {
  if (!band_hits(band_y0, band_y1)) return;
  const int save0 = hb.x0, save1 = hb.x1;
  if (hb.x0 < kMarqX0) hb.x0 = kMarqX0;
  if (hb.x1 > kMarqX1) hb.x1 = kMarqX1;
  if (hb.x0 <= hb.x1)
    ui2_text_style(st, text, kMarqX0 - m.offset, baseline, 0, 0);
  hb.x0 = save0;
  hb.x1 = save1;
}

// One title-panel line: marquee strip when wider than 336 px, otherwise the
// existing centred fade path (idle-clean, no timer/state).  Empty lines are
// skipped so missing artist/album leave their slots blank without shifting the
// title baseline.
void draw_np_line(const Marquee &m, const char *text, Ui2TextStyle st, int baseline, int y0,
                  int y1) {
  if (!text || !text[0]) return;
  if (m.active) {
    draw_np_marquee_line(m, text, st, baseline, y0, y1);
  } else if (band_hits(y0, y1)) {
    ui2_text_fade(st, text, 180, baseline, 1, 328);
  }
}

void draw_np_titles(const Ui2App &app, const NowState &st) {
  char l1[128], l2[128], l3[320];
  np_build_lines(app, l1, sizeof(l1), l2, sizeof(l2), l3, sizeof(l3));
  // Artist, title, album on fixed slots (baselines 51, 70, 88; 19 px steps).
  draw_np_line(st.artist_m, l1, UI2_TS_NP_SUB, kArtistBase, 27, 60);
  draw_np_line(st.title_m, l2, UI2_TS_NP_TITLE, kNpTitleBase, 45, 81);
  draw_np_line(st.sub_m, l3, UI2_TS_NP_SUB, kNpAlbumBase, 64, 100);
}

// UI3 7.3 #12: long lyric lines wrap to at most two lines, 24 px apart.
// Word wrap is tried first (space split with both lines <= max_w, balanced);
// if no word split fits, cut at the widest byte prefix that fits and put the
// rest on line 2, ellipsizing line 2 ("...") when it is still too wide.
int lyric_wrap_two(Ui2TextStyle ts, const char *text, char *l1, size_t n1, char *l2,
                   size_t n2, int max_w) {
  if (l1 && n1) l1[0] = 0;
  if (l2 && n2) l2[0] = 0;
  if (!text || !text[0] || !l1 || !n1 || !l2 || !n2) return 0;
  if (ui2_text_style_width(ts, text) <= max_w) {
    copy_str_local(l1, n1, text);
    return 1;
  }
  const size_t len = strlen(text);
  int best_space = -1;
  int best_score = 0;
  for (size_t i = 1; i < len; i++) {
    if (text[i] != ' ') continue;
    char pre[96];
    if (i >= sizeof(pre)) break;
    memcpy(pre, text, i);
    pre[i] = 0;
    const int pw = ui2_text_style_width(ts, pre);
    if (pw > max_w) break;
    size_t j = i + 1;
    while (j < len && text[j] == ' ') j++;
    if (j >= len) continue;
    const int rw = ui2_text_style_width(ts, text + j);
    if (rw > max_w) continue;
    const int score = pw > rw ? pw - rw : rw - pw;
    if (best_space < 0 || score < best_score) {
      best_space = (int)i;
      best_score = score;
    }
  }
  if (best_space > 0) {
    size_t i = (size_t)best_space;
    while (i > 0 && text[i - 1] == ' ') i--;
    size_t a = i < n1 - 1 ? i : n1 - 1;
    memcpy(l1, text, a);
    l1[a] = 0;
    size_t j = (size_t)best_space + 1;
    while (j < len && text[j] == ' ') j++;
    copy_str_local(l2, n2, text + j);
    return 2;
  }
  // Fallback: character cut (UTF-8 codepoint boundary) for line 1.
  size_t cut = 0;
  for (size_t i = 1; i <= len; i++) {
    if (i < len && (((unsigned char)text[i] & 0xC0) == 0x80)) continue;
    char pre[96];
    if (i >= sizeof(pre)) break;
    memcpy(pre, text, i);
    pre[i] = 0;
    if (ui2_text_style_width(ts, pre) > max_w) break;
    cut = i;
  }
  if (cut == 0) {
    cut = 1;
    while (cut < len && (((unsigned char)text[cut] & 0xC0) == 0x80)) cut++;
  }
  if (cut >= n1) cut = n1 - 1;
  memcpy(l1, text, cut);
  l1[cut] = 0;
  const char *rest = text + cut;
  while (*rest == ' ') rest++;
  if (!*rest) return 1;
  if (ui2_text_style_width(ts, rest) <= max_w) {
    copy_str_local(l2, n2, rest);
    return 2;
  }
  const int ell_w = ui2_text_style_width(ts, "...");
  size_t rlen = strlen(rest);
  size_t fit = 0;
  if (ell_w <= max_w) {
    for (size_t i = 1; i <= rlen; i++) {
      if (i < rlen && (((unsigned char)rest[i] & 0xC0) == 0x80)) continue;
      char ell[96];
      if (i + 4 > sizeof(ell)) break;
      memcpy(ell, rest, i);
      memcpy(ell + i, "...", 3);
      ell[i + 3] = 0;
      if (ui2_text_style_width(ts, ell) > max_w) break;
      fit = i;
    }
  }
  if (fit > 0 && n2 > 4) {
    size_t a = fit < n2 - 4 ? fit : n2 - 4;
    memcpy(l2, rest, a);
    memcpy(l2 + a, "...", 3);
    l2[a + 3] = 0;
  } else {
    copy_str_local(l2, n2, "...");
  }
  return 2;
}

// Draw one lyric line clipped to the 360 x 290 lyrics area (y 98..387).
void lyric_draw_clipped(Ui2TextStyle ts, const char *s, int baseline) {
  if (!s || !s[0]) return;
  const HaloBand saved = hb;
  const int y0 = imax(hb.y, kCoverY);
  const int y1 = imin(hb.y + hb.rows - 1, kCoverY + kCoverH - 1);
  if (y0 > y1) return;
  hb.buf += (size_t)(y0 - hb.y) * (size_t)hb.w;
  hb.y = y0;
  hb.rows = y1 - y0 + 1;
  ui2_text_fade(ts, s, 180, baseline, 1, 328);
  hb = saved;
}

void draw_lyrics_text(Ui2App &app, NowState &st) {
  if (st.lyrics_force_loading) {
    if (band_hits(219, 253))
      ui2_text_style(UI2_TS_NP_SUB, "Loading lyrics...", 180, 240, 1, 300);
    return;
  }
  if (st.lyrics_force_unavailable) {
    if (band_hits(219, 253))
      ui2_text_style(UI2_TS_NP_SUB, "Lyrics unavailable", 180, 240, 1, 300);
    return;
  }
  const int lstate = app.lyrics_state;
  if (lstate == 2 && app.lyrics_count > 0) {
    const float base0 = (float)kLyricsTopBase + st.lyrics_scroll + st.lyrics_anim_px;
    const float base_last = base0 + (float)((kLyricsVisible - 1) * kLyricsLinePitch);
    // Quick early-out before the timed-line lookup when no lyric row (including
    // a wrapped second line at +24) is in the band.
    if (!band_hits((int)lroundf(base0) - 24, (int)lroundf(base_last) + 24 + 13)) return;
    const int64_t pos = (int64_t)app.pb.position_ms;
    int cur = ui2_lyrics_current_line(app, pos);
    int count = app.lyrics_count;
    int first = 0;
    if (cur >= 0) {
      first = cur - 2;
      if (first < 0) first = 0;
      if (first > count - kLyricsVisible) first = count - kLyricsVisible;
    }
    if (first < 0) first = 0;
    for (int i = 0; i < kLyricsVisible && first + i < count; i++) {
      const int idx = first + i;
      const bool is_cur = idx == cur;
      const int baseline = (int)lroundf((float)(kLyricsTopBase + i * kLyricsLinePitch) +
                                        st.lyrics_scroll + st.lyrics_anim_px);
      if (!band_hits(baseline - 24, baseline + 24 + 13)) continue;
      const Ui2TextStyle ts = is_cur ? UI2_TS_LYRIC_ON : UI2_TS_LYRIC;
      char l1[96], l2[96];
      const int lines = lyric_wrap_two(ts, app.lyrics_text[idx], l1, sizeof l1, l2,
                                       sizeof l2, 328);
      if (lines >= 1 && band_hits(baseline - 24, baseline + 13))
        lyric_draw_clipped(ts, l1, baseline);
      if (lines >= 2 && band_hits(baseline + 24 - 24, baseline + 24 + 13))
        lyric_draw_clipped(ts, l2, baseline + 24);
    }
  } else if (lstate == 1 || lstate == 5) {
    if (band_hits(219, 253))
      ui2_text_style(UI2_TS_NP_SUB, "Loading lyrics...", 180, 240, 1, 300);
  } else if (lstate == 3) {
    if (band_hits(208, 245))
      ui2_text_style(UI2_TS_NP_SUB, "No lyrics for this track", 180, 232, 1, 320);
    if (band_hits(240, 277))
      ui2_text_style(UI2_TS_LYRIC, "This track has no lyrics", 180, 264, 1, 320);
  } else {
    if (band_hits(219, 253))
      ui2_text_style(UI2_TS_NP_SUB, "Lyrics unavailable", 180, 240, 1, 300);
  }
}

void draw_controls_overlay(const Ui2App &app, NowState &st) {
  const float a = fclampf(st.controls_anim, 0.0f, 1.0f);
  if (a <= 0.0f) return;
  const int alpha = a >= 1.0f ? 255 : (int)lroundf(a * 255.0f);
  // Neutral sheet over the cover (UI3 7.1): y98..205 gradient 2A2A2A,
  // 232323 at y158, 1C1C1C at y205; no cover colour or blur.
  static const VStop kCtrlStops[4] = {{98, 0x2A2A2Au}, {99, 0x2A2A2Au}, {158, 0x232323u},
                                      {205, 0x1C1C1Cu}};
  if (band_hits(kControlsY0, kControlsY1 - 1))
    draw_vstops_a(0, 359, kControlsY0, kControlsY1 - 1, kCtrlStops, 4, alpha);
  if (band_hits(kControlsY1, kControlsY1 + 5))
    ui2_tile_pic("bar_shadow", 0, kControlsY1, 360, 6);

  const bool live = np_live_on(app);
  const int time_base = 118;
  if (band_hits(100, 122)) {
    if (live) {
      char line[80];
      if (app.live.kind != HUI_LIVE_NONE && app.live.format[0])
        copy_str_local(line, sizeof(line), app.live.format);
      else
        copy_str_local(line, sizeof(line), np_live_playing(app) ? "Playing" : "Paused");
      ui2_text_style_a(UI2_TS_NP_TIME, line, 180, time_base, 1, 320, a);
    } else {
      char line[32];
      int idx = app.pb.index >= 0 ? app.pb.index + 1 : 0;
      int count = app.pb.count > 0 ? app.pb.count : 0;
      if (count > 0 && idx < 1) idx = 1;
      if (idx > count) idx = count;
      snprintf(line, sizeof(line), "%d of %d", idx, count);
      ui2_text_style_a(UI2_TS_NP_TIME, line, 180, time_base, 1, 160, a);
    }
  }

  const bool time_hit = band_hits(100, 122);
  const bool scrub_hit = band_hits(120, 148);
  if (live) {
    // External source: time only when the source provides position/duration;
    // scrubber only when can_seek and a duration is known.
    const bool have_dur = app.live.kind != HUI_LIVE_NONE && app.live.duration_ms > 0;
    const bool have_pos = st.scrubbing ||
                          (app.live.kind != HUI_LIVE_NONE && app.live.position_ms >= 0);
    const bool can_seek = app.live.kind != HUI_LIVE_NONE && app.live.can_seek && have_dur;
    if (time_hit || scrub_hit) {
      int64_t pos_ms = have_pos ? (st.scrubbing ? (int64_t)lroundf(st.scrub_ms)
                                                : app.live.position_ms) : 0;
      int64_t dur_ms = have_dur ? app.live.duration_ms : 0;
      if (pos_ms < 0) pos_ms = 0;
      if (have_dur && pos_ms > dur_ms) pos_ms = dur_ms;
      float frac = have_dur ? fclampf((float)pos_ms / (float)dur_ms, 0.0f, 1.0f) : 0.0f;
      if (time_hit && have_pos) {
        char elapsed[16], remaining[16];
        ui2_fmt_time(elapsed, (int)(pos_ms / 1000), false);
        ui2_text_style_a(UI2_TS_NP_TIME, elapsed, 15, time_base, 0, 60, a);
        if (have_dur) {
          int esec = (int)(pos_ms / 1000);
          int dsec = (int)(dur_ms / 1000);
          if (esec > dsec) esec = dsec;
          ui2_fmt_time(remaining, dsec - esec, true);
          ui2_text_style_a(UI2_TS_NP_TIME, remaining, 345, time_base, 2, 60, a);
        }
      }
      if (scrub_hit && can_seek) draw_scrubber_alpha(frac, alpha);
    }
  } else if (time_hit || scrub_hit) {
    char elapsed[16], remaining[16];
    float frac = 0.0f;
    make_time_strings(app, st, elapsed, sizeof(elapsed), remaining, sizeof(remaining), &frac);
    if (time_hit) {
      ui2_text_style_a(UI2_TS_NP_TIME, elapsed, 15, time_base, 0, 60, a);
      ui2_text_style_a(UI2_TS_NP_TIME, remaining, 345, time_base, 2, 60, a);
    }
    if (scrub_hit) draw_scrubber_alpha(frac, alpha);
  }

  // Five signs: centres 36 + 72 i, y 178, 40 x 40 pictures at (16 + 72 i, 158).
  if (!live && band_hits(154, 205)) {
    const bool one_repeat = app.pb.repeat == HUI_REPEAT_ONE;
    const char *icon = "sym_repeat";
    if (one_repeat)
      icon = "sym_repeat_one_on";
    else if (app.pb.repeat == HUI_REPEAT_ALL)
      icon = "sym_repeat_on";
    const char *icons[5];
    icons[0] = icon;
    icons[1] = app.pb.shuffle ? "sym_shuffle_on" : "sym_shuffle";
    icons[2] = app.has_track && app.tr.favorite ? "sym_heart_on" : "sym_heart";
    icons[3] = st.lyrics_open ? "sym_lyrics_on" : "sym_lyrics";
    icons[4] = "sym_list";
    for (int i = 0; i < 5; i++) {
      const int x = 16 + 72 * i;
      const int cx = 36 + 72 * i, cy = 178;
      if (st.controls_arm == i + 1 && ui2_press_shown()) halo_circle((float)cx, (float)cy, 24.0f, 0xFFFFFF, 0.14f * a);
      ui2_pic_draw_name_a(icons[i], x, 158, alpha);
    }
  }
}

void draw_transport(const Ui2App &app, const NowState &st) {
  const bool playing = np_live_playing(app);
  const char *names[3];
  names[0] = "sym_previous";
  names[1] = playing ? "sym_pause" : "sym_play";
  names[2] = "sym_next";
  for (int i = 0; i < 3; i++) {
    const int act = i + 1;
    if (!np_transport_active(app, act)) continue;
    if (st.arm_transport == act && halo_finger.down && !halo_finger.dragging) {
      halo_circle((float)(kIconX[i] + kIconSize / 2), (float)(kIconY + kIconSize / 2), 28.0f,
                  0xFFFFFF, 0.14f);
    }
    ui2_pic_draw_name(names[i], kIconX[i], kIconY);
  }
}

void draw_volume_row(Ui2App &app, NowState &st) {
  const bool fixed = app.pb.volume_fixed != 0;
  // UI3 7.1: Output sign 32 x 32 at 320,442 (blue when Bluetooth is the
  // output); no left speaker sign. Fixed volume keeps the sign.
  if (band_hits(442, 473)) {
    if (app.pb.port == HUI_PORT_BLUETOOTH) {
      if (!ui2_pic_draw_name("sym_speaker_3_blue", 320, 442)) {
        const Ui2Pic *p = ui2_pic("sym_speaker_3");
        if (p && !ui2_pic_empty(*p)) ui2_pic_draw_tint(*p, 320, 442, 0x236CC4u, 256, 255);
        else ui2_pic_draw_name("sym_speaker_3", 320, 442);
      }
    } else {
      ui2_pic_draw_name("sym_speaker_3", 320, 442);
    }
  }
  if (st.arm_speaker == 2 && halo_finger.down && !halo_finger.dragging && band_hits(438, 478))
    halo_circle(336.0f, 458.0f, 20.0f, 0xFFFFFF, 0.16f);
  if (!band_hits(440, 478)) return;
  float frac = app.pb.volume / 100.0f;
  if (!fixed && st.vol_drag) frac = st.vol_frac;
  frac = fclampf(frac, 0.0f, 1.0f);
  if (fixed) {
    // Fixed volume (Line Out): line at 40 % strength, does not react, no words.
    ui2_slider_draw_a(ui2_slider_volume(), frac, 102);
  } else {
    ui2_slider_draw(ui2_slider_volume(), frac);
  }
}

// Line Out warning dialog: same look as the app dialogs (dialog 9-slice at
// 22,141,316,200; title baseline y+64, lines y+89/y+108, two buttons at y269
// w130 h48). Draws a 60% black veil over the output sheet first. Buttons use
// ui2_button_draw so the pressed picture obeys ui2_press_shown().
Ui2DialogSpec out_confirm_spec() {
  Ui2DialogSpec d;
  d.x = kOutConfirmX;
  d.y = kOutConfirmY;
  d.w = kOutConfirmW;
  d.h = kOutConfirmH;
  d.title = "Line Out";
  d.line1 = "Full volume, for amplifiers only.";
  d.line2 = "Take earphones off first.";
  d.nbuttons = 2;
  d.buttons[0].label = "Cancel";
  d.buttons[0].kind = UI2_DIALOG_BTN_NAVY;
  d.buttons[1].label = "Use Line Out";
  d.buttons[1].kind = UI2_DIALOG_BTN_RED;
  return d;
}

void draw_output_confirm(const NowState &st) {
  ui2_fill_alpha(0, 0, HALO_W - 1, HALO_H - 1, 0x000000, 153);
  if (!band_hits(kOutConfirmY, kOutConfirmY + kOutConfirmH - 1)) return;
  const Ui2DialogSpec d = out_confirm_spec();
  ui2_nine("dialog", d.x, d.y, d.w, d.h);
  const int cx = d.x + d.w / 2;
  const int max_w = imax(0, d.w - 60);
  ui2_text_style(UI2_TS_DIALOG, d.title, cx, d.y + 64, 1, max_w);
  ui2_text_style(UI2_TS_DIALOG_S, d.line1, cx, d.y + 89, 1, max_w);
  ui2_text_style(UI2_TS_DIALOG_S, d.line2, cx, d.y + 108, 1, max_w);
  for (int i = 0; i < 2; i++) {
    const int bx = kOutConfirmX + 24 + i * (kOutConfirmBtnW + 8);
    const Ui2ButtonKind kind = i == 0 ? UI2_BTN_NAVY : UI2_BTN_RED;
    // Sprite via ui2_button_draw (pressed picture gated by ui2_press_shown);
    // label via UI2_TS_BUTTON with a slightly wider max than the widget's
    // w-12 so "Use Line Out" (119 px) stays whole inside the 130 px button.
    ui2_button_draw(kind, bx, kOutConfirmBtnY, kOutConfirmBtnW, nullptr,
                    st.out_confirm_arm == i + 1, kOutConfirmBtnH, -1);
    ui2_text_style(UI2_TS_BUTTON, d.buttons[i].label, bx + kOutConfirmBtnW / 2,
                   kOutConfirmBtnY + (kOutConfirmBtnH - 2) / 2 + 6, 1, kOutConfirmBtnW - 8);
  }
}

void draw_output_sheet(Ui2App &app, NowState &st) {
  const float a = fclampf(st.output_anim, 0.0f, 1.0f);
  if (a <= 0.0f) return;
  // Neutral darkened page behind the sheet (no cover colour).
  if (band_hits(32, 479))
    ui2_gradient_v(0, 32, 359, 479, 0x1B1D20u, 0x0A0B0Du);
  if (np_live_on(app) || app.has_track) {
    char l1[128], l2[128], l3[320];
    np_build_lines(app, l1, sizeof(l1), l2, sizeof(l2), l3, sizeof(l3));
    if (l1[0] && band_hits(27, 60))
      ui2_text_style_a(UI2_TS_NP_SUB, l1, 180, kArtistBase, 1, 328, 0.45f);
    if (l2[0] && band_hits(45, 81))
      ui2_text_style_a(UI2_TS_NP_TITLE, l2, 180, kNpTitleBase, 1, 328, 0.45f);
    if (l3[0] && band_hits(64, 100))
      ui2_text_style_a(UI2_TS_NP_SUB, l3, 180, kNpAlbumBase, 1, 328, 0.45f);
  }
  OutOption opts[6];
  const int n = out_build_options(app, opts);
  int pending_idx = -1;
  if (st.out_working) {
    for (int i = 0; i < n; i++)
      if (!opts[i].nav_bt && (int)opts[i].port == st.out_port_pending) pending_idx = i;
  }
  // UI3 7.2: one inset card (no header bar), rows 52 px, bottom 404, Cancel
  // card at 416. Chosen output keeps black words + black tick; the switching
  // row shows busy_<frame> instead of a tick.
  Ui2SheetRow rows[6];
  for (int i = 0; i < n; i++) {
    rows[i].label = opts[i].label;
    rows[i].grey = false;
    rows[i].tick = opts[i].current;
    rows[i].blue = false;
    rows[i].busy_frame = (st.out_working && i == pending_idx) ? st.out_spin_idx : -1;
  }
  Ui2InsetSheet sheet;
  sheet.rows = rows;
  sheet.nrows = n;
  sheet.pressed_row = (st.out_arm >= 1 && st.out_arm <= n) ? st.out_arm - 1 : -1;
  sheet.cancel_pressed = st.out_arm == 20;
  ui2_inset_sheet_draw(sheet);
  if (st.out_confirm_open) draw_output_confirm(st);
}

void draw_now_playing(Ui2App &app, Ui2Page &page, NowState &st) {
  (void)page;
  if ((st.output_open || st.output_anim > 0.001f) && !st.lyrics_open) {
    draw_output_sheet(app, st);
    return;
  }
  const bool live = np_live_on(app);
  const bool with_cover = !live && app.has_track && !st.no_cover_forced && g_np_show_cover && g_np_valid;
  const bool lyrics = st.lyrics_open;
  // Neutral title glass y32..97 (no cover colour in any panel).
  if (band_hits(kPanelY0, kPanelY1)) draw_np_title_glass(kPanelY0, kPanelY1);
  // Cover region y 98..387 (312 x 290 cropped cover + soft side strips).
  if (band_hits(kCoverY, kCoverY + kCoverH - 1)) {
    if (lyrics) {
      if (g_np_media_valid && g_np_big_kind == 2) {
        blit565_band(g_np_big_px, 360, kCoverH, 0, kCoverY, kCoverY, kCoverY + kCoverH - 1);
      } else {
        ui2_gradient_v(0, kCoverY, 359, kCoverY + kCoverH - 1, 0x16181Bu, 0x0A0B0Du);
      }
    } else {
      const bool skip_mid = st.controls_anim >= 1.0f && hb.y >= kControlsY0 &&
                            hb.y + hb.rows - 1 <= kControlsY1 - 1;
      if (!skip_mid) {
        if (g_np_media_valid) {
          blit565_band(g_np_side_px[0], 24, kCoverH, 0, kCoverY, kCoverY,
                       kCoverY + kCoverH - 1);
          blit565_band(g_np_side_px[1], 24, kCoverH, 336, kCoverY, kCoverY,
                       kCoverY + kCoverH - 1);
        } else {
          ui2_gradient_v(0, kCoverY, 359, kCoverY + kCoverH - 1, 0x222428u, 0x0D0E10u);
        }
        draw_np_cover(app, with_cover);
      }
    }
  }
  // Neutral key panel y 388..479 with two grooves at x119 and x240.
  if (band_hits(388, 479)) draw_np_key_panel();
  if (band_hits(kPanelY0, kPanelY1)) draw_np_titles(app, st);
  if (lyrics) draw_lyrics_text(app, st);
  if (st.controls_anim > 0.001f && !lyrics) draw_controls_overlay(app, st);
  if (band_hits(385, 441)) draw_transport(app, st);
  if (band_hits(438, 478)) draw_volume_row(app, st);
}

// ---------------------------------------------------------------------------
// Now Playing update / input
// ---------------------------------------------------------------------------
bool transport_hit(const Ui2App &app, float x, float y, int *which) {
  if (y < (float)kTransportY0 || y >= (float)kTransportY1) return false;
  const int act = x < 120.0f ? 1 : x < 240.0f ? 2 : 3;
  if (!np_transport_active(app, act)) return false;
  if (which) *which = act;
  return true;
}

void np_scrub_begin(Ui2App &app, NowState &st, const HaloFinger &f) {
  if (np_live_on(app) && (!app.live.can_seek || app.live.duration_ms <= 0)) return;
  const int64_t dur_ms = np_duration_ms(app);
  int64_t pos = np_position_ms(app);
  if (pos < 0) pos = 0;
  float frac = 0.0f;
  if (dur_ms > 0) frac = fclampf((float)pos / (float)dur_ms, 0.0f, 1.0f);
  Ui2Slider s = ui2_slider_scrub();
  ui2_slider_drag_begin(&st.scrub_drag, (int)lroundf(f.x0), frac);
  st.scrubbing = true;
  st.scrub_fine = false;
  st.scrub_moved = false;
  st.scrub_ms = frac * (float)dur_ms;
  st.scrub_fine_base = frac;
  st.scrub_fine_x0 = f.x0;
  app.test_scrubbing = 1;
  app.test_scrub_ms = st.scrub_ms;
  app.test_progress_x = (float)ui2_slider_geom(s, frac).center_x;
  st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
  (void)s;
}

void np_scrub_update(Ui2App &app, NowState &st, const HaloFinger &f) {
  if (!st.scrubbing) return;
  if (np_live_on(app) && (!app.live.can_seek || app.live.duration_ms <= 0)) {
    ui2_slider_drag_end(&st.scrub_drag);
    st.scrubbing = false;
    st.scrub_fine = false;
    st.scrub_moved = false;
    app.test_scrubbing = 0;
    app.test_scrub_ms = 0.0f;
    return;
  }
  const int64_t dur_ms = np_duration_ms(app);
  const float dur = dur_ms > 0 ? (float)dur_ms : 0.0f;
  const Ui2Slider s = ui2_slider_scrub();
  if (f.down) {
    const int travel_px = s.w - 2 * s.margin;
    const float travel = travel_px > 0 ? (float)travel_px : 1.0f;
    const float coarse = ui2_slider_drag_move(&st.scrub_drag, s, (int)lroundf(f.x));
    if (!st.scrub_fine && f.y - f.y0 > 40.0f) {
      st.scrub_fine = true;
      st.scrub_fine_base = coarse;
      st.scrub_fine_x0 = f.x;
    }
    float frac = coarse;
    if (st.scrub_fine) {
      frac = st.scrub_fine_base + ((f.x - st.scrub_fine_x0) / travel) * 0.25f;
    }
    frac = fclampf(frac, 0.0f, 1.0f);
    if (fabsf(f.x - f.x0) > 1.0f || fabsf(f.y - f.y0) > 1.0f) st.scrub_moved = true;
    st.scrub_ms = frac * dur;
    st.scrub_ms = fclampf(st.scrub_ms, 0.0f, dur);
    app.test_scrub_ms = st.scrub_ms;
    app.test_scrubbing = 1;
    app.test_progress_x = (float)ui2_slider_geom(s, frac).center_x;
    st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
  } else {
    if (st.scrub_moved && dur_ms > 0 &&
        (!np_live_on(app) || (app.live.can_seek && app.live.duration_ms > 0))) {
      ui2_do_seek(app, (int64_t)lroundf(st.scrub_ms));
    }
    ui2_slider_drag_end(&st.scrub_drag);
    st.scrubbing = false;
    st.scrub_fine = false;
    st.scrub_moved = false;
    app.test_scrubbing = 0;
    app.test_scrub_ms = 0.0f;
  }
}

void np_volume_begin(Ui2App &app, NowState &st, const HaloFinger &f) {
  const float maxv = ui2_max_volume_frac(app);
  float frac = fclampf(app.pb.volume / 100.0f, 0.0f, maxv <= 0.0f ? 1.0f : maxv);
  Ui2Slider s = ui2_slider_volume();
  ui2_slider_drag_begin(&st.vol_slider_drag, (int)lroundf(f.x0), frac);
  st.vol_drag = true;
  st.vol_frac = frac;
  app.test_volume_dragging = 1;
  app.test_volume_frac = frac;
  app.test_volume_x = (float)ui2_slider_geom(s, frac).center_x;
}

void np_volume_update(Ui2App &app, NowState &st, const HaloFinger &f) {
  if (!st.vol_drag) return;
  const Ui2Slider s = ui2_slider_volume();
  if (f.down) {
    float nv = ui2_slider_drag_move(&st.vol_slider_drag, s, (int)lroundf(f.x));
    const float maxv = ui2_max_volume_frac(app);
    if (nv > maxv) nv = maxv;
    nv = fclampf(nv, 0.0f, 1.0f);
    if (fabsf(nv - st.vol_frac) > 0.0005f) {
      st.vol_frac = nv;
      int pct = (int)lroundf(nv * 100.0f);
      pct = iclamp(pct, 0, 100);
      if (pct != (int)app.pb.volume) ui2_do_set_volume(app, pct, false);
      app.test_volume_frac = nv;
      app.test_volume_x = (float)ui2_slider_geom(s, nv).center_x;
    }
  } else {
    st.vol_drag = false;
    app.test_volume_dragging = 0;
    st.vol_frac = app.pb.volume / 100.0f;
    app.test_volume_frac = st.vol_frac;
    app.test_volume_x = (float)ui2_slider_geom(s, st.vol_frac).center_x;
  }
}

void np_transport_hold_update(Ui2App &app, NowState &st, const HaloFinger &f) {
  if (st.arm_transport != 1 && st.arm_transport != 3) {
    st.transport_holding = false;
    return;
  }
  if (!f.down || f.dragging || f.owner) {
    if (!f.down || f.dragging) {
      st.transport_holding = false;
    }
    return;
  }
  int zone = 0;
  if (!transport_hit(app, f.x, f.y, &zone) || zone != st.arm_transport) {
    return;
  }
  if ((uint32_t)(halo_ms() - f.t0) < 500u) return;
  if (np_live_on(app) &&
      (!np_transport_active(app, st.arm_transport) || !app.live.can_seek ||
       app.live.duration_ms <= 0)) {
    // Source cannot seek: no hold-seek, but a long press still suppresses the tap.
    st.transport_holding = true;
    return;
  }
  if (!st.transport_holding) {
    st.transport_holding = true;
    st.transport_hold_dir = st.arm_transport == 3 ? 1 : -1;
    int64_t base = np_position_ms(app);
    if (base < 0) base = 0;
    st.transport_hold_base = base;
    st.transport_hold_acc = 0.0f;
    st.transport_last_seek = st.transport_hold_base;
  }
  st.transport_hold_acc += 4.0f * 1000.0f * 0.016f;
  if (st.transport_hold_acc > 100000.0f) st.transport_hold_acc = 100000.0f;
  int64_t target = st.transport_hold_base +
                   (int64_t)lroundf((float)st.transport_hold_dir * st.transport_hold_acc);
  const int64_t dur = np_duration_ms(app);
  if (target < 0) target = 0;
  if (dur > 0 && target > dur) target = dur;
  const int64_t diff = target > st.transport_last_seek ? target - st.transport_last_seek
                                                       : st.transport_last_seek - target;
  if (diff >= 100) {
    st.transport_last_seek = target;
    ui2_do_seek(app, target);
  }
}

// Close the sheet and forget its transient state (idle clean when closed).
void out_reset_transient(NowState &st) {
  st.out_arm = 0;
  st.out_working = false;
  st.out_port_pending = 0;
  st.out_spin_t = 0.0f;
  st.out_spin_idx = 0;
  st.out_msg[0] = 0;
  st.out_confirm_open = false;
  st.out_confirm_arm = 0;
}

void out_finish_done(Ui2App &app, NowState &st) {
  ui2_refresh_playback(app);
  OutOption opts[6];
  const int n = out_build_options(app, opts);
  st.out_selected = out_current_index(app, opts, n);
  out_reset_transient(st);
  st.output_open = false;
  app.dirty = true;
}

void out_fail(Ui2App &app, NowState &st, const char *reason) {
  st.out_working = false;
  st.out_port_pending = 0;
  st.out_spin_t = 0.0f;
  st.out_spin_idx = 0;
  const char *msg = (reason && reason[0]) ? reason : ui2_err_label(HUI_ERR_STATE);
  copy_str_local(st.out_msg, sizeof(st.out_msg), msg);
  ui2_toast_push(app, st.out_msg);
  app.dirty = true;
}

void out_sheet_open(Ui2App &app, NowState &st) {
  st.output_open = true;
  st.output_anim = 0.0f;
  st.out_confirm_open = false;
  st.out_confirm_arm = 0;
  out_reset_transient(st);
  OutOption opts[6];
  const int n = out_build_options(app, opts);
  st.out_selected = out_current_index(app, opts, n);
  st.controls_open = false;
  st.controls_arm = 0;
  st.lyrics_open = false;
  st.lyrics_drag = false;
  st.lyrics_scroll = 0.0f;
  st.lyrics_anim_px = 0.0f;
  st.lyrics_anim_dir = 0;
  st.lyrics_anim_u = 0.0f;
  app.test_sheet_amount = 0.0f;
  app.dirty = true;
}

// Start the existing real output switch flow (same path for a row tap and for
// the dialog's Use Line Out button). Clears nothing else: out_reset_transient
// handles transient state when the sheet closes.
void out_start_switch(Ui2App &app, NowState &st, hui_port port, int row) {
  const int rc = hui_output(port);
  if (rc < 0) {
    out_fail(app, st, ui2_err_label(rc));
    return;
  }
  st.out_working = true;
  st.out_port_pending = (int)port;
  st.out_wait_until_ms = halo_ms() + (uint32_t)kOutputTimeoutMs;
  st.out_spin_t = 0.0f;
  st.out_spin_idx = 0;
  st.out_msg[0] = 0;
  if (row >= 0) st.out_selected = row;
  app.dirty = true;
}

void np_output_touch(Ui2App &app, NowState &st, const HaloFinger &f) {
  HaloFinger &fm = halo_finger;
  if (st.out_confirm_open) {
    // Modal warning dialog: only Cancel / Use Line Out act. Every touch
    // (including outside the dialog and the bar) is claimed by this page so
    // nothing behind the dialog moves or closes.
    if (fm.pressed && !fm.owner) {
      if (halo_finger_claim(&st)) {
        st.out_confirm_arm = 0;
        const Ui2DialogSpec d = out_confirm_spec();
        const int px = (int)lroundf(fm.x0);
        const int py = (int)lroundf(fm.y0);
        if (ui2_touch_hit(ui2_dialog_button_touch(d, 0), px, py))
          st.out_confirm_arm = 1;
        else if (ui2_touch_hit(ui2_dialog_button_touch(d, 1), px, py))
          st.out_confirm_arm = 2;
      }
    }
    if (fm.released && fm.owner == &st) {
      const int arm = st.out_confirm_arm;
      st.out_confirm_arm = 0;
      if (!fm.tap && arm != 0) app.dirty = true;
      if (fm.tap && arm != 0) {
        st.out_confirm_open = false;
        if (arm == 1) {
          // Cancel: output stays exactly as it was, sheet remains open.
          app.dirty = true;
        } else if (arm == 2) {
          OutOption opts[6];
          const int n = out_build_options(app, opts);
          int row = -1;
          for (int i = 0; i < n; i++)
            if (!opts[i].nav_bt && opts[i].port == HUI_PORT_LINEOUT) row = i;
          out_start_switch(app, st, HUI_PORT_LINEOUT, row);
        }
      }
    }
    return;
  }
  if (fm.pressed && !fm.owner) {
    if (halo_finger_claim(&st)) {
      st.out_arm = 0;
      OutOption opts[6];
      const int n = out_build_options(app, opts);
      Ui2InsetSheet sheet;
      sheet.nrows = n;
      const int hit = ui2_inset_hit(sheet, (int)lroundf(fm.x0), (int)lroundf(fm.y0));
      if (hit >= 0 && hit < n)
        st.out_arm = hit + 1;
      else if (hit == UI2_INSET_HIT_CANCEL)
        st.out_arm = 20;
      else
        st.out_arm = 21;  // outside / above card
    }
  }
  if (fm.released && fm.owner == &st) {
    const int arm = st.out_arm;
    st.out_arm = 0;
    if (!fm.tap && arm != 0) app.dirty = true;
    if (fm.tap && arm != 0) {
      if (arm == 20 || arm == 21) {
        // Cancel / outside closes; allowed while working.
        out_reset_transient(st);
        st.output_open = false;
        app.dirty = true;
      } else if (!st.out_working) {
        OutOption opts[6];
        const int n = out_build_options(app, opts);
        const int row = arm - 1;
        if (row >= 0 && row < n) {
          if (opts[row].nav_bt) {
            // Bluetooth on but not connected: close the sheet and open the
            // Bluetooth page (UI3 7.2).
            out_reset_transient(st);
            st.output_open = false;
            Ui2Launch l;
            l.title[0] = 0;
            ui2_nav_push(UI2_SCR_BT, &l, true);
            app.dirty = true;
          } else if (opts[row].current) {
            out_reset_transient(st);
            st.output_open = false;
            app.dirty = true;
          } else if (opts[row].port == HUI_PORT_LINEOUT) {
            // Ask first: Line Out is full level, dangerous for earphones.
            st.out_confirm_open = true;
            st.out_confirm_arm = 0;
            app.dirty = true;
          } else {
            out_start_switch(app, st, opts[row].port, row);
          }
        }
      }
    }
  }
  (void)f;
}

void np_touch_update(Ui2App &app, Ui2Page &page, NowState &st, float dt) {
  (void)page;
  (void)dt;
  HaloFinger &f = halo_finger;
  const bool output_blocking = st.output_open || st.output_anim > 0.05f;
  if (output_blocking) {
    np_output_touch(app, st, f);
    // Keep transport/volume from acting while the sheet is up.
    if (!f.down) st.arm_transport = 0;
    return;
  }
  if (f.pressed && !f.owner) {
    st.arm_transport = 0;
    st.arm_speaker = 0;
    st.arm_cover = 0;
    st.controls_arm = 0;
    st.lyrics_tap_armed = false;
    // UI3 7.1: volume touch x 0..300 y 436..480; Output touch x 300..360
    // y 436..480. A drag starting in Output still turns the volume; only a
    // tap opens the output sheet.
    const bool speaker_hit = f.x0 >= 300.0f && f.x0 < 360.0f && f.y0 >= 436.0f &&
                             f.y0 < 480.0f;
    if (f.y0 >= (float)kVolY && f.y0 < 480.0f) {
      if (speaker_hit) st.arm_speaker = 2;
      if (!app.pb.volume_fixed) {
        if (halo_finger_claim(&st)) np_volume_begin(app, st, f);
      } else if (speaker_hit) {
        halo_finger_claim(&st);
      }
    } else if (transport_hit(app, f.x0, f.y0, &st.arm_transport)) {
      st.transport_holding = false;
    } else if (st.lyrics_open) {
      if (f.y0 >= (float)kCoverY && f.y0 < 388.0f) st.lyrics_tap_armed = true;
    } else if (st.controls_open || st.controls_anim > 0.5f) {
      const bool live = np_live_on(app);
      if (f.y0 >= 108.0f && f.y0 < 154.0f) {
        const bool can_scrub = live ? (app.live.can_seek && app.live.duration_ms > 0)
                                    : true;
        if (can_scrub) {
          if (halo_finger_claim(&st)) np_scrub_begin(app, st, f);
        }
      } else if (f.y0 >= 154.0f && f.y0 < 206.0f) {
        if (!live) {
          int idx = (int)(f.x0 / 72.0f);
          if (idx >= 0 && idx < 5) st.controls_arm = idx + 1;
        }
        st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
      } else if (f.y0 >= (float)kControlsY1 && f.y0 < 388.0f) {
        st.arm_cover = 2;  // tap cover below the sheet hides controls
      }
    } else {
      if (f.y0 >= (float)kCoverY && f.y0 < 388.0f) st.arm_cover = 1;
    }
  }

  if (st.scrubbing) np_scrub_update(app, st, f);
  if (st.vol_drag) np_volume_update(app, st, f);
  np_transport_hold_update(app, st, f);

  // Lyrics vertical scroll drag (tap returns controls). UI3 3.3/7.1: the
  // quick-panel pull zone is y0..97, so the lyrics scroll drag starts only at
  // y >= kCoverY (98); this is the only lyric drag path.
  if (st.lyrics_open) {
    if (f.drag_start && !f.horiz && !f.owner && f.y0 >= (float)kCoverY && f.y0 < 374.0f) {
      if (halo_finger_claim(&st)) {
        st.lyrics_drag = true;
        st.lyrics_scroll_base = st.lyrics_scroll;
        st.lyrics_tap_armed = false;
      }
    }
    if (st.lyrics_drag && f.owner == &st) {
      if (f.down) {
        float ns = st.lyrics_scroll_base + (f.y - f.y0);
        ns = fclampf(ns, -260.0f, 260.0f);
        if (fabsf(ns - st.lyrics_scroll) > 0.01f) {
          st.lyrics_scroll = ns;
          app.dirty = true;
        }
      } else {
        st.lyrics_drag = false;
      }
    }
  }

  if (f.released) {
    if (st.arm_speaker == 2 && f.tap && (!f.owner || f.owner == &st)) {
      out_sheet_open(app, st);
    } else if (st.arm_cover && f.tap && !f.owner) {
      if (st.lyrics_open) {
        st.lyrics_open = false;
        st.lyrics_drag = false;
        st.lyrics_scroll = 0.0f;
        st.lyrics_anim_px = 0.0f;
        st.lyrics_anim_dir = 0;
        st.lyrics_anim_u = 0.0f;
        st.lyrics_force_loading = false;
        st.lyrics_force_unavailable = false;
        st.controls_open = true;
        st.controls_anim = 1.0f;
        st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
        app.test_sheet_amount = 1.0f;
        app.dirty = true;
      } else if (st.arm_cover == 2) {
        if (st.controls_open) {
          st.controls_open = false;
          app.dirty = true;
        }
      } else if (st.arm_cover == 1) {
        if (!st.lyrics_open) {
          st.controls_open = true;
          st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
          app.dirty = true;
        }
      }
    } else if (st.controls_arm && f.tap && !f.owner && st.controls_open && !np_live_on(app)) {
      const int act = st.controls_arm;
      st.controls_arm = 0;
      if (act == 1) {
        ui2_do_cycle_repeat(app);
      } else if (act == 2) {
        ui2_do_toggle_shuffle(app);
      } else if (act == 3) {
        ui2_do_toggle_favorite(app, app.track_id);
      } else if (act == 4) {
        st.controls_open = false;
        st.controls_anim = 0.0f;
        st.lyrics_open = true;
        st.lyrics_scroll = 0.0f;
        st.lyrics_anim_px = 0.0f;
        st.lyrics_anim_dir = 0;
        st.lyrics_anim_u = 0.0f;
        st.lyrics_force_loading = false;
        st.lyrics_force_unavailable = false;
        ui2_lyrics_start(app);
        app.test_sheet_amount = 0.0f;
      } else if (act == 5) {
        st.controls_open = false;
        st.controls_anim = 0.0f;
        Ui2Launch l;
        l.title[0] = 0;
        ui2_nav_push(UI2_SCR_QUEUE, &l, true);
      }
      st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
      app.dirty = true;
    } else if (st.arm_transport && f.tap && !f.owner && !st.transport_holding) {
      const int act = st.arm_transport;
      st.arm_transport = 0;
      if (act == 1) {
        if (!np_live_on(app) || np_transport_active(app, 1)) ui2_do_prev(app);
      } else if (act == 2) {
        if (np_live_on(app)) {
          if (np_transport_active(app, 2)) ui2_do_toggle_play(app);
        } else if (app.has_track) {
          ui2_do_toggle_play(app);
        } else {
          hui_play();
          ui2_refresh_playback(app);
        }
      } else if (act == 3) {
        if (!np_live_on(app) || np_transport_active(app, 3)) ui2_do_next(app);
      }
      app.dirty = true;
    } else if (st.lyrics_tap_armed && f.tap && !f.owner) {
      st.lyrics_tap_armed = false;
      st.lyrics_open = false;
      st.lyrics_drag = false;
      st.lyrics_scroll = 0.0f;
      st.lyrics_anim_px = 0.0f;
      st.lyrics_anim_dir = 0;
      st.lyrics_anim_u = 0.0f;
      st.lyrics_force_loading = false;
      st.lyrics_force_unavailable = false;
      st.controls_open = true;
      st.controls_anim = 1.0f;
      st.controls_until_ms = halo_ms() + (uint32_t)kControlsHoldMs;
      app.test_sheet_amount = 1.0f;
      app.dirty = true;
    }
  }
  if (!f.down) {
    st.arm_speaker = 0;
    st.arm_cover = 0;
    if (f.released || !f.down) st.arm_transport = 0;
  }
}

void np_update(Ui2App &app, Ui2Page &page, NowState &st, float dt) {
  bool dirty = false;
  const bool live = np_live_on(app);
  if (ensure_np_cover(app, st.no_cover_forced || live)) dirty = true;
  np_sync_marquee(app, st, halo_finger.down, dt, dirty);
  if (st.scrubbing && live && (!app.live.can_seek || app.live.duration_ms <= 0)) {
    ui2_slider_drag_end(&st.scrub_drag);
    st.scrubbing = false;
    st.scrub_fine = false;
    st.scrub_moved = false;
    app.test_scrubbing = 0;
    app.test_scrub_ms = 0.0f;
    dirty = true;
  }

  // Lyrics lifecycle on track change / late track info / late load.
  if (st.lyrics_open && !st.lyrics_force_loading) {
    const bool track_changed = app.track_id != app.lyrics_track && app.track_id != 0;
    const bool wait_track_ready = app.lyrics_state == 5 && app.has_track && app.track_id != 0 &&
                                  app.lyrics_track == app.track_id;
    if (track_changed || wait_track_ready) {
      ui2_lyrics_start(app);
      st.lyrics_scroll = 0.0f;
      st.lyrics_anim_px = 0.0f;
      st.lyrics_anim_dir = 0;
      st.lyrics_anim_u = 0.0f;
      dirty = true;
    }
  }
  if (st.lyrics_open) {
    const int64_t pos = (int64_t)app.pb.position_ms;
    const int cur = ui2_lyrics_current_line(app, pos);
    const int stt = app.lyrics_state;
    const int cnt = app.lyrics_count;
    if (cur != st.last_lyrics_cur || stt != st.last_lyrics_state || cnt != st.last_lyrics_count ||
        app.lyrics_track != st.last_lyrics_track) {
      if (cur >= 0 && st.last_lyrics_cur >= 0 && cur == st.last_lyrics_cur + 1) {
        st.lyrics_anim_dir = 1;
        st.lyrics_anim_u = 0.0f;
        st.lyrics_anim_px = (float)kLyricsLinePitch;
      } else if (cur >= 0 && st.last_lyrics_cur >= 0 && cur == st.last_lyrics_cur - 1) {
        st.lyrics_anim_dir = -1;
        st.lyrics_anim_u = 0.0f;
        st.lyrics_anim_px = -(float)kLyricsLinePitch;
      }
      st.last_lyrics_cur = cur;
      st.last_lyrics_state = stt;
      st.last_lyrics_count = cnt;
      st.last_lyrics_track = app.lyrics_track;
      dirty = true;
    }
    if (st.lyrics_anim_dir != 0) {
      // Quad out over 10 frames (166.7 ms): displacement from the old line is
      // 42 * (1 - (1-u)^2). The offset added to the settled line positions is
      // the remaining 42 * (1-u)^2, so it reaches exactly 0 at the end.
      if (dt > 0.0f)
        st.lyrics_anim_u += dt / kLyricsAnimSec;
      else
        st.lyrics_anim_u = 1.0f;
      if (st.lyrics_anim_u >= 1.0f) {
        st.lyrics_anim_u = 1.0f;
        st.lyrics_anim_dir = 0;
        st.lyrics_anim_px = 0.0f;
      } else {
        const float remain = 1.0f - quad_out(st.lyrics_anim_u);
        st.lyrics_anim_px = (float)st.lyrics_anim_dir * (float)kLyricsLinePitch * remain;
      }
      dirty = true;
    } else if (st.lyrics_anim_px != 0.0f) {
      st.lyrics_anim_px = 0.0f;
      dirty = true;
    }
  }

  // Controls overlay fade and 5 s auto-hide.
  const float old_ca = st.controls_anim;
  const float ca_target = st.controls_open ? 1.0f : 0.0f;
  if (st.controls_anim != ca_target) {
    const float step = dt > 0.0f ? dt / ((float)kControlsFadeMs / 1000.0f) : 1.0f;
    if (st.controls_anim < ca_target) {
      st.controls_anim += step;
      if (st.controls_anim > ca_target) st.controls_anim = ca_target;
    } else {
      st.controls_anim -= step;
      if (st.controls_anim < ca_target) st.controls_anim = ca_target;
    }
  }
  if (st.controls_anim != old_ca) dirty = true;
  if (st.controls_open && !st.lyrics_open && !st.output_open && !halo_finger.down &&
      (int32_t)(halo_ms() - st.controls_until_ms) >= 0) {
    st.controls_open = false;
    st.controls_arm = 0;
    dirty = true;
  }

  // Output sheet slide + waiting spinner.
  const float old_oa = st.output_anim;
  const float oa_target = st.output_open ? 1.0f : 0.0f;
  if (st.output_anim != oa_target) {
    const float osec = oa_target > st.output_anim ? ((float)kOutputSlideMs / 1000.0f) : 0.20f;
    const float step = dt > 0.0f ? dt / osec : 1.0f;
    if (st.output_anim < oa_target) {
      st.output_anim += step;
      if (st.output_anim > oa_target) st.output_anim = oa_target;
    } else {
      st.output_anim -= step;
      if (st.output_anim < oa_target) st.output_anim = oa_target;
    }
  }
  if (st.output_anim != old_oa) dirty = true;
  // Working spinner (busy_0..11, dirty only while a switch is in flight) and
  // 5 s timeout -> failed old tick + reason words.
  if (st.out_working) {
    st.out_spin_t += dt;
    const int idx = (int)(st.out_spin_t / 0.083f) % 12;
    if (idx != st.out_spin_idx) {
      st.out_spin_idx = idx;
      dirty = true;
    }
    if ((int32_t)(halo_ms() - st.out_wait_until_ms) >= 0) {
      out_fail(app, st, ui2_err_label(HUI_ERR_TIMEOUT));
      dirty = true;
    }
  }
  if (!st.output_open && st.output_anim <= 0.0f) {
    // Idle clean when closed: no spinner, message or arm state left over.
    if (st.out_working || st.out_port_pending || st.out_spin_idx || st.out_arm || st.out_msg[0])
      out_reset_transient(st);
  }

  np_touch_update(app, page, st, dt);

  // Lyrics dark panel built once per media/art from the shared soft field.
  if (st.lyrics_open) {
    if (ensure_np_dark()) dirty = true;
  }

  // Motion / geometry hooks for host tests.
  app.test_sheet_amount = (st.output_open || st.output_anim > 0.001f) ? st.output_anim : st.controls_anim;
  app.test_scrubbing = st.scrubbing ? 1 : 0;
  if (st.scrubbing) {
    app.test_scrub_ms = st.scrub_ms;
  }
  float frac = 0.0f;
  const int64_t dur = np_duration_ms(app);
  int64_t pos = st.scrubbing ? (int64_t)lroundf(st.scrub_ms) : np_position_ms(app);
  if (pos < 0) pos = 0;
  if (dur > 0) frac = fclampf((float)pos / (float)dur, 0.0f, 1.0f);
  app.test_progress_x = (float)ui2_slider_geom(ui2_slider_scrub(), frac).center_x;
  if (!st.vol_drag) {
    st.vol_frac = app.pb.volume / 100.0f;
    app.test_volume_dragging = 0;
    app.test_volume_frac = st.vol_frac;
    app.test_volume_x = (float)ui2_slider_geom(ui2_slider_volume(), st.vol_frac).center_x;
  }
  if (dirty) app.dirty = true;
}

// ---------------------------------------------------------------------------
// Queue update / input
// ---------------------------------------------------------------------------
void queue_activate_row(Ui2App &app, Ui2Page &page, NowState &st, int row, bool from_np_mode) {
  if (row < 0 || row >= app.pb.count) return;
  ui2_do_queue_jump(app, row);
  if (from_np_mode) {
    // Old in-page queue panel closed back to the cover after a jump.
    st.menu_row = -1;
    st.pressed_row = -1;
    st.delete_arm_row = -1;
    st.edit_mode = false;
    st.toolbar_open = false;
    if (page.screen == UI2_SCR_NOW_PLAYING) page.launch.mode = UI2_NP_MODE_NORMAL;
  }
  app.dirty = true;
}

void queue_pl_select(Ui2App &app, NowState &st, int idx) {
  if (!st.menu_pl_open) return;
  if (st.menu_pl_ready && st.menu_pl_count > 0 && st.menu_pl_handle &&
      idx >= 0 && idx < imin(6, st.menu_pl_count)) {
    hui_row pr;
    memset(&pr, 0, sizeof(pr));
    if (hui_list_rows(st.menu_pl_handle, idx, 1, &pr) == 1 && pr.id && st.menu_song_id) {
      if (hui_playlist_add(pr.id, HUI_LIB_SONGS, st.menu_song_id) == HUI_OK)
        ui2_toast_push(app, "Added to playlist");
    }
  }
  queue_pl_close(st);
}

void queue_menu_action(Ui2App &app, Ui2Page &page, NowState &st, int opt) {
  (void)page;
  const int row_idx = st.menu_row;
  st.menu_arm = 0;
  if (row_idx < 0) {
    st.menu_row = -1;
    queue_pl_close(st);
    return;
  }
  hui_row row;
  memset(&row, 0, sizeof(row));
  if (hui_queue_rows(row_idx, 1, &row) != 1) {
    st.menu_row = -1;
    queue_pl_close(st);
    return;
  }
  if (opt == 2) {  // Add to Playlist: open the playlist chooser in-menu
    st.menu_row = row_idx;
    st.menu_song_id = row.id;
    copy_str_local(st.menu_title, sizeof(st.menu_title), "Add to Playlist");
    queue_pl_open(st);
    app.dirty = true;
    return;
  }
  st.menu_row = -1;
  queue_pl_close(st);
  switch (opt) {
    case 0:  // Play Next
      if (hui_enqueue(HUI_LIB_SONGS, row.id, HUI_QUEUE_NEXT) == HUI_OK)
        ui2_toast_push(app, "Playing next");
      ui2_refresh_playback(app);
      break;
    case 1:  // Add to Queue
      if (hui_enqueue(HUI_LIB_SONGS, row.id, HUI_QUEUE_LAST) == HUI_OK)
        ui2_toast_push(app, "Added to queue");
      ui2_refresh_playback(app);
      break;
    case 2:  // handled above
      break;
    case 3:  // Favourite
      ui2_do_toggle_favorite(app, row.id);
      break;
    case 4: {  // Go to Album
      hui_track t;
      if (hui_get_track(row.id, &t) == HUI_OK && t.album_id != 0) {
        Ui2Launch l;
        l.id = t.album_id;
        l.art = t.art;
        l.kind = HUI_LIB_SONGS;
        l.parent_kind = HUI_LIB_ALBUMS;
        l.parent = t.album_id;
        l.query.kind = HUI_LIB_SONGS;
        l.query.parent_kind = HUI_LIB_ALBUMS;
        l.query.parent = t.album_id;
        l.query.sort = HUI_SORT_NAME;
        l.has_query = true;
        if (t.album[0]) copy_str_local(l.title, sizeof(l.title), t.album);
        ui2_nav_push(UI2_SCR_ALBUM_PAGE, &l, true);
      }
      break;
    }
    case 5: {  // Song Info: real facts page (own pushed view inside this module)
      if (row.id) {
        Ui2Launch l;
        l.mode = kQueueModeSongInfo;
        l.id = row.id;
        copy_str_local(l.title, sizeof(l.title), "Song Info");
        ui2_nav_push(UI2_SCR_QUEUE, &l, true);
      }
      break;
    }
    default:
      break;
  }
  app.dirty = true;
}

void queue_menu_touch(Ui2App &app, Ui2Page &page, NowState &st, const HaloFinger &f) {
  HaloFinger &fm = halo_finger;
  if (fm.pressed && !fm.owner) {
    if (halo_finger_claim(&st)) {
      st.menu_arm = 0;
      const int actions = queue_menu_rows(st);
      Ui2InsetSheet sheet;
      sheet.nrows = actions + 1;  // grey song head + action rows
      const int hit = ui2_inset_hit(sheet, (int)lroundf(fm.x0), (int)lroundf(fm.y0));
      if (hit == UI2_INSET_HIT_CANCEL)
        st.menu_arm = 20;
      else if (hit == UI2_INSET_HIT_OUTSIDE)
        st.menu_arm = 21;
      else if (hit == 0)
        st.menu_arm = 22;  // grey song head row closes the menu
      else
        st.menu_arm = hit;  // sheet row i>=1 -> action i-1 (arm i)
    }
  }
  if (fm.released && fm.owner == &st) {
    const int arm = st.menu_arm;
    st.menu_arm = 0;
    if (!fm.tap && arm != 0) app.dirty = true;
    if (fm.tap && arm != 0) {
      if (arm == 20 || arm == 21 || arm == 22) {
        queue_pl_close(st);
        st.menu_row = -1;
        st.menu_arm = 0;
        app.dirty = true;
      } else if (arm >= 1 && arm <= 6) {
        if (st.menu_pl_open) {
          queue_pl_select(app, st, arm - 1);
          st.menu_row = -1;
          st.menu_arm = 0;
          st.pressed_row = -1;
          app.dirty = true;
        } else {
          queue_menu_action(app, page, st, arm - 1);
        }
      } else {
        st.menu_arm = 0;
      }
    }
  }
  (void)f;
}

void queue_update(Ui2App &app, Ui2Page &page, NowState &st, bool from_np_mode, float dt) {
  HaloFinger &f = halo_finger;
  bool dirty = ensure_np_cover(app, false);
  const int count = app.pb.count > 0 ? app.pb.count : 0;
  queue_sync_list(app, page, st, false);

  if (st.menu_row >= 0) {
    // Row menu / playlist chooser is modal inside the queue page.
    queue_pl_poll(st, dirty);
    queue_menu_touch(app, page, st, f);
    if (dirty) app.dirty = true;
    return;
  }

  const int rows_top = st.toolbar_open ? kQueueToolbarRowsY : kQueueRowsY;
  if (f.pressed && !f.owner) {
    st.pressed_row = -1;
    st.q_arm_tool = 0;
    st.pull_ready = false;
    if (st.toolbar_open && f.y0 >= 32.0f && f.y0 < 84.0f) {
      if (f.x0 < 120.0f) {
        st.q_arm_tool = 1;
        halo_finger_claim(&st);
      } else if (f.x0 >= 240.0f) {
        st.q_arm_tool = 2;
        halo_finger_claim(&st);
      } else {
        halo_finger_claim(&st);
        st.q_arm_tool = 0;
      }
    } else if (f.y0 >= (float)rows_top && f.y0 < 480.0f) {
      st.delete_pressed = false;
      bool handled_delete = false;
      if (st.edit_mode && st.delete_arm_row >= 0) {
        const int top = (int)lroundf(page.list.list.scroll);
        const int ry = top + st.delete_arm_row * kQueueRowH;
        if (f.x0 >= 256.0f && f.x0 < 360.0f && f.y0 >= (float)(ry + 64) &&
            f.y0 < (float)(ry + 128)) {
          if (halo_finger_claim(&st)) {
            st.pressed_row = st.delete_arm_row;
            st.delete_pressed = true;
            handled_delete = true;
          }
        }
      }
      const int row = queue_row_at(page, st, count, f.x0, f.y0);
      if (!handled_delete && row >= 0) {
        if (st.edit_mode) {
          if (f.x0 >= 0.0f && f.x0 < 52.0f) {
            if (halo_finger_claim(&st)) st.pressed_row = row;
          } else if (f.x0 >= 308.0f && f.x0 < 360.0f) {
            if (halo_finger_claim(&st)) {
              st.pressed_row = row;
              st.grip_row = row;
              st.grip_to = row;
              st.grip_y0 = f.y0;
            }
          }
        } else {
          st.pressed_row = row;
        }
      }
    }
  }

  // Toolbar button press visual.
  if (st.q_arm_tool && !f.down) {
    // handled on release below
  }

  // Edit mode row actions: minus / delete / grip.
  if (st.edit_mode && st.pressed_row >= 0) {
    const int row = st.pressed_row;
    if (f.released && f.tap && f.owner == &st) {
      if (st.delete_pressed) {
        st.delete_pressed = false;
        if (st.delete_arm_row >= 0) {
          if (hui_queue_remove(st.delete_arm_row) == HUI_OK) {
            ui2_refresh_playback(app);
            st.q_summary_valid = false;
            st.delete_arm_row = -1;
            st.last_list_count = -1;
            dirty = true;
          }
        }
        st.pressed_row = -1;
        if (dirty) app.dirty = true;
        return;
      } else if (st.grip_row >= 0) {
        if (st.grip_to != st.grip_row) {
          if (hui_queue_move(st.grip_row, st.grip_to) == HUI_OK) {
            ui2_refresh_playback(app);
            st.q_summary_valid = false;
            dirty = true;
          }
        }
        st.grip_row = -1;
        st.grip_to = -1;
      } else if (st.delete_arm_row == row && f.x0 >= 256.0f && f.x0 < 360.0f) {
        // Fallback when the button hit was mapped through the row grid.
        // Delete button touch region for this row: x 256..360, y + 64..+ 128.
        const int top = (int)lroundf(page.list.list.scroll);
        const int ry = top + row * kQueueRowH;
        if (f.x0 >= 256.0f && f.x0 < 360.0f && f.y0 >= (float)(ry + 64) &&
            f.y0 < (float)(ry + 128)) {
          if (hui_queue_remove(row) == HUI_OK) {
            ui2_refresh_playback(app);
            st.q_summary_valid = false;
            st.delete_arm_row = -1;
            st.last_list_count = -1;
            dirty = true;
          }
        } else {
          st.delete_arm_row = -1;
          dirty = true;
        }
      } else if (f.x0 >= 0.0f && f.x0 < 52.0f) {
        st.delete_arm_row = row;
        dirty = true;
      }
      st.pressed_row = -1;
    } else if (f.released && f.owner == &st) {
      if (st.grip_row >= 0) {
        if (st.grip_to != st.grip_row) {
          if (hui_queue_move(st.grip_row, st.grip_to) == HUI_OK) {
            ui2_refresh_playback(app);
            st.q_summary_valid = false;
            dirty = true;
          }
        }
        st.grip_row = -1;
        st.grip_to = -1;
      }
      st.pressed_row = -1;
    } else if (!f.down) {
      st.pressed_row = -1;
    }
    if (st.grip_row >= 0 && f.down && f.owner == &st) {
      int to = st.grip_row + (int)lroundf((f.y - st.grip_y0) / (float)kQueueRowH);
      to = iclamp(to, 0, count > 0 ? count - 1 : 0);
      if (to != st.grip_to) {
        st.grip_to = to;
        dirty = true;
      }
    }
  }

  // List scroll / fling.
  const bool take_touch = !st.q_arm_tool && st.grip_row < 0;
  const float prev_scroll = page.list.list.scroll;
  if (take_touch) halo_list_update(page.list.list, dt, true, false);
  if (page.list.list.scroll != prev_scroll) dirty = true;
  if (page.list.list.moving) dirty = true;

  // Pull down for the Edit/Clear toolbar.
  if (f.down && f.owner == &page.list.list &&
      page.list.list.scroll > page.list.list.top + 20.0f) {
    st.pull_ready = true;
  }
  if (st.pull_ready && f.released) {
    st.pull_ready = false;
    if (!st.toolbar_open) {
      st.toolbar_open = true;
      st.edit_mode = false;
      st.last_top_y = -1;
      st.last_list_count = -1;
      dirty = true;
    }
  }

  // Long press on a row opens the row menu.
  if (!st.edit_mode && !st.toolbar_open && st.pressed_row >= 0 && f.down && !f.dragging &&
      !f.owner && (uint32_t)(halo_ms() - f.t0) >= 500u) {
    if (halo_finger_claim(&st)) {
      const int row = st.pressed_row;
      hui_row qr;
      memset(&qr, 0, sizeof(qr));
      if (hui_queue_rows(row, 1, &qr) == 1) {
        queue_pl_close(st);
        copy_str_local(st.menu_title, sizeof(st.menu_title), qr.title);
        st.menu_song_id = qr.id;
        st.menu_row = row;
        st.menu_arm = 0;
        st.pressed_row = -1;
        dirty = true;
      }
    }
  }

  // Toolbar tap actions.
  if (st.q_arm_tool && f.released) {
    const int arm = st.q_arm_tool;
    st.q_arm_tool = 0;
    if (f.tap && f.owner == &st) {
      if (arm == 1) {
        if (hui_queue_clear() == HUI_OK) {
          ui2_refresh_playback(app);
          st.q_summary_valid = false;
          st.last_list_count = -1;
          st.delete_arm_row = -1;
          dirty = true;
        }
      } else if (arm == 2) {
        if (!st.edit_mode) {
          st.edit_mode = true;
          st.delete_arm_row = -1;
        } else {
          st.edit_mode = false;
          st.toolbar_open = false;
          st.delete_arm_row = -1;
          st.last_top_y = -1;
          st.last_list_count = -1;
        }
        dirty = true;
      }
    }
    st.pressed_row = -1;
  }

  // Row tap jump (outside edit mode / toolbar).
  if (!st.edit_mode && !st.toolbar_open && !st.q_arm_tool && f.released && f.tap && !f.owner &&
      st.pressed_row >= 0) {
    const int row = st.pressed_row;
    st.pressed_row = -1;
    queue_activate_row(app, page, st, row, from_np_mode);
  }
  if (!f.down) {
    if (!st.q_arm_tool) st.pressed_row = -1;
    if (!f.released) st.q_arm_tool = 0;
    if (!f.released) st.delete_pressed = false;
  }
  if (dirty) app.dirty = true;
}

// ---------------------------------------------------------------------------
// Ops entry points
// ---------------------------------------------------------------------------
void now_enter(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  st = NowState{};
  ui2_refresh_playback(app);
  app.test_scrubbing = 0;
  app.test_scrub_ms = 0.0f;
  app.test_volume_dragging = 0;
  if (page.screen == UI2_SCR_QUEUE && page.launch.mode == kQueueModeSongInfo) {
    if (page.title[0] == 0) copy_str_local(page.title, sizeof(page.title), "Song Info");
    info_build(page.launch.id);
    st.info_max_scroll = imax(0, g_info_content_h - 340);
    st.info_scroll = 0;
    st.info_drag = false;
    st.info_close_arm = false;
  } else if (page.screen == UI2_SCR_QUEUE) {
    st.force_loading = (page.launch.arg & 1) != 0;
    st.toolbar_open = (page.launch.mode == 1) || ((page.launch.arg & 2) != 0);
    st.edit_mode = (page.launch.mode == 1);
    queue_sync_list(app, page, st, true);
    g_np_probe = true;
    if (app.tr.art) np_clear_fail(app.tr.art, 0);
    ensure_np_cover(app, false);
  } else {
    const int mode = page.launch.mode;
    const int arg = page.launch.arg;
    if (arg & 1) st.no_cover_forced = true;
    if (mode != UI2_NP_MODE_QUEUE && (arg & 2)) {
      st.output_open = true;
      st.output_anim = 1.0f;
      out_reset_transient(st);
    }
    if (mode == UI2_NP_MODE_CONTROLS) {
      st.controls_open = true;
      st.controls_anim = 1.0f;
      st.controls_until_ms = halo_ms() + 400000u;
    } else if (mode == UI2_NP_MODE_LYRICS || mode == UI2_NP_MODE_LYRICS_UNAVAILABLE) {
      st.lyrics_open = true;
      st.lyrics_force_loading = (arg & 4) != 0;
      st.lyrics_force_unavailable = mode == UI2_NP_MODE_LYRICS_UNAVAILABLE;
      if (!st.lyrics_force_loading && !st.lyrics_force_unavailable) ui2_lyrics_start(app);
    } else if (mode == UI2_NP_MODE_QUEUE) {
      // In-page queue: arg bit 2 opens the Edit/Clear toolbar (pull-down state).
      st.toolbar_open = (arg & 2) != 0;
      st.edit_mode = false;
      queue_sync_list(app, page, st, true);
    }
    {
      OutOption oo[6];
      const int on = out_build_options(app, oo);
      st.out_selected = out_current_index(app, oo, on);
    }
    st.vol_frac = app.pb.volume / 100.0f;
    g_np_probe = true;
    if (app.tr.art) np_clear_fail(app.tr.art, 0);
    const bool enter_live = np_live_on(app);
    if (ensure_np_cover(app, mode == UI2_NP_MODE_QUEUE ? false : (st.no_cover_forced || enter_live)))
      app.dirty = true;
    bool marq_dirty = false;
    np_sync_marquee(app, st, false, 0.0f, marq_dirty);
    if (marq_dirty) app.dirty = true;
    if (st.lyrics_open) ensure_np_dark();
    const int64_t dur = np_duration_ms(app);
    const int64_t pos = np_position_ms(app);
    const float frac = dur > 0 ? fclampf((float)pos / (float)dur, 0.0f, 1.0f) : 0.0f;
    app.test_progress_x = (float)ui2_slider_geom(ui2_slider_scrub(), frac).center_x;
    app.test_volume_frac = st.vol_frac;
    app.test_volume_x = (float)ui2_slider_geom(ui2_slider_volume(), st.vol_frac).center_x;
    app.test_sheet_amount = (st.output_open || st.output_anim > 0.001f)
                                ? st.output_anim
                                : st.controls_anim;
  }
  app.dirty = true;
}

void now_update_np(Ui2App &app, Ui2Page &page, float dt) {
  NowState &st = now_state(page);
  if (page.launch.mode == UI2_NP_MODE_QUEUE) {
    queue_update(app, page, st, true, dt);
    return;
  }
  np_update(app, page, st, dt);
}

void now_update_queue(Ui2App &app, Ui2Page &page, float dt) {
  NowState &st = now_state(page);
  if (page.launch.mode == kQueueModeSongInfo) {
    info_update(app, page, st);
    return;
  }
  queue_update(app, page, st, false, dt);
}

void now_draw_np(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  if (page.launch.mode == UI2_NP_MODE_QUEUE) {
    // In-page queue (legacy queue_panel / now_playing_queue state).
    if (st.last_list_count < 0) queue_sync_list(app, page, st, true);
    draw_queue_content(app, page, st);
    return;
  }
  draw_now_playing(app, page, st);
}

void now_draw_queue(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  if (page.launch.mode == kQueueModeSongInfo) {
    draw_info_page(app, page, st);
    return;
  }
  if (st.last_list_count < 0) queue_sync_list(app, page, st, true);
  draw_queue_content(app, page, st);
}

void now_leave(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  queue_pl_close(st);
  if (page.screen == UI2_SCR_NOW_PLAYING || page.screen == UI2_SCR_QUEUE) {
    app.test_scrubbing = 0;
    app.test_scrub_ms = 0.0f;
    app.test_volume_dragging = 0;
    if (st.scrub_drag.active) ui2_slider_drag_end(&st.scrub_drag);
    if (st.vol_slider_drag.active) ui2_slider_drag_end(&st.vol_slider_drag);
    app.test_sheet_amount = 0.0f;
  }
}

void now_event(Ui2App &app, Ui2Page &page, const hui_event &ev) {
  NowState &st = now_state(page);
  if (ev.type == HUI_EV_ART) {
    // Remember which size/id arrived so the next probe calls hui_art once for
    // the ready size (312 first) without polling while a request is pending.
    if (ev.value > 0) {
      np_note_art_ready(ev.id, ev.value);
    } else if (ev.value < 0 && ev.id) {
      // Engine art error: core already cleared pending for this art; mark the
      // sizes we were waiting on as failed so the 240/360 fallback runs.
      const uint8_t bits = (ev.id == g_np_art && g_np_wait_mask) ? g_np_wait_mask
                                                                  : kPxBit312;
      np_note_art_fail(ev.id, bits);
    }
    g_np_probe = true;
    if (ev.value > 0) app.dirty = true;
  } else if (ev.type == HUI_EV_QUEUE) {
    st.q_summary_valid = false;
    st.last_list_count = -1;
    app.dirty = true;
  } else if (ev.type == HUI_EV_TRACK) {
    if (st.lyrics_open && !st.lyrics_force_loading && !st.lyrics_force_unavailable) {
      if (app.track_id != app.lyrics_track) ui2_lyrics_start(app);
    }
    app.dirty = true;
  } else if (ev.type == HUI_EV_LYRICS) {
    app.dirty = true;
  } else if (ev.type == HUI_EV_LIST) {
    // Playlist chooser inside the queue menu (not a page.list query).
    if (st.menu_pl_open && st.menu_pl_handle && st.menu_pl_handle == ev.id) {
      st.menu_pl_count = ev.value >= 0 ? ev.value : 0;
      st.menu_pl_ready = true;
      queue_pl_cache(st);
      app.dirty = true;
    }
  } else if (ev.type == HUI_EV_PORT) {
    // Output port changed: refresh the snapshot (tick also does) and finish a
    // working switch: tick moves to the new port and the sheet shuts.
    ui2_refresh_playback(app);
    if (st.out_working && st.output_open) {
      out_finish_done(app, st);
    } else {
      OutOption oo[6];
      const int on = out_build_options(app, oo);
      st.out_selected = out_current_index(app, oo, on);
      app.dirty = true;
    }
  } else if (ev.type == HUI_EV_OUTPUT) {
    // Answers to hui_output(): id = port asked, value = HUI_OUT_WORKING,
    // HUI_OUT_DONE or negative error; text = reason on failure.
    const bool matches = st.out_working && (int)ev.id == st.out_port_pending;
    if (ev.value == HUI_OUT_WORKING) {
      if (st.out_working && matches) app.dirty = true;
    } else if (ev.value == HUI_OUT_DONE) {
      if (st.out_working && (matches || st.output_open)) out_finish_done(app, st);
      else ui2_refresh_playback(app);
    } else if (ev.value < 0) {
      if (matches) {
        out_fail(app, st, ev.text[0] ? ev.text : ui2_err_label(ev.value));
      }
    }
  } else if (ev.type == HUI_EV_LIVE) {
    app.dirty = true;
  } else if (ev.type == HUI_EV_SETTING || ev.type == HUI_EV_SERVICES) {
    app.dirty = true;
  }
}

bool now_back_blocked(Ui2App &app, Ui2Page &page) {
  NowState &st = now_state(page);
  if (page.screen == UI2_SCR_NOW_PLAYING) {
    return st.output_open || st.output_anim > 0.05f;
  }
  if (page.screen == UI2_SCR_QUEUE || page.launch.mode == UI2_NP_MODE_QUEUE) {
    return st.menu_row >= 0 || st.grip_row >= 0;
  }
  (void)app;
  return false;
}

void now_tick(Ui2App &app, float dt) {
  (void)app;
  (void)dt;
}

// ---------------------------------------------------------------------------
// Test states
// ---------------------------------------------------------------------------
void test_prepare_play(Ui2App &app, bool ensure_playing) {
  ui2_refresh_playback(app);
  if (app.pb.count <= 0) {
    hui_play();
    ui2_refresh_playback(app);
  }
  if (ensure_playing && app.pb.state != HUI_ENG_PLAYING) {
    hui_play();
    ui2_refresh_playback(app);
  }
}

bool test_ensure_track_with_lyrics(Ui2App &app, bool want_lyrics) {
  ui2_refresh_playback(app);
  if (app.has_track && (app.tr.has_lyrics != 0) == want_lyrics) return true;
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  uint32_t h = hui_list_open(&q);
  if (!h) return false;
  for (int i = 0; i < 25; i++) {
    if (hui_list_ready(h)) break;
    hui_row rr;
    if (hui_list_rows(h, 0, 1, &rr) == 1) break;
    hui_tick(16);
  }
  bool found = false;
  int n = hui_list_count(h);
  if (n > 128) n = 128;
  for (int i = 0; i < n && !found; i++) {
    hui_row rr;
    if (hui_list_rows(h, i, 1, &rr) != 1 || rr.missing) continue;
    hui_track tr;
    if (hui_get_track(rr.id, &tr) != HUI_OK) continue;
    if ((tr.has_lyrics != 0) != want_lyrics) continue;
    hui_play_list(h, i, 0);
    ui2_refresh_playback(app);
    found = app.has_track || app.track_id != 0;
  }
  hui_list_close(h);
  return found;
}

int test_open_np(Ui2App &app, int mode, int arg) {
  test_prepare_play(app, true);
  // Restore the real track snapshot in case a previous metadata test state
  // emptied or lengthened artist/album on the same track id.
  ui2_refresh_track(app);
  Ui2Launch l;
  l.mode = mode;
  l.arg = arg;
  l.title[0] = 0;
  return ui2_nav_push(UI2_SCR_NOW_PLAYING, &l, false);
}

int test_open_queue(Ui2App &app, int mode, int arg) {
  if (!(arg & 8)) test_prepare_play(app, false);
  Ui2Launch l;
  l.mode = mode;
  l.arg = arg;
  copy_str_local(l.title, sizeof(l.title), "Queue");
  return ui2_nav_push(UI2_SCR_QUEUE, &l, false);
}

int test_open_np_live(Ui2App &app, int set_kind, bool controls = false) {
  if (set_kind == HUI_LIVE_AIRPLAY) {
    hui_fake_set_live_info(HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0, "Midnight Stream", "Guest DJ",
                           "ALAC 16 bit, 44 kHz", 65000, -1);
  } else if (set_kind == HUI_LIVE_DLNA) {
    hui_fake_set_live_info(HUI_LIVE_DLNA, 1, 1, 1, 1, 1, "Night Ferry", "Harbour Lights",
                           "FLAC 24 bit, 96 kHz", 72000, 210000);
  } else if (set_kind == HUI_LIVE_USB) {
    hui_fake_set_live_info(HUI_LIVE_USB, 1, 1, 0, 0, 0, "", "", "FLAC 24 bit, 96 kHz", -1, -1);
  } else if (set_kind == 100) {  // long live subtitle state fixture
    hui_fake_set_live_info(HUI_LIVE_AIRPLAY, 1, 1, 0, 0, 0,
                           "The Longest Drive Home Through The Rain at Midnight",
                           "Harbour Lights and the Quiet Engine", "ALAC 16 bit, 44 kHz", 65000, -1);
  }
  ui2_refresh_playback(app);
  Ui2Launch l;
  l.mode = controls ? UI2_NP_MODE_CONTROLS : UI2_NP_MODE_NORMAL;
  l.arg = 0;
  l.title[0] = 0;
  return ui2_nav_push(UI2_SCR_NOW_PLAYING, &l, false);
}

int test_open_np_long_title(Ui2App &app) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  uint32_t h = hui_list_open(&q);
  uint32_t id = 0;
  if (h) {
    hui_row r;
    const int n = hui_list_count(h);
    for (int i = 0; i < n; i++) {
      if (hui_list_rows(h, i, 1, &r) == 1 && strstr(r.title, "The Longest") != nullptr) {
        id = r.id;
        break;
      }
    }
    hui_list_close(h);
  }
  if (id) hui_play_item(HUI_LIB_SONGS, id, 0);
  ui2_refresh_playback(app);
  hui_pause();
  ui2_refresh_playback(app);
  Ui2Launch l;
  l.mode = UI2_NP_MODE_NORMAL;
  l.arg = 0;
  int rc = ui2_nav_push(UI2_SCR_NOW_PLAYING, &l, false);
  app.dirty = true;
  return rc;
}

// Round 13 metadata edge states: open paused Now Playing then adjust the
// track snapshot (restored by the next test_open_np via ui2_refresh_track).
// clear_mask bit0 artist, bit1 album; long_meta replaces both with long names.
int test_open_np_meta(Ui2App &app, int clear_mask, bool long_meta) {
  int rc = test_open_np(app, UI2_NP_MODE_NORMAL, 0);
  if (rc != 0) return rc;
  hui_pause();
  ui2_refresh_playback(app);
  if (long_meta) {
    copy_str_local(app.tr.artist, sizeof(app.tr.artist),
                   "The Longest Artist Name That Keeps Going On And On Across The Panel");
    copy_str_local(app.tr.album, sizeof(app.tr.album),
                   "The Longest Album Title That Also Keeps Going On Across The Panel");
  } else {
    if (clear_mask & 1) app.tr.artist[0] = 0;
    if (clear_mask & 2) app.tr.album[0] = 0;
  }
  app.dirty = true;
  return 0;
}

int test_open_queue_menu(Ui2App &app, bool playlist_chooser, int row_only) {
  int rc = test_open_queue(app, 0, 0);
  if (rc != 0) return rc;
  Ui2Page *page = ui2_nav_top();
  if (!page) return rc;
  NowState &st = now_state(*page);
  hui_row qr;
  memset(&qr, 0, sizeof(qr));
  int idx = row_only;
  if (idx < 0) idx = 0;
  if (hui_queue_rows(idx, 1, &qr) != 1 && app.pb.count > 0) {
    idx = 0;
    if (hui_queue_rows(0, 1, &qr) != 1) return rc;
  }
  queue_pl_close(st);
  copy_str_local(st.menu_title, sizeof(st.menu_title), qr.title[0] ? qr.title : "Song");
  st.menu_song_id = qr.id;
  st.menu_row = idx;
  st.menu_arm = 0;
  st.pressed_row = -1;
  if (playlist_chooser) {
    copy_str_local(st.menu_title, sizeof(st.menu_title), "Add to Playlist");
    queue_pl_open(st);
  }
  app.dirty = true;
  return 0;
}

int test_open_song_info(Ui2App &app, int mode, int arg) {
  int rc = test_open_queue(app, mode, arg);
  if (rc != 0) return rc;
  Ui2Page *page = ui2_nav_top();
  if (!page) return rc;
  hui_row qr;
  memset(&qr, 0, sizeof(qr));
  uint32_t id = 0;
  if (hui_queue_rows(0, 1, &qr) == 1) id = qr.id;
  if (!id && app.track_id) id = app.track_id;
  if (!id) return rc;
  Ui2Launch l;
  l.mode = kQueueModeSongInfo;
  l.id = id;
  copy_str_local(l.title, sizeof(l.title), "Song Info");
  return ui2_nav_push(UI2_SCR_QUEUE, &l, false);
}

bool str_has(const char *name, const char *sub) { return strstr(name, sub) != nullptr; }

int now_test_state(Ui2App &app, const char *name) {
  if (!name) return -1;
  if (strcmp(name, "now_playing_live") == 0 || strcmp(name, "np_live") == 0 ||
      strcmp(name, "now_playing_external") == 0) {
    return test_open_np_live(app, 0);
  }
  if (strcmp(name, "now_playing_airplay") == 0 || strcmp(name, "np_airplay") == 0) {
    return test_open_np_live(app, HUI_LIVE_AIRPLAY);
  }
  if (strcmp(name, "now_playing_dlna") == 0 || strcmp(name, "np_dlna") == 0) {
    return test_open_np_live(app, HUI_LIVE_DLNA);
  }
  if (strcmp(name, "now_playing_usb_dac") == 0 || strcmp(name, "now_playing_usb") == 0 ||
      strcmp(name, "np_usb_dac") == 0) {
    return test_open_np_live(app, HUI_LIVE_USB);
  }
  if (strcmp(name, "now_playing_airplay_controls") == 0 ||
      strcmp(name, "np_airplay_controls") == 0) {
    return test_open_np_live(app, HUI_LIVE_AIRPLAY, true);
  }
  if (strcmp(name, "now_playing_dlna_controls") == 0 ||
      strcmp(name, "np_dlna_controls") == 0) {
    return test_open_np_live(app, HUI_LIVE_DLNA, true);
  }
  if (strcmp(name, "now_playing_usb_dac_controls") == 0 ||
      strcmp(name, "np_usb_dac_controls") == 0) {
    return test_open_np_live(app, HUI_LIVE_USB, true);
  }
  if (strcmp(name, "now_playing_live_long") == 0 ||
      strcmp(name, "np_live_long_subtitle") == 0) {
    return test_open_np_live(app, 100);
  }
  if (strcmp(name, "now_playing_long_title") == 0 ||
      strcmp(name, "np_long_title") == 0) {
    return test_open_np_long_title(app);
  }
  if (strcmp(name, "now_playing_missing_meta") == 0 ||
      strcmp(name, "np_missing_meta") == 0 ||
      strcmp(name, "now_playing_no_artist_album") == 0) {
    return test_open_np_meta(app, 3, false);
  }
  if (strcmp(name, "now_playing_no_album") == 0 || strcmp(name, "np_no_album") == 0) {
    return test_open_np_meta(app, 2, false);
  }
  if (strcmp(name, "now_playing_no_artist") == 0 || strcmp(name, "np_no_artist") == 0) {
    return test_open_np_meta(app, 1, false);
  }
  if (strcmp(name, "now_playing_long_meta") == 0 || strcmp(name, "np_long_meta") == 0) {
    return test_open_np_meta(app, 0, true);
  }
  if (strcmp(name, "now_playing") == 0 || strcmp(name, "now_playing_playing") == 0 ||
      strcmp(name, "now_playing_night") == 0 || strcmp(name, "now_playing_bright") == 0 ||
      strcmp(name, "now_playing_loading") == 0 || strcmp(name, "np_loading") == 0 ||
      strcmp(name, "now_playing_no_track") == 0) {
    int rc = test_open_np(app, UI2_NP_MODE_NORMAL, 0);
    if (strcmp(name, "now_playing_no_track") == 0) {
      // Leave the normal no-track path reachable by clearing the queue.
      hui_queue_clear();
      ui2_refresh_playback(app);
    }
    return rc;
  }
  if (strcmp(name, "now_playing_paused") == 0) {
    int rc = test_open_np(app, UI2_NP_MODE_NORMAL, 0);
    if (rc == 0) {
      hui_pause();
      ui2_refresh_playback(app);
      app.dirty = true;
    }
    return rc;
  }
  if (strcmp(name, "now_playing_no_cover") == 0 || strcmp(name, "now_playing_nocover") == 0 ||
      strcmp(name, "np_no_cover") == 0) {
    int rc = test_open_np(app, UI2_NP_MODE_NORMAL, 1);
    if (rc == 0) {
      hui_pause();
      ui2_refresh_playback(app);
      app.dirty = true;
    }
    return rc;
  }
  if (strcmp(name, "now_playing_controls") == 0 || strcmp(name, "now_playing_strip") == 0 ||
      strcmp(name, "now_playing_sheet") == 0 || strcmp(name, "sheet") == 0 ||
      strcmp(name, "now_playing_cover_tap") == 0 || strcmp(name, "cover_tap") == 0 ||
      strcmp(name, "now_playing_overlay") == 0 || strcmp(name, "now_playing_controls_open") == 0) {
    return test_open_np(app, UI2_NP_MODE_CONTROLS, 0);
  }
  if (strcmp(name, "now_playing_lyrics") == 0 || strcmp(name, "lyrics") == 0 ||
      strcmp(name, "lyrics_ready") == 0) {
    test_ensure_track_with_lyrics(app, true);
    return test_open_np(app, UI2_NP_MODE_LYRICS, 0);
  }
  if (strcmp(name, "now_playing_lyrics_unavailable") == 0 ||
      strcmp(name, "lyrics_unavailable") == 0) {
    test_ensure_track_with_lyrics(app, false);
    return test_open_np(app, UI2_NP_MODE_LYRICS_UNAVAILABLE, 0);
  }
  if (strcmp(name, "lyrics_no_lyrics") == 0 || strcmp(name, "no_lyrics") == 0) {
    // Track with no lyrics in the provider: exercises the "No lyrics" branch.
    test_ensure_track_with_lyrics(app, false);
    return test_open_np(app, UI2_NP_MODE_LYRICS, 0);
  }
  if (strcmp(name, "now_playing_lyrics_loading") == 0 || strcmp(name, "lyrics_loading") == 0) {
    test_ensure_track_with_lyrics(app, true);
    return test_open_np(app, UI2_NP_MODE_LYRICS, 4);
  }
  if (strcmp(name, "output_sheet") == 0 || strcmp(name, "now_playing_output_sheet") == 0 ||
      strcmp(name, "np_output_sheet") == 0) {
    return test_open_np(app, UI2_NP_MODE_NORMAL, 2);
  }
  if (strcmp(name, "now_playing_queue") == 0 || strcmp(name, "queue_panel") == 0) {
    return test_open_np(app, UI2_NP_MODE_QUEUE, 0);
  }
  if (strcmp(name, "now_playing_queue_toolbar") == 0) {
    return test_open_np(app, UI2_NP_MODE_QUEUE, 2);
  }
  if (strcmp(name, "queue") == 0 || strcmp(name, "queue_late_cover") == 0 ||
      strcmp(name, "queue_no_cover") == 0) return test_open_queue(app, 0, 0);
  if (strcmp(name, "queue_empty") == 0) {
    hui_queue_clear();
    ui2_refresh_playback(app);
    return test_open_queue(app, 0, 8);
  }
  if (strcmp(name, "queue_loading") == 0 || strcmp(name, "queue_loading_late") == 0) {
    return test_open_queue(app, 0, 1);
  }
  if (strcmp(name, "queue_edit") == 0 || strcmp(name, "queue_toolbar") == 0 ||
      strcmp(name, "queue_pull") == 0) {
    int mode = (strcmp(name, "queue_pull") == 0) ? 0 : 1;
    int arg = (strcmp(name, "queue_pull") == 0) ? 2 : 0;
    return test_open_queue(app, mode, arg);
  }
  if (strcmp(name, "queue_menu") == 0 || strcmp(name, "queue_row_menu") == 0) {
    return test_open_queue_menu(app, false, 0);
  }
  if (strcmp(name, "queue_menu_playlist") == 0 || strcmp(name, "queue_add_to_playlist") == 0 ||
      strcmp(name, "queue_chooser") == 0) {
    return test_open_queue_menu(app, true, 0);
  }
  if (strcmp(name, "queue_song_info") == 0 || strcmp(name, "song_info") == 0) {
    return test_open_song_info(app, 0, 0);
  }
  if (strcmp(name, "now_playing_volume") == 0) {
    return test_open_np(app, UI2_NP_MODE_NORMAL, 0);
  }
  if (str_has(name, "volume")) {
    // The app shell owns the external volume panel state ("volume").
    return -1;
  }
  return -1;
}

const Ui2ScreenOps kNpOps = {now_enter, now_update_np, now_draw_np, now_leave, nullptr,
                             now_event, nullptr, now_back_blocked};
const Ui2ScreenOps kQueueOps = {now_enter, now_update_queue, now_draw_queue, now_leave, nullptr,
                                now_event, nullptr, now_back_blocked};

}  // namespace

// Read-only test hook: 1 while the Line Out warning dialog is open on the
// Now Playing output sheet (hosttest/scratch verification only).
extern "C" int ui2_now_output_confirm(void) {
  Ui2Page *top = ui2_nav_top();
  if (!top || top->screen != UI2_SCR_NOW_PLAYING || top->launch.mode == UI2_NP_MODE_QUEUE)
    return 0;
  const NowState &st = *reinterpret_cast<const NowState *>(top->priv);
  return st.out_confirm_open ? 1 : 0;
}

// App bar dim: output sheet darkens the whole Now Playing page including the
// bar; queue row menu darkens the whole queue page including the bar.
extern "C" int ui2_group_nowplaying_bar_dimmed(const Ui2App &app, const Ui2Page &page) {
  (void)app;
  if (page.screen != UI2_SCR_NOW_PLAYING && page.screen != UI2_SCR_QUEUE) return 0;
  const NowState &st = *reinterpret_cast<const NowState *>(page.priv);
  if (page.screen == UI2_SCR_NOW_PLAYING) {
    if (page.launch.mode == UI2_NP_MODE_QUEUE) return st.menu_row >= 0 ? 1 : 0;
    return (st.output_open || st.output_anim > 0.001f) ? 1 : 0;
  }
  return st.menu_row >= 0 ? 1 : 0;
}

const Ui2ScreenOps *ui2_group_nowplaying_ops(int screen) {
  if (screen == UI2_SCR_NOW_PLAYING) return &kNpOps;
  if (screen == UI2_SCR_QUEUE) return &kQueueOps;
  return nullptr;
}

void ui2_group_nowplaying_tick(Ui2App &app, float dt) { now_tick(app, dt); }

int ui2_group_nowplaying_test_state(Ui2App &app, const char *name) {
  return now_test_state(app, name);
}

// Round 14 hook: open the output sheet from the Now Playing module (Team A
// panel/settings call this in round 2).
void ui2_now_output_sheet_open(Ui2App &app) {
  Ui2Page *top = ui2_nav_top();
  if (top && top->screen == UI2_SCR_NOW_PLAYING) {
    if (top->launch.mode == UI2_NP_MODE_QUEUE) {
      top->launch.mode = UI2_NP_MODE_NORMAL;
      top->launch.arg = 0;
    }
    NowState &st = now_state(*top);
    out_sheet_open(app, st);
    return;
  }
  Ui2Launch l;
  l.mode = UI2_NP_MODE_NORMAL;
  l.arg = 2;
  l.title[0] = 0;
  ui2_nav_push(UI2_SCR_NOW_PLAYING, &l, true);
}
