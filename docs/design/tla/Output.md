# Output.tla: volume safety

Model of `app/core/output/` (output.c, out_alsa.c, out_mixer.c as of 2027-01-02
02:26), checked with TLC. **It proves the model within the bounds below, not the C
code.** Nothing here ran on the player.
Recorded runs of the real C files fit the model, see "Recorded runs" below.

**Result:** the current code passes every rule. On the way TLC found six bugs in
earlier versions; all are fixed, and each is kept as a configuration that must fail.

~~~text
kernel job    start ... writes 0 (loudest), late
audio thread  255 > silence > wait > 255 > ramp up > music, repeat the volume
stop          raise halt_pending > 255 > wait for io > DROP > wake audio thread
rule          music is never heard while the register holds a value not ours
~~~

## Rules

| Name | Meaning |
|---|---|
| NoLoud | No music is heard while a channel holds a loud value we did not write |
| StartQuiet | The stream starts only after both channels got 255, with no port change since |
| MusicRunning | Music enters the buffer only in RUNNING |
| StopsClosed | CLOSED and FAULT have no running stream; FAULT has none open |
| HaltQuiet | After a stop wrote 255, we write nothing louder until the stream is dropped |
| RateOK | At most one step up per tick (4 dB per 10 ms) |
| SwitchCovered | After a port change both channels are written before anyone else gets the mixer |
| NotLouder | The register is not left louder than the user asked |
| VolErrFault | A failed volume write by the audio thread ends in FAULT |
| NoLockCycle | No deadlock between the locks `io` and `mix` |
| HotBound | If the unmute job is later than we wait, a wrong volume is heard only for a few ticks |
| HaltEnds | Liveness: every stop finishes |
| NoLostWake, StartEnds | Liveness: the audio thread wakes after a stop; no start hangs |

Liveness assumes: threads get CPU time, the DAC plays, kernel calls return, and a thread
that wants `mix` gets it in the end. For `io` only the weak form is assumed, so a stop
must win through `halt_pending`. TLC's deadlock check was on in all runs.

## Runs of the current code

All finished with no error.

| Configuration | What | Distinct states | Depth | Time |
|---|---|---|---|---|
| Output | c1 stops and changes port, c2 sets the volume | 7,667,864 | 174 | 6 min 31 s |
| fail_route | the same without c2, every kernel call may fail | 12,681,864 | 153 | 8 min 3 s |
| fail_volume | stops and volume, every kernel call may fail | 38,831,414 | 162 | 8 min 56 s |
| crash | fatal signal or SIGKILL at any moment, calls may fail | 9,593,933 | 116 | 6 min 23 s |
| dsd | DSD start, the volume rises while music plays | 1,956,114 | 146 | 1 min 40 s |
| twostops | two threads stop and change port | 3,902,169 | 129 | 5 min 45 s |
| twosetters | two threads set the volume | 3,971,523 | 136 | 6 min 7 s |
| clocks | as Output with longer times and 4 buffer chunks | 26,663,989 | 164 | 9 min 45 s |
| late | unmute job late, within 1 s: wrong volume at most 3 ticks | 672,945 | 202 | 25 s |
| very_late | unmute job later still: at most 5 ticks | 1,104,344 | 239 | 1 min 21 s |
| live | liveness: every stop ends, against volume changes | 615,454 | 134 | 3 min 57 s |
| live_wake | the same: the audio thread wakes, every start ends | 615,454 | 134 | 2 min |
| live_route | liveness: stops and port changes | 449,629 | 124 | 2 min 40 s |
| live_fail | liveness: stops, every kernel call may fail | 828,468 | 112 | 5 min 43 s |

Times are from a shared 16-core Mac with 4 TLC workers, often four runs at once.

## Found by TLC, since fixed

Each was confirmed by reading the code: the code was wrong, not the model.

| Configuration | Bug | Rule broken |
|---|---|---|
| Old_clock_last | The settle loop wrote 255, then read the clock. An unmute job in between was missed at volume 0, because the ramp then writes nothing | NoLoud |
| Old_mixer_io | `put()` returned the code for an underrun, so a failed volume write ended CLOSED and the engine restarted at once | VolErrFault |
| Old_finish_no_service | `out_finish` did not repeat the volume while it wrote its padding | HotBound |
| Old_repeat_stops | No repeat after 1 s: a later job left the loudest volume for good | HotBound |
| Old_last_up | `last_up` was taken before the register write, so two steps up could follow each other at once | RateOK |
| Old_setter_gap | After a failed write, `out_set_volume` unlocked before it went quiet. The repeat could put one channel back up | RateOK |

Old_clock_last needs bad luck three times: volume 0, a job in that short gap, and
`out_set_volume` holding the lock at the first repeat. Old_finish_no_service and
Old_repeat_stops matter only if the unmute job is late (device check S1).

The model was wrong five times, and was corrected: RateOK counted a second write of the
same value; time passed between the two register writes of one kernel job; the timing
guard let time pass while a thread could run; SwitchCovered was cleared too early;
NotLouder did not allow for a stop already on its way.

## Mutants

Coding mistakes put into the model on purpose. TLC caught all 14.

| Configuration | Mistake | Caught by |
|---|---|---|
| Mut_no_settle | no wait after the start | NoLoud |
| Mut_left_only | 255 written to one channel only | StartQuiet |
| Mut_recover_in_place | after an underrun: PREPARE and go on with music | StartQuiet |
| Mut_no_rate_limit | `may_rise` always true | RateOK |
| Mut_ramp_ignores_halt | the ramp does not look at `halt_pending` | HaltQuiet |
| Mut_setter_ignores_live | `out_set_volume` does not look at `live` | HaltQuiet |
| Mut_no_quiet_after_switch | no 255 after the port switch | SwitchCovered |
| Mut_no_halt_flag | `out_write` does not look at `halt_pending` | HaltEnds |
| Mut_no_broadcast | `end_stop` forgets to wake the audio thread | NoLostWake |
| Mut_no_drop | a stop does not DROP the stream | StopsClosed |
| Mut_down_waits | `out_set_volume` puts off a quieter value | NotLouder |
| Mut_settle_music | music instead of silence while settling | MusicRunning |
| Mut_mix_held | a stop keeps `mix` while it waits for `io` | NoLockCycle |
| Mut_clock_restart | the settle clock starts again in every round | StartEnds |

So every rule except TypeOK is broken by at least one mistake. `OutputReach.tla` with
`Output_cfg/Seen.cfg` checks the other half: all 45 program steps and all 19 "if" parts of the
rules are reached (16.5 million states, 7 min 52 s, one worker). Reach_music and Reach_fault are
the short form for music and FAULT.

## Recorded runs

`trace/output_trace.c` runs the real C files on `test/mock_kernel.c` with three threads and
writes down every kernel call, every kernel event and every start and end of a call.
`trace/OutputTrace.tla` then asks TLC: can the model do exactly this, same thread, same order,
same values, same results, clock within one tick?

~~~sh
JAVA=java docs/design/tla/trace/run_output.sh 3          # 7 scenarios, seeds 1 to 3
SRC=/some/copy/of/output docs/design/tla/trace/run_output.sh 6 plain
~~~

| What | Result |
|---|---|
| current code: plain, route, fail, deadctl, late, dry, two, 12 seeds each | 84 of 84 explained to the last entry (420 to 590 each) |
| fail and deadctl, 28 more seeds each | 56 of 56 |
| no wait after the start; no repeat of the volume; no 255 after a port change; no 255 at a stop; left channel only | 30 of 30 rejected |
| `feed` or the ramp does not look at `halt_pending` | 8 of 12 rejected |
| the old `put()` error code | 10 of 46 rejected |
| the old gap in `out_set_volume` | 3 of 40 rejected |
| `out_finish` without the repeat | 1 of 24 rejected |
| no rate limit | 0 of 30: two setters must meet inside one tick, and the clock is only exact to one |

The recorded runs and a second reading of the code showed four things that the model had wrong
or left out. All are in it now:

- After the look at `halt_pending` a stop can come in, and one more chunk is still written after
  its 255. Harmless: the volume is down and the DROP waits for `io`.
- STOP, an underrun and a close also queue the kernel's job, with "mute".
- `out_route` closes the sink before it takes `mix`, and a switch to the same port does not
  reset the registers.
- New parameters close the stream before it is set up again.

The mock kernel was written by us. It is not the driver, so this ties the C code to the model and
not to the player.

## Bounds and limits

- The register has 4 values: 0 loudest, 3 stands for 255. One step stands for 8.
- Settle is 1 to 3 ticks, the buffer 2 to 4 chunks, at most 2 control threads.
- The main runs assume the unmute job ends within `settle_ms`. Whether it does is
  **device check S1**. If not, a wrong volume can be heard until the next repeat: 50 ms plus
  one wait for the sink in the first second, about 1 s later on (from the code, not
  measured). Gaps between two `out_write` calls come on top.
- `HotBound` runs assume that code takes no time; only sleeping and waiting do.
- We assume a register write that reports success reached the chip. The driver always
  reports success (k07), so a broken I2C bus is not covered.
- Between the crash handler's 255 and its DROP another thread may write the normal volume
  again. That is the level already playing. RateOK is not counted from there on.
- Not modelled: digital gain and the sample fade (S/PDIF, USB, Bluetooth), out_bt.c,
  different left and right volume, `*unheard`, `out_set_filter`, `out_free`, the
  2 s stuck-sink limit.
- Liveness with failing calls was checked for stops only (live_fail), not for port
  changes. Two control threads doing everything while calls fail was too big to finish.
  Neither counts as checked.

## Run

~~~sh
java -Xmx2g -XX:+UseParallelGC -cp third_party/tla/tla2tools.jar tlc2.TLC \
  -workers 2 -lncheck final -metadir /tmp/tlc-output \
  -config docs/design/tla/Output_cfg/crash.cfg docs/design/tla/Output.tla
~~~

`Output.cfg` is beside the model; the others are in `Output_cfg/`. The first line of each
says what TLC must report. To follow a change in the C code, change the action that
names the function.
