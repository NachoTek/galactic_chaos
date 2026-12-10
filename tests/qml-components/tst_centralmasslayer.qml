import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "fixtures.js" as Fx

// Ticket #15: CentralMassLayer picks up central masses and black holes only,
// splits their counts, and degrades its treatment with quality.
TestCase {
    name: "CentralMassLayer"
    when: windowShown

    CentralMassLayer {
        id: layer
        width: 320
        height: 240
    }

    function test_01_loads() {
        verify(layer !== null)
        compare(layer.drawnCount, 0)
        compare(layer.centralCount, 0)
        compare(layer.blackHoleCount, 0)
    }

    function test_02_counts_and_splits() {
        layer.objects = Fx.masses()
        compare(layer.drawnCount, 2)      // one central + one hole; third clipped
        compare(layer.centralCount, 1)
        compare(layer.blackHoleCount, 1)
    }

    function test_03_ignores_stars_and_clouds() {
        layer.objects = Fx.mixed()
        compare(layer.drawnCount, 2)
        compare(layer.centralCount, 1)
        compare(layer.blackHoleCount, 1)
    }

    function test_04_quality_treatment() {
        layer.objects = Fx.masses()
        layer.qualityLevel = 0
        verify(layer.detailedTreatment)
        verify(layer.outerSkirt)
        layer.qualityLevel = 1
        verify(layer.detailedTreatment)
        verify(!layer.outerSkirt)
        layer.qualityLevel = 2
        verify(!layer.detailedTreatment)
        compare(layer.drawnCount, 2)
    }

    function test_05_void_colour_is_configurable() {
        compare(layer.voidColor.toString(), "#05070d")
        layer.voidColor = "#000000"
        compare(layer.voidColor.toString(), "#000000")
    }
}
