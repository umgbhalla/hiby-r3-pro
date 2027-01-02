// usblink [full|high|drop] : look at, or change, the player's side of the USB link.
//   no argument  prints "full alive", "high alive", "full dead" or "high dead". Alive = a computer sends frame ticks.
//   full         12 Mbit/s: slow, but never froze. high = 480 Mbit/s, the chip's default, froze behind two hubs.
//   drop         leaves the bus and stays away, to test usb_guard in ui_data_player.sh.
// RAM-like controller registers of the X1000 only; a reboot undoes everything. Call it with the cable in: the
// controller's clock may be off without one.
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
enum { DCFG = 0x800 / 4, DCTL = 0x804 / 4, DSTS = 0x808 / 4 };
int main(int c, char **v) {
  const char *cmd = c > 1 ? v[1] : "";
  int full = !strcmp(cmd, "full"), high = !strcmp(cmd, "high"), drop = !strcmp(cmd, "drop"), set = full || high || drop;
  if (*cmd && !set) return 2;
  signal(SIGHUP, SIG_IGN);
  signal(SIGPIPE, SIG_IGN);
  int fd = open("/dev/mem", (set ? O_RDWR : O_RDONLY) | O_SYNC);
  if (fd < 0) { perror("mem"); return 1; }
  volatile uint32_t *r = mmap(0, 0x1000, set ? PROT_READ | PROT_WRITE : PROT_READ, MAP_SHARED, fd, 0x13500000);
  if (r == MAP_FAILED) { perror("mmap"); return 1; }
  if (!set) {
    uint32_t a = r[DSTS], ticks = 0;
    for (int i = 0; i < 10; i++) {
      usleep(3000);
      uint32_t b = r[DSTS];
      if ((a ^ b) >> 8 & 0x3fff) ticks++;
      a = b;
    }
    printf("%s %s\n", r[DCFG] & 3 ? "full" : "high", ticks >= 5 ? "alive" : "dead");
    return 0;
  }
  r[DCTL] |= 2;                       // soft disconnect
  if (drop) return 0;
  usleep(50000);
  r[DCFG] = (r[DCFG] & ~3u) | (full ? 1 : 0);
  usleep(300000);
  r[DCTL] &= ~2u;
  return 0;
}
