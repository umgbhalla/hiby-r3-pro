// halo_ui_data_core.cpp - optional core adapter for halo_ui_data.h.
//
// Compile-time disabled until the core is linked:
//   -DHALO_UI_DATA_CORE_ADAPTER -I app/core/include
// and link the app/core objects.  Without that define this file is an empty
// translation unit, so the normal Halo port build uses halo_ui_data_fake.cpp and
// never needs app/core headers.  This adapter only calls app/core/include/player_api.h
// (never engine/library/services headers); the UI still includes only halo_ui_data.h.
//
// Mapping notes:
//  - hui_* enums and structs mirror core_types.h so the casts below are exact.
//  - hui_query -> lib_query, hui_row <- lib_row, hui_track <- lib_track.
//  - hui_list_* -> pl_list_*; the row count arrives with PL_EV_LIST (call
//    hui_poll_event every frame while lists are open).
//  - hui_get_services.storage/diagnostics fields not in player_api.h are 0;
//    fill them from halo-system/halo-diagnostics when wiring the device UI.
#if defined(HALO_UI_DATA_CORE_ADAPTER)

#include "halo_ui_data.h"
#include "player_api.h"

#include <stdio.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

namespace {

struct OpenList {
  uint32_t handle;
  int count;
  uint8_t ready;
};

struct PendingArt {
  uint8_t used;
  uint32_t art;
  uint16_t px;
};

// ABI used by the weak pl_get_live_info call: must match pl_live_info in
// player_api.h exactly (asserted below): svc_live kind (enum int, 4 bytes),
// five flag bytes, title[128], artist[128], format[64], two int64_t times.
// Declared with a local identifier and the real symbol name as weak so this
// adapter still builds/links before core defines pl_get_live_info (fallback
// below) and resolves to the strong core symbol when it is present.
struct UiLiveInfoAbi {
  svc_live kind;
  uint8_t playing, can_pause, can_prev, can_next, can_seek;
  char title[128], artist[128], format[64];
  int64_t position_ms, duration_ms;
};
static_assert(sizeof(UiLiveInfoAbi) == sizeof(pl_live_info), "pl_live_info size");
static_assert(alignof(UiLiveInfoAbi) == alignof(pl_live_info), "pl_live_info align");
static_assert(offsetof(UiLiveInfoAbi, kind) == offsetof(pl_live_info, kind), "pl kind");
static_assert(offsetof(UiLiveInfoAbi, playing) == offsetof(pl_live_info, playing), "pl playing");
static_assert(offsetof(UiLiveInfoAbi, can_pause) == offsetof(pl_live_info, can_pause), "pl can_pause");
static_assert(offsetof(UiLiveInfoAbi, can_prev) == offsetof(pl_live_info, can_prev), "pl can_prev");
static_assert(offsetof(UiLiveInfoAbi, can_next) == offsetof(pl_live_info, can_next), "pl can_next");
static_assert(offsetof(UiLiveInfoAbi, can_seek) == offsetof(pl_live_info, can_seek), "pl can_seek");
static_assert(offsetof(UiLiveInfoAbi, title) == offsetof(pl_live_info, title), "pl title");
static_assert(offsetof(UiLiveInfoAbi, artist) == offsetof(pl_live_info, artist), "pl artist");
static_assert(offsetof(UiLiveInfoAbi, format) == offsetof(pl_live_info, format), "pl format");
static_assert(offsetof(UiLiveInfoAbi, position_ms) == offsetof(pl_live_info, position_ms), "pl pos");
static_assert(offsetof(UiLiveInfoAbi, duration_ms) == offsetof(pl_live_info, duration_ms), "pl dur");

// ABI used by the weak pl_get_output call: matches pl_output_status in the
// core's player_api.h (state/wanted/port are 4-byte enums, error int32_t; no
// padding, size 16). Older player_api.h copies do not name pl_output_status
// yet, so the local struct is pinned field-by-field below; it stays exact with
// the declared core type.
struct UiOutputStatusAbi {
  int state;
  int wanted;
  int port;
  int32_t error;
};
static_assert(sizeof(UiOutputStatusAbi) == 16, "pl_output_status size");
static_assert(alignof(UiOutputStatusAbi) == 4, "pl_output_status align");
static_assert(offsetof(UiOutputStatusAbi, state) == 0, "pl_out state");
static_assert(offsetof(UiOutputStatusAbi, wanted) == 4, "pl_out wanted");
static_assert(offsetof(UiOutputStatusAbi, port) == 8, "pl_out port");
static_assert(offsetof(UiOutputStatusAbi, error) == 12, "pl_out error");

OpenList g_lists[8];
PendingArt g_pending_art[64];
int g_language;
bool g_silent;
int g_lyrics_count;
uint32_t g_lyrics_track;
uint8_t g_lyrics_loading;

bool art_px_valid(int px) {
  return px == 64 || px == 120 || px == 240 || px == 312 || px == 360;
}

int pending_art_find(uint32_t art, int px) {
  for (int i = 0; i < 64; i++)
    if (g_pending_art[i].used && g_pending_art[i].art == art && g_pending_art[i].px == (uint16_t)px)
      return i;
  return -1;
}

void pending_art_mark(uint32_t art, int px) {
  if (!art || !art_px_valid(px) || pending_art_find(art, px) >= 0) return;
  for (int i = 0; i < 64; i++) {
    if (!g_pending_art[i].used) {
      g_pending_art[i].used = 1;
      g_pending_art[i].art = art;
      g_pending_art[i].px = (uint16_t)px;
      return;
    }
  }
  // Table full: drop the first entry; it will be requested again by the UI.
  g_pending_art[0].art = art;
  g_pending_art[0].px = (uint16_t)px;
}

void pending_art_clear(uint32_t art, int px) {
  for (int i = 0; i < 64; i++) {
    if (!g_pending_art[i].used) continue;
    if (g_pending_art[i].art != art) continue;
    if (px > 0 && g_pending_art[i].px != (uint16_t)px) continue;
    g_pending_art[i].used = 0;
  }
}

void copy_str(char *dst, size_t cap, const char *src) {
  if (!cap) return;
  if (!src) src = "";
  size_t i = 0;
  for (; i + 1 < cap && src[i]; i++) dst[i] = src[i];
  dst[i] = 0;
}

OpenList *find_list(uint32_t handle) {
  for (int i = 0; i < 8; i++)
    if (g_lists[i].handle == handle && handle != 0) return &g_lists[i];
  return nullptr;
}

void convert_row(const lib_row &in, hui_row *out) {
  memset(out, 0, sizeof(*out));
  out->id = in.id;
  out->kind = (hui_lib_kind)in.kind;
  out->art = in.art;
  out->duration_ms = in.duration_ms;
  out->count = in.count;
  out->track_no = in.track_no;
  out->favorite = in.favorite;
  out->missing = in.missing;
  out->letter = in.letter;
  copy_str(out->title, sizeof(out->title), in.title);
  copy_str(out->subtitle, sizeof(out->subtitle), in.subtitle);
}

void convert_track(const lib_track &in, hui_track *out) {
  memset(out, 0, sizeof(*out));
  out->id = in.id;
  out->album_id = in.album_id;
  out->artist_id = in.artist_id;
  out->art = in.art;
  copy_str(out->title, sizeof(out->title), in.tags.title);
  copy_str(out->artist, sizeof(out->artist), in.tags.artist);
  copy_str(out->album, sizeof(out->album), in.tags.album);
  copy_str(out->album_artist, sizeof(out->album_artist), in.tags.album_artist);
  copy_str(out->genre, sizeof(out->genre), in.tags.genre);
  copy_str(out->composer, sizeof(out->composer), in.tags.composer);
  out->year = in.tags.year;
  out->track_no = in.tags.track_no;
  out->disc_no = in.tags.disc_no;
  out->rg_track_cdb = in.tags.rg.track_cdb;
  out->rg_album_cdb = in.tags.rg.album_cdb;
  out->rg_track_peak = in.tags.rg.track_peak;
  out->rg_album_peak = in.tags.rg.album_peak;
  out->codec = (hui_codec)in.codec;
  out->bitrate = in.bitrate;
  out->duration_ms = in.duration_ms;
  out->file_rate = in.fmt.rate;
  out->file_bits = in.fmt.bits;
  out->file_channels = in.fmt.channels;
  out->file_size = in.file_size;
  out->favorite = in.favorite;
  out->has_lyrics = in.has_lyrics;
  copy_str(out->path, sizeof(out->path), in.path);
}

// ---- settings catalogue (same labels/options as the fake provider) --------
// Same order/names as app/core pl_eq_preset_name() and UI2-SPEC v2; row 0 is
// the user's own, row 9 is Flat.
const char *const kEqPresetNames[10] = {"Custom", "Pop", "Blues", "Classic", "Jazz",
                                        "Rock",   "Dance", "Metal", "Voice", "Flat"};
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
const char *const kOptHeadphoneEq[1] = {"Off"};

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
    HUI_DEF_ROW(HUI_SET_HEADPHONE_EQ, "headphone_eq", "Headphone EQ", HUI_SET_CHOICE, 0, 0, 1, 0, 1, kOptHeadphoneEq, 0, nullptr, 0, "ParametricEQ.txt files go into the folder EQ on the card"),
    HUI_DEF_ROW(HUI_SET_CROSSFEED, "crossfeed", "Crossfeed", HUI_SET_CHOICE, 0, 3, 1, 0, 4, kOptCrossfeed, 0, nullptr, 0, "For headphones"),
    HUI_DEF_ROW(HUI_SET_DSD_GAIN, "dsd_gain", "DSD Gain", HUI_SET_CHOICE, 0, 6, 1, 0, 7, kOptDsdGain, 0, nullptr, 0, "Only when DSD is converted to PCM"),
};
#undef HUI_DEF_ROW

// Headphone EQ: the options are Off and the files in the folder EQ.
pl_eq_file g_eq_file[PL_EQ_FILES];

const hui_setting_def *headphone_eq_def() {
  static hui_setting_def d;
  static const char *opt[PL_EQ_FILES + 1];
  const int n = pl_eq_files(g_eq_file, PL_EQ_FILES);
  d = kDefs[HUI_SET_HEADPHONE_EQ];
  opt[0] = kOptHeadphoneEq[0];
  for (int i = 0; i < n; i++) {
    opt[i + 1] = g_eq_file[i].name;
    if (!g_eq_file[i].ok) d.disabled_options |= 2u << i;
  }
  d.options = opt;
  d.option_count = (uint8_t)(n + 1);
  d.max = n;
  return &d;
}

int cfg_for_setting(uint8_t id) {
  switch (id) {
    case HUI_SET_EQ_ON:       return CFG_EQ_ON;
    case HUI_SET_EQ_PRESET:   return CFG_EQ_PRESET;
    case HUI_SET_EQ_B0:       return CFG_EQ_B0;
    case HUI_SET_EQ_B1:       return CFG_EQ_B1;
    case HUI_SET_EQ_B2:       return CFG_EQ_B2;
    case HUI_SET_EQ_B3:       return CFG_EQ_B3;
    case HUI_SET_EQ_B4:       return CFG_EQ_B4;
    case HUI_SET_EQ_B5:       return CFG_EQ_B5;
    case HUI_SET_EQ_B6:       return CFG_EQ_B6;
    case HUI_SET_EQ_B7:       return CFG_EQ_B7;
    case HUI_SET_EQ_B8:       return CFG_EQ_B8;
    case HUI_SET_EQ_B9:       return CFG_EQ_B9;
    case HUI_SET_DSD_MODE:    return CFG_DSD_MODE;
    case HUI_SET_GAIN:        return CFG_GAIN;
    case HUI_SET_DAC_FILTER:  return CFG_FILTER;
    case HUI_SET_BALANCE:     return CFG_BALANCE;
    case HUI_SET_VOLUME_MAX:  return CFG_VOLUME_MAX;
    case HUI_SET_GAPLESS:     return CFG_GAPLESS;
    case HUI_SET_REPLAYGAIN:  return CFG_REPLAYGAIN;
    case HUI_SET_SHUFFLE:     return CFG_SHUFFLE;
    case HUI_SET_REPEAT:      return CFG_REPEAT;
    case HUI_SET_USB_MODE:    return CFG_USB_MODE;
    case HUI_SET_BT_ON:       return CFG_BT_ON;
    case HUI_SET_BT_CODEC:    return CFG_BT_CODEC;
    case HUI_SET_WIFI_ON:     return CFG_WIFI_ON;
    case HUI_SET_SCAN_AUTO:   return CFG_SCAN_AUTO;
    case HUI_SET_RESUME:      return CFG_RESUME;
    case HUI_SET_UNPLUG_PAUSE:return CFG_UNPLUG_PAUSE;
    case HUI_SET_FOLDER_SKIP: return CFG_FOLDER_SKIP;
    case HUI_SET_KEYS_SCREEN_OFF: return CFG_KEYS_SCREEN_OFF;
    case HUI_SET_HEADSET_KEYS:return CFG_HEADSET_KEYS;
    case HUI_SET_IDLE_OFF_MIN:return CFG_IDLE_OFF_MIN;
    case HUI_SET_LED:         return CFG_LED;
    case HUI_SET_CLOCK_24H:   return CFG_CLOCK_24H;
    case HUI_SET_TZ_MINUTES:  return CFG_TZ_MIN;
    case HUI_SET_AIRPLAY_ON:  return CFG_AIRPLAY_ON;
    case HUI_SET_DLNA_ON:     return CFG_DLNA_ON;
    case HUI_SET_WIDTH:       return CFG_WIDTH;
    case HUI_SET_SPEED:       return CFG_SPEED;
    case HUI_SET_FADE_MS:     return CFG_FADE_MS;
    case HUI_SET_TONE_ON:     return CFG_TONE_ON;
    case HUI_SET_TONE_0:      return CFG_TONE_0;
    case HUI_SET_TONE_1:      return CFG_TONE_1;
    case HUI_SET_TONE_2:      return CFG_TONE_2;
    case HUI_SET_TONE_3:      return CFG_TONE_3;
    case HUI_SET_TONE_4:      return CFG_TONE_4;
    case HUI_SET_TONE_5:      return CFG_TONE_5;
    case HUI_SET_TONE_6:      return CFG_TONE_6;
    case HUI_SET_TONE_7:      return CFG_TONE_7;
    case HUI_SET_TONE_8:      return CFG_TONE_8;
    case HUI_SET_TONE_9:      return CFG_TONE_9;
    case HUI_SET_CROSSFEED:   return CFG_CROSSFEED;
    case HUI_SET_DSD_GAIN:    return CFG_DSD_GAIN;
    default:                  return -1;
  }
}

const uint32_t kSleepMinutes[6] = {0, 15, 30, 45, 60, 90};

int sleep_choice_for_minutes(int minutes) {
  for (int i = 0; i < 6; i++)
    if ((int)kSleepMinutes[i] == minutes) return i;
  return 0;
}

}  // namespace

// Mach-O adds a leading underscore to C symbols; ELF (the device) does not.
#if defined(__APPLE__)
#define UI_PL_GET_LIVE_INFO_ASM "_pl_get_live_info"
#define UI_PL_GET_OUTPUT_ASM "_pl_get_output"
#else
#define UI_PL_GET_LIVE_INFO_ASM "pl_get_live_info"
#define UI_PL_GET_OUTPUT_ASM "pl_get_output"
#endif
extern "C" void ui_pl_get_live_info(UiLiveInfoAbi *out)
    __asm__(UI_PL_GET_LIVE_INFO_ASM) __attribute__((weak));
extern "C" void ui_pl_get_output(UiOutputStatusAbi *out)
    __asm__(UI_PL_GET_OUTPUT_ASM) __attribute__((weak));

static int g_cap;   // the highest volume limit the owner allows, in percent, 0: none

static int32_t set_setting(cfg_id id, int32_t v) {
  if (g_cap && id == CFG_VOLUME_MAX && v > g_cap) v = g_cap;
  return pl_set_setting(id, v);
}

static void keep_cap(void) {
  if (g_cap && pl_setting(CFG_VOLUME_MAX) > g_cap) pl_set_setting(CFG_VOLUME_MAX, g_cap);
}

// Switch off or restart. /tmp/poweroff tells app/test/ui_data_player.sh to start nothing more when this
// program ends. Without services init is asked directly; its SIGTERM ends us the usual way.
static int power_down(bool restart) {
#if defined(__mips__)
  int rc = HUI_OK;
  close(open("/tmp/poweroff", O_WRONLY | O_CREAT | O_CLOEXEC, 0644));
  rc = restart ? pl_reboot() : pl_power_off();
  if (rc == HUI_ERR_STATE) {  // no services: ask init directly
    // sync() can hang for ever on a broken card, so it runs beside the shutdown and gets 10 s
    char sh[] = "sh", c[] = "-c", cmd[200];
    snprintf(cmd, sizeof cmd, "(sync; >/tmp/synced) & n=0; while [ ! -e /tmp/synced ] && [ $n -lt 10 ]; do sleep 1; n=$((n+1)); done; "
             "[ -e /tmp/synced ] && exec /sbin/%s; exec /sbin/%s -n", restart ? "reboot" : "poweroff", restart ? "reboot" : "poweroff");
    char *argv[] = {sh, c, cmd, nullptr};
    extern char **environ;
    pid_t pid;
    if (posix_spawn(&pid, "/bin/sh", nullptr, nullptr, argv, environ) != 0) rc = HUI_ERR_IO;
  }
  if (rc < 0) unlink("/tmp/poweroff");
  return rc;
#else
  return restart ? pl_reboot() : pl_power_off();
#endif
}

extern "C" {

void hui_init(void) {
  memset(g_lists, 0, sizeof(g_lists));
  memset(g_pending_art, 0, sizeof(g_pending_art));
  g_language = 0;
  g_lyrics_count = 0;
  g_lyrics_track = 0;
  g_lyrics_loading = 0;
  // Silent until the owner has approved sound on this unit: then /ui_data/sound_on exists. A number in
  // that file is the volume limit in percent; an empty or odd file means 49. Silent
  // mode plays at real speed but opens no sound device; Bluetooth, Wi-Fi and battery work as always.
  pl_config c = {};
  c.music_dir = getenv("HIBY_MUSIC_DIR");
  c.wav_out = getenv("HIBY_WAV_OUT");
  if (!c.wav_out && access("/ui_data/sound_on", F_OK) != 0) c.wav_out = "/dev/null";
  if (!c.music_dir && access("/data/testmusic", F_OK) == 0) c.music_dir = "/data/testmusic";
  g_silent = c.wav_out != nullptr;
#if defined(__mips__)
  c.services = 1;
#endif
  g_cap = 0;
  if (!g_silent) {
    int cap = 0;
    if (FILE *f = fopen("/ui_data/sound_on", "r")) { if (fscanf(f, "%d", &cap) != 1) cap = 0; fclose(f); }
    g_cap = cap > 0 && cap <= 100 ? cap : 49;
  }
  const int rc = pl_init(&c);
  if (rc >= 0) keep_cap();
  fprintf(stderr, "core: pl_init %d, %s, volume limit %d, music %s\n", rc, g_silent ? "SILENT" : "SOUND ON", g_cap, c.music_dir ? c.music_dir : "cards");
}

void hui_shutdown(void) {
  memset(g_lists, 0, sizeof(g_lists));
  memset(g_pending_art, 0, sizeof(g_pending_art));
  g_lyrics_count = 0;
  g_lyrics_track = 0;
  g_lyrics_loading = 0;
  pl_shutdown();
}

void hui_activity(void) { pl_activity(); }

void hui_screen(int on) { pl_screen(on); }

void hui_tick(uint32_t dt_ms) {
  // The engine advances on its own; events are drained by hui_poll_event. In silent mode log
  // the dropout count every 10 s of playing.
  static uint32_t t;
  if (!g_silent || (t += dt_ms) < 10000) return;
  t = 0;
  pl_status s;
  pl_get_status(&s);
  if (s.play.state == ENG_PLAYING)
    fprintf(stderr, "core: %u:%02u underruns %u\n", (unsigned)(s.play.position_ms / 60000), (unsigned)(s.play.position_ms / 1000 % 60),
            (unsigned)s.play.underruns);
}

int hui_poll_event(hui_event *out) {
  if (!out) return 0;
  pl_event pe;
  if (!pl_poll(&pe)) return 0;
#if defined(__mips__)
  if (pe.type == PL_EV_POWER_OFF) close(open("/tmp/poweroff", O_WRONLY | O_CREAT | O_CLOEXEC, 0644));  // see power_down
#endif
  if (pe.type == PL_EV_LIST) {
    OpenList *l = find_list(pe.id);
    if (l) {
      l->ready = 1;
      l->count = pe.value >= 0 ? pe.value : 0;
    }
  } else if (pe.type == PL_EV_LYRICS) {
    if (pe.id == g_lyrics_track) {
      g_lyrics_count = pe.value >= 0 ? pe.value : 0;
      g_lyrics_loading = 0;
    }
  } else if (pe.type == PL_EV_ART) {
    pending_art_clear(pe.id, pe.value);
  }
  memset(out, 0, sizeof(*out));
  // PL_EV_OUTPUT sits right after PL_EV_NOTICE in the core (numeric value 21).
  // Older player_api.h copies may not name it yet, so match the number; this
  // also maps to HUI_EV_OUTPUT when PL_EV_OUTPUT is declared.
  enum { kPlEvOutput = 21 };
  if ((int)pe.type == kPlEvOutput)
    out->type = HUI_EV_OUTPUT;
  else
    out->type = (hui_event_type)pe.type;
  out->id = pe.id;
  out->value = pe.value;
  copy_str(out->text, sizeof(out->text), pe.text);
  return 1;
}

void hui_get_playback(hui_playback *out) {
  if (!out) return;
  pl_status st;
  memset(&st, 0, sizeof(st));
  pl_get_status(&st);
  memset(out, 0, sizeof(*out));
  out->state = (hui_state)st.play.state;
  out->track_id = st.play.id;
  out->index = st.play.index;
  out->count = st.play.count;
  out->position_ms = st.play.position_ms;
  out->duration_ms = st.play.duration_ms;
  out->volume = st.volume;
  out->volume_fixed = st.volume_fixed;
  out->shuffle = st.play.shuffle;
  out->repeat = (hui_repeat)st.play.repeat;
  out->port = (hui_port)st.port;
  out->codec = (hui_codec)st.play.codec;
  out->out = (hui_out_mode)st.play.out;
  out->file_rate = st.play.file.rate;
  out->file_bits = st.play.file.bits;
  out->file_channels = st.play.file.channels;
  out->out_rate = st.play.out_rate;
  out->bit_perfect = st.play.bit_perfect;
  out->dsp_bypassed = st.play.dsp_bypassed;
  out->live = st.play.live;
  out->underruns = st.play.underruns;
}

void hui_get_live_info(hui_live_info *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  if (ui_pl_get_live_info) {
    UiLiveInfoAbi a;
    memset(&a, 0, sizeof(a));
    ui_pl_get_live_info(&a);
    out->kind = (uint8_t)a.kind;
    out->playing = a.playing ? 1 : 0;
    out->can_pause = a.can_pause ? 1 : 0;
    out->can_prev = a.can_prev ? 1 : 0;
    out->can_next = a.can_next ? 1 : 0;
    out->can_seek = a.can_seek ? 1 : 0;
    copy_str(out->title, sizeof(out->title), a.title);
    copy_str(out->artist, sizeof(out->artist), a.artist);
    copy_str(out->format, sizeof(out->format), a.format);
    out->position_ms = a.position_ms;
    out->duration_ms = a.duration_ms;
    return;
  }
  // Core predates pl_get_live_info: report what pl_status knows, no transport
  // capabilities and no metadata.
  pl_status st;
  memset(&st, 0, sizeof(st));
  pl_get_status(&st);
  out->kind = (uint8_t)st.play.live;
  out->playing = st.play.state == ENG_PLAYING ? 1 : 0;
  out->can_pause = out->can_prev = out->can_next = out->can_seek = 0;
  out->position_ms = st.play.position_ms;
  out->duration_ms = st.play.duration_ms;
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
  lib_track lt;
  memset(&lt, 0, sizeof(lt));
  int rc = pl_get_track(id, &lt);
  if (rc < 0) return rc;
  convert_track(lt, out);
  return HUI_OK;
}

int hui_play(void) { return pl_play(); }
int hui_pause(void) { return pl_pause(); }
int hui_toggle(void) { return pl_toggle(); }
int hui_stop(void) { return pl_stop(); }
int hui_next(void) { return pl_next(); }
int hui_prev(void) { return pl_prev(); }
int hui_seek(int64_t ms) { return pl_seek(ms); }
int hui_set_volume(int percent) { return pl_set_volume(percent); }
int hui_set_shuffle(int on) { return pl_set_shuffle(on); }
int hui_set_repeat(hui_repeat r) { return pl_set_repeat((eng_repeat)r); }

// ---- output ---------------------------------------------------------------
int hui_output(hui_port port) { return pl_output((core_port)port); }

void hui_get_output(hui_output_status *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  if (ui_pl_get_output) {
    UiOutputStatusAbi a;
    memset(&a, 0, sizeof(a));
    ui_pl_get_output(&a);
    out->state = (uint8_t)a.state;
    out->wanted = (uint8_t)a.wanted;
    out->port = (uint8_t)a.port;
    out->error = a.error;
    return;
  }
  // Core predates pl_get_output: no request tracking. Report IDLE with the
  // current playback port, no error.
  pl_status st;
  memset(&st, 0, sizeof(st));
  pl_get_status(&st);
  out->state = HUI_OUT_IDLE;
  out->wanted = (uint8_t)st.port;
  out->port = (uint8_t)st.port;
  out->error = 0;
}

int hui_play_list(uint32_t list, int row, int shuffle) {
  if (list == 0) return HUI_ERR_ARG;
  return pl_play_list(list, row, shuffle);
}

int hui_play_item(hui_lib_kind kind, uint32_t id, int shuffle) {
  return pl_play_item((lib_kind)kind, id, shuffle);
}

int hui_enqueue(hui_lib_kind kind, uint32_t id, int where) {
  return pl_enqueue((lib_kind)kind, id, (pl_where)where);
}

int hui_queue_rows(int first, int n, hui_row *out) {
  if (!out || n <= 0) return 0;
  int copied = 0;
  while (copied < n) {
    lib_row tmp[16];
    int chunk = n - copied;
    if (chunk > 16) chunk = 16;
    int got = pl_queue_rows(first + copied, chunk, tmp);
    if (got <= 0) break;
    for (int i = 0; i < got; i++) convert_row(tmp[i], &out[copied + i]);
    copied += got;
    if (got < chunk) break;
  }
  return copied;
}

int hui_queue_jump(int index) { return pl_queue_jump(index); }
int hui_queue_move(int from, int to) { return pl_queue_move(from, to); }
int hui_queue_remove(int index) { return pl_queue_remove(index); }
int hui_queue_clear(void) { return pl_queue_clear(); }

uint32_t hui_list_open(const hui_query *q) {
  if (!q) return 0;
  int slot = -1;
  for (int i = 0; i < 8; i++)
    if (g_lists[i].handle == 0) { slot = i; break; }
  if (slot < 0) return 0;
  lib_query lq;
  memset(&lq, 0, sizeof(lq));
  lq.kind = (lib_kind)q->kind;
  lq.parent_kind = (lib_kind)q->parent_kind;
  lq.parent = q->parent;
  lq.sort = (lib_sort)q->sort;
  copy_str(lq.search, sizeof(lq.search), q->search);
  uint32_t h = pl_list_open(&lq);
  if (h == 0) return 0;
  g_lists[slot].handle = h;
  g_lists[slot].count = 0;
  g_lists[slot].ready = 0;
  return h;
}

int hui_list_ready(uint32_t list) {
  OpenList *l = find_list(list);
  return (l && l->ready) ? 1 : 0;
}

int hui_list_count(uint32_t list) {
  OpenList *l = find_list(list);
  return (l && l->ready) ? l->count : 0;
}

int hui_list_rows(uint32_t list, int first, int n, hui_row *out) {
  if (!out || n <= 0) return 0;
  int copied = 0;
  while (copied < n) {
    lib_row tmp[16];
    int chunk = n - copied;
    if (chunk > 16) chunk = 16;
    int got = pl_list_rows(list, first + copied, chunk, tmp);
    if (got <= 0) break;
    for (int i = 0; i < got; i++) convert_row(tmp[i], &out[copied + i]);
    copied += got;
    if (got < chunk) break;
  }
  return copied;
}

int hui_list_letter(uint32_t list, uint8_t letter) { return pl_list_letter(list, letter); }

void hui_list_close(uint32_t list) {
  OpenList *l = find_list(list);
  if (l) memset(l, 0, sizeof(*l));
  if (list) pl_list_close(list);
}

const uint16_t *hui_art(uint32_t art, int px) {
  const uint16_t *p = pl_art(art, px);
  if (p) {
    pending_art_clear(art, px);
  } else {
    pending_art_mark(art, px);
  }
  return p;
}

int hui_art_pending(uint32_t art, int px) {
  if (!art || !art_px_valid(px)) return 0;
  return pending_art_find(art, px) >= 0 ? 1 : 0;
}

int hui_lyrics_load(uint32_t track) {
  int rc = pl_lyrics_load(track);
  if (rc < 0) {
    g_lyrics_count = 0;
    g_lyrics_track = 0;
    g_lyrics_loading = 0;
    return rc;
  }
  g_lyrics_count = 0;
  g_lyrics_track = track;
  g_lyrics_loading = 1;
  return rc;
}

int hui_lyrics_line(int i, int64_t *ms, char *text, size_t size) {
  int32_t m32 = 0;
  int rc = pl_lyrics_line(i, ms ? &m32 : nullptr, text, size);
  if (rc == CORE_OK && ms) *ms = (int64_t)m32;
  return rc;
}

int hui_lyrics_count(void) { return g_lyrics_count; }
int hui_lyrics_pending(void) { return g_lyrics_loading ? 1 : 0; }

int hui_scan(int force) { return pl_scan(force); }
int hui_scan_cancel(void) { return pl_scan_cancel(); }

void hui_get_scan_status(hui_scan_status *out) {
  if (!out) return;
  lib_scan_status st;
  memset(&st, 0, sizeof(st));
  pl_scan_status(&st);
  out->running = st.running;
  out->files = st.files;
  out->tracks = st.tracks;
  out->failed = st.failed;
  copy_str(out->folder, sizeof(out->folder), st.folder);
}

int hui_set_favorite(uint32_t track, int on) { return pl_set_favorite(track, on); }
int hui_playlist_new(const char *name) { return pl_playlist_new(name); }
int hui_playlist_rename(uint32_t playlist, const char *name) {
  return pl_playlist_rename(playlist, name);
}
int hui_playlist_delete(uint32_t playlist) { return pl_playlist_delete(playlist); }
int hui_playlist_add(uint32_t playlist, hui_lib_kind kind, uint32_t id) {
  return pl_playlist_add(playlist, (lib_kind)kind, id);
}
int hui_playlist_remove(uint32_t playlist, int index) {
  return pl_playlist_remove(playlist, index);
}
int hui_playlist_move(uint32_t playlist, int from, int to) {
  return pl_playlist_move(playlist, from, to);
}
int hui_playlist_export(uint32_t playlist) { return pl_playlist_export(playlist); }

const hui_setting_def *hui_get_setting_def(uint8_t id) {
  if (id >= HUI_SET_COUNT) return nullptr;
  if (id == HUI_SET_HEADPHONE_EQ) return headphone_eq_def();
  return &kDefs[id];
}

int32_t hui_setting_get(uint8_t id) {
  if (id >= HUI_SET_COUNT) return HUI_VALUE_INVALID;
  const hui_setting_def *d = &kDefs[id];
  if (d->disabled) return HUI_VALUE_INVALID;
  if (id == HUI_SET_STORAGE || id == HUI_SET_ABOUT || id == HUI_SET_DIAGNOSTICS) return 0;
  if (id == HUI_SET_RESCAN) {
    lib_scan_status st;
    memset(&st, 0, sizeof(st));
    pl_scan_status(&st);
    return st.running ? 1 : 0;
  }
  if (id == HUI_SET_LANGUAGE) return g_language;
  if (id == HUI_SET_HEADPHONE_EQ) {
    const int32_t chosen = pl_setting(CFG_HEADPHONE_EQ);
    const int n = headphone_eq_def()->max;
    if (!chosen) return 0;
    for (int i = 0; i < n; i++)
      if (g_eq_file[i].id == chosen) return g_eq_file[i].ok ? i + 1 : -1;   // damaged: it is off
    return -1;
  }
  if (id == HUI_SET_SLEEP_TIMER) {
    svc_status svc;
    memset(&svc, 0, sizeof(svc));
    pl_get_services(&svc);
    if (svc.sleep_left_s <= 0) return 0;
    int idx = sleep_choice_for_minutes(pl_setting(CFG_SLEEP_MIN));
    return idx > 0 ? idx : 1;
  }
  int cfg = cfg_for_setting(id);
  if (cfg < 0) return HUI_VALUE_INVALID;
  return pl_setting((cfg_id)cfg);
}

int32_t hui_setting_set(uint8_t id, int32_t value) {
  if (id >= HUI_SET_COUNT) return HUI_VALUE_INVALID;
  const hui_setting_def *d = hui_get_setting_def(id);
  if (d->disabled) return HUI_VALUE_INVALID;
  if (id == HUI_SET_STORAGE || id == HUI_SET_ABOUT || id == HUI_SET_DIAGNOSTICS) return 0;
  if (id == HUI_SET_RESCAN) {
    pl_scan(1);
    return 0;
  }
  if (id == HUI_SET_LANGUAGE) {
    if (value < 0) value = 0;
    if (value >= d->option_count) value = d->option_count - 1;
    g_language = (int)value;
    return value;
  }
  if (id == HUI_SET_SLEEP_TIMER) {
    if (value < 0 || value >= (int32_t)d->option_count) return HUI_VALUE_INVALID;
    if (d->disabled_options & (1u << (unsigned)value)) return HUI_VALUE_INVALID;
    uint32_t mins = kSleepMinutes[value];
    int rc = pl_sleep_timer((int)mins);
    if (rc < 0) return rc;
    if (mins > 0) set_setting(CFG_SLEEP_MIN, (int32_t)mins);
    return value;
  }
  if (d->kind == HUI_SET_CHOICE || d->kind == HUI_SET_TOGGLE) {
    if (value < d->min) value = d->min;
    if (value > d->max) value = d->max;
    if (d->kind == HUI_SET_CHOICE && (d->disabled_options & (1u << (unsigned)value)))
      return HUI_VALUE_INVALID;
  }
  if (id == HUI_SET_HEADPHONE_EQ) {
    set_setting(CFG_HEADPHONE_EQ, value ? g_eq_file[value - 1].id : 0);
    return value;
  }
  int cfg = cfg_for_setting(id);
  if (cfg < 0) return HUI_VALUE_INVALID;
  return set_setting((cfg_id)cfg, value);
}

int hui_settings_reset(void) {
  const int rc = pl_settings_reset();
  keep_cap();
  return rc;
}

int hui_eq_preset_count(void) {
  for (int i = 0; i < 32; i++)
    if (!pl_eq_preset_name(i)) return i;
  return 32;
}

const char *hui_eq_preset_name(int preset) { return pl_eq_preset_name(preset); }

int hui_eq_preset_bands(int preset, int16_t out[HUI_EQ_BANDS]) {
  if (!out) return HUI_ERR_ARG;
  return pl_eq_preset_bands(preset, out);
}

void hui_get_caps(hui_caps *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  svc_status svc;
  memset(&svc, 0, sizeof(svc));
  pl_get_services(&svc);
  // Conservative: enable service features only after the core/device checks pass.
  out->card_sd = (svc.cards & 1) ? 1 : 0;
  out->card_udisk = (svc.cards & 2) ? 1 : 0;
  out->lineout = (svc.jacks & JACK_LINEOUT) ? 1 : 0;
  out->balanced = (svc.jacks & JACK_BALANCED) ? 1 : 0;
  out->spdif = (svc.jacks & JACK_SPDIF) ? 1 : 0;
  out->usb_dac = (svc.jacks & JACK_USB_DAC) ? 1 : 0;
  out->storage_info = 1;
  out->bt = out->bt_codecs = out->wifi = 1;
  out->airplay = out->dlna = 1;   // stock helpers work; receivers still need Wi-Fi on
  out->about = 1;
  out->diagnostics = 1;
  // usb_storage, usb_charge, dsd_dop, dsd_native, mic, pedometer, ebook stay 0 until their checks pass.
}

void hui_get_services(hui_services *out) {
  if (!out) return;
  svc_status svc;
  memset(&svc, 0, sizeof(svc));
  pl_get_services(&svc);
  memset(out, 0, sizeof(*out));
  out->battery = svc.battery;
  out->charging = svc.charging;
  out->usb_power = svc.usb_power;
  out->jacks = svc.jacks;
  out->cards = svc.cards;
  out->usb_connected = svc.usb_connected;
  out->usb_mode = (hui_usb_mode)svc.usb_mode;
  out->bt = (hui_link)svc.bt;
  out->wifi = (hui_link)svc.wifi;
  out->airplay = svc.airplay;
  out->dlna = svc.dlna;
  out->wifi_rssi = svc.wifi_rssi;
  copy_str(out->bt_name, sizeof(out->bt_name), svc.bt_name);
  copy_str(out->bt_addr, sizeof(out->bt_addr), svc.bt_addr);
  copy_str(out->bt_codec, sizeof(out->bt_codec), svc.bt_codec);
  copy_str(out->wifi_ssid, sizeof(out->wifi_ssid), svc.wifi_ssid);
  copy_str(out->wifi_ip, sizeof(out->wifi_ip), svc.wifi_ip);
  out->card_free = svc.card_free;
  out->card_size = svc.card_size;
  out->sleep_left_s = svc.sleep_left_s;
  out->bt_scanning = svc.bt_scanning;
  out->wifi_scanning = svc.wifi_scanning;
}

int hui_bt_enable(int on) { return pl_bt_enable(on); }
int hui_bt_scan(int on) { return pl_bt_scan(on); }

int hui_bt_devices(hui_bt_device *out, int max) {
  if (!out || max <= 0) return 0;
  int total = 0;
  while (total < max) {
    svc_bt_device tmp[8];
    int want = max - total;
    if (want > 8) want = 8;
    int got = pl_bt_devices(tmp, want);
    if (got <= 0) break;
    for (int i = 0; i < got; i++) {
      memset(&out[total + i], 0, sizeof(out[total + i]));
      copy_str(out[total + i].addr, sizeof(out[total + i].addr), tmp[i].addr);
      copy_str(out[total + i].name, sizeof(out[total + i].name), tmp[i].name);
      out[total + i].paired = tmp[i].paired;
      out[total + i].connected = tmp[i].connected;
      out[total + i].audio = tmp[i].audio;
    }
    total += got;
    if (got < want) break;
  }
  return total;
}

int hui_bt_pair(const char *addr) { return pl_bt_pair(addr); }
int hui_bt_connect(const char *addr) { return pl_bt_connect(addr); }
int hui_bt_disconnect(const char *addr) { return pl_bt_disconnect(addr); }
int hui_bt_forget(const char *addr) { return pl_bt_forget(addr); }

int hui_wifi_enable(int on) { return pl_wifi_enable(on); }
int hui_wifi_scan(void) { return pl_wifi_scan(); }

int hui_wifi_networks(hui_wifi_net *out, int max) {
  if (!out || max <= 0) return 0;
  int total = 0;
  while (total < max) {
    svc_wifi_net tmp[8];
    int want = max - total;
    if (want > 8) want = 8;
    int got = pl_wifi_networks(tmp, want);
    if (got <= 0) break;
    for (int i = 0; i < got; i++) {
      memset(&out[total + i], 0, sizeof(out[total + i]));
      copy_str(out[total + i].ssid, sizeof(out[total + i].ssid), tmp[i].ssid);
      out[total + i].rssi = tmp[i].rssi;
      out[total + i].secured = tmp[i].secured;
      out[total + i].saved = tmp[i].saved;
      out[total + i].connected = tmp[i].connected;
    }
    total += got;
    if (got < want) break;
  }
  return total;
}

int hui_wifi_connect(const char *ssid, const char *password) {
  return pl_wifi_connect(ssid, password);
}
int hui_wifi_forget(const char *ssid) { return pl_wifi_forget(ssid); }
int hui_set_usb_mode(hui_usb_mode mode) { return pl_usb_mode((svc_usb_mode)mode); }
int hui_card_eject(int card) { return pl_card_eject(card); }
int hui_sleep_timer(int minutes) { return pl_sleep_timer(minutes); }
int hui_power_off(void) { return power_down(false); }
int hui_reboot(void) { return power_down(true); }
int hui_set_clock(int64_t unix_seconds) { return pl_set_clock(unix_seconds); }
int64_t hui_get_clock(void) { return (int64_t)time(nullptr); }

void hui_get_storage(hui_storage_info *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  svc_status svc;
  memset(&svc, 0, sizeof(svc));
  pl_get_services(&svc);
  out->synthetic = 0;
  out->sd_present = (svc.cards & 1) ? 1 : 0;
  out->sd_free = svc.card_free;
  out->sd_size = svc.card_size;
  out->udisk_present = (svc.cards & 2) ? 1 : 0;
  out->internal_ok = 0;  // player_api.h has no internal storage query
}

void hui_get_about(hui_about_info *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  out->synthetic = 0;
  copy_str(out->device, sizeof(out->device), "HiBy R3 Pro");
  copy_str(out->firmware, sizeof(out->firmware), "2.2 stock kernel");
  copy_str(out->ui, sizeof(out->ui), "Halo music UI");
  copy_str(out->core, sizeof(out->core), "player_api");
  copy_str(out->dac, sizeof(out->dac), "unknown");
  copy_str(out->serial, sizeof(out->serial), "");
}

void hui_get_diagnostics(hui_diagnostics *out) {
  if (!out) return;
  memset(out, 0, sizeof(*out));
  svc_status svc;
  memset(&svc, 0, sizeof(svc));
  pl_get_services(&svc);
  out->synthetic = 0;
  out->battery_ok = svc.battery >= 0 ? 1 : 0;
  out->battery_present = svc.battery >= 0 ? 1 : 0;
  out->charging = svc.charging;
  out->usb = svc.usb_power;
  out->battery_pct = svc.battery;
  out->battery_mv = 0;
  out->vbus_mv = 0;
  out->cpu_temp_c10 = INT32_MIN;
  // uptime/memory/CPU/fps/battery voltage are outside player_api.h: fill from
  // halo_diagnostics.h / halo-system when wiring the device UI.
}

// ---- fake provider test controls: no-ops in the core adapter --------------
void hui_fake_set_delay_frames(int frames) { (void)frames; }
int hui_fake_delay_frames(void) { return 0; }
void hui_fake_set_large_library(int albums, int songs) { (void)albums; (void)songs; }
void hui_fake_set_empty_library(int on) { (void)on; }
void hui_fake_set_scan_status(int running, uint32_t files, uint32_t tracks,
                              uint32_t failed, const char *folder) {
  (void)running; (void)files; (void)tracks; (void)failed; (void)folder;
}
void hui_fake_reset_stats(void) {}
uint32_t hui_fake_art_requests(void) { return 0; }
void hui_fake_set_power_result(int rc) { (void)rc; }
void hui_fake_set_reset_result(int rc) { (void)rc; }
void hui_fake_set_art_unavailable(int on) { (void)on; }
void hui_fake_set_radio_caps(int bt, int wifi) { (void)bt; (void)wifi; }
void hui_fake_set_radio_start(int ms, int ok) { (void)ms; (void)ok; }
void hui_fake_set_usb_modes(int on) { (void)on; }
int  hui_fake_bt_scan_ms(void) { return 0; }
int  hui_fake_wifi_scan_ms(void) { return 0; }
void hui_fake_set_live_info(uint8_t kind, int playing, int can_pause, int can_prev,
                            int can_next, int can_seek, const char *title,
                            const char *artist, const char *format,
                            int64_t position_ms, int64_t duration_ms) {
  (void)kind; (void)playing; (void)can_pause; (void)can_prev; (void)can_next;
  (void)can_seek; (void)title; (void)artist; (void)format;
  (void)position_ms; (void)duration_ms;
}
void hui_fake_clear_live(void) {}
void hui_fake_set_output_jacks(uint8_t jack_bits) { (void)jack_bits; }
void hui_fake_set_output_result(int rc) { (void)rc; }
void hui_fake_set_output_delay_ms(int ms) { (void)ms; }
void hui_fake_set_output_bt(int connected, const char *name) {
  (void)connected; (void)name;
}

}  // extern "C"

#endif  // HALO_UI_DATA_CORE_ADAPTER
