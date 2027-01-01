# Play engine: ring, jobs, gapless, edits, failures

One TLA+ model, checked with TLC on 2027-01-02. **TLC proves the model within its bounds, not the
C code.** Nothing here was tried on the player.

It models `app/core/engine/engine.c`, `eng_queue.c` and `eng_os.c`. Each action names its function.

~~~text
callers    eng_play, seek, next, edits, free    -> commands, queue (lk)
control    c_do, c_go, c_start, c_stop_audio    -> a_req, job, state
decode     d_open, d_attach, d_push, d_cut      -> ring head, track starts
audio      a_step, a_start, a_starve, a_rewind  -> ring tail, n_heard
device     plays frames, runs dry, fails        -> what the listener heard
~~~

## Result

14 bugs in `engine.c` of 00:07. In each case I read the C code again: the code was wrong, not the
model. With all 14 repairs every run passes.

`engine.c` of 02:07 has a repair for each (observed in source). `Fixes = {"all"}` was then compared with
that file and changed where it differed: C_NEWQ and C_CURGONE are queued in the same lock section as the
edit, `newq` is a counter that only C_NEWQ takes down, a jump gives up before it stops the sound when a new
queue is on its way, and `a_rewind` keeps as many frames as the ring still holds.

"Shown in C" means: the real `engine.c` of 00:07 on the Mac, with the fake decoder and output of its
own tests, did it. The same programs no longer show it with the 02:07 file.

| Fix | How bad | What went wrong | Where | Shown in C |
|---|---|---|---|---|
| `empty` | high | first track gives no frame (seek to the very end, damaged file): the screen stays on track 1 for ever | `a_start`, `a_publish` | yes |
| `prewake` | high | 192 kHz track sought to its last 0.18 s, then a 44.1 kHz track: "loading" for ever | `d_pushed`, `a_step` | yes |
| `newq` | high | Next or the end of the queue, then a new album: wrong track plays | `c_go`, `c_do` | yes |
| `deccur` | high | new queue while a track loads: starts at the first track, not the chosen one | `d_attach` | yes, 36 of 60 |
| `sdpost` | high, rare | taking back a track eats the wake-up of a new job: control waits for ever | `d_cut` | no |
| `scpost` | high, rare | waits of control eat other wake-ups: "card gone" is never read | `c_audio`, `c_job` | no, 0 of 400 |
| `route` | medium | pause by release, change of port, play: starts at 0 | `c_route` | yes |
| `gorefs` | medium | Next, and at once an earlier track is removed: one track too far | `c_go` | yes |
| `rewind` | medium | pause above 96 kHz: frames may be given back that decode is writing over | `a_rewind` | no |
| `catchup` | medium | card pulled just at a track change: play starts at 0 | `c_notes` | no |
| `starve` | low | output runs dry during a halt: up to 60 ms too much counted as heard | `a_starve` | no |
| `heardgone` | low | current track removed just as the next begins: one is skipped | `c_heard` | no |
| `newqheard` | low | new queue while stopped: an old track start moves it later | `c_do` C_NEWQ | no |
| `tiny` | low | many tracks that add up to under 60 ms fill all 16 slots: stop and start over and over | `a_step`, `a_starve` | yes, 5 s for 40 tracks of 2.3 ms |

The `sdpost` hang, as TLC shows it:

~~~text
decode                    audio            control
asks: cut the next track
sleeps on sd              cut done         new job
                          post sd          post sd     (one flag, set twice)
wakes, flag now 0                          waits for job_done
another sleep on sd                        waits for job_done
nobody posts again        sleeps           for ever
~~~

## What is checked

| Rule | Meaning |
|---|---|
| `NoOldSound`, `MuteIsMute` | after a seek, skip, pause or stop nothing old is heard |
| `Indices`, `NoOverrun` | tail <= head <= tail + ring size; track slots are not reused too early; audio reads the right frame |
| `Gapless` | no frame is dropped or repeated, also across pause, starving and a track change |
| `NoClosedUse` | no read from a closed decoder |
| `RightTrack`, `PlaceKept` | the track that should start does; play goes on where it stopped |
| `NotAhead`, `SettledShown` | never more reported than heard; at rest, track and position match |
| `SettledWork`, deadlock check | nobody sleeps while work waits (lost wake-up) |
| `Settles`, `CmdsDone` | with fair threads, every command is taken and the engine comes to rest |
| `BadSkipped`, `StopsSoon` | bad files are skipped up to the last good one; `eng_free` ends all threads |

After a device fault, frames in the device are lost. `Gapless`, `NotAhead`, `PlaceKept` and
`SettledShown` are not judged from then on.

## Run

~~~sh
cd docs/design/tla
java -Xmx2g -XX:+UseParallelGC -cp ../../../third_party/tla/tla2tools.jar tlc2.TLC -workers 2 \
     -metadir /tmp/tlc -config Engine.cfg Engine.tla
# the others: -config Engine_cfg/NAME.cfg
~~~

`Engine.cfg` is the same as `all_transport`. "commands" is how many the callers give after the first
Play. "every": all orders of steps. "real-time": one core, and nothing else runs while the audio
thread can. Times are from a faster Mac with 4 workers, often several runs at once.

### All repairs: must pass. All finished with an empty queue

| cfg | scenario, commands | order | result | states | depth | time |
|---|---|---|---|---|---|---|
| all_gapless | gapless, 0 | every | pass | 124,783 | 104 | 16s |
| all_bad | bad, 0 | every | pass | 544,786 | 139 | 1m 05s |
| all_seekend | seekend, 1 | every | pass | 569,414 | 105 | 33s |
| all_transport | transport, 1 | every | pass | 1,845,958 | 161 | 2m 28s |
| all_stop | stop, 1 | every | pass | 1,385,827 | 161 | 1m 57s |
| all_allbad | allbad, 1 | every | pass | 38,350 | 84 | 7s |
| all_lost | lost, 1 | every | pass | 605,365 | 125 | 53s |
| all_hires | hires, 1 | every | pass | 2,388,346 | 182 | 3m 28s |
| all_rates | rates, 1 | every | pass | 2,833,897 | 157 | 3m 49s |
| all_fault | fault, 1 | every | pass | 7,351,699 | 186 | 5m 04s |
| all_faults | faults, 1 | every | pass | 1,960,989 | 141 | 3m 15s |
| all_edit | edit, 1 | every | pass | 3,206,470 | 142 | 5m 15s |
| all_remove | remove, 1 | every | pass | 3,686,556 | 161 | 4m 07s |
| all_quit | quit, 1 | every | pass | 7,704,924 | 147 | 9m 10s |
| all_route | route, 2 | every | pass | 3,671,832 | 162 | 3m 47s |
| all_newq | newq, 2 | every | pass | 10,200,350 | 220 | 2m 07s |
| rt_transport | transport, 2 | real-time | pass | 1,848,575 | 234 | 32s |
| rt_stop | stop, 2 | real-time | pass | 1,084,372 | 234 | 22s |
| rt_seekend | seekend, 2 | real-time | pass | 198,582 | 147 | 6s |
| rt_lost | lost, 2 | real-time | pass | 417,158 | 186 | 16s |
| rt_bad | bad, 1 | real-time | pass | 579,119 | 179 | 16s |
| rt_route | route, 3 | real-time | pass | 2,747,014 | 232 | 56s |
| rt_rates | rates, 2 | real-time | pass | 2,445,426 | 207 | 47s |
| rt_hires | hires, 2 | real-time | pass | 1,748,424 | 303 | 1m 01s |
| rt_fault | fault, 2 | real-time | pass | 7,479,174 | 263 | 3m 03s |
| rt_edit | edit, 2 | real-time | pass | 4,427,480 | 195 | 2m 24s |
| rt_edit3 | edit3, 2 | real-time | pass | 3,582,692 | 184 | 2m 10s |
| rt_remove | remove, 2 | real-time | pass | 4,970,093 | 225 | 1m 37s |
| rt_quit | quit, 2 | real-time | pass | 8,097,191 | 203 | 2m 33s |
| rt_newq | newq, 3 | real-time | pass | 6,331,562 | 303 | 2m 07s |

### Liveness, all repairs: must pass

| cfg | scenario, commands | order | result | states | depth | time |
|---|---|---|---|---|---|---|
| live_gapless | gapless, 0 | every | pass | 124,783 | 102 | 56s |
| live_bad | bad, 0 | every | pass | 544,786 | 135 | 7m 57s |
| live_transport (Settles) | transport, 1 | every | pass | 1,845,958 | 161 | 1m 36s |
| live_cmds (CmdsDone) | transport, 1 | every | pass | 1,845,958 | 161 | 1m 59s |
| live_lost | lost, 1 | every | pass | 605,365 | 123 | 5m 56s |
| live_quit | quit, 1 | real-time | pass | 969,831 | 157 | 7m 40s |
| live_fault | fault, 1 | real-time | pass | 1,243,042 | 192 | 7m 15s |

### One repair taken away: must fail

| cfg | scenario, commands | order | result | states | depth | time |
|---|---|---|---|---|---|---|
| without_empty | seekend, 1 | every | fails: SettledShown | 464,671 | 72 | 19s |
| without_prewake | rates, 1 | every | fails: SettledWork | 279,894 | 60 | 9s |
| without_route | route, 3 | real-time | fails: PlaceKept | 1,236,467 | 67 | 30s |
| without_newq | newq, 3 | real-time | fails: RightTrack | 2,820,222 | 65 | 1m 18s |
| without_deccur | newq, 2 | every | fails: RightTrack | 179,385 | 33 | 8s |
| without_sdpost | edit, 2 | real-time | fails: deadlock | 1,615,477 | 66 | 24s |
| without_scpost | lost, 1 | every | fails: SettledWork | 72,480 | 40 | 20s |
| without_starve | transport, 1 | every | fails: NotAhead | 50,728 | 34 | 5s |
| without_rewind | hires, 1 | every | fails: NotAhead | 223,784 | 52 | 1m 32s |
| without_catchup | lost, 1 | every | fails: PlaceKept | 247,187 | 50 | 10s |
| without_gorefs | remove, 2 | real-time | fails: RightTrack | 330,984 | 53 | 7s |
| without_heardgone | remove, 2 | real-time | fails: RightTrack | 3,898,510 | 75 | 1m 07s |
| without_newqheard | newq, 3 | real-time | fails: SettledWork | 3,513,255 | 85 | 42s |
| without_tiny | bad, 0 | every | fails: Settles, BadSkipped | 538,620 | 135 | 1m 07s |

### One mistake put in: must fail

| cfg | scenario, commands | order | result | states | depth | time |
|---|---|---|---|---|---|---|
| mut_halt_first | transport, 1 | every | fails: MuteIsMute | 12,035 | 26 | 6s |
| mut_ahead_unchecked | transport, 1 | every | fails: NotAhead | 25,168 | 31 | 8s |
| mut_no_ack | transport, 1 | every | fails: Indices | 94,709 | 38 | 10s |
| mut_no_rewind | transport, 1 | every | fails: NotAhead | 23,711 | 30 | 7s |
| mut_read_closed | bad, 0 | every | fails: NoClosedUse | 366 | 18 | 3s |
| mut_no_recheck | gapless, 0 | every | fails: SettledWork | 73,171 | 58 | 6s |
| mut_no_room | hires, 2 | real-time | fails: Indices | 85,387 | 66 | 5s |
| mut_cut_late | edit, 1 | every | fails: Indices | 891,064 | 52 | 54s |
| mut_no_post | transport, 1 | every | fails: CmdsDone | 1,872,286 | 161 | 8m 26s |

In those runs an earlier rule breaks first. These four check one rule alone:

| cfg | mistake | scenario | result | states | depth | time |
|---|---|---|---|---|---|---|
| only_oldsound | halt_first | transport | fails: NoOldSound | 16,261 | 29 | 5s |
| only_gapless | no_rewind | transport | fails: Gapless | 78,751 | 37 | 7s |
| only_overrun | no_space | hires | fails: NoOverrun | 18,155 | 36 | 5s |
| only_stops | quit_no_post | quit | fails: StopsSoon | 963,513 | 157 | 1m 40s |

`NoOverrun` says something only where the queue is longer than the ring: hires, rates, bad, lost,
and edit after an insert. With `no_space` it still holds in transport and gapless, whose 3 frames fit in the ring.

| Mutant | Mistake |
|---|---|
| `halt_first` | control silences the output before it tells audio to stop |
| `no_ack` | control does not wait for audio's answer |
| `ahead_unchecked` | audio reports a position without looking for a new request |
| `no_rewind` | frames the output did not play are not given back |
| `no_room` | giving back does not ask whether they are still in the ring |
| `read_closed` | decode goes on reading after it closed a bad file |
| `no_recheck` | decode sleeps without a second look at the ring |
| `cut_late` | a track is taken back though audio has begun it |
| `no_post` | a command is queued without waking control |
| `no_space` | decode writes without asking for free space |
| `quit_no_post` | the end is set without waking audio |

### Is everything reached

`EngineReach.tla` with `Engine_cfg/Seen.cfg`, once for each of 16 scenarios (one worker, all finished): every
program step of the three threads, all 10 commands and all 13 "if" parts of the rules are reached in at least
one scenario. Only `stop5` is not; it exists for the mutant `no_ack`.

### The code of 00:07, no repairs

| cfg | scenario, commands | order | result | states | depth | time |
|---|---|---|---|---|---|---|
| today_gapless | gapless, 0 | every | pass | 124,919 | 96 | 16s |
| today_transport | transport, 1 | every | fails: NotAhead | 53,276 | 34 | 23s |
| today_seekend | seekend, 1 | every | fails: NotAhead | 26,820 | 38 | 5s |
| today_lost | lost, 1 | every | fails: NotAhead | 42,451 | 36 | 8s |
| today_newq | newq, 2 | real-time | fails: RightTrack | 70,648 | 42 | 6s |

## Limits

- Small: 1 to 5 tracks of 0 to 5 frames, ring of 3 to 5 frames, 2 or 3 track slots, at most 3 commands.
- Three commands only with the real-time order. With every order, one or two.
- Memory is in order. Missing barriers would not show. `words_put`/`words_get` is one step.
- Each output call is one step. `Output.tla` covers the output itself.
- Not in the model: live sources, fades, EQ, speed, the tail of the resampler, shuffle, repeat, DSD
  modes, move and insert at other places, a full command queue, the rule that forgets failures after 10 s.
- "Settles" has no time in it. It does not say how long a command takes.
- `RightTrack` does not judge a removal that overtakes a Next which control has not read yet.
- A crash is not modelled. The engine keeps nothing on disk; `player_store.c` does, see `Lifecycle.md`.
- `player.c` is not in this model. I read it only for the calls it makes.
- No recorded run of the C code was checked against this model. Its steps are changes of atomics in the middle
  of functions, and `engine.c` has no place to hook a recorder in. `Output.md` has such a check.

Two open bugs in `engine.c` of 02:07, outside the model because it has no fades. Both were shown by running
the real C code with its fake output on the Mac, and both only happen with a crossfade time set:

- `a_fail`: the output fails during the fade of a Next. Nobody answers `A_FADE`, so control waits for the
  fade time plus 2.5 s: the next track came after 3.0 s instead of 0.9 s.
- `C_CURGONE`: the playing track is removed while a jump fades. The jump's target starts, then starts once
  more from 0. A jump with a seek to 60 s ended at 0 s.

Seen while reading the 00:07 file, not modelled: the end of the queue may be reported before the last
track's event; after a device fault the frames in the device are skipped.
