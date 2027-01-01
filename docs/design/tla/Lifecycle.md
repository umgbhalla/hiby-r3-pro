# Life of the player: card, USB, sleep, power, queue, settings, boot

Two TLA+ models, checked with TLC on 2027-01-02. **TLC proves the model within its bounds, not the
C code.** Nothing here was tried on the device.

| File | What it covers |
|---|---|
| `Lifecycle.tla` | card pulled or ejected, mounts, USB storage, suspend, power off, idle timer, lost output, crash |
| `LifecycleData.tla` | four separate machines: event queue with lists and art; rescan; settings file; boot wrapper |

Read from: `app/core/services/` (files of 23:43 to 00:11), `app/core/library/lib_scan.c` (00:05),
`app/core/engine/player.c`, `player_work.c` (00:11; the parts used here were the same at 01:08),
`app/test/ui_data_player.sh`. Each action names its function.

Constants: `Fix` holds repairs we propose, `Mut` holds mistakes made on purpose, `Feat` picks the
parts that take part. `Fix = {}` is the code as read.

## Run

~~~sh
cd docs/design/tla
java -Xmx2g -XX:+UseParallelGC -cp ../../../third_party/tla/tla2tools.jar tlc2.TLC -workers 2 \
     -metadir /tmp/tlc -config Lifecycle.cfg Lifecycle.tla
# the others: -config Lifecycle_cfg/NAME.cfg, LifecycleData_cfg/NAME.cfg
~~~

## The worst finding

~~~text
services thread     worker               sys_server          card
card seen ------->  MOUNT:MOUNT -------> "OK", only queued   not mounted
                    mount_done                               not mounted
USB storage ----->  /proc/mounts: free                       not mounted
                    write lun/file                           lent to computer
                                         mount runs now ---> mounted AND lent
~~~

Two systems then write to one card. That can destroy its file system.

## Findings in the code

The model was right and the code was wrong in each case, by reading the code again.
Each has a cfg with all repairs except that one, so TLC shows it alone.

| # | How bad | What | Repair in the model |
|---|---|---|---|
| 1 | high | Card mounted and lent at once (above). `svc_card.c:mount_work`, `svc_usb.c:usb_work` | `mount`: mount it ourselves, in the worker |
| 2 | medium | `sync()` or `umount2()` that never returns on a broken card stops the worker, so power off never happens. `svc_power.c:off_work` | `watchdog`: the services thread ends it |
| 3 | medium | Card out and back in before a look: the dead mount counts as good for ever. `svc_card.c:card_look` | `remove`: a remove event means "not there" |
| 4 | medium | A cancel just before `lib_scan` clears the flag is lost; `scan_again` also starts the scan again after a cancel | `ticket`: do not clear at the start |
| 5 | medium | `start_adb` returns when adbd lives. A crash between "enable 0" and "enable 1" leaves adb off until reboot | `gadget`: look at the gadget, not at adbd |
| 6 | medium, later | Play after the audio was released: the device sleeps with the stream open. Nothing calls `svc_suspend` yet | `hold`: refuse play until RESUMED |
| 7 | medium | `ctl_let_go` waits for neither the scan nor the result of `eng_sync`. For the card this only gives "card in use"; for sleep it breaks the rule | `join` |
| 8 | low | Jobs thrown away at power off leave `mounting` or `usb_busy` set when the updater then fails to start | `drop` |
| 9 | low, later | Release answers have no number, a second request may start before the first is done, and a USB switch never says it is over | `seq`, `cycle`, `resume` |
| 10 | low | A full event queue can drop the only `PL_EV_LIST` of an open list | `coalesce` |
| 11 | low | A second `adbserver.sh` loop starts when adbd is between two lives | `gadget` |

Seen while reading, not modelled: `eject_work` tries the unmount once, so number 7 is easy to hit
while the automatic scan runs. The remove event can arrive before mdev deletes the `/dev` node;
the next look is then 30 s away (inferred).

## Results

"Holds" means TLC finished and found nothing wrong.

| cfg | States | Depth | Time | Result |
|---|---|---|---|---|
| `Lifecycle.cfg`: all card, USB and sleep parts, 1 pull, 1 crash, 3 requests | 2,436,693 | 62 | 29 s | holds |
| `main_pull2`: the same with 2 pulls | 7,594,626 | 73 | 135 s | holds |
| `power`: idle, outputs, power off, updater, sleep | 1,069,891 | 52 | 10 s | holds |
| `live_card` (liveness) | 53,486 | 51 | 14 s | holds |
| `live_off` (liveness, with hanging calls) | 16,200 | 39 | 2 s | holds |
| `live_recovery` (liveness) | 9,698 | 39 | 2 s | holds |
| `live_jack` (liveness) | 8,361 | 35 | 1 s | holds |
| `code_off_nohang`: no repairs, calls that always return | 41,099 | 58 | 2 s | power off completes |
| `guard_ebusy`: only `mount` repaired, player lets go too late | 7,593 | 40 | 1 s | card is safe |
| `code_lazy`: the same with 2 pulls, no eject, **deadlock check off** | 45,852 | 54 | 1 s | card is safe |
| `guard_lazy_join`, `guard_busy_join`: one guard broken, all repairs | 3,661 / 3,626 | 36 | 1 s | holds |
| `LifecycleData.cfg`: queue and lists | 22,544 | 25 | 2 s | holds |
| `api_art` | 31,398 | 27 | 4 s | holds |
| `lib` | 1,650 | 32 | 1 s | holds |
| `set`: 3 changes, 2 power cuts or kills | 2,807,236 | 64 | 50 s | holds, no repair needed |
| `set_live` | 149,488 | 48 | 25 s | holds |
| `boot` | 120 | 15 | 1 s | holds |

With the deadlock check on, `code_lazy` stops at finding 3: the dead mount stays for ever.

The other 13 cfgs with `code_` in the name fail, as they should. Times are from a fast desktop Mac.

One more run with 2 pulls plus output changes was stopped at 33 million states. It is **not** a pass.

Mutants, all caught:

| Mistake | Caught by |
|---|---|
| mount while the card is lent (`mountinstorage`) | NeverMountedAndLent |
| after a crash, forget that the card is lent (`forgetlun`) | NeverMountedAndLent |
| go on although umount says busy (`ignorebusy`) | NeverMountedAndLent |
| lazy unmount before lending (`lazyumount`) | NeverOpenAndLent |
| a new output always starts sound (`rerouteresumes`) | NeverAsleepPlaying |
| playback not reported to the idle timer (`noactivity`) | IdleOffOnlyInSilence |
| unplug event ignored (`ignorejack`) | LostOutputStops |
| handle without a counter (`nogen`), no reference for the job (`noref`) | HandleGood, ListAnswered |
| picture thrown out while drawn (`evictpinned`) | ArtGood |
| a full queue makes the sender wait (`blockwhenfull`) | deadlock in shutdown |
| no barrier, or no lock for the index swap | NoTornRead, NoFreedRead |
| no fsync, write in place, no file lock | WholeFile |
| app before adb, stock player after crashes | AdbBeforeApp, StockOnlyOnRequest |

`ignorebusy` and `lazyumount` are caught only when the player lets go too late. With repair `join`
in place, either guard alone keeps the card safe.

## Counterexamples where the model was wrong

- The event list grew for ever: `UsbWatch` fired without its 20 s. It now waits until events are read.
- A lost output that went on playing: the model let music start on an output that services had not
  seen. `Play` now needs `sjack`.
- A hung USB job counted as a deadlock. It is a known stop; only power off must still work.
- `ScanEnds` failed because readers can keep a writer out for ever. We assume they leave gaps.
- Three early versions of our own repairs were too weak (queue full, event during a look, a mount
  left by a crashed process). The model has the corrected ones.

## Limits

- Time is not counted. A timer may end at any moment after it was set.
- One card. No USB stick, Wi-Fi, live sources or USB DAC mode. Bluetooth is only "the output is there or not".
- The sleep timer's fade and the update check are not modelled; their power off is the same `begin_off`.
- Small numbers: 3 jobs instead of 24, 2 list and art slots, 2 queue places instead of 64.
- Flash is modelled as "names and contents reach it in any order, fsync orders them". UBI or a
  lying flash chip is not.
- That the kernel lets a lent card be mounted is inferred. It was not tested.
- `cancel` with no scan running is not modelled. With repair `ticket`, clear the flag before a start.
- "Pause when unplugged" is assumed to be on. With the setting off, `player.c` plays on by choice.
- The wake key is assumed to be pressed some day.
