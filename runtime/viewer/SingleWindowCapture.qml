import QtQuick

// SingleWindowCapture — F12 saves one paused Frame as annotated.png and
// clean.png plus shared metadata.json (runtime/viewer/README.md, #63).
//
// The clean grab targets `captureScene` (the scene surface holding the shared
// WorldView) alone. Legend, inspector, counters, seed entry, status text and
// cursor are siblings/outside that surface, so overlays added later cannot
// leak into either PNG. The controller composes annotated.png from the same
// clean image.
Item {
    id: capture

    objectName: "singleWindowCapture"
    anchors.fill: parent
    z: 30

    property var world: null
    property Item captureScene: null
    property real viewCenterX: 0
    property real viewCenterY: 0
    property real viewZoom: 1
    property int qualityPin: -1
    property bool interactionBlocked: false

    property bool busy: false
    property string statusText: ""
    property string lastError: ""
    property string lastCaptureDirectory: ""
    property string pendingDirectory: ""
    property int pendingChangeSerial: 0

    readonly property var controller: typeof viewerCapture !== "undefined"
            ? viewerCapture : null

    signal captured(string directory)
    signal failed(string message)

    // Any relevant change while a grab is in flight invalidates it even if
    // the value is restored before the asynchronous callback arrives.
    function noteRelevantChange() {
        if (busy)
            pendingChangeSerial += 1
    }

    onWorldChanged: noteRelevantChange()
    onCaptureSceneChanged: noteRelevantChange()
    onViewCenterXChanged: noteRelevantChange()
    onViewCenterYChanged: noteRelevantChange()
    onViewZoomChanged: noteRelevantChange()
    onQualityPinChanged: noteRelevantChange()

    Connections {
        target: capture.world
        function onObjectsChanged() { capture.noteRelevantChange() }
        function onStatusChanged() { capture.noteRelevantChange() }
        function onPausedChanged() { capture.noteRelevantChange() }
        function onSeekingChanged() { capture.noteRelevantChange() }
        function onSpeedChanged() { capture.noteRelevantChange() }
        function onSeedChanged() { capture.noteRelevantChange() }
    }

    Connections {
        target: capture.captureScene
        function onWidthChanged() { capture.noteRelevantChange() }
        function onHeightChanged() { capture.noteRelevantChange() }
    }

    Connections {
        target: capture.parent
        function onWidthChanged() { capture.noteRelevantChange() }
        function onHeightChanged() { capture.noteRelevantChange() }
    }

    function fail(message) {
        lastError = message
        statusText = message
        statusTimer.stop()
        failed(message)
    }

    function seedIdentity() {
        if (!world)
            return ""
        return world.seedText !== undefined && world.seedText !== null
                ? String(world.seedText) : String(world.seed)
    }

    function captureSnapshot() {
        return {
            seed: seedIdentity(),
            tick: world.tick,
            elapsedSeconds: world.elapsedSeconds,
            sceneName: world.sceneName,
            density: world.density,
            speed: world.speed,
            centerX: viewCenterX,
            centerY: viewCenterY,
            zoom: viewZoom,
            width: captureScene.width,
            height: captureScene.height,
            hostWidth: parent ? parent.width : captureScene.width,
            hostHeight: parent ? parent.height : captureScene.height,
            qualityPin: qualityPin
        }
    }

    function captureSnapshotMatches(snapshot) {
        if (!snapshot || !world || !captureScene || world.ready !== true)
            return false
        if (world.paused !== true || world.seeking === true)
            return false
        const hostWidth = parent ? parent.width : captureScene.width
        const hostHeight = parent ? parent.height : captureScene.height
        return seedIdentity() === snapshot.seed
            && world.tick === snapshot.tick
            && world.elapsedSeconds === snapshot.elapsedSeconds
            && world.sceneName === snapshot.sceneName
            && world.density === snapshot.density
            && world.speed === snapshot.speed
            && viewCenterX === snapshot.centerX
            && viewCenterY === snapshot.centerY
            && viewZoom === snapshot.zoom
            && captureScene.width === snapshot.width
            && captureScene.height === snapshot.height
            && hostWidth === snapshot.hostWidth
            && hostHeight === snapshot.hostHeight
            && qualityPin === snapshot.qualityPin
    }

    function captureNow() {
        if (busy)
            return false
        lastError = ""
        if (!world || world.ready !== true) {
            fail("World is not ready")
            return false
        }
        if (world.seeking === true) {
            fail("Wait for the seek to finish before capturing")
            return false
        }
        if (world.paused !== true) {
            fail("Pause the run before capturing")
            return false
        }
        if (!captureScene || captureScene.width <= 0 || captureScene.height <= 0) {
            fail("Scene is not ready")
            return false
        }
        if (!controller) {
            fail("Capture is unavailable")
            return false
        }

        const snapshot = captureSnapshot()
        const changeSerial = pendingChangeSerial
        const plan = controller.beginCapture(world, viewCenterX, viewCenterY,
                                              viewZoom, captureScene.width,
                                              captureScene.height, qualityPin)
        if (!plan || plan.ok !== true) {
            fail(plan && plan.error ? plan.error : "Capture failed to start")
            return false
        }

        busy = true
        pendingDirectory = plan.directory
        statusText = "Capturing..."
        const requested = captureScene.grabToImage(function(result) {
            if (!result) {
                controller.cancelCapture(plan.directory)
                pendingDirectory = ""
                busy = false
                fail("Scene capture failed")
                return
            }
            if (pendingChangeSerial !== changeSerial
                    || !captureSnapshotMatches(snapshot)) {
                controller.cancelCapture(plan.directory)
                pendingDirectory = ""
                busy = false
                fail("The Frame or View changed during capture")
                return
            }
            if (!result.saveToFile(plan.cleanPath)) {
                controller.cancelCapture(plan.directory)
                pendingDirectory = ""
                busy = false
                fail("Cannot save captured PNG")
                return
            }
            const finished = controller.finishCapture(plan.directory)
            pendingDirectory = ""
            busy = false
            if (!finished) {
                fail(controller.lastError.length > 0
                     ? controller.lastError : "Capture failed")
                return
            }
            lastError = ""
            lastCaptureDirectory = plan.directory
            statusText = "Saved " + plan.directory
            statusTimer.restart()
            captured(plan.directory)
        })
        if (!requested) {
            controller.cancelCapture(plan.directory)
            pendingDirectory = ""
            busy = false
            fail("Scene capture could not start")
            return false
        }
        return true
    }

    Shortcut {
        sequence: "F12"
        context: Qt.WindowShortcut
        enabled: !capture.interactionBlocked
        onActivated: capture.captureNow()
    }

    Rectangle {
        objectName: "captureStatus"
        visible: capture.statusText.length > 0
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 12
        width: Math.min(parent.width - 24, statusLabel.implicitWidth + 16)
        height: statusLabel.implicitHeight + 10
        radius: 4
        color: "#b304070d"
        border.color: capture.lastError.length > 0 ? "#ff8d8d" : "#1d3350"
        z: 1

        Text {
            id: statusLabel
            x: 8
            y: 5
            width: parent.width - 16
            elide: Text.ElideMiddle
            color: capture.lastError.length > 0 ? "#ff8d8d" : "#8fb0cf"
            font.pixelSize: 11
            text: capture.statusText
        }
    }

    Timer {
        id: statusTimer
        interval: 5000
        repeat: false
        onTriggered: if (capture.lastError.length === 0) capture.statusText = ""
    }
}
