/* lib_index.c - the index: building, lookups, saving. Owner: core/library. */
#include "lib_index.h"

#include <stdio.h>

lib_index *lib_ix_new(void)
{
    lib_index *x = calloc(1, sizeof *x);
    if (!x) return NULL;
    x->scap = 4096;
    x->s = malloc(x->scap);
    if (!x->s) { free(x); return NULL; }
    x->s[0] = 0;
    x->slen = 1;
    return x;
}

void lib_ix_free(lib_index *x)
{
    if (!x) return;
    free(x->t); free(x->d); free(x->pl); free(x->s); free(x->hash); free(x->by_id); free(x->by_path);
    free(x);
}

static bool grow(lib_index *x, void **p, uint32_t *cap, uint32_t need, uint32_t max, size_t size)
{
    if (need <= *cap) return true;
    if (need > max) return false;
    uint32_t c = *cap ? *cap + *cap / 2 : 64;
    if (c < need) c = need;
    if (c > max) c = max;
    void *q = realloc(*p, (size_t)c * size);
    if (!q) { x->nomem = true; return false; }
    *p = q;
    *cap = c;
    return true;
}

static bool hash_grow(lib_index *x)
{
    uint32_t cap = x->hcap ? x->hcap * 2 : 1024;
    uint32_t *h = calloc(cap, sizeof *h);
    if (!h) { x->nomem = true; return false; }
    for (uint32_t i = 0; i < x->hcap; i++) {
        uint32_t off = x->hash[i];
        if (!off) continue;
        uint32_t j = (uint32_t)lib_hash64(x->s + off, strlen(x->s + off), LIB_HASH_INIT) & (cap - 1);
        while (h[j]) j = (j + 1) & (cap - 1);
        h[j] = off;
    }
    free(x->hash);
    x->hash = h;
    x->hcap = cap;
    return true;
}

uint32_t lib_ix_str(lib_index *x, const char *s)
{
    if (!s || !*s) return 0;
    size_t n = strlen(s);
    if (x->hn * 2 >= x->hcap && !hash_grow(x)) return 0;
    uint32_t j = (uint32_t)lib_hash64(s, n, LIB_HASH_INIT) & (x->hcap - 1);
    while (x->hash[j]) {
        if (!strcmp(x->s + x->hash[j], s)) return x->hash[j];
        j = (j + 1) & (x->hcap - 1);
    }
    if (n + 1 > LIB_MAX_POOL - x->slen || !grow(x, (void **)&x->s, &x->scap, x->slen + (uint32_t)n + 1, LIB_MAX_POOL, 1)) {
        x->full = true;
        return 0;
    }
    uint32_t off = x->slen;
    memcpy(x->s + off, s, n + 1);
    x->slen += (uint32_t)n + 1;
    x->hash[j] = off;
    x->hn++;
    return off;
}

uint32_t lib_ix_dir(lib_index *x, const char *path, uint32_t art)
{
    for (uint32_t i = x->nd; i-- > 0;)
        if (!strcmp(x->s + x->d[i].path, path)) return i;
    /* the parent, when it is listed, comes first */
    uint32_t parent = LIB_NONE;
    char up[CORE_PATH];
    lib_scopy(up, sizeof up, path);
    char *sl;
    while (parent == LIB_NONE && (sl = strrchr(up, '/')) != NULL && sl != up) {
        *sl = 0;
        for (uint32_t i = x->nd; i-- > 0;)
            if (!strcmp(x->s + x->d[i].path, up)) { parent = i; break; }
    }
    if (!grow(x, (void **)&x->d, &x->dcap, x->nd + 1, LIB_MAX_DIRS, sizeof *x->d)) { x->full = true; return LIB_NONE; }
    lib_dir *d = &x->d[x->nd];
    d->path = lib_ix_str(x, path);
    if (!d->path) return LIB_NONE;
    d->parent = parent;
    d->art = art;
    d->id = (uint32_t)lib_hash64(path, strlen(path), LIB_HASH_INIT);
    if (!d->id) d->id = 1;
    for (uint32_t i = 0; i < x->nd;) {             /* two paths with one hash: the next number that is free */
        if (x->d[i].id != d->id) { i++; continue; }
        if (!++d->id) d->id = 1;
        i = 0;
    }
    return x->nd++;
}

lib_trk *lib_ix_add(lib_index *x)
{
    if (!grow(x, (void **)&x->t, &x->cap, x->n + 1, LIB_MAX_TRACKS + 512, sizeof *x->t)) { x->full = true; return NULL; }
    lib_trk *t = &x->t[x->n++];
    memset(t, 0, sizeof *t);
    t->len75 = -1;
    t->rg_t = t->rg_a = CORE_GAIN_NONE;
    return t;
}

bool lib_ix_add_pl(lib_index *x, uint32_t folder, const char *name)
{
    if (!grow(x, (void **)&x->pl, &x->plcap, x->npl + 1, 1000, sizeof *x->pl)) return false;
    uint32_t off = lib_ix_str(x, name);
    if (!off) return false;
    x->pl[x->npl].folder = folder;
    x->pl[x->npl++].name = off;
    return true;
}

bool lib_ix_path(const lib_index *x, const lib_trk *t, char out[CORE_PATH])
{
    if (t->folder == LIB_NONE) { lib_scopy(out, CORE_PATH, x->s + t->name); return true; }
    return lib_join(out, CORE_PATH, x->s + x->d[t->folder].path, x->s + t->name);
}

const char *lib_trk_title(const lib_index *x, const lib_trk *t) { return x->s + (t->title ? t->title : t->name); }

static _Thread_local const lib_index *sort_ix;

static int cmp_title(const void *a, const void *b)
{
    const lib_trk *x = &sort_ix->t[*(const uint32_t *)a], *y = &sort_ix->t[*(const uint32_t *)b];
    const char *p = lib_trk_title(sort_ix, x), *q = lib_trk_title(sort_ix, y);
    int la = lib_letter(p) == '#', lb = lib_letter(q) == '#';   /* A to Z first, then the rest, as on an iPod */
    if (la != lb) return la - lb;
    int d = lib_natcmp(p, q);
    return d ? d : (x->id > y->id) - (x->id < y->id);
}
static int cmp_id(const void *a, const void *b)
{
    uint32_t x = sort_ix->t[*(const uint32_t *)a].id, y = sort_ix->t[*(const uint32_t *)b].id;
    return (x > y) - (x < y);
}
static int cmp_key(const void *a, const void *b)
{
    const lib_key *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return (x->idx > y->idx) - (x->idx < y->idx);
}

int lib_ix_finish(lib_index *x, bool ranked)
{
    size_t n = x->n ? x->n : 1;
    uint32_t *by_id = malloc(n * sizeof *by_id);
    lib_key *by_path = malloc(n * sizeof *by_path);
    if (!by_id || !by_path) { free(by_id); free(by_path); return CORE_ERR_NOMEM; }
    free(x->by_id); free(x->by_path); free(x->hash);
    x->by_id = by_id;
    x->by_path = by_path;
    x->hash = NULL;
    x->hcap = x->hn = 0;
    /* In one folder and album, a song without an album artist takes the one the others agree
     * on; otherwise the album would show twice. */
    for (uint32_t i = 0, end; i < x->n; i = end) {
        for (end = i + 1; end < x->n && x->t[end].folder == x->t[i].folder; end++) {}
        uint32_t seen_album = 0, aa = 0;
        for (uint32_t k = i; k < end; k++) {
            const lib_trk *t = &x->t[k];
            if (!t->album || !t->album_artist) continue;
            if (aa && t->album == seen_album && t->album_artist != aa) { aa = 0; break; }
            if (!aa) { aa = t->album_artist; seen_album = t->album; }
        }
        for (uint32_t k = i; aa && k < end; k++)
            if (x->t[k].album == seen_album && !x->t[k].album_artist) x->t[k].album_artist = aa;
    }

    sort_ix = x;
    for (uint32_t i = 0; i < x->n; i++) x->by_id[i] = i;
    if (!ranked) {
        qsort(x->by_id, x->n, sizeof *x->by_id, cmp_title);
        for (uint32_t i = 0; i < x->n; i++) x->t[x->by_id[i]].rank = i;
    }
    qsort(x->by_id, x->n, sizeof *x->by_id, cmp_id);

    /* art: one id for all songs that show the same picture (same folder and album) */
    uint32_t dir = LIB_NONE, album = 0, embed_art = 0, folder_art = 0;
    for (uint32_t i = 0; i < x->n; i++) {
        lib_trk *t = &x->t[i];
        char p[CORE_PATH];
        if (!lib_ix_path(x, t, p)) p[0] = 0;
        x->by_path[i].key = lib_hash64(p, strlen(p), LIB_HASH_INIT);
        x->by_path[i].idx = i;
        if (t->folder != dir) { dir = t->folder; embed_art = folder_art = 0; album = 0; }
        t->art_id = 0;
        if (t->folder == LIB_NONE) continue;
        if (t->flags & TF_EMBED) {
            if (!embed_art || t->album != album || !t->album) { embed_art = t->id; album = t->album; }
            t->art_id = embed_art;
        } else if (x->d[t->folder].art) {
            if (!folder_art) folder_art = t->id;
            t->art_id = folder_art;
        }
    }
    qsort(x->by_path, x->n, sizeof *x->by_path, cmp_key);
    if (!ranked) lib_group_salt(x);
    return CORE_OK;
}

const lib_trk *lib_ix_by_id(const lib_index *x, core_id id)
{
    uint32_t lo = 0, hi = x->n;
    while (lo < hi) {
        uint32_t m = (lo + hi) / 2;
        const lib_trk *t = &x->t[x->by_id[m]];
        if (t->id == id) return t;
        if (t->id < id) lo = m + 1;
        else hi = m;
    }
    return NULL;
}

uint32_t lib_ix_find_path(const lib_index *x, const char *path, uint32_t *count)
{
    uint64_t k = lib_hash64(path, strlen(path), LIB_HASH_INIT);
    uint32_t lo = 0, hi = x->n;
    while (lo < hi) {
        uint32_t m = (lo + hi) / 2;
        if (x->by_path[m].key < k) lo = m + 1;
        else hi = m;
    }
    uint32_t c = 0;
    while (lo + c < x->n && x->by_path[lo + c].key == k) c++;
    char p[CORE_PATH];
    if (c && (!lib_ix_path(x, &x->t[x->by_path[lo].idx], p) || strcmp(p, path))) c = 0;
    *count = c;
    return lo;
}

/* ---- library.bin ---- written and read by the same machine, so plain structs */
typedef struct ix_head {
    char     magic[4];
    uint32_t version, trk_size, n, nd, npl, slen, next_id, gen, crc;
} ix_head;
#define IX_VERSION 2u      /* 2: names that do not start with A to Z come last */
#define IX_FILE_MAX (10u << 20)

int lib_ix_save(const lib_index *x, uint32_t next_id, const char *dir)
{
    char path[CORE_PATH];
    if (!lib_join(path, sizeof path, dir, "library.bin")) return CORE_ERR_ARG;
    uint32_t n = 0;
    for (uint32_t i = 0; i < x->n; i++)
        if (!(x->t[i].flags & TF_RADIO)) n++;
    ix_head h = { {'H','L','I','B'}, IX_VERSION | x->salt << 8, sizeof(lib_trk), n, x->nd, x->npl, x->slen, next_id, x->gen, 0 };
    size_t total = sizeof h + (size_t)n * sizeof *x->t + (size_t)x->nd * sizeof *x->d + (size_t)x->npl * sizeof *x->pl + x->slen;
    if (total > IX_FILE_MAX) return CORE_ERR_NOSPC;
    uint8_t *buf = malloc(total);
    if (!buf) return CORE_ERR_NOMEM;
    uint8_t *p = buf + sizeof h;
    for (uint32_t i = 0; i < x->n; i++)
        if (!(x->t[i].flags & TF_RADIO)) { memcpy(p, &x->t[i], sizeof *x->t); p += sizeof *x->t; }
    if (x->nd) memcpy(p, x->d, x->nd * sizeof *x->d);
    p += x->nd * sizeof *x->d;
    if (x->npl) memcpy(p, x->pl, x->npl * sizeof *x->pl);
    p += x->npl * sizeof *x->pl;
    memcpy(p, x->s, x->slen);
    h.crc = lib_crc32(lib_crc32(0, &h, sizeof h), buf + sizeof h, total - sizeof h);
    memcpy(buf, &h, sizeof h);
    int err = lib_write_atomic(path, buf, total);
    free(buf);
    return err;
}

/* A checksum only says the file is what was written. Every reference is still checked. */
static bool ix_valid(const lib_index *x, uint32_t next_id)
{
    if (x->s[0] || x->s[x->slen - 1]) return false;
    for (uint32_t i = 0; i < x->nd; i++)
        if (x->d[i].path >= x->slen || x->d[i].art >= x->slen || (x->d[i].parent != LIB_NONE && x->d[i].parent >= i)) return false;
    for (uint32_t i = 0; i < x->npl; i++)
        if (x->pl[i].folder >= x->nd || x->pl[i].name >= x->slen) return false;
    for (uint32_t i = 0; i < x->n; i++) {
        const lib_trk *t = &x->t[i];
        if (!t->id || t->id >= next_id || t->folder >= x->nd || t->name >= x->slen || t->title >= x->slen ||
            t->artist >= x->slen || t->album >= x->slen || t->album_artist >= x->slen || t->genre >= x->slen ||
            t->composer >= x->slen || (t->flags & TF_RADIO) || t->codec >= CODEC_COUNT) return false;
    }
    return true;
}

lib_index *lib_ix_load(const char *dir, uint32_t *next_id)
{
    char path[CORE_PATH];
    size_t len = 0;
    if (!lib_join(path, sizeof path, dir, "library.bin")) return NULL;
    uint8_t *buf = lib_slurp(path, IX_FILE_MAX, &len);
    if (!buf) return NULL;
    lib_index *x = NULL;
    ix_head h;
    if (len < sizeof h) goto bad;
    memcpy(&h, buf, sizeof h);
    uint32_t crc = h.crc;
    h.crc = 0;
    if (memcmp(h.magic, "HLIB", 4) || (h.version & 0xFF) != IX_VERSION || h.trk_size != sizeof(lib_trk) ||
        h.n > LIB_MAX_TRACKS + 512 || h.nd > LIB_MAX_DIRS || h.npl > 1000 || !h.slen || h.slen > LIB_MAX_POOL) goto bad;
    size_t nt = (size_t)h.n * sizeof(lib_trk), nd = (size_t)h.nd * sizeof(lib_dir), np = (size_t)h.npl * sizeof(lib_pl);
    if (len != sizeof h + nt + nd + np + h.slen) goto bad;
    if (lib_crc32(lib_crc32(0, &h, sizeof h), buf + sizeof h, len - sizeof h) != crc) goto bad;
    x = lib_ix_new();
    if (!x) goto bad;
    x->t = malloc(nt ? nt : 1); x->d = malloc(nd ? nd : 1); x->pl = malloc(np ? np : 1);
    char *s = realloc(x->s, h.slen);
    if (s) x->s = s;
    if (!x->t || !x->d || !x->pl || !s) goto bad;
    memcpy(x->t, buf + sizeof h, nt);
    memcpy(x->d, buf + sizeof h + nt, nd);
    memcpy(x->pl, buf + sizeof h + nt + nd, np);
    memcpy(x->s, buf + sizeof h + nt + nd + np, h.slen);
    x->n = x->cap = h.n; x->nd = x->dcap = h.nd; x->npl = x->plcap = h.npl;
    x->slen = x->scap = h.slen; x->gen = h.gen; x->salt = h.version >> 8;
    if (!ix_valid(x, h.next_id)) goto bad;
    *next_id = h.next_id;
    free(buf);
    return x;
bad:
    lib_ix_free(x);
    free(buf);
    return NULL;
}
