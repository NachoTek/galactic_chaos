# Renderer composition cost — attribution and fix (#29)

Status: implemented on `gc/renderer-perf`, measured on this host. This file is
the auditable artefact: the ablation that names the cost, the change, the
before/after tables with the same command shape, the parity check, and the
limits of what the numbers prove.

Ticket #29 said the wallpaper "showed the screens but there was no animation or
movement, nothing really happened". That sentence was two things at once: the
frame-pacing probe renders a frozen fixture (composition benchmark — Lane B owns
an animated lane on `gc/animation-proof`), and the shipped renderer cost real
time **per recomposition**, which is what this lane fixes.

## Verdict

The dominant per-frame cost was **not** drawing. It was the number of
full-screen `Canvas` render surfaces the composition repainted per presented
frame. Three object layers plus a background meant three 1920×1080 Canvas
surfaces per view being cleared, re-rasterised and re-uploaded every frame. On
this host that sat right at a throughput cliff: 2 surfaces per process were
free, 4 were free, 6 (the shipped composition) already missed vsync, 8 fell to
35 ms p95, 16 to 78 ms.

The fix paints all three object layers into **one** full-screen surface per
view, in the same draw order with the same per-layer composites, leaving the
static background on its own surface. Two dynamic surfaces per process instead
of six.

## Host and method

| Item | Value |
|---|---|
| Commit before | `fe608de` (worktree `/home/terminalsausage/repos/gc-wt-rperf`) |
| GPU | NVIDIA GeForce RTX 3070, driver 620.85.02, OpenGL 3.2 (NVIDIA 620.85.02) |
| Kernel | `7.3.8-1-cachyos x86_64` |
| Qt / QRhi | 6.12.1, `threaded` render loop, OpenGL backend |
| Plasma / KWin | 6.8.4 / 6.8.4 (`kwin_wayland --virtual`) |
| CPU threads | 12 |
| Load average during the runs | 2.9–4.6 (shared host, sequential runs) |
| Outputs | `kwin_wayland --virtual`, dpr 1, private socket per run |
| Timing source | `QQuickWindow::frameSwapped`, `QElapsedTimer` ns (unmodified `runtime/frameprobe.cpp`) |

Every run is a disposable nested compositor: private `dbus-run-session`,
private `XDG_*` trees under `mktemp -d`, its own `kwin_wayland --virtual`
socket, own process group, torn down by group. The live session, `wayland-1`,
`plasmashell` and `kwin` were never touched; no `plasmashell --replace`.

Command shape (identical before and after; `--qml` is the only thing that
changed):

```bash
kwin_wayland --virtual --socket <private> --width 1920 --height 1080 --output-count 2
galactic-chaos-frame-probe --qml <ComposedRenderer.qml> \
  --fixture runtime/fixtures/scene-69.json \
  --capture-width 3840 --capture-height 1080 \
  --outputs 2 --multiply 1 --quality 0 --warmup 3 --duration 15
```

Because the "before" tree is `HEAD`, the old renderer was extracted with
`git show HEAD:package/contents/ui/components/<file>.qml` into a scratch
directory and measured by passing its `ComposedRenderer.qml` to the same probe
binary. Same binary, same fixture, same geometry, same flags.

## Attribution

All three experiments below are 2 × 1920×1080, the real 81-object fixture,
quality pinned to 0, 3 s warm-up, 12 s window, nested compositor.

### 1. Per-layer ablation

`ComposedRenderer` variants with subsets of the layer stack (each variant paints
exactly the layers it keeps, per frame, as the probe drives it):

| Layers repainting per frame (per view) | p50 | p95 | p99 | > 20 ms |
|---|---|---|---|---|
| bg + nebula | 16.67 | **17.08** | 17.82 | 0 |
| bg + nebula + central masses | 16.68 | **17.49** | 18.36 | 3 |
| bg + nebula + masses + stars (= shipped) | 16.90 | **22.02** | 28.49 | 148 |
| stars only | 16.69 | **16.99** | 17.30 | 0 |
| bg + stars | 16.69 | **17.23** | 17.82 | 0 |
| shipped `ComposedRenderer`, unmodified | 16.88 | **21.61** | 28.23 | 126 |

No single family is expensive: any one of them alone is at the vsync floor. The
jump happens when the fourth full-screen surface is added on top of the other
three. That is a surface lifecycle cost, not a drawing cost — confirmed next.

Rows `ab-none` / `ab-bg` produced no frames at all: with nothing requesting a
repaint the window goes idle, which is why the background-only row cannot be
timed this way (the background is also static in the shipped wallpaper).

### 2. Empty-surface curve (the decisive experiment)

Same geometry, but the scene is N full-screen `Canvas` items that repaint every
frame and draw **nothing** (one clear each). No gradients, no arcs, no objects:

| Full-screen surfaces repainting per frame (per view) | p50 | p95 | p99 | > 20 ms |
|---|---|---|---|---|
| 1 | 16.68 | 17.16 | 18.15 | 2 |
| 2 | 16.67 | 17.12 | 18.44 | 2 |
| 4 | 20.22 | **34.97** | 42.57 | 598 |
| 8 | 45.07 | **78.19** | 92.58 | 453 |

Painting nothing at all is more expensive than painting the whole galaxy once
the surface count crosses the cliff (4 empty surfaces: 34.97 ms vs the real
4-layer scene: 22.02 ms). Cost tracks surfaces, not pixels drawn.

### 3. Time inside `onPaint`

Instrumented copies of the three layers accumulated `Date.now()` deltas around
the paint body (2 s windows, ~107 paints per window per view; ±1 ms
quantisation averaged out):

| Layer | ms per paint | drawn objects per view |
|---|---|---|
| NebulaLayer | 0.10 – 0.30 | 3 |
| CentralMassLayer | 0.09 – 0.21 | 4 |
| StarLayer | 0.05 – 0.40 | 30 |

Under 1 ms of drawing per view per frame in total. The remaining ~5 ms of the
22 ms p95 was Canvas surface clear + upload + composite of three full-screen
layers, outside the paint body.

## The change

`package/contents/ui/components/`:

- `StarLayer`, `NebulaLayer`, `CentralMassLayer`: the drawing loop moves from
  the layer's own `Canvas.onPaint` into `paintContent(c, w, h)`, which draws
  into any 2D context. A `selfPainting` property (default `true`) keeps the
  existing standalone behaviour; when `false` the layer's own Canvas is hidden
  and not repainted.
- `ComposedRenderer`: sets `selfPainting: false` on the three object layers and
  owns one `Canvas` (`objectSurface`) that calls `nebula.paintContent`,
  `masses.paintContent`, `stars.paintContent` in that order — the same draw
  order and the same per-layer composite operations (`lighter`, with the black
  hole's `source-over` horizon punch) as before. `refresh()` requests one
  repaint of that surface. The background keeps its own surface (static per
  size/quality, so it is not repainted per frame).
- The `FrameMeter` → `activeQuality` → layer quality path is unchanged; a
  quality change now also repaints the shared surface (`onActiveQualityChanged`).

Nothing else changed: no layer got cheaper visually, the quality knob levels are
untouched, the seam clip (`clipExtent`, bounds-overlap, half-open views) is byte
for byte the code it was, and `runtime/frameprobe.cpp` / `measure-paced-frames.sh`
/ `nested-plasma-check.sh` are untouched.

Alternatives considered and rejected on measurement:

- `renderTarget: Canvas.FramebufferObject` with `Canvas.Immediate`: **worse**
  (2 canvases already 17.25 ms, 4 canvases 48.74 ms p95 — no win, adds render
  thread work).
- Caching "slow" layers and only repainting when content changes: does not help
  the animated workload (every object moves; Lane B reports 78 objects moving,
  mean displacement 70 px per 15 s) and would turn the forced-repaint probe into
  an idle-window measurement. Not done.

## Before / after

Same binary, same fixture, same geometry, quality pinned to 0, 3 s warm-up,
15 s window. `before` = `fe608de`, `after` = this branch.

| Configuration | p50 | p95 | p99 | > 20 ms | frames |
|---|---|---|---|---|---|
| 2 × 1920×1080, 81 objects — before | 16.86 | **22.08** | 28.65 | 218 | 1784 |
| 2 × 1920×1080, 81 objects — after | 16.69 | **17.39** | 18.10 | **0** | 1799 |
| 2 × 1920×1080, 4× (324 objects) — before | 20.63 | **41.23** | 60.51 | 707 | 1328 |
| 2 × 1920×1080, 4× (324 objects) — after | 16.68 | **18.61** | 20.61 | 33 | 1739 |
| 1 × 2560×1600, 81 objects — before | 16.82 | **19.15** | 20.99 | 23 | 851 |
| 1 × 2560×1600, 81 objects — after | 16.68 | **17.26** | 17.60 | 0 | 870 |
| 1 × 2560×1600, 4× (324 objects) — before (two runs) | 21.50 / 20.53 | **35.88 / 34.33** | 39.58 / 37.68 | 386 / 359 | 600 / 657 |
| 1 × 2560×1600, 4× (324 objects) — after | 16.67 | **18.08** | 18.61 | 0 | 870 |
| 1 × 1280×800, 81 objects — before | 16.67 | 17.27 | 17.80 | 0 | 870 |
| 1 × 1280×800, 81 objects — after | 16.68 | 17.21 | 17.61 | 0 | 870 |
| 2 × 1280×800, 81 objects — before | 16.69 | 18.02 | 19.13 | 8 | 1739 |
| 2 × 1280×800, 81 objects — after | 16.68 | 17.30 | 17.98 | 1 | 1739 |

Deltas: p95 −21.2 % (two 1080p), −54.9 % (two 1080p at 4× load), −49.6 % /
−47.3 % (2560×1600 at 4× load, two runs), −9.9 % / −4.0 % on the 1280×800 cells
that were already inside budget. p99: −36.8 %, −65.9 %, −53.0 % / −50.6 %,
−11.5 %, −6.0 %. Intervals over 20 ms on the shipped two-1080p workload:
**218 → 0**.

### Animated workload (Lane B's `--animate`, integrated locally)

Built from `origin/gc/animation-proof` (`22f2c32`) into `/tmp` — that branch is
not merged and its `runtime/frameprobe.cpp` is **not** part of this change. The
animated mode advances an in-process `galactic::World` on the shipped ~30 Hz
publish cadence and rebuilds the object list from the core view model; combined
with `driveFrames` it is the heaviest honest workload available.

2 × 1920×1080, seed 24301, 540 scene updates per 15 s window, 78 objects moved,
mean displacement 70.64 px:

| Workload | p50 | p95 | p99 | > 20 ms | frames | scene updates |
|---|---|---|---|---|---|---|
| animated — before | 17.12 | **23.43** | 28.24 | 309 | 1774 | 540 |
| animated — after | 16.68 | **19.07** | 20.18 | 20 | 1739 | 540 |

p95 −18.6 %, p99 −28.5 %, intervals over 20 ms −94 %. A repeat of the
animated cell on this head measured p95 18.93 ms / p99 20.02 ms.

## Why p95 cannot improve by 25 % on the two-1080p cell

This lane's nested outputs are vsync-locked at 16.67 ms (`Animation Driver:
using vsync: 16.67 ms` in the probe log). Any renderer that keeps up reports a
p95 of ≈17 ms no matter how cheap it is; the empty single-surface control run
reports 17.16 ms. 22.08 → 17.39 already is −21.2 %, and the floor is 17.1–17.2.
The configuration where the renderer was genuinely the bottleneck (p95 far above
the vsync period) is where the real cost is visible: −55 % and −50 % there.

So the honest reading is:

- the fix removes the cost that made the shipped two-1080p workload miss vsync
  (218 → 0 intervals over 20 ms, p99 28.65 → 18.10 ms);
- the residual p95 in the vsync-locked lane is the compositor's frame cadence,
  not renderer work, which is why it cannot fall much below ~17 ms.

## Visual parity

The same scene (real 81-object fixture, one 1920×1080 view, quality 0) rendered
to PNG through the nested compositor from `fe608de` and from this branch, then
diffed pixel by pixel:

| Metric | Value |
|---|---|
| Pixels differing (any channel) | 8 456 of 2 003 776 (0.42 %) |
| Pixels differing by > 8/255 | 4 206 (0.21 %) |
| Mean absolute delta (0–255) | 0.041 |
| Maximum delta | 69/255 |
| Pixels that got **darker** (≥ 2/255) | **0** |
| Mean luminance, before → after | 19.28 → 19.32 |

The difference is one-signed (only brighter) and confined to where a star's
additive glow overlaps a nebula: three separate surfaces composited
`source-over` attenuated the nebula by the star's alpha, one surface adds the
glow onto it. Nothing is missing, nothing moved, no object changed size or
colour, and the black-hole horizon punch (the only `source-over` pass) is
pixel-identical. This is the documented cloud/glow tolerance, not a visual
regression; the evidence image is `docs/perf/raw/perf29-parity.png` (before on
top, after below, downscaled).

## Test and harness evidence

- `ctest` in an isolated build: **39/39 passed**, including `render-starlayer`,
  `render-nebulalayer`, `render-centralmasslayer`, `render-backgroundlayer`,
  `render-framemeter`, `render-composition`, `render-composedrenderer`,
  `render-mainload`.
- `runtime/nested-plasma-check.sh --outputs 2 --no-build`: **52/52 PASS**, 0
  skipped — includes `per-view slicing`, the real-seam pixel check (`simulation
  object '22' (star) straddles seam x=1280`, "the same body is visible in both
  containments at the same y"), the activation path, `#22` single-writer speed,
  settings-page pace change, and a PNG containment image per output.
- One-output run (`--no-build`): 39/39 PASS with the seam check skipped by
  design (it needs two outputs).

## Proven / not proven

Proven here: on a real RTX 3070, in a nested compositor, the shipped renderer's
per-frame cost is dominated by the number of full-screen Canvas surfaces it
repaints; collapsing three object surfaces into one removes that cost
(p95 −21 % on the shipped two-1080p workload, −50…−55 % where the renderer was
the bottleneck, 218 → 0 frames over 20 ms), with the seam contract and all
renderer tests green and a strictly-brighter, sub-0.5 % pixel delta.

Not proven here: the live Plasma session. This lane never touched it, so the
absolute live acceptance (DK's RTX 3070, real containment, real scanout, real
publish loop) is the coordinator's to take. Also not proven: mixed DPR, HDR,
or behaviour above 60 Hz.

## Residuals

- The remaining per-frame work is one 8 MB surface upload per view (Canvas is a
  CPU rasteriser; Qt 6 has no persistent GPU canvas). Removing that would mean
  replacing Canvas with shader/instanced rendering for stars — a renderer
  rewrite, out of scope for #29.
- A truly idle scene (speed 0, no publishes) still repaints only when
  `refresh()` is called, so it is already free; no change needed, and no
  content-change suppression was added because the probe's `driveFrames` mode
  must keep forcing real recomposition.
- Stars over nebulae are now ~0.5 % brighter in the overlap; if exact parity
  matters, the nebula could be drawn first into a separate surface — which is
  the cost this ticket removed.
