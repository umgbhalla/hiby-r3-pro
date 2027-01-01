# halo-apps-inventory — proposal notes (unbuilt)

Companion to `docs/halo-port/apps-inventory.md`. Static notes only; no code compiled or run,
`~/hub/PopkaStudio` untouched.

## Minimal HiBy music sketch manifest (copied/adapted from PopkaWatch)

Required:
- `lib/Halo` core: `Halo.h`, `halo_draw.cpp`, `halo_ui.cpp`, `halo_nav.cpp`
  (`halo_view_commit` lives there) + HiBy port/shim (items 6/11).
- Generated asset subset (see `r3pro_music_layout.h` and doc section 7.5): `gl_r_title`,
  `gl_r_t28`, `gl_r_t32`, `gl_r_t56`, `gl_r_n24`, `gl_r_ic36`, `gl_ic24` (glyphs U+F028,
  U+F067, U+F068, U+F004). Default `src/halo_assets.h` lacks the `gl_r_*` fonts.
- `sound.h` simplified (music-only `snd_fill`; `snd_begin` calls Linux audio backend once).
- `volume.h` + new `HALO_R3PRO` 360x480 layout branch.
- `music.h` with Linux backend (HWM1 file or POSIX SD/MP3) keeping `MuTrack`, `mu_*` fields and
  `mu_fill`/`mu_seek` semantics.
- `player.h` + `player_rect.h` + new 360x480 layout/font branch; extract `Press`,
  `press_update`, `GL_TEXT`, `GL_DIM`, `gl_text_mid`, `rg_text` into `music_common.h` and init
  `K_PRESS = halo_spring(0.222f/3,0.70f)`, `K_RELEASE = halo_spring(HALO_M3X_SLOW)` in setup.

Dropped for this sketch:
- watch faces/layers (`PopkaWatch.ino`, `face.h`, `layers.h`, `layers_alloc`),
  gallery (`gallery.h`/`gallery_rect.h` except helpers), round-only apps
  (`sysset.h`/`ui.h`/`upager.h`/`launcher.h`/`muapp.h`/`recapp.h`/`clocks.h`/`radioapp.h`/
  `wxapp.h`), motion/AOD/buttons (`power.h`, `steps.h`, `device.h`), Radio (`radio*.h`),
  Settings (`settings.h`/`settings_rect.h`), weather/Wi-Fi/BT, recorder/games/video/pomodoro.

## Minimal update/draw order

```
setup: music_begin(); init K_PRESS/K_RELEASE; player_build(); halo_begin(...); player_enter();
update(dt): halo_finger_update(); vol_tick(dt); player_tick(dt); player_update(dt);
            player_layout(HaloView());
draw(): player_draw();
loop(): halo_loop();
```

Do not define `HALO_ROUND`, `HALO_SQUARE` or `HALO_P4_TALL`. If `HALO_COMPACT` is used for
compact fonts, add the `HALO_R3PRO` layout branches first (player/volume still fall into the
1024x600 `#else` otherwise).

## Audio integration warnings (from docs/design/RE-FINDINGS.md + audio findings)

- Halo's music is mono 22.05 kHz (`music.h`, `music_sd.h`); HiBy FPGA/ALSA low rates <32 kHz
  fall through to the last (DSD256) clock entry. Resample to >=32 kHz (48 kHz recommended) in
  the Linux `HaloAudioFill` wrapper or source backend; keep `mu_pos` in 22.05k source samples.
- `volume.h:vol_codec()` is a codec-register formula (0xBF=0 dB), not ES9218 ALSA attenuation.
  Map Halo 0..10/0..100 to the ES9218/ES9219 ALSA volume control (0=loudest) in the port or
  replace `vol_codec`; re-apply volume after any output-port switch (it reloads DAC init table).
- `halo_audio_volume` is called by `vol_build` before `halo_audio_begin`; port must accept early
  calls safely.
- SD card on HiBy stock Linux: `/mnt/sd_0` (SD0, `/dev/mmcblk0p1`), `/mnt/sd_1` (SD1)
  (`docs/re/p45-file-browser.md:25,144-146,485`).

## Layout proposal

See `r3pro_music_layout.h` (proposed `HALO_R3PRO` constants for 360x480). They are geometric
estimates from the existing 1024x600/square layouts; require preview/device visual check.
