# p39: USB modes — DAC / Storage / Dock / test-mode adb (hiby_player 2.2)

Role: `p39-usb-modes`. Static analysis only; no device, adb, USB or firmware execution.
Artifact: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`
(sha256 `d468ed2c281538469a6b28d33dcf545b7b79ec84dda906d462364814f8a5eb74`,
MIPS32r2 LE, stripped, base 0x400000). Strings below are virtual addresses
(file offset + 0x400000); rootfs paths are under the extracted 2.2 rootfs.

Labels: **observed** = read from the binary/rootfs, **inferred** = reasoning
from code, not run on hardware. "Confidence" is for the static claim.

## 1. Short answer

- The user setting is **`usb_mode`** (index 8 in the settings struct), persisted
  in **`/data/user.ini`** (a 1848-byte binary blob, not text) and applied at
  startup by `system_if_usb_select_device` (**observed**).
- UI labels (`sys_set.ini`) are **Storage / Audio / Dock**; values are
  **1 / 0 / 2** respectively. The code's default is **1 = Storage**.
- `system_if_usb_select_device` writes the Android gadget sysfs under
  `/sys/class/android_usb/android0/` directly: `enable`, `bDeviceClass`,
  `bDeviceSubClass`, `bDeviceProtocol`, `idVendor`, `idProduct`, `functions`,
  plus fixed descriptor strings and a mass-storage inquiry string.
- Modes: **0 = DAC/Audio** (32BB:0004, `uac_sa,hid`, class 239/2/1),
  **1 = Storage** (32BB:0101, `mass_storage`, class 0/0/0),
  **2 = Dock** (18D1:0D02, `adb`, class 0/0/0).
- **Test mode** is separate from `usb_mode`: 10 taps on the About title open
  `adb.dlg`, show "Test mode turn on/off", and call
  `/etc/init.d/K90adb start|stop` (18D1:D002, `adb`, plus `/sbin/adbd` loop).
  On turn-on it also copies `/data/usrlocal_media.db` to `/mnt/sd_0/` if the SD
  root is accessible.
- Dock mode does **not** start `adbd`. On a USB-insert event with
  `usb_mode == 2`, the player itself starts an in-process ADB-protocol
  responder (`sa_adb`) on `/dev/android_adb` that recognises service
  `tcp:1281`. Switching USB mode does not start it.
- K90adb/adbd state is runtime-only and is not tied to `usb_mode`: switching
  USB modes in Settings can leave a test-mode root `adbd` running (or leave
  the gadget enabled after K90adb stop). See Risks.

## 2. Mode selection UI and persistence

### 2.1 UI dialog and labels

| Item | Value | Evidence |
|---|---|---|
| Dialog layout | `usr/resource/layout/theme{1,2}/dialog/settings_usb_mode.dlg` | observed |
| Labels | `usr/resource/str/english/sys_set.ini`: `<usb_mode>USB mode</usb_mode>`, `<usb>Storage</usb>`, `<dac>Audio</dac>`, `<adb>Dock</adb>` | observed |
| Select rows | `settings_usb_mode_vg_usb` (0x9546bc), `_vg_dac` (0x9546d8), `_vg_adb` (0x9546f4); check images 0x95465c/0x95467c/0x95469c | observed |
| Row handlers | `_vg_usb` -> 0x4c5440, `_vg_dac` -> 0x4c5340, `_vg_adb` -> 0x4c5240 (callbacks installed at 0x4c5080/0x4c50b8/0x4c50f0) | observed |
| Values written | 0x4c54a4: `0x422b80(8, 1)` (Storage); 0x4c53a4: `0x422b80(8, 0)` (DAC); 0x4c52a4: `0x422b80(8, 2)` (Dock) | observed |

Confidence: high.

### 2.2 Settings plumbing

- `0x422b80(index, value)` is the settings setter (jump table at 0x92ac88).
  For **index 8**, handler `0x422d00` stores `value` at settings struct
  `+0x274` and calls `system_if_usb_select_device(value)` (0x46dda0) when the
  value changed (**observed**).
- `0x423920(index)` is the getter; index 8 returns `struct + 0x274`
  (**observed**, case at 0x4239c4). Used by the USB insert/remove handlers to
  branch on Dock (`2`).
- Settings struct global: `0xae6470`, size 0x738 (1848). Defaults init at
  `0x423da0` sets `+0x274 = 1` at `0x423e0c` (**observed**), so out-of-box
  USB mode is **Storage**.
- Load: function at `0x423fe0` opens UTF-16 path `L"/data/user.ini"`
  (0x92ac54) with `"rb"` (0x92a4cc) via 0x46f600 at 0x424034 and reads the
  1848-byte struct; if invalid it re-inits defaults (**observed**).
- Save: `0x422900` opens the same `L"/data/user.ini"` with `"wb"` at
  0x422910/0x42291c and writes 1848 bytes with 0x46f740/0x46f660
  (**observed**).
- Startup apply: `0x4236c0` loads struct `0xae6470` and at 0x423734 calls
  `system_if_usb_select_device(struct+0x274)` (**observed**).

Confidence: high. Note: changing USB mode writes `/data` (NAND) and does not
reboot; the gadget is reconfigured in place.

## 3. `system_if_usb_select_device` (0x46dda0)

Log: `system_if_usb_select_device, val: %d\n` (0x936b04). Argument is the
`usb_mode` value. The function always returns 0. Sysfs writes go through
`0x702620(attr, value)`, which formats
`/sys/class/android_usb/android0/%s` (0x9b7ff8) and does open/write/close
(`0x6fca80`). `enable` is written via `0x702b60` ("0") and `0x702b20` ("1")
(attribute string `enable` at 0x9379ac). Write errors are ignored
(**observed**).

Common step for every branch: `0x469a00` configures descriptor/inquiry
strings (**observed**):

- write `/sys/class/android_usb/f_uac_sa/string_assoc` (0x935c10) =
  `"HiBy R3PRO"` (0x92ab30)
- write `iProduct` = `"R3PRO"` (0x9320f4)
- write `iManufacturer` = `"HiBy"` (0x935c5c)
- write `iSerial` = `"HiBy R3PRO"` (0x92ab30)
- write `f_mass_storage/inquiry_string` (0x9b80c4) = 29-byte buffer built by
  `0x702780`: vendor `"HiBy"` padded to 8, product `"R3PRO U-DISK"` padded to
  16, revision `"0000"` (`%04x` of 0, 0x9b80bc). This is written in all modes,
  including DAC/Dock.

### 3.1 Branch table

| `val` | Mode | Pre-steps | Gadget writes (in order) | Post-steps |
|---|---|---|---|---|
| **0** | DAC / "Audio" | `0x46dd00(0)` (stop `sa_adb` if running) | `enable=0`; strings; `bDeviceClass="239"` (0x936b3c), `bDeviceSubClass="2"` (0x9ca6f0), `bDeviceProtocol="1"` (0x9b506c); `idVendor="32BB"` (0x936b6c); `idProduct="0004"` (0x936b80); `functions="uac_sa,hid"` (0x936b88) | `enable=1` |
| **1** | Storage / "USB" | `0x46dd00(0)`; `0x7043c0` (wait UAC idle/cleanup) | `enable=0`; strings; `bDeviceClass="0"` (0x9aaccc), `bDeviceSubClass="0"`, `bDeviceProtocol="0"`; `idVendor="32BB"`; `idProduct="0101"` (0x936b94); `0x7026a0(0)` -> `functions="mass_storage"` (table 0x9b8130[0]=0x9b7890); if function-state global 0x11c3d34==1, also runs `/sbin/kill_adbserver.sh &` (0x9b8054) | `enable=1` |
| **other (2)** | Dock / "ADB" | `0x7043c0` (wait UAC idle/cleanup) | `enable=0`; strings; `bDeviceClass="0"`, `bDeviceSubClass="0"`, `bDeviceProtocol="0"`; `idVendor="18D1"` (0x936b9c); `idProduct="0D02"` (0x936ba4); `functions="adb"` (0x936bac) | `enable=1` |

Addresses: branch 0 at 0x46de7c; branch 1 at 0x46df0c; default at 0x46ddd8.
Exact string references and call order verified by raw MIPS disassembly.

Confidence: high.

### 3.2 `0x7026a0` function selector

`0x7026a0(n)` selects from a 4-entry table at `0x9b8130`:
`[0]="mass_storage"` (0x9b7890), `[1]="mass_storage,adb"` (0x9b811c),
`[2]="uac_sa"` (0x936d94), `[3]="null"` (0x9e34f8). It writes
`functions` and stores the index at `0x11c3d34`. Its index-1 path runs
`/sbin/adbserver.sh &` (0x9b8070). In `system_if_usb_select_device` only
`0x7026a0(0)` is called, from the Storage branch (**observed**). DAC and Dock
write `functions` directly and do not update this state.

### 3.3 `0x7043c0` UAC wait/cleanup

Called before Storage and Dock reconfiguration and from
`sytem_if_disconnect_usb_dac` (0x46a340). It sets a flag, busy-waits with
`usleep(100000)` (0xa6f200, 100 ms) while globals `0x11c79d8` or `0x11c3d70`
are non-zero, logging `uac` / `wait uac in %s` / `wait uac out %s` /
`usb_dac_done` (0x9b826c/0x9b8774/0x9b8784/0x9b87a8), then calls 0x702ec0,
closes fd at `0x11c3d58` if open and clears state. No timeout is visible
(**observed**; a stuck UAC thread could block the UI — **inferred**).

## 4. Dock mode's in-player ADB responder (`sa_adb`)

This is separate from K90adb/adbd.

- `0x46dd00(enable)` manages `sa_adb`: global `0xb92614`; `0x7117c0` on
  enable, `0x7118c0` on disable; logs `sa_adb_init` / `sa_adb_done`
  (0x936ae4/0x936af4) (**observed**).
- `0x7117c0` opens `/dev/android_adb` (0x9ba29c, pointer at 0xad9868,
  O_RDWR) and starts thread `0x711340` with a 0x20000-byte stack; logs
  `sa_adb_init`. `0x7118c0` clears active state, waits up to ~99x10 ms for
  thread exit, closes fd, logs `sa_adb_done` (**observed**).
- `0x711340` is an ADB-protocol reader/responder: it reads 24-byte ADB
  headers from `/dev/android_adb`, checks magic/length (`check_amsg(): invalid
  magic`, `MAX_PAYLOAD`), handles `CNXN`, `OPEN`, `OKAY`, `WRTE`-style
  commands, and logs `unknown cmd:%x`. The only service string recognised in
  the OPEN payload is **`tcp:1281`** (0x9ba228); it logs `sa adb connect`
  (0x9ba234) and uses `0x710e40` to write packets. No `shell:` service string
  exists in hiby_player (**observed**; exact purpose/peer of `tcp:1281` not
  established).
- Start/stop trigger: message dispatch table at `0x9318f0` maps event
  `0x1003` -> `0x4532c0` (USB insert, log strings around 0x9312e4/0x9312f4)
  and `0x1004` -> `0x4533e0` (USB remove, 0x931300). Both read setting 8:
  - insert: if mode==1 -> Storage UI branch; if mode==0 -> DAC UI branch; else
    (mode==2 Dock) `0x46dd00(1)` starts `sa_adb` (0x4532f8).
  - remove: if mode==1 or 0 -> UI branches; else (mode==2 Dock)
    `0x46dd00(0)` stops `sa_adb` (0x453414).
  So `sa_adb` is started by a USB-insert event, not by
  `system_if_usb_select_device` itself. Switching *away* from Dock to
  DAC/Storage stops it via `0x46dd00(0)` in those branches; switching *to*
  Dock does not start it until an insert event (replug) — **inferred** for
  the "already connected" case.

Confidence: high for code paths, medium for runtime behavior of
`/dev/android_adb` and `tcp:1281`.

## 5. About test mode and K90adb

### 5.1 About title handler

- `about_dev_tv_title` string at 0xab4da4; its callback pointer at
  0xab4dec -> `0x4ff220` (**observed**). Layout
  `usr/resource/layout/theme2/hiby_about_dev.view` places it at x=52,y=35
  (Back button covers x 0..80).
- Tap counter global `0x1194a18`; increments on each tap; fires when count
  >= 10 (`slti ... 0xa`, 0x4ff250/0x4ff254) (**observed**).
- On fire: opens dialog `"adb"` (0x936bac; layout `dialog/adb.dlg`, child
  `tv_adb` 0x959fa4) via 0x47ee60 at 0x4ff294; if dialog or `tv_adb` is not
  found it resets the counter without toggling (**observed**).
- Reads `get_adb()` (`0x46da40`, returns global `0xb9250c`), computes
  `enable = (get_adb()==0)` (0x4ff2c4-0x4ff2cc).
  - enable: sets `tv_adb` text to UTF-16 `"Test mode turn on"` (0x959fdc),
    then checks virtual path `L"a:\"` (0x952644) via `0x46fe80`; if it exists
    (return != -1), runs `system("cp /data/usrlocal_media.db /mnt/sd_0/")`
    (0x959fac) at 0x4ff304-0x4ff30c.
  - disable: sets text to UTF-16 `"Test mode turn off"` (0x95a000); skips the
    copy.
  - both: refresh view (`0x45b900`), call `0x46d9e0(enable)`, set dialog flag
    `+0x5c=1`, reset tap counter (**observed**).

Confidence: high. Copy runs only on the turn-on path, and only if `a:\` is
accessible (SD mounted) — **observed** code; behavior with no card is
inferred from `access()` return.

### 5.2 `set_adb` and scripts

- `0x46d9e0(on)`: if `on==0` runs `system("/etc/init.d/K90adb stop")`
  (0x936a24); if non-zero runs `system("/etc/init.d/K90adb start")`
  (0x936a08); stores `on` at global `0xb9250c` (**observed**). Only caller:
  About handler 0x4ff31c.
- `etc/init.d/K90adb start` (**observed**, rootfs):
  1. `cd /sys/class/android_usb/android0`
  2. `echo 0 > enable`
  3. `echo 18d1 > idVendor`, `echo d002 > idProduct`
  4. `echo adb > functions`
  5. `echo 1 > enable`
  6. `/sbin/adbserver.sh &`
- `sbin/adbserver.sh`: `killall adbd` / `killall -9 adbd`, then infinite
  loop `while [ 1 ]; do /sbin/adbd; sleep 1; done`.
- `K90adb stop` -> `/sbin/kill_adbserver.sh &` -> `killall adbserver.sh`,
  `killall adbd`, `killall -9 adbd`. It does **not** write `enable=0`, does
  **not** restore IDs/functions, and does not call `system_if_usb_select_device`.
- `/sbin/adbd` strings reference `/dev/android_adb` and `auth_enabled`; the
  recovery role previously concluded the stock adbd imports no setuid call
  (root shell inferred). K90adb sets only VID/PID/functions; it does not set
  `bDeviceClass/SubClass/Protocol` or descriptor strings, so those retain
  values from the previous mode (**observed**).
- `etc/init.d/Khid` (32BB:0004, `uac_sa,hid`, product `RS2`, manufacturer
  `HiBy`, serial `HiBy RS2`) exists in the rootfs but has no references from
  the player or scripts and is not an `S*` init script (**observed**; stale
  other-model script).
- `rcS` runs only `/etc/init.d/S??*`, so neither `K90adb` nor `Khid` runs at
  boot (**observed**). `K90adb` has no boot symlink.

Confidence: high.

## 6. Risks / hazards

1. **Test-mode adb is not tied to `usb_mode`.** `set_adb`/K90adb state is
   RAM-only (`0xb9250c`) and is not saved in `/data/user.ini`; it is not
   restored at boot. But while running, choosing DAC/Storage/Dock in Settings
   calls `system_if_usb_select_device`, which never stops K90adb/adbd. In
   Dock mode the gadget still has `functions=adb`; if test-mode `adbd` was
   running, a root adb shell can remain reachable even though the About
   "Test mode" indicator is not active. Switching to DAC/Storage leaves
   `adbserver.sh` retrying `/sbin/adbd` every second (**observed** code;
   runtime effect **inferred**).
2. **K90adb stop leaves the gadget configured.** It kills adbd/adbserver but
   leaves `enable=1`, `idVendor=18d1`, `idProduct=d002`, `functions=adb`.
   Host still sees 18d1:d002 with no adbd until another mode write or reboot.
   About "Test mode turn off" does not restore the previous mode/IDs
   (**observed**).
3. **K90adb start inherits stale class/descriptor state.** It does not set
   `bDeviceClass/SubClass/Protocol` (could remain 239/2/1 from DAC mode) nor
   `iProduct/iManufacturer/iSerial` (could remain `R3PRO`/`HiBy`/`HiBy R3PRO`
   from the previous `system_if_usb_select_device` call) (**observed**).
4. **About enable copies `/data/usrlocal_media.db` to the SD root**
   (`/mnt/sd_0/`) whenever `a:\` is accessible. This can expose local media
   database contents on a removable card; it happens on every 10th-tap
   enable, not on disable. Remove/avoid SD before using the egg (**observed**
   command; file contents not inspected here).
5. **Fixed, non-unique USB serial/descriptor strings.** `iSerial` is always
   `"HiBy R3PRO"` and mass-storage inquiry is always
   `HiBy` / `R3PRO U-DISK` / `0000`, for every unit and mode (**observed**).
6. **USB mode changes write NAND (`/data/user.ini`) and reconfigure the live
   gadget with no error checking.** Write failures are ignored; `enable=0`
   disconnects the host. Switching from DAC to Storage/Dock busy-waits for
   UAC state (`0x7043c0`) with no timeout; a stuck audio/UAC thread can hang
   the UI (**observed** code, deadlock **inferred**).
7. **Dock mode advertises Google VID/PID `18D1:0D02` with `adb` function but
   does not start stock `adbd`.** It can confuse host `adb` tooling; the
   player's own `sa_adb` responder listens on `/dev/android_adb` and only
   recognises service `tcp:1281`. Host-side effect of that service is
   unverified.
8. **`system_if_usb_select_device` and K90adb invoke root shell helpers.**
   `0x7026a0(0)` can run `/sbin/kill_adbserver.sh &` via `system()`, and
   K90adb start/stop run `system()` on `/etc/init.d/K90adb`; `/` is remounted
   rw. Any writable rootfs compromise becomes root command execution; a
   hardened custom image should replace these with direct syscalls/scripts
   and verify paths (**observed**; hardening recommendation **inferred**).
9. **Dock mode `sa_adb` starts only on USB insert, not on mode switch.** If a
   user switches to Dock while already plugged in, the custom responder may
   not run until replug; switching to Dock also does not stop a previously
   running `sa_adb` from... (it would already be stopped by DAC/Storage
   branches) — see §4 (**inferred**).

## 7. Open questions

- Does Dock mode actually enumerate on hardware, and does `f_adb` create
  `/dev/android_adb` while `adbd` is not running? (static only; no device.)
- What is the peer/protocol behind the in-player ADB service `tcp:1281`? The
  reader/writer packet loop was not fully traced to its consumer.
- Does switching to Dock while already connected require a replug for
  `sa_adb` to start? (`usb_insert` message source/timing not observed on
  hardware.)
- Can the no-timeout UAC wait in `0x7043c0` hang in practice if the USB audio
  stream is wedged? (needs runtime test.)
- Is `/data/user.ini` actually created on first boot or only after the first
  settings save? Defaults path is clear; runtime file lifecycle not tested.
- Whether test-mode `adbd` can be stopped by any path other than the About egg
  or `0x7026a0`'s `kill_adbserver.sh` (which requires function-state 1,
  apparently never set by the stock mode switch).
- Exact host behaviour when K90adb stop leaves 18d1:d002 enabled with no
  adbd, or when switching from test-mode adb to Storage/DAC with adbd still
  looping.
