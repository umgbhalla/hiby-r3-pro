# Checks still needed on the real player

Date: 2027-01-01. Owner: core-contract. Collected from the 50 reports in `docs/re/` and from the choices in [CORE-SPEC.md](CORE-SPEC.md). Only the agent or person who holds the device runs these. **None of them has been run by the author;** checks that were run since carry a "Result" line. Expected results come from reading the kernel and the stock programs, so a different result is a finding, not a mistake by you.

Worst possible harm comes first: ears, then the player itself, then wrong sound, then missing features.

## Before you start

- Ask the owner before any row marked **SOUND**. Headphones out of both jacks, always, also for the silent rows.
- One agent on adb at a time. Check the bus.
- Write results into the session folder under `dumps/` (ignored by git). They can hold names, addresses and serial numbers: never publish them.
- The stock player must not hold the sound device. With our development player installed it does not run. If it does run, freeze it with `kill -STOP`; never kill it alone, that reboots the player.
- **Never** write to `reg_w`, mtd devices, eFuse or `/proc/jz/reset` except where a row says so.

Set up once on the Mac, in the project folder:

~~~sh
A=third_party/platform-tools-dl/platform-tools/adb
q() { "$A" shell "$*" </dev/null | tr -d '\r'; }
# helpers on the player, in RAM
cat > /tmp/h.sh <<'E'
D=$(dirname $(find /sys/devices/platform -name reg_r | grep 0048 | head -1))
rr() { for r in "$@"; do echo $r > $D/reg_r; cat $D/reg_r; done; }
vol() { amixer -q -c 0 cset name='Left Playback Volume' $1
        amixer -q -c 0 cset name='Right Playback Volume' $2; }
port() { amixer -q -c 0 cset name='Output Port Switch' $1; }
quiet() { aplay -q -D hw:0,0 -t raw -f S24_LE -c 2 -r $1 -d $2 /dev/zero; }
E
"$A" push /tmp/h.sh /tmp/h.sh
~~~

`quiet` plays digital silence. `rr 15 16 7` prints left volume, right volume and the mute register, in hex. Ports: 0 S/PDIF, 2 is 3.5 mm, 3 is 2.5 mm, 5 is off.

## Group 1. Hearing

These decide whether any sound may be played at all. Do them in this order.

| Id | Sound | Question |
|---|---|---|
| S1 | no | Does a stream start reset the volume to loudest? |
| S2 | no | Does a port change? |
| S3 | no | Is it the DAC we think it is? |
| S4 | **yes** | Which channel is which, and how loud is each step? |
| S5 | **yes** | Are there clicks at start, stop and port changes? |
| S6 | **yes** | Does the 2.5 mm jack follow the volume on both chips? |
| S7 | no | Is it quiet after our program dies? |

**S1. Volume after a stream start** (k07, k09, p36)

~~~sh
q '. /tmp/h.sh; port 2; vol 200 180; echo before; rr 15 16 7
quiet 44100 4 & sleep 1; echo playing; rr 15 16 7
vol 200 180; echo rewritten; rr 15 16 7
wait; sleep 1; echo stopped; rr 15 16 7'
# then ten starts in a row
q '. /tmp/h.sh; for i in 1 2 3 4 5 6 7 8 9 10; do vol 200 180; quiet 44100 2 & sleep 1; rr 15 16; wait; done'
~~~

Expected if the kernel is right: `REG[f]=c8`, `REG[10]=b4` while playing. Expected if our suspicion is right: both 0, the loudest. "Rewritten" must show c8 and b4 in either case. "Stopped" should show fe, fe and the lowest bit of register 7 set.

- Zero while playing: keep the full start sequence for ever.
- c8 and b4 in all runs: `settle_ms` may drop to 50. The second write stays.
- "Rewritten" is wrong: **stop. No analog sound until this is understood.**
- The values may come from the kernel's copy of the registers, not from the chip **(inferred)**. S4 confirms with a meter.

**Result, measured 2027-01-02, jacks empty, digital silence:** the volume survives a start. Once at 4 s, ten starts at 44100 (read after 0.15 s and 1 s), one each at 96000 and 192000: always c8 and b4, register 7 = 0. Stopped: fe, fe, 1. These are register reads through the kernel; the analog level is still unmeasured. Keep the full start sequence until S4.

**S2. Volume after a port change** (k07, verify-a)

~~~sh
q '. /tmp/h.sh; port 2; vol 200 200; for p in 3 2 2 3 2; do port $p; echo port $p; rr 15 16 7; done; port 5'
~~~

Expected on the ES9218P: a register table that starts quiet (ff, ff, mute bit set), and not c8. The table is written past the kernel's copy, so an old value may be shown. 0, 0 means the ES9219 behaviour: loudest and unmuted.

**Result, measured 2027-01-02:** ff, ff and register 7 = 1 after each of the five changes (3, 2, 2, 3, 2), so quiet and muted. With port 5 all three read 0 because the DAC has no power; the mixer then shows 0 too, so never take over a volume from it.

**S3. Which DAC** (k08, k27)

~~~sh
q 'find /sys/devices/platform -name dac_choice -exec cat {} \;; dmesg | grep "DAC is"; amixer -c 0 contents'
~~~

Expected: `0`, then `DAC is es9218` once per port change, then seven controls with `Output Port Switch` 0 to 6. `1` or `es9219`: update the mixer code before going on.

**Result, measured 2027-01-02:** `dac_choice` 0 and seven controls as expected, so ES9218. The "DAC is" line was not in the kernel log any more.

**S4. First sound: channel order and steps** (p36, k07) — **SOUND**

Nothing in the ears. Use a line input or a meter on the 3.5 mm jack. The file is at -40 dB and the register adds another 50 dB.

~~~sh
python3 - <<'E'
import wave,math,struct
f=wave.open('/tmp/left.wav','wb'); f.setparams((2,2,44100,0,'NONE',''))
f.writeframes(b''.join(struct.pack('<hh',int(328*math.sin(2*math.pi*1000*i/44100)),0) for i in range(44100*20)))
E
"$A" push /tmp/left.wav /tmp/left.wav
q '. /tmp/h.sh; port 2; vol 255 255; aplay -q -D hw:0,0 /tmp/left.wav & sleep 1; vol 255 255
for v in 200 180 160 140 120 100; do vol $v 255; sleep 2; done; vol 255 255; wait; port 5'
~~~

Expected: tone on the left only, each step 10 dB louder. The mixer's "Left" must be the left channel. If it is on the right, swap in `output/`. Once this is right, measure 100 to 0 in the same way into a meter, not into ears: 0.5 dB a step, about 2 V rms for a full-scale file at 0 on the 3.5 mm jack **(inferred from the chip mode)**.

**S5. Clicks** (k06, k05, k08) — **SOUND**

Record the line input while running 20 starts and stops of silence, then 10 port changes 2 to 3 and back.

~~~sh
q '. /tmp/h.sh; port 2; for i in $(seq 20); do vol 255 255; quiet 44100 1; done; for i in $(seq 10); do port 3; port 2; done; port 5'
~~~

Expected: clicks below the level of quiet music. The kernel toggles the FPGA reset line at every rate change, which may click. Louder: try holding the stream open between tracks.

**S6. Balanced output** (k07, k09) — **SOUND**

Repeat S4 with `port 3` and a 2.5 mm meter lead. Expected: both halves of each channel follow the steps. If one half stays at a fixed level, the second chip is not being written: **do not offer the 2.5 mm jack.**

**S7. Our program dies while playing**

Once the output code exists, play the -40 dB file through it with register 120, then `kill -SEGV`, and a second time `kill -KILL`. Read `rr 15 16 7` after each.
Expected: ff or fe on both channels within 1 s.

## Group 2. Losing the player or its data

| Id | Sound | Question |
|---|---|---|
| R1 | no | Does recovery start? |
| R2 | no | Does recovery restore stock? **Writes flash** |
| R3 | no | Does the boot mark survive power off? |
| R4 | no | Does USB boot mode answer? |
| C1 | no | Are cards mounted without the stock player? |
| C2 | no | Is storage mode safe for the card? |
| P1 | no | Does sleep work, and does sound come back? |
| P2 | no | What wakes it? |
| P3 | no | What do the charge settings really do? |
| P4 | no | Is the battery reading believable? |

**R1. Recovery starts** (b46, b47, k14). No card in the slot. Power off, hold Volume+ and press Power. Expected: an updater screen that asks for a card, nothing written. Then hold Power for 10 s. Also read the key's raw level in normal running, because U-Boot accepts 0 to 100 and Linux only 0 to 19: `getevent -l` while pressing Volume+ must show code 115. Until R1 passes, nothing may be flashed.

**R2. Recovery restores stock** (b47). Needs the owner's yes: this writes the kernel and the root filesystem. Battery above 60%, charger in, card with only the unchanged stock 2.2 `r3pro.upt`, check its sha256 first. Expected: progress, restart, stock player. Take the card out at once, or it flashes again. A package with date before 2020-06-30 or a version starting with 1 is refused (read in code).

**R3. Boot mark** (b46, b48, k22). `q 'dmesg | grep -i signature; ls /tmp/start.ok'`. Expected: `clear SIGNATURE` and the file, which shows the last boot script ran. To see whether the mark outlives a power cut needs a boot that stops early: **skip it** unless a loop is being debugged.

**R4. USB boot mode** (b50, k28). Owner's yes. Player off, hold Previous, plug in USB. Expected on the Mac: USB id `a108:1000`. Send nothing. Hold Power for 10 s to leave. A last resort for rescue; not needed for the player.

**C1. Cards without the stock player** (p33, b48, p45)

~~~sh
q 'grep mmc /proc/mounts; ls /mnt; ls -l /var/run/sys_server /var/run/sys_client'
# take the card out, wait 3 s, run again; put it back, wait 5 s, run again
~~~

Expected: `/mnt/sd_0` there, gone, there again, mounted by `early_mount` or `sys_server`. If it does not come back, `services` must send `MOUNT:MOUNT` itself. Note the filesystem type and the mount options.

**C2. Storage mode** (k17, p39). Use a card with nothing of value. This drops adb, so it returns by itself after 60 s.

~~~sh
cat > /tmp/usb.sh <<'E'
U=/sys/class/android_usb/android0
umount /mnt/sd_0 || exit 1
set_usb() { echo 0 > $U/enable; echo $1 > $U/idVendor; echo $2 > $U/idProduct; echo $3 > $U/functions; echo 1 > $U/enable; }
echo 1 > $U/f_mass_storage/lun/ro || exit 1
echo /dev/mmcblk0p1 > $U/f_mass_storage/lun/file
set_usb 32bb 0101 mass_storage; cat $U/f_mass_storage/lun/file > /tmp/usb.log
sleep 60; cat $U/state >> /tmp/usb.log
echo > $U/f_mass_storage/lun/file; echo 0 > $U/f_mass_storage/lun/ro
set_usb 18d1 d002 adb; mount /dev/mmcblk0p1 /mnt/sd_0
E
"$A" push /tmp/usb.sh /tmp/usb.sh; q 'setsid sh /tmp/usb.sh </dev/null >/dev/null 2>&1 &'
~~~

Expected: the Mac shows a read-only disk within 10 s, `CONFIGURED` in the log, and adb back after about 70 s. If the card has no partition table use `/dev/mmcblk0`. If adb does not return, restart the player; our boot script turns it on.

**P1. Sleep** (k06, p43, k22). With our player running, use the steps in [SLEEP.md](SLEEP.md) instead. This one is the bare kernel. adb drops. Unplug USB right after starting it.

~~~sh
cat > /tmp/sleep.sh <<'E'
. /tmp/h.sh
port 5; sleep 8; cat /proc/uptime; hwclock -r
echo mem > /sys/power/state
echo woke; cat /proc/uptime; hwclock -r; port 2; vol 255 255
quiet 44100 12 & sleep 2; cat /proc/asound/card0/pcm0p/sub0/status; sleep 5; cat /proc/asound/card0/pcm0p/sub0/status
wait; port 5; dmesg | tail -40
E
"$A" push /tmp/sleep.sh /tmp/sleep.sh; q 'setsid sh /tmp/sleep.sh </dev/null >/tmp/sleep.log 2>&1 &'
# wait 30 s, press Power once, plug in, then
q 'cat /tmp/sleep.log'
~~~

Expected: clock and uptime both move on by the time asleep (this kernel counts sleep in `/proc/uptime`, read in code), so only `dmesg` shows that it slept, and `hw_ptr` grows by about 220500 in 5 s. If `hw_ptr` stands still, the FPGA was not turned on again after sleep: route through port 5 first, or keep sleep off. The screen may stay dark, because this does not use the display module.

**P2. What wakes it, and power on by USB** (p43, k11, k13). During a P1 sleep try: touch, play, volume, plugging in USB, plugging in headphones, a card, the clock alarm. Expected (kernel code): Power, USB, card and alarm do; touch, play, volume and headphones do not. Also write down what happens when USB power arrives with the player off.

**P3. Charge settings** (p43, k11). Writing these changes the power chip, so this row only reads.

~~~sh
q 'cd /sys/class/power_supply/usb; grep . online voltage_now current_now charge_control_limit_max constant_charge_current_max 2>/dev/null'
~~~

Expected: limits 500 on a computer. Stock writes 10 or 100 for "no charging", values the kernel seems to ignore. Read only. Nothing is written until the owner asks for slow charging and agrees to a test.

**P4. Battery** (k12, k11). `q 'for i in 1 2 3; do cd /sys/class/power_supply/battery; grep . capacity voltage_now status; sleep 10; done'`, full and nearly empty. Expected: 3.3 to 4.2 V, steady, falling with use. 8.4 V with 100% is the error value. Write down the level at which it turns itself off: no low-battery shutdown was found in the stock player, so ours must do it.

## Group 3. Right sound, no stutter

| Id | Sound | Question |
|---|---|---|
| L1 | no | Which rates run at the right speed? |
| L2 | no | May a program use real-time scheduling? |
| L3 | no | What can the CPU decode? |
| L4 | no | Does music survive the UI? |
| L5 | no | How much memory and flash is free? |
| D1 | **yes** | How is native DSD packed? |
| D2 | **yes** | Does DoP get through? |
| D3 | **yes** | Noise when DSD stops or changes to PCM? |
| O1 | no | Kernel delays |
| O2 | **yes** | S/PDIF |

**L1. Rates** (k04, k06, k09)

~~~sh
q '. /tmp/h.sh; port 2; vol 255 255; S=/proc/asound/card0/pcm0p/sub0
for r in 32000 44100 48000 88200 96000 176400 192000 352800 384000 22050 64000; do echo rate $r
quiet $r 14 & sleep 2; grep -E "hw_ptr|trigger" $S/status; cat /proc/uptime; sleep 10
grep hw_ptr $S/status; cat /proc/uptime; grep -E "period|buffer" $S/hw_params; wait; done; port 5'
~~~

Work out (second hw_ptr - first) / (second uptime - first). Expected: the named rate within 2% (the pointer moves in whole periods) for the first nine. 22050 runs at a wrong rate. 64000 is refused. Any of the first nine that is off goes on the resample list in `out_pick_rate`.

**L2. Real-time scheduling** `q 'chrt -f 10 true; echo $?; cat /proc/sys/kernel/sched_rt_runtime_us'`. Expected: 0 and 950000. An error: the audio thread stays normal at nice -15, and L4 matters more.

**L3. Decoding speed.** Needs the host test decoder built for mips (owner: core/test). Decode 60 s of each file with no output and time it with `time`: FLAC 16/44, 24/96, 24/192; MP3 320; AAC; Opus; APE high; DSD64 and DSD128 to 88.2 kHz; then FLAC 24/96 with EQ and tone on. Expected, from published tests on related chips: MP3 under 10%, FLAC 16/44 under 5%. Need: under 60% of real time for anything we offer. This sets the 96 kHz EQ limit and which DSD rates convert.

**L4. Together.** Play FLAC 24/96 with a null-volume stream (registers at 255) while a list scrolls for 10 minutes, and again during a library scan. `q 'top -b -n 3; cat /proc/interrupts'`. Expected: 0 in `underruns`, list at 59 fps. 59 fps was measured without audio running.

**L5. Space.** `q 'free; cat /proc/meminfo; df -h / /data /tmp; ls -la /data/hibyui; time dd if=$(find /mnt/sd_0 -name "*.flac" -size +20000k | head -1) of=/dev/null bs=64k count=300'`. Expected: about 35 MB available, 9 MB free on `/`, over 5 MB/s from the card. Below 15 MB free on `/data`: lower the index limit.

**D1. Native DSD** (k05, p36, p37) — **SOUND** from the stock player; headphones out, volume at minimum.

Boot the stock player (see `AGENTS.md`), set DSD output to native, play DSD64, DSD128 and DSD256 files. For each:

~~~sh
q 'P=/proc/asound/card0/pcm1p/sub0; cat $P/hw_params; cat /proc/uptime; grep hw_ptr $P/status; sleep 10; cat /proc/uptime; grep hw_ptr $P/status'
~~~

Expected by the code: 2 channels, rates 88200, 176400, 352800. The sum does not fit: 88200 frames of 4 bytes is half of what DSD64 needs. So the frames per second from `hw_ptr` decide. 88200: 32 bits a channel somewhere, or only half the data is sent. 176400: the "rate" is half the real one. For the byte order, capture 5 s with `strace -f -p $(pidof hiby_player) -e trace=write,ioctl -s 64 -o /tmp/dsd.txt` and compare the bytes with the file. Then fill `dsd_native_layout`. Until then `out_dsd_ok` refuses native.

**D2. DoP** (k06, k07) — **SOUND**. Make a DoP file of a 1 kHz DSD64 tone at -40 dB with the host test of `dsd_pack_dop` (24 bits in a 32-bit word, 176400 Hz). Register at 200, line input connected: `aplay -D hw:0,0 -t raw -f S24_LE -c 2 -r 176400 /tmp/dop.raw`. Expected if it works: a clean tone. If not: steady hiss, the same whatever the tone **(inferred)**. In that case hide DoP for the analog jacks.

**D3. DSD idle** (k05, k06) — **SOUND**. After D1, record the line input over: DSD start, pause, stop, DSD to PCM and back. The kernel fills the buffer with 0x69 and leaves the stream running until it is closed. Expected: no click above quiet music.

**O1. Delays** (k06, k05, k09)

~~~sh
q '. /tmp/h.sh; t() { a=$(cut -d" " -f1 /proc/uptime); "$@"; echo $* from $a to $(cut -d" " -f1 /proc/uptime); }
t port 2; t port 3; t quiet 44100 1; t quiet 96000 1; t port 5'
~~~

Expected, after taking off the 1 s of silence: a port change about 0.1 s; a first start some tens of ms more, with the whole system stopped while the FPGA loads. Watch the screen while it happens: a frozen frame longer than 50 ms means we should load it while the screen is static.

**O2. S/PDIF** (k10, p36) — **SOUND** at the receiver. Receiver's volume down.

~~~sh
q '. /tmp/h.sh; port 0; cat /sys/class/switch/spdif/state; S=/proc/asound/card1/pcm0p/sub0
for r in 44100 48000 96000 192000; do echo $r; aplay -q -D hw:1,0 -t raw -f S24_LE -c 2 -r $r -d 14 /dev/zero & sleep 2
grep hw_ptr $S/status; cat /proc/uptime; sleep 10; grep hw_ptr $S/status; cat /proc/uptime; wait; done; port 5'
~~~

Expected: right speed as in L1, and the receiver shows the same rate. The kernel never sets this clock itself, so a wrong rate is likely. Then play `left.wav` on `hw:1,0`. Order matters: port 0 first. Card 0 and card 1 cannot play together; the second one should get an error.

## Group 4. Connections

| Id | Sound | Question |
|---|---|---|
| B1 | no | Does Bluetooth start without the stock player? |
| B2 | **yes** | Can stock `aplay` carry the sound? |
| B3 | no | Which codecs work? |
| B4 | no | Do remote keys and track names work? |
| W1 | no | Wi-Fi join without the stock player |
| W2 | **yes** | AirPlay and DLNA |
| U2 | **yes** | USB DAC mode |
| U3 | **yes** | External USB DAC |

USB storage is C2, above.

**B1.** (p40, k24) `q 'ls -l /tmp/bt_init_ok /var/run/sys_server; cat /sys/class/rfkill/rfkill0/state; hcitool dev; ps | grep -E "bluetoothd|bt-"'`. Expected: the file, the socket, state 1, one address (private, do not publish), `bluetoothd` running. Then `q 'timeout 20 bt-adapter -d -p /tmp/scan.txt; cat /tmp/scan.txt'` with a headset in pairing mode: note the exact format, `services` parses it.
**B2.** (p40, p36) — **SOUND** in the headset; keep it off the ears. Pair with `bt-device -c ADDR`, connect with `bt-connect -c ADDR`.

~~~sh
q 'printf "%s\n" "</usr/share/alsa/alsa.conf>" "pcm.bt {" " type bluetooth" " bdaddr ADDR" " profile a2dp" "}" > /tmp/bt.conf
ALSA_CONFIG_PATH=/tmp/bt.conf aplay -v -D bt -t raw -f S16_LE -c 2 -r 44100 -d 10 /dev/zero'
~~~

Expected: runs for 10 s, prints the period (stock asks for 32 frames, which looks wrong) and no error about a missing library. Then `left.wav` at low headset volume. Stock writes the block into `/etc/asound.conf` instead; do that only if the variable is ignored. Also see whether the headset's own volume buttons change anything here, and measure the CPU with LDAC.

**B3.** (p40, k24) For each of `SBC AAC LDAC_ABR LDAC_HQ UAT_600`: `bt_codec NAME`, reconnect, B2 again, `grep DefaultCodec /etc/bluetooth/audio.conf`. This edits a file in flash, so do it once. Expected: all but aptX work; aptX needs `libavm.so`, which is not in the image: `q 'find / -name "libavm*" -o -name "libbt-aptx*"'`.

**B4.** (p40) With a headset connected, `getevent -l` while pressing its buttons. Expected: an input device with play, next, previous. If there is none, the keys arrive on a socket and `services` must listen there. Track names need our code.

**W1.** (p41, k25) `q 'sh /sbin/wifi_on.sh; sleep 5; ls /var/run/wpa_supplicant; wpa_cli -i wlan0 scan; sleep 4; wpa_cli -i wlan0 scan_results | wc -l; ifconfig wlan0 | grep -c inet'`. Expected: `wlan0` socket, more than 1 line. Look for 5 GHz networks. Then join one with our code and a password that has a quote and a space in it. Also check that the address of the chip is the unit's own and not `00:90:4c:c5:12:38`, the default.

**W2.** (p41) — **SOUND**. Needs our code to listen on `/var/run/airplay_socket_server`. First only the start: `q '/sbin/shairport_on.sh Player; dmrd -f Player & sleep 5; ps | grep -E "shairport|dmrd"; cat /data/dlna_result.txt; netstat -ln'`. Expected: both run, `dlna_success_init`, the phone lists "Player". Note the ports and where `dmr_control` was made. Stop with `/sbin/shairport_off.sh; killall dmrd`.

**U2. USB DAC mode** (k17, k18, p39) — **SOUND** later. Like C2, with this in place of the storage lines, and the class values `echo 239 > $U/bDeviceClass; echo 2 > $U/bDeviceSubClass; echo 1 > $U/bDeviceProtocol` before `set_usb 32bb 0004 uac_sa,hid`. Expected on the Mac: an output named HiBy in `system_profiler SPAudioDataType`, 32 to 384 kHz. Reading `/dev/uac_sa` needs our code: check that ioctl 1 gives format, rate and 32, that a rate change gives one failed read, and that closing the program while the Mac plays does not hang. Sample order for raw DSD from the computer stays untested until D1.

**U3. External USB DAC** (p36) — **SOUND** at the DAC. Needs a USB-C adapter for devices. adb is gone while it is in, so log first:
`q 'setsid sh -c "sleep 20; cat /proc/asound/cards /proc/asound/card*/stream0; ls /dev/snd; amixer -c 3 contents" >/tmp/host.log 2>&1 </dev/null &'`, swap the cable within 15 s, swap back, read the log. Expected: card 3 (fixed in the stock player; do not rely on it, find it by name), a list of rates, a volume control.

## Group 5. Small things

None of these makes sound or can do harm.

| Id | Report | Command | Expected |
|---|---|---|---|
| K1 | p33, k11, k14 | `getevent -l`; press every key, then the headset button; then `find /sys -name earpods_adc_sw` | 114, 115, 163, 164, 165, 116. Headset codes are unknown: note them |
| K2 | p36, k11 | `for j in headset lineout balance spdif i2s; do echo $j $(cat /sys/class/switch/$j/state); done` with each plug | the plugged one turns to 1 within 0.1 s. See whether `lineout` ever does |
| K3 | k13, p33 | `getevent -lt` while dragging | about 30 reports a second, x 0 to 359, y 0 to 479. The direction is known: upright |
| K4 | k16 | `find /sys -name orientation_status`, cat it in four positions | four values. Only for screen rotation, which is the UI's |
| P5 | k15 | `cd /sys/bus/i2c/devices/2-0030; for i in 0 1 2 3 4 5 6 7 8 9; do echo $i > led_pattern; sleep 2; done; echo 0 > led_pattern` | ten patterns; note which is off and which is charging |
| P6 | k23 | `date; hwclock -r`, power off for 10 minutes, again | clock kept going. 2014 means it was lost |
| P7 | p43 | `cat /sys/class/backlight/pwm-backlight.0/brightness` at the slider ends | 14 to 255, 0 is off. Display code, measured already in part |
| T1 | toolchain | push any `core/test` program built for mips to `/tmp`, run it there | same output as on the host. Nothing from this compiler has run the decoders' arithmetic on this CPU yet |

## Already known on this unit

Panel refresh, frame rate, buffer layout and touch direction are measured in [MEASURED-DISPLAY.md](MEASURED-DISPLAY.md). Our player starts from `/ui_data/player` with adb kept. `/ui_data` did not exist before. `dac_choice` was reported as 0. The partition backup matches the player.

## Where every report went

| Report | Checks | Report | Checks |
|---|---|---|---|
| k01 to k03 display | measured | p29 main loop | none: stock code we replace |
| k04 I2S | L1 | p30, p31 stock UI and themes | none |
| k05 PCM and DSD | D1, D3, O1 | p32 stock display code | measured |
| k06 FPGA | S5, P1, L1, D2, O1 | p33 touch and keys | K1, K3, C1 |
| k07 ES9218 | S1, S2, S4, S6, D2 | p34 stock database | none: we do not use it |
| k08 CS43131 | S3; else not this unit | p35 decoders | L3 |
| k09 mixer | S1, S2, S3, L1 | p36 output and volume | S1, S4, D1, B2, O2, U3, K2 |
| k10 S/PDIF | O2 | p37 EQ and DSP | L3, D1 |
| k11 power chip | P2, P3, P4, K1 | p38 settings | none: our own file |
| k12 fuel gauge | P4 | p39 USB modes | C2, U2 |
| k13 touch | K3, P2 | p40 Bluetooth | B1 to B4 |
| k14 keys | K1, R1 | p41 network | W1, W2 |
| k15 light | P5 | p42 test mode | none: our boot script starts adb |
| k16 motion sensor | K4 | p43 power | P1 to P4, P7 |
| k17 USB gadget | C2, U2 | p44 languages | none: UI |
| k18 USB audio | U2 | p45 files | C1 |
| k19 flash | none: we only write files | b46 U-Boot | R1, R3 |
| k20 clocks | L1, O2 | b47 recovery | R1, R2 |
| k21 DMA | L1, O1 | b48 boot scripts | R3, C1 |
| k22 reset and sleep | R3, P1 | b49 FPGA image | none: stock kernel loads it |
| k23 clock | P6 | b50 USB boot | R4 |
| k24 Bluetooth driver | B1, B3 | k27 board | S3 |
| k25 Wi-Fi driver | W1 | k28 eFuse, serial | R4; never write fuses |
| k26 /proc/jz | none needed | | |

Left out on purpose: questions about how the stock program works inside (its themes, database columns, menus, hidden pages, Tidal, Qobuz and MQA secrets), about other models and older firmware, and about unused kernel code. None of them changes what we build.
