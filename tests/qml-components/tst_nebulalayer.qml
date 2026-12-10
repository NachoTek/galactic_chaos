import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "fixtures.js" as Fx

// Ticket #15: NebulaLayer draws only cloud kinds, inside the view clip, with
// a quality-dependent technique (gradients vs flat discs).
TestCase {
    name: "NebulaLayer"
    when: windowShown

    NebulaLayer {
        id: layer
        width: 320
        height: 240
    }

    function test_01_loads() {
        verify(layer !== null)
        compare(layer.qualityLevel, 0)
        compare(layer.drawnCount, 0)
    }

    function test_02_counts_clouds_only() {
        layer.objects = Fx.mixed()
        // mixed(): 2 clouds in view, 4 stars, 1 central, 1 hole.
        compare(layer.drawnCount, 2)
    }

    function test_03_clips_outside_view() {
        layer.objects = Fx.clouds()
        // Bounds overlap: the cloud at x=-20 with radius 40 still reaches 20 px
        // into the view (its centre is outside, its edge is not); the cloud at
        // y=300 is fully below the 240 px view. Three of four draw.
        compare(layer.drawnCount, 3)
    }

    function test_04_quality_technique() {
        layer.objects = Fx.clouds()
        layer.qualityLevel = 0
        verify(layer.usesGradients)
        layer.qualityLevel = 1
        verify(layer.usesGradients)
        layer.qualityLevel = 2
        verify(!layer.usesGradients)
        compare(layer.drawnCount, 3) // same three clouds, cheaper paint
    }
}
