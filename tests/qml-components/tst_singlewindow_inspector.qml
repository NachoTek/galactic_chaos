import QtQuick
import QtTest
import "../../runtime/viewer"
import "../../runtime/viewer/SingleWindowView.js" as ViewMath

// Single-window object inspector (Forgejo #61).
//
// Drives the real ViewerWorld engine through SingleWindowView: the inspector
// is on demand, a click selects an object, its available details and live
// state track the World as it advances, and follow moves only the View while
// preserving zoom. A fake inspector state covers the disappearance panel and
// camera release path; the C++ inspector test covers real disappearance and
// Cycle id reuse.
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

    // A minimal host for the standalone disappearance/follow-release case.
    Item {
        id: fakeHost
        width: 400
        height: 300
        property real zoom: 2.0
        property real centerX: 0
        property real centerY: 0
        property real viewX: centerX - width / (2 * zoom)
        property real viewY: centerY - height / (2 * zoom)
        property bool seedEntryOpen: false
        property int resetStops: 0
        function stopResetAnimation() { resetStops += 1 }
    }

    QtObject {
        id: fakeInspector
        property bool hasSelection: false
        property string id: ""
        property string kind: ""
        property var details: ({})
        property bool gone: false
        property bool following: false
    }

    QtObject {
        id: fakeWorld
        property var objectInspector: fakeInspector
        signal inspectorChanged()
        function clearInspectedObject() {}
        function toggleObjectFollow() {}
        function selectObjectAt(x, y, tolerance) { return false }
    }

    TestCase {
        id: testCase
        name: "SingleWindowObjectInspector"
        when: windowShown

        function init() {
            viewerWorld.speed = 1.0
            viewerWorld.setSeed(24301)
            view.width = 640
            view.height = 480
            view.zoom = 1.0
            view.centerX = 960
            view.centerY = 540
            view.resetView(false)
            if (viewerWorld.objectInspector.hasSelection)
                viewerWorld.clearInspectedObject()
            var inspector = findChild(view, "objectInspector")
            verify(inspector !== null, "SingleWindowView hosts the inspector")
            if (inspector.open)
                inspector.close()
        }

        function visibleStar() {
            for (var i = 0; i < viewerWorld.objects.length; ++i) {
                var object = viewerWorld.objects[i]
                if (object.kind === "star")
                    return object
            }
            return null
        }

        function findObjectById(id) {
            for (var i = 0; i < viewerWorld.objects.length; ++i) {
                if (viewerWorld.objects[i].id === id)
                    return viewerWorld.objects[i]
            }
            return null
        }

        function openInspector() {
            view.forceActiveFocus()
            tryVerify(function() { return view.activeFocus }, 500)
            keyClick(Qt.Key_I)
            tryVerify(function() { return findChild(view, "objectInspectorPanel").visible }, 500,
                      "I opens the object inspector")
        }

        function selectStarByClick() {
            var star = visibleStar()
            verify(star !== null, "World has a Star to inspect")
            view.stopResetAnimation()
            view.zoom = 1.0
            view.centerX = star.x
            view.centerY = star.y
            mouseClick(view, view.width / 2, view.height / 2, Qt.LeftButton)
            tryVerify(function() {
                return viewerWorld.objectInspector.hasSelection === true
            }, 500, "click selects the Star")
            return star
        }

        function test_01_inspector_is_on_demand() {
            var panel = findChild(view, "objectInspectorPanel")
            verify(panel !== null, "inspector panel exists")
            verify(!panel.visible, "inspector starts hidden")
            compare(viewerWorld.objectInspector.hasSelection, false)
            compare(viewerWorld.objectInspector.following, false)

            openInspector()
            var hint = findChild(view, "objectInspectorHint")
            verify(hint !== null && hint.text.indexOf("Click") >= 0,
                   "empty inspector shows the selection hint")

            view.forceActiveFocus()
            keyClick(Qt.Key_I)
            tryVerify(function() { return !panel.visible }, 500,
                      "I closes the object inspector")
        }

        function test_02_click_selects_and_tracks_available_state() {
            openInspector()
            var star = selectStarByClick()
            var state = viewerWorld.objectInspector
            compare(state.id, star.id)
            compare(state.kind, "star")
            verify(state.details.x !== undefined && state.details.y !== undefined)
            verify(state.details.hasVelocity === true)
            verify(state.details.vx !== undefined && state.details.vy !== undefined)
            verify(state.details.hasMass === true)
            verify(state.details.mass > 0)

            var identity = findChild(view, "objectInspectorIdentity")
            verify(identity.text.indexOf(star.id) >= 0, "panel names the selected object")
            verify(identity.text.indexOf("star") >= 0, "panel names the object kind")
            var position = findChild(view, "objectInspectorPosition")
            verify(position.text.indexOf("Position") >= 0, "panel shows position")
            var velocity = findChild(view, "objectInspectorVelocity")
            verify(velocity.visible, "panel shows available velocity")
            var mass = findChild(view, "objectInspectorMass")
            verify(mass.visible, "panel shows available mass")
            var details = findChild(view, "objectInspectorState")
            verify(details.text.indexOf("Age") >= 0, "panel shows relevant Star state")

            var beforeX = state.details.x
            var beforeY = state.details.y
            var positionTextBefore = findChild(view, "objectInspectorPosition").text
            viewerWorld.stepOnce()
            tryVerify(function() {
                var current = viewerWorld.objectInspector.details
                return current.x !== beforeX || current.y !== beforeY
            }, 500, "inspector tracks the Star while the World advances")

            var moved = viewerWorld.objectInspector
            var rendered = findObjectById(star.id)
            verify(rendered !== null, "selected Star is still in the published Frame")
            fuzzyCompare(moved.details.x, rendered.x, 1e-9)
            fuzzyCompare(moved.details.y, rendered.y, 1e-9)
            verify(findChild(view, "objectInspectorPosition").text !== positionTextBefore,
                   "panel position text updates with the tracked state")
        }

        function test_03_follow_tracks_object_and_preserves_zoom() {
            openInspector()
            var star = selectStarByClick()
            var zoom = 1.5
            view.zoom = zoom
            view.centerX = 240
            view.centerY = 180
            view.forceActiveFocus()
            keyClick(Qt.Key_F)
            tryVerify(function() { return viewerWorld.objectInspector.following === true }, 500,
                      "F enables camera follow")
            compare(view.zoom, zoom)
            fuzzyCompare(view.centerX, viewerWorld.objectInspector.details.x, 1e-9)
            fuzzyCompare(view.centerY, viewerWorld.objectInspector.details.y, 1e-9)

            viewerWorld.stepOnce()
            tryVerify(function() {
                return Math.abs(view.centerX - viewerWorld.objectInspector.details.x) < 1e-9
                    && Math.abs(view.centerY - viewerWorld.objectInspector.details.y) < 1e-9
            }, 500, "camera follows the moving Star")
            compare(view.zoom, zoom)
            compare(viewerWorld.objectInspector.id, star.id)

            view.forceActiveFocus()
            keyClick(Qt.Key_F)
            tryVerify(function() { return viewerWorld.objectInspector.following === false }, 500,
                      "F releases camera follow")
            var heldX = view.centerX
            var heldY = view.centerY
            viewerWorld.stepOnce()
            wait(50)
            fuzzyCompare(view.centerX, heldX, 1e-9)
            fuzzyCompare(view.centerY, heldY, 1e-9)
        }

        function test_04_new_run_clears_selection_and_follow() {
            openInspector()
            selectStarByClick()
            view.forceActiveFocus()
            keyClick(Qt.Key_F)
            tryVerify(function() { return viewerWorld.objectInspector.following === true }, 500)

            viewerWorld.setSeed(5150)
            tryVerify(function() {
                return viewerWorld.objectInspector.hasSelection === false
                    && viewerWorld.objectInspector.following === false
            }, 500, "a new run clears the inspector")
            verify(findChild(view, "objectInspectorHint").visible,
                   "empty inspector returns to the selection hint")
        }

        function test_05_gone_details_remain_and_follow_stays_released() {
            var component = Qt.createComponent("../../runtime/viewer/ObjectInspector.qml")
            if (component.status === Component.Error)
                console.log(component.errorString())
            compare(component.status, Component.Ready)

            fakeInspector.hasSelection = true
            fakeInspector.id = "42"
            fakeInspector.kind = "star"
            fakeInspector.details = {
                id: "42", kind: "star", x: 100, y: 200,
                hasVelocity: true, vx: 3, vy: 4, speed: 5,
                hasMass: true, mass: 2.5,
                age: 12, lifeExpectancy: 900, massive: true
            }
            fakeInspector.gone = false
            fakeInspector.following = true
            fakeHost.centerX = 0
            fakeHost.centerY = 0

            var overlay = component.createObject(testRoot, {
                width: testRoot.width,
                height: testRoot.height,
                world: fakeWorld,
                viewHost: fakeHost,
                open: true,
                keyboardEnabled: false
            })
            verify(overlay !== null)
            tryVerify(function() { return findChild(overlay, "objectInspectorPanel") !== null }, 500)
            var panel = findChild(overlay, "objectInspectorPanel")
            verify(panel.visible)
            fakeWorld.inspectorChanged()
            fuzzyCompare(fakeHost.centerX, 100, 1e-9)
            fuzzyCompare(fakeHost.centerY, 200, 1e-9)

            // Advance while alive: follow keeps centering.
            fakeInspector.details = {
                id: "42", kind: "star", x: 120, y: 210,
                hasVelocity: true, vx: 3, vy: 4, speed: 5,
                hasMass: true, mass: 2.5,
                age: 13, lifeExpectancy: 900, massive: true
            }
            fakeWorld.inspectorChanged()
            fuzzyCompare(fakeHost.centerX, 120, 1e-9)
            fuzzyCompare(fakeHost.centerY, 210, 1e-9)

            // The object disappears: last details stay, status is Gone, and
            // follow is released. A later reused id must not move the camera.
            var lastDetails = fakeInspector.details
            fakeInspector.gone = true
            fakeInspector.following = false
            fakeWorld.inspectorChanged()
            var status = findChild(overlay, "objectInspectorStatus")
            verify(status.text.indexOf("Gone") >= 0, "gone object is marked Gone")
            var identity = findChild(overlay, "objectInspectorIdentity")
            verify(identity.text.indexOf("42") >= 0, "last known identity remains visible")
            var position = findChild(overlay, "objectInspectorPosition")
            verify(position.text.indexOf("120") >= 0 && position.text.indexOf("210") >= 0,
                   "last known position remains visible")
            verify(lastDetails.x === 120)

            var heldX = fakeHost.centerX
            var heldY = fakeHost.centerY
            fakeInspector.details = {
                id: "42", kind: "star", x: 700, y: 800,
                hasVelocity: true, vx: 0, vy: 0, speed: 0,
                hasMass: true, mass: 2.5
            }
            fakeWorld.inspectorChanged()
            fuzzyCompare(fakeHost.centerX, heldX, 1e-9)
            fuzzyCompare(fakeHost.centerY, heldY, 1e-9)
            compare(fakeInspector.following, false)

            overlay.destroy()
        }
    }
}
