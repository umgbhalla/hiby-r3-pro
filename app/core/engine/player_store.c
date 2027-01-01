/* player_store.c - remembers the queue and the place in it.
 *   <dir>/queue.txt   the track ids, unshuffled. Written only when the queue changed
 *   <dir>/resume.txt  index, place and path of the current track. Written on pause, stop, track change
 * Two files, because a queue of 30000 tracks should not be written to flash with every song.
 * Ids belong to the library index. The path tells whether the index is still the same one. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "player_int.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define QUEUE_BYTES (ENG_QUEUE_MAX * 11 + 64)

static uint32_t sum(const char *p, size_t n)
{
    uint32_t h = 2166136261u;
    while (n--) { h ^= (uint8_t)*p++; h *= 16777619u; }
    return h ? h : 1;
}

static int put_file(const char *name, const char *data, size_t n)
{
    char tmp[256], path[256];
    size_t at = 0;
    int fd, err = CORE_OK;
    snprintf(path, sizeof path, "%s/%s", pl_G.dir, name);
    snprintf(tmp, sizeof tmp, "%s/%s.new", pl_G.dir, name);
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return CORE_ERR_IO;
    while (at < n) {
        ssize_t r = write(fd, data + at, n - at);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { err = errno == ENOSPC ? CORE_ERR_NOSPC : CORE_ERR_IO; break; }
        at += (size_t)r;
    }
    if (!err && fsync(fd)) err = CORE_ERR_IO;
    if (close(fd) && !err) err = CORE_ERR_IO;
    if (!err && rename(tmp, path)) err = CORE_ERR_IO;
    if (err) { unlink(tmp); return err; }
    fd = open(pl_G.dir, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { fsync(fd); close(fd); }
    return CORE_OK;
}

/* The whole file, NUL-terminated. NULL when it is missing or longer than max. */
static char *get_file(const char *name, size_t max, size_t *n)
{
    char path[256], *b;
    size_t at = 0;
    int fd;
    snprintf(path, sizeof path, "%s/%s", pl_G.dir, name);
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    b = malloc(max + 2);
    while (b && at <= max) {
        ssize_t r = read(fd, b + at, max + 1 - at);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        at += (size_t)r;
    }
    close(fd);
    if (b && at > max) { free(b); return NULL; }
    if (b) { b[at] = 0; *n = at; }
    return b;
}

static size_t put_num(char *d, uint32_t v)
{
    char t[10];
    size_t n = 0, i;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (i = 0; i < n; i++) d[i] = t[n - 1 - i];
    return n;
}

/* One unsigned number, then the separator. NULL when the text is anything else. */
static const char *get_num(const char *p, char sep, uint32_t *v)
{
    uint64_t x = 0;
    int n = 0;
    while (*p >= '0' && *p <= '9' && n < 11) { x = x * 10 + (uint64_t)(*p++ - '0'); n++; }
    if (!n || n > 10 || x > UINT32_MAX || *p != sep) return NULL;
    *v = (uint32_t)x;
    return p + 1;
}

int pl_store_save(void)
{
    eng_status st;
    core_id *ids;
    lib_track *t;
    char *b, r[CORE_PATH + 128];
    size_t at = 0;
    int n, cur = -1, i, err = CORE_OK, len;
    uint32_t s;
    eng_get_status(pl_G.eng, &st);
    if (st.live) return CORE_OK;      /* the queue's own place was saved before that began */
    ids = malloc(ENG_QUEUE_MAX * sizeof *ids);
    b = malloc(QUEUE_BYTES);
    t = calloc(1, sizeof *t);
    if (!ids || !b || !t) { free(ids); free(b); free(t); return CORE_ERR_NOMEM; }
    n = eng_get_unshuffled(pl_G.eng, ids, ENG_QUEUE_MAX, &cur);
    for (i = 0; i < n; i++) { at += put_num(b + at, ids[i]); b[at++] = '\n'; }
    s = sum(b, at);
    if (s != pl_G.saved_queue) {
        char head[40];
        int h = snprintf(head, sizeof head, "queue1 %d %lu\n", n, (unsigned long)s);
        memmove(b + h, b, at);
        memcpy(b, head, (size_t)h);
        err = put_file("queue.txt", b, at + (size_t)h);
        if (!err) pl_G.saved_queue = s;
    }
    if (!err) {
        if (cur < 0 || lib_get_track(pl_G.lib, ids[cur], t) < 0) t->path[0] = 0;
        len = snprintf(r, sizeof r, "%lu %d %lld %.*s\n", (unsigned long)s, cur < 0 ? 0 : cur, (long long)(st.position_ms < 0 ? 0 : st.position_ms), CORE_PATH, t->path);
        if (len > 0 && (size_t)len < sizeof r) {
            char full[sizeof r + 32];
            int h = snprintf(full, sizeof full, "resume1 %lu %s", (unsigned long)sum(r, (size_t)len), r);
            err = put_file("resume.txt", full, (size_t)h);
        }
    }
    free(ids); free(b); free(t);
    return err;
}

void pl_store_load(void)
{
    size_t n, rn;
    char *b = NULL, *r = NULL, *nl;
    const char *p;
    core_id *ids = NULL;
    lib_track *t = NULL;
    uint32_t count, want, s, idx, pos, i;
    int mode = cfg_get(CFG_RESUME);
    if (!mode) return;
    r = get_file("resume.txt", CORE_PATH + 200, &rn);
    if (!r || strncmp(r, "resume1 ", 8) || !(p = get_num(r + 8, ' ', &s)) || s != sum(p, rn - (size_t)(p - r))) goto out;
    if (!(p = get_num(p, ' ', &want)) || !(p = get_num(p, ' ', &idx)) || !(p = get_num(p, ' ', &pos))) goto out;
    nl = strchr(p, '\n');
    if (!nl) goto out;
    *nl = 0;
    t = calloc(1, sizeof *t);
    ids = malloc(ENG_QUEUE_MAX * sizeof *ids);
    if (!t || !ids) goto out;
    b = get_file("queue.txt", QUEUE_BYTES, &n);
    if (b && !strncmp(b, "queue1 ", 7)) {
        const char *q = get_num(b + 7, ' ', &count);
        if (q && count > 0 && count <= ENG_QUEUE_MAX && idx < count && (q = get_num(q, '\n', &s)) && s == want && s == sum(q, n - (size_t)(q - b))) {
            for (i = 0; i < count && q; i++) q = get_num(q, '\n', &ids[i]);
            /* The same id must still be the same file. If not, the index was made anew. */
            if (q && lib_get_track(pl_G.lib, ids[idx], t) >= 0 && !strcmp(t->path, p)) {
                if (eng_set_queue(pl_G.eng, ids, (int)count, (int)idx) >= 0 && mode == 2) eng_seek(pl_G.eng, pos);
                pl_G.saved_queue = s;
                goto out;
            }
        }
    }
    if (*p) {  /* the track alone, then */
        core_id id = lib_add_file(pl_G.lib, p);
        if (id && eng_set_queue(pl_G.eng, &id, 1, 0) >= 0 && mode == 2) eng_seek(pl_G.eng, pos);
    }
out:
    free(r); free(b); free(ids); free(t);
}
