# Render performance and quality fallback (#16)

Status: instrumentation and fallback knob implemented and unit-tested; the
measurement below has **not** been run yet. This document defines it. No claim
of 60 fps is made anywhere: the simulation CPU cost (`~231 µs` per step as
reported by the benchmark) and the publish rate say nothing about how fast the
wallpaper renders. Frame rate must be measured on the reference desktop, and
this ticket's acceptance ("roughly 60 fps") depends on that run.

## Components under measurement

All under `package/contents/ui/components/`:

| File | Role |
|---|---|
| `BackgroundLayer.qml` | sky gradient + dust band + vignette, painted on size/quality change only |
| `NebulaLayer.qml` | soft radial-gradient clouds, additive, behind stars |
| `StarLayer.qml` | additive glow sprites for `star` objects |
| `CentralMassLayer.qml` | dense cores and black holes (violet rim, gravitational darkening, punched horizon) |
| `FrameMeter.qml` | frame pacing, p95, quality-level hysteresis |

`main.qml` is untouched. The integrator stacks the layers (background → nebula
→ central mass → star) and binds `FrameMeter.qualityLevel` into each layer's
`qualityLevel`.

## What is timed

The quantity of interest is **presented frame interval** for the window that
contains the wallpaper item, not paint-function duration:

- `FrameMeter` receives one sample per render loop iteration from a
  `FrameAnimation` and stores the wall-clock delta.
- A frame "drops" when its interval exceeds `1000/60 ms ≈ 16.7 ms`. Because a
  composited 60 Hz output cannot present faster than 16.7 ms, a *sustained*
  p95 above ~19 ms indicates actual missed presentations rather than
  measurement noise.
- Paint cost can be broken out separately (Canvas `onPaint` duration,
  `CentralMassLayer` vs `StarLayer`) when diagnosing, but it is **not** the
  headline number: cheap paint with a starved render thread still drops
  frames.

### Precision limitation (read before trusting a number)

`FrameMeter` derives deltas from `Date.now()`, i.e. integer milliseconds.
At 16.7 ms frames that is ±1 ms of quantisation, which is fine for a p95
trend across hundreds of frames but not a sub-millisecond profiler. The
upgrade path, if the measurement needs sharper data, is a small C++ helper
exposed to QML that timestamps `QQuickWindow::beforeRendering` /
`afterRendering` with `QElapsedTimer` (monotonic, sub-ms). That helper is out
of scope for this ticket; `FrameMeter.sampleFrame(dtMs)` is already the seam
it would feed.

## Measurement method

1. **Warm-up.** Discard the first 3 s (≈180 frames) after the scene first
   paints: Canvas backing-store allocation, first gradient/shader compile and
   cold caches all land there. `FrameMeter.reset()` is called at the end of
   warm-up.
2. **Window.** Collect at least 30 s of steady state per configuration
   (≈1800 frames at 60 Hz). Report p95, p99, mean, max and the count of
   intervals > 20 ms. p95 — not mean — is the decision statistic: a mean of
   16 ms hides a 40 ms stall every second.
3. **Configurations.** Same binary, same seed, three output geometries on the
   nested virtual compositor:
   - one output, `1280×800`, dpr 1;
   - two outputs, `1280×800` each, dpr 1 (two containments, two wallpaper
     roots — the publish fan-out matters, not just pixels);
   - one output, `2560×1600` logical at `scale 2` (dpr 1 in the nested run) to
     show the cost curve with pixel area.
   Record the actual `dpr` and logical sizes from the output probe; do not
   assume them.
4. **Scene.** Capture one real `RenderFrame` (objects + clouds) from the
   service at a representative tick and replay it as the fixture, so the
   measurement is about rendering the shipped scene, not a placeholder. Also
   run a synthetic stress fixture (e.g. 4× the star count) to find the
   degradation point.
5. **Repeat** each configuration at quality levels 0/1/2 by pinning
   `FrameMeter.autoQuality = false` and setting `qualityLevel`, to publish a
   frame-time-vs-quality curve.

## Quality steps and thresholds

`FrameMeter` defaults: `windowSamples: 30` (≈0.5 s at 60 Hz),
`degradeP95Ms: 19.0`, `recoverP95Ms: 13.0`, `degradeWindows: 2`,
`recoverWindows: 6`.

| Level | Label | StarLayer | NebulaLayer | CentralMassLayer | BackgroundLayer |
|---|---|---|---|---|---|
| 0 | full | 2 glow passes, scale 1.0 | 2-stop gradient, wide skirt | outer bloom + photon ring | dust band + vignette |
| 1 | balanced | 1 glow pass, scale 0.85 | tighter gradient | bloom + rim, no skirt | dust band + vignette |
| 2 | reduced | core only, scale 0.7 | flat translucent discs | flat ring, no gradients | flat sky |

Rules (asymmetric on purpose — degrade fast, recover slowly):

- Degrade one level when p95 > 19 ms for **2 consecutive** windows
  (≈1 s of sustained >52 fps miss).
- Recover one level when p95 < 13 ms for **6 consecutive** windows
  (≈3 s of headroom; ~77 fps means ~30 % margin before it can flap back).
- Between 13 ms and 19 ms neither counter advances; streaks decay rather than
  reset, so a single bad window inside a good run does not cancel the trend.
- Level is clamped to `[minQuality, maxQuality]`.

These thresholds are starting values chosen to sit either side of 16.7 ms by
more than the ±1 ms quantisation. They are **to be calibrated** from the
measurement in step 5; if level 2 still misses 60 fps the reference scene is
over budget and the sprite/star budgets must change, not just the thresholds.

## Runnable plan (nested harness)

Reuses the disposable lane in `runtime/nested-plasma-check.sh` (private
`dbus-run-session`, private `XDG_*`/`HOME`, `kwin_wayland --virtual`). No live
session, no `plasmashell --replace`.

The probe itself is deliberately not committed here: it needs the captured
`RenderFrame` fixture and the layer composition, which belong to the
integration branch. The intended probe is a Qt Quick Test that instantiates
the four layers at full output size, runs `FrameMeter` with `running: true`,
waits for the warm-up, then prints `fps`, `p95FrameMs`, `p99` (computed by the
probe) and `qualityLevel` for `TAB` seconds. Shape:

```bash
# 1. Private build + install into a throwaway prefix (never /usr).
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_INSTALL_PREFIX="$PWD/stage"
cmake --build build -j"$(nproc)"
cmake --install build

# 2. Nested compositor with virtual outputs — same pattern as
#    runtime/nested-plasma-check.sh.
export XDG_RUNTIME_DIR="$(mktemp -d)"; chmod 700 "$XDG_RUNTIME_DIR"
timeout 120s kwin_wayland --virtual --socket gc-render-perf \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --width 1280 --height 800 --output-count 2 &

# 3. Probe: layers sized to the probed output rectangle, fixture = captured
#    RenderFrame, TAB=30 s, quality pinned per run.
QT_QPA_PLATFORM=wayland WAYLAND_DISPLAY=gc-render-perf \
QML_IMPORT_PATH="$PWD/build/qml" \
/usr/lib/qt6/bin/qmltestrunner -platform wayland \
    -input tests/qml-components-bench.qml \
    -tab 30 -level 0 > perf-level0.log

# 4. Repeat for -level 1, -level 2, and for the auto-quality run
#    (autoQuality true, stress fixture) to demonstrate a fallback transition.
```

Pass criteria for #16, recorded per configuration in the log:

- `p95FrameMs <= 19` at level 0 on the reference scene at the reference
  resolution (one 1280×800 output) — "roughly 60 fps".
- With the stress fixture, `qualityLevel` reaches 2 while `p95FrameMs` stays
  `<= 19`: quality fell before the frame budget broke.
- `qualityLevel` never rises more than one step per ~3 s and never oscillates
  (no A→B→A within 10 s).

`ctest` covers the deterministic half of this: `render-framemeter` proves the
statistics and hysteresis against synthetic frame times; it does not measure a
GPU, a compositor or a real output. The nested run is the missing evidence and
must be performed before #16 is closed.

## Allocation / cost discipline in the layers

- Star glow is concentric additive discs with colour strings memoised in a
  bounded palette; no gradient is created per star per frame.
- Beyond the bounded palette, the star paint loop allocates nothing.
- Clouds are order-tens, so `createRadialGradient` per cloud per repaint is
  accepted; level 2 removes those allocations entirely.
- `BackgroundLayer` repaints only on size/quality/colour change, not per tick.
- Layers repaint on the publish tick (≈30 Hz), not on every animation frame;
  `FrameMeter` is the only per-frame consumer.
- Canvas uses `Canvas.Cooperative`; no per-frame `Qt.createQmlObject`, no
  particle systems, no dynamic item creation.
