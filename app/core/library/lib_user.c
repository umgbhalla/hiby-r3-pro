/* lib_user.c - what belongs to the listener: favourites, play counts, playlists.
 * Kept apart from the index, by path, so a lost or rebuilt index loses nothing. Owner: core/library. */
#include "lib_index.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#define USER_MAX      40000u
#define USER_FILE_MAX (2u << 20)
#define PL_FILE_MAX   (1u << 20)
#define PL_MAX        500u
#define PL_ITEMS_MAX  10000

uint64_t lib_user_key(const char *path, int32_t start75)
{
    uint64_t h = lib_hash64(path, strlen(path), LIB_HASH_INIT);
    return start75 ? lib_hash64(&start75, sizeof start75, h) : h;
}

static uint32_t user_slot(const library *l, uint64_t key)
{
    uint32_t lo = 0, hi = l->nuser;
    while (lo < hi) {
        uint32_t m = (lo + hi) / 2;
        if (l->user[m].key < key) lo = m + 1;
        else hi = m;
    }
    return lo;
}

const lib_user *lib_user_find(const library *l, uint64_t key)
{
    uint32_t i = user_slot(l, key);
    return i < l->nuser && l->user[i].key == key ? &l->user[i] : NULL;
}

static lib_user *user_get(library *l, uint64_t key)
{
    uint32_t i = user_slot(l, key);
    if (i < l->nuser && l->user[i].key == key) return &l->user[i];
    if (l->nuser >= USER_MAX) return NULL;
    if (l->nuser == l->ucap) {
        uint32_t c = l->ucap ? l->ucap * 2 : 64;
        lib_user *q = realloc(l->user, c * sizeof *q);
        if (!q) return NULL;
        l->user = q;
        l->ucap = c;
    }
    memmove(l->user + i + 1, l->user + i, (l->nuser - i) * sizeof *l->user);
    memset(&l->user[i], 0, sizeof *l->user);
    l->user[i].key = key;
    l->nuser++;
    return &l->user[i];
}

/* "HUSR", version, count, seq, crc, entries. A copy to write, made under the lock. */
static uint8_t *user_image(const library *l, size_t *total)
{
    size_t n = (size_t)l->nuser * sizeof *l->user;
    uint8_t *b = malloc(20 + n);
    if (!b) return NULL;
    uint32_t h[4] = {1, l->nuser, l->seq, 0};
    memcpy(b, "HUSR", 4);
    if (n) memcpy(b + 20, l->user, n);
    h[3] = lib_crc32(lib_crc32(0, h, 12), b + 20, n);
    memcpy(b + 4, h, 16);
    *total = 20 + n;
    return b;
}

void lib_user_load(library *l)
{
    char path[CORE_PATH];
    size_t len = 0;
    if (!lib_join(path, sizeof path, l->dir, "userdata.bin")) return;
    uint8_t *b = lib_slurp(path, USER_FILE_MAX, &len);
    if (!b) return;
    uint32_t h[4];
    if (len >= 20 && !memcmp(b, "HUSR", 4)) {
        memcpy(h, b + 4, 16);
        if (h[0] == 1 && h[1] <= USER_MAX && len == 20 + (size_t)h[1] * sizeof(lib_user) &&
            h[3] == lib_crc32(lib_crc32(0, h, 12), b + 20, len - 20)) {
            l->user = malloc(h[1] ? h[1] * sizeof(lib_user) : 1);
            if (l->user) {
                memcpy(l->user, b + 20, len - 20);
                l->nuser = l->ucap = h[1];
                l->seq = h[2];
            }
        }
    }
    free(b);
}

static int track_key(library *l, core_id id, uint64_t *key)
{
    const lib_trk *t = lib_ix_by_id(l->ix, id);
    char p[CORE_PATH];
    if (!t || !lib_ix_path(l->ix, t, p)) return CORE_ERR_NOENT;
    *key = lib_user_key(p, t->start75);
    return CORE_OK;
}

/* on < 0: one more play */
static int user_change(library *l, core_id id, int on)
{
    if (!l) return CORE_ERR_ARG;
    char path[CORE_PATH];
    if (!lib_join(path, sizeof path, l->dir, "userdata.bin")) return CORE_ERR_ARG;
    uint8_t *b = NULL;
    size_t n = 0;
    pthread_mutex_lock(&l->io);
    pthread_rwlock_wrlock(&l->lock);
    uint64_t key;
    int err = track_key(l, id, &key);
    if (err == CORE_OK) {
        lib_user *u = user_get(l, key);
        bool dirty = false;
        if (!u) err = CORE_ERR_NOSPC;
        else if (on < 0) {
            if (u->plays < UINT32_MAX) u->plays++;
            u->last_seq = ++l->seq;        /* an order, not a time: the clock may be wrong */
            dirty = true;
        } else if (u->fav != (on != 0)) {
            u->fav = on != 0;
            dirty = true;
        }
        if (dirty && (b = user_image(l, &n)) == NULL) err = CORE_ERR_NOMEM;
    }
    pthread_rwlock_unlock(&l->lock);
    if (b) err = lib_write_atomic(path, b, n);
    pthread_mutex_unlock(&l->io);
    free(b);
    return err;
}

int lib_set_favorite(library *l, core_id track, int on) { return user_change(l, track, on != 0); }
int lib_mark_played(library *l, core_id id) { return user_change(l, id, -1); }

/* ---- playlists: <dir>/playlists/pl<n>.m3u8 ---- */
static bool pl_path(const library *l, uint32_t id, char out[CORE_PATH])
{
    return snprintf(out, CORE_PATH, "%s/playlists/pl%u.m3u8", l->dir, (unsigned)id) < CORE_PATH;
}

uint32_t lib_card_pl_id(const char *path)
{
    return 0x80000000u | (uint32_t)lib_hash64(path, strlen(path), LIB_HASH_INIT);
}

static lib_own *own_find(library *l, core_id id)
{
    for (uint32_t i = 0; i < l->nown; i++)
        if (l->own[i].id == id) return &l->own[i];
    return NULL;
}

static lib_own *own_add(library *l, uint32_t id, const char *name)
{
    if (l->nown >= PL_MAX) return NULL;
    if (l->nown == l->owncap) {
        uint32_t c = l->owncap ? l->owncap * 2 : 16;
        lib_own *q = realloc(l->own, c * sizeof *q);
        if (!q) return NULL;
        l->own = q;
        l->owncap = c;
    }
    lib_own *o = &l->own[l->nown++];
    o->id = id;
    lib_scopy(o->name, sizeof o->name, name);
    if (id >= l->next_pl) l->next_pl = id + 1;
    return o;
}

void lib_own_load(library *l)
{
    char dir[CORE_PATH];
    l->next_pl = 1;
    if (!lib_join(dir, sizeof dir, l->dir, "playlists")) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        unsigned id = 0;
        char ext[8] = "";
        if (sscanf(e->d_name, "pl%9u.%7s", &id, ext) != 2 || strcmp(ext, "m3u8") || !id || id >= 0x40000000u) continue;
        char path[CORE_PATH], name[CORE_TEXT];
        if (!pl_path(l, id, path)) continue;
        char *text = lib_load_text(path, PL_FILE_MAX);
        if (!text) continue;
        snprintf(name, sizeof name, "Playlist %u", id);
        const char *n = strstr(text, "#PLAYLIST:");
        if (n) {
            n += 10;
            size_t k = strcspn(n, "\n");
            if (k && k < sizeof name) { memcpy(name, n, k); name[k] = 0; }
        }
        free(text);
        (void)own_add(l, id, name);
    }
    closedir(d);
}

typedef struct item { char *path; int32_t start75; } item;
typedef struct items { item *v; int n, cap; } items;

static void items_free(items *it)
{
    for (int i = 0; i < it->n; i++) free(it->v[i].path);
    free(it->v);
}

static bool items_push(items *it, const char *path, int32_t start75)
{
    if (it->n >= PL_ITEMS_MAX) return false;
    if (it->n == it->cap) {
        int c = it->cap ? it->cap * 2 : 32;
        item *q = realloc(it->v, (size_t)c * sizeof *q);
        if (!q) return false;
        it->v = q;
        it->cap = c;
    }
    size_t n = strlen(path) + 1;
    char *p = malloc(n);
    if (!p) return false;
    memcpy(p, path, n);
    it->v[it->n].path = p;
    it->v[it->n++].start75 = start75;
    return true;
}

static int items_read(const char *path, items *it)
{
    char *text = lib_load_text(path, PL_FILE_MAX);
    if (!text) return CORE_ERR_IO;
    char base[CORE_PATH];
    lib_scopy(base, sizeof base, path);
    char *sl = strrchr(base, '/');
    if (sl) *sl = 0;
    lib_m3u_entry *e = malloc(sizeof *e);
    int err = e ? CORE_OK : CORE_ERR_NOMEM;
    const char *cur = text;
    while (e && lib_m3u_next(&cur, base, e))
        if (!items_push(it, e->path, e->start75)) { err = it->n >= PL_ITEMS_MAX ? CORE_OK : CORE_ERR_NOMEM; break; }
    free(e);
    free(text);
    return err;
}

static int own_write(library *l, const lib_own *o, const items *it)
{
    char path[CORE_PATH], num[48];
    if (!pl_path(l, o->id, path)) return CORE_ERR_ARG;
    lib_buf b = {0};
    lib_buf_str(&b, "#EXTM3U\n#PLAYLIST:");
    lib_buf_str(&b, o->name);
    lib_buf_str(&b, "\n");
    for (int i = 0; i < it->n; i++) {
        if (it->v[i].start75) {
            snprintf(num, sizeof num, "#HIBY-CUE:%ld\n", (long)it->v[i].start75);
            lib_buf_str(&b, num);
        }
        lib_buf_str(&b, it->v[i].path);
        lib_buf_str(&b, "\n");
    }
    int err = b.fail ? CORE_ERR_NOMEM : b.len > PL_FILE_MAX ? CORE_ERR_NOSPC : lib_write_atomic(path, b.p, b.len);
    free(b.p);
    return err;
}

/* a name is one line of text */
static void clean_name(char out[CORE_TEXT], const char *name)
{
    lib_convert(out, CORE_TEXT, name, strlen(name), ENC_AUTO, false);
}

core_id lib_playlist_new(library *l, const char *name)
{
    if (!l || !name) return 0;
    char n[CORE_TEXT];
    clean_name(n, name);
    if (!n[0]) return 0;
    pthread_mutex_lock(&l->io);
    items none = {0};
    lib_own next = { l->next_pl, "" };
    lib_scopy(next.name, sizeof next.name, n);
    core_id id = 0;
    if (l->nown < PL_MAX && own_write(l, &next, &none) == CORE_OK) {
        pthread_rwlock_wrlock(&l->lock);
        if (own_add(l, next.id, n)) id = next.id;
        pthread_rwlock_unlock(&l->lock);
    }
    pthread_mutex_unlock(&l->io);
    return id;
}

typedef enum pl_op { OP_RENAME, OP_ADD, OP_REMOVE, OP_MOVE } pl_op;

static int edit(library *l, core_id pl, pl_op op, const char *name, const core_id *ids, int a, int b)
{
    if (!l) return CORE_ERR_ARG;
    pthread_mutex_lock(&l->io);          /* only writers change l->own, and we are the writer */
    int err = CORE_ERR_NOENT;
    items it = {0};
    char path[CORE_PATH];
    lib_own *o = own_find(l, pl);
    if (pl & 0x80000000u) err = CORE_ERR_UNSUPP;     /* a file on the card: we do not rewrite it */
    else if (o && pl_path(l, o->id, path) && (err = items_read(path, &it)) == CORE_OK) {
        lib_own next = *o;
        if (op == OP_RENAME) {
            clean_name(next.name, name);
            if (!next.name[0]) err = CORE_ERR_ARG;
        } else if (op == OP_ADD) {
            pthread_rwlock_rdlock(&l->lock);
            for (int i = 0; i < a && err == CORE_OK; i++) {
                const lib_trk *t = lib_ix_by_id(l->ix, ids[i]);
                char p[CORE_PATH];
                if (!t || !lib_ix_path(l->ix, t, p)) continue;
                if (!items_push(&it, p, t->start75)) err = CORE_ERR_NOSPC;
            }
            pthread_rwlock_unlock(&l->lock);
        } else if (a < 0 || a >= it.n || (op == OP_MOVE && (b < 0 || b >= it.n))) {
            err = CORE_ERR_ARG;
        } else {
            item x = it.v[a];
            memmove(it.v + a, it.v + a + 1, (size_t)(it.n - a - 1) * sizeof x);
            if (op == OP_REMOVE) { free(x.path); it.n--; }
            else {
                memmove(it.v + b + 1, it.v + b, (size_t)(it.n - 1 - b) * sizeof x);
                it.v[b] = x;
            }
        }
        if (err == CORE_OK) err = own_write(l, &next, &it);
        if (err == CORE_OK) {
            pthread_rwlock_wrlock(&l->lock);
            *o = next;
            pthread_rwlock_unlock(&l->lock);
        }
    }
    pthread_mutex_unlock(&l->io);
    items_free(&it);
    return err;
}

int lib_playlist_rename(library *l, core_id pl, const char *name) { return name ? edit(l, pl, OP_RENAME, name, NULL, 0, 0) : CORE_ERR_ARG; }
int lib_playlist_add(library *l, core_id pl, const core_id *tracks, int n) { return tracks && n >= 0 ? edit(l, pl, OP_ADD, NULL, tracks, n, 0) : CORE_ERR_ARG; }
int lib_playlist_remove(library *l, core_id pl, int index) { return edit(l, pl, OP_REMOVE, NULL, NULL, index, 0); }
int lib_playlist_move(library *l, core_id pl, int from, int to) { return edit(l, pl, OP_MOVE, NULL, NULL, from, to); }

int lib_playlist_delete(library *l, core_id pl)
{
    if (!l) return CORE_ERR_ARG;
    if (pl & 0x80000000u) return CORE_ERR_UNSUPP;
    pthread_mutex_lock(&l->io);
    int err = CORE_ERR_NOENT;
    lib_own *o = own_find(l, pl);
    char path[CORE_PATH];
    if (o && pl_path(l, o->id, path)) {
        if (unlink(path) != 0) err = CORE_ERR_IO;
        else {
            pthread_rwlock_wrlock(&l->lock);
            *o = l->own[--l->nown];      /* the number is not given out again */
            pthread_rwlock_unlock(&l->lock);
            err = CORE_OK;
        }
    }
    pthread_mutex_unlock(&l->io);
    return err;
}

/* ---- forgetting ---- each step first on flash, then in memory: a loss of power leaves every file whole */
static int reset_index(library *l)
{
    lib_index *x = lib_ix_new(), *old = l->ix;      /* only the holder of "scanning" changes it */
    if (!x) return CORE_ERR_NOMEM;
    x->gen = old->gen;
    x->salt = old->salt;
    lib_load_radio(l, x);
    int err = x->nomem ? CORE_ERR_NOMEM : lib_ix_finish(x, false);
    /* saved with the next free id, so that an id from before, in a queue say, never means another song */
    if (err == CORE_OK) err = lib_ix_save(x, l->next_id, l->dir);
    if (err != CORE_OK) { lib_ix_free(x); return err; }
    pthread_rwlock_wrlock(&l->lock);
    l->ix = x;
    pthread_rwlock_unlock(&l->lock);
    lib_ix_free(old);
    return CORE_OK;
}

static int reset_plays(library *l)
{
    char path[CORE_PATH];
    if (!lib_join(path, sizeof path, l->dir, "userdata.bin")) return CORE_ERR_ARG;
    if (unlink(path) != 0 && errno != ENOENT) return CORE_ERR_IO;
    pthread_rwlock_wrlock(&l->lock);
    l->nuser = l->seq = 0;
    pthread_rwlock_unlock(&l->lock);
    return CORE_OK;
}

static int reset_playlists(library *l)
{
    while (l->nown) {
        char path[CORE_PATH];
        if (!pl_path(l, l->own[l->nown - 1].id, path)) return CORE_ERR_ARG;
        if (unlink(path) != 0 && errno != ENOENT) return CORE_ERR_IO;
        pthread_rwlock_wrlock(&l->lock);
        l->nown--;                          /* next_pl stays: the numbers are not given out again */
        pthread_rwlock_unlock(&l->lock);
    }
    return CORE_OK;
}

int lib_reset(library *l, int what)
{
    if (!l || what <= 0 || what & ~LIB_RESET_ALL) return CORE_ERR_ARG;
    if (atomic_exchange(&l->scanning, 1)) return CORE_ERR_BUSY;
    int err = CORE_OK;
    pthread_mutex_lock(&l->io);
    pthread_rwlock_wrlock(&l->lock);        /* waits out a lib_add_file. Later ones see "scanning" */
    pthread_rwlock_unlock(&l->lock);
    if (what & LIB_RESET_PLAYS) err = reset_plays(l);
    if (!err && (what & LIB_RESET_PLAYLISTS)) err = reset_playlists(l);
    if (!err && (what & LIB_RESET_INDEX)) err = reset_index(l);
    pthread_mutex_unlock(&l->io);
    atomic_store(&l->scanning, 0);
    return err;
}

/* the file behind a playlist id; the lock is held */
static bool pl_file(library *l, core_id pl, char path[CORE_PATH])
{
    if (!(pl & 0x80000000u)) return own_find(l, pl) && pl_path(l, pl, path);
    const lib_index *x = l->ix;
    for (uint32_t i = 0; i < x->npl; i++)
        if (lib_join(path, CORE_PATH, x->s + x->d[x->pl[i].folder].path, x->s + x->pl[i].name) && lib_card_pl_id(path) == pl)
            return true;
    return false;
}

/* Track ids in playlist order; entries that are not in the library are left out. Lock held. */
int lib_pl_tracks(library *l, core_id pl, core_id **out)
{
    char path[CORE_PATH];
    *out = NULL;
    if (!pl_file(l, pl, path)) return CORE_ERR_NOENT;
    items it = {0};
    int err = items_read(path, &it);
    core_id *v = err == CORE_OK ? malloc(it.n ? (size_t)it.n * sizeof *v : 1) : NULL;
    if (!v) { items_free(&it); return err == CORE_OK ? CORE_ERR_NOMEM : err; }
    int n = 0;
    for (int i = 0; i < it.n; i++) {
        uint32_t count = 0, at = lib_ix_find_path(l->ix, it.v[i].path, &count);
        for (uint32_t k = 0; k < count; k++) {
            const lib_trk *t = &l->ix->t[l->ix->by_path[at + k].idx];
            if (t->start75 == it.v[i].start75) { v[n++] = t->id; break; }
        }
    }
    items_free(&it);
    *out = v;
    return n;
}

/* Paths below the directory of the export are written relative to it, so the card can move. */
int lib_playlist_export(library *l, core_id pl, const char *m3u_path)
{
    if (!l || !m3u_path || !m3u_path[0] || strlen(m3u_path) >= CORE_PATH) return CORE_ERR_ARG;
    char path[CORE_PATH], dir[CORE_PATH];
    items it = {0};
    pthread_rwlock_rdlock(&l->lock);
    int err = pl_file(l, pl, path) ? items_read(path, &it) : CORE_ERR_NOENT;
    pthread_rwlock_unlock(&l->lock);
    if (err == CORE_OK) {
        lib_scopy(dir, sizeof dir, m3u_path);
        char *sl = strrchr(dir, '/');
        if (sl) sl[1] = 0;
        else dir[0] = 0;
        lib_buf b = {0};
        lib_buf_str(&b, "#EXTM3U\n");
        for (int i = 0; i < it.n; i++) {
            const char *p = it.v[i].path;
            if (dir[0] && !strncmp(p, dir, strlen(dir))) {
                p += strlen(dir);
                if (*p == '#' || *p == ' ' || *p == '\t') lib_buf_str(&b, "./");   /* else a comment, or trimmed */
            }
            lib_buf_str(&b, p);
            lib_buf_str(&b, "\n");
        }
        err = b.fail ? CORE_ERR_NOMEM : lib_write_atomic(m3u_path, b.p, b.len);
        free(b.p);
    }
    items_free(&it);
    return err;
}
