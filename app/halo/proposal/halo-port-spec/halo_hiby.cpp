// PROPOSAL, UNBUILT — HiBy R3 Pro Halo board port skeleton (item 11 synthesis).
//
// STATIC ANALYSIS ONLY. This file was never compiled, linked, run or placed on device.
// It is the function-by-function skeleton described in docs/halo-port/PORT-SPEC.md §3;
// claude owns the final implementation and device bring-up.
//
// Assumes:
//   - board.h: HALO_W 360, HALO_H 480, HALO_PX identity, HALO_COMPACT, no HALO_ROUND/SQUARE.
//   - proposal shim (app/halo/proposal/halo-shim): real millis/micros/esp_timer_get_time,
//     Serial, String, Preferences, FreeRTOS->pthread wrappers; do NOT redefine those here.
//   - tinyalsa vendored at third_party/hw/tierce-cf/third_party/tinyalsa (or swap in raw ALSA).
//   - Halo core files compiled unchanged; this file implements the board half.
//
// HARD SAFETY INVARIANTS:
//   - NEVER ioctl(fb, 0x80044620) (SET_SLEEP / FBIO_WAITFORVSYNC trap) or 0x80044630.
//   - GET_EMPTY_BUF and START_DMA paired 1:1; signals blocked between; never START after failed GET.
//   - fbbase[1] = map + 692224 (0xA9000), NOT +691200; write-only mapping, never read back fb.
//   - ALSA volume 0 = loudest; write both L/R before PCM start; never switch port during playback.
//   - Input emits intents only; never writes mixer.

#include <Halo.h>
#include "halo_internal.h"
#include "halo_spans.h"
#include "halo_hiby_keys.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <linux/fb.h>
#include <linux/input.h>
#include <sound/asound.h>
#include <tinyalsa/asoundlib.h>

// ---------------------------------------------------------------------------
// Constants (measured/RE facts)
// ---------------------------------------------------------------------------
#define FB_PATH        "/dev/fb0"
#define FB_W           360
#define FB_H           480
#define FB_STRIDE      1440          // bytes/row
#define FB_FRAME_BYTES 691200        // 360*480*4
#define GET_EMPTY_BUF  0x80044660u
#define START_DMA      0x80044661u
#define TICK_US        16667u        // 1/60 s

#define BL_PATH  "/sys/class/backlight/pwm-backlight.0/brightness"
#define BAT_DIR  "/sys/class/power_supply/battery"
#define USB_DIR  "/sys/class/power_supply/usb"

// ---------------------------------------------------------------------------
// Mandatory port ABI symbols (13 + core-referenced extras)
// ---------------------------------------------------------------------------
HALO_TLS HaloBand hb;
uint32_t hf_finger_t;
volatile bool halo_quiet = false;
volatile bool halo_trace_on = false;

// ---------------------------------------------------------------------------
// Frame state
// ---------------------------------------------------------------------------
static HaloUpdate m_update;
static HaloDraw   m_draw;
static HaloConfig m_cfg;
static bool m_started, vt_paused;
static int  vt_steps;
static float slowmo = 1.0f;
static uint64_t m_clock;             // virtual animation µs, starts 0 (board parity)
static HaloSpans dmg[HALO_BANDS];    // logical damage spans
static int16_t chord_x0[HALO_BANDS], chord_x1[HALO_BANDS];
static uint16_t band_buf[HALO_ROWS * HALO_W] __attribute__((aligned(64)));

static int fb_fd = -1;
static uint8_t *fb_map;
static uint32_t *fbbase[2];
static uint32_t shadow[FB_W * FB_H];       // fb orientation (180 baked), cached RAM
static HaloSpans owed[2][HALO_BANDS];      // fb-space owed spans per kernel buffer
static bool valid_buf[2];
static int last_idx = -1;

static uint64_t last_tick_us;
static uint64_t now_us_mono(void) { return (uint64_t)esp_timer_get_time(); }

// ---------------------------------------------------------------------------
// Display / backlight state
// ---------------------------------------------------------------------------
static bool disp_on = true;
static uint8_t bright_req = 180;
static int last_bl_raw = -1;
static bool pending_bl_on = false;

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------
#define PORT_CMDS 96
struct Cmd { const char *name; void (*fn)(const char *args); };
static Cmd cmds[PORT_CMDS];
static int ncmds;
static bool boot_click_pending, boot_long_pending;
static uint8_t pwr_pending;

// ---------------------------------------------------------------------------
// Sleep state
// ---------------------------------------------------------------------------
static bool slept;
static uint8_t woke;
static uint64_t wake_at;
static bool woke_touch, woke_boot, woke_pwr, woke_motion;
static bool asleep_state(void) { return slept; }

// ---------------------------------------------------------------------------
// Damage + animation clock
// ---------------------------------------------------------------------------
static void chords(void) {
#ifndef HALO_ROUND
  for (int b = 0; b < HALO_BANDS; b++) chord_x0[b] = 0, chord_x1[b] = HALO_W - 1, dmg[b].n = 0;
#endif
}

void halo_damage(int x0, int y0, int x1, int y1) {
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > HALO_W - 1) x1 = HALO_W - 1;
  if (y1 > HALO_H - 1) y1 = HALO_H - 1;
  if (x0 > x1 || y0 > y1) return;
  for (int b = y0 / HALO_ROWS; b <= y1 / HALO_ROWS; b++) halo_spans_add(dmg[b], x0, x1);
}

void halo_damage_f(float x0, float y0, float x1, float y1) {
  halo_damage((int)floorf(x0) - 1, (int)floorf(y0) - 1, (int)floorf(x1) + 2, (int)floorf(y1) + 2);
}

void halo_damage_all(void) { halo_damage(0, 0, HALO_W - 1, HALO_H - 1); }
void halo_heavy(void) {}  // no scan-chasing mechanism in userspace; symbol required

uint32_t halo_us(void) { return (uint32_t)m_clock; }
uint32_t halo_ms(void) { return (uint32_t)(m_clock / 1000); }

// ---------------------------------------------------------------------------
// Commands / log / trace
// ---------------------------------------------------------------------------
void halo_command(const char *name, void (*fn)(const char *args)) {
  if (!name || !fn) return;
  for (int i = 0; i < ncmds; i++)
    if (!strcmp(cmds[i].name, name)) { cmds[i].fn = fn; return; }
  if (ncmds < PORT_CMDS) cmds[ncmds++] = {name, fn};
}

void halo_logf(const char *fmt, ...) {
  if (halo_quiet) return;
  char line[512];
  va_list ap; va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  fputs(line, stdout);
  if (strchr(line, '\n')) fflush(stdout);
}
void halo_serial_binary(bool on) { halo_quiet = on; }
void halo_trace_put(uint8_t, uint32_t, uint16_t, uint16_t) {}
void halo_trace_name(uint8_t, const char *, char) {}
void halo_trace_pump(void) {}

// ---------------------------------------------------------------------------
// Display on/off + backlight sysfs (NEVER SET_SLEEP)
// ---------------------------------------------------------------------------
static void sysfs_write_int(const char *path, int v) {
  char b[24];
  int n = snprintf(b, sizeof b, "%d\n", v);
  int fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0) return;
  ssize_t w = write(fd, b, (size_t)n);
  (void)w;
  close(fd);
}

static int backlight_raw_for(uint8_t level) {
  if (!disp_on || level == 0) return 0;
  int pct = ((int)level * 100 + 127) / 255;
  if (pct < 1) pct = 1;
  if (pct > 100) pct = 100;
  return (pct * 241) / 100 + 14;  // 14..255, stock mapping 0..100 -> trunc(x/100*241)+14
}

static void apply_display_requests(bool presented_now) {
  int raw = backlight_raw_for(bright_req);
  if (!disp_on) {
    if (last_bl_raw != 0) { sysfs_write_int(BL_PATH, 0); last_bl_raw = 0; }
    pending_bl_on = true;
    return;
  }
  if (pending_bl_on) {
    if (!presented_now && last_idx < 0) return;  // wait for first present after wake if possible
    pending_bl_on = false;
  }
  if (raw != last_bl_raw) { sysfs_write_int(BL_PATH, raw); last_bl_raw = raw; }
}

void halo_brightness(uint8_t level) { bright_req = level; }
void halo_display_on(bool on) { disp_on = on; }
bool halo_display_is_on(void) { return disp_on; }

// ---------------------------------------------------------------------------
// Touch ring + evdev input thread
// ---------------------------------------------------------------------------
#define TOUCH_HIST 8
static pthread_mutex_t in_mu = PTHREAD_MUTEX_INITIALIZER;
static HaloTouchSample tring[TOUCH_HIST];
static int tring_n;
static bool tring_down;
static uint64_t tring_last_us;
static int touch_fd = -1;
static int key_fd_adc = -1, key_fd_gpio = -1;

static void ring_push_locked(int x, int y, uint32_t t) {
  if (x < 0) x = 0; if (x > HALO_W - 1) x = HALO_W - 1;
  if (y < 0) y = 0; if (y > HALO_H - 1) y = HALO_H - 1;
  if (tring_n > 0 && (int32_t)(t - tring[0].t_us) <= 0) t = tring[0].t_us + 1;
  for (int i = (tring_n < TOUCH_HIST ? tring_n : TOUCH_HIST - 1); i > 0; i--) tring[i] = tring[i - 1];
  tring[0] = { (int16_t)x, (int16_t)y, t };
  if (tring_n < TOUCH_HIST) tring_n++;
  tring_down = true;
  tring_last_us = t;
}
static void ring_clear_locked(void) { tring_n = 0; tring_down = false; }

int halo_touch_samples(HaloTouchSample *out, int max_n) {
  pthread_mutex_lock(&in_mu);
  int n = tring_n < max_n ? tring_n : max_n;
  if (out && n > 0) memcpy(out, tring, (size_t)n * sizeof *out);
  pthread_mutex_unlock(&in_mu);
  return n;
}

// Stationary repeats (web parity) so velocity decays to 0 / hold filter sees 'still'.
static void touch_repeat_if_held(uint64_t now) {
  pthread_mutex_lock(&in_mu);
  if (tring_down && tring_n > 0) {
    for (int i = 0; i < 2; i++) {
      uint32_t nt = tring[0].t_us + 10000u;
      if ((int64_t)(now - nt) < 50000) break;
      HaloTouchSample s = tring[0]; s.t_us = nt;
      ring_push_locked(s.x, s.y, s.t_us);
    }
  }
  pthread_mutex_unlock(&in_mu);
}

// HiBy extension keys
static uint8_t key_edges_pending, key_held;
uint8_t halo_hiby_key_take(void) {
  pthread_mutex_lock(&in_mu);
  uint8_t r = key_edges_pending; key_edges_pending = 0;
  pthread_mutex_unlock(&in_mu);
  return r;
}
uint8_t halo_hiby_keys_down(void) {
  pthread_mutex_lock(&in_mu);
  uint8_t r = key_held;
  pthread_mutex_unlock(&in_mu);
  return r;
}

// Key code mapping / timers
static uint64_t pwr_press_us, boot_press_us;
static bool pwr_down, pwr_long_sent, boot_down, boot_long_sent;
static uint8_t pwr_state_last, boot_state_last;  // simple gpio debounce placeholder
static uint64_t pwr_state_change_us, boot_state_change_us;

static void input_handle_key(uint16_t code, int value, uint64_t t) {
  bool pressed = value != 0;
  pthread_mutex_lock(&in_mu);
  switch (code) {
    case KEY_POWER:
      key_held = pressed ? (uint8_t)(key_held | HALO_HIBY_KEY_POWER)
                         : (uint8_t)(key_held & ~HALO_HIBY_KEY_POWER);
      if (pressed && !pwr_down) { pwr_down = true; pwr_long_sent = false; pwr_press_us = t;
        key_edges_pending |= HALO_HIBY_KEY_POWER; }
      else if (!pressed && pwr_down) {
        pwr_down = false;
        if (!pwr_long_sent) pwr_pending |= HALO_PWR_CLICK;
      }
      break;
    case KEY_PREVIOUSSONG:
      key_held = pressed ? (uint8_t)(key_held | HALO_HIBY_KEY_PREV)
                         : (uint8_t)(key_held & ~HALO_HIBY_KEY_PREV);
      if (pressed && !boot_down) { boot_down = true; boot_long_sent = false; boot_press_us = t;
        boot_click_pending = true; key_edges_pending |= HALO_HIBY_KEY_PREV; }
      else if (!pressed && boot_down) boot_down = false;
      break;
    case KEY_PLAYPAUSE:
      if (pressed) { key_held |= HALO_HIBY_KEY_PLAYPAUSE; key_edges_pending |= HALO_HIBY_KEY_PLAYPAUSE; }
      else key_held &= ~HALO_HIBY_KEY_PLAYPAUSE;
      break;
    case KEY_NEXTSONG:
      if (pressed) { key_held |= HALO_HIBY_KEY_NEXT; key_edges_pending |= HALO_HIBY_KEY_NEXT; }
      else key_held &= ~HALO_HIBY_KEY_NEXT;
      break;
    case KEY_VOLUMEUP:
      if (pressed) { key_held |= HALO_HIBY_KEY_VOLUP; key_edges_pending |= HALO_HIBY_KEY_VOLUP; }
      else key_held &= ~HALO_HIBY_KEY_VOLUP;
      break;
    case KEY_VOLUMEDOWN:
      if (pressed) { key_held |= HALO_HIBY_KEY_VOLDOWN; key_edges_pending |= HALO_HIBY_KEY_VOLDOWN; }
      else key_held &= ~HALO_HIBY_KEY_VOLDOWN;
      break;
  }
  pthread_mutex_unlock(&in_mu);
}

static bool is_touch_dev(int fd) {
  char uq[32] = {0};
  if (ioctl(fd, EVIOCGUNIQ(sizeof uq - 1), uq) >= 0 && !strcmp(uq, "main_ts")) return true;
  char nm[64] = {0};
  if (ioctl(fd, EVIOCGNAME(sizeof nm - 1), nm) >= 0) {
    if (strstr(nm, "GT9") || strstr(nm, "gt9") || strstr(nm, "TS")) return true;
  }
  return false;
}

static void discover_inputs(void) {
  for (int i = 0; i < 32; i++) {
    char p[40];
    snprintf(p, sizeof p, "/dev/input/event%d", i);
    int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue;
    if (touch_fd < 0 && is_touch_dev(fd)) { touch_fd = fd; continue; }
    char nm[64] = {0};
    if (ioctl(fd, EVIOCGNAME(sizeof nm - 1), nm) >= 0) {
      if (!strcmp(nm, "adc_key")) { key_fd_adc = fd; continue; }
      if (!strcmp(nm, "gpio-keys")) { key_fd_gpio = fd; continue; }
    }
    close(fd);
  }
}

struct RawEv { int32_t sec, usec; uint16_t type, code; int32_t value; };  // 16 B, never libc input_event

static void process_input_fd(int fd, int *st, int *cx, int *cy, bool *down, bool *is_touch) {
  RawEv evs[64];
  for (;;) {
    ssize_t n = read(fd, evs, sizeof evs);
    if (n <= 0) break;
    int cnt = (int)(n / (ssize_t)sizeof(RawEv));
    for (int i = 0; i < cnt; i++) {
      RawEv &e = evs[i];
      if (*is_touch) {
        if (e.type == EV_KEY && e.code == BTN_TOUCH) *st = e.value ? 1 : 0;
        else if (e.type == EV_ABS && (e.code == ABS_MT_POSITION_X || e.code == ABS_X)) *cx = e.value;
        else if (e.type == EV_ABS && (e.code == ABS_MT_POSITION_Y || e.code == ABS_Y)) *cy = e.value;
        else if (e.type == EV_SYN && e.code == SYN_REPORT) {
          uint64_t t = now_us_mono();
          pthread_mutex_lock(&in_mu);
          if (*st) {
            int lx = 360 - *cx; if (lx < 0) lx = 0; if (lx > HALO_W - 1) lx = HALO_W - 1;
            int ly = 480 - *cy; if (ly < 0) ly = 0; if (ly > HALO_H - 1) ly = HALO_H - 1;
            if (slept && !tring_down) woke_touch = true;
            ring_push_locked(lx, ly, (uint32_t)t);
          } else if (*down) {
            ring_clear_locked();
          }
          *down = *st != 0;
          pthread_mutex_unlock(&in_mu);
        }
      } else {
        if (e.type == EV_KEY && e.value != 2) input_handle_key(e.code, e.value, now_us_mono());
      }
    }
  }
}

static void *input_thread(void *) {
  int t_state = 0, t_x = 0, t_y = 0; bool t_down = false;
  int a_state = 0, a_x = 0, a_y = 0; bool a_down = false;
  int g_state = 0, g_x = 0, g_y = 0; bool g_down = false;
  while (1) {
    struct pollfd pf[3]; int np = 0; int id[3];
    if (touch_fd >= 0) { pf[np++] = {touch_fd, POLLIN, 0}; id[np - 1] = 0; }
    if (key_fd_adc >= 0) { pf[np++] = {key_fd_adc, POLLIN, 0}; id[np - 1] = 1; }
    if (key_fd_gpio >= 0) { pf[np++] = {key_fd_gpio, POLLIN, 0}; id[np - 1] = 2; }
    if (np == 0) { usleep(200000); continue; }
    int r = poll(pf, (nfds_t)np, 50);
    if (r > 0) {
      for (int k = 0; k < np; k++) if (pf[k].revents & POLLIN) {
        bool is_t = id[k] == 0;
        if (is_t) process_input_fd(pf[k].fd, &t_state, &t_x, &t_y, &t_down, &is_t);
        else if (id[k] == 1) process_input_fd(pf[k].fd, &a_state, &a_x, &a_y, &a_down, &is_t);
        else process_input_fd(pf[k].fd, &g_state, &g_x, &g_y, &g_down, &is_t);
      }
    }
    // hold timers (Power long 1.5 s, BOOT long 1.0 s)
    uint64_t t = now_us_mono();
    pthread_mutex_lock(&in_mu);
    if (pwr_down && !pwr_long_sent && t - pwr_press_us >= 1500000ull) {
      pwr_long_sent = true; pwr_pending |= HALO_PWR_LONG;
    }
    if (boot_down && !boot_long_sent && t - boot_press_us >= (uint64_t)HALO_BOOT_LONG_MS * 1000ull) {
      boot_long_sent = true; boot_long_pending = true;
    }
    if (tring_down && t - tring_last_us > 150000ull) ring_clear_locked();  // stale-touch watchdog
    pthread_mutex_unlock(&in_mu);
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// Keys API
// ---------------------------------------------------------------------------
bool halo_boot_click(void) {
  pthread_mutex_lock(&in_mu);
  bool r = boot_click_pending; boot_click_pending = false;
  pthread_mutex_unlock(&in_mu);
  return r;
}
bool halo_boot_long(void) {
  pthread_mutex_lock(&in_mu);
  bool r = boot_long_pending; boot_long_pending = false;
  pthread_mutex_unlock(&in_mu);
  return r;
}
uint8_t halo_pwr_event(void) {
  pthread_mutex_lock(&in_mu);
  uint8_t r = pwr_pending; pwr_pending = 0;
  pthread_mutex_unlock(&in_mu);
  return r & (HALO_PWR_CLICK | HALO_PWR_LONG);
}

// ---------------------------------------------------------------------------
// Battery sysfs (2 s cache)
// ---------------------------------------------------------------------------
static HaloBattery bat_cache;
static uint64_t bat_at_ms;
static bool bat_init;
static bool read_file_str(const char *path, char *buf, int n) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  ssize_t r = read(fd, buf, (size_t)n - 1);
  close(fd);
  if (r <= 0) return false;
  buf[r] = 0;
  return true;
}
static bool read_int_file(const char *path, int *out) {
  char b[64];
  if (!read_file_str(path, b, sizeof b)) return false;
  char *end; long v = strtol(b, &end, 10);
  if (end == b) return false;
  *out = (int)v; return true;
}
HaloBattery halo_battery(void) {
  uint64_t now = (uint64_t)millis();
  if (bat_init && now - bat_at_ms < 2000) return bat_cache;
  HaloBattery b = {};
  int cap, uv, online, present;
  char st[64];
  bool ok_cap = read_int_file(BAT_DIR "/capacity", &cap);
  bool ok_uv = read_int_file(BAT_DIR "/voltage_now", &uv);
  bool ok_st = read_file_str(BAT_DIR "/status", st, sizeof st);
  bool ok_pr = read_int_file(BAT_DIR "/present", &present);
  bool ok_on = read_int_file(USB_DIR "/online", &online);
  b.ok = ok_cap && ok_uv;
  b.percent = ok_cap ? (int8_t)(cap > 100 ? 100 : cap) : -1;
  b.mv = ok_uv ? (uint16_t)(uv / 1000) : 0;
  b.present = (ok_pr && present) || b.mv > 0;
  b.usb = ok_on && online == 1;
  b.charging = ok_st && strstr(st, "Charging") != nullptr;
  b.vbus_mv = 0; b.vsys_mv = 0; b.temp10 = 0; b.charge_limited = false;
  bat_cache = b; bat_at_ms = now; bat_init = true;
  return b;
}

// ---------------------------------------------------------------------------
// Audio: ALSA card0/dev0 S16_LE stereo @44.1k, mono fill resampled
// ---------------------------------------------------------------------------
static pthread_mutex_t aud_mu = PTHREAD_MUTEX_INITIALIZER;
static HaloAudioFill aud_fill;
static int aud_rate_in = 22050, aud_rate_out = 44100;
static int audio_volume = 60;
static bool aud_running;
static pthread_t aud_thread;
static struct pcm *aud_pcm;
static struct mixer *aud_mixer;

static void mixer_write_volume_locked(int v) {
  if (!aud_mixer) return;
  int att = (100 - v) * 255 / 100;
  struct mixer_ctl *l = mixer_get_ctl_by_name(aud_mixer, "Left Playback Volume");
  struct mixer_ctl *r = mixer_get_ctl_by_name(aud_mixer, "Right Playback Volume");
  if (l) mixer_ctl_set_value(l, 0, att);
  if (r) mixer_ctl_set_value(r, 0, att);
}

void halo_audio_volume(int v) {
  if (v < 0) v = 0; if (v > 100) v = 100;
  pthread_mutex_lock(&aud_mu);
  audio_volume = v;
  mixer_write_volume_locked(v);
  pthread_mutex_unlock(&aud_mu);
}
int halo_audio_get_volume(void) { return audio_volume; }

static void *audio_thread(void *) {
  int16_t mono[256], prev = 0, last = 0;
  int16_t out[2048 * 2];
  while (aud_running && aud_fill) {
    int got = aud_fill(mono, 256);
    if (got < 0) got = 0; if (got > 256) got = 256;
    for (int i = got; i < 256; i++) mono[i] = 0;
    int frames = 0;
    // 22050 -> 44100: exact 2x linear (or generic integer ratio based on aud_rate_in/out)
    if (aud_rate_in * 2 == aud_rate_out) {
      for (int i = 0; i < 256 && frames < 1024; i++) {
        int16_t a = prev, b = mono[i];
        out[frames * 2] = out[frames * 2 + 1] = (int16_t)(((int)a + (int)b) / 2);
        frames++;
        out[frames * 2] = out[frames * 2 + 1] = b;
        frames++;
        prev = b;
      }
    } else {
      for (int i = 0; i < 256 && frames < 1024; i++) {
        out[frames * 2] = out[frames * 2 + 1] = mono[i];
        frames++;
      }
    }
    last = mono[255];
    (void)last;
    if (frames > 0 && aud_pcm) {
      if (pcm_writei(aud_pcm, out, (unsigned)frames) < 0) {
        pcm_prepare(aud_pcm);
        usleep(10000);
      }
    }
  }
  return nullptr;
}

bool halo_audio_begin(HaloAudioFill fill, int sample_rate) {
  if (!fill) return false;
  pthread_mutex_lock(&aud_mu);
  if (aud_running) { aud_fill = fill; pthread_mutex_unlock(&aud_mu); return true; }
  aud_fill = fill;
  aud_rate_in = sample_rate > 0 ? sample_rate : 22050;
  aud_rate_out = (aud_rate_in >= 32000 && aud_rate_in != 64000) ? aud_rate_in : 44100;
  // tinyalsa: card0, device0, stereo S16_LE, 1024-frame periods x4
  struct pcm_config cfg = {};
  cfg.channels = 2; cfg.rate = (unsigned)aud_rate_out;
  cfg.period_size = 1024; cfg.period_count = 4;
  cfg.format = PCM_FORMAT_S16_LE; cfg.start_threshold = 0; cfg.stop_threshold = 0; cfg.silence_threshold = 0;
  aud_pcm = pcm_open(0, 0, PCM_OUT, &cfg);
  if (!aud_pcm || !pcm_is_ready(aud_pcm)) {
    if (aud_pcm) pcm_close(aud_pcm);
    aud_pcm = nullptr;
    pthread_mutex_unlock(&aud_mu);
    LOG("halo: audio open card0/dev0 failed\n");
    return false;
  }
  aud_mixer = mixer_open(0);
  mixer_write_volume_locked(audio_volume);  // safe volume before start
  aud_running = true;
  pthread_mutex_unlock(&aud_mu);
  if (pthread_create(&aud_thread, nullptr, audio_thread, nullptr) != 0) {
    aud_running = false; pcm_close(aud_pcm); aud_pcm = nullptr;
    return false;
  }
  LOG("halo: audio %d -> %d Hz stereo S16_LE\n", aud_rate_in, aud_rate_out);
  return true;
}

// ---------------------------------------------------------------------------
// Audio/mic/index stubs
// ---------------------------------------------------------------------------
int halo_mic_begin(int) { return 0; }
int halo_mic_read(int16_t *, int) { return 0; }
float halo_mic_db(void) { return -90.0f; }
void halo_mic_db2(float &a, float &b) { a = b = -90.0f; }
void halo_mic_end(void) {}
HaloI2c halo_i2c(uint8_t) { return nullptr; }
bool halo_i2c_write(HaloI2c, uint8_t, uint8_t) { return false; }
bool halo_i2c_read(HaloI2c, uint8_t, uint8_t *, int) { return false; }
bool halo_motion_begin(int) { return false; }
bool halo_steps_begin(void) { return false; }
uint32_t halo_steps(void) { return 0; }
uint32_t halo_motion_count(void) { return 0; }
bool halo_imu_begin(void) { return false; }
bool halo_imu_read(HaloImu &) { return false; }
void halo_imu_end(void) {}

// ---------------------------------------------------------------------------
// Sleep / wake
// ---------------------------------------------------------------------------
void halo_sleep(uint32_t ms) {
  slept = true; woke_touch = woke_boot = woke_pwr = woke_motion = false;
  wake_at = ms ? m_clock + (uint64_t)ms * 1000ull : 0;
}
void halo_wake(void) { slept = false; }
bool halo_asleep(void) { return slept; }
uint8_t halo_woke(void) { return woke; }
void halo_sleep_on_usb(bool) {}
void halo_stay_awake(bool) {}

static void wake_check(void) {
  woke = 0;
  if (!slept) return;
  if (woke_touch) { woke = HALO_WAKE_TOUCH; hu_swallow_touch(); }
  else if (woke_boot) { woke = HALO_WAKE_BOOT; boot_click_pending = false; boot_long_pending = false; }
  else if (woke_pwr) woke = HALO_WAKE_PWR;
  else if (woke_motion) woke = HALO_WAKE_MOTION;
  else if (wake_at && m_clock >= wake_at) woke = HALO_WAKE_TIMER;
  woke_touch = woke_boot = woke_pwr = woke_motion = false;
  if (woke) { slept = false; wake_at = 0; }
}

// ---------------------------------------------------------------------------
// Frame render + present
// ---------------------------------------------------------------------------
static inline uint32_t xrgb565(uint16_t c) {
  uint32_t r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;
  uint32_t r8 = (r << 3) | (r >> 2), g8 = (g << 2) | (g >> 4), b8 = (b << 3) | (b >> 2);
  return (r8 << 16) | (g8 << 8) | b8;
}

static void band_out(int b, int y, int rows, int x0, int x1) {
  int fb_b = HALO_BANDS - 1 - b;
  int fx0 = HALO_W - 1 - x1, fx1 = HALO_W - 1 - x0;
  for (int r = 0; r < rows; r++) {
    int sy = y + r, fy = HALO_H - 1 - sy;
    const uint16_t *src = band_buf + r * HALO_W;
    uint32_t *dst = shadow + fy * FB_W;
    for (int x = x0; x <= x1; x++) dst[HALO_W - 1 - x] = xrgb565(src[x]);
  }
  halo_spans_add(owed[0][fb_b], fx0, fx1);
  halo_spans_add(owed[1][fb_b], fx0, fx1);
}

static bool any_owed(void) {
  for (int b = 0; b < 2; b++) for (int i = 0; i < HALO_BANDS; i++) if (owed[b][i].n) return true;
  return false;
}

static int render_bands(void) {
  int bands = 0;
  for (int b = 0; b < HALO_BANDS; b++) {
    HaloSpans d = dmg[b]; dmg[b].n = 0; halo_spans_sort(d);
    for (int sp = 0; sp < d.n; sp++) {
      int x0 = d.x0[sp] & ~1; if (x0 < chord_x0[b]) x0 = chord_x0[b];
      int x1 = d.x1[sp] | 1;  if (x1 > chord_x1[b]) x1 = chord_x1[b];
      if (x0 > x1) continue;
      int y = b * HALO_ROWS, rows = HALO_ROWS;
      if (y + rows > HALO_H) rows = HALO_H - y;
      hb = { band_buf, y, rows, x0, x1, 0, HALO_W };
      for (int r = 0; r < rows; r++)
        memset(band_buf + r * HALO_W + x0, 0, (size_t)(x1 - x0 + 1) * 2);
      m_draw();
      band_out(b, y, rows, x0, x1);
      bands++;
    }
  }
  return bands;
}

static volatile sig_atomic_t get_alarmed;
static void on_alarm(int) { get_alarmed = 1; }

static bool present_frame(void) {
  if (!any_owed()) return false;
  sigset_t block, old;
  sigemptyset(&block);
  sigaddset(&block, SIGINT); sigaddset(&block, SIGTERM); sigaddset(&block, SIGHUP);
  sigprocmask(SIG_BLOCK, &block, &old);
  get_alarmed = 0;
  alarm(2);
  int idx = -1;
  int rc = ioctl(fb_fd, GET_EMPTY_BUF, &idx);
  alarm(0);
  if (rc != 0 || get_alarmed || idx < 0 || idx > 1) {
    sigprocmask(SIG_SETMASK, &old, nullptr);
    return false;                      // keep owed; do NOT START
  }
  uint32_t *dst = fbbase[idx];
  bool first = !valid_buf[idx];
  for (int fb_b = 0; fb_b < HALO_BANDS; fb_b++) {
    HaloSpans o = owed[idx][fb_b];
    if (first) { o.n = 1; o.x0[0] = 0; o.x1[0] = HALO_W - 1; }
    for (int sp = 0; sp < o.n; sp++) {
      int x0 = o.x0[sp], x1 = o.x1[sp];
      for (int r = 0; r < HALO_ROWS; r++) {
        int y = fb_b * HALO_ROWS + r;
        memcpy(dst + y * FB_W + x0, shadow + y * FB_W + x0, (size_t)(x1 - x0 + 1) * 4);
      }
    }
    owed[idx][fb_b].n = 0;
  }
  valid_buf[idx] = true;
  last_idx = idx;
  int zero = 0;
  ioctl(fb_fd, START_DMA, &zero);      // arg ignored; never fails the frame
  sigprocmask(SIG_SETMASK, &old, nullptr);
  return true;
}

static void port_register_commands(void) {
  halo_command("pause",  [](const char *) { vt_steps = 0; vt_paused = true; });
  halo_command("resume", [](const char *) { vt_steps = 0; vt_paused = false; });
  halo_command("step",   [](const char *a) { vt_steps += (a && *a) ? atoi(a) : 1; if (vt_steps < 1) vt_steps = 1; vt_paused = true; });
  halo_command("slow",   [](const char *a) { float f = a ? (float)atof(a) : 1.0f; if (f < 1) f = 1; if (f > 100) f = 100; slowmo = 1.0f / f; });
  halo_command("bright", [](const char *a) { halo_brightness((uint8_t)atoi(a)); });
  halo_command("boot",   [](const char *a) { if (strstr(a, "long")) boot_long_pending = true; else boot_click_pending = true; });
  halo_command("pwr",    [](const char *a) { pwr_pending |= strstr(a, "long") ? HALO_PWR_LONG : HALO_PWR_CLICK; });
  halo_command("redraw", [](const char *) { halo_damage_all(); });
  halo_command("battery",[](const char *) { HaloBattery b = halo_battery(); LOG("battery ok=%d %d%% %dmV usb=%d chg=%d\n", b.ok, b.percent, b.mv, b.usb, b.charging); });
  halo_command("help",   [](const char *) { for (int i = 0; i < ncmds; i++) printf("%s%s", cmds[i].name, i + 1 < ncmds ? " " : "\n"); });
}

static void frame_loop(void) {
  last_tick_us = now_us_mono();
  struct timespec next = {};
  clock_gettime(CLOCK_MONOTONIC, &next);
  while (m_started) {
    uint64_t now = now_us_mono();
    int ticks = (int)((now - last_tick_us) / TICK_US);
    if (ticks < 1) ticks = 1;
    if (ticks > 4) ticks = 4;
    last_tick_us += (uint64_t)ticks * TICK_US;
    float dt = ticks / 60.0f;

    hf_finger_t = (uint32_t)(now - 8000ull);
    touch_repeat_if_held(now);
    wake_check();
    halo_subpixel = false;
    bool frame_new = !vt_paused || vt_steps > 0;
    if (vt_paused && frame_new) vt_steps--;
    if (frame_new) {
      m_clock += (uint64_t)(dt * 1e6f + 0.5f);
      m_update(vt_paused ? (1.0f / 60.0f) : dt * slowmo);
    }
    int bands = render_bands();
    bool presented = false;
    if (bands > 0 && disp_on) presented = present_frame();
    apply_display_requests(presented);
    loop();

    if (bands == 0) {
      // idle: wait until next 1/60 tick (or input thread handles wake)
      long ns = 16667000L - (long)((now_us_mono() - last_tick_us) * 1000ull);
      if (ns > 0) {
        struct timespec ts = { 0, ns };
        nanosleep(&ts, nullptr);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------
bool halo_begin(HaloUpdate update, HaloDraw draw, const HaloConfig &cfg) {
  m_update = update; m_draw = draw; m_cfg = cfg;
  bright_req = cfg.brightness;
  disp_on = true;
  fb_fd = open(FB_PATH, O_RDWR | O_CLOEXEC);
  if (fb_fd < 0) { LOG("halo: open fb0 failed\n"); return false; }
  struct fb_var_screeninfo v; struct fb_fix_screeninfo fx;
  if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &v) || ioctl(fb_fd, FBIOGET_FSCREENINFO, &fx)) return false;
  if (v.xres != FB_W || v.yres != FB_H || v.bits_per_pixel != 32 || fx.line_length != FB_STRIDE || fx.smem_len < 2u * FB_FRAME_BYTES) {
    LOG("halo: unexpected fb %ux%u bpp%u stride%u smem%u\n", v.xres, v.yres, v.bits_per_pixel, fx.line_length, fx.smem_len);
    return false;
  }
  fb_map = (uint8_t *)mmap(nullptr, fx.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
  if (fb_map == MAP_FAILED) return false;
  uint32_t buf_bytes = (fx.smem_len / 2u) & ~3u;   // 692224 = 0xA9000
  fbbase[0] = (uint32_t *)fb_map;
  fbbase[1] = (uint32_t *)(fb_map + buf_bytes);
  memset(shadow, 0, sizeof shadow);
  memset(owed, 0, sizeof owed);
  valid_buf[0] = valid_buf[1] = false;

  struct sigaction al = {};
  al.sa_handler = on_alarm; al.sa_flags = 0;    // no SA_RESTART: interrupt blocking ioctl
  sigaction(SIGALRM, &al, nullptr);

  chords();
  hu_begin();
  port_register_commands();
  halo_damage_all();

  discover_inputs();
  if (touch_fd < 0 && cfg.touch) LOG("halo: touch main_ts not found (continuing without touch)\n");
  pthread_t in_th;
  pthread_create(&in_th, nullptr, input_thread, nullptr);
  pthread_detach(in_th);

  m_clock = 0;
  last_tick_us = now_us_mono();
  apply_display_requests(false);
  m_started = true;
  LOG("halo: started on hiby r3pro (%s)\n", cfg.name ? cfg.name : "?");
  return true;
}

void halo_loop(void) { halo_trace_pump(); }

extern void setup(void);
extern void loop(void);
int main(int, char **) {
  setup();
  frame_loop();
  return 0;
}
