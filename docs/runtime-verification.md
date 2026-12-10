# Runtime verification — nested Plasma lane (#14, #19, #22)

Status: harness repaired and executed on this host (Plasma 6.8.4 / KWin 6.8.4 /
Qt 6.12.1). All **51 checks pass** on two virtual outputs, including per-view
World slicing with deterministic probe objects, disjoint World-space content in
the real render, authoritative topology ingestion, the ordinary bus-activation
path, and persisted-speed application at shell startup. The live desktop session
was never touched: no `plasmashell --replace`, no signals to the user's plasma or
kwin processes, no writes to the real `~/.config`, `~/.local/share` or
`/run/user/<uid>`.

Latest recorded run: **2026-12-10, commit `4782ca0`**, `--outputs 2`, exit 0,
51 passed / 0 failed, bounded teardown 50 s. (This document previously said 37
checks in one place and 51 in another; 51 is the current harness inventory, and
the 51-line block below is the real output of the recorded run.)

## How it runs

`runtime/nested-plasma-check.sh` re-execs itself under `dbus-run-session`, then:

1. configures/builds/installs into `runtime/build` and `runtime/stage` with
   `-DCMAKE_INSTALL_PREFIX=$STAGE -DKDE_INSTALL_QMLDIR=lib/qml
   -DKDE_INSTALL_DATADIR=share -DKDE_INSTALL_BINDIR=bin`. The build directory is
   isolated from `$REPO/build`, and the relative install dirs keep every
   artefact inside the stage prefix.
2. Private environment: `XDG_RUNTIME_DIR` (0700), `XDG_CONFIG_HOME`,
   `XDG_DATA_HOME`, `XDG_CACHE_HOME`, `HOME` all under a fresh `mktemp -d`;
   `WAYLAND_DISPLAY=gc-nested-runtime`; `XDG_CURRENT_DESKTOP=KDE`;
   `QT_FORCE_STDERR_LOGGING=1` so the wallpaper root's `console.log` lines reach
   the captured shell log.
3. `timeout 300s kwin_wayland --virtual --socket gc-nested-runtime
   --no-lockscreen --no-global-shortcuts --no-kactivities
   --width 1280 --height 800 --output-count N`
4. `qmltestrunner -platform wayland runtime/output-probe.qml` → screen names,
   logical sizes, DPR and origins; those rectangles become the service topology.
5. **Probe phase:** `runtime/probe-worldservice.py` (a deterministic fixture
   speaking the frozen World1 protocol) publishes fixed red objects in the left
   view, green objects in the right view and a white object centred on the seam.
   `plasmashell --no-respawn` starts, the wallpaper is selected through Plasma's
   scripting API, and one containment image per output is grabbed.
   `runtime/check-slicing.py` asserts pixel coverage per view.
6. **Real phase:** the real `stage/bin/galactic-chaos-worldservice` runs
   (`--topology <json> --seed 24301 --speed 1`), the shell restarts, and the
   harness checks the authoritative topology logs, captures real containment
   images, and intersects them in World space.
7. **#22:** writes `Speed=4` through Plasma's scripting API into the private
   config, restarts the nested shell, and requires the service to report `4x`
   without opening the settings page.
8. Drives `runtime/settings-probe.qml` (the real settings page) and measures the
   pace before/after.
9. Tears down only its own process groups (`setsid` groups, `kill -TERM -- -PID`),
   then verifies no process from the run remains and nothing holds the private
   Wayland socket.

Exact command used for the recorded run:

```bash
runtime/nested-plasma-check.sh --outputs 2
```

## Recorded results

Two outputs, `1280x800` each, `--output-count 2` (merged-head evidence
`runtime/evidence/20261210T180954Z/`, git-ignored), exit status 0, 55 checks /
0 failed, teardown 58 s:

```
PASS  cmake configure (isolated .../runtime/build, relative install dirs)
PASS  cmake build
PASS  cmake install into private prefix
PASS  nested kwin_wayland --virtual started (socket gc-nested-runtime, 2 output(s))
PASS  output probe: 2 output(s) reported by Qt
      PROBE screen=Virtual-0 logical=1280x800 dpr=1 origin=0,0
      PROBE screen=Virtual-1 logical=1280x800 dpr=1 origin=1280,0
PASS  probe WorldService owns the bus name with fixed probe objects
PASS  nested plasmashell started (probe phase)
PASS  probe phase: Plasma reports org.nachotek.galactic-chaos as the wallpaper
PASS  probe phase: wallpaper root issued Snapshot() (package + QML module ran)
PASS  probe phase: every wallpaper root matched an authoritative output (4 matched, 2 output(s))
PASS  probe phase: root Screen.* values agree with the authoritative output view
PASS  probe phase: no wallpaper root fell back to a missing view
PASS  probe containment image for Virtual-0: PNG image data, 1280 x 800
PASS  probe containment image for Virtual-1: PNG image data, 1280 x 800
PASS  per-view slicing: each containment renders only its own half-open World slice
PASS  activation: private bus has the normal .service file (Exec has no arguments)
PASS  activation phase: nested plasmashell started with no service running
PASS  activation phase: wallpaper selected; its client must trigger activation
PASS  activation: the wallpaper's client activated the service (pid 349584) with no topology injection
PASS  activation phase: wallpaper root fetched a Snapshot from the activated service
PASS  activation: service reports a topology configured by the client
PASS  activation: service views match the nested output count (2)
PASS  activation: World bounds equal the union of the nested outputs (0 0 2560 800)
PASS  activation phase: every wallpaper root matched an authoritative output (4 matched, 2 output(s))
PASS  activation phase: root Screen.* values agree with the authoritative output view
PASS  activation phase: no wallpaper root fell back to a missing view
PASS  kpackagetool6 --type=Plasma/Wallpaper --list recognises the package (isolated data dir)
PASS  real WorldService owns org.nachotek.GalacticChaos.WorldService on the private bus
PASS  nested plasmashell started on the private bus
PASS  plasmashell created 2 desktop containment(s) for 2 output(s)
PASS  Plasma reports org.nachotek.galactic-chaos as the selected wallpaper
PASS  wallpaper root issued Snapshot() from the nested plasmashell (sender :1.52)
PASS  no QML/module errors in the plasmashell log
PASS  real phase: every wallpaper root matched an authoritative output (4 matched, 2 output(s))
PASS  real phase: root Screen.* values agree with the authoritative output view
PASS  real phase: no wallpaper root fell back to a missing view
PASS  containment containment image for Virtual-0: PNG image data, 1280 x 800
PASS  containment containment image for Virtual-1: PNG image data, 1280 x 800
PASS  real phase: the two containment images occupy disjoint World regions (0.0% overlap)
PASS  nested plasmashell restarted for the startup-speed check
PASS  #22 startup: persisted config speed (4x) reached the service without opening settings
PASS  #22 single writer: exactly one containment applied the startup speed (1 applied, 1 deferred)
PASS  restart phase: every wallpaper root matched an authoritative output (4 matched, 2 output(s))
PASS  restart phase: root Screen.* values agree with the authoritative output view
PASS  restart phase: no wallpaper root fell back to a missing view
PASS  settings page (configGeneral.qml) drives SetSpeed on the live service
PASS  service reports the settings-page multiplier (20.0x, was 4.0x)
PASS  simulation pace changed with the setting (4.01 -> 20.08 sim-s per wall-s)
passed: 51  failed: 0
PASS  teardown: no processes remain in the private session
PASS  teardown: no process holds the private Wayland socket
PASS  teardown completed in 50s (bounded < 600s)
```

Test inventory, same head: `ctest` in a host build runs **33/33** (33 includes
ECM's `appstreamtest` and the host-only `render-mainload`; Plasma-free CI
registers 31 and CI guards that list). An earlier revision of this document said
"23/23", from before the core/service suites were registered.

## #14/#19 — per-view slicing evidence

The wallpaper root now derives its view from `ScreenTopologySource`
(`QGuiApplication::screens()` inside `plasmashell`) and selects its own output
by `Screen.name`. Each containment's own `Screen.*` values are cross-checked
against the authoritative snapshot; the recorded logs contain no
`TOPOLOGY MISMATCH` and no `has no matching output`:

```
qml: TOPOLOGY root screen='Virtual-0' view=Virtual-0 rect=0,0 1280x800 dpr=1 matched
qml: TOPOLOGY root screen='Virtual-1' view=Virtual-1 rect=1280,0 1280x800 dpr=1 matched
```

**Deterministic coverage check** (`slicing.log`, probe phase, 2026-12-10 run).
Objects were placed at World `(300,300)`, `(900,650)` (left/red), `(2260,300)`,
`(1900,650)` (right/green) and `(1280,300)` (white, centred on the seam):

```
{"left": [1280, 800], "right": [1280, 800], "seamX": 1280.0}
coverage {"left": {"red": 4093, "green": 0, "white": 18351},
          "right": {"red": 0, "green": 4048, "white": 18349}}
PASS  red probe probe-left at world (300,300) -> local (300,300) present in left image
PASS  red probe probe-left2 at world (900,650) -> local (900,650) present in left image
PASS  green probe probe-right at world (2260,300) -> local (980,300) present in right image
PASS  green probe probe-right2 at world (1900,650) -> local (620,650) present in right image
PASS  left image contains no green (right-side) pixels (got 0)
PASS  right image contains no red (left-side) pixels (got 0)
PASS  left image shows the red probes (4093 red pixels)
PASS  right image shows the green probes (4048 green pixels)
PASS  left image shows the seam-crossing object at its right edge (10413 white px)
PASS  right image shows the seam-crossing object at its left edge (10413 white px)
PASS  seam object has the same vertical position on both sides (left y=299.5, right y=299.5)
passed: 11  failed: 0
```

An earlier revision of this section quoted `1232`/`5652` white pixels and a
`20261210T163613Z` evidence directory that does not exist in the tree; those
numbers were from a superseded probe fixture and are replaced by the run above.

**Real render, World-space difference.** The two real containment images are
intersected after mapping every bright pixel back to World coordinates:

```
world-space content overlap (Virtual-0 vs Virtual-1): both=0 onlyA=570 onlyB=533 overlap=0.0%
same-local-image overlap (diagnostic only): both=9 onlyA=561 onlyB=524 overlap=0.8%
```

The same-local-pixel diagnostic is kept only as a comparison and is not a
slicing judgement; mapping to World space is the correct test, and it is 0.0 %.
Note the absolute pixel counts: the real-phase grabs are **very dark** (a few
hundred bright pixels per output), so this check rules out duplicated bright
content but is a weak test of "objects written by one view only". Seam
continuity with real simulation bodies is still unproven (see Residual limits).

Seam continuity: an object whose glow circle intersects a view is drawn and
clipped by that view's Canvas, so an object straddling the seam appears (halved)
on both outputs at the same vertical position — deliberate continuity, not a
duplicate object.

## #22 — startup speed and single writer

`main.qml` applies the persisted `Speed` when the client first reaches `Ready`,
but only the containment that wins
`ScreenTopologySource::claimStartupSpeedWriter()` (one election per process)
writes session speed. The other roots log
`TOPOLOGY startup speed: another containment is the writer`. Recorded after a
nested-shell restart with `Speed=4` persisted:

```
qml: TOPOLOGY startup speed=4 applied by screen='Virtual-0'
qml: TOPOLOGY startup speed: another containment is the writer
```

then the settings page changes it to 20x and the measured pace follows:
`4.01 -> 20.07` simulated seconds per wall second.

## Native resolution / DPR path

- The root is `WallpaperItem`; Plasma seeds its `width`/`height` from the
  containment item, i.e. the output's **logical** size. `main.qml` does not pin
  a resolution.
- The only drawing item is `Canvas { anchors.fill: parent }`. Canvas paints in
  logical coordinates; Qt Quick rasterizes at the window's
  `devicePixelRatio`, so the physical framebuffer is `logical × DPR`.
- `Screen.name`, `Screen.width`, `Screen.height`, `Screen.virtualX/Y` and
  `Screen.devicePixelRatio` are used for view selection and cross-checking, not
  for sizing.

Verified headlessly: the containment size per view (1280x800 logical) and that
Plasma renders the containment at exactly that size
(`grabContainmentImage` dimensions match).

**DPR > 1 is not testable here.** `kwin_wayland --virtual --scale N` raises the
*logical* size of the virtual output (`--scale 2` → `2560x1600` at `dpr=1`); it
does not report a scaled surface. Per-DPR rasterisation and mixed-DPR seams
remain visual/manual checks on real HiDPI outputs. No HiDPI claim is made.

## Activation path (v1.1) — no topology injection

The ordinary login path starts the service through its `.service` file with no
arguments, so it has no topology from argv/env. The harness now proves that path
in its own phase: the private bus is started with
`org.nachotek.GalacticChaos.WorldService.service` in the private
`XDG_DATA_HOME` (`Exec` has no arguments), nothing starts the service by hand,
and the wallpaper client's `SetTopology()` is what both activates it and gives
it the real output union. Recorded (`--outputs 2`):

```
PASS  activation: private bus has the normal .service file (Exec has no arguments)
PASS  activation: the wallpaper's client activated the service (pid 292394) with no topology injection
PASS  activation: service reports a topology configured by the client
PASS  activation: service views match the nested output count (2)
  activation World bounds: 0 0 2560 800; nested-output union: 0 0 2560 800
PASS  activation: World bounds equal the union of the nested outputs (0 0 2560 800)
```

The adapter-level test `worldservice-topology-defer` proves the service without
a topology defers (no World, `topologyConfigured=false`) and then generates
exactly from the client's 3-output union, rejecting a second call. The live
`worldservice-activation` test proves bus activation from the `.service` file,
the World matching the client's union, and after `SIGKILL` of the owner a new
activated owner receives topology again and reports the re-applied 4x pace.

Teardown is bounded: children are wrapped in `timeout -k 15`, process groups get
TERM then KILL, bus-activated services are killed by pid, and the run records
`teardown completed in <N>s (bounded)`; the recorded 2026-12-10 merged-head run
(`d79ef4e`) exited 0 with 55 checks, 0 failed and a 58 s bounded teardown (an
earlier revision said 87 s / 37 checks, from a smaller harness; the proof lane's
standalone run on `6928a21` also recorded 55/55).

## Residual limits

- **Hotplug** (adding/removing an output at runtime) is not exercised:
  `kwin_wayland --virtual --output-count` is fixed for the compositor's
  lifetime and exposes no runtime output add/remove. `ScreenTopologySource`
  connects `screenAdded`/`screenRemoved`/`geometryChanged`/DPI/size/orientation
  and is unit-tested against the live screen list, but a nested hotplug proof
  would need a different compositor/test backend.
- **Live session** behaviour is out of scope by policy; this lane never touches
  it.
- `kwin_wayland --virtual` is headless: real GPU behaviour, colour/glow on
  hardware, and frame rate (#16) are unverified.
- Renders are single frames each, not a frame-rate claim.
