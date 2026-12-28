import QtQuick
import QtTest
import "../../runtime/viewer"

// Single-window simulation counters overlay (#62).
//
// The optional overlay is toggled with C, is named in the shortcut legend,
// and shows the Cycle phase, Star count, Galaxy count and remaining Cosmic
// dust of the published Frame. Values match a known seeded Frame, update
// during playback, refresh on a single step, and hold while paused.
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
    }

    TestCase {
        id: testCase
        name: "SingleWindowCounters"
        when: windowShown

        function restartRun(seed) {
            if (viewerWorld.seed === seed)
                viewerWorld.setSeed(seed + 1)
            viewerWorld.setSeed(seed)
            viewerWorld.speed = 1.0
            compare(viewerWorld.paused, true)
            compare(viewerWorld.tick, 0)
        }

        function init() {
            view.width = 640
            view.height = 480
            view.zoom = 1.0
            view.centerX = 960
            view.centerY = 540
            view.resetView(false)
        }

        function test_01_overlay_starts_hidden_and_c_toggles_it() {
            var overlay = findChild(view, "simulationCounters")
            verify(overlay !== null, "counters overlay exists")
            compare(overlay.visible, false)

            // Compact shortcut legend names the counters control.
            var legendText = findChild(view, "shortcutLegendText")
            verify(legendText !== null)
            verify(legendText.text.indexOf("C counters") >= 0,
                   "legend shows the counters shortcut")

            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            keyClick(Qt.Key_C)
            compare(overlay.visible, true)
            compare(view.countersVisible, true)
            keyClick(Qt.Key_C)
            compare(overlay.visible, false)
            compare(view.countersVisible, false)
        }

        function test_02_overlay_matches_known_seeded_frame() {
            restartRun(24301)
            view.countersVisible = true
            var overlay = findChild(view, "simulationCounters")
            verify(overlay !== null)
            compare(overlay.visible, true)

            var phase = findChild(view, "counterCyclePhase")
            var stars = findChild(view, "counterStarCount")
            var galaxies = findChild(view, "counterGalaxyCount")
            var dust = findChild(view, "counterCosmicDust")
            verify(phase !== null && stars !== null && galaxies !== null && dust !== null)
            compare(phase.text, "Cycle phase: dust-filled")
            compare(stars.text, "Stars: 35")
            compare(galaxies.text, "Galaxies: 5")
            compare(dust.text, "Cosmic dust left: 1037.0")
        }

        function test_03_playback_updates_values_and_pause_holds_them() {
            restartRun(24301)
            view.countersVisible = true
            var overlay = findChild(view, "simulationCounters")
            var stars = findChild(view, "counterStarCount")
            var dust = findChild(view, "counterCosmicDust")
            compare(stars.text, "Stars: 35")
            compare(dust.text, "Cosmic dust left: 1037.0")

            // The first star forms at tick 9639; run through it at 60x.
            viewerWorld.speed = 60.0
            verify(viewerWorld.runToTick(9700))
            tryVerify(function() {
                return viewerWorld.tick === 9700 && viewerWorld.paused
            }, 5000)
            compare(stars.text, "Stars: 33")
            compare(dust.text, "Cosmic dust left: 980.7")
            compare(findChild(view, "counterCyclePhase").text,
                    "Cycle phase: dust-filled")
            compare(findChild(view, "counterGalaxyCount").text, "Galaxies: 5")

            // Paused: the overlay and World hold the same values.
            wait(150)
            compare(viewerWorld.tick, 9700)
            compare(overlay.visible, true)
            compare(stars.text, "Stars: 33")
            compare(dust.text, "Cosmic dust left: 980.7")
        }

        function test_04_single_step_refreshes_values() {
            restartRun(24301)
            view.countersVisible = true
            var stars = findChild(view, "counterStarCount")
            var dust = findChild(view, "counterCosmicDust")
            viewerWorld.speed = 60.0
            verify(viewerWorld.runToTick(9638))
            tryVerify(function() {
                return viewerWorld.tick === 9638 && viewerWorld.paused
            }, 5000)
            compare(stars.text, "Stars: 32")
            compare(dust.text, "Cosmic dust left: 1030.9")

            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            keyClick(Qt.Key_Period)
            compare(viewerWorld.tick, 9639)
            compare(viewerWorld.paused, true)
            compare(stars.text, "Stars: 33")
            compare(dust.text, "Cosmic dust left: 980.9")
        }
    }
}
