/* player_int.h - shared by player.c, player_work.c and player_store.c only. */
#ifndef PLAYER_INT_H
#define PLAYER_INT_H

#include "eng_int.h"
#include "library.h"
#include "output.h"
#include "player_api.h"
#include "services.h"
#include "settings.h"

#define PL_LISTS   8
#define PL_EVENTS  64
#define PL_JOBS    64
#define PL_MSGS    32
#define PL_ART_MAX (4 * 1024 * 1024)
#define PL_ARTS    160

/* ---- a list the UI opened ---- */
typedef struct pl_list {
    uint32_t  handle;        /* 0: free */
    int       refs, closed, ready;
    lib_query q;
    lib_list *l;
} pl_list;

/* ---- work for the worker thread ---- */
typedef enum pl_job_type {
    JOB_QUERY = 1, JOB_PLAY_LIST, JOB_PLAY_ITEM, JOB_ENQUEUE, JOB_NEXT_SET, JOB_LYRICS, JOB_FAVORITE, JOB_PLAYED,
    JOB_PL_NEW, JOB_PL_RENAME, JOB_PL_DELETE, JOB_PL_ADD, JOB_PL_REMOVE, JOB_PL_MOVE, JOB_PL_EXPORT, JOB_SAVE,
    JOB_RESET, JOB_EQ_READ
} pl_job_type;

typedef struct pl_job {
    pl_job_type type;
    int         a, b;
    core_id     id, id2;
    pl_list    *list;
    char        text[CORE_TEXT];
    uint32_t    asked;       /* pl_state.asked when it was asked for. pl_job_add sets it */
} pl_job;

/* ---- messages for the player's control thread ---- */
typedef enum pl_msg_type {
    MSG_SVC = 1, MSG_OUTPUT, MSG_EJECT, MSG_POWER_OFF, MSG_REBOOT, MSG_UPDATER, MSG_USB_MODE
} pl_msg_type;
typedef struct pl_msg { pl_msg_type type; int a; uint32_t no; svc_event ev; } pl_msg;   /* no: MSG_OUTPUT, see out_no. Else: asked */

enum {  /* pl_state.todo: things where only the last state counts */
    DO_VOLUME = 1, DO_FILTER = 2, DO_ROUTE = 4, DO_TRACK = 8, DO_STATE = 16, DO_SAVE = 32, DO_UNFADE = 64,
    DO_LIVE = 128,           /* the helper thread is done opening an outside source */
    DO_OUTPUT = 256,         /* the engine has carried out a route that pl_output asked for, or failed after it */
    DO_RESUMED = 512         /* SVC_EV_RESUMED found the message queue full */
};

enum { ART_FREE = 0, ART_WANTED, ART_LOADING, ART_READY, ART_BAD };
typedef struct pl_art_slot {
    core_id   art;
    int16_t   px;
    uint8_t   state;
    uint32_t  used;          /* poll number when the UI last asked */
    uint32_t  order;
    uint16_t *pix;
} pl_art_slot;

typedef struct pl_lyrics { core_id id; int n; lib_lyric line[1000]; char text[64 * 1024]; } pl_lyrics;

typedef struct pl_state {
    int        up;
    char       dir[200], music[CORE_PATH];
    int        wav;            /* sound goes to a file or nowhere, never to a device */
    int        no_svc;         /* the services were not started */
    output    *out;
    engine    *eng;
    library   *lib;
    lib_thumbs *thumbs;      /* small covers, ready made. NULL: none, every cover is decoded when it is needed */
    _Atomic uint32_t thumbs_due;   /* 1: the library has changed, 2: make all of them again */
    _Atomic uint32_t ahead;  /* another song plays: get the cover of the one after it */
    pthread_t  t_ctl, t_work, t_scan, t_live;
    decoder    live_dec;     /* what the helper thread t_live opened: its own until DO_LIVE, then the control thread's */
    int        live_rc, live_busy;
    eng_sig    s_ctl, s_work;
    _Atomic uint32_t quit;
    pthread_mutex_t lk;      /* everything below. Never held during a call into another part */

    pl_event   ev[PL_EVENTS];
    int        ev_n;
    int        fd[2], fd_full;

    pl_list    list[PL_LISTS];
    uint32_t   list_gen;
    pl_job     job[PL_JOBS];
    int        job_at, job_n;
    pl_msg     msg[PL_MSGS];
    int        msg_at, msg_n;
    uint32_t   todo;

    pl_art_slot art[PL_ARTS];
    size_t     art_bytes;
    uint32_t   polls, art_order;

    pl_lyrics *lyr;
    lib_scan_status scan;
    int        scanning, scan_joinable, scan_again, scan_force, scan_held;
    int        scan_forced;  /* the scan that runs reads every file again */
    int        lent;         /* open nothing. 1 from SVC_EV_RELEASE_AUDIO on, 2 from SVC_EV_RESUMED on, 0 when the
                              * engine has the order to write the output port again: a play waits behind it */
    int        dark;         /* pl_screen(0) was the last word */

    core_port  port, forced; /* port: where the sound goes, or is on its way to */
    core_port  port_told;    /* what the UI sees: the old one until a pl_output is done */
    pl_output_status out_st; /* of the last pl_output. Its port is not used */
    uint32_t   out_no;       /* number of the last pl_output */
    uint32_t   out_sent;     /* number of the one the engine has, 0: none */
    int        out_back, out_rc, out_err;   /* its answer came; the answer; an error of the output after it */
    uint32_t   asked;        /* counts what may start music later: jobs, messages, and moves to the line out */
    uint32_t   line_at;      /* its value at the last move to the line out. Older wishes do not play there */
    uint8_t    jacks, cards;
    char       bt[18];
    uint32_t   played;       /* something was heard since the queue was set */
    lib_kind   set_kind;     /* the album or folder that plays, for carrying on into the next one */
    core_id    set_id;
    lib_query  set_ctx;
    pl_eq_file eq_file[PL_EQ_FILES];   /* what was in the folder EQ at the last look */
    int        eq_files;
    eng_peq    peq;          /* the headphone EQ that is loaded, and which one it is */
    int32_t    peq_id;
    int32_t    eq_told;      /* the damaged one the user was told about. Worker thread */
    uint32_t   saved_queue;  /* checksum of what queue.txt holds. Worker thread */
} pl_state;

extern pl_state pl_G;

void pl_event_out(pl_event_type t, uint32_t id, int32_t value, const char *text);
int  pl_job_add(const pl_job *j);
void pl_todo(uint32_t what);
void pl_modes(void);
int  pl_start(int (*fn)(engine *));   /* eng_play and the like; CORE_ERR_BUSY while lent */
int  pl_start_asked(uint32_t asked);  /* eng_play for something asked for a while ago. Not into a line out chosen since: CORE_OK, silent */

void *pl_worker(void *arg);      /* player_work.c */
void  pl_scan_start(int force);
void  pl_scan_end(void);
void  pl_list_unref(pl_list *s);
void  pl_art_trim(size_t need);  /* lk held */
void  pl_art_forget(void);

void  pl_apply_dsp(void);        /* player.c: the sound settings to the engine. Any thread */
void  pl_eq_read(void);          /* player_eq.c. Worker thread */

int   pl_store_save(void);       /* player_store.c. Worker thread, or any when the others are gone */
void  pl_store_load(void);

#endif
