// ui2_screens_library.cpp — UI2 library group (screens 1..15 + ALBUM_PAGE).
// Owner: ui2-screens-library (round 8, claude #711). UI2-SPEC v2 sections 3, 4,
// 10, 11 (music_menu, artists, albums, album_page, songs, songs_index,
// playlist_edit, row_menu, search) and old halo_music_ui.cpp data behaviour.
//
// Draws only through ui2_widgets/ui2_draw/ui2_pic/ui2_font; all data reads and
// actions go through hui_* and the ui2_app helpers. No vendor/other-module edits.
#include "ui2_screens.h"
#include "ui2_app.h"
#include "ui2_fonts.h"
#include "ui2_widgets.h"
#include "ui2_art2.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float fclamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void copy_str(char *dst, size_t n, const char *src) {
  if (!n) return;
  snprintf(dst, n, "%s", src ? src : "");
}


static bool is_search_screen(int screen) {
  return screen == UI2_SCR_SEARCH || screen == UI2_SCR_SEARCH_RESULTS;
}


// Extra fixed rows before the query rows (Songs/Favourites: Shuffle; Albums: All Songs).
static int extra_rows(int screen) {
  if (screen == UI2_SCR_SONGS || screen == UI2_SCR_FAVOURITES) return 1;
  if (screen == UI2_SCR_ALBUMS) return 1;
  return 0;
}

// ---------------------------------------------------------------------------
// Per-page state (fits in Ui2Page::priv[1024])
// ---------------------------------------------------------------------------
enum {
  BTN_NONE = 0,
  BTN_CANCEL,
  BTN_ALBUM_PLAY,
  BTN_ALBUM_SHUFFLE,
  BTN_TOOL_LEFT,
  BTN_TOOL_RIGHT,
  BTN_MINUS,
  BTN_DELETE,
  BTN_GRIP
};

struct __attribute__((packed)) LibPriv {
  int layout_top;
  uint32_t layout_total;
  uint8_t has_layout;

  // Any touch currently tracked by this page.
  int press_v;
  int press_btn;

  // Search/keyboard.
  uint8_t kb_was_open;
  uint8_t kb_done_fired;
  uint8_t force_rail;
  uint8_t force_strip;
  uint8_t press_nav;         // pressed_row kept for app's push wait/slide; app clears it
  char search_text[64];
  char kb_last[64];

  // Pull-down toolbars / playlist editing.
  uint8_t toolbar;
  uint8_t edit_mode;
  uint8_t pick_mode;
  uint8_t pl_edit;
  int delete_row;
  uint8_t grip_drag;
  int grip_from;
  int grip_to;

  // Row menu / add-to-playlist chooser.
  uint8_t menu_open;          // 1 row menu, 2 playlist chooser
  uint8_t menu_hold_release;
  uint8_t menu_fav;
  int menu_v;                 // source row of the open row menu (-1 none)
  int menu_sel;
  int menu_arm;               // 0 none, 1..n item, 100 cancel
  int menu_item_kind;
  uint32_t menu_item_id;
  int menu_item_data_idx;
  char menu_title[128];
  uint32_t menu_pl_handle;
  int menu_pl_count;
  uint8_t menu_pl_ready;
  char menu_pl_names[6][40];  // cached chooser labels (updated in menu/event, read in draw)
  uint8_t menu_pl_names_n;

  // Album page metadata.
  uint32_t album_id;
  uint32_t album_art;
  uint16_t album_year;
  uint16_t album_songs;
  uint8_t album_meta_loaded;
  char album_title[128];
  char album_artist[128];

  // All Songs count on the Albums list.
  uint32_t aux_handle;
  int aux_count;
  uint8_t aux_ready;

  // Scroll indicator.
  uint32_t thumb_until;
  float last_scroll;
  uint8_t thumb_shown;

  // Cached list/view snapshot (sync_layout in enter/update/event). Draw reads
  // only these + page/app snapshots: no hui_list_count/halo_ms in draw.
  uint32_t list_opened_ms;
  int view_actual;
  int view_total;
  uint32_t prefetch_handle;
  uint32_t prefetch_content;
  uint32_t prefetch_art;
  int prefetch_total;
  int prefetch_screen;
  float prefetch_scroll;
  uint8_t list_timed;
  uint8_t view_loading;
  uint8_t view_open_fail;
  uint8_t view_event_err;
  uint8_t view_data_ok;
  uint8_t loading_stage;   // 0 answered/idle, 1 white rows (<300 ms), 2 Loading text (>=300 ms)
  uint8_t test_loading;    // test_state forced stage (0 none, 1 rows, 2 text)

  // Return-row blue fade (UI3 7.3 #1 / UI2-SPEC 8 / NANO7-SPEC 9.4):
  // 300 ms quad-out, text black at once. Written only by navigation pushes;
  // started only when this page is back on top; stopped at once by a finger.
  // Draw reads only the cached ret_fade (no halo_ms/hui calls in draw).
  int ret_row;             // virtual row index, -1 none
  uint32_t ret_start_ms;   // halo_ms when the fade actually started (page top)
  float ret_fade;          // 1.0 full blue .. 0.0 white
  uint8_t ret_pending;     // navigation pushed from a row; waiting to return
  uint8_t ret_shown;       // child was really shown (not a cancelled push wait)
  uint8_t ret_active;      // fade running

  // Letter tile opacity (UI3 7.3 #4): 1 while the list is moving (solid 255),
  // 0 once it stands (alpha 214). Only used to dirty the frame on a change.
  uint8_t tile_moving;
};

static_assert(sizeof(LibPriv) <= 1024, "LibPriv must fit Ui2Page::priv[1024]");

static const uint32_t kRowFadeMs = 300u;

static void ret_reset(LibPriv &pv) {
  pv.ret_row = -1;
  pv.ret_start_ms = 0;
  pv.ret_fade = 0.0f;
  pv.ret_pending = 0;
  pv.ret_shown = 0;
  pv.ret_active = 0;
}

// Record a navigation push from a row of this page. The fade does not start
// until the page is back on top (and the child was actually shown).
static void ret_record_nav(LibPriv &pv, int v) {
  if (v < 0) return;
  pv.ret_pending = 1;
  pv.ret_shown = 0;
  pv.ret_active = 0;
  pv.ret_row = v;
  pv.ret_start_ms = 0;
  pv.ret_fade = 0.0f;
}

static inline float row_fade_for(const LibPriv &pv, int v) {
  if (!pv.ret_active || pv.ret_row != v) return 0.0f;
  return pv.ret_fade;
}

// Letter tile rule (UI3 7.3 #4): solid 255 while the list moves (scroll
// physics, a finger dragging, the grip or the index rail held), 214 once it
// stands. Read by draw and update (update dirties the frame on a change).
static bool tile_list_moving(const Ui2Page &page, const LibPriv &pv) {
  const HaloList &hl = page.list.list;
  const HaloFinger &f = halo_finger;
  return hl.moving || hl.flinging || hl.back_on || page.rail_active ||
         pv.grip_drag != 0 || (f.down && f.dragging);
}

// ---------------------------------------------------------------------------
// Raw RGB565 cover drawing (64/120 px from the visible-only app cache)
// ---------------------------------------------------------------------------
static void draw_px_image_clipped(const uint16_t *px, int tw, int th, int dx, int dy) {
  if (!px || tw <= 0 || th <= 0) return;
  int bx0 = imax(0, hb.x0);
  int bx1 = imin(HALO_W - 1, hb.x1);
  int by0 = imax(0, hb.y);
  int by1 = imin(HALO_H - 1, hb.y + hb.rows - 1);
  int x0 = imax(dx, bx0);
  int x1 = imin(dx + tw - 1, bx1);
  int y0 = imax(dy, by0);
  int y1 = imin(dy + th - 1, by1);
  if (x0 > x1 || y0 > y1) return;
  const int n = x1 - x0 + 1;
  for (int y = y0; y <= y1; y++) {
    uint16_t *dst = halo_row(y) + x0;
    const uint16_t *src = px + (size_t)(y - dy) * (size_t)tw + (size_t)(x0 - dx);
    memcpy(dst, src, (size_t)n * sizeof(uint16_t));
  }
}

// Covers warmed in update (prefetch_visible_covers) are remembered here so
// draw uses the result (including a null "not available" result) without
// asking the data layer again inside a band draw. The list is rebuilt by the
// top page's prefetch before draw; misses fall back to the shared cover cache.
struct CoverRef {
  uint32_t art;
  int px;
  const uint16_t *p;
};
static CoverRef g_covrefs[12];
static int g_covrefs_n;
static int g_covrefs_next;

// Album header fallback while the 120 px cover is still arriving: the ready
// 64 px cover enlarged once into a 120 x 120 buffer (bilinear, screen-anchored
// Bayer). Rebuilt only for a new art or another origin phase (4 positions), so
// a standing header does no per-frame work. 28,800 B.
static uint16_t g_cover120_fb[120 * 120];
static uint32_t g_cover120_fb_art;
static uint8_t g_cover120_fb_valid;
static uint8_t g_cover120_fb_ox, g_cover120_fb_oy;
static uint32_t g_cover120_fb_builds;

static void covref_reset() {
  g_covrefs_n = 0;
  g_covrefs_next = 0;
}

static void covref_put(uint32_t art, int px, const uint16_t *p) {
  if (!art) return;
  for (int i = 0; i < g_covrefs_n; i++) {
    if (g_covrefs[i].art == art && g_covrefs[i].px == px) {
      g_covrefs[i].p = p;
      return;
    }
  }
  int slot;
  if (g_covrefs_n < (int)(sizeof(g_covrefs) / sizeof(g_covrefs[0]))) {
    slot = g_covrefs_n++;
  } else {
    slot = g_covrefs_next;
    g_covrefs_next = (g_covrefs_next + 1) % (int)(sizeof(g_covrefs) / sizeof(g_covrefs[0]));
  }
  g_covrefs[slot].art = art;
  g_covrefs[slot].px = px;
  g_covrefs[slot].p = p;
}

static bool covref_find(uint32_t art, int px, const uint16_t **out) {
  for (int i = 0; i < g_covrefs_n; i++) {
    if (g_covrefs[i].art == art && g_covrefs[i].px == px) {
      *out = g_covrefs[i].p;
      return true;
    }
  }
  return false;
}

static void draw_thumb64(Ui2App &app, uint32_t art, int x, int y) {
  const uint16_t *px = nullptr;
  if (art && !covref_find(art, 64, &px)) px = ui2_cover_get(app, art, 64);
  if (px) draw_px_image_clipped(px, 64, 64, x, y);
  else ui2_pic_draw_name("cover_64", x, y);
  // 1 px dark right edge (000000 at 14 %).
  ui2_fill_alpha(x + 63, y, x + 63, y + 63, 0x000000, 36);
}

static void draw_cover120(Ui2App &app, uint32_t art, int x, int y) {
  const uint16_t *px = nullptr;
  if (art && !covref_find(art, 120, &px)) px = ui2_cover_get(app, art, 120);
  if (px) {
    draw_px_image_clipped(px, 120, 120, x, y);
    return;
  }
  // No 120 px cover yet: enlarge the ready 64 px cover instead of flashing the
  // default record. The record is drawn only when there is no cover at all.
  if (art) {
    const uint16_t *p64 = nullptr;
    if (!covref_find(art, 64, &p64)) p64 = ui2_cover_get(app, art, 64);
    if (p64) {
      const uint8_t ox = (uint8_t)(x & 3), oy = (uint8_t)(y & 3);
      if (!(g_cover120_fb_valid && g_cover120_fb_art == art && g_cover120_fb_ox == ox &&
            g_cover120_fb_oy == oy)) {
        ui2_cover64_scale(p64, g_cover120_fb, 120, x, y);
        g_cover120_fb_builds++;
        g_cover120_fb_art = art;
        g_cover120_fb_ox = ox;
        g_cover120_fb_oy = oy;
        g_cover120_fb_valid = 1;
      }
      draw_px_image_clipped(g_cover120_fb, 120, 120, x, y);
      return;
    }
  }
  ui2_pic_draw_name("cover_120", x, y);
}

// ---------------------------------------------------------------------------
// Query / row helpers
// ---------------------------------------------------------------------------
static bool row_missing(const hui_row &r) { return r.missing != 0; }

static void group_sub_text(const hui_row &hr, char *out, size_t n) {
  if (!n) return;
  out[0] = 0;
  if (hr.subtitle[0] && hr.count > 0)
    snprintf(out, n, "%s - %u %s", hr.subtitle, (unsigned)hr.count, hr.count == 1 ? "song" : "songs");
  else if (hr.subtitle[0])
    snprintf(out, n, "%s", hr.subtitle);
  else if (hr.count > 0)
    snprintf(out, n, "%u %s", (unsigned)hr.count, hr.count == 1 ? "song" : "songs");
}

static void settle_list_handle(uint32_t h, hui_row *out, int *count) {
  if (out) memset(out, 0, sizeof(*out));
  if (count) *count = 0;
  for (int i = 0; i < 25; i++) {
    if (hui_list_ready(h)) break;
    hui_row tmp;
    if (hui_list_rows(h, 0, 1, &tmp) == 1) break;
    hui_tick(16);
  }
  if (count) *count = hui_list_count(h);
  if (out) (void)hui_list_rows(h, 0, 1, out);
}

static uint32_t first_row_lookup(hui_lib_kind kind, hui_lib_kind parent_kind, uint32_t parent,
                                 hui_row *out = nullptr) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = kind;
  q.parent_kind = parent_kind;
  q.parent = parent;
  q.sort = HUI_SORT_NAME;
  uint32_t h = hui_list_open(&q);
  if (!h) return 0;
  hui_row r;
  int count = 0;
  settle_list_handle(h, &r, &count);
  if (out) *out = r;
  hui_list_close(h);
  return count > 0 ? r.id : 0;
}

static hui_query default_query(int screen) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.sort = HUI_SORT_NAME;
  q.parent_kind = HUI_LIB_SONGS;
  switch (screen) {
    case UI2_SCR_ARTISTS: q.kind = HUI_LIB_ARTISTS; break;
    case UI2_SCR_ALBUMS: q.kind = HUI_LIB_ALBUMS; break;
    case UI2_SCR_ALBUM_ARTISTS: q.kind = HUI_LIB_ALBUM_ARTISTS; break;
    case UI2_SCR_GENRES: q.kind = HUI_LIB_GENRES; break;
    case UI2_SCR_PLAYLISTS: q.kind = HUI_LIB_PLAYLISTS; break;
    case UI2_SCR_FAVOURITES: q.kind = HUI_LIB_FAVORITES; break;
    case UI2_SCR_RECENT: q.kind = HUI_LIB_RECENT_PLAYED; break;
    case UI2_SCR_FOLDERS:
      q.kind = HUI_LIB_FOLDERS;
      q.parent_kind = HUI_LIB_FOLDERS;
      q.parent = 0;
      break;
    case UI2_SCR_FOLDER:
      q.kind = HUI_LIB_FOLDERS;
      q.parent_kind = HUI_LIB_FOLDERS;
      q.parent = first_row_lookup(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, 0);
      break;
    case UI2_SCR_FOLDER_SONGS: {
      hui_row root;
      uint32_t rid = first_row_lookup(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, 0, &root);
      uint32_t sub = first_row_lookup(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, rid);
      q.kind = HUI_LIB_FOLDERS;
      q.parent_kind = HUI_LIB_FOLDERS;
      q.parent = sub ? sub : rid;
      break;
    }
    case UI2_SCR_PLAYLIST_SONGS:
      q.kind = HUI_LIB_SONGS;
      q.parent_kind = HUI_LIB_PLAYLISTS;
      q.parent = first_row_lookup(HUI_LIB_PLAYLISTS, HUI_LIB_SONGS, 0);
      break;
    case UI2_SCR_SEARCH_RESULTS:
      q.kind = HUI_LIB_SONGS;
      copy_str(q.search, sizeof(q.search), "rain");
      break;
    case UI2_SCR_ALBUM_PAGE:
      q.kind = HUI_LIB_SONGS;
      q.parent_kind = HUI_LIB_ALBUMS;
      q.parent = first_row_lookup(HUI_LIB_ALBUMS, HUI_LIB_SONGS, 0);
      break;
    case UI2_SCR_SEARCH:
    case UI2_SCR_SONGS:
    default:
      q.kind = HUI_LIB_SONGS;
      break;
  }
  return q;
}

// Live list status. Returns the number of data rows (0 while loading/error).
static int list_status(const Ui2List &l, bool *loading, bool *open_fail, bool *event_err) {
  if (loading) *loading = false;
  if (open_fail) *open_fail = false;
  if (event_err) *event_err = false;
  if (!l.open || !l.handle) {
    if (open_fail) *open_fail = true;
    return 0;
  }
  if (!l.answered) {
    if (loading) *loading = true;
    return 0;
  }
  if (l.error < 0) {
    if (event_err) *event_err = true;
    return 0;
  }
  return hui_list_count(l.handle);
}

static int desired_top_y(int screen, const LibPriv &pv) {
  if (screen == UI2_SCR_ALBUM_PAGE) return 188;
  if (screen == UI2_SCR_SEARCH || screen == UI2_SCR_SEARCH_RESULTS) return 84;
  if (screen == UI2_SCR_PLAYLIST_SONGS && (pv.toolbar || pv.edit_mode || pv.pick_mode)) return 84;
  if (screen == UI2_SCR_PLAYLISTS && pv.toolbar) return 84;
  return 32;
}

static int compute_virtual_total(int screen, const LibPriv &pv, int actual, bool data_ok) {
  if (screen == UI2_SCR_MUSIC_MENU) return 11;
  if (!data_ok || actual <= 0) {
    (void)pv;
    return 0;
  }
  return actual + extra_rows(screen);
}

// Loading placeholder rule (claude #783 item 1): while a list has no answer
// yet, draw empty white rows for the first 300 ms; show the loading words only
// from 300 ms on. Answers arriving earlier switch straight to the real content.
static const uint32_t kListLoadingDelayMs = 300u;

static inline bool band_hits(int y0, int y1) { return hb.y < y1 && hb.y + hb.rows > y0; }

static void mark_list_opened(LibPriv &pv) {
  pv.list_opened_ms = halo_ms();
  pv.list_timed = 1;
}

static void sync_layout(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  const int screen = page.screen;
  const int top = desired_top_y(screen, pv);
  bool loading = false, open_fail = false, event_err = false;
  int actual = list_status(page.list, &loading, &open_fail, &event_err);
  bool data_ok = !loading && !open_fail && !event_err &&
                 (screen == UI2_SCR_MUSIC_MENU || (page.list.open && page.list.answered && page.list.error >= 0));
  int total = compute_virtual_total(screen, pv, actual, data_ok);
  uint8_t stage = 0;
  if (loading) {
    if (!pv.list_timed) {
      pv.list_opened_ms = halo_ms();
      pv.list_timed = 1;
    }
    stage = (uint32_t)(halo_ms() - pv.list_opened_ms) >= kListLoadingDelayMs ? 2u : 1u;
  } else {
    pv.list_timed = 0;
  }
  if (pv.test_loading) stage = pv.test_loading;
  const bool view_changed =
      pv.view_actual != actual || pv.view_total != total ||
      pv.view_data_ok != (data_ok ? 1u : 0u) ||
      pv.view_loading != (loading ? 1u : 0u) ||
      pv.view_open_fail != (open_fail ? 1u : 0u) ||
      pv.view_event_err != (event_err ? 1u : 0u) ||
      pv.loading_stage != stage;
  if (view_changed) {
    pv.view_actual = actual;
    pv.view_total = total;
    pv.view_data_ok = data_ok ? 1u : 0u;
    pv.view_loading = loading ? 1u : 0u;
    pv.view_open_fail = open_fail ? 1u : 0u;
    pv.view_event_err = event_err ? 1u : 0u;
    pv.loading_stage = stage;
    ui2_app_dirty(app);
  }
  const float expected_h = (float)(total < 1 ? 1 : total) * 64.0f;
  const bool top_changed = page.list.top_y != top;
  const bool need = top_changed || page.list.row_h != 64 || !page.list.list_ready ||
                    page.list.list.n != 1 ||
                    fabsf(page.list.list.h[0] - expected_h) > 0.25f ||
                    (int)lroundf(page.list.list.top) != top;
  if (need) {
    page.list.top_y = top;
    page.list.row_h = 64;
    ui2_list_set_count(page.list, total, !top_changed && pv.has_layout);
    pv.layout_top = top;
    pv.layout_total = (uint32_t)total;
    pv.has_layout = 1;
    ui2_app_dirty(app);
  }
}

// Returns true when the row is a fixed pseudo-row (Shuffle / All Songs / menu row).
static bool get_row(Ui2Page &page, int screen, int v, hui_row *out, int *data_idx) {
  if (screen == UI2_SCR_MUSIC_MENU) return false;
  const int extra = extra_rows(screen);
  if (v < extra) return false;
  const int di = v - extra;
  if (di < 0) return false;
  if (!ui2_list_row(page.list, di, out)) return false;
  if (data_idx) *data_idx = di;
  return true;
}

static char row_letter_char(const hui_row &hr) {
  if (hr.letter >= 'A' && hr.letter <= 'Z') return (char)hr.letter;
  if (hr.letter == '#') return '#';
  unsigned char c = (unsigned char)hr.title[0];
  if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
  if (c >= 'A' && c <= 'Z') return (char)c;
  return '#';
}

static char virtual_row_letter(Ui2Page &page, int screen, int v) {
  if (screen == UI2_SCR_MUSIC_MENU) return '#';
  const int extra = extra_rows(screen);
  if (v < extra) {
    if (screen == UI2_SCR_ALBUMS) return 'A';  // All Songs
    return 'S';                               // Shuffle
  }
  hui_row hr;
  if (!ui2_list_row(page.list, v - extra, &hr)) return '#';
  return row_letter_char(hr);
}

// Songs query for the Albums page All Songs row (count list and opened page).
// Only the plain whole-library Albums page (parent 0) uses every song; filtered
// Albums pages from Artists/Album Artists/Genres/Composers carry their parent in
// the page query and must count/open that same subset.
static hui_query albums_songs_query(const Ui2Page &page) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_SONGS;
  q.parent_kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  hui_lib_kind pk = HUI_LIB_SONGS;
  uint32_t parent = 0;
  if (page.launch.has_query) {
    pk = page.launch.query.parent_kind;
    parent = page.launch.query.parent;
  } else if (page.list.open) {
    pk = page.list.query.parent_kind;
    parent = page.list.query.parent;
  }
  if (parent == 0 && page.launch.parent != 0) {
    pk = page.launch.parent_kind;
    parent = page.launch.parent;
  }
  if (parent != 0) {
    q.parent_kind = pk;
    q.parent = parent;
  }
  return q;
}

// ---------------------------------------------------------------------------
// State init / data refresh helpers
// ---------------------------------------------------------------------------
static void open_screen_list(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  const int screen = page.screen;
  pv = *ui2_priv<LibPriv>(page);  // zeroed by nav; initialise defaults
  pv.press_v = -1;
  pv.press_btn = BTN_NONE;
  pv.delete_row = -1;
  pv.grip_from = pv.grip_to = -1;
  pv.menu_sel = -1;
  pv.menu_arm = 0;
  pv.menu_item_kind = HUI_LIB_SONGS;
  pv.menu_v = -1;
  pv.tile_moving = 0;
  ret_reset(pv);

  if (screen == UI2_SCR_MUSIC_MENU) {
    // Menu rows are generated locally; it never owns a query list handle.
    page.launch.has_query = false;
    memset(&page.launch.query, 0, sizeof(page.launch.query));
    page.list.top_y = 32;
    page.list.row_h = 64;
    return;
  }

  hui_query q;
  if (page.launch.has_query) {
    q = page.launch.query;
    if (!q.search[0] && page.launch.search[0])
      copy_str(q.search, sizeof(q.search), page.launch.search);
  } else {
    q = default_query(screen);
    if (screen == UI2_SCR_SEARCH_RESULTS && page.launch.search[0])
      copy_str(q.search, sizeof(q.search), page.launch.search);
  }
  if (screen == UI2_SCR_SEARCH || screen == UI2_SCR_SEARCH_RESULTS) {
    q.kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    if (page.launch.search[0]) copy_str(q.search, sizeof(q.search), page.launch.search);
    copy_str(pv.search_text, sizeof(pv.search_text), q.search);
    copy_str(pv.kb_last, sizeof(pv.kb_last), q.search);
  }
  if (screen == UI2_SCR_PLAYLIST_SONGS) {
    if (!page.launch.parent && page.launch.has_query) page.launch.parent = q.parent;
    if (page.launch.mode == 1) {
      pv.edit_mode = 1;
      pv.toolbar = 1;
    }
    pv.delete_row = -1;
  }
  page.launch.query = q;
  page.launch.has_query = true;
  page.launch.kind = q.kind;
  page.launch.parent_kind = q.parent_kind;
  page.launch.parent = q.parent;
  page.list.top_y = desired_top_y(screen, pv);
  page.list.row_h = 64;
  if (screen == UI2_SCR_SEARCH && !q.search[0]) {
    // Search with no words has no query and no rows; typing opens one live.
    page.launch.has_query = false;
    page.launch.search[0] = 0;
    ui2_list_close(page.list);
    page.list.query = q;
    ui2_list_set_count(page.list, 0, false);
    pv.list_timed = 0;
    return;
  }
  ui2_list_open(app, page.list, q);
  mark_list_opened(pv);
  ui2_list_ensure_ready(app, page.list);

  if (screen == UI2_SCR_ALBUMS) {
    hui_query aq = albums_songs_query(page);
    pv.aux_handle = hui_list_open(&aq);
    pv.aux_count = 0;
    pv.aux_ready = 0;
    if (pv.aux_handle && hui_list_ready(pv.aux_handle)) {
      pv.aux_count = hui_list_count(pv.aux_handle);
      pv.aux_ready = 1;
    }
  }

  if (screen == UI2_SCR_ALBUM_PAGE) {
    pv.album_id = q.parent;
    pv.album_art = page.launch.art;
    copy_str(pv.album_title, sizeof(pv.album_title), page.launch.subtitle);
    copy_str(pv.album_artist, sizeof(pv.album_artist), page.launch.search);
  }
}

// Live search: make text the current query. Empty text closes the query (no
// rows, no stale results); every newer call closes the previous handle, so
// late events from an older query are ignored by ui2_list_on_event.
static void search_apply_text(Ui2App &app, Ui2Page &page, LibPriv &pv, const char *text) {
  if (!text) text = "";
  copy_str(pv.search_text, sizeof(pv.search_text), text);
  copy_str(pv.kb_last, sizeof(pv.kb_last), text);
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_SONGS;
  q.parent_kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  copy_str(q.search, sizeof(q.search), text);
  page.launch.kind = q.kind;
  page.launch.parent_kind = q.parent_kind;
  page.launch.parent = q.parent;
  page.launch.query = q;
  copy_str(page.launch.search, sizeof(page.launch.search), text);
  page.list.top_y = 84;
  page.list.row_h = 64;
  if (!text[0]) {
    page.launch.has_query = false;
    ui2_list_close(page.list);
    page.list.query = q;
    ui2_list_set_count(page.list, 0, false);
    pv.list_timed = 0;
    sync_layout(app, page, pv);
    ui2_app_dirty(app);
    return;
  }
  page.launch.has_query = true;
  ui2_list_open(app, page.list, q);
  mark_list_opened(pv);
  ui2_list_ensure_ready(app, page.list);
  sync_layout(app, page, pv);
  ui2_app_dirty(app);
}

static void aux_close(LibPriv &pv) {
  if (pv.aux_handle) hui_list_close(pv.aux_handle);
  pv.aux_handle = 0;
  pv.aux_count = 0;
  pv.aux_ready = 0;
}

static void aux_reopen(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  (void)app;
  aux_close(pv);
  if (page.screen != UI2_SCR_ALBUMS) return;
  hui_query aq = albums_songs_query(page);
  pv.aux_handle = hui_list_open(&aq);
  if (pv.aux_handle && hui_list_ready(pv.aux_handle)) {
    pv.aux_count = hui_list_count(pv.aux_handle);
    pv.aux_ready = 1;
  }
}

static void album_refresh_meta(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  if (pv.album_meta_loaded) return;
  if (page.list.open && page.list.answered && page.list.error >= 0) {
    pv.album_songs = (uint16_t)imin(hui_list_count(page.list.handle), 65535);
    hui_row r;
    if (pv.album_songs > 0 && ui2_list_row(page.list, 0, &r)) {
      hui_track t;
      int rc = hui_get_track(r.id, &t);
      if (rc == HUI_OK) {
        if (t.album[0] && !pv.album_title[0]) copy_str(pv.album_title, sizeof(pv.album_title), t.album);
        const char *ar = t.album_artist[0] ? t.album_artist : t.artist;
        if (ar[0] && !pv.album_artist[0]) copy_str(pv.album_artist, sizeof(pv.album_artist), ar);
        pv.album_year = t.year;
        if (!pv.album_art) pv.album_art = t.art ? t.art : r.art;
        pv.album_meta_loaded = 1;
      } else if (rc != HUI_ERR_BUSY) {
        if (!pv.album_artist[0]) copy_str(pv.album_artist, sizeof(pv.album_artist), r.subtitle);
        if (!pv.album_art) pv.album_art = r.art;
        pv.album_meta_loaded = 1;
      }
    } else if (pv.album_songs == 0) {
      pv.album_meta_loaded = 1;
    }
    (void)app;
  }
}

// ---------------------------------------------------------------------------
// Navigation / actions
// ---------------------------------------------------------------------------
static void push_library_launch(int screen, const hui_query &q, const char *title, bool animate = true) {
  Ui2Launch l;
  l.kind = q.kind;
  l.parent_kind = q.parent_kind;
  l.parent = q.parent;
  l.query = q;
  l.has_query = true;
  if (q.search[0]) copy_str(l.search, sizeof(l.search), q.search);
  if (title) copy_str(l.title, sizeof(l.title), title);
  ui2_nav_push(screen, &l, animate);
}

static void open_album_page(uint32_t album_id, uint32_t art, const char *album_title,
                            const char *artist, bool animate = true) {
  if (!album_id) return;
  Ui2Launch l;
  l.id = album_id;
  l.art = art;
  l.kind = HUI_LIB_SONGS;
  l.parent_kind = HUI_LIB_ALBUMS;
  l.parent = album_id;
  memset(&l.query, 0, sizeof(l.query));
  l.query.kind = HUI_LIB_SONGS;
  l.query.parent_kind = HUI_LIB_ALBUMS;
  l.query.parent = album_id;
  l.query.sort = HUI_SORT_NAME;
  l.has_query = true;
  copy_str(l.title, sizeof(l.title), "Album");
  if (album_title) copy_str(l.subtitle, sizeof(l.subtitle), album_title);
  if (artist) copy_str(l.search, sizeof(l.search), artist);
  ui2_nav_push(UI2_SCR_ALBUM_PAGE, &l, animate);
}

static uint32_t playlist_id_of(const Ui2Page &page) {
  if (page.launch.parent) return page.launch.parent;
  if (page.launch.query.parent_kind == HUI_LIB_PLAYLISTS) return page.launch.query.parent;
  return 0;
}

static void open_songs_filtered(hui_lib_kind parent_kind, uint32_t parent, const char *title) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_SONGS;
  q.parent_kind = parent_kind;
  q.parent = parent;
  q.sort = HUI_SORT_NAME;
  push_library_launch(UI2_SCR_SONGS, q, title, true);
}

static void open_albums_filtered(hui_lib_kind parent_kind, uint32_t parent, const char *title) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_ALBUMS;
  q.parent_kind = parent_kind;
  q.parent = parent;
  q.sort = HUI_SORT_NAME;
  push_library_launch(UI2_SCR_ALBUMS, q, title, true);
}

static void open_folder(uint32_t id, const char *title) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_FOLDERS;
  q.parent_kind = HUI_LIB_FOLDERS;
  q.parent = id;
  q.sort = HUI_SORT_NAME;
  Ui2Launch l;
  l.kind = q.kind;
  l.parent_kind = q.parent_kind;
  l.parent = id;
  l.query = q;
  l.has_query = true;
  copy_str(l.title, sizeof(l.title), title && title[0] ? title : "Folder");
  ui2_nav_push(UI2_SCR_FOLDER, &l, true);
}

static void open_playlist_songs(uint32_t id, const char *title) {
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_SONGS;
  q.parent_kind = HUI_LIB_PLAYLISTS;
  q.parent = id;
  q.sort = HUI_SORT_NAME;
  Ui2Launch l;
  l.kind = q.kind;
  l.parent_kind = q.parent_kind;
  l.parent = id;
  l.query = q;
  l.has_query = true;
  copy_str(l.title, sizeof(l.title), title && title[0] ? title : "Playlist");
  ui2_nav_push(UI2_SCR_PLAYLIST_SONGS, &l, true);
}

// Search keyboard callback: the app closes the keyboard, then calls us with the text.
static uint32_t g_rename_playlist_id = 0;

static void rename_done_cb(Ui2App &app, const char *text) {
  uint32_t id = g_rename_playlist_id;
  g_rename_playlist_id = 0;
  if (!id) return;
  if (!text || !text[0]) return;
  if (hui_playlist_rename(id, text) == HUI_OK) ui2_toast_push(app, "Playlist renamed");
  ui2_app_dirty(app);
}

static void search_done_cb(Ui2App &app, const char *text) {
  Ui2Page *top = ui2_nav_top();
  if (!top || top->screen != UI2_SCR_SEARCH) return;
  LibPriv *pv = ui2_priv<LibPriv>(*top);
  copy_str(pv->search_text, sizeof(pv->search_text), text ? text : "");
  copy_str(pv->kb_last, sizeof(pv->kb_last), pv->search_text);
  pv->kb_done_fired = 1;
  pv->kb_was_open = 0;
  // Keep the Search page's launch in step for a later back/return; its list
  // query is synced in update if the last typed text was not polled yet.
  copy_str(top->launch.search, sizeof(top->launch.search), pv->search_text);
  copy_str(top->launch.query.search, sizeof(top->launch.query.search), pv->search_text);
  Ui2Launch l;
  l.kind = HUI_LIB_SONGS;
  l.parent_kind = HUI_LIB_SONGS;
  l.query.kind = HUI_LIB_SONGS;
  l.query.sort = HUI_SORT_NAME;
  copy_str(l.query.search, sizeof(l.query.search), pv->search_text);
  l.has_query = true;
  copy_str(l.search, sizeof(l.search), pv->search_text);
  copy_str(l.title, sizeof(l.title), "Search Results");
  ui2_nav_push(UI2_SCR_SEARCH_RESULTS, &l, false);
  (void)app;
}


// ---------------------------------------------------------------------------
// Row menu (sheet) helpers
// ---------------------------------------------------------------------------
static void menu_pl_cache(LibPriv &pv) {
  pv.menu_pl_names_n = 0;
  if (!pv.menu_pl_ready || !pv.menu_pl_handle || pv.menu_pl_count <= 0) return;
  const int n = imin(6, pv.menu_pl_count);
  for (int i = 0; i < n; i++) {
    hui_row r;
    if (hui_list_rows(pv.menu_pl_handle, i, 1, &r) == 1)
      copy_str(pv.menu_pl_names[i], sizeof(pv.menu_pl_names[i]), r.title[0] ? r.title : "Playlist");
    else
      copy_str(pv.menu_pl_names[i], sizeof(pv.menu_pl_names[i]), "Playlist");
    pv.menu_pl_names_n = (uint8_t)(i + 1);
  }
}

static void menu_pl_close(LibPriv &pv) {
  if (pv.menu_pl_handle) hui_list_close(pv.menu_pl_handle);
  pv.menu_pl_handle = 0;
  pv.menu_pl_count = 0;
  pv.menu_pl_ready = 0;
  pv.menu_pl_names_n = 0;
}

static void menu_pl_open(LibPriv &pv) {
  menu_pl_close(pv);
  hui_query q;
  memset(&q, 0, sizeof(q));
  q.kind = HUI_LIB_PLAYLISTS;
  q.parent_kind = HUI_LIB_SONGS;
  q.sort = HUI_SORT_NAME;
  pv.menu_pl_handle = hui_list_open(&q);
  if (!pv.menu_pl_handle) {
    pv.menu_pl_count = 0;
    pv.menu_pl_ready = 1;
    return;
  }
  if (hui_list_ready(pv.menu_pl_handle)) {
    pv.menu_pl_count = hui_list_count(pv.menu_pl_handle);
    pv.menu_pl_ready = 1;
  } else {
    pv.menu_pl_ready = 0;
  }
  menu_pl_cache(pv);
}

static int menu_item_count(const LibPriv &pv) {
  if (pv.menu_open == 2) return imax(1, imin(6, pv.menu_pl_count));
  hui_lib_kind k = (hui_lib_kind)pv.menu_item_kind;
  if (k == HUI_LIB_SONGS) return 6;
  if (k == HUI_LIB_PLAYLISTS) return 5;
  return 4;
}

static const char *menu_item_label(const LibPriv &pv, int i, char *buf, size_t n) {
  buf[0] = 0;
  if (pv.menu_open == 2) {
    if (i >= 0 && i < (int)pv.menu_pl_names_n) {
      copy_str(buf, n, pv.menu_pl_names[i]);
      return buf;
    }
    copy_str(buf, n, "No Playlists");
    return buf;
  }
  hui_lib_kind k = (hui_lib_kind)pv.menu_item_kind;
  if (k == HUI_LIB_SONGS) {
    switch (i) {
      case 0: return "Play Next";
      case 1: return "Add to Queue";
      case 2: return "Add to Playlist";
      case 3:
        return pv.menu_fav != 0 ? "Unfavourite" : "Favourite";
      case 4: return "Go to Album";
      case 5: return "Song Info";
      default: return "";
    }
  }
  if (k == HUI_LIB_PLAYLISTS) {
    switch (i) {
      case 0: return "Play";
      case 1: return "Shuffle";
      case 2: return "Rename";
      case 3: return "Export";
      case 4: return "Delete";
      default: return "";
    }
  }
  switch (i) {
    case 0: return "Play";
    case 1: return "Shuffle";
    case 2: return "Play Next";
    case 3: return "Add to Queue";
    default: return "";
  }
}

static const char *codec_name(hui_codec c) {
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

static void open_row_menu(Ui2App &app, Ui2Page &page, LibPriv &pv, int v, const hui_row &hr,
                          int data_idx, bool from_hold) {
  pv.menu_open = 1;
  pv.menu_hold_release = from_hold ? 1 : 0;
  pv.menu_sel = -1;
  pv.menu_arm = 0;
  pv.menu_item_kind = (int)hr.kind;
  pv.menu_item_id = hr.id;
  pv.menu_item_data_idx = data_idx;
  pv.menu_v = v;
  copy_str(pv.menu_title, sizeof(pv.menu_title), hr.title[0] ? hr.title : "Item");
  pv.menu_fav = 0;
  if (hr.kind == HUI_LIB_SONGS) {
    hui_track t;
    if (hui_get_track(hr.id, &t) == HUI_OK) pv.menu_fav = t.favorite ? 1 : 0;
  }
  menu_pl_close(pv);
  (void)app;
  (void)page;
  (void)v;
}

static void menu_close(LibPriv &pv) {
  menu_pl_close(pv);
  pv.menu_open = 0;
  pv.menu_hold_release = 0;
  pv.menu_sel = -1;
  pv.menu_arm = 0;
}

static void menu_push_now_playing(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  (void)app;
  ui2_nav_push(UI2_SCR_NOW_PLAYING, nullptr, true);
  if (ui2_nav_top() != &page) ret_record_nav(pv, pv.menu_v);
}

static void menu_activate(Ui2App &app, Ui2Page &page, LibPriv &pv, int idx) {
  if (idx < 0 || idx >= menu_item_count(pv)) {
    menu_close(pv);
    return;
  }
  if (pv.menu_open == 2) {
    hui_row pr;
    if (idx < pv.menu_pl_count && pv.menu_pl_handle && pv.menu_pl_ready &&
        hui_list_rows(pv.menu_pl_handle, idx, 1, &pr) == 1) {
      uint32_t pid = pr.id;
      uint32_t song = pv.menu_item_id;
      menu_close(pv);
      if (pid && song) {
        hui_playlist_add(pid, HUI_LIB_SONGS, song);
        ui2_toast_push(app, "Added to playlist");
      }
    } else {
      menu_close(pv);
    }
    ui2_app_dirty(app);
    return;
  }

  const hui_lib_kind kind = (hui_lib_kind)pv.menu_item_kind;
  const uint32_t id = pv.menu_item_id;

  if (kind == HUI_LIB_SONGS) {
    switch (idx) {
      case 0: {  // Play Next
        menu_close(pv);
        if (id) {
          hui_enqueue(HUI_LIB_SONGS, id, HUI_QUEUE_NEXT);
          ui2_toast_push(app, "Play next");
        }
        ui2_app_dirty(app);
        return;
      }
      case 1: {  // Add to Queue
        menu_close(pv);
        if (id) {
          hui_enqueue(HUI_LIB_SONGS, id, HUI_QUEUE_LAST);
          ui2_toast_push(app, "Added to queue");
        }
        ui2_app_dirty(app);
        return;
      }
      case 2: {  // Add to Playlist -> chooser
        menu_pl_open(pv);
        pv.menu_open = 2;
        pv.menu_hold_release = 0;
        pv.menu_sel = -1;
        pv.menu_arm = 0;
        copy_str(pv.menu_title, sizeof(pv.menu_title), "Add to Playlist");
        ui2_app_dirty(app);
        return;
      }
      case 3: {  // Favourite / Unfavourite
        menu_close(pv);
        if (id) ui2_do_toggle_favorite(app, id);
        ui2_app_dirty(app);
        return;
      }
      case 4: {  // Go to Album
        menu_close(pv);
        hui_track t;
        if (id && hui_get_track(id, &t) == HUI_OK && t.album_id) {
          const char *ar = t.album_artist[0] ? t.album_artist : t.artist;
          open_album_page(t.album_id, t.art, t.album, ar, true);
          if (ui2_nav_top() != &page) ret_record_nav(pv, pv.menu_v);
        } else {
          ui2_toast_push(app, "No album");
          ui2_app_dirty(app);
        }
        return;
      }
      case 5: {  // Song Info
        menu_close(pv);
        hui_track t;
        if (id && hui_get_track(id, &t) == HUI_OK) {
          char buf[96];
          if (t.file_rate > 0 && t.file_bits > 0)
            snprintf(buf, sizeof(buf), "%s %u bit, %u kHz", codec_name(t.codec),
                     (unsigned)t.file_bits, (unsigned)((t.file_rate + 500u) / 1000u));
          else
            snprintf(buf, sizeof(buf), "%s", codec_name(t.codec));
          ui2_toast_push(app, buf);
        }
        ui2_app_dirty(app);
        return;
      }
      default:
        break;
    }
  } else if (kind == HUI_LIB_PLAYLISTS) {
    switch (idx) {
      case 0:  // Play
      case 1: {  // Shuffle
        menu_close(pv);
        if (id) ui2_do_play_item(app, HUI_LIB_PLAYLISTS, id, idx == 1 ? 1 : 0);
        ui2_app_dirty(app);
        if (app.pb.count > 0) menu_push_now_playing(app, page, pv);
        return;
      }
      case 2: {  // Rename
        char initial[64];
        copy_str(initial, sizeof(initial), pv.menu_title);
        menu_close(pv);
        if (id) {
          g_rename_playlist_id = id;
          ui2_keyboard_open(app, "Rename Playlist", initial, 40, rename_done_cb);
        }
        ui2_app_dirty(app);
        return;
      }
      case 3: {  // Export
        menu_close(pv);
        if (id) hui_playlist_export(id);
        ui2_app_dirty(app);
        return;
      }
      case 4: {  // Delete
        menu_close(pv);
        if (id) {
          hui_playlist_delete(id);
          if (page.screen == UI2_SCR_PLAYLIST_SONGS && playlist_id_of(page) == id)
            ui2_nav_pop(true);
        }
        ui2_app_dirty(app);
        return;
      }
      default:
        break;
    }
  } else {
    switch (idx) {
      case 0:  // Play
      case 1: {  // Shuffle
        menu_close(pv);
        if (id) ui2_do_play_item(app, kind, id, idx == 1 ? 1 : 0);
        ui2_app_dirty(app);
        if (app.pb.count > 0) menu_push_now_playing(app, page, pv);
        return;
      }
      case 2: {  // Play Next
        menu_close(pv);
        if (id) {
          hui_enqueue(kind, id, HUI_QUEUE_NEXT);
          ui2_toast_push(app, "Play next");
        }
        ui2_app_dirty(app);
        return;
      }
      case 3: {  // Add to Queue
        menu_close(pv);
        if (id) {
          hui_enqueue(kind, id, HUI_QUEUE_LAST);
          ui2_toast_push(app, "Added to queue");
        }
        ui2_app_dirty(app);
        return;
      }
      default:
        break;
    }
  }
  menu_close(pv);
  ui2_app_dirty(app);
}

// Inset card geometry (UI3 7.2): card x 21..338, 52 px rows, bottom at 404;
// row 0 is the grey head (song/menu name), rows 1..n are the n actions.
// Cancel is the separate card at y 416. ui2_inset_hit returns the card row
// index, UI2_INSET_HIT_CANCEL on Cancel, UI2_INSET_HIT_OUTSIDE elsewhere.
static int menu_hit(const LibPriv &pv, float xf, float yf) {
  Ui2InsetSheet s;
  s.nrows = menu_item_count(pv) + 1;
  return ui2_inset_hit(s, (int)xf, (int)yf);
}

static void menu_update(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  HaloFinger &f = halo_finger;
  if (pv.menu_pl_handle && !pv.menu_pl_ready && hui_list_ready(pv.menu_pl_handle)) {
    pv.menu_pl_count = hui_list_count(pv.menu_pl_handle);
    pv.menu_pl_ready = 1;
    menu_pl_cache(pv);
    ui2_app_dirty(app);
  }
  if (pv.menu_hold_release) {
    if (!f.down) pv.menu_hold_release = 0;
    return;
  }
  const int n = menu_item_count(pv);
  if (f.pressed && !f.owner) {
    pv.menu_arm = 0;
    pv.menu_sel = -1;
    const int hit = menu_hit(pv, f.x0, f.y0);
    if (hit >= 1 && hit <= n) {
      // Action i sits on card row i + 1; keep arm as action index + 1.
      pv.menu_arm = hit;
      pv.menu_sel = hit - 1;
    } else {
      // Head row 0 closes on tap like Cancel, outside and above the card.
      pv.menu_arm = 100;
    }
    if (pv.menu_arm) halo_finger_claim(&pv);
    ui2_app_dirty(app);
  } else if (f.down && f.owner == &pv) {
    if (pv.menu_arm >= 1 && pv.menu_arm <= n) {
      const int hit = menu_hit(pv, f.x, f.y);
      pv.menu_sel = (hit >= 1 && hit <= n) ? hit - 1 : -1;
    }
  }
  if (f.released && (f.owner == &pv || pv.menu_arm)) {
    const int arm = pv.menu_arm;
    pv.menu_arm = 0;
    if (f.tap && arm) {
      if (arm == 100) {
        menu_close(pv);
        ui2_app_dirty(app);
      } else if (arm >= 1 && arm <= n) {
        const int hit = menu_hit(pv, f.x, f.y);
        const int idx = (hit >= 1 && hit <= n) ? hit - 1 : -1;
        if (idx == arm - 1) menu_activate(app, page, pv, idx);
        else ui2_app_dirty(app);
      }
    }
    pv.menu_sel = -1;
    ui2_app_dirty(app);
  }
}

// ---------------------------------------------------------------------------
// Draw helpers: rows
// ---------------------------------------------------------------------------
// External live source (AirPlay/DLNA/USB DAC) snapshot for Music Menu row 0.
// Reads only the app snapshots; no data-layer calls.
static uint8_t music_menu_live_kind(const Ui2App &app) {
  if (app.live.kind != HUI_LIVE_NONE) return (uint8_t)app.live.kind;
  if (app.pb.live != HUI_LIVE_NONE) return (uint8_t)app.pb.live;
  return (uint8_t)HUI_LIVE_NONE;
}

static bool music_menu_live_playing(const Ui2App &app, uint8_t kind) {
  if (kind == HUI_LIVE_NONE) return false;
  if (app.live.kind != HUI_LIVE_NONE) return app.live.playing != 0;
  return app.pb.state == HUI_ENG_PLAYING || app.pb.state == HUI_ENG_LOADING;
}

static void draw_music_menu_row(Ui2App &app, int v, int y, bool sel, float fade) {
  static const char *const kIcons[11] = {
      "list_now_playing", "list_playlists", "list_artists", "list_albums",
      "list_songs",       "list_genres",    "list_folders", "list_album_artists",
      "list_favourites",  "list_recently",  "list_recently"};
  static const char *const kLabels[11] = {
      "Now Playing", "Playlists", "Artists", "Albums", "Songs", "Genres",
      "Folders", "Album Artists", "Favourites", "Recently Played", "Recently Added"};
  if (sel) ui2_row_selected(y, 1.0f, false);
  else if (fade > 0.0f) ui2_row_selected(y, fade, false);
  else ui2_row_white(y, false);

  // Round 13 r-icons: the Now Playing row has no sign at the left; its text
  // starts at the row edge and the near-black speaker mark sits at the right.
  if (v != 0) {
    char icon[48];
    snprintf(icon, sizeof(icon), "%s%s", kIcons[v], sel ? "_sel" : "");
    if (!ui2_pic_draw_name(icon, 12, y + 14)) ui2_pic_draw_name(kIcons[v], 12, y + 14);
  }
  const int tx = v == 0 ? 16 : 60;
  const int mx = v == 0 ? 294 : 250;

  if (v == 0) {
    const uint8_t live_kind = music_menu_live_kind(app);
    if (app.has_track) {
      char sub[160];
      if (app.tr.artist[0]) snprintf(sub, sizeof(sub), "%s, %s", app.tr.title, app.tr.artist);
      else snprintf(sub, sizeof(sub), "%s", app.tr.title[0] ? app.tr.title : "Now Playing");
      ui2_text_fade(sel ? UI2_TS_ROW_SEL : UI2_TS_ROW, "Now Playing", tx, y + 27, 0, mx);
      ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, tx, y + 50, 0, mx);
      ui2_pic_draw_name(sel ? "mark_playing_sel" : "mark_playing", 328, y + 20);
    } else if (live_kind != HUI_LIVE_NONE) {
      // External source: source name on the title line, live metadata or
      // Playing/Paused underneath; mark_playing only while the source plays.
      const bool live_playing = music_menu_live_playing(app, live_kind);
      const char *src = hui_live_source_name(live_kind);
      if (!src || !src[0]) src = "Now Playing";
      char sub[192];
      sub[0] = 0;
      if (app.live.kind != HUI_LIVE_NONE) {
        if (app.live.title[0] && app.live.artist[0])
          snprintf(sub, sizeof(sub), "%s, %s", app.live.title, app.live.artist);
        else if (app.live.title[0])
          snprintf(sub, sizeof(sub), "%s", app.live.title);
        else if (app.live.artist[0])
          snprintf(sub, sizeof(sub), "%s", app.live.artist);
        else if (app.live.format[0])
          snprintf(sub, sizeof(sub), "%s", app.live.format);
      }
      if (!sub[0]) snprintf(sub, sizeof(sub), "%s", live_playing ? "Playing" : "Paused");
      ui2_text_fade(sel ? UI2_TS_ROW_SEL : UI2_TS_ROW, src, tx, y + 27, 0, mx);
      ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, tx, y + 50, 0, mx);
      if (live_playing) ui2_pic_draw_name(sel ? "mark_playing_sel" : "mark_playing", 328, y + 20);
    } else {
      ui2_text_style(UI2_TS_ROW_OFF, "Now Playing", tx, y + 27, 0, mx);
      ui2_text_style(UI2_TS_SUB, "Nothing playing", tx, y + 50, 0, mx);
    }
    return;
  }
  ui2_text_fade(sel ? UI2_TS_ROW_SEL : UI2_TS_ROW, kLabels[v], tx, y + 40, 0, mx);
  ui2_row_arrow(334, y + 22, sel);
}

static void draw_group_sub(Ui2Page &page, const hui_row &hr, int screen, char *out, size_t n) {
  if (screen == UI2_SCR_ARTISTS || screen == UI2_SCR_ALBUM_ARTISTS) {
    if (hr.missing) copy_str(out, n, "Missing");
    else if (hr.count > 0) snprintf(out, n, "%u %s", (unsigned)hr.count, hr.count == 1 ? "song" : "songs");
    else out[0] = 0;
    return;
  }
  if (hr.missing) {
    copy_str(out, n, "Missing");
    return;
  }
  group_sub_text(hr, out, n);
  (void)page;
}

static bool row_is_playing(Ui2App &app, const hui_row &hr) {
  if (!app.has_track || hr.missing) return false;
  switch (hr.kind) {
    case HUI_LIB_SONGS:
      return hr.id != 0 && hr.id == app.track_id;
    case HUI_LIB_ALBUMS:
      return app.tr.album_id != 0 && hr.id == app.tr.album_id;
    case HUI_LIB_ARTISTS:
      return (app.tr.artist[0] && strcmp(hr.title, app.tr.artist) == 0) ||
             (app.tr.album_artist[0] && strcmp(hr.title, app.tr.album_artist) == 0) ||
             (app.tr.artist_id != 0 && hr.id == app.tr.artist_id);
    case HUI_LIB_ALBUM_ARTISTS:
      return (app.tr.album_artist[0] && strcmp(hr.title, app.tr.album_artist) == 0) ||
             (app.tr.artist[0] && strcmp(hr.title, app.tr.artist) == 0);
    case HUI_LIB_GENRES:
      return app.tr.genre[0] && strcmp(hr.title, app.tr.genre) == 0;
    default:
      return false;
  }
}

static void draw_search_sub(const hui_row &hr, char *out, size_t n) {
  const char *kind = "";
  switch (hr.kind) {
    case HUI_LIB_SONGS: kind = "Song"; break;
    case HUI_LIB_ALBUMS: kind = "Album"; break;
    case HUI_LIB_ARTISTS: kind = "Artist"; break;
    case HUI_LIB_ALBUM_ARTISTS: kind = "Album Artist"; break;
    case HUI_LIB_GENRES: kind = "Genre"; break;
    case HUI_LIB_FOLDERS: kind = "Folder"; break;
    case HUI_LIB_PLAYLISTS: kind = "Playlist"; break;
    default: kind = "Item"; break;
  }
  if (hr.subtitle[0]) snprintf(out, n, "%s, %s", kind, hr.subtitle);
  else snprintf(out, n, "%s", kind);
}

static void draw_standard_row(Ui2App &app, Ui2Page &page, LibPriv &pv, int screen, int v,
                              int y, bool sel, bool strip, float fade) {
  const int extra = extra_rows(screen);
  if (screen == UI2_SCR_ALBUMS && v == 0) {
    if (sel) ui2_row_selected(y, 1.0f, strip);
    else if (fade > 0.0f) ui2_row_selected(y, fade, strip);
    else ui2_row_white(y, strip);
    ui2_pic_draw_name(sel ? "list_songs_sel" : "list_songs", 14, y + 14);
    ui2_text_fade(sel ? UI2_TS_ROW_SEL : UI2_TS_ROW, "All Songs", 76, y + 27, 0, 240);
    char sub[48];
    if (pv.aux_ready || pv.aux_count > 0) {
      if (pv.aux_count == 1) copy_str(sub, sizeof(sub), "1 song");
      else snprintf(sub, sizeof(sub), "%d songs", pv.aux_count);
    } else {
      sub[0] = 0;
    }
    if (sub[0]) ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, 76, y + 50, 0, 240);
    return;
  }
  if ((screen == UI2_SCR_SONGS || screen == UI2_SCR_FAVOURITES) && v == 0) {
    if (sel) ui2_row_selected(y, 1.0f, strip);
    else if (fade > 0.0f) ui2_row_selected(y, fade, strip);
    else ui2_row_white(y, strip);
    ui2_text_style(sel ? UI2_TS_ROW_SEL : UI2_TS_ROW, "Shuffle", 16, y + 40, 0, 250);
    ui2_pic_draw_name(sel ? "list_shuffle_sel" : "list_shuffle", 292, y + 14);
    return;
  }

  if (screen == UI2_SCR_MUSIC_MENU) {
    draw_music_menu_row(app, v, y, sel, fade);
    return;
  }

  hui_row hr;
  memset(&hr, 0, sizeof(hr));
  int data_idx = -1;
  if (!get_row(page, screen, v, &hr, &data_idx)) return;
  const bool missing = row_missing(hr);
  const bool playing = row_is_playing(app, hr);
  const bool cover_layout =
      screen == UI2_SCR_ARTISTS || screen == UI2_SCR_ALBUM_ARTISTS || screen == UI2_SCR_ALBUMS;
  const bool folder_icon = (screen == UI2_SCR_FOLDERS || screen == UI2_SCR_FOLDER ||
                            screen == UI2_SCR_FOLDER_SONGS) && hr.kind == HUI_LIB_FOLDERS;
  const bool genre_layout = screen == UI2_SCR_GENRES;
  const bool playlist_layout = screen == UI2_SCR_PLAYLISTS;
  const bool search_layout = screen == UI2_SCR_SEARCH || screen == UI2_SCR_SEARCH_RESULTS;
  const bool song_layout = hr.kind == HUI_LIB_SONGS &&
      (screen == UI2_SCR_SONGS || screen == UI2_SCR_FAVOURITES || screen == UI2_SCR_RECENT ||
       screen == UI2_SCR_FOLDER || screen == UI2_SCR_FOLDER_SONGS || screen == UI2_SCR_PLAYLIST_SONGS ||
       screen == UI2_SCR_SEARCH_RESULTS || screen == UI2_SCR_SEARCH);

  if (sel) ui2_row_selected(y, 1.0f, strip && cover_layout);
  else if (fade > 0.0f) ui2_row_selected(y, fade, strip && cover_layout);
  else ui2_row_white(y, strip && cover_layout);

  if (cover_layout) {
    draw_thumb64(app, hr.art, 0, y);
    char sub[192];
    draw_group_sub(page, hr, screen, sub, sizeof(sub));
    const int mx = playing ? 222 : 268;
    ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 76, y + 27, 0, mx);
    if (sub[0]) ui2_text_style(missing ? UI2_TS_SUB : (sel ? UI2_TS_SUB_SEL : UI2_TS_SUB), sub, 76, y + 50, 0, mx);
    if (playing) ui2_pic_draw_name(sel ? "mark_playing_sel" : "mark_playing", 304, y + 20);
    return;
  }

  if (folder_icon) {
    ui2_pic_draw_name(sel ? "list_folders_sel" : "list_folders", 12, y + 14);
    char sub[192];
    draw_group_sub(page, hr, screen, sub, sizeof(sub));
    ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 60, y + 27, 0, 280);
    if (sub[0]) ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, 60, y + 50, 0, 280);
    return;
  }

  if (genre_layout) {
    char sub[64];
    if (missing) copy_str(sub, sizeof(sub), "Missing");
    else snprintf(sub, sizeof(sub), "%u %s", (unsigned)hr.count, hr.count == 1 ? "song" : "songs");
    ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 16, y + 27, 0, 332);
    ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, 16, y + 50, 0, 332);
    return;
  }

  if (playlist_layout) {
    char sub[192];
    draw_group_sub(page, hr, screen, sub, sizeof(sub));
    const int mx = 332;
    ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 16, y + 27, 0, mx);
    if (sub[0]) ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, 16, y + 50, 0, mx);
    return;
  }

  if (search_layout) {
    char sub[192];
    draw_search_sub(hr, sub, sizeof(sub));
    ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 16, y + 27, 0, 306);
    ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, 16, y + 50, 0, 306);
    ui2_row_arrow(334, y + 22, sel);
    return;
  }

  if (song_layout) {
    const char *sub = missing ? "Missing" : hr.subtitle;
    const int mx = playing ? 282 : 332;
    ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 16, y + 27, 0, mx);
    if (sub && sub[0]) ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, 16, y + 50, 0, mx);
    if (playing) ui2_pic_draw_name(sel ? "mark_playing_sel" : "mark_playing", 304, y + 20);
    return;
  }

  // Fallback: plain 2-line row.
  char sub[192];
  draw_group_sub(page, hr, screen, sub, sizeof(sub));
  ui2_text_fade(sel ? UI2_TS_ROW_SEL : UI2_TS_ROW, hr.title, 16, y + 27, 0, 332);
  if (sub[0]) ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, 16, y + 50, 0, 332);
  (void)extra;
  (void)data_idx;
}

static inline bool row_in_band(int y) { return y < hb.y + hb.rows && y + UI2_ROW_H > hb.y; }

// Rows as finished pictures. A list in motion only copies them: drawing text, covers and signs of every row again took
// 25 ms per frame. One more row than fits is enough, plus one that is pressed.
struct RowPic {
  uint32_t handle, content, used;
  int screen, v, look;
  alignas(4) uint16_t px[HALO_W * UI2_ROW_H];
};
static RowPic g_rows[10];
static uint32_t g_rows_clock;

// draw(y) draws the row at y and returns false when its data is not there yet; then nothing is kept.
template <class Draw>
static void row_cached(Ui2App &app, Ui2Page &page, int v, int y, int look, Draw draw) {
  if (!row_in_band(y)) return;
  RowPic *r = nullptr, *old = g_rows;
  for (RowPic &c : g_rows) {
    if (c.used && c.v == v && c.look == look && c.screen == page.screen && c.handle == page.list.handle &&
        c.content == app.content_no) {
      r = &c;
      break;
    }
    if (c.used < old->used) old = &c;
  }
  if (!r) {
    const HaloBand saved = hb;
    bool ok = true;
    for (int at = 0; at < UI2_ROW_H && ok; at += HALO_ROWS) {
      hb = {old->px + at * HALO_W, at, HALO_ROWS, 0, HALO_W - 1, 0, HALO_W};
      ok = draw(0);
    }
    hb = saved;
    old->used = 0;
    if (!ok) {
      ui2_row_white(y, false);
      return;
    }
    r = old;
    r->v = v; r->look = look; r->screen = page.screen; r->handle = page.list.handle; r->content = app.content_no;
  }
  r->used = ++g_rows_clock;
  const int x0 = imax(hb.x0, 0), x1 = imin(hb.x1, HALO_W - 1);
  for (int at = imax(y, hb.y); at < imin(y + UI2_ROW_H, hb.y + hb.rows); at++)
    ui2_copy_px(halo_row(at) + x0, r->px + (at - y) * HALO_W + x0, x1 - x0 + 1);
}

static void draw_standard_row_kept(Ui2App &app, Ui2Page &page, LibPriv &pv, int screen, int v, int y, bool sel,
                                   bool strip, float fade) {
  if (!sel && fade > 0.0f) {
    // Return-row fade frames bypass RowPic: the cached normal/pressed row
    // must not be reused while the blue amount changes every frame.
    draw_standard_row(app, page, pv, screen, v, y, false, strip, fade);
    return;
  }
  const int first = v == 0 ? pv.aux_ready << 3 | pv.aux_count << 4 : 0;  // "All Songs" has the number of songs in it
  row_cached(app, page, v, y, sel | strip << 1 | first, [&](int at) {
    hui_row hr;
    if (screen != UI2_SCR_MUSIC_MENU && v >= extra_rows(screen) && !get_row(page, screen, v, &hr, nullptr)) return false;
    draw_standard_row(app, page, pv, screen, v, at, sel, strip, 0.0f);
    return true;
  });
}

static void draw_playlist_edit_row(Ui2App &app, Ui2Page &page, LibPriv &pv, int v, int y,
                                   bool strip) {
  (void)strip;
  hui_row hr;
  memset(&hr, 0, sizeof(hr));
  int data_idx = -1;
  if (!get_row(page, page.screen, v, &hr, &data_idx)) return;
  const bool missing = row_missing(hr);
  const bool sel = (page.pressed_row == v);
  if (sel) ui2_row_selected(y, 1.0f, false);
  else ui2_row_white(y, false);
  ui2_pic_draw_name("sign_minus", 10, y + 16);
  const bool del = (pv.delete_row == v);
  const int mx = del ? 170 : 250;
  ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 54, y + 27, 0, mx);
  const char *sub = missing ? "Missing" : hr.subtitle;
  if (sub && sub[0]) ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, sub, 54, y + 50, 0, mx);
  if (del) {
    const bool pressed = halo_finger.down && !halo_finger.dragging && !halo_finger.owner &&
                         pv.press_btn == BTN_DELETE && pv.press_v == v;
    ui2_tool_button_draw(UI2_TOOL_RED, 264, y + 12, 88, "Delete", pressed, 40);
  } else {
    ui2_pic_draw_name("sign_grip", 320, y + 16);
  }
  (void)app;
  (void)data_idx;
}

static void draw_playlist_pick_row(Ui2App &app, Ui2Page &page, int v, int y) {
  hui_row hr;
  memset(&hr, 0, sizeof(hr));
  int data_idx = -1;
  if (!get_row(page, page.screen, v, &hr, &data_idx)) return;
  const bool sel = (page.pressed_row == v);
  if (sel) ui2_row_selected(y, 1.0f, false);
  else ui2_row_white(y, false);
  const bool missing = row_missing(hr);
  ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 16, y + 27, 0, 282);
  if (hr.subtitle[0]) ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, hr.subtitle, 16, y + 50, 0, 282);
  // Blue plus at the right.
  ui2_fill(318, y + 30, 334, y + 33, UI2_COL_BLUE);
  ui2_fill(325, y + 23, 328, y + 40, UI2_COL_BLUE);
  (void)app;
  (void)data_idx;
}

static void draw_album_song_row(Ui2App &app, Ui2Page &page, int data_idx, int y, bool sel, float fade) {
  hui_row hr;
  memset(&hr, 0, sizeof(hr));
  if (!ui2_list_row(page.list, data_idx, &hr)) return;
  const bool missing = row_missing(hr);
  const bool playing = app.has_track && hr.id && hr.id == app.track_id;
  if (sel) ui2_row_selected(y, 1.0f, false);
  else if (fade > 0.0f) ui2_row_selected(y, fade, false);
  else ui2_row_white(y, false);
  char num[16];
  int tn = hr.track_no > 0 ? (int)hr.track_no : data_idx + 1;
  snprintf(num, sizeof(num), "%d", tn);
  char dur[16];
  dur[0] = 0;
  if (hr.duration_ms > 0) ui2_fmt_time(dur, (int)(hr.duration_ms / 1000u), false);
  ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_SUB, num, 34, y + 40, 2, 30);
  ui2_text_fade(missing ? UI2_TS_ROW_OFF : (sel ? UI2_TS_ROW_SEL : UI2_TS_ROW), hr.title, 48, y + 40, 0, 216);
  if (dur[0]) ui2_text_style(sel ? UI2_TS_SUB_SEL : UI2_TS_DUR, dur, 344, y + 40, 2, 52);
  if (playing) ui2_pic_draw_name(sel ? "mark_playing_sel" : "mark_playing", 270, y + 20);
}

// ---------------------------------------------------------------------------
// Empty / loading / scanning state
// ---------------------------------------------------------------------------
// Centred empty/loading words occupy rows y 200..320. Text and formatting run
// only when the current band overlaps them (called once per 16-row band).
static void draw_center_words(const char *title, const char *sub, const char *detail) {
  if (!band_hits(200, 320)) return;
  if (title && title[0]) ui2_text_style(UI2_TS_EMPTY, title, 180, 236, 1, 328);
  if (sub && sub[0]) ui2_text_style(UI2_TS_EMPTY_S, sub, 180, 264, 1, 328);
  if (detail && detail[0]) ui2_text_style(UI2_TS_EMPTY_S, detail, 180, 292, 1, 328);
}

static void draw_centered_empty(const char *title, const char *sub, const char *detail) {
  if (band_hits(32, HALO_H)) ui2_page_empty(32, 448);
  draw_center_words(title, sub, detail);
}

// Empty white row strips while a list query is still unanswered (<300 ms).
static void draw_loading_rows(int top) {
  for (int y = top; y < HALO_H; y += UI2_ROW_H) {
    if (!band_hits(y, y + UI2_ROW_H)) continue;
    ui2_row_white(y, false);
  }
}

static bool wide_query(const hui_query &q) {
  if (q.search[0] || q.parent != 0) return false;
  return q.kind == HUI_LIB_SONGS || q.kind == HUI_LIB_ALBUMS || q.kind == HUI_LIB_ARTISTS ||
         q.kind == HUI_LIB_ALBUM_ARTISTS || q.kind == HUI_LIB_GENRES || q.kind == HUI_LIB_FOLDERS;
}

static bool empty_list_has_text(Ui2App &app, Ui2Page &page, const LibPriv &pv, int screen) {
  (void)app;
  (void)page;
  const Ui2List &l = page.list;
  if (!l.open || !l.handle) return true;
  if (!l.answered) return true;
  if (l.error < 0) return true;
  if (app.scan.running) return true;
  if (wide_query(page.launch.query)) return true;
  if (screen == UI2_SCR_SEARCH || screen == UI2_SCR_SEARCH_RESULTS) {
    return pv.search_text[0] != 0 || (screen == UI2_SCR_SEARCH && app.kb_open);
  }
  return true;
}

static void draw_empty_list(Ui2App &app, Ui2Page &page, LibPriv &pv, int screen) {
  if (!empty_list_has_text(app, page, pv, screen)) {
    ui2_fill(0, 0, HALO_W - 1, HALO_H - 1, 0xFFFFFF);
    return;
  }
  if (band_hits(32, HALO_H)) ui2_page_empty(32, 448);
  if (!band_hits(200, 320)) return;  // no strings/formatting outside the words' band
  char title[128], sub[192], detail[128];
  title[0] = sub[0] = detail[0] = 0;
  const Ui2List &l = page.list;
  if (!l.open || !l.handle) {
    copy_str(title, sizeof(title), "Library unavailable");
    copy_str(sub, sizeof(sub), "Could not open list");
  } else if (!l.answered) {
    copy_str(title, sizeof(title), "Loading...");
    copy_str(sub, sizeof(sub), "Reading library");
  } else if (l.error < 0) {
    copy_str(title, sizeof(title), "Library unavailable");
    snprintf(sub, sizeof(sub), "Error %d", (int)l.error);
  } else if (app.scan.running) {
    copy_str(title, sizeof(title), "Scanning...");
    if (app.scan.failed)
      snprintf(sub, sizeof(sub), "%u files, %u tracks, %u failed", (unsigned)app.scan.files,
               (unsigned)app.scan.tracks, (unsigned)app.scan.failed);
    else
      snprintf(sub, sizeof(sub), "%u files, %u tracks", (unsigned)app.scan.files,
               (unsigned)app.scan.tracks);
    if (app.scan.folder[0]) copy_str(detail, sizeof(detail), app.scan.folder);
  } else if (wide_query(page.launch.query)) {
    copy_str(title, sizeof(title), "Library is empty");
    copy_str(sub, sizeof(sub), "Insert a card or start a scan");
  } else {
    switch (screen) {
      case UI2_SCR_PLAYLISTS:
        copy_str(title, sizeof(title), "No Playlists");
        copy_str(sub, sizeof(sub), "Pull down and tap New");
        break;
      case UI2_SCR_FAVOURITES:
        copy_str(title, sizeof(title), "No Favourites");
        copy_str(sub, sizeof(sub), "Songs you like appear here");
        break;
      case UI2_SCR_SEARCH:
      case UI2_SCR_SEARCH_RESULTS:
        if (pv.search_text[0] || (screen == UI2_SCR_SEARCH && app.kb_open)) {
          copy_str(title, sizeof(title), "Nothing Found");
          copy_str(sub, sizeof(sub), "Try a different search");
        }
        break;
      case UI2_SCR_RECENT:
        copy_str(title, sizeof(title), "Nothing Played Yet");
        copy_str(sub, sizeof(sub), "Listen to songs and they appear here");
        break;
      case UI2_SCR_ARTISTS:
        copy_str(title, sizeof(title), "No Artists");
        copy_str(sub, sizeof(sub), "Nothing to show here");
        break;
      case UI2_SCR_ALBUMS:
        copy_str(title, sizeof(title), "No Albums");
        copy_str(sub, sizeof(sub), "Nothing to show here");
        break;
      case UI2_SCR_ALBUM_ARTISTS:
        copy_str(title, sizeof(title), "No Album Artists");
        copy_str(sub, sizeof(sub), "Nothing to show here");
        break;
      case UI2_SCR_GENRES:
        copy_str(title, sizeof(title), "No Genres");
        copy_str(sub, sizeof(sub), "Nothing to show here");
        break;
      case UI2_SCR_FOLDERS:
      case UI2_SCR_FOLDER:
      case UI2_SCR_FOLDER_SONGS:
        copy_str(title, sizeof(title), "No Songs");
        copy_str(sub, sizeof(sub), "Nothing to show here");
        break;
      case UI2_SCR_PLAYLIST_SONGS:
        copy_str(title, sizeof(title), "No songs");
        copy_str(sub, sizeof(sub), "Nothing to show here");
        break;
      case UI2_SCR_ALBUM_PAGE:
        copy_str(title, sizeof(title), "No songs");
        copy_str(sub, sizeof(sub), "Nothing to show here");
        break;
      default:
        copy_str(title, sizeof(title), "No songs");
        copy_str(sub, sizeof(sub), "Nothing to show here");
        break;
    }
  }
  if (!title[0] && !sub[0]) {
    ui2_fill(0, 0, HALO_W - 1, HALO_H - 1, 0xFFFFFF);
    return;
  }
  draw_center_words(title, sub, detail);
}

// ---------------------------------------------------------------------------
// Draw helpers: toolbars, index strip, scroll thumb
// ---------------------------------------------------------------------------
static void draw_toolbar(LibPriv &pv, const char *left, const char *right, bool right_blue) {
  if (!band_hits(32, 84)) return;
  HaloFinger &f = halo_finger;
  const bool can_press = f.down && !f.dragging && !f.owner && f.y0 >= 44.0f && f.y0 < 84.0f;
  const bool pleft = can_press && pv.press_btn == BTN_TOOL_LEFT;
  const bool pright = can_press && pv.press_btn == BTN_TOOL_RIGHT;
  ui2_tile_pic("strip_tool", 0, 32, 360, 52);
  // UI3 7.3 #9: two equal buttons x 8..172 and 188..352, 38 high at y 39.
  ui2_button_draw(UI2_BTN_PLAYLIST, 8, 39, 164, left, pleft, 38);
  ui2_button_draw(right_blue ? UI2_BTN_PLAYLIST_LIT : UI2_BTN_PLAYLIST, 188, 39, 164, right,
                  pright, 38);
}

static bool strip_shown(int screen, int virtual_total, const LibPriv &pv, bool rail_active) {
  if (pv.force_strip || rail_active) return true;
  if (!(screen == UI2_SCR_ARTISTS || screen == UI2_SCR_ALBUMS ||
        screen == UI2_SCR_ALBUM_ARTISTS || screen == UI2_SCR_SONGS))
    return false;
  return virtual_total >= 30;
}

static void draw_scroll_thumb(const HaloList &hl, const LibPriv &pv, int screen, bool strip) {
  if (strip) return;
  if (screen == UI2_SCR_SEARCH || screen == UI2_SCR_SEARCH_RESULTS) return;
  if (!pv.thumb_shown) return;
  if (!band_hits(92, 468)) return;  // before list math/picture lookup outside its track
  if (hl.total <= hl.bottom - hl.top + 1.0f) return;
  float prog = halo_list_progress(hl);
  float vis = halo_list_visible(hl);
  int track_y = 92, track_h = 376;
  float h = track_h * fclamp(vis, 0.05f, 1.0f);
  if (h < 60.0f) h = 60.0f;
  if (h > (float)track_h) h = (float)track_h;
  int y = (int)lroundf((float)track_y + ((float)track_h - h) * fclamp(prog, 0.0f, 1.0f));
  ui2_scroll_thumb_draw(y, (int)lroundf(h));
}

// ---------------------------------------------------------------------------
// Draw: list pages
// ---------------------------------------------------------------------------
static void draw_music_menu_page(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  ui2_fill(0, 0, HALO_W - 1, HALO_H - 1, 0xFFFFFF);
  const float sc = page.list.list.scroll;
  const int total = 11;
  int first = (int)floorf((32.0f - sc) / 64.0f);
  if (first < 0) first = 0;
  for (int v = first; v < total; v++) {
    int y = (int)lroundf(sc) + v * 64;
    if (y >= HALO_H) break;
    if (!row_in_band(y)) continue;
    draw_standard_row_kept(app, page, pv, page.screen, v, y, page.pressed_row == v, false,
                           row_fade_for(pv, v));
  }
  draw_scroll_thumb(page.list.list, pv, page.screen, false);
}

static void draw_query_page(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  const int screen = page.screen;

  if (screen == UI2_SCR_ALBUM_PAGE) {
    if (!band_hits(32, HALO_H)) return;
    ui2_page_empty(32, 448);
    if (pv.loading_stage == 1) {
      draw_loading_rows(188);
      return;
    }
    if (pv.loading_stage == 2) {
      if (band_hits(200, 320)) {
        ui2_text_style(UI2_TS_EMPTY, "Loading...", 180, 236, 1, 328);
        ui2_text_style(UI2_TS_EMPTY_S, "Reading library", 180, 264, 1, 328);
      }
      return;
    }
    if (!pv.view_data_ok || pv.view_actual <= 0) {
      draw_empty_list(app, page, pv, screen);
      return;
    }
    const int actual = pv.view_actual;
    // Header scrolls away with the rows.
    const float sc = page.list.list.scroll;
    const int hdr_y = (int)lroundf(sc) - 156;
    if (hdr_y + 156 > 32 && band_hits(hdr_y, hdr_y + 156)) {
      ui2_cover_shadow_light_draw(8, hdr_y + 10, 136);
      draw_cover120(app, pv.album_art, 16, hdr_y + 18);
      const char *at = pv.album_title[0] ? pv.album_title : "Album";
      ui2_text_fade(UI2_TS_ROW, at, 150, hdr_y + 38, 0, 202);
      if (pv.album_artist[0]) ui2_text_fade(UI2_TS_SUB, pv.album_artist, 150, hdr_y + 60, 0, 202);
      char meta[64];
      if (pv.album_year > 0) {
        if (actual == 1) snprintf(meta, sizeof(meta), "%d, 1 song", (int)pv.album_year);
        else snprintf(meta, sizeof(meta), "%d, %d songs", (int)pv.album_year, actual);
      } else {
        if (actual == 1) snprintf(meta, sizeof(meta), "1 song");
        else snprintf(meta, sizeof(meta), "%d songs", actual);
      }
      ui2_text_style(UI2_TS_SUB, meta, 150, hdr_y + 80, 0, 202);
      HaloFinger &f = halo_finger;
      const bool can_press = f.down && !f.dragging && !f.owner && f.y0 >= 44.0f;
      const bool play_p = can_press && pv.press_btn == BTN_ALBUM_PLAY;
      const bool shuf_p = can_press && pv.press_btn == BTN_ALBUM_SHUFFLE;
      ui2_button_draw(UI2_BTN_SMALL, 150, hdr_y + 96, 96, "Play", play_p, 42);
      ui2_button_draw(UI2_BTN_SMALL, 254, hdr_y + 96, 98, "Shuffle", shuf_p, 42);
      ui2_fill(0, hdr_y + 155, HALO_W - 1, hdr_y + 155, UI2_COL_ALBUM_LINE);
    }
    int first = (int)floorf((32.0f - sc) / 64.0f);
    if (first < 0) first = 0;
    for (int i = first; i < actual; i++) {
      int y = (int)lroundf(sc) + i * 64;
      if (y >= HALO_H) break;
      if (!row_in_band(y)) continue;
      const bool row_sel = page.pressed_row == i;
      const float row_fade = row_fade_for(pv, i);
      if (!row_sel && row_fade > 0.0f) {
        draw_album_song_row(app, page, i, y, false, row_fade);
      } else {
        row_cached(app, page, i, y, row_sel | 4, [&](int at) {
          hui_row hr;
          if (!ui2_list_row(page.list, i, &hr)) return false;
          draw_album_song_row(app, page, i, at, row_sel, 0.0f);
          return true;
        });
      }
    }
    draw_scroll_thumb(page.list.list, pv, screen, false);
    return;
  }

  if (is_search_screen(screen)) {
    ui2_fill(0, 0, HALO_W - 1, HALO_H - 1, 0xFFFFFF);
    // Strip + field header (only in its 32..84 band).
    if (band_hits(32, 84)) {
      ui2_tile_pic("strip_tool", 0, 32, 360, 52);
      ui2_nine("field", 6, 37, 250, 42);
      ui2_pic_draw_name("sign_find", 16, 45);
      if (pv.search_text[0]) {
        int w = ui2_text_style(UI2_TS_ROW, pv.search_text, 46, 65, 0, 196);
        int cx = 46 + w + 2;
        if (cx > 246) cx = 246;
        ui2_fill(cx, 48, cx + 1, 67, UI2_COL_BLUE);
      }
      const bool cancel_p = halo_finger.down && !halo_finger.dragging && !halo_finger.owner &&
                            pv.press_btn == BTN_CANCEL;
      ui2_tool_button_draw(UI2_TOOL_SLATE, 262, 39, 92, "Cancel", cancel_p, 40);
    }
    // Empty search on the live Search page: idle white results area, no query.
    if (screen == UI2_SCR_SEARCH && !pv.search_text[0]) return;
    if (pv.loading_stage == 1) {
      draw_loading_rows(84);
      return;
    }
    if (pv.loading_stage == 2) {
      if (band_hits(200, 280)) ui2_text_style(UI2_TS_EMPTY_S, "Searching...", 180, 240, 1, 328);
      return;
    }
    if (!pv.view_data_ok) return;
    const int actual = pv.view_actual;
    if (actual <= 0) {
      if (pv.search_text[0]) {
        if (band_hits(84, HALO_H)) ui2_tile_pic("page_empty", 0, 84, 360, 396);
        if (band_hits(200, 320)) {
          ui2_text_style(UI2_TS_EMPTY, "Nothing Found", 180, 236, 1, 328);
          ui2_text_style(UI2_TS_EMPTY_S, "Try a different search", 180, 264, 1, 328);
        }
      }
      return;
    }
    const float sc = page.list.list.scroll;
    int first = (int)floorf((32.0f - sc) / 64.0f);
    if (first < 0) first = 0;
    for (int v = first; v < actual; v++) {
      int y = (int)lroundf(sc) + v * 64;
      if (y >= HALO_H) break;
      if (!row_in_band(y)) continue;
      draw_standard_row_kept(app, page, pv, screen, v, y, page.pressed_row == v, false,
                             row_fade_for(pv, v));
    }
    return;
  }

  // Standard list pages.
  ui2_fill(0, 0, HALO_W - 1, HALO_H - 1, 0xFFFFFF);
  const bool edit_page = screen == UI2_SCR_PLAYLIST_SONGS &&
                         (pv.edit_mode || pv.pick_mode || pv.toolbar);
  if (pv.loading_stage == 1) {
    // Empty white rows first; only after 300 ms do the loading words appear.
    draw_loading_rows(page.list.top_y);
    if (screen == UI2_SCR_PLAYLIST_SONGS && (pv.toolbar || pv.edit_mode || pv.pick_mode)) {
      const char *right = (pv.edit_mode || pv.pick_mode) ? "Done" : "Edit";
      draw_toolbar(pv, "Add", right, true);
    }
    return;
  }
  if (pv.loading_stage == 2) {
    draw_centered_empty("Loading...", "Reading library", nullptr);
    if (screen == UI2_SCR_PLAYLIST_SONGS && (pv.toolbar || pv.edit_mode || pv.pick_mode)) {
      const char *right = (pv.edit_mode || pv.pick_mode) ? "Done" : "Edit";
      draw_toolbar(pv, "Add", right, true);
    }
    return;
  }
  const bool data_ok = pv.view_data_ok != 0;
  const int actual = pv.view_actual;
  const int total = pv.view_total;
  if (!data_ok || total <= 0) {
    draw_empty_list(app, page, pv, screen);
    if (screen == UI2_SCR_PLAYLIST_SONGS && (pv.toolbar || pv.edit_mode || pv.pick_mode)) {
      // Keep the toolbar above the empty state.
      const char *right = (pv.edit_mode || pv.pick_mode) ? "Done" : "Edit";
      draw_toolbar(pv, "Add", right, true);
    }
    return;
  }
  (void)actual;
  const float sc = page.list.list.scroll;
  const bool strip = strip_shown(screen, total, pv, page.rail_active);
  int first = (int)floorf((32.0f - sc) / 64.0f);
  if (first < 0) first = 0;
  for (int v = first; v < total; v++) {
    int y = (int)lroundf(sc) + v * 64;
    if (y >= HALO_H) break;
    if (!row_in_band(y)) continue;
    if (screen == UI2_SCR_PLAYLIST_SONGS && pv.edit_mode && !pv.pick_mode) {
      draw_playlist_edit_row(app, page, pv, v, y, false);
    } else if (screen == UI2_SCR_PLAYLIST_SONGS && pv.pick_mode) {
      draw_playlist_pick_row(app, page, v, y);
    } else {
      // Layout for playlists toolbar items start at 84.
      draw_standard_row_kept(app, page, pv, screen, v, y, page.pressed_row == v, strip,
                             row_fade_for(pv, v));
    }
  }
  if (strip) {
    if (band_hits(32, HALO_H)) ui2_index_strip_draw();
    if ((page.rail_active || pv.force_rail) && band_hits(182, 330)) {
      char letter[2] = {page.rail_char ? page.rail_char : 'A', 0};
      // UI3 7.3 #4: solid while the list moves, 84 % (214) once it stands.
      ui2_index_tile_draw_a(letter, true, tile_list_moving(page, pv) ? 255 : 214);
    }
  }
  draw_scroll_thumb(page.list.list, pv, screen, strip);
  if (edit_page) {
    const char *right = (pv.edit_mode || pv.pick_mode) ? "Done" : "Edit";
    draw_toolbar(pv, "Add", right, true);
  }
  if (screen == UI2_SCR_PLAYLISTS && pv.toolbar) {
    draw_toolbar(pv, "New", pv.pl_edit ? "Done" : "Edit", true);
  }
}

static void draw_row_menu(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  (void)app;
  (void)page;
  // Darken the page copy (static overlay frame, 5-bit alpha blend) everywhere;
  // the inset card only touches the bands it covers.
  ui2_fill_alpha(0, 0, HALO_W - 1, HALO_H - 1, 0x000000, 153);
  const int n = menu_item_count(pv);
  Ui2SheetRow rows[7] = {};
  char labels[6][128] = {};
  rows[0].label = pv.menu_title;
  rows[0].grey = true;
  for (int i = 0; i < n; i++) {
    Ui2SheetRow &r = rows[i + 1];
    r.label = menu_item_label(pv, i, labels[i], sizeof(labels[i]));
    r.grey = false;
    r.tick = false;
    r.blue = pv.menu_sel == i;
    r.busy_frame = -1;
  }
  Ui2InsetSheet s;
  s.rows = rows;
  s.nrows = n + 1;
  s.pressed_row = -1;
  s.cancel_pressed = pv.menu_arm == 100;
  ui2_inset_sheet_draw(s);
}

// ---------------------------------------------------------------------------
// Row activation
// ---------------------------------------------------------------------------
static void activate_button(Ui2App &app, Ui2Page &page, LibPriv &pv, int btn, int v, bool &navigated);

static void activate_data_row(Ui2App &app, Ui2Page &page, LibPriv &pv, int v, int data_idx,
                              bool &navigated) {
  hui_row hr;
  memset(&hr, 0, sizeof(hr));
  if (!ui2_list_row(page.list, data_idx, &hr) || hr.missing) return;
  const int screen = page.screen;

  if (screen == UI2_SCR_PLAYLIST_SONGS && pv.pick_mode) {
    uint32_t pid = playlist_id_of(page);
    if (pid && hr.id) {
      hui_playlist_add(pid, HUI_LIB_SONGS, hr.id);
      ui2_toast_push(app, "Added to playlist");
      ui2_app_dirty(app);
    }
    return;
  }

  if (screen == UI2_SCR_PLAYLISTS && pv.pl_edit) {
    open_row_menu(app, page, pv, v, hr, data_idx, false);
    ui2_app_dirty(app);
    return;
  }

  if (hr.kind == HUI_LIB_SONGS) {
    if (page.list.open && page.list.handle)
      ui2_do_play_list(app, page.list.handle, data_idx, app.pb.shuffle ? 1 : 0);
    else
      ui2_do_play_item(app, HUI_LIB_SONGS, hr.id, app.pb.shuffle ? 1 : 0);
    ui2_app_dirty(app);
    navigated = true;
    ui2_nav_push(UI2_SCR_NOW_PLAYING, nullptr, true);
    return;
  }
  if (hr.kind == HUI_LIB_FOLDERS) {
    navigated = true;
    open_folder(hr.id, hr.title);
    return;
  }
  if (hr.kind == HUI_LIB_ALBUMS) {
    navigated = true;
    open_album_page(hr.id, hr.art, hr.title, hr.subtitle, true);
    return;
  }
  if (hr.kind == HUI_LIB_ARTISTS || hr.kind == HUI_LIB_ALBUM_ARTISTS) {
    navigated = true;
    open_albums_filtered(hr.kind, hr.id, hr.title);
    return;
  }
  if (hr.kind == HUI_LIB_GENRES) {
    navigated = true;
    open_songs_filtered(HUI_LIB_GENRES, hr.id, hr.title);
    return;
  }
  if (hr.kind == HUI_LIB_PLAYLISTS) {
    navigated = true;
    open_playlist_songs(hr.id, hr.title);
    return;
  }
  (void)pv;
}

static void activate_virtual_row(Ui2App &app, Ui2Page &page, LibPriv &pv, int v, bool &navigated) {
  const int screen = page.screen;
  if (screen == UI2_SCR_MUSIC_MENU) {
    switch (v) {
      case 0:
        if (app.has_track || music_menu_live_kind(app) != HUI_LIVE_NONE) {
          navigated = true;
          ui2_nav_push(UI2_SCR_NOW_PLAYING, nullptr, true);
        }
        return;
      case 1: {
        hui_query q = default_query(UI2_SCR_PLAYLISTS);
        navigated = true;
        push_library_launch(UI2_SCR_PLAYLISTS, q, "Playlists", true);
        return;
      }
      case 2: {
        hui_query q = default_query(UI2_SCR_ARTISTS);
        navigated = true;
        push_library_launch(UI2_SCR_ARTISTS, q, "Artists", true);
        return;
      }
      case 3: {
        hui_query q = default_query(UI2_SCR_ALBUMS);
        navigated = true;
        push_library_launch(UI2_SCR_ALBUMS, q, "Albums", true);
        return;
      }
      case 4: {
        hui_query q = default_query(UI2_SCR_SONGS);
        navigated = true;
        push_library_launch(UI2_SCR_SONGS, q, "Songs", true);
        return;
      }
      case 5: {
        hui_query q = default_query(UI2_SCR_GENRES);
        navigated = true;
        push_library_launch(UI2_SCR_GENRES, q, "Genres", true);
        return;
      }
      case 6: {
        hui_query q = default_query(UI2_SCR_FOLDERS);
        navigated = true;
        push_library_launch(UI2_SCR_FOLDERS, q, "Folders", true);
        return;
      }
      case 7: {
        hui_query q = default_query(UI2_SCR_ALBUM_ARTISTS);
        navigated = true;
        push_library_launch(UI2_SCR_ALBUM_ARTISTS, q, "Album Artists", true);
        return;
      }
      case 8: {
        hui_query q = default_query(UI2_SCR_FAVOURITES);
        navigated = true;
        push_library_launch(UI2_SCR_FAVOURITES, q, "Favourites", true);
        return;
      }
      case 9: {
        hui_query q = default_query(UI2_SCR_RECENT);
        navigated = true;
        push_library_launch(UI2_SCR_RECENT, q, "Recently Played", true);
        return;
      }
      case 10: {
        hui_query q;
        memset(&q, 0, sizeof(q));
        q.kind = HUI_LIB_RECENT_ADDED;
        q.parent_kind = HUI_LIB_SONGS;
        q.sort = HUI_SORT_NAME;
        navigated = true;
        push_library_launch(UI2_SCR_RECENT, q, "Recently Added", true);
        return;
      }
      default:
        return;
    }
  }

  const int extra = extra_rows(screen);
  if (v < extra) {
    if (screen == UI2_SCR_ALBUMS) {
      hui_query q = albums_songs_query(page);
      navigated = true;
      push_library_launch(UI2_SCR_SONGS, q, "Songs", true);
    } else if (screen == UI2_SCR_SONGS || screen == UI2_SCR_FAVOURITES) {
      if (page.list.open && page.list.handle) {
        ui2_do_play_list(app, page.list.handle, 0, 1);
        ui2_app_dirty(app);
        if (app.pb.count > 0) {
          navigated = true;
          ui2_nav_push(UI2_SCR_NOW_PLAYING, nullptr, true);
        }
      }
    }
    return;
  }
  const int di = v - extra;
  if (screen == UI2_SCR_PLAYLIST_SONGS && pv.edit_mode && !pv.pick_mode) return;
  activate_data_row(app, page, pv, v, di, navigated);
}

static void activate_button(Ui2App &app, Ui2Page &page, LibPriv &pv, int btn, int v, bool &navigated) {
  const int screen = page.screen;
  switch (btn) {
    case BTN_CANCEL:
      navigated = true;
      ui2_nav_pop(true);
      return;
    case BTN_ALBUM_PLAY:
      if (page.list.open && page.list.answered && page.list.error >= 0 &&
          hui_list_count(page.list.handle) > 0) {
        ui2_do_play_list(app, page.list.handle, 0, 0);
        ui2_app_dirty(app);
        navigated = true;
        ui2_nav_push(UI2_SCR_NOW_PLAYING, nullptr, true);
      }
      return;
    case BTN_ALBUM_SHUFFLE:
      if (page.list.open && page.list.answered && page.list.error >= 0 &&
          hui_list_count(page.list.handle) > 0) {
        ui2_do_play_list(app, page.list.handle, 0, 1);
        ui2_app_dirty(app);
        navigated = true;
        ui2_nav_push(UI2_SCR_NOW_PLAYING, nullptr, true);
      }
      return;
    case BTN_TOOL_LEFT: {
      if (screen == UI2_SCR_PLAYLIST_SONGS) {
        if (!pv.pick_mode) {
          // Add: pick songs (all songs list) with a blue plus.
          pv.pick_mode = 1;
          pv.edit_mode = 1;
          pv.toolbar = 1;
          pv.delete_row = -1;
          hui_query q;
          memset(&q, 0, sizeof(q));
          q.kind = HUI_LIB_SONGS;
          q.parent_kind = HUI_LIB_SONGS;
          q.sort = HUI_SORT_NAME;
          page.list.top_y = 84;
          page.list.row_h = 64;
          ui2_list_open(app, page.list, q);
          mark_list_opened(pv);
          ui2_list_ensure_ready(app, page.list);
          sync_layout(app, page, pv);
          if (page.list.list_ready) halo_list_reset(page.list.list);
          ui2_app_dirty(app);
        }
      } else if (screen == UI2_SCR_PLAYLISTS) {
        // New: create a playlist with the next free name.
        int n = 1;
        if (page.list.open && page.list.answered && page.list.error >= 0)
          n = hui_list_count(page.list.handle) + 1;
        char name[64];
        snprintf(name, sizeof(name), "New Playlist %d", n);
        hui_playlist_new(name);
        ui2_toast_push(app, "Playlist created");
        ui2_app_dirty(app);
      }
      return;
    }
    case BTN_TOOL_RIGHT: {
      if (screen == UI2_SCR_PLAYLIST_SONGS) {
        if (pv.pick_mode) {
          // Done from picker: back to playlist edit with the playlist list.
          pv.pick_mode = 0;
          pv.edit_mode = 1;
          pv.toolbar = 1;
          page.list.top_y = 84;
          page.list.row_h = 64;
          ui2_list_open(app, page.list, page.launch.query);
          mark_list_opened(pv);
          ui2_list_ensure_ready(app, page.list);
          sync_layout(app, page, pv);
          if (page.list.list_ready) halo_list_reset(page.list.list);
          ui2_app_dirty(app);
        } else if (pv.edit_mode) {
          // Done: leave edit mode and hide the toolbar.
          pv.edit_mode = 0;
          pv.toolbar = 0;
          pv.delete_row = -1;
          page.list.top_y = 32;
          sync_layout(app, page, pv);
          if (page.list.list_ready) {
            // Keep the playlist query open, just relaid at y=32.
            halo_list_reset(page.list.list);
          }
          ui2_app_dirty(app);
        } else if (pv.toolbar) {
          pv.edit_mode = 1;
          pv.delete_row = -1;
          ui2_app_dirty(app);
        }
      } else if (screen == UI2_SCR_PLAYLISTS) {
        if (pv.pl_edit) {
          pv.pl_edit = 0;
          pv.toolbar = 0;
          page.list.top_y = 32;
          sync_layout(app, page, pv);
          if (page.list.list_ready) halo_list_reset(page.list.list);
        } else {
          pv.pl_edit = 1;
        }
        ui2_app_dirty(app);
      }
      return;
    }
    case BTN_MINUS: {
      if (screen == UI2_SCR_PLAYLIST_SONGS && pv.edit_mode && v >= 0) {
        pv.delete_row = (pv.delete_row == v) ? -1 : v;
        ui2_app_dirty(app);
      }
      return;
    }
    case BTN_DELETE: {
      if (screen == UI2_SCR_PLAYLIST_SONGS && pv.edit_mode && v >= 0 && pv.delete_row == v) {
        uint32_t pid = playlist_id_of(page);
        if (pid) hui_playlist_remove(pid, v);
        pv.delete_row = -1;
        ui2_app_dirty(app);
      }
      return;
    }
    default:
      return;
  }
}

// ---------------------------------------------------------------------------
// Input helpers
// ---------------------------------------------------------------------------
static bool supports_hold(int screen, int v) {
  if (screen == UI2_SCR_MUSIC_MENU) return false;
  if (v < extra_rows(screen)) return false;
  if (screen == UI2_SCR_SEARCH && false) return false;
  return true;
}

static void rail_update(Ui2App &app, Ui2Page &page, int screen, float y, int virtual_total) {
  if (virtual_total <= 0) return;
  int row = ui2_index_row_from_y((int)lroundf(y), virtual_total);
  // The bottom edge of the strip always means the last row, even for lists
  // taller than the 448 px range (floor(447*rows/448) falls short there).
  if (y >= 479.0f) row = virtual_total - 1;
  char ch = virtual_row_letter(page, screen, row);
  if (page.rail_row != row || page.rail_char != ch) {
    page.rail_row = row;
    page.rail_char = ch;
    ui2_app_dirty(app);
  }
}

static void rail_apply_jump(Ui2App &app, Ui2Page &page, LibPriv &pv, int screen, int virtual_total) {
  if (virtual_total <= 0) return;
  HaloList &hl = page.list.list;
  const int row = iclamp(page.rail_row, 0, virtual_total - 1);
  const float h = (float)virtual_total * 64.0f;
  const float top = (float)page.list.top_y;
  const float min_scroll = (h > (float)HALO_H - top) ? (float)HALO_H - h : top;
  float sc = top - (float)row * 64.0f;
  if (sc < min_scroll) sc = min_scroll;
  if (sc > top) sc = top;
  hl.scroll = sc;
  hl.fling_v = 0.0f;
  hl.flinging = false;
  hl.back_on = false;
  pv.last_scroll = sc;
  pv.thumb_until = halo_ms() + 600u;
  pv.thumb_shown = 1;
  ui2_app_dirty(app);
  (void)screen;
}

static void maybe_pulldown_toolbar(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  const int screen = page.screen;
  if (!(screen == UI2_SCR_PLAYLISTS || screen == UI2_SCR_PLAYLIST_SONGS)) return;
  if (screen == UI2_SCR_PLAYLISTS && pv.toolbar) return;
  if (screen == UI2_SCR_PLAYLIST_SONGS && (pv.toolbar || pv.edit_mode || pv.pick_mode)) return;
  HaloFinger &f = halo_finger;
  HaloList &hl = page.list.list;
  if (f.released && f.owner == &hl && hl.scroll > hl.top + 18.0f) {
    pv.toolbar = 1;
    if (screen == UI2_SCR_PLAYLISTS) pv.pl_edit = 0;
    hl.fling_v = 0.0f;
    hl.flinging = false;
    hl.back_on = false;
    sync_layout(app, page, pv);
    if (page.list.list_ready) halo_list_reset(page.list.list);
    ui2_app_dirty(app);
  }
  (void)app;
}

// Visible-only cover warm-up in update: covers are requested here (not in
// draw) and only for the rows/header that are on screen at the current scroll.
static void prefetch_visible_covers(Ui2App &app, Ui2Page &page, LibPriv &pv) {
  const int screen = page.screen;
  const float sc = page.list.list.scroll;
  if (screen == UI2_SCR_ALBUM_PAGE) {
    if (!pv.view_data_ok || pv.view_actual <= 0) return;
    if (pv.prefetch_screen == screen && pv.prefetch_total == pv.view_actual &&
        pv.prefetch_handle == page.list.handle && pv.prefetch_content == app.content_no &&
        pv.prefetch_art == pv.album_art && pv.prefetch_scroll == sc && !pv.test_loading)
      return;
    pv.prefetch_screen = screen;
    pv.prefetch_total = pv.view_actual;
    pv.prefetch_handle = page.list.handle;
    pv.prefetch_content = app.content_no;
    pv.prefetch_art = pv.album_art;
    pv.prefetch_scroll = sc;
    covref_reset();
    const int hdr_y = (int)lroundf(sc) - 156;
    if (pv.album_art && hdr_y + 156 > 32 && hdr_y < HALO_H) {
      const uint16_t *p = ui2_cover_get(app, pv.album_art, 120);
      covref_put(pv.album_art, 120, p);
      if (!p) {
        const uint16_t *p64 = ui2_cover_get(app, pv.album_art, 64);
        covref_put(pv.album_art, 64, p64);
      }
    }
    return;
  }
  if (!(screen == UI2_SCR_ARTISTS || screen == UI2_SCR_ALBUM_ARTISTS || screen == UI2_SCR_ALBUMS))
    return;
  if (!pv.view_data_ok || pv.view_total <= 0) return;
  if (pv.prefetch_screen == screen && pv.prefetch_total == pv.view_total &&
      pv.prefetch_handle == page.list.handle && pv.prefetch_content == app.content_no &&
      pv.prefetch_art == 0 && pv.prefetch_scroll == sc && !pv.test_loading)
    return;
  pv.prefetch_screen = screen;
  pv.prefetch_total = pv.view_total;
  pv.prefetch_handle = page.list.handle;
  pv.prefetch_content = app.content_no;
  pv.prefetch_art = 0;
  pv.prefetch_scroll = sc;
  covref_reset();
  int first = (int)floorf((32.0f - sc) / 64.0f);
  if (first < 0) first = 0;
  for (int v = first; v < pv.view_total; v++) {
    int y = (int)lroundf(sc) + v * 64;
    if (y >= HALO_H) break;
    if (y + UI2_ROW_H <= 32) continue;
    hui_row hr;
    memset(&hr, 0, sizeof(hr));
    if (!get_row(page, screen, v, &hr, nullptr)) continue;
    if (hr.art) {
      const uint16_t *p = ui2_cover_get(app, hr.art, 64);
      covref_put(hr.art, 64, p);
    }
  }
}

// ---------------------------------------------------------------------------
// Update
// ---------------------------------------------------------------------------
static void library_update_impl(Ui2App &app, Ui2Page &page, float dt) {
  HaloFinger &f = halo_finger;
  LibPriv &pv = *ui2_priv<LibPriv>(page);
  const int screen = page.screen;

  // ---- return-row blue fade (UI3 7.3 #1 / NANO7-SPEC 9.4) ----
  // Text already draws normal black/grey while fading; only the blue row
  // background fades 1 -> 0 on a 300 ms quad-out curve. A new finger stops it
  // at once (row returns to normal white), and the fade only starts once this
  // page is really back on top (not hidden under a child or during a slide).
  if (f.down || f.pressed) {
    if (pv.ret_active || pv.ret_pending) {
      const bool was_active = pv.ret_active != 0;
      ret_reset(pv);
      if (was_active) ui2_app_dirty(app);
    }
  } else {
    if (pv.ret_pending && ui2_nav_top() == &page && !app.push_wait &&
        app.trans_mode == UI2_TRANS_NONE) {
      if (pv.ret_shown && pv.ret_row >= 0) {
        pv.ret_pending = 0;
        pv.ret_active = 1;
        pv.ret_start_ms = halo_ms();
        pv.ret_fade = 1.0f;
        ui2_app_dirty(app);
      } else {
        // Push wait cancelled by pop (or row gone): no fade, no damage.
        pv.ret_pending = 0;
        pv.ret_shown = 0;
        pv.ret_row = -1;
        pv.ret_fade = 0.0f;
      }
    }
    if (pv.ret_active) {
      const uint32_t elapsed = (uint32_t)(halo_ms() - pv.ret_start_ms);
      if (elapsed >= kRowFadeMs) {
        pv.ret_active = 0;
        pv.ret_shown = 0;
        pv.ret_row = -1;
        pv.ret_fade = 0.0f;
        ui2_app_dirty(app);
      } else {
        const float u = (float)elapsed / (float)kRowFadeMs;
        const float q = 1.0f - u;
        const float nf = q * q;  // 1 - quad_out(u)
        if (nf != pv.ret_fade) {
          pv.ret_fade = nf;
          ui2_app_dirty(app);
        }
      }
    }
  }

  if (pv.menu_open) {
    // Late art can arrive while the menu dims the list underneath; refresh the
    // cover references so the rows behind the sheet show the real cover too.
    prefetch_visible_covers(app, page, pv);
    menu_update(app, page, pv);
    return;
  }

  // ---- search screen: keyboard sync + live results + cancel/drag-hide ----
  if (screen == UI2_SCR_SEARCH) {
    const bool kb_open = ui2_keyboard_is_open(app);
    if (kb_open) {
      pv.kb_was_open = 1;
      const char *live = ui2_keyboard_text(app);
      if (live && strcmp(live, pv.kb_last) != 0) {
        // Latest typed text wins; the old query handle is closed so its late
        // events are ignored, and empty text closes the query (no stale rows).
        search_apply_text(app, page, pv, live);
      }
      if (f.down && f.dragging && f.y0 >= 84.0f && f.y0 < 276.0f) {
        // Dragging the results hides the keyboard and leaves the live results.
        const char *cur = ui2_keyboard_text(app);
        if (cur && strcmp(cur, pv.search_text) != 0) search_apply_text(app, page, pv, cur);
        ui2_keyboard_close(app);
        pv.kb_was_open = 0;
        pv.kb_done_fired = 1;
        ui2_app_dirty(app);
      }
    } else if (pv.kb_was_open && !pv.kb_done_fired) {
      // Cancel on the keyboard closes the page.
      pv.kb_was_open = 0;
      ui2_nav_pop(true);
      return;
    } else if (strcmp(page.list.query.search, pv.search_text) != 0 ||
               (pv.search_text[0] && !page.list.open)) {
      // Returning from Search Results (or Done right after typing) keeps the
      // query in step with the text shown in the field.
      search_apply_text(app, page, pv, pv.search_text);
    }
  }

  if (page.list.open || page.list.handle) ui2_list_ensure_ready(app, page.list);
  if (screen == UI2_SCR_ALBUMS && pv.aux_handle && !pv.aux_ready && hui_list_ready(pv.aux_handle)) {
    pv.aux_count = hui_list_count(pv.aux_handle);
    pv.aux_ready = 1;
    ui2_app_dirty(app);
  }
  if (screen == UI2_SCR_ALBUM_PAGE) album_refresh_meta(app, page, pv);
  sync_layout(app, page, pv);

  const bool data_ok = pv.view_data_ok != 0;
  const int actual = pv.view_actual;
  const int virtual_total = pv.view_total;
  const bool strip = strip_shown(screen, virtual_total, pv, page.rail_active);

  // ---- new touch: work out what was pressed ----
  if (f.pressed && !f.owner) {
    pv.press_v = -1;
    pv.press_btn = BTN_NONE;
    page.pressed_row = -1;
    pv.press_nav = 0;
    pv.force_rail = 0;

    if (f.y0 >= 44.0f) {
      const float sc = page.list.list.scroll;
      if (is_search_screen(screen)) {
        if (f.y0 < 84.0f) {
          if (f.x0 >= 256.0f && f.x0 < 360.0f) pv.press_btn = BTN_CANCEL;
        } else if (data_ok && virtual_total > 0) {
          int v = (int)floorf((f.y0 - sc) / 64.0f);
          if (v >= 0 && v < virtual_total) pv.press_v = v;
        }
      } else if (screen == UI2_SCR_ALBUM_PAGE) {
        const int off = (int)lroundf(sc) - 188;
        if (f.y0 >= (float)(122 + off) && f.y0 < (float)(184 + off)) {
          if (f.x0 >= 146.0f && f.x0 < 250.0f) pv.press_btn = BTN_ALBUM_PLAY;
          else if (f.x0 >= 250.0f && f.x0 < 360.0f) pv.press_btn = BTN_ALBUM_SHUFFLE;
        } else if (f.y0 >= sc && data_ok) {
          int v = (int)floorf((f.y0 - sc) / 64.0f);
          if (v >= 0 && v < virtual_total) pv.press_v = v;
        }
      } else if (screen == UI2_SCR_PLAYLIST_SONGS &&
                 (pv.toolbar || pv.edit_mode || pv.pick_mode)) {
        if (f.y0 < 84.0f) {
          // UI3 7.3 #9 strict button rects: x 8..172 left, 188..352 right.
          if (f.x0 >= 8.0f && f.x0 < 172.0f) pv.press_btn = BTN_TOOL_LEFT;
          else if (f.x0 >= 188.0f && f.x0 < 352.0f) pv.press_btn = BTN_TOOL_RIGHT;
        } else if (data_ok && virtual_total > 0) {
          int v = (int)floorf((f.y0 - sc) / 64.0f);
          if (v >= 0 && v < virtual_total) {
            if (pv.edit_mode && !pv.pick_mode) {
              if (f.x0 < 52.0f) {
                pv.press_btn = BTN_MINUS;
                pv.press_v = v;
              } else if (pv.delete_row == v && f.x0 >= 256.0f && f.x0 < 360.0f) {
                pv.press_btn = BTN_DELETE;
                pv.press_v = v;
              } else if (pv.delete_row != v && f.x0 >= 308.0f) {
                if (halo_finger_claim(&pv)) {
                  pv.press_btn = BTN_GRIP;
                  pv.press_v = v;
                  pv.grip_drag = 1;
                  pv.grip_from = v;
                  pv.grip_to = v;
                }
              }
            } else {
              pv.press_v = v;
            }
          }
        }
      } else if (screen == UI2_SCR_PLAYLISTS && pv.toolbar && f.y0 < 84.0f) {
        // UI3 7.3 #9 strict button rects: x 8..172 left, 188..352 right.
        if (f.x0 >= 8.0f && f.x0 < 172.0f) pv.press_btn = BTN_TOOL_LEFT;
        else if (f.x0 >= 188.0f && f.x0 < 352.0f) pv.press_btn = BTN_TOOL_RIGHT;
      } else if (strip && f.x0 >= 328.0f && !is_search_screen(screen)) {
        if (halo_finger_claim(&pv)) {
          page.rail_active = true;
          HaloList &hl = page.list.list;
          hl.fling_v = 0.0f;
          hl.flinging = false;
          hl.back_on = false;
          rail_update(app, page, screen, f.y0, virtual_total);
          ui2_app_dirty(app);
        }
      } else if ((data_ok || screen == UI2_SCR_MUSIC_MENU) && virtual_total > 0) {
        int v = (int)floorf((f.y0 - sc) / 64.0f);
        if (v >= 0 && v < virtual_total) {
          if (screen == UI2_SCR_PLAYLIST_SONGS && pv.edit_mode && !pv.pick_mode) {
            // edit body taps do nothing
          } else {
            pv.press_v = v;
          }
        }
      }
    }
  }

  // ---- hold 0.5 s: row menu ----
  if (f.down && !f.dragging && !f.owner && pv.press_v >= 0 && pv.press_btn == BTN_NONE &&
      supports_hold(screen, pv.press_v) &&
      !(screen == UI2_SCR_PLAYLIST_SONGS && (pv.edit_mode || pv.pick_mode))) {
    if ((uint32_t)(halo_ms() - f.t0) >= 500u) {
      hui_row hr;
      memset(&hr, 0, sizeof(hr));
      int di = -1;
      if (get_row(page, screen, pv.press_v, &hr, &di) && !hr.missing) {
        if (halo_finger_claim(&pv)) {
          open_row_menu(app, page, pv, pv.press_v, hr, di, true);
          pv.press_v = -1;
          pv.press_btn = BTN_NONE;
          page.pressed_row = -1;
          ui2_app_dirty(app);
          return;
        }
      }
    }
  }

  // ---- index strip drag ----
  if (page.rail_active) {
    if (f.down) {
      rail_update(app, page, screen, f.y, virtual_total);
    } else {
      rail_apply_jump(app, page, pv, screen, virtual_total);
      page.rail_active = false;
      ui2_app_dirty(app);
    }
  }

  // ---- playlist grip drag ----
  if (pv.grip_drag) {
    if (f.down && data_ok && actual > 0) {
      const float sc = page.list.list.scroll;
      int target = (int)floorf((f.y - sc) / 64.0f);
      target = iclamp(target, 0, actual - 1);
      if (target != pv.grip_to) {
        pv.grip_to = target;
        ui2_app_dirty(app);
      }
    } else if (!f.down) {
      uint32_t pid = playlist_id_of(page);
      if (pid && pv.grip_from >= 0 && pv.grip_to >= 0 && pv.grip_from != pv.grip_to)
        hui_playlist_move(pid, pv.grip_from, pv.grip_to);
      pv.grip_drag = 0;
      pv.grip_from = pv.grip_to = -1;
      ui2_app_dirty(app);
    }
  }

  // ---- pull-down toolbar (Playlists / Playlist Songs) ----
  maybe_pulldown_toolbar(app, page, pv);

  // ---- list physics ----
  bool take_touch = !page.rail_active && !pv.grip_drag && !(screen == UI2_SCR_SEARCH && app.kb_open);
  if (take_touch || page.list.list_ready) {
    const float old_sc = page.list.list.scroll;
    if (take_touch && halo_finger.y0 >= 44.0f) ui2_list_catch(page.list.list);
    halo_list_update(page.list.list, dt, take_touch, false);
    if (fabsf(page.list.list.scroll - old_sc) > 0.01f) {
      pv.last_scroll = page.list.list.scroll;
      pv.thumb_until = halo_ms() + 600u;
      pv.thumb_shown = 1;
      ui2_app_dirty(app);
    }
  }
  if (pv.thumb_shown && (int32_t)(halo_ms() - pv.thumb_until) >= 0) {
    pv.thumb_shown = 0;
    ui2_app_dirty(app);
  }
  if (page.list.list.moving || page.list.list.flinging || page.list.list.back_on) ui2_app_dirty(app);
  // Letter tile solid <-> 84 %: dirty the frame when the moving state flips.
  {
    const bool tile_moving = tile_list_moving(page, pv);
    if (tile_moving != (pv.tile_moving != 0)) {
      pv.tile_moving = tile_moving ? 1 : 0;
      ui2_app_dirty(app);
    }
  }

  // ---- pressed row visual (ui2_press_shown) ----
  int new_pressed = -1;
  if (f.down && !f.dragging && !f.owner && pv.press_v >= 0 && pv.press_btn == BTN_NONE &&
      ui2_press_shown())
    new_pressed = pv.press_v;
  if (page.pressed_row != new_pressed) {
    page.pressed_row = new_pressed;
    ui2_app_dirty(app);
  }

  // ---- release: tap ----
  if (f.released && f.tap && !f.owner) {
    const int btn = pv.press_btn;
    const int v = pv.press_v;
    pv.press_btn = BTN_NONE;
    pv.press_v = -1;
    if (btn != BTN_NONE) {
      if (btn == BTN_GRIP) {
        page.pressed_row = -1;
        return;
      }
      bool nav = false;
      activate_button(app, page, pv, btn, v, nav);
      if (nav && ui2_nav_top() != &page) {
        // The app may hold the page slide up to 80 ms until the new list has its
        // rows; keep the tapped row blue for the parent draw and the kept slide.
        // The app clears pressed_row when the push finishes (or is cancelled).
        if (v >= 0) {
          ret_record_nav(pv, v);
          page.pressed_row = v;
        }
        pv.press_nav = 1;
        ui2_app_dirty(app);
        return;
      }
      page.pressed_row = -1;
      ui2_app_dirty(app);
    } else if (v >= 0) {
      bool nav = false;
      activate_virtual_row(app, page, pv, v, nav);
      if (nav && ui2_nav_top() != &page) {
        ret_record_nav(pv, v);
        page.pressed_row = v;
        pv.press_nav = 1;
        ui2_app_dirty(app);
        return;
      }
      page.pressed_row = -1;
      ui2_app_dirty(app);
    } else {
      page.pressed_row = -1;
    }
  }

  if (!f.down) {
    if (pv.press_btn == BTN_GRIP) pv.press_btn = BTN_NONE;
    else if (pv.press_btn != BTN_NONE) {
      pv.press_btn = BTN_NONE;
      pv.press_v = -1;
      ui2_app_dirty(app);
    }
    if (pv.press_nav) {
      // App owns clearing the parent's pressed row after a navigation tap; it
      // clears page.pressed_row itself when the push finishes or cancels.
      if (page.pressed_row == -1) pv.press_nav = 0;
    } else if (page.pressed_row != -1) {
      page.pressed_row = -1;
      ui2_app_dirty(app);
    }
  }
  prefetch_visible_covers(app, page, pv);
}

// ---------------------------------------------------------------------------
// Ops
// ---------------------------------------------------------------------------
static void lib_enter(Ui2App &app, Ui2Page &page) {
  const int screen = page.screen;
  open_screen_list(app, page, *ui2_priv<LibPriv>(page));
  LibPriv &pv = *ui2_priv<LibPriv>(page);

  // Default bar title corrections (catalogue defaults cover most).
  if (screen == UI2_SCR_FOLDER && !page.title[0]) copy_str(page.title, sizeof(page.title), "Folder");
  if (screen == UI2_SCR_FOLDER_SONGS && !page.title[0]) copy_str(page.title, sizeof(page.title), "Folder Songs");

  if (screen == UI2_SCR_SEARCH) {
    ui2_keyboard_open(app, "Search", pv.search_text, 40, search_done_cb);
    pv.kb_was_open = 1;
    pv.kb_done_fired = 0;
    copy_str(pv.kb_last, sizeof(pv.kb_last), pv.search_text);
  }
  sync_layout(app, page, pv);
  prefetch_visible_covers(app, page, pv);
}

static void lib_leave(Ui2App &app, Ui2Page &page) {
  LibPriv &pv = *ui2_priv<LibPriv>(page);
  aux_close(pv);
  menu_pl_close(pv);
  ret_reset(pv);
  if (page.screen == UI2_SCR_SEARCH && app.kb_open) ui2_keyboard_close(app);
  page.rail_active = false;
}

static void lib_update(Ui2App &app, Ui2Page &page, float dt) {
  library_update_impl(app, page, dt);
}

static void lib_draw(Ui2App &app, Ui2Page &page) {
  LibPriv &pv = *ui2_priv<LibPriv>(page);
  const int screen = page.screen;
  if (pv.menu_open) {
    // Draw the underlying page, then the sheet over a darkened copy.
    if (screen == UI2_SCR_MUSIC_MENU) draw_music_menu_page(app, page, pv);
    else draw_query_page(app, page, pv);
    draw_row_menu(app, page, pv);
    return;
  }
  if (screen == UI2_SCR_MUSIC_MENU) draw_music_menu_page(app, page, pv);
  else draw_query_page(app, page, pv);
}

static void lib_event(Ui2App &app, Ui2Page &page, const hui_event &ev) {
  LibPriv &pv = *ui2_priv<LibPriv>(page);
  if (ev.type == HUI_EV_LIST) {
    if (pv.aux_handle && ev.id == pv.aux_handle) {
      pv.aux_count = ev.value >= 0 ? ev.value : 0;
      pv.aux_ready = 1;
      ui2_app_dirty(app);
    }
    if (pv.menu_pl_handle && ev.id == pv.menu_pl_handle) {
      pv.menu_pl_count = ev.value >= 0 ? ev.value : 0;
      pv.menu_pl_ready = 1;
      menu_pl_cache(pv);
      ui2_app_dirty(app);
    }
    if (page.list.handle && ev.id == page.list.handle) {
      // The app already applied the answer to page.list; refresh the cached
      // view/loading snapshot for a kept-page draw in the same tick.
      sync_layout(app, page, pv);
    }
  } else if (ev.type == HUI_EV_LIBRARY) {
    if (page.screen == UI2_SCR_ALBUMS) aux_reopen(app, page, pv);
    if (page.list.open) mark_list_opened(pv);
    sync_layout(app, page, pv);
    ui2_app_dirty(app);
  } else if (ev.type == HUI_EV_ART || ev.type == HUI_EV_TRACK ||
             ev.type == HUI_EV_STATE || ev.type == HUI_EV_QUEUE) {
    ui2_app_dirty(app);
  }
}

static bool lib_bar_tap(Ui2App &app, Ui2Page &page) {
  LibPriv &pv = *ui2_priv<LibPriv>(page);
  if (pv.menu_open) return false;
  HaloList &hl = page.list.list;
  if (!page.list.list_ready) return false;
  const float top = (float)desired_top_y(page.screen, pv);
  hl.scroll = top;
  hl.last = -1e9f;
  hl.fling_v = 0.0f;
  hl.flinging = false;
  hl.back_on = false;
  pv.thumb_shown = 0;
  ui2_app_dirty(app);
  return true;
}

static bool lib_back_blocked(Ui2App &app, Ui2Page &page) {
  (void)app;
  LibPriv &pv = *ui2_priv<LibPriv>(page);
  return pv.menu_open != 0 || pv.grip_drag != 0;
}

static const Ui2ScreenOps kLibOps = {
    lib_enter, lib_update, lib_draw, lib_leave, nullptr, lib_event, lib_bar_tap, lib_back_blocked};

// ---------------------------------------------------------------------------
// Hidden test states
// ---------------------------------------------------------------------------
static Ui2Launch make_launch(const hui_query &q, const char *title, int mode = 0, int arg = 0) {
  Ui2Launch l;
  l.mode = mode;
  l.arg = arg;
  l.kind = q.kind;
  l.parent_kind = q.parent_kind;
  l.parent = q.parent;
  l.query = q;
  l.has_query = true;
  if (q.search[0]) copy_str(l.search, sizeof(l.search), q.search);
  if (title) copy_str(l.title, sizeof(l.title), title);
  return l;
}

static int open_lib_state(int screen, const hui_query &q, const char *title) {
  Ui2Launch l = make_launch(q, title);
  return ui2_nav_push(screen, &l, false);
}

static void force_sync_top(Ui2App &app, Ui2Page &page) {
  LibPriv &pv = *ui2_priv<LibPriv>(page);
  sync_layout(app, page, pv);
  if (page.list.list_ready) halo_list_reset(page.list.list);
  prefetch_visible_covers(app, page, pv);
  ui2_app_dirty(app);
}

}  // namespace

// ---------------------------------------------------------------------------
// Group entry points
// ---------------------------------------------------------------------------
// Row menu draws the page darkened behind its sheet; the app dims the bar too.
extern "C" int ui2_group_library_bar_dimmed(const Ui2App &app, const Ui2Page &page) {
  (void)app;
  const int screen = page.screen;
  if (!((screen >= UI2_SCR_MUSIC_MENU && screen <= UI2_SCR_SEARCH_RESULTS) ||
        screen == UI2_SCR_ALBUM_PAGE))
    return 0;
  const LibPriv &pv = *reinterpret_cast<const LibPriv *>(page.priv);
  return pv.menu_open != 0 ? 1 : 0;
}

const Ui2ScreenOps *ui2_group_library_ops(int screen) {
  if (screen >= UI2_SCR_MUSIC_MENU && screen <= UI2_SCR_SEARCH_RESULTS) return &kLibOps;
  if (screen == UI2_SCR_ALBUM_PAGE) return &kLibOps;
  return nullptr;
}

static void library_pending_mark(Ui2App &app) {
  Ui2Page *top = ui2_nav_top();
  for (int i = 0; i <= app.depth; i++) {
    Ui2Page &p = app.pages[i];
    if (!p.priv_used || !ui2_group_library_ops(p.screen)) continue;
    LibPriv &pv = *reinterpret_cast<LibPriv *>(p.priv);
    if (!pv.ret_pending || pv.ret_active || pv.ret_shown) continue;
    if (top == &p) continue;
    if (!app.push_wait && app.trans_mode == UI2_TRANS_NONE) {
      // Child is resting on top: the push really happened.
      pv.ret_shown = 1;
      continue;
    }
    if (app.trans_mode == UI2_TRANS_PUSH) {
      // The push slide started on the tick the parent recorded the push.
      pv.ret_shown = 1;
      continue;
    }
    if (app.push_wait && top) {
      // The push wait resolves this tick (rows ready or 80 ms deadline) unless
      // a pop cancels it first; only then was the child really shown.
      const bool child_pending = top->group == UI2_GROUP_LIBRARY && top->list.open &&
                                 top->list.handle && !top->list.answered;
      const uint32_t elapsed = (uint32_t)(halo_ms() - app.push_wait_t0_ms);
      if (!child_pending || elapsed >= 80u) pv.ret_shown = 1;
    }
  }
}

void ui2_group_library_tick(Ui2App &app, float dt) {
  (void)dt;
  library_pending_mark(app);
}

// Hidden test hook (read-only): returns the fading row v of the top library
// page, or -1 when no return-row fade is active; *fade gets 1..0. Added for
// host harness/hosttest timing checks without exposing LibPriv in a header.
// Hidden read-only hook: number of times the 64 -> 120 header fallback buffer
// was built (used by hosttest to check it is built once while the header
// stands and only rebuilt on a new art or a 1 px sheet phase change).
extern "C" uint32_t ui2_group_library_test_cover120_builds(void) {
  return g_cover120_fb_builds;
}

extern "C" int ui2_group_library_test_selected_fade(float *fade) {
  if (fade) *fade = 0.0f;
  Ui2Page *top = ui2_nav_top();
  if (!top || !top->priv_used || !ui2_group_library_ops(top->screen)) return -1;
  const LibPriv &pv = *reinterpret_cast<const LibPriv *>(top->priv);
  if (!pv.ret_active) return -1;
  if (fade) *fade = pv.ret_fade;
  return pv.ret_row;
}

int ui2_group_library_test_state(Ui2App &app, const char *name) {
  if (!name) return -1;

  // Simple catalogue screens.
  if (strcmp(name, "music_menu_playing") == 0 || strcmp(name, "menu_playing") == 0) {
    // Start a song first so the Now Playing row and playing mark are shown.
    hui_query sq;
    memset(&sq, 0, sizeof(sq));
    sq.kind = HUI_LIB_SONGS;
    sq.sort = HUI_SORT_NAME;
    uint32_t h = hui_list_open(&sq);
    if (h) {
      hui_row tmp;
      settle_list_handle(h, &tmp, nullptr);
      if (hui_list_count(h) > 0) hui_play_list(h, 0, 0);
      hui_list_close(h);
    }
    ui2_refresh_playback(app);
    hui_query q;
    memset(&q, 0, sizeof(q));
    q.kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    int rc = open_lib_state(UI2_SCR_MUSIC_MENU, q, "Music");
    if (rc == 0 && ui2_nav_top()) force_sync_top(app, *ui2_nav_top());
    return rc;
  }
  if (strcmp(name, "music_menu") == 0 || strcmp(name, "music") == 0) {
    hui_query q;
    memset(&q, 0, sizeof(q));
    q.kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    int rc = open_lib_state(UI2_SCR_MUSIC_MENU, q, "Music");
    if (rc == 0 && ui2_nav_top()) force_sync_top(app, *ui2_nav_top());
    return rc;
  }
  if (strcmp(name, "artists") == 0 || strcmp(name, "artists_index") == 0) {
    hui_query q = default_query(UI2_SCR_ARTISTS);
    int rc = open_lib_state(UI2_SCR_ARTISTS, q, "Artists");
    if (rc == 0 && strcmp(name, "artists_index") == 0 && ui2_nav_top()) {
      LibPriv &pv = *ui2_priv<LibPriv>(*ui2_nav_top());
      pv.force_strip = 1;
      pv.force_rail = 1;
      ui2_nav_top()->rail_char = 'C';
    }
    return rc;
  }
  if (strcmp(name, "albums") == 0 || strcmp(name, "album_covers") == 0 ||
      strcmp(name, "albums_index") == 0) {
    hui_query q = default_query(UI2_SCR_ALBUMS);
    int rc = open_lib_state(UI2_SCR_ALBUMS, q, "Albums");
    if (rc == 0 && strcmp(name, "albums_index") == 0 && ui2_nav_top()) {
      LibPriv &pv = *ui2_priv<LibPriv>(*ui2_nav_top());
      pv.force_strip = 1;
      pv.force_rail = 1;
      ui2_nav_top()->rail_char = 'A';
    }
    return rc;
  }
  if (strcmp(name, "album_artists") == 0) {
    hui_query q = default_query(UI2_SCR_ALBUM_ARTISTS);
    return open_lib_state(UI2_SCR_ALBUM_ARTISTS, q, "Album Artists");
  }
  if (strcmp(name, "songs") == 0 || strcmp(name, "large_library") == 0 ||
      strcmp(name, "large_songs") == 0 || strcmp(name, "empty_library") == 0) {
    hui_query q = default_query(UI2_SCR_SONGS);
    int rc = open_lib_state(UI2_SCR_SONGS, q, "Songs");
    if (rc == 0 && (strcmp(name, "large_library") == 0 || strcmp(name, "large_songs") == 0)) {
      if (ui2_nav_top()) {
        LibPriv &pv = *ui2_priv<LibPriv>(*ui2_nav_top());
        pv.force_strip = 1;
      }
    }
    return rc;
  }
  if (strcmp(name, "library_loading") == 0 || strcmp(name, "loading_library") == 0 ||
      strcmp(name, "loading_songs") == 0 || strcmp(name, "library_loading_rows") == 0 ||
      strcmp(name, "loading_library_rows") == 0) {
    // Named loading state shows the >300 ms Loading... text; *_rows is the
    // first 300 ms (empty white rows, no words).
    const bool rows = strstr(name, "_rows") != nullptr;
    hui_query q = default_query(UI2_SCR_SONGS);
    int rc = open_lib_state(UI2_SCR_SONGS, q, "Songs");
    if (rc == 0 && ui2_nav_top()) {
      Ui2Page &p = *ui2_nav_top();
      LibPriv &pv = *ui2_priv<LibPriv>(p);
      pv.test_loading = rows ? 1 : 2;
      force_sync_top(app, p);
    }
    return rc;
  }
  if (strcmp(name, "songs_index") == 0 || strcmp(name, "songs_index_drag") == 0) {
    hui_query q = default_query(UI2_SCR_SONGS);
    int rc = open_lib_state(UI2_SCR_SONGS, q, "Songs");
    if (rc == 0 && ui2_nav_top()) {
      Ui2Page &p = *ui2_nav_top();
      LibPriv &pv = *ui2_priv<LibPriv>(p);
      force_sync_top(app, p);
      pv.force_rail = 1;
      pv.force_strip = 1;
      p.rail_char = 'H';
      p.rail_row = 7;
      ui2_app_dirty(app);
    }
    return rc;
  }
  if (strcmp(name, "empty_library_songs") == 0 || strcmp(name, "library_empty") == 0 ||
      strcmp(name, "empty_songs") == 0) {
    hui_query q = default_query(UI2_SCR_SONGS);
    return open_lib_state(UI2_SCR_SONGS, q, "Songs");
  }
  if (strcmp(name, "empty_artists") == 0) {
    hui_query q = default_query(UI2_SCR_ARTISTS);
    return open_lib_state(UI2_SCR_ARTISTS, q, "Artists");
  }
  if (strcmp(name, "empty_albums") == 0) {
    hui_query q = default_query(UI2_SCR_ALBUMS);
    return open_lib_state(UI2_SCR_ALBUMS, q, "Albums");
  }
  if (strcmp(name, "empty_genres") == 0) {
    hui_query q = default_query(UI2_SCR_GENRES);
    return open_lib_state(UI2_SCR_GENRES, q, "Genres");
  }
  if (strcmp(name, "empty_folders") == 0) {
    hui_query q = default_query(UI2_SCR_FOLDERS);
    return open_lib_state(UI2_SCR_FOLDERS, q, "Folders");
  }
  if (strcmp(name, "empty_playlists") == 0) {
    hui_query q = default_query(UI2_SCR_PLAYLISTS);
    return open_lib_state(UI2_SCR_PLAYLISTS, q, "Playlists");
  }
  if (strcmp(name, "empty_favourites") == 0) {
    hui_query q = default_query(UI2_SCR_FAVOURITES);
    return open_lib_state(UI2_SCR_FAVOURITES, q, "Favourites");
  }
  if (strcmp(name, "empty_recent") == 0) {
    hui_query q = default_query(UI2_SCR_RECENT);
    return open_lib_state(UI2_SCR_RECENT, q, "Recently Played");
  }
  if (strcmp(name, "empty_search_results") == 0) {
    hui_query q;
    memset(&q, 0, sizeof(q));
    q.kind = HUI_LIB_SONGS;
    q.parent_kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    copy_str(q.search, sizeof(q.search), "zzzzzz");
    return open_lib_state(UI2_SCR_SEARCH_RESULTS, q, "Search Results");
  }
  if (strcmp(name, "playlists_toolbar") == 0 || strcmp(name, "playlists_edit") == 0) {
    hui_query q = default_query(UI2_SCR_PLAYLISTS);
    int rc = open_lib_state(UI2_SCR_PLAYLISTS, q, "Playlists");
    if (rc == 0 && ui2_nav_top()) {
      Ui2Page &p = *ui2_nav_top();
      LibPriv &pv = *ui2_priv<LibPriv>(p);
      pv.toolbar = 1;
      pv.pl_edit = strcmp(name, "playlists_edit") == 0 ? 1 : 0;
      force_sync_top(app, p);
    }
    return rc;
  }
  if (strcmp(name, "genres") == 0) {
    hui_query q = default_query(UI2_SCR_GENRES);
    return open_lib_state(UI2_SCR_GENRES, q, "Genres");
  }
  if (strcmp(name, "folders") == 0) {
    hui_query q = default_query(UI2_SCR_FOLDERS);
    return open_lib_state(UI2_SCR_FOLDERS, q, "Folders");
  }
  if (strcmp(name, "folder") == 0) {
    hui_query q = default_query(UI2_SCR_FOLDER);
    q.kind = HUI_LIB_FOLDERS;
    q.parent_kind = HUI_LIB_FOLDERS;
    hui_row root;
    uint32_t rid = first_row_lookup(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, 0, &root);
    q.parent = rid;
    return open_lib_state(UI2_SCR_FOLDER, q, root.title[0] ? root.title : "Music");
  }
  if (strcmp(name, "folder_songs") == 0) {
    hui_row root, sub;
    uint32_t rid = first_row_lookup(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, 0, &root);
    uint32_t sid = first_row_lookup(HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, rid, &sub);
    hui_query q;
    memset(&q, 0, sizeof(q));
    q.kind = HUI_LIB_FOLDERS;
    q.parent_kind = HUI_LIB_FOLDERS;
    q.parent = sid ? sid : rid;
    q.sort = HUI_SORT_NAME;
    const char *t = sub.title[0] ? sub.title : "Open Skies";
    return open_lib_state(UI2_SCR_FOLDER_SONGS, q, t);
  }
  if (strcmp(name, "playlists") == 0) {
    hui_query q = default_query(UI2_SCR_PLAYLISTS);
    int rc = open_lib_state(UI2_SCR_PLAYLISTS, q, "Playlists");
    return rc;
  }
  if (strcmp(name, "playlist_songs") == 0 || strcmp(name, "playlist_edit") == 0 ||
      strcmp(name, "playlist_edit_delete") == 0 || strcmp(name, "playlist_toolbar") == 0 ||
      strcmp(name, "playlist_add") == 0) {
    hui_row pr;
    uint32_t pid = first_row_lookup(HUI_LIB_PLAYLISTS, HUI_LIB_SONGS, 0, &pr);
    hui_query q;
    memset(&q, 0, sizeof(q));
    q.kind = HUI_LIB_SONGS;
    q.parent_kind = HUI_LIB_PLAYLISTS;
    q.parent = pid;
    q.sort = HUI_SORT_NAME;
    int mode = (strcmp(name, "playlist_songs") == 0) ? 0 : 1;
    int rc = open_lib_state(UI2_SCR_PLAYLIST_SONGS, q, pr.title[0] ? pr.title : "Late Night");
    (void)mode;
    if (rc != 0 || !ui2_nav_top()) return rc;
    Ui2Page &p = *ui2_nav_top();
    LibPriv &pv = *ui2_priv<LibPriv>(p);
    if (strcmp(name, "playlist_edit") == 0 || strcmp(name, "playlist_edit_delete") == 0) {
      // Edit mode with the second row's Delete button showing (UI2-SPEC playlist_edit).
      pv.edit_mode = 1;
      pv.toolbar = 1;
      pv.delete_row = 1;
      force_sync_top(app, p);
    } else if (strcmp(name, "playlist_toolbar") == 0) {
      pv.toolbar = 1;
      pv.edit_mode = 0;
      force_sync_top(app, p);
    } else if (strcmp(name, "playlist_add") == 0) {
      pv.toolbar = 1;
      pv.edit_mode = 1;
      pv.pick_mode = 1;
      hui_query aq;
      memset(&aq, 0, sizeof(aq));
      aq.kind = HUI_LIB_SONGS;
      aq.parent_kind = HUI_LIB_SONGS;
      aq.sort = HUI_SORT_NAME;
      p.list.top_y = 84;
      ui2_list_open(app, p.list, aq);
      mark_list_opened(pv);
      ui2_list_ensure_ready(app, p.list);
      force_sync_top(app, p);
    }
    return rc;
  }
  if (strcmp(name, "favourites") == 0 || strcmp(name, "favorites") == 0) {
    hui_query q = default_query(UI2_SCR_FAVOURITES);
    return open_lib_state(UI2_SCR_FAVOURITES, q, "Favourites");
  }
  if (strcmp(name, "recent") == 0 || strcmp(name, "recently") == 0 ||
      strcmp(name, "recently_played") == 0 || strcmp(name, "recent_played") == 0) {
    hui_query q = default_query(UI2_SCR_RECENT);
    return open_lib_state(UI2_SCR_RECENT, q, "Recently Played");
  }
  if (strcmp(name, "recent_added") == 0 || strcmp(name, "recently_added") == 0) {
    hui_query q;
    memset(&q, 0, sizeof(q));
    q.kind = HUI_LIB_RECENT_ADDED;
    q.parent_kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    return open_lib_state(UI2_SCR_RECENT, q, "Recently Added");
  }
  if (strcmp(name, "album_page") == 0 || strcmp(name, "album") == 0) {
    hui_row ar;
    uint32_t aid = first_row_lookup(HUI_LIB_ALBUMS, HUI_LIB_SONGS, 0, &ar);
    Ui2Launch l;
    l.id = aid;
    l.art = ar.art;
    l.kind = HUI_LIB_SONGS;
    l.parent_kind = HUI_LIB_ALBUMS;
    l.parent = aid;
    memset(&l.query, 0, sizeof(l.query));
    l.query.kind = HUI_LIB_SONGS;
    l.query.parent_kind = HUI_LIB_ALBUMS;
    l.query.parent = aid;
    l.query.sort = HUI_SORT_NAME;
    l.has_query = true;
    copy_str(l.title, sizeof(l.title), "Album");
    if (ar.title[0]) copy_str(l.subtitle, sizeof(l.subtitle), ar.title);
    if (ar.subtitle[0]) copy_str(l.search, sizeof(l.search), ar.subtitle);
    return ui2_nav_push(UI2_SCR_ALBUM_PAGE, &l, false);
  }
  if (strcmp(name, "search") == 0 || strcmp(name, "search_keyboard") == 0 ||
      strcmp(name, "keyboard") == 0 || strcmp(name, "search_typed") == 0) {
    hui_query q = default_query(UI2_SCR_SEARCH);
    const bool typed = strcmp(name, "search_typed") == 0;
    if (typed) copy_str(q.search, sizeof(q.search), "har");
    int rc = open_lib_state(UI2_SCR_SEARCH, q, "Search");
    if (rc == 0 && ui2_nav_top()) {
      Ui2Page &p = *ui2_nav_top();
      LibPriv &pv = *ui2_priv<LibPriv>(p);
      if (typed) {
        // enter already opened the keyboard with the launch search; ensure text.
        copy_str(pv.search_text, sizeof(pv.search_text), "har");
        copy_str(pv.kb_last, sizeof(pv.kb_last), "har");
        ui2_keyboard_open(app, "Search", "har", 40, search_done_cb);
        pv.kb_was_open = 1;
      }
      sync_layout(app, p, pv);
    }
    return rc;
  }
  if (strcmp(name, "search_results") == 0) {
    hui_query q;
    memset(&q, 0, sizeof(q));
    q.kind = HUI_LIB_SONGS;
    q.parent_kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    copy_str(q.search, sizeof(q.search), "rain");
    return open_lib_state(UI2_SCR_SEARCH_RESULTS, q, "Search Results");
  }
  if (strcmp(name, "search_no_results") == 0 || strcmp(name, "search_results_empty") == 0) {
    hui_query q;
    memset(&q, 0, sizeof(q));
    q.kind = HUI_LIB_SONGS;
    q.parent_kind = HUI_LIB_SONGS;
    q.sort = HUI_SORT_NAME;
    copy_str(q.search, sizeof(q.search), "zzzzzz");
    return open_lib_state(UI2_SCR_SEARCH_RESULTS, q, "Search Results");
  }
  if (strcmp(name, "large_albums") == 0) {
    hui_query q = default_query(UI2_SCR_ALBUMS);
    int rc = open_lib_state(UI2_SCR_ALBUMS, q, "Albums");
    if (rc == 0 && ui2_nav_top()) {
      LibPriv &pv = *ui2_priv<LibPriv>(*ui2_nav_top());
      pv.force_strip = 1;
    }
    return rc;
  }
  if (strcmp(name, "scanning") == 0 || strcmp(name, "scanning_library") == 0 ||
      strcmp(name, "scanning_empty") == 0) {
    hui_query q = default_query(UI2_SCR_SONGS);
    int rc = open_lib_state(UI2_SCR_SONGS, q, "Songs");
    hui_scan(1);
    hui_get_scan_status(&app.scan);
    return rc;
  }
  if (strcmp(name, "row_menu") == 0 || strcmp(name, "row_menu_open") == 0 ||
      strcmp(name, "row_menu_song") == 0 || strcmp(name, "row_menu_add_to_playlist") == 0) {
    hui_query q = default_query(UI2_SCR_SONGS);
    int rc = open_lib_state(UI2_SCR_SONGS, q, "Songs");
    if (rc != 0 || !ui2_nav_top()) return rc;
    Ui2Page &p = *ui2_nav_top();
    LibPriv &pv = *ui2_priv<LibPriv>(p);
    force_sync_top(app, p);
    hui_row hr;
    memset(&hr, 0, sizeof(hr));
    int di = 0;
    if (!ui2_list_row(p.list, 0, &hr)) return rc;
    // UI2-SPEC mock title is "All the Small Hours"; use the first song otherwise.
    for (int i = 0; i < 32; i++) {
      hui_row cand;
      if (ui2_list_row(p.list, i, &cand) && strcmp(cand.title, "All the Small Hours") == 0) {
        hr = cand;
        di = i;
        break;
      }
    }
    open_row_menu(app, p, pv, di + 1, hr, di, false);
    pv.menu_hold_release = 0;
    if (strcmp(name, "row_menu_add_to_playlist") == 0) {
      menu_pl_open(pv);
      pv.menu_open = 2;
      pv.menu_sel = -1;
      copy_str(pv.menu_title, sizeof(pv.menu_title), "Add to Playlist");
    }
    ui2_app_dirty(app);
    return rc;
  }
  if (strcmp(name, "playlists_menu") == 0 || strcmp(name, "playlist_menu") == 0 ||
      strcmp(name, "playlist_rename_menu") == 0) {
    hui_query q = default_query(UI2_SCR_PLAYLISTS);
    int rc = open_lib_state(UI2_SCR_PLAYLISTS, q, "Playlists");
    if (rc != 0 || !ui2_nav_top()) return rc;
    Ui2Page &p = *ui2_nav_top();
    LibPriv &pv = *ui2_priv<LibPriv>(p);
    force_sync_top(app, p);
    hui_row hr;
    memset(&hr, 0, sizeof(hr));
    if (ui2_list_row(p.list, 0, &hr)) {
      open_row_menu(app, p, pv, 0, hr, 0, false);
      pv.menu_hold_release = 0;
    }
    ui2_app_dirty(app);
    return rc;
  }
  if (strcmp(name, "playlist_rename") == 0) {
    hui_row pr;
    uint32_t pid = first_row_lookup(HUI_LIB_PLAYLISTS, HUI_LIB_SONGS, 0, &pr);
    hui_query q = default_query(UI2_SCR_PLAYLISTS);
    int rc = open_lib_state(UI2_SCR_PLAYLISTS, q, "Playlists");
    if (rc != 0) return rc;
    g_rename_playlist_id = pid;
    ui2_keyboard_open(app, "Rename Playlist", pr.title[0] ? pr.title : "Playlist", 40, rename_done_cb);
    return rc;
  }
  if (strcmp(name, "playlist_export") == 0) {
    uint32_t pid = first_row_lookup(HUI_LIB_PLAYLISTS, HUI_LIB_SONGS, 0);
    hui_query q = default_query(UI2_SCR_PLAYLISTS);
    int rc = open_lib_state(UI2_SCR_PLAYLISTS, q, "Playlists");
    if (pid) hui_playlist_export(pid);
    return rc;
  }
  if (strcmp(name, "album_page_scrolled") == 0) {
    int rc = ui2_group_library_test_state(app, "album_page");
    if (rc == 0 && ui2_nav_top()) {
      Ui2Page &p = *ui2_nav_top();
      if (p.list.list_ready) {
        p.list.list.scroll = -30.0f;
        p.list.list.last = p.list.list.scroll;
      }
      ui2_app_dirty(app);
    }
    return rc;
  }
  if (strcmp(name, "row_menu_album") == 0 || strcmp(name, "row_menu_artist") == 0 ||
      strcmp(name, "row_menu_playlist") == 0 || strcmp(name, "row_menu_genre") == 0 ||
      strcmp(name, "row_menu_folder") == 0) {
    int screen = UI2_SCR_ALBUMS;
    const char *title = "Albums";
    if (strcmp(name, "row_menu_artist") == 0) { screen = UI2_SCR_ARTISTS; title = "Artists"; }
    else if (strcmp(name, "row_menu_playlist") == 0) { screen = UI2_SCR_PLAYLISTS; title = "Playlists"; }
    else if (strcmp(name, "row_menu_genre") == 0) { screen = UI2_SCR_GENRES; title = "Genres"; }
    else if (strcmp(name, "row_menu_folder") == 0) { screen = UI2_SCR_FOLDERS; title = "Folders"; }
    hui_query q = default_query(screen);
    int rc = open_lib_state(screen, q, title);
    if (rc != 0 || !ui2_nav_top()) return rc;
    Ui2Page &p = *ui2_nav_top();
    LibPriv &pv = *ui2_priv<LibPriv>(p);
    force_sync_top(app, p);
    hui_row hr;
    memset(&hr, 0, sizeof(hr));
    if (!ui2_list_row(p.list, 0, &hr)) return rc;
    open_row_menu(app, p, pv, extra_rows(screen), hr, 0, false);
    pv.menu_hold_release = 0;
    ui2_app_dirty(app);
    return rc;
  }
  return -1;
}
