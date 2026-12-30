# Render components (#15 / #16)

Self-contained, main.qml-independent QML layer components. Each takes a
`RenderObject`-shaped object list (`{id, kind, x, y, radius, brightness, r, g,
b}` — the dictionaries `WorldServiceClient.objects` publishes) and draws one
kind family. Compose them in this order (or use `ComposedRenderer.qml`, which does exactly
this and is what `WorldView.qml` instantiates for its hosts, `main.qml` and the
Viewer's `VirtualOutput.qml`):

```qml
BackgroundLayer { anchors.fill: parent }
NebulaLayer     { anchors.fill: parent; objects: world.objects; qualityLevel: meter.qualityLevel }
CentralMassLayer{ anchors.fill: parent; objects: world.objects; qualityLevel: meter.qualityLevel
                  voidColor: "#05070d" }
StarLayer       { anchors.fill: parent; objects: world.objects; qualityLevel: meter.qualityLevel }
FrameMeter      { id: meter; running: true }
```

```qml
ComposedRenderer {
    anchors.fill: parent
    objects: client.objects         // the published object list
    viewX: view.x; viewY: view.y    // World -> local from TopologyModel
    qualityPin: -1                  // -1 = FrameMeter automatic; 0..2 = pinned
    autoQuality: true
}
```

## The view module

`WorldView.qml` is what one display shows of the World, written once for both
hosts: the wallpaper root (`package/contents/ui/main.qml`) and the Viewer's
Virtual output (`runtime/viewer/VirtualOutput.qml`). It owns the placeholder
painter, the projection, the clip and the repaint discipline, and it
instantiates `ComposedRenderer`. A host supplies the frame source
(`frameSource`), says when the scene is `ready`, that the view `hasView` a
rectangle in the World and where it sits (`viewX` / `viewY`), and may
`deferRepaint`. Nothing is drawn before the scene is ready or without a view.

A Frame source exposes a readable `frame` property and emits `frameChanged()`
after replacing it. The value is either null or a complete Frame containing
`canvasObjects` in World coordinates and their `tick`. A native Frame also
includes `starPoints`, a binary Star batch. An empty batch still selects the
native renderer. The host supplies that renderer as `nativeStarComponent`,
whose item accepts `setFrame(starPoints, viewX, viewY, zoom, width, height)`.
Width and height are the logical clip size. Canvas raster scale is separate
from camera zoom. WorldView coalesces invalidations into one Frame and
projection for both paths, and holds that state during a drag. When Canvas
completes a paint, `framePainted(state, quality)` identifies the Frame and
projection used for that paint.

## Layers

Layers do not animate themselves. `WorldView` refreshes the composed layers
when it commits the latest Frame or a change to the View. `viewX` / `viewY`
are subtracted from object coordinates (World → view). Whether a body is drawn
is decided by one rule, `ViewClip.js`: its drawn extent must intersect the
view, so a body straddling the seam between two views is drawn on both. Every
layer counts and paints by it. `StarLayer` accepts `paintEnabled: false` so the
integration test can assert counts without rendering.

`ComposedRenderer` adds: `activeQuality` (pinned level, else
`FrameMeter.qualityLevel`), `starCount`, `cloudCount`, `massCount`,
`centralCount`, `blackHoleCount`, `refresh()`, `repaintBackground()`,
`resetMeter()`, `qualityPin`, `autoQuality`, `meterRunning`, and `driveFrames`
(measurement only — repaints the object layers every rendered frame).

## Shared API

| Property | Type | Meaning |
|---|---|---|
| `objects` | var | RenderObject dictionaries; unknown/revoked kinds are ignored |
| `qualityLevel` | int | 0 full, 1 balanced, 2 reduced |
| `viewX`, `viewY` | real | World → view offset |
| `viewZoom` | real | Pixels per World unit (default 1; the Viewer's Single-window View zooms with it) |
| `drawnCount` | int (ro) | objects the clip rule draws (per layer family) |

## Per-layer extras

- `StarLayer`: `spriteScale` (default 1.8; sim radii are world units and can
  be sub-pixel), `glowPasses` (2/1/0), `effectiveScale`, `paintEnabled`.
- `NebulaLayer`: `spread` (default 1.35), `usesGradients` (false at level 2),
  `painted()` signal.
- `CentralMassLayer`: `voidColor` (must match the background for a convincing
  event horizon), `centralCount`, `blackHoleCount`, `detailedTreatment`,
  `outerSkirt`. A black-hole object's `radius` is its World-unit event
  horizon; its glow extends beyond that edge, and `horizonRadius(o)` /
  `blackHoleExtent(o)` expose the same rule for tests.
- `BackgroundLayer`: `topColor`, `bottomColor`, `voidColor`, `vignetteStrength`,
  `painted` (read-only), `paintCount`, `repainted()`.
- `FrameMeter`: `running`, `autoQuality`, `qualityLevel`, `fps`,
  `meanFrameMs`, `p95FrameMs`, `windowsEvaluated`, `qualityLabel`,
  `sampleFrame(dtMs)` (test/manual seam), `reset()`.

Quality is selected by `FrameMeter` (p95 hysteresis, see
`docs/render-performance.md`) and broadcast by binding its `qualityLevel` into
every layer. Pin it with `autoQuality: false` for measurement runs.
