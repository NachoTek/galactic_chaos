import QtQuick
import "ViewClip.js" as ViewClip

// CentralMassLayer — the massive object at each galaxy's centre.
//
// Ticket #15. Two distinct treatments, matching GLOSSARY.md:
//  - `central` (dense core): a white-gold bloom with a bright inner core and a
//    faint accretion skirt. Reads as a light source.
//  - `blackhole`: the inverse — a violet rim, a gravitational-darkening falloff
//    toward an event horizon that is punched out to the background colour, and
//    an optional thin photon ring. Never a bright dot.
//
// Quality knob: level 0 adds the outer skirt/photon ring, level 1 keeps the
// essential core + rim, level 2 drops to flat discs/rings (no gradients).
//
// Surface seam (#29): `paintContent(c, w, h)` draws this layer into any 2D
// context, so the composition can paint it into a shared surface (selfPainting).

Item {
    id: layer

    property var objects: []
    property int qualityLevel: 0
    property real viewX: 0
    property real viewY: 0
    // Pixels per World unit; 1 is the wallpaper's original projection.
    property real viewZoom: 1
    // Background colour used to punch the event horizon; must match the
    // BackgroundLayer's base so the hole reads as absence of light.
    property color voidColor: "#05070d"
    property real spriteScale: 1.6
    // Shared-surface seam (#29): when false the composition paints this layer's
    // content into its own merged Canvas and this layer's Canvas stays hidden,
    // so the scene gets one full-screen surface instead of one per layer.
    property bool selfPainting: true
    onSelfPaintingChanged: if (selfPainting) canvas.requestPaint()

    readonly property int drawnCount: _drawnCount
    property int _drawnCount: 0
    readonly property int centralCount: _centralCount
    property int _centralCount: 0
    readonly property int blackHoleCount: _blackHoleCount
    property int _blackHoleCount: 0
    // Quality contract: full bloom/rim at 0, essential at 1, flat at 2.
    readonly property bool detailedTreatment: qualityLevel <= 1
    readonly property bool outerSkirt: qualityLevel <= 0

    signal painted()
    // Paints performed; lets tests prove the Canvas paint path executed.
    property int paintCount: 0

    function isCentral(kind) { return kind === "central" || kind === "central-mass" }
    function isHole(kind) { return kind === "blackhole" || kind === "black-hole" }

    function colorOf(o, fallback) {
        if (o.r !== undefined && o.g !== undefined && o.b !== undefined)
            return { r: o.r, g: o.g, b: o.b }
        return fallback
    }

    function clipExtent(o) {
        // This layer's drawn extent for the clip rule: the half-width of the
        // square around a mass's centre that must intersect the view.
        var scale = o.textured ? layer.spriteScale * 5.5 : 2
        var r = (o.radius !== undefined ? o.radius : 1) * scale
        return r < 2 ? 2 : r
    }

    // The clip rule (ViewClip.js), with this layer's drawn extent. Counting
    // and painting both go through here, so they can never disagree: a mass
    // straddling the seam of two views is counted and drawn on both sides.
    function drawsIn(o, lx, ly, w, h) {
        return ViewClip.draws(lx, ly, clipExtent(o), w, h)
    }

    function recompute() {
        var n = 0, central = 0, holes = 0
        var w = width / viewZoom, h = height / viewZoom
        for (var i = 0; i < objects.length; ++i) {
            var o = objects[i]
            if (!isCentral(o.kind) && !isHole(o.kind))
                continue
            var lx = o.x - viewX, ly = o.y - viewY
            if (!drawsIn(o, lx, ly, w, h))
                continue
            ++n
            if (isHole(o.kind)) ++holes; else ++central
        }
        _drawnCount = n
        _centralCount = central
        _blackHoleCount = holes
    }

    onObjectsChanged: recompute()
    onQualityLevelChanged: recompute()
    onViewXChanged: recompute()
    onViewYChanged: recompute()
    onViewZoomChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    onWidthChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    onHeightChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    Component.onCompleted: recompute()

    function refresh() {
        recompute()
        if (selfPainting)
            canvas.requestPaint()
    }

    function paintCentral(c, lx, ly, core, col, level, textured) {
        // Outer bloom.
        if (level <= 1) {
            var bloomR = core * (level === 0 ? 5.5 : 3.6)
            var g = c.createRadialGradient(lx, ly, 0, lx, ly, bloomR)
            g.addColorStop(0, Qt.rgba(col.r, col.g, col.b, 0.55))
            g.addColorStop(0.4, Qt.rgba(col.r, col.g, col.b, 0.20))
            g.addColorStop(1, Qt.rgba(col.r, col.g, col.b, 0))
            c.fillStyle = g
            c.fillRect(lx - bloomR, ly - bloomR, bloomR * 2, bloomR * 2)
        }
        // Dense hot core.
        if (textured) {
            for (var j = 0; j < 12; ++j) {
                var theta = j * 2.399963
                var spread = Math.sqrt(j / 12) * core * 1.6
                c.fillStyle = Qt.rgba(1, 0.91, 0.72, 0.65 - 0.025 * j)
                c.beginPath()
                c.arc(lx + Math.cos(theta) * spread, ly + Math.sin(theta) * spread,
                      Math.max(0.45, core * 0.2), 0, Math.PI * 2)
                c.fill()
            }
        } else {
            c.fillStyle = "#fff6d8"
            c.beginPath()
            c.arc(lx, ly, core, 0, Math.PI * 2)
            c.fill()
        }
    }

    function paintBlackHole(c, lx, ly, radius, col, level) {
        var rim = radius * (level === 0 ? 1.9 : 1.5)
        // Violet rim glow.
        if (level <= 1) {
            var g = c.createRadialGradient(lx, ly, radius * 0.5, lx, ly, rim)
            g.addColorStop(0, Qt.rgba(col.r, col.g, col.b, 0.0))
            g.addColorStop(0.55, Qt.rgba(col.r, col.g, col.b, 0.55))
            g.addColorStop(1, Qt.rgba(col.r, col.g, col.b, 0))
            c.fillStyle = g
            c.fillRect(lx - rim, ly - rim, rim * 2, rim * 2)
        } else {
            c.strokeStyle = Qt.rgba(col.r, col.g, col.b, 0.6)
            c.lineWidth = Math.max(1, radius * 0.35)
            c.beginPath()
            c.arc(lx, ly, radius, 0, Math.PI * 2)
            c.stroke()
        }
        // Gravitational darkening: dim violet rings from rim to horizon.
        for (var k = 0; k < 3; ++k) {
            var f = 0.9 - k * 0.25
            c.fillStyle = Qt.rgba(col.r * 0.5, col.g * 0.4, col.b, 0.10 * f)
            c.beginPath()
            c.arc(lx, ly, radius * (0.55 + k * 0.22), 0, Math.PI * 2)
            c.fill()
        }
        // Event horizon: punch out to the void colour.
        c.fillStyle = layer.voidColor
        c.beginPath()
        c.arc(lx, ly, radius * 0.52, 0, Math.PI * 2)
        c.fill()
        // Thin photon ring at the horizon edge.
        if (level === 0) {
            c.strokeStyle = Qt.rgba(0.85, 0.75, 1.0, 0.75)
            c.lineWidth = 1
            c.beginPath()
            c.arc(lx, ly, radius * 0.56, 0, Math.PI * 2)
            c.stroke()
        }
    }

    // Draw this layer's objects into `c`, the 2D context of whichever Canvas
    // owns the surface: this layer's own, or the composition's merged object
    // surface (#29). Draw order and the per-object composite stay the layer's.
    function paintContent(c, w, h) {
        var zoom = (layer.viewZoom !== 1 && typeof c.scale === "function") ? layer.viewZoom : 1
        if (zoom !== 1) {
            c.save()
            c.scale(zoom, zoom)
        }
        var viewW = w / zoom, viewH = h / zoom
        c.globalCompositeOperation = "lighter"

        var level = layer.qualityLevel

        for (var i = 0; i < layer.objects.length; ++i) {
            var o = layer.objects[i]
            var hole = layer.isHole(o.kind)
            if (!hole && !layer.isCentral(o.kind))
                continue
            var lx = o.x - layer.viewX, ly = o.y - layer.viewY
            if (!layer.drawsIn(o, lx, ly, viewW, viewH))
                continue

            var radius = (o.radius !== undefined ? o.radius : 2) * layer.spriteScale
            if (radius < 2)
                radius = 2

            if (o.textured)
                c.globalAlpha = o.brightness
            if (hole) {
                // Rims composite normally; the horizon punch needs
                // source-over to actually darken.
                c.globalCompositeOperation = "source-over"
                layer.paintBlackHole(c, lx, ly, radius,
                                     layer.colorOf(o, { r: 0.55, g: 0.35, b: 0.95 }),
                                     level)
                c.globalCompositeOperation = "lighter"
            } else {
                layer.paintCentral(c, lx, ly, radius,
                                   layer.colorOf(o, { r: 1.0, g: 0.84, b: 0.42 }),
                                   level, o.textured === true)
            }
            c.globalAlpha = 1
        }

        c.globalCompositeOperation = "source-over"
        if (zoom !== 1)
            c.restore()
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
