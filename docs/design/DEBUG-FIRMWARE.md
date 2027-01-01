# DEBUG-FIRMWARE — the debug/build/test loop for our ground-up player

Date 2027-01-01. Decided with the owner. Keep the **stock Linux 3.10.14 kernel** (it JTAG-loads the FPGA bitstream and carries every DAC/display/input driver — see [[re-findings]] / RE-FINDINGS.md). **Rebuild all of userspace** as our own player + HAL on top of it.

## The flash-free debug loop (primary)
Discovered on this unit: `/ui_data` does NOT exist, `/` (rootfs) is **ubifs rw** with ~10 MB free, and the boot hook `/etc/init.d/S92_03_start_music_player` runs `( /ui_data/player & )` if that file exists (else stock `hiby_player.sh`) and **backgrounds it**, so rcS always reaches S99 (no updater-loop risk from us). adbd is started by `/etc/init.d/K90adb` (android_usb gadget 18d1:d002 + `/sbin/adbserver.sh`), NOT by the player.

So we install our build with **no flash, no SD**:
```
adb push build/player /ui_data/player.new
adb shell 'mkdir -p /ui_data; mv /ui_data/player.new /ui_data/player; sync; reboot'
```
~15 s later our code is the player. **Reverse instantly:** `adb shell 'rm -rf /ui_data; sync; reboot'` -> stock. No mtd0/mtd3/PMIC ever touched; this is an ordinary rootfs file write.

## The /ui_data/player wrapper (safety)
A `/bin/sh` wrapper, installed as `/ui_data/player`, whose #1 job is to guarantee remote access even if our binary is broken:
1. **Start adbd FIRST** (only if not already up) via `/etc/init.d/K90adb start` — so a crashing build never loses the shell.
2. **Fallback to stock** before running our binary on any of: held key at boot (evdev EVIOCGKEY), SD flag `/mnt/sd_0/hiby_stock`, one-shot `/data/rdbg/force_stock`, or >=3 abnormal exits in 120 s (writes force_stock + reboots). Then `exec /usr/bin/hiby_player.sh`.
3. Otherwise `exec` our binary. (The binary must NOT exit, or the screen blanks — it IS the player now.)

## SD-card .upt lane (checkpoint / release / unbrick)
The add-only `.upt` builder (see ARCHITECTURE.md S7 / the updater design) is for release images and for testing the true flashed path. The stock 2.2 `r3pro.upt` on an SD card + Vol+ remains the unbrick net. Never list a bootloader/splash/userfs block; never name a file `recovery` at ISO root.

## Peripheral map on THIS unit (drive all via stock kernel ifaces)
- **Display** /dev/fb0, the jzfb private ioctls; measured ~40 fps partial / 11 fps full (see MEASURED-DISPLAY.md). Backlight `/sys/class/backlight/pwm-backlight.0` (0..255).
- **Input** evdev: event6 GT9XX-TS (touch), event1 adc_key, event5 gpio-keys, event0 earpods_adc, event2-4 kx126 accel+pedometer.
- **Audio** ALSA card0 `r3pro`: pcm 00-00 i2s (es9218-hifi-0), 00-01 DSD. card1 saspdif. Mixer: volume(0=loudest)/Output Port Switch/Digital Filter etc. FPGA `hbc2500`. DAC detect via reg0x40 (see RE-FINDINGS). **Audio output needs owner + headphones-out before first drive (hearing hazard).**
- **Power** /sys/class/power_supply/{battery,ac,usb,axp_battery}; charge control via axp202.
- **LEDs** /sys/class/leds/{R,G,B,W}. **USB gadget** functions: adb,uac_sa(USB-DAC),mtp,mass_storage,rndis,ecm,hid,acm,ptp,accessory,ffs.

## Build order
1. Wrapper + minimal `rdbg` diagnostic binary (fb status screen + live evdev + sysfs readouts). Validate no-reboot, then the /ui_data reboot loop (prove adb survives).
2. Grow rdbg into the HAL modules (display/input/power/led) + a menu.
3. Audio module (tone gen, rate sweep, filter/volume/port) — gated on owner + headphones out.
4. The real player UI (LVGL 9 partial-mode) on top of the validated HAL.
