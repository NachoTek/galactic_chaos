import QtQuick
import "ViewProjection.js" as Projection

// The Viewer and wallpaper share this View. Both render paths use the
// same committed Frame and projection, including the logical clip size.

Item {
    id: view

    // frameChanged publishes one value: { canvasObjects, tick, starPoints? }.
    // Canvas objects use World coordinates. Presence of starPoints selects
    // native rendering, even when the batch has no Stars.
    property var frameSource: null
    property Component nativeStarComponent
    // The scene may be drawn. The host decides what ready means for its
    // frame source; until then the placeholder is shown.
    property bool ready: false
    // Whether this view has a rectangle in the World. The host must say so;
    // until then nothing is drawn, never a fallback to the World origin.
    property bool hasView: false
    // The view's origin in World coordinates: the World -> local offset that
    // is subtracted from every object before the clip rule and the paint.
    property real viewX: 0
    property real viewY: 0
    // Pixels per World unit (1 = one World unit per local pixel). The Viewer's
    // Single-window View varies this while the item keeps its window size; the
    // wallpaper and the Viewer's Arrangement stay at 1.
    property real viewZoom: 1
    property var projection: Projection.create(viewX, viewY, width, height, viewZoom)
    readonly property var publishedFrame: frameSource ? (frameSource.frame ?? null) : null
    readonly property var committedProjection: _viewCurrent ? _renderState.projection : null
    // Defer object repaints. While set, a published frame or an offset
    // change does not repaint; clearing it repaints the final state once.
    // The Viewer sets it while an output is dragged.
    property bool deferRepaint: false
    // Quality (#16), as ComposedRenderer takes them: automatic adaptation,
    // or a level pinned for measurement.
    property bool autoQuality: true
    property int qualityPin: -1
    property real nativeObjectPixelScale: 1

    property bool _completed: false
    property bool _committing: false
    property bool _backgroundPending: false
    property bool _viewCurrent: false
    property var _renderState: null
    readonly property bool usesNativeStars: _renderState !== null && _renderState.frame !== null
                                            && _renderState.frame.starPoints !== undefined
    readonly property bool canRender: ready && hasView && width > 0 && height > 0

    readonly property int activeQuality: scene.activeQuality
    signal objectsPainted()
    signal scenePainted(double tick, int quality)
    // The exact Frame and logical projection consumed by the completed paint.
    signal framePainted(var state, int quality)

    readonly property int repaintCount: _repaintCount
    property int _repaintCount: 0
    readonly property int backgroundRepaintCount: _backgroundRepaintCount
    property int _backgroundRepaintCount: 0
    readonly property int placeholderPaintCount: _placeholderPaintCount
    property int _placeholderPaintCount: 0

    onWidthChanged: invalidate(true)
    onHeightChanged: invalidate(true)
    onProjectionChanged: invalidate(false)
    onCanRenderChanged: {
        if (!canRender)
            _viewCurrent = false
        invalidate(true)
    }
    onReadyChanged: if (!ready) placeholder.requestPaint()
    onDeferRepaintChanged: if (!deferRepaint) invalidate(true)
    onFrameSourceChanged: invalidate(false)
    onNativeStarComponentChanged: invalidate(false)
    onNativeObjectPixelScaleChanged: invalidate(false)
    Component.onCompleted: {
        _completed = true
        invalidate(true)
    }

    Connections {
        target: view.frameSource
        function onFrameChanged() { view.invalidate(false) }
    }

    function invalidate(background) {
        _backgroundPending = _backgroundPending || background
        if (_completed && canRender && !deferRepaint)
            Qt.callLater(commit)
    }

    function resolveNativeStarComponent() { return nativeStarComponent }

    // Sample the Frame and geometry together after the host's current updates
    // settle. While deferred, both paths keep the previous commit.
    function commit() {
        if (!canRender || deferRepaint)
            return

        const background = _backgroundPending
        _backgroundPending = false
        _committing = true
        const frame = publishedFrame
        _renderState = {
            frame: frame,
            projection: view.projection,
            nativeStarComponent: frame && frame.starPoints !== undefined ? resolveNativeStarComponent() : null,
            nativeObjectPixelScale: nativeObjectPixelScale
        }

        const projection = _renderState.projection
        if (starBatch.item && usesNativeStars) {
            starBatch.item.setFrame(_renderState.frame.starPoints, projection.x, projection.y,
                                    projection.zoom, projection.width, projection.height)
        }
        _viewCurrent = true
        ++_repaintCount
        const qualityChanged = scene.submittedQuality !== scene.activeQuality
        scene.refresh()
        if (background || qualityChanged) {
            ++_backgroundRepaintCount
            scene.repaintBackground()
        }
        _committing = false
    }

    // Placeholder while the scene is not ready. Unchanged from the original
    // wallpaper: a slow breathing ring with a central glow.
    property real elapsed: 0

    Timer {
        interval: 33
        running: view.visible && !view.ready
        repeat: true
        onTriggered: {
            view.elapsed += 0.033
            placeholder.requestPaint()
        }
    }

    Canvas {
        id: placeholder
        anchors.fill: parent
        visible: !view.ready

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
            paintPlaceholder(c, w, h, view.elapsed)
            ++view._placeholderPaintCount
        }
    }

    // Both surfaces and their clip use the last committed logical size.
    Item {
        width: view._renderState ? view._renderState.projection.width : 0
        height: view._renderState ? view._renderState.projection.height : 0
        visible: view.canRender && view._viewCurrent
        clip: true

        ComposedRenderer {
            id: scene
            objectName: "composedRenderer"
            anchors.fill: parent
            renderState: view._renderState
            externallyManaged: true
            autoQuality: view.autoQuality
            maxAutoQuality: view.usesNativeStars ? 1 : 2
            objectPixelScale: view.usesNativeStars ? view._renderState.nativeObjectPixelScale : 1
            qualityPin: view.qualityPin
            meterRunning: view.autoQuality
            deferRepaint: view.deferRepaint || !view.canRender
            countObjectsOnRefresh: !view.usesNativeStars
            onObjectsPainted: view.objectsPainted()
            onScenePainted: (tick, quality) => view.scenePainted(tick, quality)
            onFramePainted: (state, quality) => view.framePainted(state, quality)
            onInvalidated: background => {
                if (!view._committing)
                    view.invalidate(background)
            }
        }

        Loader {
            id: starBatch
            anchors.fill: parent
            active: view.usesNativeStars
            sourceComponent: view._renderState ? view._renderState.nativeStarComponent : null
            onLoaded: {
                if (!view._committing)
                    view.invalidate(false)
            }
        }
    }
}
