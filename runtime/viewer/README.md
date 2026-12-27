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

## Two modes

The Viewer has two modes over the same in-process World engine:

- the default **Arrangement** mode (below) shows the shipped composition on
  simulated Virtual outputs of a user-arranged multi-monitor desktop;
- **Single-window mode** (`--single-window`) shows one View of the running
  default 1920×1080 World in one native, decorated, resizable window.

### Single-window mode

```bash
./build/galactic-chaos-viewer --single-window
./build/galactic-chaos-viewer --single-window --seed 24301 --scene passage --density 1200 --quality 0
```

`--single-window` starts a restored 1280×800 window (or the screen's work
area if smaller; native maximize/restore), hosts the shipped `WorldView.qml`
once and has no Arrangement panel or Virtual output UI. `--layout` is rejected
with `--single-window` (exit 2); `--seed`, `--scene`, `--density`, `--quality`
and `--qml` still apply.

The World is generated once at launch from a fixed 1920×1080 reference area
using the requested seed, scene, and density. Panning, zooming, resizing,
maximizing, restoring, and moving the window between screens change the View
while the same World keeps running (ADR-0007). The View starts
centred on the World at 1× zoom; resizing preserves the centre and zoom. At
the current scale a larger window reveals more World; outside the 1920×1080
generation area the real deep-field starfield/background and any bodies that
travel there are drawn.

| Input (single-window mode) | Action |
| --- | --- |
| `+` (also `=`; Shift+`+` where the layout needs it) / `-` (also Shift+`-`) | Speed ×1.25 / ÷1.25 per press; starts at 1× and clamps to the wallpaper's 0.25×–60× range (forward-only, same as `SetSpeed`) |
| Vertical wheel up / down | Same 1.25× / reciprocal factor per standard notch, continuous and proportional for high-resolution deltas; horizontal wheel input is ignored |
| Shift+wheel | Smooth continuous zoom about 1% per standard notch in log zoom (`1.01^(dy/120)`), around the World point under the pointer |
| Ctrl+wheel | 10× Shift's log-zoom rate (`1.01^(10*dy/120)`), same pointer anchor; Ctrl wins when both modifiers are held |
| Middle-drag | Pan the View by the grabbed World point |
| Right-click | Animate back to the default World centre at 1× zoom; does not change speed, window size or the simulation timeline |

Zoom clamps to the Viewer's existing 0.03–4× range, and every wheel zoom keeps
the World point under the pointer fixed.

## What it is

- **One window, one virtual desktop.** Each Virtual output hosts the shipped
  view module (`WorldView.qml`, which owns the `ComposedRenderer` component
  tree) that the wallpaper containment loads
  (`package/contents/ui/components/`), via a relative directory import from
  the source package — the renderer shown is the shipped renderer, not a
  copy.
- **An in-process engine.** `ViewerWorld` (`viewerworld.h/.cpp`) is the Qt
  adapter over the Qt-free `Arrangement` (`arrangement.h/.cpp`), which owns
  committed and provisional geometry. It generates `galactic::World` from the
  committed display-rect union after the 250 ms settle debounce, and publishes
  the core view model on the shipped ~30 Hz cadence. The publish/step
  machinery mirrors `frameprobe.cpp --animate`.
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

Single-window mode hosts the same `WorldView` once. Its host (`SingleWindowView.qml`)
supplies a View rectangle and zoom through `WorldView.viewZoom`; the default
(used by the wallpaper and Arrangement mode) is 1. Zooming scales the projection
inside the window-sized view, so it neither resizes the window nor regenerates
the World, and any bodies outside the generation area are drawn by the same
view/clip rule over the deep-field background.

## Build & run

```bash
cmake --build build --target galactic-chaos-viewer
./build/galactic-chaos-viewer
./build/galactic-chaos-viewer --layout dual-4k-seam
./build/galactic-chaos-viewer --layout runtime/viewer/layouts/dual-4k-seam.json
./build/galactic-chaos-viewer --seed 4711
./build/galactic-chaos-viewer --single-window
```

`--layout` takes a JSON file path (relative or absolute) or a bare layout
name; a bare name resolves against your saved layouts
(`~/.local/state/galactic-chaos-viewer/layouts/`) first, then the committed
examples in `runtime/viewer/layouts/`. The binary is **not installed** and is
not a ctest (it needs a display). A pure-QML smoke test (`render-viewerload`)
runs offscreen in the normal test lane; `viewer-single-window` covers the
Single-window projection, controls and World continuity over the in-process
engine.

## Visual prototype

The [release baseline](../../docs/visual-baseline/README.md) records the seeded 1080p frames, capture procedure and asset checks.

The Viewer defaults to the prototype at 1,200× baseline Star density (approximately 42,000 simulated Stars at 1080p) and full render quality.
The survey opens with the Big Bang. The encounter scenes put a seeded pair at
the centre of the Arrangement so the same passage or merger can be reviewed on
one output or across a seam.

```sh
./build/galactic-chaos-viewer --scene survey
./build/galactic-chaos-viewer --scene passage
./build/galactic-chaos-viewer --scene merger --layout dual-4k-seam
./build/galactic-chaos-viewer --density 0
```

`--density N` sets the simulated Star population multiplier from 1 to 1,200. Density zero
uses the standard wallpaper scene configuration. The prototype caps the initial
population at 84,000. At 64× and higher the Viewer batches the Stars as native
Qt Quick points. The QML composition still draws the large Nebulae, central masses
and diffuse starlight. `--quality -1` enables the
adaptive policy. Levels 0, 1 and 2 pin full, balanced and low quality.

### Compare a Starburst with a dust-poor passage

Use the 1080p Arrangement with seed 24301 and full quality. Both scenes start
with 42,000 Stars and the same Galaxy orbits and Nebula locations.

```sh
./build/galactic-chaos-viewer --layout baseline-1080p --seed 24301 --density 1200 --quality 0 --scene starburst
./build/galactic-chaos-viewer --layout baseline-1080p --seed 24301 --density 1200 --quality 0 --scene starburst-poor
```

The full-quality tick-960 captures show two compact blue-white knots between
the bright Galaxy arms in the rich scene, around (920, 507) and (920, 570)
in the 1920×1080 image. Their diffuse glow fades as the young Stars spread.
The rich World has formed 174 Stars by that Frame. The matching dust-poor
World has formed zero. [Dust-rich Frame](../../docs/visual-baseline/frames/starburst-960.png) · [Dust-poor Frame](../../docs/visual-baseline/frames/starburst-poor-960.png)

The [baseline capture procedure](../../docs/visual-baseline/README.md#reproduce)
also saves tick 120 on approach and tick 1320 after the burst. By tick 1320
the rich World has formed 202 Stars and spent 606 of its 1,037 dust units.
The dust-poor World still has its 32 units.

A Galaxy encounter can trigger one burst per Nebula while the Galaxies are in
contact. Their midpoint must be within the Nebula's radius, and the Nebula must
have at least eight Stars' worth of dust. The burst lasts up to six simulation
seconds. Each birth draws from that Nebula's existing reservoir. The regular dust
depletion threshold still controls the Cycle's collapse.

### Survey and composition

The 1080p survey shows a spiral, barred spiral, elliptical, irregular and
lenticular Galaxy. The arms and bar are denser parts of populated disks.
The visible-light palette mixes
warm ivory bulges with near-white starlight and pale blue hot Stars. Older
populations are warmer on average, especially in ellipticals. The diffuse glow
carries the stronger Galaxy accents and follows the Stars during encounters.
Gas can carry
stronger hues, as in Hubble's pink hydrogen regions. These are visual cues
derived from the simulation's relative mass and age.

[Hubble's Whirlpool Galaxy](https://science.nasa.gov/mission/hubble/science/explore-the-night-sky/hubble-messier-catalog/messier-51/) · [Hubble's Messier 49](https://science.nasa.gov/missions/hubble/hubble-captures-the-brilliant-heart-of-a-massive-galaxy/) · [NASA's guide to stellar colour](https://science.nasa.gov/exoplanets/stars/)

The optical layer adds smooth bulges, mottled arms and dark dust lanes to the
resolved Stars. It fades during close encounters as the deforming Star field
and its diffuse glow take over. [NASA Hubble galaxy gallery](https://science.nasa.gov/gallery/hubbles-galaxies/)

Emission fronts, reflection clouds and bipolar shells use seeded textures.
Rebuild the Nebula and Galaxy textures with `python3 runtime/generate-nebula-textures.py`.
Star trajectories sum the softened fields of Galaxy cores, their smooth stellar
mass distributions and roaming black holes in World coordinates.

A separate deep field adds faint distant galaxies and stars with occasional
diffraction spikes. Both layers drift slowly at different rates on a shared
World coordinate grid. They have no simulation state and playback speed
affects only the simulated scene. Rebuild the tiles with
`python3 runtime/generate-deep-field.py` (Pillow).

The frame probe measures the Canvas composition and is useful at low densities.
At high densities the Viewer uses a separate point batch, so the probe's Canvas
numbers do not represent that path. For a Canvas measurement, use the same
preset, seed, density and scene speed. Run on a display session with the output geometry under
test. The report includes scene publishes, per-output Canvas paints and
presentation intervals.

```sh
./build/galactic-chaos-frame-probe \
  --qml "$PWD/package/contents/ui/components/ComposedRenderer.qml" \
  --animate --publish-only --scene passage --visual-density 12 \
  --animate-seed 24301 --animate-speed 3 --outputs 2 --quality 0 \
  --warmup 1 --duration 8
```

## Controls (Arrangement mode)

Single-window controls are listed under [Single-window mode](#single-window-mode).

| Where | What |
| --- | --- |
| `Add output` / presets | Add a virtual output (max 6); `2 across`, `3 across`, `2×2` quick arrangements |
| Drag an output | Move it anchored to your grab point; edges snap flush within 16 px, gaps preserved, tiles **pass through each other mid-drag** and settle to the nearest valid placement on drop (never rest overlapping). Right-click or Esc while dragging cancels and restores the committed placement — the viewport stays put while you drag |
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
The seed is an unsigned 64-bit integer. Layouts store seeds up to
`9007199254740991` as JSON numbers and larger seeds as decimal strings so
every digit survives save and reload. Existing version-1 numeric seeds still
load.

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
| `main.cpp` | QGuiApplication + engine, `--layout/--seed/--qml/--single-window`, context property wiring |
| `arrangement.h/.cpp` | Qt-free Arrangement: committed/provisional geometry, snap/drop/cancel, ids/cap, nearest-valid bulk repair |
| `viewerworld.h/.cpp` | The Qt adapter: World regeneration on committed changes (250 ms debounce), 30 Hz publishes, layout persistence |
| `viewer.qml` | Arrangement-mode window root: tool panel, arrangement canvas, pan/zoom/fit |
| `VirtualOutput.qml` | One virtual output: hosts the shipped `WorldView` (see `package/contents/ui/components/`); badge, selection frame, gestures |
| `singlewindow.qml` | Single-window-mode Window root: native decorated resizable window, restored 1280×800 fit to work area, one `SingleWindowView` |
| `SingleWindowView.qml` | Single-window host: one shared `WorldView`, View centre/zoom, pan/zoom/reset and speed controls |
| `SingleWindowView.js` | Single-window projection, pan, zoom-anchor, clamp and speed-factor maths |
| `PanelButton.qml` | Flat tool button (plain QtQuick — no Controls dependency) |
| `layouts/*.json` | Committed example arrangements |

The viewer depends only on `galactic-core` + `Qt6::Core/Gui/Qml/Quick` and,
from qtdeclarative, plain `QtQuick` — deliberately nothing else, so
`render-viewerload` runs on Plasma-free hosts.
