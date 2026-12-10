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

Exit status is 0 only when every check passed. Evidence lands in
`runtime/evidence/<UTC timestamp>/` (git-ignored):

| file | contents |
| --- | --- |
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
- `measure-paced-frames.sh` — #16 frame-pacing lane: builds
  `galactic-chaos-frame-probe` from `frameprobe.cpp`, starts a private nested
  compositor per size, and measures `QQuickWindow::frameSwapped` intervals of
  the shipped `ComposedRenderer` for 30 s after a 3 s warm-up. Not part of
  `nested-plasma-check.sh`.
- `fixtures/scene-69.json` — real service `Snapshot()` fixture (seed 24301,
  tick 1002): 81 objects, 69 stars, 3 clouds, 9 central masses.

See `docs/runtime-verification.md` for the recorded results and the exact list
of what is and is not proven.
