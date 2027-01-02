# ui2-r12-data — round 12 data interface, AirPlay/DLNA, live source API, sound ids

Owner: `ui2-r12-data`. Files written (only these + this report):

- `app/halo/port/ui/halo_ui_data.h`
- `app/halo/port/ui/halo_ui_data_fake.cpp`
- `app/halo/port/ui/halo_ui_data_core.cpp`
- `app/halo/port/reports/ui2-r12-data.md`

No edits to `app/core`, other UI modules, hosttest, vendor/Halo, build.sh,
assets/ui2 or docs/ui2. No commits/pushes, no device/adb.

Labels: **verified** = ran on this host; **observed** = read in source;
**not run** = not tested on the player.

## 1. AirPlay / DLNA settings are real

Both providers:

- `HUI_SET_AIRPLAY_ON` / `HUI_SET_DLNA_ON` defs: `disabled = 0`, `note = NULL`,
  label `AirPlay` / `DLNA`, keys `airplay_on` / `dlna_on`, `HUI_SET_TOGGLE`
  0..1, default 0.  `hui_setting_get/set` work in both providers.
- Core adapter `cfg_for_setting` already mapped both to `CFG_AIRPLAY_ON` /
  `CFG_DLNA_ON`; `pl_set_setting` applies them (core services call
  `svc_airplay`/`svc_dlna`).  `hui_get_caps` now sets `airplay = dlna = 1`.
  `hui_get_services` copies `svc.airplay` / `svc.dlna` reporter-running flags
  unchanged.
- Fake `hui_get_caps`: `airplay = dlna = g_wifi_supported` (default 1);
  `hui_fake_set_radio_caps(bt, wifi)` semantics unchanged, so `wifi = 0` makes
  airplay/dlna caps 0 and back to 1 restores them.
- Fake `hui_get_services`: `airplay` / `dlna` = 1 iff the setting is on **and**
  `g_wifi_supported` **and** `g_wifi_link == HUI_LINK_CONNECTED`.
  `hui_setting_set` for either id stores/clamps the value regardless of Wi-Fi
  state, emits `HUI_EV_SETTING` (value = setting id) and `HUI_EV_SERVICES`.
  Enabling while Wi-Fi is off keeps the running flag 0; connecting Wi-Fi
  (`hui_wifi_connect`) already emits `HUI_EV_SERVICES`, and the flags then read
  1.  Wi-Fi off/disconnect/radio-cap change also emits `HUI_EV_SERVICES` and
  clears both running flags.  `hui_settings_reset()` resets both settings to 0
  (and radios off) and clears the running flags.
- Status line data for the settings UI (exact fields):
  - `hui_services app.services` (`hui_get_services`): `uint8_t airplay`,
    `uint8_t dlna` (receiver running flags above), `hui_link wifi`
    (`HUI_LINK_CONNECTED` required), `char wifi_ssid[33]`.
  - `hui_live_info app.live` (`hui_get_live_info`): `uint8_t kind`
    (`HUI_LIVE_AIRPLAY` / `HUI_LIVE_DLNA`), `uint8_t playing` (1 while a stream
    plays), `char title[128]` / `artist[128]`.
  - `hui_caps` (`hui_get_caps`): `uint8_t wifi`, `airplay`, `dlna` for
    disabling the row when unsupported.
  - `hui_setting_get(HUI_SET_AIRPLAY_ON / _DLNA_ON)`: switch state.
  - Proposed text mapping: caps 0 -> unavailable; setting 0 -> Off; setting 1
    and `services.wifi != HUI_LINK_CONNECTED` -> `Needs Wi-Fi`; running flag 1
    with `live.kind` matching and `live.playing` -> `Playing` (+ title);
    running flag 1 otherwise -> `Ready R3PRO` (AirPlay) / ready text (DLNA);
    setting 1 + Wi-Fi connected + running flag 0 -> `Starting...` while the core
    helper comes up.

## 2. External source API (`hui_live_info`)

Public header (`halo_ui_data.h`):

```c
typedef struct hui_live_info {
  uint8_t kind;            /* hui_live: NONE/USB/AIRPLAY/DLNA */
  uint8_t playing;         /* 1 playing, 0 paused/stopped */
  uint8_t can_pause, can_prev, can_next, can_seek; /* 1 if transport works */
  char title[HUI_TEXT], artist[HUI_TEXT], format[64];
  int64_t position_ms, duration_ms; /* <0 unknown */
} hui_live_info;
void hui_get_live_info(hui_live_info *out);
const char *hui_live_source_name(uint8_t kind); /* "USB DAC"/"AirPlay"/"DLNA"/"" */
```

Host layout (verified with a temp program): `kind@0`, `playing@1`,
`can_pause@2`, `can_prev@3`, `can_next@4`, `can_seek@5`, `title@6`,
`artist@134`, `format@262`, `position_ms@328`, `duration_ms@336`, size 344.

### Fake provider

- Added `FakeLive g_live` (cleared by `hui_init()` and `hui_shutdown()`) and
  test hooks (exported symbols; no-ops in the core adapter):
  ```c
  void hui_fake_set_live_info(uint8_t kind, int playing, int can_pause,
                              int can_prev, int can_next, int can_seek,
                              const char *title, const char *artist,
                              const char *format, int64_t position_ms,
                              int64_t duration_ms);
  void hui_fake_clear_live(void);
  ```
  Flags are normalised to 0/1, strings copied/truncated/NUL-terminated; times
  are stored as given.  `kind == HUI_LIVE_NONE` clears the whole snapshot.
  Hooks are silent (no `HUI_EV_LIVE`); position does not advance on `hui_tick`.
- `hui_get_live_info` copies the snapshot (zero/kind NONE after clear).
- `hui_get_playback` while `kind != HUI_LIVE_NONE`: `live = kind`, `state =
  playing ? HUI_ENG_PLAYING : HUI_ENG_PAUSED`, `track_id = 0`, `index = -1`,
  `count` stays the local queue length, `position_ms` / `duration_ms` come from
  the snapshot.  The local queue/state are untouched and show again on clear.
- `hui_get_services` for `HUI_LIVE_USB`: `jacks |= HUI_JACK_USB_DAC`,
  `usb_mode = HUI_USB_DAC`, `usb_connected = 1`.  Non-USB live does not alter
  jacks/USB.  `hui_get_caps().usb_dac = 1` while USB live, else 0.
- `hui_live_source_name`: `USB DAC`, `AirPlay`, `DLNA`, otherwise `""`.

### Core adapter and weak fallback

`hui_get_live_info` calls the core `pl_get_live_info` through a weak symbol
declared with a local identifier and asm label so it still links when an older
core has no such symbol and resolves to the strong core symbol when present.
`player_api.h` now declares `pl_live_info` / `pl_get_live_info` (follow-up
#943), and `halo_ui_data_core.cpp` carries `static_assert`s comparing
`UiLiveInfoAbi` with the real `pl_live_info` for sizeof, alignof and every
field offset:

```cpp
struct UiLiveInfoAbi {           // layout checked against pl_live_info
  svc_live kind;                 // 4-byte enum
  uint8_t playing, can_pause, can_prev, can_next, can_seek;
  char title[128], artist[128], format[64];
  int64_t position_ms, duration_ms;
};
extern "C" void ui_pl_get_live_info(UiLiveInfoAbi *out)
    __asm__(UI_PL_GET_LIVE_INFO_ASM) __attribute__((weak));
```

`UI_PL_GET_LIVE_INFO_ASM` is `_pl_get_live_info` on `__APPLE__` (Mach-O leading
underscore), otherwise `pl_get_live_info` (ELF/device).  Verified against the
declared `pl_live_info` on host and MIPS target: `kind@0`, `playing@4`,
`can_pause@5`, `can_prev@6`, `can_next@7`, `can_seek@8`, `title@9`,
`artist@137`, `format@265`, `position_ms@336`, `duration_ms@344`, alignof 8,
sizeof **352**.  (The follow-up note said size 360, but the compiler layout is
352: `format` ends at 329, padded to 336 for int64 alignment, +16 for the two
times = 352; the static_asserts pin this.)  A `uint8_t kind` variant would be
size 280 / `title@6`, so #910's `svc_live kind` layout is used.

When the symbol is present, fields are copied (flags normalised 0/1, strings
through `copy_str`).  When it is null, fallback reads `pl_get_status`:
`kind = play.live`, `playing = (state == ENG_PLAYING)`, `can_* = 0`, strings
empty, `position_ms = play.position_ms`, `duration_ms = play.duration_ms`.
`hui_live_source_name` is implemented identically in both providers.

## 3. Sound settings ids (appended after existing 42; old enum values fixed)

`HUI_SET_COUNT` is now **57** (was 43).  Existing `0..42` values are unchanged;
`HUI_SET_AIRPLAY_ON == 41`, `HUI_SET_DLNA_ON == 42`.

| id | enum | key | kind / range / step / def | label | unit |
|---|---|---|---|---|---|
| 43 | `HUI_SET_WIDTH` | `stereo_width` | SLIDER 0..200 / 1 / 100 | `Stereo Width` | `%` |
| 44 | `HUI_SET_SPEED` | `speed` | SLIDER 50..200 / 1 / 100 | `Speed` | `%` |
| 45 | `HUI_SET_FADE_MS` | `fade_ms` | SLIDER 0..3000 / 100 / 0 | `Fade on Skip` | ` ms` |
| 46 | `HUI_SET_TONE_ON` | `tone_on` | TOGGLE 0..1 / 1 / 0 | `Listening Sliders` | NULL |
| 47 | `HUI_SET_TONE_0` | `tone_temperature` | SLIDER -200..200 / 1 / 0 | `Temperature` | `""` |
| 48 | `HUI_SET_TONE_1` | `tone_deep_bass` | SLIDER -200..200 / 1 / 0 | `Deep Bass` | `""` |
| 49 | `HUI_SET_TONE_2` | `tone_bass` | SLIDER -200..200 / 1 / 0 | `Bass` | `""` |
| 50 | `HUI_SET_TONE_3` | `tone_thickness` | SLIDER -200..200 / 1 / 0 | `Thickness` | `""` |
| 51 | `HUI_SET_TONE_4` | `tone_vocal` | SLIDER -200..200 / 1 / 0 | `Vocal` | `""` |
| 52 | `HUI_SET_TONE_5` | `tone_female` | SLIDER -200..200 / 1 / 0 | `Female` | `""` |
| 53 | `HUI_SET_TONE_6` | `tone_sibilance_low` | SLIDER -200..200 / 1 / 0 | `Sibilance Low` | `""` |
| 54 | `HUI_SET_TONE_7` | `tone_sibilance_high` | SLIDER -200..200 / 1 / 0 | `Sibilance High` | `""` |
| 55 | `HUI_SET_TONE_8` | `tone_impulse` | SLIDER -200..200 / 1 / 0 | `Impulse` | `""` |
| 56 | `HUI_SET_TONE_9` | `tone_air` | SLIDER -200..200 / 1 / 0 | `Air` | `""` |

All 14 rows in both providers have `option_count = 0`, `options = NULL`,
`disabled_options = 0`, `disabled = 0`, `note = NULL`.  Defs are identical in
fake and core, and match `settings_keys.h` keys/ranges/defaults for
`CFG_WIDTH`, `CFG_SPEED`, `CFG_FADE_MS`, `CFG_TONE_ON`, `CFG_TONE_0..9`.

- Fake: generic slider/toggle handling clamps to min/max, stores, returns the
  stored value and emits `HUI_EV_SETTING` (value = setting id).
  `hui_settings_reset()` restores all defaults and emits events.
- Core: `cfg_for_setting` maps all 14 ids to their `CFG_*` ids (verified via
  `pl_set_setting` capture).  Toggles clamp in the adapter before
  `pl_set_setting`; `pl_set_setting` clamps sliders/persists.
- `hui_setting_def` layout is unchanged: `id`, `key`, `label`, `kind`,
  `min/max/step/def`, `option_count`, `options`, `disabled_options`, `unit`,
  `disabled`, `note`.  Slider page helper notes for the settings owner:
  `slider_page_info` yields `def/min/max/step/value`; unit strings are `"%"`
  (no space: `100%`), `" ms"` (leading space: `0 ms`), `""` (plain signed
  number for tone), `NULL` for toggle.  The existing settings `refresh_slider`
  only formats `BALANCE`, `VOLUME_MAX`, `IDLE_OFF_MIN`, `TZ_MINUTES`; the new
  slider rows need generic value text from `def->unit` (and `+` sign for tone
  if desired).  `def->note` is NULL, so the existing footer falls through with
  no note line.

## 4. Verification

**Verified on this host (strict `-Wall -Wextra -Wpedantic
-Wno-unknown-pragmas`):**

```text
c++ -std=gnu++17 -O2 -c halo_ui_data_fake.cpp              -> rc=0, 0 warnings
c++ -std=gnu++17 -O2 -DHALO_UI_DATA_CORE_ADAPTER -I app/core/include
  -c halo_ui_data_core.cpp                                 -> rc=0, 0 warnings
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static ...
  fake and core                                             -> rc=0, 0 warnings
```

- Symbol parity (host `nm`, `hui_*` exports): **97 = 97**, `diff` empty.
  New exports: `hui_get_live_info`, `hui_live_source_name`,
  `hui_fake_set_live_info`, `hui_fake_clear_live`.
- Temp host fake harness (linked only with `halo_ui_data_fake.o`): **387
  checks, 0 fails**, covering:
  - AirPlay/DLNA defs enabled/labels/keys/defaults; fake caps default 1;
    radio `hui_fake_set_radio_caps(bt, 0)` makes both caps 0 and `(1, 1)`
    restores; services flags 0 with Wi-Fi off/idle/unsupported, 1 only after
    Wi-Fi `CONNECTED` and setting on; setting works while Wi-Fi off; setting
    emits `HUI_EV_SETTING` + `HUI_EV_SERVICES`; connecting/disconnecting Wi-Fi
    updates flags; reset clears both.
  - Live info: default NONE/zeros; source names; AirPlay playing, DLNA paused
    with caps/times, USB DAC with services jacks/mode/connected and caps
    `usb_dac`; fake hook silent; `hui_get_playback` overrides live/state/
    track_id 0/index -1/count local/position/duration and restores local queue
    on clear; `hui_fake_clear_live` and `hui_init` clear.
  - All 14 new sound defs (keys/labels/kinds/min/max/step/def/unit/enabled/
    defaults), set/get/event per id, clamp checks, reset restores defaults.
  - Enum stability checks: 41/42 unchanged, new ids 43..56, count 57.
- Temp host core harness (core adapter + full `pl_*` stubs):
  - Fallback link (weak undefined resolves to 0; on macOS needs
    `-Wl,-undefined,dynamic_lookup` for the test binary): **376 checks, 0
    fails**: 57 defs present/id==index, AirPlay/DLNA enabled, all 14 sound
    mappings call `pl_set_setting` with the right `CFG_*` and store/get,
    toggle clamps, core caps airplay/dlna=1, services copy, live fallback
    values from `pl_get_status`, source names.
  - Strong-symbol link with a temp `pl_get_live_info` definition: **375
    checks, 0 fails**, including field copy of kind/playing/caps/title/artist/
    format/times through the weak symbol.
- Layout check: hand-written `_Static_assert`s of the #910 ABI passed on host
  and MIPS target (size 352, offsets above); `hui_live_info` host layout
  measured (size 344, offsets above).
- `HIBY_BUILD_DIR=<tmp> HIBY_CORE=1 app/halo/port/build.sh host --compile-only`
  -> rc=0, 28 sources (only pre-existing vendor `HALO_INLINE` warning).
- `HIBY_BUILD_DIR=<tmp> HIBY_CORE=1 app/halo/port/build.sh mips --compile-only`
  -> rc=0, 28 sources (same pre-existing vendor warning).
- Weak symbol mechanism checked on ELF/MIPS static link with `zig`: missing
  weak symbol links as null (`MIPS_WEAK_NONE_LINK_OK`) and with a definition
  resolves/calls it (`MIPS_WEAK_DEF_LINK_OK`).  Compiled `core_mips.o` shows
  `w *UND* pl_get_live_info`.
- Full `HIBY_CORE=1` **mips link** with `HIBY_CORE_BUILD=1` before core landed
  the symbol (app/core at HEAD 76111de, no `pl_get_live_info`):
  `REMOTE_BUILD=off HIBY_CORE_BUILD=1 HIBY_CORE_VARIANT=mips build.sh mips`
  -> rc=0, 262 core objects/8 programs, 28 port sources, static
  `.../mips/hibyui` linked.  This confirms the weak undefined
  `pl_get_live_info` resolves to 0 in the device-ABI static link and the
  fallback path is what gets linked without the symbol.  (A first attempt with
  the default `third_party/remote/run` path failed because the remote build
  helper could not reach its build host; `REMOTE_BUILD=off` built locally.)

**Follow-up #943 (player_api.h now declares `pl_live_info`/`pl_get_live_info`):**

- Added `static_assert`s in `halo_ui_data_core.cpp`: `sizeof`, `alignof` and
  all 12 field offsets of `UiLiveInfoAbi` equal `pl_live_info` from
  `player_api.h`.  Strict host `c++` and `zig c++ -target
  mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static` with
  `-DHALO_UI_DATA_CORE_ADAPTER` -> rc=0, 0 warnings.
- Measured/asserted actual `pl_live_info` layout (host and MIPS target): size
  352, align 8, offsets `kind@0 playing@4 can_pause@5 can_prev@6 can_next@7
  can_seek@8 title@9 artist@137 format@265 pos@336 dur@344`.
- `HIBY_CORE=1` host and MIPS `--compile-only` re-run -> rc=0, 28 sources each
  (only pre-existing vendor `HALO_INLINE` warning).
- Core harness re-run with real `pl_live_info` strong definition: strong-symbol
  link 375 checks / 0 fails, fallback 376 checks / 0 fails.
- Real host link/run with app/core `plain` build:
  `REMOTE_BUILD=off CORE_OUT=... app/core/build.sh plain` -> rc=0, 262 objects,
  8 programs (`libcore.a` has `T _pl_get_live_info`).  Linking the temp main +
  `core_host.o` + `libcore.a` -> rc=0; `nm` shows `T _pl_get_live_info`; runtime
  `hui_get_live_info` printed `kind=0 playing=0 caps=0/0/0/0 title='' pos=-1
  dur=-1`, `weak_resolved_to_real_core=1`.  (The fallback returns `pos=0` from
  zeroed `pl_get_status`, so `pos=-1` proves the real core
  `pl_get_live_info` was called through the weak alias.)
- Full `HIBY_CORE=1` MIPS link/build on the current tree with the real core
  symbol: `REMOTE_BUILD=off HIBY_CORE_BUILD=1 HIBY_CORE_VARIANT=mips
  build.sh mips` -> rc=0, 262 core objects/8 programs, 28 port sources;
  `libcore.a` contains `T pl_get_live_info` and linked `hibyui` has
  `g hui_get_live_info` and `g pl_get_live_info`.

**Not run / gaps:**

- Not tested on the device/adb, nor with QuickJS/hosttest/UI renders (other
  agents own those).  UI status line, Sound rows, Now Playing external screen
  and transport calls were not rendered here.
- Core DSP effect of the new settings (`stereo_width`, `speed`, `fade_ms`,
  `tone_*`) was not exercised on device; this report covers the catalogue,
  fake values/events and core `pl_set_setting` mapping only.
- Fake live snapshot is static: `position_ms` does not advance with `hui_tick`,
  and fake transport calls do not change `playing`/caps (the `can_*` flags are
  advisory from the hook).  Fake hooks do not push `HUI_EV_LIVE`; core
  `PL_EV_LIVE` (value `svc_live`, 0 ended) is mapped by `hui_poll_event`.
- With the current core (`player_api.h` declares `pl_live_info` and
  `libcore.a` defines `pl_get_live_info`) the weak alias resolves to the strong
  core symbol on host (verified by link/run) and MIPS static link (verified by
  `nm`/`objdump`).  The fallback remains for older cores without the symbol:
  on ELF/MIPS static link an unresolved weak symbol resolves to 0; on macOS a
  host executable linked against such an older core would still need
  `-Wl,-undefined,dynamic_lookup` for the test binary (not needed with current
  core).
- `pl_live_info` layout is now compile-time pinned against the real header via
  `static_assert`s, so any future core struct change fails the adapter build
  rather than silently disagreeing.
