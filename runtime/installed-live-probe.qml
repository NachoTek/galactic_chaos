import QtQuick
import QtTest

Item {
    id: host
    width: 800
    height: 600

    SignalSpy { id: publications; signalName: "frameChanged" }
    SignalSpy { id: paints; signalName: "scenePainted" }

    TestCase {
        name: "InstalledLiveWallpaper"
        when: windowShown

        function test_fdBurstPaintsNewestCompleteFrame() {
            const component = Qt.createComponent("../package/contents/ui/main.qml")
            compare(component.status, Component.Ready, component.errorString())
            const root = createTemporaryObject(component, host, {
                width: host.width, height: host.height, qualityPin: 0
            })
            verify(root !== null)
            const view = findChild(root, "worldView")
            const source = view.frameSource
            const scene = findChild(view, "composedRenderer")
            paints.target = view
            tryVerify(() => root.sceneReady && root.hasView, 15000)
            tryVerify(() => paints.signalArguments.some(args => args[0] === 1))
            compare(source.frame.tick, 1)
            compare(source.frame.starPoints.byteLength, 0)
            paints.clear()
            publications.target = source
            console.log("READY FOR FD BURST")

            tryCompare(source, "tick", 4)
            tryVerify(() => paints.signalArguments.some(args => args[0] === 4))
            compare(publications.count, 1)
            // Texture loading may repaint the initial snapshot while waiting.
            verify(paints.signalArguments.every(args => args[0] === 1 || args[0] === 4))
            compare(scene.sceneTick, 4)
            compare(scene.objects[0].id, "burst-4")
            compare(source.frame.starPoints.byteLength, 24)

            const stars = findChild(view, "denseStarField")
            verify(stars)
            const image = grabImage(view)
            verify(image.green(320, 240) > image.green(160, 240) + 40,
                   "latest Canvas Star contributes pixels")
            stars.visible = false
            const canvasOnly = grabImage(view)
            let nativePixel = false
            for (let y = 159; y <= 161; ++y)
                for (let x = 319; x <= 321; ++x)
                    nativePixel = nativePixel || image.red(x, y) > canvasOnly.red(x, y) + 40
            verify(nativePixel, "latest native Star contributes pixels")
        }

        function test_renderFramesPaint() {
            const component = Qt.createComponent("../package/contents/ui/main.qml")
            compare(component.status, Component.Ready, component.errorString())
            const root = createTemporaryObject(component, host, {
                width: host.width, height: host.height, qualityPin: 0
            })
            verify(root !== null)
            tryVerify(() => root.sceneReady && root.hasView, 15000)
            const view = findChild(root, "worldView")
            const scene = findChild(view, "composedRenderer")
            const source = view.frameSource
            verify(view.visible)

            // SnapshotRender alone cannot advance this tick or repaint the View.
            const tick = source.frame.tick
            const repaint = view.repaintCount
            tryVerify(() => source.frame.tick > tick && view.repaintCount > repaint, 15000)
            verify(source.frame.starPoints.byteLength > 0)
            tryVerify(() => findChild(view, "denseStarField") !== null)
            const stars = findChild(view, "denseStarField")

            // The installed client continues to publish while the View waits.
            // Releasing the View consumes the newest complete publication.
            view.deferRepaint = true
            const deferredTick = scene.sceneTick
            const deferredRepaints = view.repaintCount
            tryVerify(() => source.frame.tick > deferredTick, 15000)
            compare(scene.sceneTick, deferredTick)
            compare(view.repaintCount, deferredRepaints)
            const releaseFrame = source.frame
            view.deferRepaint = false
            tryVerify(() => view.repaintCount > deferredRepaints)
            verify(scene.sceneTick >= releaseFrame.tick)
            if (scene.sceneTick === releaseFrame.tick) {
                compare(scene.objects.length, releaseFrame.canvasObjects.length)
                verify(scene.objects.length > 0)
                compare(scene.objects[0].id, releaseFrame.canvasObjects[0].id)
            }

            const nebula = scene.children.find(layer => layer.cloudTextures !== undefined)
            verify(nebula !== undefined)
            const canvas = nebula.textureCanvas
            tryVerify(() => [...nebula.cloudTextures, ...nebula.galaxyTextures]
                .every(texture => canvas.isImageLoaded(texture)))
            const paintedRevision = canvas.paintRevision
            tryVerify(() => canvas.paintRevision > paintedRevision && nebula.texturedDrawCount > 0,
                      10000, "live scene draws loaded textures on the shared Canvas")

            // Installed Q1 must retain the procedural Nebula textures and the
            // same shared opacity/scale path, not fall back to a flat disc.
            root.qualityPin = 1
            const q1Revision = canvas.paintRevision
            tryVerify(() => scene.activeQuality === 1
                        && canvas.paintRevision > q1Revision
                        && nebula.texturedDrawCount > 0,
                      10000, "installed Q1 draws procedural Nebula textures")
            root.qualityPin = 0

            // Let the Big Bang opening finish before freezing the Star batch
            // for a pixel comparison. The earliest Stars can quantize to zero
            // alpha while the already loaded textures are drawing.
            tryVerify(() => source.elapsedUsec >= 2800000, 10000)
            // Compare the native batch to an empty View at the same tick.
            view.deferRepaint = true
            scene.visible = false
            stars.visible = false
            const empty = grabImage(view)
            stars.visible = true
            tryVerify(() => !empty.equals(grabImage(view)), 5000,
                      "the native Star batch contributes pixels to the installed View")
            console.log("rendered live tick=" + source.tick
                        + " textured draws=" + nebula.texturedDrawCount
                        + " view=" + JSON.stringify(root.viewRect))
        }
    }
}
