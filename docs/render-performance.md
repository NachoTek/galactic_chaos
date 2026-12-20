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
| `ComposedRenderer.qml` | the four layers in draw order + `FrameMeter`; owns the single shared object surface the three object layers paint into (#29) |
| `FrameMeter.qml` | frame pacing, p95, quality-level hysteresis (the in-app policy) |
| `ViewClip.js` | the one clip rule: a body is drawn in a view when its drawn extent intersects it (bounds overlap, so a body straddling a seam is drawn on both sides) |
| `WorldView.qml` | what one display shows of the World: the placeholder painter, the projection, the clip and the repaint discipline; hosts `ComposedRenderer`. Loaded by `main.qml` and by the Viewer's `VirtualOutput` |

`main.qml` instantiates `WorldView`, which instantiates `ComposedRenderer` with the live
`WorldServiceClient.objects` list and the per-view `viewX`/`viewY` that `main.qml`
takes from `TopologyModel`, preserving the `Screen.name` view selection, the half-open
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
written to `runtime/evidence/perf-<UTC timestamp>/` (git-ignored). The
2026-12-10 re-measurement on `4782ca0` is also committed with its raw data under
`docs/perf/` (see "Committed evidence" below). The probe can also be run
directly:

```bash
galactic-chaos-frame-probe \
  --qml package/contents/ui/components/ComposedRenderer.qml \
  --fixture runtime/fixtures/scene-69.json \
  --capture-width 3840 --capture-height 1080 \
  --outputs 1 --quality 0 --warmup 3 --duration 30 --label my-run
```

The probe prints one `RESULT {...}` JSON line with the aggregate and per-view
statistics.

## Recorded results — 2026-12-10 (lane run on `9caf526`)

Host: Plasma/KWin 6.8.4, Qt 6.12.1, nested `kwin_wayland --virtual`, dpr 1,
private XDG tree and DBus session. **This table was measured on `9caf526` in a
lane worktree whose evidence directory (`perf-20261210T171236Z/`) no longer
exists**, so it cannot be re-derived; it is kept as context only. The citable,
current-head measurement with committed raw data is
`docs/perf/2026-12-10-paced-frames.md` (section "Committed evidence" below).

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

## Committed evidence — 2026-12-10 re-run on `4782ca0`

Re-measured with the same harness on commit `4782ca0` (this branch), with the raw
per-frame intervals committed under `docs/perf/raw/`:
`docs/perf/2026-12-10-paced-frames.md`.

| Configuration | Variant | objects | p50 (ms) | p95 (ms) | p99 (ms) | max (ms) | >20 ms | frames | quality |
|---|---|---|---|---|---|---|---|---|---|
| 1 × 1280×800 | real scene, q0 | 81 | 16.67 | **17.21** | 17.68 | 20.44 | 2 | 1799 | 0 |
| 1 × 1280×800 | 4×, q0 | 324 | 17.24 | 60.62 | 78.52 | 115.09 | 370 | 1230 | 0 |
| 1 × 1280×800 | 4×, auto | 324 | 16.67 | 18.36 | 19.21 | 37.87 | 8 | 1794 | 0 |
| 2 × 1280×800 | real scene, q0 | 81 | 16.68 | **18.10** | 19.74 | 31.30 | 32 | 3599 | 0 |
| 2 × 1280×800 | 4×, q0 | 324 | 16.90 | 20.78 | 23.45 | 32.82 | 328 | 3547 | 0 |
| 1 × 2560×1600 | real scene, q0 | 81 | 16.81 | **18.59** | 21.07 | 36.49 | 29 | 1768 | 0 |
| 1 × 2560×1600 | 4×, q0 | 324 | 30.24 | 37.76 | 40.15 | 44.53 | 769 | 1065 | 0 |

Run at load average ≈4.6. The single-output configuration was repeated at load
≈8.9 and gave real-scene p95 **21.66 ms** (4× q0 28.39 ms, auto p95 18.01 ms at
level 2). The 4× / q0 cell is strongly host-sensitive (18.53 / 60.62 / 28.39 ms
across three runs) and is not a stable renderer property; see the artefact for
the two runs side by side.

### What "60 fps" means here

The numbers above are **presented-frame intervals under a forced continuous
repaint**. The shipped wallpaper does not repaint at 60 Hz: its layers repaint
once per ~30 Hz service publish (`WorldView`, on `onObjectsChanged`), plus a
`FrameMeter` sample per compositor frame. So the honest description of the
shipped behaviour is **60 Hz compositor frame pacing with a ~30 Hz scene
update**; only the probe's `driveFrames` produces 60 Hz repaints of the scene
itself. Issue #16 / US-28 ("roughly 60 fps") should be read with that
distinction; changing the shipped cadence is a code decision (Lane B), not a
documentation one.

## Composition cost and the shared object surface (#29)

Measured attribution (2 x 1920x1080, real 81-object fixture, quality 0, nested
`kwin_wayland --virtual`, RTX 3070) is in
`docs/perf/2026-12-10-renderer-perf-29.md`. The short version:

- The cost was **not** drawing. Per-layer `onPaint` time is 0.05-0.40 ms per
  view per frame for all three object layers together; a single layer (any of
  them) sits at the vsync floor.
- The cost was the number of full-screen `Canvas` surfaces the composition
  repainted per presented frame. Control runs that repaint N empty full-screen
  canvases and draw nothing: 1 surface 17.16 ms p95, 2 surfaces 17.12 ms,
  4 surfaces 34.97 ms, 8 surfaces 78.19 ms. The shipped four-layer stack was
  three repainting object surfaces per view (22.02 ms p95).
- The fix: the three object layers expose `paintContent(c, w, h)` and
  `ComposedRenderer` sets `selfPainting: false`, painting all three into one
  full-screen `Canvas` in the same draw order with the same per-layer
  composites. The background keeps its own surface because it is static per
  size/quality. Two dynamic surfaces per process instead of six.

Result on the shipped two-1080p workload: p95 22.08 -> 17.39 ms (-21 %, the
vsync-locked floor is ~17.1), p99 28.65 -> 18.10 ms, intervals over 20 ms
218 -> 0. Where the renderer was genuinely the bottleneck (4x objects, or
2560x1600) p95 improves 47-55 %. Animated workload (Lane B's `--animate`,
540 scene updates per 15 s): p95 23.43 -> 19.07 ms, p99 28.24 -> 20.18 ms.
Visual parity: 0.42 % of pixels differ, all strictly brighter, max 69/255,
none darker (star glow adds onto nebulae instead of being composited over
them); evidence `docs/perf/raw/perf29-parity.png`.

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
- The three object layers share one full-screen `Canvas` per view
  (`ComposedRenderer.objectSurface`, #29). Repainting three separate full-screen
  surfaces per frame was the dominant cost: three clears plus three 8 MB texture
  uploads, regardless of how little was drawn into them.
- In the wallpaper, the shared object surface repaints on the publish tick
  (≈30 Hz), not on every animation frame; `FrameMeter` is the only per-frame
  consumer.
- Canvas uses `Canvas.Cooperative`; no per-frame `Qt.createQmlObject`, no
  particle systems, no dynamic item creation.
- `Canvas` is a CPU rasteriser: each repaint is one clear + one texture upload
  of an output-sized surface. That upload is the residual cost this design
  cannot remove without replacing Canvas with shader/instanced rendering.

## Test coverage

- `ctest` (**41 tests on a Plasma host**; Plasma-free CI runs all but the
  host-only `appstreamtest` and `render-mainload`) covers the
  deterministic half: layer load/clip/counts, the clip rule and the layers
  counting and painting by it (`worldservice-seam`), the view module's
  repaint discipline (`render-worldview`),
  `FrameMeter` statistics and hysteresis against synthetic frame times, the
  composed-renderer fixture split, and the package root (`main.qml`) loading
  offscreen with the four-layer stack.
- `runtime/measure-paced-frames.sh` is the display measurement; it is not a
  ctest because it needs a compositor, a fixture and 30 s per run. It was
  executed for the table above.

## Live acceptance — 2026-12-11 (`919b568`)

Measured on DK's session (NVIDIA RTX 3070, `nvidia` driver, Wayland, Plasma
6.8.4; `plasmashell` PID 2114 and `kwin_wayland` PID 2101 alive before and after;
`appletsrc` hash unchanged). Three outputs connected (DP-3 1920×1080@100,
DP-2 1920×1080@240, DP-1 1920×1080@100), all **scale 1**; the probe covered
DP-3 + DP-1 as two full-screen `QQuickWindow`s. Probe built from `919b568`; the
"before" runs use the **same binary** against the `fe608de` QML tree extracted
to `/tmp` — a controlled A/B, not a comparison against yesterday's numbers. 81
objects, quality 0, 3 s warm-up + 30 s, three runs each, probe window
`frameSwapped` timestamps (not containment scanout).

| workload | `fe608de` QML | `919b568` QML | pooled p99 (after) | >20 ms (after) |
|---|---|---|---|---|
| 1 output static | — | **10.66 / 10.91 / 10.98 ms** | 11.47–20.89 | 1–31 |
| 2 outputs static | 29.75 / 30.54 / 30.81 ms | **10.45 / 11.91 / 10.67 ms** | 11.21–28.45 | 0–106 |
| 2 outputs animated | 32.09 / 31.75 / 31.08 ms | **12.62 / 12.36 / 12.42 ms** | 13.35–14.57 | 0–23 |

Per-view after: 2× static DP-3 10.48–11.61, DP-1 10.43–12.00; 2× animated
DP-3 11.87–12.22, DP-1 12.63–12.85. Animated runs: 990 scene updates, 78 of 81
objects moved, mean displacement 108.9 px, `deterministic:true` across runs.
Every after-run is inside the 19 ms bound, static and animated, pooled and per
view; the A/B is a ~62–66 % p95 reduction at matched conditions.

Honesty notes: two runs carried ambient hitches (1× run 2 max 259.71 ms; 2×
static run 2 p99 28.45 ms / 106 over 20 ms) while the other seven were clean;
reported rather than smoothed. The animated workload is heavier than static by
design (World stepping at 30 Hz), so its before/after is compared only against
its own animated baseline. Yesterday's 28.71 ms figure was a different binary
and a different display configuration and is consistent with today's "before"
(≈30 ms) rather than a like-for-like baseline. `frameSwapped` is a renderer
bound, not wallpaper containment scanout; mixed DPR, >2 outputs and real
containment remain unmeasured.

