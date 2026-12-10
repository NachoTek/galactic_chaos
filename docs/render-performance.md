# Render performance and quality fallback (#16)

Status: the stylized layers are integrated into the wallpaper (#15) and the
composed renderer has been measured on the disposable nested compositor lane
(#16). Measurement is **not** proof of 60 fps on a real desktop session: the
nested outputs are headless virtual outputs on this host, with no real GPU
scanout and no Plasma wallpaper containment. The numbers below are presented
frame intervals for the shipped composition under a forced continuous repaint;
they bound the renderer's cost, they do not certify the live session.

## Components under measurement

All under `package/contents/ui/components/`:

| File | Role |
|---|---|
| `BackgroundLayer.qml` | sky gradient + dust band + vignette, painted on size/quality change only |
| `NebulaLayer.qml` | soft radial-gradient clouds, additive, behind stars |
| `CentralMassLayer.qml` | dense cores and black holes (violet rim, gravitational darkening, punched horizon) |
| `StarLayer.qml` | additive glow sprites for `star` objects |
| `ComposedRenderer.qml` | the four layers in draw order + `FrameMeter`; what `main.qml` instantiates and what the probe measures |
| `FrameMeter.qml` | frame pacing, p95, quality-level hysteresis (the in-app policy) |

`main.qml` now instantiates `ComposedRenderer` with the live
`WorldServiceClient.objects` list and the per-view `viewX`/`viewY` from
`TopologyModel`, preserving the `Screen.name` view selection, the half-open
seam clip (an object straddling the boundary is drawn clipped on both sides),
the no-World-origin rule (no matching view ⇒ nothing drawn), and the original
placeholder until the client is `Ready`. `FrameMeter.qualityLevel` is bound
into every layer through `ComposedRenderer.activeQuality`; `autoQuality` is on
by default and `qualityPin` (0/1/2) pins a level for measurement.

## What is timed

The quantity of interest is **presented frame interval** — the time between
successive `QQuickWindow::frameSwapped` signals — not paint-function duration
and not a QML animation callback:

- `runtime/frameprobe.cpp` creates one `QQuickView` per output, each holding
  the real `ComposedRenderer` at that output's logical size and World origin.
- It connects `QQuickWindow::frameSwapped` and timestamps with a monotonic
  `QElapsedTimer` at nanosecond resolution.
- `ComposedRenderer.driveFrames` repaints the object layers on every rendered
  frame, so the probe measures a continuously painting wallpaper. The shipping
  wallpaper repaints on the ~30 Hz publish tick; the probe workload is the
  honest worst case.
- Intervals longer than 2000 ms are dropped as stalls (suspension, debugger),
  matching `FrameMeter`'s clamp rationale.

A frame "drops" above `1000/60 ms ≈ 16.7 ms`; a *sustained* p95 above ~19 ms
is the degrade decision (see thresholds below), chosen to sit beyond
measurement noise. `FrameMeter` inside the app still derives its deltas from
`Date.now()` (integer ms). That ±1 ms quantisation is why the **measurement**
uses the C++ `frameSwapped` probe; `FrameMeter`'s own statistics are covered
deterministically by the `render-framemeter` ctest.

## Fixture — the real 69-star scene

`runtime/fixtures/scene-69.json` was captured from the real
`galactic-chaos-worldservice` (frozen World1 `Snapshot()`), not synthesised:

- seed `24301`, default two-output 1920×1080 topology, captured at published
  tick **1002** while the service ran at 8× pace;
- 81 published objects: **69 stars**, 3 clouds (`nebula`/`supernova-remnant`),
  9 `central` masses, 0 black holes at that tick.

The probe scales the fixture's 3840×1080 World span to each run's World
(two 1280×800 outputs ⇒ 2560×800; one 2560×1600 output ⇒ 2560×1600), so every
configuration renders the same 69 real stars. The forced-load variant repeats
that object list 4× (324 objects, 276 stars), tiled into quadrants of the World
so the copies cover distinct pixels rather than overdrawing the same ones.

## Measurement method

1. **Warm-up.** The first **3 s** are discarded (Canvas backing-store
   allocation, first gradient compile, cold caches).
2. **Window.** **30 s** of steady state per run (≈1800 frames at 60 Hz),
   reported as p50/p95/p99/max (nearest rank), mean, frame count, and the
   count of intervals > 20 ms.
3. **Configurations.** One 1280×800 output; two 1280×800 outputs (two
   `QQuickView`s in one process, i.e. the two-containment fan-out); one
   2560×1600 logical output. Each with the real fixture (quality pinned to 0)
   and with the 4× fixture (quality pinned to 0). The one-output configuration
   also ran the 4× fixture with the automatic policy enabled.
4. **Supplemental quality curve** on one 1280×800 output at 4× load: quality
   pinned to 1 and 2, plus an auto re-run.

### Exact command

```bash
# Builds runtime/measure-build/galactic-chaos-frame-probe, then runs every
# configuration inside dbus-run-session + nested kwin_wayland --virtual.
runtime/measure-paced-frames.sh
# Defaults: --warmup 3 --duration 30
```

Evidence (logs, raw per-frame intervals, `results.jsonl`, `summary.txt`) is
written to `runtime/evidence/perf-<UTC timestamp>/` (git-ignored). The probe
can also be run directly:

```bash
galactic-chaos-frame-probe \
  --qml package/contents/ui/components/ComposedRenderer.qml \
  --fixture runtime/fixtures/scene-69.json \
  --capture-width 3840 --capture-height 1080 \
  --outputs 1 --quality 0 --warmup 3 --duration 30 --label my-run
```

The probe prints one `RESULT {...}` JSON line with the aggregate and per-view
statistics.

## Recorded results — 2026-12-10

Host: Plasma/KWin 6.8.4, Qt 6.12.1, nested `kwin_wayland --virtual`, dpr 1,
private XDG tree and DBus session. Raw intervals kept in
`runtime/evidence/perf-20261210T171236Z/`.

| Configuration | Variant | objects | p50 (ms) | p95 (ms) | p99 (ms) | max (ms) | >20 ms | frames | quality |
|---|---|---|---|---|---|---|---|---|---|
| 1 × 1280×800 | real scene, q0 | 81 | 16.68 | **17.24** | 18.01 | 20.85 | 2 | 1800 | 0 |
| 1 × 1280×800 | 4×, q0 | 324 | 16.69 | 18.53 | 22.47 | 39.23 | 24 | 1786 | 0 |
| 1 × 1280×800 | 4×, auto | 324 | 17.09 | 35.72 | 52.38 | 75.70 | 398 | 1487 | 2 |
| 2 × 1280×800 | real scene, q0 | 81 | 16.68 | **18.61** | 21.02 | 35.29 | 90 | 3539 | 0 |
| 2 × 1280×800 | 4×, q0 | 324 | 16.82 | 21.58 | 27.95 | 37.22 | 415 | 3560 | 0 |
| 1 × 2560×1600 | real scene, q0 | 81 | 16.66 | **17.69** | 20.18 | 52.06 | 20 | 1790 | 0 |
| 1 × 2560×1600 | 4×, q0 | 324 | 25.03 | 37.63 | 40.25 | 62.01 | 870 | 1127 | 0 |

Supplemental quality curve (one 1280×800 output, 4× fixture, 30 s each):

| Variant | p50 | p95 | p99 | max | >20 ms | frames | quality |
|---|---|---|---|---|---|---|---|
| pinned q1 | 16.67 | 17.87 | 18.54 | 25.25 | 5 | 1800 | 1 |
| pinned q2 | 16.66 | 17.36 | 17.96 | 21.82 | 1 | 1797 | 2 |
| auto, re-run | 16.67 | 18.10 | 18.75 | 35.44 | 7 | 1796 | 0 (trace [0]) |

The first auto run (`quality_trace [0,1,2]`) dropped from level 0 to 2 after
its p95 exceeded the 19 ms threshold and then reported p95 35.72 ms for the
whole window. The immediate re-run of the identical configuration held p95
18.10 ms and never degraded. The most likely cause is transient host
contention during that run (the nested compositor, portal helpers and the
measurement process share a headless software path), not a scene cost that
level 2 failed to fix. It is reported as-is because the thresholds were not
tuned to make it pass; the fallback path demonstrably engaged (0→1→2), but
that run is not evidence that the fallback restores 60 fps when the stall is
outside the renderer.

## Verdict against #16

- **Real scene, one 1280×800 output:** p95 **17.24 ms** (≈58 fps by p95), under
  the 19 ms degrade threshold. On the nested lane this is "roughly 60 fps".
- **Two outputs:** p95 **18.61 ms**, still under 19 ms, but p99 21.02 ms and
  90 intervals >20 ms show a heavier tail than one output.
- **2560×1600 logical:** p95 **17.69 ms**, with 20 intervals >20 ms and a 52 ms
  maximum: baseline holds p95, with occasional stalls.
- **4× load:** one output pinned q0 stays under at p95 18.53 ms (tail to
  22.47); two outputs (21.58 ms) and 2560×1600 (37.63 ms) exceed the 19 ms
  budget as measured.
- **Fallback:** the automatic policy engaged (trace `[0,1,2]`) when its p95
  crossed 19 ms. Pinned levels 1 and 2 at 4× load measured p95 17.87 and
  17.36 ms, so cheaper levels do reduce render cost; in the anomalous auto run
  the external stall dominated.

**No 60 fps claim is made for the live session.** Every number here comes from
a nested headless compositor driving virtual outputs, with one full
composition repaint per presented frame. It proves the composed QML/Canvas
renderer can produce ~60 Hz intervals at the tested sizes in that lane, and
that the quality levels change cost as intended. It does not exercise a real
GPU, real scanout, the Plasma wallpaper containment, mixed DPR or the real
publish loop, and a real session may be faster or slower.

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

These thresholds were **not** tuned after the measurement. The 4× /
2560×1600 result above budget is reported as-is; if that scene must hold
60 fps, the sprite/star budget or the draw technique needs to change, not just
the thresholds.

## Allocation / cost discipline in the layers

- Star glow is concentric additive discs with colour strings memoised in a
  bounded palette; no gradient is created per star per frame.
- Beyond the bounded palette, the star paint loop allocates nothing.
- Clouds are order-tens, so `createRadialGradient` per cloud per repaint is
  accepted; level 2 removes those allocations entirely.
- `BackgroundLayer` repaints only on size/quality/colour change, not per tick.
- In the wallpaper, layers repaint on the publish tick (≈30 Hz), not on every
  animation frame; `FrameMeter` is the only per-frame consumer.
- Canvas uses `Canvas.Cooperative`; no per-frame `Qt.createQmlObject`, no
  particle systems, no dynamic item creation.

## Test coverage

- `ctest` (31 tests) covers the deterministic half: layer load/clip/counts,
  `FrameMeter` statistics and hysteresis against synthetic frame times, the
  composed-renderer fixture split, and the package root (`main.qml`) loading
  offscreen with the four-layer stack.
- `runtime/measure-paced-frames.sh` is the display measurement; it is not a
  ctest because it needs a compositor, a fixture and 30 s per run. It was
  executed for the table above.
