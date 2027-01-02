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
#include <stdlib.h>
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

// Round 11 sort-order test library (fake only, loaded by
// hui_fake_set_sort_test_tracks(1)).  Titles cover accented Latin, duplicate
// case, natural numbers, Cyrillic/CJK and punctuation; artist and album mirror
// the title so Songs, Artists and Albums all exercise the same sort letters.
const char *const kSortTestTitles[] = {
    "Aerial",     "APPLE",       "Apple",      "apple",
    "Ångström",   "Éclair",      "eclair",     "Zebra",
    "01 Zero",    "1 One",       "2 Track",    "10 Track",
    "100 Hundred", "Дом",        "Яблоко",     "月光",
    "!Bang",      "(Intro)",
};
const int kNSortTestTitles = (int)(sizeof(kSortTestTitles) / sizeof(kSortTestTitles[0]));

// Active track table: the 56 seeded tracks are copied here on build, and the
// large-library generator fills up to kMaxTracks rows deterministically.
struct TrackData {
  char title[64];
  char artist[48];
  char album[48];
  uint16_t seconds;
};
const int kMaxTracks = 5000;
const int kMaxArtists = 128;
const int kMaxAlbums = 400;
const int kMaxGenres = 32;
const int kMaxFolders = 512;
const int kMaxPlaylists = 16;
const int kMaxPlaylistTracks = 64;
const int kMaxQueue = kMaxTracks;
const int kMaxRecent = 20;
const int kMaxListRows = kMaxTracks;
const int kMaxLists = 8;
const int kMaxEvents = 128;
const int kMaxPendingArt = 64;
const int kMaxDelayFrames = 20;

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
  uint8_t ready;
  uint32_t due_frame;
  hui_query q;
  int count;
  ListEntry entries[kMaxListRows];
};

struct PendingArt {
  uint8_t used;
  uint32_t art;
  int px;
  uint32_t due_frame;
};

// Round 10 radio simulation.  Default caps: Bluetooth and Wi-Fi supported
// (radios off until enabled); AirPlay/DLNA are supported whenever Wi-Fi is
// supported.  Results of a search appear only at the end of 12000 ms of
// hui_tick() time.
const int kMaxBtDevices = 16;
const int kMaxWifiNets = 12;
const uint32_t kRadioScanMs = 12000;

// Round 12 fake external source snapshot (hui_fake_set_live_info).
struct FakeLive {
  uint8_t kind, playing;
  uint8_t can_pause, can_prev, can_next, can_seek;
  char title[HUI_TEXT], artist[HUI_TEXT], format[64];
  int64_t position_ms, duration_ms;
};

// Round 14 fake output.  g_out_jacks/g_out_result/g_out_delay_ms are test
// configuration and persist across hui_init(); g_out_port and the status
// machine are runtime state and are reset by hui_init()/hui_shutdown().
const int kOutputDelayDefaultMs = 400;
const char kFakeOutputBtAddr[] = "24:0A:C4:00:00:99";
uint8_t g_out_jacks;
int g_out_result;
int g_out_delay_ms = kOutputDelayDefaultMs;
uint8_t g_out_port = HUI_PORT_HEADPHONE;
uint8_t g_out_state = HUI_OUT_IDLE;
uint8_t g_out_wanted = HUI_PORT_OFF;
int32_t g_out_error;
uint64_t g_out_due_ms;

struct FakeBtState {
  char addr[18], name[64];
  uint8_t paired, connected, audio;
};

struct FakeWifiState {
  char ssid[33];
  int8_t scan_rssi;     // level when seen in a search
  uint8_t secured, saved, connected;
  uint8_t in_scan;      // appears in search results
  uint8_t seen;         // a search has completed and found it
};

// ---------------------------------------------------------------------------
// Global fake state (all reset by hui_init)
// ---------------------------------------------------------------------------
// Library configuration persists across hui_init so the hosttest can configure
// once and reset UI state freely.  Defaults: 0 delay, seeded 56-track library.
int g_delay_frames;
int g_lib_mode;          // 0 seeded 56-track, 1 generated, 2 empty, 3 sort test
int g_gen_albums;
int g_gen_songs;
int g_power_result = HUI_ERR_UNSUPP;
int g_reset_result = HUI_OK;
int g_art_unavailable;

// Persistent radio capability overrides (hui_fake_set_radio_caps).
int g_bt_supported = 1;
int g_wifi_supported = 1;

// Test hooks for the quick panel: radios that take time to start or fail, and working USB modes.
int g_radio_start_ms, g_radio_start_ok = 1;
uint64_t g_radio_due_ms[2];
int g_usb_modes, g_usb_mode;

int g_nTracks;
TrackData g_tracks[kMaxTracks];
int g_track_artist[kMaxTracks];
int g_track_album[kMaxTracks];
int g_track_genre[kMaxTracks];
uint8_t g_fav[kMaxTracks];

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
uint8_t g_scan_hold;

hui_event g_events[kMaxEvents];
int g_ev_head, g_ev_tail, g_ev_count;

uint64_t g_uptime_ms;
uint32_t g_frame_count;
const int64_t kFakeClockDefault = 1798761601LL;  // 2027-01-01 00:00:01 UTC
int64_t g_clock_unix;
uint8_t g_clock_set;

// Fake Bluetooth/Wi-Fi state (reset by hui_init / hui_settings_reset).
hui_link g_bt_link;
hui_link g_wifi_link;
FakeBtState g_bt_dev[kMaxBtDevices];
int g_bt_n;
uint8_t g_bt_scanning;
uint64_t g_bt_scan_due_ms;
uint64_t g_bt_busy_until_ms;
char g_bt_conn_name[64];
char g_bt_conn_addr[18];
char g_bt_conn_codec[16];
FakeWifiState g_wifi_net[kMaxWifiNets];
int g_wifi_n;
uint8_t g_wifi_scanning;
uint64_t g_wifi_scan_due_ms;
uint8_t g_wifi_has_scan;
char g_wifi_conn_ssid[33];
char g_wifi_conn_ip[16];
int8_t g_wifi_conn_rssi;
FakeLive g_live;

// Fake lyrics: deterministic lines generated by hui_lyrics_load().
const int kMaxLyrics = 8;
int64_t g_lyric_ms[kMaxLyrics];
char g_lyric_text[kMaxLyrics][HUI_TEXT];
int g_lyric_count;
uint32_t g_lyric_track;
uint8_t g_lyric_pending;
uint32_t g_lyric_pending_track;
int g_lyric_pending_ti;
uint32_t g_lyric_pending_due;

// Delayed track info: after HUI_EV_TRACK the current track record is busy for
// g_delay_frames ticks.  Playback track_id is set at once.
uint8_t g_track_info_pending;
uint32_t g_track_info_id;
uint32_t g_track_info_due;

// Fake cover art: small deterministic RGB565 cache per supported size, so
// several visible thumbnails can be pending and then all become ready.
const int kArt64Slots = 12;
const int kArt120Slots = 2;
const int kArt240Slots = 2;
const int kArt312Slots = 1;   // Now Playing cover: 312*312*2 = 194688 B fake-only
const int kArt360Slots = 1;
uint16_t g_art64_buf[kArt64Slots][64 * 64];
uint16_t g_art120_buf[kArt120Slots][120 * 120];
uint16_t g_art240_buf[kArt240Slots][240 * 240];
uint16_t g_art312_buf[kArt312Slots][312 * 312];
uint16_t g_art360_buf[kArt360Slots][360 * 360];
uint32_t g_art64_id[kArt64Slots];
uint32_t g_art120_id[kArt120Slots];
uint32_t g_art240_id[kArt240Slots];
uint32_t g_art312_id[kArt312Slots];
uint32_t g_art360_id[kArt360Slots];
int g_art64_hint, g_art120_hint, g_art240_hint, g_art312_hint, g_art360_hint;
PendingArt g_pending_art[kMaxPendingArt];
uint32_t g_art_requests;

// Scratch ids for list/queue flattening (single UI thread, no large stacks).
uint32_t g_tmp_ids[kMaxQueue];

// ---------------------------------------------------------------------------
// Settings catalogue
// ---------------------------------------------------------------------------
// Preset order/names match UI2-SPEC v2 and app/core (eng_eq_preset_names/eng_eq_presets):
// row 0 is the user's own, row 9 is Flat.
const char *const kEqPresetNames[10] = {"Custom", "Pop", "Blues", "Classic", "Jazz",
                                        "Rock",   "Dance", "Metal", "Voice", "Flat"};
const int16_t kEqPresets[10][HUI_EQ_BANDS] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {30, 10, 0, -20, -40, -40, -20, 0, 10, 20},
    {-20, 0, 20, 10, 0, 0, 0, 0, -20, -40},
    {0, 80, 80, 40, 0, 0, 0, 0, 20, 20},
    {0, 0, 0, 40, 40, 40, 0, 20, 30, 40},
    {-20, 0, 20, 40, -20, -20, 0, 0, 40, 40},
    {-20, 30, 40, 10, -20, -20, 0, 0, 40, 40},
    {-60, 0, 0, 0, 0, 0, 20, 0, 20, 0},
    {-40, 0, 20, 10, 0, 0, 0, 0, -40, -60},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
};
const char *const kOptDsd[3] = {"Convert to PCM", "DoP", "Native"};
const char *const kOptGain[2] = {"Low (-6 dB)", "High"};
// By what the chip does (ES9218 register 7). The stock menu has other names on 0 to 3, and they are wrong for it.
const char *const kOptFilter[8] = {"Linear, fast",    "Linear, slow",    "Minimum, fast", "Minimum, slow",
                                   "Apodizing 1",     "Apodizing 2",     "Hybrid, fast",  "Brick wall"};
const char *const kOptReplayGain[3] = {"Off", "Track", "Album"};
const char *const kOptRepeat[3] = {"Off", "All", "One"};
const char *const kOptUsbMode[3] = {"Storage", "USB DAC", "Charge only"};
const char *const kOptBtCodec[5] = {"Automatic", "SBC", "AAC", "LDAC", "UAT"};
const char *const kOptSleep[6] = {"Off", "15 min", "30 min", "45 min", "60 min", "90 min"};
const char *const kOptLanguage[7] = {"English", "Deutsch", "Español", "Français",
                                     "Italiano", "Polski", "Русский"};
const char *const kOptResume[3] = {"Off", "Track", "Track and position"};
const char *const kOptCrossfeed[4] = {"Off", "Low", "Medium", "High"};
const char *const kOptDsdGain[7] = {"Off", "1 dB", "2 dB", "3 dB", "4 dB", "5 dB", "6 dB"};
const char *const kOptHeadphoneEq[4] = {"Off", "Big closed ones", "Damaged file", "Small in-ears"};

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
    HUI_DEF_ROW(HUI_SET_DAC_FILTER, "dac_filter", "Digital filter", HUI_SET_CHOICE, 0, 7, 1, 2, 8, kOptFilter, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_BALANCE, "balance", "Balance", HUI_SET_SLIDER, -10, 10, 1, 0, 0, nullptr, 0, "dB", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_VOLUME_MAX, "volume_max", "Max volume", HUI_SET_SLIDER, 0, 100, 1, 70, 0, nullptr, 0, "%", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_GAPLESS, "gapless", "Gapless", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_REPLAYGAIN, "replaygain", "Replay gain", HUI_SET_CHOICE, 0, 2, 1, 0, 3, kOptReplayGain, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_SHUFFLE, "shuffle", "Shuffle", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_REPEAT, "repeat", "Repeat", HUI_SET_CHOICE, 0, 2, 1, 0, 3, kOptRepeat, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_USB_MODE, "usb_mode", "USB mode", HUI_SET_CHOICE, 0, 2, 1, 0, 3, kOptUsbMode, 0, nullptr, 1, "USB modes unavailable"),
    HUI_DEF_ROW(HUI_SET_BT_ON, "bt_on", "Bluetooth", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_BT_CODEC, "bt_codec", "Bluetooth codec", HUI_SET_CHOICE, 0, 4, 1, 0, 5, kOptBtCodec, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_WIFI_ON, "wifi_on", "Wi-Fi", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_SLEEP_TIMER, "sleep_timer", "Sleep timer", HUI_SET_CHOICE, 0, 5, 1, 0, 6, kOptSleep, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_LANGUAGE, "language", "Language", HUI_SET_CHOICE, 0, 6, 1, 0, 7, kOptLanguage, 0, nullptr, 0, "UI text is English only"),
    HUI_DEF_ROW(HUI_SET_SCAN_AUTO, "scan_auto", "Auto rescan", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_RESCAN, "rescan", "Rescan library", HUI_SET_ACTION, 0, 0, 1, 0, 0, nullptr, 0, nullptr, 0, "Scan card for music"),
    HUI_DEF_ROW(HUI_SET_STORAGE, "storage", "Storage", HUI_SET_INFO, 0, 0, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_ABOUT, "about", "About", HUI_SET_INFO, 0, 0, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_DIAGNOSTICS, "diagnostics", "Diagnostics", HUI_SET_INFO, 0, 0, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_RESUME, "resume", "Resume", HUI_SET_CHOICE, 0, 2, 1, 2, 3, kOptResume, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_UNPLUG_PAUSE, "unplug_pause", "Pause on Unplug", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_FOLDER_SKIP, "folder_skip", "Next Folder", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_KEYS_SCREEN_OFF, "keys_screen_off", "Keys with Screen Off", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_HEADSET_KEYS, "headset_keys", "Headset Keys", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_IDLE_OFF_MIN, "idle_off_min", "Player Off", HUI_SET_SLIDER, 0, 120, 1, 5, 0, nullptr, 0, "min", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_LED, "led", "Charging Light", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_CLOCK_24H, "clock_24h", "24-Hour Time", HUI_SET_TOGGLE, 0, 1, 1, 1, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TZ_MINUTES, "tz_minutes", "Time Zone", HUI_SET_SLIDER, -720, 840, 15, 0, 0, nullptr, 0, "min", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_AIRPLAY_ON, "airplay_on", "AirPlay", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_DLNA_ON, "dlna_on", "DLNA", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_WIDTH, "stereo_width", "Stereo Width", HUI_SET_SLIDER, 0, 200, 1, 100, 0, nullptr, 0, "%", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_SPEED, "speed", "Speed", HUI_SET_SLIDER, 50, 200, 1, 100, 0, nullptr, 0, "%", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_FADE_MS, "fade_ms", "Fade on Skip", HUI_SET_SLIDER, 0, 3000, 100, 0, 0, nullptr, 0, " ms", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_ON, "tone_on", "Listening Sliders", HUI_SET_TOGGLE, 0, 1, 1, 0, 0, nullptr, 0, nullptr, 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_0, "tone_temperature", "Temperature", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_1, "tone_deep_bass", "Deep Bass", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_2, "tone_bass", "Bass", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_3, "tone_thickness", "Thickness", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_4, "tone_vocal", "Vocal", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_5, "tone_female", "Female", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_6, "tone_sibilance_low", "Sibilance Low", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_7, "tone_sibilance_high", "Sibilance High", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_8, "tone_impulse", "Impulse", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_TONE_9, "tone_air", "Air", HUI_SET_SLIDER, -200, 200, 1, 0, 0, nullptr, 0, "", 0, nullptr),
    HUI_DEF_ROW(HUI_SET_HEADPHONE_EQ, "headphone_eq", "Headphone EQ", HUI_SET_CHOICE, 0, 3, 1, 0, 4, kOptHeadphoneEq, 0x4, nullptr, 0, "ParametricEQ.txt files go into the folder EQ on the card"),
    HUI_DEF_ROW(HUI_SET_CROSSFEED, "crossfeed", "Crossfeed", HUI_SET_CHOICE, 0, 3, 1, 0, 4, kOptCrossfeed, 0, nullptr, 0, "For headphones"),
    HUI_DEF_ROW(HUI_SET_DSD_GAIN, "dsd_gain", "DSD Gain", HUI_SET_CHOICE, 0, 6, 1, 0, 7, kOptDsdGain, 0, nullptr, 0, "Only when DSD is converted to PCM"),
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

// Port of core lib_text.c lib_utf8_next/lib_fold/lib_natcmp/lib_letter so the
// fake sorts and labels lists exactly like the engine (A-Z first, numbers and
// other scripts last as on an iPod).
uint32_t utf8_next_cp(const char **s) {
  const uint8_t *p = (const uint8_t *)*s;
  uint32_t c = *p;
  int k = 0;
  if (!c) return 0;
  if (c >= 0xF0) { c &= 7; k = 3; }
  else if (c >= 0xE0) { c &= 15; k = 2; }
  else if (c >= 0xC0) { c &= 31; k = 1; }
  p++;
  while (k-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 63);
  *s = (const char *)p;
  return c;
}

uint32_t fold_cp(uint32_t c) {
  // U+00C0..U+017F without their accents (same table as core lib_text.c)
  static const char latin[] =
      "aaaaaaaceeeeiiiidnooooo\0ouuuuyts"
      "aaaaaaaceeeeiiiidnooooo\0ouuuuyty"
      "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllllll"
      "lnnnnnnnnnoooooooorrrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
  if (c < 0x80) return c >= 'A' && c <= 'Z' ? c + 32 : c;
  if (c >= 0xC0 && c <= 0x17F) {
    uint8_t r = (uint8_t)latin[c - 0xC0];
    return r ? (uint32_t)r : c;
  }
  if (c >= 0x391 && c <= 0x3A9) return c + 32;
  if (c >= 0x410 && c <= 0x42F) return c + 32;
  if (c == 0x401 || c == 0x451) return 0x435;               // io sorts as ie
  if (c >= 0x400 && c <= 0x40F) return c + 80;
  if (c >= 0xFF01 && c <= 0xFF5E) return fold_cp(c - 0xFEE0);  // full-width
  if (c == 0x3000) return ' ';
  return c;
}

uint32_t peek_fold(const char *s) { return fold_cp(utf8_next_cp(&s)); }
bool cp_is_digit(uint32_t c) { return c >= '0' && c <= '9'; }

// Skips leading zeros and counts the digits that follow.
size_t digit_run(const char **s) {
  while (peek_fold(*s) == '0') (void)utf8_next_cp(s);
  const char *p = *s;
  size_t n = 0;
  while (cp_is_digit(peek_fold(p))) { (void)utf8_next_cp(&p); n++; }
  return n;
}

int natcmp_folded(const char *a, const char *b) {
  const char *a0 = a, *b0 = b;
  for (;;) {
    if (cp_is_digit(peek_fold(a)) && cp_is_digit(peek_fold(b))) {
      size_t na = digit_run(&a), nb = digit_run(&b);
      if (na != nb) return na < nb ? -1 : 1;
      for (size_t i = 0; i < na; i++) {
        uint32_t x = fold_cp(utf8_next_cp(&a)), y = fold_cp(utf8_next_cp(&b));
        if (x != y) return x < y ? -1 : 1;
      }
      continue;
    }
    uint32_t ca = fold_cp(utf8_next_cp(&a)), cb = fold_cp(utf8_next_cp(&b));
    if (ca != cb) return ca < cb ? -1 : 1;
    if (!ca) break;
  }
  int d = strcmp(a0, b0);  // fixed order for names that fold alike
  return d < 0 ? -1 : d > 0;
}

uint8_t letter_for(const char *s) {
  const char *p = s ? s : "";
  uint32_t c = fold_cp(utf8_next_cp(&p));
  return c >= 'a' && c <= 'z' ? (uint8_t)(c - 32) : '#';
}

uint32_t lcg_next(void) {
  g_shuffle_seed = g_shuffle_seed * 1664525u + 1013904223u;
  return g_shuffle_seed >> 8;
}

const hui_setting_def *def_ptr(uint8_t id) {
  if (id >= HUI_SET_COUNT) return nullptr;
  if (id == HUI_SET_USB_MODE && g_usb_modes) {
    static hui_setting_def usb;
    usb = kDefs[id];
    usb.disabled = 0;
    return &usb;
  }
  return &kDefs[id];
}

int track_index(uint32_t id) {
  if (id == 0 || id > (uint32_t)g_nTracks) return -1;
  return (int)id - 1;
}

uint32_t track_id(int idx) { return (uint32_t)(idx + 1); }

uint32_t track_art_id(int idx) {
  if (idx < 0 || idx >= g_nTracks) return 0;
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

const char *const kPlaylistNames[4] = {"Late Night", "Road Trip", "Focus", "Sunday Morning"};
const char *const kPlaylistDescs[4] = {"Quiet songs for after hours", "Long drives, open windows",
                                       "Steady beats, no words", "Slow start to the day"};
const char *const kGenGenres[10] = {"Indie Pop", "Indie Folk", "Dream Pop", "Electronic", "Ambient",
                                    "Indie Rock", "Jazz", "Classical", "Hip Hop", "Metal"};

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
  if (g_lib_mode == 2 || g_nTracks <= 0) return;  // empty library: no playlists
  for (int p = 0; p < 4; p++) {
    PlaylistData &pl = g_playlists[g_nPlaylists++];
    memset(&pl, 0, sizeof(pl));
    pl.id = g_next_playlist_id++;
    pl.active = 1;
    copy_str(pl.name, sizeof(pl.name), kPlaylistNames[p]);
    copy_str(pl.desc, sizeof(pl.desc), kPlaylistDescs[p]);
    if (g_lib_mode == 0) {
      pl.count = seed[p].count;
      for (int i = 0; i < pl.count && i < kMaxPlaylistTracks; i++)
        pl.tracks[i] = seed[p].tracks[i];
    } else {
      int count = g_nTracks < 16 ? g_nTracks : 16;
      pl.count = count;
      int off = (p * 197) % g_nTracks;
      for (int i = 0; i < count; i++) pl.tracks[i] = (uint16_t)((off + i) % g_nTracks);
    }
  }
}

void build_folders_and_recent(void) {
  // Folder tree: root "Music" (4001) -> one folder per album (4002..).
  FolderData &root = g_folders[g_nFolders++];
  memset(&root, 0, sizeof(root));
  root.id = 4001;
  copy_str(root.name, sizeof(root.name), "Music");
  root.parent = -1;
  root.album_index = -1;
  root.count = g_nTracks;
  uint32_t total_ms = 0;
  for (int i = 0; i < g_nTracks; i++) total_ms += (uint32_t)g_tracks[i].seconds * 1000u;
  root.duration_ms = total_ms;
  for (int a = 0; a < g_nAlbums; a++) {
    FolderData &f = g_folders[g_nFolders++];
    memset(&f, 0, sizeof(f));
    f.id = (uint32_t)(4002 + a);
    copy_str(f.name, sizeof(f.name), g_albums[a].name);
    f.parent = 0;
    f.album_index = a;
    f.count = g_albums[a].count;
    f.duration_ms = g_albums[a].duration_ms;
  }
  if (g_lib_mode == 0) {
    static const uint16_t recent_seed[] = {34, 19, 47, 3, 22, 8, 51, 29};
    g_recent_n = (int)(sizeof(recent_seed) / sizeof(recent_seed[0]));
    for (int i = 0; i < g_recent_n; i++) g_recent[i] = recent_seed[i];
  } else {
    g_recent_n = g_nTracks < 8 ? g_nTracks : 8;
    for (int i = 0; i < g_recent_n; i++) g_recent[i] = g_nTracks - 1 - i;
  }
}

void build_sort_test_library(void) {
  g_nArtists = g_nAlbums = g_nGenres = g_nFolders = 0;
  g_nTracks = kNSortTestTitles;
  for (int i = 0; i < kNSortTestTitles; i++) {
    const char *title = kSortTestTitles[i];
    copy_str(g_tracks[i].title, sizeof(g_tracks[i].title), title);
    copy_str(g_tracks[i].artist, sizeof(g_tracks[i].artist), title);
    copy_str(g_tracks[i].album, sizeof(g_tracks[i].album), title);
    g_tracks[i].seconds = (uint16_t)(180 + i);
    g_track_artist[i] = find_or_add_artist(title);
    g_track_album[i] = find_or_add_album(title, title, "Sort Test");
    g_track_genre[i] = find_or_add_genre("Sort Test");
    g_fav[i] = (i % 2 == 0) ? 1 : 0;
    if (g_track_artist[i] >= 0) {
      g_artists[g_track_artist[i]].count++;
      g_artists[g_track_artist[i]].duration_ms += (uint32_t)g_tracks[i].seconds * 1000u;
    }
    if (g_track_album[i] >= 0) {
      g_albums[g_track_album[i]].count++;
      g_albums[g_track_album[i]].duration_ms += (uint32_t)g_tracks[i].seconds * 1000u;
    }
    if (g_track_genre[i] >= 0) {
      g_genres[g_track_genre[i]].count++;
      g_genres[g_track_genre[i]].duration_ms += (uint32_t)g_tracks[i].seconds * 1000u;
    }
  }
  build_folders_and_recent();
}

void build_default_library(void) {
  g_nArtists = g_nAlbums = g_nGenres = g_nFolders = 0;
  g_nTracks = kNTracks;
  for (int i = 0; i < kNTracks; i++) {
    const FakeTrack &t = kTracks[i];
    copy_str(g_tracks[i].title, sizeof(g_tracks[i].title), t.title);
    copy_str(g_tracks[i].artist, sizeof(g_tracks[i].artist), t.artist);
    copy_str(g_tracks[i].album, sizeof(g_tracks[i].album), t.album);
    g_tracks[i].seconds = t.seconds;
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
  build_folders_and_recent();
}

void build_generated_library(int albums, int songs) {
  if (albums < 1) albums = 1;
  if (albums > kMaxAlbums) albums = kMaxAlbums;
  if (songs < 0) songs = 0;
  if (songs > kMaxTracks) songs = kMaxTracks;
  g_nArtists = g_nAlbums = g_nGenres = g_nFolders = 0;
  g_nTracks = songs;
  if (songs <= 0) {
    build_folders_and_recent();
    return;
  }
  int a_eff = albums < songs ? albums : songs;
  int n_artists = a_eff < 64 ? a_eff : 64;
  int n_genres = a_eff < 10 ? a_eff : 10;
  for (int g = 0; g < n_genres; g++) find_or_add_genre(kGenGenres[g]);
  char name[64];
  for (int a = 0; a < a_eff; a++) {
    char an[64], ar[64];
    snprintf(an, sizeof(an), "%c%02d Album %03d", (char)('A' + (a % 26)), (a / 26) % 100, a);
    int ar_i = (int)((long long)a * n_artists / a_eff);
    snprintf(ar, sizeof(ar), "%c%02d Artist %03d", (char)('A' + (ar_i % 26)), (ar_i / 26) % 100, ar_i);
    find_or_add_album(an, ar, kGenGenres[a % n_genres]);
    find_or_add_artist(ar);
  }
  for (int ti = 0; ti < songs; ti++) {
    int a = (int)((long long)ti * a_eff / songs);
    int ar_i = (int)((long long)a * n_artists / a_eff);
    int g_i = a % n_genres;
    int first = (int)((long long)a * songs / a_eff);
    snprintf(name, sizeof(name), "%c%02d Song %04d", (char)('A' + (ti % 26)), (ti / 26) % 100, ti);
    copy_str(g_tracks[ti].title, sizeof(g_tracks[ti].title), name);
    copy_str(g_tracks[ti].artist, sizeof(g_tracks[ti].artist), g_artists[ar_i].name);
    copy_str(g_tracks[ti].album, sizeof(g_tracks[ti].album), g_albums[a].name);
    g_tracks[ti].seconds = (uint16_t)(150 + ((ti * 37) % 180));
    g_track_artist[ti] = ar_i;
    g_track_album[ti] = a;
    g_track_genre[ti] = g_i;
    g_fav[ti] = (ti % 11 == 0) ? 1 : 0;
    (void)first;
    g_artists[ar_i].count++;
    g_artists[ar_i].duration_ms += (uint32_t)g_tracks[ti].seconds * 1000u;
    g_albums[a].count++;
    g_albums[a].duration_ms += (uint32_t)g_tracks[ti].seconds * 1000u;
    g_genres[g_i].count++;
    g_genres[g_i].duration_ms += (uint32_t)g_tracks[ti].seconds * 1000u;
  }
  build_folders_and_recent();
}

void build_library(void) {
  if (g_lib_mode == 1)
    build_generated_library(g_gen_albums, g_gen_songs);
  else if (g_lib_mode == 2)
    build_generated_library(1, 0);
  else if (g_lib_mode == 3)
    build_sort_test_library();
  else
    build_default_library();
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------
void drop_queued_events(hui_event_type type, uint32_t id, bool match_id) {
  hui_event tmp[kMaxEvents];
  int n = 0;
  for (int i = 0; i < g_ev_count; i++) {
    const hui_event &ev = g_events[(g_ev_head + i) % kMaxEvents];
    if (ev.type == type && (!match_id || ev.id == id)) continue;
    tmp[n++] = ev;
  }
  g_ev_head = 0;
  g_ev_tail = n % kMaxEvents;
  g_ev_count = n;
  for (int i = 0; i < n; i++) g_events[i] = tmp[i];
}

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
// Round 10 fake Bluetooth / Wi-Fi services
// ---------------------------------------------------------------------------
struct FakeBtSeed {
  const char *addr, *name;
  uint8_t audio;
};
// Mixed audio and non-audio devices (UI puts audio=0 at the end, greyed).
const FakeBtSeed kFakeBtScan[] = {
    {"24:0A:C4:00:00:01", "Kite Phone", 0},
    {"24:0A:C4:00:00:02", "Nova Buds", 1},
    {"24:0A:C4:00:00:03", "Work Laptop", 0},
    {"24:0A:C4:00:00:04", "Harbour Speaker", 1},
};
const int kNFakeBtScan = (int)(sizeof(kFakeBtScan) / sizeof(kFakeBtScan[0]));

struct FakeWifiSeed {
  const char *ssid;
  int8_t rssi;
  uint8_t secured, saved, in_scan;
};
// Home and Cabin are saved (Cabin out of range -> rssi 0 after a search);
// Attic/Guest/Studio appear only at the end of a search.
const FakeWifiSeed kFakeWifiSeed[] = {
    {"Home", -52, 1, 1, 1},
    {"Cabin", -71, 1, 1, 0},
    {"Attic", -67, 1, 0, 1},
    {"Guest", -79, 0, 0, 1},
    {"Studio", -86, 1, 0, 1},
};
const int kNFakeWifiSeed = (int)(sizeof(kFakeWifiSeed) / sizeof(kFakeWifiSeed[0]));

bool bt_radio_on(void) {
  return g_bt_supported && g_bt_link != HUI_LINK_OFF && g_bt_link != HUI_LINK_STARTING &&
         g_bt_link != HUI_LINK_FAILED && g_bt_link != HUI_LINK_UNAVAILABLE;
}

bool wifi_radio_on(void) {
  return g_wifi_supported && g_wifi_link != HUI_LINK_OFF && g_wifi_link != HUI_LINK_STARTING &&
         g_wifi_link != HUI_LINK_FAILED && g_wifi_link != HUI_LINK_UNAVAILABLE;
}

// AirPlay/DLNA receivers run only while enabled, supported and connected to Wi-Fi.
bool fake_receiver_running(uint8_t setting_id) {
  return g_wifi_supported && g_wifi_link == HUI_LINK_CONNECTED &&
         g_setting[setting_id] > 0;
}

int bt_find(const char *addr) {
  if (!addr) return -1;
  for (int i = 0; i < g_bt_n; i++)
    if (strcmp(g_bt_dev[i].addr, addr) == 0) return i;
  return -1;
}

int bt_visible_count(void) {
  if (!bt_radio_on()) return 0;
  return g_bt_n;
}

const char *bt_codec_label(void) {
  static const char *const kNames[5] = {"SBC", "SBC", "AAC", "LDAC", "UAT"};
  int v = (int)g_setting[HUI_SET_BT_CODEC];
  if (v < 0 || v > 4) v = 0;
  return kNames[v];
}

void bt_clear_conn(void) {
  g_bt_conn_name[0] = g_bt_conn_addr[0] = g_bt_conn_codec[0] = 0;
}

// What a radio answers right after it was switched on.
hui_link started(int radio) {
  if (g_radio_start_ms <= 0) return HUI_LINK_IDLE;
  g_radio_due_ms[radio] = g_uptime_ms + (uint64_t)g_radio_start_ms;
  return HUI_LINK_STARTING;
}

void bt_apply(bool on, bool emit) {
  if (!g_bt_supported) {
    g_bt_scanning = 0;
    g_bt_scan_due_ms = 0;
    g_bt_busy_until_ms = 0;
    for (int i = 0; i < g_bt_n; i++) g_bt_dev[i].connected = 0;
    bt_clear_conn();
    g_bt_link = HUI_LINK_UNAVAILABLE;
    if (emit) {
      push_event(HUI_EV_BT_LIST, 0, 0, "");
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
    return;
  }
  if (!on) {
    g_bt_scanning = 0;
    g_bt_scan_due_ms = 0;
    g_bt_busy_until_ms = 0;
    // Core drops the scan-only list on radio off; paired devices come back.
    int w = 0;
    for (int i = 0; i < g_bt_n; i++) {
      if (!g_bt_dev[i].paired) continue;
      g_bt_dev[w] = g_bt_dev[i];
      g_bt_dev[w].connected = 0;
      w++;
    }
    g_bt_n = w;
    bt_clear_conn();
    g_bt_link = HUI_LINK_OFF;
    if (emit) {
      push_event(HUI_EV_BT_LIST, 0, 0, "");
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
    return;
  }
  if (g_bt_link == HUI_LINK_OFF || g_bt_link == HUI_LINK_FAILED ||
      g_bt_link == HUI_LINK_UNAVAILABLE)
    g_bt_link = started(0);
  if (emit) {
    push_event(HUI_EV_BT_LIST, 0, bt_visible_count(), "");
    push_event(HUI_EV_SERVICES, 0, 0, "");
  }
}

void bt_stop_scan(bool emit) {
  if (!g_bt_scanning) return;
  g_bt_scanning = 0;
  g_bt_scan_due_ms = 0;
  if (emit) {
    push_event(HUI_EV_BT_LIST, 0, bt_visible_count(), "");
    push_event(HUI_EV_SERVICES, 0, 0, "");
  }
}

void bt_scan_complete(void) {
  g_bt_scanning = 0;
  g_bt_scan_due_ms = 0;
  for (int i = 0; i < kNFakeBtScan; i++) {
    const FakeBtSeed &s = kFakeBtScan[i];
    int idx = bt_find(s.addr);
    if (idx < 0) {
      if (g_bt_n >= kMaxBtDevices) continue;
      idx = g_bt_n++;
      memset(&g_bt_dev[idx], 0, sizeof(g_bt_dev[idx]));
      copy_str(g_bt_dev[idx].addr, sizeof(g_bt_dev[idx].addr), s.addr);
      copy_str(g_bt_dev[idx].name, sizeof(g_bt_dev[idx].name), s.name);
      g_bt_dev[idx].audio = s.audio;
    } else {
      copy_str(g_bt_dev[idx].name, sizeof(g_bt_dev[idx].name), s.name);
      g_bt_dev[idx].audio = s.audio;
    }
  }
  push_event(HUI_EV_BT_LIST, 0, bt_visible_count(), "");
  push_event(HUI_EV_SERVICES, 0, 0, "");
}

void bt_link_device(int idx) {
  for (int i = 0; i < g_bt_n; i++) g_bt_dev[i].connected = 0;
  g_bt_dev[idx].connected = 1;
  g_bt_dev[idx].paired = 1;
  g_bt_link = HUI_LINK_CONNECTED;
  copy_str(g_bt_conn_addr, sizeof(g_bt_conn_addr), g_bt_dev[idx].addr);
  copy_str(g_bt_conn_name, sizeof(g_bt_conn_name), g_bt_dev[idx].name);
  copy_str(g_bt_conn_codec, sizeof(g_bt_conn_codec), bt_codec_label());
  push_event(HUI_EV_BT_LIST, 0, bt_visible_count(), "");
  push_event(HUI_EV_SERVICES, 0, 0, "");
}

void bt_link_clear(void) {
  for (int i = 0; i < g_bt_n; i++) g_bt_dev[i].connected = 0;
  bt_clear_conn();
  if (g_bt_link == HUI_LINK_CONNECTED || g_bt_link == HUI_LINK_CONNECTING)
    g_bt_link = HUI_LINK_IDLE;
}

int wifi_find(const char *ssid) {
  if (!ssid) return -1;
  for (int i = 0; i < g_wifi_n; i++)
    if (strcmp(g_wifi_net[i].ssid, ssid) == 0) return i;
  return -1;
}

void wifi_clear_conn(void) {
  g_wifi_conn_ssid[0] = g_wifi_conn_ip[0] = 0;
  g_wifi_conn_rssi = 0;
}

void wifi_seed_reset(void) {
  memset(g_wifi_net, 0, sizeof(g_wifi_net));
  g_wifi_n = 0;
  for (int i = 0; i < kNFakeWifiSeed && i < kMaxWifiNets; i++) {
    const FakeWifiSeed &s = kFakeWifiSeed[i];
    FakeWifiState &n = g_wifi_net[g_wifi_n++];
    copy_str(n.ssid, sizeof(n.ssid), s.ssid);
    n.scan_rssi = s.rssi;
    n.secured = s.secured;
    n.saved = s.saved;
    n.in_scan = s.in_scan;
    n.connected = 0;
    n.seen = 0;
  }
  g_wifi_has_scan = 0;
  g_wifi_scanning = 0;
  g_wifi_scan_due_ms = 0;
  wifi_clear_conn();
}

bool wifi_visible(const FakeWifiState &n) {
  return n.saved || (g_wifi_has_scan && n.seen);
}

// Visible network list, strongest first; saved networks not in range (rssi 0)
// and the end, mirroring the core service ordering.
int wifi_visible_list(hui_wifi_net *out, int max) {
  if (!wifi_radio_on()) return 0;
  hui_wifi_net tmp[kMaxWifiNets];
  int n = 0;
  for (int i = 0; i < g_wifi_n; i++) {
    const FakeWifiState &w = g_wifi_net[i];
    if (!wifi_visible(w) || n >= kMaxWifiNets) continue;
    hui_wifi_net cur;
    memset(&cur, 0, sizeof(cur));
    copy_str(cur.ssid, sizeof(cur.ssid), w.ssid);
    cur.rssi = (g_wifi_has_scan && w.seen) ? w.scan_rssi : 0;
    cur.secured = w.secured;
    cur.saved = w.saved;
    cur.connected = w.connected;
    int j = n;
    while (j > 0) {
      int prev = tmp[j - 1].rssi ? tmp[j - 1].rssi : -128;
      int mine = cur.rssi ? cur.rssi : -128;
      if (mine > prev) {
        tmp[j] = tmp[j - 1];
        j--;
      } else {
        break;
      }
    }
    tmp[j] = cur;
    n++;
  }
  if (out && max > 0) {
    int copy = n < max ? n : max;
    for (int i = 0; i < copy; i++) out[i] = tmp[i];
  }
  return n;
}

void wifi_apply(bool on, bool emit) {
  if (!g_wifi_supported) {
    g_wifi_scanning = 0;
    g_wifi_scan_due_ms = 0;
    for (int i = 0; i < g_wifi_n; i++) g_wifi_net[i].connected = 0;
    wifi_clear_conn();
    g_wifi_link = HUI_LINK_UNAVAILABLE;
    if (emit) {
      push_event(HUI_EV_WIFI_LIST, 0, 0, "");
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
    return;
  }
  if (!on) {
    g_wifi_scanning = 0;
    g_wifi_scan_due_ms = 0;
    for (int i = 0; i < g_wifi_n; i++) {
      g_wifi_net[i].connected = 0;
      g_wifi_net[i].seen = 0;
    }
    g_wifi_has_scan = 0;
    wifi_clear_conn();
    g_wifi_link = HUI_LINK_OFF;
    if (emit) {
      push_event(HUI_EV_WIFI_LIST, 0, 0, "");
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
    return;
  }
  if (g_wifi_link == HUI_LINK_OFF || g_wifi_link == HUI_LINK_FAILED ||
      g_wifi_link == HUI_LINK_UNAVAILABLE)
    g_wifi_link = started(1);
  if (emit) {
    push_event(HUI_EV_WIFI_LIST, 0, wifi_visible_list(nullptr, 0), "");
    push_event(HUI_EV_SERVICES, 0, 0, "");
  }
}

void wifi_scan_complete(void) {
  g_wifi_scanning = 0;
  g_wifi_scan_due_ms = 0;
  g_wifi_has_scan = 1;
  for (int i = 0; i < g_wifi_n; i++) {
    g_wifi_net[i].seen = g_wifi_net[i].in_scan;
    if (g_wifi_net[i].connected && g_wifi_net[i].seen)
      g_wifi_conn_rssi = g_wifi_net[i].scan_rssi;
  }
  push_event(HUI_EV_WIFI_LIST, 0, wifi_visible_list(nullptr, 0), "");
  push_event(HUI_EV_SERVICES, 0, 0, "");
}

void services_reset(void) {
  g_bt_link = g_bt_supported ? HUI_LINK_OFF : HUI_LINK_UNAVAILABLE;
  g_wifi_link = g_wifi_supported ? HUI_LINK_OFF : HUI_LINK_UNAVAILABLE;
  memset(g_bt_dev, 0, sizeof(g_bt_dev));
  g_bt_n = 0;
  g_bt_scanning = 0;
  g_bt_scan_due_ms = 0;
  g_bt_busy_until_ms = 0;
  bt_clear_conn();
  wifi_seed_reset();
}

void services_tick(void) {
  const hui_link then = g_radio_start_ok ? HUI_LINK_IDLE : HUI_LINK_FAILED;
  if (g_bt_link == HUI_LINK_STARTING && g_uptime_ms >= g_radio_due_ms[0]) g_bt_link = then;
  if (g_wifi_link == HUI_LINK_STARTING && g_uptime_ms >= g_radio_due_ms[1]) g_wifi_link = then;
  if (g_bt_scanning && (!bt_radio_on() || g_uptime_ms >= g_bt_scan_due_ms)) {
    if (bt_radio_on())
      bt_scan_complete();
    else {
      g_bt_scanning = 0;
      g_bt_scan_due_ms = 0;
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
  }
  if (g_wifi_scanning && (!wifi_radio_on() || g_uptime_ms >= g_wifi_scan_due_ms)) {
    if (wifi_radio_on())
      wifi_scan_complete();
    else {
      g_wifi_scanning = 0;
      g_wifi_scan_due_ms = 0;
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
  }
}

// ---------------------------------------------------------------------------
// Round 14 fake output switching
// ---------------------------------------------------------------------------
void output_reset_runtime(void) {
  g_out_port = HUI_PORT_HEADPHONE;
  g_out_state = HUI_OUT_IDLE;
  g_out_wanted = HUI_PORT_OFF;
  g_out_error = 0;
  g_out_due_ms = 0;
}

bool bt_output_ready(void) {
  return g_bt_supported && g_bt_link == HUI_LINK_CONNECTED && g_bt_conn_addr[0] != 0;
}

// Same preference order as the core choose_port(): a connected Bluetooth
// device, then USB DAC, Balanced, headphones/line out jack (Line Out itself is
// never chosen by plug), then S/PDIF, else headphones.
uint8_t output_choose_by_plug(void) {
  if (bt_output_ready()) return HUI_PORT_BLUETOOTH;
  if ((g_out_jacks & HUI_JACK_USB_DAC) || g_live.kind == HUI_LIVE_USB) return HUI_PORT_USB_DAC;
  if (g_out_jacks & HUI_JACK_BALANCED) return HUI_PORT_BALANCED;
  if (g_out_jacks & (HUI_JACK_HEADSET | HUI_JACK_LINEOUT)) return HUI_PORT_HEADPHONE;
  if (g_out_jacks & HUI_JACK_SPDIF) return HUI_PORT_SPDIF;
  return HUI_PORT_HEADPHONE;
}

void complete_output_request(void) {
  if (g_out_state != HUI_OUT_WORKING) return;
  if (g_uptime_ms < g_out_due_ms) return;
  const uint8_t asked = g_out_wanted;
  uint8_t target = asked;
  int rc = 0;
  const char *why = "";
  if (g_out_result < 0) {
    rc = g_out_result;
    why = rc == HUI_ERR_NOENT ? "Not connected" : "Output unavailable";
  } else if (asked == HUI_PORT_OFF) {
    target = output_choose_by_plug();
  } else {
    switch (asked) {
      case HUI_PORT_HEADPHONE:
        break;
      case HUI_PORT_LINEOUT:
        // Same rule as core player.c port_jacks(PORT_LINEOUT): the 3.5 mm
        // headset jack can be used as Line Out on this player (keep old bit).
        if (!(g_out_jacks & (HUI_JACK_HEADSET | HUI_JACK_LINEOUT))) {
          rc = HUI_ERR_STATE;
          why = "Not connected";
        }
        break;
      case HUI_PORT_BALANCED:
        if (!(g_out_jacks & HUI_JACK_BALANCED)) {
          rc = HUI_ERR_NOENT;
          why = "Not connected";
        }
        break;
      case HUI_PORT_SPDIF:
        if (!(g_out_jacks & HUI_JACK_SPDIF)) {
          rc = HUI_ERR_NOENT;
          why = "Not connected";
        }
        break;
      case HUI_PORT_USB_DAC:
        if (!(g_out_jacks & HUI_JACK_USB_DAC) && g_live.kind != HUI_LIVE_USB) {
          rc = HUI_ERR_NOENT;
          why = "Not connected";
        }
        break;
      case HUI_PORT_BLUETOOTH:
        if (!g_bt_supported) {
          rc = HUI_ERR_UNSUPP;
          why = "Output unavailable";
        } else if (!bt_output_ready()) {
          rc = HUI_ERR_NOENT;
          why = "Not connected";
        }
        break;
      default:
        rc = HUI_ERR_ARG;
        why = "Output unavailable";
        break;
    }
  }
  if (rc < 0) {
    g_out_state = HUI_OUT_FAILED;
    g_out_error = rc;
    push_event(HUI_EV_OUTPUT, (uint32_t)asked, rc, why);
    return;
  }
  const uint8_t old = g_out_port;
  // Moving into Line Out never resumes playback by itself (core ctl_route:
  // resume = false when want == PORT_LINEOUT && old != PORT_LINEOUT; engine
  // c_route keeps STOPPED stopped and turns PLAYING/LOADING into PAUSED).
  if (target == HUI_PORT_LINEOUT && old != HUI_PORT_LINEOUT) {
    bool was_active = g_state == HUI_ENG_PLAYING || g_state == HUI_ENG_LOADING;
    if (g_live.kind != HUI_LIVE_NONE && g_live.playing) was_active = true;
    if (was_active) {
      if (g_state == HUI_ENG_PLAYING || g_state == HUI_ENG_LOADING)
        g_state = HUI_ENG_PAUSED;
      if (g_live.kind != HUI_LIVE_NONE) g_live.playing = 0;
    }
  }
  g_out_port = target;
  g_out_state = HUI_OUT_DONE;
  g_out_error = 0;
  if (target != old) push_event(HUI_EV_PORT, 0, (int32_t)target, "");
  push_event(HUI_EV_OUTPUT, (uint32_t)asked, HUI_OUT_DONE, "");
}

// ---------------------------------------------------------------------------
// Row building
// ---------------------------------------------------------------------------
void row_for_track(int ti, hui_row *out) {
  memset(out, 0, sizeof(*out));
  if (ti < 0 || ti >= g_nTracks) return;
  const TrackData &t = g_tracks[ti];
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
        if (ti >= 0 && ti < g_nTracks) dur += (uint32_t)g_tracks[ti].seconds * 1000u;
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

const char *entry_sort_title(const ListEntry &e) {
  switch (e.kind) {
    case HUI_LIB_SONGS:
      return e.idx < g_nTracks ? g_tracks[e.idx].title : "";
    case HUI_LIB_ALBUMS:
      return e.idx < g_nAlbums ? g_albums[e.idx].name : "";
    case HUI_LIB_ARTISTS:
    case HUI_LIB_ALBUM_ARTISTS:
      return e.idx < g_nArtists ? g_artists[e.idx].name : "";
    case HUI_LIB_GENRES:
      return e.idx < g_nGenres ? g_genres[e.idx].name : "";
    case HUI_LIB_FOLDERS:
      return e.idx < g_nFolders ? g_folders[e.idx].name : "";
    case HUI_LIB_PLAYLISTS:
      return e.idx < g_nPlaylists ? g_playlists[e.idx].name : "";
    default:
      return "";
  }
}

bool entry_matches_search(const ListEntry &e, const char *needle) {
  if (!needle || !needle[0]) return true;
  if (e.kind == HUI_LIB_SONGS) {
    if (e.idx < 0 || e.idx >= g_nTracks) return false;
    const TrackData &t = g_tracks[e.idx];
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

bool g_sort_desc, g_sort_added, g_sort_added_desc;

int cmp_entries(const void *pa, const void *pb) {
  const ListEntry &a = *(const ListEntry *)pa;
  const ListEntry &b = *(const ListEntry *)pb;
  if (g_sort_added) {
    if (a.idx == b.idx) return 0;
    int c = (int)a.idx - (int)b.idx;
    return g_sort_added_desc ? c : -c;
  }
  const char *ta = entry_sort_title(a), *tb = entry_sort_title(b);
  int la = letter_for(ta) == '#', lb = letter_for(tb) == '#';
  int c = la != lb ? la - lb : natcmp_folded(ta, tb);
  if (c == 0) c = (int)a.idx - (int)b.idx;
  return g_sort_desc ? -c : c;
}

// Sort a contiguous range of entries by title (or source order for added sorts).
void sort_entries(ListEntry *e, int n, const hui_query &q) {
  if (n < 2) return;
  g_sort_desc = (q.sort == HUI_SORT_NAME_DOWN);
  g_sort_added = (q.sort == HUI_SORT_ADDED || q.sort == HUI_SORT_ADDED_DOWN);
  g_sort_added_desc = (q.sort == HUI_SORT_ADDED_DOWN);
  qsort(e, (size_t)n, sizeof(ListEntry), cmp_entries);
}

void add_entry(ListEntry *out, int *n, int max, uint8_t kind, int idx) {
  if (*n >= max || idx < 0) return;
  out[*n].kind = kind;
  out[*n].idx = (uint16_t)idx;
  (*n)++;
}

void add_tracks_matching(ListEntry *out, int *n, int max, int (*pred)(int, uint32_t), uint32_t arg) {
  for (int i = 0; i < g_nTracks; i++)
    if (!pred || pred(i, arg)) add_entry(out, n, max, HUI_LIB_SONGS, i);
}

int pred_album(int i, uint32_t id) { return (uint32_t)(g_track_album[i] >= 0 ? 1001 + g_track_album[i] : 0) == id; }
int pred_artist(int i, uint32_t id) { return (uint32_t)(g_track_artist[i] >= 0 ? 2001 + g_track_artist[i] : 0) == id; }
int pred_genre(int i, uint32_t id) { return (uint32_t)(g_track_genre[i] >= 0 ? 3001 + g_track_genre[i] : 0) == id; }

void collect_folder_tracks(int fi, ListEntry *out, int *n, int max) {
  if (fi < 0 || fi >= g_nFolders) return;
  const FolderData &f = g_folders[fi];
  if (f.album_index >= 0) {
    for (int i = 0; i < g_nTracks; i++)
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
        for (int i = 0; i < g_nTracks; i++) add_entry(out, &n, max, HUI_LIB_SONGS, i);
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
            if (strcmp(g_albums[a].artist, g_artists[ai].name) != 0) ok = false;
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
          for (int i = 0; i < g_nTracks; i++)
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
      for (int i = 0; i < g_nTracks; i++)
        if (g_fav[i]) add_entry(out, &n, max, HUI_LIB_SONGS, i);
      sort_entries(out, n, q);
      break;
    }
    case HUI_LIB_RECENT_PLAYED: {
      for (int i = 0; i < g_recent_n; i++) add_entry(out, &n, max, HUI_LIB_SONGS, g_recent[i]);
      break;  // newest first, order is meaningful
    }
    case HUI_LIB_RECENT_ADDED: {
      for (int i = g_nTracks - 1; i >= 0; i--) add_entry(out, &n, max, HUI_LIB_SONGS, i);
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
        for (int i = 0; i < g_nTracks; i++)
          if (g_track_album[i] == ai) add_id(track_id(i));
      break;
    }
    case HUI_LIB_ARTISTS:
    case HUI_LIB_ALBUM_ARTISTS: {
      int ai = artist_index(id);
      if (ai >= 0)
        for (int i = 0; i < g_nTracks; i++)
          if (g_track_artist[i] == ai) add_id(track_id(i));
      break;
    }
    case HUI_LIB_GENRES: {
      int gi = genre_index(id);
      if (gi >= 0)
        for (int i = 0; i < g_nTracks; i++)
          if (g_track_genre[i] == gi) add_id(track_id(i));
      break;
    }
    case HUI_LIB_FOLDERS: {
      int fi = folder_index(id);
      if (fi >= 0) {
        const FolderData &f = g_folders[fi];
        if (f.album_index >= 0) {
          for (int i = 0; i < g_nTracks; i++)
            if (g_track_album[i] == f.album_index) add_id(track_id(i));
        } else {
          for (int i = 0; i < g_nTracks; i++) add_id(track_id(i));
        }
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
      for (int i = 0; i < g_nTracks; i++)
        if (g_fav[i]) add_id(track_id(i));
      break;
    }
    case HUI_LIB_RECENT_PLAYED: {
      for (int i = 0; i < g_recent_n; i++) add_id(track_id(g_recent[i]));
      break;
    }
    case HUI_LIB_RECENT_ADDED: {
      for (int i = g_nTracks - 1; i >= 0; i--) add_id(track_id(i));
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
  return (int32_t)g_tracks[ti].seconds * 1000;
}

void start_current_track(int qidx, bool queue_changed) {
  g_queue_index = qidx;
  g_state = HUI_ENG_PLAYING;
  g_pos_ms = 0;
  uint32_t id = (qidx >= 0 && qidx < g_queue_n) ? g_queue[qidx] : 0;
  if (id) update_recent(id);
  if (id && g_delay_frames > 0) {
    g_track_info_pending = 1;
    g_track_info_id = id;
    g_track_info_due = g_frame_count + (uint32_t)g_delay_frames;
  } else {
    g_track_info_pending = 0;
    g_track_info_id = 0;
  }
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

void reset_art_cache(void) {
  for (int i = 0; i < kArt64Slots; i++) g_art64_id[i] = 0;
  for (int i = 0; i < kArt120Slots; i++) g_art120_id[i] = 0;
  for (int i = 0; i < kArt240Slots; i++) g_art240_id[i] = 0;
  for (int i = 0; i < kArt312Slots; i++) g_art312_id[i] = 0;
  for (int i = 0; i < kArt360Slots; i++) g_art360_id[i] = 0;
  g_art64_hint = g_art120_hint = g_art240_hint = g_art312_hint = g_art360_hint = 0;
  memset(g_pending_art, 0, sizeof(g_pending_art));
}

void reset_all(void) {
  build_library();
  init_playlists();
  init_settings();
  services_reset();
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
  g_scan_hold = 0;
  g_ev_head = g_ev_tail = g_ev_count = 0;
  g_uptime_ms = 0;
  g_frame_count = 0;
  g_clock_unix = kFakeClockDefault;
  g_clock_set = 1;
  g_lyric_count = 0;
  g_lyric_track = 0;
  g_lyric_pending = 0;
  g_track_info_pending = 0;
  g_track_info_id = 0;
  memset(&g_live, 0, sizeof(g_live));
  output_reset_runtime();
  reset_art_cache();
  g_art_requests = 0;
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

bool art_px_valid(int px) {
  return px == 64 || px == 120 || px == 240 || px == 312 || px == 360;
}

uint16_t *art_cache_lookup(uint32_t art, int px, int *slot_out) {
  uint16_t *buf = nullptr;
  uint32_t *ids = nullptr;
  int count = 0, hint = 0;
  switch (px) {
    case 64:  buf = &g_art64_buf[0][0];  ids = g_art64_id;  count = kArt64Slots;  hint = g_art64_hint; break;
    case 120: buf = &g_art120_buf[0][0]; ids = g_art120_id; count = kArt120Slots; hint = g_art120_hint; break;
    case 240: buf = &g_art240_buf[0][0]; ids = g_art240_id; count = kArt240Slots; hint = g_art240_hint; break;
    case 312: buf = &g_art312_buf[0][0]; ids = g_art312_id; count = kArt312Slots; hint = g_art312_hint; break;
    case 360: buf = &g_art360_buf[0][0]; ids = g_art360_id; count = kArt360Slots; hint = g_art360_hint; break;
    default: return nullptr;
  }
  for (int i = 0; i < count; i++)
    if (ids[i] == art) { *slot_out = i; return buf; }
  int slot = count == 1 ? 0 : (hint + 1) % count;
  if (px == 64) g_art64_hint = slot;
  else if (px == 120) g_art120_hint = slot;
  else if (px == 240) g_art240_hint = slot;
  else if (px == 312) g_art312_hint = slot;
  else g_art360_hint = slot;
  fill_art(buf + (size_t)slot * (size_t)px * (size_t)px, px, art);
  ids[slot] = art;
  *slot_out = slot;
  return buf;
}

const uint16_t *art_cache_get(uint32_t art, int px) {
  if (!art || !art_px_valid(px)) return nullptr;
  uint16_t *buf = nullptr;
  uint32_t *ids = nullptr;
  int count = 0;
  switch (px) {
    case 64:  buf = &g_art64_buf[0][0];  ids = g_art64_id;  count = kArt64Slots;  break;
    case 120: buf = &g_art120_buf[0][0]; ids = g_art120_id; count = kArt120Slots; break;
    case 240: buf = &g_art240_buf[0][0]; ids = g_art240_id; count = kArt240Slots; break;
    case 312: buf = &g_art312_buf[0][0]; ids = g_art312_id; count = kArt312Slots; break;
    case 360: buf = &g_art360_buf[0][0]; ids = g_art360_id; count = kArt360Slots; break;
    default: return nullptr;
  }
  for (int i = 0; i < count; i++)
    if (ids[i] == art) return buf + (size_t)i * (size_t)px * (size_t)px;
  return nullptr;
}

int pending_art_index(uint32_t art, int px) {
  for (int i = 0; i < kMaxPendingArt; i++)
    if (g_pending_art[i].used && g_pending_art[i].art == art && g_pending_art[i].px == px) return i;
  return -1;
}

void schedule_art(uint32_t art, int px) {
  int idx = pending_art_index(art, px);
  if (idx >= 0) return;
  for (int i = 0; i < kMaxPendingArt; i++) {
    if (!g_pending_art[i].used) {
      g_pending_art[i].used = 1;
      g_pending_art[i].art = art;
      g_pending_art[i].px = px;
      g_pending_art[i].due_frame = g_frame_count + (uint32_t)g_delay_frames;
      return;
    }
  }
  // Pending table full: drop the oldest request to make room.
  int oldest = 0;
  for (int i = 1; i < kMaxPendingArt; i++)
    if ((int32_t)(g_pending_art[i].due_frame - g_pending_art[oldest].due_frame) < 0) oldest = i;
  g_pending_art[oldest].art = art;
  g_pending_art[oldest].px = px;
  g_pending_art[oldest].due_frame = g_frame_count + (uint32_t)g_delay_frames;
}

const uint16_t *fake_art(uint32_t art, int px) {
  if (!art || !art_px_valid(px)) return nullptr;
  g_art_requests++;
  if (g_art_unavailable) return nullptr;
  // Round 14 follow-up: core lib_thumb serves every 64 px cover at once (made
  // before during scan), so the fake never delays 64 either.
  if (g_delay_frames <= 0 || px == 64) {
    int slot = 0;
    if (!art_cache_lookup(art, px, &slot)) return nullptr;
    // Recompute slot pointer directly.
    switch (px) {
      case 64:  return g_art64_buf[slot];
      case 120: return g_art120_buf[slot];
      case 240: return g_art240_buf[slot];
      case 312: return g_art312_buf[slot];
      case 360: return g_art360_buf[slot];
      default:  return nullptr;
    }
  }
  const uint16_t *cached = art_cache_get(art, px);
  if (cached) return cached;
  schedule_art(art, px);
  return nullptr;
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
  const TrackData &t = g_tracks[ti];
  g_lyric_track = track;
  g_lyric_count = kMaxLyrics;
  for (int i = 0; i < kMaxLyrics; i++) {
    g_lyric_ms[i] = (int64_t)i * 12000;
    snprintf(g_lyric_text[i], sizeof(g_lyric_text[i]), kLines[i], t.title);
  }
}

bool frame_due(uint32_t due) { return (int32_t)(g_frame_count - due) >= 0; }

void finalize_list_slot(int slot) {
  ListSlot &s = g_lists[slot];
  if (!s.used || s.ready) return;
  s.count = build_query(s.q, s.entries, kMaxListRows);
  s.ready = 1;
  push_event(HUI_EV_LIST, (uint32_t)(slot + 1), s.count, "");
}

void process_due(void) {
  for (int i = 0; i < kMaxLists; i++)
    if (g_lists[i].used && !g_lists[i].ready && frame_due(g_lists[i].due_frame))
      finalize_list_slot(i);

  for (int i = 0; i < kMaxPendingArt; i++) {
    PendingArt &p = g_pending_art[i];
    if (!p.used || !frame_due(p.due_frame)) continue;
    p.used = 0;
    int slot = 0;
    art_cache_lookup(p.art, p.px, &slot);
    push_event(HUI_EV_ART, p.art, p.px, "");
  }

  if (g_lyric_pending && frame_due(g_lyric_pending_due)) {
    g_lyric_pending = 0;
    if (g_lyric_pending_ti >= 0 && g_lyric_pending_ti < g_nTracks) {
      build_lyrics(g_lyric_pending_track, g_lyric_pending_ti);
      push_event(HUI_EV_LYRICS, g_lyric_pending_track, g_lyric_count, "");
    } else {
      g_lyric_count = 0;
      g_lyric_track = 0;
      push_event(HUI_EV_LYRICS, g_lyric_pending_track, HUI_ERR_NOENT, "");
    }
  }

  if (g_track_info_pending && frame_due(g_track_info_due)) g_track_info_pending = 0;

  complete_output_request();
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
  g_lyric_pending = 0;
  g_track_info_pending = 0;
  g_bt_link = g_bt_supported ? HUI_LINK_OFF : HUI_LINK_UNAVAILABLE;
  g_wifi_link = g_wifi_supported ? HUI_LINK_OFF : HUI_LINK_UNAVAILABLE;
  g_bt_scanning = 0;
  g_bt_scan_due_ms = 0;
  g_bt_busy_until_ms = 0;
  g_wifi_scanning = 0;
  g_wifi_scan_due_ms = 0;
  bt_clear_conn();
  wifi_clear_conn();
  memset(&g_live, 0, sizeof(g_live));
  output_reset_runtime();
  reset_art_cache();
}

void hui_tick(uint32_t dt_ms) {
  g_uptime_ms += dt_ms;
  g_frame_count++;
  services_tick();
  process_due();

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

  if (g_scan.running && !g_scan_hold) {
    g_scan_acc_ms += (int)dt_ms;
    uint32_t target = (uint32_t)g_nTracks + 4u;
    while (g_scan_acc_ms >= 100) {
      g_scan_acc_ms -= 100;
      g_scan.files += 16;
      if (g_scan.files >= target) {
        g_scan.files = target;
        g_scan.tracks = (uint32_t)g_nTracks;
        g_scan.running = 0;
        push_event(HUI_EV_SCAN, 0, 0, "");
        push_event(HUI_EV_LIBRARY, 0, 0, "");
        break;
      }
      g_scan.tracks = g_scan.files > (uint32_t)g_nTracks ? (uint32_t)g_nTracks : g_scan.files;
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
  out->port = (hui_port)g_out_port;
  out->track_id = (g_queue_index >= 0 && g_queue_index < g_queue_n) ? g_queue[g_queue_index] : 0;
  if (g_live.kind != HUI_LIVE_NONE) {
    out->live = g_live.kind;
    out->state = g_live.playing ? HUI_ENG_PLAYING : HUI_ENG_PAUSED;
    out->track_id = 0;
    out->index = -1;
    out->position_ms = g_live.position_ms;
    out->duration_ms = g_live.duration_ms;
  } else {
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
  }
  out->out = HUI_OUT_PCM;
  out->underruns = 0;
}

void hui_get_live_info(hui_live_info *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->kind = g_live.kind;
  out->playing = g_live.playing;
  out->can_pause = g_live.can_pause;
  out->can_prev = g_live.can_prev;
  out->can_next = g_live.can_next;
  out->can_seek = g_live.can_seek;
  copy_str(out->title, sizeof(out->title), g_live.title);
  copy_str(out->artist, sizeof(out->artist), g_live.artist);
  copy_str(out->format, sizeof(out->format), g_live.format);
  out->position_ms = g_live.position_ms;
  out->duration_ms = g_live.duration_ms;
}

const char *hui_live_source_name(uint8_t kind) {
  switch (kind) {
    case HUI_LIVE_USB: return "USB DAC";
    case HUI_LIVE_AIRPLAY: return "AirPlay";
    case HUI_LIVE_DLNA: return "DLNA";
    default: return "";
  }
}

int hui_get_track(uint32_t id, hui_track *out) {
  if (!out) return HUI_ERR_ARG;
  memset(out, 0, sizeof(*out));
  int ti = track_index(id);
  if (ti < 0) return HUI_ERR_NOENT;
  if (g_track_info_pending && g_track_info_id == id) {
    if (!frame_due(g_track_info_due)) return HUI_ERR_BUSY;
    g_track_info_pending = 0;
  }
  const TrackData &t = g_tracks[ti];
  out->id = id;
  int ai = g_track_artist[ti];
  int bi = g_track_album[ti];
  int gi = g_track_genre[ti];
  out->artist_id = ai >= 0 ? g_artists[ai].id : 0;
  out->album_id = bi >= 0 ? g_albums[bi].id : 0;
  out->art = track_art_id(ti);
  copy_str(out->title, sizeof(out->title), t.title);
  copy_str(out->artist, sizeof(out->artist), t.artist);
  copy_str(out->album, sizeof(out->album), t.album);
  copy_str(out->album_artist, sizeof(out->album_artist), bi >= 0 ? g_albums[bi].artist : t.artist);
  copy_str(out->genre, sizeof(out->genre), gi >= 0 ? g_genres[gi].name : "");
  out->composer[0] = 0;
  out->year = g_lib_mode == 1 ? (uint16_t)(2010 + (bi >= 0 ? bi % 16 : 0))
                              : (uint16_t)(2015 + (ti % 9));
  out->track_no = g_lib_mode == 1 && bi >= 0 ? (uint16_t)(ti - (int)((long long)bi * g_nTracks / (g_nAlbums > 0 ? g_nAlbums : 1)) + 1)
                                             : (uint16_t)((ti % 10) + 1);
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
    if (g_nTracks <= 0) return HUI_ERR_NOENT;
    int n = g_nTracks < kMaxQueue ? g_nTracks : kMaxQueue;
    for (int i = 0; i < n; i++) g_tmp_ids[i] = track_id(i);
    start_queue(g_tmp_ids, n, 0, 0);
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

// ---- output ---------------------------------------------------------------
int hui_output(hui_port port) {
  if ((int)port < 0 || (int)port >= (int)HUI_PORT_COUNT) return HUI_ERR_ARG;
  g_out_state = HUI_OUT_WORKING;
  g_out_wanted = (uint8_t)port;
  g_out_error = 0;
  g_out_due_ms = g_uptime_ms + (uint64_t)(g_out_delay_ms > 0 ? g_out_delay_ms : 0);
  push_event(HUI_EV_OUTPUT, (uint32_t)port, HUI_OUT_WORKING, "");
  return HUI_OK;
}

void hui_get_output(hui_output_status *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->state = g_out_state;
  out->wanted = g_out_wanted;
  out->port = g_out_port;
  out->error = g_out_error;
}

// ---- library play and queue ----------------------------------------------
int hui_play_list(uint32_t list, int row, int shuffle) {
  if (list == 0 || list > (uint32_t)kMaxLists || !g_lists[list - 1].used) return HUI_ERR_ARG;
  ListSlot &slot = g_lists[list - 1];
  if (row < 0 || row >= slot.count) return HUI_ERR_ARG;
  if (!slot.ready) {
    // Not ready yet: rows are unavailable (list_count is 0 until HUI_EV_LIST).
  }
  const ListEntry entry = slot.entries[row];
  uint32_t *ids = g_tmp_ids;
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
  uint32_t *ids = g_tmp_ids;
  int n = collect_tracks(kind, id, ids, kMaxQueue);
  if (n <= 0) return HUI_ERR_NOENT;
  start_queue(ids, n, 0, shuffle);
  return HUI_OK;
}

int hui_enqueue(hui_lib_kind kind, uint32_t id, int where) {
  uint32_t *ids = g_tmp_ids;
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
  uint32_t handle = (uint32_t)(slot + 1);
  if (g_delay_frames <= 0) {
    finalize_list_slot(slot);
  } else {
    s.ready = 0;
    s.due_frame = g_frame_count + (uint32_t)g_delay_frames;
  }
  return handle;
}

int hui_list_ready(uint32_t list) {
  if (list == 0 || list > (uint32_t)kMaxLists || !g_lists[list - 1].used) return 0;
  return g_lists[list - 1].ready ? 1 : 0;
}

int hui_list_count(uint32_t list) {
  if (list == 0 || list > (uint32_t)kMaxLists || !g_lists[list - 1].used) return 0;
  const ListSlot &s = g_lists[list - 1];
  return s.ready ? s.count : 0;
}

int hui_list_rows(uint32_t list, int first, int n, hui_row *out) {
  if (!out || n <= 0) return 0;
  if (list == 0 || list > (uint32_t)kMaxLists || !g_lists[list - 1].used) return 0;
  const ListSlot &s = g_lists[list - 1];
  if (!s.ready || first < 0) return 0;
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
  if (!s.ready) return -1;
  for (int i = 0; i < s.count; i++) {
    if (letter_for(entry_sort_title(s.entries[i])) == letter) return i;
  }
  return -1;
}

void hui_list_close(uint32_t list) {
  if (list == 0 || list > (uint32_t)kMaxLists) return;
  drop_queued_events(HUI_EV_LIST, list, true);
  memset(&g_lists[list - 1], 0, sizeof(g_lists[list - 1]));
}

// ---- art ------------------------------------------------------------------
const uint16_t *hui_art(uint32_t art, int px) { return fake_art(art, px); }

int hui_art_pending(uint32_t art, int px) {
  if (!art || !art_px_valid(px)) return 0;
  return pending_art_index(art, px) >= 0 ? 1 : 0;
}

// ---- lyrics ---------------------------------------------------------------
int hui_lyrics_load(uint32_t track) {
  int ti = track_index(track);
  g_lyric_pending = 0;
  if (ti < 0) {
    g_lyric_count = 0;
    g_lyric_track = 0;
    push_event(HUI_EV_LYRICS, track, HUI_ERR_NOENT, "");
    return HUI_ERR_NOENT;
  }
  if (g_delay_frames <= 0) {
    build_lyrics(track, ti);
    push_event(HUI_EV_LYRICS, track, g_lyric_count, "");
    return HUI_OK;
  }
  g_lyric_count = 0;
  g_lyric_track = track;
  g_lyric_pending = 1;
  g_lyric_pending_track = track;
  g_lyric_pending_ti = ti;
  g_lyric_pending_due = g_frame_count + (uint32_t)g_delay_frames;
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
int hui_lyrics_pending(void) { return g_lyric_pending ? 1 : 0; }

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
  g_scan_hold = 0;
  push_event(HUI_EV_SCAN, 0, 0, "");
  return HUI_OK;
}

int hui_scan_cancel(void) {
  g_scan_hold = 0;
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
  uint32_t *ids = g_tmp_ids;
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
    if (id == HUI_SET_BT_ON)
      bt_apply(value != 0, true);
    else if (id == HUI_SET_WIFI_ON)
      wifi_apply(value != 0, true);
    if (id == HUI_SET_VOLUME_MAX && g_volume > (uint8_t)value) {
      g_volume = (uint8_t)value;
      push_event(HUI_EV_VOLUME, 0, (int32_t)g_volume, "");
    }
    push_event(HUI_EV_SETTING, 0, id, "");
    if (id == HUI_SET_AIRPLAY_ON || id == HUI_SET_DLNA_ON)
      push_event(HUI_EV_SERVICES, 0, 0, "");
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
  if (g_reset_result < 0) return g_reset_result;
  init_settings();
  bt_apply(g_setting[HUI_SET_BT_ON] != 0, true);
  wifi_apply(g_setting[HUI_SET_WIFI_ON] != 0, true);
  push_event(HUI_EV_SETTING, 0, HUI_SET_COUNT, "");
  return g_reset_result;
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
  out->bt = (uint8_t)(g_bt_supported ? 1 : 0);
  out->bt_codecs = (uint8_t)(g_bt_supported ? 1 : 0);
  out->wifi = (uint8_t)(g_wifi_supported ? 1 : 0);
  out->airplay = (uint8_t)(g_wifi_supported ? 1 : 0);
  out->dlna = (uint8_t)(g_wifi_supported ? 1 : 0);
  out->usb_storage = (uint8_t)g_usb_modes;
  out->usb_dac = (uint8_t)((g_out_jacks & HUI_JACK_USB_DAC) || g_live.kind == HUI_LIVE_USB || g_usb_modes ? 1 : 0);
  out->usb_charge = (uint8_t)g_usb_modes;
  out->dsd_dop = 0;
  out->dsd_native = 0;
  out->lineout = (uint8_t)((g_out_jacks & HUI_JACK_LINEOUT) ? 1 : 0);
  out->balanced = (uint8_t)((g_out_jacks & HUI_JACK_BALANCED) ? 1 : 0);
  out->spdif = (uint8_t)((g_out_jacks & HUI_JACK_SPDIF) ? 1 : 0);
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
  out->jacks = g_out_jacks;
  out->cards = 0;
  out->usb_connected = 0;
  out->usb_mode = (hui_usb_mode)g_usb_mode;
  out->bt = g_bt_supported ? g_bt_link : HUI_LINK_UNAVAILABLE;
  out->wifi = g_wifi_supported ? g_wifi_link : HUI_LINK_UNAVAILABLE;
  out->airplay = fake_receiver_running(HUI_SET_AIRPLAY_ON) ? 1 : 0;
  out->dlna = fake_receiver_running(HUI_SET_DLNA_ON) ? 1 : 0;
  if (g_live.kind == HUI_LIVE_USB) {
    out->jacks |= HUI_JACK_USB_DAC;
    out->usb_mode = HUI_USB_DAC;
    out->usb_connected = 1;
  }
  out->wifi_rssi = (g_wifi_link == HUI_LINK_CONNECTED) ? g_wifi_conn_rssi : 0;
  copy_str(out->bt_name, sizeof(out->bt_name),
           g_bt_link == HUI_LINK_CONNECTED ? g_bt_conn_name : "");
  copy_str(out->bt_addr, sizeof(out->bt_addr),
           g_bt_link == HUI_LINK_CONNECTED ? g_bt_conn_addr : "");
  copy_str(out->bt_codec, sizeof(out->bt_codec),
           g_bt_link == HUI_LINK_CONNECTED ? g_bt_conn_codec : "");
  copy_str(out->wifi_ssid, sizeof(out->wifi_ssid),
           g_wifi_link == HUI_LINK_CONNECTED ? g_wifi_conn_ssid : "");
  copy_str(out->wifi_ip, sizeof(out->wifi_ip),
           g_wifi_link == HUI_LINK_CONNECTED ? g_wifi_conn_ip : "");
  out->sleep_left_s = g_sleep_left_s > 0 ? g_sleep_left_s : -1;
  out->bt_scanning = (uint8_t)(g_bt_supported && g_bt_scanning ? 1 : 0);
  out->wifi_scanning = (uint8_t)(g_wifi_supported && g_wifi_scanning ? 1 : 0);
}

int hui_bt_enable(int on) {
  if (!g_bt_supported) return HUI_ERR_UNSUPP;
  g_setting[HUI_SET_BT_ON] = on ? 1 : 0;
  bt_apply(on != 0, true);
  push_event(HUI_EV_SETTING, 0, HUI_SET_BT_ON, "");
  return HUI_OK;
}

int hui_bt_scan(int on) {
  if (!on) {
    bt_stop_scan(true);
    return HUI_OK;
  }
  if (!g_bt_supported) return HUI_ERR_UNSUPP;
  if (!bt_radio_on()) {
    if (g_bt_scanning) {
      g_bt_scanning = 0;
      g_bt_scan_due_ms = 0;
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
    return HUI_ERR_STATE;
  }
  if (g_bt_scanning) return HUI_OK;
  g_bt_scanning = 1;
  g_bt_scan_due_ms = g_uptime_ms + kRadioScanMs;
  push_event(HUI_EV_SERVICES, 0, 0, "");
  return HUI_OK;
}

int hui_bt_devices(hui_bt_device *out, int max) {
  if (!out || max <= 0) return 0;
  if (!bt_radio_on()) return 0;
  int n = g_bt_n < max ? g_bt_n : max;
  for (int i = 0; i < n; i++) {
    memset(&out[i], 0, sizeof(out[i]));
    copy_str(out[i].addr, sizeof(out[i].addr), g_bt_dev[i].addr);
    copy_str(out[i].name, sizeof(out[i].name), g_bt_dev[i].name);
    out[i].paired = g_bt_dev[i].paired;
    out[i].connected = g_bt_dev[i].connected;
    out[i].audio = g_bt_dev[i].audio;
  }
  return n;
}

int hui_bt_pair(const char *addr) {
  if (!g_bt_supported) return HUI_ERR_UNSUPP;
  if (!addr || !addr[0]) return HUI_ERR_ARG;
  if (!bt_radio_on()) return HUI_ERR_STATE;
  if (g_bt_busy_until_ms > g_uptime_ms) return HUI_ERR_BUSY;
  if (g_bt_link == HUI_LINK_CONNECTED && strcmp(g_bt_conn_addr, addr) == 0) return HUI_OK;
  int idx = bt_find(addr);
  if (idx < 0) return HUI_ERR_NOENT;
  bt_stop_scan(true);
  bt_link_device(idx);  // pair already connects; a connect() right after sees BUSY
  g_bt_busy_until_ms = g_uptime_ms + 1;
  return HUI_OK;
}

int hui_bt_connect(const char *addr) {
  if (!g_bt_supported) return HUI_ERR_UNSUPP;
  if (!addr || !addr[0]) return HUI_ERR_ARG;
  if (!bt_radio_on()) return HUI_ERR_STATE;
  if (g_bt_busy_until_ms > g_uptime_ms) return HUI_ERR_BUSY;
  int idx = bt_find(addr);
  if (idx < 0) return HUI_ERR_NOENT;
  if (g_bt_link == HUI_LINK_CONNECTED && strcmp(g_bt_conn_addr, addr) == 0) return HUI_OK;
  bt_stop_scan(true);
  bt_link_device(idx);
  return HUI_OK;
}

int hui_bt_disconnect(const char *addr) {
  if (!g_bt_supported) return HUI_ERR_UNSUPP;
  if (!addr || !addr[0]) return HUI_ERR_ARG;
  if (bt_find(addr) < 0) return HUI_ERR_NOENT;
  if (g_bt_link == HUI_LINK_CONNECTED && strcmp(g_bt_conn_addr, addr) == 0) {
    bt_link_clear();
    push_event(HUI_EV_BT_LIST, 0, bt_visible_count(), "");
    push_event(HUI_EV_SERVICES, 0, 0, "");
  }
  return HUI_OK;
}

int hui_bt_forget(const char *addr) {
  if (!g_bt_supported) return HUI_ERR_UNSUPP;
  if (!addr || !addr[0]) return HUI_ERR_ARG;
  int idx = bt_find(addr);
  if (idx < 0) return HUI_ERR_NOENT;
  if (g_bt_link == HUI_LINK_CONNECTED && strcmp(g_bt_conn_addr, addr) == 0) bt_link_clear();
  for (int i = idx; i < g_bt_n - 1; i++) g_bt_dev[i] = g_bt_dev[i + 1];
  g_bt_n--;
  push_event(HUI_EV_BT_LIST, 0, bt_visible_count(), "");
  push_event(HUI_EV_SERVICES, 0, 0, "");
  return HUI_OK;
}

int hui_wifi_enable(int on) {
  if (!g_wifi_supported) return HUI_ERR_UNSUPP;
  g_setting[HUI_SET_WIFI_ON] = on ? 1 : 0;
  wifi_apply(on != 0, true);
  push_event(HUI_EV_SETTING, 0, HUI_SET_WIFI_ON, "");
  return HUI_OK;
}

int hui_wifi_scan(void) {
  if (!g_wifi_supported) {
    if (g_wifi_scanning) {
      g_wifi_scanning = 0;
      g_wifi_scan_due_ms = 0;
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
    return HUI_ERR_UNSUPP;
  }
  if (!wifi_radio_on()) {
    if (g_wifi_scanning) {
      g_wifi_scanning = 0;
      g_wifi_scan_due_ms = 0;
      push_event(HUI_EV_SERVICES, 0, 0, "");
    }
    return HUI_ERR_STATE;
  }
  if (g_wifi_scanning) return HUI_OK;
  g_wifi_scanning = 1;
  g_wifi_scan_due_ms = g_uptime_ms + kRadioScanMs;
  push_event(HUI_EV_SERVICES, 0, 0, "");
  return HUI_OK;
}

int hui_wifi_networks(hui_wifi_net *out, int max) {
  if (!out || max <= 0) return 0;
  return wifi_visible_list(out, max);
}

int hui_wifi_connect(const char *ssid, const char *password) {
  if (!g_wifi_supported) return HUI_ERR_UNSUPP;
  if (!ssid || !ssid[0] || strlen(ssid) > 32) return HUI_ERR_ARG;
  if (!wifi_radio_on()) return HUI_ERR_STATE;
  int idx = wifi_find(ssid);
  if (idx < 0) return HUI_ERR_NOENT;
  FakeWifiState &n = g_wifi_net[idx];
  if (n.secured && !n.saved && (!password || !password[0])) return HUI_ERR_ARG;
  for (int i = 0; i < g_wifi_n; i++) g_wifi_net[i].connected = 0;
  n.connected = 1;
  n.saved = 1;
  g_wifi_link = HUI_LINK_CONNECTED;
  copy_str(g_wifi_conn_ssid, sizeof(g_wifi_conn_ssid), n.ssid);
  copy_str(g_wifi_conn_ip, sizeof(g_wifi_conn_ip), "192.168.1.42");
  g_wifi_conn_rssi = (g_wifi_has_scan && n.seen && n.scan_rssi) ? n.scan_rssi : -55;
  push_event(HUI_EV_WIFI_LIST, 0, wifi_visible_list(nullptr, 0), "");
  push_event(HUI_EV_SERVICES, 0, 0, "");
  return HUI_OK;
}

int hui_wifi_forget(const char *ssid) {
  if (!g_wifi_supported) return HUI_ERR_UNSUPP;
  if (!ssid || !ssid[0]) return HUI_ERR_ARG;
  if (!wifi_radio_on()) return HUI_ERR_STATE;
  int idx = wifi_find(ssid);
  if (idx < 0) return HUI_ERR_NOENT;
  FakeWifiState &n = g_wifi_net[idx];
  bool was_connected = n.connected != 0;
  n.saved = 0;
  n.connected = 0;
  if (was_connected) {
    wifi_clear_conn();
    if (g_wifi_link == HUI_LINK_CONNECTED) g_wifi_link = HUI_LINK_IDLE;
  }
  push_event(HUI_EV_WIFI_LIST, 0, wifi_visible_list(nullptr, 0), "");
  push_event(HUI_EV_SERVICES, 0, 0, "");
  return HUI_OK;
}

int hui_set_usb_mode(hui_usb_mode mode) {
  if (!g_usb_modes) return HUI_ERR_UNSUPP;
  g_usb_mode = (int)mode;
  return HUI_OK;
}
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

void hui_activity(void) {}
void hui_screen(int) {}
int hui_power_off(void) { return g_power_result; }
int hui_reboot(void) { return g_power_result; }

int hui_set_clock(int64_t unix_seconds) {
  // Same accepted range as svc_set_clock (2020-01-01 .. 2037-12-31, 32-bit time).
  if (unix_seconds < 1577836800LL || unix_seconds > 2145916799LL) return HUI_ERR_ARG;
  g_clock_unix = unix_seconds;
  g_clock_set = 1;
  return HUI_OK;
}

int64_t hui_get_clock(void) { return g_clock_unix; }

// ---- fake provider test controls ------------------------------------------
void hui_fake_set_delay_frames(int frames) {
  if (frames < 0) frames = 0;
  if (frames > kMaxDelayFrames) frames = kMaxDelayFrames;
  g_delay_frames = frames;
}

int hui_fake_delay_frames(void) { return g_delay_frames; }

void hui_fake_reset_stats(void) { g_art_requests = 0; }

uint32_t hui_fake_art_requests(void) { return g_art_requests; }

void hui_fake_set_power_result(int rc) { g_power_result = rc; }
void hui_fake_set_reset_result(int rc) { g_reset_result = rc; }

void hui_fake_set_art_unavailable(int on) {
  g_art_unavailable = on ? 1 : 0;
  if (g_art_unavailable) {
    memset(g_pending_art, 0, sizeof(g_pending_art));
    for (int i = 0; i < kArt64Slots; i++) g_art64_id[i] = 0;
    for (int i = 0; i < kArt120Slots; i++) g_art120_id[i] = 0;
    for (int i = 0; i < kArt240Slots; i++) g_art240_id[i] = 0;
    for (int i = 0; i < kArt312Slots; i++) g_art312_id[i] = 0;
    for (int i = 0; i < kArt360Slots; i++) g_art360_id[i] = 0;
  }
}

void hui_fake_set_radio_caps(int bt, int wifi) {
  int nbt = bt ? 1 : 0, nwifi = wifi ? 1 : 0;
  if (nbt == g_bt_supported && nwifi == g_wifi_supported) return;
  g_bt_supported = nbt;
  g_wifi_supported = nwifi;
  bt_apply(g_bt_supported && g_setting[HUI_SET_BT_ON] > 0, true);
  wifi_apply(g_wifi_supported && g_setting[HUI_SET_WIFI_ON] > 0, true);
}

void hui_fake_set_radio_start(int ms, int ok) {
  g_radio_start_ms = ms;
  g_radio_start_ok = ok;
}

void hui_fake_set_usb_modes(int on) {
  g_usb_modes = on ? 1 : 0;
  g_usb_mode = HUI_USB_STORAGE;
}

int hui_fake_bt_scan_ms(void) {
  if (!g_bt_scanning) return 0;
  if (g_uptime_ms >= g_bt_scan_due_ms) return 0;
  uint64_t left = g_bt_scan_due_ms - g_uptime_ms;
  return left > 0x7FFFFFFFull ? 0x7FFFFFFF : (int)left;
}

int hui_fake_wifi_scan_ms(void) {
  if (!g_wifi_scanning) return 0;
  if (g_uptime_ms >= g_wifi_scan_due_ms) return 0;
  uint64_t left = g_wifi_scan_due_ms - g_uptime_ms;
  return left > 0x7FFFFFFFull ? 0x7FFFFFFF : (int)left;
}

void hui_fake_set_scan_status(int running, uint32_t files, uint32_t tracks,
                              uint32_t failed, const char *folder) {
  g_scan.running = running ? 1 : 0;
  g_scan.files = files;
  g_scan.tracks = tracks;
  g_scan.failed = failed;
  copy_str(g_scan.folder, sizeof(g_scan.folder), folder ? folder : "");
  g_scan_acc_ms = 0;
  g_scan_hold = running ? 1 : 0;
  push_event(HUI_EV_SCAN, 0, 0, "");
}

void hui_fake_set_live_info(uint8_t kind, int playing, int can_pause, int can_prev,
                            int can_next, int can_seek, const char *title,
                            const char *artist, const char *format,
                            int64_t position_ms, int64_t duration_ms) {
  memset(&g_live, 0, sizeof(g_live));
  if (kind == HUI_LIVE_NONE) return;
  g_live.kind = kind;
  g_live.playing = (uint8_t)(playing ? 1 : 0);
  g_live.can_pause = (uint8_t)(can_pause ? 1 : 0);
  g_live.can_prev = (uint8_t)(can_prev ? 1 : 0);
  g_live.can_next = (uint8_t)(can_next ? 1 : 0);
  g_live.can_seek = (uint8_t)(can_seek ? 1 : 0);
  copy_str(g_live.title, sizeof(g_live.title), title ? title : "");
  copy_str(g_live.artist, sizeof(g_live.artist), artist ? artist : "");
  copy_str(g_live.format, sizeof(g_live.format), format ? format : "");
  g_live.position_ms = position_ms;
  g_live.duration_ms = duration_ms;
}

void hui_fake_clear_live(void) { memset(&g_live, 0, sizeof(g_live)); }

void hui_fake_set_output_jacks(uint8_t jack_bits) { g_out_jacks = jack_bits; }

void hui_fake_set_output_result(int rc) { g_out_result = rc; }

void hui_fake_set_output_delay_ms(int ms) {
  g_out_delay_ms = ms > 0 ? ms : 0;
}

void hui_fake_set_output_bt(int connected, const char *name) {
  g_bt_scanning = 0;
  g_bt_scan_due_ms = 0;
  for (int i = 0; i < g_bt_n; i++) g_bt_dev[i].connected = 0;
  if (!g_bt_supported) {
    g_bt_link = HUI_LINK_UNAVAILABLE;
    bt_clear_conn();
    return;
  }
  g_setting[HUI_SET_BT_ON] = 1;
  if (!connected) {
    g_bt_link = HUI_LINK_IDLE;  // on but not connected
    bt_clear_conn();
    return;
  }
  int idx = bt_find(kFakeOutputBtAddr);
  if (idx < 0) {
    if (g_bt_n >= kMaxBtDevices) {
      idx = g_bt_n - 1;
    } else {
      idx = g_bt_n++;
    }
    memset(&g_bt_dev[idx], 0, sizeof(g_bt_dev[idx]));
    copy_str(g_bt_dev[idx].addr, sizeof(g_bt_dev[idx].addr), kFakeOutputBtAddr);
  }
  copy_str(g_bt_dev[idx].name, sizeof(g_bt_dev[idx].name),
           (name && name[0]) ? name : "Bluetooth Device");
  g_bt_dev[idx].paired = 1;
  g_bt_dev[idx].connected = 1;
  g_bt_dev[idx].audio = 1;
  g_bt_link = HUI_LINK_CONNECTED;
  copy_str(g_bt_conn_addr, sizeof(g_bt_conn_addr), g_bt_dev[idx].addr);
  copy_str(g_bt_conn_name, sizeof(g_bt_conn_name), g_bt_dev[idx].name);
  copy_str(g_bt_conn_codec, sizeof(g_bt_conn_codec), bt_codec_label());
}

void hui_fake_set_large_library(int albums, int songs) {
  if (albums == -1 && songs == 0) {
    g_lib_mode = 3;
    g_gen_albums = 0;
    g_gen_songs = 0;
  } else if (albums <= 0 && songs <= 0) {
    g_lib_mode = 0;
    g_gen_albums = 0;
    g_gen_songs = 0;
  } else if (songs <= 0) {
    g_lib_mode = 2;
    g_gen_albums = 0;
    g_gen_songs = 0;
  } else {
    if (albums < 1) albums = 1;
    if (albums > kMaxAlbums) albums = kMaxAlbums;
    if (songs > kMaxTracks) songs = kMaxTracks;
    g_lib_mode = 1;
    g_gen_albums = albums;
    g_gen_songs = songs;
  }
  build_library();
  init_playlists();
  drop_queued_events(HUI_EV_LIST, 0, false);
  memset(g_lists, 0, sizeof(g_lists));
  g_queue_n = 0;
  g_queue_index = -1;
  g_state = HUI_ENG_STOPPED;
  g_pos_ms = 0;
  g_lyric_count = 0;
  g_lyric_track = 0;
  g_lyric_pending = 0;
  g_track_info_pending = 0;
  g_track_info_id = 0;
  reset_art_cache();
  push_event(HUI_EV_LIBRARY, 0, 0, "");
}

void hui_fake_set_empty_library(int on) {
  if (on) {
    g_lib_mode = 2;
    g_gen_albums = 0;
    g_gen_songs = 0;
  } else {
    g_lib_mode = 0;
    g_gen_albums = 0;
    g_gen_songs = 0;
  }
  build_library();
  init_playlists();
  drop_queued_events(HUI_EV_LIST, 0, false);
  memset(g_lists, 0, sizeof(g_lists));
  g_queue_n = 0;
  g_queue_index = -1;
  g_state = HUI_ENG_STOPPED;
  g_pos_ms = 0;
  g_lyric_count = 0;
  g_lyric_track = 0;
  g_lyric_pending = 0;
  g_track_info_pending = 0;
  g_track_info_id = 0;
  reset_art_cache();
  push_event(HUI_EV_LIBRARY, 0, 0, "");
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
