# halo-port / shim — `studio/engine/shim` → Linux/musl (item 6)

Role: `halo-shim` (work item 6 of `docs/halo-port/SWARM-BRIEF-2.md`). Date: 2027-01-01.
**Static analysis only** — no device, adb, USB, emulator, no firmware execution; `~/hub/PopkaStudio`
was read only and never built, modified, or committed. Proposal code lives in
`app/halo/proposal/halo-shim/` and is marked *proposal, unbuilt* (only syntax/link-checked on the
host with `zig c++`, never run).

Sources read (all paths relative to `~/hub/PopkaStudio` unless noted):

- `studio/engine/shim/{Arduino.h,esp_timer.h,HaloClock.h,Preferences.h,esp_partition.h}`
  (PopkaStudio HEAD `5b28ecd3b3732e916074387f3a6fd2ae5a1fbec3`; latest shim commit `e56e325`,
  2026-11-23; SHA-256 below).
- `studio/engine/build.sh`, `studio/engine/halo_web.cpp`, `lib/Halo/src/{Halo.h,HaloClock.h,
  halo_board.h,HaloHttp.h,halo_ui.cpp,halo_draw.cpp,halo_*.cpp}`.
- `firmware/PopkaWatch/{PopkaWatch.ino,config.h,layers.h,music.h,sound.h,player.h,muapp.h,
  settings.h,sysset.h,device.h,power.h,radio.h,radioapp.h,radio_net.h,wxapp.h,wxfetch.h,
  face.h,hello.h,live.h,upager.h,shade_rect.h,shade_round.h,steps.h,wifiscan.h,music_sd.h}`.
- HiBy facts: `docs/design/ARCHITECTURE.md`, `docs/design/MEASURED-DISPLAY.md`,
  `docs/re/k20-clocks.md`, `docs/re/k23-rtc.md`, `docs/re/b48-init.md`,
  `docs/design/TEST-HARNESS.md`, `app/test/fbtest.c`, `app/player/port/disp.c`,
  `app/player/build.sh`.

Shim fingerprints (current tree):

| file | lines | SHA-256 |
|---|---:|---|
| `Arduino.h` | 143 | `2399d04a84774d43317e05a3aca509440152384ae1426faa5771aa28ba2e6be3` |
| `esp_timer.h` | 4 | `3720894932e3c9c5ce21451468168970954fe116f96a4900abadbea42d3c363a` |
| `HaloClock.h` | 19 | `e723d2a45c4963ad61f75f3b468fc600cab7728ba2886f93b63a709e607d6f4f` |
| `Preferences.h` | 72 | `770f62ff7e7f6c60c6e22654480af4fc1c101952f24c006e469d9718fd1c7705` |
| `esp_partition.h` | 23 | `5f0b1903c5f3bf50437d68535c0bec7696b15d9b1e22ac6c6d2e81e38259f8d8` |

---

## 1. Executive summary

1. The five files are **not ESP-IDF headers** — they are an *engine shim* for the Emscripten
   browser build of Halo. `studio/engine/build.sh:59` puts `-I studio/engine/shim` **before**
   `-I lib/Halo/src`, so `<Arduino.h>`, `<esp_timer.h>`, `<Preferences.h>`, `<esp_partition.h>`
   and especially `<HaloClock.h>` resolve to the shim instead of the real ESP32/board versions
   (for `HaloClock.h` this is stated in the file itself, `shim/HaloClock.h:1-2`, and
   `build.sh:11-12`).
2. The **real board half** for the browser is `studio/engine/halo_web.cpp` (lines 17-49, 221-240,
   under `#ifdef __EMSCRIPTEN__` semantics); the shim supplies the types and small helpers that
   `lib/Halo` + the unchanged sketch need. On Linux the port file (`halo_hiby.cpp`, item 11)
   replaces `halo_web.cpp`; the shim must become a **real Linux/musl shim**, not the web one.
3. The web shim compiles because the Emscripten build **excludes or stubs** the hardware paths:
   it includes `-lm`, has no `__EMSCRIPTEN__`-false branches, never compiles `music.h`'s flash
   path, never compiles `sound.h`'s audio task, and never compiles `device.h`'s real sensor
   branch. A Linux build is **not `__EMSCRIPTEN__`**, so those branches become live and expose
   missing shim symbols (details §3, §5).
4. **Blocking gaps for Linux** (all observed in source):
   - `Arduino.h:42-46` declares `millis`/`micros` and makes `delay`/`delayMicroseconds`/`yield`
     no-ops; on Linux they must be real monotonic clock / sleep (`halo_web.cpp:36-44` was the
     only web definition).
   - `Arduino.h:108-116` makes `xTaskCreatePinnedToCore` return `pdFAIL` without running the
     function. On Linux `sound.h:28-44` (non-`__EMSCRIPTEN__` path) uses it to call
     `halo_audio_begin(snd_fill, r)` (`sound.h:35-40`), so a no-op shim means **no audio init**.
   - No `String` class at all in the shim; used by `lib/Halo/src/HaloHttp.h:53`,
     `lib/Halo/src/HaloClock.h:104,181`, `firmware/PopkaWatch/video_net.h:330`.
   - `Preferences.h` has no `getString`/`putString` (needed by real `HaloClock.h:104,181`) and
     is only an in-memory `std::map` (`Preferences.h:62-65`), not persistent.
   - `esp_partition.h` lacks `ESP_PARTITION_SUBTYPE_DATA_SPIFFS`, but `music.h:84` uses it
     whenever `!__EMSCRIPTEN__` (i.e. on Linux, where `HALO_ROUND` is not defined).
   - The sketch's non-`__EMSCRIPTEN__` branches reference ESP-IDF helpers missing from the web
     `Arduino.h`: `heap_caps_aligned_alloc/calloc`, `heap_caps_get_total_size`,
     `heap_caps_get_minimum_free_size`, `getCpuFrequencyMhz`, `temperatureRead`,
     `uxTaskGetNumberOfTasks`, `ulTaskGetIdleRunTimeCounterForCore`,
     `xTaskCreatePinnedToCoreWithCaps` (cites in §5).
   - Real `HaloClock.h` defines `hclk_state`, `hclk_ssid`, `hclk_nets`, `hclk_handle`, …; the
     web shim does not, which is fine only while `__EMSCRIPTEN__` disables `SS_WIFI`
     (`sysset.h:89`). On Linux with `FN_WIFI=1` those names are referenced (`sysset.h:109-115`,
     `power.h:695-696`, `wxapp.h:18`, `shade_rect.h:293`, `radio_net.h:112-125`). Either provide
     inert `hclk_*` statics in the Linux `HaloClock.h` (proposed) or cut the WiFi UI in the
     music-player sketch subset (item 8/11).
5. **Proposal** (`app/halo/proposal/halo-shim/`): header-only, C++17 / `zig c++` compatible,
   `-pthread`; real `CLOCK_MONOTONIC` time with process-fresh origin; sleeping `delay`; stdout
   `Serial`; minimal Arduino `String`; `std::min/max`; pthread-backed `xTaskCreate*`;
   `Preferences` persisted to one file `/data/hibyui/halo.prefs` (atomic temp+fsync+rename, plus
   `getString/putString`); `esp_partition` null-by-default with optional read-only file backing
   via `HALO_PART_*` env; system-clock `HaloClock` with `hclk_*` inert statics.
   Built/linked only as a host syntax check with `zig c++ 0.17.1` for
   `mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -std=gnu++17 -pthread` — **not run**.

---

## 2. How the shim is wired in the browser build (evidence)

`studio/engine/build.sh`:

- Line 40 wraps the sketch:
  `#include <Arduino.h>`, `#include <sys/time.h>`, a `web_time()` shim for `time()` shifted by
  `st_time_shift`, then `#include "PopkaWatch.ino"` and `#include "studio_api.h"`.
- Lines 41-42 compile `halo_web.cpp` + the five drawing-half `.cpp` files + generated assets +
  scenes + the wrapped sketch. **No `ports/` file is compiled**.
- Line 59 flags: `-O3 -ffast-math -std=gnu++17 -I"$ENGINE/shim" -I"$HALO" -I"$ROOT/lib/ArduinoJson/src"
  -I"$SKETCH" ...`. The shim include comes first (include precedence is load-bearing, especially
  for `HaloClock.h`).
- Lines 62-64 export `_web_frame`, `_web_touch`, `_web_command`, `_web_rgba`, `_web_dirty`,
  `_web_clock_ms`, etc. — the page drives frames; nothing runs a task loop.

`studio/engine/halo_web.cpp`:

- `WebSerial Serial;` line 22; `__thread HaloBand hb;` line 23; `hf_finger_t` line 24;
  `halo_quiet`/`halo_trace_on` lines 25-26.
- Time: `millis()` lines 36-38, `micros()` 39-41, `esp_timer_get_time()` 42-44 (all from
  `page_us`, set by `web_frame(now_ms, ticks)` line ~468); `esp_random()` lines 45-49 is a
  deterministic xorshift32 seeded `0x9E3779B9` ("the same sequence on every start").
- Virtual animation clock is **separate**: `halo_us()`/`halo_ms()` lines 108-113 from
  `m_clock` (starts 1 s, advances by displayed frame dt, can pause/step/slow). Do not confuse
  with `millis()`.
- Commands/log: `halo_command()` lines 221-225, `halo_logf()` 227-235 (stdout via `fputs`,
  flushes only if the line has no `\n`), `halo_serial_binary`/trace stubs 237-240.
- `halo_loop()` line 436 is empty; `web_command()` (~line 500) parses a line from the page.
  On Linux the port owns `halo_command`/`halo_logf`/`halo_loop` and command input.

Consequence: in the web build the **sketch and drawing half** see the shim headers; in the
Linux build they see our proposal shim, while `halo_hiby.cpp` (port, item 11) sees real Linux
headers and implements the port contract (`ports/README.md`).

---

## 3. File-by-file analysis

Confidence labels: **Observed** = directly read in cited source; **Inferred** = follows from
build/include behavior not yet compiled as a whole; **Open** = needs on-device or whole-build
verification.

### 3.1 `studio/engine/shim/Arduino.h` (143 lines)

Provides a single umbrella header with the C/C++ includes and everything a sketch/Halo file
normally gets from the ESP32 Arduino core.

| lines | content | notes / evidence |
|---|---|---|
| 4-13 | `<math.h> <stdarg.h> <stddef.h> <stdint.h> <stdio.h> <stdlib.h> <string.h> <time.h>` | standard C |
| 15-21 | `#ifdef __cplusplus`: `<algorithm> <cmath> <new>`; `using std::max; using std::min;` | **this is the `min/max`**; drawing code uses it heavily: `halo_draw.cpp:25-28,50,73-77,128,137-148`; mixed-type callers cast explicitly (`device.h:283-287`). `std::swap` used by sketch (`upager.h:618-624`) comes transitively from libc++ headers; proposal adds `<utility>`. |
| 24-31 | empty `IRAM_ATTR`, `DRAM_ATTR`, `EXT_RAM_BSS_ATTR`, `PROGMEM`; `F(s)=(s)`; `pgm_read_byte/word/dword` direct dereference | valid for LE MIPS on Linux (memory is normal) |
| 33-39 | `PI`, `constrain`, `radians`, `degrees`, `sq` macros | `constrain` used everywhere: `halo_ui.cpp:198,598,605`, `music.h:126-127`, `sysset.h:32-70`, `device.h:64-66` |
| 41-46 | **Time**: `uint32_t millis(); uint32_t micros();` declarations; `static inline void delay(uint32_t) {}`, `delayMicroseconds` {}, `yield` {} | definitions live in `halo_web.cpp:36-44`; delays are deliberate no-ops in browser |
| 48-56 | pins: `INPUT/OUTPUT/INPUT_PULLUP/LOW/HIGH`; `pinMode`/`digitalWrite` no-op; `digitalRead` returns `HIGH` | only ports use these in web build; sketch `pinMode` calls exist in ports |
| 58-85 | `WebSerial` struct + `extern WebSerial Serial;` | methods: `begin`, `operator bool` true, `available` 0, `read` -1, `flush` fflush, `write(ptr,n)`, `write(byte)`, `print(const char*)`, `print(int/unsigned/long/unsigned long/double,int=2)`, `println()`, template `println(T)`, `printf` (format attribute). Used by `halo_ui.cpp:269,277,297` (error hints), `PopkaWatch.ino:180`, `hello.h:40`, `live.h:35`. **Missing** Arduino methods used only by `video_hw.h:907-929` (`setTimeout`, `setRxBufferSize`, `readBytes`) and `halo_core.cpp:466` style extras. |
| 87-120 | FreeRTOS types/macros; `xTaskCreatePinnedToCore` / `xTaskCreate` set `*h=nullptr` and return `pdFAIL` **without calling fn**; `vTaskDelete`/`vTaskDelay`/`xTaskNotifyGive` no-op; `ulTaskNotifyTake` returns 0; `xPortGetCoreID` returns 1; `portENTER/EXIT_CRITICAL[_ISR]` no-op | task failure is the critical Linux difference (`sound.h:35-40`); logger's critical section not needed single-thread |
| 122-142 | ESP-IDF: `esp_err_t ESP_OK/FAIL`, `MALLOC_CAP_*`, `heap_caps_malloc/calloc/realloc/free` → libc, `heap_caps_get_free_size` returns **fake** `7600 KiB` for SPIRAM else `180 KiB`, `largest = free`, `esp_cpu_get_cycle_count() = micros()*240`, `uint32_t esp_random()` declaration, `#include "esp_timer.h"` | fake free sizes drive the About page when emscripten branch is not taken; `esp_cpu_get_cycle_count` is used by `halo_ui.cpp:546-548` (profiler `hp_on`); `esp_random` used by `face.h:511`; cycle rate 240 is ESP32-S3, HiBy CCLK is 1008 MHz (`docs/re/k20-clocks.md`) |

**Missing from `Arduino.h` (would fail a non-Emscripten compile of the sketch):**

| missing symbol | first/representative use |
|---|---|
| `String` class | `HaloHttp.h:53`, `HaloClock.h:104,181`, `video_net.h:330` (only 3 sites in tree) |
| `heap_caps_aligned_alloc` / `heap_caps_aligned_calloc` | `video_hw.h:308,335,380,460,466,584-585,905`, `video_net.h:71,163,176,370`, `ports/s3_*`, `ports/p4_*` |
| `heap_caps_get_total_size` / `heap_caps_get_minimum_free_size` | `device.h:324-327`, `ports/esp32_common/halo_core.cpp:471-473` |
| `ulTaskGetIdleRunTimeCounterForCore` / `temperatureRead` / `uxTaskGetNumberOfTasks` / `getCpuFrequencyMhz` | `device.h:315,330-331` (only when `HAS_ABOUT`!), `ports/esp32_common/halo_core.cpp:340,351,466,495` |
| `xTaskCreatePinnedToCoreWithCaps` | `music_sd.h:418`, `radio_net.h:602-603`, `video_hw.h:591`, `video_net.h:394` |
| `vTaskNotifyGiveFromISR`, `xTaskGetCurrentTaskHandle` | `ports/s3_amoled175/halo_touch.cpp:166`, `halo_display.cpp:299`, `ports/p4_lcd7/*`, `ports/s3_wt32sc01p/*`; `halo_core.cpp` real port |
| `RTC_NOINIT_ATTR`, `esp_task_wdt_*`, etc. | `ports/esp32_common/halo_core.cpp:26,49,53,228` (real board core only; the Linux port will not compile that file) |

`Arduino.h` is also where `esp_cpu_get_cycle_count` and `esp_random` are declared as external;
in the web build they are defined in `halo_web.cpp:45-49` and inline in `Arduino.h:141`. Our
proposal keeps the same external signatures but defines them inline.

Zig C++ compatibility of the web header itself: all constructs used
(`std::min/max`, `__attribute__((format(printf,...)))`, `va_list`, `__thread` elsewhere) are
supported by zig's clang/libc++ (`-std=gnu++17`); `__EMSCRIPTEN__`-specific behavior is not in
this header. The only would-be blocker is the missing `String`/ESP helpers above.

### 3.2 `studio/engine/shim/esp_timer.h` (4 lines)

```c
// lines 1-4
#pragma once
#include <stdint.h>
int64_t esp_timer_get_time();
```

- Only declaration; web definition `halo_web.cpp:42-44` returns `(int64_t)page_us`.
- Used by `lib/Halo/src/Halo.h:23` (included by everyone) and `Halo.h:720-722` `trace_now()`
  casts it to `uint32_t` for trace events; also by ports (`s3_amoled175/halo_power.cpp:42,142,
  159,218,240,361,381-429`; `s3_lcd4b/halo_lcd4b_system.cpp:45-60`; `p4_lcd7/halo_p4_system.cpp:56-60`)
  for sleep-duration and timing deltas. All uses are **differences**; absolute origin is not
  semantically important, but logs use `millis()/1000.0f` (`halo_core.cpp:91`).
- No `String`/os interactions. Easy Linux mapping (see §4.2).

### 3.3 `studio/engine/shim/HaloClock.h` (19 lines)

- Lines 1-2 state the mechanism explicitly: *“the browser build: the time is already right (the
  computer's clock), so no Wi‑Fi and no password. Found before lib/Halo/src/HaloClock.h because
  engine/shim comes first in the include path.”*
- Lines 8-10 `halo_clock_valid() { return true; }`.
- Line 12 `halo_clock_online(void (*)(), uint32_t) {}` — weather callback ignored.
- Line 14 `halo_clock_network(const char*, const char*) {}`.
- Lines 15-19 `halo_clock_begin(tz, =nullptr, =nullptr)` does `setenv("TZ", tz?tz:"UTC0",1);
  tzset(); LOG("clock: the computer's time\n")`.

The real board header (`lib/Halo/src/HaloClock.h`, 194 lines) that this replaces:

- includes `<Halo.h>`, `<WiFi.h>`, `<esp_sntp.h>`, `<Preferences.h>`, `"HaloWifiList.h"` and
  optionally `"wifi_secrets.h"` (lines 18-25);
- `halo_clock_valid()` is `time(nullptr) > 1735689600` (2025-01-01, lines 48-50);
- keeps globals `hclk_synced/hclk_scan_req/hclk_state/hclk_tz[48]/hclk_ssid/hclk_pass/
  hclk_net_ssid[4]/hclk_net_pass[4]/hclk_nets/hclk_good/hclk_handle/hclk_online/hclk_every/
  hclk_hold/hclk_busy` lines 31-46;
- `begin()` copies TZ, stores networks, reads last good network with
  `Preferences p; p.begin("hclk", true); const String good = p.getString("good", "");` (lines
  168-186), creates a FreeRTOS task `xTaskCreatePinnedToCore(hclk_task, ...)` (line 187), registers
  commands `ntp`/`wifi` (lines 188-193);
- `hclk_sync()` uses `WiFi.*`, `sntp_set_time_sync_notification_cb`, `configTzTime`,
  `esp_sntp_stop`, `millis()`, `vTaskDelay(pdMS_TO_TICKS(...))`, `Preferences p; p.putString(...)`
  (lines 87-135), and logs `heap_caps_get_free_size(MALLOC_CAP_INTERNAL)` (line 134);
- `hclk_task()` waits with `ulTaskNotifyTake(pdTRUE, (TickType_t)wait_s*configTICK_RATE_HZ)` (line
  142) — note why it does not use `pdMS_TO_TICKS` for hours (comment line 140).

Sketch expectations of `HaloClock.h` on a **non-Emscripten** build (critical for Linux):

- `PopkaWatch.ino:26-33`: if `FN_WIFI`, includes `<HaloClock.h>`; else defines its own
  `halo_clock_valid()` threshold `time(nullptr) > 1735689600` and includes `wifiscan.h`.
- `PopkaWatch.ino:157-164`: registers command `time` which calls `settimeofday(&tv, nullptr)`
  when `!__EMSCRIPTEN__`.
- `PopkaWatch.ino:168-173`: calls `halo_clock_network`/`halo_clock_begin(TZ[, ssid, pass])`.
- `sysset.h:89` `#define SS_WIFI (FN_WIFI && !defined(__EMSCRIPTEN__))`; under `SS_WIFI` it
  reads `hclk_state` (`sysset.h:109`), `hclk_ssid` (111-112), `hclk_nets` (114), and calls
  `xTaskNotifyGive(hclk_handle)` (115, 192). `power.h:695-696` guards with `if (hclk_handle)`.
  `wxapp.h:18` calls `xTaskNotifyGive(hclk_handle)` inside `#if SS_WIFI`.
  `shade_rect.h:293` reads `hclk_ssid`; `radio_net.h:112-125` uses `hclk_hold`, `hclk_ssid`,
  `hclk_pass`, `hclk_wait_joined`, `hclk_busy` (only if Radio/network is compiled).
- `wxfetch.h:7` `#if FN_WIFI && !defined(__EMSCRIPTEN__)` includes `<HaloHttp.h>` (which needs
  `<WiFi.h>`, `<lwip/netdb.h>`, ArduinoJson, `NetworkClient`, `String`; see `HaloHttp.h:10-14,
  30-60`). So with `FN_WIFI=1` a Linux build also needs WiFi/lwip stubs or the WiFi feature
  disabled/patched (item 8/11); and with `FN_WIFI=0`, `PopkaWatch.ino:33` includes `wifiscan.h`
  which on `!__EMSCRIPTEN__` also includes `<WiFi.h>` (`wifiscan.h:10-11`). This is a sketch/port
  compile-flag issue, not something the five shim files can fully hide.
- Several sketch files reference `halo_clock_valid()` for UI dimming/absence
  (`face.h:505,779,967`, `widgets.h:91`, `gallery.h:421`, `settings.h:373,511,633,644`,
  `stepscreen.h:107`, `steps.h:45`, `wxscreen.h:77,205,369`, `ui.h:279`, `upager.h:567`).

### 3.4 `studio/engine/shim/Preferences.h` (72 lines)

API and semantics (web shim):

- `begin(name, read_only=false, label=nullptr)` sets `ns_` and `ro_`, returns true (lines 12-15).
- `end()` no-op (16); `clear()` erases every key whose stored key starts with `ns_ + "/"` (17-20);
  `remove` erases one key (21); `isKey` checks presence (22).
- `putBytes` returns 0 if `ro_`, otherwise stores a byte vector under `k(key)` and returns n
  (24-29). `getBytesLength` (30-33), `getBytes` copies min(size,max) (34-40).
- typed helpers `putUChar/getUChar/putChar/getChar/putBool/getBool/putShort/getShort/
  putUShort/getUShort/putInt/getInt/putUInt/getUInt/putFloat/getFloat` (42-57) all go through
  `putBytes`/`getBytes` of `sizeof(T)` (`put`/`get` lines 67-71). Floats raw IEEE bytes; bool is
  `uint8_t`.
- Private store: `static std::map<std::string, std::vector<uint8_t>> &store()` function-local
  static (62-65); key = `ns_ + "/" + key` (66). Global process-wide map, **memory only**.
- `ro_` is consulted only in `putBytes` (line 25); `clear()` and `remove()` do **not** check
  `ro_` (divergence from NVS/Arduino; not hit by current sketch because read-only instances only
  read, e.g. `radio.h:259`, `steps.h:80`).

Missing API: `getString`/`putString` (real `HaloClock.h:104,181`, `HaloHttp`; not used elsewhere
in tree). Missing persistence: page reload loses everything; on HiBy settings must survive
reboots.

Sketch usage (all numeric/bytes/stringless except real HaloClock):

- `player.h:64,468-469` `Preferences pl_prefs; pl_prefs.begin("music", false); getBool("repeat",
  false), getBool("bg", true)`; writes in `muapp.h:88-89` `putBool`.
- `sysset.h:17,20,284-296,323`: namespace `"sys"` ints `aod/idle/aodb/wtap/wraise/shift/h24/
  fswipe/boot/pwr/fahr/vol`.
- `settings.h:159,277,289,301,345-346,399-400,827,839-840,898`: namespaces `"popkawatch"`
  (`getUChar/putUChar("bright")`), `"battery"` (`getBytes/putBytes("hist"/"plug")`, `putUChar
  ("limit")`).
- `radioapp.h:149,154,160` bools; `radio.h:257-266,449-458` `begin("radio", true/false)`,
  `getBytesLength/getBytes/putBytes`, `putUInt/getUInt`; `wxapp.h:28,400-413` `remove("name")`,
  `getBytes/putBytes("name")`, `getFloat/putFloat("lat"/"lon")`; `launcher.h:38-39,132-134`;
  `steps.h:80,106`; `qsapp.h:119-133`; `recapp.h:77,276-277`; `face.h:664,673-675`;
  `clocks.h:186,492-493`; `shade_round.h:72,90-96`; `shade_rect.h:156-162`;
  `pomodoro.h:189-205`; `player.h` above.
- `HaloClock.h` real uses `getString/putString` (not the shim).

### 3.5 `studio/engine/shim/esp_partition.h` (23 lines)

- enums: `ESP_PARTITION_TYPE_APP=0`, `TYPE_DATA=1`; `SUBTYPE_DATA_FAT=0x81`, `ANY=0xff`;
  `ESP_PARTITION_MMAP_DATA=0`, `MMAP_INST`; `esp_partition_mmap_handle_t=uint32_t`;
  `esp_partition_t {address,size,label[17]}` (lines 6-13).
- stubs: `find_first(...)` returns `nullptr` (14-17); `esp_partition_read` returns `-1` (18);
  `esp_partition_mmap` returns `-1` and leaves outputs (19-22); `munmap` no-op (23).

Gap: enum has no `ESP_PARTITION_SUBTYPE_DATA_SPIFFS` (0x82). `music.h`:

- lines 15-16 `#ifndef __EMSCRIPTEN__ #include <esp_partition.h>`;
- lines 34-36 declare `mu_part`, `mu_map` only under `!__EMSCRIPTEN__`;
- lines 52-68 the web engine's `music_begin()` is **replaced** by the real path under
  `#else`; the real path calls `esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
  ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs")` at line 84 because `HALO_ROUND` is not defined
  for a rectangle (HiBy is 360x480, `HALO_COMPACT`, not round), then falls back to
  `SUBTYPE_DATA_FAT,"ffat"` line 86;
- lines 91-102 read `HEAD = 16 + MU_MAX*128`, check `"HWM1"`; lines 137 / 159 mmap or read
  pieces; `mu_fill` (167+) feeds `halo_audio_begin` via `sound.h`.

So on Linux the missing enum is a **hard compile error** as soon as `music.h` is included with
`!__EMSCRIPTEN__`. Behaviorally, a null `find_first` (web parity) is safe: `music_begin()`
returns after line 91 and the player has 0 flash tracks. If the HWM1 demo image is wanted, a
read-only file backing can be provided without touching NAND/MTD (proposal). HiBy has SD card
at `/mnt/sd_0` and user files in `/data`; stock `music_sd.h` path uses Arduino SD/SPI/`HALO_SD_CS`
which the HiBy port does not have (`music_sd.h` uses `xTaskCreatePinnedToCoreWithCaps`,
`heap_caps_*`, SD APIs) — likely replaced by the HiBy library/ALSA (item 8/11).

---

## 4. Linux/musl adaptation spec

Target: `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -std=gnu++17
-pthread` (toolchain facts: `docs/design/ARCHITECTURE.md:11,241`, `app/README.md:50-52`,
`app/player/build.sh:6`; `+nomadd4` mandatory XBurst workaround,
`docs/research/verify-a.md:95`). Device: Ingenic X1000E, single core ~1 GHz, MIPS32r2 LE o32
hard-float, Linux 3.10.14 (`ARCHITECTURE.md:11`).

Include order: `-I <shim> -I <PopkaStudio>/lib/Halo/src -I <sketch>` (mirrors `build.sh:59`;
required for `HaloClock.h` shadowing). **Do not define `__EMSCRIPTEN__`** on Linux: it would
select the wrong `board.h` branch (`halo_board.h:16`), fake sensor paths in `device.h` and the
fake track list in `music.h:52-68`; the HiBy board selection must be added to
`halo_board.h` (synthesis item 11). `-pthread` is required by the proposed task implementation.
The web build's `-ffast-math`/`#pragma GCC optimize` are optional; keep the existing sketch
`#pragma` ignored warnings flags (`build.sh:58-61`) if needed.

### 4.1 Time: `millis`, `micros`, `esp_timer_get_time`

- **Recommended implementation** (proposed `esp_timer.h` + `Arduino.h`):
  `clock_gettime(CLOCK_MONOTONIC, &ts)` → `int64_t µs = ts.tv_sec*1000000ll + ts.tv_nsec/1000`;
  capture `t0` on first use with a function-local static in an `inline` function and subtract,
  so time starts near 0 like board/browser. `millis() = (uint32_t)(us/1000)`;
  `micros() = (uint32_t)us`; `esp_timer_get_time() = us` (int64).
- **Evidence it works on the HiBy kernel**: `app/test/fbtest.c:33` and
  `app/player/port/disp.c:26` already use `clock_gettime(CLOCK_MONOTONIC)` in a static zig-musl
  MIPS binary (fbtest measured display timing on device; `MEASURED-DISPLAY.md`). Observed.
- Wrap semantics: keep `uint32_t` return for `millis`/`micros`; subtraction idiom
  `millis()-t0` is used throughout the sketch (e.g. `face.h:775-778`, `sysset.h`
  `halo_ms`). `micros` wraps at ~71.6 min and `millis` at ~49.7 days exactly as ESP32; all call
  sites use differences or signed casts. `esp_timer_get_time` is int64 and does not wrap.
- **Suspend choice**: `CLOCK_MONOTONIC` stops during kernel suspend (`echo mem`, which stock
  power path uses, `docs/re/p43-power.md`); `CLOCK_BOOTTIME` includes suspend. ESP32's
  `esp_timer_get_time` is time-since-boot and includes light sleep while memory is retained.
  If the HiBy port uses kernel suspend, decide whether timers/sleep deadlines should count
  suspended wall time; expose `-DHALO_SHIM_CLOCK=CLOCK_BOOTTIME` (proposal) after verifying on
  device. **Open** (Medium risk): choose `CLOCK_MONOTONIC` initially because it matches
  fbtest/disp.c and Halo's frame/sleep timer bookkeeping (which stops frames while asleep).
- Origin: per-process anchor (not `/proc/uptime`), so logs (`millis()/1000.0f`) begin near 0
  like the browser/board; if absolute uptime is wanted use `CLOCK_BOOTTIME` without subtracting
  `t0` (note `halo_web.cpp` starts at 0 and `halo_us` starts at 1 s).
- 32-bit time_t note: musl 1.2 uses 64-bit `time_t`; the device kernel is 3.10. `clock_gettime`
  is proven working (fbtest); `settimeofday` in `PopkaWatch.ino:157-164` needs verification on
  3.10/musl (see open questions).

### 4.2 `delay`, `delayMicroseconds`, `yield`

Web shim makes them no-ops (`Arduino.h:44-46`) because the page must not block. On Linux:
`delay(ms)`/`delayMicroseconds(us)` → `nanosleep()` loop on `EINTR` (proposal), `yield()` →
`sched_yield()`. This matches Arduino semantics for `video_hw.h:306,536,544,890-892` and
`video_net.h:111,148,246,417`; those files are not in the minimal music subset but harmless.
Sketch core frame loop uses `halo_loop()`; `delay` is not in drawing hot paths. Note blocking
sleep in a UI thread stalls frames; keep `delay` only where the board sketch already uses it.

### 4.3 `Serial`

- Web: `WebSerial` writes to `stdout`; `halo_web.cpp:22` defines `Serial`; `halo_logf` uses
  `fputs` and flushes only when no `\n`. Log output from sketch: `PopkaWatch.ino:180`
  (`setup done`), `hello.h:40` (`POPKA 1 ...`), `live.h:35` (`LIVE 1 ...`), `halo_ui.cpp:269-297`
  (usage hints). On HiBy stdout is typically redirected by the supervisor/hook to a `/tmp` log
  (size-capped; `ARCHITECTURE.md:219`); `/tmp` is tmpfs (`b48-init.md:15,265`). Keep reads
  stubbed (`available()=0`, `read()=-1`): the Halo command channel is `halo_command`/port
  `halo_loop` (`halo_web.cpp:221-225,436`), not `Serial`.
- Proposal: same `WebSerial` methods, **flush on `\n`/printf/write** so crash logs survive when
  stdout is a file (unlike web's `halo_logf`, which only flushes on non-newline); add
  `setTimeout`, `readBytes` (returns 0), `setRxBufferSize`, `setTxTimeoutMs`, `setTxBufferSize`
  as safe stubs to unblock `video_hw.h` compile; add `print(const String&)`. Keep `printf`
  format attribute. `printf`/`vprintf` are musl-available.
- No `Serial` input support is required by the music subset; if commands are wanted over a
  tty/FIFO, that is port `halo_hiby.cpp` (`halo_command` + `halo_loop`), not the shim.
- Thread safety: stdio calls are locked; `println` does two stdio calls (print + newline) which
  could interleave between the task thread and main; acceptable for logs, or wrap with
  `flockfile(stdout)` if desired (not in minimal proposal).

### 4.4 `String` and `min`/`max`

- `min/max`: keep `using std::max; using std::min;` under `__cplusplus` with
  `<algorithm>` (`Arduino.h:15-21`). This matches the drawing half's expectations
  (`halo_draw.cpp:25-28,50,73-77,128`, etc.). Zig clang overload resolution is the same as
  Emscripten clang; mixed-type calls in the sketch already cast (`device.h:283-287`,
  `halo_ui.cpp:198,598`). Do **not** define `min`/`max` as macros (would break `std::min` and
  templates). Add `<utility>` for `std::swap` (`upager.h:618-624`, `stars.h:61-63`).
- `String`: absent from the web shim; add a minimal Arduino-compatible class over
  `std::string` in `Arduino.h` (proposal): default, `const char*`, `std::string`, integer/float
  constructors, `c_str()`, `length()`, `operator==/!=` with `const char*`/`String`,
  `operator[]`, `indexOf` (string/char), `substring`, `toInt`, `toFloat`, `startsWith`,
  `endsWith`, `operator+=`, `operator+`. This covers the tree's only uses
  (`HaloHttp.h:53` `String status = client.readStringUntil(...)`, `status.indexOf(" 200 ")`,
  `status.c_str()`; `HaloClock.h:104,181` comparisons/assignment; `video_net.h:330`
  `const String ip = udp.remoteIP().toString()`), and is enough if `Preferences::getString`
  returns `String`. If aiming for smaller binary without `std::string`, a fixed buffer wrapper
  is an alternative; libc++ is already needed by the web shim's `Preferences` (`<map> <string>
  <vector>`), so keeping `std::string` adds little. `zig c++` libc++ provides `std::to_string`.

### 4.5 FreeRTOS task/notification/lock shim

Web (`Arduino.h:88-120`): tasks are **not started** (`pdFAIL`), delays/notifies/notify-take
no-op, critical sections no-op, `xPortGetCoreID` = 1.

Why Linux needs more:

- `sound.h:14-25` defines `snd_fill` only on `!__EMSCRIPTEN__`; `sound.h:28-44` `snd_begin`
  starts `xTaskCreatePinnedToCore([]{ halo_audio_begin(snd_fill, r); vTaskDelete(nullptr); },
  "audio_init", 3072, nullptr, 2, nullptr, 0)` (lines 35-40). With the web stub, the lambda is
  never invoked and `halo_audio_begin` is never called → no sound. `settings.h` calls
  `snd_begin` from `player_start`/music path.
- `music_sd.h:418` (if `HALO_SD_CS`), `radio_net.h:602-603`, `video_hw.h:591`, `video_net.h:394`
  use `xTaskCreatePinnedToCoreWithCaps` (only if those features are compiled).
- `live.h:66-...` uses `portMUX_TYPE live_mux = portMUX_INITIALIZER_UNLOCKED` with
  `portENTER/EXIT_CRITICAL`; `wxapp.h:11` `wx_mux`; `radio_net.h` similar. On a single-thread
  Linux port these are no-ops; if tasks are created (audio init, network), a real mutex is
  safer.
- `sysset.h:115,192`, `power.h:696`, `wxapp.h:18` call `xTaskNotifyGive(hclk_handle)`; the
  proposed `HaloClock.h` leaves `hclk_handle=nullptr`, so these are inert.

Proposal (header-only, `-pthread`):

- `typedef pthread_mutex_t portMUX_TYPE;` with `PTHREAD_MUTEX_INITIALIZER` and
  `pthread_mutex_lock/unlock` in the four `portENTER/EXIT` macros (ISR variants same mutex).
- `xTaskCreatePinnedToCore(fn, name, stack, arg, prio, out, core)`: allocate a small start
  struct, `pthread_create` with a trampoline, `pthread_detach`, clamp requested stack to
  `max(stack, 64 KiB)` (ESP stacks are 3-8 KiB; musl + libc++ need more); return `pdPASS`
  and a heap handle; `xTaskCreate` and `...WithCaps` delegate (caps ignored).
- `vTaskDelete(nullptr)` → `pthread_exit(nullptr)`; other handles ignored; `vTaskDelay(ticks)`
  → sleep `ticks*1000/configTICK_RATE_HZ` ms; `xTaskNotifyGive`/`ulTaskNotifyTake`/
  `vTaskNotifyGiveFromISR` are no-op/false (sufficient for `sound.h`; implement real
  condvar notifications only if real `HaloClock`/WiFi tasks are ported later).
- `xTaskGetCurrentTaskHandle()` returns a `thread_local` handle; `xPortGetCoreID()` returns 0
  (X1000 is single core; `ARCHITECTURE.md:11`); `uxTaskGetNumberOfTasks` = 4 (cosmetic).
- Open question: whether static musl pthreads run under the device 3.10.14 kernel/binaries;
  the repo plan already assumes `-pthread` (`app/README.md:52`, `ARCHITECTURE.md`), but no
  on-device pthread test was found. Fallback if pthread is problematic: patch the sketch's
  `snd_begin` (or provide a port callback) to call `halo_audio_begin(snd_fill, r)` directly
  from the main loop; do **not** run the lambda synchronously while `vTaskDelete(nullptr)`
  would `pthread_exit` the main thread.

### 4.6 ESP-IDF memory/CPU helpers

Proposal maps `heap_caps_malloc/calloc/realloc/free` → libc; adds aligned alloc via
`posix_memalign` (power-of-two alignment guard) and `heap_caps_aligned_calloc`; `MALLOC_CAP_*`
constants kept but ignored (HiBy has one ~57 MB RAM, no PSRAM; `ARCHITECTURE.md:11`).
`heap_caps_get_free_size`/`get_total_size` read `/proc/meminfo` (`MemAvailable`/`MemTotal`),
with fallbacks 48/64 MB; `get_largest_free_block`/`get_minimum_free_size` return free. These
only feed cosmetic About bars (`device.h:323-327`, `sysset.h:159-160`,
`ports/esp32_common/halo_core.cpp:471-473`) and allocation paths. `esp_cpu_get_cycle_count`
returns `esp_timer_get_time()*HALO_SHIM_CPU_MHZ` (default **1008** MHz from
`docs/re/k20-clocks.md`: APLL/CCLK 1008 MHz) — used only by profiler `hp_on`
(`halo_ui.cpp:546-548`); `getCpuFrequencyMhz()` returns the same; `temperatureRead()` returns
40.0f stub; `ulTaskGetIdleRunTimeCounterForCore(c)` returns `esp_timer_get_time()` (shows 0 %
load, avoiding divide-by-zero/100 % artifacts). `esp_random()`: **do not use `getrandom(2)`**
(Linux 3.10 has no such syscall; only added in 3.17); proposal seeds a xorshift32 from
`/dev/urandom` (fallback time^pid), returning one 32-bit word per call. `RTC_NOINIT_ATTR` is
empty; real port core does not compile `esp32_common/halo_core.cpp`.

### 4.7 `Preferences` → a file

**Path and ownership**

- Default `/data/hibyui/halo.prefs`; env `HALO_PREFS` overrides; compile-time
  `-DHALO_PREFS_PATH=...` supported in proposal. Rationale: repo persistence rule S8 says
  persistence only under `/data/hibyui/` via temp+rename (`ARCHITECTURE.md:219`; D=`/data/hibyui`
  line 146). `/data` is mtd5 UBIFS mounted writable by `S30_mount_userdata`
  (`docs/re/b48-init.md:265`), `/tmp` is tmpfs (not persistent; `b48-init.md:15`), and factory
  reset wipes `/data` contents (`b48-init.md:282-287`). Never merge with stock `/data/user.ini`
  (0x738-byte binary settings, p38) or `/data/eq.ini`. Ensure `/data/hibyui` exists in the
  hook/package; proposal best-effort `mkdir` on save.
- Single file for all namespaces (keys are `ns + "/" + key`, same as web map). A missing file
  starts empty; a corrupt/short file logs once to stderr and starts empty (does not crash).
  No migration from ESP32 NVS (different board; first boot defaults are compiled into the
  sketch: `sysset.h:286-296`, `settings.h:839-840`, etc.).

**Format** (proposal, little-endian; simple and bounds-checked; max 512 KiB file, 4096 entries,
512-byte key, 256 KiB value):

```
"HP" "RF" (4) | u16 version=1 | u16 reserved=0 | u32 count
count * { u16 key_len | u32 val_len | key bytes (UTF-8 "namespace/key") | value bytes }
u32 crc32 over all preceding bytes
```

Values are the raw bytes of the C++ type exactly as the web shim stores them (`put<T>`/`get<T>`
via `putBytes`/`getBytes`); a reader must use the same type/size. Strings are stored without a
trailing NUL; `getString` reconstructs `String` from bytes (proposal adds
`putString(key, const String&)`, `putString(key, const char*)`, `getString(key, default)`).

**Write policy and read-only semantics**

- Every mutation (`putBytes`/`put*`, `remove`, `clear`) updates the in-memory `std::map`
  immediately and rewrites the whole file via `<path>.tmp.<pid>` → `fwrite` → `fflush` →
  `fsync` → `fclose` → `rename`; on failure unlink temp and log once (memory still updated;
  `putBytes` returns n). This matches NVS's commit-per-put behavior and S8's temp+rename/atomic
  rule. File is tiny (current sketch keys: a few dozen ints/bytes; battery history maybe a few
  KB). No debounce; settings writes are human-rate; `shade_rect.h:162` already throttles to 1 s.
- `begin(name, read_only=true)` sets `ro_`; `putBytes/put*/remove/clear` fail (0/false) without
  modifying file/memory. This fixes the web shim's `remove`/`clear` ignoring `ro_`
  (`Preferences.h:17-21` vs 25); matching ESP32 NVS read-only behavior. `begin` returns true
  even for an absent namespace, as the web shim (lines 12-15); `end()` is a no-op because
  writes are already durable.
- Static store is shared across `Preferences` objects/namespaces in the process (same as web
  `store()` static map, lines 62-65); load lazily once on first `begin`; single-threaded.

### 4.8 `esp_partition` adaptation

Add `ESP_PARTITION_SUBTYPE_DATA_SPIFFS = 0x82` (compile fix). Default `find_first` returns
`nullptr` for all calls (exactly web behavior; `music.h:91` returns early and player shows no
flash tracks). Optional read-only file backing (proposed, enabled only by env):
`HALO_PART_FFAT=/path/file` for label `"ffat"`/FAT, `HALO_PART_SPIFFS=/path/file` for
`"spiffs"`/SPIFFS, `HALO_PART_FILE=/path/file` fallback. If set and the path is a regular file,
`find_first` returns a static `esp_partition_t` (size from `stat`), `esp_partition_read` uses
`fopen/fseek/fread` (returns 0 for `ESP_OK`), `esp_partition_mmap` mallocs/reads and returns
pointer (single active mapping; `music.h:135-137` unmaps before remapping), `munmap` frees.
Never open `/dev/mtd*` or block devices. This lets the existing `music.h` HWM1 image be tested
from a file on `/data` or SD if desired; real HiBy music playback will likely come from
files/library + ALSA rather than HWM1 (item 8/11). Note: on a rectangle `music.h` uses the
`#else` non-mmap path with `esp_partition_read` (lines 149-163) because `HALO_ROUND` is not
set; so `read` is the only one needed by HiBy.

### 4.9 `HaloClock` adaptation

- Keep the shim header shadowing real `lib/Halo/src/HaloClock.h` by include order (`-I shim`
  before `-I Halo`; evidence `build.sh:59`, `shim/HaloClock.h:1-2`). No WiFi/SNTP/task on the
  HiBy initially.
- `halo_clock_begin(tz, ssid=null, pass=null)`: copy TZ into a 48-byte buffer, `setenv("TZ",
  tz, 1); tzset();` (musl supports POSIX TZ strings; TZ config in `config.h`, e.g.
  `IST-5:30`), log `"clock: system time\n"` (or similar; no network). Ignore ssid/pass and
  register no task.
- `halo_clock_valid()`: recommend `time(nullptr) > 1735689600` (2025-01-01) matching real
  HaloClock.h:49 and PopkaWatch's non-WiFi fallback (`PopkaWatch.ino:29-30`), with
  `-DHALO_CLOCK_VALID_MIN=0` to behave like the web shim (always true) if desired. Evidence
  for HiBy clock: `docs/re/k23-rtc.md:17-23` — only jz-rtc at 0x10003000; kernel `rtc_hctosys`
  sets system time at boot from `rtc0` (boot log 2018-07-02); power-on RTC reset initializes
  2014-08-21; userspace stock does `hwclock -w --utc` after `date -s` and forces 2018 if year
  < 2018. So system time is real after RTC is valid, but may be 2014/2018 on a reset/fresh
  unit; with the 2025 threshold the clock is shown dim/absent until time is set (the sketch's
  intended "no time yet" behavior: `face.h:967`, widgets). **Open** product decision whether
  to accept 2018+ as valid on HiBy; code can set `HALO_CLOCK_VALID_MIN` to epoch of 2018-07-01
  (`1530403200`) if we prefer showing RTC time.
- Setting the time: `PopkaWatch.ino:157-164` already registers command `time <unix>` and on
  `!__EMSCRIPTEN__` calls `settimeofday((timeval){(time_t)t,0}, nullptr)`; the Linux port's
  command channel can feed it (also `date`/`hwclock` shell or NTP later). Requires root? app is
  launched by root init hook (`ARCHITECTURE.md` rcs S92) — verify capability on device.
  `settimeofday` on 3.10/musl 64-bit time_t is **Open** (test with `fbtest`-style probe).
- Compatibility shim for sketch's non-Emscripten WiFi references: define inert
  `hclk_synced/hclk_scan_req/hclk_state/hclk_tz[48]/hclk_ssid/hclk_pass/hclk_nets/hclk_good/
  hclk_handle=nullptr/hclk_every/hclk_hold/hclk_busy`, plus
  `hclk_scan_asked()->false`, `hclk_wait_joined(...)->false`, `hclk_status()` no-op logging
  (proposal `HaloClock.h`). This lets `sysset.h`, `power.h`, `wxapp.h`, `shade_rect.h` compile
  when `FN_WIFI=1` without defining the real WiFi symbols; `hclk_state=0`/`hclk_ssid=""` gives
  a cosmetic "Waiting"/"Not set" WiFi row. If the minimal music sketch disables WiFi
  (`FN_WIFI=0`), note `wifiscan.h` still includes `<WiFi.h>` on Linux unless that path is
  patched/guarded; and `wxfetch.h` (FN_WIFI=1) requires `HaloHttp.h` → WiFi/lwip/ArduinoJson —
  these are sketch-subset/port decisions (item 8/11), not solved by `HaloClock.h` alone.
- `halo_clock_online(fn, every_s)` is a no-op (no network); `halo_clock_network` no-op. If
  weather/radio come later, implement a real board clock/task rather than the shim.

### 4.10 Zig C++ / musl notes

- `zig c++ 0.17.1` with `-target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static
  -std=gnu++17 -pthread` successfully compiles and links the proposal headers plus a synthetic
  program using `std::map/std::string/std::vector`, `String`, `Serial`, `Preferences`,
  `esp_partition`, and `pthread_create` (host compile only, output in temp, never executed;
  ELF 32-bit LSB MIPS32 rel2 static, `0x70001005` family; 3.5 MB unstripped for the synthetic
  test; use `-s`/`--gc-sections` for final).
- `-std=gnu++17` defines `_GNU_SOURCE` under zig clang (checked via preprocessor):
  `strlcpy`/`strlcat` are therefore declared and link (`zig` musl `string.h:84-87`; linkage
  tested with a tiny C++ program). The sketch uses `strlcpy`/`strlcat` 87 times.
- libc++ is available in zig's target sysroot; `std::map/string/vector` link statically.
  Avoid C++ exceptions/RTTI assumptions? libc++ works with default settings; no
  `std::filesystem` (not needed; would add size and may need older-kernel APIs).
- `inline` C++17 variables/functions used in proposal (`Serial`, `esp_timer_get_time`,
  `millis`, `Preferences` statics, `esp_partition` last-map global) rely on C++17 ODR merging;
  do not downgrade to `gnu++14`. If the port prefers the `halo_web.cpp` pattern (definitions in
  `halo_hiby.cpp`), keep `millis`/`micros`/`esp_timer_get_time`/`esp_random`/`Serial` defined
  in exactly one place and remove the inline definitions from the shim to avoid ODR/duplicate
  symbols.
- Kernel 3.10 / old syscalls: `clock_gettime(CLOCK_MONOTONIC)` is proven on device
  (`fbtest.c:33`); avoid `getrandom(2)`; `pthread_create` on 3.10 static musl is **Open**
  (plan already assumes `-pthread`; test in a host-side probe or device test by claude).
- 32-bit `uint32_t`/`long`/`size_t` assumptions: `Serial` has overloads for `unsigned` and
  `unsigned long`; `size_t` is `unsigned int` on 32-bit MIPS, so both resolve; keep both to
  avoid ambiguity on host 64-bit sim builds. `String` uses `int`/`unsigned`/`long`/`unsigned
  long` constructors, matching Arduino.
- `pgm_read_*` direct dereferences assume LE memory (MIPS LE o32): matches board.

---

## 5. Mandatory vs optional shim surface (rectangular music-player subset)

Mandatory for *any* Linux/HiBy build of Halo sketch + drawing half:

| surface | why / evidence |
|---|---|
| `millis`, `micros`, `esp_timer_get_time` | sketch/timing (`face.h`, `device.h`, `halo_ui.cpp`, `Halo.h:721`) |
| `constrain`, `min`, `max`, `sq`, `radians`, `degrees`, `PI` | drawing/UI/music decode (`halo_draw.cpp`, `halo_ui.cpp`, `music.h:126-127`) |
| `PI`/`abs`/`fminf` via `<math.h>` | drawing |
| `String` (minimal) | `HaloClock.h:104,181`, `HaloHttp.h:53` if HaloClock/HaloHttp included; cheap to provide |
| `Serial` (`print`/`println`/`printf` at least) | `PopkaWatch.ino:180`, `hello.h:40`, `live.h:35`, `halo_ui.cpp:269-297` |
| `Preferences` + persistence | `player.h:64,468-469`, `muapp.h:88-89`, `settings.h`, `sysset.h` etc.; `getString/putString` if real HaloClock |
| `esp_partition` (at least compile) | `music.h:16,84,91,137,159` when `!__EMSCRIPTEN__`; null is enough for no flash tracks |
| `HaloClock.h` (system clock) | `PopkaWatch.ino:26-33,173`, `face.h` clock; `hclk_*` stubs if `FN_WIFI=1` sketch compiled |
| `xTaskCreatePinnedToCore`+`vTaskDelete` | `sound.h:35-40` (`snd_begin`); without it no `halo_audio_begin` |
| `heap_caps_malloc/calloc/free/realloc` | `music.h:70,89,151`, `shade_round.h:226`, `device.h`/ports |
| `DIRAM`/`IRAM_ATTR`/`PROGMEM` etc empty | headers in drawing/sketch |
| `esp_random` | `face.h:511` |
| `portMUX_TYPE`/ENTER/EXIT | `live.h`, `radio_net.h`, `wxapp.h` headers (even if single thread) |
| `std::swap`/`<utility>` | `upager.h:618-624`, `stars.h:61-63`, `launcher.h:55`, `face.h:1136` |

Optional / only if wider sketch features are compiled:

| surface | used by | recommendation |
|---|---|---|
| `heap_caps_aligned_alloc/calloc` | video, ports, `s3_lcd4b_display.cpp:528` | provide (proposal) |
| `heap_caps_get_total_size/min_free`, `temperatureRead`, `getCpuFrequencyMhz`, `uxTaskGetNumberOfTasks`, `ulTaskGetIdleRunTimeCounterForCore` | `device.h` HAS_ABOUT/CHARGE branch, `halo_core.cpp` | provide stubs (proposal) if About/Power layers retained; else set `FN_ABOUT/FN_CHARGE 0` in generated config |
| `xTaskCreatePinnedToCoreWithCaps` | `music_sd.h:418`, `radio_net.h:602-603`, `video_hw.h:591`, `video_net.h:394` | provide alias to pthread create (proposal) or omit those files |
| `Serial.setTimeout/setRxBufferSize/readBytes` | `video_hw.h:907-929` | provide stubs (proposal) |
| `vTaskNotifyGiveFromISR`, `xTaskGetCurrentTaskHandle`, `ulTaskNotifyTake`, `xTaskNotifyGive` | real HaloClock/WiFi/ISR ports; sketch sysset calls no-op with null handle | provide no-op/thread-local versions (proposal); real condvar if real tasks need it |
| `RTC_NOINIT_ATTR`, `esp_task_wdt_*`, `esp_log*`, `freertos/*` | `ports/esp32_common/halo_core.cpp` | not compiled by the Linux port; do not shim |
| WiFi `WiFi.h`, `esp_sntp.h`, `NetworkClient`, `lwip/netdb.h`, `ArduinoJson` | `HaloHttp.h`, `wxfetch.h`, `wifiscan.h`, real `HaloClock.h` | not in shim; disable/guard in sketch subset or write a separate Linux WiFi implementation later |
| SD card / `music_sd.h` | `HALO_SD_CS` boards | not in shim; HiBy port reads real files/library via its own code |
| `esp_cpu_get_cycle_count` accuracy | profiler `hp_on` only (`halo_ui.cpp:546-548`) | approximate via `µs*CPU_MHZ` (proposal) |

Port vs shim boundary: `halo_hiby.cpp` (item 11) implements `halo_begin`/`halo_loop`,
`halo_us`/`halo_ms` virtual frame clock, `halo_command`/`halo_logf`/`halo_serial_binary`,
`halo_touch_samples`, `hf_finger_t`, `hb`, all `Halo.h` hardware functions, plus frame/touch/
ALSA/AXP/CW sysfs. The shim must **not** implement those; it only supplies the Arduino/ESP-IDF
stand-ins listed above. In the web split, `halo_web.cpp` implements the port half and the shim
is pure headers; keep the same split (proposal is header-only except `Serial` inline var).

---

## 6. Proposed files (`app/halo/proposal/halo-shim/`)

All marked “PROPOSAL (unbuilt, static analysis only: halo-shim item 6)”.

| file | highlights |
|---|---|
| `README.md` | drop-in usage, flags, don't-define-`__EMSCRIPTEN__`, don't-redefine time/Serial in port |
| `Arduino.h` | real `millis`/`micros` (from `esp_timer.h`), `nanosleep` delays/`sched_yield`, `String`, stdout `WebSerial` with flush + extra stubs, pthread FreeRTOS tasks/mutexes, aligned heap + `/proc/meminfo` + ESP stubs, `esp_random` from `/dev/urandom`, `HALO_SHIM_CPU_MHZ=1008` |
| `esp_timer.h` | `clock_gettime(HALO_SHIM_CLOCK=CLOCK_MONOTONIC)` µs, per-process `t0`, int64 no wrap |
| `HaloClock.h` | system clock, `TZ`, `HALO_CLOCK_VALID_MIN=1735689600` (override), inert `hclk_*`/helper stubs, no WiFi |
| `Preferences.h` | file `/data/hibyui/halo.prefs` (`HALO_PREFS`/`HALO_PREFS_PATH` override), binary CRC32 format, temp+fsync+rename, read-only enforced, `getString/putString`, all typed/bytes methods |
| `esp_partition.h` | adds `DATA_SPIFFS`; null by default; optional `HALO_PART_FFAT/HALO_PART_SPIFFS/HALO_PART_FILE` read-only file backing; malloc-based mmap single mapping; no `/dev/mtd*` |

Validation performed by this role (static/host only): `zig c++ 0.17.1 -target
mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static -O2 -std=gnu++17 -pthread`
compiled and linked a synthetic `check.cpp` exercising `Arduino.h` + `Preferences.h` +
`esp_partition.h` (with `-Wall -Wextra`, no warnings) and a synthetic `clock.cpp` exercising
`HaloClock.h` (with a stub `Halo.h` defining `LOG`); binaries were never executed. This
confirms zig c++ compatibility of the headers (not of the full PopkaStudio sketch or HiBy
device behavior).

---

## 7. Evidence & confidence

| claim | evidence | confidence |
|---|---|---|
| shim headers shadow board/Arduino headers in web build | `studio/engine/build.sh:59` include order; `build.sh:11-12`; `shim/HaloClock.h:1-2`; `halo_web.cpp:17-49` | Observed |
| web `millis`/`micros`/`esp_timer_get_time` come from page clock; `esp_random` deterministic xorshift | `halo_web.cpp:34-49`, `~468` | Observed |
| web `delay`/`yield` are no-ops; tasks don't run; `pdFAIL` | `shim/Arduino.h:44-46,108-120` | Observed |
| `Serial` = stdout; `halo_logf` flushes only non-`\n` lines | `shim/Arduino.h:60-84`; `halo_web.cpp:22,227-235` | Observed |
| `min/max` are `std::min/max` | `shim/Arduino.h:15-21`; `halo_draw.cpp` uses | Observed |
| no `String` class in shim; 3 users in tree | shim files (full reads); `HaloHttp.h:53`, `HaloClock.h:104,181`, `video_net.h:330` | Observed |
| `Preferences` is in-memory map; no `getString/putString`; `ro_` not checked in `clear/remove` | `shim/Preferences.h:12-22,24-29,62-71` | Observed |
| `esp_partition` lacks `DATA_SPIFFS`; `music.h` needs it when `!__EMSCRIPTEN__` | `shim/esp_partition.h:6-23`; `music.h:15-16,34-36,81-87,91` | Observed |
| `sound.h` starts audio via `xTaskCreatePinnedToCore` on non-Emscripten | `sound.h:14-44` | Observed |
| web build doesn't compile `music.h` flash path / sound task / `device.h` real branch | `music.h:52-68`; `sound.h:29-43`; `device.h:23-31,281-332`; `__EMSCRIPTEN__` guard list (grep) | Observed |
| sketch non-Emscripten references `hclk_*`; `SS_WIFI` requires `FN_WIFI` and `!__EMSCRIPTEN__` | `sysset.h:89,106-115,192`; `power.h:695-696`; `wxapp.h:18`; `shade_rect.h:293`; `radio_net.h:112-125` | Observed |
| `wxfetch`/`wifiscan`/`HaloHttp` need WiFi/lwip/ArduinoJson on Linux | `wxfetch.h:7-8`; `wifiscan.h:10-11`; `HaloHttp.h:10-14`; `PopkaWatch.ino:26-33,40` | Observed |
| HiBy kernel/CPU/toolchain | `ARCHITECTURE.md:11,241`; `app/README.md:50-52`; `app/player/build.sh:6`; `verify-a.md:95` | Observed (verify-a built only) |
| `clock_gettime(CLOCK_MONOTONIC)` works on device | `app/test/fbtest.c:33`; `app/player/port/disp.c:26`; `MEASURED-DISPLAY.md` | Observed |
| HiBy RTC is jz-rtc only; hctosys; reset default 2014; stock date/hwclock | `docs/re/k23-rtc.md:17-23` | Observed |
| `/data` UBIFS writable, `/tmp` tmpfs, factory reset wipes `/data`; S8 path rule | `docs/re/b48-init.md:15,265,282-287`; `ARCHITECTURE.md:146,219` | Observed |
| `Preferences` persistence path choice `/data/hibyui/halo.prefs` | design choice consistent with S8; supervisor directory creation unverified | Inferred |
| pthread-backed `xTaskCreate` needed for sound and works on HiBy | needed by `sound.h:35-40`; `-pthread` planned in repo; no device pthread test found | Inferred/Open |
| zig c++ accepts proposal headers | local host compile/link of synthetic tests (this role) with zig 0.17.1 target mipsel-linux-musleabihf; not run | Observed (compile) |
| `String`/`settimeofday`/kernel 3.10 time64 behavior on device | not tested | Open |

---

## 8. Open questions / risks for claude (item 11) and on-device verification

1. **Sketch compile strategy on Linux** — `__EMSCRIPTEN__` must stay undefined, so `sound.h`
   audio task, `music.h` flash path, `device.h` real branch, `ss_WIFI`/`wxfetch`/`wifiscan`
   become live. Decide per item 8/11: either (a) disable `FN_WIFI/FN_ABOUT/FN_CHARGE/FN_RADIO`
   in the generated config and patch/guard `wifiscan.h`/`music.h`/`device.h` for the Linux
   build, or (b) provide WiFi/lwip/ArduinoJson stubs or a real HiBy network layer. The shim
   proposal makes `HaloClock.h` compile-safe for `FN_WIFI=1` UI references, but does not
   provide `WiFi.h`/`HaloHttp.h` dependencies.
2. **Which sketch/music source** — minimal rectangular music player (item 8) may use
   `player.h`/`music.h` (HWM1 IMA ADPCM via `esp_partition`) or the HiBy ALSA library/player.
   Confirm with item 11; if HWM1 demo tracks are wanted, decide the file path for
   `HALO_PART_FFAT`/`HALO_PART_SPIFFS` (e.g. `/data/halo/music.hwm` or SD). Default stub gives
   zero tracks.
3. **`HaloClock` validity on a HiBy** — threshold 2025-01-01 matches real HaloClock, but a fresh
   RTC (2014) or stock-startup 2018 will show no/dim time until something calls `settimeofday`
   or `date`. Decide whether to lower `HALO_CLOCK_VALID_MIN` to 2018-07-01, and how the music
   player sets initial time (command `time`, RTC/NTP, or accept dim).
4. **`settimeofday` under musl 64-bit time on kernel 3.10** — verify on device; fallback
   `/bin/date`/`hwclock` via shell or 32-bit-safe syscall wrapper. Also confirm root capability
   of the player process/hook.
5. **`CLOCK_MONOTONIC` vs `CLOCK_BOOTTIME` across suspend** — if the HiBy port uses `echo mem`
   suspend (`p43-power.md`), `CLOCK_MONOTONIC` pauses while suspended; verify timer/sleep
   expectations in Halo `halo_sleep` bookkeeping and choose via `-DHALO_SHIM_CLOCK`.
6. **Static musl pthreads on 3.10** — test `xTaskCreatePinnedToCore` path (sound init) on
   device; verify libc++ + pthread static binary size/RSS (target budget ~57 MB free RAM;
   unstripped synthetic 3.5 MB, final with `-s` smaller). If pthread is unavailable, patch
   `snd_begin` to call `halo_audio_begin` without `vTaskDelete(nullptr)`.
7. **`Preferences` file directory lifecycle** — ensure `/data/hibyui` exists before first run
   (supervisor/package); verify UBIFS atomic rename/fsync behavior and how many bytes are
   written per settings change (battery history `hist`/`plug` sizes; `settings.h:399-400`).
   Confirm read-only `begin(..., true)` semantics against sketch callers (`radio.h:259`,
   `steps.h:80`, `HaloClock.h:180`) and whether returning true for missing namespace is okay.
8. **Full-sketch `std::swap` / libc++ header availability** — `std::swap` is used by sketch
   (`upager.h:618-624`) but web build gets it transitively; proposal adds `<utility>`. Verify a
   full sketch compile (not just synthetic) with zig c++ once item 11 assembles the file list.
9. **`esp_cpu_get_cycle_count` accuracy** — proposal approximates `µs*1008`; only affects
   `hp_on` profiler numbers (`halo_ui.cpp:546-548`), not rendering. If profiler is used for
   performance work, use the real X1000 cycle counter or `CLOCK_MONOTONIC_RAW`.
10. **`Serial` output destination** — stdout may be redirected by the `/ui_data/player`
    supervisor to `/tmp` (tmpfs, lost on reboot, `b48-init.md:15,265`) or adb; the sketch's
    `hello`/`live` editor commands expect a host tool on the command port, which the HiBy port
    does not yet expose. Decide whether logs go to stdout, a `/tmp/halo.log` fd, or a ring
    buffer in `halo_hiby.cpp`.
11. **`esp_partition` file mmap on 32-bit `uintptr_t` handle** — proposal stores a single
    malloc pointer in an inline global and ignores the 32-bit handle value; safe for
    `music.h`'s single mapping on MIPS32, but not a general mmap emulation. If multiple
    simultaneous maps are needed later, keep a small table or map actual `mmap()` fd/length.
12. **No on-device verification by this role** — all device-touching steps belong to claude
    (per brief); this report is static plus host-only compile validation of the proposal.

---

## 9. Quick reference: shim API surface (for item 11 implementation)

Include path order: `-I app/halo/proposal/halo-shim -I <PopkaStudio>/lib/Halo/src` (shim first).
Required compile flags: `-std=gnu++17 -pthread` (plus existing `-O2`, `-static`,
`-mcpu=mips32r2+nomadd4`, target flags).

```cpp
// Provided by proposed shim (inline, header-only):
uint32_t millis(); uint32_t micros(); int64_t esp_timer_get_time();
void delay(uint32_t ms); void delayMicroseconds(uint32_t us); void yield();
struct WebSerial { ... }; extern/inline WebSerial Serial;
class String { ... };
extern "C++" using std::min; using std::max;
class Preferences { begin/end/clear/remove/isKey/put*/get*/putString/getString/putBytes/getBytes... };
const esp_partition_t *esp_partition_find_first(type, subtype, label);
int esp_partition_read(...); int esp_partition_mmap(...); void esp_partition_munmap(...);
bool halo_clock_valid(); void halo_clock_begin(const char *tz, const char*=nullptr, const char*=nullptr);
void halo_clock_online(void(*)(), uint32_t); void halo_clock_network(const char*, const char*);
// inert hclk_* statics for non-Emscripten sketch paths
```

Port (`halo_hiby.cpp`, item 11) still owns: `halo_begin`, `halo_loop`, `halo_us`, `halo_ms`,
`halo_command`, `halo_logf`, `halo_serial_binary`, `halo_touch_samples`, `hf_finger_t`,
`hb`, `halo_damage*`, `halo_brightness`, `halo_display_on/is_on`, `halo_sleep/wake/asleep/
woke`, `halo_battery`, `halo_audio_*`, `halo_i2c_*`, `halo_boot_*`, `halo_motion/steps/imu_*`,
`halo_asleep`, trace stubs/impl, and does **not** redefine `millis/micros`/
`esp_timer_get_time`/`esp_random`/`Serial` when using the inline proposal.
