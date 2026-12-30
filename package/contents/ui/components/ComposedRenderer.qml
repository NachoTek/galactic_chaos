import QtQuick

// ComposedRenderer — the shipped layer stack (#15), in draw order:
//
//   BackgroundLayer -> NebulaLayer -> CentralMassLayer -> StarLayer
//
// WorldView.qml feeds it the published World object list and the per-view
// World->local offset. It is also the exact composition the #16 frame-pacing
// probe measures (runtime/measure-paced-frames.sh), so the measured code is
// the shipped code, not a copy.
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
    property var renderState: null
    property var objects: renderState && renderState.frame ? renderState.frame.canvasObjects : []
    // World -> local view offset (subtracted from object coordinates).
    property real viewX: renderState ? renderState.projection.x : 0
    property real viewY: renderState ? renderState.projection.y : 0
    // Pixels per World unit; 1 keeps the wallpaper's original projection.
    property real viewZoom: renderState ? renderState.projection.zoom : 1

    // -1 = let FrameMeter decide (autoQuality applies); 0..2 = pinned level.
    property int qualityPin: -1
    property bool autoQuality: true
    property int maxAutoQuality: 2
    property real objectPixelScale: 1
    property bool meterRunning: true
    property bool deferRepaint: false
    property bool externallyManaged: false
    signal invalidated(bool background)
    // Test/measurement seam: skip star painting while still counting.
    property bool paintEnabled: true
    // Measurement seam: repaint the object layers on every rendered frame.
    property bool driveFrames: false

    readonly property int activeQuality: qualityPin >= 0 ? qualityPin : Math.min(maxAutoQuality, meter.qualityLevel)
    readonly property string qualityLabel: qualityPin >= 0
                                           ? "pinned" : meter.qualityLabel

    // Per-family counts from the layers' own clip recomputation.
    readonly property int objectPaintCount: stars.paintCount
    readonly property int starCount: stars.drawnCount
    readonly property int cloudCount: nebula.drawnCount
    readonly property int massCount: masses.drawnCount
    readonly property int centralCount: masses.centralCount
    readonly property int blackHoleCount: masses.blackHoleCount

    signal objectsPainted()
    property double sceneTick: renderState && renderState.frame ? renderState.frame.tick : -1
    signal framePainted(var state, int quality)
    readonly property int submittedQuality: _submittedQuality
    // Dense scenes skip the diagnostic Canvas counts on every refresh.
    property bool countObjectsOnRefresh: sceneTick < 0
    signal scenePainted(double tick, int quality)
    property int _objectRevision: 0
    property int _submittedQuality: 0

    // Repaint the object layers after a published frame. The background
    // is static per size/quality, so it is not repainted per tick.
    //
    // #29: the three object layers share one Canvas surface per view
    // (`objectSurface`). Re-painting three full-screen Canvas surfaces per
    // frame cost more in surface churn (clear + 8 MB texture upload each) than
    // in drawing; one surface in the same draw order is one upload.
    function refresh() {
        _submittedQuality = activeQuality
        ++_objectRevision
        if (countObjectsOnRefresh) {
            nebula.refresh()
            masses.refresh()
            stars.refresh()
        }
        objectSurface.requestPaint()
    }

    function repaintBackground() { background.refresh() }

    function resetMeter() { meter.reset() }

    onQualityPinChanged: if (qualityPin >= 0) meter.setQuality(qualityPin)
    Component.onCompleted: if (qualityPin >= 0) meter.setQuality(qualityPin)
    // A quality change alters how every object is drawn; one repaint.
    onActiveQualityChanged: invalidate(true)

    function invalidate(background) {
        if (externallyManaged) {
            invalidated(background)
        } else if (!deferRepaint) {
            refresh()
            if (background)
                repaintBackground()
        }
    }

    BackgroundLayer {
        id: background
        autoRepaint: !comp.externallyManaged
        deferRepaint: comp.deferRepaint
        anchors.fill: parent
        qualityLevel: comp._submittedQuality
        viewX: comp.viewX
        viewY: comp.viewY
        viewZoom: comp.viewZoom
    }

    NebulaLayer {
        id: nebula
        textureCanvas: objectSurface
        onTextureReady: comp.invalidate(false)
        anchors.fill: parent
        objects: comp.objects
        viewX: comp.viewX
        viewY: comp.viewY
        viewZoom: comp.viewZoom
        qualityLevel: comp._submittedQuality
        selfPainting: false
    }

    CentralMassLayer {
        id: masses
        anchors.fill: parent
        objects: comp.objects
        viewX: comp.viewX
        viewY: comp.viewY
        viewZoom: comp.viewZoom
        qualityLevel: comp._submittedQuality
        voidColor: background.bottomColor
        selfPainting: false
    }

    StarLayer {
        id: stars
        anchors.fill: parent
        objects: comp.objects
        viewX: comp.viewX
        viewY: comp.viewY
        viewZoom: comp.viewZoom
        qualityLevel: comp._submittedQuality
        paintEnabled: comp.paintEnabled
        selfPainting: false
    }

    // #29 shared object surface: the three object layers draw here, in the
    // same order and with their own composites, instead of each owning a
    // full-screen Canvas. One clear + one texture upload per repaint per view.
    Canvas {
        id: objectSurface
        property int paintRevision: -1
        property double paintedTick: -1
        property int paintedQuality: 0
        property var paintedState: null
        width: comp.width * comp.objectPixelScale
        height: comp.height * comp.objectPixelScale
        transformOrigin: Item.TopLeft
        scale: 1 / comp.objectPixelScale
        smooth: true
        renderStrategy: Canvas.Cooperative
        onWidthChanged: if (!comp.externallyManaged) requestPaint()
        onHeightChanged: if (!comp.externallyManaged) requestPaint()

        onPaint: {
            // Canvas can wake for a queued repaint or a texture load during a drag.
            if (comp.deferRepaint) {
                paintRevision = -1
                paintedTick = -1
                paintedState = null
                return
            }
            const state = comp.renderState
            const tick = comp.sceneTick
            const quality = comp._submittedQuality
            const revision = comp._objectRevision
            const c = getContext("2d")
            c.reset()
            const zoom = comp.viewZoom
            const rasterZoom = comp.objectPixelScale * zoom
            const worldWidth = comp.width / zoom
            const worldHeight = comp.height / zoom
            c.scale(rasterZoom, rasterZoom)
            nebula.paintWorld(c, worldWidth, worldHeight)
            masses.paintWorld(c, worldWidth, worldHeight)
            stars.paintWorld(c, worldWidth, worldHeight)
            paintRevision = revision
            paintedTick = tick
            paintedQuality = quality
            paintedState = state
        }

        // A newer request may already be pending when the texture is ready.
        onPainted: {
            if (comp.deferRepaint)
                return
            if (paintRevision === comp._objectRevision)
                comp.objectsPainted()
            if (paintedTick >= 0)
                comp.scenePainted(paintedTick, paintedQuality)
            if (paintedState && paintedState.frame)
                comp.framePainted(paintedState, paintedQuality)
        }
    }

    FrameMeter {
        id: meter
        running: comp.meterRunning
        autoQuality: comp.autoQuality && comp.qualityPin < 0
        maxQuality: comp.maxAutoQuality
    }

    // Measurement only: one full object-layer repaint per rendered frame so
    // the probe measures the composed paint cost and the presented interval,
    // not an idle window.
    FrameAnimation {
        running: comp.driveFrames
        onTriggered: comp.refresh()
    }
}
