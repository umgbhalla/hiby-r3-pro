# apps-inventory — PopkaWatch apps, dependencies, hardware needs, and a minimal HiBy music sketch

Scope: static, read-only inspection of `~/hub/PopkaStudio/firmware/PopkaWatch` at
`PopkaStudio` revision `5b28ecd`. No device, emulator, build on device, or firmware was touched.
All line references are in `~/hub/PopkaStudio/firmware/PopkaWatch/` unless another path is
given. This file is work item 8 of `docs/halo-port/SWARM-BRIEF-2.md`.

Confidence labels: **observed** = direct code/line evidence; **inferred** = reasoned from observed
code plus measured/static HiBy facts in `docs/design/RE-FINDINGS.md`,
`docs/design/MEASURED-DISPLAY.md`, and `docs/re/`.

---

## 1. PopkaWatch.ino — include order and runtime order

### 1.1 Include order (observed)

`PopkaWatch.ino:20-68`, in exact order:

| Order | Include | Condition | Notes |
|---|---|---|---|
| 1 | `<Halo.h>` | always | Core drawing/UI/nav + board passport (`PopkaWatch.ino:21`). |
| 2 | `"config.h"` | always | Generated `FN_WIFI=1`, `FN_BT=0`, `TZ`, `CLOCK_24H`, `FN_SCLOCK`, `FN_WXAPP`, `FN_CLOCKS`, `FN_WXW` (`config.h:4-14`). |
| 3 | `<HaloClock.h>` + optional `"wifi_net.h"` | `#if FN_WIFI` | `PopkaWatch.ino:23-27`. |
| 3b | `"wifiscan.h"` | `#else` | `PopkaWatch.ino:28-33`. |
| 4 | `"src/halo_assets.h"` | always | Generated `HaloFont`/`HaloImage` externs; default file has NO `gl_r_*` rect fonts (`src/halo_assets.h:1-103`). |
| 5 | `"weather.h"` | always | Pulls generated `wxdata.h` (`weather.h:97`). |
| 6 | `"face.h"` | always | The big include hub; see below. |
| 7 | `"wxfetch.h"` | always, internally Wi-Fi-gated | `PopkaWatch.ino:42`; `wxfetch.h:7`. |
| 8 | `"confirm.h"` | always | Must be before `ui.h`/`sysset.h` consumers (`ui.h:155` comment). |
| 9 | `"power.h"` | always | `PopkaWatch.ino:44`; requires `layers.h` FN_* defaults or fallbacks (`power.h:55-75`). |
| 10 | `"sysset.h"` | always, compiled only under `HALO_ROUND` | On rectangle `sysset.h` body is empty (`sysset.h:12`). |
| 11 | `"launcher.h"` | always, body only under `HALO_ROUND` | `launcher.h:12`. |
| 12 | `"qsapp.h"` | `HAS_SHADE && HALO_ROUND` | `PopkaWatch.ino:47-49`. |
| 13 | `"wxapp.h"` | `HAS_WXAPP` | `PopkaWatch.ino:50-52`; round + `WX_APP` (`settings.h:56-64`). |
| 14 | `"radioapp.h"` | `HAS_RAPP` | `PopkaWatch.ino:53-55`; round + `HAS_RADIO` (`settings.h:86-94`). |
| 15 | `"muapp.h"` | `HAS_MUSIC && HALO_ROUND` | `PopkaWatch.ino:56-58`; round-only paged music UI. |
| 16 | `"recapp.h"` | `HAS_RECORDER && HALO_ROUND` | `PopkaWatch.ino:59-61`. |
| 17 | `"clocks.h"` | `HAS_CLOCKS` | `PopkaWatch.ino:62-64`; round-only (`settings.h:66-76`). |
| 18 | `"steps.h"`, `"bt.h"`, `"live.h"`, `"hello.h"` | always/gated internally | `PopkaWatch.ino:65-68`. |

**`face.h` itself is the hidden include-order hub** (`face.h:437-455`): it includes
`gallery.h` → (`gallery_rect.h` when `!HALO_ROUND`), `wxscreen.h`, `settings.h`,
`device.h`, `stepscreen.h`, `widgets.h`, optional `wxwidgets.h`, `sclock.h`, `stars.h`,
`scene.h`, `pixelart.h`, and at its end `shade_round.h`/`shade_rect.h` under `HAS_SHADE`
(`face.h:1439-1441`). `face.h:267` includes generated `layers.h` after the `FaceLayer`/`FaceRun`
definitions (`face.h:156-232`), because `layers.h` constructs `FaceLayer` arrays and calls
`face_runs<N>()`.

**`settings.h` is the app include hub** (`settings.h:789-815`):
- `sound.h` if any speaker app (`settings.h:790-792`);
- `volume.h` if music/recorder/shade/radio (`settings.h:793-795`);
- `music.h` then `player.h` if `HAS_MUSIC` (`settings.h:799-802`);
- `player.h` includes `player_rect.h` on non-round boards (`player.h:577-586`);
- `radio.h` if `HAS_RADIO` (`settings.h:809-811`); `radio.h` includes `radiodata.h`
  (`radio.h:95`), `radio_net.h` only when real network (`radio.h:186-215`), and
  `radio_rect.h` for rectangles or its round screen code for round (`radio.h:520`, `radio.h:1315-1316`);
- `recorder.h`, `pomodoro.h`, `games.h`, `video.h` similarly gated (`settings.h:803-815`).

On a non-round build `settings_rect.h` is included from inside `settings.h` at
`settings.h:263-265`, after the shared `HAS_DISPLAY`/`dp_*` declarations and before the
music/battery/radio include block. `settings.h` also forward-declares `sysset_*` (`settings.h:48-51`),
`dev_*` (`settings.h:108-110`), `rd_other_sound` (`settings.h:797`), `pw_boot_fn` (`settings.h:113`).

### 1.2 Runtime order (observed)

`PopkaWatch.ino:117-181` (`setup`):
1. `#if !defined(HALO_ROUND) && !defined(__EMSCRIPTEN__) layers_alloc()` (`:118-120`).
2. `face_build()` (`:121`) → `settings_build()` (`face.h:644`, defined `settings.h:858-885`) →
   `dev_build()`, `display_build()`, `music_begin(); player_build();` (`settings.h:863-866`),
   `radio_build()`, `battery_build()`, etc.
3. `gallery_begin()` (`:122`), `halo_nav_bottom_back(false)` on round (`:123-125`), `halo_nav_face(FACE)` (`:129`).
4. `HaloConfig cfg; cfg.name="PopkaWatch"; settings_load()` (`:130-132`; `settings_load` is `settings.h:825-856`).
5. `cfg.brightness = pw_awake_level` (`:133`; default 180, `settings.h:112`/`power.h:153`).
6. `halo_begin(update, draw, cfg)` (`:138`).
7. `power_build()` (`:139`; `power.h:633`), `sysset_begin()` (`:140-142`), `wxapp_begin()`, `clocks_begin()`,
   `steps_build()`, `live_build()`, `hello_build()` (`:139-151`).
8. `setenv("TZ", TZ,1), tzset()` (`:152`); `halo_command("time", ...)` (`:155-163`);
   Wi-Fi `wx_begin`, `halo_clock_begin` (`:164-175`); `bt_begin()` (`:176`), `wifiscan_build()` (`:177-179`).

`PopkaWatch.ino:70-104` (`update`) order is load-bearing:
`halo_finger_update()` first (`:71`), `live_tick`, `power_tick`, `steps_tick`, `settings_tick(dt)`
(`:75`; this calls `vol_tick` at `settings.h:921-923` and `player_tick` at `:924-926`),
`wx_poll`, `face_tick`, `power_view`, `gallery_tick`, `ui_tick`, round-only weather/clocks/shade,
then `halo_nav_update(dt)` (`:99`).

`PopkaWatch.ino:106-115` (`draw`): shade overlay or `halo_nav_draw()` on rectangles, plus
`power_draw()` on round.

`PopkaWatch.ino:183-194` (`loop`): `halo_loop()` then `steps_write()`, `bt_tick()`,
`settings_poll()` (`settings.h:889-911`), `shade_poll()`, round-only `power_shutdown_poll()`.

**Evidence note (observed):** Halo core calls `update(dt)` once per frame, then for every damaged
16-row band calls `draw()` (`halo_web.cpp:163-181`); screen `layout(v)` calls happen inside
`halo_nav_update` after the screen update and before any band draw (`halo_nav.cpp:688-930`,
layout calls at `:918-926`). `halo_finger_update()` is the first thing in `update` and
`halo_subpixel` is reset once per frame before `update` (`halo_web.cpp:475`).

---

## 2. PopkaWatch configuration selecting apps (observed)

- `config.h:5-14` currently has `FN_WIFI 1`, `FN_BT 0`, `TZ "IST-5:30"`, `CLOCK_24H 1`,
  `FN_SCLOCK 0x1FF0000`, `FN_WXAPP 1`, `FN_CLOCKS 1`, `FN_WXW 0x00`.
- `layers.h:26-35` enables `FN_DISPLAY 1`, `FN_BATTERY 1`, `FN_MUSIC 1`, `FN_RECORDER 1`,
  `FN_SETTINGS 1`, `FN_VIDEO 0`, `FN_RADIO 1`; `layers.h:13-25` sets Always On/buttons/wake flags;
  `layers.h:39-55` sets About/Charge/games/steps/stars/scene/parrot flags.
- `settings.h:16-103` converts those to `HAS_DISPLAY`, `HAS_BATTERY`, `HAS_MUSIC`,
  `HAS_RECORDER`, `HAS_POMODORO`, `HAS_SETTINGS`, `HAS_WXAPP`, `HAS_CLOCKS`, `HAS_RADIO`,
  `HAS_RAPP`, `HAS_VIDEO`.
- Default `src/halo_assets.h` was generated for the round default project: only `font0..font20`,
  the gallery/round sets (`gl_title`, `gl_t24`, `gl_t20`, `gl_ic24`, `gl_row_*`, `gl_up_*`,
  `gl_mu_*`, `gl_ra_*`, `gl_ln_*`, `gl_qs_*`, `gl_rpg_*`, `gl_rc32`, `gl_n80`, etc.) — **no
  `gl_r_title`, `gl_r_t28`, `gl_r_t32`, `gl_r_t56`, `gl_r_n24`, `gl_r_ic36`, `gl_r_n72`**
  (`src/halo_assets.h:1-103`). Those come from `studio.py`'s `RECT_FONTS`/`RECT_APP_FONTS`
  (`studio.py:482-505`; compact scaled at `studio.py:526-544`). A rectangular HiBy build must
  regenerate the asset config for the fonts it uses.

---

## 3. Music player app

### 3.1 Files and call graph (observed)

- **`music.h`** (`219` lines): track container/decoder and Linux-replaceable audio data source.
  - Header format: `"HWM1"`, track count, rate, block size, samples/block, per-track offset/bytes/
    samples/title[57]/artist[57] (`music.h:6-10`, `:24-32`).
  - `music_begin()` (`music.h:68-103`): finds ESP flash partition `"ffat"` (round) or `"spiffs"` then
    `"ffat"` (rectangle) via `esp_partition_find_first`, reads header with `esp_partition_read`,
    copies tracks. Emscripten stub at `music.h:52-63`.
  - Optional SD backend `music_sd.h` when `HALO_SD_CS` is defined (`music.h:19-23`, `:65-67`):
    `music_begin` still allocates `mu_tracks` in PSRAM, reads flash tracks first, then in a
    destructor calls `ms_begin()` (`music.h:69-76`). `ms_scan()` scans `/music` or `/` for
    `.mp3`/`.wav`, probes ID3/duration (`music_sd.h:154-221`), sets `mu_n`/`mu_rate=22050`
    (`music_sd.h:223-274`). `ms_dec_loop` decodes MP3 (Helix `mp3dec.h`) or WAV and resamples to
    22050 mono (`music_sd.h:280-378`); `ms_fill` is the ring consumer (`music_sd.h:380-395`);
    `ms_begin` creates a FreeRTOS task on core 0 with PSRAM stack (`music_sd.h:407-419`).
  - IMA ADPCM decode: `mu_decode` (`music.h:114-131`), block/mono 22.05k format `music.h:7-9`.
  - `mu_fill(int16_t *out, int n)` (`music.h:167-211`): audio-task producer/consumer over volatile
    `mu_cmd`, `mu_play`, `mu_pos`, `mu_ended`, `mu_cur`, `mu_seek` (non-round). `mu_open` maps
    track (round, `esp_partition_mmap`, `music.h:133-141`) or reads 16-block pieces (rectangle,
    `music.h:142-164`).
  - `music_start_audio()` (`music.h:213-218`): sets `snd_music = mu_fill`, calls `snd_begin(mu_rate)`.
- **`sound.h`** (`50` lines): shared speaker mux. `snd_fill` (`sound.h:15-24`) chooses alert →
  video → voice → radio → music. `snd_begin(rate)` (`sound.h:28-44`) starts one FreeRTOS task
  (`xTaskCreatePinnedToCore`) that calls `halo_audio_begin(snd_fill, r)`. `mmss()` (`sound.h:47-50`)
  formats `m:ss`.
- **`player.h`** (`588` lines): music state, animations, masks, drawing primitives.
  - Round/square/rect font macros (`player.h:38-54`). Default rectangle uses
    `PL_TITLE_W=466`, `PL_F_TITLE=gl_r_t56`, `PL_F_ARTIST=gl_r_t32` (`player.h:48-53`);
    `HALO_SQUARE` uses `PL_TITLE_W=360`, `gl_r_title`/`gl_r_t28` (`:42-47`);
    `HALO_ROUND` uses `PL_TITLE_W=311`, `gl_title`/`gl_t24` (`:38-41`).
  - State: `pl_cur/pl_prev/pl_playing/pl_active/pl_liked`, `pl_repeat/pl_bg`,
    `static Preferences pl_prefs` (`player.h:59-67`); `pl_len/pl_tw/pl_aw/pl_elapsed`
    (`:68`); `Press` group/center/small states (`:69-72`); ease/spring constants (`:73-74`).
  - Kinetic wave/pill shape + ring (`player.h:78-328`), mask generation for play/pause &
    skip icons (`player.h:330-434`, uses `heap_caps_malloc/calloc(..., MALLOC_CAP_SPIRAM)` at
    `:420`, `:473`).
  - `pl_set_playing` (`:437-448`); calls `rd_other_sound()` only if `HAS_RADIO` (line 440);
    `music_start_audio()`, sets `mu_cmd`; `pl_change_track` (`:450-457`).
  - `player_build()` (`:461-490`): springs/eases, `pl_prefs.begin("music",false)` (`:468`),
    builds `pl_m_pp`/`pl_m_skip` masks, measures titles/artists, `pl_mid_i = halo_text_mid(gl_ic24,
    "")` (`:485`), `vol_build()` (`:486`), `pr_build()` (`:488`).
  - `player_tick(dt)` (`:492-527`): advances end-of-track/repeat (`:493-497`), group/center/small
    button springs via `press_update` (`:504-506`), wave rotation, play/pause morph, marquee
    (`:510-526`). Does **not** call `vol_tick` (done by `settings_tick`, `settings.h:921-923`).
  - `pl_damage` (`:549-554`) tracks old/new rect with `halo_damage_f`; `pl_text` clips via
    `hb` (`:565-570`); `pl_fade_col` (`:572-575`).
  - Non-round includes `player_rect.h` (`:585`), exposing `player_enter/update/layout/draw`.
- **`player_rect.h`** (`397` lines): rectangular screen.
  - Layout constants: `HALO_SQUARE` variant (`:8-37`, 480x480), `HALO_P4_TALL` variant
    (`:38-59`, 600x1024), default variant (`:60-82`) is **1024x600** (`PR_COVER_X 48`,
    `PR_TEXT_X 510`, `PR_LINE_W 466`, `PR_PREV_X 616`, `PR_BIG_X 748`, `PR_NEXT_X 880`,
    `PR_LIKE_X 966`). No 360x480/compact branch exists.
  - `pr_build` (`:119-147`): builds the cover note mask in PSRAM; caches text mids.
  - `player_enter` (`:149-152`): resets `pl_armed/pl_small_armed/pr_line/pr_seek`, calls `vol_enter()`.
  - `player_update` (`:154-185`): hit testing for big/prev/next/small buttons and seek line
    (`:158-168`), tap handling (`:171-176`), seek release writes `mu_seek` (`:178-183`).
  - `player_layout` (`:209-301`): computes cover palette (`:213-222`), damage cover (`:222`),
    note item, time line/fill/knob (`:228-236`), time text (`:238-239`), prev/next items and
    skip masks (`:241-251`), wave/ring geometry (`:254-273`), big icon (`:279-282`), volume/heart
    buttons (`:284-294`), title/artist damage (`:296-300`); sets `halo_subpixel=true` when
    marquee/transition/playing (`:300`).
  - `pr_cover_draw` (`:304-337`): per-row palette gradient cover + soft corners, uses
    `pl_blend`, `halo_row`, `halo_hits` directly.
  - `pr_texts` (`:340-380`): slide/fade title & artist, marquee, clipped via `pl_text` and
    fade columns; "No music" text uses `gl_r_t56` (`:345`, `:347`).
  - `player_draw` (`:382-397`): cover, note, texts, line/fill/knob, times, buttons, ring/wave,
    big icon, small buttons, `vol_draw()`.
- **`volume.h`** (`231` lines): shared volume overlay/arc.
  - `vol_codec(vol)` (`:36-42`): maps Halo 0..10 to a codec register scale (comment says codec
    0.5 dB/step, 0xBF = 0 dB; **this is a codec-specific formula, not ES9218 ALSA attenuation**).
  - `vol_set` (`:43-49`): `halo_audio_volume(vol_codec(vol_level))`.
  - `vol_build` (`:50-59`): creates springs/eases, caches speaker mid, calls
    `halo_audio_volume(...)`.
  - `vol_tick(dt)` (`:75-82`): overlay springs + level animation. Must be called once every
    frame (`settings.h:921-923`).
  - Round (`:84-127`), square (`:128-174`), default rectangle (`:175-225`): rectangle uses
    `VOL_BTN_DX 240`, `VOL_BTN_W 200`, `VOL_BAR_Y CY+150`, `VOL_BAR_W 480` → off-screen on
    360x480. `vol_update` (`:187-200`), `vol_layout` (`:202-225`), `vol_draw` (`:227-231`).
- **Integration through `settings.h`** (observed): `settings.h:799-802` includes `music.h` then
  `player.h`; `settings_build` calls `music_begin(); player_build();` (`settings.h:863-866`);
  `settings_poll` does not handle player; `settings_tick` calls `vol_tick`, `player_tick`
  (`settings.h:921-926`); `settings_enter` checks `FL_MUSIC` → `player_enter()` (`:992-994`);
  `settings_update` → `player_update(dt)` (`:1034-1036`); `settings_layout` → `player_layout(v)`
  (`:1076-1078`); `settings_draw` → `player_draw()` (`:1126-1128`).
  `face.h` dispatches `FL_MUSIC` as a section layer (`face.h:526-530`, layout call `:871-873`,
  draw call `:1060-1061`). Default `layers.h` has screen 3 containing one `FL_MUSIC` layer
  (`layers.h:95-100`, entry `layers.h:343`).

### 3.2 External/hardware needs (observed from code)

| Need | Where | HiBy port implication |
|---|---|---|
| Track source | `music.h:16`, `:82-101` uses `esp_partition_*` + `MALLOC_CAP_SPIRAM`; `music_sd.h:24-27` uses `SPI.h`, `SD.h`, FreeRTOS, `mp3dec.h` | No ESP flash partition/PSRAM split. Replace `music.h` partition code with Linux file/SD backend; HiBy SD is `/mnt/sd_0` (docs/re/p45-file-browser.md:25,144-146,485). Keep `MuTrack`/`mu_*`/`mu_seek` API so `player.h` is unchanged. |
| Decoder / rate | IMA ADPCM mono 22.05 kHz (`music.h:6-10`, `:105-131`) or Helix MP3/WAV → mono 22.05k (`music_sd.h:280-378`) | HiBy kernel/FPGA clock table has no rate below 32 kHz (falls through to DSD256 entry; `RE-FINDINGS.md:49`, verify-a #68). Must resample 22.05k → ≥32k (48k recommended) in the Linux audio port or source backend. |
| Audio fill | `sound.h:28-44` starts RTOS task → `halo_audio_begin(snd_fill, rate)`; `music.h:213-218` sets `snd_music` | Impl: POSIX thread + ALSA card0 es9218; keep `HaloAudioFill` mono int16 callback semantics (duplicate/route to stereo at the port), `mu_fill` may be called from audio thread. |
| Volume | `volume.h:36-49` calls `halo_audio_volume(0..100)` with codec formula | On HiBy ES9218/ES9219: ALSA volume control, attenuation 0=loudest; port should translate 0..100 (or replace `vol_codec`) to the ALSA attenuation range; note port-switch resets DAC volume (`RE-FINDINGS.md:29-37`, verify-a #66). |
| Display / touch | `player.h`/`player_rect.h` use Halo `HaloItem`, `halo_row`, `halo_span`, `halo_blend`, `halo_damage_f`, `halo_view_commit`, `halo_hits`, `halo_finger*`; icon masks use `heap_caps_*` (`player.h:420,473`, `player_rect.h:122`) | HiBy port supplies 360x480 fb damage path (RGB565→XRGB8888+180°, GET_EMPTY_BUF/START_DMA, no SET_SLEEP), evdev touch event6 GT9XX; shim `heap_caps_*`→`malloc/calloc`; no PSRAM distinction. |
| Persistence | `Preferences pl_prefs` key `"music"`: `repeat`, `bg` (`player.h:64,468-469`) | File-backed Preferences shim; no NVS on HiBy. |
| Timing | `halo_ms`, `dt` from Halo frame loop; `millis` in shim | Linux monotonic clock; frame dt from fb/DMA loop (~40fps partial ceiling, `MEASURED-DISPLAY.md`). |
| Fonts | `gl_r_title`, `gl_r_t28`, `gl_r_t32`, `gl_r_t56`, `gl_r_n24`, `gl_r_ic36` (`player.h:42-53`, `player_rect.h:120,238,291,345`), `gl_ic24` (`player.h:485`, `volume.h:121-124`) | Default `src/halo_assets.h` has none of the `gl_r_*` except `gl_ic24`; generate a compact/rect asset set (studio.py `RECT_FONTS`/`RECT_APP_FONTS`, `studio.py:482-505`; compact 0.7× `:526-544`). Icons needed: volume/speaker `U+F028`, heart `U+F004` (from `PR_ICON_*` `player_rect.h:99-100`), plus/minus `U+F067/U+F068` (`volume.h:15-17`). |
| Helpers from gallery | `Press`/`press_update` (`gallery.h:69-91`), `GL_TEXT/GL_DIM` (`gallery.h:20-21`), `gl_text_mid` (`gallery.h:140-144`), `rg_text` (`gallery_rect.h:281-286`) | `player.h`/`player_rect.h`/`volume.h` are not standalone; either include gallery (drags face/layers) or extract these ~30 lines into a tiny `music_common.h` and initialize `K_PRESS`/`K_RELEASE` as `gallery.h:224-225`. |

### 3.3 Music-player animations/drawing cost notes (inferred/static)

- The player is damage-driven: `pl_damage` (`player.h:549-554`) damages old+new boxes for the big
  button and text; items (`HaloItem` rrect/circle/mask) commit their own damage via
  `halo_view_commit`/`halo_item_commit`.
- Every playing frame redraws only the wave/ring box (~100x100 px at 1024; smaller on HiBy) plus
  rotating ring/icon; title/artist damage is a single box (`player_rect.h:298-300`); cover damage
  only when palette/position changes (`:222`).
- At HiBy 40 Hz ceiling and ~8 MB/s fb copy (`MEASURED-DISPLAY.md:9-21`), small damage rects are
  negligible; full-screen transitions/cover redraws would be slower. The player's animation is
  not full-screen, good fit for Halo bands. **Confidence inferred.**

---

## 4. Radio app

### 4.1 Files and structure (observed)

- **`radio.h`** (`1317` lines): model/catalog/state/sound and (round) main screen parts.
  - Constants `RD_NAME 48`, `RD_URL 200`, `RD_TITLE 128`, `RD_RES 23`, `RD_FAV_MAX 16`,
    `RD_FOLDER_MAX 16`, `RD_BANDS 23` (`radio.h:32-39`).
  - Round/rect font externs (`radio.h:68-72`); `RdSt`, `RdDef`, `RdFolder`, `RD_FIC` (`:76-95`);
    generated `radiodata.h` (`:95`) defines `RD_FAVDEF`, `RD_FAV_HASH`, `RD_FOLDER`
    (`radiodata.h:1-29`).
  - `RD_NET` = 1 only when board has Wi-Fi (`radio.h:186-190`); otherwise Emscripten/no-Wi-Fi demo
    stubs (`:192-211`).
  - Favourites/dial: `rd_fav_load` uses `Preferences("radio", read)` key `favs`/`hash`
    (`radio.h:255-271`); `rd_fav_toggle` (`:273-279`); `rd_tune` (`:338-358`) calls `rn_play`
    and stops music via `pl_set_playing(false)` (`:349-351`); `rd_toggle` (`:359-371`);
    `rd_other_sound` (`:372-374`) stops radio when music starts.
  - `radio_build` (`:420-443`): allocates `RdUi`/favourites/dial in PSRAM, springs, round fonts,
    `vol_build`, `rd_fav_load`, `rd_list_favs`, `rn_begin`, rectangle `rt_build`.
  - `radio_poll` (`:445-455`): writes `Preferences("radio")` 1.5 s after favourite change.
  - `radio_tick` (`:457-518`): per-frame update of levels (30 Hz smoothing), slide spring, song
    line marquee/time (localtime), etc.
  - Round UI `#ifdef HALO_ROUND` (`:520-1313`): `radio_enter/update/layout/draw` and layer parts
    `FL_RTIME..FL_RPLAY`, equalizer rays, browse/stations lists (`rd_rows_*`); otherwise
    `#include "radio_rect.h"` (`:1315-1316`).
- **`radio_rect.h`** (`928` lines): rectangular single screen (“two knobs, tuning window”).
  - Layout branches: `HALO_SQUARE` (`:31-84`), `HALO_P4_TALL` (`:85-128`), default **1024x600**
    (`:129-173`: keys across x 12..1012, tuning window 36..988, knobs x 150/874).
    No 360x480/compact branch.
  - `RtUi`/`RtTick` state in PSRAM (`:201-255`); `rt_build` (`:360-388`) allocates PSRAM, fonts,
    builds keys, `rt_open(rd_folder)`; `radio_enter` (`:390-394`), `radio_update` (`:411-537`),
    `radio_layout` (`:602-...`), `radio_draw` (`:906-918`, band-culled via `rt_here`).
  - Touches knobs/window/rows/buttons via `halo_finger_claim`, custom pixel drawing `rt_ticks_draw`,
    `rt_song_draw`, `rt_knob`.
- **`radio_net.h`** (`610` lines): real network stream/catalog on Wi-Fi boards.
  - Includes `<NetworkClientSecure.h>`, `<lwip/netdb.h>`, `<freertos/idf_additions.h>`,
    `<HaloHttp.h>`, `"mp3dec.h"` (`radio_net.h:20-33`); constants `RN_RATE 22050`,
    `RN_RING 128KB`, `RN_START 32KB`, `RN_PCM 16384`, `RN_INB 4096`, `RN_TLS_MIN 100KB`,
    `RN_IDLE_OFF_MS 30000`, `RN_HOST all.api.radio-browser.info` (`:35-42`).
  - Shared ring/state vars + `portMUX_TYPE rn_mux` (`:44-76`); `rn_play/pause/fetch/title_copy`
    frame-task API (`:84-107`); Wi-Fi join/hold/release using `WiFi`, `hclk_ssid/hclk_pass/hclk_hold/
    hclk_busy/hclk_wait_joined`, `halo_stay_awake` (`:109-128`).
  - HTTP/1.0 stream with ICY metadata, redirects (`:130-317`); Radio Browser JSON search via
    `halo_http_get_json` + ArduinoJson (`:320-342`); click reporting (`:343-351`).
  - `rn_net_loop` (`:353-421`) network task; `rn_out` resample mono 22050 (`:423-452`);
    Goertzel band visualizer (`:454-501`); `rn_fill` (`:503-522`); `rn_dec_loop` (`:524-573`)
    Helix MP3 decode; `rn_begin` (`:593-610`) allocates PSRAM rings, sets `snd_radio = rn_fill`,
    starts two FreeRTOS tasks (`radio_net`, `radio_dec`) with PSRAM stacks and priority 3/4.
- **`radioapp.h`** (`408` lines): round-only four-page UI on `upager.h` (`#if HAS_RAPP`,
  `radioapp.h:14`): Station (`:200-252`), Stations/folders (`:255-341`), Volume via `up_volume`
  (`:343-346`), Settings (`:348-356`), callbacks and screen hooks `rapp_enter/update/layout/draw`
  (`:399-407`). `Preferences("radio")` keys `retry`, `tinfo` (`:149-162`).
- **`radiodata.h`** (`28` lines): generated favourite stations/folders (`RD_FAVDEF` 6 entries,
  `RD_FOLDER` 10 entries).

### 4.2 Radio external/hardware needs (observed/inferred)

- **Wi-Fi/network**: `WiFi.h`, `NetworkClientSecure`, lwIP, mbedTLS, DNS, HTTP(S) client,
  `HaloHttp.h`/ArduinoJson (`radio_net.h:26-42`, `:320-342`). HiBy has AP6256 Wi-Fi and stock
  rootfs has wpa_supplicant/udhcpc/bluez (docs/re/k25, k24, p41); but Halo's code is ESP32
  Arduino-specific. A Linux port needs POSIX sockets/HTTP/TLS, not Arduino `WiFi`.
- **Audio codec**: Helix MP3 decoder (`mp3dec.h`) in `rn_dec_loop` (`radio_net.h:524-573`) and
  `music_sd.h:27,299-378`; not in `~/PopkaStudio` (comes from Arduino-ESP32). Must vendor a
  Linux-compatible MP3 decoder (Helix/minimp3/other) or reuse stock decoder; mono→22050k then
  resample to 48k at HiBy ALSA port (same low-rate hazard as Music).
- **Scheduling/memory**: two FreeRTOS tasks with PSRAM stacks (`radio_net.h:601-609`), 128KB+16KB+4KB
  PSRAM rings, PSRAM `RdUi`/lists (`radio.h:421-428`, `radio_rect.h:360-362`), `portMUX_TYPE`,
  `vTaskDelay`, `xTaskNotifyGive`, `esp_timer_get_time`, `heap_caps_*`. On HiBy 64MB RAM no
  PSRAM split; port to pthread + malloc (or drop Radio from minimal).
- **Audio output**: `snd_radio = rn_fill` via `sound.h`/`halo_audio_begin` (`radio_net.h:605-606`,
  `sound.h:21-22`); Goertzel runs in audio callback (`rn_fill` `:503-522`); shared speaker with
  Music (`sound.h:21-23`); `rd_other_sound` stops radio when music starts (`radio.h:349-351,372-374`).
- **Persistence**: `Preferences("radio")` `favs`/`hash` (`radio.h:255-271`, `:445-455`) and
  `retry`/`tinfo` (`radioapp.h:149-162`).
- **UI assets/fonts**: round `gl_rpg_*`, `gl_ra_*`, `gl_row_sub` etc; rectangle
  `gl_rr_n48/t24/t18/t15/t12/ic48` + `gl_r_n24` (`radio.h:68-72`, `radio_rect.h:11-12`,
  `studio.py:618-627`). None of `gl_rr_*`/`gl_rpg_*` are in default `halo_assets.h` (they are
  generated when a Radio layer exists).
- **Hardware status on HiBy**: all needed physical blocks exist (Wi-Fi AP6256 on mmc1/GPIOs
  `docs/re/k25-wifi.md`; ALSA/ES9218 audio; display/touch). The work is a Linux network/decoder
  backend and new 360x480 layout; **Radio is out of the minimal music-player subset** (largest
  dependency surface; not needed for local playback).

---

## 5. Settings app(s)

There are two different “Settings” surfaces in PopkaWatch:

### 5.1 Round Settings app — `sysset.h` + `ui.h` + `upager.h` (+ `launcher.h`)

- **`sysset.h`** (`337` lines) is entirely `#ifdef HALO_ROUND` (`sysset.h:12`) and compiled only
  when `FN_SETTINGS` on round (`settings.h:46-54`). It is the data-driven Settings page tree:
  Display (brightness/AOD/timeout/burn-in/wake), Time (24h/timezone/Wi-Fi sync), Wi-Fi, Sound
  (volume), Battery (level/power/voltage/charge limit/history), Watch faces, Buttons, Weather
  units, System (firmware/memory/restart/power off) (`sysset.h:1-10`, `:97-280`).
  - `sy_prefs` `Preferences("sys")` (`:17-21`, `:283-326`); `sy_set_*` mutates `power.h` globals
    (`pw_aod_on`, `pw_idle_s`, `pw_aod_level`, `pw_wake_tap`, `pw_wake_raise`, `pw_aod_shift`,
    `pw_boot`, `pw_pwr`), face state (`fc_h24`, `fc_face`, `fs_on`), weather units (`wx_fahr`),
    charge limit (`bc_selected`), volume (`vol_level`), brightness (`dp_value`).
  - Needs `power.h` globals/functions (`pw_boot_fn`, `power_confirm_open`, etc.), `settings.h`
    globals (`dp_*`, `charge_limit_*`), `face.h` (`face_scr`, `face_n`, `fc_*`, `fs_*`),
    `weather.h` (`wx_fahr`, `wx_city`), `Preferences`, `halo_battery`, `esp_restart`,
    `xTaskNotifyGive`, `heap_caps_get_free_size`, `halo_nav_open/depth`, `halo_damage_all`.
  - `sysset_enter/update/layout/draw` (`:329-336`) delegate to `ui_*`.
- **`ui.h`** (`478` lines) is entirely `#ifdef HALO_ROUND` (`ui.h:11`): row/page data model
  (`UiPage`/`UiRow`, `:29-56`), factory helpers `ur_*` (`:57-109`), `ui_begin` (`:140-154`),
  `ui_set_page` (`:159-168`), `ui_layout` (`:258-388`), `ui_draw` (`:392-403`),
  `ui_update` (`:420-462`), `ui_open` (`:468-477`). Uses `HaloList` (`halo_list.*`),
  `halo_nav_open/back`, `halo_damage_all`, `halo_text_arc`, `UI_ROWS 14`, `UI_LEVELS 3`,
  `ui_glow_make` (`heap_caps_malloc` ~10KB internal, `:210-229`), and PSRAM `ui_run` (`:132-151`).
  - Fonts: `gl_title`, `gl_t24`, `gl_t20`, `gl_ic24`, `gl_row_lab`, `gl_row_sub`, `gl_up_clock`
    (`ui.h:117`, `:264-337`).
- **`upager.h`** (`743` lines) is `#ifdef HALO_ROUND` (`upager.h:10`): paged app framework used by
  round `radioapp.h`, `muapp.h`, `recapp.h`, `wxapp.h`, `clocks.h`, launcher, shade. `UpPage`
  items `UP_IT 192`, `UpPage`/`UpApp` (`:40-70`), `up_begin` PSRAM (`:117-135`), `up_open`
  (`:136-147`), `up_update` (`:410-469`), `up_layout` (`:471-580`), `up_draw` (`:582-598`),
  `up_swap/up_with` for nested pagers (`:604-646`), pickers (`:706-743`). Needs `ui.h`,
  `HaloList`, nav, `halo_text_arc`, `gl_up_*` fonts, PSRAM.
- **`launcher.h`** (`185` lines) `#ifdef HALO_ROUND` (`:12`): Apps grid/tiles, launcher settings,
  `Preferences("launcher")` (`:33-44`), `FaceScreen` card list, `upager.h` and `ui.h`; round-only.

### 5.2 Rectangular “Settings” screen — `settings.h` + `settings_rect.h`

- There is **no general rectangular Settings app** comparable to `sysset.h`. The rectangular
  surface is just Display brightness + About row:
  - `settings.h` computes `HAS_DISPLAY` from `FN_DISPLAY`, `HAS_BATTERY` from `FN_BATTERY`
    (`settings.h:16-25`); when `!HALO_ROUND && HAS_DISPLAY` it includes `settings_rect.h`
    (`settings.h:263-265`).
  - `settings_rect.h:1-4` comments: “This board has one real setting, the backlight: the whole bar
    is a slider. The second row opens About when the project has it.” `display_build/update/
    layout/draw` (`settings_rect.h:51-56`, `:62-146` square; `:203-268` other rectangles).
  - The shared Display state/`display_tick` (`settings.h:150-160`, `:267-273`) writes
    `pw_awake_level`; `power.h` sends it through `halo_brightness(level)` (`power.h:586-591`).
    `settings_load` loads `DP` from `Preferences("popkawatch")` key `"bright"` (`settings.h:838-842`).
  - Rectangle layout branches: square (`settings_rect.h:15-146`), compact (`:149-163`),
    `HALO_P4_TALL` (`:164-177`), default **1024x600** (`:178-191`). The compact branch uses
    `HALO_W <= 360` arithmetic (`DR_ROW_W=(HALO_W-34)/2`, `DR_X=190`, `DR_BAR_W=HALO_W-DR_X-12`),
    so with `HALO_COMPACT` a 360x480 HiBy fits vertically; it still needs `gl_r_title`, `gl_r_t32`,
    `gl_r_ic36`, `gl_r_n72`, `gl_c_t14` and `RG_PAD/RG_TITLE_Y`/`RK` from `face.h:240-242`/
    `gallery_rect.h`.
- Battery screen: `battery_build/tick/layout/draw` in `settings.h:309-401`, `:580-786`; reads
  `halo_battery()` (`settings.h:362-364`), stores history in `Preferences("battery")` keys
  `hist`/`plug` (`settings.h:344-400`); round and square variants; rectangle uses the shared
  bezel/arc or square `bq_*` layout depending on macro. `device.h` About/Power uses
  `halo_battery`, `halo_mic_*`, `halo_imu_*`, heap stats (`device.h:1-31`, `:323-327`, `:387-405`).
- Because `settings.h` is the include hub for music/radio/recorder/etc. and references `pw_awake_level`,
  `pw_boot_fn`, `dp_link`, `FaceLayer`/`FaceRun`/`FaceScreen` (`settings.h:106-116`, `:818-822`,
  `:985-1162`), it is **not** a clean standalone dependency for a minimal music sketch. Recommended:
  omit `settings.h`/`settings_rect.h` from the minimal music sketch, set default backlight directly in
  the HiBy port (`halo_brightness`/sysfs), and add a later small settings screen only if needed.

### 5.3 Settings hardware needs on HiBy (observed/inferred)

- Brightness: `halo_brightness(level)` → HiBy backlight sysfs (port); no setting persistence needed
  in minimal player.
- Battery/charge: `halo_battery()` → HiBy fuel gauge/CW2015/AXP202 sysfs (k11/k12); charge-limit
  is round-only (`HALO_ROUND` branch in `settings.h:276-305`), not available on rectangle.
- Round `sysset.h` additionally needs power/AOD/sleep/buttons (`halo_power_off`,
  `halo_touch_on`, `halo_sleep`, etc.) and Wi-Fi sync notify; not applicable to minimal/HiBy
  rectangular player.
- About (`device.h`) microphone spectrum, IMU, CPU/heap stats, restart; out of minimal.

---

## 6. Other PopkaWatch apps (brief; not in minimal subset)

Observed from include hubs:
- **Recorder** (`recorder.h` / `recorder_rect.h`): `halo_mic_begin/read/db/db2/end`, same speaker bus
  as music (`settings.h:803-805`, `sound.h:6-11`), folders/files on internal flash or SD; needs
  microphone hardware + file storage + audio I/O. HiBy has no internal mic? (not needed).
- **Weather** (`weather.h`, `wxfetch.h`, `wxscreen*.h`, `wxapp.h`): generated `wxdata.h`, network
  fetch Open-Meteo (`wxfetch.h:1-7,27-51`); round app uses `ui.h`/`upager.h`.
- **Clocks** (`clocks.h`), **Pomodoro** (`pomodoro.h`/`pomodoro_rect.h`), **Games**
  (`games.h`/`game_*`), **Video** (`video.h`/`video_hw.h`/`video_net.h`, P4-only), **Steps**
  (`steps.h`, `halo_steps` motion sensor), **About/Power** (`device.h`), **Launcher/Shade**
  (`launcher.h`, `shade_*`): all include additional UI/font/asset/port surfaces; excluded from
  minimal.

---

## 7. Minimal rectangular music-player sketch subset for HiBy

### 7.1 Drop list (observed / inferred)

Drop everything that is watch-face, round-only, motion, Wi-Fi/Radio, or settings-frame driven:

- `PopkaWatch.ino` default top-level flow and `layers.h`/`face.h`/`gallery.h`/`gallery_rect.h`
  screen machinery (watch faces, gallery cards, face switching, screens stack).
- Round-only code: `HALO_ROUND` code paths, `sysset.h`, `ui.h`, `upager.h`, `launcher.h`,
  `qsapp.h`, `shade_round.h`, `muapp.h`, `recapp.h`, `clocks.h`, `radioapp.h`, `wxapp.h`,
  `stepscreen.h`, `sclock.h`, `scene.h`, `stars.h`, `pixelart.h`, `widgets*.h`, `wx*.h`,
  `pomodoro*.h`, `games.h`/`game_*`, `recorder*.h`, `video*.h`, `device*.h`, `power.h` AOD/lock,
  `steps.h`, `bt.h`, `hello.h`, `live.h`, `wifi*.h`, `wxfetch.h`, `weather.h`, `confirm.h`,
  `radio*.h`, `music_sd.h` (unless/until a Linux SD backend is chosen).
- Do **not** define `HALO_ROUND`, `HALO_SQUARE`, `HALO_P4_TALL` for HiBy; define a HiBy board
  macro (e.g. `HALO_BOARD_HIBY_R3PRO` / `HALO_R3PRO`). If using the compact font scale, define
  `HALO_COMPACT` only after adding the 360x480 layout branch (current player/volume/radio rect
  layouts have no compact branch — see 7.4).
- Drop motion/AOD entirely: no `halo_motion_*`, `halo_imu_*`, `halo_steps*`; no `power.h`
  always-on/lock/sleep machinery for the minimal player.

### 7.2 Keep list and dependency closure (observed)

Copy/adapt into the minimal sketch (or include via `-I` from a read-only copy of PopkaWatch):

| Keep | Why / what it needs |
|---|---|
| Halo core + port | `Halo.h`, `halo_draw.cpp`, `halo_ui.cpp`, `halo_nav.cpp` (`halo_view_commit`), optional `halo_list.cpp` not used by player; HiBy frame/display/touch/audio/backlight port; shim from work item 6 (`Arduino.h`, `Preferences.h`, `heap_caps` etc). |
| `src/halo_assets.*` (generated subset) | Only the 7 font externs listed in 7.5; no images required by player/volume. |
| `sound.h` (simplified) | `snd_fill` can be reduced to `snd_music ? snd_music(buf,n) : 0`; `snd_begin(rate)` calls the Linux audio backend once. No FreeRTOS. |
| `volume.h` (adapted) | Volume overlay/arc; add `HALO_R3PRO`/360x480 branch (see 7.4). Needs `gl_ic24`, `Press`, `press_update`, `gl_text_mid`, `halo_finger_claim`, `halo_audio_volume`. |
| `music.h` (Linux backend) | Keep `MuTrack`, `mu_n/mu_rate/mu_tracks`, `mu_cmd/mu_play/mu_pos/mu_ended/mu_cur/mu_seek`, `mu_fill`, `music_start_audio`. Replace `esp_partition_*` with a file/SD source; or replace with Linux port of `music_sd` behind the same API. |
| `player.h` (adapted) | Full animation/damage logic; add HiBy font macros (`PL_F_TITLE/PL_F_ARTIST`, `PL_TITLE_W`) and guard/remove `HAS_RADIO` call. Needs `Preferences`, `gl_ic24`, `gl_r_*`, `heap_caps_*`/`malloc`, `Press`/`press_update`. |
| `player_rect.h` (adapted) | Add 360x480 layout branch (see 7.4); uses `rg_text`, `gl_text_mid`, `GL_DIM`, `press_update`, `vol_*`, `halo_subpixel`, `heap_caps_*`. |
| Tiny `music_common.h` | Extract `Press`/`press_update` (`gallery.h:69-91`), `GL_TEXT`/`GL_DIM` (`gallery.h:20-21`), `gl_text_mid` (`gallery.h:140-144`), `rg_text` (`gallery_rect.h:281-286`); initialize `K_PRESS = halo_spring(0.222f/3,0.70f)`, `K_RELEASE = halo_spring(HALO_M3X_SLOW)` as `gallery.h:224-225`. |

**Not needed in minimal sketch:** `settings.h`, `settings_rect.h`, `face.h`, `layers.h`,
`gallery.h` (except the ~30 lines above), `power.h`, `sysset.h`, `ui.h`, `upager.h`, `radio*.h`,
`device*.h`, `weather*.h`, `sound.h`'s other fill pointers, `music_sd.h` (unless chosen as
backend), all round-only headers.

### 7.3 Minimal sketch flow (proposed, unbuilt)

Include order must preserve definitions: Halo → config → generated assets → common helpers →
sound → volume → music → player. (`player.h` uses `Press`/`gl_text_mid`/`GL_DIM`/`rg_text`
from common helpers, `vol_*` from `volume.h`, and `music_*`/`mu_*` from `music.h`;
`player_rect.h` is pulled by `player.h:585`.)

```cpp
// PROPOSAL ONLY — not compiled, no device work.
#include <Halo.h>
#include "config_min.h"          // minimal defines: FN_RADIO 0, FN_WIFI 0, etc.
#include "src/halo_assets.h"     // generated: gl_r_* + gl_ic24 subset (see 7.5)
#include "music_common.h"        // Press/press_update, GL_DIM/GL_TEXT, gl_text_mid, rg_text
#include "sound.h"               // simplified: snd_fill -> snd_music only
#include "volume.h"              // + HALO_R3PRO branch (7.4)
#include "music.h"               // Linux backend under same mu_* API
#include "player.h"              // includes player_rect.h; + HALO_R3PRO branch (7.4)

static void update(float dt) {
  halo_finger_update();          // must be first (PopkaWatch.ino:71)
  vol_tick(dt);                  // settings.h:921-923
  player_tick(dt);               // settings.h:924-926
  player_update(dt);             // player_rect.h:154 — finger + vol_update
  player_layout(HaloView());     // player_rect.h:209 — layout once per frame before band draw
}

static void draw() { player_draw(); }  // player_rect.h:382 — called per damaged band

void setup() {
  music_begin();                 // Linux file/SD source; must precede player measurement (settings.h:864)
  K_PRESS = halo_spring(0.222f / 3, 0.70f);  // gallery.h:224-225
  K_RELEASE = halo_spring(HALO_M3X_SLOW);
  player_build();                // player.h:461 — masks, Preferences("music"), vol_build, pr_build
  HaloConfig cfg;
  cfg.name = "hiby-music";
  cfg.brightness = 180;
  cfg.two_cores = false;         // HiBy X1000 is single-core (port may decide)
  cfg.touch = true;
  halo_begin(update, draw, cfg);
  player_enter();                // player_rect.h:149
}

void loop() { halo_loop(); }
```

Notes (observed):
- `player_build` does **not** call `music_begin`; `settings.h:863-866` does it separately. Keep
  this order.
- `vol_tick` is separate from `player_tick`; forgetting it stops the volume overlay/level
  animations. `player_enter` is needed for initial `vol_enter`/armed reset.
- `player_layout` must run after `update` (and before band `draw`) so `halo_subpixel`
  (`player_rect.h:300`) and all items exist before damaged bands draw. Halo's nav does this in
  `halo_nav_update` (`halo_nav.cpp:688-930`, layout calls at `:918-926`); the direct sketch does
  it in `update`. (If the port keeps `halo_nav_begin({nullptr, update, layout, draw})`, use nav
  instead, but nav adds no requirement here.)
- `halo_subpixel` is reset by Halo core once per frame (`halo_web.cpp:475`); set in `player_layout`.

### 7.4 Required 360x480 layout adaptation (proposed; inferred from observed constants)

Current rectangular layouts assume 1024x600:
- `player.h:48-53` sets `PL_TITLE_W 466`, `gl_r_t56`/`gl_r_t32`;
  `player_rect.h:60-82` default constants cover x 48..468, text x 510..976, big x 748,
  next x 880, like x 966.
- `volume.h:175-225`: `VOL_BTN_DX 240`, `VOL_BTN_W 200`, `VOL_BAR_W 480` (off-screen for 360).
- `radio_rect.h:129-173`: default 1024x600 constants (out of minimal but same issue).
- `settings_rect.h:149-163` already parameterizes compact layout from `HALO_W/H`.

Proposal for HiBy (define `HALO_R3PRO`, 360x480; values in `app/halo/proposal/halo-apps-inventory/r3pro_music_layout.h`):
- New branch in `player.h` (before default `#else`):
  `PL_TITLE_W 180`, `PL_F_TITLE gl_r_title`, `PL_F_ARTIST gl_r_t28` (compact/360 sizes;
  avoids 39px `gl_r_t56` overflow on 180px).
- New `HALO_R3PRO` branch in `player_rect.h`:
  - cover `PR_COVER_X 16`, `PR_COVER_Y 56`, `PR_COVER_S 132`, `PR_COVER_R 18`, `PR_NOTE_D 56`;
  - text `PR_TEXT_X 164`, `PR_TEXT_MID 0`, `PR_TITLE_Y 82`, `PR_ARTIST_Y 110`;
  - time line `PR_LINE_X 20`, `PR_LINE_W 320`, `PR_LINE_Y 214`, `PR_TIME_Y 238`;
  - buttons `PR_BTN_Y 322`, `PR_PREV_X 58`, `PR_BIG_X 180`, `PR_NEXT_X 302`,
    `PR_BIG_HIT 58`, `PR_BIG_K 0.64`, `PR_SIDE_W 66`, `PR_SIDE_H 84`, `PR_ROW_HIT 54`;
  - small row `PR_SMALL_Y 426`, `PR_VOL_X 72`, `PR_LIKE_X 288`, `PR_SMALL_R 24`,
    `PR_SMALL_HIT 38`.
  Check: side buttons 25..91 and 269..335, big box ~127..233, no overlap; ring at scale 0.64
  fits vertically ~322 ± ~53; all inside 360x480.
- New `HALO_R3PRO` branch in `volume.h` rectangle section:
  `VOL_BTN_DX 96`, `VOL_BTN_W 128`, `VOL_BAR_Y (CY + 120)`, `VOL_BAR_W 280` (buttons x 20..148
  and 212..340; bar x 40..320); existing `vol_update` hit tests use these macros and stay valid.
- Fonts/sizes: if `HALO_COMPACT` is used, `studio.py:526-544` scales rectangle fonts by 0.7
  (`compact_fonts`): `gl_r_title` 25, `gl_r_t28` 20, `gl_r_t32` 22, `gl_r_t56` 39, `gl_r_n24` 17,
  `gl_r_ic36` 25, `gl_r_ic28` 20, plus `gl_c_t14`. Our proposed title font (`gl_r_title` at 25px)
  and artist (`gl_r_t28` at 20px) fit the 180px text column better than `gl_r_t56` (39px).

**Do not define `HALO_SQUARE`** to get square layouts: `player_rect.h`'s square branch is
480x480 (`PR_LINE_W 448`, `PR_NEXT_X 422`), which overflows a 360-wide screen.

### 7.5 Minimal font set (observed requirements)

From `player.h:42-53`, `player_rect.h:120,238-239,291,345,347`, `player.h:485`, `volume.h:15-17,56,121-124`,
`studio.py:482-505`/`:526-544`:

| Font | Used by | Glyph subset needed |
|---|---|---|
| `gl_r_title` | title (`PL_F_TITLE` in proposed HiBy branch), "No music" (if branch uses it) | Latin + punct + `é` |
| `gl_r_t28` | artist (`PL_F_ARTIST` proposed HiBy branch) / titles | Latin + punct + `é` |
| `gl_r_t32` | fallback/other rows (if kept) | Latin + punct + `é` |
| `gl_r_t56` | existing default rectangle branch (`player_rect.h:345`) | Latin + punct + `é` |
| `gl_r_n24` | mm:ss time labels (`player_rect.h:238-239`) | digits `:` |
| `gl_r_ic36` | volume/heart icons (`player_rect.h:291`), `PL_ICON` masks? | FA glyphs `U+F028`, `U+F004` |
| `gl_ic24` | player mid cache (`player.h:485`), volume +/−/speaker (`volume.h:121-124`) | FA `U+F028`, `U+F067`, `U+F068` (+ maybe `U+002B`) |

`gl_r_*` are not present in default `src/halo_assets.h`; they are generated by
`studio.py` only when rect/compact + music layer assets are configured (`studio.py:482-505`,
`:526-544`, `write_sketch` `:1784-1787`). `gl_ic24` is always in `GALLERY_FONTS`
(`studio.py:411-415`, `halo.conf` includes `0xf028`, `0xf067`, `0xf068`).

### 7.6 Storage/audio backend options (for HiBy)

1. **Minimal HWM1 file backend (smallest code change):** keep `music.h`'s IMA ADPCM/HWM1
   decoder; replace `esp_partition_find_first/read/mmap` with `open/read/pread/mmap` on a file
   (e.g. `/data/music.hwm1` or an SD path). Keep `mu_fill` and `mu_seek` exactly. This avoids
   vendoring MP3 decode and lets `player.h` stay untouched. Tracks must be packed to HWM1
   (`tools/halo_music.py` is referenced in `music.h:1-4`; not inspected here). Resample 22.05k →
   48k in the Linux `HaloAudioFill` wrapper.
2. **SD MP3/WAV backend (real music):** port `music_sd.h` behavior to Linux: scan `/mnt/sd_0/music`
   (or `/mnt/sd_0`) for `.mp3`/`.wav` (`music_sd.h:223-274`), replace `SPI/SD/File` with POSIX
   `opendir/readdir/open/pread`, replace Helix `mp3dec.h` with a Linux decoder (or vendor Helix
   decoder source), run decoder on a pthread, keep `mu_cmd/mu_play/mu_pos/mu_ended/mu_cur/mu_seek`
   semantics. `music_sd.h` already resamples to 22050 mono (`ms_out`, `:280-297`); the audio port
   still resamples to ≥32k/48k for ES9218.
   - HiBy SD paths from stock: `/mnt/sd_0` = SD0, `/mnt/sd_1` = SD1 (docs/re/p45-file-browser.md:25,
     144-146, 485); `/dev/mmcblk0p1` → `/mnt/sd_0`.
3. **Audio port contract:** `halo_audio_begin(HaloAudioFill fill, int rate)` / `halo_audio_volume(int v)`
   (`Halo.h:118-129`; Popka `sound.h:28-44`, `volume.h:36-49`). On HiBy implement with ALSA card0
   `es9218` (pcm device 0 S24_LE per audio findings). Never feed 22.05k directly to the FPGA/ALSA
   path without resampling: rates <32k fall through to the last clock-table entry (DSD256)
   (`RE-FINDINGS.md:49`; verify-a #68). Treat `HaloAudioFill` as mono 16-bit and map to stereo at
   the port. `vol_codec()`'s register formula (`volume.h:38-41`) is for an ES8311-style codec,
   not ES9218 attenuation; translate `vol_level`/`0..100` to the ES9218 ALSA control (0=loudest)
   in the port or replace `vol_codec`, and re-apply volume after any output-port switch
   (`RE-FINDINGS.md:32-37`, verify-a #66). `Hardware Mute`/`isDSD` are no-ops on this stock
   kernel (`RE-FINDINGS.md:29-37`).

---

## 8. Evidence summary & confidence

| Claim | Evidence | Confidence |
|---|---|---|
| Include order and app gating in PopkaWatch | `PopkaWatch.ino:20-68`, `config.h:4-14`, `layers.h:7-55`, `settings.h:16-103,789-815`, `face.h:437-455` | **observed** |
| Music screen is a standalone section through `settings.h`, `player_rect.h` | `settings.h:799-802,863-866,921-926,985-1162`; `player.h:577-586`; `player_rect.h:149-397` | **observed** |
| Music on HiBy needs a new latency/rate path | `music.h:7-9,167-218`; `sound.h:28-44`; `RE-FINDINGS.md:49`; audio verify-a #68 | **inferred** (HiBy facts observed in RE docs) |
| Player/volume rect layouts assume 1024x600, no 360x480 branch | `player_rect.h:60-82`, `volume.h:175-225`, `radio_rect.h:129-173` | **observed** |
| Music uses gallery helpers and `K_PRESS/K_RELEASE` not defined in player.h | `player.h:69,504-506`; `gallery.h:69-91,224-225`; `gallery_rect.h:281-286` | **observed** |
| Required `gl_r_*` fonts absent from default `src/halo_assets.h` | `src/halo_assets.h:1-103` (only `gl_ic24` among music needs); `studio.py:482-505` | **observed** |
| Radio needs network + MP3 decoder + two tasks/rings | `radio_net.h:1-42,26-30,320-342,353-610`; `radio.h:186-215,420-518` | **observed** |
| Round Settings is entirely `HALO_ROUND`; rectangular Settings is only Display/Battery | `sysset.h:12`, `ui.h:11`, `upager.h:10`, `launcher.h:12`, `settings.h:44-54,263-265`, `settings_rect.h:1-4,149-191` | **observed** |
| Motion/AOD only via `power.h` and optional FN flags; easiest drop | `power.h:55-75,633-643`; `layers.h:22-25` (`FN_WAKE_RAISE 0`, `FN_STEPS 0`) | **observed**; motion/IMU in `device.h:387-405` |
| Minimal sketch order/flow proposed | `settings.h:858-885,921-926`; `player.h:461-490`; `player_rect.h:149-209,382-397`; `halo_web.cpp:163-181,475` | **inferred** (unbuilt) |

---

## 9. Open questions / handoffs

1. **Board passport / font scale:** should HiBy be `shape:"rect"`, `w:360,h:480`, `drawn:"rect"`
   and `compact:true` (gets `HALO_COMPACT` + 0.7× `compact_fonts`, `studio.py:526-544`), or a
   new `HALO_R3PRO` define only? All existing `compact` layouts assume small rectangles; adding
   `HALO_COMPACT` without a 360x480 branch in `player_rect.h`/`volume.h` still uses the 1024x600
   `#else` branch. Coordinate with work item 9 (build pipeline).
2. **Minimal track backend choice (7.6):** HWM1 file keeps `music.h` decoder and is lowest risk;
   real SD/MP3 supports user music but needs a Linux MP3 decoder + POSIX file layer. Which does
   the owner want for first light on HiBy? (Also test HWM1 asset packing tool availability.)
3. **Sample-rate/resample location:** fix 22.05k → 48k in the Linux `HaloAudioFill` wrapper (port
   item 11) versus changing `music_sd`/`music` to produce 48k. Must ensure `mu_pos` stays in
   22.05k source samples so elapsed/time-line math in `player_tick`/`player_rect` remains correct.
4. **Volume mapping:** replace `vol_codec` (`volume.h:36-42`) or intercept in `halo_audio_volume`;
   confirm ES9218/ES9219 ALSA control range and re-apply volume after port switch. `halo_audio_volume`
   is called in `vol_build` before `halo_audio_begin` — port must tolerate early calls.
5. **Physical keys:** minimal sketch drops `power.h`, so BOOT/PWR hardware keys are unused; if
   previous/next on hardware buttons is desired, map key events in the HiBy port to
   `pl_change_track`/`pl_set_playing` (currently only touch targets in `player_rect.h:158-176`).
6. **Backlight/battery:** minimal sketch skips `settings.h`'s Display/Battery screens; the port
   should still initialize backlight (default 180 via `cfg.brightness`/`halo_brightness`) and
   optionally expose `halo_battery()` later. Do not pull `settings.h` just for brightness because
   it drags the whole app/face graph.
7. **Thread safety of `mu_*` volatile fields:** `music.h` uses `volatile` flags between frame and
   audio threads (no atomics); on ESP this is single-core-visible per core0 audio task with
   volatile assumed; on Linux/POSIX, keep one audio thread and review barriers/atomics for
   `mu_cmd`, `mu_pos`, `mu_ended`, `mu_cur`, `mu_seek` (existing `music_sd.h` uses `__atomic_*`
   for ring pointers). Static only; no race test done.
8. **Radio/Settings later:** Radio is feasible but needs Linux network/decoder/UI port and a
   360x480 layout; Settings needs a new small screen (the `HALO_ROUND` `sysset.h` tree is not
   reusable on rectangle, and `settings_rect.h` is tied to face layers). Keep both out of the
   first HiBy music sketch; revisit after device boot.
9. **Visual validation of proposed 360x480 layout:** coordinates in 7.4 are calculated from
   existing 1024x600/square constants; need a rendered preview/device measurement (out of scope
   for static task).
10. **`pl_bg`/`pl_repeat` persistence:** `Preferences("music")` shim path/TTL; `pl_bg` is only
    used by round `muapp.h` (`player.h:66,499`), so minimal rectangular player effectively ignores
    `bg`; `repeat` is used in `player_tick` (`:495`).

---

## 10. Proposal notes directory

Proposed unbuilt notes/constants are under
`app/halo/proposal/halo-apps-inventory/` (clearly marked proposal, not compiled, not on device).
