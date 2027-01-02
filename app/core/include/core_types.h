/* core_types.h - types shared by every part of the player core.
 * C11 and C++17. No project header is needed before this one.
 * Spec: docs/design/CORE-SPEC.md. Owner: core-contract. */
#ifndef CORE_TYPES_H
#define CORE_TYPES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- result codes -------------------------------------------------------
 * Functions return int: >= 0 is success (0, or a count), < 0 is one of these. */
enum {
    CORE_OK          = 0,
    CORE_ERR_ARG     = -1,  /* caller error */
    CORE_ERR_NOMEM   = -2,
    CORE_ERR_IO      = -3,  /* read/write failed: card removed, bad sector */
    CORE_ERR_CORRUPT = -4,  /* the file is damaged or lies about itself */
    CORE_ERR_UNSUPP  = -5,  /* not ours, or a variant we do not handle */
    CORE_ERR_NOENT   = -6,  /* file, device or id does not exist */
    CORE_ERR_BUSY    = -7,
    CORE_ERR_TIMEOUT = -8,
    CORE_ERR_CANCEL  = -9,
    CORE_ERR_NOSPC   = -10,
    CORE_ERR_UNSAFE  = -11, /* refused to protect hearing: unknown DAC, volume not set */
    CORE_ERR_STATE   = -12  /* call is not valid now */
};

static inline const char *core_strerror(int err)
{
    switch (err) {
    case CORE_ERR_ARG:     return "bad argument";
    case CORE_ERR_NOMEM:   return "out of memory";
    case CORE_ERR_IO:      return "read or write failed";
    case CORE_ERR_CORRUPT: return "damaged file";
    case CORE_ERR_UNSUPP:  return "format not supported";
    case CORE_ERR_NOENT:   return "not found";
    case CORE_ERR_BUSY:    return "busy";
    case CORE_ERR_TIMEOUT: return "timed out";
    case CORE_ERR_CANCEL:  return "cancelled";
    case CORE_ERR_NOSPC:   return "storage full";
    case CORE_ERR_UNSAFE:  return "refused for hearing safety";
    case CORE_ERR_STATE:   return "not possible now";
    default:               return err >= 0 ? "ok" : "unknown error";
    }
}

/* ---- audio -------------------------------------------------------------- */
typedef enum core_codec {
    CODEC_NONE = 0,
    CODEC_PCM,      /* WAV, AIFF */
    CODEC_FLAC, CODEC_ALAC, CODEC_APE, CODEC_WAVPACK,
    CODEC_MP1, CODEC_MP2, CODEC_MP3,
    CODEC_AAC, CODEC_VORBIS, CODEC_OPUS, CODEC_WMA,
    CODEC_DSD,      /* DSF, DFF, SACD ISO, uncompressed */
    CODEC_DST,      /* losslessly packed DSD in DFF and SACD ISO */
    CODEC_COUNT
} core_codec;

typedef enum core_sample {
    SAMPLE_S32 = 0, /* int32_t, left-justified: full scale is 2^31, any bit depth */
    SAMPLE_DSD8     /* uint8_t, 8 one-bit samples, oldest in the top bit */
} core_sample;

/* Interleaved audio. One frame is one value per channel. For SAMPLE_DSD8 a frame
 * is one byte per channel, so frames per second = rate / 8. */
typedef struct core_format {
    uint32_t    rate;      /* PCM: Hz. DSD: bit clock, 2822400 for DSD64 */
    uint8_t     channels;  /* 1..8 from a decoder, always 2 into the output */
    uint8_t     bits;      /* significant bits: 8..32 for PCM, 1 for DSD */
    core_sample sample;
} core_format;

static inline uint32_t core_frames_per_sec(const core_format *f)
{
    return f->sample == SAMPLE_DSD8 ? f->rate / 8u : f->rate;
}

/* ---- outputs ------------------------------------------------------------ */
typedef enum core_port {
    PORT_OFF = 0,
    PORT_HEADPHONE,  /* 3.5 mm, volume active */
    PORT_LINEOUT,    /* 3.5 mm, fixed level; the user chooses this, never automatic */
    PORT_BALANCED,   /* 2.5 mm */
    PORT_SPDIF,
    PORT_USB_DAC,    /* an external DAC, we are the USB host */
    PORT_BLUETOOTH,
    PORT_COUNT
} core_port;

#define PORT_BIT(p) (1u << (unsigned)(p))

typedef enum out_mode { OUT_PCM = 0, OUT_DOP, OUT_DSD_NATIVE } out_mode;

/* ---- track facts -------------------------------------------------------- */
#define CORE_TEXT 128  /* UTF-8, always NUL-terminated, cut on a character boundary */
#define CORE_PATH 512

typedef uint32_t core_id;  /* library id; 0 is "none". A file keeps its id across rescans, and an
                            * id is never reused for another file while the app runs */

/* dB, 0.01 steps. Use CORE_GAIN_NONE when the tag is missing. */
#define CORE_GAIN_NONE INT16_MIN

typedef struct core_replaygain {
    int16_t  track_cdb, album_cdb;    /* -650 is -6.50 dB */
    uint16_t track_peak, album_peak;  /* 4096 is full scale, 0 is unknown */
} core_replaygain;

/* Everything a tag reader can find. All text may be empty. */
typedef struct core_tags {
    char     title[CORE_TEXT], artist[CORE_TEXT], album[CORE_TEXT];
    char     album_artist[CORE_TEXT], genre[CORE_TEXT], composer[CORE_TEXT];
    uint16_t year, track_no, disc_no;  /* 0 is unknown */
    core_replaygain rg;
    uint32_t art_offset, art_size;     /* embedded picture, raw bytes in the file; 0 is none */
} core_tags;

/* ======== data shared with the UI through player_api.h ======== */

/* ---- playback ---- */
typedef enum eng_state { ENG_STOPPED = 0, ENG_LOADING, ENG_PLAYING, ENG_PAUSED } eng_state;
typedef enum eng_repeat { ENG_REPEAT_OFF = 0, ENG_REPEAT_ALL, ENG_REPEAT_ONE } eng_repeat;

typedef struct eng_status {
    eng_state  state;
    core_id    id;
    int32_t    index, count;        /* place in the queue and its length; index -1 when empty */
    int64_t    position_ms;         /* what is heard now, not what is decoded */
    int64_t    duration_ms;         /* -1 unknown */
    core_codec codec;
    core_format file;               /* as stored */
    uint32_t   out_rate;            /* as sent */
    out_mode   out;
    uint8_t    bit_perfect;         /* 1: no gain, EQ, resampling or mixing was applied */
    uint8_t    dsp_bypassed;        /* 1: EQ is on but this rate is too high for the CPU */
    uint8_t    shuffle;
    uint8_t    live;                /* svc_live: not 0 while an outside source plays; index is then -1 */
    eng_repeat repeat;
    uint32_t   underruns;
} eng_status;

/* ---- library ---- */
typedef enum lib_kind {
    LIB_SONGS = 0, LIB_ALBUMS, LIB_ARTISTS, LIB_ALBUM_ARTISTS, LIB_GENRES, LIB_COMPOSERS,
    LIB_FORMATS, LIB_FOLDERS, LIB_PLAYLISTS, LIB_FAVORITES, LIB_RECENT_PLAYED,
    LIB_RECENT_ADDED, LIB_RADIO,
    LIB_KIND_COUNT
} lib_kind;

typedef enum lib_sort {
    LIB_BY_NAME = 0, LIB_BY_NAME_DOWN, LIB_BY_ADDED, LIB_BY_ADDED_DOWN,
    /* LIB_ALBUMS only, other lists take them as LIB_BY_NAME. By album artist, and the letters of the rows and
     * of lib_list_letter are those of the artist. No artist: at the very end */
    LIB_BY_ARTIST,          /* then album name */
    LIB_BY_ARTIST_YEAR      /* then year, oldest first, unknown last; then name */
} lib_sort;

/* What a reset of the library forgets. Never a music file, and nothing on a card. */
enum {
    LIB_RESET_INDEX     = 1,  /* songs, albums and so on. A new scan finds them again */
    LIB_RESET_PLAYS     = 2,  /* favourites, play counts, recently played */
    LIB_RESET_PLAYLISTS = 4,  /* the playlists made on the player. Those on the card are files of the listener */
    LIB_RESET_ALL       = 7
};

/* One question. Examples:
 *   every album                 { LIB_ALBUMS }
 *   the albums of an artist     { LIB_ALBUMS, LIB_ARTISTS, artist_id }
 *   the songs of an album       { LIB_SONGS, LIB_ALBUMS, album_id }   in disc and track order
 *   a folder                    { LIB_FOLDERS, LIB_FOLDERS, folder_id }  subfolders, then songs
 *   search                      { LIB_SONGS, .., search = "blue" }   matches inside words, no case or accents */
typedef struct lib_query {
    lib_kind kind;
    lib_kind parent_kind;   /* used when parent is not 0 */
    core_id  parent;
    lib_sort sort;
    char     search[64];    /* "" is everything */
} lib_query;

/* One line of a list, ready to draw. */
typedef struct lib_row {
    core_id  id;
    lib_kind kind;          /* in a folder list: LIB_FOLDERS or LIB_SONGS */
    core_id  art;           /* for lib_art; 0 when there is none */
    uint32_t duration_ms;   /* song, or the total of an album or playlist */
    uint16_t count;         /* songs inside; 0 for a song */
    uint16_t track_no;
    uint8_t  favorite, missing;     /* missing: its card is not inserted */
    uint8_t  letter;        /* A-Z, '#' for the rest: for the letter rail */
    char     title[CORE_TEXT];
    char     subtitle[CORE_TEXT];   /* artist of a song or album, "12 songs" is left to the UI */
} lib_row;

/* Full facts of one song for the Now Playing and info screens. */
typedef struct lib_track {
    core_id   id, album_id, artist_id, art;
    core_tags tags;
    core_codec codec;
    core_format fmt;
    uint32_t  bitrate, duration_ms;
    uint64_t  file_size;
    int32_t   start75, len75;  /* CUE and SACD range; 0 and -1 for a whole file */
    uint8_t   favorite, has_lyrics;
    char      path[CORE_PATH];
} lib_track;

typedef struct lib_scan_status {
    uint8_t  running;
    uint32_t files, tracks, failed;
    char     folder[CORE_TEXT];
} lib_scan_status;

typedef struct lib_lyric { int32_t ms; uint32_t text; } lib_lyric;

/* ---- services ---- */
typedef enum svc_link { LINK_OFF = 0, LINK_STARTING, LINK_IDLE, LINK_CONNECTING, LINK_CONNECTED, LINK_FAILED } svc_link;
typedef enum svc_usb_mode { USB_STORAGE = 0, USB_DAC, USB_CHARGE } svc_usb_mode;
/* Sound that comes from outside the library and plays through the engine. */
typedef enum svc_live {
    LIVE_NONE = 0,
    LIVE_USB,       /* we are the computer's USB DAC */
    LIVE_AIRPLAY,
    LIVE_DLNA
} svc_live;
typedef enum svc_bt_codec { BT_AUTO = 0, BT_SBC, BT_AAC, BT_LDAC, BT_UAT } svc_bt_codec;

enum {  /* svc_status.jacks */
    JACK_HEADSET = 1, JACK_LINEOUT = 2, JACK_BALANCED = 4, JACK_SPDIF = 8, JACK_USB_DAC = 16
};

typedef struct svc_status {
    int8_t   battery;            /* percent, -1 unknown */
    uint8_t  charging, usb_power;
    uint8_t  jacks;
    uint8_t  cards;              /* bit 0 /mnt/sd_0, bit 1 /mnt/udisk_0 */
    uint8_t  usb_connected;      /* a computer is attached and has configured us */
    svc_usb_mode usb_mode;
    svc_link bt, wifi;
    uint8_t  airplay, dlna;      /* receivers are running */
    int8_t   wifi_rssi;          /* dBm, 0 unknown */
    char     bt_name[64], bt_addr[18], bt_codec[16];
    char     wifi_ssid[33], wifi_ip[16];
    uint64_t card_free, card_size;
    int32_t  sleep_left_s;       /* sleep timer, -1 off */
    uint8_t  bt_scanning, wifi_scanning;   /* a search runs, or starts as soon as the radio is up */
} svc_status;

typedef enum svc_key { SVC_KEY_NONE = 0, SVC_KEY_PLAY, SVC_KEY_NEXT, SVC_KEY_PREV, SVC_KEY_VOL_UP, SVC_KEY_VOL_DOWN } svc_key;

typedef struct svc_bt_device {
    char    addr[18], name[64];
    uint8_t paired, connected, audio;      /* audio: it is a speaker or headphones */
} svc_bt_device;

typedef struct svc_wifi_net {
    char    ssid[33];
    int8_t  rssi;
    uint8_t secured, saved, connected;
} svc_wifi_net;

#ifdef __cplusplus
}
#endif
#endif
