import QtQuick
import org.kde.plasma.plasmoid
import org.nachotek.galacticchaos 1.0
import "components"

// Galactic Chaos wallpaper root (one instance per Plasma containment).
//
// The WorldServiceClient is the project C++ D-Bus bridge (the host has no
// QtDBus QML module). The service hosts the real headless simulation, so when
// it is reachable we draw its live objects with the stylized render layers,
// projected from World space through the topology model. Otherwise the
// original static placeholder is drawn unchanged.
//
// Composition (#15): the layers are stacked, bottom to top, exactly as
// ComposedRenderer declares them:
//   BackgroundLayer -> NebulaLayer -> CentralMassLayer -> StarLayer
// That component is shared with the #16 measurement probe so the measured
// renderer is the shipped renderer.
//
// Topology (#14/#19): the authoritative view set comes from
// ScreenTopologySource, read in-process from QGuiApplication::screens() in the
// plasmashell process (name, logical geometry, DPR). Each root matches its own
// output by Screen.name and draws only that half-open view rectangle. There
// is deliberately NO fallback to the World origin: if this root has no
// matching view, it renders nothing and logs why.
//
// Lifecycle (#24): the client drops objects the service tombstones
// (`removed: true`), so a star that ends in a supernova and a black hole that
// dissipates disappear from an already-connected wallpaper without waiting for
// a re-snapshot. Faint matter (nebulae, supernova remnants) arrives in the same
// object stream with `kind` `nebula` / `supernova-remnant` and is drawn by the
// nebula layer behind the stars through the same projection/clip path.
//
// Quality (#16): FrameMeter (inside ComposedRenderer) samples the render loop
// and selects qualityLevel 0/1/2 with p95 hysteresis; that one level is bound
// into every layer. `autoQuality` is on by default. Set `qualityPin` to 0, 1
// or 2 to pin a level for measurement (disables the automatic policy); -1
// restores it.
//
// Speed (#22): when the client reaches Ready, exactly one containment in this
// process (the one that wins ScreenTopologySource::claimStartupSpeedWriter())
// pushes the persisted `Speed` config to the service. The service owns session
// speed; sibling containments must not race it.
WallpaperItem {
    id: root

    property real elapsed: 0
    property bool startupSpeedApplied: false
    property bool missingViewLogged: false

    // Quality pin switch (#16 measurement). -1 = automatic, 0..2 = pinned.
    property bool autoQuality: true
    property int qualityPin: -1

    // This containment's half-open view (World rect + DPR) or an empty map.
    property var viewRect: ({})
    readonly property bool hasView: viewRect && viewRect.w > 0 && viewRect.h > 0
    readonly property bool sceneReady: world.status === WorldServiceClient.Ready
    readonly property int qualityLevel: scene.activeQuality

    WorldServiceClient {
        id: world
        Component.onCompleted: start()
    }

    // In-process authoritative topology: every output visible to plasmashell.
    // One provider instance per root; all read the same QGuiApplication screen
    // list, so every containment derives the same World view set.
    ScreenTopologySource {
        id: topologySource
        onOutputsChanged: {
            root.checkView()
        }
    }
    TopologyModel {
        id: topology
        source: topologySource
    }

    // Local half-open view for this containment's output, or an empty map.
    function localView() {
        if (!Screen.name)
            return ({})
        return topology.viewForScreen(Screen.name)
    }

    // Refresh the object layers after a published frame. The background is
    // static per size/quality and is only repainted when the view/size changes.
    function refreshScene() {
        if (!sceneReady || !hasView)
            return
        scene.refresh()
    }

    onViewRectChanged: {
        if (!scene || !hasView)
            return
        scene.repaintBackground()
        scene.refresh()
    }

    onSceneReadyChanged: {
        if (scene && sceneReady) {
            scene.repaintBackground()
            refreshScene()
        }
    }

    // Cross-check this root's own Screen.* values against the matching output
    // and log any disagreement. Geometry is not inferred from the root; this
    // is a diagnostic for the authoritative provider.
    function checkView() {
        var view = localView()
        if (!view || !view.w || view.w <= 0) {
            viewRect = ({})
            if (!missingViewLogged) {
                missingViewLogged = true
                console.warn("TOPOLOGY root screen='" + Screen.name + "' size="
                             + Screen.width + "x" + Screen.height
                             + " has no matching output; rendering nothing. views=["
                             + topologySource.describe() + "]")
            }
            return
        }
        missingViewLogged = false
        viewRect = view
        var problems = []
        if (Math.abs(Number(view.w) - Number(Screen.width)) > 0.5
                || Math.abs(Number(view.h) - Number(Screen.height)) > 0.5)
            problems.push("size root=" + Screen.width + "x" + Screen.height
                          + " view=" + view.w + "x" + view.h)
        if (Math.abs(Number(view.x) - Number(Screen.virtualX)) > 0.5
                || Math.abs(Number(view.y) - Number(Screen.virtualY)) > 0.5)
            problems.push("origin root=" + Screen.virtualX + "," + Screen.virtualY
                          + " view=" + view.x + "," + view.y)
        if (Math.abs(Number(view.dpr) - Number(Screen.devicePixelRatio)) > 0.01)
            problems.push("dpr root=" + Screen.devicePixelRatio + " view=" + view.dpr)
        if (problems.length > 0)
            console.warn("TOPOLOGY MISMATCH root screen='" + Screen.name + "': "
                         + problems.join("; ") + "; views=[" + topologySource.describe() + "]")
        else
            console.log("TOPOLOGY root screen='" + Screen.name + "' view=" + view.id
                        + " rect=" + view.x + "," + view.y + " " + view.w + "x" + view.h
                        + " dpr=" + view.dpr + " matched")
    }

    // #22: apply the persisted pace once, from a single elected writer in this
    // process. Called when the service becomes Ready.
    function applyStartupSpeed() {
        if (startupSpeedApplied || !sceneReady)
            return
        startupSpeedApplied = true
        if (!topologySource.claimStartupSpeedWriter()) {
            console.log("TOPOLOGY startup speed: another containment is the writer")
            return
        }
        var persisted = 1
        if (root.configuration && root.configuration.Speed !== undefined)
            persisted = Number(root.configuration.Speed)
        if (!isFinite(persisted) || persisted <= 0)
            persisted = 1
        world.setSpeed(persisted)
        console.log("TOPOLOGY startup speed=" + persisted + " applied by screen='"
                    + Screen.name + "'")
    }

    Component.onCompleted: checkView()

    Timer {
        interval: 33
        running: !root.sceneReady
        repeat: true
        onTriggered: {
            root.elapsed += 0.033
            placeholder.requestPaint()
        }
    }

    Connections {
        target: world
        function onStatusChanged() {
            if (world.status === WorldServiceClient.Ready) {
                root.checkView()
                root.applyStartupSpeed()
            }
            if (!root.sceneReady)
                placeholder.requestPaint()
        }
        function onObjectsChanged() { root.refreshScene() }
        function onTickChanged() { root.refreshScene() }
    }

    // Placeholder while the service is not Ready. Unchanged from the original
    // wallpaper: a slow breathing ring with a central glow.
    Canvas {
        id: placeholder
        anchors.fill: parent
        visible: !root.sceneReady

        function paintPlaceholder(c, w, h, t) {
            var cx = w * .5, cy = h * .51
            c.reset(); c.fillStyle = "#07111f"; c.fillRect(0, 0, w, h)
            for (var i = 0; i < 72; i++) {
                var f = i / 72, a = f * 19.5 + t * (.25 + f * .4), r = 10 + f * Math.min(w, h) * .39
                c.beginPath(); c.fillStyle = i % 9 === 0 ? "#fff0b0" : "#83d9ff"
                c.globalAlpha = .5 + .5 * Math.sin(t * 3 + i)
                c.arc(cx + Math.cos(a) * r, cy + Math.sin(a) * r * .57, i % 9 === 0 ? 2 : 1.25, 0, Math.PI * 2)
                c.fill()
            }
            c.globalAlpha = 1; c.beginPath(); c.fillStyle = "#ffd66b"
            c.shadowColor = "#ffb43b"; c.shadowBlur = 24
            c.arc(cx, cy, 8, 0, Math.PI * 2); c.fill(); c.shadowBlur = 0
        }

        onPaint: {
            var c = getContext("2d"), w = width, h = height
            paintPlaceholder(c, w, h, root.elapsed)
        }
    }

    // The shipped composition (#15). One instance per containment; the object
    // list and the World->local offset are bound from the live client and the
    // authoritative topology. Visibility enforces the two rendering rules:
    // placeholder until Ready, and nothing at all without a matching view
    // (never the World origin).
    ComposedRenderer {
        id: scene
        objectName: "composedRenderer"
        anchors.fill: parent
        visible: root.sceneReady && root.hasView
        objects: world.objects
        viewX: root.hasView ? root.viewRect.x : 0
        viewY: root.hasView ? root.viewRect.y : 0
        autoQuality: root.autoQuality
        qualityPin: root.qualityPin
        meterRunning: root.autoQuality
        driveFrames: false
    }
}
