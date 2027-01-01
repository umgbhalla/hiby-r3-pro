# Halo port, assignment 3: make it compile and render

turn PORT-SPEC into code that compiles. Static/host only: no adb, no device, no flashing, one unique --me halo-* per agent, one owner per file.
MEASURED TODAY, overrides older docs: panel refresh 59-61 Hz; DMA 8.7 ms/frame; send-only 59 fps. 60 fps IS reachable; the old "40 fps ceiling" and "8 MB/s uncached" are wrong. musl memcpy to fb = 58 ms full screen, 8-word grouped stores = 8.8 ms. Buffer 1 is at smem_len/2 = 692224, NOT 691200 (that bug was the flicker). Queue is not FIFO: never START while a transfer is unfinished.
WORK ITEMS, all under app/halo/port/: (1) halo-build: build.sh + board.h, zig mipsel-linux-musleabihf static, plus a native host build of the same sources. (2) halo-core: halo_hiby.cpp main loop, hb bands, damage, timers, calling hiby_display.h only. (3) halo-input: evdev touch + keys; handle every press/release, never collapse a tap inside one frame. (4) halo-system: battery, backlight, idle sleep, prefs, clock (axp_battery/* sysfs values are constants, do not use). (5) halo-assets: fonts + icons, OFL/Apache only. (6) halo-music-ui: iPod nano 7 style home, library lists, now playing, settings on fake data. (7) halo-hosttest: render every screen to PNG at 360x480 and check edges, clipping, damage against a full redraw.
I OWN: app/halo/port/hiby_display.{h,c} (fb present), app/test/*, docs/design/*, everything on the device. Interface I will provide: int hiby_display_init(void); void hiby_display_band(int y,int rows,int x0,int x1,const uint16_t *rgb565,int stride); void hiby_display_present(void); void hiby_display_invalidate(void); int hiby_display_sleep(int on). Code against a host stub until it lands.
BOUNDARIES: ~/hub/PopkaStudio is read-only and its .env and studio/secrets are off limits; no LVGL; no Rockbox/GPL code copied; no on-screen test buttons; no pedometer or ebook. DONE = host build and mips build both pass, PNGs looked at. Report per item with the command and its output.

## Added after the rendering research finished
Read first: docs/design/RENDERING-PRINCIPLES.md and docs/design/UI-DESIGN-PRINCIPLES.md. Where they disagree with PORT-SPEC.md, they win:
- PORT-SPEC 3.3 (present and time step) is replaced by the present path in RENDERING-PRINCIPLES.
- PORT-SPEC 3.4: struct input_event is 16 bytes on this device, not 24.
- Apply to the vendored copy as patch files under app/halo/port/patches/: thick-arc edge fix, UTF-8 over-read fix, gamma tables for light text, the damage-tracking gaps.
- Type is Inter (OFL) at 28/23/18 px with equal-width digits; flat rows 64 px high; transport buttons 72-80 px.
