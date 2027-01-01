// halo_ui_data_fake.cpp - in-memory fake provider for halo_ui_data.h.
//
// Default provider for the Halo music UI while app/core is not linked.  It owns a
// 56-track invented library, 4 playlists, 6 artists/albums/genres, a folder tree,
// favourites and recently played, plus fake playback and all settings.  No libc I/O,
// no hardware access, no threads.  Unavailable hardware/service features are explicitly
// disabled through hui_caps()/hui_setting_def().disabled; actions on them return
// HUI_ERR_UNSUPP instead of pretending to work.
//
// Compiled out when HALO_UI_DATA_CORE_ADAPTER is defined (see halo_ui_data_core.cpp).
#if !defined(HALO_UI_DATA_CORE_ADAPTER)

#include "halo_ui_data.h"

#include <stdio.h>
#include <string.h>

namespace {

// ---------------------------------------------------------------------------
// Fake library table (same 56 invented tracks as the earlier fake UI)
// ---------------------------------------------------------------------------
struct FakeTrack {
  const char *title;
  const char *artist;
  const char *album;
  uint16_t seconds;
};

const FakeTrack kTracks[] = {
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
const int kNTracks = (int)(sizeof(kTracks) / sizeof(kTracks[0]));

const int kMaxArtists = 16;
const int kMaxAlbums = 16;
const int kMaxGenres = 16;
const int kMaxFolders = 32;
const int kMaxPlaylists = 16;
const int kMaxPlaylistTracks = 64;
const int kMaxQueue = 128;
const int kMaxRecent = 20;
const int kMaxListRows = 128;
const int kMaxLists = 8;
const int kMaxEvents = 32;

struct AlbumData {
  uint32_t id;
  char name[HUI_TEXT];
  char artist[HUI_TEXT];
  char genre[64];
  int count;
  uint32_t duration_ms;
};

struct ArtistData {
  uint32_t id;
  char name[HUI_TEXT];
  int count;
  uint32_t duration_ms;
};

struct GenreData {
  uint32_t id;
  char name[64];
  int count;
  uint32_t duration_ms;
};

struct FolderData {
  uint32_t id;
  char name[HUI_TEXT];
  int parent;      // folder index, -1 root
  int album_index; // >= 0: album folder; -1: root / plain folder
  int count;
  uint32_t duration_ms;
};

struct PlaylistData {
  uint32_t id;
  uint8_t active;
  char name[64];
  char desc[HUI_TEXT];
  int count;
  uint16_t tracks[kMaxPlaylistTracks];
};

struct ListEntry {
  uint8_t kind;   // hui_lib_kind of this row/source
  uint16_t idx;   // index in the source table
};

struct ListSlot {
  uint8_t used;
  hui_query q;
  int count;
  ListEntry entries[kMaxListRows];
};

// ---------------------------------------------------------------------------
// Global fake state (all reset by hui_init)
// ---------------------------------------------------------------------------
int g_track_artist[kNTracks];
int g_track_album[kNTracks];
int g_track_genre[kNTracks];
uint8_t g_fav[kNTracks];

AlbumData g_albums[kMaxAlbums];
int g_nAlbums;
ArtistData g_artists[kMaxArtists];
int g_nArtists;
GenreData g_genres[kMaxGenres];
int g_nGenres;
FolderData g_folders[kMaxFolders];
int g_nFolders;
PlaylistData g_playlists[kMaxPlaylists];
int g_nPlaylists;
uint32_t g_next_playlist_id;

int g_recent[kMaxRecent];
int g_recent_n;

ListSlot g_lists[kMaxLists];

uint32_t g_queue[kMaxQueue];
int g_queue_n;
int g_queue_index;
hui_state g_state;
int64_t g_pos_ms;
uint8_t g_volume;
uint32_t g_shuffle_seed;

uint32_t g_sleep_choice_to_min[6] = {0, 15, 30, 45, 60, 90};
int32_t g_sleep_left_s;
int g_sleep_acc_ms;

hui_scan_status g_scan;
int g_scan_acc_ms;

hui_event g_events[kMaxEvents];
int g_ev_head, g_ev_tail, g_ev_count;

uint64_t g_uptime_ms;
uint32_t g_frame_count;
int64_t g_clock_unix;
uint8_t g_clock_set;

// Fake lyrics: deterministic lines generated by hui_lyrics_load().
const int kMaxLyrics = 8;
int64_t g_lyric_ms[kMaxLyrics];
char g_lyric_text[kMaxLyrics][HUI_TEXT];
int g_lyric_count;
uint32_t g_lyric_track;

// Fake cover art: one deterministic RGB565 buffer per supported size.
uint16_t g_art64[64 * 64];
uint16_t g_art120[120 * 120];
uint16_t g_art240[240 * 240];
uint16_t g_art360[360 * 360];
uint32_t g_art64_id, g_art120_id, g_art240_id, g_art360_id;

// ---------------------------------------------------------------------------
// Settings catalogue
// ---------------------------------------------------------------------------
const char *const kEqPresetNames[10] = {"Flat",   "Rock",  "Pop",   "Jazz", "Classical",
                                        "Dance",  "Bass",  "Treble", "Vocal", "Custom"};
const int16_t kEqPresets[10][HUI_EQ_BANDS] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {50, 40, 25, 10, -10, -15, 0, 25, 35, 45},
    {-10, 0, 15, 30, 35, 20, 0, 5, 10, 15},
    {30, 20, 10, 15, 25, 20, 10, 5, 0, 10},
    {0, 0, 0, 0, 0, 0, 0, -10, -10, -20},
    {45, 35, 20, 10, 0, 10, 20, 25, 30, 20},
    {70, 55, 35, 15, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0, 10, 25, 40, 50, 55},
    {-20, -10, 0, 15, 35, 40, 25, 10, 0, -10},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
};
const char *const kOptDsd[3] = {"Convert to PCM", "DoP", "Native DSD"};
const char *const kOptGain[2] = {"Low (-6 dB)", "High"};
const char *const kOptFilter[4] = {"Fast filter Low latency", "Fast filter Phase compensated",
                                   "Low filter Low latency", "Low filter Phase compensated"};
const char *const kOptReplayGain[3] = {"Off", "Track", "Album"};
const char *const kOptRepeat[3] = {"Off", "All", "One"};
const char *const kOptUsbMode[3] = {"Storage", "USB DAC", "Charge only"};
const char *const kOptBtCodec[5] = {"Auto", "SBC", "AAC", "LDAC", "UAT"};
const char *const kOptSleep[6] = {"Off", "15 min", "30 min", "45 min", "60 min", "90 min"};
const char *const kOptLanguage[7] = {"English", "Deutsch", "Español", "Français",
                                     "Italiano", "Polski", "Русский"};

#define HUI_DEF_ROW(ids, keys, labels, kinds, mn, mx, st, df, oc, opts, disopts, unit, dis, note) \
  { (uint8_t)(ids), (keys), (labels), (kinds), (mn), (mx), (st), (df), (uint8_t)(oc), (opts), \
    (uint32_t)(disopts), (unit), (uint8_t)(dis), (note) }

const hui_setting_def kDefs[HUI_SET_COUNT] = {
    HUI_DEF_ROW(HUI_SET_EQ_ON, "eq_on", "Equalizer", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_PRESET, "eq_preset", "EQ preset", HUI_SET_CHOICE, 0, 9, 1, 0, 10, kEqPresetNames, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B0, "eq_31", "31 Hz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B1, "eq_62", "62 Hz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B2, "eq_125", "125 Hz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B3, "eq_250", "250 Hz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B4, "eq_500", "500 Hz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B5, "eq_1k", "1 kHz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B6, "eq_2k", "2 kHz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B7, "eq_4k", "4 kHz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B8, "eq_8k", "8 kHz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_EQ_B9, "eq_16k", "16 kHz", HUI_SET_SLIDER, -120, 120, 1, 0, 0, nullptr, 0, "0.1 dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_DSD_MODE, "dsd_mode", "DSD mode", HUI_SET_CHOICE, 0, 2, 1, 0, 3, kOptDsd, 0x6, nullptr, 0, "DoP and native DSD unavailable"),
    HUI_DEF_ROW(HUI_SET_GAIN, "gain", "Gain", HUI_SET_CHOICE, 0, 1, 1, 0, 2, kOptGain, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_DAC_FILTER, "dac_filter", "Digital filter", HUI_SET_CHOICE, 0, 3, 1, 2, 4, kOptFilter, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_BALANCE, "balance", "Balance", HUI_SET_SLIDER, -10, 10, 1, 0, 0, nullptr, 0, "dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_VOLUME_MAX, "volume_max", "Max volume", HUI_SET_SLIDER, 0, 100, 1, 70, 0, nullptr, 0, "%", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_GAPLESS, "gapless", "Gapless", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_REPLAYGAIN, "replaygain", "Replay gain", HUI_SET_CHOICE, 0, 2, 1, 0, 3, kOptReplayGain, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_SHUFFLE, "shuffle", "Shuffle", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_REPEAT, "repeat", "Repeat", HUI_SET_CHOICE, 0, 2, 1, 0, 3, kOptRepeat, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_USB_MODE, "usb_mode", "USB mode", HUI_SET_CHOICE, 0, 2, 1, 0, 3, kOptUsbMode, 0, nullptr, 1, "USB modes unavailable"),
    HUI_DEF_ROW(HUI_SET_BT_ON, "bt_on", "Bluetooth", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 1, "Bluetooth unavailable"),
    HUI_DEF_ROW(HUI_SET_BT_CODEC, "bt_codec", "Bluetooth codec", HUI_SET_CHOICE, 0, 4, 1, 0, 5, kOptBtCodec, 0, nullptr, 1, "Bluetooth unavailable"),
    HUI_DEF_ROW(HUI_SET_WIFI_ON, "wifi_on", "Wi-Fi", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 1, "Wi-Fi unavailable"),
    HUI_DEF_ROW(HUI_SET_SLEEP_TIMER, "sleep_timer", "Sleep timer", HUI_SET_CHOICE, 0, 5, 1, 0, 6, kOptSleep, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_LANGUAGE, "language", "Language", HUI_SET_CHOICE, 0, 6, 1, 0, 7, kOptLanguage, 0, nullptr, 0, "UI text is English only"),
    HUI_DEF_ROW(HUI_SET_SCAN_AUTO, "scan_auto", "Auto rescan", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_RESCAN, "rescan", "Rescan library", HUI_SET_ACTION, 0, 0, 1, 0, 0, nullptr, 0, nullptr, 0, "Scan card for music"),
    HUI_DEF_ROW(HUI_SET_STORAGE, "storage", "Storage", HUI_SET_INFO, 0, 0, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_ABOUT, "about", "About", HUI_SET_INFO, 0, 0, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_DIAGNOSTICS, "diagnostics", "Diagnostics", HUI_SET_INFO, 0, 0, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
};
#undef HUI_DEF_ROW

int32_t g_setting[HUI_SET_COUNT];

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
void copy_str(char *dst, size_t cap, const char *src) {
  if (!cap) return;
  if (!src) src = "";
  size_t i = 0;
  for (; i + 1 < cap && src[i]; i++) dst[i] = src[i];
  dst[i] = 0;
}

char ascii_lower(char c) {
  if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
  return c;
}

bool contains_ci(const char *hay, const char *needle) {
  if (!needle || !needle[0]) return true;
  if (!hay) return false;
  for (int i = 0; hay[i]; i++) {
    int j = 0;
    while (needle[j] && hay[i + j] &&
           ascii_lower(hay[i + j]) == ascii_lower(needle[j]))
      j++;
    if (!needle[j]) return true;
  }
  return false;
}

uint8_t letter_for(const char *s) {
  if (!s || !s[0]) return '#';
  char c = s[0];
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  if (c >= 'A' && c <= 'Z') return (uint8_t)c;
  return '#';
}

uint32_t lcg_next(void) {
  g_shuffle_seed = g_shuffle_seed * 1664525u + 1013904223u;
  return g_shuffle_seed >> 8;
}

const hui_setting_def *def_ptr(uint8_t id) {
  if (id >= HUI_SET_COUNT) return nullptr;
  return &kDefs[id];
}

int track_index(uint32_t id) {
  if (id == 0 || id > (uint32_t)kNTracks) return -1;
  return (int)id - 1;
}

uint32_t track_id(int idx) { return (uint32_t)(idx + 1); }

uint32_t track_art_id(int idx) {
  if (idx < 0 || idx >= kNTracks) return 0;
  int ai = g_track_album[idx];
  return ai >= 0 ? g_albums[ai].id : track_id(idx);
}

int album_index(uint32_t id) {
  for (int i = 0; i < g_nAlbums; i++)
    if (g_albums[i].id == id) return i;
  return -1;
}

int artist_index(uint32_t id) {
  for (int i = 0; i < g_nArtists; i++)
    if (g_artists[i].id == id) return i;
  return -1;
}

int genre_index(uint32_t id) {
  for (int i = 0; i < g_nGenres; i++)
    if (g_genres[i].id == id) return i;
  return -1;
}

int folder_index(uint32_t id) {
  for (int i = 0; i < g_nFolders; i++)
    if (g_folders[i].id == id) return i;
  return -1;
}

int playlist_index(uint32_t id) {
  for (int i = 0; i < g_nPlaylists; i++)
    if (g_playlists[i].active && g_playlists[i].id == id) return i;
  return -1;
}

int find_or_add_artist(const char *name) {
  for (int i = 0; i < g_nArtists; i++)
    if (strcmp(g_artists[i].name, name) == 0) return i;
  if (g_nArtists >= kMaxArtists) return -1;
  int i = g_nArtists++;
  g_artists[i].id = (uint32_t)(2001 + i);
  copy_str(g_artists[i].name, sizeof(g_artists[i].name), name);
  g_artists[i].count = 0;
  g_artists[i].duration_ms = 0;
  return i;
}

const char *genre_for_album(const char *album) {
  if (strcmp(album, "Open Skies") == 0) return "Indie Pop";
  if (strcmp(album, "Paper Lanterns") == 0) return "Indie Folk";
  if (strcmp(album, "Slow Motion") == 0) return "Dream Pop";
  if (strcmp(album, "Tidal Hours") == 0) return "Electronic";
  if (strcmp(album, "Static Bloom") == 0) return "Ambient";
  if (strcmp(album, "Northbound") == 0) return "Indie Rock";
  return "Other";
}

int find_or_add_album(const char *name, const char *artist, const char *genre) {
  for (int i = 0; i < g_nAlbums; i++)
    if (strcmp(g_albums[i].name, name) == 0) return i;
  if (g_nAlbums >= kMaxAlbums) return -1;
  int i = g_nAlbums++;
  g_albums[i].id = (uint32_t)(1001 + i);
  copy_str(g_albums[i].name, sizeof(g_albums[i].name), name);
  copy_str(g_albums[i].artist, sizeof(g_albums[i].artist), artist);
  copy_str(g_albums[i].genre, sizeof(g_albums[i].genre), genre);
  g_albums[i].count = 0;
  g_albums[i].duration_ms = 0;
  return i;
}

int find_or_add_genre(const char *name) {
  for (int i = 0; i < g_nGenres; i++)
    if (strcmp(g_genres[i].name, name) == 0) return i;
  if (g_nGenres >= kMaxGenres) return -1;
  int i = g_nGenres++;
  g_genres[i].id = (uint32_t)(3001 + i);
  copy_str(g_genres[i].name, sizeof(g_genres[i].name), name);
  g_genres[i].count = 0;
  g_genres[i].duration_ms = 0;
  return i;
}

void init_playlists(void) {
  static const struct {
    const char *name;
    const char *desc;
    int count;
    uint16_t tracks[8];
  } seed[4] = {
      {"Late Night", "Quiet songs for after hours", 5, {19, 47, 1, 32, 20}},
      {"Road Trip", "Long drives, open windows", 6, {3, 25, 34, 46, 14, 49}},
      {"Focus", "Steady beats, no words", 5, {12, 35, 45, 43, 9}},
      {"Sunday Morning", "Slow start to the day", 6, {10, 23, 36, 48, 50, 53}},
  };
  memset(g_playlists, 0, sizeof(g_playlists));
  g_nPlaylists = 0;
  g_next_playlist_id = 5001;
  for (int p = 0; p < 4; p++) {
    PlaylistData &pl = g_playlists[g_nPlaylists++];
    memset(&pl, 0, sizeof(pl));
    pl.id = g_next_playlist_id++;
    pl.active = 1;
    copy_str(pl.name, sizeof(pl.name), seed[p].name);
    copy_str(pl.desc, sizeof(pl.desc), seed[p].desc);
    pl.count = seed[p].count;
    for (int i = 0; i < pl.count && i < kMaxPlaylistTracks; i++)
      pl.tracks[i] = seed[p].tracks[i];
  }
}

void build_library(void) {
  g_nArtists = g_nAlbums = g_nGenres = g_nFolders = 0;
  for (int i = 0; i < kNTracks; i++) {
    const FakeTrack &t = kTracks[i];
    g_track_artist[i] = find_or_add_artist(t.artist);
    g_track_album[i] = find_or_add_album(t.album, t.artist, genre_for_album(t.album));
    g_track_genre[i] = find_or_add_genre(genre_for_album(t.album));
    g_fav[i] = (i % 6 == 0) ? 1 : 0;
    if (g_track_artist[i] >= 0) {
      g_artists[g_track_artist[i]].count++;
      g_artists[g_track_artist[i]].duration_ms += (uint32_t)t.seconds * 1000u;
    }
    if (g_track_album[i] >= 0) {
      g_albums[g_track_album[i]].count++;
      g_albums[g_track_album[i]].duration_ms += (uint32_t)t.seconds * 1000u;
    }
    if (g_track_genre[i] >= 0) {
      g_genres[g_track_genre[i]].count++;
      g_genres[g_track_genre[i]].duration_ms += (uint32_t)t.seconds * 1000u;
    }
  }
  // Folder tree: root "Music" (4001) -> one folder per album (4002..).
  FolderData &root = g_folders[g_nFolders++];
  root.id = 4001;
  copy_str(root.name, sizeof(root.name), "Music");
  root.parent = -1;
  root.album_index = -1;
  root.count = kNTracks;
  uint32_t total_ms = 0;
  for (int i = 0; i < kNTracks; i++) total_ms += (uint32_t)kTracks[i].seconds * 1000u;
  root.duration_ms = total_ms;
  for (int a = 0; a < g_nAlbums; a++) {
    FolderData &f = g_folders[g_nFolders++];
    f.id = (uint32_t)(4002 + a);
    copy_str(f.name, sizeof(f.name), g_albums[a].name);
    f.parent = 0;
    f.album_index = a;
    f.count = g_albums[a].count;
    f.duration_ms = g_albums[a].duration_ms;
  }
  static const uint16_t recent_seed[] = {34, 19, 47, 3, 22, 8, 51, 29};
  g_recent_n = (int)(sizeof(recent_seed) / sizeof(recent_seed[0]));
  for (int i = 0; i < g_recent_n; i++) g_recent[i] = recent_seed[i];
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------
void push_event(hui_event_type type, uint32_t id, int32_t value, const char *text) {
  if (g_ev_count >= kMaxEvents) {
    g_ev_head = (g_ev_head + 1) % kMaxEvents;
    g_ev_count--;
  }
  hui_event &ev = g_events[g_ev_tail];
  ev.type = type;
  ev.id = id;
  ev.value = value;
  copy_str(ev.text, sizeof(ev.text), text ? text : "");
  g_ev_tail = (g_ev_tail + 1) % kMaxEvents;
  g_ev_count++;
}

// ---------------------------------------------------------------------------
// Row building
// ---------------------------------------------------------------------------
void row_for_track(int ti, hui_row *out) {
  memset(out, 0, sizeof(*out));
  if (ti < 0 || ti >= kNTracks) return;
  const FakeTrack &t = kTracks[ti];
  out->id = track_id(ti);
  out->kind = HUI_LIB_SONGS;
  out->art = track_art_id(ti);
  out->duration_ms = (uint32_t)t.seconds * 1000u;
  out->count = 0;
  out->track_no = 0;
  out->favorite = g_fav[ti];
  out->missing = 0;
  copy_str(out->title, sizeof(out->title), t.title);
  copy_str(out->subtitle, sizeof(out->subtitle), t.artist);
  out->letter = letter_for(out->title);
}

void row_for_entry(const ListEntry &e, hui_row *out) {
  memset(out, 0, sizeof(*out));
  switch (e.kind) {
    case HUI_LIB_SONGS:
      row_for_track(e.idx, out);
      return;
    case HUI_LIB_ALBUMS: {
      if (e.idx >= g_nAlbums) return;
      const AlbumData &a = g_albums[e.idx];
      out->id = a.id;
      out->kind = HUI_LIB_ALBUMS;
      out->art = a.id;
      out->duration_ms = a.duration_ms;
      out->count = (uint16_t)a.count;
      copy_str(out->title, sizeof(out->title), a.name);
      copy_str(out->subtitle, sizeof(out->subtitle), a.artist);
      out->letter = letter_for(out->title);
      return;
    }
    case HUI_LIB_ARTISTS:
    case HUI_LIB_ALBUM_ARTISTS: {
      if (e.idx >= g_nArtists) return;
      const ArtistData &a = g_artists[e.idx];
      out->id = a.id;
      out->kind = (hui_lib_kind)e.kind;
      out->art = a.id;
      out->duration_ms = a.duration_ms;
      out->count = (uint16_t)a.count;
      copy_str(out->title, sizeof(out->title), a.name);
      out->letter = letter_for(out->title);
      return;
    }
    case HUI_LIB_GENRES: {
      if (e.idx >= g_nGenres) return;
      const GenreData &g = g_genres[e.idx];
      out->id = g.id;
      out->kind = HUI_LIB_GENRES;
      out->art = g.id;
      out->duration_ms = g.duration_ms;
      out->count = (uint16_t)g.count;
      copy_str(out->title, sizeof(out->title), g.name);
      out->letter = letter_for(out->title);
      return;
    }
    case HUI_LIB_FOLDERS: {
      if (e.idx >= g_nFolders) return;
      const FolderData &f = g_folders[e.idx];
      out->id = f.id;
      out->kind = HUI_LIB_FOLDERS;
      out->art = f.album_index >= 0 ? g_albums[f.album_index].id : f.id;
      out->duration_ms = f.duration_ms;
      out->count = (uint16_t)f.count;
      copy_str(out->title, sizeof(out->title), f.name);
      out->letter = letter_for(out->title);
      return;
    }
    case HUI_LIB_PLAYLISTS: {
      if (e.idx >= g_nPlaylists || !g_playlists[e.idx].active) return;
      const PlaylistData &p = g_playlists[e.idx];
      out->id = p.id;
      out->kind = HUI_LIB_PLAYLISTS;
      out->art = p.count > 0 ? track_art_id(p.tracks[0]) : p.id;
      out->count = (uint16_t)p.count;
      uint32_t dur = 0;
      for (int i = 0; i < p.count; i++) {
        int ti = p.tracks[i];
        if (ti >= 0 && ti < kNTracks) dur += (uint32_t)kTracks[ti].seconds * 1000u;
      }
      out->duration_ms = dur;
      copy_str(out->title, sizeof(out->title), p.name);
      copy_str(out->subtitle, sizeof(out->subtitle), p.desc);
      out->letter = letter_for(out->title);
      return;
    }
    default:
      return;
  }
}

void row_title_of(const ListEntry &e, char *buf, size_t cap) {
  hui_row r;
  row_for_entry(e, &r);
  copy_str(buf, cap, r.title);
}

bool entry_matches_search(const ListEntry &e, const char *needle) {
  if (!needle || !needle[0]) return true;
  if (e.kind == HUI_LIB_SONGS) {
    if (e.idx >= kNTracks) return false;
    const FakeTrack &t = kTracks[e.idx];
    return contains_ci(t.title, needle) || contains_ci(t.artist, needle) ||
           contains_ci(t.album, needle);
  }
  if (e.kind == HUI_LIB_FOLDERS) {
    if (e.idx >= g_nFolders) return false;
    return contains_ci(g_folders[e.idx].name, needle);
  }
  hui_row r;
  row_for_entry(e, &r);
  return contains_ci(r.title, needle) || contains_ci(r.subtitle, needle);
}

// Sort a contiguous range of entries by title (or source order for added sorts).
void sort_entries(ListEntry *e, int n, const hui_query &q) {
  if (n < 2) return;
  bool desc = (q.sort == HUI_SORT_NAME_DOWN);
  bool by_added = (q.sort == HUI_SORT_ADDED || q.sort == HUI_SORT_ADDED_DOWN);
  bool added_desc = (q.sort == HUI_SORT_ADDED_DOWN);
  for (int i = 1; i < n; i++) {
    ListEntry key = e[i];
    char kbuf[64];
    row_title_of(key, kbuf, sizeof(kbuf));
    int j = i - 1;
    while (j >= 0) {
      char jbuf[64];
      row_title_of(e[j], jbuf, sizeof(jbuf));
      bool greater;
      if (by_added) {
        bool key_gt = (int)key.idx > (int)e[j].idx;
        greater = added_desc ? !key_gt && key.idx != e[j].idx : key_gt;
      } else {
        int cmp = strcmp(jbuf, kbuf);
        if (cmp == 0) cmp = (int)e[j].idx - (int)key.idx;
        greater = desc ? (cmp < 0) : (cmp > 0);
      }
      if (!greater) break;
      e[j + 1] = e[j];
      j--;
    }
    e[j + 1] = key;
  }
}

void add_entry(ListEntry *out, int *n, int max, uint8_t kind, int idx) {
  if (*n >= max || idx < 0) return;
  out[*n].kind = kind;
  out[*n].idx = (uint16_t)idx;
  (*n)++;
}

void add_tracks_matching(ListEntry *out, int *n, int max, int (*pred)(int, uint32_t), uint32_t arg) {
  for (int i = 0; i < kNTracks; i++)
    if (!pred || pred(i, arg)) add_entry(out, n, max, HUI_LIB_SONGS, i);
}

int pred_album(int i, uint32_t id) { return (uint32_t)(g_track_album[i] >= 0 ? 1001 + g_track_album[i] : 0) == id; }
int pred_artist(int i, uint32_t id) { return (uint32_t)(g_track_artist[i] >= 0 ? 2001 + g_track_artist[i] : 0) == id; }
int pred_genre(int i, uint32_t id) { return (uint32_t)(g_track_genre[i] >= 0 ? 3001 + g_track_genre[i] : 0) == id; }

void collect_folder_tracks(int fi, ListEntry *out, int *n, int max) {
  if (fi < 0 || fi >= g_nFolders) return;
  const FolderData &f = g_folders[fi];
  if (f.album_index >= 0) {
    for (int i = 0; i < kNTracks; i++)
      if (g_track_album[i] == f.album_index) add_entry(out, n, max, HUI_LIB_SONGS, i);
    return;
  }
  for (int c = 0; c < g_nFolders; c++)
    if (g_folders[c].parent == fi) collect_folder_tracks(c, out, n, max);
}

int build_query(const hui_query &q, ListEntry *out, int max) {
  int n = 0;
  const char *search = q.search;
  switch (q.kind) {
    case HUI_LIB_SONGS: {
      if (q.parent != 0) {
        if (q.parent_kind == HUI_LIB_ALBUMS) add_tracks_matching(out, &n, max, pred_album, q.parent);
        else if (q.parent_kind == HUI_LIB_ARTISTS || q.parent_kind == HUI_LIB_ALBUM_ARTISTS)
          add_tracks_matching(out, &n, max, pred_artist, q.parent);
        else if (q.parent_kind == HUI_LIB_GENRES) add_tracks_matching(out, &n, max, pred_genre, q.parent);
        else if (q.parent_kind == HUI_LIB_PLAYLISTS) {
          int pi = playlist_index(q.parent);
          if (pi >= 0)
            for (int i = 0; i < g_playlists[pi].count; i++)
              add_entry(out, &n, max, HUI_LIB_SONGS, g_playlists[pi].tracks[i]);
        } else if (q.parent_kind == HUI_LIB_FOLDERS) {
          int fi = folder_index(q.parent);
          collect_folder_tracks(fi, out, &n, max);
        }
      } else {
        for (int i = 0; i < kNTracks; i++) add_entry(out, &n, max, HUI_LIB_SONGS, i);
      }
      if (q.parent != 0 && (q.parent_kind == HUI_LIB_PLAYLISTS || q.parent_kind == HUI_LIB_FOLDERS)) {
        // preserve playlist/folder song order
      } else {
        sort_entries(out, n, q);
      }
      break;
    }
    case HUI_LIB_ALBUMS: {
      for (int a = 0; a < g_nAlbums; a++) {
        bool ok = true;
        if (q.parent != 0) {
          int ai = -1;
          if (q.parent_kind == HUI_LIB_ARTISTS || q.parent_kind == HUI_LIB_ALBUM_ARTISTS) ai = artist_index(q.parent);
          else if (q.parent_kind == HUI_LIB_GENRES) {
            int gi = genre_index(q.parent);
            if (gi < 0 || strcmp(g_albums[a].genre, g_genres[gi].name) != 0) ok = false;
          }
          if (ai >= 0) {
            int ta = -1;
            for (int i = 0; i < kNTracks; i++)
              if (g_track_album[i] == a) { ta = g_track_artist[i]; break; }
            if (ta != ai) ok = false;
          }
        }
        if (ok) add_entry(out, &n, max, HUI_LIB_ALBUMS, a);
      }
      sort_entries(out, n, q);
      break;
    }
    case HUI_LIB_ARTISTS:
    case HUI_LIB_ALBUM_ARTISTS: {
      for (int a = 0; a < g_nArtists; a++) add_entry(out, &n, max, (uint8_t)q.kind, a);
      sort_entries(out, n, q);
      break;
    }
    case HUI_LIB_GENRES: {
      for (int g = 0; g < g_nGenres; g++) add_entry(out, &n, max, HUI_LIB_GENRES, g);
      sort_entries(out, n, q);
      break;
    }
    case HUI_LIB_FOLDERS: {
      int folder = (q.parent == 0) ? -2 : folder_index(q.parent);
      if (q.parent == 0) {
        for (int f = 0; f < g_nFolders; f++)
          if (g_folders[f].parent == -1) add_entry(out, &n, max, HUI_LIB_FOLDERS, f);
        sort_entries(out, n, q);
      } else if (folder >= 0) {
        int start = n;
        for (int f = 0; f < g_nFolders; f++)
          if (g_folders[f].parent == folder) add_entry(out, &n, max, HUI_LIB_FOLDERS, f);
        sort_entries(out + start, n - start, q);
        int song_start = n;
        if (g_folders[folder].album_index >= 0) {
          int album = g_folders[folder].album_index;
          for (int i = 0; i < kNTracks; i++)
            if (g_track_album[i] == album) add_entry(out, &n, max, HUI_LIB_SONGS, i);
        }
        sort_entries(out + song_start, n - song_start, q);
      }
      break;
    }
    case HUI_LIB_PLAYLISTS: {
      for (int p = 0; p < g_nPlaylists; p++)
        if (g_playlists[p].active) add_entry(out, &n, max, HUI_LIB_PLAYLISTS, p);
      sort_entries(out, n, q);
      break;
    }
    case HUI_LIB_FAVORITES: {
      for (int i = 0; i < kNTracks; i++)
        if (g_fav[i]) add_entry(out, &n, max, HUI_LIB_SONGS, i);
      sort_entries(out, n, q);
      break;
    }
    case HUI_LIB_RECENT_PLAYED: {
      for (int i = 0; i < g_recent_n; i++) add_entry(out, &n, max, HUI_LIB_SONGS, g_recent[i]);
      break;  // newest first, order is meaningful
    }
    case HUI_LIB_RECENT_ADDED: {
      for (int i = kNTracks - 1; i >= 0; i--) add_entry(out, &n, max, HUI_LIB_SONGS, i);
      break;  // newest first
    }
    default:
      break;  // COMPOSERS, FORMATS, RADIO: empty in fake
  }
  if (search && search[0]) {
    int w = 0;
    for (int i = 0; i < n; i++)
      if (entry_matches_search(out[i], search)) out[w++] = out[i];
    n = w;
  }
  return n;
}

// ---------------------------------------------------------------------------
// Settings helpers
// ---------------------------------------------------------------------------
void copy_preset_to_bands(int preset) {
  if (preset < 0 || preset >= 10) return;
  for (int b = 0; b < HUI_EQ_BANDS; b++)
    g_setting[HUI_SET_EQ_B0 + b] = kEqPresets[preset][b];
}

int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

int sleep_minutes_for_choice(int idx) {
  if (idx < 0 || idx > 5) return 0;
  return (int)g_sleep_choice_to_min[idx];
}

int sleep_choice_for_minutes(int minutes) {
  for (int i = 0; i < 6; i++)
    if ((int)g_sleep_choice_to_min[i] == minutes) return i;
  return 0;
}

void apply_sleep_choice(int idx, bool emit) {
  int minutes = sleep_minutes_for_choice(idx);
  g_setting[HUI_SET_SLEEP_TIMER] = idx;
  if (minutes <= 0) {
    g_sleep_left_s = -1;
    g_sleep_acc_ms = 0;
  } else {
    g_sleep_left_s = minutes * 60;
    g_sleep_acc_ms = 0;
  }
  if (emit) push_event(HUI_EV_SETTING, 0, HUI_SET_SLEEP_TIMER, "");
}

// ---------------------------------------------------------------------------
// Library/queue helpers
// ---------------------------------------------------------------------------
int collect_tracks(hui_lib_kind kind, uint32_t id, uint32_t *ids, int max) {
  int n = 0;
  auto add_id = [&](uint32_t v) {
    if (n < max) ids[n++] = v;
  };
  switch (kind) {
    case HUI_LIB_SONGS: {
      if (track_index(id) >= 0) add_id(id);
      break;
    }
    case HUI_LIB_ALBUMS: {
      int ai = album_index(id);
      if (ai >= 0)
        for (int i = 0; i < kNTracks; i++)
          if (g_track_album[i] == ai) add_id(track_id(i));
      break;
    }
    case HUI_LIB_ARTISTS:
    case HUI_LIB_ALBUM_ARTISTS: {
      int ai = artist_index(id);
      if (ai >= 0)
        for (int i = 0; i < kNTracks; i++)
          if (g_track_artist[i] == ai) add_id(track_id(i));
      break;
    }
    case HUI_LIB_GENRES: {
      int gi = genre_index(id);
      if (gi >= 0)
        for (int i = 0; i < kNTracks; i++)
          if (g_track_genre[i] == gi) add_id(track_id(i));
      break;
    }
    case HUI_LIB_FOLDERS: {
      int fi = folder_index(id);
      if (fi >= 0) {
        ListEntry tmp[kMaxListRows];
        int tn = 0;
        collect_folder_tracks(fi, tmp, &tn, kMaxListRows);
        for (int i = 0; i < tn; i++) add_id(track_id(tmp[i].idx));
      }
      break;
    }
    case HUI_LIB_PLAYLISTS: {
      int pi = playlist_index(id);
      if (pi >= 0)
        for (int i = 0; i < g_playlists[pi].count; i++) add_id(track_id(g_playlists[pi].tracks[i]));
      break;
    }
    case HUI_LIB_FAVORITES: {
      for (int i = 0; i < kNTracks; i++)
        if (g_fav[i]) add_id(track_id(i));
      break;
    }
    case HUI_LIB_RECENT_PLAYED: {
      for (int i = 0; i < g_recent_n; i++) add_id(track_id(g_recent[i]));
      break;
    }
    case HUI_LIB_RECENT_ADDED: {
      for (int i = kNTracks - 1; i >= 0; i--) add_id(track_id(i));
      break;
    }
    default:
      break;
  }
  return n;
}

void update_recent(uint32_t id) {
  int pos = -1;
  for (int i = 0; i < g_recent_n; i++)
    if (track_id(g_recent[i]) == id) { pos = i; break; }
  int limit = g_recent_n;
  if (limit < kMaxRecent) g_recent_n++;
  int top = (pos >= 0) ? pos : limit;
  if (top > kMaxRecent - 1) top = kMaxRecent - 1;
  for (int i = top; i > 0; i--) g_recent[i] = g_recent[i - 1];
  g_recent[0] = track_index(id);
}

int32_t current_duration_ms(void) {
  if (g_queue_index < 0 || g_queue_index >= g_queue_n) return -1;
  int ti = track_index(g_queue[g_queue_index]);
  if (ti < 0) return -1;
  return (int32_t)kTracks[ti].seconds * 1000;
}

void start_current_track(int qidx, bool queue_changed) {
  g_queue_index = qidx;
  g_state = HUI_ENG_PLAYING;
  g_pos_ms = 0;
  uint32_t id = (qidx >= 0 && qidx < g_queue_n) ? g_queue[qidx] : 0;
  if (id) update_recent(id);
  push_event(HUI_EV_TRACK, id, qidx, "");
  push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
  if (queue_changed) push_event(HUI_EV_QUEUE, 0, g_queue_n, "");
}

void start_queue(const uint32_t *ids, int n, int start, int shuffle) {
  if (n <= 0) {
    g_queue_n = 0;
    g_queue_index = -1;
    g_state = HUI_ENG_STOPPED;
    g_pos_ms = 0;
    push_event(HUI_EV_QUEUE, 0, 0, "");
    push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
    return;
  }
  if (n > kMaxQueue) n = kMaxQueue;
  for (int i = 0; i < n; i++) g_queue[i] = ids[i];
  g_queue_n = n;
  if (start < 0 || start >= n) start = 0;
  if (shuffle && n > 1) {
    for (int i = n - 1; i > 0; i--) {
      int j = (int)(lcg_next() % (uint32_t)(i + 1));
      uint32_t tmp = g_queue[i];
      g_queue[i] = g_queue[j];
      g_queue[j] = tmp;
    }
    // Keep the tapped song as the one now playing.
    for (int i = 0; i < n; i++) {
      if (g_queue[i] == ids[start]) {
        uint32_t tmp = g_queue[0];
        g_queue[0] = g_queue[i];
        g_queue[i] = tmp;
        start = 0;
        break;
      }
    }
  }
  start_current_track(start, true);
}

// ---------------------------------------------------------------------------
// Settings implementation helpers
// ---------------------------------------------------------------------------
void init_settings(void) {
  for (int i = 0; i < HUI_SET_COUNT; i++) g_setting[i] = kDefs[i].def;
  g_volume = 60;
  g_sleep_left_s = -1;
  g_sleep_acc_ms = 0;
}

void reset_all(void) {
  build_library();
  init_playlists();
  init_settings();
  memset(g_lists, 0, sizeof(g_lists));
  g_queue_n = 0;
  g_queue_index = -1;
  g_state = HUI_ENG_STOPPED;
  g_pos_ms = 0;
  g_shuffle_seed = 1;
  g_scan.running = 0;
  g_scan.files = g_scan.tracks = g_scan.failed = 0;
  copy_str(g_scan.folder, sizeof(g_scan.folder), "");
  g_scan_acc_ms = 0;
  g_ev_head = g_ev_tail = g_ev_count = 0;
  g_uptime_ms = 0;
  g_frame_count = 0;
  g_clock_unix = 0;
  g_clock_set = 0;
  g_lyric_count = 0;
  g_lyric_track = 0;
  g_art64_id = g_art120_id = g_art240_id = g_art360_id = 0;
}

uint16_t rgb565(int r, int g, int b) {
  if (r < 0) r = 0;
  if (r > 255) r = 255;
  if (g < 0) g = 0;
  if (g > 255) g = 255;
  if (b < 0) b = 0;
  if (b > 255) b = 255;
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

void fill_art(uint16_t *buf, int px, uint32_t art) {
  int r = (int)((art * 73u) & 255u);
  int g = (int)((art * 151u + 64u) & 255u);
  int b = (int)((art * 199u + 128u) & 255u);
  uint16_t bright = rgb565((r + 255) / 2, (g + 255) / 2, (b + 255) / 2);
  uint16_t dark = rgb565(r / 3 + 16, g / 3 + 16, b / 3 + 16);
  uint16_t accent = rgb565(255 - r / 2, 255 - g / 2, 255 - b / 2);
  int half = px / 2;
  int rad = px / 4;
  int band = px / 12;
  if (band < 1) band = 1;
  for (int y = 0; y < px; y++) {
    for (int x = 0; x < px; x++) {
      int dx = x - half, dy = y - half;
      bool disc = (dx * dx + dy * dy) < (rad * rad);
      bool stripe = ((x + y) / band) & 1;
      uint16_t c = disc ? accent : (stripe ? bright : dark);
      if (x < 2 || y < 2 || x >= px - 2 || y >= px - 2) c = bright;
      buf[y * px + x] = c;
    }
  }
}

const uint16_t *fake_art(uint32_t art, int px) {
  if (!art) return nullptr;
  switch (px) {
    case 64:
      if (g_art64_id != art) { fill_art(g_art64, 64, art); g_art64_id = art; }
      return g_art64;
    case 120:
      if (g_art120_id != art) { fill_art(g_art120, 120, art); g_art120_id = art; }
      return g_art120;
    case 240:
      if (g_art240_id != art) { fill_art(g_art240, 240, art); g_art240_id = art; }
      return g_art240;
    case 360:
      if (g_art360_id != art) { fill_art(g_art360, 360, art); g_art360_id = art; }
      return g_art360;
    default:
      return nullptr;
  }
}

void build_lyrics(uint32_t track, int ti) {
  static const char *const kLines[kMaxLyrics] = {
      "Morning opens over %s",
      "I hear %s in the quiet",
      "Every road leads back to %s",
      "Hold the light, %s is calling",
      "Softly now, %s in the air",
      "We were young beside the %s",
      "Turn the page, %s is over",
      "And the night keeps %s close",
  };
  const FakeTrack &t = kTracks[ti];
  g_lyric_track = track;
  g_lyric_count = kMaxLyrics;
  for (int i = 0; i < kMaxLyrics; i++) {
    g_lyric_ms[i] = (int64_t)i * 12000;
    snprintf(g_lyric_text[i], sizeof(g_lyric_text[i]), kLines[i], t.title);
  }
}

}  // namespace

// ===========================================================================
// Public API
// ===========================================================================
extern "C" {

void hui_init(void) { reset_all(); }
void hui_shutdown(void) {
  memset(g_lists, 0, sizeof(g_lists));
  g_ev_head = g_ev_tail = g_ev_count = 0;
  g_queue_n = 0;
  g_queue_index = -1;
  g_state = HUI_ENG_STOPPED;
  g_pos_ms = 0;
  g_lyric_count = 0;
  g_lyric_track = 0;
}

void hui_tick(uint32_t dt_ms) {
  g_uptime_ms += dt_ms;
  g_frame_count++;

  if (g_state == HUI_ENG_PLAYING) {
    int64_t dur = current_duration_ms();
    g_pos_ms += (int64_t)dt_ms;
    if (dur > 0 && g_pos_ms >= dur) {
      int rep = (int)g_setting[HUI_SET_REPEAT];
      if (rep == (int)HUI_REPEAT_ONE) {
        g_pos_ms = 0;
      } else if (g_queue_index + 1 < g_queue_n) {
        start_current_track(g_queue_index + 1, false);
      } else if (rep == (int)HUI_REPEAT_ALL) {
        start_current_track(0, false);
      } else {
        g_pos_ms = dur;
        g_state = HUI_ENG_STOPPED;
        push_event(HUI_EV_QUEUE_END, 0, 0, "");
        push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
      }
    }
  }

  if (g_sleep_left_s > 0) {
    g_sleep_acc_ms += (int)dt_ms;
    while (g_sleep_acc_ms >= 1000 && g_sleep_left_s > 0) {
      g_sleep_acc_ms -= 1000;
      g_sleep_left_s--;
    }
    if (g_sleep_left_s <= 0) {
      g_sleep_left_s = -1;
      g_sleep_acc_ms = 0;
      if (g_state == HUI_ENG_PLAYING) {
        g_state = HUI_ENG_PAUSED;
        push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
      }
      push_event(HUI_EV_SLEEP_DUE, 0, 0, "");
    }
  }

  if (g_scan.running) {
    g_scan_acc_ms += (int)dt_ms;
    while (g_scan_acc_ms >= 100) {
      g_scan_acc_ms -= 100;
      g_scan.files += 16;
      if (g_scan.files >= (uint32_t)(kNTracks + 4)) {
        g_scan.files = (uint32_t)(kNTracks + 4);
        g_scan.tracks = (uint32_t)kNTracks;
        g_scan.running = 0;
        push_event(HUI_EV_SCAN, 0, 0, "");
        push_event(HUI_EV_LIBRARY, 0, 0, "");
        break;
      }
      g_scan.tracks = g_scan.files > (uint32_t)kNTracks ? (uint32_t)kNTracks : g_scan.files;
      push_event(HUI_EV_SCAN, 0, 0, "");
    }
  }
}

int hui_poll_event(hui_event *out) {
  if (!out || g_ev_count <= 0) return 0;
  *out = g_events[g_ev_head];
  g_ev_head = (g_ev_head + 1) % kMaxEvents;
  g_ev_count--;
  return 1;
}

// ---- playback -------------------------------------------------------------
void hui_get_playback(hui_playback *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->state = g_state;
  out->index = g_queue_index;
  out->count = g_queue_n;
  out->position_ms = g_pos_ms;
  out->duration_ms = current_duration_ms();
  out->volume = g_volume;
  out->volume_fixed = 0;
  out->shuffle = (uint8_t)(g_setting[HUI_SET_SHUFFLE] != 0);
  out->repeat = (hui_repeat)g_setting[HUI_SET_REPEAT];
  out->port = HUI_PORT_HEADPHONE;
  out->track_id = (g_queue_index >= 0 && g_queue_index < g_queue_n) ? g_queue[g_queue_index] : 0;
  int ti = track_index(out->track_id);
  if (ti >= 0) {
    out->codec = HUI_CODEC_FLAC;
    out->file_rate = 44100;
    out->out_rate = 44100;
    out->file_bits = 16;
    out->file_channels = 2;
    out->bit_perfect = 1;
    out->dsp_bypassed = 0;
  }
  out->out = HUI_OUT_PCM;
  out->live = HUI_LIVE_NONE;
  out->underruns = 0;
}

int hui_get_track(uint32_t id, hui_track *out) {
  if (!out) return HUI_ERR_ARG;
  memset(out, 0, sizeof(*out));
  int ti = track_index(id);
  if (ti < 0) return HUI_ERR_NOENT;
  const FakeTrack &t = kTracks[ti];
  out->id = id;
  int ai = g_track_artist[ti];
  int bi = g_track_album[ti];
  out->artist_id = ai >= 0 ? g_artists[ai].id : 0;
  out->album_id = bi >= 0 ? g_albums[bi].id : 0;
  out->art = track_art_id(ti);
  copy_str(out->title, sizeof(out->title), t.title);
  copy_str(out->artist, sizeof(out->artist), t.artist);
  copy_str(out->album, sizeof(out->album), t.album);
  copy_str(out->album_artist, sizeof(out->album_artist), t.artist);
  copy_str(out->genre, sizeof(out->genre), genre_for_album(t.album));
  out->composer[0] = 0;
  out->year = (uint16_t)(2015 + (ti % 9));
  out->track_no = (uint16_t)((ti % 10) + 1);
  out->disc_no = 1;
  out->codec = HUI_CODEC_FLAC;
  out->bitrate = 902;
  out->duration_ms = (uint32_t)t.seconds * 1000u;
  out->file_rate = 44100;
  out->file_bits = 16;
  out->file_channels = 2;
  out->file_size = (uint64_t)t.seconds * 180000ull;
  out->favorite = g_fav[ti];
  out->has_lyrics = (ti % 5 == 0) ? 1 : 0;
  out->rg_track_cdb = 0;
  out->rg_album_cdb = 0;
  out->rg_track_peak = 4096;
  out->rg_album_peak = 4096;
  snprintf(out->path, sizeof(out->path), "/Music/%s/%s.flac", t.album, t.title);
  return HUI_OK;
}

int hui_play(void) {
  if (g_state == HUI_ENG_PAUSED) {
    g_state = HUI_ENG_PLAYING;
    push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
    return HUI_OK;
  }
  if (g_state == HUI_ENG_PLAYING) return HUI_OK;
  if (g_queue_n <= 0) {
    uint32_t ids[kNTracks];
    for (int i = 0; i < kNTracks; i++) ids[i] = track_id(i);
    start_queue(ids, kNTracks, 0, 0);
    return HUI_OK;
  }
  if (g_queue_index < 0 || g_queue_index >= g_queue_n) g_queue_index = 0;
  if (current_duration_ms() > 0 && g_pos_ms >= current_duration_ms()) g_pos_ms = 0;
  g_state = HUI_ENG_PLAYING;
  push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
  return HUI_OK;
}

int hui_pause(void) {
  if (g_state == HUI_ENG_PLAYING) {
    g_state = HUI_ENG_PAUSED;
    push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
  }
  return HUI_OK;
}

int hui_toggle(void) {
  if (g_state == HUI_ENG_PLAYING) return hui_pause();
  return hui_play();
}

int hui_stop(void) {
  g_state = HUI_ENG_STOPPED;
  g_pos_ms = 0;
  push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
  return HUI_OK;
}

int hui_next(void) {
  if (g_queue_n <= 0) return HUI_ERR_STATE;
  int next = g_queue_index + 1;
  if (next >= g_queue_n) {
    if ((int)g_setting[HUI_SET_REPEAT] == (int)HUI_REPEAT_ALL) next = 0;
    else {
      g_state = HUI_ENG_STOPPED;
      g_pos_ms = current_duration_ms() > 0 ? current_duration_ms() : 0;
      push_event(HUI_EV_QUEUE_END, 0, 0, "");
      push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
      return HUI_OK;
    }
  }
  start_current_track(next, false);
  return HUI_OK;
}

int hui_prev(void) {
  if (g_queue_n <= 0) return HUI_ERR_STATE;
  if (g_pos_ms > 3000) {
    g_pos_ms = 0;
    return HUI_OK;
  }
  int prev = g_queue_index - 1;
  if (prev < 0) {
    if ((int)g_setting[HUI_SET_REPEAT] == (int)HUI_REPEAT_ALL) prev = g_queue_n - 1;
    else prev = 0;
  }
  start_current_track(prev, false);
  return HUI_OK;
}

int hui_seek(int64_t ms) {
  int32_t dur = current_duration_ms();
  if (ms < 0) ms = 0;
  if (dur > 0 && ms > dur) ms = dur;
  g_pos_ms = ms;
  return HUI_OK;
}

int hui_set_volume(int percent) {
  int maxv = (int)g_setting[HUI_SET_VOLUME_MAX];
  if (percent < 0) percent = 0;
  if (percent > maxv) percent = maxv;
  uint8_t v = (uint8_t)percent;
  if (v != g_volume) {
    g_volume = v;
    push_event(HUI_EV_VOLUME, 0, (int32_t)g_volume, "");
  }
  return HUI_OK;
}

int hui_set_shuffle(int on) {
  g_setting[HUI_SET_SHUFFLE] = on ? 1 : 0;
  push_event(HUI_EV_SETTING, 0, HUI_SET_SHUFFLE, "");
  return HUI_OK;
}

int hui_set_repeat(hui_repeat r) {
  if ((int)r < 0 || (int)r > 2) return HUI_ERR_ARG;
  g_setting[HUI_SET_REPEAT] = (int32_t)r;
  push_event(HUI_EV_SETTING, 0, HUI_SET_REPEAT, "");
  return HUI_OK;
}

// ---- library play and queue ----------------------------------------------
int hui_play_list(uint32_t list, int row, int shuffle) {
  if (list == 0 || list > (uint32_t)kMaxLists || !g_lists[list - 1].used) return HUI_ERR_ARG;
  ListSlot &slot = g_lists[list - 1];
  if (row < 0 || row >= slot.count) return HUI_ERR_ARG;
  const ListEntry entry = slot.entries[row];
  uint32_t ids[kMaxQueue];
  int n = 0;
  int start = 0;
  if (entry.kind == HUI_LIB_SONGS) {
    // Flatten every row of the list; start at the tapped song.
    uint32_t wanted = track_id(entry.idx);
    for (int r = 0; r < slot.count && n < kMaxQueue; r++) {
      const ListEntry &e = slot.entries[r];
      if (e.kind == HUI_LIB_SONGS) {
        if (n < kMaxQueue) ids[n++] = track_id(e.idx);
      } else {
        hui_row rr;
        row_for_entry(e, &rr);
        uint32_t tmp[32];
        int tn = collect_tracks((hui_lib_kind)e.kind, rr.id, tmp, 32);
        for (int k = 0; k < tn && n < kMaxQueue; k++) ids[n++] = tmp[k];
      }
    }
    for (int i = 0; i < n; i++)
      if (ids[i] == wanted) { start = i; break; }
  } else {
    hui_row rr;
    row_for_entry(entry, &rr);
    n = collect_tracks((hui_lib_kind)entry.kind, rr.id, ids, kMaxQueue);
  }
  if (n <= 0) return HUI_ERR_NOENT;
  start_queue(ids, n, start, shuffle);
  return HUI_OK;
}

int hui_play_item(hui_lib_kind kind, uint32_t id, int shuffle) {
  uint32_t ids[kMaxQueue];
  int n = collect_tracks(kind, id, ids, kMaxQueue);
  if (n <= 0) return HUI_ERR_NOENT;
  start_queue(ids, n, 0, shuffle);
  return HUI_OK;
}

int hui_enqueue(hui_lib_kind kind, uint32_t id, int where) {
  uint32_t ids[kMaxQueue];
  int n = collect_tracks(kind, id, ids, kMaxQueue);
  if (n <= 0) return HUI_ERR_NOENT;
  int at;
  if (where == HUI_QUEUE_LAST) at = g_queue_n;
  else if (where == HUI_QUEUE_NEXT) at = (g_queue_index >= 0 ? g_queue_index + 1 : g_queue_n);
  else return HUI_ERR_ARG;
  if (at < 0) at = 0;
  if (at > g_queue_n) at = g_queue_n;
  if (g_queue_n + n > kMaxQueue) return HUI_ERR_NOMEM;
  for (int i = g_queue_n - 1; i >= at; i--) g_queue[i + n] = g_queue[i];
  for (int i = 0; i < n; i++) g_queue[at + i] = ids[i];
  g_queue_n += n;
  if (g_queue_index >= 0 && at <= g_queue_index) g_queue_index += n;
  push_event(HUI_EV_QUEUE, 0, g_queue_n, "");
  return HUI_OK;
}

int hui_queue_rows(int first, int n, hui_row *out) {
  if (!out || n <= 0) return 0;
  int copied = 0;
  for (int i = 0; i < n; i++) {
    int qi = first + i;
    if (qi < 0 || qi >= g_queue_n) break;
    int ti = track_index(g_queue[qi]);
    row_for_track(ti, &out[copied++]);
  }
  return copied;
}

int hui_queue_jump(int index) {
  if (index < 0 || index >= g_queue_n) return HUI_ERR_ARG;
  start_current_track(index, false);
  push_event(HUI_EV_QUEUE, 0, g_queue_n, "");
  return HUI_OK;
}

int hui_queue_move(int from, int to) {
  if (from < 0 || from >= g_queue_n || to < 0 || to >= g_queue_n) return HUI_ERR_ARG;
  uint32_t id = g_queue[from];
  uint32_t cur = (g_queue_index >= 0 && g_queue_index < g_queue_n) ? g_queue[g_queue_index] : 0;
  if (from < to) {
    for (int i = from; i < to; i++) g_queue[i] = g_queue[i + 1];
  } else {
    for (int i = from; i > to; i--) g_queue[i] = g_queue[i - 1];
  }
  g_queue[to] = id;
  if (cur) {
    for (int i = 0; i < g_queue_n; i++)
      if (g_queue[i] == cur) { g_queue_index = i; break; }
  }
  push_event(HUI_EV_QUEUE, 0, g_queue_n, "");
  return HUI_OK;
}

int hui_queue_remove(int index) {
  if (index < 0 || index >= g_queue_n) return HUI_ERR_ARG;
  for (int i = index; i < g_queue_n - 1; i++) g_queue[i] = g_queue[i + 1];
  g_queue_n--;
  if (g_queue_n <= 0) {
    g_queue_index = -1;
    g_state = HUI_ENG_STOPPED;
    g_pos_ms = 0;
    push_event(HUI_EV_QUEUE, 0, 0, "");
    push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
    return HUI_OK;
  }
  if (index < g_queue_index) g_queue_index--;
  else if (index == g_queue_index) {
    if (g_queue_index >= g_queue_n) g_queue_index = g_queue_n - 1;
    start_current_track(g_queue_index, false);
  }
  push_event(HUI_EV_QUEUE, 0, g_queue_n, "");
  return HUI_OK;
}

int hui_queue_clear(void) {
  g_queue_n = 0;
  g_queue_index = -1;
  g_state = HUI_ENG_STOPPED;
  g_pos_ms = 0;
  push_event(HUI_EV_QUEUE, 0, 0, "");
  push_event(HUI_EV_STATE, 0, (int32_t)g_state, "");
  return HUI_OK;
}

// ---- lists ----------------------------------------------------------------
uint32_t hui_list_open(const hui_query *q) {
  if (!q) return 0;
  int slot = -1;
  for (int i = 0; i < kMaxLists; i++)
    if (!g_lists[i].used) { slot = i; break; }
  if (slot < 0) return 0;
  ListSlot &s = g_lists[slot];
  memset(&s, 0, sizeof(s));
  s.used = 1;
  s.q = *q;
  s.q.search[sizeof(s.q.search) - 1] = 0;
  s.count = build_query(s.q, s.entries, kMaxListRows);
  uint32_t handle = (uint32_t)(slot + 1);
  push_event(HUI_EV_LIST, handle, s.count, "");
  return handle;
}

int hui_list_count(uint32_t list) {
  if (list == 0 || list > (uint32_t)kMaxLists || !g_lists[list - 1].used) return 0;
  return g_lists[list - 1].count;
}

int hui_list_rows(uint32_t list, int first, int n, hui_row *out) {
  if (!out || n <= 0) return 0;
  if (list == 0 || list > (uint32_t)kMaxLists || !g_lists[list - 1].used) return 0;
  const ListSlot &s = g_lists[list - 1];
  if (first < 0) return 0;
  int copied = 0;
  for (int i = 0; i < n; i++) {
    int row = first + i;
    if (row < 0 || row >= s.count) break;
    row_for_entry(s.entries[row], &out[copied++]);
  }
  return copied;
}

int hui_list_letter(uint32_t list, uint8_t letter) {
  if (list == 0 || list > (uint32_t)kMaxLists || !g_lists[list - 1].used) return -1;
  const ListSlot &s = g_lists[list - 1];
  char c = (char)letter;
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  uint8_t want = (c >= 'A' && c <= 'Z') ? (uint8_t)c : (uint8_t)'#';
  for (int i = 0; i < s.count; i++) {
    hui_row r;
    row_for_entry(s.entries[i], &r);
    if (r.letter == want) return i;
  }
  return -1;
}

void hui_list_close(uint32_t list) {
  if (list == 0 || list > (uint32_t)kMaxLists) return;
  memset(&g_lists[list - 1], 0, sizeof(g_lists[list - 1]));
}

// ---- art ------------------------------------------------------------------
const uint16_t *hui_art(uint32_t art, int px) { return fake_art(art, px); }

// ---- lyrics ---------------------------------------------------------------
int hui_lyrics_load(uint32_t track) {
  int ti = track_index(track);
  if (ti < 0) {
    g_lyric_count = 0;
    g_lyric_track = 0;
    push_event(HUI_EV_LYRICS, track, HUI_ERR_NOENT, "");
    return HUI_ERR_NOENT;
  }
  build_lyrics(track, ti);
  push_event(HUI_EV_LYRICS, track, g_lyric_count, "");
  return HUI_OK;
}

int hui_lyrics_line(int i, int64_t *ms, char *text, size_t size) {
  if (!text || size == 0 || i < 0) return HUI_ERR_ARG;
  if (i >= g_lyric_count) return HUI_ERR_NOENT;
  if (ms) *ms = g_lyric_ms[i];
  copy_str(text, size, g_lyric_text[i]);
  return HUI_OK;
}

int hui_lyrics_count(void) { return g_lyric_count; }

// ---- library changes ------------------------------------------------------
int hui_scan(int force) {
  (void)force;
  if (g_scan.running) return HUI_OK;
  g_scan.running = 1;
  g_scan.files = 0;
  g_scan.tracks = 0;
  g_scan.failed = 0;
  copy_str(g_scan.folder, sizeof(g_scan.folder), "/Music");
  g_scan_acc_ms = 0;
  push_event(HUI_EV_SCAN, 0, 0, "");
  return HUI_OK;
}

int hui_scan_cancel(void) {
  if (g_scan.running) {
    g_scan.running = 0;
    push_event(HUI_EV_SCAN, 0, 0, "");
  }
  return HUI_OK;
}

void hui_get_scan_status(hui_scan_status *out) {
  if (!out) return;
  *out = g_scan;
}

int hui_set_favorite(uint32_t track, int on) {
  int ti = track_index(track);
  if (ti < 0) return HUI_ERR_NOENT;
  uint8_t v = on ? 1 : 0;
  if (g_fav[ti] != v) {
    g_fav[ti] = v;
    push_event(HUI_EV_LIBRARY, 0, 0, "");
  }
  return HUI_OK;
}

int hui_playlist_new(const char *name) {
  int slot = -1;
  for (int i = 0; i < kMaxPlaylists; i++)
    if (!g_playlists[i].active) { slot = i; break; }
  if (slot < 0 && g_nPlaylists < kMaxPlaylists) slot = g_nPlaylists++;
  if (slot < 0) return 0;
  if (slot >= g_nPlaylists) g_nPlaylists = slot + 1;
  PlaylistData &p = g_playlists[slot];
  memset(&p, 0, sizeof(p));
  p.id = g_next_playlist_id++;
  p.active = 1;
  copy_str(p.name, sizeof(p.name), (name && name[0]) ? name : "Playlist");
  p.count = 0;
  push_event(HUI_EV_LIBRARY, p.id, 0, "");
  return (int)p.id;
}

int hui_playlist_rename(uint32_t playlist, const char *name) {
  int pi = playlist_index(playlist);
  if (pi < 0) return HUI_ERR_NOENT;
  if (!name) return HUI_ERR_ARG;
  copy_str(g_playlists[pi].name, sizeof(g_playlists[pi].name), name);
  push_event(HUI_EV_LIBRARY, playlist, 0, "");
  return HUI_OK;
}

int hui_playlist_delete(uint32_t playlist) {
  int pi = playlist_index(playlist);
  if (pi < 0) return HUI_ERR_NOENT;
  g_playlists[pi].active = 0;
  push_event(HUI_EV_LIBRARY, 0, 0, "");
  return HUI_OK;
}

int hui_playlist_add(uint32_t playlist, hui_lib_kind kind, uint32_t id) {
  int pi = playlist_index(playlist);
  if (pi < 0) return HUI_ERR_NOENT;
  uint32_t ids[kMaxQueue];
  int n = collect_tracks(kind, id, ids, kMaxQueue);
  if (n <= 0) return HUI_ERR_NOENT;
  PlaylistData &p = g_playlists[pi];
  for (int i = 0; i < n; i++) {
    if (p.count >= kMaxPlaylistTracks) return HUI_ERR_NOSPC;
    int ti = track_index(ids[i]);
    if (ti >= 0) p.tracks[p.count++] = (uint16_t)ti;
  }
  push_event(HUI_EV_LIBRARY, playlist, 0, "");
  return HUI_OK;
}

int hui_playlist_remove(uint32_t playlist, int index) {
  int pi = playlist_index(playlist);
  if (pi < 0) return HUI_ERR_NOENT;
  PlaylistData &p = g_playlists[pi];
  if (index < 0 || index >= p.count) return HUI_ERR_ARG;
  for (int i = index; i < p.count - 1; i++) p.tracks[i] = p.tracks[i + 1];
  p.count--;
  push_event(HUI_EV_LIBRARY, playlist, 0, "");
  return HUI_OK;
}

int hui_playlist_move(uint32_t playlist, int from, int to) {
  int pi = playlist_index(playlist);
  if (pi < 0) return HUI_ERR_NOENT;
  PlaylistData &p = g_playlists[pi];
  if (from < 0 || from >= p.count || to < 0 || to >= p.count) return HUI_ERR_ARG;
  uint16_t t = p.tracks[from];
  if (from < to) {
    for (int i = from; i < to; i++) p.tracks[i] = p.tracks[i + 1];
  } else {
    for (int i = from; i > to; i--) p.tracks[i] = p.tracks[i - 1];
  }
  p.tracks[to] = t;
  push_event(HUI_EV_LIBRARY, playlist, 0, "");
  return HUI_OK;
}

int hui_playlist_export(uint32_t playlist) {
  int pi = playlist_index(playlist);
  if (pi < 0) return HUI_ERR_NOENT;
  push_event(HUI_EV_NOTICE, playlist, HUI_ERR_UNSUPP, "Playlist export unavailable in preview");
  return HUI_ERR_UNSUPP;  // fake provider does no file I/O
}

// ---- settings -------------------------------------------------------------
const hui_setting_def *hui_get_setting_def(uint8_t id) { return def_ptr(id); }

int32_t hui_setting_get(uint8_t id) {
  if (id >= HUI_SET_COUNT) return HUI_VALUE_INVALID;
  const hui_setting_def *d = def_ptr(id);
  if (!d) return HUI_VALUE_INVALID;
  if (id == HUI_SET_RESCAN) return g_scan.running ? 1 : 0;
  if (id == HUI_SET_STORAGE || id == HUI_SET_ABOUT || id == HUI_SET_DIAGNOSTICS) return 0;
  if (d->disabled) return HUI_VALUE_INVALID;
  return g_setting[id];
}

int32_t hui_setting_set(uint8_t id, int32_t value) {
  if (id >= HUI_SET_COUNT) return HUI_VALUE_INVALID;
  const hui_setting_def *d = def_ptr(id);
  if (!d || d->disabled) return HUI_VALUE_INVALID;
  if (id == HUI_SET_RESCAN) {
    hui_scan(1);
    return 0;
  }
  if (id == HUI_SET_STORAGE || id == HUI_SET_ABOUT || id == HUI_SET_DIAGNOSTICS) return 0;
  if (id == HUI_SET_SLEEP_TIMER) {
    if (value < 0 || value >= d->option_count) return HUI_VALUE_INVALID;
    if (d->disabled_options & (1u << (unsigned)value)) return HUI_VALUE_INVALID;
    apply_sleep_choice((int)value, true);
    return value;
  }
  if (id == HUI_SET_EQ_PRESET) {
    value = clamp_i32(value, d->min, d->max);
    if (d->disabled_options & (1u << (unsigned)value)) return HUI_VALUE_INVALID;
    g_setting[id] = value;
    copy_preset_to_bands((int)value);
    push_event(HUI_EV_SETTING, 0, id, "");
    return value;
  }
  if (d->kind == HUI_SET_CHOICE || d->kind == HUI_SET_TOGGLE) {
    value = clamp_i32(value, d->min, d->max);
    if (d->kind == HUI_SET_CHOICE && (d->disabled_options & (1u << (unsigned)value)))
      return HUI_VALUE_INVALID;
    g_setting[id] = value;
    if (id == HUI_SET_VOLUME_MAX && g_volume > (uint8_t)value) {
      g_volume = (uint8_t)value;
      push_event(HUI_EV_VOLUME, 0, (int32_t)g_volume, "");
    }
    push_event(HUI_EV_SETTING, 0, id, "");
    return value;
  }
  if (d->kind == HUI_SET_SLIDER) {
    value = clamp_i32(value, d->min, d->max);
    g_setting[id] = value;
    if (id == HUI_SET_VOLUME_MAX && g_volume > (uint8_t)value) {
      g_volume = (uint8_t)value;
      push_event(HUI_EV_VOLUME, 0, (int32_t)g_volume, "");
    }
    push_event(HUI_EV_SETTING, 0, id, "");
    return value;
  }
  return HUI_VALUE_INVALID;
}

int hui_settings_reset(void) {
  init_settings();
  push_event(HUI_EV_SETTING, 0, HUI_SET_COUNT, "");
  return HUI_OK;
}

int hui_eq_preset_count(void) { return 10; }

const char *hui_eq_preset_name(int preset) {
  if (preset < 0 || preset >= 10) return nullptr;
  return kEqPresetNames[preset];
}

int hui_eq_preset_bands(int preset, int16_t out[HUI_EQ_BANDS]) {
  if (!out) return HUI_ERR_ARG;
  if (preset < 0 || preset >= 10) return HUI_ERR_ARG;
  for (int i = 0; i < HUI_EQ_BANDS; i++) out[i] = kEqPresets[preset][i];
  return HUI_OK;
}

// ---- services, capabilities and screens ----------------------------------
void hui_get_caps(hui_caps *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->bt = 0;
  out->bt_codecs = 0;
  out->wifi = 0;
  out->airplay = 0;
  out->dlna = 0;
  out->usb_storage = 0;
  out->usb_dac = 0;
  out->usb_charge = 0;
  out->dsd_dop = 0;
  out->dsd_native = 0;
  out->lineout = 0;
  out->balanced = 0;
  out->spdif = 0;
  out->card_sd = 1;      // synthetic storage preview only
  out->card_udisk = 0;
  out->storage_info = 1;
  out->about = 1;
  out->diagnostics = 1;
  out->mic = 0;
  out->pedometer = 0;
  out->ebook = 0;
}

void hui_get_services(hui_services *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->battery = -1;
  out->charging = 0;
  out->usb_power = 0;
  out->jacks = 0;
  out->cards = 0;
  out->usb_connected = 0;
  out->usb_mode = HUI_USB_STORAGE;
  out->bt = HUI_LINK_UNAVAILABLE;
  out->wifi = HUI_LINK_UNAVAILABLE;
  out->airplay = 0;
  out->dlna = 0;
  out->wifi_rssi = 0;
  out->sleep_left_s = g_sleep_left_s > 0 ? g_sleep_left_s : -1;
}

int hui_bt_enable(int on) { (void)on; return HUI_ERR_UNSUPP; }
int hui_bt_scan(int on) { (void)on; return HUI_ERR_UNSUPP; }
int hui_bt_devices(hui_bt_device *out, int max) { (void)out; (void)max; return 0; }
int hui_bt_pair(const char *addr) { (void)addr; return HUI_ERR_UNSUPP; }
int hui_bt_connect(const char *addr) { (void)addr; return HUI_ERR_UNSUPP; }
int hui_bt_disconnect(const char *addr) { (void)addr; return HUI_ERR_UNSUPP; }
int hui_bt_forget(const char *addr) { (void)addr; return HUI_ERR_UNSUPP; }

int hui_wifi_enable(int on) { (void)on; return HUI_ERR_UNSUPP; }
int hui_wifi_scan(void) { return HUI_ERR_UNSUPP; }
int hui_wifi_networks(hui_wifi_net *out, int max) { (void)out; (void)max; return 0; }
int hui_wifi_connect(const char *ssid, const char *password) {
  (void)ssid;
  (void)password;
  return HUI_ERR_UNSUPP;
}
int hui_wifi_forget(const char *ssid) { (void)ssid; return HUI_ERR_UNSUPP; }

int hui_set_usb_mode(hui_usb_mode mode) { (void)mode; return HUI_ERR_UNSUPP; }
int hui_card_eject(int card) { (void)card; return HUI_ERR_UNSUPP; }

int hui_sleep_timer(int minutes) {
  if (minutes < 0) return HUI_ERR_ARG;
  int idx = sleep_choice_for_minutes(minutes);
  if (minutes > 0 && idx == 0) {
    // Non-preset length: keep countdown running, no exact option selected.
    g_sleep_left_s = minutes * 60;
    g_sleep_acc_ms = 0;
    return HUI_OK;
  }
  apply_sleep_choice(idx, true);
  return HUI_OK;
}

int hui_power_off(void) { return HUI_ERR_UNSUPP; }
int hui_reboot(void) { return HUI_ERR_UNSUPP; }

int hui_set_clock(int64_t unix_seconds) {
  g_clock_unix = unix_seconds;
  g_clock_set = 1;
  return HUI_OK;
}

void hui_get_storage(hui_storage_info *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->synthetic = 1;
  out->sd_present = 1;
  out->sd_free = 18ull * 1024ull * 1024ull * 1024ull;
  out->sd_size = 32ull * 1024ull * 1024ull * 1024ull;
  out->udisk_present = 0;
  out->udisk_free = out->udisk_size = 0;
  out->internal_ok = 1;
  out->internal_free = 24ull * 1024ull * 1024ull;
  out->internal_size = 48ull * 1024ull * 1024ull;
}

void hui_get_about(hui_about_info *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->synthetic = 1;
  copy_str(out->device, sizeof(out->device), "HiBy R3 Pro");
  copy_str(out->firmware, sizeof(out->firmware), "2.2 stock kernel");
  copy_str(out->ui, sizeof(out->ui), "Halo music UI");
  copy_str(out->core, sizeof(out->core), "fake provider");
  copy_str(out->dac, sizeof(out->dac), "unknown");
  copy_str(out->serial, sizeof(out->serial), "");
}

void hui_get_diagnostics(hui_diagnostics *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->synthetic = 1;
  out->battery_ok = 1;
  out->battery_present = 1;
  out->charging = 0;
  out->usb = 0;
  out->battery_pct = 78;
  out->battery_mv = 3950;
  out->vbus_mv = 0;
  out->uptime_s = (uint32_t)(g_uptime_ms / 1000ull);
  out->mem_total_kb = 57344;
  out->mem_free_kb = 28672;
  out->mem_avail_kb = 24576;
  out->cpu_temp_c10 = INT32_MIN;
  out->cpu_load_permille = 125;
  out->cpu_mhz = 1008;
  out->fps_x10 = 590;
  out->frames = g_frame_count;
  out->dirty_frames = 0;
}

}  // extern "C"

#endif  // !HALO_UI_DATA_CORE_ADAPTER
