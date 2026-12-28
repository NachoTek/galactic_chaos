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

    function test_07_counts_and_clips_debris_with_stars() {
        layer.objects = [
            Fx.star(1, 40, 40, 0.8, 1.0, 0.62, 0.9, 1.0),
            Fx.debris(2, 180, 120, 0.7, 0.9),
            Fx.debris(3, -30, 100, 0.7, 0.9)
        ]
        compare(layer.drawnCount, 2)
    }

    function recordingContext() {
        var c = {
            globalCompositeOperation: "", globalAlpha: 1,
            fillStyle: "", strokeStyle: "", lineWidth: 1,
            translations: [], rotations: [], scales: [], arcs: [],
            save: function() {}, restore: function() {},
            translate: function(x, y) { c.translations.push({ x: x, y: y }) },
            rotate: function(a) { c.rotations.push(a) },
            scale: function(sx, sy) { c.scales.push({ sx: sx, sy: sy }) },
            beginPath: function() {},
            arc: function(x, y, r) { c.arcs.push({ x: x, y: y, r: r }) },
            fill: function() {},
            fillRect: function(x, y, w, h) { c.rects.push({ x: x, y: y, w: w, h: h }) },
            rects: []
        }
        return c
    }

    function test_08_counts_a_stretched_star_straddling_the_seam() {
        // The same center is just outside the view with a round body, but its
        // stretched long axis reaches into the view (#82).
        var round = Fx.star(1, 330, 100, 0.8, 1.0, 1, 1, 1)
        layer.objects = [round]
        compare(layer.drawnCount, 0)
        round.stretch = 3.0
        round.narrow = 0.4
        round.stretchAngle = 0.0
        layer.objects = [round]
        compare(layer.drawnCount, 1)
    }

    function test_09_paints_deformed_star_along_its_stretch_axis() {
        layer.width = 320
        layer.height = 240
        layer.viewX = 0
        layer.viewY = 0
        layer.viewZoom = 1
        layer.qualityLevel = 0
        layer.paintEnabled = true
        var star = Fx.star(1, 100, 100, 2.0, 1.0, 1, 1, 1)
        star.stretch = 2.5
        star.narrow = 0.5
        star.stretchAngle = Math.PI / 4
        layer.objects = [star]
        var c = recordingContext()
        layer.paintContent(c, 320, 240)
        compare(c.translations.length, 1)
        compare(c.translations[0].x, 100)
        compare(c.translations[0].y, 100)
        compare(c.rotations.length, 1)
        verify(Math.abs(c.rotations[0] - Math.PI / 4) < 1e-9)
        compare(c.scales.length, 1)
        compare(c.scales[0].sx, 2.5)
        compare(c.scales[0].sy, 0.5)
        verify(c.arcs.length > 0)
        compare(c.arcs[0].x, 0)
        compare(c.arcs[0].y, 0)

        // An undeformed star keeps the original unrotated fast path.
        layer.objects = [Fx.star(2, 100, 100, 2.0, 1.0, 1, 1, 1)]
        var plain = recordingContext()
        layer.paintContent(plain, 320, 240)
        compare(plain.rotations.length, 0)
        compare(plain.translations.length, 0)
        layer.paintEnabled = false
    }
}
