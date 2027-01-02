// halo_hiby.cpp — HiBy R3 Pro board port for Halo: frame loop, bands, damage, clocks, lifecycle.
//
// Owner: halo-core (assignment #3 item 2). Static/host builds only; no device/adb/flashing.
//
// What lives here
//   * The mandatory Halo ABI half the core calls into: hb, hf_finger_t, halo_damage*,
//     halo_heavy, halo_us/ms (virtual animation clock), halo_command/registry, log/trace,
//     halo_begin/halo_loop and the frame driver.
//   * The exact Halo render contract (docs/halo-port/render-model.md):
//       damage spans per 16-row band -> snapshot+clear+sort -> clip/round to chord
//       -> hb = {band_buf, y, rows, x0, x1, 0, HALO_W}
//       -> clear span to black -> m_draw() once per span -> band_out per span.
//     On the HiBy, band_out is one call to hiby_display_band(y, rows, x0, x1, band_buf, HALO_W);
//     the claude-owned hiby_display.c keeps the persistent XRGB8888 shadow, does the 565->XRGB
//     conversion and 180-degree rotation, diffs against the shadow and tracks per-kernel-buffer
//     owed rows. All display I/O stays behind hiby_display.h.
//   * Frame pacing / timers (docs/design/RENDERING-PRINCIPLES.md sections 5, 7, 9):
//       - wall-derived tick quantisation: k = round((now - last)/16667 us), clamped 1..4,
//         last = now (drop remainder; 59-61 Hz panel gives no spurious double steps),
//         update(k / 60.0f).
//       - clean frame = zero damaged spans: no m_draw, no hiby_display_band, no present/GET/START.
//       - one present per dirty frame; display present blocks on GET/EOF and paces motion;
//         the loop only sleeps when idle (or when a host stub returns immediately).
//       - touch look-ahead hf_finger_t = wall_now - 5000 us (app/test/touchfast lifts the ~33 Hz cap;
//         paired with the halo_ui.cpp extrapolation cap; RENDERING-PRINCIPLES section 7).
//       - sleep/wake/display state come from halo_system (battery/backlight/idle/prefs/clock)
//         and halo_input (evdev touch + keys). Display off/on transitions drive
//         hiby_display_sleep() and hiby_display_invalidate().
//
// Naming/ownership: input defines halo_touch_samples, halo_boot_click/long, halo_pwr_event,
// halo_hiby_key_take/keys_down (halo_input.h); system defines halo_battery/halo_brightness/
// halo_display_on/is_on/halo_sleep/woke/wake/asleep/sleep_on_usb/stay_awake (halo_system.h).
// This file defines only the core/port glue; optional unsupported-board APIs are weak stubs
// so a real implementation in another TU overrides them cleanly.

#include "Halo.h"
#include "halo_internal.h"
#include "halo_spans.h"
#include "halo_hiby.h"
#include "hiby_display.h"
#include "halo_input.h"
#include "halo_system.h"
#include "halo_fallback.h"
#include "ui/halo_music_ui.h"
#include "ui/halo_ui_data.h"

#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// ===========================================================================
// Mandatory Halo ABI globals (13-symbol port contract)
// ===========================================================================
HALO_TLS HaloBand hb;
uint32_t hf_finger_t;
volatile bool halo_quiet = false;
volatile bool halo_trace_on = false;

// ===========================================================================
// Frame state
// ===========================================================================
static HaloConfig m_cfg;
static HaloUpdate m_update;
static HaloDraw m_draw;
static void (*m_loop_hook)(void);
static bool m_started;
static bool g_hw_ready;

static HaloSpans dmg[HALO_BANDS];                        // logical damage spans (n==0 clean)
static int16_t chord_x0[HALO_BANDS], chord_x1[HALO_BANDS]; // full width for a rectangle
static uint16_t band_buf[HALO_ROWS * HALO_W] __attribute__((aligned(64)));

static uint64_t m_clock;            // virtual animation clock, microseconds, starts 0 (board parity)
static bool vt_paused;
static int vt_steps;
static float slowmo = 1.0f;
static bool vt_fixed;              // "clock fixed": always one 1/60 s step
static uint64_t wake_deadline_us;  // optional animation-clock deadline (halo_hiby_wake_at_us)

static int64_t last_tick_us;        // wall timestamp of previous frame update
static bool disp_on_seen = true;
static bool need_present;           // force one present after wake/invalidate even with 0 spans
static bool m_quit;
static uint32_t darks_seen;        // halo_system_dark_count() that the hooks know of
static void (*g_wake_hook)(void);
static void (*g_dark_hook)(int reason);
static bool (*g_power_hook)(void);
static bool g_wake_frame;          // a dark screen was lit in this frame
static uint32_t g_idle_ms = 16;

// In the dark the loop waits for a key or for the clock, not for the next frame: docs/design/SLEEP.md.
#define DARK_MS        500      // longest wait. The cable is looked at once a second
#define DARK_BUSY_MS   50       // after a key and while one is held, as the input timers need it
#define DARK_BUSY_US   3000000
static int64_t dark_stir_us;    // last key in the dark, or when it got dark
static int64_t away_us;         // time the device has slept so far
static int64_t away_fake_us;    // halo_hiby_pretend_slept
static int64_t away_light_us, away_redraw_us;  // what is left to do after a sleep: 0, or when

static struct HaloHibyStats g_stats;
static int g_last_render_pixels;

// ===========================================================================
// Chords / damage
// ===========================================================================
static void chords(void) {
#ifndef HALO_ROUND
  for (int b = 0; b < HALO_BANDS; b++) {
    chord_x0[b] = 0;
    chord_x1[b] = HALO_W - 1;
    dmg[b].n = 0;
  }
#else
  const float c = (HALO_W - 1) / 2.0f, R = HALO_W / 2.0f;
  for (int b = 0; b < HALO_BANDS; b++) {
    const int y = b * HALO_ROWS, rows = min(HALO_ROWS, HALO_H - y);
    const float dy = (y <= c && y + rows >= c) ? 0 : fminf(fabsf(y - c), fabsf(y + rows - c));
    const float half = halo_sqrt(fmaxf(0, R * R - dy * dy)) + 2;
    chord_x0[b] = max(0, (int)(c - half)) & ~1;
    chord_x1[b] = min(HALO_W - 1, (int)(c + half)) | 1;
    dmg[b].n = 0;
  }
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
  halo_damage(halo_floor(x0) - 1, halo_floor(y0) - 1, halo_floor(x1) + 2, halo_floor(y1) + 2);
}

void halo_damage_all(void) {
  halo_damage(0, 0, HALO_W - 1, HALO_H - 1);
}

void halo_heavy(void) {
  // Halo's pacing hint. On the HiBy the display backend waits for the previous transfer's
  // end-of-frame interrupt itself; there is no ahead/behind scan mode to switch.
}

// ===========================================================================
// Virtual animation clock (halo_us/halo_ms)
// ===========================================================================
uint32_t halo_us(void) { return (uint32_t)m_clock; }
uint32_t halo_ms(void) { return (uint32_t)(m_clock / 1000ull); }

// ===========================================================================
// Wall clock
// ===========================================================================
int64_t halo_hiby_wall_us(void) {
  // Same raw CLOCK_MONOTONIC microsecond domain as evdev timestamps and touch sample
  // t_us (halo_input_now_us(); honors the input module's host-test fake clock).
  return (int64_t)halo_input_now_us();
}

uint64_t halo_hiby_clock_us(void) { return m_clock; }
int64_t halo_hiby_last_tick_us(void) { return last_tick_us; }

// ===========================================================================
// Commands, log, trace
// ===========================================================================
#define HALO_HIBY_MAX_COMMANDS 96
struct HibyCommand {
  const char *name;
  void (*fn)(const char *args);
};
static HibyCommand g_cmds[HALO_HIBY_MAX_COMMANDS];
static int g_ncmds;

void halo_command(const char *name, void (*fn)(const char *args)) {
  if (!name || !fn) return;
  for (int i = 0; i < g_ncmds; i++) {
    if (!strcmp(g_cmds[i].name, name)) {
      g_cmds[i].fn = fn;
      return;
    }
  }
  if (g_ncmds < HALO_HIBY_MAX_COMMANDS) g_cmds[g_ncmds++] = {name, fn};
}

void halo_logf(const char *fmt, ...) {
  if (halo_quiet) return;
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  fputs(line, stdout);
  if (!strchr(line, '\n')) fflush(stdout);
}

void halo_serial_binary(bool on) { halo_quiet = on; }
void halo_trace_put(uint8_t, uint32_t, uint16_t, uint16_t) {}
void halo_trace_name(uint8_t, const char *, char) {}
void halo_trace_pump(void) {}

// Command FIFO for bring-up tests: set HIBY_CMD_FIFO to a FIFO path; lines are
// "name args", dispatched non-blockingly on each halo_loop().
static void pump_command_fifo(void) {
  static const char *path;
  static bool looked;
  static int fd = -1;
  static char buf[768];
  static size_t len;
  if (!looked) {
    path = getenv("HIBY_CMD_FIFO");
    looked = true;
  }
  if (!path || !*path) return;
  if (fd < 0) {
    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
  }
  for (;;) {
    if (len < sizeof buf - 1) {
      ssize_t n = read(fd, buf + len, sizeof buf - 1 - len);
      if (n > 0) len += (size_t)n;
      else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
      else if (n == 0) break;
      else break;
    }
    char *nl = (char *)memchr(buf, '\n', len);
    if (!nl) {
      if (len >= sizeof buf - 1) len = 0; // overlong line: drop
      break;
    }
    size_t n = (size_t)(nl - buf);
    *nl = 0;
    halo_hiby_command(buf);
    memmove(buf, nl + 1, len - n - 1);
    len -= n + 1;
  }
}

void halo_loop(void) {
  pump_command_fifo();
  halo_trace_pump();
}

int halo_hiby_command(const char *line) {
  if (!line) return 0;
  while (*line == ' ' || *line == '\t') line++;
  char name[32];
  int n = 0;
  while (line[n] && line[n] != ' ' && line[n] != '\t' && line[n] != '\n' && line[n] != '\r' &&
         n < (int)sizeof name - 1)
    name[n] = line[n], n++;
  name[n] = 0;
  const char *args = line + n;
  while (*args == ' ' || *args == '\t') args++;
  char argbuf[256];
  size_t alen = strcspn(args, "\r\n");
  if (alen >= sizeof argbuf) alen = sizeof argbuf - 1;
  memcpy(argbuf, args, alen);
  argbuf[alen] = 0;
  while (alen > 0 && (argbuf[alen - 1] == ' ' || argbuf[alen - 1] == '\t')) argbuf[--alen] = 0;
  args = argbuf;
  for (int i = 0; i < g_ncmds; i++) {
    if (!strcmp(g_cmds[i].name, name)) {
      g_cmds[i].fn(args);
      return 1;
    }
  }
  if (!halo_quiet) printf("unknown command: %s (help — the list)\n", name);
  return 0;
}

static void cmd_pause(const char *) { vt_steps = 0; vt_paused = true; }
static void cmd_resume(const char *) { vt_steps = 0; vt_paused = false; }
static void cmd_step(const char *a) {
  int n = (a && *a) ? atoi(a) : 1;
  if (n < 1) n = 1;
  vt_steps += n;
  vt_paused = true;
}
static void cmd_slow(const char *a) {
  float f = (a && *a) ? (float)atof(a) : 1.0f;
  if (f < 1.0f) f = 1.0f;
  if (f > 100.0f) f = 100.0f;
  slowmo = 1.0f / f;
}
static void cmd_bright(const char *a) { halo_brightness((uint8_t)atoi(a)); }
static void cmd_boot(const char *a) { halo_input_inject_boot(strstr(a, "long") ? 1 : 0); }
static void cmd_pwr(const char *a) { halo_input_inject_pwr(strstr(a, "long") ? 1 : 0); }
static void cmd_redraw(const char *) { halo_damage_all(); }
static void cmd_clock(const char *a) { vt_fixed = (strstr(a, "fixed") != nullptr); }
static void cmd_log(const char *a) { halo_quiet = (strstr(a, "off") != nullptr); }
static void cmd_prof(const char *) {
  hp_on = !hp_on;
  LOG("prof: %s\n", hp_on ? "on" : "off");
}
static void cmd_battery(const char *) {
  HaloBattery b = halo_battery();
  LOG("battery ok=%d present=%d usb=%d chg=%d %d%% %umV vbus=%umV vsys=%umV temp=%d\n",
      (int)b.ok, (int)b.present, (int)b.usb, (int)b.charging, (int)b.percent,
      (unsigned)b.mv, (unsigned)b.vbus_mv, (unsigned)b.vsys_mv, (int)b.temp10);
}
static void cmd_help(const char *) {
  for (int i = 0; i < g_ncmds; i++) printf("%s%s", g_cmds[i].name, i + 1 < g_ncmds ? " " : "\n");
}

static void port_register_commands(void) {
  halo_command("pause", cmd_pause);
  halo_command("resume", cmd_resume);
  halo_command("step", cmd_step);
  halo_command("slow", cmd_slow);
  halo_command("bright", cmd_bright);
  halo_command("boot", cmd_boot);
  halo_command("pwr", cmd_pwr);
  halo_command("redraw", cmd_redraw);
  halo_command("clock", cmd_clock);
  halo_command("log", cmd_log);
  halo_command("prof", cmd_prof);
  halo_command("battery", cmd_battery);
  halo_command("help", cmd_help);
}

// ===========================================================================
// Display state transitions (all calls behind hiby_display.h)
// ===========================================================================
// Called before update, so that the hooks can choose the page of the first frame, and once more
// after it for a page that switched the display itself.
static void sync_display_state(void) {
  const bool on = halo_display_is_on();
  const uint32_t darks = halo_system_dark_count();
  // Dark and lit again within one frame (Power at the very moment of the timeout) counts as both.
  const bool blinked = on && disp_on_seen && darks != darks_seen;
  darks_seen = darks;
  if (on == disp_on_seen && !blinked) return;
  disp_on_seen = on;
  dark_stir_us = halo_hiby_wall_us();
  if (blinked && g_dark_hook) g_dark_hook(halo_system_dark_reason());
  hui_screen(on);
  if (on) {
    // Wake: light returns with the next present; owe both kernel buffers everything.
    hiby_display_sleep(0);
    hiby_display_invalidate();
    halo_damage_all();  // nothing was drawn in the dark
    need_present = true;
    if (g_wake_hook) g_wake_hook();
  } else {
    // Off: backlight 0, presents held back; the panel keeps its GRAM.
    hiby_display_sleep(1);
    if (g_dark_hook) g_dark_hook(halo_system_dark_reason());
  }
}

// ===========================================================================
// Rendering: damage -> band -> draw -> band_out (hiby_display_band)
// ===========================================================================
static int (*g_covers)(void);
static int render_bands(void) {
  const bool clear = !g_covers || !g_covers();
  int bands = 0;
  int pixels = 0;
  for (int b = 0; b < HALO_BANDS; b++) {
    HaloSpans d = dmg[b];
    dmg[b].n = 0;
    halo_spans_sort(d);
    for (int sp = 0; sp < d.n; sp++) {
      int x0 = d.x0[sp] & ~1;
      int x1 = d.x1[sp] | 1;
      if (x0 < chord_x0[b]) x0 = chord_x0[b];
      if (x1 > chord_x1[b]) x1 = chord_x1[b];
      if (x0 > x1) continue;
      const int y = b * HALO_ROWS;
      int rows = HALO_ROWS;
      if (y + rows > HALO_H) rows = HALO_H - y;
      hb = {band_buf, y, rows, x0, x1, 0, HALO_W};
      for (int r = 0; clear && r < rows; r++)
        memset(band_buf + r * HALO_W + x0, 0, (size_t)(x1 - x0 + 1) * 2);
      if (m_draw) m_draw();
      // band_out: display keeps the persistent rotated XRGB8888 shadow and the per-buffer
      // owed-row lists (hiby_display.c). We never touch the framebuffer directly.
      hiby_display_band(y, rows, x0, x1, band_buf, HALO_W);
      bands++;
      pixels += (x1 - x0 + 1) * rows;
    }
  }
  g_stats.spans += (uint32_t)bands;
  g_stats.pixels += (uint32_t)pixels;
  g_last_render_pixels = pixels;
  return bands;
}

// ===========================================================================
// Frame driver
// ===========================================================================
static int64_t tick_quantize(int64_t now_us) {
  int64_t elapsed = now_us - last_tick_us;
  if (elapsed < 0) elapsed = 0;
  int ticks;
  if (vt_fixed) {
    ticks = 1;
  } else {
    ticks = (int)((elapsed + HALO_HIBY_TICK_US / 2) / HALO_HIBY_TICK_US);
    if (ticks < 1) ticks = 1;
    if (ticks > 4) {
      // The dark loop is slow on purpose. Pages move in small steps, but halo_ms() keeps the real time.
      if (halo_display_is_on()) g_stats.long_frames++;
      else if (!vt_paused) m_clock += (uint64_t)(ticks - 4) * HALO_HIBY_TICK_US;
      ticks = 4;
    }
  }
  last_tick_us = now_us;
  g_stats.ticks_hist[ticks]++;
  return ticks;
}

// Screen dark at once as the sign that it worked, then the normal shutdown. SIGTERM from init ends
// this program the usual way, so the engine saves its state.
static void power_off_now(void) {
  halo_system_screen_off();
  LOG("halo: power key held, switching off\n");
#if defined(__mips__)
  if (hui_power_off() < 0) LOG("halo: poweroff failed\n");
#endif
}

int halo_hiby_frame_at(int64_t now_us) {
  if (!m_started) return 0;
  if (now_us <= 0) now_us = halo_hiby_wall_us();

  // Input per-frame timers (stationary repeats, hold timers) use the same wall clock.
  halo_input_frame_tick((uint64_t)now_us);

  // Activity first, so that a touch in the last frame before the timeout keeps the screen on.
  // It counts only while the screen is lit: a key release, a resting finger or a volume press
  // must not light a dark screen. Waking is halo_system_tick's job, from the input wake flags.
  const int prev_power = halo_system_power_state();
  const bool was_dark = prev_power >= HALO_SYSTEM_OFF;
  bool touched = false, keyed = false;
  {
    static HaloInputStats last_is;
    static bool have_last_is;
    HaloInputStats is;
    halo_input_stats(&is);
    if (have_last_is) {
      touched = is.touch_samples != last_is.touch_samples || is.touch_repeats != last_is.touch_repeats;
      keyed = is.key_edges != last_is.key_edges;
    } else {
      have_last_is = true;
    }
    last_is = is;
  }
  if (was_dark) touched = false;  // a dark screen is a lock: a pocket is nobody using the player
  if (touched) halo_system_activity();
  else if (keyed && !was_dark) halo_system_key_activity();
  // Somebody uses the player: restarts the "switch off when idle" timer, also for volume keys in the dark.
  static int64_t told_us;
  if ((touched || keyed) && now_us - told_us > 1000000) { told_us = now_us; hui_activity(); }
  // The tick consumes input wake flags (Power), looks for a cable plugged in while dark, advances the
  // dim/off/standby timers, restores the display on wake, and sets halo_woke().
  const uint8_t woke_bits = halo_system_tick(0);
  if (woke_bits) {
    g_stats.wake_frames++;
    halo_system_activity();
  }
  g_wake_frame = woke_bits != 0;
  // Power click: screen off. The press that woke the screen is never reported as a click.
  // Held: power off.
  const uint8_t pwr = halo_pwr_event();
  if (pwr & HALO_PWR_LONG) power_off_now();
  else if (pwr & HALO_PWR_CLICK) {
    if (!(halo_display_is_on() && g_power_hook && g_power_hook())) halo_system_screen_off();
  }
  // A touch on a dimmed screen only lights it, one on a dark screen does nothing: not a press until
  // the finger lifts. Keys act in both cases.
  if (g_wake_frame || (touched && prev_power == HALO_SYSTEM_DIMMED) ||
      halo_system_power_state() >= HALO_SYSTEM_DIMMED)
    hu_swallow_touch();
  sync_display_state();

  const int ticks = (int)tick_quantize(now_us);
  const float dt = ticks / 60.0f;

  // Finger timestamp for this frame: wall clock, half a ~30 ms touch report in the past.
  hf_finger_t = (uint32_t)(now_us > HALO_HIBY_TOUCH_LOOKBACK_US
                               ? now_us - HALO_HIBY_TOUCH_LOOKBACK_US
                               : 0);

  // Pause / step / slowmo semantics follow halo_web.cpp web_frame().
  const bool frame_new = !vt_paused || vt_steps > 0;
  if (vt_paused && frame_new) vt_steps--;
  if (frame_new) {
    uint64_t step_us = (uint64_t)(dt * 1e6f + 0.5f);
    m_clock += step_us;
    halo_subpixel = false; // every frame anew; whoever needs it sets it in update
    if (m_update) m_update(vt_paused ? (1.0f / 60.0f) : dt * slowmo);
  }

  // A sketch may toggle display on/off or sleep during update; apply before presenting.
  sync_display_state();

  // Render damaged bands into the scratch band and hand each span to the display shadow. In the dark nobody
  // sees it: what was damaged is forgotten, and waking damages everything.
  const bool on = halo_display_is_on();
  int bands = 0;
  if (on) bands = render_bands();
  else
    for (HaloSpans &d : dmg) d.n = 0;

  bool presented = false;
  // The call itself is made every frame: it returns at once when nothing is owed, and it is what
  // retries a failed frame, puts the light back on after a wake and repairs the screen after SIGCONT.
  if (on) hiby_display_present();
  if (on && (bands > 0 || need_present)) {
    need_present = false;
    presented = true;
    g_stats.presents++;
  }

  // Sketch loop hook + Halo port loop (commands/trace).
  if (m_loop_hook) m_loop_hook();
  halo_loop();

  g_stats.frames++;
  if (bands > 0)
    g_stats.dirty_frames++;
  else
    g_stats.clean_frames++;
  (void)presented;
  return bands;
}

int halo_hiby_frame(void) {
  return halo_hiby_frame_at(halo_hiby_wall_us());
}

// ===========================================================================
// Lifecycle
// ===========================================================================
static bool backend_init(const HaloConfig &cfg) {
  if (g_hw_ready) return true;
  if (hiby_display_init() != 0) {
    LOG("halo: hiby_display_init failed\n");
    return false;
  }
  halo_system_set_default_brightness(cfg.brightness);
  if (halo_system_init() != 0) {
    LOG("halo: halo_system_init failed\n");
    return false;
  }
  if (halo_input_init(cfg.touch ? 1 : 0) != 0) {
    LOG("halo: halo_input_init failed (touch requested=%d)\n", cfg.touch ? 1 : 0);
    return false;
  }
  disp_on_seen = halo_display_is_on();
  darks_seen = halo_system_dark_count();
  if (!disp_on_seen) hiby_display_sleep(1);
  need_present = true;
  g_hw_ready = true;
  return true;
}

bool halo_begin(HaloUpdate update, HaloDraw draw, const HaloConfig &cfg) {
  if (m_started) return true;
  m_cfg = cfg;
  m_update = update;
  m_draw = draw;
  if (!backend_init(cfg)) return false;

  memset(dmg, 0, sizeof dmg);
  chords();
  m_clock = 0;
  vt_paused = false;
  vt_steps = 0;
  slowmo = 1.0f;
  vt_fixed = false;
  wake_deadline_us = 0;
  memset(&g_stats, 0, sizeof g_stats);
  g_last_render_pixels = 0;
  last_tick_us = halo_hiby_wall_us();

  hu_begin();
  port_register_commands();
  halo_damage_all();

  m_started = true;
  disp_on_seen = halo_display_is_on();
  darks_seen = halo_system_dark_count();
  need_present = true;
  LOG("halo: started on hiby r3pro (%s)\n", cfg.name ? cfg.name : "?");
  return true;
}

// App callbacks for the music UI (ui/halo_music_ui.cpp). The UI's update calls
// halo_finger_update() itself (per halo_music_ui.h contract), so we do NOT call it here.
static void app_update(float dt) {
  uint8_t keys = halo_hiby_key_take();
  // The Power press that lights the screen is not a key for the page; the others always act.
  if (g_wake_frame || !halo_display_is_on()) keys &= (uint8_t)~HALO_HIBY_KEY_POWER;
  if (keys) halo_music_ui_key(keys);
  halo_music_ui_tick(dt);
}
static void app_draw(void) { halo_music_ui_draw(); }
static void app_loop(void) { halo_music_ui_loop(); }

int halo_hiby_setup_app(void) {
  if (m_started) return 0;
  HaloConfig cfg;
  cfg.name = HALO_HIBY_APP_NAME;
  cfg.brightness = 180;
  cfg.touch = true;
  cfg.two_cores = false;
  cfg.report_ms = 0;

  if (!backend_init(cfg)) return 1;
  halo_fallback_init();
  halo_music_ui_setup();
  if (!halo_begin(app_update, app_draw, cfg)) return 2;
  m_loop_hook = app_loop;
  return 0;
}

int halo_hiby_setup(void) { return halo_hiby_setup_app(); }

void halo_hiby_quit(void) { m_quit = true; }
int halo_hiby_should_quit(void) { return m_quit ? 1 : 0; }

void halo_hiby_shutdown(void) {
  m_started = false;
  if (g_hw_ready) {
    halo_input_shutdown();
    halo_system_shutdown();
    g_hw_ready = false;
  }
  m_loop_hook = nullptr;
}

static volatile sig_atomic_t g_signal_quit;
static void on_quit_signal(int) { g_signal_quit = 1; }

static void sleep_us(int64_t us) {
  if (us <= 0) return;
  struct timespec ts;
  ts.tv_sec = (time_t)(us / 1000000);
  ts.tv_nsec = (long)((us % 1000000) * 1000);
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    if (m_quit || g_signal_quit) break;
  }
}

// Waits in the dark. The input thread ends the wait when a key has passed the debounce, so the next frame sees it.
static void dark_wait(int64_t us) {
  if (halo_input_wait((int)((us + 999) / 1000))) dark_stir_us = halo_hiby_wall_us();
}

// How long the device has slept since it started: one clock goes on in sleep, the other stands still.
static int64_t away_now(void) {
#ifdef CLOCK_BOOTTIME
  struct timespec b, m;
  if (clock_gettime(CLOCK_MONOTONIC, &m) == 0 && clock_gettime(CLOCK_BOOTTIME, &b) == 0)
    return (int64_t)(b.tv_sec - m.tv_sec) * 1000000 + (b.tv_nsec - m.tv_nsec) / 1000 + away_fake_us;
#endif
  return away_fake_us;
}
void halo_hiby_pretend_slept(uint32_t ms) { away_fake_us += (int64_t)ms * 1000; }

// After a real sleep. A cable that woke it is asked for at once, so it is not taken for a press of Power.
// A short press of Power may wake the device and leave no key event, so the screen is lit here if nothing
// has lit it after 300 ms. Earlier a late event of that press would count as a click
// and switch the screen off again.
// The kernel drives the panel's reset pin low in sleep, and its watchdog starts the panel anew within
// about a second (both read in the kernel, not seen): what was sent before that is lost, so send it twice.
static void after_sleep(int64_t now) {
  const int64_t away = away_now();
  if (away - away_us > 500000) {
    LOG("halo: slept %d s\n", (int)((away - away_us) / 1000000));
    away_light_us = now + 300000;
    away_redraw_us = now + 1500000;
    dark_stir_us = now;
    halo_system_after_sleep();
  }
  away_us = away;
  if (away_light_us && now >= away_light_us) {
    away_light_us = 0;
    if (!halo_display_is_on() && !halo_system_cable_came()) halo_input_inject_pwr(0);
  }
  if (away_redraw_us && now >= away_redraw_us) {
    away_redraw_us = 0;
    if (halo_display_is_on()) hiby_display_invalidate();  // the next present sends it all
  }
}

int halo_hiby_run(void) {
  if (!m_started) return 1;
  struct sigaction sa = {};
  sa.sa_handler = on_quit_signal;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  struct sigaction old_int, old_term;
  sigaction(SIGINT, &sa, &old_int);
  sigaction(SIGTERM, &sa, &old_term);

  away_us = away_now();
  away_light_us = away_redraw_us = 0;
  int grace = 2; // keep the panel-paced loop for a couple of frames after motion stops
  while (!m_quit && !g_signal_quit && m_started) {
    const int64_t t0 = halo_hiby_wall_us();
    after_sleep(t0);
    const int bands = halo_hiby_frame_at(t0);
    const int64_t t1 = halo_hiby_wall_us();

    bool moving = (bands > 0) || halo_finger.down;
    if (moving) grace = 2;
    else if (grace > 0) grace--;

    if (moving && halo_display_is_on()) {
      // Motion: the display present path blocks on GET/end-of-frame and paces us (~59-60 fps).
      // If a present returned immediately (host stub, or a fast partial frame) cap at 60 Hz so
      // the wall-derived time step stays exact (one 1/60 s tick per frame).
      int64_t now = halo_hiby_wall_us();
      const int64_t next_tick = last_tick_us + HALO_HIBY_TICK_US;
      if (now + 500 < next_tick) {
        sleep_us(next_tick - now);
      } else if (t1 - t0 < 1000) {
        // Behind or non-blocking present: avoid a pure busy spin by yielding briefly.
        sleep_us(1000);
      }
    } else {
      // Idle / screen off / pretend sleep: wake at most every idle interval. No GET, no START.
      uint32_t ms = g_idle_ms;
      const bool dark = !halo_display_is_on() || halo_asleep();
      if (dark) {
        if (halo_hiby_keys_down()) dark_stir_us = t1;
        const uint32_t least = t1 - dark_stir_us < DARK_BUSY_US ? DARK_BUSY_MS : DARK_MS;
        if (ms < least) ms = least;
      }
      if (ms == 0) {
        if (!m_quit && !g_signal_quit) sleep_us(1000);
        continue;
      }
      int64_t now = halo_hiby_wall_us();
      int64_t until = now + (int64_t)ms * 1000;
      if (wake_deadline_us && m_clock < wake_deadline_us) {
        // Approximate the animation deadline in wall time; tick soon enough to reach it.
        uint64_t due_us = wake_deadline_us - m_clock;
        int64_t anim_wall = now + (int64_t)(due_us > (uint64_t)ms * 1000 ? (uint64_t)ms * 1000 : due_us);
        if (anim_wall < until) until = anim_wall;
      }
      if (until > now) dark ? dark_wait(until - now) : sleep_us(until - now);
    }
  }

  sigaction(SIGINT, &old_int, nullptr);
  sigaction(SIGTERM, &old_term, nullptr);
  return (m_quit || g_signal_quit) ? 0 : 1;
}

int halo_hiby_main(void) {
  int rc = halo_hiby_setup_app();
  if (rc != 0) return rc;
  rc = halo_hiby_run();
  halo_hiby_shutdown();
  return rc;
}

// ===========================================================================
// Public helpers (halo_hiby.h)
// ===========================================================================
void halo_hiby_get_stats(struct HaloHibyStats *out) {
  if (out) *out = g_stats;
}

void halo_hiby_reset_stats(void) { memset(&g_stats, 0, sizeof g_stats); }

void halo_hiby_set_idle_ms(uint32_t ms) { g_idle_ms = ms; }
void halo_hiby_set_wake_hook(void (*fn)(void)) { g_wake_hook = fn; }
void halo_hiby_set_dark_hook(void (*fn)(int reason)) { g_dark_hook = fn; }
void halo_hiby_set_power_hook(bool (*fn)(void)) { g_power_hook = fn; }
void halo_hiby_set_cover_check(int (*fn)(void)) { g_covers = fn; }

void halo_hiby_wake_at_us(uint64_t anim_us) { wake_deadline_us = anim_us; }

void halo_hiby_wake_in_ms(uint32_t ms) {
  wake_deadline_us = ms ? m_clock + (uint64_t)ms * 1000ull : 0;
}

// ===========================================================================
// Optional board APIs — honest weak stubs, overridden by any real implementation
// ===========================================================================
// Audio: the music UI uses fake playback state for this milestone; a real ALSA backend
// (if linked elsewhere) overrides these strong. Never report success without a real sink.
__attribute__((weak)) bool halo_audio_begin(HaloAudioFill, int) { return false; }
static int g_stub_audio_volume = 60;
__attribute__((weak)) void halo_audio_volume(int v) {
  if (v < 0) v = 0;
  if (v > 100) v = 100;
  g_stub_audio_volume = v;
}
__attribute__((weak)) int halo_audio_get_volume(void) { return g_stub_audio_volume; }

__attribute__((weak)) int halo_mic_begin(int) { return 0; }
__attribute__((weak)) int halo_mic_read(int16_t *, int) { return 0; }
__attribute__((weak)) float halo_mic_db(void) { return -90.0f; }
__attribute__((weak)) void halo_mic_db2(float &a, float &b) { a = b = -90.0f; }
__attribute__((weak)) void halo_mic_end(void) {}

__attribute__((weak)) HaloI2c halo_i2c(uint8_t) { return nullptr; }
__attribute__((weak)) bool halo_i2c_write(HaloI2c, uint8_t, uint8_t) { return false; }
__attribute__((weak)) bool halo_i2c_read(HaloI2c, uint8_t, uint8_t *, int) { return false; }

__attribute__((weak)) bool halo_motion_begin(int) { return false; }
__attribute__((weak)) bool halo_steps_begin(void) { return false; }
__attribute__((weak)) uint32_t halo_steps(void) { return 0; }
__attribute__((weak)) uint32_t halo_motion_count(void) { return 0; }
__attribute__((weak)) bool halo_imu_begin(void) { return false; }
__attribute__((weak)) bool halo_imu_read(HaloImu &) { return false; }
__attribute__((weak)) void halo_imu_end(void) {}

// Weak fallbacks for the system ABI if halo_system.cpp is not linked (host-only compile).
// On a normal build halo_system.cpp provides strong definitions of all of these.
static bool g_fb_disp_on = true;
static uint8_t g_fb_bright = 180;
__attribute__((weak)) void halo_brightness(uint8_t level) { g_fb_bright = level; }
__attribute__((weak)) void halo_display_on(bool on) { g_fb_disp_on = on; }
__attribute__((weak)) bool halo_display_is_on(void) { return g_fb_disp_on; }
__attribute__((weak)) HaloBattery halo_battery(void) {
  HaloBattery b = {};
  b.percent = -1;
  return b;
}

// ===========================================================================
// main (mips binary + host build); hosttest may link with -DHALO_HIBY_NO_MAIN
// ===========================================================================
#ifndef HALO_HIBY_NO_MAIN
int main(int argc, char **argv) {
  (void)argc;
  (void)argv;
  return halo_hiby_main();
}
#endif
