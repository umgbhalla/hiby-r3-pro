# Proposal notes — halo-ui-items (unbuilt, no changes to `~/hub/PopkaStudio`)

Companion to `docs/halo-port/ui-items.md`. These are port/design notes only; none of this is applied to PopkaStudio or built.

## 1. Minimal shim surface to compile `lib/Halo/src/halo_ui.cpp` on HiBy (zig c++, single core)

`halo_ui.cpp` directly references only a small ESP32/Arduino surface beyond the common port contract (`ports/README.md`):

- `xPortGetCoreID()` — return `0` (single core). `hp_cyc[2][11]` and `item_clip[2][3]` stay sized 2; row 0 used. (Browser shim returns 1; either is internally consistent, 0 is natural for HiBy.)
- `esp_cpu_get_cycle_count()` — stub returning e.g. `halo_us() * HALO_CPU_MHZ` (only used under `hp_on`; still must link). If `hp_on` can be toggled by a `prof` command, use a cheap cycle counter if available; otherwise note profile numbers are synthetic.
- `Serial.println(const char*)` (or minimal `Serial` object) — used only in synthetic-finger command error strings. A two-line `struct { void println(const char*){} } Serial;` stub suffices if synthetic commands aren't exposed.
- Standard Arduino helpers: `constrain`, `max/min`, `uint32_t`, `uintptr_t`; std math, `sscanf`, `memcmp`.
- `#pragma GCC optimize("O3","fast-math")` at top of file and in Halo.h: ensure zig's clang accepts/ignores (`-Wunknown-pragmas` harmless); consider whether `-ffast-math` changes spring/finger edge thresholds (probably negligible; test if golden frame diffs). Note `halo_spring_run` rounds `dt*60`: see §3 timing.
- `HALO_TLS`: define empty on single-threaded HiBy if `__thread` TLS is awkward under static musl; `hb` is only accessed from frame/draw path.

Port/core symbols needed by halo_ui (see `ports/README.md` contract): `hb`, `hf_finger_t`, `halo_damage_f`, `halo_touch_samples`, `halo_display_is_on`, `halo_us`, `halo_ms`, `halo_command`, `halo_trace_on/put/name`; plus draw primitives from `halo_draw.cpp` (`halo_text`, `halo_mask`, `halo_image`, `halo_rrect`, `halo_circle`, `halo_ring`, `halo_arc`, `halo_edge`, `halo_pixels`, `halo_text_fit_width`).

`hu_begin()` must be called once during init (as S3/web do) to initialize `K_PAGER` and register synthetic finger commands. If touch demo commands aren't wanted, still call `hu_begin()` (it's harmless; commands sit in port registry).

## 2. Touch sample contract for the GT9XX (event6) port

Suggested implementation shape for `halo_touch_samples` (mirror `ports/esp32_common/halo_touch_ring.h` semantics):

- Ring of `HaloTouchSample` size ≥ 8 (`HIST 8` matches the core's ask `finger_now(raw, 8)`), protected by a mutex or lock-free single-producer/single-consumer (HiBy port can use a small pthread mutex or atomic index; frame and touch tasks are separate).
- On each GT9XX frame with contact: transform raw x,y to Halo logical coordinates (decide once; account for panel 180° rotation — stock player uses `x'=360-x, y'=480-y`; the transform must match the fb/display transform byte-for-byte), clamp to `[0, HALO_W-1]×[0, HALO_H-1]`; timestamp `t_us = halo_now_us()` in the **same clock domain as `halo_us()`** (e.g. `clock_gettime(CLOCK_MONOTONIC)` truncated to uint32, and have `halo_us` use the same source/virtual offset).
- Append newest; enforce strictly increasing `t_us` (if equal/backwards, bump `t[0]+1` or coalesce like web `ts_push`: closer than ~8 ms replaces newest rather than stacking).
- While finger stationary, GT9XX may or may not emit repeats; if not, generate a repeat sample every ~10 ms while down (web `web_frame` does this once >50 ms stale) so:
  - velocity decays toward 0 before release (no false fling),
  - `hold_track` sees `still >= 3` for its jump filter,
  - tap release timing stays close to the real event.
- On lift (`BTN_TOUCH=0` / `SYN_REPORT` with no contact): clear the ring to count 0; optionally record release timestamp if apps need it (Halo only sees 0 samples on next frame, which is `release`).
- Do not leave stale samples after lift: `finger_now` would keep `halo_finger.down=true` forever.
- Note `halo_touch_samples` returns newest first; if returning n samples, `out[0]` = latest.

`hf_finger_t`: frame driver sets it before `m_update(dt)`. Web uses `page_us - 8000`; board S3 uses `show_t - (smoothed lead + 8000)`. For HiBy with blocking GET (~25 ms partial present latency, ~86 ms full), set it to expected-on-glass time minus ~8 ms, or at least `now - 8000` initially; tune after device measurement. Finger interpolation extrapolates at most 8 ms ahead of the newest sample, so if `hf_finger_t` is far in the future of reports, position becomes velocity-extrapolated (clamped 8 ms) until reports catch up.

Wake/touch gating: if HiBy display-off/wake uses touch-to-wake, call `hu_swallow_touch()` on wake (as web/S3/LCD4B do) so the wake tap isn't a click until finger lifts. Ensure `halo_display_is_on()` reflects panel on/off state; `halo_finger={}` reset when sleeping/off.

## 3. Spring / frame timing at ~40 Hz (decision needed before coding UI animations)

Facts:
- Panel present ceiling measured ~40.5 fps partial (`docs/design/MEASURED-DISPLAY.md`).
- `halo_spring_run(s,k,dt)` runs `round(dt*60)` clamped [1,6] matrix steps of 1/60 s each (`halo_ui.cpp:19-29`).
- With real `dt≈0.0247 s` (40.5 fps) `dt*60≈1.48 → round=1` (24 ms vs 16.7 ms = springs lag), but 25 ms gives 1.5 → round=2 (fast). Jitter between 1 and 2 steps per frame is likely when frame pacing wobbles near the threshold. Other animations use real `dt` (`halo_list`: `scroll += fling_v*dt`; nav axis time `ax_t += dt/0.30`; app timers), so springs desync from them.

Options to evaluate (proposal, not applied):
1. **Fixed 60 Hz logical frame accumulator (preferred for predictable motion):** present at ~40 Hz, but accumulate real time and run one or more logical `update(dt=1/60)` steps per presented frame (dt exact 1/60, 1–2 steps), drawing only after the steps. Problem: `update` mutates items/triggers heavy app logic; running twice per frame changes semantics for apps that assume one update per draw? Halo core is designed for `dt` multiples of 1/60 on web (`ticks` 1..4, one update with dt=ticks/60), but board runs one update per frame with actual dt. Running multiple updates per frame without drawing between is risky for apps that expect per-frame events (tap pulses are derived from finger samples, would be generated on each call; `halo_finger_update` would see same samples twice if called inside each update). Safer: keep one `update` per present, choose virtual dt = k/60 nearest actual elapsed, and separately allow `halo_spring_run` to handle fractional steps.
2. **Fractional spring integration in port fork:** since PopkaStudio is read-only, either accept current behavior or carry a tiny port-side wrapper/override in our own `halo_ui` copy? Wait we compile core unchanged; could compile with `-include` macro? Simpler: pass a `dt` to app's `update` that is nearest multiple of 1/60 (e.g. 0.0333 or 0.0167 alternating to average real time) so springs/timers/lists all share the same time base. This is exactly what web does (`dt = ticks/60`). Frame logic on HiBy: at 40 Hz, alternate ticks 2 and 1 (e.g., accumulate real time, emit ticks=round/floor so average = real time): gives 30/60 fps simulation but display 40 Hz; animations may look slightly uneven, but consistent across spring and dt-based code. Measure whether acceptable.
3. **Accept real dt** and accept spring rate near ±? (depends on frame period); if actual frame pacing locks near 25 ms → every frame 2 spring steps = springs run 33 % fast (response 0.28 s behaves like 0.21 s). If measured ~40.5 fps (24.7 ms), round(1.48)=1 mostly → springs run ~32 % slow (unless occasional 2-step frames). So likely visibly wrong; option 2 or 1 preferred.
4. **No springs in minimal UI?** The music player likely uses lists/nav transitions with springs; skipping animation isn't ideal but simplest if only static screens for first milestone; still need `halo_finger_update` and item damage.

Recommendation: in `halo_hiby` frame driver, quantize `dt` to 1/60 multiples like web (`ticks = round(real_dt*60)`, clamp 1..4, pass `dt=ticks/60`), and test list fling/tap timing on device; note this makes all app timers advance in 1/60 quanta (web behavior).

Also provide `halo_heavy()` as no-op or (better) kick immediate frame start if frame loop allows; core calls it at starts of list/nav motion to avoid double-displayed frames.

## 4. Hit-testing helper pattern for HiBy music UI (app-side)

No Halo core changes; suggest adding small helpers in the music app (not in `lib/Halo`):

```c
// Circle and rect hit with optional slop; test the DOWN point for press/arm.
static inline bool hit_circle(float x, float y, float cx, float cy, float r, float slop) {
  const float dx = x - cx, dy = y - cy;
  return dx*dx + dy*dy <= (r + slop)*(r + slop);
}
static inline bool hit_rect(float x, float y, float x0, float y0, float x1, float y1, float slop) {
  return x >= x0 - slop && x <= x1 + slop && y >= y0 - slop && y <= y1 + slop;
}
```

Pattern (mirrors `player_rect.h:155-186`):
- In `update(dt)`: call `halo_finger_update()` first.
- On `f.pressed && !f.owner`: test `f.x0,f.y0` against controls, store `armed` id; clear if drag starts.
- Draw pressed state when `f.down && !f.dragging` and `f.x0,y0` in box (optional; can update item color/scale and commit).
- On `f.tap && armed >= 0 && !f.owner`: invoke action; reset armed on release.
- For draggable controls (seek bar, volume slider): claim on down/drag as soon as relevant: `if (f.down && on_bar && (!f.dragging || f.horiz) && halo_finger_claim(&bar_owner)) { ... use f.x ... }`; check `f.owner == &bar_owner`; act on release; reset on `!f.down`.
- Give touch targets ≥44 px (or use 6–8 px slop like `up_hit` +6 / `player_rect` row hit 58–64 px).
- For list rows: use `halo_list_update` + `halo_list_hit(l, f.y0/y)` for tap; `halo_finger_claim(&l)` handled inside list on vertical drag.

## 5. HiBy item-usage guidance / damage budget

- Measured full-screen copy ~86 ms / 11 fps vs 25 ms partial DMA (`MEASURED-DISPLAY.md`). Halo damage is per 16-row band and per column spans (`halo_spans.h`: up to 4 spans/band, gap 48 px merged), so localized item commits match the fast path; but a **full-screen item** (tile `HI_PIXELS`, full-screen fade with changing alpha/scale, `halo_damage_all`) hits the 11 fps full-redraw path. Keep animated items small/local on HiBy.
- Prefer `on_black` + dimmed color (5× cheaper text blend per Halo comments `Halo.h:459-464`, `halo_ui.cpp:553-558`) and `on = &solid_pill` / `&halo_black` to take `bg` fast path in `halo_text`/`halo_mask`. For a music player with dark background this is the normal path.
- Changing `alpha` or `scale` every frame (fades, view transitions) re-damages the whole item AABB each frame (old + new; shadowing) — use only for small/medium widgets; avoid full-screen slide/fade or do it in strips.
- Text changes (title/artist/time digits) re-damage only text AABB; use `HI_ROLL`/individual text items wisely; static labels unchanged cost only a hash walk over the string (cheap) and no damage.
- `HaloItem` has no `spacing` in its hash: set `spacing` once before first commit (or force redamage by touching another field / `halo_damage_all` if you ever change it).
- `text` strings must outlive commit→draw; for dynamic formatted strings keep a small char buffer in the app struct (like `up_vol_line`, `pr_s0/s1`), not a stack buffer that dies before draw (draw happens later in same frame after update returns! If `update` stores pointer to a stack `char[]` declared inside `update`, draw sees dead stack; use persistent buffers). This is a real app bug risk for song titles formatted into local buffers — keep buffers static/member.

## 6. Rect-build notes relevant to halo_ui

- `HALO_ROUND` undefined on HiBy → `halo_ui.cpp` rect branches (swipe gesture geometry, pager same; `halo_nav` rectangular cover/transitions; `HaloScreen` rectangle). `HI_EDGE` remains linkable but unused.
- `hu_item_clip` is used by nav circle transitions; on rect builds `halo_nav.cpp` has rectangular clip path; single core makes per-core clip trivial. Check `halo_nav.cpp:986` guard when integrating (if it calls `hu_item_clip` unconditionally, single core still fine; no multi-core issue).
- No device/emulator/adb used for this note; all references static.
