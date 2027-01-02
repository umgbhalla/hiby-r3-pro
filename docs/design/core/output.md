# Output: volume safety, ALSA, and the sinks

Date: 2027-01-02. Owner: core-output. Code: `app/core/output/`. Contract: [CORE-SPEC.md](../CORE-SPEC.md), section 4, and `app/core/include/output.h`.

**Status: nothing here has run on the player.** It builds without warnings for the Mac and for the device. Its tests run on the Mac against a mock of the kernel. The mock follows the reports in `docs/re/`, which read the kernel's code and did not run it. If a report is wrong, the mock is wrong in the same way. Ask the owner before the first sound, headphones out.

## Files

| File | What |
|---|---|
| `output.c` | the state machine, rates, digital volume, fade-in, crash handlers |
| `out_mixer.c` | ES9218/ES9219 controls of card 0; null mixer |
| `out_alsa.c` | PCM through raw ioctls: analog, S/PDIF, USB, native DSD |
| `out_bt.c` | Bluetooth through the stock `aplay` |
| `out_wav.c` | WAV file sink, null sink, and `out_sink_paced`: silent, at real speed, for load tests on the player (added by another agent, used by `player.c` for `/dev/null`) |
| `out_kern.c`, `out_kern.h` | the one door to the kernel and the clock; the mock goes behind it |
| `out_kabi.h` | kernel structures, with size and offset checks at compile time |
| `out_extra.h` | three calls that are not in `output.h` yet, see "Header changes" |
| `test/` | mock kernel, tests, `run.sh` |

No third-party code. tinyalsa was not needed: eight PCM and three control ioctls are enough. Most numbers are the ones the stock player uses (p36). Two are not in the reports and come from the standard ALSA layout **(inferred)**: `STATUS` (0x406c4120) and `DROP` (0x20004143).

## How a start goes

| Step | What happens | Time |
|---|---|---|
| 1 | both channels to 255, device set up, two periods of silence written. That starts the stream, and the kernel queues its unmute job | 11 ms or more, for the FPGA |
| 2 | silence flows, and 255 goes out again every 10 ms. The job may set the loudest volume at any moment in here | 150 ms |
| 3 | the register goes to the target in steps of at most 8 (4 dB) every 10 ms, still on silence | up to 320 ms |
| 4 | music, faded in over 50 ms | |
| 5 | for 1 s after the start the volume is written again every 50 ms, in case the job was late. After that, once a second for as long as it plays | |

A start takes about 0.4 s at a normal volume, not the 0.2 s that CORE-SPEC guesses. Two things can make it shorter after check S1: a smaller `settle_ms`, or bigger steps while only silence flows.

- **Stop:** 255 first, then the stream is dropped. It stays set up, so the next start at the same rate does not touch the FPGA clock.
- **Port change:** stop, close, 255, switch, 255 at once, filter.
- **Fault:** 255, drop, close. If 255 cannot be written, the port goes to off, which cuts the DAC's supplies. Only `out_route` leaves this state. A volume write that fails while playing is a fault too, never an underrun: the engine must not start again on a DAC it cannot turn down.
- **Underrun:** `out_write` returns `CORE_ERR_IO` with the state CLOSED. The engine fills its buffer and calls `out_start`, which runs every step again. It cannot go on in any other way.
- **DSD frames** cannot be faded or scaled. The register stays at 255 until the first sound is heard and then rises.

## Differences from CORE-SPEC

| Spec | Here | Why |
|---|---|---|
| volume written again at 300 and 1000 ms | every 50 ms for 1 s, then every second | a late job would otherwise play loud for up to 0.7 s, and one later than 1 s for good |
| 255 written once after settling | every 10 ms while settling | the same |
| Bluetooth config in `/data/hibyui/core/bt/` | `/tmp/hibyui-bt.conf` | no flash writes |
| no lock across a device write | the stream lock is held for one bounded sink call, 20 ms at most | only a stop waits for it. `out_set_volume` never does: on every port it takes the volume lock alone |
| USB is card 3 | the card whose driver is `USB-Audio` | the number is not certain (U3) |

## Limits

- **Rates.** Analog 32 to 384 kHz, S/PDIF up to 192, Bluetooth 44.1 and 48. 88.2 and 96 for LDAC are not offered, because this layer does not know the codec. USB: what the DAC reports when it is routed.
- **Periods.** Stock sizes, 4 periods, never more than 127. A digital port gets less sound queued ahead, so that a lower volume is heard soon. A stream with two periods used to wait for ever at its start; it now starts.
- **Other DACs.** Only the ES9218/ES9219 driver is accepted, known by its controls. On a CS43131 player every jack is refused and no register is touched. USB and Bluetooth still work there.
- **DoP** on the jacks is allowed but unproven (D2). On S/PDIF and USB it has no volume, so it starts only at volume 100, high gain, balance 0. Otherwise: `CORE_ERR_UNSAFE`, and the engine converts to PCM.
- **Native DSD** is refused by `out_start` until D1. The sink can already do it: 8 bytes a frame from the engine, two 4-byte frames for the kernel. If D1 shows a different word size, change `unit` in `out_alsa.c`.
- **S/PDIF, USB and Bluetooth have no register to silence them.** A stop waits for the running sink call and then drops the stream: up to about 20 ms, plus a process to end for Bluetooth.
- **The USB DAC's own volume control is left alone.** We scale the samples.
- **Bluetooth position** is a guess from the clock, with 0.2 s of delay assumed until B2.
- **A pause on S/PDIF, USB or Bluetooth cuts the sound at full level** and may click. Samples that are queued cannot be changed without rewinding the kernel's buffer, which nobody has tried on this kernel.
- **Crash handlers** cover twelve signals, SIGXCPU among them: the kernel sends it to a real-time thread that runs for 3 s without a pause. They need the program's own handlers to be installed first. `kill -9` cannot be caught: the kernel then closes the stream and mutes **(inferred, S7)**.
- **What no code can fix:** if every kernel call fails right after a port change, an ES9219 stays on at full level with nothing playing. The tests count these cases.

- **A volume write that fails** makes the output quiet before anybody else can touch the volume (bus #589), in `out_set_volume` and between writes.

## Header changes asked for

Asked of core-contract on the bus (#491), no answer yet. The engine already uses `out_extra.h`. Until then they are in `out_extra.h`: `out_underruns`, `out_emergency_quiet` with `out_install_guard`, and `settle_ms = -1` for exact comparisons with the WAV and null sinks.

## Tests

```sh
sh app/core/output/test/run.sh WORKDIR
```

Builds with `-Wall -Wextra -Wpedantic -Werror`, runs under ASan and UBSan, runs the thread test under ThreadSanitizer, then builds for mips. Output of the last run on the Mac:

```text
== host, ASan and UBSan
start                   6912 checks, 0 failed
fault injection: 1041 calls in the scenario, 11900 runs; in 5 of them every later call failed and the
  DAC could not be made quiet, but no stream ran
faults                215526 checks, 0 failed
volume                   164 checks, 0 failed
latejob                 3470 checks, 0 failed
deadvolume                56 checks, 0 failed
underrun                  44 checks, 0 failed
position                1636 checks, 0 failed
rates                    821 checks, 0 failed
digital                  136 checks, 0 failed
dsd                      240 checks, 0 failed
dopmarkers              1828 checks, 0 failed
digitalqueue            1965 checks, 0 failed
volumewaits               36 checks, 0 failed
twoperiods               142 checks, 0 failed
refusals                  51 checks, 0 failed
wav                       33 checks, 0 failed
paced                     13 checks, 0 failed
bluetooth                 22 checks, 0 failed
emergency                 34 checks, 0 failed
random                 33923 checks, 0 failed
threads: 251 writes, 24 cancelled, slowest halt 20.4 ms (host)
threads                   91 checks, 0 failed
PASSED: 267143 checks, 0 failed
== host, ThreadSanitizer, the thread test
threads: 214 writes, 24 cancelled, slowest halt 19.9 ms (host)
threads                   91 checks, 0 failed
PASSED: 91 checks, 0 failed
== mips
269236 bytes  WORKDIR/mips/test_output
OK
```

The mock "listens": it plays every frame through the registers of that moment. A test fails if a single sample that is not silence meets less attenuation than the volume allows.

| CORE-SPEC rule | Test |
|---|---|
| 1, 2, 3: silence and quiet first | `start`: 3 jacks, 9 rates, 2 bit depths, both DACs, both readings of the unmute job. Also checks that every sample arrives unchanged |
| 4: an error at any call ends quiet | `faults`: fails each call of a long session in turn, with 5 error codes, once or for good |
| 5: bad volume is silence | `volume` |
| 6: never louder than 4 dB per 10 ms | `start`, `volume`, `underrun`, `dsd`, `random`, `threads` |
| 7: full start after an underrun | `underrun` |
| 4, for the volume itself: a write that fails is a fault | `deadvolume` |
| the rest | late unmute job, position within 2 ms of the mock's true position, the paced sink on the real clock, rates, digital volume, DoP markers, WAV, Bluetooth with a stand-in for `aplay`, signals, 400 random sessions, threads |

To see whether the tests notice mistakes, 15 mistakes were put into the code one at a time. Twelve were caught, and one more made the tests hang. Two were not noticed: a quiet write that a second one makes redundant (kept), and a check that turned out to be unnecessary (removed).

Two checks outside this file found five more mistakes. All are fixed, and each fix has a test that fails without it:

- The thread test failed once on a busy Mac. The 10 ms between two louder steps were counted from before the register write, so a thread that lost the CPU there could take the next step too early.
- tla-output checked a model of the code (`docs/design/tla/Output.tla`). A failed volume write was counted as an underrun, so the engine started again. An unmute job in the last 0.2 ms of settling was missed at volume 0. One during the silence at the end of a track was corrected late. One more than 1 s after the start was never corrected.

Four tests came with the review fixes of 2027-01-02, and each fails on the code before: `dopmarkers` (the two DoP markers take turns across every stop), `digitalqueue` (how much sound waits on a digital port), `volumewaits` (volume down returns at once while a write is held up) and `twoperiods`. `emergency` now has all twelve signals. `engine/test/test_hearing.c` runs the engine on this output and the mock kernel.

**From core-testkit**, on the code before those fixes, under ASan and UBSan on the Mac: `test_safety` passes (250 kernel calls, each made to fail once, 23807 checks) and so does `test_engine` (636 checks, the engine on top of this output).

**On mips:** an earlier build of the tests ran under `qemu-mipsel -cpu 24Kf`, in user mode. `volume`, `underrun`, `position`, `rates`, `digital`, `dsd`, `refusals`, `wav`, `bluetooth` and `emergency` passed. `latejob` ran out of its 100 s. `threads` failed two speed limits (no write got through, slowest stop 1.0 s), because the emulation was too slow on a busy Mac. Those limits are looser now. `start`, `faults` and `random` were not tried. **The final code has not run on mips at all:** it builds, but the sample copy loop, the ramp clock and the fixes above are newer than that run. Check T1 covers it.

## Cost

| | Value | Source |
|---|---|---|
| Code in the program | at most 55 KB, stripped | measured: a static mips program with it, minus an empty one. The C library parts are counted in |
| Memory | 10 KB for the output, 8 KB for the sink, 1.4 KB static | measured from the structures |
| Kernel buffer | 128 KB up to 48 kHz, 256 KB at 96, 1 MB above, at 24 bits | calculated |
| CPU, 24-bit analog, 192 kHz | about 1% | **estimate**: 20 mips instructions a frame in the copy loop, plus about 800 system calls a second and the kernel's own copy |
| CPU, digital volume, 192 kHz | about 2% | **estimate** |
| Host: analog, digital volume | 0.1 to 0.5 and 1.5 to 3.3 ns a frame, over several runs | measured on the Mac. Says nothing about the player |
| Slowest stop with threads | 15 to 21 ms | measured on the Mac, against the mock |

Nothing allocates after `out_route`.

## Checks on the player

Numbers are those of [DEVICE-CHECKS.md](../DEVICE-CHECKS.md). In this order:

1. **S1, S2, S3** (silent): does the unmute job set 0, what does a port change leave behind, is it the ES9218.
2. **T1**: run the mips `test_output` from `WORKDIR/mips` in `/tmp`. It uses the mock and makes no sound.
3. **New, silent:** a start with volume 0. Does `STATUS` work with our structure, and does its time stamp stay at the last pointer move? If not, the position is wrong by up to one period (170 ms at 192 kHz).
4. **New, silent:** does `DROP` followed by `PREPARE` play again without a new setup? The stock player closes the device instead.
5. **S7**: `kill -SEGV` and `kill -KILL` while playing at a low level.
6. **S4**: is "Left" the left channel. **S5**: clicks at start, stop and port change. **S6**: 2.5 mm.
7. **L1**: speed at each rate. **O1**: how long a start really takes.
8. **D2, D1, D3** for DSD. **O2** S/PDIF, **U3** USB, **B2** Bluetooth with its real delay.
