/* lib_query.c - open and close, browse and search, track facts, art, lyrics. Owner: core/library. */
#include "lib_index.h"
#include "lib_extra.h"

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

#define RECENT_PLAYED_MAX 200
#define RECENT_ADDED_MAX  500
#define RADIO_ID_BIT      0x40000000u

/* ---- radio: <dir>/radio.m3u8, shown as songs that are not in any other list ---- */
void lib_load_radio(library *l, lib_index *x)
{
    char path[CORE_PATH];
    if (!lib_join(path, sizeof path, l->dir, "radio.m3u8")) return;
    char *text = lib_load_text(path, 256u << 10);
    lib_m3u_entry *e = malloc(sizeof *e);
    const char *cur = text;
    for (int n = 0; text && e && n < 500 && lib_m3u_next(&cur, l->dir, e); ) {
        if (strncmp(e->path, "http", 4)) continue;
        lib_trk *t = lib_ix_add(x);
        if (!t) break;
        t->folder = LIB_NONE;
        t->name = lib_ix_str(x, e->path);
        t->title = lib_ix_str(x, e->title);
        t->flags = TF_RADIO;
        /* the same address gets the same id in every run */
        t->id = RADIO_ID_BIT | ((uint32_t)lib_hash64(e->path, strlen(e->path), LIB_HASH_INIT) & (RADIO_ID_BIT - 1));
        if (!t->name) x->n--;
        else n++;
    }
    free(e);
    free(text);
}

static int mkdirs(const char *path)
{
    char p[CORE_PATH];
    lib_scopy(p, sizeof p, path);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            (void)mkdir(p, 0755);
            *s = '/';
        }
    return mkdir(p, 0755) == 0 || errno == EEXIST ? 0 : -1;
}

library *lib_open(const char *dir, const lib_hooks *hooks)
{
    if (!dir || strlen(dir) > CORE_PATH - 64) return NULL;
    library *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    lib_scopy(l->dir, sizeof l->dir, dir);
    if (hooks) l->hooks = *hooks;
    if (pthread_rwlock_init(&l->lock, NULL)) { free(l); return NULL; }
    if (pthread_mutex_init(&l->io, NULL)) { pthread_rwlock_destroy(&l->lock); free(l); return NULL; }
    char pl[CORE_PATH];
    if (lib_join(pl, sizeof pl, dir, "playlists")) (void)mkdirs(pl);
    l->ix = lib_ix_load(dir, &l->next_id);
    if (!l->ix) {
        l->ix = lib_ix_new();
        l->next_id = 1;
    }
    if (!l->ix) { lib_close(l); return NULL; }
    if (!l->next_id) l->next_id = 1;
    uint32_t saved = l->ix->n;
    lib_load_radio(l, l->ix);
    /* the saved ranks are good unless stations were added: sorting 20k titles takes seconds */
    if (lib_ix_finish(l->ix, saved && saved == l->ix->n) != CORE_OK) { lib_close(l); return NULL; }
    lib_user_load(l);
    lib_own_load(l);
    return l;
}

void lib_close(library *l)
{
    if (!l) return;
    lib_ix_free(l->ix);
    free(l->user);
    free(l->own);
    pthread_rwlock_destroy(&l->lock);
    pthread_mutex_destroy(&l->io);
    free(l);
}

/* ---- group keys ---- */
static uint32_t fold_hash(const char *s, uint32_t h)
{
    uint32_t c;
    while ((c = lib_utf8_next(&s)) != 0) {
        h ^= lib_fold(c);
        h *= 16777619u;
    }
    return h;
}

static bool is_group_kind(lib_kind k) { return k == LIB_ALBUMS || k == LIB_ARTISTS || k == LIB_ALBUM_ARTISTS || k == LIB_GENRES || k == LIB_COMPOSERS || k == LIB_FORMATS; }

static const char *aartist_of(const lib_index *x, const lib_trk *t) { return x->s + (t->album_artist ? t->album_artist : t->artist); }

static uint32_t key_from(const lib_index *x, const lib_trk *t, lib_kind k, uint32_t h)
{
    switch (k) {
    case LIB_ALBUMS:
        if (!t->album) return 1;
        h = fold_hash(x->s + t->album, h) * 31u;
        /* without an album artist, one folder is one album: compilations stay together */
        h = t->album_artist ? fold_hash(x->s + t->album_artist, h)
                            : t->folder != LIB_NONE ? fold_hash(x->s + x->d[t->folder].path, h) : h;
        break;
    case LIB_ARTISTS:       h = fold_hash(x->s + t->artist, h); break;
    case LIB_ALBUM_ARTISTS: h = fold_hash(aartist_of(x, t), h); break;
    case LIB_GENRES:        h = fold_hash(x->s + t->genre, h); break;
    case LIB_COMPOSERS:     h = fold_hash(x->s + t->composer, h); break;
    case LIB_FORMATS:       return t->codec ? t->codec : 1u;
    case LIB_FOLDERS:       return t->folder != LIB_NONE ? x->d[t->folder].id : 0;
    default:                return 0;
    }
    return h ? h : 1;
}

static uint32_t group_key(const lib_index *x, const lib_trk *t, lib_kind k) { return key_from(x, t, k, 2166136261u ^ x->salt); }

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/* The id of an album or an artist is a hash of the name, and with thousands of them two may share one: they
 * would be one row with the songs of both. Looks for that with a second hash, and starts the first one from
 * another number until there is none. Usually the first try is good. */
void lib_group_salt(lib_index *x)
{
    uint64_t *v = x->n ? malloc(x->n * sizeof *v) : NULL;
    bool bad = true;
    for (int tries = 0; v && bad && tries < 16; tries++) {
        bad = false;
        for (lib_kind k = LIB_ALBUMS; k <= LIB_COMPOSERS && !bad; k++) {
            if (!is_group_kind(k)) continue;
            for (uint32_t i = 0; i < x->n; i++) v[i] = (uint64_t)group_key(x, &x->t[i], k) << 32 | key_from(x, &x->t[i], k, 0x5bd1e995u);
            qsort(v, x->n, sizeof *v, cmp_u64);
            for (uint32_t i = 1; i < x->n && !bad; i++) bad = v[i] >> 32 == v[i - 1] >> 32 && v[i] != v[i - 1];
        }
        if (bad) x->salt = (x->salt + 1) & 0xFFFFFFu;
    }
    free(v);
}

static const char *codec_name(unsigned c)
{
    static const char *const n[CODEC_COUNT] = {"Other","PCM","FLAC","ALAC","APE","WavPack","MP1","MP2","MP3","AAC","Vorbis","Opus","WMA","DSD","DST"};
    return c < CODEC_COUNT ? n[c] : n[0];
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/');
    return s && s[1] ? s + 1 : p;
}

/* ---- lists ---- */
typedef struct lgrp { uint32_t key, rep, dur, count, added, year; } lgrp;   /* rep: track or folder index. year: 0 unknown */

#define LETTERS 27       /* A to Z, then '#' */

struct lib_list {
    lib_kind kind;
    int      n, ng;      /* the first ng rows are groups, the rest songs */
    core_id *id;
    lgrp    *g;
    bool     by_artist;
    int      first[LETTERS];   /* by_artist: the first row of each letter, or -1 */
};

static bool by_artist(lib_sort s) { return s == LIB_BY_ARTIST || s == LIB_BY_ARTIST_YEAR; }
static int letter_no(uint8_t c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c == '#' ? LETTERS - 1 : -1; }

static const char *group_title(const library *l, const lib_list *s, int i)
{
    const lib_index *x = l->ix;
    const lgrp *g = &s->g[i];
    lib_kind k = s->kind;
    if (k == LIB_PLAYLISTS) {
        if (g->key & 0x80000000u) {          /* a card file: its name without the extension */
            static _Thread_local char stems[2][CORE_TEXT];
            static _Thread_local unsigned turn;
            char *stem = stems[turn++ & 1];
            if (g->rep >= x->npl) return "";
            lib_scopy(stem, CORE_TEXT, x->s + x->pl[g->rep].name);
            char *dot = strrchr(stem, '.');
            if (dot && dot != stem) *dot = 0;
            return stem;
        }
        for (uint32_t j = 0; j < l->nown; j++)
            if (l->own[j].id == g->key) return l->own[j].name;
        return "";
    }
    if (k == LIB_FOLDERS) return g->rep < x->nd ? base_name(x->s + x->d[g->rep].path) : "";
    if (k == LIB_FORMATS) return codec_name(g->key);
    const lib_trk *t = lib_ix_by_id(x, g->rep);
    if (!t) return "";
    const char *v = k == LIB_ALBUMS ? x->s + t->album : k == LIB_ARTISTS ? x->s + t->artist :
                    k == LIB_ALBUM_ARTISTS ? aartist_of(x, t) : k == LIB_GENRES ? x->s + t->genre : x->s + t->composer;
    if (*v) return v;
    return k == LIB_ALBUMS ? "Unknown album" : k == LIB_GENRES ? "Unknown genre" :
           k == LIB_COMPOSERS ? "Unknown composer" : "Unknown artist";
}

typedef struct sortctx { const library *l; const lib_list *s; const lib_query *q; } sortctx;
static _Thread_local sortctx sc;

static int cmp_names(const char *p, const char *q)
{
    int a = lib_letter(p) == '#', b = lib_letter(q) == '#';     /* as cmp_title */
    return a != b ? a - b : lib_natcmp(p, q);
}

/* The album artist of a group of albums: what its row shows as the second line. */
static const char *group_artist(const lib_index *x, const lgrp *g)
{
    const lib_trk *t = lib_ix_by_id(x, g->rep);
    return t ? aartist_of(x, t) : "";
}

static int cmp_group(const void *a, const void *b)
{
    int i = *(const int *)a, j = *(const int *)b;
    const lgrp *g = &sc.s->g[i], *h = &sc.s->g[j];
    int d = 0;
    if (by_artist(sc.q->sort)) {
        const char *p = group_artist(sc.l->ix, g), *q = group_artist(sc.l->ix, h);
        d = !*p - !*q;
        if (!d) d = (lib_letter(p) == '#') - (lib_letter(q) == '#');    /* as cmp_names */
        if (!d) d = lib_foldcmp(p, q);      /* spelled in several ways it is still one artist, as in the list of artists */
        if (!d && sc.q->sort == LIB_BY_ARTIST_YEAR) {
            uint32_t old = g->year - 1u, than = h->year - 1u;     /* 0, unknown, becomes the highest */
            d = (old > than) - (old < than);
        }
    } else if (sc.q->sort >= LIB_BY_ADDED && g->added != h->added) {
        d = g->added < h->added ? -1 : 1;
    }
    if (!d) d = cmp_names(group_title(sc.l, sc.s, i), group_title(sc.l, sc.s, j));
    if (!d) d = (g->key > h->key) - (g->key < h->key);
    return sc.q->sort == LIB_BY_NAME_DOWN || sc.q->sort == LIB_BY_ADDED_DOWN ? -d : d;
}

typedef struct sref { uint32_t idx, order; } sref;   /* order: recency or play count, larger first */

static int cmp_added(const lib_trk *a, const lib_trk *b)
{
    if (a->gen != b->gen) return a->gen < b->gen ? -1 : 1;
    return (a->mtime > b->mtime) - (a->mtime < b->mtime);
}

#define CMP(a, b) (((a) > (b)) - ((a) < (b)))

static int cmp_song(const void *pa, const void *pb)
{
    const sref *ra = pa, *rb = pb;
    const lib_index *x = sc.l->ix;
    const lib_query *q = sc.q;
    const lib_trk *a = &x->t[ra->idx], *b = &x->t[rb->idx];
    int d = 0;
    if (q->kind == LIB_RECENT_PLAYED) d = CMP(rb->order, ra->order);
    else if (q->kind == LIB_RECENT_ADDED) d = -cmp_added(a, b);
    else if (q->sort >= LIB_BY_ADDED) d = q->sort == LIB_BY_ADDED ? cmp_added(a, b) : -cmp_added(a, b);
    else if (q->sort == LIB_BY_NAME_DOWN) d = CMP(b->rank, a->rank);
    else if (q->parent && q->parent_kind == LIB_FOLDERS) d = lib_natcmp(x->s + a->name, x->s + b->name);
    else if (q->parent && (q->parent_kind == LIB_ARTISTS || q->parent_kind == LIB_ALBUM_ARTISTS || q->parent_kind == LIB_COMPOSERS))
        d = lib_natcmp(x->s + a->album, x->s + b->album);
    if (!d && q->parent && q->kind != LIB_RECENT_PLAYED && q->parent_kind != LIB_GENRES && q->parent_kind != LIB_FORMATS &&
        q->parent_kind != LIB_FOLDERS && q->sort == LIB_BY_NAME) {
        d = CMP(a->disc_no ? a->disc_no : 1, b->disc_no ? b->disc_no : 1);
        if (!d) d = CMP(a->track_no, b->track_no);
        if (!d) d = lib_natcmp(x->s + a->name, x->s + b->name);
    }
    if (!d && q->parent && q->parent_kind == LIB_FOLDERS) d = CMP(a->start75, b->start75);
    if (!d && q->kind == LIB_RECENT_ADDED) d = CMP(a->folder, b->folder);
    if (!d && q->kind == LIB_RECENT_ADDED) d = CMP(a->track_no, b->track_no);
    return d ? d : CMP(a->rank, b->rank);
}

/* every word of the search has to be found in one of the texts */
typedef struct words { int n; char w[8][64]; } words;

static void split_words(words *w, const char *search)
{
    char f[128];
    char s[65];
    memcpy(s, search, 64);
    s[64] = 0;
    lib_fold_str(f, sizeof f, s);
    w->n = 0;
    for (const char *p = f; *p && w->n < 8;) {
        while (*p == ' ') p++;
        size_t k = strcspn(p, " ");
        if (!k) break;
        size_t c = k < 63 ? k : 63;
        memcpy(w->w[w->n], p, c);
        w->w[w->n++][c] = 0;
        p += k;
    }
}

static bool matches(const words *w, const char *const *texts, int nt)
{
    if (!w->n) return true;
    char f[4][CORE_TEXT * 2];
    for (int i = 0; i < nt; i++) lib_fold_str(f[i], sizeof f[i], texts[i]);
    for (int k = 0; k < w->n; k++) {
        bool hit = false;
        for (int i = 0; i < nt && !hit; i++) hit = strstr(f[i], w->w[k]) != NULL;
        if (!hit) return false;
    }
    return true;
}

static bool list_alloc(lib_list *s, int n, int ng)
{
    s->id = malloc(n ? (size_t)n * sizeof *s->id : 1);
    s->g = ng ? calloc((size_t)ng, sizeof *s->g) : NULL;
    return s->id && (!ng || s->g);
}

/* Puts the ng groups of s in order, dropping those the search does not find. */
static bool order_groups(library *l, lib_list *s, const lib_query *q, const words *w)
{
    int *ord = malloc(s->ng ? (size_t)s->ng * sizeof *ord : 1);
    lgrp *g = malloc(s->ng ? (size_t)s->ng * sizeof *g : 1);
    if (!ord || !g) { free(ord); free(g); return false; }
    int n = 0;
    for (int i = 0; i < s->ng; i++) {
        const char *t = group_title(l, s, i);
        if (matches(w, &t, 1)) ord[n++] = i;
    }
    sc = (sortctx){ l, s, q };
    qsort(ord, (size_t)n, sizeof *ord, cmp_group);
    for (int i = 0; i < n; i++) g[i] = s->g[ord[i]];
    free(s->g);
    s->g = g;
    s->ng = n;
    free(ord);
    return true;
}

static bool build_playlists(library *l, lib_list *s, const lib_query *q, const words *w)
{
    const lib_index *x = l->ix;
    s->ng = (int)(l->nown + x->npl);
    if (!list_alloc(s, s->ng, s->ng ? s->ng : 1)) return false;
    for (int i = 0; i < s->ng; i++) {
        lgrp *g = &s->g[i];
        if (i < (int)l->nown) g->key = l->own[i].id;
        else {
            char path[CORE_PATH];
            g->rep = (uint32_t)(i - (int)l->nown);
            if (!lib_join(path, sizeof path, x->s + x->d[x->pl[g->rep].folder].path, x->s + x->pl[g->rep].name)) path[0] = 0;
            g->key = lib_card_pl_id(path);
        }
        core_id *ids;
        int n = lib_pl_tracks(l, g->key, &ids);
        for (int k = 0; k < n; k++) {
            const lib_trk *t = lib_ix_by_id(x, ids[k]);
            if (t) { g->dur += t->dur_ms; g->count++; }
        }
        free(ids);
    }
    if (!order_groups(l, s, q, w)) return false;
    s->n = s->ng;
    for (int i = 0; i < s->n; i++) s->id[i] = s->g[i].key;
    return true;
}

static bool build_folders(library *l, lib_list *s, const lib_query *q, const words *w)
{
    const lib_index *x = l->ix;
    uint32_t parent = LIB_NONE;
    if (q->parent) {
        for (uint32_t i = 0; i < x->nd; i++)
            if (x->d[i].id == q->parent) parent = i;
        if (parent == LIB_NONE) return list_alloc(s, 0, 0);
    }
    /* songs directly inside, and the subfolders with totals of what is below them */
    uint32_t *top = malloc((x->nd + 1) * sizeof *top);   /* the subfolder of parent each folder is under */
    lgrp *all = calloc(x->nd + 1, sizeof *all);
    sref *song = malloc((x->n + 1) * sizeof *song);
    bool ok = false;
    int ns = 0;
    if (!top || !all || !song) goto done;
    for (uint32_t i = 0; i < x->nd; i++)
        top[i] = x->d[i].parent == parent ? i : x->d[i].parent == LIB_NONE ? LIB_NONE : top[x->d[i].parent];
    for (uint32_t i = 0; i < x->n; i++) {
        const lib_trk *t = &x->t[i];
        if (t->folder == LIB_NONE) continue;
        if (t->folder == parent) {
            const char *txt[1] = { lib_trk_title(x, t) };
            if (matches(w, txt, 1)) song[ns++] = (sref){ i, 0 };
        } else if (top[t->folder] != LIB_NONE) {
            lgrp *g = &all[top[t->folder]];
            g->count++;
            g->dur += t->dur_ms;
            if (t->gen > g->added) g->added = t->gen;
        }
    }
    int ng = 0;
    for (uint32_t i = 0; i < x->nd; i++)
        if (all[i].count) ng++;
    if (!list_alloc(s, ng + ns, ng ? ng : 1)) goto done;
    s->ng = 0;
    for (uint32_t i = 0; i < x->nd; i++)
        if (all[i].count) {
            lgrp *g = &s->g[s->ng++];
            *g = all[i];
            g->key = x->d[i].id;
            g->rep = i;
        }
    if (!order_groups(l, s, q, w)) goto done;
    sc = (sortctx){ l, s, q };
    qsort(song, (size_t)ns, sizeof *song, cmp_song);
    for (int i = 0; i < s->ng; i++) s->id[i] = s->g[i].key;
    for (int i = 0; i < ns; i++) s->id[s->ng + i] = x->t[song[i].idx].id;
    s->n = s->ng + ns;
    ok = true;
done:
    free(top);
    free(all);
    free(song);
    return ok;
}

static bool build_groups(library *l, lib_list *s, const lib_query *q, const words *w)
{
    const lib_index *x = l->ix;
    uint32_t cap = 64;
    while (cap < x->n * 2 + 2) cap *= 2;
    uint32_t *slot = calloc(cap, sizeof *slot);   /* group number + 1 */
    lgrp *g = malloc((x->n + 1) * sizeof *g);
    if (!slot || !g) { free(slot); free(g); return false; }
    int n = 0;
    for (uint32_t i = 0; i < x->n; i++) {
        const lib_trk *t = &x->t[i];
        if (t->flags & TF_RADIO) continue;
        if (q->parent && group_key(x, t, q->parent_kind) != q->parent) continue;
        uint32_t key = group_key(x, t, q->kind), h = (key * 2654435761u) & (cap - 1);
        while (slot[h] && g[slot[h] - 1].key != key) h = (h + 1) & (cap - 1);
        if (!slot[h]) {
            g[n] = (lgrp){ key, t->id, 0, 0, 0, 0 };
            slot[h] = (uint32_t)++n;
        }
        lgrp *e = &g[slot[h] - 1];
        const lib_trk *rep = lib_ix_by_id(x, e->rep);
        if (rep && !rep->art_id && t->art_id) e->rep = t->id;    /* a song with a picture speaks for it */
        e->count++;
        e->dur += t->dur_ms;
        if (t->gen > e->added) e->added = t->gen;
        if (t->year && (!e->year || t->year < e->year)) e->year = t->year;      /* songs of one album may differ */
    }
    free(slot);
    s->g = g;
    s->ng = n;
    s->id = malloc(n ? (size_t)n * sizeof *s->id : 1);
    if (!s->id || !order_groups(l, s, q, w)) return false;
    s->n = s->ng;
    for (int i = 0; i < s->n; i++) s->id[i] = s->g[i].key;
    for (int i = 0; i < LETTERS; i++) s->first[i] = -1;
    for (int i = s->n; s->by_artist && i-- > 0;) s->first[letter_no(lib_letter(group_artist(x, &s->g[i])))] = i;
    return true;
}

static bool build_songs(library *l, lib_list *s, const lib_query *q, const words *w)
{
    const lib_index *x = l->ix;
    if (q->parent && q->parent_kind == LIB_PLAYLISTS) {      /* playlist order */
        core_id *ids;
        int n = lib_pl_tracks(l, q->parent, &ids);
        if (n < 0) return list_alloc(s, 0, 0);
        int m = 0;
        for (int i = 0; i < n; i++) {
            const lib_trk *t = lib_ix_by_id(x, ids[i]);
            if (!t) continue;
            const char *txt[3] = { lib_trk_title(x, t), x->s + t->artist, x->s + t->album };
            if (matches(w, txt, 3)) ids[m++] = ids[i];
        }
        s->id = ids;
        s->n = m;
        return true;
    }
    sref *v = malloc((x->n + 1) * sizeof *v);
    if (!v) return false;
    int n = 0;
    for (uint32_t i = 0; i < x->n; i++) {
        const lib_trk *t = &x->t[i];
        uint32_t order = 0;
        if (((t->flags & TF_RADIO) != 0) != (q->kind == LIB_RADIO)) continue;
        if (q->parent && group_key(x, t, q->parent_kind) != q->parent) continue;
        if (q->kind == LIB_FAVORITES || q->kind == LIB_RECENT_PLAYED) {
            char p[CORE_PATH];
            const lib_user *u = lib_ix_path(x, t, p) ? lib_user_find(l, lib_user_key(p, t->start75)) : NULL;
            if (!u || (q->kind == LIB_FAVORITES ? !u->fav : !u->last_seq)) continue;
            order = u->last_seq;
        }
        if (w->n) {
            const char *txt[4] = { lib_trk_title(x, t), x->s + t->artist, x->s + t->album, x->s + t->name };
            if (!matches(w, txt, 4)) continue;
        }
        v[n++] = (sref){ i, order };
    }
    sc = (sortctx){ l, s, q };
    qsort(v, (size_t)n, sizeof *v, cmp_song);
    if (q->kind == LIB_RECENT_PLAYED && n > RECENT_PLAYED_MAX) n = RECENT_PLAYED_MAX;
    if (q->kind == LIB_RECENT_ADDED && n > RECENT_ADDED_MAX) n = RECENT_ADDED_MAX;
    bool ok = list_alloc(s, n, 0);
    if (ok) {
        for (int i = 0; i < n; i++) s->id[i] = x->t[v[i].idx].id;
        s->n = n;
    }
    free(v);
    return ok;
}

lib_list *lib_query_run(library *l, const lib_query *q)
{
    if (!l || !q || (unsigned)q->kind >= LIB_KIND_COUNT) return NULL;
    lib_list *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->kind = q->kind;
    lib_query plain = *q;
    s->by_artist = by_artist(q->sort) && q->kind == LIB_ALBUMS;
    if (!s->by_artist && (unsigned)q->sort > LIB_BY_ADDED_DOWN) plain.sort = LIB_BY_NAME;
    q = &plain;
    words w;
    split_words(&w, q->search);
    pthread_rwlock_rdlock(&l->lock);
    bool ok;
    if (q->kind == LIB_PLAYLISTS) ok = build_playlists(l, s, q, &w);
    else if (q->kind == LIB_FOLDERS) ok = build_folders(l, s, q, &w);
    else if (is_group_kind(q->kind)) ok = build_groups(l, s, q, &w);
    else ok = build_songs(l, s, q, &w);
    pthread_rwlock_unlock(&l->lock);
    if (!ok) { lib_list_free(s); return NULL; }
    return s;
}

int lib_list_count(const lib_list *s) { return s ? s->n : 0; }

void lib_list_free(lib_list *s)
{
    if (!s) return;
    free(s->id);
    free(s->g);
    free(s);
}

int lib_list_ids(const lib_list *s, int first, int n, core_id *out)
{
    if (!s || !out || first < 0 || n < 0) return CORE_ERR_ARG;
    if (first >= s->n) return 0;
    if (n > s->n - first) n = s->n - first;
    memcpy(out, s->id + first, (size_t)n * sizeof *out);
    return n;
}

static void song_row(const library *l, core_id id, lib_row *r)
{
    const lib_index *x = l->ix;
    memset(r, 0, sizeof *r);
    r->id = id;
    r->kind = LIB_SONGS;
    const lib_trk *t = lib_ix_by_id(x, id);
    if (!t) { r->missing = 1; r->letter = '#'; return; }     /* gone since the list was made */
    r->art = t->art_id;
    r->duration_ms = t->dur_ms;
    r->track_no = t->track_no;
    r->missing = (t->flags & TF_MISSING) != 0;
    lib_scopy(r->title, sizeof r->title, lib_trk_title(x, t));
    lib_scopy(r->subtitle, sizeof r->subtitle, x->s + t->artist);
    r->letter = lib_letter(r->title);
    char p[CORE_PATH];
    const lib_user *u = lib_ix_path(x, t, p) ? lib_user_find(l, lib_user_key(p, t->start75)) : NULL;
    r->favorite = u && u->fav;
}

int lib_list_rows(library *l, const lib_list *s, int first, int n, lib_row *out)
{
    if (!l || !s || !out || first < 0 || n < 0) return CORE_ERR_ARG;
    if (first >= s->n) return 0;
    if (n > s->n - first) n = s->n - first;
    pthread_rwlock_rdlock(&l->lock);
    for (int i = 0; i < n; i++) {
        int k = first + i;
        lib_row *r = &out[i];
        if (k >= s->ng) { song_row(l, s->id[k], r); continue; }
        const lgrp *g = &s->g[k];
        const lib_index *x = l->ix;
        memset(r, 0, sizeof *r);
        r->id = g->key;
        r->kind = s->kind;
        r->duration_ms = g->dur;
        r->count = (uint16_t)(g->count > UINT16_MAX ? UINT16_MAX : g->count);
        lib_scopy(r->title, sizeof r->title, group_title(l, s, k));
        r->letter = lib_letter(r->title);
        if (s->kind != LIB_PLAYLISTS && s->kind != LIB_FOLDERS && s->kind != LIB_FORMATS) {
            const lib_trk *t = lib_ix_by_id(x, g->rep);
            if (t) {
                r->art = t->art_id;
                if (s->kind == LIB_ALBUMS) lib_scopy(r->subtitle, sizeof r->subtitle, aartist_of(x, t));
                if (s->by_artist) r->letter = lib_letter(r->subtitle);
            }
        }
    }
    pthread_rwlock_unlock(&l->lock);
    return n;
}

int lib_list_letter(library *l, const lib_list *s, uint8_t letter)
{
    if (!l || !s) return -1;
    if (s->by_artist) return letter_no(letter) < 0 ? -1 : s->first[letter_no(letter)];   /* as it was made, also after a new scan */
    int found = -1;
    pthread_rwlock_rdlock(&l->lock);
    for (int i = 0; i < s->n && found < 0; i++) {
        const char *t = "";
        if (i < s->ng) t = group_title(l, s, i);
        else {
            const lib_trk *k = lib_ix_by_id(l->ix, s->id[i]);
            if (k) t = lib_trk_title(l->ix, k);
        }
        if (lib_letter(t) == letter) found = i;
    }
    pthread_rwlock_unlock(&l->lock);
    return found;
}

/* ---- most played ---- */
typedef struct pref { uint32_t plays, seq, id; } pref;

static int cmp_plays(const void *a, const void *b)
{
    const pref *x = a, *y = b;
    if (x->plays != y->plays) return x->plays > y->plays ? -1 : 1;
    return x->seq > y->seq ? -1 : x->seq < y->seq;
}

int lib_most_played(library *l, core_id *out, int max)
{
    if (!l || !out || max < 0) return CORE_ERR_ARG;
    pthread_rwlock_rdlock(&l->lock);
    const lib_index *x = l->ix;
    pref *v = malloc((x->n + 1) * sizeof *v);
    int n = 0;
    for (uint32_t i = 0; v && i < x->n; i++) {
        const lib_trk *t = &x->t[i];
        char p[CORE_PATH];
        const lib_user *u = lib_ix_path(x, t, p) ? lib_user_find(l, lib_user_key(p, t->start75)) : NULL;
        if (u && u->plays) v[n++] = (pref){ u->plays, u->last_seq, t->id };
    }
    pthread_rwlock_unlock(&l->lock);
    if (!v) return CORE_ERR_NOMEM;
    qsort(v, (size_t)n, sizeof *v, cmp_plays);
    if (n > max) n = max;
    for (int i = 0; i < n; i++) out[i] = v[i].id;
    free(v);
    return n;
}

/* ---- one track ---- */
int lib_get_track(library *l, core_id id, lib_track *out)
{
    if (!l || !out) return CORE_ERR_ARG;
    memset(out, 0, sizeof *out);
    pthread_rwlock_rdlock(&l->lock);
    const lib_index *x = l->ix;
    const lib_trk *t = lib_ix_by_id(x, id);
    if (!t || !lib_ix_path(x, t, out->path)) {
        pthread_rwlock_unlock(&l->lock);
        return CORE_ERR_NOENT;
    }
    out->id = id;
    out->art = t->art_id;
    out->album_id = group_key(x, t, LIB_ALBUMS);
    out->artist_id = group_key(x, t, LIB_ARTISTS);
    core_tags *g = &out->tags;
    lib_scopy(g->title, CORE_TEXT, lib_trk_title(x, t));
    lib_scopy(g->artist, CORE_TEXT, x->s + t->artist);
    lib_scopy(g->album, CORE_TEXT, x->s + t->album);
    lib_scopy(g->album_artist, CORE_TEXT, x->s + t->album_artist);
    lib_scopy(g->genre, CORE_TEXT, x->s + t->genre);
    lib_scopy(g->composer, CORE_TEXT, x->s + t->composer);
    g->year = t->year; g->track_no = t->track_no; g->disc_no = t->disc_no;
    g->rg = (core_replaygain){ t->rg_t, t->rg_a, t->pk_t, t->pk_a };
    out->codec = (core_codec)t->codec;
    out->fmt = (core_format){ t->rate, t->channels, t->bits, t->bits == 1 ? SAMPLE_DSD8 : SAMPLE_S32 };
    out->bitrate = (uint32_t)t->kbps * 1000u;
    out->duration_ms = t->dur_ms;
    out->file_size = (uint64_t)t->size_hi << 32 | t->size_lo;
    out->start75 = t->start75;
    out->len75 = t->len75;
    out->has_lyrics = (t->flags & (TF_LYRICS | TF_LRC)) != 0;
    const lib_user *u = lib_user_find(l, lib_user_key(out->path, t->start75));
    out->favorite = u && u->fav;
    pthread_rwlock_unlock(&l->lock);
    return CORE_OK;
}

/* ---- art ---- */
static int art_from_file(const char *path, int px, uint16_t *out)
{
    lib_meta m;
    if (lib_meta_read(path, &m, 0) != CORE_OK || m.art_kind == ART_NONE) { lib_meta_free(&m); return CORE_ERR_NOENT; }
    lib_meta_free(&m);
    lib_file f;
    int err = lib_fopen(&f, path);
    if (err != CORE_OK) return err;
    if (m.art_kind == ART_RAW && lib_image_file(&f, m.art_off, m.art_len, px, out) == CORE_OK) { lib_fclose(&f); return CORE_OK; }
    uint8_t *data = NULL;
    size_t n = 0;
    if (m.art_kind == ART_OGG_B64) {
        size_t len = 0;
        core_codec codec;
        core_format fmt = {0};
        uint32_t serial = 0, preskip = 0;
        int64_t start = lib_id3v2_size(&f, 0);
        uint8_t *c = lib_ogg_comment(&f, start, &len, &codec, &fmt, &serial, &preskip);
        static const char key[] = "metadata_block_picture=";
        const size_t kl = sizeof key - 1;
        /* walk the comments: each is a length and "key=value" */
        size_t pos = 0;
        if (c && len >= 8) {
            uint32_t v = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
            pos = v <= len - 8 ? 8 + (size_t)v : len;
        }
        while (c && pos && len - pos >= 4 && !data) {
            uint32_t l = (uint32_t)c[pos] | (uint32_t)c[pos + 1] << 8 | (uint32_t)c[pos + 2] << 16 | (uint32_t)c[pos + 3] << 24;
            pos += 4;
            if (l > len - pos) break;
            bool hit = l > kl;
            for (size_t i = 0; hit && i < kl; i++) {
                uint8_t a = c[pos + i];
                if (a >= 'A' && a <= 'Z') a += 32;
                hit = a == (uint8_t)key[i];
            }
            if (hit) {
                uint8_t *p = c + pos + kl;
                size_t bn = lib_b64(p, p, l - kl);    /* a FLAC picture block */
                if (bn > 32) {
                    size_t ml = (size_t)p[4] << 24 | (size_t)p[5] << 16 | (size_t)p[6] << 8 | p[7];
                    if (ml <= bn - 32) {
                        size_t dl = (size_t)p[8 + ml] << 24 | (size_t)p[9 + ml] << 16 | (size_t)p[10 + ml] << 8 | p[11 + ml];
                        if (dl <= bn - 32 - ml) {
                            size_t at = 32 + ml + dl;
                            size_t pl = (size_t)p[at - 4] << 24 | (size_t)p[at - 3] << 16 | (size_t)p[at - 2] << 8 | p[at - 1];
                            if (pl && pl <= bn - at && pl <= LIB_ART_MAX_BYTES && (data = malloc(pl)) != NULL) {
                                memcpy(data, p + at, pl);
                                n = pl;
                            }
                        }
                    }
                }
            }
            pos += l;
        }
        free(c);
    } else if (m.art_len <= LIB_ART_MAX_BYTES + (m.art_kind == ART_UNSYNC ? LIB_ART_MAX_BYTES : 0)) {
        data = malloc(m.art_len ? m.art_len : 1);
        if (data && lib_pread_all(&f, m.art_off, data, m.art_len)) {
            n = m.art_len;
            if (m.art_kind == ART_UNSYNC) {
                size_t o = 0;
                for (size_t i = 0; i < n; i++) {
                    data[o++] = data[i];
                    if (data[i] == 0xFF && i + 1 < n && data[i + 1] == 0) i++;
                }
                n = o;
            }
        }
    }
    lib_fclose(&f);
    err = data && n && n <= LIB_ART_MAX_BYTES ? lib_image(data, n, px, out) : CORE_ERR_UNSUPP;
    free(data);
    return err;
}

int lib_art(library *l, core_id art, int px, uint16_t *out)
{
    if (!l || !out || px < 1 || px > 480) return CORE_ERR_ARG;
    char path[CORE_PATH], folder[CORE_PATH] = "";
    bool embedded = false;
    pthread_rwlock_rdlock(&l->lock);
    const lib_index *x = l->ix;
    const lib_trk *t = lib_ix_by_id(x, art);
    bool ok = t && lib_ix_path(x, t, path);
    if (ok) {
        embedded = (t->flags & TF_EMBED) != 0;
        if (t->folder != LIB_NONE && x->d[t->folder].art &&
            !lib_join(folder, sizeof folder, x->s + x->d[t->folder].path, x->s + x->d[t->folder].art)) folder[0] = 0;
    }
    pthread_rwlock_unlock(&l->lock);
    if (!ok) return CORE_ERR_NOENT;
    int err = embedded ? art_from_file(path, px, out) : CORE_ERR_NOENT;
    if (err != CORE_OK && folder[0]) {          /* a bad or huge embedded picture: try the folder */
        size_t n = 0;
        lib_file f;
        if (lib_fopen(&f, folder) != CORE_OK) return err;
        err = f.size > 0 && f.size <= LIB_ART_MAX_FILE ? lib_image_file(&f, 0, (size_t)f.size, px, out) : CORE_ERR_UNSUPP;
        lib_fclose(&f);
        if (err != CORE_OK) {
            uint8_t *data = lib_slurp(folder, LIB_ART_MAX_BYTES, &n);
            err = data ? lib_image(data, n, px, out) : CORE_ERR_UNSUPP;
            free(data);
        }
    }
    return err;
}

/* ---- lyrics ---- */
static int cmp_lyric(const void *a, const void *b)
{
    const lib_lyric *x = a, *y = b;
    if (x->ms != y->ms) return x->ms < y->ms ? -1 : 1;
    return (x->text > y->text) - (x->text < y->text);
}

/* [mm:ss.xx]. Returns the character after it, or NULL. */
static const char *stamp(const char *s, int32_t *ms)
{
    if (*s++ != '[') return NULL;
    uint32_t m = 0, sec = 0, frac = 0, scale = 100;
    int d = 0;
    while (*s >= '0' && *s <= '9' && d < 4) { m = m * 10 + (uint32_t)(*s++ - '0'); d++; }
    if (!d || *s++ != ':') return NULL;
    for (d = 0; *s >= '0' && *s <= '9' && d < 2; d++) sec = sec * 10 + (uint32_t)(*s++ - '0');
    if (!d) return NULL;
    if (*s == '.' || *s == ':')
        for (s++; *s >= '0' && *s <= '9'; s++, scale /= 10) frac += (uint32_t)(*s - '0') * scale;
    if (*s++ != ']') return NULL;
    *ms = (int32_t)(m * 60000u + sec * 1000u + frac);
    return s;
}

static int parse_lyrics(const char *s, lib_lyric *lines, int max, char *buf, size_t size)
{
    int n = 0, timed = 0;
    int32_t offset = 0;
    size_t used = 0;
    while (*s && n < max) {
        const char *end = strchr(s, '\n');
        size_t len = end ? (size_t)(end - s) : strlen(s);
        int32_t at[8];
        int k = 0;
        const char *p = s, *q;
        while (k < 8 && (q = stamp(p, &at[k])) != NULL) { p = q; k++; }
        if (!k && !strncmp(p, "[offset:", 8)) {
            const char *o = p + 8;
            int sign = *o == '-' ? -1 : 1;
            if (*o == '-' || *o == '+') o++;
            int32_t v = 0;
            while (*o >= '0' && *o <= '9' && v < 100000) v = v * 10 + (*o++ - '0');
            offset = sign * v;
        }
        /* "[ar:name]" and friends are about the file, not words to sing */
        bool meta = !k && len > 3 && *p == '[' && p[len - 1] == ']' && memchr(p, ':', len);
        if (!meta && (k || len)) {
            size_t tl = len - (size_t)(p - s);
            if (tl + 1 > size - used) break;
            memcpy(buf + used, p, tl);
            buf[used + tl] = 0;
            for (int i = 0; i < (k ? k : 1) && n < max; i++) {
                lines[n].ms = k ? at[i] : -1;
                lines[n].text = (uint32_t)used;
                timed += k != 0;
                n++;
            }
            used += tl + 1;
        }
        s += len + (end != NULL);
    }
    if (timed) {
        /* a timed text: drop the stray untimed lines, apply the offset, sort */
        int m = 0;
        for (int i = 0; i < n; i++)
            if (lines[i].ms >= 0) {
                int32_t v = lines[i].ms - offset;
                lines[m] = lines[i];
                lines[m++].ms = v < 0 ? 0 : v;
            }
        n = m;
        qsort(lines, (size_t)n, sizeof *lines, cmp_lyric);
    }
    return n;
}

int lib_lyrics(library *l, core_id track, lib_lyric *lines, int max, char *buf, size_t buf_size)
{
    if (!l || !lines || !buf || max <= 0 || !buf_size) return CORE_ERR_ARG;
    char path[CORE_PATH], lrc[CORE_PATH + 8];
    pthread_rwlock_rdlock(&l->lock);
    const lib_trk *t = lib_ix_by_id(l->ix, track);
    bool ok = t && lib_ix_path(l->ix, t, path);
    pthread_rwlock_unlock(&l->lock);
    if (!ok) return CORE_ERR_NOENT;
    snprintf(lrc, sizeof lrc, "%s", path);
    char *dot = (char *)lib_ext(lrc);
    if (*dot) memcpy(dot, "lrc", 4);   /* lrc has room for a longer extension than "wv" */
    else dot = NULL;
    char *text = NULL;
    if (dot && (size_t)(dot - lrc) + 4 < sizeof lrc) text = lib_load_text(lrc, 256u << 10);
    lib_meta m = {0};
    if (!text && lib_meta_read(path, &m, LIB_WANT_TEXT) == CORE_OK) {
        text = m.lyrics;
        m.lyrics = NULL;
    }
    lib_meta_free(&m);
    int n = text ? parse_lyrics(text, lines, max, buf, buf_size) : 0;
    free(text);
    return n;
}
