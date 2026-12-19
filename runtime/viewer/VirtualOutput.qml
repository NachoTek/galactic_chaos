import QtQuick
import "../../package/contents/ui/components"

// VirtualOutput — one simulated monitor of the viewer's Arrangement (see
// runtime/viewer/README.md). The item is sized in logical output pixels (its
// resolution); the arrangement canvas scales the whole desktop to fit.
//
// Wallpaper parity with package/contents/ui/main.qml is deliberate and
// visible, because those behaviors are where wallpaper-only bugs live:
//   - the same breathing-ring placeholder until the World is ready,
//   - the SHIPPED ComposedRenderer, refreshed per published frame and never
//     self-animated (driveFrames stays off, like the wallpaper),
//   - repaintBackground()+refresh() when the view's size changes; plain
//     refresh() when only the World->local offset changes (viewX/viewY —
//     this is what dragging an output does between publishes),
//   - per-view FrameMeter quality adaptation, surfaced in the badge.
//
// With world:null (offscreen smoke test) everything stays on the placeholder
// path and the renderer stays invisible — there is deliberately NO fallback
// to the World origin, matching the wallpaper root's no-fallback rule.
Item {
    id: out

    // Identity + view rect of this Virtual output (signed logical desktop
    // pixels). Set by the arrangement canvas delegate from the ListModel.
    property string outputId: ""
    property real viewX: 0
    property real viewY: 0
    property real outputDpr: 1
    // The in-process engine (context property `viewerWorld` in production,
    // null in the offscreen smoke test).
    property var world: null
    property bool selected: false
    property bool badgesVisible: true
    // The arrangement canvas' zoom factor. Chrome (border, badge) is
    // inverse-scaled by it so the selection frame and badges keep a constant
    // on-screen size — at fit-all zoom of a 2x4K layout a plain 1 px border
    // would shrink to a sub-pixel line and the window would look empty.
    property real viewZoom: 1

    // Gestures: left = select + move this output (anchored to the grab
    // point, so the tile tracks the cursor exactly); middle = pan the
    // viewport. The pan gesture must also work over outputs: when zoomed in,
    // outputs can cover every pixel of free canvas, and then there is no
    // background left to grab.
    property bool dragging: false

    signal selectRequested(string id)
    signal dragRequested(real absWorldX, real absWorldY)
    signal dropRequested()
    signal panRequested(real dxWorld, real dyWorld)

    readonly property bool ready: world !== null && world.ready === true

    function refreshView() {
        if (!ready)
            return
        scene.repaintBackground()
        scene.refresh()
    }

    // Size changes alter the background (static per size/quality); offset
    // changes only shift the projection of the same World.
    onWidthChanged: refreshView()
    onHeightChanged: refreshView()
    onReadyChanged: {
        if (ready) {
            refreshView()
        } else {
            placeholder.requestPaint()
        }
    }
    Component.onCompleted: refreshView()

    Rectangle {
        anchors.fill: parent
        color: "#04070d"
    }

    // The shipped composition — the exact component tree the wallpaper loads.
    ComposedRenderer {
        id: scene
        objectName: "composedRenderer"
        anchors.fill: parent
        visible: out.ready
        objects: out.world ? out.world.objects : []
        viewX: out.viewX
        viewY: out.viewY
        autoQuality: true
        meterRunning: true
        driveFrames: false
    }

    Connections {
        target: out.world
        function onObjectsChanged() {
            // Publishes refresh the layers — except mid-drag, where every
            // 4K repaint is pure judder; the release catch-up above and the
            // post-drag regeneration repaint the final state anyway.
            if (out.ready && !out.dragging)
                scene.refresh()
        }
    }

    onViewXChanged: if (ready && !dragging) scene.refresh()
    onViewYChanged: if (ready && !dragging) scene.refresh()
    onDraggingChanged: {
        // During a drag the item translates without repainting (cheap,
        // smooth); on release, catch the content up to the final offset.
        if (!dragging && ready)
            refreshView()
    }
    // Placeholder while the in-process World is being (re)generated.
    // Unchanged from the wallpaper: a slow breathing ring with a central glow.
    Timer {
        interval: 33
        running: out.visible && !out.ready
        repeat: true
        onTriggered: {
            placeholder.elapsed += 0.033
            placeholder.requestPaint()
        }
    }

    Canvas {
        id: placeholder
        property real elapsed: 0
        anchors.fill: parent
        visible: !out.ready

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
            paintPlaceholder(c, w, h, elapsed)
        }
    }

    // Diagnostic badge (toggleable, on by default): id, resolution, DPR and
    // the live FrameMeter quality of THIS view. Sizes divide by viewZoom to
    // stay legible at any arrangement-canvas scale.
    Rectangle {
        visible: out.badgesVisible
        x: 8 / out.viewZoom
        y: 8 / out.viewZoom
        width: badgeText.implicitWidth + 16 / out.viewZoom
        height: badgeText.implicitHeight + 10 / out.viewZoom
        radius: 4 / out.viewZoom
        color: "#b30a1524"
        border.color: "#552b4a6f"
        border.width: 1 / out.viewZoom

        Text {
            id: badgeText
            anchors.centerIn: parent
            text: (out.outputId || "?")
                  + " · " + Math.round(out.width) + "×" + Math.round(out.height)
                  + (out.outputDpr > 1 ? " · DPR 2×" : " · DPR 1×")
                  + (out.ready ? " · Q" + scene.activeQuality : "")
            color: "#d5e6ff"
            font.pixelSize: Math.max(11, Math.min(20, out.width / 60)) / out.viewZoom
        }
    }

    // Selection frame, above everything in this output, constant on-screen
    // thickness regardless of zoom.
    Rectangle {
        anchors.fill: parent
        color: "transparent"
        border.color: out.selected ? "#ffd66b" : "#4a6a92"
        border.width: (out.selected ? 2.5 : 1) / out.viewZoom
        z: 10
    }

    MouseArea {
        id: gesture
        objectName: "gesture"
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        cursorShape: Qt.OpenHandCursor
        // Grab anchor: the cursor's position inside the tile at press, plus
        // the tile's World origin at press. Every move recomputes the
        // desired origin from THESE constants, so snapping/sliding can never
        // accumulate drift between the cursor and the tile.
        property real grabX: 0
        property real grabY: 0
        property real pressViewX: 0
        property real pressViewY: 0
        // Previous move event, for the middle-drag pan deltas.
        property real lastX: 0
        property real lastY: 0

        onPressed: function(mouse) {
            grabX = mouse.x
            grabY = mouse.y
            pressViewX = out.viewX
            pressViewY = out.viewY
            // The pan deltas are relative to the press, never to some stale
            // previous gesture — otherwise the first move event jumps.
            lastX = mouse.x
            lastY = mouse.y
            if (mouse.button === Qt.LeftButton) {
                out.dragging = true
                out.selectRequested(out.outputId)
            }
        }
        onPositionChanged: function(mouse) {
            if (!pressed)
                return
            var dx = mouse.x - lastX
            var dy = mouse.y - lastY
            lastX = mouse.x
            lastY = mouse.y
            if ((gesture.pressedButtons & Qt.MiddleButton) !== 0) {
                out.panRequested(dx, dy)
            } else {
                out.dragRequested(pressViewX + (mouse.x - grabX),
                                  pressViewY + (mouse.y - grabY))
            }
        }
        onReleased: function(mouse) {
            if (mouse.button === Qt.LeftButton) {
                out.dragging = false
                out.dropRequested()
            }
        }
    }
}
