import QtQuick
import QtTest
import "../../package/contents/ui/components" as Render
import "../../runtime/viewer"

// Single-window Frame capture (#63, runtime/viewer/README.md).
//
// F12 saves an annotated PNG and a clean PNG from one paused Frame plus
// shared metadata. The clean PNG is grabbed from the scene surface alone, so
// overlays (legend, future inspector/counters, test overlays) outside that
// surface never enter either image. The annotated PNG is the same Frame with
// the capture details drawn on top; outside that annotation the two images
// match pixel for pixel.
Item {
    id: testRoot
    width: 640
    height: 480

    SingleWindowView {
        id: view
        objectName: "singleWindowViewUnderTest"
        anchors.fill: parent
        width: 640
        height: 480
        world: viewerWorld
        qualityPin: 0
    }

    property var testOverlay: null

    SignalSpy { id: stillPublications; target: stillViewerWorld; signalName: "frameChanged" }

    TestCase {
        id: testCase
        name: "SingleWindowCapture"
        when: windowShown

        function initTestCase() {
            // Keep the backdrop fixed for pixel comparisons across captures.
            // Its wall clock runs independently of the paused simulation.
            Render.DeepFieldClock.sampler.stop()
        }

        function cleanupTestCase() {
            Render.DeepFieldClock.sampler.start()
        }

        function init() {
            view.world = viewerWorld
            if (testRoot.testOverlay) {
                testRoot.testOverlay.destroy()
                testRoot.testOverlay = null
            }
            view.width = 640
            view.height = 480
            view.setCamera(960, 540, 1.0)
            view.resetView(false)
            view.qualityPin = 0
            viewerWorld.speed = 1.0
            viewerWorld.setSeed(2468)
            viewerWorld.pause()
            wait(30)
        }

        property int mutationSeed: 4200

        function stepTo(tick) {
            while (viewerWorld.tick < tick) {
                if (!viewerWorld.stepOnce())
                    return false
            }
            return viewerWorld.tick === tick
        }

        function prepareCaptureFixture(targetTick) {
            var tick = targetTick === undefined ? 3 : targetTick
            if (viewerWorld.seeking)
                viewerWorld.cancelSeek()
            viewerWorld.speed = 1.0
            mutationSeed += 1
            viewerWorld.setSeed(mutationSeed)
            testRoot.width = 640
            testRoot.height = 480
            view.width = 640
            view.height = 480
            view.setCamera(960, 540, 1.0)
            view.qualityPin = 0
            viewerWorld.pause()
            verify(stepTo(tick))
            wait(30)
            compare(viewerWorld.tick, tick)
            compare(viewerWorld.paused, true)
        }

        function checkAsyncMutation(label, mutate) {
            prepareCaptureFixture()
            var capture = findChild(view, "singleWindowCapture")
            verify(capture !== null)
            var before = capture.lastCaptureDirectory
            verify(capture.captureNow(), label + " capture starts")
            mutate()
            tryVerify(function() { return !capture.busy }, 5000,
                       label + " mutation finishes the grab")
            compare(capture.lastCaptureDirectory, before,
                    label + " mutation must not publish a capture")
            verify(capture.lastError.length > 0,
                   label + " mutation reports why it was discarded")
            verify(capture.pendingDirectory.length === 0,
                   label + " mutation leaves no pending capture")
            if (viewerWorld.seeking)
                viewerWorld.cancelSeek()
            wait(20)
        }

        function checkAsyncRoundTripMutation(label, mutate, restore, targetTick) {
            prepareCaptureFixture(targetTick)
            var capture = findChild(view, "singleWindowCapture")
            verify(capture !== null)
            var before = capture.lastCaptureDirectory
            verify(capture.captureNow(), label + " capture starts")
            mutate()
            restore()
            tryVerify(function() { return !capture.busy }, 5000,
                       label + " round-trip mutation finishes the grab")
            compare(capture.lastCaptureDirectory, before,
                    label + " round-trip mutation must not publish a capture")
            verify(capture.lastError.length > 0,
                   label + " round-trip mutation reports why it was discarded")
            verify(capture.pendingDirectory.length === 0,
                   label + " round-trip mutation leaves no pending capture")
            if (viewerWorld.seeking)
                viewerWorld.cancelSeek()
            wait(20)
        }

        function captureNow() {
            var capture = findChild(view, "singleWindowCapture")
            verify(capture !== null, "SingleWindowView hosts the capture component")
            var before = capture.lastCaptureDirectory
            var started = capture.captureNow()
            if (started === true) {
                tryVerify(function() {
                    return !capture.busy && capture.lastCaptureDirectory.length > 0
                        && capture.lastCaptureDirectory !== before
                }, 5000, "capture finishes")
            }
            return capture
        }

        function test_01_capture_pair_shared_metadata_and_overlays_excluded() {
            verify(viewerWorld.setSeedFromText("5150"))
            verify(stepTo(7))
            compare(viewerWorld.tick, 7)
            compare(viewerWorld.paused, true)

            view.setCamera(980.5, 520.25, 1.5)
            view.qualityPin = 0

            // The shared scene surface excludes overlays: WorldView lives
            // inside it, the legend does not.
            var scene = findChild(view, "captureScene")
            verify(scene !== null, "captureScene exists")
            var worldView = findChild(view, "worldView")
            verify(worldView !== null, "worldView exists")
            verify(worldView.parent === scene, "WorldView is inside captureScene")
            verify(findChild(scene, "shortcutLegend") === null,
                   "shortcut legend is outside the grabbed scene")
            var legend = findChild(view, "shortcutLegend")
            verify(legend !== null && legend.visible,
                   "legend is enabled while capturing")

            // A later overlay (inspector/counters) can also live outside the
            // scene and must not appear in either PNG.
            testRoot.testOverlay = Qt.createQmlObject(
                'import QtQuick; Rectangle { color: "#ff00ff"; z: 50; anchors.fill: parent }',
                view, "captureTestOverlay")
            wait(50)

            var capture = captureNow()
            verify(capture.lastCaptureDirectory.length > 0)
            compare(capture.lastError, "")
            var dir = capture.lastCaptureDirectory
            var metadataPath = dir + "/metadata.json"
            var cleanPath = dir + "/clean.png"
            var annotatedPath = dir + "/annotated.png"

            compare(viewerTest.fileExists(metadataPath), true, "metadata.json saved")
            compare(viewerTest.fileExists(cleanPath), true, "clean.png saved")
            compare(viewerTest.fileExists(annotatedPath), true, "annotated.png saved")

            var meta = viewerTest.readJson(metadataPath)
            compare(meta.version, 1)
            compare(meta.physicsVersion, 8)
            compare(meta.seed, 5150)
            compare(meta.seedText, "5150")
            compare(meta.scene, "survey")
            compare(meta.density, 0)
            compare(meta.quality, 0)
            compare(meta.tick, 7)
            compare(meta.tickText, "7")
            compare(meta.paused, true)
            verify(meta.speed > 0)
            verify(meta.elapsedSeconds > 0)
            verify(meta.buildRevision.length > 0, "build revision recorded")
            fuzzyCompare(meta.view.centerX, 980.5, 1e-9)
            fuzzyCompare(meta.view.centerY, 520.25, 1e-9)
            fuzzyCompare(meta.view.zoom, 1.5, 1e-9)
            compare(meta.view.width, 640)
            compare(meta.view.height, 480)
            fuzzyCompare(meta.view.originX, 980.5 - 640 / (2 * 1.5), 1e-9)
            fuzzyCompare(meta.view.originY, 520.25 - 480 / (2 * 1.5), 1e-9)
            compare(meta.dimensions.width, 640)
            compare(meta.dimensions.height, 480)
            compare(meta.images.clean, "clean.png")
            compare(meta.images.annotated, "annotated.png")

            compare(viewerTest.imageWidth(cleanPath), 640)
            compare(viewerTest.imageHeight(cleanPath), 480)
            compare(viewerTest.imageWidth(annotatedPath), 640)
            compare(viewerTest.imageHeight(annotatedPath), 480)

            // Shared metadata travels with both PNGs.
            var cleanMeta = viewerTest.imageText(cleanPath, "GalacticChaosMetadata")
            var annotatedMeta = viewerTest.imageText(annotatedPath, "GalacticChaosMetadata")
            verify(cleanMeta.length > 0 && cleanMeta === annotatedMeta,
                   "both PNGs carry the same embedded metadata")
            verify(cleanMeta.indexOf("\"tickText\":\"7\"") >= 0)
            verify(cleanMeta.indexOf("\"seedText\":\"5150\"") >= 0)
            var cleanMetaJson = JSON.parse(cleanMeta)
            var annotatedMetaJson = JSON.parse(annotatedMeta)
            compare(cleanMetaJson.physicsVersion, 8,
                    "clean PNG embedded physicsVersion")
            compare(annotatedMetaJson.physicsVersion, 8,
                    "annotated PNG embedded physicsVersion")
            compare(cleanMetaJson.physicsVersion, meta.physicsVersion)
            compare(annotatedMetaJson.physicsVersion, meta.physicsVersion)

            // The annotated PNG carries the agreed details; the clean PNG
            // carries no annotation text.
            var annotation = viewerTest.imageText(annotatedPath,
                                                  "GalacticChaosAnnotation")
            verify(annotation.indexOf("Seed: 5150") >= 0, "annotation shows seed")
            verify(annotation.indexOf("Scene: survey") >= 0, "annotation shows scene")
            verify(annotation.indexOf("Density: 0") >= 0, "annotation shows density")
            verify(annotation.indexOf("Elapsed:") >= 0, "annotation shows elapsed time")
            verify(annotation.indexOf("Tick: 7") >= 0, "annotation shows exact tick")
            compare(viewerTest.imageText(cleanPath, "GalacticChaosAnnotation"), "")

            // The scene and framing match: outside the annotation panel in
            // the top-left, clean and annotated are pixel-identical.
            verify(viewerTest.differingPixels(cleanPath, annotatedPath,
                                              0, 0, 640, 480) > 100,
                   "annotated PNG differs in the annotation panel")
            compare(viewerTest.differingPixels(cleanPath, annotatedPath,
                                               360, 0, 280, 480), 0)
            compare(viewerTest.differingPixels(cleanPath, annotatedPath,
                                               0, 140, 640, 340), 0)

            // Neither PNG contains the magenta overlay or any legend/interface
            // pixels from outside the scene surface.
            compare(viewerTest.colorPixelCount(cleanPath, 255, 0, 255, 8), 0,
                    "clean PNG excludes overlay")
            compare(viewerTest.colorPixelCount(annotatedPath, 255, 0, 255, 8), 0,
                    "annotated PNG excludes overlay")
        }

        function test_02_exact_large_seed_tick_metadata_reproduces_frame() {
            var seedText = "9007199254740993"
            verify(viewerWorld.setSeedFromText(seedText))
            verify(stepTo(3))
            view.setCamera(1000.25, 500.5, 2.0)
            wait(40)
            var objectsAtCapture = JSON.stringify(viewerWorld.objects)
            verify(objectsAtCapture.length > 2)

            var capture = captureNow()
            var dir = capture.lastCaptureDirectory
            verify(dir.length > 0)
            var meta = viewerTest.readJson(dir + "/metadata.json")
            compare(meta.physicsVersion, 8)
            compare(meta.seedText, seedText)
            compare(meta.seed, seedText, "large seed stays exact as decimal text")
            compare(meta.tick, 3)
            compare(meta.tickText, "3")

            // Recreate the Frame and framing from the shared metadata alone.
            verify(viewerWorld.setSeedFromText(meta.seedText))
            var targetTick = parseInt(meta.tickText, 10)
            verify(stepTo(targetTick))
            view.setCamera(meta.view.centerX, meta.view.centerY, meta.view.zoom)
            compare(viewerWorld.tick, meta.tick)
            compare(viewerWorld.seedText, meta.seedText)
            compare(JSON.stringify(viewerWorld.objects), objectsAtCapture,
                    "seed, scene, density and exact tick reproduce the Frame")
            fuzzyCompare(view.viewX, meta.view.originX, 1e-9)
            fuzzyCompare(view.viewY, meta.view.originY, 1e-9)
        }

        function test_capture_immediately_after_zoom_matches_settled_view() {
            // Capture from the same event turn as the camera update, before
            // the View has had a chance to paint its new projection.
            prepareCaptureFixture()
            view.zoomAt(170, 130, 1.5)
            var capture = captureNow()
            var immediate = capture.lastCaptureDirectory
            var meta = viewerTest.readJson(immediate + "/metadata.json")
            compare(meta.view.zoom, 1.5)
            fuzzyCompare(meta.view.centerX, 910, 1e-9)
            fuzzyCompare(meta.view.centerY, 503.3333333333333, 1e-9)
            compare(meta.tick, 3)

            wait(50)
            capture = captureNow()
            compare(viewerTest.differingPixels(immediate + "/clean.png",
                        capture.lastCaptureDirectory + "/clean.png", 0, 0, 640, 480), 0)
        }

        function test_03_capture_rejects_a_seek_in_flight() {
            prepareCaptureFixture()
            var capture = findChild(view, "singleWindowCapture")
            verify(capture !== null)
            var before = capture.lastCaptureDirectory
            verify(viewerWorld.seekToTick(300000))
            verify(viewerWorld.seeking, "long seek is in flight")
            compare(capture.captureNow(), false,
                    "capture does not start while seeking")
            verify(capture.lastError.indexOf("seek") >= 0,
                   "seek rejection explains why the Frame is not stable")
            compare(capture.lastCaptureDirectory, before)
            verify(!capture.busy)
            viewerWorld.cancelSeek()
            tryVerify(function() { return !viewerWorld.seeking }, 1000)
            compare(viewerWorld.tick, 3)
        }

        function test_04_async_grab_discards_frame_view_resize_seek_and_playback_mutations() {
            checkAsyncMutation("Frame", function() {
                verify(viewerWorld.stepOnce())
            })
            checkAsyncMutation("View center", function() {
                view.centerOn(view.centerX + 25, view.centerY)
            })
            checkAsyncMutation("View zoom", function() {
                view.setCamera(view.centerX, view.centerY, 1.5)
            })
            checkAsyncMutation("View resize", function() {
                testRoot.width = 600
            })
            checkAsyncMutation("Playback speed", function() {
                viewerWorld.speed = 2.0
            })
            checkAsyncMutation("Seek", function() {
                verify(viewerWorld.seekToTick(300000))
            })
        }

        function test_05_async_grab_rejects_mutations_that_return_before_completion() {
            checkAsyncRoundTripMutation("View center", function() {
                view.centerOn(view.centerX + 25, view.centerY)
            }, function() {
                view.centerOn(view.centerX - 25, view.centerY)
            })
            checkAsyncRoundTripMutation("View zoom", function() {
                view.setCamera(view.centerX, view.centerY, 1.5)
            }, function() {
                view.setCamera(view.centerX, view.centerY, 1.0)
            })
            checkAsyncRoundTripMutation("View resize", function() {
                testRoot.width = 600
            }, function() {
                testRoot.width = 640
            })
            checkAsyncRoundTripMutation("Quality pin", function() {
                view.qualityPin = 1
            }, function() {
                view.qualityPin = 0
            })
            checkAsyncRoundTripMutation("Playback speed", function() {
                viewerWorld.speed = 2.0
            }, function() {
                viewerWorld.speed = 1.0
            })
            checkAsyncRoundTripMutation("Playback pause", function() {
                viewerWorld.resume()
            }, function() {
                viewerWorld.pause()
            })
            checkAsyncRoundTripMutation("Seek", function() {
                verify(viewerWorld.seekToTick(300000))
            }, function() {
                viewerWorld.cancelSeek()
            })
            var nextSeed = mutationSeed + 2
            checkAsyncRoundTripMutation("Run seed", function() {
                viewerWorld.setSeed(nextSeed)
            }, function() {
                viewerWorld.setSeed(mutationSeed)
            }, 0)

            // A rejected grab cleans up fully: an untouched capture succeeds.
            prepareCaptureFixture()
            var capture = findChild(view, "singleWindowCapture")
            verify(capture !== null)
            var before = capture.lastCaptureDirectory
            verify(capture.captureNow(), "post-mutation capture starts")
            tryVerify(function() {
                return !capture.busy && capture.lastCaptureDirectory.length > 0
                    && capture.lastCaptureDirectory !== before
            }, 5000, "post-mutation capture succeeds")
            compare(capture.lastError, "")
            verify(capture.pendingDirectory.length === 0)
        }

        function test_06_f12_hotkey_captures_only_paused_frame() {
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 1000)
            verify(viewerWorld.setSeedFromText("123"))
            verify(stepTo(2))
            compare(viewerWorld.paused, true)

            var capture = findChild(view, "singleWindowCapture")
            verify(capture !== null)
            var before = capture.lastCaptureDirectory
            var beforeTick = viewerWorld.tick

            keyClick(Qt.Key_F12)
            tryVerify(function() {
                return !capture.busy && capture.lastCaptureDirectory.length > 0
                    && capture.lastCaptureDirectory !== before
            }, 5000, "F12 captures the paused Frame")
            compare(viewerWorld.tick, beforeTick, "capture does not advance the World")
            compare(viewerWorld.paused, true)
            var meta = viewerTest.readJson(capture.lastCaptureDirectory + "/metadata.json")
            compare(meta.tick, beforeTick)
            compare(meta.paused, true)

            // While running there is no paused Frame to capture.
            viewerWorld.resume()
            tryVerify(function() { return viewerWorld.tick > beforeTick }, 1500)
            var runningDir = capture.lastCaptureDirectory
            compare(capture.captureNow(), false)
            compare(capture.lastCaptureDirectory, runningDir,
                    "running capture does not write a frame")
            verify(capture.statusText.length > 0)
            viewerWorld.pause()
        }

        function test_07_capture_records_exact_paused_tick_after_clock_only_step() {
            view.world = stillViewerWorld
            compare(stillViewerWorld.tick, 0)
            verify(stillViewerWorld.frame.canvasObjects.length > 0)
            const initial = captureNow().lastCaptureDirectory
            verify(initial.length > 0)

            stillPublications.clear()
            verify(stillViewerWorld.stepOnce())
            compare(stillViewerWorld.tick, 1)
            compare(stillPublications.count, 0)
            compare(stillViewerWorld.frame.tick, 0)

            const capture = captureNow()
            verify(capture.lastCaptureDirectory !== initial)
            compare(capture.lastError, "")
            compare(stillPublications.count, 0)
            const meta = viewerTest.readJson(capture.lastCaptureDirectory + "/metadata.json")
            compare(meta.tick, 1)
            compare(meta.tickText, "1")
            fuzzyCompare(meta.elapsedSeconds, stillViewerWorld.elapsedSeconds, 1e-9)
            verify(meta.elapsedSeconds > 0)
            compare(viewerTest.differingPixels(initial + "/clean.png",
                capture.lastCaptureDirectory + "/clean.png", 0, 0, view.width, view.height), 0)
        }
    }
}
