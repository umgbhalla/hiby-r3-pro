# halo-ui-round5 — ROUND 5 UI (claude #591)

Owner: `halo-ui-round5` (round-5 swarm, claude #591). Date: 2027-01-02.

Owned and written files (only these):

- `app/halo/port/ui/halo_music_ui.cpp`
- `app/halo/port/ui/halo_music_ui.h`
- `app/halo/port/reports/halo-ui-round5.md`

Static/host only: no device, no adb, no emulator, no flashing, no git commit/push.
No changes to `halo_ui_data*`, `halo_hiby.cpp`, `hosttest/`, `app/core`, `build.sh`,
assets, `dumps/`, `emu/`, `re/ghidra-proj/`, `.bus/` or `~/hub/PopkaStudio`.
No new unit tests for state logic (#509). All round-3 features and test hooks are kept
(screen catalogue stays 38; existing named states and aliases keep working). Silent
default in `halo_ui_data_core.cpp` was not touched.

Coordination with `halo-data-round5` (trochia #595/#600/#601): their fake controls
(`hui_fake_set_delay_frames`, `hui_fake_set_large_library`,
`hui_fake_set_empty_library`, `hui_fake_set_scan_status`, `hui_fake_reset_stats`,
`hui_fake_art_requests`, `hui_fake_set_power_result`, `hui_fake_set_art_unavailable`)
and readiness helpers (`hui_list_ready`, `hui_art_pending`, `hui_lyrics_pending`) match
the semantics this UI uses. Confirmed: stale closed-list events are dropped by the
fake; `HUI_EV_ART` value > 0 means `hui_art()` now returns pixels; `HUI_EV_LIST`
value >= 0 is the row count, < 0 an error; delayed track info returns
`HUI_ERR_BUSY` until due; `hui_power_off()`/`hui_reboot()` default to
`HUI_ERR_UNSUPP` and can be injected.

## 1. What changed

### (1) Event messages: single 3 s bottom toast (`PLAY_ERROR` / `NOTICE`)

- `app_tick()` now handles `HUI_EV_PLAY_ERROR` and `HUI_EV_NOTICE` (previously dropped).
  `toast_push_event()` uses event `text` when non-empty; for empty text it builds a
  fallback with the error code: `HUI_EV_PLAY_ERROR` -> `Can't play this file (<code>)`,
  `HUI_EV_NOTICE` -> `<error label> (<code>)` or `Notice` when value is 0.
- `toast_push()` / `toast_tick()` keep one visible toast plus a bounded FIFO queue
  (4 entries, oldest queued dropped if full). The active toast lasts `TOAST_SHOW_MS =
  3000` ms using `halo_ms()`; a second event queues behind the current one and can
  never overlap it. Events are rolled before the queue is drained each tick.
- `add_toast()` draws an opaque `#181818` rounded panel x = 16..344, y = 412..472
  (60 px high), 18 px pure-white text at x = 32, fit 296 px. Text is wrapped to at
  most two lines (`wrap_toast_text()` uses `halo_text_width`), buffers are 96 bytes
  (event text is `char[64]`), and the second line still uses Halo fit/ellipsis.
- The toast is added at the end of every screen layout (Home, page/list, Search,
  Now Playing including queue/lyrics/no-track, and above the Settings confirm sheet)
  only for the top slot (`idx == halo_nav_depth()`). It is committed through normal
  Halo items, auto-dismisses via `halo_ms()`, and restores the pixels cleanly; touch
  hit testing under it is unchanged.

### (2) Settings end: Switch off / Restart with confirm sheet

- `kSetMenu` now ends with `Switch off` (mode -2) and `Restart` (mode -3) after
  `Reset settings`; existing rows 0..21 keep their indices, sizes, sliders and hit
  boxes (`SETTINGS_ROW_COUNT` is 24). Both rows are 64 px pitch, scroll and clip like
  the rest of Settings, and show `Unavailable` (dim, disabled) if that action failed
  during this visit to Settings.
- `page_activate_row()` opens the modal confirm sheet (`confirm_action =
  CONF_POWER_OFF` / `CONF_REBOOT`) without calling any power API. `page_update()`
  routes all input to `settings_confirm_update()` while the sheet is open:
  - Confirm button hit box x = 188..320, y = 252..308; Cancel x = 40..172, same y.
  - Only a tap release on Confirm (no drag/long press, no prior error) calls
    `hui_power_off()` or `hui_reboot()`.
  - Cancel, header back arrow, long-press on the header, drag release and taps
    outside the buttons all cancel/do nothing; the list is frozen while open.
  - Return `HUI_OK` closes the sheet. A negative result keeps the sheet open, shows
    `<Switch off|Restart> unavailable (<code>)` on the error line at y = 226, disables
    the Confirm button (dim, non-actionable) and marks that row `Unavailable` after
    the sheet closes. Re-entering Settings resets the per-visit error state.
- `add_confirm_sheet()` drawing: card x = 24..336, y = 136..336, radius 12,
  `#181818`; title 23 px at y = 166; message 18 px at y = 202; two 132 x 56 px
  buttons (>= 52 px target) at y = 252..308, Cancel `#303030`/pressed `#404040`,
  Confirm accent `#48A4F8` / pressed `#2F6FA8` or dim `#181818` when disabled.

### (3) Late/background answers on every screen

- **Lists (`SM_LIBRARY`)**: `slot_enter()` opens the handle, sets `list_answered =
  false` and count 0; no row read is attempted before the answer. `HUI_EV_LIST`
  matching the open handle marks it answered (value >= 0 copes with count 0; value
  < 0 stores an error). A per-tick `hui_list_ready()` fallback catches a ready list
  if its event was missed. Open/list-open failure -> `Library unavailable`.
  `HUI_EV_LIBRARY` refreshes the track and reopens active library lists with the
  same query so scan/playlist/favourite changes refill. `get_ui_row()` failure now
  draws a `Loading...` placeholder row instead of an error.
- **Covers**: album/playlist rows and Now Playing draw their placeholder tile until
  `hui_art()` returns pixels; `HUI_EV_ART` (value > 0) damages/redraws, and the next
  layout picks up the ready cover for visible rows only. Missing/never-ready art
  leaves the placeholder and never blocks the UI.
- **Lyrics**: added `LYR_WAIT_TRACK` when the lyrics panel is opened before track
  info is available (`Loading lyrics...`); once track info arrives it loads, and
  `HUI_EV_LYRICS` fills the cache (`Loading lyrics...` until then, value 0 ->
  `No lyrics for this track`, < 0 -> `Lyrics unavailable`). No reload loop.
- **Track info / playback**: `refresh_playback()` retries `hui_get_track()` every
  tick while a track id is known but the record is not available yet
  (`HUI_ERR_BUSY` in the delayed fake); Now Playing shows `Loading...` /
  `Opening track` instead of `Nothing playing` while loading. `HUI_EV_TRACK`,
  `HUI_EV_STATE`, `HUI_EV_QUEUE`, `HUI_EV_QUEUE_END`, `HUI_EV_VOLUME` and
  `HUI_EV_TRACK` metadata refresh are handled; `HUI_EV_BT_LIST` / `HUI_EV_WIFI_LIST`
  refresh their screens; `HUI_EV_SCAN` updates the scan snapshot. `hui_poll_event()`
  is still drained every tick.
- **Queue**: `SM_QUEUE`/`np_layout_queue` show `Loading...` / `Preparing queue`
  when a queue is loading (count > 0 or `HUI_ENG_LOADING`) instead of an empty
  error; `SM_QUEUE` is otherwise unchanged.

### (4) Empty library and scan running

- `g_scan` is polled once per `app_tick()` (and after `hui_scan`/`hui_scan_cancel`),
  so layouts stay cheap and update every frame. The Rescan screen uses the same
  snapshot.
- Empty `SM_LIBRARY` state now distinguishes:
  - not answered -> `Loading...` / `Reading library`;
  - open/error -> `Library unavailable` (+ error code);
  - count 0 while `g_scan.running` -> `Scanning...` at y = 204, progress
    `<files> files, <tracks> tracks[, <failed> failed]` at y = 240, and the scan
    folder at y = 270 (dim); counts update live as `HUI_EV_SCAN`/`hui_tick` advances;
  - count 0, not scanning, main library query (Songs/Albums/Artists/Album
    Artists/Genres/Folders, no parent/search) -> `Library is empty` /
    `Insert a card or start a scan`;
  - other empty lists keep `No songs`; Queue keeps `Queue is empty` (or Loading).
- Scan completion emits `HUI_EV_LIBRARY`, which reopens the list; until the new
  answer arrives it shows `Loading...`, then rows or `Library is empty` — never a
  stuck `No songs` during the scan.

### (5) Large library (5000 songs / 400 albums)

- Layout still reads/requests covers only for the rows whose rectangle intersects
  y = 88..480 (`page_layout()` computes `first` and stops at `MAX_VISIBLE = 8` /
  bottom), with the existing bounded 10-slot LRU 64 px cache (`ART64_SLOTS`) and one
  240 px Now Playing slot; eviction is by oldest stamp and never requests art for
  rows that already left the screen. `page_row_count()` is O(1) from the event
  count; `HaloList` stays one tall item so row rendering is O(visible), no O(n)
  per-frame work.
- The 400-album list initial frame requests 7 covers; a slow one-row scroll adds 1;
  a letter-rail jump to the tail adds only the 7 newly visible covers (15 total,
  peak 1 request/frame); a 5000-song list requests 0 covers.

## 2. Test hooks added (all in `halo_music_ui_test_state`)

- `toast_notice` (alias `toast`), `toast_error` (empty PLAY_ERROR fallback),
  `toast_long` (long two-line notice). Toast states auto-dismiss after ~180 frames
  (3 s at 60 Hz), so idle-frame checks should treat them as live or only sample
  before expiry.
- `settings_end` (Settings scrolled to the last rows, including Switch off and
  Restart), `settings_confirm_off` (aliases `settings_switch_off_confirm`,
  `confirm_power_off`), `settings_confirm_restart` (aliases
  `settings_restart_confirm`, `confirm_reboot`). These open the sheet only; they
  never call `hui_power_off()`/`hui_reboot()`.
- `empty_library`, `library_loading` (alias `loading_library`), `large_library`
  (alias `large_songs`) open Songs; `large_albums` opens Albums; `scanning` (aliases
  `scanning_library`, `scanning_empty`) opens Songs and calls `hui_scan(1)`. The
  empty/large/delayed behaviour itself is configured with the `halo-data-round5`
  `hui_fake_*` controls followed by the matching screen/state.
- Existing confirmation geometry for hosttest: sheet card x 24..336, y 136..336;
  Cancel x 40..172, Confirm x 188..320, both y 252..308. Toast panel x 16..344,
  y 412..472.

## 3. Verification

### Strict syntax check (our file)

```text
$ nice -n 10 c++ -std=gnu++17 -O2 -Wall -Wextra -Wpedantic -Wno-unknown-pragmas \
    -DHALO_BOARD_HIBY -DHALO_R3PRO \
    -I app/halo/build/stage/all/app/halo/vendor/shim \
    -I app/halo/build/stage/all/app/halo/vendor/Halo/src \
    -I app/halo/port/host -I app/halo/port -I app/halo/port/ui \
    -I app/halo/port/assets -fsyntax-only app/halo/port/ui/halo_music_ui.cpp
app/halo/port/ui/halo_music_ui.cpp:160:12: warning: unused function 'char_section' [-Wunused-function]
1 warning generated.
rc=0
```

Only the pre-existing unused `char_section` warning.

### Targeted host harness (temporary, outside repo)

Temporary harness at `.../opencode/halo-ui-round5/harness.cpp` (not committed),
linked with the staged Halo objects and our recompiled `halo_music_ui.cpp`,
`halo_ui_data_fake.cpp`, `halo_hiby.cpp`, `halo_system.cpp`:
**checks=45 fails=0, frames=1339.** Covered:
- toast notice/error/long renders in bottom panel, 45/46 pixel checks, expiry to
  clean Home, event-path `HUI_EV_NOTICE` via `hui_playlist_export`, back-to-back
  events stay one toast and the queued second shows after ~3 s then clears;
- Settings scrolled bottom, confirm sheet renders, Confirm with injected
  `HUI_ERR_UNSUPP` keeps sheet open with visible error and marks the row
  `Unavailable`, Cancel restores Settings exactly, Confirm with injected `HUI_OK`
  closes the sheet, outside/card taps do nothing;
- delayed fake (delay 12 frames): Songs list first frame Loading then equals
  immediate loaded list; Now Playing delayed track info/art fills; delayed lyrics
  fill;
- empty library + held scan status: empty text, scanning state, progress update,
  completion returns to the same empty state exactly;
- large library 400 albums / 5000 songs: 7 initial cover requests, slow drag +1
  (peak 1/frame), rail jump to tail +7 (15 total), 5000-song list 0 art requests.

### Existing hosttest regression run (Hyperion, final tree)

`third_party/remote/run` with fresh `/tmp/halo-ht-r5b` build and run:
`build.sh: compiled 14 sources for host`, `build.sh: linked .../halo-hosttest`;
`states_rendered=87 pngs=104`,
`damage: checks=1693 total_shadow_mismatch=0 total_fb_mismatch=0`,
`all_pairs=1406 total_shadow_mismatch=0 total_fb_mismatch=0`,
`frames=45873 checks=1786 fails=0`. (The next hosttest round will add the new
states and the `hui_fake_*` fixtures; this run proves the existing 38 screens and 49
states/aliases still render and damage-check cleanly.)

### Required builds (final tree, Hyperion via `third_party/remote/run`, `nice -n 10`)

Default build:

```text
$ nice -n 10 sh app/halo/port/build.sh all
  patch 0001..0004 applied
  .../Halo/src/halo_draw.cpp:612: warning: 'HALO_INLINE' macro redefined (pre-existing)
build.sh: compiled 14 sources for host
build.sh: linked .../app/halo/build/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
... same pre-existing HALO_INLINE warning
build.sh: compiled 14 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
DEFAULT_BUILD_RC=0
```

`HIBY_CORE=1` build against the existing working core library
(`CORE_OUT=.../scratchpad/claude/corewf/claude-hyp`, built 01:43 from main before
the round-5 core integration edits):

```text
$ nice -n 10 env HIBY_CORE=1 CORE_OUT=.../corewf/claude-hyp sh app/halo/port/build.sh all
  patch 0001..0004 applied
  ... same pre-existing HALO_INLINE warning
build.sh: compiled 13 sources for host
build.sh: linked .../app/halo/build/host/halo_host
build.sh: mips display source: app/halo/port/hiby_display.c
  ... same pre-existing HALO_INLINE warning
build.sh: compiled 13 sources for mips
build.sh: linked .../app/halo/build/mips/hibyui
CORE_PORT_RC=0
```

A fresh `app/core/build.sh plain/mips` attempt from this checkout failed in
`app/core` (undefined `_eng_get_unshuffled` / `_control` etc. while core-integrate
is actively integrating `app/core`); `app/core` was not modified by this role. No
warnings/errors came from `ui/halo_music_ui.cpp` on host or mips in either build.

## 4. Not done / handoff

- Not run on the device, adb, emulator, or flashing; static/host evidence only.
- `hosttest/` was not edited by this role; `halo-hosttest-round5` should add the new
  named states to its table and test the delayed/empty/scanning/large fixtures with
  `hui_fake_*`; note the toast states auto-expire after 3 s (~180 frames) for
  idle-frame accounting. Settings confirm sheet and toast geometry are listed above.
- No commit/push performed.
