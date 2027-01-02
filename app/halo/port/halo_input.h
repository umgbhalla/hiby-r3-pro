/* HiBy R3 Pro input: GT9XX evdev touch + gpio-keys/adc_key -> Halo touch ring and key intents.
 *
 * Owner: halo-input (item 3). Files: app/halo/port/halo_input.{h,cpp}, reports/halo-input.md.
 * Static/host-only facts: docs/re/k13-touch.md, docs/re/k14-keys.md,
 *   docs/halo-port/PORT-SPEC.md 3.4/3.5, docs/design/RENDERING-PRINCIPLES.md 7/9,
 *   docs/design/UI-DESIGN-PRINCIPLES.md.
 *
 * DEFINED IN halo_input.cpp (do NOT define these in halo_hiby.cpp or anywhere else):
 *   halo_touch_samples, halo_boot_click, halo_boot_long, halo_pwr_event,
 *   halo_hiby_key_take, halo_hiby_keys_down.
 *
 * Hardware facts (measured/static RE):
 *   touch  : /dev/input/eventN, EVIOCGUNIQ == "main_ts" (GT9XX-TS, GT911), single contact,
 *            EV_KEY BTN_TOUCH + EV_ABS ABS_MT_POSITION_X/Y + SYN_MT_REPORT + SYN_REPORT;
 *            gslx680/ft6x06 variants use ABS_X/ABS_Y + BTN_TOUCH (no MT). 16-byte evdev records
 *            on this toolchain (NOT sizeof(libc struct input_event)), ~33 Hz kernel cadence.
 *            Raw panel coords 0..359 x 0..479; already upright; optional 359-x / 479-y flip, off by default
 *            (only the pixels are rotated on the way to the framebuffer).
 *   keys   : "adc_key"  PlayPause 164, Next 163, VolUp 115, VolDown 114 (kernel debounced, edges only);
 *            "gpio-keys" Previous 165 (also Halo BOOT), Power 116 (wakeup) - no kernel debounce,
 *            own 20 ms stable filter; no kernel autorepeat (value==2 ignored anyway).
 *
 * Semantics of the touch ring (Halo contract: newest first, 0 when finger up):
 *   - Every press and every release is handled; a tap whose down AND up both arrive between two
 *     halo_touch_samples() calls is NOT collapsed: the frozen down samples are served for one
 *     more frame (the frame sees pressed), and the next halo_touch_samples() returns 0
 *     (the core then sees released/tap). See halo_input_touch_* in the report.
 *   - Stationary repeats (web parity): while held, once the newest sample is >50 ms old, up to 3
 *     repeats at +10 ms are pushed per tick so velocity decays to 0 and the hold filter sees still.
 *   - Timestamps are CLOCK_MONOTONIC microseconds (evdev clock set to CLOCK_MONOTONIC via
 *     EVIOCSCLOCKID when opened; event stamp used when it is plausible, else read time), the same
 *     domain as hf_finger_t / esp_timer_get_time().
 *   - Stale-touch watchdog is implemented but OFF by default (RENDERING-PRINCIPLES 7: a still
 *     finger may stop reporting on GT911, a 150 ms timeout would break long press). Enable with
 *     halo_input_set_stale_timeout_us() after measuring on the device.
 */
#ifndef HALO_INPUT_H
#define HALO_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Linux evdev event constants used by halo_input_inject_event(). On Linux these come from
 * <linux/input.h> (same token values; identical redefinition is allowed). On a non-Linux
 * host build the fallbacks below let test harnesses build synthetic frames. */
#if !defined(__linux__)
#ifndef EV_SYN
#define EV_SYN 0x00
#endif
#ifndef EV_KEY
#define EV_KEY 0x01
#endif
#ifndef EV_ABS
#define EV_ABS 0x03
#endif
#ifndef SYN_REPORT
#define SYN_REPORT 0
#endif
#ifndef SYN_MT_REPORT
#define SYN_MT_REPORT 2
#endif
#ifndef SYN_DROPPED
#define SYN_DROPPED 3
#endif
#ifndef BTN_TOUCH
#define BTN_TOUCH 0x14a
#endif
#ifndef ABS_X
#define ABS_X 0x00
#endif
#ifndef ABS_Y
#define ABS_Y 0x01
#endif
#ifndef ABS_PRESSURE
#define ABS_PRESSURE 0x18
#endif
#ifndef ABS_MT_SLOT
#define ABS_MT_SLOT 0x2f
#endif
#ifndef ABS_MT_POSITION_X
#define ABS_MT_POSITION_X 0x35
#endif
#ifndef ABS_MT_POSITION_Y
#define ABS_MT_POSITION_Y 0x36
#endif
#ifndef ABS_MT_TRACKING_ID
#define ABS_MT_TRACKING_ID 0x39
#endif
#ifndef KEY_POWER
#define KEY_POWER 116
#endif
#ifndef KEY_VOLUMEDOWN
#define KEY_VOLUMEDOWN 114
#endif
#ifndef KEY_VOLUMEUP
#define KEY_VOLUMEUP 115
#endif
#ifndef KEY_NEXTSONG
#define KEY_NEXTSONG 163
#endif
#ifndef KEY_PLAYPAUSE
#define KEY_PLAYPAUSE 164
#endif
#ifndef KEY_PREVIOUSSONG
#define KEY_PREVIOUSSONG 165
#endif
#endif /* !__linux__ */

#ifdef __cplusplus
extern "C" {
#endif

/* Raw evdev record: 16 bytes on this toolchain (mips32/musl and x86_64/musl). Never use libc
 * struct input_event here: its size is libc-dependent. */
typedef struct HaloInputEvent {
  int32_t sec;
  int32_t usec;
  uint16_t type;
  uint16_t code;
  int32_t value;
} HaloInputEvent;

/* Input device kinds for the synthetic-injection hooks. */
enum {
  HALO_INPUT_TOUCH = 0,     /* GT9XX / gslx680 / ft6x06 (touch ring parser) */
  HALO_INPUT_ADC_KEY = 1,   /* adc_key: PlayPause, Next, VolUp, VolDown */
  HALO_INPUT_GPIO_KEY = 2   /* gpio-keys: Previous, Power */
};

/* HiBy media-key extension bits. Supersedes app/halo/proposal/halo-port-spec/halo_hiby_keys.h:
 * the sketch should include THIS header for halo_hiby_key_take() / halo_hiby_keys_down()
 * (do not include both headers in one translation unit: the enumerators would collide). */
#ifndef HALO_HIBY_KEY_BITS_DEFINED
#define HALO_HIBY_KEY_BITS_DEFINED 1
#ifdef __cplusplus
enum : uint8_t {
#else
enum {
#endif
  HALO_HIBY_KEY_PLAYPAUSE = 1u << 0, /* KEY_PLAYPAUSE   164 (adc_key) */
  HALO_HIBY_KEY_NEXT      = 1u << 1, /* KEY_NEXTSONG    163 (adc_key) */
  HALO_HIBY_KEY_PREV      = 1u << 2, /* KEY_PREVIOUSSONG 165 (gpio-keys, also Halo BOOT) */
  HALO_HIBY_KEY_VOLUP     = 1u << 3, /* KEY_VOLUMEUP    115 (adc_key) */
  HALO_HIBY_KEY_VOLDOWN   = 1u << 4, /* KEY_VOLUMEDOWN  114 (adc_key) */
  HALO_HIBY_KEY_POWER     = 1u << 5  /* KEY_POWER       116 (gpio-keys, wakeup) */
};
#endif

/* What init found (optional, for logs / halo_begin fallback). */
typedef struct HaloInputInfo {
  int touch_fd;      /* -1 if no touch device opened */
  int adc_key_fd;    /* -1 if no adc_key device opened */
  int gpio_key_fd;   /* -1 if no gpio-keys device opened */
  int devices;       /* number of evdev devices opened */
  int touch_found;   /* 1 if a touch device was opened */
  char touch_name[64];
  char touch_uniq[32];
} HaloInputInfo;

/* Diagnostics counters (device bring-up / report). */
typedef struct HaloInputStats {
  uint32_t raw_events;       /* every evdev record processed */
  uint32_t touch_frames;     /* SYN_REPORT frames from the touch device */
  uint32_t touch_dropped_multi; /* frames with >=2 contacts dropped (GT911 kernel also drops) */
  uint32_t touch_samples;    /* logical samples pushed to the ring (real reports only) */
  uint32_t touch_repeats;    /* synthetic stationary repeats */
  uint32_t touch_lifts;      /* release or timeout transitions */
  uint32_t touch_timeouts;   /* stale-touch watchdog lifts */
  uint32_t key_edges;        /* committed press+release transitions */
  uint32_t wake_events;      /* latched HALO_WAKE_* flags */
} HaloInputStats;

/* ---------------------------------------------------------------------------
 * Lifecycle. Call once from halo_begin().
 * halo_input_init(enable_touch): zero state, discover/open /dev/input/event0..31 on Linux
 *   (touch by EVIOCGUNIQ=="main_ts" with name fallback GT9/gt9/Goodix/TS; keys by EVIOCGNAME
 *   "adc_key" / "gpio-keys"), set CLOCK_MONOTONIC event clocks, and start the background
 *   input thread when any device was opened. Safe to call on host/non-Linux: injection-only,
 *   returns 0. On Linux returns 0 on success, -1 if enable_touch && no touch device was opened
 *   (keys may still be open; caller may continue keys-only by ignoring the error).
 * ------------------------------------------------------------------------- */
int  halo_input_init(int enable_touch);
void halo_input_shutdown(void);          /* stop thread, close fds, reset state */

/* Optional: one synchronous poll iteration (drain open fds with timeout_ms, run timers and
 * repeats). The background thread started by init() calls this itself; host tests call it with
 * timeout_ms=0. Do not call concurrently with the background thread. Returns raw events read. */
int  halo_input_poll(int timeout_ms);

/* For the frame loop in the dark: waits at most ms, and ends early once a key counts as pressed, released or held long, that
 * is after the debounce. True then. Keys from before the call end it at once. Not for touches. */
bool halo_input_wait(int ms);

/* Per-frame tick, call from the frame loop before hf_finger_t/update(dt) with wall monotonic
 * now_us: stationary touch repeats + key hold timers (Power long 1.5 s, BOOT long 1000 ms,
 * gpio-keys debounce commits) + stale-touch watchdog. Cheap, thread-safe, idempotent. */
void halo_input_frame_tick(uint64_t now_us);

/* Sleep/wake. The sleep owner calls halo_input_set_asleep(true) when pretend-sleep starts and
 * halo_input_set_asleep(false) when it wakes. While asleep, only NEW events latch a wake reason:
 *   new touch down   -> HALO_WAKE_TOUCH (ends a halo_sleep() only; it does not light a dark screen)
 *   Power down       -> HALO_WAKE_PWR, and that press is not reported as a click
 * Every other key, Previous included, is delivered as usual and does not wake.
 * halo_input_take_wake() returns the pending reason (0: none) and clears it. HALO_WAKE_* are
 * plain values (TOUCH 1, PWR 5), not bits: compare with ==. Power wins over touch. */
void    halo_input_set_asleep(int asleep);
uint8_t halo_input_take_wake(void);
/* The owner's "Keys with Screen Off"; the app passes it on at the start and on every change. Default on.
 * Off: a key pressed while asleep, volume too, does nothing until it is released. Power always works. */
void    halo_input_set_keys_screen_off(int on);

/* ---------------------------------------------------------------------------
 * Discovery info / diagnostics.
 * ------------------------------------------------------------------------- */
void halo_input_info(HaloInputInfo *out);   /* zeroed then filled; safe before init */
void halo_input_stats(HaloInputStats *out);

/* ---------------------------------------------------------------------------
 * Configuration / host-test clock.
 * ------------------------------------------------------------------------- */
uint64_t halo_input_now_us(void);           /* fake clock if set, else CLOCK_MONOTONIC µs */
void     halo_input_set_now_us(uint64_t t_us); /* test: pin clock to t_us */
void     halo_input_clear_now(void);        /* test: back to CLOCK_MONOTONIC */
void     halo_input_advance_us(uint64_t dt_us); /* test: fake clock += dt (starts at 0 if unset) */

/* Stale-touch watchdog: lift the finger if no real touch report arrives for timeout_us while
 * down. Default 0 (disabled) per RENDERING-PRINCIPLES 7. Pass e.g. 150000 on device only after
 * confirming a still finger keeps reporting (otherwise long press breaks). */
void     halo_input_set_stale_timeout_us(uint32_t timeout_us);
uint32_t halo_input_stale_timeout_us(void);
/* gpio-keys stable filter, default 20000 µs (0 = accept edges immediately). */
void     halo_input_set_gpio_debounce_us(uint32_t us);
uint32_t halo_input_gpio_debounce_us(void);
/* Optional legacy/debug 180-degree touch flip. Default HIBY_TOUCH_FLIP=0 (measured on the device: raw
 * coordinates are upright and pass-through is correct). 0 = pass raw coordinates through with clamp;
 * 1 = logical = clamp(359-rawx, 0, 359), clamp(479-rawy, 0, 479). */
void     halo_input_set_touch_flip(int on);
int      halo_input_touch_flip(void);

/* ---------------------------------------------------------------------------
 * Synthetic event injection hooks (host tests and `boot`/`pwr` port commands).
 * These go through the same parser/state machine as real evdev events.
 * t_us == 0 means halo_input_now_us().
 * ------------------------------------------------------------------------- */

/* Feed one raw evdev record as if read from device `dev` at t_us. Returns 0 on ok. */
int halo_input_inject_event(int dev, uint16_t type, uint16_t code, int32_t value, uint64_t t_us);

/* Feed a byte buffer of 16-byte HaloInputEvent records (evdev layout) as device `dev`.
 * Per-record sec/usec are ignored when t_us != 0; else used when plausible, else now.
 * len must be a multiple of sizeof(HaloInputEvent); returns number of records processed or -1. */
int halo_input_inject_raw(int dev, const void *buf, size_t len, uint64_t t_us);

/* Complete GT9XX-style single-contact frame in RAW panel coordinates:
 * down: BTN_TOUCH=1, ABS_MT_POSITION_X=x, ABS_MT_POSITION_Y=y, SYN_MT_REPORT, SYN_REPORT;
 * up  : BTN_TOUCH=0, SYN_REPORT. Raw coordinates are upright (flip off by default).
 * Returns 0 on ok. */
int halo_input_inject_touch(int down, int raw_x, int raw_y, uint64_t t_us);

/* Direct logical-coordinate injection (bypasses the raw parser): down pushes a logical Halo
 * sample; up applies the normal lift/timeout ring semantics (frozen once, then 0). */
int halo_input_inject_touch_logical(int down, int x, int y, uint64_t t_us);

/* Semi-touch frame (gslx680/ft6x06 protocol): down emits ABS_X/ABS_Y/PRESSURE + BTN_TOUCH=1 +
 * SYN_REPORT; up emits BTN_TOUCH=0 + SYN_REPORT. Raw panel coordinates. */
int halo_input_inject_touch_st(int down, int raw_x, int raw_y, uint64_t t_us);

/* Key edge by Linux keycode (116 Power / 165 Previous go through the gpio-keys debounce;
 * 114/115/163/164 are immediate adc_key edges). value 1 press, 0 release, 2 ignored (repeat). */
int halo_input_inject_key(uint16_t code, int value, uint64_t t_us);

/* Command-style Halo button injection (`boot`, `boot long`, `pwr`, `pwr long` commands):
 * sets the same pending flags a physical press would; `pwr` while asleep wakes. long_press 1 = long, 0 = click. */
void halo_input_inject_boot(int long_press);
void halo_input_inject_pwr(int long_press);

/* HiBy media-key extension (defined in halo_input.cpp, C linkage). */
uint8_t halo_hiby_key_take(void);   /* one-shot pressed-edge bitmask, clears returned bits */
uint8_t halo_hiby_keys_down(void);  /* currently held keys bitmask (level) */

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ---------------------------------------------------------------------------
 * Halo public ABI symbols defined in halo_input.cpp (C++ linkage, matching Halo.h).
 * Include <Halo.h> for HaloTouchSample, HALO_W/H, HALO_WAKE_*, HALO_PWR_*.
 * ------------------------------------------------------------------------- */
#ifdef __cplusplus
struct HaloTouchSample;
#endif
int     halo_touch_samples(struct HaloTouchSample *out, int max); /* newest first; 0 = finger up */
bool    halo_boot_click(void);   /* Previous pressed edge, once per press; waking press suppressed */
bool    halo_boot_long(void);    /* Previous held >= HALO_BOOT_LONG_MS, once per press */
uint8_t halo_pwr_event(void);    /* HALO_PWR_CLICK on release / HALO_PWR_LONG while held 1.5 s */

#endif /* HALO_INPUT_H */
