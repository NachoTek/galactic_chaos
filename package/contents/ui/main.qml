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
            for (var i = 0; i < objects.length; i++) {
                var o = objects[i]
                var lx = o.x - ox, ly = o.y - oy
                // Half-open per-view clip: only draw inside this view.
                if (lx < 0 || ly < 0 || lx >= w || ly >= h)
                    continue
                var radius = o.radius !== undefined ? o.radius : 3
                var brightness = o.brightness !== undefined ? o.brightness : 1
                var central = o.kind === "central"
                c.beginPath()
                c.fillStyle = central ? "#ffd66b" : "#9fe7ff"
                c.shadowColor = central ? "#ffb43b" : "#4fc3ff"
                c.shadowBlur = central ? 26 : 14
                c.globalAlpha = Math.max(0.15, Math.min(1, brightness))
                c.arc(lx, ly, central ? Math.max(radius, 4) : radius, 0, Math.PI * 2)
                c.fill()
            }
            c.globalAlpha = 1
            c.shadowBlur = 0
        }
    }
}
