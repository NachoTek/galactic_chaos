import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "../../runtime/viewer" as Viewer
import "fixtures.js" as Fx

// WorldView — the one view module both hosts load: the wallpaper root
// (package/contents/ui/main.qml) and the Viewer's Virtual output
// (runtime/viewer/VirtualOutput.qml). Its contract is the repaint
// discipline, which used to be copied into each host:
//
//  - one object repaint per published frame, and none for a tick that
//    changes no object;
//  - the background only when the view's inputs change (size, readiness,
//    view), the objects alone when only the view's offset moves;
//  - nothing before the scene is ready or without a view — never a fallback
//    to the World origin;
//  - deferred repaints are skipped and released with one full repaint;
//  - the projection of World coordinates through the view's offset into the
//    shipped ComposedRenderer, and the placeholder until the scene is ready.
//
// The source publishes a whole Frame. Its separate simulation clock can
// advance without changing the most recent render publication.
Item {
    id: host
    width: 700
    height: 480
    readonly property bool sceneReady: true

    FrameSource {
        id: frames
    }

    component FrameSource: QtObject {
        property var frame: null
        property int tick: 0
        property bool ready: true

        function publish(canvasObjects, starPoints) {
            const next = { canvasObjects: canvasObjects, tick: ++tick }
            if (starPoints !== undefined)
                next.starPoints = starPoints
            frame = next
        }
    }

    Component { id: publicationSource; FrameSource {} }

    Component {
        id: publicationView

        WorldView {
            width: 320
            height: 240
            hasView: true
            autoQuality: false
        }
    }

    SignalSpy {
        id: paintedFrame
        signalName: "scenePainted"
    }

    Component {
        id: virtualOutput

        Viewer.VirtualOutput {
            width: 320
            height: 240
        }
    }

    Component {
        id: recordingStarRenderer

        Item {
            objectName: "recordingStarRenderer"
            property var points
            property int updates: 0
            property var projection

            function setFrame(starPoints, viewX, viewY, zoom, width, height) {
                points = starPoints
                projection = { x: viewX, y: viewY, zoom: zoom, width: width, height: height }
                ++updates
            }
        }
    }

    WorldView {
        id: view
        width: 320
        height: 240
        frameSource: frames
        autoQuality: false
    }

    // Created with its scene already ready, bound from its host as the
    // Viewer's delegates are, and told it has a rectangle in the World.
    WorldView {
        id: eager
        y: 300
        width: 320
        height: 240
        frameSource: frames
        ready: host.sceneReady
        hasView: true
    }

    // Created ready like `eager`, but never told it has a rectangle.
    WorldView {
        id: bare
        x: 360
        y: 300
        width: 320
        height: 240
        frameSource: frames
        ready: host.sceneReady
    }

    TestCase {
        name: "WorldView"
        when: windowShown

        function nebulaLayer(item) {
            const scene = findChild(item, "composedRenderer")
            for (let i = 0; i < scene.children.length; ++i) {
                const child = scene.children[i]
                if (child.cloudTextures !== undefined
                        && child.legacyCloudTextures !== undefined
                        && child.galaxyTextures !== undefined)
                    return child
            }
            return null
        }

        function startupTextureUrls(layer) {
            // Mirror NebulaLayer's Component.onCompleted preload.
            var urls = []
            for (var i = 0; i < layer.legacyCloudTextures.length; ++i)
                urls.push(layer.legacyCloudTextures[i])
            for (var j = 0; j < layer.galaxyTextures.length - 1; ++j)
                urls.push(layer.galaxyTextures[j])
            for (var k = 0; k < layer.cloudTextures.length; ++k)
                urls.push(layer.cloudTextures[k])
            return urls
        }

        function waitForStartupTextures() {
            const layer = nebulaLayer(view)
            verify(layer !== null, "WorldView hosts the shipped NebulaLayer")
            tryVerify(function() {
                return startupTextureUrls(layer).every(function(url) {
                    return layer.textureCanvas.isImageLoaded(url)
                })
            }, 3000, "startup Nebula textures finish loading while unready")
        }

        function nextEventLoopTurn() {
            var turned = false
            Qt.callLater(function() { turned = true })
            tryVerify(function() { return turned }, 1000, "event loop turn")
        }

        // Every test starts from the same view: not ready, with a view, at
        // the World origin, 320 x 240. Startup Nebula preloads must finish
        // while it is still unready, so their asynchronous textureReady
        // invalidations cannot land after a test publishes or makes ready.
        // The counters are compared as deltas, so their absolute values do
        // not matter.
        function init() {
            view.ready = false
            view.hasView = true
            view.width = 320
            view.height = 240
            view.viewX = 0
            view.viewY = 0
            waitForStartupTextures()
        }

        function test_ready_view_paints_the_latest_complete_frame() {
            const source = createTemporaryObject(publicationSource, host)
            const output = createTemporaryObject(publicationView, host, { frameSource: source })
            verify(output !== null)
            const scene = findChild(output, "composedRenderer")
            paintedFrame.target = output
            paintedFrame.clear()
            source.publish([])
            source.publish([Fx.star(1, 100, 100, 1, 1, 1, 1, 1)])
            ++source.tick
            compare(output.repaintCount, 0)

            output.ready = true
            tryCompare(paintedFrame, "count", 1)
            compare(paintedFrame.signalArguments[0][0], 2)
            tryCompare(scene, "starCount", 1)
        }

        function test_changed_dense_frame_paints_its_own_canvas_and_native_stars() {
            const source = createTemporaryObject(publicationSource, host)
            const output = createTemporaryObject(publicationView, host, {
                frameSource: source, nativeStarComponent: recordingStarRenderer, ready: true
            })
            verify(output !== null)
            const scene = findChild(output, "composedRenderer")
            paintedFrame.target = output
            paintedFrame.clear()
            source.publish([], new Uint8Array([1]).buffer)
            tryCompare(paintedFrame, "count", 1)
            const stars = findChild(output, "recordingStarRenderer")
            verify(stars !== null)
            paintedFrame.clear()
            const repaints = output.repaintCount
            const updates = stars.updates

            const canvas = [Fx.star(42, 100, 100, 1, 1, 1, 1, 1)]
            source.publish(canvas, new Uint8Array([2, 3]).buffer)
            ++source.tick
            tryCompare(paintedFrame, "count", 1)
            compare(paintedFrame.signalArguments[0][0], 2)
            compare(scene.objects[0].id, "42")
            compare(new Uint8Array(stars.points)[1], 3)
            compare(stars.updates, updates + 1)
            compare(output.repaintCount, repaints + 1)

            source.publish(canvas, new ArrayBuffer(0))
            compare(findChild(output, "recordingStarRenderer"), stars)
            tryVerify(() => stars.points.byteLength === 0)
            source.publish(canvas)
            tryVerify(() => findChild(output, "recordingStarRenderer") === null)
        }

        function test_compound_geometry_commits_once_with_the_latest_frame() {
            const source = createTemporaryObject(publicationSource, host)
            source.publish([], new Uint8Array([1]).buffer)
            const output = createTemporaryObject(publicationView, host, {
                frameSource: source, nativeStarComponent: recordingStarRenderer, ready: true
            })
            paintedFrame.target = output
            paintedFrame.clear()
            tryCompare(paintedFrame, "count", 1)
            const stars = findChild(output, "recordingStarRenderer")
            verify(stars !== null)
            const updates = stars.updates
            const repaints = output.repaintCount
            const backgrounds = output.backgroundRepaintCount
            paintedFrame.clear()

            output.viewX = -40
            output.viewY = 20
            output.viewZoom = 2
            output.width = 360
            source.publish([], new Uint8Array([2]).buffer)
            source.publish([], new Uint8Array([3]).buffer)
            ++source.tick

            tryCompare(paintedFrame, "count", 1)
            compare(output.repaintCount, repaints + 1)
            compare(output.backgroundRepaintCount, backgrounds + 1)
            compare(stars.updates, updates + 1)
            compare(new Uint8Array(stars.points)[0], 3)
            compare(stars.projection, { x: -40, y: 20, zoom: 2, width: 360, height: 240 })
            compare(paintedFrame.signalArguments[0][0], 3)
        }

        function childWithMethod(item, method) {
            for (let i = 0; i < item.children.length; ++i) {
                const child = item.children[i]
                if (typeof child[method] === "function")
                    return child
            }
            return null
        }

        function test_virtual_output_paints_the_latest_frame_at_the_settled_drop() {
            const source = createTemporaryObject(publicationSource, host)
            source.publish([])
            const output = createTemporaryObject(virtualOutput, host, { world: source })
            verify(output !== null)
            const worldView = findChild(output, "worldView")
            const scene = findChild(output, "composedRenderer")
            const meter = childWithMethod(scene, "sampleFrame")
            const background = childWithMethod(scene, "repainted")
            verify(meter !== null)
            verify(background !== null)
            // Drive the production hysteresis with deterministic frame times.
            meter.running = false
            meter.reset()
            paintedFrame.target = worldView
            paintedFrame.clear()
            tryCompare(paintedFrame, "count", 1)
            tryVerify(() => background.painted)
            const repaints = worldView.repaintCount
            const objectRevision = scene._objectRevision
            const backgroundPaints = background.paintCount
            paintedFrame.clear()

            output.dragRequested.connect(function(x, y) { output.viewX = x })
            output.dropRequested.connect(function() { output.viewX = 100 })
            mousePress(output, 100, 100, Qt.LeftButton)
            mouseMove(output, 140, 100)
            verify(worldView.deferRepaint)
            source.publish([])
            source.publish([Fx.star(3, 400, 100, 1, 1, 1, 1, 1)])
            compare(worldView.activeQuality, 0)
            for (let i = 0; i < meter.windowSamples * meter.degradeWindows; ++i)
                meter.sampleFrame(40)
            compare(worldView.activeQuality, 1)
            wait(100)
            compare(worldView.repaintCount, repaints)
            compare(scene._objectRevision, objectRevision)
            compare(background.paintCount, backgroundPaints)
            compare(paintedFrame.count, 0)

            mouseRelease(output, 140, 100, Qt.LeftButton)
            tryCompare(worldView, "repaintCount", repaints + 1)
            tryCompare(paintedFrame, "count", 1)
            compare(paintedFrame.signalArguments[0][0], 3)
            compare(paintedFrame.signalArguments[0][1], 1)
            tryCompare(scene, "starCount", 1)
        }

        function makeReady() {
            const before = view.repaintCount
            view.ready = true
            tryCompare(view, "repaintCount", before + 1)
            nextEventLoopTurn()
            compare(view.repaintCount, before + 1,
                    "becoming ready commits once with no late invalidation")
        }

        function test_01_repaints_once_per_published_frame() {
            makeReady()
            var before = view.repaintCount
            frames.publish(Fx.stars())
            tryCompare(view, "repaintCount", before + 1)
            nextEventLoopTurn()
            compare(view.repaintCount, before + 1,
                    "one published frame commits once with no late invalidation")
        }

        function test_02_a_tick_that_changes_no_object_does_not_repaint() {
            // An empty delta advances the tick only; nothing drawn depends on it.
            makeReady()
            var before = view.repaintCount
            frames.tick += 1
            nextEventLoopTurn()
            compare(view.repaintCount, before)
        }

        function test_03_nothing_is_repainted_before_the_scene_is_ready() {
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            frames.publish(Fx.stars())
            frames.tick += 1
            compare(view.repaintCount, repaints)
            compare(view.backgroundRepaintCount, backgrounds)
        }

        function test_04_nothing_is_repainted_without_a_view() {
            // A host with no matching output must render nothing at all — never
            // a fallback to the World origin.
            view.ready = true
            view.hasView = false
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            frames.publish(Fx.stars())
            view.viewX = 50
            view.width = 640
            compare(view.repaintCount, repaints)
            compare(view.backgroundRepaintCount, backgrounds)
        }

        function test_05_becoming_ready_repaints_the_background_and_the_objects_once() {
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            view.ready = true
            tryCompare(view, "repaintCount", repaints + 1)
            compare(view.backgroundRepaintCount, backgrounds + 1)
            nextEventLoopTurn()
            compare(view.repaintCount, repaints + 1,
                    "becoming ready commits once with no late invalidation")
        }

        function test_06_a_size_change_repaints_the_background_with_the_objects() {
            makeReady()
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            view.width = 640
            tryCompare(view, "backgroundRepaintCount", backgrounds + 1)
            tryCompare(view, "repaintCount", repaints + 1)
        }

        function test_07_an_offset_change_repaints_the_objects_not_the_background() {
            // The view moved inside the same World: the same objects, projected
            // differently. The background does not depend on the offset.
            makeReady()
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            view.viewX = 100
            tryCompare(view, "repaintCount", repaints + 1)
            compare(view.backgroundRepaintCount, backgrounds)
        }

        function test_08_gaining_a_view_repaints_the_background_with_the_objects() {
            // The wallpaper root's output arrives after the scene is Ready.
            makeReady()
            view.hasView = false
            frames.publish([Fx.star(8, 100, 100, 1, 1, 1, 1, 1)])
            const newest = frames.tick
            paintedFrame.target = view
            paintedFrame.clear()
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            view.hasView = true
            tryCompare(view, "repaintCount", repaints + 1)
            compare(view.backgroundRepaintCount, backgrounds + 1)
            tryCompare(paintedFrame, "count", 1)
            compare(paintedFrame.signalArguments[0][0], newest)
        }

        function test_09_a_deferred_repaint_is_skipped_then_released_once() {
            // The Viewer drags an output: every repaint meanwhile is judder, and
            // the release catches the content up to the final state.
            makeReady()
            view.deferRepaint = true
            var repaints = view.repaintCount
            var backgrounds = view.backgroundRepaintCount
            frames.publish(Fx.stars())
            view.viewX = 40
            compare(view.repaintCount, repaints, "nothing while deferred")
            view.deferRepaint = false
            tryCompare(view, "repaintCount", repaints + 1)
            compare(view.backgroundRepaintCount, backgrounds + 1,
                    "one background repaint on release")
        }

        function test_10_the_scene_is_shown_only_when_ready_with_a_view() {
            var scene = findChild(view, "composedRenderer")
            verify(scene !== null, "WorldView hosts the shipped ComposedRenderer")
            verify(!scene.visible, "not before the scene is ready")
            view.hasView = false
            view.ready = true
            verify(!scene.visible, "never a fallback to the World origin")
            view.hasView = true
            tryCompare(scene, "visible", true)
        }

        function test_11_projects_world_coordinates_through_the_view_offset() {
            // A star at World x = 350 (6 px extent) is outside a 320 px view at
            // the World origin, and inside the same view once it sits at x = 40.
            var scene = findChild(view, "composedRenderer")
            view.ready = true
            frames.publish([ Fx.star(1, 350, 100, 1.0, 1.0, 1, 1, 1) ])
            tryCompare(scene, "starCount", 0)
            view.viewX = 40
            tryCompare(scene, "starCount", 1)
        }

        function test_12_the_placeholder_paints_until_the_scene_is_ready() {
            tryVerify(function () { return view.placeholderPaintCount >= 1 }, 3000,
                     "the placeholder painted while the scene was not ready")
            view.ready = true
            // Let any paint requested before the scene became ready land.
            wait(100)
            var painted = view.placeholderPaintCount
            // Four placeholder intervals: the timer is 33 ms.
            wait(150)
            compare(view.placeholderPaintCount, painted,
                    "the placeholder stopped painting once the scene is ready")
        }

        function test_13_the_quality_pin_reaches_the_renderer() {
            // The wallpaper pins a level for measurement through its root.
            view.qualityPin = 2
            compare(view.activeQuality, 2)
            view.qualityPin = 1
            compare(view.activeQuality, 1)
        }

        function test_14_a_view_created_with_the_scene_ready_repaints_at_once() {
            // The Viewer adds an output while its World is already generated:
            // nothing about the view changes afterwards, so the first repaint
            // must not wait for the next published frame.
            verify(eager.backgroundRepaintCount >= 1, "background painted")
            verify(eager.repaintCount >= 1, "objects painted")
        }

        function test_15_a_view_not_given_a_rectangle_draws_nothing() {
            // "Never the World origin" holds unless the host says the view
            // has a rectangle: a host that forgets draws nothing, not a
            // fallback to the origin.
            var scene = findChild(bare, "composedRenderer")
            verify(scene !== null, "the view hosts the shipped ComposedRenderer")
            verify(!scene.visible)
            compare(bare.backgroundRepaintCount, 0)
            compare(bare.repaintCount, 0)
        }
    }
}
