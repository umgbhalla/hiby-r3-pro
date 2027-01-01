# p42 — test mode / About easter eggs / factory reset / hidden staff page

Role: `p42-test-mode`. Static RE only; no device, adb, USB, network or emulator was used.
Inputs: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`
(7,236,200 B, MIPS32r2 LE, stripped, SHA-256 `d468ed2c281538469a6b28d33dcf545b7b79ec84dda906d462364814f8a5eb74`),
the init/recovery scripts, and the `.view`/`.dlg`/`.ini` resources under the same rootfs.
`hiby_player` ELF base is `0x00400000`; for `.rodata`/`.data`, `vaddr = file offset + 0x400000`.
All code addresses below are virtual addresses. Analysis used `rizin 0.9.1` and small
`python3 -I` read-only scanners in the role scratchpad. Nothing was executed.

Labels: **observed** = read from disassembly/strings/resource; **inferred** = reasoning from the
observed code; **unknown** = not established.

## 1. Short answer

- The About title 10-tap handler is **`0x4ff220`** (previously cited as `0x4ff31c`; `0x4ff31c`
  is the `jal 0x46d9e0` inside that function, not the function start). It increments a BSS
  counter at **`0x1194a18`**, and on the 10th tap opens `adb.dlg`, sets its `tv_adb` text to
  `L"Test mode turn on"` or `L"Test mode turn off"`, toggles K90adb and (only when enabling)
  attempts to copy `/data/usrlocal_media.db` to `/mnt/sd_0/`. **observed**
- Test mode is a small state holder: **`0x46d9e0(a0)`** runs
  `system("/etc/init.d/K90adb start")` when non-zero or `system("/etc/init.d/K90adb stop")`
  when zero, then stores `a0` in **`0xb9250c`**. **`0x46da40()`** returns that global; it is
  the only reader (`0x4ff2c4`). No boot-time load and no other writer were found. **observed**
- Ten taps on the **logo icon** (`about_dev_iv_icon`, handler **`0x4ff160`**) or on the
  **build-time line** (`about_dev_tv_buildtime`, handler **`0x4ff1c0`**) open the hidden
  `hiby_staff` credits page via **`0x500d20`**. Both handlers share counter **`0x1194a14`**,
  so taps on either widget accumulate (e.g. 5 + 5 triggers). Entering the About page resets
  both counters in **`0x4ff140`**. **observed**
- The hidden staff page renders **`DEVELOPMENT TEAM STAFF`**, five developer names/e-mails,
  `Firmware Built : Feb  7 2023  14:17:46`, `SVN Version: 目录  未版本控制`, and HiBy Music
  contact lines from the pointer table at **`0x95a550`**. It has no visible Back button in
  the view; the root-view handler **`0x500f00`** destroys it. **observed**
- Tapping the visible serial-number field (`about_dev_tv_serial_number_attr`, handler
  **`0x4ff3e0`**) opens a QR-code dialog containing the serial string obtained from
  **`/proc/jz/efuse/efuse_serial_nb`** through `0x46d9a0`→`0x6fd040`. **observed** (QR image
  rendering itself not exercised).
- Factory restore is a normal Settings dialog (`restore.dlg`), not a tap counter. Confirm
  handler **`0x4c5de0`** reads the checkbox at `restore_iv_select+0x190` and calls
  **`0x46c7c0`**, which writes `recovery_data` (checkbox off) or `recovery_all` (checkbox on)
  into `/data/recovery_all`, then runs `system("reboot")`. On boot `S39_recovery` consumes
  that file and `recovery_all.sh` deletes `/data` (preserving only `usrlocal_media.db` for
  `recovery_data`). **observed**
- No other About-page tap counter or hidden factory/test view was found. The only other
  test-ish hooks seen are the Settings USB-mode **ADB** option (separate from K90adb),
  `adb.dlg` itself, `/etc/profile` aliases `adbon`/`adboff`, and a Bluetooth DUT helper
  `0x46c6e0` whose user-reachable entry point was not identified. **observed/open**

## 2. About page wiring and view descriptor table

The About view is `usr/resource/layout/theme{1,2}/hiby_about_dev.view`, root
`vg_about_dev_hiby`. Both themes define the same widget names; coordinates differ for
theme1/theme2 (theme2 title `x=52 y=35 w=240 h=24`, icon `x=42 y=82`, buildtime `x=50 y=460`).

`hiby_player` keeps a descriptor block in `.data` starting at **`0xab4b20`**
(`"hiby_about_dev.view"`), followed by 0x60-byte widget records: a 0x40-byte name field and
callback pointers. For the clickable widgets the relevant pointer is at `record+0x48`.
**observed** from `.data` at `0xab4c24..0xab4fe4`:

| Record name | Name field | Handler pointer | Handler |
|---|---|---:|---:|
| `vg_about_dev_hiby` | `0xab4c24` | `0xab4c64/68/78/7c` | `0x4ff480`, `0x4ff820`, `0x4ff6e0`, `0x4ff800` (root/touch/scroll helpers) |
| `about_dev_iv_back` | `0xab4c84` | `0xab4ccc` | `0x4ff380` |
| `about_dev_tv_serial_number_attr` | `0xab4ce4` | `0xab4d2c` | `0x4ff3e0` |
| `about_dev_iv_icon` | `0xab4d44` | `0xab4d8c` | `0x4ff160` |
| `about_dev_tv_title` | `0xab4da4` | `0xab4dec` | **`0x4ff220`** |
| `about_dev_iv_facebook` | `0xab4e04` | `0xab4e4c` | `0x4ff6a0` |
| `about_dev_iv_wechat` | `0xab4e64` | `0xab4eac` | `0x4ff660` |
| `about_dev_iv_microblog` | `0xab4ec4` | `0xab4f0c` | `0x4ff580` |
| `about_dev_iv_post_bar` | `0xab4f24` | `0xab4f6c` | `0x4ff620` |
| `about_dev_tv_buildtime` | `0xab4f84` | `0xab4fcc` | `0x4ff1c0` |
| `hiby_staff.view` | `0xab4fe4` | — | view name |
| `vg_staff_hiby` | `0xab50e8` | `0xab5138` | `0x500f00` |

Creator/initializer: **`0x4fef40`** builds the About view state, calls `0x4ff880` (loads
`hiby_about_dev.view` using descriptor `0xab4b20`/`0xab4c24`), registers the widget table
(`0x4ff960` → `0xab4c84`), loads dynamic fields, sets callbacks, and calls `0x4ff140` to
zero both counters. Back handler `0x4ff380` finds `vg_about_dev_hiby` via `0x485b20`, calls
`0x45b000` then `0x4fdf00` to close/destroy the view. **observed**

## 3. Test-mode (ADB) About easter egg — `0x4ff220`

### 3.1 Tap arithmetic and exact effect

`0x4ff220(a0=event, a1=?)` **observed**:

1. `s1 = *(a1+0x50)` (the tapped widget). If null, return 1.
2. `count = (*(int*)0x1194a18) + 1`. If `count < 10`, store `count` at `0x1194a18` and
   return 1. Note `slti`/branch means the 10th tap is `count == 10`. **observed**
3. On the 10th tap:
   - `0x47ee60(a0="adb" @ 0x936bac, a1=s1, a2=1000, a3=0)` opens the registered dialog
     named `"adb"` (`usr/resource/layout/theme{1,2}/dialog/adb.dlg`, root
     `vg_dialog_adb`, single textview `tv_adb`, 300×186 modal) attached under the About
     container. `a2=1000` is the dialog timeout field (inferred ms). If it fails
     (`v0==0`) the handler skips the toggle, marks nothing, resets the counter and
     returns.
   - `0x485b20(*(s1+0x24), "tv_adb" @ 0x959fa4, "textview" @ 0x92c9f0)` finds the
     textview inside the main widget tree. If not found it also skips the toggle.
   - `0x46da40()` returns the current test-mode flag; `s4 = (old_state == 0)` is the new
     state (1 = on, 0 = off). **observed**
   - Calling the textview's virtual set-text method (`*(tv_adb+0x190)`) with
     **`0x959fdc`** UTF-16LE `L"Test mode turn on"` when turning on, or **`0x95a000`**
     UTF-16LE `L"Test mode turn off"` when turning off. **observed**
   - **Only when turning on** (`s4 == 1`): calls
     `0x46fe80(0x952644, 0)` — a path-access helper whose argument is UTF-16LE
     `L"a:\"` — and if the result is not `-1`, calls
     `system("cp /data/usrlocal_media.db /mnt/sd_0/")` at `0x4ff304..0x4ff30c`.
     When turning off the branch at `0x4ff2d4` jumps directly to `0x4ff354` and never
     runs the copy. **observed**
   - Calls `0x45b900(event, tv_adb)` (UI update/notify) and then
     `0x46d9e0(s4)` to start/stop adb. **observed**
   - Sets `*(s3+0x5c)=1` on the dialog object (inferred dialog dismiss/ack field),
     resets `0x1194a18=0`, returns 1. **observed field write; inferred semantics**

The static strings `L"Test mode turn on"` and `L"Test mode turn off"` are UTF-16LE, which is
why a plain ASCII `strings` run only shows their first character `T` (they begin at
`0x959fdc` and `0x95a000`). The dialog template `adb.dlg` exists in both themes; its
`tv_adb` is the only control. **observed**

### 3.2 K90adb start/stop — `0x46d9e0` and `0x46da40`

`0x46d9e0(a0)` **observed**:

```c
if (a0 != 0) system("/etc/init.d/K90adb start"); // 0x936a08 at 0x46da1c
else         system("/etc/init.d/K90adb stop");  // 0x936a24 at 0x46d9fc
*(int*)0xb9250c = a0;
```

`0x46da40` is simply `lui v0,0xb9; jr ra; lw v0,0x250c(v0)` = return `*(int*)0xb9250c`.
The only call to `0x46da40` in the binary is `0x4ff2c4`; the only `jal 0x46d9e0` is
`0x4ff31c`. No boot read, no `/data` persistence and no other writer of `0xb9250c` exist
(checked all `lui`+`lw/sw` references to `0xb9250c`). **observed** → test mode is off after
every reboot unless toggled again. **inferred**

`etc/init.d/K90adb` (observed content):

- `start`: `cd /sys/class/android_usb/android0`; `echo 0 > enable`; `echo 18d1 > idVendor`;
  `echo d002 > idProduct`; `echo adb > functions`; `echo 1 > enable`; `cd -`;
  `/sbin/adbserver.sh &`.
- `stop`: `/sbin/kill_adbserver.sh &`.
- `/sbin/adbserver.sh`: `killall adbd`; loops `/sbin/adbd` then `sleep 1`.
- `/sbin/kill_adbserver.sh`: `killall adbserver.sh`; `killall adbd`; `killall -9 adbd`.

Observed consequences/inferences:

- Test-mode USB ID is **18d1:d002**, functions `adb`; `stop` does **not** rewrite
  `enable`/IDs/functions, it only kills adbd and the adbserver script. The gadget may stay
  enumerated as 18d1:d002 with no adbd until reboot or another USB-mode change. **inferred**
- K90adb is not in `/etc/init.d/rcS`; only the About handler invokes it. `/etc/profile`
  also defines shell aliases `adbon='/etc/init.d/K90adb start'` and
  `adboff='/etc/init.d/K90adb stop'`, useful on the UART/shell but not at boot.
  **observed**
- This is distinct from the Settings **USB mode → ADB** option (`settings_usb_mode`
  dialog, USB function only at 18d1:0d02); see p39-usb-modes for that path. **observed**

### 3.3 Database copy check (`0x46fe80` → `access`) and SD path

At `0x4ff2e8` the handler passes `0x952644` to `0x46fe80`. `0x952644` is UTF-16LE
`L"a:\"`, which physically lives as the tail of the wide string `L"samba:\"` at `0x95263a`
(constant tail-merging). `0x46fe80(path, mode)` does:

1. `0x459680` converts UTF-16LE to UTF-8 into a stack buffer (observed UTF-16 decoder).
2. `0x46ef80(in, out)` resolves drive prefixes: for `'a'`/`'A'` followed by `':'` it calls
   **`0x468460(0)`**, which returns the BSS buffer **`0xb922d4`**; for `'b'`/`'B'` it returns
   **`0xb923d8`**; it then appends the remainder with `\`→`/`.
3. Startup function **`0x468840`** initialized those buffers with `getenv("SDCARD0")`
   (`0x93568c`) or fallback `"/mnt/sd_0/"` (`0x92d4f4`), and `SDCARD1`/`"/mnt/sd_1/"`
   (`0x935694`/`0x93569c`).
4. `0x46fe80` then calls `access(resolved_path, mode)` (import `access` at `0xa6eed0`).

So the copy guard is effectively **`access("/mnt/sd_0/", F_OK)`** (unless environment
overrides `SDCARD0`), followed by the literal shell command
`cp /data/usrlocal_media.db /mnt/sd_0/`. It writes/overwrites
`/mnt/sd_0/usrlocal_media.db`; it is skipped on turning test mode off. **observed**;
whether an inserted-but-unmounted card can leave an empty `/mnt/sd_0/` that passes
`access()` is **inferred/unknown**. Removing the card before tapping is still the safe
mitigation (as recovery.md notes). `/data/usrlocal_media.db` also appears at `0x92a9ec`.

## 4. Hidden staff / credits page (`hiby_staff`)

### 4.1 Two 10-tap triggers, one shared counter

- **Logo/icon:** handler **`0x4ff160`**, record `about_dev_iv_icon` (`0xab4d44`, pointer at
  `0xab4d8c`). If widget non-null, increments `0x1194a14`; if `<10` stores and returns; at
  10 calls **`0x500d20(widget, "hiby_staff" @ 0x959f98)`**, then resets `0x1194a14=0`.
- **Build-time line:** handler **`0x4ff1c0`**, record `about_dev_tv_buildtime` (`0xab4f84`,
  pointer at `0xab4fcc`). Identical logic on the **same global `0x1194a14`**.

Because both read/write the same global, taps on logo and build-time line are combined.
Both handlers also check `*(a1+0x50)` non-null before counting. **observed**
`0x4ff140` (called from About creator `0x4fef40` at `0x4ff0fc`) clears both `0x1194a14` and
`0x1194a18`; leaving and re-entering About resets both progress counters. **observed**
No other writers/readers of `0x1194a14`/`0x1194a18` exist besides these handlers and
`0x4ff140` (verified by scanning all `lui`+`lw/sw` references). **observed**

### 4.2 Page construction and content

`0x500d20(parent_widget, view_name)` allocates a 0x430-byte state, calls **`0x500f60`**
(loads descriptor `0xab4fe4` `hiby_staff.view` and root record `0xab50e8`
`vg_staff_hiby` into a 0x164 view buffer), attaches it with `0x48ae60`, and installs
callbacks:

- `0x43a360(..., 0x500c20, state)` — destroy/cleanup (`0x500c20` frees state+0x414/0x418/0x41c
  buffers and removes the view).
- `0x45b180(view, 0x500a60)` — draw/update callback.
- `0x45b140(view, 0x5008e0)` — scroll callback.
- `0x474ee0(0xf, 0x32, 0x5007a0, state)` — periodic redraw/scroll timer (15, 50? observed
  constants).
- Root handler `0x500f00` (pointer at `0xab5138`) looks up `vg_staff_hiby`, calls
  `0x45b000` then `0x500c20` to close the page. **observed**

`0x500a60` is the renderer. It first draws title **`0x95a0ec`** `"DEVELOPMENT TEAM STAFF"`
in color/size from the widget, then walks a null-terminated pointer table at
**`0x95a550`** (entries `0x95a550..0x95a5b0`, terminator `0` at `0x95a5b4`) drawing each
line. **observed** table contents:

```
0x95a114  "______________________"
0x9be018  ""                         (empty/blank line)
0x95a12c  "Fanoble Meng"
0x95a13c  "fan@hiby.com"
0x9be018  ""
0x95a14c  "Errorcode Wong"
0x95a15c  "whl@hiby.com"
0x9be018  ""
0x95a16c  "Ringsd Deng"
0x95a178  "ringsd@hiby.com"
0x9be018  ""
0x95a188  "Kappen Van"
0x95a194  "fankaipeng@gmail.com"
0x9be018  ""
0x95a1ac  "Jianhui Xu"
0x95a1b8  "xjh@hiby.com"
0x9be018  ""
0x95a114  "______________________"
0x9be018  ""
0x95a1c8  "Firmware Built : Feb  7 2023  14:17:46"
0x95a1f0  "SVN Version: 目录  未版本控制"
0x9be018  ""
0x95a218  "HibyMusic   http://www.hiby.com"
0x95a238  "service@hiby.com"
0x9be018  ""                         (terminator at 0x95a5b4)
```

The scroll offset is state+0x428, incremented by 2 per draw and clamped at 0x1d6 (470), so
the credits list is longer than one screen and scrolls/animates. The view resource
`hiby_staff.view` only has a full-screen `staff_iv_bg` imageview (no text controls), which
is why all text is rendered in code. **observed**; visual appearance not tested.

## 5. About page values, serial number QR, machine code

### 5.1 Dynamic values

About creator `0x4fef40` copies a 12-pointer name list from **`0x959f50`** onto the stack,
then loops calling **`0x4fe0e0(container_state, 0, name)`** for each entry:
`about_dev_tv_manufacturer`, `about_dev_tv_model`, `about_dev_tv_version`,
`about_dev_tv_wifi_mac_val`, `about_dev_tv_capacity_val`, `about_dev_tv_hiby`,
`vg_about_dev_hiby`, `about_dev_tv_serial_number_attr`, `about_dev_iv_microblog_zoom`,
`about_dev_iv_post_bar_zoom`, `about_dev_tv_attention`, `about_dev_tv_buildtime`.
`0x4fe0e0` is a string-dispatch function with inlined `strcmp` cases. **observed**

| Field / name | Evidence / value |
|---|---|
| `about_dev_tv_manufacturer` | `0x4fe3b4` sets `L"HiBy R3PRO"` (`0x959d18`). **observed** |
| `about_dev_tv_model` | `0x4fe454`: if `about_dev_tv_manufacturer` widget is absent it appends `L"HiBy R3PRO"` (`0x959d18`) + `L"  "` (`0x959d30`); `about_dev_tv_version` absent appends `L"2.2"` (`0x92ac80`, UTF-16LE). Both widgets are absent from the R3 Pro layout, so the model line becomes `HiBy R3PRO  2.2`; layout ini supplies `HiBy R3PRO` as fallback. **observed code; inferred final string** |
| `about_dev_tv_version` | `0x4fe528` sets `L"2.2"` (`0x92ac80`). **observed** |
| `about_dev_tv_serial_number_attr` | `0x4fe2e0`: reads existing text of hidden `about_dev_tv_serial_number` (`0x959dd0`), gets serial from `0x46d9a0("R3PRO" @ 0x9320f4, buf, 0x40, 1)`, converts UTF-8→UTF-16 via `0x45a9e0(case 3, …)`, appends (`0x41fb60`) to the label and sets text on the attr widget. **observed** |
| `about_dev_tv_buildtime` | `0x4fe7d4`: formats `"BuildTime: %s %s"` (`0x959f14`) with `"Feb  7 2023"` (`0x92aab0`) and `"14:17:46"` (`0x959f28`), converts via `0x459b80` and sets text. **observed** (matches binary build timestamp). |
| `about_dev_tv_capacity_val` / `wifi_mac_val` / `bt_addr` etc. | Other `0x4fe0e0` branches get capacity (`0x4fee80`/`0x4fee88` timer calls `0x4fe0e0` when float changes) and MAC/address values; not visible in the stock layout (capacity/wifi/email/website labels are `visible:hide` in the view; theme layouts define only model, capacity, wifi, email, website, serial, attention, social icons, buildtime). **observed layout** |
| `about_dev_tv_machine_attr` / `about_dev_tv_machine` | Code exists at `0x4fe574`/`0x4fe8f8` but **neither widget name exists in either R3 Pro layout**, and `about_dev_tv_machine_attr` is absent from the `0x959f50` refresh list. Likely shared code for another HiBy model; not reachable in stock R3 Pro UI. **observed** |

`about_dev.ini` (for every language; UTF-16LE) contains `model`, `capacity`, `email`,
`official_website`, `wifi_mac`, `serial_number`, `attention`, `hiby_player`, `hiby_music`
and **`machine_code`** (`"Machine Code："`). The `machine_code` string is present in all
resource languages but no R3 Pro layout control uses it. **observed**

### 5.2 Serial-number getter and QR dialog

- `0x46d9a0(key, out, size, flag)` simply tail-calls **`0x6fd040`**. `0x6fd040` checks
  `strlen(key) < 32`, copies the key (`"R3PRO"`), calls **`0x6fc900`** with path
  **`0x9b7410` = `"/proc/jz/efuse/efuse_serial_nb"`** (opens/reads up to 8 bytes, strips a
  trailing newline), and then formats a check/digit string into `out`. Exact checksum/format
  algorithm was not fully decoded. **observed path + wrapper; formatting partially unknown**
- Tapping `about_dev_tv_serial_number_attr` invokes **`0x4ff3e0`**: it calls
  `0x46d9a0("R3PRO", buf, 0x40, 1)` into a 0x40-byte stack buffer, then calls
  **`0x500660(event, widget, &desc)`** with `desc.type=0`, `desc.len=strlen(serial)`,
  `desc.ptr=serial`.
- `0x500660` allocates a 0x1a8 state, selects dialog resource **`0x95a5d4` `"qrcode"`**
  (`usr/resource/layout/theme{1,2}/dialog/qrcode.dlg`, root `vg_dialog_qrcode`, controls
  `qrcode_tv_title`, `qrcode_iv_qrcode`) when type 0; type 2 selects
  `"tidal_qrcode"` (`0x95a0c4`) and calls `0x455c00(1)`. It copies up to 0x100 bytes of the
  payload into state+4 and sets callbacks `0x500320`/`0x4ff9a0`/`0x4ffc80`.
- `0x4ffc80` is a thunk into **`0x4ffa40`** (dialog on-load): it finds `qrcode_iv_loading`,
  `qrcode_iv_qrcode`, `qrcode_tv_tips`, `qrcode_tv_url`, `qrcode_tv_title`; for type 0 it
  reads `about_dev.ini` key `"serial_number"` (`0x95a080`) as the title (localized
  `"Serial number："`), for type 2 it sets title `L"Tidal Login"` (`0x95a0d4`). **observed**
- `0x500040` / `0x4ffd20` are the QR size/draw callbacks for `qrcode_iv_qrcode`; `0x4ff9a0`
  is cleanup. `0x500040` also calls `0x46c5e0` (sa-config read, see below). **observed**

### 5.3 Machine-code generation path (unreachable on R3 Pro)

At `0x4fe8f8` (`about_dev_tv_machine_attr`): it calls `0x46d9a0("R3PRO", sp+0x158, 0x40, 1)`,
logs `"machine_nb = %s\n"` (`0x959e20`) under tag `"about_dev_view_change"` (`0x959f80`),
then calls **`0x46c5e0(sp+0x118)`**. `0x46c5e0` opens **`/dev/sa-config`** with `open64(path, 2)`
(O_RDWR), issues **`ioctl(fd, 0xffff0010, buf)`** (`0xa6fb60` = ioctl; `0xa6eee0` = open64),
sets `buf[11]=0`, closes. The same ioctl is used by `/usr/bin/sa_config` (functions around
`0x400868`/`0x4008f4`/`0x400980`); it appears to be the sa-config read/get request for the
11-byte config string (inferred; kernel/driver side not inspected). Then `0x4fe9cc` takes
`strlen(sa_buf)` and for `i=2..len-1` XORs `serial_buf[i]` with `sa_buf[i]`, formats each
with `"%x"` (`0x9371ac`), concatenates into a hex string, converts UTF8→UTF16 and sets it on
the machine attr widget. **observed**, exact numeric helper `0x427240` and full semantics
partly **inferred**.

On the stock R3 Pro layouts the `about_dev_tv_machine_*` controls are absent and the name is
not in the refresh list, so this path is not executed by the stock UI; the `machine_code`
resource string is therefore not shown in About. **observed/inferred**

### 5.4 Social icon handlers (not hidden/factory)

`about_dev_iv_microblog` (`0x4ff580`), `about_dev_iv_post_bar` (`0x4ff620`),
`about_dev_iv_wechat` (`0x4ff660`), `about_dev_iv_facebook` (`0x4ff6a0`) call
**`0x501120(event, widget, mode)`** with mode 0/1/2 (microblog checks its `img_path` for
`"weibo"` via `strstr(widget+0x110,"weibo")` at `0x4ff5c0`). `0x501120` stores the mode and
opens `url_qrcode.dlg` (`"url_qrcode"` at `0x95a5d0`) with callbacks `0x5010a0`/`0x501040`.
These are normal social-link QR dialogs, not test/factory menus. **observed**

## 6. Factory reset flags and `/data/recovery_all`

### 6.1 Restore dialog → flag write

Resource: `usr/resource/layout/theme{1,2}/dialog/restore.dlg`, root `vg_dialog_restore`
(300×186); strings from `restore.ini` (`restore_if`, `restore_success`, `restore_fail`,
`reboot`, `rm_data`). Controls: `restore_tv_title`, `restore_iv_select` (checkbox),
`restore_tv_rm_data` ("Also delete playlist data" in English), `restore_tv_yes`,
`restore_tv_no`. **observed**

Controller **`0x4c5cc0`** wires:
- `restore_tv_yes` → **`0x4c5de0`** (via `0x45afe0`/`0x45b1c0`)
- `restore_tv_no` → **`0x4c6080`**
- `restore_iv_select` → **`0x4c6040`**
- Back/top handling via `iv_back` (`0x4c5cf4` `0x45be80` → `0x47e8c0(...,5)`).

`0x4c6040` handles event id 7 (click) on the checkbox: `state = (widget->0x190 == 0) ? 1 : 0`,
stores back to `widget+0x190`, and refreshes with `0x45b900`. Default state is 0 (unchecked).
**observed**

`0x4c5de0` (confirm `restore_tv_yes`, event id 7) **observed**:

1. Reads global **`0x11949a4`**; if already non-zero returns without action (reentrancy guard).
2. Calls `0x45b000` to resolve the dialog/view, enables `restore_tv_yes`, `restore_tv_no`,
   `restore_tv_rm_data`.
3. Resolves `restore_iv_select` and loads `s5 = *(int*)(select_widget+0x190)` (0/1).
4. Loads `restore.ini` key `"reboot"` as the pending status/title text and updates UI.
5. Calls **`0x46c7c0(s5)`**.
6. Sets `*(int*)0x11949a4 = 1` and returns 1.

`0x4c6080` is the cancel handler: on event 4 it clears `*(u8*)(ctx+0xc1)`; on event 7 if
`0x11949a4==0` it closes the dialog (`0x45b000` → `0x47e8c0(...,1)`). **observed**

`0x46c7c0(a0)` **observed**:

```c
0x46aa80(0);                                  // logs + system("bt_aptx off")
if (a0 == 0)
    system("echo recovery_data > /data/recovery_all");  // 0x936678
else
    system("echo recovery_all > /data/recovery_all");   // 0x936650
system("reboot");                              // 0x935e44
return;
```

- `0x46aa80(a0)` is the BT APTX helper: `a0==0` logs `"bt_aptx off\n"` and runs
  `system("bt_aptx off")`; non-zero logs/`bt_aptx on` (`0x935ffc/0x936008/0x936014/0x936024`).
  Here it is called with 0, turning aptx off before reset. **observed**
- Thus **unchecked** "Also delete playlist data" → file content `recovery_data\n`; **checked**
  → `recovery_all\n`. The shell redirect includes a trailing newline; `cat` in S39 strips it
  via command substitution. **observed**

### 6.2 Boot-time consumption: `S39_recovery` + `recovery_all.sh`

`etc/init.d/S39_recovery` (runs after `S30_mount_userdata`, before sys_server/player):
if `/data/recovery_all` exists, reads `recovery_mode=$(cat /data/recovery_all)`:
- if exactly `"recovery_all"` → `/usr/bin/recovery_all.sh` (no argument);
- else → `/usr/bin/recovery_all.sh 1`;
then `echo clear > /proc/jz/reset/reset`, `reboot`, `exit 1`. **observed**

`usr/bin/recovery_all.sh` **observed**:
1. `rm -rf /var/lib/bluetooth /var/lib/dbus /usr/var`.
2. Factory-mode presets (comment: "special for SMSL_DP5 project, other items can be ignored"):
   if `/data/factory_mode_c2` or `/data/factory_mode_c3` exist, copy them to `/usr/resource/`.
3. If `$1 = 1`: delete every entry in `/data` except `usrlocal_media.db` (loop `ls /data/`).
   Else (`rm -rf /data/*`) delete all of `/data`, including `usrlocal_media.db`.
4. If `/usr/resource/factory_mode_c2` or `factory_mode_c3` exist, copy them back into
   `/data/` and print `/copy factory_mode_c2/` etc.

No `factory_mode_c2`/`factory_mode_c3` files ship in the R3 Pro rootfs (`find` found none),
so those steps are no-ops unless a file is added. **observed** Note the exact string
comparison: any content other than `recovery_all` (including `recovery_data`, empty, or
arbitrary text) selects the `recovery_all.sh 1` branch which **preserves**
`/data/usrlocal_media.db`. **observed**

### 6.3 Other reset/recovery helper (firmware update, not factory reset)

**`0x46c580`** does a different recovery: calls `0x478980`, `0x42c280`, `0x6f04e0`,
`0x422b80(0x3c,1)`, `system("sync")` (`0x96c0d4`), `0x468420(1000)`, then
`system("echo recovery > /proc/jz/reset/reset")` (`0x936594`). It is called from
`0x4c6360`, `0x4ce3a8`, `0x4ce6d0` (firmware-update handlers that test files/paths with
`0x46fe80`). This sets the U-Boot recovery flag only; it is distinct from the
`/data/recovery_all` factory-reset flags above. **observed**

## 7. Hidden/test-related surfaces survey

| Surface | Static finding | Confidence |
|---|---|---|
| `adb.dlg` | Modal 300×186 with only `tv_adb`; opened by the About 10-tap handler via `0x47ee60("adb", widget, 1000, 0)`. No other reference to `tv_adb`. | observed |
| `settings_usb_mode.dlg` | Settings USB-mode dialog contains rows USB, DAC, **ADB** (`settings_usb_mode_tv_adb` / `_iv_adb_select`); this is the separate USB gadget mode path (Dock 18d1:0d02 / `system_if_usb_select_device`), not K90adb 18d1:d002. See p39. | observed |
| `developing.dlg` | Placeholder modal (`tv_developing`, `exception.ini` key `developing`). String `"developing"` at `0x94ffc4` is referenced by several UI handlers (e.g. `0x4a8614`, `0x4a8bd0`, `0x526cd0`, `0x5378d4`), likely for unimplemented features; no About/test wiring. | observed/likely |
| `/etc/profile` | `adbon`/`adboff` aliases call `/etc/init.d/K90adb start|stop`; `rb` alias reboots. Only useful once a shell exists (UART/adb). | observed |
| Bluetooth test/DUT | `0x46c6e0(a0)` runs `hcitool -i hci0 cmd 0x08 0x000A 01`, `... 0x0008 13 ...`, `... 0x000A 00` via `system()` and logs `system_if_bluetooth_test_switch`-related activity; five callers found (`0x423324`, `0x423650`, `0x43d624`, `0x47a49c`, `0x47ac0c`). The format string `"system_if_bluetooth_test_switch = %d\n"` at `0x936534` has no direct `lui/addiu` xref found (possibly stale/other model). No About tap or settings row wiring found. | observed/open |
| Other 10-tap counters | Scanned all `slti/sltiu ...,0xa` sites with nearby increment; the only UI tap counters in the About area are `0x4ff184/0x4ff1e4/0x4ff250`. Other sites are codec/library/loop code. No other About/menu counter found. | observed (scan, not exhaustive proof) |
| `/ui_data/player` hook | S92 can start `/ui_data/player` instead of stock player; unrelated to About/test mode, but toggling test mode from a custom player would need its own K90adb call. | observed |

## 8. Notes/corrections relative to existing research

- `docs/research/recovery.md` cites handler `0x4ff220` (correct) and adb start/stop
  `0x46d9e0` (correct); some bus messages cite `0x4ff31c`, which is the `jal` site inside
  the handler, not the entry. **observed**
- Existing docs say "Ten taps on the logo or build date open `hiby_staff`". Confirmed, and
  additionally the two triggers share one counter (`0x1194a14`), so mixed taps add up; and
  the About page creator resets both counters. **observed**
- The “Test mode turn on/off” text is displayed in a real `adb.dlg` modal (`tv_adb`), not
  a bare OS toast; the handler sets it before calling K90adb. **observed**
- The database copy is only run on the **enable** transition; its guard resolves the
  UTF-16 path `L"a:\"` to `getenv("SDCARD0")` or `/mnt/sd_0/` and tests `access(path,0)`
  before `system("cp /data/usrlocal_media.db /mnt/sd_0/")`. **observed**
- Factory reset flag values are exactly `recovery_data` (default/unchecked → preserve media
  DB) and `recovery_all` (checkbox "Also delete playlist data" checked → delete all `/data`).
  `S39_recovery` treats any non-`recovery_all` content as the preserving branch. **observed**
- `about_dev_tv_machine_attr`/`machine_code` code exists but is not wired into the R3 Pro
  layout; do not expect a machine-code field on stock R3 Pro About screen. **observed**
- `about_dev_tv_serial_number_attr` is clickable and opens a serial-number QR dialog; the
  serial source is `/proc/jz/efuse/efuse_serial_nb`, not `/proc/cpuinfo` or a config file.
  **observed**

## 9. Open questions

1. Exact formatting/checksum in `0x6fd040` (efuse serial string) and role of the `a3=1`
   argument; not fully decoded.
2. Exact semantics/direction of `/dev/sa-config` ioctl `0xffff0010` in `0x46c5e0` (the
   buffer is used after the call and sa_config uses the same ioctl; likely a get/config
   request, but the kernel side was not inspected).
3. Whether `K90adb stop` leaves the USB gadget visible as 18d1:d002 until reboot (no device
   test); and whether an inserted-but-unmounted card can leave `/mnt/sd_0/` passing
   `access()` while `cp` still fails (static only).
4. Whether the Bluetooth DUT helper `0x46c6e0` is reachable from any user-visible hidden
   control on R3 Pro (its callers look like event/BT code; no About/settings binding found).
5. Visual/behavioral check of the `adb.dlg` timeout (`a2=1000` assumed ms) and staff-page
   scroll timing; static only.
6. Whether older firmware (1.1/1.2/1.7) shares these addresses/behaviors; only the stock
   2.2 binary was analyzed here.
