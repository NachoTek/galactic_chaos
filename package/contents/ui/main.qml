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
// Lifecycle (#24): the client drops objects the service tombstones
// (`removed: true`), so a star that ends in a supernova and a black hole that
// dissipates disappear from an already-connected wallpaper without waiting for
// a re-snapshot. Faint matter (nebulae, supernova remnants) arrives in the same
// object stream with `kind` `nebula` / `supernova-remnant` and is drawn behind
// the stars through the same projection/clip path.
//
// Real compositor topology delivery is out of scope for this ticket: the
// topology model is fed through its injectable source. With no matching view,
// World coordinates are used directly for this containment.
//
// No settings UI is added in this slice.
WallpaperItem {
    id: root

    property real elapsed: 0

    WorldServiceClient {
        id: world
        Component.onCompleted: start()
    }

    // PROVISIONAL topology ingestion: no supported compositor topology provider
    // is reachable from wallpaper QML (see src/qmlbridge/README.md). Nothing
    // feeds this source by default; with no view the World is drawn in
    // untranslated coordinates. A future slice can feed real KWin output
    // rectangles through this same injectable interface.
    JsonTopologySource {
        id: topologySource
    }
    TopologyModel {
        id: topology
        source: topologySource
    }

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
        function onStatusChanged() { canvas.requestPaint() }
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

            // Pick this containment's output view by Screen.name; if the
            // provisional topology has no matching view, World coordinates are
            // used directly (origin 0,0).
            var view = topology.viewForScreen(Screen.name)
            var ox = (view && view.w > 0) ? view.x : 0
            var oy = (view && view.h > 0) ? view.y : 0

            var objects = world.objects
            var i = 0

            // Pass 1: faint matter (nebulae, supernova remnants) behind the
            // stars, same projection and half-open per-view clip.
            for (i = 0; i < objects.length; i++) {
                var cloud = objects[i]
                if (!isCloud(cloud.kind))
                    continue
                var clx = cloud.x - ox, cly = cloud.y - oy
                if (clx < 0 || cly < 0 || clx >= w || cly >= h)
                    continue
                var cradius = cloud.radius !== undefined ? cloud.radius : 20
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
                // Half-open per-view clip: only draw inside this view.
                if (lx < 0 || ly < 0 || lx >= w || ly >= h)
                    continue
                var radius = o.radius !== undefined ? o.radius : 3
                var brightness = o.brightness !== undefined ? o.brightness : 1
                var central = o.kind === "central"
                var hole = o.kind === "blackhole"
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
