import QtQuick
import QtTest

// Dev viewer smoke test (see runtime/viewer/README.md). viewer.qml is pure
// QML over the shipped components' directory import, resolved from the SOURCE
// tree — no Plasma, no build-tree package mirror, no C++ engine. With
// world:null the viewer must stay on its placeholder path: zero outputs, no
// ComposedRenderer instantiated at the root. VirtualOutput must still host
// the shipped view module (components/WorldView.qml — renderer present but
// invisible, the deliberate no-fallback rule) AND its
// gesture layer must actually emit: a structural-only smoke test once shipped
// a broken MouseArea that threw on every mouse move (lastX undeclared), which
// killed all dragging in the real viewer without any test noticing. The
// gesture test below synthesizes press/move/release and asserts the
// grab-anchored drag contract end to end.
Item {
    id: root

    width: 400
    height: 400

    TestCase {
        name: "ViewerRootLoads"
        when: windowShown

        function test_viewer_root_loads_placeholder() {
            var component = Qt.createComponent("../../runtime/viewer/viewer.qml")
            if (component.status === Component.Error)
                console.log(component.errorString())
            compare(component.status, Component.Ready)

            var win = component.createObject(null, { width: 800, height: 600 })
            verify(win !== null)
            // No engine in this test: the context-property guard must yield null.
            compare(win.world, null)
            compare(win.outputs.length, 0)
            // The arrangement starts empty in smoke mode: no VirtualOutput exists.
            verify(win.selected === null)
            compare(win.selectedId, "")

            win.destroy()
        }

        function test_virtual_output_composes_placeholder() {
            var component = Qt.createComponent("../../runtime/viewer/VirtualOutput.qml")
            if (component.status === Component.Error)
                console.log(component.errorString())
            compare(component.status, Component.Ready)

            var item = component.createObject(root, {
                x: 0, y: 0, width: 320, height: 240,
                outputId: "V1",
                viewX: 0, viewY: 0,
                world: null
            })
            verify(item !== null)

            var view = findChild(item, "worldView")
            verify(view !== null, "VirtualOutput hosts WorldView")
            var scene = findChild(view, "composedRenderer")
            verify(scene !== null, "WorldView instantiated ComposedRenderer")
            // world:null -> placeholder path; never a World-origin fallback.
            verify(!scene.visible)
            verify(item.ready === false)
            verify(!view.ready)

            // The output is a host only. It owns no painter and no refresh
            // wiring: apart from the view, none of its items repaints.
            for (var i = 0; i < item.children.length; ++i) {
                var child = item.children[i]
                if (child === view)
                    continue
                verify(child.requestPaint === undefined && child.refresh === undefined,
                       "VirtualOutput item '" + child.objectName + "' owns no repaint")
            }
            verify(item.refreshView === undefined, "VirtualOutput owns no refresh wiring")

            item.destroy()
        }

        function findGesture(item) {
            for (var i = 0; i < item.children.length; ++i)
                if (item.children[i].objectName === "gesture")
                    return item.children[i]
            return null
        }

        // The grab-anchored drag contract: press at (100, 50) on a tile whose
        // World origin is (0, 0); a move to (140, 80) must request the tile
        // origin (40, 30) — cursor displacement added to the press-time
        // origin, independent of snapping — and release must drop exactly
        // once. Middle-drag must pan with raw deltas and never drop.
        function test_gesture_signals() {
            var component = Qt.createComponent("../../runtime/viewer/VirtualOutput.qml")
            compare(component.status, Component.Ready)

            var item = component.createObject(root, {
                x: 0, y: 0, width: 400, height: 300,
                outputId: "V1",
                viewX: 0, viewY: 0,
                world: null
            })
            verify(item !== null)
            var gesture = findGesture(item)
            verify(gesture !== null, "gesture MouseArea present")

            var dragX = NaN, dragY = NaN, dragCount = 0, dropCount = 0
            var panDx = NaN, panDy = NaN
            item.onDragRequested.connect(function(ax, ay) { dragX = ax; dragY = ay; ++dragCount })
            item.onDropRequested.connect(function() { ++dropCount })
            item.onPanRequested.connect(function(dx, dy) { panDx = dx; panDy = dy })

            // --- left drag ---
            mousePress(item, 100, 50, Qt.LeftButton)
            verify(item.dragging === true)
            mouseMove(item, 140, 80)
            compare(dragCount, 1)
            compare(dragX, 40)  // 0 + (140 - 100)
            compare(dragY, 30)  // 0 + (80 - 50)
            mouseMove(item, 160, 80)
            compare(dragCount, 2)
            compare(dragX, 60)  // still anchored to the press origin

            mouseRelease(item, 160, 80, Qt.LeftButton)
            compare(dropCount, 1)
            verify(item.dragging === false)

            // --- middle-drag pan ---
            mousePress(item, 200, 100, Qt.MiddleButton)
            verify(item.dragging === false) // middle never moves the tile
            mouseMove(item, 215, 112)
            compare(panDx, 15)
            compare(panDy, 12)
            mouseRelease(item, 215, 112, Qt.MiddleButton)
            compare(dropCount, 1) // middle release must NOT drop
            compare(dragCount, 2) // ...nor move

            item.destroy()
        }

        function test_gesture_cancel_suppresses_drop_data() {
            return [{tag: "right"}, {tag: "escape"}, {tag: "lost grab"}]
        }

        function test_gesture_cancel_suppresses_drop(data) {
            var component = Qt.createComponent("../../runtime/viewer/VirtualOutput.qml")
            compare(component.status, Component.Ready)

            var item = component.createObject(root, {
                x: 0, y: 0, width: 400, height: 300,
                outputId: "V1",
                viewX: 0, viewY: 0,
                world: null
            })
            verify(item !== null)
            var dragCount = 0, dropCount = 0, cancelCount = 0
            item.onDragRequested.connect(function() { ++dragCount })
            item.onDropRequested.connect(function() { ++dropCount })
            item.onCanceled.connect(function() { ++cancelCount })

            mousePress(item, 100, 50, Qt.LeftButton)
            verify(item.dragging === true)
            mouseMove(item, 140, 80)
            compare(dragCount, 1)
            compare(cancelCount, 0)

            if (data.tag === "right") {
                mousePress(item, 140, 80, Qt.RightButton)
                mouseRelease(item, 140, 80, Qt.RightButton)
            } else if (data.tag === "escape") {
                keyClick(Qt.Key_Escape)
            } else {
                findGesture(item).canceled()
            }
            compare(cancelCount, 1)
            verify(item.dragging === false)
            mouseMove(item, 160, 80)
            mouseRelease(item, 140, 80, Qt.LeftButton)
            compare(dropCount, 0)
            compare(dragCount, 1)

            item.destroy()
        }
    }
}
