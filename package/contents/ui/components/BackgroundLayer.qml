import QtQuick

// BackgroundLayer — deep-space sky gradient plus a vignette.
//
// Ticket #15. Painted once per size change (not per animation tick): a
// near-black directional gradient with a faint cool top and a warm dust band,
// then a radial vignette that darkens the edges so the scene reads as depth at
// wallpaper scale. Sits behind every other layer.
Item {
    id: layer

    property int qualityLevel: 0
    property real viewX: 0
    property real viewY: 0
    // Pixels per World unit; the deep field follows the projection's scale.
    property real viewZoom: 1
    property color topColor: "#0a1024"
    property color bottomColor: "#04060c"
    // The colour black holes punch their horizon to; keep in sync with
    // CentralMassLayer.voidColor.
    property color voidColor: "#05070d"
    property real vignetteStrength: 0.72

    readonly property bool painted: _painted
    property bool _painted: false
    property int paintCount: 0
    // Quality contract: vignette and dust band at 0/1, flat sky at 2.
    readonly property bool usesVignette: qualityLevel <= 1

    signal repainted()
    property bool autoRepaint: true
    property bool deferRepaint: false

    onWidthChanged: if (autoRepaint) refresh()
    onHeightChanged: if (autoRepaint) refresh()
    onQualityLevelChanged: if (autoRepaint) refresh()
    onTopColorChanged: if (autoRepaint) refresh()
    onBottomColorChanged: if (autoRepaint) refresh()

    function refresh() { canvas.requestPaint() }

    Canvas {
        id: canvas
        anchors.fill: parent
        renderStrategy: Canvas.Cooperative

        onPaint: {
            if (layer.deferRepaint)
                return
            var c = getContext("2d")
            c.reset()

            var w = width, h = height
            if (w <= 0 || h <= 0)
                return

            // Sky: vertical gradient, cool above, near-black below. A cheap
            // diagonal warm band evokes the dust plane.
            var sky = c.createLinearGradient(0, 0, 0, h)
            sky.addColorStop(0, layer.topColor)
            sky.addColorStop(0.55, layer.bottomColor)
            sky.addColorStop(1, layer.bottomColor)
            c.fillStyle = sky
            c.fillRect(0, 0, w, h)

            if (layer.qualityLevel <= 1) {
                var band = c.createLinearGradient(0, h * 0.35, w, h * 0.75)
                band.addColorStop(0, Qt.rgba(0.10, 0.12, 0.26, 0.0))
                band.addColorStop(0.5, Qt.rgba(0.16, 0.14, 0.22, 0.35))
                band.addColorStop(1, Qt.rgba(0.08, 0.10, 0.22, 0.0))
                c.fillStyle = band
                c.fillRect(0, 0, w, h)
            }

            // Vignette: radial darkening from centre to the edges. Skipped at
            // the cheapest quality (it is the most expensive single gradient).
            if (layer.qualityLevel <= 1) {
                var cx = w * 0.5, cy = h * 0.5
                var rad = Math.max(w, h) * 0.75
                var v = c.createRadialGradient(cx, cy, Math.min(w, h) * 0.25,
                                               cx, cy, rad)
                v.addColorStop(0, Qt.rgba(0, 0, 0, 0))
                v.addColorStop(1, Qt.rgba(0, 0, 0, layer.vignetteStrength))
                c.fillStyle = v
                c.fillRect(0, 0, w, h)
            }

            layer._painted = true
            ++layer.paintCount
            layer.repainted()
        }
    }
    DeepField {
        anchors.fill: parent
        paused: layer.deferRepaint
        viewX: layer.viewX
        viewY: layer.viewY
        viewZoom: layer.viewZoom
    }
}
