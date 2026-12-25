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
//      * one object repaint per published frame. `frameSource.objectsChanged`
//        is the publish (the client emits it after merging a delta); a tick
//        that changes no object repaints nothing, because nothing drawn
//        depends on the tick;
//      * the background is static per size/quality: a size change repaints
//        it with the objects, an offset change (the view moved inside the
//        same World) repaints the objects alone;
//      * nothing is painted before the scene is ready or without a view —
//        never a fallback to the World origin;
//      * while `deferRepaint` is set, publishes and offset changes are
//        skipped; clearing it repaints the final state once.

Item {
    id: view

    // Where the published frames come from: `objects` are RenderObject-shaped
    // dictionaries in World coordinates and `objectsChanged` is emitted once
    // per published frame — WorldServiceClient in the wallpaper, ViewerWorld
    // in the Viewer.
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

    // Materialize the installed client's Canvas objects once per Frame, so
    // the layers share plain JavaScript data while counting and painting.
    readonly property var nativeCanvasObjects: {
        if (!frameSource || frameSource.nativeStars !== true)
            return null
        const json = frameSource.canvasObjectsJson
        if (json !== undefined)
            return JSON.parse(json)
        return frameSource.sceneObjects === undefined ? null : frameSource.sceneObjects
    }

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

    // One repaint per published frame.
    Connections {
        target: view.frameSource
        function onObjectsChanged() { view.refresh() }
    }

    // Repaint the object layers: after a published frame, or when only the
    // view's offset moved.
    function refresh() {
        if (!ready || !hasView || deferRepaint)
            return
        ++_repaintCount
        scene.refresh()
        starBatch.sync()
    }

    // Repaint the background with the objects: the view's size, readiness
    // or rectangle changed, or deferred repaints were released.
    function repaintAll() {
        if (!ready || !hasView)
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
        objects: view.nativeCanvasObjects !== null ? view.nativeCanvasObjects
                 : view.frameSource ? view.frameSource.objects : []
        viewX: view.viewX
        viewY: view.viewY
        viewZoom: view.viewZoom
        autoQuality: view.autoQuality
        // Dense scenes use diffuse starlight even at the automatic fallback.
        maxAutoQuality: starBatch.active ? 1 : 2
        objectPixelScale: starBatch.active ? view.nativeObjectPixelScale : 1
        qualityPin: view.qualityPin
        meterRunning: view.autoQuality
        driveFrames: false
        onObjectsPainted: view.objectsPainted()
        sceneTick: starBatch.active && frameSource.tick !== undefined ? frameSource.tick : -1
        onScenePainted: (tick, quality) => view.scenePainted(tick, quality)
    }

    Loader {
        id: starBatch
        anchors.fill: parent
        clip: true
        active: view.ready && view.hasView && view.frameSource && view.frameSource.nativeStars === true
        sourceComponent: view.nativeStarComponent
        onLoaded: sync()

        function sync() {
            if (item && view.frameSource.starPoints !== undefined) {
                if (item.viewZoom !== undefined)
                    item.viewZoom = view.viewZoom
                item.setFrame(view.frameSource.starPoints, view.viewX, view.viewY)
            }
        }
    }
}
