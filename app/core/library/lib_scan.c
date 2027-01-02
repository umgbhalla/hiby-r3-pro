/* lib_scan.c - walks the cards, reads what is new or changed, and swaps the index in.
 * No inotify: a file is known to be unchanged by its size and time. Owner: core/library. */
#include "lib_index.h"

#include "decoder.h"
#include "dsd.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SCAN_DEPTH   10

typedef struct fent {
    char    *name;
    int64_t  size;
    uint32_t mtime;
    uint8_t  kind, covered;
} fent;
enum { K_DIR = 1, K_AUDIO, K_CUE, K_M3U, K_LRC };

typedef struct scan {
    library        *l;
    lib_index      *x;
    const lib_index *old;     /* does not change during a scan: lib_add_file is refused */
    uint8_t        *seen;     /* of each old track: SEEN and so on */
    int             force;
    lib_buf         bad;      /* directories that could not be read, NUL separated */
    lib_scan_status st;
    uint64_t        last_ms;
} scan;

enum { SEEN = 1, TAKEN = 2, KEEP = 4 };   /* visited; its id belongs to a new one; could not be read, so keep what we knew */

static bool cancelled(const scan *s) { return atomic_load(&s->l->cancel) != 0; }

static void report(scan *s, bool final)
{
    if (!s->l->hooks.scan) return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t ms = (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
    if (!final && ms - s->last_ms < 250) return;
    s->last_ms = ms;
    s->st.running = !final;
    s->l->hooks.scan(s->l->hooks.ctx, &s->st);
}

static int audio_kind(const char *name)
{
    static const char *const audio[] = {"mp3","flac","wav","m4a","ogg","opus","aac","ape","wma","dsf","dff","iso",
                                        "mp2","mp1","aif","aiff","wave","oga","wv","m4b"};
    const char *e = lib_ext(name);
    for (size_t i = 0; i < sizeof audio / sizeof *audio; i++)
        if (lib_ieq(e, audio[i])) return K_AUDIO;
    if (lib_ieq(e, "cue")) return K_CUE;
    if (lib_ieq(e, "lrc")) return K_LRC;
    if (lib_ieq(e, "m3u") || lib_ieq(e, "m3u8")) return K_M3U;
    return 0;
}

/* cover, folder, front; jpg before png before bmp. Lower is better, -1 is not art. */
static int art_rank(const char *name)
{
    static const char *const stem[] = {"cover", "folder", "front"};
    static const char *const ext[] = {"jpg", "jpeg", "png", "bmp"};
    const char *e = lib_ext(name);
    if (!*e) return -1;
    size_t n = (size_t)(e - name) - 1;
    for (int i = 0; i < 3; i++) {
        if (strlen(stem[i]) != n) continue;
        char t[8];
        memcpy(t, name, n);
        t[n] = 0;
        if (!lib_ieq(t, stem[i])) continue;
        for (int k = 0; k < 4; k++)
            if (lib_ieq(e, ext[k])) return i * 4 + k;
    }
    return -1;
}

static int cmp_fent(const void *a, const void *b)
{
    return lib_natcmp(((const fent *)a)->name, ((const fent *)b)->name);
}

static uint32_t stamp_of(int64_t size, uint32_t mtime, int64_t cue_size, uint32_t cue_mtime)
{
    uint64_t v[4] = {(uint64_t)size, mtime, (uint64_t)cue_size, cue_mtime};
    return (uint32_t)lib_hash64(v, sizeof v, LIB_HASH_INIT);
}

/* ---- the file being indexed ---- */
typedef struct file_ctx {
    const char *path, *name;
    uint32_t folder, stamp, mtime;
    int64_t size;
    uint32_t old_at, old_n;   /* entries of this path in the old index */
} file_ctx;

/* What we knew of this track. Each only once: two tracks of a CUE sheet may begin at the same place. */
static const lib_trk *old_trk(scan *s, const file_ctx *f, int32_t start75)
{
    for (uint32_t i = 0; i < f->old_n; i++) {
        uint32_t k = s->old->by_path[f->old_at + i].idx;
        if (s->old->t[k].start75 != start75 || (s->seen[k] & TAKEN)) continue;
        s->seen[k] |= TAKEN;
        return &s->old->t[k];
    }
    return NULL;
}

static lib_trk *add_trk(scan *s, const file_ctx *f, int32_t start75)
{
    if (s->x->n >= LIB_MAX_TRACKS) { s->x->full = true; return NULL; }
    lib_trk *t = lib_ix_add(s->x);
    if (!t) return NULL;
    t->folder = f->folder;
    t->name = lib_ix_str(s->x, f->name);
    if (!t->name) { s->x->n--; return NULL; }
    t->size_lo = (uint32_t)f->size;
    t->size_hi = (uint8_t)((uint64_t)f->size >> 32);
    t->stamp = f->stamp;
    t->mtime = f->mtime;
    t->start75 = start75;
    const lib_trk *o = old_trk(s, f, start75);
    t->id = o ? o->id : s->l->next_id++;      /* nobody else takes ids while a scan runs */
    t->gen = o ? o->gen : s->x->gen;          /* it was added back then */
    s->st.tracks++;
    return t;
}

static void fill(lib_index *x, lib_trk *t, const lib_meta *m)
{
    const core_tags *g = &m->tags;
    t->title = lib_ix_str(x, g->title);
    t->artist = lib_ix_str(x, g->artist);
    t->album = lib_ix_str(x, g->album);
    t->album_artist = lib_ix_str(x, g->album_artist);
    t->genre = lib_ix_str(x, g->genre);
    t->composer = lib_ix_str(x, g->composer);
    t->year = g->year; t->track_no = g->track_no; t->disc_no = g->disc_no;
    t->rg_t = g->rg.track_cdb; t->rg_a = g->rg.album_cdb;
    t->pk_t = g->rg.track_peak; t->pk_a = g->rg.album_peak;
    t->dur_ms = m->duration_ms;
    t->rate = m->fmt.rate;
    t->channels = m->fmt.channels;
    t->bits = m->fmt.bits;
    t->codec = (uint8_t)m->codec;
    t->kbps = (uint16_t)(m->bitrate / 1000 > UINT16_MAX ? UINT16_MAX : m->bitrate / 1000);
    if (m->art_kind != ART_NONE) t->flags |= TF_EMBED;
    if (m->has_lyrics) t->flags |= TF_LYRICS;
}

static void add_cue_tracks(scan *s, const file_ctx *f, const lib_cue *q, int file, const lib_meta *m)
{
    for (int i = 0; i < q->n_tracks; i++) {
        const lib_cue_track *c = &q->tracks[i];
        if (file >= 0 && c->file != file) continue;
        uint32_t end_ms = m->duration_ms;
        uint64_t start_ms = (uint64_t)c->start75 * 1000 / 75;
        if (end_ms && start_ms >= end_ms) continue;      /* the sheet does not fit the file */
        lib_trk *t = add_trk(s, f, c->start75);
        if (!t) return;
        fill(s->x, t, m);
        t->len75 = c->len75;
        t->flags |= TF_CUE;
        t->flags &= (uint8_t)~TF_LYRICS;
        char buf[CORE_TEXT];
        if (c->title[0]) t->title = lib_ix_str(s->x, c->title);
        else { snprintf(buf, sizeof buf, "Track %02u", (unsigned)c->number); t->title = lib_ix_str(s->x, buf); }
        if (c->performer[0]) t->artist = lib_ix_str(s->x, c->performer);
        else if (q->performer[0]) t->artist = lib_ix_str(s->x, q->performer);
        if (q->title[0]) t->album = lib_ix_str(s->x, q->title);
        if (q->performer[0]) t->album_artist = lib_ix_str(s->x, q->performer);
        if (q->genre[0]) t->genre = lib_ix_str(s->x, q->genre);
        if (q->year) t->year = q->year;
        if (q->disc) t->disc_no = q->disc;
        t->track_no = c->number;
        if (c->len75 >= 0) t->dur_ms = (uint32_t)((uint64_t)c->len75 * 1000 / 75);
        else t->dur_ms = end_ms > start_ms ? end_ms - (uint32_t)start_ms : 0;
    }
}

/* dsd_iso_tracks wants a byte source */
typedef struct io_ctx { lib_file f; int64_t pos; } io_ctx;
static int64_t io_read(void *ctx, void *dst, size_t n)
{
    io_ctx *c = ctx;
    size_t got = lib_pread(&c->f, c->pos, dst, n);
    c->pos += (int64_t)got;
    return (int64_t)got;
}
static int io_seek(void *ctx, int64_t pos)
{
    io_ctx *c = ctx;
    if (pos < 0) return CORE_ERR_ARG;
    c->pos = pos;
    return CORE_OK;
}

/* The file is there but could not be read: a bad contact or no memory, not the end of the song. */
static bool unread(scan *s, const file_ctx *f, int err)
{
    s->st.failed++;
    if (err == CORE_ERR_NOMEM) s->x->nomem = true;
    if (err == CORE_ERR_UNSUPP) return false;            /* it was read, and it is no music (any more) */
    for (uint32_t i = 0; i < f->old_n; i++) s->seen[s->old->by_path[f->old_at + i].idx] |= KEEP;
    return f->old_n > 0;
}

static void add_sacd(scan *s, const file_ctx *f)
{
    io_ctx c = { .pos = 0 };
    int err = lib_fopen(&c.f, f->path);
    if (err != CORE_OK) { (void)unread(s, f, err); return; }
    dec_io io = { &c, io_read, io_seek, c.f.size };
    dsd_iso_track *tr = calloc(LIB_CUE_TRACKS, sizeof *tr);
    char album[CORE_TEXT] = "";
    int n = tr ? dsd_iso_tracks(&io, tr, LIB_CUE_TRACKS, album) : CORE_ERR_NOMEM;
    if (n <= 0) (void)unread(s, f, n);
    for (int i = 0; i < n && i < LIB_CUE_TRACKS; i++) {
        lib_trk *t = add_trk(s, f, tr[i].start75);
        if (!t) break;
        tr[i].title[CORE_TEXT - 1] = tr[i].artist[CORE_TEXT - 1] = album[CORE_TEXT - 1] = 0;
        t->len75 = tr[i].len75;
        t->flags |= TF_CUE;
        t->codec = CODEC_DSD;
        t->rate = 2822400; t->channels = 2; t->bits = 1;
        t->title = lib_ix_str(s->x, tr[i].title);
        t->artist = lib_ix_str(s->x, tr[i].artist);
        t->album = lib_ix_str(s->x, album);
        t->track_no = (uint16_t)(i + 1);
        t->dur_ms = tr[i].len75 > 0 ? (uint32_t)((uint64_t)tr[i].len75 * 1000 / 75) : 0;
    }
    free(tr);
    lib_fclose(&c.f);
}

/* Copies the old entries of an unchanged file. */
static bool reuse(scan *s, const file_ctx *f)
{
    if (!f->old_n) return false;
    for (uint32_t i = 0; i < f->old_n; i++)
        if (s->old->t[s->old->by_path[f->old_at + i].idx].stamp != f->stamp) return false;
    if (s->force) return false;
    for (uint32_t i = 0; i < f->old_n; i++) {
        const lib_trk *o = &s->old->t[s->old->by_path[f->old_at + i].idx];
        if (s->x->n >= LIB_MAX_TRACKS) { s->x->full = true; break; }
        lib_trk *t = lib_ix_add(s->x);
        if (!t) break;
        *t = *o;
        t->folder = f->folder;
        t->flags &= (uint8_t)~TF_MISSING;
        const char *p = s->old->s;
        t->name = lib_ix_str(s->x, p + o->name);
        t->title = lib_ix_str(s->x, p + o->title);
        t->artist = lib_ix_str(s->x, p + o->artist);
        t->album = lib_ix_str(s->x, p + o->album);
        t->album_artist = lib_ix_str(s->x, p + o->album_artist);
        t->genre = lib_ix_str(s->x, p + o->genre);
        t->composer = lib_ix_str(s->x, p + o->composer);
        if (!t->name) { s->x->n--; break; }
        s->st.tracks++;
    }
    return true;
}

static void mark_seen(scan *s, const file_ctx *f)
{
    for (uint32_t i = 0; i < f->old_n; i++) s->seen[s->old->by_path[f->old_at + i].idx] |= SEEN;
}

/* ---- one directory ---- */
typedef struct node { const char *path; uint32_t idx; char art[64]; bool lost; } node;   /* lost: a CUE sheet could not be read */

static uint32_t folder_of(scan *s, node *d)
{
    if (d->idx == LIB_NONE) d->idx = lib_ix_dir(s->x, d->path, lib_ix_str(s->x, d->art));
    return d->idx;
}

/* the name a sheet asks for, or the same stem with another audio extension */
static int find_audio(const fent *e, uint32_t n, const char *want)
{
    const char *base = strrchr(want, '/'), *bs = strrchr(want, '\\');
    if (bs && (!base || bs > base)) base = bs;
    base = base ? base + 1 : want;
    for (uint32_t i = 0; i < n; i++)
        if (e[i].kind == K_AUDIO && lib_ieq(e[i].name, base)) return (int)i;
    const char *dot = strrchr(base, '.');
    size_t stem = dot ? (size_t)(dot - base) : strlen(base);
    for (uint32_t i = 0; i < n; i++) {
        const char *d = strrchr(e[i].name, '.');
        if (e[i].kind != K_AUDIO || !d || (size_t)(d - e[i].name) != stem) continue;
        char a[256], b[256];
        if (stem >= sizeof a) continue;
        memcpy(a, e[i].name, stem); a[stem] = 0;
        memcpy(b, base, stem); b[stem] = 0;
        if (lib_ieq(a, b)) return (int)i;
    }
    return -1;
}

static bool file_begin(scan *s, node *d, const fent *e, char *path, file_ctx *f, int64_t cue_size, uint32_t cue_mtime)
{
    if (!lib_join(path, CORE_PATH, d->path, e->name)) { s->st.failed++; return false; }
    memset(f, 0, sizeof *f);
    f->path = path;
    f->name = e->name;
    f->size = e->size;
    f->mtime = e->mtime;
    f->stamp = stamp_of(e->size, e->mtime, cue_size, cue_mtime);
    f->folder = folder_of(s, d);
    if (f->folder == LIB_NONE) return false;
    f->old_at = lib_ix_find_path(s->old, path, &f->old_n);
    mark_seen(s, f);
    return true;
}

static void do_cue(scan *s, node *d, fent *e, uint32_t n, const fent *sheet)
{
    char cpath[CORE_PATH], apath[CORE_PATH];
    if (!lib_join(cpath, sizeof cpath, d->path, sheet->name)) return;
    lib_read_failed = false;
    char *text = lib_load_text(cpath, 256u << 10);
    if (!text && lib_read_failed) { d->lost = true; return; }
    lib_cue *q = malloc(sizeof *q);
    if (!q) s->x->nomem = true;
    if (text && q && lib_cue_parse(text, q) > 0) {
        for (int k = 0; k < q->n_files; k++) {
            int i = find_audio(e, n, q->files[k]);
            if (i < 0 || e[i].covered) continue;
            bool used = false;
            for (int j = 0; j < q->n_tracks; j++) used |= q->tracks[j].file == k;
            file_ctx f;
            if (!used || !file_begin(s, d, &e[i], apath, &f, sheet->size, sheet->mtime)) continue;
            e[i].covered = 1;
            s->st.files++;
            if (reuse(s, &f)) continue;
            uint32_t before = s->x->n;
            lib_meta m;
            int err = lib_meta_read(apath, &m, 0);
            if (m.read_failed && f.old_n) err = CORE_ERR_IO;     /* what we have is better than half of it */
            if (m.read_failed) f.stamp ^= 1;                     /* and a new one is read again by the next scan */
            bool keep = false;
            if (err == CORE_OK) add_cue_tracks(s, &f, q, k, &m);
            else keep = unread(s, &f, err);
            lib_meta_free(&m);
            if (s->x->n == before && !keep) { e[i].covered = 0; s->st.files--; }   /* a sheet that does not fit */
        }
    }
    free(q);
    free(text);
}

static void do_audio(scan *s, node *d, const fent *e)
{
    char path[CORE_PATH];
    file_ctx f;
    if (!file_begin(s, d, e, path, &f, 0, 0)) return;
    s->st.files++;
    if (reuse(s, &f)) return;
    if (d->lost && f.old_n) { (void)unread(s, &f, CORE_ERR_IO); return; }   /* it may be one that the sheet cuts up */
    if (lib_ieq(lib_ext(e->name), "iso")) { add_sacd(s, &f); return; }
    lib_meta m;
    int err = lib_meta_read(path, &m, LIB_WANT_TEXT);
    if (m.read_failed && f.old_n) err = CORE_ERR_IO;             /* what we have is better than half of it */
    if (m.read_failed) f.stamp ^= 1;                             /* and a new one is read again by the next scan */
    if (err != CORE_OK) {
        (void)unread(s, &f, err);
    } else {
        lib_cue *q = m.cuesheet ? malloc(sizeof *q) : NULL;
        if (m.cuesheet && !q) s->x->nomem = true;
        uint32_t before = s->x->n;
        if (q && lib_cue_parse(m.cuesheet, q) > 1 && q->n_files <= 1) add_cue_tracks(s, &f, q, -1, &m);
        if (s->x->n == before) {
            lib_trk *t = add_trk(s, &f, 0);
            if (t) fill(s->x, t, &m);
        }
        free(q);
    }
    lib_meta_free(&m);
}

/* "x.lrc" beside "x.flac". Looked up on every scan: the text may arrive later. */
static void mark_lrc(scan *s, uint32_t from, const fent *e, uint32_t n, bool any, const char *audio)
{
    const char *ext = lib_ext(audio);
    size_t stem = strlen(audio) - strlen(ext);          /* with the dot */
    bool have = false;
    for (uint32_t i = 0; i < n && any && !have && *ext; i++)
        have = e[i].kind == K_LRC && strlen(e[i].name) == stem + 3 && !strncmp(e[i].name, audio, stem);
    for (uint32_t i = from; i < s->x->n; i++) {
        s->x->t[i].flags &= (uint8_t)~TF_LRC;
        if (have) s->x->t[i].flags |= TF_LRC;
    }
}

/* Returns the number of entries seen, or -1 when the directory could not be read. */
static int walk(scan *s, const char *path, int depth)
{
    DIR *dir = opendir(path);
    if (!dir) {
        lib_buf_add(&s->bad, path, strlen(path) + 1);
        return -1;
    }
    fent *e = NULL;
    uint32_t n = 0, cap = 0;
    int total = 0, best_art = 100;
    node d = { path, LIB_NONE, "", false };
    struct dirent *de;
    bool broken = false;
    errno = 0;
    while ((de = readdir(dir)) != NULL && !cancelled(s)) {
        const char *name = de->d_name;
        if (name[0] == '.' || lib_ieq(name, "System Volume Information")) continue;
        total++;
        char full[CORE_PATH];
        struct stat st;
        if (!lib_join(full, sizeof full, path, name)) { s->st.failed++; continue; }
        if (lstat(full, &st) != 0) { broken = true; continue; }
        if (S_ISLNK(st.st_mode) && (stat(full, &st) != 0 || S_ISDIR(st.st_mode))) continue;   /* no loops */
        int kind = 0, rank = -1;
        if (S_ISDIR(st.st_mode)) kind = K_DIR;
        else if (S_ISREG(st.st_mode)) {
            kind = audio_kind(name);
            if (!kind && (rank = art_rank(name)) >= 0 && rank < best_art && strlen(name) < sizeof d.art) {
                best_art = rank;
                lib_scopy(d.art, sizeof d.art, name);
            }
        }
        if (!kind) continue;
        if (n == cap) {
            uint32_t c = cap ? cap * 2 : 64;
            if (n >= LIB_DIR_ENTRIES) { s->x->full = broken = true; break; }   /* what is left out is not gone */
            if (c > LIB_DIR_ENTRIES) c = LIB_DIR_ENTRIES;
            fent *q = realloc(e, c * sizeof *e);
            if (!q) { s->x->nomem = true; break; }
            e = q;
            cap = c;
        }
        size_t len = strlen(name) + 1;
        e[n].name = malloc(len);
        if (!e[n].name) { s->x->nomem = true; break; }
        memcpy(e[n].name, name, len);
        e[n].size = (int64_t)st.st_size;
        e[n].mtime = (uint32_t)st.st_mtime;
        e[n].kind = (uint8_t)kind;
        e[n].covered = 0;
        n++;
        errno = 0;
    }
    if (de == NULL && errno) broken = true;
    closedir(dir);
    if (broken) lib_buf_add(&s->bad, path, strlen(path) + 1);
    if (n) qsort(e, n, sizeof *e, cmp_fent);
    lib_scopy(s->st.folder, sizeof s->st.folder, path);

    bool lrc = false;
    for (uint32_t i = 0; i < n; i++) lrc |= e[i].kind == K_LRC;
    for (uint32_t i = 0; i < n && !cancelled(s); i++)
        if (e[i].kind == K_CUE) do_cue(s, &d, e, n, &e[i]);
    for (uint32_t i = 0; i < n && !cancelled(s); i++) {
        if (e[i].kind == K_AUDIO && !e[i].covered) {
            uint32_t from = s->x->n;
            do_audio(s, &d, &e[i]);
            mark_lrc(s, from, e, n, lrc, e[i].name);
        }
        else if (e[i].kind == K_M3U && folder_of(s, &d) != LIB_NONE) (void)lib_ix_add_pl(s->x, d.idx, e[i].name);
        report(s, false);
    }
    /* the parent is listed before its children */
    bool has_sub = false;
    for (uint32_t i = 0; i < n; i++) has_sub |= e[i].kind == K_DIR;
    if (has_sub && depth < SCAN_DEPTH) {
        uint32_t before = s->x->nd, tracks = s->x->n;
        if (d.idx == LIB_NONE) (void)folder_of(s, &d);
        for (uint32_t i = 0; i < n && !cancelled(s); i++) {
            char full[CORE_PATH];
            if (e[i].kind == K_DIR && lib_join(full, sizeof full, path, e[i].name)) (void)walk(s, full, depth + 1);
        }
        /* nothing below and nothing here: take the folder off again */
        if (d.idx != LIB_NONE && d.idx + 1 == s->x->nd && s->x->n == tracks && before < s->x->nd) {
            bool used = false;
            for (uint32_t i = 0; i < s->x->n && !used; i++) used = s->x->t[i].folder == d.idx;
            for (uint32_t i = 0; i < s->x->npl && !used; i++) used = s->x->pl[i].folder == d.idx;
            if (!used) s->x->nd--;
        }
    }
    for (uint32_t i = 0; i < n; i++) free(e[i].name);
    free(e);
    return total;
}

static bool under(const char *path, const char *dir)
{
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') n--;
    return !strncmp(path, dir, n) && (path[n] == '/' || !path[n]);
}

/* Old tracks that were not visited stay unless we know they are gone: their root was not
 * scanned to the end (no card, cancelled, read error). */
static void carry_over(scan *s, const char *const *roots, const bool *complete, int n_roots)
{
    const lib_index *o = s->old;
    uint32_t dir_old = LIB_NONE, dir_new = LIB_NONE;
    for (uint32_t i = 0; i < o->n; i++) {
        const lib_trk *t = &o->t[i];
        if (t->flags & TF_RADIO) continue;
        if (s->seen[i] && !(s->seen[i] & KEEP)) continue;
        char path[CORE_PATH];
        if (!lib_ix_path(o, t, path)) continue;
        bool gone = false;
        for (int r = 0; r < n_roots; r++)
            if (complete[r] && under(path, roots[r])) gone = true;
        for (size_t p = 0; p < s->bad.len; p += strlen((char *)s->bad.p + p) + 1)
            if (under(path, (char *)s->bad.p + p)) gone = false;
        if (cancelled(s) || (s->seen[i] & KEEP)) gone = false;
        if (gone) continue;
        if (t->folder != dir_old) {
            dir_old = t->folder;
            const char *p = o->s + o->d[t->folder].path;
            dir_new = lib_ix_dir(s->x, p, lib_ix_str(s->x, o->s + o->d[t->folder].art));
        }
        if (dir_new == LIB_NONE || s->x->n >= LIB_MAX_TRACKS) { s->x->full = true; return; }
        lib_trk *c = lib_ix_add(s->x);
        if (!c) return;
        *c = *t;
        c->folder = dir_new;
        c->name = lib_ix_str(s->x, o->s + t->name);
        c->title = lib_ix_str(s->x, o->s + t->title);
        c->artist = lib_ix_str(s->x, o->s + t->artist);
        c->album = lib_ix_str(s->x, o->s + t->album);
        c->album_artist = lib_ix_str(s->x, o->s + t->album_artist);
        c->genre = lib_ix_str(s->x, o->s + t->genre);
        c->composer = lib_ix_str(s->x, o->s + t->composer);
        if (access(path, F_OK) == 0) c->flags &= (uint8_t)~TF_MISSING;
        else c->flags |= TF_MISSING;
        if (!c->name) s->x->n--;
    }
}

int lib_scan(library *l, const char *const *roots, int n_roots, int force)
{
    if (!l || n_roots < 0 || n_roots > 16 || (n_roots && !roots)) return CORE_ERR_ARG;
    /* The cancel flag is not cleared here: a cancel that came a moment before must still count. */
    if (atomic_exchange(&l->scanning, 1)) return CORE_ERR_BUSY;
    int err = CORE_ERR_NOMEM;
    bool complete[16] = {false};
    scan *s = calloc(1, sizeof *s);
    if (!s) goto out;
    s->l = l;
    s->force = force;
    s->x = lib_ix_new();
    /* Wait out a lib_add_file in progress; later ones see "scanning". From here to the swap
     * the old index is only read, so the walk and the sorting run without the lock. */
    pthread_rwlock_wrlock(&l->lock);
    s->old = l->ix;
    pthread_rwlock_unlock(&l->lock);
    s->seen = calloc(s->old->n ? s->old->n : 1, 1);
    if (!s->x || !s->seen) goto out;
    s->x->gen = s->old->gen + 1;
    s->x->salt = s->old->salt;

    for (int r = 0; r < n_roots && !cancelled(s); r++) {
        int seen = walk(s, roots[r], 0);
        /* an empty mount point looks like a card that is not there */
        complete[r] = seen > 0 && !cancelled(s);
    }

    carry_over(s, roots, complete, n_roots);
    lib_load_radio(l, s->x);
    /* Without memory the new index has holes. The old one, here and on flash, is worth more. */
    if (!s->x->nomem && !s->bad.fail && lib_ix_finish(s->x, false) == CORE_OK) {
        lib_index *old = l->ix;
        pthread_rwlock_wrlock(&l->lock);
        l->ix = s->x;
        pthread_rwlock_unlock(&l->lock);
        lib_ix_free(old);
        s->x = NULL;
        err = lib_ix_save(l->ix, l->next_id, l->dir);
        if (err == CORE_OK && l->ix->full) err = CORE_ERR_NOSPC;
    }
    if (err == CORE_OK && cancelled(s)) err = CORE_ERR_CANCEL;
    report(s, true);
out:
    if (s) {
        lib_ix_free(s->x);
        free(s->seen);
        free(s->bad.p);
        free(s);
    }
    atomic_store(&l->cancel, 0);      /* used up */
    atomic_store(&l->scanning, 0);
    return err;
}

void lib_scan_arm(library *l)
{
    if (l) atomic_store(&l->cancel, 0);
}

void lib_scan_cancel(library *l)
{
    if (l) atomic_store(&l->cancel, 1);
}

core_id lib_add_file(library *l, const char *path)
{
    if (!l || !path || path[0] != '/' || strlen(path) >= CORE_PATH) return 0;
    uint32_t count = 0;
    pthread_rwlock_rdlock(&l->lock);
    uint32_t at = lib_ix_find_path(l->ix, path, &count);
    core_id id = count ? l->ix->t[l->ix->by_path[at].idx].id : 0;
    pthread_rwlock_unlock(&l->lock);
    if (id) return id;

    struct stat st;
    lib_meta m;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    if (lib_meta_read(path, &m, 0) != CORE_OK) { lib_meta_free(&m); return 0; }
    char dir[CORE_PATH];
    lib_scopy(dir, sizeof dir, path);
    char *sl = strrchr(dir, '/');
    const char *name = path + (sl - dir) + 1;
    *(sl == dir ? sl + 1 : sl) = 0;

    pthread_rwlock_wrlock(&l->lock);
    if (atomic_load(&l->scanning)) {            /* the scan will find it, or ask again later */
        pthread_rwlock_unlock(&l->lock);
        lib_meta_free(&m);
        return 0;
    }
    lib_index *x = l->ix;
    uint32_t folder = lib_ix_dir(x, dir, 0);
    lib_trk *t = folder != LIB_NONE && x->n < LIB_MAX_TRACKS ? lib_ix_add(x) : NULL;
    if (t) {
        t->folder = folder;
        t->name = lib_ix_str(x, name);
        fill(x, t, &m);
        t->size_lo = (uint32_t)st.st_size;
        t->size_hi = (uint8_t)((uint64_t)st.st_size >> 32);
        t->mtime = (uint32_t)st.st_mtime;
        t->stamp = stamp_of((int64_t)st.st_size, t->mtime, 0, 0);
        t->gen = x->gen;
        t->id = l->next_id++;
        id = t->id;
        if (!t->name || lib_ix_finish(x, false) != CORE_OK) {
            x->n--;                            /* the lookups are still the ones from before */
            id = 0;
        }
    }
    pthread_rwlock_unlock(&l->lock);
    lib_meta_free(&m);
    return id;
}
