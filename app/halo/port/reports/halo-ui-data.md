# halo-ui-data — UI data interface and fake provider (#454 item 3)

Owner: `halo-ui-data`. Files owned and written:

- `app/halo/port/ui/halo_ui_data.h`
- `app/halo/port/ui/halo_ui_data_fake.cpp` (default provider)
- `app/halo/port/ui/halo_ui_data_core.cpp` (compile-guarded `player_api.h` adapter skeleton)
- `app/halo/port/reports/halo-ui-data.md`

Static/host only: no adb, no device, no emulator, no flashing. No LVGL, no
Rockbox/GPL code, no on-screen test buttons, no pedometer/ebook. `~/hub/PopkaStudio`
was read-only and untouched; no other owned files were modified.

## 1. Design and contract

`halo_ui_data.h` is the one header every round-2 UI screen includes for data. It
includes only `<stddef.h>` and `<stdint.h>` (no core headers, no Halo headers, no
libc I/O). All symbols have C linkage and the `hui_` prefix; types use `hui_*`
struct names (getter functions are named `hui_get_*` where the old name collided
with a struct name). All actions are non-blocking, return `HUI_OK` (0) or a
negative `HUI_ERR_*` whose values equal `CORE_ERR_*`, and strings are fixed-size
UTF-8, always NUL-terminated.

- `HUI_TEXT = 128`, `HUI_PATH = 512` equal `CORE_TEXT` / `CORE_PATH`.
- `hui_state`, `hui_repeat`, `hui_codec`, `hui_port`, `hui_out_mode`,
  `hui_lib_kind`, `hui_lib_sort`, `hui_link`, `hui_usb_mode`, `hui_live`,
  `hui_event_type` and `HUI_JACK_*` have the same numeric values as the matching
  core types; `hui_query`, `hui_row`, `hui_track`, `hui_playback`, `hui_event`,
  `hui_services`, `hui_scan_status`, `hui_bt_device`, `hui_wifi_net` mirror the
  corresponding core fields.
- UI flow: `hui_init()` once in setup; each frame call `hui_tick(dt_ms)` and drain
  `while (hui_poll_event(&ev)) {}`; read state/catalog/list rows and call action
  functions. Lists: `hui_list_open()` -> wait/poll `HUI_EV_LIST` (fake is immediate,
  core is async) -> `hui_list_count()` / `hui_list_rows()` -> `hui_list_close()`.
  Up to 8 lists open; handles stay valid until closed.
- The fake provider is built by default by `build.sh`. `halo_ui_data_core.cpp` is
  an empty TU unless `-DHALO_UI_DATA_CORE_ADAPTER` is defined, so the default
  build does not need `app/core` headers. With the define, it compiles against
  `app/core/include/player_api.h` only (no link to core yet).

## 2. Full `pl_*` mapping (`app/core/include/player_api.h`)

### 2.1 Functions

| `halo_ui_data.h` | Core adapter call (`player_api.h`) | Notes |
|---|---|---|
| `hui_init()` | `pl_init(NULL)` | clears adapter list table |
| `hui_shutdown()` | `pl_shutdown()` | |
| `hui_tick(dt_ms)` | no-op | engine advances itself; drain `hui_poll_event` |
| `hui_poll_event(ev)` | `pl_poll(&pe)` | converts `pl_event`; a `PL_EV_LIST` event also records `id` -> row count/error from `value` |
| `hui_get_playback(out)` | `pl_get_status(&st)` | fills `hui_playback` from `pl_status` + `eng_status` |
| `hui_get_track(id,out)` | `pl_get_track(id,&lt)` | converts `lib_track` -> `hui_track` |
| `hui_play/pause/toggle/stop/next/prev/seek` | same-named `pl_*` | pass result through |
| `hui_set_volume(pct)` | `pl_set_volume(pct)` | capped by `CFG_VOLUME_MAX` in core; fake caps too |
| `hui_set_shuffle(on)` | `pl_set_shuffle(on)` | |
| `hui_set_repeat(r)` | `pl_set_repeat((eng_repeat)r)` | |
| `hui_play_list(list,row,shuffle)` | `pl_play_list(list,row,shuffle)` | `list` is a handle from `hui_list_open`; `PL_EV_LIST` must have been polled for core lists to be ready |
| `hui_play_item(kind,id,shuffle)` | `pl_play_item((lib_kind)kind,id,shuffle)` | |
| `hui_enqueue(kind,id,where)` | `pl_enqueue((lib_kind)kind,id,(pl_where)where)` | `HUI_QUEUE_LAST = -1`, `HUI_QUEUE_NEXT = -2` match `pl_where` |
| `hui_queue_rows(first,n,out)` | `pl_queue_rows(first,n,tmp)` | converts rows in chunks |
| `hui_queue_jump/move/remove/clear` | same-named `pl_*` | |
| `hui_list_open(q)` | `pl_list_open(&lib_query)` | copies `hui_query` fields into `lib_query` |
| `hui_list_count(list)` | `PL_EV_LIST` `value` | stored when `hui_poll_event` sees `PL_EV_LIST` for that handle |
| `hui_list_rows(list,first,n,out)` | `pl_list_rows(list,first,n,tmp)` | converts `lib_row` -> `hui_row` |
| `hui_list_letter(list,ch)` | `pl_list_letter(list,ch)` | |
| `hui_list_close(list)` | `pl_list_close(list)` | also clears adapter table entry |
| `hui_art(art,px)` | `pl_art(art,px)` | px one of 64/120/240/360; pointer valid until next `pl_poll` |
| `hui_scan(force)` / `hui_scan_cancel()` | `pl_scan(force)` / `pl_scan_cancel()` | |
| `hui_get_scan_status(out)` | `pl_scan_status(&st)` | converts `lib_scan_status` |
| `hui_set_favorite(track,on)` | `pl_set_favorite(track,on)` | |
| `hui_playlist_new(name)` | `pl_playlist_new(name)` | id or 0; `PL_EV_LIBRARY` gives new id |
| `hui_playlist_rename/delete/add/remove/move/export` | same-named `pl_playlist_*` | `add` maps `(playlist,(lib_kind)kind,id)` |
| `hui_get_setting_def(id)` | provider catalogue (no `pl_*`) | static label/range/options table; numeric `id` is a `hui_setting_id` (adapter maps to `cfg_id`, not equal numerically) |
| `hui_setting_get(id)` | `pl_setting(cfg_id)` | special cases in 2.3 |
| `hui_setting_set(id,value)` | `pl_set_setting(cfg_id,value)` | returns value after limits; `HUI_VALUE_INVALID` on bad/disabled id |
| `hui_settings_reset()` | `pl_settings_reset()` | |
| `hui_eq_preset_count()` | loop `pl_eq_preset_name(i)` until NULL | 10 presets expected |
| `hui_eq_preset_name(preset)` | `pl_eq_preset_name(preset)` | |
| `hui_eq_preset_bands(preset,out)` | `pl_eq_preset_bands(preset,out)` | 10 `int16_t` bands, 0.1 dB |
| `hui_get_caps(out)` | derived from `pl_get_services` + conservative zeros | see section 3; no capability query in `player_api.h` |
| `hui_get_services(out)` | `pl_get_services(&svc)` | converts `svc_status` -> `hui_services` |
| `hui_bt_enable/scan/devices/pair/connect/disconnect/forget` | same-named `pl_bt_*` | devices converted from `svc_bt_device` |
| `hui_wifi_enable/scan/networks/connect/forget` | same-named `pl_wifi_*` | networks converted from `svc_wifi_net` |
| `hui_set_usb_mode(mode)` | `pl_usb_mode((svc_usb_mode)mode)` | |
| `hui_card_eject(card)` | `pl_card_eject(card)` | |
| `hui_sleep_timer(minutes)` | `pl_sleep_timer(minutes)` | 0 cancels |
| `hui_power_off()` / `hui_reboot()` / `hui_set_clock(sec)` | `pl_power_off()` / `pl_reboot()` / `pl_set_clock(sec)` | |
| `hui_get_storage(out)` | `pl_get_services` cards/card_free/card_size | `internal_ok`/internal sizes stay 0 (no API) |
| `hui_get_about(out)` | no `pl_*` | fixed product strings; no version/serial API in `player_api.h` |
| `hui_get_diagnostics(out)` | `pl_get_services` battery/charging/usb_power | voltage/memory/CPU/fps/uptime live outside `player_api.h`; fill from `halo_diagnostics.h` / `halo_system.h` when wiring |

### 2.2 Field mapping

`hui_playback` <- `pl_status` / `eng_status`:

| `hui_playback` | core |
|---|---|
| `state`, `track_id`, `index`, `count`, `position_ms`, `duration_ms`, `shuffle`, `repeat`, `codec`, `out`, `out_rate`, `bit_perfect`, `dsp_bypassed`, `live`, `underruns` | `pl_status.play.*` (`state`, `id`, `index`, `count`, `position_ms`, `duration_ms`, `shuffle`, `repeat`, `codec`, `out`, `out_rate`, `bit_perfect`, `dsp_bypassed`, `live`, `underruns`) |
| `file_rate`, `file_bits`, `file_channels` | `pl_status.play.file.rate`, `.bits`, `.channels` |
| `volume`, `volume_fixed`, `port` | `pl_status.volume`, `pl_status.volume_fixed`, `pl_status.port` |

`hui_track` <- `lib_track`: `id`, `album_id`, `artist_id`, `art`, `favorite`,
`has_lyrics`, `codec`, `bitrate`, `duration_ms`, `file_size`, `path`;
`title/artist/album/album_artist/genre/composer` <- `tags.*`;
`year/track_no/disc_no` <- `tags.*`; `rg_*` <- `tags.rg.*`;
`file_rate/file_bits/file_channels` <- `fmt.rate/bits/channels`. Fields
`start75/len75` are not needed by the UI screens (omitted from `hui_track`).

`hui_row` <- `lib_row`: exact field names (`id`, `kind`, `art`, `duration_ms`,
`count`, `track_no`, `favorite`, `missing`, `letter`, `title`, `subtitle`).
The UI forms `"N songs"` from `count`; for folders `kind` is `HUI_LIB_FOLDERS`
or `HUI_LIB_SONGS` as in `lib_row`.

`hui_query` <- `lib_query`: `kind`, `parent_kind`, `parent`, `sort`, `search`.
`hui_scan_status` <- `lib_scan_status`; `hui_services` <- `svc_status` (same
field names, `bt`/`wifi` cast to `hui_link`); `hui_bt_device` <-
`svc_bt_device`; `hui_wifi_net` <- `svc_wifi_net`; `hui_event` <- `pl_event`
(`type` cast, `id`, `value`, `text`).

`hui_caps`, `hui_storage_info`, `hui_about_info`, `hui_diagnostics` have no
1:1 core struct; see section 3 for what the adapter fills and what remains for
`halo-system` / `halo-diagnostics`.

### 2.3 Settings catalogue mapping

`hui_setting_id` values are their own enum; the adapter maps each to a `cfg_id`
where one exists (`cfg_for_setting`). `HUI_SET_*` numeric values are not `CFG_*`
values. Ranges/defaults mirror `settings_keys.h` (each row documents its core
key). The catalogue is static in both providers (`halo_ui_data_core.cpp` repeats
the labels/options for the adapter build; keep them in sync until extracted).

| `hui_setting_id` | key | kind / range / options (fake defaults) | core mapping |
|---|---|---|---|
| `HUI_SET_EQ_ON` | `eq_on` | toggle 0..1 (0) | `CFG_EQ_ON` |
| `HUI_SET_EQ_PRESET` | `eq_preset` | choice 0..9 (0): Flat, Rock, Pop, Jazz, Classical, Dance, Bass, Treble, Vocal, Custom | `CFG_EQ_PRESET`; fake copies preset bands into B0..B9; adapter uses `pl_eq_preset_*` |
| `HUI_SET_EQ_B0..B9` | `eq_31, eq_62, eq_125, eq_250, eq_500, eq_1k, eq_2k, eq_4k, eq_8k, eq_16k` | slider -120..120 step 1 (0), unit `0.1 dB` | `CFG_EQ_B0..CFG_EQ_B9` |
| `HUI_SET_DSD_MODE` | `dsd_mode` | choice 0..2 (0): Convert to PCM, DoP, Native DSD; `disabled_options = 0x6` in fake+adapter | `CFG_DSD_MODE`; DoP/native stay disabled until D1/D2 checks pass |
| `HUI_SET_GAIN` | `gain` | choice 0..1 (0): Low (-6 dB), High | `CFG_GAIN` |
| `HUI_SET_DAC_FILTER` | `dac_filter` | choice 0..3 (2): Fast filter Low latency, Fast filter Phase compensated, Low filter Low latency, Low filter Phase compensated | `CFG_FILTER` (stock four labels from `p36-alsa-gain.md`) |
| `HUI_SET_BALANCE` | `balance` | slider -10..10 step 1 (0), unit `dB` | `CFG_BALANCE` |
| `HUI_SET_VOLUME_MAX` | `volume_max` | slider 0..100 step 1 (70), unit `%` | `CFG_VOLUME_MAX`; lowering clamps current volume |
| `HUI_SET_GAPLESS` | `gapless` | toggle 0..1 (1) | `CFG_GAPLESS` |
| `HUI_SET_REPLAYGAIN` | `replaygain` | choice 0..2 (0): Off, Track, Album | `CFG_REPLAYGAIN` |
| `HUI_SET_SHUFFLE` | `shuffle` | toggle 0..1 (0) | `CFG_SHUFFLE`; fake keeps `hui_playback.shuffle` in sync |
| `HUI_SET_REPEAT` | `repeat` | choice 0..2 (0): Off, All, One | `CFG_REPEAT`; mirrors `pl_repeat` |
| `HUI_SET_USB_MODE` | `usb_mode` | choice 0..2 (0): Storage, USB DAC, Charge only; **disabled row** in fake+adapter | `CFG_USB_MODE` + `pl_usb_mode()` |
| `HUI_SET_BT_ON` | `bt_on` | toggle 0..1 (0); **disabled row** | `CFG_BT_ON` (+ `pl_bt_enable`) |
| `HUI_SET_BT_CODEC` | `bt_codec` | choice 0..4 (0): Auto, SBC, AAC, LDAC, UAT, **disabled row** | `CFG_BT_CODEC` |
| `HUI_SET_WIFI_ON` | `wifi_on` | toggle 0..1 (0); **disabled row** | `CFG_WIFI_ON` (+ `pl_wifi_enable`) |
| `HUI_SET_SLEEP_TIMER` | `sleep_timer` | choice 0..5 (0): Off, 15, 30, 45, 60, 90 min | value is option index; adapter maps to minutes -> `pl_sleep_timer(mins)` and stores `CFG_SLEEP_MIN`; get uses `svc_status.sleep_left_s` + `CFG_SLEEP_MIN` |
| `HUI_SET_LANGUAGE` | `language` | choice 0..6 (0): English, Deutsch, Español, Français, Italiano, Polski, Русский; note "UI text is English only" | UI-only; not in core (`CORE-SPEC`: languages are UI); fake stores index; adapter keeps a local `g_language` (not persisted) |
| `HUI_SET_SCAN_AUTO` | `scan_auto` | toggle 0..1 (1) | `CFG_SCAN_AUTO` |
| `HUI_SET_RESCAN` | `rescan` | action ("Scan card for music") | `get` returns scan running 0/1; `set` calls `pl_scan(1)` / `hui_scan(1)` |
| `HUI_SET_STORAGE` | `storage` | info | use `hui_get_storage()` |
| `HUI_SET_ABOUT` | `about` | info | use `hui_get_about()` |
| `HUI_SET_DIAGNOSTICS` | `diagnostics` | info | use `hui_get_diagnostics()` (fake synthetic; live screen may also use `halo_diag_read()` from `halo_diagnostics.h`) |

`hui_setting_get` returns `HUI_VALUE_INVALID` (`INT32_MIN`) for bad ids and
disabled rows; `hui_setting_set` returns the stored value after clamping/limits,
or `HUI_VALUE_INVALID` if the id/row/option is disabled. Disabled choices must
not be offered; `disabled_options` is a bitmask over option indices.

## 3. Capabilities and unavailable features (explicitly disabled)

Both fake and adapter are conservative: a feature is only enabled when the
provider can actually serve it.

| `hui_caps` | Fake | Adapter (current skeleton) |
|---|---|---|
| `bt`, `bt_codecs` | 0; `HUI_SET_BT_ON`/`BT_CODEC` rows disabled; `hui_services().bt = HUI_LINK_UNAVAILABLE`; `hui_bt_*` return `HUI_ERR_UNSUPP` | 0; settings rows disabled; calls pass to `pl_bt_*` only if UI ignores caps; enable after B1–B3 checks |
| `wifi` | 0; `HUI_SET_WIFI_ON` disabled; `services.wifi = HUI_LINK_UNAVAILABLE`; `hui_wifi_*` -> `HUI_ERR_UNSUPP` | 0; enable after W1/W2 checks |
| `airplay`, `dlna` | 0 | 0 |
| `usb_storage`, `usb_dac`, `usb_charge` | 0; `HUI_SET_USB_MODE` disabled; `hui_set_usb_mode()` -> `HUI_ERR_UNSUPP` | 0; enable after U1/U2 checks |
| `dsd_dop`, `dsd_native` | 0; `HUI_SET_DSD_MODE.disabled_options = 1|2` (only Convert to PCM selectable) | 0; same option mask; native/DoP off until D1/D2 |
| `lineout`, `balanced`, `spdif` | 0 (no output routing in fake) | derived from `svc_status.jacks` bits |
| `card_sd`, `card_udisk` | `card_sd=1` for synthetic storage preview, `card_udisk=0`; `hui_card_eject` -> `HUI_ERR_UNSUPP` | from `svc_status.cards` |
| `storage_info`, `about`, `diagnostics` | 1 (preview screens; values marked `synthetic=1`) | 1; `storage` from `svc_status`, `about` static, `diagnostics` partial from `svc_status` |
| `mic`, `pedometer`, `ebook` | 0 (never shown as working) | 0 |

Fake `hui_get_services()` reports battery `-1` (unknown), no jacks/cards,
`bt`/`wifi` `HUI_LINK_UNAVAILABLE`, sleep timer from its own countdown. Fake
`hui_get_storage()` / `hui_get_about()` / `hui_get_diagnostics()` set
`synthetic = 1`; fake diagnostics sample: 78% / 3950 mV, 56 MiB RAM, 1008 MHz,
59.0 fps, uptime from ticks. `hui_power_off()`, `hui_reboot()`,
`hui_card_eject()` return `HUI_ERR_UNSUPP` in fake rather than pretending.

## 4. Fake library and behaviour (`halo_ui_data_fake.cpp`)

Pure in-memory, no heap allocation, no libc file/socket I/O (only `string.h` and
`snprintf` for the fake path string). Reset by `hui_init()`.

### 4.1 Data

- **56 tracks**: the same invented track/artist/album table as the previous
  `halo_music_ui.cpp`; IDs `1..56` in title order. Each track: FLAC, 44.1 kHz,
  16-bit stereo, duration from table, generated year/track/disc, genre from its
  album, path `/Music/<album>/<title>.flac`.
- **6 artists** IDs `2001..2006` (Nova Field, Mira Lakes, Juniper Vale,
  Kite Harbour, The Quiet Engine, Rowan and the Sea) with counts/durations.
- **6 albums** IDs `1001..1006` (Open Skies, Paper Lanterns, Slow Motion, Tidal
  Hours, Static Bloom, Northbound) with artist, count, duration.
- **6 genres** IDs `3001..3006`: Indie Pop, Indie Folk, Dream Pop, Electronic,
  Ambient, Indie Rock mapped per album.
- **Folder tree**: root folder ID `4001` "Music"; album folders IDs
  `4002..4007` (children of root, album order). Query `FOLDERS` with `parent=0`
  returns the root; parent `4001` returns 6 album folders; parent `4002+i`
  returns that album's songs as `HUI_LIB_SONGS` rows (folders before songs in a
  folder list). `collect_tracks(FOLDERS, id)` gives all songs for root/all
  albums.
- **Playlists** IDs `5001..5004`: Late Night (5), Road Trip (6), Focus (5),
  Sunday Morning (6); new playlists start at `5005`. Mutable in memory
  (`new/rename/delete/add/remove/move`); max 16 playlists x 64 tracks;
  `export` returns `HUI_ERR_UNSUPP` (fake does no file I/O) and emits a notice.
- **Favourites**: every 6th track (`i % 6 == 0`: 10 tracks initially); toggle via
  `hui_set_favorite`.
- **Recent played**: seeded 8 tracks `{34,19,47,3,22,8,51,29}` newest first; any
  track start moves it to front (max 20), preserves order. **Recent added**:
  reverse title order (newest first).
- **Queue**: up to 128 track IDs; play order stored; starts empty, stopped.
  `hui_play_list` flattens a song list (or plays the songs of a tapped album /
  artist / folder / playlist row); `hui_play_item` resolves any list kind;
  `hui_enqueue` supports LAST/NEXT; shuffle is a deterministic LCG keeping the
  chosen song first. `queue_rows` returns rows in play order.
- **Search**: `hui_query.search` is a case-insensitive substring match inside
  title / artist / album (songs) or row title/subtitle; works with any list
  kind and parent query. Example: `"rain"` matches 5 fake songs including
  `"Evening Train"` (substring rule).
- **List rules**: up to 8 open handles (returns 0 when full), up to 128 rows per
  list; `hui_list_open` emits `HUI_EV_LIST` with id=handle and value=count;
  sorting by title asc/desc or source order for added sorts; playlist/folder
  rows preserve their native order; letter rail `hui_list_letter` matches
  `'A'..'Z'`/`'#'` on the first character; `hui_list_close` frees the slot.
- **Empty kinds**: `COMPOSERS`, `FORMATS`, `RADIO` return 0 rows in fake.

### 4.2 Playback, scan, timers, events

- Fake playback: `STOPPED` initially, no track; `hui_play()` on empty queue
  loads all 56 songs and starts track 1; `hui_tick(dt_ms)` advances position
  while playing and handles track end per repeat (ONE restarts, ALL wraps,
  OFF stops + `QUEUE_END` + `STATE`); `hui_prev()` restarts after 3 s like
  `pl_prev`; seek clamps; volume capped by `HUI_SET_VOLUME_MAX` (default 70,
  fake initial volume 60); volume/mute updates emit `VOLUME`.
- Events: fixed 32-entry ring; oldest dropped when full. Actions emit
  `TRACK`/`STATE`/`QUEUE`/`QUEUE_END`/`VOLUME`/`LIST`/`SCAN`/`LIBRARY`/`SETTING`/
  `SLEEP_DUE`/`NOTICE`; `hui_poll_event` returns 1/0.
- Fake scan: `hui_scan()` sets running, folder `/Music`; `hui_tick` advances
  16 files per 100 ms, emits `SCAN` each step and `LIBRARY` at completion
  (60 files / 56 tracks, ~400 ms); `hui_scan_cancel()` stops and emits `SCAN`.
- Sleep timer: choice options map to 0/15/30/45/60/90 minutes; countdown in
  `hui_tick`, reflected in `hui_services().sleep_left_s`; expiry pauses playback
  and emits `SLEEP_DUE`; `hui_sleep_timer(0)` cancels.
- Settings reset restores all defaults (EQ bands flat, filter 2, max volume 70,
  gapless on, etc.).
- `hui_get_scan_status` returns the fake scan progress.

### 4.3 Fake limitations (clearly fake, not fake hardware)

- No art (`hui_art` returns NULL), no lyrics, no radio/Composers/Formats rows.
- Fake `hui_get_services` battery/charging/jacks/cards are unknown/0; the UI
  still reads real battery via Halo's `halo_battery()` / `halo_system.h`.
- Fake store/about/diagnostics are synthetic sample values (`synthetic=1`).
- Fake playlist export returns `HUI_ERR_UNSUPP` (no file I/O).
- Fake power off/reboot/card eject return `HUI_ERR_UNSUPP`.

## 5. Core adapter skeleton notes (`halo_ui_data_core.cpp`)

- Enabled only with `-DHALO_UI_DATA_CORE_ADAPTER`; includes only
  `"halo_ui_data.h"` + `"player_api.h"` (plus `<string.h>`), no core `.c` link
  required for compile check. Default build compiles it as an empty TU.
- `hui_query`/`hui_row`/`hui_track` conversion is explicit field-by-field (no
  struct casting); list row count is learned from `PL_EV_LIST`, so the UI must
  poll events while lists are open (fake lists are immediate).
- Capabilities are conservative zeros until core/device checks pass; modify
  `hui_get_caps` as each service check goes green. Catalogue disabled rows
  (`BT`, `WiFi`, `USB`, DoP/native DSD) mirror that.
- `HUI_SET_LANGUAGE` has no core api (UI-only); adapter stores it in memory.
- `hui_get_services` maps `svc_status`; `hui_get_storage` maps card bits/size;
  `hui_get_about` uses fixed product strings; `hui_get_diagnostics` fills only
  `svc_status` battery/charging/usb_power. For live diagnostics fields (voltage,
  memory, CPU, fps, uptime) wire `halo_diagnostics.h` (`halo_diag_read`) or
  `halo_system.h`; `halo_diagnostics.h` already exists and exposes per-group ok
  flags and formatting helpers. Fake `hui_get_diagnostics` stays a compact
  snapshot for UI layout tests only (`synthetic=1`).
- Adapter catalogue repeats the static labels/options; keep in sync with fake
  (or later move the shared table to a provider-independent catalog file).

## 6. Verification (exact commands + output)

Direct compile with strict warnings (no warnings from our files):

```text
$ clang++ -std=gnu++17 -Wall -Wextra -Wpedantic -I app/halo/port/ui \
    -c app/halo/port/ui/halo_ui_data_fake.cpp -o .../hui_fake.o
HOST_FAKE_WARN_CLEAN
$ zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 \
    -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -I app/halo/port/ui \
    -c app/halo/port/ui/halo_ui_data_fake.cpp -o .../hui_fake_mips.o
MIPS_FAKE_WARN_CLEAN
$ clang++ -std=gnu++17 -Wall -Wextra -Wpedantic -DHALO_UI_DATA_CORE_ADAPTER \
    -I app/halo/port/ui -I app/core/include \
    -c app/halo/port/ui/halo_ui_data_core.cpp -o .../hui_core.o
HOST_CORE_ADAPTER_COMPILE_OK
$ zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 \
    -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -DHALO_UI_DATA_CORE_ADAPTER \
    -I app/halo/port/ui -I app/core/include \
    -c app/halo/port/ui/halo_ui_data_core.cpp -o .../hui_core_mips.o
MIPS_CORE_ADAPTER_COMPILE_OK
$ clang++ -std=gnu++17 -Wall -Wextra -Wpedantic -I app/halo/port/ui \
    -c app/halo/port/ui/halo_ui_data_core.cpp -o .../hui_core_disabled.o
HOST_CORE_DISABLED_OK
```

Fake host functional test (throwaway temp harness, not in repo; checks every
list kind, search, folder tree, list handle limit/letter rail, track details,
playback/tick/seek/pause/repeat/prev, volume cap, shuffle/repeat, queue ops,
recent/favourite updates, playlist ops, all settings defs/options/disabled
bits, EQ presets/bands, sleep timer, scan/events, caps/services/storage/about/
diagnostics, unsupported actions):

```text
$ clang++ -std=gnu++17 -O2 -I app/halo/port/ui .../hui_fake_test.cpp \
    app/halo/port/ui/halo_ui_data_fake.cpp -o .../hui_fake_test && .../hui_fake_test
hui fake test: 0 failures
```

Full port build (our files are auto-collected by `build.sh`; `halo_diagnostics.cpp`
from another agent is also present and links):

```text
$ ./app/halo/port/build.sh host
... (4 patches applied; only pre-existing vendored halo_draw.cpp HALO_INLINE warning)
build.sh: compiled 14 sources for host
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/host/halo_host
rc=0
$ ./app/halo/port/build.sh mips
... (same vendor warning)
build.sh: compiled 14 sources for mips
build.sh: linked /Users/zeus/hub/hiby-r3-pro/app/halo/build/mips/hibyui
rc=0
```

`./app/halo/port/build.sh mips` produced the normal static MIPS32 rel2 ELF
`app/halo/build/mips/hibyui`. The adapter was compile-checked only (not linked
with `app/core`, which was not built in this task). No device/adb/emulator was
used; all compile checks are host or zig cross-compile only.

## 7. How `halo-music-ui-2` should use it

- Call `hui_init()` in `halo_music_ui_setup()` before opening lists/reading state.
- In tick: `hui_tick((uint32_t)(dt * 1000.0f + 0.5f))`; drain
  `while (hui_poll_event(&ev))` (invalidates lists on `LIBRARY`, updates scan
  UI, BT/WiFi lists, notices).
- Playback screen: `hui_get_playback()` once per frame; `hui_get_track(id, &tr)`
  for metadata; transport/volume/queue actions through `hui_*`.
- Library screens: build `hui_query` per screen:
  - Songs/Albums/Artists/Album artists/Genres/Playlists/Favourites/Recently
    played: `kind = ...`, `parent = 0`, `search = ""`.
  - Songs of an album/artist/genre/playlist/folder:
    `{HUI_LIB_SONGS, parent_kind, parent_id, sort, search}`.
  - Artist albums: `{HUI_LIB_ALBUMS, HUI_LIB_ARTISTS, artist_id, ...}`.
  - Folder browser: `{HUI_LIB_FOLDERS, HUI_LIB_FOLDERS, parent_id, ...}` with
    `parent=0` at top; rows can be `HUI_LIB_FOLDERS` (descend) or `HUI_LIB_SONGS`.
  - Search: any kind with `search` non-empty.
  Open one list per screen (keep handle while visible), close on leave; use
  `hui_list_letter()` for the A-Z/# rail; draw `row.subtitle` and form counts
  from `row.count`.
- Settings screens: iterate `HUI_SET_*` ids in your own grouping; read
  `hui_get_setting_def(id)` for label/kind/min/max/options/unit/disabled/note;
  skip/disable `disabled` rows and `disabled_options` bits; set value with
  `hui_setting_set(id,v)` and display `hui_setting_get(id)` (or the returned
  value). EQ presets: `hui_eq_preset_count()`, `hui_eq_preset_name()`,
  `hui_eq_preset_bands()`; EQ bands are `HUI_SET_EQ_B0..B9`.
- Capabilities: call `hui_get_caps()`; when a flag is 0 show the feature
  disabled ("Unavailable") and do not present its action as working. Settings
  rows already carry `disabled`/`note` for BT/WiFi/USB and DSD option bits.
- Services screens: `hui_get_services()`, BT/WiFi device lists via
  `hui_bt_*`/`hui_wifi_*`, USB mode via `hui_set_usb_mode()`, sleep timer via
  `hui_sleep_timer()` or `HUI_SET_SLEEP_TIMER`, storage/about via
  `hui_get_storage()`/`hui_get_about()`, diagnostics via `hui_get_diagnostics()`
  (or `halo_diag_read()` for per-group live ok flags and formatting).
