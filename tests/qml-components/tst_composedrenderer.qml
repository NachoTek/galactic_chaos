import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "fixtures.js" as Fx

// Ticket #15/#16 composition smoke test: the package's composed root
// (ComposedRenderer — the exact stack main.qml instantiates) loads with every
// layer, divides a fixture client's object list by kind family, paints each
// Canvas, and broadcasts one quality level into all four layers.
//
// Pixel inspection is deliberately not used: the offscreen platform does not
// back item grabs with real raster content. Visual proof belongs to the nested
// wayland lane (docs/render-performance.md).
TestCase {
    name: "ComposedRenderer"
    when: windowShown

    Item {
        id: scene
        width: 320
        height: 240

        ComposedRenderer {
            id: comp
            anchors.fill: parent
            objects: Fx.mixed()
            viewX: 0
            viewY: 0
            qualityPin: 0
            meterRunning: false
        }
    }

    function test_01_loads_every_layer_and_splits_by_family() {
        compare(comp.starCount, 4)
        compare(comp.cloudCount, 2)
        compare(comp.massCount, 2)
        compare(comp.centralCount, 1)
        compare(comp.blackHoleCount, 1)
    }

    function test_02_composition_paints() {
        comp.refresh()
        comp.repaintBackground()
        tryVerify(function () {
            var bg = comp.children[0]
            return comp.starCount === 4 && bg.paintCount >= 1
        }, 3000, "composed root painted")
    }

    function test_03_pinned_quality_reaches_every_layer() {
        comp.qualityPin = 1
        compare(comp.activeQuality, 1)
        var bg = comp.children[0]        // BackgroundLayer
        var nebula = comp.children[1]    // NebulaLayer
        var masses = comp.children[2]    // CentralMassLayer
        var stars = comp.children[3]     // StarLayer
        compare(stars.glowPasses, 1)
        verify(nebula.usesGradients)
        verify(!masses.outerSkirt)
        verify(bg.usesVignette)
        comp.qualityPin = 0
        compare(comp.activeQuality, 0)
        compare(stars.glowPasses, 2)
    }
}
