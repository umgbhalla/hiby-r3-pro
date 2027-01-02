#define _GNU_SOURCE
#include "hiby_display.h"
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#define GET_EMPTY_BUF 0x80044660u
#define START_DMA     0x80044661u   /* never use 0x80044620: that is SET_SLEEP */
#define BACKLIGHT     "/sys/class/backlight/pwm-backlight.0/brightness"

static uint16_t shadow[HIBY_W * HIBY_H] __attribute__((aligned(32))); /* RGB565, upright: what the panel should show */
static uint64_t owed[2][HIBY_H];                                      /* per buffer and row: bit g = pixels 8g..8g+7 must be sent */
#define ALL ((1ull << HIBY_W / 8) - 1)
static uint32_t HI[256], LO[256];                                     /* 565 -> XRGB8888 = HI[c >> 8] + LO[c & 255] */
static uint32_t *fb[2];
static int fd = -1, irqfd = -1, dirty, asleep, light_due = 1, level = 120, inflight;   /* light_due: no light before the first frame */
static long eof_seen;
static volatile sig_atomic_t resumed;   /* SIGCONT: another program may have drawn, lit the panel or lost a buffer */
static void on_cont(int s) { (void)s; resumed = 1; }
static HibyDisplayStats st;

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static void light(int v) {
  char b[8]; int n = snprintf(b, sizeof b, "%d", v), f = open(BACKLIGHT, O_WRONLY | O_CLOEXEC);
  if (f < 0) return;
  if (write(f, b, n) != n) perror("backlight");
  close(f);
}

/* Finished transfers so far: the count on the "lcdc" line of /proc/interrupts. */
static long eof_count(void) {
  char b[4096]; int n = irqfd < 0 ? -1 : (int)pread(irqfd, b, sizeof b - 1, 0);
  if (n <= 0) return -1;
  b[n] = 0;
  char *p = strstr(b, "lcdc");
  if (!p) return -1;
  while (p > b && p[-1] != '\n') p--;
  p = strchr(p, ':');
  return p ? strtol(p + 1, 0, 10) : -1;
}
static void wait_eof(void) {
  if (!inflight) return;
  const double t = now_ms();
  while (eof_count() == eof_seen) {
    if (now_ms() - t > 2000) { st.eof_timeouts++; break; }  /* a panel stall can last about 1 s plus its reset (read in the driver) */
    usleep(200);
  }
  inflight = 0;
}

void hiby_display_invalidate(void) {
  for (int i = 0; i < 2; i++) for (int y = 0; y < HIBY_H; y++) owed[i][y] = ALL;
  dirty = 1;
}

int hiby_display_init(void) {
  struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
  fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
  if (fd < 0) { perror("fb0"); return -1; }
  if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) { perror("fb info"); return -2; }
  if (v.xres != HIBY_W || v.yres != HIBY_H || v.bits_per_pixel != 32 || f.line_length != HIBY_W * 4 || f.smem_len / 2 < HIBY_W * HIBY_H * 4) {
    fprintf(stderr, "unexpected framebuffer %ux%u %u bpp\n", v.xres, v.yres, v.bits_per_pixel); return -3;
  }
  char *m = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  if (m == MAP_FAILED) { perror("fb mmap"); return -4; }
  fb[0] = (uint32_t *)m;
  fb[1] = (uint32_t *)(m + f.smem_len / 2);   /* 692224, not 691200: the kernel page-aligns each buffer */
  irqfd = open("/proc/interrupts", O_RDONLY | O_CLOEXEC);
  for (int k = 0; k < 256; k++) {
    HI[k] = (uint32_t)((k >> 3 << 3) | (k >> 5)) << 16 | ((k & 7) << 5 | (k & 7) >> 1) << 8;
    LO[k] = (k >> 5) << 10 | (k & 31) << 3 | (k & 31) >> 2;
  }
  /* A program that died between GET and START leaves its buffer lost, which caps everything at about 41 fps.
   * One START before our first GET gives it back (tested with displaytest --lose, then --start). */
  int z = 0; eof_seen = eof_count(); inflight = eof_seen >= 0; ioctl(fd, START_DMA, &z);
  struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = on_cont; sa.sa_flags = SA_RESTART; sigaction(SIGCONT, &sa, 0);
  hiby_display_invalidate();
  return 0;
}

/* Compares in groups of 8 pixels, two pixels per compare, and copies and marks only the groups that changed. So a still
 * wallpaper between moving icons is not sent. Colour conversion happens once, on the way to the framebuffer. */
void hiby_display_band(int y, int rows, int x0, int x1, const uint16_t *px, int stride) {
  typedef uint32_t __attribute__((may_alias)) pair;
  if (x0 < 0) x0 = 0;
  if (x1 >= HIBY_W) x1 = HIBY_W - 1;
  if (x0 > x1) return;
  for (int r = 0; r < rows; r++, px += stride) {
    if (y + r < 0 || y + r >= HIBY_H) continue;
    uint16_t *row = shadow + (y + r) * HIBY_W;
    const int even = !((uintptr_t)px & 2);                      /* row is always 4-byte aligned: 360 is even */
    uint64_t m = 0;
    if (even && x0 == 0 && x1 == HIBY_W - 1) {                  /* whole rows, as in any motion: marks gathered in 32-bit halves */
      pair *d = (pair *)row; const pair *s = (const pair *)px;
      uint32_t half[2] = {0, 0};
      for (int h = 0; h < 2; h++) {
        uint32_t k = 0;
        for (int g = h ? 22 : 23; g > 0; g--, d += 4, s += 4) {
          const uint32_t p = s[0], q = s[1], t = s[2], u = s[3];
          k <<= 1;
          if (!((d[0] ^ p) | (d[1] ^ q) | (d[2] ^ t) | (d[3] ^ u))) continue;
          d[0] = p; d[1] = q; d[2] = t; d[3] = u;
          k |= 1;
        }
        half[h] = k;
      }
      m = (uint64_t)half[0] << 22 | half[1];                    /* group g at bit 44 - g, as below */
    } else for (int g = x0 >> 3; g <= x1 >> 3; g++) {
      const int a = g * 8 < x0 ? x0 : g * 8, b = g * 8 + 7 > x1 ? x1 : g * 8 + 7;
      if (even && b - a == 7) {
        pair *d = (pair *)(row + a); const pair *s = (const pair *)(px + a);
        const uint32_t p = s[0], q = s[1], t = s[2], u = s[3];
        if (!((d[0] ^ p) | (d[1] ^ q) | (d[2] ^ t) | (d[3] ^ u))) continue;
        d[0] = p; d[1] = q; d[2] = t; d[3] = u;
      } else {
        const size_t n = (size_t)(b - a + 1) * 2;
        if (!memcmp(row + a, px + a, n)) continue;
        memcpy(row + a, px + a, n);
      }
      m |= 1ull << (HIBY_W / 8 - 1 - g);                        /* the framebuffer is turned by 180 degrees */
    }
    if (!m) continue;
    owed[0][HIBY_H - 1 - (y + r)] |= m; owed[1][HIBY_H - 1 - (y + r)] |= m;
    dirty = 1;
  }
}

/* Converts, rotates and writes n pixels. Whole 32-byte groups: single stores or musl memcpy are over 6 times slower on this
 * mapping. n % 8 == 0, d aligned to 32 bytes; s is the pixel for d[0] and is read backwards. */
static void put8(volatile uint32_t *d, const uint16_t *s, int n) {
#define CONV(k) (HI[s[-(k)] >> 8] + LO[s[-(k)] & 255])
  for (; n > 0; n -= 8, d += 8, s -= 8) {
    const uint32_t a = CONV(0), b = CONV(1), c = CONV(2), e = CONV(3), f = CONV(4), g = CONV(5), h = CONV(6), i = CONV(7);
    d[0] = a; d[1] = b; d[2] = c; d[3] = e; d[4] = f; d[5] = g; d[6] = h; d[7] = i;
  }
#undef CONV
}

void hiby_display_present(void) {
  if (asleep) {
    if (resumed == 1) { resumed = 2; light(0); }                /* the other program may have left it on; the rest waits for the wake */
    return;
  }
  if (resumed && fd >= 0) {
    resumed = 0;
    int z = 0; ioctl(fd, START_DMA, &z); usleep(40000);         /* as in init: gives a lost buffer back */
    eof_seen = eof_count(); inflight = 0;
    hiby_display_invalidate(); light_due = 1;
  }
  if (dirty && fd >= 0) {
    sigset_t all, old;
    sigfillset(&all); sigprocmask(SIG_BLOCK, &all, &old);       /* dying between GET and START would lose the buffer */
    int i = -1;
    const double t0 = now_ms();
    if (ioctl(fd, GET_EMPTY_BUF, &i) == 0 && (i == 0 || i == 1)) {
      for (int y = 0; y < HIBY_H; y++) {
        for (uint64_t m = owed[i][y]; m;) {                     /* one put8 per run of marked groups */
          const int g = __builtin_ctzll(m), n = __builtin_ctzll(~(m >> g));
          put8(fb[i] + y * HIBY_W + g * 8, shadow + (HIBY_H - 1 - y) * HIBY_W + HIBY_W - 1 - g * 8, n * 8);
          st.pixels += n * 8;
          m &= ~(((1ull << n) - 1) << g);
        }
        owed[i][y] = 0;
      }
      const double t1 = now_ms();
      wait_eof();                                               /* the kernel queue is not a FIFO: one frame in flight */
      __sync_synchronize();
      eof_seen = eof_count(); inflight = eof_seen >= 0;
      int z = 0; ioctl(fd, START_DMA, &z);
      dirty = 0; st.presents++; st.index[i]++;
      st.copy_ms = t1 - t0; st.wait_ms = now_ms() - t1;
    }
    sigprocmask(SIG_SETMASK, &old, 0);
  }
  if (light_due && !dirty) { wait_eof(); light_due = 0; light(level); }
}

void hiby_display_backlight(int v) { level = v < 0 ? 0 : v > 255 ? 255 : v; if (!asleep && !light_due && !resumed) light(level); }
int hiby_display_sleep(int on) {
  const int was = asleep;
  if (on && !was) { asleep = 1; light_due = 0; light(0); }
  if (!on && was) { asleep = 0; light_due = 1; }
  return was;
}
void hiby_display_stats(HibyDisplayStats *o) { *o = st; }
const uint32_t *hiby_display_shadow(void) {                     /* converted on demand */
  static uint32_t *out;
  if (!out && !(out = malloc(HIBY_W * HIBY_H * 4))) return 0;
  for (int k = 0; k < HIBY_W * HIBY_H; k++) out[HIBY_W * HIBY_H - 1 - k] = HI[shadow[k] >> 8] + LO[shadow[k] & 255];
  return out;
}
