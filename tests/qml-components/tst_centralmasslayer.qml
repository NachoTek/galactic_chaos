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

    function recordingContext() {
        var c = {
            globalCompositeOperation: "", globalAlpha: 1,
            fillStyle: "", strokeStyle: "", lineWidth: 1,
            scaleCalls: [], arcs: [], translations: [], rotations: [],
            save: function() {},
            restore: function() {},
            translate: function(x, y) { c.translations.push({ x: x, y: y }) },
            rotate: function(a) { c.rotations.push(a) },
            scale: function(sx, sy) { c.scaleCalls.push({ sx: sx, sy: sy }) },
            beginPath: function() {},
            arc: function(x, y, r) {
                c.arcs.push({ x: x, y: y, r: r, fill: c.fillStyle,
                              stroke: c.strokeStyle })
            },
            fill: function() {
                if (c.arcs.length)
                    c.arcs[c.arcs.length - 1].filled = true
            },
            stroke: function() {
                if (c.arcs.length)
                    c.arcs[c.arcs.length - 1].stroked = true
            },
            fillRect: function() {},
            createRadialGradient: function() {
                return { addColorStop: function() {} }
            }
        }
        return c
    }

    function filledArcWithRadius(c, radius) {
        for (var i = 0; i < c.arcs.length; ++i) {
            var a = c.arcs[i]
            if (a.filled && Math.abs(a.r - radius) < 1e-9)
                return a
        }
        return null
    }

    function test_06_dark_edge_is_the_world_horizon_radius() {
        layer.width = 320
        layer.height = 240
        layer.viewX = 0
        layer.viewY = 0
        layer.viewZoom = 1
        layer.qualityLevel = 0
        layer.voidColor = "#010203"
        layer.objects = [Fx.blackHole(31, 100, 100, 7.5)]

        var c = recordingContext()
        layer.paintContent(c, 320, 240)
        var dark = filledArcWithRadius(c, 7.5)
        verify(dark !== null, "the event horizon is filled at the object radius")
        compare(dark.x, 100)
        compare(dark.y, 100)
        verify(String(dark.fill).toLowerCase().indexOf("#010203") >= 0,
               "the dark edge uses the void colour")
        var beyond = false
        for (var i = 0; i < c.arcs.length; ++i) {
            if (c.arcs[i].r > 7.5)
                beyond = true
        }
        verify(beyond, "glow and rim extend beyond the edge")
        verify(layer.blackHoleExtent(layer.objects[0]) >= 7.5)
    }

    function test_07_horizon_radius_survives_zoom_pan_and_views() {
        layer.width = 320
        layer.height = 240
        layer.qualityLevel = 0
        layer.objects = [Fx.blackHole(32, 100, 100, 7.5)]
        layer.viewX = 30
        layer.viewY = 20
        layer.viewZoom = 2

        var c = recordingContext()
        layer.paintContent(c, 640, 480)
        // The context is scaled by the View zoom, so the horizon arc stays at
        // the same World-unit radius and scales on screen with the View.
        compare(c.scaleCalls.length, 1)
        compare(c.scaleCalls[0].sx, 2)
        compare(c.scaleCalls[0].sy, 2)
        var dark = filledArcWithRadius(c, 7.5)
        verify(dark !== null)
        compare(dark.x, 70)
        compare(dark.y, 80)

        // Moving to another View shifts only the local center; the radius is
        // unchanged and the glow extent still crosses the seam on both sides.
        layer.width = 1920
        layer.height = 1080
        layer.viewZoom = 1
        layer.viewY = 0
        layer.objects = [Fx.blackHole(33, 1918, 540, 1.0)]
        layer.viewX = 0
        compare(layer.blackHoleCount, 1)
        layer.viewX = 1920
        compare(layer.blackHoleCount, 1)
        verify(layer.blackHoleExtent(layer.objects[0]) >= 3)
    }

    function test_08_counts_a_stretched_core_crossing_the_seam() {
        // An untextured central mass has a 2x radius clip extent; stretching
        // its long axis reaches into the view (#82).
        var core = { id: "41", kind: "central", x: 328, y: 100, radius: 3.0,
                     brightness: 1.0, r: 1.0, g: 0.84, b: 0.42 }
        layer.width = 320
        layer.height = 240
        layer.viewX = 0
        layer.viewY = 0
        layer.objects = [core]
        compare(layer.drawnCount, 0)
        core.stretch = 3.0
        core.narrow = 0.4
        core.stretchAngle = 0.0
        layer.objects = [core]
        compare(layer.drawnCount, 1)
    }

    function test_09_paints_deformed_core_along_its_stretch_axis() {
        layer.width = 320
        layer.height = 240
        layer.viewX = 0
        layer.viewY = 0
        layer.viewZoom = 1
        layer.qualityLevel = 0
        var core = Fx.central(42, 100, 100, 3.0)
        core.stretch = 2.0
        core.narrow = 0.5
        core.stretchAngle = Math.PI / 2
        layer.objects = [core]
        var c = recordingContext()
        layer.paintContent(c, 320, 240)
        compare(c.translations.length, 1)
        compare(c.translations[0].x, 100)
        compare(c.translations[0].y, 100)
        compare(c.rotations.length, 1)
        verify(Math.abs(c.rotations[0] - Math.PI / 2) < 1e-9)
        compare(c.scaleCalls.length, 1)
        compare(c.scaleCalls[0].sx, 2.0)
        compare(c.scaleCalls[0].sy, 0.5)
        verify(c.arcs.length > 0)
        compare(c.arcs[0].x, 0)
        compare(c.arcs[0].y, 0)

        // Undeformed central masses keep their original untransformed path.
        layer.objects = [Fx.central(43, 100, 100, 3.0)]
        var plain = recordingContext()
        layer.paintContent(plain, 320, 240)
        compare(plain.rotations.length, 0)
        compare(plain.translations.length, 0)
        compare(plain.scaleCalls.length, 0)
    }
}
