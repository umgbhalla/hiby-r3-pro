/* test_net.c - the real sockets and threads on this computer: HTTP, AirPlay, DLNA, and the
 * services loop with the real svc_os, whose paths all start at a folder in /tmp. */
#include "fake.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static char root[32] = "/tmp/cnXXXXXX";
static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static void nap(int n) { usleep((useconds_t)n * 1000); }

/* ---- a small, badly behaved web server ---------------------------------- */
#define BODY 200000
static uint8_t body[BODY];
static int port, lsn, requests, drop_after = -1;
static char last_req[1500];
static pthread_mutex_t req_mu = PTHREAD_MUTEX_INITIALIZER;

static void say(int fd, const void *p, size_t n)
{
    const char *s = p;
    while (n) { ssize_t w = send(fd, s, n, MSG_NOSIGNAL); if (w <= 0) return; s += w; n -= (size_t)w; }
}
static void says(int fd, const char *s) { say(fd, s, strlen(s)); }

static void *serve_one(void *arg)
{
    int fd = (int)(intptr_t)arg;
    char r[1500], h[300];
    size_t n = 0;
    long from = 0;
    while (n < sizeof r - 1) {
        ssize_t k = recv(fd, r + n, sizeof r - 1 - n, 0);
        if (k <= 0) break;
        n += (size_t)k;
        r[n] = 0;
        if (strstr(r, "\r\n\r\n")) break;
    }
    r[n] = 0;
    pthread_mutex_lock(&req_mu);
    requests++;
    memcpy(last_req, r, sizeof last_req);
    int drop = drop_after;
    drop_after = -1;
    pthread_mutex_unlock(&req_mu);
    const char *rg = strstr(r, "Range: bytes=");
    if (rg) from = atol(rg + 13);
    if (from < 0 || from > BODY) from = BODY;
    if (svc_starts(r, "GET /file")) {
        snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Length: %ld\r\nAccept-Ranges: bytes\r\n", rg ? "206 Partial Content" : "200 OK", BODY - from);
        says(fd, h);
        if (rg) { snprintf(h, sizeof h, "Content-Range: bytes %ld-%d/%d\r\n", from, BODY - 1, BODY); says(fd, h); }
        says(fd, "\r\n");
        say(fd, body + from, drop >= 0 ? (size_t)drop : (size_t)(BODY - from));
    } else if (svc_starts(r, "GET /chunk")) {
        says(fd, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n");
        for (size_t o = 0; o < BODY;) {
            size_t k = 1 + (o * 7919) % 5000;
            if (k > BODY - o) k = BODY - o;
            snprintf(h, sizeof h, "%zx;x=y\r\n", k);
            says(fd, h);
            say(fd, body + o, k);
            says(fd, "\r\n");
            o += k;
        }
        says(fd, "0\r\n\r\n");
    } else if (svc_starts(r, "GET /badchunk")) {
        says(fd, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n-5\r\nabcdefgh");
    } else if (svc_starts(r, "GET /icy")) {
        says(fd, "ICY 200 OK\r\nicy-name: x\r\n\r\nhello");
    } else if (svc_starts(r, "GET /go")) {
        says(fd, "HTTP/1.1 302 Found\r\nLocation: /file?a=1\r\n\r\n");
    } else if (svc_starts(r, "GET /rel/")) {
        static const char *const to[] = { "file?r=0", "../file?r=1", "./../file?r=2", "?a", "../../file?r=4" };
        int k = atoi(r + 9);
        if (svc_starts(r, "GET /rel/3?a")) says(fd, "HTTP/1.1 302 Found\r\nLocation: /file?r=3\r\n\r\n");
        else if (k < 0 || k > 5) says(fd, "HTTP/1.1 404 No\r\n\r\n");
        else if (k == 5) { snprintf(h, sizeof h, "HTTP/1.1 302 Found\r\nLocation: //127.0.0.1:%d/file?r=5\r\n\r\n", port); says(fd, h); }
        else if (k == 0 && strncmp(r, "GET /rel/file", 13)) { snprintf(h, sizeof h, "HTTP/1.1 302 Found\r\nLocation: %s\r\n\r\n", to[0]); says(fd, h); }
        else if (!strncmp(r, "GET /rel/file", 13)) says(fd, "HTTP/1.1 302 Found\r\nLocation: /file?r=0\r\n\r\n");
        else { snprintf(h, sizeof h, "HTTP/1.1 302 Found\r\nLocation: %s\r\n\r\n", to[k]); says(fd, h); }
    } else if (svc_starts(r, "GET /trickle")) {
        says(fd, "HTTP/1.1 200 OK\r\n\r\n");
        for (int i = 0; i < 250 && send(fd, "x", 1, MSG_NOSIGNAL) == 1; i++) nap(100);
    } else if (svc_starts(r, "GET /loop")) {
        says(fd, "HTTP/1.1 302 Found\r\nLocation: /loop\r\n\r\n");
    } else if (svc_starts(r, "GET /tls")) {
        says(fd, "HTTP/1.1 301 Moved\r\nLocation: https://example.com/\r\n\r\n");
    } else if (svc_starts(r, "GET /big")) {
        says(fd, "HTTP/1.1 200 OK\r\n");
        for (int i = 0; i < 1000; i++) says(fd, "X-Filler: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n");
        says(fd, "\r\n");
    } else if (svc_starts(r, "GET /liar")) {
        says(fd, "HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999999\r\n\r\nabc");
    } else if (svc_starts(r, "GET /short")) {
        says(fd, "HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\nabc");
    } else if (svc_starts(r, "GET /hang")) {
        says(fd, "HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\nabc");
        nap(8000);
    } else if (svc_starts(r, "GET /song.RAW") || svc_starts(r, "GET /song.raw")) {
        snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Length: %ld\r\nAccept-Ranges: bytes\r\nContent-Range: bytes %ld-%d/%d\r\n\r\n",
                 rg ? "206 P" : "200 OK", BODY - from, from, BODY - 1, BODY);
        says(fd, h);
        uint8_t *c = malloc(BODY);
        if (c) { memcpy(c, body, BODY); memcpy(c, "RAW1", 4); say(fd, c + from, (size_t)(BODY - from)); free(c); }
    } else {
        says(fd, "HTTP/1.1 404 No\r\n\r\n");
    }
    shutdown(fd, SHUT_WR);
    nap(20);
    close(fd);
    return NULL;
}

static void *web(void *arg)
{
    (void)arg;
    for (;;) {
        int fd = accept(lsn, NULL, NULL);
        pthread_t t;
        if (fd < 0) return NULL;
        pthread_create(&t, NULL, serve_one, (void *)(intptr_t)fd);
        pthread_detach(t);
    }
}

static const char *url(const char *p)
{
    static char u[128];
    snprintf(u, sizeof u, "http://127.0.0.1:%d%s", port, p);
    return u;
}

static void t_http(void)
{
    static uint8_t got[BODY + 10];
    dec_io io;
    CHECK_INT(svc_http_open("https://example.com/", &io), CORE_ERR_UNSUPP);
    static const char *const bad[] = { "", "ftp://x/", "http://", "http:///x", "http://a b/", "http://a:99999999/", "http://a:8x/", "http://a\r\nX: y/", "http://[::1/", "file:///etc/passwd" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(svc_http_open(bad[i], &io) < 0 && !io.ctx);
    CHECK_INT(svc_http_open("http://127.0.0.1/a\nHost: b", &io), CORE_ERR_ARG);
    CHECK_INT(svc_http_open("http://u:p@127.0.0.1/", &io), CORE_ERR_UNSUPP);
    CHECK_INT(svc_http_open(url("/none"), &io), CORE_ERR_NOENT);
    CHECK_INT(svc_http_open("http://127.0.0.1:1/", &io), CORE_ERR_IO);

    CHECK_INT(svc_http_open(url("/file name\xc3\xa9#part"), &io), CORE_OK);
    pthread_mutex_lock(&req_mu);
    CHECK(svc_starts(last_req, "GET /file%20name%C3%A9 HTTP/1.1\r\nHost: 127.0.0.1:"));
    pthread_mutex_unlock(&req_mu);
    CHECK_INT(io.size, BODY);
    CHECK_INT(dec_io_full(&io, got, BODY + 10), BODY);
    CHECK(!memcmp(got, body, BODY));
    CHECK(io.seek != NULL);
    srand(4);
    for (int i = 0; i < 60; i++) {
        int at = rand() % (BODY + 100), n = rand() % 9000;
        io.seek(io.ctx, at);
        int want = at >= BODY ? 0 : n < BODY - at ? n : BODY - at;
        CHECK_INT(dec_io_full(&io, got, (size_t)n), want);
        CHECK(!memcmp(got, body + at, at < BODY ? (size_t)want : 0));
    }
    CHECK_INT(io.seek(io.ctx, -1), CORE_ERR_ARG);
    svc_http_close(&io);
    svc_http_close(&io);

    /* the line drops in the middle: it goes on where it stopped */
    pthread_mutex_lock(&req_mu); drop_after = 70001; pthread_mutex_unlock(&req_mu);
    CHECK_INT(svc_http_open(url("/file"), &io), CORE_OK);
    memset(got, 0, sizeof got);
    CHECK_INT(dec_io_full(&io, got, BODY), BODY);
    CHECK(!memcmp(got, body, BODY));
    svc_http_close(&io);

    CHECK_INT(svc_http_open(url("/chunk"), &io), CORE_OK);
    CHECK(io.size == -1 && !io.seek);
    memset(got, 0, sizeof got);
    CHECK_INT(dec_io_full(&io, got, BODY + 10), BODY);
    CHECK(!memcmp(got, body, BODY));
    svc_http_close(&io);
    CHECK_INT(svc_http_open(url("/badchunk"), &io), CORE_OK);
    CHECK_INT(dec_io_full(&io, got, 10), CORE_ERR_CORRUPT);
    svc_http_close(&io);
    CHECK_INT(svc_http_open(url("/icy"), &io), CORE_OK);
    CHECK_INT(dec_io_full(&io, got, 10), 5);
    svc_http_close(&io);
    CHECK_INT(svc_http_open(url("/go"), &io), CORE_OK);
    CHECK_INT(io.size, BODY);
    svc_http_close(&io);
    for (int i = 0; i < 6; i++) {                        /* an address without the server's name in it */
        char p[16], want[40];
        snprintf(p, sizeof p, "/rel/%d", i);
        CHECK_INT(svc_http_open(url(p), &io), CORE_OK);
        CHECK_INT(io.size, BODY);
        svc_http_close(&io);
        snprintf(want, sizeof want, "GET /file?r=%d ", i);
        pthread_mutex_lock(&req_mu);
        CHECK(svc_starts(last_req, want));
        pthread_mutex_unlock(&req_mu);
    }
    CHECK_INT(svc_http_open(url("/loop"), &io), CORE_ERR_IO);
    CHECK_INT(svc_http_open(url("/tls"), &io), CORE_ERR_UNSUPP);
    CHECK_INT(svc_http_open(url("/big"), &io), CORE_ERR_CORRUPT);
    CHECK_INT(svc_http_open(url("/liar"), &io), CORE_OK);
    CHECK_INT(io.size, -1);
    CHECK_INT(dec_io_full(&io, got, 10), 3);
    svc_http_close(&io);
    CHECK_INT(svc_http_open(url("/short"), &io), CORE_OK);
    CHECK_INT(dec_io_full(&io, got, 50), CORE_ERR_IO);
    svc_http_close(&io);
    int64_t t = ms();
    CHECK_INT(svc_http_open(url("/hang"), &io), CORE_OK);
    CHECK_INT(dec_io_full(&io, got, 50), CORE_ERR_TIMEOUT);
    t = ms() - t;
    CHECK(t > 4500 && t < 6500);
    svc_http_close(&io);
}

/* ---- live sound --------------------------------------------------------- */
static atomic_int open_done, open_rc;
static void *dlna_opener(void *arg)
{
    decoder d;
    memset(&d, 0, sizeof d);
    open_rc = svc_live_open(LIVE_DLNA, &d);
    if (open_rc >= 0) dec_close(&d);
    open_done = 1;
    return arg;
}

/* A server that sends a byte now and then. Stop must end the wait for it, and it does not last for ever. */
static void t_dlna_slow(void)
{
    char r[64], m[200];
    pthread_t t;
    fake_reset();
    fake_start();
    for (int k = 0; k < 2; k++) {
        open_done = 0;
        snprintf(m, sizeof m, "set_uri:%s", url("/trickle.slow"));
        svc_on_dmr(&svc_G, m, r, sizeof r);
        pthread_create(&t, NULL, dlna_opener, NULL);
        nap(500);
        CHECK(!open_done);
        int64_t from = ms();
        if (k == 0) svc_on_dmr(&svc_G, "stop", r, sizeof r);
        for (int i = 0; i < 2000 && !open_done; i++) nap(10);
        from = ms() - from;
        CHECK(open_done && open_rc < 0 && from < (k ? 16500 : 1000));
        pthread_join(t, NULL);
    }
    svc_G.running = 0;
}

static void t_airplay(void)
{
    int s[2];
    decoder d;
    int32_t pcm[2048];
    uint8_t b[4000];
    fake_reset();
    fake_start();
    CHECK_INT(svc_live_open(LIVE_AIRPLAY, &d), CORE_ERR_STATE);
    CHECK_INT(svc_live_open(LIVE_NONE, &d), CORE_ERR_ARG);
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, s)) { CHECK(!"socketpair"); return; }
    svc_on_airplay(&svc_G, s[0]);
    run_for(0);
    CHECK_INT(evs(SVC_EV_LIVE), 0);                      /* a connection is not yet sound */
    for (size_t i = 0; i < sizeof b; i++) b[i] = (uint8_t)i;
    says(s[1], "");
    say(s[1], b, 7);                                     /* a frame and three quarters */
    run_for(0);
    CHECK_INT(ev_last(SVC_EV_LIVE)->value, LIVE_AIRPLAY);
    svc_live_info li;
    svc_on_air_text(&svc_G, "AIRPLAY:ALBUM:3:Alb");
    svc_on_air_text(&svc_G, "AIRPLAY:ARTIST:4:A: b");
    svc_on_air_text(&svc_G, "AIRPLAY:TITLE:5:T\nx\xff" "e");
    CHECK_INT(svc_live_open(LIVE_AIRPLAY, &d), CORE_OK);
    svc_live_get(LIVE_AIRPLAY, &li);
    CHECK_STR(li.title, "T x?e");
    CHECK_STR(li.artist, "A: b");
    CHECK_STR(li.format, "16 bit, 44.1 kHz");
    CHECK(li.position_ms == -1 && li.duration_ms == -1 && !li.paused && !li.can_seek);
    svc_on_air_text(&svc_G, "AIRPLAY:TITLE:");
    svc_on_air_text(&svc_G, "AIRPLAY:TITLE:5");
    run_for(3000);
    svc_on_air_text(&svc_G, "AIRPLAY:TITLE:3:New");      /* the next song names no artist */
    svc_live_get(LIVE_AIRPLAY, &li);
    CHECK_STR(li.title, "New");
    CHECK_STR(li.artist, "");
    CHECK_INT(svc_live_pause(LIVE_AIRPLAY, 1), CORE_ERR_UNSUPP);
    CHECK_INT(d.info.fmt.rate, 44100);
    CHECK_INT(dec_seek(&d, 0), CORE_ERR_UNSUPP);
    CHECK_INT(dec_read(&d, pcm, 1024), 1);
    CHECK_INT(pcm[0], 0x01000000);
    CHECK_INT(pcm[1], 0x03020000);
    say(s[1], b + 7, 5);
    CHECK_INT(dec_read(&d, pcm, 1024), 2);
    CHECK_INT(pcm[0], 0x05040000);
    CHECK_INT(pcm[3], 0x0b0a0000);
    int64_t t = ms();
    int n = dec_read(&d, pcm, 1024);
    t = ms() - t;
    CHECK(n == 1024 && pcm[0] == 0 && t >= 20 && t <= 230);
    for (t = ms(); ms() - t < 800;) dec_read(&d, pcm, 1024);
    svc_live_get(LIVE_AIRPLAY, &li);
    CHECK_INT(li.paused, 1);
    say(s[1], b, 8);
    CHECK_INT(dec_read(&d, pcm, 1024), 2);
    svc_live_get(LIVE_AIRPLAY, &li);
    CHECK_INT(li.paused, 0);
    close(s[1]);
    CHECK_INT(dec_read(&d, pcm, 1024), 0);
    dec_close(&d);
    run_for(0);
    CHECK_INT(ev_last(SVC_EV_LIVE)->value, LIVE_NONE);
    svc_G.running = 0;
}

static void t_dlna(void)
{
    decoder d;
    static int32_t pcm[2 * 1024];
    char r[64], m[200];
    fake_reset();
    fake_start();
    svc_on_dmr(&svc_G, "play@0", r, sizeof r);
    CHECK_INT(evs(SVC_EV_LIVE), 0);                      /* nothing to play */
    snprintf(m, sizeof m, "set_uri:%s", url("/song.RAW?x=1.mp3"));
    svc_on_dmr(&svc_G, m, r, sizeof r);
    CHECK_STR(r, "");
    svc_live_info li;
    svc_on_dmr(&svc_G, "set_meta:title:One: two", r, sizeof r);
    svc_on_dmr(&svc_G, "set_meta:artist:Some", r, sizeof r);
    svc_on_dmr(&svc_G, "set_meta:album:Other", r, sizeof r);
    svc_on_dmr(&svc_G, "play@0", r, sizeof r);
    CHECK_INT(ev_last(SVC_EV_LIVE)->value, LIVE_DLNA);
    CHECK_INT(svc_live_pause(LIVE_DLNA, 1), CORE_ERR_STATE);
    CHECK_INT(svc_live_open(LIVE_DLNA, &d), CORE_OK);
    svc_live_get(LIVE_DLNA, &li);
    CHECK_STR(li.title, "One: two");
    CHECK_STR(li.artist, "Some");
    CHECK_STR(li.format, "PCM 16 bit, 44.1 kHz");
    CHECK(li.position_ms == 0 && li.duration_ms == 1000 && li.can_seek && !li.paused);
    CHECK_INT(d.info.frames, (BODY - 4) / 4);
    int64_t total = 0;
    int n = 0, wrong = 0;
    while (total < 20000 && (n = dec_read(&d, pcm, 1024)) > 0) {
        for (int i = 0; i < n * 2; i++) {
            size_t at = 4 + (size_t)(total * 2 + i) * 2;
            wrong += pcm[i] != (int32_t)((uint32_t)body[at] << 16 | (uint32_t)body[at + 1] << 24);
        }
        total += n;
    }
    CHECK_INT(wrong, 0);
    svc_on_dmr(&svc_G, "pause", r, sizeof r);
    n = dec_read(&d, pcm, 1024);
    CHECK(n > 0 && pcm[0] == 0 && pcm[5] == 0);
    svc_on_dmr(&svc_G, "seek@1", r, sizeof r);
    svc_on_dmr(&svc_G, "play@0", r, sizeof r);
    CHECK_INT(evs(SVC_EV_LIVE), 1);                      /* goes on, no new stream */
    for (int i = 0; i < 100; i++) {
        n = dec_read(&d, pcm, 1024);
        size_t at = 4 + 44100 * 4;
        if (n > 0 && pcm[0] == (int32_t)((uint32_t)body[at] << 16 | (uint32_t)body[at + 1] << 24)) break;
        if (i == 99) CHECK(!"the seek did not arrive");
    }
    svc_on_dmr(&svc_G, "get_position_info", r, sizeof r);
    CHECK_STR(r, "1@1");
    svc_live_get(LIVE_DLNA, &li);
    CHECK_INT(li.position_ms, 1000);
    /* our own keys */
    CHECK_INT(svc_live_pause(LIVE_DLNA, 1), CORE_OK);
    svc_live_get(LIVE_DLNA, &li);
    CHECK_INT(li.paused, 1);
    n = dec_read(&d, pcm, 1024);
    CHECK(n > 0 && pcm[0] == 0 && pcm[5] == 0);
    run_for(0);
    int before = said("dmr_control play\n");
    CHECK_INT(svc_live_pause(LIVE_DLNA, 0), CORE_OK);
    run_for(0);
    CHECK_INT(said("dmr_control play\n"), before);       /* the remote never saw a pause */
    svc_on_dmr(&svc_G, "pause", r, sizeof r);
    CHECK_INT(svc_live_pause(LIVE_DLNA, 0), CORE_OK);
    run_for(0);
    CHECK_INT(said("dmr_control play\n"), before + 1);   /* and here it did */
    CHECK_INT(svc_live_seek(LIVE_DLNA, -1), CORE_ERR_ARG);
    CHECK_INT(svc_live_seek(LIVE_DLNA, 99000), CORE_OK);
    CHECK_INT(svc_live_seek(LIVE_USB, 0), CORE_ERR_UNSUPP);
    svc_live_get(LIVE_DLNA, &li);
    CHECK_INT(li.position_ms, 0);                        /* the last second */
    svc_on_dmr(&svc_G, "get_volume", r, sizeof r);
    CHECK_INT(atoi(r), cfg_get(CFG_VOLUME));
    int32_t v = cfg_get(CFG_VOLUME);
    svc_on_dmr(&svc_G, "set_volume@100", r, sizeof r);
    CHECK_INT(cfg_get(CFG_VOLUME), v);                   /* nobody else makes it louder */
    while ((n = dec_read(&d, pcm, 1024)) > 0) { }
    CHECK_INT(n, 0);
    dec_read(&d, pcm, 1024);
    run_for(0);
    CHECK_INT(said("play_finish"), 1);
    CHECK(said("set_position@1@1\n") >= 1);              /* the time the remote shows */
    CHECK_INT(said("dmr_control stop\n"), 0);            /* maybe a next track comes */
    run_for(1000);
    CHECK_INT(said("dmr_control stop\n"), 1);
    CHECK_INT(said("set_duration@1"), 1);
    CHECK_INT(said("dmr_control play\n"), 2);            /* dmrd waits for this; the other one is ours above */

    /* the next track, while the old one is still open */
    svc_on_dmr(&svc_G, m, r, sizeof r);
    svc_on_dmr(&svc_G, "play@0", r, sizeof r);
    decoder e;
    CHECK_INT(svc_live_open(LIVE_DLNA, &e), CORE_OK);
    CHECK_INT(dec_read(&d, pcm, 1024), 0);
    dec_close(&d);
    CHECK(dec_read(&e, pcm, 1024) > 0);
    n = evs(SVC_EV_LIVE);
    svc_on_dmr(&svc_G, m, r, sizeof r);                  /* a new one while it plays: dmrd sends no "play" */
    CHECK_INT(evs(SVC_EV_LIVE), n + 1);
    svc_on_dmr(&svc_G, "play@0", r, sizeof r);
    CHECK_INT(evs(SVC_EV_LIVE), n + 1);                  /* told already */
    CHECK_INT(dec_read(&e, pcm, 1024), 0);
    dec_close(&e);
    CHECK_INT(svc_live_open(LIVE_DLNA, &e), CORE_OK);
    CHECK(dec_read(&e, pcm, 1024) > 0);
    svc_on_dmr(&svc_G, "pause", r, sizeof r);
    svc_on_dmr(&svc_G, m, r, sizeof r);
    CHECK_INT(evs(SVC_EV_LIVE), n + 1);                  /* paused: it waits for "play" */
    svc_on_dmr(&svc_G, "stop", r, sizeof r);
    CHECK_INT(dec_read(&e, pcm, 1024), 0);
    dec_close(&e);

    /* an address that is no music, and a server that stalls */
    snprintf(m, sizeof m, "set_uri:%s", url("/file.raw"));
    svc_on_dmr(&svc_G, m, r, sizeof r);
    log_clear();
    CHECK_INT(svc_live_open(LIVE_DLNA, &d), CORE_ERR_UNSUPP);
    run_for(0);
    CHECK_INT(said("dmr_control stop\n"), 1);            /* or the remote can not play anything again */
    char *big = malloc(3000);
    if (big) {
        memset(big, 'a', 2999);
        big[2999] = 0;
        memcpy(big, "set_uri:http://", 15);
        svc_on_dmr(&svc_G, big, r, sizeof r);
        CHECK_INT(svc_live_open(LIVE_DLNA, &d), CORE_ERR_STATE);
        free(big);
    }
    static const char *const odd[] = { "", "seek@", "seek@-5", "seek@99999999999999999999", "play", "pause", "state@", "set_uri:", "x" };
    for (size_t i = 0; i < sizeof odd / sizeof *odd; i++) svc_on_dmr(&svc_G, odd[i], r, sizeof r);
    svc_G.running = 0;
}

/* ---- the loop ----------------------------------------------------------- */
static pthread_mutex_t ev_mu = PTHREAD_MUTEX_INITIALIZER;
static int ev_count[16], asked_on;
static svc_event ev_err;

static void hook(void *ctx, const svc_event *e)
{
    (void)ctx;
    pthread_mutex_lock(&ev_mu);
    ev_count[e->type]++;
    if (e->type == SVC_EV_ERROR) ev_err = *e;
    pthread_mutex_unlock(&ev_mu);
}

static int count(int t) { pthread_mutex_lock(&ev_mu); int n = ev_count[t]; pthread_mutex_unlock(&ev_mu); return n; }

static int unix_sock(const char *p, int serve)
{
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s%s", root, p);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    int rc = serve ? bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 4) : connect(fd, (struct sockaddr *)&a, sizeof a);
    if (rc) { close(fd); return -1; }
    return fd;
}

/* stands in for sys_server */
static void *sys_server(void *arg)
{
    int l = (int)(intptr_t)arg;
    for (;;) {
        char b[256];
        int fd = accept(l, NULL, NULL);
        if (fd < 0) return NULL;
        ssize_t n = recv(fd, b, sizeof b - 1, 0);
        if (n > 0) {
            b[n] = 0;
            pthread_mutex_lock(&ev_mu);
            if (!strcmp(b, "BT:ON")) asked_on++;
            pthread_mutex_unlock(&ev_mu);
            send(fd, "OK", 3, MSG_NOSIGNAL);
        }
        close(fd);
        if (n > 0 && !strcmp(b, "BT:QUIT")) return NULL;
    }
}

static void put(const char *p, const char *t)
{
    char f[160];
    snprintf(f, sizeof f, "%s%s", root, p);
    for (char *s = f + strlen(root) + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(f, 0700); *s = '/'; }
    FILE *o = fopen(f, "w");
    if (o) { fputs(t, o); fclose(o); }
}

#define WAIT(c) do { for (int w_ = 0; w_ < 300 && !(c); w_++) nap(10); CHECK(c); } while (0)

static svc_link bt_now(void) { svc_status s; svc_get_status(&s); return s.bt; }

static void tell(const char *t, const char *want)
{
    char r[32] = "";
    int fd = unix_sock("/var/run/sys_client", 0);
    CHECK(fd >= 0);
    if (fd < 0) return;
    says(fd, t);
    ssize_t n = recv(fd, r, sizeof r - 1, 0);
    if (n < 0) n = 0;
    r[n] = 0;
    CHECK_STR(r, want);
    close(fd);
}

static void t_loop(void)
{
    svc_hooks h = { NULL, hook, NULL };
    put("/var/run/x", "");
    put(SYS_BATTERY "capacity", "55\n");
    put(SYS_BATTERY "voltage_now", "3800000\n");
    put(SYS_BATTERY "status", "Discharging\n");
    put(SYS_LED, "1\n");
    put("/proc/mounts", "rootfs / rootfs rw 0 0\n");
    put("/usr/bin/bt_codec", "");
    int l = unix_sock("/var/run/sys_server", 1);
    pthread_t t;
    pthread_create(&t, NULL, sys_server, (void *)(intptr_t)l);

    const svc_os *os = svc_os_posix(root);
    CHECK_INT(svc_start_at(os, &h, root), CORE_OK);
    CHECK_INT(svc_start_at(os, &h, root), CORE_ERR_STATE);
    svc_status s;
    svc_get_status(&s);
    CHECK_INT(s.battery, 55);
    CHECK_INT(svc_bt_enable(1), CORE_OK);
    for (int i = 0; i < 300; i++) { pthread_mutex_lock(&ev_mu); int a = asked_on; pthread_mutex_unlock(&ev_mu); if (a) break; nap(10); }
    tell("BT:ON:OK", "OK");
    WAIT(bt_now() == LINK_IDLE);
    tell("BT:CHANGE AA:BB:CC:00:11:22 AudioSink connected", "OK");
    WAIT(bt_now() == LINK_CONNECTED);

    /* clients that say nothing, or vanish, do not stop the others */
    int quiet[8];
    for (int i = 0; i < 8; i++) quiet[i] = unix_sock("/var/run/sys_client", 0);
    nap(2300);
    tell("BT:CHANGE AA:BB:CC:00:11:22 AudioSink disconnected", "OK");
    WAIT(bt_now() == LINK_IDLE);
    for (int i = 0; i < 8; i++) if (quiet[i] >= 0) close(quiet[i]);

    /* AirPlay through the real socket */
    int air = unix_sock("/var/run/airplay_socket_server", 0);
    int before = count(SVC_EV_LIVE);
    uint8_t snd[4096];
    memset(snd, 1, sizeof snd);
    nap(50);
    CHECK_INT(count(SVC_EV_LIVE), before);
    say(air, snd, sizeof snd);
    WAIT(count(SVC_EV_LIVE) == before + 1);
    decoder d;
    static int32_t pcm[2048];
    CHECK_INT(svc_live_open(LIVE_AIRPLAY, &d), CORE_OK);
    CHECK(dec_read(&d, pcm, 1024) > 0 && pcm[0] == 0x01010000);
    dec_close(&d);
    close(air);
    WAIT(count(SVC_EV_LIVE) == before + 2);              /* LIVE_NONE */

    int dm = unix_sock("/dmr_streamer", 0);
    char r[32] = "";
    says(dm, "get_position_info");
    ssize_t n = recv(dm, r, sizeof r - 1, 0);
    CHECK(n == 3 && !memcmp(r, "0@0", 3));
    close(dm);

    /* calls from many threads' worth of noise */
    for (int i = 0; i < 2000; i++) { svc_bt_now_playing(&(core_tags){ .title = "x" }, 1000, i, 1); svc_activity(); svc_get_status(&s); }

    /* a second player finds the sockets taken and leaves them alone */
    struct stat a1, a2;
    char p[96];
    snprintf(p, sizeof p, "%s/var/run/sys_client", root);
    CHECK_INT(stat(p, &a1), 0);
    CHECK_INT(a1.st_mode & 0777, 0600);

    clock_t cpu = clock();
    nap(3000);
    double used = (double)(clock() - cpu) * 1000 / CLOCKS_PER_SEC;
    printf("  host: %.2f ms of processor time in 3 s of idling\n", used);
    CHECK(used < 60);
    int64_t t0 = ms();
    svc_stop();
    CHECK(ms() - t0 < 1500);
    svc_stop();
    CHECK(stat(p, &a2) != 0);
    CHECK_INT(svc_bt_enable(1), CORE_ERR_STATE);

    /* a living stock player: its socket stays, radio calls say no, the rest works */
    int stock = unix_sock("/var/run/sys_client", 1);
    CHECK_INT(svc_start_at(os, &h, root), CORE_OK);
    svc_bt_enable(1);
    WAIT(bt_now() == LINK_FAILED);
    CHECK_INT(stat(p, &a2), 0);
    svc_stop();
    CHECK_INT(stat(p, &a2), 0);
    close(stock);

    /* stop and start, many times */
    unlink(p);
    for (int i = 0; i < 50; i++) { CHECK_INT(svc_start_at(os, &h, root), CORE_OK); svc_wifi_scan(); svc_stop(); }

    /* programs: exit status, and one that hangs is ended */
    const svc_os *o = svc_os_posix("");
    CHECK_INT(o->run(NULL, (const char *const[]){ "/bin/sh", "-c", "exit 3", NULL }, 2000), 3);
    t0 = ms();
    CHECK_INT(o->run(NULL, (const char *const[]){ "/bin/sleep", "20", NULL }, 300), CORE_ERR_TIMEOUT);
    CHECK(ms() - t0 < 1000);
    CHECK_INT(o->run(NULL, (const char *const[]){ "/no/such", NULL }, 300), CORE_ERR_NOENT);
    int keep = socket(AF_INET, SOCK_STREAM, 0);          /* not marked close-on-exec: still not inherited */
    char c[80];
    snprintf(c, sizeof c, "test ! -e /dev/fd/%d", keep);
    CHECK_INT(o->run(NULL, (const char *const[]){ "/bin/sh", "-c", c, NULL }, 2000), 0);
    close(keep);
    char buf[8];
    CHECK_INT(o->node(NULL, "/no/such/node", "1"), CORE_ERR_NOENT);
    CHECK_INT(o->ask(NULL, "/no/such", "x", buf, sizeof buf, 100), CORE_ERR_NOENT);
    CHECK(o->wpa(NULL, "PING", buf, sizeof buf) < 0);

    svc_os_posix(root);
    char q[8];
    os->ask(NULL, "/var/run/sys_server", "BT:QUIT", q, sizeof q, 500);
    pthread_join(t, NULL);
    close(l);
}

int main(void)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr = { htonl(INADDR_LOOPBACK) } };
    socklen_t n = sizeof a;
    pthread_t t;
    if (!mkdtemp(root)) return 2;
    signal(SIGPIPE, SIG_IGN);
    for (size_t i = 0; i < BODY; i++) body[i] = (uint8_t)(i * 31 + (i >> 8) * 7 + 1);
    lsn = socket(AF_INET, SOCK_STREAM, 0);
    if (bind(lsn, (struct sockaddr *)&a, sizeof a) || listen(lsn, 16) || getsockname(lsn, (struct sockaddr *)&a, &n)) return 2;
    port = ntohs(a.sin_port);
    pthread_create(&t, NULL, web, NULL);
    cfg_init(root);
    cfg_set(CFG_IDLE_OFF_MIN, 0);
    t_http();
    t_airplay();
    t_dlna();
    t_dlna_slow();
    cfg_set(CFG_BT_ON, 0);
    t_loop();
    cfg_close();
    char cmd[64];
    snprintf(cmd, sizeof cmd, "rm -r %s", root);
    if (system(cmd)) { }
    printf("test_net: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
