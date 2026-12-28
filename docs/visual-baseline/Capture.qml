import QtQuick
import "../../runtime/viewer" as Viewer
import "../../package/contents/ui/components" as Shared

// A 1:1 host for the ordinary Survey reference Arrangement. The Viewer
// supplies the World, quality and native Star type as it does for its
// interactive window.
Window {
    id: window
    readonly property var world: viewerWorld
    readonly property var views: world.outputs
    readonly property bool dual: views.length === 2
    readonly property int originX: Math.min(...views.map(output => output.x))
    readonly property int originY: Math.min(...views.map(output => output.y))
    readonly property var milestones: world.seedText === "8"
            ? (dual ? [1200, 1317, 1500] : [1200, 1317, 1500, 1522, 7860, 7907, 8027])
            : (world.seedText === "19" ? [3261, 3441, 3981] : [120, 720])
    property int next: 0
    property var paintedOutputs: new Set()
    width: Math.max(...views.map(output => output.x + output.width)) - originX
    height: Math.max(...views.map(output => output.y + output.height)) - originY
    visible: true

    Component.onCompleted: {
        // Decorative drift stays live in the Viewer. Reference PNGs use a
        // fixed phase so only differences in the held World affect them.
        Shared.DeepFieldClock.sampler.stop()
        Shared.DeepFieldClock.seconds = 0
        runToMilestone()
    }

    function runToMilestone() {
        paintedOutputs.clear()
        if (!world.runToTick(milestones[next])) {
            console.error("Cannot advance to tick " + milestones[next])
            Qt.exit(1)
        }
    }

    function outputPainted(outputId) {
        if (world.tick !== milestones[next] || paintedOutputs.has(outputId))
            return
        paintedOutputs.add(outputId)
        if (paintedOutputs.size === views.length)
            Qt.callLater(grabMilestone)
    }

    function grabMilestone() {
        const tick = milestones[next]
        const file = "survey" + (dual ? "-dual-" : "-") + tick + ".png"
        // Every Canvas has finished painting the held Frame. The grab's
        // scene graph sync also picks up the native Star geometry for it.
        if (!arrangement.grabToImage(function(result) {
            if (!result.saveToFile(file)) {
                console.error("Failed to save " + file)
                Qt.exit(1)
                return
            }
            console.log("Captured " + file)
            if (++window.next === window.milestones.length)
                Qt.quit()
            else
                window.runToMilestone()
        })) {
            console.error("Failed to request " + file)
            Qt.exit(1)
        }
    }

    Item {
        id: arrangement
        anchors.fill: parent

        Repeater {
            model: window.views
            Viewer.VirtualOutput {
                required property var modelData
                x: modelData.x - window.originX
                y: modelData.y - window.originY
                width: modelData.width
                height: modelData.height
                outputId: modelData.id
                viewX: modelData.x
                viewY: modelData.y
                outputDpr: modelData.dpr
                world: window.world
                qualityPin: viewerQuality
                badgesVisible: false
                onObjectsPainted: window.outputPainted(outputId)
            }
        }
    }
}
