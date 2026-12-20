import QtQuick
import QtTest

// Ticket #15 composition smoke test (package root): main.qml — the real
// WallpaperItem the plasma package loads — compiles offscreen and hosts the
// four-layer ComposedRenderer stack through the one view module,
// components/WorldView.qml. The service is absent in this test, so the root
// must stay on its placeholder path and the composition must still exist and
// be ready for live objects.
//
// Host only: the view module's own contract is render-worldview's.
//
// No display is required: qmltestrunner runs with -platform offscreen. The
// fixture-client half of the composition is covered by
// tst_composedrenderer.qml and tst_composition.qml.
TestCase {
    name: "MainRootLoads"
    when: windowShown

    function test_package_root_loads_and_composes() {
        var component = Qt.createComponent("../../package/contents/ui/main.qml")
        if (component.status === Component.Error)
            console.log(component.errorString())
        compare(component.status, Component.Ready)

        var root = component.createObject(null, { width: 320, height: 240 })
        verify(root !== null)

        var view = findChild(root, "worldView")
        verify(view !== null, "main.qml hosts WorldView")
        var scene = findChild(view, "composedRenderer")
        verify(scene !== null, "WorldView instantiated ComposedRenderer")
        // BackgroundLayer, NebulaLayer, CentralMassLayer, StarLayer — each is a
        // layer with a paintCount; FrameMeter/FrameAnimation do not paint.
        var layers = 0
        for (var j = 0; j < scene.children.length; ++j)
            if (scene.children[j].paintCount !== undefined)
                ++layers
        compare(layers, 4)

        // The root is a host only. It owns no painter and no refresh wiring:
        // apart from the view, none of its items repaints anything.
        for (var k = 0; k < root.children.length; ++k) {
            var child = root.children[k]
            if (child === view)
                continue
            verify(child.requestPaint === undefined && child.refresh === undefined,
                   "main.qml item '" + child.objectName + "' owns no repaint")
        }
        verify(root.refreshScene === undefined, "main.qml owns no refresh wiring")

        // Service absent: placeholder path, nothing drawn from a World origin.
        compare(scene.starCount, 0)
        compare(scene.cloudCount, 0)
        compare(scene.massCount, 0)
        verify(!root.hasView)
        verify(!view.ready)
        verify(!scene.visible)

        root.destroy()
    }
}
