# Desktop emulator / simulator

A host-side (macOS/SDL2) model of the R3 Pro front panel: a 360x480 XRGB8888
framebuffer window, 5 side buttons + volume, and single-touch via the mouse.
Lets us develop the player UI and measure frame pacing on the Mac before
running anything on the device. Device-accurate quirks are modelled from
docs/research (volume 0 = loudest, TE-latched double buffer, etc.).
Not the device; a development stand-in.
