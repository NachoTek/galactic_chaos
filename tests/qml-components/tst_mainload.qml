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

    function createRoot() {
        var component = Qt.createComponent("../../package/contents/ui/main.qml")
        if (component.status === Component.Error)
            console.log(component.errorString())
        compare(component.status, Component.Ready)

        var root = component.createObject(null, { width: 320, height: 240 })
        verify(root !== null)
        return root
    }

    function test_package_root_loads_and_composes() {
        var root = createRoot()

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

    // #43: the explicit QualityPin opt-in is private to the installed package
    // configuration. Automatic quality remains the default, and invalid,
    // missing or absent configuration falls back to it.
    function test_quality_pin_defaults_to_automatic() {
        var root = createRoot()
        compare(root.autoQuality, true)
        compare(root.qualityPin, -1)
        var view = findChild(root, "worldView")
        verify(view !== null)
        compare(view.autoQuality, true)
        compare(view.qualityPin, -1)
        root.destroy()
    }

    function test_quality_pin_config_resolution() {
        var root = createRoot()
        compare(root.resolveQualityPin(undefined), -1)
        compare(root.resolveQualityPin(null), -1)
        compare(root.resolveQualityPin({}), -1)
        compare(root.resolveQualityPin({ QualityPin: -1 }), -1)
        compare(root.resolveQualityPin({ QualityPin: 0 }), 0)
        compare(root.resolveQualityPin({ QualityPin: 1 }), 1)
        compare(root.resolveQualityPin({ QualityPin: 2 }), 2)
        compare(root.resolveQualityPin({ QualityPin: -2 }), -1)
        compare(root.resolveQualityPin({ QualityPin: 3 }), -1)
        compare(root.resolveQualityPin({ QualityPin: 1.5 }), -1)
        compare(root.resolveQualityPin({ QualityPin: NaN }), -1)
        compare(root.resolveQualityPin({ QualityPin: "bogus" }), -1)
        compare(root.resolveQualityPin({ QualityPin: "" }), -1)
        root.destroy()
    }

    function test_quality_pin_reaches_renderer_and_keeps_override() {
        var root = createRoot()
        var view = findChild(root, "worldView")
        var scene = findChild(view, "composedRenderer")

        root.qualityPin = root.resolveQualityPin({ QualityPin: 0 })
        compare(root.qualityPin, 0)
        tryCompare(view, "qualityPin", 0)
        tryCompare(scene, "activeQuality", 0)
        // #43: Q0 renders the diffuse surface at native output resolution;
        // Q1/Q2 keep the half-resolution scale, and leaving Q0 recovers it.
        tryCompare(view, "nativeObjectPixelScale", 1)

        root.qualityPin = root.resolveQualityPin({ QualityPin: 2 })
        tryCompare(view, "qualityPin", 2)
        tryCompare(scene, "activeQuality", 2)
        tryCompare(view, "nativeObjectPixelScale", 0.5)

        // Direct assignment by measurement probes still works.
        root.qualityPin = 1
        tryCompare(view, "qualityPin", 1)
        tryCompare(scene, "activeQuality", 1)
        tryCompare(view, "nativeObjectPixelScale", 0.5)
        root.destroy()
    }
}
