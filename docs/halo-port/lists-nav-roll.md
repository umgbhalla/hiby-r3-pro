# Halo lists / roller / nav kit — static map for the HiBy R3 Pro port

Work item **4** of `docs/halo-port/SWARM-BRIEF-2.md` (role `halo-lists-nav-roll`).
Static read-only analysis of `~/hub/PopkaStudio` at commit `5b28ecd`. No device, no build, no
writes in PopkaStudio. Paths below are relative to `~/hub/PopkaStudio` unless stated otherwise.

Files covered:
- `lib/Halo/src/halo_list.cpp` (207 lines) — Wear-OS TransformingLazyColumn-style card list
- `lib/Halo/src/halo_roll.cpp` (192 lines) — rolling/odometer text
- `lib/Halo/src/halo_nav.cpp` (1056 lines) — screen stack + face/sheet/over transitions
- `lib/Halo/src/Halo.h` (789 lines) — public API declarations / structs (the kit's contract)
- `lib/Halo/src/halo_ui.cpp` (648 lines) — springs/ease/rubber/finger + item commit + legacy `HaloPager`
- `lib/Halo/src/halo_internal.h` — internal hooks used by nav/roll/list and provided by core/port
- `firmware/PopkaWatch/upager.h` (743 lines) — **round-only** paged app screens (Wear OS 6 style)
- `firmware/PopkaWatch/ui.h` (478 lines) — **round-only** settings-page kit (rows, switches, edge button, glow)
- call sites: `gallery.h` / `gallery_rect.h`, `face.h`, `radio.h`, `radioapp.h`, `muapp.h`,
  `sysset.h`, `clocks.h`, `recapp.h`, `wxapp.h`, `launcher.h`, `settings_rect.h`, `player_rect.h`,
  `wxscreen_rect.h`, `shade_rect.h`, `PopkaWatch.ino`, `src/halo_assets.h` (fonts)

Confidence labels used: **observed** = literal code/constant, **inferred** = derived from code,
**unmeasured** = needs device or runtime measurement.

---

## 0. Executive summary (what matters for the HiBy 360×480 portrait rect board)

1. **The three core files are board-agnostic and compile for a rectangle.** `halo_list.cpp`,
   `halo_roll.cpp`, `halo_nav.cpp` are part of `lib/Halo`; the board only supplies `HALO_W`,
   `HALO_H`, `HALO_PX`, `HALO_ROWS`, and optionally `HALO_ROUND`/`HALO_COMPACT`. **observed**
2. **`ui.h` and `upager.h` are round-only** — literally wrapped in `#ifdef HALO_ROUND` from
   `ui.h:11` / `upager.h:10` to `ui.h:478` / `upager.h:743`. With no `HALO_ROUND` on HiBy they
   expand to nothing. They also depend on PopkaWatch sketch globals (`GL_ITEM_W`, `GL_HEAD_H`,
   `nav_scr`/`nav_stub`/`NAV_LEVELS`, `fc_time`, `gl_*` fonts, `DP`, `util` macros). **observed**
3. **What the rectangular reference board uses instead** is directly reusable for HiBy:
   - one-page-as-one-list-item scrolling (`gallery_rect.h:248`: `halo_list_init(list, {page}, 1, 0, HALO_H, false)`,
     geometry drawn at `q.y + list.scroll`, `gallery_rect.h:258,268`),
   - `HaloList` inside app screens (`radio.h` lists, `gallery.h` round list),
   - `HaloRoll` for temperature/time digits (`gallery_rect.h:138,143-145`),
   - `halo_nav_open` + `HaloScreen` stack (`face.h:1357-1381`, `radio.h:1117,1270`),
   - direct scalar/row layouts (`settings_rect.h`, `player_rect.h`, `wxscreen_rect.h`, `shade_rect.h`).
     **observed**
4. **Rectangular navigation path is a different, cheaper transition set than round** (both live in
   `halo_nav.cpp` under `#ifndef HALO_ROUND`):
   - open/back = Material **shared axis X**, 30 px shift, 0.30 s open / 0.26 s close / 0.16 s return,
     no scale, no cover card, no full-frame damage (`halo_nav.cpp:806-820`).
   - open-from-element = grow box spring response 0.36 s (`halo_nav.cpp:237-243, 781-805`) which calls
     `halo_damage_all()` every frame of the grow → **full-frame redraws** (`halo_nav.cpp:804`).
   - face↔main sheet = Material shared axis Y, 40 px shift, 0.38 s (`halo_nav.cpp:643-650, 861-871`).
   - swipe-back = left-edge drag, 60 px edge zone, 280 px full travel, settle at 1/3 or 700 px/s
     (`halo_nav.cpp:86,126-127,722-742`).
   **observed**
5. **HiBy display constraint intersects the nav/list kit at damage size.** Halo sends only damaged
   rows; but:
   - any rect grow transition calls `halo_damage_all()` per frame (`halo_nav.cpp:804`) → full-frame
     path, measured ~11.2 fps on HiBy (`docs/design/MEASURED-DISPLAY.md`) **inferred**
   - a scrolling `HaloList` moves nearly every visible row's item every frame; each
     `halo_item_commit` damages old + new item boxes (`halo_ui.cpp:447-479`), so the per-frame
     damage union is close to the whole list viewport (not a 40×40 rect) → expect between ~11 and
     ~40 fps; must be measured at 360×480 with a real list. **unmeasured**, see §8.
6. **Do not regenerate/reimplement the list/roll/nav physics** — they are self-contained and already
   tested on rect boards (s3_lcd4b 480×480, wt32sc01p 480×320/320×480). Port the files as-is and
   implement only the core/port symbols they call (§6). **inferred/observed**

---

## 1. Public API surface

### 1.1 Lists — `Halo.h:493-532`, implementation `halo_list.cpp`

```c
#define HALO_LIST_MAX 24
struct HaloListFx { float top, s, a_bg, a_c; };
struct HaloList {
  int n;
  float h[HALO_LIST_MAX], cum[HALO_LIST_MAX], total;
  float top, bottom;      // resting top of first item; lowest allowed bottom of last
  float gap, edge;        // default 8 px gap, 0.6 scale at edge
  bool header;            // item 0 is header: never shrinks, fades only at lower edge
  float width;            // item width px (0 = unknown -> no circular chord clamp)
  float scroll;           // top of first item before layout
  float fling_v;
  bool flinging, back_on, moving;
  HaloSpring back; HaloSpringK back_k;
  float g_start, g_ref, last;
  HaloListFx fx[HALO_LIST_MAX];
};

void  halo_list_init(HaloList &l, const float *heights, int n, float top, float bottom,
                     bool header = false);                      // halo_list.cpp:52
void  halo_list_reset(HaloList &l);                             // :121
void  halo_list_update(HaloList &l, float dt, bool take_touch = true,
                       bool clamp_top = false);                 // :126
static inline float halo_list_min(const HaloList &l);           // Halo.h:524
float halo_list_progress(const HaloList &l);                    // halo_list.cpp:194
float halo_list_visible(const HaloList &l);                     // :199
static inline bool  halo_list_item_visible(const HaloList &l, int i); // Halo.h:529
int   halo_list_hit(const HaloList &l, float y);                // halo_list.cpp:203
```

State flow (implicit contract for callers): `halo_list_init` lays out immediately
(`halo_list.cpp:68`) so the list can be used before its first update; caller draws from `fx[i]`
(`top`, `s`, `a_bg`, `a_c`) using `halo_list_item_visible`; `halo_list_hit` maps screen `y` to item
index; `halo_list_update` must run after `halo_finger_update()` in `update(dt)` (Halo.h:521-522).

### 1.2 Roller text — `Halo.h:534-585`, implementation `halo_roll.cpp`

```c
#define HALO_ROLL_MAX 16
struct HaloRollCell {
  uint32_t code, old;     // current letter, leaving letter (0 none)
  HaloSpring x;           // left edge from anchor px
  HaloSpring t;           // change progress 0..1
  float wait;             // cascade delay seconds
  HaloItem in, out;       // two HI_MASK items per cell
};
struct HaloRoll {
  const HaloFont *font;
  int8_t align = 1, spacing = 0;     // 0 left, 1 center, 2 right
  float mid = 0;                     // halo_text_mid
  float rise = 0;                    // vertical travel; 0 -> 0.4 digit height
  float stagger = 0.07f;             // per-letter cascade delay, total capped at 0.3 s
  bool tabular = false;              // fixed digit cell; set before init
  float cell = 0;                    // computed by init
  bool ink = false;                  // align by actually inked glyph edges; set before set
  int n = 0;
  HaloSpring w;                      // animated line width
  HaloRollCell c[HALO_ROLL_MAX];
};

void  halo_roll_init(HaloRoll &r, const HaloFont &f, const char *mid_ref,
                     int align = 1, int spacing = 0);           // halo_roll.cpp:48
void  halo_roll_set(HaloRoll &r, const char *s, bool animate = true); // :68
void  halo_roll_update(HaloRoll &r, float dt);                  // :117
void  halo_roll_layout(HaloRoll &r, float x, float y, uint32_t color, float alpha,
                       const HaloItem *on, const HaloView &v);  // :174
void  halo_roll_draw(const HaloRoll &r);                        // :190
static inline float halo_roll_width(const HaloRoll &r);         // Halo.h:578
bool  halo_roll_busy(const HaloRoll &r);                        // halo_roll.cpp:145
bool  halo_roll_ink(const HaloRoll &r, float &x0, float &x1,
                    int from = 0, int to = HALO_ROLL_MAX);      // :132
```

`halo_roll_layout` takes `(x, y)` = anchor by `align` and **middle of glyphs**; it commits each
cell's in/out `HaloItem`, so draw is `halo_roll_draw` only (Halo.h:538-542).

### 1.3 Navigation — `Halo.h:587-691`, implementation `halo_nav.cpp`

Types:
- `struct HaloView { float x, y, s, a; bool over; }` (`Halo.h:595-598`) — screen view: shift, scale
  around screen center, brightness; `over` = composited over non-black (use alpha blending).
  `halo_view_x/y` (`Halo.h:599-604`), `halo_view_commit(it, v)` (`Halo.h:608`; impl
  `halo_nav.cpp:157-162` — mutates `it.x/y/scale/alpha`, clears `on_black/on` when `v.over && a<1`).
  **Caller must reset non-view item fields every frame** (Halo.h:605-607).
- `struct HaloScreen { void (*enter)(); void (*update)(float); void (*layout)(const HaloView&);
  void (*draw)(); bool opaque; uint8_t home; const HaloList *(*main_list)(); }`
  (`Halo.h:609-622`). `opaque` avoids the round cover card; `home` = `HALO_HOME_DOWN/UP/BOTH`
  (`Halo.h:623-627`); `main_list` hands a downward drag of the root list to the face sheet
  (`halo_nav.cpp:560, 623-637`).
- `enum { HALO_FX_ZOOM, HALO_FX_FADE, HALO_FX_SLIDE, HALO_FX_COUNT }` and
  `extern const char *const HALO_FX_NAME[]` (`Halo.h:649-655`, `halo_nav.cpp:128`).

Functions (Halo.h → impl `halo_nav.cpp`):
| API | line (Halo.h / int) | Purpose |
|---|---|---|
| `halo_nav_begin(const HaloScreen &home)` | 630 / 174 | set main screen, init springs, register `back` command |
| `halo_nav_face(const HaloScreen &face, float zone=90)` | 637 / 274 | set clock/face under main; `face` zone px; registers `face` & `back` |
| `halo_nav_on_face()` | 638 / 298 | face visible and settled |
| `halo_nav_side(bool)` | 642 / 286 | horizontal (left/right) main gesture instead of vertical |
| `halo_nav_bottom_back(bool)` | 644 / 290 | enable/disable bottom-edge dismissal |
| `halo_nav_to_face(bool)` | 645 / 294 | command-style move to face / main |
| `halo_nav_face_open(const HaloScreen&, uint8_t fx, float x, float y, float w, float h)` | 656 / 309 | screen over face, from element box; only when on face |
| `halo_nav_pull()` | 657 / 326 | current drag pull px (over/sheet) |
| `halo_nav_open(const HaloScreen &s)` | 660 / 218 | push screen on main stack (max `NAV_MAX=4`) |
| `halo_nav_open_from(const HaloScreen&, float x, float y, float w, float h, float r, uint32_t color)` | 661-666 / 237 | **rect only**: grow screen out of element |
| `halo_nav_back()` | 667 / 246 | back command |
| `halo_nav_back_to(int d)` | 670 / 250 | close down to level d (only when top settled) |
| `halo_nav_back_zone(float x)` | 671 / 258 | left-edge back width (default 60 px) |
| `halo_nav_update(float dt)` | 672 / 688 | per-frame: over, sheet, active screen, transitions, views, layouts |
| `halo_nav_draw()` | 673 / 1018 | per-band draw (uses `hb`) |
| `halo_nav_at_home()` | 674 / 262 | main visible/settled |
| `halo_nav_depth()` | 675 / 266 | open screens above main |
| `halo_nav_over()` | 676 / 270 | over-face screen exists (incl. opening/closing) |
| `halo_nav_ambient(float k, const HaloView &v, bool face=true)` | 683 / 145 | Always-On/dim overlay for whole nav |
| `halo_nav_home(bool power_button)` | 684 / 482 | animated go-to-face for hardware Home |
| `halo_nav_open_apps()` (round only) | 686 / 506 | power-button Apps corner transition |
| `halo_nav_home_now()` | 691 / 519 | instant face, close stack and over, call main enter |

### 1.4 Legacy pager (core, still available on rect) — `Halo.h:475-491`, impl `halo_ui.cpp:594-642`

```c
struct HaloPager { int count=1, page=0; HaloSpring off; bool drag=false; HaloItem dots[8]; };
void  halo_pager_begin(HaloPager &p, int count);                 // 1..8 pages, dots HI_CIRCLE
void  halo_pager_update(HaloPager &p, float dt, bool enabled=true); // horizontal drag + spring
static inline float halo_pager_x(const HaloPager &p, int i);      // (i - off.x) * HALO_W
static inline bool  halo_pager_visible(const HaloPager &p, int i); // |i-off.x| < 0.999
void  halo_pager_go(HaloPager &p, int page);
void  halo_pager_draw(const HaloPager &p);                        // 2D dots at y=448, pitch 14
```
Not referenced anywhere in `firmware/PopkaWatch` (grep: only Halo.h + halo_ui.cpp). Superseded by
`upager.h` on round boards; usable as a minimal page-dot widget on HiBy if wanted. **observed**

### 1.5 `ui.h` / `upager.h` (firmware, round-only)

Both files' entire bodies are inside `#ifdef HALO_ROUND` (`ui.h:11` … `ui.h:478`;
`upager.h:10` … `upager.h:743`). They are static-header "kits" included by `sysset.h`
(`sysset.h:12-13`, itself under `#ifdef HALO_ROUND`) and then by apps (`radioapp.h:403-407`,
`muapp.h:224-234`, `clocks.h:496-508`, `recapp.h:261-301`, `wxapp.h:428-435`, `launcher.h:142-184`).
On a rectangular board `POPKAWatch.ino` compiles them out; the rectangular apps use
`*_rect.h` variants instead. **observed**

---

## 2. `halo_list.cpp` — Wear-OS card list

### 2.1 Model and constants
- Ported from owner's AmoledWear `wear_core.cpp` / `TransformingLazyColumn` with explicit numbers
  (`halo_list.cpp:1-10`): finger 1:1, inertia, rubber past ends, spring back, cards shrink to 0.6
  and fade near circle edge.
- Constants `DOCK_ZONE 80`, `DOCK_SOFT 350`, `DOCK_FAST 1500` px/s (`halo_list.cpp:17-19`).
- `EASE_LIST` built once on first init, cubic bezier `(0.3, 0, 0.7, 1)` (`:15, 53-55`).
- Init (`:52-69`): `n = min(n, 24)`; `gap=8`; `edge=0.6`; `top/bottom` rest bounds; `cum[i]`
  prefix sums; `total = sum(h+gap) - gap` (note: for `n == 0` this underflows to `-gap`, not
  guarded — callers always pass ≥1); `scroll=top`; `last=-1e9`; immediate `layout`.
- Edge transform `fx_at` (`:72-94`):
  - `rel = bottom/H - top/H`; transition start `line = 0.40 + 0.20*clamp01((rel-0.15)/0.30)`,
    capped `(1+rel)/2` (`:75-76`); `edge = min(bf, 1-tf)`; `e = EASE_LIST(edge/line)` (`:77-78`).
  - `s = edge + (1-edge)*e` (min 0.6), `a_bg = 0.5 + 0.5*e`, `a_c = a_bg²` (`:79-83`).
  - If `l.width > 0`: also clamps `s` by the screen circle's chord: `yc = centerY - H/2`,
    `chord = 2*sqrt(R²-yc²)-16`, `s = min(s, max(0.3, chord/width))` (`:84-88`). On rectangle
    `width` stays 0 (init does not set it) so **no circle-chord shrink** — matches comment in
    `gallery_rect.h:5-7` ("a rectangle has no circle to follow"). **observed**
  - Item 0 with `header=true`: `s=1`; `a_bg=a_c=1` while fully on screen (`:89-92`).
- Layout from an **anchor** = item whose original midpoint is closest to screen center
  (`:96-102`). Anchor top `ya = base + cum[a]`; `fx[a]` at raw slot; items below stack at
  `ceil(s*h)+gap` (scaled height rounded up); items above stack downward from `ya - gap` and set
  `fx[i].top = yb - ceil(s*h)` (`:104-118`). Collapsed items (`h <= 0.5`) contribute no gap
  (`:103`). So offsets/layout are order-dependent on anchor; large single-item pages stay scale 1
  and `fx[0].top == scroll`.
- `halo_list_reset` (`:121-124`): scroll=last=top, zero fling/back/moving, relayout.

### 2.2 Update / gesture / physics (`halo_list_update`, `:126-192`)
- `mn = min(top, list_min(l))` where `list_min = bottom - total` (`Halo.h:524-526`).
- Finger stop: `f.pressed` clears flinging (`:129`).
- If `f.drag_start && !f.horiz && take_touch && halo_finger_claim(&l)`: claim gesture; compute
  `g_start` such that grabbing mid-back-spring continues without jump, using `rubber_inv`
  (`:45-48`, `:130-139`); call `halo_heavy()` on the claim frame (`:138`).
- While owner: raw drag `g_start + f.y - g_ref`; rubber past top/bottom unless `clamp_top`
  (`:140-143`); on release sets `fling_v = f.vy` (`:144-146`). `clamp_top=true` reserves overscroll
  at top for the parent (used by gallery at depth 0: `gallery.h:265`) — vel past top at release
  is not flung.
- Fling: friction `exp(-dt*3.2)` (time constant ~0.31 s) (`:163-165`); enters edge docking when
  within `DOCK_ZONE=80` px of either end and predicted arrival speed
  `ve = v - 3.2*d` is `0 < ve < 1500` (`:151-162`): smoothstep `u` from 350..1500 decides
  overshoot `over = u²(3-2u)*ve/60.8`, spring frequency solved by bisection so critical spring
  overshoots exactly `over` (`dock_w`, `:30-39`; `dock_over`, `:23-28`). Otherwise crosses edge and
  springs back with `back_k(v)` = critical spring response 0.42→0.28 s by speed (`:41-43`,
  `:166-170`). Stops when |v| < 8 (`:171-173`).
- Released past edge with no fling → back spring `back_k(0)` (`:174-178`); spring run and exact
  settle thresholds 0.05 px / 2 px/s (`:179-183`).
- `moving = |scroll - last| > 0.01`; on transition to moving calls `halo_heavy()` once (`:184-190`).
- Always calls `layout(l, l.scroll)` at end (`:191`).

### 2.3 Sizing/status helpers
- `halo_list_progress` = `(top - scroll)/(top - min)` clamped (`:194-197`) — scrollbar fraction.
- `halo_list_visible` = visible fraction `(bottom-top)/max(total,1)` clamped (`:199-201`).
- `halo_list_hit(l, y)`: first item with `fx[i].top <= y <= fx[i].top + h[i]*fx[i].s` (`:203-206`).
- `halo_list_item_visible` (`Halo.h:529-531`): `h>0.5 && a_bg>0.004 && top<H && top+h*s>0`.

### 2.4 Dependencies
`halo_finger`, `halo_finger_claim`, `halo_spring/set/run`, `halo_ease_make/ease`, `halo_rubber`,
`halo_clamp01`, `halo_floor`, `halo_heavy`, `HALO_W/H`, `min/fmaxf/fabsf/expf/sqrtf`, `auto`/lambda.

### 2.5 Rectangular use patterns observed
- **Single tall page item** (`gallery_rect.h:248`): `halo_list_init(..., heights={page}, n=1,
  top=0, bottom=HALO_H, false)`, cards positioned at `q.y + g.list.scroll` (`:268,286`), hit test
  manually against `page.scroll` (`:261-265`), scrollbar from `halo_list_progress/visible`
  (`:273,374`). Same finger/inertia/rubber as round, no edge shrink. This is the cheapest and
  already-proven rect pattern for HiBy lists.
- **Per-item list** (round gallery `gallery.h:205,262-295`, radio `radio.h:973,1040-1055,1129,1153`,
  `ui.h:159-168,282-355`, `upager.h:97-110,522-532`): caller derives each item's geometry from
  `fx[i]`; for radio lists the bottom stops above an edge button (`radio.h:925-937,973`).

---

## 3. `halo_roll.cpp` — rolling/odometer text

- Header comment (`halo_roll.cpp:1-10`): per-cell old/new letter with one spring `t` (0→1) and
  slight overshoot; old moves up `rise` and fades in first half; new comes from below by `rise` and
  fades in over first 60 %; cascade from rightmost changed letter when several change; widths move
  with a second spring; each letter is its own `HaloItem` (HI_MASK) so only changed letters are
  damaged/sent. **observed**
- Springs (`:15-23`): `K_T = halo_spring(0.55, 0.78)` (~0.3 s settle, ~2 % overshoot);
  `K_X = halo_spring(HALO_M3X_DEFAULT)` = (0.336, 0.75) (`Halo.h:408`).
- Metrics (`:26-35`): advance = glyph adv, or fixed `cell` for tabular digits; ink start =
  digit centered in cell if tabular else glyph `ox`; used for pen and ink alignment.
- `halo_roll_init` (`:48-66`): `mid = halo_text_mid(f, mid_ref)`; computes max digit advance into
  `cell`; default `rise = 0.4 * digit height` (or font ascent if no '0'); zeroes `w`, cell codes/old,
  cells' `x=0, t=1`. Preserves pre-set `align/spacing/rise/stagger/tabular/ink` fields (init does
  not reset `rise` if already >0, nor `tabular`/`ink`). **observed**
- `halo_roll_set` (`:68-115`): decode UTF-8 up to 16 cells; compute pen positions and line width
  `w`; alignment anchor by `align/2`; if `r.ink` (must be set before calling) compute left from
  ink extents; `changed` count over max(old n, new n); `stagger = min(r.stagger, 0.3/(changed-1))`
  when >1 changed (`:89-93`); iterate right→left assigning cascade order (`:95-111`); fresh cells
  (empty before) slide-in x is snapped (no horizontal slide) but still roll in; `animate=false`
  sets final state with no spring; `r.n = max(n, old n)` keeps leaving cells until they finish;
  width target `w` (`:112-114`).
- `halo_roll_update` (`:117-130`): runs `w` and every cell `x` with `K_X`, `t` with `K_T`;
  `wait` countdown gates `t.target=1`; clears `old` when `t` settled; trims `n` to last live cell.
- `halo_roll_ink` (`:132-143`): ink x-range of final (target) positions, optional cell range
  `from..to` (used for splitting digits in world clock `sclock.h`, weather `wxscreen.h:253-254`).
- `halo_roll_busy` (`:145-150`): true while `w` moving >0.05 px, any `old`, `t != 1`, or `x` moving.
- `put` (`:157-172`): configures `it` as `HI_MASK`; on solid pill (`on && on != &halo_black &&
  !blend`) mixes color toward pill color and keeps alpha instead of relying on "on black" dimming;
  otherwise alpha × k; commits via `halo_view_commit(it, v)`.
- `halo_roll_layout` (`:174-188`): top = `y - mid`; if busy and `v.s >= 0.999` sets
  `halo_subpixel = true` (fractional-y text for steady motion); for all 16 cells:
  `t = c.t.x`, `k_in = clamp01(t*1.6)` (fade-in over 0..0.625), `k_out = clamp01(1 - t*2)`
  (old gone at half), blend flag when in and out both visible (`:184`); new at `top + (1-t)*rise`,
  old at `top - t*rise`. Loop covers all `HALO_ROLL_MAX` cells; empty cells commit alpha 0.
- `halo_roll_draw` (`:190-192`): draws `out` then `in` for every cell.
- Used by: face clock/temp (`face.h:599-619,795,961-1000,1093-1099`), weather pages both round
  (`wxscreen.h`) and rect (`wxscreen_rect.h:241-242,332`), square/rect gallery temperature
  (`gallery_rect.h:138-145`), world clocks (`sclock.h`), scribble etc. **observed**

---

## 4. `halo_nav.cpp` — Wear-OS 6 navigation

### 4.1 State and screens
- `enum { V_HOME, V_TOP, V_OPEN, V_BACK }` (`:53`); stack max `NAV_MAX 4` open screens
  (`:57`), plus root `scr[0]` = main home screen (`:58-60`). `depth` = count above root.
- `scr[0]` set by `halo_nav_begin(h)`; optional face (`face`) set by `halo_nav_face(f, zone)` drawn
  under everything; optional over-face screen (`over`) opened by `halo_nav_face_open` with transition
  `fx` from element box; `HaloView` views for face/main/top/over.
- Static globals (not reentrant; one nav instance per process): views, springs, cover items,
  gesture owners (`nav_owner`, `sheet_owner`, `over_owner`), command flags `cmd_back`, `cmd_face`.
  **observed**
- `halo_nav_begin` (`:174-196`): builds spring constants from Compose stiffness via `halo_stiff`:
  in slide 300/0.8, in scale 500/1, in fade 1500/1, out scale 150/1, out slide 200/0.8, out fade
  1400/1, done 1500/1 (`:183-189`); round cover `HI_CIRCLE`; registers `halo_command("back", ...)`
  (`:195`). Rect constants: `K_GROW = spring(0.36,1)`, `E_AXIS = cubic-bezier(0.2,0,0,1)`
  (`:191-192`).
- `halo_nav_face` (`:274-284`): sets face+zone, `sheet` spring to 0 (face), over springs:
  in (0.45,0.9), out (0.38,1), pull (0.3,1) (`:277-279`), registers `face` and `back` commands
  (`:282-283`), calls `face.enter`.
- Back command handler `on_back` just sets `cmd_back=true` (`:165-167`).

### 4.2 Stack operations
- `halo_nav_open(s)` (`:218-234`): refuses unless currently HOME/TOP (or finishes open tail via
  `finish_open` when V_OPEN and past `open_late`) and `depth < NAV_MAX`; pushes `scr[++depth]`;
  calls `enter`; calls `update(0)` with finger owner temporarily masked to `nav_owner` so the
  tap frame's finger is not passed to new screen; resets all transition springs to 0, sets
  `view=V_OPEN`.
- `halo_nav_open_from(...)` (rect only, `:237-243`): calls open, stores element box and color,
  `grow_on=true`, `t_grow` spring 0→1.
- `halo_nav_back()` (`:246-248`): sets `cmd_back`.
- `halo_nav_back_to(d)` (`:250-256`): only when `view==V_TOP` and `0 <= d < depth`; hides
  intermediate levels' layouts immediately, moves top into `scr[d+1]`, sets `depth=d+1`, sets
  `cmd_back` so top closes with normal transition. **observed**
- `halo_nav_back_zone(x)` (`:258-260`); `halo_nav_at_home` (`:262-264`) = V_HOME and (no face or
  face settled target 1 and sheet > 0.5); `depth()`/`over()` getters.
- `over_forget` (`:303-307`): hide over layout, reset over, clear over springs.
- `halo_nav_face_open(s, fx, x,y,w,h)` (`:309-324`): if previous over is closing past half,
  forget it; only allowed when on face; sets over, `fx` clamped/validated, `over_s = max(w,h)/W`,
  springs q 0→1, `enter`, temp masks finger to `over_owner`, `update(0)`.
- `halo_nav_home(power_button)` (`:482-503`): animated return to face (`HOME_SECONDS 0.30` at
  `:102`, `home_return`); with no face falls back to `halo_nav_home_now`. `halo_nav_home_now`
  (`:519-535`): instant close over+stack, face sheet→0, face_arrived, view HOME, `halo_damage_all`.
- `halo_nav_ambient(k,v,face)` (`:145-150`): overlay brightness/scale view for Always-On/dim; sets
  `amb_face/amb_morph` on k leaving 0; `halo_heavy` when starting/ending.

### 4.3 Per-frame order (`halo_nav_update`, `:688-930`)
1. `over_update(dt)` (`:347-395`) if over exists; else `sheet_update(dt)` (`:551-668`) for
   face↔main; `main_on = !has_face || (!over_update && sheet_update)` (`:690`).
2. Active view:
   - `V_HOME` → `scr[0].update(dt)` (`:694-697`)
   - `V_TOP` → `top_frame(dt)` (`:671-686`): edge back / cmd_back starts `V_BACK` (hides? no,
     computes `back_p`), else `scr[depth].update(dt)`
   - `V_OPEN` → progress transition (`:701-720`): rect: `t_grow` spring or `ax_t += dt/AX_OPEN_S`;
     then `top_frame(dt)` when `open_late()` (rect: `grow_on ? t_grow.x > .95 : ax_t > .8`,
     `:202-204`); round: slide/scale/fade springs settle → V_TOP
   - `V_BACK` → drag or finish transition; on completion hide top layout (`{0,0,1,0}`), `depth--`,
     set `view = depth ? V_TOP : V_HOME`, call new active update (`:722-767`).
     Rect back: drag progress `(f.x-f.x0)/OVER_TRAVEL` (280 px); release `halo_land(p, f.vx, 0.33,
     700, true)`; after release time-based `AX_CLOSE_S` / `AX_RETURN_S` with `E_AXIS` (`:727-742`).
     Round back: drag over `HALO_W - f.x0`, release threshold half / 1600 (800 dp/s at DP 2),
     `K_DONE` spring (`:744-753`).
3. Build views for active state (`:769-840`):
   - Round V_OPEN/V_BACK: `T` slide/scale/fade values; clip + cover circle; `halo_damage_all()`;
     `settle_frame`.
   - **Rect V_OPEN/V_BACK** (`#ifndef HALO_ROUND`, `:780-821`):
     - grow: computes box/rounding/color/cover item, `v_home/v_top`, `clip=true`,
       `halo_damage_all()` per frame (`:804`), `settle_frame=true`;
     - shared axis X: `e = E_AXIS(ax_t)` (open) or `back_p.x`; `a = clamp01(e/.35)`,
       `b = clamp01((e-.35)/.65)`; lower leaves `-30px` fading over first 35 %, top enters
       `+30px` fading from 35 % (`:813-817`); `cover.alpha=0`, `halo_subpixel=true`,
       `settle_frame=true`. **No `halo_damage_all` here.**
   - Other (rect HOME/TOP, or round else): views set to identity/hidden; `settle_frame` causes one
     `halo_damage_all()` frame after transition (`:835-840`).
4. Face/main sheet views (`:845-890`): if face exists: p=0 face only; p=1 main only; else round
   fades/scales; **rect: shared axis Y** (`sheet_in ? p : 1-p`, `e/0.35` out, `(e-0.35)/0.65` in,
   `SH_SHIFT=40px`, shift by `sheet_dir`; no scale) (`:861-871`); over screen views composed via
   `over_views` (`:398-467`) with `HALO_FX_ZOOM/FADE/SLIDE`; `halo_subpixel` when moving.
5. `halo_heavy()` once when any nav movement starts (`:895-898`).
6. Ambient view over all four views (`:902-912`), clip cover placement (`:914-917`), call
   `face.layout(v_face)`, lower screen(`scr[depth?depth-1:0].layout(v_home)`), top
   `scr[depth].layout(v_top)`, over layout; commit cover items (`:918-929`).

`halo_nav_update` runs **before** the frame draw, after `halo_finger_update` (PopkaWatch.ino:91,99).

### 4.4 `over_update` details (`:347-395`)
- Bottom-back gesture: vertical up-swipe starting in bottom `OVER_ZONE=70` px, only when over open
  (`over_q.target > .5`), claims `over_owner` (`:354-356`).
- Side-back if `nav_side || !nav_bottom_back`: left-edge horizontal drag (`edge_back`: `drag_start
  && horiz && f.x > f.x0 && f.x0 < back_zone`) (`:169-172, 357-359`).
- `cmd_back` closes (`:360-363`).
- Drag maps `OVER_TRAVEL=280 px` to q from 1→0; release `halo_land(-q.x, velocity, -0.67, 700)`
  decides close vs return (`:375-378`); springs `K_OVER_IN/OUT`; over `update` called when
  target 1 and q > .5 and not dragging (`:390`); `over_forget` at rest q=0 (`:393`).
- `over_views` (`:398-467`): ZOOM grows from element box (`over_s`, center lerp, `lift = .25*pull`);
  FADE fade-through (old fades first 35 %, new enters after, scale .92→1); SLIDE moves whole screen
  up `0.3*H`; closing mirrors; `over_cover` black card for ZOOM only. Rect uses same `over_views`.

### 4.5 Sheet (face↔main) details (`sheet_update`, `:551-668`)
- If no main: face.update runs always (`:553-557`).
- Gesture: on face swipe up anywhere (or sideways if `nav_side`); on main/open screen uses
  `home_gesture` (`:540-546`): `HALO_HOME_DOWN` from top `face_zone` px, `HALO_HOME_UP` from bottom
  70 px, or both (`halo_nav_bottom_back` gates up); `scr[depth].home` configurable, default DOWN.
- Root list hand-off (`:560, 623-637`): if main is open, `scr[0].main_list()` returns a `HaloList*`;
  `list_owns` while finger owner is that list and pull beyond list top (`g_start+f.y-g_ref-list->top`)
  drives sheet down instead of list rubber (`:624-637`), dismiss if released with
  `f.vy >= -700 && (pull > 280/3 || (pull > 24 && f.vy > 700))`; `clamp_top=true` in root list's
  update reserves that drag.
- `cmd_face` (`:588-599`) driven by `halo_nav_to_face` / command `face`.
- Drag maps 280 px to sheet 0..1 with rubber/clamp; release `halo_land(..., 0.33, 700)` (`:600-622`).
- Rect settle is time-based `SH_S=0.38` with `E_AXIS` (`:643-650`), round uses `K_OVER_IN/OUT`
  spring (`:651-653`).
- `sheet_pull` tracks bottom pull for page-dot stretch (`halo_nav_pull()`); used by weather pager
  (`wxscreen_rect.h:301`, `wxscreen.h:379`) and power/shade.

### 4.6 Draw (`halo_nav_draw`, two variants)
- Round (`:932-989`): band-aware circle clipping (`band_under`), face + over_cover + over, lower
  screen clipped by active circle (`halo_clip_circle`), cover, top screen clipped by item circle
  (`hu_item_clip`). Uses `hb` band rect.
- **Rect** (`:991-1055`): `box_draw` temporarily restricts `hb` to a sub-rect on the same band
  buffer (`:994-1004`); `page_draw` computes page frame from `HaloView` and draws within it
  (`:1008-1011`); `band_in_cover` tests whether whole band rows lie inside black cover card
  (`:1014-1016`); draw order: face (split around opaque Zoom card if needed) → over_cover → over →
  lower screen (`page_draw` if clip else direct) → cover → top screen (`box_draw` grow box /
  `page_draw` view / direct) (`:1018-1055`).
- Requires `hb` (`HaloBand`, `Halo.h:187-193`) and `halo_row`/`halo_hits`; port supplies frame/band
  loop (item 1).

### 4.7 Commands / port obligations
- `halo_nav_begin/face` call `halo_command("back"/"face", fn)` (`:195, 282-283`). On a device
  without serial command UI, `halo_command` can be a no-op or minimal stub, but must exist.
- Loads/tests of nav depend on `halo_finger`, `halo_finger_claim`, `halo_damage_all/f`, `halo_heavy`,
  `halo_subpixel`, `halo_item_commit/draw`, `halo_ease/make`, `halo_spring/run/set`, `halo_stiff`,
  `halo_land`, `halo_clamp01`, `halo_floor`, `halo_sqrt`, `halo_pull` (none), `halo_command`.
- Rect-only `hu_item_clip` is not compiled/used (`#ifdef HALO_ROUND` guards clip usage in draw).

---

## 5. Firmware round-only kits (inventory; **not compiled on HiBy without HALO_ROUND**)

### 5.1 `upager.h` — paged Wear-OS 6 app screens
- Data model (`upager.h:40-70`):
  - `UP_PAGES 8`, `UP_IT 192` items per page, `UP_BLOBS 3` (`:13-15`).
  - `UpBlob` (`:40-46`): primary-button blob or app painting, `at` = item order, geometry, morph
    `t`, alpha; change tracking `was[5]` → `halo_damage_f` old+new box (`:212-219,374-383`).
  - `UpPage` (`:47-52`): `HaloItem it[192]`, item count `n`, blob count `nb`, `edge` flag, blobs.
  - `UpApp` (`:53-70`): callbacks `count()`, `lay(p, P, a, v)`, `tap(p,x,y)`, `update(p,dt)`,
    `ring()`, `accent`, optional `height(p)` for vertically scrolling non-list pages, `wrap`, and
    list-page adapter `items/item_h/lay_item` (`:62-69`).
- Tokens (`:26-38`): ring radius 214/w 8, arc from 26° sweep 308°, title y 98, dots y 433
  (`UP_DOTS_Y` is declared but the actual dots are placed on the 222 px rim at 6 o'clock,
  `:179-180,572-578` — `UP_DOTS_Y` appears unused; **observed**), colors.
- Open/state (`:71-81,117-149`): one global pager state (`up_app`, `up_pg` PSRAM, `up_pos` spring
  `HALO_M3X_DEFAULT`, `up_page`, drag owners, per-page vertical scroll springs `up_sy[]`,
  scroll indicator items `up_sc[3]`, track/fill arcs, clock, `up_dot[8]`). `up_open(app, page=0)`
  requires `ui_begin()`, resets pages/lists, allocates PSRAM (`heap_caps_calloc` under ESP, calloc
  under `__EMSCRIPTEN__`).
- List pages (`:83-110`): `UpLists` holds `HaloList l[UP_PAGES]` + FNV height key; `up_list_sync`
  recomputes heights, re-inits list from top 64 to bottom 420 when key changes, preserves clamped
  scroll, sets `width=410` for circle-chord shrink; list update and scroll indicator use
  `halo_list_progress/visible`; item view `iv` composes `fx.s`, `fx.top` (`:525-531`).
- Gestures (`up_update`, `:410-469`): horizontal drag claims unless `HALO_EDGE_LEFT` (system back),
  pages move 1:1 / W with rubber at ends unless `wrap`; release `halo_land(d, v, .33, .9, true)`
  (1/3 page or 0.9 page/s); wrap re-bases positions; spring to page; vertical list update or
  `up_sy` tall-page drag (rubber, fling 0.3 s damping estimate); tap dispatch only when pager
  settled and finger unclaimed; app update called for current page.
- Layout/draw (`:471-598`): rim track/fill arcs (cut around 6-o'clock dot gap `up_gap` for >1 page),
  per page `d = p - up_pos.x`, `seen = |d*W| < W`, `pv` view shifted by page and vertical scroll;
  list pages lay visible items then call app `lay_item`; non-list pages call `app->lay`;
  curved top time via `halo_text_arc` radius 197 (cached by string, `:544-548`); list scroll
  indicator = 3 rim arcs (track + thumb, 226 radius, 100/r length, 18/r gap, `:553-565`); page dots
  = circles at rim azimuth 6 o'clock (`axis` pitch 20/r, radius 222, size 5+on, color mix from
  gray to accent, hidden when single page / scrolled away / page has edge button) (`:570-579`);
  draw order: rim arcs → pages' items interleaved with blobs → clock → dots → scroll indicator
  (`:582-598`).
- Multi-pager (`:600-646`): `UpState` + `up_swap`/`up_with` swap globals around open/update/layout;
  `up_draw_of` draws an off-screen state without swapping (cores draw concurrently). Note
  `up_swap` does **not** swap `up_sy`/`up_vdrag`/`up_sc_idle`? It swaps `sc_idle` but not `up_sy`;
  open question whether multiple simultaneous list pagers share vertical scroll (static observation;
  `:617-625`). **inferred**
- Volume screen helper (`:323-362`): buttons, arc level, tap ±1.
- `UpPicker` column (`:706-742`): vertical drag snap picker, wrap optional.
- Audit command `upcheck` (`:648-704`): overlap/rim checks via logged boxes.
- Named deps beyond Halo core: `ui_text/ui_rrect/ui_circle/ui_begin/ui_mix` (ui.h/confirm.h),
  `gl_up_*`/`gl_row_*` fonts, `fc_time`, `halo_clock_valid()`, `CX/CY/W/H/DP`, `halo_commands`,
  `heap_caps_calloc` or `__EMSCRIPTEN__`, `strlcpy`.

### 5.2 `ui.h` — settings-page rows kit
- Row/page model (`ui.h:12-56`):
  - Row kinds: `UR_HEAD, UR_NAV, UR_TOGGLE, UR_SLIDER, UR_CHOICE, UR_INFO, UR_ACTION, UR_CUSTOM,
    UR_RADIO`; `UI_ROWS 14`, `UI_LEVELS 3`.
  - `UiRow` fields (`:33-48`): icon/title, get/set callbacks, lo/hi, choice labels, text callback,
    `page` (NAV), `act`, accent, CUSTOM height/callbacks.
  - Builders (`:57-109`): `ur_head`, `ur_nav`, `ur_toggle`, `ur_slider`, `ur_choice`, `ur_info`,
    `ur_action`, `ur_compact` (small pill, `lo=1`), `ur_custom`.
  - `ur_height` (`:111-113`): CUSTOM `ch`, HEAD 52, SLIDER 132, ACTION 72 compact/88, else
    `GL_ITEM_H`.
  - `UiPage` (`:49-56`): title, rows, count, accent, `edge` action row, optional `ring()` progress.
- State (`:118-138`): `UiRun` per level holds `HaloList list` (rows incl. header), armed row, title/
  clock/edge/ring items, glow state, 9 items per row × 14 rows, string buffers; `ui_run` allocated
  in PSRAM (or calloc under `__EMSCRIPTEN__`); `ui_cur` top level; `ui_choice_src`; clock arc mask
  shared.
- Page setup (`ui_set_page`, `:159-168`): builds heights `[GL_HEAD_H, row heights...]`;
  `halo_list_init(list, h, n+1, top=64, bottom = edge button present ? CY+eb_r-UI_EB_FULL-10 :
  466-56, header=true)`. Top 64 and bottom 466 are round-screen numbers.
- Layout (`ui_layout`, `:258-388`):
  - title follows header `fx[0]`; clock curved arc, scrolls up/shrinks over first 36 dp
    (`:267-281`); row geometry from `fx[i+1]`, scale/alpha; each kind lays out pills/chips/labels/
    switches/sliders/radio (`:282-355`); progress ring `HI_RING` (`:356-363`); overscroll glow:
    strength from scroll past top/end over 80 px, damages bands 0..130 / H-130..H only when crossing
    threshold (`:364-376`); edge button `HI_EDGE` (`:377-388`) grows in over last 140 px of list
    (`ui_eb_height`, `:190-195`), stays if `ring` page.
  - `ui_glow` (`:197-256`): precomputed crescent alpha table 130×36 px (top, mirrored for bottom),
    integer blend with 4×4 ordered dither (`ui_glow_px`), no per-frame float math.
- Update (`ui_update`, `:420-462`): `halo_list_update(R.list, dt, true, false)`; edge-button arm
  check by geometry; row index = `halo_list_hit(R.list, f.y0) - 1`; taps dispatch NAV/TOGGLE/
  CHOICE/RADIO/SLIDER/ACTION; **slider tap = ±1 step based on x < CX-60 / > CX+60, no continuous
  drag** (`:450-455`); choice opens options page of `UR_RADIO` rows (`:409-419`).
- Level integration (`:464-477`): `ui_lv_update/layout/draw<K>` templates; `ui_open(pg)` picks
  `k = min(ui_cur+1, UI_LEVELS-1)`, calls `ui_set_page`, sets `nav_scr[d] = -1`, `nav_stub[d] =
  pg->title` (PopkaWatch globals from `face.h:303-304,1332`), then `halo_nav_open(S[k])` where
  `S[k]` has null enter and level callbacks. Note `ui_open` can be called for a page when level
  state already used; app state is the root `sysset.h` page.
- Deps beyond Halo core: `GL_ITEM_W/H`, `GL_HEAD_H` (gallery.h:22-24), `gl_title/gl_t24/gl_t20/
  gl_row_lab/gl_row_sub/gl_ic24` fonts, `fc_time`, `halo_clock_valid()`, `ui_mix` (confirm.h),
  `press_update` no (uses own armed), `nav_scr/nav_stub/NAV_LEVELS` (face.h), `DP` (gallery.h:19),
  `halo_clock_valid`, `strlcpy`, `constrain`, `heap_caps_calloc/malloc` guards.

### 5.3 `HaloPager` (core legacy) vs `upager.h`
- `HaloPager` (`halo_ui.cpp:597-642`) is tiny and board-agnostic: horizontal swipe with simple
  rubber, spring `0.1405 s` critical (`:645`), release thresholds 1/3 or 0.6 page/s (`:623-624`),
  dots circles 3.5–4.5 px at y=448 pitch 14 (`:629-636`). No page title, ring, clock, edge button,
  glow, page rows, or list adapter. No firmware users in PopkaWatch. Could serve HiBy as an
  optional minimal pager; otherwise `upager.h` design can be re-implemented rect-native.

---

## 6. Core / port symbols the kit calls (porting checklist for `halo_hiby.cpp` / shim)

Mandatory just to link the three core files + `HaloPager` (all already implemented in
`halo_ui.cpp`, which is part of lib/Halo, not the port, because `halo_ui.cpp` itself calls port
symbols):
- From `halo_ui.cpp` (needed by list/roll/nav): `halo_spring`, `halo_spring_run`, `halo_spring_set`,
  `halo_springK`, `halo_ease_make/ease`, `halo_rubber`, `halo_finger`, `halo_finger_update`,
  `halo_finger_claim`, `halo_item_commit`, `halo_item_draw`, `halo_view_commit` (in halo_nav.cpp),
  `halo_pager_*`, `hu_begin`, `hu_item_clip` (round clip; still part of core).
- Halo core `halo_draw.cpp` primitives used via `HaloItem`: `halo_rect/rrect/circle/ring/arc/edge/
  clip_circle/mask/text/image/pixels`, `halo_dim/blend/565`, `halo_glyph`, `halo_text_mid`,
  `halo_utf8_next`, `halo_text_width`, `halo_text_arc`, `halo_paint*` (drawn by items), etc.
- Core frame/engine globals/symbols referenced directly by kit:
  `halo_damage_f`, `halo_damage_all`, `halo_heavy`, `halo_subpixel`, `halo_ms`, `halo_us`,
  `halo_command`, `halo_logf`, `halo_black`, `hb` (`HaloBand`), `halo_row`, `halo_hits`,
  `HALO_W/H`, `HALO_ROWS`, `HALO_PX`, `HALO_HOT`/`IRAM_ATTR` (halo_board), `HALO_TLS`.
- Port/OS shim symbols pulled indirectly by `halo_ui.cpp`:
  - `halo_touch_samples` (port supplies real samples from evdev GT9XX) — `halo_finger_update` reads
    up to 8 samples, uses velocities over latest 60 ms window, interpolates to `hf_finger_t`
    (engine sets before update; max 8 ms extrapolation) (`halo_ui.cpp:135-203,224-255`).
    `hf_finger_t` lives in frame engine (core/port).
  - `halo_display_is_on` (finger ignored while off; `halo_ui.cpp:236`), `halo_trace_on/put` (can
    stub), `esp_timer_get_time` (trace only, `Halo.h:720-733`), `xPortGetCoreID` /
    `esp_cpu_get_cycle_count` (item clip & profiler in `halo_ui.cpp:495-540` — HiBy shim must
    define or avoid; `HALO_TLS` core id), `hu_begin` registers finger commands via `halo_command`.
- Halo board choice for HiBy (from synthesis item 1/11): **no `HALO_ROUND`**, `HALO_W 360`,
  `HALO_H 480`, `HALO_COMPACT 1`, `HALO_PX` RGB565 (port converts to XRGB8888 + 180° rotation),
  `HALO_COMPACT` makes `gallery_rect.h:43-65` use small-rectangle constants (1 column because
  360<480, `RG_WIDE` false) and picks `gl_c_t14` etc.
- Wave OS 360x480 ui.h/upager.h: not available as-is. If we want Wear-OS look on HiBy, port the
  design to rectangular: use `HaloList` per-item or single-item-page; edges (`HI_EDGE`) and circular
  rim arcs are round concepts (rect boards use normal pills/rows and a right-edge scrollbar,
  `gallery_rect.h:373-388`; `HI_EDGE` still draws something but designed around circle geometry).

---

## 7. Call-site / integration evidence (what apps actually rely on)

- `PopkaWatch.ino`: update order `halo_finger_update` (`:90`), app ticks, `halo_nav_update(dt)`
  (`:99`), draw `halo_nav_draw()` (`:110`); setup `gallery_begin()` (`:118`) which calls
  `halo_nav_begin(gallery)` (`face.h:1381`), then `halo_nav_face(FACE)` (`:129`);
  `halo_nav_bottom_back(false)` only on round (`:124-126`). Includes `upager.h` via `sysset.h`.
- `face.h`: stack screens built by templates `level(d, home)` (5 levels, `NAV_LEVELS 5` matches
  `NAV_MAX 4` + root, `face.h:303,1332-1366`); opens child via `halo_nav_open(level(d+1, ...))`
  (`face.h:1433`); stores `nav_scr/nav_stub` for ui.h; round-only `main_list` hookup for gallery
  (`face.h:1375-1379`); over screen `OVER` opened with `halo_nav_face_open(OVER, L.fx, ...)`
  (`face.h:1275,1321`); `HaloScreen.home` = `HALO_HOME_UP` for paged screens else `HALO_HOME_BOTH`
  (`face.h:1432`).
- `gallery.h` (round list) uses `halo_list_init/update/hit/progress/visible/reset`, `halo_list_hit`
  for card pick, `halo_list_fx` for card/title layout, `gallery.h:205-209,262-295,325-380`, edge
  button `HI_EDGE`. `gallery_rect.h` uses single-item `HaloList`, scrollbar rects, `halo_roll` temp.
- `radio.h`: two `HaloList` instances (`b_list`, `s_list`, `radio.h:388,395`), `halo_list_init/
  update/hit/item_visible`, `halo_nav_open` (screens), `halo_nav_back_to` to jump to tuner
  (`radio.h:1040-1055,1113-1117,1129-1165,1269-1270,1306`), folder/station rows use `fx` scale/
  alpha. `radio_rect.h` replaces the round main screen with robin/knob UI (no list).
- `ui.h`: used only by `sysset.h` (round only); `upager.h`: used by `radioapp.h`, `muapp.h`,
  `clocks.h`, `recapp.h`, `wxapp.h`, `launcher.h` (all round-guarded includes in `PopkaWatch.ino`:
  `sysset.h:45`, `radioapp.h:54`, `muapp.h:57`, `clocks.h:63`, `recapp.h:60`).
- Rect apps (`settings_rect.h`, `player_rect.h`, `shade_rect.h`, `wxscreen_rect.h`, `device_rect.h`,
  `radio_rect.h`, `pomodoro_rect.h`) use direct `HaloItem`/`HaloFinger`/`HaloRoll` and
  `halo_nav_depth/back/open/over/on_face` but not `HaloList` except `gallery_rect.h` and
  `shade_rect.h`? (grep: `shade_rect` no HaloList; `wxscreen_rect` uses `HaloRoll` + pages via
  `halo_nav_pull`). So a HiBy rectangular music UI is mostly `HaloItem` + `HaloRoll` + `HaloList`
  for queue/library, with `halo_nav_open/back/open_from` for screen stack.

---

## 8. Port implications, risks, confidence, open questions

### 8.1 Performance risks on HiBy (measured display: 360×480 XRGB8888, ~40.6 fps DMA ceiling,
partial 40px hit 40.5 fps, fullscreen 11.2 fps, ~8 MB/s uncached copy; `MEASURED-DISPLAY.md`)
1. **Rect grow transition** (`halo_nav_open_from`) calls `halo_damage_all()` every frame
   (`halo_nav.cpp:804`) → full-frame redraw until spring settles (~0.36 s) → likely ~11 fps and
   audible/visible stutter; choose shared-axis `halo_nav_open` instead or shrink the transition
   (or briefly accept ~11 fps for 0.3 s). **inferred**
2. **Shared-axis open/back** (`halo_nav_open` without `open_from`): no `halo_damage_all` during
   motion, but every item moves/alpha changes → item boxes old+new damage nearly whole screen each
   frame; plus a settle `halo_damage_all` frame at end (`halo_nav.cpp:839`). Still likely
   bandwidth-heavy; **unmeasured**. Round uses springs and circle clipping; rect's 30 px shift is
   small horizontally but full screen height. **inferred**
3. **List scroll**: full-width pills with 8 px gaps moving every frame → each item's old+new box
   damage union covers ~whole viewport minus gaps → near-full-frame damage per scroll frame.
   Measured 11.2 fps fullscreen is the worst case; actual cost depends on per-band dirty row count
   and copy size and must be measured. **unmeasured**.
   Option if too slow: single tall page item with manual blit/scroll inside fb? Or lower scroll
   damage by not damaging gaps? Halo damage is per band/span; port only pushes rows marked dirty,
   but rows are marked by item old/new boxes, so gaps between close items likely get merged into
   row spans; worth checking render-model item 1's span merging. **open question**
4. **`halo_subpixel`**: nav rect sets it during transitions (`halo_nav.cpp:819`), roll sets it
   while busy (`halo_roll.cpp:178`), nav sheet/ambient too (`:884,910`). On HiBy (no 565->RGB565
   panel path; port converts 16-bit 565 to 32-bit XRGB8888) fractional-y text may increase draw
   cost; acceptable in motion but verify. **inferred**
5. **FSM/spring `dt`**: all springs integrate with `dt` steps assuming 60 Hz nominal; on HiBy
   frames may be 25–40 ms; `halo_spring_run` takes 1..6 substeps at 1/60 each (`halo_ui.cpp:19-30`)
   so timing correct to ~16 ms; finger interpolation uses `hf_finger_t` and 60 ms velocity window
   (`halo_ui.cpp:120-203`). With GT9XX debounce/inferred ~30 ms report interval (`docs/re/k13`),
   velocity and drag feel need device validation. **unmeasured**

### 8.2 Touch/coordinate integration points
- `halo_finger_update` computes edge bands in Halo coordinates: top `y<46`, bottom `y>H-46`, left
  `x<36`, right `x>W-36` (`halo_ui.cpp:240-243`), drag threshold 10 px (`:245-248`), tap <400 ms
  (`:250`), `horiz` decided at drag start. `edge_back` uses `x0 < back_zone` default 60
  (`halo_nav.cpp:86,169-172`). On HiBy, touch samples must be delivered already in Halo logical
  coordinates (360×480) after GT9XX flip/rotation matching the fb 180° rotation; stock player maps
  `360-x, 480-y` (`docs/re/p33-touch-input.md`). **port action; unmeasured on device**
- `halo_list_update(..., clamp_top=true)` is required on the root list if the face-sheet hand-off
  is used; `HaloScreen.main_list` must return the root `HaloList*` (`halo_nav.cpp:560,623-637`).
  On HiBy without a face, `main_list` can be null and `halo_nav_face` omitted; then
  `halo_nav_update` runs sheet_update with `has_main` only (`:553-557` path only when no main).
- Gesture ownership: first `halo_finger_claim` winner owns the finger; app screens claim inside
  their update (`HaloList` claims itself `:130`; nav owns `sheet_owner`/`nav_owner`/`over_owner`).
  Nav calls `scr[depth].update` only when settled (or over at half), so order of list vs nav
  gesture claims is well-defined.

### 8.3 Memory / compile
- Core `HaloList` size ≈ 24*(2 floats + 4 floats fx) + ~30 floats ≈ ~1.1 KB + small; `HaloRoll`
  ≈ 16 cells × (2 uint32 + 2 springs + wait + 2 HaloItem ~100 B) ≈ 4–5 KB; `HaloNav` static ~a few KB.
  Fine for HiBy (64 MB DRAM). **observed struct field estimate**
- `ui.h`/`upager.h` allocate PSRAM-sized arrays (UiRun ≈ 14×9 `HaloItem` per level ×3; UpPage
  192 items ×8) via `heap_caps_calloc(MALLOC_CAP_SPIRAM)`; on HiBy these are irrelevant
  (round-only) and would need malloc/adaptation if ever ported.
- `halo_list.cpp`, `halo_roll.cpp`, `halo_nav.cpp` each use `#pragma GCC optimize("O3","fast-math")`
  (`:13`, `:13`, `:37`) — fine for zig c++ static mipsel if fast-math IEEE differences acceptable
  (owner code already uses it; nav/list use no NaN/inf).
- C++17-ish features: lambdas, `auto`, range-for over `{&v_home,&v_top}` initializer list in nav
  (`:856`), designated? no; templates only in firmware headers. `halo_nav.cpp` uses `for (HaloView *v : {&v_home, &v_top})` under `#ifdef HALO_ROUND` only (`:856`, round branch); rect path
  does not use it. `halo_ui.cpp` uses `xPortGetCoreID()` / `esp_cpu_get_cycle_count()` — must be
  shimmed or split (not our file, but port contract item 5/6).

### 8.4 Confidence summary
| Area | Confidence | Basis |
|---|---|---|
| List physics/geometry/API | high | complete read of 207 lines + header |
| Roller behavior/API | high | complete read of 192 lines + header |
| Nav state machine/rect path | high | complete read of 1056 lines, preprocessor branches traced |
| upager.h/ui.h semantics | high | complete read of both files; round-only guard verified |
| Dependency list / call sites | high | grep across firmware + headers |
| HiBy fps during list scroll / nav transitions | low/unmeasured | derived from MEASURED-DISPLAY, no device run |
| Touch feel with GT9XX rate/flip | low/unmeasured | static only, needs device |

### 8.5 Open questions (for synthesis/device phase)
1. Actual HiBy fps for (a) full-width 14-row `HaloList` scroll, (b) rect shared-axis open/back,
   (c) grow-from-element, (d) `HaloRoll` clock/temperature change at 360×480. Needs on-device
   measurement of band damage area vs fps; decide whether to drop `halo_nav_open_from`, cap list
   row width/height, or add a port-side fast path.
2. Whether Halo's damage span merging (render-model item 1) turns many item-box damages into a
   few row spans; if gaps remain clean rows, list scroll could be cheaper than full frame.
3. Touch event rate of GT9XX on this unit after the stock 30 ms debounce (`docs/re/k13`) vs Halo's
   60 ms velocity window and `hf_finger_t` interpolation; whether the port should reduce
   `HOLD_REPORTS`/`HOLD_JUMP` or supply raw events at higher rate.
4. Coordinate transform for touch vs fb rotation: confirm Halo logical y-down coordinates match
   the GT9XX event axes after the port's 180° fb flip; nav edge zones (top 46/bottom 46/left 36)
   and `back_zone` 60 depend on it.
5. Whether the HiBy music UI should use `HaloList` per-item (radio/gallery round style) or the
   single tall page item (gallery_rect style) for queue/library; per-item allows hit-test/fade but
   costs per-item damage; single-item is cheaper and already rect-proven.
6. Do we need a rectangular port of `upager.h` page dots/ring/clock or `ui.h` rows? If yes, the
   round-geometry pieces (HI_EDGE, rim arcs, circular chord shrink, curved clock) must be dropped/
   replaced; the row builders (`UiRow`, `ur_*`) and list adapter could be reused on 360×480 with
   GL_ITEM_W=360 margins. This is a design decision for synthesis, not a Halo-core change.
7. `ui.h` `ui_open` depends on PopkaWatch globals `nav_scr/nav_stub/NAV_LEVELS`; if reused on
   HiBy, that coupling must be replaced by a self-contained screen factory (or keep screens as
   app-owned `HaloScreen` callbacks).
8. `upager.h` `up_swap` does not swap `up_sy` vertical scroll springs (static observation,
   `:617-625`); check if this is intentional (only current page's scroll matters) or a bug if
   multiple tall-page pagers coexist.
9. `halo_list_init` with `n == 0` yields `total = -gap` and `halo_list_min = bottom+8`; callers
   should always pass n≥1 or guard; low-priority edge case.

---

## 9. Minimal facts to carry into PORT-SPEC (item 11)

- Compile `halo_list.cpp`, `halo_roll.cpp`, `halo_nav.cpp` unchanged for HiBy; no `HALO_ROUND`;
  `HALO_COMPACT` set. Do **not** compile `ui.h`/`upager.h` (empty on rect) or `shade_round.h` etc.
- HiBy board.h must provide `HALO_W 360`, `HALO_H 480`, `HALO_PX` (565), `HALO_ROWS 16`
  (`halo_board.h:24`), `HALO_BANDS 30`, `HALO_COMPACT 1`; `HALO_ROUND` undefined.
- Provide all core/port symbols in §6; especially `halo_finger_update` dependencies
  (`halo_touch_samples`, `hf_finger_t`, `halo_display_is_on`, `halo_ms/us`), `halo_command` stub,
  `hb` per-band context, `halo_subpixel`, `halo_heavy`, `halo_damage_*`, plus shim for
  `xPortGetCoreID`/`esp_cpu_get_cycle_count` (used by `halo_ui.cpp` item clip/profiler) or
  compile-safe stubs (`HALO_TLS` core id 0).
- Rect nav is the default on HiBy: use `halo_nav_open` (shared axis X) + `halo_nav_face` (or no
  face for a pure music player) + `halo_nav_open_from` only if grow cost is acceptable; left-edge
  back is default; bottom-edge dismissal optional via `HaloScreen.home` / `halo_nav_bottom_back`.
- Lists: `halo_list_init/update/hit/progress/visible` from `HaloList`; `HaloList` item fx usable
  on rect with `edge=0.6` (rows still shrink near top/bottom edges on rect unless overridden or
  using single tall item — gallery_rect's single item stays scale 1). If the HiBy UI wants no
  edge shrink for rect rows, set `l.width=0` and either accept edge fx (0.6 at borders) or use
  single-item page pattern; HaloList has no explicit edge-toggle flag (`edge` scale is the only
  knob; setting `edge=1` yields no shrink, fading still from `a_bg` formula — check whether
  desired). **observed from `fx_at`**
- Roller: `halo_roll_init(hint_string)` / `set(s, animate)` in update; `halo_roll_layout` in layout
  (with `halo_view_commit` view); `halo_roll_draw` in draw; ideal for clock/track time/temperature.
- Performance guidance: avoid full-screen redraws; prefer rect shared-axis over grow; consider
  batching/lazy list damage; measure.

---

## 10. Evidence index (key file:line)

- `lib/Halo/src/halo_list.cpp` — 1-10 (origin/numerics), 15-19 (constants/ease), 23-48 (dock
  helpers), 52-69 (init), 72-94 (fx), 96-119 (layout), 126-192 (update/gesture/physics),
  194-206 (progress/visible/hit).
- `lib/Halo/src/halo_roll.cpp` — 1-10 (behavior), 18-23 (springs), 26-46 (metrics/mix),
  48-66 (init), 68-115 (set/cascade), 117-130 (update), 132-150 (ink/busy), 157-188 (put/layout),
  190-192 (draw).
- `lib/Halo/src/halo_nav.cpp` — 1-34 (Wear OS 6 model/rect notes), 39-51 (cover kinds/radius),
  53-138 (state/springs/constants), 145-162 (ambient/view_commit), 169-256 (back edge, begin, open,
  open_from, back_to), 274-335 (face, over, pull, button_step), 347-467 (over update/views),
  471-546 (face_arrived, home, home_gesture), 551-686 (sheet_update, top_frame), 688-930
  (nav_update all branches), 932-1056 (round/rect draw).
- `lib/Halo/src/Halo.h` — 186-233 (band/color/blend), 355-388 (touch/finger), 390-429 (springs/
  ease/rubber), 431-473 (HaloItem), 475-491 (HaloPager), 493-532 (HaloList), 534-585 (HaloRoll),
  587-691 (nav API/HaloView/HaloScreen), 693-705 (time/commands), 759-767 (halo_land).
- `lib/Halo/src/halo_ui.cpp` — 7-61 (springs/ease/rubber), 94-255 (hold/interp/finger_update),
  310-479 (item bounds/commit/damage), 481-592 (clip/draw), 594-642 (HaloPager), 644-648 (hu_begin).
- `lib/Halo/src/halo_internal.h` — 8 (hu_swallow_touch), 11 (hu_begin), 14 (hu_item_clip),
  17 (hf_finger_t), 20-23 (profile).
- `lib/Halo/src/halo_board.h` — 8-20 (board selection), 24-32 (rows/bands/HALO_HOT/TLS).
- `firmware/PopkaWatch/ui.h` — 1-11 (purpose/guard), 12-56 (row/page model), 57-113 (builders/
  height), 118-168 (UiRun/init/glow make/page setup), 170-256 (helpers/glow), 258-388 (layout:
  title/clock/rows/ring/glow/edge), 392-419 (draw/choice), 420-462 (tap handling), 464-478 (levels/
  nav open).
- `firmware/PopkaWatch/upager.h` — 1-15 (purpose/limits), 26-81 (tokens/data model/globals),
  82-149 (list adapter/begin/open), 151-230 (items/blobs/primary/pressed), 231-366 (rows/volume/
  title), 370-407 (paint/blob), 409-598 (update/layout/draw), 600-646 (multi-pager state),
  648-742 (audit/picker).
- `firmware/PopkaWatch/gallery.h` — 19 (DP), 22-24 (GL_*), 205-209 (list init/end), 262-295
  (round update/hit), 303-304 (NAV_LEVELS/nav_scr), 1327-1381 (screen stack/gallery_begin).
- `firmware/PopkaWatch/gallery_rect.h` — 1-8 (rect design), 43-65 (compact constants), 128-146
  (temp roll), 217-274 (single-item list), 373-388 (scrollbar), 286-360 (card layout).
- `firmware/PopkaWatch/face.h` — 1275/1321 (over screen), 1332-1366 (level templates), 1373-1381
  (gallery begin/main_list/face), 1390-1435 (open flow, home flags).
- `firmware/PopkaWatch/radio.h` — 388/395 (lists), 925-937 (edge/list end), 973-1055 (list
  init/update/hit), 1113-1117 (screen), 1129-1207 (s_list), 1269-1270 (screen).
- `firmware/PopkaWatch/PopkaWatch.ino` — 44-63 (includes, round guards), 89-110 (update/draw
  order), 118-129 (gallery/nav setup), 124-126 (round bottom_back).
- `firmware/PopkaWatch/sysset.h` — 11-14 (round-only ui.h/upager.h include), 80-82, 130-160
  (pages), 264 (settings_rect include).
- `firmware/PopkaWatch/settings_rect.h`, `player_rect.h`, `wxscreen_rect.h`, `shade_rect.h` —
  rectangular alternatives (direct items/roll/nav, no ui.h/upager.h).
- `docs/halo-port/SWARM-BRIEF-2.md` (scope), `docs/design/MEASURED-DISPLAY.md` (fps numbers),
  `docs/design/RE-FINDINGS.md`, `docs/re/p33-touch-input.md` (touch flip/rate),
  `docs/re/k13-touch.md` (GT9XX debounce).
