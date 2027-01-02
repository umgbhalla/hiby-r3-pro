# Engine and player

Date: 2027-01-02. Owner: core-engine. Code: `app/core/engine/`. Contract: [CORE-SPEC.md](../CORE-SPEC.md) and `engine.h`, `player_api.h`, `decoder.h` (`dec_open`) in `app/core/include/`.

**Status: nothing here has run on the player.** It builds without warnings for the Mac and for the device. All tests ran on the Mac. The Linux-only code (futex sleeping, real-time scheduling through the raw syscall, `posix_fadvise`) has been compiled but never run.

## Files

| File | What |
|---|---|
| `engine.c` | the three threads, the ring, every `eng_` call |
| `eng_queue.c` | play order, shuffle, repeat |
| `eng_dsp.c` | ReplayGain, tone sliders, EQ, width, the ten presets |
| `eng_resample.c`, `eng_stretch.c` | sample rate; speed without a pitch change |
| `eng_pipe.c` | decoder output to ring frames: mix to stereo, speed, rate, DSD |
| `eng_file.c`, `dec_open.c` | buffered file reading; choosing a decoder |
| `eng_os.c` | threads, sleeping, real-time, clock |
| `player.c` | `player_api.h`: joins everything, volume cap, ports, sleep timer, events |
| `player_work.c` | worker thread: lists, art, lyrics, playlists, scan |
| `player_store.c` | `queue.txt` and `resume.txt` |
| `test/` | fakes, tests, `run.sh` |

No third-party code.

## How it plays

~~~text
decode thread:  file -> decoder -> stereo -> speed -> rate -> RING (2 MiB)
audio thread:   RING -> ReplayGain -> tone -> EQ -> width -> out_write
control thread: commands, out_route, out_halt, events
~~~

- **Ring.** One writer, one reader, no lock. 8 bytes a frame: 5.9 s at 44.1 kHz, 0.7 s at 384 kHz. Up to 16 track starts are noted in it.
- **Gapless.** The next track's samples follow directly. The track event fires when its first frame is *heard*. Resampling also runs across the join without a break.
- **Pause** is a halt. The frames the output had not played yet are still in the ring, so resume goes on at the exact frame without opening or seeking.
- **Queue edits** while the next track is already decoded: the decode thread asks the audio thread to give those frames back. It stays gapless. If the track is already being written it is heard, and the player moves on from there.
- **Seek, skip, jump** are halt, refill, start. Playback starts once a quarter of a second is ready. Several quick skips count as one.
- **The audio thread** takes no lock, allocates nothing and opens no file.
- **What must get through.** Pause, stop, a change of port and the release of the device are taken even when 32 commands wait, and they end a skip that is still fading. Other commands get `CORE_ERR_BUSY` a little earlier.
- **The screen and the decoder.** The decoder runs before the thread that draws (nice -10). While the screen is lit it tops the ring up 4096 frames at a time, so it never holds the CPU for long, and the ring stays nearly full. With the screen off it waits until half is empty and fills it in one go: fewer wake-ups. The UI says which with `pl_screen`; lit is the default. At 24/96 on a Mac with a fake decoder: 5,000 frames in one go instead of 115,000, and never less than 223,000 frames ready instead of 114,000. A start, a skip and a seek still fill the first half of the ring in one go, about 70 ms at 24/96 by the count in [../ui2/DRAW-BUDGET.md](../ui2/DRAW-BUDGET.md).
- **Slow servers.** A radio address that gives nothing useful for 15 s is given up. Any command ends the wait at once.
- **Errors.** A bad file is skipped, and ten in a row stop the player. If the card is gone, it pauses and keeps the place. An underrun restarts through the output's full quiet start. An output fault gets one new try after 1 s, then a pause and a notice.

## What the player part decides

| Situation | What happens |
|---|---|
| Volume | never above `CFG_VOLUME_MAX`, set before the first port is opened |
| Plug of the port in use pulled | pause is sent from the services' own thread, before anything else. The port then changes, and sound stays off until Play |
| Bluetooth, USB DAC or 2.5 mm appears while playing | sound goes on there, after a full quiet start |
| Line out chosen while playing | pauses first, because the level jumps to -6 dB fixed |
| Line out chosen with nothing in the 3.5 mm socket | refused, with a notice |
| A plug goes in | the port is headphones, never line out |
| A DLNA phone starts a track | opened on a thread of its own: volume and pause work while the server is slow. Leaving the player can wait about 5 s for it |
| Playlist export without a card | refused, with a notice |
| Sleep timer ends | 10 s fade, pause, save, power off. A touch or key cancels it and brings the volume back |
| End of an album or folder | goes on into the next one if `folder_skip` is on and something was heard |
| EQ band moved while a preset is active | the preset is copied into the user's own bands. **The old own bands are lost** |
| Saved | on pause, stop and track change: 200 bytes. The queue only when it changed, with a copy of the place, for a loss of power between the two files |
| Killed or battery pulled while playing | the queue and the track come back, from the start of that track. The place inside it is known only if it was paused |
| Start | the queue and place come back, silent |
| Services need the sound device (power off, suspend, USB, eject) | halt, wait up to 2 s for a scan to end, then let go. Play is refused with `CORE_ERR_BUSY` until they are done |
| The UI does not poll | 64 events are kept. The answer to an open list and the power-off event are never dropped, others go first |

`pl_art`: when a picture cannot be decoded, one `PL_EV_ART` with an error comes. After that it returns NULL without another event until the next scan.

## Differences from CORE-SPEC

| Spec | Here | Why |
|---|---|---|
| EQ and ReplayGain on the decode thread, before the ring | on the audio thread, after it | a slider is heard after about 0.35 s and not after 6 s. Cost: this work runs at real-time priority |
| next track opened 2 s before the end | opened when the current one is fully decoded, 0.7 to 5.9 s before it is heard | one decoder in memory and not two |
| `resume.txt` holds the queue too | a second file, `queue.txt` | 30,000 ids should not go to flash with every song |
| float with plain 32-bit filters | bands below 4% of the sample rate use a different float filter | see below |

## Float or fixed point

Float. The compiler's inner loops for the device, per stereo frame and band:

| Filter | Instructions |
|---|---|
| float biquad (high bands) | 26 |
| float state variable filter (low bands) | 40 |
| fixed point, Q28 with 64-bit sums | 89 |

These are counted, not timed. The chip's cycles per instruction are not known here.

The plain biquad was not good enough for low bands. With all ten bands at +6 dB, a 50 Hz tone came out with an error of -83 dBFS. With the second filter it is -130 dBFS.

## Limits

- **EQ, tone and width stop above 96 kHz.** `dsp_bypassed` says so. The pre-gain that the EQ needs stays on, so the level does not jump between tracks. With a pre-gain or a ReplayGain below 1, DSD goes out as PCM, because DoP and native DSD cannot be made quieter.
- **Speed** works up to 48 kHz.
- **EQ shape is ours.** The gains of the presets come from the stock program. The names follow the stock menu order **(inferred)**. The stock band width was not found, so Q is 1.41, one octave.
- **Tone sliders:** the bands come from p37. One step of ours is half a stock step **(inferred)**.
- **ReplayGain** never makes a track louder when its peak is unknown.
- **DSD to PCM** comes out at 88.2 kHz and 6 dB quieter, see [dsd.md](dsd.md).
- **Radio** cannot seek. `https` does not play.
- **Most played** is not offered: `lib_kind` has no value for it.
- **AAC memory:** one AAC decoder asks for 9.8 MB and writes to 1.3 MB of it, see [testkit.md](testkit.md). One decoder is open at a time.

## Tests

~~~sh
app/core/engine/test/run.sh          # host + mips objects, test_dsp, test_engine, test_hearing (ASan, UBSan)
app/core/engine/test/run.sh tsan     # test_engine and test_hearing under ThreadSanitizer
app/core/engine/test/run.sh player   # the whole player, real parts, WAV sink (needs ffmpeg once)
app/core/engine/test/run.sh bench    # cost of each step; leaves bench_dsp.mips
~~~

| Test | Result on the Mac |
|---|---|
| `test_dsp` | 630 checks, 0 failed |
| `test_engine` | 3201 checks, 0 failed. It compares every heard frame with the source. Its part `model` repeats the faults that `docs/design/tla/Engine.md` found |
| `test_hearing` | 20 checks, 0 failed. The engine on the real output and the mock sound kernel: level from a 44.1 to a 192 kHz track with EQ, pause in a fade, pause and port change with a full queue |
| `test_engine stress` | random commands for 12 s: 16 runs under ASan and 16 under ThreadSanitizer, no failure |
| `test_player` | 114 checks, 0 failed, under ASan |
| `test_services` | 176 checks, 0 failed, under ASan. Line out with and without a plug, a DLNA server that hangs, export without a card. `player.c` with a services part that the test plays: the sound device and the card are asked back 60 times in the middle of scans and key presses |
| core-testkit's `test_engine` (real decoders and output) | 636 checks, 0 failed |

Numbers from `test_dsp`:

- EQ: at most 0.0001 dB from theory, and never above 0 dB in total.
- Resampler: flat within 0.001 dB up to 0.40 of the rate. Errors are at -105 dBFS or lower. Aliases are at -95 dB where the source has room for them. Between 0.46 and 0.54 of the rate the filter is still falling.
- Speed: length within 3%, a 440 Hz tone keeps its pitch.

**Not covered by a kept test:** what `player.c` does with Bluetooth, live sound that works, the sleep fade and a card that is pulled. I ran it once with a fake services part. Each case did what the table above says, and pulling the plug paused after 29 ms under ThreadSanitizer. The models in `docs/design/tla/` cover the state machines.

Bugs the tests found, now fixed: frames lost on pause, a wrong track index for a moment at a track change, a deadlock with many very short tracks, and the EQ noise above.

## CPU and memory

Host timings, on a busy Mac. They say nothing about the player's speed:

| Step | ns per frame (host) |
|---|---|
| EQ, 10 bands | 190 |
| EQ and all tone bands | 460 |
| resample 44.1 to 48 kHz | 50 |
| speed 150% | 90 |

Estimate for the player **(inferred from instruction counts, at 1 GHz and 1 to 3 cycles per instruction)**: EQ with ten bands at 44.1 kHz takes 2 to 5% of the CPU. With all tone bands it is 4 to 11%, and about 2.5 times that at 96 kHz. Decoding comes on top. L3 measures it.

| Memory | Size |
|---|---|
| Ring | 2 MiB |
| File, decoder and pipe buffers | 256 KiB |
| Queue, 30,000 tracks | 240 KiB |
| Stacks | 256 KiB engine, up to 640 KiB player |
| Art cache | 4 MiB at most, more only if more is on the screen at once |
| Code for the device | 104 KB |

## Open device checks

| Id | What it decides here |
|---|---|
| S1 to S5, S7 | before the first sound, see [output.md](output.md) |
| L2 | real-time scheduling allowed? If not, the audio thread runs at nice -15 |
| L3 | run `bench_dsp.mips`: may EQ stay on above 96 kHz, and can DSD be converted live? |
| L4 | underruns while the UI draws. The numbers are in `eng_status.underruns` and `eng_get_counters` |
| L5 | room for the ring and the art cache |
| K2 | the jack switches decide the port. If none reports a plug, the 3.5 mm jack is used |
| D1, D2 | native DSD and DoP. The native frame layout in `eng_pipe.c` is a placeholder until D1 |
| P1 | playing again after suspend |
| T1 | run `test_engine.mips` and `test_dsp.mips` (left by `run.sh`) on the device: first run of the Linux code |
