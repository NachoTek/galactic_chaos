# runtime/ — disposable nested-Plasma verification lane

This directory holds the harness that proves the wallpaper package actually
loads and renders **inside a real `plasmashell`**, including per-output World
slicing and startup-speed application, without touching the live desktop
session.

## The rule

Verification runs only inside:

```
dbus-run-session -- bash -lc '...'
```

with a private `XDG_RUNTIME_DIR` (mode 0700), `XDG_CONFIG_HOME`,
`XDG_DATA_HOME`, `XDG_CACHE_HOME` and `HOME`, a nested
`kwin_wayland --virtual --socket <private>` and
`plasmashell --no-respawn` started inside that private bus and display.

Never, in any environment:

- `plasmashell --replace`;
- killing/restarting the user's plasma/kwin processes or user units;
- writing to the real `~/.config`, `~/.local/share` or `/run/user/<uid>`;
- `systemctl --user` against the live session;
- any system install.

`nested-plasma-check.sh` enforces this: it re-execs itself under
`dbus-run-session`, overrides every XDG directory with a throwaway tree, gives
KWin its own Wayland socket, starts every child in its own process group with
`setsid`, wraps it in `timeout`, and tears down only those groups. Teardown
then verifies that no process from the run still exists and that nothing holds
the private Wayland socket. It never kills by process name.

## Run it

```bash
# build + install into runtime/build + runtime/stage, then the full check
runtime/nested-plasma-check.sh --outputs 2

# re-use the existing isolated build/stage (no configure/build/install)
runtime/nested-plasma-check.sh --outputs 2 --no-build

# a different virtual geometry / HiDPI attempt
runtime/nested-plasma-check.sh --width 1920 --height 1080 --scale 2

# Slicing at the smaller target
bash runtime/verify-outcomes.sh nested 2 --width 1280 --height 800 --slice-only

# The frozen control must fail its visible-motion assertions
bash runtime/verify-outcomes.sh nested 2 --freeze-motion --no-build

# Slicing negative control (expected nonzero verdict)
bash runtime/verify-outcomes.sh nested 2 --misposition-probe --slice-only --no-build

# Exercise the staged import and its missing-module control
bash runtime/verify-outcomes.sh nested 2 --check-missing-module

# #16 presented-frame pacing of the composed renderer (3 sizes x real/stress)
runtime/measure-paced-frames.sh

# #16 + visible motion: an ANIMATED workload (in-process World on the shipped
# 30 Hz publish cadence, no bus needed). Two outputs, 10 s window.
runtime/build/galactic-chaos-frame-probe \
    --qml package/contents/ui/components/ComposedRenderer.qml \
    --animate --outputs 2 --warmup 2 --duration 10
```

`--animate` advances the same `galactic::World` the service hosts, rebuilds the
render list from the core view model every publish, and reports per-view
`animated`, `scene_updates`, `objects_moved`, `mean_displacement_px`,
`max_displacement_px` plus the usual pacing fields. A self-check regenerates
the World from the same seed/topology and replays the same publish schedule;
the two final state digests must be identical (`deterministic:true`) or the
probe exits non-zero.

The build is isolated from `$REPO/build` (which other work may have configured
with another prefix). `KDE_INSTALL_QMLDIR=lib/qml` and
`KDE_INSTALL_DATADIR=share` are installed **relative to the stage prefix**, so
nothing can land in `/usr`. The native module is also installed *inside* the
package (`share/plasma/wallpapers/org.nachotek.galactic-chaos/contents/ui/imports/galacticchaos/`),
and the run unsets `QML_IMPORT_PATH`/`QML2_IMPORT_PATH` before anything starts:
the package is proven self-contained, not environment-assisted.

Exit status is 0 only when every check passed — the process status *is* the
verdict, not the status of whatever wrapper invoked the script. Every run also
writes `$EV/summary.txt`: every `PASS`/`FAIL`/`SKIP` line, the counts, the
per-phase seconds, the exit code and a final `RESULT: PASS|FAIL n/m` line. The
same `RESULT:` line is printed last on stdout. If the script dies before its
summary (signal, `set -u` error), the exit trap still writes a `FAIL` summary,
so a green-looking run can never be left without a verdict on disk.

`runtime/self-test.sh` (registered as the `runtime-harness-selftest` CTest)
injects one deliberate failure via `--self-test` and asserts the non-zero exit
plus the matching `RESULT: FAIL` line in `summary.txt`. It runs without Plasma.

Evidence lands in `runtime/evidence/<UTC timestamp>/` (git-ignored):

| file | contents |
| --- | --- |
| `summary.txt` | **the verdict**: every check line, counts, per-phase seconds, exit code, `RESULT:` |
| `configure.log`, `build.log`, `install.log` | isolated build/install |
| `kwin.log` | nested compositor |
| `output-probe.log`, `outputs.txt`, `views.txt` | screens Qt saw, with logical size, DPR and origin |
| `topology.json` | exactly those rectangles, fed to the WorldService |
| `probe-worldservice.log` | fixed probe-object service banner |
| `probe-dbus-monitor.log` | `World1` calls from the probe phase |
| `probe-<screen>.png` | containment images for the deterministic slicing check |
| `slicing.log` | per-view coverage assertions and measured pixel counts |
| `plasmashell-*.log`, `plasmashell-restart.log` | nested shell stderr with the wallpaper root's `TOPOLOGY ...` lines |
| `worldservice.log` | real service banner (`topology=`, `seed=`, `speed=`), plus optional `pacing.world`/`pacing.publication`/`pacing.advance` diagnostics |
| `activation-views.txt` | activated service's Snapshot views + World bounds (no topology injected) |
| `dbus-monitor.log` | every `World1` method call (Snapshot, QueryDelta, SetSpeed) |
| `kpackagetool-list.log` | `kpackagetool6 --type=Plasma/Wallpaper --list` in the isolated data dir |
| `containment-<screen>.png` | real containment images, grabbed by Plasma itself |
| `motion-before-<screen>.png`, `motion-after-<screen>.png` | the two real containment captures, one motion window apart |
| `motion-before.json`, `motion-after.json` | captured World objects and the render tick each View acknowledged |
| `motion-<screen>.log` | measured displacement and correlation of visible, tracked World features |
| `kscreen-outputs.txt`, `kscreen-names.txt`, `screen-names.txt` | kscreen-doctor output names vs the Qt probe names (TOPOLOGY is the authority) |
| `real-seam.log`, `real-seam-pixels.log` | live body identity, World coordinates, render tick before and after the captures, and seam pixel checks |
| `real-seam-<screen>.png` | the two real containment images captured at that frozen tick |
| `settings-probe.log` | the settings-page test run |
| `pace.txt`, `pace/` | shared-analyzer pace readings before/after the settings page and the `pace/` run directory (`meta.json`, `windows.tsv`, `monitor.jsonl`, `analysis.json`/`analysis.txt`) used by the same classifier as the matrix |
| `installed-import.log` | the direct directory-import proof run against the installed package |
| `probes/` | the staged probes; `probes/../package` symlinks the installed KPackage |

## Dense installed pacing measurement (#42)

`runtime/measure-dense-plasma.sh` measures completed shared-View paints in
actual Plasma wallpaper containments on `1`, `2` or `4` adjacent horizontal
1920×1080 DPR-1 virtual outputs (`Virtual-0` at x=0, then every 1920 px). Its
command line is:

```sh
runtime/measure-dense-plasma.sh BUILD EVIDENCE survey {1|2|4} \
    [--seed SEED] [--window START:END] [--publish-hz HZ] \
    [--visual-parity | --supernova-parity TICK[,TICK...] | --supernova-live TICKS]
```

`survey` is the only accepted scene; the retired scripted scenes are rejected
with status 2. The default seed is `24301` (or `GC_PACING_SEED`), and the
default tick window is `240:1200` (or `GC_PACING_WINDOW`). `--window` accepts
`START:END` or `START-END`; use it with `--seed` to measure an ordinary Survey
window around a current encounter. For ordinary Survey at physics version 8,
density 1200 and seed 8, the verified gapless encounter windows are:

| Outputs | Gapless window | Event references |
| ---: | --- | --- |
| 1 | `3100:4100` | collision 3333, capture 3387, fling 3865 |
| 2 | `900:1650` | collision 1191, fling 1483 |
| 4 | `1800:3100` | collision 2089, capture 2089, fling 2925 |

These Ticks are event references from independent same-geometry engine runs,
not detected from the publication overlap flag.

Confirmed ordinary Survey merger windows at the same physics version 8 and
density 1200 were also verified independently through the full engine:

| Outputs | Seed | Gapless window | Merger tick |
| ---: | ---: | --- | ---: |
| 1 | 897 | `12500:13600` | 12991 |
| 2 | 123 | `11300:12500` | 11883 |
| 4 | 96 | `4300:5500` | 4840 |

`--publish-hz` overrides the service's publication and render cadence together
and cannot be combined with `--visual-parity`, `--supernova-parity` or
`--supernova-live`. Those special capture modes accept only `1` or `2`
outputs; `4` is rejected with status 2. The timing wait is progress-based:
`GC_PACING_STALL_SECONDS` (default 300) fails only after that long without a
new published tick, so long 84,000-Star runs can reach late windows instead
of hitting a fixed wall-clock timeout.

The run keeps `EVIDENCE/timing` and `EVIDENCE/captures` as separate Plasma
sessions with the same seed, density, speed, cadence, scene and tick window.
Timing writes `timing/capture-plan.tsv` for the capture replay, choosing an
actual timed publication nearest the window midpoint and preferring a tick
that every View painted. The capture replay enables `GALACTIC_CHAOS_CAPTURE=1`,
arms that exact tick, and captures only after all Views hold it; the capture
summary validates the held tick's exact native Star count against the timed
publication, plus quality and geometry. Archived unheld runs retain their
window-based summary validation. The summary reports publication rate and
p50/p95/p99/max intervals separately from each
View's distinct completed paint rate, intervals and quality. It also records
the seed, density, speed, service cadence, host, compositor (`kwin` and
`plasmashell` versions), the checkout's source git SHA and
`src/core/world.h` `kPhysicsVersion` explicitly labeled as checkout metadata,
the actual staged service SHA-256, and the Qt GPU/renderer line. The checkout
SHA is not claimed as the built binary revision.

An existing timing trace can be re-summarized for any sub-window without
starting Plasma:

```sh
python3 runtime/summarize-dense-plasma.py EVIDENCE survey 4 timing \
    --seed 8 --window 3100-3700
```

The summary command line is
`summarize-dense-plasma.py EVIDENCE SCENE OUTPUTS {timing|captures} [--seed SEED] [--window START:END] [--write-plan] [--allow-missing-images]`.
Without `--window` it uses the archived scene windows; without `--write-plan`
it does not modify the evidence directory. Requested ticks must be bracketed
by observed publications; a truncated trace is rejected with requested and
observed bounds, and the timing summary prints both. Capture summaries require
every referenced PNG to exist and be nonempty; pass `--allow-missing-images`
only to summarize historical archives whose PNGs were not retained. The
`--visual-parity`, `--supernova-parity` and `--supernova-live` modes remain
available for installed capture runs with one or two outputs.

## Staged Plasma visual parity (#43)

`runtime/plasma-visual-parity.sh` is the opt-in isolated staged-Plasma
visual-parity capture and check lane. It installs a build into a throwaway
prefix, starts a private `dbus-run-session` with KWin virtual Wayland outputs,
`plasmashell --no-respawn` and the staged WorldService under private `HOME` and
XDG trees, holds exact ticks, grabs real containment images, tears down only
its own process group, and finally runs `runtime/check-plasma-parity.py`.
It never touches the live desktop session. A green checker summary is not a
verification result; follow the manual inspection requirements below and the
evidence rules in [`VERIFICATION.md`](../VERIFICATION.md).

### Reference directory and #116 baseline

The original Viewer reference frames from
[#116](https://code.nachotek.com/NachoTek/galactic-chaos/pulls/116#issuecomment-7030)
remain unchanged in `.verification/reference116/`. The public read-only
evidence folder is
[Homecloud PR-116](https://homecloud.nachotek.com/s/i8zqDENim9ZM68L); the
cited archive
`bf3fbddd7db2c8f6d7170706942f17ad2ea17ac1/20270101T100114Z-8c7093cb/evidence.zip`
has SHA-256
`15cf143e4c163ae818842c42fac452696a4b9070d929d8f0c12b2319c455d816`
([download](https://homecloud.nachotek.com/s/i8zqDENim9ZM68L/download?path=%2Fbf3fbddd7db2c8f6d7170706942f17ad2ea17ac1%2F20270101T100114Z-8c7093cb&files=evidence.zip)).
Do not edit, overwrite or regenerate the original #116 frames in place.

The `survey` case requires the matched Q0 seed 24301 opening/developed Viewer
pair `seed24301-single/survey-120.png` and
`seed24301-single/survey-720.png`. Prepare the extended reference directory
`.verification/reference116-extended/` without altering the original, and
record the added files in its `frames.sha256`:

```sh
cp -a .verification/reference116 .verification/reference116-extended
# Generate the supplementary Viewer pair per docs/visual-baseline/README.md.
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
repo="$PWD"
mkdir -p build/baseline-captures
(
    cd build/baseline-captures
    xvfb-run -a -s '-screen 0 4096x1200x24' env \
        QT_QPA_PLATFORM=xcb QSG_RHI_BACKEND=opengl \
        LIBGL_ALWAYS_SOFTWARE=1 QT_SCALE_FACTOR=1 \
        timeout 900 "$repo/build/galactic-chaos-viewer" \
            --qml "$repo/docs/visual-baseline/Capture.qml" \
            --layout "$repo/runtime/viewer/layouts/baseline-1080p.json" \
            --scene survey --seed 24301 --density 1200 --quality 0
)
mkdir -p .verification/reference116-extended/seed24301-single
cp build/baseline-captures/survey-120.png \
   build/baseline-captures/survey-720.png \
   .verification/reference116-extended/seed24301-single/
(
    cd .verification/reference116-extended
    sha256sum seed24301-single/survey-120.png \
              seed24301-single/survey-720.png >> frames.sha256
)
```

The supplementary pair must come from the ordinary Survey workflow in
[`docs/visual-baseline/README.md`](../docs/visual-baseline/README.md):
physics version 8, 1920×1080 World, density 1200, Q0, `Capture.qml`, seed
24301, exact painted ticks 120 and 720. The extended reference directory keeps
every original #116 frame and includes all required files in `frames.sha256`.
The checker verifies those hashes, requires actual painted Q0, and compares
installed Plasma captures at ticks 120 and 720 against the matching
`seed24301-single` Viewer PNGs.

### Private configuration and invocation

Each case runs in its own private session with a temporary root and throwaway
`HOME`, `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_CACHE_HOME`,
`XDG_STATE_HOME` and mode-0700 `XDG_RUNTIME_DIR`, a private KWin Wayland socket,
`plasmashell --no-respawn`, and a manually started staged WorldService. The
build is installed into the temporary prefix and only the harness's children
are reaped. Do not run `plasmashell --replace`, kill live session processes or
write the real XDG directories.

Before selecting the wallpaper, the harness writes the private wallpaper
configuration entry `QualityPin=0` through Plasma's scripting API in config
group `['Wallpaper', 'org.nachotek.galactic-chaos', 'General']`. `QualityPin`
is intentionally not exposed in `configGeneral.qml`; it defaults to `-1`
(automatic) and accepts `-1..2`. Visual-parity runs pin Q0 and the checker
rejects any capture painted at another quality. Each run's `plan.json` records
the planned seed, density 1200, scene `survey`, speed, views and `quality: 0`;
`manifest.json` records physics version 8, the reference directory, checkout
SHA and staged service SHA-256.

At resolved quality 0 the wallpaper root sets `nativeObjectPixelScale: 1` so
the diffuse object surface renders at native output resolution; the full-size
#43 comparison showed that the half-resolution surface blurred event horizons
at Q0. Q1 and Q2 retain the 0.5 presentation scale, while the native point
batch and deep field always use full output resolution. The scale follows the
resolved active quality, so automatic quality remains enabled by default
(`QualityPin=-1`); pinning only selects a level.

```sh
bash runtime/plasma-visual-parity.sh --help
bash runtime/plasma-visual-parity.sh build runtime/evidence/visual-parity-43
bash runtime/plasma-visual-parity.sh build \
    runtime/evidence/visual-parity-survey-43 \
    --case survey --references .verification/reference116-extended
# Re-run only the checker over an existing evidence directory:
python3 runtime/check-plasma-parity.py \
    runtime/evidence/visual-parity-43 \
    --references .verification/reference116-extended
```

`--case` accepts a comma-separated subset of `survey`, `lifecycle`,
`passage`, `starburst`, `dust-poor`, `merger`, `seam`, `seam-motion` or `all`
(default). `--references DIR` defaults to `.verification/reference116-extended`;
`GC_VISUAL_PARITY_REFERENCES` overrides the default. The default references
directory requires the two-reference setup above; keep `.verification/`
untracked.

### Seam case versus seam-motion

- **`seam`** is a single-output 1920×1080 installed-Plasma capture at seed 8
  and ticks 3200, 3333, 3387 and 3568. Its comparisons use the unbroken
  single-output Viewer references `seed8-single/survey-{tick}.png`, not the
  split `seed8-seam-640/survey-dual-{tick}.png` files: each split Virtual
  output draws its own 1px Viewer frame and background layer, so the split
  capture is not byte-comparable to the single installed View at the seam.
  The original dual seam reference remains available for manual inspection.
  The checker also records that the seam reference compared a single
  1920×1080 World.
- **`seam-motion`** is a two-output 1920×1080 capture at seed 107 with Views at
  x=0 and x=1920. It holds tick 450 with body 16 straddling the x=1920 seam,
  takes a later decorative capture while still held at tick 450, and holds tick
  570 for galactic motion. The checker requires both Views to paint every held
  tick, the same body at the seam on both outputs, expected seam-crossing
  displacement, and drifting deep-field content in the decorative capture. It
  checks continuity and decorative drift rather than #116 reference PNGs.

### Manual inspection required

Do not claim verification from this lane's green summary, a generated
reference pair or an unrun/stale capture. Before citing a run, inspect:

- `host.txt`, `manifest.json`, each `runs/*/plan.json`, `service.log`,
  `plasmashell.log`, `config.log`, `calls.tsv`, `receipts.jsonl` and
  `topology.json` for the tested head, staged service SHA-256, private config,
  actual Q0 paint quality, no QML/import errors, matched topology, exact held
  ticks and clean teardown.
- The full-resolution containment PNGs against the matched Viewer PNGs at the
  same seed and ticks: seed 24301 survey ticks 120/720 (compact opening and
  developed gas with five seeded Galaxies), seed 8 passage/starburst, seed 126
  dust-poor, seed 897 merger, seed 8 seam, and seed 107 dual seam-motion.
  Correlation alone does not prove composition, cropping, Chrome, detail or
  absence of degradation; record every observed skip or failure.
- That `seam` used one unbroken 1920×1080 View and `seam-motion` used two
  1920×1080 Views, and that both seam-motion Views held the same ticks.
- That the supplementary seed 24301 pair was generated from the same physics
  version 8 Q0 checkout with `Capture.qml`, and that `frames.sha256` verifies
  while the original #116 frames remain unchanged.

Stage sanitized observations and any preview/evidence only as described in
[`VERIFICATION.md`](../VERIFICATION.md#pr-evidence), with the tested head and
environment recorded. Leave the PR unmerged if a required capture, inspection
or evidence check is missing.

## What each check means

- **pristine QML env** — `QML_IMPORT_PATH` and `QML2_IMPORT_PATH` are unset for
  the entire run. No build-tree fallback exists.
- **bundled module present** — the installed KPackage contains
  `contents/ui/imports/galacticchaos/qmldir` and `libgalacticchaosplugin.so`.
- **installed directory import** — `installed-import-probe.qml` runs offscreen
  from a directory whose `../package` symlink is the *installed* KPackage. It
  instantiates `WorldServiceClient`, `ScreenTopologySource`, `JsonTopologySource`
  and `TopologyModel`, all implemented in C++ in `src/qmlbridge`. If the plugin
  did not load those types would be unknown and the file would fail to compile;
  a copied `.so` cannot fake this.
- **package recognised** — `kpackagetool6 --list` against the isolated
  `XDG_DATA_HOME` lists `org.nachotek.galactic-chaos`.
- **selected** — Plasma's own `org.kde.PlasmaShell.wallpaper` reports the
  package as the current wallpaper plugin for the containment.
- **instantiated + QML module imported** — the wallpaper root's
  `WorldServiceClient` issues `Snapshot()` on the private bus. That call can
  only happen if the package QML was instantiated *and* the
  `org.nachotek.galacticchaos` C++ module was imported and ran.
- **activated path, no topology injection (activation phase)** — the private
  bus is started with the normal `.service` file in its own `XDG_DATA_HOME`.
  Nothing starts the service by hand: the wallpaper client's `SetTopology()`
  both activates it and supplies the real output union. The service's
  `topologyConfigured` must be true, its `views` must equal the probed outputs,
  and its World bounds must equal the union of the two nested outputs. The
  service is never given `--topology` or a topology environment.
- **authoritative topology** — every root logs
  `TOPOLOGY root screen='<name>' view=<id> rect=... dpr=... matched`, and no
  root logs `TOPOLOGY MISMATCH` or `has no matching output`.
- **per-view slicing (probe phase)** — `probe-worldservice.py` publishes known
  objects on both sides of the output seam and one straddling it;
  `check-slicing.py` asserts by pixel *coverage* that the left image contains
  only the left (red) objects, the right image only the right (green) objects,
  and that the seam (white) object appears on both sides at the same vertical
  position. Images are kept as evidence.
- **disjoint World slices (real phase)** — `image-world-overlap.py` maps every
  bright pixel of both real containment images back to World coordinates and
  intersects there. Correct views occupy disjoint World regions (0 % overlap);
  comparing at the same *local* pixel would be misleading because different
  objects can sit at the same local position in different views.
- **real-body seam crossing** — a fresh dual-1080p Survey World with seed
  107 holds render tick 450 (central mass 16 at `(1920.013, 858.254)`).
  Motion and pacing use seed 24301. Other geometries search live Frames for a
  central mass or black hole near the edge. The runner requires both Views to
  acknowledge painting the held tick and reads the same service render tick
  before and after capture. The pixel checker compares both edges against
  the reported body position. The search is bounded in wall time: the seeded
  reference hold has a 45 s budget for the 1× advance and paint, while other
  geometries keep the 65 s live-frame fallback search. A missing candidate is a
  skip, and unsuccessful capture attempts fail the check. See
  [#43](https://code.nachotek.com/NachoTek/galactic-chaos/issues/43) for the
  remaining installed visual observations.
- **startup speed (#22)** — the persisted `Speed` config is written through
  Plasma's scripting API (private config only), the nested shell is restarted,
  and the service's `speed` property must equal the persisted value without
  opening the settings page. Exactly one containment may log
  `TOPOLOGY startup speed=... applied`; the sibling logs
  `another containment is the writer`.
- **settings → service → pace** — `settings-probe.qml` loads the real
  `package/contents/ui/configGeneral.qml`, moves its config value, and the
  harness records persisted 4x startup and 20x settings-page readback plus
  repeated equal windows of live World (`worldElapsedUsec`), published
  (`elapsedUsec`), simulation-step/thread-CPU/discarded-backlog, process CPU
  and publication timing. The nested lane and `runtime/measure-plasma-pace.sh`
  use the same analyzer/classifier (`runtime/plasma_pace_analysis.py`) on the
  shared Linux `CLOCK_MONOTONIC` timeline. Both use two fixed 12 s dense
  measurement windows per speed by default (the matrix still accepts explicit
  `--window-seconds`/`--windows` diagnostic overrides, marked in its metadata,
  under the same criteria). Dense runs apply two additional guards while the
  sparse baseline keeps its original scaling/75% checks: every dense window
  must contain several publication commits (at least 4), and every intercommit
  gap — including the commits bracketing both window boundaries — must stay
  within 5.0 s. Missing same-speed commits before or after a dense window fail
  the dense bracket criterion instead of substituting a partial edge gap.
  Both harnesses wait (bounded at 12 s, beyond the 5 s gap bound, failing
  closed) for actual same-speed publication commits before collecting and
  after finishing each speed's window pair, before changing speed or stopping.
  The bound is derived from the observed capacity-limited dense cadence: 4x
  commit spacing measured 1.59–2.39 s, so 5.0 s is about 2.1× the worst
  measured gap; validate it on the capacity-limited runner. The analyzer
  reports commit timestamps, gaps, and wall/simulation endpoint lags so phase
  alignment is visible, and rejects a multi-second stall followed by a
  catch-up burst even if aggregate tracking still reaches 75%. The trusted
  Dense windows reject in-window publication rows whose recorded speed does
  not match the requested speed and require unique publication timestamps.
  The validator additionally rejects nested evidence whose real measured
  `windows.tsv` timestamps are not two 12–13 s windows per speed (monotonic
  duration at least exactly 12 s in integer nanoseconds, wall duration 12–13 s
  with 1 ms rounding allowance); matrix diagnostic overrides remain outside
  that trusted path. Dense capacity
  evidence requires the simulation thread itself to be saturated (measured
  advance step cost and capacity), live progress positive/non-collapsed, and
  publication tracking (>=75% aggregate); aggregate process CPU alone cannot
  pass. Sparse 4x→20x scaling is covered by
  `worldservice-speed` and the full pace matrix (baseline density 0 and dense
  density 1200, one and two 1920×1080 outputs, 4x warmup then real
  settings-page 20x).
- **visible motion** — the runner timestamps two captures of each View and
  records the live World state and the render tick painted by each View.
  At the default speed, the two Frames are five simulated seconds apart.
  `check-motion.py` matches a visible feature against its independently
  reported displacement in World coordinates. The score must improve over
  where the feature originally appeared. The decorative deep field can drift
  independently of the World, so it does not supply the expected displacement.
  Each run rejects an identical-frame pair. `--freeze-motion` holds the
  World at the first capture tick for both grabs and must fail the motion check.
- **screen names (real phase)** — `screen-names.txt` records kscreen-doctor and
  Qt's output names. Each wallpaper root's `TOPOLOGY` entry must name a View
  from the Qt report.

## Probes

- `output-probe.qml` — QtTest case reporting every screen name, logical size,
  DPR and origin visible from inside the nested session.
- `probe-worldservice.py` — deterministic World1 fixture service used only for
  the slicing proof (fixed objects, same frozen D-Bus protocol).
- `check-slicing.py` — pixel-coverage assertions for the probe containment
  images.
- `settings-probe.qml` — QtTest case that instantiates the installed settings
  page and asserts the multiplier reaches the running WorldService. The harness
  stages it next to a `package` symlink so its package-relative import resolves
  to the installed bundled module.
- `installed-import-probe.qml` — direct proof that the installed package's
  directory import loads the native plugin and registers its C++ types.
- `dbus-discovery-probe.sh` — disposable-bus investigation of a `.service` file
  that appears before vs after bus start (`ListActivatableNames`, activation
  result, reload). See `docs/runtime-verification.md`.
- `image-overlap.py` — same-local-pixel diagnostic (kept for comparison; not a
  slicing judgement).
- `image-world-overlap.py` — World-space intersection of two containment
  images; the real-phase slicing judgement.
- `real-seam-crossing.py` — holds a live render tick and verifies that both
  Views painted it before requesting the containment captures.
- `check-real-seam.py` — pixel assertion that the same real body appears in
  both containment images at the same y.
- `self-test.sh` — negative test for the durable-verdict contract: one injected
  failure must produce a non-zero exit and `RESULT: FAIL` in `summary.txt`.
- `measure-plasma-pace.sh` — #66 staged Plasma pace matrix: staged KPackage,
  one/two 1920×1080 DPR1 virtual outputs, baseline (`--density 0`) and dense
  (`--density 1200`) survey, persisted 4× warmup, real settings page 20×,
  two fixed 12 s equal windows per speed by default, and per-run
  `analysis.json`/`analysis.txt` from `analyze-plasma-pace.py`
  (live/published progress, simulation-step CPU and capacity, discarded
  backlog, process CPU, publication cadence/lag plus commit timestamps,
  intercommit gaps and endpoint lags, public diagnostics). Explicit
  `--window-seconds`/`--windows` overrides remain diagnostic options and are
  recorded as `diagnostic: true` without weakening the shared criteria. It
  rejects empty/unknown/duplicate case inventories and unsafe/reused evidence
  directories, validates teardown proof, and aborts further cases if cleanup
  fails. It uses the same private-session isolation and bounded teardown
  rules as the nested harness.
- `plasma-pace-monitor.py` — CLOCK_MONOTONIC/CPU sampler and asynchronous
  `Properties.GetAll` diagnostics used by the pace matrix and nested lane.
- `analyze-plasma-pace.py` — CLI wrapper over `plasma_pace_analysis.py`,
  the shared analyzer/classifier used by the matrix and nested lane.
- `plasma_pace_analysis.py` — shared finite-window monotonic analysis and
  classification (settings/readback 4x then 20x, public diagnostics,
  simulation advance capacity, publication tracking >=75%, commit count and
  bounded-gap evidence including window boundaries, sparse scaling and dense
  capacity-limited rules).
- `plasma-pace-negative-control.py` — repeatable synthetic negative controls
  proving a flat/slow non-saturated dense run (even with high process CPU), a
  0.01→0.01 run, a publication-stalled baseline, and missing advance proof are
  rejected while a saturated dense positive control passes.
- `measure-paced-frames.sh` — #16 frame-pacing lane: builds
  `galactic-chaos-frame-probe` from `frameprobe.cpp`, starts a private nested
  compositor per size, and measures `QQuickWindow::frameSwapped` intervals of
  the shipped `ComposedRenderer` for 30 s after a 3 s warm-up. Not part of
  `nested-plasma-check.sh`.
- `frameprobe.cpp --animate` — the animated mode of the same probe: generates
  a real `galactic::World` from the outputs' topology, advances it on the
  shipped 30 Hz publish cadence, feeds `buildViewModel()` output to the shipped
  composition, and reports per-view displacement plus a determinism
  self-check. No bus and no service required.
- `check-motion.py` — two-frame pixel assertion (lit-pixel turnover and
  out-of-place displacement) used by the harness's visible-motion phase.
- `fixtures/scene-69.json` — real service `Snapshot()` fixture (seed 24301,
  tick 1002): 81 objects, 69 stars, 3 clouds, 9 central masses.

See `docs/runtime-verification.md` for the recorded results and the exact list
of what is and is not proven.
