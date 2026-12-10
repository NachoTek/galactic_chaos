import QtQuick
import org.kde.plasma.plasmoid
import org.nachotek.galacticchaos 1.0

// Galactic Chaos wallpaper root (one instance per Plasma containment).
//
// The WorldServiceClient is the project C++ D-Bus bridge (the host has no
// QtDBus QML module). The service hosts the real headless simulation, so when
// it is reachable we draw its live objects as glowing points, projected from
// World space through the topology model. Otherwise the original static
// placeholder is drawn unchanged.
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
// object stream with `kind` `nebula` / `supernova-remnant` and is drawn behind
// the stars through the same projection/clip path.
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
            canvas.requestPaint()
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

    // Cross-check this root's own Screen.* values against the matching output
    // and log any disagreement. Geometry is not inferred from the root; this
    // is a diagnostic for the authoritative provider.
    function checkView() {
        var view = localView()
        if (!view || !view.w || view.w <= 0) {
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
        if (startupSpeedApplied || world.status !== WorldServiceClient.Ready)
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
        running: world.status !== WorldServiceClient.Ready
        repeat: true
        onTriggered: {
            root.elapsed += 0.033
            canvas.requestPaint()
        }
    }

    Connections {
        target: world
        function onStatusChanged() {
            if (world.status === WorldServiceClient.Ready) {
                root.checkView()
                root.applyStartupSpeed()
            }
            canvas.requestPaint()
        }
        function onObjectsChanged() { canvas.requestPaint() }
        function onTickChanged() {
            if (world.status === WorldServiceClient.Ready)
                canvas.requestPaint()
        }
    }

    Canvas {
        id: canvas
        anchors.fill: parent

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

        // Colour of a published object. Objects carry r/g/b (linear-ish 0..1);
        // older/simple payloads fall back to the kind defaults.
        function objectColor(o) {
            if (o.r !== undefined && o.g !== undefined && o.b !== undefined) {
                return Qt.rgba(o.r, o.g, o.b, 1)
            }
            if (o.kind === "central")
                return "#ffd66b"
            if (o.kind === "blackhole")
                return "#8c59f2"
            if (o.kind === "nebula")
                return "#8c73d9"
            if (o.kind === "supernova-remnant")
                return "#ff8c66"
            return "#9fe7ff"
        }

        function isCloud(kind) {
            return kind === "nebula" || kind === "supernova-remnant"
        }

        onPaint: {
            var c = getContext("2d"), w = width, h = height

            if (world.status !== WorldServiceClient.Ready) {
                paintPlaceholder(c, w, h, root.elapsed)
                return
            }

            c.reset(); c.fillStyle = "#05070d"; c.fillRect(0, 0, w, h)

            // Pick this containment's half-open output view by Screen.name.
            // No matching view means the authoritative topology did not
            // describe this output: render nothing (never the World origin).
            var view = localView()
            if (!view || !(view.w > 0) || !(view.h > 0))
                return
            var ox = view.x
            var oy = view.y

            var objects = world.objects
            var i = 0

            // Pass 1: faint matter (nebulae, supernova remnants) behind the
            // stars, same projection and half-open per-view clip.
            for (i = 0; i < objects.length; i++) {
                var cloud = objects[i]
                if (!isCloud(cloud.kind))
                    continue
                var clx = cloud.x - ox, cly = cloud.y - oy
                var cradius = cloud.radius !== undefined ? cloud.radius : 20
                // Draw when the glow circle intersects this half-open view.
                // Canvas clips at the view edge, so an object straddling the
                // seam is rendered (clipped) on both sides: deliberate seam
                // continuity, never a duplicate object.
                var cextent = Math.max(cradius, 4) + 34
                if (clx + cextent < 0 || cly + cextent < 0 || clx - cextent >= w || cly - cextent >= h)
                    continue
                var cbrightness = cloud.brightness !== undefined ? cloud.brightness : 0.5
                c.beginPath()
                c.fillStyle = objectColor(cloud)
                c.shadowColor = objectColor(cloud)
                c.shadowBlur = 30
                c.globalAlpha = Math.max(0.02, Math.min(1, cbrightness)) * 0.35
                c.arc(clx, cly, Math.max(cradius, 4), 0, Math.PI * 2)
                c.fill()
            }

            // Pass 2: stars, central masses and black holes.
            for (i = 0; i < objects.length; i++) {
                var o = objects[i]
                if (isCloud(o.kind))
                    continue
                var lx = o.x - ox, ly = o.y - oy
                var radius = o.radius !== undefined ? o.radius : 3
                var brightness = o.brightness !== undefined ? o.brightness : 1
                var central = o.kind === "central"
                var hole = o.kind === "blackhole"
                // Draw when the glow circle intersects this half-open view;
                // the Canvas clips at the view edge (deliberate seam
                // continuity for an object straddling two outputs).
                var extent = Math.max(radius, central || hole ? 4 : radius) + 30
                if (lx + extent < 0 || ly + extent < 0 || lx - extent >= w || ly - extent >= h)
                    continue
                c.beginPath()
                c.fillStyle = objectColor(o)
                if (hole) {
                    c.shadowColor = "#7b3ff2"
                } else {
                    c.shadowColor = central ? "#ffb43b" : "#4fc3ff"
                }
                c.shadowBlur = central ? 26 : (hole ? 18 : 14)
                c.globalAlpha = Math.max(0.15, Math.min(1, brightness))
                c.arc(lx, ly, (central || hole) ? Math.max(radius, 4) : radius, 0, Math.PI * 2)
                c.fill()
                // A black hole reads as absence of light: punch a dark core out
                // of the violet glow so it never looks like a bright star.
                if (hole) {
                    c.shadowBlur = 0
                    c.globalAlpha = 1
                    c.fillStyle = "#05070d"
                    c.beginPath()
                    c.arc(lx, ly, Math.max(radius * 0.55, 2), 0, Math.PI * 2)
                    c.fill()
                    c.fillStyle = objectColor(o)
                }
            }
            c.globalAlpha = 1
            c.shadowBlur = 0
        }
    }
}
