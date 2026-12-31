# Galactic Chaos

A native KDE Plasma 6 wallpaper that simulates one continuous World across all
monitors. A small C++/Qt-free simulation core owns the state, a session-bus
`WorldService` publishes changes at ~30 Hz, and the wallpaper package is a thin
QML client that projects the World through a signed-logical topology model and
clips one half-open slice per output.

Status: engine and packaging are complete and exercised in a disposable nested
Plasma session (66/66 checks). Visual polish, real-GPU frame-rate proof, HiDPI
rasterisation and the endgame tuning are still open — see
[`docs/runtime-verification.md`](docs/runtime-verification.md),
[`docs/render-performance.md`](docs/render-performance.md) and
[`docs/qa/2026-12-10-compliance-matrix.md`](docs/qa/2026-12-10-compliance-matrix.md).

## Headless engine

Configure and test the C++17 engine without Qt or KDE.

```sh
cmake -S . -B build-core -DGALACTIC_CORE_ONLY=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-core --parallel
ctest --test-dir build-core --output-on-failure
```

A client links `galactic-core`, supplies World geometry and a seed, advances the
simulation, and consumes a complete Frame in World coordinates.

```cpp
#include "core/viewmodel.h"

auto world = galactic::World::generate(galactic::WorldGeometry::rectangle(1920, 1080), 42);
world.step();
auto frame = galactic::buildViewModel(world);
```

The [Viewer](runtime/viewer/README.md) is an in-process proof-of-concept client.
Plasma and the Viewer derive their default World geometry from display
coverage. A standalone client can choose its World size independently of the
window it renders into.

## Requirements

- KDE Plasma 6 (the QML contract floor is 6.0; host and CI testing today is on
  Plasma 6.8.4).
- Qt 6 with Core, DBus, Gui, Qml, Quick, QuickTest; KDE Extra CMake Modules
  (`ECM`); `kpackagetool6`; a C++17 compiler.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure     # 75/75 on a Plasma host, 73/73 on Plasma-free CI
```

The host test count is 75 because `render-mainload` (package-root QML load, needs
the Plasma QML module) and ECM's `appstreamtest` are registered only where Plasma
and appstream are installed; CI registers 73. Neither count is meant to change
silently: `ci.yml` guards the list.

## Install

### Default prefix is `/usr`

With no `-DCMAKE_INSTALL_PREFIX`, KDE's `KDEInstallDirs6` resolves the prefix to
`/usr` (not `/usr/local`). Verified on this tree:

```bash
cmake -S . -B build && grep CMAKE_INSTALL_PREFIX build/CMakeCache.txt
# CMAKE_INSTALL_PREFIX:PATH=/usr
```

`sudo cmake --install build` therefore installs, for the default prefix:

| Artefact | Path |
|---|---|
| WorldService executable | `${prefix}/bin/galactic-chaos-worldservice` → `/usr/bin/galactic-chaos-worldservice` |
| D-Bus activation file | `${prefix}/share/dbus-1/services/org.nachotek.GalacticChaos.WorldService.service` → `/usr/share/dbus-1/services/...` |
| Wallpaper KPackage | `${prefix}/share/plasma/wallpapers/org.nachotek.galactic-chaos/` |
| Bundled QML module | `${prefix}/share/plasma/wallpapers/org.nachotek.galactic-chaos/contents/ui/imports/galacticchaos/` (`qmldir` + `libgalacticchaosplugin.so`) |
| External QML module (optional) | `${prefix}/lib/qml/org/nachotek/galacticchaos/` |

The wallpaper package is **self-contained**: the native Qt module the wallpaper
needs is installed *inside* the KPackage at
`contents/ui/imports/galacticchaos/`, and `contents/ui/main.qml` and
`contents/ui/configGeneral.qml` import it with a package-relative directory
import (`import "imports/galacticchaos"`). Qt resolves that against the package
directory itself, so neither a user-prefix install nor a system install needs
`QML_IMPORT_PATH`/`QML2_IMPORT_PATH`, a wrapper script, or root.

The same plugin is still also installed under `${prefix}/lib/qml/org/nachotek/
galacticchaos/` as the classic URI module (`import org.nachotek.galacticchaos
1.0`) for external consumers and the build-tree integration tests. The package
uses only the directory import, so a single QML engine never imports both and
cannot double-register the types.

The activation file's `Exec=` is the absolute installed path
(`@CMAKE_INSTALL_PREFIX@/@CMAKE_INSTALL_BINDIR@/galactic-chaos-worldservice`), so
a relocated prefix stays consistent by construction.

### User-prefix install (no root)

For a single-user install, point the prefix at `~/.local`. Everything then lands
in the user data dirs: package in `~/.local/share/plasma/wallpapers/…`,
activation file in `~/.local/share/dbus-1/services/…`, binary in `~/.local/bin`,
and the classic URI module in `~/.local/lib/qml` (the module the package needs is
also bundled inside the package directory).

```bash
cmake -S . -B build-local -DCMAKE_INSTALL_PREFIX="$HOME/.local" \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-local -j"$(nproc)"
cmake --install build-local
```

There is no QML environment to set: the package imports its bundled module with
a package-relative directory import, which Qt resolves without searching any
import path. The only remaining facts a relocated prefix needs are that
`~/.local/bin` is on `PATH` (so the activation file's `Exec` resolves) and that
the session bus finds `~/.local/share/dbus-1/services` (it does by default via
`$XDG_DATA_HOME`). No root and no `/usr` write are involved.

If the package was installed while the session bus was already running, a bare
`.service` file may not be in that bus's activatable set yet. `dbus-daemon`
1.16 re-scans the service directory on an activation request (so the call can
still succeed), but `ListActivatableNames` stays stale until a reload
(`kill -HUP <bus-pid>`); a `dbus-broker` session activates through systemd units
and wants a `systemctl --user daemon-reload`/re-login. See
`docs/runtime-verification.md` ("Late D-Bus activation files") and
`runtime/dbus-discovery-probe.sh` for the measured behaviour. A fresh login
always sees the file.

### KPackage-only install (no CMake)

The wallpaper package itself can be installed without building anything:

```bash
kpackagetool6 --type=Plasma/Wallpaper --install package/
```

That covers only the QML package. It **cannot** produce a working wallpaper on
its own: the native module (`contents/ui/imports/galacticchaos/libgalacticchaosplugin.so`)
is a build artefact and is not present in the source `package/` directory, so the
package-relative import in `main.qml` fails to resolve and the wallpaper root does
not load (it does not fall back to the static placeholder, because the import
error is at compile time). The WorldService binary, its D-Bus activation file and
that plugin still come from `cmake --install`. Use `kpackagetool6 --install` only
to inspect/iterate on QML, not as an install path.

### Test-drive without a Plasma session

`galactic-chaos-viewer` — built by the normal configure, **not installed** —
shows the wallpaper's shipped composition in a normal window against a virtual
multi-monitor arrangement (up to 6 outputs, KScreen-style dragging, live
speed/seed/layout controls). The World is in-process, so no bus and no
service: the desktop wallpaper is never touched. See
`runtime/viewer/README.md`.

```bash
cmake --build build --target galactic-chaos-viewer
./build/galactic-chaos-viewer                      # choose Arrangement or Single-window
# bare name: resolved against saved layouts, then runtime/viewer/layouts/
./build/galactic-chaos-viewer --layout dual-4k-seam
./build/galactic-chaos-viewer --single-window      # paused at tick zero
```

### Enable it

Desktop UI: *Right-click desktop → Configure Desktop and Wallpaper → Wallpapers →
Galactic Chaos*.

Scripting alternative for a disposable session only:

```bash
gdbus call --session --dest org.kde.plasmashell --object-path /PlasmaShell \
    --method org.kde.PlasmaShell.evaluateScript \
    'var all = desktops(); for (var i = 0; i < all.length; ++i) { all[i].wallpaperPlugin = "org.nachotek.galactic-chaos"; }'
```

(`qdbus6` works too where it is installed; the nested harness itself uses
`gdbus`.)

Do not restart your live `plasmashell` with `--replace` for this project; the
nested harness exists precisely so that is never necessary.

### Service activation

The wallpaper does not start the service by hand. The first client to become
`Ready` calls `SetTopology()` with its output union, and the session bus activates
`galactic-chaos-worldservice` through the installed `.service` file. A normally
activated service has no topology from argv/env, so it defers World generation
until that call and exits with a logged failure if none arrives within 10 s. All
Plasma processes that must share a World need the same `DBUS_SESSION_BUS_ADDRESS`
(i.e. the same login session).

To run it by hand for debugging:

```bash
galactic-chaos-worldservice --topology-json \
  '[{"id":"DP-1","x":0,"y":0,"w":1920,"h":1080,"dpr":1},{"id":"DP-2","x":1920,"y":0,"w":1920,"h":1080,"dpr":1}]'
```

Common flags: `--seed`, `--speed`, `--publish-hz`, `--log-ticks`,
`--default-topology` (test/benchmark fixture only, never a silent fallback).

The activated service defaults to Survey at density 1200× (41,472 initial
Stars on one 1920×1080 output, capped at 84,000). The Viewer defaults to seed
24301 for repeatable runs.
The wallpaper uses the same native Qt Quick Star batch as the Viewer, loads the
packaged Galaxy and deep-field textures, and generates seeded Nebula textures
procedurally. For a disposable session, the service accepts the Viewer's
`--scene survey`, `--seed N` and `--density N` arguments. Survey is the only
scene; the scripted Passage, Merger, Starburst and Starburst-poor presets are
retired. Use `--density 0` for the earlier sparse survey. The dense service
defaults to a 5 Hz publication target and retains four published deltas. The
wallpaper receives native Star points and the objects used by its Canvas
layers. The full Snapshot and QueryDelta methods remain available to other
clients. A normally launched service without an explicit seed selects and logs
a fresh seed. `--publish-hz` overrides the target for measurements.

## Verify

```bash
ctest --test-dir build --output-on-failure      # unit/integration suites
./runtime/nested-plasma-check.sh --outputs 2    # disposable nested Plasma, 66/66 checks
```

The nested harness re-execs under `dbus-run-session`, builds into
`runtime/build`, installs into `runtime/stage`, starts a private
`kwin_wayland --virtual` + `plasmashell --no-respawn`, and tears down only its
own process groups. It never writes to the real config/data trees.
`QML_IMPORT_PATH` and `QML2_IMPORT_PATH` are unset for the whole run: the
installed package loads its bundled module through the package-relative
directory import, and the run fails if it has to rely on an import path.

## Uninstall

The install is plain files, with no package-manager database entry. Remove the
four artefacts for the prefix you installed into:

```bash
PREFIX=/usr            # or "$HOME/.local"
sudo rm -rf "$PREFIX/share/plasma/wallpapers/org.nachotek.galactic-chaos"   # package + bundled module
sudo rm -f  "$PREFIX/share/dbus-1/services/org.nachotek.GalacticChaos.WorldService.service"
sudo rm -rf "$PREFIX/lib/qml/org/nachotek/galacticchaos"                    # classic URI module
sudo rm -f  "$PREFIX/bin/galactic-chaos-worldservice"
```

The first `rm` also removes the package-embedded module at
`contents/ui/imports/galacticchaos/`; the third removes only the external URI
copy. `kpackagetool6 --type=Plasma/Wallpaper --remove
org.nachotek.galactic-chaos` removes just the KPackage (equivalent to the first
`rm`).

Then switch every containment to another wallpaper in the UI (*Configure Desktop
and Wallpaper*) before removing the files, so no containment is left pointing at
a missing plugin. A stale
`[Containments][N][Wallpaper][org.nachotek.galactic-chaos]` group may remain in
`~/.config/plasma-org.kde.plasma.desktop-appletsrc`; Plasma ignores it once the
wallpaper is changed and it is harmless to delete by hand.

The service keeps no state on disk — no files, caches or database — so removing
the files is a complete uninstall. Stop a running instance with
`pkill -x galactic-chaos-worldservice`; it is re-activated on demand only while
its `.service` file exists.

## Repository layout

| Path | Contents |
|---|---|
| `src/core/` | Qt-free deterministic simulation core (`galactic-core`) |
| `src/worldservice/` | session-bus service + simulation adapter |
| `src/qmlbridge/` | QML module `org.nachotek.galacticchaos` (client, topology) |
| `package/` | Plasma wallpaper KPackage |
| `runtime/` | disposable nested-Plasma and frame-pacing harnesses |
| `docs/` | spec, ADRs, runtime/performance evidence, QA matrix |

## Documentation

- [`docs/spec.md`](docs/spec.md) — implementation spec and ticket verdicts.
- [`docs/runtime-verification.md`](docs/runtime-verification.md) — nested Plasma proof.
- [`docs/render-performance.md`](docs/render-performance.md) — frame pacing (#16).
- [`docs/perf/`](docs/perf/) — committed pacing artefacts with raw data.
- [`docs/adr/`](docs/adr/) — accepted architecture decisions.
- [`docs/qa/`](docs/qa/) — independent compliance matrix and its open items.
- [`GLOSSARY.md`](GLOSSARY.md) — domain vocabulary.
