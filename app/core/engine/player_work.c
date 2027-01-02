/* player_work.c - the worker thread behind player_api.h: lists, pictures, lyrics, playlists, scans.
 * Everything here may be slow. Results reach the UI as events. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "player_int.h"
#include "../library/lib_extra.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define G pl_G
#define FOLDER_DEPTH 10

/* ---- collecting songs ---- */
typedef struct bag { core_id *id; int n; } bag;

static int bag_open(bag *b)
{
    b->n = 0;
    b->id = malloc(ENG_QUEUE_MAX * sizeof *b->id);
    return b->id ? CORE_OK : CORE_ERR_NOMEM;
}

static void add_list(bag *b, const lib_list *l)
{
    int n = lib_list_count(l);
    if (n > ENG_QUEUE_MAX - b->n) n = ENG_QUEUE_MAX - b->n;
    if (n > 0 && (n = lib_list_ids(l, 0, n, b->id + b->n)) > 0) b->n += n;
}

static void add_songs(bag *b, lib_kind kind, core_id id)
{
    lib_query q;
    lib_list *l;
    memset(&q, 0, sizeof q);
    q.kind = LIB_SONGS;
    q.parent_kind = kind;
    q.parent = id;
    l = lib_query_run(G.lib, &q);
    if (!l) return;
    add_list(b, l);
    lib_list_free(l);
}

/* A folder: its own songs, and when it has none, those of the folders inside. */
static void add_folder(bag *b, core_id id, int depth)
{
    int before = b->n, i, n;
    lib_query q;
    lib_list *l;
    lib_row row;
    add_songs(b, LIB_FOLDERS, id);
    if (b->n > before || depth >= FOLDER_DEPTH) return;
    memset(&q, 0, sizeof q);
    q.kind = q.parent_kind = LIB_FOLDERS;
    q.parent = id;
    l = lib_query_run(G.lib, &q);
    if (!l) return;
    n = lib_list_count(l);
    for (i = 0; i < n && b->n < ENG_QUEUE_MAX && !atomic_load(&G.quit); i++)
        if (lib_list_rows(G.lib, l, i, 1, &row) == 1 && row.kind == LIB_FOLDERS && row.id != id) add_folder(b, row.id, depth + 1);
    lib_list_free(l);
}

static void add_item(bag *b, lib_kind kind, core_id id)
{
    if (kind == LIB_SONGS || kind == LIB_RADIO) { if (b->n < ENG_QUEUE_MAX) b->id[b->n++] = id; }
    else if (kind == LIB_FOLDERS) add_folder(b, id, 0);
    else add_songs(b, kind, id);
}

/* What one row of this kind of list is: a song, or something with songs inside. */
static int holds_songs(lib_kind k)
{
    return k == LIB_ALBUMS || k == LIB_ARTISTS || k == LIB_ALBUM_ARTISTS || k == LIB_GENRES || k == LIB_COMPOSERS ||
           k == LIB_FORMATS || k == LIB_PLAYLISTS;
}

static void start(const bag *b, int at, int shuffle, lib_kind set_kind, core_id set_id, const lib_query *ctx, uint32_t asked)
{
    if (b->n <= 0) { pl_event_out(PL_EV_NOTICE, 0, CORE_ERR_NOENT, "No songs here"); return; }
    if (shuffle) {
        cfg_set(CFG_SHUFFLE, 1);
        pl_modes();
        if (at < 0) at = (int)(eng_now_us() / 7u % (uint64_t)b->n);
    }
    if (at < 0 || at >= b->n) at = 0;
    pthread_mutex_lock(&G.lk);
    G.set_kind = set_kind;
    G.set_id = set_id;
    G.played = 0;
    if (ctx) G.set_ctx = *ctx;
    else memset(&G.set_ctx, 0, sizeof G.set_ctx);
    pthread_mutex_unlock(&G.lk);
    if (eng_set_queue(G.eng, b->id, b->n, at) < 0 || pl_start_asked(asked) < 0) pl_event_out(PL_EV_NOTICE, 0, CORE_ERR_BUSY, "Player is busy");
}

static void play_list(const pl_job *j)
{
    const pl_list *s = j->list;
    lib_query none;
    lib_row row;
    bag b;
    int at = j->a;
    memset(&none, 0, sizeof none);
    if (!s->l || bag_open(&b) < 0) return;
    if (holds_songs(s->q.kind) || s->q.kind == LIB_FOLDERS) {
        if (lib_list_rows(G.lib, s->l, at < 0 ? 0 : at, 1, &row) != 1) { free(b.id); return; }
        if (row.kind != LIB_SONGS) {                     /* the songs inside that row */
            add_item(&b, row.kind, row.id);
            start(&b, j->b ? -1 : 0, j->b, row.kind, row.id, &s->q, j->asked);
        } else {                                         /* a song among folders: the folder's songs */
            int i;
            add_songs(&b, LIB_FOLDERS, s->q.parent);
            for (i = 0; i < b.n && b.id[i] != row.id; i++) { }
            if (i == b.n) { b.n = 0; add_item(&b, LIB_SONGS, row.id); i = 0; }
            start(&b, i, j->b, LIB_FOLDERS, s->q.parent, &none, j->asked);
        }
    } else {
        int in_set = s->q.parent && !s->q.search[0] && (s->q.parent_kind == LIB_ALBUMS || s->q.parent_kind == LIB_FOLDERS);
        add_list(&b, s->l);
        start(&b, at, j->b, in_set ? s->q.parent_kind : LIB_SONGS, in_set ? s->q.parent : 0, &none, j->asked);
    }
    free(b.id);
}

/* ---- carrying on into the next album or folder ---- */

/* Walks the folders in the order they are shown. *state: 0 looking for id, 1 past it, 2 found. */
static void next_folder(bag *b, core_id from, core_id id, int *state, core_id *found, int depth, int *left)
{
    lib_query q;
    lib_list *l;
    lib_row row;
    int i, n;
    if (depth > FOLDER_DEPTH || --*left < 0 || atomic_load(&G.quit)) return;
    memset(&q, 0, sizeof q);
    q.kind = q.parent_kind = LIB_FOLDERS;
    q.parent = from;
    l = lib_query_run(G.lib, &q);
    if (!l) return;
    n = lib_list_count(l);
    for (i = 0; i < n && *state < 2; i++) {
        if (lib_list_rows(G.lib, l, i, 1, &row) != 1 || row.kind != LIB_FOLDERS) continue;
        if (*state == 1) {
            add_songs(b, LIB_FOLDERS, row.id);
            if (b->n) { *state = 2; *found = row.id; break; }
        } else if (row.id == id) {
            *state = 1;
        }
        next_folder(b, row.id, id, state, found, depth + 1, left);
    }
    lib_list_free(l);
}

static void next_set(uint32_t asked)
{
    lib_kind kind;
    core_id id, found = 0;
    lib_query q;
    bag b;
    eng_status st;
    pthread_mutex_lock(&G.lk);
    kind = G.set_kind;
    id = G.played ? G.set_id : 0;    /* nothing was heard: the card is gone, do not run through it all */
    q = G.set_ctx;
    pthread_mutex_unlock(&G.lk);
    if (!id || !cfg_get(CFG_FOLDER_SKIP) || bag_open(&b) < 0) return;
    if (kind == LIB_ALBUMS) {
        lib_list *l;
        if (q.kind != LIB_ALBUMS) { memset(&q, 0, sizeof q); q.kind = LIB_ALBUMS; }
        l = lib_query_run(G.lib, &q);
        if (l) {
            int i, n = lib_list_count(l);
            core_id a[2] = { 0, 0 };
            for (i = 0; i < n && a[0] != id; i++) if (lib_list_ids(l, i, 1, a) != 1) break;
            if (a[0] == id && i < n && lib_list_ids(l, i, 1, &found) == 1) add_songs(&b, LIB_ALBUMS, found);
            lib_list_free(l);
        }
    } else if (kind == LIB_FOLDERS) {
        int state = 0, left = 400;
        next_folder(&b, 0, id, &state, &found, 0, &left);
        if (state != 2) b.n = 0;
    }
    eng_get_status(G.eng, &st);
    if (b.n && found && st.state == ENG_STOPPED) start(&b, 0, 0, kind, found, &q, asked);   /* not when the user was faster */
    free(b.id);
}

/* ---- lyrics ---- */
static void load_lyrics(core_id id)
{
    pl_lyrics *y = calloc(1, sizeof *y), *old;
    int n = CORE_ERR_NOMEM;
    if (y) {
        y->id = id;
        n = lib_lyrics(G.lib, id, y->line, (int)(sizeof y->line / sizeof y->line[0]), y->text, sizeof y->text);
        y->text[sizeof y->text - 1] = 0;
        y->n = n < 0 ? 0 : n;
    }
    pthread_mutex_lock(&G.lk);
    old = G.lyr;
    G.lyr = y;
    pthread_mutex_unlock(&G.lk);
    free(old);
    pl_event_out(PL_EV_LYRICS, id, n, NULL);
}

/* ---- playlists ---- */
static void export_list(core_id id)
{
    lib_query q;
    lib_list *l;
    char name[CORE_TEXT] = "", path[CORE_PATH + CORE_TEXT + 16];
    int i, n, r = CORE_ERR_NOENT;
    char *c;
    memset(&q, 0, sizeof q);
    q.kind = LIB_PLAYLISTS;
    l = lib_query_run(G.lib, &q);
    n = l ? lib_list_count(l) : 0;
    for (i = 0; i < n; i++) {
        lib_row row;
        if (lib_list_rows(G.lib, l, i, 1, &row) == 1 && row.id == id) { memcpy(name, row.title, sizeof name); break; }
    }
    lib_list_free(l);
    /* Without a card the folder is still there, in the player's own small memory. */
    if (name[0] && !G.music[0]) {
        svc_status s;
        memset(&s, 0, sizeof s);
        if (!G.no_svc) svc_get_status(&s);
        if (!(s.cards & 1)) { pl_event_out(PL_EV_NOTICE, id, CORE_ERR_NOENT, "No card to export to"); return; }
    }
    if (name[0]) {
        for (c = name; *c; c++) if ((unsigned char)*c < 32 || strchr("/\\:*?\"<>|", *c)) *c = '_';  /* what FAT does not allow */
        if (name[0] == '.') name[0] = '_';
        snprintf(path, sizeof path, "%s/%s.m3u8", G.music[0] ? G.music : "/mnt/sd_0", name);
        r = lib_playlist_export(G.lib, id, path);
    }
    pl_event_out(PL_EV_NOTICE, id, r, r < 0 ? "Playlist was not exported" : "Playlist exported");
}

/* ---- forgetting ---- */

/* Ends a scan, and keeps others away: they wait as scan_again. 0: it did not end, after 5 s.
 * had: there was one. forced: it was reading every file again. */
static int scan_stop(int *had, int *forced)
{
    int i;
    *had = *forced = 0;
    for (i = 0; i < 250 && !atomic_load(&G.quit); i++) {
        int busy;
        pthread_mutex_lock(&G.lk);
        busy = G.scanning;
        if (busy) { *had = 1; *forced |= G.scan_forced; G.scan_again = 0; lib_scan_cancel(G.lib); }
        else G.scanning = 1;
        pthread_mutex_unlock(&G.lk);
        if (!busy) return 1;
        usleep(20000);
    }
    return 0;
}

static void reset_library(int what)
{
    int r = CORE_ERR_BUSY, again, had, forced;
    if (scan_stop(&had, &forced)) {
        if (what & LIB_RESET_INDEX) {             /* its ids mean nothing any more */
            pthread_mutex_lock(&G.lk);
            G.set_id = 0;
            pthread_mutex_unlock(&G.lk);
            eng_set_queue(G.eng, NULL, 0, 0);
        }
        r = lib_reset(G.lib, what);
        if (what & LIB_RESET_INDEX) { pl_art_forget(); lib_thumbs_sync(G.thumbs, G.lib, 0); pl_store_save(); }
        pthread_mutex_lock(&G.lk);
        again = G.scan_again;
        G.scanning = G.scan_again = 0;
        pthread_mutex_unlock(&G.lk);
        pl_event_out(PL_EV_LIBRARY, 0, 0, NULL);
    } else {
        again = 0;
    }
    pl_event_out(PL_EV_NOTICE, 0, r, r < 0 ? "The library was not reset" : "Library reset");
    if ((again || had || (what & LIB_RESET_INDEX)) && !atomic_load(&G.quit)) pl_scan_start(forced);
}

static void run_job(const pl_job *j)
{
    int r = CORE_OK;
    bag b;
    switch (j->type) {
    case JOB_QUERY: {
        lib_list *l = lib_query_run(G.lib, &j->list->q);
        int n = l ? lib_list_count(l) : CORE_ERR_NOMEM, closed;
        pthread_mutex_lock(&G.lk);
        j->list->l = l;
        j->list->ready = 1;
        closed = j->list->closed;
        pthread_mutex_unlock(&G.lk);
        if (!closed) pl_event_out(PL_EV_LIST, j->list->handle, n, NULL);
        break;
    }
    case JOB_PLAY_LIST: play_list(j); break;
    case JOB_PLAY_ITEM:
        if (bag_open(&b) < 0) break;
        add_item(&b, (lib_kind)j->a, j->id);
        start(&b, j->b ? -1 : 0, j->b, (lib_kind)j->a, j->id, NULL, j->asked);
        free(b.id);
        break;
    case JOB_ENQUEUE:
        if (bag_open(&b) < 0) break;
        add_item(&b, (lib_kind)j->a, j->id);
        r = b.n ? eng_insert(G.eng, b.id, b.n, j->b) : CORE_ERR_NOENT;
        free(b.id);
        if (r < 0) pl_event_out(PL_EV_NOTICE, j->id, r, r == CORE_ERR_NOSPC ? "The queue is full" : "Nothing was added");
        break;
    case JOB_NEXT_SET: next_set(j->asked); break;
    case JOB_LYRICS: load_lyrics(j->id); break;
    case JOB_FAVORITE: r = lib_set_favorite(G.lib, j->id, j->a); goto changed;
    case JOB_PLAYED: lib_mark_played(G.lib, j->id); break;
    case JOB_PL_NEW: {
        core_id id = lib_playlist_new(G.lib, j->text);
        if (id) pl_event_out(PL_EV_LIBRARY, id, 0, NULL);
        else pl_event_out(PL_EV_NOTICE, 0, CORE_ERR_IO, "Playlist was not made");
        break;
    }
    case JOB_PL_RENAME: r = lib_playlist_rename(G.lib, j->id, j->text); goto changed;
    case JOB_PL_DELETE: r = lib_playlist_delete(G.lib, j->id); goto changed;
    case JOB_PL_ADD:
        if (bag_open(&b) < 0) break;
        add_item(&b, (lib_kind)j->a, j->id2);
        r = b.n ? lib_playlist_add(G.lib, j->id, b.id, b.n) : CORE_ERR_NOENT;
        free(b.id);
        goto changed;
    case JOB_PL_REMOVE: r = lib_playlist_remove(G.lib, j->id, j->a); goto changed;
    case JOB_PL_MOVE: r = lib_playlist_move(G.lib, j->id, j->a, j->b); goto changed;
    case JOB_PL_EXPORT: export_list(j->id); break;
    case JOB_SAVE: pl_store_save(); break;
    case JOB_RESET: reset_library(j->a); break;
    case JOB_EQ_READ: pl_eq_read(); break;
    default: break;
    }
    return;
changed:
    if (r < 0) pl_event_out(PL_EV_NOTICE, j->id, r, core_strerror(r));
    else pl_event_out(PL_EV_LIBRARY, j->id, 0, NULL);
}

void pl_list_unref(pl_list *s)
{
    lib_list *l = NULL;
    pthread_mutex_lock(&G.lk);
    if (--s->refs == 0) { l = s->l; memset(s, 0, sizeof *s); }
    pthread_mutex_unlock(&G.lk);
    lib_list_free(l);
}

/* ---- pictures ---- */

/* Makes room by throwing out the pictures that were not asked for the longest. Never one that
 * was handed out since the last pl_poll: the UI may be drawing it. */
void pl_art_trim(size_t need)
{
    while (G.art_bytes + need > PL_ART_MAX) {
        pl_art_slot *old = NULL;
        int i;
        for (i = 0; i < PL_ARTS; i++) {
            pl_art_slot *a = &G.art[i];
            if (a->state == ART_READY && a->used != G.polls && (!old || (int32_t)(a->used - old->used) < 0)) old = a;
        }
        if (!old) return;
        free(old->pix);
        G.art_bytes -= (size_t)old->px * (size_t)old->px * 2;
        memset(old, 0, sizeof *old);
    }
}

/* After a scan: covers may be new, and one that failed gets another chance. */
void pl_art_forget(void)
{
    int i;
    pthread_mutex_lock(&G.lk);
    for (i = 0; i < PL_ARTS; i++) {
        pl_art_slot *a = &G.art[i];
        if (a->state == ART_BAD) memset(a, 0, sizeof *a);
        else if (a->state == ART_READY && a->used != G.polls) {
            free(a->pix);
            G.art_bytes -= (size_t)a->px * (size_t)a->px * 2;
            memset(a, 0, sizeof *a);
        }
    }
    pthread_mutex_unlock(&G.lk);
}

static int load_art(void)
{
    pl_art_slot *a = NULL;
    uint16_t *pix;
    core_id id;
    int i, px, r;
    size_t size;
    pthread_mutex_lock(&G.lk);
    for (i = 0; i < PL_ARTS; i++)   /* the newest wish first: that is what is on the screen now */
        if (G.art[i].state == ART_WANTED && (!a || (int32_t)(G.art[i].order - a->order) > 0)) a = &G.art[i];
    if (!a) { pthread_mutex_unlock(&G.lk); return 0; }
    a->state = ART_LOADING;          /* from here on nobody but us touches this slot */
    id = a->art;
    px = a->px;
    pthread_mutex_unlock(&G.lk);
    size = (size_t)px * (size_t)px * 2;
    pix = malloc(size);
    r = pix ? lib_art(G.lib, id, px, pix) : CORE_ERR_NOMEM;
    if (r == CORE_OK && px == 64 && G.thumbs) lib_thumbs_put(G.thumbs, id, pix);
    pthread_mutex_lock(&G.lk);
    if (r < 0) { free(pix); a->state = ART_BAD; }
    else { pl_art_trim(size); a->pix = pix; a->state = ART_READY; G.art_bytes += size; }
    pthread_mutex_unlock(&G.lk);
    pl_event_out(PL_EV_ART, id, r < 0 ? r : px, NULL);
    return 1;
}

/* The big cover of the next song, once the one of this song is there. So it does not come late when the song changes. */
static int look_ahead(void)
{
    eng_status st;
    core_id next;
    lib_track t, n;
    int i, have = 0;
    if (!atomic_load(&G.ahead)) return 0;
    eng_get_status(G.eng, &st);
    if (st.index < 0 || pl_get_track(st.id, &t) < 0) return 0;
    pthread_mutex_lock(&G.lk);
    for (i = 0; i < PL_ARTS; i++)
        if (G.art[i].art == t.art && G.art[i].px == 312 && (G.art[i].state == ART_READY || G.art[i].state == ART_BAD)) have = 1;
    pthread_mutex_unlock(&G.lk);
    if (!have && t.art) return 0;          /* nobody looks at it now. The next wish wakes this thread */
    atomic_store(&G.ahead, 0);
    if (eng_get_queue(G.eng, st.index + 1, &next, 1) < 1 || pl_get_track(next, &n) < 0 || !n.art || n.art == t.art) return 0;
    pl_art(n.art, 312);
    return 1;
}

static int small_covers(void)
{
    uint32_t due;
    if (!G.thumbs) return 0;
    if ((due = atomic_exchange(&G.thumbs_due, 0))) { lib_thumbs_sync(G.thumbs, G.lib, due > 1); return 1; }
    return lib_thumbs_step(G.thumbs, G.lib);
}

void *pl_worker(void *arg)
{
    (void)arg;
    eng_self_nice(15);
    for (;;) {
        pl_job j;
        int have;
        pthread_mutex_lock(&G.lk);
        have = G.job_n > 0;
        if (have) { j = G.job[G.job_at]; G.job_at = (G.job_at + 1) % PL_JOBS; G.job_n--; }
        pthread_mutex_unlock(&G.lk);
        if (atomic_load(&G.quit)) {
            if (!have) break;
            if (j.list) pl_list_unref(j.list);
            continue;
        }
        if (have) {
            run_job(&j);
            if (j.list) pl_list_unref(j.list);
        } else if (!load_art() && !look_ahead() && !small_covers()) {
            eng_sig_wait(&G.s_work, -1);
        }
    }
    return NULL;
}

/* ---- scan ---- on a thread of its own, so that lists and pictures go on meanwhile */
static void *scan_main(void *arg)
{
    const char *roots[3];
    int n = 0, force, r, again;
    (void)arg;
    eng_self_nice(17);
    if (G.music[0]) roots[n++] = G.music;
    else { roots[n++] = "/mnt/sd_0"; roots[n++] = "/mnt/sd_1"; roots[n++] = "/mnt/udisk_0"; }
    do {
        pthread_mutex_lock(&G.lk);
        force = G.scan_forced = G.scan_force;
        G.scan_force = G.scan_again = 0;
        pthread_mutex_unlock(&G.lk);
        r = lib_scan(G.lib, roots, n, force);
        pl_art_forget();
        atomic_store(&G.thumbs_due, force && r >= 0 ? 2 : 1);
        eng_sig_post(&G.s_work);
        pl_event_out(PL_EV_LIBRARY, 0, r < 0 ? r : 0, NULL);
        if (r < 0 && r != CORE_ERR_CANCEL) pl_event_out(PL_EV_NOTICE, 0, r, r == CORE_ERR_NOSPC ? "Too many songs: some are not listed" : core_strerror(r));
        pthread_mutex_lock(&G.lk);
        again = G.scan_again && !atomic_load(&G.quit);
        if (again) lib_scan_arm(G.lib);   /* asked for after the last cancel */
        else G.scanning = 0;
        pthread_mutex_unlock(&G.lk);
    } while (again);
    return NULL;
}

void pl_scan_start(int force)
{
    int join, ok;
    pthread_mutex_lock(&G.lk);
    G.scan_force |= force;
    if (G.lent) { G.scan_held = 1; pthread_mutex_unlock(&G.lk); return; }      /* after SVC_EV_RESUMED */
    if (G.scanning) { G.scan_again = 1; pthread_mutex_unlock(&G.lk); return; }
    G.scanning = 1;
    lib_scan_arm(G.lib);      /* a cancel from now on counts for this scan, even before it has begun */
    join = G.scan_joinable;
    pthread_mutex_unlock(&G.lk);
    if (join) pthread_join(G.t_scan, NULL);   /* it has ended, this does not wait */
    pthread_mutex_lock(&G.lk);           /* the next caller, on another thread, joins what we start here */
    ok = G.scan_joinable = eng_thread(&G.t_scan, 256 * 1024, scan_main, NULL) >= 0;
    if (!ok) G.scanning = 0;
    pthread_mutex_unlock(&G.lk);
    if (!ok) pl_event_out(PL_EV_NOTICE, 0, CORE_ERR_NOMEM, core_strerror(CORE_ERR_NOMEM));
}

void pl_scan_end(void)
{
    int join;
    pthread_mutex_lock(&G.lk); join = G.scan_joinable; pthread_mutex_unlock(&G.lk);
    if (!join) return;
    lib_scan_cancel(G.lib);
    pthread_join(G.t_scan, NULL);
    G.scan_joinable = 0;
}
