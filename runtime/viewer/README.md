# runtime/viewer/ — the virtual-desktop viewer (`galactic-chaos-viewer`)

A dev tool that shows the wallpaper's **shipped composition** in a normal
application window against a simulated multi-monitor arrangement — **2, 3, 4
or up to 6 virtual outputs on one physical monitor**, arranged like you would
arrange them in KDE's display settings. No Plasma session, no bus, no service:
the desktop wallpaper is never touched.

```
┌────────┬──────────────────────────────────────────────┐
│ panel  │  arrangement canvas                          │
│        │  ┌───────────┐┌───────────┐                  │
│ tools  │  │ V1 (live) ││ V2 (live) │  ← scaled views  │
│        │  └───────────┘└───────────┘                  │
│        │           fit-all · wheel zoom · drag pan    │
└────────┴──────────────────────────────────────────────┘
```

## What it is

- **One window, one virtual desktop.** Each Virtual output hosts the shipped
  view module (`WorldView.qml`, which owns the `ComposedRenderer` component
  tree) that the wallpaper containment loads
  (`package/contents/ui/components/`), via a relative directory import from
  the source package — the renderer shown is the shipped renderer, not a
  copy.
- **An in-process engine.** `ViewerWorld` (`viewerworld.h/.cpp`) owns the
  Arrangement, generates `galactic::World` from its display-rect union, and
  publishes the core view model on the shipped ~30 Hz cadence. The
  publish/step machinery mirrors `frameprobe.cpp --animate`.
- **Fresh-session semantics.** Every settled Arrangement change regenerates
  the World from the new union at constant density (`computeWorldSizing`
  runs inside `World::generate`) — always "a fresh service started with this
  topology". The running service's first-writer-wins hotplug quirk is
  deliberately NOT modelled; that is the nested-Plasma harness's job.

## Wallpaper parity (by sharing the view module)

Each Virtual output hosts `package/contents/ui/components/WorldView.qml`, the
same view module the wallpaper root (`package/contents/ui/main.qml`) hosts.
The placeholder painter, the projection, the clip rule (a body straddling a
seam is drawn on both outputs) and the repaint discipline (one repaint per
published frame, never self-animated) live there once, so the viewer shows
the wallpaper's behaviour by construction rather than by mirroring it
(ADR-0005, `docs/adr/`). Per-view `FrameMeter` quality adaptation is surfaced
in the output badge. Without a World the placeholder shows — never the origin.

`VirtualOutput.qml` adds only what an output knows beyond the view: where its
rectangle sits in the World, and that a drag defers repaints.

## Build & run

```bash
cmake --build build --target galactic-chaos-viewer
./build/galactic-chaos-viewer
./build/galactic-chaos-viewer --layout dual-4k-seam
./build/galactic-chaos-viewer --layout runtime/viewer/layouts/dual-4k-seam.json
./build/galactic-chaos-viewer --seed 4711
```

`--layout` takes a JSON file path (relative or absolute) or a bare layout
name; a bare name resolves against your saved layouts
(`~/.local/state/galactic-chaos-viewer/layouts/`) first, then the committed
examples in `runtime/viewer/layouts/`. The binary is **not installed** and is
not a ctest (it needs a display). A pure-QML smoke test (`render-viewerload`)
runs offscreen in the normal test lane.

## Controls

| Where | What |
| --- | --- |
| `Add output` / presets | Add a virtual output (max 6); `2 across`, `3 across`, `2×2` quick arrangements |
| Drag an output | Move it anchored to your grab point; edges snap flush within 16 px, gaps preserved, tiles **pass through each other mid-drag** and are slid apart on drop (never rest overlapping) — the viewport stays put while you drag |
| **Middle-drag anywhere** (canvas *or* over an output) | Pan the viewport — works even when outputs cover every pixel of free canvas |
| Click an output | Select it (yellow frame) → properties in the panel |
| Resolution presets / Custom | Per-output size (1280×720 … 3840×2160 + free W×H) |
| `Orientation: toggle` | Portrait ↔ Landscape = W/H swap of the resolution — **never a rotation of rendered content** (Plasma never rotates the wallpaper either) |
| DPR `1× / 2×` | Per-output device pixel ratio (feeds the core's rasterization model; the badge shows it) |
| `Remove output` | Drop the selected output; with none left, the placeholder shows |
| Wheel / middle-drag / drag empty space | Zoom around the cursor / pan (middle works over outputs too) / pan |
| `Fit` / `1:1` | Fit-all at true relative scale; focus the selected output at real size |
| `Per-output badges` | Toggle the id · W×H · DPR · live-quality badge (on by default) |
| `Speed` slider | The wallpaper's own log mapping (0.25x–60x, as `configGeneral.qml`), applied forward-only like the service's `SetSpeed` |
| `Seed` + `Apply` | Regenerate the World from any seed |
| `Layouts` | Save/load arrangements as JSON |

## Layout files

Saved to `~/.local/state/galactic-chaos-viewer/layouts/` (XDG state, keeps the
checkout clean). Committed examples for regression reference live in
`layouts/`:

- `dual-4k-seam.json` — two 3840×2160 outputs sharing a seam;
- `triple-1080-row.json` — three 1920×1080 outputs in a row;
- `quad-2x2-1440p.json` — four 2560×1440 outputs in a 2×2 grid.

Schema (written/loaded by `ViewerWorld`):

```json
{
    "version": 1,
    "seed": 24301,
    "speed": 1.0,
    "outputs": [
        { "id": "V1", "x": 0, "y": 0, "width": 3840, "height": 2160, "dpr": 1 }
    ]
}
```

Coordinates are signed logical desktop pixels; a laterally negative origin
(e.g. a monitor left of the primary) is valid, as in KDE. Ids are re-uniquefied
and overlaps are resolved on load, so no hand-edited file can wedge the UI.

## What it deliberately does not do

- **No live-service mode.** The viewer never attaches to
  `org.nachotek.GalacticChaos.World1` — it cannot disturb the running
  wallpaper, and it cannot show the desktop's current World (use the desktop
  for that).
- **No hotplug quirk modelling.** The service does not resize an
  already-configured World on output changes (first-writer-wins); the viewer
  always regenerates. Testing the quirk stays with
  `runtime/nested-plasma-check.sh`.
- **No true 2× rasterization.** DPR feeds the core's density/physical-size
  model and the badge, but the scaled mini-view does not repaint a virtual 2×
  output at twice the pixel density of your real screen. Use the nested
  harness (`--scale 2`) for HiDPI rasterization checks.

## Files

| File | Role |
| --- | --- |
| `main.cpp` | QGuiApplication + engine, `--layout/--seed/--qml`, context property wiring |
| `viewerworld.h/.cpp` | The engine: Arrangement rules (snap/slide), World regeneration, 30 Hz publishes, layout persistence |
| `viewer.qml` | Window root: tool panel, arrangement canvas, pan/zoom/fit |
| `VirtualOutput.qml` | One virtual output: hosts the shipped `WorldView` (see `package/contents/ui/components/`); badge, selection frame, gestures |
| `PanelButton.qml` | Flat tool button (plain QtQuick — no Controls dependency) |
| `layouts/*.json` | Committed example arrangements |

The viewer depends only on `galactic-core` + `Qt6::Core/Gui/Qml/Quick` and,
from qtdeclarative, plain `QtQuick` — deliberately nothing else, so
`render-viewerload` runs on Plasma-free hosts.
