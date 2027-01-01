// halo_music_ui.cpp — iPod nano 7 style music player UI on fake data for HiBy R3 Pro (360x480).
// Uses HaloItem (damage-tracked), HaloList (single tall item physics + manual flat rows, any
// length), HaloRoll-free text and halo_nav (shared-axis rect stack, left-edge back swipe).
// Layout/type/colour follow docs/design/UI-DESIGN-PRINCIPLES.md:
//   Inter 28/23/18 (equal-width digits), black bg, #F0F0F0/#A0A0A0/#48A4F8, 64 px flat rows,
//   transport 72/80 px hit boxes, 52 px minimum target, 16 px side margins.
// Fake static library and fake playback clock only (no audio backend, no I/O). No LVGL,
// no Rockbox/GPL code, no test buttons, no pedometer/ebook.
#include "halo_music_ui.h"

#include <Halo.h>
#include "halo_assets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Palette (exact panel levels, docs/design/UI-DESIGN-PRINCIPLES.md section 5)
// ---------------------------------------------------------------------------
static const uint32_t COL_BG = 0x000000;
static const uint32_t COL_SURF = 0x181818;
static const uint32_t COL_PRESS = 0x303030;
static const uint32_t COL_TEXT = 0xF0F0F0;
static const uint32_t COL_TEXT2 = 0xA0A0A0;
static const uint32_t COL_ACCENT = 0x48A4F8;
static const uint32_t COL_DIM = 0x787878;

// Grid metrics
static const float STATUS_H = 32.0f;
static const float HEADER_H = 56.0f;
static const float CONTENT_Y = 88.0f;
static const float ROW_H = 64.0f;
static const float MARGIN = 16.0f;
static const float CONTENT_W = 328.0f;
static const float RAIL_X = 324.0f;  // right 36 px drag strip when a list has >= 50 rows

// Home grid: 2 x 3 round 96 px icons, 18 px labels (UI-DESIGN-PRINCIPLES section 8)
static const float GRID_TOP = 80.0f;
static const float GRID_ROW_H = 132.0f;
static const float GRID_COL_X[2] = {98.0f, 262.0f};
static const float GRID_ICON_R = 48.0f;
static const float GRID_LABEL_DY = 60.0f;

// ---------------------------------------------------------------------------
// Fake library data
// ---------------------------------------------------------------------------
struct Track {
  const char *title;
  const char *artist;
  const char *album;
  uint16_t seconds;
};

static const Track kTracks[] = {
    {"Aerial Lines", "Nova Field", "Open Skies", 214},
    {"Afterglow", "Mira Lakes", "Paper Lanterns", 198},
    {"Amber Hour", "Juniper Vale", "Slow Motion", 242},
    {"Blue Compass", "Nova Field", "Open Skies", 187},
    {"Borrowed Light", "Kite Harbour", "Tidal Hours", 223},
    {"Cedar & Smoke", "Mira Lakes", "Paper Lanterns", 176},
    {"Cloud Atlas", "The Quiet Engine", "Static Bloom", 265},
    {"Copper Wires", "Juniper Vale", "Slow Motion", 201},
    {"Distant Radio", "Kite Harbour", "Tidal Hours", 233},
    {"Driftwood", "Nova Field", "Open Skies", 194},
    {"Echo Garden", "Mira Lakes", "Paper Lanterns", 208},
    {"Evening Train", "The Quiet Engine", "Static Bloom", 251},
    {"Faded Maps", "Rowan and the Sea", "Northbound", 219},
    {"Fireflies", "Kite Harbour", "Tidal Hours", 182},
    {"First Snow", "Juniper Vale", "Slow Motion", 247},
    {"Floating Points", "The Quiet Engine", "Static Bloom", 229},
    {"Glass Harbour", "Rowan and the Sea", "Northbound", 236},
    {"Golden Static", "Mira Lakes", "Paper Lanterns", 205},
    {"Half Remembered", "Nova Field", "Open Skies", 258},
    {"Harbour Lights", "Kite Harbour", "Tidal Hours", 212},
    {"Hollow Moon", "The Quiet Engine", "Static Bloom", 240},
    {"Ink and Paper", "Juniper Vale", "Slow Motion", 191},
    {"Island Time", "Rowan and the Sea", "Northbound", 224},
    {"Juniper Rain", "Mira Lakes", "Paper Lanterns", 216},
    {"Late Ferry", "Nova Field", "Open Skies", 203},
    {"Long Way Home", "Kite Harbour", "Tidal Hours", 272},
    {"Low Tide", "Rowan and the Sea", "Northbound", 185},
    {"Maps of Tomorrow", "The Quiet Engine", "Static Bloom", 238},
    {"Midnight Postcard", "Juniper Vale", "Slow Motion", 210},
    {"Milk and Honey", "Mira Lakes", "Paper Lanterns", 197},
    {"Neon Orchard", "Nova Field", "Open Skies", 221},
    {"Night Bus", "Kite Harbour", "Tidal Hours", 174},
    {"Northbound", "Rowan and the Sea", "Northbound", 249},
    {"Old Cassette", "The Quiet Engine", "Static Bloom", 206},
    {"Open Skies", "Nova Field", "Open Skies", 213},
    {"Paper Planes", "Mira Lakes", "Paper Lanterns", 189},
    {"Parallel Lines", "Juniper Vale", "Slow Motion", 230},
    {"Polaroid Summer", "Kite Harbour", "Tidal Hours", 226},
    {"Quiet Avenue", "The Quiet Engine", "Static Bloom", 217},
    {"Rain on Glass", "Rowan and the Sea", "Northbound", 244},
    {"Red Balloon", "Nova Field", "Open Skies", 192},
    {"Rooftop Dreams", "Mira Lakes", "Paper Lanterns", 231},
    {"Satellite Hearts", "Juniper Vale", "Slow Motion", 209},
    {"Sea of Clouds", "Kite Harbour", "Tidal Hours", 255},
    {"Slow Motion", "Juniper Vale", "Slow Motion", 200},
    {"Small Hours", "The Quiet Engine", "Static Bloom", 215},
    {"Starlight Avenue", "Rowan and the Sea", "Northbound", 234},
    {"Static Bloom", "The Quiet Engine", "Static Bloom", 228},
    {"Summer Skin", "Mira Lakes", "Paper Lanterns", 193},
    {"The Longest Drive Home Through the Rain at Midnight", "Kite Harbour", "Tidal Hours", 286},
    {"Tidal Hours", "Kite Harbour", "Tidal Hours", 222},
    {"Velvet Morning", "Nova Field", "Open Skies", 207},
    {"Waves of Us", "Juniper Vale", "Slow Motion", 241},
    {"Winter Garden", "Mira Lakes", "Paper Lanterns", 218},
    {"You and the Rain", "Rowan and the Sea", "Northbound", 239},
    {"Zebra Skies", "Nova Field", "Open Skies", 188},
};
static const int kNTracks = (int)(sizeof(kTracks) / sizeof(kTracks[0]));

struct Playlist {
  const char *name;
  const char *desc;
  int count;
  int tracks[8];
};

static const Playlist kPlaylists[] = {
    {"Late Night", "Quiet songs for after hours", 5, {19, 47, 1, 32, 20}},
    {"Road Trip", "Long drives, open windows", 6, {3, 25, 34, 46, 14, 49}},
    {"Focus", "Steady beats, no words", 5, {12, 35, 45, 43, 9}},
    {"Sunday Morning", "Slow start to the day", 6, {10, 23, 36, 48, 50, 53}},
};
static const int kPlaylistsCount = (int)(sizeof(kPlaylists) / sizeof(kPlaylists[0]));

struct ArtistInfo {
  const char *name;
  int count;
};
struct AlbumInfo {
  const char *name;
  const char *artist;
  int count;
};

static ArtistInfo g_artists[16];
static int g_nArtists = 0;
static AlbumInfo g_albums[16];
static int g_nAlbums = 0;

static void build_library(void) {
  g_nArtists = 0;
  g_nAlbums = 0;
  for (int i = 0; i < kNTracks; i++) {
    const Track &t = kTracks[i];
    int ai = -1;
    for (int a = 0; a < g_nArtists; a++)
      if (strcmp(g_artists[a].name, t.artist) == 0) {
        ai = a;
        break;
      }
    if (ai < 0 && g_nArtists < (int)(sizeof(g_artists) / sizeof(g_artists[0]))) {
      ai = g_nArtists++;
      g_artists[ai] = {t.artist, 0};
    }
    if (ai >= 0) g_artists[ai].count++;

    int bi = -1;
    for (int b = 0; b < g_nAlbums; b++)
      if (strcmp(g_albums[b].name, t.album) == 0) {
        bi = b;
        break;
      }
    if (bi < 0 && g_nAlbums < (int)(sizeof(g_albums) / sizeof(g_albums[0]))) {
      bi = g_nAlbums++;
      g_albums[bi] = {t.album, t.artist, 0};
    }
    if (bi >= 0) g_albums[bi].count++;
  }
}

// ---------------------------------------------------------------------------
// App state (fake playback, settings)
// ---------------------------------------------------------------------------
enum ViewId {
  V_MUSIC_MENU = 1,
  V_ARTISTS,
  V_ALBUMS,
  V_SONGS,
  V_PLAYLISTS,
  V_ARTIST_SONGS,
  V_ALBUM_SONGS,
  V_PLAYLIST_SONGS,
  V_SETTINGS,
};

enum { SET_BRIGHT = 0, SET_VOLUME, SET_SHUFFLE, SET_REPEAT, SET_AUTOOFF, SET_ABOUT, SET_COUNT };
static const char *const kSettingLabels[SET_COUNT] = {"Brightness", "Volume", "Shuffle",
                                                       "Repeat", "Auto Off", "About"};
static const char *const kRepeatNames[3] = {"Off", "All", "One"};
static const char *const kAutoOffNames[4] = {"15 s", "30 s", "45 s", "Off"};

enum SlotKind { SK_EMPTY = 0, SK_HOME = 1, SK_LIST = 2, SK_NOW = 3 };

static int g_cur_track = -1;
static bool g_playing = false;
static float g_pos = 0.0f;  // fake playback position (seconds)
static bool g_shuffle = false;
static int g_repeat = 0;  // 0 off, 1 all, 2 one
static int g_autooff = 2;  // 45 s
static int g_brightness = 70;  // percent 0..100
static int g_volume = 60;      // 0..100

static bool g_strip_open = false;
static uint32_t g_strip_until = 0;  // halo_ms deadline
static float g_np_time = 0.0f;      // marquee clock since track start / seek
static unsigned g_shuffle_seed = 1;

static bool g_bat_ok = false;
static bool g_bat_charging = false;
static int g_bat_pct = -1;
static uint32_t g_bat_last_ms = 0;

static float clampf(float v, float lo, float hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

static void fmt_time(char *out, int sec, bool remaining) {
  if (sec < 0) sec = 0;
  int m = sec / 60, s = sec % 60;
  if (remaining)
    snprintf(out, 16, "-%d:%02d", m, s);
  else
    snprintf(out, 16, "%d:%02d", m, s);
}

static int char_section(char c) {
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  if (c >= 'A' && c <= 'Z') return c - 'A';
  return 26;
}

// ---------------------------------------------------------------------------
// Navigation slot state
// ---------------------------------------------------------------------------
#define SLOT_MAX_ITEMS 160
#define MAX_ROWS 8

struct Slot {
  int kind;
  int pend_kind, pend_view, pend_filter;

  // list state
  int view, filter;
  HaloList list;
  bool list_ready;
  bool rail_active;
  char rail_char;
  int pressed_row;  // actual row index armed, or queue row; -1 none
  bool arm_back;
  bool arm_status;
  bool slider_drag;
  int slider_row;

  // now playing state
  bool np_scrub;
  float np_scrub_sec;
  float np_scrub_base;
  float np_scrub_x0;
  bool np_scrub_fine;
  int arm_btn;  // 1 prev, 2 play, 3 next, 4 art, 5 shuffle, 6 repeat, 7 queue
  bool queue_open;

  // item pool (stateful trackers stay in place; only public fields re-authored)
  HaloItem items[SLOT_MAX_ITEMS];
  int used;

  // per-slot string scratch (borrowed by HaloItems until next layout)
  char row_sub[MAX_ROWS][64];
  char row_val[MAX_ROWS][8];
  char rail_buf[2];
  char bat_buf[8];
  char time_l[16];
  char time_r[16];
  char time_target[16];
};

static Slot g_slots[5];

// ---------------------------------------------------------------------------
// Item authoring helpers. Every public field is re-authored each frame;
// tracker fields (b/hash/shown/drawn) are left to halo_item_commit.
// ---------------------------------------------------------------------------
static void base_item(HaloItem &it) {
  it.kind = HI_RRECT;
  it.x = it.y = 0.0f;
  it.scale = 1.0f;
  it.alpha = 1.0f;
  it.color = COL_TEXT;
  it.color2 = 0;
  it.font = nullptr;
  it.text = nullptr;
  it.align = 1;
  it.spacing = 0;
  it.fit = 0.0f;
  it.mask = nullptr;
  it.image = nullptr;
  it.pixels = nullptr;
  it.frame = 0;
  it.hide = 0;
  it.trail = 0;
  it.tile = false;
  it.w = it.h = it.r = it.v = 0.0f;
  it.a0 = it.a1 = 0.0f;
  it.on_black = true;
  it.on = nullptr;
}

static HaloItem *add_item(Slot &s) {
  if (s.used >= SLOT_MAX_ITEMS) s.used = SLOT_MAX_ITEMS - 1;  // fail safe; pool is sized with margin
  HaloItem *it = &s.items[s.used++];
  base_item(*it);
  return it;
}

static HaloItem *add_rrect(Slot &s, float x, float y, float w, float h, float r, uint32_t color, float alpha = 1.0f) {
  HaloItem *it = add_item(s);
  it->kind = HI_RRECT;
  it->x = x;
  it->y = y;
  it->w = w;
  it->h = h;
  it->r = r;
  it->color = color;
  it->alpha = alpha;
  it->on_black = true;
  return it;
}

static HaloItem *add_circle(Slot &s, float x, float y, float r, uint32_t color, float alpha = 1.0f) {
  HaloItem *it = add_item(s);
  it->kind = HI_CIRCLE;
  it->x = x;
  it->y = y;
  it->r = r;
  it->color = color;
  it->alpha = alpha;
  it->on_black = true;
  return it;
}

static HaloItem *add_text_top(Slot &s, const HaloFont &f, const char *txt, float x, float top, int align,
                              uint32_t color, float alpha, float fit, const HaloItem *bg) {
  HaloItem *it = add_item(s);
  it->kind = HI_TEXT;
  it->font = &f;
  it->text = txt;
  it->align = (int8_t)align;
  it->x = x;
  it->y = top + f.line * 0.5f;
  it->color = color;
  it->alpha = alpha;
  it->fit = fit;
  it->on_black = false;
  it->on = bg ? bg : &halo_black;
  return it;
}

static HaloItem *add_text_mid(Slot &s, const HaloFont &f, const char *txt, float x, float ymid, int align,
                              uint32_t color, float alpha, float fit, const HaloItem *bg) {
  HaloItem *it = add_item(s);
  it->kind = HI_TEXT;
  it->font = &f;
  it->text = txt;
  it->align = (int8_t)align;
  it->x = x;
  it->y = ymid;
  it->color = color;
  it->alpha = alpha;
  it->fit = fit;
  it->on_black = false;
  it->on = bg ? bg : &halo_black;
  return it;
}

static HaloItem *add_mask(Slot &s, const HaloMask &m, float x, float y, float target_w, uint32_t color,
                          float alpha = 1.0f, const HaloItem *bg = nullptr) {
  HaloItem *it = add_item(s);
  it->kind = HI_MASK;
  it->mask = &m;
  it->x = x;
  it->y = y;
  float scale = 1.0f;
  if (target_w > 0.0f && m.w > 0) scale = target_w / (float)m.w;
  it->scale = scale;
  it->color = color;
  it->alpha = alpha;
  it->on_black = false;
  it->on = bg ? bg : &halo_black;
  return it;
}

// ---------------------------------------------------------------------------
// Fake playback actions
// ---------------------------------------------------------------------------
static void reset_np_timers(void) {
  g_np_time = 0.0f;
}

static void play_track(int idx) {
  if (idx < 0 || idx >= kNTracks) return;
  g_cur_track = idx;
  g_pos = 0.0f;
  g_playing = true;
  reset_np_timers();
}

static void change_track(int dir) {
  if (g_cur_track < 0 || g_cur_track >= kNTracks) {
    play_track(0);
    return;
  }
  int idx = g_cur_track;
  if (g_shuffle) {
    g_shuffle_seed = g_shuffle_seed * 1664525u + 1013904223u;
    idx = (int)((g_shuffle_seed >> 16) % (unsigned)kNTracks);
    if (idx == g_cur_track) idx = (idx + 1) % kNTracks;
  } else {
    idx = (idx + dir + kNTracks) % kNTracks;
  }
  g_cur_track = idx;
  g_pos = 0.0f;
  reset_np_timers();
}

static void set_brightness(int v) {
  if (v < 0) v = 0;
  if (v > 100) v = 100;
  if (v == g_brightness) return;
  g_brightness = v;
  halo_brightness((uint8_t)((v * 255 + 50) / 100));
}

static void set_volume(int v) {
  if (v < 0) v = 0;
  if (v > 100) v = 100;
  if (v == g_volume) return;
  g_volume = v;
  halo_audio_volume(v);
}

// ---------------------------------------------------------------------------
// View row model
// ---------------------------------------------------------------------------
static int view_rows(int view, int filter) {
  switch (view) {
    case V_MUSIC_MENU:
      return 4;
    case V_ARTISTS:
      return g_nArtists;
    case V_ALBUMS:
      return g_nAlbums;
    case V_SONGS:
      return kNTracks;
    case V_PLAYLISTS:
      return kPlaylistsCount;
    case V_ARTIST_SONGS:
      return (filter >= 0 && filter < g_nArtists) ? g_artists[filter].count : 0;
    case V_ALBUM_SONGS:
      return (filter >= 0 && filter < g_nAlbums) ? g_albums[filter].count : 0;
    case V_PLAYLIST_SONGS:
      return (filter >= 0 && filter < kPlaylistsCount) ? kPlaylists[filter].count : 0;
    case V_SETTINGS:
      return SET_COUNT;
  }
  return 0;
}

static const char *view_title(int view, int filter) {
  switch (view) {
    case V_MUSIC_MENU:
      return "Music";
    case V_ARTISTS:
      return "Artists";
    case V_ALBUMS:
      return "Albums";
    case V_SONGS:
      return "Songs";
    case V_PLAYLISTS:
      return "Playlists";
    case V_ARTIST_SONGS:
      return (filter >= 0 && filter < g_nArtists) ? g_artists[filter].name : "Artist";
    case V_ALBUM_SONGS:
      return (filter >= 0 && filter < g_nAlbums) ? g_albums[filter].name : "Album";
    case V_PLAYLIST_SONGS:
      return (filter >= 0 && filter < kPlaylistsCount) ? kPlaylists[filter].name : "Playlist";
    case V_SETTINGS:
      return "Settings";
  }
  return "";
}

static int view_track_at_row(int view, int filter, int row) {
  if (view == V_SONGS) return (row >= 0 && row < kNTracks) ? row : -1;
  if (view == V_PLAYLIST_SONGS) {
    if (filter < 0 || filter >= kPlaylistsCount) return -1;
    const Playlist &p = kPlaylists[filter];
    return (row >= 0 && row < p.count) ? p.tracks[row] : -1;
  }
  if (view == V_ARTIST_SONGS) {
    if (filter < 0 || filter >= g_nArtists) return -1;
    const char *name = g_artists[filter].name;
    int seen = 0;
    for (int i = 0; i < kNTracks; i++)
      if (strcmp(kTracks[i].artist, name) == 0) {
        if (seen == row) return i;
        seen++;
      }
  }
  if (view == V_ALBUM_SONGS) {
    if (filter < 0 || filter >= g_nAlbums) return -1;
    const char *name = g_albums[filter].name;
    int seen = 0;
    for (int i = 0; i < kNTracks; i++)
      if (strcmp(kTracks[i].album, name) == 0) {
        if (seen == row) return i;
        seen++;
      }
  }
  return -1;
}

static const char *row_title_ptr(int view, int filter, int row) {
  switch (view) {
    case V_MUSIC_MENU: {
      static const char *const m[4] = {"Artists", "Albums", "Songs", "Playlists"};
      return (row >= 0 && row < 4) ? m[row] : "";
    }
    case V_ARTISTS:
      return (row >= 0 && row < g_nArtists) ? g_artists[row].name : "";
    case V_ALBUMS:
      return (row >= 0 && row < g_nAlbums) ? g_albums[row].name : "";
    case V_SONGS:
      return (row >= 0 && row < kNTracks) ? kTracks[row].title : "";
    case V_PLAYLISTS:
      return (row >= 0 && row < kPlaylistsCount) ? kPlaylists[row].name : "";
    case V_ARTIST_SONGS:
    case V_ALBUM_SONGS:
    case V_PLAYLIST_SONGS: {
      int t = view_track_at_row(view, filter, row);
      return (t >= 0) ? kTracks[t].title : "";
    }
    case V_SETTINGS:
      return (row >= 0 && row < SET_COUNT) ? kSettingLabels[row] : "";
  }
  return "";
}

static void row_sub_text(int view, int filter, int row, int slotrow, Slot &s, const char **out) {
  static const char *const menu_sub[4] = {"6 artists", "6 albums", "56 songs", "4 playlists"};
  char *buf = s.row_sub[slotrow];
  switch (view) {
    case V_MUSIC_MENU:
      *out = (row >= 0 && row < 4) ? menu_sub[row] : "";
      return;
    case V_ARTISTS:
      snprintf(buf, sizeof(s.row_sub[0]), "%d songs", (row >= 0 && row < g_nArtists) ? g_artists[row].count : 0);
      *out = buf;
      return;
    case V_ALBUMS:
      if (row >= 0 && row < g_nAlbums)
        snprintf(buf, sizeof(s.row_sub[0]), "%s - %d songs", g_albums[row].artist, g_albums[row].count);
      else
        buf[0] = 0;
      *out = buf;
      return;
    case V_SONGS: {
      *out = (row >= 0 && row < kNTracks) ? kTracks[row].artist : "";
      return;
    }
    case V_PLAYLISTS:
      *out = (row >= 0 && row < kPlaylistsCount) ? kPlaylists[row].desc : "";
      return;
    case V_ARTIST_SONGS:
    case V_ALBUM_SONGS:
    case V_PLAYLIST_SONGS: {
      int t = view_track_at_row(view, filter, row);
      *out = (t >= 0) ? kTracks[t].artist : "";
      return;
    }
    case V_SETTINGS:
      snprintf(buf, sizeof(s.row_sub[0]), "%d", row);
      *out = buf;
      return;
  }
  *out = "";
}

// ---------------------------------------------------------------------------
// Status bar and header
// ---------------------------------------------------------------------------
static const HaloMask *battery_mask(void) {
  if (!g_bat_ok || g_bat_pct < 0) return &ic_battery_empty_24;
  if (g_bat_pct >= 88) return &ic_battery_24;
  if (g_bat_pct >= 63) return &ic_battery_75_24;
  if (g_bat_pct >= 38) return &ic_battery_50_24;
  if (g_bat_pct >= 13) return &ic_battery_25_24;
  return &ic_battery_empty_24;
}

static void add_status_bar(Slot &s) {
  // Left: current track chip (also the way back to Now Playing from every list)
  if (g_cur_track >= 0 && g_cur_track < kNTracks) {
    add_circle(s, 18.0f, 16.0f, 4.0f, COL_ACCENT, 1.0f);
    add_text_mid(s, inter_18, kTracks[g_cur_track].title, 28.0f, 16.0f, 0, COL_TEXT2, 1.0f, 220.0f, nullptr);
  }
  // Right: battery glyph + percent
  if (g_bat_ok && g_bat_pct >= 0)
    snprintf(s.bat_buf, sizeof(s.bat_buf), "%d%%", g_bat_pct);
  else
    snprintf(s.bat_buf, sizeof(s.bat_buf), "--");
  add_text_mid(s, inter_18, s.bat_buf, 304.0f, 16.0f, 2, COL_TEXT2, 1.0f, 60.0f, nullptr);
  add_mask(s, *battery_mask(), 330.0f, 16.0f, 27.0f, g_bat_charging ? COL_ACCENT : COL_TEXT2, 1.0f, nullptr);
}

static void add_header(Slot &s, const char *title, bool back) {
  if (back) add_mask(s, ic_back, 28.0f, 60.0f, 28.0f, COL_TEXT, 1.0f, nullptr);
  float x = back ? 64.0f : MARGIN;
  float fit = 360.0f - x - MARGIN;
  add_text_mid(s, inter_23_sb, title, x, 60.0f, 0, COL_TEXT, 1.0f, fit, nullptr);
}

// ---------------------------------------------------------------------------
// Slot lifecycle / layout plumbing
// ---------------------------------------------------------------------------
static void hide_slot_items(Slot &s) {
  for (int i = 0; i < SLOT_MAX_ITEMS; i++) {
    HaloItem &it = s.items[i];
    if (it.shown) {
      it.alpha = 0.0f;
      halo_item_commit(it);
    }
  }
  s.used = 0;
}

static void layout_begin(Slot &s) {
  s.used = 0;
}

static void layout_commit(Slot &s, int prev_used, const HaloView &v) {
  for (int i = 0; i < s.used; i++) halo_view_commit(s.items[i], v);
  for (int i = s.used; i < prev_used; i++) {
    HaloItem &it = s.items[i];
    it.alpha = 0.0f;
    halo_item_commit(it);
  }
}

static void slot_draw(Slot &s) {
  for (int i = 0; i < s.used; i++) halo_item_draw(s.items[i]);
}

// ---------------------------------------------------------------------------
// Home screen
// ---------------------------------------------------------------------------
static const HaloMask *const kHomeIcons[6] = {&ic_music, &ic_mic, &ic_disc, &ic_file_audio, &ic_list, &ic_gear};
static const char *const kHomeLabels[6] = {"Music", "Artists", "Albums", "Songs", "Playlists", "Settings"};

static int home_hit(float x, float y) {
  if (y < GRID_TOP || y >= GRID_TOP + GRID_ROW_H * 3) return -1;
  if (x < 0 || x >= HALO_W) return -1;
  int row = (int)((y - GRID_TOP) / GRID_ROW_H);
  if (row < 0) row = 0;
  if (row > 2) row = 2;
  int col = x < 180.0f ? 0 : 1;
  return row * 2 + col;
}

static void home_layout(Slot &s, int idx, const HaloView &v) {
  int prev = s.used;
  layout_begin(s);
  add_status_bar(s);
  add_header(s, "Music", false);
  bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner;
  for (int i = 0; i < 6; i++) {
    int col = i & 1, row = i >> 1;
    float cx = GRID_COL_X[col];
    float cy = GRID_TOP + row * GRID_ROW_H + 56.0f;
    bool pressed = finger_active && s.pressed_row == i;
    HaloItem *bg = add_circle(s, cx, cy, GRID_ICON_R, pressed ? COL_PRESS : COL_ACCENT, 1.0f);
    add_mask(s, *kHomeIcons[i], cx, cy, 44.0f, pressed ? COL_TEXT : 0xFFFFFF, 1.0f, bg);
    add_text_mid(s, inter_18, kHomeLabels[i], cx, cy + GRID_LABEL_DY, 1, COL_TEXT, 1.0f, 140.0f, nullptr);
  }
  (void)idx;
  layout_commit(s, prev, v);
}

static void open_child(int idx, int kind, int view, int filter);

static void home_update(Slot &s, int idx, float dt) {
  (void)dt;
  HaloFinger &f = halo_finger;
  if (f.pressed && !f.owner) {
    s.arm_back = false;
    s.arm_status = false;
    s.pressed_row = -1;
    if (f.y0 < STATUS_H) {
      if (g_cur_track >= 0) s.arm_status = true;
    } else if (f.y0 >= GRID_TOP) {
      int hit = home_hit(f.x, f.y);
      if (hit >= 0) s.pressed_row = hit;
    }
  }
  if (f.released && f.tap && !f.owner) {
    if (s.arm_status) {
      if (idx < 4) open_child(idx, SK_NOW, 0, 0);
    } else if (s.pressed_row >= 0) {
      int hit = s.pressed_row;
      if (hit == 0) open_child(idx, SK_LIST, V_MUSIC_MENU, 0);
      else if (hit == 1) open_child(idx, SK_LIST, V_ARTISTS, 0);
      else if (hit == 2) open_child(idx, SK_LIST, V_ALBUMS, 0);
      else if (hit == 3) open_child(idx, SK_LIST, V_SONGS, 0);
      else if (hit == 4) open_child(idx, SK_LIST, V_PLAYLISTS, 0);
      else if (hit == 5) open_child(idx, SK_LIST, V_SETTINGS, 0);
    }
  }
  if (!f.down || f.dragging || f.owner) {
    if (f.released || f.dragging || !f.down) {
      s.pressed_row = -1;
      s.arm_back = false;
      s.arm_status = false;
    }
  }
}

// ---------------------------------------------------------------------------
// Library / settings list screen
// ---------------------------------------------------------------------------
static void init_list_slot(Slot &s, int view, int filter) {
  s.kind = SK_LIST;
  s.view = view;
  s.filter = filter;
  s.rail_active = false;
  s.rail_char = 'A';
  s.pressed_row = -1;
  s.arm_back = false;
  s.arm_status = false;
  s.slider_drag = false;
  s.slider_row = -1;
  int n = view_rows(view, filter);
  if (n < 1) n = 1;
  float h = n * ROW_H;
  float bottom = (h < (HALO_H - CONTENT_Y)) ? CONTENT_Y + h : (float)HALO_H;
  halo_list_init(s.list, &h, 1, CONTENT_Y, bottom, false);
  s.list.edge = 1.0f;  // flat rows: no edge shrink/fade (UI-DESIGN-PRINCIPLES section 7)
  s.list.gap = 0.0f;
  s.list.width = 0.0f;
  s.list_ready = true;
}

static int list_scroll_min(Slot &s) {
  int n = view_rows(s.view, s.filter);
  if (n < 1) n = 1;
  float total = n * ROW_H;
  return (int)lroundf((float)HALO_H - total);
}

static void rail_jump(Slot &s, float y, int idx) {
  (void)idx;
  int n = view_rows(s.view, s.filter);
  if (n < 50) return;
  float yy = clampf(y, CONTENT_Y, (float)HALO_H - 0.01f);
  int want = (int)((yy - CONTENT_Y) / (HALO_H - CONTENT_Y) * 27.0f);
  if (want < 0) want = 0;
  if (want > 26) want = 26;
  int target = -1;
  for (int i = 0; i < n; i++) {
    const char *t = row_title_ptr(s.view, s.filter, i);
    int sec = char_section(t[0]);
    if (sec >= want) {
      target = i;
      break;
    }
  }
  if (target < 0) target = n - 1;
  float min_scroll = (float)HALO_H - n * ROW_H;
  float scroll = clampf(CONTENT_Y - target * ROW_H, min_scroll, CONTENT_Y);
  s.list.scroll = scroll;
  s.list.fling_v = 0.0f;
  s.list.flinging = false;
  s.list.back_on = false;
  const char *t = row_title_ptr(s.view, s.filter, target);
  char c = t[0];
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  s.rail_char = c;
}

static void list_activate_row(Slot &s, int idx, int row) {
  if (s.view == V_SETTINGS) {
    if (row == SET_SHUFFLE) g_shuffle = !g_shuffle;
    else if (row == SET_REPEAT) g_repeat = (g_repeat + 1) % 3;
    else if (row == SET_AUTOOFF) g_autooff = (g_autooff + 1) % 4;
    return;
  }
  if (s.view == V_MUSIC_MENU) {
    if (row == 0) open_child(idx, SK_LIST, V_ARTISTS, 0);
    else if (row == 1) open_child(idx, SK_LIST, V_ALBUMS, 0);
    else if (row == 2) open_child(idx, SK_LIST, V_SONGS, 0);
    else if (row == 3) open_child(idx, SK_LIST, V_PLAYLISTS, 0);
    return;
  }
  if (s.view == V_ARTISTS) {
    if (row >= 0 && row < g_nArtists) open_child(idx, SK_LIST, V_ARTIST_SONGS, row);
    return;
  }
  if (s.view == V_ALBUMS) {
    if (row >= 0 && row < g_nAlbums) open_child(idx, SK_LIST, V_ALBUM_SONGS, row);
    return;
  }
  if (s.view == V_PLAYLISTS) {
    if (row >= 0 && row < kPlaylistsCount) open_child(idx, SK_LIST, V_PLAYLIST_SONGS, row);
    return;
  }
  int t = view_track_at_row(s.view, s.filter, row);
  if (t >= 0) {
    play_track(t);
    if (idx < 4) open_child(idx, SK_NOW, 0, 0);
  }
}

static void settings_slider_set(Slot &s, int row, float x) {
  float frac = clampf((x - MARGIN) / CONTENT_W, 0.0f, 1.0f);
  int v = (int)lroundf(frac * 100.0f);
  if (row == SET_BRIGHT)
    set_brightness(v);
  else if (row == SET_VOLUME)
    set_volume(v);
}

static void list_update(Slot &s, int idx, float dt) {
  HaloFinger &f = halo_finger;
  int n = view_rows(s.view, s.filter);
  if (n < 1) n = 1;
  bool rail_shown = n >= 50;
  bool scrollable = n * ROW_H > (HALO_H - CONTENT_Y);

  if (f.pressed && !f.owner) {
    s.pressed_row = -1;
    s.arm_back = false;
    s.arm_status = false;
    if (f.y0 >= 32.0f && f.y0 < CONTENT_Y && f.x0 < 64.0f) {
      s.arm_back = true;
    } else if (f.y0 < STATUS_H) {
      if (g_cur_track >= 0) s.arm_status = true;
    } else if (f.y0 >= CONTENT_Y) {
      if (rail_shown && f.x0 >= RAIL_X) {
        if (halo_finger_claim(&s.rail_active)) {
          s.rail_active = true;
          rail_jump(s, f.y0, idx);
        }
      } else {
        int top = (int)lroundf(s.list.scroll);
        int row = (int)floorf((f.y0 - (float)top) / ROW_H);
        if (row >= 0 && row < n) {
          if (s.view == V_SETTINGS && (row == SET_BRIGHT || row == SET_VOLUME)) {
            if (halo_finger_claim(&s.slider_drag)) {
              s.slider_drag = true;
              s.slider_row = row;
              settings_slider_set(s, row, f.x0);
            }
          } else {
            s.pressed_row = row;
          }
        }
      }
    }
  }

  if (s.rail_active) {
    if (f.down) {
      rail_jump(s, f.y, idx);
    } else {
      s.rail_active = false;
    }
  }

  if (s.slider_drag) {
    if (f.down) {
      float xx = clampf(f.x, MARGIN, MARGIN + CONTENT_W);
      settings_slider_set(s, s.slider_row, xx);
    } else {
      s.slider_drag = false;
      s.slider_row = -1;
    }
  }

  bool take_touch = scrollable && !s.rail_active && !s.slider_drag;
  halo_list_update(s.list, dt, take_touch, false);

  if (f.released && f.tap && !f.owner) {
    if (s.arm_back) {
      halo_nav_back();
    } else if (s.arm_status) {
      if (idx < 4) open_child(idx, SK_NOW, 0, 0);
    } else if (s.pressed_row >= 0) {
      list_activate_row(s, idx, s.pressed_row);
    }
  }

  if (!f.down || f.dragging || f.owner) {
    if (f.released || f.dragging || !f.down) {
      s.pressed_row = -1;
      s.arm_back = false;
      s.arm_status = false;
    }
  }
}

static void build_settings_row(Slot &s, int row, int ry, int slotrow, bool pressed) {
  HaloItem *bg = nullptr;
  if (pressed) bg = add_rrect(s, 180.0f, ry + 32.0f, 360.0f, ROW_H, 0.0f, COL_PRESS, 1.0f);
  if (row == SET_BRIGHT || row == SET_VOLUME) {
    int val = (row == SET_BRIGHT) ? g_brightness : g_volume;
    add_text_top(s, inter_23, kSettingLabels[row], MARGIN, ry + 5.0f, 0, COL_TEXT, 1.0f, 220.0f, nullptr);
    char *vb = s.row_val[slotrow];
    snprintf(vb, sizeof(s.row_val[0]), "%d%%", val);
    add_text_top(s, inter_18, vb, 344.0f, ry + 8.0f, 2, COL_TEXT2, 1.0f, 80.0f, nullptr);
    float by = ry + 46.0f;
    add_rrect(s, 180.0f, by, CONTENT_W, 8.0f, 4.0f, COL_PRESS, 1.0f);
    float fill = (float)val / 100.0f * CONTENT_W;
    if (fill >= 8.0f) add_rrect(s, MARGIN + fill * 0.5f, by, fill, 8.0f, 4.0f, COL_ACCENT, 1.0f);
    add_circle(s, MARGIN + fill, by, 9.0f, COL_TEXT, 1.0f);
    return;
  }
  add_text_mid(s, inter_23, kSettingLabels[row], MARGIN, ry + 32.0f, 0, COL_TEXT, 1.0f, 210.0f, bg);
  if (row == SET_SHUFFLE) {
    bool on = g_shuffle;
    add_rrect(s, 302.0f, ry + 32.0f, 52.0f, 30.0f, 15.0f, on ? COL_ACCENT : COL_PRESS, 1.0f);
    add_circle(s, on ? 313.0f : 291.0f, ry + 32.0f, 11.0f, COL_TEXT, 1.0f);
  } else if (row == SET_REPEAT || row == SET_AUTOOFF) {
    const char *val = (row == SET_REPEAT) ? kRepeatNames[g_repeat] : kAutoOffNames[g_autooff];
    add_text_mid(s, inter_18, val, 332.0f, ry + 32.0f, 2, COL_TEXT2, 1.0f, 140.0f, bg);
    add_mask(s, ic_chevron_right, 346.0f, ry + 32.0f, 14.0f, COL_DIM, 1.0f, nullptr);
  } else if (row == SET_ABOUT) {
    add_text_mid(s, inter_18, "Halo Music 1.0", 344.0f, ry + 32.0f, 2, COL_TEXT2, 1.0f, 180.0f, bg);
  }
}

static void build_library_row(Slot &s, int row, int ry, int slotrow, bool pressed, bool rail_shown) {
  HaloItem *bg = nullptr;
  if (pressed) bg = add_rrect(s, 180.0f, ry + 32.0f, 360.0f, ROW_H, 0.0f, COL_PRESS, 1.0f);

  bool cover = (s.view == V_ALBUMS || s.view == V_PLAYLISTS);
  bool opens = (s.view == V_MUSIC_MENU || s.view == V_ARTISTS || s.view == V_ALBUMS || s.view == V_PLAYLISTS);
  float tx = cover ? 72.0f : MARGIN;
  float right = MARGIN + CONTENT_W;  // 344
  if (rail_shown) right = RAIL_X - 8.0f;  // 316
  float fit = right - tx;
  if (opens) fit -= 24.0f;

  if (cover) {
    add_rrect(s, 36.0f, ry + 32.0f, 48.0f, 48.0f, 6.0f, COL_SURF, 1.0f);
    add_circle(s, 36.0f, ry + 32.0f, 10.0f, COL_ACCENT, 1.0f);
    add_circle(s, 36.0f, ry + 32.0f, 3.0f, COL_SURF, 1.0f);
  }

  const char *title = row_title_ptr(s.view, s.filter, row);
  const char *sub = nullptr;
  row_sub_text(s.view, s.filter, row, slotrow, s, &sub);
  int t = view_track_at_row(s.view, s.filter, row);
  bool current = (t >= 0 && t == g_cur_track);
  uint32_t tcol = current ? COL_ACCENT : COL_TEXT;
  add_text_top(s, inter_23, title, tx, ry + 7.0f, 0, tcol, 1.0f, fit, bg);
  add_text_top(s, inter_18, sub, tx, ry + 35.0f, 0, COL_TEXT2, 1.0f, fit, bg);
  if (opens) add_mask(s, ic_chevron_right, 338.0f, ry + 32.0f, 14.0f, COL_DIM, 1.0f, nullptr);
  if (current) add_mask(s, ic_play_24, right - 2.0f, ry + 32.0f, 14.0f, COL_ACCENT, 1.0f, bg);
}

static void list_layout(Slot &s, int idx, const HaloView &v) {
  int prev = s.used;
  layout_begin(s);
  int n = view_rows(s.view, s.filter);
  if (n < 1) n = 1;
  bool rail_shown = n >= 50;
  bool scrollable = n * ROW_H > (HALO_H - CONTENT_Y);

  int top = (int)lroundf(s.list.scroll);
  int first = (int)floorf((CONTENT_Y - (float)top) / ROW_H);
  if (first < 0) first = 0;
  bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner && !s.slider_drag && !s.rail_active;
  int slotrow = 0;
  for (int i = first; i < n && slotrow < MAX_ROWS; i++) {
    int ry = top + i * (int)ROW_H;
    if (ry >= HALO_H) break;
    if (ry + (int)ROW_H <= (int)CONTENT_Y) continue;
    bool pressed = finger_active && s.pressed_row == i;
    if (s.view == V_SETTINGS)
      build_settings_row(s, i, ry, slotrow, pressed);
    else
      build_library_row(s, i, ry, slotrow, pressed, rail_shown);
    slotrow++;
  }

  // Black shield over status + header so scrolled rows never draw under the chrome.
  add_rrect(s, 180.0f, CONTENT_Y * 0.5f, 360.0f, CONTENT_Y, 0.0f, COL_BG, 1.0f);
  add_status_bar(s);
  add_header(s, view_title(s.view, s.filter), idx > 0);

  // Right-edge scrollbar for long lists without a letter rail.
  if (scrollable && !rail_shown) {
    float progress = halo_list_progress(s.list);
    float visible = halo_list_visible(s.list);
    float track_y0 = 92.0f, track_h = 376.0f;
    float thumb_h = fmaxf(24.0f, track_h * clampf(visible, 0.05f, 1.0f));
    float thumb_y = track_y0 + (track_h - thumb_h) * clampf(progress, 0.0f, 1.0f) + thumb_h * 0.5f;
    add_rrect(s, 356.0f, track_y0 + track_h * 0.5f, 3.0f, track_h, 1.5f, COL_PRESS, 1.0f);
    add_rrect(s, 356.0f, thumb_y, 3.0f, thumb_h, 1.5f, COL_DIM, 1.0f);
  }

  // Big letter bubble while dragging the letter rail.
  if (s.rail_active) {
    add_rrect(s, 180.0f, 256.0f, 112.0f, 112.0f, 16.0f, COL_SURF, 1.0f);
    s.rail_buf[0] = s.rail_char;
    s.rail_buf[1] = 0;
    add_text_mid(s, inter_64, s.rail_buf, 180.0f, 258.0f, 1, COL_ACCENT, 1.0f, 0.0f, nullptr);
  }

  layout_commit(s, prev, v);
}

// ---------------------------------------------------------------------------
// Now Playing screen
// ---------------------------------------------------------------------------
static int queue_row_track(int row) {
  if (g_cur_track < 0) return -1;
  return (g_cur_track + 1 + row) % kNTracks;
}

static bool in_rect(float x, float y, float x0, float y0, float x1, float y1) {
  return x >= x0 && x < x1 && y >= y0 && y < y1;
}

static bool np_back_hit(float x, float y) {
  return x >= 0.0f && x < 64.0f && y >= 32.0f && y < 92.0f;
}

static int np_transport_hit(float x, float y) {
  if (in_rect(x, y, 180.0f - 40.0f, 436.0f - 40.0f, 180.0f + 40.0f, 436.0f + 40.0f)) return 2;
  if (in_rect(x, y, 84.0f - 36.0f, 436.0f - 36.0f, 84.0f + 36.0f, 436.0f + 36.0f)) return 1;
  if (in_rect(x, y, 276.0f - 36.0f, 436.0f - 36.0f, 276.0f + 36.0f, 436.0f + 36.0f)) return 3;
  return 0;
}

static void np_update(Slot &s, int idx, float dt) {
  (void)idx;
  (void)dt;
  HaloFinger &f = halo_finger;
  bool has = g_cur_track >= 0 && g_cur_track < kNTracks;

  if (f.pressed && !f.owner) {
    s.pressed_row = -1;
    s.arm_back = false;
    s.arm_status = false;
    s.arm_btn = 0;
    if (np_back_hit(f.x0, f.y0)) {
      s.arm_back = true;
    } else if (s.queue_open) {
      if (has && f.y0 >= CONTENT_Y && f.y0 < CONTENT_Y + 5.0f * ROW_H) {
        s.pressed_row = (int)((f.y0 - CONTENT_Y) / ROW_H);
      }
    } else if (has) {
      bool strip = g_strip_open && f.x0 >= 60.0f && f.x0 < 300.0f && f.y0 >= 216.0f && f.y0 < 272.0f;
      if (strip) {
        s.arm_btn = (f.x0 < 140.0f) ? 5 : (f.x0 < 220.0f ? 6 : 7);
        g_strip_until = halo_ms() + 4000;
      } else if (f.x0 >= 60.0f && f.x0 < 300.0f && f.y0 >= 32.0f && f.y0 < 272.0f) {
        s.arm_btn = 4;  // art
      } else if (f.y0 >= 338.0f && f.y0 < 392.0f && f.x0 >= 4.0f && f.x0 < 356.0f) {
        if (halo_finger_claim(&s.np_scrub)) {
          s.np_scrub = true;
          s.np_scrub_x0 = f.x0;
          s.np_scrub_base = g_pos;
          s.np_scrub_fine = false;
          float dur = (float)kTracks[g_cur_track].seconds;
          s.np_scrub_sec = clampf((f.x0 - MARGIN) / CONTENT_W, 0.0f, 1.0f) * dur;
        }
      } else if (f.y0 >= 392.0f) {
        s.arm_btn = np_transport_hit(f.x0, f.y0);
      }
    }
  }

  if (s.np_scrub) {
    if (f.down && has) {
      float dur = (float)kTracks[g_cur_track].seconds;
      if (f.y - f.y0 > 40.0f) s.np_scrub_fine = true;
      if (s.np_scrub_fine) {
        float frac = clampf(s.np_scrub_base / dur + ((f.x - f.x0) / CONTENT_W) * 0.25f, 0.0f, 1.0f);
        s.np_scrub_sec = frac * dur;
      } else {
        float frac = clampf((f.x - MARGIN) / CONTENT_W, 0.0f, 1.0f);
        s.np_scrub_sec = frac * dur;
      }
      s.np_scrub_sec = clampf(s.np_scrub_sec, 0.0f, dur);
    } else {
      if (has) {
        g_pos = s.np_scrub_sec;
        reset_np_timers();
      }
      s.np_scrub = false;
    }
  }

  if (f.released && f.tap && !f.owner) {
    if (s.arm_back) {
      if (s.queue_open)
        s.queue_open = false;
      else
        halo_nav_back();
    } else if (s.queue_open) {
      if (s.pressed_row >= 0) {
        int t = queue_row_track(s.pressed_row);
        if (t >= 0) {
          play_track(t);
          s.queue_open = false;
        }
      }
    } else if (s.arm_btn == 1) {
      change_track(-1);
    } else if (s.arm_btn == 2) {
      if (has) g_playing = !g_playing;
    } else if (s.arm_btn == 3) {
      change_track(+1);
    } else if (s.arm_btn == 4) {
      if (g_strip_open) {
        g_strip_open = false;
      } else {
        g_strip_open = true;
        g_strip_until = halo_ms() + 4000;
      }
    } else if (s.arm_btn == 5) {
      g_shuffle = !g_shuffle;
      g_strip_until = halo_ms() + 4000;
    } else if (s.arm_btn == 6) {
      g_repeat = (g_repeat + 1) % 3;
      g_strip_until = halo_ms() + 4000;
    } else if (s.arm_btn == 7) {
      s.queue_open = true;
      g_strip_open = false;
    }
  }

  if (!f.down || f.dragging || (f.owner && f.owner != &s.np_scrub)) {
    if (f.released || f.dragging || !f.down) {
      s.arm_btn = 0;
      s.arm_back = false;
      s.pressed_row = -1;
    }
  }
}

static void np_layout_queue(Slot &s, const HaloView &v) {
  (void)v;
  int prev = s.used;
  layout_begin(s);
  bool has = g_cur_track >= 0 && g_cur_track < kNTracks;
  bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner;
  if (!has) {
    add_text_mid(s, inter_23, "Nothing playing", 180.0f, 220.0f, 1, COL_TEXT2, 1.0f, 300.0f, nullptr);
  } else {
    for (int r = 0; r < 5; r++) {
      int t = queue_row_track(r);
      int ry = (int)CONTENT_Y + r * (int)ROW_H;
      bool pressed = finger_active && s.pressed_row == r;
      HaloItem *bg = nullptr;
      if (pressed) bg = add_rrect(s, 180.0f, ry + 32.0f, 360.0f, ROW_H, 0.0f, COL_PRESS, 1.0f);
      add_text_top(s, inter_23, kTracks[t].title, MARGIN, ry + 7.0f, 0, COL_TEXT, 1.0f, CONTENT_W, bg);
      add_text_top(s, inter_18, kTracks[t].artist, MARGIN, ry + 35.0f, 0, COL_TEXT2, 1.0f, CONTENT_W, bg);
    }
  }
  add_rrect(s, 180.0f, CONTENT_Y * 0.5f, 360.0f, CONTENT_Y, 0.0f, COL_BG, 1.0f);
  add_status_bar(s);
  add_header(s, "Up Next", true);
  layout_commit(s, prev, v);
}

static void np_layout(Slot &s, int idx, const HaloView &v) {
  (void)idx;
  if (s.queue_open) {
    np_layout_queue(s, v);
    return;
  }
  int prev = s.used;
  layout_begin(s);
  bool has = g_cur_track >= 0 && g_cur_track < kNTracks;
  bool finger_active = halo_finger.down && !halo_finger.dragging && !halo_finger.owner;

  if (!has) {
    add_text_mid(s, inter_23, "Nothing playing", 180.0f, 220.0f, 1, COL_TEXT2, 1.0f, 300.0f, nullptr);
    add_status_bar(s);
    add_header(s, "", true);
    layout_commit(s, prev, v);
    return;
  }

  const Track &tr = kTracks[g_cur_track];
  float dur = (float)tr.seconds;
  float pos = s.np_scrub ? s.np_scrub_sec : g_pos;
  pos = clampf(pos, 0.0f, dur);

  // Art tile (240x240 at x 60..300, y 32..272) with a geometric note (no cover art)
  add_rrect(s, 180.0f, 152.0f, 240.0f, 240.0f, 12.0f, COL_SURF, 1.0f);
  add_circle(s, 170.0f, 190.0f, 18.0f, COL_ACCENT, 1.0f);
  add_rrect(s, 189.0f, 152.0f, 8.0f, 80.0f, 4.0f, COL_ACCENT, 1.0f);
  add_rrect(s, 205.0f, 118.0f, 32.0f, 10.0f, 5.0f, COL_ACCENT, 1.0f);
  add_rrect(s, 203.0f, 136.0f, 28.0f, 8.0f, 4.0f, COL_ACCENT, 1.0f);

  // Title (28 px): centred with ellipsis if it fits, marquee if not; whole-pixel offset
  int tw = halo_text_width(inter_28, tr.title);
  if (tw > (int)CONTENT_W) {
    float travel = (float)(tw - (int)CONTENT_W);
    const float speed = 30.0f, wait_s = 1.5f, pause_s = 1.0f;
    float cycle = wait_s + travel / speed + pause_s;
    float u = fmodf(g_np_time, cycle);
    float off = 0.0f;
    if (u < wait_s)
      off = 0.0f;
    else if (u < wait_s + travel / speed)
      off = floorf((u - wait_s) * speed);
    else
      off = floorf(travel);
    if (off < 0.0f) off = 0.0f;
    if (off > floorf(travel)) off = floorf(travel);
    add_text_top(s, inter_28, tr.title, MARGIN - off, 278.0f, 0, COL_TEXT, 1.0f, 0.0f, nullptr);
  } else {
    add_text_top(s, inter_28, tr.title, 180.0f, 278.0f, 1, COL_TEXT, 1.0f, CONTENT_W, nullptr);
  }

  // Artist line, or the target time at 28 px while scrubbing
  if (s.np_scrub) {
    fmt_time(s.time_target, (int)lroundf(s.np_scrub_sec), false);
    add_text_top(s, inter_28, s.time_target, 180.0f, 308.0f, 1, COL_TEXT, 1.0f, CONTENT_W, nullptr);
  } else {
    add_text_top(s, inter_18, tr.artist, 180.0f, 312.0f, 1, COL_TEXT2, 1.0f, CONTENT_W, nullptr);
  }

  // Progress bar (8 px bar at y 350..358, hit band y 338..390) + knob while scrubbing
  float frac = dur > 0.0f ? clampf(pos / dur, 0.0f, 1.0f) : 0.0f;
  float fill = floorf(frac * CONTENT_W + 0.5f);
  add_rrect(s, 180.0f, 354.0f, CONTENT_W, 8.0f, 4.0f, COL_PRESS, 1.0f);
  if (fill >= 8.0f) add_rrect(s, MARGIN + fill * 0.5f, 354.0f, fill, 8.0f, 4.0f, COL_ACCENT, 1.0f);
  if (s.np_scrub) add_circle(s, MARGIN + fill, 354.0f, 10.0f, COL_TEXT, 1.0f);

  // Times (18 px, equal-width digits): elapsed left, remaining right
  int esec = (int)floorf(pos);
  if (esec < 0) esec = 0;
  if (esec > (int)dur) esec = (int)dur;
  fmt_time(s.time_l, esec, false);
  fmt_time(s.time_r, (int)dur - esec, true);
  add_text_top(s, inter_18, s.time_l, MARGIN, 364.0f, 0, COL_TEXT2, 1.0f, 140.0f, nullptr);
  add_text_top(s, inter_18, s.time_r, MARGIN + CONTENT_W, 364.0f, 2, COL_TEXT2, 1.0f, 140.0f, nullptr);

  // Transport: prev (72 px hit), play/pause (80 px), next (72 px)
  bool active_press = finger_active && !s.np_scrub;
  int arm = active_press ? s.arm_btn : 0;
  if (arm == 1) add_circle(s, 84.0f, 436.0f, 36.0f, COL_PRESS, 1.0f);
  add_mask(s, ic_prev_40, 84.0f, 436.0f, 0.0f, COL_TEXT, 1.0f, nullptr);
  if (arm == 2) add_circle(s, 180.0f, 436.0f, 40.0f, COL_PRESS, 1.0f);
  add_mask(s, g_playing ? ic_pause_40 : ic_play_40, 180.0f, 436.0f, 0.0f, COL_ACCENT, 1.0f, nullptr);
  if (arm == 3) add_circle(s, 276.0f, 436.0f, 36.0f, COL_PRESS, 1.0f);
  add_mask(s, ic_next_40, 276.0f, 436.0f, 0.0f, COL_TEXT, 1.0f, nullptr);

  // Secondary strip over the lower edge of the art: shuffle, repeat, queue (56 px)
  if (g_strip_open) {
    add_rrect(s, 180.0f, 244.0f, 240.0f, 56.0f, 12.0f, COL_PRESS, 1.0f);
    float bx[3] = {100.0f, 180.0f, 260.0f};
    for (int i = 0; i < 3; i++) {
      if (arm == 5 + i) add_circle(s, bx[i], 244.0f, 24.0f, COL_BG, 1.0f);
    }
    add_mask(s, ic_shuffle, bx[0], 244.0f, 0.0f, g_shuffle ? COL_ACCENT : COL_TEXT, 1.0f, nullptr);
    if (g_repeat == 2) {
      add_mask(s, ic_repeat, bx[1] - 8.0f, 244.0f, 0.0f, COL_ACCENT, 1.0f, nullptr);
      add_text_mid(s, inter_18, "1", bx[1] + 23.0f, 244.0f, 1, COL_ACCENT, 1.0f, 0.0f, nullptr);
    } else {
      add_mask(s, ic_repeat, bx[1], 244.0f, 0.0f, g_repeat ? COL_ACCENT : COL_TEXT, 1.0f, nullptr);
    }
    add_mask(s, ic_list, bx[2], 244.0f, 0.0f, COL_TEXT, 1.0f, nullptr);
  }

  add_status_bar(s);
  add_header(s, "", true);
  layout_commit(s, prev, v);
}

// ---------------------------------------------------------------------------
// Screen callbacks and slot dispatch
// ---------------------------------------------------------------------------
static void slot_enter(Slot &s) {
  hide_slot_items(s);
  s.kind = s.pend_kind;
  s.view = s.pend_view;
  s.filter = s.pend_filter;
  s.pressed_row = -1;
  s.arm_back = false;
  s.arm_status = false;
  s.rail_active = false;
  s.rail_char = 'A';
  s.slider_drag = false;
  s.slider_row = -1;
  s.np_scrub = false;
  s.np_scrub_sec = 0.0f;
  s.arm_btn = 0;
  s.queue_open = false;
  s.list_ready = false;
  if (s.kind == SK_LIST) init_list_slot(s, s.pend_view, s.pend_filter);
}

static void slot_update(Slot &s, int idx, float dt) {
  if (s.kind == SK_HOME) home_update(s, idx, dt);
  else if (s.kind == SK_LIST) list_update(s, idx, dt);
  else if (s.kind == SK_NOW) np_update(s, idx, dt);
}

static void slot_layout(Slot &s, int idx, const HaloView &v) {
  if (s.kind == SK_HOME) home_layout(s, idx, v);
  else if (s.kind == SK_LIST) list_layout(s, idx, v);
  else if (s.kind == SK_NOW) np_layout(s, idx, v);
}

#define DEF_SCREEN(N)                                                          \
  static void sc##N##_enter() { slot_enter(g_slots[N]); }                      \
  static void sc##N##_update(float dt) { slot_update(g_slots[N], N, dt); }     \
  static void sc##N##_layout(const HaloView &v) { slot_layout(g_slots[N], N, v); } \
  static void sc##N##_draw() { slot_draw(g_slots[N]); }

DEF_SCREEN(0)
DEF_SCREEN(1)
DEF_SCREEN(2)
DEF_SCREEN(3)
DEF_SCREEN(4)

static const HaloScreen g_screens[5] = {
    {sc0_enter, sc0_update, sc0_layout, sc0_draw, true, 0, nullptr},
    {sc1_enter, sc1_update, sc1_layout, sc1_draw, true, 0, nullptr},
    {sc2_enter, sc2_update, sc2_layout, sc2_draw, true, 0, nullptr},
    {sc3_enter, sc3_update, sc3_layout, sc3_draw, true, 0, nullptr},
    {sc4_enter, sc4_update, sc4_layout, sc4_draw, true, 0, nullptr},
};

static void open_child(int idx, int kind, int view, int filter) {
  if (idx < 0 || idx >= 4) return;  // nav holds 4 open screens above the root
  int ni = idx + 1;
  Slot &n = g_slots[ni];
  n.pend_kind = kind;
  n.pend_view = view;
  n.pend_filter = filter;
  halo_nav_open(g_screens[ni]);
}

// ---------------------------------------------------------------------------
// App tick / battery
// ---------------------------------------------------------------------------
static void poll_battery(bool force) {
  uint32_t now = halo_ms();
  if (!force && g_bat_last_ms != 0 && (uint32_t)(now - g_bat_last_ms) < 1000u) return;
  g_bat_last_ms = now;
  HaloBattery b = halo_battery();
  g_bat_ok = b.ok;
  g_bat_charging = b.charging;
  g_bat_pct = (int)b.percent;
}

static void app_tick(float dt) {
  if (dt > 0.1f) dt = 0.1f;
  if (dt < 0.0f) dt = 0.0f;

  if (g_cur_track >= 0 && g_cur_track < kNTracks && g_playing) {
    g_pos += dt;
    float dur = (float)kTracks[g_cur_track].seconds;
    if (g_pos >= dur) {
      if (g_repeat == 2) {
        g_pos = 0.0f;
      } else {
        bool last = g_cur_track == kNTracks - 1;
        if (g_repeat == 0 && !g_shuffle && last) {
          g_pos = dur;
          g_playing = false;
        } else {
          change_track(+1);
        }
      }
    }
  }
  if (g_cur_track >= 0 && halo_display_is_on()) g_np_time += dt;

  if (g_strip_open && (int32_t)(halo_ms() - g_strip_until) >= 0) g_strip_open = false;

  poll_battery(false);
}

// ---------------------------------------------------------------------------
// Public entry points
// ---------------------------------------------------------------------------
extern "C" void halo_music_ui_setup(void) {
  build_library();
  for (int i = 0; i < 5; i++) {
    Slot &s = g_slots[i];
    s.kind = SK_EMPTY;
    s.used = 0;
    s.pressed_row = -1;
    s.slider_row = -1;
    s.slider_drag = false;
    s.rail_active = false;
    s.np_scrub = false;
    s.arm_btn = 0;
    s.queue_open = false;
    s.list_ready = false;
    s.pend_kind = SK_EMPTY;
    s.pend_view = 0;
    s.pend_filter = 0;
    for (int k = 0; k < SLOT_MAX_ITEMS; k++) s.items[k].alpha = 0.0f;
  }
  g_slots[0].kind = SK_HOME;
  g_slots[0].pend_kind = SK_HOME;

  int v = halo_audio_get_volume();
  if (v >= 0 && v <= 100) g_volume = v;
  poll_battery(true);

  halo_nav_begin(g_screens[0]);
  halo_nav_bottom_back(false);  // rect: back is left-edge swipe / visible arrow only
}

extern "C" void halo_music_ui_tick(float dt) {
  halo_finger_update();  // core calls tick() directly; finger must be first (PopkaWatch order)
  app_tick(dt);
  halo_nav_update(dt);
}

extern "C" void halo_music_ui_draw(void) {
  halo_nav_draw();
}

extern "C" void halo_music_ui_loop(void) {
  // No per-loop work: battery is polled in tick, keys arrive via halo_music_ui_key().
}

extern "C" void halo_music_ui_key(uint8_t mask) {
  if (mask & HALO_MUSIC_KEY_PLAYPAUSE) {
    if (g_cur_track < 0)
      play_track(0);
    else
      g_playing = !g_playing;
  }
  if (mask & HALO_MUSIC_KEY_NEXT) change_track(+1);
  if (mask & HALO_MUSIC_KEY_PREV) change_track(-1);
  if (mask & HALO_MUSIC_KEY_VOLUP) set_volume(g_volume + 5);
  if (mask & HALO_MUSIC_KEY_VOLDOWN) set_volume(g_volume - 5);
}
