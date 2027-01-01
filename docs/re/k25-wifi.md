# k25-wifi — WiFi path: bcmdhd / AP6256 SDIO (static RE)

Role: `k25-wifi`. Date: 2027-01-01. Static inspection only; no firmware or binaries
were executed, and no device/adb/USB/network was used.

Conventions and inputs
- `KRN` = `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`
  (reconstructed stock 2.2 kernel ELF, not stripped, Feb 7 2023 build).
- `V22` = `firmware/firmware/v2.2-mirror-extracted/` (stock 2.2 rootfs).
- `V12` = `firmware/firmware/v1.2-extracted/` (older rootfs for comparison).
- `LOG` = `third_party/hw/rockbox/boot_log.txt` (Saber 2022 boot log). **Caveat:**
  this log's kernel says `#1 PREEMPT Fri Jan 13 16:07:48 CST 2023` and its bcmdhd
  says `Compiled in drivers/net/wireless/bcmdhd on Jan 13 2023 at 16:07:39`
  (LOG lines 72, 364-406), while stock 2.2 `KRN` says bcmdhd was compiled
  `Feb 7 2023 at 14:16:59` (`0x8059eb95`). `b48-init` also found the log's rootfs
  is not the stock 2.2 rootfs. Treat LOG as behavioural evidence from a nearby
  HiBy build, not as exact stock 2.2. All kernel addresses below are from `KRN`.
- `MTD0` = `dumps/2027-01-01-stock/mtd0-uboot.bin`; `MTD4` / `MTD5` = rootfs/data
  dumps. `MTD5` was only searched for filenames, never opened for credentials.
- Labels: **observed** = read directly in the artifact; **inferred** = static
  consequence not run on hardware. Confidence is high/medium/low.
- Userspace WiFi/sys_server protocol is already mapped in
  `docs/re/p41-network.md`; this report focuses on the kernel/SDIO/GPIO/firmware/
  nvram/module-parameter path and only summarises the init/wpa hooks.

## 1. Bottom line

- WiFi/BT is an **AP6256 (BCM43456, chip id 0x4345 rev 9 pkg 2)** on **mmc1**:
  jzmmc platform device 0x8069bb48, memory `0x13460000..0x13460fff`, IRQ **44**,
  max clock 48 MHz (`0x80698210`; LOG 386-394). `bcmdhd` is built in, no `.ko`.
- `mmc1` platform data has one callback, `bcm_ap6212_wlan_init` (`0x800122bc`),
  invoked by `jzmmc_probe`. It claims **GPIO81** as `wifi_reset` (active-low reset
  pulse is driven by `bcm_wlan_power_on`).
- Out-of-band SDIO IRQ is **GPIO80** (`get_host_wake_oob`, `0x800124ec`):
  gpio_request(80,"oob_irq"), input, `__gpio_to_irq(80)` = **152**, flags
  **0x414** (`bcm_wlan_get_oob_irq_flags`, `0x8030873c`; LOG 366-368).
- WiFi power (`bcm_wlan_power_on/off`, `0x8001234c`/`0x80012454`) gates the shared
  **GPIO58 / rtc32k** clock (refcounted, also used by BT) and pulses GPIO81.
  A separate `bcmdhd_wlan` platform device carries an `IORESOURCE_IRQ` resource
  start/end 80, name `bcmdhd_wlan_irq`, flags 0x414 (`0x80698438`).
- Firmware/NVRAM defaults are hard-coded paths:
  `/firmware/fw_bcm43456c5_ag.bin` (`0x8064cc18`) and
  `/firmware/nvram_ap6256.txt` (`0x8064cc38`). `config_path` is derived from the
  nvram path as `/firmware/config.txt` (LOG 397) and is absent in stock V22.
- The sysfs module parameters `/sys/module/bcmdhd/parameters/firmware_path` and
  `nvram_path` are writable (`perm 0660`), default empty, and are only written
  by `wifi_on.sh` if an optional chip-patch file exists. Stock V22 has no
  `nvram_patch.txt`, `fw_patch.txt` or `config.txt`, so defaults are used.
- Userspace: no boot script starts WiFi. `S50sys_server` starts `sys_server`;
  the player sends `WIFI:ON` to `/var/run/sys_server`; `sys_server` runs
  `/sbin/wifi_on.sh` -> `ifconfig wlan0 up`, `wpa_supplicant -Dnl80211` v2.3,
  `udhcpc`; `wifi_off.sh` is the reverse.
- U-Boot bootargs carry `wifi_mac=`; kernel `__setup` stores it, and a misc device
  `/dev/sa-config` exposes it via ioctl `0xffff0030` to `sa_config wifi_addr`.
  `/firmware/wifimac.txt` (`C8:93:46:45:C3:80` in V22/MTD4) has no code/script
  reference found.

## 2. SDIO host (mmc1), platform data, pins and power

### 2.1 Board init and mmc1 platform device

`board_base_init` (`0x806ea5e0`) walks a table at `0x8071ef10` of
`{platform_device*, data*, size}` entries; it calls `platform_device_add_data` and
`platform_device_register`. Two entries are jzmmc controllers (observed, high):

| Item | mmc0 (microSD) | mmc1 (WiFi SDIO) | Evidence |
|---|---|---|---|
| platform_device | `0x8069bcf0` (`"jzmmc_v1.2"`, id 0) | `0x8069bb48` (`"jzmmc_v1.2"`, id 1) | names at `0x80614eb0`; table `0x8071ef34` / `0x8071ef40` |
| platform_data | `0x80698244`, size 0x34 | `0x80698210`, size 0x34 | table entries; `jzmmc_probe` copies via +0x68 |
| MEM resource | `0x13450000..0x13450fff` | `0x13460000..0x13460fff` | resource arrays `0x8069c520` / `0x8069c4e8` (flags 0x200) |
| IRQ resource | 45 (`0x2d`) | 44 (`0x2c`) | second resource in same arrays (flags 0x400) |
| max_clk | 48000000 | 48000000 | pdata +0x10 = `0x02dc6c00`, copied to host+0x19c at `0x806ff890` |
| caps words | +0x08=7, +0x0c=6 | +0x08=7, +0x0c=4 | `jzmmc_probe` 0x806ff89c-0x806ff8bc ORs into host fields |
| select field | low u16 = 2 (`0x00000002`) | low u16 = 3 (`0x00010003`) | `lhu (pdata)` compared to 2/3/1 at `0x806ff694-0x806ff6a8` |
| card GPIO ptr (+0x18) | `0x80698278` (cd=86, power=38, active=1) | 0 | `jzmmc_probe` 0x806ff580; LOG 258-272 |
| init callback (+0x24) | 0 | `0x800122bc bcm_ap6212_wlan_init` | pdata dword `0x80698234`; called at `0x806ff4d8` |

The `jzmmc_probe` callback call is the reason LOG line 270 (`gpio_request GPIO 81 ,
name wifi_reset`) appears immediately after `jzmmc_probe,1864 pdata=810abb80`
(LOG 268-272), before `jzmmc_power_on` at 2.998586. pdata field names are not in
the symtab; the offsets/values above are observed, the semantic labels
`max_clk`/`caps` are inferred from the MMC host writes (medium-high).

### 2.2 GPIOs and power state

| GPIO | Owner / use | Evidence | Confidence / status |
|---|---|---|---|
| 81 | WiFi reset (`wifi_reset`) | `bcm_ap6212_wlan_init` `0x800122bc`: `gpio_request(0x51, "wifi_reset")`, `gpio_direction_output(0x51,1)`, stores 0x51 at `0x80752148`; LOG 270 | observed, high |
| 80 | SDIO OOB IRQ (`oob_irq`) | `get_host_wake_oob` `0x800124ec`: `gpio_request(0x50,"oob_irq")`, `gpio_direction_input(0x50)`, `__gpio_to_irq(0x50)`; LOG 366-368 returns 152, flags 0x414 | observed, high |
| 58 | 32 kHz clock for WiFi/BT (`rtc32k`) | `rtc32k_init` `0x800197c0` requests gpio 0x3a; LOG 374 during `wlan power on`; refcount at `0x80752320` in `rtc32k_enable/disable` `0x80019810`/`0x80019868` | observed, high (agrees with k23-rtc) |
| 82,83,84 | BT enable / BT wake host / host wake BT (`bt_reg_on`, `bt_wake_host`, `host_wake_bt`) | `power_init` `0x800125cc`, `power_switch` `0x80012520`; separate BT state at `0x80752160` | observed, high; not WiFi |
| 38,86 | mmc0 SD power / card-detect | pdata `0x80698278` cd=86, power=38; `jzmmc_probe`; LOG 258-266 | observed, high |

WiFi power state globals (all in BSS at `0x807520c0` + offsets; observed via code):
- `0x807520c0`: wakeup_source object prepared with name `"wifi_wake_lock"` by
  `bcm_ap6212_wlan_init` (`0x800122bc`), passed to `__pm_stay_awake` in
  `bcm_wlan_power_on` (`0x80012430`) / `__pm_relax` in `bcm_wlan_power_off`
  (`0x800124b8`).
- `0x80752148` (`+0x88`): stored reset GPIO number (81).
- `0x80752150` (`+0x90`): WiFi power state flag, read by
  `get_ap6212_wlan_power_state` (`0x800122b0`), set to 1 by `bcm_wlan_power_on`,
  cleared by `bcm_wlan_power_off`.
- `0x80752160` (`+0xa0`): BT power state, checked before `bcm_wlan_power_off`
  disables rtc32k (`get_ap6212_bt_power_state` `0x80012654`).

`bcm_ap6212_wlan_init` (`0x800122bc`): if GPIO81 request fails, prints
`"ERROR: no wifi_reset pin available !!"` (`0x8061374c`) and returns -22;
otherwise sets GPIO81 output high, stores 81 at `0x80752148`, and registers
`wifi_wake_lock` (`0x80613778`).

`bcm_wlan_power_on(int state)` (`0x8001234c`):
- reads reset gpio from `0x80752148`; if `>= 256` prints `"%s: invalid reset"` and
  returns -19 (`0x80012370-0x80012394`).
- prints `"wlan power on:%d\n"` (`0x806137c0`), calls `rtc32k_enable()`.
- state 1 (normal on): `__gpio_set_value(81,0)`, `msleep(10)`,
  `__gpio_set_value(81,1)`, `jzmmc_manual_detect(1,1)` (`0x800123fc-0x80012420`).
- state 0: `jzmmc_clk_ctrl(1,1)`, same 0/1 pulse (`0x800123cc-0x800123f8`).
- common: `__pm_stay_awake(0x807520c0)` and state `0x80752150=1`
  (`0x80012428-0x80012438`).

`bcm_wlan_power_off(int state)` (`0x80012454`): drives GPIO81 low for state 0/1
(`0x800124a8`), `__pm_relax`, clears state `0x80752150`, and calls
`rtc32k_disable()` only when `get_ap6212_bt_power_state()==0`
(`0x800124b4-0x800124d4`). Some branch/sign details are medium confidence; the
gpio/refcount behavior is high confidence.

`bcm_wlan_set_power(int on)` (`0x80308648`): tracks normal/reset state in
`0x8077d2e4`/`0x8077d2e8`, prints `PULL WL_REG_OFF/ON NORMAL/RESET`, then calls
`bcm_wlan_power_off`/`bcm_wlan_power_on` (boot LOG 372 uses NORMAL). **observed,
high.** `bcm_wlan_set_carddetect` (`0x80308590`) is a stub returning 0.

Note: `bcm_power_probe/on/down` (`0x80278080`/`0x802781dc`/`0x802782dc`, platform
driver `"bcm_power"`) has no direct callers in `KRN`; it is separate from the WiFi
path (`bcm_power_on/off` are not invoked by bcmdhd). **observed, high.**

## 3. bcmdhd binding, platform glue and OOB interrupt

### 3.1 Driver facts

- Built-in bcmdhd banner: `Dongle Host Driver, version 1.201.59.6 (r506368)` at
  `0x8059eb64`; build string `Compiled in drivers/net/wireless/bcmdhd on Feb 7
  2023 at 14:16:59` at `0x8059eb95`. Module init `dhd_module_init` at `0x806fdd80`.
  **observed, high.**
- SDIO client driver struct at `0x806c096c`: name `"bcmsdh_sdmmc"` (`0x8065466c`),
  id_table `0x8059fffc`, probe `0x802f1874` (`bcmsdh_sdmmc_probe`), remove
  `0x802f16d4`. Registered by `bcmsdh_register_client_driver` (`0x802f1cd8`,
  `sdio_register_driver(&0x806c096c)`); stub/dummy driver `"dummy_sdmmc"` at
  `0x806c0920`. **observed, high.**
- SDIO id table `0x8059fffc` (entries 12 bytes, class=0xff, vendor=0x02d0):
  device ids `0x0000, 0x0492, 0x0493, 0x4329, 0x4319, 0x4330, 0x4334, 0x4324,
  0xa8e7`, then terminator vendor/device 0xffff. AP6256/BCM43456 matches at
  runtime (LOG 388-396); which exact row it matches is **inferred** (likely the
  vendor 0x02d0/device 0x0000 row; the log does not print the matched device id).
  Confidence: table observed/high; match row low.
- Runtime probe log (LOG 386-396): SDIO card on mmc1, `bcmsdh_sdmmc_probe Enter`,
  `bus num (host idx)=1, slot num (rca)=1`, `sd_f2_blocksize 128`,
  F1 signature `0x15294345` -> `chip:0x4345 rev:0x9 pkg:0x2`,
  `dongle ram size ... 819200(orig 819200) at 0x198000`.

### 3.2 Platform data / callbacks

`bcm_wlan_set_plat_data` (`0x80308764`) fills the global `wifi_platform_data` at
`0x8077d2d0` (observed, high):

| Offset at `0x8077d2d0` | Function | Address | Notes |
|---|---|---|---|
| +0x00 | `bcm_wlan_set_power` | `0x80308648` | calls `bcm_wlan_power_on/off` (GPIO81/rtc32k) |
| +0x04 | `bcm_wlan_set_carddetect` | `0x80308590` | stub returns 0 |
| +0x08 | (prealloc) | 0 | `wifi_platform_prealloc` sees NULL |
| +0x0c | `bcm_wlan_get_mac_address` | `0x8030861c` | prints its name, returns 0 (ignores buffer) |
| +0x10 | `bcm_wlan_get_country_code` | `0x80308598` | compares country string against built-in table (`0x806c0a00` empty, `0x806c0a0c` `"US"`); low relevance |

Call path: `dhd_module_init` (`0x806fdd80`) copies module-param buffers, then
calls `dhd_wifi_platform_register_drv` (`0x802d5af8`). That allocates an adapter
(kmem_cache_alloc), sets `adapter+0x18 = &wifi_platform_data`, calls
`bcm_wlan_set_plat_data` at `0x802d5b80`, then `bcm_wlan_get_oob_irq` and
`bcm_wlan_get_oob_irq_flags` (`0x802d5b88-0x802d5b94`) and
`dhd_wifi_platform_load` (`0x802d5b98`). `bcm_wlan_get_oob_irq` (`0x80308704`)
calls `get_host_wake_oob` and prints `host_oob_irq: %d`; flags function prints
`host_oob_irq_flags=0x%X` and returns 0x414 (`0x8030873c`). **observed, high.**

`bcmsdh_probe` (`0x802ed8c8`) obtains the OOB irq via
`wifi_platform_get_irq_number` at `0x802ed98c`, storing irq at `bcmsdh+4` and
flags at `bcmsdh+8`. `bcmsdh_oob_intr_register` (`0x802edcc0`) installs
`request_threaded_irq(irq, wlan_oob_irq, NULL, flags, ...)` with handler
`wlan_oob_irq` (`0x802edc84`) and calls `irq_set_irq_wake(irq,1)`. `wlan_oob_irq`
clears the OOB status (`bcmsdh_oob_intr_set(func,0)`) and invokes the callback at
`bcmsdh+0x20` with `bcmsdh+0x24`. Calls to `bcmsdh_oob_intr_register` exist at
`0x802fedbc` and `0x802ffa18` (`dhd_bus_*` paths). **observed, high** for
functions/flags; callback identities at +0x20/+0x24 not traced.

`wlan_device_init` (`0x806ea7c4`) registers platform device `"bcmdhd_wlan"` id 1
at `0x80698290` (name string `0x806137dc`). Its single resource at `0x80698438`
is `{start=0x50 (80), end=0x50, name="bcmdhd_wlan_irq", flags=0x414}`; its
`dev.platform_data` at `0x806982f8` is 0. No driver with name pointer
`"bcmdhd_wlan"` was found (only the device name reference); this platform device
appears to be metadata for the same GPIO80/IRQ flags rather than the callback
carrier (the callbacks live at `0x8077d2d0`). **observed, high; purpose inferred,
medium.**

## 4. Firmware, NVRAM and path selection

### 4.1 Default paths and selection logic

| Item | Value / symbol | Evidence | Confidence |
|---|---|---|---|
| default firmware | `/firmware/fw_bcm43456c5_ag.bin` | `0x8064cc18`; used by `dhd_conf_set_fw_name_by_chip` `0x802e7ca4` and `dhd_update_fw_nv_path` `0x802cde64` | observed, high |
| default nvram | `/firmware/nvram_ap6256.txt` | `0x8064cc38`; `dhd_conf_set_nv_name_by_chip` `0x802e809c`; `dhd_update_fw_nv_path` | observed, high |
| config path | derived: basename replaced by `config.txt` -> `/firmware/config.txt` | `dhd_conf_set_conf_path_by_nv_path` `0x802e81f0`; LOG 397 prints exactly `/firmware/config.txt` | observed, high |
| file open | kernel `filp_open(path, O_RDONLY, 0)` + `kernel_read` | `dhd_os_open_image` `0x802ceec8`, `dhd_os_get_image_block` `0x802ceef0` | observed, high |
| path update order | `dhd_update_fw_nv_path` called from `dhd_attach` (`0x802d030c`), `dhd_bus_start` (`0x802d36f0`), `dhd_net_bus_devreset` (`0x802cf438`) | `jal` sites in `KRN` | observed, high |

`dhd_update_fw_nv_path` (`0x802cde64`) builds dhd fw/nv/config path buffers
(`dhd+0x1890`, `+0x2890`, `+0x3890`, each up to 0x1000, newline stripped). It
prefers a non-empty module-parameter buffer (`0x8077c8e8` firmware_path,
`0x8077c0e8` nvram_path, `0x8077b8e8` config_path) and otherwise uses values
already chosen by the `dhd_conf_set_*_by_chip` helpers. **observed, high.**
Because `dhd_bus_start` calls it on `ifconfig wlan0 up` (via `dhd_open` ->
`wl_android_wifi_on`), writing the sysfs parameters before `ifconfig up` is
consistent with taking effect on the next start; **inferred, medium-high**.

### 4.2 Module parameters (`bcmdhd.*`)

Table at `0x80687f84`, 47 entries of 16 bytes `{name*, ops*, perm/level/flags,
arg*}`. Ops pointers: `0x8069ec44` = uint set/get, `0x8069ec50` = int set/get,
`0x8069ebe4` = string (`param_set_copystring`/`param_get_string`). Values below
are the compiled initial values; BSS means default 0/empty. **observed, high.**

Selected entries (addresses are parameter-table / variable addresses):

| Param | Perm | Arg / default | Notes |
|---|---|---|---|
| `bcmdhd.config_path` | 0x0000 | kparam_string max 2048, buffer `0x8077b8e8`, empty | not sysfs-exposed (perm 0); derived from nvram path |
| `bcmdhd.nvram_path` | 0x01b0 (0660) | max 2048, buffer `0x8077c0e8`, empty | writable by root; `wifi_on.sh` target |
| `bcmdhd.firmware_path` | 0x01b0 (0660) | max 2048, buffer `0x8077c8e8`, empty | writable by root; `wifi_on.sh` target |
| `bcmdhd.version_string` | 0x0124 (0444) | max 128, buffer `0x8077d0ec` | filled by bcmdhd; read by `sa_config bcmpatch_path` |
| `bcmdhd.info_string` | 0x0124 (0444) | max 512, buffer `0x8077a6e8` | |
| `bcmdhd.iface_name` | 0x0000 | max 16, buffer `0x8077a69c`, empty | code refs at `0x802d0314`, `0x802e5fdc`; LOG registers `wlan0` |
| `bcmdhd.sd_f2_blocksize` | 0x0000 | `0x806c0914` = **128** | matches LOG 392 |
| `bcmdhd.sd_sdmode` | 0x0000 | `0x806c0918` = 2 | |
| `bcmdhd.sd_divisor` | 0x0000 | `0x806c0910` = 2 | |
| `bcmdhd.sd_clock` | 0x0000 | `0x806c0908` = 1 | |
| `bcmdhd.sd_power` | 0x0000 | `0x806c090c` = 1 | |
| `bcmdhd.sd_msglevel` | 0x0000 | `0x806c0904` = 1 | |
| `bcmdhd.dhd_oob_gpio_num` | 0x01a4 (0644) | `0x806c0870` = -1 | board callback hardcodes GPIO80 |
| `bcmdhd.dhd_intr` | 0x0000 | `0x806c06ac` = 1 | |
| `bcmdhd.dhd_poll` | 0x0000 | BSS `0x8077a698` = 0 | |
| `bcmdhd.dhd_deferred_tx` | 0x0000 | `0x805a0408` = 1 | stored in rodata-like initialized word |
| `bcmdhd.dhd_rxbound` / `txbound` | 0x0000 | BSS `0x8077d258`/`0x8077d25c` = 0 | |
| `bcmdhd.dhd_sdiod_drive_strength` | 0x0000 | `0x806c06a8` = 6 | |
| `bcmdhd.dhd_idletime` | 0x0000 | `0x806c06b0` = 5 | |
| `bcmdhd.dhd_watchdog_ms` | 0x0000 | `0x806c06cc` = 10 | |
| `bcmdhd.dhd_console_ms` | 0x01a4 | BSS `0x8077a6c0` = 0 | |
| `bcmdhd.dhd_rxf_prio` / `dpc_prio` | 0x0000 | `0x806c06bc`/`0x806c06c0` = 1 | |
| `bcmdhd.dhd_pkt_filter_enable` | 0x0000 | `0x806c06c4` = 1 | |
| `bcmdhd.dhd_pkt_filter_init` | 0x0000 | BSS `0x8077a6bc` = 0 | |
| `bcmdhd.dhd_slpauto` | 0x0000 | `0x806c06c8` = 1 | |
| `bcmdhd.dhd_arp_enable` | 0x0000 | `0x806c06d4` = 1 | |
| `bcmdhd.dhd_arp_mode` | 0x0000 | `0x806c06d0` = 9 | |
| `bcmdhd.disable_proptx` | 0x01a4 | BSS `0x8077a6e0` = 0 | |
| `bcmdhd.op_mode` | 0x01a4 | BSS `0x8077a6e4` = 0 | |
| `bcmdhd.dhd_dongle_ramsize` | 0x0000 | BSS `0x8077d254` = 0 | runtime log shows 819200 |
| `bcmdhd.instance_base` | 0x01a4 | BSS `0x8077d16c` = 0 | |
| `bcmdhd.passive_channel_skip` | 0x0180 (0600) | BSS `0x8077a6b0` = 0 | |
| `bcmdhd.clockoverride` | 0x01a4 | BSS `0x8077d244` = 0 | |
| `bcmdhd.dhd_dpcpoll` | 0x01a4 | BSS `0x8077d250` = 0 | |
| `bcmdhd.dhd_doflow` | 0x01a4 | `0x806c09c0` = 1 | |
| `bcmdhd.dhd_msg_level`, `android_msg_level`, `config_msg_level`, `wl_dbg_level` | 0x0000 | `0x806c0860`, `0x806c0884`, `0x806c0890`, `0x806c0a20` = 1 | |
| `bcmdhd.g_assert_type` | 0x0000 | BSS `0x8077d1a0` = 0 | |
| `bcmdhd.dhd_sdiod_drive_strength`, others | | see table | |

Also present: `dhd_pktgen_len` (`0x8077a690`), `dhd_pktgen` (`0x8077a694`),
`dhd_watchdog_prio` (`0x8077a6b4`), `dhd_master_mode` (`0x8077a6b8`), and
`sd_hiok` (`0x8077d230`), `clockoverride` etc. **observed, high.**

`dhd_conf_set_fw_name_by_chip` (`0x802e7ca4`) and
`dhd_conf_set_nv_name_by_chip` (`0x802e809c`) copy the default
`/firmware/...` strings when their path argument is empty; this is the normal
case (params default empty and no patch files). `dhd_conf_set_conf_path_by_nv_path`
(`0x802e81f0`) copies the nvram path and replaces the basename after the last
`/` with `config.txt` (`0x80652d4c`). **observed, high.** Stock V22 has no
`/firmware/config.txt`; boot still succeeds (LOG 397, 402), so a missing
`config.txt` is non-fatal. **observed.**

### 4.3 Firmware/NVRAM files and version deltas

| File | Stock 2.2 (V22) | Older v1.2 | Finding | Confidence |
|---|---|---|---|---|
| `/firmware/fw_bcm43456c5_ag.bin` and `_apsta.bin` | 612,559 B; both identical sha256 `7283ecaa38bc022c2ecbb0179216085453c77c1701eaf145e887ca6a611a73a7` | 612,559 B; identical sha256 `3167956a...cc67c` | 2.2 blob tail: `43455c5-roml/43455_sdio_...clm_4335_ss... Version: 7.45.96.91 (8d24bff@SYNA) (r745790) CRC: 38590a6e Date: Fri 2021-06-11 13:07:03 CST Ucode Ver: 1043.20730 FWID: 01-82a62ae`; 1.2 blob: Version 7.45.96.0, 2017-06-16, FWID 01-1813af84 | observed, high |
| `/firmware/nvram_ap6256.txt` | 2,874 B; sha256 `f9667bbd...4cec7b` | sha256 `d3843623...028c8d` | header `#AP6256_NVRAM_V1.4_06112021` (1.2: `V1.1_08252017`); `sromrev=11`, `vendid=0x14e4`, `devid=0x43ab`, `manfid=0x2d0`, `prodid=0x06e4`, `macaddr=00:90:4c:c5:12:38`, `boardtype=0x6e4`, `boardrev=0x1304`, `xtalfreq=37400`, `btc_mode=1`, `boardflags=0x00480201`, `boardflags2=0x40800000`, `boardflags3=0x48200100`, `aa2g=1`, `aa5g=1`, `ccode=DE`, `regrev=0`, `deadman_to=481500000`, 2.4/5 GHz PA tables | observed, high |
| `/firmware/wifimac.txt` | 18 B `C8:93:46:45:C3:80`; sha256 `0eec9e69...de09554` | identical | present in V11/V12/V22/MTD4; **no references** in rootfs scripts/binaries, kernel strings, or MTD0 strings; likely unused/factory placeholder | observed file/absence, high; usage unknown |
| `/firmware/config.txt`, `nvram_patch.txt`, `fw_patch.txt` | absent | absent | stock V22 `ls` shows only the 4 files above | observed, high |
| `/lib/firmware/BCM4345C5.hcd` | 55,291 B | | Bluetooth patchram, not WiFi (used by `bt_init`/`brcm_patchram_plus`) | observed, high |

Note the blob's self-identification says `43455c5`/`43455_sdio` while the loaded
filename is `fw_bcm43456c5_ag.bin`; this matches the AP6256/BCM43455/43456 family
and the runtime `chip=0x4345` line (LOG 396). **observed/inferred, high.**

## 5. Userspace hooks, init and MAC path

### 5.1 Boot/init

- `S50sys_server` (`V22/etc/init.d/S50sys_server`) does `rm -rf /mnt/*` and
  `/usr/bin/sys_server &`. No S script in V22 starts WiFi, `wpa_supplicant`,
  `udhcpc` or `wifi_on.sh`. `K40network` is a K script and not run by `rcS`
  (`rcS` only runs `/etc/init.d/S??*`). `/etc/network/interfaces` has
  `iface wlan0 inet dhcp` but no `auto wlan0`; `auto lo` only. **observed, high.**
- `docs/re/p41-network.md` maps `sys_server` deeply (sockets `/var/run/sys_server`
  and `/var/run/sys_client`, WIFI command table `0x423150`). Relevant summary:
  `WIFI:ON` runs `sh /sbin/wifi_on.sh`; `WIFI:OFF` runs `sh /sbin/wifi_off.sh`;
  scan/connect/list/status/remove/ssid_connect/getmacaddr/airkiss are implemented
  via `wpa_cli -i %s ...` and `/data/wifi_*.txt`/`/data/network_id.txt`, plus
  async `wpa_ctrl` monitoring on `/var/run/wpa_supplicant/%s` using
  `libwpa_client.so`. **observed there; cross-reference.**
- `USB`/`BT` init scripts are separate; `S40bt_init` runs `/usr/bin/bt_init`
  (brcm_patchram_plus on `/dev/ttyS0` with BCM4345C5.hcd), not part of WiFi.

### 5.2 `wifi_on.sh` / `wifi_off.sh` / wpa

`V22/sbin/wifi_on.sh` (observed, high):
- `INTERFACE=wlan0`, `WPA_CONF_DEFAULT=/etc/wpa_supplicant_default.conf`,
  `WPA_CONF=/data/wpa_supplicant.conf`, hostname file
  `/usr/resource/hostname` (stock value `HiBy_R3PRO`, no newline); fallback
  `HiBy_Music`. Kills `udhcpc` and `wpa_supplicant`; copies the default config
  to `/data/wpa_supplicant.conf` if missing.
- Calls `sa_config bcmpatch_path /firmware/nvram_patch.txt` and
  `... /firmware/fw_patch.txt`. If the returned path is an existing file, prints
  it and writes it to `/sys/module/bcmdhd/parameters/nvram_path` or
  `firmware_path`. With stock rootfs these files do not exist, so `sa_config`
  prints nothing and no override occurs.
- `ifconfig wlan0 up`; `wpa_supplicant -Dnl80211 -i wlan0 -c/data/wpa_supplicant.conf -B`;
  `usleep 1300000`; `udhcpc -b -i wlan0 -q -x hostname:$HOSTNAME &`.
- `wifi_off.sh`: kills `udhcpc`, `wpa_supplicant`, `ifconfig wlan0 down`.

Default config `V22/etc/wpa_supplicant_default.conf` (100 B, CRLF): observed
content `ctrl_interface=/var/run/wpa_supplicant`, `update_config=1`, `ap_scan=1`,
`eapol_version=1`, `fast_reauth=1`. `wpa_supplicant` string version is v2.3
(`sbin/wpa_supplicant` 784,288 B; has `nl80211` and `wext` driver strings);
`wpa_cli` 80,736 B; `usr/lib/libwpa_client.so` 42,777 B. `libnl-3` and
`libnl-genl-3` shared libs are present in `V22/lib`. **observed, high.**

Diff V12 -> V22 `wifi_on.sh`: V22 adds the `sa_config bcmpatch_path` patch hook
(13 lines); the rest of the script is identical. `wifi_off.sh` is identical.
**observed, high.**

### 5.3 `sa_config` and `bcmpatch_path`

`V22/usr/bin/sa_config` (MIPS32r2 LE dynamic, stripped, 8,192 B; entry
`0x400650`, `main` `0x400c64`; strings at `0x4015b0`..`0x401720`) **observed,
high**:
- Opens `/dev/sa-config` (`0x40160c`) O_RDWR and ioctl's:
  - `0xffff0010` -> `sn` (kernel handler `0x802793d8` reads `sn_no` cmdline
    global `0x80779bd0` per `get_sn_no_addr_from_cmdline` `0x806fb9ec`);
  - `0xffff0020` -> `bt_addr` (handler `0x80279414`, global `0x80779bd8`
    `get_bt_mac_addr_from_cmdline` `0x806fb9fc`; formats 12 chars with `:`);
  - `0xffff0030` -> `wifi_addr` (handler `0x802794c4`, global `0x80779bdc`
    `get_wifi_mac_addr_from_cmdline` `0x806fba0c`; rejects placeholders equal to
    `"xxxxxxxxxxxx"` at `0x80640bb4`, formats 12 hex chars as `XX:XX:...`).
- `bcmpatch_path <file>`: reads `/sys/module/bcmdhd/parameters/version_string`
  (`0x40161c`), parses `"  Chip: %x Rev %x Pkg %x"` (`0x40164c`), then opens
  `<file>` with `fopen(file,"r")` (`0x401668`). Lines beginning `//` are skipped
  (`strncmp(...,"//",2)` at `0x40166c`); other lines are parsed with
  `"%x, %x, %x, %s\n"` (`0x401670`), compared to chip/rev/pkg, and the matching
  filename is printed with `printf("%s")` (`0x401680`). If the file is missing or
  no line matches, it prints nothing. `bcmpatch` (without `_path`) uses the fixed
  `/lib/firmware/bcmpatch.txt` (`0x4016d4`). **observed, high.**
- `wifi_addr` CLI behaviour (inferred from main `0x400eec-0x4010f4`): it first
  primes its output with `bt_addr` (or default `00:02:5B:00:A5:A5` at `0x4016a4`
  if bt_addr invalid) then calls ioctl `0xffff0030`; if wifi_mac is absent the
  ioctl fails and it prints the fallback buffer. Confidence medium-high.
- `bt_csr_name` reads `/usr/resource/bt_name` via helper `0x400be4`; not WiFi.

`sa_config` is only invoked by WiFi from `wifi_on.sh`; other rootfs users are
`bt_init`/`bt_resume` (`sa_config bt_addr`). **observed, high.**

### 5.4 MAC address flow / `wifimac.txt`

- `MTD0` has multiple copies of the bootargs template (file offsets `0x463ec`,
  `0x50b40`, `0x51e24`) with `sn_no=@@@... bt_mac=xxxxxxxxxxxx
  wifi_mac=xxxxxxxxxxxx rw`; LOG line 91 has the same but `bt_mac` populated by
  the bootloader and `wifi_mac=xxxxxxxxxxxx` (redacted in the public log).
  **observed.**
- Kernel `__setup` table at `0x807294f8` registers `"wifi_mac="` ->
  `get_wifi_mac_addr_from_cmdline` (`0x806fba0c`), which stores the argument
  string pointer at BSS `0x80779bdc` (`lui v0,0x8078; sw a0,-0x6424(v0)`).
  **observed, high.**
- `/dev/sa-config` ioctl `0xffff0030` reads `0x80779bdc` (code
  `lw a0,-0x6424(s1)` with `s1=0x8078` = `0x80779bdc`), rejects
  `"xxxxxxxxxxxx"`, and copies the colon-formatted 18-byte MAC to userspace.
  **observed, high.**
- How U-Boot obtains the real WiFi MAC and whether `bcmdhd` itself consumes it
  is unresolved: `bcm_wlan_get_mac_address` (`0x8030861c`) ignores its buffer and
  returns 0; `wifi_platform_get_mac_addr` (`0x802d5940`) has no direct callers
  found; `bcm_wlan_get_mac_address` is wired at platform_data +0xc. `bcmdhd` may
  instead use NVRAM `macaddr` or chip OTP (not traceable from static code alone).
  **open question.** `wifimac.txt` is referenced nowhere in V22/Mtd0 strings.
  **observed absence; usage unknown.**

## 6. Boot-log timeline for WiFi (LOG, with caveat above)

All lines are from `third_party/hw/rockbox/boot_log.txt`; kernel build Jan 13
2023 (LOG 72), not stock 2.2 Feb 7 2023 (see header). **observed** for LOG.

| LOG lines | Event | Matches KRN |
|---|---|---|
| 258-266 | `jzmmc_probe pdata=810ab800`; mmc0 GPIO86 card-detect, GPIO38 `mmc_power` | pdata `0x80698244`, gpio `0x80698278` |
| 268-272 | `jzmmc_probe pdata=810abb80`; `gpio_request GPIO 81 , name wifi_reset`; mmc1 regulator warning; `jzmmc_power_on` | `bcm_ap6212_wlan_init` via pdata+0x24 callback |
| 364-368 | `dhd_module_init: in`; `bcm_wlan_set_plat_data`; `gpio_request GPIO 80 , name oob_irq`; `host_oob_irq: 152`; `host_oob_irq_flags=0x414` | `0x806fdd80`, `0x80308764`, `0x800124ec`, `0x80308704`, `0x8030873c` |
| 369-374 | `dhd_wifi_platform_load: Enter`; Power-up adapter; `wifi_platform_set_power = 1`; `PULL WL_REG_ON NORMAL`; `wlan power on:1`; `gpio_request GPIO 58 , name rtc32k` | `0x802d553c`, `0x802d53c4`, `0x80308648`, `0x8001234c`, `0x800197c0` |
| 379-396 | `wifi_platform_bus_enumerate device present 1`; mmc1 SDIO card; `bcmsdh_sdmmc_probe Enter`; bus 1 slot 1; `sd_f2_blocksize 128`; F1 signature 0x15294345; chip 0x4345 rev 9 pkg 2; `dhd_conf_set_chiprev` | `0x802d54ac`, `0x802f1874`, `0x802cde64`/conf, `sd_f2_blocksize` default 128 |
| 397-406 | `dhd_conf_set_conf_path_by_nv_path: config_path=/firmware/config.txt`; threads watchdog/dpc/rxf; `set dpc_cpucore 0 from config.txt`; bcmdhd compiled Jan 13 2023 | `0x802e81f0`; default path strings |
| 407-420 | `Register interface [wlan0] MAC:` (blank); `dhd_prot_ioctl: bus is down`; `bcmsdh_oob_intr_unregister`; `dhd_bus_devreset: WLAN OFF DONE`; `wifi_platform_set_power = 0`; `PULL WL_REG_OFF NORMAL`; `dhd_module_init: Exit err=0` | `dhd_module_init` probes/loads then powers off; driver ready but iface down |
| 534 | `Broadcom firmware initialized.` (userspace, after boot services) | likely Bluetooth HCI init (BT hcd/bt_init), not WiFi |
| 544 | `udhcpc: SIOCGIFINDEX: No such device` | userspace network attempt before wlan0 exists; rootfs caveat applies |

Stock V22 rootfs/init does not auto-start WiFi; `sys_server` is the runtime hook.
The boot log shows module init downloading firmware and registering `wlan0` before
powering it down; the later `ifconfig wlan0 up` from `wifi_on.sh` should trigger
`dhd_open` -> `wl_android_wifi_on` (`0x802e312c`) and `dhd_bus_start`
(`0x802d369c`). **observed kernel path; runtime not executed, medium-high.**

## 7. Confidence summary and open questions

High-confidence, directly observed in `KRN`/rootfs:
- mmc1 controller identity/resources/pdata, callback `bcm_ap6212_wlan_init`,
  GPIO81 reset/GPIO80 OOB IRQ/152/0x414, GPIO58 rtc32k, power on/off flow and
  state globals, callback table at `0x8077d2d0`, default firmware/nvram/config
  paths, module-param table/defaults/perms, firmware/nvram file hashes/content,
  `wifi_on.sh`/`wifi_off.sh`/`wpa_supplicant` config and `sa_config` behavior.

Medium/open:
- Which SDIO id-table row matches AP6256/BCM43456 (runtime probe confirmed, exact
  device ID not logged; table lists 0x0000 and several Broadcom IDs).
- Real source of the per-unit `wifi_mac=` bootarg (U-Boot env/efuse?) and how
  `bcmdhd` gets its interface MAC: `bcm_wlan_get_mac_address` is a stub returning
  0; `wifimac.txt` has no references. NVRAM `macaddr=00:90:4c:c5:12:38` is a
  Broadcom default, not necessarily the unit MAC.
- Missing `config.txt`, `nvram_patch.txt`, `fw_patch.txt` are optional; patch-file
  line format is inferred from `sa_config` `sscanf("%x, %x, %x, %s")` and
  `//` comment skip; not tested on hardware.
- The boot log is a Jan 13 2023 build/rootfs, not stock 2.2 (Feb 7 2023);
  behaviour matches but exact log output/offsets should not be treated as
  stock-2.2 byte-identical. `wifi_mac=xxxxxxxxxxxx` in LOG is redacted.
- Purpose of `bcmdhd_wlan` platform device resource (start/end 80, flags 0x414)
  and whether any platform driver binds it; no matching driver name pointer found.
- Runtime WiFi association/throughput/5 GHz behaviour was not tested (static
  only). `bcmdhd`/firmware contains dual-band NVRAM settings (`aa5g=1`,
  5 GHz PA tables); hardware supports 5 GHz, but the product wiki says 2.4 GHz
  only (existing hw.md conflict).
- `MTD5` `/data` contains `wpa_supplicant.conf` and WiFi temp files (filename
  offsets confirmed at ~7.56 MB); contents deliberately not printed/analysed to
  avoid exposing personal credentials.
