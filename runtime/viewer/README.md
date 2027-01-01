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

- **Arrangement** mode (below) shows the shipped composition on
  simulated Virtual outputs of a user-arranged multi-monitor desktop;
- **Single-window mode** (`--single-window`) shows one View of the running
  default 1920×1080 World in one native, decorated, resizable window.

### Startup mode chooser

The mode is chosen once at launch. An explicit `--single-window` flag selects
Single-window mode, and an explicit `--layout` selects Arrangement mode; either
launches directly. `--qml` remains a developer/test override that loads the
Arrangement root directly. With none of those flags, the Viewer opens a chooser
window with **Arrangement** selected by default. Any supplied `--seed`,
`--scene`, `--density` and `--quality` values are validated and prefilled in
the chooser. Survey is the only scene (the retired scripted Passage, Merger,
Starburst and Starburst-poor presets are rejected); `--scene survey` remains
accepted for compatibility. The chooser exposes the seed, density and fixed
Survey scene, and starts the selected mode once. `--record-routine-star-events`
applies to chooser launches as well as the direct mode flags below.
`--layout` and `--single-window` still cannot be combined (exit 2).

### Single-window mode

```bash
./build/galactic-chaos-viewer --single-window
./build/galactic-chaos-viewer --single-window --seed 8 --scene survey --density 1200 --quality 0
```

`--single-window` starts a restored 1280×800 window (or the screen's work
area if smaller; native maximize/restore), hosts the shipped `WorldView.qml`
once and has no Arrangement panel or Virtual output UI. `--layout` is rejected
with `--single-window` (exit 2); `--seed`, `--scene`, `--density`, `--quality`,
`--record-routine-star-events` and `--qml` still apply.

The World is generated once at launch from a fixed 1920×1080 reference area
using the requested seed and density with the Survey scene. Single-window mode
opens paused at tick zero with that starting Frame displayed. Resuming advances
the same World; a different seed starts a fresh run paused at tick zero with
the same scene and density. Panning, zooming, resizing, maximizing, restoring,
and moving the window between screens change the View while the same World
keeps running or stays paused (ADR-0007). The View starts centred on the World
at 1× zoom; resizing preserves the centre and zoom. At the current scale a
larger window reveals more World; outside the 1920×1080 generation area the
real deep-field starfield/background and any bodies that travel there are
drawn.

The compact shortcut legend is always visible at the bottom of the View. Seed
entry (`S` or `N`) opens a field prefilled with the current seed; `Enter`
applies it and `Esc` cancels. Invalid seed text leaves the current run
untouched.
Pressing `C` shows or hides the optional counters overlay: Cycle phase, Star
count, Galaxy count and remaining Cosmic dust for the published Frame. Its
values update during playback and on a single step, refresh when another
Frame is published (including a seek), and hold while the World is paused.

The object inspector is shown on demand with `I`. With it open, a left click
selects the nearest object and shows its available position, velocity, mass
and kind-specific state. `F` follows the selected object with the camera while
preserving zoom. When an object disappears, its last known details stay
visible, it is marked `Gone` and follow is released. Selection identity
includes the run and Cycle, so a later object reusing the same id never
reattaches the inspector or camera. Closing the inspector clears the
selection and follow.

| Input (single-window mode) | Action |
| --- | --- |
| `P` / `R` / `Space` | Pause / resume / toggle pause and resume |
| `.` | Advance exactly one physics tick and stay paused |
| `S` / `N` | Open seed entry prefilled with the current seed; `Enter` starts a fresh paused tick-zero run with the current scene and density, `Esc` cancels |
| `G` | Open seek entry pre-filled with the displayed tick; enter an exact tick (for example `1200`) or elapsed simulation seconds (for example `2.5s`), then `Enter` jumps and stays paused; `Esc` cancels entry |
| `B` / `Shift+B` | Save or replace the run's one Bookmark at the displayed tick / recall it repeatedly; recall uses the same seek path, stays paused on the Bookmark and keeps the current View centre and zoom |
| `Esc` (while seeking) | Cancel a long seek and restore the previous Frame; the progress panel also has a Cancel button |
| `I` | Show or hide the object inspector; hiding clears the selection and releases follow |
| Left click (inspector open) | Select the nearest object in the View |
| `F` | Follow or release the selected object with the camera, preserving zoom |
| `C` | Show or hide the optional simulation counters overlay (Cycle phase, Star count, Galaxy count, remaining Cosmic dust) for the published Frame |
| `T` | Show or hide the event timeline; `Esc` closes it when no seek or entry is active |
| `+` (also `=`; Shift+`+` where the layout needs it) / `-` (also Shift+`-`) | Speed ×1.25 / ÷1.25 per press; starts at 1× and clamps to the wallpaper's 0.25×–60× range (forward-only, same as `SetSpeed`) |
| Vertical wheel up / down | Same 1.25× / reciprocal factor per standard notch, continuous and proportional for high-resolution deltas; horizontal wheel input is ignored |
| Shift+wheel | Smooth continuous zoom about 1% per standard notch in log zoom (`1.01^(dy/120)`), around the World point under the pointer |
| Ctrl+wheel | 10× Shift's log-zoom rate (`1.01^(10*dy/120)`), same pointer anchor; Ctrl wins when both modifiers are held |
| Middle-drag | Pan the View by the grabbed World point |
| Right-click | Animate back to the default World centre at 1× zoom; does not change speed, window size or the simulation timeline |
| `F12` | While paused, save the displayed Frame as `annotated.png` and `clean.png` plus shared `metadata.json` |

A seek advances the current World for a forward target and regenerates from
the same initial seed, scene and density for a backward target, then lands
paused on the exact tick. Intermediate Frames are not rendered; the previous
Frame stays visible with a progress panel until the target arrives or the
seek is cancelled. The compact legend always shows whether the Bookmark is
set and at which tick. Recall with no Bookmark leaves the Frame alone; a new
seed run clears the Bookmark.

Every Single-window run — including a reseed — automatically writes one
append-only JSON Lines event log under
`~/.local/state/galactic-chaos-viewer/events/` (or `$XDG_STATE_HOME`). The
first line records the build revision, physics version, seed, scene, density,
the `recordRoutineStarEvents` recording policy and effective simulation
settings; each following line records an ordered event with its sequence,
kind, elapsed simulation time, exact tick, object identity where available and
event-specific details. Viewer-owned Worlds do not produce routine individual
Star formation, capture, fling or consumption
(`star-formed`, `star-captured`, `star-flung`, `star-consumed`) by default;
the World's explicit recording policy skips those appends before they enter the
event stream. Launch with `--record-routine-star-events` to record them for
every run in the session (chooser launches, direct Single-window and
Arrangement as applicable). The policy persists across reseeding,
backward/forward seeking and Cycle restarts, and changing it alters only event
recording: physics, statistics, orbits, deterministic state and the physics
version are identical either way. Core, WorldService and FrameProbe callers
keep the default full event history.

During long seeks the bounded core event buffer is drained between chunks; if
recorded events were dropped before they could be read, a gap line marks the
missing sequence range. Omitted routine events never create invented gaps or
sequence holes. Replaying an earlier interval or stepping through already
logged ticks never duplicates an event, while newly reached ticks append in
order. A cancelled or failed seek discards pending records together with its
candidate Frame. `ViewerWorld` exposes the current file path, ordered event
records, gaps, policy and any I/O error for the #60 timeline.

The event timeline opens on demand with `T` (it is listed in the legend) and
lives outside the captured scene surface. Each row shows the event kind, its
elapsed simulation time and exact tick, plus object identity and recorded
location when the event kind carries them. The timeline offers its optional
`Show routine Star events` visibility filter only when the run contains
recorded routine rows or the Viewer was launched with
`--record-routine-star-events`; a default run that omits those events shows no
misleading control. With the flag, recorded routine rows are shown by default
and the toggle can hide them again; an explicit kind filter still selects a
recorded routine kind. The toggle choice persists while the same Viewer
instance stays open, including across closing and reopening the timeline.
Supernovae, Star mergers, tidal events and the major Galaxy and Cycle events
are always recorded and retained. The title reports displayed / total logged
events, the status line states how many routine Star events are hidden, and an
all-routine log explains how to reveal them instead of claiming no events were
recorded. Kind filter controls narrow the ordered rows without changing the
underlying `eventLog` or the run file; any log I/O error and each
dropped-event gap are shown alongside the retained events. Each event offers
separate actions to seek to its exact tick, seek to shortly before it (one
fixed tick earlier, clamped at tick zero), and center the View on its recorded
location. Event and pre-event actions use the exact seek path, land paused, and
leave the current zoom unchanged; centering is available only for events with
a recorded location (`hasLocation`) and only moves the View centre. Filtering,
toggling routine Star visibility, event actions and centering never append to
or rewrite the run's event file.

Zoom clamps to the Viewer's existing 0.03–4× range, and every wheel zoom keeps
the World point under the pointer fixed.

### Capture a paused Frame

`F12` captures the currently displayed **paused** Frame into a new folder under
`~/.local/state/galactic-chaos-viewer/captures/` (or `$XDG_STATE_HOME`):

- `annotated.png` — the rendered scene with seed, scene, density, elapsed
  simulation time and exact tick overlaid in the top-left panel;
- `clean.png` — the same rendered scene and framing with no legend, seed
  field, inspector, counters, cursor or annotation;
- `metadata.json` — shared metadata: `buildRevision`, `physicsVersion`, exact
  `seed`/`seedText`, `scene`, `density`, `quality`, `speed`, exact
  `tick`/`tickText`,
  `elapsedSeconds`, `paused`, `view` (`centerX`, `centerY`, `zoom`, `width`,
  `height`, `originX`, `originY`), image `dimensions`, and image filenames.

Large seeds/ticks are written as decimal strings so no digit is rounded; both
PNG files also embed the shared metadata as the `GalacticChaosMetadata` PNG
text chunk, and `annotated.png` embeds the overlay lines as
`GalacticChaosAnnotation`. The clean grab targets `SingleWindowView`'s
`captureScene` item only, so overlays added outside that scene surface are
excluded from both images by construction. The two PNGs come from one grab
and match pixel for pixel outside the annotation panel. Pause the World
before using the capture hotkey.

When reporting a simulation bug, include the capture folder and the matching
run's event log. The capture records the observation, exact tick and View
framing. The log also records the effective simulation settings and the
ordered events. To recreate the observation, start with the recorded run
settings and seek to the recorded tick. Use the recorded View center, zoom
and dimensions to match the framing manually. A new capture can render
differently on another graphics stack.

Capture metadata uses the paused simulation clock. If a step leaves every
render input identical, the View keeps the existing image and the capture
records the exact tick and elapsed time reached by the step.

See [the replay decision](../../docs/adr/0008-reproduce-runs-across-supported-machines.md)
for the physics inputs and the cross-machine verification target.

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
./build/galactic-chaos-viewer                    # startup mode chooser
./build/galactic-chaos-viewer --layout dual-4k-seam
./build/galactic-chaos-viewer --layout runtime/viewer/layouts/dual-4k-seam.json
./build/galactic-chaos-viewer --seed 4711        # chooser prefilled with seed 4711
./build/galactic-chaos-viewer --single-window
./build/galactic-chaos-viewer --single-window --record-routine-star-events
```

`--layout` takes a JSON file path (relative or absolute) or a bare layout
name; a bare name resolves against your saved layouts
(`~/.local/state/galactic-chaos-viewer/layouts/`) first, then the committed
examples in `runtime/viewer/layouts/`. The binary is **not installed** and is
not a ctest (it needs a display). A pure-QML smoke test (`render-viewerload`)
runs offscreen in the normal test lane; `viewer-startup-chooser` covers chooser
defaults, prefill and selected settings, `viewer-single-window` covers the
Single-window projection, controls, seed entry, legend and World continuity
over the in-process engine, `viewer-single-window-seek-ui` covers seek entry,
progress/cancel and Bookmark hotkeys/framing, `viewer-single-window-inspector`
covers selecting, tracking and following an object over the real engine,
`viewer-single-window-counters-overlay` covers the optional counters overlay
and `viewer-single-window-counters` covers its engine values,
`viewer-single-window-playback` covers paused tick-zero launch, single-step,
pause/resume, speed and reseeding in `ViewerWorld`,
`viewer-single-window-seek` covers exact forward/backward seeking,
elapsed-time targets, cancellation, Big Bang parity, counter refresh and
repeatable Bookmark recall, `viewer-single-window-events` covers the automatic
per-run event log, ordered same-tick records, replay dedupe, buffer draining
and gaps, cancellation, reseeding and I/O visibility, the default routine Star
recording policy versus `--record-routine-star-events`, identical physics/state
with either policy, policy persistence across reseed/seek/Cycle, and the seed 8
density 64, tick 5000, with 4 default and 114 opt-in JSONL events,
`viewer-single-window-timeline-ui` covers opening the timeline, conditional
routine Star controls when rows were recorded or recording was requested at
startup, default show plus optional visibility filtering, persistence across
closing/reopening, explicit kind filtering, truthful displayed/total and hidden
counts, elapsed/tick display, gap and error visibility, exact paused
event/pre-event seeks, and location-limited centering, `viewer-startup-chooser`
covers chooser defaults, prefill and flag propagation, `viewer-windows` drives
the native Viewer through `--record-routine-star-events` on/off JSONL evidence,
and `viewer-object-inspector` covers available object state, disappearance,
last known details and Cycle id reuse.

## Visual prototype

The [Viewer visual references](../../docs/visual-baseline/README.md) identify the historical scripted-preset captures and the current ordinary Survey references. The [seeded encounter references](../../docs/verification/seeded-encounter-references.md) record verified ordinary Survey Runs for close passage, Starburst, merger and dust-poor encounter scenarios at exact Ticks.

The Viewer defaults to the prototype at 1,200× baseline Star density (approximately 42,000 simulated Stars at 1080p) and full render quality.
The survey opens with the Big Bang. The scripted Passage, Merger, Starburst and
Starburst-poor presets are retired; ordinary seeded Survey Runs cover those
scenarios in the main Viewer and across a seam.

```sh
./build/galactic-chaos-viewer --scene survey
./build/galactic-chaos-viewer --single-window --seed 8 --density 1200 --quality 0
./build/galactic-chaos-viewer --single-window --seed 126 --density 1200 --quality 0
./build/galactic-chaos-viewer --single-window --seed 897 --density 1200 --quality 0
./build/galactic-chaos-viewer --density 0
```

`--density N` sets the simulated Star population multiplier from 1 to 1,200. Density zero
uses the standard wallpaper scene configuration. The prototype caps the initial
population at 84,000. At 64× and higher the Viewer batches the Stars as native
Qt Quick points. The QML composition still draws the large Nebulae, central masses
and diffuse starlight. `--quality -1` enables the
adaptive policy. Levels 0, 1 and 2 pin full, balanced and low quality.

### Seeded encounters and Starbursts

Seed 8 at 1080p, density 1200, full quality begins Galaxy encounters at tick
3333. A second contact at 3387 triggers a nearby Nebula's Starburst and forms
Stars at 3387, 3568, 3748 and 3928; the burst clears at 4108. With
`--record-routine-star-events`, the routine Star capture at 3387 and fling at
3865 are recorded and shown in the Timeline by default (the `Show routine Star
events` toggle remains available as a visibility filter); without the flag
those routine events are not recorded. Seed 897 records a Galaxy merger at tick
12991 when two central black holes coalesce into one core. Seed 126 has the
same total initial dust divided between three Nebulae. Its encounter begins
inside a Nebula at tick 1231 with about 345 dust units available there; that is
below the 400-unit Starburst trigger, so the encounter produces no Starburst. See the [seeded encounter references](../../docs/verification/seeded-encounter-references.md)
for exact Ticks, expected results and the Timeline workflow.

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

Emission fronts, reflection sheets and bipolar shells use procedural seeded
textures generated and cached by the shared QML image provider. The packaged
static `nebulae/*.png` files remain only as legacy fallback assets for QML
component fixtures. Rebuild Galaxy and legacy fallback textures with
`python3 runtime/generate-nebula-textures.py`.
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
seed, density, speed and quality (Survey is the only scene). Run on a display
session with the output geometry under test. The report includes scene
publishes, per-output Canvas paints and presentation intervals.

```sh
./build/galactic-chaos-frame-probe \
  --qml "$PWD/package/contents/ui/components/ComposedRenderer.qml" \
  --animate --publish-only --scene survey --visual-density 12 \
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
| `main.cpp` / `viewer_main.cpp` | QGuiApplication + engine, `--layout/--seed/--qml/--single-window/--record-routine-star-events`, startup chooser launcher, context property wiring |
| `chooser.qml` | Startup mode chooser: Arrangement/Single-window, fixed Survey scene, seed/density prefill and validation |
| `arrangement.h/.cpp` | Qt-free Arrangement: committed/provisional geometry, snap/drop/cancel, ids/cap, nearest-valid bulk repair |
| `viewerworld.h/.cpp` | The Qt adapter: World regeneration on committed changes (250 ms debounce), 30 Hz publishes, exact seeking, layout persistence, recording policy and per-run event logging |
| `eventlog.h/.cpp` | Append-only Single-window run event log: JSON Lines header/records/gaps, sequence dedupe and pending seek draining |
| `viewer.qml` | Arrangement-mode window root: tool panel, arrangement canvas, pan/zoom/fit |
| `VirtualOutput.qml` | One virtual output: hosts the shipped `WorldView` (see `package/contents/ui/components/`); badge, selection frame, gestures |
| `singlewindow.qml` | Single-window-mode Window root: native decorated resizable window, restored 1280×800 fit to work area, one `SingleWindowView` |
| `SingleWindowView.qml` | Single-window host: one shared `WorldView` inside the captured `captureScene` surface, View centre/zoom, pan/zoom/reset, playback, seed-entry/seek/Bookmark hotkeys, counters/timeline toggles, shortcut legend, object inspector and timeline hosts |
| `SeekOverlay.qml` | Single-window exact-seek entry, progress/cancel panel and Bookmark status support |
| `SingleWindowCounters.qml` | Optional counters overlay (C): Cycle phase, Star count, Galaxy count and remaining Cosmic dust for the published Frame |
| `SingleWindowView.js` | Single-window projection, pan, zoom-anchor, clamp and speed-factor maths |
| `SingleWindowCapture.qml` | F12 capture: paused-only scene grab, annotated/clean PNG flow and status; overlays live outside it |
| `viewer_capture.h/.cpp` | Capture folder planning, PNG metadata/annotation compositor and shared `metadata.json` writer |
| `TimelineOverlay.qml` | On-demand event timeline: ordered kind filter, conditional routine Star visibility filter and truthful counts, elapsed/tick rows, gap/error display, exact event/pre-event seeks and location-limited View centering |
| `ObjectInspector.qml` | On-demand object inspector panel, click selection, follow camera wiring and gone state |
| `objectinspector.h` | Selected-object state model: available physical details, disappearance and Cycle-scoped identity |
| `PanelButton.qml` | Flat tool button (plain QtQuick — no Controls dependency) |
| `layouts/*.json` | Committed example arrangements |

The viewer depends only on `galactic-core` + `Qt6::Core/Gui/Qml/Quick` and,
from qtdeclarative, plain `QtQuick` — deliberately nothing else, so
`render-viewerload` runs on Plasma-free hosts.
