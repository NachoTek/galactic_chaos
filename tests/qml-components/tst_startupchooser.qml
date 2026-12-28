import QtQuick
import QtTest

// Viewer startup mode chooser (runtime/viewer/README.md).
//
// No mode is implied without an explicit Single-window flag or Arrangement
// layout, so the Viewer opens this chooser. It defaults to Survey/24301/1200,
// prefills supplied options and emits the selected mode and run settings.
Item {
    id: root
    width: 640
    height: 480

    TestCase {
        id: testCase
        name: "StartupChooser"
        when: windowShown

        function makeChooser(options) {
            var component = Qt.createComponent("../../runtime/viewer/chooser.qml")
            if (component.status === Component.Error)
                console.log(component.errorString())
            compare(component.status, Component.Ready)
            var props = {}
            if (options !== undefined)
                props.initialOptions = options
            var win = component.createObject(null, props)
            verify(win !== null)
            return win
        }

        function closeChooser(win) {
            win.close()
            win.destroy()
            wait(30)
        }

        function test_01_chooser_defaults() {
            var win = makeChooser()
            tryVerify(function() { return findChild(win, "chooserStartButton") !== null }, 1000)
            compare(win.selectedMode, "arrangement")
            compare(win.selectedScene, "survey")
            compare(win.seedText, "24301")
            compare(win.densityText, "1200")
            compare(win.quality, 0)
            compare(findChild(win, "chooserSeedInput").text, "24301")
            compare(findChild(win, "chooserDensityInput").text, "1200")
            closeChooser(win)
        }

        function test_02_chooser_prefills_supplied_settings() {
            var win = makeChooser({
                mode: "single-window",
                seed: "9007199254740993",
                scene: "survey",
                density: "12",
                quality: 1
            })
            tryVerify(function() { return findChild(win, "chooserStartButton") !== null }, 1000)
            compare(win.selectedMode, "single-window")
            compare(win.selectedScene, "survey")
            compare(win.seedText, "9007199254740993")
            compare(win.densityText, "12")
            compare(win.quality, 1)
            compare(findChild(win, "chooserSeedInput").text, "9007199254740993")
            compare(findChild(win, "chooserDensityInput").text, "12")
            closeChooser(win)
        }

        function test_03_default_start_launches_arrangement_with_survey() {
            var win = makeChooser()
            tryVerify(function() { return findChild(win, "chooserStartButton") !== null }, 1000)
            var captured = null
            win.launchRequested.connect(function(mode, seed, scene, density, quality) {
                captured = { mode: mode, seed: seed, scene: scene,
                             density: density, quality: quality }
            })
            var start = findChild(win, "chooserStartButton")
            mouseClick(start, start.width / 2, start.height / 2)
            tryVerify(function() { return captured !== null }, 500)
            compare(captured.mode, "arrangement")
            compare(captured.seed, "24301")
            compare(captured.scene, "survey")
            compare(captured.density, 1200)
            compare(captured.quality, 0)
            closeChooser(win)
        }

        function test_04_mode_button_selects_single_window_and_retired_scenes_are_gone() {
            var win = makeChooser()
            tryVerify(function() { return findChild(win, "chooserStartButton") !== null }, 1000)
            var single = findChild(win, "chooserModeSingleWindow")
            verify(single !== null)
            mouseClick(single, single.width / 2, single.height / 2)
            compare(win.selectedMode, "single-window")
            // Selecting Single-window keeps Survey as the default scene.
            compare(win.selectedScene, "survey")
            verify(findChild(win, "chooserScene-survey") !== null)
            verify(findChild(win, "chooserScene-passage") === null)
            verify(findChild(win, "chooserScene-merger") === null)
            verify(findChild(win, "chooserScene-starburst") === null)
            verify(findChild(win, "chooserScene-starburst-poor") === null)

            win.seedText = "4242"
            win.densityText = "64"
            var captured = null
            win.launchRequested.connect(function(mode, seed, scene, density, quality) {
                captured = { mode: mode, seed: seed, scene: scene,
                             density: density, quality: quality }
            })
            win.start()
            verify(captured !== null)
            compare(captured.mode, "single-window")
            compare(captured.seed, "4242")
            compare(captured.scene, "survey")
            compare(captured.density, 64)
            compare(captured.quality, 0)
            closeChooser(win)
        }

        function test_05_invalid_settings_do_not_launch() {
            var win = makeChooser()
            tryVerify(function() { return findChild(win, "chooserStartButton") !== null }, 1000)
            var launches = 0
            win.launchRequested.connect(function() { ++launches })

            win.seedText = "not-a-number"
            verify(!win.start())
            verify(win.errorMessage.length > 0)
            compare(launches, 0)

            win.seedText = "18446744073709551616"
            verify(!win.start())
            verify(win.errorMessage.length > 0)
            compare(launches, 0)

            win.seedText = "24301"
            win.densityText = "1201"
            verify(!win.start())
            verify(win.errorMessage.length > 0)
            compare(launches, 0)

            win.densityText = "0"
            win.selectedScene = "passage"
            verify(!win.start())
            verify(win.errorMessage.length > 0)
            compare(launches, 0)

            // Density zero is valid for the survey baseline.
            win.selectedScene = "survey"
            verify(win.start())
            compare(launches, 1)
            verify(win.errorMessage.length === 0)
            closeChooser(win)
        }
    }
}
