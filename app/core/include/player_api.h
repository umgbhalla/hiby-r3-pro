/* player_api.h - the only header the UI includes.
 *
 *   pl_init(NULL);
 *   each frame:  while (pl_poll(&ev)) handle(&ev);
 *                pl_get_status(&st);
 *   keys, taps:  pl_toggle(); pl_set_volume(v); ...
 *
 * Rules:
 *  - Call everything from one thread, the UI thread. Nothing here blocks: a call copies
 *    data or posts work. Only pl_init and pl_shutdown may take time.
 *  - Calls return CORE_OK, or CORE_ERR_* when the request itself is wrong or a queue is
 *    full. What happens later arrives as an event.
 *  - Strings are UTF-8 and always terminated. Structs are plain copies: keep them freely.
 *  - The display (brightness, dim, screen off) belongs to the UI.
 * Owner: core/engine (player.c). */
#ifndef PLAYER_API_H
#define PLAYER_API_H

#include "core_types.h"
#include "settings_keys.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- life ---- */
typedef struct pl_config {          /* all may be NULL or 0 */
    const char *data_dir;           /* default /data/hibyui/core */
    const char *music_dir;          /* default: the mounted cards */
    const char *wav_out;            /* write sound to this file: no sound device is opened and, without "services", no service runs.
                                     * "/dev/null": silent, but at real speed */
    int         services;           /* with wav_out: start the services all the same. Sound still goes only there */
} pl_config;
int  pl_init(const pl_config *c);
void pl_shutdown(void);             /* goes quiet, saves, stops all threads */

/* ---- events ---- */
typedef enum pl_event_type {
    PL_EV_NONE = 0,
    PL_EV_STATE,          /* value: eng_state */
    PL_EV_TRACK,          /* id: the song now heard */
    PL_EV_QUEUE,          /* the queue or its order changed */
    PL_EV_QUEUE_END,
    PL_EV_PLAY_ERROR,     /* id, value: CORE_ERR_*. The player already moved on */
    PL_EV_VOLUME,         /* value: new volume, when something other than the UI changed it */
    PL_EV_PORT,           /* value: core_port now in use */
    PL_EV_LIST,           /* id: the list handle is ready; value: row count or CORE_ERR_* */
    PL_EV_LIBRARY,        /* a scan changed the library: open lists again */
    PL_EV_SCAN,           /* see pl_scan_status */
    PL_EV_ART,            /* id: this art is ready; value: its px, or CORE_ERR_* */
    PL_EV_LYRICS,         /* id: song; value: line count */
    PL_EV_SERVICES,       /* something in svc_status changed */
    PL_EV_BT_LIST,
    PL_EV_WIFI_LIST,
    PL_EV_SETTING,        /* value: cfg_id, when something other than the UI changed it */
    PL_EV_LIVE,           /* value: svc_live that started playing, 0 when it ended */
    PL_EV_SLEEP_DUE,      /* the sleep timer ended; the player is fading out */
    PL_EV_POWER_OFF,      /* value: 1 low battery. About 5 s left */
    PL_EV_NOTICE,         /* text is a short message to show; value: CORE_ERR_* or 0 */
    PL_EV_OUTPUT          /* an answer to pl_output. id: the port asked for; value: PL_OUT_WORKING or PL_OUT_DONE, or
                           * CORE_ERR_*: it failed, text says why. PL_EV_PORT comes before a "done" that moved it */
} pl_event_type;

typedef struct pl_event {
    pl_event_type type;
    uint32_t      id;
    int32_t       value;
    char          text[64];
} pl_event;

int pl_poll(pl_event *ev);          /* 1: one event copied. 0: none */
int pl_event_fd(void);              /* readable while events wait, for poll(). Never read it */

/* ---- now playing ---- */
typedef struct pl_status {
    eng_status play;
    core_port  port;
    uint8_t    volume;              /* 0..100 */
    uint8_t    volume_fixed;        /* 1: line out. The volume keys do nothing */
} pl_status;
void pl_get_status(pl_status *out);           /* cheap: once per frame is fine */
int  pl_get_track(core_id id, lib_track *out);/* from RAM. Id from any row, event or the status */

/* An outside source: USB, AirPlay, DLNA. kind is LIVE_NONE when none plays. */
typedef struct pl_live_info {
    svc_live kind;
    uint8_t  playing;
    uint8_t  can_pause, can_prev, can_next, can_seek;   /* pl_toggle, pl_prev, pl_next, pl_seek work on it */
    char     title[128], artist[128], format[64];       /* "" when unknown */
    int64_t  position_ms, duration_ms;                  /* -1 when unknown */
} pl_live_info;
void pl_get_live_info(pl_live_info *out);               /* cheap: once per frame is fine */

/* ---- transport ---- */
int pl_play(void);
int pl_pause(void);
int pl_toggle(void);
int pl_stop(void);
int pl_next(void);
int pl_prev(void);                  /* restarts the song after its first 3 s */
int pl_seek(int64_t ms);
/* 0..100. Above CFG_VOLUME_MAX it is cut. Returns the volume that is now set. */
int pl_set_volume(int percent);
int pl_set_shuffle(int on);
int pl_set_repeat(eng_repeat r);

/* ---- queue ---- */
/* Replaces the queue by the songs of a list and plays from row. An album or artist list
 * plays the songs inside. This is what a tap on a song does. */
int pl_play_list(uint32_t list, int row, int shuffle);
/* Replaces the queue by one item of any kind: an album, a folder, a playlist, a song. */
int pl_play_item(lib_kind kind, core_id id, int shuffle);
typedef enum pl_where { PL_LAST = -1, PL_NEXT = -2 } pl_where;
int pl_enqueue(lib_kind kind, core_id id, pl_where where);
int pl_queue_rows(int first, int n, lib_row *out);  /* in play order. Returns rows copied */
int pl_queue_jump(int index);
int pl_queue_move(int from, int to);
int pl_queue_remove(int index);
int pl_queue_clear(void);

/* ---- lists ---- open, wait for PL_EV_LIST, read rows while drawing, close.
 * Up to 8 may be open. A handle stays valid, with its old content, until closed. */
uint32_t pl_list_open(const lib_query *q);    /* 0 on failure */
int      pl_list_rows(uint32_t list, int first, int n, lib_row *out);  /* rows copied, 0 until ready */
int      pl_list_letter(uint32_t list, uint8_t letter);                /* row, or -1 */
void     pl_list_close(uint32_t list);

/* ---- art ---- px is one of 64, 120, 240, 312 (Now Playing), 360. */
/* Pointer to px * px RGB565 pixels, or NULL: it is then being loaded and PL_EV_ART
 * follows. The pointer is good until the next pl_poll. */
const uint16_t *pl_art(core_id art, int px);

/* ---- lyrics ---- */
int pl_lyrics_load(core_id track);                       /* PL_EV_LYRICS follows */
int pl_lyrics_line(int i, int32_t *ms, char *text, size_t size);  /* of the last one loaded */

/* ---- library changes ---- */
int pl_scan(int force);
int pl_scan_cancel(void);
/* Forgets what the player wrote down about the music, never the music. what: LIB_RESET_ flags (core_types.h). Settings,
 * networks, radio.m3u8 and every file on a card stay. With LIB_RESET_INDEX the queue is emptied, the music stops and a
 * new scan begins. Ends with PL_EV_LIBRARY and PL_EV_NOTICE (value CORE_OK or CORE_ERR_*). */
int pl_reset_library(int what);
void pl_scan_status(lib_scan_status *out);
int pl_set_favorite(core_id track, int on);
int pl_playlist_new(const char *name);                   /* PL_EV_LIBRARY follows, id: the new one */
int pl_playlist_rename(core_id playlist, const char *name);
int pl_playlist_delete(core_id playlist);
int pl_playlist_add(core_id playlist, lib_kind kind, core_id id);
int pl_playlist_remove(core_id playlist, int index);
int pl_playlist_move(core_id playlist, int from, int to);
int pl_playlist_export(core_id playlist);                /* .m3u8 on the card */

/* ---- settings ---- changes act at once and are saved by themselves. */
typedef struct pl_setting_info { const char *name; int32_t def, min, max; } pl_setting_info;
int32_t pl_setting(cfg_id id);
int32_t pl_set_setting(cfg_id id, int32_t value);        /* returns the value after limits */
int     pl_setting_describe(cfg_id id, pl_setting_info *out);
int     pl_settings_reset(void);
const char *pl_eq_preset_name(int preset);               /* NULL past the last */
int     pl_eq_preset_bands(int preset, int16_t out[CFG_EQ_BANDS]);

/* ---- headphone EQ ---- text files of AutoEq or Equalizer APO in the folder EQ of the card.
 * CFG_HEADPHONE_EQ holds the id of the one that is used. A file that is missing or damaged is off. */
#define PL_EQ_FILES 14                                   /* the first ones by name, and the chosen one */
typedef struct pl_eq_file { int32_t id; uint8_t ok; char name[CORE_TEXT]; } pl_eq_file;   /* ok 0: cannot be used */
/* As they were at the last look: at the start, when a card comes, and at pl_scan. PL_EV_SETTING with CFG_HEADPHONE_EQ
 * follows each look. */
int     pl_eq_files(pl_eq_file *out, int max);

/* ---- system ---- */
void pl_get_services(svc_status *out);
int pl_activity(void);                                   /* call on touch or key: restarts the idle timer */
int pl_screen(int on);                                   /* call when the screen goes on or off. On after pl_init.
                                                          * Off lets music be decoded in long bursts: saves battery.
                                                          * In the dark the device may sleep (docs/design/SLEEP.md) */

/* PORT_OFF: choose by what is plugged in. The order is always: stop, switch, set the volume, play. Music that
 * played goes on by itself, except into the line out: that is full level, so somebody has to press play. That is also
 * so for a song or a phone that was asked for before the line out and is ready only after it.
 * It answers at once with PL_OUT_WORKING and later with done or failed (PL_EV_OUTPUT, pl_get_output). Asked again
 * meanwhile, only the last one is answered. Not plugged in: fails and changes nothing. The device refuses: the
 * output from before is set again, and the music stays paused. CORE_ERR_BUSY: USB or the card has the device now. */
int pl_output(core_port port);
typedef enum pl_output_state { PL_OUT_IDLE = 0, PL_OUT_WORKING, PL_OUT_DONE, PL_OUT_FAILED } pl_output_state;
typedef struct pl_output_status {
    pl_output_state state;                               /* of the last pl_output. IDLE: none yet */
    core_port       wanted;                              /* what it asked for */
    core_port       port;                                /* in use, as in pl_status: the old one while it works */
    int32_t         error;                               /* FAILED: CORE_ERR_*, else 0 */
} pl_output_status;
void pl_get_output(pl_output_status *out);               /* cheap */

int pl_bt_enable(int on);
int pl_bt_scan(int on);
int pl_bt_devices(svc_bt_device *out, int max);
int pl_bt_pair(const char *addr);
int pl_bt_connect(const char *addr);
int pl_bt_disconnect(const char *addr);
int pl_bt_forget(const char *addr);

int pl_wifi_enable(int on);
int pl_wifi_scan(void);
int pl_wifi_networks(svc_wifi_net *out, int max);
int pl_wifi_connect(const char *ssid, const char *password);
int pl_wifi_forget(const char *ssid);
/* All saved Wi-Fi networks and their passwords, nothing else. Ends with PL_EV_NOTICE, value CORE_OK or CORE_ERR_*. */
int pl_reset_networks(void);

int pl_usb_mode(svc_usb_mode mode);                      /* USB_DAC and USB_STORAGE stop playback */
int pl_card_eject(int card);
int pl_sleep_timer(int minutes);                         /* 0 cancels */
int pl_power_off(void);
int pl_reboot(void);
int pl_start_updater(void);                              /* ask the user twice first */
int pl_set_clock(int64_t unix_seconds);

#ifdef __cplusplus
}
#endif
#endif
