# Player core specification

Date: 2027-01-01. Owner: core-contract. This covers `app/core/`, the engine under the Halo UI.
It replaces the FFmpeg, LVGL and `audio.h` parts of [ARCHITECTURE.md](ARCHITECTURE.md). Its safety rules S1 to S14 still hold.

**Status (2027-01-02).** All parts are written. They build without warnings for the Mac and for the device, and their tests pass on a Mac against made-up kernels, cards and servers. Section 12 says this for each feature. None of these tests has run on the device, and nothing here says that sound works there. The one figure from the device is the memory of a run with AAC, in [core/testkit.md](core/testkit.md). Kernel facts come from static reading of firmware 2.2 (`docs/re/`), so they are *observed in code*, not *seen on hardware*, unless a line says measured. The words **(inferred)** and **(proposed)** mark the rest. Every open hardware question has a number in [DEVICE-CHECKS.md](DEVICE-CHECKS.md), for example S1.

## 1. Shape

~~~text
UI (Halo)             player_api.h       only this; one thread, never blocks
   |  calls                 ^  events
player.c                                 joins the parts, owns the event queue
   |-- engine.h      queue, decode, EQ, gapless
   |      |-- decoder.h   FLAC, MP3, DSF ...  one table per directory
   |      |-- dsd.h       DSD to PCM, DoP, native packing
   |      '-- output.h    volume safety, then a sink: ALSA, BT, USB, WAV, null
   |-- library.h     scan, tags, art, lists
   |-- settings.h    one text file
   '-- services.h    Bluetooth, Wi-Fi, USB, battery, jacks, power
~~~

One process, one static binary linked with the UI. The stock kernel, its FPGA image and the stock helper programs (`sys_server`, `bluetoothd`, `wpa_supplicant`, `dmrd`, `shairport`, `aplay`) stay.

| Header | Implemented in | Used by |
|---|---|---|
| `core_types.h`, `settings_keys.h` | nothing to implement | all |
| `player_api.h` | `engine/player.c` | UI only |
| `engine.h` | `engine/` | player.c |
| `decoder.h` (`dec_open`) | `engine/dec_open.c` | engine, library, services |
| `dec_lossless[]`, `mp4.h` | `decode_lossless/` | dec_open, AAC, tags |
| `dec_lossy[]` | `decode_lossy/` | dec_open |
| `dec_dsd[]`, `dsd.h` | `dsd/` | dec_open, engine, library |
| `output.h` | `output/` | engine |
| `library.h` | `library/` | player.c |
| `settings.h`, `services.h` | `services/` | player.c |

## 2. Threads

| Thread | Scheduling | Stack | Does | Must not |
|---|---|---|---|---|
| UI | normal, nice 0 | default | draws, calls `pl_*` | block |
| audio | SCHED_FIFO 10 | 64 KB | takes PCM from the ring, fades, writes to the sink | allocate, open files, log, take a lock held across I/O |
| decode | normal, nice -10 | 128 KB | reads the file, decodes, resamples, EQ, fills the ring | touch ALSA |
| control | normal, nice -5 | 64 KB | engine commands, routes, volume ramps | decode |
| services | normal, nice 5 | 64 KB | sockets, uevents, battery, settings save | touch ALSA |
| worker | normal, nice 15 | 256 KB | scan, lists, art, lyrics | touch ALSA |

- musl returns ENOSYS for `sched_setscheduler`. Use `syscall(SYS_sched_setscheduler, tid, ...)`, with `RLIMIT_RTTIME` at 3 s. If it is refused, run at nice -15 and count underruns. Whether FIFO is allowed: check L2.
- Only the audio thread is real-time. Decoding at FIFO priority could freeze the UI at 192 kHz.
- The kernel's unmute job runs on a normal kernel worker. The audio thread must sleep in `write` while it waits for it, never spin.
- mlock the PCM ring and the sink buffer, not the whole process.
- Child processes go back to SCHED_OTHER, close all inherited file descriptors, and are started with `posix_spawn` and an argument list. Never `system()` with text from outside.
- Idle means asleep. Nothing polls faster than once in 10 s while music is stopped.

## 3. Buffers and memory

About 35 MB is available to us (given in the task; L5 measures it).

| What | Limit | Note |
|---|---|---|
| PCM ring | 2 MiB | 8 bytes a frame: 5.9 s at 44.1 kHz, 1.4 s at 192 kHz, 0.7 s at 384 kHz. Native DSD: 3.0 s of DSD64 |
| Read-ahead of the file | 512 KiB | reads of 64 KiB, so a slow card does not stop decoding |
| Two decoders open at once (gapless) | 4 MiB | at most 2 MiB each |
| DSP state, sink buffer | 512 KiB | |
| Queue and shuffle order | 240 KiB | 30000 entries |
| Library index | 8 MiB | hard limit. Tracks past it are not indexed and the scan reports it |
| Open lists (8) | 1 MiB | 4 bytes a row |
| Art cache | 4 MiB | 360 px square takes 253 KiB; least recently used goes first |
| Art decode, while it runs | 4 MiB | decode the JPEG at reduced scale; refuse what does not fit |
| Stacks, code, the rest | 3 MiB | |
| **Total** | **about 27 MiB** | leaves about 8 MiB for the UI and the file cache |

The device has no swap. Every cache has a fixed limit, and a failed `malloc` drops a feature (no art, no list), never the music.

Kernel side: the ALSA ring is at most 2 MiB and a stream may have at most 127 periods, although the driver claims 512.

| Rate | Period | Periods | Queued in the kernel |
|---|---|---|---|
| up to 48 kHz | 4096 frames | 4 | 341 to 512 ms |
| 88.2, 96 kHz | 8192 | 4 | 341 to 372 ms |
| 176.4 kHz and up | 32768 | 4 | 341 to 743 ms |

Period sizes follow the stock player. The hardware position only moves once per period, so the output adds the time since the last move (monotonic clock), limited to one period.

## 4. Volume safety

### What the hardware does

- The volume register is an attenuation in 0.5 dB steps. **0 is loudest**, 255 quietest.
- ALSA writes always report success, and reads return the driver's memory, not the chip.
- A port change powers the DAC off and on and reloads its table. The ES9218P table starts quiet and muted. The ES9219 table starts at 0, **loudest and unmuted**. We treat both as the second case. The driver does not restore the volume.
- Every stream start or resume queues a kernel job that unmutes the DAC and writes a volume taken from what looks like the wrong memory. It may write 0, the loudest. **(inferred, S1)**
- `Hardware Mute` and `isDSD` do nothing.

### States

~~~text
CLOSED --start--> ARMING --silence flows--> SETTLING --150 ms--> RUNNING
  ^                  |                         |                    |
  |                  '------ any error --------+--> FAULT <---------'
  '---------------- halt, finish, route: quiet first, then stop
~~~

| Step | In order |
|---|---|
| ARMING | 1. DAC family known, else `CORE_ERR_UNSAFE`. 2. Both channels to 255. 3. Open and configure the PCM. 4. Write two periods of digital silence; this starts the stream |
| SETTLING | 5. Keep writing silence for `settle_ms`. 6. Write both channels to 255, then lower in steps to the target, at most 8 register steps per 10 ms |
| RUNNING | 7. Fade the samples in over 50 ms. 8. Write the target volume again 300 ms and 1000 ms after the start, in case the kernel job ran late |
| halt | 1. Both channels to 255. 2. `DROP`. 3. Report unplayed frames |
| route | halt, close, 255, switch port, **255 again at once**, filter, then CLOSED |
| FAULT | 255, `DROP`, close. If 255 cannot be written, also set the port to off |

Rules the tests must prove, with a fake mixer and sink that record every call in order:

1. No non-zero sample is written outside RUNNING.
2. No stream starts before both channels were set to 255 in this process.
3. After every start and every port change, both channels are written before the first non-zero sample.
4. An error injected at each single call ends quiet, with the stream closed.
5. A volume outside 0..100 is silence. `out_volume_att` already does this.
6. Louder is never faster than 4 dB per 10 ms. Quieter is immediate.
7. After an underrun the whole start runs again.

Further limits:

- **ALSA pause is not used.** Its release also triggers the kernel job, with real music in the buffer. Pause is a halt; resume is a start plus a seek to the last heard frame. Cost: about 200 ms **(inferred)**.
- Process start: saved volume is cut to `CFG_VOLUME_BOOT_MAX` (30). Defaults: volume 15, cap 70, low gain.
- The process installs handlers for twelve signals: the ones that end or crash a program, and SIGXCPU, which the kernel sends to a real-time thread that runs for 3 s without a pause. Each makes one prepared ioctl per channel that writes 255, then exits. A SIGKILL cannot be caught: closing the PCM stops the stream and the kernel mutes.
- No amplifier gain exists in software. "Gain" is a 6 dB offset in the volume curve, as in stock.
- Before the first sound from new code on the device: ask the owner, headphones out, WAV sink proven first.

### Volume by output

| Output | Volume | At 100 |
|---|---|---|
| 3.5 mm, 2.5 mm | DAC register, samples untouched | register 0 (high gain) or 12 (low) |
| Line out | fixed register 12, -6 dB, as stock | `volume_fixed` is 1 |
| S/PDIF, USB, Bluetooth | digital gain, ramped in the audio thread, same dB as the register curve | 0 dB |
| DoP over S/PDIF or USB | none is possible | refused unless the cap is off; DSD goes out as PCM instead |

Line out needs the user to choose it in settings, because headphones on a fixed line level would be a shock. It can be chosen only while something is in the 3.5 mm socket. The choice ends when a plug goes in or out, and at every restart. `svc_jack_set`, `cfg_init` and `player.c` see to that. If the headset switch does not report a line cable (K2), line out cannot be chosen at all: that fails to the quiet side.

Turning the volume down never waits for the sound device: `out_set_volume` takes only the volume lock. On S/PDIF, USB and Bluetooth the volume is worked into the samples, so sound that is already queued goes on at the old level. The queue there is kept short for that reason.

## 5. Audio path

~~~text
file -> read-ahead -> decoder -> mix to stereo -> ReplayGain -> tone -> EQ
     -> width -> speed -> resample -> PCM ring -> fade -> digital gain -> sink
~~~

- Samples are `int32_t`, left-justified. 16- and 24-bit files reach the DAC unchanged when no stage is on; `bit_perfect` says so.
- DSP runs in `float` with 32-bit filters. Every stage that is off costs nothing.
- Positive gain is never given away: ReplayGain is limited by the peak tag, EQ and tone take a pre-gain of minus their highest boost minus 3 dB, as stock does.
- **EQ and tone are bypassed above 96 kHz** and `dsp_bypassed` is set. The pre-gain stays, also for DSD, which then goes out as PCM: otherwise the next track would be 6 dB and more louder by itself. Rockbox reports nearly 100% CPU at 192 kHz with everything on, on the same chip. L3 decides whether this limit can move.
- Speed works up to 48 kHz only, as stock.

### Rates

The FPGA has clocks for these only. Anything else would play at the wrong speed, because the lookup falls through to its last entry.

| Output | Sent as they are | Resampled |
|---|---|---|
| Analog | 32, 44.1, 48, 88.2, 96, 176.4, 192, 352.8, 384 kHz | 8, 12, 16, 24 to 48; 11.025, 22.05 to 44.1; 64 to 96 |
| S/PDIF | the same, up to 192 kHz (stock limit) | as above; 352.8 and 384 are halved |
| Bluetooth | 44.1, 48 kHz | everything else to its family; 88.2 and 96 only for LDAC |
| USB DAC | what its descriptor lists | nearest in the same family |

### DSD

| Mode | Frames to the sink | Limits |
|---|---|---|
| 0 convert (default, as stock) | DSD64 and 128 to 88.2 kHz, DSD256 to 88.2 kHz | CPU: a reference player keeps up only with DSD64 on the older R3. L3 decides |
| 1 DoP | 24-bit at DSD rate / 16: 176.4 kHz, 352.8 kHz | DSD256 does not fit. Whether the FPGA passes DoP is unknown (D2) |
| 2 native | card 0 device 1, format 53, rate DSD / 32 | **off until D1**. The word size and the data rate in the kernel disagree |

DSD silence is the byte 0x69. Zeros are a full-scale step. Changing between PCM and DSD closes the stream. Conversion at a rate the CPU cannot hold must fail with a message, not stutter.

### Gapless

Decoders cut encoder delay and padding. When the current track has 2 s left, the decode thread opens the next one. Same output rate and mode: its samples follow directly in the ring, and the track event fires when the first of them is *heard*. Different rate: finish, then a normal start (about 200 ms gap). CUE and SACD tracks that follow each other in one file just keep reading.

Skips, seeks and jumps are a halt, a flush and a start.

### Position

`position = frames written - out_delay`, tied to the track boundary that was last passed. It never jumps back during steady play.

## 6. Decoders

Licences allowed: public domain, MIT, BSD, ISC, zlib, Apache. Candidates are from general knowledge. **The directory owner confirms the licence text in the exact commit before copying.**

| Format | Extensions | Candidate | State |
|---|---|---|---|
| FLAC, Ogg FLAC | flac, oga | dr_flac | planned |
| WAV, AIFF | wav, wave, aif, aiff | own | planned |
| ALAC | m4a | Apple ALAC (Apache 2.0) with `mp4.h` | planned |
| APE | ape | Monkey's Audio SDK, if its licence is BSD in that version | planned, confirm |
| WavPack | wv | WavPack (BSD) | extra, not in stock; only if small |
| MP3, MP2, MP1 | mp3, mp2, mp1 | minimp3 (CC0) | planned |
| Vorbis | ogg, oga | stb_vorbis | planned |
| Opus | opus | libopus, fixed point (BSD) | planned |
| AAC | m4a, aac | **none known with an allowed licence.** FDK-AAC has its own licence, which is not on the list | open: write AAC-LC, or the owner decides |
| WMA | wma | **none known.** FFmpeg is LGPL | open: write from the format description, or leave out |
| DSF, DFF | dsf, dff | own | planned |
| SACD ISO, DST | iso | own reader; DST decoder needs an allowed source | planned; DST open |
| DTS | dts | none (libdca is GPL) | not built |
| MQA | flac | proprietary | plays as ordinary FLAC |

A file is opened by content first. The extension only breaks ties. Each decoder must survive a truncated file, random bytes, and a header that claims huge sizes.

## 7. Library and files we write

| Path | What | Size limit |
|---|---|---|
| `/data/hibyui/core/settings.txt` | settings | 8 KB |
| `/data/hibyui/core/library.bin` | index, favourites, play counts | 10 MB |
| `/data/hibyui/core/playlists/*.m3u8` | playlists | 1 MB |
| `/data/hibyui/core/queue.txt` | the queue, and a copy of the place in case the power goes between the two files | 340 KB |
| `/data/hibyui/core/resume.txt` | track, position | 1 KB |
| `/data/hibyui/core/bt/` | ALSA config for the Bluetooth child | 4 KB |

- `/data` is flash and its free space is unknown (L5). When it is full, keep the index in RAM and say so. Write only on change, never on a timer: settings 2 s after a change, resume on pause, stop, track change and power off.
- Always write a temporary file, `fsync`, `rename`, `fsync` the directory. A reader treats any bad length or checksum as "no file".
- We never write stock files. A factory reset of the stock firmware wipes `/data`, so these files are never the only copy of something precious. Playlists can be exported to the card.
- Scan: `/mnt/sd_0`, `/mnt/sd_1`, `/mnt/udisk_0`. Depth 10. Covers: the tag, then `cover`, `folder`, `front` with jpg, jpeg, png or bmp. Lyrics: `.lrc` beside the file, then the tag.
- The kernel has no inotify. Card changes come from kernel uevents and a check of `/proc/mounts`. We mount cards ourselves, see [core/services.md](core/services.md). A card that is mounted when we start is mounted anew, because it may have been changed since **(C1)**.

## 8. Services

**Ground rule:** text from outside (SSID, password, device name, tags) never reaches a shell. The stock `sys_server` builds shell commands from what it is sent and escapes only some characters. So we send it fixed words and checked addresses only.

| Need | How |
|---|---|
| Socket | connect to `/var/run/sys_server`, send one line, read one line, close. Results arrive on `/var/run/sys_client`, which we bind. If it is taken, the stock player is alive: report "not available" and do not remove it |
| Bluetooth on, scan, pair | `BT:ON`, `BT:SCAN`, `BT:PAIR:<addr>`, `BT:CONNECT:<addr>` and so on. An address must match `XX:XX:XX:XX:XX:XX`. Lists are read from `/data/bt_scan.txt` and `/data/bt_list.txt` |
| Bluetooth sound | our static binary cannot load the glibc ALSA plug-in. Start stock `aplay` with `ALSA_CONFIG_PATH` set to our own config and feed it through a pipe **(proposed, B2)**. Volume is digital |
| Codec | `/usr/bin/bt_codec <name>` with a name from our own fixed list. aptX lacks a library in the stock image and is not offered |
| Track names on a car display | `/var/run/bt_media_server` |
| Wi-Fi on, off | `WIFI:ON:wlan0`, `WIFI:OFF:wlan0` |
| Wi-Fi scan, join | straight to the `wpa_supplicant` control socket `/var/run/wpa_supplicant/wlan0`. SSID goes as hex. No shell is involved |
| AirPlay, DLNA | start the stock receivers, take their sound or address as a live source. The name shown on the network is fixed text |
| Radio | `svc_http_open`. Plain HTTP only; no TLS library is planned, so the 17 https stations of 198 do not play |
| USB mode | write the `android0` attributes (below). Leaving adb mode loses the shell, so a development build refuses unless `/data/hibyui/allow_usb` exists **(proposed)** |
| Jacks | `/sys/class/switch/{headset,lineout,balance,spdif}/state`, then uevents |
| Battery | `/sys/class/power_supply/battery` only. 100% together with 8.4 V is the driver's error value: report unknown |

USB modes:

| Mode | vendor:product | functions |
|---|---|---|
| Storage | 32BB:0101 | `mass_storage`; our side unmounts the card first |
| DAC | 32BB:0004 | `uac_sa,hid`; sound arrives on `/dev/uac_sa` |
| Charge | unchanged | `enable` 0 |

Output choice when nothing is forced: Bluetooth if connected, then USB DAC, 2.5 mm, 3.5 mm, S/PDIF. Losing the output in use always halts; it never moves sound to another output by itself. Pausing on unplug can be turned off, but then playback still goes on only after a full quiet start.

Power:

- Suspend is **off** until P1 passes: the kernel leaves the audio clock off after a resume, and we turn it on by writing the output port again (read in code, not tried). Only with the file `/ui_data/real_sleep` does the player sleep by itself: [SLEEP.md](SLEEP.md). Else "sleep" is screen off and everything stopped.
- We do not write charger registers. The slow-charge setting does nothing until P3.
- Power off: quiet, close audio, save, `sync`, `poweroff`. Updates go only through the stock recovery, started by `svc_start_updater`. There is no update over the network.

## 9. Errors

| What happened | What the player does | What the UI gets |
|---|---|---|
| Bad or unknown file | skips to the next; stops after 10 in a row | `PL_EV_PLAY_ERROR` |
| Damaged frame | goes on, a short gap | nothing |
| Card removed while playing | halts, keeps queue and place | `PL_EV_STATE`, `PL_EV_NOTICE` |
| Underrun | full safe start, counts it | `underruns` |
| Sink or volume write fails | FAULT: quiet and closed. One new try after 1 s, then stops | `PL_EV_NOTICE` |
| Unknown DAC | no analog sound at all | `PL_EV_NOTICE` at start |
| `sys_server` silent for 10 s | that service shows failed; the rest goes on | `PL_EV_SERVICES` |
| Out of memory | the request fails | the call's error |
| Event queue full (64) | the oldest event of the same type goes first; state is always right in `pl_get_status` | |

Logs go to `/tmp/core.log`, at most 256 KB, and hold no SSIDs, addresses or serial numbers.

## 10. Directories

Each directory has one owner. Write only in your own; ask for a header change on the bus.

| Directory | Holds |
|---|---|
| `app/core/include/` | the contract. Owner: core-contract |
| `app/core/decode_lossless/` | FLAC, WAV, AIFF, ALAC, APE, MP4 reader |
| `app/core/decode_lossy/` | MP3 family, Vorbis, Opus, AAC, WMA |
| `app/core/dsd/` | DSF, DFF, SACD, conversion, DoP and native packing |
| `app/core/output/` | state machine, mixer, all sinks |
| `app/core/engine/` | engine, DSP, resampler, `dec_open.c`, `player.c` |
| `app/core/library/` | scan, tags, art, lists, playlists, lyrics |
| `app/core/services/` | services, settings |
| `app/core/test/` | build script, test programs, test file generator |
| `app/core/third_party/<name>/` | copied sources, licence, README with URL and commit |

Each public function belongs to one `.c` file. Names that are not in a header are `static`, or start with the directory's prefix (`dec_`, `dsd_`, `out_`, `eng_`, `lib_`, `svc_`, `cfg_`).

## 11. Build and test

C11, or C++17 without exceptions or RTTI.

~~~sh
WARN="-Wall -Wextra -Wpedantic -Werror"
# host tests
clang $WARN -std=c11 -g -O1 -fsanitize=address,undefined \
      -fno-sanitize-recover=all -Iapp/core/include ...
# device
zig cc $WARN -target mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4 \
      -static -O2 -std=c11 -fno-sanitize=undefined \
      -ffunction-sections -fdata-sections -Wl,--gc-sections -s \
      -Iapp/core/include ...
~~~

- Third-party files may be compiled with `-w`. Our own may not.
- Linux-only code sits behind `#ifdef __linux__`, with a stub for the Mac. Kernel structures used by ioctl are checked with `_Static_assert` on size (`snd_ctl_elem_value` 0x2c8, `snd_ctl_elem_info` 0x110). musl's time_t is 64-bit and this kernel's is 32-bit, so never use a libc structure that holds a time in an ioctl.
- Target size for the core, stripped: under 1.5 MB. The root filesystem has about 9 MB free.
- "It compiles for mips" is not "it works on the device". Say which one you did.

Needed on the host before anything goes to the device: the seven volume rules in section 4; a WAV through each decoder compared with a reference; seek and gapless joins exact to the frame; each parser fed truncated and random input under ASan and UBSan.

## 12. Feature table

Every stock feature except the pedometer and the book reader, which are left out on purpose. Owners update the last column.

- **Mac-tested**: written, and its tests pass on a Mac. It builds for the device and has **not** been tried there.
- **Against a fake**: the same, but the test plays the part of the stock program or the kernel from our notes. If the notes are wrong, the test is wrong too. A name like B1 is the device check that decides.

| Feature | Where | Status |
|---|---|---|
| Play, pause, next, previous, seek | engine | Mac-tested. Seek in a long MP3 with a variable bit rate is about right, not exact |
| Queue: play next, add, move, remove | engine | Mac-tested |
| Shuffle, repeat all, repeat one | engine | Mac-tested |
| Gapless; fade on skip | engine, decoders | Mac-tested |
| Resume track and position | engine, services | Mac-tested. After a crash while playing, the track starts from its beginning |
| Carry on into the next folder or album | engine | Mac-tested |
| ReplayGain, track and album | engine, library | Mac-tested |
| 10-band EQ with presets | engine | Mac-tested. The bands stop above 96 kHz, the level does not change there |
| Listening sliders (stock: MSEB) | engine | Mac-tested; one step is half a stock step (inferred) |
| Sound field (width), balance | engine, output | Mac-tested |
| Playback speed 50 to 200% | engine | Mac-tested; up to 48 kHz |
| DAC filter, 4 choices | output | against a fake |
| High and low gain | output | against a fake |
| Volume cap, start volume | output, settings | Mac-tested |
| 3.5 mm, 2.5 mm, line out | output | against a fake; S1 to S5 first. Line out needs a plug in the socket (K2) |
| S/PDIF out | output | against a fake; O2. A pause or stop cuts the sound off at once and may click |
| USB out to an external DAC | output | against a fake; U3. A pause may click, as on S/PDIF |
| USB DAC (for a computer) | services, engine | against a fake; U2 |
| USB storage | services | against a fake; C2 |
| Dock mode | none | not built: it is adb under another name |
| FLAC, WAV, AIFF, ALAC, APE | decode_lossless | Mac-tested; APE in its owner's tests only |
| MP3, MP2, MP1, Ogg, Opus | decode_lossy | Mac-tested |
| AAC | decode_lossy | Mac-tested; libxaac, Apache 2.0. Asks for 9.8 MB of address space |
| WMA | decode_lossy | not built: no decoder with an allowed licence |
| DSF, DFF, SACD ISO | dsd | DSF and DFF Mac-tested. SACD ISO and DST not built |
| DSD as PCM | dsd | Mac-tested; L3 |
| DSD over DoP; native DSD | dsd, output | DoP against a fake; D2. Native DSD off until D1 |
| DTS | none | not built: no allowed decoder |
| MQA unfolding | none | not built: proprietary. Files play as FLAC |
| CUE sheets | library, engine | Mac-tested |
| Browse: songs, albums, artists, album artists, genres, formats, folders | library | Mac-tested; composers added |
| Recently played, recently added, favourites | library | Mac-tested |
| Playlists, M3U import and export | library | Mac-tested; export needs a card. The stock `.hiby` format is not read |
| Search | library | Mac-tested; no pinyin search |
| Sort by name or date | library | Mac-tested |
| Cover art, lyrics | library | Mac-tested; time on the device unknown |
| Scan: manual and automatic | library | Mac-tested up to 20,000 songs; time on the device unknown (L5) |
| Delete a file from the player | none | not in the contract; ask if wanted |
| Bluetooth: pair, connect, SBC, AAC, LDAC, UAT | services, output | against a fake; B1 to B3 |
| Bluetooth aptX | none | not built: a library is missing in the stock image |
| Bluetooth remote keys and track names | services | against a fake; B4 |
| Bluetooth receiver; HiByLink phone remote | none | not built; the phone protocol is only partly known |
| Wi-Fi: scan, join, forget | services | against a fake; W1 |
| AirPlay, DLNA receiver | services, engine | against a fake; W2 |
| Internet radio | services, engine | Mac-tested against a small web server; HTTP only, no HLS |
| Network folders (SMB) | none | not built: the stock helper puts passwords on a shell command line |
| Wi-Fi file manager | none | not built: it is an open root service |
| Tidal, Qobuz, Sony | none | not built: they need the vendor's keys |
| Update over Wi-Fi | none | not built: plain HTTP, no signature. Card updates stay |
| Sleep timer, idle power off | services | against a fake |
| Battery, charging state | services | against a fake; the UI has its own reader today |
| Slow charging | services | not built: the setting does nothing until P3 |
| Suspend | services | against a fake; off until P1 |
| Screen brightness, dim, off | UI (`halo_system`) | not core |
| Clock, date, time zone | services (set), UI (show) | against a fake; P6 |
| Indicator light | services | against a fake; P5 |
| Headset button | services | against a fake; K1 |
| Keys with the screen off | UI reads keys, setting here | the setting only |
| Rotation sensor, themes, languages, fonts, screensaver | UI | not core |
| Car mode (power on with USB power) | none | not in the contract; decide after P2 |
| Factory reset | settings (`pl_settings_reset`) | Mac-tested; only our own settings |
| Start the card updater | services | against a fake; off until R1 |
