# Proposal: halo-port-contract (unbuilt)

Static proposal from work item 5 (`docs/halo-port/port-contract.md`). **Proposal only — not compiled, not tested,
not wired into PopkaStudio.** `~/hub/PopkaStudio` stays read-only; the real implementation (`ports/hiby_r3pro` or
equivalent) is owned by item 11 / claude.

Files:

- `halo_hiby_port.h` — optional HiBy media-key extension idea (Halo's rect API only exposes BOOT/PWR, while the
  HiBy board reports PlayPause/Next/Prev/Vol+/Vol-/Power). Do not treat this as final API; item 8/11 decides
  whether keys are mapped to `halo_boot_*`/`halo_pwr_event` or exposed through an extension.
- `halo_hiby_optional_stubs.cpp` — honest "no" implementations of the **optional** Halo port surface that a
  rectangular music player does not need: motion/steps/IMU, microphones, raw I2C, serial-binary/trace, fallback
  `halo_fast_veil`, plus optional placeholder for the key extension. Compile this only alongside the real
  mandatory port (`halo_begin`, frame driver, touch, display/backlight, audio, log/commands, time, keys/power as
  kept). Use the `HALO_HIBY_HAVE_*` guards to suppress a stub when a real driver for that group is added.

Suggested board.h values for HiBy R3 Pro (for item 9/11; not provided here because board.h selection lives in
read-only `lib/Halo/src/halo_board.h`):

```c
#define HALO_W 360
#define HALO_H 480
#define HALO_PX(c) ((uint16_t)(c))  // or bswap if internal 565 order needs it; fb output is XRGB8888
#define HALO_COMPACT 1              // small rectangle (360x480 tall, not HALO_SQUARE)
/* do NOT define HALO_ROUND; do NOT define HALO_SQUARE unless the 360x480 layout is explicitly reworked */
/* optional: HALO_FAST_VEIL + halo_fast_veil for a MIPS fast path */
```

Do **not** copy `halo_web.cpp`'s `web_*` symbols, its fake `halo_battery` values, its fake steps count, or its
`HALO_ROUND`-only functions into the port. Keep the mandatory logic from `docs/halo-port/port-contract.md` §§3-8.
