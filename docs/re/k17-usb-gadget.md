# k17 — dwc2 OTG + android_usb gadget stack (static RE)

Scope: Linux 3.10.14 kernel (`vmlinux.elf`, sha256
`7ad799649cc4e5f6cada519992fecb1c206bc0029081ab31e19418443d1a94c5`) and stock
2.2 rootfs (`firmware/firmware/v2.2-mirror-extracted/`). Static only, no device or
USB access. All addresses are virtual addresses in the reconstructed kernel ELF
(`0x80010000` load base); userspace addresses are from stripped `hiby_player`
(load base `0x400000`; file offset = vaddr − `0x400000`).

Every row/claim below is **observed** (disassembly/data/script) unless marked
**(inferred)**. Confidence is high for direct instruction/data evidence; medium
where control flow or runtime behavior is conditional.

## 1. Executive summary

- The board boots Linux 3.10.14 (banner at `0x8055c060`) with a built-in Ingenic
  **dwc2** dual-role controller driver. The board wrapper is platform driver
  `"jz-dwc2"` (`0x806c334c`, probe `0x8035a10c`); it creates a child platform
  device named `"dwc2"` (`0x80663704`) probed by generic `dwc2_probe`
  (`0x8034db2c`). The UDC registered with the gadget core is named
  `"dwc2-gadget"` (`gadget.name` at `hsotg+0x2ec` = `0x80664e00`,
  `dwc2_gadget_init` `0x80357474`).
- USB gadget mode is driven by HiBy's **legacy Android USB gadget** (not
  configfs), `/sys/class/android_usb/android0`, built by `android.c`
  (`init` `0x806fe48c`). Configfs gadget support (`gadget_cfs_init`
  `0x806fe41c`, subsystem `"usb_gadget"`) is also linked in but no stock
  script uses it.
- 11 functions are registered in one table (`0x806c6fbc`): `ffs`, `adb`,
  `acm`, `mtp`, `ptp`, `rndis`, `mass_storage`, `accessory`, `uac_sa`, `hid`,
  `ecm`. Only a subset is used by stock userspace: **adb** (test mode and UI
  ADB mode), **uac_sa + hid** (USB DAC), **mass_storage** (UI USB mode).
- `dwc2_jz_probe` is gated by `sa_get_sau_verify()` (`0x803c8198`), which reads
  global `0x807809a0`. `board_base_init` (`0x806ea5e0`) calls
  `sa_set_sau_verify(1)` at `0x806ea670` unconditionally, so the gate passes.
- Stock userspace writes IDs and functions through the legacy sysfs file with
  `enable=0` → set `bDeviceClass/.../idVendor/idProduct/i*/functions` →
  `enable=1`. `enable_store` copies the in-kernel device descriptor into the
  active composite device only at `enable=1`.
- USB identities observed in the static code:
  - **Test-mode adb** (`K90adb` + `hiby_player`): `18d1:d002`, `functions=adb`.
  - **UI "ADB" mode** (`hiby_player` `0x46dda0` arg ≥ 2): `18d1:0d02`,
    `functions=adb` (same as the older "Dock" ID).
  - **USB DAC** (`0x46dda0` arg 0): `32BB:0004`, `functions=uac_sa,hid`,
    `bDeviceClass/SubClass/Protocol=239/2/1`.
  - **USB storage** (`0x46dda0` arg 1): `32BB:0101`, `functions=mass_storage`,
    class 0/0/0.
  - Kernel powers up with static descriptor `18d1:0001` (`0x806c7070`), default
    strings `Android`/`Android`/`0123456789ABCDEF` (`android_bind`), overridden
    by userspace before `enable=1`.

## 2. Initialization order

`initcall` pointer table entries (all in `.initcall` table around `0x805d577c`):

| initcall pointer | function | role |
|---|---|---|
| `0x805d577c` | `usb_init` `0x806fe0f4` | USB core |
| `0x805d5780` | `usb_devio_init` `0x806fe298` | usbfs |
| `0x805d5784` | `dwc2_init` `0x806fe344` | `platform_driver_register(&dwc2_driver)` (`0x806c32c0`, name `"dwc2"`, probe `0x8034db2c`) |
| `0x805d5788` | `dwc2_jz_init` `0x806fe364` | `platform_driver_register(&jz_dwc2_driver)` (`0x806c334c`, name `"jz-dwc2"`, probe `0x8035a10c`) |
| `0x805d578c` | `usb_storage_driver_init` `0x806fe384` | USB **host** mass-storage class driver (not gadget function) |
| `0x805d5790` | `usb_udc_init` `0x806fe3b0` | `/sys/class/udc` |
| `0x805d5794` | `gadget_cfs_init` `0x806fe41c` | configfs subsystem `"usb_gadget"` |
| `0x805d5798` | `acmmod_init` `0x806fe44c` | registers configfs `"acm"` function |
| `0x805d579c` | `ecmmod_init` `0x806fe46c` | registers configfs `"ecm"` function |
| `0x805d57a0` | `android_init` `0x806fe48c` | class `android_usb` + device `android0` + `usb_composite_probe` |
| `0x805d57a4` | `ffsmod_init` `0x806fe694` | registers configfs `"ffs"` function |
| `0x805d57a8` | `rndis_mod_init` `0x806fe6b4` | `rndis_init` + registers configfs `"rndis"` function |
| `0x805d583c` | `sa_information_init` `0x806ffc2c` | platform device/driver + sysfs `sa_information` |

**Board wiring / probe gate**

- `board_base_init` `0x806ea5e0` registers the board platform devices from a
  table (pointer to `jz-dwc2` platform_device `0x80699f20` at `0x8071efa0`;
  static device struct: name `"jz-dwc2"`, id `-1`) and then calls
  `sa_set_sau_verify(1)` (`0x806ea670`). `sa_set_sau_verify` (`0x803c818c`)
  simply stores `a0` at `0x807809a0`; `sa_get_sau_verify` (`0x803c8198`) loads
  it. `sa_information` (`set_sa_verification`/`get_sa_verification`) is a
  separate userspace-visible verification/status block that uses the same
  global; it does not block USB bring-up.
- `dwc2_jz_probe` starts with `if (!sa_get_sau_verify()) return -1;`
  (`0x8035a130`–`0x8035a138`, error path at `0x8035a6f8`).

**dwc2_jz_probe (`0x8035a10c`) — observed**

1. Allocates 0x298-byte driver state and 4-byte platform-data/flag object.
2. Clocks (via `devm_clk_get`):
   - `"otg1"` (`0x80614aa8`) → `ctx+0x1ac`
   - `"cgu_usb"` (`0x806149e8`) → `ctx+0x1b0`; `clk_set_rate(24_000_000)`
     (`0x16e3600`), enabled
   - optional `"pwc_usb"` (`0x80665608`) → `ctx+0x1b4`, enabled if present
3. GPIO / VBUS data are global 16-bit tuples at `0x80696540..0x8069654f`
   (loaded as signed `lh` and stored as pointers into driver state):

   | tuple addr | bytes/words | GPIO | active/flag | use in probe |
   |---|---|---|---|---|
   | `0x80696540` | `0x00010039` | 57 | 1 | `drvvbus_pin` (`0x8066562c`), requested only if `regulator_get(NULL,"vbus")` is absent |
   | `0x80696544` | `0x00010011` | 17 | 1 | `usb-insert-detect` (`0x80665610`), `__gpio_to_irq`, threaded IRQ |
   | `0x80696548` | `0x00000062` | 98 | 0 | `otg-id-detect` (`0x80665650`), `__gpio_to_irq`, wakeup source `otgid-resume` (`0x80665660`) |
   | `0x8069654c` | `0x00000012` | 18 | 0 | passed as 4-byte platform_data to platform device `0x80699d78` (likely an id/host-detect helper; not used by `dwc2_jz_probe`), inferred |

   These match `docs/research/hw.md` pin numbers: GPIO57 USB drvvbus, GPIO17
   USB insert detect, GPIO98 OTG ID.
4. `regulator_get(NULL, "vbus")` (`0x80665624`): if found, `drvvbus_pin` is
   masked to `-1`; if missing, requests GPIO 57 with label `drvvbus_pin` and
   warns. `ctx+0x27c` is initialised as delayed work for `dwc2_vbus_work`
   (`0x80359a70`).
5. Does `jz_otg_ctr_reset` (`0x800190d0`, sets bit 0x1000 in `base+0x100000c4`
   for 10 µs) and `jz_otg_phy_init(3)` (`0x80019128`; writes PHY/OTG register
   block at base offsets `0x10000048`, `0x24`, `0x3c`, `0x40`, `0x44`, delay
   waits; details in `jz_otg_phy_init`). Then selects PHY ID override:
   if flag==0 `jz_otg_sft_id(1)` (`0x80019310`) else
   `jz_otg_sft_id_off()` (`0x800193d4`).
6. Allocates child **platform_device name `"dwc2"`** (`0x80663704`), copies
   parent resources (`platform_device_add_resources` from `0x198/0x19c` of
   parent), sets platform_data to the 4-byte flag, registers it
   (`platform_device_add` `0x8035a4bc`). This triggers generic `dwc2_probe`.
7. Registers threaded IRQ for insert-detect (`usb_detect_interrupt`
   `0x803599ac`, label `usb-detect`) and `usb_detect_interrupt_for_usb`
   (`0x80359e3c`, label `usb-host-id` on id GPIO); requests `otgid-resume`
   wakeup source; creates sysfs device attributes `vbus`, `id`,
   `otg_id_pull` (attribute structs at `0x806c33b8`/`0x806c33c8`/`0x806c33d8`,
   pointer array at `0x806c33a8`: `jz_vbus_show`/`jz_vbus_set` `0x803598e8`/
   `0x80359f80`, `jz_id_show` `0x80359894`, `jz_otg_id_pull_get`/
   `jz_otg_id_pull_set` `0x80359820`/`0x80359610`; group passed to
   `sysfs_create_group` at `0x8035a654`). Stores child pdev at global
   `0x8077e650` (`0x8078-0x19b0`).
8. `dwc2_probe` (`0x8034db2c`) reads platform_data first word, sets
   `hsotg+0x494` bit 0x400 if nonzero, logs either `"Keep PHY ON"` or
   `"Dany dimic Power Control"` (`0x80663650/0x80663660`), then always calls
   `dwc2_core_init`, `dwc2_host_init`, `dwc2_gadget_init`, requests
   `dwc2_interrupt` threaded IRQ, and `dwc2_debugfs_init`. Both roles are
   initialised; OTG/ID/VBUS work decides runtime role.
9. `dwc2_gadget_init` (`0x80357474`) allocates endpoint/request pool, sets
   `gadget.name="dwc2-gadget"` (`0x80664e00`), `gadget.ops` at
   `0x805a511c` (gadget ops table), speed/endpoint limits, calls
   `__dwc2_gadget_init_endpoints` for IN and OUT, `dwc2_device_mode_init`,
   and `usb_add_gadget_udc(&pdev->dev, &hsotg->gadget)` (`0x8035768c`).
   Registering the UDC binds the already-registered `android_usb` composite
   driver (`android_bind` `0x8037285c` runs immediately).

**OTG/role and VBUS handling (observed, not runtime-tested)**

- `dwc2_jz_probe` registers `usb_detect_interrupt` for VBUS/insert detect; the
  threaded handler wakes `dwc2_vbus_work`, which reads
  `__dwc2_get_detect_pin_status` (`0x80359784`, GPIO17), locks, and calls
  `dwc2_gadget_plug_change(1/0)` / `dwc2_resume_controller` /
  `jz_set_vbus` (`0x80359f0c` / `jz_vbus_set` `0x80359f80`) as appropriate.
- `jz_otg_id_pull_set/get` (`0x80359610`/`0x80359820`), `jz_id_show`
  (`0x80359894`), `jz_vbus_show` (`0x803598e8`) expose ID/role pull and bus
  state through the group above. `dwc2_gadget_pullup` (`0x803561a0`) is the
  UDC pull-up; `dwc2_gadget_plug_change` (`0x803577c0`) handles cable plug
  transitions (suspend/resume/PHY/clock).
- PHY register block touched by `jz_otg_phy_init`:
  `base + 0x10000048` (bit 0x1000 and 0x80000 set, low bits set to 0x100000
  mask), `+0x24` bit 0x80 (suspend status cleared/read),
  `+0x3c` (bits 0x20 cleared/then pattern `0x83803857` written, bit 0x40
  set/clear), `+0x40` (bits 0x100/0x200 toggled), `+0x44` cleared.
  `jz_otg_phy_is_suspend` tests `+0x24` bit 7 inverted. These are observed
  register writes; electrical meaning/polarity is not independently verified.

## 3. android_usb core (`android.c`)

### 3.1 Driver/object setup

- `init` `0x806fe48c`:
  1. `class_create(THIS_MODULE, "android_usb")` (`0x80667e38`).
  2. `kmem_cache_alloc` android device object; init:
     - `+0x00` = android function table pointer `0x806c6fbc`
     - `+0x04/+0x08` = `INIT_LIST_HEAD` for enabled function list
     - `+0x18` = `disable_depth = 1`
     - `+0x1c` = mutex
     - `+0x3c` = work_struct, `+0x40/+0x44` list head, `+0x48` = `android_work`
       (`0x8036ef44`)
     - `+0x10` = `device_create(class, NULL, 0, NULL, "android0")`
       (`0x80667e44`), stored global `0x8077e808` class / `0x8077e80c` dev.
  3. `usb_composite_probe(&android_composite_driver)` (`0x806c6fec`:
     `.name="android_usb"`, `.dev=&device_desc 0x806c7070`,
     `.strings=0x806c7b28`, `.max_speed=3`, `.bind=android_bind 0x8037285c`,
     `.unbind=android_usb_unbind 0x803727d4`,
     `.disconnect=android_disconnect 0x8036ca70`). The original composite
     `.setup` field at driver offset 0x38 is saved to global `0x8077e810`
     and replaced with `android_setup` (`0x8036d290`).
- Static device descriptor at `0x806c7070` (18 bytes):
  `bLength=0x12`, `bDescriptorType=1`, `bcdUSB=0x0200`, class/subclass/proto=0,
  `bMaxPacketSize0=0`, `idVendor=0x18d1`, `idProduct=0x0001`,
  `bcdDevice=0xffff`, string indexes 0, `bNumConfigurations=1`.
  (The bMaxPacketSize0/bcdDevice oddities are literal bytes in the image;
  composite core may adjust EP0 maxpacket at runtime — inferred/unverified.)
- `android_bind` (`0x8037285c`):
  - Assigns string IDs and copies defaults: manufacturer `"Android"`
    (`0x80667fe4`) → `0x8077e818`; product `"Android"` → `0x8077e918`;
    serial `"0123456789ABCDEF"` (`0x80667fec`) → `0x8077ea18`.
  - For every entry in the 11-entry table (`0x806c6fbc`):
    `kasprintf("f_%s", name)` → `device_create(android_class, android_dev,
    ...)` child class device `f_<name>`; stores device at function+0x08 and
    name at +0x0c; creates attributes from function+0x10 (array of
    `device_attribute*`, terminated by NULL); calls function `init` (+0x1c)
    with `(function, cdev)`; failure unwinds created devices.
  - Stores `cdev` at android_dev+0x0c.
  - Because `/sys/class/android_usb/android0` is a symlink to the physical
    device directory, both `/sys/class/android_usb/android0/f_<fn>/...` and
    `/sys/class/android_usb/f_<fn>/...` resolve; both styles occur in
    `hiby_player` strings (see §5).
- `android_bind_config` (`0x80369564`): iterates enabled list (`list at
  android_dev+4`, node at function+0x14), calls `f->bind_config` (+0x2c) with
  `(f, config)`; `android_unbind_config` (`0x80368fbc`) calls `f->unbind_config`
  (+0x30).
- `android_usb_unbind` (`0x803727d4`): cancels work, destroys `f_*` devices,
  calls each function cleanup (+0x20), releases names.
- `android_disconnect` (`0x8036ca70`): `kill_all_hid_devices(global hidg)`,
  sets `android_dev->connected=0` (+0x38), queues `android_work`.
- `android_setup` (`0x8036d290`): updates `connected` state, dispatches control
  requests across enabled functions via `f->setup` (+0x34), then
  `acc_ctrlrequest` (`0x8036ce10`, accessory/module-wide control handling),
  then falls back to the saved original composite setup pointer
  (`0x8077e810`). On state changes it queues `android_work`.
- `android_work` (`0x8036ef44`): builds uevent env with
  `USB_STATE=DISCONNECTED|CONNECTED|CONFIGURED`
  (`0x80667c94`, `0x80667cac`, `0x80667cc0`) and calls
  `kobject_uevent_env(android_dev->dev.kobj, KOBJ_CHANGE, env)`.

### 3.2 Sysfs attributes of `/sys/class/android_usb/android0`

`struct device_attribute` array `0x806c7798` (attribute structs start
`0x806c7b64`; mode shown in octal):

| attribute | mode | show | store | behavior |
|---|---:|---|---|---|
| `idVendor` | 0644 | `0x80369ce4` | `0x8036a468` | `sscanf("%04x\n")` into `0x806c7078` (16-bit) |
| `idProduct` | 0644 | `0x80369cb8` | `0x8036a414` | `%04x` into `0x806c707a` |
| `bcdDevice` | 0644 | `0x80369c8c` | `0x8036a3c0` | `sscanf("%04x\n")` into 16-bit `0x806c707c` |
| `bDeviceClass` | 0644 | `0x80369c60` | `0x8036a36c` | decimal `%d` into `0x806c7074` byte |
| `bDeviceSubClass` | 0644 | `0x80369c34` | `0x8036a318` | decimal `%d` into byte 5 |
| `bDeviceProtocol` | 0644 | `0x80369c08` | `0x8036a2c4` | decimal `%d` into byte 6 |
| `iManufacturer` | 0644 | `0x80369bdc` | `0x80369a4c` | `strlcpy` into 256-byte buffer `0x8077e818` (len < 256) |
| `iProduct` | 0644 | `0x80369bb0` | `0x80369a0c` | into `0x8077e918` |
| `iSerial` | 0644 | `0x80369b84` | `0x803699cc` | into `0x8077ea18` |
| `functions` | 0644 | `0x8036a6a8` | `0x80372b58` | comma-separated function list; requires `enable==0` else `-EBUSY` |
| `enable` | 0644 | `0x80369d8c` | `0x80371fe4` | `%d`; 0 removes config / disables functions, nonzero enables |
| `state` | 0444 | `0x8036cd5c` | — | `CONFIGURED` if `cdev->gadget` present, else `CONNECTED` if `dev->connected`, else `DISCONNECTED` |
| `MaxPower` | 0644 | `0x80369b58` | `0x8036a270` | decimal `%d` into 16-bit `0x806c711c` |

Notes:
- `functions_store` (`0x80372b58`) tokenizes on `,` (string `strsep` helper; trims
  spaces), matches names against the 11-entry table via
  `android_enable_function` (`0x80368f48`), and adds the matched function to
  the enabled list. Special handling exists for `ffs` aliases (`ffs_aliases`
  buffer at `android_dev+0x4c`, attr `f_ffs/aliases`). Unknown name returns
  `-EINVAL`; non-comma/empty handling returns success. `functions_show`
  (`0x8036a6a8`) prints names separated by `,` with final newline (`"%s,"`
  format at `0x8066777c` then last byte replaced by `\n`), so `enable=0` reads
  `adb`/`uac_sa,hid` etc.
- `enable_store` (`0x80371fe4`):
  - requires `dev->cdev != NULL` else `-ENODEV`;
  - for nonzero value: rejects if `dev->enabled` (+0x14) already 1;
    copies descriptor bytes from `0x806c7070` into cdev fields
    (ID/Vendor/Product/bcdDevice/class/subclass/protocol), calls each enabled
    function's `enable` callback (+0x24), then `android_enable` (`0x80371e04`),
    which decrements `disable_depth`; when it reaches 0 it calls
    `usb_add_config(cdev, &android_config, android_bind_config)`; sets
    `dev->enabled=1`.
  - for 0: rejects if `dev->enabled==0`; calls `android_disable` (`0x80371f18`,
    increments `disable_depth`, removes config if transitioned 0→1), calls
    each function's `disable` callback (+0x28), sets `dev->enabled=0`.
  - Therefore IDs/classes/strings must be written while `enable=0`; this is
    exactly what `K90adb`, `Khid` and `hiby_player` do.
- `iManufacturer`/`iProduct`/`iSerial` are copied into fixed buffers used by
  the composite string descriptors; empty/oversize (>255) rejected with
  `-ERANGE`/`-EINVAL`? Code checks `len < 0x100`, otherwise returns `-0x16`
  (`-EINVAL`), observed.

## 4. The 11 android functions

Function table `0x806c6fbc` entries point to 0x38-byte descriptors. Layout
inferred from `android_bind`/`android_bind_config`/callbacks:
`+0 name`, `+0x4 private`, `+0x8 device*`, `+0xc allocated f_* name`,
`+0x10 attr array`, `+0x14/+0x18 list node`, `+0x1c init`,
`+0x20 cleanup`, `+0x24 enable`, `+0x28 disable`, `+0x2c bind_config`,
`+0x30 unbind_config`, `+0x34 setup`.

| idx | name | descriptor | init | cleanup | enable | disable | bind_config | unbind_config | setup | attrs |
|---|---|---|---|---|---|---|---|---|---|---|
| 0 | `ffs` | `0x806c78f8` | `0x80372788` | `0x80377fc0` | `0x80371fb4` | `0x80371eec` | `0x8036bd84` | — | — | `aliases` (`0x806c7ce4`, rw) |
| 1 | `adb` | `0x806c70a4` | `0x8036ede8` | `0x8036e038` | — | — | `0x8036a974` | — | — | — |
| 2 | `acm` | `0x806c7930` | `0x8036bacc` | `0x8036a8d8` | — | — | `0x80371714` | `0x8036a818` | — | `instances` (`0x806c7cf4`) |
| 3 | `mtp` | `0x806c7968` | `0x80371598` | `0x80371140` | — | — | `0x8036d7e8` | — | `0x8036dbac` | — |
| 4 | `ptp` | `0x806c79a0` | `0x80368f20` (stub) | `0x80368f28` | — | — | `0x8036d7dc` | — | — | — |
| 5 | `rndis` | `0x806c79d8` | `0x8036d534` | `0x8036a898` | — | — | `0x80370f74` | `0x8036a7f8` | — | `manufacturer`, `wceis`, `ethaddr`(0444), `vendorID` |
| 6 | `mass_storage` | `0x806c7a10` | `0x80377158` | `0x803697d8` | — | — | `0x803745d8` | — | — | `inquiry_string` (`0x806c7d44`, rw) |
| 7 | `accessory` | `0x806c7a48` | `0x8036ec8c` | `0x8036e000` | — | — | `0x8036d454` | — | `0x8036d284` | — |
| 8 | `uac_sa` | `0x806c7a80` | `0x80368f30` (stub) | `0x80368f38` | — | — | `0x8036ab2c` | `0x80373760` | — | `pcm`(0444), `dsd_native_enable`(0666), `string_assoc`(0666) |
| 9 | `hid` | `0x806c7ab8` | `0x8037b29c` | `0x8037b31c` | — | — | `0x8037b210` | `0x80368f40` | — | — |
| 10 | `ecm` | `0x806c7af0` | `0x8036aaec` | `0x80369604` | — | — | `0x8036bbc8` | `0x8036a868` | — | — |

`android_bind` calls every `init` at bind time; `bind_config` only for
functions listed in `functions` (enabled list) when `enable=1`.

### 4.1 adb (`f_adb`)

- `adb_function_init` (`0x8036ede8`) allocates context + `struct miscdevice`
  at `0x806c71f8`: minor `0xff` (dynamic), name `"android_adb"` (`0x805a6080`),
  fops `0x805a608c` (owner/llseek 0, read=`adb_read` `0x8036e6ac`,
  write=`adb_write` `0x80379b34`, open=`adb_open` `0x8036ba14`,
  release=`adb_release` `0x8036b99c`). Creates `/dev/android_adb` by
  `misc_register`. Rootfs `sbin/adbd` contains `/dev/android_adb` and
  `/dev/android_adb_enable` strings, consistent with adbd using it.
- `adb_function_bind_config` (`0x8036a974`) builds a `usb_function` named
  `"adb"` (`0x80667794`), interface descriptor string at `0x806c71bc`
  (language 0x409, string index), endpoints: bulk IN `0x81` wMaxPacket 512
  (`0x806c71c8`), bulk OUT `0x02` wMaxPacket 512 (`0x806c71d4`); `usb_add_function`.
- adb context uses two wait queues and high-speed endpoint requests; no class
  sysfs attrs.

### 4.2 mtp / ptp (`f_mtp`, `f_ptp`)

- `mtp_function_init` (`0x80371598`) allocates context, initializes triple
  wait queues, creates workqueue `"mtp"` (`0x80667eec`), `misc_register` with
  miscdevice at `0x806c7230`: minor `0xff`, name `"mtp_usb"` (`0x805a60f8`),
  fops `0x805a6100` (`mtp_read` `0x8037069c`, `mtp_write` `0x80370408`,
  `mtp_ioctl` `0x80371190`, `mtp_open` `0x8036b908`, `mtp_release`
  `0x8036b8c8`). Creates `/dev/mtp_usb`.
- `mtp_bind_config` (`0x8036d6d4`) is shared by `mtp_function_bind_config`
  (`0x8036d7e8`, arg 0 = MTP) and `ptp_function_bind_config` (`0x8036d7dc`,
  arg 1 = PTP). Both use interface string `"MTP"` (`0x8066640c`, stored at
  `0x806c7258`) and USB descriptors from two sets at `0x806c7270..`
  (MTP) / `0x806c72a0..` (PTP). Endpoint descriptors at `0x806c72c8`
  (bulk IN 512), `0x806c72d4` (bulk OUT 512), `0x806c72e0` (interrupt IN,
  wMaxPacket 28 (`0x1c`), interval 6); config/interface descriptors at
  `0x806c72ec`/`0x806c72f8`. MTP/PTP function setup ORs in a vendor
  ctrlrequest handler (`0x8036dbac`).
- Both functions exist independently in table; both create no separate misc
  node (same `/dev/mtp_usb` context created at bind). PTP init/cleanup are
  stubs.

### 4.3 uac_sa (`f_uac_sa`)

- `uac_sa_function_init`/cleanup are stubs (`0x80368f30/38`). Everything is
  created at `bind_config` (`0x8036ab2c`, unbind `0x80373760`), which:
  - allocates device context and stores global `0x8077eb18` (uac device);
  - calls `usb_string_ids_tab` with string table `0x806c7548` (strings:
    `"usb dac"` at `0x806c70dc` default, `"32k~384khz"` `0x8066874c`,
    `"USB OUT IT"`, `"USB OUT Feature"`, `"USB OUT OT"`); stores resulting
    string IDs; (`string_assoc` sysfs rewrites the first string buffer
    `0x806c70dc`, max 16 bytes incl NUL);
  - identifies interfaces via `usb_interface_id` and autoconfigs two
    endpoints (`0x806c6d80`, `0x806c6d74` descriptors; one is isochronous
    OUT audio stream, one isochronous feedback IN — see `afunc_bind`
    `0x8036b380`; `afunc_feedback_complete`/`calc_feed_back` confirm feedback);
  - selects descriptor set `0x806c763c` vs `0x806c76c0` based on DSD-native
    flag (`0x8077eb1c`, set by `dsd_native_enable`); both sets include
    full-speed format descriptors `0x806c75f4..` with sample rates
    8000/44100/48000/88200/96000/176400/192000/352800/384000 (`0x1f40` …
    `0x5dc00` at `0x806c7588..0x806c75e8`) and endpoint descriptors;
  - allocates two DMA buffers (`ctx+0x25c/0x260` and `+0x284/+0x288`) sized
    from endpoint `wMaxPacketSize`;
  - creates char device: `alloc_chrdev_region(..., minor 0, 1, "uac_sa")`
    (`0x806677e4`), `cdev_init` with fops `0x806c772c`, `cdev_add`,
    `class_create(..., "uac_sa")`, `device_create(class, NULL, devt, ...,
    ...)` producing **`/dev/uac_sa`**. `afunc_unbind` (`0x8036b198`) destroys
    device/class/cdev and frees buffers.
  - `uac_sa` fops: read=`uac_read` `0x8036c358`, unlocked_ioctl=`uac_ioctl`
    `0x8036bc58`, open=`uac_open` `0x80368ecc`, release=`uac_close`
    `0x80368ef0`; no write.
  - `uac_open` enforces single opener (global `0x8077eb54`, returns `-EBUSY`);
    `uac_close` clears it.
  - `uac_read` reads from a circular buffer (`ctx+0x2f8..0x304`) into user
    memory (chunked around wrap); `uac_ioctl`: cmd 0 computes/copies a
    4-byte availability flag from circular-buffer fill vs half-size; cmd 1
    copies a 12-byte struct containing current replay rate (`ctx+0x310`) and
    a 32 field and clears `ctx+0x318`. Exact userspace ABI is covered by
    k18-uac; observed addresses are above.
  - Sysfs attrs (array `0x806c7ccc`, device `f_uac_sa`):
    - `pcm` (0444) show `0x80369ab8`: prints `"uac sa"` (`0x80667710`).
    - `dsd_native_enable` (0666) show `0x80373c7c` (not fully inspected),
      store `0x80369028`: compares input to `"on"` (`0x80684a84`, 2 bytes);
      sets global `0x8077eb1c` to 1/0, prints `[f_uac_sa]dsd native on/off`;
      selects descriptor set used at next bind.
    - `string_assoc` (0666) show `0x80369a8c` prints `%s` from `0x806c70dc`;
      store `0x8036998c` copies up to 16 bytes; used as USB interface string.
  - `afunc_setup` (`0x80369e34`) handles UAC class-specific control requests:
    sample-rate/format rate selectors update `ctx+0x310` (replay rate) and
    check DSD-native alt setting/rate range; `afunc_set_alt` (`0x8037379c`)
    enables/disables isoc endpoints and prepares buffers.

### 4.4 hid (`f_hid` / `f_hidg`)

- `hid_function_init` (`0x8037b29c`) calls `ghid_setup(1)` (`0x8037b224`):
  `class_create(THIS_MODULE, "hidg")` (`0x80667be8`) and
  `alloc_chrdev_region(..., 0, 1, "hidg")` (major/count stored in globals
  `0x8077eba0`/`0x8077eb58`? / class `0x8077eb9c`).
- `hid_function_bind_config` (`0x8037b210`) calls `hidg_bind_config`
  (`0x8037b0a4`) with report descriptor `0x806c6d20` (HID interface
  descriptor begins `06 00 01 09 01 ...`? raw bytes at `0x806c6d20`:
  `01 01 08 00`, `15 00 00 00`, etc; descriptor length is at `0x806c6d24`
  `0x15`? The function copies `wMaxPacket`/report descriptor from
  `0x806c6d20`). `hidg_bind` (`0x8036e988`) allocates hidg struct, assigns
  endpoints and function descriptors, and creates the **char device**:
  `cdev_init` + `cdev_add` (major from `ghid_setup`, minor 0), then
  `device_create(hidg_class, NULL, MKDEV(major,0), NULL, "%s%d", "hidg", 0)`
  (`0x8036eb9c`–`0x8036ec00`, format `"%s%d"` at `0x8061c484`) → **`/dev/hidg0`**.
- `hid_function` fops (in `hidg_bind` at `0x805a578c`): llseek
  `0x800cc0a8`, read `0x80368f00`, write `0x8036c260`, poll `0x80368f08`,
  open `0x80368f18`, release `0x80368f10`. In this build open/read/release/poll
  are minimal stubs (`read` returns count, `poll` returns `0x45` (POLLOUT|POLLHUP?),
  `open` returns 0, `release` returns 0); `f_hidg_write` copies user bytes
  into a global buffer at `0x8077e7c8` and returns error for nonzero length?
  (observed disassembly `0x8036c260`; this looks like a vendor-stubbed
  write path — verify on hardware). `hidg_setup` (`0x8036ad6c`) implements HID
  class requests (GET_DESCRIPTOR/SET_IDLE/SET_REPORT/SET_PROTOCOL) and
  `hid_function` has no sysfs attrs.
- `hiby_player` references `/dev/hidg0` (`0x5371f0`) for MQA HID report
  access (`report_mqa_info` strings at `0x5371fc..`), i.e. HID is only used
  alongside `uac_sa` for USB-DAC MQA reporting.

### 4.5 mass_storage (`f_mass_storage`)

- `mass_storage_function_init` (`0x80377158`):
  - allocates android `fsg_config`-like context and `fsg_common` state;
  - sets LUN count = 1 (`*(s1)=1` at `0x803771a8`), allocates a 0x1b8-byte
    `fsg_lun`/`fsg_dev` object, initializes shared `fsg_common`, starts
    `fsg_main_thread` (`kthread_create_on_node` `0x80377590` /
    `wake_up_process`), registers a child `struct device` with name
    `dev_set_name(&lun->dev, "lun%d", 0)` (`0x80668454`)
    (`0x80377344`–`0x80377358`);
  - creates sysfs attribute files on that LUN device (`device_create_file`
    `0x803773b8`, `0x803773e8`, `0x80377400`):
    - `file` (`0x8061d88c`): writable version `0x806c7334` (show
      `fsg_show_file` `0x8036f9d8`, store `fsg_store_file` `0x8036f8d8`,
      attrs table for `ro` file variant at `0x806c7344` read-only show);
    - `ro` (`0x8062299c`): writable `0x806c7324` (`fsg_show_ro`/
      `fsg_store_ro`) when flags bit 3 set, else read-only `0x806c7314`;
    - `nofua` (`0x80668708`): `0x806c7304` (`fsg_show_nofua`/`fsg_store_nofua`);
  - creates two sysfs links from the f_mass_storage device kobject to the LUN
    device: **`"lun"`** (`0x8064207c`, always when n_luns>0) and **`"lun1"`**
    (`0x80668548`) only if n_luns≥2 (`0x80377764`). Since stock sets n_luns=1,
    only `/sys/class/android_usb/android0/f_mass_storage/lun/...` exists; the
    `lun1` path in `hiby_player` is dead/defensive on this build (inferred).
  - `f_mass_storage/inquiry_string` attr (`0x806c7d44`, store
    `mass_storage_inquiry_store` `0x80369dc4`, show `0x80369d10`) copies up
    to 29 bytes (`<0x1e`) into `lun->inquiry` (`+0xe4`).
- `mass_storage_function_bind_config` (`0x803745d8`) creates a `usb_function`
  named `"Mass Storage Function"`? (name string `0x8066824c` "Mass Storage
  Function", descriptors via `usb_assign_descriptors`/`usb_add_function`);
  endpoints configured in `fsg_setup` (`0x8036f198`) with bulk IN/OUT;
  `fsg_store_file` opens the backing file given through the `file` attribute.
- Rootfs paths in `hiby_player`: `/sys/class/android_usb/android0/f_mass_storage/lun/file`
  (`0x5b7c8c`, fed with `/dev/mmcblk0p1` from `/mnt/sd_0`),
  `/sys/class/android_usb/android0/f_mass_storage/lun1/file` (`0x5b7ce0`,
  `/dev/mmcblk1p1`), and `f_mass_storage/inquiry_string` (`0x5b80c4`);
  `usb_manager` also writes `/sys/class/android_usb/android0/%s` generic path
  (`0x9b7ff8`) and formats inquiry string as 29 bytes (see §5.3).

### 4.6 rndis (`f_rndis`)

- `rndis_function_init` (`0x8036d534`) allocates context, fetches configfs
  function instance via `usb_get_function_instance("rndis")`, allocates
  vendor/product/serial string IDs (`0x80667b0c`), builds a random MAC
  string at `0x8077eb20` via `snprintf` from random bytes, sets up string
  table (`0x806c6e48`, `0x806c6e68` etc), stores private pointer at
  function+4.
- `rndis_function_bind_config` (`0x80370f74`) calls `gether_set_qmult(5)`,
  `gether_set_host_addr`/`gether_set_dev_addr` from random-MAC config
  (`0x8077eb20`), binds `usb_get_function_instance("rndis")` function to
  config; descriptor set is at `0x806c6e48` with strings
  `"RNDIS Communications Control"`/`"RNDIS Ethernet Data"` (`0x806686c0`/
  `0x806686e0`) and class 0xef/02/01 (`0x806c6e6c`), plus manufacturer/
  wceis/vendorID opts. Uses `u_ether`/`gether` core (`drivers/usb/gadget/u_ether.c`)
  for a netdev; exact ifname is not in static strings (open).
- Attrs (`0x806c7cb0`): `manufacturer` (rw, `rndis_manufacturer_show/store`
  `0x8036a5a4`/`0x8036a198`), `wceis` (rw, `0x8036a564`/`0x8036a128`),
  `ethaddr` (0444, `0x8036a4fc` shows 6-byte MAC from context), `vendorID`
  (rw, `0x8036a4bc`/`0x8036a0bc`, format `%04x`). Store functions are
  available only while not bound (`0x84(context)` guard checks in rndis opts
  stores) and write configfs instance opts.
- `rndis_mod_init` registers configfs `rndis` function and calls `rndis_init`
  (core RNDIS protocol, `0x8037b068`).

### 4.7 acm (`f_acm`)

- `acm_function_init` (`0x8036bacc`) allocates context and **four** ACM
  instances at bind (`usb_get_function_instance("acm")` +
  `usb_get_function`, loop `s3=4`), stored in arrays at context. No store to
  the instance-count field `*(ctx)` is visible in the init body, so its
  initial value is zero (kmem_cache flags / zeroed allocation), i.e. no ACM
  interface is bound until `instances` is written (inferred from data flow).
- `acm_instances_show` (`0x80369d50`) prints count at `ctx->instances`
  (`*(ctx)`); `acm_instances_store` (`0x8036a200`) parses `%d` and clamps
  values ≥5 to 4 (`0x8036a23c`). `acm_function_bind_config` (`0x80371714`)
  loops over the configured count and `usb_add_function` for each ACM
  instance; failure unwinds created functions.
- Uses `u_serial.c` (`gserial_*`) to create `ttyGS%d` serial ports; standard
  ACM function descriptors (`0x8066719c` "CDC Abstract Control Model (ACM)",
  `0x806671c0` "CDC ACM Data", `0x806671d0` "CDC Serial"); attributes
  `instances` (`0x806c7cf4`).

### 4.8 ecm / accessory / ffs

- **ecm** (`0x806c7af0`): init allocates context, cleanup frees; `ecm_init`
  (`0x8036aaec`) only allocates; `ecm_bind_config` (`0x8036bbc8`) obtains
  `usb_get_function_instance("ecm")` (`0x80667514`) and `usb_get_function`,
  adds to config; uses ECM/`cdc_ethernet` (`u_ether.c`) with CDC ECM
  descriptors (`0x80667518`/`0x8066753c`/`0x80667550`); no sysfs attrs.
- **accessory** (`0x806c7a48`): `accessory_function_init` (`0x8036ec8c`)
  allocates context, initializes waitqueues, and `misc_register` with
  miscdevice at `0x806c74fc`: minor 0xff, name `"usb_accessory"`
  (`0x8066873c`), fops `0x805a618c` (`acc_open` `0x8036c4dc`, `acc_read`
  `0x8036e468`, `acc_write` `0x8036e270`, `acc_ioctl` `0x8036e14c`,
  `acc_release` `0x8036e084`). `accessory_function_bind_config` (`0x8036d454`)
  builds accessory function with interface string `"Android Accessory
  Interface"` (`0x80668710`), descriptor strings `"USB accessory"`/
  `"usb_accessory"` (`0x8066872c`/`0x8066873c`), `usb_add_function`;
  `acc_ctrlrequest` (`0x8036ce10`) handles accessory protocol control
  requests and sends `ACCESSORY=START` uevent (`0x80667c84`). No sysfs attrs.
- **ffs** (`0x806c78f8`): `ffs_function_init` (`0x80372788`) calls
  `functionfs_init` (`0x80372730`); cleanup frees context; `ffs_function_bind_config`
  (`0x8036bd84`) creates FunctionFS gadget (`"Function FS Gadget"` at
  `0x806679e4`) with `usb_assign_descriptors` and `usb_add_function`;
  `ffs_function_enable/disable` (`0x80371fb4`/`0x80371eec`) gate config
  enable; `ffs_aliases_store` (`0x8036a75c`) and `aliases` show
  (`0x8036a640`) manage alternate names. Userspace mounts functionfs and
  supplies descriptors; stock rootfs adbd contains `/dev/usb-ffs/adb/ep*`
  strings, but stock init does not mount/use it.

## 5. Userspace control, scripts and IDs

### 5.1 Boot scripts (`/etc/init.d`)

`rcS` loops only over `/etc/init.d/S??*` (`case *.sh` sourced, others start
and abort loop if exit nonzero). `K90adb` and `Khid` have K-prefix names and
are not invoked at boot; `/etc/profile` defines `adbon`/`adboff` aliases
(`adbon='/etc/init.d/K90adb start'`, `adboff='/etc/init.d/K90adb stop'`).

**`/etc/init.d/K90adb`** (sha256 `867a1dde…`) `start`:
```
echo 0 > enable
echo 18d1 > idVendor
echo d002 > idProduct
echo adb > functions
echo 1 > enable
/sbin/adbserver.sh &
```
`/sbin/adbserver.sh` kills adbd then loops `/sbin/adbd` every 1 s;
`stop` runs `/sbin/kill_adbserver.sh` which only kills `adbserver.sh`/`adbd`
— it does **not** write `enable=0` or clear `functions` (observed script).

**`/etc/init.d/Khid`** (leftover RS2 strings, not run at boot):
```
enable=0; iProduct=RS2; iManufacturer=HiBy; iSerial="HiBy RS2";
bDeviceClass=239; bDeviceSubClass=2; bDeviceProtocol=1;
idVendor=32BB; idProduct=0004; functions=uac_sa,hid; enable=1
```

### 5.2 hiby_player USB mode selector (`0x46dda0`)

Function at `0x46dda0` logs `system_if_usb_select_device, val: %d`,
calls `0x46dd00` (adb teardown/start bookkeeping and `K90adb`-related state
via `0x7118c0`/`0x7117c0`, strings `sa_adb_init`/`sa_adb_done`), writes
`enable=0` via `0x702b60`, then `0x469a00`, then per mode, then `enable=1`
via `0x702b20`. `0x702620(attr, value)` writes `/sys/class/android_usb/android0/<attr>`
(format string `0x9b7ff8`); `0x702b60`/`0x702b20` write `enable` (attr
`0x9379ac`) with `snprintf("%d",0/1)` (`0x95b284` `%d`). `0x7026a0` selects
from functions table at `0x9b8130`:
`[0]="mass_storage" (0x9b7890), [1]="mass_storage,adb" (0x9b811c),
[2]="uac_sa" (0x936d94), [3]="null" (0x9e34f8)`; it also starts
`/sbin/adbserver.sh &` when switching into index 1 and runs
`/sbin/kill_adbserver.sh &` when leaving index 1.

`0x469a00` common string setup:
- writes `/sys/class/android_usb/f_uac_sa/string_assoc` (`0x935c10`) with
  `"HiBy R3PRO"` (`0x92ab30`);
- writes `/sys/class/android_usb/android0/iProduct` = `"R3PRO"` (`0x9320f4`),
  `iManufacturer` = `"HiBy"` (`0x935c5c`), `iSerial` = `"HiBy R3PRO"`
  (`0x92ab30`);
- builds 29-byte SCSI inquiry string with `0x702780("HiBy","R3PRO U-DISK",0)`:
  memset spaces (29 bytes), copy vendor at offset 0 (`"HiBy"`), product at
  offset 8 (`"R3PRO U-DISK"`), revision `%04x` of 0 (`"0000"`) at offset 24,
  and writes `/sys/class/android_usb/android0/f_mass_storage/inquiry_string`
  (`0x9b80c4`, format `%04x` `0x9b80bc`).

Mode cases (observed assembly + string refs):

| arg to `0x46dda0` | meaning in code | writes before `enable=1` |
|---|---|---|
| `0` (`0x46de7c`) | USB DAC | `bDeviceClass=239`, `bDeviceSubClass=2` (`0x9ca6f0`), `bDeviceProtocol=1` (`0x9b506c`), `idVendor=32BB`, `idProduct=0004`, `functions=uac_sa,hid` (`0x936b88`); plus `0x469a00` strings |
| `1` (`0x46df0c`) | USB mass-storage | class/sub/proto `"0"`, `idVendor=32BB`, `idProduct=0101` (`0x936b94`), `functions=mass_storage` via `0x7026a0(0)`; plus strings |
| `>=2` (`0x46ddd8`) | UI ADB | class/sub/proto `"0"`, `idVendor=18D1` (`0x936b9c`), `idProduct=0D02` (`0x936ba4`), `functions=adb` (`0x936bac`); plus strings; also calls `0x7043c0` before `enable=0` (likely stop/disable storage service) |

All three call `0x702b60` (`enable=0`) before writing and `0x702b20`
(`enable=1`) at end. The UI dialog
`usr/resource/layout/theme1/dialog/settings_usb_mode.dlg` offers radio items
`usb`, `dac`, `adb` with view names `settings_usb_mode_*`; the mapping of the
UI item/persisted `usb_mode` value to the `0`/`1`/`>=2` argument of
`0x46dda0` is via two call sites (`0x422d10`, `0x423734`) and was not fully
traced here (open question: do not assume UI order equals the numeric arg,
because arg 0 is DAC while the dialog lists USB first).

Other `hiby_player` USB-related strings / paths (observed):
- `/sys/class/android_usb/android0/state` (`0x936d20`, used at `0x46e6dc` to
  parse `CONFIGURED`/`CONNECTED` state).
- `/sys/class/android_usb/android0/functions` (`0x936d68`, value `uac_sa`
  at `0x936d94` used by some path at `0x6fe798`?; the main writer is
  `0x46dda0`).
- `/sys/class/android_usb/f_uac_sa/dsd_native_enable` (`0x9b8684`, used around
  `0x7040b4`) and `/dev/uac_sa` (`0x9b86d8`, open/wait loop at `0x7041a8`);
  strings `"usb dac already inited"`, `"wait uac sa device"`.
- `/sys/class/android_usb/android0/MaxPower` (`0x935c78`, referenced at
  `0x469ae8` in the USB power/battery helper).
- `/sbin/kill_adbserver.sh &` (`0x9b8054`) / `/sbin/adbserver.sh &`
  (`0x9b8070`) are also invoked by `usb_manager` code around `0x7026a0`.
- `/etc/init.d/K90adb start` / `stop` strings at `0x936a08`/`0x936a24`;
  `0x46d9e0` runs them via `system()` (`0xa6fb90`) depending on arg.

### 5.3 K90adb / Khid / hiby_player IDs summary

| mode | functions | idVendor:idProduct | bDeviceClass/Sub/Proto | strings | source |
|---|---|---|---|---|---|
| test-mode adb | `adb` | `18d1:d002` | kernel default/unchanged (driven by script; enable_store copies current descriptor) | left as whatever default/previous i* (K90adb does not set i*) | `etc/init.d/K90adb`; `hiby_player` `0x46d9e0` |
| UI ADB | `adb` | `18D1:0D02` | 0/0/0 | iProduct `R3PRO`, iManufacturer `HiBy`, iSerial `HiBy R3PRO` | `hiby_player` `0x46dda0` arg≥2 |
| USB storage | `mass_storage` | `32BB:0101` | 0/0/0 | same `0x469a00` strings + inquiry `HiBy`/`R3PRO U-DISK`/`0000`; `lun/file` = `/dev/mmcblk0p1` (and `lun1` path if second LUN existed) | `0x46dda0` arg 1; `0x700f24`/`0x701018`; `0x702780` |
| USB DAC | `uac_sa,hid` | `32BB:0004` | 239/2/1 | same strings; `string_assoc=HiBy R3PRO`; `dsd_native_enable` writable at `f_uac_sa`; `/dev/uac_sa`, `/dev/hidg0` | `0x46dda0` arg 0; `0x469a00`; `0x7040b4` |
| leftover Khid | `uac_sa,hid` | `32BB:0004` | 239/2/1 | iProduct `RS2`, iManufacturer `HiBy`, iSerial `HiBy RS2` | `etc/init.d/Khid` (not booted) |

Kernel default descriptor before any sysfs write: `18d1:0001` (observed at
`0x806c7070`). `enable_store` copies `0x806c7070` bytes into the active
composite device at `enable=1`; since K90adb writes `idVendor/idProduct`
before `enable=1`, test mode gets `18d1:d002`.

## 6. Devices created by each function (summary)

| function | sysfs class/attrs | char/net device | evidence |
|---|---|---|---|
| `adb` | `f_adb` (no attrs) | `/dev/android_adb` misc, dynamic minor (`0xff`), fops `0x805a608c` | miscdevice `0x806c71f8`; `adb_function_init` `0x8036ede8`; rootfs `sbin/adbd` strings |
| `mtp`/`ptp` | `f_mtp`/`f_ptp` (no attrs) | `/dev/mtp_usb` misc (`0xff`), fops `0x805a6100`, `mtp_ioctl` | miscdevice `0x806c7230`; `mtp_function_init` `0x80371598`; `mtp_bind_config` `0x8036d6d4` |
| `uac_sa` | `f_uac_sa`: `pcm`(ro), `dsd_native_enable`(666), `string_assoc`(666) | `/dev/uac_sa` char dev, dynamic major, fops `0x806c772c` | `0x806c7ccc` attr array; `0x8036ab2c`/`0x8036b380`; `0x806c772c` |
| `hid` | `f_hid` (no attrs) | `/dev/hidg0` char dev, class `hidg`, dynamic major, fops `0x805a578c` | `ghid_setup` `0x8037b224`; `hidg_bind` `0x8036e988`; device_create `0x8036ec00` |
| `mass_storage` | `f_mass_storage`: `inquiry_string`; LUN dev links `lun` (`lun1` if n_luns≥2) with attrs `file`, `ro`, `nofua` | no char dev; block/sysfs via fsg | `mass_storage_function_init` `0x80377158`, bind `0x803745d8`; attrs `0x806c7304..` |
| `rndis` | `f_rndis`: `manufacturer`, `wceis`, `ethaddr`(ro), `vendorID` | netdev via u_ether (name not in static strings) | `0x806c7cb0` attrs; `rndis_init` `0x8036d534`; bind `0x80370f74` |
| `acm` | `f_acm`: `instances` (0..4; 4 instances preallocated, count field starts 0) | `ttyGS%d` via u_serial | `acm_function_init` `0x8036bacc`; attrs `0x806c7ca8` |
| `ecm` | `f_ecm` (no attrs) | netdev via `cdc_ethernet`/u_ether | `ecm_init` `0x8036aaec`; bind `0x8036bbc8` |
| `accessory` | `f_accessory` (no attrs) | `/dev/usb_accessory` misc (`0xff`), fops `0x805a618c` | miscdevice `0x806c74fc`; `accessory_function_init` `0x8036ec8c`; `acc_ctrlrequest` `0x8036ce10` |
| `ffs` | `f_ffs`: `aliases` (rw) | functionfs mount point (userspace-managed; rootfs adbd has `/dev/usb-ffs/adb/ep*`) | `ffs_function_init` `0x80372788`; bind `0x8036bd84`; attr `0x806c7ce4` |

## 7. Observations vs inferences (and open questions)

**High-confidence observed**
- All symbols, function addresses, descriptor/table contents, sysfs attribute
  names/modes/store-show addresses, GPIO tuple values (57,17,98,18), clock
  names/rate, `sa_set_sau_verify(1)` in `board_base_init`, 11-function table,
  misc/char device registrations and node names (`android_adb`, `mtp_usb`,
  `uac_sa`, `hidg0` via `"%s%d"`), UDC name `dwc2-gadget`, and all script /
  `hiby_player` mode strings and paths.
- `K90adb` writes `18d1:d002`/`adb` and starts adbd loop; `Khid` writes
  `32BB:0004`/`uac_sa,hid` with RS2 strings and is not run by `rcS`;
  `hiby_player` `0x46dda0` writes `32BB:0004` + `uac_sa,hid` (arg 0),
  `32BB:0101` + `mass_storage` (arg 1), `18D1:0D02` + `adb` (arg≥2), always
  toggling `enable=0`→`1`, and writes iProduct/iManufacturer/iSerial and
  inquiry string via `0x469a00`/`0x702780`.

**Inferred / conditional**
- `/dev` paths for misc/class devices assume standard devtmpfs/mdev node
  creation from the registered names/classes; no runtime check was made.
- `lun1` link is conditional on LUN count≥2; stock android init sets count 1,
  so `hiby_player` `lun1/file` is likely never created in the android_usb
  path. (The second link code exists for a multi-LUN configfs/legacy path.)
- PHY/OTG role and VBUS sequencing are inferred from `dwc2_gadget_plug_change`,
  `dwc2_vbus_work`, `jz_set_vbus` control flow and register writes; no scope
  capture or hardware verification was done.
- `bcdDevice=0xffff`, `bMaxPacketSize0=0` are literal bytes in the descriptor
  image; composite core may patch EP0 max packet at runtime (unverified).
- The UI dialog item → numeric `usb_mode` mapping (`0x422d10`, `0x423734`) was
  not fully traced; do not assume the dialog order `usb,dac,adb` matches
  numeric arguments 0/1/2 of `0x46dda0` (the argument meanings above are
  directly from the code).

**Open questions / unverified**
1. `functions=mass_storage,adb` and `acm`/`ecm`/`rndis`/`mtp`/`ptp`/`accessory`/
   `ffs` are selectable by the legacy sysfs table, but no stock script in
   rootfs 2.2 writes them; whether `mass_storage,adb` is reachable through
   some untraced UI path (`0x7026a0` table index 1) is unresolved.
2. Exact `rndis` netdev interface name (u_ether default) and whether
   random MAC globals `0x8077eb20` are per-boot; not exercised statically.
3. Exact `f_hidg` runtime behavior: `/dev/hidg0` exists and `hiby_player`
   opens/writes it for MQA, but this kernel's `f_hidg_read/open/release/poll`
   are stub-like and `f_hidg_write` returns `-EINVAL` for nonzero length in
   the disassembled path (`0x8036c260`); verify whether another path/report
   mechanism is used at runtime (k18-uac).
4. `uac_sa` ioctl/read ABI (12-byte struct, replay-rate selector and DSD
   alt-mode/descriptor switch) needs correlation with `hiby_player` callers
   (k18-uac) and hardware.
5. Exact UDC `gadget.name` / `udc` sysfs name: string `"dwc2-gadget"` stored
   at `hsotg+0x2ec`; whether `/sys/class/udc` shows that string depends on
   udc-core registration (inferred).
6. `dwc2_jz` parent platform resources (base address/IRQ) were not decoded
   from the board device table; PHY register base was treated as a runtime
   pointer global (`0x8056...`). `hw.md`/`k20-clocks` may pin the base.
7. Why `f_mass_storage` creates its LUN device as `lun0` and symlinks `lun`
   (rootfs uses `lun/file` via symlink); `lun1` conditional behavior above.

## 8. Key artifact index

- Kernel ELF sha256 `7ad799649cc4e5f6cada519992fecb1c206bc0029081ab31e19418443d1a94c5`.
- Rootfs scripts: `firmware/firmware/v2.2-mirror-extracted/etc/init.d/K90adb`
  (sha256 `867a1dde4ac00b66f8a9b5a6c712c9629dcbc7bc3c91033f64061130240ec9f0`),
  `etc/init.d/Khid` (`cffa1de577e610f43beb6aac573b0c0bd3244535b2980ba194eff7d8f8e5b593`),
  `etc/init.d/rcS`, `sbin/adbserver.sh`, `sbin/kill_adbserver.sh`,
  `usr/bin/hiby_player` (`d468ed2c281538469a6b28d33dcf545b7b79ec84dda906d462364814f8a5eb74`).
- Kernel objects: android driver/function descriptors `0x806c6fbc..0x806c7d80`;
  sysfs attrs `0x806c7798`/`0x806c7b64..`; android init `0x806fe48c`;
  android bind/unbind/work/setup `0x8037285c`/`0x803727d4`/`0x8036ef44`/`0x8036d290`;
  function impls listed in §4; dwc2 jz/board probe `0x8035a10c` /
  `0x806ea5e0` / `0x807809a0`; dwc2 gadget `0x80357474` / `0x803577c0` /
  `0x803561a0`; OTG PHY `0x800190d0`–`0x80019554`.
