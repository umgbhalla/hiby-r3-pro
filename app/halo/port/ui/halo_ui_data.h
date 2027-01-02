// halo_ui_data.h - the one data interface every Halo music UI screen includes.
//
// Owner: halo-ui-data (assignment #454 item 3). C++17, no core headers, no libc I/O.
// The UI reads state and posts actions through hui_* only.  The fake provider
// (halo_ui_data_fake.cpp) is the default.  A core adapter (halo_ui_data_core.cpp,
// compiled with -DHALO_UI_DATA_CORE_ADAPTER and linked with app/core) implements the
// same symbols on top of app/core/include/player_api.h; see
// app/halo/port/reports/halo-ui-data.md for the function-by-function pl_* mapping.
//
// Conventions:
//  - All calls are made from the UI thread; nothing blocks.
//  - Strings are UTF-8 and always NUL-terminated; IDs are 0 when "none".
//  - Action calls return HUI_OK (0) or a negative HUI_ERR_* (values match core
//    CORE_ERR_* where they come from player_api.h).  Counts are >= 0.
//  - State snapshots are plain structs: copy them and read the copy.
#ifndef HALO_UI_DATA_H
#define HALO_UI_DATA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUI_TEXT 128
#define HUI_PATH 512
#define HUI_EQ_BANDS 10
#define HUI_VALUE_INVALID INT32_MIN

/* Result codes; numeric values mirror CORE_ERR_* in core_types.h. */
enum {
  HUI_OK          = 0,
  HUI_ERR_ARG     = -1,
  HUI_ERR_NOMEM   = -2,
  HUI_ERR_IO      = -3,
  HUI_ERR_CORRUPT = -4,
  HUI_ERR_UNSUPP  = -5,
  HUI_ERR_NOENT   = -6,
  HUI_ERR_BUSY    = -7,
  HUI_ERR_TIMEOUT = -8,
  HUI_ERR_CANCEL  = -9,
  HUI_ERR_NOSPC   = -10,
  HUI_ERR_UNSAFE  = -11,
  HUI_ERR_STATE   = -12
};

/* ---- enums; values mirror the core types so an adapter can cast ---------- */
typedef enum hui_state {          /* eng_state */
  HUI_ENG_STOPPED = 0,
  HUI_ENG_LOADING,
  HUI_ENG_PLAYING,
  HUI_ENG_PAUSED
} hui_state;

typedef enum hui_repeat {         /* eng_repeat */
  HUI_REPEAT_OFF = 0,
  HUI_REPEAT_ALL,
  HUI_REPEAT_ONE
} hui_repeat;

typedef enum hui_codec {          /* core_codec */
  HUI_CODEC_NONE = 0,
  HUI_CODEC_PCM,
  HUI_CODEC_FLAC,
  HUI_CODEC_ALAC,
  HUI_CODEC_APE,
  HUI_CODEC_WAVPACK,
  HUI_CODEC_MP1,
  HUI_CODEC_MP2,
  HUI_CODEC_MP3,
  HUI_CODEC_AAC,
  HUI_CODEC_VORBIS,
  HUI_CODEC_OPUS,
  HUI_CODEC_WMA,
  HUI_CODEC_DSD,
  HUI_CODEC_DST,
  HUI_CODEC_COUNT
} hui_codec;

typedef enum hui_port {           /* core_port */
  HUI_PORT_OFF = 0,
  HUI_PORT_HEADPHONE,
  HUI_PORT_LINEOUT,
  HUI_PORT_BALANCED,
  HUI_PORT_SPDIF,
  HUI_PORT_USB_DAC,
  HUI_PORT_BLUETOOTH,
  HUI_PORT_COUNT
} hui_port;

typedef enum hui_out_mode {       /* out_mode */
  HUI_OUT_PCM = 0,
  HUI_OUT_DOP,
  HUI_OUT_DSD_NATIVE
} hui_out_mode;

typedef enum hui_lib_kind {       /* lib_kind */
  HUI_LIB_SONGS = 0,
  HUI_LIB_ALBUMS,
  HUI_LIB_ARTISTS,
  HUI_LIB_ALBUM_ARTISTS,
  HUI_LIB_GENRES,
  HUI_LIB_COMPOSERS,
  HUI_LIB_FORMATS,
  HUI_LIB_FOLDERS,
  HUI_LIB_PLAYLISTS,
  HUI_LIB_FAVORITES,
  HUI_LIB_RECENT_PLAYED,
  HUI_LIB_RECENT_ADDED,
  HUI_LIB_RADIO,
  HUI_LIB_KIND_COUNT
} hui_lib_kind;

typedef enum hui_lib_sort {       /* lib_sort */
  HUI_SORT_NAME = 0,
  HUI_SORT_NAME_DOWN,
  HUI_SORT_ADDED,
  HUI_SORT_ADDED_DOWN
} hui_lib_sort;

typedef enum hui_link {           /* svc_link; UNAVAILABLE is a UI extension */
  HUI_LINK_OFF = 0,
  HUI_LINK_STARTING,
  HUI_LINK_IDLE,
  HUI_LINK_CONNECTING,
  HUI_LINK_CONNECTED,
  HUI_LINK_FAILED,
  HUI_LINK_UNAVAILABLE = 6
} hui_link;

typedef enum hui_usb_mode {       /* svc_usb_mode */
  HUI_USB_STORAGE = 0,
  HUI_USB_DAC,
  HUI_USB_CHARGE
} hui_usb_mode;

typedef enum hui_live {           /* svc_live */
  HUI_LIVE_NONE = 0,
  HUI_LIVE_USB,
  HUI_LIVE_AIRPLAY,
  HUI_LIVE_DLNA
} hui_live;

enum {                            /* svc_status.jacks bits */
  HUI_JACK_HEADSET = 1,
  HUI_JACK_LINEOUT = 2,
  HUI_JACK_BALANCED = 4,
  HUI_JACK_SPDIF = 8,
  HUI_JACK_USB_DAC = 16
};

enum { HUI_QUEUE_LAST = -1, HUI_QUEUE_NEXT = -2 };

/* Events; values mirror pl_event_type. */
typedef enum hui_event_type {
  HUI_EV_NONE = 0,
  HUI_EV_STATE,          /* value: hui_state */
  HUI_EV_TRACK,          /* id: track now heard */
  HUI_EV_QUEUE,          /* queue or order changed */
  HUI_EV_QUEUE_END,
  HUI_EV_PLAY_ERROR,     /* id, value: error, text: message */
  HUI_EV_VOLUME,         /* value: new volume */
  HUI_EV_PORT,           /* value: hui_port */
  HUI_EV_LIST,           /* id: list handle; value: row count or error */
  HUI_EV_LIBRARY,        /* scan/playlist/favourite changed: reopen lists */
  HUI_EV_SCAN,           /* see hui_scan_status */
  HUI_EV_ART,            /* id: art id; value: px or error */
  HUI_EV_LYRICS,         /* id: track; value: line count or error */
  HUI_EV_SERVICES,       /* services status changed */
  HUI_EV_BT_LIST,
  HUI_EV_WIFI_LIST,
  HUI_EV_SETTING,        /* value: hui_setting_id changed outside UI */
  HUI_EV_LIVE,           /* value: hui_live, 0 ended */
  HUI_EV_SLEEP_DUE,
  HUI_EV_POWER_OFF,      /* value: 1 low battery */
  HUI_EV_NOTICE,         /* text: short message, value: error or 0 */
  HUI_EV_OUTPUT          /* answer to hui_output; id: port asked (hui_port), value:
                          * HUI_OUT_WORKING (1), HUI_OUT_DONE (2) or a negative HUI_ERR_*;
                          * text: reason when failed. A done that moved the output is
                          * preceded by HUI_EV_PORT with the new port (value) */
} hui_event_type;

typedef struct hui_event {
  hui_event_type type;
  uint32_t id;
  int32_t value;
  char text[64];
} hui_event;

/* ---- playback ------------------------------------------------------------ */
typedef struct hui_playback {
  hui_state state;
  uint32_t track_id;       /* current track id, 0 none */
  int32_t index, count;    /* place in queue and queue length; index -1 empty */
  int64_t position_ms;     /* what is heard now */
  int64_t duration_ms;     /* -1 unknown */
  uint8_t volume;          /* 0..100 */
  uint8_t volume_fixed;    /* 1: line out, volume keys do nothing */
  uint8_t shuffle;
  hui_repeat repeat;
  hui_port port;
  hui_codec codec;
  hui_out_mode out;
  uint32_t file_rate, out_rate;
  uint8_t file_bits, file_channels;
  uint8_t bit_perfect, dsp_bypassed;
  uint8_t live;            /* hui_live */
  uint32_t underruns;
} hui_playback;

/* External live source (AirPlay, DLNA, USB DAC) for Now Playing.  Cheap snapshot:
 * call once per frame.  When kind != HUI_LIVE_NONE the transport flags say which
 * of hui_toggle/hui_play/hui_pause/hui_prev/hui_next/hui_seek work on this
 * source; a flag of 0 means the control must be shown disabled.  Strings are
 * "" when unknown; times are < 0 when unknown.  hui_playback.live mirrors kind,
 * state is HUI_ENG_PLAYING/HUI_ENG_PAUSED, track_id is 0 and index is -1 while
 * a live source plays. */
typedef struct hui_live_info {
  uint8_t kind;            /* hui_live: NONE/USB/AIRPLAY/DLNA */
  uint8_t playing;         /* 1 playing, 0 paused/stopped */
  uint8_t can_pause, can_prev, can_next, can_seek; /* 1 if transport works on this source */
  char title[HUI_TEXT], artist[HUI_TEXT], format[64];
  int64_t position_ms, duration_ms; /* <0 unknown */
} hui_live_info;

typedef struct hui_track {
  uint32_t id, album_id, artist_id, art;
  char title[HUI_TEXT], artist[HUI_TEXT], album[HUI_TEXT];
  char album_artist[HUI_TEXT], genre[HUI_TEXT], composer[HUI_TEXT];
  uint16_t year, track_no, disc_no;   /* 0 unknown */
  hui_codec codec;
  uint32_t bitrate, duration_ms;
  uint32_t file_rate;
  uint8_t file_bits, file_channels;
  uint64_t file_size;
  uint8_t favorite, has_lyrics;
  int16_t rg_track_cdb, rg_album_cdb; /* 0.01 dB; INT16_MIN = no tag */
  uint16_t rg_track_peak, rg_album_peak;
  char path[HUI_PATH];
} hui_track;

/* ---- library ------------------------------------------------------------- */
typedef struct hui_query {        /* lib_query */
  hui_lib_kind kind;
  hui_lib_kind parent_kind;       /* used when parent != 0 */
  uint32_t parent;
  hui_lib_sort sort;
  char search[64];                /* "" is everything; matches inside words */
} hui_query;

typedef struct hui_row {          /* lib_row; UI makes "12 songs" from count */
  uint32_t id;
  hui_lib_kind kind;              /* in a folder list: FOLDERS or SONGS */
  uint32_t art;
  uint32_t duration_ms;           /* song, or total of an album/playlist */
  uint16_t count;                 /* songs inside; 0 for a song */
  uint16_t track_no;
  uint8_t favorite, missing;
  uint8_t letter;                 /* 'A'..'Z' or '#' for the letter rail */
  char title[HUI_TEXT];
  char subtitle[HUI_TEXT];        /* artist of song/album; "" when none */
} hui_row;

typedef struct hui_scan_status {
  uint8_t running;
  uint32_t files, tracks, failed;
  char folder[HUI_TEXT];
} hui_scan_status;

/* ---- services, capabilities, info --------------------------------------- */
typedef struct hui_services {     /* svc_status */
  int8_t battery;                 /* percent, -1 unknown */
  uint8_t charging, usb_power;
  uint8_t jacks;                  /* HUI_JACK_* bits */
  uint8_t cards;                  /* bit0 /mnt/sd_0, bit1 /mnt/udisk_0 */
  uint8_t usb_connected;
  hui_usb_mode usb_mode;
  hui_link bt, wifi;              /* HUI_LINK_UNAVAILABLE when not supported */
  uint8_t airplay, dlna;
  int8_t wifi_rssi;
  char bt_name[64], bt_addr[18], bt_codec[16];
  char wifi_ssid[33], wifi_ip[16];
  uint64_t card_free, card_size;
  int32_t sleep_left_s;           /* -1 off */
  uint8_t bt_scanning, wifi_scanning;  /* a search runs or is about to: show the busy sign only then */
} hui_services;

/* Hardware/service capability flags.  0 means the feature is unavailable: the UI
 * must show it disabled/greyed and must not call its action as if it worked. */
typedef struct hui_caps {
  uint8_t bt, bt_codecs;
  uint8_t wifi;
  uint8_t airplay, dlna;
  uint8_t usb_storage, usb_dac, usb_charge;
  uint8_t dsd_dop, dsd_native;
  uint8_t lineout, balanced, spdif;
  uint8_t card_sd, card_udisk;
  uint8_t storage_info, about, diagnostics;
  uint8_t mic;
  uint8_t pedometer, ebook;       /* always 0 on this product */
} hui_caps;

typedef struct hui_bt_device {
  char addr[18], name[64];
  uint8_t paired, connected, audio;
} hui_bt_device;

typedef struct hui_wifi_net {
  char ssid[33];
  int8_t rssi;
  uint8_t secured, saved, connected;
} hui_wifi_net;

typedef struct hui_storage_info {
  uint8_t synthetic;              /* 1: fake provider values */
  uint8_t sd_present, udisk_present, internal_ok;
  uint64_t sd_free, sd_size;
  uint64_t udisk_free, udisk_size;
  uint64_t internal_free, internal_size;
} hui_storage_info;

typedef struct hui_about_info {
  uint8_t synthetic;
  char device[32];
  char firmware[32];
  char ui[32];
  char core[32];
  char dac[32];
  char serial[32];
} hui_about_info;

typedef struct hui_diagnostics {
  uint8_t synthetic;
  uint8_t battery_ok, battery_present, charging, usb;
  int8_t battery_pct;             /* -1 unknown */
  uint16_t battery_mv, vbus_mv;
  uint32_t uptime_s;
  uint32_t mem_total_kb, mem_free_kb, mem_avail_kb;
  int32_t cpu_temp_c10;           /* INT32_MIN: no sensor */
  uint16_t cpu_load_permille;     /* 0..1000 */
  uint16_t cpu_mhz;
  uint16_t fps_x10;               /* frame rate x10, e.g. 590 = 59.0 fps */
  uint32_t frames, dirty_frames;
} hui_diagnostics;

/* ---- settings catalogue -------------------------------------------------- */
typedef enum hui_setting_id {
  HUI_SET_EQ_ON = 0,
  HUI_SET_EQ_PRESET,
  HUI_SET_EQ_B0, HUI_SET_EQ_B1, HUI_SET_EQ_B2, HUI_SET_EQ_B3, HUI_SET_EQ_B4,
  HUI_SET_EQ_B5, HUI_SET_EQ_B6, HUI_SET_EQ_B7, HUI_SET_EQ_B8, HUI_SET_EQ_B9,
  HUI_SET_DSD_MODE,
  HUI_SET_GAIN,
  HUI_SET_DAC_FILTER,
  HUI_SET_BALANCE,
  HUI_SET_VOLUME_MAX,
  HUI_SET_GAPLESS,
  HUI_SET_REPLAYGAIN,
  HUI_SET_SHUFFLE,
  HUI_SET_REPEAT,
  HUI_SET_USB_MODE,
  HUI_SET_BT_ON,
  HUI_SET_BT_CODEC,
  HUI_SET_WIFI_ON,
  HUI_SET_SLEEP_TIMER,
  HUI_SET_LANGUAGE,
  HUI_SET_SCAN_AUTO,
  HUI_SET_RESCAN,
  HUI_SET_STORAGE,
  HUI_SET_ABOUT,
  HUI_SET_DIAGNOSTICS,
  /* round 10: core settings from settings_keys.h */
  HUI_SET_RESUME,           /* resume: 0 off, 1 track, 2 track and position */
  HUI_SET_UNPLUG_PAUSE,     /* unplug_pause: 0/1 */
  HUI_SET_FOLDER_SKIP,      /* folder_skip: 0/1, carry on into next folder/album */
  HUI_SET_KEYS_SCREEN_OFF,  /* keys_screen_off: transport keys with screen off */
  HUI_SET_HEADSET_KEYS,     /* headset_keys: 0/1 */
  HUI_SET_IDLE_OFF_MIN,     /* idle_off_min: 0..120 minutes, 0 never */
  HUI_SET_LED,              /* led: charging/status light 0/1 */
  HUI_SET_CLOCK_24H,        /* clock_24h: 0 = 12-hour, 1 = 24-hour */
  HUI_SET_TZ_MINUTES,       /* tz_minutes: -720..840 minutes from UTC */
  HUI_SET_AIRPLAY_ON,       /* airplay_on: 0/1; receiver runs when Wi-Fi is connected */
  HUI_SET_DLNA_ON,          /* dlna_on: 0/1; receiver runs when Wi-Fi is connected */
  /* round 12: sound settings (cfg keys/ranges from settings_keys.h) */
  HUI_SET_WIDTH,            /* stereo_width: 0..200 %, 100 unchanged, 0 mono */
  HUI_SET_SPEED,            /* speed: 50..200 %, 100 unchanged */
  HUI_SET_FADE_MS,          /* fade_ms: 0..3000 ms on user skip */
  HUI_SET_TONE_ON,          /* tone_on: 0/1, the ten listening sliders */
  HUI_SET_TONE_0,           /* tone_temperature */
  HUI_SET_TONE_1,           /* tone_deep_bass */
  HUI_SET_TONE_2,           /* tone_bass */
  HUI_SET_TONE_3,           /* tone_thickness */
  HUI_SET_TONE_4,           /* tone_vocal */
  HUI_SET_TONE_5,           /* tone_female */
  HUI_SET_TONE_6,           /* tone_sibilance_low */
  HUI_SET_TONE_7,           /* tone_sibilance_high */
  HUI_SET_TONE_8,           /* tone_impulse */
  HUI_SET_TONE_9,           /* tone_air */
  HUI_SET_HEADPHONE_EQ,     /* headphone_eq: 0 off, else a file of the folder EQ. Options change with the card; -1: not there, or damaged */
  HUI_SET_CROSSFEED,        /* crossfeed: 0 off, 1 low, 2 medium, 3 high */
  HUI_SET_DSD_GAIN,         /* dsd_gain: 0..6 dB, for DSD that is played as PCM */
  HUI_SET_COUNT
} hui_setting_id;

typedef enum hui_set_kind {
  HUI_SET_SLIDER = 0,             /* min..max step, unit */
  HUI_SET_TOGGLE,                 /* value 0/1 */
  HUI_SET_CHOICE,                 /* value is index into options */
  HUI_SET_ACTION,                 /* tap triggers action; value 0 or running */
  HUI_SET_INFO                    /* opens info screen; value 0 */
} hui_set_kind;

typedef struct hui_setting_def {
  uint8_t id;                     /* hui_setting_id */
  const char *key;                /* stable key (matches core settings name) */
  const char *label;
  hui_set_kind kind;
  int32_t min, max, step, def;
  uint8_t option_count;
  const char *const *options;     /* CHOICE labels; value = option index */
  uint32_t disabled_options;      /* bit i: option i unavailable */
  const char *unit;               /* "dB", "%", "0.1 dB", "ms"; may be NULL */
  uint8_t disabled;               /* whole row unavailable */
  const char *note;               /* reason or help text; may be NULL */
} hui_setting_def;

/* ---- life and events ----------------------------------------------------- */
void hui_init(void);              /* pl_init(NULL) */
void hui_shutdown(void);          /* pl_shutdown() */
void hui_tick(uint32_t dt_ms);    /* advance fake clock; adapter drains pl_poll */
void hui_activity(void);          /* pl_activity: a touch or key. Restarts the idle timer, ends the fade of the sleep timer */
void hui_screen(int on);          /* pl_screen: dark lets music be decoded in long bursts, lit in small pieces */
int  hui_poll_event(hui_event *out); /* pl_poll */

/* ---- playback ------------------------------------------------------------ */
void hui_get_playback(hui_playback *out);      /* pl_get_status */
int  hui_get_track(uint32_t id, hui_track *out); /* pl_get_track */
int  hui_play(void);                           /* pl_play */
int  hui_pause(void);                          /* pl_pause */
int  hui_toggle(void);                         /* pl_toggle */
int  hui_stop(void);                           /* pl_stop */
int  hui_next(void);                           /* pl_next */
int  hui_prev(void);                           /* pl_prev */
int  hui_seek(int64_t ms);                     /* pl_seek */
int  hui_set_volume(int percent);              /* pl_set_volume */
int  hui_set_shuffle(int on);                  /* pl_set_shuffle */
int  hui_set_repeat(hui_repeat r);             /* pl_set_repeat */

/* ---- output ------------------------------------------------------------- */
/* hui_output() asks for another output port.  HUI_PORT_OFF chooses by what is
 * plugged in (Line Out is never chosen by plug; it is picked by hand).  Return
 * HUI_OK when accepted, or a negative HUI_ERR_* (HUI_ERR_ARG for a bad enum,
 * HUI_ERR_STATE when the core is not up, HUI_ERR_BUSY when the core cannot
 * queue the request: card or USB busy, or its message queue is full).  On
 * acceptance HUI_EV_OUTPUT (id = port asked, value = HUI_OUT_WORKING, text "")
 * arrives at once.  Later one more HUI_EV_OUTPUT arrives for that request:
 * value HUI_OUT_DONE with text "" on success, or value = negative HUI_ERR_*
 * with the reason in text on failure.
 * A done that actually moved the output sends HUI_EV_PORT (id 0, value = new
 * hui_port) immediately before the done event; when the port did not change no
 * HUI_EV_PORT is sent.  A failure leaves the old port in use (and its tick),
 * sets error, and the request is not retried.  A successful switch that moves
 * into Line Out never resumes playback: a playing/loading stream becomes
 * HUI_ENG_PAUSED and the listener must press play; a stream that was stopped
 * stays stopped (a paused one stays paused).  The switch order stop, switch,
 * set volume, play belongs to the core, and its volume may reset: the UI never
 * re-orders it.  Asking again
 * while a request is working replaces it: only the last request is answered
 * (working events are still sent for each accepted call).  The core's switch
 * order is stop, switch, set volume, play, and the volume may reset: the core
 * owns that order; the UI never re-orders it. */
typedef enum hui_output_state {
  HUI_OUT_IDLE = 0,       /* no request since start/reset */
  HUI_OUT_WORKING,        /* request accepted, output not switched yet */
  HUI_OUT_DONE,           /* the last request succeeded */
  HUI_OUT_FAILED          /* the last request failed; error says why */
} hui_output_state;

typedef struct hui_output_status {
  uint8_t state;          /* hui_output_state */
  uint8_t wanted;         /* hui_port asked for (HUI_PORT_OFF = by plug) */
  uint8_t port;           /* hui_port in use now; the old port while working */
  int32_t error;          /* FAILED: negative HUI_ERR_*; else 0 */
} hui_output_status;

int  hui_output(hui_port port);              /* pl_output */
void hui_get_output(hui_output_status *out); /* cheap snapshot: state/wanted/port/error */

/* ---- library play and queue --------------------------------------------- */
int  hui_play_list(uint32_t list, int row, int shuffle); /* pl_play_list */
int  hui_play_item(hui_lib_kind kind, uint32_t id, int shuffle); /* pl_play_item */
int  hui_enqueue(hui_lib_kind kind, uint32_t id, int where);     /* pl_enqueue */
int  hui_queue_rows(int first, int n, hui_row *out);             /* pl_queue_rows */
int  hui_queue_jump(int index);                /* pl_queue_jump */
int  hui_queue_move(int from, int to);         /* pl_queue_move */
int  hui_queue_remove(int index);              /* pl_queue_remove */
int  hui_queue_clear(void);                    /* pl_queue_clear */

/* ---- lists; up to 8 open; close when done; maps pl_list_* ------------- */
uint32_t hui_list_open(const hui_query *q);    /* pl_list_open */
int  hui_list_ready(uint32_t list);            /* 1: count/rows/letter valid */
int  hui_list_count(uint32_t list);            /* PL_EV_LIST value (0 until ready) */
int  hui_list_rows(uint32_t list, int first, int n, hui_row *out); /* pl_list_rows */
int  hui_list_letter(uint32_t list, uint8_t letter); /* pl_list_letter */
void hui_list_close(uint32_t list);            /* pl_list_close */

/* ---- cover art (px one of 64,120,240,312,360; NULL while absent).  Core
 * pointer stays valid until the next pl_poll; fake pointer until a later
 * hui_art call for the same px.  64 px is served at once from lib_thumb (the
 * small ready-made picture) whenever that cover has one; larger sizes decode
 * on demand and report pending until HUI_EV_ART. ---------------------------- */
const uint16_t *hui_art(uint32_t art, int px); /* pl_art */
int  hui_art_pending(uint32_t art, int px);     /* 1: load in flight, event follows */

/* ---- lyrics for now playing ---------------------------------------------- */
/* load starts loading; HUI_EV_LYRICS follows (immediately in the default fake,
 * after hui_fake_set_delay_frames() frames when delayed).  line copies line
 * i (0..count-1); ms may be NULL; text is always NUL-terminated.  count is the
 * line count of the last loaded song (0 until HUI_EV_LYRICS). */
int  hui_lyrics_load(uint32_t track);            /* pl_lyrics_load */
int  hui_lyrics_line(int i, int64_t *ms, char *text, size_t size); /* pl_lyrics_line */
int  hui_lyrics_count(void);                     /* PL_EV_LYRICS value */
int  hui_lyrics_pending(void);                   /* 1: load in flight */

/* ---- library changes ----------------------------------------------------- */
int  hui_scan(int force);                      /* pl_scan */
int  hui_scan_cancel(void);                    /* pl_scan_cancel */
void hui_get_scan_status(hui_scan_status *out); /* pl_scan_status */
int  hui_set_favorite(uint32_t track, int on); /* pl_set_favorite */
int  hui_playlist_new(const char *name);       /* pl_playlist_new (id or 0) */
int  hui_playlist_rename(uint32_t playlist, const char *name);
int  hui_playlist_delete(uint32_t playlist);
int  hui_playlist_add(uint32_t playlist, hui_lib_kind kind, uint32_t id);
int  hui_playlist_remove(uint32_t playlist, int index);
int  hui_playlist_move(uint32_t playlist, int from, int to);
int  hui_playlist_export(uint32_t playlist);

/* ---- settings ------------------------------------------------------------ */
const hui_setting_def *hui_get_setting_def(uint8_t id); /* NULL for bad id */
int32_t hui_setting_get(uint8_t id);   /* invalid/disabled -> HUI_VALUE_INVALID */
int32_t hui_setting_set(uint8_t id, int32_t value); /* returns value after limits */
int  hui_settings_reset(void);         /* pl_settings_reset */
int  hui_eq_preset_count(void);
const char *hui_eq_preset_name(int preset);     /* pl_eq_preset_name */
int  hui_eq_preset_bands(int preset, int16_t out[HUI_EQ_BANDS]); /* pl_eq_preset_bands */

/* ---- services, capabilities and screens --------------------------------- */
void hui_get_caps(hui_caps *out);
void hui_get_services(hui_services *out);      /* pl_get_services */
int  hui_bt_enable(int on);                    /* pl_bt_enable */
int  hui_bt_scan(int on);                      /* pl_bt_scan */
int  hui_bt_devices(hui_bt_device *out, int max); /* pl_bt_devices */
int  hui_bt_pair(const char *addr);            /* pl_bt_pair */
int  hui_bt_connect(const char *addr);         /* pl_bt_connect */
int  hui_bt_disconnect(const char *addr);      /* pl_bt_disconnect */
int  hui_bt_forget(const char *addr);          /* pl_bt_forget */
int  hui_wifi_enable(int on);                  /* pl_wifi_enable */
int  hui_wifi_scan(void);                      /* pl_wifi_scan */
int  hui_wifi_networks(hui_wifi_net *out, int max); /* pl_wifi_networks */
int  hui_wifi_connect(const char *ssid, const char *password); /* pl_wifi_connect */
int  hui_wifi_forget(const char *ssid);        /* pl_wifi_forget */
int  hui_set_usb_mode(hui_usb_mode mode);      /* pl_usb_mode */
int  hui_card_eject(int card);                 /* pl_card_eject */
int  hui_sleep_timer(int minutes);             /* pl_sleep_timer */
int  hui_power_off(void);                      /* pl_power_off */
int  hui_reboot(void);                         /* pl_reboot */
int  hui_set_clock(int64_t unix_seconds);      /* pl_set_clock */
int64_t hui_get_clock(void);                   /* current unix seconds (fake: last set value) */
void hui_get_storage(hui_storage_info *out);
void hui_get_about(hui_about_info *out);
void hui_get_diagnostics(hui_diagnostics *out);
void hui_get_live_info(hui_live_info *out);    /* core: pl_get_live_info (weak), else pl_get_status */
const char *hui_live_source_name(uint8_t kind); /* "USB DAC"/"AirPlay"/"DLNA"/"" */

/* ---- fake provider test controls -----------------------------------------
 * No-ops in the core adapter (getters return 0, stats return 0).  The fake
 * starts immediate/back-compatible (delay 0, seeded 56-track library); the
 * configuration persists across hui_init() so a test can configure once. */
/* Delay answers by 1..20 frames (clamped; 0 = immediate).  hui_tick advances
 * one frame.  Affects list answers (handle returned, count/rows/letter empty
 * and no HUI_EV_LIST until due), cover art (NULL, then pixels + HUI_EV_ART),
 * lyrics (count 0, then HUI_EV_LYRICS), and playback track info (track_id and
 * HUI_EV_TRACK immediate, hui_get_track returns HUI_ERR_BUSY with a zeroed
 * struct until due). */
void hui_fake_set_delay_frames(int frames);
int  hui_fake_delay_frames(void);
/* Generated library: albums 1..400, songs 0..5000 (songs 0 = empty library).
 * (0, 0) restores the default 56-track fake.  (-1, 0) selects the round 11
 * sort-order test library (18 fixed tracks).  Rebuilds immediately and
 * clears open lists/queue.  IDs: tracks 1..songs, albums 1001+, artists
 * 2001+, genres 3001+, folders 4001+, playlists 5001+. */
void hui_fake_set_large_library(int albums, int songs);
/* Round 11 sort-order test library (fake only; core no-op): on=1 replaces the
 * active library with 18 fixed tracks whose titles cover accented Latin
 * (Aerial, Ångström, Éclair, eclair), duplicate case (APPLE, Apple, apple),
 * natural numbers (01 Zero, 1 One, 2 Track, 10 Track, 100 Hundred), Cyrillic
 * (Дом, Яблоко), CJK (月光) and punctuation (!Bang, (Intro)), plus Zebra.
 * Sorted A-Z first then '#' last: Aerial is row 0 (letter 'A'), 月光 is the
 * last row (letter '#'), and hui_list_letter('#') is the '#' block start.
 * on=0 restores the default seeded 56-track library exactly like
 * hui_fake_set_large_library(0, 0); the setting persists across hui_init. */
static inline void hui_fake_set_sort_test_tracks(int on) {
  hui_fake_set_large_library(on ? -1 : 0, 0);
}
void hui_fake_set_empty_library(int on);
/* Fixed scan status/progress; running=1 holds it until changed or cancelled. */
void hui_fake_set_scan_status(int running, uint32_t files, uint32_t tracks,
                              uint32_t failed, const char *folder);
/* Request statistics (for large-library cover-bounds checks). */
void hui_fake_reset_stats(void);
uint32_t hui_fake_art_requests(void);
/* Error injection: return value of hui_power_off()/hui_reboot() (default
 * HUI_ERR_UNSUPP); hui_fake_set_art_unavailable(1) makes hui_art() return NULL
 * without scheduling HUI_EV_ART. */
void hui_fake_set_power_result(int rc);
void hui_fake_set_reset_result(int rc);  /* return value of hui_settings_reset(); default HUI_OK */
void hui_fake_set_art_unavailable(int on);
/* Round 10 radio simulation: default Bluetooth and Wi-Fi caps are 1 (radios
 * off, bt_on/wifi_on default 0) with deterministic devices/networks.  AirPlay
 * and DLNA caps follow the Wi-Fi cap (1 when wifi=1, 0 when wifi=0).
 * Override caps here (persists across hui_init; 0 makes that radio
 * unavailable).  hui_bt_scan/hui_wifi_scan keep results/list unchanged until
 * 12000 ms of hui_tick() time has passed; scan_ms reports the remaining time
 * of an active search (0 when idle). */
void hui_fake_set_radio_caps(int bt, int wifi);
/* A radio switched on answers STARTING for ms, then IDLE, or FAILED with ok 0. ms 0: at once, as before.
 * usb_modes: all three USB modes work and the setting is open. No-ops in the core adapter. */
void hui_fake_set_radio_start(int ms, int ok);
void hui_fake_set_usb_modes(int on);
int  hui_fake_bt_scan_ms(void);
int  hui_fake_wifi_scan_ms(void);
/* Round 12 fake external source (AirPlay/DLNA/USB DAC): stores the snapshot
 * returned by hui_get_live_info.  While kind != HUI_LIVE_NONE the fake also
 * reports it through hui_get_playback (live=kind, state PLAYING/PAUSED,
 * track_id 0, index -1, position/duration from the hook) and, for HUI_LIVE_USB,
 * through hui_get_services (jacks JACK_USB_DAC, usb_mode USB_DAC,
 * usb_connected 1) and hui_get_caps (usb_dac 1).  The hooks do not push
 * events; the snapshot is cleared by hui_init()/hui_shutdown() and by
 * hui_fake_clear_live() (kind HUI_LIVE_NONE).  No-ops in the core adapter. */
void hui_fake_set_live_info(uint8_t kind, int playing, int can_pause, int can_prev,
                            int can_next, int can_seek, const char *title,
                            const char *artist, const char *format,
                            int64_t position_ms, int64_t duration_ms);
void hui_fake_clear_live(void);
/* Round 14 fake output controls (no-ops in the core adapter).  The three
 * configuration hooks persist across hui_init()/hui_shutdown(); output state
 * itself (current port, status, pending request, events) resets to Headphones,
 * IDLE, error 0 on hui_init() and hui_shutdown(). */
/* Jack bits (HUI_JACK_*; default 0, so only Headphones is available as before).
 * hui_get_services().jacks and hui_get_caps().lineout/balanced/spdif/usb_dac
 * reflect these bits (plus the live USB DAC bit while a USB live source is
 * set).  Silent: no events are pushed. */
void hui_fake_set_output_jacks(uint8_t jack_bits);
/* Forced result of the next output completions, sticky until changed (0 =
 * normal success; negative HUI_ERR_* = fail with that error; text is "Not
 * connected" for HUI_ERR_NOENT, else "Output unavailable").  Default 0. */
void hui_fake_set_output_result(int rc);
/* Completion delay in ms of hui_tick() time; default 400, 0 completes on the
 * next hui_tick(); negative is treated as 0.  While WORKING, the current port
 * stays the old one until the due tick. */
void hui_fake_set_output_delay_ms(int ms);
/* Direct Bluetooth service state for sheet row tests: connected=1 sets the BT
 * link CONNECTED with bt_name = name (NULL/"" becomes "Bluetooth Device") and
 * a deterministic address; connected=0 makes it on-but-not-connected
 * (HUI_LINK_IDLE, bt_name empty) when BT is supported.  No events; reset by
 * hui_init()/hui_shutdown() like the rest of the fake radio state. */
void hui_fake_set_output_bt(int connected, const char *name);

#ifdef __cplusplus
}
#endif
#endif
