/* HiBy R3 Pro input implementation: evdev GT9XX touch + gpio-keys/adc_key.
 *
 * Owned by halo-input (item 3). See app/halo/port/halo_input.h for the contract and
 * app/halo/port/reports/halo-input.md for the evidence, tests and device notes.
 *
 * Hard rules honoured here:
 *  - Static/host only in this repo. No device I/O at build time. On non-Linux hosts the
 *    /dev/input scan is compiled out; synthetic injection hooks exercise the same parser.
 *  - evdev records are 16 bytes on this toolchain (measured; PORT-SPEC 3.4 correction):
 *    HaloInputEvent { int32_t sec, usec; uint16_t type, code; int32_t value; }.
 *    Never libc struct input_event.
 *  - GT9XX touch is single contact: BTN_TOUCH + ABS_MT_POSITION_X/Y + SYN_MT_REPORT +
 *    SYN_REPORT. gslx680/ft6x06 variants: ABS_X/ABS_Y + BTN_TOUCH. Frames with >=2 contacts
 *    are dropped (the kernel GT9XX driver drops them too, including their release).
 *  - Touch raw coordinates are upright on the device (measured): pixels are rotated 180 degrees on
 *    output, touch is not. HIBY_TOUCH_FLIP defaults to 0 = raw pass-through; the optional 180-degree
 *    flip (logical x = clamp(359 - rawx, 0, 359), y = clamp(479 - rawy, 0, 479)) is opt-in legacy/debug
 *    only (-DHIBY_TOUCH_FLIP=1 or halo_input_set_touch_flip(1)).
 *  - A tap whose down and up both land between two halo_touch_samples() calls is never
 *    collapsed: the ring is frozen on lift and served once, then the next call returns 0.
 *  - Every press and release of every key is processed; adc_key edges are kernel-debounced
 *    and accepted immediately, gpio-keys gets a 20 ms stable filter of our own.
 *  - Input emits intents only (key bitmask / Halo boot/pwr flags); it never writes the mixer,
 *    backlight or display.
 */

#include "halo_input.h"

#include <Halo.h>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(__linux__)
#include <linux/input.h>
#include <sys/ioctl.h>
#endif /* __linux__ */

/* Compile-time safety check for the on-device record layout (16 bytes, PORT-SPEC 3.4). */
static_assert(sizeof(HaloInputEvent) == 16, "evdev record must be 16 bytes on this toolchain");

#ifndef HIBY_TOUCH_FLIP
#define HIBY_TOUCH_FLIP 0  // the owner confirmed on the device: raw touch is already upright, only pixels are rotated
#endif

/* Default stale-touch timeout. 0 = OFF, per RENDERING-PRINCIPLES 7: GT911 may only report on
 * change, so a stuck-finger timeout would also lift a finger held still and break long press.
 * Define -DHALO_INPUT_STALE_TIMEOUT_DEFAULT_US=150000 only after measuring on the device. */
#ifndef HALO_INPUT_STALE_TIMEOUT_DEFAULT_US
#define HALO_INPUT_STALE_TIMEOUT_DEFAULT_US 0
#endif

namespace {

constexpr int kRingSize = 8;             /* HIST in ports/esp32_common/halo_touch_ring.h */
constexpr uint32_t kRepeatGapUs = 50000; /* web parity: once newest sample is > 50 ms old */
constexpr uint32_t kRepeatStepUs = 10000;
constexpr int kRepeatMaxPerTick = 3;
constexpr uint32_t kDupGapUs = 5000;     /* merge identical samples closer than 5 ms */
constexpr uint32_t kDefaultGpioDebounceUs = 20000;
constexpr uint32_t kPwrLongUs = 1500000; /* HALO_PWR_LONG while held 1.5 s (PORT-SPEC 3.5) */
constexpr int kKeySlots = 6;

struct TouchDev {
  int fd;
  /* Frame parser (stateful across SYN_REPORT, input core only sends changes). */
  bool btn_seen, btn_down;
  bool tid_seen, tid_down;
  bool have_x, have_y;
  int rawx, rawy;
  int mt_reports;
  /* Ring of logical Halo samples, newest first. */
  HaloTouchSample ring[kRingSize];
  int ring_n;
  bool down;
  bool lift_pending, lift_served; /* frozen-on-lift: served once, then cleared */
  uint64_t last_report_us;
  /* Byte carry for partial evdev read. */
  uint8_t carry[32];
  size_t carry_n;
};

struct RawFd {
  int fd;
  uint8_t carry[32];
  size_t carry_n;
};

struct KeySlot {
  uint16_t code;
  uint8_t bit;
  bool gpio;         /* true: 20 ms stable filter; false: adc_key, kernel-debounced */
  bool raw_down;     /* last raw evdev state */
  uint64_t raw_since;/* when raw_down last changed */
  bool stable_down;  /* committed (debounced) state */
  uint64_t press_us; /* committed press time */
  bool long_sent;    /* HALO_PWR_LONG / halo_boot_long fired for this press */
  bool suppress;     /* no click/long until release: the waking Power press, or a key ignored in the dark */
};

struct State {
  bool inited;
};

}  // namespace

/* All mutable state is protected by g_mu. */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static State g_state;

static TouchDev g_touch = [] {
  TouchDev t{};
  t.fd = -1;
  return t;
}();
static RawFd g_adc = [] {
  RawFd f{};
  f.fd = -1;
  return f;
}();
static RawFd g_gpio = [] {
  RawFd f{};
  f.fd = -1;
  return f;
}();

static KeySlot g_keys[kKeySlots] = {
    {KEY_POWER, HALO_HIBY_KEY_POWER, true, false, 0, false, 0, false, false},
    {KEY_PREVIOUSSONG, HALO_HIBY_KEY_PREV, true, false, 0, false, 0, false, false},
    {KEY_PLAYPAUSE, HALO_HIBY_KEY_PLAYPAUSE, false, false, 0, false, 0, false, false},
    {KEY_NEXTSONG, HALO_HIBY_KEY_NEXT, false, false, 0, false, 0, false, false},
    {KEY_VOLUMEUP, HALO_HIBY_KEY_VOLUP, false, false, 0, false, 0, false, false},
    {KEY_VOLUMEDOWN, HALO_HIBY_KEY_VOLDOWN, false, false, 0, false, 0, false, false},
};
static_assert(kKeySlots == 6, "key table size");

static uint8_t g_key_edges;        /* pressed-edge bits since last halo_hiby_key_take() */
static uint8_t g_key_held;         /* currently held bits */
static bool g_boot_click_pending;
static bool g_boot_long_pending;
static uint8_t g_pwr_pending;      /* HALO_PWR_CLICK | HALO_PWR_LONG */
static uint8_t g_wake_pending;     /* HALO_WAKE_* latched while asleep */
static bool g_asleep;
static bool g_keys_screen_off = true; /* the owner's setting: outlives init and shutdown */

static uint32_t g_gpio_debounce_us = kDefaultGpioDebounceUs;
static uint32_t g_stale_timeout_us = HALO_INPUT_STALE_TIMEOUT_DEFAULT_US; /* OFF by default */
static int g_touch_flip = HIBY_TOUCH_FLIP;

static HaloInputStats g_stats;
static HaloInputInfo g_info = {-1, -1, -1, 0, 0, {0}, {0}};

/* Thread. */
static pthread_t g_thread;
static bool g_thread_running;
static volatile int g_thread_stop;

/* Ends halo_input_wait() of the frame loop. Made once and kept: the input thread may write at any time.
 * g_told: a byte is in the pipe already, more would only cost system calls. */
static int g_tell[2] = {-1, -1};
static bool g_told;

/* Host-test clock override. */
static volatile int g_fake_clock;
static uint64_t g_fake_now;

/* ------------------------------------------------------------------------- */
/* Clock                                                                      */
/* ------------------------------------------------------------------------- */
static uint64_t mono_now_us(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
  return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)(ts.tv_nsec / 1000);
}

uint64_t halo_input_now_us(void) { return g_fake_clock ? g_fake_now : mono_now_us(); }

void halo_input_set_now_us(uint64_t t_us) {
  g_fake_now = t_us;
  g_fake_clock = 1;
}

void halo_input_clear_now(void) { g_fake_clock = 0; }

void halo_input_advance_us(uint64_t dt_us) {
  if (!g_fake_clock) {
    g_fake_now = mono_now_us();
    g_fake_clock = 1;
  }
  g_fake_now += dt_us;
}

/* ------------------------------------------------------------------------- */
/* Touch ring helpers (all called with g_mu held)                             */
/* ------------------------------------------------------------------------- */
static int map_x_locked(int raw) {
  int v;
  if (g_touch_flip) {
    v = (HALO_W - 1) - raw;
  } else {
    v = raw;
  }
  if (v < 0) v = 0;
  if (v > HALO_W - 1) v = HALO_W - 1;
  return v;
}

static int map_y_locked(int raw) {
  int v;
  if (g_touch_flip) {
    v = (HALO_H - 1) - raw;
  } else {
    v = raw;
  }
  if (v < 0) v = 0;
  if (v > HALO_H - 1) v = HALO_H - 1;
  return v;
}

static void touch_push_locked(int x, int y, uint32_t t, bool real_report) {
  if (x < 0) x = 0;
  if (x > HALO_W - 1) x = HALO_W - 1;
  if (y < 0) y = 0;
  if (y > HALO_H - 1) y = HALO_H - 1;

  if (g_touch.ring_n > 0) {
    /* Never go back in time: velocity math divides by timestamp deltas. */
    if ((int32_t)(t - g_touch.ring[0].t_us) <= 0) t = g_touch.ring[0].t_us + 1u;
    if (g_touch.ring[0].x == x && g_touch.ring[0].y == y &&
        (uint32_t)(t - g_touch.ring[0].t_us) < kDupGapUs) {
      /* Duplicate identical report within 5 ms: replace the newest, do not add a sample. */
      g_touch.ring[0].t_us = t;
      if (real_report) {
        g_touch.last_report_us = t;
        g_stats.touch_samples++;
      }
      return;
    }
  }
  const int lim = g_touch.ring_n < kRingSize ? g_touch.ring_n : kRingSize - 1;
  for (int i = lim; i > 0; i--) g_touch.ring[i] = g_touch.ring[i - 1];
  g_touch.ring[0].x = (int16_t)x;
  g_touch.ring[0].y = (int16_t)y;
  g_touch.ring[0].t_us = t;
  if (g_touch.ring_n < kRingSize) g_touch.ring_n++;
  if (real_report) {
    g_touch.last_report_us = t;
    g_stats.touch_samples++;
  }
}

static void touch_lift_locked(void) {
  if (!g_touch.down && !g_touch.lift_pending) {
    /* Release with no active gesture: nothing to report. */
    if (g_touch.ring_n > 0) {
      g_touch.ring_n = 0;
      g_touch.lift_pending = false;
      g_touch.lift_served = false;
    }
    return;
  }
  g_touch.down = false;
  g_stats.touch_lifts++;
  if (g_touch.ring_n > 0) {
    /* Freeze: served once to the frame loop, then cleared. Never collapse a tap. */
    g_touch.lift_pending = true;
    g_touch.lift_served = false;
  } else {
    g_touch.lift_pending = false;
    g_touch.lift_served = false;
  }
}

/* ------------------------------------------------------------------------- */
/* Touch parser (g_mu held)                                                   */
/* ------------------------------------------------------------------------- */
static void touch_begin_frame_locked(void) {
  /* A new down cancels a not-yet-served lift freeze: the newer gesture wins. */
  if (g_touch.lift_pending) {
    g_touch.lift_pending = false;
    g_touch.lift_served = false;
    g_touch.ring_n = 0;
  }
  if (!g_touch.down) {
    g_touch.down = true;
    if (g_asleep) {
      if (!g_wake_pending) g_wake_pending = HALO_WAKE_TOUCH; /* a value, not a bit: Power wins */
      g_stats.wake_events++;
    }
  }
}

static void touch_commit_frame_locked(uint64_t t_us) {
  g_stats.touch_frames++;

  bool active;
  if (g_touch.btn_seen) {
    active = g_touch.btn_down;
    if (g_touch.tid_seen && !g_touch.tid_down) active = false;
  } else {
    active = g_touch.tid_seen ? g_touch.tid_down : false;
  }

  const bool multi = g_touch.mt_reports > 1;
  g_touch.mt_reports = 0;
  if (multi) {
    /* GT911/GT9XX kernel drops frames with >=2 contacts entirely, including release.
     * We do the same; the stale watchdog (when enabled) or a later 0/1-contact frame
     * recovers a dropped lift. */
    g_stats.touch_dropped_multi++;
    return;
  }

  if (active) {
    if (g_touch.have_x && g_touch.have_y) {
      const int lx = map_x_locked(g_touch.rawx);
      const int ly = map_y_locked(g_touch.rawy);
      touch_begin_frame_locked();
      touch_push_locked(lx, ly, (uint32_t)t_us, true);
    }
  } else {
    touch_lift_locked();
  }
}

static void touch_event_locked(uint16_t type, uint16_t code, int32_t value, uint64_t t_us) {
  switch (type) {
    case EV_KEY:
      if (code == BTN_TOUCH) {
        g_touch.btn_seen = true;
        g_touch.btn_down = value != 0;
      }
      /* Other EV_KEY codes (KEY_MENU/HOME/BACK virtual keys) are ignored. */
      break;
    case EV_ABS:
      switch (code) {
        case ABS_MT_POSITION_X:
        case ABS_X:
          g_touch.rawx = value;
          g_touch.have_x = true;
          break;
        case ABS_MT_POSITION_Y:
        case ABS_Y:
          g_touch.rawy = value;
          g_touch.have_y = true;
          break;
        case ABS_MT_TRACKING_ID:
          g_touch.tid_seen = true;
          g_touch.tid_down = value >= 0;
          break;
        /* ABS_MT_SLOT, ABS_MT_TOUCH_MAJOR, ABS_MT_WIDTH_MAJOR, ABS_PRESSURE:
         * single-contact only; ignored. */
        default:
          break;
      }
      break;
    case EV_SYN:
      if (code == SYN_MT_REPORT) {
        g_touch.mt_reports++;
      } else if (code == SYN_REPORT) {
        touch_commit_frame_locked(t_us);
      } else if (code == SYN_DROPPED) {
        /* Kernel dropped events (queue overflow): resynchronise the parser. */
        g_touch.btn_seen = g_touch.btn_down = false;
        g_touch.tid_seen = g_touch.tid_down = false;
        g_touch.have_x = g_touch.have_y = false;
        g_touch.mt_reports = 0;
      }
      break;
    default:
      break;
  }
}

/* ------------------------------------------------------------------------- */
/* Keys (g_mu held)                                                           */
/* ------------------------------------------------------------------------- */
static int key_index(uint16_t code) {
  switch (code) {
    case KEY_POWER:
      return 0;
    case KEY_PREVIOUSSONG:
      return 1;
    case KEY_PLAYPAUSE:
      return 2;
    case KEY_NEXTSONG:
      return 3;
    case KEY_VOLUMEUP:
      return 4;
    case KEY_VOLUMEDOWN:
      return 5;
    default:
      return -1;
  }
}

/* g_mu held. Something is ready for the frame loop. */
static void tell_locked(void) {
  const char c = 1;
  if (g_tell[1] >= 0 && !g_told) g_told = write(g_tell[1], &c, 1) == 1;
}

static void key_commit_locked(int idx, bool pressed, uint64_t t_us) {
  KeySlot &k = g_keys[idx];
  if (pressed == k.stable_down) return;
  k.stable_down = pressed;
  const bool power = k.code == KEY_POWER;
  /* Keys with Screen Off is off: this press does not exist, nor does its release. */
  if (!power && (pressed ? g_asleep && !g_keys_screen_off : k.suppress)) {
    k.suppress = pressed;
    return;
  }
  g_stats.key_edges++;

  if (pressed) {
    k.press_us = t_us;
    k.long_sent = false;
    k.suppress = false; /* fresh press */
    g_key_held = (uint8_t)(g_key_held | k.bit);
    if (power) {
      /* Power is the suspend wake source (k14: GPIO63/KEY_POWER wakeup=1). The press that
       * wakes is not a click: a click turns the screen off. */
      if (g_asleep) {
        g_wake_pending = HALO_WAKE_PWR;
        g_pwr_pending &= (uint8_t)~HALO_PWR_CLICK;  // an unread click from before would switch it off again
        g_stats.wake_events++;
        k.suppress = true;
      }
    } else if (k.code == KEY_PREVIOUSSONG) {
      /* Previous is also Halo BOOT. Click fires on press; long at HALO_BOOT_LONG_MS. */
      /* With the screen off it is a media key like Play and Next: it acts and does not wake. */
      if (!g_asleep) g_boot_click_pending = true;
    }
    g_key_edges = (uint8_t)(g_key_edges | k.bit);
  } else {
    g_key_held = (uint8_t)(g_key_held & (uint8_t)~k.bit);
    /* A hold that reached its long threshold between timer ticks still counts as long. */
    if (!k.long_sent) {
      uint64_t limit = 0;
      if (k.code == KEY_POWER) limit = kPwrLongUs;
      else if (k.code == KEY_PREVIOUSSONG && !k.suppress)
        limit = (uint64_t)HALO_BOOT_LONG_MS * 1000ull;
      if (limit > 0 && t_us >= k.press_us && t_us - k.press_us >= limit) {
        k.long_sent = true;
        if (k.code == KEY_POWER) g_pwr_pending |= HALO_PWR_LONG;
        else g_boot_long_pending = true;
      }
    }
    if (k.code == KEY_POWER) {
      if (!k.long_sent && !k.suppress) g_pwr_pending |= HALO_PWR_CLICK;
    }
    k.suppress = false; /* release ends the waking-press suppression */
  }
  tell_locked();
}

static void key_raw_locked(uint16_t code, int value, uint64_t t_us) {
  if (value == 2) return; /* autorepeat: both drivers are edge-only, ignore anyway */
  const int idx = key_index(code);
  if (idx < 0) return;
  KeySlot &k = g_keys[idx];
  const bool v = value != 0;
  const bool use_debounce = k.gpio && g_gpio_debounce_us > 0;
  if (use_debounce) {
    if (v == k.raw_down) return; /* unchanged */
    k.raw_down = v;
    k.raw_since = t_us;
    return; /* committed by key_timers_locked once stable */
  }
  k.raw_down = v;
  k.raw_since = t_us;
  key_commit_locked(idx, v, t_us);
}

static void key_timers_locked(uint64_t now) {
  /* gpio-keys stable filter commits. */
  for (int i = 0; i < kKeySlots; i++) {
    KeySlot &k = g_keys[i];
    if (k.gpio && g_gpio_debounce_us > 0 && k.raw_down != k.stable_down) {
      if (now >= k.raw_since && now - k.raw_since >= (uint64_t)g_gpio_debounce_us) {
        key_commit_locked(i, k.raw_down, k.raw_since);
      }
    }
  }
  /* Power long press: HALO_PWR_LONG while still held at 1.5 s. */
  {
    KeySlot &pw = g_keys[0];
    if (pw.code == KEY_POWER && pw.stable_down && !pw.long_sent && now >= pw.press_us &&
        now - pw.press_us >= (uint64_t)kPwrLongUs) {
      pw.long_sent = true;
      g_pwr_pending |= HALO_PWR_LONG;
      tell_locked();
    }
  }
  /* Previous / Halo BOOT long press at HALO_BOOT_LONG_MS (1000 ms). */
  {
    KeySlot &bt = g_keys[1];
    if (bt.code == KEY_PREVIOUSSONG && bt.stable_down && !bt.long_sent && !bt.suppress &&
        now >= bt.press_us && now - bt.press_us >= (uint64_t)HALO_BOOT_LONG_MS * 1000ull) {
      bt.long_sent = true;
      g_boot_long_pending = true;
      tell_locked();
    }
  }
}

/* ------------------------------------------------------------------------- */
/* Timers / specifics (g_mu held)                                             */
/* ------------------------------------------------------------------------- */
static void touch_timers_locked(uint64_t now) {
  /* Stale-touch watchdog: OFF by default (RENDERING-PRINCIPLES 7: a still finger on GT911 may
   * stop reporting; a timeout would break long press). Opt-in after device measurement. */
  if (g_stale_timeout_us > 0 && g_touch.down && g_touch.last_report_us > 0 &&
      now >= g_touch.last_report_us && now - g_touch.last_report_us >= (uint64_t)g_stale_timeout_us) {
    g_stats.touch_timeouts++;
    touch_lift_locked();
    return;
  }
  /* Stationary repeats (web parity): push up to 3 repeats stamped +10 ms once the newest
   * sample is >50 ms old, so velocity decays to 0 and the hold filter sees 'still'. */
  if (g_touch.down && !g_touch.lift_pending && g_touch.ring_n > 0) {
    for (int i = 0; i < kRepeatMaxPerTick; i++) {
      const int32_t gap = (int32_t)((uint32_t)now - g_touch.ring[0].t_us);
      if (gap <= (int32_t)kRepeatGapUs) break;
      touch_push_locked(g_touch.ring[0].x, g_touch.ring[0].y, g_touch.ring[0].t_us + kRepeatStepUs, false);
      g_stats.touch_repeats++;
    }
  }
}

static void run_timers_locked(uint64_t now) {
  key_timers_locked(now);
  touch_timers_locked(now);
}

/* Earliest pending timer deadline as a delay from now (us), or UINT64_MAX if none. */
static uint64_t next_delay_us_locked(uint64_t now) {
  uint64_t best = ~(uint64_t)0;
  for (int i = 0; i < kKeySlots; i++) {
    const KeySlot &k = g_keys[i];
    if (k.gpio && g_gpio_debounce_us > 0 && k.raw_down != k.stable_down) {
      if (now >= k.raw_since) {
        const uint64_t el = now - k.raw_since;
        const uint64_t rem = el >= (uint64_t)g_gpio_debounce_us ? 0 : (uint64_t)g_gpio_debounce_us - el;
        if (rem < best) best = rem;
      }
    }
    if (k.stable_down && !k.long_sent) {
      uint64_t limit = 0;
      if (k.code == KEY_POWER) limit = kPwrLongUs;
      else if (k.code == KEY_PREVIOUSSONG && !k.suppress) limit = (uint64_t)HALO_BOOT_LONG_MS * 1000ull;
      if (limit > 0) {
        if (now >= k.press_us) {
          const uint64_t el = now - k.press_us;
          const uint64_t rem = el >= limit ? 0 : limit - el;
          if (rem < best) best = rem;
        }
      }
    }
  }
  if (g_stale_timeout_us > 0 && g_touch.down && g_touch.last_report_us > 0) {
    const uint64_t limit = g_stale_timeout_us;
    if (now >= g_touch.last_report_us) {
      const uint64_t el = now - g_touch.last_report_us;
      const uint64_t rem = el >= limit ? 0 : limit - el;
      if (rem < best) best = rem;
    }
  }
  if (g_touch.down && !g_touch.lift_pending && g_touch.ring_n > 0) {
    const int32_t gap = (int32_t)((uint32_t)now - g_touch.ring[0].t_us);
    if (gap > (int32_t)kRepeatGapUs) {
      best = 0;
    } else {
      const uint64_t rem = (uint64_t)((int32_t)kRepeatGapUs + 1 - gap);
      if (rem < best) best = rem;
    }
  }
  return best;
}

/* ------------------------------------------------------------------------- */
/* Event dispatch                                                             */
/* ------------------------------------------------------------------------- */
static void process_event_locked(int dev, uint16_t type, uint16_t code, int32_t value, uint64_t t_us) {
  g_stats.raw_events++;
  if (dev == HALO_INPUT_TOUCH) {
    touch_event_locked(type, code, value, t_us);
  } else if (dev == HALO_INPUT_ADC_KEY || dev == HALO_INPUT_GPIO_KEY) {
    if (type == EV_KEY) key_raw_locked(code, value, t_us);
  }
}

static uint64_t choose_event_time(const HaloInputEvent *e, uint64_t fallback_now) {
  const int64_t cand = (int64_t)e->sec * 1000000ll + (int64_t)e->usec;
  if (cand <= 0) return fallback_now;
  const int64_t diff = cand - (int64_t)fallback_now;
  /* Use the kernel timestamp only when it is in the same monotonic domain (EVIOCSCLOCKID
   * sets CLOCK_MONOTONIC); otherwise (e.g. CLOCK_REALTIME) fall back to read time. */
  if (diff < -5000000ll || diff > 5000000ll) return fallback_now;
  return (uint64_t)cand;
}

/* ------------------------------------------------------------------------- */
/* Linux device discovery / reading                                           */
/* ------------------------------------------------------------------------- */
#if defined(__linux__)
static void set_monotonic_clock(int fd) {
#if defined(EVIOCSCLOCKID) && defined(CLOCK_MONOTONIC)
  int clk = CLOCK_MONOTONIC;
  (void)ioctl(fd, EVIOCSCLOCKID, &clk);
#else
  (void)fd;
#endif
}

static bool name_is_touch(const char *name) {
  if (!name || !name[0]) return false;
  return strstr(name, "GT9") || strstr(name, "gt9") || strstr(name, "Goodix") ||
         strstr(name, "goodix") || strstr(name, "TS") || strstr(name, "_ts");
}

static void discover_devices(int enable_touch) {
  int touch_candidate = -1;
  char cand_name[64] = {0};
  char cand_uniq[32] = {0};

  for (int i = 0; i < 32; i++) {
    char path[64];
    snprintf(path, sizeof path, "/dev/input/event%d", i);
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue;

    char uniq[32] = {0};
    char name[64] = {0};
    if (ioctl(fd, EVIOCGUNIQ((int)sizeof uniq - 1), uniq) < 0) uniq[0] = 0;
    if (ioctl(fd, EVIOCGNAME((int)sizeof name - 1), name) < 0) name[0] = 0;
    uniq[sizeof uniq - 1] = 0;
    name[sizeof name - 1] = 0;

    if (enable_touch && g_touch.fd < 0 && strcmp(uniq, "main_ts") == 0) {
      g_touch.fd = fd;
      set_monotonic_clock(fd);
      strncpy(g_info.touch_name, name, sizeof g_info.touch_name - 1);
      strncpy(g_info.touch_uniq, uniq, sizeof g_info.touch_uniq - 1);
      continue;
    }
    if (strcmp(name, "adc_key") == 0 && g_adc.fd < 0) {
      g_adc.fd = fd;
      set_monotonic_clock(fd);
      continue;
    }
    if (strcmp(name, "gpio-keys") == 0 && g_gpio.fd < 0) {
      g_gpio.fd = fd;
      set_monotonic_clock(fd);
      continue;
    }
    if (enable_touch && g_touch.fd < 0 && touch_candidate < 0 && name_is_touch(name)) {
      touch_candidate = fd;
      strncpy(cand_name, name, sizeof cand_name - 1);
      strncpy(cand_uniq, uniq, sizeof cand_uniq - 1);
      continue;
    }
    close(fd);
  }

  if (enable_touch && g_touch.fd < 0 && touch_candidate >= 0) {
    /* Fallback when uniq main_ts is absent (PORT-SPEC 3.4): accept GT9/TS by name, log. */
    g_touch.fd = touch_candidate;
    set_monotonic_clock(touch_candidate);
    strncpy(g_info.touch_name, cand_name, sizeof g_info.touch_name - 1);
    strncpy(g_info.touch_uniq, cand_uniq, sizeof g_info.touch_uniq - 1);
    halo_logf("halo-input: touch picked by name fallback: %s (uniq '%s')\n", cand_name, cand_uniq);
  } else if (touch_candidate >= 0) {
    close(touch_candidate);
  }
}
#endif /* __linux__ */

static void close_device_locked(int dev) {
  if (dev == HALO_INPUT_TOUCH) {
    if (g_touch.fd >= 0) close(g_touch.fd);
    g_touch.fd = -1;
    g_touch.carry_n = 0;
  } else if (dev == HALO_INPUT_ADC_KEY) {
    if (g_adc.fd >= 0) close(g_adc.fd);
    g_adc.fd = -1;
    g_adc.carry_n = 0;
  } else if (dev == HALO_INPUT_GPIO_KEY) {
    if (g_gpio.fd >= 0) close(g_gpio.fd);
    g_gpio.fd = -1;
    g_gpio.carry_n = 0;
  }
}

static int drain_device(int dev) {
  int fd;
  uint8_t *carry;
  size_t *carry_n;
  if (dev == HALO_INPUT_TOUCH) {
    fd = g_touch.fd;
    carry = g_touch.carry;
    carry_n = &g_touch.carry_n;
  } else if (dev == HALO_INPUT_ADC_KEY) {
    fd = g_adc.fd;
    carry = g_adc.carry;
    carry_n = &g_adc.carry_n;
  } else {
    fd = g_gpio.fd;
    carry = g_gpio.carry;
    carry_n = &g_gpio.carry_n;
  }
  if (fd < 0) return 0;

  int processed = 0;
  for (;;) {
    uint8_t buf[16 * 16];
    const size_t have = *carry_n;
    if (have > 0) memcpy(buf, carry, have);
    const ssize_t r = read(fd, buf + have, sizeof(buf) - have);
    if (r < 0) {
      if (errno == EINTR) continue;
      break; /* EAGAIN / EWOULDBLOCK or error */
    }
    if (r == 0) break;
    const size_t total = have + (size_t)r;
    size_t off = 0;
    while (total - off >= sizeof(HaloInputEvent)) {
      HaloInputEvent ev;
      memcpy(&ev, buf + off, sizeof ev);
      off += sizeof ev;
      processed++;
      const uint64_t now = halo_input_now_us();
      const uint64_t t = choose_event_time(&ev, now);
      pthread_mutex_lock(&g_mu);
      process_event_locked(dev, ev.type, ev.code, ev.value, t);
      pthread_mutex_unlock(&g_mu);
    }
    const size_t rem = total - off;
    if (rem > 0) memmove(carry, buf + off, rem);
    *carry_n = rem;
  }
  return processed;
}

/* ------------------------------------------------------------------------- */
/* Lifecycle                                                                  */
/* ------------------------------------------------------------------------- */
static void reset_state_locked(void) {
  /* Touch parser + ring. */
  g_touch.btn_seen = g_touch.btn_down = false;
  g_touch.tid_seen = g_touch.tid_down = false;
  g_touch.have_x = g_touch.have_y = false;
  g_touch.rawx = g_touch.rawy = 0;
  g_touch.mt_reports = 0;
  g_touch.ring_n = 0;
  g_touch.down = false;
  g_touch.lift_pending = false;
  g_touch.lift_served = false;
  g_touch.last_report_us = 0;
  g_touch.carry_n = 0;
  memset(g_touch.ring, 0, sizeof g_touch.ring);

  /* Keys. */
  for (int i = 0; i < kKeySlots; i++) {
    KeySlot &k = g_keys[i];
    k.raw_down = false;
    k.raw_since = 0;
    k.stable_down = false;
    k.press_us = 0;
    k.long_sent = false;
    k.suppress = false;
  }
  g_key_edges = 0;
  g_key_held = 0;
  g_boot_click_pending = false;
  g_boot_long_pending = false;
  g_pwr_pending = 0;
  g_wake_pending = 0;
  g_asleep = false;
  memset(&g_stats, 0, sizeof g_stats);
}

#if defined(__linux__)
static void *input_thread_main(void *arg) {
  (void)arg;
  while (!g_thread_stop) {
    /* Input and the key timers end the wait by themselves. The limit is only for g_thread_stop, and in the
     * dark each needless wakeup costs battery. */
    pthread_mutex_lock(&g_mu);
    const int limit_ms = g_asleep ? 1000 : 50;
    pthread_mutex_unlock(&g_mu);
    halo_input_poll(limit_ms);
  }
  return nullptr;
}

static int start_thread(void) {
  if (g_thread_running) return 0;
  g_thread_stop = 0;
  if (pthread_create(&g_thread, nullptr, input_thread_main, nullptr) != 0) {
    halo_logf("halo-input: pthread_create failed\n");
    return -1;
  }
  g_thread_running = true;
  return 0;
}
#endif

int halo_input_init(int enable_touch) {
  pthread_mutex_lock(&g_mu);
  if (g_state.inited) {
    pthread_mutex_unlock(&g_mu);
    return 0;
  }
  reset_state_locked();
  g_touch.fd = -1;
  g_adc.fd = -1;
  g_gpio.fd = -1;
  g_info.touch_fd = g_info.adc_key_fd = g_info.gpio_key_fd = -1;
  g_info.devices = 0;
  g_info.touch_found = 0;
  g_info.touch_name[0] = 0;
  g_info.touch_uniq[0] = 0;
  g_state.inited = true;
  if (g_tell[0] < 0 && pipe(g_tell) == 0) {
    for (const int fd : g_tell) {
      fcntl(fd, F_SETFL, O_NONBLOCK);
      fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
  }
  pthread_mutex_unlock(&g_mu);

#if defined(__linux__)
  discover_devices(enable_touch);
#endif

  pthread_mutex_lock(&g_mu);
  g_info.touch_fd = g_touch.fd;
  g_info.adc_key_fd = g_adc.fd;
  g_info.gpio_key_fd = g_gpio.fd;
  g_info.devices = (g_touch.fd >= 0) + (g_adc.fd >= 0) + (g_gpio.fd >= 0);
  g_info.touch_found = g_touch.fd >= 0;
  pthread_mutex_unlock(&g_mu);

#if defined(__linux__)
  if (g_info.devices > 0) {
    halo_logf("halo-input: touch %s (uniq %s) fd=%d, adc_key fd=%d, gpio-keys fd=%d\n",
              g_info.touch_fd >= 0 ? g_info.touch_name : "-",
              g_info.touch_fd >= 0 ? g_info.touch_uniq : "-", g_info.touch_fd, g_info.adc_key_fd,
              g_info.gpio_key_fd);
    start_thread();
  }
  if (enable_touch && g_touch.fd < 0) {
    halo_logf("halo-input: touch device (uniq main_ts / GT9XX) NOT FOUND\n");
    return -1;
  }
#else
  (void)enable_touch;
#endif
  return 0;
}

void halo_input_shutdown(void) {
  g_thread_stop = 1;
  if (g_thread_running) {
    pthread_join(g_thread, nullptr);
    g_thread_running = false;
  }
  pthread_mutex_lock(&g_mu);
  close_device_locked(HALO_INPUT_TOUCH);
  close_device_locked(HALO_INPUT_ADC_KEY);
  close_device_locked(HALO_INPUT_GPIO_KEY);
  reset_state_locked();
  g_state.inited = false;
  g_info.touch_fd = g_info.adc_key_fd = g_info.gpio_key_fd = -1;
  g_info.devices = 0;
  g_info.touch_found = 0;
  pthread_mutex_unlock(&g_mu);
}

int halo_input_poll(int timeout_ms) {
  struct pollfd pfds[3];
  int kinds[3];
  int nfds = 0;

  const int fds[3] = {g_touch.fd, g_adc.fd, g_gpio.fd};
  const int devk[3] = {HALO_INPUT_TOUCH, HALO_INPUT_ADC_KEY, HALO_INPUT_GPIO_KEY};
  for (int i = 0; i < 3; i++) {
    if (fds[i] >= 0) {
      pfds[nfds].fd = fds[i];
      pfds[nfds].events = POLLIN;
      pfds[nfds].revents = 0;
      kinds[nfds] = devk[i];
      nfds++;
    }
  }

  if (timeout_ms < 0) timeout_ms = 0;
  int wait_ms = timeout_ms;
  pthread_mutex_lock(&g_mu);
  const uint64_t delay = next_delay_us_locked(halo_input_now_us());
  pthread_mutex_unlock(&g_mu);
  if (delay != ~(uint64_t)0) {
    const uint64_t ms = (delay + 999ull) / 1000ull;
    const int dms = ms > 60000ull ? 60000 : (int)ms;
    if (dms < wait_ms) wait_ms = dms;
  }

  int pr = 0;
  if (nfds > 0) {
    pr = poll(pfds, (nfds_t)nfds, wait_ms);
  } else if (wait_ms > 0) {
    poll(nullptr, 0, wait_ms);
  }

  int processed = 0;
  if (pr > 0) {
    for (int i = 0; i < nfds; i++) {
      if (pfds[i].revents & POLLIN) processed += drain_device(kinds[i]);
      if (pfds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        pthread_mutex_lock(&g_mu);
        close_device_locked(kinds[i]);
        pthread_mutex_unlock(&g_mu);
      }
    }
  }

  pthread_mutex_lock(&g_mu);
  run_timers_locked(halo_input_now_us());
  pthread_mutex_unlock(&g_mu);
  return processed;
}

bool halo_input_wait(int ms) {
  struct pollfd p = {g_tell[0], POLLIN, 0};
  if (p.fd < 0) {  /* no pipe: look often instead */
    poll(nullptr, 0, ms > 50 ? 50 : ms);
    return false;
  }
  if (poll(&p, 1, ms) <= 0) return false;
  char c[8];
  pthread_mutex_lock(&g_mu);
  while (read(p.fd, c, sizeof c) > 0) {}
  g_told = false;
  pthread_mutex_unlock(&g_mu);
  return true;
}

void halo_input_frame_tick(uint64_t now_us) {
  const uint64_t now = now_us ? now_us : halo_input_now_us();
  pthread_mutex_lock(&g_mu);
  run_timers_locked(now);
  pthread_mutex_unlock(&g_mu);
}

/* ------------------------------------------------------------------------- */
/* Sleep / wake                                                               */
/* ------------------------------------------------------------------------- */
void halo_input_set_asleep(int asleep) {
  pthread_mutex_lock(&g_mu);
  const bool a = asleep != 0;
  if (a && !g_asleep) g_wake_pending = 0; /* arming: drop any flag from before sleep */
  g_asleep = a;
  pthread_mutex_unlock(&g_mu);
}

uint8_t halo_input_take_wake(void) {
  pthread_mutex_lock(&g_mu);
  const uint8_t r = g_wake_pending;
  g_wake_pending = 0;
  pthread_mutex_unlock(&g_mu);
  return r;
}

void halo_input_set_keys_screen_off(int on) {
  pthread_mutex_lock(&g_mu);
  g_keys_screen_off = on != 0;
  pthread_mutex_unlock(&g_mu);
}

/* ------------------------------------------------------------------------- */
/* Info / config / stats                                                      */
/* ------------------------------------------------------------------------- */
void halo_input_info(HaloInputInfo *out) {
  if (!out) return;
  pthread_mutex_lock(&g_mu);
  *out = g_info;
  pthread_mutex_unlock(&g_mu);
}

void halo_input_stats(HaloInputStats *out) {
  if (!out) return;
  pthread_mutex_lock(&g_mu);
  *out = g_stats;
  pthread_mutex_unlock(&g_mu);
}

void halo_input_set_stale_timeout_us(uint32_t timeout_us) {
  pthread_mutex_lock(&g_mu);
  g_stale_timeout_us = timeout_us;
  pthread_mutex_unlock(&g_mu);
}
uint32_t halo_input_stale_timeout_us(void) {
  pthread_mutex_lock(&g_mu);
  const uint32_t v = g_stale_timeout_us;
  pthread_mutex_unlock(&g_mu);
  return v;
}
void halo_input_set_gpio_debounce_us(uint32_t us) {
  pthread_mutex_lock(&g_mu);
  g_gpio_debounce_us = us;
  pthread_mutex_unlock(&g_mu);
}
uint32_t halo_input_gpio_debounce_us(void) {
  pthread_mutex_lock(&g_mu);
  const uint32_t v = g_gpio_debounce_us;
  pthread_mutex_unlock(&g_mu);
  return v;
}
void halo_input_set_touch_flip(int on) {
  pthread_mutex_lock(&g_mu);
  g_touch_flip = on ? 1 : 0;
  pthread_mutex_unlock(&g_mu);
}
int halo_input_touch_flip(void) {
  pthread_mutex_lock(&g_mu);
  const int v = g_touch_flip;
  pthread_mutex_unlock(&g_mu);
  return v;
}

/* ------------------------------------------------------------------------- */
/* Synthetic injection hooks                                                  */
/* ------------------------------------------------------------------------- */
int halo_input_inject_event(int dev, uint16_t type, uint16_t code, int32_t value, uint64_t t_us) {
  if (dev < HALO_INPUT_TOUCH || dev > HALO_INPUT_GPIO_KEY) return -1;
  const uint64_t t = t_us ? t_us : halo_input_now_us();
  pthread_mutex_lock(&g_mu);
  process_event_locked(dev, type, code, value, t);
  pthread_mutex_unlock(&g_mu);
  return 0;
}

int halo_input_inject_raw(int dev, const void *buf, size_t len, uint64_t t_us) {
  if (dev < HALO_INPUT_TOUCH || dev > HALO_INPUT_GPIO_KEY) return -1;
  if (!buf || (len % sizeof(HaloInputEvent)) != 0) return -1;
  const uint8_t *p = (const uint8_t *)buf;
  const size_t count = len / sizeof(HaloInputEvent);
  for (size_t i = 0; i < count; i++) {
    HaloInputEvent ev;
    memcpy(&ev, p + i * sizeof ev, sizeof ev);
    uint64_t t = t_us;
    if (!t) {
      const uint64_t now = halo_input_now_us();
      t = choose_event_time(&ev, now);
    }
    pthread_mutex_lock(&g_mu);
    process_event_locked(dev, ev.type, ev.code, ev.value, t);
    pthread_mutex_unlock(&g_mu);
  }
  return (int)count;
}

int halo_input_inject_touch(int down, int raw_x, int raw_y, uint64_t t_us) {
  const uint64_t t = t_us ? t_us : halo_input_now_us();
  if (down) {
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_KEY, BTN_TOUCH, 1, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_ABS, ABS_MT_POSITION_X, raw_x, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_ABS, ABS_MT_POSITION_Y, raw_y, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_SYN, SYN_MT_REPORT, 0, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_SYN, SYN_REPORT, 0, t);
  } else {
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_KEY, BTN_TOUCH, 0, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_SYN, SYN_REPORT, 0, t);
  }
  return 0;
}

int halo_input_inject_touch_st(int down, int raw_x, int raw_y, uint64_t t_us) {
  const uint64_t t = t_us ? t_us : halo_input_now_us();
  if (down) {
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_ABS, ABS_X, raw_x, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_ABS, ABS_Y, raw_y, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_ABS, ABS_PRESSURE, 0x7f, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_KEY, BTN_TOUCH, 1, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_SYN, SYN_REPORT, 0, t);
  } else {
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_KEY, BTN_TOUCH, 0, t);
    halo_input_inject_event(HALO_INPUT_TOUCH, EV_SYN, SYN_REPORT, 0, t);
  }
  return 0;
}

int halo_input_inject_touch_logical(int down, int x, int y, uint64_t t_us) {
  const uint64_t t = t_us ? t_us : halo_input_now_us();
  pthread_mutex_lock(&g_mu);
  if (down) {
    touch_begin_frame_locked();
    touch_push_locked(x, y, (uint32_t)t, true);
  } else {
    touch_lift_locked();
  }
  pthread_mutex_unlock(&g_mu);
  return 0;
}

int halo_input_inject_key(uint16_t code, int value, uint64_t t_us) {
  const int dev = (code == KEY_POWER || code == KEY_PREVIOUSSONG) ? HALO_INPUT_GPIO_KEY : HALO_INPUT_ADC_KEY;
  return halo_input_inject_event(dev, EV_KEY, code, value, t_us);
}

void halo_input_inject_boot(int long_press) {
  pthread_mutex_lock(&g_mu);
  if (long_press) g_boot_long_pending = true;
  else g_boot_click_pending = true;
  pthread_mutex_unlock(&g_mu);
}

void halo_input_inject_pwr(int long_press) {
  pthread_mutex_lock(&g_mu);
  if (g_asleep && !long_press) g_wake_pending = HALO_WAKE_PWR;
  else g_pwr_pending |= long_press ? HALO_PWR_LONG : HALO_PWR_CLICK;
  tell_locked();
  pthread_mutex_unlock(&g_mu);
}

/* ------------------------------------------------------------------------- */
/* Halo input ABI (do NOT define these elsewhere)                             */
/* ------------------------------------------------------------------------- */
int halo_touch_samples(HaloTouchSample *out, int max) {
  if (!out || max <= 0) return 0;
  pthread_mutex_lock(&g_mu);
  int n = 0;
  if (g_touch.lift_pending) {
    if (!g_touch.lift_served) {
      /* Frozen down samples: this frame sees the press... */
      n = g_touch.ring_n < max ? g_touch.ring_n : max;
      if (n > 0) memcpy(out, g_touch.ring, (size_t)n * sizeof *out);
      g_touch.lift_served = true;
    } else {
      /* ...and the next call sees the finger up (release / tap). */
      g_touch.ring_n = 0;
      g_touch.lift_pending = false;
      g_touch.lift_served = false;
      n = 0;
    }
  } else if (g_touch.down && g_touch.ring_n > 0) {
    n = g_touch.ring_n < max ? g_touch.ring_n : max;
    memcpy(out, g_touch.ring, (size_t)n * sizeof *out);
  } else {
    if (g_touch.ring_n > 0 && !g_touch.down) g_touch.ring_n = 0;
    n = 0;
  }
  pthread_mutex_unlock(&g_mu);
  return n;
}

bool halo_boot_click(void) {
  pthread_mutex_lock(&g_mu);
  const bool r = g_boot_click_pending;
  g_boot_click_pending = false;
  pthread_mutex_unlock(&g_mu);
  return r;
}

bool halo_boot_long(void) {
  pthread_mutex_lock(&g_mu);
  const bool r = g_boot_long_pending;
  g_boot_long_pending = false;
  pthread_mutex_unlock(&g_mu);
  return r;
}

uint8_t halo_pwr_event(void) {
  pthread_mutex_lock(&g_mu);
  const uint8_t r = (uint8_t)(g_pwr_pending & (HALO_PWR_CLICK | HALO_PWR_LONG));
  g_pwr_pending = (uint8_t)(g_pwr_pending & (uint8_t)~r);
  pthread_mutex_unlock(&g_mu);
  return r;
}

uint8_t halo_hiby_key_take(void) {
  pthread_mutex_lock(&g_mu);
  const uint8_t r = g_key_edges;
  g_key_edges = 0;
  pthread_mutex_unlock(&g_mu);
  return r;
}

uint8_t halo_hiby_keys_down(void) {
  pthread_mutex_lock(&g_mu);
  const uint8_t r = g_key_held;
  pthread_mutex_unlock(&g_mu);
  return r;
}
