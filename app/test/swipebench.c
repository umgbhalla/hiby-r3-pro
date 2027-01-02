/* swipebench.c - frame rate of the running app under a fake finger.
 *   swipebench [reports per second, default 100] [swipes, default 16] [v = up and down | t = page slides]
 * t taps the first icon or row, then Back, by turns, so it times opening and closing a page.
 * Swipes left and right across the middle of the screen: 300 ms of finger, then 400 ms for the
 * page to settle; frames/s is over all of that time, also while nothing moves. Counts finished panel transfers (the lcdc line of /proc/interrupts) and the time
 * between them: at 60 Hz a steady app shows 16-17 ms, a missed frame 33 ms. */
#include <fcntl.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

static int irq, tp = -1;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static long eof(void) {
  char b[4096]; int n = pread(irq, b, sizeof b - 1, 0);
  if (n <= 0) return 0;
  b[n] = 0;
  char *p = strstr(b, "lcdc");
  if (!p) return 0;
  while (p > b && p[-1] != '\n') p--;
  p = strchr(p, ':');
  return p ? strtol(p + 1, 0, 10) : 0;
}
static double idle(void) { double v[4] = {0}; FILE *f = fopen("/proc/uptime", "r"); if (f) { if (fscanf(f, "%lf %lf", v, v + 1) != 2) v[1] = 0; fclose(f); } return v[1]; }
/* The kernel's record has two 32-bit times; libc's struct may be longer. */
static void ev(int type, int code, int val) { struct { uint32_t s, us; uint16_t t, c; int32_t v; } e = {0, 0, type, code, val}; if (write(tp, &e, sizeof e) != sizeof e) perror("inject"); }
static void move(int x, int y) { ev(EV_ABS, ABS_MT_POSITION_X, x); ev(EV_ABS, ABS_MT_POSITION_Y, y); }
static int up, tap;
static void go(int p) { if (tap) { if (p == 310) move(101, 110); else move(14, 18); } else if (up) move(180, p); else move(p, 250); }
static long gap[5], seen; static double at;              /* gaps: up to 20, 28, 37, 54 ms, longer */
static void sample(void) {
  long e = eof(); double t = now();
  if (e == seen) return;
  if (at) { double ms = (t - at) * 1e3 / (e - seen); gap[ms < 20 ? 0 : ms < 28 ? 1 : ms < 37 ? 2 : ms < 54 ? 3 : 4] += e - seen; }
  seen = e; at = t;
}
static void until(double t) { do { sample(); double d = t - now(); if (d > 0) usleep(d > .002 ? 2000 : (useconds_t)(d * 1e6)); } while (now() < t); }

int main(int c, char **v) {
  int hz = c > 1 ? atoi(v[1]) : 100, n = c > 2 ? atoi(v[2]) : 16;
  up = c > 3 && *v[3] == 'v';
  tap = c > 3 && *v[3] == 't';
  if (hz < 1 || n < 1) return 2;
  for (int i = 0; i < 16 && tp < 0; i++) {
    char p[32], name[64] = "";
    snprintf(p, sizeof p, "/dev/input/event%d", i);
    int f = open(p, O_RDWR);
    if (f < 0) continue;
    ioctl(f, EVIOCGNAME(sizeof name - 1), name);
    if (strstr(name, "GT9XX")) tp = f; else close(f);
  }
  irq = open("/proc/interrupts", O_RDONLY);
  if (tp < 0 || irq < 0) { fprintf(stderr, "no touch panel or no /proc/interrupts\n"); return 1; }
  setpriority(PRIO_PROCESS, 0, -5);
  long drag = 0, settle = 0;
  double td = 0, ts = 0, t0 = now(), i0 = idle();
  for (int k = 0; k < n; k++) {
    int a = k & 1 ? 100 : 400, b = k & 1 ? 400 : 100, m = hz * 3 / 10;
    double t = now(); long e = eof();
    at = 0; seen = e;                                      /* the first frame starts a new count */
    if (!up) a = k & 1 ? 40 : 310, b = k & 1 ? 310 : 40;
    go(a); ev(EV_KEY, BTN_TOUCH, 1); ev(EV_SYN, SYN_REPORT, 0);
    if (tap) until(t + .05);
    else for (int i = 1; i <= m; i++) { until(t + (double)i / hz); go(a + (b - a) * i / m); ev(EV_SYN, SYN_REPORT, 0); }
    ev(EV_KEY, BTN_TOUCH, 0); ev(EV_SYN, SYN_REPORT, 0);
    double t1 = now(); long e1 = eof();
    at = 0;
    until(t1 + .25);
    double t2 = now(); long e2 = eof();
    drag += e1 - e; td += t1 - t; settle += e2 - e1; ts += t2 - t1;
    until(t1 + .4);
  }
  printf("finger down %.1f frames/s, settling %.1f frames/s, cpu idle %.0f%% (%d reports/s, %d swipes)\n",
         drag / td, settle / ts, 100 * (idle() - i0) / (now() - t0), hz, n);
  printf("time between frames: %ld on time, %ld up to 28 ms, %ld up to 37 ms, %ld up to 54 ms, %ld longer\n", gap[0], gap[1], gap[2], gap[3], gap[4]);
  return 0;
}
