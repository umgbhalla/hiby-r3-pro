# Halo UI items, springs, finger & touch→item hit-testing (work item 3)

Static analysis only. Source repo `~/hub/PopkaStudio` read-only; nothing built or run.
Paths below are relative to `~/hub/PopkaStudio` unless noted. Date: 2027-01-01.

## TL;DR for the HiBy port

- **Item kinds are `HI_TEXT … HI_PIXELS` (9 kinds)**, `lib/Halo/src/Halo.h:433`; **`HP_PARTS` is not an item enum** — it is the 11-slot render-profiler table (`halo_internal.h:20`, names in `ports/esp32_common/halo_frame_common.h:74`): indices 0..8 = item kinds, 9 = band clear, 10 = "rest of draw()".
- **HaloItem = retained/logical item + damage tracker.** App sets fields in `update`, calls `halo_item_commit(it)`; `commit` hashes visible state, dirties old and new bounding boxes via `halo_damage_f`, and skips work when unchanged. In `draw` the app calls `halo_item_draw(it)`; draw uses only the current band (`hb`) and clips to it. There is no per-item draw cache and no z-buffer: order of `halo_item_draw` calls is painter order.
- **There is NO generic touch→item hit-testing in Halo.** `HaloItem` has no tap callback, no hit box, no event routing. `bounds()` (`halo_ui.cpp:310`) is a **damage** AABB only, not a hit region. All hit-testing is app-side against the global `HaloFinger` (`halo_finger`) plus screen-coordinate geometry; shared helpers exist only for lists (`halo_list_hit(y)`) and app conventions (`up_pressed`, `up_in`, `up_hit`, armed-on-press / act-on-tap). Gesture ownership is a single pointer identity (`halo_finger_claim`).
- **Springs are fixed-step 60 Hz matrix steps**, not continuous-time: `halo_spring_run(..., dt)` runs `clamp(round(dt*60),1,6)` steps of a precomputed 1/60 s matrix (`halo_ui.cpp:7-29`). On the HiBy panel ceiling ~40.5 fps (`dt≈24.7 ms`) `dt*60≈1.48` rounds to **1 step** (16.7 ms simulated → springs ~33 % slow); just above 25 ms it rounds to **2 steps** (33.3 ms → ~33 % fast). Around this boundary, 1- vs 2-step jitter is likely. Unless the port quantizes/virtualizes `dt` to 1/60 multiples (like web) or otherwise reconciles springs with dt-based timers, animations drift. **Important open design issue.**
- **Finger pipeline:** port supplies timestamped touch samples newest-first (`halo_touch_samples`), Halo interpolates the finger to `hf_finger_t` (the moment the frame will be shown), computes velocity over the last 60 ms, and applies a "hold-release" de-jump filter (CST9217-motivated) before exposing `halo_finger` (`halo_ui.cpp:53-254`).
- **HiBy portability is small but concrete:** provide `xPortGetCoreID()`, `esp_cpu_get_cycle_count()`, `Serial.println` (only synthetic-finger error messages), the 13 port contract symbols from `ports/README.md`, `halo_touch_samples` with newest-first ring cleared on lift, and a consistent `halo_us()/halo_ms()` clock shared with touch sample `t_us`. Single-core: all `hp_cyc`/`item_clip` rows can use core 0. Details in §8.

---

## 1. Files and scope examined

| File | What it contributes |
|---|---|
| `lib/Halo/src/halo_ui.cpp` (648 lines) | All of work item 3: springs, cubic-bezier table, rubber, synthetic finger, hold filter, finger state, damage bounds, pixel-art per-cell damage, `halo_item_commit/draw`, clip, HP profiling hooks, `HaloPager`, `hu_begin`. |
| `lib/Halo/src/Halo.h` | Public contracts: `HaloTouchSample` 356, `HaloFinger` 369, springs 390-415, ease 419-429, `HaloItem` 432-473, `HaloPager` 476-491, `halo_view_commit` 605-608, `halo_heavy` 184, `HaloBand`/`halo_hits` 187-199. |
| `lib/Halo/src/halo_internal.h` | Only symbols halo_ui exports to ports/other core files: `hu_swallow_touch`, `hu_begin`, `hu_item_clip`, `hf_finger_t`, `HP_PARTS`/`hp_on`/`hp_cyc` (8-23). |
| `studio/engine/halo_web.cpp` | Browser reference port: band render loop 159-181, touch sample ring 185-227, `hf_finger_t = page_us - 8000` 468, `web_frame` 458-482, `web_touch` 486-495, `hu_begin()` 395. |
| `lib/Halo/src/ports/esp32_common/halo_frame_common.h` | Shared frame/port code: `hb`,`hf_finger_t` 8-9; damage 19-33; virtual clocks 35-46; profiler print 73-83; `prof` command 95. |
| `lib/Halo/src/ports/esp32_common/halo_touch_ring.h` | Hardware-side equivalent of web touch ring: newest-first history, clear on release (whole file, 43 lines). |
| `lib/Halo/src/ports/esp32_common/halo_s3_frame.h` / `ports/p4_lcd7/halo_p4_frame.cpp` | Real-board integration: `hf_finger_t` assigned before update (S3 527, P4 343), `hu_begin()` (S3 686), profiler snapshot/clear (S3 581-584, P4 446-449). |
| `lib/Halo/src/halo_list.cpp` | `halo_list_hit` 203-207; finger ownership and drag-start claiming 127-150; `halo_heavy` hint. |
| `lib/Halo/src/halo_nav.cpp` | `halo_view_commit` 157-162; `edge_back` 170-173; finger claims for back/overlay; screen update gating during transitions. |
| `firmware/PopkaWatch/upager.h`, `player_rect.h`, `PopkaWatch.ino` | Real app-side hit-testing patterns: `up_pressed`/`up_in`/`up_hit`/`up_volume_tap`/`halo_list_hit`; press-arm / tap-act; `halo_finger_update()` first in `update` (`PopkaWatch.ino:71`). |
| `studio/engine/shim/Arduino.h` | What the browser shim had to define for halo_ui to compile: `xPortGetCoreID` 107, `esp_cpu_get_cycle_count` 141, `constrain`, `max/min`, `Serial` (WebSerial), no-op critical sections. |

---

## 2. HaloItem data model and lifecycle

### 2.1 Contract

`lib/Halo/src/Halo.h:431-473`:

> In `update`: set fields and call `halo_item_commit`; in `draw`: `halo_item_draw`. `alpha = 0` hides.

- Item is a plain struct (no allocation, no vtable, no ownership), frequency: app owns the array/globals. Many apps keep fixed-size pools (e.g. `ui.h`, `upager.h`, `shade_round.h`).
- Geometry convention (`Halo.h:436-443`):
  - `x,y` = **center** for shapes/images/masks; for `HI_TEXT`, `x` is left/center/right according to `align` (0/1/2) and `y` is the **vertical middle of the line** (draw compensates by `y - font->line*s/2`; `halo_ui.cpp:562`).
  - `scale` multiplies geometry on top of authored values; `alpha` 0..1; `color`/`color2` 0xRRGGBB.
  - `on` = pointer to a solid backing item for `HI_TEXT`/`HI_MASK` (fast `bg` path); `&halo_black` means black screen; `on_black` means dim-by-color instead of blending (cheaper).
  - `const char *text` is a **borrowed pointer**: commit reads it to hash, draw reads it to render. It must stay valid from commit through draw (and across frames if unchanged). `HaloMask *mask` likewise borrowed; `halo_text_arc`-built masks are dynamically replaced/owned by caller.
- Internal fields (`b[4]`, `hash`, `shown`, `drawn`) are public in the struct but managed by `commit`/`draw`. `b` is a **damage AABB**, not a hit box.
- `kind` is a `uint8_t` enum `HI_TEXT=0, HI_MASK=1, HI_IMAGE=2, HI_RRECT=3, HI_CIRCLE=4, HI_RING=5, HI_ARC=6, HI_EDGE=7, HI_PIXELS=8` (`Halo.h:433`).

### 2.2 Frame lifecycle

Per `PopkaWatch.ino:69-110` and frame drivers (S3 `halo_s3_frame.h:527-537`, web `halo_web.cpp:458-480`):

1. Engine chooses frame display time `show_t`; sets `hf_finger_t` ~`show_t − (lead + 8 ms)` (S3 527; web `page_us − 8000`, `halo_web.cpp:468`).
2. Engine sets `halo_subpixel=false`, advances virtual clock `m_clock`, calls `update(dt)`.
3. `update` starts with `halo_finger_update()` (`PopkaWatch.ino:71`), then app logic/nav/list/pager; each visual element mutates its `HaloItem` and calls `halo_item_commit` (directly or via `halo_view_commit`).
4. For each damaged band, engine clears damaged spans to black and calls `draw()`. `draw` calls `halo_item_draw(it)` for visible items in painter order (`PopkaWatch.ino:110+`, `halo_web.cpp:159-181`).
5. `commit` is the only place that adds damage; `draw` only rasterizes and checks `hb` intersection. There is no z-order/clip stack in the item system (except `hu_item_clip` circle clip used by navigation transitions).

`halo_view_commit(it, v)` (`halo_nav.cpp:157-162`) applies the screen transition view to the item's fields **in place** (`x,y,scale,alpha`, and clears `on_black`/`on` if `v.over && v.a<1`), then calls `halo_item_commit`. Callers must re-author item fields every frame (not just on visibility changes) because the view multiplies them; see warning at `Halo.h:605-607`.

### 2.3 `halo_item_commit` — damage tracking (evidence, high confidence)

`lib/Halo/src/halo_ui.cpp:447-473`:

1. `vis = it.alpha > 0.004f` (line 448).
2. If `vis`, starts FNV-like hash `h = 2166136261u` and mixes (`mix(h,v)=(h^v)*16777619u`, lines 303-305) quantized fields:
   - `kind`, `x*16`, `y*16`, `scale*2048`, `alpha*512`, `color`, `color2`, `align`, `w*16`, `h*16`, `r*16`, `v*4096`, `a0*4096`, `a1*4096`, `on_black`, `fit*16`;
   - pointer identities `on`, `font`, `mask`; if `mask` also `mask->bits`, `mask->w`, `mask->h`;
   - `image`, `pixels`, `hide`;
   - if `pixels`: `trail` (as uint16), `tile`;
   - all bytes of `text` string up to NUL (lines 461-462).
3. **Skip check** (line 464): if `vis == it.shown && (!vis || h == it.hash)` →
   - if `vis && pixels && frame != drawn`: call `pixels_damage(it)` and set `drawn = frame` (frame-only pixel-art optimization; §4);
   - return. No damage emitted.
4. **Changed/visibility transition**:
   - if previously `shown`: damage old AABB (`halo_damage_f(b[0..3])`, line 468);
   - store `shown=vis`, `hash=h`, `drawn=frame`;
   - if not visible now, return (only old area damaged);
   - compute new AABB via `bounds(it, it.b)` (line 471) and damage it (line 472).

`halo_damage_f` (`ports/esp32_common/halo_frame_common.h:27-29`; identical web `halo_web.cpp:141-143`) inflates: `halo_damage(floor(x0)-1, floor(y0)-1, floor(x1)+2, floor(y1)+2)`. So item AABBs include a small safety margin and `bounds()` adds its own +1/+2 margins.

**Fields NOT hashed (behavioural notes):**
- **`spacing` is missing** from the hash (`align` is included but not `spacing`; `Halo.h` text supports `spacing`). Consequence: changing only `spacing` on an item whose other fields stay constant will not re-damage / update width; bounds/draw are stale until another field changes or a full damage. Confidence high (static code); impact low unless apps change spacing dynamically (most set once).
- `frame` is excluded intentionally; handled by `pixels_damage` when `pixels` is non-null and all other hashed state is unchanged. If other state also changes, full old/new AABB damage is emitted and `drawn=frame`.
- Contents behind borrowed pointers (`text` bytes are hashed; `font`, `mask`, `image`, `pixels` contents are not) are assumed immutable/shared; `mask` gets special `bits/w/h` identity because `halo_text_arc` can rebuild masks. If a `HaloImage`/`HaloPixels`/`HaloFont` buffer were mutated in place, hash would not notice (static assets are immutable in this codebase).
- `shown`/`drawn`/`b`/`hash` are tracker state; caller must not write them.
- Hash collision (32-bit) would manifest as a missed redraw on the exact frame the collision occurs; not observed/handled. Confidence: theoretical.

### 2.4 `bounds()` — damage AABB per kind (`halo_ui.cpp:310-375`)

| Kind | AABB | Notes |
|---|---|---|
| `HI_TEXT` | `halo_text_fit_width(font,text,spacing,fit)*scale` horizontal; height `font->line*scale`; centered per `align` (0/2 shift by tw/2); +2 px margin each side (`hw=tw/2+2`, `hh=line*s/2+2`) | Width may be 0 if font/text null; draw also no-ops. Uses `spacing`, `fit`; `fit*scale` passed to draw as px. |
| `HI_MASK` | `mask->w * s/2 + 1`, `mask->h * s/2 + 1` | If mask null, 0-size box. `scale` about center. |
| `HI_IMAGE` | `image->w * s/2 + 1`, `h * s/2 + 1` | |
| `HI_RRECT` | `w*s/2 + 1`, `h*s/2 + 1` | Draw uses `x±w*s/2`, `y±h*s/2`, corner `r*s`. |
| `HI_CIRCLE` | square half-extent `r*s + 1` | |
| `HI_RING` | square half-extent `(r + w/2)*s + 1` | thickness `w*s` centered on radius `r*s`. |
| `HI_PIXELS` | if `pixels`: if `tile` → **whole screen** (`0,0,HALO_W,HALO_H`); else rotated 4 corners of `[-trail, 0] x [0,p.h]` (trail only when `p.tp>0`), rotated by `a0`, scaled by `s`, around `(x,y)` and `(ax,ay)`, +1 px each side. If `pixels` null falls through to default 0 box. | Rotation uses `cosf/sinf(a0)*s`; bounding box of imagery only (spark tile separate). |
| `HI_EDGE` | `x ± w*s/2 ±1`, `y = from y+(r-h)*s−1` to `y + r*s +1` | Approximates the pad/ellipse shape conservatively in x only by top width; side pad `20*s` baked in draw not in bounds (static concern for the round-only edge button; HiBy rect likely won't use HI_EDGE). |
| `HI_ARC` | bbox of arc endpoints + any cardinal directions (12/3/6/9 o'clock) that lie inside `[a0,a1]`, expanded by `w*s/2 + 1` | Assumes `a0<a1` and radians from 12 o'clock clockwise (matches `halo_arc`). Exact conservative bbox for monotonic arcs when cardinal points included. |

Evidence in function and switch; confidence high. `bounds` is only invoked for visible items on commit.

### 2.5 `pixels_damage` — frame-only pixel-art damage (`halo_ui.cpp:379-445`)

For `HI_PIXELS`, when only `frame` changed (hash/vis unchanged):
- Compares old rendered frame `drawn` (A) with new `frame` (B) cells row by row; each cell 4 bits (`cells[j*rb + i/2]`, high nibble = even col), `hide` bit masks palette index to empty 0.
- For each maximal horizontal run of differing cells per row, emits rotated rectangles through `halo_damage_f` (transform corners by `a0`, `scale` around `(x,y)`/`ax,ay`). Runs split into "body" vs "spark" using `p.apart` bitmask (spark colors are bits set in `apart`; body are others).
- Trail (`p.tp>0`, `trail>0`): body runs whose columns within left columns `p.tp` re-emit copies shifted by `k*p.tp` cells up to `-trail` (looping until limits).
- Tile (`it.tile`): spark runs replicated across every periodic copy `(ta,tb)` visible on screen, with `du = ta*p.w - tb*stagger` and row offset `tb*p.h`; body copy above by half-height `p.h/2` when moved (`j2`, `p.bx0..bx1/by0..by1`), skipping the self copy at `ta=tb=0`. Bounds for tile search derived by inverse-rotating screen corners (lines 400-411).
- Uses `halo_pixels_stagger(p) = p.w*3/7` (inline Halo.h:337-339).
- Confidence high; this is performance-critical but only used by pixel-art faces/animations (likely not needed in minimal HiBy music player, but compiles).

---

## 3. Item kinds → draw dispatch

`halo_item_draw` (`halo_ui.cpp:541-549`):
- `if (!it.shown || !halo_hits(it.b[0..3])) return;` — `halo_hits` (`Halo.h:197-199`) checks AABB against current band `hb` (y/rows/x0/x1). If no clip active and profiling off → `item_draw(it, under(it))`; if `hp_on`, measures `esp_cpu_get_cycle_count()` around `item_draw` and accumulates `hp_cyc[xPortGetCoreID()][it.kind]`.
- Per-core clip circle (`item_clip[2][3]`): if `r>0` calls `clip_draw`; `hu_item_clip(cx,cy,r)` sets the **calling core's** clip (`halo_ui.cpp:491-498`); `r=0` disables.

`item_draw(const HaloItem&, int32_t bg)` (`halo_ui.cpp:551-592`):

| Kind | Call (arguments) | Notes |
|---|---|---|
| `HI_TEXT` | `halo_text(*font, text, x, y - font->line*s/2, color, alpha, align, s, spacing, bg, fit*s)` (560-564) | `bg` from `under(it)` (`-1` blend; `0xRRGGBB` solid underlay for fast glyph edges). |
| `HI_MASK` | `halo_mask(*mask, x - w*s/2, y - h*s/2, color, alpha, s, bg)` (565-567) | Same `bg` optimization. |
| `HI_IMAGE` | `halo_image(*image, x - w*s/2, y - h*s/2, alpha, s)` (568-570) | No `bg`; own RGB/alpha. |
| `HI_RRECT` | `halo_rrect(x-w*s/2, y-h*s/2, x+w*s/2, y+h*s/2, r*s, color, alpha)` (571-574) | Filled rounded rect. |
| `HI_CIRCLE` | `halo_circle(x, y, r*s, color, alpha)` (575-577) | |
| `HI_RING` | `halo_ring(x, y, r*s, w*s, v, color, color2, alpha)` (578-580) | `v` = filled fraction 0..1; `color2` = track color (0 = none). |
| `HI_ARC` | `halo_arc(x, y, r*s, w*s/2, a0, a1, color, alpha)` (581-583) | `a0,a1` radians from 12 o'clock clockwise; thickness 2*hw. |
| `HI_EDGE` | `halo_edge(x, y, r*s, y+(r-h)*s, w*s/2, v*s, 20*s, 24*s, color, alpha)` (584-587) | Round watch EdgeButton; pad 20*f fixed; `v` = top corner radius. |
| `HI_PIXELS` | `halo_pixels(*pixels, it.drawn, x, y, s, a0, alpha, hide, on_black, trail, tile)` (588-590) | Draws **`drawn`** (the frame commit accepted), not `frame` directly. |

Pre-draw `on_black` optimization (`halo_ui.cpp:553-558`): if `it.on_black && alpha < 0.999` (and kind not IMAGE/PIXELS): copy item, `color = halo_dim(color, alpha*256+0.5)`, same `color2`, set `alpha=1, on_black=false`, recurse (so the primitive writes opaque dimmed color; avoids per-pixel blending on black). For IMAGE/PIXELS the primitives receive `on_black` and handle it themselves. `under(it)` (`halo_ui.cpp:481-487`) applies only to TEXT/MASK: `&halo_black` → bg 0; else only if `o->shown && o->on_black`, returns `halo_dim(o->color, o->alpha*256+0.5) & 0xFFFFFF`; otherwise `-1` (blend). It uses only `o->color`, not `color2` or gradients.

`clip_draw` (`halo_ui.cpp:503-539`):
- Used by navigation transitions on the round watch to draw a screen only inside the shrinking circle (`hu_item_clip`), not a generic app feature. For the HiBy rectangle, `halo_nav.cpp` uses rectangular masks/cover rather than this circle clip; still present in halo_ui.cpp.
- Returns `false` if item fully inside circle (draw normally), `true` if fully outside or if it handled drawing; otherwise intersects item AABB with circle per band row and calls `halo_item_draw(it)` with `hb` temporarily narrowed to each run of rows/columns; `c[2]=0` prevents recursion; restores `hb`.
- Special-cases `HI_CIRCLE`/`HI_RING` by radius test instead of AABB corners.
- Uses `hb` save/restore by value and `xPortGetCoreID()` for per-core clip.

`halo_pager` (`halo_ui.cpp:595-642`, declared `Halo.h:475-491`):
- Fixed array `dots[8]`; `halo_pager_begin(p,count)` clamps `count` 1..8, resets page=0, spring off=0, sets all dots `HI_CIRCLE`.
- `halo_pager_update(p, dt, enabled)`: greedy horizontal drag claim on `f.drag_start && f.horiz && edge != TOP/BOTTOM`; `p.off` follows finger in pages with rubber beyond ends (`o<0`/`o>count-1` formulas lines 616-617); velocity `-f.vx/HALO_W`; on release decides next page if `|v|>0.6` pages/s or moved >1/3 page (lines 619-626); otherwise runs `K_PAGER = halo_spring(0.1405,1.0)` (initialized in `hu_begin`, line 645). Dots: fixed layout `gap=14`, `x0 = W/2 - (count-1)*gap/2`, **`y = 448`** (watch geometry; 480-tall HiBy leaves only 28-32 px, mostly usable but watch-specific), radius `3.5 + 1.0*near`, grey `90 + 165*near`, commit each dot each frame (damage only when near/radius/color changes; when at rest hash stable). `halo_pager_draw` draws all dots. Note `HaloPager::dots` can be up to 8; `p.off` is a `HaloSpring` in page units.

---

## 4. Springs, easing, rubber

### 4.1 Springs — exact matrix precomputation + fixed 60 Hz stepping

`halo_spring(response, damping)` (`halo_ui.cpp:7-17`), basis `dt=1/60`, `w=2π/response`, `zw=damping*w`, `e=expf(-zw*dt)`:
- if `damping < 0.999`: underdamped `wd = w*sqrt(1-damping²)`, `c=cos(wd*dt)`, `s=sin(wd*dt)`:
  - `m00 = e*(c + zw/wd*s)`, `m01 = e*s/wd`, `m10 = -e*w*w/wd*s`, `m11 = e*(c - zw/wd*s)`
- else (critical/over-damped; note **damping > 1 uses the critical formula**, not a slower two-pole response): `m00=e*(1+w*dt)`, `m01=e*dt`, `m10=-e*w*w*dt`, `m11=e*(1-w*dt)`.
- Struct `HaloSpring{x,v,target}`, `HaloSpringK{m00..m11}` (`Halo.h:393-400`). `halo_spring_set` snaps x=target, v=0.

`halo_spring_run(s,k,dt)` (`halo_ui.cpp:19-29`):
```c
n = (int)(dt*60 + 0.5f); clamp n to [1,6];
for i in 0..n-1:
  d = s.x - s.target;
  nd = k.m00*d + k.m01*s.v;
  s.v = k.m10*d + k.m11*s.v;
  s.x = s.target + nd;
if (fabsf(s.x - s.target) < 0.0015f && fabsf(s.v) < 0.02f) { s.x = s.target; s.v = 0; }
```
Evidence: lines 19-29; confidence high.

**HiBy timing consequence (medium-high confidence, needs measurement):**
- Halo's `dt` on boards is real frame interval clamped `[0.001, 0.1]` s (S3 `halo_s3_frame.h:530`, P4 `halo_p4_frame.cpp:340`), and web clamps ticks 1..4 × 1/60 (`halo_web.cpp:461-472`). `halo_spring_run` quantizes to integer 1/60 steps using `round`, not accumulated time. At the measured HiBy panel ceiling ~40.5 fps (`docs/design/MEASURED-DISPLAY.md`), `dt≈0.0247` → `round(1.48)=1` sometimes? Wait: `dt*60 = 1.48` rounds to 1 (`1.48 < 1.5`), while at 24.0 ms exactly `1.44→1`; at 25 ms = `1.5→2`; at 33 ms = `2.0→2`. So near 40 fps the spring can alternate between 1 and 2 steps per frame (simulating 25–33 ms per 25 ms frame), i.e. up to ±33 % phase/rate error and jitter; the exact average depends on frame period. Any animation/timer that uses `dt` directly (e.g. `halo_list` inertia `scroll += fling_v*dt`, nav `ax_t += dt/...`, app timers) uses real dt and is not quantized, so springs and time-based tweens can drift relative to each other.
- **Recommendation for the HiBy port (open decision):** keep a 60 Hz virtual frame clock (e.g. run `update` at fixed 1/60 ticks, or have spring stepping accept sub-step interpolation using fraction `dt*60` instead of `round`) so springs match the rest of the UI; alternatively accept slightly faster/jittery springs and test. This is not covered by `docs/halo-port/SWARM-BRIEF-2.md` yet — flag for PORT-SPEC.
- Also note `halo_spring_run(..., dt=0)` still advances one 1/60 step (`n = 1`), while `dt` > 0.1 clamps to 6 steps; `halo_nav_face_open` deliberately calls `over.update(0)` while re-entering, which could step springs if it calls `halo_spring_run` with 0 (call path-dependent).

Presets (`Halo.h:404-415`): Material 3 `HALO_M3_DEFAULT 0.281,1`, `FAST 0.168,1`, `SLOW 0.390,1`, expressive `M3X_DEFAULT .336,.75`, `M3X_FAST .222,.70`, `M3X_SLOW .444,.80`, pager `.1405,1`; `halo_stiff(k)=2π/sqrt(k)` converts Compose stiffness.

### 4.2 Cubic-bezier ease table (`halo_ui.cpp:32-45`)

`halo_ease_make(e,x1,y1,x2,y2)` fills 65 samples (`v[0..64]`): for each `t=i/64`, binary searches curve parameter `u` (30 iterations) so `x(u)=t`; computes `y(u)`; forces `v[0]=0,v[64]=1`. `halo_ease(e,t)` (`Halo.h:423-427`) clamps t, multiplies by 64, linearly interpolates table. No runtime trig per ease sample; table construction is ~64×30 iterations, done lazily once in `halo_list_init` (`halo_list.cpp:52-55`) or by apps (e.g. EASE_PL in `player_rect.h`). Memory 65 floats each. Confidence high.

`halo_rubber(d,k)` (`halo_ui.cpp:47-50`): `r = (1 - 1/(|d|*k/HALO_W + 1))*HALO_W`; returns signed. Default `k=0.55` (`Halo.h:429`). Used for over-scroll resistance; `halo_list.cpp` has its own inverse `rubber_inv` to grab a stretched list without jump. `halo_pager_update` uses its own in-page rubber with 0.25-page overshoot formula rather than `halo_rubber`.

### 4.3 Animation clock

- All gesture/animation measurement uses **`halo_us()`/`halo_ms()`** (`Halo.h:693-698`), not `millis()` directly: web `m_clock += dt*1e6` starting at 1 s (`halo_web.cpp:110-118,474`), board `m_clock` advanced same way (`halo_frame_common.h:35-46`); S3 `m_clock += dt...` in frame task. This makes pause/step/slow deterministic. HiBy port must advance `m_clock` in its frame driver and provide `halo_us/ms` matching it; do **not** base `halo_us()` on raw wall clock if pausing/stepping is desired, and ensure touch sample `t_us` uses the same clock domain (or the hold/interp signed diffs break). Confidence high.
- `halo_heavy()` (`Halo.h:178-184`; Declaration/S3 implementation at `halo_frame_common`/`halo_s3_frame.h:...`, no-op web `halo_web.cpp:100`) is a **frame scheduling hint** called at start of heavy motion (lists, nav, pager? list calls it; pager does not call it in `halo_ui.cpp`), telling the port to immediately start the frame after current scan so motion is not one frame late. HiBy port should provide at least a no-op; ideally use it to submit immediately (given measured DMA latency ~25 ms partial, full ~86 ms). `halo_nav` and `halo_list` call it.

---

## 5. Finger, touch sample pipeline, synthetic finger

### 5.1 Input contract

`Halo.h:355-361`:
```c
struct HaloTouchSample { int16_t x, y; uint32_t t_us; };
int halo_touch_samples(HaloTouchSample *out, int max); // newest first; 0 = no finger
```
Requirements:
- `out[0]` is **newest** report; array up to `max` (halo_ui asks 8 inside `finger_now`, `halo_ui.cpp:161-162`).
- Return 0 when finger is up. Hardware ring `halo_touch_ring.h` clears `hist_n` on `release()`; web sets `ts_n=0,ts_down=false` on up (`halo_web.cpp:492-494`). If a port leaves stale samples after lift, Halo never sees release — critical port bug.
- Coordinates are in **Halo logical screen coords** (0..HALO_W-1, 0..HALO_H-1) with origin top-left of the UI as presented. Halo draw coordinates are used directly for hit-testing (`f.x,y` vs item/app layout). On HiBy the panel/fb path has 180° rotation baked in (`docs/design/RE-FINDINGS.md`, `docs/design/MEASURED-DISPLAY.md`; stock player flips touch `x'=360-x, y'=480-y` per `docs/re/p33-touch-input.md`). **The HiBy port must decide the matching transform between evdev GT9XX coordinates and Halo logical coordinates**, and use the same logical space for fb conversion and touch. Open question for PORT-SPEC/device test; high impact (inverted touch).
- `t_us` must be the time of the touch report/interrupt in the **same microsecond clock** as `halo_us()` (`halo_frame_common.h:41-46`; web `page_us`, `halo_web.cpp:458-459,486-495`). `finger_now` compares sample times to `hf_finger_t` and `halo_us`; if epochs differ, drag/tap timing breaks.
- Sample rate: hardware ~100 Hz expected (web comment `halo_web.cpp:188-192`; web injects repeats while held every 10 ms; device touch task polls every ~10 ms in LCD4B/GT911, `halo_lcd4b_touch.cpp:1-13`; `halo_touch_ring.h` logs). HiBy GT9XX evdev may report at interrupt rate or kernel timer; port may need to synthesize/duplicate samples while held (like web `web_frame` lines 465-466) so velocity falls to 0 and hold filter sees repeated reports. Open question; medium impact for fling/tap accuracy.

Web sample policy (`halo_web.cpp:185-227`) — a reference implementation for coalescing:
- `TS_MAX 16`, `TS_GAP 8000` µs; a move closer than 8 ms to previous report replaces newest (`ts[0]`) instead of appending, so coalesced input doesn't fabricate huge counts; monotonic timestamps enforced (`t = ts[0].t_us + 1` if <=).
- While button held still, `web_frame` pushes a repeat of `ts[0]` stamped `+10 ms` once it is >50 ms old (up to 3), so finger velocity decays to zero (`halo_web.cpp:462-466`).
- Coordinates rounded and clamped to `[0,HALO_W-1]`/`[0,HALO_H-1]`.

Hardware ring (`halo_touch_ring.h`): `HIST=8`, newest at `hist[(hist_head-i+HIST)%HIST]`, mutex-protected; `touch_put` logs first report; `release()` clears and logs summary. No timestamp synthesis in the ring itself; board touch task supplies `s.t_us` from `esp_timer_get_time()` or driver.

### 5.2 `hold_track` — jump-after-still filter (`halo_ui.cpp:76-132`)

Motivation in comments (69-75): CST9217 touch chip holds a stationary finger point and only releases it when moved ~12 px (single report), causing a jump at slow drag start/after pauses. Filter:
- State `hold { have, last, still, cur, prev }`; constants `HOLD_REPORTS=3`, `HOLD_JUMP=6.0f`, `HOLD_KEEP=2.0f`, `HOLD_RELEASE_US=180000` (overridable at compile).
- On each frame, `finger_now` calls `hold_track(raw, n)` with newest-first array. `n==0` resets all hold state (`hold={}`), so lifting clears it.
- Iterates newest→oldest only over samples strictly newer than `hold.last.t_us` (signed compare), processing chronological (`i` down to 0):
  - if `have`: `dx,dy,d` from `last`. If `d==0`, `still++`. Else if `still >= 3 && d > 6`: create `cur = {on, x=prev_offset + dx*(d-2)/d, y=..., t=p.t_us}` and push old `cur` to `prev`; `still=0`.
  - `last=p, have=true`.
- `hold_left(r,t)`: `u=clamp01((int32)(t-r.t)/180000)`, smoothstep `1-u²(3-2u)`; `hold_offset(t)` picks `cur` if started, else `prev`; returns `r.x/y * hold_left`.
- `finger_now` subtracts offset from raw samples (`s[i] = raw - offset(t)`), so on jump frame only 2 px passes; residual offset decays over 180 ms so screen starts gently then catches up. Velocity computed from corrected samples (`s[0]-s[k]` over ≤60 ms window), so no fling spike.
- This filter operates purely on samples/times; no touch-chip dependency. On HiBy GT9XX (which may not exhibit the same stationary-hold jump), it is mostly inert unless 3 identical samples then >6 px jump occurs; safe, but `still>=3` requires repeated identical samples (touch port should emit them while held, or filter just never triggers). Confidence high on code; medium on real GT9XX benefit/behavior.

### 5.3 `finger_now` — interpolation to frame time (`halo_ui.cpp:134-200`)

- **Synthetic finger first** (if `syn_req`): if a synthetic gesture is active, first produces one `false` ("finger up") frame (`syn.on=false`) to separate gestures; then latches args into `syn`, records `syn_us=halo_us()`, and returns `true` with interpolated pos/vel. `syn.lin` = constant velocity (fling); else smoothstep `u²(3−2u)`. Duration default commands (`finger_commands`, 256-300): `tap` 0.08 s (same point; gives down/up frames), `press` default 0.8 s, `drag` default 0.28 s, `fling` linear (duration `len/|v|`), `swipe up|down|left|right [edge]` 0.28 s (rect path uses fractions of HALO_W/H; uses edge zones; horizontal edge swipe from left = back gesture). Commands registered via `halo_command` in `hu_begin()` (line 646); error text uses `Serial.println` (only Serial use in halo_ui.cpp — HiBy shim must supply a stub).
- **Real finger**:
  1. `n = halo_touch_samples(raw, 8)`; `hold_track(raw,n)`; if `n==0` return false.
  2. Build corrected samples `s[i]` subtract hold offset.
  3. Velocity: walk `k` from 0 while `s[0].t_us - s[k+1].t_us <= 60000` (newest minus older ≤60 ms); if `k>0`, `span=(s[0].t-s[k].t)/1e6`, `vx=(s[0].x - s[k].x)/span`, else 0. Note it uses s[0] (newest) and s[k] (up to 60 ms older); sign: newer minus older.
  4. Position at frame display time `ft = hf_finger_t`:
     - Find `j`: first sample `s[j]` with time `<= ft` or oldest.
     - If `j==0` (newest sample still older than ft): extrapolate forward by velocity × `min((ft - s[0].t)/1e6, 0.008)` (max 8 ms ahead) — hides touch-to-frame latency.
     - Else if `s[j].t_us - ft > 0` (first touch happened after ft? actually s[j] newer than ft; comment says touch occurred later than ft — use as is): `x=s[j].x,y=s[j].y`.
     - Else interpolate between `s[j]` (older than ft) and `s[j-1]` (next newer): `u=(ft - s[j].t)/(s[j-1].t - s[j].t)`, linear.
  5. Trace if `halo_trace_on`: `TR_FINGER` put with `ft`, x*64 clamp 0..65535, int y clamp 0..511 (`halo_ui.cpp:198`).
- Uses `halo_sqrt` fast inverse-sqrt helper for dist in hold; `fminf/fmaxf`, `fabsf`.
- Edge cases: if all samples have identical timestamps or span 0 → velocity 0 (k likely 0 because `s[0].t - s[1].t = 0 <= 60000` so k advances? Wait loop `while (k+1<n && s[0].t - s[k+1].t <= 60000) k++` — if equal, advances; span = 0 → division by zero → inf/NaN. Web monotonic timestamp guarantee prevents equal timestamps except maybe real port; port should ensure strictly increasing `t_us` per report or at least avoid identical-timestamp distinct points. Minor port robustness note.)
- Trust: `finger_now` output is used only in `halo_finger_update`; synthetic path takes precedence over real touch while active (commands for demos/tests; harmless on HiBy if command registry minimal).

### 5.4 `halo_finger_update` state machine (`halo_ui.cpp:202-254`)

Globals: `touch_on=true` (`halo_touch_on/is_on`), `raw_was`, `touch_blocked`, `swallow` (wake touch flag from `hu_swallow_touch()`; cleared when `!raw`), `halo_finger` public struct (`Halo.h:369-382`).

- `raw = finger_now(&x,&y,&vx,&vy)`. If `!raw`, `swallow=false`.
- `down = raw && !swallow && halo_display_is_on() && touch_on`.
- `if (raw && !raw_was && !touch_on) touch_blocked=true` (one-shot notification when a touch starts while touch disabled; queried via `halo_finger_blocked()` which clears it).
- `raw_was = raw; was = f.down`.
- `f.pressed = down && !was`; `f.released = !down && was`; `f.tap=false; f.drag_start=false` each frame.
- On press (`f.pressed`): record `x0,y0,t0=halo_ms()`, `dragging=false`, `owner=nullptr`; classify edge from initial point: `y<46 → TOP`, `y>H−46 → BOTTOM`, `x<36 → LEFT`, `x>W−36 → RIGHT`, else NONE (thresholds absolute px, not scaled with HALO_W; watch-sized but 360×480 gives usable 36/46 px strips).
- While down: set `x,y,vx,vy`; if not yet dragging and `|x−x0|>10 || |y−y0|>10`: `dragging=true, drag_start=true`, `horiz = |dx| > |dy|` (direction locked at threshold crossing; `drag_start` is a one-frame pulse for claims). `pressed` frame sets `dragging` false before this check, so a fast first report >10 px can set `drag_start` on press frame.
- Release: if `f.released && !f.dragging && halo_ms() - f.t0 < 400` → `f.tap=true` (tap = short and not dragged; note `t0` uses `halo_ms`, so virtual/real clock consistency matters).
- Ownership release: `if (!down && !f.released) f.owner=nullptr;` — owner persists through the release frame (so owner can observe `f.released`/`f.tap` e.g. list fling or shade tap), cleared on following frame when finger remains up.
- `f.down = down` at end.

Waking / blocking (lines 202-232, and ports):
- On wake-by-touch, port calls `hu_swallow_touch()` (e.g. S3 `halo_sleep`/wake 437? S3 port line 437 `if (w==HALO_WAKE_TOUCH) hu_swallow_touch();`, LCD4B `halo_lcd4b_system.cpp:61`, web wake_check `halo_web.cpp:354`). Touch that woke board doesn't count as press until finger lifts (`swallow` cleared when `!raw`).
- When display off (`halo_display_is_on()==false`) or `halo_touch_on(false)` (lock), touches do not produce down/pressed/tap; a touch starting while `touch_on==false` sets `touch_blocked` for one caller to show a hint.
- `halo_finger_blocked()` clears flag on read.

`halo_finger_claim(who)` (`Halo.h:385-388`): if `owner==nullptr` sets to `who`; returns `owner==who`. Pointer identity only; `who` can be address of any static/global object (e.g. `&p` pager, `&l` list, `&pr_line` bool, `&nav_owner` int). No return/release API except clearing via `owner=nullptr` at next press or `halo_finger={}` reset (apps/ports sometimes reset finger on sleep, e.g. `power.h:492`).

---

## 6. Touch → item hit-testing (what exists and what does not)

**Finding (high confidence):** `halo_ui.cpp` has no hit-test function against `HaloItem`, no item-click dispatch, no focus/z order. `bounds()` is private/static and commit-only. `halo_item_commit` and `halo_item_draw` do not read `halo_finger`. A grep of `halo_ui.cpp` shows no `finger` use outside the finger/pager sections; items never reference input.

**How apps hit-test (evidence):**

1. **Read global `halo_finger` in `update` after `halo_finger_update()`** (`Halo.h:364,384`; `PopkaWatch.ino:71`, then app/nav update). Query fields `pressed`, `released`, `tap`, `dragging`, `drag_start`, `horiz`, `edge`, `x0,y0`, `x,y`, `vx,vy`, `t0`, `owner`.
2. **Tap pattern = press-arm geometry, act on `f.tap` (and often `!f.owner`):**
   - `player_rect.h:155-186` (the rectangular music player): on `f.pressed && !f.owner`, clear armed ids; test `f.x0,y0` against circle/row/small-button geometry and timeline strip, set `pl_armed`/`pl_small_armed`/`pr_line`; if dragging clear armed; on `f.tap && pl_armed>=0` call play/prev/next; `f.tap && small` volume/like. This press-arm then tap-act gives press feedback (`up_pressed` checks `f.down && !f.dragging`), drag cancels, and avoids needing per-item hit regions.
   - `upager.h` `up_pressed(v,x0,y0,x1,y1)` (197-201): `f.down && !f.dragging` and `f.x0/f.y0` inside view-transformed box — used to draw pressed visual state, not action. Action via `up_app->tap` called when `f.tap && !f.owner && spring rest` (`upager.h:466`); page's `tap(p,x,y)` does its own `up_in`/`up_hit`/`up_volume_tap` checks (`up_volume_tap` 357-362 uses `up_in` with 8 px slop; `up_hit` circle radius +6; `up_in` rect).
   - `confirm.h:43-44` checks `f.tap && !f.owner` plus y band; `face.h:1309-1310`; `radio.h:609`; `settings_rect.h:74,78`; `shade_rect.h:944`.
3. **Drags/gestures claim ownership at `drag_start`:**
   - `halo_list.cpp:127-150`: if `f.drag_start && !f.horiz && take_touch && halo_finger_claim(&l)` starts list drag (`g_start/g_ref`); while `f.owner == &l` follows finger; on release computes fling from `f.vy`. Lists stop only touch that begin on list area? `halo_list_update` is called per active list; app decides `take_touch`; no hit y check inside update — header/list layer logic is app-side. `halo_list_hit(l,y)` (`halo_list.cpp:203-207`) returns index whose rendered `fx[i].top..top+h[i]*fx[i].s` contains `y`, but **only y**, and ignores alpha/visibility/width; caller checks scroll/state.
   - `hl_nav.cpp:170-173` `edge_back(f)`: `f.drag_start && f.horiz && f.x > f.x0 && f.x0 < back_zone` (default 60 px, `halo_nav_back_zone`) claims `&nav_owner` in `top_frame` (`halo_nav.cpp:672-673`) before screen update; `over_update` claims `&over_owner` for bottom/side dismissal; `upager.h` horizontal page drag claims `&up_owner`.
   - `player_rect.h:169`: timeline drag claims `&pr_line` when fan `f.down && (!f.dragging || f.horiz) && halo_finger_claim(&pr_line)`, updates `pr_seek`; note claim from the first frame (not only drag_start) and condition `!dragging || horiz` lets horizontal drag start.
4. **Ordering and gating:**
   - `halo_finger_update` runs **first** in `update` (`PopkaWatch.ino:71`). Then UI layers run in intended precedence order: power/lock → shade/overlays → `halo_nav_update` (face/gallery/overlay/back claims first) → app screen update. `halo_nav.cpp` freezes a screen's `update` during transitions (only calls when at rest/halfway rules), and over/sheet gestures claim before screen gets touch.
   - `f.owner` blocks lower layers (`!f.owner` checks in apps; `halo_finger_claim` fails if another owner), and after a drag other controls skip.
   - Layer gates can temporarily hide finger state: e.g. `PopkaWatch.ino:97-101` saves `HaloFinger`, clears `halo_finger = {}` while shade owns it, runs nav, restores it to draw shade.
   - Nav `HaloScreen.enter` is called with finger excluded (nav saves/clears `owner` around `over.update(0)`/open, `halo_nav.cpp:225-228,320-323`), so the tap that opens a screen doesn't click through to the newly opened screen.
5. **Coordinate transforms for hit-testing during transitions:** apps use `HaloView` helpers `halo_view_x/y` (`Halo.h:599-604`) or test through inverse. E.g. `up_pressed` transforms box corners into screen space (works while view scales/shifts); apps' `tap(p,x,y)` receive screen coordinates (comment `upager.h:65-67`). Items themselves receive transformed x/y/scale via `halo_view_commit`; there is no built-in reverse lookup from screen point to item.
6. **`HI_PIXELS` / masks / arbitrary item bounds** are not usable for hit-testing even though `it.b` exists: `b` is stale unless shown & committed, includes margins, tile items have full-screen b, and it is not exposed by API. If HiBy apps want item hit regions, they should either use authored geometry (like stock apps) or add a helper reading committed `b`/explicit `w,h,r` (proposal note).

**Implications:** the HiBy music UI can adopt the exact same pattern: `halo_finger_update()` first in `update`; own hit boxes authored in screen coordinates (test `f.x0,y0` on `pressed` to arm, act on `f.tap`, drag on `f.down` with `halo_finger_claim`); lists use `halo_list_hit`. No HALO_W/HALO_ROUND dependency in hit logic except widget coordinates; `player_rect.h` is already the rectangular-board music UI and the natural starting layout pattern (separate work item 8).

---

## 7. HP_PARTS / profiler (not item kinds)

- `halo_internal.h:19-23`: `#define HP_PARTS 11 // 0..8 — HaloItem kinds, 9 — black band clear, 10 — rest in draw`; `HP_CLEAR 9`; `extern volatile bool hp_on; extern uint32_t hp_cyc[2][HP_PARTS];`
- `halo_ui.cpp:475-476` defines `hp_on=false`, `hp_cyc[2][11]={}`. `halo_item_draw` adds per-item cycles under `hp_on` into `[coreID][it.kind]`; `kind` is 0..8 so `hp_cyc` index 0..8 maps exactly to item kinds.
- Frame ports:
  - Clear time into `hp_cyc[core][HP_CLEAR]` (S3 `halo_s3_frame.h:164-166`, P4 `halo_p4_frame.cpp:162-164`).
  - Snapshot copy to `hp_report` and `memset(hp_cyc,0)` at report interval (S3 581-584, P4 446-449).
  - Print in `hf_log_prof` (`halo_frame_common.h:73-83`): names `{"text","mask","image","rrect","circle","ring","arc","edge","pixels","clear","-"}`, 2 lines by half; values `cycles / (HALO_CPU_MHZ*1000) / drawn` = ms/frame/core. `prof` command toggles `hp_on` (`halo_frame_common.h:95`; web does not hook profiler beyond `hu_begin`? web has no hp print; `halo_web.cpp` doesn't define hf_log_prof; includes only halo_internal/halo_spans).
- Port implications: must define `hp_cyc`/`hp_on`? They are defined in halo_ui.cpp, so only declarations needed elsewhere. Need `xPortGetCoreID()` and `esp_cpu_get_cycle_count()` to compile (web shim: coreID returns 1, cycles = micros()*240; `Arduino.h:107,141`). On single-core HiBy returning 0 is cleaner; if profiler unused, `hp_on` stays false and only function symbols matter (cycle counter still referenced in code branches). `HALO_CPU_MHZ` should match actual clock for readable numbers (HiBy X1000 ~1008? per `docs/re/k20-clocks.md` CCLK 1008 MHz — set accordingly if using profile output; without it, profiler numbers unscaled). Confidence high.

---

## 8. HiBy R3 Pro port surface for halo_ui.cpp (static checklist)

Symbols/functions halo_ui.cpp needs from the board/core/port (compile/link + runtime):

1. **Public draw primitives (draw-primitives item owns details):** `halo_text_fit_width`, `halo_text`, `halo_mask`, `halo_image`, `halo_rrect`, `halo_circle`, `halo_ring`, `halo_arc`, `halo_edge`, `halo_pixels`; inline `halo_pixels_stagger`, `halo_dim`, `halo_clamp01`, `halo_sqrt`, `halo_floor`, `HALO_PI`, `HALO_W/H`.
2. **Core/port symbols (from `ports/README.md:37-41`):**
   - called by halo_ui: `halo_damage_f`, `halo_touch_samples`, `halo_us`, `halo_ms`, `halo_display_is_on`, `halo_command`, `halo_trace_on`, `halo_trace_put`, `halo_trace_name`; `hb` (used by `clip_draw` via `halo_item_draw`? clip_draw reads/sets global `hb` directly), `hf_finger_t`.
   - items also rely on app having called `halo_damage_all`/frame setup; `halo_heavy` used by other core files not directly here.
3. **ESP32/Arduino compatibility symbols referenced directly in halo_ui.cpp:**
   - `xPortGetCoreID()` at `halo_ui.cpp:496,543,548` — single-core HiBy can return 0; note web shim returns 1 (so all web profile/clip state uses row/core 1; consistent within a run, but on HiBy return 0 and index arrays of size 2 safely).
   - `esp_cpu_get_cycle_count()` at `546,548` — needed even if `hp_on` false (code must compile/link); stub `return micros()*CPU_MHZ` or actual cycle counter; ensure 32-bit wrap subtraction works (`hp_cyc` addition per item, tolerates wrap).
   - `Serial.println(...)` at lines 269,277,297 (only inside synthetic finger command error paths); provide an Arduino-style `Serial` or replace/minimize command registration in port (no changes to PopkaStudio allowed; HiBy shim must supplied it, see `studio/engine/shim/Arduino.h` WebSerial).
   - `constrain`, `max`, `min` macros/templates; `uint32_t`, `uintptr_t`; `memcmp`, `cosf/sinf/expf/sqrtf/fabsf/fminf/fmaxf`, `sscanf`, `strcmp`, `strstr`; all standard C/C++.
   - `#pragma GCC optimize("O3","fast-math")` line 4 and in Halo.h 25-26 — zig/clang may warn/ignore; fast-math on float spring/finger math can change boundary behavior slightly; consider `-ffast-math` compatibility or leave (compile-level decision for build-pipeline/PORT-SPEC).
4. **Runtime data/clock:**
   - `halo_us/ms` advance with port frame/virtual clock; `hf_finger_t` set by frame driver before `m_update(dt)` to intended display time − lead (~8 ms; board S3 also adds smoothed lead, `halo_s3_frame.h:527`; web simply `page_us-8000`, `halo_web.cpp:468`). On HiBy with ~25 ms partial latency, the lead/`hf_finger_t` choice should account for GET/DMA/copy latency; otherwise finger interpolation/extrapolation (max +8 ms) lags displayed frames. Open tuning item for PORT-SPEC/device.
   - `halo_touch_samples`: newest-first, 0 when up, cleared on release; timestamps in same µs clock as `halo_us`; coordinates logical 360×480 after any GT9XX/180° transform; feed repeated samples while stationary for velocity decay/hold filter; cap history ≥8 newest (ring HIST 8 sufficient). GT9XX evdev `event6` (see `docs/design/RE-FINDINGS.md` / `docs/re/p33-touch-input.md`) supplies ABS_X/Y + BTN_TOUCH/ABS_MT; port touch task in item 11/PORT-SPEC.
   - `halo_finger_update` must be called once per frame before any finger consumers; `halo_display_is_on()` must gate touch; wake-by-touch calls `hu_swallow_touch()` (if HiBy has wake-on-touch sleep; else no-op); `halo_finger={}` reset on screen off/sleep if needed.
   - **Timing 40 fps warning:** see §4.1 (spring quantization vs dt). Also all `halo_ms` comparisons in tap (`<400 ms`) and hold (`180 ms`) work at 40 Hz (2–3 frames per 25 ms) but exact tap duration uses virtual clock.
5. **Single-core simplifications (proposal only; no PopkaStudio edits):**
   - Return 0 from `xPortGetCoreID()`; `item_clip[2]`/`hp_cyc[2]` still sized 2, row 0 used.
   - `HALO_TLS` for `hb` can be empty (`#define HALO_TLS`), since single-thread frame drawing; avoid `__thread` if musl/zign toolchain concerns.
   - No DMA/band-splitting dependency inside halo_ui.cpp; band rendering logic is port's.
6. **Memory/footprint:** halo_ui.cpp has only small static state (finger/hold/springs; `HaloPager` caller-owned 8 dots ≈ sizeof(HaloItem)\*8 ~ 600 B; `item_clip` 24 B). Item arrays are app-owned; keep item pools compact on HiBy (no item heap allocations in halo_ui). ESP32 apps often allocate item pools in PSRAM; HiBy Linux has normal heap. No issue.

---

## 9. Evidence summary (confidence)

| Claim | Evidence | Confidence |
|---|---|---|
| 9 item kinds, HP_PARTS 11 is profiler table | `Halo.h:433`, `halo_internal.h:20-23`, `halo_frame_common.h:74` | High |
| Commit hashes state, damages old/new AABB, skips unchanged | `halo_ui.cpp:447-473`, `310-375`, `halo_frame_common.h:27-29` | High |
| `spacing` not in hash => spacing-only change not detected | `halo_ui.cpp:451-462` vs `Halo.h:311-314,442` | High (static) |
| No item hit-testing API; apps hit-test `halo_finger` themselves | full `halo_ui.cpp`; `Halo.h:369-388,431-473`; `player_rect.h:155-186`; `upager.h:197-201,357-362`; `halo_list.cpp:203-207`; `halo_nav.cpp:170-173` | High |
| Pointer-claim gesture ownership, held through release frame | `Halo.h:385-388`, `halo_ui.cpp:238-253`, `halo_list.cpp:130-150`, `halo_nav.cpp:95,225-228,320-323,672-673` | High |
| Springs are 60 Hz fixed matrix steps, `round(dt*60)` clamped 1..6, snap thresholds | `halo_ui.cpp:7-29` | High |
| 40 fps ⇒ spring step quantization / inconsistency vs dt-based timers | `halo_ui.cpp:19-29` + `docs/design/MEASURED-DISPLAY.md` (40.5 fps) | High for mechanism; exact visual impact unmeasured |
| Finger interpolation at `hf_finger_t`, 8 ms max extrapolation, 60 ms velocity window | `halo_ui.cpp:135-200`; port assignments `halo_s3_frame.h:527`, `halo_p4_frame.cpp:343`, `halo_web.cpp:468` | High |
| Hold-release filter constants and behaviour | `halo_ui.cpp:69-132` | High |
| Synthetic finger commands registered in `hu_begin` via `halo_command` | `halo_ui.cpp:256-300,644-648`; web `395` | High |
| Touch ring newest-first, cleared on lift | `Halo.h:355-361`; `halo_touch_ring.h`; `halo_web.cpp:185-227,486-495` | High |
| Web shim supplies coreID=1, cycle=µs*240 to compile | `studio/engine/shim/Arduino.h:107,141`; `halo_ui.cpp:496,543-548` | High |
| Pager fixed bottom y=448 & grey dots are watch-shaped | `halo_ui.cpp:595-642`, `Halo.h:475-491` | High |
| GT9XX touch coordinate → Halo logical mapping not defined in Halo core; must match display 180° | `docs/design/RE-FINDINGS.md` display section, `docs/re/p33-touch-input.md` (flip 360-x/480-y), `docs/design/MEASURED-DISPLAY.md`; static source has no GT9XX port | Medium-high (requires port decision/device verify) |

---

## 10. Open questions / things to verify or decide in PORT-SPEC

1. **Spring timing at ~40 Hz (high priority):** decide whether HiBy frame driver passes tick-quantized `dt` (e.g. alternate 1/60 and 2/60 to average 25 ms — but note update must be called only once per frame; `dt` passed to app should reflect elapsed time for timers and lists!) versus modifying spring stepping to interpolate fractional steps or running a fixed 60 Hz logical update multiple times per present. Need to reconcile `halo_list` inertia (`scroll += fling_v*dt`) and nav eased transitions vs springs. Static analysis cannot pick; test on device.
2. **`hf_finger_t` lead on HiBy:** measured partial present latency ~25 ms (blocking GET wait, `MEASURED-DISPLAY.md`), full ~86 ms. Choose lead (web −8 ms; board smoothed lead + 8 ms) and whether finger extrapolation should be >8 ms; otherwise finger visuals lag the frame that displays them by up to one frame. Also `update` runs before GET/START on port; coordinate frame time semantics with 40 Hz pacing.
3. **Touch transform GT9XX→Halo logical:** verify raw ABS_X/ABS_Y orientation vs fb 180° rotation; stock flips 360-x/480-y; Halo panel/port may already rotate output — need one consistent transform. Also GT9XX report rate/repeats: does it emit stationary repeats at ~100 Hz? If not, port should repeat samples (as web `web_frame` does) for velocity decay and `hold_track` `still` counter; verify with static driver docs/device later.
4. **`halo_touch_samples` timestamp epoch & monotonicity:** use CLOCK_MONOTONIC/US since boot truncated 32-bit for both `halo_us` and sample `t_us`; ensure strictly non-decreasing (avoid zero span in velocity). Note 32-bit µs wrap ~71.6 min; signed diffs in hold/touch work across wrap as long as differences <2^31 µs (~35 min); `halo_ms` 32-bit wrap ~49.7 days. Likely acceptable for player runtime but note.
5. **Spacing hash omission:** confirm no HiBy music UI changes `spacing` dynamically after first commit (or force `halo_damage_all()` / touch another field); if needed, patch belongs in Halo core (not allowed now) or app workaround.
6. **Hit-testing helper policy:** apps use explicit geometry; for HiBy touch targets maybe add a tiny helper under `app/halo/proposal/halo-ui-items/` for circle/rect hit + armed/tap pattern, but keep in app, not HALO core. Confirm required hit sizes/slop for GT9XX/electric pen? GT9XX single touch only.
7. **Pager bottom geometry:** `halo_pager_update` hardcodes `y=448` (watch 466 height); on HiBy 480 height it sits 32 px from bottom, perhaps fine for 1–8 dots; if music UI uses pager, consider copying layout into app or wrap with offset (no change to PopkaStudio). `HaloPager` dot colors are fixed grey/white, no accent; not critical.
8. **`hu_item_clip` and HI_EDGE / round-only paths:** compile fine on rect build (HALO_ROUND undefined); `halo_nav.cpp` takes rectangle paths; `HI_EDGE` primitive exists and bounds but is round-watch UI. HiBy minimal music sketch likely ignores edge/round nav features; still must link primitives (`halo_edge` draw primitive implementation part of draw-primitives item).
9. **Profiler on HiBy:** if enabled, `HALO_CPU_MHZ` should be actual CPU clock (X1000 CCLK 1008 MHz per `docs/re/k20-clocks.md`, or whatever frequency port runs at); `esp_cpu_get_cycle_count()` fallback using micros()×MHz may overflow 32-bit quickly (~4 s at 1008 MHz) but per-item subtraction wraps correctly; only meaningful if actual cycle counter or at least consistent. Default `hp_on=false`, so optional.
10. **Serial/commands:** failure println in synthetic command handlers requires `Serial`; HiBy port can provide stub `Serial` (like web shim) or not register command names used nowhere; `halo_command` registry itself is port-provided (web uses fixed 64 entries). Touch sample `halo_command` strings in Russian only in println; fine.
11. **`halo_item_commit` first-frame behavior:** default constructed `HaloItem{}` has `shown=false`, `b={0,0,-1,-1}`, `hash=0`; first visible commit computes bounds and damages new only. Vanishing item damages old bounds even if alpha reduced to 0.004 boundary; tiny alpha changes > hash quantization (alpha*512) trigger redamage; apps fading alpha every frame redamage full item box every frame — expected but on HiBy full-screen fades are expensive (~86 ms full copy; keep fades local or use dim-on-black).
12. **Open: `halo_item_draw` with `shown=false`** returns without damage; caller can call draw on hidden items safely. On visibility frame, `draw` uses new fields; old area was blacked by port's band clear before draw (yes frames clear damage area to black, `halo_web.cpp:172-173`; S3 clear_part). So old bounds damage is enough to clear old pixels, assuming background is black (Halo UI assumes black backdrop; items/underlays redraw as needed in band). Port must clear damaged spans to black before `draw()` as Halo engines do (for opaque composite over black; any non-black app background must redraw itself). Important assumption to carry to HiBy: Halo item damage assumes **black screen background**; solid backgrounds must be items/painted each frame in the same band (they will be redrawn because `m_draw()` runs whole draw() for each damaged span). Mention in port spec.
13. **Potential bounds under-coverage for text with `spacing`/ellipsis?** `halo_text_fit_width` is used by bounds, presumably matches draw; `bounds` adds 2 px; verify draw-primitives implementation of `halo_text_fit_width` accounts for spacing and ellipsis width; if not, text can leave stale pixels when string shortens? When string changes, old b damages old width, new b damages new width; old b computed using old hash/width → okay if `halo_text_fit_width` matches render. Cross-check draw-primitives; static medium-high confidence.
14. **`clip_draw` per-core state:** in multi-threaded band draw on two cores, each core has its own `item_clip` row; `hu_item_clip` called by nav draw must be called on each core or nav's draw runs on both; on HiBy single-core there is only one used row; if port uses worker threads for bands, ensure clip is set per worker or disable clip. `hu_item_clip` is called only in the round-transition draw path (`halo_nav.cpp:986-988`, before the `#else // прямоугольный экран` branch at ~992), so the rectangular HiBy build does not exercise it; single core no issue anyway.

---

## 11. Proposal notes

Written separately (no PopkaStudio changes) under `app/halo/proposal/halo-ui-items/NOTES.md`:
- portability shim checklist for compiling `halo_ui.cpp` on HiBy (single-core coreID/cycle stubs, Serial stub),
- touch sample ring + timestamping contract for GT9XX evdev,
- 40 Hz spring/frame timing options,
- hit-testing helper pattern proposal (rect/circle hit with slop, press-arm/tap-act, claim ownership) for the music UI,
- HiBy item-usage guidance (small dirty boxes, on_black/dim, avoid full-screen fades, spacing workaround).
