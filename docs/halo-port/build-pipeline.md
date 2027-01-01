# Halo build pipeline — producing a buildable sketch without PopkaStudio's GUI

Item 9 of `docs/halo-port/SWARM-BRIEF-2.md`. Static analysis only (no device/adb/USB/emulator, no builds, nothing executed against firmware). `~/hub/PopkaStudio` was read only and not modified; its git HEAD during this read was `5b28ecd` ("revert: Notes removed…", Dec 30 2026), PopkaStudio `VERSION = "2.6"` (`studio/studio.py:76`).

Scope: how `studio/studio.py` `write_sketch()` + `tools/halo_assets.py` + `tools/scene_pack.py` turn a project JSON + a board passport into a compilable sketch (`layers.h`, `config.h`, `radiodata.h`, `wxdata.h`, `assets/halo.conf`, `src/halo_assets.*`, optionally `src/scenes.*`, plus a copy of the base sketch's `.h/.ino`), the rectangular/compact path, and what a new `hiby` passport + `board.h` + routing needs.

**Confidence labels used below:** **[obs]** = read directly from source at the cited file:line; **[inf]** = inference from the code/a comment, not executed; **[unbuilt]** = proposal only, never compiled or run.

---

## 1. Executive summary

1. **`write_sketch(project, folder, meta=None)`** (`studio/studio.py:1731-1979`) is the single generator for a board firmware sketch. It is plain Python in `studio.py`; the browser GUI only calls it through `/api/flash` → `flash_steps` (`studio.py:2900`). There is **no CLI flag** to generate an arbitrary project: `main()` only handles `--template` (rewrites `firmware/PopkaWatch` from the built-in HaloWatch project, `studio.py:3415-3417`), `--rect-conf/--compact-conf/--square-conf/--round-conf` (write font conf lines for the browser engine, `studio.py:3397-3414`), `--build` (WebAssembly engines) and the HTTP server (`studio.py:3418-3438`). Headless generation is therefore **import `studio` and call `write_sketch`**, or vendor the pieces. **[obs]**
2. Importing `studio.py` as a module has no network/USB/GUI work: module-level side effects are limited to constants, importing `gen_icons`/`halo_assets`/`p4v`/`stream`, reading `boards/*/board.json` into `BOARDS` (`studio.py:2208`), and constructing inert `LiveLink()`, `BoardWatch()`, `stream.Stream()` objects (`studio.py:1344, 2432, 2779`; their threads only start in `.set()`/`.status()`/`.start()`). Caveat: when imported with `importlib` from another cwd, `import p4v` / `import stream` (`studio.py:81-82`) resolve only if the `studio/` directory is on `sys.path` (running `python3 studio/studio.py` normally provides that as `sys.path[0]`). `studio.py` also inserts `ROOT/tools` itself (`studio.py:78`). **[obs]**
3. `write_sketch` **copies the watch sketch `firmware/PopkaWatch`** (`FIRMWARE`, `studio.py:49`) for all root `*.h`/`*.ino` except `config.h`/`layers.h` (`studio.py:1752-1756`), then writes generated `config.h` (`1901-1902`), `layers.h` (`1973-1974`), `radiodata.h` (`1879`→`848-871`), `wxdata.h` (`1879`→`1058-1087`), optional `wifi_net.h` (`1903-1916`), `assets/halo.conf` + weather icon PNGs (`1775-1808`), then runs `tools/halo_assets.py` on that folder (`1975-1979`) to produce `src/halo_assets.h/.cpp`, and conditionally runs `tools/scene_pack.py` for `scene` layers (`1757-1760`). **[obs]**
4. The sketch is **board-shaped PopkaWatch**, not a generic app engine: `layers.h` is tied to `FaceLayer`/`FaceScreen` in `firmware/PopkaWatch/face.h:155-195`, `config.h` carries watch Functions (`FN_WIFI`, `FN_SCLOCK`, …), and the copied `.h` files reference ESP32-only APIs (covered by the shim item). For a HiBy **music-player** sketch, reusing only the asset packer (`halo_assets.py`) with a small hand/HiBy-specific `halo.conf` + HiBy sketch headers is cleaner than reusing `write_sketch`'s PopkaWatch copy (see §7, §9). **[obs/inf]**
5. The rectangular path is driven by the passport: `shape != "round"` → `rect = True` (`is_rect`, `studio.py:1483-1484, 1764`) selects `CHARS_RECT`, `RECT_FONTS`/`RECT_APP_FONTS`, rect-only `font2_spec` branches, rect `sc_font` sizes, `layers_alloc()` instead of static `face_runs<>` in `layers.h`, and `FN_PALM_LOCK 0`. `compact: true` (`is_compact`, `547-548`) scales rect font sizes by `COMPACT_K = 0.7` (floor 10 px) and adds `COMPACT_FONTS`/`COMPACT_APP_FONTS`; `is_square` (`567-569`) adds `SQUARE_FONTS`/`SQUARE_APP_FONTS` only when `compact && shape=="rect" && w==h`. `px == "le"` makes `write_sketch` set env `HALO_PX_LE=1` for `halo_assets.py` (`1975`, `halo_assets.py:342-343`) so RGB565 image words are not byte-swapped. **[obs]**
6. `tools/scene_pack.py` is **round-only by construction**: fixed `SIZE = 466`, circular clip mask, fixed 7 scenes, palette+run encoding, invoked automatically whenever any layer is `type == "scene"` (`studio.py:1757-1760`). Rect passports' editor layer lists omit `scene` (e.g. `boards/lcd4b/board.json:33-79`), and firmware only enables scenes on `HALO_ROUND` (`firmware/PopkaWatch/face.h:279`). Not needed for HiBy. **[obs]**
7. A new **`hiby`** board requires two coordinated halves: (a) a passport `boards/hiby/board.json` (id, order, w/h, shape, px, compact, defines, engine, without, display metadata) so `passport("hiby")` resolves instead of silently falling back to `BOARDS[0]` = `amoled175` round (`studio.py:2208-2213`); and (b) `lib/Halo/src/ports/hiby_r3pro/board.h` plus a branch in `lib/Halo/src/halo_board.h` keyed by `-DHALO_BOARD_HIBY`, and a `POPKA_BOARD` fallback in `firmware/PopkaWatch/hello.h`. Since PopkaStudio is read-only here, the proposal in `app/halo/proposal/halo-build-pipeline/` shows both the upstream-shaped files and a read-only-safe driver that injects the passport in memory and redirects `ROOT`/`FIRMWARE` to our own vendored copy. **[obs + unbuilt proposal]**

---

## 2. Dataflow: project JSON → buildable sketch

```
project dict/JSON (format "popkastudio/2", board "hiby", screens[{id,name,layers[...]}], functions, time, weather, …)
  │
  ├─ migrate()                         studio.py:706-760   (v1→v2; rect skips Radio-screen augmentation; radio screen synthesis on round)
  ├─ clean_screens()                   studio.py:874-881   (≤ MAX_SCREENS=48; ≤ MAX_LAYERS=32; unknown layer kinds dropped)
  │    └─ clean_layer()                studio.py:763-805   (defaults via new_layer/DEFAULTS, LIMITS clamp 658-663, colors #rrggbb)
  ├─ extra_faces()                     studio.py:901-921   (saved watch faces if faceSwipe != false; ≤ FACE_MAX-1=15)
  ├─ passport(project["board"])        studio.py:2212-2213  (BOARDS from boards/*/board.json; unknown → BOARDS[0])
  ├─ lacks = passport.without          studio.py:1735,1741 (layers of those types filtered)
  │
  ├─ fonts/icons discovery             studio.py:1761-1774
  │    font_spec/font2_spec/more_fonts studio.py:1487-1530 (uses rect flag; CHARS vs CHARS_RECT)
  │    icon_set                        studio.py:1538-1551 (weather icon sets)
  │
  ├─ assets/halo.conf                  studio.py:1775-1808
  │    + make_icons() PNGs             studio.py:1554-1581 → gen_icons.py into <folder>/assets/iconsN_*.png
  │    + GALLERY_FONTS / RECT_FONTS / RECT_APP_FONTS / COMPACT_* / SQUARE_* / ROUND_APP_FONTS / SETTINGS_FONTS  studio.py:412-646
  │
  ├─ config.h                          studio.py:1882-1902 (FN_WIFI, FN_BT, TZ, CLOCK_24H, FN_SCLOCK, FN_WXAPP, FN_CLOCKS, FN_WXW; + POPKA_* if meta is not None)
  ├─ radiodata.h                       studio.py:1879 → 848-871
  ├─ wxdata.h                          studio.py:1879 → 1058-1087 (network fetch if folder != FIRMWARE)
  ├─ wifi_net.h (optional)             studio.py:1903-1916 (only if folder != FIRMWARE && FN_WIFI && studio/secrets/wifi.json has a current net)
  ├─ layers.h                          studio.py:1810-1974
  ├─ copy firmware/PopkaWatch/*.h,*.ino studio.py:1752-1756 (unless folder == FIRMWARE; excludes config.h, layers.h)
  ├─ tools/scene_pack.py <folder>      studio.py:1757-1760 (only if any layer type == "scene")
  └─ tools/halo_assets.py <folder>     studio.py:1975-1979 (env HALO_PX_LE=1 if passport.px == "le")
       → <folder>/src/halo_assets.h + halo_assets.cpp (and scenes.h/.cpp from scene_pack)
```

### 2.1 Inputs

**Project JSON** (`projects/*.json`, e.g. `projects/kolkata-full-watch.json`): keys read by `write_sketch`/cleaners: `format`, `board`, `screens` (`id`, `name`, `x`, `y`, `layers[]`, optional `face`), `main` (screen id for swipe-up gallery), `swipe` ("side"), `faceSwipe`, `faces[]` (saved faces), `functions{}` (aod/boot/pwr/palm/wifi/bt), `time{zone,h24}`, `weather{cities[],units}`, `name`, `rev`. Unknown board string silently falls back to `BOARDS[0]` (**amoled175 round**) so a missing passport is not an error — it just generates the wrong board. **[obs]** (`studio.py:679-689, 706-765, 874-964, 1461-1471, 2212-2213`)

**Board passport** (`boards/<id>/board.json`): see §6.1.

**Base sketch**: `FIRMWARE = ROOT/firmware/PopkaWatch` (`studio.py:49`), used as copy source at `1752-1756` and as the "template mode" marker (`folder == FIRMWARE` changes wxdata/wifi/SETTINGS_FONTS behaviour, `1800, 1062, 1907`).

### 2.2 Outputs of `write_sketch(project, folder, meta)` — [obs]

| File | Producer | Content / why it matters |
|---|---|---|
| `config.h` | `studio.py:1882-1902` | `#pragma once`; `FN_WIFI`, `FN_BT`, `TZ` (POSIX string from `ZONES` 248-253), `CLOCK_24H`, `FN_SCLOCK` (16-bit look mask over `SC_NAMES`), `FN_WXAPP`, `FN_CLOCKS`, `FN_WXW` (7-bit widget mask over `WXW`). If `meta is not None`: `POPKA_BOARD`, `POPKA_VERSION`, `POPKA_PROJECT`, `POPKA_REV`, `POPKA_LOADED` (timestamp → non-deterministic). Included **first** by `PopkaWatch.ino:22`. |
| `layers.h` | `studio.py:1810-1974` | `#pragma once`; `SCREEN_N`, `MAIN_SCREEN`, optional `MAIN_SIDE`, optional `FACE_N`/`FACE_LIST`; all `FN_*` feature flags (`FN_AOD`, `FN_BOOT`, `FN_PWR`, `FN_PALM_LOCK`, `FN_WAKE_*`, `FN_DISPLAY`, `FN_MUSIC`, `FN_RADIO`, `FN_SHADE`, `FN_ABOUT`, `FN_*GAMES`, `FN_STEPS`, `FN_STEPSCR`, `FN_STARS`, `FN_SCENE`, `FN_PARROT`, … lines 1830-1878); icon arrays (`static const HaloImage *const iconsN[k]`); `LIVE_SHAPE`/`LIVE_MAP`; `screenN_layers[]` of `FaceLayer` initializers; round: `screenN_run` `face_runs<N>()` template refs (`1962-1963`); rect: `FaceScreen.run = nullptr` + `static void layers_alloc()` calling `face_alloc(n)` (`1969-1972`); `static FaceScreen screens[SCREEN_N]`. |
| `radiodata.h` | `studio.py:848-871` | `RD_FAV_N`, `RD_FAV_HASH` (crc32 of favourites JSON), `RD_FAVDEF[]` (`RdDef`), `RD_FOLDER_N`, `RD_FOLDER[]` (`RdFolder`). Types must be declared before include (`radio.h:81-95` includes it at line 95). Always generated, defaults when no radio layer. |
| `wxdata.h` | `studio.py:1058-1087` | `WXD_N`, `WXD_F`, `static WxCity wx_city[WX_MAX]` with editor-time weather or `WX_NONE` placeholders; includes extra pressure/snow/days fields when any `WXW` layer exists (`1068, 1080-1081`) matching `#if WX_MORE` in `weather.h:38-57`. Requires `WxCity`, `WX_MAX`, `WX_NONE`, `WX_KINDS` from `weather.h` (included at `weather.h:97`). Tries Open-Meteo (`1063-1066`) unless `folder == FIRMWARE`. |
| `wifi_net.h` (optional) | `studio.py:1903-1916` | `PW_WIFI_SSID`, `PW_WIFI_PASS`, optional `PW_WIFI_MORE`, mode 0600. Only when `folder != FIRMWARE && wifi && wifi_pick()` (reads `studio/secrets/wifi.json`, `1091-1122`). Guarded by `__has_include` in `PopkaWatch.ino:25-27`. **Privacy hazard for headless runs** — PopkaStudio has a `studio/secrets/wifi.json` present. |
| `assets/halo.conf` | `studio.py:1775-1808` | One resource per line: `font NAME FILE SIZE CHARS [@axes] [+glow/+shadow] [+else=]`, `icon …`, `mask …`, `image NAME assets/iconsN_name.png`. Layer fonts are named `font0…`, weather icons `icons0…`; fixed `gl_*` fonts come from `GALLERY_FONTS` (always, 412-466), rect tables (482-625), compact/square variants (530-564), `SETTINGS_FONTS` when matching layers (or always when template mode). |
| `assets/iconsN_*.png` | `studio.py:1554-1581` → `tools/gen_icons.py` | Weather icons (4 for face/big/small, 5 for wx5 incl. snow, 5 wear) rendered at layer scale; referenced by `halo.conf` `image` lines and by `layers.h` icon arrays (`1917-1919`). |
| `src/halo_assets.h/.cpp` | `tools/halo_assets.py:386-410` | Generated `extern const HaloFont/HaloMask/HaloImage` declarations + C arrays. 4-bit masks, RGB565 images (byte-swapped unless `HALO_PX_LE`). |
| `src/scenes.h/.cpp` (optional) | `tools/scene_pack.py` | `SCENE_COUNT`, `ScenePic SCENE_PICS[]`; only if a layer has `type == "scene"`. Round-only asset (466×466 circle). |
| base sketch `.h/.ino` | `studio.py:1752-1756` | All `firmware/PopkaWatch/*.h`, `*.ino` except `config.h`, `layers.h` (~70 headers + `PopkaWatch.ino`). Round and rect variants coexist and are selected at compile time by `HALO_ROUND`/`HALO_COMPACT`/`HALO_SQUARE`/`__EMSCRIPTEN__`/`HAS_*`. |

`write_sketch` returns `halo_assets.py`'s stdout (per-resource KB + total) and raises `RuntimeError("halo_assets.py: …")` on non-zero exit (`1976-1978`). The checked-in template sketch `firmware/PopkaWatch` gives an order-of-magnitude size: `assets/halo.conf` 102 lines → `src/halo_assets.cpp` **8.07 MB / 84,570 lines** (`halo_assets.h` 11.9 KB), `src/scenes.cpp` 184 KB for 7 scenes. **[obs]**

### 2.3 `write_sketch` walkthrough (key lines)

| Step | Lines | Behaviour |
|---|---|---|
| Screens & filtering | `1734-1750` | `clean_screens(project)`, drop hidden layers and layer types in `passport.without`; append `extra_faces` (saved faces); `main = main_index` (`1461-1465`, `project["main"]` if in `screens[1:]` else `-1`); `wx_id` target for weather pill tap; `face_set` indices. |
| Folder setup | `1751-1756` | `makedirs(folder/assets)`; if target is not exactly `FIRMWARE`, copy all root `.h`/`.ino` from `FIRMWARE` except `config.h`/`layers.h`. |
| Scenes | `1757-1760` | If any layer type `scene`: `subprocess.run([sys.executable, ROOT/tools/scene_pack.py, folder])`. |
| Locate fonts/icons | `1761-1774` | Build ordered `fonts{spec→fontN}` and `icons{(set,scale)→iconsN}` from all layers (own + extra faces), using `rect = is_rect(board)`. |
| `halo.conf` | `1775-1808` | Header comments; project layer fonts annotated with layer names; always `GALLERY_FONTS`; rect branch adds `RECT_FONTS` (compact-scaled via `compact_fonts` if `is_compact`), `COMPACT_FONTS`, `SQUARE_FONTS`, and matching `RECT_APP_FONTS`/`SQUARE_APP_FONTS`/`COMPACT_APP_FONTS`; round branch adds `ROUND_APP_FONTS` per layer kind; `SETTINGS_FONTS`; remove stale `assets/icons*_*.png`; `make_icons()` PNGs; write `assets/halo.conf`. |
| `layers.h` header & FN flags | `1810-1878` | `SCREEN_N`, `MAIN_SCREEN`, `MAIN_SIDE` only if `main_side` (`1468-1471`), `FACE_N`/`FACE_LIST` only if extra faces; `FN_*` flags from project layers/functions (`1830-1878`); `FN_PALM_LOCK` forced 0 when rect (`1838`); `FN_AOD_SHIFT` 0 if `shift` in `without`; `FN_PWR` 0 if `pwr` in `without`; `wifi = fn.wifi.on or radio` (`1824`); `bt = fn.bt.on and not radio`. |
| Sidecar headers | `1879-1880` | `write_wxdata(project, folder)` + `write_radiodata(screens, folder)` (both always written). |
| `config.h` | `1882-1902` | Function switches + timezone + look/widget bitmasks; optional `POPKA_*` meta block when `meta is not None` (`1893-1900`). |
| `wifi_net.h` | `1903-1916` | Write only in non-template builds with `FN_WIFI` and a picked network from `studio/secrets/wifi.json`; otherwise remove stale file. |
| Icon arrays | `1917-1919` | `static const HaloImage *const iconsN[k] = {…}` appended to `layers.h`. |
| Live map | `1920-1925` | `LIVE_SHAPE = live_shape(project, own)` (`1712-1719`), `LIVE_MAP = "<scr>=<layerid>:<kind>:<live_key>,…"` (`1703-1709`); `live_key` hashes kind, fonts, icons, text, subtitle, icon, tap, `uses_steps`. |
| Layer arrays | `1926-1961` | Per screen: `FaceLayer` initializers from `layer_numbers()` (`1652-1696`) + font/icon pointers + tap/transition (`1938-1941`; to `-1` if target 0/main/self) + kind-specific text slots (`1942-1955`); empty screens get `{}` placeholder. |
| Run storage | `1962-1972` | Round: `static FaceRun (&screenN_run)[N] = face_runs<N>()` (allocated via `psram_calloc`, `face.h:257-266`). Rect: `FaceScreen.run` set `nullptr` and `static void layers_alloc()` calls `face_alloc(n)` per screen — called from `setup()` before `face_build()` only when `!HALO_ROUND && !__EMSCRIPTEN__` (`PopkaWatch.ino:118-120`). |
| `screens[]` | `1964-1968` | `static FaceScreen screens[SCREEN_N]` with layers pointer, run pointer (rect `nullptr`), `n`, ASCII-only name truncated to 39 bytes. |
| Write & pack assets | `1973-1979` | Write `layers.h`; `env` adds `HALO_PX_LE=1` iff `passport(board).px == "le"`; run `tools/halo_assets.py <folder>` with `sys.executable`; raise on failure. |

Layer number mapping (`layer_numbers`, `1652-1696`): `dx,dy,k(default scale 1)`, `color`/`color2` as 0xRRGGBB ints, `spacing`, `p` = first present of `goal|count|radius|angle|gap|span` (else 0), `color3` only for `C3_KINDS` (1649) or forecast with color3, and `p2,p3` per kind (pill-less steps/weather, live card, curve `what`/angle, stepring radius, weekarc/forecast angle, infoline format, stars twinkle/meteors, parrot sparkles/rainbow, devcard/device `what`, shade look, sclock look, scene look, rname span2, rbtn what, rrays sides, wxdigits lines, wxpixel clock; weather-widget `look` index into `WXLOOKS` → p3). **[obs]**

`FaceLayer` field order (`firmware/PopkaWatch/face.h:155-181`): `kind, dx, dy, k, color, color2, spacing, font, icons, tap, fx, p, hidden, text, sub, icon, color3, font2, p2, p3[, font3, font4 when HAS_SCLOCK]`. The generator's initializer (`1956-1958`) matches; non-`sclock` entries simply omit trailing `font3/font4` (aggregate zero-init to `nullptr`). `FaceScreen` fields (`face.h:188-201`): `layers, run, n, name, pager, g0, drag, gal, name_it, name_mid, name_ok`; generator initializes the first four. **[obs]**

---

## 3. `tools/halo_assets.py` — fonts, masks, images

**Invocation:** `tools/halo_assets.py SKETCH` (`halo_assets.py:386-410`). Reads `SKETCH/assets/halo.conf`, writes `SKETCH/src/halo_assets.h` and `halo_assets.cpp` (`402-408`). Requires Python with `numpy` + `Pillow`; `fontTools` optional (cmap check, `191-197`). **[obs]**

**Conf grammar** (docstring `1-26`, parser `do_line` `357-383`; `shlex.split(..., comments=True)` so `#` comments and quoted letter sets):
- `font NAME FILE SIZE CHARS... [@wght=700,wdth=100,ROND=100,slnt=-10] [+glow=sd1:sd2] [+shadow=n:power] [+else=File.ttf[:weight]]`
  - `CHARS`: named sets from `SETS` (`digits`, `latin`, `cyrillic`, `punct`, `39-44`), literal/quoted strings, or `0xNNNN` Unicode code points (`374`). Spaces are skipped as tokens, so letters are supplied as sets/quoted strings (e.g. `GSF_DIGITS = 'digits ":"'`).
  - Variable axes (`137-153`): `opsz` defaults to font size; axes clamped to font's min/max via `set_variation_by_axes`.
  - `+glow` (`156-164, 247-251`): two Gaussian blurs (`1-(1-b2)(1-b1)^2`), padded 3·sd2, dithered with 4×4 Bayer (`179-188`) into 16 mask levels.
  - `+shadow` (`167-176, 252-255`): diagonal copy accumulation `1-(d/n)^power`, dithered.
  - `+else=` fallback font (`204-222, 228-244`): matched cap height (and optional weight), used only for glyphs absent from the main font's cmap; missing glyphs printed (`272-273`).
  - Glyph rendering (`72-85, 225-285`): FreeType via Pillow `ImageFont.truetype`, render at baseline, trim empty edges, quantize 0..255→0..15 (`q4`), nibble-pack `(w+1)/2` bytes/row with left pixel high nibble (`nibbles`/`pack4`), per-row ext `[first,last]` non-empty columns (clamped to 254/255). Emits `font_bits`, `font_ext`, `font_codes[]`, `HaloMask font_glyphs[]`, `const HaloFont NAME = {size, line=ascent+descent, ascent, count, codes, glyphs}`.
- `icon NAME FILE SIZE 0xCODE` (`300-305`): renders one Font Awesome glyph into a single `HaloMask` (`mask_out`, `288-297`), painted at draw time.
- `mask NAME FILE.png [WIDTH]` (`378-380`): alpha channel trimmed → `HaloMask`.
- `image NAME FILE.png [WIDTH]` (`331-354, 381-382`): load RGBA, optional LANCZOS resize to width, trim transparent, premultiply color by alpha ("as on black"), quantize R5/G6/B5 → RGB565 (`pack565` `315-317`), then **unless `HALO_PX_LE` env is set, `swap565` bytes (`320-322, 342-343`)**; alpha → 4-bit mask + ext; emits `image_px[]` (uint16), `image_alpha[]`, `image_ext[]`, `const HaloImage NAME = {w,h,px,alpha,ext}`. Zero alpha pixel value is forced 0 (`345`).
- Output C writer `Out.arr` (`88-96`) emits `static const TYPE name[] = {…}` 24 values/line (16 for pixels, `348`). Tests/types: `HaloFont`/`HaloMask`/`HaloImage`/`HaloImage.px` in `lib/Halo/src/Halo.h:262-282`.

**Endianness contract (important for HiBy):** `HaloImage.px` is stored in **the board's `HALO_PX` memory order** (`Halo.h:276-282` comment "RGB565 в порядке дисплея"; `halo_image` copies `px[xx]` straight into the band buffer, `halo_draw.cpp:1026-1044`). Boards whose `HALO_PX(c)` byte-swaps (round AMOLED/WT32, `ports/s3_amoled175/board.h:7`) rely on the default swap in `halo_assets.py`; boards with identity `HALO_PX(c)` (P4/LCD4B `ports/p4_lcd7/board.h:23`, `ports/s3_lcd4b/board.h:8`) set passport `"px": "le"`, and `write_sketch` forwards `HALO_PX_LE=1` (`studio.py:1975`). For a 565→XRGB8888 software blit, set `HALO_PX(c) ((uint16_t)(c))` **and** passport `"px": "le"` so image words are native 565. **[obs]**

**Side effects / dependencies:**
- `main()` writes previews to `ROOT/build/halo_assets/<basename(sketch)>/` (`391`, `284`, `296`, `353`) where `ROOT` is the parent of `tools/` of **this script** (`36`). Running PopkaStudio's copy in place therefore **writes into PopkaStudio/build/**. For a read-only PopkaStudio, run a copy of `halo_assets.py` whose parent dir lives in our repo/temp. **[obs]**
- `font_path()` (`122-131`) auto-downloads missing known fonts (GoogleSansFlex, Montserrat, Font Awesome 6, InstrumentSerif, JetBrainsMono, Nunito) from GitHub into `tools/fonts/` and writes their OFL licenses. All currently needed fonts are already present in `tools/fonts/` (4.8 MB, OFL; `GoogleSansFlex.ttf`, `fa-solid-900.ttf`, `InstrumentSerif-Regular/Italic.ttf`, `JetBrainsMono.ttf`, `Nunito.ttf`). **[obs]**
- `do_line`/`Out` are also imported by `studio.py` (`Capture`, `run_line`, `font_blob`, `image_entry`, `icons_blob`, `studio.py:1585-1636`) for the browser page's runtime font/icon blobs (`HFNT`/`HIMS`, `/api/font`, `/api/icons` `3268-3287`); board sketch generation uses the script's file output path, not these blobs. **[obs]**

---

## 4. `tools/scene_pack.py` — Scene layer pictures

- **Inputs:** `tools/scenes/<name>.svg` for fixed `SCENES = ["dunes","lake","coast","night","forest","peaks","arcs"]` (order coupled to `studio.py:199 SCENE_LOOKS` and `scene.h` comment). Uses `resvg_py` (SVG→PNG bytes), `numpy`, `Pillow`; imports `halo_assets` from `tools/` for `pack565/unpack565` (`24-26`). **[obs]**
- **Render** (`33-49`): rasterize at `SIZE*SCALE = 466*4 = 1864`; composite RGBA over black **clipped to a circle of radius SIZE/2** (`off`/`inside` lines 40-43); convert to linear light, box-average 4×4, back to sRGB; force pixels whose centres lie outside the circle to black; quantize `[31,63,31]` with `floor(x+0.5)` into 565 via `ha.pack565`. **Hardcoded 466×466 round mask** — not rectangular/360×480 capable. **[obs]**
- **Pack** (`52-71`): unique colours; error/exit if >256; palette sorted most-common-first; per row, run-length encode `(count-1, index)` pairs with runs capped at 256; row table offsets (`len(rows) == 467`: row starts + end sentinel). **[obs]**
- **Outputs** (`74-106`): `<sketch>/src/scenes.cpp` (`sc_<name>_pal[]` uint16 RGB565 plain order, `sc_<name>_rows[]` uint32, `sc_<name>_runs[]` uint8, `const ScenePic SCENE_PICS[SCENE_COUNT]`) and `<sketch>/src/scenes.h` (`SCENE_COUNT`, `ScenePic` struct). Optional `--png DIR` for decoded previews. Palette is **not** byte-swapped at pack time; `scene.h:28-31` applies `HALO_PX(P.pal[k])` when building its runtime palette. **[obs]**
- **Trigger:** `write_sketch` runs it if any layer has `type == "scene"` (`studio.py:1757-1760`, and only then); the browser engine build runs it unconditionally (`studio/engine/build.sh:34-35`). Rect boards don't offer `scene` in their passport `layers` (e.g. `boards/lcd4b/board.json:33-79`, `boards/wt32sc01p/board.json`), and `face.h:279` gates `HAS_SCENE` on `HALO_ROUND`. For HiBy (rect) skip `scene_pack` unless the tool is extended with rect/SIZE parameters. **[obs]**

---

## 5. The rectangular / compact path in detail

### 5.1 Passport switches used by the sketch generator — [obs]

| Passport key | Check | Effect |
|---|---|---|
| `shape` | `is_rect` = `shape != "round"` (`1483-1484`) | Everything below; round branch is only for `shape == "round"`. |
| `compact` | `is_compact` = `bool(passport.get("compact"))` (`547-548`) | In `write_sketch` rect branch: `small = True` → `fit = compact_fonts` scales all `RECT_FONTS`/`RECT_APP_FONTS` font sizes ×0.7 (`COMPACT_K=529`, `541-544`, floor 10 px), adds `COMPACT_FONTS` (`530`) and replaces listed app fonts with `COMPACT_APP_FONTS` (`533-538, 1784-1793`). Also selects firmware `HALO_COMPACT` layout branches by convention (must match `board.h`). |
| `w`, `h` | `is_square` (`567-569`) | `is_square = compact && shape=="rect" && w==h`; adds `SQUARE_FONTS` (`555-558`) and `SQUARE_APP_FONTS` (`559-564`), and in app font loop uses `SQUARE_APP_FONTS.values()` entries directly (`1789-1793`). 360×480 → not square. |
| `px` | `== "le"` (`1975`) | Sets `HALO_PX_LE=1` for `halo_assets.py` (no RGB565 byte swap). |
| `without` | `1735,1828-1837` | Drops layers of those types; `raise` disables wake-by-raise, `shift` disables AOD burn-in shift, `pwr` disables PWR function. |
| `defines` | `build_defines` (`2708-2712`) | `-D…` flags passed to compiler (arduino-cli) so `lib/Halo/src/halo_board.h` picks the port. Not used by `write_sketch` itself. |
| `engine` | `build_engine` (`2002-2027`) | Output dir under `studio/web/` for the WASM preview engine; `fonts = round|rect|compact|square` computed from `shape/compact/w==h` (`2023-2024`), calls `engine/build.sh <id> <engine> <fonts> <engine_defines|defines>` (`2025-2026`). Not needed for board sketch generation. |
| `engine_defines` | `build_engine` (`2026`) | Defines for the browser engine only (e.g. P4 board `HALO_WEB_BOARD_P4`, `boards/p4lcd7/board.json`), falls back to `defines`. |

Other passport keys are for the browser UI/board detection, served verbatim via `/api/boards` (`studio.py:3152-3153`) and read by `studio/web/js/*` (not by `write_sketch`): `id`, `order` (required sort key `2209`), `name`, `short` (required by flash error `2927`), `maker`, `title`, `screen`, `spec`, `about`, `has`, `drawn`, `art`, `art_size`, `usb`, `chip`, `psram`, `flash`, `fqbn` (required by `chip_fqbn`/`load_commands` only when flashing, `2697,2736`), `chip_v3`, `partitions`/`app_max` (`2719-2724`), `music_at` (`1455`), `home` (`679`), `faces_name`, `layers`/`screens`/`shades`/`functions` (editor palettes), `looks`/`wxlooks`/`places`/`moves`/`curves` (editor placement defaults), `orientation`/`orientations` (`2229-2255`), `load` (`3351`), `community`. **[obs/inf for page-only keys]**

### 5.2 Font logic differences rect vs round — [obs]

- `font_spec` (`1487-1501`): rect uses `CHARS_RECT` (`645-646`: `wxhilo` gains `latin "°"`, `hourly` gains `digits "NowAPM :"`, `forecast` becomes `digits "°-"`); round uses `CHARS` (`629-640`). Pill fonts (`weather/hourly/steps`) use `PILL_FONT` (`648`) size×scale. Axes `@wght=…[,wdth=…],ROND=100`; radio words add `+else=Nunito.ttf:700`.
- `font2_spec` (`1504-1523`): rect-only second fonts for `weekarc` (digits under letters), `forecast` (hours `APM `), `infoline` format icons (arrows `0xf0d8 0xf0d7`); `sclock` uses `sc_font(layer, 1, rect)` where rect picks the rect size column from `SC_LOOKS` (`146-196, 210-222`); `wxwidgets.h` small-word fonts (`WXW_SMALL` 641-642).
- `icon_set` (`1538-1551`): rect `hourly` has **no** icons; `wxwear` scale ×1.4 (×0.95 for `look=="band"`) on rect; `forecast`→`("small",scale)`, `wxcurve`/`wxweek`→`("wx5",scale)`, `infoline` icons→`("small", size/22)`, `weather`→`face`, `wxicon`→`big`.
- `sc_font` (`210-222`): picks round vs rect base size (`q if rect else r`), adjusts glow/shadow parameters by scale (rect uses `fx[2]` tuple).
- Fixed font tables: `GALLERY_FONTS` 412-466 (always), `RECT_FONTS` 482-488 (rect always), `RECT_APP_FONTS` 490-525 + radio 618-624 (rect apps present), `COMPACT_FONTS` 530 + `COMPACT_APP_FONTS` 533-538 (compact), `SQUARE_FONTS` 555-558 + `SQUARE_APP_FONTS` 559-564 (square), `ROUND_APP_FONTS` 573-614 (round apps only when layer present), `SETTINGS_FONTS` 469-480 (when matching layer or template mode).

### 5.3 `layers.h` / `config.h` differences — [obs]

- Rect `layers.h`: no `screenN_run` static refs; `FaceScreen` initializers pass `nullptr` for `run`; appends `static void layers_alloc()` calling `screens[i].run = face_alloc(max(1,n))` (`1962-1972`) — required because on the ESP32 board PSRAM joins the allocator only after constructors (`face.h:231-267`); `PopkaWatch.ino:118-120` calls it in `setup()` when `!HALO_ROUND && !__EMSCRIPTEN__`. For HiBy we are not using PSRAM (`heap_caps_calloc` must be shimmed or our own sketch avoids `FaceScreen/face_runs`).
- Rect `config.h`: `FN_PALM_LOCK = 0` (`1838`); everything else same.
- `is_rect` also feeds `live_key`/`live_shape` (`1703-1719`) and `layer_numbers` (`1652-1696`, via WXLOOKS p3) so Live's checks match the generated fonts/icons/text.
- `migrate()` on rect returns early without round Radio-screen synthesis (`712-713`).

### 5.4 Firmware layout path (`HALO_COMPACT` / `HALO_SQUARE` / no `HALO_ROUND`) — [obs]

`lib/Halo/src/halo_board.h` defines `HALO_ROWS 16`, `HALO_BANDS = ceil(HALO_H/16)`, default `HALO_CPU_MHZ 240`, default `HALO_TLS __thread` after including the port `board.h` (`1-32`). `HALO_COMPACT`/`HALO_SQUARE` are **not** used by `lib/Halo` core drawing (only `HALO_ROUND` is, e.g. `Halo.h:53,84,661`, `halo_nav.cpp`, `halo_list.cpp`), they are used by the PopkaWatch sketch:

- `face.h:235-240`: `#ifdef HALO_COMPACT` → `RK(v) = v*0.7f` (layout constants scale); `#else RK(v)=v`. Rect base positions (`341-368`): `HALO_SQUARE` (clock y=242), `HALO_COMPACT` (`RH_MARGIN 14`, `RH_LINE_Y 28`, `RH_CLOCK_Y = HALO_H*0.47`), `HALO_P4_TALL`, else 7″ wide (`RH_MARGIN 36`, clock y=282).
- `gallery_rect.h:43-65, 133-190`: compact place grid uses `RG_COLS`, `HALO_W/HALO_H`; square uses tiles. `device_rect.h:130-151` compact wide/tall from `HALO_W >= HALO_H`; `DA_WIDE ? 298 : HALO_W-24` etc. `settings_rect.h:149-159` compact rows from `HALO_W`. `pomodoro_rect.h:73-110` has explicit `HALO_COMPACT && HALO_W > HALO_H` (480×320) vs tall (320×480) layouts. `shade_rect.h`, `widgets_rect.h`, `wxscreen_rect.h`, `wxwidgets.h`, `game_dots_rect.h`, `games.h` all branch on `HALO_COMPACT`/`HALO_SQUARE`.
- **Compact is tuned to 320×480 / 480×320 / 480×480**, and some screens have **no compact branch at all**: `player_rect.h` (only `HALO_SQUARE`, `HALO_P4_TALL`, else 1024×600 coordinates — `1-90`), `recorder_rect.h`, `radio_rect.h` (search: no `HALO_COMPACT`), consistent with the WT32 passport `layers` list omitting `music`, `recorder`, `radio`, `video`, `settings`, `wxscreen` (`boards/wt32sc01p/board.json`). `boards/lcd4b/board.json` is `compact: true` **and** square (480×480) and offers music/recorder/radio via `HALO_SQUARE` branches.
- **Implication for 360×480 HiBy:** if we reuse PopkaWatch screens, `HALO_COMPACT` + `compact: true` is the only sane existing font/layout class, but (a) 360 width is 40 px wider than the WT32-tall reference and fixed-pixel layouts (`pomodoro_rect.h` tall, `gallery_rect` pad constants, `settings_rect` `DR_ROW_W=(HALO_W-34)/2` adapts but other fixed numbers don't), and (b) the Music screen (`player_rect.h`) has no compact layout (it would fall into the 1024×600 wide branch and render off-screen). For a HiBy music-player sketch either use Halo directly with our own layout code (recommended; item 8/11) or add a `HALO_COMPACT`/dedicated layout branch for 360×480. **[obs + inf]**

---

## 6. What a new `hiby` board needs

### 6.1 Passport: `boards/hiby/board.json` — [obs requirements + unbuilt proposal]

Minimum for `write_sketch` and `passport()` to work:
- `"id": "hiby"`, `"order": 6` (numeric; `BOARDS` sorted by it, `studio.py:2208-2209`).
- `"w": 360`, `"h": 480`, `"shape": "rect"`, `"px": "le"`, `"compact": true` (choose compact=true — see §5.4; note the caveats).
- `"defines": ["HALO_BOARD_HIBY"]` for the firmware compiler / `halo_board.h` routing.
- `"without": [...]` (e.g. `["raise","shift","video"]`) to filter unavailable layers.
- UI/meta fields used by the browser or flash path: `name`, `short`, `maker`, `title`, `screen`, `spec`, `about`, `has`, `drawn: "rect"`, `usb`, `chip`, `psram`, `flash`, `home`, `faces_name`, `layers`, `screens`, `functions`, `looks`, `places`, `moves`, `curves`, `wxlooks`, `engine`, `fqbn`, `art`, `load`. Only `short` (flash error), `fqbn` (flash commands) are accessed by non-browser code paths; `load: false` makes `/api/flash` refuse GUI Load (`studio.py:3351`) which is correct for a non-ESP32 board. `engine` is read by `build_engine` for every `BOARDS` entry at `main()` startup (`3419-3423`) unless `--build` filters; if Emscripten is present it would attempt `engine/build.sh` for this board — another reason not to add the passport to a read-only/upstream studio unless the board is fully integrated. **[obs/inf]**
- **Fallback hazard:** `passport(board)` returns `BOARDS[0]` when no id matches (`studio.py:2212-2213`), and `BOARDS[0]` is `amoled175` (order 1, round 466×466). Any headless run with `"board": "hiby"` before the passport is registered silently generates a round AMOLED sketch. Always assert `passport("hiby")["id"] == "hiby"`/`known_board("hiby")` before calling `write_sketch`. **[obs]**

Proposal file: `app/halo/proposal/halo-build-pipeline/boards/hiby/board.json` (to be placed at `PopkaStudio/boards/hiby/board.json` only if the owner accepts upstream changes; our in-repo driver injects the same dict into `studio.BOARDS` in memory).

### 6.2 Port `board.h`: `lib/Halo/src/ports/hiby_r3pro/board.h` — [obs contract + unbuilt proposal]

Contract from `lib/Halo/src/ports/README.md:22-31` and `halo_board.h:1-32`:
- Required screen constants: `HALO_W`, `HALO_H`, and `HALO_PX(c)` (a 565 colour word in the band-buffer's memory order; `Halo.h:201-206,211-218`, `halo_draw.cpp:54,997-1023`). `HALO_ROWS`/`HALO_BANDS`/`HALO_HOT` are defined by `halo_board.h` after the port include (`24-26`); `HALO_CPU_MHZ` (default 240) and `HALO_TLS` (default `__thread`) can be overridden here.
- Optional: `HALO_FAST_VEIL` (port must provide `halo_fast_veil`, `Halo.h:219-221`), `HALO_ROUND` (must NOT be set for HiBy; round-only nav/list/face paths), `HALO_COMPACT` / `HALO_SQUARE` (firmware layout switches; `s3_wt32sc01p/board.h:16` and `s3_lcd4b/board.h:9-10`), `HALO_NO_SPEAKER` (PopkaWatch audio warnings), `HALO_SD_MOSI/SCK/MISO/CS` (Halo music_sd card support), `HALO_WIFI_KEEP` (P4 only).
- Draft for HiBy (matches measured 360×480 XRGB8888 fb and brief's `HALO_PX 565`):
  ```c
  #pragma once
  #define HALO_W 360
  #define HALO_H 480
  #define HALO_PX(c) ((uint16_t)(c))   // native 565; port converts 565→XRGB8888; passport px:"le"
  #define HALO_COMPACT 1                // matches passport compact:true / 0.7 font path
  #define HALO_CPU_MHZ 1000             // X1000 CCLK ~1008 MHz (k20-clocks); used in cycle logs only
  // HALO_TLS: default `__thread` from halo_board.h; revisit for MIPS/musl if zig needs tls_model("local-exec")
  ```
  (Full draft in proposal dir. Item 11's PORT-SPEC owns the final numbers; this section lists exactly what the **generator/firmware build** reads.)

Routing changes required in PopkaStudio (proposal patch in `.../patches.md`):
1. `lib/Halo/src/halo_board.h` — add before the P4/EMSCRIPTEN fallbacks:
   ```c
   #elif defined(HALO_BOARD_HIBY)
   #include "ports/hiby_r3pro/board.h"
   ```
   Without this, `HALO_BOARD_HIBY` alone falls through to `__EMSCRIPTEN__/ESP32S3` or `#error "Halo: no port for this board yet"` (`halo_board.h:8-20`).
2. `firmware/PopkaWatch/hello.h:10-26` — add `#elif defined(HALO_BOARD_HIBY) #define POPKA_BOARD "hiby"` so `meta=None` builds report the right board (with `meta` given, `config.h` defines `POPKA_BOARD "hiby"` directly).
3. `lib/Halo/src/ports/README.md` table row + optional `POPKA_BOARD` updates elsewhere (only the above found in sketch sources).
4. `build_defines` passes `-DHALO_BOARD_HIBY` from the passport `defines` (`studio.py:2708-2712`); `studio/engine/build.sh` accepts arbitrary board ID/engine dir/fonts kind `rect|compact|square` and passes extra `-D` (`build.sh:19-25,67-72`) — no build.sh change needed for the HiBy engine preview, but Emscripten compile would use HiBy's board.h/shim.

### 6.3 What "buildable sketch" means for the HiBy zig c++ build — [obs]

Given `write_sketch` output plus base sketch, the compile surface (cross-check with item 11) is:
- **Include paths:** `-I <Halo src>` (for `<Halo.h>`, `halo_board.h`, `ports/hiby_r3pro/board.h`), `-I <shim>` (Arduino/esp shim; see `app/halo/vendor/shim` and item 6), `-I <sketch>` (so `"config.h"`, `"layers.h"`, `"src/halo_assets.h"`, `"src/scenes.h"` resolve).
- **Defines:** `-DHALO_BOARD_HIBY` (so `halo_board.h` picks HiBy), plus compiler target flags from item 11 (`mipsel-linux-musleabihf -mcpu=mips32r2+nomadd4`, static; see `app/README.md`).
- **Translation units for the Halo core:** `halo_draw.cpp`, `halo_ui.cpp`, `halo_list.cpp`, `halo_nav.cpp`, `halo_roll.cpp` + generated `src/halo_assets.cpp` (+ `src/scenes.cpp` only if scenes) + port `.cpp`s (HiBy port) + the sketch `.ino`/`.cpp` (for PopkaWatch that is `PopkaWatch.ino` as C++ with `#include <Arduino.h>` first, as `build.sh:40` does; for our own HiBy sketch, its `main`/setup/loop). **[obs from build.sh:41-42 and PopkaWatch.ino:20-68]**
- **Generated include contract:** `Halo.h:28` pulls `halo_board.h`; `config.h` is included by `PopkaWatch.ino:22` (before `HaloClock.h`), `Halo.h` is included first (`:21`); `src/halo_assets.h` is included at `PopkaWatch.ino:34`; `layers.h` is included by `face.h:267`, which is included at `PopkaWatch.ino:41`; `wxdata.h` is included by `weather.h:97` (needs `WxCity`/`WX_MAX`/`WX_NONE`/`WX_KINDS` before it); `radiodata.h` by `radio.h:95` (needs `RdDef`/`RdFolder` before it); `wifi_net.h` is optional `__has_include` (`PopkaWatch.ino:25-27`).
- **Sketch sources are ESP32-flavoured:** PopkaWatch headers use `Serial`, `Preferences`, `heap_caps_calloc/malloc`, `portMUX_TYPE`, `xTaskCreate`, `esp_timer_*`, `esp_partition_*`, `IRAM_ATTR`, `#pragma GCC optimize`, `HaloClock.h` Wi-Fi API, `#include <esp_heap_caps.h>` in `face.h:246-248` (guarded only by `!__EMSCRIPTEN__`). These need the item-6 shim or a trimmed HiBy sketch; the generated `halo_assets.cpp`/`config.h`/`layers.h` themselves are plain C/C++ data and headers requiring only `Halo.h` types and config macros. **[obs]**

---

## 7. Headless build recipe (no GUI, PopkaStudio read-only)

**Facts that constrain the recipe — [obs]:**
- `write_sketch` calls `tools/scene_pack.py` via `ROOT/tools/scene_pack.py` (`studio.py:1759`) and `tools/halo_assets.py` via `ROOT/tools/halo_assets.py` (`1976`), using `subprocess.run([PY, …])`; `ROOT` is module global `dirname(HERE)` (`46-48`), `HERE` is the directory of `studio.py`.
- `halo_assets.py` computes its own `ROOT = dirname(dirname(__file__))` (`halo_assets.py:36`) and writes previews to `ROOT/build/halo_assets/<basename(sketch)>` (`391`), and may download fonts into `ROOT/tools/fonts` (`122-131`). So **executing PopkaStudio's own `halo_assets.py` writes inside PopkaStudio**.
- `write_sketch` reads Wi-Fi secrets from `HERE/secrets/wifi.json` (`studio.py:1091-1122, 1903-1916`) and may embed them in `wifi_net.h`; PopkaStudio currently has `studio/secrets/wifi.json` present.
- `write_wxdata` fetches live weather via `weather_for` → Open-Meteo HTTP (`studio.py:1022-1055, 1062-1066`) with exception fallback to `--` placeholders, unless `folder == FIRMWARE`.
- `meta={}` adds a `POPKA_LOADED` timestamp via `time.strftime` (`1893-1900`) — non-deterministic.
- `gen_icons.py` writes only to paths passed by `make_icons` (inside `<folder>/assets`) but is imported from PopkaStudio's `tools/` by `studio.py:79`.

**Proposed read-only-safe driver** (`app/halo/proposal/halo-build-pipeline/build_sketch.py`, **unbuilt**):
1. Put `PopkaStudio/studio` on `sys.path` (for `import p4v, stream`), `sys.dont_write_bytecode = True`; load `studio.py` via `importlib.util.spec_from_file_location` (or copy only the needed functions).
2. Copy `PopkaStudio/tools/halo_assets.py`, `scene_pack.py` (and `tools/fonts/` once, ~4.8 MB) into a private tool root (e.g. temp/repo `app/halo/build/halo-tools/tools/`) so any previews/downloads land there; set `studio.ROOT = <private root>` so the subprocess calls use our copy. (**Observation:** `halo_assets.py`'s previews go to `<private root>/build/halo_assets/…`; no PopkaStudio writes.)
3. Inject the HiBy passport: `studio.BOARDS.append(json.load(open("…/boards/hiby/board.json")))` and re-sort by `order` (or monkeypatch `studio.passport`); verify `studio.known_board("hiby")`.
4. Disable secrets: `studio.wifi_pick = lambda: None` (and/or `studio.HERE` pointing elsewhere) so `wifi_net.h` is never written; keep `FN_WIFI` off in the project.
5. Determinism/offline: run with `meta=None` (omit `POPKA_*` block) and stub `studio.weather_for = lambda cities, units: [{} for _ in cities]` so `wxdata.h` is all `WX_NONE` without HTTP; or point `studio.FIRMWARE` at our own base sketch and generate in place (`folder == FIRMWARE`) which also skips the weather fetch (`1062`) and wifi_net (`1907`).
6. Set `studio.FIRMWARE` to the base sketch to copy: either PopkaStudio's `firmware/PopkaWatch` (read-only source; smoke test of watch-shaped sketch) or our own HiBy sketch directory (music player subset; see §9).
7. `out = studio.write_sketch(project, outdir, meta)`; check `out` for the KB report.
8. For the actual HiBy firmware, **do not** compile PopkaWatch watch code as-is; use the generated asset files (`src/halo_assets.h/.cpp`) with a HiBy sketch (item 8's minimal rectangular music-player subset) and HiBy `layers`/`config` equivalents, or freeze a small generator of our own that emits only the fonts/images the HiBy UI uses.

**Alternative without importing `studio.py`:** call `tools/halo_assets.py <sketch>` directly with a hand-written `sketch/assets/halo.conf` (format §3) and write our own minimal headers. This bypasses all PopkaWatch coupling and secret/network side effects; only `halo_assets.py` (+ `tools/fonts`) is needed. Most of the PopkaWatch-specific generator value is (a) the font-spec→`halo.conf` rules and (b) the `HaloMask/HaloFont/HaloImage` binary packing, both reusable. **[inf]**

---

## 8. Evidence index (quick file:line map)

| Claim | Evidence |
|---|---|
| `write_sketch` entry, outputs, subprocesses | `studio/studio.py:1731-1979` |
| No arbitrary-project CLI; only `--template`, `--*-conf`, `--build`, server | `studio/studio.py:3396-3438` |
| `/api/flash` gate `load:false`; `flash_steps` calls `write_sketch` | `studio/studio.py:3348-3363, 2896-2960` |
| Board passports loaded/sorted/fallback | `studio/studio.py:2205-2255` |
| Passport fields read by engine/flash | `studio/studio.py:2002-2027, 2691-2737, 2914, 2946` |
| Project cleaning/migration/defaults/limits | `studio/studio.py:231,261-396,658-805,874-964` |
| Fonts/icons spec & fixed tables | `studio/studio.py:412-657,1487-1581` |
| Rect/compact/square selection | `studio/studio.py:526-569,1483-1484,1764,1783-1793` |
| `config.h` / `layers.h` / sidecars / `wifi_net.h` | `studio/studio.py:1810-1974,1901-1916,848-871,1058-1087` |
| `layers.h` rect `layers_alloc` vs round `face_runs` | `studio/studio.py:1962-1972`; `firmware/PopkaWatch/face.h:231-267`; `PopkaWatch.ino:117-120` |
| `HALO_PX_LE` forwarding & image byte order | `studio/studio.py:1975`; `tools/halo_assets.py:315-354`; `Halo.h:201-206,276-282`; `halo_draw.cpp:1026-1044` |
| `halo_assets.py` formats & outputs | `tools/halo_assets.py:1-26,39-69,88-96,122-131,156-188,204-305,331-410` |
| `scene_pack.py` round-only 466 circle, palette/runs | `tools/scene_pack.py:1-110`; `studio/studio.py:1757-1760`; `firmware/PopkaWatch/scene.h:24-31`; `face.h:279` |
| Firmware include order & feature macros | `firmware/PopkaWatch/PopkaWatch.ino:20-68`; `config.h`; `layers.h`; `power.h:60-79`; `weather.h:97`; `radio.h:81-95`; `live.h:14-20`; `hello.h:10-32` |
| Compact/square firmware layouts | `firmware/PopkaWatch/face.h:235-240,341-368`; `gallery_rect.h:43-65,133-190`; `device_rect.h:130-151`; `settings_rect.h:149-159`; `pomodoro_rect.h:73-110`; `player_rect.h:1-90` |
| `board.h` contract & existing ports | `lib/Halo/src/halo_board.h:1-32`; `lib/Halo/src/ports/README.md`; `ports/*/board.h` |
| Engine build font classes / defines | `studio/engine/build.sh:6-9,19-25,40-72`; `studio/studio.py:2023-2026` |
| Board passport examples (rect/compact/le/square) | `boards/lcd4b/board.json:20-100`; `boards/wt32sc01p/board.json`; `boards/p4lcd7/board.json`; `boards/amoled175/board.json` |
| PopkaStudio secrets present; font dir present | `studio/secrets/wifi.json` (133 B); `tools/fonts/` (4.8 MB, 5 font families) |
| Generated size reference | `firmware/PopkaWatch/assets/halo.conf` 102 lines; `src/halo_assets.cpp` 8.07 MB / 84,570 lines; `src/scenes.cpp` 184 KB |

---

## 9. Open questions / decisions for items 8 & 11

1. **Do not reuse `write_sketch`'s PopkaWatch base for HiBy firmware, or fork it?** [obs/inf] The generated `layers.h`/`config.h` are a contract with `firmware/PopkaWatch/face.h` (`SCREEN_N`, `MAIN_SCREEN`, `FaceLayer`, `FaceScreen`, `layers_alloc`) and all its watch apps; the base copy drags ~70 headers with ESP32/Preferences/PSRAM/Wi-Fi dependencies and compact-layout caveats (§5.4). For a HiBy music player the lean path is: use `tools/halo_assets.py` (vendored copy + `tools/fonts`) on a HiBy `assets/halo.conf`, write a small HiBy `config.h`/`layers.h` (or no generated layers at all if the UI is code-driven), and keep the generator out of the build until/unless the owner wants full PopkaStudio multi-board integration. **Decision needed from synthesis/owner.**
2. **Compact vs a dedicated 360×480 layout class.** [inf] `compact: true` + `HALO_COMPACT` gives 0.7-scaled fonts/layouts designed for 320×480; 360×480 is 40 px wider (not square). Many PopkaWatch screens (`player_rect.h`, `recorder_rect.h`, `radio_rect.h`) have no compact branch. If reusing PopkaWatch screens, either add a `360×480` branch or accept margins; for the HiBy Halo music UI, write layout from `HALO_W`/`HALO_H` directly (no `RK` reliance).
3. **PopkaStudio upstream additions are impossible here (read-only).** To add `boards/hiby/board.json`, `ports/hiby_r3pro/board.h`, `halo_board.h` branch, `hello.h` mapping, we must either (a) keep them in `app/halo/proposal/...` and drive generation with our in-memory passport injection + vendored Halo/tools copies, or (b) have the owner merge them into PopkaStudio in a separate repo. Note: adding the passport to PopkaStudio makes `main()` try `build_engine` for it on startup (`studio.py:3419-3423`), which requires `board.h` under PopkaStudio `lib/Halo` and Emscripten (or marks board `soon`).
4. **Fonts/licensing/asset size.** [obs] Generated `halo_assets.cpp` for the default watch is 8 MB of C source; HiBy music-player needs only a small subset (e.g. track/artist 35 px, labels 15 px, icons 24-44 px, plus battery/time digits). Decide exactly which `font`/`icon`/`image` lines HiBy's sketch needs (item 10 owns font set); keep OFL license files if fonts are copied into this repo (currently they exist only in PopkaStudio `tools/fonts/`, which is gitignored there per `halo_assets.py:99`).
5. **`HALO_TLS` on MIPS/musl/zig.** [obs/inf] `halo_board.h:30-31` defaults `__thread`; `Halo.h:193` declares `extern HALO_TLS HaloBand hb` and code copies `hb` in `halo_nav.cpp:996`, `halo_ui.cpp:514`; if the HiBy port is single-threaded a `__thread` variable still needs TLS support in the static musl link. Test in zig build; fallback is a board.h override (`HALO_TLS __thread __attribute__((tls_model("local-exec")))` or, if single-threaded, a plain global via macro if the port permits — verify against item 1/5 findings). Open for PORT-SPEC.
6. **`HALO_PX`/endianness + 565→XRGB8888 blit.** [obs] Set `HALO_PX(c) ((uint16_t)(c))` and passport `px: "le"`; the port converts 565 bands to XRGB8888 with 180° rotation (`docs/halo-port/render-model.md` / item 11). Confirm generated `HaloImage.px` words are interpreted as native 565 in `hiby_565_to_fb` (proposal item 2).
7. **`HALO_CPU_MHZ`** only feeds cycle/bench logs (`ports/p4_lcd7/halo_p4_frame.cpp:490`, `ports/esp32_common/halo_core.cpp:432`, `halo_frame_common.h:79-80`); set 1000 (X1000 CCLK ~1008 MHz from `docs/re/k20-clocks.md`) for sane numbers, not functionally critical.
8. **Scene layers on rect/HiBy:** `scene_pack.py` is hardcoded 466×466 circle; either exclude `scene` from HiBy's project/passport and own UI (recommended), or extend `scene_pack.py` with `SIZE`/rect clipping if flat illustrations are wanted later.
9. **Determinism & secrets:** never import `write_sketch` into a build that keeps `wifi_net.h` or `POPKA_LOADED`; stub `weather_for`/`wifi_pick` and use `meta=None` for reproducible artifacts (see §7). Confirm PopkaStudio's `secrets/wifi.json` is never copied into this repo (`git status` check before commit).
10. **Does the build need the WASM engine for a board without GUI?** [obs] No: `write_sketch` does not invoke `build_engine`/Emscripten; only the page preview needs `studio/web/<engine>/PopkaWatch.wasm` (`studio.py:2002-2027`, `build.sh` requires `em++`). Headless sketch generation has no Emscripten dependency — only Python3 + numpy + Pillow (+ `fontTools` optional, + `resvg_py` only for scenes). **[obs]**

---

*Proposal files (unbuilt): `app/halo/proposal/halo-build-pipeline/` — `README.md`, `boards/hiby/board.json`, `ports/hiby_r3pro/board.h`, `patches.md`, `build_sketch.py`, `project-min.json`. Nothing under `~/hub/PopkaStudio` was modified; no device/adb/USB/emulator/firmware was touched; no commit was made.*
