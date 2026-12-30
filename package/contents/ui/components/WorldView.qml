import QtQuick

// WorldView — what one display shows of the World (GLOSSARY.md "View").
//
// Both hosts load this one module: the wallpaper root
// (package/contents/ui/main.qml) and the Viewer's Virtual output
// (runtime/viewer/VirtualOutput.qml). A host supplies the frame source,
// says when the scene is ready and where the view sits; everything else
// about the display lives here (ADR-0005):
//
//  - the projection: the view's World origin (viewX/viewY) is subtracted
//    from every object, so the layers work in this view's local pixels, and
//    viewZoom scales the projection inside this item's fixed pixel size;
//  - the clip: each layer draws a body when its drawn extent intersects
//    this item's rectangle (ViewClip.js) — a body straddling a seam is
//    drawn on both displays;
//  - the placeholder painter, shown while the scene is not ready;
//  - the repaint discipline:
//      * one object refresh per frameChanged. A clock update alone does
//        not request a repaint;
//      * the background is static per size/quality: a size change repaints
//        it with the objects, an offset change (the view moved inside the
//        same World) repaints the objects alone;
//      * nothing is painted before the scene is ready or without a view —
//        never a fallback to the World origin;
//      * while `deferRepaint` is set, publishes and offset changes are
//        skipped; clearing it repaints the final state once.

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
    property var _displayedFrame: null
    readonly property bool usesNativeStars: _displayedFrame !== null && _displayedFrame.starPoints !== undefined

    readonly property int activeQuality: scene.activeQuality
    signal objectsPainted()
    signal scenePainted(double tick, int quality)

    // Repaints requested since creation, and placeholder paints. Test seams,
    // like the layers' paintCount: they let a test prove the repaint
    // discipline.
    readonly property int repaintCount: _repaintCount
    property int _repaintCount: 0
    readonly property int backgroundRepaintCount: _backgroundRepaintCount
    property int _backgroundRepaintCount: 0
    readonly property int placeholderPaintCount: _placeholderPaintCount
    property int _placeholderPaintCount: 0

    // Size changes alter the background (static per size/quality); offset
    // changes only shift the projection of the same World.
    onWidthChanged: repaintAll()
    onHeightChanged: repaintAll()
    onViewXChanged: refresh()
    onViewYChanged: refresh()
    onViewZoomChanged: refresh()
    onHasViewChanged: repaintAll()
    onReadyChanged: {
        if (ready)
            repaintAll()
        else
            placeholder.requestPaint()
    }
    onDeferRepaintChanged: if (!deferRepaint) repaintAll()
    onFrameSourceChanged: refresh()
    Component.onCompleted: {
        // The renderer's layer bindings must be initialized before the first
        // publication is installed, including when the host starts ready.
        _completed = true
        repaintAll()
    }

    Connections {
        target: view.frameSource
        function onFrameChanged() { view.refresh() }
    }

    // Repaint the object layers: after a published frame, or when only the
    // view's offset moved.
    function refresh() {
        if (!_completed || !ready || !hasView || deferRepaint)
            return
        // Hold the publication used by both renderers until the next refresh.
        // In particular, incoming publications cannot change the displayed
        // Canvas data or tick while an output is being dragged.
        const previousBatch = starBatch.item
        _displayedFrame = frameSource ? frameSource.frame : null
        ++_repaintCount
        scene.refresh()
        // A newly loaded batch has already synchronized in onLoaded.
        if (starBatch.item === previousBatch)
            starBatch.sync()
    }

    // Repaint the background with the objects: the view's size, readiness
    // or rectangle changed, or deferred repaints were released.
    function repaintAll() {
        if (!_completed || !ready || !hasView || deferRepaint)
            return
        ++_backgroundRepaintCount
        scene.repaintBackground()
        refresh()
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

    // The shipped composition (#15). Visibility enforces the two rendering
    // rules: placeholder until ready, and nothing at all without a view
    // (never the World origin). Never self-animated: this module repaints it.
    ComposedRenderer {
        id: scene
        objectName: "composedRenderer"
        anchors.fill: parent
        visible: view.ready && view.hasView
        objects: view._displayedFrame ? view._displayedFrame.canvasObjects : []
        viewX: view.viewX
        viewY: view.viewY
        viewZoom: view.viewZoom
        autoQuality: view.autoQuality
        // Dense scenes use diffuse starlight even at the automatic fallback.
        maxAutoQuality: starBatch.active ? 1 : 2
        objectPixelScale: starBatch.active ? view.nativeObjectPixelScale : 1
        qualityPin: view.qualityPin
        meterRunning: view.autoQuality
        deferRepaint: view.deferRepaint
        driveFrames: false
        onObjectsPainted: view.objectsPainted()
        sceneTick: view._displayedFrame ? view._displayedFrame.tick : -1
        countObjectsOnRefresh: !starBatch.active
        onScenePainted: (tick, quality) => view.scenePainted(tick, quality)
    }

    Loader {
        id: starBatch
        anchors.fill: parent
        clip: true
        active: view.ready && view.hasView && view.usesNativeStars
        sourceComponent: view.nativeStarComponent
        onLoaded: sync()

        function sync() {
            if (!item || !view.usesNativeStars)
                return
            if (item.viewZoom !== undefined)
                item.viewZoom = view.viewZoom
            item.setFrame(view._displayedFrame.starPoints, view.viewX, view.viewY)
        }
    }
}
