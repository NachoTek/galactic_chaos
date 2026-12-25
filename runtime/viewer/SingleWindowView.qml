import QtQuick
import "../../package/contents/ui/components"
import "SingleWindowView.js" as ViewMath

// SingleWindowView — one View of the running World filling the window
// (runtime/viewer/README.md, ADR-0005, ADR-0007).
//
// The shipped view module (package/contents/ui/components/WorldView.qml) is
// hosted once; this host only supplies the View's World rectangle and the
// window gestures. The World is generated once by ViewerWorld from the
// default 1920×1080 Arrangement and is never regenerated here: pan, zoom,
// window resize, maximize/restore and moving the window change only the View.
//
// The View starts centred on the World at 1× zoom. WorldView.viewZoom scales
// the projection into the fixed window-sized surface, so a larger window
// reveals more World at the same scale and bodies outside the generation area
// are still drawn over the deep-field background.
Item {
    id: view

    objectName: "singleWindowView"
    clip: true
    focus: true

    // The in-process engine (context property `viewerWorld` in production,
    // null in a pure-QML smoke test). With no World the WorldView stays on
    // its placeholder path.
    property var world: null
    property int qualityPin: -1

    // The View: World point at the window centre, and pixels per World unit.
    property real zoom: 1.0
    property real centerX: 960.0
    property real centerY: 540.0
    // The default 1920×1080 World's centre, from its default output bounds.
    property real homeCenterX: 960.0
    property real homeCenterY: 540.0

    readonly property bool ready: world !== null && world.ready === true
    readonly property real viewX: centerX - width / (2.0 * zoom)
    readonly property real viewY: centerY - height / (2.0 * zoom)
    readonly property bool animatingReset: resetAnimation.running

    readonly property Component denseStars: ready && world.nativeStars === true
        ? Qt.createComponent("DenseStars.qml", Component.PreferSynchronous, view) : null

    function defaultHomeCenter() {
        if (world && world.outputs && world.outputs.length > 0) {
            var output = world.outputs[0]
            if (output.width > 0 && output.height > 0)
                return { x: output.x + output.width / 2.0,
                         y: output.y + output.height / 2.0 }
        }
        return { x: 960.0, y: 540.0 }
    }

    Component.onCompleted: {
        var home = defaultHomeCenter()
        homeCenterX = home.x
        homeCenterY = home.y
        centerX = home.x
        centerY = home.y
        forceActiveFocus()
    }

    // Root keeps keyboard focus while the pointer is over the view.
    Keys.enabled: true
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal) {
            changeSpeed(ViewMath.speedFactorPerNotch)
            event.accepted = true
        } else if (event.key === Qt.Key_Minus || event.key === Qt.Key_Underscore) {
            changeSpeed(1.0 / ViewMath.speedFactorPerNotch)
            event.accepted = true
        }
    }

    function stopResetAnimation() {
        if (resetAnimation.running)
            resetAnimation.stop()
    }

    function changeSpeed(factor) {
        if (!world)
            return
        world.speed = ViewMath.clampSpeed(world.speed * factor)
    }

    // Zoom about a window pixel; preserves the World point under it.
    function zoomAt(px, py, factor) {
        stopResetAnimation()
        var next = ViewMath.zoomed(centerX, centerY, zoom, width, height, px, py, factor)
        centerX = next.centerX
        centerY = next.centerY
        zoom = next.zoom
    }

    // Middle-drag pan: deltas are window pixels.
    function panBy(dx, dy) {
        if (dx === 0 && dy === 0)
            return
        stopResetAnimation()
        var next = ViewMath.panned(centerX, centerY, zoom, dx, dy)
        centerX = next.centerX
        centerY = next.centerY
    }

    function handleWheel(deltaY, modifiers, px, py) {
        if (!deltaY || !isFinite(deltaY))
            return
        var mods = modifiers || 0
        var control = (mods & Qt.ControlModifier) !== 0
        var shift = (mods & Qt.ShiftModifier) !== 0
        if (control)
            zoomAt(px, py, ViewMath.zoomFactor(deltaY, true, false))
        else if (shift)
            zoomAt(px, py, ViewMath.zoomFactor(deltaY, false, true))
        else
            changeSpeed(ViewMath.speedFactor(deltaY))
    }

    // Right click: animate back to the World centre at 1× zoom. This changes
    // only the View — never speed, window size or the simulation timeline.
    function resetView(animated) {
        resetAnimation.stop()
        if (animated === false) {
            zoom = 1.0
            centerX = homeCenterX
            centerY = homeCenterY
            return
        }
        if (Math.abs(zoom - 1.0) < 1.0e-9
                && Math.abs(centerX - homeCenterX) < 1.0e-9
                && Math.abs(centerY - homeCenterY) < 1.0e-9)
            return
        zoomAnim.from = zoom
        zoomAnim.to = 1.0
        centerXAnim.from = centerX
        centerXAnim.to = homeCenterX
        centerYAnim.from = centerY
        centerYAnim.to = homeCenterY
        resetAnimation.restart()
    }

    // The shipped view, hosted once. viewZoom scales the projection inside
    // WorldView; the item itself stays window-sized for every zoom.
    WorldView {
        id: worldView
        objectName: "worldView"
        anchors.fill: parent
        clip: true
        frameSource: view.world
        nativeStarComponent: view.denseStars
        ready: view.ready
        hasView: true
        viewX: view.viewX
        viewY: view.viewY
        viewZoom: view.zoom
        qualityPin: view.qualityPin
    }

    MouseArea {
        id: input
        objectName: "singleWindowInput"
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
        hoverEnabled: true
        property real lastX: 0
        property real lastY: 0
        property bool panning: false

        onPressed: function(mouse) {
            view.forceActiveFocus()
            if (mouse.button === Qt.MiddleButton) {
                panning = true
                lastX = mouse.x
                lastY = mouse.y
            } else if (mouse.button === Qt.RightButton) {
                view.resetView(true)
            }
        }
        onPositionChanged: function(mouse) {
            if (!panning || !pressed)
                return
            view.panBy(mouse.x - lastX, mouse.y - lastY)
            lastX = mouse.x
            lastY = mouse.y
        }
        onReleased: function(mouse) {
            if (mouse.button === Qt.MiddleButton)
                panning = false
        }
        onCanceled: panning = false
        onWheel: function(wheel) {
            const pixels = wheel.pixelDelta
            const deltaY = pixels.x || pixels.y ? pixels.y : wheel.angleDelta.y
            if (deltaY) {
                wheel.accepted = true
                view.handleWheel(deltaY, wheel.modifiers, wheel.x, wheel.y)
            }
        }
    }

    ParallelAnimation {
        id: resetAnimation
        objectName: "resetAnimation"
        NumberAnimation {
            id: zoomAnim
            target: view
            property: "zoom"
            duration: 220
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            id: centerXAnim
            target: view
            property: "centerX"
            duration: 220
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            id: centerYAnim
            target: view
            property: "centerY"
            duration: 220
            easing.type: Easing.OutCubic
        }
    }
}
