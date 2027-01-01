# Proposal notes (unbuilt) — HiBy hardware half, derived from s3_lcd4b + esp32_common

Companion to `docs/halo-port/hw-port-reference.md`. Static analysis only; nothing
here has been compiled or run. Intended as concrete pseudo-code/constants for
item 11 (PORT-SPEC) and `ports/hiby_r3pro`.

## board.h (proposal)

```c
#pragma once
#define HALO_W 360
#define HALO_H 480
#define HALO_PX(c) ((uint16_t)(c))   // identity in our RGB565 shadow buffer
#define HALO_COMPACT 1
// no HALO_SQUARE (not square), no HALO_ROUND (rectangular)
#define HALO_CPU_MHZ 1000              // profiler print only (X1000 ~1008 MHz)
#ifndef HALO_TLS
#define HALO_TLS __thread              // or empty if single render thread / TLS unavailable
#endif
```

Derived by `halo_board.h`: `HALO_ROWS 16`, `HALO_BANDS 30`.

## fb constants (from MEASURED-DISPLAY + k01 + p32)

```
FB_W 360, FB_H 480, FB_BPP 32, FB_STRIDE_BYTES 1440 (=360*4)
FB_BUF_BYTES 0xA9000 (=692224; smem_len/2)
FB_SMEM_LEN  0x152000 (=1384448; mmap whole)
ioctl GET_EMPTY_BUF 0x80044660 (u32* idx out; blocks, msleep 2; returns lowest free)
ioctl START_DMA     0x80044661 (arg ignored; pass pointer to int 0)
// NEVER 0x80044620 (SET_SLEEP trap / FBIO_WAITFORVSYNC); avoid 0x30 busy wait
pixel word: 0x00RRGGBB (R bits16-23, G 8-15, B 0-7)
copy mapping: fb[(479-(y+r))*360 + (359-x)] = conv565(shadow[(y+r)*360+x])
```

Block SIGINT/SIGTERM/SIGHUP (optionally SIGALRM with timeout guard) around
GET..copy..START; validate `0<=idx<=1`; never START after failed GET.

## Touch (GT9XX evdev → Halo ring)

```
open by EVIOCGUNIQ=="main_ts" among /dev/input/event* (event6 on stock unit)
parse EV_KEY BTN_TOUCH(330), EV_ABS ABS_MT_POSITION_X/Y(0x35/0x36) OR ABS_X/Y(0/1)
on EV_SYN SYN_REPORT:
  t = clock_gettime(CLOCK_MONOTONIC) usec (same base as hf_finger_t)
  if down && have_xy:
     x_ui = clamp(359 - x_raw, 0, 359)
     y_ui = clamp(479 - y_raw, 0, 479)
     touch_put({x_ui,y_ui,t})        // ring 8 newest-first
  else if !down:
     release()                       // hist_n=0
timeout: down && now-last_report > 100ms -> release("timeout")
ignore ST-only ABS_PRESSURE, KEY_MENU/HOME/BACK; ignore SYN_MT_REPORT
wake: while asleep arm only after no-finger seen; first down wakes,
      halo_woke()=HALO_WAKE_TOUCH, hu_swallow_touch()
```

## Frame loop outline (single CPU, no helper)

See doc §2.5. Key points:
- persistent `shadow[360*480]` RGB565; Halo draws damaged spans into it
  (`hb={shadow + y*360, y, rows, x0,x1,0,360}`), clear x0..x1 then `m_draw()`.
- per-buffer `pending[2]` span lists; startup both full; on damage add to both;
  when buffer `idx` returned by GET, convert+rotate-copy only `pending[idx]`
  spans from shadow to `fb_buf(idx)`, clear `pending[idx]`, then START_DMA.
- no damage → no GET/START; timerfd/poll at ~16.7 ms drives `m_update` and
  command/wake processing (Halo's free-running TE equivalent).
- virtual clock `m_clock` µs; `dt=clamp((show_est-last_show)/1e6,0.001,0.1)`;
  `hf_finger_t = mono_us() - 8000` (or show_est - (lead_avg+8000));
  `halo_subpixel=false` before `m_update(dt)`; update after drawing/presenting
  (next frame's damage).
- `halo_heavy()` no-op; `halo_display_is_on()`/brightness/power requests applied
  between frames; `hp_frame_end()` once per loop iteration.
- `cfg.two_cores` ignored/forced false.

## System / audio mapping constants

```
backlight sysfs: /sys/class/backlight/pwm-backlight.0/brightness
Halo level 0..255 -> raw: level==0 ? 0 : 14 + (level*241+127)/255   // matches stock 0..100->14..255
display off: write 0; never SET_SLEEP; re-damage full on wake, then restore level
battery: /sys/class/power_supply (prefer type Battery dir 'battery'), poll 2s
keys: gpio-keys Power(63,116,wakeup)->halo_pwr_event click/long;
      Previous(60,165)->boot click/long; adc_key PlayPause/Next/VolUp/VolDown
      (no Halo API on rect — decide in item 8/11; volume may act directly)
audio: ALSA card0 es9218 S16_LE stereo (duplicate mono); use 44.1/48k output,
       software-resample 22.05k requests, or require >=32k;
       volume 0..100 -> reg 0x0F/0x10 raw = (100-v)*255/100 (0=loudest);
       re-write both volumes (+filter 0x07 if used) after port switch;
       no mic: begin=0, read=0, db=-90
```

## Mandatory port symbols (ports/README.md:35-38)

`hb`, `hf_finger_t`, `halo_touch_samples`, `halo_damage`, `halo_damage_f`,
`halo_damage_all`, `halo_heavy`, `halo_display_is_on`, `halo_us`, `halo_ms`,
`halo_command`, `halo_trace_put`, `halo_trace_name`, `halo_trace_on`.
Plus public Halo.h entry points (`halo_begin`, `halo_loop`, brightness/display,
boot/pwr events, battery, sleep/wake, i2c stubs, audio fill/mic stubs, imu
stubs) — see item 5 port contract.
