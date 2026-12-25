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
    // Pixels per World unit; 1 is the wallpaper's original projection.
    property real viewZoom: 1

    readonly property int drawnCount: _drawnCount
    property int _drawnCount: 0
    readonly property int gradientCount: _gradientCount
    property int _gradientCount: 0
    readonly property int texturedDrawCount: _texturedDrawCount
    property int _texturedDrawCount: 0
    // Quality contract: gradients at 0/1, flat discs at 2.
    readonly property bool usesGradients: qualityLevel <= 1
    // Extra skirt radius multiplier so nebulae read at wallpaper scale.
    property real spread: 1.35

    // Shared-surface seam (#29): when false the composition paints this layer's
    // content into its own merged Canvas and this layer's Canvas stays hidden,
    // so the scene gets one full-screen surface instead of one per layer.
    property bool selfPainting: true
    property Canvas textureCanvas: canvas
    readonly property var cloudTextures: [
        Qt.resolvedUrl("nebulae/emission.png"),
        Qt.resolvedUrl("nebulae/reflection.png"),
        Qt.resolvedUrl("nebulae/bipolar.png")
    ]

    // Indices follow GalaxyMorphology in the frame model.
    readonly property var galaxyTextures: [
        Qt.resolvedUrl("galaxies/spiral.png"),
        Qt.resolvedUrl("galaxies/barred.png"),
        Qt.resolvedUrl("galaxies/elliptical.png"),
        Qt.resolvedUrl("galaxies/irregular.png"),
        Qt.resolvedUrl("galaxies/lenticular.png"),
        Qt.resolvedUrl("galaxies/irregular.png")
    ]

    Connections {
        target: layer.textureCanvas
        function onImageLoaded() { layer.textureCanvas.requestPaint() }
    }

    Component.onCompleted: {
        for (var i = 0; i < cloudTextures.length; ++i)
            textureCanvas.loadImage(cloudTextures[i])
        for (var j = 0; j < galaxyTextures.length - 1; ++j)
            textureCanvas.loadImage(galaxyTextures[j])
        recompute()
    }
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
        return Math.max(4, r) * (o.textured ? 1.2 : 1)
    }

    // The clip rule (ViewClip.js), with this layer's drawn extent. Counting
    // and painting both go through here, so they can never disagree: a nebula
    // straddling the seam of two views is counted and drawn on both sides.
    function drawsIn(o, lx, ly, w, h) {
        return ViewClip.draws(lx, ly, clipExtent(o), w, h)
    }

    function recompute() {
        var n = 0, w = width / viewZoom, h = height / viewZoom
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
    onViewZoomChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    onWidthChanged: { recompute(); if (selfPainting) canvas.requestPaint() }
    onHeightChanged: { recompute(); if (selfPainting) canvas.requestPaint() }

    function refresh() {
        recompute()
        if (selfPainting)
            canvas.requestPaint()
    }

    function paintGlow(c, x, y, radius, col, alpha) {
        var glow = c.createRadialGradient(x, y, 0, x, y, radius)
        glow.addColorStop(0, Qt.rgba(col.r, col.g, col.b, alpha))
        glow.addColorStop(0.48, Qt.rgba(col.r, col.g, col.b, alpha * 0.36))
        glow.addColorStop(1, Qt.rgba(col.r, col.g, col.b, 0))
        c.fillStyle = glow
        c.fillRect(x - radius, y - radius, radius * 2, radius * 2)
    }

    function paintNebula(c, x, y, radius, objectId, brightness, col) {
        var seed = Number(objectId) || 0
        var texture = cloudTextures[seed % cloudTextures.length]
        if (!textureCanvas.isImageLoaded(texture)) {
            paintGlow(c, x, y, radius, col, brightness * 0.22)
            return 1
        }
        c.save()
        c.translate(x, y)
        c.rotate(seed * 2.399963 % (2 * Math.PI))
        c.globalAlpha = brightness * 0.88
        c.drawImage(texture, -radius, -radius, radius * 2, radius * 2)
        c.restore()
        return 0
    }

    function paintGalaxyLight(c, o, x, y) {
        var texture = galaxyTextures[o.lightProfile]
        if (!texture || !textureCanvas.isImageLoaded(texture))
            return false
        var r = o.lightRadius
        c.save()
        c.translate(x, y)
        c.rotate(o.lightOrientation)
        c.scale(1, o.lightAxisRatio)
        c.rotate(o.lightSpin)
        c.globalAlpha = o.lightOpacity
        c.drawImage(texture, -r, -r, r * 2, r * 2)
        c.restore()
        return true
    }

    function paintFilaments(c, x, y, radius, o, brightness, level) {
        var phase = Number(o.id) * 2.399963
        var warm = {r: 1.0, g: 0.39, b: 0.19}
        var cool = {r: 0.26, g: 0.73, b: 0.91}
        var count = level === 0 ? 12 : (level === 1 ? 6 : 3)
        paintGlow(c, x, y, radius, cool, 0.12 * brightness)
        for (var j = 0; j < count; ++j) {
            var theta = j * 2 * Math.PI / count + phase
            var spread = 0.55 + 0.18 * Math.sin(j * 2.137 + phase)
            var px = x + Math.cos(theta) * radius * spread
            var py = y + Math.sin(theta) * radius * spread
            var width = radius * (0.16 + 0.15 * (0.5 + 0.5 * Math.cos(j * 4.4)))
            c.save()
            c.translate(px, py)
            c.rotate(theta + Math.PI / 2)
            c.scale(1.35, 0.48 + 0.15 * Math.sin(phase + j))
            paintGlow(c, 0, 0, width, j % 3 === 0 ? cool : warm, brightness * 0.40)
            c.restore()
        }
        return count + 1
    }

    // Draw this layer's objects into `c`, the 2D context of whichever Canvas
    // owns the surface: this layer's own, or the composition's merged object
    // surface (#29). Draw order and the additive composite stay the layer's.
    function paintContent(c, w, h) {
        var zoom = (layer.viewZoom !== 1 && typeof c.scale === "function") ? layer.viewZoom : 1
        if (zoom !== 1) {
            c.save()
            c.scale(zoom, zoom)
        }
        var viewW = w / zoom, viewH = h / zoom
        c.globalCompositeOperation = "lighter"

        var level = layer.qualityLevel
        var gradients = 0
        var textures = 0

        for (var i = 0; i < layer.objects.length; ++i) {
            var o = layer.objects[i]
            var lx = o.x - layer.viewX, ly = o.y - layer.viewY
            if (o.lightOpacity > 0 && ViewClip.draws(lx, ly, o.lightRadius, viewW, viewH)
                    && paintGalaxyLight(c, o, lx, ly))
                ++textures
            if (o.diffuseRadius > 0 && level <= 1
                    && ViewClip.draws(lx, ly, o.diffuseRadius, viewW, viewH)) {
                var tint = o.diffuseR === undefined ? layer.colorOf(o)
                    : {r: o.diffuseR, g: o.diffuseG, b: o.diffuseB}
                paintGlow(c, lx, ly, o.diffuseRadius, tint, o.brightness * 0.34)
                ++gradients
            }
            if (!layer.isCloud(o.kind) || !layer.drawsIn(o, lx, ly, viewW, viewH))
                continue

            var radius = (o.radius !== undefined ? o.radius : 20) * layer.spread
            if (radius < 4)
                radius = 4
            var brightness = o.brightness !== undefined ? o.brightness : 0.5
            brightness = Math.max(0.02, Math.min(1, brightness))
            var col = layer.colorOf(o)

            if (o.textured && o.kind === "nebula") {
                var fallback = paintNebula(c, lx, ly, radius, o.id, brightness, col)
                gradients += fallback
                textures += 1 - fallback
                continue
            }
            if (o.textured) {
                gradients += paintFilaments(c, lx, ly, radius, o, brightness, level)
                continue
            }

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
        if (zoom !== 1)
            c.restore()
        layer._gradientCount = gradients
        layer._texturedDrawCount = textures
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
