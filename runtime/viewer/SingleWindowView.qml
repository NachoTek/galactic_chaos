import QtQuick
import "SingleWindowView.js" as ViewMath
import "../../package/contents/ui/components/ViewProjection.js" as Projection

// SingleWindowView — one View of the running World filling the window
// (runtime/viewer/README.md, ADR-0005, ADR-0007).
//
// The shipped view module (package/contents/ui/components/WorldView.qml) is
// hosted once; this host only supplies the View's World rectangle and the
// window gestures. The World is generated once by ViewerWorld from the
// fixed 1920×1080 reference area and is never regenerated here: pan, zoom,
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
    property var _camera: ({ centerX: 960, centerY: 540, zoom: 1 })
    readonly property real zoom: _camera.zoom
    readonly property real centerX: _camera.centerX
    readonly property real centerY: _camera.centerY
    readonly property var projection: Projection.centered(_camera, width, height)
    readonly property var displayedProjection: worldView.committedProjection
    // The centre of the reference area used to generate the World.
    property real homeCenterX: 960.0
    property real homeCenterY: 540.0

    readonly property bool ready: world !== null && world.ready === true
    readonly property real viewX: projection.x
    readonly property real viewY: projection.y
    readonly property bool animatingReset: resetAnimation.running
    readonly property bool paused: world !== null && world.paused === true
    readonly property bool seeking: world !== null && world.seeking === true
    readonly property string bookmarkStatusText: world !== null && world.bookmarkSet === true
        ? "Bookmark: tick " + world.bookmarkTick
        : "Bookmark: not set"
    readonly property string legendText:
        "P pause · R resume · Space toggle · . step · -/+ speed · S/N seed · G seek"
        + " · B bookmark · Shift+B recall · Esc cancel seek"
        + " · I inspector · F follow · C counters · F12 capture"
        + " · T timeline · Shift/Ctrl+wheel zoom · Middle-drag pan · Right-click reset\n"
        + bookmarkStatusText

    // Counters start hidden; C toggles the optional overlay.
    property bool countersVisible: false
    property bool bookmarkSeekInFlight: false

    // Seed entry opens with S or its N alias, prefilled with the current run seed.
    property bool seedEntryOpen: false
    property string seedEntryError: ""
    // Seek entry opens with G; its panel lives in SeekOverlay.
    readonly property alias seekEntryOpen: seekOverlay.entryOpen
    readonly property alias seekEntryError: seekOverlay.entryError

    Component.onCompleted: {
        var home = world ? world.singleWindowHome : Qt.point(960, 540)
        homeCenterX = home.x
        homeCenterY = home.y
        setCamera(home.x, home.y, zoom)
        forceActiveFocus()
    }

    // Root keeps keyboard focus while the pointer is over the view.
    Keys.enabled: true
    Keys.onPressed: function(event) {
        if (seeking) {
            if (event.key === Qt.Key_Escape) {
                if (world)
                    world.cancelSeek()
                event.accepted = true
            }
            return
        }
        if (seedEntryOpen) {
            if (event.key === Qt.Key_Escape) {
                closeSeedEntry()
                event.accepted = true
            }
            return
        }
        if (seekEntryOpen) {
            if (event.key === Qt.Key_Escape) {
                closeSeekEntry()
                event.accepted = true
            }
            return
        }
        if (event.key === Qt.Key_T) {
            timelineOverlay.toggleOpen()
            event.accepted = true
            return
        }
        if (timelineOverlay.open && event.key === Qt.Key_Escape) {
            timelineOverlay.close()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal) {
            changeSpeed(ViewMath.speedFactorPerNotch)
            event.accepted = true
        } else if (event.key === Qt.Key_Minus || event.key === Qt.Key_Underscore) {
            changeSpeed(1.0 / ViewMath.speedFactorPerNotch)
            event.accepted = true
        } else if (event.key === Qt.Key_Space) {
            if (world)
                world.togglePause()
            event.accepted = true
        } else if (event.key === Qt.Key_P) {
            if (world)
                world.pause()
            event.accepted = true
        } else if (event.key === Qt.Key_R) {
            if (world)
                world.resume()
            event.accepted = true
        } else if (event.key === Qt.Key_Period || event.key === Qt.Key_Greater) {
            if (world)
                world.stepOnce()
            event.accepted = true
        } else if (event.key === Qt.Key_S || event.key === Qt.Key_N) {
            openSeedEntry()
            event.accepted = true
        } else if (event.key === Qt.Key_G) {
            openSeekEntry()
            event.accepted = true
        } else if (event.key === Qt.Key_B) {
            if (world) {
                if ((event.modifiers & Qt.ShiftModifier) !== 0)
                    recallBookmark()
                else
                    world.saveBookmark()
            }
        } else if (event.key === Qt.Key_C) {
            countersVisible = !countersVisible
            event.accepted = true
        }
    }

    function openSeedEntry() {
        if (!world)
            return
        seedEntryError = ""
        seedInput.text = world.seedText !== undefined ? world.seedText : String(world.seed)
        seedEntryOpen = true
        seedInput.forceActiveFocus()
        seedInput.selectAll()
    }

    function closeSeedEntry() {
        seedEntryOpen = false
        seedEntryError = ""
        forceActiveFocus()
    }

    function applySeedEntry() {
        if (!world) {
            closeSeedEntry()
            return
        }
        if (world.setSeedFromText(seedInput.text)) {
            seedEntryOpen = false
            seedEntryError = ""
            forceActiveFocus()
        } else {
            seedEntryError = "Enter a decimal seed (0-18446744073709551615)"
        }
    }

    function openSeekEntry() {
        if (!world)
            return
        seekOverlay.openSeek(String(world.tick))
    }

    function closeSeekEntry() {
        seekOverlay.closeSeekEntry()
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

    function setCamera(x, y, scale) {
        if (x !== centerX || y !== centerY || scale !== zoom)
            _camera = { centerX: x, centerY: y, zoom: scale }
    }

    function centerOn(x, y) {
        stopResetAnimation()
        setCamera(x, y, zoom)
    }

    // Use the pending projection so multiple input events in one turn compose.
    function zoomAt(px, py, factor) {
        stopResetAnimation()
        const nextZoom = ViewMath.clampZoom(zoom * factor)
        if (nextZoom === zoom)
            return
        const anchor = Projection.worldPoint(projection, px, py)
        setCamera(anchor.x + (width * 0.5 - px) / nextZoom,
                  anchor.y + (height * 0.5 - py) / nextZoom, nextZoom)
    }

    function panBy(dx, dy) {
        if (dx === 0 && dy === 0)
            return
        stopResetAnimation()
        const center = Projection.worldPoint(projection, width * 0.5 - dx, height * 0.5 - dy)
        setCamera(center.x, center.y, zoom)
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
            setCamera(homeCenterX, homeCenterY, 1)
            return
        }
        if (Math.abs(zoom - 1.0) < 1.0e-9
                && Math.abs(centerX - homeCenterX) < 1.0e-9
                && Math.abs(centerY - homeCenterY) < 1.0e-9)
            return
        resetStart = _camera
        resetProgress = 0
        resetAnimation.restart()
    }

    // Recall keeps the current View centre and zoom even while following:
    // pause follow updates until the seek settles, then resume normal follow.
    function recallBookmark() {
        if (!world)
            return false
        objectInspector.followSuspended = true
        const started = world.recallBookmark()
        if (!started) {
            bookmarkSeekInFlight = false
            objectInspector.followSuspended = false
            return false
        }
        if (world.seeking === true) {
            bookmarkSeekInFlight = true
        } else {
            bookmarkSeekInFlight = false
            objectInspector.followSuspended = false
        }
        return true
    }

    function captureNow() {
        return capture.captureNow()
    }

    // The shipped view, hosted once. viewZoom scales the projection inside
    // WorldView; the item itself stays window-sized for every zoom.
    // captureScene is the only item grabbed for a capture; overlays live as
    // siblings outside it (legend, seed entry, inspector, counters, status).
    Item {
        id: sceneSurface
        objectName: "captureScene"
        anchors.fill: parent
        clip: true

        ViewerWorldView {
            id: worldView
            objectName: "worldView"
            anchors.fill: parent
            clip: true
            frameSource: view.world
            ready: view.ready
            hasView: true
            viewX: view.viewX
            viewY: view.viewY
            viewZoom: view.zoom
            projection: view.projection
            qualityPin: view.qualityPin
        }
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
            if (view.seedEntryOpen)
                view.closeSeedEntry()
            if (view.seekEntryOpen)
                view.closeSeekEntry()
            view.forceActiveFocus()
            if (mouse.button === Qt.LeftButton && objectInspector.open)
                objectInspector.handleViewClick(mouse.x, mouse.y)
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

    SingleWindowCapture {
        id: capture
        objectName: "singleWindowCapture"
        world: view.world
        captureScene: sceneSurface
        worldView: worldView
        projection: view.projection
        qualityPin: view.qualityPin
        interactionBlocked: view.seedEntryOpen
    }

    // Compact shortcut legend; always visible so the controls are
    // discoverable, with a transparent backdrop that leaves the View clear.
    Rectangle {
        id: shortcutLegend
        objectName: "shortcutLegend"
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 12
        width: Math.min(view.width - 24, 720)
        height: legendTextItem.implicitHeight + 10
        radius: 4
        color: "#b304070d"
        border.color: "#1d3350"
        z: 10

        Text {
            id: legendTextItem
            objectName: "shortcutLegendText"
            x: 8
            y: 5
            width: parent.width - 16
            wrapMode: Text.WordWrap
            color: "#8fb0cf"
            font.pixelSize: 11
            text: view.legendText
        }
    }

    // Optional simulation counters overlay (C), bound to the published Frame.
    SingleWindowCounters {
        objectName: "simulationCounters"
        visible: view.countersVisible
        frameCounters: view.world ? view.world.counters : null
    }

    // Seed entry overlay (S/N). Enter applies through ViewerWorld's exact
    // decimal parser; Escape returns to the View unchanged.
    Rectangle {
        id: seedEntryPanel
        objectName: "seedEntryPanel"
        visible: view.seedEntryOpen
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(view.width - 32, 420)
        height: seedEntryColumn.implicitHeight + 16
        radius: 5
        color: "#ee0a1220"
        border.color: view.seedEntryError.length > 0 ? "#ff8d8d" : "#2b4a6f"
        z: 20

        Column {
            id: seedEntryColumn
            anchors.centerIn: parent
            width: parent.width - 20
            spacing: 5

            Row {
                spacing: 8
                width: parent.width

                Text {
                    text: "Seed"
                    color: "#9fc2e8"
                    font.pixelSize: 12
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    width: parent.width - 46
                    height: 26
                    radius: 3
                    color: "#0a1524"
                    border.color: seedInput.activeFocus ? "#2f6ca8" : "#2b4a6f"

                    TextInput {
                        id: seedInput
                        objectName: "seedEntryInput"
                        anchors.fill: parent
                        anchors.margins: 4
                        color: "#d5e6ff"
                        font.pixelSize: 12
                        selectByMouse: true
                        onAccepted: view.applySeedEntry()
                        Keys.onEscapePressed: function(event) {
                            view.closeSeedEntry()
                            event.accepted = true
                        }
                    }
                }
            }

            Text {
                objectName: "seedEntryHint"
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: view.seedEntryError.length > 0 ? "#ff8d8d" : "#5f7d9c"
                font.pixelSize: 11
                text: view.seedEntryError.length > 0
                      ? view.seedEntryError
                      : "Enter to apply · Esc to cancel"
            }
        }
    }

    // Exact seek entry, progress/cancel panel and Bookmark status (#58).
    SeekOverlay {
        id: seekOverlay
        world: view.world
        onClosed: view.forceActiveFocus()
        onCancelRequested: {
            if (view.world)
                view.world.cancelSeek()
            view.forceActiveFocus()
        }
    }

    ObjectInspector {
        id: objectInspector
        anchors.fill: parent
        world: view.world
        viewHost: view
    }

    Connections {
        target: view.world
        function onSeekChanged() {
            if (view.world && view.world.seeking === true)
                return
            view.bookmarkSeekInFlight = false
            objectInspector.followSuspended = false
        }
    }

    TimelineOverlay {
        id: timelineOverlay
        world: view.world
        viewHost: view
    }

    property var resetStart
    property real resetProgress: 0

    onResetProgressChanged: {
        if (resetProgress === 0)
            return
        const remaining = 1 - resetProgress
        setCamera(homeCenterX + (resetStart.centerX - homeCenterX) * remaining,
                  homeCenterY + (resetStart.centerY - homeCenterY) * remaining,
                  1 + (resetStart.zoom - 1) * remaining)
    }

    NumberAnimation {
        id: resetAnimation
        objectName: "resetAnimation"
        target: view
        property: "resetProgress"
        from: 0
        to: 1
        duration: 220
        easing.type: Easing.OutCubic
    }
}
