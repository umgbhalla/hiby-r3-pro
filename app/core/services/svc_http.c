/* svc_http.c - a small HTTP client that looks like a file to the decoders.
 * http:// only: no TLS library here. Everything the server says is checked. */
#include "svc_int.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define OPEN_MS   5000     /* connect, headers and redirects together; the name lookup is extra */
#define STALL_MS  5000     /* a read without a single byte */
#define HOPS      5
#define HEAD_MAX  8192
#define SKIP_MAX  65536    /* a short seek forward reads on instead of asking again */

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

typedef struct http {
    int      fd;
    atomic_int cancel;
    char     host[128], port[6], path[1024];
    uint8_t  buf[4096];
    size_t   at, have;
    int      chunked, ranges, done;
    int64_t  chunk;        /* bytes left in this chunk, -1: a size line is next */
    int64_t  size;         /* whole resource, -1 unknown */
    int64_t  pos, want;    /* where the connection is; where the reader is */
} http;

static int64_t ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int wait_fd(http *h, short what, int64_t until)
{
    for (;;) {
        int64_t left = until - ms();
        struct pollfd p = { .fd = h->fd, .events = what };
        if (atomic_load(&h->cancel)) return CORE_ERR_CANCEL;
        if (left <= 0) return CORE_ERR_TIMEOUT;
        int r = poll(&p, 1, left > 100 ? 100 : (int)left);
        if (r > 0) return CORE_OK;
        if (r < 0 && errno != EINTR) return CORE_ERR_IO;
    }
}

/* Splits an absolute http address. Anything odd in it is refused, never sent on. */
static int parse_url(http *h, const char *u)
{
    if (!strncasecmp(u, "https://", 8)) return CORE_ERR_UNSUPP;
    if (strncasecmp(u, "http://", 7)) return CORE_ERR_ARG;
    u += 7;
    size_t n = strcspn(u, "/?#");
    const char *rest = u + n, *host = u, *port = "80";
    size_t hn = n, pn = 2;
    if (memchr(u, '@', n)) return CORE_ERR_UNSUPP;          /* no user:password addresses */
    if (*u == '[') {
        const char *e = memchr(u, ']', n);
        if (!e) return CORE_ERR_ARG;
        host = u + 1;
        hn = (size_t)(e - host);
        if (e + 1 < u + n) { if (e[1] != ':') return CORE_ERR_ARG; port = e + 2; pn = (size_t)(u + n - port); }
    } else {
        const char *c = memchr(u, ':', n);
        if (c) { hn = (size_t)(c - u); port = c + 1; pn = (size_t)(u + n - port); }
    }
    if (!hn || hn >= sizeof h->host || !pn || pn >= sizeof h->port) return CORE_ERR_ARG;
    for (size_t i = 0; i < hn; i++) {
        char c = host[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '_' || c == ':')) return CORE_ERR_ARG;
    }
    for (size_t i = 0; i < pn; i++) if (port[i] < '0' || port[i] > '9') return CORE_ERR_ARG;
    memcpy(h->host, host, hn); h->host[hn] = 0;
    memcpy(h->port, port, pn); h->port[pn] = 0;
    size_t o = 0;
    if (*rest != '/') h->path[o++] = '/';
    for (const uint8_t *s = (const uint8_t *)rest; *s && *s != '#'; s++) {
        if (o + 4 > sizeof h->path) return CORE_ERR_ARG;
        if (*s < 32 || *s == 127) return CORE_ERR_ARG;
        if (*s == ' ' || *s > 127) o += (size_t)snprintf(h->path + o, 4, "%%%02X", *s);
        else h->path[o++] = (char)*s;
    }
    h->path[o] = 0;
    return CORE_OK;
}

static int dial(http *h, int64_t *until)
{
    struct addrinfo hint = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM }, *list = NULL, *a;
    int rc = CORE_ERR_IO;
    int64_t t = ms();
    int g = getaddrinfo(h->host, h->port, &hint, &list);
    *until += ms() - t;
    if (g) return CORE_ERR_NOENT;
    for (a = list; a && !atomic_load(&h->cancel); a = a->ai_next) {
        int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol), err = 0;
        socklen_t el = sizeof err;
        if (fd < 0) continue;
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        fcntl(fd, F_SETFL, O_NONBLOCK);
#ifdef SO_NOSIGPIPE
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        h->fd = fd;
        rc = connect(fd, a->ai_addr, a->ai_addrlen) == 0 ? CORE_OK : errno == EINPROGRESS ? wait_fd(h, POLLOUT, *until) : CORE_ERR_IO;
        if (!rc && (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) || err)) rc = CORE_ERR_IO;
        if (!rc) break;
        close(fd);
        h->fd = -1;
        if (rc == CORE_ERR_TIMEOUT) break;
    }
    freeaddrinfo(list);
    return rc;
}

static void hang_up(http *h)
{
    if (h->fd >= 0) close(h->fd);
    h->fd = -1;
    h->at = h->have = 0;
}

/* Fills an empty buffer. Bytes there, 0 at the end, < 0. */
static int fill(http *h, int64_t until)
{
    if (h->at < h->have) return (int)(h->have - h->at);
    h->at = h->have = 0;
    for (;;) {
        ssize_t r = recv(h->fd, h->buf, sizeof h->buf, 0);
        if (r >= 0) { h->have = (size_t)r; return (int)r; }
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return CORE_ERR_IO;
        int rc = wait_fd(h, POLLIN, until);
        if (rc) return rc;
    }
}

static int get_line(http *h, char *out, size_t cap, int64_t until)
{
    size_t o = 0;
    for (;;) {
        int r = fill(h, until);
        if (r <= 0) return r ? r : CORE_ERR_IO;
        char c = (char)h->buf[h->at++];
        if (c == '\n') break;
        if (o + 1 < cap) out[o++] = c;
    }
    while (o && out[o - 1] == '\r') o--;
    out[o] = 0;
    return (int)o;
}

static int64_t big_num(const char *s)
{
    int64_t v = 0;
    while (*s == ' ') s++;
    if (*s < '0' || *s > '9') return -1;
    for (; *s >= '0' && *s <= '9'; s++) {
        if (v > (INT64_MAX - 9) / 10) return -1;
        v = v * 10 + (*s - '0');
    }
    return v;
}

static const char *header(const char *line, const char *name)
{
    size_t n = strlen(name);
    if (strncasecmp(line, name, n) || line[n] != ':') return NULL;
    line += n + 1;
    return line + strspn(line, " \t");
}

/* Where a Location header leads. It may be a whole address or only a part of one. */
static int follow(http *h, const char *next)
{
    char full[2600];
    size_t n = strcspn(next, ":/?#"), dir = strcspn(h->path, "?");
    int v6 = strchr(h->host, ':') != NULL;
    const char *l = v6 ? "[" : "", *r = v6 ? "]" : "";
    if (next[n] == ':') return parse_url(h, next);
    if (next[0] == '/' && next[1] == '/') {
        snprintf(full, sizeof full, "http:%s", next);
    } else if (next[0] == '/') {
        snprintf(full, sizeof full, "http://%s%s%s:%s%s", l, h->host, r, h->port, next);
    } else {
        if (next[0] != '?') while (dir && h->path[dir - 1] != '/') dir--;      /* beside the page that said it */
        for (;;) {
            if (!strncmp(next, "./", 2)) { next += 2; continue; }
            if (strncmp(next, "../", 3)) break;
            next += 3;
            if (dir > 1) dir--;
            while (dir > 1 && h->path[dir - 1] != '/') dir--;
        }
        snprintf(full, sizeof full, "http://%s%s%s:%s%.*s%s", l, h->host, r, h->port, (int)dir, h->path, next);
    }
    return parse_url(h, full);
}

/* Connects and reads the headers for h->want. Follows redirects. */
static int request(http *h)
{
    char line[1200], next[1200];
    int64_t until = ms() + OPEN_MS;
    for (int hop = 0; hop <= HOPS; hop++) {
        int64_t length = -1, from = -1, total = -1;
        int status, rc, used = 0, n;
        next[0] = 0;
        hang_up(h);
        rc = dial(h, &until);
        if (rc) return rc;
        int v6 = strchr(h->host, ':') != NULL;
        char range[48] = "";
        if (h->want > 0) snprintf(range, sizeof range, "Range: bytes=%lld-\r\n", (long long)h->want);
        n = snprintf(line, sizeof line, "GET %s HTTP/1.1\r\n", h->path);
        char tail[320];
        int m = snprintf(tail, sizeof tail, "Host: %s%s%s%s%s\r\nUser-Agent: MediaPlayer/1.0\r\nAccept: */*\r\nConnection: close\r\n%s\r\n",
                         v6 ? "[" : "", h->host, v6 ? "]" : "", strcmp(h->port, "80") ? ":" : "", strcmp(h->port, "80") ? h->port : "", range);
        if (n < 0 || m < 0 || (size_t)n >= sizeof line || (size_t)m >= sizeof tail) return CORE_ERR_ARG;
        const char *part[2] = { line, tail };
        size_t len[2] = { (size_t)n, (size_t)m };
        for (int i = 0; i < 2; i++)
            for (size_t o = 0; o < len[i];) {
                ssize_t w = send(h->fd, part[i] + o, len[i] - o, MSG_NOSIGNAL);
                if (w > 0) { o += (size_t)w; continue; }
                if (errno != EAGAIN && errno != EINTR) return CORE_ERR_IO;
                if ((rc = wait_fd(h, POLLOUT, until))) return rc;
            }

        n = get_line(h, line, sizeof line, until);
        if (n < 0) return n;
        if (strncmp(line, "HTTP/1.", 7) && strncmp(line, "ICY ", 4)) return CORE_ERR_CORRUPT;
        const char *sp = strchr(line, ' ');
        status = sp ? (int)big_num(sp) : 0;
        h->chunked = 0;
        h->chunk = -1;
        h->done = 0;
        int ranges = 0;
        for (;;) {
            const char *v;
            n = get_line(h, line, sizeof line, until);
            if (n < 0) return n;
            if (!n) break;
            used += n;
            if (used > HEAD_MAX) return CORE_ERR_CORRUPT;
            if ((v = header(line, "Content-Length"))) length = big_num(v);
            else if ((v = header(line, "Accept-Ranges"))) ranges = !strncasecmp(v, "bytes", 5);
            else if ((v = header(line, "Transfer-Encoding"))) h->chunked = !strncasecmp(v, "chunked", 7);
            else if ((v = header(line, "Location"))) svc_copy(next, sizeof next, v);
            else if ((v = header(line, "Content-Range")) && !strncasecmp(v, "bytes ", 6)) {
                const char *s = strchr(v, '/');
                from = big_num(v + 6);
                if (s) total = big_num(s + 1);
            }
        }
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            if (!next[0]) return CORE_ERR_CORRUPT;
            if ((rc = follow(h, next))) return rc;
            continue;
        }
        if (status == 404 || status == 410) return CORE_ERR_NOENT;
        if (status == 206) {
            if (from != h->want) return CORE_ERR_IO;
            ranges = 1;
            if (total < 0 && length >= 0 && length <= INT64_MAX - from) total = from + length;
        } else if (status == 200) {
            if (h->want) return CORE_ERR_UNSUPP;
            total = length;
        } else {
            return CORE_ERR_IO;
        }
        if (h->chunked) { total = -1; ranges = 0; }
        h->size = total;
        h->ranges = ranges && total > 0;
        h->pos = h->want;
        return CORE_OK;
    }
    return CORE_ERR_IO;
}

/* One step of the body. */
static int64_t body(http *h, void *dst, size_t n)
{
    int64_t until = ms() + STALL_MS;
    char line[64];
    int r;
    if (h->done) return 0;
    if (h->chunked && h->chunk <= 0) {
        if (!h->chunk && (r = get_line(h, line, sizeof line, until)) != 0) return r < 0 ? r : CORE_ERR_CORRUPT;
        if ((r = get_line(h, line, sizeof line, until)) < 0) return r;
        char *e;
        errno = 0;
        unsigned long long v = strtoull(line, &e, 16);
        if (e == line || line[0] == '-' || line[0] == '+' || errno || v > INT64_MAX) return CORE_ERR_CORRUPT;
        h->chunk = (int64_t)v;
        if (!v) { h->done = 1; return 0; }
    }
    r = fill(h, until);
    if (r <= 0) return r < 0 ? r : h->size >= 0 && h->pos < h->size ? CORE_ERR_IO : 0;
    size_t k = (size_t)r < n ? (size_t)r : n;
    if (h->chunked && (int64_t)k > h->chunk) k = (size_t)h->chunk;
    if (h->size >= 0 && (int64_t)k > h->size - h->pos) k = (size_t)(h->size - h->pos);
    if (dst) memcpy(dst, h->buf + h->at, k);
    h->at += k;
    h->pos += (int64_t)k;
    if (h->chunked) h->chunk -= (int64_t)k;
    return (int64_t)k;
}

static int64_t http_read(void *ctx, void *dst, size_t n)
{
    http *h = ctx;
    if (!n) return 0;
    for (int again = 0;; again++) {
        int64_t r = CORE_ERR_IO;
        if (h->size >= 0 && h->want >= h->size) return 0;
        if (atomic_load(&h->cancel)) return CORE_ERR_CANCEL;
        if (h->fd >= 0) {
            if (h->want != h->pos) {
                int64_t gap = h->want - h->pos;
                if (gap > 0 && gap <= SKIP_MAX) {
                    for (r = 1; r > 0 && h->pos < h->want;) {
                        int64_t left = h->want - h->pos;
                        r = body(h, NULL, (size_t)left);
                    }
                    if (h->pos != h->want) hang_up(h);
                } else {
                    hang_up(h);
                    again--;                       /* a seek is not a failure */
                }
            }
            if (h->fd >= 0) {
                r = body(h, dst, n);
                if (r >= 0) { h->want += r; return r; }
                hang_up(h);
            }
        }
        /* The line dropped, or a seek: ask again from here when the server can. */
        if (!h->ranges || again >= 2 || r == CORE_ERR_CANCEL) return r;
        int rc = request(h);
        if (rc) { hang_up(h); if (again >= 1 || rc == CORE_ERR_CANCEL || rc == CORE_ERR_UNSUPP) return rc; }
    }
}

static int http_seek(void *ctx, int64_t pos)
{
    http *h = ctx;
    if (pos < 0) return CORE_ERR_ARG;
    h->want = pos;                                 /* the work is done by the next read */
    return CORE_OK;
}

int svc_http_open(const char *url, dec_io *out)
{
    if (!out) return CORE_ERR_ARG;
    memset(out, 0, sizeof *out);
    if (!url || strlen(url) > 1023) return CORE_ERR_ARG;
    http *h = calloc(1, sizeof *h);
    if (!h) return CORE_ERR_NOMEM;
    h->fd = -1;
    h->size = -1;
    int rc = parse_url(h, url);
    if (!rc) rc = request(h);
    if (rc) { hang_up(h); free(h); return rc; }
    out->ctx = h;
    out->read = http_read;
    out->seek = h->ranges ? http_seek : NULL;
    out->size = h->size;
    return CORE_OK;
}

void svc_http_cancel(dec_io *io)
{
    if (io && io->ctx && io->read == http_read) atomic_store(&((http *)io->ctx)->cancel, 1);
}

void svc_http_close(dec_io *io)
{
    if (!io || io->read != http_read) return;
    http *h = io->ctx;
    if (h) { hang_up(h); free(h); }
    memset(io, 0, sizeof *io);
}
