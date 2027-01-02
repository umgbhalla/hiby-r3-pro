# Life of the player: card, USB, sleep, power, queue, settings, boot

Two TLA+ models, checked with TLC on 2027-01-02. **TLC proves the model within its bounds, not the
C code.** Nothing here was tried on the device.

| File | What it covers |
|---|---|
| `Lifecycle.tla` | card pulled or ejected, mounts, USB storage, suspend, power off, idle timer, lost output, crash |
| `LifecycleData.tla` | four separate machines: event queue with lists and art; rescan; settings file; boot wrapper |

First read from commit 6bb0f64, then again line by line from the working tree of 2027-01-02 02:25
(`app/core/services/`, `app/core/engine/player*.c`, `app/core/library/lib_scan.c`,
`app/test/ui_data_player.sh`). Each action names its function.

Constants: `Fix` holds repairs, `Mut` holds mistakes made on purpose, `Feat` picks the parts that
take part. `Fix = {}` is commit 6bb0f64. `Now` in `Lifecycle.tla` lists what the working tree has.

## Run

~~~sh
cd docs/design/tla
java -Xmx2g -XX:+UseParallelGC -cp ../../../third_party/tla/tla2tools.jar tlc2.TLC -workers 2 \
     -metadir /tmp/tlc -config Lifecycle.cfg Lifecycle.tla
# the others: -config Lifecycle_cfg/NAME.cfg, LifecycleData_cfg/NAME.cfg
~~~

## The worst finding (repaired in the working tree)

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

Most are repaired in the working tree, which was not committed when this was written. **Open: 3b and
11.** In each case the code was wrong and not the model, by reading the code again.
Each has a cfg with all repairs except that one, so TLC shows it alone.

| # | How bad | What | Repair in the model |
|---|---|---|---|
| 1 | high | Card mounted and lent at once (above). `svc_card.c:mount_work`, `svc_usb.c:usb_work` | `mount`: mount it ourselves, in the worker |
| 2 | medium | `sync()` or `umount2()` that never returns on a broken card stops the worker, so power off never happens. `svc_power.c:off_work` | `watchdog`: the services thread ends it |
| 3 | medium | Card out and back in before a look: the dead mount counts as good for ever. `svc_card.c:card_look` | `remove`: a remove event means "not there" |
| 3b | low, **open** | A mount found at start is trusted. Crash, and the card swapped before the restart: the dead mount counts as good until the card goes out again. `svc_card.c:svc_card_init`. The real code on the fake system shows it too | `trust`: at start, mark a mounted slot as pulled, so it is mounted again |
| 4 | medium | A cancel just before `lib_scan` clears the flag is lost; `scan_again` also starts the scan again after a cancel | `ticket`: do not clear at the start |
| 5 | medium | `start_adb` returns when adbd lives. A crash between "enable 0" and "enable 1" leaves adb off until reboot | `gadget`: look at the gadget, not at adbd |
| 6 | medium, later | Play after the audio was released: the device sleeps with the stream open. Only with the file `/ui_data/real_sleep` does the device sleep by itself: RealSleep.tla | `hold`: refuse play until RESUMED |
| 7 | medium | `ctl_let_go` waits for neither the scan nor the result of `eng_sync`. For the card this only gives "card in use"; for sleep it breaks the rule | `join` |
| 8 | low | Jobs thrown away at power off leave `mounting` or `usb_busy` set when the updater then fails to start | `drop` |
| 9 | low, later | Release answers have no number, a second request may start before the first is done, and a USB switch never says it is over | `seq`, `cycle`, `resume` |
| 10 | low | A full event queue can drop the only `PL_EV_LIST` of an open list | `keep` (the code), `coalesce` (our first idea) |
| 11 | low, **open** | A second `adbserver.sh` loop starts when adbd is between two lives | `oneloop`: ask whether the loop runs, not adbd |

## What the second reading and the trace changed in the model

- `RESUMED` comes only when somebody waited for the release. The model had sent it after every switch.
- The watchdog goes by the clock (40 s). It can also end a power off that is only slow.
- `sync()` before sleep can hang too, not only before an unmount.
- Jobs dropped at power off run their `done()`, which also resets tries, the eject mark and the hold.
- A look at the card does nothing while a mount or a clean-up runs. `mount_work` checks `lun/file`.
- `player.c` sets "lent" when the event is made, and gives no answer when it could not let go.

## Trace check

`trace/services_trace.c` runs the real `app/core/services` code with the fake system of its own tests:
card, USB, sleep, power, crash and hanging calls in random order. The player is a small stand-in.
`trace/LifecycleTrace.tla` lets TLC look for model steps that explain each entry.

~~~text
services_trace.c        Logs.tla                TLC + LifecycleTrace.tla
random events     --->  231,446 entries   --->  all explained
                        from 720 runs           12 batches
~~~

Mistakes put into copies of the C files: no release number, no remove flag, no RESUMED after a USB
switch, and dropped jobs without `done()` were refused. Two were not. Without the look at
`lun/file` nothing changes, because the order of the jobs already keeps the card safe
(`guard_nolun`). A missing watchdog is a step that never comes, and a trace cannot show that.
Run it: `trace/run_trace.sh services FIRST_SEED RUNS`.

## Results

"Holds" means TLC finished and found nothing wrong. Every other row stops at the error it is meant
to show, so its counts are not full sizes. `code_`: one repair missing. `mut_`: a mistake on purpose.
`vac_`: shows that a liveness property can fail.
`code_now_safe` is the working tree, safety only; `code_trust` is the same with the deadlock check on
and stops at finding 3b. `code_lazy` has the deadlock check off. Times are from a shared build machine.

| Config | Result | Generated | Distinct | Depth | Time |
|---|---|---|---|---|---|
| Lifecycle | holds | 3,900,143 | 806,776 | 51 | 16s |
| code_cycle | NeverAsleepPlaying violated | 6,690 | 2,690 | 22 | 1s |
| code_drop | deadlock | 8,337 | 3,388 | 15 | 1s |
| code_hang | deadlock | 249 | 130 | 11 | 1s |
| code_hold | NeverAsleepPlaying violated | 844 | 386 | 22 | <1s |
| code_join | NeverAsleepPlaying violated | 806 | 372 | 22 | 1s |
| code_lazy | holds | 51,269 | 14,190 | 51 | 1s |
| code_mount | NeverMountedAndLent violated | 2,245 | 815 | 18 | 1s |
| code_now_safe | holds | 3,884,010 | 805,011 | 50 | 16s |
| code_off_nohang | holds | 118,995 | 35,710 | 58 | 6s |
| code_remove | deadlock | 111 | 64 | 14 | 1s |
| code_resume | NeverAsleepPlaying violated | 12,789 | 4,513 | 39 | 1s |
| code_seq | NeverAsleepPlaying violated | 5,735 | 2,280 | 22 | 1s |
| code_trust | deadlock | 8,035 | 2,937 | 14 | 1s |
| guard_busy_join | holds | 8,141 | 3,060 | 35 | 1s |
| guard_ebusy | holds | 19,340 | 6,623 | 40 | 1s |
| guard_lazy_join | holds | 8,218 | 3,095 | 36 | 1s |
| live_card | holds | 107,219 | 31,242 | 43 | 12s |
| live_jack | holds | 18,217 | 5,988 | 37 | 3s |
| live_off | holds | 46,236 | 17,847 | 38 | 4s |
| live_recovery | holds | 27,720 | 10,495 | 38 | 4s |
| main_pull2 | holds | 11,579,068 | 2,175,616 | 54 | 37s |
| mut_forgetlun | NeverMountedAndLent violated | 11,125 | 3,643 | 18 | 1s |
| mut_ignorebusy | NeverMountedAndLent violated | 6,196 | 2,318 | 22 | 1s |
| mut_ignorejack | LostOutputStops violated | 755 | 303 | 28 | <1s |
| mut_lazyumount | NeverOpenAndLent violated | 6,413 | 2,405 | 22 | 1s |
| mut_mountinstorage | NeverMountedAndLent violated | 50,609 | 15,930 | 30 | 1s |
| mut_noactivity | IdleOffOnlyInSilence violated | 666 | 319 | 16 | <1s |
| mut_rerouteresumes | NeverAsleepPlaying violated | 72,396 | 22,404 | 21 | 1s |
| power | holds | 3,559,397 | 1,036,858 | 51 | 11s |
| LifecycleData | holds | 68,161 | 30,412 | 25 | 9s |
| api_art | holds | 47,900 | 12,048 | 28 | 2s |
| api_coalesce | holds | 50,163 | 22,544 | 25 | 4s |
| api_code_queue | ListAnswered violated | 48,494 | 21,032 | 24 | 4s |
| api_mut_blockwhenfull | deadlock | 1,567 | 789 | 9 | 1s |
| api_mut_evictpinned | ArtGood violated | 1,004 | 479 | 8 | 1s |
| api_mut_nogen | HandleGood violated | 1,691 | 841 | 9 | 1s |
| api_mut_noref | HandleGood violated | 63,947 | 27,958 | 17 | 4s |
| boot | holds | 284 | 120 | 15 | 1s |
| boot_code_gadget | AdbBack violated | 61 | 43 | 7 | <1s |
| boot_code_two_loops | OneAdbLoop violated | 40 | 30 | 5 | <1s |
| boot_mut_appfirst | AdbBeforeApp violated | 17 | 16 | 3 | <1s |
| boot_mut_stockoncrash | StockOnlyOnRequest violated | 149 | 78 | 9 | <1s |
| lib | holds | 7,317 | 1,650 | 32 | 1s |
| lib_code_cancel | CancelHeard violated | 894 | 261 | 8 | 1s |
| lib_mut_nobarrier | NoTornRead violated | 2,317 | 543 | 12 | 1s |
| lib_mut_noswaplock | NoFreedRead violated | 2,060 | 539 | 11 | 1s |
| set | holds | 18,874,836 | 2,807,236 | 64 | 1min 38s |
| set_live | holds | 946,104 | 149,488 | 48 | 57s |
| set_mut_inplace | WholeFile violated | 99 | 36 | 6 | 1s |
| set_mut_nofsync | WholeFile violated | 1,677 | 464 | 9 | 1s |
| set_mut_nolock | WholeFile violated | 14,586 | 3,717 | 11 | 2s |
| set_mut_nolock_older | NotOlder violated | 14,974 | 3,814 | 11 | 4s |
| guard_nolun | holds | 3,914,110 | 805,011 | 50 | 25s |
| vac_usb | UsbSwitchEnds violated | 27,965 | 10,986 | 38 | 3s |
| vac_mount | MountEnds violated | 27,965 | 10,986 | 38 | 3s |
| vac_off | OffCompletes violated | 530 | 276 | 22 | 1s |
| vac_stale | StaleMountEnds violated | 160 | 78 | 16 | 1s |
| vac_hold | HoldEnds violated, by a call that hangs | 24,514 | 9,292 | 18 | 4s |

One more run with 2 pulls plus output changes was stopped at 33 million states. It is **not** a pass.

Mutants, all caught:

| Mistake | Caught by |
|---|---|
| mount while the card is lent (`mountinstorage`, without the look at `lun/file`) | NeverMountedAndLent |
| after a crash, forget that the card is lent (`forgetlun`, same) | NeverMountedAndLent |
| go on although umount says busy (`ignorebusy`) | NeverMountedAndLent |
| lazy unmount before lending (`lazyumount`) | NeverOpenAndLent |
| a new output always starts sound (`rerouteresumes`) | NeverAsleepPlaying |
| playback not reported to the idle timer (`noactivity`) | IdleOffOnlyInSilence |
| unplug event ignored (`ignorejack`) | LostOutputStops |
| handle without a counter (`nogen`), no reference for the job (`noref`) | HandleGood, ListAnswered |
| picture thrown out while drawn (`evictpinned`) | ArtGood |
| a full queue makes the sender wait (`blockwhenfull`) | deadlock in shutdown |
| no barrier, or no lock for the index swap | NoTornRead, NoFreedRead |
| no fsync, write in place, no file lock | WholeFile, NotOlder |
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

- Never shown to fail, so they may be weak: SaveEnds, ScanEnds, DebugReached, AdbdReturns.
- `trace/` covers `Lifecycle.tla` only. `LifecycleData.tla` has no trace check.
- A "remove" event that the kernel drops (full socket) leaves finding 3 possible again.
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
