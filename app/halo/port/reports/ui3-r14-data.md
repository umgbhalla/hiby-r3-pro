# ui3-r14-data — round 14 output API, fake switching, weak core binding

Owner: `ui3-r14-data` (TEAM B, UI3 round 1, items 9.1/9.2 and 3.5).
Files written (only these + this report):

- `app/halo/port/ui/halo_ui_data.h`
- `app/halo/port/ui/halo_ui_data_fake.cpp`
- `app/halo/port/ui/halo_ui_data_core.cpp`
- `app/halo/port/reports/ui3-r14-data.md`

No edits to `app/core`, other UI modules, hosttest, vendor/Halo, build.sh,
assets/ui2 or docs; no commit/push/device/adb; no private data.

Labels: **verified** = ran on this host; **observed** = read in source;
**not run** = not tested on the player or not run here.

## 1. Public API (`halo_ui_data.h`)

```c
typedef enum hui_output_state {
  HUI_OUT_IDLE = 0,       /* no request since start/reset */
  HUI_OUT_WORKING,        /* accepted, output not switched yet */
  HUI_OUT_DONE,           /* last request succeeded */
  HUI_OUT_FAILED          /* last request failed; error says why */
} hui_output_state;

typedef struct hui_output_status {
  uint8_t state;          /* hui_output_state */
  uint8_t wanted;         /* hui_port asked for (HUI_PORT_OFF = by plug) */
  uint8_t port;           /* hui_port in use now; old port while working */
  int32_t error;          /* FAILED: negative HUI_ERR_*; else 0 */
} hui_output_status;

int  hui_output(hui_port port);              /* pl_output */
void hui_get_output(hui_output_status *out); /* cheap snapshot */
```

- `hui_output()` returns `HUI_OK (0)` when the request is accepted, or a
  negative `HUI_ERR_*` when refused at once.  Core values mirror `CORE_ERR_*`:
  `HUI_ERR_ARG (-1)` for a bad enum, `HUI_ERR_STATE (-12)` when the core is not
  up, `HUI_ERR_BUSY (-7)` when the card/USB has the device or the core message
  queue is full (core only).  `HUI_PORT_OFF (0)` means "choose by what is
  plugged in"; Line Out is never chosen automatically.
- `hui_get_output()` copies a plain snapshot; NULL `out` is ignored.  Layout
  (verified host): state@0, wanted@1, port@2, error@4, size 8.
- `HUI_EV_OUTPUT = 21` is appended immediately after `HUI_EV_NOTICE = 20` in
  `hui_event_type`, matching the core enum order (`PL_EV_NOTICE` then
  `PL_EV_OUTPUT = 21`).  Existing event numeric values 0..20 are unchanged.
- `hui_output_status` deliberately uses `uint8_t` for state/wanted/port as
  specified; the core's `pl_output_status` uses 4-byte enums (section 3).

### Event semantics (core and fake contract)

`HUI_EV_OUTPUT` fields:

- `id` = the port that was asked for (`hui_port`; `0` for `HUI_PORT_OFF`).
- `value` = `HUI_OUT_WORKING (1)`, `HUI_OUT_DONE (2)`, or a negative
  `HUI_ERR_*` on failure.
- `text` = `""` for working/done; the failure reason when failed.

Order and state (observed in team A `player.c` `pl_output` / `out_answer` /
`out_end` / `ctl_output`, and implemented in the fake):

1. `hui_output(port)` accepts and immediately queues
   `HUI_EV_OUTPUT(id=port, value=HUI_OUT_WORKING, text="")`.  Status is
   `WORKING`, `wanted=port`, `port` remains the old port, `error=0`; playback
   port remains the old port until success.
2. Later completion, success that **moved** the port:
   `HUI_EV_PORT(id=0, value=new port, text="")` then
   `HUI_EV_OUTPUT(id=asked port, value=HUI_OUT_DONE, text="")`.
   Status becomes `DONE`, `wanted=asked port`, `port=new port`, `error=0`;
   `hui_get_playback().port` is the new port.
3. Later completion, success that did **not** move the port: only
   `HUI_EV_OUTPUT(DONE)`; no `HUI_EV_PORT`.
4. Later completion, failure: only
   `HUI_EV_OUTPUT(id=asked port, value=negative error, text=reason)`; no
   `HUI_EV_PORT`.  Status becomes `FAILED`, `wanted=asked port`, `port` and
   playback port stay the old port, `error` is the negative code.  Status is
   not retried.
5. Asking again while a request is working replaces it: every accepted call
   queues a WORKING event with its own id, the due time is replaced, and only
   the last request gets a completion (done or failed).  Earlier working
   requests are never answered.
6. `HUI_PORT_OFF` resolves to a concrete port on completion.  Event ids remain
   the asked port `0`; `HUI_EV_PORT` (if moved) and status `port` carry the
   resolved port.  `wanted` stays `HUI_PORT_OFF`.

## 2. Fake provider (`halo_ui_data_fake.cpp`)

State: `g_out_port` (current output, default `HUI_PORT_HEADPHONE`), status
`g_out_state/g_out_wanted/g_out_error`, due time `g_out_due_ms` in
`hui_tick()` uptime.  Fake default delay is **400 ms**; `hui_tick()` advances
uptime and completes the request when `uptime >= due`.

Availability at completion (test forced result checked first):

| Asked port | Succeeds when | Failure (error, text) |
|---|---|---|
| `HUI_PORT_HEADPHONE` | always | - |
| `HUI_PORT_LINEOUT` | `g_out_jacks & HUI_JACK_LINEOUT` | `HUI_ERR_STATE`, `"Not connected"` |
| `HUI_PORT_BALANCED` | `g_out_jacks & HUI_JACK_BALANCED` | `HUI_ERR_NOENT`, `"Not connected"` |
| `HUI_PORT_SPDIF` | `g_out_jacks & HUI_JACK_SPDIF` | `HUI_ERR_NOENT`, `"Not connected"` |
| `HUI_PORT_USB_DAC` | `g_out_jacks & HUI_JACK_USB_DAC` **or** live snapshot is `HUI_LIVE_USB` | `HUI_ERR_NOENT`, `"Not connected"` |
| `HUI_PORT_BLUETOOTH` | BT supported and `HUI_LINK_CONNECTED` with address | unsupported: `HUI_ERR_UNSUPP`, `"Output unavailable"`; not connected: `HUI_ERR_NOENT`, `"Not connected"` |
| `HUI_PORT_OFF` | resolves by plug order below (no port check) | only if forced result < 0 |

Forced result hook: negative `rc` fails with that exact `rc` and text
`"Not connected"` when `rc == HUI_ERR_NOENT`, otherwise `"Output unavailable"`.
It is **sticky until changed** (0 clears), like the other fake error-injection
hooks.

`HUI_PORT_OFF` deterministic plug order (matches core `choose_port()` for the
fake's settings): Bluetooth connected > USB DAC > Balanced > headphones/line
out jack (`HUI_JACK_HEADSET | HUI_JACK_LINEOUT`) -> Headphone > S/PDIF >
Headphone.  Line Out is never selected by plug; it must be asked for by name.
When the resolved port equals the current port no `HUI_EV_PORT` is sent.

Validation: an invalid `hui_port` (`< 0`, `>= HUI_PORT_COUNT`) returns
`HUI_ERR_ARG` synchronously without changing status or queuing events.

Fake services/caps/playback (preserves r1-13 defaults):

- `hui_get_playback().port` returns `g_out_port` (default Headphone).
- `hui_get_services().jacks = g_out_jacks`, with the live-USB
  `HUI_JACK_USB_DAC` bit OR-ed in while a USB live snapshot is set (same as
  before when `g_out_jacks == 0`).
- `hui_get_caps()`: `lineout`, `balanced`, `spdif` follow the matching
  `g_out_jacks` bits; `usb_dac` is the jack bit OR live USB snapshot.  Default
  `g_out_jacks == 0` keeps the old disabled-settings expectations.
- Bluetooth hook uses the existing radio state (`g_bt_link`,
  `g_bt_conn_*`, `g_bt_dev[]`, `HUI_SET_BT_ON`), so the normal services row
  (`bt_name`, link, caps) sees it.

### Fake test hooks (exported in both providers; no-ops in core)

```c
void hui_fake_set_output_jacks(uint8_t jack_bits);
void hui_fake_set_output_result(int rc);
void hui_fake_set_output_delay_ms(int ms);
void hui_fake_set_output_bt(int connected, const char *name);
```

- `hui_fake_set_output_jacks`: `HUI_JACK_*` bits; default `0`; persists across
  `hui_init()`/`hui_shutdown()`; silent (no events).
- `hui_fake_set_output_result`: `0` success (default), negative forced failure;
  sticky until changed.
- `hui_fake_set_output_delay_ms`: milliseconds of `hui_tick()` time; default
  `400`; `0` completes on the next `hui_tick()`; negative treated as `0`;
  persists across init/shutdown.
- `hui_fake_set_output_bt(connected, name)`: with BT supported,
  `connected=1` sets `HUI_LINK_CONNECTED`, `bt_name = name` (NULL/empty becomes
  `"Bluetooth Device"`) and a deterministic address
  `24:0A:C4:00:00:99`; `connected=0` sets `HUI_LINK_IDLE`, clears the connected
  name/address and sets `HUI_SET_BT_ON=1` (Bluetooth on but not connected).
  With BT unsupported the link stays `HUI_LINK_UNAVAILABLE`.  Silent; not
  persistent: `hui_init()`/`hui_shutdown()` reset it with the rest of the fake
  radio state.
- Reset: `hui_init()` and `hui_shutdown()` reset runtime output state to
  `state=HUI_OUT_IDLE`, `wanted=HUI_PORT_OFF (0)`, `port=HUI_PORT_HEADPHONE`,
  `error=0`, pending request cleared, events cleared.  The three
  configuration hooks above persist; `hui_fake_set_output_bt` does not.

Failure events from the fake are only `HUI_EV_OUTPUT` with the reason in
`text`; the fake does not also emit `HUI_EV_NOTICE` (core may emit a notice
for an unplugged port; the adapter maps it normally).  The fake has no timeout
event; the sheet's 5 s UI timeout remains a UI choice.

### Line Out never auto-resumes (verified in team A core source)

Observed in core `player.c` `ctl_route`:
`resume = !(lost && cfg_get(CFG_UNPLUG_PAUSE)) && !(want == PORT_LINEOUT &&
old != PORT_LINEOUT)`.  Then core `engine.c` `c_route` sets
`play = (s == ENG_PLAYING || s == ENG_LOADING) && m->b`; after routing, when
`!play` it calls `c_state(e, ENG_PAUSED)`.  If `s == ENG_STOPPED` it returns
early and stays `ENG_STOPPED`; if `s == ENG_PAUSED` with `!play` it stays
`ENG_PAUSED`.  So the exact observable rule for a successful move into Line
Out (`target == HUI_PORT_LINEOUT && old_port != HUI_PORT_LINEOUT`):

- was `PLAYING` or `LOADING` -> becomes `PAUSED` (never resumes; user presses
  play);
- was `STOPPED` -> stays `STOPPED`;
- was `PAUSED` -> stays `PAUSED`;
- selecting Line Out when already on Line Out (`old == LINEOUT`) does not
  pause (core `resume` stays true for same-port route).

The fake mirrors this at output completion.  It also clears the fake live
snapshot's `playing` flag while a live source is playing across such a switch,
so `hui_get_playback().state` / `hui_get_live_info().playing` report paused.
The fake updates the playback state silently (no extra `HUI_EV_STATE` pushed
between the output events), preserving the `HUI_EV_PORT` then `HUI_EV_OUTPUT`
done order; `hui_get_playback()` immediately reports the paused/stopped state
and `hui_play()` resumes explicitly.  A failed Line Out switch changes neither
the old port nor the playback state (a playing stream stays playing).

## 3. Core adapter (`halo_ui_data_core.cpp`)

- `hui_output(port)` calls `pl_output((core_port)port)`.  `pl_output` already
  exists in the shipped `app/core/include/player_api.h` at HEAD; synchronous
  return values pass through unchanged (`CORE_OK`, `CORE_ERR_ARG`,
  `CORE_ERR_STATE`, `CORE_ERR_BUSY`; HUI and CORE error numbers match).
- `hui_get_output(out)` binds team A's `pl_get_output` with the same
  asm-label weak mechanism as `pl_get_live_info`:
  ```cpp
  struct UiOutputStatusAbi { int state; int wanted; int port; int32_t error; };
  extern "C" void ui_pl_get_output(UiOutputStatusAbi *out)
      __asm__("_pl_get_output" on __APPLE__, else "pl_get_output")
      __attribute__((weak));
  ```
  `UiOutputStatusAbi` matches `pl_output_status` from team A's header
  (`pl_output_state`/`core_port` are 4-byte enums, `error` is `int32_t`; no
  padding).  At the first pass the main header did not name
  `pl_output_status`; it now declares `PL_EV_OUTPUT` and `pl_output_status`
  (main 6d9f13f).  The adapter keeps the local ABI and the raw numeric event
  compare so it also builds against older headers, and pins the local ABI with
  `static_assert`s: size 16, align 4, offsets state@0/wanted@4/port@8/error@12
  (identical to the declared core struct).  When the weak symbol is present,
  fields
  are copied to the `uint8_t`/`int32_t` UI snapshot.  When weak is null (older
  core), fallback reads `pl_get_status` and returns `state=IDLE`,
  `wanted=current pl_status.port`, `port=current pl_status.port`, `error=0`.
- `hui_poll_event` maps the output event by raw numeric value:
  `(int)pe.type == 21` -> `HUI_EV_OUTPUT`, else cast to `hui_event_type`.
  `pe.id`, `pe.value` and `pe.text` are copied as usual.  This works with older
  headers (no enum name) and with the current main/team A header
  (`PL_EV_OUTPUT == 21`).
- Core `hui_poll_event` also maps core `PL_EV_PORT` before done as emitted by
  `player.c` (`out_end` emits PORT when moved, then `out_answer` emits
  OUTPUT done/failed).
- Fake hooks are no-op stubs in the adapter (symbol parity with fake).

## 4. Verification

**Verified on this host:**

- Strict compile of owned files `-Wall -Wextra -Wpedantic -Wno-unknown-pragmas
  -O2`:
  - host `c++ -std=gnu++17`: `halo_ui_data_fake.cpp` and
    `halo_ui_data_core.cpp` (`-DHALO_UI_DATA_CORE_ADAPTER -I app/core/include`)
    -> rc 0, **0 warnings**.
  - MIPS `zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4
    -static -std=gnu++17`: both files -> rc 0, **0 warnings**.
  - same core adapter compiled against team A's `player_api.h` (with
    `pl_output_status` / `PL_EV_OUTPUT`) on MIPS -> rc 0.
- Symbol parity (host `nm -gU` on fake/core objects, `hui_*` exports):
  **103 = 103**, diff empty.  New exports: `hui_output`, `hui_get_output`,
  `hui_fake_set_output_jacks`, `hui_fake_set_output_result`,
  `hui_fake_set_output_delay_ms`, `hui_fake_set_output_bt`.
- Temp host fake harness (linked only with `halo_ui_data_fake.o`): **179
  checks, 0 fails**, covering enum/layout values, default state/playback/
  caps/jacks, invalid enums, accepted WORKING at once and 400 ms completion,
  same-port success without `HUI_EV_PORT`, delay 0 on next tick, failure keeps
  old port/error/text and no `HUI_EV_PORT` (missing Balanced/Line Out jack,
  forced `STATE`/`NOENT`), latest-wins replacement (only last answered, both
  WORKING events), jacks/caps bits and live-USB bit, OFF plug priority cases
  and no PORT when unchanged, Bluetooth connected/name/idle/unsupported hook
  and failure codes/texts, hook persistence across `hui_init()` and reset on
  `hui_shutdown()`, output state reset on init/shutdown, and Line Out:
  playing local track moves HEADPHONE -> LINEOUT, state becomes PAUSED, stays
  paused/does not advance on later ticks, explicit `hui_play()` resumes;
  same-port Line Out while playing stays playing; STOPPED stays STOPPED and
  PAUSED stays PAUSED across a Line Out move; failed Line Out keeps old port
  and keeps playing; live source playing becomes paused (`playing=0`) across
  the move; output event order PORT then OUTPUT DONE unchanged.
- Temp host core fallback harness (core object built against main HEAD header,
  linked with stubs and `-Wl,-undefined,dynamic_lookup` for the missing weak
  `pl_get_output`): **27 checks, 0 fails** — `hui_output` forwards all port
  values and return codes to `pl_output`; weak-null `hui_get_output` fallback
  returns IDLE, wanted=port, port=current, error 0; raw event 21 maps to
  `HUI_EV_OUTPUT` with id/value/text for working/failed/done; existing event
  types unchanged; fake hooks are no-ops.
- Temp host core team-A-header harness (core object built with team A's
  `player_api.h`, strong `pl_get_output`/`pl_output` stubs): **16 checks, 0
  fails** — contract identity (`PL_EV_OUTPUT == 21`, `PL_OUT_*` = `HUI_OUT_*`,
  `core_port` = `hui_port`, `pl_output_status` size 16 offsets 0/4/8/12),
  `hui_get_output` copies WORKING/DONE/FAILED/IDLE fields, `hui_output`
  forwards to `pl_output`, named `PL_EV_OUTPUT` maps to `HUI_EV_OUTPUT`.
- Main-tree `app/core` `plain` build in a temp `CORE_OUT`
  (`REMOTE_BUILD=off ... app/core/build.sh plain`): rc 0, 262 objects, 8
  programs, `libplayercore.a` 2,892,640 B.  Linking a temp main + core adapter
  object + this `libplayercore.a` with `-Wl,-undefined,dynamic_lookup` (macOS
  needs it for the weak undefined `pl_get_output`; same note as r12 for
  `pl_get_live_info`) -> rc 0; ran without `pl_init`: `hui_get_output` gives
  IDLE/0/0/0, `hui_output(99)` returns `CORE_ERR_ARG (-1)`, `hui_output(
  HUI_PORT_HEADPHONE)` returns `CORE_ERR_STATE (-12)` (proves `pl_output`
  exists and is called; weak `pl_get_output` resolved to 0).
- MIPS static link of core adapter object + temp stubs + temp main with `zig`:
  succeeds; ELF 32-bit MIPS executable, weak undefined `pl_get_output` links
  as null (no extra flag on ELF/MIPS).  Object shows `U pl_output` and
  `U pl_get_output`.
- `git diff --check` on the three owned files: clean.

**Blocked / not run:**

- Full `app/halo/port/build.sh host --compile-only` and `mips --compile-only`
  (follow-up rerun after other agents' edits settled): default host and MIPS
  compiled **31 sources** each rc 0, `HIBY_CORE=1` MIPS compiled **30 sources**
  rc 0; only the pre-existing vendor `HALO_INLINE` warning.  (The first pass
  was blocked by a concurrent mid-edit `ui2_screens_now.cpp`; that has since
  been resolved and the build passes.)
- Full hosttest was not run (a later hosttest agent owns it); no UI
  rendering/timing, no device/adb, no physical audio switching, no core live
  event run.  Fake state machine/timers and ABI mapping are host-verified
  only; core live behavior is observed in team A `player.c`/`engine.c` and
  the merged header, not run on the player.
- Host `build.sh` link against an older main core (without `pl_get_output`)
  needs `-Wl,-undefined,dynamic_lookup` on macOS as in r12; now that the main
  core declares `pl_get_output` the strong symbol resolves normally.  MIPS
  static link worked without the flag (weak null).

## 5. Notes for UI / hosttest / team A

- Sheet flow: call `hui_output(port)` on a row tap; show busy on
  `HUI_EV_OUTPUT` WORKING (id = port); on DONE close/move tick (use
  `HUI_EV_PORT` value or `hui_get_playback().port`); on FAILED show
  `ev.text` and keep the old tick/status.  Selecting the already-current port
  is accepted and completes done with no `HUI_EV_PORT` (core behavior).
- Line Out: after a successful move from another port, playback is PAUSED if
  it was playing/loading and stays STOPPED if it was stopped; the UI must not
  call `hui_play()` on its own (listener presses play).  The fake updates
  `hui_get_playback().state` at completion without inserting an extra event, so
  `HUI_EV_PORT`/`HUI_EV_OUTPUT` order is unchanged; a failed Line Out switch
  keeps both old port and playback state.
- `hui_get_output().wanted` is the asked port (including `HUI_PORT_OFF` when
  OFF was asked); use `port` for the current in-use output, especially while
  WORKING or after FAILED.
- Fake default jacks 0 keeps old caps (`lineout/balanced/spdif/usb_dac = 0`)
  and services jacks 0; hosttest should reset the three persistent hooks in
  `fake_restore_defaults`: `hui_fake_set_output_jacks(0);
  hui_fake_set_output_result(0); hui_fake_set_output_delay_ms(400);`.
  `hui_init()` resets runtime output/radio state and `output_bt`.
- Team A contract observed and verified against:
  `pl_output_state { PL_OUT_IDLE=0, WORKING, DONE, FAILED }`,
  `pl_output_status { pl_output_state state; core_port wanted, port; int32_t error; }`,
  `pl_output` working event synchronously + done/failed via `PL_EV_OUTPUT`
  after `PL_EV_PORT` when moved; `pl_get_output` copies status with `port =
  port_told`.  No app/core edits were made by this role.
