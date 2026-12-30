# Project-owned QML extension module (Ticket #19 slice 2)

`org.nachotek.galacticchaos` 1.0 is the C++/QtDBus bridge used by the wallpaper
package. It exists because this host has Qt6DBus in C++ but **no QtDBus QML
module** (`/usr/lib/qt6/qml` has no `dbus` directory); `import QtDBus` from QML
is therefore not available.

## Types

- `WorldServiceClient` — QML-usable D-Bus client for the frozen WorldService v1
  protocol. Properties: `status` (`Disconnected`/`Connecting`/`Ready`), `tick`,
  `elapsedUsec`, `revision`, `objects` (list of object maps, each with a stable
  string `id`), `frame`, `cursor`, `lastError`, `serviceName`. Signals: the matching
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
- `JsonTopologySource` — JSON/QML-settable provider used for tests and fixtures
  (not authoritative compositor topology).
- `ScreenTopologySource` — in-process authoritative provider for the
  `plasmashell` process (#14/#19): reads `QGuiApplication::screens()` (name,
  logical geometry, DPR) and refreshes atomically on screen add/remove,
  geometry, DPI/size and orientation changes. It also exposes the single-writer
  election used for the persisted startup speed (#22).
- `TopologyModel` — output snapshots → union world bounds (gaps preserved),
  World↔local transforms, half-open per-view clips, and atomic updates (one
  `viewsChanged()`/`boundsChanged()` pair per change). Object coordinates are
  World-space values owned by `WorldServiceClient`; topology changes never
  mutate them.

The read-only `WorldServiceClient.frame` is null until a Frame is available.
Each `frameChanged()` publishes `{canvasObjects, tick, starPoints?}` as one
value. The optional binary `starPoints` selects the native renderer even when
empty. The bridge assembles ordinary Frames from snapshots and deltas, and
coalesces queued dense inline and FD signals to the newest complete Frame.
Clock-only changes update the service clock while leaving the Frame and its
publication tick intact.

## Topology provider: in-process QScreen

The Ticket 2 verdict selected KWin's `KWin::Output` as the ideal authority, but
that API is not reachable from wallpaper QML and this package has no supported
injection hook. The practical authority available *inside the shell process* is
Qt's own screen model: `plasmashell` is a Wayland client, and
`QGuiApplication::screens()` reports every compositor output with the same
logical geometry and DPR Qt Quick uses to lay out the containment. The wallpaper
roots therefore derive their view set from `ScreenTopologySource`; each root
matches its own output by `Screen.name` and draws only that half-open rect.

This is deliberately not a fallback to the World origin: if no output matches,
the root renders nothing and logs `TOPOLOGY ... has no matching output`. The
containment's own `Screen.name`/`width`/`height`/`devicePixelRatio` are
cross-checked against the matching snapshot and any disagreement is logged as
`TOPOLOGY MISMATCH`.

`JsonTopologySource` remains for unit tests, fixtures and any future bridge that
implements `TopologySource` without changing `TopologyModel` or the wallpaper.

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
