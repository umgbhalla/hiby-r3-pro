// Arduino.h — PROPOSAL (unbuilt, static analysis only: halo-shim item 6)
// Linux/musl (HiBy R3 Pro, zig c++) replacement for PopkaStudio studio/engine/shim/Arduino.h.
//
// Differences from the browser shim (all deliberate; see docs/halo-port/shim.md):
//  - millis()/micros()/esp_timer_get_time() are real CLOCK_MONOTONIC time, defined inline here /
//    in esp_timer.h; the Linux port (halo_hiby.cpp) must NOT define them again.
//  - delay()/delayMicroseconds() sleep (nanosleep), yield() calls sched_yield().
//  - Serial writes to stdout and flushes on newline/printf; the extra Arduino methods used by
//    the sketch (setTimeout/readBytes/setRxBufferSize/setTx... ) are present as safe stubs.
//  - String is provided (minimal Arduino-compatible subset over std::string); it was missing
//    from the browser shim.
//  - FreeRTOS tasks really run (pthread_create), because sound.h (non-__EMSCRIPTEN__ path)
//    starts the audio task via xTaskCreatePinnedToCore; a no-op would mean no audio init.
//  - heap_caps_* map to malloc/posix_memalign/free; the missing ESP-IDF helpers used by the
//    sketch on non-browser builds (aligned alloc, total/min free, temperatureRead, CPU MHz,
//    idle counter) are provided. Free memory is read from /proc/meminfo.
//  - esp_random() reads a seed from /dev/urandom (getrandom(2) does not exist on Linux 3.10).
//
// Build: -std=gnu++17 -pthread (static musl/libc++ via zig c++). C++17 is required for the
// inline variable `Serial` and the inline clock/prefs state.
#pragma once

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef __cplusplus
#include <algorithm>
#include <cmath>
#include <new>
#include <string>
#include <utility>
using std::max;
using std::min;
#endif

#include "esp_timer.h"  // inline esp_timer_get_time(), HALO_SHIM_CLOCK

// ---------- Attributes the board needs and Linux does not ----------
#define IRAM_ATTR
#define DRAM_ATTR
#define EXT_RAM_BSS_ATTR
#define PROGMEM
#define RTC_NOINIT_ATTR
#define F(s) (s)
#define pgm_read_byte(p) (*(const uint8_t *)(p))
#define pgm_read_word(p) (*(const uint16_t *)(p))
#define pgm_read_dword(p) (*(const uint32_t *)(p))

#ifndef PI
#define PI 3.1415926535897932384626433832795
#endif
#define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#define radians(deg) ((deg) * 0.017453292519943295)
#define degrees(rad) ((deg) * 57.29577951308232)
#define sq(x) ((x) * (x))

// ---------- Time: real Linux monotonic clock ----------
inline uint32_t millis() {
  return (uint32_t)(esp_timer_get_time() / 1000);
}
inline uint32_t micros() {
  return (uint32_t)esp_timer_get_time();
}
static inline void delay(uint32_t ms) {
  struct timespec ts;
  ts.tv_sec = (time_t)(ms / 1000u);
  ts.tv_nsec = (long)((ms % 1000u) * 1000000u);
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
  }
}
static inline void delayMicroseconds(uint32_t us) {
  struct timespec ts;
  ts.tv_sec = (time_t)(us / 1000000u);
  ts.tv_nsec = (long)((us % 1000000u) * 1000u);
  while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
  }
}
static inline void yield() {
  (void)sched_yield();
}

// ---------- Pins: nothing is wired on the HiBy through Arduino pins ----------
#define INPUT 0x01
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
#define LOW 0
#define HIGH 1
static inline void pinMode(int, int) {}
static inline int digitalRead(int) { return HIGH; }
static inline void digitalWrite(int, int) {}

// ---------- String: minimal Arduino API over std::string ----------
#ifdef __cplusplus
class String {
 public:
  String() = default;
  String(const char *s) : s_(s ? s : "") {}
  String(const std::string &s) : s_(s) {}
  String(int v) : s_(std::to_string(v)) {}
  String(unsigned int v) : s_(std::to_string(v)) {}
  String(long v) : s_(std::to_string(v)) {}
  String(unsigned long v) : s_(std::to_string(v)) {}
  String(float v, int digits = 2) {
    char b[48];
    snprintf(b, sizeof(b), "%.*f", digits, (double)v);
    s_ = b;
  }
  const char *c_str() const { return s_.c_str(); }
  const std::string &std_string() const { return s_; }
  size_t length() const { return s_.size(); }
  bool operator==(const char *o) const { return s_ == (o ? o : ""); }
  bool operator!=(const char *o) const { return !(*this == o); }
  bool operator==(const String &o) const { return s_ == o.s_; }
  bool operator!=(const String &o) const { return s_ != o.s_; }
  char operator[](size_t i) const { return i < s_.size() ? s_[i] : 0; }
  int indexOf(const char *needle, size_t from = 0) const {
    const size_t p = s_.find(needle ? needle : "", from);
    return p == std::string::npos ? -1 : (int)p;
  }
  int indexOf(char c, size_t from = 0) const {
    const size_t p = s_.find(c, from);
    return p == std::string::npos ? -1 : (int)p;
  }
  String substring(size_t from, size_t to = (size_t)-1) const {
    if (from > s_.size()) return String();
    if (to > s_.size()) to = s_.size();
    if (to < from) return String();
    return String(s_.substr(from, to - from));
  }
  long toInt() const { return strtol(s_.c_str(), nullptr, 10); }
  float toFloat() const { return (float)strtod(s_.c_str(), nullptr); }
  bool startsWith(const char *p) const {
    return p && s_.compare(0, strlen(p), p) == 0;
  }
  bool endsWith(const char *p) const {
    if (!p) return false;
    const size_t n = strlen(p);
    return n <= s_.size() && s_.compare(s_.size() - n, n, p) == 0;
  }
  String &operator+=(const char *p) {
    if (p) s_ += p;
    return *this;
  }
  String &operator+=(const String &o) {
    s_ += o.s_;
    return *this;
  }
  friend String operator+(const String &a, const char *b) {
    String r(a);
    r += b;
    return r;
  }

 private:
  std::string s_;
};

// ---------- Serial: stdout (the supervisor redirects it to a size-capped /tmp log) ----------
struct WebSerial {
  void begin(unsigned long = 115200) {}
  operator bool() const { return true; }
  int available() { return 0; }
  int read() { return -1; }
  size_t readBytes(uint8_t *, size_t) { return 0; }
  size_t readBytes(char *b, size_t n) { return readBytes((uint8_t *)b, n); }
  void flush() { fflush(stdout); }
  void setTimeout(unsigned long) {}
  size_t setRxBufferSize(size_t n) { return n; }
  void setTxTimeoutMs(uint32_t) {}
  size_t setTxBufferSize(size_t n) { return n; }
  size_t write(const uint8_t *p, size_t n) {
    const size_t w = p ? fwrite(p, 1, n, stdout) : 0;
    fflush(stdout);
    return w;
  }
  size_t write(uint8_t c) {
    const int r = fputc(c, stdout);
    fflush(stdout);
    return r == EOF ? 0 : 1;
  }
  size_t print(const char *s) {
    if (!s) return 0;
    const int r = fputs(s, stdout);
    return r >= 0 ? strlen(s) : 0;
  }
  size_t print(const String &s) { return print(s.c_str()); }
  size_t print(int v) {
    const int n = printf("%d", v);
    return n < 0 ? 0 : (size_t)n;
  }
  size_t print(unsigned v) {
    const int n = printf("%u", v);
    return n < 0 ? 0 : (size_t)n;
  }
  size_t print(long v) {
    const int n = printf("%ld", v);
    return n < 0 ? 0 : (size_t)n;
  }
  size_t print(unsigned long v) {
    const int n = printf("%lu", v);
    return n < 0 ? 0 : (size_t)n;
  }
  size_t print(double v, int digits = 2) {
    const int n = printf("%.*f", digits, v);
    return n < 0 ? 0 : (size_t)n;
  }
  size_t println() {
    const int r = fputc('\n', stdout);
    fflush(stdout);
    return r == EOF ? 0 : 1;
  }
  template <class T>
  size_t println(T v) {
    return print(v) + println();
  }
  size_t printf(const char *fmt, ...) __attribute__((format(printf, 2, 3))) {
    va_list ap;
    va_start(ap, fmt);
    const int n = vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);
    return n < 0 ? 0 : (size_t)n;
  }
};
inline WebSerial Serial;
#endif

// ---------- FreeRTOS: real pthread tasks, mutexes for critical sections ----------
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef uint32_t TickType_t;
typedef void *TaskHandle_t;
typedef void *SemaphoreHandle_t;
typedef void (*TaskFunction_t)(void *);
typedef pthread_mutex_t portMUX_TYPE;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdFAIL 0
#define portMAX_DELAY 0xFFFFFFFFu
#define configTICK_RATE_HZ 1000
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define portENTER_CRITICAL(m) \
  do {                        \
    (void)pthread_mutex_lock(m); \
  } while (0)
#define portEXIT_CRITICAL(m) \
  do {                       \
    (void)pthread_mutex_unlock(m); \
  } while (0)
#define portENTER_CRITICAL_ISR(m) portENTER_CRITICAL(m)
#define portEXIT_CRITICAL_ISR(m) portEXIT_CRITICAL(m)
static inline BaseType_t xPortGetCoreID() { return 0; }  // X1000 is single-core

#ifdef __cplusplus
struct HaloShimTaskHandle {
  pthread_t th;
};
struct HaloShimTaskStart {
  TaskFunction_t fn;
  void *arg;
  HaloShimTaskHandle *handle;
};
inline thread_local HaloShimTaskHandle *halo_shim_current_task = nullptr;
inline void *halo_shim_task_main(void *p) {
  HaloShimTaskStart *s = (HaloShimTaskStart *)p;
  TaskFunction_t fn = s->fn;
  void *arg = s->arg;
  HaloShimTaskHandle *h = s->handle;
  delete s;
  halo_shim_current_task = h;
  fn(arg);
  return nullptr;
}
inline BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *, uint32_t stack, void *arg, UBaseType_t,
                                          TaskHandle_t *out, BaseType_t) {
  HaloShimTaskStart *s = new (std::nothrow) HaloShimTaskStart{fn, arg, nullptr};
  if (!s) return pdFAIL;
  HaloShimTaskHandle *h = new (std::nothrow) HaloShimTaskHandle;
  if (!h) {
    delete s;
    return pdFAIL;
  }
  s->handle = h;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  // ESP32 stacks are in bytes and small (3072/6144). Never give musl/libc++ that little.
  const size_t want = stack > 65536u ? (size_t)stack : 65536u;
  (void)pthread_attr_setstacksize(&attr, want);
  const int rc = pthread_create(&h->th, &attr, halo_shim_task_main, s);
  pthread_attr_destroy(&attr);
  if (rc != 0) {
    delete h;
    delete s;
    return pdFAIL;
  }
  (void)pthread_detach(h->th);
  if (out) *out = (TaskHandle_t)h;
  return pdPASS;
}
inline BaseType_t xTaskCreatePinnedToCoreWithCaps(TaskFunction_t fn, const char *name, uint32_t stack, void *arg,
                                                  UBaseType_t prio, TaskHandle_t *out, BaseType_t core,
                                                  uint32_t) {
  return xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, core);
}
inline BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio,
                              TaskHandle_t *out) {
  return xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, 0);
}
inline void vTaskDelete(TaskHandle_t h) {
  if (!h || h == (TaskHandle_t)halo_shim_current_task) pthread_exit(nullptr);
}
inline void vTaskDelay(TickType_t ticks) {
  const uint32_t ms = (uint32_t)ticks * 1000u / configTICK_RATE_HZ;
  delay(ms);
}
inline void xTaskNotifyGive(TaskHandle_t) {}
inline void vTaskNotifyGiveFromISR(TaskHandle_t, BaseType_t *woken) {
  if (woken) *woken = pdFALSE;
}
inline uint32_t ulTaskNotifyTake(BaseType_t, TickType_t) { return 0; }
inline TaskHandle_t xTaskGetCurrentTaskHandle() { return (TaskHandle_t)halo_shim_current_task; }
#endif

// ---------- ESP-IDF: memory, clock, random ----------
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define MALLOC_CAP_INTERNAL (1 << 11)
#define MALLOC_CAP_SPIRAM (1 << 10)
#define MALLOC_CAP_8BIT (1 << 2)
#define MALLOC_CAP_32BIT (1 << 1)
#define MALLOC_CAP_DMA (1 << 3)
#define MALLOC_CAP_DEFAULT (1 << 12)

#ifndef HALO_SHIM_CPU_MHZ
#define HALO_SHIM_CPU_MHZ 1008  // k20-clocks: APLL 1008 MHz, CCLK 1008 MHz
#endif

static inline void *heap_caps_malloc(size_t n, uint32_t) { return malloc(n); }
static inline void *heap_caps_calloc(size_t n, size_t size, uint32_t) { return calloc(n, size); }
static inline void *heap_caps_realloc(void *p, size_t n, uint32_t) { return realloc(p, n); }
static inline void heap_caps_free(void *p) { free(p); }
static inline void *heap_caps_aligned_alloc(size_t align, size_t n, uint32_t) {
  if (align < sizeof(void *)) align = sizeof(void *);
  if ((align & (align - 1)) != 0) {
    size_t a = sizeof(void *);
    while (a < align) a <<= 1;
    align = a;
  }
  void *p = nullptr;
  if (posix_memalign(&p, align, n ? n : 1) != 0) return nullptr;
  return p;
}
static inline void *heap_caps_aligned_calloc(size_t align, size_t n, size_t size, uint32_t) {
  if (n && size > (size_t)-1 / n) return nullptr;
  const size_t total = n * size;
  void *p = heap_caps_aligned_alloc(align, total, MALLOC_CAP_DEFAULT);
  if (p) memset(p, 0, total);
  return p;
}

// HiBy has no PSRAM; both caps report the single Linux heap from /proc/meminfo. Cosmetic only
// (About page). Returns 0 if /proc/meminfo cannot be read.
static inline size_t halo_shim_meminfo_kb(const char *key) {
  FILE *f = fopen("/proc/meminfo", "r");
  if (!f) return 0;
  char line[128];
  const size_t klen = strlen(key);
  size_t v = 0;
  while (fgets(line, sizeof(line), f)) {
    if (strncmp(line, key, klen) == 0 && line[klen] == ':') {
      v = (size_t)strtoull(line + klen + 1, nullptr, 10);
      break;
    }
  }
  fclose(f);
  return v;
}
static inline size_t heap_caps_get_free_size(uint32_t) {
  const size_t kb = halo_shim_meminfo_kb("MemAvailable");
  return (kb ? kb : (size_t)48 * 1024) * 1024;
}
static inline size_t heap_caps_get_total_size(uint32_t) {
  const size_t kb = halo_shim_meminfo_kb("MemTotal");
  return (kb ? kb : (size_t)64 * 1024) * 1024;
}
static inline size_t heap_caps_get_largest_free_block(uint32_t caps) { return heap_caps_get_free_size(caps); }
static inline size_t heap_caps_get_minimum_free_size(uint32_t caps) { return heap_caps_get_free_size(caps); }

static inline uint32_t esp_cpu_get_cycle_count() {
  return (uint32_t)((uint64_t)esp_timer_get_time() * (uint64_t)HALO_SHIM_CPU_MHZ);
}
static inline uint32_t getCpuFrequencyMhz() { return HALO_SHIM_CPU_MHZ; }
static inline float temperatureRead() { return 40.0f; }  // stub: no thermal zone wired (cosmetic)
static inline UBaseType_t uxTaskGetNumberOfTasks() { return 4; }
static inline uint32_t ulTaskGetIdleRunTimeCounterForCore(int) { return (uint32_t)esp_timer_get_time(); }

inline uint32_t esp_random() {
  static uint32_t s = 0;
  if (!s) {
    uint32_t seed = (uint32_t)esp_timer_get_time() ^ ((uint32_t)getpid() << 16);
    FILE *f = fopen("/dev/urandom", "rb");  // kernel 3.10 has no getrandom(2)
    if (f) {
      uint32_t r = 0;
      if (fread(&r, 1, sizeof(r), f) == sizeof(r)) seed ^= r;
      fclose(f);
    }
    s = seed ? seed : 0x9E3779B9u;
  }
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}
