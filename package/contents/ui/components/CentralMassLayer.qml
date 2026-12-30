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

    // Tidal deformation fields (#82) for dense cores; black holes themselves
    // keep their horizon shape and horizon-contact behaviour.
    function stretchOf(o) {
        var s = o.stretch
        return (s !== undefined && s !== null && s > 1) ? s : 1
    }
    function narrowOf(o) {
        var n = o.narrow
        return (n !== undefined && n !== null && n > 0 && n < 1) ? n : 1
    }
    function stretchAngleOf(o) {
        var a = o.stretchAngle
        return (a === undefined || a === null || !isFinite(a)) ? 0 : a
    }
    function isDeformed(o) {
        return stretchOf(o) > 1.000000000001 || narrowOf(o) < 0.999999999999
    }

    function colorOf(o, fallback) {
        if (o.r !== undefined && o.g !== undefined && o.b !== undefined)
            return { r: o.r, g: o.g, b: o.b }
        return fallback
    }

    // The World-unit radius of a black hole's event horizon. The same value
    // is the dark edge painted here and the capture boundary in the World.
    function horizonRadius(o) {
        var r = (o && o.radius !== undefined) ? o.radius : 0
        return r > 0 ? r : 0
    }

    // Glow/rim may extend beyond the horizon, but the dark edge never grows
    // with quality or sprite scale. Keep the clip extent covering the glow.
    function blackHoleGlowRadius(horizon, level) {
        var factor = level === 0 ? 2.0 : (level === 1 ? 1.75 : 1.25)
        var pad = level === 2 ? 1.5 : 2.0
        return Math.max(horizon * factor, horizon + pad)
    }

    function blackHoleExtent(o) {
        return blackHoleGlowRadius(horizonRadius(o), 0)
    }

    function clipExtent(o) {
        // This layer's drawn extent for the clip rule: the half-width of the
        // square around a mass's centre that must intersect the view.
        if (isHole(o.kind))
            return blackHoleExtent(o)
        var scale = o.textured ? layer.spriteScale * 5.5 : 2
        var r = (o.radius !== undefined ? o.radius : 1) * scale * stretchOf(o)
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

    function paintBlackHole(c, lx, ly, horizon, col, level) {
        if (!(horizon > 0))
            return
        var rim = blackHoleGlowRadius(horizon, level)
        // Violet glow outside the horizon; it may extend well past the dark
        // edge, which is what makes a small horizon visible.
        if (level <= 1) {
            var g = c.createRadialGradient(lx, ly, horizon * 0.5, lx, ly, rim)
            g.addColorStop(0, Qt.rgba(col.r, col.g, col.b, 0.0))
            g.addColorStop(0.55, Qt.rgba(col.r, col.g, col.b, 0.55))
            g.addColorStop(1, Qt.rgba(col.r, col.g, col.b, 0))
            c.fillStyle = g
            c.fillRect(lx - rim, ly - rim, rim * 2, rim * 2)
        } else {
            c.strokeStyle = Qt.rgba(col.r, col.g, col.b, 0.6)
            c.lineWidth = Math.max(1, horizon * 0.35)
            c.beginPath()
            c.arc(lx, ly, horizon + Math.max(1, (rim - horizon) * 0.5), 0, Math.PI * 2)
            c.stroke()
        }
        // Gravitational darkening: dim violet rings from rim toward horizon.
        if (level <= 1) {
            for (var k = 0; k < 3; ++k) {
                var f = 0.9 - k * 0.25
                var span = rim - horizon
                var ring = horizon + span * (0.25 + 0.25 * k)
                c.fillStyle = Qt.rgba(col.r * 0.5, col.g * 0.4, col.b, 0.10 * f)
                c.beginPath()
                c.arc(lx, ly, ring, 0, Math.PI * 2)
                c.fill()
            }
        }
        // Event horizon: punch out to the void colour at exactly the World
        // radius published in the Frame.
        c.fillStyle = layer.voidColor
        c.beginPath()
        c.arc(lx, ly, horizon, 0, Math.PI * 2)
        c.fill()
        // Thin photon ring just outside the horizon edge.
        if (level === 0) {
            c.strokeStyle = Qt.rgba(0.85, 0.75, 1.0, 0.75)
            c.lineWidth = 1
            c.beginPath()
            c.arc(lx, ly, horizon + Math.min(1.0, Math.max(0.25, horizon * 0.05)),
                  0, Math.PI * 2)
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
        paintWorld(c, w / zoom, h / zoom)
        if (zoom !== 1)
            c.restore()
    }

    // Compose in World units relative to the View origin. The surface owner
    // applies camera zoom and any raster scaling before calling this pass.
    function paintWorld(c, viewW, viewH) {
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

            if (o.textured)
                c.globalAlpha = o.brightness
            if (hole) {
                // Rims composite normally; the horizon punch needs
                // source-over to actually darken. The horizon radius is a
                // World-unit length: context zoom scales it with the View.
                c.globalCompositeOperation = "source-over"
                layer.paintBlackHole(c, lx, ly, layer.horizonRadius(o),
                                     layer.colorOf(o, { r: 0.55, g: 0.35, b: 0.95 }),
                                     level)
                c.globalCompositeOperation = "lighter"
            } else {
                var radius = (o.radius !== undefined ? o.radius : 2) * layer.spriteScale
                if (radius < 2)
                    radius = 2
                var col = layer.colorOf(o, { r: 1.0, g: 0.84, b: 0.42 })
                if (layer.isDeformed(o)) {
                    c.save()
                    c.translate(lx, ly)
                    c.rotate(layer.stretchAngleOf(o))
                    c.scale(layer.stretchOf(o), layer.narrowOf(o))
                    layer.paintCentral(c, 0, 0, radius, col, level, o.textured === true)
                    c.restore()
                } else {
                    layer.paintCentral(c, lx, ly, radius, col, level, o.textured === true)
                }
            }
            c.globalAlpha = 1
        }

        c.globalCompositeOperation = "source-over"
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
