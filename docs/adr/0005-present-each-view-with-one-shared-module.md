# Present each View with one shared module

What one display shows of the World is written once, in `package/contents/ui/components/WorldView.qml`, and hosted by both the wallpaper root (`package/contents/ui/main.qml`) and the Viewer's Virtual output (`runtime/viewer/VirtualOutput.qml`). The module owns the placeholder painter, the projection from World coordinates, the clip rule and the repaint discipline. Viewer parity with the wallpaper therefore comes from sharing the shipped module. It no longer comes from mirroring `main.qml` by hand, which the Viewer's README recorded as deliberate until this decision; that section is superseded.

Status: accepted

## Consequences (2026-12-19)

- **The clip rule is bounds overlap.** A body is drawn in a View when its
  drawn extent intersects the View's rectangle, so a body straddling the seam
  between two displays is drawn on both. The rule is one `.pragma library`
  predicate, `ViewClip.js`, beside the paint modules, and `StarLayer`,
  `NebulaLayer` and `CentralMassLayer` count and paint through it. The native
  dense Star batch applies the same strict overlap against its point and halo
  bounds, with the shared View clipping the resulting geometry. Before
  this decision the rule was written eight times with two answers, and
  `CentralMassLayer` counted a straddling mass and then dropped it.
- **The core clips nothing.** `buildViewModel(world, displayIndex)` is
  retired: one unclipped frame serves every View. Clipping stays in the shell
  process, as ADR-0003 records; every wallpaper root is still a client that
  clips its own View.
- **The wallpaper repaints once per published frame.** `WorldServiceClient`
  emits `tickChanged` before merging a delta and `objectsChanged` after, and
  the root used to repaint on both. The module repaints on `objectsChanged`
  alone, so a tick that changes no object repaints nothing.
- **A difference between hosts is an input, never a copy.** Readiness, the
  View's rectangle and the Viewer's drag deferral are properties the host
  sets. A behaviour that neither host expresses belongs in the module.
- **`worldservice-seam` is a QML test** of the shipped predicate and of the
  layers counting and painting by it. It replaces a C++ test that asserted
  the opposite of the spec ("never both draw it").
