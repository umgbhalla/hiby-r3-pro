# ui2-r11-keyboard-settings — round 11 addendum (claude #889/#890): Wi-Fi password keyboard

Owner: `ui2-r11-keyboard-settings`. Files written (only these):

- `app/halo/port/ui/ui2_screens_settings.cpp`
- `app/halo/port/reports/ui2-r11-keyboard-settings.md` (this report)

Preserved the concurrent round-11 safe-settings edits already in this file (S4
slider labels/header max_w, S7 Time wheel band) and every round-10 Wi-Fi state,
snapshot, band early-out, idle and damage path. Did not edit `ui2_app.*`, other
screen modules, hosttest, data/core/vendor, build.sh, assets/ui2 or docs-ui2. No
commit/push, no device/adb, no Apple art/fonts/screenshots, no GPL/LGPL, never
opened private/secrets. All tests/report names are fake seed names (`Attic`,
`Home`, etc.).

Labels: **verified** = ran on this host; **measured** = pixel/ink number from
the host render; **observed** = read in source; **not run** = not tested on the
player.

## 1. App keyboard API used (coordinated with `ui2-r11-keyboard`)

From `ui2_app.h` (owned by `ui2-r11-keyboard`, messages #893/#895/#896):

```c
void ui2_keyboard_open(Ui2App &app, const char *title, const char *initial,
                       int max_len, Ui2KeyboardDone done);
void ui2_keyboard_set_icon(Ui2App &app, const char *icon_name); // ""/NULL = none
void ui2_keyboard_set_heading(Ui2App &app, const char *heading, const char *hint);
```

- `ui2_keyboard_open` and `ui2_keyboard_close` reset icon/heading/hint to empty.
- `ui2_keyboard_set_heading` takes both the heading and the hint in one call.
- Search keeps its `sign_find` magnifier and live results; it ignores these
  setters. Non-search pages draw `kb_icon` when set (or no icon; field text starts
  x18 instead of x46), and draw heading bold20 (baseline 172) + hint reg17
  (baseline 204) centered at x180 max_w 320 in the white area y84..275.
- Playlist rename passes no icon/heading/hint, so its keyboard default stays no
  magnifier (app default none).

## 2. Changes in `ui2_screens_settings.cpp`

- `SState` gained `wifi_kb_active` and `wifi_kb_prev_title[64]` (per-page private
  state, zeroed by `state_enter`).
- `wifi_kb_open_password(app, page, ssid)` (**observed** at `:688`):
  - copies the fake/actual SSID into `g_wifi_ssid` and into `page.title` (top bar
    shows the network name), saving the previous title (`Wi-Fi`);
  - calls `ui2_keyboard_open(app, "Password", "", 32, wifi_kb_done)`; the field
    placeholder stays `Password`;
  - sets `ui2_keyboard_set_icon(app, "sign_lock")` and
    `ui2_keyboard_set_heading(app, ssid, "Enter the Wi-Fi password")`.
- `wifi_kb_restore(app, page)` (**observed** at `:702`): restores the saved
  previous `page.title` (fallback `Wi-Fi`), clears `wifi_kb_active`, and resets
  `ui2_keyboard_set_icon(app, "")` + `ui2_keyboard_set_heading(app, "", "")`.
- `update_wifi_screen` (**observed** at `:3367`): if a password keyboard was
  active and `!ui2_keyboard_is_open(app)`, restores the title/icon/heading/hint.
  Covers Done and Cancel (keyboard closes in `update_keyboard`, before the page
  update in the same tick).
- Row tap on a secured, unsaved network (**observed** at `:3433`) calls
  `wifi_kb_open_password(app, page, wn.ssid)` instead of the old
  `ui2_keyboard_open(app, "Password", ...)`. Unsecured/saved/connected rows keep
  the old direct-connect behavior.
- `ops_leave` Wi-Fi branch (**observed** at `:4814`): if a password keyboard is
  active, closes it if still open and calls `wifi_kb_restore` (covers back/home
  leave and test-state reset).
- `ui2_group_settings_tick` (**observed** at `:4961`): when the keyboard is not
  open, walks the active page stack and restores any Wi-Fi page with
  `wifi_kb_active` (covers pop/push transitions where the page update is skipped).
- `ui2_group_settings_test_state` aliases `wifi_keyboard` and `wifi_password`
  (**observed** at `:5214`) now call `wifi_kb_open_password` with the fake secured
  network SSID (`Attic`, first `secured && !saved`), after `open_state(UI2_SCR_WIFI)`;
  never a real network name. Fallback if the page is not Wi-Fi still calls
  `ui2_keyboard_open` with `g_wifi_ssid`.

Flow (**observed**):

```text
tap secured network row / state wifi_keyboard|wifi_password
  page.title = SSID; g_wifi_ssid = SSID
  ui2_keyboard_open("Password"); set_icon("sign_lock")
  set_heading(SSID, "Enter the Wi-Fi password")
        |
        +-- Done  : kb closes -> wifi_kb_done -> connect(SSID, text)
        +-- Cancel: kb closes
        +-- back/leave/reset: kb closes, ops_leave / group tick
        v
  kb closed && wifi_kb_active -> restore page.title ("Wi-Fi")
  clear icon/heading/hint; app dirty
```

## 3. Measured render (host, 360x480 RGB565, fake network `Attic`)

**Verified** + **measured** on the current tree with the temp host harness:

- Top bar: `page.title` = `Attic` while open; bar pixels differ from
  `wifi_results` ("Wi-Fi") by **414 px** (region y0..31).
- Lock icon: `app.kb_icon == "sign_lock"`, drawn at x16..39 y45..68; icon box
  differs from the `search` state's `sign_find` magnifier by **175 px** and from
  an empty-icon render by **234 px** (no magnifier pixels).
- Heading: `Attic` bold20 centered x180 baseline 172; ink **x157..203
  y156..171**, **378 px**.
- Hint: `Enter the Wi-Fi password` reg17 centered x180 baseline 204; ink
  **x81..280 y192..206**, **1154 px** (fits 360 px, one line, no clipping; lower
  y220..275 has **0** ink).
- White area y84..275 total ink **1532 px**.
- Full-redraw parity of the open password page: **0** differing pixels; idle
  frame after settle: **0** damage bands.
- Cancel: page pixels identical to `wifi_results` baseline (**0** diff), title
  `Wi-Fi`, kb closed, icon/heading/hint empty.
- Row tap `Attic` from `wifi_results` at (180, 240) (fake list: Home row0 y143, Attic row1 y207, Guest row2 y271, Studio row3 y335, Cabin row4 y399): opens the same password page (title/heading `Attic`, lock, hint).
- Done after typing `a` (tap 36,353) then Done (tap 313,453): keyboard closes,
  callback connects `Attic` (`services.wifi == HUI_LINK_CONNECTED`,
  `services.wifi_ssid == "Attic"`), title restored `Wi-Fi`, icon/heading/hint
  empty.
- Back tap (30,20) while open: pops Home, keyboard closed, icon/heading/hint
  cleared. `ui2_nav_back(false)` leave and test-state reset also clear.
- Existing states `wifi`, `wifi_off`, `wifi_results` keep title `Wi-Fi` and no
  keyboard; `wifi_results` pixels unchanged across round-trip.

## 4. Verification run

**Strict single-file compiles (verified on this Mac):**

```text
c++ -std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wall -Wextra -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas \
  ... -c ui2_screens_settings.cpp
-> rc=0, 0 warnings/0 lines log (host object 535,976 B)

zig c++ -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 -static \
  -std=gnu++17 -O2 -g -pthread -DHALO_BOARD_HIBY -DHALO_R3PRO \
  -Wall -Wextra -Wpedantic -Wno-unknown-pragmas -Wno-ignored-pragmas \
  ... -c ui2_screens_settings.cpp
-> rc=0, 0 warnings/0 lines log (mips object 686,476 B)
```

**Local build.sh compile-only (verified):**

- `HIBY_BUILD_DIR=<scratch>/r11-kb-settings/build app/halo/port/build.sh host --compile-only`
  -> compiled 29 sources for host, rc=0 (only pre-existing vendor `HALO_INLINE`
  warning).
- `HIBY_BUILD_DIR=<scratch>/r11-kb-settings/build-mips app/halo/port/build.sh mips --compile-only`
  -> compiled 29 sources for mips, rc=0 (only pre-existing vendor `HALO_INLINE`
  warning).

**Temp host harness** (`.../TMPDIR/opencode/r11-kb-settings/harness`, linked
against the staged current host objects + fake data provider, fixed clocks
1798761601 s / monotonic): **58 checks, 0 fails (verified)**:

- closed Wi-Fi states (`wifi`, `wifi_off`, `wifi_results`) title `Wi-Fi`, no
  keyboard; `wifi_results` round-trip 0 px;
- `wifi_keyboard` and `wifi_password`: screen 31, keyboard open, title/heading
  `Attic`, icon `sign_lock`, hint `Enter the Wi-Fi password`, white-area ink
  checks, top-bar diff, lock-vs-magnifier diff, full-redraw parity 0, idle 0
  bands;
- Cancel restore, pixel-equal to `wifi_results`;
- row tap Attic opens password page and Cancel restores exact pixels;
- bar back, `ui2_nav_back(false)`, test-state reset, re-enter;
- Done typed `a` connects Attic and restores title/icon/heading/hint.

**Not run / gaps:** no device/adb/on-device timing; full hosttest and full
MIPS link not run by this role (hosttest owner notified of state/coordinate
contract in trochia message); no real network names/passwords used. Password
text is displayed as typed (not masked; not requested).
