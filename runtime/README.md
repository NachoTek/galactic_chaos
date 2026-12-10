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

# #16 presented-frame pacing of the composed renderer (3 sizes x real/stress)
runtime/measure-paced-frames.sh
```

The build is isolated from `$REPO/build` (which other work may have configured
with another prefix). `KDE_INSTALL_QMLDIR=lib/qml` and
`KDE_INSTALL_DATADIR=share` are installed **relative to the stage prefix**, so
nothing can land in `/usr`.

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
| `worldservice.log` | real service banner (`topology=`, `seed=`, `speed=`) |
| `activation-views.txt` | activated service's Snapshot views + World bounds (no topology injected) |
| `dbus-monitor.log` | every `World1` method call (Snapshot, QueryDelta, SetSpeed) |
| `kpackagetool-list.log` | `kpackagetool6 --type=Plasma/Wallpaper --list` in the isolated data dir |
| `containment-<screen>.png` | real containment images, grabbed by Plasma itself |
| `real-seam.txt`, `real-seam.log` | the real simulated body chosen for the seam crossing: id, kind, tick, world x/y, offset, held speed |
| `real-seam-<screen>.png` | the two real containment images captured at that frozen tick |
| `real-seam-pixels.log` | per-side pixel counts, peaks, centroids and the same-y assertion |
| `settings-probe.log` | the settings-page test run |

## What each check means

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
- **real-body seam crossing (acceptance evidence)** — the probe-phase slicing
  proof uses *fixture* objects. `real-seam-crossing.py` instead fast-forwards
  the live, seeded World with the service's own `SetSpeed` (the same additive
  method the debug settings page uses) until a real simulation body — a star,
  central mass or black hole published by the one World — is closing on the
  seam and within a few pixels of it. It drops the speed to a near-freeze, and
  the harness grabs both containment images at that tick.
  `check-real-seam.py` then asserts by pixels that the body's sliver is drawn
  at the right edge of the left view and at the left edge of the right view, at
  the same y, matching the World y the service reported. The seam is crossed by
  *bounds overlap*: the star layer draws anything whose glow extent overlaps a
  view, each Canvas clipping to its own half-open rectangle, so the two slivers
  are two halves of one body. The search window is bounded in *simulated*
  seconds; if no body enters the band the check records `SKIP` with the reason
  and never invents a pass.
- **startup speed (#22)** — the persisted `Speed` config is written through
  Plasma's scripting API (private config only), the nested shell is restarted,
  and the service's `speed` property must equal the persisted value without
  opening the settings page. Exactly one containment may log
  `TOPOLOGY startup speed=... applied`; the sibling logs
  `another containment is the writer`.
- **settings → service → pace** — `settings-probe.qml` loads the real
  `package/contents/ui/configGeneral.qml`, moves its config value, and the
  harness observes the service's `speed` property and the measured
  simulated-seconds-per-wall-second before and after.

## Probes

- `output-probe.qml` — QtTest case reporting every screen name, logical size,
  DPR and origin visible from inside the nested session.
- `probe-worldservice.py` — deterministic World1 fixture service used only for
  the slicing proof (fixed objects, same frozen D-Bus protocol).
- `check-slicing.py` — pixel-coverage assertions for the probe containment
  images.
- `settings-probe.qml` — QtTest case that instantiates the settings page and
  asserts the multiplier reaches the running WorldService.
- `image-overlap.py` — same-local-pixel diagnostic (kept for comparison; not a
  slicing judgement).
- `image-world-overlap.py` — World-space intersection of two containment
  images; the real-phase slicing judgement.
- `real-seam-crossing.py` — fast-forwards the live seeded World with
  `SetSpeed` until a real published body straddles the seam, freezes it, and
  prints the chosen object's id/tick/world coordinates as key=value evidence.
- `check-real-seam.py` — pixel assertion that the same real body appears in
  both containment images at the same y.
- `self-test.sh` — negative test for the durable-verdict contract: one injected
  failure must produce a non-zero exit and `RESULT: FAIL` in `summary.txt`.
- `measure-paced-frames.sh` — #16 frame-pacing lane: builds
  `galactic-chaos-frame-probe` from `frameprobe.cpp`, starts a private nested
  compositor per size, and measures `QQuickWindow::frameSwapped` intervals of
  the shipped `ComposedRenderer` for 30 s after a 3 s warm-up. Not part of
  `nested-plasma-check.sh`.
- `fixtures/scene-69.json` — real service `Snapshot()` fixture (seed 24301,
  tick 1002): 81 objects, 69 stars, 3 clouds, 9 central masses.

See `docs/runtime-verification.md` for the recorded results and the exact list
of what is and is not proven.
