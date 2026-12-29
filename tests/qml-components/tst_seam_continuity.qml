import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "../../package/contents/ui/components/ViewClip.js" as ViewClip
import "fixtures.js" as Fx

// Ticket #20: cross-display seam continuity, as the shipped QML decides it.
//
// Two adjacent outputs share the edge x = 1920: L covers World x in
// [0, 1920) and R covers [1920, 3840), both with y in [0, 1080). A body is
// moved across the seam. The rule (docs/spec.md "Wallpaper wiring",
// GLOSSARY.md "View") is bounds overlap: a body whose drawn extent
// intersects a view is drawn in that view, so a body straddling the seam
// appears on both displays.
//
// One predicate (package/contents/ui/components/ViewClip.js) decides every
// count and every paint in the three object layers. This test asserts the
// rule that predicate ships, and that the layers use it for counting and for
// painting alike.
TestCase {
    id: tc
    name: "SeamContinuity"
    when: windowShown

    // The two views: L at World x = 0 and R at World x = 1920.
    readonly property real leftX: 0
    readonly property real rightX: 1920
    readonly property real viewW: 1920
    readonly property real viewH: 1080

    function test_01_a_body_straddling_the_seam_is_drawn_on_both_views() {
        // A body whose drawn extent reaches 10 px from its centre, moved one
        // pixel per step from x = 1900 to x = 1940.
        var leftOnly = [], both = [], rightOnly = [], neither = []
        for (var x = 1900; x <= 1940; ++x) {
            var onLeft = ViewClip.draws(x - leftX, 540, 10, viewW, viewH)
            var onRight = ViewClip.draws(x - rightX, 540, 10, viewW, viewH)
            if (onLeft && onRight)
                both.push(x)
            else if (onLeft)
                leftOnly.push(x)
            else if (onRight)
                rightOnly.push(x)
            else
                neither.push(x)
        }

        // Wholly on the left until its extent reaches the seam.
        compare(leftOnly.length, 11)
        compare(leftOnly[0], 1900)
        compare(leftOnly[10], 1910)
        // Straddling: drawn on both displays from the first pixel of overlap.
        compare(both.length, 19)
        compare(both[0], 1911)
        compare(both[18], 1929)
        // Wholly on the right once its extent has left the left view.
        compare(rightOnly.length, 11)
        compare(rightOnly[0], 1930)
        compare(rightOnly[10], 1940)
        // Never lost at the seam: some view draws it at every step.
        compare(neither.length, 0)
    }

    function test_02_the_extent_decides_not_the_centre() {
        // Centre outside the view, extent reaching into it: drawn.
        verify(ViewClip.draws(-4, 100, 10, viewW, viewH), "left of the view")
        verify(ViewClip.draws(1924, 100, 10, viewW, viewH), "right of the view")
        verify(ViewClip.draws(100, -4, 10, viewW, viewH), "above the view")
        verify(ViewClip.draws(100, 1084, 10, viewW, viewH), "below the view")
        // Centre inside: drawn. (Every layer's extent is at least 2 px; this
        // is the smallest.)
        verify(ViewClip.draws(0, 0, 2, viewW, viewH), "top-left corner")
        verify(ViewClip.draws(1919.5, 1079.5, 2, viewW, viewH), "last pixel of the view")
        // Wholly outside: not drawn. Touching the edge is not intersecting
        // it, so an extent that stops exactly at the seam stays on its side.
        verify(!ViewClip.draws(-10, 100, 10, viewW, viewH), "stops at the left edge")
        verify(!ViewClip.draws(1930, 100, 10, viewW, viewH), "stops at the right edge")
        verify(!ViewClip.draws(100, -10, 10, viewW, viewH), "stops at the top edge")
        verify(!ViewClip.draws(100, 1090, 10, viewW, viewH), "stops at the bottom edge")
    }

    // One object list for every layer, placed around the seam at x = 1920.
    // Each layer's drawn extent differs, so the same list straddles
    // differently per family: stars reach 6 x radius (at least 2 px), nebulae
    // radius x spread (at least 4 px) and masses 2 x radius (at least 2 px).
    readonly property var seamObjects: [
        Fx.star(1, 1918, 540, 1.0, 1.0, 1, 1, 1),     // extent 6: both views
        Fx.star(2, 3800, 540, 1.0, 1.0, 1, 1, 1),     // extent 6: right only
        Fx.star(3, 1927, 540, 1.0, 1.0, 1, 1, 1),     // extent 6: right only
        Fx.star(4, 1925, 540, 1.0, 1.0, 1, 1, 1),     // extent 6: centre outside the left, both
        Fx.nebula(10, 1914, 540, 50, 0.8),            // extent 67.5: both views
        Fx.nebula(11, 100, 540, 50, 0.8),             // extent 67.5: left only
        Fx.nebula(12, 1910, 540, 1.4, 0.6),           // extent 4: left only
        Fx.nebula(13, 1918.5, 540, 1.0, 0.6),         // extent 4: centre outside the right, both
        Fx.central(20, 1918, 540, 3.0),               // extent 6: both views
        Fx.central(21, 1917, 540, 0.5),               // extent 2: left only
        Fx.blackHole(22, 1923, 540, 4.0),             // extent 8: centre outside the left, both
        Fx.blackHole(23, 1930, 540, 4.0)              // extent 8: right only
    ]

    StarLayer { id: stars; width: tc.viewW; height: tc.viewH }
    NebulaLayer { id: nebulae; width: tc.viewW; height: tc.viewH }
    CentralMassLayer { id: masses; width: tc.viewW; height: tc.viewH }

    function test_03_every_layer_counts_by_the_rule_on_both_views() {
        stars.objects = seamObjects
        nebulae.objects = seamObjects
        masses.objects = seamObjects

        // The left view (World x = 0).
        stars.viewX = leftX
        nebulae.viewX = leftX
        masses.viewX = leftX
        compare(stars.drawnCount, 2)
        compare(nebulae.drawnCount, 4)
        compare(masses.drawnCount, 3)
        compare(masses.centralCount, 2)
        compare(masses.blackHoleCount, 1)

        // The right view (World x = 1920).
        stars.viewX = rightX
        nebulae.viewX = rightX
        masses.viewX = rightX
        compare(stars.drawnCount, 4)
        compare(nebulae.drawnCount, 2)
        compare(masses.drawnCount, 3)
        compare(masses.centralCount, 1)
        compare(masses.blackHoleCount, 2)
    }

    // A recording 2D context in place of the Canvas': it keeps the centre of
    // every arc and of every filled rectangle, which is wherever a layer
    // puts a body.
    function recordingContext() {
        var c = {
            globalCompositeOperation: "", globalAlpha: 1,
            fillStyle: "", strokeStyle: "", lineWidth: 1,
            centres: [], strokes: [],
            beginPath: function() {},
            moveTo: function() {},
            quadraticCurveTo: function() {},
            arc: function(x, y) { c.centres.push({ x: x, y: y }) },
            fillRect: function(x, y, w, h) { c.centres.push({ x: x + w / 2, y: y + h / 2 }) },
            fill: function() {},
            stroke: function() {
                c.strokes.push({ width: c.lineWidth, style: String(c.strokeStyle) })
            },
            createRadialGradient: function() { return { addColorStop: function() {} } }
        }
        return c
    }

    function hasCentre(list, p) {
        for (var i = 0; i < list.length; ++i) {
            if (Math.abs(list[i].x - p.x) < 1e-6 && Math.abs(list[i].y - p.y) < 1e-6)
                return true
        }
        return false
    }

    // The layer paints exactly the centres listed, in view-local coordinates.
    function comparePainted(layer, expected) {
        var c = recordingContext()
        layer.paintContent(c, viewW, viewH)
        for (var i = 0; i < expected.length; ++i) {
            verify(hasCentre(c.centres, expected[i]),
                   "painted the counted body at " + expected[i].x + "," + expected[i].y)
        }
        for (i = 0; i < c.centres.length; ++i) {
            verify(hasCentre(expected, c.centres[i]),
                   "painted only what it counts, not " + c.centres[i].x + "," + c.centres[i].y)
        }
    }

    function test_04_every_layer_paints_what_it_counts() {
        stars.objects = seamObjects
        nebulae.objects = seamObjects
        masses.objects = seamObjects

        // The left view (World x = 0), view-local centres.
        stars.viewX = nebulae.viewX = masses.viewX = leftX
        comparePainted(stars, [{ x: 1918, y: 540 }, { x: 1925, y: 540 }])
        comparePainted(nebulae, [{ x: 1914, y: 540 }, { x: 100, y: 540 },
                                { x: 1910, y: 540 }, { x: 1918.5, y: 540 }])
        comparePainted(masses, [{ x: 1918, y: 540 }, { x: 1917, y: 540 },
                                { x: 1923, y: 540 }])

        // The right view (World x = 1920).
        stars.viewX = nebulae.viewX = masses.viewX = rightX
        comparePainted(stars, [{ x: -2, y: 540 }, { x: 1880, y: 540 },
                               { x: 7, y: 540 }, { x: 5, y: 540 }])
        comparePainted(nebulae, [{ x: -6, y: 540 }, { x: -1.5, y: 540 }])
        comparePainted(masses, [{ x: -2, y: 540 }, { x: 3, y: 540 }, { x: 10, y: 540 }])
    }

    function test_shock_front_paints_one_matching_arc_on_both_sides() {
        nebulae.objects = [{ id: "100", kind: "shock-front", x: 1908, y: 540,
                             radius: 31, brightness: 0.7 }]
        for (const viewX of [leftX, rightX]) {
            nebulae.viewX = viewX
            compare(nebulae.drawnCount, 1)
            const context = recordingContext()
            const arcs = []
            context.arc = (x, y, radius) => arcs.push({ x: x, y: y, radius: radius })
            nebulae.paintContent(context, viewW, viewH)
            compare(arcs.length, 1)
            compare(arcs[0], { x: 1908 - viewX, y: 540, radius: 31 })
        }
    }

    // The presentation-only optical tail after the physical sweep must keep
    // the same ring identity/extent and paint the same fading arc on both
    // sides of the seam.
    function test_shock_ring_tail_paints_matching_fading_arc_on_both_sides() {
        const tail = { id: "101", kind: "shock-front", x: 1908, y: 540,
                       radius: 22, brightness: 0.17553377279886193 }
        nebulae.objects = [tail]
        var referenceStyle = ""
        for (const viewX of [leftX, rightX]) {
            nebulae.viewX = viewX
            compare(nebulae.drawnCount, 1)
            const context = recordingContext()
            const arcs = []
            context.arc = (x, y, radius) => arcs.push({ x: x, y: y, radius: radius })
            nebulae.paintContent(context, viewW, viewH)
            compare(arcs.length, 1)
            compare(arcs[0].radius, 22)
            fuzzyCompare(arcs[0].x, 1908 - viewX, 1e-9)
            compare(arcs[0].y, 540)
            compare(context.strokes.length, 1)
            fuzzyCompare(context.strokes[0].width, 2.0, 1e-9)
            if (referenceStyle.length === 0)
                referenceStyle = context.strokes[0].style
            else
                compare(context.strokes[0].style, referenceStyle,
                        "same tail opacity on both sides of the seam")
        }
    }
}
