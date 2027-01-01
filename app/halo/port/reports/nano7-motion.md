# Nano 7 motion study (A8 frame captures)

Role: `halo-ui2-motion` (ROUND 7 depth, #663 item 6). Static measurement only:
no device, adb, emulator, or firmware was run.  Numbers and tables only; no
Apple frames or crops were copied into this repo.

## Source and method

- Captures: `~/hub/NanoEmu/runs/retailos-working-v2/accept-out/full-CtEDWt/A8`
  (8 app folders: Music, Videos, Fitness, Podcasts, Photos, Radio, Settings,
  Clock; 932 changed frames total, `A8-summary.json`).
- Frames are 240 x 432 RGB PPM.  Each `frames.json` lists the presented frame
  number, TE pulse, transfer region and SHA-256 digest.  Timestamps were read
  from `full-CtEDWt/boot.log`, where every presented frame has a guest time
  `t=... s` and `TE` count.
- One TE pulse is 16.92 ms in this run (observed: TE 56 at t=0.942 s and TE
  31294 at t=529.443 s), i.e. about 59.1 Hz display rate.  Presented frames
  are sparse when the screen is static; during animations they are normally
  every 1 TE (16.9 ms), sometimes 2 TE (34 ms) due to a skipped presentation.
- Three transitions were isolated from the capture labels:
  - app launch = the final home -> app zoom in `open-before-home` (this clip
    also contains a home page swipe for apps on page 1, and `enter()` waits for
    a stable app screen);
  - Home button = `home` (key `h`);
  - back swipe = `back-swipe` (input script `swipe(16,224,216,224,440)`:
    16 -> 216 px over 440 ms).
- Scene parameters were extracted by image fitting, not by eye:
  - launch: scale `s` of the centered app snapshot over the dimmed Home frame
    (bbox/subpixel fit; Settings bbox precision about +/-0.005, correlation
    fit for the other 7 apps);
  - Home button: centered scale and opacity, fitted as a single parameter
    `s = alpha` against the stable app frame and final Home frame;
  - back swipe: exact integer horizontal app offset `dx` (column matching,
    mean pixel error < 0.1 for all non-idle frames) and Home-underlay
    brightness relative to final Home.
- Repeat runs (`full-EYZpzy`, `full-ndS7UD`, `full-sxkvW6`) have the same A8
  structure and frame counts (e.g. Photos launch 15-17 frames, Settings Home
  19-20 frames, Settings back-swipe 26-28 frames).  Detailed curve fitting
  below is from `full-CtEDWt`.

## Results summary

| Transition | Captured frames | Measured duration | Easing / transform | Fit residual |
|---|---:|---|---|---|
| Home -> app (launch) | 16-17 animation frames | **~271 ms** fitted, 267-277 ms across 7 light apps; raw first scaled frame -> full app 252-303 ms | **quadratic ease-out**: `s(u)=1-(1-u)^2`, scale about screen center 0 -> 1 | RMSE 0.0050 scale (max 0.0079) over 7 apps; linear RMSE 0.0350, cubic-out 0.0148, sine-out 0.0104, CA ease-out 0.0114 |
| Home button return | 20 transition frames (Clip 19-21 incl. settle) | **~245 ms** window shrink/fade + ~90-100 ms Home settle; fitted start to exact Home hash ~0.34 s; clip span 0.32 s | **linear** shrink+fade: `s = alpha = 1-u` centered on screen; after window is gone the Home page settles to its exact hash | Settings scale RMSE 0.0044 (max residual 0.008); linear fixed-lag fit 244 ms; quad-out RMSE 0.0373 |
| Back swipe | 25-31 frames (Clock has 5 idle clock frames) | drag **~0.44 s** (scripted 440 ms; measured first move -> ~200 px = 0.44 s) + completion **~132-137 ms**; active transition 0.54-0.58 s | drag follows finger horizontally ~1:1 (integer px); release completion from ~200 -> 240 px is **near-linear / very mild ease-out** (power ~1.2) | release completion RMSE 1.3 px for `1-(1-u)^1.2`; linear 2.4 px; quad 4.4 px (1 frame = 17 ms, so linear vs very mild ease-out is at the capture limit) |

## 1. Home -> app (app launch)

Launch is a centered zoom of the app screen snapshot, not a translation.
Window width/height scale together from 0 to full 240 x 432 about the screen
center `(119.5, 215.5)`.  The snapshot is opaque; the Home frame underneath
dims toward black at the same time.

Fitted curve (scale at time `t`):

```text
u = clamp((t - t0) / D, 0, 1)   D = 271 ms
t0 = about 11-20 ms before the first captured frame
s = 1 - (1 - u)^2               (quadratic ease-out)
```

Settings precise bbox samples (`t0 = 182.648 s, D = 277 ms`, RMSE 0.0069):

| Frame | Time (s) | Scale s (measured) | Quad fit | Residual |
|---:|---:|---:|---:|---:|
| 1335 | 182.668 | 0.122 | 0.139 | +0.017 |
| 1336 | 182.685 | 0.237 | 0.250 | +0.013 |
| 1337 | 182.702 | 0.342 | 0.352 | +0.010 |
| 1338 | 182.718 | 0.440 | 0.442 | +0.002 |
| 1339 | 182.735 | 0.530 | 0.530 | 0.000 |
| 1340 | 182.752 | 0.609 | 0.610 | +0.001 |
| 1341 | 182.769 | 0.683 | 0.683 | 0.000 |
| 1342 | 182.786 | 0.750 | 0.752 | +0.002 |
| 1343 | 182.803 | 0.808 | 0.810 | +0.002 |
| 1344 | 182.819 | 0.860 | 0.864 | +0.004 |
| 1345 | 182.836 | 0.904 | 0.911 | +0.007 |
| 1346 | 182.853 | 0.938 | 0.943 | +0.005 |
| 1347 | 182.870 | 0.964 | 0.967 | +0.003 |
| 1348 | 182.887 | 0.985 | 0.984 | -0.001 |
| 1349 | 182.904 | 0.996 | 0.995 | -0.001 |
| 1350 | 182.921 | 0.996 (hold) | - | - |
| 1351 | 182.955 | 1.000 (live app) | 1.000 | 0.000 |

Per-app launch measurements (`open-before-home`, quad fit across 7 light apps;
Clock is a dark screen so its scale fit is noisy, raw frame span shown):

| App | First scaled frame (s) | First full app frame (s) | Raw span | Fitted D | t0 lag |
|---|---:|---:|---:|---:|---:|
| Music | 142.594 | 142.846 | 252 ms | 271 ms | 11 ms |
| Videos | 149.175 | 149.428 | 253 ms | 270 ms | 16 ms |
| Fitness | 155.877 | 156.179 | 302 ms (snapshot span 252 ms) | 267 ms | 16 ms |
| Podcasts | 162.294 | 162.547 | 253 ms | 271 ms | 11 ms |
| Photos | 168.880 | 169.133 | 253 ms | 275 ms | 11 ms |
| Radio | 175.378 | 175.681 | 303 ms (snapshot span 253 ms) | 271 ms | 20 ms |
| Settings | 182.668 | 182.955 | 287 ms (snapshot span 253 ms) | 271 ms (bbox 277) | 17 ms |
| Clock | 189.130 | 189.400 | 270 ms | not fitted (dark) | - |

Notes:
- The extra 34-50 ms on Fitness/Radio/Settings is the handoff from the last
  snapshot frame (scale ~0.996-1.0) to the live app frame, not the zoom.
- Home background dim (corner wallpaper pixel 59 -> 0) is approximately
  **linear** over the same ~267 ms: measured scale values per 16.9 ms frame
  from Settings launch are 0.93, 0.88, 0.81, 0.75, 0.68, 0.63, 0.56, 0.51,
  0.44, 0.37, 0.31, 0.25, then ~0.19, 0.13, 0.06, 0.00.
- Best standard-curve comparison on the 7-app scale dataset (mean RMSE):
  quad-out 0.0050, power 1.7 0.0089, sine-out 0.0104, CA ease-out
  `cubic-bezier(0,0,0.58,1)` 0.0114, cubic-out 0.0148, linear 0.0350.
  Quadratic ease-out is the clear best simple fit.

Timing diagram (measured sample points, fitted curve):

```text
home -> app (app launch)   fitted t0 = 0, D ~271 ms
0 ms        68 ms       135 ms      203 ms      271 ms
|-----------|-----------|-----------|-----------|
scale 0.00  0.44        0.75        0.94        1.00
home dim 1.00 0.75      0.50        0.25        0.00
s = 1 - (1 - u)^2    background fade is linear
```

## 2. Home button return

Pressing Home (`key h`) shrinks the app snapshot about the screen center
while fading it out over the Home screen.  The fitted relation is very simple:
**scale = opacity = s**, and `s` decreases linearly from 1 to 0.

Settings fit (frames 1352..1365, `t0 = 184.726 s`, `D = 244 ms`):

| Frame | Time (s) | s measured | Linear fit `s=1-u` | Residual |
|---:|---:|---:|---:|---:|
| 1352 | 184.744 | 0.930 | 0.926 | -0.004 |
| 1353 | 184.761 | 0.860 | 0.857 | -0.003 |
| 1354 | 184.777 | 0.790 | 0.790 | +0.001 |
| 1355 | 184.794 | 0.720 | 0.722 | +0.001 |
| 1356 | 184.811 | 0.650 | 0.654 | +0.002 |
| 1357 | 184.828 | 0.590 | 0.585 | -0.008 |
| 1358 | 184.845 | 0.520 | 0.517 | -0.008 |
| 1359 | 184.861 | 0.440 | 0.447 | +0.007 |
| 1360 | 184.878 | 0.370 | 0.378 | +0.007 |
| 1361 | 184.895 | 0.310 | 0.309 | -0.003 |
| 1362 | 184.912 | 0.240 | 0.241 | -0.002 |
| 1363 | 184.929 | 0.170 | 0.172 | -0.002 |
| 1364 | 184.946 | 0.100 | 0.104 | -0.002 |
| 1365 | 184.963 | 0.030 | 0.035 | -0.001 |
| 1366 | 184.979 | 0.000 (window gone) | 0.000 | 0.000 |
| 1371 | 185.063 | exact Home hash | - | - |

Other apps confirm the same linear rate:
- Music: regression slope -4.063/s => duration 246 ms; fitted start 144.734,
  scale 0 at 144.981;
- Photos: slope -4.070/s => 246 ms;
- Radio: slope -4.086/s => 245 ms.

The animation window is gone after ~245-250 ms.  The clip continues until
`waitHome()` sees the exact Home hash: frames 1366..1371 (Settings) and the
equivalent tail in other apps are the Home page finishing its own small
settle/icon change.  That tail is ~6 frames (~90-100 ms), giving a total clip
span of ~0.32 s (Settings 319 ms, Music 320 ms, Photos 319 ms; Radio 506 ms
because of a sparse late presentation).  Clock has 41 idle clock-tick frames
before its 20-frame transition (`191.263..191.584 s`, 321 ms).

Best-curve comparison on Settings precise scale data:
linear RMSE 0.0044, sine-out 0.0278, quad-out 0.0373, cubic-out 0.1060.
Linear is unambiguous.

Timing diagram:

```text
app -> home (Home button)   fitted t0 = 0, D ~244 ms
0 ms       61 ms       122 ms      183 ms      244 ms   +~90-100 ms
|----------|-----------|-----------|----------|----------- ... --|
s=alpha 1.00 0.75      0.50        0.25        0.00     Home settle
linear shrink+fade about screen center; s = alpha = 1 - u
```

## 3. Back swipe

Back swipe is interactive: the app screen translates right over a fixed Home
page.  The Home page does not move (`dx_home = 0` for all frames); its
brightness is dimmed at the start and brightens as the app leaves.

Measured Settings offsets (exact integer px, 26 frames, 187.393..187.952 s):

| Frame | t - 187.393 (ms) | App dx (px) | Home-underlay brightness / final |
|---:|---:|---:|---:|
| 1389 | 0 | 11 | 0.525 |
| 1390 | 33 | 22 | 0.543 |
| 1391 | 68 | 33 | 0.586 |
| 1392 | 85 | 44 | 0.609 |
| 1393 | 119 | 55 | 0.632 |
| 1394 | 136 | 66 | 0.665 |
| 1395 | 169 | 77 | 0.685 |
| 1396 | 186 | 89 | 0.705 |
| 1397 | 203 | 100 | 0.734 |
| 1398 | 237 | 111 | 0.751 |
| 1399 | 257 | 122 | 0.779 |
| 1400 | 290 | 133 | 0.795 |
| 1401 | 306 | 144 | 0.813 |
| 1402 | 340 | 155 | 0.843 |
| 1403 | 357 | 166 | 0.861 |
| 1404 | 391 | 182 | 0.893 |
| 1405 | 407 | 189 | 0.908 |
| 1406 | 424 | 196 | 0.923 |
| 1407 | 441 | 202 | 0.926 |
| 1408 | 458 | 208 | 0.940 |
| 1409 | 475 | 215 | 0.955 |
| 1410 | 492 | 221 | 0.969 |
| 1411 | 509 | 226 | 0.971 |
| 1412 | 526 | 232 | 0.985 |
| 1413 | 542 | 238 | 0.999 |
| 1414 | 559 | 240 (Home hash) | 1.000 |

Interpretation of the measured parts:

1. **Drag tracking (about 0.44 s).**  During the gesture the app offset is an
   integer translation that follows the finger ~1:1: early values are
   11, 22, 33, 44, 55, 66, 77, 89, 100, 111, 122, 133, 144, 155, 166 px,
   matching the scripted 200 px move in 18 equal steps (~11.1 px per 24.4 ms
   step).  In Settings and Music, first movement (dx=11) to dx~200 takes
   ~441 ms, matching the 440 ms scripted swipe.  Frame presentations during
   the drag are irregular (1 or 2 TE, average ~24 ms = touch-move rate).
   Clock's capture has a constant ~+6 px offset in the early drag samples
   (17, 28, 39, ...) and 5 idle clock-tick frames before the swipe; its
   active transition is still 0.542 s.
2. **Home underlay dim.**  Fixed Home is visible behind the sliding app.
   Its measured brightness relative to final Home rises from ~0.52 at dx=11
   to ~1.00 at dx=238, close to a linear 50% dark overlay that fades out:
   `brightness ~= 0.5 + 0.5 * (dx / 240)` (observed deviations up to ~0.03
   from color rounding/sampling).
3. **Release completion (~0.13-0.14 s).**  Once the app is near dx ~200 px
   (finger release; finger maximum is 200 px from x=16 to x=216), the
   remaining 40 px to dx=240 completes without further drag.  Points
   aligned by time before the Home frame (mean over 5 light apps, light
   apps agree within about 1 frame / 3-5 px):

| Time before Home (ms) | dx (px) |
|---:|---:|
| 136 | 197.4 |
| 119 | 204.0 |
| 102 | 210.0 |
| 85 | 216.4 |
| 68 | 222.4 |
| 51 | 227.8 |
| 34 | 233.8 |
| 17 | 238.8 |
| 0 | 240.0 |

   Fitted as `dx = 200 + 40 * f(u)` from release to Home:
   - near-linear / mild ease-out `1-(1-u)^1.2`: D = 132 ms, RMSE 1.3 px;
   - linear: D = 137 ms, RMSE 2.4 px;
   - quadratic ease-out: RMSE 4.4 px (too much early deceleration);
   - sine-out: RMSE 3.2 px; CA ease-out: RMSE 2.8 px.
   With 17 ms frame spacing (about 6 px per frame), completion is best
   described as **near-linear (~0.13-0.14 s from ~200 to 240 px)** with at
   most a very mild ease-out; a stronger quadratic/cubic ease-out is ruled
   out by the measured points.
4. Total active transition (first app shift -> exact Home) is 0.51-0.58 s
   across apps: Settings 0.559 s, Music 0.576 s, Photos 0.540 s,
   Radio 0.541 s, Podcasts 0.505 s, Videos 0.524 s active (clip starts at
   dx=22, missing one ~25 ms move), Fitness 0.524 s active, Clock 0.542 s
   active (+5 idle frames).  The scripted gesture itself is 440 ms.

Timing diagram:

```text
back swipe: app translates right over fixed dimmed Home
drag follows finger ~1:1 (~440 ms)      release completion ~132 ms
0 ms                               ~440 ms   ~572 ms
|----------------------------------|---------|
dx 0 px -> ~200 px (integer)       200 -> 240 px
release: near-linear / mild ease-out (power ~1.2)
Home underlay fixed, dim ~50% -> 0% roughly proportional to dx/240
```

## Uncertainties and capture limits

- Guest timestamps in `boot.log` have ms rounding and occasional skipped
  presentations (2 TE = ~34 ms gaps; one 3 TE gap in Radio launch).  All
  durations are therefore +/- ~17 ms at the frame level; fitted durations
  are much tighter because many frames constrain the curve.
- Launch scale precision: Settings bbox +/-0.005 scale units; other apps
  correlation fit biased low by ~0.005-0.01 in the middle (bbox vs
  correlation comparison at Settings), so the easing shape is robust but D
  is quoted as ~271 ms (range 267-277 ms).  Launch fit residuals (0.005 mean
  RMSE) are at the scale-measurement noise level.
- Home-return scale/opacity fit for page-0 apps (Music/Photos/Radio) has
  larger pixel residuals (Home icons themselves animate slightly during the
  settle tail), but the fitted linear slope/duration (245-247 ms) matches the
  clean Settings band measurement (244 ms).
- Back-swipe release start/end is quantized by 17 ms frames; the offset
  values themselves are exact integers (gray MAE <0.1), so dx is precise to
  +/-1 px.  The distinction between linear and power-1.2 ease-out is within
  the 1-frame timing jitter; quadratic and stronger ease-out are outside the
  measured residuals.
- Clock launch/home/back-swipe have dark or continuously ticking app content;
  its screen timestamps are used for duration, and its scale fit is marked
  noisy.  Only `full-CtEDWt` was fitted in detail; four other `full-*` runs
  were checked for the same A8 structure and frame counts, not re-fitted
  frame by frame.
