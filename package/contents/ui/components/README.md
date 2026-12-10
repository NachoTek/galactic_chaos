# Render components (#15 / #16)

Self-contained, main.qml-independent QML layer components. Each takes a
`RenderObject`-shaped object list (`{id, kind, x, y, radius, brightness, r, g,
b}` — the dictionaries `WorldServiceClient.objects` publishes) and draws one
kind family. Compose them in this order (or use `ComposedRenderer.qml`, which does exactly
this and is what `main.qml` instantiates):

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
    objects: world.objects          // live WorldServiceClient list
    viewX: view.x; viewY: view.y    // World -> local from TopologyModel
    qualityPin: -1                  // -1 = FrameMeter automatic; 0..2 = pinned
    autoQuality: true
}
```

Call `refresh()` on each layer when a new frame arrives (or bind a tick
counter); layers do not animate themselves. `viewX` / `viewY` are subtracted
from object coordinates (World → view) with the same half-open clip `main.qml`
used. `StarLayer` accepts `paintEnabled: false` so the integration test can
assert counts without rendering.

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
| `drawnCount` | int (ro) | objects that survive the clip (per layer family) |

## Per-layer extras

- `StarLayer`: `spriteScale` (default 1.8; sim radii are world units and can
  be sub-pixel), `glowPasses` (2/1/0), `effectiveScale`, `paintEnabled`.
- `NebulaLayer`: `spread` (default 1.35), `usesGradients` (false at level 2),
  `painted()` signal.
- `CentralMassLayer`: `voidColor` (must match the background for a convincing
  event horizon), `centralCount`, `blackHoleCount`, `detailedTreatment`,
  `outerSkirt`.
- `BackgroundLayer`: `topColor`, `bottomColor`, `voidColor`, `vignetteStrength`,
  `painted` (read-only), `paintCount`, `repainted()`.
- `FrameMeter`: `running`, `autoQuality`, `qualityLevel`, `fps`,
  `meanFrameMs`, `p95FrameMs`, `windowsEvaluated`, `qualityLabel`,
  `sampleFrame(dtMs)` (test/manual seam), `reset()`.

Quality is selected by `FrameMeter` (p95 hysteresis, see
`docs/render-performance.md`) and broadcast by binding its `qualityLevel` into
every layer. Pin it with `autoQuality: false` for measurement runs.
