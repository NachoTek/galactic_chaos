import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "fixtures.js" as Fx

// Ticket #15: StarLayer loads, counts only stars inside the half-open view
// clip, and honours the quality knob (glow passes + effective scale).
TestCase {
    name: "StarLayer"
    when: windowShown

    StarLayer {
        id: layer
        width: 320
        height: 240
        paintEnabled: false   // counts are computed off the paint path
    }

    function test_01_loads() {
        verify(layer !== null)
        compare(layer.width, 320)
        compare(layer.height, 240)
        compare(layer.qualityLevel, 0)
        compare(layer.drawnCount, 0)
    }

    function test_02_counts_only_visible_stars() {
        layer.objects = Fx.stars()
        // Six stars total; two fall outside the 320x240 view.
        compare(layer.objects.length, 6)
        compare(layer.drawnCount, 4)
    }

    function test_03_ignores_non_star_kinds() {
        layer.objects = Fx.mixed()
        compare(layer.drawnCount, 4) // same four in-view stars
    }

    function test_04_quality_levels() {
        layer.objects = Fx.stars()
        layer.qualityLevel = 0
        compare(layer.glowPasses, 2)
        var fullScale = layer.effectiveScale
        layer.qualityLevel = 1
        compare(layer.glowPasses, 1)
        verify(layer.effectiveScale < fullScale)
        layer.qualityLevel = 2
        compare(layer.glowPasses, 0)
        verify(layer.effectiveScale < fullScale)
        // Counts are unaffected by quality: the scene does not lose stars.
        compare(layer.drawnCount, 4)
    }

    function test_05_view_offset_moves_clip() {
        layer.objects = [
            Fx.star(1, 10, 10, 1.0, 1.0, 1, 1, 1),
            Fx.star(2, 40, 10, 1.0, 1.0, 1, 1, 1),
            Fx.star(3, 70, 10, 1.0, 1.0, 1, 1, 1),
            Fx.star(4, 330, 10, 1.0, 1.0, 1, 1, 1)
        ]
        layer.viewX = 0
        compare(layer.drawnCount, 3)
        layer.viewX = 300          // only the x=330 star stays in view
        compare(layer.drawnCount, 1)
        layer.viewX = -100         // first three shift right, stay visible
        compare(layer.drawnCount, 3)
        layer.viewX = 0
    }

    function test_06_refresh_is_idempotent() {
        layer.objects = Fx.stars()
        layer.refresh()
        layer.refresh()
        compare(layer.drawnCount, 4)
    }
}
