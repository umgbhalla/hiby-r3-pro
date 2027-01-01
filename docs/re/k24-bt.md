# k24-bt — Broadcom HCI UART, firmware load, BT power/rfkill, userspace init, audio hooks

**Scope:** stock HiBy R3 Pro firmware 2.2 (Saber 2022 kernel, v2.2 rootfs). Static RE only: kernel ELF
`/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`, rootfs
`firmware/firmware/v2.2-mirror-extracted/`, public Saber 2022 UART boot log
`third_party/hw/rockbox/boot_log.txt` (labeled **LOG** below; it is from another Saber 2022 unit, not
this device). No device/adb/USB/hardware was touched.

Tags: **OBS** = observed directly in firmware/static data (or LOG for the boot log); **INF** =
inferred/untested; **CONF** = confidence (high/med/low). Addresses are MIPS32r2 LE virtual addresses
in the reconstructed vmlinux and file offsets/vaddrs in userspace ELF files.

---

## 0. Short version

1. **BT power:** a custom kernel `bt_power` platform driver registers an rfkill device named
   `bluetooth`, type `RFKILL_TYPE_BLUETOOTH` (2). Its platform data supplies a `power_init`
   callback (requests **GPIO82 `bt_reg_on`** as output-low, **GPIO84 `bt_wake_host`** input,
   **GPIO83 `host_wake_bt`** output-high) and a `power_switch` callback driving **GPIO82**.
   Userspace turns BT on/off by writing `1`/`0` to `/sys/class/rfkill/rfkill0/state`
   (`bt_init` / `bt_suspend` / `bt_done`). [OBS, high]
2. **Transport:** kernel BlueZ HCI UART (`hci_uart`) registers tty line discipline **N_HCI=15**,
   name `n_hci`, and three protocols: **H4 (id 0), BCSP (id 1), HCILL (id 4)**. `ttyS0` is
   `jz-uart.0` UART0 at MMIO `0x10030000`, irq 59. [OBS, high]
3. **Firmware load:** `/etc/init.d/S40bt_init` runs `/usr/bin/bt_init &`, which writes rfkill state
   1, gets `bt_addr` from `sa_config bt_addr` (kernel `/dev/sa-config`, from cmdline `bt_mac=`),
   and runs `brcm_patchram_plus --enable_hci --baudrate 3000000 --no2bytes --patchram
   /lib/firmware/BCM4345C5.hcd /dev/ttyS0 --tosleep=50000 --use_baudrate_for_download --enable_lpm
   --bd_addr <mac> &`. [OBS, high]
4. **HCD file:** `lib/firmware/BCM4345C5.hcd` (55,291 B) parses as 241 HCI commands: 240 × opcode
   `0xfc4c` (Write_RAM, including config blobs `BRCMcfgS`/`BRCMcfgD` and embedded string
   `BCM4345C5 Ampak_CL1 UART 37.4 MHz BT 5.0 [Version: 1010.1018]`) + final `0xfc4e` `ff ff ff ff`.
   [OBS, high]
5. **Userspace:** BlueZ `4.101` + `libbluetooth.so.3.13.0`, glibc 2.16. `bt_init` starts dbus,
   patchram, hciconfig/bluetoothd, `bt-agent`, `bt-monitor`, sets name from
   `/usr/resource/bt_name` (`HiBy R3PRO`), powers adapter Off, starts `bt-media`, touches
   `/tmp/bt_init_ok`. `sys_server` implements the UI's `BT:*` text command service. [OBS, high]
6. **Audio routing:** HiBy's `hiby_player` writes `/etc/asound.conf` with an A2DP PCM of ALSA type
   `bluetooth` (`pcm.<MAC_underscored>{ type bluetooth; bdaddr <MAC>; profile a2dp }`). The ALSA
   plugin `libasound_module_pcm_bluetooth.so` talks to `bluetoothd` (`audio/unix.c`) over an
   **abstract Unix socket `\0/org/bluez/audio`** using BlueZ audio IPC (`BT_*` messages +
   SCM_RIGHTS data fd), and encodes SBC/AAC/UAT(HBC) in-process; it dlopens LDAC and the aptX bridge.
   [OBS, high/med]

---

## 1. Kernel power / enable GPIOs and rfkill

### 1.1 Board GPIO labels and wiring

Source: `vmlinux.elf` strings + code, corroborated by LOG lines 204–206.

| Net | GPIO | Direction / boot state | Label string (vaddr) | Evidence |
|---|---|---|---|---|
| BT regulator enable | **82 (0x52)** | output, low initially | `bt_reg_on` @ `0x806137f8` | `power_init` `0x800125cc`: `gpio_request(82,"bt_reg_on")`, `gpio_direction_output(82,0)`; `power_switch` `0x80012520`: `__gpio_set_value(82,1/0)`; LOG 204 `gpio_request GPIO 82 , name bt_reg_on`. |
| BT wake host (BT→SoC?) | **84 (0x54)** | input | `bt_wake_host` @ `0x80613804` | `power_init`: `gpio_request(84,"bt_wake_host")`, `gpio_direction_input(84)`; LOG 205. |
| Host wake BT (SoC→BT?) | **83 (0x53)** | output, high | `host_wake_bt` @ `0x80613814` | `power_init`: `gpio_request(83,"host_wake_bt")`, `gpio_direction_output(83,1)`; LOG 206. |
| WiFi reset (shared AP6256) | 81 (0x51) | output, high | `wifi_reset` @ `0x80613740` | `bcm_ap6212_wlan_init` `0x800122bc`; LOG 270 |
| WiFi OOB IRQ | 80 (0x50) | input/irq | (LOG `oob_irq`) | `get_host_wake_oob` `0x800124ec` requests 0x50; LOG 366 |

Naming caveat: the kernel labels 84 as `bt_wake_host` (input) and 83 as `host_wake_bt` (output);
this is the reverse of some generic AP6256 tables but is what this kernel requests. [OBS, high]

`power_switch` (0x80012520) also gates the shared 32 kHz clock:
- ON (`enable=1`): `rtc32k_enable` (`0x80019810`), `msleep(10)`, GPIO82=1, `msleep(100)`, state=1.
- OFF (`enable=0`): GPIO82=0, `get_ap6212_wlan_power_state()` (`0x800122b0`, reads `0x80752150`),
  and only if WLAN power state is 0 calls `rtc32k_disable` (`0x80019868`), `msleep(100)`, state=0.
- State stored in platform data +4 and global `0x80752160` (`get_ap6212_bt_power_state` 0x80012654).
[C#6] => the 32 kHz clock / AP6256 power domain is shared with WiFi; cutting BT power does not
disable 32 kHz if WiFi is powered. [OBS from code; hardware effect INF, med]

### 1.2 `bt_power` platform driver / device

- Platform device `bt_power` static struct at `0x80698460` (name ptr → `0x80613824`, id `-1`,
  `dev.platform_data` at `0x806984c8` = `0x80698608`). [OBS]
- Platform driver struct at `0x806bb660` (`probe=0x80278444`, `remove=0x802783d0`,
  `name=0x80613824 "bt_power"`), registered by initcall `bt_power_init` `0x806fb9ac`. [OBS]
- Platform data `0x80698608` layout:
  `+0` rfkill pointer (filled by probe), `+4` state, `+8` `power_init` (`0x800125cc`),
  `+0xc` `power_switch` (`0x80012520`), `+0x10` mutex (`0x80698618`, magic `0xdead4ead`). [OBS]
- `bt_power_probe`:
  - `rfkill_alloc("bluetooth", &pdev->dev, 2 /*RFKILL_TYPE_BLUETOOTH*/,
    ops=0x8059b620, data=platform_data)` at `0x80278474`; ops.set_block = `bt_rfkill_set_block`
    (`0x802784e8`) at `0x8059b628` (ops+8; poll/query NULL).
  - `rfkill_register`; on failure `rfkill_destroy`.
  - Tail-calls `platform_data->power_init()` (`lw t9,8(s0); jr t9`), i.e. GPIO requests happen at
    probe/boot. LOG lines 204–206 confirm at 0.764–0.774 s.
  [OBS, high]
- `bt_power_remove` unregisters rfkill and if `platform_data->power_switch` exists calls it with
  `(data, 0)` to power BT off. [OBS]

### 1.3 `/sys/class/rfkill/rfkill0/state` and first-call guard

- This kernel's rfkill core has sysfs `state` show/store:
  - `rfkill_state_show` `0x8054b594` prints 0/1/2.
  - `rfkill_state_store` `0x8054be60`: `capable(CAP_NET_ADMIN=12)`, `kstrtoul`, accepts only 0/1,
    locks `rfkill_mutex`, calls `rfkill_set_block(rfkill, blocked = (val < 1))`, unlock.
    So writing **1 = unblocked = BT on**, writing **0 = blocked = BT off**. [OBS, high]
- `rfkill_set_block` `0x8054b9e4` calls `ops->set_block(data, blocked)` at ops+8 (after optional
  query). For bt_power, `bt_rfkill_set_block(data, blocked)` at `0x802784e8`:
  - If byte `0x806bb6b4` is non-zero: clears it and returns 0 **without** calling `power_switch`.
  - Otherwise tail-calls `power_switch(data, !blocked)` via `data+0xc` (`0x802784f8..0x80278500`).
  [OBS, high]
- `0x806bb6b4` is initialised to **1** in the kernel image. On boot, `rfkill_register`
  (`0x8054c624`) reaches `__rfkill_switch_all` (`0x8054bcd0`, which calls `rfkill_set_block` in its
  loop at `0x8054bd2c`, fastxref also finds it), consuming this one-shot guard before userspace
  runs. Therefore BT stays powered off at boot until `/sys/class/rfkill/rfkill0/state` is written
  `1` by `bt_init`. [OBS code + inference that register path runs first; high]
- `rfkill_register` names devices `rfkill%lu` (`0x80685120`); only the bt_power device is registered
  this early (Bluetooth core registers at boot, WiFi rfkill later via bcmdhd), so
  `/sys/class/rfkill/rfkill0` is the `name=bluetooth` device used by `bt_init`. [OBS/INF, high]

### 1.4 Separately: `bcm_power` (WiFi power manager, not BT rfkill)

`bcm_power_probe` `0x80278080` (driver struct `0x806bb5e0`, name `bcm_power` string `0x8064068c`)
reads platform data `pdev->dev.platform_data` (`a0+0x68`): `+0` GPIO number (requested with label
`bcm_power` at `0x80278100`), `+4/+8` regulator names (one pointer is used with
`regulator_get(..., "wifi_vddio_1v8")` at `0x80278150`), `+0x20` gpio, `+0x1c` regulator,
`+0x24` refcount, mutex name string `&bcm_power->mutex` `0x80640698`. Exports `bcm_power_on`
`0x802781dc` / `bcm_power_down` `0x802782dc`. This is the WiFi/bcmdhd power path, separate from
the BT GPIO82 path; cross-check with k25-wifi. [OBS, med; no static platform device named
`bcm_power` was found (only the driver name pointer), so device creation may be dynamic/board code.]

---

## 2. HCI UART transport and kernel tty/line-discipline

### 2.1 UART hardware and driver

- `ttyS0` = `jz-uart.0` at **MMIO 0x10030000, irq 59, uart0** (LOG line 198). `ttyS2`
  (0x10032000) is console/debug UART (LOG line 91 cmdline `console=ttyS2,115200n8`). [OBS high]
- `/etc/init.d/S40bt_init` → `bt_init` explicitly opens **`/dev/ttyS0`**; `brcm_patchram_plus`
  also contains strings `/dev/ttyS0` (0x40395c) and `/dev/ttyS1` (0x403968), but the shipped init
  script passes `/dev/ttyS0`. [OBS high]

### 2.2 `hci_uart` line discipline (vmlinux)

- `hci_uart_init` `0x806fee50`:
  - logs `"HCI UART driver ver %s"` + `"2.2"` (`bt_info`, strings `0x8066e560`, `0x8066e578`).
  - builds `struct tty_ldisc_ops` at `0x80780888` (name `"n_hci"` `0x8066e57c`, magic `0x5403`,
    ops `hci_uart_tty_open` 0x803a20a0, close 0x803a1fec, read/write/poll/ioctl/receive/wakeup).
  - `tty_register_ldisc(15 /*N_HCI*/, &ops)` at `0x80241e18`.
  - registers protocols by `h4_init` 0x806fef54, `bcsp_init` 0x806fefa8, `ll_init` 0x806feffc
    → `hci_uart_register_proto` 0x803a2174. [OBS high]
- Protocol structs (array indexed by proto id, table base `0x80780870`):
  - `0x806c9e10`: id **0 = H4**, open 0x803a2634, close 0x803a25e4, flush 0x803a25c0,
    recv 0x803a2558, enqueue 0x803a2500, dequeue 0x803a24e0.
  - `0x806c9e30`: id **1 = BCSP**, open 0x803a3124, close 0x803a30d4, ...
  - `0x806c9e50`: id **4 = HCILL**, open 0x803a3de8, close 0x803a3d94, ...
  - LOG 254–257 confirms all three initialized at boot. [OBS high]
- `hci_uart_tty_ioctl` `0x803a1c14`:
  - Handles `HCIUARTSETPROTO` request **0x800455c8** (`_IOW('U',200,int)` MIPS encoding) branch at
    `0x803a1c70/0x803a1c8c`: checks arg `< 6`, looks up proto table `0x80780870[id]`, calls
    proto->open, `hci_alloc_dev` (`0x804a9424`), sets `dev type = 3`, `dev_set_drvdata`, sets
    hdev open/close/flush/send_frame ops, then `hci_register_dev` (`0x804a9770`) → creates `hci0`.
  - `H4` proto id 0 is selected by `brcm_patchram_plus --enable_hci`. [OBS high]
- `hci_uart_tty_receive` 0x803a1ac8 etc implement the tty receive path; tty buffer is attached at
  offset `0x1b0` in tty struct (standard). [OBS]

### 2.3 `brcm_patchram_plus` (userspace, `usr/bin/brcm_patchram_plus`, 19,520 B, stripped)

SHA256 `2c4e9b3437858b78f007d00a7f0f6e8806f47cc36c73bacbedcfb07764b6b0ae`.
Built from Broadcom's brcm_patchram_plus (uses only libc, MIPS32r2 LE).

- **Option table** (ELF longopts at `0x414168`; getopt_long_only called at `0x4016a0`, optstring
  `"d"` at `0x4031dc`; handler table for option indices copied from rodata `0x403a10`):
  | idx | option | has_arg | handler | effect (static) |
  |---|---|---|---|---|
  |0|`--patchram <file>`|1|`0x400f7c`|Requires suffix `.hcd` (strrchr `.` + strcasecmp `"hcd"` at `0x40321c`); opens file O_RDONLY, stores fd at `0x414160`; fatal exit 3/4/5 on errors.|
  |1|`--baudrate <n>`|1|`0x401050`|Matches n against table at `0x4140a0` (pairs decimal baud, termios speed constant; includes 3000000 → `0x100d`); stores speed constant at `0x414294`; on match writes 4-byte baud value into vendor command packet at `0x41414c+6`; otherwise `"Baudrate not supported!"`.|
  |2|`--bd_addr <mac>`|1|`0x400eec`|`sscanf` 6 colon bytes (`%02X:...`) into HCI command at `0x414140+4`; sets flag `0x414290`.|
  |3|`--enable_lpm`|0|`0x400d10`|sets flag `0x41428c`.|
  |4|`--enable_hci`|0|`0x400d38`|sets flag `0x414288`.|
  |5|`--use_baudrate_for_download`|0|`0x400d24`|sets flag `0x414284`.|
  |6|`--scopcm=...`|1|`0x400e08`|`sscanf` 10 ints; sets flag `0x41427c`; writes params into packets at `0x414124+4` and `0x414118+4`.|
  |7|`--i2s=...`|1|`0x400d8c`|`sscanf` 4 ints; sets flag `0x414278`; writes 4 params at `0x414110+4`.|
  |8|`--no2bytes`|0|`0x400d4c`|sets flag `0x414274` (usage text: skips waiting for two-byte confirmation before patchram download).|
  |9|`--tosleep=<us>`|1|`0x400d60`|strtol→ `0x414270`; error if <1 (usage `microseconds`).|
  [OBS high]
- **Fatal/handshake behavior:** main opens default UART `/dev/ttyS0` with `O_RDWR|O_NONBLOCK`
  (0x802), configures raw termios (`tcgetattr`/`cfmakeraw`/`cfsetospeed(B115200)` at 0x4018b8),
  parses options, then re-configures the selected UART. First command after termios is HCI Reset
  `01 03 0c 00` from `0x41415c` (helper `0x401c80`, waits for HCI event with alarm timeout).
  [OBS high]
  - `--enable_hci` action is `0x402f58`: `ioctl(fd, 0x7401, &ldisc=15)` (TIOCSETD/N_HCI), then
    `ioctl(fd, 0x800455c8, 0)` (`HCIUARTSETPROTO`, proto H4=0). On success main enters
    `fwrite("Broadcom firmware initialized.", 1, 31, stderr); sleep(-1)` loop
    (`0x400a90..0x400aa8`) — i.e. process stays alive, which is why `bt_init` starts it with `&`
    and `bt_suspend`/`bt_done` use `killall brcm_patchram_plus`. [OBS high]
  - Vendor command packets embedded in `.data`:
    - `0x414110`: `01 6d fc 04` + 4 params (I2S; `--i2s`, action 0x402d38 writes 8 bytes).
    - `0x414118`: `01 1e fc 05` + 5 params; `0x414124`: `01 1c fc 05` + 5 params (SCO/PCM;
      `--scopcm`; action 0x402978).
    - `0x414130`: `01 27 fc 0c` + 12 params (LPM; action 0x402758 writes 16 bytes).
    - `0x414140`: `01 01 fc 06` + 6-byte BD_ADDR (`--bd_addr`; action 0x402538 writes 10 bytes).
    - `0x41414c`: `01 18 fc 06` + 2 zero bytes + 4-byte baudrate (baudrate setting; action
      0x4022e0 writes 10 bytes; called before download when `--use_baudrate_for_download` and
      baudrate set, and after patchram when baudrate set).
    - `0x414158`: `01 2e fc 00` (used by patchram routine 0x401e9c); `0x41415c`: `01 03 0c 00`
      HCI Reset.
  [OBS high; semantics of vendor opcodes INF]
- **Patchram routine** `0x401e9c` starts by sending the 4-byte packet at `0x414158` and (when
  patchram fd `0x414160 > 0`) processes the HCD file; exact loop over all 241 records not fully
  line-traced (confidence med). The script comment `#--bd_addr 43:29:b1:55:00:01 # --enable_pcm`
  is stale: this binary has no `--enable_pcm` option in its longopt table; `--scopcm`/`--i2s` are
  the real SCO/PCM controls. [OBS]

---

## 3. Firmware files and HCD parsing

### 3.1 Files in stock rootfs 2.2

| File | Size | SHA256 | Role |
|---|---:|---|---|
| `lib/firmware/BCM4345C5.hcd` | 55,291 | `093bd3c261df7809ab30c77ca2d8d7870f5db66622d86d6125a17fd7295f6e55` | Broadcom BT patchram loaded by `brcm_patchram_plus --patchram` |
| `firmware/fw_bcm43456c5_ag.bin` | 612,559 | `7283ecaa38bc022c2ecbb0179216085453c77c1701eaf145e887ca6a611a73a7` | bcmdhd WiFi firmware (kernel strings `/firmware/fw_bcm43456c5_ag.bin`) |
| `firmware/fw_bcm43456c5_ag_apsta.bin` | 612,559 | same as above (duplicate) | WiFi AP/STA firmware |
| `firmware/nvram_ap6256.txt` | 2,874 | `f9667bbd8a708bbc5c1c2368e84f105b6c329da6e133bcaa54956429074cec7b` | AP6256 NVRAM (`sromrev=11`, `devid=0x43ab`, `boardtype=0x6e4`, `macaddr=00:90:4c:c5:12:38`, `btc_mode=1`, `boardflags*`, etc.) |

`BCM4345C5.hcd` is not referenced by kernel; only userspace `bt_init` hardcodes
`/lib/firmware/BCM4345C5.hcd`. [OBS high]

### 3.2 HCD structure (parsed statically)

Format observed: repeating records `[u16 opcode LE][u8 plen][plen payload bytes]`, consumes file
exactly at `0xd7fb`. 241 records:
- 240 × `0xfc4c` (Broadcom Write_RAM): payload = 4-byte LE RAM address + data. Addresses span
  `0x220000` (config block; contains ASCII `BRCMcfgS`, `BRCMcfgD`, and
  `BCM4345C5 Ampak_CL1 UART 37.4 MHz BT 5.0 [Version: 1010.1018]`) then `0xdb354..`, `0xdbbb8..`,
  `0xd0304..`, `0xdaf94..`, etc. Many 255-byte records end at RAM addresses, final data blocks up
  to ~`0xdb285`.
- 1 × `0xfc4e` payload `ff ff ff ff` (final launch/control command). [OBS high]
- The HCD is a complete firmware/config blob for the AP6256 BT controller; the BT controller is
  the same AP6256 SDIO combo (WiFi firmware separate). [OBS/INF]

### 3.3 BT MAC provisioning (`sa_config` / `/dev/sa-config`)

- Kernel `sa_config` platform driver (`drivers/misc/sa_config.c` string at `0x80630e10`; platform
  device `sa-config` at `0x806962f8`, driver name ptr `0x806bb804`; initcall `0x806fba1c`):
  - `sa_config_probe` `0x802790bc` allocates state (`kmem_cache_alloc`), registers misc device
    minor `0xff`, name `"sa-config"`; open/release `0x80279070`/`0x80279024` just refcount.
  - `sa_config_ioctl` `0x802792e8` dispatch; relevant commands:
    - `0xffff0010` → `sn_no` global `0x80779bd0`.
    - **`0xffff0020` → BT MAC** global `0x80779bd8`.
    - `0xffff0030` → WiFi MAC global `0x80779be0`.
  - Kernel `__setup` entries at `0x807294f8`: `wifi_mac=` → `get_wifi_mac_addr_from_cmdline`
    (`0x806fba0c`), `bt_mac=` → `get_bt_mac_addr_from_cmdline` (`0x806fb9fc`), `sn_no=` →
    `get_sn_no_addr_from_cmdline` (`0x806fb9ec`). Each just stores the value string pointer.
  - `0xffff0020` handler (`0x80279414`): if pointer set and `memcmp(ptr,"xxxxxxxxxxxx",12)!=0`
    (placeholder at `0x80640bb4`), uses the cmdline string, formats 12 hex chars as
    `xx:xx:xx:xx:xx:xx` and copies 18 bytes incl NUL to user buffer. If absent/placeholder it
    synthesises from static prefix `"425430"` at `0x806bb8b0` + 6 hex chars from
    `*(u32*)0x8069e240 & 0xffffff` (static image: `0xffff8ad0 & 0xffffff` → `ff8ad0`,
    yielding `42:54:30:ff:8a:d0`; runtime value may be modified elsewhere). [OBS code; fallback
    literal string medium]
  - User tool `usr/bin/sa_config` (`0x400c64` main): `sa_config bt_addr` calls wrapper `0x4008f4`
    → `ioctl(/dev/sa-config, 0xffff0020, buf)`, validates 17-char colon-MAC; if invalid falls back
    to hardcoded `"00:02:5B:00:A5:A5"` at file offset `0x16a4`; prints with newline.
    `wifi_addr` uses `0x400980` ioctl `0xffff0030`; `bt_csr_name` (`0x400be4`) reads
    `/usr/resource/bt_name` and hex-dumps it. [OBS high]
- Public boot log shows kernel cmdline contains `bt_mac=<12 hex>` and `wifi_mac=xxxxxxxxxxxx`
  (LOG line 91; value not repeated here). On a `xxxxxxxxxxxx` value the kernel fallback above
  applies. [OBS]

---

## 4. Userspace init scripts, configuration, control plane

### 4.1 Boot wiring and scripts

- `etc/init.d/S40bt_init`:
  - start: `echo "Starting bluetooth..."; /usr/bin/bt_init &`
  - stop: `/usr/bin/bt_done`
  - exits 0 (`exit $?` after case; `bt_init &` yields 0). [OBS high]
- `usr/bin/bt_init` (1147 B shell script; exact stock file):
  1. `mkdir -p /tmp/dbus /var/lib/dbus`; `dbus-uuidgen > /var/lib/dbus/machine-id`;
     `dbus-daemon --config-file=/etc/dbus-1/system.conf`.
  2. `echo 1 > /sys/class/rfkill/rfkill0/state; sleep 1` (BT power on).
  3. `bt_addr=\`sa_config bt_addr\``.
  4. `brcm_patchram_plus --enable_hci --baudrate 3000000 --no2bytes --patchram
     /lib/firmware/BCM4345C5.hcd /dev/ttyS0 --tosleep=50000 --use_baudrate_for_download
     --enable_lpm --bd_addr $bt_addr &`; `sleep 3`.
  5. `hciconfig hci0 up; sleep 1`.
  6. `bluetoothd` (daemonises; background in boot log); `hciconfig hci0 reset; sleep 1`.
  7. `bt-agent &`, `bt-monitor &`.
  8. if `/usr/resource/bt_name` exists: `bt-adapter --set Powered On`; read name; set adapter Name.
  9. `bt-adapter --set Powered Off` (adapter stays powered off until UI enables it).
  10. `bt-media &`; `touch /tmp/bt_init_ok`.
  [OBS high]
- `usr/bin/bt_done` and `usr/bin/bt_suspend` (identical): `hciconfig hci0 down; killall bt-media
  bluetoothd brcm_patchram_plus; rm /var/run/messagebus.pid; echo 0 >
  /sys/class/rfkill/rfkill0/state; sleep 1; killall dbus-daemon`. Note it does **not** kill
  `bt-agent`/`bt-monitor`. [OBS]
- `usr/bin/bt_resume` is a copy of `bt_init` (also touches `/tmp/bt_init_ok`). [OBS]
- `usr/bin/bt_enable`: `bt-adapter --set Powered On; bt-adapter --set Discoverable On`.
  `usr/bin/bt_disable`: `bt-adapter --set Discoverable Off; bt-adapter --set Powered Off`.
  [OBS]
- `usr/bin/bt_deamon`: checks `ps -fe | grep bluetoothd`; runs `bluetoothd` if absent. [OBS]
- `usr/bin/bt_codec <codec>`: edits `/etc/bluetooth/audio.conf`: ensures a `DefaultCodec=` line
  exists after `MPEG12Sources=` (inserts `DefaultCodec=SBC`) then `sed`s it to codec. Accepts
  `SBC|APTX|AAC|UAT_1200|UAT_900|UAT_600|UAT_TWS|LDAC_HQ|LDAC_SQ|LDAC_MQ|LDAC_ABR`. [OBS high]
- `usr/bin/bt_ldac on|off`: edits `LDACSources=1/0` in `audio.conf`. [OBS]
- `/etc/init.d/rcS` runs S?? in name order; S40bt_init runs before S50sys_server and S92 player.
  LOG 477–480 shows `Starting bluetooth...` then network, sys_server, adb. [OBS high]
- `/etc/inittab`: `::sysinit:/etc/init.d/rcS`; `::respawn:-/bin/sh` (passwordless root console on
  console ttyS2, unrelated but notes system trust model). [OBS]
- `/etc/mdev.conf`: `ttyS[0-9]* root:root 660` (so `/dev/ttyS0` exists before S40); no explicit
  `/dev/sa-config` line (misc device node created by mdev/hotplug or default). [OBS]

### 4.2 Configuration files

- `/etc/bluetooth/main.conf`: `DisablePlugins=network,thermometer,alert,time,proximity,storage,
  service,hciops,adaptername,formfactor,deviceinfo`; `Name = HibyPlayer-888888` (overridden by
  bt_init from `/usr/resource/bt_name` = `HiBy R3PRO`); `Class=0x2C043C`;
  `DiscoverableTimeout=0`, `PairableTimeout=0`, `PageTimeout=8192`, `InitiallyPowered=true`,
  `RememberPowered=false`, `EnableGatt=true`, `AutoConnectTimeout=60`, etc. [OBS]
- `/etc/bluetooth/audio.conf`: `Enable=Socket,Source,Sink,Media,Control,Headset,Gateway`;
  `Disable=Gateway`; `SCORouting=PCM`; `[Headset] HFP=true HSP=true MaxConnected=1
  FastConnectable=false`; `[A2DP] SBCSources=1, LDACSources=1, LDACSinks=1, APTXSources=1,
  AACSources=1, AACSinks=1, UATSources=1, UATSinks=1, UAT_TWS_Sources=1, MPEG12Sources=0`.
  No `DefaultCodec=` by default; `bt_codec` adds it on first call. [OBS]
- `/etc/bluetooth/serial.conf`: proxy `HL` UUID `00002902-...` address `/org/bluez/hl_br_edr`;
  proxy `UAT` UUID `00000000-deca-fade-deca-deafdecacaee` address `/org/bluez/uat`. [OBS]
- `/etc/bluetooth/input.conf`, `network.conf`, `proximity.conf` stock BlueZ (proximity pathloss
  disabled). [OBS]
- `/usr/resource/bt_name` = `HiBy R3PRO` (10 bytes, no newline). [OBS]
- `/etc/asound.conf` in stock image contains only `# device for bluetooth ` (trailing spaces);
  overwritten at runtime by hiby_player for A2DP (see §5). [OBS]
- `/etc/dbus-1/system.d/bluetooth.conf`: root may own/send `org.bluez`; interfaces Agent,
  HandsfreeAgent, MediaEndpoint, MediaPlayer, Watcher, ThermometerWatcher allowed; default deny.
  `system.conf` contains developer path `/home2/yjma/Bluez/...` as servicehelper (stale, unused
  unless a service activation is requested). [OBS]
- Binary versions: `usr/sbin/bluetoothd` BlueZ **4.101**, stripped? file says with debug_info, not
  stripped (sha256 `84328361...`; `.dynstr` contains `4.101`, `BlueZ`); `usr/lib/libbluetooth.so`
  3.13.0; rootfs glibc `lib/libc-2.16.so` (GNU C Library Ingenic 2015.02 2.16). [OBS]

### 4.3 `sys_server` BT command service and `system_if` (UI ↔ sys_server)

- `sys_server` (86,820 B, stripped) listens on Unix path **`/var/run/sys_server`** (string `0x412030`;
  `open_server` at `0x401fa0` creates AF_UNIX socket, bind, listen; accept/recv/send loop `0x407500`;
  `main` at? entry `0x4017a0`, request loop at `0x407500`). It reads request strings, dispatches
  through a registered handler list (`cmd:%s has register` string `0x4120f8`), and sends a result
  to the accepted fd; handlers also push async status text to **`/var/run/sys_client`** using
  helper `0x407700` → `0x4023a0` (client connect/send/recv to `/var/run/sys_client`, debug log
  prefix `client` at `0x4109c0`). [OBS high]
- `hiby_player` (7,236,200 B) initializes a **server on `/var/run/sys_client`** in `0x6fd4e0`
  (log `(SYS:D) Libsystem Build ...`; `0x6fcec0` open server, thread `0x6fd300` handles messages),
  and sends commands to `/var/run/sys_server` via `0x6fd460` (format at `0x6fcde0`). So UI →
  `/var/run/sys_server` (commands); sys_server → `/var/run/sys_client` (async replies/events).
  Boot log shows `system_if_bluetooth_turn_on`, then `system_msg_init: BT:ON:OK`. [OBS high]
- Implemented BT commands (handler addresses in `sys_server`; strings with `BT:`):
  - `BT:ON` (`0x405580`): waits up to 10 × sleep(1) for `/tmp/bt_init_ok`; if not ready sends
    `BT:ON:WAITINIT`. Else checks state global `0x423240`; if it is `2`, runs
    `/usr/bin/bt_deamon` and `/usr/bin/bt_enable`; refreshes `/data/bt_list.txt`
    (`/usr/bin/bt-device -l -p /data/bt_list.txt`), `/data/bt_adapter_info.txt`
    (`bt-adapter -i > /data/bt_adapter_info.txt`, parses `Address:`), runs `cat
    /data/lib/bluetooth/<...>/lastused > /data/lastused.txt`, then sends `BT:ON:OK` / `BT:ON:FAIL`.
    [OBS; exact branch order partially traced]
  - `BT:OFF`: runs `/usr/bin/bt_disable` (adapter Powered/Discoverable off; does **not** cut
    rfkill power or stop bluetoothd). [OBS]
  - `BT:DISCOVER`: `bt-adapter --set "Discoverable" "On"`; `BT:NONDISCOVER`: Off.
  - `BT:SCAN`: `bt-adapter --set DiscoverType BR_EDR` (and alternate `BR_EDR_LE` string),
    `bt-adapter -d -p /data/bt_scan.txt`; `BT:CANCEL_SCAN`: `bt-adapter -s`.
  - `BT:CONNECT:<mac>`: `/usr/bin/bt-connect -c <mac>`; `BT:DISCONNECT:<mac>`:
    `/usr/bin/bt-connect -d <mac>` with retry loop; `BT:PAIR:<mac>`: `bt-device -c <mac>` then
    list refresh; `BT:UNPAIR:<mac>`: `bt-device -d <mac>` then `bt-device -r <mac>`; `BT:LIST`:
    `bt-device -l -p /data/bt_list.txt`; `BT:STATUS:<mac>`: `bt-device -i <mac> >
    /data/bt_status.txt`; `BT:CONTROL:<mac> <op>`: `bt-control -d <mac> -o <op>`; `BT:SETNAME:
    <name>`: `bt-adapter --set "Name" "<name>"`. [OBS high; all strings at `0x4113xx..0x411a9c`]
  - **`BT:CODEC:<mac> <codec>`** (`0x404400`): parses args, builds and runs
    `/usr/bin/bt-codec %s` (note **hyphen**; shipped script is `/usr/bin/bt_codec` **underscore**),
    then `/usr/bin/bt-connect -d %s`, then `/usr/bin/bt-connect -c %s`, then sends
    `BT:CODEC:OK`. The hyphen path does not exist in stock rootfs → `system()` returns 127; likely
    a stock inconsistency (the script `bt_codec` is called correctly by hiby_player, see §4.4).
    [OBS string/path; functional failure INF, high]
- `hiby_player` `system_if_*` wrappers send commands via `0x6fd460`:
  `BT:ON` (`0x6fd860`), `BT:OFF` (`0x6fd8a0`), `BT:SCAN`, `BT:CONNECT`, `BT:PAIR`, `BT:UNPAIR`,
  `BT:DISCONNECT`, `BT:LIST`, `BT:CHANGE`, `BT:CODEC`, `BT:INIT_FAIL`, `BT:CONTROL:%s %s`,
  `BT:SETNAME:%s`; `system_if_bluetooth_turn_on`/`off` at `0x46a590`/`0x46a5e0`;
  `hiby_player` strings `BT:CODEC %s%s%s`, `BLUETOOTH_*_MSG` for handler dispatch. [OBS high]
- `/usr/bin/bt_codec %s` is invoked directly by hiby_player at `0x6fdd60` (format string at
  `0x9b7774`; system at `0xa6fb90`); hiby_player also calls bare command `bt_aptx on/off` at
  `0x46aac4`/`0x46aaa8` (no `bt_aptx` binary exists in stock rootfs; legacy/no-op, INF). [OBS]
- `bt-media` (13,383 B, imports `libbt-tools.so`): registers BlueZ media player profile
  (`media_register_player`) over D-Bus and listens on `/var/run/bt_media_server` (string in
  `bt-media`, import `server_open`); handles `TrackChanged ...` / `PropertyChanged ...` text lines
  and calls `mediaplayer_track_changed` / `mediaplayer_property_changed`; started by `bt_init`
  and killed by `bt_done`. [OBS high for role; exact IPC direction INF]
- `bt-agent`: bluez-tools agent on D-Bus org.bluez.Agent; capabilities strings `DisplayOnly`,
  `DisplayYesNo` (default), `KeyboardOnly`, `KeyboardDisplay`, `NoInputNoOutput`; started without
  args by bt_init → default `DisplayYesNo`. [OBS]
- `bt-monitor`: D-Bus monitor/notifier (`client_send_msg_2client`, adapter/device/audio
  properties). The LOG lines after bluetoothd start (`Agent registered`, `Name: ... -> HiBy R3PRO`,
  `Powered: 1 -> 0`, `Powered: 0 -> 1`, `uuids:...`) are emitted by the `bt-*` helper suite
  (`bt-agent`/`bt-adapter`/`bt-monitor`), not individually attributed here. [OBS/INF med]
- `bt-adapter`, `bt-connect`, `bt-control`, `bt-device` are bluez-tools-style D-Bus CLIs from
  `libbt-tools.so` (`bt-adapter` also has `/var/run/bt_adapter_server`; `bt-connect` supports
  AudioSink/AudioSource/input/headset/gateway connect/disconnect; `bt-control` play/pause/volume
  ops). [OBS]

### 4.4 `hiby_player` BT side (summary)

- `hiby_player` links no direct BlueZ lib; it drives BT through `sys_server` text RPC and
  `bt-*` helper CLIs, plus `/var/run/bt_media_server` for metadata/AVRCP.
- Sleep/wake strings `/usr/bin/bt_suspend` (xref `0x46bcc0`), `/usr/bin/bt_resume` (`0x46bdac`)
  show player calls those scripts directly for suspend/resume (suspend cuts rfkill/daemon; resume
  re-runs full bt_init incl patchram). [OBS]
- HiByLink/SPP service hooks in hiby_player strings: `/org/bluez/hl_br_edr`, `/org/bluez/hl_le`,
  `/org/bluez/uat`, `[UAT_SPP] bt_uat_spp_sink_init`, `hl_bt_le_server_init`,
  `hl_bt_br_edr_server_init`; matches serial.conf proxy addresses. [OBS]

---

## 5. Audio routing hooks (A2DP PCM, codecs, SCO)

### 5.1 Runtime `/etc/asound.conf` generated by `hiby_player`

Function `0x46a620` (called with MAC string and a mode flag):
1. Reads existing `/etc/asound.conf` (`0x935f48`) and searches for the MAC (log `mac = %s`).
2. Normalises MAC by replacing `:` with `_` (`0x46a6dc..0x46a6f8`, hex `0x3a`→`0x5f`).
3. If no matching config, rewrites `/etc/asound.conf` with format string `0x935f68`
   (`pcm.%s{\ntype bluetooth\nbdaddr %s\nprofile a2dp\n}\n`) using normalised MAC for `%s` and
   colon MAC for bdaddr, then `system("touch /usr/share/alsa/alsa.conf")` (`0x935f9c`). [OBS high]
   Example shape (address values are placeholders):
   ```
   pcm.AA_BB_CC_DD_EE_FF{
   type bluetooth
   bdaddr AA:BB:CC:DD:EE:FF
   profile a2dp
   }
   ```
4. Calls `0x706a00` when mode flag nonzero (logs `bt sink`, sets `bt_sink_source_name`) or
   `0x70f820` when zero (normal A2DP path). [OBS from strings/logic; branch semantics INF med]

This is the routing hook that makes HiBy's ALSA plugin instantiate a PCM per remote BT device.
`/etc/asound.conf` in stock image is only a comment; the file is written inside UBIFS rootfs at
runtime. [OBS]

### 5.2 ALSA plugin `usr/lib/alsa-lib/libasound_module_pcm_bluetooth.so`

- 1,074,008 B, stripped; deps `libasound.so.2, libm, libglib-2.0, libpthread, libdl, librt, libc`;
  contains build strings `audio/pcm_bluetooth.c`, `Nov 28 2021 18:52:13`. Exports
  `_snd_pcm_bluetooth_open` (`0x1bec4`), `bt_audio_service_open` (`0x1c730`),
  `bt_audio_service_close` (`0x1c8a0`), `bt_audio_service_get_data_fd` (`0x1c8b8`), etc. [OBS]
- The plugin is the ALSA `bluetooth` PCM backend (type `bluetooth` in asound.conf). It parses
  config keys (`device`, `bdaddr`, `profile`, `rate`, `mode`, SBC params...) and
  `/etc/bluetooth/audio.conf` via GLib GKeyFile: codec names `SBC, APTX, AAC, LDAC, LDAC_HQ/SQ/MQ/ABR,
  UAT/UAT_1200/900/600/UAT_TWS`, and keys `APTXSources, APTXSinks, LDACSources, LDACSinks,
  UATSources, UATSinks, UAT_TWS_Sources/Sinks, AACSinks, AACSources, DefaultCodec`. [OBS high]
- **Audio IPC to bluetoothd:** `bt_audio_service_open` copies a static `sockaddr_un` template at
  file offset/vaddr **`0xcf160`** (bytes: `01 00 00 "/org/bluez/audio"` = abstract socket
  `"\0/org/bluez/audio"`), creates a Unix socket and connects. It exchanges IPC messages named
  `BT_GET_CAPABILITIES, BT_OPEN, BT_SET_CONFIGURATION, BT_NEW_STREAM, BT_START_STREAM,
  BT_STOP_STREAM, BT_CLOSE, BT_CONTROL, BT_DELAY_REPORT, BT_RECONFIGURATION` (+ REQUEST/RESPONSE/
  INDICATION/ERROR), obtains the stream data fd with `bt_audio_service_get_data_fd` (recvmsg +
  SCM_RIGHTS, `0x1c8b8`), and runs playback/capture threads (`playback_hw_thread`,
  `bluetooth_hsp_read`, etc.). [OBS high]
- **Codec implementation:** plugin statically contains SBC (`sbc_encode` 0x21ccc etc), FDK AAC
  (`aac_encode` 0x200ac, FDK-AAC symbols), and the `hbc_*` codec used for **UAT** modes
  (`hbc_encode` 0x1d1a8, `hbc_decoder_*`, tables; strings `UAT_1200/900/600/TWS`). It `dlopen`s:
  - `/usr/lib/libldacBT.so` and `/usr/lib/libldacBT_abr.so` for LDAC (symbols `ldacBT_get_handle`,
    `ldacBT_encode`, `A2DP_VendorLoadEncoderLdac`, ...; both files exist).
  - `/usr/lib/libbt-aptx-bridge.so` for aptX encoder; **that bridge's DT_NEEDED includes
    `libavm.so`** and strings include `libbt-aptx.so`; neither `libavm.so` nor `libbt-aptx.so`
    exists anywhere in the stock rootfs image (`find`). So aptX encode likely fails to load in
    stock 2.2 unless supplied later from `/data` or another image. [OBS deps; functional effect
    INF high].
- `usr/lib/alsa-lib/libasound_module_ctl_bluetooth.so` is the matching BlueZ control plugin; it
  imports the same `bt_audio_service_*` IPC and HCI helpers (used for mixer/control). [OBS med]
- `libbt-aptx-bridge.so` (5,572 B) exports aptX encoder wrappers (`aptxbtenc_*`) and depends on
  `libavm.so`, `libstdc++`, `libm`, `libc`; constants `1.0.1.0`, `ARMV6L-000` (upstream CSR aptX
  encoder binary). [OBS]
- `libldacBT.so` 72,092 B (exports `ldacBT_*`, links libc only); `libldacBT_abr.so` 7,363 B;
  `libldacBT_enc.so` 71,134 B with debug info (not directly referenced by plugin strings). [OBS]

### 5.3 `bluetoothd` audio plugin side (`audio/*`)

- `usr/sbin/bluetoothd` BlueZ 4.101 with debug/source names `audio/a2dp.c, avdtp.c, avrcp.c,
  media.c, unix.c, ipc.c, transport.c, control.c, headset.c, gateway.c, source.c, sink.c,
  telephony.c, manager.c` and legacy helper `audio-device.c`. [OBS]
- `audio/unix.c` `unix_init` (`0x39f1c`): copies `sockaddr_un` template at **`0xa82f4`**
  (abstract `"\0/org/bluez/audio"`), socket/bind/listen; non-blocking; message handlers
  `unix_ipc_sendmsg` (`0x35a5c`), `unix_start_ind`, `unix_suspend_ind`, `unix_reconfigure_ind`,
  `unix_delay_report`, `unix_ipc_error`; connects the ALSA plugin to AVDTP/A2DP transport. [OBS
  high]
- `audio/a2dp.c`: custom codec negotiation support flags `a2dp_aptx_support`,
  `a2dp_ldac_support`, `a2dp_uat_support`, `a2dp_uat_tws_support` (locals/bss `0xce7a0..`),
  `a2dp_append_codec`, `a2dp_config`, `a2dp_select_capabilities`, `print_ldac/print_aptx/print_sbc`
  and log strings "Append APTX/LDAC/UAT/UAT TWS", "Select ...", `DefaultCodec` etc. It negotiates
  SBC/AAC/aptX/LDAC/UAT SDP/A2DP capabilities with the remote headset, then passes stream data to
  the plugin over the IPC fd. [OBS high]
- `audio.conf` `SCORouting=PCM` is read by BlueZ headset/gateway code; however `bt_init` does not
  pass `--enable_pcm` (and this `brcm_patchram_plus` has no such option; no `--scopcm`/`--i2s`
  either). Thus the controller's SCO PCM/I2S vendor configuration packet (0xfc1e/0xfc1c/0xfc27)
  is not sent; HFP/SCO is unlikely to be routed to the HiBy DAC path with stock settings. [INF,
  med; HCI SCO transport may still work independently]
- `bluetoothd` also loads `main.conf` `DisablePlugins` list including `hciops`; adapters are
  driven via built-in mgmt/HCI path (BlueZ 4.101 plugins present for mgmtops/hciops; hciops
  disabled). `bt-init` sequence runs `hciconfig hci0 up` then `bluetoothd` then `hciconfig hci0
  reset`; LOG shows HCI Reset (ogf 0x08 ocf 0x0003/etc), name set, Powered changes. [OBS/INF]
- `libasound_module_pcm_bluetooth.so` also imports `bt_audio_service_open` and contains
  `/var/run/sys_client` plus client logging helpers (`client_open` 0x1caa0, `client_send_msg`
  0x1cc50, `BT:CODEC %s %s %s`); likely used to report codec/status to the HiBy daemon over the
  shared `/var/run/sys_client` mechanism, not for audio data. [OBS string/xref absent by PIC;
  role INF med]
- AVRCP/metadata: `bt-media` uses `libbt-tools.so` media API to register an `org.bluez.MediaPlayer`
  on D-Bus; `hiby_player` talks to `/var/run/bt_media_server` with `TrackChanged`/`PropertyChanged`
  lines; `bt-media` calls `mediaplayer_track_changed` / `mediaplayer_property_changed`; `bt-control`
  gives play/pause/volume commands to `org.bluez.MediaControl`. [OBS strings/imports; exact
  message framing INF med]

---

## 6. Boot-log corroboration (public Saber 2022 LOG)

From `third_party/hw/rockbox/boot_log.txt` (another unit; not the device under test):

- Line 91: kernel cmdline includes `sn_no=... bt_mac=<12 hex> wifi_mac=xxxxxxxxxxxx rw`.
- Lines 198, 254–257: `jz-uart.0: ttyS0 at MMIO 0x10030000 (irq = 59) is a uart0`;
  `Bluetooth: HCI UART driver ver 2.2`; `HCI H4 protocol initialized`; `HCI BCSP protocol
  initialized`; `HCI HCILL protocol initialized`.
- Lines 204–206: GPIO82 `bt_reg_on`, GPIO84 `bt_wake_host`, GPIO83 `host_wake_bt` requested at
  ~0.76 s, matching `bt_power` probe + `power_init`.
- Lines 477–480: `Starting bluetooth...`, network, sys_server, adb — script order.
- After ~9.5 s: `system_if_bluetooth_turn_on`, `system_msg_init: BT:ON:OK`, HCI commands/events,
  `Agent registered`, adapter name `Name: BCM43456 37.4MHz Raspberry Pi BT5.0 [Version:
  1052.1108] -> HiBy R3PRO` (bt_init sets `/usr/resource/bt_name`), `Powered: 1 -> 0` (bt_init
  power-off), `Powered: 0 -> 1`, `Discoverable: 1 -> 1` (sys_server BT:ON), `uuids:...` (including
  HiByLink `0000eb04-d102-11e1-9b23-00025b00a5a5` etc), `bluetoothd` pid, and a failed A2DP
  connect (`org.bluez.Error.Failed: Stream setup failed`). [OBS on LOG unit]
- Note: HCD file in this rootfs embeds `... BT 5.0 [Version: 1010.1018]`, while LOG's default
  local name says `[Version: 1052.1108]` — likely a different BT firmware build between the log
  unit's build date and this rootfs; not resolved statically. [OBS discrepancy]

---

## 7. Open questions / follow-ups

1. **On-device verification** of BT power polarity/timing (GPIO82 high = on), rfkill state path,
   and whether the initial guard `0x806bb6b4` is indeed consumed by `rfkill_register` before
   `bt_init`: static trace is strong, but no hardware test was permitted.
2. **`sa_config` fallback provenance**: `*(u32*)0x8069e240` (`0xffff8ad0`) may be a runtime-written
   variable (many kernel code references); static fallback computes `42:54:30:ff:8a:d0`, whereas
   user tool fallback is `00:02:5B:00:A5:A5`. Actual value when cmdline is `xxxxxxxxxxxx` unknown.
   Also whether `/dev/sa-config` exists via mdev misc-node rules.
3. **`brcm_patchram_plus` patchram loop details**: exact HCI command framing/ack handling, how
   `--no2bytes`/`--tosleep` are applied, and whether `0x414158`/0xfc2e/0xfc4e correspond to
   Broadcom Enable_LPM/Launch_RAM; HCD semantics inferred from Broadcom conventions.
4. **`bt_power`/`bcm_power` device registration**: `bcm_power` platform device was not found as a
   static name pointer; whether it binds at all or whether `bcm_power_on/down` are called directly
   by bcmdhd needs k25-wifi cross-check. Shared 32 kHz/rtc32k gating coupling with WiFi should be
   tested only on hardware.
5. **aptX availability**: `libbt-aptx-bridge.so` requires missing `libavm.so` (and references
   `libbt-aptx.so`), neither in rootfs; check whether these exist under `/data` or are genuinely
   dead in stock 2.2. The plugin also has built-in aptX decoder (`aptxbtdec_decodestereo`), so
   sink/decoder vs source/encoder may differ.
6. **`sys_server` `BT:CODEC` hyphen bug** (`/usr/bin/bt-codec` vs `/usr/bin/bt_codec`) and
   `hiby_player` bare `bt_aptx` commands (no binary): confirm no runtime files supply them.
7. **SCO/HFP path**: `SCORouting=PCM` in `audio.conf` but no `--scopcm`/`--i2s` passed by
   `bt_init`; whether HFP audio works over HCI SCO or is simply unused/unrouted on R3 Pro.
8. **Exact `sys_server` BT:ON state machine / persistent files** partially traced; verify fields
   `/data/bt_list.txt`, `/data/bt_adapter_info.txt`, `/data/lastused.txt` with a device log.
9. **BlueZ audio IPC numeric message IDs and `libasound_module_pcm_bluetooth` `/var/run/sys_client`
   use**: function names enumerated from strings; codec behavior in the sink direction and the
   plugin-to-HiBy status channel were not fully reversed.
10. **BT wake lines GPIO83/84**: kernel initializes them (`host_wake_bt` output high,
    `bt_wake_host` input) but no kernel Bluetooth power-management driver using these lines was
    found in this kernel; whether LPM uses them or only controller UART LPM (`--enable_lpm`) is
    unresolved.

---

## 8. Key file inventory / hashes

```
lib/firmware/BCM4345C5.hcd        093bd3c261df7809ab30c77ca2d8d7870f5db66622d86d6125a17fd7295f6e55  55291
firmware/fw_bcm43456c5_ag.bin    7283ecaa38bc022c2ecbb0179216085453c77c1701eaf145e887ca6a611a73a7  612559
firmware/fw_bcm43456c5_ag_apsta.bin same as above                                                  612559
firmware/nvram_ap6256.txt        f9667bbd8a708bbc5c1c2368e84f105b6c329da6e133bcaa54956429074cec7b    2874
usr/bin/brcm_patchram_plus       2c4e9b3437858b78f007d00a7f0f6e8806f47cc36c73bacbedcfb07764b6b0ae   19520
usr/bin/sa_config                63e714ed033bcaa81c7e37186be9b642dc07d45507d3c1fb2f67bffbeba7a560    8192
usr/sbin/bluetoothd              843283616f619b477159daa9ef509c144f9a47593a645e6dfce73fe909151d2b  1018052
usr/lib/alsa-lib/libasound_module_pcm_bluetooth.so bf7a61d876aa9d69a420fd83c0d775fd92715f6af616615df62ad69556264f26 1074008
usr/lib/alsa-lib/libasound_module_ctl_bluetooth.so d32c7f86dbebb7bc0e1fac4085b7a222afd6403dba4fb464443c2f97ed07743d 107388
usr/lib/libbt-tools.so           1f94e912d639a242cfa2556e97c0800b7d93a6a81a21eaff0339307d2de4b573  218332
usr/lib/libbt-aptx-bridge.so     055024bb843165fe091a35ca4418f5774dadd2546aadbeab934f5c83328ab1c7    5572
usr/lib/libldacBT.so             e38a5a2ea3f282d5c18f6b15109b3556be6dfeeb81d54adef9f8b0ced59b2951   72092
etc/init.d/S40bt_init            b4ada2885cf1773ecefe0a4eaaf3600b8a12abc90b9e9fd5e53b7260504885fe
usr/bin/bt_init                  f1ea4b7a3b72a9e1b2c2974e829819957a2fac8264685875950d384ac66b04a8
```

Scratch artifacts (outside repo): `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/k24-bt/`.
