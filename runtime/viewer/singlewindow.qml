import QtQuick

// Galactic Chaos Viewer — Single-window mode (see runtime/viewer/README.md).
//
// `galactic-chaos-viewer --single-window` opens this native decorated,
// resizable window once. It starts restored at 1280×800, or the screen's
// work area when that is smaller, and stays normally maximizable/restorable.
// The window hosts one View of the running default 1920×1080 World through
// the shipped WorldView module; there is no Arrangement UI and no Virtual
// output.
//
// The in-process engine arrives as the `viewerWorld` context property
// (main.cpp). The typeof guard keeps pure-QML smoke tests working without
// the C++ engine: world:null stays on the placeholder path.
Window {
    id: win

    width: 1280
    height: 800
    minimumWidth: 320
    minimumHeight: 240
    title: "Galactic Chaos Viewer"
    color: "#04070d"

    readonly property var world: typeof viewerWorld !== "undefined" ? viewerWorld : null
    readonly property int qualityPin: typeof viewerQuality !== "undefined" ? viewerQuality : -1

    Component.onCompleted: {
        fitToWorkArea()
        showNormal()
        Qt.callLater(singleView.forceActiveFocus)
    }

    onActiveChanged: if (active) singleView.forceActiveFocus()

    // Start restored, no larger than the screen's work area.
    function fitToWorkArea() {
        const workArea = typeof viewerWorkArea !== "undefined" ? viewerWorkArea : null
        var availableWidth = workArea ? workArea.width : Screen.desktopAvailableWidth
        var availableHeight = workArea ? workArea.height : Screen.desktopAvailableHeight
        if (!(availableWidth > 0))
            availableWidth = Screen.width > 0 ? Screen.width : 1280
        if (!(availableHeight > 0))
            availableHeight = Screen.height > 0 ? Screen.height : 800
        width = Math.min(1280, availableWidth)
        height = Math.min(800, availableHeight)
    }

    SingleWindowView {
        id: singleView
        anchors.fill: parent
        world: win.world
        qualityPin: win.qualityPin
    }
}
