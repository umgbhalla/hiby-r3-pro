# p41-network — HiBy R3 Pro 2.2 network features (static RE)

Role: p41-network. Scope: `hiby_player` + rootfs network features — WiFi/wpa_supplicant, DLNA, AirPlay, Tidal/Qobuz/Sony modules, internet radio, OTA/update client, HTTP endpoints, and the `sys_server` message protocol. Static only; no firmware was executed and no device/network was used.

Conventions
- Rootfs abbreviations: `V22 = firmware/firmware/v2.2-mirror-extracted` (firmware 2.2, built 2023-02-07).
- Addresses are ELF virtual addresses. For the binaries cited here the single text LOAD maps at `0x400000`, so `vaddr = 0x400000 + file_offset` (verified from ELF headers for `sys_server`, `dmrd`, `shairport`, `hiby_player` and the CGI binaries). Strings are cited by vaddr with file offset in parentheses where useful.
- Labels: **observed** = read directly from binary/script/config; **inferred** = follows from code/strings but not executed; confidence high/medium/low.

## 1. Bottom line

- **`sys_server`** (`V22/usr/bin/sys_server`, stripped, 86,820 B, links `libwpa_client.so`) is the local control hub. It exposes a full-duplex Unix-socket protocol: commands on `/var/run/sys_server` (one request/connection, synchronous `OK`/`FAIL`), asynchronous results pushed by the server connecting to `/var/run/sys_client`. Service prefixes are `LOG`, `WIFI`, `BT`, `MOUNT`, `USB`, `FINDABLE`, `SHAIRPORT`, `samba`, `DLNA` (observation, high).
- **WiFi** is a shell-out wrapper around `wpa_supplicant` v2.3 (nl80211) + `wpa_cli` + `udhcpc`. Config persists in plaintext `/data/wpa_supplicant.conf`; default `/etc/wpa_supplicant_default.conf`; AP6256 firmware in `/firmware/fw_bcm43456c5_ag.bin` and `/firmware/nvram_ap6256.txt`. WeChat AirKiss provisioning uses `/sbin/akiss` (`-d -t 60 -p 7`). A legacy `/sbin/airkiss` script references a missing `/sbin/wifi_connect.sh`.
- **DLNA** is `dmrd` (un-stripped; links `libupnp.so.6`, `libixml.so.2`, `libthreadutil.so.6`), started by `sys_server` as `dmrd -f "<friendly name>" &`; it is a UPnP MediaRenderer (`MediaRenderer:1`) with RenderingControl, ConnectionManager and AVTransport services and a second private Unix-socket protocol to `hiby_player` (`dmr_streamer`/`dmr_control`).
- **AirPlay** is `shairport` (un-stripped; old shairport 0.2.x-style, AirPlay v1/ALAC 16-bit) started by `sys_server` via `/sbin/shairport_on.sh <name>` with `-o ot -M /tmp -b 160`. It sends raw PCM to `/var/run/airplay_socket_server` and tag/cover metadata to `/var/run/airplay_meta_server`. No password is configured by the script.
- **Tidal/Qobuz/Sony (online music)** are compiled into `hiby_player` (static libcurl/OpenSSL in binary). Hardcoded API endpoints, OAuth device flow for Tidal, Qobuz `app_id` and MD5 secret, and HiBy `hiby3server` Sony endpoints are present. Qobuz login/API, OTA and radio use plain HTTP.
- **Radio** is Internet radio (HLS/m3u8, mostly plain HTTP): `/usr/resource/radio.txt` ships 198 station URLs (181 `http://`, 17 `https://`); a SQLite `/data/radio.db` cache and update feed `getRadioInfo` exist. FM-radio UI strings (`MHz`, headset, `/data/fm_record`) also exist, but no FM tuner was identified in the hardware notes.
- **OTA** uses `http://ota.hiby.com:8080/hiby_ota/app/ota/getOtaInfo` over plain HTTP, downloads to `/mnt/sd_0/r3pro.upt`, verifies MD5 via `md5sum`, then writes `recovery` to `/proc/jz/reset/reset`. No signature check was found (consistent with docs/research/firmware.md and verify-b).
- **HTTP endpoint** is a thttpd 2.27 web file manager on TCP **4399** (`user=root`, no chroot), serving `/usr/share/web` plus root-executed CGI binaries (`list/create/delete/move/upload/download.cgi`) with **no authentication**. `udp_server` broadcasts `{"deviceName":"R3PRO","version":"1.2"}` to `255.255.255.255:4399` every 2 s.

---

## 2. `sys_server` message protocol

Binary: `V22/usr/bin/sys_server`, stripped, 86,820 B, dynamically linked to `libpthread`, `librt`, `libwpa_client`, `libm`, `libgcc_s`, `libc`. Started at boot by `S50sys_server` (`V22/etc/init.d/S50sys_server`): `rm -rf /mnt/*; /usr/bin/sys_server &`. `main` = `0x4016e0` (entry `0x4017a0` passes it to `__libc_start_main`). **observed**

### 2.1 Sockets and framing

| Element | Evidence | Finding |
|---|---|---|
| Command socket | `0x412030` (`"/var/run/sys_server"`), listener `fcn.00401fa0` (`socket(AF_UNIX, SOCK_STREAM, 0)`, `bind`, `listen(backlog=10)`), dispatcher `fcn.00407500` at `0x407568` accept / `0x4075a0` `recv(fd, buf, 0x400, 0)` | Client connects to `/var/run/sys_server`, sends one NUL-terminated text command (<=1023 B), server replies with one text line and closes the accepted connection. **observed**, high |
| Result/event socket | `0x4120e4` (`"/var/run/sys_client"`), `fcn.00407700` → `fcn.004023a0` → `fcn.00402120` (`connect` AF_UNIX) → `fcn.00402220` (`send` + `recv` up to 0x40) | Async result messages are sent by `sys_server` connecting to `/var/run/sys_client` (the HiBy UI process listens there; `hiby_player` has both strings at `0x9b74a0`/`0x9b74b4`). **observed** for code, **inferred** that `hiby_player` owns `/var/run/sys_client` |
| Framing | Dispatcher `0x4075d0` does `strlen(prefix)` + `strncmp(prefix, cmd, len)` over registered prefixes; handler returns a C string; `0x407604` `strlen(result)` + `0x412df0` (`write`) to the command connection; `0x412f70` (`close`) | Plain text, prefix-dispatched, no length/JSON/CRC layer. Registered handler returns `"OK"` (string at 0x410ca0) after queueing, `"FAIL"` (0x412554) if its own prefix check fails, dispatcher returns `"Unknown"` (0x410b28) if no service matches. **observed**, high |

`fcn.00407740` (`0x407740`) registers a `{prefix, handler}` node; each service runs a worker thread consuming a queue. `fcn.00407700` is the push primitive.

### 2.2 Registered services (prefix → queue handler → worker → command table)

Addresses from registration code/thread args and the static tables. **observed**, high except worker behavior noted.

| Prefix string | Queue handler | Worker thread | Subcommand dispatch |
|---|---|---|---|
| `"LOG"` (`0x410a34`) | `0x402480` | worker around `0x401d20` (not examined further) | logs `LOG:%s` (`0x410a2c`) |
| `"WIFI"` (`0x411258`) | `0x404280` | `0x404160` | table at `0x423150`, 11 entries, count `0xb` at `0x4041a0` |
| `"BT"` (`0x411974`) | `0x405420` | `0x4052e0` | BT command set (`BT:ON/OFF/...`, `0x411aac`…) |
| `"MOUNT"` (`0x411be4`) | `0x406060` | `0x405f20` | `MOUNT:MOUNT/UMOUNT/SETLUN/FORMAT` |
| `"USB"` (`0x411f14`) | `0x406a60` | `0x4069c0` | USB service |
| `"FINDABLE"` (`0x411f18`) | `0x407380` | `0x4070c0` | table at `0x423290`: `FINDABLE:START`→`0x4071e0`, `FINDABLE:STOP`→`0x406be0` |
| `"SHAIRPORT"` (`0x4122fc`) | `0x4080c0` | `0x407fe0` | table at `0x4232c0`: `SHAIRPORT:TURN_ON`→`0x407f40`, `SHAIRPORT:TURN_OFF`→`0x407ee0` |
| `"samba"` (`0x41261c`) | `0x408cc0` | `0x408bc0` | `samba:LIST/GET_SHARE/MOUNT/UMOUNT/ALL_UMOUNT` |
| `"DLNA"` (`0x4127f8`) | `0x409260` | `0x409160` | table at `0x423310`: `DLNA:TURN_ON`→`0x408f00`, `DLNA:TURN_OFF`→`0x408ea0`, `DLNA:RESET`→`0x408e40` |

Command tables are static arrays of `{const char *name; void (*fn)(const char *cmd, int len)}`:

**WIFI table at `0x423150`** (observed, high):

| Index | Name | Handler |
|---:|---|---|
| 0 | `WIFI:ON` | `0x403b00` |
| 1 | `WIFI:OFF` | `0x4039e0` |
| 2 | `WIFI:CONNECT` | `0x402e40` |
| 3 | `WIFI:DISCONNECT` | `0x402d20` |
| 4 | `WIFI:SCAN` | `0x404060` |
| 5 | `WIFI:STATUS` | `0x403020` |
| 6 | `WIFI:AIRKISS` | `0x403c00` |
| 7 | `WIFI:GETMACADDR` | `0x4037e0` |
| 8 | `WIFI:LIST_NETWORK` | `0x402540` |
| 9 | `WIFI:SSID_CONNECT` | `0x403240` |
| 10 | `WIFI:REMOVE` | `0x402be0` |

### 2.3 Client-side command formats (from `hiby_player`)

`hiby_player` strings at `0x9b7530`–`0x9b75cc` give the exact formats (`vaddr`; file offset `vaddr-0x400000`):

- `WIFI:ON:%s` (`0x9b7530`), `WIFI:OFF:%s` (`0x9b753c`), `WIFI:CONNECT:%s %d` (`0x9b7548`), `WIFI:SSID_CONNECT:%s:%s:%s` (`0x9b755c`), `WIFI:REMOVE:%s %d` (`0x9b7578`), `WIFI:DISCONNECT:%s %d` (`0x9b758c`), `WIFI:SCAN:%s` (`0x9b75a4`), `WIFI:LIST_NETWORK:%s` (`0x9b75b4`), `WIFI:AIRKISS:%s` (`0x9b75cc`).
- `SHAIRPORT:TURN_ON:%s` (`0x9b77b8`), `SHAIRPORT:TURN_OFF` (`0x9b77fc`), `DLNA:TURN_ON:%s` (`0x9b825c`), `DLNA:ON/OFF/RESET` message labels (`0x9b9134` etc.), `samba:GET_SHARE|%s|%s|%s` (`0x9b81f8`), `samba:MOUNT|%s|%s|%s|%s|%s` (`0x9b8214`), `samba:UMOUNT|%s|%s|%s` (`0x9b8230`), `samba:ALL_UMOUNT` (`0x9b8248`).
- Client reads `sys_server` outputs files directly for some operations: `/data/wifi_network.txt`, `/data/wifi_status.txt`, `/data/wifi_result.txt`, `/data/wifi_signal.txt` (`0x936148`–`0x9361ec`). **observed**, high.

### 2.4 WiFi management details in `sys_server`

- `WIFI:ON` executes `sh /sbin/wifi_on.sh` (`0x410fb8`) then starts/attaches wpa monitoring and emits `WIFI:ON:OK`/`WIFI:ON:FAIL` (`0x410fdc`/`0x410fcc`). `WIFI:OFF` runs `sh /sbin/wifi_off.sh` (`0x410f78`) and emits `WIFI:OFF:OK`/`FAIL`. **observed** (strings/xrefs in `0x4039e0`, `0x403b00`).
- `WIFI:CONNECT:<iface> <netid>` sets priority via `wpa_cli -i %s set_network %s priority %d` (`0x410afc`), `enable_network`, `select_network`, runs `udhcpc -b -i %s -q` (`0x410c6c`), then queries status and sends `WIFI:CONNECT:OK/FAIL`. **observed** via strings + handler `0x402e40`.
- `WIFI:DISCONNECT` uses `disable_network` (`0x410cbc`), `WIFI:REMOVE` uses `remove_network` + `save_config` (`0x410c1c`,`0x410c50`), both run `udhcpc` and status refresh. **observed** (strings/handlers).
- `WIFI:LIST_NETWORK` runs `wpa_cli -i %s list_network > /data/wifi_network.txt` (`0x410a50`), result `WIFI:LIST_NETWORK:OK/FAIL`. `WIFI:SCAN` runs `wpa_cli -i %s scan` then `scan_result > /data/wifi_result.txt` (`0x4111d4`,`0x4111f8`). `WIFI:STATUS` runs `wpa_cli -i %s status > /data/wifi_status.txt` (`0x410b30`), parses `wpa_state=` and maps to `COMPLETED`/`INACTIVE`/`SCANNING`/`DISCONNECTED`/`ASSOCIATED` (`0x410ba0`–`0x410bd4`), emitting `WIFI:STATUS:<state>` (`0x410be0`). **observed**, high.
- `WIFI:SSID_CONNECT:<iface>:<ssid>:<psk>` is parsed with `sscanf` format `WIFI:SSID_CONNECT:%[^:]:%[^:]:%[^\n]` (`0x410db4`); note SSID cannot contain `:`. It runs `wpa_cli -i %s add_network > /data/network_id.txt` (`0x410dd8`), reads network id, escapes SSID and psk with a backslash before every char in blacklist `'$<>=|&(){};!"` (`0x411330`; loop at `0x4034b0`/`0x40350c`), then runs:
  - `wpa_cli -i %s set_network %s ssid "%s"` (`0x410e24`)
  - `wpa_cli -i %s set_network %s key_mgmt NONE` (`0x410e50`, when psk empty)
  - `wpa_cli -i %s set_network %s psk "%s"` (`0x410e7c`)
  - `wpa_cli -i %s set_network %s scan_ssid %d` (`0x410ea4`)
  - then `list_network`/status refresh and async `WIFI:SSID_CONNECT:OK/FAIL` (`0x410ed0`/`0x410e0c`). **observed**, high.
  - Caveat: the escape list omits backtick, backslash, space? (space is not in the literal) and `%`/`;` handled? `;` is in list; backtick and backslash and space/newline are not escaped. These strings are passed to `system()`; since commands are executed through `/bin/sh`, a psk containing backtick could execute a command when `wpa_cli ... psk "..."` runs. **observed code pattern; exploitability inferred / not tested** (local Unix socket access required).
- `WIFI:GETMACADDR` queries/caches MAC (`0x4037e0`; output format `WIFI:GETMACADDR:%s`, `0x410f34`); `WIFI:AIRKISS` parsed as `WIFI:AIRKISS:%s` (`0x410fe8`, interface). It immediately emits `WIFI:STATUS:DISCONNECTED`, runs `killall udhcpc`, `killall wpa_supplicant`, `killall akiss`, `ifconfig %s down/up`, `/sbin/akiss -d -t 60 -p 7 > /data/akiss_result.txt` (`0x411078`), then polls `/data/akiss_result.txt` for `config create successfully!` (`0x4110e0`) or `easy setup query timed out.` (`0x4110ac`). On success it runs `sh /sbin/wifi_on.sh`, reattaches wpa_ctrl, opens `/etc/airkiss_random.conf` (`0x411110`), reads 1 byte, opens a UDP socket to `255.255.255.255:10000` (sockaddr port field immediate `0x1027`, MIPS constant-folded `htons(10000)`; setsockopt `SO_BROADCAST`), and sends 20 one-byte UDP datagrams 10 ms apart, treating failure as `WIFI:AIRKISS:SENDFAIL` (`0x4111ac`); emits `WIFI:AIRKISS:OK`/`FAIL`/`TIMEOUT`. **observed** code flow (addresses `0x403c00`–`0x40405c`), high. Exact purpose of the 1-byte broadcast is **inferred** (client/beacon notify); `/etc/airkiss_random.conf` is absent from stock rootfs and `akiss` has `create_random_file` (`/etc/airkiss_random.conf` string in `V22/sbin/akiss` at file 0x4158) so it is presumably created at provisioning time. **inferred**.
- Async wpa monitoring thread: `fcn.00407ca0` opens wpa_ctrl on `/var/run/wpa_supplicant/%s` (`0x412204`), `wpa_ctrl_attach`; worker forwards `CTRL-EVENT-CONNECTED`, `CTRL-EVENT-DISCONNECTED`, `CTRL-EVENT-SCAN-RESULTS`, `WPA: 4-Way Handshake failed` events as `WIFI:STATUS:%s:%s` / `WIFI:STATUS:%s:%s:%s` / `WIFI:STATUS:<...>` (`0x412150`–`0x4122cc`, `0x412204`). **observed strings; exact event field parsing medium**.

### 2.5 `FINDABLE` service (UDP discovery helper)

- `sys_server` `FINDABLE` worker (`0x4070c0`) dispatches `FINDABLE:START` → `0x4071e0`, `FINDABLE:STOP` → `0x406be0` (table `0x423290`). `0x4071e0` checks prefixes `FINDABLE:START:BC` (`0x411fa4`) and `FINDABLE:START:CS` (`0x411fd0`), parses two tokens with `FINDABLE:START:BC:%s %s` / `...CS:%s %s` (`0x411fb8`/`0x411fe4`), stores them in globals `0x4234a0`/`0x4234a4`, sets mode `0x4234a8` (0 for BC, 1 for CS), starts thread `0x406c20`, and sets running state. `FINDABLE:STOP` sets stop flag `0x4232a8=2` / `1`. **observed**, high.
- Thread `0x406c20` uses UDP port **12476** (`sockaddr sin_port` immediate 0xbc30 → network-order `0x30bc` on LE MIPS; `setsockopt SO_REUSEADDR`/`SO_BROADCAST`, bind/connect/recvfrom). In BC mode it builds a JSON-like packet via `0x409538` using `{"deviceInfo":{"deviceType":"%s","deviceId":"%s"}}` (`0x41282c`,`0x41285c`,`0x41287c`) and sends it to `255.255.255.255`; in CS mode it binds/receives and handles requests via `0x4093fc`. Errors mention `airkiss_lan_pack not ready.` (`0x411f38`) and `airkiss_lan_recv %d` (`0x411f8c`). **observed** socket/port/JSON strings; BC= broadcaster and CS= responder role is **inferred** (Medium confidence).
- Port calculation: code writes immediate `0xbc30`/`0x1027` into `sin_port`; no `htons` import in `sys_server`. Therefore actual network ports are `0x30bc = 12476` (FINDABLE) and `0x2710 = 10000` (AirKiss). **observed/inferred**, medium-high.

### 2.6 `samba` service (brief)

- Handler `0x408cc0`/worker `0x408bc0` implement `samba:LIST` (`smblist > /data/samba_list.txt`), `samba:GET_SHARE` (`smbgetshare %s %s %s > /data/samba_shares_%s.txt`), `samba:MOUNT` (`mkdir -p`, `mount -t cifs -o username=%s,password=%s,sec=ntlm,vers=2.0 //%s/%s %s`), `samba:UMOUNT`, `samba:ALL_UMOUNT` (`umount -t cifs -f /mnt/samba/*`, `rmdir`). Strings `0x41231c`–`0x4126d0`; client-side formats at `0x9b81f8`–`0x9b8248`. Credentials/paths are concatenated into shell commands; `hiby_player` keeps `/data/samba_password`, `/data/samba_list.txt`, `/data/samba_shares` (`0x95db50`–`0x95dbd0`). **observed** strings, high.

---

## 3. WiFi configuration / wpa_supplicant / firmware

All files under `V22` unless noted.

| Item | Evidence | Finding |
|---|---|---|
| WiFi bring-up script | `V22/sbin/wifi_on.sh` | `INTERFACE=wlan0`; `WPA_CONF_DEFAULT=/etc/wpa_supplicant_default.conf`; `WPA_CONF=/data/wpa_supplicant.conf`; if `/data/wpa_supplicant.conf` absent, copies default. Reads hostname `/usr/resource/hostname` (fallback `HiBy_Music`; stock file contains `HiBy_R3PRO`). Runs `sa_config bcmpatch_path /firmware/nvram_patch.txt` and `.../fw_patch.txt`; if files exist writes them to `/sys/module/bcmdhd/parameters/nvram_path` / `firmware_path`. Then `ifconfig wlan0 up`, `wpa_supplicant -Dnl80211 -iwlan0 -c/data/wpa_supplicant.conf -B`, `usleep 1300000`, `udhcpc -b -i wlan0 -q -x hostname:$HOSTNAME &`. **observed** (script), high |
| WiFi shutdown | `V22/sbin/wifi_off.sh` | `killall udhcpc`, `killall wpa_supplicant`, `ifconfig wlan0 down`. **observed**, high |
| Default wpa config | `V22/etc/wpa_supplicant_default.conf` | CRLF text: `ctrl_interface=/var/run/wpa_supplicant`, `update_config=1`, `ap_scan=1`, `eapol_version=1`, `fast_reauth=1`. **observed**, high |
| Persisted config | `/data/wpa_supplicant.conf` | Written by `wpa_cli save_config` (`0x410c50`) and edited by `akiss`; contains SSID/PSK in plaintext. `akiss` strings: `/data/wpa_supplicant.conf`, `/etc/wpa_supplicant_default.conf`, `/etc/airkiss_random.conf`, `ssid=%s`, `psk=%s`, `scan_ssid=1`. **observed**, high |
| wpa binaries | `V22/sbin/wpa_supplicant` (784,288 B), `V22/sbin/wpa_cli`, `V22/usr/lib/libwpa_client.so` | `wpa_supplicant v2.3` (strings), `-Dnl80211`; links `libnl-3`, `libnl-genl-3`, `libssl/libcrypto 1.0.0`; `sys_server` links `libwpa_client.so` for `wpa_ctrl_*`. **observed**, high |
| Network interfaces | `V22/etc/network/interfaces` | `auto lo`/`iface lo inet loopback`; `iface wlan0 inet dhcp`; `iface eth0 inet dhcp`. **observed**, high |
| Firmware/NVRAM | `V22/firmware/fw_bcm43456c5_ag.bin`, `fw_bcm43456c5_ag_apsta.bin` (both 612,559 B), `V22/firmware/nvram_ap6256.txt` (2874 B), `V22/firmware/wifimac.txt` (`C8:93:46:45:C3:80`), `V22/lib/firmware/BCM4345C5.hcd` | AP6256 (BCM43456C5) WiFi firmware + NVRAM; NVRAM has `macaddr=00:90:4c:c5:12:38` default; `wifimac.txt` separate string likely used by `bcmdhd`/factory path (not referenced in `wifi_on.sh`). **observed** files; usage of `wifimac.txt` inferred from path. |
| `sa_config` helper | `V22/usr/bin/sa_config` | Strings: `sa_config config`, `config: sn, bt_addr, wifi_addr, bcmpatch, bcmpatch_path, bt_csr_name`, `/dev/sa-config`, `/sys/module/bcmdhd/parameters/version_string`, `/usr/resource/bt_name`, `bt_addr` default `00:02:5B:00:A5:A5`, `/lib/firmware/bcmpatch.txt`. Used by `wifi_on.sh` for firmware patch path and by `hiby_player` (`/dev/sa-config`, `btaddr=...`). **observed**, high. Note `/firmware/nvram_patch.txt` and `/firmware/fw_patch.txt` are not present in stock rootfs, so patch override is normally inactive (**observed**). |
| UI-side DNS/status | `hiby_player` strings `0x936484`: `echo nameserver %s >  /etc/resolv.conf`, `/etc/resolv.conf`; `0x936148` `wpa_cli -i wlan0 signal_poll > /data/wifi_signal.txt`; reads `RSSI=%s`, `/data/wifi_network.txt`, `/data/wifi_status.txt`, `id=`, `ssid=`. | UI sets DNS by shell-writing `/etc/resolv.conf` (double spaces in command); polls RSSI/status via files. **observed** strings, high |
| AirKiss / easy setup | `V22/sbin/akiss` (28,659 B), `V22/sbin/airkiss` script | `akiss` usage strings `-d` debug, `-p <v>` protocol bitmask, `-t <v>` timeout; writes `/data/wpa_supplicant.conf`; creates `/etc/airkiss_random.conf` (`create_random_file`); `sbin/airkiss` runs `ifconfig wlan0 up`, `/sbin/akiss -d -p 7`, then `/sbin/wifi_connect.sh &` — **`/sbin/wifi_connect.sh` does not exist in rootfs** (observed; script path likely stale/another model). `sys_server` invokes `akiss` directly, bypassing that script. **observed**, high |

Security notes (all **observed** strings/flow, impact **inferred**, not tested):
- `/etc/wpa_supplicant_default.conf` has no pre-shared networks; user SSIDs/PSKs stored in `/data/wpa_supplicant.conf` (plaintext) and copied to `/data` (mtd5, already noted as personal in docs/research).
- `sys_server` command injection surface via SSID/PSK backtick/backslash/space (see §2.4); service listens only on a local Unix socket whose permissions are process-umask default (not checked on-target; likely root-owned).
- `wpa_cli` commands use `system()` with unquoted/partially quoted interface names; interface name comes from client command (`WIFI:*:<iface>`), another local-only injection path (**inferred**).

---

## 4. DLNA (UPnP MediaRenderer)

### 4.1 Invocation and identity

- `sys_server` DLNA handler `0x409260` queues; worker `0x409160` table `0x423310`; `DLNA:TURN_ON:<name>` → `0x408f00`:
  - `system("ifconfig lo up")` (`0x412724`), `system("dmrd  -f \"%s\" &")` (`0x412734`; format string `dmrd  -f \"%s\" &`), after `echo > /data/dlna_result.txt`;
  - polls `/data/dlna_result.txt` for `dlna_success_init` / `dlna_fail_init` (`0x41277c`/`0x412790`/`0x4127b4`), retry counter `dlna_fail_init try_count = %d`; returns `DLNA:TURN_ON:OK`/`FAIL`.
  - `DLNA:TURN_OFF` (`0x408ea0`) and `DLNA:RESET` (`0x408e40`) clear state and send `DLNA:TURN_OFF:OK` / `DLNA:RESET:OK` (`0x412700`/`0x412704`); `hiby_player` also deletes `/tmp/dlna_reset` (`0x936798`) and uses `DLNA:TURN_ON:%s` (`0x9b825c`).
  **observed** strings/xrefs, high.
- `V22/usr/bin/dmrd` (74,599 B, **not stripped**, debug info; links `libupnp.so.6`, `libixml.so.2`, `libthreadutil.so.6`, `libpthread`, `libm`, `libc`). `main` `0x401640`; strings/debug symbols:
  - starts with `system("rm /tmp/dlna_reset")` (`0x4070f4`), writes `echo > /data/dlna_result.txt` (`0x407108`);
  - parses `-f` friendly name (`friendly_name` debug symbol), `-t` timestamp, `-d` debug (inferred from option parsing at `0x4016d8`–`0x401954`);
  - UUID path `/data/dlna_uuid` (`0x407274`); if absent reads `/proc/sys/kernel/random/uuid` (`0x4093d8`) and `generate_uuid` (`0x40643c`);
  - registers renderer: `upnp_renderer_new` (`0x405890`) and `upnp_device_init` (`0x4053dc`); logs `"upnp_device_init begin upnp_renderer=%p,ip=%s"` / `"Ready for rendering.."`; on success `system("echo dlna_success_init > /data/dlna_result.txt")` (`0x4071f4`), else fail (`0x40723c`), then enters `output_loop` (`0x406da8`).
  **observed**, high.

### 4.2 UPnP services/endpoints

All **observed** in `dmrd` strings and symbols:

| Service | SCPD XML path | Control URL | Event URL | Notes |
|---|---|---|---|---|
| Device description | virtual dir `/upnp` (`0x409154`) | — | — | `UpnpRegisterRootDevice2`; device type `urn:schemas-upnp-org:device:MediaRenderer:1` (`0x409208`); UDN `uuid:<uuid>` (`0x409200`); manufacturerURL `http://www.hiby.com/` (`0x409248`); modelName `HiBy MediaRender 0.0.1` / description `HiBy MediaRender` (`0x409260`,`0x409278`); friendly name from `-f`. Fallback UDN `uuid:GMediaRender-1_0-000-000-002` (`0x409294`). |
| RenderingControl | `/upnp/rendercontrolSCPD.xml` (`0x407818`) | `/upnp/control/rendercontrol1` (`0x407834`) | `/upnp/event/rendercontrol1` (`0x407854`) | `GetMute/SetMute`, `GetVolume/SetVolume`, `GetVolumeDB`, `ListPresets`, `SelectPreset`, etc. UpnpSetVirtualDirCallbacks / UpnpEnableWebserver. |
| ConnectionManager | `/upnp/renderconnmgrSCPD.xml` (`0x407fc8`) | `/upnp/control/renderconnmgr1` (`0x407fe4`) | `/upnp/event/renderconnmgr1` (`0x408004`) | Supported protocols `http-get:*:audio/mpeg:*,...:audio/wav:*,...flac:*,...ape:*,...aac:*` (`0x408024`). |
| AVTransport | `/upnp/rendertransportSCPD.xml` (`0x40869c`) | `/upnp/control/rendertransport1` (`0x4086bc`) | `/upnp/event/rendertransport1` (`0x4086dc`) | `SetAVTransportURI`, `Play`, `Pause`, `Stop`, `Seek`, `Next`, `Previous`, state `STOPPED/PLAYING/PAUSED_PLAYBACK`, metadata fields. |

- Virtual web assets: `/renderpres.html` (`0x4092b8`), `/usr/resource/upnp/64x64.png` (`0x4092cc`), `/usr/resource/upnp/128x128.png` (`0x4092ec`); `webserver_*` callbacks (`0x4058f0`–`0x405d00`) serve them.
- Transport port: `UpnpInit(ip_address, port)` is called from `upnp_device_init`; IP/port are dynamic/logged (`"UpnpInit() in ip_address=%s port=%d"` `0x409094`), no fixed UPnP HTTP port in `dmrd` strings; SSDP discovery uses libupnp's multicast (typically 1900, inferred/library). **inferred/medium**; concrete port should be read from runtime UPnP description, not statically fixed.
- `dmrd` controls playback of `hiby_player` over two **AF_UNIX** sockets whose names are passed directly to `snprintf(sun_path, 108, "%s", name)` (`fmt` `%s` at `0x4098bc`; `server_open` `0x406280`/`client_open` `0x405ff0`): `dmr_control` (`0x409964`) and `dmr_streamer` (`0x4098c0`). Names have no `/`, so they are relative pathnames (resolved against process cwd; at boot likely `/dmr_control`, `/dmr_streamer`). **observed** socket code; cwd path inferred/medium.
- `dmrd` -> streamer messages (`client_send_msg_noreply` to `dmr_streamer`; `0x40621c`): `set_uri:%s` (`0x4098b4`), `set_meta:%s:%s` (`0x4098d0`), `play@%d` (`0x4098e0`), `stop` (`0x4098e8`), `pause` (`0x4098f0`), `seek@%d` (`0x4098f8`), `state@%d` (`0x409900`), `get_position_info` (`0x40990c`), `set_volume@%d` (`0x40993c`), `get_volume` (`0x40994c`), `set_duration@%d` (`0x409890`), `set_position@%d@%d` (`0x4098a0`). Requests `get_volume`/`get_position_info` use `client_send_msg_reply` (`0x406194`) with a 0x40-byte reply buffer and `%d@%d`/`%d %d` parsing (`0x409920`/`0x409934`).
- `hiby_player` -> `dmrd` commands read by `output_loop` (`0x406da8`): `recv` up to 0x400 B, `sscanf("%[^@]")` (`0x409998`), token table at `0x41b870` with strings `play` (`0x4099a0`), `next` (`0x4099a8`), `previous` (`0x4099b0`), `set_position` (`0x4099bc`), `set_duration` (`0x4099cc`), `play_finish` (`0x4099dc`), `exit` (`0x4099e8`), plus stop/pause/seek/volume handlers; `output_loop` listens on `dmr_control`. **observed**, high; exact full token list medium.
- Note: `dmrd` `webserver_*` is libupnp's HTTP server for device/SCPD/icon/HTML; actual media fetching is passed as URL strings to `hiby_player` over `dmr_streamer` (inferred from `set_uri` string; no HTTP media download in `dmrd` imports aside from libupnp control server). **inferred**, medium.

---

## 5. AirPlay (shairport)

- `V22/sbin/shairport` (131,538 B, **not stripped**, debug info; links `libm`, `libpthread`, `libssl.so.1.0.0`, `libcrypto.so.1.0.0`, `libasound.so.2`, `libc`). Old shairport with `-o ot` custom output (`audio_ot.c`), tinysvcmdns embedded, internal ALAC decoder. **observed** (`strings` debug names: `shairport.c`, `rtsp.c`, `mdns.c`, `audio_ot.c`, `socket_client.c`, `metadata.c`).
- Launcher: `V22/sbin/shairport_on.sh`: `shairport -a $1 -o "ot" -M "/tmp" -b "160" &`; `shairport_off.sh` kills `shairport` PIDs. `sys_server` `SHAIRPORT` worker `0x407fe0` runs `/sbin/shairport_on.sh %s` / `/sbin/shairport_off.sh` (strings `0x4122e0`/`0x412290`; handler `0x407f40`; response tokens `SHAIRPORT:TURN_ON`/`TURN_OFF` from `hiby_player` `0x9b77b8`/`0x9b77fc`). **observed**, high.
- Protocol/features: RTSP methods list `ANNOUNCE, SETUP, RECORD, PAUSE, FLUSH, TEARDOWN, OPTIONS, GET_PARAMETER, SET_PARAMETER` (`0x4148f4`), `SETUP` reply `RTP/AVP/UDP;unicast;mode=record;server_port=%d;control_port=%d;timing_port=%d` (`0x41498c`), mDNS service `_raop._tcp` (`0x415124`) via tinysvcmdns (`0x415344`, getifaddrs, non-loopback IPv4/IPv6 required); external avahi/dns-sd backends available but likely not present (strings mDNS backends). ALAC decoder, `only 16-bit samples supported!` (`0x4157f4`) -> AirPlay v1 16-bit PCM only. **observed**, high.
- No `-k` password is passed by `shairport_on.sh`; optional `-k/--password` option exists in binary (`0x413f58`). No password requirement in normal launch (**observed** script / inferred consequence). RTSP port default not passed by script; no fixed port string found; standard AirPlay/shaipport default 5000 (**inferred**, not verified).
- Output sockets (all AF_UNIX SOCK_STREAM, created by `hiby_player`; shairport connects as client):
  - **Audio PCM**: `/var/run/airplay_socket_server` (`0x415ac4`); `audio_ot` `init` (`0x40d490`) opens via `socket_client_open` (`0x40d6f0`), `play` (`0x40d620`) sends raw PCM frames with `socket_client_send_buf` (`0x40d9b8`), length = frames*4 bytes (`size << 2`, 16-bit stereo); no length/framing header; socket remains open for stream. `audio_ot` `deinit` sends `AIRPLAY:SERVER_CLOSE` (`0x415b28`) to meta socket then closes.
  - **Metadata**: `/var/run/airplay_meta_server` (`0x414a90`, `0x41575c`, `0x415b08`). Messages: title/artist/album/genre formatted `"%s:%d:%s"` (`0x414a74`) = `<AIRPLAY:TAG>:<content length>:<content>` where tags are `AIRPLAY:ALBUM`, `AIRPLAY:ARTIST`, `AIRPLAY:GENRE`, `AIRPLAY:TITLE` (`0x414a80`,`0x414acc`,`0x414b10`,`0x414b38`); `AIRPLAY:COVER` (`0x4157b0`), `AIRPLAY:NO_COVER` (`0x415748`), `AIRPLAY:CONNECT` (`0x415068`), `AIRPLAY:SERVER_CLOSE` (`0x415b28`), `AIRPLAY:OT_CLOSE` (`0x414f48`), `AIRPLAY:SERVER_OPEN`/`SERVER_CLOSE` in `hiby_player` (`0x9bb094`/`0x9bb0a8`). **observed**, high for strings/format; exact cover payload medium.
  - **Cover art**: written into `-M` dir (`/tmp`), path built as `dir/cover-<16-hex>.<ext>` (`0x4156f4` `"rm -rf %s/*.%s"`, `0x415704` `"cover-"`, `0x41570c` `"%s/%s%s.%s"`, ext `jpg`/`png`), then `AIRPLAY:COVER` / `AIRPLAY:NO_COVER` sent to meta socket. **observed** code (`metadata_cover_image` `0x408508`).
- Embedded RSA private key PEM in `.rodata` around file `0x173d0`–`0x17a3d` (same key compiled into all units; **observed** shared key; security concern **inferred**). Also `RSA_private_decrypt`/`RSA_private_encrypt` imported from libcrypto for AirPlay RSA auth.
- **observed** no auth in `sys_server` socket to enable AirPlay; anyone on local Unix/runtime can request; AirPlay itself on LAN unauthenticated by default (inferred).
- `shairport` also has a legacy `audio_pipe`/`audio_dummy` output and ALSA link, but `-o ot` selects the custom output (`audio_ot.c`). **observed** strings/symbols.

---

## 6. Tidal / Qobuz / Sony (online music in `hiby_player`)

`hiby_player` is stripped but contains HTTP client code compiled in (curl/OpenSSL strings; only dynamic NEEDED libraries are `librt`, `libdl`, `libasound`, `libdbus-1`, `libqrencode`, `libm`, `libgcc_s`, `libpthread`, `libc` — curl/OpenSSL/SQLite/JPEG/PNG/AAC/mad are statically linked). **observed** via `rz-bin -l` and symbol strings. Strings below are `hiby_player` vaddr = file offset + 0x400000.

### 6.1 Tidal

- Endpoints and API strings (**observed**):
  - API base `https://api.tidal.com/v1` (`0xa04954`), auth token `https://auth.tidal.com/v1/oauth2/token` (`0xa0506c`), device authorization `https://auth.tidal.com/v1/oauth2/device_authorization` (`0xa05308`), sessions `https://api.tidal.com/v1/sessions` (`0xa050d8`), resources `https://resources.tidal.com` (`0xa052ec`), images `/images/...` (`%s/images/%s/%dx%d.jpg` `0xa052d4`), `%s/tidal.db` (`0xa0489c`).
  - OAuth device flow: `client_id`, `client_secret` (`0xa04768`,`0xa047cc`), embedded `client_secret` = `TX6C2zpsS4JnmduzltEYEXnpM4NO8VrIuBCnhMHIHpo=` (`0xa047dc`); form body `grant_type=%s&client_id=%s&device_code=%s&client_secret=%s&scope=%s` (`0xa05094`), refresh `grant_type=%s&client_id=%s&refresh_token=%s&client_secret=%s&scope=%s` (`0xa05110`), device auth `client_id=%s&_scope=%s` (`0xa05340`), grant type `urn:ietf:params:oauth:grant-type:device_code` (`0xa04790`), `Authorization:%s %s` (`0xa050fc`), headers `X-Tidal-Token` (`0xa04718`), `X-Tidal-SessionId` (`0xa04728`). No plain `client_id` literal was located near `client_secret` (open question; likely built/packed elsewhere).
  - Response/request fields: `token_type`, `access_token`, `refresh_token`, `expires_in`, `urlusagemode`, `assetpresentation`, `FULL` (`0xa0480c`–`0xa04830`), `subStatus`, `sub_status`, `userMessage`, `error_description`, `streamurl`, `securityToken`, `securityType` etc; endpoint format strings for albums/artists/tracks/playlists/favorites/search; `%s/playlists/%s/items` etc.
  - Persistence: `/data/tidal_info` (`0x95bc58`), `/data/tidal_player_album_cover(.jpg)` (`0x92bf9c`), `/mnt/sd_0/.tidal` (`0x92bf88`), `tidal.ini` (`0x931748`), `tidal_error.ini` (`0x9317fc`); SQLite cache schema `TIDAL_VERSION`, `TIDAL_ALBUM`, `TIDAL_ARTIST`, `TIDAL_IMAGE`, `TIDAL_PLAYLIST`, `TIDAL_TRACK` (`0xa05eb0`–`0xa06b98`), with `%s/tidal.db` likely under `/mnt/sd_0/.tidal` (inferred).
- UI labels `tidal_login.dlg`, `tidal_qrcode_login`, `tidal_subscription*.dlg` (`0x69b9b0`–`0x69d3bc`); QR code library `libqrencode.so` linked. **observed**.

### 6.2 Qobuz

- Base `http://www.qobuz.com/api.json/0.2` (**plain HTTP**, `0xa487a8`). App ID `575344876` (`0xa487cc`) and MD5 secret `6dc277296c6d6dc5627ff8c1c199f1d7` (`0xa4880c`) hardcoded. **observed**.
- Endpoints: `%s/user/login?app_id=%s` (`0xa48790`), `%s/user/login/v2` (`0xa4944c`), `%s/%s/search?app_id=%s&query=%s&limit=%d&offset=%d` (`0xa48dd4`), `%s/track/getFileUrl?app_id=%s&user_auth_token=%s&request_sig=%s&track_id=%s&format_id=%s&request_ts=%ld` (`0xa48d6c`), signature source string `trackgetFileUrlformat_id%strack_id%s%ld%s` (`0xa48d40`), CRUD for favorites/playlists/albums/artists/catalog. Headers built as `X-App-Id:%s` (`0xa48830`), `X-Qobuz-SessionId:%s` (`0xa4883c`), `X-Qobuz-Token:%s` (`0xa48864`), `X-User-Auth-Token:%s` (`0xa48bf8`), login body `username:%s`, `password:%s`, `device_manufacturer_id:%s` (`0xa487d8`–`0xa487f0`). **observed** strings; request-sign algorithm connection between `trackgetFileUrl...` and MD5 secret is **inferred** from string layout.
- Streaming quality keys: `lossy_streaming`, `lossless_streaming`, `hires_streaming`, `hires_purchases_streaming`, `mobile_streaming`, `offline_streaming` (`0xa49250`–`0xa492c0`). Persistence `/data/qobuz_info` (`0x95e0f4`), `/data/qobuz_search_record` (`0x95b44c`). Qobuz version query references `QOBUZ_VERSION` but SQL string is on `TIDAL_VERSION` table (`0xa49330`), likely copy/paste bug (**observed**). **observed**.

### 6.3 Sony / HiBy online music module

- Base `https://hiby3server.hiby.com/app` (`0xa49460`) and one hardcoded **plain HTTP IP** host `http://121.41.41.64:8080/hiby3server/app/online/getMusicDetailById?email=%s&token=%s&mac=%s&fromchannel=%s&id=%d` (`0xa497c0`).
- Endpoint suffixes (`0xa494a0`–`0xa49990`): `/sony/getSonyVipInfo`, `/online/getAlbumByArtist`, `/online/getTrackList`, `/online/getTrackPlayUrl`, `/online/search`, `/online/getPaidMusics`, `/online/getPaidMusics/v2`, `/online/getDownloadUrl`, `/online/getChannelResourceList`, `/online/getChannelList`, `/user/login/v2`, `/user/logout`, `getMusicDetailById`; query parameter templates include `email`, `token`, `mac`, `fromchannel`, `system`, `device`, `productName`, `sceneChannel`, `version`, `id`, `searchType`, `searchContent`, `pageCount`, `current`, `resourceType` (`0xa494d4`–`0xa49850`). Response helper strings `{"data":"%s","key":"%s"}` (`0xa49484`); code symbols/debug strings `lg_sony_api`, `lg_sony_user_login`, `lg_decode_sony_page_get_json`, `lg_get_sony_not_crypto_paid_music`, `lg_sony_parse_the_cookie_in_playback` (`0x55f6e8`–`0x5608f8`). Persistence `/data/sony_info` (`0x95f808`), `/data/sony_search_record` (`0x95b468`). **observed**, high for strings; request/response crypto details not fully reversed.
- Device identifiers likely fed from `/proc/jz/efuse/efuse_serial_nb` (`0x9b7410`) and `serial_number` (`0x95a080`) (inferred; not proven for each API).

### 6.4 Transport / TLS observations

- `hiby_player` embeds libcurl/OpenSSL strings, e.g. curl cookie docs, `CURLOPT_SSL_VERIFYHOST no longer supports 1 as value!`, OpenSSL verify errors; default CA bundle string `/etc/ssl/certs/ca-certificates.crt` (`0x9bc700`). **observed**.
- Stock rootfs has **no `/etc/ssl` directory / no CA bundle** (`find` over `V22`: only UI certificate theme files; no `.crt`/`.pem` under `/etc` or `/usr/share`). Therefore HTTPS clients (`api.tidal.com`, `auth.tidal.com`, `resources.tidal.com`, `hiby3server.hiby.com`, `otaserver.hiby.com`) either fail verification or have `CURLOPT_SSL_VERIFYPEER/HOST` disabled or use another CA source in `/data` (not present in rootfs). **observed absence; consequence inferred, open question** (would require disassembling `curl_easy_setopt` calls or testing).
- Qobuz (`http://www.qobuz.com/...`), OTA/radio APIs and one Sony endpoint are plain HTTP. **observed**, high.

---

## 7. Radio (Internet radio + inherited FM UI)

- Resource files: `V22/usr/resource/radio.txt` (24,363 B, 1,132 lines; format: optional section header lines and `group, name, url` entries); **198 URLs, 181 `http://`, 17 `https://`**; first section `cnr` with CNR streams (`http://ngcdn001.cnr.cn/live/zgzs/index.m3u8` etc.), then CRI and web stations. `V22/usr/resource/province.txt` (30 province rows, columns `name id tb_name`, e.g. `中央 cnr d_center`). **observed** (files).
- `hiby_player` radio DB / updater (`0x95ae60`–`0x95b3d8`):
  - `/data/radio.db` (`0x92b71c`), `/data/radio.txt` (`0x95ae8c`), `/tmp/radio_md5` (`0x95ae6c`), `md5sum %s > %s` (`0x95ae7c`), `cp /usr/resource/radio.txt %s` (`0x95b2d0`), `z:\province.txt`/`z:\radio.txt` (`0x95b2f0`/`0x95b324`), `..\..\data\res\radio.db` (`0x95b30c`, Windows-style legacy path).
  - Update API `http://ota.hiby.com:8080/hiby_ota/app/radio/getRadioInfo` (`0x95b168`, **plain HTTP**); request/response `name=r3_cn` (`0x95b15c`), JSON field `"r_md5":"` (`0x95ae60`), comparison log `radio md5 = %s, server md5 =%s` (`0x95aeb0`).
  - SQLite schema strings: `create table %s (id INT NOT NULL,province_id INT NOT NULL,name TEXT NOT NULL,url_1 TEXT,url_2 TEXT,url_3 TEXT,PRIMARY KEY(id,province_id))` and variant without `province_id` (`0x95af1c`/`0x95afa8`), `province` table (`0x95b038`), inserts/deletes/selects for sync (`0x95b08c`–`0x95b2bc`), transaction strings `begin_transaction`/`commit_transaction` (`0x95b3b0`/`0x95b3c4`), source file debug `../app/radio/lg_radio_table_op.c` (`0x95aed0`). **observed** strings, high.
  - Playback: stream URLs are HLS `.m3u8`; `hiby_player` has HLS/download/HTTP strings `hls_download_task` (`0x974df0`), `file_hls` (`0x974ec8`, file 0x574ec8), `TransferMode.DLNA.ORG:` (`0x9753a8`), `User-Agent: Mozilla/5.0...` (`0x989c30`), `HiBy Engine ...` (`0x975a18`); playback path uses built-in HLS/HTTP engine (inferred from strings/functions; libcurl statically linked). **observed** strings; playback wiring **inferred**, medium.
  - Hardcoded test URL `http://mtv.sun0769.com/dgrtv1/mp4:tv10/index.m3u8` (`0x95b350`) and `HibyMusicCmd  -i %s -t 1500` (`0x95b334`, exact meaning unresolved; likely an internal command/test hook).
- FM radio UI: strings `%d.%d%dMHz`/`%d.0`/`%d.5` frequency formatting, `headset_insert`, `radio_iv_pre_scan`/`next_scan`, `/data/fm_record` (`0x95ad40`), listview `family fm` (`0x95ad50`–`0x95ae00`). **observed** UI strings. No FM tuner appears in docs/research/hw.md inventory; likely inherited from another HiBy model or driven by an unexamined kernel path -> **open question**, low confidence that FM is functional on R3 Pro.
- Radio has no TLS on most streams and no authentication; station list can be replaced via `getRadioInfo` (plain HTTP) or custom `self` entries in `/data/radio.db` (UI label `radio_label_vg_self` exists). **inferred**.

---

## 8. OTA / update client

All in `hiby_player`; strings cited by vaddr. **observed** unless noted.

- Product identity: `HiBy R3PRO` (`0x92ab30`), `R3PRO` (`0x9320f4`), `r3_cn` (`0x9320fc`), language codes `zh-cn`, `en-us`, `zh-hk`, `ru-ru`, `ko-kr`, `ja-jp`, `de-de`, `it-it`, `es-es`, `pl-pl`, `fr-fr`, `en-th` (`0x9320e4`–`0x93245c`).
- Endpoints:
  - `http://ota.hiby.com:8080/hiby_ota/app/ota/getOtaInfo` (`0x932398`, plain HTTP): update query. Query/body params: `productName=%s&versionNumber=%s&deviceNumber=%s&languageCode=%s` (`0xa04124`) and shorter `productName=%s&deviceNumber=%s&languageCode=%s` (`0xa04164`), `Content-type:application/x-www-form-urlencoded` (`0xa04194`), `OTA_SERVICE: version(%s)` (`0xa04078`), `OTA: uses about %ld of %ld %cB` (`0xa0401c`). Response JSON fields parsed: `md5Code` (`0xa041c4`), `describes`, `fileName`, `isDownVersion`, `packageSize`, `downUrl` (`0xa041f4`–`0xa04200`), `version_decr_list error.` (`0x9323f8`), `info_list error.` (`0x9323e4`), plus `itl` maybe `fileList`/aliases.
  - `http://ota.hiby.com:8080/hiby_ota/app/ota/updateDeviceVersion?productName=HiBy%20R3PRO` (`0x932104`, plain HTTP): reports/checks device version; `OTA_upgradeable = %d` (`0x932218`).
  - `http://ota.hiby.com:8080/hiby_ota/app/disclaimer/getDisclaimer` (`0x9322a0`, plain HTTP; params `productName=%s&languageCode=%s` at `0x932280`).
  - `https://otaserver.hiby.com/app/earphoneSet/getEarphoneSet` (`0x932300`, params `deviceModel=%s&language=%s` at `0x9322e0`; `RS6` string at `0x9322fc` near it, likely model fallback).
  - `/usr/resource/eula/%s` handling (`md5sum /usr/resource/eula/%s > %s`, `z:\eula\%s.eula`, `/usr/resource/eula/status`, `0x93219c`–`0x932208`).
- Download/verify/recovery flow:
  - downloads to `/mnt/sd_0/r3pro.upt` (`0x9323d0`);
  - `md5sum %s > /tmp/download_md5sum.txt` (`0xa07138`), reads `/tmp/download_md5sum.txt` (`0xa07160`), compares parsed `md5sum`=`%s` vs node md5; logs `check download file md5sum ok!` / `fail!` (`0xa071c1`/`0xa071e5`);
  - triggers reboot into recovery with `echo recovery > /proc/jz/reset/reset` (`0x936594`); `echo recovery_all > /data/recovery_all` (`0x936650`) and `echo recovery_data > /data/recovery_all` (`0x936678`) for factory/data reset paths.
  - local update probing strings `v1:\version.txt`, `product:`, `HiBy R3PRO`, `version:`, `info:` (`0x92ab14`–`0x92ab48`) and `firmware_update.ini` (`0x95526c`); likely scans SD/USB for version metadata for local update UI. **observed** strings; exact parser flow inferred.
- Security: OTA and radio update APIs are plain HTTP; recovery accepts MD5/name/date only with no signature (docs/research/verify-b.md) => network MITM/repack risk if attacker can influence `/data` or have victim use an update package; no certificate validation evidence for HTTPS endpoints (see §6.4). **observed** HTTP URLs; risk inferred.

---

## 9. HTTP endpoints and web UI

### 9.1 `cgic_enable` / `cgic_disable` / `cgic_deamon`

- `V22/usr/bin/cgic_enable` (shell): reads `/usr/resource/region`; if exactly `lang=zh-cmn-Hans` copies `pages/index-CN.html`→`/usr/share/web/index.html` and `pages/index-CN.js`→`js/index.js`, else EN; starts `udp_server -p 4399 &> /tmp/udp_state` and `thttpd -C /etc/thttpd.conf &> /tmp/thttpd_state`. **observed**, high.
- `V22/usr/bin/cgic_disable`: kills `udp_server`, `thttpd`, and CGI processes `create.cgi/delete.cgi/download.cgi/list.cgi/move.cgi/upload.cgi`, removes `/tmp/*_state`. **observed**.
- `V22/usr/bin/cgic_deamon`: `if [ $(ps -ef | grep -c thttpd) -eq 1 ]; then cgic_enable; fi` (starts web UI if thttpd not running). **observed**.
- `hiby_player` strings `cgic_enable`, `cgic_disable`, `cgic_deamon` at `0x9368c0`–`0x9368dc`; UI page title `wifi_song`, URL `http://%s:4399` (`0x95a764`/`0x95a7ac`) => WiFi transfer mode starts/stops these scripts (wiring **inferred** from strings; scripts themselves are observed).

### 9.2 `thttpd` (TCP 4399)

- `V22/usr/bin/thttpd` (108,487 B, debug info; version string `thttpd/2.27 19Oct2015` at file offset 0xea04, vaddr `0x40ea04`? wait file offset 0xea04 → vaddr 0x40ea04); no auth modules. **observed**.
- Config `V22/etc/thttpd.conf`:
  `dir=/usr/share/web`, `user=root`, `logfile=/var/log/thttpd.log`, `pidfile=/var/run/thttpd.pid`, `port=4399`, `cgipat=**.cgi`, defaults documented (`chroot` disabled). **observed**.
- Web root `V22/usr/share/web`: `index.html`, `pages/index-EN/CN.html/js`, JS/CSS/bootstrap/jquery, `hostname` file contains `R3PRO`; symlinks `create`, `delete`, `download`, `list`, `move`, `upload` → `cgi-bin/*.cgi`. JS calls AJAX `list`/`create`/`delete`/`move`/`upload`/`download` with `path=` / `oldPath` / `newPath`; roots in UI `/mnt/sd_0/`, `/mnt/`, `/mnt/sd_1/`, `/mnt/udisk_0/`, `/mnt/udisk_1/`. **observed**.
- CGI binaries (`V22/usr/share/web/cgi-bin/{list,create,delete,move,upload,download}.cgi`) are MIPS ELF, unstripped with debug info, link only libc (upload also libpthread); source paths `/home/dgf/project/X1000/platform/tools/cgic` and `/home/dgf/project/asd/...` remain in debug info. Each implements `cgiMain` via cgic 2.x; output `Content-Type: application/json; charset=utf-8`, responses `{"path":...}` / `{"path":...,"name":...,"ctime":...,"size":...}`. **observed**.
  - Path guard: helper functions in each CGI `_roots` list strings (`0x40a470` etc): `/mnt/sd_0/`, `mnt/sd_1/`, `/mnt/udisk_0/`, `mnt/udisk_1/`, `/mnt/` (note missing leading `/` on two entries); `get_root` (`0x409088`), `is_root` (`0x4090f8`), `contain_root` (`0x409008`), `_contains` (`0x408e30`) does an un-normalized check via helper PLT `0x40a5b0` against `_roots` at `0x41b164`; `_get` `0x408ed4` tests `lstat` existence. **observed** functions/strings; missing slash likely makes those roots non-matching/buggy (inferred).
  - Operations: `list.cgi` `opendir` + JSON (`cgiMain` `0x4011b0`); `create.cgi` `mkdir` (`0x...`); `delete.cgi` uses `system_rm` → `escape()` then `rm -rf %s` (`0x4093c4` list.cgi; helper duplicated per CGI); `move.cgi` uses `system_mv` → `escape()` then `mv -f %s %s` (`0x40930c`); `upload.cgi` parses multipart `files[]`, writes file (`single-part`/`multi-part` messages); `download.cgi` serves `Content-Disposition:attachment;filename=%s`, `Content-Length:%lld`, `application/octet-stream`. **observed** strings and helper disasm.
  - `escape()`/`_is_escape` (`0x409230`/`0x409178` in list.cgi): prepends `\` before a subset of shell characters (space, `"`, `#`, `&`, `'`, `(`, `)`, `*`, `;`, `<`, `=`, `>`, `|`); does **not** escape backtick, `$`, `\`, or control chars. Since `system_mv`/`system_rm` call `/bin/sh` via `system()` and the C CGI runs as **root**, a filename/path containing backticks (created via `create`/`upload` under an allowed root, then deleted/moved via web) is a plausible root command injection. **observed code / exploitability inferred, not tested**. Also no authentication/CSRF on any endpoint.
  - Directory access is likely reachable from any host that can reach port 4399 while `cgic_enable` is running (the scripts bind all interfaces; `thttpd.conf` host default documented but not set to loopback). **observed config; reachability inferred**.
- `thttpd` logs to `/var/log/thttpd.log`; CGI logs append to `/var/log/cgic.log` (`0x409170` string in each CGI). **observed**.

### 9.3 `udp_server` discovery broadcast

- `V22/usr/bin/udp_server` (17,265 B, not stripped, debug info; source path `/home/dgf/project/X1000/platform/tools/udp`, `init.c`/`server.c`). Options `-p <PORT>`, `-f <PID file>`, `-h`; default `obj.port` = `0x112f` = **4399**; default pidfile `udp_server.pid` (unless supplied). **observed** (`0x4012b0` usage, main `0x400d48`).
- Reads hostname string via `get_host_name` (`0x400cb0`) from `/usr/share/web/hostname` (`0x4012fc`) with `fscanf("%32s")`, fallback `"HiBy-dirty"` (`0x401320`); version string constant `"1.2"` (`0x4013b4`). **observed**.
- Creates AF_INET/SOCK_DGRAM socket, `SO_REUSEADDR`, binds `0.0.0.0:port`, sets `SO_BROADCAST`, `inet_aton("255.255.255.255")`, then every `sleep(2)` sends `snprintf("{\"deviceName\":\"%s\",\"version\":\"%s\"}", hostname, "1.2")` to `255.255.255.255:port` (`0x401390`, main `0x400d48`). Forks/daemonizes (fork at 0x400f...; pidfile proc check); writes log `/var/log/%s` via `fopen`. **observed**.
- On stock rootfs `hostname` = `R3PRO`, so packet is `{"deviceName":"R3PRO","version":"1.2"}` broadcast UDP 4399. This is discovery for the web file manager (`http://<ip>:4399`), not an HTTP endpoint itself. **observed/inferred**, high.

---

## 10. Other network-adjacent items noticed

- `hiby_player` contains a HiByLink service layer (`hls_*` / `hl_*` symbols/strings): `hl_wifi_server_init`, `hl_wifi_heartbeat_init/deinit/get_status`, `hl_bt_le_server_init`, `hl_bt_br_edr_server_init`, `hls_dev_info_action_*`, `hls_media_list_action_*`, `hls_media_ctrl_action_*`, `hls_sdp_action_*`, `hls_scan_ctrl_action_*`, `transport_*`, plus `/var/run/bt_media_server`, `bt_media` strings (`0x9b764c`). This is likely HiByLink (phone remote) protocol; not reversed here. **observed** symbols/strings.
- `hiby_player` has `uevent`/network link watchers and `eth0` handling: `/sys/devices/platform/jz_mac.0/net/eth0/operstate`, `udhcpc -q -n -T 2 -t 4` (`0x9b7e9c`), `ip ok`/`ip out`, `/sys/class/android_usb`, `cifs_uevent` (`/devices/virtual/cifs_uevent/cifs_uevent`, `0x9b7fc0`) — probably for USB-Ethernet/WiFi dongles or Samba mounts; not fully mapped. **observed** strings.
- `/data/akiss_result.txt`, `/etc/airkiss_random.conf`, `/usr/share/web/hostname`, `/tmp/udp_state`, `/tmp/thttpd_state` are persistent/temp side effects of network features. **observed**.
- No network calls were tested; all connection behaviors and attack possibilities are static inference.

## 11. Open questions / gaps

1. **TLS verification**: CA bundle path string `/etc/ssl/certs/ca-certificates.crt` exists in `hiby_player`, but stock rootfs lacks `/etc/ssl`; whether libcurl verifies peer/host or disables checks, or uses `/data` CA, needs disassembly of `curl_easy_setopt` call sites (not completed). Same for `shairport`/`dmrd` cert use (none).
2. **Tidal `client_id`**: `client_secret` literal found (`0xa047dc`), but no obvious `client_id` literal nearby; likely encoded/constructed or stored in config; needs xref tracing.
3. **sys_server wpa event parsing**: exact `WIFI:STATUS:%s:%s` / `%s:%s:%s` field assembly (SSID/reason) not fully decompiled.
4. **FINDABLE protocol**: exact payload framing and whether BC/CS map to broadcast/responder requires running `0x409538`/`0x4093fc` or byte-level trace; port 12476 and JSON deviceInfo strongly indicated.
5. **DMBD/AirPlay socket file locations**: `dmr_control`/`dmr_streamer` use relative AF_UNIX paths; cwd at launch (likely `/`) not verified on device. Permissions of `/var/run/airplay_*`, `/var/run/sys_*` sockets also unverified.
6. **FM radio**: UI exists (`/data/fm_record`, frequency strings) but no FM tuner hardware identified; whether a hidden kernel driver/tuner is present or UI is dead code is unresolved.
7. **Qobuz/Sony crypto**: Qobuz request signature (`trackgetFileUrl...` + MD5 secret) and Sony response `{"data","key"}` decode (`lg_decode_sony_page_get_json`) were not fully reversed; only string evidence collected.
8. **Web/CGI RCE plausibility**: `escape()` omissions and un-normalized path checks are static; no request was sent and no device was touched. Do not rely on exploitability without controlled test.
9. **`wifi_connect.sh` missing**: `/sbin/airkiss` references it but absent in 2.2 rootfs; whether `/data` or another version supplies it is unverified.
10. **RTSP port default**: `shairport_on.sh` doesn't pass `-p`; default not confirmed from code (no literal "5000" string found; likely compiled default).

---

## 12. Quick address index (observed)

| Binary/file | Key evidence |
|---|---|
| `V22/usr/bin/sys_server` | main `0x4016e0`; listener `0x401fa0`; dispatcher `0x407500`; register `0x407740`; push `0x407700`; `/var/run/sys_server` `0x412030`; `/var/run/sys_client` `0x4120e4`; WIFI table `0x423150`; service handlers 0x402480 (LOG), 0x404280 (WIFI), 0x405420 (BT), 0x406060 (MOUNT), 0x406a60 (USB), 0x407380 (FINDABLE), 0x4080c0 (SHAIRPORT), 0x408cc0 (samba), 0x409260 (DLNA); WIFI worker `0x404160`; AIRKISS `0x403c00`; SSID_CONNECT `0x403240`; IP char blacklist `0x411330`; AirKiss UDP/commands `0x411078`→`0x4111ac`; FINDABLE worker `0x4070c0`, thread `0x406c20`, JSON builder `0x409538`, tokens `0x411fa4`–`0x41200c`; DLNA worker `0x409160`, handlers `0x408e40`/`0x408ea0`/`0x408f00`; SHAIRPORT handlers `0x407ee0`/`0x407f40`; wpa_ctrl path `0x412204` |
| `V22/usr/bin/dmrd` | main `0x401640`; `upnp_device_init` `0x4053dc`; `upnp_renderer_new` `0x405890`; `output_loop` `0x406da8`; `output_play` `0x406b04`; `output_set_uri` `0x406a74`; `output_set_meta` `0x406ab8`; `output_get_volume` `0x406d20`; `client_open` `0x405ff0`; `server_open` `0x406280`; `client_send_msg_noreply` `0x40621c`; sockets `0x409964`/`0x4098c0`; SCPD URLs `0x407818`/`0x407fc8`/`0x40869c`; control URLs `0x407834`/`0x407fe4`/`0x4086bc`; `/data/dlna_uuid` `0x407274`; `/data/dlna_result.txt` `0x407108`/`0x4071f4`/`0x40723c` |
| `V22/sbin/shairport` | `handle_set_parameter_metadata` `0x4043cc`; `metadata_open` `0x408114`; `metadata_write` `0x408394`; `metadata_cover_image` `0x408508`; `audio_ot` init `0x40d490`, play `0x40d620`; `socket_client_open` `0x40d6f0`; `socket_client_send_buf` `0x40d9b8`; meta socket `0x414a90`; audio socket `0x415ac4`; tags `0x414a80`–`0x414b38`; RSA PEM `0x4173d0`–`0x417a3d`; `_raop._tcp` `0x415124`; `only 16-bit samples supported!` `0x4157f4` |
| `V22/usr/bin/hiby_player` | sys_server client strings `0x9b7530`–`0x9b825c`; `http://%s:4399` `0x95a764`; `/mnt/sd_0/r3pro.upt` `0x9323d0`; OTA URLs `0x932104`, `0x9322a0`, `0x932300`, `0x932398`; Tidal base `0xa04954`, secret `0xa047dc`; Qobuz base `0xa487a8`, app_id `0xa487cc`, secret `0xa4880c`; Sony base `0xa49460`, IP URL `0xa497c0`; radio update `0x95b168`, `/data/radio.db` `0x92b71c`; DNS command `0x936484`; cgic scripts `0x9368c0`; `echo recovery > /proc/jz/reset/reset` `0x936594` |
| Configs/scripts | `V22/etc/init.d/S50sys_server`; `V22/sbin/wifi_on.sh`, `wifi_off.sh`, `shairport_on.sh`, `shairport_off.sh`, `airkiss`; `V22/etc/wpa_supplicant_default.conf`; `V22/etc/thttpd.conf`; `V22/usr/bin/cgic_enable`, `cgic_disable`, `cgic_deamon`; `V22/usr/share/web/**`; `V22/usr/resource/radio.txt`, `province.txt`, `hostname`, `region` |

*Report written by p41-network; static inspection only.*
