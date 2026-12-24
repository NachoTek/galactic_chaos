import QtQuick
import "../../runtime/viewer" as Viewer
import "../../package/contents/ui/components" as Shared

// A 1:1 host for the baseline Arrangements. The Viewer supplies the World,
// quality and native Star type as it does for its interactive window.
Window {
    id: window
    readonly property var world: viewerWorld
    readonly property var views: world.outputs
    readonly property bool dual: views.length === 2
    readonly property int originX: dual ? -1920 : 0
    readonly property var args: Qt.application.arguments
    readonly property string scene: args[args.indexOf("--scene") + 1]
    readonly property var milestones: ({
        survey: [120, 720],
        passage: dual ? [780] : [120, 772, 1440],
        merger: [120, 2400, 2640],
        starburst: [120, 960, 1320],
        "starburst-poor": [120, 960, 1320]
    })[scene]
    property int next: 0
    property var paintedOutputs: new Set()
    width: dual ? 3840 : 1920
    height: 1080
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
        const file = scene + (dual ? "-dual-" : "-") + tick + ".png"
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
                y: modelData.y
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
