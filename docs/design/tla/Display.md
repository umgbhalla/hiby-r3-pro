# Display model

`Display.tla` models the display, idle and wake code of `app/halo/port` at commit
6791cdd (the display code of 6166cef, plus "hold the power key to switch off"),
together with the kernel framebuffer queue. TLC checks the model inside
the bounds below. It does not prove the C code. Nothing here ran on the device.

## Result

- The code passes for: endless animation, kills at any step, SIGSTOP/SIGCONT with
  another program drawing, a failing GET, touch, power key, idle time. The input
  run (`code_input`) leaves out WakeHolds and TouchWakes, which fail by gap A.
- Five gaps are open (A to E). All are rare or hit only test sessions. With fixes
  A to C switched on, the model passes, including the gaps.
- The real `hiby_display.c` also ran on a fake kernel in random order. TLC could
  explain every recorded run with this model (see "Trace check").
- The version before 6166cef had five worse bugs. They are fixed; each one is kept
  as a mutant.

## What is modelled

```text
input thread  --g_mu-->  frame loop  --GET, write, wait, START-->  kernel queue
touch, power             timers, wake, draw, present                TE, EOF
                                                                      |
another program (while we are stopped)  --START, GET, write-->        v
                                                                    panel
```

| Part | Source |
|---|---|
| Two buffers, lowest free first, lowest queued first, old front freed at the refresh edge | kernel, `docs/re/k03-te-vsync.md` section 4 |
| START uses the last buffer taken and ignores its argument | same |
| init, band, present, wait_eof, SIGCONT, sleep | `hiby_display.c` |
| frame order, wake, power click, present call | `halo_hiby.cpp:halo_hiby_frame_at` |
| dim, off, wake, screen_off | `halo_system.cpp` |
| wake latch, click, release | `halo_input.cpp` |

Each action names its function. Picture contents are kept as "differs from what the
app wants now", per buffer and screen part, so the number of frames is unlimited.

## Properties

| Name | Meaning |
|---|---|
| NoOldFrame | the panel never goes back from our newer frame to an older one |
| FrameIsRight | every frame we send is exactly the wanted picture |
| NoTear | no write to a buffer that is queued or being sent |
| NoStaleLight | light goes on only over the wanted picture |
| SleepHolds | after power-off of the screen only the power key wakes it |
| WakeHolds | the press that wakes does not also put it to sleep |
| OwedCovers | every outdated part of a buffer is on its owed list |
| OffIsDark | screen off means light off |
| Converges | once nothing happens outside, the panel ends up right and lit, or off and dark, and stays so |
| TouchWakes | a power press in the dark, or a touch after an idle off, gives light |
| ChangeShown | in endless animation, a given change still reaches the panel |

Liveness assumes that the app, the refresh and the transfer keep going (weak
fairness). Deadlock is checked; it stands for GET waiting for ever in the kernel.

## Open findings in 6791cdd

Read again on 2027-01-02, and all still there. In each the code is wrong, not the model.

**A. A press or touch is lost while the screen goes dark (low).**
`enter_off` switches the light off, but `set_input_asleep(true)` runs later: at the
end of `halo_system_tick`, or after `enter_off` in `halo_system_screen_off`. A press
in between is not latched as a wake, and the next frame ignores it because the
screen was dark. The gap is well under 1 ms (estimate). The user has to press again.
Fix: call `set_input_asleep(true)` in `enter_off`, before the light goes off. Also let
a waking press clear an unread `HALO_PWR_CLICK`.

**B. SIGCONT is not handled while dark (low, test sessions only).**
`hiby_display_present` returns at `asleep` before it looks at `resumed`, and it is not
called at all while the screen is off. If the other program left the light on, its
picture stays lit until someone wakes the player. Also, `hiby_display_backlight` can
light the other program's picture for part of a frame before `resumed` is handled.
Fix: on `resumed` while asleep write light 0, and let `hiby_display_backlight` skip
the write while `resumed` is set.

**C. At start the light goes on before the first frame (low).**
`halo_system_init` calls `hiby_display_backlight` before anything was drawn. It shows
only when the light was off before, for example after a crash in the dark.
Fix: set `light_due = 1` in `hiby_display_init`.

**D. 700 ms in wait_eof may be too short (low, inferred).**
If it gives up while a frame is still queued, a second one is queued. The kernel may
then drop the newer one, and the old picture stays until something changes. The
kernel checks the panel every 500 ms and resets it on the second missed check, so a
stall can last about 1 s plus the reset (read from the disassembly, not measured).
Fix: wait 2 s.

**E. An underrun counts as a finished frame (low, inferred).**
`eof_count` reads the whole `lcdc` interrupt line. The controller raises the same line
when its FIFO runs dry (OFU). Then `wait_eof` ends early, the next wait is one frame
off, and the kernel, which takes the lowest buffer first, can show an older frame after
a newer one. The kernel masks that interrupt after about 101 of them per boot. Whether
underruns happen on this panel is not measured. Look first for "disable OFU irq" in the
kernel log and compare the `lcdc` count with the frames sent. No small fix is known.

## Bugs found in the code before 6166cef, now fixed

| Bug | Effect | Kept as |
|---|---|---|
| present only when something was drawn | a touch in the frame of the 45 s timeout left the screen on but dark | `MutNeed` |
| no SIGCONT handler | another program's picture stayed; two lost buffers made GET hang for ever | `MutNoCont` |
| direct sysfs light write | light over the old picture | `MutDirect` |
| key release and finger samples count in the dark | a power-key sleep undid itself | `MutRelease` |
| waking press also gave a click | the screen would go dark again | `MutClick` |

The `wait_eof` limit was 100 ms and is now 700 ms (see D).
`MutNeed` reproduces its bug through a failed GET, because the order of the frame
steps changed too. The dark-screen trace itself came from the model of the old code.

## Runs

Every run finished. `Display.cfg` is here, the others are in `Display_cfg/`.
Most used two screen parts; runs with input used one. "Distinct" is distinct states.

| Config | Result | Generated | Distinct | Depth | Time |
|---|---|---|---|---|---|
| Display | pass | 2,671,987 | 788,040 | 108 | 16s |
| code_boot | NoBootLight violated | 9 | 8 | 5 | <1s |
| code_cont_light | NoStaleLight violated | 11,574 | 4,835 | 15 | <1s |
| code_dark_cont | Converges violated | 18,144,480 | 4,988,656 | 118 | 2min 22s |
| code_gap_press | WakeHolds violated | 29,576 | 9,427 | 20 | <1s |
| code_gap_touch | TouchWakes violated | 61,606 | 20,812 | 74 | 1s |
| code_getfail | pass | 3,945 | 1,680 | 65 | 1s |
| code_input | pass | 4,450,560 | 1,222,056 | 116 | 1min 31s |
| code_plain | pass | 5,752 | 2,476 | 58 | 2s |
| code_stall | Converges violated | 45,386 | 15,400 | 102 | 2s |
| code_stop_any | pass | 7,383,675 | 2,278,680 | 112 | 2min 16s |
| code_underrun | NoOldFrame violated | 11,392 | 5,003 | 38 | 1s |
| fix_dark_cont | pass | 18,709,314 | 5,137,416 | 112 | 6min 06s |
| fix_dark_cont_safe | pass | 19,144,710 | 5,265,788 | 112 | 1min 17s |
| fix_input | pass | 1,842,814 | 495,272 | 88 | 1min 27s |
| fix_stop | pass | 1,417,184 | 417,884 | 101 | 29s |
| mut_click | WakeHolds violated | 8,418 | 2,772 | 14 | 1s |
| mut_darkwrite | OffIsDark violated | 10,622 | 3,478 | 13 | 1s |
| mut_direct | NoStaleLight violated | 264 | 147 | 8 | 1s |
| mut_fifo | FrameIsRight violated | 369 | 188 | 29 | 1s |
| mut_light | NoStaleLight violated | 2,506 | 994 | 12 | 1s |
| mut_need | Converges violated | 3,855 | 1,648 | 65 | 1s |
| mut_nocont | FrameIsRight violated | 127,507 | 49,696 | 45 | 2s |
| mut_nocont_hang | deadlock | 57,251 | 19,860 | 45 | 1s |
| mut_noinval | FrameIsRight violated | 374 | 200 | 18 | 1s |
| mut_nostart | deadlock | 1,224 | 534 | 37 | 1s |
| mut_nowait | NoOldFrame violated | 3,610 | 1,679 | 37 | 1s |
| mut_nowait_tear | NoTear violated | 1,076 | 516 | 29 | <1s |
| mut_oneowed | FrameIsRight violated | 1,112 | 542 | 34 | 1s |
| mut_oneowed_owed | OwedCovers violated | 383 | 191 | 27 | <1s |
| mut_release | SleepHolds violated | 14,735 | 4,754 | 16 | 1s |
| vac_change | ChangeShown violated | 9,925 | 4,022 | 65 | 1s |

"Violated" runs stop at the first error, so their counts are not full sizes.

Run one:

```sh
java -Xmx1g -cp third_party/tla/tla2tools.jar tlc2.TLC -workers 2 \
  -metadir /tmp/tlc -lncheck final -config Display_cfg/fix_input.cfg Display.tla
```

(from `docs/design/tla`, with the path to the jar adjusted)

## Can each property fail?

Yes, each one has a run that breaks it: see the "violated" rows. Two were empty before
6791cdd was modelled. `NoTear` could not fail even with the wait removed (43,369 states,
no error), because the model had no refresh edge during a transfer. `TEbusy` adds it, and
`mut_nowait_tear` now fails. `ChangeShown`, `OwedCovers` and `OffIsDark` had no failing
run; `vac_change`, `mut_oneowed_owed` and `mut_darkwrite` are new. Every step of the app
is reached in `fix_stop` or `code_input` (`trace/DisplayReach.tla`).

## Trace check

`trace/display_trace.c` runs the real `hiby_display.c` on a fake framebuffer, queue,
interrupt count and backlight, and compares the pictures pixel by pixel.
`trace/DisplayTrace.tla` lets TLC look for model steps that explain each entry.

~~~text
display_trace.c          DisplayLogs.tla         TLC + DisplayTrace.tla
random calls and   --->  74,490 entries    --->  all explained
refresh edges            from 180 runs           12 batches, about 20 s each
~~~

Five mistakes put into copies of the C file were all refused: no wait before START,
damage owed to one buffer, light before the frame, a wrong right edge of a run, no
invalidate after SIGCONT. Run it: `trace/run_trace.sh display FIRST_SEED RUNS`.
The fake kernel is our reading of the driver, so this does not check the kernel part.
`halo_hiby.cpp`, `halo_system.cpp` and `halo_input.cpp` are not in the trace.

## Limits

- Time is three steps: fresh, past dim, past off. Real durations are not checked.
- Each kernel handler is one step. The 500 ms panel reset is not modelled, except as a
  late transfer.
- A program start takes longer than the frames still queued. The 40 ms sleep after
  SIGCONT is taken as long enough for the same.
- SIGSTOP inside the first two steps of init is left out: the SIGCONT handler is not
  installed yet. TLC shows that a stop there can end in a wrong picture.
- With SIGSTOP inside `present()` only Converges is claimed: one wrong or torn frame
  is possible, because SIGSTOP cannot be blocked.
- After a restart, the first START may show the dead program's half-drawn buffer for
  one frame. That is the price of getting the buffer back.
- Left out: a failed read of `/proc/interrupts` (it counts as "finished"), other keys,
  what follows a long power press (`sync`, `/sbin/poweroff`), standby, `halo_sleep`, brightness values, errors of the light
  write, input while stopped.
