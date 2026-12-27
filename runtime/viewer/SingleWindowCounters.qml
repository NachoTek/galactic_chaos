import QtQuick

// Optional Single-window simulation counters overlay (#62).
//
// Shows the Cycle phase, Star count, Galaxy count and remaining Cosmic dust
// of the published Frame. The parent toggles `visible` with C; `frameCounters`
// is ViewerWorld.counters, refreshed with the same published Frame as the
// rendered objects (so seeks and single steps update it too).
Rectangle {
    id: overlay

    objectName: "simulationCounters"
    property var frameCounters: null

    readonly property bool hasCounters: frameCounters !== null
        && frameCounters !== undefined
    readonly property string cyclePhaseText: hasCounters
        && frameCounters.cyclePhase !== undefined
        ? String(frameCounters.cyclePhase) : "—"
    readonly property string starCountText: hasCounters
        && frameCounters.starCount !== undefined
        ? String(frameCounters.starCount) : "—"
    readonly property string galaxyCountText: hasCounters
        && frameCounters.galaxyCount !== undefined
        ? String(frameCounters.galaxyCount) : "—"
    readonly property string cosmicDustText: hasCounters
        && frameCounters.dustRemaining !== undefined
        ? Number(frameCounters.dustRemaining).toFixed(1) : "—"

    anchors.left: parent.left
    anchors.top: parent.top
    anchors.margins: 12
    width: content.implicitWidth + 16
    height: content.implicitHeight + 10
    radius: 4
    color: "#b304070d"
    border.color: "#1d3350"
    z: 10

    Column {
        id: content
        x: 8
        y: 5
        spacing: 2

        Text {
            objectName: "counterCyclePhase"
            color: "#9fc2e8"
            font.pixelSize: 11
            text: "Cycle phase: " + overlay.cyclePhaseText
        }
        Text {
            objectName: "counterStarCount"
            color: "#9fc2e8"
            font.pixelSize: 11
            text: "Stars: " + overlay.starCountText
        }
        Text {
            objectName: "counterGalaxyCount"
            color: "#9fc2e8"
            font.pixelSize: 11
            text: "Galaxies: " + overlay.galaxyCountText
        }
        Text {
            objectName: "counterCosmicDust"
            color: "#9fc2e8"
            font.pixelSize: 11
            text: "Cosmic dust left: " + overlay.cosmicDustText
        }
    }
}
