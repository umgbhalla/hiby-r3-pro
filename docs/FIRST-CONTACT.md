# First contact: read-only runbook (macOS)

Date: 2027-01-01. Role: synth. This is for a HiBy R3 Pro, R3 Pro Saber or R3 Pro Saber 2022 on **stock firmware 2.2**.

**Goal:** find out which player this is, whether its backup is good, and how fast its screen refreshes. Nothing is opened and nothing is flashed.

**What "read-only" means here**

- Every command sent to the player only reads. None writes a file, changes a setting or touches flash.
- One step on the player's screen turns adb on. It lasts until restart and is not saved (inferred).
- The player itself writes a little to its own flash at every normal boot. We cannot prevent that.

**Status of this unit**

- The team log says adb already worked on 2027-01-01, and a full backup was made. Its files are now in two places; see section 1 of [RESEARCH.md](RESEARCH.md). All six hashes still match.
- The results of steps 3 to 5 were not in anything I read.
- This exact script has not been run on the device.
- Only one person or agent should use adb at a time.

## Stop conditions

Stop, unplug USB and write down what you saw if:

- the player is hot, swollen, or smells
- the screen shows "Updater", "Upgrading" or "Insert TF". **If a progress bar is moving, do not cut power or unplug; wait for it to finish**
- the Mac shows USB ID `a108:1000`. Send nothing. Unplug, hold Power for 10 s, then start normally
- macOS offers to initialise or repair a disk. Choose **Eject** or **Ignore**
- the chip is not X1000, or the partition table differs from step 3
- `id` does not show `uid=0`
- the player restarts twice by itself
- any read reports an I/O error. Do not retry with repair tools

**Never do these in this session**

- Hold Volume+ or Previous while powering on or plugging in.
- Run adb `push`, `install`, `sync`, `remount`, `root`, `reboot` or `sideload`.
- Use `>` inside a command sent to the player.
- Run `nandwrite`, `flash_erase`, any `ubi` tool, `devmem`, `fw_setenv`, `amixer cset`, `mount` or `kill`.
- Read or write the DAC files `reg_r` and `reg_w`, or anything in `/proc/jz/reset`.
- Stop `hiby_player`. The player would reboot.

## Step 0: prepare

On the player:

1. Charge above 50%.
2. Photograph the front, back and left edge.
3. Power off, **remove the microSD card**, and start normally. With a card inserted, step 2 would copy a database to it.
4. Open Settings > About and note the firmware version. **If it is not 2.2, stop:** the steps below were worked out for 2.2 only.

On the Mac, in one Terminal window that you keep open. If the project is elsewhere, change the first line:

```sh
PROJ="$HOME/hub/hiby-r3-pro"
ADB="$PROJ/third_party/platform-tools-dl/platform-tools/adb"
S="$PROJ/dumps/session-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$S" && cd "$S" && pwd
codesign -dv --verbose=2 "$ADB" 2>&1 | grep TeamIdentifier
git -C "$PROJ" check-ignore -v "$S/test.txt"
```

Expected:

- `TeamIdentifier=EQHXZ8M8AV`, which is Google. If the file is missing, download Google's platform-tools for Mac and set `ADB` to it.
- A last line naming `.gitignore`. **If it prints nothing, stop.** The results could be published, and they contain serial and hardware addresses.

## Step 1: USB before adb

With the player unplugged:

```sh
system_profiler SPUSBHostDataType > usb-before.txt
```

Plug in the fully started player, wait 10 seconds, then:

```sh
system_profiler SPUSBHostDataType > usb-after.txt
diff usb-before.txt usb-after.txt
```

| Result | Meaning | Next |
|---|---|---|
| `32bb:0101` | Storage mode | Step 2 |
| `32bb:0004` | USB DAC mode | Step 2 |
| `18d1:d002` | adb is already on | Skip the taps; go to the check in step 2 |
| `18d1:0d02` | Dock mode | Step 2 |
| `a108:1000` | Chip boot mode | **Stop** |
| Nothing | Charge-only cable, or not fully started | Try a data cable, then USB-A to C or a hub. Allow the accessory if macOS asks |

macOS may print the two halves separately, as Vendor ID and Product ID. The IDs come from the firmware code; only the adb one is reported as seen on this unit.

## Step 2: turn on adb

1. Confirm the microSD card is out.
2. Open Settings > About.
3. Tap the **title word "About"** at the top ten times. Stay to the right of the Back button. Do not tap the logo or the build date.
4. Expect the message "Test mode turn on".

```sh
"$ADB" devices -l
"$ADB" shell id
```

Expected: one line ending in `device ...`, then `uid=0`.

| Result | Meaning |
|---|---|
| `uid=0` | Continue |
| Empty list | Unplug and reconnect once. Do not change the USB mode in settings |
| `unauthorized` or `offline` | **Stop** and record it |
| Two devices | Unplug the other Android device |

Define a helper. It saves each answer on the Mac and shows it:

```sh
q() { local n="$1"; shift; "$ADB" shell "$*" </dev/null 2>&1 | tr -d '\r' | tee "$n.txt"; }
```

## Step 3: is this the right device?

```sh
q cpu 'cat /proc/cpuinfo'
q version 'cat /proc/version'
q mtd 'cat /proc/mtd; ls -l /dev/mtd*'
```

Expected kernel: `Linux version 3.10.14`, built `Feb 7` `2023`. Expected partitions:

```
mtd0: 00080000 00020000 "uboot"
mtd1: 00280000 00020000 "logo"
mtd2: 00600000 00020000 "kernel"
mtd3: 00700000 00020000 "recovery"
mtd4: 04000000 00020000 "rootfs"
mtd5: 03000000 00020000 "data"
```

| Result | Decides |
|---|---|
| All match | Continue |
| Different kernel date | Save it and continue to step 4 only. The display and audio findings may not apply |
| Different partitions or chip | **Stop** |

## Step 4: which revision?

```sh
q dac 'find /sys/devices/platform -name dac_choice -exec cat {} \;'
q dmesg-dac 'dmesg | grep -iE "dac|cs43131|es921|hbc"'
```

| `dac_choice` | Meaning | Decides |
|---|---|---|
| `1` | CS43131: **Original** R3 Pro | Trace the CS43131 driver before writing any audio code |
| `0` | ES9218P or ES9219C: **one of the Sabers** | Use the audio rules in [RESEARCH.md](RESEARCH.md) |
| Nothing | Unexpected on 2.2 | Audio work is blocked |

Do not decide from error lines. A healthy Saber 2022 log contains errors for both DAC types. The useful line there is `es9218-hifi <-> jz-asoc-aic-i2s mapping ok`.

**Saber or Saber 2022?** Look for this line in `dmesg-dac.txt`:

| Line | Meaning |
|---|---|
| `DAC is es9218` | Saber (2020) |
| `DAC is es9219` | Saber 2022. Changing the output resets volume to the loudest level |
| Neither | Not decided. The output may not have been selected yet, or the log has rolled over |

If neither appears, turn the volume down, plug headphones into the 3.5 mm jack **without wearing them**, and run the second command again. Do not play music: that would need the card. If the line is still missing, use the photos: "Saber" on the left edge means 2020, and a block "HIBY" centred under the screen means 2022.

## Step 5: how fast does the screen refresh?

Keep the screen on. Run this once on a still screen:

```sh
q te-still 'cat /proc/uptime; grep -i vsync /proc/interrupts; sleep 10; cat /proc/uptime; grep -i vsync /proc/interrupts'
```

Then run it again while you scroll a list on the player without stopping:

```sh
q te-scroll 'cat /proc/uptime; grep -i vsync /proc/interrupts; sleep 10; cat /proc/uptime; grep -i vsync /proc/interrupts'
```

Expected: a line named `lcd vsync` with a count that rises. Work out:

**refresh rate = (second count - first count) / (second uptime - first uptime)**

The uptime is the first number on its line.

| Result | Decides |
|---|---|
| About 55 to 65 per second | The panel can support 60 fps. CPU and memory speed still need measuring |
| Clearly lower | 60 fps is not possible with this panel setup. Use the measured rate |
| Clearly higher | Record it. 60 fps may pace unevenly |
| Count does not change | The signal may be off when idle; use the scrolling result |
| No such line | Save all of `/proc/interrupts` and leave it open |

This measures the panel's signal, not how smooth the stock UI is.

## Step 6: save the system facts

```sh
q memory 'cat /proc/meminfo; free; df'
q mounts 'cat /proc/mounts'
q interrupts 'cat /proc/interrupts'
q input 'cat /proc/bus/input/devices'
q fb 'cat /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/bits_per_pixel /sys/class/graphics/fb0/stride'
q sound 'cat /proc/asound/cards /proc/asound/pcm'
q mixer 'amixer -c 0 contents'
q jacks 'cat /sys/class/switch/headset/state /sys/class/switch/balance/state'
q processes 'ps'
q hook 'ls -la /ui_data'
q dmesg 'dmesg'
```

| File | Expected | Decides |
|---|---|---|
| `input` | `GT9XX-TS`, `adc_key`, `gpio-keys` | Which touch and key devices to support. A different touch name is possible on older units |
| `fb` | `360,480`, `32`, `1440` | The display backend matches |
| `sound` | Card 0 `r3pro` with devices 0 and 1 | PCM and DSD paths exist |
| `mixer` | Left and Right Playback Volume, Digital Filter, Output Port Switch | DAC control works as planned. **0 is the loudest volume** |
| `hook` | `No such file or directory` | The start-up hook is free |

`dmesg.txt` contains the serial number and hardware addresses. Keep it private.

## Step 7: is the backup good?

First check the copy on the Mac, then hash the player's four fixed partitions:

```sh
B="$PROJ/dumps/2027-01-01-stock"
shasum -a 256 "$PROJ"/firmware/synth/purge-rescue-mtd0-1/*.bin
for i in 2 3 4 5; do echo "mtd$i"; cat "$B"/parts/mtd$i/*.bin | shasum -a 256; done
cat "$B/SHA256SUMS"
q flash-hash 'for i in 0 1 2 3; do sha256sum /dev/mtd$i; done'
```

If the full files have been put back in `$B`, `(cd "$B" && shasum -a 256 -c SHA256SUMS)` replaces the first two checks.

Expected: all six Mac hashes match the `SHA256SUMS` list, and the player gives these same four:

```
mtd0  547c9046a572...
mtd1  61e3e8d3ce1d...
mtd2  c197da174fd3...
mtd3  7d3b95399b23...
```

| Result | Decides |
|---|---|
| All four match | The backup belongs to this unit and its recovery image is intact. This part of the flashing gate passes |
| mtd3 differs | **All flashing is blocked** |
| Another one differs | Stop and find out why before any write |

mtd4 and mtd5 are in use and change, so they are not compared. The backup is an archive of them, not a guaranteed exact restore.

**Different unit, or no backup?** The hashes above will not match. If step 3 matched, read the fixed partitions twice and compare the copies:

```sh
mkdir -p nand
for i in 0 1 2 3; do "$ADB" pull /dev/mtd$i nand/mtd$i.a.bin; "$ADB" pull /dev/mtd$i nand/mtd$i.b.bin; done
shasum -a 256 nand/*.bin
stat -f '%z %N' nand/*.bin
xxd -l 4 nand/mtd3.a.bin
```

- Each a and b pair must have the same hash.
- Sizes must be 524288, 2621440, 6291456 and 7340032.
- mtd3 must start with `2705 1956`. If it does not, recovery is missing and **all flashing is blocked**.
- Then pull mtd4 (67108864 bytes) and mtd5 (50331648 bytes) once each. mtd5 holds Wi-Fi passwords: never publish it.
- Check that every command says `pull`, never `push`.

## Step 8: finish

1. Tap the About title ten more times. Expect "Test mode turn off".
2. Run:

```sh
"$ADB" kill-server
```

3. Unplug. Power off and start once to confirm the player is normal.
4. Copy the session folder and the backup to a second disk.

## Result sheet

| Item | Value |
|---|---|
| Firmware version and kernel date | |
| `dac_choice` | |
| `DAC is` line | |
| Revision | |
| Refresh rate, still and scrolling | |
| Touch device name | |
| mtd0 to mtd3 hashes match | |
| Anything unexpected | |

## What comes next, and is not part of this runbook

Each of these needs the owner's separate approval:

- starting recovery with Volume+ and Power, **with no card inserted**
- entering USB boot mode with Previous
- running our own program from `/tmp`
- anything that writes flash

See the milestones in [RESEARCH.md](RESEARCH.md).

## Sources

- adb switch, USB IDs, safety rules: [recovery.md](research/recovery.md)
- `dac_choice` and the DAC line: [hw.md](research/hw.md), corrected by [verify-a.md](research/verify-a.md)
- Display signal: [display.md](research/display.md)
- Partition table and recovery checks: [firmware.md](research/firmware.md), [verify-b.md](research/verify-b.md)
- Saber 2022 boot log: [Rockbox topic 54867](https://www.rockbox.org/forums/index.php?topic=54867.0)
