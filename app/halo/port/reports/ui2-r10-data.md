# ui2-r10-data — round 10 data interface, settings catalogue and fake services

Owner: `ui2-r10-data`. Files written (only these + this report):

- `app/halo/port/ui/halo_ui_data.h`
- `app/halo/port/ui/halo_ui_data_fake.cpp`
- `app/halo/port/ui/halo_ui_data_core.cpp`
- `app/halo/port/reports/ui2-r10-data.md`

No edits to `app/core`, other UI modules, hosttest, Halo/vendor, display/system,
build.sh, assets/ui2 or docs/ui2. No commits/pushes, no device/adb. Core silent
default unchanged (`hui_init` silent policy and `hui_tick` log path untouched).

Labels: **verified** = ran on this host; **observed** = read in source; **not run**
= not tested on the player.

## 1. Setting catalogue additions (ids appended, existing ids unchanged)

All new rows were appended after `HUI_SET_DIAGNOSTICS`; `HUI_SET_COUNT` is now
**43**. Keys, ranges and defaults match `app/core/include/settings_keys.h`.
Both providers carry identical `kDefs` rows; `hui_setting_set` clamps/limits and
`hui_setting_get`/`hui_settings_reset` work in both.

| id | enum | key | kind / range / default | label / options | core mapping |
|---|---|---|---|---|---|
| 32 | `HUI_SET_RESUME` | `resume` | CHOICE 0..2 step 1, def 2 | `Resume`; `Off`, `Track`, `Track and position` | `CFG_RESUME` |
| 33 | `HUI_SET_UNPLUG_PAUSE` | `unplug_pause` | TOGGLE 0..1, def 1 | `Pause on Unplug` | `CFG_UNPLUG_PAUSE` |
| 34 | `HUI_SET_FOLDER_SKIP` | `folder_skip` | TOGGLE 0..1, def 1 | `Next Folder` | `CFG_FOLDER_SKIP` |
| 35 | `HUI_SET_KEYS_SCREEN_OFF` | `keys_screen_off` | TOGGLE 0..1, def 1 | `Keys with Screen Off` | `CFG_KEYS_SCREEN_OFF` |
| 36 | `HUI_SET_HEADSET_KEYS` | `headset_keys` | TOGGLE 0..1, def 1 | `Headset Keys` | `CFG_HEADSET_KEYS` |
| 37 | `HUI_SET_IDLE_OFF_MIN` | `idle_off_min` | SLIDER 0..120 step 1, def 5, unit `min` | `Player Off` (0 never) | `CFG_IDLE_OFF_MIN` |
| 38 | `HUI_SET_LED` | `led` | TOGGLE 0..1, def 1 | `Charging Light` | `CFG_LED` |
| 39 | `HUI_SET_CLOCK_24H` | `clock_24h` | TOGGLE 0..1, def 1 | `24-Hour Time` | `CFG_CLOCK_24H` |
| 40 | `HUI_SET_TZ_MINUTES` | `tz_minutes` | SLIDER -720..840 step 15, def 0, unit `min` | `Time Zone` | `CFG_TZ_MIN` |
| 41 | `HUI_SET_AIRPLAY_ON` | `airplay_on` | TOGGLE 0..1, def 0, **disabled** note `Unavailable` | `AirPlay` | `CFG_AIRPLAY_ON` |
| 42 | `HUI_SET_DLNA_ON` | `dlna_on` | TOGGLE 0..1, def 0, **disabled** note `Unavailable` | `DLNA` | `CFG_DLNA_ON` |

- Core adapter `cfg_for_setting` maps each new id to its `CFG_*`; `pl_set_setting`
  stores/persists all of them. `CFG_CLOCK_24H`/`CFG_TZ_MIN` have no special
  apply hook in `player.c`; the UI applies 24 h formatting and the timezone
  offset when displaying/setting the clock.
- AirPlay/DLNA stay grey in both providers: `hui_caps.airplay = hui_caps.dlna = 0`,
  `hui_get_services().airplay/.dlna = 0`, and the two defs have `disabled = 1`
  (`hui_setting_get/set` return `HUI_VALUE_INVALID`).
- Existing General/Screen/Sleep rows: Screen Off stays a UI display preference
  (not in `settings_keys.h`); the General six and Screen/Sleep Player Off/Light
  map to the ids above. The settings module now references these ids.
- Fake provider Bluetooth/Wi-Fi defs are enabled (`disabled = 0`) because the
  fake radios are now present; USB stays disabled in fake as before.

## 2. Clock helpers

- Added `int64_t hui_get_clock(void)`:
  - core adapter: `time(nullptr)` unix seconds (observed compile against
    `player_api.h` only).
  - fake: deterministic default `1798761601` (2027-01-01 00:00:01 UTC), then
    the last value set by `hui_set_clock`.
- `hui_set_clock` unchanged signature. Fake now accepts the same 2020-01-01 ..
  2037-12-31 range as `svc_set_clock` (`HUI_ERR_ARG` outside); clock survives
  `hui_settings_reset`.
- `halo_system`/`halo_diag` remain usable by UI for wall-clock formatting.

## 3. Services scanning

### Core adapter

`hui_get_services` copies `svc_status.bt_scanning` and
`svc_status.wifi_scanning` directly (observed at `halo_ui_data_core.cpp:705-706`);
`hui_get_caps` keeps `bt/bt_codecs/wifi = 1`, `airplay/dlna = 0`. Core service
logic handles its own scan end/error/radio-off clearing.

### Fake provider

- Caps default: `bt = bt_codecs = wifi = 1`, `airplay = dlna = 0` (persistent
  override `hui_fake_set_radio_caps(bt, wifi)`; 0 makes that radio
  `HUI_LINK_UNAVAILABLE`/`HUI_ERR_UNSUPP`, still persists across `hui_init`).
- Radios default OFF (`bt_on`/`wifi_on` reset to 0): links `HUI_LINK_OFF`,
  device/network lists empty (`hui_bt_devices`/`hui_wifi_networks` return 0).
- `hui_bt_scan(1)` / `hui_wifi_scan()`:
  - require the radio on (`HUI_ERR_STATE` when off; scanning flag cleared),
  - set `bt_scanning`/`wifi_scanning = 1` immediately and emit
    `HUI_EV_SERVICES`,
  - keep the previous list unchanged (empty at first) during the search,
  - use deterministic `hui_tick()` milliseconds: results publish only after
    **12000 ms** (`hui_fake_bt_scan_ms()` / `hui_fake_wifi_scan_ms()` report the
    remaining time),
  - at completion clear scanning, publish the list, emit `HUI_EV_BT_LIST` /
    `HUI_EV_WIFI_LIST` + `HUI_EV_SERVICES`.
- Clear rules: `hui_bt_scan(0)` cancels; `hui_setting_set(HUI_SET_BT_ON/WIFI_ON, 0)`,
  `hui_bt_enable(0)`/`hui_wifi_enable(0)`, `hui_fake_set_radio_caps(0, …)`,
  `hui_settings_reset()` and radio-off during a scan all clear scanning and
  empty the visible list. BT radio off drops unpaired scan-only devices and
  keeps paired ones (they return on next enable), mirroring core.
- BT scan results (audio/non-audio mixed to exercise UI sorting/greying):
  `Kite Phone` (audio=0), `Nova Buds` (audio=1), `Work Laptop` (audio=0),
  `Harbour Speaker` (audio=1). `hui_bt_pair(addr)` pairs **and connects**
  immediately (`services.bt = HUI_LINK_CONNECTED`, name/addr/codec); a
  `hui_bt_connect()` in the same frame returns `HUI_ERR_BUSY`, matching the
  device report. `hui_bt_disconnect`/`forget` update lists and services.
- Wi-Fi saved/scan model: `Home` (saved, in range -52 after a search) and
  `Cabin` (saved, absent from scan -> rssi 0 after a search, stays last).
  Before/during a scan only the saved networks are visible with `rssi = 0`,
  `saved = 1`; at the end sorted strongest first: `Home -52`, `Attic -67`
  (secured, unsaved), `Guest -79` (open), `Studio -86`, `Cabin 0` (saved last).
  `hui_wifi_connect` requires a password for a secured unsaved network, marks
  it saved/connected, sets SSID/IP `192.168.1.42`/RSSI; `hui_wifi_forget`
  clears saved/connected and removes an out-of-range saved row.
- `hui_get_services` fills link states, scanning flags, BT name/addr/codec,
  Wi-Fi SSID/IP/RSSI from fake state.

### Fake test controls added

- `hui_fake_set_radio_caps(int bt, int wifi)` — cap override (default 1,1).
- `hui_fake_bt_scan_ms()` / `hui_fake_wifi_scan_ms()` — remaining scan ms.
- `hui_fake_set_reset_result(int rc)` — return value of `hui_settings_reset()`
  (default `HUI_OK`; negative leaves state untouched and returns `rc`; persists
  across `hui_init`), requested by `ui2-r10-app` for Reset error dialog tests.
- Core adapter defines all three as no-ops/0 for symbol parity.

## 4. Verification

**Verified on this host (strict, `-Wall -Wextra -Wpedantic -Wno-unknown-pragmas`):**

```text
c++ -std=gnu++17 -O2 ... -c halo_ui_data_fake.cpp -> rc=0, 0 warnings
c++ ... -DHALO_UI_DATA_CORE_ADAPTER -I app/core/include -c halo_ui_data_core.cpp
  -> rc=0, 0 warnings
zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static ...
  fake and core -> rc=0, 0 warnings (objects 309,280 / 127,136 B)
```

- Proof of functionality: temporary host harness linked only with
  `halo_ui_data_fake.o`: **89 checks, 0 fails** covering all 11 new defs,
  defaults/clamps/get/set, AirPlay/DLNA disabled, clock default/set/range/reset,
  radio off lists/scan rejection, BT scan 12000 ms (11999 still scanning/empty,
  12000 results/event/cleared), pair-connects + same-frame connect BUSY,
  cancel/off clears/unpaired drop, paired persistence, WiFi saved rssi0 before
  scan, 12000 ms publish/sort/out-of-range Cabin last, password rule/connect
  fields/forget, caps 0 unavailable/UNSUPP. Reset error hook tested separately:
  default OK, negative returns error with `led` unchanged, restore resets.
- Symbol parity: host object exports match exactly (**93** `hui_*` symbols each,
  `comm -3` empty), including all new APIs and fake hooks.
- `HIBY_BUILD_DIR=<tmp> app/halo/port/build.sh smoke` -> rc=0 (host smoke ok,
  static MIPS smoke linked).
- `HIBY_BUILD_DIR=<tmp> HIBY_CORE=1 app/halo/port/build.sh host --compile-only`
  -> rc=0, 28 sources compiled (core adapter compiled; only pre-existing vendor
  `HALO_INLINE` macro warning).

**Hyperion `nice -n 10` `build.sh all`:** attempted; at that moment the shared
tree failed in concurrent `ui2_screens_settings.cpp` (`kPlayerOffOpts` /
`g_player_off_choice` undeclared while that module was mid-edit), not in any
owned file. Owned files were compiled strictly above. Not re-run after that
module settles.

Not run: device/adb, core-mode full link/run, full hosttest (hosttest owner
must add `hui_fake_set_radio_caps(0,0)`/restore around existing disabled
BT/Wi-Fi expectations or update them now that fake BT/Wi-Fi caps default to 1).
