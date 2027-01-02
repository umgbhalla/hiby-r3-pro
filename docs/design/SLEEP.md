# Real sleep

Dark, silent and alone for 60 s: the whole player sleeps, as the stock one does.
**Off unless the file `/ui_data/real_sleep` exists. Nothing here has run on the
player yet.** Numbers marked "Mac" were measured on the Mac.

~~~text
screen dark   60 s nothing   let go    save    SLEEP    wake     port, volume
----+--------------+-----------+---------+-------//-------+------------+----->
    0              60 s        under 5 s  last look      Power, cable  plays
                                          key? cable?    clock off     clock on
                                          then not
~~~

## When it sleeps

All of these for 60 s (`rest_tick`, `must_stay` in `svc_power.c`; `on_busy` in
`player.c`):

- screen dark, nothing playing or loading, no scan, no output change, no receiver
- no cable, no USB mode, no USB DAC. If the cable cannot be read, that counts as a cable
- Bluetooth and Wi-Fi switched off, not only unconnected
- no sleep timer running at all: asleep, nothing could switch off in time
- battery known and at 10 % or more: asleep, nobody watches it

After three failures in a row it says "could not sleep" once and stops trying until somebody
uses the player. The kernel's "busy" (EBUSY) has two meanings: a key or a cable came, which is
no failure, or a program could not be frozen, which takes up to 20 s (read). We count it as a
failure when we see no key, cable or music.
`svc_suspend()` is the same thing by order. It has its own gate,
`/data/hibyui/allow_suspend`, and nothing in the UI calls it.

## What must be off, and on again

"Read" means read in the stock kernel's code. No row was tried.

| Part | In sleep | After | From |
|---|---|---|---|
| Sound chip, its power and clock | the kernel cuts them | **nothing turns them on.** We write the output port again, quiet before and after | read |
| Sound stream | must be closed first | the player opens it on play | read |
| LCD | the panel is held in reset, its picture is lost | the kernel starts it again in about 1 s; we send the picture twice | pin table read; the effect inferred |
| Backlight | already off | our UI lights it | ours |
| Touch | no sleep code of its own; goes off and on with the LCD | same | read |
| Card | stays mounted; we `sync` first | a swapped card counts as pulled | read; the swap inferred |
| Wi-Fi, Bluetooth | no sleep while either is on | nothing to do | stock turns them off first: read |
| USB | no sleep with a cable in | the plug wakes it | read |
| Battery chip, charger, clock, light, motion sensor | own sleep code | own | read |
| Headphone plug | a change is not seen | plug read again; **line out is switched off** | inferred |

## What wakes it

| | |
|---|---|
| Wakes (read) | Power, USB cable, card in or out, clock alarm |
| Does not (read) | touch, volume, play, next, the button on the headphones, headphone plug |

Whatever wakes it, the screen comes on after 0.3 s, also if the key left no event. One
exception: a cable while a song is paused leaves it dark, as it does without sleep. So for
0.4 s after a wake we look at the cable at every round, not once a second.

Known limit: a sleep under 0.5 s is not noticed by the UI. It then neither lights the screen
nor sends the picture again. To close it, the services' "resumed" event must reach the UI.

## What can go wrong

| Sign | Likely cause |
|---|---|
| Does not wake | hold Power for 10 s, then see "Back out" |
| Wakes, but the song stands still at one second | the audio clock did not come back |
| Black or torn screen for more than 2 s | the kernel did not restart the panel |
| Wakes by itself again and again | another wake source; `dmesg` tells |
| One press too few | a key in the first moment of falling asleep is taken as an ordinary key. Press again. Known, not solved |
| A cable plugged in at that moment is not noticed | the same gap. Press Power |
| "could not sleep" | the kernel said no three times, or a program could not be frozen; `dmesg` names it |
| It no longer switches itself off | right while sleep works: it comes at 1 min, before "Player Off" (5 min), and a sleeping player cannot switch off. If sleep fails, Player Off still comes |

## Test on the player

Headphones **out** until step 6. Cable in, adb works. Bluetooth, Wi-Fi and the
sleep timer off, music stopped, battery over 30 %.

1. Gate on, and an alarm as a second way to wake it, 5 minutes from now:

   ~~~sh
   adb shell 'touch /ui_data/real_sleep; sync
     echo 0 > /sys/class/rtc/rtc0/wakealarm; echo +300 > /sys/class/rtc/rtc0/wakealarm
     cat /sys/class/rtc/rtc0/wakealarm /sys/class/rtc/rtc0/since_epoch; date'
   ~~~

   Go on only if the first number is about 300 more than the second.
2. Pull the cable. Press Power: dark. Touch nothing.
3. After 100 s press Power once, shortly. The screen must light within about 1 s
   with a whole picture. If it does not, wait for the alarm, then hold Power 10 s.
4. Look for 3 s: picture, touch, all keys. Put the cable in:

   ~~~sh
   adb shell 'date; grep slept /tmp/player.log; dmesg | tail -60; mount | grep sd_0'
   ~~~

   Good: `halo: slept N s`, N about 35. No `slept` line: it did not sleep, and `dmesg`
   says why. Do not compare `date` with `uptime`: in this kernel `/proc/uptime` counts the
   time asleep too (read), so both go on alike.
5. Play a song, headphones still out, and run this twice, 5 s apart:

   ~~~sh
   adb shell 'cat /proc/asound/card0/pcm0p/sub0/status'
   ~~~

   `hw_ptr` must grow by the sample rate each second. Standing still: the clock
   is off. Remove the gate and report it.
6. Ask the owner first. Volume low, headphones in but not on the ears: the song must
   sound as before the sleep and not louder.
7. Repeat 2 to 5 with a wake by: the alarm (set it again), the cable, a card pulled,
   a paused song (then play), line out chosen (must be off afterwards). Then ten
   sleeps in a row, and ten presses at about 60 s, to hit the moment of falling asleep.

## Back out

The file survives a restart, but the player never sleeps with the cable in:

~~~sh
# hold Power 10 s, let go, put the cable in, press Power to start, then
adb shell 'rm -f /ui_data/real_sleep /data/hibyui/allow_suspend; sync'
~~~

Holding Power is the power chip's own switch; not tried from sleep. If that fails
too, only an empty battery helps, so do the first try with the alarm set.

## Measure the battery

The gauge is `/sys/class/power_supply/battery/capacity` (percent) and `voltage_now`
(millionths of a volt). A cable raises the voltage, so read without one, from a log:

~~~sh
# start before pulling the cable. /tmp is memory: nothing is written to flash
adb shell 'setsid sh -c "while :; do echo \$(date +%s) \$(cut -d. -f1 /proc/uptime) \$(cat /sys/class/power_supply/battery/capacity /sys/class/power_supply/battery/voltage_now); sleep 60; done > /tmp/batt.log" </dev/null >/dev/null 2>&1 &'
~~~

1. Charge to between 80 and 90 %, set Player Off to Never, start the log, pull the cable.
2. Dark for 8 hours **with** the gate file. Press Power, leave it lit for 2 minutes, then
   cable in and `adb pull /tmp/batt.log`.
3. The same **without** the gate file, from the same percent.
4. Loss per hour = (percent at the start - percent after) / hours. The log
   writes a line a minute, but not in sleep: a big step from one line to the next, in the
   first column as in the second, is the time asleep.

The gauge counts whole percents, so 8 hours tell apart no less than about 0.1 % an hour.
If it says 100 % and 8.4 V, it could not be read: throw that line away.

## Dark, but not asleep

With music, or without the gate file. Done now:

| | Before | Now | |
|---|---|---|---|
| UI loop, rounds a second | 18.6 | 2.0 | Mac |
| UI loop, processor time a second | 0.33 ms | 0.05 ms | Mac |
| Key press seen by the loop | | about 20 ms, all of it the 20 ms against a bouncing key | Mac, 400 presses |
| Input thread, wakes a second | 20 | 1 | read in our code |
| Services thread | every 10 s | the same | Mac |

For 3 s after a key the loop still looks every 50 ms. Left over and not ours: the panel's
frame signal interrupts about 60 times a second, and the kernel looks at the keys about 100
times a second (both read or inferred). Only real sleep stops those. We do not use the
panel's own sleep call: it is forbidden here (AGENTS.md).

The order of steps is modelled in `tla/RealSleep.tla`; results in `tla/RealSleep.md`.
