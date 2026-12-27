import QtQuick
import QtTest
import "../../runtime/viewer"

// Single-window exact seeking and repeatable Bookmark recall (#58) through
// the real ViewerWorld engine and the SingleWindowView hotkeys/legend/panel.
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
        name: "SingleWindowSeekBookmark"
        when: windowShown

        property int nextSeed: 5800

        function init() {
            if (viewerWorld.seeking)
                viewerWorld.cancelSeek()
            if (view.seekEntryOpen)
                view.closeSeekEntry()
            if (view.seedEntryOpen)
                view.closeSeedEntry()
            viewerWorld.setSeed(nextSeed++)
            viewerWorld.speed = 1.0
            view.width = 640
            view.height = 480
            view.resetView(false)
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
        }

        function waitForSeek(timeout) {
            tryVerify(function() { return !viewerWorld.seeking }, timeout || 120000)
        }

        function test_01_seek_entry_accepts_exact_tick() {
            keyClick(Qt.Key_G)
            verify(view.seekEntryOpen, "G opens seek entry")
            var input = findChild(view, "seekEntryInput")
            verify(input !== null, "seek entry field exists")
            compare(input.text, "0")
            input.text = "1200"
            keyClick(Qt.Key_Return)
            verify(!view.seekEntryOpen, "Enter closes seek entry")
            waitForSeek()
            compare(viewerWorld.tick, 1200)
            compare(viewerWorld.paused, true)
            verify(viewerWorld.objects.length > 0)
        }

        function test_02_seek_entry_accepts_elapsed_seconds_and_rejects_bad_text() {
            keyClick(Qt.Key_G)
            var input = findChild(view, "seekEntryInput")
            input.text = "2.5s"
            keyClick(Qt.Key_Return)
            waitForSeek()
            compare(viewerWorld.tick, 300)
            compare(viewerWorld.paused, true)

            view.forceActiveFocus()
            keyClick(Qt.Key_G)
            input.text = "not-a-time"
            keyClick(Qt.Key_Return)
            verify(view.seekEntryOpen, "invalid seek keeps entry open")
            verify(view.seekEntryError.length > 0, "invalid seek shows an error")
            compare(viewerWorld.tick, 300)
            keyClick(Qt.Key_Escape)
            verify(!view.seekEntryOpen, "Escape closes seek entry")
            compare(viewerWorld.tick, 300)
        }

        function test_03_progress_panel_and_cancel_restore_previous_frame() {
            viewerWorld.stepOnce()
            compare(viewerWorld.tick, 1)
            var previousObjects = viewerWorld.objects

            keyClick(Qt.Key_G)
            var input = findChild(view, "seekEntryInput")
            input.text = "300000"
            keyClick(Qt.Key_Return)
            verify(viewerWorld.seeking, "long seek starts")
            tryVerify(function() {
                return viewerWorld.seeking
                    && viewerWorld.seekProgress > 0
                    && viewerWorld.seekProgress < 1
            }, 5000, "seek reports intermediate progress")

            var panel = findChild(view, "seekProgressPanel")
            verify(panel !== null, "progress panel exists")
            verify(panel.visible, "progress panel is visible during a seek")
            var progressText = findChild(view, "seekProgressText")
            verify(progressText !== null)
            verify(progressText.text.indexOf("%") >= 0, "progress shows a percentage")
            compare(viewerWorld.tick, 1)
            compare(viewerWorld.objects, previousObjects)

            var cancel = findChild(view, "seekCancelButton")
            verify(cancel !== null)
            mouseClick(cancel, cancel.width / 2, cancel.height / 2)
            tryVerify(function() { return !viewerWorld.seeking }, 1000)
            compare(viewerWorld.tick, 1)
            compare(viewerWorld.paused, true)
            compare(viewerWorld.objects, previousObjects)
            verify(!panel.visible, "progress panel hides after cancel")

            // Escape also cancels a long seek.
            keyClick(Qt.Key_G)
            input.text = "300000"
            keyClick(Qt.Key_Return)
            tryVerify(function() {
                return viewerWorld.seeking && viewerWorld.seekProgress > 0
            }, 5000)
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return !viewerWorld.seeking }, 1000)
            compare(viewerWorld.tick, 1)
            compare(viewerWorld.objects, previousObjects)
        }

        function test_04_bookmark_hotkeys_recall_repeatedly_preserve_framing() {
            view.forceActiveFocus()
            keyClick(Qt.Key_G)
            var input = findChild(view, "seekEntryInput")
            input.text = "40"
            keyClick(Qt.Key_Return)
            waitForSeek()
            compare(viewerWorld.tick, 40)
            var bookmarkedObjects = viewerWorld.objects

            keyClick(Qt.Key_B)
            verify(viewerWorld.bookmarkSet, "B saves a Bookmark")
            compare(viewerWorld.bookmarkTick, 40)
            var legend = findChild(view, "shortcutLegendText")
            verify(legend.text.indexOf("Bookmark") >= 0, "legend shows bookmark status")
            verify(legend.text.indexOf("40") >= 0, "legend shows the bookmarked tick")
            verify(legend.text.indexOf("B bookmark") >= 0, "legend shows save shortcut")
            verify(legend.text.indexOf("Shift+B recall") >= 0, "legend shows recall shortcut")

            // Advance and reframe the View.
            view.forceActiveFocus()
            keyClick(Qt.Key_G)
            input.text = "200"
            keyClick(Qt.Key_Return)
            waitForSeek()
            compare(viewerWorld.tick, 200)
            view.zoomAt(100, 120, 1.5)
            view.panBy(35, -20)
            var zoomAfterReframe = view.zoom
            var centerXAfterReframe = view.centerX
            var centerYAfterReframe = view.centerY

            keyClick(Qt.Key_B, Qt.ShiftModifier)
            waitForSeek()
            compare(viewerWorld.tick, 40)
            compare(viewerWorld.paused, true)
            compare(viewerWorld.objects, bookmarkedObjects)
            fuzzyCompare(view.zoom, zoomAfterReframe, 1e-9)
            fuzzyCompare(view.centerX, centerXAfterReframe, 1e-9)
            fuzzyCompare(view.centerY, centerYAfterReframe, 1e-9)

            // Recall repeatedly: same exact paused Frame and framing.
            keyClick(Qt.Key_B, Qt.ShiftModifier)
            verify(!viewerWorld.seeking)
            compare(viewerWorld.tick, 40)
            compare(viewerWorld.paused, true)
            compare(viewerWorld.objects, bookmarkedObjects)
            fuzzyCompare(view.zoom, zoomAfterReframe, 1e-9)
            fuzzyCompare(view.centerX, centerXAfterReframe, 1e-9)
            fuzzyCompare(view.centerY, centerYAfterReframe, 1e-9)

            // Save/replace at a new displayed tick.
            keyClick(Qt.Key_G)
            input.text = "80"
            keyClick(Qt.Key_Return)
            waitForSeek()
            compare(viewerWorld.tick, 80)
            keyClick(Qt.Key_B)
            compare(viewerWorld.bookmarkTick, 80)
            verify(legend.text.indexOf("80") >= 0)
            view.panBy(-15, 10)
            var zoomBeforeReplaceRecall = view.zoom
            var centerXBeforeReplaceRecall = view.centerX
            var centerYBeforeReplaceRecall = view.centerY
            keyClick(Qt.Key_G)
            input.text = "140"
            keyClick(Qt.Key_Return)
            waitForSeek()
            compare(viewerWorld.tick, 140)
            keyClick(Qt.Key_B, Qt.ShiftModifier)
            waitForSeek()
            compare(viewerWorld.tick, 80)
            compare(viewerWorld.paused, true)
            fuzzyCompare(view.zoom, zoomBeforeReplaceRecall, 1e-9)
            fuzzyCompare(view.centerX, centerXBeforeReplaceRecall, 1e-9)
            fuzzyCompare(view.centerY, centerYBeforeReplaceRecall, 1e-9)
        }

        function test_05_empty_recall_and_new_run_clear_bookmark() {
            viewerWorld.stepOnce()
            viewerWorld.stepOnce()
            compare(viewerWorld.tick, 2)
            var before = viewerWorld.objects
            keyClick(Qt.Key_B, Qt.ShiftModifier)
            verify(!viewerWorld.seeking)
            compare(viewerWorld.tick, 2)
            compare(viewerWorld.paused, true)
            compare(viewerWorld.objects, before)

            keyClick(Qt.Key_B)
            verify(viewerWorld.bookmarkSet)
            var legend = findChild(view, "shortcutLegendText")
            verify(legend.text.indexOf("not set") < 0)

            // A new run through seed entry clears the Bookmark.
            keyClick(Qt.Key_S)
            verify(view.seedEntryOpen)
            var seedInput = findChild(view, "seedEntryInput")
            seedInput.text = "9911"
            keyClick(Qt.Key_Return)
            tryVerify(function() { return !view.seedEntryOpen }, 500)
            compare(viewerWorld.tick, 0)
            verify(!viewerWorld.bookmarkSet, "new run clears the Bookmark")
            verify(legend.text.indexOf("Bookmark: not set") >= 0,
                   "legend shows an empty Bookmark after a new run")
            keyClick(Qt.Key_B, Qt.ShiftModifier)
            verify(!viewerWorld.seeking)
            compare(viewerWorld.tick, 0)
            compare(viewerWorld.paused, true)
        }

        function test_06_legend_names_seek_and_cancel_controls() {
            var legend = findChild(view, "shortcutLegendText")
            verify(legend.text.indexOf("G seek") >= 0, "legend shows seek shortcut")
            verify(legend.text.indexOf("Esc") >= 0, "legend shows cancellation")
            verify(legend.text.indexOf("Bookmark: not set") >= 0,
                   "legend shows whether a Bookmark is set")
        }

        function test_07_bookmark_recall_preserves_framing_while_following() {
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)

            var star = null
            for (var i = 0; i < viewerWorld.objects.length; ++i) {
                if (viewerWorld.objects[i].kind === "star") {
                    star = viewerWorld.objects[i]
                    break
                }
            }
            verify(star !== null, "tick zero has a Star to follow")
            var inspector = findChild(view, "objectInspector")
            verify(inspector !== null)
            if (!inspector.open)
                keyClick(Qt.Key_I)
            tryVerify(function() { return inspector.open === true }, 500)

            view.zoom = 1.25
            view.centerX = star.x
            view.centerY = star.y
            mouseClick(view, view.width / 2, view.height / 2, Qt.LeftButton)
            tryVerify(function() {
                return viewerWorld.objectInspector.hasSelection === true
            }, 500)
            view.forceActiveFocus()
            keyClick(Qt.Key_F)
            tryVerify(function() {
                return viewerWorld.objectInspector.following === true
            }, 500, "F enables follow")

            keyClick(Qt.Key_B)
            verify(viewerWorld.bookmarkSet)
            compare(viewerWorld.bookmarkTick, viewerWorld.tick)

            // Seek away while follow is active, then reframe the View manually.
            keyClick(Qt.Key_G)
            var input = findChild(view, "seekEntryInput")
            input.text = "40"
            keyClick(Qt.Key_Return)
            waitForSeek()
            compare(viewerWorld.tick, 40)
            verify(viewerWorld.objectInspector.following === true,
                   "follow remains active after a normal seek")

            view.zoom = 1.5
            view.centerX = 200.25
            view.centerY = 300.5
            var wantedX = view.centerX
            var wantedY = view.centerY
            var wantedZoom = view.zoom

            keyClick(Qt.Key_B, Qt.ShiftModifier)
            waitForSeek()
            compare(viewerWorld.tick, viewerWorld.bookmarkTick)
            compare(viewerWorld.paused, true)
            verify(viewerWorld.objectInspector.following === true,
                   "Bookmark recall leaves follow active")
            fuzzyCompare(view.centerX, wantedX, 1e-9,
                         "recall preserves centerX even while following")
            fuzzyCompare(view.centerY, wantedY, 1e-9,
                         "recall preserves centerY even while following")
            fuzzyCompare(view.zoom, wantedZoom, 1e-9,
                         "recall preserves zoom even while following")

            // Normal follow resumes on the next published Frame.
            verify(viewerWorld.stepOnce())
            tryVerify(function() {
                return Math.abs(view.centerX
                                - viewerWorld.objectInspector.details.x) < 1e-9
                    && Math.abs(view.centerY
                                - viewerWorld.objectInspector.details.y) < 1e-9
            }, 500, "follow resumes after the recall settles")
            fuzzyCompare(view.zoom, wantedZoom, 1e-9)
            if (inspector.open)
                keyClick(Qt.Key_I)
            tryVerify(function() { return !inspector.open }, 500)
        }
    }
}
