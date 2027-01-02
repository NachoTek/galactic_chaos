# Galactic Chaos wallpaper — implementation spec draft

## Problem and solution
Deliver a native Plasma 6 wallpaper package in C++/Qt Quick. The initial package is a deliberately minimal build/install proof and draws a static placeholder World; it is not the simulation.

## Domain and decisions
Use the terms in `GLOSSARY.md`. ADRs 0001–0004 are accepted: native wallpaper plugin; C++ and Qt Quick; one continuous World across monitors; finite cosmic-dust budget with black-hole endgame.

## User stories
- As a Plasma user, I can select Galactic Chaos as a wallpaper without a standalone window.
- As a user with multiple displays, I ultimately see one World spanning those displays, not unrelated per-display simulations.
- During this scaffold, I see a recognizable static placeholder, while actual multi-display continuity remains unproven.

## Implementation decisions
- Use KPackage structure `Plasma/Wallpaper`, package metadata ID `org.nachotek.galactic-chaos`, QML root `Plasma::WallpaperItem`.
- Qt Quick draws the placeholder. C++ builds a Qt QML extension module that registers `WallpaperItem` (the runtime-provided root type) for the package QML.
- CMake install prefix defaults to `/usr` (KDE's `KDEInstallDirs6`, resolved in a pristine configure — not `/usr/local` as an earlier draft of this line claimed); build/install can override with `-DCMAKE_INSTALL_PREFIX=...`, e.g. `$HOME/.local` for a rootless install. See `README.md` for the full install/uninstall recipe.
- No settings, simulation loop, persistence, shader, or live desktop activation in this slice.

## Verification plan
- Configure and build with the machine's KDE/Qt development packages.
- Install into an isolated prefix; verify KPackage recognizes the installed package and its metadata.
- Do not activate or change the user's wallpaper. Full runtime loading and multi-monitor behavior require a disposable/test Plasma session.

## Ticket 1 API / packaging verdict (research; host Plasma 6.8.4)

**Supported baseline:** declare Plasma 6.0 as the compatibility floor only for the documented wallpaper QML contract (`WallpaperItem` is a Plasma-provided QML type since Plasma 6.0). This is a project policy, not proof that this package has been tested on every 6.x release. Validate against the oldest supported runtime in CI before claiming compatibility. This host runs Plasma 6.8.4, Qt 6.12 and ECM 6.32 (corrected 2026-12-10: this line said 6.8.3; `plasmashell`/`kwin` report 6.8.4).

**Package versus code plugin:** A normal wallpaper is a QML KPackage: `KPackageStructure: Plasma/Wallpaper`, `metadata.json`, and `contents/ui/main.qml`, installed to `${KDE_INSTALL_DATADIR}/plasma/wallpapers/<plugin-id>` (system runtime path `/usr/share/plasma/wallpapers`; user path `~/.local/share/plasma/wallpapers`). `WallpaperItem` is supplied by Plasma; importing `org.kde.plasma.wallpaper 2.0` is incorrect for the supported documented import. Use `import org.kde.plasma.plasmoid` and `WallpaperItem {}` as the root, as the installed `org.kde.image` example does. No project C++ wallpaper module is required for QML-only rendering.

C++ is appropriate only for additional functionality implemented by this project (simulation model, exposed QML types, etc.). Such a QML extension module registers its *own* URI/types via `QQmlExtensionPlugin` + `Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)` / `qmlRegisterType`; it does not register Plasma's `WallpaperItem`. Install that module and `qmldir` under `${KDE_INSTALL_QMLDIR}/<its-uri-path>`, not `${KDE_INSTALL_PLUGINDIR}/plasma/wallpapers`. The current empty `src/plugin.cpp` and plugin target are therefore misleading/redundant and must be removed or replaced by real project types before Ticket 2. Keep package-data installation separate from extension-module installation.

**Per-output and geometry:** Plasma's `WallpaperItem::loadWallpaper(ContainmentItem*)` loads the package QML separately for each containment and seeds the root width/height from that containment item. This is per-containment rendering, not one root item spanning all outputs. `WallpaperItem`'s documented public QML properties include `configuration`, `pluginName`, `loading`, `accentColor`, and contextual actions; there is no documented global output geometry/topology API on it. `Screen`/`Screen.devicePixelRatio` can inform per-view physical pixel sizing, but do not provide a supported full topology+negative-origin model. Obtain output geometry, arrangement and scale through a separately established supported API (likely a Plasma/KWin integration or injected service); Ticket 2 must settle and test this rather than infer it from item width/height. Treat independent per-containment scenes as the fallback, not the desired continuous World. A process-global singleton is not accepted as lifecycle-safe without proof: preview instances, containment recreation, parallel shells, teardown and hotplug need explicit ownership and synchronization design.

**Lifecycle:** Plasma owns/disposes each wallpaper item as the containment/wallpaper changes; QML `Component.onCompleted`/`Component.onDestruction` are suitable for per-instance setup/cleanup only. The reviewed public `WallpaperItem` contract does not document a suspend signal or a cross-instance world lifetime. Preview creation, suspend/resume, configuration changes, screen hotplug, duplicate instances and teardown semantics remain unproven and must be exercised in Ticket 2/3. Do not rely on `Qt.application` lifecycle or process-global state as a substitute for a documented shell event.

**Verification performed:** host reports `plasmashell 6.8.4`; installed `org.kde.image` package uses `import org.kde.plasma.plasmoid` and `WallpaperItem`; `kpackagetool6 --type=Plasma/Wallpaper --list` recognizes the package family. Unversioned `qml`/`qmlscene` are absent but versioned `qml6`/`qmlscene6` exist (Qml Runtime 6.12.0, verified 2026-12-09) and the `org.kde.plasma.plasmoid` QML module is installed locally (`/usr/lib/qt6/qml/org/kde/plasma/plasmoid/` with qmldir + libplasmoidplugin.so). No local public WallpaperItem C++ header exists (searched /usr/include), so a disposable runtime load test could not be performed **in this Ticket 1 slice**; the previous scaffold build/install/KPackage recognition establishes packaging only, not QML instantiation.

> **Superseded, 2026-12-10.** The limitation above is historical (Ticket 1). A
> disposable nested `plasmashell` proof now exists and is reproducible:
> `runtime/nested-plasma-check.sh --outputs 2` → **51/51 checks, 0 failed**
> (2026-12-10 run, `runtime/evidence/20261210T175616Z/`), including package
> instantiation, `Snapshot()` from inside the shell and per-view slicing. Do not
> cite this paragraph as the current verification state; see
> `docs/runtime-verification.md`.

### Remaining questions / gates before Ticket 2
1. What supported API/service provides output global geometry, scale and arrangement (including negative coordinates) to QML or the World service?
2. How will one shared World be owned across independent wallpaper roots, preview, shell restart, and multiple Plasma processes without unsafe global singleton assumptions?
3. Which C++ simulation implementation is selected, and what extension-module URI/types are actually needed? Until then prefer QML-only and remove the empty module.
4. What is the supported suspend/resume signal and time policy, if any, and how do preview and hotplug affect state?
5. Run a real disposable Plasma load test (not live session): install package in isolated user data, load `WallpaperItem` through Plasma's own QML engine, assert no QML errors and exercise teardown/preview/hotplug. Versioned `qml6`/`qmlscene6` exist locally so this is attemptable in Ticket 2/3; a nested/disposable Plasma runtime or CI image with Plasma test tooling may still be needed.

## Ticket 2 — World/display coordinate model (verdict)

### Geometry/API verdict (Ticket 3 gate resolution)

**Selected provider: KWin's live `KWin::Output` API, not KScreen `GetConfigOperation` and not Qt `QScreen`.** In a supported Plasma/KWin integration, read each enabled compositor output's `KWin::Output::geometry()` (`QRect`, global logical geometry), `KWin::Output::devicePixelRatio()`, `KWin::Output::name()` and lifecycle signals `geometryChanged()`, `enabledChanged()`, and `scaleChanged()`. These are KWin scripting API names (KWin 6.0+); `KWin::Output` describes the actual compositor output, unlike KScreen's configuration snapshot. KScreen remains a control/configuration API; `KScreen::Output::geometry()`, `pos()`, `scale()`, `explicitLogicalSize()` and `KScreen::GetConfigOperation` are not selected as runtime authority. Qt `QScreen::geometry()`/`devicePixelRatio()` are also not selected because there is no supported wallpaper containment-wide topology contract.

> **Superseded in part, 2026-12-10 — the QScreen reversal.** This verdict is
> kept as written because it is what was decided in Ticket 2. It was not
> followed: the shipped provider is `ScreenTopologySource` over
> `QGuiApplication::screens()` inside the `plasmashell` process (Slice 2,
> below), and #19 was closed on it, while KWin's `KWin::Output` proved not
> injectable into wallpaper QML. The QML-only fallback paragraph earlier in this
> section already anticipated that per-view `Screen` could be the only reachable
> authority; the verdict text simply was never revised and re-approved. Read the
> "not selected" sentences above as the Ticket 2 position, and
> `ScreenTopologySource` as the implemented one; the consequences are recorded
> in ADR 0003's 2026-12-10 amendment. Do not treat this paragraph as describing
> the shipped topology provider.

**Bridge verdict: no supported plugin-owned injection hook was found; direct bridge is unavailable to an ordinary KPackage.** Read-only shallow upstream source checkout (libplasma HEAD `cc49af85ac453e807fe95174348c3fa61e2d0eea`, plasma-workspace HEAD `570da1d018b0a57f3c99294536830f161a32b3d6`): `src/plasmaquick/plasmoid/containmentitem.cpp:731-748` loads a wallpaper for each containment; `src/plasmaquick/plasmoid/wallpaperitem.cpp:109-124` loads the package component and creates a `QQmlContext` parented to that containment; lines 142-158 create the root and set only Plasma's `wallpaper` context property; lines 177-185 set parent/width/height/configuration/pluginName. Contrary to the earlier claim, current upstream `wallpaperitem.cpp` does **not** construct `SharedQmlEngine` there. The engine is `PlasmaQuick::globalEngine()` (wallpaperitem.cpp:121; `plasmaquick.cpp:12-25`), a weak/shared process-global QQmlEngine, while the contexts and WallpaperItems are per-containment. Therefore the precise confirmed statement is **one QML root/context per containment, shared process engine**, not a distinct SharedQmlEngine per containment. This does not create a package-owned engine factory or callback: no injection hook or package C++ callback appears in the loader path. Ordinary extension QML types cannot recover the host's private context before root creation. The plasma-workspace wallpaper tree contains the stock package implementations, not a generic applet-bridge or multi-screen wallpaper hook. KWin scripting/output objects are outside this QML context. No store.kde.org archive/catalog proof of a useful multi-screen precedent was available, so this is not claimed as an exhaustive audit of every third-party wallpaper.

**QML-only fallback revision:** for the next slice, make each `WallpaperItem` a per-view renderer using its own `width`, `height`, and Qt Quick `Screen` attached properties (including `Screen.devicePixelRatio`). Keep the signed-logical World model and transform math as reusable abstractions, but supply a local view rectangle `(0,0,width,height)` and do not claim global arrangement, negative-origin awareness, gap traversal, or continuity between containment roots. `Screen` is a documented per-window/view facility, not a reliable full output-topology API; a wallpaper root may not have a useful native window association, so confirm actual attached-property values in the disposable runtime before using it. The compromise is independent per-containment simulation/visualization (or deterministic locally seeded scenes); it is not a shared World. A future continuous World requires an upstream Plasma hook, a Plasma shell integration patch/provider, or an explicitly supported cross-process broker, each a separate prerequisite. Revise ADR 0003's implementation path only after product approval; this verdict does not silently reverse the domain requirement.

**Source evidence:** public libplasma `WallpaperItem` source (`wallpaperitem.cpp`) shows `loadWallpaper` constructing `SharedQmlEngine(containment)`, `setSource`, then (unless `PLASMA_NO_CONTEXTPROPERTIES`) adding `wallpaper`, followed by `completeInitialization(props)` where `props` contains parent/width/height. The `WallpaperItem` header exposes wallpaper/configuration/loading/accent/action APIs, but no output topology or service injection API. The installed `org.kde.image` QML uses `Screen.devicePixelRatio` for raster sizing only. KWin output interfaces are compositor-owned, not supplied to wallpaper QML. No local upstream source checkout was found during this investigation; source evidence was read from KDE's published libplasma source/API docs.

**Disposable load attempt:** `plasmawindowed` exists (`/usr/sbin/plasmawindowed`), but is a plasmoid applet host, not the wallpaper KPackage loader; this cannot establish wallpaper loading. One bounded attempt was made with isolated `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_CACHE_HOME`, `QT_QPA_PLATFORM=offscreen`, and `timeout 20s /usr/sbin/plasmawindowed org.nachotek.galactic-chaos`; it timed out with exit 124 and no output. This is not a valid wallpaper load and provides no QML success/failure evidence. No nested compositor/runtime was attempted because the host already has a live `kwin_wayland` process and the package cannot be loaded by `plasmawindowed`. Never use `plasmashell --replace`.

The WallpaperItem root remains one instance per Plasma containment; its `width`/`height` and `Screen`/`Screen.devicePixelRatio` describe only that view and cannot establish a complete desktop topology. No supported wallpaper-QML property/service was found that provides all output rectangles, logical arrangement (including negative origins), and per-output scale. Do not infer topology from sibling roots.

The available Qt/KDE APIs inspected here do not bridge that gap: Qt `QScreen` exposes geometry/DPR for screens visible to a given QtGui application but does not provide a supported cross-process/Plasma containment contract; KScreen's installed public `KScreen::Output` API exposes `geometry()`, `pos()`, `scale()`, `explicitLogicalSize()` and output signals, but `KScreen::GetConfigOperation` is a client/configuration API and is not itself proof of the compositor's authoritative runtime topology or safe QML availability. Therefore there is **no established supported API for this package yet**. Ticket 3 is blocked on selecting/validating a Plasma/KWin-supported topology provider and injection boundary (likely a real project-owned C++ service or supported shell interface), with a disposable Plasma runtime test. Do not ship an implementation that treats KScreen config snapshots or per-root Screen as authoritative without validation.

### Coordinate contract (chosen for implementation)

- World and topology use **logical desktop coordinates**, in Qt logical pixels, never physical pixels. Each output snapshot is `{stableOutputId, logicalRect, dpr}`; `logicalRect` is the compositor's actual arranged rectangle (left/top may be negative), `dpr` affects rasterization only.
- Keep coordinates signed and rectangles floating-point/half-open. Gaps are real empty desktop space: no view renders them, but objects continue moving through them. Overlap/clones are handled as multiple views of the same World coordinates, not duplicate simulation.
- For an output rectangle `R=(x,y,w,h)`, local view point `v=(vx,vy)` maps to `World=(x+vx,y+vy)`; inverse is `v=(World.x-x, World.y-y)`. A rendered logical point is rasterized at physical pixels using that view's DPR; simulation positions/velocities are never scaled by DPR. Thus mixed-DPR displays meet at the same logical seam.
- World bounds are the union bounding rectangle of enabled logical output rectangles; do not compress gaps. Topology changes update the view set atomically. Preserve all object World positions/velocities on hotplug/rearrangement; only update bounds and view clips. Objects in newly uncovered space remain simulated but invisible. No teleport/clamp/wrap at display edges; gap traversal is continuous. A future physics boundary policy is a separate simulation decision.
- Continuity means one object state evaluated once in World coordinates and independently clipped by every intersecting output view. If two view rectangles meet, the same object trajectory must produce matching positions on both sides at the shared boundary.

### Shared-World ownership/lifecycle

No process-global singleton and no filesystem/shared-memory coordination between Plasma processes. Once a supported topology source exists, use one **WorldService QObject per Plasma engine/process**, owned by that engine/root context and exposed as an explicit dependency to each wallpaper root. The service owns simulation state and topology snapshot; roots own only view bindings and clipping. Within an engine, a reference-counted coordinator owns the service while wallpaper and preview roots use it; final root release tears it down. A separate Plasma process necessarily has a separate World and cannot be guaranteed synchronized without a supported cross-process broker, which is explicitly out of scope for this model. This is a proposed ownership design, not yet runtime-proven: Plasma preview duplication, teardown order, engine recreation and hotplug must be exercised before implementation. If Plasma provides no supported engine-scoped injection hook, stop and revise the design rather than introduce an unsafe static global.

> **Amended 2026-12-10 — the broker superseded per-engine ownership.** The
> paragraph above describes the per-engine, ref-counted `QObject` design. What
> shipped is the brokered `WorldService`: one session-bus service process owns
> the authoritative World and every wallpaper root (and every other process on
> the same bus) is a client. There is still no process-global singleton and no
> filesystem/shared-memory state; the service is the single owner and the
> two-client rule is exercised by `worldservice-clients-cpp` and
> `worldservice-activation`. Per-engine ownership was never implemented and the
> spec text was not revised to match the broker; read it as the rejected
> alternative. Multi-process continuity beyond one session bus remains out of
> scope (spec, #19, #20). See ADR 0003's 2026-12-10 amendment.

### Disposable continuity harness

A pure QML harness with synthetic output rectangles and an explicitly shared World object is sufficient to prove the transform/continuity math, but not the Plasma topology provider or WallpaperItem loading. Fixture includes negative origins, a gap and mixed DPR; assert forward/inverse transforms and a moving marker crossing a shared edge with unchanged World position. Run with `/usr/lib/qt6/bin/qmltestrunner -input tests/world-coordinate-harness.qml -platform offscreen`; qml6/qmlscene6 are not reliable harness runners on this host. The harness is a Qt Quick Test `TestCase` and pass/fail execution is demonstrated. This proves the abstract model only, not the selected provider/injection bridge or Plasma-owned lifecycle.

### Bridge options and the continuity verdict (Ticket 2, part 2)

> **Duplicate removed, 2026-12-10.** This spot held a second copy of the
> "Ticket 2 — World/display coordinate model (verdict)" heading whose
> geometry/API and bridge verdict paragraphs were byte-identical to the section
> above. The duplicated text is deleted; the unique material (broker, lockstep,
> ranking) is retained below, still inside the Ticket 2 section.

**Broker verdict: CAN, technically, via a session-bus WorldService.** A throwaway `dbus-run-session` demo launched a Python D-Bus state owner and separate Python client processes. With the exact disposable files under `/home/terminalsausage/.hermes/cache/scratch/worldservice_demo.py` and `worldclient_demo.py`, command:

`dbus-run-session -- sh -c 'PYTHONPATH=/usr/lib/python3.14/site-packages /usr/bin/python3 /home/terminalsausage/.hermes/cache/scratch/worldservice_demo.py >/dev/null 2>&1 & svc=$!; sleep 1; PYTHONPATH=/usr/lib/python3.14/site-packages /usr/bin/python3 /home/terminalsausage/.hermes/cache/scratch/worldclient_demo.py clientA; PYTHONPATH=/usr/lib/python3.14/site-packages /usr/bin/python3 /home/terminalsausage/.hermes/cache/scratch/worldclient_demo.py advance; PYTHONPATH=/usr/lib/python3.14/site-packages /usr/bin/python3 /home/terminalsausage/.hermes/cache/scratch/worldclient_demo.py clientB; kill $svc'`

Output: clientA read ticks=0, `advance` returned 1, clientB read ticks=1 and the same `star-1` position (11,20). This proves independent processes can read and mutate one state source on this machine, not Qt/QML DBus integration latency, service lifecycle/autostart, geometry discovery, or production simulation. Architecture: one session-bus service owns authoritative World and tick; wallpaper QML clients subscribe to snapshots/deltas, use monotonic tick/time and render clipped view rectangles. The boundary is viable because the package can use the standard QtDBus client API without injection; however it requires service packaging/activation, robust ownership/restart semantics, and a supported topology input path. It is a viable bridge, but too much production work remains for the minimal package.

**Lockstep verdict: CAN, proven for deterministic state derivation and view clipping, but not selected for the full adaptive physics World.** Disposable Qt Quick Test `test_lockstep.qml` was run with `/usr/lib/qt6/bin/qmltestrunner -input /home/terminalsausage/.hermes/cache/scratch/lockstep -platform offscreen`: 3 passed, 0 failed. It verifies equal World state for independent instances at fixed seed/tick, half-open clips at a shared seam, and convergence when restarted at a later tick. A separate Python process demo was run twice at tick 90000 and emitted identical state each time (`x=334.56, y=34.56, phase=23`); restart ticks 72000 and 72001 yielded deterministic but distinct states. This validates a pure hash/time function, not the requested stateful simulation's full physical correctness. A deterministic world can be indexed by a stable seed and shared wall-clock epoch/tick; every process computes the same state and clips to its own view. Real galaxy interactions, collisions, depletion and feedback generally require replaying all prior events or a deterministic event log/checkpoint to derive exact state at arbitrary T. Wall-clock seeking cannot simply reproduce that nonlinear evolving World from a cheap closed-form function. Thus lockstep is practical only if the simulation is deliberately redesigned as stateless/time-addressable or all views run the same deterministic replay; neither is established for the current design.

### Definitive cross-display continuity verdict and ranking

**CAN — cross-display continuity is achievable in principle, and no longer blocked by the wallpaper plugin boundary.** Ranking for this project:

1. **Brokered WorldService (recommended winner for a true evolving World):** proven cross-process shared state over session D-Bus; central authority naturally supports stateful interactions and one simulated World. Implement service activation/ownership, QtDBus client signals/snapshot protocol, recovery, and topology source; verify latency and service lifecycle in a disposable Plasma test before shipping.
2. **Deterministic lockstep (best low-infrastructure prototype, conditional):** independent rendering processes converge at fixed seed/time, but full physics needs deterministic replay or a redesigned time-addressable simulation. Prefer only if product accepts the simulation constraints; the current stateful World is not yet proven lockstep-safe.
3. **Direct upstream/plugin injection:** not available to a normal wallpaper KPackage in inspected upstream. Current loader does share a process engine, but each containment is given its own root and QQmlContext; no supported package hook supplies a WorldService or output topology. A Plasma shell patch/upstream API could make it possible, but adds maintenance and is not the chosen path.

The broker does not itself establish authoritative output geometry. Keep the previously defined signed logical coordinate contract; topology remains a separate integration prerequisite. KWin scripting API is not directly injected into wallpaper QML. Do not claim tested real Plasma multi-output continuity until a disposable runtime test exercises service activation, topology delivery, seam clipping, restart and hotplug. No live wallpaper was changed and no plasmashell restart was attempted.

## Ticket 3 — Brokered WorldService Slice 1 (implementation)

Slice 1 implements a C++ QtDBus session-bus owner and D-Bus activation service, with an attempted QML client proof (blocked by the missing QtDBus QML module on this host). Installation is a plain `cmake --install`: the executable goes to `${prefix}/bin`, and the service definition to `${CMAKE_INSTALL_DATADIR}/dbus-1/services/org.nachotek.GalacticChaos.WorldService.service`, i.e. **`/usr/share/dbus-1/services/` with the default prefix `/usr`** (corrected 2026-12-10 — this line previously named the user path only) or **`~/.local/share/dbus-1/services/` when installed with `-DCMAKE_INSTALL_PREFIX=$HOME/.local`**; its `Exec=` must name the absolute executable path, which the template derives from the same prefix. For staging use `cmake -S . -B build -DCMAKE_INSTALL_PREFIX="$PWD/stage"`, then build/install. `DBUS_SESSION_BUS_ADDRESS` must identify the same user session bus for all wallpaper processes. Full install/removal recipes: `README.md`.

Frozen v1 protocol: bus name `org.nachotek.GalacticChaos.WorldService`; object `/org/nachotek/GalacticChaos/World`; interface `org.nachotek.GalacticChaos.World1`. `Snapshot() -> a{sv}` gives `tick: t`, `elapsedUsec: t`, `revision: u`, `objects: aa{sv}`. `QueryDelta(sinceTick: t) -> a{sv}` gives `fromTick`, `toTick` and `deltas`; a client whose cursor predates retained changes must fetch a full snapshot (slice 1 retains current state only). Signal `Delta(tick:t, elapsedUsec:t, changes:aa{sv})` is emitted on each authoritative tick. Tick is monotonically increasing within a service lifetime; elapsedUsec is monotonic service uptime. Restart creates a fresh authority epoch and resets tick/uptime; clients detect owner change and discard cursors, reconnect and fetch Snapshot. Single-owner rule: one process registers the well-known name, second owner exits without competing. Objects are keyed by stable string `id`; World positions and object properties are in signed logical desktop coordinates; clients clip locally. This first helper's `star-1` is protocol fixture state, not the simulation.

> **What "frozen v1" means, precisely (2026-12-10).** Frozen = the bus name
> `org.nachotek.GalacticChaos.WorldService`, the object path
> `/org/nachotek/GalacticChaos/World`, the interface name
> `org.nachotek.GalacticChaos.World1`, and the name, signature and meaning of
> every method and signal published at v1 (`Snapshot`, `QueryDelta`, `Delta`).
> None of those changed. Later work added, without altering any existing
> signature or its semantics: method `SetSpeed(d) -> b`, method
> `SetTopology(av) -> b`, method `RefreshTopology(av) -> b`, the `views` key
> in `Snapshot()`, the `topologyConfigured` key in `Snapshot()`, and new optional keys inside the
> open `a{sv}` object/change dicts (`removed`, `kind`, `radius`, `brightness`,
> `r`/`g`/`b`). These are compatible additions under the **v1.1** label: an
> existing v1 client keeps working because it ignores keys it does not know,
> and no caller of a v1 method observes a different result. The contract is
> additive-extended, not broken — but a reader should not assume the interface
> has exactly the three members slice 1 shipped.

Slice 2 owns a project C++ QtDBus bridge module (the host has Qt6DBus C++ but no QtDBus QML module), wallpaper QML client using that bridge, authoritative topology source and ingestion (including output IDs/rectangles/DPR), robust owner-change/re-subscribe behavior, and disposable Plasma end-to-end verification. Do not build the bridge in Slice 1. Slice 1 does not claim global topology discovery or Plasma wallpaper loading.

**Additive v1.1 (Ticket #24).** The interface above is extended without changing any signature: a change dict may carry `removed: true`, and object `kind` values now include cloud and black-hole kinds. See "Ticket #24 — object lifecycle" below. Existing clients that do not know the key keep working (they simply miss removals until their next `Snapshot`).

**Additive v1.1 (activation topology, #14/#19/#22).** The frozen interface gains one method: `SetTopology(outputs: av) -> b` on `org.nachotek.GalacticChaos.World1`. `outputs` is exactly the array of output dicts `Snapshot()` already reports in its `views` field: `{id: s, x: d, y: d, w: d, h: d, dpr: d}` (integers accepted; `width`/`height` are accepted aliases for `w`/`h`, and coordinates may be negative). The first client to call it makes the authoritative output set; the service generates the World from the union of those rectangles. A second call returns `false` and changes nothing (first writer wins; the World is never regenerated under connected clients). A service started with an explicit topology (`--topology`, `--topology-json`, `GALACTIC_CHAOS_TOPOLOGY[_JSON]`, or the explicitly opt-in `--default-topology`) is already configured and returns `false` without a World change. Additive fields: `Snapshot()` also carries `topologyConfigured: b` (false while a bus-activated service is still waiting for its first client). Clients that do not call `SetTopology` are unaffected as long as their service was started with a topology; a bus-activated service (`Exec=` with no arguments) has no topology and **defers World generation** until the first `SetTopology`, exiting with a logged failure if none arrives within 10 s. There is no hardcoded default in the activated path. The project client publishes the union from its `ScreenTopologySource` on every Ready/owner-epoch, so a restarted service is re-sized; it also re-applies the pace last set with `SetSpeed` because a new owner starts at 1x.

**Additive v1.1 (live topology refresh, #22).** The same interface gains one method: `RefreshTopology(outputs: av) -> b`, taking the same output dicts as `SetTopology`. It is accepted only after a first successful `SetTopology` and only from the real D-Bus unique sender that made that call over D-Bus. Writer identity is the connection's unique bus name, not a client object or a process: a service started with an explicit topology has no writer and rejects it; a different D-Bus sender is rejected; disconnecting the original client's connection or reconnecting it with a new unique name never transfers authority, and a separate sender is still rejected after the original disconnects. Removing the initial containment does not lose refresh authority while the same shell process's bus connection lives, so sibling containments sharing that unique sender continue to refresh. Validation is strict and atomic: empty, invalid, partial (any invalid entry or missing field), non-finite, duplicate-id, or invalid/overflowing aggregate-bounds/area sets return `false` with no change. On success the topology and `Snapshot()`'s `views` are replaced atomically and the World's effective geometry/sizing are refreshed in place: the World is not regenerated and existing objects, positions, velocities, seed, tick, clock, state, history, config, timer, publication and change log are untouched. The refreshed bounds/covered area apply to debris escape, dust pacing and the next cycle. `SetTopology` keeps its existing tolerant ingestion and first-writer-wins/repeated-`false` semantics. The project client subscribes to its `TopologySource`/`ScreenTopologySource` `outputsChanged` and sends `RefreshTopology` for its live service epoch; stopped clients are silent, refreshes disable bus auto-start so a source change never activates a stopped service, stale replies from an earlier epoch are ignored, and older services without the method remain compatible (`UnknownMethod` is ignored for that epoch).


**Additive v1.1 diagnostics (#66).** The same `World1` interface exposes two read-only properties, `worldTick(t)` and `worldElapsedUsec(t)`, reporting live World progress independently of the decimated/coalesced published `tick`/`elapsedUsec`. They add no method/signal signature and do not change existing v1 semantics. Optional debug categories `galacticchaos.pacing.world` (a bounded ~100 ms sample of live and published progress), `galacticchaos.pacing.publication` (each publication commit with live World progress at commit time) and `galacticchaos.pacing.advance` (inside `SimulationHost::advanceTo`: Linux `CLOCK_MONOTONIC` wall timestamp, `CLOCK_THREAD_CPUTIME_ID` thread CPU, steps taken and discarded simulated backlog) are diagnostic traces only and OFF by default; enabling them changes no simulation state. The world/publication/advance traces and the pace monitor/window endpoints all use Linux `CLOCK_MONOTONIC`.

**Current evidence / limitation:** C++ helper builds and installs successfully under stage/. Two independent C++ clients are exercised against one service on a disposable `dbus-run-session` bus by CTest. `tests/worldservice-client.qml` remains documentation, explicitly blocked on the missing QtDBus QML module and excluded from CTest. Slice 2 therefore requires a project-owned C++ bridge module; no live session is touched.

## Ticket 3 — Brokered WorldService Slice 2 (implementation)

Slice 2 adds the project-owned QML extension module and wires the wallpaper package to it. It does **not** touch the frozen service, `src/core/`, or the user's session.

**Module.** `org.nachotek.galacticchaos` 1.0, built from `src/qmlbridge/` and installed to `${KDE_INSTALL_QMLDIR}/org/nachotek/galacticchaos` (package data stays under `${KDE_INSTALL_DATADIR}/plasma/wallpapers/...`, per the Ticket 1 verdict). Types: `WorldServiceClient`, `JsonTopologySource`, `TopologyModel`, and the abstract `TopologySource` ingestion interface. The plugin is a thin `QQmlExtensionPlugin` over a static bridge library, so the same code is linked into the tests.

**Client.** `WorldServiceClient` connects to the session bus, fetches `Snapshot()` on start, applies `Delta` signals, decodes nested `a{sv}`/`av` payloads explicitly (the pattern proven in `tests/worldservice-client-cpp.cpp`, now in `dbusdecode.cpp`), exposes `status`/`tick`/`elapsedUsec`/`revision`/`objects`/`cursor`, and supports `catchUp()` (`QueryDelta` from the cursor, falling back to a full Snapshot on an epoch mismatch). A `QDBusServiceWatcher` resets the cursor and clears state when the owner disappears, and refetches a Snapshot when a new owner appears.

**Topology.** Ingestion is an explicit, injectable interface (`TopologySource`). Two providers ship: `JsonTopologySource` (QML/JSON, used by tests and fixtures) and `ScreenTopologySource`, the in-process authoritative provider for the `plasmashell` process (#14/#19). `ScreenTopologySource` reads `QGuiApplication::screens()` (name, logical geometry, DPR) and refreshes atomically on screen addition/removal, geometry, DPI/size and orientation changes. This is Qt's own screen model inside the shell process, which is the practical authority a wallpaper can reach; KWin's `KWin::Output` remains the ideal upstream API but is not injectable into wallpaper QML (Ticket 2 verdict). `TopologyModel` derives union world bounds (gaps preserved), World↔local transforms, and half-open per-view clips, applying every change atomically. Object coordinates are World-space values held by the client and are never mutated by a topology change. A root with no matching output renders nothing and logs it; there is no fallback to the World origin.

**Wallpaper wiring.** `package/contents/ui/main.qml` imports the module and draws the service's objects as glowing points when the client is `Ready`, projected through `TopologyModel` and clipped per view (matched by `Screen.name`); otherwise it draws the previous static placeholder. It cross-checks the root's own `Screen.name`/size/origin/DPR against the authoritative snapshot and logs any mismatch. An object whose glow circle intersects a view is drawn and clipped by the Canvas, so a body straddling a seam is rendered (halved) on both outputs. `ScreenTopologySource::claimStartupSpeedWriter()` elects exactly one containment per process to apply the persisted `Speed` config when the client reaches `Ready` (#22); sibling roots do not race session speed.

**Proven by CTest:** `qmlbridge-topology` (C++ Qt Test: negative origins, gap, mixed DPR, half-open seam clipping, atomic hotplug with coordinate preservation, invalid-input rejection, JSON provider), `qmlbridge-screentopology` (C++ Qt Test over the live `QGuiApplication` screen list: rects/DPR match, deterministic ids, model ingestion, no-match yields empty, single speed-writer election) and `worldservice-qml-bridge` (dbus-run-session, real `galactic-chaos-worldservice` binary, QML module imported from the build tree: Ready state, object receipt, delta tick advance, QueryDelta catch-up, snapshot refresh, topology/seam math, atomic hotplug). All tests are discovered and run.

**Runtime proof (disposable nested Plasma, `runtime/nested-plasma-check.sh --outputs 2`, 51/51):** two containments on two virtual outputs each ingest the authoritative output view, render only their own half-open slice (deterministic red/green probe coverage; 0.0 % World-space content overlap on the real render), and a seam-straddling body appears on both sides at the same vertical position. Persisted speed is applied once at shell startup by one elected containment. Re-run on `4782ca0` (2026-12-10): **51 checks, 0 failed**, 50 s bounded teardown, World bounds `0 0 2560 800`. See `docs/runtime-verification.md`. (This line previously said 37/37, from an earlier harness revision.)

**Not proven / not done:** runtime output hotplug (the virtual compositor's output count is fixed), DPR > 1 and mixed-DPR rasterisation (KWin's `--virtual --scale` enlarges logical size at `dpr=1`), and visual polish (#15). Multi-process continuity beyond one session bus is **out of scope** by design (slice 1/2 and #19/#20), not an untested gap.

## Ticket 20 — real simulation behind the WorldService (implementation)

The session-bus WorldService now hosts the real headless simulation from `src/core` (consumed as-is; `src/core` is unmodified). `src/worldservice/simhost.{h,cpp}` is a service-side adapter that owns a `galactic::World` sized from the configured topology union, steps it at the core's fixed 1/120 s cadence on a real clock, and produces publish frames.

**Topology input:** `--topology <path>` / `--topology-json <json>`, or `GALACTIC_CHAOS_TOPOLOGY` / `GALACTIC_CHAOS_TOPOLOGY_JSON`. A normally activated service (`.service` `Exec=` with no arguments) receives none of these and therefore **defers**: it has no World until the first client calls `SetTopology()` (see the v1.1 section above), and exits after a logged 10 s wait if none arrives. The built-in two-adjacent-1920×1080 fixture (`DP-1` at 0,0 and `DP-2` at 1920,0) is only used behind the explicit `--default-topology` flag (tests and the benchmark), never as a silent fallback. Seed: `--seed` or `GALACTIC_CHAOS_SEED` (default `0x5EED`). Publish rate: `--publish-hz` (default 30). Change-log depth: `--log-ticks` (default 600).

**D-Bus traffic control:** physics stays at 1/120 s; publication is decimated to ~30 Hz and coalesced. Each `Delta(t, t, aa{sv})` carries only objects whose rendered state changed since the previous publish. A bounded ring of the last 600 published ticks backs `QueryDelta`; a cursor older than the retained window returns `fromTick > cursor` so the client falls back to `Snapshot()`, and a cursor ahead of the authority returns `toTick < cursor` (epoch mismatch → Snapshot). The frozen v1 bus/object/interface names and method signatures are unchanged; object dicts keep `id` + `x` + `y` (signed logical World coordinates) and add `kind`/`radius`/`brightness`. `Snapshot()` additionally returns a `views` array (configured output rectangles); the frozen decoder ignores unknown keys.

**Measured payload/CPU sanity** (`worldservice-benchmark`; CPU time via `std::clock`, single run, indicative only). Numbers below were printed by the binaries on `4782ca0`, 2026-12-10, seed 24301, built-in two-output fixture:

- **Registered ctest invocation — `--benchmark 1200` (10 simulated seconds, `CMakeLists.txt:110`):** 81 objects, 297 published ticks (29.70 Delta/s), 78.01 objects per Delta, ≈152.8 KB/s approximate marshalled payload, 58.9 µs CPU per physics step, 237.9 µs CPU per publish.
- **`--benchmark 3600` (30 simulated seconds, run by hand):** 81 objects, 850 published ticks (28.33 Delta/s), 78.00 objects per Delta, ≈145.8 KB/s, 56.5 µs CPU per physics step, 239.3 µs CPU per publish.
- **Three-output (≈6.4 M logical px²) world** (measured on `9caf526` at 3600 ticks, not re-run here): 174 objects, 154.0 objects per Delta, ≈290 KB/s, 57.3 µs CPU per physics step, 242.5 µs CPU per publish.

The table quoted before 2026-12-10 (78 objects, 69.0 objects/Delta, 25.9 µs/step, 109.8 µs/publish, ≈129 KB/s "for 3600 fixed ticks") no longer matched the binary; it is superseded by the figures above. CPU-per-step varies with host load and is not a like-for-like comparison across machines. Both sizes are registered as of 2026-12-10: `worldservice-benchmark` (1200 ticks, the smoke run) and `worldservice-benchmark-3600` (3600 ticks; registered output 81 objects, 850 publishes, 28.33 Δ/s, 44.7 µs/step, 189.2 µs/publish, ≈145.8 KB/s).

These are single-run indicative numbers, not a 60 fps/render claim (#16). Criterion settled 2026-12-10: **60 Hz frame pacing with ~30 Hz scene updates**; real-machine scanout and GPU behaviour remain unverified until a live-session test is approved.

**Proven by CTest:** `worldservice-clients-cpp` (real service: id stability, QueryDelta catch-up, future-cursor fallback signalling, live motion), `worldservice-seam` (QML test of the shipped clip rule `ViewClip.js`: two adjacent views, a body stepped across the shared edge, drawn on both while its extent straddles it and on one side otherwise, with every object layer counting and painting by that one rule), `worldservice-benchmark` (objects, Delta/s, objects/Delta, CPU per step/publish, payload estimate), and `worldservice-qml-bridge` still green against the real service (Ready, many objects, Delta tick advance, live object motion, catch-up, snapshot refresh, topology/seam math, atomic hotplug). `main.qml` draws the live objects as kind-aware glowing points projected through the topology model; the static placeholder remains the fallback.

**Not proven / out of scope:** live Plasma wallpaper loading (now proven separately by the nested lane, see the #14/#19/#22 section), real compositor topology delivery from KWin (the topology is client-published, not read from `KWin::Output`), visual polish (#15) and frame rate (#16). Multi-process continuity beyond one session bus is explicitly out of scope.

## Ticket #11 — runtime debug speed control (implementation)

`src/core/speed.h/.cpp` adds a Qt-free `SpeedControl`: a *pacing* multiplier that converts real elapsed time into a number of fixed logical steps. The logical timestep is always `kFixedTimestepSeconds` (1/120 s); speed only changes how many of those steps run per real second, so the logical step sequence — and therefore the state digest and event sequence — is identical at every speed. The multiplier can change at runtime between `advance()` calls, is bounded to 0.01–1000x (invalid values are rejected and leave pacing untouched), and a per-call `maxSteps` cap prevents an unbounded catch-up burst.

**Service hook (additive).** The frozen v1 D-Bus interface gains one method: `SetSpeed(d speed) -> b` on `org.nachotek.GalacticChaos.World1`, plus a `speed` property on the service. A client that never calls it runs at 1x, so existing clients are unaffected. `SimulationHost::setSpeed()`/`speed()` drive it; `advanceTo()` accumulates `realDelta * speed` into the simulated clock and then emits whole fixed steps. Startup configuration: `--speed <x>` / `GALACTIC_CHAOS_SPEED` (default 1x).

**Proven by CTest:** `core-speed-control` (0.25x/1x/8x/60x run the same 900 logical steps to an identical digest, a direct uncontrolled run matches, pacing scales 30/120/960/7200 steps per real second, runtime changes land on the same state as a direct run of the same step count, fractional time carries, invalid speeds rejected, timestep never scaled) and `worldservice-speed` (the same invariant through the service adapter plus runtime speed changes). #14 owns the full settings UI; this is the debug hook only.

## Ticket #12 — cycle timing and endgame detection (implementation)

`src/core/cycle.h/.cpp` adds a Qt-free `Cycle` that the World calls once per fixed step. `CycleConfig` defaults to a 3600 s calibration target with phase boundaries at 10 %/45 %/70 % (`DustFilled`, `Formation`, `Depletion`, `BlackHoleDominance`) and a 45 s endgame collapse. Every phase change appends `EventKind::CyclePhaseChanged` (new phase in `mass`, cycle time in `radius`); dust depletion appends `DustDepleted` once; the endgame appends `EndgameReached` (cycle time, black-hole count) once.

**Endgame rule (#26, DK ruling).** The endgame is **condition-triggered by dust**: it fires as soon as `remaining <= endgameDustFraction * initial` (default 1 %). The threshold is a real tunable. Black-hole dominance is reported as a *desired consequence* in `CycleStatus` but is **not** a gate, and the nominal `cycleDurationSeconds` is only a calibration target and the basis for the visual phase timeline. Because the seeded formation randomness decides when the last dust is spent, the same defaults end at different times on different seeds (five-seed probe across one, two and three 1920×1080 outputs and a 640×480 layout: means 3543 / 3724 / 3893 / 4044 s, range 2636–4729 s; #28). `endgameSafetyHorizonSeconds` (default 9000 s, i.e. 2.5 nominal cycles) is a **safety fallback only** for a World that cannot deplete its dust; it is never the normal trigger, and passing the nominal 3600 s clock with dust still in the reservoir does **not** collapse. Crossed with dust still in the reservoir it sets `CycleStatus::stalled` (diagnostic) and keeps running; it never starts the collapse. During `Collapse`, remaining stars are pulled deterministically toward the nearest black hole.

**No dust floor.** The old ~6 % floor came from star formation refusing to spend a nebula's sub-cost residue: any nebula holding less than `starFormationDustCost` stranded that dust forever. Formation now spends `min(cost, remaining)` and the final star is correspondingly lighter, so a nebula drains to exactly zero. Galaxy condensation (below) is a second dust sink. Default runs therefore reach the 1 % threshold.

**Density-invariant pacing (#28).** The dust budget scales with the covered display area, but the old formation attempt rate was absolute: a one-output scene drained in ~half the time and three outputs took ~1.5× as long as the two-output default. The attempt interval is now scaled by `starFormationReferenceArea / coveredArea` so the fraction of the budget spent per second is constant; the budget, threshold and trigger are untouched. `core-dust-pacing` runs four topologies × five seeds: systematic bias of the mean against the two-output mean is 4.9 % (1×) and 4.6 % (3×), inside the 20 % tolerance, and every run ends on the dust condition.

`Cycle::status(world)` exposes phase, cycle index, elapsed time, dust fraction, black-hole count/dominance and the endgame flag without advancing the clock; `world.cycle()`/`cyclePhase()`/`cycleIndex()` expose it through the core API. Everything is a deterministic function of seed, config and step sequence.

**Proven by CTest:** `core-cycle-phases` (default 3600 s; compressed 4 s cycle hits Formation/Depletion/BlackHoleDominance at 25/50/75 %; a dust-limited world emits DustDepleted before EndgameReached and ends on the dust condition; passing the nominal clock with dust above the threshold does *not* collapse with or without the safety horizon; crossing the safety horizon above the threshold raises `stalled` and never collapses (the fallback no longer fabricates an ending); dominance is a galaxy share, not merely "any hole"). `core-dust-endgame` runs five default seeds, every one reaching the dust threshold and `EndgameReached` on the condition (not the safety horizon), with a printed end-time/dust/hole/merger/galaxy distribution. Restart is #13.

## Ticket #27 — run-time galaxy formation and massive-star mergers

**Galaxies form from the same finite dust budget.** When a nebula with at least `galaxyFormationMinInitialDust` (default 200) has spent enough of its reservoir to fall to `galaxyFormationDustFraction` (default 0.55) of its initial dust, it condenses once into a new dwarf galaxy: a small central mass (`galaxyFormationCentralMass`, default 520, below the generation-time minimum) plus a starter swarm (`galaxyFormationStarterStars`, default 5). Condensation spends `galaxyFormationDustCost` (default 40) from the nebula, so it is a competing dust sink that helps the #26 endgame rather than competing with it. If every galaxy has been consumed, a dust-bearing nebula is forced to condense again so the remaining budget can still be spent. `EventKind::GalaxyFormed = 16` reports the new galaxy.

**The first black holes come from rare massive-star mergers.** No default star is heavy enough on its own (`maxStarMass = 12 < blackHoleStarMassThreshold = 18`). Two massive stars (both `>= starMergerMinMass`, default 8) whose combined mass crosses `blackHoleStarMassThreshold` merge and collapse straight into a hole. The capture radius is small (`starMergerRadiusFactor` of the galaxy radius), and a massive pair inside a larger inspiral radius is drawn together over `starMergerInspiralSeconds` (dynamical friction) so the route does not depend on a chance one-step crossing. The whole route is deferred until `starMergerStartSeconds` (default 200) and requires both stars to have orbited `starMergerMinAgeSeconds` (default 200), so the first hole is not in the opening moments. Candidate pairs are found with a per-galaxy spatial bucket grid, never a global O(n²) pass. `EventKind::StarMerged = 17` reports the pair. Central-mass collapse remains the **later/secondary** route (DK's question about whether it should remain is still open); at defaults it only acts at 3600 s, after a typical dust endgame.

**Proven by CTest:** `core-dust-endgame` (injected 9.5 + 9.5 pair merges into a hole on the next step; a dust-rich nebula condenses into a new galaxy with a central mass and swarm; same seed gives the same digest and counters; the five-seed default probe shows 0–2 mergers per seed, the first hole at 271–701 s from a merger on the seeds where one forms, and three condensation galaxies formed in every run).

## Ticket #13 — big bang restart and fresh universe (implementation)

When the cycle's collapse finishes, `World::step()` calls `World::restartUniverse()`. The next universe's seed is `deriveCycleSeed(seed, cycleIndex + 1)`, a deterministic SplitMix64 derivation of the base seed and the completed cycle (cycle 0 is the caller's seed); the base seed never changes, so the same seed always produces the same restart sequence. The fresh `World` is generated from that seed with the same topology and config: galaxies, stars, nebulae and the dust reservoir are re-created, per-cycle counters (`starsFormed`, `supernovaCount`) reset, and the cycle enters `DustFilled` at `elapsedInCycle = 0` with `cycleIndex` incremented. The authority tick and total elapsed time keep increasing (the service clock is monotone), and a `BigBang` event is appended (new cycle index in `objectId`, initial dust in `mass`, World diagonal in `radius`).

During the `Collapse` phase that precedes the restart, every star is pulled deterministically toward the nearest black-hole central mass (or its galaxy's central mass when no black hole exists), so the remaining matter visibly falls in before the new universe begins.

**Fresh login.** Each WorldService lifetime constructs its `World` once with `World::generate(...)`; nothing is persisted or resumed, so a new login always starts at `tick 0`, `cycleIndex 0`, `DustFilled`, with `dustRemaining == initialDust` and `starsFormed == 0`. The seed is explicit (`--seed` / `GALACTIC_CHAOS_SEED`, default `0x5EED`) to keep determinism a hard invariant; it is not time-derived.

**Proven by CTest:** `core-cycle-restart` (a full compressed cycle reaches EndgameReached, collapses, emits BigBang and restarts with a fresh dust-filled universe whose seed is `deriveCycleSeed(seed,1)`; measurements show mean star-to-black-hole distance strictly decreases during the collapse; two same-seed runs step two compressed cycles with an identical event sequence and state digest at every compared index; a fresh World for a new service lifetime starts at tick 0 with full dust; seed derivation is deterministic and distinct per cycle).




## Ticket #24 — object lifecycle over the WorldService (implementation)

A star removed by a supernova (or a black hole, or a consumed galaxy) now disappears from an **already-connected** client, and the core's faint matter (`RenderFrame::clouds`) plus black holes reach the wallpaper.

### Protocol decision: additive v1.1, not a v2

**Chosen: a documented, additive v1.1 extension.** `Delta(tick, elapsedUsec, changes:aa{sv})` and `QueryDelta(sinceTick)` carry an open list of string-keyed dicts; the frozen shape already tolerates unknown keys on both sides (the client decode path copies every key it does not understand, and unknown keys were already ignored by the slice-1 decoder). A tombstone therefore needs no new method, no new signal and no bus/object/interface rename:

- **Tombstone.** A change dict with `id` and `removed: true` (boolean) means "this object no longer exists". It carries no position/radius. It may carry `kind`, the kind the object had, so a client can report what it dropped.
- **Where tombstones appear.** In `Delta.changes` on the publish where the object vanished, and in the `objects` array of every `QueryDelta` entry recorded for that tick. They live in the same bounded change log (default 600 published ticks) as ordinary changes, so a catch-up replay applies the removal exactly as a live client did.
- **`Snapshot` is always complete.** It contains the current object set only, never tombstones; fetching it is the universal recovery path.
- **Ordering.** Within one publish, tombstones come first in ascending `id` order, then added/changed objects, so a delta replays deterministically.
- **Kind strings.** `star`, `central`, `nebula`, `supernova-remnant`, `blackhole`. Every object dict carries `id`, `kind`, `x`, `y`, `radius`, `brightness` and colour `r`/`g`/`b` (linear-ish 0..1, matching `galactic::RenderObject`).
- **Graceful degradation.** A client that does not understand `removed` keeps the stale object until its next `Snapshot`; nothing breaks and no signature changes. The project client honours the key.

**Why not a v2 with negotiation:** v2 would duplicate the frozen surface (bus/object/interface rename or a feature-negotiation handshake) for a capability the existing array payload already expresses. No concrete blocker was found: the only real cost of v1.1 is that an old client degrades to ghosts instead of failing loudly, and the wallpaper always fetches a `Snapshot` on start, so the window is bounded by its own behaviour. The decision is recorded here first, per the ticket.

**Big Bang and id reuse.** The fresh universe is generated with a new seed but object ids restart from 1, so most ids are **reused** with entirely different state. The publisher compares each publish against the previous published set: ids the new universe does not have are tombstoned, and every reused id whose state differs is republished in full. A connected client therefore converges on the new universe on the first post-restart `Delta`; if a fresh universe had exactly the same ids *and* identical state (not observed) nothing would need to change. A pre-restart cursor behaves like any other cursor: it replays the retained change log (tombstones included) or, when it predates the log, receives `fromTick > cursor` and falls back to `Snapshot`.

**Owner loss.** The v1 owner rules are unchanged and now exercised live: `QDBusServiceWatcher` sees the owner leave, the client discards its cursor and object set, and a new owner registering drives a fresh `Snapshot` (new epoch, tick restarting from 0).

### What is published now

`simhost` publishes, in deterministic order, each galaxy's central mass, its stars and its alive supernova remnants, then World-level black holes, then nebulae, all in signed logical World coordinates. Before this ticket every non-central object was labelled `star` and clouds/black holes were dropped. `package/contents/ui/main.qml` draws clouds first (behind, using their faint `brightness` and `r`/`g`/`b`) then stars/central masses/black holes, through the same `TopologyModel` projection and half-open per-view clip; a black hole is drawn as a violet rim with a dark core so it does not read as a star. Visual polish remains #15.

### Service test knobs

Deterministic lifecycle scenarios need a compressed cycle and short stellar lives, so `--world-config k=v,...` (or `GALACTIC_CHAOS_WORLD_CONFIG`) accepts `cycle-seconds`, `collapse-seconds`, `star-lifespan`, `max-star-mass` and `blackhole-star-mass`. These are generation/pacing knobs like `--speed`; they change no protocol and default to the shipped `WorldConfig`.

### Proven by CTest

- `worldservice-lifecycle` (adapter-level, deterministic, no bus): a seeded supernova removes a star with **exactly one** `removed: true` tombstone in the frame it vanishes, a `supernova-remnant` cloud appears in that same frame within 60 px of the star's last position, and the id never returns in any later frame; black holes are published as `blackhole` and their dissipation is tombstoned too; replaying the recorded change log from an earlier full snapshot across removals reproduces the fresh snapshot **object-for-object** (id, kind, position, brightness).
- `worldservice-lifecycle-live` (real service binary + real `WorldServiceClient` on `dbus-run-session`), three scenarios each with its own service lifetime:
  - `ghost`: seeded high-mass scenario at 4x, client connected throughout; a star disappears with a remnant at its position, no removed id is ever redrawn across 150 further publishes, and black holes are seen with their own kind.
  - `bigbang`: compressed 30 s cycle; the client stays `Ready` while the universe turns over, and both the pre- and post-restart published state match an independently regenerated core world stepped to the same tick **exactly**. All 81 ids are reused; none stays within 5 px of its pre-restart position (the new universe replaced them). `QueryDelta` from the pre-restart cursor, replayed onto the pre-restart snapshot, matches the reference state at `toTick` exactly; a cursor of 1 against `--log-ticks 20` signals `fromTick > cursor` (Snapshot fallback).
  - `owner` (#19): the service is killed mid-stream; the client observes `Disconnected`, drops its cursor to 0 and clears its objects; a second service owning the name drives the client back to `Ready` with a fresh Snapshot, a re-established cursor and a tick that restarted from the new epoch.
- The 20 pre-existing tests stay green (22/22 total).

### Not done / not claimed

Live Plasma wallpaper loading, real compositor topology delivery, multi-process continuity beyond one session bus, and visual polish (#15) remain out of scope. Client-side removal latency is one publish interval (≈33 ms at the default 30 Hz), not immediate. `src/core/` is consumed unchanged.
## Tickets #14 / #19 / #22 — nested Plasma runtime lane (implementation)

`runtime/nested-plasma-check.sh` verifies the package **inside a real
`plasmashell`** without touching the live session: it re-execs under
`dbus-run-session`, uses private `XDG_RUNTIME_DIR` (0700) / `XDG_CONFIG_HOME` /
`XDG_DATA_HOME` / `XDG_CACHE_HOME` / `HOME`, and starts
`kwin_wayland --virtual --socket <private>` plus
`plasmashell --no-respawn` inside that private bus/display. Every child runs in
its own `setsid` process group under `timeout`, and teardown kills only those
groups, then verifies no process from the run remains and nothing holds the
private Wayland socket. It never uses `plasmashell --replace`, never signals the
user's processes, and never writes to the real config/data trees.

**Harness hardening.** The build uses an isolated `runtime/build` (never
`$REPO/build`) and installs with a stage prefix plus relative
`KDE_INSTALL_QMLDIR=lib/qml` / `KDE_INSTALL_DATADIR=share` /
`KDE_INSTALL_BINDIR=bin`, so nothing lands in `/usr`. Configure, build and
install each abort the run (FAIL + non-zero exit) instead of continuing into
misleading checks. A broken install previously surfaced as
`module "org.nachotek.galacticchaos" is not installed` only.

**Proven (2 outputs, 51/51 checks, `docs/runtime-verification.md`):** package
recognition, wallpaper selection, `Snapshot()` from the nested shell (package
instantiated + QML module imported), no QML/module errors, and one containment
image per output. The wallpaper root ingests the authoritative
`ScreenTopologySource` view (its own `Screen.*` values cross-checked, no
mismatch, no missing-view fallback). A deterministic probe service proves
per-view slicing by pixel coverage: the left containment contains only red
left-side probes, the right only green right-side probes, and a white
seam-straddling object appears on both sides at the same vertical position. The
real containment pair maps every bright pixel back to World coordinates and
intersects at **0.0 %** (disjoint slices). The settings page still drives
`SetSpeed` (4.01 → 20.07 simulated seconds per wall second). With `Speed=4`
persisted before a shell restart, exactly one containment applies it at
startup (`TOPOLOGY startup speed=4 applied`, sibling logs the single-writer
deferral) without opening the settings page (#22).

**Not proven:** runtime output hotplug (the virtual compositor's output count is
fixed for its lifetime), DPR > 1 / mixed-DPR rasterisation (KWin's
`--virtual --scale` enlarges logical size at `dpr=1`), preview teardown
semantics, and real-HiDPI visual behaviour.

**#22 scope — delivered vs still open (2026-12-10).** #22 asked for four things.
Delivered: the debug speed control wired to the engine, the single startup-speed
writer, and packaging/install/uninstall guidance (`README.md`, this section).
**Still open, explicitly:** pause/suspend behaviour (no code path exists;
`WallpaperItem` documents no suspend signal — also recorded in ADR 0001's
amendment) and mixed-display/DPR>1 validation (no HiDPI output available on this
host). Neither is silently claimed as done; see
`docs/qa/2026-12-10-compliance-matrix.md` A-22.2/A-22.3.
