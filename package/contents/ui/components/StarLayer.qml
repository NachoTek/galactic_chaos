import QtQuick
import "ViewClip.js" as ViewClip

// StarLayer — additive soft-glow sprites for RenderKind::Star and
// RenderKind::Debris objects.
//
// Ticket #15. Central masses / black holes are the CentralMassLayer's job and
// nebulae are the NebulaLayer's. Tidally stripped debris (#81) is small
// luminous matter that follows the same glow/clip path as Stars. Keeping the
// layers separate lets each one pick the cheapest correct technique and lets
// the topology agent compose them without touching this file.
//
// Performance contract (see docs/render-performance.md):
//  - one Canvas paint per published frame, never per animation tick;
//  - no per-star gradient objects: the glow is a small number of concentric
//    additive discs, whose colour strings are memoised in `_palette`;
//  - `globalCompositeOperation = "lighter"` gives the additive glow;
//  - the paint loop allocates nothing except bounded palette entries.
//
// Quality knob: `qualityLevel` 0 (full) .. 2 (cheapest) drives `glowPasses`
// and `effectiveScale`. The integrator wires FrameMeter.qualityLevel into it.
//
// Surface seam (#29): `paintContent(c, w, h)` draws this layer into any 2D
// context, so the composition can paint it into a shared surface (selfPainting).

Item {
    id: layer

    // RenderObject-shaped dictionaries: {kind, x, y, radius, brightness, r,g,b}
    property var objects: []
    property int qualityLevel: 0
    // World -> view offset (subtracted from object x/y). Together with this
    // item's size it is the view the clip rule tests against.
    property real viewX: 0
    property real viewY: 0
    // Pixels per World unit; 1 is the wallpaper's original projection.
    property real viewZoom: 1
    // Additional global sprite scaling for wallpaper readability. Simulation
    // radii are logical world units and can be sub-pixel; a boost keeps the
    // swarm legible without changing the model.
    property real spriteScale: 1.8
    // Test seam: skip the Canvas paint while still computing drawnCount.
    property bool paintEnabled: true
    // Shared-surface seam (#29): when false the composition paints this layer's
    // content into its own merged Canvas and this layer's Canvas stays hidden,
    // so the scene gets one full-screen surface instead of one per layer.
    property bool selfPainting: true
    onSelfPaintingChanged: if (selfPainting) canvas.requestPaint()

    readonly property int glowPasses: qualityLevel <= 0 ? 2 : (qualityLevel === 1 ? 1 : 0)
    readonly property real effectiveScale: spriteScale
                                           * (qualityLevel <= 0 ? 1.0
                                              : qualityLevel === 1 ? 0.85 : 0.7)
    // Number of stars that survived the per-view clip. Recomputed off the
    // paint path so tests can assert it without rendering.
    readonly property int drawnCount: _drawnCount
    property int _drawnCount: 0

    // Bounded memo table keyed by quantised colour + alpha bucket.
    property var _palette: ({})
    property int _paletteEntries: 0

    signal painted()
    // Paints performed; lets tests prove the Canvas paint path executed.
    property int paintCount: 0

    function isStarLike(kind) {
        return kind === undefined || kind === null || kind === ""
            || kind === "star" || kind === "debris"
    }

    // Tidal deformation fields (#82): stretch >= 1 along stretchAngle,
    // narrow <= 1 across it. Missing fields mean an undeformed round body.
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

    function baseColor(o) {
        if (o.r !== undefined && o.g !== undefined && o.b !== undefined)
            return { r: o.r, g: o.g, b: o.b }
        return { r: 0.62, g: 0.9, b: 1.0 } // cool blue-white default
    }

    // Quantise to 16 steps per channel and 8 alpha steps; the palette is
    // bounded (<= a few hundred entries) and created once per colour/alpha.
    function tint(r, g, b, a) {
        var qr = Math.round(r * 15), qg = Math.round(g * 15), qb = Math.round(b * 15)
        var qa = Math.round(a * 7)
        var key = qr + "," + qg + "," + qb + "," + qa
        var s = _palette[key]
        if (s === undefined) {
            s = Qt.rgba(qr / 15, qg / 15, qb / 15, qa / 8)
            _palette[key] = s
            ++_paletteEntries
        }
        return s
    }

    function clipExtent(o) {
        // This layer's drawn extent for the clip rule: the half-width of the
        // square around a star's centre that must intersect the view. A
        // stretched body uses its elongated half-axis (#82).
        var r = (o.radius !== undefined ? o.radius : 0.8) * stretchOf(o)
        return Math.max(r * 6, 2)
    }

    // The clip rule (ViewClip.js), with this layer's drawn extent. Counting
    // and painting both go through here, so they can never disagree: a star
    // straddling the seam of two views is counted and drawn on both sides.
    function drawsIn(o, lx, ly, w, h) {
        return ViewClip.draws(lx, ly, clipExtent(o), w, h)
    }

    function recompute() {
        var n = 0
        // The visible World rectangle is size / zoom when the projection is
        // scaled into a fixed-size window.
        var w = width / viewZoom, h = height / viewZoom
        for (var i = 0; i < objects.length; ++i) {
            var o = objects[i]
            if (!isStarLike(o.kind) || o.nativeCore === true)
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
    onViewZoomChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    onWidthChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    onHeightChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    Component.onCompleted: recompute()

    function refresh() {
        recompute()
        if (selfPainting)
            canvas.requestPaint()
    }

    // Paint one tidally deformed body (#82). Its long axis points along
    // stretchAngle toward the black hole; narrow compresses the cross axis.
    // The transform is local so all other stars keep the fast round path.
    function paintDeformed(c, lx, ly, core, o, col, brightness, passes, stretch, narrow, angle) {
        c.save()
        c.translate(lx, ly)
        c.rotate(angle)
        c.scale(stretch, narrow)
        if (o.textured) {
            if (passes > 0 && brightness > 0.45) {
                c.fillStyle = Qt.rgba(col.r, col.g, col.b, 0.36 * (brightness - 0.45))
                c.beginPath()
                c.arc(0, 0, core * 2.5, 0, Math.PI * 2)
                c.fill()
            }
            c.fillStyle = Qt.rgba(col.r, col.g, col.b, brightness)
            c.beginPath()
            c.arc(0, 0, core * 0.92, 0, Math.PI * 2)
            c.fill()
            c.restore()
            return
        }
        for (var p = passes; p >= 1; --p) {
            var glowR = core * (2.2 + 1.6 * p)
            c.globalAlpha = 1
            c.fillStyle = layer.tint(col.r, col.g, col.b,
                                     Math.min(0.5, 0.16 * brightness / p))
            c.beginPath()
            c.arc(0, 0, glowR, 0, Math.PI * 2)
            c.fill()
        }
        c.fillStyle = layer.tint(col.r, col.g, col.b,
                                 Math.min(1, 0.55 + 0.45 * brightness))
        c.beginPath()
        c.arc(0, 0, core, 0, Math.PI * 2)
        c.fill()
        c.restore()
    }

    // Draw this layer's objects into `c`, the 2D context of whichever Canvas
    // owns the surface: this layer's own, or the composition's merged object
    // surface (#29). Draw order and the additive composite stay the layer's.
    function paintContent(c, w, h) {
        if (!paintEnabled)
            return
        // With a zoom, draw World-unit coordinates through a scaled context;
        // clip counts the visible World rectangle size / zoom. A recording
        // context without a scale stays on the zoom-1 path.
        var zoom = (layer.viewZoom !== 1 && typeof c.scale === "function") ? layer.viewZoom : 1
        if (zoom !== 1) {
            c.save()
            c.scale(zoom, zoom)
        }
        var viewW = w / zoom, viewH = h / zoom
        c.globalCompositeOperation = "lighter"

        var scale = layer.effectiveScale
        var passes = layer.glowPasses

        for (var i = 0; i < layer.objects.length; ++i) {
            var o = layer.objects[i]
            if (!layer.isStarLike(o.kind) || o.nativeCore === true)
                continue
            var lx = o.x - layer.viewX, ly = o.y - layer.viewY
            if (!layer.drawsIn(o, lx, ly, viewW, viewH))
                continue

            var r = o.radius !== undefined ? o.radius : 0.8
            var core = o.textured && o.kind === "star" ? r * scale : Math.max(r * scale, 0.7)
            var brightness = o.brightness !== undefined ? o.brightness : 1
            brightness = Math.max(o.textured ? 0 : 0.12, Math.min(1, brightness))
            var col = layer.baseColor(o)

            if (layer.isDeformed(o)) {
                layer.paintDeformed(c, lx, ly, core, o, col, brightness, passes,
                                    layer.stretchOf(o), layer.narrowOf(o),
                                    layer.stretchAngleOf(o))
                continue
            }

            if (o.textured) {
                if (passes > 0 && brightness > 0.45) {
                    c.fillStyle = Qt.rgba(col.r, col.g, col.b, 0.36 * (brightness - 0.45))
                    c.beginPath()
                    c.arc(lx, ly, core * 2.5, 0, Math.PI * 2)
                    c.fill()
                }
                c.fillStyle = brightness < 0.12
                    ? Qt.rgba(col.r, col.g, col.b, brightness)
                    : layer.tint(col.r, col.g, col.b, brightness)
                if (core >= 1.0) {
                    c.beginPath()
                    c.arc(lx, ly, core, 0, Math.PI * 2)
                    c.fill()
                } else {
                    // The rectangle has approximately the area of a disc.
                    const half = core * 0.886
                    c.fillRect(lx - half, ly - half, half * 2, half * 2)
                }
                continue
            }

            // Outer glow: concentric additive discs, largest/faintest first.
            for (var p = passes; p >= 1; --p) {
                var glowR = core * (2.2 + 1.6 * p)
                c.globalAlpha = 1
                c.fillStyle = layer.tint(col.r, col.g, col.b,
                                         Math.min(0.5, 0.16 * brightness / p))
                c.beginPath()
                c.arc(lx, ly, glowR, 0, Math.PI * 2)
                c.fill()
            }

            // Bright core (also the fallback at the cheapest quality).
            c.fillStyle = layer.tint(col.r, col.g, col.b,
                                     Math.min(1, 0.55 + 0.45 * brightness))
            c.beginPath()
            c.arc(lx, ly, core, 0, Math.PI * 2)
            c.fill()
        }

        c.globalAlpha = 1
        c.globalCompositeOperation = "source-over"
        if (zoom !== 1)
            c.restore()
        ++layer.paintCount
        layer.painted()
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        visible: layer.paintEnabled && layer.selfPainting
        // Cooperative is the default and avoids blocking the render thread.
        renderStrategy: Canvas.Cooperative

        onPaint: {
            var c = getContext("2d")
            c.reset()
            layer.paintContent(c, width, height)
        }
    }
}
