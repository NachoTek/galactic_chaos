# Galactic Chaos

A native KDE Plasma 6 wallpaper that simulates one continuous World across all
monitors. A small C++/Qt-free simulation core owns the state, a session-bus
`WorldService` publishes changes at ~30 Hz, and the wallpaper package is a thin
QML client that projects the World through a signed-logical topology model and
clips one half-open slice per output.

Status: engine and packaging are complete and exercised in a disposable nested
Plasma session (51/51 checks). Visual polish, real-GPU frame-rate proof, HiDPI
rasterisation and the endgame tuning are still open — see
[`docs/runtime-verification.md`](docs/runtime-verification.md),
[`docs/render-performance.md`](docs/render-performance.md) and
[`docs/qa/2026-12-10-compliance-matrix.md`](docs/qa/2026-12-10-compliance-matrix.md).

## Requirements

- KDE Plasma 6 (the QML contract floor is 6.0; host and CI testing today is on
  Plasma 6.8.4).
- Qt 6 with Core, DBus, Gui, Qml, Quick, QuickTest; KDE Extra CMake Modules
  (`ECM`); `kpackagetool6`; a C++17 compiler.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure     # 33/33 on a Plasma host, 31/31 on Plasma-free CI
```

The host test count is 33 because `render-mainload` (package-root QML load, needs
the Plasma QML module) and ECM's `appstreamtest` are registered only where Plasma
and appstream are installed; CI registers 31. Neither count is meant to change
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
| QML module `org.nachotek.galacticchaos` | `${prefix}/lib/qml/org/nachotek/galacticchaos/` |

The activation file's `Exec=` is the absolute installed path
(`@CMAKE_INSTALL_PREFIX@/@CMAKE_INSTALL_BINDIR@/galactic-chaos-worldservice`), so
a relocated prefix stays consistent by construction.

### User-prefix install (no root)

For a single-user install, point the prefix at `~/.local`. Everything then lands
in the user data dirs: package in `~/.local/share/plasma/wallpapers/…`,
activation file in `~/.local/share/dbus-1/services/…`, binary in `~/.local/bin`,
QML module in `~/.local/lib/qml`.

```bash
cmake -S . -B build-local -DCMAKE_INSTALL_PREFIX="$HOME/.local" \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-local -j"$(nproc)"
cmake --install build-local
```

`~/.local/bin` must be on `PATH` for the ordinary `Exec` to resolve, and the
session bus must find `~/.local/share/dbus-1/services` (it does by default:
`$XDG_DATA_HOME`). A relocated prefix only needs those two facts to hold.

### KPackage-only install (no CMake)

The wallpaper package itself can be installed without building anything:

```bash
kpackagetool6 --type=Plasma/Wallpaper --install package/
```

That covers only the QML package; the WorldService binary, its D-Bus activation
file and the `org.nachotek.galacticchaos` QML module still come from
`cmake --install`. Without them the wallpaper stays on its static placeholder
(no WorldService ⇒ the client never reaches `Ready`).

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

## Verify

```bash
ctest --test-dir build --output-on-failure      # unit/integration suites
./runtime/nested-plasma-check.sh --outputs 2    # disposable nested Plasma, 51/51 checks
```

The nested harness re-execs under `dbus-run-session`, builds into
`runtime/build`, installs into `runtime/stage`, starts a private
`kwin_wayland --virtual` + `plasmashell --no-respawn`, and tears down only its
own process groups. It never writes to the real config/data trees.

## Uninstall

The install is plain files, with no package-manager database entry. Remove the
four artefacts for the prefix you installed into:

```bash
PREFIX=/usr            # or "$HOME/.local"
sudo rm -rf "$PREFIX/share/plasma/wallpapers/org.nachotek.galactic-chaos"
sudo rm -f  "$PREFIX/share/dbus-1/services/org.nachotek.GalacticChaos.WorldService.service"
sudo rm -rf "$PREFIX/lib/qml/org/nachotek/galacticchaos"
sudo rm -f  "$PREFIX/bin/galactic-chaos-worldservice"
```

`kpackagetool6 --type=Plasma/Wallpaper --remove org.nachotek.galactic-chaos`
removes just the KPackage (equivalent to the first `rm`).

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
