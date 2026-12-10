# Project-owned QML extension module (Ticket #19 slice 2)

`org.nachotek.galacticchaos` 1.0 is the C++/QtDBus bridge used by the wallpaper
package. It exists because this host has Qt6DBus in C++ but **no QtDBus QML
module** (`/usr/lib/qt6/qml` has no `dbus` directory); `import QtDBus` from QML
is therefore not available.

## Types

- `WorldServiceClient` — QML-usable D-Bus client for the frozen WorldService v1
  protocol. Properties: `status` (`Disconnected`/`Connecting`/`Ready`), `tick`,
  `elapsedUsec`, `revision`, `objects` (list of object maps, each with a stable
  string `id`), `cursor`, `lastError`, `serviceName`. Signals: the matching
  `*Changed` signals. Methods: `start()`, `stop()`, `refresh()` (Snapshot),
  `catchUp()` (QueryDelta from `cursor`). A `QDBusServiceWatcher` resets the
  cursor and refetches a Snapshot whenever the well-known name owner changes
  (service start/restart). Nested `a{sv}`/`av` payloads are decoded through
  `dbusdecode.cpp`, reusing the pattern proven in
  `tests/worldservice-client-cpp.cpp`. Since the additive v1.1 lifecycle
  extension (#24) a delta change may carry `removed: true`; the client drops
  that object and emits `objectsChanged()`, so a supernova, a dissipated black
  hole or a Big Bang restart removes objects from an already-connected client
  without waiting for a Snapshot. Object `kind` values include `star`,
  `central`, `nebula`, `supernova-remnant` and `blackhole`, each with
  `x`/`y`/`radius`/`brightness`/`r`/`g`/`b`.
- `TopologySource` (abstract) — explicit, injectable output-topology ingestion
  interface; `outputs()` returns a complete view set and `outputsChanged()`
  signals a change.
- `JsonTopologySource` — **provisional** provider fed from QML/JSON. Not
  authoritative compositor topology; see below.
- `TopologyModel` — output snapshots → union world bounds (gaps preserved),
  World↔local transforms, half-open per-view clips, and atomic updates (one
  `viewsChanged()`/`boundsChanged()` pair per change). Object coordinates are
  World-space values owned by `WorldServiceClient`; topology changes never
  mutate them.

## Topology provider status: provisional

The Ticket 2 verdict selects KWin's `KWin::Output` as authority. That API is
not reachable from wallpaper QML, and this package has no supported injection
hook. KScreen C++ headers *are* installed here (`/usr/include/KF6/KScreen`,
CMake package `KF6Screen`), but KScreen is a configuration-snapshot API
(`KScreen::GetConfigOperation`), which the Ticket 2 verdict explicitly rejected
as runtime authority, and it cannot be exercised headlessly in this
environment. Implementing it would ship an unverified, second-class geometry
source behind a false claim.

Therefore **only the JSON/QML-settable provider ships**, clearly marked
provisional in code. It accepts:

```json
[{ "id": "DP-1", "x": 0, "y": 0, "width": 1920, "height": 1080, "dpr": 1.0 }]
```

`x`/`y` may be negative; `w`/`h` are accepted as aliases; invalid entries are
dropped (never clamped). A future slice can implement `TopologySource` over a
supported Plasma/KWin bridge without changing `TopologyModel` or the wallpaper.

## Install layout

The plugin library installs to `${KDE_INSTALL_QMLDIR}/org/nachotek/galacticchaos`
together with its `qmldir`, separate from the wallpaper KPackage data
(`${KDE_INSTALL_DATADIR}/plasma/wallpapers/...`) per the Ticket 1 verdict.
