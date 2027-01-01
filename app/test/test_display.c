/* Host check of hiby_display.c on a fake framebuffer: after every frame the buffer that was sent must hold exactly what was
 * drawn, and no group of 8 pixels may be sent without a reason. Outside Linux it needs a small linux/fb.h
 * with the two structs and ioctl numbers used below.
 * cc -O2 -Wall -Wextra -I<dir with linux/fb.h> -Iapp/halo/port app/test/test_display.c -o t && ./t */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
static uint32_t mem[2 * 173056]; static int nextbuf, started, lastlight = -1, got = -1;
static int f_ioctl(int fd, unsigned long rq, void *p) {
  (void)fd;
  if (rq == FBIOGET_VSCREENINFO) { struct fb_var_screeninfo v; memset(&v, 0, sizeof v); v.xres = 360; v.yres = 480; v.bits_per_pixel = 32; memcpy(p, &v, sizeof v); }
  else if (rq == FBIOGET_FSCREENINFO) { struct fb_fix_screeninfo f; memset(&f, 0, sizeof f); f.smem_len = sizeof mem; f.line_length = 1440; memcpy(p, &f, sizeof f); }
  else if (rq == 0x80044660u) { got = nextbuf; *(int *)p = nextbuf; nextbuf ^= 1; }
  else if (rq == 0x80044661u) started++;
  else { printf("bad ioctl %lx\n", rq); exit(1); }
  return 0;
}
static int f_open(const char *n, int fl, ...) { (void)fl; return strstr(n, "fb0") ? 100 : strstr(n, "interrupts") ? 101 : 102; }
static ssize_t f_pread(int fd, void *b, size_t n, off_t o) { (void)fd; (void)o; return snprintf(b, n, "  1: 5 x y\n 30: %d intc lcdc\n", started); }
static ssize_t f_write(int fd, const void *b, size_t n) { (void)fd; lastlight = atoi(b); return (ssize_t)n; }
#define open f_open
#define ioctl f_ioctl
#define pread f_pread
#define write f_write
#define close(x) ((void)(x))
#define mmap(...) ((void *)mem)
#define usleep(x) ((void)0)
#include "hiby_display.c"
#undef write
static uint16_t want[360 * 480], sent[2][360 * 480], band[368 * 64];
static void fail(const char *w, int k) { printf("FAIL %s, step %d\n", w, k); exit(1); }
int main(void) {
  srand(1); hiby_display_init();
  hiby_display_backlight(99); if (lastlight != -1) fail("light before the first frame", 0);
  long sentpx = 0, need = 0; int frames = 0;
  for (int k = 0; k < 20000; k++) {
    for (int n = rand() % 4; n-- > 0;) {
      int x0 = rand() % 360, x1 = x0 + rand() % (360 - x0), y = rand() % 480, rows = 1 + rand() % 40, st = 360 + rand() % 9, off = rand() & 1;
      if (y + rows > 480) rows = 480 - y;
      if (rand() % 3 == 0) { x0 &= ~7; x1 |= 7; if (x1 > 359) x1 = 359; }
      for (int r = 0; r < rows; r++) for (int x = x0; x <= x1; x++) {
        uint16_t c = want[(y + r) * 360 + x]; if (rand() % 20 == 0) c = (uint16_t)rand();
        want[(y + r) * 360 + x] = c; band[off + r * st + x] = c;
      }
      hiby_display_band(y, rows, x0, x1, band + off, st);
    }
    int ev = rand() % 50;
    if (ev == 0) { hiby_display_sleep(1); if (lastlight) fail("dark", k); on_cont(0); lastlight = 77; hiby_display_present(); if (lastlight) fail("light of another program stays", k); hiby_display_backlight(50); if (lastlight) fail("light while asleep", k); hiby_display_sleep(0); }
    if (ev == 1) { on_cont(0); memset(mem, 0x55, sizeof mem); lastlight = 77; hiby_display_backlight(60); if (lastlight != 77) fail("light over a strange picture", k); }
    HibyDisplayStats a, b; hiby_display_stats(&a); int was = resumed, owe = dirty; got = -1;
    hiby_display_present(); hiby_display_stats(&b);
    if ((was || owe) && got < 0) fail("nothing sent", k);
    if (!was && !owe && got >= 0) fail("sent without a change", k);
    if (got < 0) continue;
    frames++;
    const uint32_t *f = mem + (got ? sizeof mem / 8 : 0);
    for (int i = 0; i < 360 * 480; i++) { uint16_t c = want[i]; if (f[360 * 480 - 1 - i] != HI[c >> 8] + LO[c & 255]) fail("pixel", k); }
    if (!was && frames > 2) { sentpx += b.pixels - a.pixels; for (int g = 0; g < 360 * 480; g += 8) need += memcmp(want + g, sent[got] + g, 16) ? 8 : 0; }
    memcpy(sent[got], want, sizeof want);
    if (lastlight <= 0) fail("no light", k);
  }
  printf("%d frames equal, %ld pixels sent, %ld really different\n", frames, sentpx, need);
  return 0;
}
