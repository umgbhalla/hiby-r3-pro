# Halo render model — damage → band → draw() → band_out

Work item 1 of `docs/halo-port/SWARM-BRIEF-2.md`. Static analysis only; no device, no build, no execution.
Owner repo `~/hub/PopkaStudio` was read read-only. Paths below are relative to `~/hub/PopkaStudio` unless prefixed with `~/hub/hiby-r3-pro/`.

Confidence labels used:
- **[observed]** — direct reading of the cited source lines.
- **[inferred]** — consequence of the observed code, not a separate code path.
- **[proposal]** — a port mapping/design note for `ports/hiby_r3pro`, not existing Halo code.

---

## 0. TL;DR — the contract a port must reproduce

1. **The sketch declares damage rectangles.** `halo_damage(x0,y0,x1,y1)` (or `halo_damage_f` / `halo_damage_all`) adds column spans to every 16-row band that intersects `[y0,y1]`. Each band keeps up to `HALO_SPANS` (default 4) inclusive column spans; `n == 0` means the band is clean. **[observed]**
2. **A frame is consumed exactly once.** The frame engine snapshots the damage lists into a local copy, zeroes the live lists, and sorts each band's spans left-to-right. **[observed]**
3. **For each damaged band, for each span (left-to-right):** set the band bounds `hb`, clear the span's pixels in the scratch band buffer to black, call `draw()` **once per span** (the sketch draws the *whole scene clipped to `hb`*), then send/copy that span's rows×cols into the persistent screen memory (`band_out` / `hd_send`). **[observed]**
4. **Clean frame = no draw, no output.** If every band has `n == 0`, `draw()` is not called at all, no pixels are sent/presented, and (web) the frame reports 0 bands. `update(dt)` still runs on schedule so the sketch can create damage for a later frame. **[observed]**
5. **Persistence lives outside the band buffer.** Both reference engines write changed spans into a full-screen persistent image (web `panel[]`, LCD-4B PSRAM `fb`), never into the scratch band buffer after draw. Existing pixels outside damaged spans are left untouched. **[observed]**
6. **`draw()` must be pure/clipped/re-entrant.** It may be called several times in one frame (once per damaged span; plus once per half on the two-core board engine), with a different `hb` each time, and with the span's buffer already black. It must only read state and only write inside `hb.x0..hb.x1` / `hb.y..hb.y+hb.rows-1`. **[observed]**

For a HiBy R3 Pro port: logical screen stays 360×480 (`HALO_W 360`, `HALO_H 480`), 16 rows per band ⇒ **30 full bands**, up to 4 spans per band, 48 px merge gap. The format conversion (RGB565 → XRGB8888) and **180° orientation** belong in `band_out`, not in damage/band/draw coordinates. **[proposal]** (§9, §10).

---

## 1. Constants and data structures

### 1.1 `HALO_ROWS` / `HALO_BANDS` — `lib/Halo/src/halo_board.h`

- Lines 22–31 **[observed]**:
  - `HALO_ROWS 16` (line 24)
  - `HALO_BANDS ((HALO_H + HALO_ROWS - 1) / HALO_ROWS)` (line 25) — ceiling division, so a height not divisible by 16 gets a short last band.
  - `HALO_HOT IRAM_ATTR __attribute__((noinline))` (line 26) — hot drawing code placement.
  - `HALO_CPU_MHZ` default 240 (lines 27–29); `HALO_TLS __thread` default (lines 30–31).
- Lines 8–20 select the board header (`ports/<board>/board.h`) and define the per-board `HALO_W`, `HALO_H`, `HALO_PX` before this file's common constants.
- `lib/Halo/src/ports/s3_lcd4b/board.h` lines 5–10 **[observed]**: `HALO_W 480`, `HALO_H 480`, `HALO_PX(c) ((uint16_t)(c))` (native pixel order for the LCD peripheral), `HALO_COMPACT 1`, `HALO_SQUARE 1`.
- Other boards for comparison: `ports/s3_amoled175/board.h` lines 4–6: 466×466, `HALO_PX(c) __builtin_bswap16(c)`; `ports/s3_wt32sc01p/board.h` lines 9–15: 320×480 / 480×320, bswap16; `ports/p4_lcd7/board.h` lines 12–22: 1024×600 or 600×1024, identity.
- For HiBy R3 Pro: `HALO_W=360`, `HALO_H=480`, `HALO_ROWS=16`, **`HALO_BANDS=30`**, last band has full 16 rows (480 = 30·16). `HALO_PX` and `HALO_COMPACT/SQUARE` are owned by item 3/11; the render model only needs `HALO_W/H`, `HALO_PX` consistency, `HALO_TLS`. **[observed constants + inferred HiBy numbers]**

### 1.2 `HaloBand hb` and pixel addressing — `lib/Halo/src/Halo.h` lines 186–199

```cpp
struct HaloBand {
  uint16_t *buf;  // DMA buffer in display pixel format
  int y, rows;    // band rows: y .. y+rows-1 (rows = min(HALO_ROWS, HALO_H - y))
  int x0, x1;     // columns THIS task draws (touch only these)
  int bx, w;      // first column of buffer and its width
};
extern HALO_TLS HaloBand hb;
static inline uint16_t *halo_row(int y) {
  return hb.buf + (y - hb.y) * hb.w - hb.bx;
}
static inline bool halo_hits(float x0, float y0, float x1, float y1) {
  return y1 >= hb.y && y0 < hb.y + hb.rows && x1 >= hb.x0 && x0 <= hb.x1;
}
```

- **[observed]** `hb` is thread-local (`HALO_TLS`; in web translation unit `__thread HaloBand hb;` at `studio/engine/halo_web.cpp:23`; in ESP32 common frame engine `HALO_TLS HaloBand hb;` at `lib/Halo/src/ports/esp32_common/halo_frame_common.h:8`).
- **[observed]** Pixel at screen coordinate `(x, y)` is `hb.buf[(y-hb.y)*hb.w + (x-hb.bx)]`, equivalently `halo_row(y)[x]`.
  - `bx` is the buffer's left screen column, `w` its stride in pixels. `buf` may be **wider than the slice this task draws**: two-core split on ESP32 shares one buffer, with task slice `hb.x0..hb.x1` inside buffer `bx..bx+w-1` (`halo_s3_frame.h:433–435`, `448`). In a packed single-span buffer `bx == x0` and `w == x1-x0+1` (LCD-4B path at `halo_s3_frame.h:448`, P4 at `ports/p4_lcd7/halo_p4_frame.cpp:185`); in the web engine `bx == 0`, `w == HALO_W` and `x0..x1` is a column slice of a full-width band buffer (`halo_web.cpp:171`).
- **[observed]** `halo_hits` is the standard clip test used by `halo_draw.cpp` (top comment line 7: "everything is clipped to its part of the band (hb.x0..hb.x1, rows hb.y…): the other part is drawn by the other core"; e.g. `halo_draw.cpp:128–130, 135, 176, 289, 774, 882`).

### 1.3 Damage spans — `lib/Halo/src/halo_spans.h`

- Lines 11–14 **[observed]**: `HALO_SPANS` defaults to 4 (build override `-DHALO_SPANS=1` reproduces the old one-span-per-band mode); `HALO_SPAN_GAP 48`.
- Lines 16–19 **[observed]**:
  ```cpp
  struct HaloSpans {
    int16_t x0[HALO_SPANS], x1[HALO_SPANS];  // inclusive screen columns
    uint8_t n;                               // 0 — the band is clean
  };
  ```
- Lines 21–24 `halo_spans_drop(d, i)` **[observed]**: `d.n--`, moves the last span (`d.x0[d.n], d.x1[d.n]`) into slot `i` (swap-remove, order not preserved).
- Lines 27–52 `halo_spans_add(d, x0, x1)` **[observed]**:
  1. Loop: scan existing spans; if the new `[x0,x1]` overlaps or is within the gap of span `i` — condition at line 31 is `x0 <= d.x1[i] + 48 && x1 >= d.x0[i] - 48` (i.e. gap ≤ 48 px joins) — expand to the union, `halo_spans_drop(d,i)`, and restart the loop (the grown span may now touch another; line 38).
  2. If not joined and `d.n < HALO_SPANS`: append and return (lines 39–42).
  3. If full: choose `best` minimizing added width `g = union_width - span_i_width` (lines 43–47), expand to union, drop `best`, and loop (lines 48–50), which re-tests joins and finally appends when a slot is free. Net count stays at `HALO_SPANS`.
- Lines 55–61 `halo_spans_sort(d)` **[observed]**: in-place insertion sort by `x0` ascending. Spans have no guaranteed order while accumulating; **a frame sorts each band's spans before drawing/sending left-to-right** (comment lines 54, and web `halo_web.cpp:166`, board `halo_s3_frame.h:350`). No merge pass after sorting here (merging already happened in `add`).
- Header comment lines 1–7 **[observed]**: the point of spans is to avoid drawing/sending pixels between distant changes; shared by board `halo_frame.cpp` and web `studio/engine/halo_web.cpp`. With `HALO_SPANS=1`, behaviour is "one span from leftmost to rightmost change" (lines 4–5, 11–12).

### 1.4 `halo_internal.h` — the shared-half ↔ port boundary relevant to rendering

`lib/Halo/src/halo_internal.h` **[observed]**:
- Lines 7–8: `void hu_swallow_touch();` — port calls when a wake touch must not count as a press (used from web `wake_check` at `halo_web.cpp:354`).
- Lines 10–17: `hu_begin()`, `hu_item_clip(cx,cy,r)`, and `extern uint32_t hf_finger_t;` — the port sets `hf_finger_t` **before `update()`**, at a constant lead before the frame is shown, so finger motion uses the real touch sample at that instant (`halo_internal.h:15–17`; web sets it at `halo_web.cpp:468`, board at `halo_s3_frame.h:527`).
- Lines 19–23: profiler contract `HP_PARTS 11` (0..8 item kinds, `HP_CLEAR 9` = black band fill, 10 = the rest in draw), `hp_on`, `hp_cyc[2][HP_PARTS]`. The board's band clear accounts its cost under `HP_CLEAR` (`halo_s3_frame.h:163–167`); `prof` command toggles `hp_on` (`halo_frame_common.h:95`) and `hf_log_prof` prints it (`halo_frame_common.h:73–83`). Optional for a port, but the symbols/names are part of the shared-half surface (`ports/README.md:35–41`).
- Other port-facing symbols used by the render engine and shared half (documented in `ports/README.md:32–41`): port provides public `Halo.h` non-drawing functions plus `hb`, `hf_finger_t`, `halo_touch_samples`, `halo_damage_f`, `halo_damage_all`, `halo_heavy`, `halo_display_is_on`, `halo_us`, `halo_ms`, `halo_command`, `halo_trace_put`, `halo_trace_name`, `halo_trace_on`; port calls shared `hu_begin`, `hu_swallow_touch`, `halo_rrect`, `halo_ring`, `halo_subpixel`, `hp_on`, `hp_cyc` (`halo_internal.h`).

### 1.5 Color / pixel format hooks used by `band_out`

- `Halo.h:201–205` **[observed]**: `halo_565(rgb)` builds RGB565 and returns `HALO_PX(c)` — "RGB565 in display order (high byte first)"; `HALO_PX` is the per-board in-memory pixel transformation.
- `Halo.h:210–218` `halo_blend` reads `HALO_PX(*p)` and writes `HALO_PX(...)`; web `band_out`/`shade` decode panel pixels with `HALO_PX(c)` too (`halo_web.cpp:139, 153`). Thus `HALO_PX` is treated as the (involution) mapping between logical 565 channel bits and memory order. Full primitive color handling is work item 2; for the render model, **`band_buf`/`buf` hold pixels already in `HALO_PX` memory order, and `band_out` must decode/convert them with the same convention**.
- `Halo.h:222–233` `halo_span`: fills a row with a color using 32-bit paired writes after aligning to a 2-byte boundary (`if ((uintptr_t)p & 2) *p++ = c;`). This is why the web engine rounds damage spans to even/odd x endpoints (§3).

---

## 2. Damage recording (`halo_damage*`)

### 2.1 Board/common implementation — `ports/esp32_common/halo_frame_common.h` lines 15–33

- Lines 16–17 **[observed]**:
  ```cpp
  static HaloSpans dmg[HALO_BANDS];  // n = 0 — band clean
  static portMUX_TYPE dmg_mux = ...;
  ```
- Lines 19–25 `halo_damage(x0,y0,x1,y1)` **[observed]**:
  1. Clamp `x0,y0` to ≥0, `x1` to `HALO_W-1`, `y1` to `HALO_H-1`.
  2. Return if empty (`x0>x1 || y0>y1`).
  3. Inside `dmg_mux` critical section, for every band `b = y0 / HALO_ROWS` through `y1 / HALO_ROWS` inclusive: `halo_spans_add(dmg[b], x0, x1)`. The same x-range is added to every intersected band; y is not sub-ranged within a band.
- Lines 27–29 `halo_damage_f` **[observed]**: expands to `halo_damage(floor(x0)-1, floor(y0)-1, floor(x1)+2, floor(y1)+2)` — fractional edges are rounded outward with a 1 px left/top and 2 px right/bottom margin. (Web identical at `halo_web.cpp:92–94`.)
- Lines 31–33 `halo_damage_all` **[observed]**: `halo_damage(0, 0, HALO_W-1, HALO_H-1)` — adds `[0, W-1]` to all bands.
- Web duplicates this without the mutex (single-threaded): `studio/engine/halo_web.cpp` lines 51–53 (`dmg[HALO_BANDS]`, chord arrays) and lines 86–98 (same clamping and band loop; `halo_damage_f`; `halo_damage_all`). **[observed]**
- Damage from the sketch is normally produced inside `update()`, or from commands / item tracking (`Halo.h:172–177`). Because the frame engine swaps/clears `dmg[]` before draw, damage produced after the snapshot belongs to the **next** frame. **[observed]** (`halo_s3_frame.h:345–350`, `halo_web.cpp:164–165`)

### 2.2 Initial full damage and redraw

- Web `halo_begin` calls `chords()` (line 394), `hu_begin()` (395), registers commands, and `halo_damage_all()` (line 430); the `redraw` command calls `halo_damage_all()` (line 426). **[observed]**
- Board: `frame_task` start calls `chords()` and `halo_damage_all()` (`halo_s3_frame.h:316–317`) before the first TE; common command `redraw` calls `halo_damage_all()` (`halo_frame_common.h:94`). `rec` also calls `halo_damage_all()` for its first recorded frame (`halo_s3_frame.h:153`). `web_loop` (editor map preview) replaces update/draw and calls `halo_damage_all()` (`halo_web.cpp:440–443`). **[observed]**
- For HiBy a port must do the same: initialise chords (rectangle = full width), `hu_begin()`, and seed one full-screen damage so the first frame paints everything. **[observed requirement → proposal]**

---

## 3. From spans to rendered rectangles

Both engines run the same per-band transformation before drawing. Differences between web and LCD-4B are marked.

1. **Snapshot + clear + sort** **[observed]**
   - Board: under `dmg_mux`, copy `dmg[0..HALO_BANDS-1]` to local `HaloSpans fd[HALO_BANDS]` and set each live `dmg[b].n = 0` (`halo_s3_frame.h:345–349`); then sort each `fd[b]` (`halo_s3_frame.h:350`).
   - Web: inside `render()`, per band `HaloSpans d = dmg[b]; dmg[b].n = 0; halo_spans_sort(d);` (`halo_web.cpp:164–166`).
2. **Clip to chord & round** **[observed]**
   - Web (all boards in browser preview): `x0 = max(d.x0[sp] & ~1, chord_x0[b])`, `x1 = min(d.x1[sp] | 1, chord_x1[b])`; skip if `x0 > x1` (`halo_web.cpp:168–169`). Even-left / odd-right expansion gives 16-bit aligned pairs for `halo_span`'s 32-bit writes; clipping to the chord happens after rounding.
   - ESP32 without `HF_FRAME_BUFFER` (round watch, WT32): identical even/odd rounding and chord clip (`halo_s3_frame.h:378–381`).
   - LCD-4B (`HF_FRAME_BUFFER`, `halo_s3_frame.h:370–376`): round out to `HD_SPAN` pixel blocks: `x0 = max(d.x0[sp] & ~(HD_SPAN-1), chord_x0[b])`, `x1 = min(d.x1[sp] | (HD_SPAN-1), chord_x1[b])`; because 32-px rounding can make adjacent spans touch, merge `if (m && x0 <= xs1[m-1] + 1) xs1[m-1] = max(xs1[m-1], x1)`. `HD_BURST 64` bytes and `HD_SPAN 32` pixels are defined in `ports/s3_lcd4b/halo_lcd4b.h:53–54`; required by the GDMA burst writes to PSRAM (`halo_lcd4b_display.cpp:11–12`, `halo_lcd4b.h:49–56`).
   - For HiBy there is no 64-byte PSRAM GDMA burst constraint; even/odd rounding (or no rounding) is sufficient because the destination fb is 32 bpp and written by CPU. Keeping the web even/odd rule costs ≤1 px per side and matches the preview engine. `HD_SPAN` is LCD-4B-specific and should not be copied. **[inferred/proposal]**
3. **Clean bands are skipped** **[observed]**: `if (!m) continue;` (`halo_s3_frame.h:383`); web naturally executes zero span iterations when `d.n == 0` (`halo_web.cpp:167`).
4. **Band geometry** **[observed]**: `y = b * HALO_ROWS`, `rows = min(HALO_ROWS, HALO_H - y)` (`halo_s3_frame.h:389`, `halo_web.cpp:170`). LCD-4B examples are 16-row bands; round 466-high watch has a 2-row last band (`b=29`, `y=464`, `rows=2`). For R3 Pro 480 high, all 30 bands are 16 rows.
5. **Spans within one band are drawn/sent in ascending `x0` order**, left-to-right, each independently (`halo_spans.h:54`; `halo_web.cpp:166–167`; `halo_s3_frame.h:350,391`). **[observed]**

### 3.1 Round-screen chords vs rectangular board

- `chords()` on board (`halo_s3_frame.h:29–45`) and web (`halo_web.cpp:70–84`) **[observed]**:
  - If `HALO_ROUND` is *not* defined: `chord_x0[b]=0`, `chord_x1[b]=HALO_W-1` for every band; all damage keeps full width at the chord clip step.
  - If `HALO_ROUND` is defined: each band's circle chord is computed from the band's y range, with `half = sqrt(R² - dy²) + 2`, `x0 = max(0, c-half) & ~1`, `x1 = min(W-1, c+half) | 1`. Also clears `dmg[b].n = 0`.
- Both paths reset `dmg[b].n = 0` during `chords()`. **[observed]**
- R3 Pro is a rectangle: do **not** define `HALO_ROUND`; chord clip is a no-op over `0..359`. **[inferred from `docs/halo-port/SWARM-BRIEF-2.md:11` and `Halo.h`/`firmware` layouts]**

---

## 4. Exact frame sequences

### 4.1 Web engine — `studio/engine/halo_web.cpp`

Initialisation (`halo_begin`, lines 386–434) **[observed]**:
- stores `cfg`, `m_update`, `m_draw`; sets `brightness = cfg.brightness` (390); seeds `x5`/`x6` 565→8-bit lookup tables (391–392); sets `rgba` alpha=255 / black panel (393); `chords()` (394); `hu_begin()` (395); registers `pause/resume/step/slow/bright/boot/palm/pwr/shake/redraw/help` (396–429); `halo_damage_all()` (430); `m_started=true` (431).

Per display refresh — `web_frame(now_ms, ticks)` (lines 458–482) **[observed]**:
1. `page_us = now_ms * 1000`; return 0 if not started (459–460).
2. `ticks = constrain(ticks, 1, 4)` (461).
3. Generate repeated touch samples while pointer held still (465–466) — touch model, work item 5.
4. `hf_finger_t = page_us - 8000` (468) — **set before update**.
5. `frame_new = !vt_paused || vt_steps > 0`; paused step decrements `vt_steps`; `dt = vt_paused ? 1/60 : ticks/60` (470–472).
6. If `frame_new`: `m_clock += dt*1e6` (474); `wake_check()` (475); `halo_subpixel = false` (476); `m_update(vt_paused ? dt : dt*slowmo)` (477).
7. `render()` (479).
8. `loop()` (480); return `last_bands` (481) — page repaints only if non-zero.

`render()` (lines 159–180) **[observed]**:
1. `bands = shade() ? 1 : 0`, `pixels = 0` (160). `shade()` (lines 131–143) detects brightness/display-on change, recomputes the whole page `rgba` from the persistent `panel[]` (lines 138–141), and returns true; if true the web dirty rect is set to the full screen (161), else dirty rect is initialised inverted/empty (162). This whole-screen `rgba` refresh is a **browser preview brightness simulation**; the panel memory (`panel[]`) is not redrawn, and only damaged spans are still drawn below.
2. For `b = 0 .. HALO_BANDS-1`:
   - `HaloSpans d = dmg[b]; dmg[b].n = 0; halo_spans_sort(d);` (164–166).
   - For each span `sp = 0 .. d.n-1`:
     - round/clip: `x0 = max(d.x0[sp] & ~1, chord_x0[b])`, `x1 = min(d.x1[sp] | 1, chord_x1[b])`; skip if `x0 > x1` (168–169).
     - `y = b * HALO_ROWS`, `rows = min(HALO_ROWS, HALO_H - y)` (170).
     - `hb = { band_buf, y, rows, x0, x1, 0, HALO_W }` (171) — full-width scratch buffer, `bx=0`, `w=HALO_W`.
     - Clear black: for each row `r`, `memset(band_buf + r*HALO_W + x0, 0, (x1-x0+1)*2)` (172).
     - `m_draw()` (173) — sketch `draw()`.
     - `band_out(y, rows, x0, x1)` (174).
     - `bands++`, `pixels += (x1-x0+1)*rows` (175); union dirty rect `[x0,y,x1,y+rows-1]` (176).
3. `last_bands = bands; last_px = pixels` (179).

`band_out()` (lines 145–157) **[observed]**:
- For `r = 0..rows-1`, source row `band_buf + r*HALO_W`, destination persistent `panel + (y+r)*HALO_W`, and page `rgba` at `((y+r)*HALO_W + x0)*4`.
- For `x = x0..x1`: `c = src[x]`; `dst[x] = c` (565 into persistent panel memory); decode `v = HALO_PX(c)` into 8-bit RGB via `lv5[v>>11]`, `lv6[(v>>5)&63]`, `lv5[v&31]`, alpha 255 (150–155).
- Only `[y..y+rows) × [x0..x1]` is written; rest of `panel[]` is unchanged.

### 4.2 ESP32-S3-Touch-LCD-4B engine — `ports/s3_lcd4b/halo_lcd4b_frame.cpp` + shared `halo_s3_frame.h` + display

`halo_lcd4b_frame.cpp`:
- Top comment lines 1–19 **[observed]** summarises the two-task flow: frame task waits for a pass ("TE"), turns last update's changes into damaged bands, draws each band (split across helper core for wide bands), waits until the pass has read those rows, queues into copy queue without waiting; waits until all in; then calls `update(dt)` for the next frame; nothing changed ⇒ next frame not drawn at all. "Always behind, never ahead… A frame is shown a pass after it is drawn." Spans are whole `HD_SPAN` blocks because DMA writes PSRAM in `HD_BURST` blocks.
- Lines 30–31 **[observed]**: defines `HF_FRAME_BUFFER` then includes `../esp32_common/halo_s3_frame.h` (the actual engine).
- `halo_begin` lines 60–64 **[observed]**: `hf_begin_display(update, draw, c)` → `pinMode(BOOT)` → `hf_begin_tasks()`.
- `halo_loop` lines 66–70 **[observed]**: `hc_loop(); hf_report(); delay(5);`.

Shared ESP32 engine (`ports/esp32_common/halo_s3_frame.h`):
- Begin/tasks (`hf_begin_display` 671–681, `hf_begin_tasks` 683–706) **[observed]**:
  - stores `cfg/m_update/m_draw`; `hc_begin`; `hd_begin(cfg.bus_hz, cfg.buffers, cfg.brightness)`; optional `ht_begin()` touch; then `hc_boot_done()`, `hu_begin()`, semaphores, trace names, commands (`shot`, `bench`, `rec`, common commands), optional helper task on core 0 if `cfg.two_cores`, and `frame_task` on core 1.
  - On LCD-4B `hd_begin` allocates a persistent PSRAM framebuffer `fb` of `FB_BYTES = HALO_W*HALO_H*2` (`halo_lcd4b_display.cpp:48, 528`), starts the RGB stream in no-fb mode with two 16-row bounce buffers filled by a GDMA pair from `fb` (`halo_lcd4b_display.cpp:1–20, 232–243, 458–488`), and allocates `nbufs` (constrained 2..4, line 543) scratch band buffers of `MAX_PX = HALO_ROWS*HALO_W` uint16 (`halo_lcd4b_display.cpp:36, 37, 544–552`).
- **"TE" on LCD-4B** is a pass's start over `fb`: in `on_bounce_empty` when `pos_px == 0` (`halo_lcd4b_display.cpp:283–294`) it increments `te_count`, records `te_rise`, resets `read_rows`, notifies `te_waiter`. `hd_read(pass, rows)` is true when the pass changed or the fills have read at least `rows` rows (`halo_lcd4b_display.cpp:328–330`); `hd_wait_te`/snapshot/period readers are in `ports/esp32_common/halo_te.h`. **[observed]**
- `frame_task` initialisation (`halo_s3_frame.h:308–334`) **[observed]**: `chords()`; `halo_damage_all()`; `halo_subpixel = false`; initial `m_update(1.0f/60)` (line 319); `plan_te = hd_te_count()+1`; `plan_chase = true` for `HF_FRAME_BUFFER` (always behind the pass, line 327).
- Per loop iteration (`halo_s3_frame.h:335–588`):
  1. `hd_wait_te(plan_te, 50)` (337); read `te = hd_te_count()`; tick stats; apply pending brightness/power requests (`bright_req`→`hd_set_brightness`, `power_req`→`hd_set_power`, 342–343).
  2. Snapshot damage into `fd[HALO_BANDS]`, clear live `dmg[b].n` under `dmg_mux`, sort each `fd[b]` (345–350).
  3. Compute `rec_cur` for recording; compute per-band clipped/rounded spans (`xs0/xs1`; on `HF_FRAME_BUFFER` round to `HD_SPAN` and merge touching, 367–383).
  4. `for b = 0..HALO_BANDS-1`: skip if `m == 0` (clean band, 383); `y = b*16`, `rows = min(16, HALO_H-y)` (389); for each span `sp` (391–462):
     - **Pair of narrow spans** (`cfg.two_cores && w<160 && next span also <160 && hd_buffers>=2`, 396): get two buffers `hd_buffer2`, give right span to helper on core 0, set own `hb={buf,y,rows,x0,x1,x0,w}`, `clear_part()`, `m_draw()`, wait helper; on `HF_FRAME_BUFFER` `read_wait(te, y+rows)` (414) so this pass has read the rows; then `hd_send(x0,y,w,rows)` and `hd_send(x2,y,w2,rows)` (418–419); count 2 segments; skip next span.
     - **Wide span** (`cfg.two_cores && w>=160`, 425–446): split boundary `sx` (adaptive, stored in `split[b]`); helper draws right half in the same buffer, own side draws left half; wait helper; adjust split for subsequent frames.
     - **Otherwise single span** (447–453): `buf = hd_buffer()`; `hb={buf,y,rows,x0,x1,x0,w}`; `clear_part()`; `m_draw()`.
     - Then `read_wait(te, y+rows)` (**always behind** on LCD-4B, 456); `hd_send(x0,y,w,rows)` (460); count segment.
     - `band_cost[b]` exponentially smoothed with measured band draw time (463) — used only for frame pacing decisions on non-framebuffer boards.
  5. Helper task (`helper_task`, 169–181) for the other half: on `half_go`, sets its own thread-local `hb` from the shared `job_*` fields, calls `clear_part()`, `m_draw()`, optional `rec_band`, then gives `half_done`. It shares the same `m_draw` function pointer and only differs in `hb`. **[observed]**
  6. `clear_part()` (`halo_s3_frame.h:163–167`): for each row `r`, `memset(hb.buf + r*hb.w + (hb.x0-hb.bx), 0, (hb.x1-hb.x0+1)*2)` — clears the task's slice to black before every `m_draw()`, accounting cycles to `hp_cyc[core][HP_CLEAR]` when `hp_on`. **[observed]**
  7. After all bands, if any were drawn: `hd_wait_idle()` (469) waits for all queued `wm` copies into `fb`; update stats; `last_show = te + chase` (479). On non-fb boards, frame-pacing mode (ahead/behind) is chosen from `fits_ahead`; LCD-4B forces behind (`plan_chase=true`, `chase=true`, 327, 356). **[observed]**
  8. Record `'E'` if recording; `hp_frame_end()` (507) — the engine's sleep hook runs once the frame is on screen. **[observed]**
  9. Plan next frame (509–541): take TE snapshot; `plan_te = te_now != te ? te_now : te_now + 1`; avoid two frames in one pass (`plan_te + plan_chase > last_show` guard, 518); `plan_show = plan_te + plan_chase`; compute animation time `show_t` from TE period/blank (522), finger timestamp `hf_finger_t = show_t - (lead_avg + 8000)` (527), `dt = constrain((show_t - show_prev)/1e6, 0.001, 0.1)` (529); frame-new/paused/slow logic (530–532); if `frame_new`: `m_clock += dt*1e6`, `frame_clock=...`, `halo_subpixel=false`, **`m_update(...)` at the END of the loop iteration** (533–541) — its damage is consumed by the next iteration.
  10. `shot` snapshot, `bench`, periodic report, trace pump (565–587). **[observed]**
- Presentation into persistent `fb` (`halo_lcd4b_display.cpp`) **[observed]**:
  - `hd_buffer` (379–388) returns a free scratch band buffer from `bufs[next_buf]` (blocking on counting `free_sem` if all queued).
  - `hd_send(x0,y,w,rows)` (398–412) enqueues `WJob{tile=bufs[next_buf], y, x0, w, rows}` into the `wq[8]` queue; if the writer was idle starts `wm_start`.
  - `wm_start` (355–362) builds one GDMA descriptor per row: source `j.tile + r*j.w`, destination `fb + (j.y+r)*HALO_W + j.x0`, length `j.w*2`; launches the `wm` GDMA copy. `wm_eof` (364–373) advances `wq_tail`, starts the next job, and returns the buffer to `free_sem`.
  - Thus only the damaged span rectangle is copied into the persistent `fb`; all other pixels stay as previously written. `hd_wait_idle` (414–417) drains the queue before the frame is considered complete.
  - On LCD-4B, the panel continuously scans `fb` via the bounce fills; a band is written only after the current pass has read those rows (`read_wait`, `halo_s3_frame.h:292–303`, `hd_read` at display 328–330), so the next full pass shows the whole frame with no tear and the frame appears one pass later (comments `halo_lcd4b_frame.cpp:16–18`, `halo_s3_frame.h:292–296`). **[observed]**

### 4.3 Differences between web and board, and what is normative

| Aspect | Web (`halo_web.cpp`) | LCD-4B board (`halo_lcd4b_frame.cpp` → `halo_s3_frame.h`) | Normative for a port |
|---|---|---|---|
| Band height | `HALO_ROWS=16` | `HALO_ROWS=16` | 16 rows, `bands=ceil(H/HALO_ROWS)` |
| Spans per band | `HALO_SPANS=4`, gap 48, sort left→right | same | same, unless build overrides `-DHALO_SPANS` |
| Span rounding | even/odd (`&~1`, `\|1`) | `HD_SPAN=32` blocks on LCD-4B; even/odd on other ESP32 | even/odd is sufficient for R3 Pro; 32-px blocks are LCD-4B DMA-specific |
| Draw buffer | one full-width `band_buf`, `bx=0,w=W` | ring of packed/segment buffers, `bx`/`w` vary; wide bands shared by 2 cores | support general `hb` (`buf,y,rows,x0,x1,bx,w`) + `halo_row`; do not assume `bx==0` or `w==span width` inside draw code |
| Clear | `memset` span region to 0 before `m_draw` | `clear_part()` same, `HP_CLEAR` timing | clear black before every draw |
| Draw calls | once per span, sequentially | once per span, plus once per half/split (concurrent on 2 cores) | `draw()` must be pure, clipped, re-entrant |
| Output | `band_out` copies 565 into persistent `panel[]` + converts for page | `hd_send` GDMA copies span rows into persistent PSRAM `fb` | copy span rectangle into persistent full-screen image; leave rest untouched |
| Frame timing | page calls `web_frame(now_ms,ticks)` at ≤60 Hz; `ticks` multiples of 1/60 | frame task per panel pass/TE; always behind pass; `dt` from show-time delta (0.001..0.1 s) | one render/update iteration per presentation opportunity; no fixed 60 Hz assumption |
| Order in iteration | `update` then `render` in same call | `render`/send then `update` at end of iteration | either works if damage is consumed next frame; see §8 for timing semantics |
| Clean frame | `render()` loops bands, draws nothing, returns 0; `update` still ran | `bands=0`, no draw/send/wait; still plans and runs `update` | **no draw, no band_out/present on clean frame** |
| Two cores | no (`two_cores` ignored; comment line 15) | optional (`cfg.two_cores`); splits wide bands/paired narrow spans | optional; R3 Pro is single-core MIPS → set `two_cores=false` or equivalent once model validated |
| Brightness/display on | simulated in `shade()` on page canvas; full dirty rect for page only | `bright_req`/`power_req` applied between frames via `hd_set_brightness`/`hd_set_power`; LCD-4B only changes backlight, panel keeps scanning | handle out-of-band between frames; do not inject fake damage into `dmg[]` |

All entries **[observed]** except the "Normative for a port" column **[inferred/proposal]**.

---

## 5. `draw()` contract in detail

A port must set `hb` exactly like the reference engines before calling the sketch's `m_draw()`:

- [observed] `hb.buf` points at a writable buffer of `uint16_t` pixels in `HALO_PX` memory order; `hb.y` is the first screen row of the band; `hb.rows` is `min(HALO_ROWS, HALO_H - y)`; `hb.x0..hb.x1` are the inclusive screen columns this call must draw; `hb.bx` is the screen column of `buf[0]`; `hb.w` is the buffer stride in pixels. See web assignment `hb = {band_buf, y, rows, x0, x1, 0, HALO_W}` (`halo_web.cpp:171`) and board assignments `{buf, y, rows, x0, x1, x0, w}` (`halo_s3_frame.h:403, 435, 448`) and helper job (`halo_s3_frame.h:173, 401`).
- [observed] All pixels of the task slice are cleared to `0x0000` (black) before `m_draw` (`halo_web.cpp:172`, `clear_part` `halo_s3_frame.h:163–167`). `draw()` therefore must render the entire current visual content of that slice from scratch, not an incremental delta and not "only the changed item". An item removed from the scene is erased by the black clear plus drawing whatever remains.
- [observed] `draw()` must draw every shape that intersects the band slice, clipped to `hb.x0..hb.x1` and `hb.y..hb.y+hb.rows-1` (`Halo.h:197–199` `halo_hits`; `halo_draw.cpp:7` rule; `halo_draw.cpp:128–130` rect clip example). Shapes outside report not-hit and return.
- [observed] `draw()` may be called multiple times per frame with different `hb` (multiple damaged bands and multiple spans per band; on 2-core boards, simultaneously from two cores with thread-local `hb`). It must not keep mutable static state, must not call `halo_damage`/change scene state, must not write outside its `hb` slice, and must treat shared scene data as read-only. (The web comment at `halo_web.cpp:7–8` says "for every band of 16 rows with damage: black background of the damaged columns, then draw()" and `halo_lcd4b_frame.cpp:6–10` shows both cores running `m_draw` on their part.) **[observed design intent; re-entrancy is inferred]**
- [observed] `halo_subpixel` is reset to `false` before each `m_update` (web `halo_web.cpp:476`, board `halo_s3_frame.h:536`); whoever needs subpixel text sets it in update, and it applies to the whole frame (`Halo.h:343–346`). Not per-band.
- [observed] `hf_finger_t` is set before `m_update` to the touch timestamp the frame should use (web `halo_web.cpp:468`, board `halo_s3_frame.h:527`). `halo_touch_samples()` returns newest-first samples (`Halo.h:356–361`; web implementation `halo_web.cpp:193–197`); touch handling itself is work item 5.

Buffer layout examples:
- Web: `band_buf[HALO_ROWS * HALO_W]` full width; `hb = {band_buf, y, rows, x0, x1, 0, HALO_W}`. `halo_row(y)` = `band_buf + (y - hb.y)*HALO_W`; drawing at screen x writes `band_buf[(y - hb.y)*HALO_W + x]`.
- LCD-4B single span: buffer holds only `w = x1-x0+1` columns; `hb = {buf, y, rows, x0, x1, x0, w}`. `halo_row(hb.y)` = `buf - x0`; screen x maps to `buf[x - x0]`, i.e. `buf[x - hb.bx]`.
- LCD-4B wide split: both cores share `buf` of width `w = x1-x0+1` with `bx=x0`, `w`; left core draws `hb.x0..sx-1`, right core draws `sx..x1`; each `halo_row(y)` accounts for `bx`/`w` so their writes are disjoint columns in the same packed buffer.
- A port may choose full-width band scratch buffer (web style, simple) or packed span buffer (board style, less internal memory). Either is correct **iff** `hb.bx`/`hb.w` match the allocation and every draw primitive uses `halo_row()` (`Halo.h:194–196`) rather than assuming `buf` is screen-wide. For HiBy with a persistent full-width 565 shadow or direct span conversion, a packed per-span buffer of up to `HALO_ROWS*HALO_W` pixels is sufficient; `clear_part` only touches the active span width. **[proposal]**

---

## 6. Output contract (`band_out` / `hd_send`) and persistent screen memory

The two reference implementations both maintain a persistent full-screen image that survives across frames and is updated **only inside the damaged span rectangles**:

- **Web** (`halo_web.cpp:115–122`): `static uint16_t panel[HALO_W * HALO_H]` is "the panel's memory, in the display's byte order"; `static uint8_t rgba[...]` is the page canvas equivalent; `band_buf[HALO_ROWS * HALO_W]` is scratch. `band_out(y,rows,x0,x1)` (`halo_web.cpp:145–157`) copies `band_buf[r*HALO_W + x]` → `panel[(y+r)*HALO_W + x]` and writes the decoded RGBA for the page at the same coordinates, for `x=x0..x1`, `r=0..rows-1`. No other `panel` pixels change. `panel[]` is exposed to the page through `web_panel` (`halo_web.cpp:521–523`); the page's changed area is the union dirty rect computed in `render()` (`halo_web.cpp:176`, exposed via `web_dirty`, lines 518–520).
- **LCD-4B** (`halo_lcd4b_display.cpp`): `fb` is the persistent PSRAM frame buffer of `HALO_W*HALO_H*2` bytes (lines 48, 528); scratch band buffers `bufs[i]` of `MAX_PX = HALO_ROWS*HALO_W` pixels are recycled (`lines 36–37, 540–552`). `hd_send(x0,y,w,rows)` records a job; `wm_start` copies each row `r` from `tile + r*w` to `fb + (y+r)*HALO_W + x0`, `w*2` bytes (lines 355–362). The whole frame is complete in `fb` only after `hd_wait_idle()` (frame task line 469; display lines 414–417). The RGB panel scans `fb` continuously, with bounce buffers filling 16-row chunks (lines 1–20, 232–243); `read_wait(pass, y+rows)` delays the write until the current pass has already read those rows, so the next pass displays the whole frame (frame task lines 292–303, 456; display `hd_read` lines 328–330).
- **Invariant [observed]:** pure `band_out` writes exactly `rows × (x1-x0+1)` pixels into the persistent image at `(x0,y)`; all other pixels remain from previous frames. The frame is not "presented" until every output of the frame has been written (`hd_wait_idle` on board; page repaint/dirty rect on web). On a clean frame no output happens at all; the panel maintains its existing image (measured fact: panel holds GRAM while idle, `docs/design/MEASURED-DISPLAY.md:24`).
- **Ordering [observed]:** all spans within a band are sent in ascending `x0` order; bands are visited in ascending `b` (top to bottom); within a span rows are copied top to bottom (`band_out` loops r, wm descriptor per row r ascending). A port can keep this order for deterministic dumps/tests even if the hardware does not require it.
- **Brightness / display-on [observed]:** handled separately from band damage.
  - Board: `halo_brightness(level)` and `halo_display_on(on)` only set `bright_req` / `power_req` (`halo_frame_common.h:49–58`, `disp_on` line 50, `halo_display_is_on()` lines 60–62). `frame_task` applies them between frames: `hd_set_brightness(bright_req)` / `hd_set_power(power_req)` (`halo_s3_frame.h:342–343`). LCD-4B's `hd_set_power` only turns the backlight PWM off/on; the panel continues showing the picture (comment `halo_lcd4b_display.cpp:431–433`).
  - Web: `halo_brightness` stores `brightness`, `halo_display_on` stores `disp_on` (`halo_web.cpp:252–260`); `shade()` compares `level = disp_on ? brightness : 0` with `shown_level` and rebuilds the page canvas from `panel[]` (`halo_web.cpp:128–143`). `render()` then forces the page dirty rect to full screen (`halo_web.cpp:160–162`) while still drawing only damaged spans into `panel[]`. This is a preview-only brightness effect; it is not sketch damage.
  - A HiBy port should apply brightness/display requests out-of-band between frames (e.g. sysfs backlight), never via `halo_damage`/fake spans, and never via the trap ioctl `SET_SLEEP 0x80044620` (`docs/design/RE-FINDINGS.md:13`). **[observed contract + proposal]**

---

## 7. Clean-frame skip — exact semantics

- **Definition [observed]:** a band is clean when `dmg[b].n == 0` (`halo_spans.h:18`; `halo_frame_common.h:16`; `halo_web.cpp:52`). A frame is clean when every band is clean after update.
- **Web [observed]:** `render()` still loops all bands (`halo_web.cpp:163`), but `d.n == 0` means the span loop executes zero times, so `m_draw()` is not called, `band_out()` is not called, `dirty` remains inverted/empty (`1<<20..-1` unless `shade()` changed), `last_bands == 0`, and `web_frame` returns 0 (`halo_web.cpp:458–482`). The JS page "need not repaint" when return is 0 (comment line 457). `update()` still ran for that frame if `frame_new` (lines 470–478), so time advances and animations can produce damage later; `loop()` still runs each call (line 480).
- **Board [observed]:** after copying damage, every band with `m == 0` hits `continue` (`halo_s3_frame.h:383`). If all are clean: `bands == 0`; no `hd_buffer()`, no `clear_part()`, no `m_draw()`, no `read_wait()`, no `hd_send()`, no `hd_wait_idle()` (guarded by `if (bands)` line 467); stats `drawn` not incremented; on LCD-4B (`HF_FRAME_BUFFER`) no PSRAM write and no GDMA band write; panel continues reading previous `fb`. `frame_task` still waits for TE, processes bright/power requests, exchanges damage lists, plans the next frame, and runs `m_update` if `frame_new` (`halo_s3_frame.h:337–343, 509–541`), so it wakes on each TE even when idle (though nothing is drawn or sent). `hp_frame_end()` still runs (line 507). `halo_heavy()` sets `heavy_req=4`, which is decremented on clean frames (`halo_s3_frame.h:466, 666–668`), only affecting pacing on non-framebuffer boards.
- **Scheduling relation [observed]:** `update()` always runs once per frame opportunity regardless of whether the previous frame had damage (subject only to `vt_paused`/`vt_steps`). Thus a clean frame is **not** a skipped update; it is a skipped *draw + output*. Damage added by the update after a clean render will make the next frame non-clean.
- **HiBy consequence [proposal]:** when there is no damage (and no display/brightness change) do **not** call `GET_EMPTY_BUF`/`START_DMA` for that iteration; the panel holds its GRAM (measured `te_idle_hz ≈0.2`, `docs/design/MEASURED-DISPLAY.md:15, 24`). Still run `update(dt)` on the app's frame cadence (e.g. timer/tick or blocking present of a previous frame) so state/animation advances. Avoid busy-spinning at 60 Hz doing updates with no presents if battery matters; choose cadence explicitly (open question §11).

---

## 8. Clock, `update(dt)`, and ordering

- **Animation clock** is *not* wall-clock in either engine; it advances by frame deltas:
  - Board common (`halo_frame_common.h:36–46`): `static uint64_t m_clock;`; `halo_us() = (uint32_t)m_clock`; `halo_ms() = m_clock/1000`.
  - Web (`halo_web.cpp:102–113`): `m_clock` starts at `1000000` ("as on the board: starts a little after 0"); `halo_us`/`halo_ms` derived as above. `halo_web` `web_frame` adds `dt*1e6` to `m_clock` before update (`halo_web.cpp:473–477`).
  - Board `frame_task` computes `dt` from planned show times of consecutive frames: `dt = constrain((show_t - show_prev)/1e6f, 0.001f, 0.1f)` (`halo_s3_frame.h:521–529`); virtualization: `frame_new = !vt_paused || vt_steps > 0`; paused/fixed forces `dt = 1/60`; `m_clock += dt*1e6` before `m_update`; `slowmo` scales `dt` passed to update when not paused/fixed (`halo_s3_frame.h:530–541`). `vt_fixed` is set by command `clock fixed` (`halo_frame_common.h:90`); `pause/resume/step/slow` common commands lines 87–91. **[observed]**
- **Ordering [observed]:**
  - Web: `m_update(...)` (line 477) → `render()` (line 479) → `loop()` (line 480). So damage raised by that `update` is rendered in the same `web_frame` call. Initial state: `halo_begin` calls `halo_damage_all()` (line 430); first `web_frame` calls `m_update` then renders.
  - Board: `frame_task` calls initial `m_update(1/60)` at startup (`halo_s3_frame.h:319`), then each loop iteration **renders** the damage snapshot (`337–464`), **presents** (`465–507`), and at the end calls **`m_update`** for the next frame (`533–541`). So damage raised by the update at the end of iteration k is rendered at iteration k+1. Initial damage from `halo_damage_all()` is rendered in iteration 0 together with damage from the initial `m_update(1/60)`.
  - **Same causal model:** `update` computes next state and calls `halo_damage`; the frame engine later consumes the accumulated damage to draw/present. A port may implement either loop shape, but must not render twice from the same damage (damage lists are cleared once before drawing) and must run exactly one update per frame opportunity (subject to pause/step).
- **Finger timestamp [observed]:** `hf_finger_t` is set **before** `m_update` so the finger sampled at that time drives the frame (web `page_us - 8000` at `halo_web.cpp:468`; board `show_t - (lead_avg + 8000)` at `halo_s3_frame.h:524–527`, where `show_t` is the projected time the frame will be shown and `lead_avg` is the smoothed compute→show lead). The frame engine sets it; the port only needs to implement `halo_touch_samples` and the clock (`Halo.h:355–361`; `halo_internal.h:15–17`; `ports/README.md:35–41`).
- **`halo_heavy()` [observed]:** web no-op (`halo_web.cpp:100`, comment "frame pacing against the display scan — the browser has its own"); board sets `heavy_req=4` so the next damaged frame runs behind the scan (`halo_s3_frame.h:222–224, 666–668`), used by body UI code/nav in heavy motion (`Halo.h:178–184`). A HiBy port can implement as a no-op (web parity) or as a pacing hint; it must exist as a symbol because shared half calls it (`ports/README.md:35–38`).
- **`halo_subpixel` [observed]:** reset every frame before update in both engines (`halo_web.cpp:476`, `halo_s3_frame.h:536`); set during update; applies to whole frame (`Halo.h:343–346`).

---

## 9. Normative sequence a port must reproduce

Numbered contract distilled from §4–§7 (all items [observed] from the two reference engines unless marked [proposal]):

1. **Board constants:** `HALO_ROWS=16`, `HALO_BANDS=ceil(HALO_H/16)=30` for 360×480; rectangle chord (`chord_x0=0`, `chord_x1=359`) or equivalent no round clipping; `HALO_SPANS=4`, `HALO_SPAN_GAP=48`; `HALO_PX` consistent with draw primitives.
2. **Init:** `chords()`; `hu_begin()`; register commands (at least `pause/resume/step/slow/bright/boot/redraw/help` parity; port-specific extras allowed); seed `halo_damage_all()`; start with a full black persistent image.
3. **Per frame opportunity (one update per frame, one render pass per damage snapshot):**
   - (board order) wait/pace to presentation slot; apply pending brightness/power requests between frames; snapshot `dmg[]` into local `fd[]` and zero live `dmg[]`; sort each band's spans; (web order: update then render; either way consume damage exactly once).
   - for each band `b` in `0..HALO_BANDS-1`:
     - take `fd[b]` spans, round/clip to chord (even/odd x rounding is sufficient for HiBy), skip empty.
     - `y = b*16`, `rows = min(16, H-y)`.
     - for each span `sp` ascending: set `hb = {buf, y, rows, x0, x1, bx, w}` (with `halo_row` convention); clear pixels `y..y+rows-1`, `x0..x1` to black; call `m_draw()` once; output that span’s rows×cols into persistent screen image via `band_out` equivalent; accumulate stats/dirty if needed.
   - if no band produced a span: **skip draw and skip present entirely**; no `GET`/`START_DMA`; panel keeps prior image.
   - after all spans drawn: complete output (board `hd_wait_idle`; HiBy eventually one START_DMA per non-empty frame; see §10) before considering frame shown.
   - advance animation clock / set `halo_subpixel=false` / set `hf_finger_t` / call `update(dt)` for the NEXT frame (board order; or at start of next call in web order). Handle `vt_paused`/`vt_steps`/`vt_fixed`/`slowmo` semantics.
   - handle sleep hook (`hp_frame_end` equivalent) after present; report/trace/log as desired; handle `shot`/`rec`/`bench` debug hooks if implemented (optional for HiBy).
4. **`draw()` must only read scene state and write inside `hb`; `band_out` must write only the span rectangle into persistent screen memory.**

---

## 10. Mapping to the HiBy R3 Pro display (proposal, unbuilt)

Inputs from measured/static design docs (read-only, not re-verified here):
- fb: 360×480, 32 bpp XRGB8888, stride 1440, two kernel buffers (`docs/design/MEASURED-DISPLAY.md:8`; `docs/design/RE-FINDINGS.md:7`).
- Present protocol: `GET_EMPTY_BUF 0x80044660` → render → `START_DMA 0x80044661`, with signals blocked between GET and START; panel link is RGB565; never call `SET_SLEEP 0x80044620` (**trap**); `GET_EMPTY_BUF` blocks ~1/40 s with single-in-flight present; measured `fps_partial ≈ 40.5`, `fps_fullscreen ≈ 11.2` because uncached fb copy is ~8 MB/s and full copy ~86 ms (`MEASURED-DISPLAY.md:9–23`; `RE-FINDINGS.md:9–22`; `SWARM-BRIEF-2.md:11`).
- Orientation: logical display is 180° rotated relative to fb/touch; prior backend kept an fb-oriented shadow with mapping `FB(x,y) = (SH-1-y)*stride/4 + (SW-1-x)` and pending damage per kernel buffer index (`docs/design/ARCHITECTURE.md:12, 64, 70–71`). Touch is flipped in stock userspace (`p33-touch-input`: x'=360-x, y'=480-y), so logical Halo coordinates and fb coordinates differ by 180°.

Consequences for this render model:

1. **Keep all Halo coordinates logical 360×480.** Damage rects, band indices, spans, `hb`, and `halo_draw` operate in logical space. Do not pre-rotate damage; rotation is a pure output transform in `band_out`. **[proposal]**
2. **`band_out` on HiBy does:** for each row `r = 0..rows-1`, decode source row pixels from `HALO_PX` into `(R,G,B)` (or keep logical 565), convert to the kernel fb's 32 bpp pixel packing, and write logical `(x, y+r)` to fb-oriented destination `(W-1-x, H-1-(y+r))` (i.e. reversed row order and reversed column order; verify exact 32-bit byte layout/packing against the existing fb/emu backend or `fbtest` source before coding — owned by item 11). Only the `rows × (x1-x0+1)` span is written. **[proposal; exact rotation/formula cited]**
3. **Persistent image:** mirror the web `panel[]`/board `fb` invariant with a persistent shadow in fb orientation (or directly update mapped kernel fb buffers if GET is proven to return one index only). Because the kernel exposes two buffers and GET returns lowest free (measured always index 0 with one-in-flight), the safe design is the ARCHITECTURE pattern: persistent shadow + per-kernel-buffer-index pending-damage rect list; `band_out` writes shadow and unions the rotated span rect into pending for the current/target buffer; before `START_DMA` copy only pending rects from shadow into the kernel fb buffer chosen by GET, then clear that buffer's pending list. This preserves the "only changed spans copied" property (~40 fps partial) and remains correct if GET ever returns index 1. **[proposal based on ARCHITECTURE.md:64–71 and MEASURED-DISPLAY.md:16]**
4. **One present per frame, not per band:** accumulate all damaged bands/spans of the frame, then if at least one span was drawn (or display/brightness state needs applying? — brightness is separate sysfs/backlight, not a fb present), do exactly one `GET_EMPTY_BUF` → copy pending regions into returned kernel buffer → `START_DMA`, with signals blocked between GET and START and an alarm/timeout guard for the leaked-index hazard (`RE-FINDINGS.md:22`). Clean frame ⇒ no GET/START. **[proposal]**
5. **Frame pacing / `dt`:** HiBy's presentation cadence is the blocking GET (~40 Hz ceiling, 25 ms partial; TE does not free-run, `MEASURED-DISPLAY.md:9–16`). Derive `dt` for `update()` from actual presented frame timestamps (or fixed 1/60 tick for simplicity during validation); do not assume 60 Hz. Use the measured `fps_partial` pattern: keep each frame's damage small (spans/bands), avoid full-screen animations (11 fps). **[proposal]**
6. **Two cores/splits:** not needed; single-threaded like web (`halo_web.cpp:15`). `draw()` need not be thread-safe for concurrent calls if port calls it single-threaded, but still make it pure/clipped. Keep `HaloSpans` default 4 (web parity) or evaluate `HALO_SPANS=1` for fewer draw calls at cost of wider copies; measure on device later, static choice now: use default 4. **[proposal]**
7. **Span alignment/HD_SPAN:** HiBy destination write is CPU memcpy/convert to 32 bpp; no `HD_SPAN=32` requirement. Even/odd rounding from web is harmless and keeps parity with preview; it can be omitted if the conversion loop handles arbitrary x0..x1. **[proposal]**
8. **Brightness/display on:** apply `bright_req`/`power_req` between frames (sysfs backlight/other via port contract item 6/11); do not inject fake damage; do not call `SET_SLEEP`. **[proposal]**
9. **`halo_heavy`:** safe no-op initially (web parity; no scan-chasing mechanism exposed to userspace). **[proposal]**
10. **Display off/idle:** with no damage and no animation, clean frame skip means zero presents; panel holds image (measured). Backlight/display-off handled separately. **[proposal]**

Pseudocode for a `halo_hiby_frame_once` loop is in the optional proposal note `~/hub/hiby-r3-pro/app/halo/proposal/halo-render-model/hiby-band-loop.md`.

---

## 11. Open questions / risks for implementation

1. **Ordering of update vs present and frame cadence** — Board does render→present→update; web does update→render. Both consume damage once. For HiBy, blocking `GET_EMPTY_BUF` inside present vs starting next update after `START_DMA` affects latency/CPU; decide with device timing (item 11). Static model does not require one over the other as long as damage is per-frame. **[open]**
2. **Kernel double-buffer index behavior** — measured `get_index_hist {0: all, 1: 0}` (single in-flight always 0), but the kernel API returns lowest free of two buffers (`RE-FINDINGS.md:11, 16`). If index 1 is ever returned, damage-only writes into that buffer would show stale pixels unless per-index pending rects/shadow are maintained (§10.3). Needs device confirmation or defensive design; static decision: maintain per-index pending lists. **[open]**
3. **Exact XRGB8888 memory layout and 180° mapping** — `docs/design/ARCHITECTURE.md:12,64,70–71` gives formulas for the prior backend; confirm against `fbtest.c`/existing `app/` backend. Full conversion belongs to item 2/11. **[open/owned elsewhere]**
4. **Draw call cost vs span count on single MIPS core** — `HALO_SPANS=4` can call `draw()` up to 4× per band (more when scattered changes), each call traverses the scene with clipping. The reference writes only spans to save bus bytes; on HiBy bus bytes are not the only cost (draw is CPU on a slower core than ESP32-S3 at 240 MHz). Measure `draw()` full-scene cost per span vs width; consider `HALO_SPANS=1` or scene-level item draw culling (item 3) if too expensive. Also measured full-screen copy 86 ms vs 25 ms present period means band copy size matters, but partial 40×40 is negligible (`MEASURED-DISPLAY.md:10–13`). **[open]**
5. **`dt` semantics** — Web `dt = ticks/60` (page clock); board derives from TE show times clamped 0.001..0.1 s. At HiBy ~25 ms present period `dt≈0.025`; springs/animations tuned on 60 Hz boards should remain frame-rate independent (`halo_spring_run` uses dt), but verify with device tests. **[open]**
6. **Which display-off mechanism** — web dims page to black; LCD-4B only turns backlight off and keeps panel scanning; HiBy must not call `SET_SLEEP` trap. Backlight sysfs/slcd command ownership is port contract item 6/11; render model only requires brightness/display requests not to cause fake damage. **[open/owned elsewhere]**
7. **`halo_heavy`** — no-op vs pacing hint; no scan-chasing path in userspace measured docs. **[open]**
8. **`R3 Pro` board constants (`HALO_PX`, `HALO_COMPACT`, touch mapping)** — owned by items 2/3/11; render model assumes `HALO_W 360`, `HALO_H 480`, not round. **[open/owned elsewhere]**

---

## 12. Source index (everything read for this report)

Read-only sources in `~/hub/PopkaStudio`:
- `lib/Halo/src/halo_board.h` (lines 1–32) — board picker, `HALO_ROWS/BANDS`, `HALO_HOT`, `HALO_CPU_MHZ`, `HALO_TLS`.
- `lib/Halo/src/halo_spans.h` (1–61) — `HaloSpans`, `HALO_SPANS`, `HALO_SPAN_GAP`, add/drop/sort.
- `lib/Halo/src/halo_internal.h` (1–23) — shared/port boundary, `hf_finger_t`, `HP_PARTS/HP_CLEAR`.
- `lib/Halo/src/Halo.h` (1–575; esp. 31–43, 96–120, 172–233, 235–257, 343–361, 390–415, 431–473) — config, damage API, `HaloBand`, `halo_row`, `halo_hits`, color/`HALO_PX`, `halo_span`, springs/easing, items.
- `lib/Halo/src/halo_draw.cpp` (1–40 + grep of `halo_hits`/`hb.`/`halo_row` at 128–130, 135, 176, 289, 774, 882, etc.) — draw clipping contract.
- `lib/Halo/src/ports/README.md` (1–59) — port contract and 13 shared-half symbols.
- `lib/Halo/src/ports/s3_lcd4b/board.h` (1–10) — `HALO_W/H/PX/COMPACT/SQUARE`.
- `lib/Halo/src/ports/s3_lcd4b/halo_lcd4b_frame.cpp` (1–72) — frame engine include, top flow comment, `halo_begin`, `halo_loop`, boot button.
- `lib/Halo/src/ports/s3_lcd4b/halo_lcd4b_display.cpp` (1–603; esp. 1–20, 36–49, 232–243, 283–306, 328–336, 343–417, 458–552) — persistent PSRAM fb, bounce fills/pass "TE", band buffer ring, GDMA band writes, `hd_send`, `hd_wait_idle`, backlight.
- `lib/Halo/src/ports/s3_lcd4b/halo_lcd4b.h` (1–82; esp. 45–75) — display API, `HD_BURST/HD_SPAN`, TE/read API.
- `lib/Halo/src/ports/esp32_common/halo_frame_common.h` (1–96) — `hb`, `hf_finger_t`, `dmg[]`, `halo_damage*`, clock, brightness/display requests, commands, profiler print.
- `lib/Halo/src/ports/esp32_common/halo_s3_frame.h` (1–723; esp. 27–45, 163–181, 217–304, 308–588, 666–706) — chords, clear/helper, pacing, frame task, TE wait, span rounding/merge, band loop, two-core split, read_wait, update ordering, begin/tasks.
- `lib/Halo/src/ports/esp32_common/halo_te.h` (1–41) — TE count/rise/period/blank, `hd_wait_te`.
- `lib/Halo/src/ports/s3_amoled175/halo_frame.cpp` (1–122) — round-watch frame comments on pacing/behind/ahead, boot button, `halo_begin`.
- `lib/Halo/src/ports/p4_lcd7/halo_p4_frame.cpp` (110–189) — another packed-tile band write/clear for cross-check.
- `studio/engine/halo_web.cpp` (1–543; esp. 1–20, 51–121, 124–180, 182–211, 386–443, 445–482) — full browser frame engine.

Repo docs read-only for mapping:
- `~/hub/hiby-r3-pro/docs/halo-port/SWARM-BRIEF-2.md`
- `~/hub/hiby-r3-pro/docs/design/RE-FINDINGS.md`
- `~/hub/hiby-r3-pro/docs/design/MEASURED-DISPLAY.md`
- `~/hub/hiby-r3-pro/docs/design/ARCHITECTURE.md` (lines 12, 64, 70–71, 76, 302 cited)
- `~/hub/hiby-r3-pro/docs/design/TEST-HARNESS.md` (lines 5, 70 cited for orientation context)
