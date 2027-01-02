# Services

Code: `app/core/services/`. Interfaces: `app/core/include/services.h` and `settings.h`.
Nothing here has run on the player yet. Facts about the stock programs come from `docs/re/`.
Where a fact is inferred, this page says so and names the device check.

## What it does

| Part | File | How |
|---|---|---|
| Settings | `settings.c` | Text file with a checksum line. Temp file, fsync, rename, fsync of the folder |
| Battery, LED, timers, power | `svc_power.c` | `battery/`, `usb/`, `ac/` in sysfs, never `axp_battery` |
| Jacks, SD card, USB stick | `svc_card.c` | Kernel events, and a look every 30 s in case one was missed |
| USB modes | `svc_usb.c` | The `android_usb` gadget nodes |
| Bluetooth | `svc_bt.c` | The stock `sys_server` |
| Wi-Fi, AirPlay and DLNA on/off | `svc_wifi.c` | `sys_server` for the radio, `wpa_supplicant`'s own socket for the rest |
| Live sound | `svc_live.c` | Gives the engine a decoder for USB, AirPlay or DLNA |
| HTTP | `svc_http.c` | Our own small client. `http://` only |
| Update guard | `svc_update.c` | Checks a package before we start the stock updater |
| Brightness and screen timing | `svc_screen.c` | Sums only. The UI owns the backlight, so this drives nothing |
| Threads and sockets | `svc_loop.c` | Two threads |
| System calls | `svc_os.h`, `svc_os_posix.c` | One table. The tests use `test/fake.c` in its place |

No third-party code is used.

## Threads

The **services thread** owns all state and never waits for a slow call. It sleeps in `poll` on kernel events, the stock
sockets, `wpa_supplicant` events and the headset keys. The **worker** runs one job at a time and may
wait: requests to `sys_server`, scripts, unmounts, hashing, saving. The next job starts only after the
services thread has taken the result. So only what other threads read needs a lock.

Both run at nice 5. When nothing happens the thread wakes every 10 s.

## Rules that protect something

- **Hearing.** An unplug event goes out in the same call that reads it from the kernel. Line-out is
  switched off before that event, when a plug goes out and also when one goes in. Volume is 0 until the settings are loaded. A reset never raises the volume. A
  volume command from a DLNA phone is ignored.
- **The card.** The worker mounts it itself with `mount(2)` (vfat, then exfat), because the stock `sys_server`
  answers OK when a mount is only queued. So when the job is done the mount is done.
  A card found mounted at start was mounted by a program before us and may have been changed since: it is unmounted and mounted anew.
  It is never mounted here and lent to a computer at the same time. `lun/file` is set only
  after a real unmount. We mount only after it reads back empty. This also holds when our program died in storage mode.
  A card that was pulled is unmounted even if it is back before we look. An eject tries the unmount five times, 0.3 s apart.
- **Power off always comes.** If a job hangs on a bad card, the services thread halts the player itself 40 s
  after the shutdown began, without writing to the card again.
- **adb.** A development build keeps the `adb` function in every USB mode, refuses to switch without the
  file `/data/hibyui/allow_usb`, and goes back to adb alone when no computer answers in 20 s. Build
  with `-DSVC_RELEASE` for the other behaviour.
- **Passwords.** Only the derived key goes to `wpa_supplicant`, as hex. The password is wiped from memory.
  A new network is saved only after it worked.
- **Shell.** No text from outside reaches one. Addresses must match `XX:XX:XX:XX:XX:XX`. Receiver names are fixed.
- **The stock player.** If it is running, its socket is left alone and radio calls fail.

## Gates

These files must exist before the call works. Without them it returns `CORE_ERR_UNSUPP`.

| File in `/data/hibyui/` | Call | Until |
|---|---|---|
| `allow_usb` | `svc_usb_set_mode` (development build; going back to charging is always allowed) | U2, C2 |
| `allow_suspend` | `svc_suspend` | P1 |
| `/ui_data/real_sleep` (not in that folder) | sleep by itself after 60 s, see [SLEEP.md](../SLEEP.md) | P1, P2 |
| `allow_recovery` | `svc_start_updater` | R1 |

## Numbers we chose

- Low battery: power off after three readings, 10 s apart, at 3.30 V or less, or at 0 % and 3.50 V or less.
  Never while external power is on. The stock player has no such limit, so this needs P4.
- An impossible battery reading (the driver gives 100 % and 8.4 V when it cannot read the chip) counts as unknown after three in a row.
- Sleep timer: after `SVC_EV_SLEEP_DUE` the player fades and powers off. If it does not, we do it after 60 s.
- Power off waits 5 s, or 1 s when the audio is released sooner. It also waits up to 10 s for
  `/tmp/start.ok`, because the stock boot counts a start without it as failed. A job that already runs must end first.
- An update needs 50 % battery or external power.

## Update guard

The stock updater writes the kernel before it checks the system image. It also flashes any partition that the
package names, and runs a program from the package as root. So the guard takes only the plain kind:

- a simple ISO image without a second set of names
- one kernel and one root file system, going to those two partitions
- both MD5 sums right, and sizes and headers that fit this player
- made for `r3pro`, dated 2020-06-30 or later

It refuses a package that names the boot loader, the splash image or user data, and one that contains a file called
`recovery`. An unlisted `UBOOT.BIN`, as in old stock packages, is allowed, because nothing writes it.

The guard looks for `r3pro.upt`, then `update.upt`, on `/mnt/sd_0`, in the same order as the updater. Our own packages must keep to this plain form.

## Differences from the headers and the spec

- `svc_usb_set_mode` does not change `CFG_USB_MODE`. That setting is what the UI offers when a cable is plugged in.
- `svc_bt_enable`, `svc_wifi_enable`, `svc_airplay`, `svc_dlna`, `svc_led`, `svc_bt_set_codec` and `svc_sleep_timer` store their setting.
- `SVC_EV_RELEASE_AUDIO` carries a number, and `svc_audio_released(n)` takes it back. A late answer to an old request
  is ignored. `SVC_EV_RESUMED` follows every request, also one that failed.
- There is no "cancel" for a power off that has begun. If recovery does not start, an error follows and calls work again.
- `svc_http_open` keeps its 5 s limit, but the name lookup comes on top of it.
- `svc_suspend` refuses while Bluetooth, Wi-Fi or a USB mode is on, with a cable or a USB DAC in, and while a sleep timer runs.
  A cable that cannot be read counts as one. The kernel's EBUSY is a failure unless we see a key, a cable or music.
- After every real sleep line out is off: the plug may have been changed, and sleep hides that.
- `CFG_CHARGE_SLOW` does nothing: we do not write charger registers (P3).

## Limits

- A job blocks the ones behind it. The longest normal one is a DHCP request, 15 s.
- Bluetooth does one thing at a time. A second request gets `CORE_ERR_BUSY`.
- No aptX choice, no WEP, no Wi-Fi names with a zero byte, no HTTPS, no proxy.
- AirPlay titles and covers are thrown away. Their format is unknown.
- DLNA titles are not read either.
- While we are a USB DAC and the computer plays, a new live event follows 0.25 s after the engine closes the stream.
- Opening a DLNA track can block the caller: 5 s for the server to answer and 15 s for the first sound. `stop` or a new address from the phone ends it at once.

## Tests

`app/core/services/test/run.sh`. It touches no device. All runs are on the host (a Mac), with ASan and UBSan.

| Test | What it covers | Result |
|---|---|---|
| `test_settings` | every single-byte damage and every cut length, 20000 random files, a failed save, two writers, slow flash | 23063 checks, 0 failed |
| `test_text` | hashes against published values, list and name readers with damaged and random input | 202795 checks, 0 failed |
| `test_logic` | every service against a fake device, and 30000 random steps | 30304 checks, 0 failed (release build: 30298) |
| `test_update` | packages made by the test, each parsed byte changed, 4000 random damages | 7645 checks, 0 failed |
| `test_net` | real sockets and threads: HTTP with redirects of every form, AirPlay, DLNA with a server that trickles, the services loop | 311 checks, 0 failed. Also clean under ThreadSanitizer |

Three stock packages were tried. Version 2.2 is accepted. Version 1.2 is refused as too old. Our copy of 1.7 is refused as cut short.

Eight faults were put into the code on purpose, and the tests caught seven. The one that got through: a Wi-Fi join judged by network name instead
of id. The fake never leaves an old link up with the same name, so that rule is untested.

Not tested anywhere: the Linux-only parts (kernel event socket, key devices, mount, unmount, clock, reboot, USB DAC
device). They compile for MIPS without warnings, and that is all we know.

## Cost

| | |
|---|---|
| Code and constants, MIPS | 125 KB before unused parts are dropped |
| Fixed memory | 57 KB |
| Thread stacks | two of 96 KB reserved. Only touched pages count |
| DLNA while playing | one second of sound, 345 KB for 44.1 kHz stereo, at most 512 KB, plus the decoder |
| Idle, host | 81 wakeups in 10 minutes (fake device), under 1 ms of processor time in 3 s |
| Wi-Fi key, host with sanitizers | 7 to 9 ms. On the player perhaps 0.1 s (a guess) |
| Checking a 50 MB package on the player | perhaps 5 s, mostly reading the card (a guess) |

## Open device checks

| Check | Question for this code |
|---|---|
| C1 | Does our own `mount(2)` work for a FAT32 and an exFAT card, and is `/mnt/sd_0` used? Are names in Chinese, Cyrillic and with accents right? We pass no character set, like the stock command (read in `sys_server`), so the kernel's default decides **(inferred)** |
| C3 | Pull the card and put it back within a second: is it mounted again? Eject while a scan runs |
| P5 | With a job that hangs, is the player off about 40 s after the switch-off? |
| C2, U2 | Does `mass_storage,adb` and `uac_sa,hid,adb` work on this kernel? Only the text exists in the stock player; we never saw it used |
| U2 | Does `/dev/uac_sa` behave as read from the kernel: format call, short reads, stop? |
| U3 | Does an external DAC appear as `USB-Audio` in `/proc/asound/cards`? |
| B1 | Do `BT:ON` and its answers arrive on `/var/run/sys_client`? |
| B1 | What do `/data/bt_list.txt` and `bt_scan.txt` look like? The reader takes several shapes. An unknown device kind counts as audio |
| B3 | Which codec is used when `audio.conf` has no `DefaultCodec` line? "Automatic" leaves such a file alone |
| B4 | Is a Bluetooth remote a Bluetooth input device? Do track names arrive? |
| W1 | Does a join work, with one DHCP client running and not two? |
| W2 | Are the DLNA sockets in `/`? The names are relative, so this is inferred. Is the position reply `position@length` in seconds? |
| W2 | What does the AirPlay program do when we close its socket? |
| P1 | Suspend and resume |
| P4 | Are the low-battery limits right? |
| K1, K2 | Headset key codes, and whether the jack events arrive within the time we need |
| P5 | LED patterns 6 (charging) and 8 (full) |
| R1 | Does `recovery` in `/proc/jz/reset/reset` start the updater? |
| R3 | Is waiting for `/tmp/start.ok` enough to keep the boot mark clean? |
