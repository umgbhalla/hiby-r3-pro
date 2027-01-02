# What else this hardware can do

Date: 2027-01-02. Research only: no code, nothing run on the player, no sound.
Labels: **measured** (on this unit, from DEVICE-CHECKS.md), **read** (seen in a
source: our reverse-engineering notes, our code, a datasheet), **inferred** (my
guess). "Risk" is about ears and hardware. Effort: S under a day, M a few days,
L a week or more.

## Start here

- The owner's unit is ES9218P (**measured**: `dac_choice` 0).
- The DAC settings below go through `reg_w` on `1-0048`. It is a raw hardware
  write that needs the owner's yes, empty jacks the first time, and a meter.
  Every power-up of the DAC (output change, sleep) reloads the stock table and
  loses them (**read**, k07). Numbers are decimal: `register value`.
- Already there, so not listed: gain, eight DAC filters, EQ, ReplayGain, balanced
  2.5 mm, S/PDIF, USB DAC both ways, AirPlay, DLNA, lyrics, sleep timer,
  headset buttons, charge and full light (**read**, app/core).

Order below is value over risk, best first.

## 1. A status light that tells you something

- **You get:** the light shows hi-res or DSD by colour, or takes the colour of
  the album cover, and stays dark at night.
- **Basis:** LP5562 with red, green, blue and white channels in
  `/sys/class/leds`, plus ten built-in patterns. Stock used teal, orange, white
  by sample rate (**read**, [k15](../../re/k15-led.md)). Today we use two of the
  patterns, for charging and full.
- **Risk:** none for ears or hardware. A lit LED costs a little battery.
- **Effort:** S for rate colours, M for cover colour.
- **Test:** step through `led_pattern` (check P5). For free colours set the
  pattern to 0, then write `brightness`; whether that works is **inferred**.

## 2. An honest battery page

- **You get:** percent, volts and "about N hours left", and a saved discharge
  curve that shows how worn the battery is.
- **Basis:** CW2015 reports `capacity`, `voltage_now`, `time_to_empty_now` under
  `power_supply/battery` (**read**, [k12](../../re/k12-cw2015.md)). Whether the
  time figure is believable is unknown.
- **Risk:** none, read only. Do not write `config_info` (the gauge profile).
- **Effort:** S.
- **Test:** log once a minute over one full discharge and compare with the clock.

## 3. Real standby

- **You get:** days on the shelf instead of an idle player draining, and it comes
  back in a second.
- **Basis:** the kernel has suspend to RAM; Power, USB, card and the clock alarm
  wake it (**read**, k23 and check P2). Our sleep is switched off today.
- **Risk:** no damage. The FPGA may stay off after waking, so no sound until a
  restart (**read** as an open point, check P1). Must come back muted.
- **Effort:** M, mostly device testing.
- **Test:** [SLEEP.md](../SLEEP.md) and P1: sleep 30 times, play silence after
  each and see `hw_ptr` move. Then compare battery drop over a night.

## 4. Volume remembered per output

- **You get:** unplugging line out and plugging in earphones does not carry the
  loud setting over. Gain and EQ can follow too.
- **Basis:** the jacks report themselves in `/sys/class/switch` (**read**, k11);
  we keep one `volume` for all outputs (**read**, settings_keys.h). Software only.
- **Risk:** lowers risk, if a new output always starts at the lower of the saved
  value and the boot cap.
- **Effort:** S.
- **Test:** host test with a fake jack; on the player, `rr 15 16` after each
  plug change, no sound needed.

## 5. Quiet "IEM" gain in the analog stage

- **You get:** less hiss and finer volume steps with sensitive earphones.
- **Basis:** register 3 turns the amp down 0 to -24 dB in 1 dB steps; lower gain
  lowers noise ([datasheet][ds], "Analog Volume Control", **read**). Rockbox
  writes 24 = -24 dB, 0 = 0 dB ([es9218.c][rb], GPL-2.0+, ideas only). The stock
  table writes 64 (0 dB) (**read**, k07). Our "low gain" is a 6 dB offset.
- **Write:** `3 70` for -6 dB, `3 76` for -12 dB.
- **Risk:** medium. A lost write makes it louder by exactly that amount, for
  example after an output change. Write it while muted, before every unmute, cap
  at -12 dB, and read it back.
- **Effort:** S to M.
- **Test:** meter on line in: level drops by the set amount and stays after ten
  stream starts; after a port change it is written again before sound.

## 6. A hardware volume ceiling

- **You get:** even a bug that writes volume 0 (loudest) cannot reach full level.
- **Basis:** "master trim", registers 17 to 20, sets what 0 dB means for all
  volume controls; default is full scale ([datasheet][ds], **read**). That it
  also limits DSD and DoP is not checked.
- **Write:** about -12 dB is 0x20000000: `20 32`, `19 0`, `18 0`, `17 0`.
  Write while muted; do not rely on the order of the bytes being safe.
- **Risk:** low. It only cuts. It is gone after a DAC power-up, so it is a second
  net, never the only one.
- **Effort:** S once `reg_w` is in use.
- **Test:** meter, quiet test file, volume register fixed, trim on and off.

## 7. Use it as a Bluetooth receiver

- **You get:** phone plays, the player is the DAC for your wired earphones, with
  AAC or LDAC.
- **Basis:** stock `audio.conf` enables the Sink role with LDAC and AAC sinks,
  and the stock player has a "bt sink" path (**read**, [k24](../../re/k24-bt.md)).
  CORE-SPEC lists it as not built.
- **Risk:** the phone sets the volume remotely, so keep our own cap. Decoding
  load and dropouts on one core are unknown.
- **Effort:** L. The BlueZ 4.101 socket protocol must be worked out; check the
  licence of anything reused (BlueZ is GPL, so run it, do not copy it).
- **Test:** first only pair and see the connection, then record silence to a file.

## 8. Shake to shuffle

- **You get:** the nano 7 trick: shake for a random song.
- **Basis:** KX126 sensor with an `enable` node and an input device for x, y, z
  (**read**, [k16](../../re/k16-kx126.md)). Stock board data makes all three
  report the same raw axis (**read**; effect **inferred**), so a shake may only
  be seen in one direction.
- **Risk:** none. False skips in a pocket: off by default, hard shake only.
  Polling costs some battery; stop it in sleep.
- **Effort:** S to M.
- **Test:** `getevent -l` while shaking each way, no sound. Then record a walk
  and check it never triggers.

## 9. Step counter

- **You get:** a Fitness page like the nano's.
- **Basis:** the sensor counts steps itself; `stepcnt_enable` and a step input
  device exist and stock reads them (**read**, k16). The chip does not use the
  broken axis table, so counting should work (**inferred**).
- **Limit:** it stops while the player sleeps (**read**: suspend puts the chip
  in standby), so only awake time counts. NANO7-SCREENS.md left it out on purpose.
- **Risk:** none. **Effort:** S plus a page.
- **Test:** walk 100 counted steps three times.

## 10. Charge care (stop at about 80%)

- **You get:** a longer battery life for a player left on a cable.
- **Basis:** AXP202 charger; `constant_charge_current_max` is writable and sets
  the charge current (**read**, k11, k12). Stock writes 10 or 100 for "off",
  which the kernel seems to ignore (**read**, check P3). So "stop" is unproven.
- **Risk:** this changes the power chip. AGENTS.md forbids writing PMIC registers
  and CORE-SPEC says we write no charger registers, so it needs the owner's
  explicit decision. A mistake can leave a battery that will not charge.
- **Effort:** M. **Test:** only after that yes; watch volts and current for hours.

## 11. Short-circuit protection in the amp

- **You get:** a bent plug or broken cable mutes the amp.
- **Basis:** register 11 bit 7, off by default; it mutes both channels and stays
  tripped until switched off and on; register 72 shows it ([datasheet][ds],
  **read**). The stock table does not write it (**read**, k07).
- **Risk:** false trips mean sudden silence. The trip level is untested here.
- **Effort:** S. **Test:** set it and play for a week with the hardest
  earphones. Do not short the jack on purpose.

## 12. 1 Vrms mode to save power

- **You get:** more playing time with easy earphones, and half the maximum level.
- **Basis:** register 32: 2 is 1 Vrms, 3 is 2 Vrms; stock always uses 3. Typical
  chip power 52 mW against 79 mW per DAC ([datasheet][ds], **read**). The gain
  for the whole player is unknown and probably small (**inferred**).
- **Write:** `32 2`.
- **Risk:** medium. Going back to 2 Vrms is +6 dB, and a DAC power-up does that
  silently. Switch only while muted. A pop is possible.
- **Effort:** S. **Test:** meter for level; two equal battery rundowns.

## 13. Wake to music

- **You get:** an alarm through a speaker dock or earbuds at the bedside.
- **Basis:** `/sys/class/rtc/rtc0/wakealarm` wakes from sleep (**read**, k23).
  Waking from fully off is unknown. Needs idea 3.
- **Risk:** high for ears: it makes sound by itself. The player has no speaker.
  Play only to the output that was chosen, from very quiet, with a slow rise,
  and stop if the jack changed.
- **Effort:** M. **Test:** alarm two minutes ahead with empty jacks, twenty times.

## 14. Turn the screen when held upside down

- **You get:** buttons and cable on whichever end suits the pocket.
- **Basis:** `orientation_status` is 0 or 1 from one axis (**read**, k16). Touch
  must be turned with the picture.
- **Risk:** none. Value is small. **Effort:** M (every page and touch).
- **Test:** check K4 in four positions.

## Looked at, not worth it or not possible

| Idea | Why not |
|---|---|
| Headphone impedance sensing | No such function found in the ES9218P datasheet; the LG driver gets the headphone type from outside the DAC (**read**) |
| THD compensation | Stock already has it on: table sets register 13 to 0 and fills the coefficients (**read**, k07 and datasheet). Tuning them needs an audio analyser |
| Low-power bypass / LowFi | Passes an outside analog source through; whether this board has one is unknown ([LG driver][lg]) |
| Own DAC filter (FIR RAM) | Possible (registers 40 to 44), but nobody can hear or measure it here; eight filters exist |
| DPLL bandwidth, automute | Small or no gain, risk of dropouts or pops |
| Motion wake, double tap | The sensor's interrupt pin is not used and it cannot wake the player (**read**, k16) |
| Custom kernel for any of this | Loses the FPGA driver and so the sound |

Native DSD and DoP are already planned: checks D1 to D3.

## Suggested order

1, 2 and 4 need no new hardware writes. Then 3. Ideas 5, 6, 11 and 12 share one
small `reg_w` helper and one meter session, after checks S4 and S6.

## Sources

[ds]: https://esstech.com/wp-content/uploads/2022/10/ES9218P-Datasheet-v2.0.pdf
[rb]: https://github.com/Rockbox/rockbox/blob/master/firmware/drivers/audio/es9218.c
[lg]: https://github.com/LineageOS/android_kernel_lge_msm8996/blob/lineage-20/sound/soc/codecs/es9218p.c

- [ES9218P datasheet v2.0][ds] (vendor document; facts only).
- [Rockbox es9218.c][rb] and
  [es9218.h](https://github.com/Rockbox/rockbox/blob/master/firmware/export/es9218.h):
  GPL-2.0 or later. Ideas only, no code.
- [LG es9218p.c][lg]: in a GPL-2.0 kernel tree. Ideas only.
- [tierce-cf](https://github.com/kjostuff/tierce-cf): MIT (see
  rockbox-ingenic.md), custom firmware for the first R3.
- [hiby-mods](https://github.com/hiby-modding/hiby-mods) and
  [hiby_os_crack](https://github.com/hiby-modding/hiby_os_crack): mods of the
  stock player, mostly for the newer R3 Pro II; licences not checked.
- Ingenic 3.10.14 SDK copy: see [audio.md](../../research/audio.md) section 9.
