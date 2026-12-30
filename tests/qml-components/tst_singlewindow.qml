import QtQuick
import QtTest
import "../../runtime/viewer"
import "../../runtime/viewer/SingleWindowView.js" as ViewMath
import "../../package/contents/ui/components/ViewProjection.js" as Projection

// Single-window mode (runtime/viewer/README.md, ADR-0007).
//
// The projection and gesture maths are checked directly, then the host is
// driven over the real ViewerWorld engine: it must start centred at 1x on the
// default 1920x1080 World, keep that World running unchanged through resize,
// pan, zoom and right-click reset, and change only the View.
Item {
    id: testRoot
    width: 800
    height: 600

    SingleWindowView {
        id: view
        objectName: "singleWindowViewUnderTest"
        x: 0
        y: 0
        width: 640
        height: 480
        world: viewerWorld
        qualityPin: 0
    }

    TestCase {
        id: testCase
        name: "SingleWindow"
        when: windowShown

        function init() {
            viewerWorld.speed = 1.0
            view.width = 640
            view.height = 480
            view.setCamera(960, 540, 1.0)
            view.resetView(false)
        }

        function test_01_projection_and_zoom_math() {
            fuzzyCompare(ViewMath.speedFactor(120), 1.25, 1e-12)
            fuzzyCompare(ViewMath.speedFactor(-120), 0.8, 1e-12)
            fuzzyCompare(ViewMath.speedFactor(60), Math.sqrt(1.25), 1e-12)
            fuzzyCompare(ViewMath.zoomFactor(120, false, true), 1.01, 1e-12)
            fuzzyCompare(ViewMath.zoomFactor(120, true, false),
                         Math.pow(1.01, 10), 1e-12)
            // Ctrl wins when both modifiers are held.
            fuzzyCompare(ViewMath.zoomFactor(120, true, true),
                         Math.pow(1.01, 10), 1e-12)
            fuzzyCompare(ViewMath.zoomFactor(120, false, false), 1.0, 1e-12)
            fuzzyCompare(ViewMath.zoomFactor(120, false, true),
                         1.01, 1e-12)

            var projection = Projection.centered({ centerX: 960, centerY: 540, zoom: 2 }, 640, 480)
            var point = Projection.worldPoint(projection, 100, 200)
            compare(projection.x, 800)
            compare(projection.y, 420)
            compare(point, Qt.point(850, 520))
        }

        function test_02_starts_centered_1x_with_one_shared_worldview() {
            compare(view.zoom, 1)
            compare(view.centerX, 960)
            compare(view.centerY, 540)
            fuzzyCompare(view.viewX, 640, 1e-9)
            fuzzyCompare(view.viewY, 300, 1e-9)

            var worldView = findChild(view, "worldView")
            verify(worldView !== null, "hosts one shared WorldView")
            verify(worldView.ready, "World is ready")
            verify(worldView.hasView, "the single-window View has a rectangle")
            compare(worldView.width, 640)
            compare(worldView.height, 480)
            compare(worldView.viewZoom, 1)
            fuzzyCompare(worldView.viewX, view.viewX, 1e-9)
            fuzzyCompare(worldView.viewY, view.viewY, 1e-9)
            verify(findChild(view, "outputTile") === null,
                   "no Virtual output UI in single-window mode")
            verify(findChild(view, "arrangementCanvas") === null,
                   "no Arrangement UI in single-window mode")
            compare(viewerWorld.outputs.length, 0)
            compare(viewerWorld.layoutDir, "")
        }

        function test_03_resize_preserves_center_zoom_and_world() {
            view.setCamera(1000, 500, 2.25)
            var captureTick = viewerWorld.tick + 12
            verify(viewerWorld.runToTick(captureTick))
            tryCompare(viewerWorld, "tick", captureTick)
            var objectsBefore = viewerWorld.objects
            verify(objectsBefore.length > 0)
            view.width = 800
            view.height = 600

            compare(view.zoom, 2.25)
            compare(view.centerX, 1000)
            compare(view.centerY, 500)
            fuzzyCompare(view.viewX, 1000 - 800 / (2 * 2.25), 1e-9)
            fuzzyCompare(view.viewY, 500 - 600 / (2 * 2.25), 1e-9)
            var worldView = findChild(view, "worldView")
            compare(worldView.width, 800)
            compare(worldView.height, 600)
            compare(worldView.viewZoom, 2.25)
            // A larger window reveals more World at the same scale.
            verify(800 / view.zoom > 640 / 2.25)

            view.panBy(23, -12)
            view.zoomAt(400, 300, 1.2)
            view.resetView(false)
            // Wait beyond Arrangement's regeneration debounce.
            wait(350)
            compare(viewerWorld.tick, captureTick)
            compare(viewerWorld.objects, objectsBefore)
            verify(viewerWorld.runToTick(captureTick + 12))
            tryCompare(viewerWorld, "tick", captureTick + 12)
            verify(viewerWorld.runToTick(Number.MAX_SAFE_INTEGER))
        }

        function test_04_hotkeys_change_speed_and_clamp() {
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            keyClick(Qt.Key_Plus)
            fuzzyCompare(viewerWorld.speed, 1.25, 1e-9)
            keyClick(Qt.Key_Equal)
            fuzzyCompare(viewerWorld.speed, 1.5625, 1e-9)
            keyClick(Qt.Key_Minus)
            fuzzyCompare(viewerWorld.speed, 1.25, 1e-9)
            keyClick(Qt.Key_Underscore)
            fuzzyCompare(viewerWorld.speed, 1.0, 1e-9)

            viewerWorld.speed = 60
            keyClick(Qt.Key_Plus)
            fuzzyCompare(viewerWorld.speed, 60, 1e-9)
            viewerWorld.speed = 0.25
            keyClick(Qt.Key_Minus)
            fuzzyCompare(viewerWorld.speed, 0.25, 1e-9)
        }

        function test_05_wheel_changes_speed_proportionally() {
            mouseWheel(view, 320, 240, 0, 120, Qt.NoButton, Qt.NoModifier)
            fuzzyCompare(viewerWorld.speed, 1.25, 1e-9)
            // High-resolution delta: half a notch is sqrt(1.25).
            mouseWheel(view, 320, 240, 0, 60, Qt.NoButton, Qt.NoModifier)
            fuzzyCompare(viewerWorld.speed, 1.25 * Math.sqrt(1.25), 1e-9)
            mouseWheel(view, 320, 240, 0, -120, Qt.NoButton, Qt.NoModifier)
            fuzzyCompare(viewerWorld.speed, Math.sqrt(1.25), 1e-9)

            // No horizontal input behaviour.
            var zoomBefore = view.zoom
            var cxBefore = view.centerX
            var speedBefore = viewerWorld.speed
            mouseWheel(view, 320, 240, 120, 0, Qt.NoButton, Qt.NoModifier)
            compare(viewerWorld.speed, speedBefore)
            compare(view.zoom, zoomBefore)
            compare(view.centerX, cxBefore)
        }

        function test_06_shift_ctrl_wheel_zoom_anchor_and_ctrl_wins() {
            var anchorBefore = Projection.worldPoint(view.projection, 100, 150)
            mouseWheel(view, 100, 150, 0, 120, Qt.NoButton, Qt.ShiftModifier)
            fuzzyCompare(view.zoom, 1.01, 1e-9)
            var anchorAfter = Projection.worldPoint(view.projection, 100, 150)
            fuzzyCompare(anchorAfter.x, anchorBefore.x, 1e-6)
            fuzzyCompare(anchorAfter.y, anchorBefore.y, 1e-6)
            fuzzyCompare(viewerWorld.speed, 1.0, 1e-9)

            // High-resolution shift zoom is continuous (quarter notch).
            init()
            mouseWheel(view, 100, 150, 0, 30, Qt.NoButton, Qt.ShiftModifier)
            fuzzyCompare(view.zoom, Math.pow(1.01, 0.25), 1e-9)

            // Ctrl is ten times the Shift rate in log zoom.
            init()
            mouseWheel(view, 100, 150, 0, 120, Qt.NoButton, Qt.ControlModifier)
            fuzzyCompare(view.zoom, Math.pow(1.01, 10), 1e-9)

            // Ctrl wins when both modifiers are held.
            init()
            mouseWheel(view, 100, 150, 0, 120, Qt.NoButton,
                       Qt.ControlModifier | Qt.ShiftModifier)
            fuzzyCompare(view.zoom, Math.pow(1.01, 10), 1e-9)

            // Horizontal input with either zoom modifier does nothing.
            init()
            mouseWheel(view, 100, 150, 120, 0, Qt.NoButton, Qt.ShiftModifier)
            compare(view.zoom, 1)
            mouseWheel(view, 100, 150, 120, 0, Qt.NoButton, Qt.ControlModifier)
            compare(view.zoom, 1)
        }

        function test_07_middle_drag_pans_by_world_units() {
            view.setCamera(960, 540, 2.0)
            mousePress(view, 100, 100, Qt.MiddleButton)
            mouseMove(view, 140, 120)
            mouseRelease(view, 140, 120, Qt.MiddleButton)
            fuzzyCompare(view.centerX, 940, 1e-6)
            fuzzyCompare(view.centerY, 530, 1e-6)
            compare(view.zoom, 2)
        }

        function test_wheel_commits_one_projection_and_clamp_keeps_it() {
            viewerWorld.pause()
            var worldView = findChild(view, "worldView")
            wait(50)
            var tick = viewerWorld.tick
            var repaints = worldView.repaintCount
            var origins = []
            var recordOrigin = function() { origins.push(worldView.viewX) }
            worldView.viewXChanged.connect(recordOrigin)

            mouseWheel(view, 100, 150, 0, 120, Qt.NoButton, Qt.ControlModifier)
            tryCompare(worldView, "repaintCount", repaints + 1)
            worldView.viewXChanged.disconnect(recordOrigin)
            compare(origins.length, 1, "the hosted View receives one anchored origin")
            fuzzyCompare(origins[0] + 100 / worldView.viewZoom, 740, 1e-9)
            fuzzyCompare(worldView.viewY + 150 / worldView.viewZoom, 450, 1e-9)

            mouseWheel(view, 100, 150, 0, 12000, Qt.NoButton, Qt.ControlModifier)
            tryCompare(worldView, "repaintCount", repaints + 2)
            compare(worldView.viewZoom, 4)
            // Let the zoomed scene finish any asynchronous texture loads.
            wait(100)
            repaints = worldView.repaintCount
            mouseWheel(view, 100, 150, 0, 120, Qt.NoButton, Qt.ControlModifier)
            wait(50)
            compare(worldView.repaintCount, repaints)
            compare(viewerWorld.tick, tick)
        }

        function test_08_right_click_animates_to_centered_1x() {
            view.setCamera(1100, 450, 2.5)
            viewerWorld.speed = 3.0
            var windowWidth = view.width
            var windowHeight = view.height
            var tickBefore = viewerWorld.tick

            tryVerify(function() { return view.displayedProjection === view.projection })
            var samples = []
            var worldView = findChild(view, "worldView")
            var recordProjection = function() { samples.push(worldView.committedProjection) }
            worldView.committedProjectionChanged.connect(recordProjection)
            mousePress(view, 200, 150, Qt.RightButton)
            mouseRelease(view, 200, 150, Qt.RightButton)
            tryVerify(function() {
                return !view.animatingReset
                    && Math.abs(view.zoom - 1.0) < 1e-6
                    && Math.abs(view.centerX - 960) < 1e-6
                    && Math.abs(view.centerY - 540) < 1e-6
            }, 1500, "right click animates back to centred 1x")

            tryVerify(function() { return view.displayedProjection === view.projection })
            worldView.committedProjectionChanged.disconnect(recordProjection)
            var intermediate = 0
            for (var projection of samples) {
                var remaining = (projection.zoom - 1) / 1.5
                fuzzyCompare(projection.x + projection.width / (2 * projection.zoom),
                             960 + 140 * remaining, 1e-9)
                fuzzyCompare(projection.y + projection.height / (2 * projection.zoom),
                             540 - 90 * remaining, 1e-9)
                if (remaining > 0 && remaining < 1)
                    ++intermediate
            }
            verify(intermediate > 0, "reset commits intermediate projections along one eased path")

            fuzzyCompare(view.zoom, 1.0, 1e-6)
            fuzzyCompare(view.centerX, 960, 1e-6)
            fuzzyCompare(view.centerY, 540, 1e-6)
            fuzzyCompare(viewerWorld.speed, 3.0, 1e-9)
            compare(view.width, windowWidth)
            compare(view.height, windowHeight)
            verify(viewerWorld.tick > tickBefore,
                   "right-click reset leaves the simulation timeline running")
        }

        function test_10_playback_hotkeys_and_legend() {
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            viewerWorld.setSeed(5150)
            compare(viewerWorld.paused, true)
            compare(viewerWorld.tick, 0)
            compare(viewerWorld.objects.length > 0, true)
            wait(150)
            compare(viewerWorld.tick, 0)

            // Single physics step advances exactly one tick and stays paused.
            keyClick(Qt.Key_Period)
            compare(viewerWorld.tick, 1)
            compare(viewerWorld.paused, true)
            keyClick(Qt.Key_Period)
            compare(viewerWorld.tick, 2)
            wait(120)
            compare(viewerWorld.tick, 2)

            // Space resumes playback; P pauses it; R resumes again.
            keyClick(Qt.Key_Space)
            compare(viewerWorld.paused, false)
            tryVerify(function() { return viewerWorld.tick > 2 }, 1500)
            keyClick(Qt.Key_P)
            compare(viewerWorld.paused, true)
            var heldTick = viewerWorld.tick
            wait(150)
            compare(viewerWorld.tick, heldTick)
            keyClick(Qt.Key_R)
            compare(viewerWorld.paused, false)
            tryVerify(function() { return viewerWorld.tick > heldTick }, 1500)
            keyClick(Qt.Key_Space)
            compare(viewerWorld.paused, true)

            // Compact shortcut legend is visible and names the controls.
            var legend = findChild(view, "shortcutLegend")
            verify(legend !== null, "shortcut legend exists")
            verify(legend.visible, "shortcut legend is visible")
            var legendText = findChild(view, "shortcutLegendText")
            verify(legendText !== null, "shortcut legend has text")
            verify(legendText.text.indexOf("Space") >= 0, "legend shows pause/resume")
            verify(legendText.text.indexOf("step") >= 0, "legend shows single step")
            verify(legendText.text.indexOf("speed") >= 0, "legend shows speed")
            verify(legendText.text.indexOf("S/N seed") >= 0,
                   "legend shows both seed entry shortcuts")
        }

        function test_11_seed_entry_hotkey_applies_exact_seed_paused_at_zero() {
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            viewerWorld.setSeed(777)
            compare(viewerWorld.tick, 0)
            compare(viewerWorld.paused, true)

            // N is the discoverable alias for opening seed entry and starts
            // a fresh paused tick-zero run with the entered exact seed.
            keyClick(Qt.Key_N)
            verify(view.seedEntryOpen, "N opens seed entry")
            var input = findChild(view, "seedEntryInput")
            verify(input !== null, "seed entry field exists")
            verify(input.visible, "seed entry field is visible")
            compare(input.text, "777")

            input.text = "9007199254740993"
            keyClick(Qt.Key_Return)
            tryVerify(function() { return !view.seedEntryOpen }, 500)
            compare(viewerWorld.seedText, "9007199254740993")
            compare(viewerWorld.tick, 0)
            compare(viewerWorld.paused, true)
            compare(viewerWorld.ready, true)
            verify(viewerWorld.objects.length > 0)

            // S still opens the same entry. Applying the current seed leaves
            // the existing run untouched, including its displayed tick.
            verify(viewerWorld.stepOnce())
            compare(viewerWorld.tick, 1)
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            keyClick(Qt.Key_S)
            verify(view.seedEntryOpen, "S still opens seed entry")
            compare(input.text, "9007199254740993")
            keyClick(Qt.Key_Return)
            tryVerify(function() { return !view.seedEntryOpen }, 500)
            compare(viewerWorld.seedText, "9007199254740993")
            compare(viewerWorld.tick, 1)
            compare(viewerWorld.paused, true)

            // S still applies a new seed through the same dialog.
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            keyClick(Qt.Key_S)
            verify(view.seedEntryOpen)
            input.text = "4242"
            keyClick(Qt.Key_Return)
            tryVerify(function() { return !view.seedEntryOpen }, 500)
            compare(viewerWorld.seedText, "4242")
            compare(viewerWorld.tick, 0)
            compare(viewerWorld.paused, true)
            verify(viewerWorld.ready, true)
            verify(viewerWorld.objects.length > 0)

            // Invalid seed text stays in the entry and leaves the run alone.
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            keyClick(Qt.Key_S)
            verify(view.seedEntryOpen)
            input.text = "not-a-seed"
            keyClick(Qt.Key_Return)
            verify(view.seedEntryOpen, "invalid seed keeps entry open")
            verify(view.seedEntryError.length > 0, "invalid seed shows an error")
            compare(viewerWorld.seedText, "4242")
            compare(viewerWorld.tick, 0)
            keyClick(Qt.Key_Escape)
            verify(!view.seedEntryOpen, "Escape closes seed entry")
            compare(viewerWorld.seedText, "4242")
        }

        function test_12_view_changes_preserve_running_world() {
            viewerWorld.setSeed(8080)
            compare(viewerWorld.paused, true)
            viewerWorld.resume()
            tryVerify(function() { return viewerWorld.tick >= 10 }, 2000)
            var seedBefore = viewerWorld.seed
            var tickBefore = viewerWorld.tick
            var zoomBefore = view.zoom
            var centerXBefore = view.centerX
            var centerYBefore = view.centerY
            var widthBefore = view.width

            view.zoomAt(320, 240, 2.0)
            view.panBy(30, -18)
            view.width = 720
            view.height = 540
            verify(Math.abs(view.zoom - zoomBefore) > 1e-6)
            verify(Math.abs(view.centerX - centerXBefore) > 1e-6
                   || Math.abs(view.centerY - centerYBefore) > 1e-6)
            verify(view.width !== widthBefore)

            tryVerify(function() { return viewerWorld.tick > tickBefore }, 2000)
            compare(viewerWorld.seed, seedBefore)
            verify(viewerWorld.tick >= tickBefore,
                   "pan, zoom and resize do not reset the running World")
            compare(viewerWorld.paused, false)
            viewerWorld.pause()
        }

        function test_09_singlewindow_root_loads_without_arrangement_ui() {
            failOnWarning(/Binding loop detected for property "objects"/)
            var component = Qt.createComponent(
                        "../../runtime/viewer/singlewindow.qml")
            if (component.status === Component.Error)
                console.log(component.errorString())
            compare(component.status, Component.Ready)
            var win = component.createObject(null)
            verify(win !== null)
            tryVerify(function() {
                return findChild(win, "singleWindowView") !== null
            }, 1000)
            verify(findChild(win, "worldView") !== null,
                   "singlewindow.qml hosts the shared WorldView")
            verify(findChild(win, "outputTile") === null,
                   "no Virtual output UI")
            verify(findChild(win, "arrangementCanvas") === null,
                   "no Arrangement UI")
            verify(win.width > 0 && win.width <= 1280)
            verify(win.height > 0 && win.height <= 800)
            verify(win.width <= Screen.desktopAvailableWidth,
                   "window fits the work area width")
            verify(win.height <= Screen.desktopAvailableHeight,
                   "window fits the work area height")
            compare(win.title, "Galactic Chaos Viewer")
            win.close()
            win.destroy()
            wait(50)
        }
    }
}
