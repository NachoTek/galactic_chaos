import QtQuick
import "ViewClip.js" as ViewClip

// NebulaLayer — soft radial glow for faint matter drawn behind the stars.
//
// Ticket #15. Handles `nebula` and `supernova-remnant` objects (RenderFrame's
// cloud stream arrives in the same object list). Each cloud is a radial
// gradient from its radius / brightness / rgb, composited additively, so
// overlapping clouds build up density instead of hiding each other.
//
// Quality knob: level 0 draws a two-stop soft gradient with a wide skirt;
// level 1 draws a tighter gradient; level 2 draws flat translucent discs (no
// gradient allocation). Clouds are order-tens, so per-cloud gradients are
// acceptable — unlike stars, which are order-hundreds to thousands.
//
// Surface seam (#29): `paintContent(c, w, h)` draws this layer into any 2D
// context, so the composition can paint it into a shared surface (selfPainting).

Item {
    id: layer

    property var objects: []
    property int qualityLevel: 0
    property real viewX: 0
    property real viewY: 0

    readonly property int drawnCount: _drawnCount
    property int _drawnCount: 0
    readonly property int gradientCount: _gradientCount
    property int _gradientCount: 0
    // Quality contract: gradients at 0/1, flat discs at 2.
    readonly property bool usesGradients: qualityLevel <= 1
    // Extra skirt radius multiplier so nebulae read at wallpaper scale.
    property real spread: 1.35

    // Shared-surface seam (#29): when false the composition paints this layer's
    // content into its own merged Canvas and this layer's Canvas stays hidden,
    // so the scene gets one full-screen surface instead of one per layer.
    property bool selfPainting: true
    onSelfPaintingChanged: if (selfPainting) canvas.requestPaint()

    signal painted()
    // Paints performed; lets tests prove the Canvas paint path executed.
    property int paintCount: 0

    function isCloud(kind) {
        return kind === "nebula" || kind === "supernova-remnant"
    }

    function colorOf(o) {
        if (o.r !== undefined && o.g !== undefined && o.b !== undefined)
            return { r: o.r, g: o.g, b: o.b }
        return o.kind === "supernova-remnant"
                ? { r: 1.0, g: 0.55, b: 0.4 }
                : { r: 0.55, g: 0.45, b: 0.85 }
    }

    function clipExtent(o) {
        // This layer's drawn extent for the clip rule: the half-width of the
        // square around a nebula's centre that must intersect the view.
        var r = (o.radius !== undefined ? o.radius : 20) * spread
        return r < 4 ? 4 : r
    }

    // The clip rule (ViewClip.js), with this layer's drawn extent. Counting
    // and painting both go through here, so they can never disagree: a nebula
    // straddling the seam of two views is counted and drawn on both sides.
    function drawsIn(o, lx, ly, w, h) {
        return ViewClip.draws(lx, ly, clipExtent(o), w, h)
    }

    function recompute() {
        var n = 0, w = width, h = height
        for (var i = 0; i < objects.length; ++i) {
            var o = objects[i]
            if (!isCloud(o.kind))
                continue
            var lx = o.x - viewX, ly = o.y - viewY
            if (!drawsIn(o, lx, ly, w, h))
                continue
            ++n
        }
        _drawnCount = n
    }

    onObjectsChanged: recompute()
    onQualityLevelChanged: recompute()
    onViewXChanged: recompute()
    onViewYChanged: recompute()
    onWidthChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    onHeightChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    Component.onCompleted: recompute()

    function refresh() {
        recompute()
        if (selfPainting)
            canvas.requestPaint()
    }

    // Draw this layer's objects into `c`, the 2D context of whichever Canvas
    // owns the surface: this layer's own, or the composition's merged object
    // surface (#29). Draw order and the additive composite stay the layer's.
    function paintContent(c, w, h) {
        c.globalCompositeOperation = "lighter"

        var level = layer.qualityLevel
        var gradients = 0

        for (var i = 0; i < layer.objects.length; ++i) {
            var o = layer.objects[i]
            if (!layer.isCloud(o.kind))
                continue
            var lx = o.x - layer.viewX, ly = o.y - layer.viewY
            if (!layer.drawsIn(o, lx, ly, w, h))
                continue

            var radius = (o.radius !== undefined ? o.radius : 20) * layer.spread
            if (radius < 4)
                radius = 4
            var brightness = o.brightness !== undefined ? o.brightness : 0.5
            brightness = Math.max(0.02, Math.min(1, brightness))
            var col = layer.colorOf(o)

            if (level >= 2) {
                // Cheapest: a single translucent disc.
                c.fillStyle = Qt.rgba(col.r, col.g, col.b, 0.10 * brightness)
                c.beginPath()
                c.arc(lx, ly, radius, 0, Math.PI * 2)
                c.fill()
                continue
            }

            var inner = level <= 0 ? 0.55 : 0.35
            var peak = (level <= 0 ? 0.42 : 0.28) * brightness
            var g = c.createRadialGradient(lx, ly, 0, lx, ly, radius)
            g.addColorStop(0, Qt.rgba(col.r, col.g, col.b, peak))
            g.addColorStop(inner, Qt.rgba(col.r, col.g, col.b, peak * 0.45))
            g.addColorStop(1, Qt.rgba(col.r, col.g, col.b, 0))
            ++gradients
            c.fillStyle = g
            c.fillRect(lx - radius, ly - radius, radius * 2, radius * 2)
        }

        c.globalCompositeOperation = "source-over"
        layer._gradientCount = gradients
        ++layer.paintCount
        layer.painted()
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        visible: layer.selfPainting
        renderStrategy: Canvas.Cooperative

        onPaint: {
            var c = getContext("2d")
            c.reset()
            layer.paintContent(c, width, height)
        }
    }
}
