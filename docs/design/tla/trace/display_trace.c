/* display_trace.c - runs the real app/halo/port/hiby_display.c on a fake kernel (framebuffer, jzfb
 * queue, lcdc interrupt count, backlight) in a random order of events, and writes what happened as
 * a TLA+ module. TLC then checks that Display.tla allows it: see DisplayTrace.tla and run_trace.sh.
 *
 *   display_trace FIRST_SEED COUNT STEPS > DisplayLogs.tla
 *
 * The fake queue follows docs/re/k03-te-vsync.md. It is our reading of the driver, not the driver.
 * The pictures are compared pixel by pixel, so rotation and damage are checked as well.
 * The system calls of hiby_display.c are replaced by the macros below. */
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int     k_open(const char *path, int flags);
static int     k_ioctl(int f, unsigned long req, void *arg);
static void   *k_mmap(size_t n);
static ssize_t k_pread(void *b, size_t n);
static ssize_t k_write(const void *b, size_t n);
static void    k_usleep(unsigned us);
static int     k_clock(struct timespec *t);
#define open(path, flags)        k_open(path, flags)
#define ioctl(f, req, arg)       k_ioctl(f, req, arg)
#define mmap(a, n, p, fl, f, o)  k_mmap(n)
#define pread(f, b, n, o)        k_pread(b, n)
#define write(f, b, n)           k_write(b, n)
#define close(f)                 ((void)(f))
#define usleep(us)               k_usleep(us)
#define clock_gettime(c, t)      k_clock(t)
#include "hiby_display.c"
#undef write
#undef close

enum { FREE, HELD, QUEUED, ACTIVE };
#define PIXELS (HIBY_W * HIBY_H)
#define HALF   692224
static struct { int st[2], front, last, pend, xfer; long count; double ms; int lit, quiet, cont; } K = { .xfer = -1 };
static uint32_t mem[HALF / 2] __attribute__((aligned(4096))), panel[PIXELS];
static int first = 1, left;

static int chance(int percent) { return rand() % 100 < percent; }

/* ---- the log ---- */
static uint32_t rgb(uint16_t c)
{
    uint32_t r = c >> 11, g = c >> 5 & 63, b = c & 31;
    return (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
}
/* region 1: upper half of the screen, 2: lower half */
static const char *set(int one, int two) { return one ? two ? "{1, 2}" : "{1}" : two ? "{2}" : "{}"; }
static const char *differs(const uint32_t *p)
{
    int d[2] = { 0, 0 };
    for (int k = 0; k < PIXELS; k++) d[k >= PIXELS / 2] |= p[PIXELS - 1 - k] != rgb(shadow[k]);
    return set(d[0], d[1]);
}
static const char *owes(int i)
{
    int d[2] = { 0, 0 };
    for (int y = 0; y < HIBY_H; y++) d[y < HIBY_H / 2] |= lo[i][y] <= hi[i][y];      /* rows of the framebuffer, upside down */
    return set(d[0], d[1]);
}
static void snap(const char *who)
{
#define B(x) ((x) ? "TRUE" : "FALSE")
    printf("%s[who |-> \"%s\", st0 |-> %d, st1 |-> %d, front |-> %d, lastGet |-> %d, pend |-> %d, xfer |-> %d,\n"
           "  buf0 |-> %s, buf1 |-> %s, panel |-> %s, owed0 |-> %s, owed1 |-> %s,\n"
           "  lit |-> %s, dirty |-> %s, inflight |-> %s, eof |-> %s, due |-> %s, dark |-> %s, cont |-> %s]",
           first ? "" : ",\n ", who, K.st[0], K.st[1], K.front, K.last, K.pend, K.xfer < 0 ? 2 : K.xfer,
           differs(fb[0]), differs(fb[1]), differs(panel), owes(0), owes(1),
           B(K.lit), B(dirty), B(inflight), B(K.count != eof_seen), B(light_due), B(asleep), B(resumed));
    first = 0;
    K.cont = resumed;
}

/* ---- the kernel ---- */
static int queued(void) { return K.st[0] == QUEUED ? 0 : K.st[1] == QUEUED ? 1 : -1; }
static int idle(void) { return K.xfer < 0 && (!K.pend || queued() < 0); }

static void edge(void)                          /* refresh edge, also while a transfer runs */
{
    int i = queued();
    if (!K.pend) return;
    if (i < 0) { K.pend = 0; snap(K.xfer < 0 ? "te" : "busy"); return; }
    if (K.front != i) K.st[K.front] = FREE;
    K.st[i] = ACTIVE;
    K.front = i;
    if (K.xfer < 0) { K.xfer = i; K.pend--; snap("te"); } else snap("busy");
}
static void done(void)
{
    if (K.xfer < 0) return;
    memcpy(panel, fb[K.xfer], sizeof panel);
    K.st[K.front] = FREE;
    K.xfer = -1;
    K.count++;
    snap("eof");
}
static void tick(void) { if (K.xfer >= 0 && chance(85)) done(); else edge(); }

/* Every call of the code under test comes here first: its last step is complete, then time passes. */
static void hook(void)
{
    if (K.quiet) return;
    snap("app");
    while (chance(25) && !idle()) tick();
}
/* The count is capped as in the model: at most two buffers wait, so a third one more or less changes nothing. */
static void start_dma(void) { K.st[K.last] = QUEUED; if (K.pend < 3) K.pend++; }
static int get_empty(void)
{
    while (K.st[0] != FREE && K.st[1] != FREE) {
        if (idle()) { fprintf(stderr, "GET waits for ever\n"); exit(3); }
        tick();
    }
    K.last = K.st[0] == FREE ? 0 : 1;
    K.st[K.last] = HELD;
    return K.last;
}

static int k_open(const char *path, int flags) { (void)flags; return !strcmp(path, BACKLIGHT) ? 9 : 5; }
static void *k_mmap(size_t n) { (void)n; return mem; }
static int k_ioctl(int f, unsigned long req, void *arg)
{
    (void)f;
    if (req == FBIOGET_VSCREENINFO) {
        struct fb_var_screeninfo *v = arg;
        v->xres = HIBY_W; v->yres = HIBY_H; v->bits_per_pixel = 32;
        return 0;
    }
    if (req == FBIOGET_FSCREENINFO) {
        struct fb_fix_screeninfo *x = arg;
        x->line_length = HIBY_W * 4; x->smem_len = HALF * 2;
        return 0;
    }
    /* "resumed = 0; START" is one step in the model. A SIGCONT between the two would only repeat it. */
    if (!(K.cont && !resumed)) hook();
    if (req == GET_EMPTY_BUF) { *(int *)arg = get_empty(); return 0; }
    if (req != START_DMA) { fprintf(stderr, "forbidden ioctl %lx\n", req); exit(4); }
    start_dma();
    return 0;
}
static ssize_t k_pread(void *b, size_t n)
{
    hook();
    return snprintf(b, n, "           CPU0\n  8:   77   INTC  jz-dma\n 31: %6ld   INTC  lcdc\n", K.count);
}
static ssize_t k_write(const void *b, size_t n) { K.lit = atoi(b) > 0; return (ssize_t)n; }   /* the backlight, no log: see the callers */
static void k_usleep(unsigned us)
{
    hook();
    K.ms += us / 1e3;
    if (us >= 40000) while (!idle()) tick();
    else if (idle()) K.ms += 800;               /* no interrupt will come any more */
    else tick();
}
static int k_clock(struct timespec *t)
{
    hook();
    t->tv_sec = (time_t)(K.ms / 1e3);
    t->tv_nsec = (long)((K.ms - (double)t->tv_sec * 1e3) * 1e6);
    return 0;
}

/* ---- another program on the screen while ours is stopped ---- */
static void other(void)
{
    snap("stop");
    if (chance(80)) {
        while (!idle()) tick();
        start_dma(); snap("other");
        for (int n = rand() % 4, i; n; n--) {
            if (chance(30)) { K.lit = !K.lit; snap("other"); }
            i = get_empty(); snap("other");
            if (chance(15)) break;              /* dies with a buffer in its hands */
            for (int k = 0; k < PIXELS; k++) fb[i][k] = 0x00abcdef;
            snap("other");
            while (!idle()) tick();
            start_dma(); snap("other");
        }
        snap("dies");
    }
    on_cont(0);
    snap("cont");
}

/* ---- the app: the calls of halo_hiby_frame_at, in its order ---- */
static uint16_t ink[PIXELS];
static void draw(int region)
{
    static uint16_t colour;
    int y = (region - 1) * HIBY_H / 2 + rand() % (HIBY_H / 2), rows = 1 + rand() % 40, x0 = rand() % HIBY_W, x1 = x0 + rand() % (HIBY_W - x0);
    if (y + rows > region * HIBY_H / 2) rows = region * HIBY_H / 2 - y;
    colour++;
    for (int k = y * HIBY_W; k < (y + rows) * HIBY_W; k++) ink[k] = colour;
    hiby_display_band(y, rows, x0, x1, ink + y * HIBY_W, HIBY_W);
}
static void frame(void)
{
    snap("app");
    if (chance(6)) other();
    if (!asleep && chance(5)) { hiby_display_sleep(1); snap("sleep"); }
    else if (asleep && chance(30)) { hiby_display_sleep(0); hiby_display_invalidate(); snap("wake"); }
    if (chance(70)) draw(1);
    if (chance(40)) draw(2);
    if (asleep) return;
    if (chance(5)) hiby_display_backlight(120);
    hiby_display_present();
}

static void run(unsigned seed, int steps)
{
    srand(seed);
    for (size_t k = 0; k < sizeof mem / sizeof *mem; k++) mem[k] = 0x12345678;
    for (int k = 0; k < PIXELS; k++) panel[k] = 0x12345678;
    printf("<<");
    K.quiet = 1;
    if (hiby_display_init()) exit(5);
    hiby_display_backlight(120);                /* halo_system_init */
    K.quiet = 0;
    for (left = steps; left > 0; left--) frame();
    snap("app");
    printf(">>");
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    int seed = atoi(argv[1]), count = atoi(argv[2]), steps = atoi(argv[3]), bad = 0, rc;
    printf("---- MODULE DisplayLogs ----\nLogs == <<\n");
    for (int i = 0; i < count; i++) {
        if (i) printf(",\n");
        fflush(stdout);
        if (!fork()) { run((unsigned)(seed + i), steps); fflush(stdout); _exit(0); }      /* a fresh process each time */
        wait(&rc);
        bad |= rc;
    }
    printf(">>\n====\n");
    return bad != 0;
}
