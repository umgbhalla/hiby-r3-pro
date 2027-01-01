// Halo drawing speed on the real device, and a first look at nano-style screens. Stop the installed app first, resume it after.
// halobench [seconds per scene]   prints per-scene timings; each scene's last frame goes to /tmp/scene<N>.565 (360x480 RGB565)
#include <Halo.h>
#include "halo_internal.h"
#include "halo_spans.h"
#include "halo_assets.h"
#include "hiby_display.h"
#include <cstdarg>
#include <ctime>

// ---- the smallest possible port: damage, bands, clock ----
HALO_TLS HaloBand hb; uint32_t hf_finger_t; volatile bool halo_quiet = false, halo_trace_on = false;
static HaloSpans dmg[HALO_BANDS];
static uint16_t band[HALO_ROWS * HALO_W] __attribute__((aligned(32)));
static uint64_t clk;
static double now_ms() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
void halo_damage(int x0, int y0, int x1, int y1) {
  x0 = max(x0, 0), y0 = max(y0, 0), x1 = min(x1, HALO_W - 1), y1 = min(y1, HALO_H - 1);
  if (x0 > x1 || y0 > y1) return;
  for (int b = y0 / HALO_ROWS; b <= y1 / HALO_ROWS; b++) halo_spans_add(dmg[b], x0, x1);
}
void halo_damage_f(float a, float b, float c, float d) { halo_damage((int)floorf(a) - 1, (int)floorf(b) - 1, (int)floorf(c) + 2, (int)floorf(d) + 2); }
void halo_damage_all() { halo_damage(0, 0, HALO_W - 1, HALO_H - 1); }
void halo_heavy() {}
uint32_t halo_us() { return (uint32_t)clk; }
uint32_t halo_ms() { return (uint32_t)(clk / 1000); }
int halo_touch_samples(HaloTouchSample *, int) { return 0; }
void halo_command(const char *, void (*)(const char *)) {}
void halo_logf(const char *, ...) {}
void halo_trace_put(uint8_t, uint32_t, uint16_t, uint16_t) {}
void halo_trace_name(uint8_t, const char *, char) {}
bool halo_display_is_on() { return true; }
bool halo_boot_click() { return false; }
bool halo_boot_long() { return false; }

// ---- scenes ----
static const char *songs[] = {"Midnight City", "Breathe (In the Air)", "Teardrop", "Sinnerman", "Paranoid Android", "Windowlicker", "So What", "Roygbiv", "Nights", "Strobe", "A Day in the Life", "Clair de Lune"};
static const char *by[] = {"M83", "Pink Floyd", "Massive Attack", "Nina Simone", "Radiohead", "Aphex Twin", "Miles Davis", "Boards of Canada", "Frank Ocean", "deadmau5", "The Beatles", "Debussy"};
static const uint32_t tint[] = {0xFF375F, 0xFF9F0A, 0x30D158, 0x64D2FF, 0xBF5AF2, 0xFFD60A};
static uint16_t cover[240 * 240]; static float pos, scroll; static int secs;
static void txt(const HaloFont &f, const char *s, float x, float y, uint32_t c, float a = 1, int al = 0) { halo_text(f, s, x, y - f.line / 2, c, a, al); } // y: middle of the line
static void ico(const HaloMask &m, float x, float y, uint32_t c, float a = 1, float s = 1) { halo_mask(m, x - m.w * s / 2, y - m.h * s / 2, c, a, s); }
static void status(const char *title, float dx) {
  if (!halo_hits(0, 0, HALO_W, 44)) return;
  txt(inter_18, title, 180 + dx, 22, 0xFFFFFF, 1, 1); ico(ic_battery, 332 + dx, 22, 0x30D158, 1, 0.7f);
}
static void list(float dx) {
  const int first = (int)(scroll / 64);
  for (int i = first; i < first + 8; i++) {
    const float y = 44 + i * 64 - scroll; if (!halo_hits(0, y, HALO_W, y + 64)) continue;
    const int k = i % 12;
    halo_rrect(14 + dx, y + 8, 62 + dx, y + 56, 8, tint[k % 6]); ico(ic_music, 38 + dx, y + 32, 0xFFFFFF, 1, 0.7f);
    txt(inter_23, songs[k], 78 + dx, y + 22, 0xFFFFFF); txt(inter_18, by[k], 78 + dx, y + 46, 0x98989F);
    halo_rect(78 + (int)dx, (int)y + 63, 359 + (int)dx, (int)y + 63, 0x2C2C2E);
  }
  if (halo_hits(0, 0, HALO_W, 44)) { halo_rect(0, 0, HALO_W - 1, 43, 0); status("Songs", dx); }
}
static uint8_t cover_a[240 * 120], cover_e[480];
static const HaloImage art = {240, 240, cover, cover_a, cover_e};
static void playing(float dx) {
  status("Now Playing", dx);
  halo_image(art, 60 + dx, 56);
  txt(inter_28, "Breathe (In the Air)", 180 + dx, 324, 0xFFFFFF, 1, 1); txt(inter_18, "Pink Floyd", 180 + dx, 352, 0x98989F, 1, 1);
  halo_rrect(24 + dx, 376, 336 + dx, 382, 3, 0x3A3A3C); halo_rrect(24 + dx, 376, 24 + 312 * pos + dx, 382, 3, 0xFFFFFF); halo_circle(24 + 312 * pos + dx, 379, 7, 0xFFFFFF);
  char b[12]; snprintf(b, sizeof b, "%d:%02d", secs / 60, secs % 60); txt(inter_18, b, 24 + dx, 400, 0x98989F);
  ico(ic_prev, 84 + dx, 438, 0xFFFFFF); halo_circle(180 + dx, 438, 34, 0xFFFFFF); ico(ic_pause, 180 + dx, 438, 0x000000); ico(ic_next, 276 + dx, 438, 0xFFFFFF);
}
static int scene; static float slide;
static void draw() {
  if (scene == 0) list(0);
  else if (scene <= 2) playing(0);
  else { if (slide > 0) list(-slide); playing(HALO_W - slide); }
}
int main(int argc, char **argv) {
  const double secs_per = argc > 1 ? atof(argv[1]) : 4;
  if (hiby_display_init()) return 1;
  for (int y = 0; y < 240; y++) for (int x = 0; x < 240; x++) { // stand-in cover: two soft discs on a gradient
    const float d = hypotf(x - 90, y - 100), e = hypotf(x - 160, y - 150); int r = 40 + y / 2, g = 20 + x / 4, b = 90 + (x + y) / 4;
    if (d < 62) r = 250, g = 120 + y / 2, b = 70; else if (e < 48) r = 70, g = 200, b = 220;
    const float qx = fabsf(x - 119.5f) - 104, qy = fabsf(y - 119.5f) - 104, c = qx > 0 && qy > 0 ? 16.5f - hypotf(qx, qy) : 1, a = c < 0 ? 0 : c > 1 ? 1 : c; // 16 px smooth corners
    const int a4 = (int)(a * 15 + 0.5f); cover_a[y * 120 + x / 2] |= x & 1 ? a4 : a4 << 4; cover_e[2 * y] = 0, cover_e[2 * y + 1] = 239;
    cover[y * 240 + x] = halo_565((int)(r * a) << 16 | (int)(g * a) << 8 | (int)(b * a)); }
  const char *name[] = {"list scroll, whole screen", "now playing, bar and time", "now playing, whole screen", "slide list to now playing"};
  hu_begin();
  for (scene = 0; scene < 4; scene++) {
    double t0 = now_ms(), td = 0, tc = 0, tp = 0, worst = 0, last = t0; int n = 0, px = 0; HibyDisplayStats s0, s; hiby_display_stats(&s0);
    halo_damage_all();
    while (now_ms() - t0 < secs_per * 1e3) {
      const float t = (float)(now_ms() - t0) / 1000; clk = (uint64_t)(t * 1e6) + 1000000; halo_subpixel = false;
      if (scene == 0) { scroll = (int)(t * 240) % (12 * 64); halo_damage(0, 44, HALO_W - 1, HALO_H - 1); }
      else if (scene == 1) { pos = fmodf(t / 20, 1); secs = (int)t; halo_damage(14, 370, 346, 410); }
      else if (scene == 2) { pos = fmodf(t / 20, 1); halo_damage_all(); }
      else { const float u = fmodf(t, 1.2f) / 0.6f, k = u >= 1 ? 1 : 1 - (1 - u) * (1 - u) * (1 - u); slide = (int)(k * HALO_W); halo_damage_all(); }
      for (int b = 0; b < HALO_BANDS; b++) {
        HaloSpans d = dmg[b]; dmg[b].n = 0; halo_spans_sort(d);
        for (int i = 0; i < d.n; i++) {
          const int x0 = d.x0[i] & ~1, x1 = min(d.x1[i] | 1, HALO_W - 1), y = b * HALO_ROWS; double a = now_ms();
          hb = {band, y, HALO_ROWS, x0, x1, 0, HALO_W};
          for (int r = 0; r < HALO_ROWS; r++) memset(band + r * HALO_W + x0, 0, (x1 - x0 + 1) * 2);
          draw(); double c = now_ms(); td += c - a;
          hiby_display_band(y, HALO_ROWS, x0, x1, band, HALO_W); tc += now_ms() - c; px += (x1 - x0 + 1) * HALO_ROWS;
        }
      }
      double a = now_ms(); hiby_display_present(); hiby_display_stats(&s); tp += s.copy_ms; (void)a; n++;
      const double e = now_ms(); if (n > 3 && e - last > worst) worst = e - last; last = e;
    }
    const double el = now_ms() - t0;
    printf("%-28s %5.1f fps  draw %5.2f  convert %5.2f  write %5.2f ms  worst frame %5.1f ms  %d px\n", name[scene], n * 1e3 / el, td / n, tc / n, tp / n, worst, px / n); fflush(stdout);
    char f[32]; snprintf(f, sizeof f, "/tmp/scene%d.raw", scene); FILE *o = fopen(f, "wb"); if (o) { fwrite(hiby_display_shadow(), 4, HALO_W * HALO_H, o); fclose(o); }
  }
  return 0;
}
