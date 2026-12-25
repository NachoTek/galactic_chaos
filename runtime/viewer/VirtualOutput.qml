import QtQuick
import "../../package/contents/ui/components"

// VirtualOutput — one simulated monitor of the viewer's Arrangement (see
// runtime/viewer/README.md). The item is sized in logical output pixels (its
// resolution); the arrangement canvas scales the whole desktop to fit.
//
// What this output shows of the World is the shipped view module,
// package/contents/ui/components/WorldView.qml — the same module the
// wallpaper root (package/contents/ui/main.qml) hosts. Parity with the
// wallpaper comes from sharing it, not from mirroring it: the placeholder
// painter, the projection, the clip and the repaint discipline all live
// there once (ADR-0005).
//
// This file is the output's chrome — the badge, the selection frame and the
// gestures — plus the inputs only an output knows: where its view sits in
// the World, and that a drag defers repaints.
//
// With world:null (offscreen smoke test) the view stays on its placeholder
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
    property int qualityPin: -1

    // Gestures: left = select + move this output (anchored to the grab
    // point, so the tile tracks the cursor exactly); middle = pan the
    // viewport. The pan gesture must also work over outputs: when zoomed in,
    // outputs can cover every pixel of free canvas, and then there is no
    // background left to grab.
    property bool dragging: false

    signal selectRequested(string id)
    signal dragRequested(real absWorldX, real absWorldY)
    signal dropRequested()
    signal canceled()
    signal panRequested(real dxWorld, real dyWorld)
    signal objectsPainted()

    readonly property Component denseStars: ready && world.nativeStars === true
        ? Qt.createComponent("DenseStars.qml", Component.PreferSynchronous, out) : null

    readonly property bool ready: world !== null && world.ready === true

    Rectangle {
        anchors.fill: parent
        color: "#04070d"
    }

    // The shipped view: the placeholder until the World is ready, then the
    // shipped ComposedRenderer, repainted once per published frame and never
    // self-animated, with per-view FrameMeter quality adaptation.
    WorldView {
        id: view
        objectName: "worldView"
        anchors.fill: parent
        frameSource: out.world
        nativeStarComponent: out.denseStars
        ready: out.ready
        // An output is a View: it always has a rectangle in the World.
        hasView: true
        qualityPin: out.qualityPin
        viewX: out.viewX
        viewY: out.viewY
        // Mid-drag, every 4K repaint is pure judder: the view skips repaints
        // while an output is dragged and repaints the final state on release.
        deferRepaint: out.dragging
        onObjectsPainted: out.objectsPainted()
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
                  + (out.ready ? " · Q" + view.activeQuality : "")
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
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        cursorShape: Qt.OpenHandCursor
        focus: out.dragging
        Keys.enabled: out.dragging
        Keys.onEscapePressed: function(event) {
            event.accepted = true
            gesture.cancelDrag()
        }
        onCanceled: gesture.cancelDrag()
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

        function cancelDrag() {
            if (!out.dragging)
                return
            out.dragging = false
            out.canceled()
        }

        onPressed: function(mouse) {
            grabX = mouse.x
            grabY = mouse.y
            pressViewX = out.viewX
            pressViewY = out.viewY
            // The pan deltas are relative to the press, never to some stale
            // previous gesture — otherwise the first move event jumps.
            lastX = mouse.x
            lastY = mouse.y
            if (mouse.button === Qt.RightButton && out.dragging) {
                cancelDrag()
                return
            }
            if (mouse.button === Qt.LeftButton) {
                out.dragging = true
                gesture.forceActiveFocus()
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
            } else if (out.dragging) {
                out.dragRequested(pressViewX + (mouse.x - grabX),
                                  pressViewY + (mouse.y - grabY))
            }
        }
        onReleased: function(mouse) {
            if (mouse.button === Qt.LeftButton && out.dragging) {
                out.dragging = false
                out.dropRequested()
            }
        }
    }
}
