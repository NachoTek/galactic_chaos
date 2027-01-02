# Runtime verification — nested Plasma lane (#14, #19, #22)

Status: harness repaired and executed on this host (Plasma 6.8.4 / KWin 6.8.4 /
Qt 6.12.1). All **63 checks pass** on two virtual outputs, including per-view
World slicing with deterministic probe objects, disjoint World-space content in
the real render, authoritative topology ingestion, the ordinary bus-activation
path, persisted-speed application at shell startup, and a two-frame visible-
motion proof of the shipped wallpaper. The live desktop session was never
touched: no `plasmashell --replace`, no signals to the user's plasma or kwin
processes, no writes to the real `~/.config`, `~/.local/share` or
`/run/user/<uid>`.

Latest recorded run: **2026-12-11, branch `gc/animation-proof`**, `--outputs 2`,
exit 0, 63 passed / 0 failed / 0 skipped, evidence
`runtime/evidence/20261211T031917Z`. The same head runs **39/39** host CTest
(38 before wave 9 plus `core-dust-pacing`) and the CI test-name guard is
unchanged (the harness is not a CTest; CI registers the same 39 names). The
negative control (`--motion-speed 0.01`) exits 1 with `RESULT: FAIL 58/60`
(only the two visible-motion checks fail), evidence
`runtime/evidence/20261211T031156Z`.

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

Current head (`gc/animation-proof`, 2026-12-11), two outputs, 1280x800 each,
`--output-count 2`, evidence `runtime/evidence/20261211T031917Z/`
(git-ignored), exit status 0, **63 checks / 0 failed / 0 skipped**, bounded
teardown 49 s:

```
PASS  cmake configure (isolated /home/terminalsausage/repos/gc-wt-anim/runtime/build, relative install dirs)
PASS  cmake build
PASS  cmake install into private prefix
PASS  nested kwin_wayland --virtual started (socket gc-nested-runtime, 2 output(s))
PASS  output probe: 2 output(s) reported by Qt
PASS  screen names: Qt and kscreen agree (Virtual-0 Virtual-1 )
PASS  probe WorldService owns the bus name with fixed probe objects
PASS  nested plasmashell started (probe phase)
PASS  probe phase: Plasma reports org.nachotek.galactic-chaos as the wallpaper
PASS  probe phase: wallpaper root issued Snapshot() (package + QML module ran)
PASS  probe phase: every wallpaper root matched an authoritative output (4 matched, 2 output(s))
PASS  probe phase: root Screen.* values agree with the authoritative output view
PASS  probe phase: no wallpaper root fell back to a missing view
PASS  probe containment image for Virtual-0: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  probe containment image for Virtual-1: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  per-view slicing: each containment renders only its own half-open World slice
PASS  activation: private bus has the normal .service file (Exec has no arguments)
PASS  activation phase: nested plasmashell started with no service running
PASS  activation phase: wallpaper selected; its client must trigger activation
PASS  activation: the wallpaper's client activated the service (pid 748669) with no topology injection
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
PASS  wallpaper root issued Snapshot() from the nested plasmashell (sender :1.53): package instantiated and QML module imported
PASS  no QML/module errors in the plasmashell log
PASS  real phase: every wallpaper root matched an authoritative output (4 matched, 2 output(s))
PASS  real phase: root Screen.* values agree with the authoritative output view
PASS  real phase: no wallpaper root fell back to a missing view
PASS  containment containment image for Virtual-0: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  containment containment image for Virtual-1: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  real phase: the two containment images occupy disjoint World regions (0.0% overlap)
PASS  screen names: TOPOLOGY journal names equal the Qt probe names (Virtual-0 Virtual-1 )
PASS  motion-before containment image for Virtual-0: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  motion-before containment image for Virtual-1: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  motion-after containment image for Virtual-0: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  motion-after containment image for Virtual-1: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  visible motion (Virtual-0): 0.673 of lit pixels changed and the bright centroid moved 8.60px over 5s at 1.0x
PASS  visible motion (Virtual-1): 0.593 of lit pixels changed and the bright centroid moved 6.61px over 5s at 1.0x
PASS  real seam crossing: simulation object '22' (star) straddles seam x=1280 at tick 16251 (t=135.425s, world 1279.509,260.431, offset -0.491px; held at 0.010x)
PASS  real-seam containment image for Virtual-0: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  real-seam containment image for Virtual-1: PNG image data, 1280 x 800, 8-bit/color RGBA, non-interlaced
PASS  real seam crossing: the same body is visible in both containments at the same y (pixels; see real-seam-pixels.log)
PASS  nested plasmashell restarted for the startup-speed check
PASS  #22 startup: persisted config speed (4x) reached the service without opening settings
PASS  #22 single writer: exactly one containment applied the startup speed (1 applied, 1 deferred)
PASS  restart phase: every wallpaper root matched an authoritative output (4 matched, 2 output(s))
PASS  restart phase: root Screen.* values agree with the authoritative output view
PASS  restart phase: no wallpaper root fell back to a missing view
PASS  settings page (configGeneral.qml) drives SetSpeed on the live service
PASS  service reports the settings-page multiplier (20.0x, was 4.0x)
PASS  simulation pace changed with the setting (4.02 -> 20.09 sim-s per wall-s)
PASS  teardown: no processes remain in the private session
PASS  teardown: private Wayland socket released
PASS  teardown completed in 49s (bounded)

passed: 63  failed: 0  skipped: 0
exit code: 0
RESULT: PASS 63/63
```

Test inventory, same head: `ctest` in a host build runs **39/39** (includes ECM's
`appstreamtest` and the host-only `render-mainload`). The CI test-name guard in
`.forgejo/workflows/ci.yml` lists the tests that must exist; this change adds no
CTest, so that guard is intentionally unchanged. An earlier revision of this
document said "23/23" and then "33/33", from before the core/service suites were
registered.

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

## Animated workload — `--animate`

The pacing probe used to render one frozen fixture for its whole window, so the
numbers measured composition cost on a still scene and nothing exercised motion.
`runtime/frameprobe.cpp --animate` closes that gap without a bus or a service:

- it generates a real `galactic::World` from the outputs' actual topology
  (`Animator`, seed `--animate-seed`, default 24301);
- it advances that World on the shipped 30 Hz publish cadence
  (`--animate-hz`), stepping the core's fixed 1/120 s timestep to
  `index / hz * speed` simulated seconds — an index-based schedule, so timer
  jitter cannot change any published state;
- every publish rebuilds the object list with the core's own
  `buildViewModel()` and hands it to the shipped `ComposedRenderer`, using the
  same dictionary shape the service publishes (`id/kind/x/y/radius/brightness/
  r/g/b`), so the measured code path is the shipped composition rendering a real
  simulation;
- it reports per view `animated`, `scene_updates`, `objects_matched`,
  `objects_moved`, `mean_displacement_px`, `max_displacement_px` (bodies inside
  that view's World rectangle at the first publish), and per-view drawn counts
  sampled during the window;
- a self-check regenerates the World from the same seed and topology, replays
  exactly the same publish indices, and compares the final `stateDigest()` and
  tick. Any mismatch prints `MISMATCH` and makes the probe exit non-zero.

Recorded run, two 1280x800 outputs, warm-up 2 s, duration 10 s, speed 1x:

```
RESULT {"active_quality":0,"animate_hz":30,"animate_seed":"24301","animate_speed":1,
"animated":true,"blackholes":0,"clouds":2,"deterministic":true,"duration_s":10,
"frames":1199,"masses":5,"mean_displacement_px":52.39,"max_displacement_px":123.08,
"multiply":1,"objects":41,"objects_moved":39,"outputs":2,"p50_ms":16.67,
"p95_ms":18.02,"scene":"2560x800","scene_updates":360,"stars":34,
"state_digest":"7963943811096440714","views":[
 {"view":0,"screen":"Virtual-0","scene_updates":360,"objects_matched":25,
  "objects_moved":24,"mean_displacement_px":50.21,"max_displacement_px":102.06,
  "drawn_stars":21,"drawn_masses":3,"drawn_item_width":1280,...},
 {"view":1,"screen":"Virtual-1","scene_updates":360,"objects_matched":16,
  "objects_moved":15,"mean_displacement_px":55.79,"max_displacement_px":123.08,
  "drawn_stars":13,"drawn_masses":2,"drawn_item_width":1280,...}]}
```

39 of 41 bodies moved over 360 publishes; displacement is nonzero and
reproducible. Two independent runs with the same arguments produced the same
`state_digest`, `scene_updates`, `objects_moved`, and displacement values. (The
exact numbers depend on the output geometry, which defines the World.)

## Visible motion — the shipped wallpaper moves

`runtime/nested-plasma-check.sh` now has a **visible motion** phase in the real
service phase. It sets the service to the shipping speed (1x) through the same
`SetSpeed` control the settings page uses, captures each output's real
containment image, waits `--motion-seconds` (default 5 s, i.e. 5 simulated
seconds at 1x), captures again, and runs `runtime/check-motion.py` per output.

The assertion has two independent parts:

1. **Something changed**: at least 5 % of lit pixels (luminance >= 24) must have
   changed by more than 12 levels in some channel, and at least 80 lit pixels
   must change. The scene is very dark (≈450 lit pixels per 1280x800 view), so a
   whole-frame percentage would be meaningless.
2. **It moved, it did not flicker**: at least 10 % of the lit pixels in frame A
   must have no lit counterpart within 2 px in frame B, and vice versa. Sub-pixel
   jitter and encoder noise leave every lit pixel in place; bodies that travelled
   tens of pixels leave their old positions dark and light new ones. A global
   bright-pixel centroid shift is printed as a diagnostic only — a symmetric
   swarm can keep it small even while every star moves.

Recorded (evidence `20261211T031917Z`), 5 s apart at 1.0x:

```
PASS  visible motion (Virtual-0): 0.673 of lit pixels changed and the bright centroid moved 8.60px over 5s at 1.0x
PASS  visible motion (Virtual-1): 0.593 of lit pixels changed and the bright centroid moved 6.61px over 5s at 1.0x
Virtual-0: lit_a=469 lit_b=467 changed_lit=437 changed_fraction=0.673
Virtual-0: unmatched beyond 2px  A->B=0.269  B->A=0.261
Virtual-1: lit_a=350 lit_b=349 changed_lit=274 changed_fraction=0.593
Virtual-1: unmatched beyond 2px  A->B=0.266  B->A=0.261
```

**Negative control.** The same harness run with `--motion-speed 0.01 --no-build`
(for the `SimulationHost` this is a near-freeze, not a pause) exits 1 with
`RESULT: FAIL 58/60`, and the only failures are the two motion checks:

```
FAIL  visible motion (Virtual-0): containment did not change coherently (see motion-Virtual-0.log)
FAIL  visible motion (Virtual-1): containment did not change coherently (see motion-Virtual-1.log)
Virtual-0: changed_fraction=0.253  unmatched beyond 2px  A->B=0.000  B->A=0.000
Virtual-1: changed_fraction=0.295  unmatched beyond 2px  A->B=0.000  B->A=0.000
```

The frozen run still shows 25–30 % of lit pixels differing — antialiasing and
threshold flicker — which is exactly why the changed-pixel count alone is not a
motion proof, and why the out-of-place test is the discriminator. Evidence
`runtime/evidence/20261211T031156Z`.

## Anomalies investigated

**`stars:4, masses:1` with `objects:81` (two-output RESULT header).** The header
counts were read from `views.first()`, i.e. the first view's QML layer
properties `starCount`/`cloudCount`/`massCount`. Those are per-view *post-clip*
`drawnCount` values, not the workload: with two outputs the first view draws only
its own half of the World. Re-running the old binary nested at 2x1280x800
reports `stars:30, masses:4` for an 81-object/69-star fixture, which is already
wrong as a workload total; the live 4/1 value is consistent with the same
counter being read after the item's size had changed (the layers recompute
`drawnCount` on every width/height and publish change, so a grab taken while the
view was being torn down measures a shrunken clip, not the workload). Fixed: the header now counts the object list actually handed
to the views (`objects` = stars + clouds + masses + blackholes + other), and
each view's own drawn counts are sampled during the measured window and emitted
as `drawn_stars`, `drawn_clouds`, `drawn_masses`, `drawn_holes`,
`drawn_item_width/height`. `objects` is now internally consistent for every
multiply/outputs combination.

**Qt `DP-1` vs kscreen `DP-2`.** The live two-output probe reports the second
view's `QScreen::name()` as `DP-1` while `kscreen-doctor` lists `DP-2`. The
wallpaper selects its view by `QScreen::name` from inside plasmashell, so the
`TOPOLOGY root screen='...'` journal lines are the authority, not the probe's or
kscreen's spelling. The harness now logs `kscreen-doctor -o` (ANSI-stripped),
writes `kscreen-outputs.txt`, `kscreen-names.txt` and `screen-names.txt`, and
asserts (a) Qt and kscreen name sets agree in the nested session (they do:
`Virtual-0`, `Virtual-1`) and (b) the real shell's `TOPOLOGY` screen names equal
the Qt probe names. On real hardware (a) may legitimately differ; (b) is the
check that matters, and it is now a named harness check. The live DP-1/DP-2
discrepancy itself remains a Qt-vs-kscreen naming observation to confirm on the
live session, not a wallpaper mapping defect — the wallpaper never consumed
kscreen's names.

## Suspend/resume (system state), not a pause toggle

Added 2026-12-10, answering DK: *"What was pause/suspend meant to handle? a
user toggle or a system state?"* It was meant as **system state** — the machine
suspending and resuming — not a user-facing pause control.

### Evidence

- Issue #22's body / acceptance list says only **"pause/suspend behavior"**. It
  names no toggle, no `Paused` property and no settings checkbox.
- The only prose that claims the capability is ADR 0001: "integrates with the
  desktop, multi-monitor setup, login, and power management". "Power
  management" is a system-event phrase; the same ADR was amended on 2026-12-10
  to record that no suspend/pause *path* is implemented and that the reviewed
  `WallpaperItem` contract exposes no suspend signal.
- A search of `src/` and `package/` finds no `Paused` property, no pause
  action and no pause control in `configGeneral.qml`. The only occurrences are
  comments (`SpeedControl::reset()` "e.g. after an explicit pause/resume",
  which nothing calls; `FrameMeter` discarding stall deltas).
- The wire contract's only control is `SetSpeed(double) -> b`, whose validated
  range is `0.01 … 1000` (`src/core/speed.h`). A pause (multiplier `0`) is not
  expressible on the wire today; the settings page exposes the same non-zero
  multipliers.

So "pause/suspend" in #22 means: *does the simulation behave sanely when the
system stops and resumes the process?* It does not mean a user pause button.

### What the clock guarantees

`WorldService` reads exactly one clock: a `QElapsedTimer` created in `init()`
(`src/worldservice/service.cpp:150`), started when the World is generated
(`:169`), and read as `m_clock->elapsed() / 1000.0` on every timer tick
(`:281`). No wall-clock time and no suspend notification is consulted.

On this host (Qt 6.12.1) `QElapsedTimer::isMonotonic()` is true and
`clockType()` is `MonotonicClock` (measured with a one-line probe). On Linux
that is `CLOCK_MONOTONIC`, which **does not count time the system is
suspended** (`man 2 clock_gettime`). Consequences:

- An ordinary suspend/resume wake produces a small or zero elapsed delta: the
  simulation resumes in real time and no simulated hours are replayed. No
  suspend callback is needed for this.
- A wall-clock change (NTP, timezone, manual clock set) cannot move the
  simulation clock at all.
- The service is never *told* that a suspend happened, so there is no
  pause-on-suspend/post-resume frame to observe; Plasma simply stops presenting
  frames while the machine sleeps.

### What the clamp guarantees if a gap is ever seen

`SimulationHost::advanceTo(elapsed, maxBacklogSeconds = 0.25)`
(`src/worldservice/simhost.cpp:143-170`) converts the real delta into simulated
time, then, if the unstepped backlog exceeds the clamp, restarts stepping from
`target - 0.25 s`. The step loop is also guard-limited to
`0.25 / fixedStep + 8`. Therefore a single large elapsed jump advances the
World by **at most ~30 fixed steps (0.25 s of World and cycle time)** no matter
how large the jump was. The one-hour cycle cannot leap forward, cannot skip a
phase and cannot cross a cycle boundary from a suspend gap; repeated gaps each
resume with one bounded catch-up, not a compounded flood.

### Regression test (`tests/simhost_resume.cpp`)

`worldservice-resume` is a real-`galactic::World` / real-`gc::SimulationHost`
test with seed `0xC0FFEE`; no test-only seam in product code. It asserts:

1. after one second of 4 ms service cadence, a six-hour jump advances at most
   the clamp (and does not replay the jump), with cycle phase/index unchanged;
2. the default clamp (no explicit argument) is the same bound;
3. normal 4 ms cadence still yields ~120 steps per real second, before and
   after the jump;
4. after a clamped resume, ten minutes of ordinary 4 ms cadence add ten
   minutes of simulated time (one second per second), and a later multi-hour
   gap clamps again instead of compounding.

Real output, 2026-12-10, branch `gc/resume`:

```
$ ./build/worldservice-resume
suspend gap 6h: +29 fixed steps, +0.241667 s World time, +0.241667 s cycle time, cycleIndex=0
worldservice-resume: 24 checks passed
```

29 rather than 30 steps is floating-point rounding at the sixth hour (the
final step would overshoot the clamp bound); the test allows ±1 step and
forbids anything proportional to the jump. Under CTest the same test passes as
`worldservice-resume` (1/1, ~0.08 s).

### Explicitly not implemented

There is **no user-facing pause**: no `speed = 0` (rejected by
`kMinSpeedMultiplier = 0.01`), no `Paused` D-Bus property, no settings
checkbox. DK ruled on 2026-12-10 that no user pause UI/toggle is needed;
pause/suspend means system state only.

### What remains open

- Real-GPU and mixed-DPR behaviour: see `docs/live-session.md` for the manual
  checks DK must approve and run; physical live output checks remain open.
- Runtime topology changes and mixed virtual scaling: isolated private-session
  result is in [Private nested topology session](#private-nested-topology-session-tested-result);
  physical output hotplug remains untested.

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

## Private nested topology session (tested result)

Fresh private KWin Wayland Plasma at baseline `f48e0fe` (Qt 6.12.1, two
1920x1080 virtual modes; scaling `Virtual-1` to 2 gave Qt logical `Virtual-0`
1920x1080@1 origin 0,0 and `Virtual-1` 960x540@2 origin 1920,0). The initial
staged fix was verified in `.verification/session22-6z_f_ta4`: the same incoming
D-Bus sender `:1.18` and service `:1.21` kept seed `5049859705174560174`
through ticks 518→1834→3106, while `Snapshot()` views changed 2→1→2 and bounds
changed 2880x1080→1920x1080→2880x1080; Qt's logical outputs produced 1920x1080
containment captures each. The old service with the updated plugin retained
its original views and the simulation advanced after `UnknownMethod`.

This is private-session evidence only. Physical output hotplug and real
mixed-DPR checks remain untested; no display-changing commands belong in live
verification.

## Frame-probe CLI regression suite

The frame-probe CLI tests set their own private HOME/XDG, Qt offscreen platform
and disabled D-Bus and require a built `galactic-chaos-frame-probe` binary. From
the repository root, run:

```bash
python3 -m unittest discover -s tests/python -p 'test_frame_probe_cli.py' -v
```

By default the tests discover `runtime/build/galactic-chaos-frame-probe`, then
`.verification/build/galactic-chaos-frame-probe`. An explicit
`GC_FRAME_PROBE=/path/to/galactic-chaos-frame-probe` overrides discovery and
must exist (a missing explicit binary fails rather than skips):

```bash
GC_FRAME_PROBE=/path/to/galactic-chaos-frame-probe \
  python3 -m unittest discover -s tests/python -p 'test_frame_probe_cli.py' -v
```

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

The wave-9 merged-head run (`c50b05b`, evidence `20261210T210410Z`, 2026-12-10)
reproduced `RESULT: PASS 55/55`, 0 skipped, with a 71 s bounded teardown. The
real-seam body moved from tick 16252 to **16253** because the harness's
2×1280×800 virtual outputs sit below the pacing reference area (2×1920×1080), so
the formation interval scales by ~2.02 there (#28); per-topology determinism is
intact and the seam assertions (same body, x=1280, same y ±2 px) still pass. The
3600-tick benchmark's deterministic fields were unchanged on this head (81
objects, 850 publishes, 28.33 Δ/s, 78.00 objects/Δ, 145,753 B/s); CPU-per-step is
host-load-sensitive — 42.8 µs at `ce9b1d7`, 43.9 µs on the lane, 58.2 µs on this
run — and is not a like-for-like comparison across machines.

**Wave 10 merged-head verification (2026-12-10, pre-publish).** Local integration
of `73f488b` (visible-motion proof) and `6545f24` (renderer surface sharing):
CTest **39/39** (30.23 s, 39 registered); full-mode nested harness **`RESULT:
PASS 63/63`**, 0 failed / 0 skipped, evidence `20261211T034253Z` (the 55 previous
checks plus four motion captures, two visible-motion assertions, two screen-name
assertions); negative control `--motion-speed 0.01 --no-build` exits 1 with
**58/60** and exactly the two `visible motion (Virtual-0/1)` checks failing
(evidence `20261211T034415Z`) — "changed pixels" alone would have passed it, the
out-of-place test is the discriminator; guard inventory 37/37 names present;
offscreen `--animate` run reports `animated:true`, `deterministic:true`,
`scene_updates:210`, `objects:13`, `objects_moved:11`, mean 46.36 px / max 67.76
px, digest `4986119169650791747`. Lane A's 52/52 run was `--no-build` and lacks
exactly the three build-phase checks (configure/build/install); everything else
matches by name with only pid/timing text differing. Renderer before/after and
the 0.42 %-pixels-brighter parity check are in `docs/perf/2026-12-10-renderer-perf-29.md`;
live acceptance at 2×1080p is still pending.

## Self-contained package (issue #30)

The wallpaper package now carries the native QML module inside itself:
`contents/ui/imports/galacticchaos/{qmldir,libgalacticchaosplugin.so}`. The two
package entry points import it by a package-relative directory import:

```qml
// package/contents/ui/main.qml and configGeneral.qml
import "imports/galacticchaos"
```

Qt resolves that against the package directory, so a rootless (`~/.local`) or
system (`/usr`) install needs no `QML_IMPORT_PATH`/`QML2_IMPORT_PATH`, no wrapper
script and no root. The plugin is still also installed to
`KDE_INSTALL_QMLDIR` as the classic URI module for external consumers; the
package itself never imports that URI, so no engine sees both forms and the
types cannot double-register. `plugin.cpp` no longer asserts the incoming URI
(a directory import must not abort a debug build). Keeping the external copy is
therefore safe: importing *both* forms in one document is a hard Qt error
(`Namespace 'org.nachotek.galacticchaos' has already been used for type
registration`), and the package never does that. Verified by running the
package-root load with the URI module directory on `QML_IMPORT_PATH` (the
situation a `/usr` install creates): `Totals: 3 passed`, no registration error.

Proof from the recorded run (`--outputs 2`, evidence
`runtime/evidence/20261211T235458Z`, git-ignored):

```
PASS  pristine QML env: QML_IMPORT_PATH and QML2_IMPORT_PATH are unset
PASS  installed package bundles the native QML module (contents/ui/imports/galacticchaos)
PASS  installed package directory import loads the bundled plugin and its C++ types (no QML_IMPORT_PATH)
PASS  probe phase: wallpaper root issued Snapshot() (package + QML module ran)
PASS  activation: the wallpaper's client activated the service (pid ...) with no topology injection
PASS  Plasma reports org.nachotek.galactic-chaos as the selected wallpaper
PASS  wallpaper root issued Snapshot() from the nested plasmashell (sender ...): package instantiated and QML module imported
PASS  no QML/module errors in the plasmashell log
PASS  settings page (configGeneral.qml) drives SetSpeed on the live service
PASS  visible motion (Virtual-0): 0.687 of lit pixels changed and the bright centroid moved 3.71px over 5s at 1.0x
PASS  visible motion (Virtual-1): 0.592 of lit pixels changed and the bright centroid moved 1.54px over 5s at 1.0x
...
RESULT: PASS 66/66
```

The install tree under test was `runtime/stage` (never `~/.local`, never `/usr`).
Note `plugin.cpp`'s types are C++ classes, so the direct import check cannot pass
if the bundled `.so` is not loaded; the negative control (moving
`libgalacticchaosplugin.so` out of a copy of the module directory) fails with
`module "org.nachotek.galacticchaos" plugin "galacticchaosplugin" not found`.

Exact direct-import command (no QML env; installed package only):

```bash
# $EV/probes/installed-import-probe.qml imports
#   "../package/contents/ui/imports/galacticchaos"
# and $EV/package is a symlink to the installed KPackage.
env -u QML_IMPORT_PATH -u QML2_IMPORT_PATH \
  /usr/lib/qt6/bin/qmltestrunner \
  -input runtime/evidence/20261211T235458Z/probes/installed-import-probe.qml \
  -platform offscreen
# Totals: 3 passed, 0 failed, 0 skipped
```

The old failure mode — a default-env `qml6` file importing
`org.nachotek.galacticchaos 1.0` exiting 2 because Qt does not search
user-local QML dirs — is no longer reachable from the installed package: no
shipped QML file imports that URI. `QML_IMPORT_PATH` is unset by
`nested-plasma-check.sh` at the top of the run, and the harness check fails if it
is ever set.

The harness count rose from 63 to **66** (three new checks: pristine QML env,
bundled module present, installed directory import). Every pre-existing check is
unchanged. `ctest` is **39/39** on this host.

## Late D-Bus activation files (issue #30, investigated separately)

The live session reported the service as "not activatable" after a mid-session
install. `runtime/dbus-discovery-probe.sh` reproduces the question on a
disposable bus (same `dbus-daemon` implementation as `dbus-run-session`, which
the harness uses). Recorded output (`runtime/evidence/dbus-discovery/probe.txt`):

```
bus_impl=D-Bus Message Bus Daemon 1.16.6
dbus_broker_installed=yes
== case before_start ==
XDG_DATA_HOME=<temp>/dbus-1/services parent
XDG_DATA_DIRS=/usr/local/share:/usr/share
activatable_before=yes
activation_before_start=ok
== case after_start ==
activatable_before_add=no
file_added=yes
activatable_after_add=no
ping_after_add=('pong',)
activation_after_add=ok
reload=SIGHUP sent
activatable_after_reload=yes
activation_after_reload=ok
```

What the bus actually does:

- **File present before bus start:** listed in `ListActivatableNames`, activation
  succeeds.
- **File added after bus start (`dbus-daemon`):** `ListActivatableNames` stays
  stale (`no`) until `SIGHUP` reload (`yes` after), but an activation request
  still succeeds — this daemon re-scans the service directory when a name is
  requested. So a client that only checks `ListActivatableNames` can conclude
  "not activatable" while an actual method call works.
- **Effective dirs:** `$XDG_DATA_HOME/dbus-1/services` plus
  `$XDG_DATA_DIRS` (`/usr/local/share:/usr/share` by default), read at start and
  re-scanned on reload/request.
- **`dbus-broker` (the likely live implementation):** not exercised here — it
  activates services as systemd units (`dbus-broker-launch(1)`, SCOPE) and needs
  the user systemd instance, so testing it would touch the live session. Its
  activatable set comes from those units, so a bare `.service` file added after
  start is not known until a reload (`systemctl --user daemon-reload`) or a new
  login. **Packaging alone does not fix an already-running session.** A fresh
  login (or the reload above) is required; the harness starts its bus with the
  file already present, which is the supported path.

## Residual limits

- **Runtime topology changes:** private logical disable/re-enable and mixed
  virtual scaling are covered by the [tested private-session result](#private-nested-topology-session-tested-result).
  Physical output add/remove remains unproven.
- **Live session** behaviour is out of scope by policy; this lane never touches
  it.
- `kwin_wayland --virtual` is headless: real GPU behaviour, colour/glow on
  hardware, and frame rate (#16) are unverified.
- Renders for the slicing/seam checks are single frames each; the visible-motion
  check now proves two frames 5 s apart differ by real displacement. Neither is
  a frame-rate claim (pacing has its own lane, #16).
