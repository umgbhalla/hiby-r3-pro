# halo-port-spec — PROPOSAL, UNBUILT

Synthesis proposals for item 11 of `docs/halo-port/SWARM-BRIEF-2.md`. See the normative spec
`docs/halo-port/PORT-SPEC.md`. Everything here is **proposal, unbuilt, static-analysis only**; nothing
was compiled, run, or placed on device, and `~/hub/PopkaStudio` was not modified.

| file | purpose |
|---|---|
| `board.h` | final proposed `ports/hiby_r3pro/board.h` (HALO_W 360, HALO_H 480, HALO_PX identity, HALO_COMPACT, HALO_R3PRO, HALO_CPU_MHZ 1000) |
| `halo_hiby_keys.h` | media-key extension API (`halo_hiby_key_take`, `halo_hiby_keys_down`) |
| `halo_hiby.cpp` | function-by-function skeleton of the Linux/MIPS port: frame loop, 565→XRGB8888 + 180° rotation + GET/START DMA, per-buffer owed damage, evdev touch/keys, sysfs backlight/battery, ALSA es9218 fill, commands/log, optional stubs |
| `build.sh` | proposed exact zig c++ static mipsel build command (not executed) |
| `vendor-patch.md` | one-line `halo_board.h` branch + shim/vendor install steps |
| `asset-steps.sh` | proposed vendored halo_assets.py + fonts copy and asset generation commands |

Final implementation, device bring-up and tests belong to `claude`.
