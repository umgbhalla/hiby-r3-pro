/* lib_thumb.c - one small picture of every cover, ready made, in <dir>/thumbs.bin. Decoding a cover out of a song takes
 * 20 to 200 ms on the player, reading it from here well under 1 ms, so lists can show covers at once.
 *
 * File: one block of 8192 bytes { head, key of each place }, then one 64 x 64 RGB565 picture (8192 bytes) per place.
 * A key says from which file (path, size, time) the picture was made, so it stays right when ids change. 0: free.
 * Pictures are on the flash before the keys that name them: after a power cut a picture is missing, never wrong. */
#include "lib_index.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define PX     64
#define BLOCK  8192
#define PLACES ((BLOCK - 16) / 8)
#define NOWHERE (-1)
#define KEEP_FREE (4u << 20)     /* what stays free on the flash for everything else */
#define SAVE_EVERY 16

typedef struct head { char magic[8]; uint32_t px, places; } head;
typedef struct block { head h; uint64_t key[PLACES]; } block;
typedef struct entry { core_id art; int32_t place; uint64_t key; } entry;
_Static_assert(sizeof(block) == BLOCK && PX * PX * 2 == BLOCK, "one block each");

struct lib_thumbs {
    int             fd;
    pthread_mutex_t lk;          /* e, n: the UI thread reads while the worker fills */
    entry          *e;           /* every cover of the library, by id */
    int             n;
    block           b;           /* from here on: worker only */
    bool            busy[PLACES];  /* belongs to a cover of this library */
    int             at, warm, unsaved;
    bool            full;
};

static const head kHead = { "HBTHMB2", PX, PLACES };      /* the number goes up when the pictures would look different */

static bool put_at(int fd, int64_t off, const void *p, size_t n)
{
    const char *c = p;
    while (n) {
        ssize_t r = pwrite(fd, c, n, (off_t)off);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        c += r; off += r; n -= (size_t)r;
    }
    return true;
}

static bool save_keys(lib_thumbs *t)
{
    t->unsaved = 0;
    return !fsync(t->fd) && put_at(t->fd, 0, &t->b, sizeof t->b) && !fsync(t->fd);
}

lib_thumbs *lib_thumbs_open(const char *dir)
{
    char path[CORE_PATH];
    lib_thumbs *t = lib_join(path, sizeof path, dir, "thumbs.bin") ? calloc(1, sizeof *t) : NULL;
    if (!t) return NULL;
    t->fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (t->fd < 0) { free(t); return NULL; }
    pthread_mutex_init(&t->lk, NULL);
    struct stat st;
    lib_file f = { t->fd, 0 };
    if (!fstat(t->fd, &st)) f.size = st.st_size;
    if (f.size < BLOCK || lib_pread(&f, 0, &t->b, sizeof t->b) != sizeof t->b || memcmp(&t->b.h, &kHead, sizeof kHead)) {
        memset(&t->b, 0, sizeof t->b);
        t->b.h = kHead;
        if (ftruncate(t->fd, 0) || !save_keys(t)) { lib_thumbs_close(t); return NULL; }
        f.size = BLOCK;
    }
    for (int i = 0; i < PLACES; i++) if (((int64_t)i + 2) * BLOCK > f.size) t->b.key[i] = 0;
    return t;
}

void lib_thumbs_close(lib_thumbs *t)
{
    if (!t) return;
    if (t->unsaved) save_keys(t);
    close(t->fd);
    pthread_mutex_destroy(&t->lk);
    free(t->e);
    free(t);
}

static int by_art(const void *a, const void *b)
{
    core_id x = ((const entry *)a)->art, y = ((const entry *)b)->art;
    return (x > y) - (x < y);
}

typedef struct place { uint64_t key; int32_t at; } place;
static int by_key(const void *a, const void *b)
{
    uint64_t x = ((const place *)a)->key, y = ((const place *)b)->key;
    return (x > y) - (x < y);
}

static uint64_t key_of(const lib_index *x, const lib_trk *t)
{
    char path[CORE_PATH];
    if (!lib_ix_path(x, t, path)) return 0;
    uint32_t v[3] = { t->size_lo, t->size_hi, t->mtime };
    uint64_t k = lib_hash64(path, strlen(path), LIB_HASH_INIT);
    if (t->flags & TF_EMBED) return lib_hash64(v, sizeof v, k) | 1;
    const char *name = t->folder != LIB_NONE ? x->s + x->d[t->folder].art : "";
    return name[0] ? lib_hash64(name, strlen(name), k) | 1 : 0;
}

/* After a scan. again: the listener asked to read everything again, so make all pictures of this library again. */
int lib_thumbs_sync(lib_thumbs *t, library *l, int again)
{
    if (!t || !l) return CORE_ERR_ARG;
    int n = 0, used = 0, want = 0;
    entry *e = NULL;
    pthread_rwlock_rdlock(&l->lock);
    const lib_index *x = l->ix;
    if (x && x->n && !(e = malloc((size_t)x->n * sizeof *e))) { pthread_rwlock_unlock(&l->lock); return CORE_ERR_NOMEM; }
    for (uint32_t i = 0; x && i < x->n; i++) {
        const lib_trk *k = &x->t[i];
        if (k->art_id != k->id || (k->flags & TF_RADIO)) continue;    /* the song that lends its cover to the others */
        uint64_t key = key_of(x, k);
        if (key) e[n++] = (entry){ k->id, NOWHERE, key };
    }
    pthread_rwlock_unlock(&l->lock);
    qsort(e, (size_t)n, sizeof *e, by_art);

    place *p = malloc(PLACES * sizeof *p);
    if (!p) { free(e); return CORE_ERR_NOMEM; }
    for (int i = 0; i < PLACES; i++) if (t->b.key[i]) p[used++] = (place){ t->b.key[i], i };
    qsort(p, (size_t)used, sizeof *p, by_key);
    memset(t->busy, 0, sizeof t->busy);
    for (int i = 0; i < n; i++) {
        place k = { e[i].key, 0 }, *f = again ? NULL : bsearch(&k, p, (size_t)used, sizeof *p, by_key);
        if (f) { e[i].place = f->at; t->busy[f->at] = true; }
        else want++;
    }
    free(p);

    pthread_mutex_lock(&t->lk);
    entry *old = t->e;
    t->e = e;
    t->n = n;
    pthread_mutex_unlock(&t->lk);
    free(old);
    t->at = t->warm = 0;
    t->full = false;

    /* Places of covers that are not here now (another card) are kept as long as there is room. The flash must know that
     * such a place is free before another picture goes there. */
    int free_now = 0;
    bool gave = false;
    for (int i = 0; i < PLACES; i++) free_now += !t->b.key[i];
    for (int i = 0; i < PLACES && (again || free_now < want); i++) {
        if (!t->b.key[i] || t->busy[i]) continue;
        t->b.key[i] = 0;
        free_now++;
        gave = true;
    }
    if (gave && !save_keys(t)) t->full = true;
    return want;
}

static entry *find(lib_thumbs *t, core_id art)
{
    entry k = { art, 0, 0 };
    return t->n ? bsearch(&k, t->e, (size_t)t->n, sizeof *t->e, by_art) : NULL;
}

int lib_thumbs_get(lib_thumbs *t, core_id art, uint16_t out[PX * PX])
{
    if (!t || !art || !out) return CORE_ERR_ARG;
    pthread_mutex_lock(&t->lk);
    const entry *e = find(t, art);
    int place = e ? e->place : NOWHERE;
    lib_file f = { t->fd, ((int64_t)PLACES + 1) * BLOCK };      /* more than there is: it only reads what is there */
    /* read under the lock: nobody gives this place to another picture meanwhile */
    bool ok = place != NOWHERE && lib_pread(&f, ((int64_t)place + 1) * BLOCK, out, BLOCK) == BLOCK;
    pthread_mutex_unlock(&t->lk);
    return ok ? CORE_OK : CORE_ERR_NOENT;
}

/* Keeps a picture that was made anyway. Worker thread. */
int lib_thumbs_put(lib_thumbs *t, core_id art, const uint16_t pix[PX * PX])
{
    if (!t || !pix) return CORE_ERR_ARG;
    if (t->full) return CORE_ERR_NOSPC;
    entry *e = find(t, art);      /* only this thread changes e, so no lock for looking */
    if (!e || e->place != NOWHERE) return CORE_OK;
    int i = 0;
    struct statvfs v;
    while (i < PLACES && t->b.key[i]) i++;
    if (i == PLACES || fstatvfs(t->fd, &v) || (uint64_t)v.f_bavail * v.f_frsize < KEEP_FREE ||
        !put_at(t->fd, ((int64_t)i + 1) * BLOCK, pix, BLOCK)) {
        t->full = true;           /* until the next sync */
        return CORE_ERR_NOSPC;
    }
    t->b.key[i] = e->key;
    t->busy[i] = true;
    pthread_mutex_lock(&t->lk);
    e->place = i;
    pthread_mutex_unlock(&t->lk);
    if (++t->unsaved >= SAVE_EVERY) save_keys(t);
    return CORE_OK;
}

/* One small piece of work, for when there is nothing else to do. 1: call again, 0: all done. Worker thread. */
int lib_thumbs_step(lib_thumbs *t, library *l)
{
    uint16_t pix[PX * PX];
    if (!t || !l) return 0;
    if (t->warm < t->n) {         /* reads what is there once, so that it lies in the memory the system has left */
        for (int k = 0; k < 8 && t->warm < t->n; k++) lib_thumbs_get(t, t->e[t->warm++].art, pix);
        return 1;
    }
    while (!t->full && t->at < t->n) {
        const entry *e = &t->e[t->at++];
        if (e->place != NOWHERE) continue;
        if (lib_art(l, e->art, PX, pix) == CORE_OK) lib_thumbs_put(t, e->art, pix);
        return 1;
    }
    if (t->unsaved) save_keys(t);
    return 0;
}
