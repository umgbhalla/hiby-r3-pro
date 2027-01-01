# p40-bt-app — hiby_player Bluetooth app stack (static RE)

Date: 2027-01-01. Scope: stock 2.2 rootfs (`firmware/firmware/v2.2-mirror-extracted/`).
Static only: no device, adb/USB, network, or execution of firmware binaries.
Tools: rizin 0.9.1, Python 3 `-I` ELF/instruction scanning (private scratch scripts under
`/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/p40-bt-app/`).
Confidence is per claim; `observed` = read directly from bytes/disassembly/strings,
`inferred` = reasoned from observed code. Addresses are link-time VAs
(`hiby_player` is ET_EXEC at base `0x400000`; `bluetoothd`, the ALSA plugin and
`libbt-tools.so` are PIE-style with link base 0).

## 1. Component inventory (observed, high)

| Path | Size / format | Findings |
|---|---|---|
| `usr/bin/hiby_player` | 7,236,200 B, ELF32 MIPS32r2 LE, ET_EXEC, stripped, dyn links `libasound.so.2`, `libdbus-1.so.3`, `libdl.so.2`, `libpthread.so.0`, `libqrencode.so`, `libm/libc` | Does not link `libbluetooth`/`libbt-tools`; controls BT through `sys_server`, shell commands, `/var/run/sys_client`, ALSA PCM and abstract-socket HiByLink bridges. |
| `usr/sbin/bluetoothd` | 1,018,052 B, not stripped + DWARF line info; has `audio/a2dp.c`, `audio/unix.c`, `src/*` filenames | BlueZ **4.101** fork (`strings`: `4.101`, `BlueZ`, `http://www.bluez.org/`) with custom LDAC/APTX/AAC/UAT/UAT_TWS A2DP codecs and a custom `Hibylink` GATT server driver. |
| `usr/lib/libbluetooth.so.3.13.0` | 100,916 B | BlueZ 4-era library present; `bt-*` tools use `libbt-tools.so` instead. |
| `usr/lib/libbt-tools.so` | 218,332 B, not stripped, `debug_info` | Fork of bluez-tools `lib/bluez/*`, `lib/obexd/*`, `lib/dbus-common.c`, `lib/helpers.c` + custom `client.c`/`server.c` sharable client/server IPC helpers + cJSON. |
| `usr/bin/bt-{adapter,agent,connect,control,device,media,monitor}` | 10–24 KB each, not stripped | Bluez-tools CLI binaries; each links `libbt-tools.so`, `libdbus-glib-1`, `libdbus-1`, `libglib`, `libgobject`. |
| `usr/lib/alsa-lib/libasound_module_pcm_bluetooth.so` | 1,074,008 B, stripped but exports symbols, no debug | Heavy HiBy-modified A2DP ALSA plugin: embedded FDK-AAC encoder+decoder, SBC, dlopen LDAC and aptX encoders; speaks BlueZ audio abstract socket + reads `audio.conf` + pushes `BT:CODEC` events. |
| `usr/lib/libldacBT.so` | 72,092 B | LDAC encode+decode + ABR API; exports `ldacBT_*`, `ldaclib_*`, `ldac_ABR_*`; `ldacBT_get_version` returns `0x00020014` (0x9b54). |
| `usr/lib/libldacBT_enc.so` | 71,134 B | Alternative encode-oriented LDAC library with `ldaclib_*`; `ldacBT_get_version` returns `0x00020002` (0x6efc). Loaded by name `/usr/lib/libldacBT.so` from the plugin, so on-disk `libldacBT.so` is the normal plugin dependency. |
| `usr/lib/libldacBT_abr.so` | 7,363 B | LDAC adaptive bit-rate shim: imports `ldacBT_alter_eqmid_priority`, `ldacBT_get_eqmid`; exports `ldac_ABR_{get_handle,free_handle,Init,set_thresholds,Proc}`. |
| `usr/lib/libbt-aptx-bridge.so` | 5,572 B, stripped, ARM-style `__aeabi_*` imports present | Exports CSR aptX encoder API (`aptxbtenc_init/build/encodestereo`, `aptxEncode`, `aptxPostEncode`, `aptxbtenc_version`, …). Needs `libavm.so`; **`libavm.so` and `libbt-aptx.so` are absent from the extracted rootfs**. |
| `usr/bin/bt-{init,resume,suspend,done,enable,disable,deamon,codec,ldac}` | shell scripts | Boot/suspend/scan/adapter/codec control scripts; details §2/§6. |
| `etc/init.d/S40bt_init` | shell | `start`: `/usr/bin/bt_init &`; `stop`: `/usr/bin/bt_done`; commented `/usr/bin/bt_aptx_init`. |
| `etc/bluetooth/{main,audio,input,serial,network,proximity}.conf` | configs | `main.conf`, `audio.conf` are central (see §5). |
| `usr/resource/audio_back.conf`, `usr/resource/bt_name` | 1,646 B / `"HiBy R3PRO"` | backup config and default adapter name; `audio_back.conf` has no `DefaultCodec` either. |
| `data/btmac.txt` | `00:53:44:AA:BB:CC` | placeholder/template in rootfs; actual BT address comes from `sa_config bt_addr` (`/dev/sa-config`), see §6. |
| `/lib/firmware/BCM4345C5.hcd` | 55,291 B | Broadcom BT patchram loaded by `brcm_patchram_plus` over `/dev/ttyS0`. |

## 2. Boot / lifecycle scripts (observed, high)

`bt_init` and `bt_resume` are byte-identical; `bt_suspend` and `bt_done` are byte-identical (`cmp` on extracted files).

`/usr/bin/bt_init` (`etc/init.d/S40bt_init` starts it in background):
1. `mkdir -p /tmp/dbus /var/lib/dbus`; `dbus-uuidgen > /var/lib/dbus/machine-id`; `dbus-daemon --config-file=/etc/dbus-1/system.conf`.
2. `echo 1 > /sys/class/rfkill/rfkill0/state`; `sleep 1` (script comment: callers using `system()` must wait).
3. `bt_addr=$(sa_config bt_addr)`; starts
   `brcm_patchram_plus --enable_hci --baudrate 3000000 --no2bytes --patchram /lib/firmware/BCM4345C5.hcd /dev/ttyS0 --tosleep=50000 --use_baudrate_for_download --enable_lpm --bd_addr $bt_addr &`
4. `sleep 3`; `hciconfig hci0 up`; `sleep 1`; starts `bluetoothd`; `hciconfig hci0 reset`; `sleep 1`.
5. Starts `bt-agent &` and `bt-monitor &`.
6. If `/usr/resource/bt_name` exists: temporarily `bt-adapter --set Powered On`, `bt_name=$(cat /usr/resource/bt_name)`, `bt-adapter --set Name "$bt_name"`.
7. `bt-adapter --set Powered Off`; starts `bt-media &`; creates empty `/tmp/bt_init_ok`.

`/usr/bin/bt_done` / `bt_suspend`: `hciconfig hci0 down`; `killall bt-media bluetoothd brcm_patchram_plus`; `rm -rf /var/run/messagebus.pid`; `echo 0 > /sys/class/rfkill/rfkill0/state`; `sleep 1`; `killall dbus-daemon`.

`bt_enable`: `bt-adapter --set Powered On`; `bt-adapter --set Discoverable On`.
`bt_disable`: `bt-adapter --set Discoverable Off`; `bt-adapter --set Powered Off`.
`bt_deamon`: runs `bluetoothd` only if `ps -fe | grep bluetoothd` finds none.

`bt_codec <NAME>` (477 B shell): whitelist `SBC|APTX|AAC|UAT_1200|UAT_900|UAT_600|UAT_TWS|LDAC_HQ|LDAC_SQ|LDAC_MQ|LDAC_ABR`.
If `/etc/bluetooth/audio.conf` has no `DefaultCodec`, inserts `DefaultCodec=SBC` after the `MPEG12Sources=` line with `sed -i`; then `sed -i "s/\(^DefaultCodec=\)\(.*\)/\1${codec_type}/g" /etc/bluetooth/audio.conf`.
`bt_ldac on|off` inserts/updates `LDACSources=1|0` in `/etc/bluetooth/audio.conf` the same way.

Note: `hiby_player` contains command strings `bt_aptx on` / `bt_aptx off` and executes them via `system()` (0x46aa80, refs 0x936008/0x936024, callers 0x4232e8/0x46c7d0), but **no `/usr/bin/bt_aptx` or `bt_aptx_init` exists in the extracted rootfs** (also only commented out in `S40bt_init`). Treat as legacy/absent (observed, high).

## 3. Control architecture: hiby_player ↔ sys_server ↔ BlueZ tools

### 3.1 Local IPC endpoints (observed, high)

| Endpoint | Owner | Evidence |
|---|---|---|
| `/var/run/sys_server` | `sys_server` listens; clients connect & send one command/message | `sys_server` string 0x412030, listener 0x407500; `hiby_player` send helper `0x6fd460` formats + sends to path 0x9b74a0, using connect/send helpers `0x6fcde0`/`0x6fcb80`/`0x6fcc80`. |
| `/var/run/sys_client` | `hiby_player` binds/listens; `sys_server` and ALSA plugin connect to push async events/results | `hiby_player` `system_msg_init` at `0x6fd4e0` opens server socket via `0x6fcec0` on path 0x9b74b4, spawns thread (pthread_create target `0x702d00`, stack 0x20000) and event machinery; `sys_server` push helper `0x407700` writes to 0x4120e4; plugin embeds `client_send_msg_2client` (0x1cccc) and `/var/run/sys_client` at 0xcf210. |
| `/var/run/bt_media_server` | `bt-media` AVRCP media endpoint | `hiby_player` sends `TrackChanged ...` / `PropertyChanged ...` strings built by `0x6fd9e0`/`0x6fda00` to path 0x9b764c; `bt-media` has `/var/run/bt_media_server` and `media_register_player`/`mediaplayer_track_changed`/`mediaplayer_property_changed`. |
| `/var/run/bt_adapter_server` | `bt-adapter` contains this path plus `server_open/server_close` from `libbt-tools`; exact use not fully traced | `strings bt-adapter`. |
| Abstract AF_UNIX `"\0/org/bluez/audio"` | `bluetoothd` audio plugin (`audio/unix.c` `unix_init` 0x39f1c); ALSA plugin client (`bt_audio_service_open` 0x1c730) | prebuilt `sockaddr_un` templates at `bluetoothd` 0xa82f4 and ALSA plugin 0xcf160: bytes `01 00 00 "/org/bluez/audio"` (family 1, abstract name starting NUL). |
| Abstract AF_UNIX `"\0/org/bluez/hl_le"` | HiByLink data bridge: `bluetoothd` `hl_write_cb` (0x51244) connects as client to sockaddr at 0xaba30 (`01 00 00 "/org/bluez/hl_le"`); `hiby_player` has `hl_bt_le_server_init` / `/org/bluez/hl_le` / `/org/bluez/hl_br_edr` | observed on both sides (see §7). |

### 3.2 sys_server BT command protocol (observed, high except noted)

`sys_server` (stripped, 86,820 B) dispatches on message prefix; BT handler family addresses ~`0x404400–0x405a00` (overall BT service entry `0x405420` per docs/re/p41-network.md). Evidence strings and call sites:

| Command (from `hiby_player`) | `sys_server` behavior (observed shell commands / files) | Key addresses |
|---|---|---|
| `BT:ON` | waits for `/tmp/bt_init_ok` (up to 10× 1 s poll across `0x4055cc`/`0x4055e8`), `mkdir /data/lib/bluetooth`, runs `/usr/bin/bt_deamon`, `/usr/bin/bt_enable`, `/usr/bin/bt-adapter -i > /data/bt_adapter_info.txt`; returns `BT:ON:OK` / `BT:ON:FAIL`/`BT:ON:WAITINIT` | strings 0x411988/0x411998/0x4119ac/0x4119d8/0x411a10/0x411a54/0x411a80; handler 0x405580. |
| `BT:OFF` | runs `/usr/bin/bt_disable`; `BT:OFF:OK/FAIL` | 0x4117d8/0x41180c/0x411800. |
| `BT:DISCOVER` / `BT:NONDISCOVER` | `bt-adapter --set "Discoverable" "On"` / `"Off"`; OK/FAIL | 0x411774, 0x411708, 0x411760, 0x4117c8. |
| `BT:SETNAME` | `/usr/bin/bt-adapter --set "Name" "%s"` | 0x41190c, 0x411918. |
| `BT:SCAN` | temporarily `bt-adapter --set DiscoverType BR_EDR`, then `bt-adapter -d -p /data/bt_scan.txt`; restores `bt-adapter --set DiscoverType BR_EDR_LE`; returns `BT:SCAN:OK/FAIL` | 0x41149c, 0x4114cc, 0x411530; handler 0x4047e0. |
| `BT:CANCEL_SCAN` | `bt-adapter -s`; OK/FAIL | 0x411818, 0x411830. |
| `BT:LIST` | `bt-device -l -p /data/bt_list.txt`; OK/FAIL | 0x411604, 0x4116fc. |
| `BT:PAIR:<mac>` | `bt-device -c %s`; on success re-lists to `/data/bt_list.txt`; OK/FAIL | 0x411668, 0x411674. |
| `BT:UNPAIR:<mac>` | `bt-device -d %s`, `bt-device -r %s`, then list to `/data/bt_list.txt`; OK/FAIL | 0x4115a8, 0x4115b8, 0x4115d4. |
| `BT:CONNECT:<mac>` | `bt-connect -c %s` (and on failure path `bt-connect -d %s`); OK/FAIL | 0x411398, 0x411364; handler 0x4048c0. |
| `BT:DISCONNECT:<mac>` | `bt-connect -d %s`; OK/FAIL | 0x411364, 0x411878. |
| `BT:STATUS:<mac>` | `bt-device -i %s > /data/bt_status.txt`; OK/FAIL | 0x41143c, 0x41144c. |
| `BT:CONTROL:<dev> <op>` | `bt-control -d %s -o %s`; OK/FAIL | 0x4113c0, 0x4113d4. |
| `BT:CODEC:<arg> ...` | parses `"BT:CODEC:%s %s"` then executes `/usr/bin/bt-codec %s` (**hyphen path; not present in rootfs**) | 0x411340, 0x411380; handler 0x404400. |

`hiby_player` asynchronously listens on `/var/run/sys_client` for these responses and plugin codec events. The event dispatcher is `0x4798e0`; it matches incoming message prefixes against a 45-entry name table near 0x9394ac/0x9398?? (e.g. `BLUETOOTH_ON_MSG`, `BLUETOOTH_OFF_MSG`, `BLUETOOTH_SCAN_MSG`, `BLUETOOTH_CONNECT_MSG`, `BLUETOOTH_PAIR_MSG`, `BLUETOOTH_UNPAIR_MSG`, `BLUETOOTH_DISCONNECT_MSG`, `BLUETOOTH_CHANGE_MSG`, `BLUETOOTH_PAIR_LIST_MSG`, `BLUETOOTH_CODEC_MSG`, `BLUETOOTH_INIT_FAIL_MSG`; strings at 0x938f4c–0x939068) and jumps through a switch table.

### 3.3 hiby_player command wrappers (observed, high)

`hiby_player` formats strings with `sprintf` and sends them over `/var/run/sys_server` via `0x6fd460`. Observed format strings and wrapper functions:

| Function | Format string | Notes |
|---|---|---|
| `0x6fdc60` | `BT:CONNECT:%s` (0x9b7730) | called by `system_if_bluetooth_connect` (0x46a4e0). |
| `0x6fdca0` | `BT:DISCONNECT:%s` (0x9b7740) | `system_if_bluetooth_disconnect` (0x46a540). |
| `0x6fd860` | `BT:ON` (0x9392a4) | `system_if_bluetooth_turn_on` (0x46a5a0). |
| `0x6fd8a0` | `BT:OFF` (0x9392ac) | `system_if_bluetooth_turn_off` (0x46a5e0). |
| `0x6fdce0` | `BT:SCAN` (0x9392b4) | |
| `0x6fdd20` | `BT:CANCEL_SCAN` (0x9b7754) | called by wrapper at 0x46c9c4. |
| `0x6fd920` | `BT:PAIR:%s` | |
| `0x6fd960` | `BT:UNPAIR:%s` | |
| `0x6fd9a0` | `BT:CONTROL:%s %s` | |
| `0x6fd8e0` | `BT:LIST` | |
| other `0x6fd...` wrappers | `BT:STATUS:%s`, `BT:SETNAME:%s`, `BT:DISCOVER`, `BT:NONDISCOVER` | string set at 0x9b75dc–0x9b7764. |

`hiby_player` also has a helper `0x6fd4a0` that sends a message to `/var/run/sys_client` (used inside `ot_a2dp` error path near 0x70f800, and by `system_if_bluetooth_*` companion paths); `0x6fd460` is the `/var/run/sys_server` sender.

Codec selection is **not** only via sys_server: `0x46ab00(index)` indexes a 10-entry string table at `0x937280`:
`[0] LDAC_HQ, [1] LDAC_SQ, [2] LDAC_ABR, [3] UAT_1200, [4] UAT_900, [5] UAT_600, [6] UAT_TWS, [7] SBC, [8] APTX, [9] AAC`, then calls `0x6fdd60`, which does `sprintf(cmd, "/usr/bin/bt_codec %s", name)` (fmt 0x9b7774) and `system(cmd)`, then calls `0x70a360()` and logs `ot_device_enforce_reopen_a2dp fail` on failure. Callers of `0x46ab00`: `0x4233b4` (settings/option apply path) and `0x47a4a4` (message handler path). Thus the live path directly invokes `/usr/bin/bt_codec`, bypassing `sys_server`'s misspelled `/usr/bin/bt-codec`.

`sys_server`'s `BT:CODEC` handler remains a likely bug/dead path (observed: string `/usr/bin/bt-codec %s` at 0x411380, no such file in rootfs; open question whether UI ever sends it).

### 3.4 Bluetooth adapter / pairing / scan tools

- `bt-adapter`: bluez-tools adapter CLI; supports `--set <property> <value>` (`Discoverable`, `DiscoverableTimeout`, `Pairable`, `PairableTimeout`, `DiscoverType`), `-d` discover (writes `-p` file), `-s` stop discovery, `-i` info. `DiscoverType` appears only in `bt-adapter` (twice) and nowhere in `bluetoothd`/`libbt-tools` strings → custom/legacy adapter-side property; exact effect not traced (open).
- `bt-device`: `-l` list (with `-p <file>`), `-c` connect/pair (`adapter_create_paired_device_begin/end`), `-d` disconnect, `-r` remove, `-i` info, `--services` dump; pair flow uses `adapter_create_paired_device_begin`/`end` and `device_set_property` (Trusted/Paired/Connected). No PIN/passkey hardcoding in `bt-agent`; `bt-agent` registers a BlueZ agent with capability `DisplayYesNo`/`DisplayOnly`/`KeyboardDisplay` (CLI option), started with no arguments by `bt_init` (default capability DisplayYesNo). `bt-connect` maps to `audiosink_connect`/`audiosource_connect`/`headset_connect`/`input_connect`/`gateway_connect`.
- `bt-monitor`: subscribes to `org.bluez.Manager` signals (`DeviceFound`, `DeviceCreated`, `DeviceRemoved`, `DeviceDisappeared`, `PropertyChanged`, `AdapterAdded/Removed`, `DefaultAdapterChanged`) and per-device AudioSink/AudioSource/Input/Network state; no file writes observed.
- `bt-media`: registers a BlueZ media player (`media_register_player`, `mediaplayer_track_changed`, `mediaplayer_property_changed`; strings `TrackChanged Title=/Artist=/Album=/Genre=/Duration=/Start/End`, `PropertyChanged Status=`, `Position=`) and listens locally on `/var/run/bt_media_server` for messages from `hiby_player`; this is the AVRCP metadata/status bridge.

## 4. bluetoothd (BlueZ 4.101 fork) — codecs, config, HCI/RF-kill, HiByLink

### 4.1 Version / storage / config loading (observed, high)

- Version strings `BlueZ`, `4.101`; source filenames in DWARF include stock BlueZ `audio/{a2dp,avdtp,avctp,avrcp,...}.c`, `src/*.c`, `plugins/*.c`, plus HiBy custom code in `audio/a2dp.c` and GATT service code.
- Compiled storage directory `/data/lib/bluetooth` (string at 0xabea4; used by many storage functions e.g. 0x535d0, 0x597c0, 0x7a0dc, 0x80dc4). Not `/var/lib/bluetooth` (though `recovery_all.sh` deletes `/var/lib/bluetooth`).
- `audio_init` at `0xfd48`: reads `/sys/devices/platform/sa_information/sa_verification`, writes/reads `/etc/bluetooth` via `g_key_file_load_from_file` on `audio.conf`; `audio/unix.c:unix_init` at `0x39f1c` binds abstract socket `"\0/org/bluez/audio"` (sockaddr template 0xa82f4; path bytes at 0xa82f6 `"/org/bluez/audio"`), registers GIO watch `server_cb` 0x3588c.
- Reads `/etc/bluetooth/main.conf` (refs 0xaf40/0xaf5c), `input.conf`, `serial.conf`, `network.conf`, `proximity.conf`; plugin directory `/usr/lib/bluetooth/plugins`; rfkill `/sys/class/rfkill/rfkill%u/name` and `/dev/rfkill`; storage `/data/lib/bluetooth`. `main.conf` has `DisablePlugins = network,thermometer,alert,time,proximity,storage,service,hciops,adaptername,formfactor,deviceinfo` (observed config; runtime HCI backend remains open: both `hciops` and `mgmtops` symbols are compiled in).
- `main.conf` observed values: `Name = HibyPlayer-888888` (overridden at runtime by `bt_name`), `Class = 0x2C043C`, `DiscoverableTimeout = 0`, `PairableTimeout = 0`, `PageTimeout = 8192`, `AutoConnectTimeout = 60`, `InitiallyPowered = true`, `RememberPowered = false`, `EnableGatt = true`.

### 4.2 `audio.conf` parsing by bluetoothd (observed, high/medium)

`a2dp_register` at `0x2985c` (strings/source `audio/a2dp.c`, function name string 0xa5154):

- Reads `[General] Enable` and `Disable` strings (`Enable=Socket,Source,Sink,Media,Control,Headset,Gateway`, `Disable=Gateway` in stock), with `strstr` checks for `Source`, `Sink`, `Socket` (0x29940–0x29980); missing `Enable`/`Disable` logs `audio.conf: %s` and sets zero defaults (observed paths).
- Reads `[A2DP]` keys with `g_key_file_get_string`/`atoi`, logging errors through `btd_debug("... audio.conf: %s")`:
  `SBCSources` (0x29ab4), `MPEG12Sources` (0x29b64), `APTXSources` (0x29c20), `LDACSources` (0x29ccc), `UATSources` (0x29d78), `UAT_TWS_Sources` (0x29e24), `AACSources` (0x29ed0), `APTXSinks` (0x2a0e4), `LDACSinks` (0x2a198), `UATSinks` (0x2a24c), `UAT_TWS_Sinks` (0x2a300), `AACSinks` (0x2a3b4). It also reads boolean `DelayReporting` (0x2a5ec, sets session flags 0x103 vs 0x102 at `+0x18`).
- Absent/error key handling observed: `SBCSources` defaults to 1 (0x29b20–0x29b30), while the other source/sink variables are initialized to 0 on missing/error; APTX block is conditional on `access("/usr/lib/libbt-aptx-bridge.so", F_OK)==0` (0x29a84–0x29aa0). `MPEG12Sources` default 0. (medium confidence on exact default matrix; branch pattern observed).
- Endpoint registration loops call `a2dp_add_sep_ex` (0x28f6c) for vendor codecs:
  - LDAC vendor id `0x012d` (Sony) loop at 0x2a654/0x2a868;
  - aptX vendor id `0x004f` (CSR) loop at 0x2a6b4/0x2a8b8;
  - UAT vendor id `0x06cc`, codec/SEP variant 1 or 2 (UAT_TWS) loops at 0x2a708/0x2a754/0x2a904/0x2a954;
  - standard `a2dp_add_sep` (0x297fc) loops for SBC (codec 0), MPEG12 (codec 1), AAC (codec 2) at 0x2a7e0/0x2a824/0x2a9a0/0x2a9e4/0x2aa28.
- Global support flags: `a2dp_aptx_support` 0xce7a0, `a2dp_uat_support` 0xce7a4, `a2dp_uat_tws_support` 0xce7a8, `a2dp_ldac_support` 0xce7ac (read as bit0 by each `*_getcap_ind`); written near end of `a2dp_register` at 0x2a494–0x2a4cc (combination of config counts and bridge-existence flag; exact formula not fully decomposed).

### 4.3 Codec capabilities / configuration (observed, high for constants)

A2DP SEP handlers in `audio/a2dp.c` (function names from DWARF/strings):

| Codec | `getcap_ind` | `setconf_ind` | Observed capability constants | Observed validation |
|---|---|---|---|---|
| LDAC | `0x284cc` | `0x2718c` | vendor id `0x12d`, codec id `0xaa`; capability bytes constructed near 0x285b0–0x285e0 (includes `0x3c`, `0x07`, …) | `ldac_setconf_ind` calls `a2dp_setup_get`, stores remote config, then `print_codec`/`print_ldac` on type 7/8; schedules `auto_config` via `g_idle_add`; allocates error/stream setup; no range rejection visible in excerpt. |
| aptX | `0x28658` | `0x26a7c` | vendor id `0x4f`, codec id `0x0001`; cap bytes around 0x28730–0x28770 (`0x0f`, `0x03`, `1`, …) | same `a2dp_setup_get` + `auto_config` flow. |
| AAC | `0x287ec` | `0x27330` | codec id `2`, `getcap` bytes around 0x288c4–0x28900 (`-0x40`, `-0x1e`, `-1`, `0x4fc`, …) | same setup/auto_config; `print_aac` supported. |
| UAT | `0x28340` | `0x26fe8` | vendor id `0x6cc`, codec id `1`, cap bytes around 0x28420–0x28450 (`0x3f`, `7`, …) | same setup/auto_config; `print_uat`. |
| UAT TWS | `0x281b4` | (separate `uat_tws_*`) | vendor id `0x6cc`, codec id `2`, cap bytes around 0x2829c–0x282c8 (`0x0f`, `7`, …) | `print_uat_tws.part.1`. |
| SBC | `0x2803c` | `0x2689c` | standard SBC caps; `sbc_getcap_ind`/`sbc_setconf_ind` | `print_sbc`. |
| MPEG12 | `0x28978` | `0x26bf4` | standard MPEG-1/2 caps | `print_mpeg12`. |

`a2dp_config` 0x2c5ac, `a2dp_reconfig` 0x2be5c, `a2dp_select_capabilities` 0x2af08, `auto_config` 0x26514, `print_codec` 0x3981c, `print_ldac` 0x34f24, `print_aptx` 0x350a0, `print_aac` 0x356c4, `print_uat` 0x34c00; all referenced from debug logs at `audio/a2dp.c` strings around 0xa4250+.

Note: `bluetoothd` has **no `DefaultCodec` string**; default-codec selection is an ALSA-plugin-side feature, not a bluetoothd one (observed). `bluetoothd`'s `a2dp_register` only enables SEPs by source/sink counts from `audio.conf`.

### 4.4 HiByLink GATT service driver (observed, high for registration/transport, incomplete protocol)

- Plugin `hibylink` is registered as an adapter driver (`hibylink_server_driver` 0xca0ac; `_hibylink_init` 0x50a80; `hibylink_init` 0x511f0 calls `_hibylink_init` then `_pedometer_init` at 0x50d08).
- `_hibylink_init` creates primary service UUID **0xC501** (`bt_uuid16_create(..., 0xc501)` at 0x50a94), adds characteristic declaration/value UUID **0x1001** with read/write callbacks `hl_read_cb` (0x50a40, returns 0) and `hl_write_cb` (0x51244), CCC UUID 0x2902 with `hibylink_write_ccc_callback` (0x52148); SDP record name `"Hibylink"` (0x50cdc), strings `[hibylink] start_handle=0x%04x`, `hl_char_handle`, `Hibylink GATT Server Driver`.
- `hl_write_cb` connects a Unix socket to prebuilt `sockaddr_un` at 0xaba30 = abstract `"\0/org/bluez/hl_le"`; on success sets GIO watch with `hl_forward_data` 0x51b5c, which reads up to 0x14 bytes from the socket and emits a GATT notification (`enc_notification`/`g_attrib_send`) with handle from `hl_char_handle`; `hibylink_connect_callback`/disconnect track connection.
- `_pedometer_init` at 0x50d08 registers another GATT service UUID **0xFEE7** with deviceinfo/measurement/target characteristics (`0xab7c8+` log strings, callbacks 0x51680/0x519cc/0x51ad0/0x51a48; local socket state `pedometer_local_sk`).
- On the hiby_player side, `../litegui/hibylink/bluetooth_hiby.c` is compiled in (`bluetooth_hiby_init` ref 0x44933c; module refs at 0x446a..–0x449..); strings include `/org/bluez/hl_br_edr`, `/org/bluez/hl_le`, `/org/bluez/uat`, `hl_bt_le_server_init`, `hl_bt_br_edr_server_init`, `hl_forward_data`-style pieces not in hiby_player (transport callbacks are in bluetoothd). High-level: hiby_player implements the HiByLink application protocol/server side (device info, media list/control, scan control, settings, wifi heartbeat) and exchanges data with bluetoothd's GATT driver over the abstract sockets. Full HiByLink message protocol is out of scope of this task (open).
- `bluetoothd` also exposes `org.bluez.hl_le`/`hl_br_edr` object paths? The binary strings include `/org/bluez/hl_le` only as the socket path; `hiby_player` carries all three path strings (including `/org/bluez/hl_br_edr`, `/org/bluez/uat`), suggesting hiby_player owns server sockets/identities for LE, BR/EDR and UAT (inferred; exact bind code not traced).

## 5. ALSA Bluetooth plugin (`libasound_module_pcm_bluetooth.so`) and audio routing

### 5.1 Config parse and codec selection (observed, high)

- Entry `_snd_pcm_bluetooth_open` at `0x1bec4`; config parse function at `0x1a9e0` (called from 0x1bf74 with `a0=pcm`, `a1` direction/flag, `a2` device args). It first checks `/usr/lib/libbt-aptx-bridge.so` accessibility at 0x1aa48–0x1aa58; if missing, jumps to default-init path 0x1af28; normal path loads `/etc/bluetooth/audio.conf` (0x1aaa0) with `g_key_file_new/set_list_separator/load_from_file` and [A2DP] group `"A2DP"` (0xcecd0).
- Reads and stores integers into the pcm struct:
  `APTXSources` +0x22a4, `APTXSinks` +0x22a0, `LDACSources` +0x22ac, `LDACSinks` +0x22a8, `UATSources` +0x22b4, `UATSinks` +0x22b0, `UAT_TWS_Sources` +0x22bc, `UAT_TWS_Sinks` +0x22b8, `AACSources` +0x22c4, `AACSinks` +0x22c0.
- `DefaultCodec` (string 0xced58) read at 0x1aeb8; if missing/error it copies literal `"LDAC_ABR"` (0xcec0c) into `pcm+0x22c8`; else copies the config string with length limit 0x12 bytes (`strncpy`-like at 0x1aef0). **Stock `/etc/bluetooth/audio.conf` (and `usr/resource/audio_back.conf`) have no `DefaultCodec` line** → default effective string is `LDAC_ABR` until `bt_codec` edits it (observed; medium-high for runtime effect).
- Codec matching compares `DefaultCodec` to `LDAC_ABR/HQ/SQ/MQ`, `UAT_1200/900/600`, `UAT_TWS`, `APTX`, `AAC`, `SBC` (strings at 0xcec0c–0xcec64); result stored at `pcm+0x2280` as internal codec ID:
  - `0` = SBC (default event name SBC at 0xcec44),
  - `2` = AAC (0xcec64),
  - `0xa1` = APTX (0xcec48),
  - `0xa2` = LDAC (0xcec50),
  - `0xa3` = UAT (0xcec58),
  - `0xa4` = UAT_TWS (0xcec5c).
  (Mapping from branches at 0x1bad4–0x1be0c and event name selection 0x1bd68–0x1bde4; medium confidence exact `0xa1..0xa4` meanings, high that they are plugin-internal codec IDs.)
- Encoder/decoder implementations:
  - SBC: built-in symbols `sbc_init/parse/reinit/encode/decode/...`.
  - AAC: full FDK-AAC encoder and decoder compiled into plugin (`aac_init/finish/reinit/start_encode/start_decode`, `aacDecoder_*`, `FDKaacEnc_*`; strings `AAC encoding error...`, `AAC Decoder Lib`, `AAC Encoder`).
  - LDAC: dlopen `/usr/lib/libldacBT.so` (0xcf92c refs 0x1ea34/0x1ea74/0x1f044) and resolves `ldacBT_get_handle/free_handle/close_handle/get_version/get_bitrate/get_sampling_freq/init_handle_encode/encode/init_handle_decode/decode/set_eqmid/alter_eqmid_priority/get_eqmid/get_error_code`; dlopen `/usr/lib/libldacBT_abr.so` (0xcfb60 refs 0x1f120/0x1f160) and resolves `ldac_ABR_get_handle/free_handle/Init/set_thresholds/Proc`. `A2DP_VendorLoadEncoderLdac` 0x1e9e0, `A2DP_VendorUnloadEncoderLdac` 0x1ec8c, `A2DP_VendorLoadLdacAbr` 0x1f0cc, `A2DP_VendorUnloadLdacAbr` 0x1f050; `ldac_get_libpath` returns 0xcf92c; `ldac_get_codesize` returns 0x200 (512).
  - aptX: dlopen `/usr/lib/libbt-aptx-bridge.so` (0xcec7c, ref 0x1aa54; access checked in config path); bridge exports `aptx*`/`aptxbtenc_*` and depends on `libavm.so` (not in extracted rootfs). Plugin has `aptxbtdec_decodestereo` import/export? (symbol in dynsym).
- `ldac_quality_mode_index_to_name` at 0x1edc8 maps mode indices 0/1/2/other to strings near 0xcf? (names not fully decoded; likely HIGH/MID/LOW style; low priority open question).

### 5.2 BlueZ audio IPC and codec notification (observed, high)

- Plugin's `bt_audio_service_open` (0x1c730) copies prebuilt `sockaddr_un` at 0xcf160 = abstract `"\0/org/bluez/audio"` and connects to `bluetoothd`'s Unix socket; `bt_audio_service_get_data_fd` (0x1c8b8) receives the stream fd via SCM_RIGHTS; IPC op names at 0xcef64–0xcfe??: `BT_REQUEST`, `BT_RESPONSE`, `BT_INDICATION`, `BT_ERROR`, `BT_GET_CAPABILITIES`, `BT_OPEN`, `BT_SET_CONFIGURATION`, `BT_NEW_STREAM`, `BT_START_STREAM`, `BT_STOP_STREAM`, `BT_CLOSE`, `BT_CONTROL`, `BT_DELAY_REPORT`, `BT_RECONFIGURATION`; human strings `%s: connect() failed`, `Unable to receive fd`, `BT_START_STREAM %p`, `BT_STOP_STREAM %p`.
- Plugin has its own embedded client helpers (`client_open/send/close` 0x1caa0.., copied from `libbt-tools` style) and `client_send_msg_2client` 0x1cccc → connects to `/var/run/sys_client` with message. After codec negotiation at 0x1b900–0x1be00 it formats into buffer and calls the sender:
  - fmt string `"BT:CODEC %s %s %s"` (0xcee58 / 0xcee14 ref);
  - argument 2 is `"Playback"` or `"Capture"` (0xcec68/0xcec74; selected by `s4` direction flag at 0x1bde8);
  - argument 3 is selected codec name (`SBC`/`APTX`/`LDAC`/`AAC`/`UAT`/`UAT_TWS`, selected at 0x1bd68–0x1bde4);
  - argument 1 is a plugin context string (`s5`, set from the device arguments/duplicated string in the parse function; not fully identified).
- `hiby_player` receives this on `/var/run/sys_client`; handler around 0x47a044 parses with format `"BT:CODEC %s%s%s"` (string 0x939034) and checks the third token against SBC/APTX/LDAC/UAT/AAC (`0x939044`, `0x93904c`, `0x92b6a0`) and stores topbar codec state via `0x46aa40` (`0`=SBC, `1`=APTX, `2`=LDAC, `3`=UAT, `4`=AAC; observed branches 0x47a0f4/0x47abe8/0x47addc/0x47adec/0x47adfc). UI strings `LDAC`, `APTX`, `AAC`, `UAT`, `bt_uat.png`, `bt_ldac.png`, `ldac.png`, `aptx.png` in resources match.

### 5.3 hiby_player A2DP audio routing (`ot_a2dp`) (observed, high/medium)

- `hiby_player` creates an ALSA PCM definition dynamically in `/etc/asound.conf` at function `0x46a620` (called from message paths 0x47978c and 0x47984c):
  - opens `/etc/asound.conf` (string 0x935f48), scans existing lines for the interface string (`a0`) with `strcmp`, logs `mac = %s`;
  - sanitizes `a0` (MAC) replacing character `':'` (0x3a) with `'_'` (0x5f) into stack buffer at 0x46a6e4–0x46a6f8;
  - writes block (exact bytes at 0x535f68):
    ```
    pcm.%s{
    type bluetooth
    bdaddr %s
    profile a2dp
    }
    ```
    with `%s` = sanitized MAC as PCM name and original MAC as `bdaddr`; then runs `system("touch /usr/share/alsa/alsa.conf")` if needed (string at 0x935f9c).
  - sets global ALSA name via `0x70f820` (copies string to BSS 0x11cff64 and logs `alsa_name = %s`, string 0x9b9da0).
  - Thus ALSA PCM name for A2DP is MAC-derived (e.g. `00_53_44_AA_BB_CC`), type `bluetooth` → loads `libasound_module_pcm_bluetooth.so`; initial `/etc/asound.conf` is just a comment because hiby_player writes it at runtime (observed; high).
- `ot_a2dp` output device backend: function at `0x70f3e0` (`ot_stream_open_a2dp`, caller assigned in vtable at 0x70f8c0 etc):
  - performs format/rate validation (0xac44 comparison at 0x70f45c and format check against 0x20 at 0x70f46c), then logs, copies stored `alsa_name` into local buffer, calls `snd_pcm_open` (via thunk `0xa6ef60`) on that name; sets format/access/channels/rate/period/buffer via `snd_pcm_hw_params_*`; allocates buffer `malloc(0xe8 * period_frames)`; stores PCM handle in `device+0xdc`, buffer in `+0xec`.
  - write path at 0x70f3e0+/0x70efc0: converts 32-bit frames to 16-bit samples (`lhu 2(a1)` → `sh` out stride 2, input stride 4; likely S32→S16LE for A2DP), calls `snd_pcm_writei` (thunk `0xa6f760`), handles `-EPIPE` (-0x20)/`-ESTRPIPE` (-0x51) recovery, logs `ot_a2dp error`/`open pcm device error` etc.
  - string/asset marker `./usr/resource/bt_more_than_192k_fail` (0x9b9b80) and log `ot_a2dp.c sample_rate >192000 not support` (0x9b9ba8); `ot_devices_0.json` / `ot_devices_1.json` define the `a2dp` device with `"SampleRate": "44100,48000,88200,96000,176400,192000"` and `"A2DP_FIXED_GAIN": 1`. So supported A2DP rates are 44.1–192 kHz; >192k is explicitly unsupported (observed).
  - `ot_devices_*.json` ports list `a2dp` priority 6 (after `usb` 7), enabled 1; `A2DP_FIXED_GAIN` is read in the audio device/mixer init code around 0x711d54 (`snd_mixer` control names table; exact gain application not fully traced).
  - `bt_sink`: separate thread/function at 0x706120 uses ALSA PCM open (`snd_pcm_open`-style calls at 0x70624c), 44.1 kHz/2ch, read loop `snd_pcm_readi` and logs `bt_sink_init begin/end`, `bt_sink_source_name = %s`, `BT_SINK_SWITCH_SOURCE`, `BT_SINK_EXIT`; there is also `"The developer is working for this function."` at 0x9b8d3c and UAT SPP sink thread near 0x713900 (`[UAT_SPP] bt_uat_spp_sink_init`). These appear to be auxiliary sink/receive paths (not the normal local playback→A2DP path); exact user-visible role open (inferred/medium).
  - `bt_vol` / AVRCP volume: strings `bt_vol` in UI/settings and `A2DP_FIXED_GAIN` in JSON; no explicit AVRCP absolute-volume D-Bus path was traced in this pass (open question). `bt-media`/`bt-control` cover track/status/transport control.

## 6. Config paths and files (observed unless noted)

| Path | Read by / written by | Evidence / notes |
|---|---|---|
| `/etc/bluetooth/main.conf` | bluetoothd | refs 0xaf40/0xaf5c; stock values §4.1. |
| `/etc/bluetooth/audio.conf` | bluetoothd `a2dp_register`; ALSA plugin `0x1a9e0`; `bt_codec` / `bt_ldac` scripts | read `/etc/bluetooth/audio.conf` 0xcec9c in plugin; bluetoothd logs `audio.conf: %s`; scripts sed it. |
| `/usr/resource/audio_back.conf` | `hiby_player` restore via `system("cp usr/resource/audio_back.conf etc/bluetooth/audio.conf")` at 0x49f7e0 (string 0x94eea4; log `audio.conf is lost!!!!` 0x94eee0) | called in BT close/restore path around 0x49f7dc; note relative paths (`usr/...`, `etc/...`) rely on cwd `/` or pixmap-like root; observed exact command. |
| `/etc/asound.conf` | read/rewritten by hiby_player `0x46a620`; read by ALSA | initial rootfs file is comment-only; runtime content `pcm.<mac>{\ntype bluetooth\nbdaddr <mac>\nprofile a2dp\n}\n`; `type bluetooth` 0x935f70. |
| `/data/lib/bluetooth` | bluetoothd storage (link keys, configs, adapters) | string 0xabea4; many refs (0x535d0, 0x597c0, 0x7a0dc, 0x80dc4…); `sys_server` BT:ON creates it (ref 0x411a54 in handler around 0x40586c). |
| `/data/bt_list.txt` | written by `bt-device -l -p` via sys_server; read by hiby_player UI (string 0x935fbc, 0x94ef20?) | sys_server 0x411604; hiby_player refs 0x46a91c?/0x478b4c/0x49faa4; `bt-device` list. |
| `/data/bt_scan.txt` | written by `bt-adapter -d -p` via sys_server; read by hiby_player listview (`0x94ef20` string `/data/bt_scan.txt`) | sys_server 0x4114cc; hiby_player ref 0x49fac4 etc. |
| `/data/bt_status.txt` | written by sys_server `BT:STATUS` via `bt-device -i %s > /data/bt_status.txt` | 0x41144c. |
| `/data/bt_adapter_info.txt` | written by sys_server `BT:ON` via `bt-adapter -i > /data/bt_adapter_info.txt` | 0x4119d8. |
| `/tmp/bt_init_ok` | created at end of `bt_init`/`bt_resume`; waited on by sys_server `BT:ON` | script; sys_server 0x411978/0x4055d8. |
| `/usr/resource/bt_name` | read by `bt_init` script and by hiby_player (`0x46c350`, `0x46cbb8`), default `"HiBy R3PRO"` | adapter name override; file exists in rootfs. |
| `/usr/resource/bt_more_than_192k_fail` | marker file referenced by `ot_a2dp` when sample_rate >192000 | string 0x9b9b80/0x5b9b80. |
| `/var/run/sys_server`, `/var/run/sys_client`, `/var/run/bt_media_server`, `/var/run/bt_adapter_server` | IPC endpoints §3.1 | addresses above. |
| `/var/run/messagebus.pid`, `/var/lib/dbus/machine-id`, `/tmp/dbus` | bt_init/bt_done/bt_suspend/dbus-daemon | scripts; `rm -rf` on teardown. |
| `/dev/sa-config`; `sa_config bt_addr` | bt scripts get BT MAC; `/dev/sa-config` string 0x936120 in hiby_player | also `p41-network.md` notes `bt_addr` default `00:02:5B:00:A5:A5`; rootfs `data/btmac.txt` is `00:53:44:AA:BB:CC` placeholder. |
| `bluetooth.ini` (key `bt_err`) | hiby_player config helper `0x421260` / path resolver `0x420e40`; refs 0x479fbc, 0x49da0c, 0x49eef8, 0x49fdb8, 0x49ffdc; key 0x939060 | file not present in stock rootfs. Exact resolved directory not proven (helper has `z:`/`v0` virtual prefixes and resource tables); likely runtime error-state persistence for BT init fail (`bt_err` → `BLUETOOTH_INIT_FAIL_MSG`). Open question. |
| `bluetooth_hiby` HiByLink files/markers | `hl_get_text_from_ini` etc; `z:\hl_json\create.json` strings | HiByLink app config; not part of basic A2DP flow. |

## 7. hiby_player Bluetooth app behavior and settings (observed/inferred)

- BT init hook: `bluetooth_hiby_init` (string 0x92df20, called at 0x44933c) initializes HiByLink submodules (`hl_device_info`, `hl_media_list`, `hl_media_info`, `hl_media_ctrl`, `hl_event`, `hl_scan_ctrl` init failure strings at 0x92dbe8–0x92dca0); p29-mainloop reports late UI/service init calling `0x449320`. The code lives in `../litegui/hibylink/bluetooth_hiby.c`.
- UI strings and callbacks (observed):
  - dialog/list resources: `bt_scan.dlg`, `bt_connect_type.dlg`, `bt_exit.dlg`, `bt_vol_adjust.dlg`, `unpair.dlg`, `hibylink_bt_ask.dlg`, `hibylink_method.dlg`, `hiby_bt_input.view`, `vg_listview_bt_type.listview`; controls `bt_vol` (volume), `bt_pair`, `bt_unpair`, `bt_scan`, `bt_name`, `aptx`/`ldac` icons; callbacks `pair_callback` 0x94ef98, `connect_callback`, `disconnect_callback`, `scan_callback`, `unpair_callback`, `change_callback`, `off_callback`, `on_callback` (0x94ef98–0x94f034) and `freshen_pair_list` 0x939488.
  - codec labels in UI: `LDAC`/`LDAC_HQ`/`LDAC_SQ`/`LDAC_ABR`, `APTX`, `AAC`, `UAT`/`UAT_1200/900/600/TWS`, `SBC`; `bt_connect_type_iv_*_select` resources at 0x958d7c–0x958eb0.
  - `system_if_bluetooth_test_switch` string 0x936534 (debug/test hook).
  - `bt_close_hibylink` key/message 0x94eef8 used in restore/close logic (0x49f8d8 etc. via `ini_read` helper).
- Settings/error retrieval: helper `0x421260(filename, key, out, len)` opens resolved path, scans file, returns value (`ini_read`); used for `bluetooth.ini` / `bt_err` and for `bt_close_hibylink` (file `exception.ini`, string 0x92a42c) etc. `bt_err` non-empty triggers error popup (`0x46a540` called with code from `bt_err` parsing; refs 0x479fd0, 0x49da6c, 0x49dc84, 0x49f82c, 0x4f561c, 0x4f69a4).
- `system_if_bluetooth_*` wrappers set pending event IDs via `0x478e60` before sending commands; command wrappers at 0x46a4e0–0x46a9?? (examples: connect 0x46a4e0, disconnect 0x46a540, turn_on 0x46a5a0, turn_off 0x46a5e0, pair 0x46a7??/0x46a880, unpair 0x46a800, scan 0x46a8e0, etc.; strings/log format `%s mac = %s`).
- `hcitool` direct HCI commands in hiby_player (0x46c6e0):
  - if arg `a0 != 0`: `system("hcitool -i hci0 cmd 0x08 0x000A 01")` (LE advertise enable), then `system("hcitool -i hci0 cmd 0x08 0x0008 13 02 01 1a 05 03 01 C5 E7 FE 09 ff CC 06 ")` (sets LE advertising data), then `system("hcitool -i hci0 cmd 0x08 0x000A 00")` (disable) — exact strings at 0x9365bc/0x9365e0/0x93662c; used around HiByLink/LE advertising. (observed, high; purpose inferred HiByLink BLE advertise).
- `bt_name` path also read in `0x46cb80` (reads `/usr/resource/bt_name` via `fopen/fgets`, logs, calls `0x702e00(buffer)` when BT enabled); another reader at `0x46c350`; `bt_init` shell also applies it. (observed).
- `bt_aptx` toggle `system("bt_aptx on"/"bt_aptx off")` at 0x46aa80 (string refs 0x936008/0x936024); no script present (legacy). (observed).
- Audio-device selection names: function 0x707f20 recognizes strings `"bluetooth"` (0x92aa58), `"alsa"`/`"usb"` (at 0x9c.../0x9b...) and updates globals; `ot_a2dp` device type is `"a2dp"` in `ot_devices_*.json`; ALSA PCM name is MAC-derived from `/etc/asound.conf` writer (above). (observed; exact tying of 0x707f20 to A2DP open inferred).

## 8. Open questions / gaps

1. **aptX runtime availability**: `libbt-aptx-bridge.so` requires `libavm.so` (NEEDED), and neither `libavm.so` nor `libbt-aptx.so` exists in the extracted rootfs. `bluetoothd` checks only the bridge file's existence (`access` 0x29a84) and `audio.conf` sets `APTXSources=1`, while the ALSA plugin dlopens the bridge. Determine whether loaded APTX actually fails at runtime on stock 2.2 (e.g. missing library supplied from data partition/kernel?); static evidence suggests APTX encoder cannot load unless `libavm.so` is provided elsewhere.
2. **`DefaultCodec` default/effective path**: stock `audio.conf` has no `DefaultCodec`, plugin defaults to `LDAC_ABR` (observed literal). Confirm whether any earlier boot/settings path writes `DefaultCodec=SBC` or another value before first A2DP connect (`bt_codec` only runs on UI codec selection).
3. **DiscoverType**: `bt-adapter --set DiscoverType BR_EDR/BR_EDR_LE` is emitted by sys_server `BT:SCAN` but the property name appears only in `bt-adapter`, not in `bluetoothd`/`libbt-tools`; trace whether `bt-adapter` handles it locally in its `/var/run/bt_adapter_server` or ignores it.
4. **sys_server `BT:CODEC` typo**: handler calls `/usr/bin/bt-codec %s` (hyphen) whereas only `/usr/bin/bt_codec` exists; determine whether any caller sends `BT:CODEC:` (plugin event uses space and `sys_client` directly; hiby_player uses direct `bt_codec`).
5. **`bluetooth.ini` physical path** and `bt_err` semantics; **`bt_aptx` missing script** (legacy).
6. **HCI backend**: `main.conf` disables `hciops`; both `hciops`/`mgmtops` compiled; determine active backend on kernel 3.10.14 (mgmt vs raw HCI) and whether `rfkill` state write / `hciconfig` sequence conflicts.
7. **HiByLink protocol**: transport/GATT registration mapped (service UUID 0xC501, char 0x1001, abstract socket `/org/bluez/hl_le`; pedometer 0xFEE7); application messages, `/org/bluez/hl_br_edr` + `/org/bluez/uat` socket roles, and whether hiby_player binds those abstract names need mapping (likely in `hl_bt_le_server_init`/`hl_bt_br_edr_server_init`).
8. **`bt_sink` / UAT SPP sink thread** user-visible role and whether enabled in stock playback; `bt_sink` path uses ALSA PCM open at 44.1 kHz (0x706120) and contains "developer is working for this function" string elsewhere; UAT SPP sink string at 0x9ba81c/ref 0x7138c8.
9. **A2DP volume/gain**: `A2DP_FIXED_GAIN=1` in `ot_devices_*.json`, `bt_vol` UI key; whether A2DP volume is digital table only or also AVRCP absolute volume / plugin gain — not fully traced.
10. **LDAC quality index mapping** in plugin `ldac_quality_mode_index_to_name` 0x1edc8 and exact conversion of `DefaultCodec` names to `ldacBT_set_eqmid`/bitrate (plugin has dlopen symbol table; mapping through struct fields +0x2148..+0x2164 seen but not fully decoded).

## 9. Quick address index

| Address | Binary | Meaning |
|---|---|---|
| 0x6fd460 | hiby_player | send formatted message to `/var/run/sys_server` |
| 0x6fd4a0 | hiby_player | send formatted message to `/var/run/sys_client` |
| 0x6fd4e0 | hiby_player | `system_msg_init`: bind/listen `/var/run/sys_client`, start event thread |
| 0x6fcec0 | hiby_player | AF_UNIX bind+listen helper (socket path arg) |
| 0x6fcb80 / 0x6fcc80 / 0x6fcd60 / 0x6fcde0 | hiby_player | socket connect / send / recv helpers |
| 0x4798e0 | hiby_player | message dispatcher for `sys_client` events (45-entry name table) |
| 0x47a044 | hiby_player | parse `BT:CODEC %s%s%s` event; sets codec state |
| 0x46aa40 | hiby_player | store BT codec UI state (0..4) |
| 0x46ab00 | hiby_player | apply codec by index (10-entry table 0x937280) → `system("/usr/bin/bt_codec %s")` |
| 0x6fdd60 | hiby_player | `system("/usr/bin/bt_codec %s")` |
| 0x46aa80 | hiby_player | `system("bt_aptx on/off")` (missing script) |
| 0x46a620 | hiby_player | rewrite/add A2DP block in `/etc/asound.conf`; sanitize MAC; call 0x70f820 |
| 0x70f820 | hiby_player | set/log `alsa_name` global (0x11cff64) |
| 0x70f3e0 | hiby_player | `ot_stream_open_a2dp` (ALSA PCM open on MAC-derived name) |
| 0x706120 | hiby_player | `bt_sink` thread (ALSA PCM capture/read, 44100) |
| 0x44933c | hiby_player | call `bluetooth_hiby_init` (HiByLink module init) |
| 0x2985c | bluetoothd | `a2dp_register` (parses `audio.conf`, registers A2DP SEPs) |
| 0x284cc / 0x28658 / 0x287ec / 0x28340 / 0x281b4 | bluetoothd | `ldac/aptx/aac/uat/uat_tws_getcap_ind` |
| 0x2718c / 0x26a7c / 0x27330 | bluetoothd | `ldac/aptx/aac_setconf_ind` |
| 0x39f1c | bluetoothd | `unix_init` abstract socket `/org/bluez/audio` |
| 0x50a80 / 0x511f0 | bluetoothd | `_hibylink_init` / `hibylink_init` (UUID 0xC501 GATT) |
| 0x51244 / 0x51b5c | bluetoothd | `hl_write_cb` (connect `/org/bluez/hl_le`) / `hl_forward_data` |
| 0x1a9e0 | ALSA plugin | parse `/etc/bluetooth/audio.conf`, DefaultCodec default `LDAC_ABR` |
| 0x1bec4 | ALSA plugin | `_snd_pcm_bluetooth_open` |
| 0x1c730 / 0x1c8b8 | ALSA plugin | `bt_audio_service_open` (abstract `/org/bluez/audio`) / `get_data_fd` |
| 0x1e9e0 / 0x1f0cc | ALSA plugin | load LDAC encoder / LDAC ABR libs |
| 0x1cccc | ALSA plugin | `client_send_msg_2client` → `/var/run/sys_client` |
| 0x404400 | sys_server | `BT:CODEC` handler (`/usr/bin/bt-codec` typo) |
| 0x4047e0 | sys_server | `BT:SCAN` handler |
| 0x405580 | sys_server | `BT:ON` handler (wait `/tmp/bt_init_ok`) |

*End of p40-bt-app report.*
