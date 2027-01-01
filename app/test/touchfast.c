/* touchfast: remove the stock touch driver's fixed 30 ms wait, in RAM only. A reboot undoes it.
 *
 * goodix_ts_irq_handler (kernel 2.2) queues its read with msecs_to_jiffies(30), so the finger is reported at most
 * about 33 times a second and 30 ms late. This changes that one constant. It compares 12 instructions first and refuses
 * any other kernel.
 *   touchfast          show the current wait
 *   touchfast MS       set it, 0..30
 *   touchfast log FILE log report intervals of real touches */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <linux/input.h>

#define FN_PHYS 0x003840fcu   /* 0x803840fc */
#define SLOT 6                /* addiu a0, zero, MS */
static const uint32_t want[12] = {
  0x8e020050, 0x30420001, 0x1440000b, 0x3c028078, 0x8c51ec04, 0x0c00f977,
  0x2404001e, 0x00403821, 0x24040001, 0x02202821, 0x0c014625, 0x26060050 };

static int logger(const char *out) {
  int fd = -1;
  for (int i = 0; i < 10 && fd < 0; i++) { char p[32], n[64] = ""; snprintf(p, sizeof p, "/dev/input/event%d", i);
    int f = open(p, O_RDONLY | O_CLOEXEC); if (f < 0) continue;
    ioctl(f, EVIOCGNAME(sizeof n), n); if (strstr(n, "GT9")) fd = f; else close(f); }
  if (fd < 0) { fprintf(stderr, "no touch device\n"); return 1; }
  struct { uint32_t s, us; uint16_t type, code; int32_t v; } e;
  int down = 0, n = 0, h[8] = {0}; double last = 0, start = 0;
  while (read(fd, &e, sizeof e) == sizeof e) {
    double t = e.s + e.us / 1e6;
    if (e.type == EV_KEY && e.code == BTN_TOUCH) {
      if (e.v && !down) { down = 1; n = 0; start = last = t; memset(h, 0, sizeof h); }
      else if (!e.v && down) { down = 0; FILE *f = fopen(out, "a");
        if (f) { fprintf(f, "%.2f touch %.0f ms, %d reports, %.0f/s | <8:%d <12:%d <17:%d <22:%d <28:%d <36:%d <50:%d more:%d\n", start, (last - start) * 1e3, n, last > start ? n / (last - start) : 0, h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]); fclose(f); } }
    } else if (e.type == EV_SYN && e.code == SYN_REPORT && down && t > last) {
      static const int lim[7] = {8, 12, 17, 22, 28, 36, 50}; double ms = (t - last) * 1e3; int k = 0; while (k < 7 && ms >= lim[k]) k++;
      h[k]++; n++; last = t; }
  }
  return 1;
}

int main(int c, char **v) {
  if (c == 3 && !strcmp(v[1], "log")) return logger(v[2]);
  int fd = open("/dev/mem", O_RDWR | O_CLOEXEC); if (fd < 0) { perror("/dev/mem"); return 1; }
  uint8_t *m = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, FN_PHYS & ~4095u); if (m == MAP_FAILED) { perror("mmap"); return 1; }
  volatile uint32_t *p = (volatile uint32_t *)(m + (FN_PHYS & 4095u));
  for (int i = 0; i < 12; i++) if (i == SLOT ? (p[i] >> 16) != 0x2404 || (p[i] & 0xffff) > 30 : p[i] != want[i]) {
    fprintf(stderr, "unknown kernel, word %d is %08x: nothing changed\n", i, p[i]); return 2; }
  printf("wait was %u ms\n", p[SLOT] & 0xffff);
  if (c < 2) return 0;
  char *end; long ms = strtol(v[1], &end, 10); if (*end || end == v[1] || ms < 0 || ms > 30) { fprintf(stderr, "0..30\n"); return 1; }
  p[SLOT] = 0x24040000u | (uint32_t)ms;
  if (syscall(SYS_cacheflush, (void *)(p + SLOT), 4, 3)) perror("cacheflush"); /* 3 = instruction and data cache */
  printf("wait is %u ms\n", p[SLOT] & 0xffff);
  return p[SLOT] == (0x24040000u | (uint32_t)ms) ? 0 : 3;
}
