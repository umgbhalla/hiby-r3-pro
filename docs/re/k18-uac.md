# k18-uac — f_uac_sa USB-audio gadget, native DSD, HID control, hiby_player interaction

Static RE only (no device/USB/adb). Inputs: reconstructed kernel `vmlinux.elf`
(`/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`, symbols from its
kallsyms), stock 2.2 rootfs `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player`,
`etc/init.d/Khid`, and the public `docs/research/audio.md` baseline.

Labels: **observed** = read in the artifact; **inferred** = conclusion from observation;
confidence High/Med/Low. Kernel addresses are vaddrs in vmlinux.elf.

## 0. At a glance

- `f_uac_sa` is NOT an ALSA card driver. It is an Android-USB composite function (`uac_sa`)
  that exposes a raw chardev `/dev/uac_sa` plus UAC2 descriptors, and a second composite
  function `hid` that exposes `/dev/hidg0` for an MQA HID control channel. (observed, High)
- Composite has two interfaces: UAC2 Audio Control (if 0) + Audio Streaming (if 1) wrapped in an
  IAD, and a HID interface (if 2) in the same configuration (when `functions=uac_sa,hid`).
  (observed, High)
- UAC2 streaming is **playback-only** (host → device, one isochronous OUT endpoint + one
  feedback IN endpoint). No host-facing capture/IN audio endpoint exists. (observed, High)
- Formats exposed to the host: alt 1 = 24-bit/3-byte, alt 2 = 16-bit/2-byte, alt 3 = 32-bit/4-byte,
  optional alt 4 = UAC2 "raw data" `bmFormats=0x80000000`, 32-bit subslot, present only if
  `dsd_native_enable` is set before bind. Sample-rate set 32k/44.1k/48k/88.2k/96k/176.4k/192k/
  352.8k/384k via the UAC2 Clock Source (ID 1). (observed, High)
- `/dev/uac_sa` always delivers 32-bit little-endian stereo words (16/24-bit are left-justified
  into 32-bit; DSD raw 32-bit is copied unchanged). `read()` returns 0 unless the full requested
  count is available; a rate/alt change sets a flag causing the next `read()` to fail once. (observed, High)
- There are **no USB mixer controls**: the Feature Unit descriptor has all `bmaControls` zero.
  Host control surface is only Clock Source GET_CUR/RANGE/SET_CUR plus HID GET_REPORT/SET_REPORT.
  (observed, High)
- HID is a custom `hidg` char device: `/dev/hidg0` is write-only by design (`f_hidg_write`
  copies user data to a global buffer at `0x8077e7c8`); reads are a stub. Control GET_REPORT
  builds MQA status replies from that buffer + a 64-byte host-writable buffer at `0x8077eb5c`.
  (observed, High)
- hiby_player writes `string_assoc`="HiBy R3PRO", writes `dsd_native_enable`="on"/"off",
  sets `functions`="uac_sa,hid" and IDs 32BB:0004, opens `/dev/uac_sa`, polls ioctl 0 then 1,
  `read()`s audio, and writes a 64-byte MQA report to `/dev/hidg0`. (observed, High)

## 1. Kernel object map and important globals

Kernel module symbols (all `t` local): `uac_sa_function_init` 0x80368f30 (empty),
`uac_sa_function_cleanup` 0x80368f38 (empty), `uac_sa_function_bind_config` 0x8036ab2c,
`uac_sa_function_unbind_config` 0x80373760; `hid_function_init` 0x8037b29c,
`hid_function_cleanup` 0x8037b31c, `hid_function_bind_config` 0x8037b210,
`hid_function_unbind_config` 0x80368f40 (empty).

| Global | Meaning | Evidence |
|---|---|---|
| `0x8077eb18` | `uac_sa` object pointer (allocated by `kmem_cache_alloc` in `uac_sa_function_bind_config`; usb_function embedded at `+0x10`) | 0x8036ab58-0x8036ab64, 0x8036ac4c (`usb_add_function(config, obj+0x10)`) |
| `0x8077eb1c` | `dsd_native_enable` flag (0 default) | 0x80369028-0x8036909c; read at bind 0x8036b4e4-0x8036b508 and set_alt 0x803737e8-0x80373820 |
| `0x8077eb4c` | 8-byte copy of last UAC SETUP packet (base class requests) | memcpy 0x80369fd4 (8 bytes); checked by `uac_setup_complete` 0x803690b0 |
| `0x8077eb54` | exclusive-open flag for `/dev/uac_sa` | `uac_open` 0x80368ecc / `uac_close` 0x80368ef0 |
| `0x8077eb5c` | 64-byte host→device MQA/HID buffer (`mqa_buf`) | `mqa_set_report_complete` 0x8036a088-0x8036a0b0; read by `hidg_setup` |
| `0x8077e7c8` | user→driver HID buffer (`hid_user_buf`, written by `/dev/hidg0` write) | `f_hidg_write` 0x8036c284; read by `hidg_setup` |
| `0x8077eb58` | hidg max devices = 1 | `ghid_setup` 0x8037b284 stores arg 1 |
| `0x8077eb9c` | hidg class pointer | `ghid_setup` 0x8037b250-0x8037b268 (`__class_create("hidg")`) |
| `0x8077eba0` | hidg major number (dev_t >> 20) | `ghid_setup` 0x8037b270-0x8037b27c; used in `hidg_bind` 0x8036eba4-0x8036ebbc |

`uac_sa` object layout (offsets into object base = usb_function `-0x10`): AC ifnum at +0, AC
alt at +1, AS ifnum at +2, AS alt at +3, previous nonzero alt at +4, ep_in/feedback at +8,
ep_out at +0xc; `usb_function` at +0x10; cdev at +0x2b4; class at +0x2f4; device at +0x2f0;
circ_buf at +0x2f8 (buf+0, head/write+4, tail/read+8, size+0xc); rate at +0x310; bits/sample
at +0x314; change/reset flag at +0x318. (observed from disassembly offsets, High)

## 2. Binding, composite registration, and node creation

- `uac_sa_function_bind_config` (0x8036ab2c) allocates the object, builds 5 USB strings with
  `usb_string_ids_tab` (table at 0x806c7548; gadget_strings at 0x806c7b54, language 0x0409),
  and registers a `usb_function`: name "uac_sa" (0x806677e4), strings 0x806c7580,
  bind=`afunc_bind` 0x8036b380, unbind=`afunc_unbind` 0x8036b198,
  set_alt=`afunc_set_alt` 0x8037379c, get_alt=`afunc_get_alt` 0x8037370c,
  disable=`afunc_disable` 0x80369674, setup=`afunc_setup` 0x80369e34.
  (observed, High)
- It patches string IDs into descriptors at bind time:
  - `0x806c757f` IAD `iFunction` ← string0 = mutable buffer at 0x806c70dc ("usb dac")
  - `0x806c6deb` Clock Source `iClockSource` ← string1 "32k~384khz"
  - `0x806c6de0` Input Terminal `iTerminal` ← string2 "USB OUT IT"
  - `0x806c6dbb` Output Terminal `iTerminal` ← string4 "USB OUT OT"
  - string3 "USB OUT Feature" gets an ID but is never written into the Feature Unit; its
    `iFeature` stays 0. (observed, High)
- `afunc_bind` gets two interface IDs (`usb_interface_id`), stores AC=base+0, AS=base+2, and
  patches AC ifnum at 0x806c75f6 and all AS ifnums at 0x806c7602/760e/761a/7626/7632. IAD
  `bFirstInterface` stays hard-coded 0 (observed; works when uac_sa is first function, as in
  the stock `uac_sa,hid` order).
- Endpoints: `usb_ep_autoconfig` on OUT descriptor 0x806c6d80 -> base+0xc; on feedback IN
  descriptor 0x806c6d74 -> base+8. Bind logs `[f_uac_sa]feed back ep:%02x` with ep->address
  (0x8036b4c8-0x8036b4ec). (observed, High)
- `usb_assign_descriptors(function, NULL, hs_desc, NULL)` is called with `hs_desc` =
  0x806c763c when `dsd_native_enable != 0`, else 0x806c76c0 (0x8036b4e4-0x8036b514).
  So only the high-speed descriptor pointer is populated; full-speed is NULL. (observed;
  inferred consequence: gadget expects HS-capable UDC / full-speed bind would lack descriptors)
- Bind allocates a 1024-byte (wMaxPacketSize of OUT ep descriptor) buffer at base+0x26c and a
  4-byte feedback buffer at base+0x294, creates `/dev/uac_sa`:
  `alloc_chrdev_region(..., baseminor=0, count=10, "uac_sa")` at 0x8036b5b8-0x8036b5d0,
  `cdev_init(base+0x2b4, fops 0x806c772c)`, `cdev_add(...,1)`, `__class_create(0,"uac_sa")`,
  `device_create(class,...,"uac_sa")`. `afunc_unbind` destroys device/class, deletes cdev,
  unregisters 10 minors, sleeps 100 ms, frees buffers/circ_buf, unbinds descriptors.
  (observed, High; exact `device_create` stack args partly inferred from format string)
- Android composite function table (k17 cross-ref): entry for `uac_sa` at 0x806c7a80 with
  init/cleanup/bind/unbind pointers and an `attributes` pointer at +0x10 = 0x806c7ccc; entry for
  `hid` at 0x806c7ab8. Android's generic function-device code (around 0x803729dc-0x80372aa4)
  does `kasprintf("f_%s", name)` -> device_create under `/sys/class/android_usb`, then
  `device_create_file()` for each attribute pointer in that array. This produces
  `/sys/class/android_usb/f_uac_sa/{pcm,dsd_native_enable,string_assoc}`.
  (observed in kernel code and attribute data, High)
- `uac_sa` `file_operations` at 0x806c772c: read=`uac_read` 0x8036c358,
  unlocked_ioctl=`uac_ioctl` 0x8036bc58, open=`uac_open` 0x80368ecc,
  release=`uac_close` 0x80368ef0. No write/mmap/poll/llseek. (observed, High)
  `uac_open` allows one opener (returns -EBUSY=-16 if flag 0x8077eb54 nonzero). (observed)

## 3. Descriptors (UAC2)

All data addresses below are in `.kernel`. Bytes are exact as stored before dynamic patching.
(observed, High)

| Object | Addr | Bytes |
|---|---|---|
| IAD | 0x806c7578 | `08 0b 00 02 01 00 20 00` (first IF=0, count=2, class=1, sub=0, proto=0x20 UAC2, iFunction patched) |
| AC header | 0x806c6da4 | `09 24 01 00 02 04 40 00 00` (bcdADC=0x0200, bCategory=4, wTotalLength=0x40=64) |
| Clock Source | 0x806c6de4 | `08 24 0a 01 03 07 00 00` (ID=1, attr=3, bmControls=7, iClockSource patched) |
| Input Terminal | 0x806c6dd0 | `11 24 02 02 01 01 00 01 02 03 00 00 00 00 00 00 00` (ID=2, type=0x0101 USB streaming, clockID=1, 2ch, mask=3, iTerminal patched) |
| Feature Unit | 0x806c6dbc | `12 24 06 03 02` + 12 zero bytes (ID=3, source=2, **all bmaControls=0**, iFeature=0) |
| Output Terminal | 0x806c6db0 | `0c 24 03 04 02 03 00 03 01 00 00 00` (ID=4, type=0x0302, source=3, clockID=1, iTerminal patched) |
| AS if alt0 | 0x806c7600 | `09 04 00 00 00 01 02 20 00` |
| AS if alt1 | 0x806c7618 | `09 04 00 01 02 01 02 20 00` (2 ep) |
| AS if alt2 | 0x806c760c | `09 04 00 02 02 01 02 20 00` |
| AS if alt3 | 0x806c7624 | `09 04 00 03 02 01 02 20 00` |
| AS if alt4 (DSD only) | 0x806c7630 | `09 04 00 04 02 01 02 20 00` |
| AS General 24 | 0x806c6d64 | `10 24 01 02 00 01 01 00 00 00 02 03 00 00 00 00` (PCM=1, 2ch, mask 3) |
| Type I 24 | 0x806c6d5c | `06 24 02 01 03 18` (subslot 3, 24 bit) |
| AS General 16 | 0x806c6d94 | same as 24 (`bmFormats=1`) |
| Type I 16 | 0x806c6d8c | `06 24 02 01 02 10` (2 bytes, 16 bit) |
| AS General 32 | 0x806c6d4c | same (`bmFormats=1`) |
| Type I 32 | 0x806c6d44 | `06 24 02 01 04 20` (4 bytes, 32 bit) |
| AS General DSD | 0x806c6d34 | `10 24 01 02 00 01 00 00 00 80 02 00 00 00 00 00` (**bmFormats=0x80000000 raw data**, 2ch) |
| Type I DSD | 0x806c6d2c | `06 24 02 01 04 20` (4 bytes, 32 bit) |
| Data OUT ep | 0x806c6d80 | `07 05 00 05 00 04 02` (address placeholder 0x00, iso async 0x05, 1024 bytes, interval 2) |
| Feedback IN ep | 0x806c6d74 | `07 05 80 11 04 00 04` (addr 0x80 placeholder, attr 0x11 iso feedback, 4 bytes, interval 4) |
| CS endpoint | 0x806c7b5c | `08 25 01 01 00 02 10 00` |

- Descriptor arrays: normal (0x806c76c0) ends after alt3 (33 pointers); DSD (0x806c763c) adds
  alt4 (interface 0x806c7630, AS general 0x806c6d34, TypeI 0x806c6d2c, same ep descriptors) and
  ends with NULL. `bmFormats=0x80000000` is the UAC2 raw-data bit reused by HiBy for native DSD;
  the ep is 32-bit subslot, so DSD is carried as raw 32-bit words. (observed, High)
- `bEndpointAddress` in the static ep descriptors is a placeholder; `usb_ep_autoconfig` /
  `ep_matches` (0x8035f650) rewrites descriptor byte +2 with actual gadget endpoint address /
  direction bit. (observed in ep_matches 0x8035f8b0-0x8035f938; High)
- Rate range table at 0x806c7588: 9 entries × 12 bytes `{u32 min,u32 max,u32 res}` =
  32000,44100,48000,88200,96000,176400,192000,352800,384000. Used in GET_RANGE reply. (observed, High)
- Alt→bits table at 0x805a5ef4: `[0,24,16,32,32]` for alt 0..4; `afunc_set_alt` writes
  alt1..4 value into base+0x314. (observed, High)

## 4. Formats, rates, feedback, and the `/dev/uac_sa` data loop

### 4.1 Streaming path

`afunc_set_alt` (0x8037379c) handles interface == AS ifnum (base+2):
- rejects alt >= 4 when `dsd_native_enable==0`, or >=5 when enabled (uses likely-branch delay
  slot trick at 0x803737f0-0x803737fc/0x8037381c). (observed)
- `config_ep_by_speed` on OUT ep; on alt==0 it disables both endpoints, frees requests and
  circ_buf, sets base+3=0. On alt!=0 it sets base+3=alt; if alt differs from stored base+4 it
  sets base+0x318=1 and base+4=alt; store bits from table; enable OUT endpoint, allocate
  request using bind's 1024-byte buffer, queue it with callback `agdev_iso_out_complete`
  (0x80369318); enable feedback IN endpoint, allocate 4-byte request, queue with callback
  `agdev_feedback_complete` (0x8036ac98); free old circ_buf and allocate a new one.
  (observed, High)
- Ring buffer sizes (bytes) selected by rate, then `<<5`: 32k/44.1k/48k -> 0x10000 (64 KiB);
  88.2k/96k -> 0x20000 (128 KiB); 176.4k/192k -> 0x40000 (256 KiB); 352.8k/384k -> 0x80000
  (512 KiB); fallback 64 KiB. `free_circ_buf` 0x80369620 kfrees buf and zeroes fields.
  (observed, High)
- `agdev_iso_out_complete` copies received OUT audio from `req->buf` into the circ_buf at
  `base+0x2f8`; conversion depends on base+0x314:
  - 16 bit: `audio_copy_16to32` (0x80368e3c) expands each 16-bit stereo frame (4 in bytes) to
    two 32-bit words, each sample shifted left 16 (left-justified in S32).
  - 24 bit: `audio_copy_24to32` (0x80368e78) expands packed 6-byte stereo frames to two 32-bit
    words shifted left 8 (left-justified 24-in-32).
  - 32 bit / DSD alt4: `audio_copy_32to32` = memcpy (0x8036a06c).
  Output bytes = 2×input for 16-bit, 4/3×input for 24-bit, 1×input for 32/DSD. It checks free
  space in the ring (free = size - occupied - 1), drops the packet if it does not fit, splits
  copies at ring end, updates write index base+0x2fc, and re-queues request. (observed, High
  for algorithm; exact split arithmetic medium)
- `agdev_feedback_complete` (0x8036ac98) computes `calc_feed_back(base+0x2f8, rate)` and writes
  the 32-bit value into the 4-byte feedback request buffer, re-queues on IN ep. (observed, High)
- `calc_feed_back` (0x80369170): available = wrap-aware pending bytes; index = 16 +
  ((available - size/2) / (size/32)); rate selects one of 9 rows; returns
  table[rate_row*33 + index] << 1, where table is 33 u32 entries/row at 0x805a57f8 (9 rows =
  32k,44.1k,48k,88.2k,96k,176.4k,192k,352.8k,384k). Nominal entries equal
  rate/8000 in Q16.16; code multiplies by 2 (so returned value is rate/4000 Q16.16, matching
  the 2-microframe/250us HS service interval of the bInterval=2 OUT endpoint). No bounds check
  on index observed (table read could go out of row if ring level is extreme). (observed values
  and arithmetic, High; interpretation of USB interval inferred, Medium)

### 4.2 `/dev/uac_sa` API (observed, High unless noted)

- **open** (`uac_open` 0x80368ecc): global flag at 0x8077eb54; second concurrent open returns
  -EBUSY (-16). **release** (`uac_close` 0x80368ef0) clears flag.
- **read** (`uac_read` 0x8036c358): signature `read(file, userbuf, count, ppos)`.
  1. `count > circ_size/2` -> return -1.
  2. If change/reset flag (base+0x318) != 0: clear it and return -1 once.
  3. If circ_buf ptr == 0 -> return -1.
  4. Compute `available` with one byte kept unused (head==tail -> 0; head>=tail ->
     head-tail-1; wrapped -> (size-1-tail)+(head-buf)).
  5. If `available < count`: return 0 (does not return partial data).
  6. Else copy exactly `count` bytes from tail (splitting at ring end) with `__copy_user`,
     advance tail base+0x300, return `count`. (if copy fails? return code not checked;
     inferred high)
  So userspace sees all-zero returns until a full requested period is available.
- **ioctl** (`uac_ioctl` 0x8036bc58): only cmd 0 and cmd 1 are implemented; any other cmd
  returns 0 without touching `arg` (observed, High — important for player probes).
  - `cmd=0`, arg = `int *`: computes available (wrapped branch uses size-1 approx; non-wrapped
    uses head-tail) and writes `*arg = (available >= size/2) ? 1 : 0` via `copy_user` (4 bytes).
  - `cmd=1`, arg = pointer to 12-byte struct: writes `{u32 fmt, u32 rate, u32 bits}` where
    `fmt = (base+3 == 4) ? 2 : 1` (2 = DSD alt4, 1 otherwise), `rate = base+0x310`,
    `bits = 0x20` (32). Then clears the change flag base+0x318. (observed, High)
- **no write fop**: file_operations write = NULL; `/dev/uac_sa` is read/ioctl-only in stock 2.2.

## 5. Control requests, rates, and “mixer”/kontrols

`afunc_setup` 0x80369e34 (class requests with `bmRequestType & 0x60 == 0x20`):
- Direction IN (bit7=1):
  - bRequest=1 (UAC2 CUR), selector (wValue high) =1, entityID (wIndex high)=1:
    GET_CUR sampling frequency returns 4-byte LE current rate (base+0x310), length
    min(wLength,4); logs `[f_uac_sa]get replay rate:%d`. (observed, High)
  - bRequest=1, selector=2: GET_CUR clock-valid returns 1 byte `1` (length 1 if wLength!=0
    else 0). (observed, High; selector names inferred from UAC2 layout)
  - bRequest=2 (RANGE), selector=1, entityID=1: GET_RANGE returns 2-byte count `9` followed by
    108 bytes copied from rate table 0x806c7588; length min(wLength,0x6e=110). (observed, High)
  - other selector -> printk `[f_uac_sa]...control_selector=%d TODO!`, return -EOPNOTSUPP
    (-122 = 0xffffff86? observed -0x7a = -122) (observed).
- Direction OUT (bit7=0): copies 8-byte setup packet to 0x8077eb4c, sets `cdev->req->complete
  = uac_setup_complete`, sets `req->length = wValue` (observed quirk at 0x80369fe0; normally
  should be wLength), sets a request flag bit if `wValue < wLength`, queues EP0 request.
- `uac_setup_complete` (0x803690b0): validates saved setup `bRequest==1`, selector==1,
  entityID==1; reads 4-byte rate from request buffer (`*(u32*)req->buf`), if nonzero and
  different from current rate: stores rate base+0x310, sets base+0x318=1, logs
  `[f_uac_sa]change replay rate :%d`; no check of actual/wLength observed. (observed, High;
  out-of-range/garbage rate accepted and broken in as observed quirk)

**Mixer/kontrols:** there is no ALSA card/kcontrol in `f_uac_sa`; no `snd_kcontrol` symbols in
the object. The UAC2 Feature Unit has all `bmaControls=0` in the descriptor (and iFeature=0),
so a host sees **no volume/mute controls**. The only host-facing controls are the Clock Source
(sampling frequency) and HID GET/SET_REPORT. Host changes to sample rate update base+0x310 and
raise the flag; host cannot change volume or routing. (observed, High)

**Sysfs attributes** (`/sys/class/android_usb/f_uac_sa/...`): array at 0x806c7ccc is
`[0x806c7d54 "pcm", 0x806c7d64 "dsd_native_enable", 0x806c7d74 "string_assoc", NULL]`.
- `pcm` mode 0444 show=`uac_sa_show` (0x80369ab8) -> `"uac sa\n"` (format 0x8067fa40 "%s\n",
  data 0x80667710). (observed)
- `dsd_native_enable` mode 0666 show/store. Show 0x80373c7c -> `"on\n"` if nonzero else
  `"off\n"`. Store 0x80369028: compares first 2 bytes against "on" at 0x80684a84; sets
  global 0x8077eb1c=1 else 0. Returns count. Acts only at `afunc_bind`/descriptor selection
  and `afunc_set_alt` alt check; toggling while already bound does not rewrite current
  descriptors (must re-bind/enable USB). (observed, High)
- `string_assoc` mode 0666 show/store. Store 0x8036998c accepts count < 0x11 only, ignores
  invalid with -EINVAL (-22), strlcpy into mutable global buffer 0x806c70dc with dst size 16
  (initial "usb dac"). That buffer is the string table entry used as IAD iFunction; changing it
  changes the function string descriptor contents on subsequent USB string requests. Show
  0x80369a8c sprintf "%s\n". (observed, High)
- `uac_sa_function_unbind_config` (0x80373760) frees circ_buf and global object pointer;
  `uac_sa_function_cleanup` is empty; module cleanup relies on unbind.

## 6. HID function (`hid`) and `/dev/hidg0`

Android composite function `hid` (`hid_function_init` 0x8037b29c -> `ghid_setup(owner/arg,
max_devices=1)` 0x8037b224): `__class_create("hidg")`, `alloc_chrdev_region(...,baseminor=0,
count=1,"hidg")`, stores major at 0x8077eba0 and max_devices at 0x8077eb58; cleanup undoes.
`hid_function_bind_config` 0x8037b210 calls `hidg_bind_config(config, options=0x806c6d20,
instance=0)`; options bytes `01 01 08 00 15 00 00 00 68 78 6c 80` => subclass=1, protocol=1,
maxpacket=8, report_desc_len=0x15, report_desc ptr=0x806c7868. (observed, High)

`hidg_bind_config` 0x8037b0a4 allocates hidg object (function embedded at +0xbc), copies
options, `kmemdup`s report descriptor, assigns function name "hid" (string 0x80617fb4),
strings 0x806c77fc, bind/unbind/set_alt/disable/setup pointers, and sets object+0x3c=4
(request count). (observed, High)

Descriptors (observed, High; exact bytes in §3 table):
- HID interface descriptor at 0x806c77f0 `09 04 00 00 02 03 01 01 00` after patching
  (2 endpoints, class 3 HID, subclass 1, protocol 1; ifnum patched at +2).
- HID descriptor at 0x806c7804 built to `09 21 01 01 00 01 22 15 00` (bcdHID 1.01, one 0x22
  report descriptor, length 0x15).
- Report descriptor 0x806c7868 (21 bytes): `06 00 ff 09 01 a1 01 15 00 26 ff 00 75 08 95 40
  09 01 b1 01 c0` = vendor page 0xFF00, usage 1, application collection, logical 0..255,
  report size 8 × count 64, usage 1 Feature, end collection. (64-byte vendor feature report.)
- FS descriptor array 0x806c7840 uses ep descs 0x806c7810 (IN 0x80) / 0x806c781c (OUT 0x00),
  interval 0x0a; HS array 0x806c7854 uses 0x806c7828 / 0x806c7834, interval 0x04; maxpacket
  patched from object+8 (=8) into all four endpoint descriptors.
- `hidg_bind` 0x8036e988: obtains interface ID, autoconfigs IN ep (stored function+0x58) and
  OUT ep (function+0x5c), allocates one 208-byte (0xd0) request on IN ep, initializes
  mutex/spinlock/waitqueues/quizzes, `cdev_init` with fops 0x805a578c, cdev_add(dev,1),
  device_create(class "hidg", fmt "%s%d", "hidg", minor) -> `/dev/hidg0`.
- `hidg_set_alt` 0x8037324c: ignores interface/alt arguments; configures and enables both
  endpoints, `ep->driver_data = hidg object`, then allocs and queues **4 requests of
  maxpacket 8 bytes on the OUT endpoint** with callback `hidg_set_report_complete`
  (0x8036def0). IN endpoint is enabled but no request is queued and no data path is attached.
  (observed, High)

`/dev/hidg0` file ops (`0x805a578c`): read=`f_hidg_read` 0x80368f00 (stub: returns count `a2`
without copying), write=`f_hidg_write` 0x8036c260, poll=`f_hidg_poll` 0x80368f08 (returns 0x45),
open=`f_hidg_open` 0x80368f18 (returns 0), release=`f_hidg_release` 0x80368f10 (returns 0).
(observed, High)
- `f_hidg_write(file, buf, count, ppos)`: access_ok-style check; `__copy_user(dst=
  0x8077e7c8, src=buf, n=count)`. `__copy_user` decrements a2 on success, so `beqz a2` is
  success -> returns count; failure prints "copy_from_user error" and returns -22. **No upper
  bound check on count** observed before copying into global buffer. (observed, High)
- `f_hidg_read` stub means interrupt-OUT queued data (list in hidg object, wake waitqueue in
  `hidg_set_report_complete` 0x8036def0) is not readable by userspace in stock 2.2.
  (observed; inferred dead/unused path)

### 6.1 HID control request state machine (`hidg_setup` 0x8036ad6c)

Matches `(bmRequestType<<8)|bRequest` (observed, High):
- `0x8106` = Standard IN interface GET_DESCRIPTOR. wValue high:
  - 0x21 -> copy from 0x806c7804 (HID descriptor), length min(wLength,9).
  - 0x22 -> copy from object report descriptor pointer (kmemdup of 0x806c7868, length 21),
    length min(wLength,21).
  - other -> -122.
- `0x2109` = Class OUT interface SET_REPORT. Any report type accepted; sets EP0 request
  complete callback = `mqa_set_report_complete` (0x8036a088), length = wLength, queues EP0.
  `mqa_set_report_complete` copies `min(req->length, 64)` bytes from the control request buffer
  to global `mqa_buf` at `0x8077eb5c`. (observed, High)
- `0xA101` = Class IN interface GET_REPORT. Builds reply into `cdev->req->buf` based on byte 0
  of `mqa_buf` (`s6 = *(u8*)0x8077eb5c`):
  - state 0: copies NUL-terminated string at 0x80667818 =
    `"MQADecoder 2.2.0+529,0x11,,,ESSDAC"` byte-by-byte into req->buf; returns wLength bytes
    (length = wLength, not string length). (observed)
  - state 1: `buf[0..2]=mqa_buf[0..2]`, `buf[3]=0x80`, `buf[4]=hid_user_buf[5]`,
    `buf[5]=0x80|index` where index is the position of `*(u32*)hid_user_buf` in the 24-entry
    table at 0x805a6010 (44100,88200,176400,352800,705600,1411200,2822400,5644800,48000,96000,
    192000,384000,768000,1536000,3072000,6144000,64000,128000,256000,512000,1024000,2048000,
    4096000,8192000) or 0x80 if not found. **Quirk:** if `hid_user_buf[7] != 0`, `buf[5]` is
    overwritten with 0xE8 (observed code computes `(0x8077e7c8 | 0xffffffa0) & 0xff` and stores
    it; likely a source bug). `buf[6] = (hid_user_buf[4]==0xff)?0:(hid_user_buf[4]|0x80)`,
    `buf[7] = (hid_user_buf[6]==0xff)?0:hid_user_buf[6]`, `buf[8]=0`. length = wLength.
    (observed, High)
  - state 2: `buf[0..2]=mqa_buf[0..2]`, `buf[3]=0x80`, `buf[4]=2`, `buf[5]=mqa_buf[4]`; if
    mqa_buf[4]==4 copies 4 bytes from hid_user_buf+8 to buf+6 and sets buf[10]=0; if ==8 copies
    8 bytes from hid_user_buf+12 and sets buf[14]=0; if ==16 copies 16 bytes from
    hid_user_buf+20 and sets buf[22]=0; length=wLength. (observed)
  - other state: memcpy(req->buf, mqa_buf, wLength) without clamping mqa_buf (read of up to
    wLength from a 64-byte buffer; host wLength for GET_REPORT is normally <=64). (observed)
- Any other request returns -122. `hidg_disable` (0x803698c8) dequeues/frees requests and
  frees queued report nodes; `hidg_unbind` frees descriptors/requests.

## 7. hiby_player interactions

All addresses below are vaddrs in `usr/bin/hiby_player` (PIE base 0x400000, stripped; helper
0x6fca80 = open(O_WRONLY)+write+close, 0x702620 = write `/sys/class/android_usb/android0/<attr>`
via format 0x9b7ff8, 0x6fc780/0x6fc880 = logging). (observed, High unless noted)

### 7.1 USB mode / sysfs setup

- 0x469a00: writes `/sys/class/android_usb/f_uac_sa/string_assoc` (0x935c10) with
  `"HiBy R3PRO"` (0x92ab30, strlen bytes), then sets attributes `iProduct`="R3PRO"
  (0x9320f4), `iManufacturer`="HiBy" (0x935c5c), `iSerial`="HiBy R3PRO". Called from USB mode
  setup paths 0x46dde8/0x46de8c/0x46df24. (observed)
- Mode-switch code around 0x46dda0-0x46dfa4 writes `/sys/class/android_usb/android0/` attributes
  including bDeviceClass/SubClass/Protocol, idVendor=32BB, idProduct=0004, and `functions`=
  `"uac_sa,hid"` (string 0x936b88; path 0x936d68). Known from k17 too; consistent. (observed)
- 0x704080: logs `"usb dac set native dsd:%d\n"`, stores arg at 0x11c3d3c, then reads global
  flag 0x11c3d40; if nonzero writes `"on"` (2 bytes) to
  `/sys/class/android_usb/f_uac_sa/dsd_native_enable` (0x9b8684), else writes `"off"`
  (3 bytes). Called from 0x70c158 in the settings update path. Since kernel reads the flag at
  bind time, to enable alt4 this should precede USB enable/rebind (inferred).
- 0x702f00 helper polls/waits using ioctl(fd,3,&v) and logs "uac out prepare ok"; only used by
  the second (uac out) thread described below.

### 7.2 `/dev/uac_sa` init and read loop

- 0x704140 (`usb_dac_init`): if already init logs `"usb dac already inited\n"`; else loops up
  to 0x1f3 (499) times: `access("/dev/uac_sa",0)`; while missing, logs `"wait uac sa device\n"`
  and `usleep(10000)` (10 ms). On present: `open("/dev/uac_sa", O_RDWR=2)` (stores fd at
  0x11c3d58); on failure logs `"open uac error\n"`, returns -1. `pthread_attr_init` +
  `pthread_create(&thread 0x11c3d5c, attr, 0x703020, 0)`; on failure logs
  `"pthread create dac stream in failed"` and cleans up. On success sets flag 0x11c3d44=1,
  calls `ioctl(fd, 2, &v)` with v pre-zeroed at stack+0x3c; if it returns 0 and v==1, creates
  second thread 0x703b80 and stores v at 0x11c3d54; otherwise destroys attr and continues
  (observed). On stock 2.2 kernel cmd 2 is unimplemented and returns 0 without writing `v`,
  so v stays 0 and the second thread is not spawned (inferred strongly).
- 0x703020 (thread "usb audio", `prctl(PR_SET_NAME,"usb audio")`):
  1. memset global 0x11c3d48 size 12; sets 0x11c79d8=1; loops:
     `ioctl(fd, 0, &v)` (v on stack); if return !=0 logs `"ioctl prepare err:%d"` and aborts;
     if `v==0` sleeps 100000 us (100 ms) and retries; if `v<0` logs `"uac in err"`; if `v==1`
     logs `"uac in prepare ok"` and proceeds. (observed)
  2. `ioctl(fd, 1, &info12)` where struct = {fmt, rate, bits}; on error logs; logs
     `"usb dac format:%d, rate:%d, bits:%d\n"` (0x9b82f4). (observed)
  3. Computes buffer size ≈ `rate*8/100` rounded up to 8 bytes (≈10 ms of 32-bit stereo) from
     `info.rate` (`malloc` at 0x703280); if `fmt == 2` (DSD from kernel alt==4) it logs and sets
     DSD mode; else PCM mode.
  4. Loop: `read(fd, buf, size)` at 0x7033cc; return 0 -> `usleep(1000)` and retry; return <0
     -> logs and error/retry path; return >0 -> if DSD format, it rewrites each 8-byte group
     byte-permuting into two 32-bit words (0x703618-0x703678: `out0=(b5<<24)|(b1<<16)|(b4<<8)|
     b0`, `out1=(b7<<24)|(b3<<16)|(b6<<8)|b2`, observed) and then passes buffer to audio
     pipeline helper 0x704ce0; PCM path also calls 0x704ce0 (ALSA/DAC push, outside this map).
     It also logs `"dsd native enable\n"`/related when entering/leaving DSD mode (inferred from
     strings 0x9b833c/0x9b8350).
- 0x703b80 (second thread, "uac out", only if probe cmd2 returned 1): logs `"uac out prepare
  ok"`, loops `ioctl(fd,3,&v)` via 0x702f00 and `ioctl(fd,4, bigstruct at sp+0xa020)`, uses
  `snd_pcm_readi` (capture, via 0x703860/0xa6fb70) and `write(fd, ...)`; logs `"uac out err"`,
  `"uac write error"`. Stock 2.2 kernel has no cmd2/3/4 and no write fop (`write()` would fail),
  so this whole path is inactive on R3 Pro 2.2 (inferred strongly; shared player code with
  newer HiBy kernels/other models).
- 0x7043c0 (`usb_dac_done`): sets 0x11c79d4=1, waits (100 ms usleep loops logging `"wait uac in
  %s"` / `"wait uac out %s"` with "usb_dac_done") until thread flags clear, then closes fd,
  clears flags, logs `"usb_dac_done"`, unlocks. 0x7044f4? (nearby small function) ioctl 0x40a/
  0x40c etc are unrelated ALSA controls.

### 7.3 MQA HID report path in hiby_player

- 0x46ec20 (`report_mqa_info(buf,len)`): `access("/dev/hidg0",0)` -> error string
  0x9371fc and return -1; `open("/dev/hidg0", O_WRONLY=1,0)` -> error 0x937228 return -2;
  `write(fd,buf,len)`; only success if write returns len, else log `"report_mqa_info: write
  /dev/hidg0 error(%d)"` (0x937254) and return -3; close. (observed, High)
- Callers at 0x501ac4 and 0x501b94 inside function 0x501a60, always with a 64-byte buffer at
  `0x1194a24`:
  - Command a0=0x543 (MQA data/stream update): a2+4 width selects copy into report buffer:
    4 -> memcpy 4 bytes to buf+8 (0x1194a2c); 8 -> 8 bytes to buf+0xc (0x1194a30); 16 -> 16
    bytes to buf+0x14 (0x1194a38); otherwise copy 28 bytes (0x1c) from `[a2]` to buf+0x24
    (0x1194a48); then writes 64 bytes to `/dev/hidg0`. (observed)
  - Command a0=0x540 (MQA status): if a1 in 1..3, stores a1 in buf+5 as 2 (a1=1), 3 (a1=2),
    or 5 (a1=3); stores `[a2+8]` as u32 at buf+0 (sample rate); buf+4=0xff; buf+6=0xff;
    buf+7 = low byte of `[a2+0xc]`; zeroes payload buffers at +8(4B)/+0xc(8B)/+0x14(16B)/
    +0x24(28B); writes 64 bytes via report_mqa_info. (observed; field meanings inferred)
- Kernel side combines host SET_REPORT bytes 0..2 with these player fields as described in
  §6.1. Thus `/dev/hidg0` write is the user→kernel half of MQA HID GET_REPORT. (observed)

## 8. Quirks / risks / notable observations

1. **No USB mixer controls** in Feature Unit; host cannot control volume/mute via UAC. (High)
2. `dsd_native_enable` is sampled at bind; toggling it while bound does not alter descriptors.
   Alt4 acceptance also checks the global flag. (High)
3. `afunc_setup` SET_CUR path sets `cdev->req->length = wValue` instead of wLength (observed
   code 0x80369fe0); completion callback doesn't validate wLength/actual before reading 4
   bytes. Malformed/short host control transfer could use stale req buffer. (High observed;
   impact inferred)
4. `uac_ioctl` silently returns 0 for any cmd other than 0/1 and does not touch the user arg.
   Player uses this to probe cmd 2 (and dead path cmd 3/4). A caller that does not pre-zero its
   variable would read stale stack. (observed; player pre-zeroes cmd2 var at 0x704278)
5. `uac_read` is all-or-nothing (returns 0 if fewer than `count` bytes available) and rejects
   `count > size/2`; one byte of ring capacity is reserved (`available = pending-1` on
   non-wrapped path). (High)
6. Change flag base+0x318 makes the next `read()` return -1 once; player's read loop handles
   negative return by logging/retrying (observed in player path; exact recovery of player not
   fully traced). (High for kernel, Medium for player reaction)
7. Feedback table index has no bounds check; extreme ring levels could read past row into next
   rate row/table (observed arithmetic; consequence inferred). (Medium)
8. `string_assoc` mutates the live USB string buffer used as IAD iFunction; it accepts up to 15
   chars (count<17), no newline stripping; any later USB string descriptor request sees new
   value. (High)
9. `hid_user_buf[7] != 0` causes state-1 GET_REPORT byte5 to become 0xE8 instead of the rate
   index (observed exact code; likely bug). (High observed, unknown intent)
10. `/dev/hidg0` read is a stub returning count with no data; interrupt OUT request completion
    only queues nodes. HID user↔host data path in stock 2.2 is control-endpoint SET/GET_REPORT
    only. (High)
11. `f_hidg_write` has no explicit max-length check before copying into global buffer
    0x8077e7c8; root-only device, but a long write could overflow/adjacent globals. (High
    observed code, impact inferred)
12. Player shared code expects optional bidirectional UAC support (ioctl 2/3/4, write fop,
    second "uac out" thread using snd_pcm capture); stock R3 Pro 2.2 exposes only the
    playback→device direction (/dev/uac_sa read + ioctl 0/1). (High observed in both binaries;
    inferred that second thread is intentionally gated by cmd2 probe.)

## 9. Open questions

- Exact UAC2 control request bRequest/bmRequestType semantics and whether some hosts send
  selector/entity values other than 1 (driver only implements selector 1/2 on clock source 1;
  no UAC2 mixer/selector units). (observed limitation)
- Does the host ever use interrupt OUT HID endpoint data (driver queues requests but no reader)?
  MQA host behavior assumed control GET/SET_REPORT only. (inferred)
- Whether `usb_assign_descriptors(f,NULL,hs,NULL)` works on stock UDC at full speed or if the
  dwc2 port always negotiates HS; if FS host attaches, descriptors missing. (inferred)
- Actual byte-order expectation of alt4 DSD words and player's 8-byte repack: kernel copies
  raw 32-bit; player permutes bytes before pushing to DAC. Cross-check with k05/p36/k07/k08
  would nail the intended DSD_U32 ordering. (player permutation observed; semantics inferred)
- Purpose of player's `0x704080` global flag 0x11c3d40 and exact condition for writing "on"
  vs "off" to dsd_native_enable (observed code writes based on that global; setter at
  0x704100/0x704120). (open)
- Whether any alternative kernel/firmware for other HiBy models implements uac_ioctl cmd 2/3/4
  and /dev/uac_sa write (not present in stock R3 Pro 2.2). (open; player code implies yes on
  some model)
- `hid_g` interrupt OUT data path consumer (none found in kernel; maybe another userland
  daemon? `/dev/hidg0` is only referenced by report_mqa_info open/write in player). (open)
- UAC Feature Unit `USB OUT Feature` string ID unused and all controls zero: whether intentional
  or truncated descriptor in vendor source. (open)

## 10. Evidence notes / files

- Kernel ELF: `/private/tmp/claude-501/s/856056528683/scratchpad/audio/out/vmlinux.elf`
  (MIPS32 LE, symbols from kallsyms, base 0x80010000; .kernel vaddr=fileoff+0x8000fedc).
- Kernel symbols/sections used: `nm -n`, rizin `pdf`/`pd`/`px`; data bytes read at addresses in
  tables above. Scratchpad: `/private/tmp/claude-501/s/856056528683/scratchpad/re-swarm/k18-uac/`
  (region.txt full disasm 0x80368000..0x80374000, dis_hid*.txt, player disasm snippets, player_plt.txt).
- Player ELF: `firmware/firmware/v2.2-mirror-extracted/usr/bin/hiby_player` (MIPS32r2 LE PIE,
  stripped; .text 0x41bce0, .rodata 0x92a400; PLT map built from `.rel.plt` + dynsym;
  `0xa6edc0=open`, `0xa6f200=usleep`, `0xa6fb60=ioctl`, `0xa6f680=pthread_create`,
  `0xa6f8c0=prctl`, `0xa6fb30=pthread_attr_init`, `0xa6ef90=pthread_attr_destroy`,
  `0xa6fa40=read`, `0xa6f170=write`, `0xa6fb70=snd_pcm_readi`). All player strings/code
  addresses are as listed in §7.
- Rootfs `/etc/init.d/Khid` also writes `uac_sa,hid` with `idVendor=32BB`, `idProduct=0004`
  (for RS2 naming in that script); stock player uses same functions/IDs for R3 Pro DAC mode
  (k17 cross-check). (observed)

