import QtQuick
import QtTest

// Ticket #15 composition smoke test (package root): main.qml — the real
// WallpaperItem the plasma package loads — compiles offscreen and instantiates
// the four-layer ComposedRenderer stack. The service is absent in this test, so
// the root must stay on its placeholder path and the composition must still
// exist and be ready for live objects.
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

        var scene = null
        for (var i = 0; i < root.children.length; ++i) {
            if (root.children[i].objectName === "composedRenderer")
                scene = root.children[i]
        }
        verify(scene !== null, "main.qml instantiated ComposedRenderer")
        // BackgroundLayer, NebulaLayer, CentralMassLayer, StarLayer — each is a
        // layer with a paintCount; FrameMeter/FrameAnimation do not paint.
        var layers = 0
        for (var j = 0; j < scene.children.length; ++j)
            if (scene.children[j].paintCount !== undefined)
                ++layers
        compare(layers, 4)

        // Service absent: placeholder path, nothing drawn from a World origin.
        compare(scene.starCount, 0)
        compare(scene.cloudCount, 0)
        compare(scene.massCount, 0)
        verify(!root.hasView)

        root.destroy()
    }
}
