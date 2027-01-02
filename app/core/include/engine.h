/* engine.h - queue, decoding, sound shaping, and feeding the output.
 * Every eng_ call is non-blocking: it posts a command or copies a snapshot.
 * Owner: core/engine. The engine knows nothing about the library, settings or services:
 * core/engine/player.c (player_api) connects them. */
#ifndef ENGINE_H
#define ENGINE_H

#include "core_types.h"
#include "decoder.h"
#include "output.h"
#include "settings_keys.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_QUEUE_MAX 30000

/* What to play for an id. CUE and SACD tracks are a range of a bigger file, in 1/75 s. */
typedef struct eng_source {
    char    path[CORE_PATH];   /* absolute path, or http:// for radio */
    int32_t start75;           /* 0 for a whole file */
    int32_t len75;             /* -1: to the end */
    core_replaygain rg;
} eng_source;

typedef enum eng_event_type {
    ENG_EV_STATE = 1,  /* value: eng_state */
    ENG_EV_TRACK,      /* a new track is now heard (not merely decoding). id, value: queue index */
    ENG_EV_QUEUE,      /* the queue or its order changed */
    ENG_EV_END,        /* the last track finished */
    ENG_EV_ERROR,      /* id could not be played, value: CORE_ERR_*. The engine skips it;
                          after 10 failures in a row it stops */
    ENG_EV_ROUTED      /* a route with a number (eng_int.h) was carried out. id: the number, value: CORE_OK or CORE_ERR_* */
} eng_event_type;

typedef struct eng_event {
    eng_event_type type;
    core_id        id;
    int32_t        value;
} eng_event;

/* Called on engine threads. Must return fast and must not call eng_ functions.
 * resolve runs on the decode thread and may read the library index. */
typedef struct eng_hooks {
    void *ctx;
    int  (*resolve)(void *ctx, core_id id, eng_source *out);
    void (*event)(void *ctx, const eng_event *ev);
} eng_hooks;

/* A headphone EQ out of a text file (eng_peq.c). n 0 and pre_db 0: none. */
#define ENG_PEQ_BANDS 10
typedef struct eng_peq_band { uint8_t type; float f, db, q; } eng_peq_band;   /* type: 0 low shelf, 1 peak, 2 high shelf */
typedef struct eng_peq {
    int          n;
    float        pre_db;        /* as in the file. The engine takes off more when the bands need it, and never adds */
    eng_peq_band b[ENG_PEQ_BANDS];
} eng_peq;
/* Reads text in the form of AutoEq and Equalizer APO. Anything it does not know, or out of range:
 * CORE_ERR_CORRUPT, and out is left alone. */
int eng_peq_parse(const char *text, size_t n, eng_peq *out);

/* Sound shaping. Filled from the settings by player.c. Gains in 0.1 dB. */
typedef struct eng_dsp {
    uint8_t  eq_on, tone_on;
    int16_t  eq[CFG_EQ_BANDS];      /* +-120 */
    int16_t  tone[CFG_TONE_BANDS];  /* slider positions, +-tone_range */
    uint8_t  replaygain;            /* CFG_REPLAYGAIN */
    uint16_t speed;                 /* percent; only acts up to 48 kHz, as stock */
    uint16_t width;                 /* percent */
    uint8_t  crossfeed;             /* CFG_CROSSFEED */
    uint8_t  dsd_gain;              /* CFG_DSD_GAIN */
    eng_peq  peq;
} eng_dsp;

typedef struct engine engine;

/* output stays owned by the caller. */
engine *eng_new(output *out, const eng_hooks *hooks);
void    eng_free(engine *e);        /* goes quiet and joins the threads; may block 2 s */

/* queue. The list is copied. start: index to begin with (kept first when shuffling).
 * eng_set_queue does not start playback by itself. */
int  eng_set_queue(engine *e, const core_id *ids, int n, int start);
int  eng_insert(engine *e, const core_id *ids, int n, int at);  /* at -1: the end, -2: after the current */
int  eng_remove(engine *e, int index);
int  eng_move(engine *e, int from, int to);
int  eng_get_queue(engine *e, int first, core_id *out, int max); /* in play order */
int  eng_jump(engine *e, int index);

/* transport */
int  eng_play(engine *e);
int  eng_pause(engine *e);
int  eng_stop(engine *e);           /* keeps the queue */
int  eng_next(engine *e);
int  eng_prev(engine *e);           /* restarts the track after its first 3 s */
int  eng_seek(engine *e, int64_t ms);

/* Plays an outside source instead of the queue until it ends or eng_play is called. The engine takes
 * the decoder over and closes it. kind is shown in eng_status.live. The queue is kept. */
int  eng_play_live(engine *e, svc_live kind, const decoder *live);

/* behaviour */
int  eng_set_modes(engine *e, int shuffle, eng_repeat repeat, int gapless, int fade_ms);
int  eng_set_dsp(engine *e, const eng_dsp *dsp);
int  eng_set_dsd_mode(engine *e, out_mode mode);   /* falls back to PCM when out_dsd_ok says no */
/* 1, as at the start: decode in small pieces, so that drawing is not held up. 0: in long bursts, which saves battery. */
void eng_set_screen(engine *e, int lit);
/* The port changed or vanished: halts, reroutes, resumes only when resume is 1. */
int  eng_reroute(engine *e, core_port port, const char *target, int resume);
/* Releases the audio device and keeps the place. For USB DAC mode, suspend and card removal. */
int  eng_release(engine *e);

void eng_get_status(engine *e, eng_status *out);

/* Ten presets of ten bands in 0.1 dB, as in the stock eq.ini; preset 0 is flat. */
extern const int16_t     eng_eq_presets[10][CFG_EQ_BANDS];
extern const char *const eng_eq_preset_names[10];

#ifdef __cplusplus
}
#endif
#endif
