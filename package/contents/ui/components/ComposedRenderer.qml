import QtQuick

// ComposedRenderer — the shipped layer stack (#15), in draw order:
//
//   BackgroundLayer -> NebulaLayer -> CentralMassLayer -> StarLayer
//
// main.qml feeds it the live WorldService object list and the per-view
// World->local offset from TopologyModel. It is also the exact composition the
// #16 frame-pacing probe measures (runtime/measure-paced-frames.sh), so the
// measured code is the shipped code, not a copy.
//
// Quality (#16): FrameMeter owns the quality level and applies its p95
// hysteresis. `qualityPin >= 0` pins a level for measurement and disables the
// automatic policy; `autoQuality` is the app-level switch.
//
// Repaint contract: layers do not animate themselves. The caller calls
// refresh() when a new published frame arrives. `driveFrames` runs a
// FrameAnimation that refreshes every rendered frame; it exists only so the
// measurement probe can force one full composition per presented frame, and is
// off in the wallpaper.
//
// Surface sharing (#29): the three object layers do not own their render
// surfaces here. Each exposes `paintContent(c, w, h)` and is set
// `selfPainting: false`, so this component paints them, in the same draw order
// and with their own composites, into a single full-screen Canvas
// (`objectSurface`). Three full-screen Canvas surfaces per view cost more in
// per-frame surface churn (clear + texture upload) than in drawing; the
// background keeps its own surface because it is static per size/quality.
// Measured attribution: docs/perf/2026-12-10-renderer-perf-29.md.
Item {
    id: comp

    // RenderObject-shaped dictionaries ({id, kind, x, y, radius, brightness,
    // r, g, b}) exactly as WorldServiceClient.objects publishes them.
    property var objects: []
    // World -> local view offset (subtracted from object coordinates).
    property real viewX: 0
    property real viewY: 0

    // -1 = let FrameMeter decide (autoQuality applies); 0..2 = pinned level.
    property int qualityPin: -1
    property bool autoQuality: true
    property bool meterRunning: true
    // Test/measurement seam: skip star painting while still counting.
    property bool paintEnabled: true
    // Measurement seam: repaint the object layers on every rendered frame.
    property bool driveFrames: false

    readonly property int activeQuality: qualityPin >= 0 ? qualityPin : meter.qualityLevel
    readonly property string qualityLabel: qualityPin >= 0
                                           ? "pinned" : meter.qualityLabel

    // Per-family counts from the layers' own clip recomputation.
    readonly property int starCount: stars.drawnCount
    readonly property int cloudCount: nebula.drawnCount
    readonly property int massCount: masses.drawnCount
    readonly property int centralCount: masses.centralCount
    readonly property int blackHoleCount: masses.blackHoleCount

    // Repaint the object layers after a published frame. The background
    // is static per size/quality, so it is not repainted per tick.
    //
    // #29: the three object layers share one Canvas surface per view
    // (`objectSurface`). Re-painting three full-screen Canvas surfaces per
    // frame cost more in surface churn (clear + 8 MB texture upload each) than
    // in drawing; one surface in the same draw order is one upload.
    function refresh() {
        nebula.refresh()
        masses.refresh()
        stars.refresh()
        objectSurface.requestPaint()
    }

    function repaintBackground() { background.refresh() }

    function resetMeter() { meter.reset() }

    onQualityPinChanged: if (qualityPin >= 0) meter.setQuality(qualityPin)
    Component.onCompleted: if (qualityPin >= 0) meter.setQuality(qualityPin)
    // A quality change alters how every object is drawn; one repaint.
    onActiveQualityChanged: refresh()

    BackgroundLayer {
        id: background
        anchors.fill: parent
        qualityLevel: comp.activeQuality
    }

    NebulaLayer {
        id: nebula
        anchors.fill: parent
        objects: comp.objects
        viewX: comp.viewX
        viewY: comp.viewY
        qualityLevel: comp.activeQuality
        selfPainting: false
    }

    CentralMassLayer {
        id: masses
        anchors.fill: parent
        objects: comp.objects
        viewX: comp.viewX
        viewY: comp.viewY
        qualityLevel: comp.activeQuality
        voidColor: background.bottomColor
        selfPainting: false
    }

    StarLayer {
        id: stars
        anchors.fill: parent
        objects: comp.objects
        viewX: comp.viewX
        viewY: comp.viewY
        qualityLevel: comp.activeQuality
        paintEnabled: comp.paintEnabled
        selfPainting: false
    }

    // #29 shared object surface: the three object layers draw here, in the
    // same order and with their own composites, instead of each owning a
    // full-screen Canvas. One clear + one texture upload per repaint per view.
    Canvas {
        id: objectSurface
        anchors.fill: parent
        renderStrategy: Canvas.Cooperative
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()

        onPaint: {
            var c = getContext("2d")
            c.reset()
            nebula.paintContent(c, width, height)
            masses.paintContent(c, width, height)
            stars.paintContent(c, width, height)
        }
    }

    FrameMeter {
        id: meter
        running: comp.meterRunning
        autoQuality: comp.autoQuality && comp.qualityPin < 0
    }

    // Measurement only: one full object-layer repaint per rendered frame so
    // the probe measures the composed paint cost and the presented interval,
    // not an idle window.
    FrameAnimation {
        running: comp.driveFrames
        onTriggered: comp.refresh()
    }
}
