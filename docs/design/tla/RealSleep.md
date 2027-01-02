# RealSleep.tla: sleep, wake, play

Model of the order in `svc_power.c`, `player.c`, `output.c` and `halo_hiby.cpp`.
What it is for: [SLEEP.md](../SLEEP.md).

**TLC has run on it** (2 January 2027, on a Mac, all files in `RealSleep_cfg/` too). It
found the same as the Python search on a hand copy before it. To run it again:

~~~sh
cd docs/design/tla
java -Xmx1g -XX:+UseParallelGC -cp ../../../third_party/tla/tla2tools-real.jar tlc2.TLC -workers 2 -config RealSleep.cfg RealSleep.tla
~~~

Take `tla2tools-real.jar`. The `tla2tools.jar` beside it is only a stand-in.

## Rules

| Name | Meaning |
|---|---|
| NeverAsleepPlaying | asleep: no stream runs, no order waits |
| PlaysOnALiveDac | music only while the audio clock runs |
| NeverLoud | no music at full level, and none on line out after an unseen plug change |
| NoCableInSleep | not asleep with a cable in (without the gap) |
| NotOffAfterWake | the idle timer does not switch off because the clock jumped |
| SleepEnds | after every sleep the screen comes on |
| PressSeen | every press lights the screen (without the gap) |
| AudioBack | the player gets the audio back, or the device sleeps |
| Sleeps | dark, silent, no cable: it does sleep |

"The gap": a key or a cable in the first moment of the kernel's way down is taken as an
ordinary event and the device sleeps all the same (inferred from the kernel's code).

## Results

| Configuration | What | States | Result |
|---|---|---|---|
| RealSleep | as the kernel is, with the gap | 2824 | holds |
| nogap | without it | 2749 | holds, also PressSeen and NoCableInSleep |
| gap_key | PressSeen with the gap | 2824 | fails: the known gap |
| gap_cable | NoCableInSleep with the gap | 295 until the first failure | fails: the known gap |
| vac_sleep | "it never sleeps" | 153 until the first failure | fails, as it must |

Each mistake put in on purpose is found:

| mut_ | The mistake | Broken rule |
|---|---|---|
| nowait | sleeps without waiting for the player | NeverAsleepPlaying |
| nohold | play is allowed after letting go | NeverAsleepPlaying |
| nolook | no last look before the sleep | NoCableInSleep |
| noroute | the port is not written after the wake | PlaysOnALiveDac |
| earlylent | play is allowed before the order for the port is out | PlaysOnALiveDac |
| noquiet | no quiet after the port is written | NeverLoud |
| keepline | line out stays chosen over a sleep | NeverLoud |
| idlejump | the idle timer runs before the sleep is reported | NotOffAfterWake |
| nolight | the UI does not light the screen after a sleep | SleepEnds |

`earlylent` and `idlejump` were real mistakes in our code; both are repaired.

## Not in the model

A cable with a paused song: there the UI leaves the screen dark after the wake on purpose
(`halo_system_cable_wake(false)`), and SleepEnds says "lit" for every sleep. No test
in the repo covers it yet.

Also not: time (only "the next sleep is 60 s away, so the last one is over"), the card, the sleep
timer, Bluetooth and Wi-Fi, a failing kernel call, a crash, and whether the kernel does what
we read in it.
